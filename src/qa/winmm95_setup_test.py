"""Exercise the Windows 95 installer functions against fake Setup and profile state.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import re
import sys

SRC = Path(__file__).resolve().parents[1]
DRIVER = "WDMWAV16.DRV"
SYSTEM_COPY = "SYSTEM\\" + DRIVER
ROOT_KEY = r"Enum\ROOT\WDMWINMM"
CLASS_KEY = r"System\CurrentControlSet\Services\Class\MEDIA\0003"
NATIVE_CLASS = r"System\CurrentControlSet\Services\Class\MEDIA\0000"


class Cut(Exception):
    pass


class Setup:
    parsed = None           # The script's constants and code, read once.

    @classmethod
    def parse(cls):
        source = (SRC / "installer/winmm95.nsh").read_text()
        constants = dict(re.findall(r'^!define (\w+) "([^"]+)"', source, re.M))
        constants["WINMM95_PRESENTATIONS"] = constants["WINMM95"] + r"\Presentations"
        code = {
            name.replace("${PREFIX}", prefix): [
                line.replace("${PREFIX}", prefix).split(";", 1)[0].strip() for line in body.splitlines()
                if line.strip() not in ("!ifdef L95", "!endif")     # The Windows 95 Setup is read.
            ]
            for prefix in ("", "un.")
            for name, body in re.findall(r"^Function (\S+)\n(.*?)^FunctionEnd$", source, re.M | re.S)
        }
        code["Winmm95Declined"] = ["StrCpy $Declined 1"]     # Its report is desktop.nsi's.
        code["AppendSetupLog"] = []
        cls.parsed = constants, code

    def __init__(self):
        if not self.parsed:
            self.parse()
        self.constants, self.code = map(dict, self.parsed)
        self.values = {"WINDIR": "WINDOWS", "SYSDIR": "SYSTEM", "INSTDIR": "KIT", "PLUGINSDIR": "PLUGINS"}
        self.new = b"kit's"     # This kit's driver, as Setup holds it at an upgrade.
        self.staged = None      # The bytes written beside the system copy.
        self.queued = {}        # WININIT.INI's rename lines, the new name first.
        # Lines NSIS wrote with file calls: Windows 95's profile calls answer
        # from their cache until FlushINI, and write the file from it.
        self.unflushed = {}
        self.dirty = False      # a profile change not yet written out
        self.part = None        # And the bytes on their way to the staged name.
        self.profile = {"wave": "native-wave.drv", "midi": "native-midi.drv"}
        self.native = self.profile.copy()
        self.registry = {}
        self.keys = {}
        self.placed = {}        # "Placed", kept apart from the marks the tests compare.
        self.aside = None       # The renamed driver's bytes and time.
        self.line = ""          # Setup's or UNINST's parameters.
        self.remove_veto = False
        self.setupx_deletes_class = False
        self.devnode = self.locked = self.reboot = self.error = False
        self.files = {"KIT\\AUDIO\\" + DRIVER}
        self.place = b"kit's"
        self.stamp = "30000000", "1"
        self.bad = None         # The file and its byte that cannot be read.
        self.pending = ["[rename]\r\n", "NUL=OTHER.DRV\r\n"]
        self.fail = None
        self.withdrawn = False  # Nothing may turn the driver on now.
        self.retire_requested = False
        self.helpers = []       # The copies REMOVEMEDIA ran from.
        self.kit = b"kit's"     # The kit's own copy.
        self.wininit = "COPY"   # WininitCopy's answer; "none" and "" as it has them.
        self.torn = None        # The WININIT.INI line that cannot be read.
        self.shut = False       # Another process lets nobody read the system copy.

    def media(self, marker=DRIVER):
        self.devnode = True
        self.files.add(SYSTEM_COPY)
        self.keys[ROOT_KEY + r"\0000"] = {"Driver": r"MEDIA\0003"}
        self.keys[CLASS_KEY] = {"WkWinmm95": marker}
        self.keys[CLASS_KEY + r"\Drivers\wave"] = {"Driver": DRIVER}
        self.keys[CLASS_KEY + r"\Drivers\midi"] = {"Driver": DRIVER}
        self.keys[NATIVE_CLASS] = {"Driver": "native-wave.drv"}

    def remove_media(self, cmd):
        kit = "KIT\\AUDIO\\" + DRIVER
        executable = kit if kit in self.files and not self.helpers else SYSTEM_COPY
        self.helpers.append(executable)
        actual = self.expand(cmd)
        if actual.endswith(",REMOVEMEDIA RETIRE"):
            assert self.registry.get("Enabled", "0") == "0"
            self.retire_requested = True
            if self.kit != b"kit's" and kit not in actual:
                self.keys[self.constants["WINMM95_PRESENTATIONS"]].clear()
            return
        assert actual == f'"WINDOWS\\RUNDLL.EXE" {executable},REMOVEMEDIA 0000', actual
        assert self.registry["MediaClass"] == r"MEDIA\0003"
        if not self.remove_veto and not (executable == kit and self.kit != b"kit's"):
            self.devnode = False
            del self.keys[ROOT_KEY + r"\0000"]
            if self.setupx_deletes_class:
                self.delete_class()

    def delete_class(self):
        self.keys = {k: v for k, v in self.keys.items() if k != CLASS_KEY and not k.startswith(CLASS_KEY + "\\")}

    def expand(self, value):
        value = re.sub(r"\$\{(\w+)\}", lambda m: self.constants[m[1]], value)
        value = value.replace("$\\r", "\r").replace("$\\n", "\n").replace("$\\t", "\t").replace("\1", '"')
        return re.sub(r"\$(\w+)", lambda m: self.values.get(m[1], ""), value)

    def run(self, name):
        code = self.code[name]
        if name.endswith("Winmm95RemoveMedia"):
            self.helpers = []
        labels = {line[:-1]: i for i, line in enumerate(code) if line.endswith(":")}
        at = 0
        for _ in range(4000):
            if at == len(code):
                return
            if code[at].startswith("ExecWait "):
                self.remove_media(code[at].split("'", 2)[1])
                at += 1
                continue
            parts = re.findall(r'"([^"]*)"|([^\s"]+)', code[at].replace('$\\"', "\1"))
            at += 1
            if not parts or code[at - 1].endswith(":"):
                continue
            op, *args = [quoted or bare for quoted, bare in parts]
            a = [self.expand(arg) for arg in args]
            var = args[0][1:] if args else None
            jump = "0"
            if op == "Return":
                return
            if op == "Abort":
                self.aborted = True
                return
            if op == "Push":
                self.pushed = a[0]
                continue
            if op == "MessageBox":
                self.told = a[1], a[2:]
                continue
            if op == "SetErrorLevel":
                self.level = a[0]
                continue
            if op == "Call" and a[0].removeprefix("un.") == "WininitCopy":
                assert self.pushed == self.values["WINDIR"] + "\\WININIT.INI"
                self.pushed = self.wininit
                self.error = False
                continue
            if op == "Pop":
                self.values[var] = self.pushed
                continue
            if op == "Call" and a[0] == "un.AppendSetupLog":
                continue
            if op == "Call" and a[0] == "SameFiles":
                bytes_of = {SYSTEM_COPY: self.place if SYSTEM_COPY in self.files else None,
                            "PLUGINS\\" + DRIVER: self.new, "KIT\\AUDIO\\WDMWAVQ.NXT": self.staged,
                            "KIT\\AUDIO\\WDMWAVQ.PRT": self.part}
                first = bytes_of[self.values["R8"]]
                self.error = first is None or first != bytes_of[self.values["R9"]]     # It clears the flag itself.
            elif op == "Call":
                self.run(a[0])
            elif op == "StrCpy":
                at_char = int(a[3]) if len(a) > 3 else 0
                text = "" if at_char < -len(a[1]) else a[1][at_char:]     # As NSIS does.
                self.values[var] = text[:int(a[2])] if len(a) > 2 and a[2] else text
            elif op == "${GetParameters}":
                self.values[var] = self.line
            elif op == "StrCmp":
                jump = a[2] if a[0].lower() == a[1].lower() else (a[3] if len(a) > 3 else "0")
            elif op == "StrLen":
                self.values[var] = str(len(a[1]))
            elif op == "IntOp":
                self.values[var] = str(int(a[1]) + (int(a[3]) if a[2] == "+" else -int(a[3])))
                assert a[2] in ("+", "-")
            elif op == "IntCmp":
                jump = a[2 + (0 if int(a[0]) == int(a[1]) else 1 if int(a[0]) < int(a[1]) else 2)]
            elif op == "Goto":
                jump = a[0]
            elif op in ("ClearErrors", "SetErrors"):
                self.error = op == "SetErrors"
            elif op == "IfErrors":
                jump = a[0] if self.error else (a[1] if len(a) > 1 else "0")
                self.error = False
            elif op in ("EnumRegKey", "EnumRegValue"):
                if op == "EnumRegValue":
                    names = (list(self.registry) + list(self.placed)
                             if a[2] == self.constants["WINMM95"] else list(self.keys.get(a[2], {})))
                else:
                    prefix = a[2] + "\\"
                    names = sorted({k[len(prefix):].split("\\", 1)[0]
                                    for k in self.keys if k.startswith(prefix)})
                    if a[2] == ROOT_KEY and self.devnode and not names:
                        names = ["0000"]
                index = int(a[3])
                self.values[var] = names[index] if index < len(names) else ""
            elif op.startswith("ReadReg"):
                key = self.registry if a[2] == self.constants["WINMM95"] else self.keys.get(a[2], {})
                key = self.placed if a[3] == "Placed" else key
                if self.fail == "Read " + a[3]:
                    key = {}
                self.values[var] = key.get(a[3], "")
                self.error |= a[3] not in key
            elif op.startswith("WriteReg"):
                assert a[1] == self.constants["WINMM95"]
                assert not (self.withdrawn and a[2] == "Enabled" and a[3] == "1"), "turned on again"
                if self.fail == a[2]:
                    self.error = True
                else:
                    (self.placed if a[2] == "Placed" else self.registry)[a[2]] = a[3]
            elif op == "DeleteRegValue" and self.fail == "Delete " + a[2]:
                self.error = True
            elif op == "DeleteRegValue":
                self.error |= (self.placed if a[2] == "Placed" else self.registry).pop(a[2], None) is None
            elif op == "DeleteRegKey":
                if a[0] == "/ifempty":
                    registry = a[2]
                    values = self.registry if registry == self.constants["WINMM95"] else self.keys.get(registry)
                    if not values and not any(key.startswith(registry + "\\") for key in self.keys):
                        self.keys.pop(registry, None)
                elif a[1] == self.constants["WINMM95"]:
                    self.registry.clear()
                elif a[1] == self.fail:
                    self.error = True
                elif a[1] == self.constants["WINMM95"] + r"\Levels":
                    self.keys.pop(a[1], None)
                else:
                    assert a[1] == CLASS_KEY
                    self.delete_class()
            elif op == "ReadINIStr" and a[1].endswith("WININIT.INI"):
                self.values[var] = self.queued.get(a[3], "")
                self.error |= a[3] not in self.queued
            elif op == "ReadINIStr":
                self.values[var] = self.profile.get(a[3], "")
            elif op == "FlushINI" and a[0].endswith("WININIT.INI"):
                # A pending change is written over the file from the cache,
                # and a line that only the file held is gone.
                if not self.dirty:
                    self.queued.update(self.unflushed)
                self.unflushed.clear()
                self.dirty = False
            elif op == "DeleteINIStr" and a[0].endswith("WININIT.INI"):
                self.unflushed.clear()      # written over from the cache
                self.dirty = True
                if self.fail != op:
                    self.queued.pop(a[2], None)
            elif op == "DeleteINIStr":
                if self.fail == a[2]:
                    self.error = True
                else:
                    self.profile.pop(a[2])
            elif op == "IfFileExists":
                jump = a[1] if a[0] in self.files else (a[2] if len(a) > 2 else "0")
            elif op == "CopyFiles" and a[2].endswith(".PRT"):
                if self.fail == "CopyFiles":
                    self.error = True
                else:
                    self.files.add(a[2])
                    self.part = self.new[:2] if self.fail == "short" else self.new
            elif op == "CopyFiles":
                assert a[1] in self.files
                if self.fail == "CopyFiles":
                    self.error = True
                else:
                    self.files.add(SYSTEM_COPY)
                    self.place = self.kit
                    self.stamp = "30000002", "2"
            elif op == "Rename" and a[0] == "/REBOOTOK":
                assert a[1] in self.files and a[2] in self.files
                if self.fail != "Rename":       # NSIS says nothing of a line it could not write.
                    self.unflushed[a[2]] = a[1] + ("~1" if self.fail == "form" else "")
            elif op == "Rename" and a[0].endswith(".PRT"):
                assert a[1] not in self.files
                self.files.remove(a[0])
                self.files.add(a[1])
                self.staged, self.part = self.part, None
            elif op == "Rename":
                if self.locked or a[0] not in self.files or a[1] in self.files:
                    self.error = True
                else:
                    self.files.remove(a[0])
                    self.files.add(a[1])
                    if a[0] == SYSTEM_COPY:
                        self.aside = self.place, self.stamp
                    elif self.aside:
                        self.place, self.stamp = self.aside
            elif op == "Sleep":
                pass
            elif op == "Delete" and a[-1].startswith("KIT\\AUDIO\\WDMWAVQ."):
                self.files.discard(a[-1])
                if a[-1].endswith(".NXT"):
                    self.staged = None
                else:
                    self.part = None
            elif op == "Delete":
                if not self.locked:
                    self.files.discard(a[-1])
                elif a[0] == "/REBOOTOK":
                    self.pending.append("NUL=" + a[1] + "\r\n")
            elif op == "GetFullPathName":
                # NSIS gives nothing for a name that is not there, and flags it.
                gone = a[2].endswith(".NXT") and a[2] not in self.files
                self.values[args[1][1:]] = "" if gone else a[2]
                self.error |= gone
            elif op == "CreateDirectory":
                pass
            elif op == "FileOpen" and a[1].endswith(DRIVER):
                self.values[var] = a[1]
                self.bytes = getattr(self, "bytes", {})
                self.read = getattr(self, "read", {})
                self.read[a[1]] = 0
                self.bytes[a[1]] = iter(self.place if a[1] == SYSTEM_COPY else self.kit)
                self.error |= a[1] not in self.files or (self.shut and a[1] == SYSTEM_COPY)
            elif op == "GetFileTime":
                assert a[0] == SYSTEM_COPY
                failed = a[0] not in self.files or self.fail == op
                self.error |= failed
                self.values[args[1][1:]], self.values[args[2][1:]] = ("", "") if failed else self.stamp
            elif op == "FileSeek" and a[0] == "WININIT":
                self.values[args[3][1:]] = "END" if a[2] == "END" or self.torn is None else "cut"
            elif op == "FileSeek":
                size = len(self.place) if a[0] == SYSTEM_COPY else len(self.kit)
                if self.fail == op + a[2] and a[0] == SYSTEM_COPY:
                    size = -1       # The error flag stays clear, as in NSIS.
                self.values[args[3][1:]] = str(self.read[a[0]] if a[2] == "CUR" else size)
            elif op == "CutHere":
                raise Cut
            elif op == "FileReadByte":
                byte = next(self.bytes[a[0]], None)
                if self.bad == (a[0], self.read[a[0]]):
                    byte = None
                self.read[a[0]] += byte is not None
                self.values[args[1][1:]] = "" if byte is None else str(byte)
                self.error |= byte is None
            elif op == "FileOpen":
                assert a[1] == "COPY", "Setup reads its own copy"
                self.values[var] = "WININIT"
                self.lines = iter(self.pending[:self.torn])
            elif op == "FileRead":
                self.values[args[1][1:]] = next(self.lines, "")
                self.error |= not self.values[args[1][1:]]
            elif op == "FileClose":
                pass
            elif op == "SetRebootFlag":
                self.reboot = True
            else:
                raise AssertionError(op)
            if jump.startswith("+"):
                at += int(jump) - 1
            elif jump != "0":
                at = labels[jump]
        raise AssertionError(name + " did not return")


def left_off(ran):
    """Whatever a run was cut before, no commit after $Winmm95Kept 2 turns
    anything on, and the kit's new copy leaves no driver that nothing knows
    for the kit's."""
    old = r"SYSTEM\WKWAVOLD.DRV"
    code = Setup().code
    for start, place in (({}, None), ({"Owned": "1"}, b"legacy"), ({"Owned": "1", "Enabled": "1"}, b"older")):
        for name, at in [(name, at) for name in ("Winmm95Refresh", "Winmm95TurnOn", "Winmm95Install", "Winmm95Commit")
                         for at in range(len(code[name]))]:
            setup = Setup()
            setup.registry = start.copy()
            if place:
                setup.files.add(SYSTEM_COPY)
                setup.place = place
            setup.kit = b"older"
            setup.code[name] = code[name][:at] + ["CutHere"] + code[name][at:]
            try:
                setup.run("Winmm95Refresh")
                ran(setup, "1")
                setup.run("Winmm95Commit")
            except Cut:
                pass
            setup.code.update(code)
            step = name, at, start
            on = setup.registry.get("Enabled")
            before = setup.registry.copy()
            setup.values = {k: v for k, v in setup.values.items() if not k.startswith("Winmm95")}
            setup.values.update(Winmm95Asked="0", Winmm95Kept="2")
            setup.error = False
            setup.run("Winmm95Commit")
            assert not setup.error and setup.registry == before, step
            setup.run("Winmm95Refresh")
            assert not setup.error and setup.registry.get("Enabled") == on, step
            assert "Staged" not in setup.registry and "Backup" not in setup.registry and old not in setup.files, step
            assert SYSTEM_COPY in setup.files or not start, step
            setup.kit = b"kit's"
            registry, files, stands = setup.registry.copy(), setup.files.copy(), setup.place
            # Uninstall then takes the driver, and so the switch replaces it.
            setup.run("un.Winmm95Remove")
            assert not setup.error and SYSTEM_COPY not in setup.files, step
            setup.registry, setup.files, setup.place = registry, files, stands
            ran(setup, "1")
            setup.run("Winmm95Commit")
            assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}, step
            assert setup.place == b"kit's" and SYSTEM_COPY in setup.files and old not in setup.files, step
    # Another's file at the place a cut run staged stays, and one that cannot
    # be taken back is an error, on which the kit's copy stays too.
    for place, locked, registry in ((b"other", False, {"Staged": "1"}), (b"kit's", True, {"Staged": "1"})):
        setup = Setup()
        setup.registry = registry.copy()
        setup.files.add(SYSTEM_COPY)
        setup.place, setup.locked = place, locked
        setup.run("Winmm95Refresh")
        assert setup.error == locked and setup.registry == registry and SYSTEM_COPY in setup.files
    # So is a driver that is on and that nobody may read now.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1"}
    setup.files.add(SYSTEM_COPY)
    setup.shut = True
    setup.run("Winmm95Refresh")
    assert setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
    setup.shut = False
    setup.bad = SYSTEM_COPY, 2
    setup.run("Winmm95Refresh")
    assert setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
    # The kit's copy an upgrade had moved aside when it was cut still tells
    # whose the system's is, and removal runs from it.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1"}
    setup.files = {SYSTEM_COPY, "KIT\\AUDIO\\WDMWAV16.O15"}
    setup.run("Winmm95Refresh")
    assert not setup.error and setup.registry["Refresh"] == "1" and "KIT\\AUDIO\\" + DRIVER in setup.files
    # Also when an earlier upgrade had left the system's older than the kit's:
    # the presentation is asked to go, once, by the kit's copy.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1", "Refresh": "1"}
    setup.keys[setup.constants["WINMM95_PRESENTATIONS"]] = {"0001": r"WDMKIT\WINMM\00000001"}
    setup.files = {SYSTEM_COPY, "KIT\\AUDIO\\WDMWAV16.O15"}
    setup.place = b"older"
    setup.run("un.Winmm95Retire")
    assert setup.helpers == ["KIT\\AUDIO\\" + DRIVER], setup.helpers
    # So is the driver a commit replaced, while Windows still has it loaded.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1", "Backup": "1"}
    setup.files |= {SYSTEM_COPY, old}
    setup.locked = True
    setup.run("Winmm95Refresh")
    assert setup.error and setup.registry == {"Owned": "1", "Enabled": "1", "Backup": "1"}


