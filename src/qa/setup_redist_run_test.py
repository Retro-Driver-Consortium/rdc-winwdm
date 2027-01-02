"""SETUP.EXE /REDIST run for real: a test build of the starter (WK_RD_TEST: the
version of Windows, its folder and the registry's place come from the
environment, the registry's under HKEY_CURRENT_USER) against a stand-in Setup
(design record 0220, section 10). setup_redist_test.c holds the decisions;
this is what the starter reads, runs, waits for, answers and writes.

    python qa/setup_redist_run_test.py [--watcom DIR] [--nasm PROGRAM]

Windows only: it needs Open Watcom and NASM there, as installer/build_w32.py
does. Nothing outside its own temporary folder and its own key is changed.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import contextlib
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import uuid

SRC = Path(__file__).resolve().parents[1]
KIT = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
DRIVER = r"System\CurrentControlSet\Services\WdmKit"
VXD = r"System\CurrentControlSet\Services\VxD\WDMKIT"
VXD120 = r"System\CurrentControlSet\Services\VxD\WKW120"
HOST = r"System\CurrentControlSet\Services\WDMHOST"
CONTROL = r"System\CurrentControlSet\Control\WkWdf"
RESTART = r"SOFTWARE\WINWDM-Restart"
WIN95, WIN98SE, NT31, NT351, NT4 = 0xC0000004, 0xC0000A04, 0x00000A03, 0x00003303, 0x05650004
WIN2000, XP, VISTA = 0x08930005, 0x0A280105, 0x17700006
(READY, RESTART_NEEDED, NOTHING, NOT_AVAILABLE, BLOCKED, BUSY, FAILED, BAD_CALL, NOT_ADMIN, NEEDED) = range(10)
FIELDS = ["Report", "Setup", "Windows", "Result", "Name", "Reason", "Before", "Installed", "Changed", "Native",
          "WDM", "KMDF", "Sound", "Restart", "SetupExit", "End"]
FOLDERS = {WIN95: "95", WIN98SE: "98-me", NT31: "nt3-4", NT351: "nt3-4", NT4: r"nt3-4\nt4", WIN2000: "nt-x86"}


def sample(kind):
    """The guide's own sample, as a reader copies it."""
    text = (SRC.parent / "docs/using/redistributable.md").read_text(encoding="ascii")
    start = text.index("```" + kind + "\n") + len(kind) + 4
    return text[start:text.index("```", start)]


def build(out, watcom, nasm, alter=None):
    """The starter's test build and the stand-in, by build_w32.py's own steps."""
    sys.path.insert(0, str(SRC / "installer"))
    import build_w32
    src = SRC
    if alter:
        src = out / "src"
        (src / "gui").mkdir(parents=True)
        for path in (SRC / "gui").glob("setup_*"):
            shutil.copyfile(path, src / "gui" / path.name)
        name, old, new = alter
        text = (src / "gui" / name).read_text(encoding="ascii")
        assert text.count(old) == 1, ("alteration site", name, old)
        (src / "gui" / name).write_text(text.replace(old, new), encoding="ascii")
        for folder in ("rt", "qa", "resources", "include"):
            (src / folder).mkdir()
            for path in (SRC / folder).glob("*.*"):
                if path.is_file():
                    shutil.copyfile(path, src / folder / path.name)
    tools = build_w32.W32(str(src), str(out / "obj"), watcom, nasm)
    library = tools.runtime()
    programs = []
    (out / "caller.c").write_text(sample("c") + "int PASCAL WinMain(HINSTANCE a, HINSTANCE b, LPSTR tail, int show)\n"
                                  "{\n    (void)a; (void)b; (void)show;\n    return InstallWinWdm(tail);\n}\n", encoding="ascii")
    for name, source, flags in (("starter", "gui/setup_launcher.c", ["-dWK_RD_TEST"]),
                                ("child", "qa/setup_redist_child.c", []), ("caller", str(out / "caller.c"), [])):
        obj = str(out / "obj" / (name + ".obj"))
        exe = str(out / (name + ".exe"))
        tools.cc(name, source, obj, build_w32.RT_WARN + ["-dWK_KIT_VERSION=1.11.0.0"] + flags)
        # The starter with its manifest: without one Windows asks for an
        # administrator for the name SETUP.EXE alone.
        tools.link_program(name, exe, [obj], [library, "advapi32", "user32"], resources=None if name != "starter" else (
            os.path.join("resources", "gui.rc"), ["-dWK_SETUP", "-dWK_STARTER"]))
        programs.append(Path(exe))
    return programs


