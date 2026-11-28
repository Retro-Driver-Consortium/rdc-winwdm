"""Prepare and run the remaining stream class readings on guest overlays."""
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from stream_install_read import crlf, digest, read

NT = ("WDMHOST.SYS", "HOSTCTL.EXE", "STREAM.SYS", "STRMTEST.EXE")
REMOVE = ("WKSTRM.SYS", "WKBUS.SYS")
CAMERA_INSTALL = ("WINUSBNT.SYS", "USBINST.EXE")
CAMERA = ("UVCM2.SYS", "UVCSIM.PY")
OSR2 = ("WINWDM.386", "STREAM.SYS", "WKSTRMC.SYS") + REMOVE
MARK = b"WINWDM stream preservation fixture\r\n"
NO_FAULTS = r"^WKSTRM: uninitialized: \d+ ticks, \d+ frames, 0 overlaps, 0 IRQL faults, 0 MDL faults, 0 Data faults$"
DONE_95 = r"^WKSTRMC: \d+ checks, \d+ failed$"
INPUTS = {
    "UVCSIM.PY": "4cfcc2fd6ba736b75f1c91de2f899d76f7d8ef59b9c330e6e46dbebcbd834bc7",
    "UVCM2.SYS": "ca9bd6892252851d54f9798c7e5a95ae88b496abf5b3e10d33ea33f9cd5c841a",
    "WINUSBNT.SYS": "169c21afa002447e93e16691c5e1df9980b4a24aa817aa7ca5ad721abfc3eabc",
    "USBINST.EXE": "6fab088ea31f16e448c6ee051537c961c7b218d2816b8edbd2fae4b5c6678064",
}

NT_REMOVE = r'''
set DRIVERS=%SystemRoot%\System32\Drivers
echo Seed the library> A:\SETUP.TXT
A:\STRMTEST.EXE /seed "%DRIVERS%\STREAM.SYS" A:\EXIST.REF >> A:\SETUP.TXT
if errorlevel 1 goto failed
echo PASS preseed differs from STREAM.SYS beside HOSTCTL> A:\STAGE.TXT
A:\HOSTCTL.EXE install wkbus A:\WKBUS.SYS "PCI\VEN_1234&DEV_11E8" > A:\INST.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE install wkstrm A:\WKSTRM.SYS "WKBUS\CHILD2" >> A:\INST.TXT
if errorlevel 1 goto failed
A:\STRMTEST.EXE /installed "%DRIVERS%\STREAM.SYS" A:\EXIST.REF >> A:\SETUP.TXT
if errorlevel 1 goto failed
echo PASS HOSTCTL kept preseed byte for byte>> A:\STAGE.TXT
A:\HOSTCTL.EXE start > A:\START.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE hold NUL 20 > nul
set CLIENTRC=pass
A:\STRMTEST.EXE /driver wkstrm remove > A:\CLIENT.TXT
if errorlevel 1 set CLIENTRC=fail
A:\HOSTCTL.EXE hold NUL 10 > nul
A:\HOSTCTL.EXE tree > A:\TREE.TXT
A:\HOSTCTL.EXE log > A:\HOST.TXT
A:\STRMTEST.EXE /installed "%DRIVERS%\STREAM.SYS" A:\EXIST.REF >> A:\SETUP.TXT
if errorlevel 1 goto failed
echo PASS STREAM.SYS still matches preseed after load>> A:\STAGE.TXT
if "%CLIENTRC%"=="fail" goto failed
'''
NT_USB = r'''
A:\USBINST.EXE /install /keepi8042 /nomon /nogroup > A:\USBINST.TXT
if errorlevel 1 goto failed
if not exist "%SystemRoot%\System32\Drivers\WINUSBNT.SYS" goto failed
'''
NT_CAMERA = r'''
A:\HOSTCTL.EXE install uvcm2 A:\UVCM2.SYS "USB\VID_046D&PID_094C" > A:\INST.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE start > A:\START.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE hold NUL 20 > nul
A:\HOSTCTL.EXE usb > A:\USB.TXT
set CLIENTRC=pass
A:\STRMTEST.EXE /driver uvcm2 camera > A:\CLIENT.TXT
if errorlevel 1 set CLIENTRC=fail
A:\HOSTCTL.EXE log > A:\HOST.TXT
if "%CLIENTRC%"=="fail" goto failed
'''
NT_END = r'''echo PASS> A:\STATUS.TXT
goto done
:failed
echo FAIL> A:\STATUS.TXT
:done
echo DONE> A:\DONE.TXT
'''


