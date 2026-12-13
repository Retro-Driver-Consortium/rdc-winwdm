r"""One reading of the vendor KMDF AX88179 client on Windows 98 FE, 98 SE or Me (QEMU), design record 0084.

The reading, after the shape of lane wdm6-9x's w9x rig (offline registry seed by the DOS REGEDIT from a boot
floppy, then two Windows starts, host-side floppy for the guest's files, QEMU's E9 debug console):
  stage   the base is converted to a raw private disk; pyfatfs puts WKW120.VXD, WKW120.SYS and the detectors in
          C:\WINDOWS\SYSTEM\WKW120, the NDIS layer (WKN51.VXD, WKN51L/M/R.SYS, WKN50F.SYS, detectors) in
          C:\WINDOWS\SYSTEM\WKN51, the vendor driver as AX88179.SYS in SYSTEM32\DRIVERS and SYSTEM, the user's own
          WdfCoInstaller01009.dll and WKWDFX.EXE in C:\WDFTEST, the check tool WWCMST.EXE and the batch WWRUN.BAT.
  seed    DOS REGEDIT imports SETUP.REG offline: the static VxD keys of the two supplements (as Setup writes them),
          Uninstall\WdmKit InstallLocation = C:\WDMKIT (the kit folder the KMDF files sit beside), one
          root-enumerated devnode ROOT\*WWAX179\0000 (class MEDIA, DevLoader *NTKERN, NTMPDriver AX88179.SYS) and a
          Run entry for WWRUN.BAT.
  start 1 Windows boots with no KMDF files: the batch runs WKWDFX install on the coinstaller (the lay step,
          the user's path), WKWDFX verify, exports the registry keys it wrote; the host stops the guest.
  start 2 the VxD finds KmdfFiles, loads wdfldr.sys under its own driver object, registers its names, the client
          devnode is started by NTKERN (the client's DriverEntry binds wdfldr.sys); the batch walks the devnode
          tree (WWCMST.EXE) twice; the host judges the debug console, the walk and the lay step's files.
No guest side beyond cmd batch and WWCMST; the vendor driver and the coinstaller are the user's own files.
Windows 95 OSR2 (WINWDM.386) is a later leg of the same rig.
"""
import argparse
import collections
import hashlib
import json
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import run as R  # noqa: E402  (lane wdm6-9x's w9x rig, staged beside this file with its rig folder)
import kmdf9x_judge as J  # noqa: E402

SYSTEMS = ("95osr2", "98fe", "98se", "me")
VXD95 = "System" + chr(92) + "CurrentControlSet" + chr(92) + "Services" + chr(92) + "VxD" + chr(92) + "WDMKIT"
W95_ARGS = ["-machine", "pc,usb=off", "-cpu", "pentium", "-m", "64", "-vga", "none",
            "-device", "VGA,id=rdvga,addr=0x2", "-rtc", "base=localtime", "-net", "none",
            "-icount", "shift=2", "-display", "none"]
BS = chr(92)
KIT = "C:" + BS + "WDMKIT"
NODE_NAME = "WWAX179"
CLIENT = "AX88179.SYS"
W120 = "System" + BS + "CurrentControlSet" + BS + "Services" + BS + "VxD" + BS + "WKW120"
N51 = "System" + BS + "CurrentControlSet" + BS + "Services" + BS + "VxD" + BS + "WKN51"


def client_inf(loader="*NTKERN"):
    if loader == "*WDMKIT":
        return R.crlf(["[Version]", 'Signature="$CHICAGO$"', "Class=MEDIA",
                       "ClassGuid={4d36e96c-e325-11ce-bfc1-08002be10318}", 'Provider="Retro Driver Consortium QA"', "",
                       "[Manufacturer]", '"Retro Driver Consortium QA"=Models', "",
                       "[Models]", '"%s client"=Client,*%s' % (NODE_NAME, NODE_NAME), "",
                       "[Client]", "AddReg=Loader", "", "[Loader]", "HKR,,DevLoader,," + loader,
                       "HKR,,NTMPDriver,,%s" % CLIENT])
    # Windows 98 family: the same Net class form as the registry below (and as AX179K.INF of the net reading), so a
    # reinstall of the root devnode by the device installer finds this INF and writes the same values
    return R.crlf(["[Version]", 'Signature="$CHICAGO$"', "Class=Net",
                   "ClassGuid={4d36e972-e325-11ce-bfc1-08002be10318}", 'Provider="Retro Driver Consortium QA"', "",
                   "[Manufacturer]", '"Retro Driver Consortium QA"=Models', "",
                   "[Models]", '"%s client"=Client,*%s' % (NODE_NAME, NODE_NAME), "",
                   "[Client]", "AddReg=Loader", "", "[Loader]", "HKR,,DevLoader,,*ndis",
                   "HKR,,DeviceVxDs,,%s" % CLIENT, "HKR,,NTMPDriver,,%s" % CLIENT,
                   "HKR,NDIS,LogDriverName,,AX88179", "HKR,NDIS,MajorNdisVersion,1,03", "HKR,NDIS,MinorNdisVersion,1,0A",
                   'HKR,Ndi,DeviceID,,"*%s"' % NODE_NAME, 'HKR,Ndi' + BS + 'Interfaces,DefUpper,,"ndis3"',
                   'HKR,Ndi' + BS + 'Interfaces,DefLower,,"ethernet"', 'HKR,Ndi' + BS + 'Interfaces,UpperRange,,"ndis3"',
                   'HKR,Ndi' + BS + 'Interfaces,LowerRange,,"ethernet"'])


