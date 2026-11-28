"""Prepare and read native USB AVStream legs through the shared guest queue."""
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import time


SYSTEMS = ("w2k", "98fe", "98se", "me")
CAMERA_HASH = "aeb89cf43376709cdd715d844e8cbb8f2be24d39795f45f7c84f21962f3a52ab"
MODEL_HASH = "4cfcc2fd6ba736b75f1c91de2f899d76f7d8ef59b9c330e6e46dbebcbd834bc7"
DOS_BOOT_HASH = "a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9"
ME_BOOT_HASH = "1320abddf0c76a664301afb6030becaa1ba8ada0f9354623d40654f5f65f88a4"
FRAMES = 8


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def crlf(lines):
    return ("\r\n".join(lines) + "\r\n").encode("ascii")


def camera_inf(system):
    # Use the whole device's VID/PID match, as it has one video function.
    sections = [
        "[Version]", 'Signature="$CHICAGO$"', "Class=MEDIA",
        "ClassGuid={4d36e96c-e325-11ce-bfc1-08002be10318}",
        'Provider="Retro Driver Consortium QA"', "",
        "[Manufacturer]", '"Retro Driver Consortium QA"=Models', "",
        "[Models]", r'"AVStream test camera"=Camera,USB\VID_046D&PID_094C', "",
    ]
    if system == "w2k":
        sections += [
            "[Camera.NT]", "",
            "[Camera.NT.Services]", "AddService=AVSUVC,2,Adopted", "",
            "[Adopted]", "ServiceType=1", "StartType=3", "ErrorControl=1",
            r"ServiceBinary=%12%\WKW120A.SYS", "AddReg=Adopted.Parameters", "",
            "[Adopted.Parameters]", "HKR,Parameters,WkW120Image,0,USBVIDEO.SYS", "",
            "[Camera.NT.Interfaces]",
        ]
    else:
        sections += [
            "[Camera]", "AddReg=Loader", "",
            "[Loader]", "HKR,,DevLoader,,*NTKERN", "HKR,,NTMPDriver,,WKW1209.SYS",
            "HKR,Parameters,WkW120Image,0,USBVIDEO.SYS", "", "[Camera.Interfaces]",
        ]
    sections += [
        "AddInterface={65e8773d-8f56-11d0-a3b9-00a0c9223196},GLOBAL,Capture", "",
        "[Capture]", "",
    ]
    return crlf(sections)


KIT_OPTION = r"Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
RUN_ONCE = r"Microsoft\Windows\CurrentVersion\RunOnce"
VXD_PATH = r"C:\WINDOWS\SYSTEM\WKW120\WKW120.VXD"
CAMERA_NODE = r"Enum\USB\VID_046D&PID_094C\INST_0"
MEDIA_KEY = r"System\CurrentControlSet\Services\Class\MEDIA\0099"
NT_STUBS = ("WKW120.SYS", "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS")


def registry(sections):
    lines = ["REGEDIT4", ""]
    for key, values in sections.items():
        lines.append(f"[HKEY_LOCAL_MACHINE\\{key}]")
        for name, value in values.items():
            data = f"dword:{value:08x}" if isinstance(value, int) else json.dumps(value)
            lines.append(f'"{name}"={data}')
        lines.append("")
    return crlf(lines)


def win9x_registry():
    # INST_0 is the instance created by both native hubs for the camera
    # without a serial string. Use the standard MEDIA class and its loader.
    loader = {"DevLoader": "*NTKERN", "NTMPDriver": "WKW1209.SYS"}
    sections = {
        "Software\\" + KIT_OPTION: {"WdmApproximate": 1, "Wdm120Supplement": 1},
        MEDIA_KEY: dict(loader, DriverDesc="AVStream test camera", InfPath="OEMAVS.INF",
                        InfSection="Camera", ProviderName="Retro Driver Consortium QA"),
        CAMERA_NODE: {
            "Class": "MEDIA", "Driver": r"MEDIA\0099", "DeviceDesc": "AVStream test camera",
            "Mfg": "Retro Driver Consortium QA", "ConfigFlags": 0,
            "HardwareID": r"USB\VID_046D&PID_094C&REV_0001,USB\VID_046D&PID_094C",
        },
        "Software\\" + RUN_ONCE: {"AvsRead": r"C:\WINDOWS\COMMAND.COM /C C:\AVSREAD.BAT"},
    }
    for key in (MEDIA_KEY, CAMERA_NODE):
        sections[key + r"\Parameters"] = {"WkW120Image": "USBVIDEO.SYS"}
    return sections