def switches():
    """The command line: whole words only, off before on."""
    for line, want in (
            ("", "0"), ("/S", "0"), ("/SOUND95=off", "2"), ("/S /sound95=ON", "1"), ("/S\t/SOUND95=0", "2"),
            ('"/SOUND95=on"', "1"), ("/Winmm95Test", "1"), ("/Winmm95Test=0 /S", "2"),
            ("/SOUND95=on /SOUND95=off", "2"), ("/SOUND95=off /SOUND95=on", "2"),
            ('/OTHER="/Winmm95Test"', "3"), ('/OTHER=x\\" /Winmm95Test=2', "3"), ('/S "/Winmm95Test', "3"), ('/OTHER="a /SOUND95=on b"', "3"), ('/OTHER=x\\" /SOUND95=off', "3"),
            ("/SOUND95", "3"), ('/OTHER="a\\"b" /SOUND95=off', "3"), ("/SOUND95=off /SOUND95=x", "2"),
            ('/S /SOUND"95=off /OTHER=x', "3"), ('/S "/SOUND95=off', "3"), ('/OTHER="x\\" /SOUND95=off y\\" z"', "3"),
            ('/D="C:\\W\\" /S', "0"), ('/S "x', "0"), ("/Winmm95Testing", "3"), ("/Winmm95Test=2 /S", "3"),
            ("/Winmm95Test=2 /SOUND95=off", "2"), ("/SOUND95=off /Winmm95Test=2", "2"),
            ("/SOUND95=offf", "3"), ("/SOUND95=off /Winmm95Test", "2")):
        for prefix in ("", "un."):
            setup = Setup()
            setup.line = line
            setup.run(prefix + "Winmm95Switch")
            if prefix and line == "/Winmm95Test":
                want = "2"
            assert setup.values["4"] == want and not setup.error, (line, setup.values["4"])


def refusals():
    """UNINST with /SOUND95 removes nothing but the sound driver, on 95 alone."""
    text = "Invalid or unavailable reported level or Setup switch."
    for system in ("WIN95", "WIN95R2", "WIN98", "WIN98SE", "WINME", "NT4", "WIN2000", "WINXP", "WIN2003", "WINVISTA", ""):
        for line, value in (("/S", "none"), ("", "none"), ("/S /SOUND95=off", "off"), ("/SOUND95=0", "off"),
                            ("/Winmm95Test /S", "off"), ("/SOUND95=on /S", "wrong"), ("/S /SOUND95", "wrong"),
                            ("/SOUND95=no", "wrong"), ("/Winmm95Test=2", "wrong"), ('/OTHER=x\\" /Winmm95Test=2', "wrong"), ("/REMOVE-KMDF /SOUND95=off", "off"),
                            ('/S "/SOUND95=off', "wrong"), ("/SOUND95=off _?=C:\\WINDOWS\\WINWDM", "off")):
            setup = Setup()
            setup.line, setup.values["LevelSystem"] = line, system
            setup.aborted = False
            setup.run("un.Winmm95Refuse")
            want = value == "wrong" or (value == "off" and not system.startswith("WIN95"))
            assert setup.aborted == want, (system, line)
            if want:
                assert (setup.level, setup.told, setup.pushed) == ("2", (text, ["/SD", "IDOK"]), text), (system, line)


def order_faults(desktop, gui):
    """Where an uninstaller could touch the kit before it reads the switch."""
    faults = []
    init = desktop.partition("Function un.onInit\n")[2].partition("FunctionEnd")[0]
    if not init.startswith('  !insertmacro LockKit "un."\n  Call un.ReadLevelSystem\n  Call un.Winmm95Refuse\n'):
        faults.append("un.onInit")
    section = desktop.partition('Section "Uninstall"\n')[2]
    code = [line.strip() for line in section.split("\n") if line.strip() and not line.strip().startswith(";")]
    if code[:15] != ['${If} $LevelSystem == "WIN95"', '${OrIf} $LevelSystem == "WIN95R2"', "Call un.Winmm95Switch",
                     "StrCmp $4 0 winmm_remove_kit", "StrCmp $4 2 0 keep", "Call un.Winmm95TurnedOff", "IfErrors keep",
                     "Call un.Winmm95Retire", "IfErrors keep", "Call un.Winmm95RemoveMedia", "IfErrors keep",
                     "Call un.Winmm95Remove", "IfErrors keep", "Return", "winmm_remove_kit:"]:
        faults.append("the uninstall section")
    main = gui.partition("int PASCAL WinMain(")[2].partition("WkRemoveLauncher(h,cmd)")[0]
    if not re.search(r"#ifdef WK_REMOVE\n    if \(cmd && WkRemoveRefused\(cmd\)\) \{\n[^\n]*\n        return 2;\n    \}\n    result=$", main):
        faults.append("the wizard's UNINST.EXE")
    return faults


