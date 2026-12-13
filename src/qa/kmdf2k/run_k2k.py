"""Lane kmdf2k rig: a vendor KMDF NDIS LAN driver on Windows 2000 (RTM, SP3, SP4) against a usb-redir device emulator.

One run = one guest boot on a fresh overlay of the base, one driver, one scenario:
  --stub none     the vendor INF is installed as the vendor ships it (its WdfCoInstaller lays KMDF);
  --stub adopt    after the install, WinWDM's WKN51 stub adopts the driver's service (HOSTCTL ndis51 adopt) and the
                  device is disabled and enabled, so the stub loads the vendor image (XP-only NDIS 5.1 builds);
  --stub kmdf11   after the install (which lays the vendor's own KMDF 1.7 or 1.9 files), the services WdfLdr, Wdf01000
                  and the vendor's are adopted through copies of the WKW120L (2000) or WKS600L (XP, 2003) stub, the
                  user's Windows 7 KMDF 1.11 pair under the names WDFLDR11.SYS and WDF0100011.SYS, then a restart:
                  the framework and the client are loaded by the stubs (design record 0099).
The emulator (usb-wdm-free axemu.py / ax7emu.py, with tcphost.py on its simulated host 192.168.77.1) is the device and
the LAN: DHCP, ping, HTTP. Rig code only; nothing here is a driver.
Guest side: LEG.CMD written below, markers on COM1 ("R ..."), blocks "R LOG-BEGIN x" ... "R LOG-END x".
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import qemuguest as q  # noqa: E402
from screens import Watcher, fnh_navy  # noqa: E402

STAGE = HERE.parent
PKG = STAGE / "pkg"
RUN_LIMIT = 1500

# driver key -> (package folder, INF, hardware id, service, emulator script, emulator args)
DRIVERS = {
    "ax179": ("AX179", "Ax88179_178a.inf", "USB\\VID_0B95&PID_1790", "AX88179", "ax88179/axemu.py", ["--speed", "full"]),
    "ax772b": ("AX772B", "Ax88772b.inf", "USB\\VID_0B95&PID_772B", "AX88772B", "ax88772/ax7emu.py", ["--chip", "772b", "--speed", "full"]),
    "ax772f": ("AX772F", "ax772f.inf", "USB\\VID_0B95&PID_772B", "ax772f", "ax88772/ax7emu.py", ["--chip", "772b", "--speed", "full"]),
    "ax772": ("AX772", "Ax88772.inf", "USB\\VID_0B95&PID_7720", "AX88772", "ax88772/ax7emu.py", ["--chip", "772b", "--pid", "7720", "--speed", "full"]),
}
PY = sys.executable
STOPCMD = "restart"   # "off" on the q35 base, whose in-guest restart does not come back: the rig cold-starts QEMU instead


def read(p):
    return Path(p).read_text(encoding="latin1", errors="replace") if Path(p).exists() else ""


def block(serial, name):
    m = re.search(r"R LOG-BEGIN %s\s*\n(.*?)R LOG-END %s" % (re.escape(name), re.escape(name)), serial, re.S)
    return m[1] if m else ""


def leg_cmd(driver, stub, extra, second=False):
    pkg, inf, hwid, svc, _, _ = DRIVERS[driver]
    L = []
    a = L.append
    dev = hwid.split("&")[0]
    DRV = "%SystemRoot%\\system32\\drivers\\"

    def log(name, cmd):
        a("echo R LOG-BEGIN %s>COM1" % name)
        a("%s>COM1 2>&1" % cmd)
        a("echo R LOG-END %s>COM1" % name)

    def net(tag):
        a("set N=0")
        a(":wait%s" % tag)
        a('ipconfig | find "192.168.77." >NUL')
        a("if not errorlevel 1 goto have%s" % tag)
        a("set /a N=N+1")
        a("if %%N%% GEQ %d goto nonet%s" % (extra["net_tries"], tag))
        a("ping -n 6 127.0.0.1 >NUL")
        a("goto wait%s" % tag)
        a(":nonet%s" % tag)
        a("echo R NONET %s >COM1" % tag)
        log("ipconfig-%s" % tag, "ipconfig /all")
        a("goto end%s" % tag)
        a(":have%s" % tag)
        log("ipconfig-%s" % tag, "ipconfig /all")
        log("ping-%s" % tag, "ping -n 4 192.168.77.1")
        log("get-%s" % tag, "D:\\K2KGET.EXE get 1048576")
        log("put-%s" % tag, "D:\\K2KGET.EXE put 262144")
        a(":end%s" % tag)

    def tail():
        net("1")
        a("echo R READY>COM1")
        a("ping -n %d 127.0.0.1 >NUL" % extra["flap_sleep"])
        a("echo R AFTERFLAP>COM1")
        if stub == "kmdf11":
            # The library's service key after the device came back (guest reading kmdf11-2k-k2k-rtm-r7: its
            # Parameters were not found at the second load).
            a('regedit /e %TEMP%\\wdfsvc2.reg "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\Wdf01000"')
            log("wdfsvc-2", "type %TEMP%\\wdfsvc2.reg")
            log("svc-wdfldr-c", "D:\\RDCUDEV.EXE svc WdfLdr")
            log("svc-wdf01000-c", "D:\\RDCUDEV.EXE svc Wdf01000")
        net("2")
        log("show3", 'D:\\RDCUDEV.EXE show "%s"' % dev)
        a("echo R LOG-BEGIN uninstall>COM1")
        a('D:\\RDCUDEV.EXE uninstall "%s">COM1 2>&1' % dev)
        a("echo exit %ERRORLEVEL% >COM1")
        a("echo R LOG-END uninstall>COM1")
        log("svc3", "D:\\RDCUDEV.EXE svc %s" % svc)
        log("files3", "dir " + DRV + "wdf*.sys")
        a("echo R DONE>COM1")

    a("@echo off")
    if second:
        a("echo R BEGIN2>COM1")
        log("version2", "ver")
        log("files2", "dir " + DRV + "wdf*.sys")
        if stub == "kmdf11":
            log("svc-wdfldr", "D:\\RDCUDEV.EXE svc WdfLdr")
            log("svc-wdf01000", "D:\\RDCUDEV.EXE svc Wdf01000")
            a('regedit /e %TEMP%\\wdfsvc.reg "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\Wdf01000"')
            log("wdfsvc", "type %TEMP%\\wdfsvc.reg")
            # The status each start returns (net start prints the system error number): the client first, as the
            # device's own start would load it, then the loader and the library on their own.
            log("netstart-client", "net start %s" % svc)
            log("netstart-wdfldr", "net start WdfLdr")
            log("netstart-wdf01000", "net start Wdf01000")
            log("svc-wdfldr-b", "D:\\RDCUDEV.EXE svc WdfLdr")
            log("svc-wdf01000-b", "D:\\RDCUDEV.EXE svc Wdf01000")
        log("show2", 'D:\\RDCUDEV.EXE show "%s"' % dev)
        log("svc2", "D:\\RDCUDEV.EXE svc %s" % svc)
        tail()
        return "\r\n".join(L) + "\r\n"
    a("echo R BEGIN>COM1")
    log("version", "ver")
    a("regedit /s D:\\SIGNING.REG")
    log("tree0", "D:\\RDCUDEV.EXE tree")
    log("files0", "dir " + DRV + "wdf*.sys")
    a("echo R LOG-BEGIN install>COM1")
    a("set TRY=0")
    a(":inst")
    a('D:\\RDCUDEV.EXE update "D:\\%s\\%s" "%s" >COM1 2>&1' % (pkg, inf, hwid))
    a("echo exit %ERRORLEVEL% >COM1")
    a("if %ERRORLEVEL% EQU 0 goto instdone")
    a("set /a TRY=TRY+1")
    a("if %TRY% GEQ 3 goto instdone")
    a("ping -n 31 127.0.0.1 >NUL")
    a("goto inst")
    a(":instdone")
    a("echo R LOG-END install>COM1")
    a("D:\\RDCUDEV.EXE waitpnp>COM1 2>&1")
    log("show1", 'D:\\RDCUDEV.EXE show "%s"' % dev)
    log("svc1", "D:\\RDCUDEV.EXE svc %s" % svc)
    log("files1", "dir " + DRV + "wdf*.sys")
    a('regedit /e %TEMP%\\wdfkey.reg "HKEY_LOCAL_MACHINE\\System\\CurrentControlSet\\Control\\Wdf"')
    log("wdfkey", "type %TEMP%\\wdfkey.reg")
    if stub == "kmdf11":
        a("copy /Y D:\\K11\\*.SYS %s >NUL" % DRV)
        log("k11files", "dir " + DRV + "WK*11*.SYS " + DRV + "WDF*11.SYS " + DRV + "WKW120*.SYS " + DRV + "WKS600*.SYS")
        a('ver | find "5.00" >NUL')
        a("if not errorlevel 1 (regedit /s D:\\K11\\K11-2K.REG) else (regedit /s D:\\K11\\K11.REG)")
        a("echo exit %ERRORLEVEL% >COM1")
        a("echo R REBOOT>COM1")
        a("D:\\RDCUDEV.EXE " + STOPCMD + ">COM1 2>&1")
        return "\r\n".join(L) + "\r\n"
    if stub == "adopt":
        for n in ("WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS"):
            a("copy /Y D:\\%s %s >NUL" % (n, DRV))
        log("adopt", "D:\\HOSTCTL.EXE ndis51 adopt %s" % svc)
        a("echo R REBOOT>COM1")
        a("D:\\RDCUDEV.EXE " + STOPCMD + ">COM1 2>&1")
        return "\r\n".join(L) + "\r\n"
    tail()
    return "\r\n".join(L) + "\r\n"





class RealDone(Exception):
    pass


def real_cmd(driver, second):
    """The real-device run (one run, DHCP LAN): part 1 stops the Server service, installs the vendor INF, adopts the
    service through the stub and restarts; part 2 reads the link, the DHCP lease, pings the default gateway a few
    times and does one HTTP GET of the gateway's page. No uninstall, no flap: the host shuts the guest down at once."""
    pkg, inf, hwid, svc, _, _ = DRIVERS[driver]
    L = []
    a = L.append
    dev = hwid.split("&")[0]
    DRV = "%SystemRoot%\\system32\\drivers\\"

    def log(name, cmd):
        a("echo R LOG-BEGIN %s>COM1" % name)
        a("%s >COM1 2>&1" % cmd)
        a("echo R LOG-END %s>COM1" % name)

    a("@echo off")
    if not second:
        a("echo R BEGIN>COM1")
        log("version", "ver")
        # file sharing and the services that listen stay off: the guest is unpatched Windows 2000 on a real LAN
        log("server-stop", "net stop server /y")
        log("messenger-stop", "net stop messenger")
        a("regedit /s D:\\SIGNING.REG")
        log("tree0", "D:\\RDCUDEV.EXE tree")
        a("echo R LOG-BEGIN install>COM1")
        a("set TRY=0")
        a(":inst")
        a('D:\\RDCUDEV.EXE update "D:\\%s\\%s" "%s" >COM1 2>&1' % (pkg, inf, hwid))
        a("echo exit %ERRORLEVEL% >COM1")
        a("if %ERRORLEVEL% EQU 0 goto instdone")
        a("set /a TRY=TRY+1")
        a("if %TRY% GEQ 3 goto instdone")
        a("ping -n 31 127.0.0.1 >NUL")
        a("goto inst")
        a(":instdone")
        a("echo R LOG-END install>COM1")
        a("D:\\RDCUDEV.EXE waitpnp>COM1 2>&1")
        log("show1", 'D:\\RDCUDEV.EXE show "%s"' % dev)
        log("svc1", "D:\\RDCUDEV.EXE svc %s" % svc)
        log("files1", "dir " + DRV + "wdf*.sys")
        for n in ("WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS"):
            a("copy /Y D:\\%s %s >NUL" % (n, DRV))
        log("adopt", "D:\\HOSTCTL.EXE ndis51 adopt %s" % svc)
        a("echo R REBOOT>COM1")
        a("D:\\RDCUDEV.EXE " + STOPCMD + ">COM1 2>&1")
        return "\r\n".join(L) + "\r\n"
    a("echo R BEGIN2>COM1")
    log("server-stop2", "net stop server /y")
    log("show2", 'D:\\RDCUDEV.EXE show "%s"' % dev)
    log("svc2", "D:\\RDCUDEV.EXE svc %s" % svc)
    a("set N=0")
    a(":wait")
    a('ipconfig | find "IP Address" | find /v "169.254" >NUL')
    a("if not errorlevel 1 goto have")
    a("set /a N=N+1")
    a("if %N% GEQ 24 goto nonet")
    a("ping -n 6 127.0.0.1 >NUL")
    a("goto wait")
    a(":nonet")
    a("echo R NONET >COM1")
    log("ipconfig-1", "ipconfig /all")
    a("echo R DONE-READ>COM1")
    a("goto fin")
    a(":have")
    log("ipconfig-1", "ipconfig /all")
    a('for /f "tokens=2 delims=:" %%g in (\'ipconfig ^| find "Default Gateway"\') do set GW=%%g')
    a("set GW=%GW: =%")
    a("echo R GATEWAY-FOUND>COM1")
    log("ping-gw", "ping -n 4 %GW%")
    log("web-gw", "D:\\K2KGET.EXE web %GW%")
    a("echo R DONE-READ>COM1")
    a(":fin")
    return "\r\n".join(L) + "\r\n"