def guest_batch(system):
    nt = system == "w2k"
    client = r"C:\AVSTEST.EXE"
    capture = client + " /native /frames 8"
    if system == "98se":
        capture += " /native-inline-pin"
    # Let Me's camera installation enter PnP before the first SetupAPI query.
    settle_attach = " /settle" if system == "me" else ""
    # Keep the Win9x SetupAPI scan out of the initial unplug dispatch.
    settle_remove = "" if nt else " /settle"
    lines = [r"echo checking staged files>A:\PREP.RUN"]
    for path in driver_files(system) + (r"C:\AVSTEST.EXE", r"C:\AVSUVC.INF"):
        lines.append(rf"if not exist {path} goto badprep")
    if nt:
        lines += [
            r"echo publishing camera INF>>A:\PREP.RUN",
            client + r" /stage-inf C:\AVSUVC.INF >A:\INF.TXT",
            r"if errorlevel 1 goto badprep",
            r"echo checking adopted camera service>>A:\PREP.RUN",
            client + r" /check-service >A:\SERVICE.TXT",
            r"if errorlevel 1 goto badprep",
        ]
    lines += [
        r"echo waiting for camera attachment>>A:\PREP.RUN",
        r"echo PASS>A:\PREP.OK",
        r"if exist A:\SMOKE.IN goto end",
        r"echo waiting for capture interface>A:\READ.RUN",
        client + rf" /wait-interface present{settle_attach} >A:\WAIT.TXT",
        r"if errorlevel 1 goto nointerface",
        client + r" /native-status >A:\DEVICE.TXT",
        "set AVSREAD=FAIL",
        r"echo reading frames>>A:\READ.RUN",
        capture + r" >A:\CAPTURE.TXT",
        r"if errorlevel 1 goto attached",
        r"echo reading lifecycle>>A:\READ.RUN",
        capture + r" /lifecycle >A:\CYCLE.TXT",
        r"if errorlevel 1 goto attached",
        "set AVSREAD=PASS",
        ":attached",
        client + r" /wait-interface present >A:\ATTACHED.TXT",
        r"if errorlevel 1 goto badread",
        r"echo waiting for interface removal>A:\REMOVED.RUN",
        r"echo %AVSREAD%>A:\READ.OK",
        client + rf" /wait-interface absent{settle_remove} >A:\REMOVE.TXT",
        r"if errorlevel 1 goto badremove",
        r"echo DONE>A:\DONE.TXT",
        "goto end",
        ":badprep", r"echo FAIL>A:\PREP.OK", "goto end",
        ":nointerface", client + r" /native-status >A:\DEVICE.TXT",
        ":badread", r"echo FAIL>A:\READ.OK", "goto end",
        ":badremove", r"echo FAIL>A:\DONE.TXT", ":end",
    ]
    return crlf(["@echo off", *lines])


def driver_files(system):
    if system == "w2k":
        folder = r"C:\WINNT\SYSTEM32\DRIVERS"
        return tuple(f"{folder}\\{name}" for name in (*NT_STUBS, "USBVIDEO.SYS"))
    folder = r"C:\WINDOWS\SYSTEM"
    supplement = tuple(f"{folder}\\WKW120\\{name}" for name in (
        "WKW120.VXD", "WKW120.SYS", "WKW1209.SYS"))
    drivers = r"C:\WINDOWS\SYSTEM32\DRIVERS"
    # Keep both native search locations available. The adoption stub
    # opens its target by an explicit System32\Drivers path.
    camera = (drivers + r"\USBVIDEO.SYS", folder + r"\USBVIDEO.SYS")
    return supplement + camera + (drivers + r"\WKW1209.SYS", folder + r"\WKW1209.SYS")


def volume_path(path):
    return path[2:].replace("\\", "/")


def partition(raw):
    with raw.open("rb") as stream:
        mbr = stream.read(512)
    if mbr[510:] != b"\x55\xaa":
        raise ValueError("missing MBR signature")
    start, count = struct.unpack_from("<II", mbr, 454)
    if not start or not count or (start + count) * 512 > raw.stat().st_size:
        raise ValueError("invalid first partition")
    return start * 512, count * 512


def fat_put(fs, path, payload):
    if fs.exists(path):
        raise ValueError(f"guest base already has {path}")
    fs.writebytes(path, payload)
    if fs.readbytes(path) != payload:
        raise ValueError(f"FAT readback differs at {path}")


def win9x_system_ini(payload):
    entry = ("device=" + VXD_PATH).encode("ascii")
    if entry.lower() in payload.lower():
        raise ValueError("guest SYSTEM.INI already starts WKW120")
    payload, matched = re.subn(rb"^\[386Enh\][ \t]*\r?\n", lambda m: m[0] + entry + b"\r\n",
                               payload, count=1, flags=re.I | re.M)
    if not matched:
        raise ValueError("guest SYSTEM.INI has no 386Enh section")
    return payload


def prepare_win9x(a, raw, files):
    from pyfatfs.PyFatFS import PyFatFS
    offset, _ = partition(raw)
    folder = "/WINDOWS/SYSTEM/WKW120"
    files.update({f"{folder}/{p.name}": p.read_bytes() for p in a.package.glob("WKD*.SYS")})
    if not any(path.startswith(folder + "/WKD") for path in files):
        raise ValueError("address detector payload missing")
    with PyFatFS(str(raw), offset=offset) as fs:
        fs.makedir(folder)
        for path, payload in files.items():
            fat_put(fs, path, payload)
        fat_put(fs, "/WINDOWS/INF/OEMAVS.INF", files["/AVSUVC.INF"])
        ini = "/WINDOWS/SYSTEM.INI"
        files[ini] = win9x_system_ini(fs.readbytes(ini))
        fs.writebytes(ini, files[ini])
        if fs.readbytes(ini) != files[ini]:
            raise ValueError("FAT readback differs at " + ini)