def orders():
    desktop = (SRC / "installer/desktop.nsi").read_text()
    gui = (SRC / "gui/gui.c").read_text()
    assert order_faults(desktop, gui) == []
    legacy = "    Call un.KmdfLegacyFirst\n"
    start = 'Section "Uninstall"\n'
    for old, new, fault in (
            ("  Call un.Winmm95Refuse\n", "", "un.onInit"),
            (start, start + legacy, "the uninstall section"),
            (start, start + "  Goto log_retire\n", "the uninstall section"),
            ("    StrCmp $4 2 0 keep\n", "    StrCmp $4 2 0 winmm_remove_kit\n", "the uninstall section"),
            ("    IfErrors keep\n    Return\n    winmm_remove_kit:", "    IfErrors keep\n    winmm_remove_kit:", "the uninstall section")):
        assert desktop.count(old) == 1, old
        assert order_faults(desktop.replace(old, new), gui) == [fault], old
    refuse = gui[gui.index("    if (cmd && WkRemoveRefused(cmd)) {\n"):gui.index("    result=WkRemoveLauncher(h,cmd);\n")]
    for new in ("", refuse.replace("        return 2;\n", "")):
        assert order_faults(desktop, gui.replace(refuse, new)) == ["the wizard's UNINST.EXE"]


def audio_presented(source):
    """Whether Setup's audio page is shown, by /SOUND95 and what the last run left."""
    body = re.search(r"^Function AudioPresented95\n(.*?)^FunctionEnd$", source, re.M | re.S)[1]
    shown = []
    for line, registry in (("", {}), ("", {"Owned": "1"}), ("", {"Enabled": "0"}), ("", {"Owned": "1", "Enabled": "1"}),
                           ("", {"Owned": "1", "Enabled": "0"}),     # a disable that did not finish
                           ("/SOUND95=on", {"Owned": "1", "Enabled": "0"}), ("/SOUND95=off", {"Owned": "1", "Enabled": "1"})):
        setup = Setup()
        setup.code["AudioPresented95"] = [
            text for text in (line.split(";", 1)[0].strip() for line in body.splitlines()) if not text.startswith(("Push ", "Pop "))]
        setup.line, setup.registry = line, dict(registry)
        setup.run("AudioPresented95")
        shown.append(setup.values["0"])
    return "".join(shown)


def audio_page():
    source = (SRC / "installer/setup_audio.nsh").read_text()
    assert audio_presented(source) == "1101010", audio_presented(source)
    choice = '''  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"\n  StrCmp $0 0 no\n'''
    owned = '''  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"\n  StrCmp $0 1 yes\n'''
    assert source.count(choice + owned) == 1
    assert audio_presented(source.replace(choice + owned, owned + choice)) == "1101110"


def cut_runs():
    """A turning on that is cut before every step, from nothing, from a legacy
    copy and from an earlier kit's driver that is on."""
    code = Setup().code
    for start, place in (({}, None), ({"Owned": "1"}, b"legacy"), ({"Owned": "1", "Enabled": "1"}, b"older")):
        for name, at in [(name, at) for name in ("Winmm95Refresh", "Winmm95TurnOn", "Winmm95Install", "Winmm95Commit")
                         for at in range(len(code[name]) + (name == "Winmm95Commit"))]:
            setup = Setup()
            setup.registry = start.copy()
            if place:
                setup.files.add(SYSTEM_COPY)
                setup.place = place
            if "Enabled" in start:
                setup.kit = b"older"
                setup.placed = {"Placed": "30000000:1:5"}
            setup.code[name] = code[name][:at] + ["CutHere"] + code[name][at:]
            try:
                setup.values["Winmm95Asked"] = "0"
                setup.run("Winmm95Refresh")
                setup.kit = b"kit's"
                setup.run("Winmm95TurnOn")
                assert not setup.error
                setup.run("Winmm95Commit")
            except Cut:
                pass
            setup.code.update(code)
            setup.values = {k: v for k, v in setup.values.items() if not k.startswith("Winmm95")}
            setup.error = False
            yield setup, (name, at, start)


def turned_off(ran):
    """/SOUND95=off after a run cut anywhere, and others' drivers."""
    old = r"SYSTEM\WKWAVOLD.DRV"
    for setup, step in cut_runs():
        setup.run("Winmm95TurnOff")
        assert not setup.error and setup.registry == {"Enabled": "0"} and not setup.placed, (step, setup.registry)
        assert SYSTEM_COPY not in setup.files and old not in setup.files, step
        # A later Setup keeps it off; the switch turns it on.
        setup.run("Winmm95Refresh")
        setup.kit = b"kit's"
        ran(setup)
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == {"Enabled": "0"} and SYSTEM_COPY not in setup.files, step
        ran(setup, "1")
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and setup.placed, step
    # Ordinary Setup ends what a cut run began.
    for setup, step in cut_runs():
        setup.run("Winmm95Refresh")
        setup.kit = b"kit's"
        ran(setup)
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}, (step, setup.registry)
        assert setup.place == b"kit's" and SYSTEM_COPY in setup.files and old not in setup.files, step
    # Another product's driver at the place since: neither removal nor a later
    # Setup touches it. A kit up to 1.6 did not note its file, so its is taken.
    for first in ("un.Winmm95Remove", "Winmm95Refresh"):
        for setup, step in cut_runs():
            if step[2] == {"Owned": "1"} and not setup.placed:
                continue
            setup.files.add(SYSTEM_COPY)
            setup.place, setup.stamp = b"other", ("30000009", "9")
            setup.run(first)
            if first == "Winmm95Refresh":
                setup.kit = b"kit's"
                ran(setup)
                setup.run("Winmm95Commit")
                setup.run("un.Winmm95Remove")
            assert SYSTEM_COPY in setup.files and setup.place == b"other", (first, step)
    # Nor after a failure: an upgrade whose copy failed put the old driver back
    # and notes it, and a mark that would not go keeps its note.
    setup = Setup()
    setup.registry, setup.placed = {"Owned": "1", "Enabled": "1"}, {"Placed": "30000000:1:5"}
    setup.files.add(SYSTEM_COPY)
    setup.place = setup.kit = b"older"
    setup.run("Winmm95Refresh")
    setup.kit = b"kit's"
    setup.fail = "CopyFiles"
    ran(setup)
    assert not setup.error and setup.placed == {"Placed": "30000000:1:5"} and setup.registry["Enabled"] == "1"
    setup.fail = None
    setup.place, setup.stamp = b"other", ("30000009", "9")
    setup.fail = "Delete Owned"
    setup.run("un.Winmm95Remove")
    assert setup.error and setup.placed and SYSTEM_COPY in setup.files
    setup.fail = None
    setup.run("un.Winmm95Remove")
    assert not setup.error and not setup.registry and not setup.placed
    assert SYSTEM_COPY in setup.files and setup.place == b"other"
    # A note that cannot be read is not a missing one.
    for run in ("un.Winmm95Remove", "Winmm95TurnOff"):
        setup = Setup()
        setup.registry, setup.placed = {"Owned": "1", "Enabled": "1"}, {"Placed": "30000000:1:5"}
        setup.files.add(SYSTEM_COPY)
        setup.place, setup.stamp = b"other", ("30000009", "9")
        setup.fail = "Read Placed"
        setup.run(run)
        assert setup.error and SYSTEM_COPY in setup.files and setup.place == b"other", run
    # A copy put back whose time cannot be read keeps the note it had.
    setup = Setup()
    setup.registry, setup.placed = {"Owned": "1"}, {"Placed": "30000000:1:5"}
    setup.files.add(SYSTEM_COPY)
    setup.values.update({"Winmm95Backup": "0", "Winmm95Made": "1", "Winmm95Staged": "0", "Winmm95Copied": "0"})
    setup.fail = "GetFileTime"
    setup.run("Winmm95Rollback")
    assert setup.placed == {"Placed": "30000000:1:5"}, setup.placed
    # A size that cannot be read notes and names nothing, also at one time.
    setup = Setup()
    setup.registry, setup.placed = {"Owned": "1", "Enabled": "1"}, {"Placed": "30000000:1:5"}
    setup.files.add(SYSTEM_COPY)
    setup.place = b"another's"
    setup.fail = "FileSeekEND"
    setup.run("Winmm95Stamp")
    assert setup.error and setup.values["3"] == ""
    setup.run("un.Winmm95Remove")
    assert setup.error and setup.registry["Owned"] == "1" and SYSTEM_COPY in setup.files
    setup.fail = None
    setup.run("un.Winmm95Remove")
    assert not setup.error and not setup.registry and SYSTEM_COPY in setup.files
    # A copy that is gone already leaves nothing to tell.
    for run in ("un.Winmm95Remove", "Winmm95TurnOff"):
        setup = Setup()
        setup.registry, setup.placed = {"Owned": "1", "Enabled": "1"}, {"Placed": "30000000:1:5"}
        setup.run(run)
        assert not setup.error and "Owned" not in setup.registry and not setup.placed, run
    # The kit's own goes once it can be told, also after a cut removal.
    for registry in ({"Owned": "1"}, {"Owned": "1", "Removing": "30000000:1:5"}):
        for kit in (b"kit's", b"newer"):
            for fail in ("FileSeekEND", "GetFileTime", "Read Placed"):
                setup = Setup()
                setup.registry, setup.placed, setup.kit = registry.copy(), {"Placed": "30000000:1:5"}, kit
                setup.files.add(SYSTEM_COPY)
                setup.fail = fail
                setup.run("un.Winmm95Remove")
                assert SYSTEM_COPY not in setup.files or (setup.error and setup.registry["Owned"] == "1"), (registry, kit, fail)
                setup.fail = None
                setup.run("un.Winmm95Remove")
                assert not setup.error and not setup.registry and SYSTEM_COPY not in setup.files, (registry, kit, fail)
    # The commit fails: the kit goes on without the driver, the switch does not,
    # and the next Setup turns it on.
    for fail in ("GetFileTime", "FileSeekEND", "Placed", "Owned", "Enabled"):
        for asked in "01":
            setup = Setup()
            setup.run("Winmm95Refresh")
            ran(setup, asked)
            setup.fail = fail
            setup.run("Winmm95Commit")
            assert setup.error == (asked == "1") and "Enabled" not in setup.registry, (fail, asked)
            assert setup.values.get("Declined", "0") == ("0" if asked == "1" else "1")
            setup.fail = None
            setup.run("Winmm95Refresh")
            assert not setup.error and not setup.registry and SYSTEM_COPY not in setup.files
            ran(setup)
            setup.run("Winmm95Commit")
            assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
    # The record of the choice cannot be written: an error, and nothing done.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1"}
    setup.files.add(SYSTEM_COPY)
    setup.fail = "Enabled"
    setup.run("Winmm95TurnOff")
    assert setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and SYSTEM_COPY in setup.files
    # It cannot be removed now: off all the same.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1"}
    setup.keys[setup.constants["WINMM95_PRESENTATIONS"]] = {"0001": r"WDMKIT\WINMM\00000001"}
    setup.files.add(SYSTEM_COPY)
    setup.run("Winmm95TurnOff")
    assert setup.error and setup.registry == {"Owned": "1", "Enabled": "0"} and setup.values["Winmm95Kept"] == "2"
    # A copy that fails leaves no mark for an empty place.
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1"}
    setup.fail = "CopyFiles"
    ran(setup)
    assert not setup.error and not setup.registry
    # The legacy node goes by the kit's copy that a cut upgrade had moved aside.
    setup = Setup()
    setup.media()
    setup.files.discard("KIT\\AUDIO\\" + DRIVER)
    setup.files.add("KIT\\AUDIO\\WDMWAV16.O15")
    setup.place = b"older"
    setup.run("un.Winmm95RemoveMedia")
    assert not setup.error and not setup.devnode and setup.helpers == ["KIT\\AUDIO\\" + DRIVER]


def staged_names_are_alone(winmm95):
    """No other step of Setup makes, moves or deletes a file of a name the
    queued driver is staged by: its stages for a payload are <stem>.N16 and
    <stem>.O15, and every other name is written out."""
    ours = {name.upper() for name in re.findall(r'^!define WINMM95_(?:NEW|PART) "AUDIO\\([^"]+)"', winmm95, re.M)}
    assert len(ours) == 2, ours
    sources = [path.read_text(encoding="ascii", errors="replace")
               for pattern in ("*.nsh", "*.nsi") for path in sorted((SRC / "installer").glob(pattern))
               if path.name != "winmm95.nsh"]
    # winmm95.nsh's own lines of the two names: the defines and the WININIT.INI
    # value, "$1" being the kit's AUDIO folder.
    sources.append("\n".join(line for line in winmm95.splitlines()
                             if not line.startswith("!define WINMM95_") and '"$1\\' not in line))
    used = set()
    for text in sources:
        stems = re.findall(r'!insertmacro (?:UpgradePayload|QueueDriver) "[^"]*" "[^"]*" (\w+)', text)
        stems += re.findall(r'!insertmacro RemoveUpgradePair "[^"]*" "[^"]*?\\?(\w+)"', text)
        used |= {stem.upper() + extension for stem in stems for extension in (".N16", ".O15")}
        used |= {name.upper() for name in re.findall(r"[\w$}{]+\.\w{1,3}\b", text)}
    assert "WDMWAV16.N16" in used, "the AUDIO copy's own stage is not seen"
    assert not ours & used, ours & used


