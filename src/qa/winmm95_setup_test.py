"""Exercise the Windows 95 installer functions against fake Setup and profile state.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import sys

SRC = Path(__file__).resolve().parents[1]
DRIVER = "WDMWAV16.DRV"
SYSTEM_COPY = "SYSTEM\\" + DRIVER
ROOT_KEY = r"Enum\ROOT\WDMWINMM"
CLASS_KEY = r"System\CurrentControlSet\Services\Class\MEDIA\0003"
NATIVE_CLASS = r"System\CurrentControlSet\Services\Class\MEDIA\0000"


class Setup:
    def __init__(self):
        source = (SRC / "installer/winmm95.nsh").read_text()
        self.constants = dict(re.findall(r'^!define (\w+) "([^"]+)"', source, re.M))
        self.constants["WINMM95_PRESENTATIONS"] = self.constants["WINMM95"] + r"\Presentations"
        self.code = {
            name.replace("${PREFIX}", prefix): [
                line.replace("${PREFIX}", prefix).split(";", 1)[0].strip() for line in body.splitlines()
            ]
            for prefix in ("", "un.")
            for name, body in re.findall(r"^Function (\S+)\n(.*?)^FunctionEnd$", source, re.M | re.S)
        }
        self.values = {"WINDIR": "WINDOWS", "SYSDIR": "SYSTEM", "INSTDIR": "KIT"}
        self.profile = {"wave": "native-wave.drv", "midi": "native-midi.drv"}
        self.native = self.profile.copy()
        self.registry = {}
        self.keys = {}
        self.remove_veto = False
        self.setupx_deletes_class = False
        self.devnode = self.locked = self.reboot = self.error = False
        self.files = {"KIT\\AUDIO\\" + DRIVER}
        self.pending = ["[rename]\r\n", "NUL=OTHER.DRV\r\n"]
        self.fail = None
        self.retire_requested = False

    def media(self, marker=DRIVER):
        self.devnode = True
        self.files.add(SYSTEM_COPY)
        self.keys[ROOT_KEY + r"\0000"] = {"Driver": r"MEDIA\0003"}
        self.keys[CLASS_KEY] = {"WkWinmm95": marker}
        self.keys[CLASS_KEY + r"\Drivers\wave"] = {"Driver": DRIVER}
        self.keys[CLASS_KEY + r"\Drivers\midi"] = {"Driver": DRIVER}
        self.keys[NATIVE_CLASS] = {"Driver": "native-wave.drv"}

    def remove_media(self, cmd):
        executable = SYSTEM_COPY if SYSTEM_COPY in self.files else "KIT\\AUDIO\\" + DRIVER
        actual = self.expand(cmd)
        if actual.endswith(",REMOVEMEDIA RETIRE"):
            assert "Enabled" not in self.registry
            self.retire_requested = True
            return
        assert actual == f'"WINDOWS\\RUNDLL.EXE" {executable},REMOVEMEDIA 0000', actual
        assert self.registry["MediaClass"] == r"MEDIA\0003"
        if not self.remove_veto:
            self.devnode = False
            del self.keys[ROOT_KEY + r"\0000"]
            if self.setupx_deletes_class:
                self.delete_class()

    def delete_class(self):
        self.keys = {k: v for k, v in self.keys.items() if k != CLASS_KEY and not k.startswith(CLASS_KEY + "\\")}

    def expand(self, value):
        value = re.sub(r"\$\{(\w+)\}", lambda m: self.constants[m[1]], value)
        value = value.replace("$\\r", "\r").replace("$\\n", "\n")
        return re.sub(r"\$(\w+)", lambda m: self.values.get(m[1], ""), value)

    def run(self, name):
        code = self.code[name]
        labels = {line[:-1]: i for i, line in enumerate(code) if line.endswith(":")}
        at = 0
        for _ in range(200):
            if at == len(code):
                return
            if code[at].startswith("ExecWait "):
                self.remove_media(code[at].split("'", 2)[1])
                at += 1
                continue
            parts = re.findall(r'"([^"]*)"|([^\s"]+)', code[at])
            at += 1
            if not parts or code[at - 1].endswith(":"):
                continue
            op, *args = [quoted or bare for quoted, bare in parts]
            a = [self.expand(arg) for arg in args]
            var = args[0][1:] if args else None
            jump = "0"
            if op == "Return":
                return
            if op == "Call":
                self.run(a[0])
            elif op == "StrCpy":
                self.values[var] = a[1][:int(a[2])] if len(a) > 2 else a[1]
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
                    names = list(self.keys.get(a[2], {}))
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
                self.values[var] = key.get(a[3], "")
                self.error |= a[3] not in key
            elif op.startswith("WriteReg"):
                assert a[1] == self.constants["WINMM95"]
                if self.fail == a[2]:
                    self.error = True
                else:
                    self.registry[a[2]] = a[3]
            elif op == "DeleteRegValue":
                self.error |= self.registry.pop(a[2], None) is None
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
                else:
                    assert a[1] == CLASS_KEY
                    self.delete_class()
            elif op == "ReadINIStr":
                self.values[var] = self.profile.get(a[3], "")
            elif op == "DeleteINIStr":
                if self.fail == a[2]:
                    self.error = True
                else:
                    self.profile.pop(a[2])
            elif op == "IfFileExists":
                jump = a[1] if a[0] in self.files else (a[2] if len(a) > 2 else "0")
            elif op == "CopyFiles":
                assert a[1] in self.files
                if self.fail == "CopyFiles":
                    self.error = True
                else:
                    self.files.add(SYSTEM_COPY)
            elif op == "Rename":
                if self.locked or a[0] not in self.files or a[1] in self.files:
                    self.error = True
                else:
                    self.files.remove(a[0])
                    self.files.add(a[1])
            elif op == "Sleep":
                pass
            elif op == "Delete":
                if not self.locked:
                    self.files.discard(a[-1])
                elif a[0] == "/REBOOTOK":
                    self.pending.append("NUL=" + a[1] + "\r\n")
            elif op == "GetFullPathName":
                self.values[args[1][1:]] = a[2]
            elif op == "FileOpen":
                self.lines = iter(self.pending)
            elif op == "FileRead":
                self.values[args[1][1:]] = next(self.lines, "")
                self.error |= not self.values[args[1][1:]]
            elif op == "FileClose":
                pass
            elif op == "SetRebootFlag":
                self.reboot = True
            else:
                raise AssertionError(op)
            if jump != "0":
                at = labels[jump]
        raise AssertionError(name + " did not return")


def selftest():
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
    gate = ('${GetOptions} $0 "/Winmm95Test" $1\n'
            '      IfErrors winmm95_staged\n      Call Winmm95Install\n'
            '      IfErrors rollback\n      winmm95_staged:')
    assert gate in desktop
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

    setup.files.add(old)
    setup.registry["Backup"] = "1"
    setup.fail = None
    setup.run("Winmm95Install")
    assert not setup.error and "Enabled" not in setup.registry and setup.devnode
    setup.fail = "midi1"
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