def has(log, line):
    return bool(re.search(line, log, re.I | re.M))


def nt_remove_checks(run, size):
    flop = run / "floppy"
    stage = read(flop / "STAGE.TXT")
    client = read(flop / "CLIENT.TXT")
    debug = read(run / "debugcon.log")
    return {
        "batch passed": read(flop / "STATUS.TXT").strip() == "PASS",
        "the preseed differed and was kept before and after loading": all(line in stage.splitlines() for line in (
            "PASS preseed differs from STREAM.SYS beside HOSTCTL",
            "PASS HOSTCTL kept preseed byte for byte",
            "PASS STREAM.SYS still matches preseed after load",
        )),
        "HOSTCTL reported keeping the file": has(read(flop / "INST.TXT"), r"^STREAM\.SYS is already in .* and is left as it is$"),
        "host loaded the preseed from the drivers folder": has(
            debug, r"^host: loaded stream\.sys from \\SystemRoot\\System32\\Drivers\\stream\.sys \(%d file bytes\)$" % size
        ),
        "four reads were outstanding": "PASS reads pending before bus withdrawal: 4 of 4" in client,
        "bus reported surprise with four reads held": "WKSTRM: surprise removal with 4 reads held" in debug,
        "all reads returned device removed": "PASS reads completed STATUS_DEVICE_REMOVED: 4 of 4, pin and filter still open" in client,
        "host sent surprise removal and final removal to the same node": has(
            debug, r"^host: node (\d+) WKBUS\\CHILD2 is gone$[\s\S]*"
                   r"^host: node \1 surprise removal -> 0$[\s\S]*^host: node \1 remove -> 0$"
        ),
        "uninitialize had no faults": has(debug, NO_FAULTS),
    }


def osr2_checks(debug, child):
    child = re.escape(child)
    return {
        "capture interface selected by the child 2 PDO": (
            "WKSTRMC: PASS child 2 capture interface selected: status 00000000" in debug
            and has(debug, rf"^WINWDM PnP: {child}: START_DEVICE 00000000$")
        ),
        "minidriver held all four reads before removal": (
            "WKSTRMC: PASS minidriver held reads before bus withdrawal: status 00000000, 4 of 4 reads" in debug
        ),
        "relative kernel pin opened and paused": all(
            f"WKSTRMC: PASS {step}: status 00000000" in debug for step in (
                "relative pin opened for removal", "pin paused for removal",
            )
        ),
        "four reads were outstanding": "WKSTRMC: PASS reads pending before bus withdrawal: status 00000103, 4 of 4 reads" in debug,
        "bus reported surprise with four reads held": "WKSTRM: surprise removal with 4 reads held" in debug,
        "all reads returned device removed": has(
            debug, r"^WKSTRMC: PASS reads completed STATUS_DEVICE_REMOVED with handles open: status c00002b6, 4 of 4 reads$"
        ),
        "surprise and final removal targeted child 2": has(
            debug, rf"^WINWDM PnP: {child}: SURPRISE_REMOVAL 00000000$[\s\S]*"
                   rf"^WINWDM PnP: {child}: REMOVE_DEVICE 00000000$",
        ),
        "uninitialize had no faults": has(debug, NO_FAULTS),
        "client passed": has(debug, r"^WKSTRMC: [1-9]\d* checks, 0 failed$"),
    }