def launch(port, command, layout="qwerty"):
    q.send_chord(port, "esc", layout)
    time.sleep(0.2)
    q.send_chord(port, "meta_l-r", layout)
    time.sleep(1.2)
    q.send_text(port, command, layout, gap=0.13)
    q.send_chord(port, "ret", layout)


def wait(proc, deadline, check, name, watcher=None):
    while time.monotonic() < deadline:
        if check():
            return
        if proc.poll() is not None:
            raise RuntimeError("guest exited while waiting for " + name)
        if watcher:
            watcher.look()
        time.sleep(2)
    raise TimeoutError("waiting for " + name)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--qemu", type=Path, required=True)
    ap.add_argument("--base", type=Path, required=True)
    ap.add_argument("--run", type=Path, required=True)
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--driver", choices=sorted(DRIVERS), required=True)
    ap.add_argument("--stub", choices=("none", "adopt", "kmdf11"), default="none")
    ap.add_argument("--machine", choices=("pc", "q35"), default="pc")
    ap.add_argument("--label", default="")
    ap.add_argument("--real", action="store_true", help="the one real-device run: usb-host passthrough of 0b95:1790 on EHCI, DHCP LAN, no emulator")
    ap.add_argument("--acpi", choices=("on", "off"), default="off")
    ap.add_argument("--mem", default="512")
    ap.add_argument("--logon-rounds", type=int, default=1)
    ap.add_argument("--layout", choices=("qwerty", "dvorak"), default="qwerty")
    ap.add_argument("--cpu", default="pentium3,-apic")
    ap.add_argument("--usb", choices=("uhci", "ehci"), default="uhci", help="ehci: usb-ehci controller and a high-speed device model (SP1 and later)")
    ap.add_argument("--flap-sleep", type=int, default=100)
    ap.add_argument("--net-tries", type=int, default=20)
    ap.add_argument("--boot-wait", type=int, default=120)
    ap.add_argument("--wizard-wait", type=int, default=60)
    ap.add_argument("--stub-dir", type=Path, help="folder with a WKN51.SYS / WKN51U.SYS to use instead of pkg/")
    a = ap.parse_args()
    global STOPCMD
    if a.machine == "q35":
        STOPCMD = "off"
    run = a.run
    run.mkdir(parents=True)
    media = run / "media"
    media.mkdir()
    pkg, inf, hwid, svc, emu_rel, emu_args = DRIVERS[a.driver]
    shutil.copytree(PKG / pkg, media / pkg)
    for n in ("RDCUDEV.EXE", "HOSTCTL.EXE", "K2KGET.EXE", "SIGNING.REG"):
        shutil.copyfile(PKG / n, media / n)
    for n in ("WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS"):
        shutil.copyfile((a.stub_dir or PKG) / n, media / n)
    if a.stub == "kmdf11":
        k11 = media / "K11"
        shutil.copytree(PKG / "K11", k11)
        bs = chr(92)
        drv = bs + "SystemRoot" + bs + "System32" + bs + "drivers" + bs
        for name in ("K11.REG", "K11-2K.REG"):
            stub_l = "WKW120L" if name == "K11-2K.REG" else "WKS600L"
            cp = "WKK2K" if name == "K11-2K.REG" else "WKK11"
            names = {"WdfLdr": (stub_l + ".SYS", "WDFLDR11.SYS"), "Wdf01000": (cp + "F.SYS", "WDF0100011.SYS"),
                     svc: (cp + "C.SYS", Path(inf).stem.lower() + ".sys")}
            r = ["Windows Registry Editor Version 5.00", "",
                 "[HKEY_LOCAL_MACHINE" + bs + "SOFTWARE" + bs + "Microsoft" + bs + "Windows" + bs + "CurrentVersion" + bs + "Uninstall" + bs + "WdmKit]",
                 '"WdmApproximate"=dword:00000002', "",
                 # The copy the stubs read first: the SYSTEM hive is loaded before a driver the system starts
                 # with its device at boot (record 0099, question 820).
                 "[HKEY_LOCAL_MACHINE" + bs + "SYSTEM" + bs + "CurrentControlSet" + bs + "Control" + bs + "WdmKit]",
                 '"WdmApproximate"=dword:00000002', ""]
            for sv, (stubfile, image) in names.items():
                key = "[HKEY_LOCAL_MACHINE" + bs + "SYSTEM" + bs + "CurrentControlSet" + bs + "Services" + bs + sv
                if sv == "Wdf01000":
                    # The vendor coinstaller's Wdf01000 key takes values but regedit made no Parameters subkey
                    # under it (guest reading kmdf11-2k-k2k-rtm-r5): the key is removed and written again whole.
                    r += ["[-" + key[1:] + "]", "", key + "]", '"DisplayName"="Kernel Mode Driver Frameworks service"',
                          '"Group"="WdfLoadGroup"']
                    r += ['"Type"=dword:00000001', '"Start"=dword:00000003', '"ErrorControl"=dword:00000001',
                          '"ImagePath"="' + (drv + stubfile).replace(bs, bs * 2) + '"', "", key + bs + "Parameters]",
                          '"WkW120Image"="' + image + '"', ""]
                    continue
                r += [key + "]", '"Type"=dword:00000001', '"Start"=dword:00000003', '"ErrorControl"=dword:00000001',
                      '"ImagePath"="' + (drv + stubfile).replace(bs, bs * 2) + '"', "", key + bs + "Parameters]",
                      '"WkW120Image"="' + image + '"', ""]
            (k11 / name).write_bytes((chr(13) + chr(10)).join(r).encode("ascii") + bytes([13, 10]))
    if a.real:
        a.usb = "ehci"
        a.stub = "adopt"
        (media / "LEG.CMD").write_bytes(real_cmd(a.driver, False).encode("ascii"))
        (media / "LEG2.CMD").write_bytes(real_cmd(a.driver, True).encode("ascii"))
    else:
        (media / "LEG.CMD").write_bytes(leg_cmd(a.driver, a.stub, {"net_tries": a.net_tries, "flap_sleep": a.flap_sleep}).encode("ascii"))
        (media / "LEG2.CMD").write_bytes(leg_cmd(a.driver, a.stub, {"net_tries": a.net_tries, "flap_sleep": a.flap_sleep}, True).encode("ascii"))
    with (run / "hashes.txt").open("w") as f:
        for p in sorted(media.rglob("*")):
            if p.is_file():
                f.write("%s  %s\n" % (hashlib.sha256(p.read_bytes()).hexdigest(), p.relative_to(media)))
    port, tcp = a.port, a.port + 30
    disk = run / "disk.qcow2"
    q.new_overlay(str(a.qemu.with_name("qemu-img.exe")), str(a.base), "qcow2", str(disk))
    serial_path, trace_path = run / "serial.log", run / "debugcon.log"
    vm = ["-cpu", a.cpu, "-m", a.mem, "-rtc", "base=localtime", "-nic", "none", "-vga", "cirrus", "-display", "none",
          "-monitor", "none", "-parallel", "none",
          "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % port,
          "-serial", "file:%s" % serial_path,
          "-chardev", "file,id=dbg,path=%s" % trace_path,
          "-device", "isa-debugcon,iobase=0xe9,chardev=dbg",
          "-drive", "if=none,id=hd0,format=qcow2,file=%s" % disk,
          "-drive", "if=none,id=md0,format=raw,snapshot=on,file=fat:16:%s" % media]
    if not a.real:
        vm += ["-chardev", "socket,id=ur,host=127.0.0.1,port=%d" % tcp]
    if a.machine == "pc":
        vm = ["-machine", "pc,acpi=off" if a.acpi == "off" else "pc"] + vm + ["-boot", "order=c",
              "-device", "ide-hd,drive=hd0,bus=ide.0,unit=0", "-device", "ide-hd,drive=md0,bus=ide.0,unit=1",
              "-device", "piix3-usb-uhci,id=uhci"]
    else:
        vm = ["-machine", "q35"] + vm + ["-global", "ICH9-LPC.acpi-pci-hotplug-with-bridge-support=off",
              "-global", "q35-pcihost.pci-hole64-size=0",
              "-device", "piix3-ide,id=pide,bus=pcie.0,addr=0x1e",
              "-device", "ide-hd,drive=hd0,bus=pide.0,unit=0,bootindex=0,lcyls=1024,lheads=255,lsecs=63",
              "-device", "ide-hd,drive=md0,bus=pide.1,unit=0",
              "-device", "piix3-usb-uhci,id=uhci,bus=pcie.0"]
    ctl = "uhci"
    if a.usb == "ehci":
        ctl = "ehci"
        vm += ["-device", "usb-ehci,id=ehci" + (",bus=pcie.0" if a.machine == "q35" else "")]
        emu_args[:] = [("high" if x == "full" else x) for x in emu_args]
    device = "usb-redir,id=dev1,chardev=ur,bus=%s.0,port=1" % ctl
    if a.real:
        device = "usb-host,vendorid=0x0b95,productid=0x1790,id=dev1,bus=%s.0" % ctl
    vm += ["-device", device]

    checks = {}
    t0 = time.monotonic()
    emu = None
    proc = None
    timer = None
    emu_out = (run / "emu").mkdir() or open(run / "emu.out", "ab")
    # the emulator script: the stock one, with its simulated host given tcphost's TCP services for the 179 model
    script = HERE.parent / "emu" / emu_rel
    wrapper = HERE / "emuwrap.py"
    cmd = [PY, "-u", "-B", str(wrapper), str(HERE / "k2kemu.py") if emu_rel.startswith("ax88179") else str(script),
           str(run / "emu"), "--port", str(tcp)] + emu_args
    try:
        if not a.real:
            emu = subprocess.Popen(cmd, stdout=emu_out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
            time.sleep(3)
        proc = q.start_qemu(str(a.qemu), vm, str(run), "k2k", port, guest="2000")
        deadline = t0 + RUN_LIMIT
        timer = threading.Timer(RUN_LIMIT, lambda: proc.kill() if proc.poll() is None else None)
        timer.daemon = True
        timer.start()
        watcher = Watcher(port, "qwerty", "xp", str(run), print)

        class Gentle(object):
            """Cancels the Found New Hardware wizard and does nothing else (Watcher.look also steps through its pages,
            which raced the driver install on the SP4 base)."""
            def look(self):
                try:
                    if fnh_navy(q.grab(port, str(run / "g2.ppm"))) >= 20:
                        print("wizard:", watcher.cancel_fnh(tries=2), flush=True)
                except Exception:  # noqa: BLE001
                    pass
        watcher_full, watcher = watcher, Gentle()
        watcher.cancel_fnh = watcher_full.cancel_fnh
        # boot, logon, hardware wizard
        time.sleep(a.boot_wait)
        for _ in range(60):
            if q.settled(port, str(run / "g.ppm"), 8):
                break
        for rnd in range(a.logon_rounds):
            # Enter: the logon box (blank password), or the SP3 base's first-start "msgina.dll failed" Restart button;
            # harmless on a desktop
            q.send_chord(port, "ret")
            time.sleep(60 if rnd + 1 < a.logon_rounds else 30)
            for _ in range(60):
                if q.settled(port, str(run / "g.ppm"), 8):
                    break
        try:
            wait(proc, min(deadline, time.monotonic() + a.wizard_wait),
                 lambda: fnh_navy(q.grab(port, str(run / "frame.ppm"))) >= 20, "hardware wizard")
            print("wizard:", watcher.cancel_fnh(tries=2), flush=True)
        except TimeoutError:
            print("no hardware wizard", flush=True)
        q.shot(port, str(run / "desktop.png"), str(run / "frame.ppm"))
        tries = 0
        layouts = [a.layout] + [l for l in ("qwerty", "dvorak") if l != a.layout]
        while "R SHELL" not in read(serial_path):
            tries += 1
            if tries > 8:
                raise RuntimeError("guest shell never answered on COM1")
            watcher.look()
            launch(port, r"cmd.exe /c echo R SHELL>COM1 & if exist D:\LEG.CMD (call D:\LEG.CMD) else echo R MEDIA-MISSING>COM1",
                   layouts[(tries - 1) % len(layouts)])
            end = time.monotonic() + 25
            while time.monotonic() < end and "R SHELL" not in read(serial_path):
                watcher.look()
                time.sleep(2)
            if "R SHELL" not in read(serial_path):
                q.shot(port, str(run / ("shellwait%d.png" % tries)), str(run / "frame.ppm"))
        if a.stub in ("adopt", "kmdf11"):
            wait(proc, deadline, lambda: "R REBOOT" in read(serial_path), "adopt and restart request", watcher)
            q.shot(port, str(run / "reboot.png"), str(run / "frame.ppm"))
            if a.machine == "q35":
                # shut down, then start QEMU again on the same overlay (the file serial chardev is reopened empty: keep part 1)
                end = time.monotonic() + 150
                while proc.poll() is None and time.monotonic() < end:
                    time.sleep(3)
                q.shot(port, str(run / "shutdown.png"), str(run / "frame.ppm")) if proc.poll() is None else None
                q.stop_qemu(proc, port)
                shutil.copyfile(serial_path, run / "serial-part1.log")
                shutil.copyfile(trace_path, run / "debugcon-part1.log")
                print("cold start of the guest for part 2", flush=True)
                proc = q.start_qemu(str(a.qemu), vm, str(run), "k2k2", port, guest="2000")
                watcher_full = Watcher(port, "qwerty", "xp", str(run), print)
                watcher.cancel_fnh = watcher_full.cancel_fnh
            time.sleep(a.boot_wait + 40)
            for _ in range(60):
                if q.settled(port, str(run / "g.ppm"), 8):
                    break
            q.send_chord(port, "ret", layouts[0])
            time.sleep(45)
            tries2 = 0
            while "R SHELL2" not in read(serial_path):
                tries2 += 1
                if tries2 > 8:
                    raise RuntimeError("guest shell never answered on COM1 after the restart")
                watcher.look()
                launch(port, r"cmd.exe /c echo R SHELL2>COM1 & call D:\LEG2.CMD", layouts[(tries2 - 1) % len(layouts)])
                end = time.monotonic() + 25
                while time.monotonic() < end and "R SHELL2" not in read(serial_path):
                    watcher.look()
                    time.sleep(2)
        if a.real:
            wait(proc, deadline, lambda: "R DONE-READ" in read(serial_path), "the readings", watcher)
            q.shot(port, str(run / "read.png"), str(run / "frame.ppm"))
            print("device_del:", q.qmp(port, "device_del", {"id": "dev1"}, timeout=10, allow_error=True), flush=True)
            raise RealDone()
        wait(proc, deadline, lambda: re.search(r"R (READY|NONET 1|DONE)", read(serial_path)), "install and traffic", watcher)
        q.shot(port, str(run / "ready.png"), str(run / "frame.ppm"))
        if "R READY" in read(serial_path):
            time.sleep(8)
            print("device_del:", q.qmp(port, "device_del", {"id": "dev1"}, timeout=10, allow_error=True), flush=True)
            time.sleep(15)
            print("unplugged", flush=True)
            # QEMU keeps the old socket open after device_del, so the emulator never sees a disconnect: a replug is
            # a fresh power-up of the model, a new emulator process listening on the same port
            emu.terminate()
            try:
                emu.wait(10)
            except subprocess.TimeoutExpired:
                emu.kill()
            (run / "emu2").mkdir()
            cmd2 = list(cmd)
            cmd2[cmd2.index(str(run / "emu"))] = str(run / "emu2")
            emu = subprocess.Popen(cmd2, stdout=open(run / "emu2.out", "ab"), stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
            time.sleep(3)
            for step, args_ in (("chardev-remove", {"id": "ur"}),
                                ("chardev-add", {"id": "ur", "backend": {"type": "socket", "data": {
                                    "addr": {"type": "inet", "data": {"host": "127.0.0.1", "port": str(tcp)}}, "server": False}}}),
                                ("device_add", {"driver": "usb-redir", "id": "dev1", "chardev": "ur", "bus": ctl + ".0", "port": "1"})):
                try:
                    print(step, q.qmp(port, step, args_, timeout=10, allow_error=True), flush=True)
                except Exception as exc:  # noqa: BLE001
                    print("%s failed: %s" % (step, exc), flush=True)
                time.sleep(2)
        wait(proc, deadline, lambda: "R DONE" in read(serial_path), "scenario end", watcher)
        q.shot(port, str(run / "done.png"), str(run / "frame.ppm"))
        checks["completed"] = True
    except RealDone:
        checks["completed"] = True
    except (RuntimeError, TimeoutError, OSError, q.QmpError) as exc:
        print("run: %s" % exc, flush=True)
        checks["completed"] = False
        try:
            if proc and proc.poll() is None and q.qmp_up(port):
                q.shot(port, str(run / "failure.png"), str(run / "frame.ppm"))
        except Exception:  # noqa: BLE001
            pass
    finally:
        if timer:
            timer.cancel()
        if proc:
            q.stop_qemu(proc, port)
        if emu and emu.poll() is None:
            emu.terminate()
            try:
                emu.wait(10)
            except subprocess.TimeoutExpired:
                emu.kill()
    serial = read(serial_path)
    summary = {
        "label": a.label, "driver": a.driver, "stub": a.stub, "machine": a.machine, "base": str(a.base.name),
        "seconds": int(time.monotonic() - t0), "completed": checks.get("completed", False),
        "version": block(serial, "version").strip(),
        "install": block(serial, "install").strip(),
        "pings": [len(re.findall(r"Reply from 192\.168\.77\.1", block(serial, "ping-" + t), re.I)) for t in ("1", "2")],
        "get": [("K2K get 1048576 OK" in block(serial, "get-" + t)) for t in ("1", "2")],
        "put": [("K2K put" in block(serial, "put-" + t) and "REPLY-BEGIN" in block(serial, "put-" + t)) for t in ("1", "2")],
        "nonet": re.findall(r"R NONET (\d)", serial),
    }
    (run / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="ascii")
    print(json.dumps(summary, indent=2), flush=True)
    return 0 if summary["completed"] and not summary["nonet"] and all(summary["get"]) else 1


if __name__ == "__main__":
    raise SystemExit(main())