def upgraded(ran):
    """An upgrade's step before the VxD is switched: the kit's driver that is on
    stays on and is not moved, a differing one is staged in the kit's folder and
    queued for the next start; anything else is retired. Sound works where the
    driver that a start leaves is the one of the VxD it loads."""
    staged = "KIT\\AUDIO\\WDMWAVQ.NXT"

    def earlier(place=b"older", **registry):
        setup = Setup()
        setup.registry = {"Owned": "1", "Enabled": "1", **registry}
        setup.files.add(SYSTEM_COPY)
        setup.place = setup.kit = place
        setup.vxd = place
        return setup

    def withdraw(setup):
        setup.error = False
        setup.run("Winmm95Withdraw")
        return setup.error

    def upgrade(setup):
        """Setup's order: the withdrawal, then, without an error, the switch."""
        failed = withdraw(setup)
        assert setup.values["Winmm95Stays"] == "1" and setup.values["Winmm95WasOn"] == "0"
        assert setup.registry["Enabled"] == "1" and not setup.helpers and not setup.retire_requested
        assert SYSTEM_COPY in setup.files
        setup.error = False
        setup.run("Winmm95Paired")
        assert not setup.error
        if not failed:
            setup.vxd = setup.new
        return failed

    def on_disk(setup):
        return {**setup.queued, **setup.unflushed}      # what the next start carries out

    def booted(setup):
        if on_disk(setup).get(SYSTEM_COPY) == staged and staged in setup.files:
            assert setup.staged in (b"kit's", b"later")     # never a part
            return setup.staged
        return setup.place

    def restart(setup):
        assert not setup.dirty      # every change was written out
        setup.place = booted(setup)
        if on_disk(setup).get(SYSTEM_COPY) == staged:
            setup.queued.pop(SYSTEM_COPY, None)
            setup.unflushed.pop(SYSTEM_COPY, None)
            setup.files.discard(staged)
            setup.staged = None
            setup.stamp = "35000000", "7"

    def works(setup):
        return booted(setup) == setup.vxd
    # A driver that differs (1.4 to 1.6), loaded: staged in the kit's folder,
    # queued, on throughout.
    setup = earlier()
    setup.locked = True
    assert not upgrade(setup)
    assert setup.reboot and setup.place == b"older" and works(setup)
    assert not [name for name in setup.files if name.startswith("SYSTEM") and name != SYSTEM_COPY]
    # Again before the restart: the staged file is not written over.
    setup.fail = "CopyFiles"
    assert not upgrade(setup) and works(setup)
    # The same bytes (1.7): nothing to move or queue.
    setup = earlier(b"kit's")
    setup.locked = True
    assert not upgrade(setup) and not setup.queued and setup.staged is None and not setup.reboot and works(setup)
    # Staging or queueing fails: an error before the switch, the earlier sound
    # whole, and the next run does it.
    for fault in ("CopyFiles", "short", "Rename", "form"):
        setup = earlier()
        setup.fail = fault
        assert upgrade(setup) and not on_disk(setup) and works(setup) and setup.place == b"older", fault
        assert not setup.dirty, fault
        setup.fail = None
        assert not upgrade(setup) and works(setup), fault
    # Cut before any step, the switch included: after the restart sound works,
    # or a run of Setup, then a restart, brings it back.
    code = Setup().code
    for name in ("Winmm95Withdraw", "Winmm95Replace"):
        for at in range(len(code[name]) + 1):
            setup = earlier()
            setup.code[name] = code[name][:at] + ["CutHere"] + code[name][at:]
            try:
                setup.run("Winmm95Withdraw")
                if name == "Winmm95Withdraw":
                    raise Cut       # after the withdrawal, before the switch
            except Cut:
                pass
            setup.code.update(code)
            assert setup.registry["Enabled"] == "1"
            restart(setup)
            if not works(setup):
                assert setup.place == b"kit's" and setup.vxd == b"older"
                setup.kit = b"older"
                assert not upgrade(setup)
                restart(setup)
            assert works(setup) and setup.registry["Enabled"] == "1", (name, at)
    setup = earlier()
    assert not upgrade(setup)       # cut after the switch
    restart(setup)
    assert works(setup) and setup.place == b"kit's"
    # A cached change that another step left pending does not take the queued
    # line with it: the cache is written out before NSIS writes the file.
    setup = earlier()
    setup.dirty = True
    assert not upgrade(setup) and works(setup)
    restart(setup)
    assert works(setup) and setup.place == b"kit's"
    # Two upgrades before one restart: the second one's driver; where the second
    # fails, the first one's, whole.
    for fault in (None, "CopyFiles", "short"):
        setup = earlier()
        assert not upgrade(setup)
        setup.new = b"later"
        setup.fail = fault
        assert upgrade(setup) == (fault is not None)
        restart(setup)
        assert works(setup) and setup.place == (b"kit's" if fault else b"later"), fault
    # A later run before the restart, asked for sound or not, takes the queued
    # file's driver for what is there.
    for asked in "01":
        setup = earlier()
        assert not upgrade(setup)
        ran(setup, asked)
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and works(setup)
    # A third kit whose driver is the loaded one's, before the restart: what the
    # second queued is taken back.
    setup = earlier()
    assert not upgrade(setup)
    setup.new = b"older"
    assert not upgrade(setup) and not setup.queued and staged not in setup.files
    restart(setup)
    assert works(setup) and setup.place == b"older"
    # An error flag left by an earlier step is none of the withdrawal's, and
    # none is left for the caller of a turning on that ends well.
    for place in (b"older", b"kit's"):
        setup = earlier(place)
        setup.error = True
        setup.run("Winmm95Withdraw")
        assert not setup.error
    for registry, place, queue in (({"Owned": "1", "Enabled": "1"}, b"older", True),
                                   ({"Owned": "1", "Enabled": "1"}, b"kit's", False),
                                   ({"Owned": "1", "Enabled": "1", "Refresh": "1"}, b"older", False),
                                   ({"Owned": "1"}, b"kit's", False), ({}, b"kit's", False)):
        setup = earlier(place)
        setup.registry = dict(registry)
        if queue:
            assert not upgrade(setup)
        setup.kit = b"kit's"
        setup.values.update({"Winmm95Asked": "0", "Winmm95Kept": "0"})
        setup.error = True
        setup.run("Winmm95TurnOn")
        assert not setup.error, (registry, place, queue)
    # A line the file alone holds, as NSIS wrote it: each reader flushes first.
    for name in ("Winmm95Unqueue", "Winmm95TurnOn"):
        setup = earlier()
        assert not upgrade(setup)
        setup.unflushed[SYSTEM_COPY] = setup.queued.pop(SYSTEM_COPY)
        setup.kit = b"kit's"
        setup.values.update({"Winmm95Asked": "0", "Winmm95Kept": "0"})
        setup.error = False
        setup.run(name)
        assert not setup.error and not setup.dirty, name
        if name == "Winmm95Unqueue":
            assert not on_disk(setup) and staged not in setup.files
        else:
            # Seen as queued: the driver in place is left for the next start.
            assert setup.values["Winmm95Kept"] == "0" and on_disk(setup) == {SYSTEM_COPY: staged}
            assert staged in setup.files and setup.place == b"older" and works(setup)
    staged_names_are_alone((SRC / "installer/winmm95.nsh").read_text())
    # Removing the driver takes the line back first, or removes nothing.
    setup = earlier()
    assert not upgrade(setup)
    setup.fail = "DeleteINIStr"
    setup.error = False
    setup.run("Winmm95Remove")
    assert setup.error and SYSTEM_COPY in setup.files and setup.queued
    setup.fail = None
    setup.error = False
    setup.run("Winmm95Remove")
    assert not setup.error and not setup.queued and staged not in setup.files and SYSTEM_COPY not in setup.files
    # Where the driver cannot be turned off the line stays: on, with the new
    # driver to come.
    setup = earlier()
    assert not upgrade(setup)
    setup.kit = b"kit's"
    setup.fail = "Delete Enabled"
    setup.error = False
    setup.run("Winmm95Retire")
    assert setup.error and setup.registry["Enabled"] == "1" and works(setup) and setup.queued
    # A retirement that fails later, a stream open, has taken the line back.
    setup = earlier()
    assert not upgrade(setup)
    setup.kit = b"kit's"
    setup.keys[setup.constants["WINMM95_PRESENTATIONS"]] = {"0001": "WDMKIT\\WINMM\\00000001"}
    setup.error = False
    setup.run("Winmm95Retire")
    assert setup.error and not setup.queued and staged not in setup.files and SYSTEM_COPY in setup.files
    # Another program's line for the driver, and its files of any name beside
    # it: neither queued over nor taken away.
    other = {SYSTEM_COPY: "SYSTEM\\WDMWAVQ.NXT"}
    beside = {"SYSTEM\\WDMWAVQ.NXT", "SYSTEM\\WDMWAV16.N16"}
    setup = earlier()
    setup.queued = dict(other)
    setup.files |= beside
    assert upgrade(setup) and setup.queued == other and beside <= setup.files
    for name in ("Winmm95Unqueue", "Winmm95Remove"):
        setup = earlier()
        setup.queued = dict(other)
        setup.files |= beside
        setup.error = False
        setup.run(name)
        assert not setup.error and setup.queued == other and beside <= setup.files, name
    # Nothing recorded, of this kit's or an earlier build's, makes a file of
    # those names in the system's folder the kit's: after the start too.
    for mark in ({}, {"Queued": "35000000:7:5"}):
        setup = earlier()
        assert not upgrade(setup)
        restart(setup)
        setup.registry.update(mark)
        setup.files |= beside
        setup.error = False
        setup.run("Winmm95Unqueue")
        assert not setup.error and beside <= setup.files, mark
    # The note names the earlier file, the next one is queued and the run
    # before the restart removes the kit: the line goes, and nothing that 1.7's
    # rule would keep is deleted. A spare file may stay.
    setup = earlier()
    setup.placed["Placed"] = "30000000:1:5"
    assert not upgrade(setup)
    restart(setup)
    setup.place, setup.stamp, setup.kit = b"other", ("50000000", "1"), b"kit's"
    setup.error = False
    setup.run("Winmm95Remove")
    assert not setup.error and SYSTEM_COPY in setup.files and setup.place == b"other" and not setup.queued
    # Another's file in the driver's place: retired as before.
    setup = earlier()
    setup.placed["Placed"] = "1:1:1"
    setup.place = b"other"
    setup.run("Winmm95Withdraw")
    assert setup.values["Winmm95Stays"] == "0" and "Enabled" not in setup.registry and setup.place == b"other"
    ran(setup)
    setup.run("Winmm95Paired")
    assert not setup.error and setup.values["Winmm95Kept"] == "1" and setup.place == b"other"
    # A driver that did not stay on: only one Setup declined to replace is
    # looked at, and an earlier one still there is an error.
    for kept in "01":
        setup = earlier()
        setup.values["Winmm95Kept"] = kept
        setup.run("Winmm95Paired")
        assert setup.error == (kept == "1")
    # And with a stream of it open: on, an error.
    setup = earlier()
    setup.placed["Placed"] = "1:1:1"
    setup.place = b"other"
    setup.keys[setup.constants["WINMM95_PRESENTATIONS"]] = {"0001": "WDMKIT\\WINMM\\00000001"}
    setup.run("Winmm95Withdraw")
    assert setup.error and setup.registry["Enabled"] == "1" and setup.values["Winmm95WasOn"] == "0"
    # Off, by choice or never turned on: left to Winmm95TurnOn. The mark that
    # would turn an earlier driver on again goes first, or nothing is withdrawn.
    for registry in ({}, {"Enabled": "0"}, {"Owned": "1", "Refresh": "1"}):
        setup = Setup()
        setup.registry = registry.copy()
        setup.run("Winmm95Withdraw")
        registry.pop("Refresh", None)
        assert not setup.error and setup.registry == registry and setup.values["Winmm95Stays"] == "0"
    setup = Setup()
    setup.registry = {"Owned": "1", "Refresh": "1"}
    setup.fail = "Delete Refresh"
    setup.run("Winmm95Withdraw")
    assert setup.error and setup.registry == {"Owned": "1", "Refresh": "1"}
    # As the 1.7 upgrade that failed left it, after its restart: on again.
    for place in (b"kit's", b"older"):
        setup = earlier(place)
        del setup.registry["Enabled"]
        setup.kit = b"kit's"
        ran(setup)
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and setup.place == b"kit's"
    desktop = (SRC / "installer/desktop.nsi").read_text()
    staging = desktop.index('ClearErrors\n      File "/oname=$PLUGINSDIR\\WDMWAV16.DRV" "../build/WIN95/WDMWAV16.DRV"\n      IfErrors maintenance_failed\n      Call Winmm95Withdraw\n')
    assert staging < desktop.index("Call Upgrade95Vxd")
    assert ('        ${If} $Winmm95Stays == 1\n        ${AndIf} $0 == $Upgrade95Active\n'
            '          Call Winmm95Unqueue\n') in desktop
    # An upgrade is of the kit in Windows' own folder: one volume with SYSTEM.
    assert 'StrCmp $1 "$WINDIR\\WINWDM" 0 refuse\n  StrCpy $UpgradeFrom $0\n' in desktop


