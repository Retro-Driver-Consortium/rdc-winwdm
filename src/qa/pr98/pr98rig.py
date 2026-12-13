r"""Readings R1, R2, R4 and R5 of design record 0113 on Windows 98 SE or Me (QEMU), with trace-only probes.

Built on lane wdm6-9x's 9x rig, staged beside this file as w9xrun.py with its rig folder (DOS floppy REGEDIT seed,
pyfatfs staging, E9 debug console), as src/qa/kmdf9x uses it:
  stage  base -> raw private disk; C:\WINDOWS\SYSTEM\PR98 gets PR98.VXD, PR98LIB.SYS, PRD01-11.SYS, PR98CMP.SYS,
         PR98IMG.SYS and WKNDIS.SYS; SYSTEM32\DRIVERS and SYSTEM get the WDM and NDIS probes; INF gets one INF per
         probe; SYSTEM.INI [386Enh] gets device=...\PR98.VXD (with --w120 also WKW120.VXD before it, from pay/w120).
  seed   SETUP.REG: the class WkNdisHost (PR98STB.SYS on pci-testdev at slot 6, PR98DMA.SYS on edu at slots 5 and 9,
         PR98BUS.SYS on pvpanic-pci at slot 7), System (PR98ANC.SYS on Root\*PR98ANC\0000, PR98NAM.SYS on
         Root\*PR98NAM\0000), Net (PR98MINI.SYS on PR98\CHILD\0000); Enum keys in both PCI forms; a Run entry.
  boot 1 (first start, started again after a restart Windows asks for) and boot 2 (cold start, QEMU restarted): the
         batch walks the devnodes (WWCMST) and exports the Enum and class keys; each start's debug console is kept.
  boot 3 (with --r6, a third start): PR98CM.EXE stops and starts the bus probe's devnode (CM_Disable_DevNode and
         CM_Enable_DevNode, record 0113's R2 parent stop and start and R6), then asks for standby while the host
         watches QEMU's run state and sends system_wakeup, then the host device_del and device_add of the bus probe's
         PCI function (id pvp7, slot 7) and the guest walks the tree after each step.
  --n51  also stages the NDIS 5.1 supplement (WKN51.VXD, registered under Services\VxD\WKN51, with WKW120 from the
         same build) for the R1 variant; --cdrom attaches the 98 SE CD and points SourcePath at it (a networked base).
Exit 0 when every start finished its batch.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import w9xrun as R  # noqa: E402

PAY = HERE / "pay"
VXDKEY = r"System\CurrentControlSet\Services\VxD"
N51_VXD = r"C:\WINDOWS\SYSTEM\WKN51\WKN51.VXD"
BS = "\\"
CLS = r"System\CurrentControlSet\Services\Class"
PR98_DIR = "/WINDOWS/SYSTEM/PR98"
VXD = r"C:\WINDOWS\SYSTEM\PR98\PR98.VXD"
W120_VXD = r"C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD"
SYSFILES = ("PR98.VXD", "PR98LIB.SYS", "PR98CMP.SYS", "PR98IMG.SYS", "WKNDIS.SYS") + tuple(
    "PRD%02d.SYS" % n for n in range(1, 12))
DRIVERS = ("PR98STB.SYS", "PR98ANC.SYS", "PR98NAM.SYS", "PR98DMA.SYS", "PR98BUS.SYS", "PR98MINI.SYS")
WKCLASS_GUID = "{6d2b9a10-4b8e-4f0a-9a51-7e5c0d980113}"
NET_GUID = "{4d36e972-e325-11ce-bfc1-08002be10318}"
SYS_GUID = "{4d36e97d-e325-11ce-bfc1-08002be10318}"
# PCI functions: (vendor, device, subsys, revisions to seed, slot, driver)
PCI = (
    ("1B36", "0005", "11001AF4", ("00",), 6, "PR98STB.SYS"),
    ("1234", "11E8", "11001AF4", ("10",), 5, "PR98DMA.SYS"),
    ("1234", "11E8", "11001AF4", ("10",), 9, "PR98DMA.SYS"),
    ("1B36", "0011", "11001AF4", ("00", "01"), 7, "PR98BUS.SYS"),
)
# One INF per driver (InfPath of its keys), so a device installer that runs anyway finds the same binding.
INFS = {"PR98STB.SYS": ("OEMPR90.INF", "WkNdisHost", WKCLASS_GUID, r"PCI\VEN_1B36&DEV_0005", "*NTKERN"),
        "PR98DMA.SYS": ("OEMPR91.INF", "WkNdisHost", WKCLASS_GUID, r"PCI\VEN_1234&DEV_11E8", "*NTKERN"),
        "PR98BUS.SYS": ("OEMPR92.INF", "WkNdisHost", WKCLASS_GUID, r"PCI\VEN_1B36&DEV_0011", "*NTKERN"),
        "PR98ANC.SYS": ("OEMPR93.INF", "System", SYS_GUID, "*PR98ANC", "*NTKERN"),
        "PR98NAM.SYS": ("OEMPR94.INF", "System", SYS_GUID, "*PR98NAM", "*NTKERN"),
        "PR98MINI.SYS": ("OEMPR95.INF", "Net", NET_GUID, r"PR98\CHILD", "*ndis")}


def inf(drv):
    name, cls, guid, hid, loader = INFS[drv]
    lines = ["[Version]", 'Signature="$CHICAGO$"', "Class=" + cls, "ClassGUID=" + guid,
             'Provider="Retro Driver Consortium QA"', ""]
    if cls == "WkNdisHost":
        lines += ["[ClassInstall]", "AddReg=ClassReg", "", "[ClassReg]",
                  'HKR,,,,"RDC WinWDM network host (probe)"', "", ]
    lines += ["[Manufacturer]", '"Retro Driver Consortium QA"=Models', "", "[Models]",
              '"%s probe"=Probe,%s' % (drv[:-4], hid), "", "[Probe]", "AddReg=Loader", "", "[Loader]",
              "HKR,,DevLoader,," + loader]
    if loader == "*ndis":
        lines += ["HKR,,DeviceVxDs,," + drv, "HKR,NDIS,LogDriverName,," + drv[:-4],
                  "HKR,NDIS,MajorNdisVersion,1,05", "HKR,NDIS,MinorNdisVersion,1,00",
                  "HKR,Ndi,DeviceID,," + hid, r"HKR,Ndi\Interfaces,DefUpper,,ndis3",
                  r"HKR,Ndi\Interfaces,DefLower,,ethernet", r"HKR,Ndi\Interfaces,UpperRange,,ndis3",
                  r"HKR,Ndi\Interfaces,LowerRange,,ethernet"]
    else:
        lines += ["HKR,,NTMPDriver,," + drv]
    return R.crlf(lines)


def driver_key(drv, index):
    name, cls, guid, hid, loader = INFS[drv]
    k = {"DevLoader": loader, "DriverDesc": drv[:-4] + " probe", "InfPath": name, "InfSection": "Probe",
         "MatchingDeviceId": hid.lower(), "ProviderName": "Retro Driver Consortium QA"}
    if loader == "*ndis":
        k["DeviceVxDs"] = drv
    else:
        k["NTMPDriver"] = drv
    return CLS + BS + cls + BS + "%04d" % index, k


def enum_values(drv, index, hw, compat=None):
    name, cls, guid, hid, loader = INFS[drv]
    v = {"HardwareID": hw, "Class": cls, "ClassGUID": guid, "Driver": cls + BS + "%04d" % index,
         "DeviceDesc": drv[:-4] + " probe", "Mfg": "Retro Driver Consortium QA", "ConfigFlags": 0}
    if compat:
        v["CompatibleIDs"] = compat
    return v


def registry(n51=False, cdrom=False):
    s = {}
    if n51:
        s[VXDKEY + r"\WKN51"] = {"StaticVxD": N51_VXD, "FullLookupProbe": 0, "LoaderTrace": 0}
    if cdrom:
        s[r"Software\Microsoft\Windows\CurrentVersion\Setup"] = {"SourcePath": "D:\\WIN98\\"}
    s[CLS + r"\WkNdisHost"] = {"": "RDC WinWDM network host (probe)", "Class": "WkNdisHost"}
    for number, (ven, dev, sub, revs, slot, drv) in enumerate(PCI):
        key, values = driver_key(drv, 90 + number)
        s[key] = values
        for rev in revs:
            hw = r"PCI\VEN_%s&DEV_%s&SUBSYS_%s&REV_%s,PCI\VEN_%s&DEV_%s&SUBSYS_%s" % (ven, dev, sub, rev, ven, dev, sub)
            compat = r"PCI\VEN_%s&DEV_%s&REV_%s,PCI\VEN_%s&DEV_%s" % (ven, dev, rev, ven, dev)
            for form in ("VEN_%s&DEV_%s&SUBSYS_%s&REV_%s" % (ven, dev, sub, rev), "VEN_%s&DEV_%s" % (ven, dev)):
                s[r"Enum\PCI\%s\BUS_00&DEV_%02X&FUNC_00" % (form, slot)] = enum_values(drv, 90 + number, hw, compat)
    for number, (node, drv) in enumerate(((r"Root\*PR98ANC\0000", "PR98ANC.SYS"), (r"Root\*PR98NAM\0000", "PR98NAM.SYS"))):
        key, values = driver_key(drv, 90 + number)
        s[key] = values
        s["Enum" + BS + node] = enum_values(drv, 90 + number, node.split(BS)[1])
    key, values = driver_key("PR98MINI.SYS", 90)
    s[key] = values
    s[key + r"\NDIS"] = {"LogDriverName": "PR98MINI", "MajorNdisVersion": b"\x05", "MinorNdisVersion": b"\x00"}
    s[key + r"\Ndi"] = {"DeviceID": r"PR98\CHILD"}
    s[key + r"\Ndi\Interfaces"] = {"DefUpper": "ndis3", "DefLower": "ethernet", "UpperRange": "ndis3",
                                  "LowerRange": "ethernet"}
    s[r"Enum\PR98\CHILD\0000"] = enum_values("PR98MINI.SYS", 90, r"PR98\CHILD")
    s[r"Software\Microsoft\Windows\CurrentVersion\Run"] = {"Pr98Read": r"C:\WINDOWS\COMMAND.COM /C C:\WWRUN.BAT"}
    lines = ["REGEDIT4", ""]
    for key, values in s.items():
        lines.append("[HKEY_LOCAL_MACHINE" + BS + key + "]")
        for name, value in values.items():
            if isinstance(value, bytes):
                data = "hex:" + ",".join("%02x" % c for c in value)
            else:
                data = "dword:%08x" % value if isinstance(value, int) else json.dumps(value)
            lines.append(("@=%s" % data) if name == "" else '"%s"=%s' % (name, data))
        lines.append("")
    return R.crlf(lines)


BUS = r"BUS_00&DEV_07"


def batch(standby=True):
    ex = []
    for name, key in (("EPCI", r"Enum\PCI"), ("EROOT", r"Enum\Root\*PR98ANC"), ("ENAM", r"Enum\Root\*PR98NAM"),
                      ("CWK", CLS + r"\WkNdisHost"), ("CSYS", CLS + r"\System\0090"), ("ECH", r"Enum\PR98"), ("CNET", CLS + r"\Net\0090")):
        ex.append(r'start /w regedit /e A:\%%B%%%s.REG "HKEY_LOCAL_MACHINE\%s"' % (name, key))
    pc = r"C:\PR98CM.EXE"
    walk = " /walk " + BUS + " /walk PR98"
    r6 = [":R6",
          r"%s /sleep 30%s >A:\R6A.TXT" % (pc, walk),
          r"%s /disable %s >A:\R6B.TXT" % (pc, BUS),
          r"%s /sleep 12%s >A:\R6C.TXT" % (pc, walk),
          r"%s /enable %s >A:\R6D.TXT" % (pc, BUS),
          r"%s /sleep 20%s >A:\R6E.TXT" % (pc, walk),
          r"echo go>A:\STBY.FLG",
          (r"%s /standby >A:\R6F.TXT" % pc) if standby else r"echo skipped>A:\R6F.TXT",
          r"%s /sleep 25%s >A:\R6G.TXT" % (pc, walk),
          r"echo go>A:\DEL.FLG",
          r"%s /sleep 45%s >A:\R6H.TXT" % (pc, walk),
          r"%s /sleep 45%s >A:\R6I.TXT" % (pc, walk),
          r"echo DONE>A:\DONE3.TXT"]
    lines = ["@echo off", "set B=1", r"if exist A:\GO.FLG set B=2", r"if exist A:\GO3.FLG set B=3",
             r"echo started>A:\RUN%B%.RUN", "if %B%==3 goto R6",
             r"C:\WWCMST.EXE /sleep 30 >A:\CM%B%.TXT"] + ex + [r"echo DONE>A:\DONE%B%.TXT", "goto END"] + r6 + [":END"]
    return R.crlf(lines)


def files(w120, n51=False, standby=True):
    out = {}
    for name in SYSFILES:
        out[PR98_DIR + "/" + name] = (PAY / name).read_bytes()
    for name in DRIVERS:
        out["/WINDOWS/SYSTEM32/DRIVERS/" + name] = (PAY / name).read_bytes()
        out["/WINDOWS/SYSTEM/" + name] = (PAY / name).read_bytes()
    if w120 or n51:
        for p in sorted((PAY / ("w120n" if n51 else "w120")).rglob("*")):
            if p.is_file():
                out["/WINDOWS/SYSTEM/WKW120/" + p.name] = p.read_bytes()
    if n51:
        for p in sorted((PAY / "n51").rglob("*")):
            if p.is_file():
                out["/WINDOWS/SYSTEM/WKN51/" + p.name] = p.read_bytes()
    for drv, row in INFS.items():
        out["/WINDOWS/INF/" + row[0]] = inf(drv)
    out["/WWCMST.EXE"] = (PAY / "WWCMST.EXE").read_bytes()
    out["/PR98CM.EXE"] = (PAY / "PR98CM.EXE").read_bytes()
    out["/WWRUN.BAT"] = batch(standby)
    return out


def prepare(raw, staged, w120):
    from pyfatfs.PyFatFS import PyFatFS
    offset, _ = R.partition(raw)
    with PyFatFS(str(raw), offset=offset) as fs:
        for folder in (PR98_DIR, "/WINDOWS/SYSTEM32", "/WINDOWS/SYSTEM32/DRIVERS", "/WINDOWS/SYSTEM/WKW120",
                       "/WINDOWS/SYSTEM/WKN51"):
            if not fs.exists(folder):
                fs.makedir(folder)
        for path, payload in staged.items():
            R.fat_put(fs, path, payload)
        ini = fs.readbytes("/WINDOWS/SYSTEM.INI")
        entry = ("device=" + VXD).encode("ascii") + b"\r\n"
        if w120:
            entry = ("device=" + W120_VXD).encode("ascii") + b"\r\n" + entry
        import re
        ini, n = re.subn(rb"^\[386Enh\][ \t]*\r?\n", lambda m: m[0] + entry, ini, count=1, flags=re.I | re.M)
        if not n:
            raise ValueError("no [386Enh] in SYSTEM.INI")
        fs.writebytes("/WINDOWS/SYSTEM.INI", ini)


def qemu_args(a, overlay, disk, boot, tag):
    return qemu_args_cd(a, overlay, disk, boot, tag, getattr(a, "cdrom", None))


def qemu_args_cd(a, overlay, disk, boot, tag, cdrom):
    args = [str(a.qemu), "-machine", "pc,usb=off", "-cpu", "pentium3", "-m", "256", "-rtc", "base=localtime",
            "-nic", "none", "-vga", "std", "-display", "none", "-monitor", "none", "-boot", "a" if boot else "c",
            "-no-reboot", "-qmp", "tcp:127.0.0.1:%d,server=on,wait=off" % a.port,
            "-serial", "file:" + str(a.run / (tag + "-com1.log")),
            "-debugcon", "file:" + str(a.run / (tag + "-debug.log")), "-global", "isa-debugcon.iobase=0xe9",
            "-drive", "file=%s,format=qcow2,if=ide,index=0" % overlay]
    if boot:
        args += ["-drive", "file=%s,format=raw,if=floppy,index=0,readonly=on" % boot,
                 "-drive", "file=%s,format=raw,if=floppy,index=1,cache=writethrough" % disk]
    else:
        args += ["-drive", "file=%s,format=raw,if=floppy,index=0,cache=writethrough" % disk,
                 "-device", "edu,addr=0x5", "-device", "pci-testdev,addr=0x6", "-device", "pvpanic-pci,addr=0x7,id=pvp7",
                 "-device", "edu,addr=0x9",
                 "-d", "cpu_reset,guest_errors"]
    if cdrom:
        args += ["-drive", "file=%s,media=cdrom,readonly=on,if=ide,index=2" % cdrom]
    (a.run / (tag + "-command.txt")).write_text(subprocess.list2cmdline(args) + "\n", encoding="ascii")
    out = (a.run / (tag + "-qemu.log")).open("wb")
    return subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT), out


def r6_host(a, q, disk, state, log):
    """The host's steps of boot 3, taken when the guest's batch writes its flag files: STBY.FLG (the guest asks for
    standby: wait for QEMU's run state 'suspended', then system_wakeup) and DEL.FLG (device_del of the bus probe's
    function, then device_add of it when QEMU has removed it)."""
    def note(text):
        print("R6HOST " + text, flush=True)
        log.append(text)

    def status():
        try:
            return q.qmp(a.port, "query-status", timeout=10).get("status", "?")
        except Exception as err:
            return "error %s" % err

    def shot(name):
        try:
            q.shot(a.port, str(a.run / (name + ".png")), str(a.run / "desk.ppm"))
        except Exception:
            pass

    def present():
        try:
            return any(d.get("name") == "pvp7" for d in q.qmp(a.port, "qom-list", {"path": "/machine/peripheral"}))
        except Exception:
            return None
    if "stby" not in state and R.fget(disk, "STBY.FLG").strip():
        state["stby"] = True
        note("standby flag seen; run state %s" % status())
        seen = []
        for _ in range(60):
            time.sleep(2)
            st = status()
            if not seen or seen[-1] != st:
                seen.append(st)
            if st == "suspended":
                break
        note("run states after the request: %s" % ",".join(seen))
        shot("r6-standby")
        if seen and seen[-1] == "suspended":
            time.sleep(8)
            try:
                q.qmp(a.port, "system_wakeup", timeout=10)
                note("system_wakeup sent")
            except Exception as err:
                note("system_wakeup refused: %s" % err)
            for _ in range(30):
                time.sleep(2)
                if status() == "running":
                    break
            note("run state after the wake: %s" % status())
            shot("r6-wake")
        else:
            note("the guest never reached standby within 120 s")
    if "del" not in state and R.fget(disk, "DEL.FLG").strip():
        state["del"] = True
        note("device_del flag seen; present %s" % present())
        try:
            note("device_del: %s" % (q.qmp(a.port, "device_del", {"id": "pvp7"}, timeout=10, allow_error=True),))
        except Exception as err:
            note("device_del failed: %s" % err)
        gone = False
        for _ in range(15):
            time.sleep(2)
            if present() is False:
                gone = True
                break
        note("function removed by the guest: %s" % gone)
        shot("r6-after-del")
        if gone:
            time.sleep(5)
            try:
                note("device_add: %s" % (q.qmp(a.port, "device_add", {"driver": "pvpanic-pci", "id": "pvp7", "addr": "0x7"},
                                              timeout=10, allow_error=True),))
            except Exception as err:
                note("device_add failed: %s" % err)
            time.sleep(10)
            shot("r6-after-add")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("system", choices=["98se", "me"])
    p.add_argument("--w120", action="store_true")
    p.add_argument("--base", required=True, type=Path)
    p.add_argument("--run", required=True, type=Path)
    p.add_argument("--qemu", required=True, type=Path)
    p.add_argument("--port", required=True, type=int)
    p.add_argument("--prepare", action="store_true")
    p.add_argument("--r6", action="store_true", help="a third start: parent stop and start, standby, device_del, device_add")
    p.add_argument("--nostandby", action="store_true", help="boot 3 without the standby request (a guest that hangs in it)")
    p.add_argument("--n51", action="store_true", help="stage the NDIS 5.1 supplement (and WKW120 of its build)")
    p.add_argument("--cdrom", type=Path, default=None, help="the 98 SE CD, for a networked base")
    a = p.parse_args()
    a.node = "root"
    import floppy as _floppy
    import run_wwusbd as _dos
    import qemuguest as _q
    import screens
    R.floppy = _floppy
    a.run.mkdir(parents=True, exist_ok=True)
    tool = a.qemu.with_name("qemu-img.exe")
    raw = a.run / "seed.raw"
    subprocess.run([str(tool), "convert", "-f", _q.image_format(str(tool), str(a.base)), "-O", "raw",
                    str(a.base), str(raw)], check=True)
    staged = files(a.w120, a.n51, not a.nostandby)
    prepare(raw, staged, a.w120 or a.n51)
    disk = a.run / "floppy.img"
    exports = {"CLSWK.REG": CLS + r"\WkNdisHost", "CLSSYS.REG": CLS + r"\System\0090", "CLSNET.REG": CLS + r"\Net\0090"}
    boot = R.dos_media(a, _floppy, _dos, disk, registry(a.n51, a.cdrom is not None), exports)
    overlay = a.run / "disk.qcow2"
    _q.new_overlay(str(tool), str(raw), "raw", str(overlay))
    inputs = {"system": a.system, "w120": a.w120, "n51": a.n51, "r6": a.r6, "cdrom": a.cdrom is not None,
              "base": R.digest(a.base),
              "files": {k: hashlib.sha256(v).hexdigest() for k, v in staged.items()}}
    (a.run / "inputs.json").write_text(json.dumps(inputs, indent=2) + "\n", encoding="ascii")
    print("PASS staged %s w120=%s" % (a.system, a.w120), flush=True)
    if a.prepare:
        return 0
    proc, out = R.guest_proc(a, overlay, disk, boot, "registry")
    try:
        ok = R.wait_file(a, _q, proc, disk, "DOS.OK", 240) == "PASS"
    finally:
        R.stop(a, _q, proc, out)
    if not ok:
        print("FAIL DOS registry import")
        return 2
    watch = R.watcher(a, _q, screens)
    done = 0
    plan = [1, 2, 3] if a.r6 else [1, 2]
    restarts = 0
    tags = []
    r6log = []
    while plan:
        n = plan[0]
        tag = "boot%d" % n + ("r%d" % restarts if restarts else "")
        r6state = {}
        tags.append(tag)
        proc, out = qemu_args(a, overlay, disk, None, tag)
        outcome = "timeout"
        deadline = time.monotonic() + 1200
        try:
            while time.monotonic() < deadline:
                if R.marker_status(R.fget(disk, "DONE%d.TXT" % n), "DONE") == "DONE":
                    outcome = "done"
                    break
                if proc.poll() is not None:
                    outcome = "exit"
                    break
                watch()
                if n == 3:
                    r6_host(a, _q, disk, r6state, r6log)
                time.sleep(2)
            print("%s: %s" % (tag, outcome), flush=True)
            try:
                _q.shot(a.port, str(a.run / (tag + "-end.png")), str(a.run / "desk.ppm"))
            except Exception:
                pass
        finally:
            R.stop(a, _q, proc, out)
        if outcome == "exit" and restarts < 3:
            restarts += 1            # a restart asked by Windows (QEMU runs with -no-reboot): start again
            continue
        if outcome != "done":
            break
        plan.pop(0)
        restarts = 0
        done = n
        image = _dos.Fat12(disk.read_bytes())
        if n == 1:
            image.add("GO.FLG", b"go\r\n")
            disk.write_bytes(image.img)
        elif n == 2 and a.r6:
            image.add("GO3.FLG", b"go\r\n")
            disk.write_bytes(image.img)
    fl = a.run / "floppy"
    fl.mkdir(exist_ok=True)
    for name in ["RUN1.RUN", "RUN2.RUN", "CM1.TXT", "CM2.TXT", "DONE1.TXT", "DONE2.TXT", "RUN3.RUN", "DONE3.TXT"] + [
            "R6%s.TXT" % x for x in "ABCDEFGHI"] + [
            "%d%s.REG" % (b, x) for b in (1, 2, 3) for x in ("EPCI", "EROOT", "ENAM", "CWK", "CSYS", "ECH", "CNET")]:
        data = R.fget(disk, name)
        if data:
            (fl / name).write_bytes(data.encode("latin-1"))
    for tag in tags:
        dbg = a.run / (tag + "-debug.log")
        if dbg.exists():
            lines = [l for l in dbg.read_text(errors="replace").splitlines() if l.startswith("PR98 ")]
            print("=== %s: %d PR98 lines" % (tag, len(lines)))
            for l in lines[:400]:
                print("  " + l[:200])
    for name in ("seed.raw", "disk.qcow2"):
        (a.run / name).unlink(missing_ok=True)
    if r6log:
        (a.run / "r6host.txt").write_text("\n".join(r6log) + "\n", encoding="ascii")
    return 0 if done == (3 if a.r6 else 2) else 1


if __name__ == "__main__":
    raise SystemExit(main())