def registry(trace, system="98se"):
    loader = "*WDMKIT" if system == "95osr2" else "*NTKERN"
    sections = {
        W120: {"StaticVxD": "C:" + BS + "WINDOWS" + BS + "SYSTEM" + BS + "WKW120" + BS + "WKW120.VXD"},
        N51: {"StaticVxD": "C:" + BS + "WINDOWS" + BS + "SYSTEM" + BS + "WKN51" + BS + "WKN51.VXD",
              "FullLookupProbe": 1 if trace else 0, "LoaderTrace": 1 if trace else 0},
        "Software" + BS + R.KIT_OPTION: {"InstallLocation": KIT},
    }
    if system == "95osr2":
        sections = {VXD95: {"StaticVxD": KIT + BS + "WINWDM.386"}}
    if trace:
        # wdfldr.sys reads DbgPrintOn here at DriverEntry and then prints each of its steps by DbgPrint
        sections["System" + BS + "CurrentControlSet" + BS + "Control" + BS + "Wdf" + BS + "Kmdf" + BS + "Diagnostics"] = {
            "DbgPrintOn": 1}
    index = 90
    if system == "95osr2":
        ckey = R.class_key(index)
        sections[ckey] = {"DevLoader": loader, "NTMPDriver": CLIENT, "DriverDesc": NODE_NAME + " client",
                          "InfPath": R.inf_name(index), "InfSection": "Client",
                          "MatchingDeviceId": "*" + NODE_NAME.lower(), "ProviderName": "Retro Driver Consortium QA"}
        cls, drv = "MEDIA", "MEDIA" + BS + "%04d" % index
    else:
        # the Net class form of a Windows 98 NDIS miniport (the shape of WKWLTEST.INF's 9x section): NDIS.VXD loads the
        # NT-form image named by NTMPDriver; the root devnode stands for the USB adapter until a device is plugged
        ckey = "System" + BS + "CurrentControlSet" + BS + "Services" + BS + "Class" + BS + "Net" + BS + "%04d" % index
        sections[ckey] = {"DevLoader": "*ndis", "DeviceVxDs": CLIENT, "NTMPDriver": CLIENT, "DriverDesc": NODE_NAME + " client",
                          "InfPath": R.inf_name(index), "InfSection": "Client",
                          "MatchingDeviceId": "*" + NODE_NAME.lower(), "ProviderName": "Retro Driver Consortium QA"}
        sections[ckey + BS + "NDIS"] = {"LogDriverName": "AX88179", "MajorNdisVersion": bytes([3]), "MinorNdisVersion": bytes([10])}
        sections[ckey + BS + "Ndi"] = {"DeviceID": "*" + NODE_NAME}
        sections[ckey + BS + "Ndi" + BS + "Interfaces"] = {"DefUpper": "ndis3", "DefLower": "ethernet",
                                                           "UpperRange": "ndis3", "LowerRange": "ethernet"}
        cls, drv = "Net", "Net" + BS + "%04d" % index
    sections["Enum" + BS + "Root" + BS + "*" + NODE_NAME + BS + "0000"] = {
        "HardwareID": "*" + NODE_NAME, "Class": cls, "Driver": drv,
        "DeviceDesc": NODE_NAME + " client", "Mfg": "Retro Driver Consortium QA", "ConfigFlags": 0}
    if system != "95osr2":
        # the Net class GUID beside the class name, as the device installer writes it; without it Windows 98 SE
        # reinstalled the node at boot (Class "Unknown", ConfigFlags 0x40, problem 28; reading kmdf-9x-98se-10)
        sections["Enum" + BS + "Root" + BS + "*" + NODE_NAME + BS + "0000"]["ClassGUID"] = "{4d36e972-e325-11ce-bfc1-08002be10318}"
    sections["Software" + BS + R.RUN_KEY] = {"WwRead": "C:" + BS + "WINDOWS" + BS + "COMMAND.COM /C C:" + BS + "WWRUN.BAT"}
    lines = ["REGEDIT4", ""]
    for key, values in sections.items():
        lines.append("[HKEY_LOCAL_MACHINE" + BS + key + "]")
        for n, v in values.items():
            lines.append('"%s"=%s' % (n, "dword:%08x" % v if isinstance(v, int) else
                                        "hex:" + ",".join("%02x" % c for c in v) if isinstance(v, bytes) else json.dumps(v)))
        lines.append("")
    return R.crlf(lines)


