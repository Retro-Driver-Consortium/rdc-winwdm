"""Windows 95 readings for the hosted capture gateway (record 0053).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from stream_remaining_read import child_instance, crlf, digest, read


CAPTURE = "{65E8773D-8F56-11D0-A3B9-00A0C9223196}"
BASES = {
    "w95": "bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712",
    "osr2": "61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50",
}
LEGS = {
    "osr2-strm": ("stream", "large", "remove"),
    "w95-alias": ("alias",),
    "osr2-alias": ("alias",),
    "osr2-avs": ("avs",),
}
DRIVERS = {"stream": "WKSTRM.SYS", "large": "WKSTRML.SYS", "remove": "WKSTRM.SYS",
           "alias": "WKSTRM.SYS", "avs": "WKAVST.SYS"}
LIBRARIES = {"WINWDM.386", "STREAM.SYS", "KS.SYS"}
WINDOWS = r"C:\WINDOWS"
KIT = WINDOWS + r"\WINWDM"
DRIVER_DIR = WINDOWS + r"\SYSTEM32\DRIVERS"
END = "##CAPTURE DONE##"
WAIT_BLOCKED = "WINWDM video gateway: long WAIT blocked"
WAIT_ABORTED = "WINWDM video gateway: long WAIT returned 995 and released its reference"
WAIT_TIMEOUT = "WINWDM video gateway: long WAIT returned 1460 and released its reference"
WAIT_REMOVED = "WINWDM video gateway: long WAIT returned 1167 and released its reference"
CLOSE_NOTICE = "WINWDM video gateway: DIOC_CLOSEHANDLE"
CLEANUP = "WINWDM video gateway: CLEANUP sent"
CLOSE = "WINWDM video gateway: CLOSE sent"
STREAM_OPEN = "WKSTRM: device SRB 257"  # SRB_OPEN_STREAM


def inputs(phase):
    names = ["WINWDM.386", "GATETEST.EXE", DRIVERS[phase]]
    names += ["KS.SYS", "AVSTEST.EXE"] if phase == "avs" else ["STREAM.SYS", "STRMTEST.EXE"]
    if phase == "remove":
        names.append("WKBUS.SYS")
    elif phase == "alias":
        names.append("WKGATE.SYS")
    return names


def registry(phase, rig):
    cls = "RDCUSTRM"
    driver = DRIVERS[phase]
    main_driver = "WKBUS.SYS" if phase == "remove" else driver
    lines = rig.setup_reg("gate-r4" if phase == "alias" else "blank").splitlines()
    lines += [fr"[HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\{cls}]",
              '@="WINWDM capture test devices"', '"Icon"="-20"', ""]
    lines += rig.cls_key(cls, 0, main_driver)
    lines += rig.node(rig.EDU_ID, "QEMU test capture device", rig.EDU + "&SUBSYS_11001AF4&REV_10," + rig.EDU,
                      rig.EDU, cls, f"{cls}\\0000")
    if phase == "remove":
        lines += rig.cls_key(cls, 2, driver)
        for number, slot in ((1, 0), (2, 2)):
            child = child_instance(rig.EDU_ID, number)
            lines += rig.node(child, f"Stream removal child {number}", child.rsplit("\\", 1)[0],
                              r"WKBUS\GENERIC", cls, f"{cls}\\{slot:04d}")
    lines += [r"[HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Run]",
              r'"WkCaptureRead"="C:\\WINDOWS\\COMMAND.COM /C C:\\WINDOWS\\WINWDM\\CAPTURE.BAT"', ""]
    return crlf(lines)


def commands(phase):
    return {
        "stream": [("info", "STRMTEST.EXE info"), ("run", "STRMTEST.EXE run"),
                   ("cancel", "STRMTEST.EXE cancel"), ("restart", "STRMTEST.EXE pending"),
                   ("filterfirst", "STRMTEST.EXE filterfirst"), ("exit", "STRMTEST.EXE exit-blocked"),
                   ("recover", "STRMTEST.EXE recover")],
        "large": [("large", "STRMTEST.EXE large")],
        "remove": [("remove", "STRMTEST.EXE remove"), ("readd", "GATETEST.EXE control WKBUSCTL 222004 02000000 0"),
                   ("recover", "STRMTEST.EXE recover")],
        "alias": [("two", "GATETEST.EXE two WKGATE0 interface"), ("reuse", "GATETEST.EXE reuse WKGATE0"),
                  ("child", "GATETEST.EXE child WKGATE0"), ("alias", "STRMTEST.EXE alias"),
                  ("exit", "STRMTEST.EXE exit-blocked"), ("recover", "STRMTEST.EXE recover")],
        "avs": [("lifecycle", "AVSTEST.EXE /synthetic /lifecycle /frames 6")],
    }[phase]


def capture_ready(label, failure):
    return ["SET N=", f":{label}", f"{KIT}\\GATETEST.EXE interfaces {CAPTURE} > C:\\CAPTURE.TXT",
            'FIND "interface: WDMIF#" C:\\CAPTURE.TXT > NUL', f"IF NOT ERRORLEVEL 1 GOTO {label}OK",
            "SET N=%N%x", f'IF "%N%"=="xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" GOTO {failure}',
            f"GOTO {label}", f":{label}OK", "TYPE C:\\CAPTURE.TXT > COM1"]


def batch(phase):
    lines = ["@ECHO OFF", f"ECHO ##CAPTURE {phase}##>COM1"] + capture_ready("READY", "FAILED")
    for name, cmd in commands(phase):
        tag = name.upper()[:7]
        lines += [f"ECHO ##STEP {name}##>COM1"]
        run = f"{KIT}\\{cmd} > C:\\CAPTURE.TXT"
        if name == "readd":
            lines += ["SET N=", ":RETRY", run, 'FIND "control 00222004: 0 bytes:" C:\\CAPTURE.TXT > NUL',
                      "IF NOT ERRORLEVEL 1 GOTO ADDOK", "SET N=%N%x",
                      'IF "%N%"=="xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" GOTO READDNO', "GOTO RETRY", ":ADDOK"]
        else:
            lines += [run, f"IF ERRORLEVEL 1 GOTO {tag}NO"]
        lines += [f"ECHO ##STATUS {name} PASS##>>C:\\CAPTURE.TXT", f"GOTO {tag}OUT", f":{tag}NO",
                  f"ECHO ##STATUS {name} FAIL##>>C:\\CAPTURE.TXT", f":{tag}OUT", "TYPE C:\\CAPTURE.TXT > COM1"]
        if name == "readd":
            lines += capture_ready("REPLUG", "FAILED")
    lines += ["GOTO DONE", ":FAILED", "ECHO ##CAPTURE INTERFACE MISSING##>COM1", "TYPE C:\\CAPTURE.TXT > COM1",
              ":DONE", f"ECHO {END}>COM1"]
    return crlf(lines)


def prepare(a, phase, directory, rig):
    names = inputs(phase)
    fs = rig.ww.Fat12(a.boot.read_bytes())
    for name in rig.ww.BOOT_DROP:
        fs.delete(name)
    setup = ["@ECHO OFF", "C:", f"MD {KIT}", f"MD {WINDOWS}\\SYSTEM32", f"MD {DRIVER_DIR}"]
    for name in names + ["CAPTURE.BAT"]:
        folder = KIT if name in LIBRARIES or not name.endswith(".SYS") else DRIVER_DIR
        setup += [f"COPY B:\\{name} {folder}\\{name}", "IF ERRORLEVEL 1 GOTO FAILED"]
    import_reg = fr"{WINDOWS}\REGEDIT.EXE /L:{WINDOWS}\SYSTEM.DAT /R:{WINDOWS}\USER.DAT"
    files = []
    if a.leg.startswith("w95-"):
        # Retail's real-mode REGEDIT requires the DOS version shipped on the disk.
        autoexec = directory / "IMPORT.BAT"
        autoexec.write_bytes(crlf(["@ECHO OFF", f"IF EXIST {KIT}\\REG.DON GOTO DONE",
                                    f"{import_reg} {KIT}\\SETUP.REG", f"ECHO DONE>{KIT}\\REG.DON", ":DONE"]))
        files.append(autoexec)
        setup += [f"COPY B:\\SETUP.REG {KIT}\\SETUP.REG", "IF ERRORLEVEL 1 GOTO FAILED",
                  r"COPY /Y B:\IMPORT.BAT C:\AUTOEXEC.BAT", "IF ERRORLEVEL 1 GOTO FAILED"]
    else:
        setup.append(f"{import_reg} B:\\SETUP.REG")
    setup += ["ECHO ##DONE##>COM1", "GOTO END", ":FAILED", "ECHO ##SETUPFAIL##>COM1", ":END"]
    fs.add("AUTOEXEC.BAT", crlf(setup))
    fs.add("CONFIG.SYS", crlf(["FILES=30"]))
    boot, data = directory / "boot-a.img", directory / "data-b.img"
    boot.write_bytes(fs.img)
    reg, cap = directory / "SETUP.REG", directory / "CAPTURE.BAT"
    reg.write_bytes(registry(phase, rig))
    cap.write_bytes(batch(phase))
    rig.floppy.make(str(data), [str(p) for p in [*(a.pkg / name for name in names), reg, cap, *files]],
                    label="WKCAPTURE")
    return boot, data


def step(serial, name):
    match = re.search(rf"^##STEP {name}##\s*\n(.*?)^##STATUS {name} PASS##\s*$", serial, re.M | re.S)
    if not match or "##STEP " in match[1] or "##STATUS " in match[1]:
        return ""
    return match[1]


def pattern(log, expression):
    return re.search(expression, log, re.M) is not None


def exit_rundown(debug):
    # The recovery pin's open bounds the exit trace. Recovery sends its own CLEANUP and CLOSE.
    _, blocked, tail = debug.partition(WAIT_BLOCKED + "\n")
    trace, recovery, _ = tail.partition(STREAM_OPEN + "\n")
    events = trace.splitlines()
    if not blocked or not recovery or any(events.count(event) != 2 for event in (CLOSE_NOTICE, CLEANUP, CLOSE)):
        return False
    # VWIN32 can defer close notices until the blocked thread returns at its own deadline.
    notice = events.index(CLOSE_NOTICE)
    returns = [(i, event) for i, event in enumerate(events) if event.startswith("WINWDM video gateway: long WAIT returned ")]
    if len(returns) != 1:
        return False
    index, status = returns[0]
    return (status == WAIT_TIMEOUT and index < notice) or (status == WAIT_ABORTED and index > notice)


def checks(phase, serial, debug, child):
    steps = {name: step(serial, name) for name, _ in commands(phase)}
    found = {f"{name} command passed": bool(out) for name, out in steps.items()}
    found["guest batch ended"] = END in serial
    found["gateway started without a fatal exception"] = (
        "WINWDM: stage 2 started" in debug and "fatal exception" not in debug.lower())
    if phase in ("stream", "alias", "remove"):
        recovery = steps["recover"]
        found["all seven read places reused and captured a frame"] = (
            "PASS all seven gateway read places available to a new client" in recovery and
            recovery.count("PASS patterned sample on a recovered read place") == 7)
    if phase in ("stream", "alias"):
        ending = steps["exit"]
        before = re.search(r"^STRMTEST: exit (filter slot \d+ pin slot \d+)$", ending, re.M)
        after = re.search(r"^STRMTEST: recovery (filter slot \d+ pin slot \d+)$", recovery, re.M)
        found["client exited with WAIT blocked"] = "exiting with WAIT blocked and pin and filter open" in ending
        found["WAIT returned and I/O manager closed both exit bindings"] = exit_rundown(debug)
        found["new client reused both exit binding places"] = bool(before and after and before[1] == after[1])
    if phase == "stream":
        found["stream pin created and passed its state transitions"] = (
            "PASS a pin:" in steps["info"] and "PASS the pin's state (KSSTATE_RUN)" in steps["run"] and
            all(f"WKSTRM: state {state}," in debug for state in range(4)))
        found["all 24 patterned stream reads passed"] = len(re.findall(r"^PASS read \d+ \(", steps["run"], re.M)) == 24
        found["two reads held and one cancelled by token"] = all(mark in steps["cancel"] for mark in (
            "PASS two reads held while paused", "PASS targeted gateway cancellation",
            "PASS the other read remains held", "PASS read after targeted cancellation"))
        found["STOP and restart delivered another patterned sample"] = (
            "PASS patterned sample after STOP and restart" in steps["restart"])
        found["pin outlived its filter handle and instance count recovered"] = all(
            mark in steps["filterfirst"] for mark in ("PASS the filter's handle closed before the pin's",
                "PASS a read with the filter's handle closed", "PASS pin 0's instances after both closed: 0"))
    if phase == "large":
        found["whole 614400-byte drained frame and sentinels"] = (
            "PASS 614400-byte patterned sample and sentinels" in steps["large"] and "wkstrml.sys" in debug.lower())
    if phase == "remove":
        found["one WAIT blocked and a second read queued before withdrawal"] = (
            "PASS one WAIT blocked and a second read queued" in steps["remove"] and WAIT_BLOCKED in debug and
            "WKSTRM: surprise removal with 2 reads held" in debug)
        found["WAIT and both reads ended with removal and no sample"] = WAIT_REMOVED in debug and all(mark in steps["remove"] for mark in (
            "PASS blocked WAIT returned device removal", "PASS reads completed STATUS_DEVICE_REMOVED with no sample: 2 of 2"))
        found["removed pin and filter closed"] = all(mark in steps["remove"] for mark in (
            "PASS removed pin closed", "PASS removed filter closed"))
        events = re.findall(rf"^WINWDM PnP: {re.escape(child)}: (\w+) 00000000$", debug, re.M)
        sequence = [e for e in events if e in ("START_DEVICE", "SURPRISE_REMOVAL", "REMOVE_DEVICE")]
        found["same child started, surprise-removed, removed and restarted"] = sequence == [
            "START_DEVICE", "SURPRISE_REMOVAL", "REMOVE_DEVICE", "START_DEVICE"]
    if phase == "alias":
        found["legacy link and interface each answered its own binding"] = (
            pattern(steps["two"], r"^echo: .*file=\s+in=first$") and
            pattern(steps["two"], r"^echo: .*file=\\?pin\s+in=second$"))
        found["legacy handle reuse and child exit callbacks"] = (
            "in=before" in steps["reuse"] and "in=after" in steps["reuse"] and
            "child: ended" in steps["child"] and "in=parent" in steps["child"] and
            "WKGATE: cleanup" in debug and "WKGATE: close" in debug)
        found["video handles, processes, duplicate and reused number did not alias"] = all(
            mark in steps["alias"] for mark in ("PASS two live WDMKIT handles use distinct bindings",
                "PASS two live processes keep their own WDMKIT bindings",
                "PASS duplicate does not address the original binding", "PASS closing duplicate leaves original usable",
                "PASS old token refused on the reused handle number"))
    if phase == "avs":
        found["synthetic AVStream bound through the hosted KS library"] = (
            "library ks.sys" in debug.lower() and "wkavst.sys" in debug.lower())
        found["AVStream delivered six checked frames and passed its lifecycle"] = all(
            mark in steps["lifecycle"] for mark in ("AVSTEST: PASS 6 of 6 frames",
                "filter close started before capture on its pin", "PASS targeted cancellation with two WDMKIT reads held",
                "PASS read after STOP and restart", "PASS pin instance count recovered after filter-before-pin close"))
    return found


def run_phase(a, phase, directory, rig):
    boot, data = prepare(a, phase, directory, rig)
    if a.prepare:
        return {}
    disk = directory / "disk.qcow2"
    try:
        rig.ww.overlay(rig.ww.qemu_img_for(a.qemu), str(a.base), str(disk))
        drive = ["-drive", f"file={disk},format=qcow2,if=ide,index=0"]
        ready = rig.ww.w95_boot(a, str(directory), "setup", drive + [
            "-drive", f"file={boot},format=raw,if=floppy,index=0",
            "-drive", f"file={data},format=raw,if=floppy,index=1", "-boot", "a",
        ], 240, lambda serial, _: b"##DONE##" in serial or b"##SETUPFAIL##" in serial)
        if not ready or "##DONE##" not in read(directory / "setup-serial.log"):
            return {"setup boot completed": False}
        finished = rig.ww.w95_boot(a, str(directory), "run", drive + [
            "-boot", "c", "-device", "edu,addr=0x6",
        ], 420, lambda serial, _: END.encode("ascii") in serial)
        witnesses = checks(phase, read(directory / "run-serial.log"), read(directory / "run-debugcon.log"),
                           child_instance(rig.EDU_ID, 2))
        return {"setup boot completed": True, "run boot completed": finished, **witnesses}
    finally:
        disk.unlink(missing_ok=True)


def selftest():
    def require(ok, name):
        if not ok:
            raise RuntimeError(f"gateway capture selftest: {name}")

    serial = "##STEP large##\nPASS 614400-byte patterned sample and sentinels\n##STATUS large PASS##\n" + END
    debug = "WINWDM: stage 2 started\nWKSTRML.SYS\n"
    require(all(checks("large", serial, debug, "").values()), "large frame witnesses accepted")
    require(not all(checks("large", serial.replace("large PASS", "large FAIL"), debug, "").values()),
            "unsuccessful client rejected")
    require(not step("##STEP alias##\n##STEP exit##\n##STATUS alias PASS##\n", "alias"), "wrong step rejected")
    close = [CLOSE_NOTICE, CLEANUP, CLOSE]
    recovered = [STREAM_OPEN, CLEANUP, CLOSE, CLEANUP, CLOSE, ""]
    expired = "\n".join([WAIT_BLOCKED, WAIT_TIMEOUT, *close, *close, *recovered])
    aborted = "\n".join([WAIT_BLOCKED, CLOSE_NOTICE, WAIT_ABORTED, CLEANUP, CLOSE, *close, *recovered])
    require(exit_rundown(expired), "timeout before process close accepted")
    require(exit_rundown(aborted), "close-driven abort accepted")
    require(not exit_rundown(expired.replace(WAIT_TIMEOUT, WAIT_REMOVED)), "unrelated status rejected")
    require(not exit_rundown(expired.replace(WAIT_TIMEOUT, WAIT_ABORTED)), "abort before close rejected")
    require(not exit_rundown(aborted.replace(WAIT_ABORTED, WAIT_TIMEOUT)), "timeout after close rejected")
    require(not exit_rundown(expired.replace(CLEANUP + "\n", "", 1)), "recovery cleanup cannot stand in for exit")
    require(not exit_rundown(expired.replace(WAIT_TIMEOUT, "")), "missing WAIT return rejected")
    child = r"WKBUS\CHILD2\D9E02504&2"
    start = f"WINWDM PnP: {child}: START_DEVICE 00000000\n"
    surprise = f"WINWDM PnP: {child}: SURPRISE_REMOVAL 00000000\n"
    remove = f"WINWDM PnP: {child}: REMOVE_DEVICE 00000000\n"
    removal_check = "same child started, surprise-removed, removed and restarted"
    trace = "WINWDM: stage 2 started\n" + start + WAIT_BLOCKED + "\n" + surprise + remove + WAIT_REMOVED + "\n"
    require(checks("remove", "", trace + start, child)[removal_check], "same child restarted in a multiline log")
    require(not checks("remove", "", trace, child)[removal_check], "missing child restart rejected")
    require(not checks("remove", "", trace + start.replace("&2", "&3"), child)[removal_check],
            "different child restart rejected")
    require(not checks("remove", "", trace + start.replace("00000000", "c0000001"), child)[removal_check],
            "failed child restart rejected")
    for phase in DRIVERS:
        media = batch(phase)
        require(b"\r\n" in media and b"GOTO FAILED" in media, f"{phase} batch and readiness timeout")
        require(DRIVERS[phase] in inputs(phase), f"{phase} fixture present")
    print("gateway capture selftest: witnesses, failure markers and media recipes passed")
    return 0


def main():
    if sys.argv[1:] == ["selftest"]:
        return selftest()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("leg", choices=LEGS)
    for name in ("rig", "base", "boot", "pkg", "run"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--prepare", action="store_true")
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--commit", required=True)
    a = parser.parse_args()
    a.run.mkdir(parents=True)
    result = {"leg": a.leg, "commit": a.commit, "prepared_only": a.prepare, "phases": {}}
    rc = 0
    try:
        system = a.leg.split("-", 1)[0]
        result["base_sha256"] = digest(a.base)
        if result["base_sha256"] != BASES[system]:
            raise ValueError(f"base does not match the pinned {system} disk")
        result["boot_sha256"] = hashlib.sha256(a.boot.read_bytes()).hexdigest()
        sys.path.insert(0, str(a.rig / "osr2"))
        import ww95rig as rig

        for phase in LEGS[a.leg]:
            directory = a.run / phase
            directory.mkdir()
            phase_result = {"package": {name: digest(a.pkg / name) for name in inputs(phase)}, "checks": {}}
            result["phases"][phase] = phase_result
            phase_result["checks"] = run_phase(a, phase, directory, rig)
            for name, ok in phase_result["checks"].items():
                print(f"{'PASS' if ok else 'FAIL'} {phase}: {name}")
                if not ok:
                    rc = 1
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        result["error"] = str(error)
        print(f"gateway capture reading: {error}", file=sys.stderr)
        rc = 2
    finally:
        result["exit"] = rc
        (a.run / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    return rc


if __name__ == "__main__":
    sys.exit(main())