class Rig:
    def __init__(self, scratch, starter, child, caller):
        import winreg
        self.reg = winreg
        self.scratch = scratch
        self.package = scratch / "kit of another"           # a space in the path
        self.windows = scratch / "windows"
        self.base = r"Software\WinwdmRedistTest-" + uuid.uuid4().hex[:8]
        self.caller = caller
        self.package.mkdir()
        shutil.copyfile(starter, self.package / "SETUP.EXE")
        for folder in {*FOLDERS.values()}:
            (self.package / folder).mkdir(parents=True, exist_ok=True)
            shutil.copyfile(child, self.package / folder / "SETUP.EXE")
        self.reset()

    def drop(self, path=None):
        path = path or self.base
        try:
            with self.reg.OpenKey(self.reg.HKEY_CURRENT_USER, path) as key:
                children = [self.reg.EnumKey(key, i) for i in range(self.reg.QueryInfoKey(key)[0])]
        except FileNotFoundError:
            return
        for child in children:
            self.drop(path + "\\" + child)
        self.reg.DeleteKey(self.reg.HKEY_CURRENT_USER, path)

    def reset(self, version=WIN95):
        self.drop()
        if self.windows.exists():
            shutil.rmtree(self.windows)
        self.windows.mkdir()
        self.version = version

    def set(self, path, **values):
        with self.reg.CreateKey(self.reg.HKEY_CURRENT_USER, self.base + "\\" + path) as key:
            for name, value in values.items():
                kind = self.reg.REG_DWORD if isinstance(value, int) else self.reg.REG_SZ
                self.reg.SetValueEx(key, name, 0, kind, value)

    def host(self, start, there=True, **values):
        self.set(HOST, Start=start, **values)
        self.set(KIT, HostService="1")
        if there:
            self.put(r"DRIVERS\WDMHOST.SYS", "host")
            self.set(HOST, ImagePath=r"\SystemRoot\DRIVERS\WDMHOST.SYS")
            self.put(r"WINWDM\WINWDM.SYS", "kit")
            self.set(DRIVER, ImagePath=r"\SystemRoot\WINWDM\WINWDM.SYS")

    def found(self, path):
        try:
            self.reg.OpenKey(self.reg.HKEY_CURRENT_USER, self.base + "\\" + path).Close()
            return True
        except FileNotFoundError:
            return False

    def short(self, path):
        """The 8.3 path, as Windows' queue can have it; the folder is made for the question."""
        Path(path).mkdir(exist_ok=True)
        text = ctypes.create_unicode_buffer(400)
        ctypes.WinDLL("kernel32").GetShortPathNameW(path, text, 400)
        return text.value

    def queue(self, path, members, second=""):
        """A REG_MULTI_SZ with the empty strings that a deletion has."""
        with self.reg.CreateKey(self.reg.HKEY_CURRENT_USER, self.base + "\\" + path) as key:
            data = ("".join(member + "\0" for member in members) + "\0").encode("utf-16-le")
            set_value = ctypes.WinDLL("advapi32").RegSetValueExW
            set_value.argtypes = (ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32)
            assert set_value(int(key), "PendingFileRenameOperations" + second, 0, self.reg.REG_MULTI_SZ, data, len(data)) == 0

    def put(self, name, text):
        path = self.windows / name
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(text.encode("ascii"))

    def receipt(self, version):
        """As a first installation leaves it: each later line with a line feed of its own before it."""
        self.put(r"WINWDM\DESKTOP.VER", f"{version}\r\npending\r\n\r\n\nW=1.00\r\n\nP=placed\r\n")

    def kit(self, version, phase="placed", **values):
        """Explorer Setup's kit, with the driver host on NT 4.0."""
        self.set(KIT, DisplayVersion=version, **values)
        if self.version == NT4:
            self.host(3)
        elif self.version in (WIN95, WIN98SE):
            (self.windows / "SYSTEM" / "WKW120").mkdir(parents=True, exist_ok=True)
            for leaf in ("WKW120.SYS", "WKW1209.SYS"):
                self.put("SYSTEM\\WKW120\\" + leaf, "library")
            for key, leaf in ((VXD, "WINWDM.386"), (VXD120, "WKW120.VXD")):
                self.put("WINWDM\\" + leaf, "vxd")
                self.set(key, StaticVxD=str(self.windows / "WINWDM" / leaf))
        elif self.version == WIN2000:
            for leaf in ("WKW120.SYS", "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS", "WKS600L.SYS", "WKS600U.SYS"):
                (self.windows / "System32" / "drivers").mkdir(parents=True, exist_ok=True)
                self.put("System32\\drivers\\" + leaf, "stub")
        self.put(r"WINWDM\DESKTOP.VER", f"{version}\r\n{phase}\r\n1\r\n")

    def wizard(self, version, new=False):
        if version:
            self.host(0)
        self.put(r"WINWDM\KIT.ID", "WINWDM software driver 1\r\n")
        if version:
            self.put(r"WINWDM\KIT.VER", version + "\r\nRDC WinWDM")
        if new:
            self.put(r"WINWDM\KIT.NEW", "x")
        elif (self.windows / r"WINWDM\KIT.NEW").exists():
            (self.windows / r"WINWDM\KIT.NEW").unlink()

    def environment(self, user=False, build=2222):
        env = dict(os.environ, WK_RD_TEST_VERSION=f"{self.version:x}", WK_RD_TEST_BUILD=f"{build:x}",
                   WK_RD_TEST_WINDOWS=str(self.windows), WK_RD_TEST_KEY=self.base + "\\",
                   WK_RD_TEST_USER="1" if user else "0", __COMPAT_LAYER="RunAsInvoker")   # for the stand-in
        env.pop("RDCWINWDM_REDIST", None)
        return env

    def start(self, *switches, user=False, build=2222):
        env = self.environment(user, build)
        line = f'"{self.package}\\SETUP.EXE" ' + " ".join(switches)
        self.started = subprocess.Popen(line, env=env, cwd=self.scratch, creationflags=subprocess.CREATE_NO_WINDOW)
        return self.started

    def call(self, *switches, want, child=None, does=None, code=0, **report):
        """One call. CHILD: the switches the Setup must get, or none may run; DOES: what it does; CODE: how it ends."""
        for name in ("CHILD.TXT", "GO.TXT"):
            (self.windows / name).unlink(missing_ok=True)
        path = self.scratch / "a report.txt"
        path.unlink(missing_ok=True)
        user = report.pop("user", False)
        process = self.start("/REDIST", *switches, f'/REPORT="{path}"', user=user, build=report.pop("build", 2222))
        seen = self.windows / "CHILD.TXT"
        if child is not None:
            for _ in range(3000):
                if seen.exists() or process.poll() is not None:
                    break
                time.sleep(0.01)
            assert seen.exists(), ("no Setup ran", process.poll(), path.exists() and path.read_text())
            for again in range(50):             # another program of the machine can still have it open
                try:
                    tail, variable, folder = seen.read_text(encoding="mbcs").split("|")
                    break
                except PermissionError:
                    time.sleep(0.05)
            assert (tail.strip(), variable) == (child, "1"), (tail, variable, child)
            wanted = report.pop("folder", FOLDERS[self.version])
            assert Path(folder) == self.package / wanted, (folder, wanted)
            assert process.poll() is None and path.read_bytes() == b"", "the starter waits, and has written nothing"
            if does:
                does()
            self.put("GO.TMP", str(code))
            (self.windows / "GO.TMP").rename(self.windows / "GO.TXT")
        result = process.wait(timeout=60)
        text = path.read_bytes().decode("ascii") if path.exists() else None
        assert result == want, (switches, result, want, text)
        if child is None:
            assert not seen.exists(), ("a Setup ran", switches, text)
        rows = [line.split("=", 1) for line in text.split("\r\n")[:-1]]
        assert [name for name, _ in rows] == FIELDS and text.endswith("End=1\r\n"), text
        found = dict(rows)
        report = {"Report": "1", "Setup": "1.11.0.0", "Result": str(want), **report}
        report.setdefault("SetupExit", "" if child is None else str(code))
        assert all(found[name] == value for name, value in report.items()), (switches, report, found)
        assert bool(found["Reason"]) == (want not in (READY, NEEDED) and not (want == RESTART_NEEDED and child is not None)), found
        return found


