#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile and run what DESKTOP Setup and its uninstaller do with Microsoft's
KMDF pair from an earlier kit on Windows 98 and Me
(src/installer/setup_kmdf_legacy.nsh with setup_kmdf98.nsh; design record
0180, section 3.3), the registry under HKCU and the kit in a scratch folder:
detection, the selection, the stop before changes, the migration cut at each
step, the opt-out, the retirement's answers, the uninstaller and a folder it
left. The helper (WKWDFX /SETUP retire9x) is a stand-in here: its own work is
qa/wkwdfx_test.c's.

--compile-only checks compilation without running the programs; --altered
also runs the altered copies, which must each fail."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tempfile

# (beside this file, or in src/qa when make runs a copy in src/build)
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "qa"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import setup_kmdf98_test as k98  # noqa: E402
from setup_kmdf98_test import FILES, INSTALLER, VXD  # noqa: E402

# The 98 harness's registry key, one for each run (its key_token); the
# programs below name it without the token.
BASE = k98.BASE
KEY = "Software\\WinwdmK98Test"
CONTROL, KIT, SERVICE, VERSIONS = k98.CONTROL, k98.KIT, k98.SERVICE, k98.VERSIONS
MS_SERVICE = BASE + "\\System\\CurrentControlSet\\Services\\Wdf01000"
MS_VERSIONS = BASE + "\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1"
RETAINED = ("KmdfLdrEntryRva", "KmdfLdrImageSize", "KmdfLibEntryRva", "KmdfLibImageSize")
RESTART = "Restart Windows to start KMDF drivers on the kit's own KMDF."
OPTOUT = "Microsoft's KMDF files from an earlier kit are not used by this kit."
UNUSED = "Setup found settings for Microsoft's KMDF files, which this kit no longer uses. Setup changed nothing."

# The stand-in: its answer from the environment, a report where /LOG= says,
# and for an answer that says so the records gone, as retire9x leaves them.
HELPER = r'''Unicode false
SilentInstall silent
RequestExecutionLevel user
OutFile "helper.exe"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
Section
  ReadEnvStr $1 K98_ANSWER
  ReadEnvStr $2 K98_TRACE
  ${GetParameters} $0
  FileOpen $3 "$2" a
  FileSeek $3 0 END
  ; With the state it is started in.
  ReadRegStr $4 HKCU "Software\WinwdmK98Test\System\CurrentControlSet\Control\WkWdf" "Route"
  ReadRegStr $5 HKCU "Software\WinwdmK98Test\Kit" "Kmdf98PriorRoute"
  ReadRegStr $6 HKCU "Software\WinwdmK98Test\Kit" "Kmdf98Setup"
  FileWrite $3 "$0|$4|$5|$6$\r$\n"
  FileClose $3
  FileOpen $3 "$EXEDIR\RETIRE9X.LOG" w
  FileWrite $3 "stand-in report, answer $1$\r$\nsecond line$\r$\n"
  FileClose $3
  ${If} $1 == 0
  ${OrIf} $1 == 14
  ${OrIf} $1 == 15
    DeleteRegValue HKCU "Software\WinwdmK98Test\Kit" "KmdfFiles"
    DeleteRegValue HKCU "Software\WinwdmK98Test\Kit" "KmdfPending"
  ${EndIf}
  SetErrorLevel $1
SectionEnd
'''

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "KMDF legacy test"
OutFile "legacy.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WinVer.nsh"
!include "Sections.nsh"
!define ARP "Kit"
!define KMDF98_HROOT HKCU
!define KMDF98_HROOT_HANDLE 0x80000001
!define KMDF98_PREFIX "Software\WinwdmK98Test\"
!define KMDF98_VXD_PATH "$EXEDIR\WKW120.VXD"
!define KMDF98_WININIT "$EXEDIR\WININIT.INI"
!define KMDF98_ASIDE "$EXEDIR"
!define KMDF98_LOG "$EXEDIR\setup.log"
!define KMDF95_VXD_KEY "Software\WinwdmK98Test\Vxd"
!define KMDF98_TEST_STOP
!define KMDF_LEGACY_TEST
!define KMDF_OWN_98
@LOCKED@
!include "KMDF98.NSH"
!define KMDF98_LOADER "WDFLDR.SYS"
!define KMDF98_LIBRARY "WDF01000.SYS"
@PAIR95@
!define KMDF_HELPER "helper.exe"
!define KMDF_HELPER_SHA256 @HELPERSHA@
Var KmdfResult
Var KmdfExplicit
Var KmdfRequested
Var KmdfInstalled
Var KmdfRemoveRequested
Var KmdfOwnArch
Var KmdfLegacyActive
Var KmdfLegacyPrior
Var KmdfLegacyFound
Var KmdfLegacyUnwanted
Var LevelSystem
Var Kmdf98Version
Var Approximate
Var Kmdf98Record
Var Kmdf98Error
Var Kmdf98Made
Var Kmdf98Why
Var Kmdf98Pending
Var Kmdf98Stop
Var TestUntick
Var TestOdd
Var TestDir
Var SetupFlushStatus
@FLUSH@
!include "setup_sha256.nsh"
!insertmacro KmdfSha256Function ""
!insertmacro KmdfSha256Function "un."
; Desktop Setup's KMDF and WDM 1.20 components.
Section "-kmdf" SecKmdf
SectionEnd
Section "-wdm120" SecWdm120
SectionEnd
!define WININIT_WAIT 300
!include "setup_wininit.nsh"
!insertmacro WininitCopyFunction ""
!insertmacro WininitCopyFunction "un."
!include "setup_kmdf98.nsh"
!include "setup_redist.nsh"
!include "setup_kmdf_legacy.nsh"
@SHIM@
!macro TestLog prefix
Function ${prefix}AppendSetupLog
  Exch $0
  Push $1
  FileOpen $1 "$EXEDIR\setup.log" a
  FileSeek $1 0 END
  FileWrite $1 "$0$\r$\n"
  FileClose $1
  Pop $1
  Pop $0
FunctionEnd
!macroend
!insertmacro TestLog ""
!insertmacro TestLog "un."
Function .onInit
  ReadEnvStr $RedistRun "RDCWINWDM_REDIST"
  ${GetParameters} $0
  StrCpy $LevelSystem "@SYSTEM@"
  ${GetOptions} $0 "/STOP=" $Kmdf98Stop
  ${GetOptions} $0 "/FAULT=" $Kmdf98Fault
  ${GetOptions} $0 "/CUT=" $Kmdf98Cut
  ${GetOptions} $0 "/LSTOP=" $KmdfLegacyStop
  ${GetOptions} $0 "/KMDF=" $KmdfRequested
  ${GetOptions} $0 "/REMOVE=" $KmdfRemoveRequested
  ${GetOptions} $0 "/UNTICK=" $TestUntick
  ${GetOptions} $0 "/LEVEL=" $Approximate
  ${GetOptions} $0 "/DIR=" $TestDir
  ${If} $KmdfRequested == "folder"
    ; Whether a fresh install takes the folder an uninstall left.
    StrCpy $INSTDIR $TestDir
    Call KmdfLegacyFolderOnly
    FileOpen $1 "$EXEDIR\result.txt" w
    FileWrite $1 "$0||"
    FileClose $1
    SetErrorLevel 0
    Quit
  ${EndIf}
  StrCpy $KmdfOwnArch "@ARCH@"
  StrCpy $KmdfExplicit 0
  StrCmp $KmdfRequested "" +2
    StrCpy $KmdfExplicit 1
  ReadRegStr $INSTDIR HKCU "Software\WinwdmK98Test\Kit" "InstallLocation"
  StrCmp $INSTDIR "" 0 +2
    StrCpy $INSTDIR $TestDir
  ; A Setup that would install to another folder than the recorded one.
  ${GetOptions} $0 "/AT=" $1
  StrCmp $1 "" +2
    StrCpy $INSTDIR $1
  ${GetOptions} $0 "/ODD=" $TestOdd
  ReadRegStr $Kmdf98Record HKCU "Software\WinwdmK98Test\Kit" "Kmdf98Setup"
  ${If} $Kmdf98Record != ""
  ${AndIf} $Kmdf98Record != "retired"
  ${AndIf} $Kmdf98Record != "removing"
    StrCpy $KmdfInstalled "own"
  ${EndIf}
  ; The readers keep every register but the one they answer in.
  StrCpy $1 one
  StrCpy $2 two
  StrCpy $3 three
  StrCpy $4 four
  StrCpy $5 five
  StrCpy $6 six
  StrCpy $7 seven
  StrCpy $0 zero
  ; And they take their own arguments off the stack, no more and no less.
  Push "below"
  !insertmacro KmdfLegacyText "" $R0 "${KMDF98_KIT}" "InstallLocation"
  StrCmp "$0" "zero" 0 clobbered
  ReadRegStr $R1 HKCU "Software\WinwdmK98Test\Kit" "InstallLocation"
  ; (the malformed folders of the refusals, and no other, read as "?")
  StrCmp $TestOdd 1 0 +2
    StrCpy $R1 "?"
  StrCmp $R0 $R1 0 clobbered
  Push "${KMDF98_KIT}"
  Push "InstallLocation"
  Call KmdfLegacyExists
  Push "${KMDF98_KIT}"
  Push "Kmdf98Build"
  Call KmdfLegacyCodes
  Push "a"
  Push "b"
  Call KmdfLegacySameFolder
  Call KmdfLegacyLedgerOurs
  Call KmdfLegacyOwnWhole
  Call KmdfLegacyOwnRoute
  Call KmdfLegacyPriorRoute
  Pop $0
  StrCmp $0 "below" 0 clobbered
  StrCmp "$1$2$3$4$5$6$7" "onetwothreefourfivesixseven" kept
  clobbered:
    MessageBox MB_OK "registers" /SD IDOK
    SetErrorLevel 7
    Quit
  kept:
  ; KmdfConfigure's order: the legacy selection, then the switches.
  Call KmdfLegacyConfigure
  !insertmacro UnselectSection ${SecKmdf}
  ${If} $KmdfRequested != "none"
  ${AndIf} $KmdfRemoveRequested == 0
    ${If} $KmdfInstalled != ""
    ${AndIf} $KmdfLegacyUnwanted == 0
      StrCpy $KmdfRequested "own"
    ${EndIf}
    ${If} $KmdfRequested == "own"
      !insertmacro SelectSection ${SecKmdf}
    ${EndIf}
  ${EndIf}
  StrCmp $TestUntick 1 0 +2
    SectionSetFlags ${SecKmdf} 0
  ${If} $Approximate == 1
    !insertmacro UnselectSection ${SecWdm120}
  ${EndIf}
