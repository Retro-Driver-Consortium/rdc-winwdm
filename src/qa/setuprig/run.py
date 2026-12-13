"""Headless Windows Setup checks on overlays, one queue job per reading."""
import argparse
from hashlib import file_digest
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
# On a box the queue sets GUESTQ_RROOT (its root, bases\ and vm\ below it); the
# reading folders live under the root's vm folder there.
RROOT = os.environ.get("GUESTQ_RROOT", "")
VM = Path(RROOT) / "vm" if RROOT else Path("E:/rdc-usb-vm")
BASE_ROOT = Path(RROOT) / "bases" if RROOT else VM / "nvme34t/cxG2-remote-qa/bases"
BASES = {
    "2000": (BASE_ROOT / "win2k-sp4-x86-q35-base.qcow2",
             "7fc9714e7a184bf484d494ec32a25911703813675bc4afbfb51dc486523465b8"),
    "xp64": (BASE_ROOT / "winxp64-base.qcow2",
             "68a3c6049d0407e80db9e7e8f10b7a61d0e8f5ce6206d43be79fe1290a799f13"),
    # Windows Server 2003 x64 Service Pack 2 (CSDVersion 0x200), built from the
    # SP1 base w2k3x64.qcow2 with Microsoft's SP2 package. Present on this
    # machine only: a job on a box fails the base check cleanly.
    "2003x64": (BASE_ROOT / "ws2003x64-sp2-base.qcow2" if RROOT
                else VM / "wifi-2003x64/ws2003x64-sp2-base.qcow2",
                "bde9a45beb493c0b3395074a8f2d3f0ad78ea7eeb76a5d6721dc9b5a5f05708c"),
    "nt40": (BASE_ROOT / "nt40-base.img",
             "433b8135de12e9e717a23c75768c57a5adb09ab1049972fc24070d7cd7196010"),
}
AMD64_PAIR = {
    "WDF01000.SYS": "8d51b57dfa6bb7b06ae12dbd8e5cdf65d319b401ed8d11a6cc917d1db0fda6cd",
    "WDFLDR.SYS": "ef2363e3c39c903769a147fb129e2e666e2397174c38f24499455a176eb9f03e",
}
JOBS = {("2000", "install"), ("2000", "refuse"), ("nt40", "cng"),
        ("xp64", "refuse"), ("2003x64", "refuse"), ("xp64", "install"), ("2003x64", "install")}
Popen = subprocess.Popen


def spawn(command, *args, **kwargs):
    # ntvm requests detached flags for standalone CLI sessions. Queue children
    # need to stay in the job's process tree and run without a desktop window.
    strip = subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP
    kwargs["creationflags"] = (kwargs.get("creationflags", 0) & ~strip) | subprocess.CREATE_NO_WINDOW
    if command[0] == "qemu-system-i386":
        command = [str(QEMU), *command[1:]]
    return Popen(command, *args, **kwargs)