class NtTools:
    """Use local NTFS/hive tools on a private copy of the NTFS partition."""

    def __init__(self, root):
        self.root = self.path(root)

    @staticmethod
    def path(path):
        return subprocess.check_output(["wsl", "--exec", "wslpath", "-a", str(path)],
                                       text=True).strip()

    def run(self, tool, *args, commands=None):
        directory = "sbin" if tool == "ntfscp" else "bin"
        libs = self.root + "/lib/x86_64-linux-gnu"
        return subprocess.run(["wsl", "--exec", "env", f"LD_LIBRARY_PATH={libs}",
                               f"{self.root}/{directory}/{tool}", *args],
                              input=commands, stdout=subprocess.PIPE, check=True).stdout

    def hive(self, path, commands, write=False):
        flags = ["-w"] if write else []
        return self.run("hivexsh", *flags, self.path(path),
                        commands=("\n".join(commands) + "\n").encode("ascii")).decode("utf-8")

    def set_values(self, hive, key, changes, new=False):
        if new:
            parent, name = key.rsplit("\\", 1)
            children = self.hive(hive, [f"cd {parent}", "ls"]).splitlines()
            if name.lower() in {child.lower() for child in children}:
                raise ValueError(f"guest hive already has {key}")
            commands = [f"cd {parent}", f"add {name}", f"cd {name}"]
            values = {}
        else:
            commands = [f"cd {key}"]
            values = self.values(hive, key)
        values.update(changes)
        rows = [f"setval {len(values)}"]
        for name, value in values.items():
            rows += [name, value]
        self.hive(hive, [*commands, *rows, "commit"], write=True)
        if self.values(hive, key) != values:
            raise ValueError(f"hive readback differs at {key}")

    def values(self, hive, key):
        values = {}
        for line in self.hive(hive, [f"cd {key}", "lsval"]).splitlines():
            name, value = re.fullmatch(r'(?:"([^"]*)"|@)=(.*)', line).groups()
            if value.startswith('"'):
                data = "string:" + re.sub(r"\\(.)", r"\1", value[1:-1])
            elif value.startswith("dword:"):
                data = "dword:0x" + value[6:]
            elif value.startswith('str(2):"'):
                data = expand_string(re.sub(r"\\(.)", r"\1", value[8:-1]))
            else:
                kind, data = re.fullmatch(r"hex(?:\(([0-9a-f]+)\))?:(.*)", value).groups()
                data = f"hex:{int(kind, 16) if kind else 3}:{data}"
            values[name or "@"] = data
        return values


def expand_string(value):
    return "hex:2:" + ",".join(f"{byte:02x}" for byte in (value + "\0").encode("utf-16-le"))


def copy_volume(source, dest, length):
    for block in iter(lambda: source.read(min(length, 1 << 20)), b""):
        dest.write(block)
        length -= len(block)
    if length:
        raise ValueError("short NTFS partition copy")


def prepare_nt(a, raw, files):
    nt = NtTools(a.nt_tools)
    offset, length = partition(raw)
    volume = a.run / "ntfs.raw"
    with raw.open("rb") as disk, volume.open("xb") as copy:
        disk.seek(offset)
        copy_volume(disk, copy, length)
    volume_arg = nt.path(volume)

    # ntfs-3g spells these existing directories case-sensitively.
    folder = "/WINNT/system32"
    config = folder + "/config"
    software = a.run / "SOFTWARE"
    software_path = config + "/software"
    software.write_bytes(nt.run("ntfscat", volume_arg, software_path))
    nt.set_values(software, r"\Microsoft\Windows NT\CurrentVersion\Winlogon", {
        "AutoAdminLogon": "string:1", "DefaultUserName": "string:Administrator",
        "DefaultPassword": "string:", "DontDisplayLastUserName": "string:0",
    })
    nt.set_values(software, "\\" + RUN_ONCE, {"AvsRead": r"string:C:\WINNT\system32\cmd.exe /c C:\AVSREAD.BAT"})
    nt.set_values(software, "\\" + KIT_OPTION, {
        "WdmApproximate": "dword:0x00000001", "Wdm120Supplement": "dword:0x00000002",
        "Wdm120Moved": "dword:0x00000004",
    }, new=True)
    additions = {path.replace("/SYSTEM32/DRIVERS/", "/system32/drivers/"): data
                 for path, data in files.items()}
    for path, payload in additions.items():
        parent, name = path.rsplit("/", 1)
        names = nt.run("ntfsls", "-a", "-p", parent or "/", volume_arg).decode().splitlines()
        if name.lower() in {existing.lower() for existing in names}:
            raise ValueError(f"guest base already has {path}")
        local = a.run / name
        local.write_bytes(payload)
        nt.run("ntfscp", volume_arg, nt.path(local), path)
        if nt.run("ntfscat", volume_arg, path) != payload:
            raise ValueError(f"NTFS readback differs at {path}")
    nt.run("ntfscp", volume_arg, nt.path(software), software_path)
    if nt.run("ntfscat", volume_arg, software_path) != software.read_bytes():
        raise ValueError(f"NTFS hive readback differs at {software_path}")
    system = a.run / "SYSTEM"
    system_path = config + "/system"
    system.write_bytes(nt.run("ntfscat", volume_arg, system_path))
    default = int(nt.values(system, r"\Select")["Default"].split(":", 1)[1], 16)
    nt.set_values(system, rf"\ControlSet{default:03d}\Control\CrashControl", {
        "AutoReboot": "dword:0x00000000",
    })
    nt.run("ntfscp", volume_arg, nt.path(system), system_path)
    if nt.run("ntfscat", volume_arg, system_path) != system.read_bytes():
        raise ValueError(f"NTFS hive readback differs at {system_path}")
    with raw.open("r+b") as disk, volume.open("rb") as copy:
        disk.seek(offset)
        copy_volume(copy, disk, length)
    volume.unlink()


