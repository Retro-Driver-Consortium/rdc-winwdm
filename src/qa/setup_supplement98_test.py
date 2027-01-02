#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile and run DESKTOP Setup's 98-family supplement refresh (design
records 0177, section 6.2, and 0179, section 3.4) with the registry moved
under HKCU and the System folder in a scratch tree: the maintenance choice
to refresh, the comparison of the installed set with the kit's, the swap
under the second VxD name at every cut and failure, and the recovery that a
later run makes. At every cut StaticVxD must name a whole VxD.

Needs Windows and makensis; elsewhere it runs the source checks only."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
# A key of this run's own: two runs on one machine must not share it.
AGAIN = "Run Setup again before restarting Windows."
BASE = "Software\\WinwdmS98Test%d" % os.getpid()
VXDKEY = BASE + "\\VxD"
KIT = BASE + "\\Kit"


def image(tag):
    """A detector: 1024 bytes that begin as every kit's do."""
    return (b"MZ" + bytes(58) + (64).to_bytes(4, "little") + b"PE\0\0" + tag).ljust(1024, b"\0")


NEW = {"WKW120.VXD": b"new vxd " * 50, "WKW120.SYS": b"new sys " * 40,
       "WKW1209.SYS": b"new probe " * 30, "WKD00013.SYS": image(b"new detector a "),
       "WKD00043.SYS": image(b"new detector b "), "RDCCNG.SYS": b"new cng " * 20}
# The real kit packs some 130 detectors; the listing must not depend on a
# Setup string's length.
NEW.update({"WKD%05d.SYS" % n: image(b"new detector %d " % n) for n in range(100, 240)})
OLD = {"WKW120.VXD": b"old vxd " * 50, "WKW120.SYS": b"old sys " * 40,
       "WKW1209.SYS": b"old probe " * 30, "WKD00013.SYS": image(b"old detector a "),
       "WKD00043.SYS": image(b"old detector b ")}
OLD.update({"WKD%05d.SYS" % n: image(b"old detector %d " % n) for n in range(100, 240)})
# Cut points in Refresh98Supplement, after: 1 the second VxD written, 2 it is
# named and flushed, 3 the first rename, 4 the second rename, 5 Wdm600Files,
# 6 the folder named again, 7 WKW120.OLD removed. Removal cases run the
# uninstaller's Remove98Supplement with either name registered.
CUTS = range(1, 8)
# Injected failures in Refresh98Supplement: the first four in front of the
# operations sources() lists, in that order.
FAULTS = ("name", "rename1", "rename2", "record", "nameback", "nameflush")

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "supplement 98 test"
OutFile "s98.exe"
RequestExecutionLevel user
SilentInstall silent
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WordFunc.nsh"
!define L98ME
!define ARP "Software\WinwdmS98Test\Kit"
!define W120VXD "Software\WinwdmS98Test\VxD"
@SIDE@
!define UPGRADE_HROOT_HANDLE 0x80000001
Var Approximate
Var Wdm120Refresh
Var Wdm120ExtraOk
Var Wdm120Resume
Var W120Find
Var W120Data
Var Wdm120Damaged
Var SetupComponentFailed
Var SetupFlushStatus
Var TestStop
Var TestFault
Var TestFlush
Var TestOp
Var TestWho
Var RegistryFlushBad
Var Wdm120SideWas
Var Drive9xFlushed
; DOS for Drive9xCall: $4 is the register block. /FAULT=dos:<cx>,<cx> refuses those calls with error 5.
Function TestDos
  Push $0
  Push $1
  Push $6
  System::Call '*$4(i .r0, i .r1, i .r2, i .r5, i, i, i .r6)'
  FileOpen $TestWho "$EXEDIR\drive.txt" a
  FileSeek $TestWho 0 END
  IntFmt $0 "%x" $0
  IntFmt $2 "%x" $2
  IntFmt $5 "%x" $5
  ; What has which name by now.
  StrCpy $R9 ""
  IfFileExists "$EXEDIR\WINWDM\WKW120S.O15" 0 +2
    StrCpy $R9 " side.O15"
  IfFileExists "$EXEDIR\WINWDM\WKW120S.VXD" 0 +2
    StrCpy $R9 "$R9 side"
  FileWrite $TestWho "$5 $0 $2 $1 $6$R9$\r$\n"
  FileClose $TestWho
  StrCpy $1 $TestFault 4
  ${If} $1 == "dos:"
    StrCpy $1 $TestFault "" 4
    ClearErrors
    ${WordFind} ",$1," "," "E/$2" $0
    IfErrors granted
    System::Call '*$4(i, i, i, i 5, i, i, i 1)'
    Goto answered
  ${ElseIf} $TestFault == "drive"
    System::Call '*$4(i, i, i, i 5, i, i, i 1)'
    Goto answered
  ${EndIf}
  granted:
  System::Call '*$4(i, i, i, i, i, i, i 0)'
  answered:
  ClearErrors
  Pop $6
  Pop $1
  Pop $0
  Push 0
  StrCpy $2 1
FunctionEnd
!macro S98Point n
  ${If} $TestStop == "${n}"
    System::Call 'kernel32::ExitProcess(i 9)'
  ${EndIf}
!macroend
; In front of one write or rename: it is skipped and the error flag set, so
; that Setup's own check after it is what runs.
!macro S98Fault name
  StrCmp $TestFault "${name}" 0 +3
    SetErrors
    Goto +2
!macroend
; In front of one FlushSetupKey: its RegFlushKey then gives a failure.
!macro S98FlushFault name
  ${If} $TestFault == "${name}"
    StrCpy $TestFlush 1
  ${EndIf}
!macroend
@MACROS@
@FUNCTIONS@
Function .onInit
  ${GetParameters} $0
  ${GetOptions} $0 "/STOP=" $TestStop
  ${GetOptions} $0 "/FAULT=" $TestFault
  ${GetOptions} $0 "/APPROX=" $Approximate
  ${GetOptions} $0 "/OP=" $TestOp
  ; Not the kit's fixed folder, as a copied uninstaller has it.
  StrCpy $INSTDIR "$EXEDIR\System"
FunctionEnd
Section
  ${If} $TestOp == "recover"
    Call Recover98Supplement
    FileOpen $0 "$EXEDIR\result.txt" w
    FileWrite $0 "recover|done"
    FileClose $0
    Return
  ${EndIf}
  ${If} $TestOp == "look"
    Call TestLook
    FileOpen $1 "$EXEDIR\result.txt" w
    FileWrite $1 "look|$0"
    FileClose $1
    Return
  ${EndIf}
  ${If} $TestOp == "taken"
    StrCpy $INSTDIR "$EXEDIR\WINWDM"
    Call KitFolderTaken
    FileOpen $1 "$EXEDIR\result.txt" w
    FileWrite $1 "taken|$0"
    FileClose $1
    Return
  ${EndIf}
  ${If} $TestOp == "drive"
    StrCpy $1 "one"
    StrCpy $2 "two"
    StrCpy $5 "five"
    StrCpy $4 "done"
    !insertmacro FlushSetupDrive9x "C:\WINDOWS\SYSTEM" drive_failed
    Goto drive_told
    drive_failed:
    StrCpy $4 "$4,failed"
    drive_told:
    FileOpen $0 "$EXEDIR\result.txt" w
    FileWrite $0 "drive|$1,$2,$4,$5"
    FileClose $0
    Return
  ${EndIf}
  ${If} $TestOp == "remove"
    Call Remove98Supplement
    FileOpen $0 "$EXEDIR\result.txt" w
    IfErrors 0 +3
      FileWrite $0 "remove|failed"
      Goto +2
    FileWrite $0 "remove|done"
    FileClose $0
    Return
  ${EndIf}
  @MAINTENANCE@
  StrCpy $RegistryFlushBad ""
  Call CheckName
  ${If} $RegistryFlushBad != ""
    SetErrorLevel 2
    Abort
  ${EndIf}
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "done|$Wdm120Refresh|$Wdm120Damaged"
  FileClose $0