@contextlib.contextmanager
def held(path, share):
    """PATH open to another program for reading and writing; the value closes it."""
    kernel = ctypes.WinDLL("kernel32")
    kernel.CreateFileW.restype = ctypes.c_void_p
    handle = kernel.CreateFileW(str(path), 0xC0000000, share, None, 3, 0, None)
    assert handle != ctypes.c_void_p(-1).value
    once = iter((handle,))

    def free():
        for one in once:
            kernel.CloseHandle(ctypes.c_void_p(one))
    try:
        yield free
    finally:
        free()


def systems(rig):
    # A first installation, the answer after it, a second call before the restart, and one after it.
    rig.reset(WIN95)

    def install():
        rig.kit("1.11.0.0", WdmMaxLevelValue="1.00")
        rig.receipt("1.11.0.0")
        rig.put("SYSTEM.INI", "[WINWDM]\r\nWdmMaxLevel=1.00\r\n")
        rig.put("WININIT.INI", f"[rename]\r\n{rig.windows}\\WINWDM.RST={rig.windows}\\WINWDM.RSN\r\n")
    rig.call(want=RESTART_NEEDED, child="/S", does=install, code=10, Windows="95", Before="none", Installed="1.11.0.0",
             Changed="1", WDM="1.00", Restart="1", Native="none", Sound="0")
    rig.call(want=RESTART_NEEDED, Before="1.11.0.0", Changed="0", Restart="1")
    # A list another program holds to write is read all the same; one it keeps
    # to itself is waited for; one that is away for a moment is still one.
    path = rig.windows / "WININIT.INI"
    for share in (3, 0):
        with held(path, share) as free:
            timer = threading.Timer(0.3, free)
            timer.start()
            rig.call("/STATUS", want=RESTART_NEEDED, Restart="1")
            timer.join()
    path.rename(rig.windows / "WININIT.OLD")
    timer = threading.Timer(0.3, lambda: (rig.windows / "WININIT.OLD").rename(path))
    timer.start()
    rig.call("/STATUS", want=RESTART_NEEDED, Restart="1")
    timer.join()
    # The wait ends in a reading: lines of others do not ask for a restart.
    rig.put("WININIT.INI", "[rename]\r\nNUL=C:\\TEMP\\A.TMP\r\n")
    with held(path, 0) as free:
        timer = threading.Timer(0.3, free)
        timer.start()
        rig.call("/STATUS", want=READY, Restart="0")
        timer.join()
    # One that is read, changes, and is then gone for good is none.
    # A pause of the writer can end the starter's wait early: that is not the case, and it is made again.
    for attempt in range(5):
        process = rig.start("/REDIST", "/STATUS", build=2222)
        begin, turn = time.monotonic(), 0
        while time.monotonic() - begin < 1.5:
            turn += 1
            path.write_bytes(b"[rename]\r\nNUL=C:\\TEMP\\%05u.TMP\r\n" % turn)
            time.sleep(0.005)
        while True:
            try:
                path.unlink()
                break
            except PermissionError:             # the starter has it open for its look
                assert time.monotonic() - begin < 30, "the list cannot be removed"
                time.sleep(0.001)
        waited = process.poll() is None
        assert process.wait(30) == READY, "a list that is gone for good is waited for"
        if waited:
            break
    assert waited, "the starter never saw the list go"
    # The kit's folder counts by its place and not by its name: on either side
    # of a line and with its long or its short name, and no other folder does.
    kit = str(rig.windows / "WINWDM")
    own = (f"NUL={kit}\\KS.SYS", f"{kit.upper()}\\KS.SYS=C:\\TEMP\\KS.SYS", f"NUL={rig.short(kit)}\\KS.SYS",
           f"C:\\TEMP\\A.SYS={rig.short(kit).lower()}\\KMDF\\B\\A.SYS", f"NUL={rig.short(str(rig.windows))}\\WINWDM.RSN")
    others = ("NUL=C:\\ARCHIVE\\WINWDM\\OLD.SYS", f"NUL={rig.scratch}\\WINWDM\\OLD.SYS", "NUL=C:\\TEMP\\WINWDM.RSN",
              f"C:\\A.SYS={kit}2\\A.SYS")
    for lines, want in ((own, RESTART_NEEDED), (others, READY)):
        for line in lines:
            rig.put("WININIT.INI", f"[rename]\r\n{line}\r\n")
            rig.call("/STATUS", want=want, Restart="1" if want == RESTART_NEEDED else "0")
    # A file that is being written anew is empty for a moment.
    rig.put("WININIT.INI", "")
    timer = threading.Timer(0.1, lambda: rig.put("WININIT.INI", f"[rename]\r\nNUL={kit}\\KS.SYS\r\n"))
    timer.start()
    rig.call("/STATUS", want=RESTART_NEEDED, Restart="1")
    timer.join()
    rig.put("WININIT.INI", "")
    with held(path, 0):
        rig.call("/STATUS", want=RESTART_NEEDED, Restart="1")       # not readable: not taken for none
    rig.call(want=READY, Before="1.11.0.0", Installed="1.11.0.0", Changed="0", Restart="0", KMDF="none")
    rig.call("/STATUS", want=READY)
    rig.call("/STATUS", "/WDM=1.10", want=NEEDED, Changed="0")
    rig.call("/WDM=6.00", "/KMDF", "/SOUND", want=READY, child="/S /WDM120 /WDM=6.00 /KMDF=own /SOUND95=on", does=lambda: (
        rig.put("SYSTEM.INI", "[WINWDM]\r\nWdmMaxLevel=6.00\r\nWdmApproximate=2\r\n"),
        rig.set(KIT, Kmdf98Setup="installed", WdmMaxLevelValue="6.00", WdmApproximate=2), rig.set(CONTROL, Route="own"), rig.set(r"Software\WdmKit\Winmm95", Enabled=1)),
        WDM="6.00", KMDF="rdc", Sound="1")
    # The level the user has is not lowered.
    rig.call("/WDM=1.05", want=READY, WDM="6.00")
    # What a driver is told: the opt-in's level, and a ceiling below it.
    for level, option, told in (("1.20", "", "1.00"), ("1.10", "0", "1.00"), ("1.20", "1", "1.20"), ("1.10", "1", "1.10"),
                                ("6.00", "1", "1.20"), ("1.05", "2", "1.05"), ("", "2", "6.00"), ("6.00", "2", "6.00"),
                                ("x", "1", "1.20"), ("1.05", "3", "1.00"), ("0x110", "2", "1.10"), ("0x111", "2", "6.00"), ("1.0", "2", "1.00")):
        rig.put("SYSTEM.INI", f"[WINWDM]\r\nWdmMaxLevel={level}\r\nWdmApproximate={option}\r\n")
        rig.call("/STATUS", want=READY, WDM=told)

    # A ceiling or an opt-in that Setup did not write it keeps.
    for level, option, record, asked, want in (
            ("1.05", "2", {"WdmApproximate": 2}, "1.20", BLOCKED), ("1.05", "2", {"WdmApproximate": 2, "WdmMaxLevelValue": "1.05"}, "1.20", NEEDED),
            ("1.10", "", {}, "1.10", NEEDED), ("1.10", "", {}, "1.20", BLOCKED), ("", "1", {}, "6.00", BLOCKED),
            ("", "1", {"WdmApproximate": 1}, "6.00", NEEDED), ("junk", "", {}, "6.00", NEEDED)):
        rig.reset(WIN95)
        rig.kit("1.11.0.0", **record)
        rig.put("SYSTEM.INI", f"[WINWDM]\r\nWdmMaxLevel={level}\r\nWdmApproximate={option}\r\n")
        rig.call("/STATUS", "/WDM=" + asked, want=want)

    rig.reset(WIN98SE)
    rig.call(want=NOTHING, Windows="98SE", Native="1.00", Installed="unknown")
    rig.call(want=NOTHING, Windows="98", build=1998)
    rig.call("/WDM=1.10", want=RESTART_NEEDED, child="/S /WDM=1.20", code=10,
             does=lambda: rig.kit("1.11.0.0", Wdm120Supplement=1, WdmApproximate=1), WDM="1.20")
    rig.set(KIT, WdmApproximate=0)                      # the services turned off
    rig.call("/WDM=1.10", "/STATUS", want=NEEDED, WDM="none")
    rig.set(KIT, WdmApproximate=2, Kmdf98Setup="installed")
    rig.call("/KMDF", "/STATUS", want=NEEDED, KMDF="none")      # installed and not chosen
    rig.set(CONTROL, Route="OWN")
    rig.call("/KMDF", want=READY, WDM="6.00", KMDF="rdc")
    rig.set(KIT, Kmdf98Setup="retired")
    rig.call("/KMDF", "/STATUS", want=NEEDED, KMDF="none")

    for version, name in ((NT31, "NT3"), (NT351, "NT3")):
        rig.reset(version)
        rig.call(want=READY, child="/S", does=lambda: rig.wizard("1.11.0.0"),
                 Windows=name, Before="none", Installed="1.11.0.0", WDM="1.10", Sound="1")
        rig.set(HOST, WdmMaxLevel=0x105)
        rig.call("/WDM=1.05", want=READY, WDM="1.05")
        rig.call("/WDM=1.10", want=BLOCKED, child="/S /WDM=1.10", does=None, WDM="1.05")     # it kept the level
        # What Setup does not write it does not raise, and it takes no opt-in away for that.
        rig.set(HOST, WdmMaxLevel=0, WdmApproximate=2, WdmLevel=0x105)
        rig.call("/WDM=1.10", want=BLOCKED, WDM="1.05")
        rig.set(HOST, WdmLevel=0, IgnoreLevels=1)
        rig.call("/WDM=1.20", want=BLOCKED, WDM="1.10")
        rig.set(HOST, WdmApproximate=0, IgnoreLevels=0)
        rig.host(4)                                             # disabled
        rig.call(want=BLOCKED)
        (rig.windows / r"WINWDM\WINWDM.SYS").unlink()
        rig.call("/STATUS", want=BLOCKED)
        rig.put(r"WINWDM\WINWDM.SYS", "kit")
        rig.set(HOST, Start="x")
        rig.call(want=BLOCKED, WDM="unknown")
        rig.set(HOST, Start=0, WdmMaxLevel="x")                 # a level that is none
        rig.call(want=BLOCKED, WDM="unknown")
        rig.set(HOST, WdmMaxLevel=0x105)
        rig.set(r"SOFTWARE\WINWDM", KmdfOwnSetup="installed")
        rig.set(CONTROL, Route="own")
        rig.set(HOST, WdmApproximate=2, WdmMaxLevel=0)
        rig.call("/KMDF", "/WDM=6.0", want=READY, KMDF="rdc", WDM="6.00")
        rig.set(RESTART)
        rig.call("/KMDF", want=RESTART_NEEDED, Restart="1")
        for values, told in (({"WdmMaxLevel": 0x110}, "1.10"), ({"WdmApproximate": 1}, "1.10"), ({"WdmMaxLevel": 0x130}, "1.20"),
                             ({"WdmLevel": 0x100}, "1.20"), ({"WdmLevel": 0x105}, "1.05"), ({"IgnoreLevels": 1}, "1.10"),
                             ({"IgnoreLevels": 0}, "1.05"), ({"WdmLevel": 0, "WdmMaxLevel": 0, "LevelsPending": 1}, "1.10"),
                             ({"LevelsPending": 0}, "1.10")):
            rig.set(HOST, **values)
            rig.call("/STATUS", want=RESTART_NEEDED, WDM=told)
    # A run whose driver host could not be made is not finished.
    rig.reset(NT351)
    rig.wizard("1.11.0.0")
    rig.drop(rig.base + "\\" + HOST)
    rig.call("/STATUS", want=NEEDED)
    rig.call(want=FAILED, child="/S")
    rig.call(want=READY, child="/S", does=lambda: rig.host(0))
    (rig.windows / r"DRIVERS\WDMHOST.SYS").unlink()            # the service alone is no host
    rig.call("/STATUS", want=NEEDED)
    for image in ("\\??\\" + str(rig.windows / r"WINWDM\KIT.ID"), r"WINWDM\KIT.ID"):
        rig.set(HOST, ImagePath=image)
        rig.call("/STATUS", want=READY)

    rig.reset(NT4)
    rig.call("/KMDF", want=READY, child="/S /KMDF=own", does=lambda: (
        rig.kit("1.11.0.0", KmdfOwnSetup="installed"), rig.set(CONTROL, Route="own")), KMDF="rdc")
    rig.set(CONTROL, PendingRoute="own")
    rig.call("/KMDF", want=RESTART_NEEDED, KMDF="rdc")         # HOSTCTL's too, from the next start
    rig.set(CONTROL, PendingRoute=1, Route="own")
    rig.call("/KMDF", want=BLOCKED, KMDF="microsoft")          # no route anyone knows
    rig.set(CONTROL, PendingRoute="microsoft", Route="own")
    rig.call("/KMDF", want=BLOCKED, KMDF="microsoft")
    rig.set(KIT, KmdfVersion="1.11")
    rig.call("/KMDF", "/STATUS", want=NEEDED, KMDF="microsoft 1.11")    # it needs 6.00
    rig.set(HOST, WdmApproximate=2)
    rig.call("/KMDF", want=RESTART_NEEDED, KMDF="microsoft 1.11")
    rig.set(KIT, KmdfVersion="1.9")
    rig.call("/KMDF", want=BLOCKED, KMDF="microsoft 1.9")
    # The wizard's kit there is upgraded by the wizard, which has no framework for it.
    rig.reset(NT4)
    rig.wizard("1.9")
    rig.call("/KMDF", want=BLOCKED)
    rig.call(want=READY, child="/S", folder="nt3-4", does=lambda: rig.wizard("1.11.0.0"), Before="1.9", Installed="1.11.0.0")

    rig.reset(WIN2000)
    rig.call(want=NOTHING, Native="1.10")
    rig.call("/WDM=1.20", want=READY, child="/S /WDM=1.20", does=lambda: (
        rig.kit("1.11.0.0", Wdm120Supplement=2, WdmApproximate=1),
        rig.set(r"System\CurrentControlSet\Control\WdmKit", WdmApproximate=1)), WDM="1.20")
    rig.set(r"System\CurrentControlSet\Control\WdmKit", WdmApproximate=2)
    rig.call("/WDM=6.00", want=READY, WDM="6.00")
    rig.set(KIT, Wdm600Templates=1)                     # cut before they were placed
    rig.call("/WDM=6.00", "/STATUS", want=NEEDED)
    rig.reset(XP)
    rig.call("/WDM=1.20", want=NOTHING, user=True, Windows="XP")
    rig.reset(VISTA)
    rig.call("/WDM=6.00", "/KMDF", "/SOUND", want=NOTHING, user=True, Windows="LATER", Native="6.00")