def batch(folder_form=False):
    a = "A:" + BS
    k = KIT + BS + "WKWDF"
    x = "C:" + BS + "WDFTEST" + BS
    keyp = '"HKEY_LOCAL_MACHINE' + BS
    lines = ["@echo off", "if exist A:" + BS + "GO.FLG goto second",
             "echo started>" + a + "RUN1.RUN", "ver>" + a + "VER1.TXT",
             "%sWKWDFX.EXE install %s%s %s >%sX9.TXT" % (x, x, "PAIR" if folder_form else "WdfCoInstaller01009.dll", k, a),
             "echo errorlevel-after-install-9>>" + a + "X9.TXT",
             "if errorlevel 1 echo nonzero>>" + a + "X9.TXT",
             "%sWKWDFX.EXE verify %s >>%sX9.TXT" % (x, k, a),
             "dir %s /b >%sDIR1.TXT" % (k, a),
             "start /w regedit /e %sK9.REG %sSystem%sCurrentControlSet%sControl%sWdf\"" % (a, keyp, BS, BS, BS),
             "start /w regedit /e %sS9.REG %sSystem%sCurrentControlSet%sServices%sWdf01000\"" % (a, keyp, BS, BS, BS),
             "start /w regedit /e %sKIT.REG %sSoftware%sMicrosoft%sWindows%sCurrentVersion%sUninstall%sWdmKit\"" % (a, keyp, BS, BS, BS, BS, BS),
             "echo DONE>" + a + "DONE1.TXT", "goto end", ":second",
             "echo started>" + a + "RUN.RUN", "ver>" + a + "VER.TXT",
             "dir %s /b >%sDIR.TXT" % (k, a),
             "%sWWCMST.EXE /sleep 30 >%sCMST1.TXT" % ("C:" + BS, a),
             "%sWWCMST.EXE /sleep 60 >%sCMST2.TXT" % ("C:" + BS, a),
             "start /w regedit /e %sENUM.REG %sEnum%sRoot%s*%s\"" % (a, keyp, BS, BS, NODE_NAME),
             "start /w regedit /e %sSVC.REG %sSystem%sCurrentControlSet%sServices%sWdf01000\"" % (a, keyp, BS, BS, BS),
             "echo DONE>" + a + "DONE.TXT", ":end"]
    return R.crlf(lines)


def stage(a, pay):
    files = {}
    sysd = "/WINDOWS/SYSTEM/"
    if a.system == "95osr2":
        files["/WDMKIT/WINWDM.386"] = pay["WINWDM.386"]
        # the NDIS 5 host and the USB library the vendor NDIS miniport imports (the loader looks in WINWDM's folder)
        for n in ("WKNDIS.SYS", "WKNDIS95.SYS", "USBD.SYS"):
            files["/WDMKIT/" + n] = pay[n]
    else:
        for n in ("WKW120.VXD", "WKW120.SYS", "WKW1209.SYS"):
            files[sysd + "WKW120/" + n] = pay[n]
        for n, d in pay.items():
            if n.startswith("W120D_"):
                files[sysd + "WKW120/" + n[6:]] = d
            elif n.startswith("N51D_"):
                files[sysd + "WKN51/" + n[5:]] = d
            elif n.startswith("N51_"):
                files[sysd + "WKN51/" + n[4:]] = d
    if a.system in ("98fe", "98se"):
        # the vendor miniport imports USBD.SYS; the 98 FE and 98 SE bases have no USB controller, so their own USB
        # support (USBD.SYS in SYSTEM32\DRIVERS) was never installed and PELDR refused the client for the missing
        # module (reading kmdf-9x-98fe-6, problem 2). The system's own USBD.SYS, taken from the base's own C:\WIN98
        # cabinets, goes where its USB setup puts it; Me's base has it.
        files["/WINDOWS/SYSTEM32/DRIVERS/USBD.SYS"] = pay["USBD98_" + a.system.upper()]
    files["/WINDOWS/SYSTEM32/DRIVERS/" + CLIENT] = pay["AX88179_178A.SYS"]
    files[sysd + CLIENT] = pay["AX88179_178A.SYS"]
    for n in ("WKWDFX.EXE", "WdfCoInstaller01009.dll", "HOSTCTL.EXE"):
        files["/WDFTEST/" + n] = pay[n]
    files["/WDMKIT/KEEP.TXT"] = b"kit folder\r\n"
    files["/WINDOWS/INF/" + R.inf_name(90)] = client_inf("*WDMKIT" if a.system == "95osr2" else "*NTKERN")
    files["/WWCMST.EXE"] = pay["WWCMST.EXE"]
    files["/WWRUN.BAT"] = batch(a.system == "95osr2")
    if a.system == "95osr2":
        # Windows 95 has no cabinet.dll: the folder form, the pair unpacked by the host from the same coinstaller
        for n in ("wdfldr.sys", "wdf01000.sys"):
            files["/WDFTEST/PAIR/" + n] = pay["PAIR_" + n.upper()]
    return files