def dos_media(a, floppy, disk, media):
    # Match the guest's DOS version so its own REGEDIT can open the hives.
    # Keep a second floppy for the registry transfer and logs.
    sys.path[:0] = [str(a.dos_rig), str(a.dos_rig / "winwdm-usbd")]
    import run_wwusbd as dos

    edit = r"REGEDIT.EXE /L:SYSTEM.DAT /R:USER.DAT"
    exports = {
        "MEDIA.REG": MEDIA_KEY, "CAMERA.REG": CAMERA_NODE,
        "RUNONCE.REG": "Software\\" + RUN_ONCE,
    }
    commands = [
        "@echo off",
        "C:", r"cd \WINDOWS",
        r"echo importing registry>B:\DOS.RUN",
        edit + r" B:\SETUP.REG",
        r"if errorlevel 1 goto fail",
        r"echo verifying registry>>B:\DOS.RUN",
    ]
    for name, key in exports.items():
        commands.extend([
            rf'{edit} /E B:\{name} "HKEY_LOCAL_MACHINE\{key}"',
            rf"if not exist B:\{name} goto fail",
        ])
    if any(len(line.split(" ", 1)[-1]) > 126 for line in commands):
        raise ValueError("DOS registry command exceeds the command tail limit")
    autoexec = crlf(commands + [
        r"echo PASS>B:\DOS.OK", "goto end",
        ":fail", r"echo FAIL>B:\DOS.OK", ":end",
    ])
    image = dos.Fat12(a.dos_boot.read_bytes())
    for name in dos.BOOT_DROP:
        image.delete(name)
    if a.system == "me":
        # Me's REGEDIT also opens CLASSES.DAT using the DOS boot paths.
        image.delete("MSDOS.SYS")
        image.add("MSDOS.SYS", crlf([
            "[Paths]", r"WinDir=C:\WINDOWS", r"WinBootDir=C:\WINDOWS", "HostWinBootDrv=C",
            "[Options]", "BootGUI=0", ";" + "x" * 1024,
        ]))
    image.add("AUTOEXEC.BAT", autoexec)
    image.add("CONFIG.SYS", crlf(["FILES=30"]))
    boot = a.run / "boot.img"
    boot.write_bytes(image.img)
    if floppy.get(boot, "AUTOEXEC.BAT") != autoexec:
        raise ValueError("DOS autoexec readback differs")
    reg = a.run / "SETUP.REG"
    reg.write_bytes(registry(win9x_registry()))
    floppy.make(disk, [str(reg), *media], label="AVSTREAM")
    if floppy.get(disk, "SETUP.REG") != reg.read_bytes():
        raise ValueError("DOS registry input readback differs")
    return boot


def prepare(a, q, floppy):
    a.run.mkdir(parents=True)
    tool = a.qemu.with_name("qemu-img.exe")
    raw = a.run / "seed.raw"
    kind = q.image_format(str(tool), str(a.base))
    subprocess.run([str(tool), "convert", "-f", kind, "-O", "raw", str(a.base), str(raw)], check=True)
    files = {"/AVSUVC.INF": camera_inf(a.system), "/AVSREAD.BAT": guest_batch(a.system),
             "/AVSTEST.EXE": (a.package / "AVSTEST.EXE").read_bytes()}
    for path in driver_files(a.system):
        name = path.rsplit("\\", 1)[-1]
        files[volume_path(path)] = (a.camera if name == "USBVIDEO.SYS" else a.package / name).read_bytes()
    disk = a.run / "floppy.img"
    media = []
    if a.smoke:
        marker = a.run / "SMOKE.IN"
        marker.write_bytes(b"desktop smoke check\r\n")
        media.append(str(marker))
    if a.system == "w2k":
        prepare_nt(a, raw, files)
        floppy.make(disk, media, label="AVSTREAM")
        boot = None
    else:
        prepare_win9x(a, raw, files)
        boot = dos_media(a, floppy, disk, media)
    overlay = a.run / "disk.qcow2"
    q.new_overlay(str(tool), str(raw), "raw", str(overlay))
    subprocess.run([str(tool), "check", str(overlay)], check=True)
    inputs = {
        "system": a.system, "base": digest(a.base), "model": digest(a.model),
        "files": {path: hashlib.sha256(data).hexdigest() for path, data in files.items()},
        "controller": "PIIX3 UHCI (guest native driver)", "uvc": "1.0 full speed",
    }
    if boot:
        inputs.update(dos_boot=digest(a.dos_boot), dos_registry=digest(a.run / "SETUP.REG"))
    (a.run / "inputs.json").write_text(json.dumps(inputs, indent=2) + "\n", encoding="ascii")
    return overlay, disk, boot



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
def guest(a, q, overlay, disk, boot=None):
    phase = "registry" if boot else "capture"
    machine = "pc,acpi=off,usb=off" if a.system == "w2k" else "pc,usb=off"
    args = [
        str(a.qemu), "-machine", machine, "-cpu", "pentium3", "-m", "256",
        "-rtc", "base=localtime", "-nic", "none", "-vga", "cirrus" if a.system == "w2k" else "std",
        "-display", "none", "-monitor", "none", "-boot", "a" if boot else "c", "-no-reboot",
        "-qmp", f"tcp:127.0.0.1:{a.port},server=on,wait=off",
        "-serial", f"file:{a.run / (phase + '-com1.log')}",
        "-debugcon", f"file:{a.run / (phase + '-debug.log')}",
        "-global", "isa-debugcon.iobase=0xe9",
        "-drive", f"file={overlay},format=qcow2,if=ide,index=0",
    ]
    if boot:
        args += ["-drive", f"file={boot},format=raw,if=floppy,index=0,readonly=on",
                 "-drive", f"file={disk},format=raw,if=floppy,index=1,cache=writethrough"]
    else:
        args += ["-drive", f"file={disk},format=raw,if=floppy,index=0,cache=writethrough",
                 "-d", "cpu_reset,guest_errors",
                 "-device", "piix3-usb-uhci,id=uhci",
                 "-chardev", f"socket,id=uvc,host=127.0.0.1,port={a.port + 1},server=off"]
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