def states(rig):
    # An older kit is upgraded though it holds what is asked for; a newer one stays, or is in the way.
    rig.reset(NT4)
    rig.kit("1.8")
    rig.call("/STATUS", want=NEEDED, Before="1.8", Installed="1.8")
    rig.call(want=RESTART_NEEDED, child="/S", does=lambda: rig.kit("1.11.0.0"), code=10, Before="1.8", Installed="1.11.0.0")
    # The versions are numbers: 1.10 is older than 1.11.0.0 and newer than 1.9.
    for version in ("1.9", "1.10"):
        for system in (WIN95, NT4):
            rig.reset(system)
            rig.kit(version)
            rig.call("/STATUS", want=NEEDED, Before=version, Installed=version)
            rig.call(want=RESTART_NEEDED, child="/S", does=lambda: rig.kit("1.11.0.0"), code=10, Before=version, Installed="1.11.0.0")
    rig.reset(NT4)
    for version in ("1.11.0.1", "1.12.0.0"):
        rig.kit(version)
        rig.call(want=READY, Installed=version)
        rig.call("/WDM=6.00", want=BLOCKED)
    rig.kit("1.11.0")           # no kit has three parts
    rig.call(want=BLOCKED, Installed="unknown", WDM="unknown")
    rig.kit("1.4")
    rig.call(want=BLOCKED, Installed="1.4")
    # Microsoft's files of an earlier kit, wherever they left a trace: only where a Setup would have to run.
    versions = r"System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1"
    service = r"System\CurrentControlSet\Services\Wdf01000"
    kit = str(rig.windows / "WINWDM")
    for system in (WIN95, WIN98SE):
        for trace in (lambda: rig.set(KIT, KmdfFiles="x"), lambda: rig.set(KIT, KmdfPending="x"),
                      lambda: rig.set(KIT, Kmdf98PriorRoute="none"), lambda: rig.set(CONTROL, Route="microsoft"),
                      lambda: (rig.set(versions, Service="wdf01000"), rig.set(service, ImagePath="\\??\\" + kit + r"\WKWDF\WDF01000.SYS"))):
            rig.reset(system)
            rig.kit("1.8", InstallLocation=kit, Wdm120Supplement=1, WdmApproximate=2)
            trace()
            last = rig.found(service)
            want = NEEDED if last and system == WIN98SE else BLOCKED
            rig.call("/STATUS", "/WDM=1.05", want=want)
            if want == BLOCKED:
                rig.call("/WDM=1.05", want=BLOCKED)
            rig.kit("1.11.0.0")
            rig.call("/WDM=1.00" if system == WIN95 else "/WDM=1.05", want=READY)
    rig.reset(NT4)
    # Records nobody can read.
    rig.kit("1.x")
    rig.call(want=BLOCKED, Installed="unknown", WDM="unknown")
    rig.reset(NT4)
    rig.wizard(None)
    rig.call(want=BLOCKED, Installed="unknown")
    # Runs that were cut: before the record, before the version, and in an upgrade.
    rig.reset(NT351)
    rig.wizard(None, new=True)
    rig.call(want=READY, child="/S", does=lambda: rig.wizard("1.11.0.0"), Before="unknown")
    for system in (NT351, NT4):                 # the wizard's, on NT 4.0 too
        rig.reset(system)
        rig.put(r"WINWDM\KIT.NEW", "x")
        rig.call("/STATUS", want=NEEDED, Before="unknown")
        rig.call(want=READY, child="/S", folder="nt3-4", does=lambda: rig.wizard("1.11.0.0"))
    rig.reset(WIN95)
    rig.put(r"WINWDM\DESKTOP.VER", "1.11.0.0\r\npending\r\n\r\n")
    rig.call(want=READY, child="/S", does=lambda: rig.kit("1.11.0.0"), Before="1.11.0.0")
    rig.kit("1.9")
    rig.put(r"WINWDM\DESKTOP.O15", "1.11.0.0\r\nplaced\r\n1\r\n")
    (rig.windows / r"WINWDM\DESKTOP.VER").unlink()
    rig.call("/STATUS", want=NEEDED, Before="1.11.0.0")
    rig.kit("1.9")
    rig.put(r"WINWDM\DESKTOP.VER", "1.12.0.0\r\nplaced\r\n1\r\n")
    rig.call(want=BLOCKED)                              # a newer Setup's cut upgrade
    # Uninstalled, and Windows still has to delete the files.
    rig.reset(WIN95)
    rig.put("WININIT.INI", f"[rename]\r\nNUL={rig.windows}\\WINWDM\\WINWDM.386\r\n")
    rig.call(want=BUSY, Installed="none")
    manager = r"System\CurrentControlSet\Control\Session Manager"
    for system in (NT351, NT4):
        for queued, want in (([r"\??\C:\TEMP\A.TMP", ""], NEEDED), ([r"\??\C:\TEMP\A.TMP", "", "\\??\\" + kit + r"\HOSTCTL.EXE", ""], BUSY),
                             (["\\??\\" + kit.upper(), ""], BUSY), (["\\??\\" + kit + r"2\A.EXE", ""], NEEDED)):
            rig.reset(system)
            rig.queue(manager, queued)
            rig.call("/STATUS", want=want, Installed="none")
        for member in (kit.replace("windows", "WINDOWS") + r"\A", r"C:\WINNT\System32\drivers\wdmhost.sys", rig.short(kit) + r"\A"):
            rig.reset(system)
            (rig.windows / "WINWDM").mkdir()    # a file that waits for its deletion is in it
            rig.queue(manager, ["\\??\\" + member, ""], "2")
            rig.call("/STATUS", want=BUSY)
    # What Setup ended with.
    for code, want in ((5, BUSY), (4, BLOCKED), (1, FAILED), (2, FAILED), (3, FAILED), (0, FAILED), (10, FAILED)):
        rig.reset(NT4)
        rig.call(want=want, child="/S", code=code, Changed="1")