def turned_on():
    """Winmm95TurnOn: ordinary Setup's choice, /Winmm95Test and failures."""
    def ran(setup, asked="0"):
        setup.values = {k: v for k, v in setup.values.items() if not k.startswith("Winmm95")}
        setup.values["Winmm95Asked"] = asked
        setup.error = setup.reboot = False
        setup.run("Winmm95TurnOn")
        return setup
    # A first installation, and an earlier kit that only staged the driver.
    setup = ran(Setup())
    assert not setup.error and setup.values["Winmm95Kept"] == "0" and setup.registry == {"Staged": "1"}
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and setup.reboot
    assert setup.profile == setup.native
    # On already: nothing written, with the switch too.
    for asked in "01":
        ran(setup, asked)
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and not setup.reboot
    # On, with its driver missing or cut: put back.
    for place in (None, b"kit"):
        setup = Setup()
        setup.registry = {"Owned": "1", "Enabled": "1"}
        if place:
            setup.files.add(SYSTEM_COPY)
            setup.place = place
        ran(setup)
        assert not setup.error and setup.registry["Staged"] == "1" and "Enabled" not in setup.registry
        setup.place = b"kit's"
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
        assert SYSTEM_COPY in setup.files and r"SYSTEM\WKWAVOLD.DRV" not in setup.files
    # Turned off by the user: off after an upgrade, on again by the switch.
    setup.run("un.Winmm95TurnedOff")
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "0"}
    # A run cut here has kept the choice.
    ran(setup)
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "0"}
    setup.run("un.Winmm95Remove")
    assert not setup.error and setup.registry == {"Enabled": "0"} and SYSTEM_COPY not in setup.files
    ran(setup)
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Enabled": "0"} and SYSTEM_COPY not in setup.files
    ran(setup, "1")
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and SYSTEM_COPY in setup.files
    # The switch's run cut between its mark and its copy: the choice is gone
    # and the next Setup ends the run.
    setup = Setup()
    setup.registry = {"Enabled": "0"}
    setup.fail = "Staged"
    ran(setup, "1")
    assert setup.error and not setup.registry
    setup = Setup()
    setup.registry = {"Staged": "1"}
    ran(setup)
    assert not setup.error and SYSTEM_COPY in setup.files
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
    # Turned off after a cut run: neither placed nor published, and removed.
    setup = Setup()
    setup.registry = {"Enabled": "0", "Staged": "1"}
    setup.files.add(SYSTEM_COPY)
    ran(setup)
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Enabled": "0", "Staged": "1"}
    setup.run("un.Winmm95Remove")
    assert not setup.error and setup.registry == {"Enabled": "0"} and SYSTEM_COPY not in setup.files
    # Another installer's file where a cut run had yet to copy, or in place of
    # a cut upgrade's: left alone, with what the kit keeps beside it.
    for registry, extra in (({"Staged": "1"}, set()), ({"Owned": "1", "Backup": "1"}, {r"SYSTEM\WKWAVOLD.DRV"})):
        setup = Setup()
        setup.registry = registry.copy()
        setup.files |= {SYSTEM_COPY} | extra
        setup.place = b"other"
        files = set(setup.files)
        ran(setup)
        assert not setup.error and setup.values["Winmm95Kept"] == "1" and setup.files == files
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == registry and setup.files == files
        setup.place = b"kit's" if extra else b"kit"
        ran(setup)
        assert not setup.error and setup.values["Winmm95Kept"] == "0" and setup.registry["Staged"] == "1"
    # A deletion the restart has done: another installer's file at the place
    # is left, and the kit's own, queued by no one, goes.
    for registry, extra, place, left in (
            ({"Owned": "1", "Pending": SYSTEM_COPY}, {"WINDOWS\\WININIT.INI"}, b"other", True),
            ({"Owned": "1", "Pending": SYSTEM_COPY}, {"WINDOWS\\WININIT.INI"}, b"", True),
            ({"Owned": "1", "Pending": SYSTEM_COPY}, {"WINDOWS\\WININIT.INI"}, b"kit's", False),
            # The same for a cut copy, which its mark names.
            ({"Staged": "1", "Pending": SYSTEM_COPY}, {"WINDOWS\\WININIT.INI"}, b"ki", False),
            ({"Owned": "1", "Pending": SYSTEM_COPY}, {"WINDOWS\\WININIT.INI"}, b"ki", True),
            ({"Staged": "1", "Pending": SYSTEM_COPY}, {"WINDOWS\\WININIT.INI"}, b"other", True),
            # A cut run's place, where the kit's copy may be cut as well.
            ({"Staged": "1"}, set(), b"other", True),
            ({"Staged": "1"}, set(), b"ki", False),
            ({"Owned": "1", "Backup": "1"}, {r"SYSTEM\WKWAVOLD.DRV"}, b"other", True),
            ({"Owned": "1", "Backup": "1"}, {r"SYSTEM\WKWAVOLD.DRV"}, b"", True),
            ({"Owned": "1", "Backup": "1", "Staged": "1"}, {r"SYSTEM\WKWAVOLD.DRV"}, b"kit", False),
            ({"Owned": "1", "Backup": "1"}, {r"SYSTEM\WKWAVOLD.DRV"}, b"kit's", False),
            # A removal cut after it deleted the driver and its backup.
            ({"Backup": "1"}, set(), b"other", True),
            # A verified legacy driver, marked and not yet moved.
            ({"Backup": "1", "MediaClass": r"MEDIA\0003"}, set(), b"older", False),
            # Marked, not yet moved aside: an earlier kit's driver.
            ({"Owned": "1", "Backup": "1"}, set(), b"older", False)):
        setup = Setup()
        setup.registry = registry.copy()
        setup.files |= {SYSTEM_COPY} | extra
        setup.place = place
        setup.run("un.Winmm95Remove")
        assert not setup.error and not setup.registry and (SYSTEM_COPY in setup.files) == left, (registry, place)
        assert r"SYSTEM\WKWAVOLD.DRV" not in setup.files
    # A removal cut before each of its steps, at each state it can start from,
    # and run again: the kit's file goes; one another installer has put in the
    # freed place in between stays, whatever its bytes.
    lines = len(Setup().code["un.Winmm95Remove"])
    for registry, extra, place in (
            ({"Owned": "1"}, set(), b"kit's"), ({"Owned": "1"}, set(), b"older"),
            ({"Staged": "1"}, set(), b"ki"), ({"Backup": "1", "MediaClass": r"MEDIA\0003"}, set(), b"older"),
            ({"Owned": "1", "Backup": "1", "Staged": "1"}, {r"SYSTEM\WKWAVOLD.DRV"}, b"kit")):
        for locked, shut in ((False, False), (True, False), (True, True)):
            for at in range(lines):
                # One nobody can read cannot be told from another's: it stays.
                if shut and "Staged" in registry:
                    continue
                for other in (None, b"other", b"ki", b""):
                    setup = Setup()
                    setup.registry = registry.copy()
                    setup.files |= {SYSTEM_COPY, "WINDOWS\\WININIT.INI"} | extra
                    setup.place = place
                    setup.locked = locked
                    setup.shut = shut
                    whole = setup.code["un.Winmm95Remove"]
                    setup.code["un.Winmm95Remove"] = whole[:at] + ["CutHere"] + whole[at:]
                    try:
                        setup.run("un.Winmm95Remove")
                    except Cut:
                        pass
                    setup.code["un.Winmm95Remove"] = whole
                    # The restart: what is queued goes.
                    setup.locked = setup.shut = setup.error = False
                    if "NUL=" + SYSTEM_COPY + "\r\n" in setup.pending:
                        setup.pending.remove("NUL=" + SYSTEM_COPY + "\r\n")
                        setup.files.discard(SYSTEM_COPY)
                    replaced = other is not None and SYSTEM_COPY not in setup.files
                    if replaced:
                        setup.files.add(SYSTEM_COPY)
                        setup.place = other
                        # The time alone names a file nobody could read.
                        if shut or len(other) == len(place):
                            setup.stamp = "30000001", "9"
                    setup.run("un.Winmm95Remove")
                    assert not setup.error and not setup.registry, (registry, locked, at, other, setup.registry)
                    assert (SYSTEM_COPY in setup.files) == replaced, (registry, locked, at, other)
                    assert r"SYSTEM\WKWAVOLD.DRV" not in setup.files
    # One nobody else may read is still queued for deletion at the restart.
    setup = Setup()
    setup.registry = {"Owned": "1"}
    setup.files |= {SYSTEM_COPY, "WINDOWS\\WININIT.INI"}
    setup.locked = setup.shut = True
    setup.run("un.Winmm95Remove")
    assert not setup.error and setup.reboot and "NUL=" + SYSTEM_COPY + "\r\n" in setup.pending
    # A staged driver queued for deletion, and a reinstallation before the
    # restart: declined, and not published.
    setup = Setup()
    setup.registry = {"Staged": "1", "Pending": SYSTEM_COPY}
    setup.files |= {SYSTEM_COPY, "WINDOWS\\WININIT.INI"}
    setup.pending.append("NUL=" + SYSTEM_COPY + "\r\n")
    ran(setup)
    setup.run("Winmm95Commit")
    assert not setup.error and setup.values["Winmm95Kept"] == "1" and "Enabled" not in setup.registry
    # Nor is a cut copy, whoever asks for the commit.
    setup = Setup()
    setup.registry = {"Staged": "1"}
    setup.files.add(SYSTEM_COPY)
    setup.place = b"ki"
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Staged": "1"}
    # A reinstallation over a cut removal is the kit's again.
    setup = Setup()
    setup.registry = {"Owned": "1", "Removing": "30000000:1:5"}
    ran(setup)
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
    # So is an earlier kit's driver the removal had yet to delete.
    setup = Setup()
    setup.registry = {"Owned": "1", "Removing": "30000000:1:5"}
    setup.files.add(SYSTEM_COPY)
    setup.place = b"older"
    ran(setup)
    assert not setup.error and setup.values["Winmm95Kept"] == "0"
    # A failed one leaves no mark that would take a later file for the kit's.
    setup = Setup()
    setup.registry = {"Owned": "1", "MediaClass": r"MEDIA\0003", "Removing": "30000000:1:5"}
    setup.fail = "CopyFiles"
    ran(setup)
    assert not setup.error and not setup.registry
    # Where that file is still there it is the kit's, and put back with its mark.
    setup = Setup()
    setup.registry = {"Owned": "1", "Removing": "30000000:1:5"}
    setup.files.add(SYSTEM_COPY)
    setup.fail = "CopyFiles"
    ran(setup)
    assert not setup.error and setup.registry == {"Owned": "1"} and SYSTEM_COPY in setup.files
    # Another file in the place of a driver that is on: reported, and left.
    for asked in "01":
        setup = Setup()
        setup.registry = {"Owned": "1", "Enabled": "1"}
        setup.files.add(SYSTEM_COPY)
        setup.place = b"other"
        ran(setup, asked)
        assert setup.error == (asked == "1") and setup.values["Winmm95Kept"] == ("1" if asked == "0" else "0")
        assert setup.registry == {"Owned": "1", "Enabled": "1"}
    # An earlier kit's driver that is on is replaced, whatever step the run is
    # cut before; one that cannot be stays, and stays on.
    code = Setup().code
    for step in [(name, at) for name in ("Winmm95Refresh", "Winmm95TurnOn", "Winmm95Install", "Winmm95Commit")
                 for at in range(len(code[name]))] + [None]:
        setup = Setup()
        setup.registry = {"Owned": "1", "Enabled": "1"}
        setup.files.add(SYSTEM_COPY)
        setup.place = setup.kit = b"older"
        for cut in (True, False):
            if cut and step:
                setup.code[step[0]] = code[step[0]][:step[1]] + ["CutHere"] + code[step[0]][step[1]:]
            try:
                setup.run("Winmm95Refresh")
                setup.kit = b"kit's"
                ran(setup)
                assert not setup.error and setup.values["Winmm95Kept"] == "0"
                setup.run("Winmm95Commit")
            except Cut:
                setup.error = False
            setup.code.update(code)
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}, (step, setup.registry)
        assert SYSTEM_COPY in setup.files and setup.place == b"kit's", step
        assert r"SYSTEM\WKWAVOLD.DRV" not in setup.files, step
    setup = Setup()
    setup.registry = {"Owned": "1", "Enabled": "1"}
    setup.files.add(SYSTEM_COPY)
    setup.place = setup.kit = b"older"
    setup.run("Winmm95Refresh")
    setup.kit = b"kit's"
    setup.fail = "CopyFiles"
    ran(setup)
    assert not setup.error and setup.values["Winmm95Kept"] == "1" and SYSTEM_COPY in setup.files
    assert setup.registry == {"Owned": "1", "Enabled": "1", "Refresh": "1"}
    # /Winmm95Test over a driver that cannot be replaced: an error, and the
    # driver stays on. Its presentation does not go, the file is in use, or the
    # copy fails.
    for fault in ("retire", "locked", "CopyFiles"):
        setup = Setup()
        setup.registry = {"Owned": "1", "Enabled": "1"}
        setup.files.add(SYSTEM_COPY)
        setup.place = setup.kit = b"older"
        setup.run("Winmm95Refresh")
        setup.kit = b"kit's"
        if fault == "retire":
            setup.keys[setup.constants["WINMM95_PRESENTATIONS"]] = {"0001": r"WDMKIT\WINMM\00000001"}
        setup.locked = fault == "locked"
        setup.fail = fault
        ran(setup, "1")
        assert setup.error and SYSTEM_COPY in setup.files and r"SYSTEM\WKWAVOLD.DRV" not in setup.files, fault
        # Only a presentation that stayed is taken for an open stream.
        assert (setup.values.get("Winmm95Busy") == "1") == (fault == "retire"), (fault, setup.values.get("Winmm95Busy"))
        assert setup.registry == {"Owned": "1", "Enabled": "1", "Refresh": "1"}, (fault, setup.registry)
        assert setup.values.get("Winmm95Made", "0") == "0"
        # Once it can be, the switch replaces it.
        setup.keys.pop(setup.constants["WINMM95_PRESENTATIONS"], None)
        setup.locked = False
        setup.fail = None
        ran(setup, "1")
        setup.run("Winmm95Commit")
        assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"} and setup.place == b"kit's"
    upgraded(ran)
    left_off(ran)
    turned_off(ran)
    switches()
    refusals()
    # One nobody may read is not published: reported, and an error of the switch.
    for asked in "01":
        setup = Setup()
        ran(setup, asked)
        setup.shut = True
        setup.run("Winmm95Commit")
        assert setup.error == (asked == "1") and setup.registry == {"Staged": "1"}
        assert setup.values.get("Declined", "0") == ("1" if asked == "0" else "0")
    # Unless another installer has used the place since.
    for size, taken in ((1, False), (5, True)):
        for staged in ({}, {"Staged": "1"}):
            setup = Setup()
            setup.registry = {"Owned": "1", "Removing": "30000000:1:5", **staged}
            setup.files.add(SYSTEM_COPY)
            setup.place = b"kit's"[:size]
            ran(setup)
            assert not setup.error and setup.values["Winmm95Kept"] == ("0" if taken else "1")
            assert SYSTEM_COPY in setup.files
    # Nor is a cut copy whole where the kit's own cannot be read further.
    setup = Setup()
    setup.registry = {"Staged": "1"}
    setup.files.add(SYSTEM_COPY)
    setup.place = b"ki"
    setup.bad = "KIT\\AUDIO\\" + DRIVER, 2
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Staged": "1"}
    # A file that cannot be read whole is not a cut copy.
    setup = Setup()
    setup.registry = {"Staged": "1"}
    setup.files.add(SYSTEM_COPY)
    setup.place = b"kiosk"
    setup.bad = SYSTEM_COPY, 2
    setup.run("un.Winmm95Remove")
    assert not setup.error and SYSTEM_COPY in setup.files
    # The kit has nothing left to compare with: a staged copy is left, and
    # the next Setup takes the kit's own driver back.
    setup = Setup()
    setup.registry = {"Staged": "1"}
    setup.files = {SYSTEM_COPY}
    setup.run("un.Winmm95Remove")
    assert not setup.error and not setup.registry and setup.files == {SYSTEM_COPY}
    setup.files.add("KIT\\AUDIO\\" + DRIVER)
    ran(setup)
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry == {"Owned": "1", "Enabled": "1"}
    # The kit's removal forgets the choice.
    setup = Setup()
    setup.registry = {"Enabled": "0"}
    setup.run("un.Winmm95Remove")
    setup.run("un.Winmm95Forget")
    assert not setup.error and not setup.registry
    ran(setup)
    assert setup.registry == {"Staged": "1"}
    # A staged driver in use: the kit goes on, and all stays as it was found.
    for registry, extra in (({"Staged": "1"}, set()),
                            ({"Staged": "1", "Backup": "1"}, {r"SYSTEM\WKWAVOLD.DRV"})):
        for place in (b"kit's", b"ki"):
            for asked in "01":
                setup = Setup()
                setup.registry = registry.copy()
                setup.files |= {SYSTEM_COPY} | extra
                files = setup.files.copy()
                setup.place = place
                setup.locked = True
                ran(setup, asked)
                assert setup.error == (asked == "1") and setup.registry == registry and setup.files == files
                assert setup.values.get("Winmm95Made", "0") == "0"
    setup = Setup()
    setup.registry = {"Enabled": "0"}
    setup.fail = "Delete Enabled"
    setup.run("un.Winmm95Forget")
    assert setup.error
    # The kit's own driver put back by hand after a cut removal is taken back.
    for registry in ({"Owned": "1", "Pending": SYSTEM_COPY}, {"Owned": "1", "Removing": "30000000:1:9"}):
        for place, kept in ((b"kit's", "0"), (b"other", "1"), (b"ki", "1")):
            setup = Setup()
            setup.registry = registry.copy()
            setup.files |= {SYSTEM_COPY, "WINDOWS\\WININIT.INI"}
            setup.place = place
            ran(setup)
            assert not setup.error and setup.values["Winmm95Kept"] == kept, (registry, place)
    # A cut Setup may have left the kit's copy cut: the system's then removes
    # the legacy MEDIA node.
    for place, cut, removed in ((b"kit's", b"ki", True), (b"other", b"ki", False), (b"kit's", b"", True)):
        setup = Setup()
        setup.media()
        setup.place = place
        setup.kit = cut
        setup.run("un.Winmm95RemoveMedia")
        assert setup.error != removed and setup.devnode != removed and len(setup.helpers) == 1 + removed
    # And so it does the kit's own children.
    for place, cut, removed in ((b"kit's", b"ki", True), (b"other", b"ki", False), (b"kit's", b"", True)):
        setup = Setup()
        setup.keys[setup.constants["WINMM95_PRESENTATIONS"]] = {"0001": r"WDMKIT\WINMM\00000001"}
        setup.registry = {"Owned": "1", "Enabled": "1"}
        setup.files.add(SYSTEM_COPY)
        setup.place = place
        setup.kit = cut
        setup.run("un.Winmm95Retire")
        assert setup.error != removed and setup.registry == {"Owned": "1"}
    # Setup lays its own copy again first: a longer file is another's.
    for registry, extra in (({"Staged": "1"}, set()),
                            ({"Staged": "1", "Backup": "1"}, {r"SYSTEM\WKWAVOLD.DRV"})):
        setup = Setup()
        setup.registry = registry.copy()
        setup.files |= {SYSTEM_COPY} | extra
        setup.place = b"kit's and more"
        ran(setup)
        assert setup.values["Winmm95Kept"] == "1" and SYSTEM_COPY in setup.files
    # Nor does a driver go in under a note that names another file.
    setup = Setup()
    setup.registry = {"Removing": "30000000:1:9"}
    setup.fail = "Delete Removing"
    ran(setup)
    assert setup.values["Winmm95Kept"] == "1" and SYSTEM_COPY not in setup.files
    assert setup.registry == {"Removing": "30000000:1:9"}
    # A queued deletion that cannot be read up to is not taken for none.
    setup = Setup()
    setup.registry = {"Owned": "1", "Pending": SYSTEM_COPY}
    setup.files |= {SYSTEM_COPY, "WINDOWS\\WININIT.INI"}
    setup.pending.append("NUL=" + SYSTEM_COPY + "\r\n")
    setup.torn = 1
    ran(setup)
    assert setup.values["Winmm95Kept"] == "1" and setup.registry["Pending"] == SYSTEM_COPY
    # Nor is one of a file that another program keeps to itself; without a
    # file nothing is queued.
    for answer in ("", "none"):
        setup = Setup()
        setup.registry = {"Owned": "1", "Pending": SYSTEM_COPY}
        setup.files.add(SYSTEM_COPY)
        setup.pending.append("NUL=" + SYSTEM_COPY + "\r\n")
        setup.wininit = answer
        setup.run("Winmm95Pending")
        assert setup.values["4"] == ("-1" if answer == "" else "0"), answer
    # Nor does removal end while a mark stays that would claim a later file.
    for mark, value in (("Owned", "1"), ("Staged", "1"), ("MediaClass", r"MEDIA\0003"), ("Removing", "30000000:1:5")):
        setup = Setup()
        setup.registry = {"Owned": "1", mark: value}
        setup.files.add(SYSTEM_COPY)
        setup.fail = "Delete " + mark
        setup.run("un.Winmm95Remove")
        assert setup.error and setup.registry[mark] == value and "Removing" in setup.registry
        setup.fail = None
        setup.run("un.Winmm95Remove")
        assert not setup.error and not setup.registry
    # A failure: the kit goes on without the driver, the switch does not.
    for fail, foreign in (("CopyFiles", False), ("Staged", False), (None, True)):
        for asked in "01":
            setup = Setup()
            setup.fail = fail
            if foreign:
                setup.files.add(SYSTEM_COPY)
                setup.place = b"other"
            ran(setup, asked)
            assert setup.error == (asked == "1"), (fail, asked)
            if asked == "0":
                assert setup.values["Winmm95Kept"] == "1" and not setup.registry
                assert (SYSTEM_COPY in setup.files) == foreign and setup.values.get("Winmm95Made", "0") == "0"
                setup.run("Winmm95Commit")
                assert "Enabled" not in setup.registry


