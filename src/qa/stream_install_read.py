"""Run the stream overlap and Explorer installer readings on guest overlays.

The NT and OSR2 rig modules are supplied by the guest queue's staged rigs.
Use --prepare to build and inspect the guest media without booting.
"""
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
CLIENT = ("STRMTEST.EXE", "WKSTRM.SYS")
NT_FILES = CLIENT + ("WKSTRM.INF", "SETUP.EXE", "STREAM.REF")
OSR2_FILES = CLIENT + ("SETUP.EXE", "STREAM.REF", "WKSTRMC.SYS", "GATETEST.EXE", "REBOOT95.EXE")
NT_OVERLAP = re.compile(
    r"^host: stream\.sys: 2 concurrent failed probes, threads ([0-9a-f]{8}) and ([0-9a-f]{8})$",
    re.M,
)
NT_STAGE = r"PASS Explorer installer placed WINWDM\HOST\STREAM.SYS"
NT_DRIVERS = r"PASS HOSTCTL placed System32\Drivers\STREAM.SYS"
OSR2_STAGE = "PASS Explorer installer placed STREAM.SYS beside WINWDM.386"


def read(path):
    return path.read_text(encoding="latin-1") if path.is_file() else ""


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def crlf(lines):
    return ("\r\n".join(lines) + "\r\n").encode("ascii")


def sections(text, prefix):
    for section in text.split("\n[")[1:]:
        if section.startswith(prefix):
            yield "[" + section.rstrip("\n") + "\n"


def osr2_media(a, rig):
    fs = rig.ww.Fat12(a.boot.read_bytes())
    for name in rig.ww.BOOT_DROP:
        fs.delete(name)
    data = a.run / "media"
    data.mkdir()
    windows = r"C:\WINDOWS"  # The OSR2 rig's installed base.
    system32 = windows + r"\SYSTEM32"
    driver_folder = system32 + r"\DRIVERS"
    test_folder = windows + r"\STRM53R"
    locations = dict.fromkeys(OSR2_FILES + ("INSTALL.BAT", "GATE.BAT"), test_folder)
    for name in ("WKSTRM.SYS", "WKSTRMC.SYS"):
        locations[name] = driver_folder

    setup = ["@echo off", "C:", "md " + test_folder, "md " + system32, "md " + driver_folder]
    setup.extend("copy B:\\%s %s\\%s" % (name, dest, name) for name, dest in locations.items())
    setup.extend([
        r"C:\WINDOWS\REGEDIT.EXE /L:C:\WINDOWS\SYSTEM.DAT /R:C:\WINDOWS\USER.DAT B:\SETUP.REG",
        "echo ##DONE##>COM1",
    ])
    fs.add("AUTOEXEC.BAT", crlf(setup))
    fs.add("CONFIG.SYS", crlf(["FILES=30"]))
    boot = a.run / "boot-a.img"
    boot.write_bytes(fs.img)

    registry = rig.setup_reg("strm95")
    nodes = tuple(sections(registry, "HKEY_LOCAL_MACHINE\\Enum\\"))
    classes = tuple(sections(registry, "HKEY_LOCAL_MACHINE\\System\\CurrentControlSet\\Services\\Class\\"))
    if len(nodes) != 2 or len(classes) != 3:
        raise ValueError("stream rig registry entries have changed")
    reg = ["REGEDIT4", ""]
    reg.extend("\n".join(nodes + classes).splitlines())
    reg.extend([
        "",
        r"[HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Run]",
        r'"StreamInstall"="C:\\WINDOWS\\COMMAND.COM /C C:\\WINDOWS\\STRM53R\\INSTALL.BAT"',
    ])
    (data / "SETUP.REG").write_bytes(crlf(reg))
    shutil.copyfile(HERE / "stream_install_95.bat", data / "INSTALL.BAT")
    gate = rig.gate_bat("strm95").replace(r"C:\WINDOWS\WINWDM\GATETEST.EXE", test_folder + r"\GATETEST.EXE")
    (data / "GATE.BAT").write_bytes(crlf(gate.splitlines()))
    sources = [a.pkg / name for name in OSR2_FILES] + sorted(data.iterdir())
    files = a.run / "data-b.img"
    rig.floppy.make(str(files), [str(p) for p in sources], label="STRM53R")
    return boot, files