def missing(rig):
    """A registration or a file of it that is gone is no READY."""
    for system, switches, files, keys, values in (
            (WIN95, "/WDM=1.00", (r"WINWDM\WINWDM.386",), (VXD,), {}),
            (WIN98SE, "/WDM=1.20", (r"WINWDM\WKW120.VXD", r"SYSTEM\WKW120\WKW120.SYS", r"SYSTEM\WKW120\WKW1209.SYS"), (VXD120,), {"Wdm120Supplement": 1, "WdmApproximate": 1}),
            (NT4, "/WDM=1.00", (r"WINWDM\WINWDM.SYS", r"DRIVERS\WDMHOST.SYS"), (DRIVER, HOST), {}),
            (WIN2000, "/WDM=1.20", tuple("System32\\drivers\\WKW120" + letter + ".SYS" for letter in ("", "L", "U", "A")), (),
             {"Wdm120Supplement": 2, "WdmApproximate": 1}),
            (WIN2000, "/WDM=6.00", (r"System32\drivers\WKS600L.SYS", r"System32\drivers\WKS600U.SYS"), (),
             {"Wdm600Templates": 2, "WdmApproximate": 2})):
        for name in files + keys:
            rig.reset(system)
            rig.kit("1.11.0.0", **values)
            rig.call("/STATUS", switches, want=READY)
            if name in keys:
                rig.drop(rig.base + "\\" + name)
            else:
                (rig.windows / name).unlink()
                (rig.windows / name).mkdir()        # and a folder is no driver
            rig.call("/STATUS", switches, want=NEEDED)
    # The driver host's file alone is no service.
    rig.reset(NT4)
    rig.kit("1.11.0.0")
    rig.drop(rig.base + "\\" + HOST)
    (rig.windows / "System32" / "drivers").mkdir(parents=True)
    rig.put(r"System32\drivers\WDMHOST.SYS", "host")
    (rig.windows / r"DRIVERS\WDMHOST.SYS").unlink()
    rig.call("/STATUS", want=NEEDED)
    rig.set(HOST, Start=0)                                      # and it is the one NT takes without an ImagePath
    rig.call("/STATUS", want=READY)
    # A driver host that Setup did not make keeps its level from Setup.
    for system, make in ((NT4, lambda: rig.kit("1.8")), (NT351, lambda: rig.wizard("1.8"))):
        rig.reset(system)
        make()
        rig.set(KIT, HostService="0")
        rig.call("/STATUS", want=NEEDED)
        rig.call("/WDM=1.20", want=BLOCKED)
        rig.drop(rig.base + "\\" + HOST)                       # none yet, as with the kits up to 1.7: Setup makes one
        rig.call("/STATUS", "/WDM=1.20", want=NEEDED)


