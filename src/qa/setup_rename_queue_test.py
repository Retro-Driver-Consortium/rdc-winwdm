"""Setup's reads and edits of WININIT.INI's [rename] section on Windows 95, 98
and Me, against a file with a profile cache in front of it (issue 0041).

File calls reach the file. Profile calls answer from a cache that is filled at
their first use and does not follow the file; a change goes into the cache and
is written over the whole file at FlushINI or at the restart. FlushINI answers
with the error flag set, as Windows 95 does.

The mark that a restart is outstanding (record 0220) is a line of the same
file, written and taken back by setup_redist.nsh.

setup_upgrade.nsh's own lines are run: UpgradeCheckRenameQueue and
RemoveQueuedDrivers. UpgradeQueuedPath, which knows the kit's paths, is
replaced by its answer; setup_upgrade_test.py runs the real one.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import sys

SRC = Path(__file__).resolve().parents[1]
INI = "C:\\WINDOWS\\WININIT.INI"
KIT = "C:\\WINDOWS\\WINWDM\\"
FLUSH = '  FlushINI "${UPGRADE_WINDOWS}\\WININIT.INI"\n'
DRIVERS = ("KS.SYS", "STREAM.SYS", "PORTCLS.SYS")


class Ini:
    """One WININIT.INI: the rename lines on the disk, and those the cache holds."""

    def __init__(self, *lines):
        self.disk = list(lines)
        self.there = bool(lines)
        self.shut = False       # no other program may read it
        self.cache = None
        self.dirty = False

    def append(self, line):
        self.disk.append(line)
        self.there = True

    def lines(self):
        if self.cache is None:
            self.cache = list(self.disk)
        return self.cache

    def delete(self, name):
        self.lines()[:] = [line for line in self.lines() if line.split("=")[0].lower() != name.lower()]
        self.dirty = True

    def write(self, name, value):
        kept = [line for line in self.lines() if line.split("=")[0].lower() != name.lower()]
        self.lines()[:] = [*kept, name + "=" + value]
        self.dirty = True

    def flush(self):
        if self.dirty:
            self.disk = self.cache
            self.there = True
        self.cache = None
        self.dirty = False


def body(source, start, end):
    text = re.search(r"^" + re.escape(start) + r"[ \t]*\n(.*?)^" + end + "$", source, re.M | re.S)[1]
    lines = [line.split(" ;")[0].strip() for line in text.splitlines()]
    return [line for line in lines if line and not line.startswith(";")]


def words(line):
    return [a or b or c for a, b, c in re.findall(r'"([^"]*)"|\'([^\']*)\'|([^\s"\']+)', line)]


class Script:
    def __init__(self, source, ini):
        self.source = source
        self.ini = ini
        self.values = {"INSTDIR": KIT[:-1]}
        self.stack = []
        self.error = False
        self.held = 0           # buffers and handles still open
        self.files = set()      # of the Windows folder
        self.refuse = False     # the disk takes no new file

    def expand(self, text):
        text = text.replace("${UPGRADE_WINDOWS}", "C:\\WINDOWS").replace("${NSIS_MAX_STRLEN}", "1024")
        return re.sub(r"\$(\w+)", lambda m: str(self.values.get(m[1], "")), text)

    def system(self, call):
        if "GetPrivateProfileSectionA" in call:
            assert call.count("t R7)") == 1 and self.values["R7"] == "COPY"
            self.buffer = "".join(line + "\0" for line in self.copy)
            self.values["R6"] = str(len(self.buffer))
        else:
            at = int(re.match(r"\*(\d+)\(", call)[1]) - 5000
            self.values["0"] = self.buffer[at:].split("\0")[0]

    def run(self, code):
        labels = {line[:-1]: at for at, line in enumerate(code) if line.endswith(":")}
        at = 0
        for _ in range(5000):
            if at >= len(code):
                return
            line = code[at]
            at += 1
            if line.endswith(":"):
                continue
            op, *raw = words(line)
            a = [self.expand(word) for word in raw]
            name = raw[0][1:] if raw else ""
            jump = "0"
            if op in ("${If}", "${IfNot}"):
                assert raw == ["${IsNT}"]
                if op == "${If}":       # never NT here
                    while code[at - 1] != "${EndIf}":
                        at += 1
            elif op == "${EndIf}":
                pass
            elif op == "Return":
                return
            elif op == "IfFileExists":
                assert a[0] == INI
                jump = a[1] if self.ini.there else a[2]
            elif op == "FlushINI":
                assert a[0] == INI
                self.ini.flush()
                self.error = True
            elif op == "WriteINIStr":
                assert a[:2] == [INI, "rename"]
                self.ini.write(a[2], a[3])
            elif op == "ReadINIStr":
                assert a[1:3] == [INI, "rename"]
                found = [entry.split("=")[1] for entry in self.ini.lines()
                         if entry.split("=")[0].lower() == a[3].lower()]
                self.values[name] = found[0] if found else ""
                self.error = not found
            elif op == "FileOpen":
                assert a[2] == "w"
                self.error = self.refuse
                if not self.refuse:
                    self.files.add(a[1])
                    self.held += 1
            elif op == "FileClose":
                self.held -= 1
            elif op == "Delete":
                self.files.discard(a[0])
            elif op == "DeleteINIStr":
                assert a[:2] == [INI, "rename"]
                self.ini.delete(a[2])
            elif op == "System::Call":
                self.system(a[0])
            elif op == "System::Alloc":
                self.stack.append("5000")
                self.held += 1
            elif op == "System::Free":
                self.held -= 1
            elif op == "Push":
                self.stack.append(a[0])
            elif op == "Pop":
                self.values[name] = self.stack.pop()
            elif op == "StrCpy":
                text = a[1][int(a[3]):] if len(a) > 3 else a[1]
                self.values[name] = text[:int(a[2])] if len(a) > 2 and a[2] else text
            elif op == "StrLen":
                self.values[name] = str(len(a[1]))
            elif op == "IntOp":
                self.values[name] = str(int(a[1]) + int(a[3]) * (1 if a[2] == "+" else -1))
            elif op == "StrCmp":
                jump = a[2] if a[0].lower() == a[1].lower() else (a[3:] or ["0"])[0]
            elif op == "IntCmp":
                jump = a[2 + (0 if int(a[0]) == int(a[1]) else 1 if int(a[0]) < int(a[1]) else 2)]
            elif op == "${WordFind}":
                self.values[raw[3][1:]] = a[0].split(a[1])[int(a[2]) - 1]
            elif op == "GetFullPathName":
                self.values[raw[1][1:]] = a[2]
            elif raw == ["WininitCopy"]:
                # It takes the file as it is on the disk (setup_wininit_test.py).
                assert self.stack.pop() == INI
                self.copy = list(self.ini.disk)
                self.stack.append("" if self.ini.shut else "COPY" if self.ini.there else "none")
                self.error = False
            elif op == "Call":
                assert raw == ["UpgradeQueuedPath"]
                self.error = self.values["0"].upper().startswith(KIT)
            elif op in ("ClearErrors", "SetErrors"):
                self.error = op == "SetErrors"
            elif op == "IfErrors":
                jump = a[0] if self.error else (a[1:] or ["0"])[0]
                self.error = False
            elif op == "Goto":
                jump = a[0]
            else:
                raise AssertionError(line)
            if jump.startswith("+"):
                at += int(jump) - 1
            elif jump != "0":
                at = labels[jump]
        raise AssertionError("the script did not return")

    def refuses(self):
        self.run(body(self.source, "Function UpgradeCheckRenameQueue", "FunctionEnd"))
        assert not self.held and not self.stack, "a buffer or handle stays open"
        return self.error

    def remove_queued(self):
        self.run(body(self.source, "!macro RemoveQueuedDrivers", "!macroend"))
        assert not self.error


def check_queue(source):
    kit = KIT + "KS.SYS=" + KIT + "KS.OLD"
    # What is on the disk decides, whatever an earlier read left in the cache:
    # a deletion, a replacement, and one behind another program's lines.
    for line in ("NUL=" + KIT + "KS.SYS", KIT + "KS.SYS=C:\\TEMP\\KS.NEW", kit):
        for first in ((), ("NUL=C:\\TEMP\\A.TMP",)):
            ini = Ini(*first)
            ini.lines()
            ini.append(line)
            assert Script(source, ini).refuses(), "a queued line of the kit was not seen: " + line
            assert ini.disk == [*first, line], "the check changed the list"
    # A line that went since is not held against the upgrade.
    ini = Ini(kit)
    ini.lines()
    ini.disk = ["NUL=C:\\TEMP\\A.TMP"]
    assert not Script(source, ini).refuses(), "a line that is gone still stops the upgrade"
    # No file, no kit line, and this upgrade's own staged driver: it goes on.
    for lines in ((), ("NUL=C:\\TEMP\\A.TMP",), (KIT + "KS.SYS=" + KIT + "KS.N16",)):
        assert not Script(source, Ini(*lines)).refuses(), lines
    # A list that cannot be read stops the upgrade.
    ini = Ini("NUL=C:\\TEMP\\A.TMP")
    ini.shut = True
    assert Script(source, ini).refuses()
    # A change of this process that is only in the cache is written first.
    ini = Ini(kit, "NUL=C:\\TEMP\\A.TMP")
    ini.delete(KIT + "KS.SYS")
    assert not Script(source, ini).refuses() and ini.disk == ["NUL=C:\\TEMP\\A.TMP"]


def check_removal(source):
    queued = [KIT + name + "=" + KIT + name[:-3] + "N16" for name in DRIVERS]
    for cached in (False, True):
        ini = Ini("NUL=C:\\TEMP\\A.TMP", *queued)
        if cached:
            ini.lines()
        ini.append("NUL=" + KIT + "WINWDM.SYS")           # Delete /REBOOTOK before the macro
        Script(source, ini).remove_queued()
        ini.append("NUL=" + KIT + "KS.SYS")               # and after it
        ini.flush()                                        # what Windows still held at its end
        assert ini.disk == ["NUL=C:\\TEMP\\A.TMP", "NUL=" + KIT + "WINWDM.SYS", "NUL=" + KIT + "KS.SYS"], \
            "the uninstaller's list: " + repr(ini.disk)


MARK = "C:\\WINDOWS\\WINWDM.RST=C:\\WINDOWS\\WINWDM.RSN"


def check_mark(source):
    """The mark stands with every line that is there, survives what the cache held, and goes."""
    other = "NUL=C:\\TEMP\\A.TMP"
    for lines in ((), (other,), (MARK, other)):
        for cached in (False, True):
            ini = Ini(*lines)
            if cached:
                ini.lines()
            ini.append("NUL=C:\\TEMP\\B.TMP")               # another program's, by file calls
            script = Script(source, ini)
            script.files.add("C:\\WINDOWS\\WINWDM.RST")
            script.run(body(source, "Function ${prefix}RestartMark", "FunctionEnd"))
            assert not script.error and not script.held and not script.stack
            assert script.files == {"C:\\WINDOWS\\WINWDM.RSN"}, "Windows needs the file to rename"
            assert sorted(ini.disk) == sorted({other, MARK, "NUL=C:\\TEMP\\B.TMP"} if lines else
                                              {MARK, "NUL=C:\\TEMP\\B.TMP"}), ini.disk
            assert not Script((SRC / "installer/setup_upgrade.nsh").read_text(encoding="ascii"), ini).refuses(), \
                "the mark stops an upgrade"
            ini.lines()                                     # a profile call has read it since
            ini.append("NUL=C:\\TEMP\\C.TMP")
            script.run(body(source, "Function ${prefix}RestartUnmark", "FunctionEnd"))
            assert not script.error and not script.files and not script.stack
            assert MARK not in ini.disk and "NUL=C:\\TEMP\\C.TMP" in ini.disk and "NUL=C:\\TEMP\\B.TMP" in ini.disk
    # A disk that takes no file, and a line that does not arrive, are told.
    for lost in (False, True):
        ini = Ini(other)
        script = Script(source, ini)
        script.refuse = not lost
        if lost:
            ini.write = lambda name, value: None
        script.run(body(source, "Function ${prefix}RestartMark", "FunctionEnd"))
        assert script.error and not script.held and not script.stack and ini.disk == [other]


def main():
    source = (SRC / "installer/setup_upgrade.nsh").read_text(encoding="ascii")
    check_queue(source)
    check_removal(source)
    # Without any one of the flushes the list is read or written wrong.
    places = [m.start() for m in re.finditer(re.escape(FLUSH.strip()), source)]
    regions = [source.index("Function UpgradeCheckRenameQueue"), source.index("Function UpgradeReadNtQueue"),
               source.index("!macro RemoveQueuedDrivers"), source.index("!macro QueueDriver")]
    places = [at for at in places if regions[0] < at < regions[1] or regions[2] < at < regions[3]]
    assert len(places) == 3, "one flush before the read, two around the deletions"
    for at in places:
        altered = source[:at] + "ClearErrors" + source[at + len(FLUSH.strip()):]
        try:
            check_queue(altered)
            check_removal(altered)
        except AssertionError:
            continue
        raise SystemExit("setup_rename_queue_test: a missing flush was not caught")
    redist = (SRC / "installer/setup_redist.nsh").read_text(encoding="ascii")
    check_mark(redist)
    places = [m.start() for m in re.finditer(re.escape(FLUSH.strip()), redist)]
    assert len(places) == 4, "the mark is written, and taken back, between two flushes"
    for at in places:
        try:
            check_mark(redist[:at] + "ClearErrors" + redist[at + len(FLUSH.strip()):])
        except AssertionError:
            continue
        raise SystemExit("setup_rename_queue_test: a missing flush around the mark was not caught")
    print("setup_rename_queue_test: PASS, 7 altered copies caught")
    return 0


if __name__ == "__main__":
    sys.exit(main())
