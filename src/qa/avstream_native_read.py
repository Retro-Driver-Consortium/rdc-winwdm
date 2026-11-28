"""Prepare and read native USB AVStream legs through the shared guest queue."""
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
from contextlib import contextmanager
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time


SYSTEMS = ("w2k", "98fe", "98se", "me")
CAMERA_HASH = "aeb89cf43376709cdd715d844e8cbb8f2be24d39795f45f7c84f21962f3a52ab"
MODEL_HASH = "4cfcc2fd6ba736b75f1c91de2f899d76f7d8ef59b9c330e6e46dbebcbd834bc7"
FRAMES = 8


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def batch(path, lines):
    path.write_bytes("\r\n".join(["@echo off", *lines, ""]).encode("ascii"))
    return path


def camera_inf(system):
    # Use a VID/PID match and the native Media class. The whole device
    # has one video function across two interfaces.
    private = system in ("98fe", "98se")
    sections = [
        "[Version]", 'Signature="$CHICAGO$"', "Class=MEDIA",
        "ClassGuid={4d36e96c-e325-11ce-bfc1-08002be10318}",
        'Provider="Retro Driver Consortium QA"', "",
        "[Manufacturer]", '"Retro Driver Consortium QA"=Models', "",
        "[Models]", '"AVStream test camera"=Camera,USB\\VID_046D&PID_094C', "",
    ]
    if system == "w2k":
        sections += [
            "[DefaultInstall]", "CopyFiles=CameraFiles", "",
            "[DefaultInstall.Services]", "AddService=AVSUVC,0,Original", "",
            "[Original]", "ServiceType=1", "StartType=3", "ErrorControl=1",
            r"ServiceBinary=%12%\USBVIDEO.SYS", "",
            "[Camera.NT]", "CopyFiles=CameraFiles", "",
            "[Camera.NT.Services]", "AddService=AVSUVC,2,Adopted", "",
            "[Adopted]", "ServiceType=1", "StartType=3", "ErrorControl=1",
            r"ServiceBinary=%12%\WKW120A.SYS", "",
            "[Camera.NT.Interfaces]",
        ]
    else:
        image = "WKW1209.SYS" if private else "USBVIDEO.SYS"
        # The 9x batch stages the driver before PnP so the OEM INF does
        # not have to recover a source path from the hardware wizard.
        sections += [
            "[Camera]", "AddReg=Loader", "",
            "[Loader]", "HKR,,DevLoader,,*NTKERN", f"HKR,,NTMPDriver,,{image}",
        ]
        if private:
            sections += ["HKR,Parameters,WkW120Image,0,USBVIDEO.SYS"]
        sections += ["", "[Camera.Interfaces]"]
    sections += [
        "AddInterface={65e8773d-8f56-11d0-a3b9-00a0c9223196},GLOBAL,Capture", "",
        "[Capture]", "",
    ]
    if system == "w2k":
        sections += [
            "[DestinationDirs]", "CameraFiles=12", "",
            "[CameraFiles]", "USBVIDEO.SYS", "",
            "[SourceDisksNames]", '1="AVStream QA media",,,', "",
            "[SourceDisksFiles]", "USBVIDEO.SYS=1", "",
        ]
    return "\r\n".join(sections).encode("ascii")