def prepare_disk(a, raw, files):
    from pyfatfs.PyFatFS import PyFatFS
    offset, _ = R.partition(raw)
    with PyFatFS(str(raw), offset=offset) as fs:
        for path in sorted(files):
            parts = path.strip("/").split("/")[:-1]
            for i in range(1, len(parts) + 1):
                folder = "/" + "/".join(parts[:i])
                if not fs.exists(folder):
                    fs.makedir(folder)
        for path, payload in files.items():
            R.fat_put(fs, path, payload)
        # the VxDs are registered by registry keys, as Setup does; SYSTEM.INI stays as found
        if a.system == "95osr2":
            # the host stops each start with QEMU's quit, so Windows 95 would offer ScanDisk at the next start:
            # AutoScan=0 in MSDOS.SYS (the file's size kept, the padding line of x's shortened)
            msdos = fs.readbytes("/MSDOS.SYS")
            if b"AutoScan" not in msdos:
                eol = chr(13).encode() + chr(10).encode() if chr(13).encode() in msdos else chr(10).encode()
                new = msdos.replace(b"BootMulti=1" + eol, b"BootMulti=1" + eol + b"AutoScan=0" + eol, 1)
                extra = len(new) - len(msdos)
                new = new.replace(b"x" * extra, b"", 1) if extra > 0 else new
                if len(new) != len(msdos) or new == msdos:
                    raise ValueError("MSDOS.SYS edit failed")
                entry = fs.fs.root_dir.get_entry("MSDOS.SYS")
                attr = entry.attr
                entry.attr = attr & ~(entry.ATTR_READ_ONLY | entry.ATTR_HIDDEN | entry.ATTR_SYSTEM)
                fs.fs.update_directory_entry(fs.fs.root_dir)
                fs.writebytes("/MSDOS.SYS", new)
                entry = fs.fs.root_dir.get_entry("MSDOS.SYS")
                entry.attr = attr
                fs.fs.update_directory_entry(fs.fs.root_dir)


# QEMU's -d int record of one exception: "  1234: v=0e e=0002 i=0 cpl=0 IP=0028:c29c8123 pc=c29c8123 ..."
INT_HEAD = re.compile(r"^\s*\d+: v=([0-9a-f]{2}) e=([0-9a-f]{4}) i=(\d) cpl=(\d) IP=")


class IntLog(object):
    """Reads QEMU's stdout+stderr when -d int is on: every line that is not part of an interrupt record goes to the
    phase's qemu log as before; of the interrupt records only the ring-0 processor exceptions (vector below 20h, not a
    software interrupt) are kept, the last KEEP of them, and written to <phase>-int.txt at close. The full -d int stream
    of a 9x start is gigabytes (every V86 fault and timer tick), so it is never stored."""
    KEEP = 400

    def __init__(self, proc, path, out):
        self.proc, self.path, self.out = proc, path, out
        self.ring = collections.deque(maxlen=self.KEEP)
        self.total = 0
        self.thread = threading.Thread(target=self.pump, daemon=True)
        self.thread.start()

    def pump(self):
        record, keep = None, False
        for raw in self.proc.stdout:
            line = raw.decode("latin-1", "replace").rstrip(chr(13) + chr(10)) + chr(10)
            m = INT_HEAD.match(line)
            if m:
                if record is not None and keep:
                    self.ring.append("".join(record))
                v, soft, cpl = int(m[1], 16), m[3] != "0", m[4]
                keep = cpl == "0" and v < 0x20 and not soft
                record = [line]
                if keep:
                    self.total += 1
                continue
            if record is not None and (line[:1].isupper() or line.startswith(" ")) and "=" in line[:12]:
                record.append(line)
                continue
            if record is not None and keep:
                self.ring.append("".join(record))
            record, keep = None, False
            if not line.startswith("Servicing hardware INT"):
                self.out.write(raw)
        if record is not None and keep:
            self.ring.append("".join(record))

    def close(self):
        self.thread.join(timeout=30)
        if self.thread.is_alive():
            # QEMU still holds the pipe: stop it so the reader ends before the log closes
            self.proc.kill()
            self.thread.join(timeout=30)
        self.out.close()
        with open(self.path, "w", encoding="ascii", errors="replace") as f:
            f.write("ring-0 processor exceptions seen: %d; the last %d follow, oldest first\n" % (self.total, len(self.ring)))
            f.writelines(self.ring)


