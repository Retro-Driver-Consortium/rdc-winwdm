#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Compile and run the KMDF switch and availability policy of DESKTOP Setup
(src/installer/setup_kmdf.nsh) with simulated systems and installs."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"

# (system, installed version, switches) -> None for a refused request, else
# "available|selected|accepted|requested|dir".
CASES_OWN_PAIR = [
    ("NT3", "1.9", "", "0|0|0||"),
    ("NT4", "", "", "1|1|0|own|"),
    ("NT4SP3", "", "", "1|1|0|own|"),
    ("NT4", "", "/KMDF=own", "1|1|0|own|"),
    ("NT4", "", "/KMDF=own /ACCEPTMSLICENSE", None),
    ("NT4", "", "/KMDF=own /KMDFDIR=C:\\pair", None),
    ("NT4", "", "/KMDF=none /ACCEPTMSLICENSE", None),
    ("NT4", "own", "", "1|1|0|own|"),
    ("NT4", "own", "/KMDF=own", "1|1|0|own|"),
    ("NT4", "own", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("NT4", "own", "/REMOVE-KMDF", "1|0|0||"),
    ("NT4", "", "/KMDF=1.9", None),
    ("NT4", "", "/KMDF=1.9 /ACCEPTMSLICENSE", "1|1|1|1.9|"),
    ("NT4", "", "/ACCEPTMSLICENSE", "1|1|1|own|"),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=C:\\pair", "1|1|0|1.11|C:\\pair"),
    ("NT4", "", "/KMDF=1.11", None),
    ("NT4", "", "/KMDFDIR=C:\\pair", None),
    ("NT4", "", "/KMDF=1.9 /KMDFDIR=C:\\pair /ACCEPTMSLICENSE", None),
    ("NT4", "", "/KMDF=2.0", None),
    ("NT4", "", "/KMDF=", None),
    ("NT4", "", "/KMDFX=1.9", None),
    ("NT4", "", "/KMDFDIRX=C:\\p", None),
    ("NT4", "", "/KMDF=none", "1|0|0|none|"),
    ("NT4", "", "/KMDF=1.9 /KMDF=none /ACCEPTMSLICENSE", None),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=C:\\a /KMDFDIR=C:\\b", None),
    ("NT4", "", "/KMDF=1.9 /ACCEPTMSLICENSE=0", None),
    ("NT4", "1.9", "/REMOVE-KMDF=0", None),
    ("NT4", "", "/REMOVE-KMDF", None),
    ("WIN95", "", "", "0|0|0||"),
    ("WIN98SE", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WINME", "", "/KMDF=1.11 /KMDFDIR=C:\\pair", None),
    ("WIN2000", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WIN2000", "", "/REMOVE-KMDF", None),
    ("WIN2000", "", "", "1|1|0|own|"),
    ("WIN2000", "", "/KMDF=own", "1|1|0|own|"),
    ("WINXP", "", "", "1|1|0|own|"),
    ("WINXP", "", "/KMDF=own", "1|1|0|own|"),
    ("WINXP", "", "/NDISLEVEL=6.20", "1|0|0|own|"),
    ("WINXP", "", "/NDISLEVEL=6.20 /KMDF=own", None),
    ("WINXP", "own", "/NDISLEVEL=6.20", None),
    ("WINXP", "own", "/TESTREPAIR=1 /NDISLEVEL=6.20", None),
    ("WIN2003", "", "/NDISLEVEL=6.20", "1|0|0|own|"),
    ("WINXP", "own", "", "1|1|0|own|"),
    ("WINXP", "own", "/REMOVE-KMDF", "1|0|0||"),
    ("WINXP", "", "/KMDF=none", "1|0|0|none|"),
    ("WINXP", "existing", "", "1|1|0||"),
    ("WIN2003", "", "", "1|1|0|own|"),
    ("WINVISTA", "", "/KMDF=own", "1|1|0|own|"),
    ("AMD64", "", "", "0|0|0||"),
    ("AMD64", "", "/KMDF=own", None),
    ("AMD64", "own", "/KMDF=own", None),
    ("AMD64", "own", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN7", "", "/KMDF=own", None),
    ("WIN95", "", "/KMDF=own", None),
    ("NT4", "1.9", "", "1|1|0||"),
    ("NT4", "1.9", "/REMOVE-KMDF", "1|0|0||"),
    ("NT4", "1.9", "/KMDF=none", "1|0|0|none|"),
    ("NT4", "1.9", "/KMDF=1.9 /ACCEPTMSLICENSE", "1|1|1|1.9|"),
    ("NT4", "1.9", "/KMDF=1.11 /KMDFDIR=C:\\pair", None),
    ("NT4", "1.9", "/REMOVE-KMDF /KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("NT4", "1.11", "/KMDF=1.11 /KMDFDIR=C:\\pair", "1|1|0|1.11|C:\\pair"),
    ("NT4", "1.11", "/REMOVE-KMDF", "1|0|0||"),
]

CASES_AMD64 = [case for case in CASES_OWN_PAIR if case[0] != "AMD64"] + [
    ("AMD64", "", "", "1|1|0|own|"),
    ("AMD64", "", "/KMDF=own", "1|1|0|own|"),
    ("AMD64", "", "/NDISLEVEL=6.20", "1|1|0|own|"),
    ("AMD64", "own", "/REMOVE-KMDF", "1|0|0||"),
    ("VISTA64", "", "/KMDF=own", None),
]


# The same, in a build without the own pair: the component is off by default,
# no route is silent-installed and /KMDF=own is refused.
CASES_NO_PAIR = [
    ("NT3", "1.11", "", "0|0|0||"),
    ("NT4", "", '/KMDF=1.11 /KMDFDIR="C:\\pair', None),
    ("WIN2000", "", '/OTHER="a', "0|0|0||"),
    ("NT4", "", "", "1|0|0||"),
    ("NT4SP3", "", "", "1|0|0||"),
    ("NT4", "", "/KMDF=own", None),
    ("NT4", "", "/KMDF=own /ACCEPTMSLICENSE", None),
    ("NT4", "", "/KMDF=none", "1|0|0|none|"),
    ("NT4", "", "/KMDF=1.9", None),
    ("NT4", "", "/KMDF=1.9 /ACCEPTMSLICENSE", "1|1|1|1.9|"),
    ("NT4", "", "/ACCEPTMSLICENSE", "1|0|1||"),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=C:\\pair", "1|1|0|1.11|C:\\pair"),
    ("NT4", "", "/KMDF=1.11", None),
    ("NT4", "", "/REMOVE-KMDF", None),
    ("NT4", "1.9", "", "1|1|0||"),
    ("NT4", "1.9", "/REMOVE-KMDF", "1|0|0||"),
    ("NT4", "1.9", "/KMDF=none", "1|0|0|none|"),
    ("NT4", "1.9", "/KMDF=own", None),
    ("WIN95", "", "", "0|0|0||"),
    ("WIN98SE", "", "/KMDF=own", None),
    ("WIN98SE", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WIN2000", "", "", "0|0|0||"),
    ("WIN2000", "", "/KMDF=own", None),
    ("WIN2000", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
]

# The 98 SE and Me cold payload (design record 0146): the own route opt-in,
# the WDM level raised when it is chosen, no Microsoft route, and nothing on
# 98 FE (its own refusal) or 95.
CASES_98 = [
    # Opt-in on 98 SE and Me (maintainers): offered, unticked, level untouched.
    ("WIN98SE", "", "", "1|0|0||"),
    ("WINME", "", "", "1|0|0||"),
    ("WIN98SE", "", "/KMDF=own", "1|1|0|own|"),
    ("WINME", "", "/KMDF=own", "1|1|0|own|"),
    ("WINME", "", "/KMDF=none", "1|0|0|none|"),
    ("WIN98SE", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WINME", "", "/KMDF=1.11 /KMDFDIR=C:\\pair", None),
    ("WIN98SE", "", "/REMOVE-KMDF", None),
    ("WIN98", "", "", "0|0|0||"),
    ("WIN98", "", "/KMDF=own", None),
    ("WIN95", "", "/KMDF=own", None),
    ("WIN98SE", "own98", "", "1|1|0|own|"),
    ("WINME", "own98", "/KMDF=own", "1|1|0|own|"),
    ("WIN98SE", "own98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN98SE", "own98", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
]

REPAIR_CASES = [
    ("NT3", "1.9", "/TESTREPAIR=1", "0|0|0||"),
    ("NT4SP3", "1.11", "/TESTREPAIR=1", "1|1|0|own|"),
    ("NT4", "1.9", "/TESTREPAIR=1", "1|1|0|own|"),
    ("WINXP", "1.9", "/TESTREPAIR=1", "1|1|0|own|"),
    ("WINXP", "1.9", "/TESTREPAIR=1 /REMOVE-KMDF", None),
]

TOKEN_CASES = [
    ("NT4", "", '/KMDF=1.11 /KMDFDIR="C:\\"', "1|1|0|1.11|C:\\"),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=D:\\", "1|1|0|1.11|D:\\"),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=pair", None),
    ("NT4", "", '/KMDF=1.11 /KMDFDIR="C:\\pair', None),
    ("WIN98SE", "", '/OTHER="a', "0|0|0||"),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=C:pair", None),
    ("NT4", "", "/KMDF=1.11 /KMDFDIR=\\\\srv\\share\\pair", "1|1|0|1.11|\\\\srv\\share\\pair"),
    ("NT4", "", r'/KMDF=1.11 /KMDFDIR="C:\framework pair\"', r"1|1|0|1.11|C:\framework pair"),
    ("NT4", "", r'/KMDF=1.9 /OTHER="/ACCEPTMSLICENSE"', None),
    ("NT4", "", r'/KMDF=1.9 /OTHER="words /ACCEPTMSLICENSE more"', None),
    ("NT4", "", r'/KMDF=1.9 /OTHER=x/ACCEPTMSLICENSE', None),
    ("NT4", "", "/KMDF=1.9 /OTHER=" + "x" * 1024 + " /ACCEPTMSLICENSE", None),
    ("NT4", "cleanup", "/REMOVE-KMDF", "1|0|0||"),
    ("NT4", "", r'/KMDF=1.11 /KMDFDIR="C:\pair /ACCEPTMSLICENSE /REMOVE-KMDF /KMDFX=bad\"',
     r"1|1|0|1.11|C:\pair /ACCEPTMSLICENSE /REMOVE-KMDF /KMDFX=bad"),
    ("NT4", "", r'/KMDF=1.11 /KMDFDIR="C:\pair /KMDF=1.9" /ACCEPTMSLICENSE',
     r"1|1|1|1.11|C:\pair /KMDF=1.9"),
]

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "KMDF policy test"
OutFile "kmdf.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"
!define ARP "kit"
Var LevelSystem
Var Wdm600Machine
Var Target
Var WdmRequested
Var WdmLevelPageChoice
Var KmdfNeedsLevel600
Var KmdfPreviousWdmTarget
Var KmdfPreviousApproximate
Var Approximate
Var Wdm9x
Var WdmNtAddon
Var NativeWdm
Var Maintenance
Var RepairInstall
Var KmdfAvail
Var KmdfRequested
Var KmdfDir
Var KmdfAccepted
Var KmdfRemoveRequested
Var KmdfInstalled
Var KmdfLevelVersion
Var KmdfExplicit
Var TestInstalled
Var TestX64
Var TestNt52
Var Test2000
Var KmdfOwnRecord
Var Kmdf98Record
Var KmdfOwnArch
Var KmdfOwnHosted
Var KmdfMsAvail
Var XpChildNdis
Var XpChildWpa
Section /o "KMDF" SecKmdf
SectionEnd
Section /o "WPA" SecWpa
SectionEnd
@FUNCTIONS@
Function AppendSetupLog
  Pop $0
  FileOpen $1 "$EXEDIR\failure.log" a
  FileWrite $1 "$0$\r$\n"
  FileClose $1
FunctionEnd
Function .onInit
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTOS=" $LevelSystem
  ${GetOptions} $0 "/TESTINST=" $TestInstalled
  ${GetOptions} $0 "/TESTREPAIR=" $RepairInstall
  StrCpy $TestX64 0
  StrCpy $TestNt52 0
  StrCpy $Test2000 0
  ${If} $LevelSystem == "AMD64"
    StrCpy $TestNt52 1
    StrCpy $Wdm600Machine "amd64"
  ${EndIf}
  ${If} $LevelSystem == "AMD64"
  ${OrIf} $LevelSystem == "VISTA64"
    StrCpy $TestX64 1
    ${If} $TestNt52 == 1
      StrCpy $LevelSystem "WIN2003"
    ${Else}
      StrCpy $LevelSystem "WINVISTA"
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN2000"
    StrCpy $Test2000 1
  ${EndIf}
  StrCpy $NativeWdm ""
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
  ${OrIf} $LevelSystem == "WIN2000"
  ${OrIf} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
  ${OrIf} $LevelSystem == "WINVISTA"
  ${OrIf} $LevelSystem == "WIN7"
    StrCpy $NativeWdm "native"
  ${EndIf}
  StrCpy $Maintenance 0
  ${If} $TestInstalled != ""
  ${AndIf} $RepairInstall == ""
    StrCpy $Maintenance 1
  ${EndIf}
  StrCpy $KmdfNeedsLevel600 0
  StrCpy $Target "1.20"
  StrCpy $Approximate ""
  StrCpy $Wdm9x ""
  StrCpy $WdmNtAddon ""
  Call KmdfReadInstalled
  Call KmdfConfigure
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    ${GetParameters} $0
    ${GetOptions} $0 "/NDISLEVEL=" $1
    ${If} $1 == "6.20"
      StrCpy $XpChildNdis 1
      Call XpChildPlan
      Call KmdfUpdateLevel600
    ${EndIf}
  ${EndIf}
FunctionEnd
Section "-x"
  FileOpen $0 "$EXEDIR\result.txt" w
  StrCpy $1 0
  ${If} ${SectionIsSelected} ${SecKmdf}
    StrCpy $1 1
  ${EndIf}
  FileWrite $0 "$KmdfAvail|$1|$KmdfAccepted|$KmdfRequested|$KmdfDir|$KmdfOwnHosted|$KmdfNeedsLevel600"
  ; Model the automatic WDM choice and the user going Back to untick KMDF.
  ${If} $KmdfNeedsLevel600 == 1
    StrCpy $Target "6.00"
    !insertmacro UnselectSection ${SecKmdf}
    Call KmdfUpdateLevel600
    FileWrite $0 "|$KmdfNeedsLevel600|$Target"
  ${EndIf}
  ; Microsoft's route on NT 4.0 (record 0086): WDM 6.00 with the opt-in,
  ; and both put back when the user goes Back to untick KMDF.
  ${If} $KmdfNeedsLevel600 == 2
    StrCpy $Target "6.00"
    StrCpy $Approximate 1
    !insertmacro UnselectSection ${SecKmdf}
    Call KmdfUpdateLevel600
    FileWrite $0 "|$KmdfNeedsLevel600|$Target|$Approximate"
  ${EndIf}
  ${If} $RepairInstall != ""
    FileWrite $0 "|$KmdfInstalled"
  ${EndIf}
  FileClose $0
  SetErrorLevel 0
  Quit
SectionEnd
'''


def function(text, name):
    match = re.search(r"^Function " + re.escape(name) + r"\n.*?^FunctionEnd\n", text, re.M | re.S)
    if not match:
        raise RuntimeError("Missing " + name)
    return match.group()


SWITCHLINE_PROGRAM = r"""Unicode false
Name "switchline"
OutFile "line.exe"
RequestExecutionLevel user
!include "FileFunc.nsh"
!insertmacro GetParameters
!include "setup_cmdline.nsh"
Section
  Call SwitchLine
  FileOpen $1 "$EXEDIR\result.txt" w
  FileWrite $1 "$0"
  FileClose $1
SectionEnd
"""

# (command line, text the result must not contain, text it must contain)
SWITCHLINE_CASES = [
    ('/A /OTHER="notes /NDIS more" /B', "/NDIS", "/A /OTHER=_"),
    ('/A /OTHER="notes /WPA more" /Winmm95Test', "/WPA", "/Winmm95Test"),
    ('/OTHER="never closed /NDIS /WPA', "/NDIS", "/OTHER=_"),
    ("/NDIS /WPA", "", "/NDIS /WPA"),
    ('/WDM="1.20" /X', "", "/WDM=1.20 /X"),
    ('"/NDIS" /X', "", "/NDIS /X"),
    ('/KMDFDIR="C:\\a /NDIS b" /WPA', "/NDIS", "/WPA"),
]


def run_switchline(makensis):
    with tempfile.TemporaryDirectory(prefix="kmdf-line-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        shutil.copyfile(INSTALLER / "setup_cmdline.nsh", scratch / "setup_cmdline.nsh")
        (scratch / "line.nsi").write_text(SWITCHLINE_PROGRAM, encoding="ascii")
        subprocess.run([makensis, "/V2", "line.nsi"], cwd=scratch, env=environment, check=True)
        for line, absent, present in SWITCHLINE_CASES:
            (scratch / "result.txt").unlink(missing_ok=True)
            subprocess.run(str(scratch / "line.exe") + " /S " + line, cwd=scratch,
                           env=environment, timeout=15)
            result = (scratch / "result.txt").read_text(encoding="ascii")
            if (absent and absent in result) or present not in result or '"' in result:
                raise RuntimeError(f"SwitchLine {line!r}: got {result!r}")
        return len(SWITCHLINE_CASES)


def run_cases(makensis, functions, define, cases, compile_only=False):
    with tempfile.TemporaryDirectory(prefix="kmdf-policy-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        (scratch / "kmdf.nsi").write_text(PROGRAM.replace("@FUNCTIONS@", functions), encoding="ascii")
        flags = [] if define == "KMDF_NO_PAIR" else ["/DKMDF_OWN_PAIR"]
        if define == "KMDF_OWN_AMD64":
            flags.append("/DKMDF_OWN_AMD64")
        if define == "KMDF_OWN_98":
            flags.append("/DKMDF_OWN_98")
        subprocess.run([makensis, "/V2", *flags, "kmdf.nsi"], cwd=scratch, env=environment, check=True,
                       creationflags=subprocess.CREATE_NO_WINDOW)
        if compile_only:
            return 0
        output = scratch / "result.txt"
        failure_log = scratch / "failure.log"
        for system, installed, switches, expected in cases:
            output.unlink(missing_ok=True)
            failure_log.unlink(missing_ok=True)
            args = [str(scratch / "kmdf.exe"), "/S", "/TESTOS=" + system]
            if installed:
                args.append("/TESTINST=" + installed)
            command = subprocess.list2cmdline(args) + " " + switches
            run = subprocess.run(command, cwd=scratch, env=environment, timeout=15)
            result = output.read_text(encoding="ascii") if output.is_file() else None
            hosted = int(define != "KMDF_NO_PAIR" and system in ("NT4", "NT4SP3"))
            raised = ("WINXP", "WIN2003", "WINVISTA", "AMD64")
            if define == "KMDF_OWN_98":
                raised += ("WIN98SE", "WINME")
            needs_600 = system in raised and expected == "1|1|0|own|"
            fields = expected.split("|") if expected else []
            microsoft = (system in ("NT4", "NT4SP3") and fields[1:2] == ["1"] and
                         fields[3:4] in (["1.9"], ["1.11"]) and installed not in ("1.9", "1.11"))
            installed_ms = (system in ("NT3", "NT4", "NT4SP3") and installed in ("1.9", "1.11"))
            level_result = ("3" if installed_ms else "1|0|1.20" if needs_600
                            else "2|0|1.20|" if microsoft else "0")
            installed_result = "|" if "/TESTREPAIR=1" in switches.split() else ""
            want = ((2, None) if expected is None else
                    (0, f"{expected}|{hosted}|{level_result}{installed_result}"))
            if (run.returncode, result) != want:
                raise RuntimeError(f"{define} {system} {installed} {switches}: got {(run.returncode, result)}, expected {want}")
            if expected is None and (not failure_log.is_file() or
                                     "Setup exit 2" not in failure_log.read_text(encoding="ascii")):
                raise RuntimeError(f"{define} {system} {installed} {switches}: missing silent abort diagnostic")
        return len(cases)


def run_remove_result(makensis, source, compile_only):
    removal = function(source, "${prefix}KmdfRemove")
    if not re.search(r"^\s*done:\s*$", removal, re.M):
        raise RuntimeError("Missing done label in Setup KMDF removal")
    repair = re.search(r"^!define KMDF_REPAIR_CODE (\d+)$", source, re.M)
    core = (SRC / "qa/wkwdfx/wkwdfx_core.h").read_text(encoding="ascii")
    helper_repair = re.search(r"\bWKWDFX_REPAIR\s*=\s*(\d+)", core)
    if not repair or not helper_repair or int(repair[1]) != int(helper_repair[1]):
        raise RuntimeError("Setup and WKWDFX disagree on the KMDF repair exit code")
    repair_code = int(repair[1])
    branch = removal[removal.index("  StrCmp $0 ${KMDF_OWNERSHIP_REFUSED} clean_files"):]
    branch = branch[:branch.index("  clean_files:")]
    defines = "\n".join(re.search(r"^!define " + name + r" \d+$", source, re.M)[0]
                        for name in ("KMDF_OWNERSHIP_REFUSED", "KMDF_REPAIR_CODE"))
    program = r"""Unicode false
Name "KMDF remove result"
OutFile "remove.exe"
RequestExecutionLevel user
SilentInstall silent
Var KmdfResult
@DEFINES@
Function RemovalResult
@BRANCH@
  clean_files:
    StrCpy $KmdfResult "cleanup"
    Goto done
  fail:
    StrCpy $KmdfResult "failure"
  done:
FunctionEnd
Section
  FileOpen $1 "$EXEDIR\result.txt" w
@CASES@
  FileClose $1
SectionEnd
"""
    cases = {
        (0, "1.11"): "cleanup",
        (4, "1.11"): "failure",
        (5, "1.11"): "cleanup",
        # The helper reports an unowned Wdf01000 ImagePath during rollback.
        (repair_code, ""): "cleanup",
        (repair_code, "1.11"): (
            "The NT KMDF registration has no protected ownership record. "
            "Remove the foreign registration through its owning product, or have an administrator "
            "resolve an orphaned registration. Use WKWDFX install to repair a matching registration."),
    }
    commands = "\n".join(
        f'  StrCpy $0 {code}\n  StrCpy $R5 "{version}"\n'
        f'  Call RemovalResult\n  FileWrite $1 "$KmdfResult$\\r$\\n"'
        for code, version in cases)
    with tempfile.TemporaryDirectory(prefix="kmdf-remove-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        (scratch / "remove.nsi").write_text(
            program.replace("@BRANCH@", branch).replace("@DEFINES@", defines).replace("@CASES@", commands),
            encoding="ascii")
        subprocess.run([makensis, "/V2", "remove.nsi"], cwd=scratch, env=environment,
                       check=True, creationflags=subprocess.CREATE_NO_WINDOW)
        if compile_only:
            return 0
        subprocess.run([str(scratch / "remove.exe"), "/S"], cwd=scratch,
                       env=environment, check=True, timeout=15)
        results = (scratch / "result.txt").read_text(encoding="ascii").splitlines()
        if results != list(cases.values()):
            raise RuntimeError(f"Microsoft KMDF removal results: {results!r}")
        return len(cases)


def main():
    source = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii").replace("\r\n", "\n")
    functions = ""
    for name in ("KmdfAvailable", "InvalidKmdf", "ReadKmdfSwitches", "KmdfUpdateLevel600",
                 "KmdfReadInstalled", "KmdfConfigure"):
        functions += function(source, name)
    for variable in ("$KmdfInstalled", "$KmdfLevelVersion"):
        read = f'ReadRegStr {variable} HKLM "${{ARP}}" "KmdfVersion"'
        if functions.count(read) != 1:
            raise RuntimeError("Missing the installed-version read into " + variable)
        functions = functions.replace(read, f"StrCpy {variable} $TestInstalled")
    functions = functions.replace('${If} ${RunningX64}', '${If} $TestX64 == 1')
    functions = functions.replace('${If} ${IsWin2000}', '${If} $Test2000 == 1')
    functions = functions.replace('${If} ${IsWinXP}\n        ${OrIf} ${IsWin2003}',
                                  '${If} $TestNt52 == 1')
    functions = functions.replace(
        'ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"',
        '${If} $TestInstalled == "own"\n      StrCpy $KmdfOwnRecord "installed"\n    ${EndIf}')
    read98 = 'ReadRegStr $Kmdf98Record HKLM "${ARP}" "Kmdf98Setup"'
    if functions.count(read98) != 1:
        raise RuntimeError("Missing the 98-family record read")
    functions = functions.replace(read98, '${If} $TestInstalled == "own98"\n'
                                  '      StrCpy $Kmdf98Record "installed"\n'
                                  '      StrCpy $KmdfInstalled ""\n    ${EndIf}')
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    route_macro = source.partition("!macro KmdfReadMicrosoftRoute route\n")[2].partition("!macroend\n")[0]
    functions += "!macro KmdfReadMicrosoftRoute route\n" + route_macro + "!macroend\n"
    for name in ("XpChildPlan", "XpChildReadX86Kmdf", "XpChildSelectKmdf", "XpChildRefuse"):
        policy = function(desktop, name)
        # This harness exercises route selection without a native child
        # receipt. The desktop source policy covers the maintenance probe.
        policy = re.sub(r"(?m)^!ifdef XP_NATIVE_KMDF\n(?s:.*?)^!endif\n", "", policy)
        functions += policy
    repair_receipt = 'ReadRegStr $2 HKLM "${ARP}" "KmdfOwnSetup"'
    if functions.count(repair_receipt) != 1:
        raise RuntimeError("Missing x86 XP child repair receipt read")
    functions = functions.replace(repair_receipt,
                                  '${If} $TestInstalled == "own"\n      StrCpy $2 "installed"\n    ${EndIf}')
    if sys.argv[1:] == ["--source-only"]:
        print("DESKTOP Setup KMDF policy: source checks passed")
        return 0
    makensis = shutil.which("makensis")
    if os.name != "nt" or not makensis:
        print("setup_kmdf_policy_test: needs Windows and makensis, skipped")
        return 0
    compile_only = sys.argv[1:] == ["--compile-only"]
    total = 0
    for define, cases in (("KMDF_OWN_PAIR", CASES_OWN_PAIR + REPAIR_CASES), ("KMDF_NO_PAIR", CASES_NO_PAIR),
                          ("KMDF_OWN_AMD64", CASES_AMD64),
                          ("KMDF_OWN_98", CASES_OWN_PAIR + CASES_98)):
        tokens = TOKEN_CASES
        if define == "KMDF_OWN_98":
            # The component is offered on 98 SE there, so an unclosed quote is refused.
            tokens = [case[:3] + (None,) if case[0] == "WIN98SE" else case for case in TOKEN_CASES]
        total += run_cases(makensis, functions, define, cases + tokens, compile_only)
    total += run_remove_result(makensis, source, compile_only)
    if compile_only:
        print("DESKTOP Setup KMDF policy: Microsoft-only, x86 and amd64 variants compiled")
        return 0
    total += run_switchline(makensis)
    print(f"DESKTOP Setup KMDF policy: {total} runtime cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