def calls(rig):
    def bare(*switches, want, **more):
        process = rig.start(*switches, **more)
        assert process.wait(timeout=60) == want, (switches, process.returncode, want)

    rig.reset(NT4)
    rig.call(want=NOT_ADMIN, user=True, Installed="unknown")
    rig.call("/STATUS", want=NEEDED, user=True)
    for switches in (("/REDIST", "/S"), ("/REDIST", "/WDM=1.30"), ("/REDIST", "/REPORT=")):
        bare(*switches, want=BAD_CALL)
    # The report's name must be free and good, before anything is done.
    taken = rig.scratch / "taken.txt"
    taken.write_text("mine")
    bare("/REDIST", f'/REPORT="{taken}"', want=BAD_CALL)
    assert taken.read_text() == "mine" and not (rig.windows / "CHILD.TXT").exists()
    bare("/REDIST", f'/REPORT="{rig.scratch}\\no such\\r.txt"', want=BAD_CALL)
    # A package without this Windows' folder.
    away = rig.package / "nt-x86"
    away.rename(rig.package / "away")
    (away / "SETUP.EXE").mkdir(parents=True)            # nor is a folder of the name one
    rig.version = WIN2000
    rig.call(want=NOTHING)
    found = rig.call("/WDM=1.20", want=BAD_CALL)
    assert found["Reason"].endswith("nt-x86."), found
    rig.call("/WDM=1.20", "/STATUS", want=BAD_CALL)
    shutil.rmtree(away)
    (rig.package / "away").rename(away)
    # Another Setup is open: no answer about what it may be changing.
    kernel = ctypes.WinDLL("kernel32")
    create = kernel.CreateMutexW
    create.restype = ctypes.c_void_p
    close = kernel.CloseHandle
    close.argtypes = (ctypes.c_void_p,)
    place = rig.base.partition("\\")[2]
    for version, name in ((NT4, "-WINWDM-Kit-Setup"), (WIN2000, "-WINWDM-Kit-Setup"), (WIN2000, "-WINWDM-Kit-Setup-All")):
        rig.reset(version)
        handle = create(None, False, place + name)
        assert handle
        rig.call("/WDM=6.00", want=BUSY, Installed="unknown")
        close(handle)
    # A second starter waits for the first, and then finds the work done.
    rig.reset(NT4)
    first = rig.start("/REDIST")
    while not (rig.windows / "CHILD.TXT").exists():
        assert first.poll() is None
        time.sleep(0.01)
    second = rig.start("/REDIST")
    time.sleep(0.5)
    assert second.poll() is None and first.poll() is None
    rig.kit("1.11.0.0")
    (rig.windows / "CHILD.TXT").unlink()
    rig.put("GO.TXT", "0")
    assert first.wait(timeout=60) == READY and second.wait(timeout=60) == READY
    assert not (rig.windows / "CHILD.TXT").exists(), "the second one ran a Setup"