FAULTS = (
    ('  StrCmp $1 "/Winmm95Test" unread\n', ""),
    ('  StrCmp $4 2 0 refuse\n', "  StrCmp $4 2 0 done\n"),
    ('  StrCmp $LevelSystem "WIN95" done\n', '  StrCmp $LevelSystem "WIN95" done done\n'),
    ('  StrCmp $LevelSystem "WIN95R2" done\n', "  Goto done\n"),
    ('  StrCmp $LevelSystem "WIN95R2" done\n', ""),
    ("  SetErrorLevel 2\n  Abort\n", "  SetErrorLevel 2\n"),
    ("  SetErrorLevel 2\n", "  SetErrorLevel 0\n"),
    ('  StrCmp $0 0 done\n  ; Only', "  ; Only"),
    ("  Call Winmm95Same\n  StrCmp $4 1 cut\n  StrCmp $4 2 0 failed\n", ""),
    ("  StrCmp $4 1 cut\n  StrCmp $4 2 0 failed\n", "  StrCmp $4 0 failed\n"),
    ("  StrCmp $4 2 0 foreign\n", "  Goto ours\n"),
    ("  StrCmp $4 2 0 foreign\n", "  StrCmp $4 0 foreign\n"),
    ("  StrCmp $4 1 again\n  StrCmp $4 3 0 retry\n", ""),
    ("  StrCmp $4 3 0 retry\n", "  Goto retry\n"),
    ("  StrCmp $4 1 system\n  StrCmp $4 3 0 kept\n", ""),
    ("  StrCmp $4 3 0 kept\n", "  Goto kept\n"),
    ("  StrCmp $Winmm95Kept 1 done\n", ""),
    ("  FileSeek $1 0 END $0\n  StrCpy $4 -1\n  StrCmp $3 $0 0 close\n", "  FileSeek $1 0 END $0\n"),
    ("  StrCmp $4 -1 failed\n  ; One", "  ; One"),
    ("  Call ${PREFIX}Winmm95Same\n  StrCpy $4 \"$INSTDIR", "  StrCpy $4 \"$INSTDIR"),
    ("  StrCmp $3 $5 0 close\n", ""),
    ("  Call Winmm95Named\n  StrCmp $4 1 place\n", "  Goto place\n"),
    ("  Call Winmm95Named\n  StrCmp $4 1 place\n", ""),
    ("  Call Winmm95Same\n  StrCmp $4 1 place failed\n", "  Goto failed\n"),
    ("  Call Winmm95Same\n  StrCmp $4 1 0 failed\n  deleted:", "  Goto failed\n  deleted:"),
    ("  Call Winmm95Same\n  StrCmp $4 1 0 failed\n  deleted:", "  deleted:"),
    ('  StrCmp $0 "" +2\n    SetErrors\n', ""),
    ("    StrCmp $2 $5 close\n", "    Goto close\n"),
    ('  WriteRegDWORD HKLM "${WINMM95}" "Refresh" 1\n', ""),
    ('  ReadRegDWORD $0 HKLM "${WINMM95}" "Refresh"\n  StrCmp $0 1 enable\n', ""),
    ('  ReadRegDWORD $0 HKLM "${WINMM95}" "Refresh"\n  StrCmp $0 1 0 not_on\n', "  Goto not_on\n"),
    ("  StrCmp $Winmm95Made 1 0 restored\n", "  StrCmp $Winmm95Made 1 0 not_on\n"),
    ("  not_on:\n  StrCmp $Winmm95Asked 1 failed\n", "  not_on:\n"),
    ("  StrCmp $Winmm95Kept 2 done\n", ""),
    ("  on:\n  StrCmp $4 2 ended\n", "  on:\n"),
    ("  unread:\n  StrCpy $4 3\n", "  unread:\n"),
    ("  StrCpy $Winmm95Unread 1\n", ""),
    ("  IntOp $Winmm95Unread $Winmm95Unread + $2\n", ""),
    ('  StrCmp "${PREFIX}" "un." off on\n', "  Goto on\n"),
    ("  StrCmp $2 1 add\n", ""),
    ("  StrCmp $4 1 delete\n  ; Not told", "  Goto delete\n  ; Not told"),
    ("  StrCmp $4 1 delete\n  ; Not told", "  ; Not told"),
    ("  Call Winmm95Placed\n  StrCmp $4 1 backup failed\n", "  Goto backup\n"),
    ('  WriteRegStr HKLM "${WINMM95}" "Placed" "$3"\n  IfErrors kept\n', ""),
    ('  Call Winmm95Stamp\n  StrCmp $3 "" noted\n  WriteRegStr HKLM "${WINMM95}" "Placed" "$3"\n  noted:', '  noted:'),
    ('  StrCmp $3 "" noted\n', ""),
    ('  StrCmp $3 "" kept\n', ""),
    ("  StrCmp $2 -1 failed\n", ""),
    ('  owned:\n  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" 0 clear\n', "  owned:\n"),
    ("  StrCmp $4 0 clear retry\n", "  Goto clear\n"),
    ('  StrCmp $3 "" retry clear\n', "  Goto clear\n"),
    ('  ReadRegStr $0 HKLM "${WINMM95}" "Placed"\n  StrCmp $0 "" done\n', ""),
    ('  Call ${PREFIX}Winmm95Stamp\n  StrCmp $3 "" done\n', ""),
    ('  StrCmp $2 "Placed" same\n', ""),
    ('  Call Winmm95Stamp\n  StrCmp $3 "" noted\n  WriteRegStr HKLM "${WINMM95}" "Placed" "$3"\n  noted:', '  DeleteRegValue HKLM "${WINMM95}" "Placed"\n  noted:'),
    ('  DeleteRegValue HKLM "${WINMM95}" "Refresh"\n  DeleteRegValue HKLM "${WINMM95}" "Pending"\n', '  DeleteRegValue HKLM "${WINMM95}" "Refresh"\n  DeleteRegValue HKLM "${WINMM95}" "Placed"\n  DeleteRegValue HKLM "${WINMM95}" "Pending"\n'),
    ('  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" held\n  DeleteRegValue HKLM "${WINMM95}" "Owned"\n', '  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" held\n'),
    ("  Call ${PREFIX}Winmm95Same\n  EnumRegKey $1", "  EnumRegKey $1"),
    ('  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 0\n  IfErrors failed\n', ""),
    ('  StrCmp $1 ":" failed done\n', "  Goto done\n"),
    ('  Rename "$INSTDIR\\AUDIO\\WDMWAV16.O15" "$INSTDIR\\AUDIO\\${WINMM95_DRIVER}"\n', ""),
    ("  StrCmp $0 1 cut_run\n", ""),
    ("  StrCmp $Winmm95Backup 1 cut_run\n", ""),
    ('  DeleteRegValue HKLM "${WINMM95}" "Backup"\n  Goto done\n  cut_run:\n', "  Goto done\n  cut_run:\n"),
    ("  StrCmp $4 1 take_back\n  StrCmp $4 2 take_back\n", ""),
    ("  StrCmp $4 1 take_back\n  StrCmp $4 2 take_back\n", "  Goto take_back\n"),
    ("  Call Winmm95Rollback\n  IfErrors failed\n  StrCpy $Winmm95Copied 0\n", "  Call Winmm95Rollback\n  StrCpy $Winmm95Copied 0\n"),
    ('  IfFileExists "$SYSDIR\\${WINMM95_OLD}" failed\n', ""),
    ('  ClearErrors\n  DeleteRegValue HKLM "${WINMM95}" "Staged"\n  IfErrors failed\n', ""),
    ('  SetRebootFlag true\n  DeleteRegValue HKLM "${WINMM95}" "Refresh"\n', "  SetRebootFlag true\n"),
    ('  ReadRegStr $0 HKLM "${WINMM95}" "Removing"\n  StrCmp $0 "" 0 retry\n', ""),
    ('  next:\n', "  next:\n  Goto kept\n"),
    ('  StrCmp $0 "" class\n', '  StrCmp $0 "" class retry\n'),
    ('  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"\n  StrCmp $0 "" 0 retry\n', ""),
    ('  ReadRegStr $0 HKLM "${WINMM95}" "MediaClass"\n  StrCmp $0 "" 0 retry\n', ""),
    ('  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"\n  StrCmp $0 "" 0 retry\n', ""),
    ("  StrCmp $4 1 remove\n", "  Goto remove\n"),
    ("  StrCmp $4 1 remove\n", "  Goto clear\n"),
    ('  StrCpy $3 "$3$2"\n', ""),
    ('  StrCmp $1 ":" 0 compare\n', "  Goto compare\n"),
    ('  ours:\n  Delete "$SYSDIR\\${WINMM95_DRIVER}"\n  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" foreign',
     '  ours:\n  Delete "$SYSDIR\\${WINMM95_DRIVER}"\n  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" failed'),
    ('  cut:\n  Delete "$SYSDIR\\${WINMM95_DRIVER}"\n  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" foreign',
     '  cut:\n  StrCpy $Winmm95Made 1\n  StrCpy $Winmm95Copied 1\n  Delete "$SYSDIR\\${WINMM95_DRIVER}"\n  IfFileExists "$SYSDIR\\${WINMM95_DRIVER}" failed'),
    ('  StrCmp $0 "" first\n', "  Goto first\n"),
    ('  StrCmp $0 "" 0 named\n', ""),
    ('  DeleteRegValue HKLM "${WINMM95}" "Removing"\n  ReadRegStr $0 HKLM "${WINMM95}" "Removing"\n  StrCmp $0 "" 0 failed\n', ""),
    ('  ReadRegStr $0 HKLM "${WINMM95}" "Removing"\n  StrCmp $0 "" 0 failed\n', ""),
    ("  StrCmp $4 1 delete\n  StrCmp $4 2 0 clear\n  ReadRegDWORD", "  StrCmp $4 1 delete\n  ReadRegDWORD"),
    ("  StrCmp $4 1 delete\n  StrCmp $4 2 0 clear\n  ReadRegDWORD", "  StrCmp $4 2 0 clear\n  ReadRegDWORD"),
    ("  StrCmp $0 1 delete clear\n  placed:", "  Goto delete\n  placed:"),
    ("  StrCmp $0 1 delete clear\n  placed:", "  Goto clear\n  placed:"),
    ("  StrCmp $4 2 0 clear\n  delete:", "  delete:"),
    ("  StrCmp $4 2 0 clear\n  delete:", "  Goto clear\n  delete:"),
    ("  StrCmp $4 1 delete\n  StrCmp $4 2 0 clear\n  delete:", "  StrCmp $4 2 0 clear\n  delete:"),
    ("  Call Winmm95Same\n  StrCmp $4 1 0 failed\n  backup:", "  Goto failed\n  backup:"),
    ('  IfFileExists "$SYSDIR\\${WINMM95_OLD}" aside\n', "  Goto aside\n"),
    ("  Call Winmm95Same\n  StrCmp $4 1 whole\n  Goto kept\n", "  Goto whole\n"),
    ("  StrCmp $Winmm95Asked 1 0 declined\n", ""),
    ("  StrCmp $Winmm95Asked 1 0 declined\n", "  Goto declined\n"),
    ("  Call Winmm95Declined\n", ""),
    ('  DeleteRegValue HKLM "${WINMM95}" "Owned"\n  DeleteRegValue HKLM "${WINMM95}" "MediaClass"\n', ""),
    ("  StrCmp $Winmm95Asked 1 0 done\n", "  Goto done\n"),
    ("  StrCmp $Winmm95Asked 1 0 done\n", ""),
    ("  IfErrors 0 done\n  StrCpy $Winmm95Kept 1\n", "  IfErrors 0 done\n"),
    ("  StrCmp $4 1 whole\n  StrCmp $4 2 enable\n", "  Goto done\n"),
    ("  StrCmp $4 1 whole\n  StrCmp $4 2 enable\n", "  Goto enable\n"),
    ("  StrCmp $4 1 whole\n  StrCmp $4 2 enable\n", "  StrCmp $4 1 whole\n"),
    ("  StrCmp $Winmm95Asked 1 failed\n  StrCpy $Winmm95Kept 1\n  Goto", "  StrCpy $Winmm95Kept 1\n  Goto"),
    ("  StrCpy $Winmm95Kept 1\n  Goto done\n  whole:\n  DeleteRegValue", "  Goto done\n  whole:\n  DeleteRegValue"),
    ('  StrCmp $0 "" clear delete\n', "  Goto delete\n"),
    ('  StrCmp $0 "" clear delete\n', "  Goto clear\n"),
    ('  StrCmp $4 1 delete clear\n  vacant:', "  StrCmp $4 0 clear delete\n  vacant:"),
    ("  StrCmp $Winmm95Made 1 0 restored\n  Call Winmm95Rollback\n", "  Goto done\n"),
    ('  DeleteRegValue HKLM "${WINMM95}" "Enabled"\n  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"\n  DeleteRegKey /ifempty HKLM "${WINMM95}"\n  ClearErrors\n  StrCmp $0 "" +2\n    SetErrors\nFunctionEnd\n\nFunction Winmm95Rollback',
     "FunctionEnd\n\nFunction Winmm95Rollback"),
    ("  IfErrors stays\n", ""),
    ('  stays:\n  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1\n', "  stays:\n"),
    ("  StrCpy $Winmm95WasOn 1\n  unmark:\n", '  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1\n  unmark:\n'),
    ('  unmark:\n  DeleteRegValue HKLM "${WINMM95}" "Refresh"\n', "  unmark:\n"),
    ('  StrCmp $0 "" 0 marked\n', ""),
    ("  StrCmp $Winmm95Kept 1 0 paired\n", "  Goto paired\n"),
    ("  StrCmp $4 0 paired\n", ""),
    ('  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 0\nFunctionEnd', "FunctionEnd"),
)


