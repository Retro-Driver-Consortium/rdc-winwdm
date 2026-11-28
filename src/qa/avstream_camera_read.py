"""Read the XP camera on NT guest overlays using the stream-class guest rig."""
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
from types import SimpleNamespace


FRAMES = 8
UVC_PROFILE = "1.0"
READY = b"AVSTEST read pending in ACQUIRE\r\n"
CAPTURE_CATEGORY = "65e8773d-8f56-11d0-a3b9-00a0c9223196"
INSTALL = ("WINUSBNT.SYS", "USBINST.EXE")
CAPTURE = ("WDMHOST.SYS", "HOSTCTL.EXE", "AVSTEST.EXE")
BASES = {
    "nt40": "433b8135de12e9e717a23c75768c57a5adb09ab1049972fc24070d7cd7196010",
    "nt351": "ece7cfbda07969ab9fedfd5c00811a7350cd85123aba67aef100b7fae38414be",
}
INPUTS = {
    "USBVIDEO.SYS": "aeb89cf43376709cdd715d844e8cbb8f2be24d39795f45f7c84f21962f3a52ab",
    "UVCSIM.PY": "4cfcc2fd6ba736b75f1c91de2f899d76f7d8ef59b9c330e6e46dbebcbd834bc7",
    "WINUSBNT.SYS": "169c21afa002447e93e16691c5e1df9980b4a24aa817aa7ca5ad721abfc3eabc",
    "USBINST.EXE": "6fab088ea31f16e448c6ee051537c961c7b218d2816b8edbd2fae4b5c6678064",
    "harness.py": "d25150567391ee89d876b20a85bbd7617e665918c7fcf01bbc9db2a1b5b8549e",
    "nt/floppy.py": "7cec2b8c61bc27413139b356c2dd0639e58f835fd15993a68e3fc23663b1b8f3",
    "nt/ntvm.py": "4aa9d64dd6a455952658571d34f2e5857588603608e4e6446fc07bff92c6370e",
}
CONTROLLER = ["-device", "qemu-xhci,id=xh,addr=0x5,p2=4,p3=0"]

INSTALL_BATCH = r"""@echo off
A:\USBINST.EXE /install /keepi8042 /nomon /nogroup > A:\USBINST.TXT
if errorlevel 1 goto failed
if not exist "%SystemRoot%\System32\Drivers\WINUSBNT.SYS" goto failed
"""

CAMERA_SETUP = r"""@echo off
A:\HOSTCTL.EXE install usbvideo A:\USBVIDEO.SYS "USB\VID_046D&PID_094C" > A:\INST.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE start > A:\START.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE hold NUL 20 > nul
A:\HOSTCTL.EXE usb > A:\USB.TXT
"""

CAPTURE_BATCH = rf"""A:\AVSTEST.EXE /driver usbvideo /frames {FRAMES} > A:\CAPTURE.TXT
if errorlevel 1 goto failed
A:\AVSTEST.EXE /driver usbvideo /frames {FRAMES} /lifecycle > A:\CYCLE.TXT
if errorlevel 1 goto failed
A:\AVSTEST.EXE /driver usbvideo /frames {FRAMES} > A:\REOPEN.TXT
if errorlevel 1 goto failed
"""

UNPLUG_BATCH = r"""A:\AVSTEST.EXE /driver usbvideo /unplug-ready A:\READY.TXT > A:\UNPLUG.TXT
if errorlevel 1 goto failed
A:\HOSTCTL.EXE hold NUL 10 > nul
A:\HOSTCTL.EXE tree > A:\TREE.TXT
A:\HOSTCTL.EXE log > A:\HOST.TXT
"""

END_BATCH = r"""echo PASS> A:\STATUS.TXT
goto done
:failed
echo FAIL> A:\STATUS.TXT
:done
echo DONE> A:\DONE.TXT
"""


def read(path):
    return path.read_text(encoding="ascii", errors="replace") if path.is_file() else ""


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def media(floppy, run, name, batch, files):
    script = run / name / "RUN.CMD"
    script.parent.mkdir()
    script.write_bytes(batch.replace("\n", "\r\n").encode("ascii"))
    image = run / f"{name}.img"
    floppy.make(str(image), [str(path) for path in [*files, script]], label="AVSTREAM")
    return image


