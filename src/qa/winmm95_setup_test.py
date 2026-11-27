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
        self.devnode = self.locked = self.reboot = self.error = False
        self.files = {"KIT\\AUDIO\\" + DRIVER}
        self.pending = ["[rename]\r\n", "NUL=OTHER.DRV\r\n"]
        self.fail = None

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
            elif op == "EnumRegKey":
                self.values[var] = "0000" if self.devnode else ""
            elif op.startswith("ReadReg"):
                self.values[var] = self.registry.get(a[3], "")
                self.error |= a[3] not in self.registry
            elif op.startswith("WriteReg"):
                self.registry[a[2]] = a[3]
            elif op == "DeleteRegKey":
                self.registry.clear()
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
    print("winmm95_setup_test: staged INF, legacy gate, aliases, rollback and reboot retry passed")


if __name__ == "__main__":
    assert sys.argv[1:] == ["selftest"]
    selftest()