def killed(rig):
    """The lock stands while the Setup runs, though it never asks for it and the starter is gone."""
    rig.reset(NT4)
    first = rig.start("/REDIST")
    while not (rig.windows / "CHILD.TXT").exists():
        assert first.poll() is None
        time.sleep(0.01)
    first.kill()
    first.wait()
    rig.call(want=BUSY)
    rig.put("GO.TXT", "0")
    time.sleep(1)
    rig.call("/STATUS", want=NEEDED)


def samples(rig):
    """The guide's batch file and its C function."""
    (rig.package.parent / "WINWDM").mkdir()
    shutil.copytree(rig.package, rig.package.parent / "WINWDM", dirs_exist_ok=True)
    batch = rig.scratch / "INSTALL.BAT"
    batch.write_text(sample("bat"), encoding="ascii", newline="\r\n")
    temp = rig.scratch / "temp files"
    temp.mkdir()
    asked = "Restart Windows when this installation has ended.\n"
    done = "Installing the driver...\n"
    rig.reset(NT4)
    for prepare, want in ((lambda: rig.kit("1.11.0.0"), done), (lambda: rig.set(RESTART), asked + done),
                          (lambda: rig.reset(WIN2000), done), (lambda: (rig.reset(NT4), rig.kit("1.4")), None)):
        prepare()
        result = subprocess.run(["cmd", "/c", str(batch)], cwd=rig.scratch, env=dict(
            rig.environment(), TEMP=str(temp), PATH=os.path.join(os.environ["SystemRoot"], "System32")),
                                stdout=subprocess.PIPE, text=True, timeout=60, creationflags=subprocess.CREATE_NO_WINDOW)
        if want is None:
            assert "Name=BLOCKED" in result.stdout and result.stdout.endswith("RDC WinWDM could not be installed.\n"), result.stdout
        else:
            assert result.stdout == want, result.stdout
    for prepare, want in ((lambda: rig.kit("1.11.0.0"), READY), (lambda: (rig.kit("1.11.0.0"), rig.set(RESTART)), RESTART_NEEDED),
                          (lambda: rig.reset(WIN2000), NOTHING), (lambda: rig.set(RESTART), BUSY)):
        rig.reset(NT4)
        prepare()
        env = rig.environment()
        assert subprocess.run(f'"{rig.caller}" {rig.package}\\SETUP.EXE', env=env, timeout=60).returncode == want


