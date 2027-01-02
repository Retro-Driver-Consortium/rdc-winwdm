#!/usr/bin/env python3
"""Setup's reading of WININIT.INI (installer/setup_wininit.nsh, design record
0221) as a compiled program, while this test holds, writes, removes and
replaces the file.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time

INSTALLER = Path(__file__).resolve().parents[1] / "installer"
SOURCE = "setup_wininit.nsh"
# Each register comes back, nothing is left on the stack and the error flag is
# clear. AGAIN asks a second time in the same run.
PROGRAM = r'''Unicode false
Name "WININIT test"
OutFile "@EXE@"
RequestExecutionLevel user
SilentInstall silent
!include "@SOURCE@"
!insertmacro WininitCopyFunction ""
!macro Ask name
  Push "bottom"
  StrCpy $1 a1
  StrCpy $2 a2
  StrCpy $3 a3
  StrCpy $4 a4
  StrCpy $5 a5
  StrCpy $6 a6
  StrCpy $7 a7
  StrCpy $8 a8
  StrCpy $9 a9
  StrCpy $0 a0
  StrCpy $R0 b0
  StrCpy $R1 b1
  SetErrors
  Push "$EXEDIR\WININIT.INI"
  Call WininitCopy
  Pop $R9
  Pop $R8
  StrCpy $R7 clear
  IfErrors 0 +2
    StrCpy $R7 set
  StrCpy $R6 "$0$1$2$3$4$5$6$7$8$9$R0$R1"
  StrCpy $R5 $R9
  StrCmp $R9 "" +3
  StrCmp $R9 "none" +2
    StrCpy $R5 copy
  CopyFiles /SILENT "$R9" "$EXEDIR\${name}.OUT"
  FileOpen $R4 "$EXEDIR\${name}.TXT" w
  FileWrite $R4 "$R5|$R8|$R7|$R6"
  FileClose $R4
!macroend
Section
  !insertmacro Ask ONE
  IfFileExists "$EXEDIR\AGAIN" 0 done
  System::Call 'kernel32::GetTickCount() i .R3'
  !insertmacro Ask TWO
  System::Call 'kernel32::GetTickCount() i .R4'
  IntOp $R4 $R4 - $R3
  FileOpen $R3 "$EXEDIR\TIME.TXT" w
  FileWrite $R3 $R4
  FileClose $R3
  done:
SectionEnd
'''
LINES = b"[rename]\r\n" + b"".join(b"NUL=C:\\TEMP\\%04u.TMP\r\n" % i for i in range(1200))
KERNEL = ctypes.WinDLL("kernel32", use_last_error=True) if os.name == "nt" else None


def opened(path, access, share, disposition=3, flags=0x80):
    KERNEL.CreateFileW.restype = ctypes.c_void_p
    handle = KERNEL.CreateFileW(str(path), access, share, None, disposition, flags, None)
    return None if handle == ctypes.c_void_p(-1).value else handle


def closed(handle):
    KERNEL.CloseHandle(ctypes.c_void_p(handle))


class Rig:
    def __init__(self, folder, exe):
        self.folder = folder
        self.exe = folder / exe.name
        shutil.copyfile(exe, self.exe)
        self.ini = folder / "WININIT.INI"

    def start(self, data=None, again=False):
        for path in self.folder.iterdir():
            if path != self.exe:
                path.unlink()
        if data is not None:
            self.ini.write_bytes(data)
        if again:
            (self.folder / "AGAIN").touch()
        process = subprocess.Popen([str(self.exe), "/S"], cwd=self.folder)
        process.begin = time.monotonic()
        return process

    def answer(self, name="ONE"):
        kind, bottom, flag, registers = (self.folder / (name + ".TXT")).read_text().split("|")
        assert (bottom, flag, registers) == ("bottom", "clear", "a0a1a2a3a4a5a6a7a8a9b0b1"), (bottom, flag, registers)
        out = self.folder / (name + ".OUT")
        return out.read_bytes() if kind == "copy" else kind

    def ask(self, data=None, again=False):
        process = self.start(data, again)
        assert process.wait(30) == 0
        return self.answer()


def running(process, limit=30):
    """Whether it still runs; one that does not end fails the test."""
    if process.poll() is not None:
        return False
    if time.monotonic() - process.begin > limit:
        process.kill()
        raise AssertionError("the reading does not end")
    return True


def cases(rig):
    # Whole, whatever its length and its last line; a byte of zero too.
    for data in (b"[rename]\r\nNUL=C:\\A.TMP\r\n", b"x", LINES, b"[rename]\nNUL=C:\\A.TMP", b"a\0b"):
        assert rig.ask(data) == data, data[:40]
    assert rig.ask(b"") == b"", "an empty file is one"
    assert rig.ask(b"x" * 1048577) == "", "a file without end is not read"
    # No file: believed after the wait, and then at once.
    begin = time.monotonic()
    assert rig.ask(again=True) == "none" and rig.answer("TWO") == "none"
    assert time.monotonic() - begin >= 1.0, "no file is believed at once"
    assert int((rig.folder / "TIME.TXT").read_text()) < 900, "the second question waits as long again"
    # One that came after that and is being replaced at the second question is
    # not taken for none.
    process = rig.start(again=True)
    while running(process) and not (rig.folder / "ONE.TXT").exists():
        time.sleep(0.001)
    time.sleep(0.1)
    rig.ini.write_bytes(LINES)
    assert process.wait(30) == 0
    assert (rig.answer(), rig.answer("TWO")) == ("none", LINES), "a file that came back is taken for none"
    # One that another program keeps to itself: waited for, then not readable.
    process = rig.start(LINES)
    while (handle := opened(rig.ini, 0xC0000000, 0)) is None:
        pass
    assert process.wait(30) == 0
    early = rig.answer()
    closed(handle)
    assert early in ("", LINES)
    for hold, want in ((0.5, LINES), (3.0, "")):
        process = None
        rig.ini.write_bytes(LINES)
        handle = opened(rig.ini, 0xC0000000, 0)
        for name in ("ONE.TXT", "ONE.OUT"):
            (rig.folder / name).unlink(missing_ok=True)
        process = subprocess.Popen([str(rig.exe), "/S"], cwd=rig.folder)
        time.sleep(hold)
        closed(handle)
        assert process.wait(30) == 0
        assert rig.answer() == want, hold
    # A program that has it open to write, and shares it, is no hindrance: with
    # read sharing alone neither could open it beside the other.
    for path in rig.folder.glob("ONE.*"):
        path.unlink()
    handle = opened(rig.ini, 0xC0000000, 3)
    assert subprocess.run([str(rig.exe), "/S"], cwd=rig.folder).returncode == 0
    closed(handle)
    assert rig.answer() == LINES, "a file open for writing elsewhere is read"
    # Away for a moment, as while Windows puts a new file in its place.
    process = rig.start()
    time.sleep(0.5)
    (rig.folder / "WININIT.NEW").write_bytes(LINES)
    (rig.folder / "WININIT.NEW").rename(rig.ini)
    assert process.wait(30) == 0
    assert rig.answer() == LINES, "a file that comes back is read"


def flicker(rig):
    """A file in use that is away for a moment, again and again: "not there" is
    never the answer."""
    for _ in range(4):
        process = rig.start()
        while running(process):
            handle = opened(rig.ini, 0xC0000000, 0, 2, 0x04000000)      # gone when it is closed
            time.sleep(0.06)
            if handle is not None:
                closed(handle)
            time.sleep(0.1)
        assert rig.answer() != "none", "a file in use is taken for none"


def settles(rig):
    """A file that changes for more than a second and is then in use for a
    moment is read once it stands still; and one that is empty again and again
    is not taken for an empty one."""
    for path in rig.folder.glob("ONE.*"):
        path.unlink()
    rig.ini.write_bytes(b"first")
    process = subprocess.Popen([str(rig.exe), "/S"], cwd=rig.folder)
    begin, turn = time.monotonic(), 0
    while time.monotonic() - begin < 1.5:
        turn += 1
        rig.ini.write_bytes(b"%05u" % turn)
        time.sleep(0.005)
    handle = opened(rig.ini, 0xC0000000, 0, 2)
    time.sleep(0.2)
    closed(handle)
    rig.ini.write_bytes(LINES)
    assert process.wait(30) == 0
    assert rig.answer() == LINES, "a file that comes to rest is read"
    # One that is read and then taken away for good is not there.
    process = rig.start(b"first")
    begin = time.monotonic()
    while time.monotonic() - begin < 1.5:
        turn += 1
        rig.ini.write_bytes(b"%05u" % turn)
        time.sleep(0.005)
    rig.ini.unlink()
    assert process.wait(30) == 0
    assert rig.answer() == "none", "a file that is gone for good is waited for"
    process = rig.start(b"first")
    while running(process):
        rig.ini.write_bytes(b"")
        time.sleep(0.06)
        for _ in range(2):              # no two looks find the same
            turn += 1
            rig.ini.write_bytes(b"%05u" % turn)
            time.sleep(0.04)
    assert rig.answer() != b"", "a file that is cut again and again is taken for an empty one"


def writers(rig, rounds):
    """Another program writes and replaces the file all the time: it is never
    refused, and what Setup reads is one whole state of the file."""
    a, b = LINES, LINES.replace(b"TEMP", b"WORK").replace(b"0007.TMP\r\n", b"0007.TMP\r\nNUL=C:\\B.TMP\r\n")
    refused, stop = [], threading.Event()

    def write():
        turn = 0
        while not stop.is_set():
            turn += 1
            data = (a, b)[turn % 2]
            handle = opened(rig.ini, 0x40000000, 3)
            if handle is None:
                refused.append(ctypes.get_last_error())
            else:
                done = ctypes.c_uint32()
                half = len(data) // 2
                for part in (data[:half], data[half:]):
                    KERNEL.WriteFile(ctypes.c_void_p(handle), part, len(part), ctypes.byref(done), None)
                    time.sleep(0.001)
                KERNEL.SetEndOfFile(ctypes.c_void_p(handle))
                closed(handle)
            time.sleep(0.13)

    seen = {}
    for _ in range(rounds):
        process = rig.start(a)
        stop.clear()
        thread = threading.Thread(target=write)
        thread.start()
        code = process.wait(30)
        stop.set()
        thread.join()
        assert code == 0
        got = rig.answer()
        assert got in (a, b, ""), "a mixture of two states"
        seen[got == ""] = seen.get(got == "", 0) + 1
    assert not refused, ("a program could not write the file", refused[:3])
    assert seen.get(False), "no reading succeeded"
    return seen.get(False)


MUTANTS = (
    # (what is taken out, old, new)
    ("sharing for writing", "i 0x80000000, i 3, p 0, i 3, i 0", "i 0x80000000, i 1, p 0, i 3, i 0"),
    ("the wait for a file in use", "    StrCmp $2 32 0 copied\n", "    Goto copied\n"),
    ("the wait for a file that is not there", "      StrCmp $WininitNone 1 0 wait\n", "      Goto none\n"),
    ("the looks after one in use", "      IntCmp $R1 ${WININIT_READS} 0 copied\n", ""),
    ("the longer wait for one that changes", "    IntCmpU $3 ${WININIT_WAIT} copied pause copied\n", "    Goto copied\n"),
    ("the longer wait after a lock", "        IntOp $3 $3 / ${WININIT_MOVING}\n      late:\n", "      late:\n"),
    ("the empty readings in a row", "    compare:\n    StrCpy $8 0\n", "    compare:\n"),
    ("the second question's answer", "      StrCpy $WininitNone 1\n    none:", "    none:"),
    ("the second reading", "    StrCmp $5 0 another\n", "    Goto same\n"),
    ("the comparison", "    compared:\n    StrCmp $3 0 same\n", "    compared:\n    Goto same\n"),
    ("the later looks", "      IntCmp $R1 ${WININIT_AGAIN} none 0 none\n", "      Goto none\n"),
    ("a file that is gone for good", "      IntCmp $R1 ${WININIT_READS} 0 copied\n",
     "      StrCmp $7 0 0 copied\n      IntCmp $R1 ${WININIT_READS} 0 copied\n"),
    ("the limit", "    IntCmpU $2 ${WININIT_LIMIT} 0 0 close\n", ""),
    ("an empty file", "      StrCmp $8 ${WININIT_READS} same another\n", "      Goto another\n"),
)


def torn(rig):
    """A file that grows after the first reading: the later state counts."""
    process = rig.start(b"first")
    # The first reading comes after the plug-in folder is made; from then on
    # the state changes at each turn, so no two readings in a row agree.
    turn = 0
    while running(process):
        turn += 1
        try:
            rig.ini.write_bytes(b"%05u" % (turn % 100000))
        except PermissionError:
            raise AssertionError("a program could not write the file")
        time.sleep(0.005)
    return rig.answer()


def check(folder, exe, rounds):
    rig = Rig(folder, exe)
    cases(rig)
    flicker(rig)
    settles(rig)
    assert torn(rig) == "", "a file that never stands still is not read"
    return writers(rig, rounds)


def build(makensis, folder, name, source):
    (folder / (name + ".nsh")).write_text(source, encoding="ascii")
    (folder / (name + ".nsi")).write_text(
        PROGRAM.replace("@EXE@", name + ".exe").replace("@SOURCE@", name + ".nsh"), encoding="ascii")
    subprocess.run([makensis, "/V2", name + ".nsi"], cwd=folder, check=True, creationflags=subprocess.CREATE_NO_WINDOW)
    return folder / (name + ".exe")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compile-only", action="store_true")
    args = parser.parse_args()
    if os.name != "nt":
        print("setup_wininit_test: needs Windows, skipped")
        return 0
    makensis = shutil.which(os.environ.get("MAKENSIS", "makensis"))
    if not makensis:
        parser.error("makensis is required")
    source = (INSTALLER / SOURCE).read_text(encoding="ascii")
    with tempfile.TemporaryDirectory(prefix="setup-wininit-", ignore_cleanup_errors=True) as scratch:
        scratch = Path(scratch)
        programs = [build(makensis, scratch, "whole", source)]
        for number, (what, old, new) in enumerate(MUTANTS):
            assert source.count(old) == 1, what
            programs.append(build(makensis, scratch, "cut%u" % number, source.replace(old, new)))
        if args.compile_only:
            return 0
        for path in programs:
            (scratch / path.stem).mkdir()
        good = check(scratch / "whole", programs[0], 8)
        for path, (what, *_) in zip(programs[1:], MUTANTS):
            try:
                check(scratch / path.stem, path, 4)
            except AssertionError:
                continue
            raise SystemExit("setup_wininit_test: not caught: " + what)
    print("setup_wininit_test: PASS, %u readings beside a writer, %u altered copies caught" % (good, len(MUTANTS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