FunctionEnd
Function TestRemove
  ; KmdfRemove's part for this family (setup_kmdf.nsh).
  Push 2
  Call KmdfLegacyMark
  ${If} $0 != ""
    StrCpy $KmdfResult $0
    Return
  ${EndIf}
  Call Kmdf98Remove
FunctionEnd
Function TestResult
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "$KmdfResult|$KmdfLegacyText"
  IfRebootFlag 0 +2
    FileWrite $0 "|restart"
  FileClose $0
FunctionEnd
Function .onInstSuccess
  Call Kmdf98RestartAsked
FunctionEnd
Function TestInstall
!ifdef KMDF_OWN_95
  Call Kmdf95Install
!else
  Call Kmdf98Install
!endif
FunctionEnd
Section
  StrCpy $KmdfResult ""
  ${If} $KmdfRequested == "sweep"
    ; A later run takes further what a removal left to the start of Windows.
    Call Kmdf98Remove
    Goto stopped
  ${EndIf}
  Call KmdfLegacyGate
  !insertmacro KmdfLegacyPoint 83
  ; (this kit's uninstaller put in place)
  Call KmdfLegacyOptOut
  ; The supplement refreshed, the level written.
  WriteRegDWORD HKCU "Software\WinwdmK98Test\Kit" "Wdm600Files" 1
  WriteRegDWORD HKCU "Software\WinwdmK98Test\Kit" "Wdm120Supplement" 1
  WriteRegStr HKCU "Software\WinwdmK98Test\Kit" "InstallLocation" $INSTDIR
  WriteRegDWORD HKCU "Software\WinwdmK98Test\Kit" "Refreshed" 1
  !insertmacro KmdfLegacyPoint 80
  ; KmdfLeftOut over what an uninstall left, and RemoveDeselectedComponents:
  ; a removal's record first.
  ${IfNot} ${SectionIsSelected} ${SecKmdf}
    Call Kmdf98Adopt
    StrCmp $KmdfResult "" 0 stopped
  ${EndIf}
  ReadRegStr $Kmdf98Record HKCU "Software\WinwdmK98Test\Kit" "Kmdf98Setup"
  ${If} $Kmdf98Record == "retired"
  ${OrIf} $Kmdf98Record == "removing"
    ${IfNot} ${SectionIsSelected} ${SecKmdf}
      Call Kmdf98Remove
      StrCmp $KmdfResult "" 0 stopped
    ${EndIf}
  ${EndIf}
  ${If} $KmdfInstalled != ""
    ${If} $Approximate != 2
    ${AndIf} $KmdfOwnArch != "x86-95"
      Call TestRemove
      StrCmp $KmdfResult "" 0 stopped
      StrCpy $KmdfInstalled ""
      !insertmacro UnselectSection ${SecKmdf}
    ${ElseIf} $KmdfRequested != "none"
    ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
      Call TestRemove
      StrCmp $KmdfResult "" 0 stopped
    ${EndIf}
  ${EndIf}
  !insertmacro KmdfLegacyPoint 81
  WriteRegDWORD HKCU "Software\WinwdmK98Test\Kit" "WdmApproximate" $Approximate
  ${If} ${SectionIsSelected} ${SecKmdf}
    Call TestInstall
  ${EndIf}
  Call KmdfLegacyEnd
  stopped:
  Call TestResult
SectionEnd
Section "-un"
  WriteUninstaller "$EXEDIR\unlegacy.exe"
SectionEnd
Function un.onInit
  ${GetParameters} $0
  StrCpy $LevelSystem "@SYSTEM@"
  ${GetOptions} $0 "/FAULT=" $Kmdf98Fault
  ${GetOptions} $0 "/CUT=" $Kmdf98Cut
  ${GetOptions} $0 "/LSTOP=" $KmdfLegacyStop
  ReadRegStr $INSTDIR HKCU "Software\WinwdmK98Test\Kit" "InstallLocation"
FunctionEnd
Section "Uninstall"
  Call un.KmdfLegacyFirst
  StrCpy $KmdfResult $0
  ${If} $KmdfResult == ""
    ReadRegStr $1 HKCU "Software\WinwdmK98Test\Kit" "Kmdf98Setup"
    ${If} $1 != ""
      Call un.Kmdf98Remove
      StrCmp $KmdfResult "" 0 +2
        Call un.Kmdf98KeepLeftover
    ${EndIf}
    !insertmacro KmdfLegacyPoint 82
    ; A removal that failed keeps the key and its record.
    ${If} $KmdfResult == ""
      Call un.KmdfLegacyDropKey
      ${If} $0 != 1
        StrCpy $KmdfResult "key"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  FileOpen $0 "$EXEDIR\result.txt" w
  FileWrite $0 "$KmdfResult|"
  FileClose $0
SectionEnd
'''


def ledger(folder, owner=b""):
    """KmdfFiles as WKWDFX writes it (WkwdfxLedger)."""
    data = struct.pack("<BBBB", 1, 1, 1, 1) + bytes([1]) * 32 + bytes([2]) * 32 + bytes(64)
    data += str(folder).encode("ascii").ljust(260, b"\0")
    assert len(data) == 392
    return data + (owner + b"\0" if owner else b"")


def journal(folder):
    """The head of a KmdfPending record: its folder at byte 176."""
    return bytes([3, 0, 0, 0, 1]) + bytes(171) + str(folder).encode("ascii").ljust(260, b"\0") + bytes(64)


def compile_nsi(makensis, folder, name, text, unused=False):
    text = text.replace(KEY + "\\", BASE + "\\")
    (folder / name).write_text(text, encoding="ascii", newline="\r\n")
    result = subprocess.run([makensis, "/V2", name], cwd=folder, text=True, capture_output=True,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    # A warning is a mistake: an unknown variable, for one.
    warned = [line for line in (result.stdout + result.stderr).splitlines()
              if line.strip().startswith("warning ") and not (unused and "warning 6010" in line)
              # (setup_kmdf98.nsh's own functions and variables, which this program does not all use)
              and not re.search(r'"(?:(?:un\.)?Kmdf98\w+|RedistBusy|RestartNoted)" not referenced', line)
              # (the drive's stand-in of setup_kmdf98_test.py never fails, so its label has no use here)
              and 'label "entries" not used' not in line]
    if result.returncode or warned:
        raise AssertionError(name + ": " + result.stdout + result.stderr)


def compile_program(makensis, scratch, alter=None):
    for leaf, data in FILES.items():
        (scratch / leaf).write_bytes(data)
    (scratch / "WKW120.VXD").write_bytes(VXD)
    text = k98.nsh("K98TEST1").replace("\r\n", "\n")
    (scratch / "KMDF98.NSH").write_text(text, encoding="ascii", newline="\r\n")
    (scratch / "KMDF95.NSH").write_text(text.replace("KMDF98_", "KMDF95_"), encoding="ascii", newline="\r\n")
    sources = {}
    for name in ("setup_sha256.nsh", "setup_kmdf98.nsh", "setup_kmdf_legacy.nsh", "setup_redist.nsh",
                 "setup_wininit.nsh"):
        sources[name] = (INSTALLER / name).read_text(encoding="ascii")
    sources["program"] = PROGRAM
    if alter:
        name, old, new = alter
        assert sources[name].count(old) == 1, (sources[name].count(old), old)
        sources[name] = sources[name].replace(old, new)
    harness = sources.pop("program")
    for name, text in sources.items():
        (scratch / name).write_text(text, encoding="ascii", newline="\r\n")
    compile_nsi(makensis, scratch, "helper.nsi", HELPER)
    kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    locked = ["\n".join(line for line in kmdf.splitlines()
                        if line.startswith(("!define KMDF_LOCKED ", "!define KMDF_LEGACY_UNMARKED ")))]
    flush = desktop[desktop.index("!macro FlushSetupPath "):desktop.index("!macro FlushSetupVolume ")] + k98.drive(CONTROL)
    digest = hashlib.sha256((scratch / "helper.exe").read_bytes()).hexdigest().upper()
    program = harness.replace("@LOCKED@", locked[0]).replace("@FLUSH@", flush).replace("@HELPERSHA@", digest)
    compile_nsi(makensis, scratch, "legacy.nsi", family(program, "98"), bool(alter))
    # Windows 95's rule for a pair registered with no ledger (section 3.4),
    # over the same installation.
    compile_nsi(makensis, scratch, "legacy95.nsi",
                family(program, "95").replace('"legacy.exe"', '"legacy95.exe"').replace("unlegacy.exe", "unlegacy95.exe"),
                bool(alter))


def family(program, which):
    """The program for one Setup: Windows 98 and Me's own pair or Windows 95's."""
    pair95 = '''!include "KMDF95.NSH"
!define KMDF95_LOADER "WDFLDR.SYS"
!define KMDF95_LIBRARY "WDF01000.SYS"'''
    pair98 = '''!include "KMDF98.NSH"
!define KMDF98_LOADER "WDFLDR.SYS"
!define KMDF98_LIBRARY "WDF01000.SYS"'''
    if which == "95":
        assert program.count(pair98) == 1
        program = program.replace(pair98, "").replace("!define KMDF_OWN_98\n", "!define KMDF_OWN_95\n")
    return (program.replace("@SHIM@", "").replace("@PAIR95@", pair95 if which == "95" else "")
            .replace("@ARCH@", "x86-" + which).replace("@SYSTEM@", {"95": "WIN95", "98": "WIN98SE"}[which]))


class Rig(k98.Rig):
    """The 98 harness's registry and folder, with the legacy pair in them."""

    program = "legacy.exe"

    def __init__(self, scratch, kit):
        super().__init__(scratch, kit)
        self.trace = scratch / "trace.txt"
        self.log = scratch / "setup.log"

    def binary(self, path, name, data):
        key = self.key(path, True)
        self.reg.SetValueEx(key, name, 0, self.reg.REG_BINARY, data)
        key.Close()

    def raw(self, path, name, data):
        """A REG_SZ with these bytes, whatever they are."""
        import ctypes
        import ctypes.wintypes as wt
        api = ctypes.WinDLL("advapi32", use_last_error=True)
        api.RegSetValueExA.argtypes = [wt.HANDLE, wt.LPCSTR, wt.DWORD, wt.DWORD, ctypes.c_char_p, wt.DWORD]
        key = self.key(path, True)
        assert api.RegSetValueExA(int(key), name.encode(), 0, 1, data, len(data)) == 0
        key.Close()

    @property
    def pair(self):
        return self.kit / "WKWDF"

    def legacy(self, route=None, records=True, folder=None, owner=b""):
        """The earlier kit with Microsoft's pair, and no own route."""
        self.reset(approximate=2)
        self.log.unlink(missing_ok=True)
        self.trace.unlink(missing_ok=True)
        self.set(BASE + "\\Vxd", "StaticVxD", str(self.kit) + "\\WINWDM.386")
        if records:
            self.pair.mkdir()
            for leaf in ("wdfldr.sys", "wdf01000.sys"):
                (self.pair / leaf).write_bytes(b"MZ")
            self.binary(KIT, "KmdfFiles", ledger(folder or self.pair, owner))
        if route:
            self.set(CONTROL, "Route", route)

    def go(self, answer=0, code=0, stop=None, lstop=None, fault=None, cut=None, kmdf="", remove=0, untick=0, level=2, folder=None, at=None, odd=0, same=False, redist=False):
        """One run of Setup, after a start of Windows unless same: (its result, its closing line, a restart asked)."""
        if not same:
            self.restart()
        result = self.scratch / "result.txt"
        result.unlink(missing_ok=True)
        self.trace.unlink(missing_ok=True)
        args = [str(self.scratch / self.program), "/S", "/KMDF=" + kmdf, "/REMOVE=%d" % remove,
                "/UNTICK=%d" % untick, "/LEVEL=%d" % level, "/DIR=" + str(folder or self.kit)]
        args += ["/STOP=%d" % stop] if stop is not None else []
        args += ["/LSTOP=%d" % lstop] if lstop is not None else []
        args += ["/AT=" + at] if at else []
        args += ["/ODD=1"] if odd else []
        args += ["/FAULT=" + fault] if fault else []
        args += ["/CUT=%d" % cut] if cut is not None else []
        env = dict(os.environ, K98_ANSWER=str(answer), K98_TRACE=str(self.trace))
        if redist:
            env["RDCWINWDM_REDIST"] = "1"
        returned = self.start(args, env)
        assert returned == code, (returned, self.lines()[-4:])
        # The helper never runs beside a commit that has not been read back.
        for route, prior, own in self.launches():
            assert prior == "" and own in ("", "retired", "installed"), (prior, own)
            assert (route == "own") == (own == "installed"), (route, own)
        if code:
            assert not result.exists()
            return None
        fields = result.read_text(encoding="latin-1").split("|")
        return fields[0], fields[1], fields[2:] == ["restart"]

    def uninstall(self, answer=0, code=0, lstop=None, fault=None):
        result = self.scratch / "result.txt"
        result.unlink(missing_ok=True)
        self.trace.unlink(missing_ok=True)
        before = (self.value(CONTROL, "Route") or "", self.value(KIT, "Kmdf98Setup") or "")
        args = str(self.scratch / "unlegacy.exe") + " /S"
        args += " /LSTOP=%d" % lstop if lstop is not None else ""
        args += " /FAULT=" + fault if fault else ""
        env = dict(os.environ, K98_ANSWER=str(answer), K98_TRACE=str(self.trace))
        # _?= must come last and unquoted: the uninstaller runs in place.
        returned = self.start(args + " _?=" + str(self.scratch), env)
        assert returned == code, returned
        # The pair goes before the own route does.
        for route, prior, own in self.launches():
            assert (route, own) == before, (route, own, before)
        return None if code else result.read_text(encoding="latin-1").split("|")[0]

    def start(self, args, env):
        """A TEMP of its own for each run: programs that share one can take each other's plug-in folder."""
        with tempfile.TemporaryDirectory(prefix="temp-", dir=self.scratch, ignore_cleanup_errors=True) as own:
            return subprocess.run(args, cwd=self.scratch, timeout=90, env=dict(env, TEMP=own, TMP=own),
                                  creationflags=subprocess.CREATE_NO_WINDOW).returncode

    def swept(self):
        """Windows starts, and a later run takes what the removal left: no own route's record or folder."""
        self.restart()
        if self.value(KIT, "Kmdf98Setup") == "retired":
            assert self.go(kmdf="sweep")[0] == ""
        assert self.value(KIT, "Kmdf98Setup") is None and not self.folder().exists()

    def untouched(self):
        self.swept()
        super().untouched()

    def lines(self):
        return self.log.read_text(encoding="latin-1").splitlines() if self.log.exists() else []

    def launches(self):
        """Route, Kmdf98PriorRoute and Kmdf98Setup at each start of the helper."""
        runs = self.trace.read_text(encoding="latin-1").splitlines() if self.trace.exists() else []
        return [run.split("|")[1:] for run in runs]

    def helped(self):
        """The helper's runs in the last program."""
        runs = self.trace.read_text(encoding="latin-1").splitlines() if self.trace.exists() else []
        for run in runs:
            assert "retire9x" in run and '/DEST=%s"' % self.pair in run and "/LOG=RETIRE9X.LOG" in run, run
        return len(runs)

    def records(self):
        return self.value(KIT, "KmdfFiles") is not None or self.value(KIT, "KmdfPending") is not None

    def installed(self, made=3):
        """The own route whole; Windows 95's has WINWDM.386's four values, no service and no library entry."""
        if self.program == "legacy.exe":
            return super().installed(made)
        assert self.value(KIT, "Kmdf98Setup") == "installed" and self.value(KIT, "Kmdf98Build") == self.ident
        assert self.value(KIT, "Kmdf98Created") == 0
        assert self.value(CONTROL, "Route") == "own" and self.value(CONTROL, "ActiveBuild") == self.ident
        builds = CONTROL + "\\Builds\\" + self.ident
        assert set(self.registry(builds)[builds][0]) == {"WdfLdrSize", "Wdf01000Size", "WdfLdrSha256", "Wdf01000Sha256"}
        assert self.key(SERVICE) is None and self.key(CONTROL + "\\Kmdf") is None
        for leaf, data in FILES.items():
            assert (self.folder() / leaf).read_bytes() == data, leaf

    def migrated(self, answer=(0, 14, 15)):
        self.installed()
        assert self.value(KIT, "Kmdf98PriorRoute") is None
        assert self.value(KIT, "KmdfLegacyDone") == 1

    def drop(self, path=None):
        super().drop(path or BASE)

    def registry(self, path=None, times=False):
        return super().registry(path or BASE, times)

    def move_build(self, old, new):
        """The installed build under another name, everywhere."""
        self.folder(old).rename(self.folder(new))
        source, target = CONTROL + "\\Builds\\" + old, CONTROL + "\\Builds\\" + new
        for name, (value, _) in self.registry(source)[source][0].items():
            (self.binary if isinstance(value, bytes) else self.set)(target, name, value)
        self.drop(source)
        self.set(CONTROL, "ActiveBuild", new)
        self.set(KIT, "Kmdf98Build", new)

    def state(self):
        return self.registry(), sorted(str(p) for p in self.kit.rglob("*"))


def selection(rig):
    """Detection, the selection and the gate: which runs migrate."""
    count = 0
    # Each sign of an active route selects the own route by itself.
    for route, records in (("microsoft", False), (None, True), ("microsoft", True)):
        rig.legacy(route, records)
        result, line, restart = rig.go()
        assert result == "" and line == RESTART and restart, (route, records, result, line)
        rig.migrated()
        assert rig.helped() == int(records) and not rig.records()
        count += 1
    # The report of the helper is in the log, line by line.
    assert "KMDF: stand-in report, answer 0" in rig.lines() and "KMDF: second line" in rig.lines()
    # Nothing of the pair: nothing selected, nothing written.
    rig.legacy(records=False)
    assert rig.go() == ("", "", False)
    rig.untouched()
    assert rig.value(KIT, "KmdfLegacyDone") is None and not rig.helped()
    # Another owner's or folder's ledger neither selects nor stops; it is left.
    for other in (dict(owner=b"WdmKit"), dict(folder="C:\\OTHER\\WKWDF")):
        rig.legacy(**other)
        before = rig.value(KIT, "KmdfFiles")
        result, line, restart = rig.go(answer=5)
        assert result == "" and "belong to another installation" in line and OPTOUT in line and not restart, line
        rig.untouched()
        assert rig.value(KIT, "KmdfFiles") == before
        count += 1
    # Nor does one the helper refuses, whatever folder it names.
    good = ledger(rig.pair)
    for bad in (b"\2" + good[1:], good[:1] + b"\2" + good[2:], good[:2] + b"\3" + good[3:], good[:3] + b"\3" + good[4:],
                good[:132] + b"\0" + good[133:], good[:132] + str(rig.pair).encode().ljust(260, b"x"), good[:-1],
                good + b"\0", good + b"a\0b\0", good + b"o" * 28 + b"\0", good + b"abc"):
        rig.legacy()
        rig.binary(KIT, "KmdfFiles", bad)
        result, line, restart = rig.go(answer=11)
        assert result == "" and OPTOUT in line and not restart and rig.helped() == 1, bad[:4]
        rig.untouched()
        count += 1
    # The older text form names no owner, so it does not either.
    rig.legacy()
    rig.set(KIT, "KmdfFiles", str(rig.pair))
    assert OPTOUT in rig.go(answer=5)[1]
    rig.untouched()
    # A lone Wdf01000 registration is no sign on the 98 family.
    rig.legacy(records=False)
    rig.set(MS_VERSIONS, "Service", "Wdf01000")
    assert rig.go() == ("", "", False) and not rig.helped()
    # A journal alone, or one that cannot be used, does not select the own
    # route; the helper is asked, and the run is recorded as an opt-out.
    rig.legacy(records=False)
    rig.binary(KIT, "KmdfPending", journal(rig.pair))
    result, line, restart = rig.go()
    assert OPTOUT in line and rig.helped() == 1 and rig.value(KIT, "KmdfLegacyDone") == 2
    rig.untouched()
    # An opt-out done before: a later default run stays without KMDF.
    for value in (1, 2):
        rig.legacy("microsoft")
        rig.set(KIT, "KmdfLegacyDone", value)
        result, line, restart = rig.go()
        assert OPTOUT in line and rig.value(CONTROL, "Route") is None and rig.helped() == 1
        rig.untouched()
    # Anything else there says nothing.
    for bad in (0, 3, "1"):
        rig.legacy("microsoft")
        rig.set(KIT, "KmdfLegacyDone", bad)
        if bad != 0:
            # Nor after a commit that failed.
            assert rig.go(stop=99)[0].startswith("Setup could not") and rig.value(CONTROL, "Route") == "microsoft"
            assert rig.value(KIT, "KmdfLegacyDone") == bad and rig.records()
        assert rig.go() == ("", RESTART, True), bad
        rig.migrated()
        count += 1
    return count + 5


def refusals(rig):
    """The stop before any change, the earlier kit left as it was."""
    count = 0
    for label, action, options in (
            ("level by switch", None, dict(level=1)),
            ("library", lambda: rig.set(VERSIONS, "Service", "Other"), {}),
            ("library, not text", lambda: rig.binary(VERSIONS, "Service", b"\x01\x02"), {}),
            ("library, a number", lambda: rig.set(VERSIONS, "Service", 7), {}),
            ("another folder", None, dict(at="C:\\OTHER")),
            ("folder not text", lambda: rig.binary(KIT, "InstallLocation", b"\x01\x02"), dict(odd=1)),
            ("folder with more behind it", lambda: rig.raw(KIT, "InstallLocation", str(rig.kit).encode() + b"\0x\0"), dict(odd=1)),
            ("build folder", lambda: rig.folder().mkdir(parents=True) or
             (rig.folder() / "WDFLDR.SYS").write_bytes(b"x"), {}),
            ("builds", lambda: rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1), {}),
            ("active", lambda: rig.set(CONTROL, "ActiveBuild", "K2222222"), {})):
        for kmdf in ("", "own"):
            rig.legacy("microsoft")
            if action:
                action()
            before = rig.state()
            rig.go(code=2, kmdf=kmdf, **options)
            assert rig.state() == before, (label, kmdf)
            assert UNUSED in rig.lines()[-1], (label, rig.lines()[-1:])
            count += 1
    # The recorded folder is not the one Setup installs to is Kmdf98Check's
    # for an installed kit; a run without the own route goes on.
    rig.legacy("microsoft")
    rig.set(VERSIONS, "Service", "Other")
    result, line, restart = rig.go(kmdf="none")
    assert result == "" and OPTOUT in line and rig.value(VERSIONS, "Service") == "Other"
    return count + 1


def interrupted(rig):
    """The migration cut at each step, the next default run completing it."""
    count = 0
    for route, records in (("microsoft", True), ("microsoft", False), (None, True)):
        prior = route or "none"
        # Before and after the gate, the refresh and each point of the commit.
        cuts = [dict(lstop=n) for n in (83, 75, 80, 81, 70, 71, 72, 73)]
        cuts += [dict(stop=n) for n in (2, 3, 4, 5, 6, 7, 13, 17, 18, 19)]
        for cut in cuts:
            rig.legacy(route, records)
            rig.go(code=9, **cut)
            early = cut in (dict(lstop=83), dict(lstop=75), dict(lstop=80), dict(lstop=81), dict(stop=2), dict(stop=3), dict(stop=13))
            done = rig.value(KIT, "KmdfLegacyDone")
            late = cut in (dict(lstop=72), dict(lstop=73), dict(stop=19))
            assert done == (1 if late else None), (route, records, cut, done)
            if early:
                assert rig.value(KIT, "Kmdf98PriorRoute") is None and rig.value(CONTROL, "Route") == route
            elif not late and cut != dict(lstop=71):
                assert rig.value(KIT, "Kmdf98PriorRoute") == prior, cut
                assert not rig.helped()
            result, line, restart = rig.go()
            if records or not late and cut != dict(lstop=71):
                if records and cut == dict(lstop=73):
                    # The helper had answered and cleared the records.
                    assert result == "", result
                else:
                    assert result == "" and line == RESTART and restart, (route, records, cut, result, line)
            rig.installed()
            assert rig.value(KIT, "Kmdf98PriorRoute") is None and not rig.records(), cut
            assert rig.value(CONTROL, "Route") == "own"
            again = rig.go()
            assert again == ("", "", False), (route, records, cut, again)
            count += 1
    return count


def failures(rig):
    """A commit that fails rolls back to the legacy state, in one run and in a
    later one that resumed it; its steps that fail stop it."""
    count = 0
    # Another program's run of Setup (record 0220) stops before anything changes.
    for route, records in (("microsoft", True), ("microsoft", False), (None, True)):
        rig.legacy(route, records)
        before = rig.state()
        rig.go(code=4, redist=True)
        assert rig.state() == before and not rig.helped() and "are for the user to decide about" in rig.lines()[-1]
        count += 1
    for route, records in (("microsoft", True), ("microsoft", False), (None, True)):
        for first in (None, 4, 6, 7, 18):
            rig.legacy(route, records)
            ledger_before = rig.value(KIT, "KmdfFiles")
            if first:
                rig.go(code=9, stop=first)
            # 99: Route deleted before the readback, which then fails.
            result, line, restart = rig.go(stop=99)
            assert result.startswith("Setup could not") and line == "" and not restart, (route, first, result)
            assert rig.value(CONTROL, "Route") == route, (route, first)
            assert rig.value(CONTROL, "ActiveBuild") is None
            assert rig.key(CONTROL + "\\Builds") is None and rig.key(SERVICE) is None
            assert rig.value(KIT, "KmdfFiles") == ledger_before and not rig.helped()
            # In the same session its files wait for the start of Windows: stopped again, nothing changed.
            before = rig.state()
            rig.go(code=2, same=True)
            assert rig.state() == before and "Restart Windows, then run Setup again." in rig.lines()[-1]
            rig.swept()
            for name in ("Kmdf98Setup", "Kmdf98Build", "Kmdf98Created", "Kmdf98PriorRoute", "KmdfLegacyDone"):
                assert rig.value(KIT, name) is None, name
            # The next default run migrates again.
            assert rig.go() == ("", RESTART, True)
            rig.migrated()
            count += 1
    # The selector cannot be put back: everything stays, and a retry succeeds.
    rig.legacy("microsoft")
    result, line, restart = rig.go(stop=99, cut=38)
    # Route went back first: own is not left without the build it selects.
    assert rig.value(CONTROL, "Route") == "microsoft" and rig.value(CONTROL, "ActiveBuild") == rig.ident
    assert result.startswith("Setup could not put back"), result
    assert rig.value(KIT, "Kmdf98PriorRoute") == "microsoft"
    assert rig.key(CONTROL + "\\Builds\\" + rig.ident) is not None and rig.records() and not rig.helped()
    assert rig.go() == ("", RESTART, True)
    rig.migrated()
    # The prior selector's record cannot be deleted: nothing is retired in
    # that run, nothing recorded as done, and the next run finishes, also
    # with an image changed meanwhile.
    for changed in (False, True):
        rig.legacy("microsoft")
        result, line, restart = rig.go(lstop=67)
        assert result == "" and line == "" and rig.records() and not rig.helped()
        assert rig.value(KIT, "KmdfLegacyDone") is None and rig.value(KIT, "Kmdf98PriorRoute") == "microsoft"
        if changed:
            (rig.folder() / "WDFLDR.SYS").unlink()
        assert rig.go() == ("", RESTART, True)
        rig.migrated()
        assert rig.helped() == 1 and not rig.records()
        count += 1
    # It is deleted, but not on the disk: the same.
    rig.legacy("microsoft")
    result, line, restart = rig.go(lstop=69)
    assert result == "" and line == "" and rig.records() and not rig.helped()
    assert any("could not be deleted on disk" in line for line in rig.lines())
    rig.installed()
    # Nor in a later run of the same session while the key cannot be flushed.
    for kmdf in ("none", ""):
        assert rig.go(kmdf=kmdf, lstop=78) == ("", "", False) and rig.records() and not rig.helped()
    result, line, restart = rig.go()
    assert result == "" and line == RESTART and rig.helped() == 1 and not rig.records()
    count += 1
    # A Route that is there and cannot be read is no missing one to repair:
    # the ledger counts, and Setup stops or migrates.
    for route in (b"\x01\x02", b"", ""):
        rig.legacy("microsoft")
        rig.go(answer=6)
        with rig.key(KIT) as key:
            rig.reg.DeleteValue(key, "KmdfLegacyDone")
        (rig.set if route == "" else rig.binary)(CONTROL, "Route", route)
        before = rig.state()
        rig.go(code=2, level=1)
        assert rig.state() == before and UNUSED in rig.lines()[-1]
        count += 1
    # The record of the prior selector is there and is not text: not absent.
    rig.legacy("microsoft")
    rig.go(answer=6)
    rig.binary(KIT, "Kmdf98PriorRoute", b"\x01\x02")
    assert rig.go(kmdf="none", lstop=67)[:2] == ("", "") and rig.records() and not rig.helped()
    assert rig.go(stop=99)[0].startswith("Setup could not put back") and rig.records() and not rig.helped()
    assert rig.go() == ("", RESTART, True)
    rig.migrated()
    count += 1
    # KmdfLegacyDone cannot be written after the commit: logged, retired.
    rig.legacy("microsoft")
    assert rig.go(lstop=64) == ("", RESTART, True)
    rig.installed()
    assert rig.value(KIT, "KmdfLegacyDone") is None and not rig.records()
    assert rig.go() == ("", "", False)
    # The same with the helper stopped by a file in use: the retry neither
    # selects nor stops, and retires.
    rig.legacy("microsoft")
    result, line, restart = rig.go(answer=6, lstop=64)
    assert "Run Setup again to finish." in line and rig.records()
    rig.installed()
    result, line, restart = rig.go()
    assert line == RESTART and not rig.records() and rig.helped() == 1
    # An own install over nothing legacy rolls back as it did.
    rig.legacy(records=False)
    result, line, restart = rig.go(kmdf="own", stop=99)
    assert result.startswith("Setup could not register") and line == ""
    assert rig.key(CONTROL) is None and rig.value(KIT, "Kmdf98PriorRoute") is None
    return count + 4


def repairs(rig):
    """An installed own route that is not whole, beside a ledger a failed
    retirement left: repaired, not migrated, and the pair then retired."""
    count = 0

    def damage_image():
        (rig.folder() / "WDF01000.SYS").unlink()

    def damage_service():
        rig.reg.DeleteKey(rig.reg.HKEY_CURRENT_USER, SERVICE)

    def damage_route():
        with rig.key(CONTROL) as key:
            rig.reg.DeleteValue(key, "Route")

    def damage_size():
        rig.set(CONTROL + "\\Builds\\" + rig.ident, "WdfLdrSize", 1)

    for damage in (damage_image, damage_service, damage_size, damage_route):
        for failing in (False, True):
            rig.legacy("microsoft")
            rig.go(answer=6)
            assert rig.records()
            with rig.key(KIT) as key:
                rig.reg.DeleteValue(key, "KmdfLegacyDone")
            damage()
            if failing:
                result, line, restart = rig.go(stop=99 if damage != damage_image else 32)
                assert result.startswith("Setup could not refresh"), (damage.__name__, result)
                assert rig.value(CONTROL, "ActiveBuild") == rig.ident and rig.records() and not rig.helped()
                assert rig.key(CONTROL + "\\Builds\\" + rig.ident) is not None
            result, line, restart = rig.go()
            assert result == "" and line == RESTART, (damage.__name__, failing, result, line)
            rig.installed()
            assert rig.value(KIT, "Kmdf98PriorRoute") is None and not rig.records()
            count += 1
        # /KMDF=none repairs nothing, and retires nothing beside it.
        rig.legacy("microsoft")
        rig.go(answer=6)
        damage()
        before = rig.value(CONTROL, "Route")
        result, line, restart = rig.go(kmdf="none")
        assert result == "" and line == "" and rig.records() and not rig.helped(), (damage.__name__, line)
        assert any("not whole" in line for line in rig.lines()) and rig.value(CONTROL, "Route") == before
        assert rig.value(KIT, "KmdfLegacyDone") == 1 and rig.value(KIT, "Kmdf98Setup") == "installed"
        assert rig.go() == ("", RESTART, True)
        rig.installed()
        assert not rig.records()
        count += 1
    # An earlier kit's build, whole by its own record, is kept by /KMDF=none
    # and the pair retired beside it.
    rig.legacy("microsoft")
    rig.go(answer=6)
    old = "K0LDTEST"
    rig.move_build(rig.ident, old)
    (rig.folder(old) / "WDFLDR.SYS").write_bytes(b"an earlier loader")
    rig.set(CONTROL + "\\Builds\\" + old, "WdfLdrSize", len(b"an earlier loader"))
    assert rig.go(kmdf="none") == ("", "", False) and rig.records() and not rig.helped()
    rig.binary(CONTROL + "\\Builds\\" + old, "WdfLdrSha256", hashlib.sha256(b"an earlier loader").digest())
    # Numbers the VxDs refuse.
    key = CONTROL + "\\Builds\\" + old
    for name, bad in (("WdfLdrEntryRva", 0), ("WdfLdrEntryRva", 8192), ("Wdf01000ImageSize", 0x4000001),
                      ("Wdf01000ImageSize", 0), ("Wdf01000EntryRva", 0x80000000),
                      ("WdfLdrSize", str(len(b"an earlier loader"))), ("Wdf01000EntryRva", "4096")):
        good = rig.value(key, name)
        rig.set(key, name, bad)
        assert rig.go(kmdf="none") == ("", "", False) and rig.records() and not rig.helped(), (name, bad)
        rig.set(key, name, good)
        count += 1
    # What Setup made is not readable.
    made = rig.value(KIT, "Kmdf98Created")
    for bad in ("x", 0x80000003, 7):
        rig.set(KIT, "Kmdf98Created", bad)
        assert rig.go(kmdf="none") == ("", "", False) and rig.records() and not rig.helped(), bad
        count += 1
    rig.set(KIT, "Kmdf98Created", made)
    # Names they refuse, and a name that is not a string to them.
    for bad in ("K0LD TST", "_K0LDTST", "K0LD\u00fdST", "K0LDTEST.K0LDTEST.K0LDTEST.K0LDTEST", "123"):
        rig.move_build(old, bad)
        if bad == "123":
            rig.set(CONTROL, "ActiveBuild", 123)
        assert rig.go(kmdf="none") == ("", "", False) and rig.records() and not rig.helped(), bad
        rig.move_build(bad, old)
        count += 1
    # Only the selection differs: by a character some languages ignore, by one
    # they take for another, by the string's kind.
    for bad in ("K0LD\u00adTEST", "K0LDTEST.", 'K0LD"EST', "K0LDTESU"):
        rig.set(CONTROL, "ActiveBuild", bad)
        assert rig.go(kmdf="none") == ("", "", False) and rig.records() and not rig.helped(), bad
        count += 1
    with rig.key(CONTROL) as opened:
        rig.reg.SetValueEx(opened, "ActiveBuild", 0, rig.reg.REG_EXPAND_SZ, old)
    assert rig.go(kmdf="none") == ("", "", False) and rig.records() and not rig.helped()
    rig.set(CONTROL, "ActiveBuild", old)
    assert rig.go(kmdf="none") == ("", RESTART, True) and not rig.records()
    assert rig.value(CONTROL, "ActiveBuild") == old and rig.value(KIT, "Kmdf98Build") == old
    return count + 1


def optouts(rig):
    count = 0
    # /KMDF=none and an unticked component: retired, no KMDF, the selector gone.
    for options in (dict(kmdf="none"), dict(untick=1)):
        for records in (True, False):
            rig.legacy("microsoft", records)
            result, line, restart = rig.go(**options)
            assert result == "" and line.startswith(OPTOUT) and not restart, line
            rig.untouched()
            assert rig.key(CONTROL) is None and not rig.records() and rig.helped() == int(records)
            assert rig.value(KIT, "KmdfLegacyDone") == 2
            # A default run then selects nothing and says nothing.
            assert rig.go() == ("", "", False)
            rig.untouched()
            count += 1
    # Cut after the gate, before this kit's uninstaller: nothing is written.
    rig.legacy("microsoft")
    before = rig.state()
    rig.go(code=9, kmdf="none", lstop=83)
    assert rig.state() == before
    assert rig.go(kmdf="none")[1].startswith(OPTOUT)
    count += 1
    # Cut at each step, a default run keeps the opt-out and finishes.
    for cut in (75, 80, 81, 72, 73):
        rig.legacy("microsoft")
        rig.go(code=9, kmdf="none", lstop=cut)
        assert rig.value(KIT, "KmdfLegacyDone") == 2 and rig.value(CONTROL, "Route") == "microsoft", cut
        result, line, restart = rig.go()
        assert result == "" and line.startswith(OPTOUT) and not restart, (cut, line)
        rig.untouched()
        assert rig.key(CONTROL) is None and not rig.records(), cut
        count += 1
    # The marker cannot be written, or flushed: nothing else is changed; a
    # value this run wrote goes again, one that was there stays.
    for fault in (64, 65):
        rig.legacy("microsoft")
        before = rig.state()
        rig.go(code=2, kmdf="none", lstop=fault)
        assert rig.state() == before and "KMDF was not changed. Run Setup again." in rig.lines()[-1]
        for value in (1, 2):
            rig.set(KIT, "KmdfLegacyDone", value)
            before = rig.state()
            rig.go(code=2, lstop=fault)
            assert rig.state() == before
        assert rig.go()[1].startswith(OPTOUT)
        count += 1
    # What was there is put back but not flushed: said too.
    rig.legacy("microsoft")
    rig.set(KIT, "KmdfLegacyDone", 1)
    before = rig.state()
    rig.go(code=2, kmdf="none", lstop=79)
    assert rig.state() == before and "tick KMDF framework in the next Setup" in rig.lines()[-1]
    count += 1
    # Neither flushed nor deleted again: its own line, and a retry finishes.
    for kmdf in ("none", ""):
        rig.legacy("microsoft")
        rig.go(code=2, kmdf="none", lstop=66)
        assert "tick KMDF framework in the next Setup" in rig.lines()[-1]
        assert rig.value(KIT, "KmdfLegacyDone") == 2 and rig.value(KIT, "Refreshed") is None
        assert rig.go(kmdf=kmdf)[1].startswith(OPTOUT)
        count += 1
    # The selector cannot be deleted: kept, and the next run deletes it.
    rig.legacy("microsoft", False)
    result, line, restart = rig.go(kmdf="none", lstop=60)
    assert result == "" and rig.value(CONTROL, "Route") == "microsoft"
    assert rig.go()[1].startswith(OPTOUT) and rig.key(CONTROL) is None
    # Its flush fails: logged, and done.
    rig.legacy("microsoft", False)
    rig.go(kmdf="none", lstop=61)
    assert rig.key(CONTROL) is None and any("written to disk (error 1450)" in line for line in rig.lines())
    # An opt-out that ended in exit 6, then /KMDF=own whose commit fails.
    rig.legacy("microsoft")
    rig.go(answer=6, kmdf="none")
    assert rig.value(CONTROL, "Route") == "microsoft"
    result, line, restart = rig.go(kmdf="own", stop=99)
    assert rig.value(CONTROL, "Route") == "microsoft" and rig.value(KIT, "Kmdf98PriorRoute") is None
    # Asked for again: the choice against it is taken back first, or nothing is
    # installed.
    rig.legacy(records=False)
    rig.set(KIT, "KmdfLegacyDone", 2)
    assert rig.go(kmdf="own", lstop=64)[0].startswith("Setup could not record that KMDF is wanted")
    assert rig.value(KIT, "KmdfLegacyDone") == 2 and rig.value(KIT, "Kmdf98Setup") is None and rig.key(CONTROL) is None
    # 1 written over the 2 and neither flushed nor taken back: the retry
    # flushes before it goes on.
    for fault in (66, 65):
        assert rig.go(kmdf="own", lstop=fault)[0].startswith("Setup could not record that KMDF is wanted")
        assert rig.value(KIT, "KmdfLegacyDone") == 1 and rig.value(KIT, "Kmdf98Setup") is None
    rig.legacy(records=False)
    assert rig.go(kmdf="own", lstop=65)[0].startswith("Setup could not record that KMDF is wanted")
    assert rig.key(CONTROL) is None
    rig.set(KIT, "KmdfLegacyDone", 2)
    assert rig.go(kmdf="own")[0] == "" and rig.value(KIT, "KmdfLegacyDone") == 1
    rig.installed()
    assert rig.go() == ("", "", False)
    rig.installed()
    return count + 4


def removals(rig):
    """A removal cut short: the next run finishes it, and does not repair the
    own route the user was taking out."""
    count = 0

    def fail(**options):
        """The removal failing there, its record kept."""
        def step():
            assert rig.go(untick=1, **options)[0] != "", options
        step.__name__ = "fault " + str(options)
        return step

    def marked():
        pass

    def record():
        rig.set(KIT, "Kmdf98Setup", "removing")

    def route():
        record()
        with rig.key(CONTROL) as key:
            rig.reg.DeleteValue(key, "Route")

    def chosen():
        route()
        with rig.key(CONTROL) as key:
            rig.reg.DeleteValue(key, "ActiveBuild")

    def taken():
        assert rig.go(untick=1)[0] == "" and rig.value(KIT, "Kmdf98Setup") == "retired"

    # 2 written, its flush not seen: no removal goes on before it is flushed.
    for options in (dict(), dict(kmdf="none")):
        rig.legacy(records=False)
        rig.go(kmdf="own")
        rig.set(KIT, "KmdfLegacyDone", 2)
        before = rig.state()
        rig.go(code=2, lstop=65, **options)
        assert rig.state() == before
        rig.installed()
        assert rig.go(**options) == ("", "", False) and rig.key(CONTROL) is None
        count += 1
    for cut in (marked, record, route, chosen, fail(fault="remove_mark"), fail(fault="remove_created"),
                fail(fault="remove_get_activebuild"), fail(fault="remove_build"), fail(fault="remove_retired"),
                fail(fault="retired_created"), taken):
        for records in (True, False):
            for options in (dict(), dict(kmdf="none"), dict(untick=1), dict(kmdf="own")):
                rig.legacy("microsoft", records)
                rig.go(answer=6)
                rig.installed()
                if cut in (marked, record, route, chosen):
                    rig.set(KIT, "KmdfLegacyDone", 2)
                cut()
                kept = rig.records()
                result, line, restart = rig.go(**options)
                assert result == "" and not rig.records(), (cut.__name__, options, result)
                if options.get("kmdf") == "own":
                    rig.installed()
                    assert rig.value(KIT, "KmdfLegacyDone") == 1
                else:
                    rig.untouched()
                    assert rig.key(CONTROL) is None and rig.value(KIT, "KmdfLegacyDone") == 2, (cut.__name__, options)
                    assert line.startswith(OPTOUT) if kept else line == "", (cut.__name__, options, line)
                    assert rig.go() == ("", "", False)
                    rig.untouched()
                count += 1
    return count


def retries(rig):
    """After a committed own route and a retirement stopped by a file in use."""
    for options, own in ((dict(kmdf="none"), True), (dict(), True), (dict(kmdf="none", level=1), False),
                         (dict(untick=1), False), (dict(remove=1), False)):
        rig.legacy("microsoft")
        result, line, restart = rig.go(answer=6)
        assert "Run Setup again to finish." in line and RESTART in line and rig.records(), line
        rig.migrated()
        result, line, restart = rig.go(**options)
        assert result == "" and not rig.records() and rig.helped() == 1, (options, result)
        if own:
            assert line == RESTART, (options, line)
            rig.installed()
        else:
            assert line.startswith(OPTOUT), (options, line)
            assert rig.key(CONTROL) is None
            rig.swept()
            # Removing the own route does not bring the legacy route back.
            assert rig.go() == ("", "", False)
            assert rig.value(KIT, "Kmdf98Setup") is None
    count = 5
    # A partial registration under /KMDF=none: cut after Route = own it is
    # completed and kept; before that it is taken back.
    for stop, kept in ((7, True), (18, True), (4, False), (6, False)):
        rig.legacy("microsoft")
        rig.go(code=9, stop=stop)
        result, line, restart = rig.go(kmdf="none")
        assert result == "" and rig.helped() == 1 and not rig.records(), (stop, result)
        if kept:
            assert line == RESTART
            rig.installed()
        else:
            assert line.startswith(OPTOUT)
            rig.swept()
            assert rig.key(CONTROL) is None
            # Nothing unowned is left for a later install to refuse.
            assert rig.go(kmdf="own")[0] == ""
            rig.installed()
        count += 1
    # /REMOVE-KMDF or unticking over one cut before Route = own.
    for options in (dict(remove=1), dict(untick=1), dict(level=1, kmdf="none")):
        rig.legacy("microsoft")
        rig.go(code=9, stop=6)
        assert rig.value(CONTROL, "ActiveBuild") == rig.ident and rig.value(CONTROL, "Route") == "microsoft"
        result, line, restart = rig.go(**options)
        rig.swept()
        assert result == "" and line.startswith(OPTOUT) and rig.key(CONTROL) is None, (options, result, line)
        count += 1
    # The removal records the decision first; a failure stops it.
    for fault in (64, 65):
        rig.legacy(records=False)
        rig.go(kmdf="own")
        rig.installed()
        result, line, restart = rig.go(untick=1, lstop=fault)
        assert result.startswith("Setup could not record")
        rig.installed()
        assert rig.go(untick=1)[0] == "" and rig.value(KIT, "KmdfLegacyDone") == 2
        count += 1
    return count


def answers(rig):
    """Each answer of the helper: its line, and what goes on with it."""
    lines = {15: "Setup could not check whether anything is left in", 14: "were kept; they are not used.",
             5: "belong to another installation.", 11: "were kept for a check by hand.",
             6: "Run Setup again to finish.", 4: "Run Setup again to finish.", 2: "Run Setup again to finish."}
    count = 0
    for answer, text in lines.items():
        for kmdf in ("", "none"):
            rig.legacy("microsoft")
            result, line, restart = rig.go(answer=answer, kmdf=kmdf)
            assert result == "" and text in line and (RESTART if not kmdf else OPTOUT) in line, (answer, line)
            assert restart == (not kmdf)
            if kmdf:
                # The selector goes once the pair is settled, else the next
                # run finds the same sign.
                settled = answer in (15, 14, 11, 5)
                assert (rig.value(CONTROL, "Route") is None) == settled, answer
            else:
                rig.installed()
            count += 1
    # A helper that is not the one Setup carries, and one that cannot start.
    for fault in (62, 63):
        rig.legacy("microsoft")
        result, line, restart = rig.go(lstop=fault, kmdf="none")
        assert "Run Setup again to finish." in line and rig.records() and not rig.helped()
        assert rig.value(CONTROL, "Route") == "microsoft"
        assert any("was not run" in x or "could not be started" in x for x in rig.lines())
        assert rig.go()[1].startswith(OPTOUT) and not rig.records()
        count += 1
    return count


def fresh(rig):
    """No kit installed: a ledger an uninstall kept counts with the folder
    Setup installs to."""
    for name in ("InstallLocation", "Wdm600Files", "Wdm120Supplement", "WdmApproximate"):
        rig.legacy()
        break
    rig.legacy()
    data = rig.value(KIT, "KmdfFiles")
    rig.drop(KIT)
    rig.binary(KIT, "KmdfFiles", data)
    result, line, restart = rig.go(answer=11)
    assert result == "" and "for a check by hand" in line and RESTART in line, (result, line)
    rig.installed()
    assert rig.value(KIT, "KmdfFiles") == data
    return 1


def uninstalls(rig):
    count = 0
    # Over an own route and a pair no Setup retired, and over the pair alone.
    for own in (True, False):
        rig.legacy("microsoft")
        if own:
            rig.go(answer=6)
        assert rig.uninstall() == ""
        assert rig.helped() == 1 and rig.key(KIT) is None and rig.key(CONTROL) is None
        # A fresh default install then selects nothing.
        assert rig.go() == ("", "", False)
        rig.untouched()
        count += 1
    # A file in use, a refused or a missing helper: everything is in place.
    for options in (dict(answer=6), dict(answer=4), dict(lstop=62), dict(lstop=63)):
        rig.legacy("microsoft")
        rig.go(answer=6)
        rig.set(CONTROL, "Route", "own")
        before = rig.state()
        assert rig.uninstall(**options).startswith("Uninstall could not finish removing Microsoft's KMDF files")
        assert rig.state() == before
        assert rig.uninstall() == "" and rig.key(KIT) is None
        count += 1
    # The selector: none left after a settled answer, its failure a stop.
    # Nor does one that cannot be read.
    rig.legacy("microsoft", False)
    assert rig.uninstall(lstop=59).startswith("Uninstall could not finish removing the setting")
    assert rig.value(CONTROL, "Route") == "microsoft" and rig.value(KIT, "InstallLocation")
    rig.legacy("microsoft", False)
    assert rig.uninstall(lstop=60).startswith("Uninstall could not finish removing the setting")
    assert rig.value(CONTROL, "Route") == "microsoft" and rig.value(KIT, "InstallLocation")
    assert rig.uninstall(lstop=61) == "" and not rig.helped() and rig.key(CONTROL) is None and rig.key(KIT) is None
    assert any("written to disk (error 1450)" in line for line in rig.lines())
    # The key's values or subkeys cannot be listed: nothing is reported gone,
    # nothing kept is lost, and a retry finishes; its unnamed value goes too.
    for fault in (76, 77):
        for kept in (True, False):
            rig.legacy("microsoft")
            if kept:
                rig.set(KIT, RETAINED[0], 77)
            rig.set(KIT, "", "unnamed")
            rig.set(KIT + "\\Diagnostics", "Trace", 1)
            assert rig.uninstall(answer=14, lstop=fault) == "key", fault
            assert rig.key(KIT + "\\Diagnostics") is not None and rig.value(KIT, RETAINED[0]) == (77 if kept else None)
            assert rig.uninstall() == ""
            if kept:
                assert set(rig.registry(KIT)[KIT][0]) == {RETAINED[0]} and rig.key(KIT + "\\Diagnostics") is None
            else:
                assert rig.key(KIT) is None
            count += 1
    # The own route cannot be removed: the kit's key and record stay, the pair
    # is gone, and Uninstall again finishes.
    rig.legacy("microsoft")
    rig.go()
    assert rig.uninstall(fault="remove_build") not in ("", "key")
    assert rig.value(KIT, "Kmdf98Build") == rig.ident and rig.value(KIT, "InstallLocation")
    assert rig.uninstall() == "" and rig.key(KIT) is None and rig.key(CONTROL) is None
    count += 1
    # What the helper kept stays, for its owner; everything else goes.
    for answer, kept in ((5, ("KmdfFiles", *RETAINED)), (11, ("KmdfFiles", *RETAINED)), (14, RETAINED[:1])):
        rig.legacy("microsoft")
        for name in kept:
            if name != "KmdfFiles":
                rig.set(KIT, name, 77)
        rig.set(KIT + "\\Diagnostics", "Trace", 1)
        rig.set(KIT, "KmdfLegacyDone", 1)
        rig.go(answer=6)
        assert rig.uninstall(answer=answer) == ""
        values, _ = rig.registry(KIT)[KIT]
        assert set(values) == set(kept) and rig.key(KIT + "\\Diagnostics") is None, (answer, set(values))
        assert rig.value(CONTROL, "Route") is None
        # Again, with nothing but those left.
        count += 1
    # A journal of another folder, alone.
    rig.legacy(records=False)
    rig.binary(KIT, "KmdfPending", journal("C:\\WINDOWS\\SYSTEM\\DRIVERS"))
    assert rig.uninstall(answer=5) == ""
    assert set(rig.registry(KIT)[KIT][0]) == {"KmdfPending"}
    # Cut after the helper, and before the key goes: a retry ends the same.
    for cut in (74, 82):
        rig.legacy("microsoft")
        rig.set(KIT, RETAINED[0], 77)
        assert rig.uninstall(answer=14, lstop=cut, code=9) is None
        assert rig.uninstall() == "" and set(rig.registry(KIT)[KIT][0]) == {RETAINED[0]}
        assert rig.key(CONTROL) is None and not rig.helped()
        count += 1
    return count + 2


def registered95(rig):
    """Windows 95: Microsoft's pair registered with no ledger, as its earlier
    loader served it; left in place, and its drivers on the own route."""
    count = 0
    library = str(rig.pair / "wdf01000.sys")

    def pair(path=library, service="Wdf01000"):
        rig.legacy()
        with rig.key(KIT) as key:
            rig.reg.DeleteValue(key, "KmdfFiles")
        rig.set(MS_VERSIONS, "Service", service)
        rig.set(MS_SERVICE, "ImagePath", path)

    def kept():
        assert rig.value(MS_VERSIONS, "Service") == "Wdf01000" and rig.value(MS_SERVICE, "ImagePath")
        assert sorted(p.name for p in rig.pair.iterdir()) == ["wdf01000.sys", "wdfldr.sys"]
        assert not rig.helped()
        assert any("have no record of an earlier kit's" in line for line in rig.lines())

    # The 98 family has no such rule.
    pair()
    assert rig.go() == ("", "", False)
    rig.untouched()
    rig.program = "legacy95.exe"
    try:
        for path in (library, library.upper(), "\\??\\" + library):
            pair(path)
            assert rig.go() == ("", RESTART, True), path
            rig.migrated()
            kept()
            # Removed later, it does not come back, with the registration
            # still there.
            assert rig.go(untick=1)[0] == ""
            assert rig.go() == ("", "", False)
            rig.untouched()
            kept()
            count += 1
        # Not the kit's: another service or path, a journal, an own route.
        for path, service in (("C:\\OTHER\\WKWDF\\wdf01000.sys", "Wdf01000"),
                              ("System32\\Drivers\\wdf01000.sys", "Wdf01000"), (library, "Other")):
            pair(path, service)
            assert rig.go() == ("", "", False), (path, service)
            rig.untouched()
            count += 1
        pair()
        rig.binary(KIT, "KmdfPending", journal(rig.pair))
        rig.go(answer=6)
        rig.untouched()
        # A Route that is there, though it is not text, is not a missing one.
        for route in ("", b"\x01\x02"):
            pair()
            (rig.set if route == "" else rig.binary)(CONTROL, "Route", route)
            assert rig.go() == ("", "", False)
            assert rig.value(CONTROL, "Route") == route and rig.key(SERVICE) is None
            count += 1
        # No kit installed: nothing served that registration.
        pair()
        rig.drop(KIT)
        assert rig.go() == ("", "", False)
        rig.untouched()
        # Cut inside the commit, completed; failed, taken back with no Route.
        for cut in (dict(lstop=80), dict(lstop=70), dict(stop=6), dict(stop=7), dict(stop=18), dict(lstop=71)):
            pair()
            rig.go(code=9, **cut)
            result, line, restart = rig.go()
            assert result == "", cut
            rig.installed()
            kept()
            assert rig.go() == ("", "", False), cut
            count += 1
        pair()
        result, line, restart = rig.go(stop=99)
        assert result.startswith("Setup could not register") and rig.key(CONTROL) is None
        kept()
        assert rig.go() == ("", RESTART, True)
        # The opt-out: said once, kept, the pair left.
        pair()
        result, line, restart = rig.go(kmdf="none")
        assert result == "" and line.startswith(OPTOUT) and rig.value(KIT, "KmdfLegacyDone") == 2
        kept()
        assert rig.go() == ("", "", False)
        # KmdfLegacyDone not written at the migration: the own route's removal
        # writes it first, whatever is detected then.
        pair()
        assert rig.go(lstop=64) == ("", RESTART, True) and rig.value(KIT, "KmdfLegacyDone") is None
        result, line, restart = rig.go(untick=1, lstop=65)
        assert result.startswith("Setup could not record")
        rig.installed()
        assert rig.go(untick=1)[0] == "" and rig.go() == ("", "", False)
        rig.untouched()
        # A refused condition stops Setup with nothing changed.
        pair()
        rig.set(VERSIONS, "Service", "Other")
        before = rig.state()
        rig.go(code=2)
        assert rig.state() == before and UNUSED in rig.lines()[-1]
        # A registration that a retirement kept (exit 14) selects nothing later.
        pair()
        rig.binary(KIT, "KmdfFiles", ledger(rig.pair))
        rig.go(answer=14)
        rig.migrated()
        assert rig.go(untick=1)[0] == "" and rig.go() == ("", "", False)
    finally:
        rig.program = "legacy.exe"
    return count + 8


def folders(rig):
    """The folder an uninstall can leave, which a fresh install takes."""
    def only():
        return rig.go(kmdf="folder")[0] == "1"

    rig.legacy()
    data = rig.value(KIT, "KmdfFiles")
    # A record that names the folder admits it with any file in it.
    (rig.pair / "OTHER.TXT").write_bytes(b"x")
    assert only()
    rig.binary(KIT, "KmdfFiles", ledger("C:\\OTHER\\WKWDF"))
    assert not only()
    rig.binary(KIT, "KmdfPending", journal(rig.pair))
    assert only()
    for bad in (b"\4" + journal(rig.pair)[1:], journal(rig.pair)[:4] + b"\3" + journal(rig.pair)[5:],
                journal(rig.pair)[:8] + b"\2" + journal(rig.pair)[9:], journal(rig.pair)[:300]):
        rig.binary(KIT, "KmdfPending", bad)
        assert not only(), bad[:9]
    # An earlier helper's journal has the same head.
    rig.binary(KIT, "KmdfPending", b"\1" + journal(rig.pair)[1:])
    assert only()
    rig.drop(KIT)
    rig.binary(KIT, "KmdfFiles", b"\2" + data[1:])
    assert not only()
    rig.set(KIT, "KmdfFiles", str(rig.pair))
    assert only()
    rig.raw(KIT, "KmdfFiles", str(rig.pair).encode() + b"\0extra\0")
    assert not only()
    rig.drop(KIT)
    assert not only()
    (rig.pair / "OTHER.TXT").unlink()
    # With no record, only the files an uninstall can leave.
    assert only()
    (rig.pair / "wdf01000.sys").unlink()
    (rig.pair / "Windows6.1-KB2685811-x86.cab").write_bytes(b"x")
    assert only()
    (rig.pair / "sub").mkdir()
    assert not only()
    (rig.pair / "sub").rmdir()
    (rig.kit / "README.TXT").write_bytes(b"x")
    assert not only()
    rig.binary(KIT, "KmdfFiles", data)
    assert not only()
    (rig.kit / "README.TXT").unlink()
    shutil.rmtree(rig.pair)
    assert not only()
    rig.pair.write_bytes(b"a file")
    assert not only()
    rig.pair.unlink()
    return 19


# (label, the part that must fail, file, old, new)
ALTERED = (
    ("the stop before changes dropped", "refusals",
     "setup_kmdf_legacy.nsh",
     "    Call KmdfLegacyRefuse\n", "    Goto gate_out\n"),
    ("the prior selector not recorded", "interrupted",
     "setup_kmdf98.nsh",
     "  Call KmdfLegacyBeforeCommit\n", '  StrCpy $0 ""\n'),
    ("the selector not put back", "failures",
     "setup_kmdf98.nsh",
     '      StrCpy $Kmdf98RouteWas "microsoft"\n', '      StrCpy $Kmdf98RouteWas ""\n'),
    ("the pair retired after a failed commit or repair", "repairs",
     "setup_kmdf_legacy.nsh",
     '    StrCmp $KmdfResult "" 0 end_later\n    Push 1\n', "    Push 1\n"),
    ("the opt-out not recorded", "optouts",
     "setup_kmdf_legacy.nsh",
     "    Goto optout_out\n  ${EndIf}\n  Push 2\n  Call KmdfLegacyMark\n",
     '    Goto optout_out\n  ${EndIf}\n  StrCpy $0 ""\n'),
    ("the pair retired before the commit is read back", "selection",
     "setup_kmdf98.nsh",
     "  !insertmacro Kmdf98Tamper\n", "  !insertmacro Kmdf98Tamper\n  Call KmdfLegacyRetire\n"),
    ("the pair retired beside an own route that is not whole", "repairs",
     "setup_kmdf_legacy.nsh",
     "      Call KmdfLegacyOwnWhole\n", "      StrCpy $0 1\n"),
    ("a removal cut short repaired", "removals",
     "setup_kmdf_legacy.nsh",
     "  ${If} $KmdfLegacyDone == 2\n", "  ${If} $KmdfLegacyDone == 3\n"),
    ("the prior selector's deletion not flushed", "failures",
     "setup_kmdf_legacy.nsh",
     "  !insertmacro KmdfLegacyFlushFault 69\n  StrCmp $0 0 0 committed_kept\n", ""),
    ("the uninstaller's own route removed first", "uninstalls",
     "program",
     "  Call un.KmdfLegacyFirst\n", "  Call un.Kmdf98Remove\n  Call un.KmdfLegacyFirst\n"),
    ("the selector deleted whatever the helper answered", "answers",
     "setup_kmdf_legacy.nsh",
     "    Call KmdfLegacySettled\n    ${If} $0 == 1\n", "    Call KmdfLegacySettled\n    ${If} $0 >= 0\n"),
    ("the helper run without its digest", "answers",
     "setup_kmdf_legacy.nsh",
     '  ${If} $0 != "${KMDF_HELPER_SHA256}"\n', '  ${If} $0 == ""\n'),
    ("the uninstaller going on after exit 6", "uninstalls",
     "setup_kmdf_legacy.nsh",
     "  Call un.KmdfLegacySettled\n", "  StrCpy $0 1\n"),
    ("Windows 95's pair with no ledger not counted", "registered95",
     "setup_kmdf_legacy.nsh",
     "    Call KmdfLegacyRegistered95\n", '    StrCpy $0 0\n'),
    ("the records deleted with the key", "uninstalls",
     "setup_kmdf_legacy.nsh",
     '  StrCmp $1 "KmdfFiles" done\n', '  StrCmp $1 "KmdfFilesX" done\n'),
)


def cases(rig):
    total = 0
    for part in (selection, refusals, interrupted, failures, repairs, optouts, removals, retries, answers, fresh, uninstalls,
                 registered95, folders):
        try:
            count = part(rig)
        except AssertionError:
            print("\n".join(rig.lines()[-20:]))
            raise
        print("setup_kmdf_legacy_test: %s: %d cases" % (part.__name__, count))
        total += count
    return total


def with_rig(run):
    with tempfile.TemporaryDirectory(prefix="kmdf-legacy-") as path:
        kit = Path(Path(tempfile.gettempdir()).anchor) / ("KL" + secrets.token_hex(3).upper())
        kit.mkdir()
        rig = Rig(Path(path), kit)
        try:
            return run(Path(path), rig)
        finally:
            rig.drop()
            shutil.rmtree(kit, ignore_errors=True)


def altered(makensis):
    for label, part, name, old, new in ALTERED:
        def run(scratch, rig):
            compile_program(makensis, scratch, (name, old, new))
            try:
                globals()[part](rig)
            except AssertionError:
                return True
            return False
        assert with_rig(run), label
        print("setup_kmdf_legacy_test: altered: %s: %s rejects it" % (label, part))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compile-only", action="store_true")
    parser.add_argument("--altered", action="store_true")
    args = parser.parse_args()
    if os.name != "nt":
        print("setup_kmdf_legacy_test: needs Windows, skipped")
        return 0
    makensis = shutil.which("makensis")
    if not makensis:
        print("setup_kmdf_legacy_test: needs the compiler, skipped")
        return 1 if args.compile_only else 0

    def run(scratch, rig):
        compile_program(makensis, scratch)
        return 0 if args.compile_only else cases(rig)
    count = with_rig(run)
    print("setup_kmdf_legacy_test: " + ("compiled" if args.compile_only else "%d cases passed" % count))
    if args.altered:
        altered(makensis)
    return 0


if __name__ == "__main__":
    sys.exit(main())