def guest_proc(a, overlay, disk, boot, phase):
    """R.guest_proc for the 98 family; Windows 95 takes the w600rig's machine (pentium, 64 MiB, icount).
    --intlog: the reading start runs with QEMU's -d int, filtered to the ring-0 exceptions (IntLog)."""
    if a.system != "95osr2" and not (a.intlog and phase == "run2"):
        return R.guest_proc(a, overlay, disk, boot, phase)
    if a.system != "95osr2":
        real = subprocess.Popen
        held = {}

        def popen(args, **kw):
            args = ["int,cpu_reset,guest_errors" if x == "cpu_reset,guest_errors" else x for x in args]
            (a.run / (phase + "-command.txt")).write_text(subprocess.list2cmdline(args) + chr(10), encoding="ascii")
            kw["stdout"] = subprocess.PIPE
            held["p"] = real(args, **kw)
            return held["p"]
        subprocess.Popen = popen
        try:
            proc, out = R.guest_proc(a, overlay, disk, boot, phase)
        finally:
            subprocess.Popen = real
        return proc, IntLog(proc, a.run / (phase + "-int.txt"), out)
    args = [str(a.qemu)] + W95_ARGS + ["-monitor", "none", "-boot", "a" if boot else "c", "-no-reboot",
            "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % a.port,
            "-serial", "file:" + str(a.run / (phase + "-com1.log")),
            "-debugcon", "file:" + str(a.run / (phase + "-debug.log")), "-global", "isa-debugcon.iobase=0xe9",
            "-drive", "file=%s,format=qcow2,if=ide,index=0" % overlay]
    if boot:
        args += ["-drive", "file=%s,format=raw,if=floppy,index=0,readonly=on" % boot,
                 "-drive", "file=%s,format=raw,if=floppy,index=1,cache=writethrough" % disk]
    else:
        args += ["-drive", "file=%s,format=raw,if=floppy,index=0,cache=writethrough" % disk, "-d", "cpu_reset,guest_errors"]
    (a.run / (phase + "-command.txt")).write_text(subprocess.list2cmdline(args) + chr(10), encoding="ascii")
    out = (a.run / (phase + "-qemu.log")).open("wb")
    return subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT), out


def dump_images(a, q, name):
    """On a halted start: the guest's memory around each KMDF image WKW120.VXD reported ("KMDF image <path> base
    0x... size 0x..."), page by page through QMP memsave (the CPU's own page tables; a page that is not present is
    skipped and listed), so the image's layout as PELDR mapped it can be compared with the file afterwards. Also the
    processor registers."""
    text = (a.run / (name + "-debug.log")).read_text(errors="replace")
    (a.run / (name + "-registers.txt")).write_text(q.hmp(a.port, "info registers"), encoding="ascii", errors="replace")
    for m in re.finditer(r"KMDF image \S*?([A-Za-z0-9_]+)\.sys base 0x([0-9A-Fa-f]+) size 0x([0-9A-Fa-f]+)", text):
        stem, base, size = m[1].lower(), int(m[2], 16), int(m[3], 16)
        first = (base & ~0xFFF) - 0x10000
        last = (base + size + 0x10FFF) & ~0xFFF
        out = a.run / ("%s-%s-%08x.bin" % (name, stem, first))
        part = a.run / (name + "-page.tmp")
        absent = []
        with open(out, "wb") as f:
            for page in range(first, last, 0x1000):
                try:
                    q.qmp(a.port, "memsave", {"val": page, "size": 0x1000, "filename": str(part)})
                    data = part.read_bytes()
                    part.unlink()
                    if len(data) != 0x1000:
                        raise ValueError("short page")
                    f.write(data)
                except Exception:
                    absent.append("%08x" % page)
                    f.write(bytes(0x1000))
        part.unlink(missing_ok=True)
        (a.run / ("%s-%s-%08x.txt" % (name, stem, first))).write_text(
            "first %08x last %08x reported base %08x size %x; pages not present (zero in the file): %s\n" %
            (first, last, base, size, " ".join(absent) or "none"), encoding="ascii")
        print("dumped %s %08x..%08x (%d pages absent)" % (stem, first, last, len(absent)), flush=True)