def marker_status(data, success):
    # FAT may publish the directory entry before the guest writes the data.
    data = data.strip()
    return data if data in (success, "FAIL") else ""


def wait_file(a, q, proc, floppy, disk, marker, timeout, progress=None, watch=None, success="PASS"):
    deadline = time.monotonic() + timeout
    seen = 0
    while time.monotonic() < deadline:
        if progress:
            stages = get(floppy, disk, progress).strip().splitlines()
            for line in stages[seen:]:
                print(f"{progress}: {line}")
            seen = len(stages)
        data = marker_status(get(floppy, disk, marker), success)
        if data:
            print(f"{marker}: {data}")
            if data == "FAIL" and proc.poll() is None:
                q.shot(a.port, str(a.run / f"{marker[:-3]}-failed.png"), str(a.run / "desk.ppm"))
            return data
        if proc.poll() is not None:
            print(f"FAIL waiting for {marker}: guest exited ({proc.returncode})")
            return ""
        if watch:
            watch()
        time.sleep(2)
    print(f"FAIL waiting for {marker}: timed out after {timeout}s")
    q.shot(a.port, str(a.run / f"{marker[:-3]}-timeout.png"), str(a.run / "desk.ppm"))
    return ""


def hardware_watcher(a, q, screens):
    watcher = screens.Watcher(a.port, "qwerty", "9x", str(a.run), print)
    watcher.copy_dirs = [r"C:\WINDOWS\OPTIONS\CABS", r"C:\WINDOWS\OPTIONS\INSTALL"]

    def look():
        try:
            screen = q.grab(a.port, watcher.scratch)
        except (OSError, ValueError, q.QmpError):
            return
        title = screens.titlebar(screen)
        if title == (25, 25, 459) and a.system == "98se":
            # The generic hardware scan opens in the upper left.
            caption = bytes(min(screen.px(x, y)) > 235
                            for y in range(25, 41) for x in range(25, 200))
            if hashlib.sha256(caption).hexdigest().startswith("73ba938c3c439a67"):
                name = watcher.keep(screen, "generic-wizard")
                q.send_chord(a.port, "esc")
                print(f"98 SE generic Add New Hardware Wizard: Escape ({name})")
                return
        dialog = screens.dialog98(screen, recognize_restart=True, recognize_insert_disk=True)
        if a.system == "98se" and title == (69, 69, 503) and dialog == "wizard":
            # While the UHCI page installs, Next is gray and Enter cancels.
            if not any(screen.px(x, y) == (0, 0, 0)
                       for x in range(346, 401) for y in range(359, 370)):
                return
        if (title == (190, 131, 514) and dialog == "box") or title == (173, 195, 449):
            # Controller, hub and driver database progress boxes have no buttons.
            return
        if title and title[0] > screen.h - 90:
            return
        if dialog == "copy-files" and watcher.copy_typed == len(watcher.copy_dirs):
            raise RuntimeError("native hardware setup still needs source files")
        watcher.look9x(screen)

    return look