def boot(a, harness, libs, image, stage, base, extra, *, port, keep=False, unplug=False):
    class CameraRun(harness.Run):
        unplugged = False

        def start(self):
            try:
                super().start()
            except Exception:
                if hasattr(self, "p") and self.p.poll() is None:
                    self.p.kill()
                    self.p.wait(30)
                raise

        def check_dead(self, label):
            if unplug and label == "wait" and not self.unplugged:
                try:
                    ready = self.fl.get(self.floppy, "READY.TXT")
                except (KeyError, OSError, ValueError):
                    ready = None
                if ready == READY:
                    self.log("AVSTEST read pending in ACQUIRE; unplugging the simulated camera")
                    self.q.cmd("device_del", id="camera")
                    self.log("QMP accepted device_del for camera")
                    self.unplugged = True
            return super().check_dead(label)

    args = SimpleNamespace(system=a.system, shell="auto", run=str(a.run / stage),
                           base=str(base), floppy=str(image), max_cpu=0, cdrom=None,
                           port=port, extra=extra, boot_wait=60, user="Administrator",
                           command=r"a:\run", done="DONE.TXT", timeout=180, after=5,
                           time_scale=harness.SYSTEMS[a.system][3], shutdown=True, keep_overlay=keep)
    return CameraRun(args, *libs).go()