def camera_checks(run):
    nt = run / "nt"
    client = read(nt / "floppy" / "CLIENT.TXT")
    debug = read(nt / "debugcon.log")
    sim = [json.loads(line) for line in read(run / "uvcsim.jsonl").splitlines()]
    events = {entry["event"] for entry in sim}
    return {
        "WINUSB install and camera batches passed": all(
            read(run / leg / "floppy" / "STATUS.TXT").strip() == "PASS" for leg in ("install", "nt")
        ),
        "camera's stream class library loaded": has(debug, r"^host: loaded stream\.sys from "),
        "WINUSB v4 registered": "host: WINUSB client interface version 4, register -> 0" in debug,
        "uvcm2 started on the simulated camera": has(debug, r"^host: uvcm2 on USB device \d+ \(046d:094c\) -> 0$"),
        "camera negotiated and sent an isochronous stream": {"connected", "commit", "stream_start", "frame"} <= events,
        "camera opened its capture pin": "PASS camera YUY2 160x120 intersection and pin open" in client,
        "three changing complete frames": all(
            f"PASS camera frame read: {i} of 3, 38400 payload bytes" in client for i in (1, 2, 3)
        ) and has(client, r"^STRMTEST: 4 checks, 0 failed$"),
    }


def child_instance(parent, child):
    value = 2166136261
    for byte in parent.upper().encode("ascii"):
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return f"WKBUS\\CHILD{child}\\{value:08X}&{child}"


def osr2_registry(rig):
    cls = "RDCUSTRM"
    config = [
        "REGEDIT4", "",
        r"[HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WDMKIT]",
        r'"StaticVxD"="C:\\WINDOWS\\WINWDM\\WINWDM.386"', "",
        rf"[HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\{cls}]",
        '@="RDC stream test class"', '"Icon"="-20"', "",
    ]
    for index, image in enumerate(("WKBUS.SYS", "WKSTRMC.SYS", "WKSTRM.SYS")):
        config += rig.cls_key(cls, index, image)
    config += rig.node(rig.EDU_ID, "Stream removal bus", rig.EDU + "&SUBSYS_11001AF4&REV_10," + rig.EDU,
                       rig.EDU, cls, cls + r"\0000")
    config += rig.node(rig.TESTDEV_ID, "Stream kernel client", rig.TESTDEV + "&SUBSYS_11001AF4&REV_00," + rig.TESTDEV,
                       rig.TESTDEV, cls, cls + r"\0001")
    for number, driver in ((1, 0), (2, 2)):
        child = child_instance(rig.EDU_ID, number)
        config += rig.node(child, f"Stream removal child {number}", child.rsplit("\\", 1)[0],
                           r"WKBUS\GENERIC", cls, f"{cls}\\{driver:04d}")
    return crlf(config)


def prepare_osr2(a, rig):
    fs = rig.ww.Fat12(a.boot.read_bytes())
    for name in rig.ww.BOOT_DROP:
        fs.delete(name)
    windows = r"C:\WINDOWS"
    drivers = windows + r"\SYSTEM32\DRIVERS"
    library = windows + r"\WINWDM"
    setup = ["@echo off", "C:", "md " + library, "md " + windows + r"\SYSTEM32", "md " + drivers]
    for name in OSR2:
        folder = library if name in ("WINWDM.386", "STREAM.SYS") else drivers
        setup.append(f"copy B:\\{name} {folder}\\{name}")
    setup += [
        r"C:\WINDOWS\REGEDIT.EXE /L:C:\WINDOWS\SYSTEM.DAT /R:C:\WINDOWS\USER.DAT B:\SETUP.REG",
        "echo ##DONE##>COM1",
    ]
    fs.add("AUTOEXEC.BAT", crlf(setup))
    fs.add("CONFIG.SYS", crlf(["FILES=30"]))
    boot = a.run / "boot-a.img"
    boot.write_bytes(fs.img)
    reg = a.run / "SETUP.REG"
    reg.write_bytes(osr2_registry(rig))
    data = a.run / "data-b.img"
    rig.floppy.make(str(data), [str(a.pkg / name) for name in OSR2] + [str(reg)], label="STRMREMOVE")
    return boot, data