def osr2_checks(a, rig):
    install = read(a.run / "install-serial.log")
    debug = read(a.run / "run-debugcon.log")
    serial = read(a.run / "run-serial.log")
    checks = {
        "installer and placement completed": (
            install.splitlines().count("##INSTALLDONE##") == 1 and OSR2_STAGE in install
            and "##INSTALLFAIL##" not in install
        ),
        "STRMTEST ran once and matched the installed STREAM.SYS": len(re.findall(
            r"^STRMTEST: PASS [A-Z]:\\[^\\\n]+\\WINWDM\\STREAM\.SYS matches the package image$",
            install, re.M | re.I,
        )) == 1,
    }
    checks.update(rig.strm95_checks(debug, serial))
    return checks


def osr2_install_outcome(serial, status):
    lines = serial.splitlines()
    if "##INSTALLFAIL##" in lines:
        return 1
    if status == "shutdown":
        return 0 if lines.count("##INSTALLDONE##") == 1 else 2
    return None


def osr2_install(a, ww, drive):
    run = str(a.run)
    serial = a.run / "install-serial.log"
    debug = a.run / "install-debugcon.log"
    # Pause on the guest's restart so the next boot can attach the test PCI
    # devices. The serial marker alone cannot tell whether Windows shut down.
    guest = ww.Guest(a.qemu, ww.W95_ARGS + drive + [
        "-boot", "c", "-action", "reboot=shutdown",
        "-serial", f"file:{serial}", "-debugcon", f"file:{debug}",
    ], run, a.port, "install")
    start = time.monotonic()
    try:
        while time.monotonic() - start < 360:
            status = guest.status()
            rc = osr2_install_outcome(read(serial), status)
            if rc is not None:
                ww.say(run, "install boot: " + (
                    "guest completed its restart" if not rc else "installer failed or stopped before completion"
                ))
                return rc
            if guest.p.poll() is not None:
                ww.say(run, "install boot: QEMU exited before the guest completed its restart")
                return 2
            time.sleep(3)
        ww.say(run, "install boot: limit reached waiting for the guest to restart")
        return 2
    finally:
        guest.shot(str(a.run / "install-final.png"))
        guest.quit()


def osr2(a):
    sys.path.insert(0, str(a.rig / "osr2"))
    import ww95rig as rig

    boot, files = osr2_media(a, rig)
    if a.prepare:
        return 0, {}
    disk = a.run / "disk.qcow2"
    rig.ww.overlay(rig.ww.qemu_img_for(a.qemu), str(a.base), str(disk))
    drive = ["-drive", f"file={disk},format=qcow2,if=ide,index=0"]
    try:
        setup = rig.ww.w95_boot(a, str(a.run), "setup", drive + [
            "-drive", f"file={boot},format=raw,if=floppy,index=0",
            "-drive", f"file={files},format=raw,if=floppy,index=1", "-boot", "a",
        ], 240, lambda serial, _debug: b"##DONE##" in serial)
        if not setup:
            return 2, osr2_checks(a, rig)

        rc = osr2_install(a, rig.ww, drive)
        if rc:
            return rc, osr2_checks(a, rig)
        ran = rig.ww.w95_boot(a, str(a.run), "run", drive + [
            "-boot", "c", "-device", "edu,addr=0x6", "-device", "pci-testdev,addr=0x7",
        ], 360, lambda serial, _debug: b"##GATEDONE##" in serial)
        return 0 if ran else 2, osr2_checks(a, rig)
    finally:
        disk.unlink(missing_ok=True)