def camera_run(a, harness, libs, image, overlay, *, unplug=False):
    # Separate listeners avoid rebinding a recently closed port on Windows.
    qmp_port = a.port + (2 if unplug else 0)
    sim_port = qmp_port + 1
    stage, log_name = ("unplug", "unplug-uvcsim") if unplug else ("nt", "uvcsim")
    log_path = a.run / f"{log_name}.log"
    with log_path.open("wb") as log:
        model = subprocess.Popen([sys.executable, "-I", "-B", "-u", str(a.prior / "UVCSIM.PY"),
                                  "--speed", "high", "--uvc", UVC_PROFILE, "--port", str(sim_port),
                                  "--log", str(a.run / f"{log_name}.jsonl")], stdin=subprocess.DEVNULL,
                                 stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 10
            while "SIMULATED UVC camera listening" not in read(log_path):
                if model.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("camera simulator did not listen")
                time.sleep(0.1)
            return boot(a, harness, libs, image, stage, overlay, CONTROLLER + [
                "-chardev", f"socket,id=uvc,host=127.0.0.1,port={sim_port}",
                "-device", "usb-redir,id=camera,chardev=uvc,bus=xh.0,port=1",
            ], port=qmp_port, unplug=unplug)
        finally:
            try:
                model.wait(timeout=5)
            except subprocess.TimeoutExpired:
                model.kill()
                model.wait(timeout=5)


def capture_witness(client, events):
    samples = re.findall(r"^frame (\d+) bytes (\d+) checksum ([0-9a-f]{8})(?: time ([0-9a-f]{16}).*)?$",
                         client, re.M | re.I)
    video = re.search(r"^video (\d+) x (-?\d+) bits \d+ compression ([0-9a-f]{8}) sample (\d+) image \d+$",
                      client, re.M | re.I)
    sizes = [int(size) for _, size, _, _ in samples]
    times = [stamp or None for _, _, _, stamp in samples]
    checksums = [checksum for _, _, checksum, _ in samples]
    changes = sum(current != previous for previous, current in zip(checksums, checksums[1:]))
    commits = [event for event in events if event["event"] == "commit"]
    format_matches = False
    if video:
        width, height, compression, fixed = video.groups()
        width, height, fixed = int(width), abs(int(height)), int(fixed)
        compression = compression.lower()
        kinds = {"32595559": "yuy2", "47504a4d": "mjpeg"}
        format_matches = any((event["width"], event["height"], event["kind"]) ==
                             (width, height, kinds.get(compression)) for event in commits)
        if compression == "32595559":
            format_matches = format_matches and all(size == width * height * 2 for size in sizes)
        if fixed:
            format_matches = format_matches and all(size == fixed for size in sizes)
    passed = (f"AVSTEST: PASS {FRAMES} of {FRAMES} frames" in client and
              [int(n) for n, *_ in samples] == list(range(1, FRAMES + 1)) and all(sizes) and
              changes > 0 and f"payload changed between {changes} consecutive frame pairs" in client and
              format_matches)
    return passed, {"frame_bytes": sizes, "checksums": checksums, "presentation_times_hex": times,
                    "changed_pairs": changes, "avstest_format": video[0] if video else None}


def enabled_capture_links(debug):
    links = re.findall(rf"^host: interface {CAPTURE_CATEGORY} \\DosDevices\\(WDMIF\d+) -> ",
                       debug, re.M | re.I)
    return {link.upper() for link in links if re.search(
        rf"^host: interface \\DosDevices\\{link} enabled \(0\)$", debug, re.M | re.I)}


def selected_capture_link(client, debug):
    link = re.search(r"^interface \S+ driver usbvideo path .*?(WDMIF\d+)$", client, re.M | re.I)
    if link and link[1].upper() in enabled_capture_links(debug):
        return link[1].upper()
    return None


def streaming_alternates_released(events):
    # The camera's VideoStreaming interface is 1. CAPTURE, both runs in
    # CYCLE, and REOPEN must each select bandwidth and then give it back.
    active = [event["alternate"] != 0 for event in events
              if event["event"] == "alternate" and event["interface"] == 1]
    first = next((i for i, selected in enumerate(active) if selected), len(active))
    return active[first:] == [True, False] * 4


def unplug_witness(client, debug, session):
    # Tie the pending read and removal to the camera and interface in this boot.
    link = selected_capture_link(client, debug)
    node = re.search(r"^host: node (\d+) usbvideo start device -> 0$", debug, re.M | re.I)
    usb = re.search(r"^host: usbvideo on USB device (\d+) \(046d:094c\) -> 0$", debug, re.M | re.I)
    return bool(
        link and node and usb and
        "AVSTEST read pending in ACQUIRE; unplugging the simulated camera" in session and
        "QMP accepted device_del for camera" in session and
        re.search(r"^PASS pending read cancelled on removal: status (?:c0000120|c00002b6) bytes 0$",
                  client, re.M) and
        "AVSTEST: PASS unplug" in client and
        re.search(rf"^host: interface \\DosDevices\\{link} disabled \(0\)$", debug, re.M | re.I) and
        all(line in debug.splitlines() for line in (
            f"host: USB device {usb[1]} removed",
            f"host: node {node[1]} surprise removal -> 0",
            f"host: node {node[1]} remove -> 0")))


def witnesses(run):
    guest = run / "nt"
    files = guest / "floppy"
    debug = read(guest / "debugcon.log")
    client, cycle, reopen = (read(files / name) for name in ("CAPTURE.TXT", "CYCLE.TXT", "REOPEN.TXT"))
    unplug = run / "unplug"
    unplug_files = unplug / "floppy"
    events = [json.loads(line) for line in read(run / "uvcsim.jsonl").splitlines() if line]
    proof, samples = capture_witness(client, events)
    reopened, reopen_samples = capture_witness(reopen, events)
    capture_link = selected_capture_link(client, debug)
    node = re.search(r"^host: node (\d+) usbvideo start device -> 0$", debug, re.M | re.I)
    usb = re.search(r"^host: usbvideo on USB device (\d+) \(046d:094c\) -> 0$", debug, re.M | re.I)
    checks = {
        "camera batch passed": read(files / "STATUS.TXT").strip() == "PASS",
        "WINUSB client v4 registered": "WINUSB client interface version 4, register -> 0" in debug,
        "USBVIDEO imports linked and DriverEntry passed": bool(
            re.search(r"^host: usbvideo DriverEntry -> 0$", debug, re.M | re.I)),
        "simulated camera bound and capture interface enabled": bool(node and usb and enabled_capture_links(debug)),
        "AVSTEST selected the enabled capture interface": capture_link is not None,
        "camera connected with UVC 1.0": any(
            event["event"] == "connected" and event.get("uvc") == "100" for event in events),
        "UVC negotiation and isochronous stream": {"connected", "probe", "commit", "frame", "stream_start"}
        <= {event["event"] for event in events},
        "AVSTEST returned complete changing frames": proof,
        "cancel, STOP, restart and pending close passed": all(line in cycle for line in (
            "PASS cancel on issuing thread exit", "PASS STOP with another thread's read pending",
            "PASS read after restart", "PASS close from another thread", f"AVSTEST: PASS {FRAMES} of {FRAMES} frames")),
        "same-boot reopen returned complete changing frames": bool(
            reopened and capture_link and
            selected_capture_link(cycle, debug) == selected_capture_link(reopen, debug) == capture_link),
        "streaming alternate released after each capture": streaming_alternates_released(events),
        "unplug batch passed": read(unplug_files / "STATUS.TXT").strip() == "PASS",
        "pending read cancelled at camera removal": unplug_witness(
            read(unplug_files / "UNPLUG.TXT"), read(unplug / "debugcon.log"), read(unplug / "session.log")),
    }
    bridge = sorted(set(re.findall(r"^host: WINUSB bridge: (.*)$",
                                   debug + "\n" + read(unplug / "debugcon.log"), re.M)))
    refused = [line for line in bridge if line.startswith("refused ")]
    return {"checks": checks, "capture": samples, "reopen": reopen_samples, "bridge_observations": bridge,
            "v4_iso_refusals": refused if checks["WINUSB client v4 registered"] else []}


def selftest():
    video = "video 160 x -120 bits 16 compression 32595559 sample 38400 image 38400"
    lines = [f"frame {n} bytes 38400 checksum {n:08x} time {n:016x} (100 ns, scale 1/1)"
             for n in range(1, FRAMES + 1)]
    passed = f"AVSTEST: PASS {FRAMES} of {FRAMES} frames"
    change = f"payload changed between {FRAMES - 1} consecutive frame pairs"
    commit = {"event": "commit", "width": 160, "height": 120, "kind": "yuy2"}
    client = "\n".join([video, *lines, change, passed])
    cases = (
        (client, [commit], True),
        (client.replace(lines[-1], ""), [commit], False),
        (client.replace("bytes 38400", "bytes 38401", 1), [commit], False),
        (client.replace(lines[1], lines[1].replace("00000002", "00000001", 1)), [commit], False),
        (client, [dict(commit, width=320)], False),
        (client, [], False),
    )
    for index, (log, events, expected) in enumerate(cases, 1):
        if capture_witness(log, events)[0] != expected:
            raise AssertionError(f"camera capture evidence case {index} failed")
    for alternates, expected in (
        ([0, 1, 0, 1, 0, 1, 0, 1, 0], True),
        ([0, 1, 0, 1, 0, 1], False),
        ([0, 1, 0, 1, 0, 1, 1, 0], False),
        ([0, 1, 0, 1, 0, 1, 0, 1], False),
    ):
        events = [{"event": "alternate", "interface": 1, "alternate": alt} for alt in alternates]
        if streaming_alternates_released(events) != expected:
            raise AssertionError(f"camera alternate lifecycle {alternates} failed")
    debug = (
        r"host: interface 6994ad05-93ef-11d0-a3cc-00a0c9223196 \DosDevices\WDMIF0 -> \Device\WdmPdo64\GLOBAL"
        "\n" r"host: interface \DosDevices\WDMIF0 enabled (0)"
        "\n" rf"host: interface {CAPTURE_CATEGORY} \DosDevices\WDMIF1 -> \Device\WdmPdo64\GLOBAL"
        "\n" r"host: interface \DosDevices\WDMIF1 enabled (0)"
    )
    if enabled_capture_links(debug) != {"WDMIF1"} or enabled_capture_links(debug.rsplit("\n", 1)[0]):
        raise AssertionError("capture category registration and successful enablement are both required")
    unplug_client = (
        r"interface 1 driver usbvideo path \\.\WDMIF1"
        "\nPASS pending read cancelled on removal: status c0000120 bytes 0"
        "\nAVSTEST: PASS unplug"
    )
    unplug_debug = debug + "\n" + "\n".join([
        "host: node 0 usbvideo start device -> 0",
        "host: usbvideo on USB device 1 (046d:094c) -> 0",
        "host: USB device 1 removed",
        r"host: interface \DosDevices\WDMIF1 disabled (0)",
        "host: node 0 surprise removal -> 0",
        "host: node 0 remove -> 0",
    ])
    session = "AVSTEST read pending in ACQUIRE; unplugging the simulated camera\nQMP accepted device_del for camera"
    removal_cases = (
        (unplug_client, unplug_debug, session, True),
        (unplug_client.replace("c0000120", "c00002b6"), unplug_debug, session, True),
        (unplug_client.replace("bytes 0", "bytes 1"), unplug_debug, session, False),
        (unplug_client.replace("WDMIF1", "WDMIF0"), unplug_debug, session, False),
        (unplug_client, unplug_debug.replace("WDMIF1 disabled", "WDMIF0 disabled"), session, False),
        (unplug_client, unplug_debug.replace("device 1 removed", "device 2 removed"), session, False),
        (unplug_client, unplug_debug.replace("node 0 remove", "node 1 remove"), session, False),
        (unplug_client, unplug_debug, session.splitlines()[1], False),
        ("FAIL set state 1 error 1450\nAVSTEST: FAIL unplug", unplug_debug, session, False),
    )
    for index, (log, host, qmp, expected) in enumerate(removal_cases, 1):
        if unplug_witness(log, host, qmp) != expected:
            raise AssertionError(f"camera removal evidence case {index} failed")
    print(f"camera evidence: {len(cases)} frame checks, alternate lifecycle and interface checks, and {len(removal_cases)} removal checks passed")
    return 0


def main():
    if sys.argv[1:] == ["selftest"]:
        return selftest()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", choices=BASES)
    for name in ("base", "camera", "pkg", "prior", "rig", "run", "qemu"):
        parser.add_argument(f"--{name}", type=lambda value: Path(value).resolve(), required=True)
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--prepare", action="store_true", help="assemble and verify the floppies only")
    a = parser.parse_args()
    a.run.mkdir(parents=True)
    result = {"system": a.system, "uvc_profile": UVC_PROFILE, "prepared_only": a.prepare, "exit": 4}
    overlay = a.run / "install" / "disk.qcow2"
    try:
        files = {name: a.prior / name for name in INSTALL + ("UVCSIM.PY",)}
        files.update({name: a.pkg / name for name in CAPTURE})
        files["USBVIDEO.SYS"] = a.camera
        paths = {**files, **{name: a.rig / name for name in ("harness.py", "nt/floppy.py", "nt/ntvm.py")}}
        result["sha256"] = hashes = {name: digest(path) for name, path in paths.items()}
        for name, expected in INPUTS.items():
            if hashes[name] != expected:
                raise ValueError(f"input does not match the pinned hash: {name}")
        result["base_sha256"] = digest(a.base)
        if result["base_sha256"] != BASES[a.system]:
            raise ValueError(f"base does not match the prior NT reading: {a.system}")
        os.environ["PATH"] = str(a.qemu.parent) + os.pathsep + os.environ["PATH"]
        sys.path.insert(0, str(a.rig))
        import harness

        libs = harness.load_libs(str(a.rig / "nt"))
        install = media(libs[0], a.run, "usbinst-files", INSTALL_BATCH + END_BATCH,
                        [files[name] for name in INSTALL])
        camera_files = [files[name] for name in CAPTURE + ("USBVIDEO.SYS",)]
        camera = media(libs[0], a.run, "camera-files", CAMERA_SETUP + CAPTURE_BATCH + END_BATCH, camera_files)
        unplug = media(libs[0], a.run, "unplug-files", CAMERA_SETUP + UNPLUG_BATCH + END_BATCH, camera_files)
        result["exit"] = 0
        if not a.prepare:
            rc = boot(a, harness, libs, install, "install", a.base, CONTROLLER, port=a.port, keep=True)
            installed = rc == 0 and read(a.run / "install" / "floppy" / "STATUS.TXT").strip() == "PASS"
            result["winusb_installed"] = installed
            if installed:
                capture_rc = camera_run(a, harness, libs, camera, overlay)
                # Start removal with a fresh overlay and simulator so its
                # result is independent of the capture lifecycle.
                try:
                    unplug_rc = camera_run(a, harness, libs, unplug, overlay, unplug=True)
                finally:
                    result.update(witnesses(a.run))
                result["exit"] = capture_rc or unplug_rc or (0 if all(result["checks"].values()) else 1)
            else:
                result["exit"] = rc or 1
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        result["error"] = str(error)
        result["exit"] = 4
    finally:
        overlay.unlink(missing_ok=True)
        (a.run / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    print(json.dumps(result, indent=2))
    return result["exit"]


if __name__ == "__main__":
    sys.exit(main())