def osr2(a):
    sys.path.insert(0, str(a.rig / "osr2"))
    import ww95rig as rig

    boot, data = prepare_osr2(a, rig)
    if a.prepare:
        return 0, {}
    disk = a.run / "disk.qcow2"
    rig.ww.overlay(rig.ww.qemu_img_for(a.qemu), str(a.base), str(disk))
    drive = ["-drive", f"file={disk},format=qcow2,if=ide,index=0"]
    try:
        setup = rig.ww.w95_boot(a, str(a.run), "setup", drive + [
            "-drive", f"file={boot},format=raw,if=floppy,index=0",
            "-drive", f"file={data},format=raw,if=floppy,index=1", "-boot", "a",
        ], 240, lambda serial, _debug: b"##DONE##" in serial)
        passed = False
        if setup:
            passed = rig.ww.w95_boot(a, str(a.run), "run", drive + [
                "-boot", "c", "-device", "edu,addr=0x6", "-device", "pci-testdev,addr=0x7",
            ], 360, lambda _serial, debug: has(debug.decode("latin-1").replace("\r", ""), DONE_95)
                       and has(debug.decode("latin-1").replace("\r", ""),
                               r"^WINWDM PnP: WKBUS\\CHILD2\\[^:\n]+: REMOVE_DEVICE 00000000$"))
        return (0 if setup and passed else 2), osr2_checks(read(a.run / "run-debugcon.log"), child_instance(rig.EDU_ID, 2))
    finally:
        disk.unlink(missing_ok=True)


def nt_floppy(a, cmd, name, batch, sources):
    img = a.run / f"{name}.img"
    script = a.run / f"{name}.cmd"
    script.write_bytes(crlf((r"@echo off" + batch + NT_END).splitlines()))
    subprocess.run(cmd + ["floppy", str(img)] + [str(p) for p in sources] + [
        "--label", "STRMREMOVE", "--run-cmd", "@" + str(script),
    ], check=True)
    return img


def nt_boot(a, cmd, img, name, base, args, keep=False):
    env = dict(os.environ)
    env["PATH"] = str(Path(a.qemu).parent) + os.pathsep + env["PATH"]
    return subprocess.call(cmd + [
        "read", "--system", "nt40" if a.system == "camera" else a.system,
        "--floppy", str(img), "--run", str(a.run / name), "--base", str(base),
        "--port", str(a.port), "--timeout", "600", "--after", "5", "--shutdown", "--max-cpu", "0",
    ] + (["--keep-overlay"] if keep else []) + ["--"] + args, env=env)


def nt_remove(a, cmd):
    preseed = a.run / "EXIST.REF"
    package = a.pkg / "STREAM.SYS"
    preseed.write_bytes(package.read_bytes() + MARK)
    if digest(preseed) == digest(package):
        raise ValueError("preservation preseed matches the package image")
    img = nt_floppy(a, cmd, "remove", NT_REMOVE, [a.pkg / name for name in NT + REMOVE] + [preseed])
    if a.prepare:
        return 0, {}
    args = ["-device", "edu,bus=pci.0,addr=6"]
    if a.system == "nt351":
        args = ["-cpu", "pentium"] + args  # edu requires APIC/MSI.
    rc = nt_boot(a, cmd, img, "nt", a.base, args)
    return rc, nt_remove_checks(a.run / "nt", preseed.stat().st_size)