def message_mode(path):
    """The debug console's size when its last line is VMM's Begin_Message_Mode (probe trace), else None."""
    try:
        with open(path, "rb") as f:
            f.seek(0, 2)
            size = f.tell()
            f.seek(max(0, size - 200))
            last = f.read().decode("latin-1").strip().splitlines()
    except OSError:
        return None
    return size if last and last[-1].strip() == "WKN51-PROBE control msg=00000010" else None


def watcher(a, q, screens):
    """R.watcher with the device installer's copy-files folders of the 98 family bases: 98 SE (w98se-nonusb) keeps
    its cabinets in C:\\WIN98 and has no OPTIONS\\CABS, so the Net class components the root node pulls in were
    skipped and the next start stopped on "Cannot find a device file ... vnetsup.vxd" (reading kmdf-9x-98se-12)."""
    w = screens.Watcher(a.port, "qwerty", "9x", str(a.run), print)
    w.copy_dirs = [BS.join(("C:", "WIN98")), BS.join(("C:", "WINDOWS", "OPTIONS", "CABS")),
                   BS.join(("C:", "WINDOWS", "OPTIONS", "INSTALL")), BS.join(("C:", "WINDOWS", "SYSTEM"))]

    text = {"last": None}

    def look():
        # Every look that does not show the plain desktop (a failed capture, a text screen, a title bar of any
        # kind, an error) marks the installer busy; only a look at the desktop with no window leaves the time.
        look.quiet = False
        quiet = see()
        look.quiet = quiet
        if not quiet:
            look.busy = time.monotonic()

    def see():
        try:
            screen = q.grab(a.port, w.scratch)
        except Exception:
            return False
        try:
            # The system's text-mode "Cannot find a device file ... Press a key to continue" (vnetsup.vxd after the
            # Net-class root node pulled in network components that the start before could not finish installing,
            # readings kmdf-9x-98se-14 and 98fe-5): answered with Enter at the second identical look.
            if screen.w == 720 and screen.h == 400 and not screens.blue_message(screen):
                if text["last"] is not None and screens.same_but_cursor(text["last"], screen):
                    text["last"] = None
                    q.send_chord(a.port, "ret")
                    print("9x text message: Enter")
                else:
                    text["last"] = screen
                return False
            text["last"] = None
            title = screens.titlebar(screen)
            if title and title[0] > screen.h - 90:
                return False
            if new_hardware_box(screen, title):
                # the device installer's "New Hardware Found" progress box has no button: no key is sent to it
                return False
            quiet = title is None and screens.rig98_plan.desktop_up(screen.px, screen.w, screen.h)
            w.look9x(screen)
            return quiet
        except Exception as err:
            print("watcher: %s" % err)
            return False
    look.busy = time.monotonic()
    look.quiet = False
    return look


# The title bar text of the device installer's "New Hardware Found" progress box on 98 FE, 98 SE and Me: SHA-256 of
# the pixels in rows 1-13, columns 4-110 from the title bar's start (rig98_plan.region_hash), read from the screens
# kmdf-9x-98se-14 w001/w002, 98se-15 w001, 98fe-6 w001, 98se-12 w001 and me-8 w001 (all alike).
NEW_HARDWARE_REGION = (1, 13, 4, 110)
NEW_HARDWARE_TITLE = "2843b59541a5a56b3e513648bb8828cba942763783e25a7608ec355ace9a113e"


def new_hardware_box(screen, title):
    if title is None or title[2] - title[1] < NEW_HARDWARE_REGION[3]:
        return False
    from rig98 import rig98_plan
    return rig98_plan.region_hash(screen.px, title[0], title[1], NEW_HARDWARE_REGION) == NEW_HARDWARE_TITLE


def load_pay(root):
    """Name -> bytes. Folders: pay/ (loose files), pay/wkw120d (WKD*), pay/wkn51 (kit), pay/wkn51d (WKD*)."""
    pay = {}
    for f in root.iterdir():
        if f.is_file():
            pay[f.name.upper() if f.suffix.lower() in (".sys", ".vxd", ".exe") else f.name] = f.read_bytes()
    if (root / "pair").is_dir():
        for f in (root / "pair").iterdir():
            pay["PAIR_" + f.name.upper()] = f.read_bytes()
    for folder, prefix in (("wkw120d", "W120D_"), ("wkn51", "N51_"), ("wkn51d", "N51D_")):
        if (root / folder).is_dir():
            for f in (root / folder).iterdir():
                if f.is_file():
                    pay[prefix + f.name.upper()] = f.read_bytes()
    # pay/usbd98/<system>/USBD.SYS: the system's own USBD.SYS from the base's C:\WIN98 cabinets (98 FE, 98 SE)
    for system in ("98fe", "98se"):
        f = root / "usbd98" / system / "USBD.SYS"
        if f.is_file():
            pay["USBD98_" + system.upper()] = f.read_bytes()
    return pay


