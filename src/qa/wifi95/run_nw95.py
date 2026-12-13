# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

"""run_nw95.py - lane nwifirig, record 0122: the MediaTek MT7612U Windows 7 vendor image (netr28u.sys, KMDF 1.9, Native
802.11) hosted by WINWDM.386 on Windows 95 OSR2 or the first release (route A: WKNDIS6.SYS on WKNDIS.SYS and WKNDIS95.SYS),
against QEMU's usb-mt7612u model on qemu-xhci (USB 2 ports, p3=0). Built from ndis6pci95's run_pci95.py (the 95 media,
the set-up start, the registry import, the Reading base class) with the USB device of ndis6read's run_w95rtl.py.

  run_nw95.py preflight|open|wpa2  w95osr2|w95rtm  --base DISK --boot BOOT98SE.IMG --pkg DIR --run DIR --qemu EXE [--port N]

Data does not travel on the 1.44 MB floppy: a QEMU vvfat IDE disk (FAT16, D: in MS-DOS, 8.3 names) carries WINWDM.386 and the
vendor image (1.7 MB); the floppy B: carries SETUP.REG (and CAUTO.BAT on the first release). Phases:
  setup start  MS-DOS from A: copies the files, appends [WINWDM] WdmApproximate=2 (the WDM 6.00 level) to SYSTEM.INI, imports
               SETUP.REG (the kit's StaticVxD, the kit folder, the controller's, root hubs' and device's devnodes given
               their hosted drivers, the Run entry of NWRUN.BAT); the device is NOT plugged.
  start 1      NWRUN.BAT: WKWDFX lays the KMDF 1.9 pair (the folder form: Windows 95 has no cabinet.dll) beside the kit, the
               firmware files get their long names; the guest is restarted from the Start menu.
  start 2      WINWDM.386 finds KmdfFiles; the host plugs usb-mt7612u when the xHCI controller has started; NWRUN.BAT
               exports the registry after a wait. The judge reads the debug console (port 0xE9) and the exports.
Exit: 0 every check passed, 1 a check failed, 2 not finished, 3 the guest stopped, 4 a file missing.
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import threading
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
G = os.path.join(HERE, "guests")
for sub in ("winwdm-usbd", "wkndis", "nt"):
    sys.path.insert(0, os.path.join(G, sub))
os.environ.setdefault("WKNDIS_HWID", "USB\\VID_0E8D&PID_7612")
os.environ.setdefault("WKNDIS_REV", "0100")
os.environ.setdefault("WKNDIS_INST", "000000000-0000:00:05.0-1")
os.environ.setdefault("WKNDIS_MAC", "02-76-12-AA-BB-01")
import floppy  # noqa: E402
from lifecycle import final_shutdown_evidence, halt_returned, replacement_stack
from w95_key_gate import verify_keys
import run_wkndis as R  # noqa: E402
import run_wwusbd as WW  # noqa: E402
import w95_wkndis as W  # noqa: E402
from run_pci95_orig import Reading as PciReading  # noqa: E402

HWID = os.environ["WKNDIS_HWID"]
INST = os.environ["WKNDIS_INST"]
MODEL_MAC = "02:76:12:aa:bb:01"
VENDOR_ARCHIVE_SHA256 = "96791a2ca4f3e4aa1ac1347778f905593680ac82987494c1eef76a1931649ea2"
XHCI = "PCI\\VEN_1B36&DEV_000D"
KIT = "C:\\WDMKIT"
DRV = "C:\\WINDOWS\\SYSTEM32\\DRIVERS"
# the big disk: (8.3 name on D:, where it comes from under pkg/: base/w95 | base/vendor | base/usb)
BIG = [("WINWDM.386", "w95"), ("WKNDIS.SYS", "w95"), ("WKNDIS6.SYS", "w95"), ("WKNDIS95.SYS", "w95"), ("WKNDIS95.INF", "w95"),
       ("USBD.SYS", "w95"), ("WKWDFX.EXE", "w95"), ("RDCUXHCI.SYS", "usb"), ("NETR28U.SYS", "vendor"), ("RDCCNG.SYS", "vendor"),
       ("FW7662.BIN", "vendor:FW_7662.BIN"), ("PATCH766.BIN", "vendor:PATCH_7662.BIN")]
LONG = [("FW7662.BIN", "FW_7662.BIN"), ("PATCH766.BIN", "PATCH_7662.BIN")]

# Active Win95 caption glyphs and the Start button, sampled from the
# English 640x480 rig screens. The title colors distinguish active dialogs.
JOIN_SCREEN = {
    "dhcp": (
        "..##...##..##...##..##......##...##.....##......##................",
        "..##...##..##...##..##......##...##.....##......##.##..####..#####",
        "..##...##..#######..##......######......##......##.##.##..##.###.#",
    ),
    "logon": (
        "..######...........................##........##.##............##.",
        "..##.............##................##........##...............##.",
        "..##.............##.................##..##..##................##.",
    ),
    "confirm": (
        "....####.................##........##.##............##.",
        "...##..##.........##.....##........##...............##.",
        "...##.............##......##..##..##................##.",
    ),
    "run": (
        "...##...##..##..##.#####....",
        "...######...##..##.###.##...",
        "...##...##..##..##.##..##...",
    ),
    "restart": (
        ".##......##.##..###..###..####..#######......##.......####..###.###.##.#####...#####..###......##......#####...####..#####...#####..###",
        "..####...##.##.##.##.##..##..##.##.##.##......####...##..##.##..##..##.###.##.##..##.##.##.....##......###.##.....##.###.##.##..##.##..",
        ".....##..##.##..##...##..######.##.##.##.........##..######.##..##..##.##..##.##..##..##.......##......##..##..#####.##..##.##..##.####",
    ),
    "forgot-user": (
        ".##........##.##............##...........................##...##.................................##.....##...............",
        ".##........##...............##...........................###..##.........##......................##......................",
        "..##..##..##................##...........................###..##.........##......................##......................",
    ),
    "desktop": (
        ".####...................",
        "##..##..##.............#",
        "##......##.............#",
    ),
}


def join_screen(frame):
    header = frame.split(b"\n", 3)
    if len(header) != 4 or header[:3] != [b"P6", b"640 480", b"255"]:
        return None
    stride = 640 * 3
    pixels = header[3]
    for name, pattern in JOIN_SCREEN.items():
        colors = (b"\xc0\xc7\xc8", b"\0\0\0") if name == "desktop" else (b"\0\0\xa8", b"\xff\xff\xff")
        first, *below = [b"".join(colors[c == "#"] for c in row) for row in pattern]
        at = pixels.find(first, stride * 450 if name == "desktop" else 0)
        while at != -1:
            if at % 3 == 0 and at % stride + len(first) <= stride and all(
                    pixels.startswith(row, at + y * stride) for y, row in enumerate(below, 1)):
                return name
            at = pixels.find(first, at + 1)
    return None


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


OVERLAY = [None]


def find(pkg, kind, name):
    """pkg/drop/<kind> overrides pkg/overlay/<name>/<kind> (--overlay) overrides pkg/base/<kind>; names compared without case."""
    where = [("drop", kind)]
    if kind == "w95":
        where.append(("drop", "winwdm"))      # L1's WKNDIS.SYS, WKNDIS6.SYS, WKNDIS95.SYS go to pkg/drop/winwdm for every system
    if OVERLAY[0]:
        where.append(("overlay/" + OVERLAY[0], kind))
    where.append(("base", kind))
    for root, sub in where:
        d = os.path.join(pkg, root, sub)
        if os.path.isdir(d):
            for n in os.listdir(d):
                if n.lower() == name.lower() and os.path.isfile(os.path.join(d, n)):
                    return os.path.join(d, n)
    return None


UPLOAD_SIZE = 1024 * 1024


DOWNLOAD_ACK = b"W95-DOWNLOAD-VERIFIED"


def transfer_pattern(seed):
    state = seed
    data = bytearray(UPLOAD_SIZE)
    for i in range(UPLOAD_SIZE):
        state = (state * 1664525 + 1013904223) & 0xffffffff
        data[i] = state >> 24
    return data


def upload_digest():
    return hashlib.sha256(transfer_pattern(1)).hexdigest()


def collect_upload(listener, run):
    evidence = dict(bytes=0, expected_sha256=upload_digest(), download_verified=False)
    try:
        client, _ = listener.accept()
        digest = hashlib.sha256()
        with client:
            # QEMU opens the forwarding socket at launch, before Windows joins.
            client.settimeout(3600)
            while evidence["bytes"] < UPLOAD_SIZE:
                data = client.recv(min(65536, UPLOAD_SIZE - evidence["bytes"]))
                if not data:
                    raise OSError("guest ended before the upload completed")
                if not evidence["bytes"]:
                    client.settimeout(180)
                digest.update(data)
                evidence["bytes"] += len(data)
            evidence["sha256"] = digest.hexdigest()
            if evidence["sha256"] != evidence["expected_sha256"]:
                raise OSError("guest upload digest mismatch")
            download = transfer_pattern(2)
            client.sendall(download)
            evidence["download_bytes_sent"] = len(download)
            evidence["download_sha256"] = hashlib.sha256(download).hexdigest()
            ack = bytearray()
            while len(ack) < len(DOWNLOAD_ACK):
                part = client.recv(len(DOWNLOAD_ACK) - len(ack))
                if not part:
                    break
                ack.extend(part)
            evidence["download_verified"] = ack == DOWNLOAD_ACK
    except OSError as error:
        evidence["error"] = str(error)
    with open(os.path.join(run, "upload.json"), "w", encoding="ascii") as output:
        json.dump(evidence, output)


def setup_reg(rtm):
    BS = chr(92)
    lines = ["REGEDIT4", ""]

    def key(k, **vals):
        lines.append("[HKEY_LOCAL_MACHINE" + BS + k + "]")
        for n, v in vals.items():
            lines.append('"%s"=%s' % (n, ("dword:%08x" % v) if isinstance(v, int) else json.dumps(v)))
        lines.append("")

    def node(k, desc, hwid, compat, drv):
        lines.extend(["[HKEY_LOCAL_MACHINE\\Enum\\%s]" % k, '"Class"="USB"', '"Driver"="%s"' % drv.replace("\\", "\\\\"),
                      '"DeviceDesc"="%s"' % desc, '"Mfg"="QEMU"', '"HardwareID"="%s"' % hwid.replace("\\", "\\\\"),
                      '"CompatibleIDs"="%s"' % compat.replace("\\", "\\\\"), '"ConfigFlags"=hex:00,00,00,00', ""])

    def cls(n, image):
        k = "System\\CurrentControlSet\\Services\\Class\\USB\\%04d" % n
        lines.extend(["[HKEY_LOCAL_MACHINE\\%s]" % k, '"DriverDesc"="%s hosted by WINWDM (RDC)"' % image, '"DevLoader"="*WDMKIT"',
                      '"NTMPDriver"="%s"' % image, ""])
    key("System\\CurrentControlSet\\Services\\VxD\\WDMKIT", StaticVxD=KIT + "\\WINWDM.386")
    key("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit", InstallLocation=KIT)
    key("Software\\Microsoft\\Windows\\CurrentVersion\\Run", NwRun="C:\\WINDOWS\\COMMAND.COM /C C:\\NWRUN.BAT")
    lines.extend(["[HKEY_LOCAL_MACHINE\\System\\CurrentControlSet\\Services\\Class\\USB]", '@="Universal serial bus controller"',
                  '"Icon"="-20"', ""])
    cls(0, "rdcuxhci.sys")
    cls(1, "rdcuxhci.sys")
    cls(2, "netr28u.sys")
    parent = XHCI + "\\BUS_00&DEV_05&FUNC_00"
    node(parent, "QEMU xHCI host controller (RDC)",
         XHCI + "&SUBSYS_11001AF4&REV_01," + XHCI + "&SUBSYS_11001AF4," + XHCI + "&REV_01," + XHCI,
         XHCI + "&REV_01," + XHCI + ",PCI\\VEN_1B36&CC_0C0330,PCI\\VEN_1B36&CC_0C03,PCI\\VEN_1B36,PCI\\CC_0C0330,PCI\\CC_0C03",
         "USB\\0000")
    for hub in [W.ROOT_HUB + "\\0", W.ROOT_HUB + "\\%08X&0" % W.fnv1a(parent)]:
        node(hub, "USB 3 Root Hub (RDC)", W.ROOT_HUB, W.ROOT_HUB, "USB\\0001")
    node(HWID + "\\" + INST, "MediaTek MT7612U (RDC emulated)", HWID + "&REV_" + W.NET_REV + "," + HWID,
         "USB\\Class_ff&SubClass_ff,USB\\Class_ff", "USB\\0002")
    return "\n".join(lines) + "\n"


def autoexec(rtm, approx=2, join=False):
    L = ["@ECHO OFF", "C:", "ECHO ##SETUP nw95## > COM1",
         "MD C:\\WINDOWS\\SYSTEM32", "MD C:\\WINDOWS\\SYSTEM32\\DRIVERS", "MD " + KIT, "MD C:\\WDFTEST", "MD C:\\WDFTEST\\PAIR",
         "SET NWPKG="] + [
             "IF EXIST %s:\\NWPKG.TAG SET NWPKG=%s:" % (drive, drive)
             for drive in "DEFGHI"
         ] + ["IF NOT '%NWPKG%'=='' GOTO PKG", "ECHO ##NO_PACKAGE## > COM1", "GOTO FINISHED",
              ":PKG", "DIR %NWPKG% > COM1"]
    for n in ("WINWDM.386", "WKNDIS.SYS", "WKNDIS6.SYS", "WKNDIS95.SYS", "WKNDIS95.INF", "USBD.SYS", "RDCCNG.SYS"):
        L.append("COPY %%NWPKG%%\\%s %s\\%s" % (n, KIT, n))
    for n in ("RDCUXHCI.SYS", "NETR28U.SYS", "RDCCNG.SYS", "FW7662.BIN", "PATCH766.BIN"):
        L.append("COPY %%NWPKG%%\\%s %s\\%s" % (n, DRV, n))
    for n in ("WKWDFX.EXE",):
        L.append("COPY %%NWPKG%%\\%s C:\\WDFTEST\\%s" % (n, n))
    for n in ("WDFLDR.SYS", "WDF01000.SYS"):
        L.append("COPY %%NWPKG%%\\PAIR\\%s C:\\WDFTEST\\PAIR\\%s" % (n, n))
    L.append("COPY %NWPKG%\\NWRUN.BAT C:\\NWRUN.BAT")
    if join:
        L += ["MD C:\\WINDOWS\\WINWDM", "MD " + W.NDIS_DIR,
              "COPY %NWPKG%\\WKNDIS95.INF " + W.NDIS_DIR, "COPY %NWPKG%\\WKNDIS95.SYS " + W.NDIS_DIR,
              "COPY %NWPKG%\\NWJOIN95.EXE " + KIT,
              "COPY %NWPKG%\\NWUPLOAD.EXE " + KIT]
    L += ["ECHO.>>C:\\WINDOWS\\SYSTEM.INI", "ECHO [WINWDM]>>C:\\WINDOWS\\SYSTEM.INI", "ECHO WdmApproximate=%d>>C:\\WINDOWS\\SYSTEM.INI" % approx]
    if rtm:
        # the first release's disk REGEDIT refuses the boot floppy's DOS: import at the first start from the disk
        L += ["IF EXIST C:\\REG.DON DEL C:\\REG.DON", "IF EXIST C:\\WINDOWS\\WDMKIT.REG DEL C:\\WINDOWS\\WDMKIT.REG",
              "COPY B:\\SETUP.REG C:\\SETUP.REG", "COPY B:\\CAUTO.BAT C:\\AUTOEXEC.BAT", "TYPE C:\\AUTOEXEC.BAT > COM1"]
    else:
        L.append("C:\\WINDOWS\\REGEDIT.EXE /L:C:\\WINDOWS\\SYSTEM.DAT /R:C:\\WINDOWS\\USER.DAT B:\\SETUP.REG")
    L += ["DIR " + KIT + " > COM1", "DIR " + DRV + " > COM1", "DIR C:\\WDFTEST > COM1", "TYPE C:\\WINDOWS\\SYSTEM.INI > COM1", "ECHO ##DONE## > COM1", ":FINISHED"]
    return "\n".join(L) + "\n"


def disk_autoexec():
    rr = "REGEDIT.EXE /L:SYSTEM.DAT /R:USER.DAT"
    return "\n".join(["@ECHO OFF", "IF EXIST C:\\REG.DON GOTO end", "ECHO RD REG import>COM1", "CD \\WINDOWS",
                      "IF EXIST WDMKIT.REG DEL WDMKIT.REG", rr + " C:\\SETUP.REG",
                      "ECHO done>C:\\REG.DON", "ECHO RD REG end>COM1", ":end"]) + "\n"


def nwrun(wait, join=False):
    q = lambda k: '"HKEY_LOCAL_MACHINE\\' + k + '"'   # noqa: E731
    L = ["@ECHO OFF", "IF EXIST B:\\LAID.TXT GOTO second", "ECHO started> B:\\RUN1.TXT", "VER > B:\\VER1.TXT",
         "C:\\WDFTEST\\WKWDFX.EXE install C:\\WDFTEST\\PAIR " + KIT + "\\WKWDF > B:\\X9.TXT",
         "ECHO errorlevel-after-install-9>> B:\\X9.TXT", "IF ERRORLEVEL 1 ECHO nonzero>> B:\\X9.TXT",
         "C:\\WDFTEST\\WKWDFX.EXE verify " + KIT + "\\WKWDF >> B:\\X9.TXT", "DIR " + KIT + "\\WKWDF /B > B:\\DIR1.TXT"]
    for s, l in LONG:
        L.append("REN %s\\%s %s" % (DRV, s, l))
    L += ["DIR " + DRV + " > B:\\DRV1.TXT",
          "START /W REGEDIT /E B:\\KIT.REG " + q("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"),
          "START /W REGEDIT /E B:\\K9.REG " + q("System\\CurrentControlSet\\Control\\Wdf"),
          "ECHO DONE> B:\\LAID.TXT", "GOTO end", ":second", "ECHO started> B:\\RUN2.TXT", "VER > B:\\VER2.TXT"]
    if not join:
        L += ["PING -n %d 127.0.0.1 > NUL" % wait] + exports()
    return "\n".join(L + [":end", ""])


def exports():
    q = lambda k: '"HKEY_LOCAL_MACHINE\\' + k + '"'   # noqa: E731
    return ["START /W REGEDIT /E B:\\ENUMUSB.REG " + q("Enum\\USB"),
          "START /W REGEDIT /E B:\\ENUMPCI.REG " + q("Enum\\PCI\\VEN_1B36&DEV_000D"),
          "START /W REGEDIT /E B:\\ENUMWKN.REG " + q("Enum\\WKNDIS"),
          "START /W REGEDIT /E B:\\SVC.REG " + q("System\\CurrentControlSet\\Services\\Class\\Net"),
          "DIR " + KIT + "\\WKWDF /B > B:\\DIR2.TXT", "ECHO DONE> B:\\DONE2.TXT"]


def join_batch(leg, ssid, psk):
    key = "-" if leg == "open" else psk
    helper = KIT + "\\NWJOIN95.EXE"
    return "\n".join(["@ECHO OFF", "ECHO started> B:\\JSTART.TXT",
                      "IF NOT EXIST " + helper + " GOTO missing",
                      "ECHO present> B:\\JEXE.TXT", "START /W %s %s %s" % (helper, ssid, key),
                      "IF EXIST C:\\WPA95.LOG COPY C:\\WPA95.LOG B:\\WPA95.TXT > NUL",
                      "ECHO returned> B:\\JEXIT.TXT",
                      "GOTO export", ":missing",
                      "ECHO missing> B:\\JMISS.TXT", ":export"] + exports() + [""])


class Reading(W.W95Reading):
    def __init__(self, a):
        super().__init__(a, R.say, R.Guest, R.crlf, WW)
        self.rtm = a.system == "w95rtm"
        self.join = a.leg != "preflight"
        self.restarts = []
        self.plugged = False
        self.lifecycle = {}
        self.replugged = False

    wizard = PciReading.wizard
    network_setup = PciReading.network_setup

    def stage_big(self):
        big = os.path.join(self.run, "bigdisk")
        os.makedirs(os.path.join(big, "PAIR"), exist_ok=True)
        pkg = self.a.pkg
        with open(os.path.join(big, "NWPKG.TAG"), "wb") as marker:
            marker.write(b"nwifi package\r\n")
        payload = BIG + ([(name, "w95") for name in ("NWJOIN95.EXE", "NWUPLOAD.EXE")] if self.join else [])
        for n, src in payload:
            kind, _, real = src.partition(":")
            p = find(pkg, kind, real or n)
            if not p:
                raise SystemExit("missing %s/%s" % (kind, real or n))
            shutil.copyfile(p, os.path.join(big, n))
        for n in ("WDFLDR.SYS", "WDF01000.SYS"):
            p = find(pkg, "w95/PAIR", n)
            if not p:
                raise SystemExit("missing PAIR/" + n)
            shutil.copyfile(p, os.path.join(big, "PAIR", n))
        with open(os.path.join(big, "NWRUN.BAT"), "wb") as f:
            f.write(R.crlf(nwrun(self.a.wait, self.join)))
        return big

    def media(self):
        a, work = self.a, self.run
        fs = WW.Fat12(open(a.boot, "rb").read())
        for n in WW.BOOT_DROP:
            fs.delete(n)
        fs.add("AUTOEXEC.BAT", R.crlf(autoexec(self.rtm, a.approx, self.join)))
        fs.add("CONFIG.SYS", R.crlf("FILES=30\n"))
        boot = os.path.join(work, "boot-a.img")
        with open(boot, "wb") as f:
            f.write(fs.img)
        stage = os.path.join(work, "floppy-files")
        os.makedirs(stage, exist_ok=True)
        files = []
        extra = {"SETUP.REG": setup_reg(self.rtm)}
        if self.rtm:
            extra["CAUTO.BAT"] = disk_autoexec()
        for n, t in extra.items():
            p = os.path.join(stage, n)
            with open(p, "wb") as f:
                f.write(R.crlf(t))
            files.append(p)
        data = os.path.join(work, "data-b.img")
        floppy.make(data, files, label="NW95")
        tstage = os.path.join(work, "test-files")
        os.makedirs(tstage, exist_ok=True)
        p = os.path.join(tstage, "KEEP.TXT")
        with open(p, "wb") as f:
            f.write(b"x\r\n")
        test = os.path.join(work, "test-b.img")
        test_files = [p]
        if self.join:
            # The automated evidence files replace the old modal proof windows.
            proof = os.path.join(tstage, "PROOFDON.TXT")
            Path(proof).write_bytes(b"automated evidence\r\n")
            test_files.append(proof)
            join = os.path.join(tstage, "JOIN.BAT")
            with open(join, "wb") as f:
                f.write(R.crlf(join_batch(a.leg, a.ssid, a.psk)))
            test_files.append(join)
        floppy.make(test, test_files, label="NW95T")
        return boot, data, test

    def device(self):
        trace = os.path.join(self.run, "mt7612u-replug.txt" if self.replugged else "mt7612u.txt").replace("\\", "/")
        device = "usb-mt7612u,id=dev1,netdev=n0,bus=xh.0,port=1,mac=%s,ssid=%s,trace=%s" % (MODEL_MAC, self.a.ssid, trace)
        if self.a.leg == "wpa2":
            device += ",wpa2=on,psk=" + self.a.psk
        return device

    def qemu_args(self, disk, boot, data, big, endpoint=None):
        net = "user,id=n0,restrict=on"
        if endpoint is not None:
            net += ",guestfwd=tcp:10.0.2.100:8765-tcp:127.0.0.1:%d" % endpoint
        return W.W95_ARGS + ["-drive", "file=%s,format=qcow2,if=ide,index=0" % disk, "-boot", "a",
                             "-drive", "file=%s,format=raw,if=floppy,index=0" % boot,
                             "-drive", "file=%s,format=raw,if=floppy,index=1" % data,
                             "-drive", "if=ide,index=1,driver=vvfat,dir=%s,fat-type=16,snapshot=on" % big.replace("\\", "/"),
                             "-device", "qemu-xhci,id=xh,addr=0x5,p2=4,p3=0", "-netdev", net,
                             "-object", "filter-dump,id=fd0,netdev=n0,file=" + os.path.join(self.run, "net.pcap").replace("\\", "/"),
                             "-serial", "file:" + os.path.join(self.run, "com1.log"),
                             "-debugcon", "file:" + os.path.join(self.run, "debugcon.log")]

    def go(self):
        a = self.a
        os.makedirs(self.run, exist_ok=True)
        boot, data, self.test = self.media()
        big = self.stage_big()
        disk = os.path.join(self.run, "disk.qcow2")
        qimg = os.path.join(os.path.dirname(a.qemu), "qemu-img.exe")
        subprocess.run([qimg if os.path.exists(qimg) else "qemu-img", "create", "-q", "-f", "qcow2", "-b",
                        os.path.abspath(a.base), "-F", "raw", disk], check=True)
        self.say(self.run, "overlay on %s" % a.base)
        with socket.socket() as listener:
            endpoint = None
            if self.join:
                listener.bind(("127.0.0.1", a.port + 1))
                listener.listen(1)
                endpoint = listener.getsockname()[1]
                threading.Thread(target=collect_upload, args=(listener, self.run), daemon=True).start()
            return self.run_guest(disk, boot, data, big, endpoint)

    def run_guest(self, disk, boot, data, big, endpoint):
        self.g = self.Guest(self.a.qemu, self.qemu_args(disk, boot, data, big, endpoint), self.run, self.a.port)
        rc = 2
        try:
            rc = self.steps()
        except Exception as e:
            self.say(self.run, "rig error: %r" % e)
        finally:
            if self.join and self.stop_screen():
                rc = 3
            self.shot("end")
            self.g.quit()
            self.say(self.run, "QEMU ended")
            out = os.path.join(self.run, "floppy")
            os.makedirs(out, exist_ok=True)
            try:
                for name, _, _, _ in floppy.entries(self.test)[1]:
                    if name.upper().endswith((".TXT", ".REG")):
                        with open(os.path.join(out, name), "wb") as f:
                            f.write(floppy.get(self.test, name))
            except Exception as e:
                self.say(self.run, "test floppy unreadable: %s" % e)
            for f in (disk,):
                try:
                    os.remove(f)
                except OSError:
                    pass
        return rc

    def stop_screen(self):
        try:
            screen = "\n".join(self.g.q.text(os.path.join(self.run, "vram.bin")))
        except Exception:
            return False
        if not re.search(r"fatal exception|Windows protection error|STOP: 0x", screen, re.I):
            return False
        with open(os.path.join(self.run, "stop-screen.txt"), "w") as f:
            f.write(screen)
        return True

    def stop_code(self, ok):
        return 3 if ok is None else 2

    def plug(self):
        dev = self.device().split(",")
        props = dict(p.split("=", 1) for p in dev[1:])
        # QMP requires a JSON boolean for the MT7612U WPA2 switch.
        if props.get("wpa2") == "on":
            props["wpa2"] = True
        self.g.q.cmd("device_add", driver=dev[0], **props)
        self.plugged = True
        self.say(self.run, "usb-mt7612u plugged")

    def steps(self):
        q = self.g.q
        com1 = os.path.join(self.run, "com1.log")
        if self.rtm:
            for _ in range(3):
                time.sleep(20)
                if b"##SETUP" in open(com1, "rb").read():
                    break
                self.k("ret")
        ok = self.wait_for(lambda: re.search(b"##(?:DONE|NO_PACKAGE)##", open(com1, "rb").read()), 900, "the set-up start's ##DONE##")
        if not ok:
            return self.stop_code(ok)
        if ok.group() == b"##NO_PACKAGE##":
            self.say(self.run, "package marker NWPKG.TAG was not found on drives D: through I:")
            return 4
        self.shot("setup-done")
        q.hmp("eject -f floppy0")
        q.hmp("eject -f floppy1")
        q.hmp("system_reset")
        time.sleep(2)
        q.hmp("change floppy1 %s raw" % self.test.replace("\\", "/"))
        self.say(self.run, "set-up start done; floppies out, test floppy in B:, reset")
        ok = self.wait_for(lambda: self.floppy_has("LAID.TXT") or "KeBugCheckEx" in self.dbg(), 1500, "start 1's LAID.TXT (WKWDFX lay step)")
        if not ok:
            return self.stop_code(ok)
        if "KeBugCheckEx" in self.dbg():
            self.say(self.run, "WINWDM bug check on the debug console during start 1")
            time.sleep(5)
            return 3
        self.shot("laid")
        time.sleep(10)
        self.restarts.append(("restart-1", len(self.dbg())))
        self.k("ctrl-esc", "u", "alt-r", "ret", wait=3)
        self.say(self.run, "restart for start 2")
        x = re.escape(XHCI)
        ok = self.wait_for(lambda: re.search(r"^WINWDM PnP: %s\\[^:\n]*: START_DEVICE 0000" % x, self.dbg()[self.restarts[0][1]:], re.M),
                           1500, "the xHCI controller's START_DEVICE in start 2")
        if not ok:
            return self.stop_code(ok)
        self.plug()
        if self.join:
            return self.join_steps()
        ok = self.wait_for(lambda: self.floppy_has("DONE2.TXT"), 1800, "start 2's DONE2.TXT (registry exports)")
        if not ok:
            return self.stop_code(ok)
        self.step("exports-done", 5)
        time.sleep(30)
        return 0

    def join_steps(self):
        ok = self.wait_for(lambda: W.ADAPTER_CREATED.search(self.dbg().replace("\r", ""))
                           or "KeBugCheckEx" in self.dbg(), 300, "the WKNDIS adapter devnode")
        if not ok:
            return self.stop_code(ok)
        if "KeBugCheckEx" in self.dbg():
            return 3
        self.wizard()
        self.restarted_early = False
        self.network_setup(change_floppy=False)
        if self.restarted_early:
            restart_at = self.restart_seen_from
        else:
            ok = self.wait_for(lambda: self.active_window() == "restart", 300,
                               "System Settings Change restart confirmation")
            if not ok:
                return self.stop_code(ok)
            restart_at = len(self.dbg())
            self.shot("restart-ask")
            self.k("alt-y")
            self.say(self.run, "confirmed the restart after TCP/IP binding")
        self.restarts.append(("after-network-setup", restart_at))
        # After a reboot QEMU keeps the USB device present. The host must
        # admit the adapter again before the supplicant can open its door.
        ok = self.wait_for(lambda: "wkndis: adapter ready" in self.dbg()[restart_at:],
                           300, "the hosted adapter after TCP/IP setup")
        if not ok:
            return self.stop_code(ok)
        ok = self.launch_join()
        if not ok:
            return self.stop_code(ok)
        # Under -icount the guest clock can advance much more slowly than
        # the host clock. Allow for the helper's bounded guest-side waits.
        ok = self.wait_for(lambda: self.floppy_has("DONE2.TXT"),
                           1200, "Wi-Fi probes, leave/rejoin, and final registry exports")
        if not ok:
            return self.stop_code(ok)
        self.retire_replug_shutdown()
        return 0

    def retire_replug_shutdown(self):
        before = self.dbg()
        normalized = before.replace("\r", "")
        children = W.ADAPTER_CREATED.findall(normalized)
        instances = re.findall(r"^w95gate initialize ([0-9a-f]+) [0-9a-f]+$", normalized, re.M)
        numbers = W.ADAPTER_READY.findall(normalized)
        observer = self.a.evidence == "observer"
        if not children or not numbers or (observer and not instances):
            return
        removed_instance = instances[-1] if observer else None
        old_number = numbers[-1]
        q = self.g.q
        q.cmd("device_del", id="dev1")
        detached = self.wait_for(lambda: all(item["name"] != "dev1" for item in
                                             q.cmd("qom-list", path="/machine/peripheral")),
                                 30, "QEMU model USB detach")
        if not detached:
            return
        retired = self.wait_for(lambda: W.old_adapter_retired(
            self.dbg()[len(before):].replace("\r", ""), children[-1]),
            180, "native USB and adapter retirement")
        removed = self.dbg()[len(before):]
        self.lifecycle["unplug"] = bool(retired)
        if observer:
            self.lifecycle["unplug_halt"] = halt_returned(removed.replace("\r", ""), removed_instance)
        self.lifecycle["unplug_trace"] = len(before)
        if not retired or (observer and not self.lifecycle["unplug_halt"]):
            return
        # Give native PnP and KMDF time to settle after the removal completes.
        time.sleep(15)
        replug_at = len(self.dbg())
        self.replugged = True
        self.plug()
        def replacement():
            fresh = self.dbg()[replug_at:].replace("\r", "")
            return replacement_stack(fresh, HWID, old_number, observer)

        self.lifecycle["replug_trace"] = replug_at
        instance = self.wait_for(replacement, 450, "replugged vendor image and adapter")
        self.lifecycle["replug"] = False
        if not instance:
            return
        node, number, handle = instance
        self.lifecycle.update(replug_node=node, replug_number=number, replug_instance=handle)
        self.say(self.run, "replugged miniport on " + node)
        # Keep running past the former CONFIGMG deadline before requesting shutdown.
        time.sleep(31)
        self.lifecycle["replug"] = replacement() == instance
        if not self.lifecycle["replug"]:
            return
        self.say(self.run, "replugged miniport remained started for 31 seconds")
        self.final_shutdown(node, handle)

    def shutdown_dialog_seen(self):
        try:
            log = floppy.get(self.test, "SHUTUI.TXT").decode("ascii")
        except (OSError, ValueError, KeyError):
            return False
        events = log.splitlines()
        return bool(events and events[-1].startswith("shown "))

    def final_shutdown(self, node, handle):
        shutdown_at = len(self.dbg())
        self.lifecycle["shutdown_trace"] = shutdown_at
        def fresh():
            return self.dbg()[shutdown_at:].replace("\r", "")

        dialog_seen = self.shutdown_dialog_seen
        for attempt in range(3):
            if dialog_seen():
                break
            if attempt == 0:
                self.k("ctrl-esc", wait=3)
            elif attempt == 1:
                self.k("esc", "ctrl-esc", wait=3)
            else:
                self.k("esc", "meta_l", wait=3)
            self.k("u", wait=2)
            if self.wait_for(dialog_seen, 12, "Shut Down Windows dialog"):
                break
        self.lifecycle["shutdown_dialog"] = dialog_seen()
        if not self.lifecycle["shutdown_dialog"]:
            self.shot("shutdown-dialog-missing")
            return
        self.shot("shutdown-dialog")
        # The one-shot watcher closes its console before confirmation.
        time.sleep(2)
        self.k("alt-s", "ret", wait=2)

        poweroff = False
        deadline = time.monotonic() + 150
        while True:
            poweroff = self.g.status() == "shutdown" or poweroff
            evidence = final_shutdown_evidence(fresh(), node, handle, poweroff)
            if all(evidence.values()) or poweroff or time.monotonic() >= deadline:
                break
            time.sleep(3)
        self.lifecycle.update(evidence, shutdown_poweroff=poweroff)
        self.say(self.run, "final shutdown: " + str(evidence))
        self.shot("shutdown")

    def active_window(self):
        screen = os.path.join(self.run, "join-screen.ppm")
        self.g.q.cmd("screendump", filename=screen)
        with open(screen, "rb") as f:
            return join_screen(f.read())

    def launch_join(self):
        user_sent = False
        password_confirmed = False

        def reach_desktop():
            nonlocal user_sent, password_confirmed
            active = self.active_window()
            if active == "dhcp":
                self.shot("join-dhcp")
                self.k("alt-n", wait=2)
            elif active == "forgot-user":
                self.shot("join-forgot-user")
                self.k("ret")
                user_sent = False
            elif active == "logon" and not user_sent:
                self.shot("join-logon")
                self.t("rdc")
                self.k("ret")
                user_sent = True
            elif active == "confirm" and not password_confirmed:
                self.shot("join-password-confirm")
                self.k("ret")
                password_confirmed = True
            elif active in ("desktop", "run"):
                return True
            return False

        ok = self.wait_for(reach_desktop, 300, "Windows 95 logon and desktop")
        if not ok:
            return ok

        for attempt in range(1, 5):
            if self.floppy_has("JSTART.TXT"):
                return True
            if self.active_window() != "run":
                self.k("esc", "ctrl-esc", wait=3)
                self.k("r", wait=3)
            if self.active_window() != "run":
                # Win95 Explorer also accepts the Run hotkey after the shell is ready.
                self.k("esc", "meta_l-r", wait=4)
            if self.active_window() != "run":
                self.shot("join-run-not-open-%d" % attempt)
                continue
            self.shot("join-run-%d" % attempt)
            self.k("home", "shift-end")
            self.t("START B:\\JOIN.BAT\n")
            self.say(self.run, "submitted JOIN.BAT (attempt %d)" % attempt)
            ok = self.wait_for(lambda: self.floppy_has("JSTART.TXT"), 45,
                               "JOIN.BAT start marker")
            if ok is not False:
                return ok
        return False


def read_floppy(run, n):
    p = os.path.join(run, "floppy", n)
    return R.text(p) if os.path.exists(p) else None


INTEREST = re.compile(r"wdf|kmdf|netr28|a6210|0e8d|7612|wkndis|wknwpa|WINWDM gateway:|ndis|cng|unresol|missing|not found|refus|fail|AddDevice|"
                      r"START_DEVICE|bugcheck|fatal|exception|usbd|import", re.I)


def make_checks(run, a, start2_at, rd, hashes):
    try:
        d_raw = open(os.path.join(run, "debugcon.log"), "rb").read().replace(bytes([0]), b"").decode("latin-1")
    except OSError:
        d_raw = ""
    d = d_raw.replace(chr(13), "")
    d2 = d_raw[start2_at:].replace(chr(13), "") if start2_at is not None else d
    lines = [l for l in d.split("\n") if INTEREST.search(l)]
    with open(os.path.join(run, "debug-lines.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    c = []

    def add(what, ok, seen=""):
        c.append(dict(check=what, passed=None if what.startswith("INFO ") else bool(ok), seen=(seen or "")[:700]))
    x9 = read_floppy(run, "X9.TXT") or ""
    add("WKWDFX laid the KMDF 1.9 pair and verified it (Verified KMDF 1.9.7600.16385, exit 0)",
        "Verified KMDF 1.9.7600.16385" in x9 and "nonzero" not in x9.split(), x9.replace("\r\n", " | ")[:300])
    add("WINWDM.386 loaded (stage 2 started)", "WINWDM: stage 2 started" in d)
    m = re.search(r"^WINWDM PnP: %s\\[^:\n]*: START_DEVICE 00000000$" % re.escape(XHCI), d2, re.M)
    add("the xHCI controller started (rdcuxhci.sys hosted)", m, m.group(0) if m else "")
    m = re.search(r"^WINWDM PnP: %s\\[^\n]*: START_DEVICE (00000000)$" % re.escape(HWID), d2, re.M)
    add("the MT7612U devnode returned a successful START_DEVICE", m, m.group(0) if m else "")
    add("KMDF: wdfldr.sys loaded by WINWDM and its DriverEntry succeeded", re.search(r"wdfldr[^\n]*(loaded|succeeded)", d2, re.I),
        "; ".join(re.findall(r"^.*wdfldr.*$", d2, re.M | re.I)[:4]))
    miss = re.findall(r"^.*(?:missing import|not found or not read).*$", d2, re.M | re.I)
    add("netr28u.sys mapped with no unresolved import (map status 0, N imports, 0 missing; no 'missing import' line)",
        re.search(r"netr28u\.sys: map status 00000000, \d+ bytes at \w+, \d+ imports, 0 missing", d2) and not miss, "; ".join(miss[:9]))
    m = re.search(r"netr28u\.sys: DriverEntry returned (\w+)", d2)
    add("netr28u.sys's DriverEntry returned 0 (KMDF 1.9 bound under WINWDM)", m and m.group(1) == "00000000", m.group(0) if m else "")
    m = re.search(r"^WINWDM PnP: %s\\[^\n]*: AddDevice (\w+)$" % re.escape(HWID), d2, re.M)
    add("the MT7612U devnode's AddDevice returned 0", m and m.group(1) == "00000000", m.group(0) if m else "")
    add("the xHCI stack configured the device and carried the firmware upload (transfers completed)", re.search(r"rdcuxhci: endpoints opened=00000008", d2) is not None)
    add("WKNDIS6.SYS and WKNDIS.SYS loaded as libraries of the image",
        "library wkndis6.sys loaded" in d2 and "library wkndis.sys loaded" in d2)
    add("INFO the NDIS 6 layer's word on the miniport (a build without the Native 802.11 face refuses it: INFO)", None,
        "; ".join(re.findall(r"^wkndis6?:.*$", d2, re.M)[:6]))
    stop = R.text(os.path.join(run, "stop-screen.txt"))
    add("no blue screen / fatal exception", not stop and not re.search(r"fatal exception|bugcheck|unrecoverable", d, re.I),
        stop or "")
    if a.leg != "preflight":
        add("vendor archive, loaded image, layer, host/door, stub and in-process supplicant SHA-256",
            hashes["vendor archive"] == VENDOR_ARCHIVE_SHA256 and
            hashes.get("staged/NETR28U.SYS") == "ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6"
            and all(hashes.get("staged/" + name)
                for name in ("NETR28U.SYS", "WKNDIS6.SYS", "WKNDIS.SYS", "WKNDIS95.SYS", "NWJOIN95.EXE")))
        final_boot = rd.restarts[-1][1] if rd.restarts else 0
        observed = d_raw[final_boot:].replace(chr(13), "")
        init = re.search(r"^w95gate initialize ([0-9a-f]+) ([0-9a-f]+)$", observed, re.M)
        versions = re.findall(r"^w95gate ndis ([0-9a-f]+)$", observed, re.M)
        observer = a.evidence == "observer"
        if observer:
            add("vendor initialized and runtime NDIS level recorded (WDM approximation recorded separately)",
                init and int(init[2], 16) > 0 and (not versions or all(v == init[2] for v in versions)),
                ("effective NDIS API " + init[2] + "; vendor query " + ", ".join(versions)) if init else "")
        else:
            add("INFO runtime NDIS level requires the layer observer", None)
        def evidence(name):
            return read_floppy(run, name) or ""

        w2, w3, joined, ip = map(evidence, ("W2.TXT", "W3.TXT", "JOIN.TXT", "IP.TXT"))
        probes = evidence("NWNET.TXT")
        add("the hosted adapter ready (wkndis: adapter ready, number N)",
            re.search(r"^wkndis: adapter ready, number \d+$", d2, re.M) is not None)
        add("the supplicant answers PING", re.search(r"^PONG\s*$", w2, re.M) is not None, w2 or evidence("W1.TXT"))
        add("the supplicant sees a wireless served adapter (WKWPA_ADAPTERS)",
            re.search(r"^\d+ [0-9A-Fa-f]{12} yes served ", w2, re.M) is not None, w2)
        add("the scan lists the simulated access point (%s)" % a.ssid,
            re.search(r"\t" + re.escape(a.ssid) + r"\s*$", w3, re.M) is not None, w3)
        kind = "open" if a.leg == "open" else "WPA2-PSK"
        def joined_expected(status):
            required = ("pairwise_cipher=CCMP", "group_cipher=CCMP", "key_mgmt=WPA2-PSK") if a.leg == "wpa2" else (
                "pairwise_cipher=NONE", "group_cipher=NONE", "key_mgmt=NONE")
            values = set(status.splitlines())
            return {"wpa_state=COMPLETED", "ssid=" + a.ssid, *required} <= values

        add("%s: the supplicant joined with the required security" % kind,
            re.search(r"^JOINED\s*$", joined, re.M) and joined_expected(joined), joined)
        add("%s: DHCP gave the adapter 10.0.2.x" % kind,
            all(re.search(pattern, ip, re.M | re.I) for pattern in (
                r"Physical Address[ .]*:[ \t]*02-76-12-AA-BB-01",
                r"DHCP Enabled[ .]*:[ \t]*Yes",
                r"IP Address[ .]*:[ \t]*10\.0\.2\.\d+\b",
                r"DHCP Server[ .]*:[ \t]*10\.0\.2\.2\b",
                r"Lease Obtained[ .]*:[ \t]*\S")),
            ip or ("IP.TXT missing or empty\n" + probes).rstrip())
        for size in (32, 1472):
            name = "PING%d.TXT" % size
            output = evidence(name)
            replies = R.ping_replies(output) if output.strip() else None
            seen = ("replies %s" % (replies,) if replies is not None
                    else ("%s missing or empty\n" % name + probes).rstrip())
            add("%s: ping 8 of 8 (%d bytes)" % (kind, size), replies == (8, 0) and len(re.findall(
                r"^Reply from 10\.0\.2\.2: bytes=%d\b" % size, output, re.M | re.I)) == 8, seen)
        try:
            with open(os.path.join(run, "upload.json"), encoding="ascii") as source:
                transfer = json.load(source)
        except (OSError, ValueError):
            transfer = {}
        add("%s: 1 MiB TCP upload over Wi-Fi matches SHA-256" % kind,
            transfer.get("bytes") == UPLOAD_SIZE and transfer.get("sha256") == upload_digest(),
            json.dumps(transfer) + "\n" + probes)
        add("%s: guest verified 1 MiB TCP download over Wi-Fi" % kind,
            transfer.get("download_bytes_sent") == UPLOAD_SIZE and transfer.get("download_verified") is True,
            json.dumps(transfer) + "\n" + probes)
        leave, rejoin = map(evidence, ("LEAVE.TXT", "REJOIN.TXT"))
        model_path = Path(run, "mt7612u.txt")
        model = model_path.read_text(encoding="ascii", errors="replace") if model_path.is_file() else ""
        assoc = "AP: associated " + MODEL_MAC
        joined_on_air = re.escape(assoc)
        if a.leg == "wpa2":
            joined_on_air += r"(?:(?!AP: station left|AP: associated).)*?AP: 4-way handshake complete, port open"
        ap_cycle = re.search(joined_on_air + r".*?AP: station left.*?" + joined_on_air,
                             model, re.S)
        add("leave and same-mode rejoin observed in supplicant and QEMU model",
            "wpa_state=DISCONNECTED" in leave.splitlines() and joined_expected(rejoin) and ap_cycle,
            leave + rejoin)
        if a.leg == "wpa2":
            if observer:
                result, reason = verify_keys(observed, model, init[1] if init else "")
                add("WPA2 associations: all DOT11 CCMP key bytes match QEMU by peer/direction and slot",
                    result, reason)
            else:
                add("INFO DOT11 to model key comparison requires a WPA2 observer reading", None)
        for name, description in (
                ("unplug", "USB unplug retired the adapter and USB stack"),
                ("replug", "USB replug started the vendor image and readmitted the adapter"),
                ("shutdown_dialog", "the guest displayed the Shut Down Windows dialog"),
                ("shutdown_accepted", "the final shutdown reached the VMM power path"),
                ("shutdown_power_pass", "the final VMM power pass told all started stacks"),
                ("replacement_shutdown", "the replacement USB stack completed shutdown power")):
            add(description, rd.lifecycle.get(name, False), str(rd.lifecycle))
        if observer:
            for name, description in (
                    ("unplug_halt", "the unplugged vendor halt returned"),
                    ("shutdown_callback", "the replacement vendor shutdown callback entered and returned"),
                    ("shutdown_no_halt", "the replacement vendor stayed free of halt during shutdown")):
                add(description, rd.lifecycle.get(name, False), str(rd.lifecycle))
        else:
            add("INFO vendor halt and shutdown handler return require a lifecycle observer reading", None)
    return c, lines


run_state = {}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("leg", choices=["preflight", "open", "wpa2"])
    ap.add_argument("system", choices=["w95osr2", "w95rtm"])
    ap.add_argument("--base")
    ap.add_argument("--boot")
    ap.add_argument("--pkg")
    ap.add_argument("--run")
    ap.add_argument("--qemu")
    ap.add_argument("--wait", type=int, default=240, help="seconds start 2's batch waits before it exports the registry")
    ap.add_argument("--port", type=int, default=int(os.environ.get("GUESTQ_PORTBASE", "47500")))
    ap.add_argument("--approx", type=int, default=2, choices=(0, 1, 2), help="[WINWDM] WdmApproximate written to SYSTEM.INI (2 = the WDM 6.00 level)")
    ap.add_argument("--ssid", default=os.environ.get("WIFI95_SSID", ""))
    ap.add_argument("--psk", default=os.environ.get("WIFI95_PSK", ""))
    ap.add_argument("--evidence", choices=("clean", "observer"), default="observer")
    ap.add_argument("--overlay", default="", help="pkg/overlay/NAME (cng: wt/wkcng images, record 0116)")
    ap.add_argument("--media-only", action="store_true")
    ap.add_argument("--validate-package", action="store_true",
                    help="check staged inputs without creating media or starting QEMU")
    a = ap.parse_args()
    if not a.validate_package and a.leg != "preflight" and not re.fullmatch(r"[A-Za-z0-9_.-]{1,32}", a.ssid):
        ap.error("--ssid needs 1-32 letters, digits, underscores, periods or hyphens")
    if not a.validate_package and a.leg == "wpa2" and not re.fullmatch(r"[A-Za-z0-9_.-]{8,63}", a.psk):
        ap.error("--psk needs 8-63 letters, digits, underscores, periods or hyphens")
    a.peer = "10.0.2.2"
    OVERLAY[0] = a.overlay or None
    a.miniport = None
    need = [a.base, a.boot, a.qemu, a.pkg]
    for f in need:
        if not f or not os.path.exists(f):
            print("missing: %s" % f)
            return 4
    if a.validate_package:
        required = [(name, source) for name, source in BIG]
        if a.leg != "preflight":
            required += [("NWJOIN95.EXE", "w95"), ("NWUPLOAD.EXE", "w95")]
        required += [(name, "w95/PAIR") for name in ("WDFLDR.SYS", "WDF01000.SYS")]
        for name, source in required:
            kind, _, real = source.partition(":")
            if not find(a.pkg, kind, real or name):
                print("missing %s/%s" % (kind, real or name))
                return 4
        return 0
    if os.path.exists(a.run) and os.listdir(a.run):
        print("run folder not empty: %s" % a.run)
        return 4
    os.makedirs(a.run, exist_ok=True)
    hashes = {}
    for root in ("base", "drop") + (("overlay/" + a.overlay,) if a.overlay else ()):
        for top, _, fs in os.walk(os.path.join(a.pkg, root)):
            for n in sorted(fs):
                p = os.path.join(top, n)
                hashes[os.path.relpath(p, a.pkg).replace(os.sep, "/")] = sha256(p)
    hashes["base:" + os.path.basename(a.base)] = sha256(a.base)
    hashes["qemu:" + os.path.basename(a.qemu)] = sha256(a.qemu)
    for name, digest in sorted(hashes.items()):
        print(f"SHA256 {digest} {name}")
    rd = Reading(a)
    if a.media_only:
        rd.media()
        rd.stage_big()
        print("media built in", a.run)
        return 0
    hashes["vendor archive"] = Path(a.pkg, "vendor-archive.sha256").read_text(encoding="ascii").strip()
    rc = rd.go()
    big = Path(a.run, "bigdisk")
    for path in big.iterdir():
        if path.is_file():
            hashes["staged/" + path.name] = sha256(path)
    start2 = rd.restarts[0][1] if rd.restarts else None
    checks, dl = make_checks(a.run, a, start2, rd, hashes)
    failed = [x for x in checks if x["passed"] is False]
    if rc == 0 and failed:
        rc = 1
    res = dict(leg=a.leg, system=a.system, exit=rc, checks=checks, hashes=hashes, emulator="QEMU", restarts=rd.restarts, lifecycle=rd.lifecycle,
               wdm_approximate=a.approx, evidence=a.evidence)
    with open(os.path.join(a.run, "result.json"), "w") as f:
        json.dump(res, f, indent=1)
    for x in checks:
        print("%s %s%s" % ("INFO" if x["passed"] is None else "PASS" if x["passed"] else "FAIL", x["check"],
                           (" -- " + x["seen"]) if x["seen"] and not x["passed"] else ""))
    for name in ("upload.json", "JSTART.TXT", "JEXE.TXT", "JEXIT.TXT", "W1.TXT", "W2.TXT", "IP.TXT", "JOIN.TXT", "NWNET.TXT",
                 "LEAVE.TXT", "RPREP.TXT", "REJOIN.TXT", "PING32.TXT", "PING1472.TXT", "HEART.TXT", "SHUTUI.TXT"):
        root = Path(a.run) if name == "upload.json" else Path(a.run, "floppy")
        path = root / name
        if path.is_file():
            print(f"EVIDENCE {name}: {path.read_text(encoding='ascii', errors='replace').strip()}")
    for path in sorted(Path(a.run).glob("*.png")):
        if not path.name.endswith(("-device-manager.png", "-supplicant-status-console.png",
                                   "-winipcfg-and-ping.png", "-timeout.png", "-shutdown-dialog.png",
                                   "-shutdown-dialog-missing.png", "-shutdown.png", "-end.png")):
            continue
        encoded = base64.b64encode(path.read_bytes()).decode("ascii")
        for offset in range(0, len(encoded), 2048):
            print(f"SCREEN {path.name} {encoded[offset:offset + 2048]}")
    print("exit %d (%d of %d gating checks passed)" % (rc, sum(1 for x in checks if x["passed"]), sum(1 for x in checks if x["passed"] is not None)))
    return rc


if __name__ == "__main__":
    sys.exit(main())
