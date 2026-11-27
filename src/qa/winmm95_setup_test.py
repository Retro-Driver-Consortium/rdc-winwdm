"""Exercise the Windows 95 installer functions against fake Setup and profile state.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from configparser import ConfigParser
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
        self.constants["PREFIX"] = ""
        self.code = {
            name.replace("${PREFIX}", ""): [line.split(";", 1)[0].strip() for line in body.splitlines()]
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
                self.values[var] = str(int(a[1]) + int(a[3]))
                assert a[2] == "+"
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
                self.registry[a[2]] = a[3]
            elif op == "DeleteRegKey":
                if a[1] == self.constants["WINMM95"]:
                    self.registry.clear()
                elif a[1] == self.fail:
                    self.error = True
                else:
                    assert a[1] == CLASS_KEY
                    self.delete_class()
            elif op == "ReadINIStr":
                self.values[var] = self.profile.get(a[3], "")
            elif op == "WriteINIStr":
                if a[2] == self.fail:
                    self.error = True
                else:
                    self.profile[a[2]] = a[3]
            elif op == "DeleteINIStr":
                self.profile.pop(a[2])
            elif op == "IfFileExists":
                jump = a[1] if a[0] in self.files else (a[2] if len(a) > 2 else "0")
            elif op == "CopyFiles":
                assert a[1] in self.files
                self.files.add(SYSTEM_COPY)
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
    inf = ConfigParser(interpolation=None, strict=False, allow_no_value=True)
    inf.read(SRC / "mmdrv/wdmwav16.inf")
    assert inf["WdmWinmm.Software"]["MediaType"] == "Software"
    assert inf["WdmWinmm.Software"]["CopyFiles"] == inf["WdmWinmm.Install"]["CopyFiles"]
    assert inf["WdmWinmm.Install"]["AddReg"] == "WdmWinmm.AddReg"
    assert inf["WdmWinmm.Install.HW"]["AddReg"] == "WdmWinmm.Hardware"
    raw = (SRC / "mmdrv/wdmwav16.inf").read_text()
    for subclass in ("wave", "midi"):
        assert f"HKR,Drivers\\{subclass},Driver,,{DRIVER}" in raw

    desktop = (SRC / "installer/desktop.nsi").read_text()
    gate = ('${GetOptions} $0 "/Winmm95Test" $1\n'
            '      IfErrors winmm95_staged\n      Call Winmm95Install\n'
            '      IfErrors rollback\n      winmm95_staged:')
    assert gate in desktop
    assert "${AndIf} $Winmm95Made == 1\n      Call Winmm95Remove" in desktop

    setup = Setup()
    setup.devnode = True
    setup.run("Winmm95Install")
    assert setup.error and not setup.registry and setup.profile == setup.native
    setup.run("Winmm95Remove")
    assert setup.error and setup.profile == setup.native

    setup = Setup()
    setup.fail = "midi1"
    setup.run("Winmm95Install")
    assert setup.error and setup.values["Winmm95Made"] == "1"
    assert setup.profile == {**setup.native, "wave1": DRIVER}
    setup.run("Winmm95Remove")
    assert not setup.error and not setup.registry and setup.profile == setup.native
    assert SYSTEM_COPY not in setup.files

    setup = Setup()
    setup.run("Winmm95Install")
    assert not setup.error and setup.profile == {**setup.native, "wave1": DRIVER, "midi1": DRIVER}
    setup.profile["wave1"] = "new-native.drv"
    setup.locked = True
    setup.files.add("WINDOWS\\WININIT.INI")
    setup.run("Winmm95Remove")
    assert not setup.error and setup.reboot and setup.registry["Pending"] == SYSTEM_COPY
    assert setup.profile == {**setup.native, "wave1": "new-native.drv"}
    assert setup.pending == ["[rename]\r\n", "NUL=OTHER.DRV\r\n", "NUL=" + SYSTEM_COPY + "\r\n"]
    setup.run("Winmm95Remove")
    assert not setup.error and len(setup.pending) == 3
    setup.run("Winmm95Install")
    assert setup.error
    setup.files.remove(SYSTEM_COPY)
    setup.pending.pop()
    setup.run("Winmm95Remove")
    assert not setup.error and not setup.registry
    assert 'HKR,,WkWinmm95,,WDMWAV16.DRV' in raw
    assert "Call un.Winmm95RemoveMedia\n    IfErrors keep\n    Call un.Winmm95Remove" in desktop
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
    print("winmm95_setup_test: staged INF, legacy and MEDIA removal, rollback and reboot retry passed")


if __name__ == "__main__":
    assert sys.argv[1:] == ["selftest"]
    selftest()