def rejected(fault):
    """Whether turned_on() fails for the altered copy: "" when it does."""
    old, new = fault
    read = Path.read_text

    def altered(path, *args, **kwargs):
        text = read(path, *args, **kwargs)
        if path.name == "winmm95.nsh":
            if text.count(old) != 1:
                raise ValueError("winmm95.nsh has not one of: " + repr(old))
            text = text.replace(old, new)
        return text
    Path.read_text = altered
    Setup.parsed = None
    try:
        turned_on()
    except (AssertionError, KeyError):
        return ""
    except ValueError as error:
        return str(error)
    finally:
        Path.read_text = read
        Setup.parsed = None
    return "passed with: " + repr(old)


def turned_on_faults():
    """turned_on() fails for each of FAULTS."""
    with ProcessPoolExecutor() as pool:
        passed = [text for text in pool.map(rejected, FAULTS) if text]
    if passed:
        raise SystemExit("\n".join(passed))


def selftest():
    audio_page()
    raw = (SRC / "mmdrv/wdmwav16.inf").read_text()
    assert "[Manufacturer]" not in raw and "[Version]" not in raw
    assert not re.search(r"^\s*HKR\s*,\s*Drivers\\(?:wave|midi)\s*,\s*Driver\b", raw, re.M | re.I)
    setup = Setup()
    assert "Call Winmm95Retire" in setup.code["Winmm95Install"]
    assert "Call Winmm95Retire" in setup.code["Winmm95Remove"]
    setup.code["test"] = ['DeleteRegValue HKLM "${WINMM95}" "Owned"']
    setup.registry["Owned"] = "1"
    setup.run("test")
    assert not setup.error and "Owned" not in setup.registry
    setup.run("test")
    assert setup.error
    setup.registry["Owned"] = "1"
    setup.run("test")
    assert setup.error and "Owned" not in setup.registry
    assert "WriteINIStr" not in (SRC / "installer/winmm95.nsh").read_text()

    desktop = (SRC / "installer/desktop.nsi").read_text()
    enable = desktop[desktop.index("Function Winmm95Enable\n"):desktop.index("Function Winmm95Declined\n")]
    assert ("  Call Winmm95Switch\n  StrCpy $Winmm95Asked 0\n  StrCmp $4 0 winmm95_on\n  StrCmp $4 2 winmm95_off\n"
            "  StrCpy $Winmm95Asked 1\n  StrCmp $4 3 winmm95_asked_failed\n  winmm95_on:\n!ifdef L95\n") in enable
    assert enable.count("Winmm95TurnOff") == 1 and "Call Winmm95Install" not in desktop
    orders()
    assert 'StrCmp $0 0 0 winmm95_asked_failed\n' in enable
    # Without the switch no failure of it ends Setup.
    assert re.search(r"  winmm95_enable_failed:\n[^\n]*\n    StrCmp \$Winmm95Asked 1 winmm95_asked_failed\n"
                     r"    StrCpy \$Winmm95Kept 1\n    Call Winmm95Declined\n    ClearErrors\n    Return\n", enable)
    assert enable.count("SetErrors") == 1
    assert "Winmm95Test" not in desktop
    # Setup asks on a first installation, whose failure rolls it back, and on
    # an upgrade or repair, once the VxD is this kit's and before the commit.
    assert desktop.count("Call Winmm95Enable\n") == 2
    assert "Call Winmm95Enable\n      IfErrors rollback\n" in desktop
    assert ('${If} $0 == 1\n      ${AndIf} $Winmm95Kept == 0\n        StrCpy $BaseOperation "commit WinMM registration"'
            in desktop)
    # An upgrade withdraws the earlier driver before the VxD is switched and
    # turns it on again only where that has not happened; an earlier driver
    # that stays ends the run, before the version is published.
    assert re.search(r'    \$\{If\} \$UpgradeFrom != ""\n      StrCpy \$BaseOperation "retire the WinMM presentation"\n'
                     r'      InitPluginsDir\n(?:      ;[^\n]*\n)+      ClearErrors\n      File "/oname=\$PLUGINSDIR\\WDMWAV16\.DRV" "\.\./build/WIN95/WDMWAV16\.DRV"\n      IfErrors maintenance_failed\n'
                     r'      Call Winmm95Withdraw\n      IfErrors maintenance_failed\n    \$\{EndIf\}\n'
                     r'    \$\{If\} \$Maintenance == 1\n    \$\{OrIf\} \$KeptBaseRegistration == 1\n'
                     r'      Call Upgrade95Vxd\n      \$\{If\} \$\{Errors\}\n(?:        ;[^\n]*\n)+'
                     r'        ReadRegStr \$0 HKLM "\$\{VXD\}" "StaticVxD"\n        \$\{If\} \$Winmm95WasOn == 1\n'
                     r'        \$\{AndIf\} \$0 == \$Upgrade95Active\n          WriteRegDWORD HKLM "\$\{WINMM95\}" "Enabled" 1\n'
                     r'        \$\{EndIf\}\n(?:        ;[^\n]*\n)+        \$\{If\} \$Winmm95Stays == 1\n        \$\{AndIf\} \$0 == \$Upgrade95Active\n          Call Winmm95Unqueue\n        \$\{EndIf\}\n'
                     r'        Goto maintenance_failed\n', desktop)
    # The message names sound only for a presentation that stayed at the
    # withdrawal; every other failure keeps the general one.
    assert ('    ${If} $BaseOperation == "retire the WinMM presentation"\n    ${AndIf} $Winmm95Busy == 1\n'
            '      MessageBox MB_OK|MB_ICONSTOP "Setup could not finish the upgrade. Close all programs that play '
            'sound, then run Setup again." /SD IDOK\n      SetErrorLevel 2\n      Call RedistBusy\n      Abort\n    ${EndIf}\n!endif\n'
            '    MessageBox MB_OK|MB_ICONSTOP "Setup could not finish the upgrade. Run Setup again to retry." /SD IDOK\n'
            ) in desktop
    assert desktop.count('"${WINMM95}" "Enabled" 1') == 1 and "Call Winmm95Retire" not in desktop
    for label in ("maintenance_failed", "rollback"):
        assert ("Call Winmm95Enable\n      IfErrors " + label + '\n!ifdef L95\n      ${If} $UpgradeFrom != ""\n'
                '        StrCpy $BaseOperation "replace the WinMM driver"\n        Call Winmm95Paired\n'
                "        IfErrors " + label + "\n") in desktop
    upgrade = desktop[desktop.index("Call Upgrade95Vxd\n"):desktop.index("Call Winmm95Commit\n")]
    assert "Call Winmm95Enable\n      IfErrors maintenance_failed\n" in upgrade
    assert ("Call un.Winmm95TurnedOff\n    IfErrors keep\n    Call un.Winmm95Retire\n"
            in desktop)
    assert "${ElseIf} $AdoptLegacyKit == 1\n      ${AndIf} $Winmm95Kept != 1\n        Call Winmm95RemoveMedia" in desktop
    assert "Call un.Winmm95Remove\n    IfErrors keep\n    Call un.Winmm95Forget\n    IfErrors keep\n" in desktop
    turned_on()
    turned_on_faults()
    # Every place that replaces the kit's own copy notes a driver that is on first.
    lays = desktop.split('  File "../build/WIN95/WDMWAV16.DRV"')
    assert len(lays) == 3 and all("Call Winmm95Refresh" in text[-500:] for text in lays[:-1])
    refresh = desktop[desktop.index("Function RefreshKitDrivers"):desktop.index("Function RefreshWdmSetupTools")]
    assert re.search(r'Call SameFiles\n    IfErrors winmm95_refresh\n[^\n]*\n    ReadRegDWORD \$0 HKLM "\$\{WINMM95\}" "Enabled"\n'
                     r'    StrCmp \$0 1 winmm95_current\n    winmm95_refresh:\n    Call Winmm95Refresh\n    IfErrors winmm95_copy_kept\n'
                     r'    winmm95_current:\n    !insertmacro UpgradePayload "../build/WIN95/WDMWAV16.DRV" ', refresh)
    assert "Winmm95TurnOn" not in refresh and desktop.count("WDMWAV16 DRV drivers_failed") == 1
    assert desktop.count('RemoveUpgradePair "" "$INSTDIR\\AUDIO\\WDMWAV16"') == 2
    assert "${AndIf} $Winmm95Made == 1\n      Call Winmm95Rollback" in desktop

    setup = Setup()
    setup.devnode = True
    setup.run("Winmm95Install")
    assert setup.error and not setup.registry and setup.profile == setup.native
    setup.run("Winmm95Remove")
    assert setup.error and setup.profile == setup.native

    setup = Setup()
    setup.fail = "Staged"
    setup.run("Winmm95Install")
    assert setup.error and "Winmm95Made" not in setup.values
    assert not setup.registry and SYSTEM_COPY not in setup.files

    setup = Setup()
    setup.files.add(SYSTEM_COPY)
    setup.place = b"other"
    setup.run("Winmm95Install")
    assert setup.error and SYSTEM_COPY in setup.files and not setup.registry

    setup = Setup()
    setup.media()
    setup.registry = {"Owned": "1", "Wave": "wave1", "Midi": "midi1"}
    setup.profile.update({"wave1": "new-native.drv", "midi1": DRIVER})
    legacy_profile = setup.profile.copy()
    legacy_keys = {key: values.copy() for key, values in setup.keys.items()}
    legacy_registry = setup.registry.copy()
    old = r"SYSTEM\WKWAVOLD.DRV"
    setup.fail = "CopyFiles"
    setup.run("Winmm95Install")
    assert setup.error and setup.values["Winmm95Made"] == "1"
    assert old in setup.files and SYSTEM_COPY not in setup.files
    setup.run("Winmm95Rollback")
    assert not setup.error and SYSTEM_COPY in setup.files and old not in setup.files
    assert setup.registry == legacy_registry and setup.profile == legacy_profile and setup.keys == legacy_keys
    rollback = "\n".join(setup.code["Winmm95Rollback"])
    assert rollback.index('"Staged"') < rollback.index('Rename "$SYSDIR\\${WINMM95_OLD}"')

    setup.files.add(old)
    setup.registry["Backup"] = "1"
    setup.fail = None
    setup.run("Winmm95Install")
    assert not setup.error and "Enabled" not in setup.registry and setup.devnode
    setup.fail = "midi1"
    setup.values["Winmm95Asked"] = "1"
    setup.run("Winmm95Commit")
    assert setup.error and setup.registry["Staged"] == "1" and "Enabled" not in setup.registry
    assert setup.profile == legacy_profile and not setup.devnode
    setup.fail = "Enabled"
    setup.run("Winmm95Commit")
    assert setup.error and setup.registry["Staged"] == "1" and "Enabled" not in setup.registry
    assert setup.profile == {**setup.native, "wave1": "new-native.drv"}
    setup.fail = None
    setup.run("Winmm95Commit")
    assert not setup.error and setup.registry["Enabled"] == "1"
    assert old not in setup.files and "MediaClass" not in setup.registry and "Staged" not in setup.registry

    setup = Setup()
    setup.fail = "CopyFiles"
    setup.run("Winmm95Install")
    assert setup.error and setup.values["Winmm95Made"] == "1"
    setup.run("Winmm95Rollback")
    assert not setup.error and not setup.registry and SYSTEM_COPY not in setup.files

    setup = Setup()
    setup.run("Winmm95Install")
    assert not setup.error
    setup.values = {k: v for k, v in setup.values.items() if not k.startswith("Winmm95")}
    setup.run("Winmm95Install")
    assert not setup.error and SYSTEM_COPY in setup.files
    setup.run("Winmm95Commit")
    assert not setup.error
    setup.registry["Foreign"] = "keep"
    journal = setup.constants["WINMM95_PRESENTATIONS"]
    setup.keys[journal] = {"0001": r"WDMKIT\WINMM\00000001"}
    setup.run("Winmm95Remove")
    assert setup.error and setup.retire_requested and SYSTEM_COPY in setup.files
    assert "Enabled" not in setup.registry
    setup.keys[journal].clear()  # Simulate completion by the VxD.
    setup.locked = True
    setup.files.add(r"WINDOWS\WININIT.INI")
    setup.run("Winmm95Remove")
    assert not setup.error and setup.reboot and setup.registry["Pending"] == SYSTEM_COPY
    assert journal not in setup.keys and setup.registry["Foreign"] == "keep"
    assert setup.pending == ["[rename]\r\n", "NUL=OTHER.DRV\r\n", "NUL=" + SYSTEM_COPY + "\r\n"]
    setup.run("Winmm95Remove")
    assert not setup.error and len(setup.pending) == 3
    setup.run("Winmm95Install")
    assert setup.error
    setup.files.remove(SYSTEM_COPY)
    setup.pending.pop()
    setup.run("Winmm95Remove")
    assert not setup.error and setup.registry == {"Foreign": "keep"}
    assert "Call un.Winmm95Retire\n    IfErrors keep\n    Call un.Winmm95RemoveMedia" in desktop
    setup = Setup()
    setup.media(marker="foreign")
    setup.run("un.Winmm95RemoveMedia")
    assert setup.error and setup.devnode and CLASS_KEY in setup.keys and not setup.registry
    assert SYSTEM_COPY in setup.files

    setup = Setup()
    setup.media()
    setup.keys[ROOT_KEY + r"\0001"] = {"Driver": r"MEDIA\0004"}
    setup.run("un.Winmm95RemoveMedia")
    assert setup.error and setup.devnode and not setup.registry

    setup = Setup()
    setup.media()
    setup.remove_veto = True
    setup.run("un.Winmm95RemoveMedia")
    assert setup.error and setup.devnode and setup.registry["MediaClass"] == r"MEDIA\0003"
    setup.remove_veto = False
    setup.fail = CLASS_KEY
    setup.run("un.Winmm95RemoveMedia")
    assert setup.error and not setup.devnode and CLASS_KEY in setup.keys and SYSTEM_COPY in setup.files
    setup.fail = None
    setup.run("un.Winmm95RemoveMedia")
    assert not setup.error and set(setup.keys) == {NATIVE_CLASS}
    setup.run("Winmm95Remove")
    assert not setup.error and not setup.registry and SYSTEM_COPY not in setup.files
    assert setup.profile == setup.native

    setup = Setup()
    setup.media()
    setup.setupx_deletes_class = True
    setup.locked = True
    setup.files.add("WINDOWS\\WININIT.INI")
    setup.run("un.Winmm95RemoveMedia")
    assert not setup.error and set(setup.keys) == {NATIVE_CLASS}
    setup.run("Winmm95Remove")
    assert not setup.error and setup.reboot and setup.registry["Pending"] == SYSTEM_COPY
    setup.files.remove(SYSTEM_COPY)
    setup.pending.pop()
    setup.run("un.Winmm95RemoveMedia")
    setup.run("Winmm95Remove")
    assert not setup.error and not setup.registry and set(setup.keys) == {NATIVE_CLASS}
    print("winmm95_setup_test: native enablement, legacy and MEDIA removal, rollback and reboot retry passed")


if __name__ == "__main__":
    assert sys.argv[1:] == ["selftest"]
    selftest()