def sha(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def need(path):
    if not path.is_file():
        raise FileNotFoundError(path)
    return path


def batch(path, content):
    path.write_bytes(content.replace("\n", "\r\n").encode("ascii"))


def child_args(target, mode, base, digest, work, port):
    return argparse.Namespace(guest=target, base=str(base), base_sha256=digest,
                              work=str(work), port=port, qemu=str(QEMU),
                              layout=None, package=str(HERE / "inputs"), exclude=None)


def child(target, mode, base, digest, work, port, check):
    rig = HERE / "rig/pci"
    os.environ["NDIS6_RIG_GUESTS"] = str(rig / "guests")
    os.environ["NDIS6_RIG_ROOT"] = str(rig / "leg")
    sys.path.insert(0, str(rig / "leg"))
    import nlxp
    e0 = nlxp.run_e0
    q = nlxp.q
    # cscript output reaches COM1 with NUL bytes (UTF-16 pieces); the donor's
    # serial_lines would drop every E0 line that follows one, so strip them.
    # The XP x64 base lists its second IDE disk (the medium) well after the
    # desktop shows: the first Run command found D: not ready and the error
    # dialog then blocked every retry. Give it time before the first command.
    wait_desktop = e0.Reading.wait_desktop

    def settled_desktop(self, *args, **kwargs):
        result = wait_desktop(self, *args, **kwargs)
        if target == "xp64":
            time.sleep(120)
        return result
    e0.Reading.wait_desktop = settled_desktop

    def serial_lines(path, prefix="E0 "):
        try:
            data = Path(path).read_bytes()
        except OSError:
            return []
        cut = data.rfind(b"\n")
        if cut < 0:
            return []
        out = []
        for line in data[:cut].replace(b"\0", b"").decode("ascii", "replace").split("\n"):
            line = line.rstrip("\r").rstrip()
            if line.startswith(prefix):
                out.append(line)
        return out
    q.serial_lines = serial_lines
    common = dict(family="nt", watch="xp", signing_ignore=True, vga="VGA")
    if target == "2000":
        e0.PROFILES[target] = dict(e0.PROFILES["xp"], **{
            "name": "Windows 2000 SP4 q35", "host_poweroff": True,
            # The 2000 base is a uniprocessor q35 image with the Cirrus adapter
            # (as the kmdf2k rig runs it): other video or CPU hardware raises
            # Found New Hardware wizards the watcher does not know.
            "hw": ["-machine", "q35", "-cpu", "pentium3", "-m", "512", "-rtc", "base=localtime",
                   "-global", "ICH9-LPC.acpi-pci-hotplug-with-bridge-support=off",
                   "-global", "q35-pcihost.pci-hole64-size=0"],
        })
    else:
        e0.PROFILES[target] = dict(common, name=target, layout="dvorak" if target == "xp64" else "qwerty",
                                  hw=["-machine", "pc", "-cpu", "qemu64", "-smp", "2",
                                      "-accel", "tcg,thread=multi", "-m", "2048", "-rtc", "base=localtime"])
    profile = e0.PROFILES[target]
    folder = HERE / "inputs" / ("2k" if target == "2000" else "x64-" + mode)
    guest = HERE / "guest"
    hardware = r"PCI\VEN_8086&DEV_100E" if target == "2000" else r"USB\VID_0BDA&PID_8157"
    missing_future = []
    service = inf = "-"
    if mode == "install":
        expected = ["SETUP.EXE", "CARRIER.SYS", "WDFLDR.SYS", "WDF01000.SYS"]
        infs = list((folder / "drv").glob("*.inf"))
        missing_future = [rel for rel in expected if not (folder / rel).is_file()]
        if len(infs) != 1:
            missing_future.append("drv/ (one real converted vendor INF and its payload)")
        if missing_future and (target == "2000" or not check):
            raise ValueError(f"incomplete install input {folder}: {missing_future}")
        if not missing_future:
            for name, want in (AMD64_PAIR.items() if target != "2000" else ()):
                if sha(folder / name) != want:
                    raise ValueError(f"KMDF identity mismatch: {name}")
            inf = infs[0].name
            data = infs[0].read_bytes()
            text = data.decode("utf-16" if data.startswith(b"\xff\xfe") else "ascii")
            mark = re.search(r'WkNdis6Image,0,"(rdcwkn6_[a-f0-9]{32}_[a-f0-9]{16})\.sys"', text, re.I)
            if not mark or hardware not in text or not re.search(r"ServiceBinary\s*=\s*%12%\\WKN6\.SYS", text, re.I):
                raise ValueError("converted package lacks the expected WKN6 binding")
            service = mark[1]
            need(folder / "drv" / (service + ".sys"))
    else:
        need(folder / "SETUP.EXE")

    class ChildLeg(nlxp.XpLeg):
        max_boots = 3 if mode == "install" else 1

        def qemu_args(self, tag):
            if target == "2000":
                self.no_nic_boot = tag if tag != "b1" or mode == "refuse" else None
                cmd = super().qemu_args(tag)
                cmd = ["cirrus-vga,id=e0vga,addr=0x2" if v == "VGA,id=e0vga,addr=0x2" else v for v in cmd]
            else:
                cmd = nlxp.nic_leg.NicLeg.qemu_args(self, "setup")[:-2]
                cmd = [value.replace("serial-setup.log", f"serial-{tag}.log") for value in cmd]
                debug_path = Path(self.dir) / f"debugcon-{tag}.log"
                cmd += ["-chardev", f"file,id=dbg,path={debug_path}",
                        "-device", "isa-debugcon,iobase=0xe9,chardev=dbg"]
                # NicLeg's IDE disk and the established x64 USB Ethernet model.
                if tag == "b1" and mode == "install":
                    cmd += ["-device", "usb-ehci,id=ehci", "-netdev", "user,id=n0",
                            "-device", "usb-rtl8157,bus=ehci.0,netdev=n0,id=nic0"]
            if "user,id=n0" in cmd:
                cmd[cmd.index("user,id=n0")] = "user,id=n0,restrict=on"
            return [*cmd, "-L", str(QEMU.parent / "pc-bios")]

        def prepare(self):
            Path(self.shots).mkdir(parents=True, exist_ok=False)
            self.disk = str(Path(self.dir) / "disk.qcow2")
            q.new_overlay(self.qimg, self.a.base, "qcow2", self.disk)
            medium = Path(self.dir) / "medium"
            medium.mkdir()
            self.stage_guest(str(medium), None)
            self.medium = str(medium)
            (medium / "E0LEG.BAT").unlink(missing_ok=True)
            for name in ("REGSTATE.VBS", "REBOOT.VBS", "KMDF.REG", "DELKMDF.REG", "SIGNING.REG"):
                shutil.copyfile(guest / name, medium / name)
            shutil.copyfile(folder / "SETUP.EXE", medium / "SETUP.EXE")
            if mode == "install":
                for name in ("CARRIER.SYS", "WDF01000.SYS", "WDFLDR.SYS"):
                    shutil.copyfile(folder / name, medium / name)
                shutil.copyfile(guest / ("RDCUDEV32.EXE" if target == "2000" else "RDCUDEV64.EXE"),
                                medium / "RDCUDEV.EXE")
                shutil.copytree(folder / "drv", medium / "DRV")
            batch(medium / "E0LEG.CMD", rendered)

        def setup_boot(self):
            return e0.Reading.setup_boot(self)

        def install_seen(self):
            return any(line == "E0 CHECK install PASS" for line in self.all_lines())

    rendered = (guest / "CHILD.CMD").read_text("ascii")
    for key, value in (("SERVICE", service), ("HARDWARE", hardware), ("PROFILE", target),
                       ("MODE", mode), ("INF", inf)):
        rendered = rendered.replace(f"@{key}@", value)
    assert not re.search(r"@[A-Z]+@", rendered)

    if check:
        dry = object.__new__(ChildLeg)
        dry.a = child_args(target, mode, base, digest, work, port)
        dry.p = profile
        dry.dir, dry.medium, dry.disk = map(str, (work, work / "medium", work / "disk.qcow2"))
        dry.qmp, dry.vnc = port, port + 1 - 5900
        for tag in ("setup", "b1", "b2", "b3") if mode == "install" else ("setup", "b1"):
            cmd = dry.qemu_args(tag)
            read_devices = [v.split(",",1)[0] for i,v in enumerate(cmd) if i and cmd[i-1] == "-device"]
            network = set(read_devices) & {"e1000", "usb-rtl8157", "usb-host"}
            attached = tag == "b1" and mode == "install"
            assert network == ({("e1000" if target == "2000" else "usb-rtl8157")} if attached else set())
            assert cmd.count("user,id=n0,restrict=on") == int(attached)
            assert "-display" in cmd and "none" == cmd[cmd.index("-display")+1]
            print(tag, subprocess.list2cmdline([str(QEMU), *cmd]))
        if missing_future:
            print("BLOCKED-ON-KMDFX64", ", ".join(missing_future))
            return 3
        return 0

    # The x64 donor uses a soft desktop match for these known base images.
    original = e0.screens.run_desktop_match
    e0.screens.run_desktop_match = lambda screen, kind, *, console=False: (
        original(screen, kind, console=console) or
        (screen is not None and not console and target == "xp64"))
    leg = ChildLeg(child_args(target, mode, base, digest, work, port))
    leg.setup_watch_class = e0.screens.ModalWatcher
    leg.prepare()
    leg.setup_boot()
    ended = leg.leg()
    lines = leg.all_lines()
    captures = leg.logs()
    (Path(leg.dir) / "verdict-input.json").write_text(json.dumps(dict(serial=lines, captures=captures), indent=2), "ascii")
    checks = ("kmdf_missing",) if mode == "refuse" else ("install", "binding", "bound-refusal", "device-removal", "cleanup")
    failures = [name for name in checks if f"E0 CHECK {name} PASS" not in lines]
    if mode == "install":
        for tag in ("b1", "b2", "b3"):
            if not any(line.startswith("E0 BOOT") for line in q.serial_lines(Path(leg.dir) / f"serial-{tag}.log")):
                failures.append("missing boot " + tag)
        debug = "\n".join(f.read_text("ascii", errors="replace") for f in sorted(Path(leg.dir).glob("debugcon-b*.log")))
        if not re.search(r"WKN6: image DriverEntry status=(?:0x)?0{8}\b", debug, re.I):
            failures.append("vendor DriverEntry success")
        if target != "2000" and not re.search(r"WKN6: carrier load status=0{8}\b", debug, re.I):
            failures.append("x64 carrier diagnostic")
    if not ended or failures or any(line.endswith(" FAIL") for line in lines):
        print("FAIL", failures)
        return 1
    print("PASS", target, mode)
    return 0


def nt4(base, work, port, check):
    rig = HERE / "rig/nt4"
    folder = HERE / "inputs/nt4"
    files = [need(folder / name) for name in ("SETUP.EXE", "RDCCNG.SYS", "WKNDIS6.SYS")]
    sys.path.insert(0, str(rig))
    import harness
    floppy, ntvm = harness.load_libs(str(rig))
    medium = work / "source"
    disk = work / "run/disk.qcow2"
    extra = ["-L", str(QEMU.parent / "pc-bios"), "-drive",
             "if=ide,index=1,driver=vvfat,dir=" + str(medium) + ",fat-type=16,snapshot=on"]
    run_cmd = need(HERE / "guest/NT4.CMD")
    if check:
        command = ntvm.qemu_command("nt40", str(disk), port, floppy=str(work / "boot.img"), extra=extra)
        assert "snapshot=on" in command[-1] and command[command.index("-display")+1] == "none"
        print(subprocess.list2cmdline([str(QEMU), *command[1:]]))
        return 0
    medium.mkdir(parents=True, exist_ok=False)
    for path in files:
        shutil.copyfile(path, medium / path.name)
    (medium / "NT4MEDIA.OK").touch()
    batch(work / "RUN.CMD", run_cmd.read_text("ascii"))
    floppy.make(str(work / "boot.img"), [str(work / "RUN.CMD")], label="SETUPPACK")
    a = argparse.Namespace(system="nt40", floppy=str(work / "boot.img"), run=str(work / "run"),
                           base=str(base), port=port, command="a:\\run", done="DONE.TXT",
                           timeout=600, after=0, shutdown=True, shell="explorer", time_scale=1.0,
                           boot_wait=60, user="Administrator", cdrom=None, keep_overlay=False,
                           max_cpu=0, extra=extra)
    os.environ["PATH"] = str(QEMU.parent) + os.pathsep + os.environ["PATH"]
    result = harness.Run(a, floppy, ntvm).go()
    if result:
        return result
    output = Path(a.run) / "floppy"
    passed = ((output / "DONE.TXT").read_text("ascii").strip() == "PASS"
              and (output / "STEPS.TXT").read_text("ascii").splitlines() == ["INSTALL PASS", "REMOVAL PASS"])
    print("PASS NT4 RDCCNG install and removal" if passed else "FAIL NT4 RDCCNG")
    return 0 if passed else 1


def main():
    global QEMU
    parser = argparse.ArgumentParser()
    parser.add_argument("target", choices=BASES)
    parser.add_argument("mode", choices=("cng", "install", "refuse"))
    parser.add_argument("--check", action="store_true")
    a = parser.parse_args()
    if (a.target, a.mode) not in JOBS:
        parser.error("unsupported job")
    base, pin = BASES[a.target]
    need(base)
    qemu_dir = HERE / "qemu/pci"
    if a.target in ("xp64", "2003x64") and a.mode == "install":
        qemu_dir = VM / "n6bigping/bin"
    QEMU = need(qemu_dir / "qemu-system-x86_64.exe")
    need(qemu_dir / "qemu-img.exe")
    need(qemu_dir / "pc-bios/bios-256k.bin")
    subprocess.Popen = spawn
    if not a.check:
        job = os.environ.get("GUESTQ_ID", "")
        if (os.environ.get("GUESTQ_OWNER") != "setuppack" or not re.fullmatch(r"[A-Za-z0-9_.-]+", job)
                or not re.fullmatch(rf"setuppack-{a.target}-{a.mode}-r[0-9]+", job)):
            raise RuntimeError("this reading requires its guestq job")
        if sha(base) != pin:
            raise RuntimeError(f"base identity mismatch: {base}")
        port = int(os.environ["GUESTQ_PORTBASE"])
        if not 5900 < port < 65515:
            raise RuntimeError("invalid guestq port block")
        work = VM / "setuppack" / job
    else:
        port = 48740
        work = VM / "setuppack" / f"dry-{a.target}-{a.mode}"
    if a.target == "nt40":
        return nt4(base, work, port, a.check)
    return child(a.target, a.mode, base, pin, work, port, a.check)


if __name__ == "__main__":
    sys.exit(main())