def nt_checks(run):
    files = run / "floppy"
    debug = read(run / "debugcon.log")
    client = read(files / "A.TXT")
    stage = read(files / "STAGE.TXT").splitlines()
    witnesses = NT_OVERLAP.findall(debug)
    return {
        "guest batch passed": read(files / "STATUS.TXT").strip() == "PASS",
        "Explorer installer placed the matching WINWDM HOST library": NT_STAGE in stage,
        "HOSTCTL placed the matching library in System32 Drivers": NT_DRIVERS in stage,
        "stream.sys linked the host locking routine": "MmProbeAndLockPages linked to the host's" in debug,
        "failed probes unwound": "did not lock (c0000005); returned not locked" in debug,
        "two distinct threads overlapped inside the host": any(a != b for a, b in witnesses),
        "both clients had all bad buffers refused": all(
            re.search(r"^PASS thread %d: 100 reads with bad buffers: 0 not refused ERROR_INVALID_USER_BUFFER" % i,
                      client, re.M) for i in range(2)
        ),
        "a good read succeeded after the bad buffers": "PASS a read after the bad buffers" in client,
        "STRMTEST passed once": len(re.findall(r"^STRMTEST: [1-9]\d* checks, 0 failed$", client, re.M)) == 1,
        "minidriver removed": (
            "host: node 0 remove -> 0" in debug and "eject 0: status 00000000" in read(files / "EJECT.TXT")
        ),
    }


def nt(a):
    img = a.run / "floppy.img"
    cmd = [sys.executable, "-I", "-B", str(a.rig / "harness.py"), "--ntdir", str(a.rig / "nt")]
    sources = [str(a.pkg / name) for name in NT_FILES]
    subprocess.run(cmd + ["floppy", str(img)] + sources + [
        "--label", "STRM53R", "--run-cmd", "@" + str(HERE / "stream_install_nt.cmd"),
    ], check=True)
    if a.prepare:
        return 0, {}
    run = a.run / "nt"
    env = dict(os.environ)
    env["PATH"] = str(Path(a.qemu).parent) + os.pathsep + env["PATH"]
    rc = subprocess.call(cmd + [
        "read", "--system", a.system, "--floppy", str(img), "--run", str(run), "--base", str(a.base),
        "--port", str(a.port), "--timeout", "900", "--after", "5", "--shutdown", "--max-cpu", "0",
        "--", "-device", "edu,bus=pci.0,addr=6",
    ], env=env)
    return rc, nt_checks(run)


def main():
    if sys.argv[1:] == ["selftest"]:
        done = "##INSTALLDONE##\n"
        assert osr2_install_outcome(done, "running") is None
        assert osr2_install_outcome(done, "shutdown") == 0
        assert osr2_install_outcome(done + "##INSTALLFAIL##\n", "shutdown") == 1
        assert osr2_install_outcome("", "shutdown") == 2
        assert osr2_install_outcome(done * 2, "shutdown") == 2
        print("stream installer restart checks passed")
        return 0

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("system", choices=("nt40", "osr2"))
    for name in ("rig", "base", "boot", "pkg", "run"):
        p.add_argument("--" + name, type=Path, required=name != "boot")
    p.add_argument("--prepare", action="store_true")
    p.add_argument("--qemu", required=True)
    p.add_argument("--port", type=int, required=True)
    a = p.parse_args()
    if a.system == "osr2" and a.boot is None:
        p.error("osr2 requires --boot")
    names = OSR2_FILES if a.system == "osr2" else NT_FILES
    a.run.mkdir(parents=True)
    result = {"system": a.system, "package": {}, "checks": {}}
    try:
        result["package"] = {name: digest(a.pkg / name) for name in names}
        result["base"] = str(a.base)
        result["base_sha256"] = digest(a.base)
        rc, result["checks"] = osr2(a) if a.system == "osr2" else nt(a)
        if not rc and not all(result["checks"].values()):
            rc = 1
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"stream reading: {error}", file=sys.stderr)
        result["error"] = str(error)
        rc = 2
    for name, passed in result["checks"].items():
        print(f"{'PASS' if passed else 'FAIL'} {name}")
    result["exit"] = rc
    (a.run / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    return rc


if __name__ == "__main__":
    sys.exit(main())