SectionEnd
'''


def block(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at) + len(end)]


def function(source, name):
    match = re.search(r"^Function " + re.escape(name) + r"\n.*?^FunctionEnd\n", source, re.M | re.S)
    if not match:
        raise RuntimeError("Missing " + name)
    return match.group()


def macro(source, name):
    return block(source, "!macro " + name + " ", "!macroend\n")


def replace_one(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError("expected one %r" % old)
    return text.replace(old, new)


def sources():
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii").replace("\r\n", "\n")
    refresh = function(desktop, "Refresh98Supplement")
    for after, n in (('  refresh_side_whole:\n', 1),
                     ('  !insertmacro FlushSetupKey "System" refresh_unnamed\n', 2),
                     ('  Rename "$SYSDIR\\WKW120" "$SYSDIR\\WKW120.OLD"\n  IfErrors refresh_unnamed\n', 3),
                     ('  Rename "$SYSDIR\\WKW120.NEW" "$SYSDIR\\WKW120"\n  IfErrors refresh_restore\n', 4),
                     ('  WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1\n  IfErrors refresh_swap_back\n', 5),
                     ('  !insertmacro FlushSetupKey "System" refresh_new_live\n', 6),
                     ('  Call Discard98Supplement\n', 7)):
        refresh = replace_one(refresh, after, after + "  !insertmacro S98Point %d\n" % n)
    side_write = '  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"\n  IfErrors refresh_unnamed\n'
    refresh = replace_one(refresh, side_write, side_write + "  !insertmacro S98Point 8\n")
    first = '  Rename "$SYSDIR\\WKW120" "$SYSDIR\\WKW120.OLD"\n  IfErrors refresh_unnamed\n'
    refresh = replace_one(refresh, first + "  !insertmacro S98Point 3\n",
                          first + "  !insertmacro S98Point 3\n  ${If} $Wdm120Resume == 1\n"
                          "    !insertmacro S98Point 9\n  ${EndIf}\n")
    for line, name in zip((
            '  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"\n',
            '  Rename "$SYSDIR\\WKW120" "$SYSDIR\\WKW120.OLD"\n',
            '  Rename "$SYSDIR\\WKW120.NEW" "$SYSDIR\\WKW120"\n',
            '  WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1\n'), FAULTS[:4]):
        # At a line's start: the retry's own write of the second name is indented further.
        refresh = replace_one(refresh, "\n" + line, "\n  !insertmacro S98Fault %s\n" % name + line)
    back = '  ; Until that name is on disk the second file stays.\n  ClearErrors\n'
    refresh = replace_one(refresh, back, back + "  !insertmacro S98Fault nameback\n")
    # The retry that names the second file again: its write, then its flush.
    again = '    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"\n    IfErrors refresh_resume_failed\n'
    refresh = replace_one(refresh, again, "    !insertmacro S98Fault again\n" + again +
                          "    !insertmacro S98FlushFault againflush\n")
    # The name written but its flush failed: the second file must stay.
    written = ('  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n'
               '  IfErrors refresh_new_live\n')
    refresh = replace_one(refresh, written, written + "  !insertmacro S98FlushFault nameflush\n")
    # Recovery's own naming of the folder: its write and its flush.
    recover = function(desktop, "Recover98Supplement")
    named = ('  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"\n  IfErrors recover_unnamed\n')
    recover = replace_one(recover, named, "  !insertmacro S98Fault recname\n" + named +
                          "  !insertmacro S98FlushFault recflush\n")
    current = replace_one(function(desktop, "Supplement98Current"), '  SetOutPath "$INSTDIR"\n  IfErrors current_done\n',
                          '  SetOutPath "$INSTDIR"\n  ${If} $TestFault == "extract"\n    SetErrors\n  ${EndIf}\n'
                          '  IfErrors current_done\n')
    remover = block(desktop, "!macro DefineRemove98Supplement prefix\n", "!macroend\n")
    remover = remover.replace("!macro DefineRemove98Supplement prefix\n", "").replace("!macroend\n", "")
    remover = remover.replace("${prefix}", "").replace("i 0x80000002", "i 0x80000001")
    discard = block(desktop, "!macro Discard98SupplementFunction prefix\n", "!macroend\n").split("\n", 1)[1]
    remover = discard.replace("!macroend\n", "").replace("${prefix}", "") + remover
    # The flush beside a second file left over, before the refresh deletes it.
    old = '  refresh_side_old:\n'
    refresh = replace_one(refresh, old, old + "  !insertmacro S98FlushFault sideold\n")
    # The second name's flush in a run that finds it over a set not whole.
    kept = '  StrCpy $Wdm120Resume 1\n  ; The second name must be the one on disk before a folder moves. If it\n'
    refresh = replace_one(refresh, kept, kept.replace("Resume 1\n",
                          "Resume 1\n  !insertmacro S98FlushFault resumeflush\n"))
    functions = (function(desktop, "AppendSetupLog") + remover + refresh + recover + current + function(desktop, "Supplement98First") +
                 function(desktop, "Supplement98Step") + function(desktop, "Supplement98Ours") + function(desktop, "Report98Left") +
                 function(desktop, "SameFiles") + function(desktop, "SameFilesByByte"))
    flush = "  System::Call 'advapi32::RegFlushKey(i r3) i .r2'\n"
    # VWIN32 is not there on the host: each call goes to a DOS of the test's own, which notes the registers.
    drive9x = block(desktop, "!macro Drive9xFunctions prefix\n", "!macroend\n").split("\n", 1)[1]
    drive9x = drive9x.replace("!macroend\n", "").replace("${prefix}", "")
    drive9x = replace_one(drive9x, "  ${If} ${IsNT}\n", "  ${If} 1 == 0\n")
    drive9x = replace_one(drive9x, 'kernel32::CreateFileA(t "\\\\.\\VWIN32", i 0, i 0, p 0, i 0, i 0x04000000, p 0) p .r3 ?e',
                          "kernel32::GetCurrentProcessId() p .r3 ?e")
    drive9x = replace_one(drive9x, "    drive_close:\n    System::Call 'kernel32::CloseHandle(p r3)'\n", "    drive_close:\n")
    # Nothing waits for the next start of Windows: then the name could still be on the disk.
    assert "/REBOOTOK" not in drive9x
    call = replace_one(macro(desktop, "Drive9xCall"),
                       "  System::Call 'kernel32::DeviceIoControl(p r3, i 1, p r4, i 28, p r4, i 28, *i 0, p 0) i .r2 ?e'\n",
                       "  Call TestDos\n")
    functions = drive9x + function(desktop, "PlaceVxd") + functions
    # The last check of the real Setup, for the supplement's name.
    check = function(desktop, "CheckRegistry9x")
    at = check.index('    ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"\n')
    check = check[at:check.index('    !insertmacro CheckSetupValue9x DWORD "${ARP}" "Wdm120Supplement" 1\n', at)]
    # The look at a folder that no record names, of a new installation.
    section = desktop[desktop.index('    IfFileExists "$SYSDIR\\WKW120\\*.*" 0 w120_clear\n'):]
    look = section[:section.index("    w120_clear:\n")]
    functions += ("Function TestLook\n" + look + '  w120_clear:\n  StrCpy $0 "clear"\n  Return\n  w120_found:\n  StrCpy $0 "found"\nFunctionEnd\n'
                  + function(desktop, "KitFolderTaken"))
    functions += "Function CheckName\n" + check + "  verified:\nFunctionEnd\n"
    drive_check = macro(desktop, "CheckSetupValue9x")
    drive = call + macro(desktop, "FlushSetupDrive9x") + drive_check
    macros = replace_one(macro(desktop, "FlushSetupPath"), "${IfNot} ${IsNT}", "${If} 1 == 1") + macro(
        desktop, "FlushSetupHandle") + drive + replace_one(
        macro(desktop, "FlushSetupKey"), flush, flush +
        "  ${If} $TestFlush == 1\n    StrCpy $2 5\n    StrCpy $TestFlush 0\n  ${EndIf}\n")
    start = desktop.index("      Call Recover98Supplement\n      ; A supplement placed by an earlier kit")
    maintenance = desktop[start:desktop.index("          Abort\n        ${EndIf}\n        SetRebootFlag true\n      ${EndIf}\n", start)]
    maintenance += "          Abort\n        ${EndIf}\n        SetRebootFlag true\n      ${EndIf}\n"
    maintenance = replace_one(maintenance, "          Abort\n        ${EndIf}\n        SetRebootFlag true\n      ${EndIf}\n",
                              '          FileOpen $0 "$EXEDIR\\damaged.txt" w\n          FileWrite $0 $Wdm120Damaged\n'
                              "          FileClose $0\n          Abort\n        ${EndIf}\n        SetRebootFlag true\n      ${EndIf}\n")
    text = macros + "\0" + functions + "\0" + maintenance
    text = text.replace("$SYSDIR", "$EXEDIR\\System").replace("$WINDIR", "$EXEDIR").replace("HKLM", "HKCU")
    # makensis on Windows reads File paths with backslashes only (check_nsis.py).
    text = re.sub(r'"(/oname=[^"]*" ")?\.\./build/([^"]*)"',
                  lambda m: '"' + (m[1] or "") + "..\\build\\" + m[2].replace("/", "\\") + '"', text)
    text = text.replace('FlushSetupKey "System"', 'FlushSetupKey "' + BASE + '"')
    return text.split("\0")


def source_checks(desktop):
    remover = block(desktop, "!macro DefineRemove98Supplement prefix", "!macroend\n")
    assert 'StrCmp $0 "${W120SIDE}" start_removal' in remover
    assert 'Delete "${W120SIDE}"' in remover
    unregistered = remover.index("  unregistered:\n")
    assert remover.index('!insertmacro FlushSetupKey "System" failed', unregistered) < remover.index(
        'Delete "$SYSDIR\\WKW120\\WKW120.VXD"')
    refresh = function(desktop, "Refresh98Supplement")
    # A silent run shows no message: each supplement stop writes its text to
    # Setup's log first.
    stops = re.findall(r'^ +MessageBox MB_OK\|MB_ICONSTOP ("Setup could not [^\n]*WDM supplement[^\n]*") /SD IDOK$',
                       desktop, re.M)
    assert len(stops) == 8
    for text in set(stops):
        assert len(re.findall(r"^ +Push " + re.escape(text) + r"\n +Call AppendSetupLog\n +MessageBox MB_OK\|MB_ICONSTOP "
                              + re.escape(text), desktop, re.M)) == stops.count(text), text
    # A folder's name that cannot be flushed beside the second file stops recovery.
    recover = function(desktop, "Recover98Supplement")
    assert recover.count('  !insertmacro FlushSetupKey "System" recover_unnamed\n') == 1
    unnamed = recover[recover.index("  recover_unnamed:\n"):recover.index("  recover_done:\n")]
    assert "    SetErrorLevel 2\n" in unnamed and "Run Setup again before restarting Windows." in unnamed
    assert recover.count('FlushSetupKey "System"') == 1
    # A registry copy of a start since the cut can name the second file.
    assert "Delete " not in recover
    # A name that may not reach the disk ends in the warning to run Setup again.
    assert ('  StrCpy $Wdm120Resume 1\n  ; The second name must be the one on disk before a folder moves. If it\n'
            '  ; cannot be flushed, Setup must run again before Windows restarts.\n'
            '  !insertmacro FlushSetupKey "System" refresh_resume_failed\n  Goto refresh_stage\n') in refresh
    assert ('    IfErrors refresh_resume_failed\n    StrCpy $Wdm120Resume 1\n'
            '    !insertmacro FlushSetupKey "System" refresh_resume_failed\n    Goto refresh_stage\n') in refresh
    assert '  refresh_side_old:\n  !insertmacro FlushSetupKey "System" refresh_resume_failed\n  refresh_stage:\n' in refresh
    side = refresh.rindex('WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"')
    assert refresh.index("  Call PlaceVxd\n") < side
    # The order of the swap: both renames, the drive, the folder's name, and only then the old files.
    steps = ['Rename "$SYSDIR\\WKW120" "$SYSDIR\\WKW120.OLD"', 'Rename "$SYSDIR\\WKW120.NEW" "$SYSDIR\\WKW120"',
             '!insertmacro FlushSetupDrive9x "$SYSDIR" refresh_kept',
             '"StaticVxD" "$SYSDIR\\WKW120\\WKW120.VXD"', "Call Discard98Supplement"]
    at = [refresh.index(step) for step in steps]
    assert at == sorted(at), at
    whole = recover.index("  recover_live_whole:\n")
    assert whole < recover.index('!insertmacro FlushSetupDrive9x "$SYSDIR" recover_end') < recover.index("Call Discard98Supplement")
    assert side < refresh.index('Rename "$SYSDIR\\WKW120" "$SYSDIR\\WKW120.OLD"')
    print("setup_supplement98_test: source checks passed")


class Rig:
    def __init__(self, scratch):
        import winreg
        self.winreg = winreg
        self.scratch = scratch
        self.system = scratch / "System"

    def drop(self, path=BASE):
        winreg = self.winreg
        try:
            key = winreg.OpenKey(winreg.HKEY_CURRENT_USER, path, 0, winreg.KEY_ALL_ACCESS)
        except FileNotFoundError:
            return
        while True:
            try:
                child = winreg.EnumKey(key, 0)
            except OSError:
                break
            self.drop(path + "\\" + child)
        winreg.CloseKey(key)
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, path)

    def set(self, path, name, value):
        winreg = self.winreg
        key = winreg.CreateKey(winreg.HKEY_CURRENT_USER, path)
        kind = winreg.REG_DWORD if isinstance(value, int) else winreg.REG_SZ
        winreg.SetValueEx(key, name, 0, kind, value)
        winreg.CloseKey(key)

    def get(self, path, name):
        winreg = self.winreg
        try:
            key = winreg.OpenKey(winreg.HKEY_CURRENT_USER, path)
            try:
                return winreg.QueryValueEx(key, name)[0]
            finally:
                winreg.CloseKey(key)
        except FileNotFoundError:
            return None

    def folder(self):
        return str(self.system / "WKW120" / "WKW120.VXD")

    def side(self):
        return str(self.scratch / "WINWDM" / "WKW120S.VXD")

    def put_side(self, data):
        Path(self.side()).parent.mkdir(exist_ok=True)
        Path(self.side()).write_bytes(data)

    def reset(self, files=OLD, wdm600=1):
        self.drop()
        if self.system.exists():
            shutil.rmtree(self.system)
        shutil.rmtree(Path(self.side()).parent, ignore_errors=True)
        live = self.system / "WKW120"
        live.mkdir(parents=True)
        if files is None:
            live.rmdir()
        for leaf, data in (files or {}).items():
            (live / leaf).write_bytes(data)
        self.set(VXDKEY, "StaticVxD", self.folder())
        if wdm600 is not None:
            self.set(KIT, "Wdm600Files", wdm600)

    def run(self, stop="", fault="", approx=2, op=""):
        result = self.scratch / "result.txt"
        result.unlink(missing_ok=True)
        args = [str(self.scratch / "s98.exe"), "/APPROX=%d" % approx]
        if stop:
            args.append("/STOP=%s" % stop)
        if fault:
            args.append("/FAULT=%s" % fault)
        if op:
            args.append("/OP=%s" % op)
        # A TEMP of its own: two installers that make their plug-in folder in
        # one TEMP at the same moment can end up in the same folder.
        temp = self.scratch / "temp"
        temp.mkdir(exist_ok=True)
        (temp / "WINWDM-SETUP.LOG").unlink(missing_ok=True)
        run = subprocess.run(args, cwd=self.scratch, timeout=60, env=dict(os.environ, TEMP=str(temp), TMP=str(temp)))
        return run.returncode, result.read_text(encoding="ascii") if result.is_file() else None

    def logged(self, text):
        """The last run was silent: its message must be in Setup's log."""
        log = self.scratch / "temp" / "WINWDM-SETUP.LOG"
        return log.is_file() and text in log.read_text(encoding="ascii")

    def damaged(self):
        return (self.scratch / "damaged.txt").read_text(encoding="ascii")

    def live(self, folder="WKW120"):
        path = self.system / folder
        return {p.name: p.read_bytes() for p in path.iterdir()} if path.is_dir() else None

    def named_whole(self):
        """StaticVxD names an existing VxD whose bytes are one of the two sets'."""
        named = self.get(VXDKEY, "StaticVxD")
        if named not in (self.folder(), self.side()):
            return False
        path = Path(named)
        return path.is_file() and path.read_bytes() in (OLD["WKW120.VXD"], NEW["WKW120.VXD"])

    def settled(self, files=NEW):
        return (self.get(VXDKEY, "StaticVxD") == self.folder() and self.live() == files and
                not (self.system / "WKW120.OLD").exists() and not (self.system / "WKW120.NEW").exists() and
                (not Path(self.side()).exists() or self.named_whole()))

    def side_kept(self):
        return Path(self.side()).is_file()


def compile_program(makensis, scratch):
    build = scratch / "build"
    (build / "W120").mkdir(parents=True)
    (build / "detect").mkdir()
    for leaf, data in NEW.items():
        target = build / (leaf if leaf in ("WKW120.VXD", "RDCCNG.SYS") else ("detect/" + leaf if leaf.startswith("WKD")
                                                             else "W120/" + leaf))
        target.write_bytes(data)
    macros, functions, maintenance = sources()
    # Setup's own definition of the second name, its folders moved as above.
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    side, = re.findall(r"^!define W120SIDE .*$", desktop, re.M)
    side = side.replace("$SYSDIR", "$EXEDIR\\System").replace("$WINDIR", "$EXEDIR")
    program = (PROGRAM.replace("Software\\WinwdmS98Test", BASE).replace("@SIDE@", side).replace("@MACROS@", macros).replace("@FUNCTIONS@", functions)
               .replace("@MAINTENANCE@", maintenance))
    work = scratch / "nsis"
    work.mkdir()
    (work / "s98.nsi").write_text(program, encoding="ascii", newline="\r\n")
    run = subprocess.run([makensis, "/V2", "s98.nsi"], cwd=work, capture_output=True, text=True,
                         creationflags=subprocess.CREATE_NO_WINDOW)
    if run.returncode:
        raise RuntimeError("makensis failed:\n" + run.stdout[-3000:] + run.stderr[-3000:])
    shutil.move(str(work / "s98.exe"), str(scratch / "s98.exe"))


def cases(rig):
    count = 0
    # Comparison: this kit's set is left alone, at 6.00 and below.
    for approx in (1, 2):
        rig.reset(NEW)
        assert rig.run(approx=approx) == (0, "done|0|"), approx
        assert rig.settled(), approx
        count += 1
    # A staging folder that cannot be cleared, with the second file the only
    # VxD: that file is named first, and the run warns.
    rig.reset(None)
    rig.put_side(NEW["WKW120.VXD"])
    (rig.system / "WKW120.NEW").mkdir()
    stuck = rig.system / "WKW120.NEW" / "stuck"
    stuck.write_bytes(b"x")
    with held(str(stuck)):
        assert rig.run()[0] == 2 and rig.damaged() == "3" and rig.logged(AGAIN)
        assert rig.get(VXDKEY, "StaticVxD") == rig.side() and Path(rig.side()).is_file()
    assert rig.run() == (0, "done|1|") and rig.settled()
    count += 1
    # Recovery that cannot name the folder, or not surely on disk: exit code 2
    # and the second file kept; the next run finishes.
    for fault in ("recname", "recflush"):
        rig.reset(NEW)
        rig.put_side(NEW["WKW120.VXD"])
        rig.set(VXDKEY, "StaticVxD", rig.side())
        assert rig.run(fault=fault) == (2, None) and rig.logged(AGAIN), fault
        assert rig.named_whole() and Path(rig.side()).is_file() and rig.live() == NEW, fault
        assert (rig.get(VXDKEY, "StaticVxD") == rig.side()) == (fault == "recname"), fault
        assert rig.run() == (0, "done|0|") and rig.settled() and rig.side_kept(), fault
        count += 1
    # The folder's name beside a second file and a set to replace: when that
    # name cannot be flushed, both sets stay and the run warns.
    rig.reset(OLD)
    rig.put_side(NEW["WKW120.VXD"])
    assert rig.run(fault="sideold")[0] == 2 and rig.damaged() == "3" and rig.logged(AGAIN)
    assert rig.live() == OLD and Path(rig.side()).read_bytes() == NEW["WKW120.VXD"]
    assert rig.get(VXDKEY, "StaticVxD") == rig.folder()
    assert rig.run() == (0, "done|1|") and rig.settled() and not rig.logged("Setup could not")
    assert rig.side_kept()
    count += 1
    # A set that cannot be compared is replaced by this kit's.
    rig.reset(dict(NEW, **{"README.TXT": b"a user's note"}))
    assert rig.run(approx=1, fault="extract") == (0, "done|1|") and rig.settled(dict(NEW, **{"README.TXT": b"a user's note"}))
    count += 1
    # A file there that is no kit's does not make a refresh, and stays.
    rig.reset(dict(NEW, **{"README.TXT": b"a user's note"}))
    assert rig.run(approx=1) == (0, "done|0|") and rig.live()["README.TXT"] == b"a user's note"
    count += 1
    # A refresh, a recovery and a removal keep what others put into the folder
    # (issue 0045), a folder and a name near the kit's too.
    notes = {"README.TXT": b"a user's note", "WKW120.BAK": b"a copy", "WKDNOTE.TXT": b"text", "WKDNOTE.SYS": b"a user's", "WKD00777.SYS": b"a detector's name only", "WKD notes.system": b"its short name is one of a detector", "WKDLONGNAME.SYS": b"long too", "A LONG NAME.DAT": b"long"}
    def own(folder):
        return {p.name: p.read_bytes() for p in (rig.system / folder).iterdir() if p.is_file()}
    for how in ("refresh", "recover", "remove", "remove2"):
        old, new = dict(OLD, **notes), dict(NEW, **notes)
        rig.reset(old if how == "refresh" else NEW)
        other = rig.system / ("WKW120" if how == "refresh" else "WKW120.OLD")
        if how != "refresh":
            other.mkdir()
            for leaf, data in (notes if how == "remove2" else old).items():
                (other / leaf).write_bytes(data)
        (other / "SUB").mkdir()
        (other / "SUB" / "WKD00001.SYS").write_bytes(b"another's")
        if how.startswith("remove"):
            rig.set(KIT, "Wdm120Supplement", 1)
            assert rig.run(op="remove") == (0, "remove|done"), how
            assert own("WKW120") == notes, how
        else:
            assert rig.run() == (0, "done|%d|" % (how == "refresh")), how
            assert own("WKW120") == new, (how, sorted(own("WKW120")))
        assert (rig.system / "WKW120" / "SUB" / "WKD00001.SYS").read_bytes() == b"another's", how
        assert not (rig.system / "WKW120.OLD").exists() and not (rig.system / "WKW120.NEW").exists(), how
        count += 1
    # The registers of the lock and of the unlock, by either call, and what a refusal leads to.
    told = rig.scratch / "drive.txt"
    could_not, not_back = "Setup: drive C: could not be flushed (error 5).", "Setup: the lock on drive C: could not be given back (error 5)."
    lock, unlock = "440d 103 %s 1 1", "440d 3 %s 0 1"
    for refused, calls, good in (("", (lock % "484a", unlock % "486a"), 1),
                                 ("dos:484a", (lock % "484a", lock % "84a", unlock % "86a"), 1),
                                 ("dos:486a", (lock % "484a", unlock % "486a", unlock % "86a"), 1),
                                 ("dos:486a,86a", (lock % "484a", unlock % "486a", unlock % "86a"), 1),
                                 ("dos:484a,84a", (lock % "484a", lock % "84a"), 0)):
        told.unlink(missing_ok=True)
        # No register is lost.
        assert rig.run(op="drive", fault=refused) == (0, "drive|one,two,done%s,five" % ("" if good else ",failed")), refused
        assert tuple(line.split(" side")[0] for line in told.read_text(encoding="ascii").splitlines()) == calls, refused
        assert rig.logged(could_not) == (not good) and rig.logged(not_back) == (refused == "dos:486a,86a"), refused
        count += 1
    # The folder's name and the old set go only after the flush (issue 0044): without it the second name, the new
    # set and the old one stay, Setup's last check takes the second name, and the next run finishes.
    rig.reset(dict(OLD, **notes))
    assert rig.run(fault="drive") == (0, "done|1|")
    assert rig.get(VXDKEY, "StaticVxD") == rig.side() and Path(rig.side()).read_bytes() == NEW["WKW120.VXD"]
    assert own("WKW120") == NEW and own("WKW120.OLD") == dict(OLD, **notes)
    assert rig.run(fault="drive") == (0, "done|0|") and rig.get(VXDKEY, "StaticVxD") == rig.side() and rig.named_whole()
    # The old set is not touched before the drive is flushed.
    assert own("WKW120") == NEW and own("WKW120.OLD") == dict(OLD, **notes)
    assert rig.run() == (0, "done|0|") and rig.settled(dict(NEW, **notes))
    count += 1
    # A file both folders have: the older one gets a name of its own.
    rig.reset(dict(NEW, **{"README.TXT": b"newer"}))
    (rig.system / "WKW120.OLD").mkdir()
    (rig.system / "WKW120.OLD" / "README.TXT").write_bytes(b"older")
    (rig.system / "WKW120" / "README.TXT.1").write_bytes(b"oldest")
    assert rig.run(op="recover") == (0, "recover|done") and not (rig.system / "WKW120.OLD").exists()
    assert own("WKW120") == dict(NEW, **{"README.TXT": b"newer", "README.TXT.1": b"oldest", "README.TXT.2": b"older"})
    count += 1
    # A set that is not this kit's is refreshed at any level: one byte, a
    # missing detector, an extra file, and an earlier kit's 6.00 marker.
    changed = dict(NEW, **{"WKW120.SYS": NEW["WKW120.SYS"][:-1] + b"X"})
    missing = {k: v for k, v in NEW.items() if k != "WKD00043.SYS"}
    extra = dict(NEW, **{"WKD99999.SYS": image(b"stale")})
    novxd = {k: v for k, v in OLD.items() if k != "WKW120.VXD"}
    for files, approx, marker in ((OLD, 2, 1), (OLD, 1, 1), (changed, 2, 1), (missing, 1, 1),
                                  (extra, 2, 1), (NEW, 2, None), (novxd, 1, 1), ({}, 2, 1), (None, 2, 1)):
        rig.reset(files, marker)
        assert rig.run(approx=approx) == (0, "done|1|"), (files is OLD, approx, marker)
        assert rig.settled() and not rig.side_kept() and rig.get(KIT, "Wdm600Files") == 1
        count += 1
    # A detector's name on something else is no reason to replace the set.
    rig.reset(dict(NEW, **{"WKD99999.SYS": b"another's"}))
    assert rig.run() == (0, "done|0|") and rig.live()["WKD99999.SYS"] == b"another's"
    count += 1
    # An older second file is given up by its name first: a .O15 of Setup's goes, another's stays.
    def vxd(module, at=64, names=0x60):
        header = b"LE".ljust(0x58, b"\0") + names.to_bytes(4, "little")
        return ((b"MZ" + bytes(58) + at.to_bytes(4, "little")).ljust(at, b"\0") + header.ljust(names, b"\0") + b"\6" + module).ljust(5000, b"\0")
    for held_name, gone in ((None, 1), (vxd(b"WKW120"), 1), (vxd(b"WDMKIT"), 1), (b"another's", 0), (vxd(b"OTHERS"), 0)):
        rig.reset(OLD)
        rig.put_side(OLD["WKW120.VXD"])
        aside = Path(rig.side()).with_suffix(".O15")
        if held_name:
            aside.write_bytes(held_name)
        told.unlink(missing_ok=True)
        assert rig.run() == (0, "done|1|") and rig.settled() and rig.side_kept()
        assert Path(rig.side()).read_bytes() == NEW["WKW120.VXD"]
        assert aside.exists() == (not gone) and (gone or aside.read_bytes() == held_name)
        assert [p.name for p in aside.parent.iterdir() if p != aside] == ["WKW120S.VXD"]
        first = told.read_text(encoding="ascii").splitlines()
        # The old file without its name, then the new one with it.
        assert first[0].split(" ")[5:] == ["side.O15"] and first[2].split(" ")[-1] == "side", first
        count += 1
    # Where the drive is not flushed, nothing is deleted: the old name can still be on the disk, for the same file.
    rig.reset(OLD)
    rig.put_side(vxd(b"WKW120"))
    assert rig.run(fault="drive") == (0, "done|1|")
    aside = Path(rig.side()).with_suffix(".O15")
    assert aside.read_bytes() == vxd(b"WKW120")
    assert rig.run() == (0, "done|0|") and rig.settled() and aside.read_bytes() == vxd(b"WKW120")
    # The next change of the second file, or a removal, ends it.
    rig.set(KIT, "Wdm120Supplement", 1)
    assert rig.run(op="remove") == (0, "remove|done") and not aside.exists() and not Path(rig.side()).exists()
    count += 1
    # What a cut can leave before the drive is flushed: the old name and the new one, for one file (here two links).
    for flushed in (1, 0):
        rig.reset(OLD)
        rig.put_side(vxd(b"WKW120"))
        os.link(rig.side(), aside)
        assert rig.run(fault="" if flushed else "drive") == (0, "done|1|")
        left = {p.name: p.read_bytes() for p in aside.parent.iterdir()}
        whole = {"WKW120S.VXD": NEW["WKW120.VXD"]}
        assert left == (whole if flushed else dict(whole, **{"WKW120S.O15": vxd(b"WKW120"), "WKW120S.O16": vxd(b"WKW120")})), sorted(left)
        aside.unlink(missing_ok=True)
        aside.with_suffix(".O16").unlink(missing_ok=True)
        count += 1
    # A removal without the flush leaves the VxDs under the names that nothing loads, and the set aside folder.
    rig.reset(NEW)
    rig.set(KIT, "Wdm120Supplement", 1)
    (rig.system / "WKW120" / "WKW120.VXD").write_bytes(vxd(b"WKW120"))
    (rig.system / "WKW120.OLD").mkdir()
    (rig.system / "WKW120.OLD" / "WKW120.VXD").write_bytes(vxd(b"WKW120"))
    assert rig.run(op="remove", fault="drive") == (0, "remove|done") and rig.get(KIT, "Wdm120Supplement") is None
    assert rig.live() == {"WKW120.O15": vxd(b"WKW120")} and rig.live("WKW120.OLD") == {"WKW120.VXD": vxd(b"WKW120")}
    assert rig.run(op="look") == (0, "look|clear")
    count += 1
    # A new installation: a supplement that is there stays, with everything beside it; else what has a detector's
    # name and is none goes to a free name.
    note = {"WKD00013.SYS": b"a note", "WKD00043.SYS": b"", "WKD00013.SYS.1": b"older", "WKDNOTE.SYS": b"text"}
    for files, answer in (({}, "clear"), (note, "clear"), (dict(note, **{"WKW120.SYS": b"old"}), "found"),
                          (dict(note, **{"WKD00100.SYS": image(b"old")}), "found")):
        rig.reset(files)
        assert rig.run(op="look") == (0, "look|" + answer), sorted(files)
        moved = {"WKD00013.SYS.2": b"a note", "WKD00043.SYS.1": b"", "WKD00013.SYS.1": b"older", "WKDNOTE.SYS": b"text"}
        assert rig.live() == (moved if answer == "clear" and files else files), rig.live()
        count += 1
    # The kit's folder without a receipt: what Setup left for the next start does not count, and anything else is named.
    rig.reset(NEW)
    kit = Path(rig.side()).parent
    kit.mkdir(exist_ok=True)
    for files, answer in (({}, ""), ({"WINWDM.O15": vxd(b"WDMKIT"), "WKW120S.O16": vxd(b"WKW120"), "WINWDMB.N16": vxd(b"WDMKIT")}, ""),
                          ({"WINWDM.O15": vxd(b"WDMKIT"), "README.TXT": b"a user's"}, "README.TXT"), ({"WINWDM.O15": b"a user's"}, "WINWDM.O15"),
                          # Up to the last place that is looked at, and beyond it, where nothing is read.
                          ({"WINWDM.O15": vxd(b"WDMKIT", 3000, 1000)}, ""), ({"WINWDM.O15": vxd(b"WDMKIT", 3900, 900)}, "WINWDM.O15"),
                          ({"WINWDM.O15": vxd(b"WDMKIT", 3001, 96)}, "WINWDM.O15"), ({"WINWDM.O15": vxd(b"WDMKIT", 64, 1001)}, "WINWDM.O15"),
                          ({"WINWDM.386": vxd(b"WDMKIT")}, "WINWDM.386")):
        for path in kit.iterdir():
            path.unlink()
        for leaf, data in files.items():
            (kit / leaf).write_bytes(data)
        assert rig.run(op="taken") == (0, "taken|" + answer), sorted(files)
        assert {p.name: p.read_bytes() for p in kit.iterdir()} == files
        count += 1
    # A detector that is held so that it cannot be read keeps the removal's record.
    rig.reset(NEW)
    rig.set(KIT, "Wdm120Supplement", 1)
    with held(str(rig.system / "WKW120" / "WKD00013.SYS"), share=0):
        assert rig.run(op="remove") == (0, "remove|failed") and rig.get(KIT, "Wdm120Supplement") == 3
    assert rig.run(op="remove") == (0, "remove|done") and not any(rig.system.iterdir())
    count += 1
    # A run left on the second name over a folder that is not whole (its VxD
    # or the folder itself missing) is finished, not refused.
    for files in ({k: v for k, v in OLD.items() if k != "WKW120.VXD"},
                  {k: v for k, v in OLD.items() if k != "WKW120.SYS"}, None):
        rig.reset(files)
        rig.put_side(OLD["WKW120.VXD"])
        rig.set(VXDKEY, "StaticVxD", rig.side())
        # First with the second name's flush failing: nothing moves, and the
        # run warns.
        before = rig.live()
        assert rig.run(fault="resumeflush")[0] == 2 and rig.damaged() == "3" and rig.logged(AGAIN)
        assert rig.live() == before and rig.get(VXDKEY, "StaticVxD") == rig.side() and rig.named_whole()
        assert rig.run() == (0, "done|1|"), files and sorted(files)
        assert rig.settled() and rig.side_kept(), files and sorted(files)
        count += 1
    # A second file left beside the folder's name stays: a registry copy that
    # Windows goes back to can name it.
    rig.reset(NEW)
    rig.put_side(OLD["WKW120.VXD"])
    assert rig.run() == (0, "done|0|") and rig.settled() and rig.side_kept()
    count += 1
    # The same at the end of a refresh that succeeds.
    rig.reset({k: v for k, v in OLD.items() if k != "WKW120.SYS"})
    rig.put_side(OLD["WKW120.VXD"])
    rig.set(VXDKEY, "StaticVxD", rig.side())
    with held(rig.side()):
        assert rig.run() == (0, "done|1|") and Path(rig.side()).is_file() and rig.live() == NEW
        assert rig.get(VXDKEY, "StaticVxD") == rig.folder()
    assert rig.run() == (0, "done|0|") and rig.settled()
    count += 1
    # The folder's name with its VxD, or the folder, gone and the second file
    # left: that file is named again before anything else, and stays when the
    # refresh then fails; the next run settles.
    for files in ({k: v for k, v in NEW.items() if k != "WKW120.VXD"}, None):
        for fault in ("", "again", "againflush", "rename2"):
            rig.reset(files)
            rig.put_side(NEW["WKW120.VXD"])
            code, result = rig.run(fault=fault)
            if fault:
                # $Wdm120Damaged 3: "Run Setup again before restarting Windows."
                assert code == 2 and Path(rig.side()).is_file() and rig.damaged() == "3", fault
                assert rig.logged(AGAIN), fault
                # Nothing moved, or, after rename2, moved back.
                assert rig.live() == files and not (rig.system / "WKW120.OLD").exists(), fault
                assert (rig.get(VXDKEY, "StaticVxD") == rig.side()) == (fault != "again"), fault
                code, result = rig.run()
            assert (code, result) == (0, "done|1|") and rig.settled()
            count += 1
    # Cuts from a set that is not whole: after the second name is written and
    # before its flush, and after the first rename of the run that resumes.
    novxd = {k: v for k, v in OLD.items() if k != "WKW120.SYS"}
    rig.reset(novxd)
    assert rig.run(stop="8")[0] == 9 and rig.named_whole()
    assert rig.live() == novxd and rig.live("WKW120.OLD") is None
    assert rig.run(stop="9")[0] == 9 and rig.named_whole()
    assert rig.live() is None and rig.live("WKW120.OLD") == novxd and rig.live("WKW120.NEW") == NEW
    assert rig.get(VXDKEY, "StaticVxD") == rig.side()
    assert rig.run() == (0, "done|1|") and rig.settled()
    count += 1
    rig.reset(OLD, None)
    assert rig.run(stop="4")[0] == 9
    assert rig.run(approx=1) == (0, "done|0|") and rig.settled() and rig.get(KIT, "Wdm600Files") == 1
    count += 1
    # Cut with the staged files written over this kit's own set, for want of
    # its 6.00 mark: a run below 6.00, which refreshes nothing, clears them.
    rig.reset(NEW, None)
    assert rig.run(stop="1")[0] == 9 and rig.live("WKW120.NEW") == NEW
    assert rig.run(approx=1) == (0, "done|0|") and rig.settled() and rig.get(KIT, "Wdm600Files") == 1
    count += 1
    # A VxD named in the staging folder is not Setup's doing: that folder stays.
    for named in (str(rig.system / "WKW120.NEW" / "WKW120.VXD"), None):
        rig.reset(NEW)
        (rig.system / "WKW120.NEW").mkdir()
        (rig.system / "WKW120.NEW" / "WKW120.VXD").write_bytes(OLD["WKW120.VXD"])
        if named:
            rig.set(VXDKEY, "StaticVxD", named)
        else:
            rig.drop(VXDKEY)
        # (The last check then says that the supplement's own name is not there.)
        assert rig.run() == (2, None) and rig.live() == NEW and rig.get(VXDKEY, "StaticVxD") == named
        assert rig.live("WKW120.NEW") == {"WKW120.VXD": OLD["WKW120.VXD"]}, named
        count += 1
    # Every cut: StaticVxD names a whole VxD, and the next run settles.
    for cut in CUTS:
        rig.reset(OLD)
        code, result = rig.run(stop=str(cut))
        assert code == 9 and result is None, cut
        assert rig.named_whole(), "cut %d left StaticVxD naming no whole VxD" % cut
        expect_side = 2 <= cut <= 5
        assert (rig.get(VXDKEY, "StaticVxD") == rig.side()) == expect_side, cut
        assert rig.run() == (0, "done|%d|" % (0 if cut >= 4 else 1)), cut
        assert rig.settled(), "the run after cut %d did not settle" % cut
        count += 1
    # Failures: the installed set stays live and named, nothing left over;
    # a failure to name the folder again leaves the second name, settled by
    # the next run.
    for fault in FAULTS:
        rig.reset(OLD)
        code, result = rig.run(fault=fault)
        assert code == 2 and result is None, (fault, code, result)
        assert rig.named_whole(), fault
        if fault in ("nameback", "nameflush"):
            # This kit's set is live; the second file stays while its name
            # may still be the one on disk.
            assert rig.live() == NEW and Path(rig.side()).read_bytes() == NEW["WKW120.VXD"], fault
            assert rig.get(VXDKEY, "StaticVxD") == (rig.side() if fault == "nameback" else rig.folder())
        else:
            assert rig.get(VXDKEY, "StaticVxD") == rig.folder() and rig.live() == OLD, fault
            assert not (rig.system / "WKW120.NEW").exists() and not Path(rig.side()).exists(), fault
        assert rig.run() == (0, "done|%d|" % (0 if fault in ("nameback", "nameflush") else 1)), fault
        assert rig.settled(), fault
        count += 1
    # A file of another's beside this kit's set, its name starting like the
    # kit's RDCCNG.SYS, is no reason to replace it.
    rig.reset(dict(NEW, **{"RDCOTHER.SYS": b"not ours"}))
    assert rig.run() == (0, "done|0|") and rig.live()["RDCOTHER.SYS"] == b"not ours"
    count += 1
    # An installed set of the kit before RDCCNG.SYS, every other file this
    # kit's, is replaced; one whose only difference is RDCCNG.SYS too.
    for files in ({k: v for k, v in NEW.items() if k != "RDCCNG.SYS"},
                  dict(NEW, **{"RDCCNG.SYS": b"old cng " * 20})):
        rig.reset(files)
        assert rig.run() == (0, "done|1|") and rig.settled()
        count += 1
    # Recovery keeps the second file beside a folder that is not whole,
    # under either name, and a marker missing beside this kit's set is
    # written without a swap.
    partial = {k: v for k, v in OLD.items() if k != "WKW1209.SYS"}
    for named in ("folder", "side"):
        rig.reset(partial)
        rig.put_side(OLD["WKW120.VXD"])
        if named == "side":
            rig.set(VXDKEY, "StaticVxD", rig.side())
        assert rig.run(op="recover") == (0, "recover|done"), named
        assert Path(rig.side()).is_file() and rig.named_whole(), named
        count += 1
    lost = {k: v for k, v in NEW.items() if k != "WKD00150.SYS"}
    for named in ("folder", "side"):
        rig.reset(lost)
        rig.put_side(NEW["WKW120.VXD"])
        if named == "side":
            rig.set(VXDKEY, "StaticVxD", rig.side())
        assert rig.run(op="recover") == (0, "recover|done") and Path(rig.side()).is_file(), named
        assert rig.run() == (0, "done|1|") and rig.settled(), named
        count += 1
    # Under the second name, both folders present and the live one not this
    # kit's whole set (a file changed, a file missing, both), or not to be
    # compared (this kit's files not extracted): neither is deleted, Setup
    # stops and the second file stays named.
    changed = dict(NEW, **{"WKW120.SYS": NEW["WKW120.SYS"][:-1] + b"X"})
    both = {k: v for k, v in changed.items() if k != "WKD00043.SYS"}
    for files, fault, primary in ((changed, "", 0), (lost, "", 0), (both, "", 0), (NEW, "extract", 0),
                                  (lost, "extract", 0), (lost, "", 1), (NEW, "extract", 1)):
        rig.reset(files)
        (rig.system / "WKW120.OLD").mkdir()
        for leaf, data in partial.items():
            (rig.system / "WKW120.OLD" / leaf).write_bytes(data)
        rig.put_side(NEW["WKW120.VXD"])
        # The folder's name written again but perhaps not on disk: the same.
        named = rig.folder() if primary else rig.side()
        rig.set(VXDKEY, "StaticVxD", named)
        assert rig.run(fault=fault) == (3, None)
        assert rig.live() == files and rig.live("WKW120.OLD") == partial
        assert rig.get(VXDKEY, "StaticVxD") == named and Path(rig.side()).is_file()
        if files is NEW:
            # Once it can be compared, the next run settles.
            assert rig.run()[0] == 0 and rig.settled()
        count += 1
    # The same without the second file: the set-aside folder is kept.
    rig.reset(lost)
    (rig.system / "WKW120.OLD").mkdir()
    (rig.system / "WKW120.OLD" / "WKW120.VXD").write_bytes(OLD["WKW120.VXD"])
    rig.set(VXDKEY, "StaticVxD", rig.side())
    assert rig.run(op="recover") == (3, None)
    assert (rig.system / "WKW120.OLD" / "WKW120.VXD").is_file()
    count += 1
    # The same under the folder's name with no second file: this kit's VxD in
    # a set with a file lost keeps the set-aside folder.
    for leaf in ("RDCCNG.SYS", "WKD00150.SYS"):
        files = {k: v for k, v in NEW.items() if k != leaf}
        rig.reset(files)
        (rig.system / "WKW120.OLD").mkdir()
        for name, data in OLD.items():
            (rig.system / "WKW120.OLD" / name).write_bytes(data)
        assert rig.run(op="recover") == (3, None), leaf
        assert rig.live() == files and rig.live("WKW120.OLD") == OLD, leaf
        count += 1
    # No set records an identity, so beside any live folder that is not this
    # kit's whole set the set-aside folder stays: an earlier kit's whole set,
    # a damaged VxD, a VxD and SYS of two sets.
    earlier = {k: (b"mid " + v if k in ("WKW120.VXD", "WKW120.SYS") else v) for k, v in OLD.items()}
    damaged = dict(OLD, **{"WKW120.VXD": b"damaged"})
    mismatched = dict(NEW, **{"WKW120.SYS": OLD["WKW120.SYS"]})
    for files in (earlier, damaged, mismatched):
        rig.reset(files)
        (rig.system / "WKW120.OLD").mkdir()
        for name, data in OLD.items():
            (rig.system / "WKW120.OLD" / name).write_bytes(data)
        assert rig.run(op="recover") == (3, None)
        assert rig.live() == files and rig.live("WKW120.OLD") == OLD
        count += 1
    # A file more beside this kit's whole set is no harm: the folder goes.
    extra = dict(NEW, **{"WKD99999.SYS": b"stale"})
    rig.reset(extra)
    (rig.system / "WKW120.OLD").mkdir()
    for name, data in OLD.items():
        (rig.system / "WKW120.OLD" / name).write_bytes(data)
    assert rig.run(op="recover") == (0, "recover|done")
    assert rig.live() == extra and not (rig.system / "WKW120.OLD").exists()
    count += 1
    # A live VxD that cannot be read is not taken for an earlier kit's.
    rig.reset(NEW)
    (rig.system / "WKW120.OLD").mkdir()
    for name, data in OLD.items():
        (rig.system / "WKW120.OLD" / name).write_bytes(data)
    with held(str(rig.system / "WKW120" / "WKW120.VXD"), share=0):
        assert rig.run(op="recover") == (3, None)
    assert rig.live() == NEW and rig.live("WKW120.OLD") == OLD
    count += 1
    # A resumed swap whose first rename fails keeps the second name.
    rig.reset({k: v for k, v in OLD.items() if k != "WKW120.SYS"})
    rig.put_side(OLD["WKW120.VXD"])
    rig.set(VXDKEY, "StaticVxD", rig.side())
    assert rig.run(fault="rename1")[0] == 2
    assert rig.get(VXDKEY, "StaticVxD") == rig.side() and Path(rig.side()).is_file()
    assert rig.run() == (0, "done|1|") and rig.settled()
    count += 1
    rig.reset(NEW, None)
    assert rig.run(approx=1) == (0, "done|0|") and rig.settled() and rig.get(KIT, "Wdm600Files") == 1
    count += 1
    # Removal takes either name, and keeps its record when a file stays.
    for named in ("folder", "side"):
        rig.reset(NEW)
        rig.set(KIT, "Wdm120Supplement", 1)
        rig.put_side(NEW["WKW120.VXD"])
        (rig.system / "WKW120.OLD").mkdir()
        if named == "side":
            rig.set(VXDKEY, "StaticVxD", rig.side())
        assert rig.run(op="remove") == (0, "remove|done"), named
        assert rig.get(VXDKEY, "StaticVxD") is None and rig.get(KIT, "Wdm120Supplement") is None, named
        assert not any(rig.system.iterdir()) and not Path(rig.side()).exists(), named
        count += 1
    rig.reset(NEW)
    rig.set(KIT, "Wdm120Supplement", 1)
    rig.set(VXDKEY, "StaticVxD", rig.side())
    rig.put_side(NEW["WKW120.VXD"])
    with held(rig.side()):
        assert rig.run(op="remove") == (0, "remove|failed")
    assert rig.get(KIT, "Wdm120Supplement") == 3 and rig.get(VXDKEY, "StaticVxD") is None
    # The file released, the retry finishes from state 3.
    assert Path(rig.side()).is_file() and rig.run(op="remove") == (0, "remove|done")
    assert rig.get(KIT, "Wdm120Supplement") is None and not Path(rig.side()).exists()
    assert not any(rig.system.iterdir())
    count += 1
    # The System folder is not the kit's: a file of that name there stays.
    foreign = rig.system / "WKW120S.VXD"
    for files, want in ((NEW, (0, "done|0|")), (OLD, (0, "done|1|"))):
        rig.reset(files)
        rig.set(KIT, "Wdm120Supplement", 1)
        foreign.write_bytes(b"another's file")
        assert rig.run() == want and rig.settled()
        assert rig.run(op="remove") == (0, "remove|done")
        assert foreign.read_bytes() == b"another's file" and [p.name for p in rig.system.iterdir()] == [foreign.name]
        count += 1
    rig.drop()
    shutil.rmtree(rig.system)
    return count


class held:
    """Hold a file open without delete sharing, as a running program would."""
    def __init__(self, path, share=1):
        self.path, self.share = path, share

    def __enter__(self):
        import ctypes
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateFileW.restype = ctypes.c_void_p
        self.kernel = kernel
        self.handle = kernel.CreateFileW(self.path, 0x80000000, self.share, None, 3, 0, None)
        assert self.handle not in (None, ctypes.c_void_p(-1).value)
        return self

    def __exit__(self, *exc):
        self.kernel.CloseHandle(ctypes_handle(self.handle))


def ctypes_handle(value):
    import ctypes
    return ctypes.c_void_p(value)


def main():
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii").replace("\r\n", "\n")
    source_checks(desktop)
    if '!define W120SIDE "$WINDIR\\WINWDM\\WKW120S.VXD"\n' not in desktop:
        raise RuntimeError("the second VxD must be in the kit's fixed folder")
    sources()
    makensis = shutil.which("makensis")
    if os.name != "nt" or not makensis:
        print("setup_supplement98_test: needs Windows and makensis, runtime cases skipped")
        return 0
    with tempfile.TemporaryDirectory(prefix="s98-", dir=os.environ.get("WINWDM_POLICY_SCRATCH")) as scratch:
        scratch = Path(scratch)
        compile_program(makensis, scratch)
        rig = Rig(scratch)
        try:
            total = cases(rig)
        finally:
            rig.drop()
    print("setup_supplement98_test: %d runtime cases passed" % total)
    return 0


if __name__ == "__main__":
    sys.exit(main())