def main():
    p = argparse.ArgumentParser()
    p.add_argument("system", choices=SYSTEMS)
    p.add_argument("--base", required=True, type=Path)
    p.add_argument("--run", required=True, type=Path)
    p.add_argument("--qemu", required=True, type=Path)
    p.add_argument("--port", required=True, type=int)
    p.add_argument("--pay", type=Path, default=HERE / "pay")
    p.add_argument("--trace", action="store_true", help="WKN51 FullLookupProbe and LoaderTrace on")
    p.add_argument("--prepare", action="store_true")
    p.add_argument("--intlog", action="store_true", help="98 family: QEMU -d int on the reading start, ring-0 exceptions kept")
    a = p.parse_args()
    a.node = "root"
    pay = load_pay(a.pay)
    needs = ["WKWDFX.EXE", "WdfCoInstaller01009.dll", "AX88179_178A.SYS", "WWCMST.EXE"]
    needs += ["WINWDM.386", "WKNDIS.SYS", "WKNDIS95.SYS", "USBD.SYS"] if a.system == "95osr2" else ["WKW120.VXD", "WKW120.SYS", "N51_WKN51.VXD"]
    if a.system in ("98fe", "98se"):
        needs.append("USBD98_" + a.system.upper())
    for need in needs:
        if need not in pay:
            p.error("pay lacks " + need)
    bootname = "BOOTME.IMG" if a.system == "me" else "BOOT98SE.IMG"
    want = R.ME_BOOT_HASH if a.system == "me" else R.DOS_BOOT_HASH
    if R.digest(R.RIG / bootname) != want:
        p.error("boot floppy hash mismatch")
    import floppy as _floppy, run_wwusbd as _dos, qemuguest as _q, screens
    R.floppy = _floppy
    a.run.mkdir(parents=True, exist_ok=True)
    tool = a.qemu.with_name("qemu-img.exe")
    raw = a.run / "seed.raw"
    kind = _q.image_format(str(tool), str(a.base))
    subprocess.run([str(tool), "convert", "-f", kind, "-O", "raw", str(a.base), str(raw)], check=True)
    files = stage(a, pay)
    prepare_disk(a, raw, files)
    reg = registry(a.trace, a.system)
    disk = a.run / "floppy.img"
    boot = R.dos_media(a, _floppy, _dos, disk, reg, {})
    overlay = a.run / "disk.qcow2"
    _q.new_overlay(str(tool), str(raw), "raw", str(overlay))
    subprocess.run([str(tool), "check", str(overlay)], check=True)
    hashes = {k: hashlib.sha256(v).hexdigest() for k, v in files.items() if "/WKD" not in k.upper()}
    inputs = {"system": a.system, "trace": a.trace, "base": R.digest(a.base), "boot": R.digest(R.RIG / bootname), "files": hashes}
    (a.run / "inputs.json").write_text(json.dumps(inputs, indent=2) + "\n", encoding="ascii")
    print("PASS %s staged" % a.system, flush=True)
    if a.prepare:
        return 0
    proc, out = guest_proc(a, overlay, disk, boot, "registry")
    try:
        ok = R.wait_file(a, _q, proc, disk, "DOS.OK", 300) == "PASS"
    finally:
        R.stop(a, _q, proc, out)
    for name in ("DOS.RUN", "DOS.OK", "SETUP.REG"):
        data = R.fget(disk, name)
        if data:
            (a.run / name).write_bytes(data.encode("latin-1"))
    if not ok:
        print("FAIL DOS registry import")
        return 2
    watch = watcher(a, _q, screens)
    done = False
    # The first Windows start after the offline seed ends in the system's own restart (the 9x box and restart
    # dialogs the watcher answers; QEMU runs with -no-reboot, so the guest exits): the lay step may need up to
    # three starts before its marker is written; the reading start follows with GO.FLG.
    plan = [("run1", "DONE1.TXT", 900)] * 3 + [("run2", "DONE.TXT", 1500)]
    laid = False
    for tag, marker, limit in plan:
        if tag == "run1" and laid:
            continue
        name = tag if tag == "run2" else "run1" + ("x%d" % len(list(a.run.glob("run1*-qemu.log"))) if list(a.run.glob("run1*-qemu.log")) else "")
        proc, out = guest_proc(a, overlay, disk, None, name)
        deadline = time.monotonic() + limit
        outcome = "timeout"
        try:
            halted = None
            settle = None
            while time.monotonic() < deadline:
                if settle is None and R.marker_status(R.fget(disk, marker), "DONE") == "DONE":
                    if tag != "run1" or a.system == "95osr2":
                        outcome = "done"
                        break
                    # 98 family: the device installer may still be installing the root node (New Hardware Found,
                    # the Net class components it copies from the cabinets) when the batch is done; stopping the
                    # guest then left the network components half installed (readings kmdf-9x-98se-14 and 98se-15
                    # on the slower box: "Cannot find a device file" at the next start, the node problem 28). Wait
                    # for the system's own restart (the guest exits) or 60 s of a quiet desktop, at most 10 minutes.
                    settle = time.monotonic()
                    watch.busy = settle  # the quiet minute counts from the marker, not from before it
                    deadline = max(deadline, settle + 630)  # the wait has its own 10 minutes
                    outcome = "done"
                    print("%s: marker written; waiting for the device installer" % name, flush=True)
                if settle is not None and watch.quiet and time.monotonic() - watch.busy > 60:
                    print("%s: device installer quiet" % name, flush=True)
                    break
                if settle is not None and time.monotonic() - settle > 600:
                    # the lay step is done; the installer did not go quiet: said, and the next start follows
                    print("%s: device installer wait timed out (10 minutes)" % name, flush=True)
                    break
                if proc.poll() is not None:
                    # the system's own restart ends the start with QEMU's exit code 0 (-no-reboot); the marker is read
                    # again, since the batch may have written it just before the guest restarted
                    if proc.returncode == 0 and (settle is not None or
                                                 R.marker_status(R.fget(disk, marker), "DONE") == "DONE"):
                        outcome = "done"
                    else:
                        outcome = "exit"
                    break
                # a protection error halts the guest on its message screen: with -Trace the probe's last debug line is
                # VMM's Begin_Message_Mode (control message 10h); stop after a minute of no further output
                tail = message_mode(a.run / (name + "-debug.log"))
                if tail and halted is None:
                    halted = (tail, time.monotonic())
                elif not tail:
                    halted = None
                elif tail != halted[0]:
                    halted = (tail, time.monotonic())
                elif time.monotonic() - halted[1] > 60:
                    outcome = "halted"
                    try:
                        dump_images(a, _q, name)
                    except Exception as err:
                        print("image dump failed: %s" % err)
                    break
                watch()
                time.sleep(2)
            print("%s: %s" % (name, outcome), flush=True)
            try:
                _q.shot(a.port, str(a.run / (name + ".png")), str(a.run / "desk.ppm"))
            except Exception as err:
                print("screenshot failed: %s" % err)
            if outcome == "done":
                time.sleep(5)
        finally:
            R.stop(a, _q, proc, out)
        if tag == "run1":
            if outcome == "done":
                laid = True
                image = _dos.Fat12(disk.read_bytes())
                image.add("GO.FLG", b"go" + bytes([13, 10]))
                disk.write_bytes(image.img)
            elif outcome == "timeout":
                break
            continue
        done = outcome == "done"
    fl = a.run / "floppy"
    fl.mkdir(exist_ok=True)
    names = ["RUN1.RUN", "RUN.RUN", "VER1.TXT", "VER.TXT", "X9.TXT", "DIR1.TXT", "DIR.TXT", "CMST1.TXT", "CMST2.TXT",
             "DONE1.TXT", "DONE.TXT", "K9.REG", "S9.REG", "KIT.REG", "ENUM.REG", "SVC.REG"]
    for name in names:
        data = R.fget(disk, name)
        if data:
            (fl / name).write_bytes(data.encode("latin-1"))

    def txt(n):
        f = fl / n
        return f.read_text(errors="replace") if f.exists() else ""

    def dbg(tag):
        f = a.run / (tag + "-debug.log")
        return f.read_text(errors="replace") if f.exists() else ""

    # the debug console of every start, in order, for the record
    (a.run / "debug-all.log").write_text("".join("== " + f.name + chr(10) + f.read_text(errors="replace") + chr(10)
                                                  for f in sorted(a.run.glob("run*-debug.log"))), encoding="ascii", errors="replace")

    res = J.judge(a.system, dbg("run2"), txt("CMST2.TXT") or txt("CMST1.TXT"), txt("X9.TXT"), txt("DIR1.TXT"))
    lines = ["%s %s %s" % ("PASS" if ok else ("INFO" if ok is None else "FAIL"), n, t) for n, ok, t in res]
    overall = done and all(r[1] for r in res if r[1] is not None)
    lines.append("%s overall (finished %s)" % ("PASS" if overall else "FAIL", done))
    (a.run / "checks.txt").write_text("\n".join(lines) + "\n", encoding="ascii", errors="replace")
    print("\n".join(lines), flush=True)
    summary = {"system": a.system, "finished": done, "checks": [[n, ok, t] for n, ok, t in res], "overall": overall}
    (a.run / "result.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="ascii", errors="replace")
    for n in ("seed.raw", "disk.qcow2"):
        (a.run / n).unlink(missing_ok=True)
    return 0 if overall else 1


if __name__ == "__main__":
    raise SystemExit(main())