def prep_commands(system):
    private = system in ("98fe", "98se")
    nt = system == "w2k"
    wait = 'start "" /wait' if nt else "start /w"
    hostctl = r'"%windir%\WINWDM\HOST\HOSTCTL.EXE"'
    lines = [
        r"if exist A:\PREP.RUN goto end",
        r"echo staging media>A:\PREP.RUN",
        r"if exist %windir%\system32\drivers\USBVIDEO.SYS goto fail",
        r"md C:\AVS",
        r"if exist D:\AVSUVC.INF set AVSMEDIA=D:",
        r"if exist E:\AVSUVC.INF set AVSMEDIA=E:",
        r"if not exist %AVSMEDIA%\AVSUVC.INF goto fail",
        r"copy %AVSMEDIA%\*.* C:\AVS >A:\COPY.TXT",
        r"if errorlevel 1 goto fail",
        r"echo installing supplement>A:\PREP.RUN",
        wait + r" C:\AVS\SETUP.EXE /S",
        r"if errorlevel 1 goto fail",
        r"echo checking supplement files>A:\PREP.RUN",
    ]
    if nt:
        lines += [
            r"if not exist %windir%\system32\drivers\WKW120A.SYS goto fail",
            r"if not exist %windir%\system32\drivers\WKW120.SYS goto fail",
            r"echo checking WDM 1.20 option>A:\PREP.RUN",
            hostctl + r" wdm120 >A:\WDM120.TXT 2>&1",
            r"if errorlevel 1 goto fail",
            r"echo registering camera service>A:\PREP.RUN",
            r'start "" /wait rundll32.exe setupapi,InstallHinfSection DefaultInstall 128 C:\AVS\AVSUVC.INF',
            r"if not exist %windir%\system32\drivers\USBVIDEO.SYS goto fail",
            r"echo adopting camera service>A:\PREP.RUN",
            hostctl + r" wdm120 adopt AVSUVC >A:\ADOPT.TXT 2>&1",
            r"if errorlevel 1 goto fail",
            r"regedit /e A:\AVSUVC.REG HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\AVSUVC",
            r"echo staging camera INF>A:\PREP.RUN",
            r"C:\AVS\AVSTEST.EXE /stage-inf C:\AVS\AVSUVC.INF >A:\INF.TXT",
            r"if errorlevel 1 goto fail",
        ]
    else:
        lines += [
            r"if not exist %windir%\system\WKW120\WKW120.VXD goto fail",
            r"if not exist %windir%\system\WKW120\WKW120.SYS goto fail",
            r"echo staging camera image>A:\PREP.RUN",
        ]
        image = "WKW1209.SYS" if private else "USBVIDEO.SYS"
        driver = rf"%windir%\system32\drivers\{image}"
        lines += [
            rf"if exist {driver} goto fail",
            rf"copy C:\AVS\{image} {driver} >>A:\COPY.TXT",
            r"if errorlevel 1 goto fail",
        ]
        if private:
            lines += [
                r"if not exist %windir%\system\WKW120\WKW1209.SYS goto fail",
                r"if exist %windir%\system\USBVIDEO.SYS goto fail",
                r"copy C:\AVS\USBVIDEO.SYS %windir%\system\USBVIDEO.SYS >>A:\COPY.TXT",
                r"if errorlevel 1 goto fail",
            ]
        lines += [
            r"echo staging camera INF>A:\PREP.RUN",
            r"if exist %windir%\INF\OEMAVS.INF goto fail",
            r"copy C:\AVS\AVSUVC.INF %windir%\INF\OEMAVS.INF >>A:\COPY.TXT",
            r"if errorlevel 1 goto fail",
        ]
    lines += [r"echo PASS>A:\PREP.OK"]
    if not nt:
        lines += [r"C:\AVS\REBOOT95.EXE"]
    lines += ["goto end", ":fail", r"echo FAIL>A:\PREP.OK", ":end"]
    return lines


def prepare(a, floppy, pycdlib):
    a.run.mkdir(parents=True)
    media_dir = a.run / "media"
    media_dir.mkdir()
    inf = media_dir / "AVSUVC.INF"
    inf.write_bytes(camera_inf(a.system))
    private = a.system in ("98fe", "98se")
    nt = a.system == "w2k"
    prep = batch(media_dir / "PREP.BAT", prep_commands(a.system))
    read = batch(media_dir / "READ.BAT", [
        r"if exist A:\READ.RUN goto end",
        r"echo START>A:\READ.RUN",
        r"C:\AVS\AVSTEST.EXE /native /frames 8 >A:\CAPTURE.TXT",
        r"if errorlevel 1 goto fail",
        r"C:\AVS\AVSTEST.EXE /native /frames 8 /lifecycle >A:\CYCLE.TXT",
        r"if errorlevel 1 goto fail",
        r"echo PASS>A:\READ.OK", "goto end", ":fail", r"echo FAIL>A:\READ.OK", ":end",
    ])
    removed = batch(media_dir / "REMOVED.BAT", [
        r"if exist A:\REMOVED.RUN goto end",
        r"echo START>A:\REMOVED.RUN",
        r"C:\AVS\AVSTEST.EXE /native /frames 1 >A:\REMOVE.TXT",
        r"if not errorlevel 1 goto fail",
        r"echo DONE>A:\DONE.TXT", "goto end", ":fail", r"echo FAIL>A:\DONE.TXT", ":end",
    ])
    disk = a.run / "floppy.img"
    floppy.make(disk, [str(path) for path in (prep, read, removed)], label="AVSTREAM")
    files = {
        "SETUP.EXE": a.package / "SETUP.EXE",
        "AVSTEST.EXE": a.package / "AVSTEST.EXE",
        "USBVIDEO.SYS": a.camera, "AVSUVC.INF": inf,
    }
    if not nt:
        files["REBOOT95.EXE"] = a.package / "REBOOT95.EXE"
    if private:
        files["WKW1209.SYS"] = a.package / "WKW1209.SYS"
    iso_path = a.run / "media.iso"
    iso = pycdlib.PyCdlib()
    iso.new(interchange_level=1, vol_ident="NATIVE_AVS")
    for name, path in files.items():
        iso.add_file(str(path), iso_path=f"/{name};1")
    iso.write(str(iso_path))
    iso.close()
    readback = pycdlib.PyCdlib()
    readback.open(str(iso_path))
    for name, path in files.items():
        content = io.BytesIO()
        readback.get_file_from_iso_fp(content, iso_path=f"/{name};1")
        if hashlib.sha256(content.getbuffer()).hexdigest() != digest(path):
            raise RuntimeError(f"ISO readback hash disagrees for {name}")
    readback.close()
    (a.run / "inputs.json").write_text(json.dumps({
        "system": a.system, "base": digest(a.base), "model": digest(a.model),
        "media": {name: digest(path) for name, path in files.items()},
        "controller": "PIIX3 UHCI (guest native driver)", "uvc": "1.0 full speed",
    }, indent=2) + "\n", encoding="ascii")
    return disk, iso_path