def run(directory, programs):
    directory.mkdir()
    rig = Rig(directory, *programs)
    try:
        systems(rig)
        states(rig)
        missing(rig)
        calls(rig)
        killed(rig)
        samples(rig)
    finally:
        rig.put("GO.TXT", "0")          # for a stand-in that a failed case left waiting
        rig.started.wait(timeout=60)
        rig.drop()


ALTERATIONS = (
    ("setup_redist_run.h", "(reads ? 4000UL : 1000UL)", "1"),
    ("setup_redist_run.h", "return away < 5 ? -2 : n;", "return -1;"),
    ("setup_redist_run.h", "return away < 5 ? -2 : n;", "return reads || away < 5 ? -2 : n;"),
    ("setup_redist_run.h", "if (!shortName) return 0;", "if (!shortName || *a) return 0;"),
    ("setup_redist.h", "if (same(path, folder)) return 1;", 'if (strstr(path, "\\\\WINWDM")) return folder != NULL;'),
    ("setup_redist.h", "if (WkRdOurs(text + at, i - at, windows, folder, same)) return 1;", ""),
    ("setup_redist_run.h", 'WkRdDigits((unsigned long)wkRdKit, 1, digits)', 'WkRdDigits(1, 1, digits)'),
    ("setup_redist_run.h", "WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 && ", ""),
    ("setup_redist_run.h", 'if (before.system == WK_RD_NT4 && before.wizard) edition = "nt3-4";', ""),
    ("setup_redist_run.h", "            WkRdRead(windows, &now);\n", ""),
    ("setup_redist_run.h", "inherited.bInheritHandle = TRUE;", ""),
    ("setup_redist_run.h", "NULL, CREATE_NEW,", "NULL, CREATE_ALWAYS,"),
    ("setup_redist_run.h", "if (lock && error != ERROR_ALREADY_EXISTS) {", "if (lock) {"),
    ("setup_redist_run.h", 'if (n == -1) n = WkRdFile(folder, "\\\\DESKTOP.O15"', 'if (n == -3) n = WkRdFile(folder, "\\\\DESKTOP.O15"'),
    ("setup_redist_run.h", "number != 0, number, &notes);", "0, number, &notes);"),
    ("setup_redist_run.h", "state->level = state->limit = base;", ""),
    ("setup_redist_run.h", "ignored == 1 || marked > 0", "ignored == 1 || pending"),
    ("setup_redist_run.h", 'if (!start ||', 'if ('),
    ("setup_redist_run.h", ' || !WkRdImageThere(windows, host, "ImagePath", "System32\\\\drivers\\\\WDMHOST.SYS") ||', " ||"),
    ("setup_redist_run.h", "if (WkRdPresent(host, \"Start\") &&", "if ("),
    ("setup_redist_run.h", "attributes != (DWORD)-1 && !(attributes & FILE_ATTRIBUTE_DIRECTORY)", "attributes != (DWORD)-1"),
    ("setup_redist_run.h", "if (nt && WkRdQueued(folder, text, sizeof(text))) state->restart = 1;",
     "if (nt && WkRdQueued(folder, text, sizeof(text))) state->restart = 0;"),
    ("setup_redist_run.h", "if (found) *restart = 1; ", "if (found) *restart |= 0; "),
    ("setup_redist_run.h", 'int found = WkRdString(control, "PendingRoute", route, sizeof(route));', "int found = 0;"),
    ("setup_redist_run.h", "state->legacy = WkRdLegacy(system);", "state->legacy = 0 && WkRdLegacy(system);"),
    ("setup_redist_run.h", 'if (!strncmp(image, "\\\\??\\\\", 4)) image += 4;', ""),
    ("setup_redist_run.h", "if (!request.status && !WkRdMayInstall(version))", "if (!WkRdMayInstall(version))"),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--watcom", default=os.environ.get("WATCOM"))
    parser.add_argument("--nasm", default=shutil.which("nasm"))
    parser.add_argument("--no-alterations", action="store_true")
    args = parser.parse_args()
    if os.name != "nt":
        print("setup_redist_run_test: needs Windows, skipped")
        return 0
    if not args.watcom or not args.nasm:
        parser.error("Open Watcom (--watcom or WATCOM) and NASM (--nasm or PATH) are needed to build the test")
    with tempfile.TemporaryDirectory(prefix="setup-redist-", dir=os.environ.get("WINWDM_POLICY_SCRATCH"),
                                     ignore_cleanup_errors=True) as directory:
        scratch = Path(directory).resolve()
        (scratch / "build").mkdir()
        run(scratch / "run", build(scratch / "build", args.watcom, args.nasm))
        print("setup_redist_run_test: the starter answered every case")
        if args.no_alterations:
            return 0
        alterations = ALTERATIONS
        if "~" not in Rig.short(None, str(scratch / "a name with blanks")):
            # A volume without short names cannot show that they are asked for.
            alterations = [row for row in ALTERATIONS if "shortName" not in row[1]]
        for number, alteration in enumerate(alterations):
            place = scratch / f"build{number}"
            place.mkdir()
            programs = build(place, args.watcom, args.nasm, alteration)
            try:
                run(scratch / f"run{number}", programs)
            except AssertionError:
                continue
            raise SystemExit("setup_redist_run_test: an altered starter was not caught: " + alteration[1])
    print(f"setup_redist_run_test: PASS, {len(alterations)} altered copies caught")
    return 0


if __name__ == "__main__":
    sys.exit(main())