def camera(a, cmd):
    install = nt_floppy(a, cmd, "usbinst", NT_USB, [a.pkg / name for name in CAMERA_INSTALL])
    capture = nt_floppy(a, cmd, "camera", NT_CAMERA, [a.pkg / name for name in NT + ("UVCM2.SYS",)])
    if a.prepare:
        return 0, {}
    ctl = ["-device", "qemu-xhci,id=xh,addr=0x5,p2=4,p3=0"]
    overlay = a.run / "install" / "disk.qcow2"
    try:
        rc = nt_boot(a, cmd, install, "install", a.base, ctl, keep=True)
        if rc or read(a.run / "install" / "floppy" / "STATUS.TXT").strip() != "PASS":
            return rc or 1, {"WINUSB installation passed": False}
        port = a.port + 1
        model_log = a.run / "uvcsim.log"
        with model_log.open("wb") as log:
            model = subprocess.Popen([
                sys.executable, "-I", "-B", "-u", str(a.pkg / "UVCSIM.PY"), "--port", str(port),
                "--log", str(a.run / "uvcsim.jsonl"),
            ], stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 10
                while "SIMULATED UVC camera listening" not in read(model_log):
                    if model.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("camera simulator did not listen")
                    time.sleep(0.1)
                rc = nt_boot(a, cmd, capture, "nt", overlay, ctl + [
                    "-chardev", f"socket,id=uvc,host=127.0.0.1,port={port}",
                    "-device", "usb-redir,chardev=uvc,bus=xh.0,port=1",
                ])
            finally:
                try:
                    model.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    model.terminate()
                    model.wait(timeout=5)
        return rc, camera_checks(a.run)
    finally:
        overlay.unlink(missing_ok=True)


def selftest():
    def expect(ok, name):
        if not ok:
            raise RuntimeError(f"stream remaining selftest: {name}")

    expect(child_instance(r"PCI\VEN_1B36&DEV_000D\BUS_00&DEV_05&FUNC_00", 2) ==
           r"WKBUS\CHILD2\BA93C6D8&2", "qualified CONFIGMG child id")
    with tempfile.TemporaryDirectory() as temp:
        run = Path(temp)
        nt = run / "nt"
        flop = nt / "floppy"
        flop.mkdir(parents=True)
        no_faults = "WKSTRM: uninitialized: 50 ticks, 0 frames, 0 overlaps, 0 IRQL faults, 0 MDL faults, 0 Data faults"
        debug = nt / "debugcon.log"
        debug.write_text(
            "host: loaded stream.sys from \\SystemRoot\\System32\\Drivers\\STREAM.SYS (99 file bytes)\n"
            "host: node 5 WKBUS\\CHILD2 is gone\n"
            "host: node 5 surprise removal -> 0\n"
            "WKSTRM: surprise removal with 4 reads held\n"
            f"{no_faults}\nhost: node 5 remove -> 0\n", encoding="ascii",
        )
        (flop / "STATUS.TXT").write_text("PASS\n", encoding="ascii")
        (flop / "STAGE.TXT").write_text(
            "PASS preseed differs from STREAM.SYS beside HOSTCTL\n"
            "PASS HOSTCTL kept preseed byte for byte\n"
            "PASS STREAM.SYS still matches preseed after load\n", encoding="ascii",
        )
        (flop / "INST.TXT").write_text("STREAM.SYS is already in drivers and is left as it is\n", encoding="ascii")
        (flop / "CLIENT.TXT").write_text(
            "PASS reads pending before bus withdrawal: 4 of 4\n"
            "PASS reads completed STATUS_DEVICE_REMOVED: 4 of 4, pin and filter still open\n", encoding="ascii",
        )
        expect(all(nt_remove_checks(nt, 99).values()), "complete NT witnesses")
        expect(not all(nt_remove_checks(nt, 98).values()), "replacement image rejected")
        debug.write_text(read(debug).replace("node 5 remove", "node 6 remove"), encoding="ascii")
        expect(not all(nt_remove_checks(nt, 99).values()), "unrelated NT removal rejected")

        text = (
            "WINWDM PnP: WKBUS\\CHILD2\\11111111&2: START_DEVICE 00000000\n"
            "WKSTRMC: PASS child 2 capture interface selected: status 00000000, 0 bytes\n"
            "WKSTRMC: PASS minidriver held reads before bus withdrawal: status 00000000, 4 of 4 reads\n"
            "WKSTRMC: PASS relative pin opened for removal: status 00000000\n"
            "WKSTRMC: PASS pin paused for removal: status 00000000\n"
            "WKSTRMC: PASS reads pending before bus withdrawal: status 00000103, 4 of 4 reads\n"
            "WKSTRM: surprise removal with 4 reads held\n"
            "WINWDM PnP: WKBUS\\CHILD2\\11111111&2: SURPRISE_REMOVAL 00000000\n"
            "WKSTRMC: PASS reads completed STATUS_DEVICE_REMOVED with handles open: status c00002b6, 4 of 4 reads\n"
            f"{no_faults}\n"
            "WINWDM PnP: WKBUS\\CHILD2\\11111111&2: REMOVE_DEVICE 00000000\n"
            "WKSTRMC: 17 checks, 0 failed\n"
        )
        child = r"WKBUS\CHILD2\11111111&2"
        expect(all(osr2_checks(text, child).values()), "complete OSR2 witnesses")
        expect(not all(osr2_checks(text, child.replace("11111111", "22222222")).values()),
               "wrong OSR2 instance rejected")
        expect(not all(osr2_checks(text.replace("minidriver held reads", "reads queued"), child).values()),
               "queued reads alone rejected")
        expect(not all(osr2_checks(text.replace("4 reads held", "0 reads held"), child).values()),
               "OSR2 remove after client close rejected")

        installed = run / "install" / "floppy"
        installed.mkdir(parents=True)
        (installed / "STATUS.TXT").write_text("PASS\n", encoding="ascii")
        debug.write_text(
            "host: loaded stream.sys from \\SystemRoot\\System32\\Drivers\\STREAM.SYS (99 file bytes)\n"
            "host: WINUSB client interface version 4, register -> 0\n"
            "host: uvcm2 on USB device 1 (046d:094c) -> 0\n", encoding="ascii",
        )
        (run / "uvcsim.jsonl").write_text(
            "".join(json.dumps({"event": event}) + "\n" for event in ("connected", "commit", "stream_start", "frame")),
            encoding="ascii",
        )
        client = flop / "CLIENT.TXT"
        client.write_text(
            "PASS camera YUY2 160x120 intersection and pin open\n"
            + "".join(f"PASS camera frame read: {i} of 3, 38400 payload bytes\n" for i in (1, 2, 3))
            + "STRMTEST: 4 checks, 0 failed\n", encoding="ascii",
        )
        expect(all(camera_checks(run).values()), "complete camera witnesses")
        client.write_text(read(client).replace("3 of 3", "2 of 3"), encoding="ascii")
        expect(not all(camera_checks(run).values()), "missing third camera frame rejected")
    print("stream remaining selftest: 10 cases passed")
    return 0


def main():
    if sys.argv[1:] == ["selftest"]:
        return selftest()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", choices=("nt40", "nt351", "osr2", "camera"))
    for name in ("rig", "base", "boot", "pkg", "run"):
        parser.add_argument("--" + name, type=Path, required=name != "boot")
    parser.add_argument("--prepare", action="store_true")
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--port", type=int, required=True)
    a = parser.parse_args()
    if a.system == "osr2" and a.boot is None:
        parser.error("osr2 requires --boot")
    a.run.mkdir(parents=True)
    result = {"system": a.system, "package": {}, "checks": {}}
    try:
        names = OSR2 if a.system == "osr2" else NT + (CAMERA + CAMERA_INSTALL if a.system == "camera" else REMOVE)
        result["package"] = {name: digest(a.pkg / name) for name in names}
        for name in names:
            if name in INPUTS and result["package"][name] != INPUTS[name]:
                raise ValueError(f"camera input does not match the pinned hash: {name}")
        result["base_sha256"] = digest(a.base)
        if a.system == "osr2":
            rc, result["checks"] = osr2(a)
        else:
            cmd = [sys.executable, "-I", "-B", str(a.rig / "harness.py"), "--ntdir", str(a.rig / "nt")]
            action = camera if a.system == "camera" else nt_remove
            rc, result["checks"] = action(a, cmd)
        if a.system in ("nt40", "nt351"):
            result["preseed_sha256"] = digest(a.run / "EXIST.REF")
        if rc == 0 and not all(result["checks"].values()):
            rc = 1
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        result["error"] = str(error)
        print(f"stream reading: {error}", file=sys.stderr)
        rc = 2
    for name, passed in result["checks"].items():
        print(f"{'PASS' if passed else 'FAIL'} {name}")
    result["exit"] = rc
    (a.run / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    return rc


if __name__ == "__main__":
    sys.exit(main())