def get(floppy, disk, name):
    try:
        return floppy.get(disk, name).decode("latin-1")
    except (KeyError, ValueError, OSError):
        return ""


@contextmanager
def simulator(a):
    with (a.run / "uvcsim.log").open("wb") as log:
        proc = subprocess.Popen(
            [sys.executable, "-I", "-B", "-u", str(a.model), "--speed", "full", "--uvc", "1.0",
             "--port", str(a.port + 1), "--log", str(a.run / "uvcsim.jsonl")],
            stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
        )
        try:
            deadline = time.monotonic() + 15
            while b"SIMULATED UVC camera listening" not in (a.run / "uvcsim.log").read_bytes():
                if time.monotonic() > deadline or proc.poll() is not None:
                    raise RuntimeError("UVC model did not listen")
                time.sleep(0.2)
            yield
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=12)


@contextmanager
def guest(a, q, overlay, disk, iso, phase, camera=False):
    machine = "pc,acpi=off,usb=off" if a.system == "w2k" else "pc,usb=off"
    args = [
        str(a.qemu), "-machine", machine, "-cpu", "pentium3", "-m", "256",
        "-rtc", "base=localtime", "-nic", "none", "-vga", "cirrus" if a.system == "w2k" else "std",
        "-display", "none", "-monitor", "none", "-boot", "c", "-no-reboot",
        "-qmp", f"tcp:127.0.0.1:{a.port},server=on,wait=off",
        "-serial", f"file:{a.run / (phase + '-com1.log')}",
        "-debugcon", f"file:{a.run / (phase + '-debug.log')}",
        "-global", "isa-debugcon.iobase=0xe9",
        "-drive", f"file={overlay},format=qcow2,if=ide,index=0",
        "-drive", f"file={iso},format=raw,if=ide,index=2,media=cdrom,readonly=on",
        "-drive", f"file={disk},format=raw,if=floppy,cache=writethrough",
        "-device", "piix3-usb-uhci,id=uhci",
    ]
    if camera:
        args += ["-chardev", f"socket,id=uvc,host=127.0.0.1,port={a.port + 1},server=off"]
    if a.system == "98fe":
        args += ["-icount", "shift=3,sleep=off"]
    (a.run / f"{phase}-command.txt").write_text(subprocess.list2cmdline(args) + "\n", encoding="ascii")
    with (a.run / f"{phase}-qemu.log").open("wb") as output:
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT)
        try:
            yield proc
        finally:
            if proc.poll() is None:
                try:
                    q.qmp(a.port, "quit", timeout=4)
                    proc.wait(timeout=10)
                except (OSError, q.QmpError, subprocess.TimeoutExpired):
                    proc.kill()
                    proc.wait(timeout=10)