def desktop_visible(system, screen):
    if screen.w < 600 or screen.h < 400:
        return False
    gray = (214, 211, 206) if system == "w2k" else (192, 199, 200)
    middle = screen.h - 26 if system == "w2k" else screen.h - 25
    edge = (gray, (255, 255, 255), gray)
    rows = (screen.h - 28, screen.h - 27, middle)
    return all(tuple(screen.px(x, y) for y in rows) == edge
               for x in (screen.w // 2, screen.w * 3 // 4))


def smoke_desktop(a, q, proc):
    deadline = time.monotonic() + 30
    screen = None
    while proc.poll() is None and time.monotonic() < deadline:
        screen = q.grab(a.port, str(a.run / "desk.ppm"))
        if desktop_visible(a.system, screen):
            q.write_png(str(a.run / "desktop.png"), screen)
            print(f"PASS {a.system} desktop after PREP.OK with camera disconnected")
            return True
        time.sleep(2)
    if screen:
        q.write_png(str(a.run / "desktop-failed.png"), screen)
    print(f"FAIL {a.system} desktop after PREP.OK")
    return False


def camera_on_usb_bus(usb):
    return any(line.rstrip().endswith(", ID: camera") for line in usb.splitlines())


def detach_camera(a, q):
    before = q.hmp(a.port, "info usb")
    (a.run / "usb-before-removal.txt").write_text(before, encoding="ascii")
    if not camera_on_usb_bus(before):
        print("FAIL camera absent from QEMU USB bus before device_del")
        return False
    q.qmp(a.port, "device_del", {"id": "camera"})
    print("QMP accepted camera removal")
    deadline = time.monotonic() + 10
    while True:
        after = q.hmp(a.port, "info usb")
        (a.run / "usb-after-removal.txt").write_text(after, encoding="ascii")
        if not camera_on_usb_bus(after):
            print("QMP confirmed camera gone from QEMU USB bus")
            return True
        if time.monotonic() >= deadline:
            print("FAIL camera remained on QEMU USB bus after device_del")
            return False
        time.sleep(0.5)


def reading(a, q, floppy, disk, overlay, boot):
    if boot:
        with guest(a, q, overlay, disk, boot) as proc:
            if wait_file(a, q, proc, floppy, disk, "DOS.OK", 90, "DOS.RUN") != "PASS":
                return False
        for name, values in (
            ("MEDIA.REG", ('"NTMPDriver"="WKW1209.SYS"', '"WkW120Image"="USBVIDEO.SYS"')),
            ("CAMERA.REG", (r'"Driver"="MEDIA\\0099"', '"WkW120Image"="USBVIDEO.SYS"')),
            ("RUNONCE.REG", ("AVSREAD.BAT",)),
        ):
            exported = get(floppy, disk, name).lower()
            if any(value.lower() not in exported for value in values):
                raise RuntimeError(f"DOS registry verification failed for {name}")

    watch = None
    if a.system != "w2k":
        import screens
        watch = hardware_watcher(a, q, screens)
    with simulator(a), guest(a, q, overlay, disk) as proc:
        if wait_file(a, q, proc, floppy, disk, "PREP.OK", 240, "PREP.RUN", watch) != "PASS":
            return False
        if a.smoke:
            return smoke_desktop(a, q, proc)
        q.qmp(a.port, "device_add", {"driver": "usb-redir", "id": "camera", "chardev": "uvc",
                                     "bus": "uhci.0", "port": "1"})
        print("QMP accepted camera attachment to native UHCI")
        passed = wait_file(a, q, proc, floppy, disk, "READ.OK", 240, "READ.RUN") == "PASS"
        if proc.poll() is not None:
            return False
        if not passed:
            try:
                registers = q.hmp(a.port, "info registers")
                (a.run / "capture-registers.txt").write_text(registers, encoding="ascii")
            except (OSError, q.QmpError) as err:
                print(f"FAIL saving guest registers: {err}")
        armed = get(floppy, disk, "REMOVED.RUN").strip() == "waiting for interface removal"
        unplugged = detach_camera(a, q)
        if not armed:
            return False
        timeout = 135 if a.system == "w2k" else 155
        done = wait_file(a, q, proc, floppy, disk, "DONE.TXT", timeout, "REMOVED.RUN", success="DONE")
        if not done and proc.poll() is None:
            registers = q.hmp(a.port, "info registers")
            (a.run / "removal-registers.txt").write_text(registers, encoding="ascii")
        return unplugged and done == "DONE"



def frame_witness(client, events):
    client = "\n".join(client.splitlines())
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


def save_guest_logs(a, floppy, disk):
    logs = {}
    for name in ("DOS.RUN", "DOS.OK", "MEDIA.REG", "CAMERA.REG", "RUNONCE.REG",
                 "PREP.RUN", "PREP.OK", "INF.TXT", "SERVICE.TXT", "WAIT.TXT", "DEVICE.TXT",
                 "CAPTURE.TXT", "CYCLE.TXT", "ATTACHED.TXT", "REMOVE.TXT",
                 "READ.RUN", "READ.OK", "REMOVED.RUN", "DONE.TXT"):
        logs[name] = get(floppy, disk, name)
        if logs[name]:
            (a.run / name).write_bytes(logs[name].encode("latin-1"))
    return logs


def save_setup_logs(a, overlay):
    # A stop during PnP can prevent the batch from copying any log. Read
    # the last on-disk state after QEMU has released its private overlay.
    with tempfile.TemporaryDirectory(dir=a.run) as temp:
        raw = Path(temp) / "disk.raw"
        tool = a.qemu.with_name("qemu-img.exe")
        subprocess.run([str(tool), "convert", "-f", "qcow2", "-O", "raw", str(overlay), str(raw)], check=True)
        offset, length = partition(raw)
        if a.system == "w2k":
            nt = NtTools(a.nt_tools)
            volume = raw.with_name("ntfs.raw")
            with raw.open("rb") as disk, volume.open("xb") as copy:
                disk.seek(offset)
                copy_volume(disk, copy, length)
            log = nt.run("ntfscat", nt.path(volume), "/WINNT/setupapi.log")
            (a.run / "SETUPAPI.LOG").write_bytes(log)
        else:
            from pyfatfs.PyFatFS import PyFatFS
            with PyFatFS(str(raw), offset=offset, read_only=True) as fat:
                for name in ("SETUPAPI.LOG", "SETUPLOG.TXT", "BOOTLOG.TXT"):
                    for folder in ("/WINDOWS/", "/"):
                        path = folder + name
                        if fat.exists(path):
                            (a.run / name).write_bytes(fat.readbytes(path))
                            break


def lifecycle_witness(client, system):
    cancel = "PASS cancel on issuing thread exit" if system == "w2k" else "PASS CancelIo on issuing thread"
    return set(client.splitlines()) >= {
        cancel, "PASS STOP with another thread's read pending",
        "PASS read after restart", "PASS close from another thread",
        f"AVSTEST: PASS {FRAMES} of {FRAMES} frames",
    }


def result(a, logs, completed):
    trace = a.run / "uvcsim.jsonl"
    events = [json.loads(line) for line in trace.read_text(encoding="ascii").splitlines()] if trace.exists() else []
    capture_debug = a.run / "capture-debug.log"
    debug = capture_debug.read_text(encoding="latin-1") if capture_debug.exists() else ""
    checks = {
        "setup and camera INF": logs["PREP.OK"].strip() == "PASS",
        "native camera capture interface": r"native capture devnode usb\vid_046d&pid_094c"
        in logs["WAIT.TXT"].lower(),
        "UVC 1.0 full-speed isochronous stream": any(e["event"] == "connected" and e.get("uvc") == "100"
                                                    and e.get("speed") == "full" for e in events)
        and {"probe", "commit", "stream_start", "frame"} <= {e["event"] for e in events}
        and any(e["event"] == "alternate" and e["interface"] == 1 and e["alternate"] > 0 for e in events),
        "eight complete changing frames in the committed format": frame_witness(logs["CAPTURE.TXT"], events),
        "capture lifecycle": lifecycle_witness(logs["CYCLE.TXT"], a.system),
        "camera interface gone after removal": completed and "native capture devnode" in logs["ATTACHED.TXT"] and
        "no more matching native camera capture interfaces" in logs["REMOVE.TXT"] and
        "FAIL native SetupAPI" not in logs["REMOVE.TXT"],
    }
    if a.system == "w2k":
        checks["adopted service selected WKW120A.SYS"] = (
            "PASS AVSUVC service configuration" in logs["SERVICE.TXT"]
        )
    else:
        checks["supplement VxD entered Device_Init"] = "WKW120: Device_Init" in debug
        checks["AVStream probe bridge available"] = "WKW120: AVStream bridge recheck status=0x00000000" in debug
    checks["camera entry completed"] = "WKW120: AVStream target DriverEntry NTSTATUS=0x00000000" in debug
    if a.system != "me":
        checks["private AVStream group bound"] = "WKW120: private AVStream group bound" in debug
        checks["private AVStream device started"] = all(line in debug for line in (
            "AVStream: KsInitializeDriver completed", "AVStream: AddDevice completed",
            "AVStream: StartDevice completed NTSTATUS=0x00000000",
        ))
    else:
        checks["native KS group bound"] = (
            "WKW120: native KS group bound" in debug and
            "WKW120: private AVStream group bound" not in debug
        )
        checks["native AddDevice completed"] = "WKW120: native AddDevice NTSTATUS=0x00000000" in debug
        checks["native START dispatched"] = "WKW120: native START dispatch entered" in debug
    for label, passed in checks.items():
        print(f"{'PASS' if passed else 'FAIL'} {label}")
    (a.run / "result.json").write_text(json.dumps({"checks": checks}, indent=2) + "\n", encoding="ascii")
    return 0 if all(checks.values()) else 1


def queue_id_matches(system, job_id):
    return re.fullmatch(rf"avs-9x-{system}-[1-9][0-9]*", job_id) is not None


def selftest():
    assert camera_on_usb_bus("  Device 0.2, Port 1, Speed 12 Mb/s, Product USB Redirection Device, ID: camera\r\n")
    assert not camera_on_usb_bus("  Device 0.2, Port 1, Speed 12 Mb/s, Product USB Redirection Device, ID: camera2\n")
    assert not camera_on_usb_bus("")
    assert marker_status("\0" * 6, "PASS") == ""
    assert marker_status("PA\0\0\r\n", "PASS") == ""
    assert marker_status("PASS\r\n", "PASS") == "PASS"
    assert marker_status("FAIL\r\n", "PASS") == "FAIL"
    assert marker_status("PASS\r\n", "DONE") == ""
    assert marker_status("DONE\r\n", "DONE") == "DONE"
    for system in SYSTEMS:
        inf = camera_inf(system)
        assert b"USB\\VID_046D&PID_094C" in inf and b",GLOBAL,Capture" in inf
        assert b"WkW120Image" in inf
        assert (b"AddService=AVSUVC,2,Adopted" in inf) == (system == "w2k")
        if system == "w2k":
            assert b"AddReg=Adopted.Parameters\r\n\r\n[Adopted.Parameters]" in inf
        assert b"CopyFiles" not in inf
        commands = guest_batch(system)
        assert commands.index(b"echo PASS>A:\\PREP.OK") < commands.index(b"/wait-interface present")
        assert commands.index(b"echo PASS>A:\\PREP.OK") < commands.index(b"A:\\SMOKE.IN")
        assert commands.index(b"A:\\SMOKE.IN") < commands.index(b"/wait-interface present")
        assert (b"/check-service" in commands) == (system == "w2k")
        assert commands.count(b"/native-inline-pin") == (2 if system == "98se" else 0)
        assert commands.count(b"if errorlevel 1 goto attached") == 2
        assert commands.index(b"set AVSREAD=FAIL") < commands.index(b"/lifecycle")
        assert commands.index(b"/lifecycle") < commands.index(b"set AVSREAD=PASS") < commands.index(b":attached")
        assert commands.index(b":attached") < commands.index(b"ATTACHED.TXT") < commands.index(b"REMOVED.RUN")
        assert commands.index(b"REMOVED.RUN") < commands.index(b"echo %AVSREAD%>A:\\READ.OK")
        assert commands.index(b"echo %AVSREAD%>A:\\READ.OK") < commands.index(b"/wait-interface absent")
        assert commands.index(b"/wait-interface absent") < commands.index(b"echo DONE>A:\\DONE.TXT")
        assert (b"/wait-interface absent /settle" in commands) == (system != "w2k")
        if system != "w2k":
            keys = win9x_registry()
            assert keys[CAMERA_NODE]["Driver"] == r"MEDIA\0099"
            assert keys[MEDIA_KEY]["NTMPDriver"] == "WKW1209.SYS"
            assert b"HKR,,NTMPDriver,,WKW1209.SYS" in inf
            assert any(path.endswith("\\" + keys[MEDIA_KEY]["NTMPDriver"]) for path in driver_files(system))
            for key in (MEDIA_KEY, CAMERA_NODE):
                assert keys[key + r"\Parameters"]["WkW120Image"] == "USBVIDEO.SYS"
            assert r"C:\WINDOWS\SYSTEM32\DRIVERS\USBVIDEO.SYS" in driver_files(system)
            assert r"C:\WINDOWS\SYSTEM\USBVIDEO.SYS" in driver_files(system)
        assert b"/native-status >A:\\DEVICE.TXT" in commands
        assert (b"/wait-interface present /settle" in commands) == (system == "me")
    ini = b"[boot]\r\nshell=Explorer.exe\r\n[386Enh]\r\n[drivers]\r\n"
    assert win9x_system_ini(ini) == ini.replace(b"[386Enh]\r\n", crlf(["[386Enh]", "device=" + VXD_PATH]))
    client = "\n".join(["video 160 x -120 bits 16 compression 32595559 sample 38400 image 38400",
                         *(f"frame {n} bytes 38400 checksum {n:08x}" for n in range(1, FRAMES + 1)),
                         f"AVSTEST: PASS {FRAMES} of {FRAMES} frames"])
    event = {"event": "commit", "kind": "yuy2", "width": 160, "height": 120}
    assert frame_witness(client, [event])
    assert frame_witness(client.replace("\n", "\r\n") + "\r\n", [event])
    assert not frame_witness(client.replace("bytes 38400", "bytes 38000"), [event])
    assert not frame_witness(client, [dict(event, height=240)])
    assert not frame_witness(re.sub(r"checksum [0-9a-f]{8}", "checksum 00000001", client), [event])
    explicit = "PASS CancelIo on issuing thread"
    exit_cancel = "PASS cancel on issuing thread exit"
    cycle = "\r\n".join([explicit, "PASS STOP with another thread's read pending",
                         "PASS read after restart", "PASS close from another thread",
                         f"AVSTEST: PASS {FRAMES} of {FRAMES} frames"])
    assert lifecycle_witness(cycle, "me")
    assert not lifecycle_witness(cycle.replace(explicit, exit_cancel), "me")
    assert lifecycle_witness(cycle.replace(explicit, exit_cancel), "w2k")
    assert not lifecycle_witness(cycle.replace("PASS CancelIo", "FAIL CancelIo"), "me")
    assert queue_id_matches("w2k", "avs-9x-w2k-4")
    assert not queue_id_matches("w2k", "avs-9x-me-4")
    assert not queue_id_matches("me", "avs-9x-me-4-extra")
    print("PASS native AVStream INF, boot batch, registry and capture witness selftest")


def main():
    if sys.argv[1:] == ["selftest"]:
        selftest()
        return 0
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", choices=SYSTEMS)
    for arg in ("base", "camera", "model", "package", "run", "qemu", "xp98_rig", "floppy_lib"):
        parser.add_argument("--" + arg.replace("_", "-"), type=Path, required=True)
    for arg in ("nt_tools", "dos_rig", "dos_boot"):
        parser.add_argument("--" + arg.replace("_", "-"), type=Path)
    parser.add_argument("--port", type=int)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--prepare", action="store_true")
    mode.add_argument("--smoke", action="store_true", help="prepare and boot without attaching the camera")
    a = parser.parse_args()
    if a.smoke and not a.port:
        parser.error("--smoke requires --port")
    if not (a.prepare or a.smoke) and (os.environ.get("GUESTQ_OWNER") != "avs" or not a.port or
                                       not queue_id_matches(a.system, os.environ.get("GUESTQ_ID", ""))):
        parser.error("the live reading requires the matching avs guest queue job")
    if a.system == "w2k" and not a.nt_tools:
        parser.error("Windows 2000 requires --nt-tools")
    if a.system != "w2k" and not (a.dos_rig and a.dos_boot):
        parser.error("Windows 98 and Me require --dos-rig and --dos-boot")
    for path, expected in ((a.camera, CAMERA_HASH), (a.model, MODEL_HASH)):
        if digest(path) != expected:
            parser.error(f"input hash mismatch: {path}")
    if a.dos_boot and digest(a.dos_boot) != (ME_BOOT_HASH if a.system == "me" else DOS_BOOT_HASH):
        parser.error(f"input hash mismatch: {a.dos_boot}")
    sys.path[:0] = [str(a.xp98_rig), str(a.xp98_rig / "pylib"), str(a.floppy_lib)]
    import floppy
    import qemuguest as q
    overlay, disk, boot = prepare(a, q, floppy)
    print(f"PASS {a.system} original camera hash, staged disk and registry inputs, and private overlay")
    if a.prepare:
        return 0
    try:
        completed = reading(a, q, floppy, disk, overlay, boot)
    except (RuntimeError, OSError, q.QmpError, subprocess.TimeoutExpired) as err:
        print(f"FAIL guest reading: {err}")
        completed = False
    logs = save_guest_logs(a, floppy, disk)
    if a.smoke:
        checks = {"setup and camera INF": logs["PREP.OK"].strip() == "PASS", "desktop": completed}
        if boot:
            checks["DOS registry import"] = logs["DOS.OK"].strip() == "PASS"
        (a.run / "result.json").write_text(json.dumps({"checks": checks}, indent=2) + "\n", encoding="ascii")
        return 0 if all(checks.values()) else 1
    try:
        save_setup_logs(a, overlay)
    except (OSError, ValueError, subprocess.SubprocessError) as err:
        print(f"FAIL saving on-disk setup logs: {err}")
    return result(a, logs, completed)


if __name__ == "__main__":
    raise SystemExit(main())