def launch_state(system, screen):
    white = (255, 255, 255)
    if system == "w2k":
        # The RTM base has a classic 800x600 logon and a different palette.
        if (screen.w, screen.h) != (800, 600):
            return None
        gray = (214, 211, 206)
        if all((screen.px(x, 572), screen.px(x, 573), screen.px(x, 574)) == (gray, white, gray)
               for x in (300, 700)):
            return "desktop"
        if (screen.px(10, 300) == (57, 109, 165)
                and screen.px(194, 119) == (8, 36, 107)
                and screen.px(595, 120) == (165, 199, 239)
                and screen.px(195, 220) == white
                and screen.px(208, 240) == gray
                and screen.px(515, 278) == white):
            return "logon"
    elif screen.w >= 600 and screen.h >= 400:
        # Sample the taskbar bevel away from Start and Quick Launch icons.
        gray = (192, 199, 200)
        if all((screen.px(x, screen.h - 28), screen.px(x, screen.h - 27),
                screen.px(x, screen.h - 25)) == (gray, white, gray)
               for x in (screen.w // 2, screen.w * 3 // 4)):
            return "desktop"
    return None


def run_dialog(screen, screens):
    title = screens.titlebar(screen)
    if not title:
        return False
    y, left, right = title
    # The dark portion of the title gradient can end before the frame.
    return (left <= 50 and screen.h - 240 <= y <= screen.h - 90 and right - left < 440
            and screens.face_share(screen, *title) >= screens.FACE_SHARE_MIN
            and screens.white_field(screen, y, left, min(left + 440, screen.w - 1)))


def send_batch(a, q, screens, name):
    scratch = str(a.run / "desk.ppm")
    q.send_chord(a.port, "win-r")
    for _ in range(4):
        time.sleep(1)
        screen = q.grab(a.port, scratch)
        if run_dialog(screen, screens):
            q.send_chord(a.port, "home")
            q.send_chord(a.port, "shift-end")
            q.send_text(a.port, f"A:\\{name}.BAT")
            screen = q.grab(a.port, scratch)
            if run_dialog(screen, screens):
                q.send_chord(a.port, "ret")
                return True
            break
    q.write_png(str(a.run / f"{name.lower()}-run-focus.png"), screen)
    print(f"Run dialog focus not confirmed for {name}.BAT")
    return False


def watch_9x(a, q, screens, watcher, screen):
    title = screens.titlebar(screen)
    if title and title[0] > screen.h - 90:
        # A selection near the bottom of an inactive copy dialog can
        # resemble a title bar. Leave the keyboard alone while it is open.
        return True
    if a.system == "98se" and title == (25, 25, 459):
        # The generic scan wizard opens at the upper left. Device-specific
        # setup on this base uses the same caption in a centered window.
        caption = bytes(min(screen.px(x, y)) > 235
                        for y in range(25, 41) for x in range(25, 200))
        if hashlib.sha256(caption).hexdigest().startswith("73ba938c3c439a67"):
            name = watcher.keep(screen, "generic-wizard")
            q.send_chord(a.port, "esc")
            print(f"98 SE generic Add New Hardware Wizard: Escape ({name})")
            return True
    if title == (190, 131, 514) and screens.dialog98(screen) == "box":
        # The controller, hub and camera progress boxes have no buttons.
        return True
    watcher.look9x(screen)
    return title is not None and screens.dialog98(screen) != "other"


def look(a, q, screens, watcher):
    if a.system == "w2k":
        return watcher.look()
    screen = q.grab(a.port, str(a.run / "watch.ppm"))
    return watch_9x(a, q, screens, watcher, screen)


def wait_file(a, q, watcher, screens, proc, floppy, disk, marker, timeout, command):
    deadline = time.monotonic() + timeout
    next_launch = time.monotonic()
    started = command + ".RUN"
    logon_sent = False
    last_stage = ""
    while time.monotonic() < deadline:
        stage = get(floppy, disk, started).strip()
        if stage and stage != last_stage:
            print(f"{started}: {stage}")
            last_stage = stage
        data = get(floppy, disk, marker).strip()
        if data:
            print(f"{marker}: {data}")
            if data == "FAIL" and proc.poll() is None:
                q.shot(a.port, str(a.run / f"{command.lower()}-failed.png"), str(a.run / "desk.ppm"))
            return data
        if proc.poll() is not None:
            break
        try:
            answered = look(a, q, screens, watcher)
            if not answered and not last_stage and time.monotonic() >= next_launch:
                screen = q.grab(a.port, str(a.run / "desk.ppm"))
                state = launch_state(a.system, screen)
                if state == "logon" and command == "PREP" and not logon_sent:
                    q.send_chord(a.port, "ret")
                    logon_sent = True
                    print("Windows 2000 Administrator logon submitted with blank password")
                elif state == "desktop" and (a.system == "w2k" or screens.dialog98(screen) == "other"):
                    if send_batch(a, q, screens, command):
                        print(f"Requested {command}.BAT from the Run dialog")
                        next_launch = time.monotonic() + 25
        except (OSError, ValueError, q.QmpError) as err:
            print(f"Guest screen or input unavailable: {err}")
        time.sleep(3)
    rc = proc.poll()
    reason = f"guest exited ({rc})" if rc is not None else f"timed out after {timeout}s"
    stage = get(floppy, disk, started).strip() or "absent"
    print(f"FAIL waiting for {marker}: {reason}, {started}: {stage}")
    if rc is None:
        q.shot(a.port, str(a.run / f"{command.lower()}-timeout.png"), str(a.run / "desk.ppm"))
    return ""


def frame_witness(client, events):
    video = re.search(r"^video (\d+) x (-?\d+) bits \d+ compression ([0-9a-f]{8}) sample (\d+) image \d+$",
                      client, re.M | re.I)
    samples = re.findall(r"^frame (\d+) bytes (\d+) checksum ([0-9a-f]{8})(?: time ([0-9a-f]{16}).*)?$",
                         client, re.M | re.I)
    if not video or [int(s[0]) for s in samples] != list(range(1, FRAMES + 1)):
        return False
    width, height, compression, fixed = video.groups()
    width, height, fixed = int(width), abs(int(height)), int(fixed)
    kind = {"32595559": "yuy2", "47504a4d": "mjpeg"}.get(compression.lower())
    sizes = [int(sample[1]) for sample in samples]
    return (
        f"AVSTEST: PASS {FRAMES} of {FRAMES} frames" in client
        and len({sample[2] for sample in samples}) > 1
        and all(sizes)
        and (not fixed or all(size == fixed for size in sizes))
        and (kind != "yuy2" or all(size == width * height * 2 for size in sizes))
        and any(event["event"] == "commit" and
                (event["width"], event["height"], event["kind"]) == (width, height, kind)
                for event in events)
    )


def capture(a, q, watcher, screens, proc, floppy, disk):
    # Let the native controller finish starting before presenting the camera.
    time.sleep(25)
    q.qmp(a.port, "device_add", {"driver": "usb-redir", "id": "camera", "chardev": "uvc",
                                 "bus": "uhci.0", "port": "1"})
    print("QMP accepted camera attachment to native UHCI")
    deadline = time.monotonic() + 90
    while time.monotonic() < deadline and proc.poll() is None:
        try:
            look(a, q, screens, watcher)
        except (OSError, ValueError, q.QmpError) as err:
            print(f"Guest screen or input unavailable: {err}")
        time.sleep(3)
    if proc.poll() is None:
        (a.run / "usb-before-removal.txt").write_text(q.hmp(a.port, "info usb"), encoding="ascii")
    if wait_file(a, q, watcher, screens, proc, floppy, disk, "READ.OK", 180, "READ") != "PASS":
        return False
    q.qmp(a.port, "device_del", {"id": "camera"})
    print("QMP accepted camera removal")
    time.sleep(15)
    return wait_file(a, q, watcher, screens, proc, floppy, disk, "DONE.TXT", 45, "REMOVED") == "DONE"


def reading(a, q, screens, floppy, disk, iso, overlay):
    def watch(prefix):
        current = screens.Watcher(a.port, "qwerty", "xp" if a.system == "w2k" else "9x", str(a.run), print)
        current.prefix = prefix + "-"
        current.copy_dirs = [r"C:\AVS", r"C:\WINDOWS\OPTIONS\CABS", r"C:\WINDOWS\SYSTEM32\DRIVERS"]
        return current

    def setup(proc, watcher):
        passed = wait_file(a, q, watcher, screens, proc, floppy, disk,
                           "PREP.OK", 240, "PREP") == "PASS"
        if passed:
            print("PASS WDM 1.20 supplement and native camera INF staged")
        return passed

    if a.system == "w2k":
        with simulator(a), guest(a, q, overlay, disk, iso, "setup", camera=True) as proc:
            watcher = watch("setup")
            return setup(proc, watcher) and capture(a, q, watcher, screens, proc, floppy, disk)
    with guest(a, q, overlay, disk, iso, "setup") as proc:
        if not setup(proc, watch("setup")):
            return False
        proc.wait(timeout=90)
    with simulator(a), guest(a, q, overlay, disk, iso, "capture", camera=True) as proc:
        return capture(a, q, watch("capture"), screens, proc, floppy, disk)


def result(a, floppy, disk, completed):
    logs = {}
    for name in ("COPY.TXT", "PREP.RUN", "PREP.OK", "SETUP.TXT", "INF.TXT", "ADOPT.TXT", "AVSUVC.REG", "WDM120.TXT",
                 "CAPTURE.TXT", "CYCLE.TXT", "REMOVE.TXT", "READ.RUN", "READ.OK", "REMOVED.RUN", "DONE.TXT"):
        logs[name] = get(floppy, disk, name)
        if logs[name]:
            (a.run / name).write_bytes(logs[name].encode("latin-1"))
    trace = a.run / "uvcsim.jsonl"
    events = [json.loads(line) for line in trace.read_text(encoding="ascii").splitlines()] if trace.exists() else []
    debug = "\n".join(path.read_text(encoding="latin-1") for path in sorted(a.run.glob("*-debug.log")))
    checks = {
        "setup and camera INF": logs["PREP.OK"].strip() == "PASS",
        "native camera capture interface": r"native capture devnode usb\vid_046d&pid_094c"
        in logs["CAPTURE.TXT"].lower(),
        "UVC 1.0 full-speed isochronous stream": any(e["event"] == "connected" and e.get("uvc") == "100"
                                                    and e.get("speed") == "full" for e in events)
        and {"probe", "commit", "stream_start", "frame"} <= {e["event"] for e in events}
        and any(e["event"] == "alternate" and e["interface"] == 1 and e["alternate"] > 0 for e in events),
        "eight complete changing frames in the committed format": frame_witness(logs["CAPTURE.TXT"], events),
        "capture lifecycle": all(line in logs["CYCLE.TXT"] for line in
                                 ("PASS cancel on issuing thread exit", "PASS STOP with another thread's read pending",
                                  "PASS read after restart", "PASS close from another thread",
                                  f"AVSTEST: PASS {FRAMES} of {FRAMES} frames")),
        "camera interface gone after removal": completed and
        "no more matching native camera capture interfaces" in logs["REMOVE.TXT"] and
        "FAIL native SetupAPI" not in logs["REMOVE.TXT"],
    }
    if a.system == "w2k":
        checks["adopted service selected WKW120A.SYS"] = "wkw120a.sys" in logs["ADOPT.TXT"].lower()
    elif a.system in ("98fe", "98se"):
        checks["VXDLDR private group bound"] = "WKW120: private AVStream group bound" in debug
        checks["camera entry completed"] = "WKW120: AVStream target DriverEntry completed" in debug
    else:
        checks["native camera used without private KS retry"] = (
            checks["native camera capture interface"] and
            "WKW120: private AVStream group bound" not in debug
        )
    for label, passed in checks.items():
        print(f"{'PASS' if passed else 'FAIL'} {label}")
    (a.run / "result.json").write_text(json.dumps({"checks": checks}, indent=2) + "\n", encoding="ascii")
    return 0 if all(checks.values()) else 1


def queue_id_matches(system, job_id):
    return re.fullmatch(rf"avs-9x-{system}-[1-9][0-9]*", job_id) is not None


def selftest():
    for system in SYSTEMS:
        inf = camera_inf(system)
        assert b"USB\\VID_046D&PID_094C" in inf and b",GLOBAL,Capture" in inf
        assert (b"WkW120Image" in inf) == (system in ("98fe", "98se"))
        assert (b"AddService=AVSUVC,2,Adopted" in inf) == (system == "w2k")
        commands = "\n".join(prep_commands(system))
        if system == "w2k":
            assert commands.count(r'"%windir%\WINWDM\HOST\HOSTCTL.EXE" wdm120') == 2
            assert "AVSKIT" not in commands
        else:
            image = "USBVIDEO.SYS" if system == "me" else "WKW1209.SYS"
            destination = rf"%windir%\system32\drivers\{image}"
            assert f"NTMPDriver,,{image}".encode("ascii") in inf and b"CopyFiles" not in inf
            assert commands.index(f"if exist {destination} goto fail") < commands.index(
                rf"copy C:\AVS\{image} {destination}") < commands.index(r"copy C:\AVS\AVSUVC.INF")
    client = "\n".join(["video 160 x -120 bits 16 compression 32595559 sample 38400 image 38400",
                         *(f"frame {n} bytes 38400 checksum {n:08x}" for n in range(1, FRAMES + 1)),
                         f"AVSTEST: PASS {FRAMES} of {FRAMES} frames"])
    event = {"event": "commit", "kind": "yuy2", "width": 160, "height": 120}
    assert frame_witness(client, [event])
    assert not frame_witness(client.replace("bytes 38400", "bytes 38000"), [event])
    assert not frame_witness(client, [dict(event, height=240)])
    assert not frame_witness(re.sub(r"checksum [0-9a-f]{8}", "checksum 00000001", client), [event])
    assert queue_id_matches("w2k", "avs-9x-w2k-2")
    assert not queue_id_matches("w2k", "avs-9x-me-2")
    assert not queue_id_matches("me", "avs-9x-me-2-extra")

    class Screen:
        def __init__(self, w, h, pixels):
            self.w, self.h, self.pixels = w, h, pixels

        def px(self, x, y):
            return self.pixels.get((x, y), (0, 0, 0))

    white = (255, 255, 255)
    for system, width, height, columns, rows in (
        ("w2k", 800, 600, (300, 700), (572, 573, 574)),
        ("98se", 640, 480, (320, 480), (452, 453, 455)),
        ("me", 640, 480, (320, 480), (452, 453, 455)),
    ):
        gray = (214, 211, 206) if system == "w2k" else (192, 199, 200)
        pixels = {(x, y): rgb for x in columns for y, rgb in zip(rows, (gray, white, gray))}
        # The previous samples landed on the Start border or toolbar icons.
        pixels.update({(55, height - 8): (0, 0, 0), (105, height - 8): (0, 0, 255)})
        assert launch_state(system, Screen(width, height, pixels)) == "desktop"
        pixels[columns[0], rows[1]] = gray
        assert launch_state(system, Screen(width, height, pixels)) is None

    logon = {(10, 300): (57, 109, 165), (194, 119): (8, 36, 107),
             (595, 120): (165, 199, 239), (195, 220): white,
             (208, 240): (214, 211, 206), (515, 278): white}
    assert launch_state("w2k", Screen(800, 600, logon)) == "logon"
    logon[194, 119] = (132, 130, 132)
    assert launch_state("w2k", Screen(800, 600, logon)) is None
    print("PASS native AVStream INF, capture witness and desktop selftest")


def main():
    if sys.argv[1:] == ["selftest"]:
        selftest()
        return 0
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", choices=SYSTEMS)
    for arg in ("base", "camera", "model", "package", "run", "qemu", "xp98_rig", "floppy_lib"):
        parser.add_argument("--" + arg.replace("_", "-"), type=Path, required=True)
    parser.add_argument("--port", type=int)
    parser.add_argument("--prepare", action="store_true")
    a = parser.parse_args()
    if not a.prepare and (os.environ.get("GUESTQ_OWNER") != "avs" or not a.port or
                          not queue_id_matches(a.system, os.environ.get("GUESTQ_ID", ""))):
        parser.error("the live reading requires the matching avs guest queue job")
    for path, expected in ((a.camera, CAMERA_HASH), (a.model, MODEL_HASH)):
        if digest(path) != expected:
            parser.error(f"input hash mismatch: {path}")
    sys.path[:0] = [str(a.xp98_rig), str(a.xp98_rig / "pylib"), str(a.floppy_lib)]
    import floppy
    import pycdlib
    import qemuguest as q
    import screens
    disk, iso = prepare(a, floppy, pycdlib)
    image_tool = a.qemu.with_name("qemu-img.exe")
    overlay = a.run / "disk.qcow2"
    q.new_overlay(str(image_tool), str(a.base), q.image_format(str(image_tool), str(a.base)), str(overlay))
    print(f"PASS {a.system} original camera hash, prepared media and read-only base with private overlay")
    if a.prepare:
        return 0
    try:
        completed = reading(a, q, screens, floppy, disk, iso, overlay)
    except (RuntimeError, OSError, q.QmpError, subprocess.TimeoutExpired) as err:
        print(f"FAIL guest reading: {err}")
        completed = False
    return result(a, floppy, disk, completed)


if __name__ == "__main__":
    raise SystemExit(main())
