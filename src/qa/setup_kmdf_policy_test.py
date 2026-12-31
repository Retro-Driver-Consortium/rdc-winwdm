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
    ("NT4", "", "", "1|0|0||"),
    ("NT4SP3", "", "", "1|0|0||"),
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
    ("NT4", "", "/ACCEPTMSLICENSE", "1|0|1||"),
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
    ("WIN2000", "", "", "1|0|0||"),
    ("WIN2000", "", "/KMDF=own", "1|1|0|own|"),
    ("WINXP", "", "", "1|0|0||"),
    ("WINXP", "", "/KMDF=own", "1|1|0|own|"),
    # WDM 6.00 alone selects no KMDF and accepts an explicit choice.
    ("WINXP", "", "/WDM=6.00", "1|0|0||"),
    ("WINXP", "", "/WDM=6.00 /KMDF=own", "1|1|0|own|"),
    ("WINXP", "", "/WDM=6.00 /KMDF=none", "1|0|0|none|"),
    ("WINXP", "own", "/WDM=6.00", "1|1|0|own|"),
    ("WIN2003", "", "/WDM=6.00", "1|0|0||"),
    ("WIN2000", "own", "", "1|1|0|own|"),
    ("WIN2003", "own", "", "1|1|0|own|"),
    ("WINXP", "own", "", "1|1|0|own|"),
    ("WINXP", "own", "/REMOVE-KMDF", "1|0|0||"),
    ("WINXP", "", "/KMDF=none", "1|0|0|none|"),
    ("WINXP", "existing", "", "1|1|0||"),
    ("WIN2003", "", "", "1|0|0||"),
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
    # Unticked on a new installation; an upgrade keeps an installed one.
    ("AMD64", "", "", "1|0|0||"),
    ("AMD64", "own", "", "1|1|0|own|"),
    ("AMD64", "", "/KMDF=own", "1|1|0|own|"),
    ("AMD64", "", "/WDM=6.00", "1|0|0||"),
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

# The 98 FE, SE and Me cold payload (design records 0146 and 0179): the own
# route unticked, the WDM level raised when it is chosen, no Microsoft route;
# each only for the build WKW120's boot gate accepts (WIN98 4.10.1998,
# WIN98SE 4.10.2222, WINME 4.90.3000 here); another build (WIN98X 4.10.2183,
# WIN98N with no value, WIN98SEX 4.10.2223, WINMEX 4.90.3001) keeps its own
# refusal, and nothing on 95.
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
    ("WIN98", "", "", "1|0|0||"),
    ("WIN98", "", "/KMDF=own", "1|1|0|own|"),
    ("WIN98", "", "/KMDF=none", "1|0|0|none|"),
    ("WIN98", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WIN98", "", "/KMDF=1.11 /KMDFDIR=C:\\pair", None),
    ("WIN98", "own98", "", "1|1|0|own|"),
    ("WIN98", "own98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN98X", "", "", "0|0|0||"),
    ("WIN98X", "", "/KMDF=own", None),
    ("WIN98N", "", "/KMDF=own", None),
    ("WIN98SEX", "", "", "0|0|0||"),
    ("WIN98SEX", "", "/KMDF=own", None),
    ("WINMEX", "", "/KMDF=own", None),
    # An own route recorded on such a build by an earlier kit: kept as it is,
    # removable, never installed again.
    ("WIN98SEX", "own98", "", "1|1|0||"),
    ("WIN98SEX", "own98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN98SEX", "own98", "/KMDF=none", "1|0|0|none|"),
    ("WIN98SEX", "own98", "/KMDF=own", None),
    ("WIN98SEX", "own98", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WIN98SEX", "retired98", "", "0|0|0||"),
    ("WIN98SEX", "retired98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN98SEX", "retired98", "/KMDF=own", None),
    ("WIN98SEX", "removing98", "/REMOVE-KMDF", "1|0|0||"),
    ("WINMEX", "own98", "", "1|1|0||"),
    ("WINMEX", "own98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN95", "", "/KMDF=own", None),
    ("WIN98SE", "", "/TESTROUTE=microsoft", "1|1|0|own|"),
    ("WIN98", "", "/TESTROUTE=microsoft", "1|1|0|own|"),
    ("WINME", "", "/REMOVE-KMDF /TESTROUTE=microsoft", "1|0|0||"),
    ("WIN98", "", "/KMDF=none /TESTROUTE=microsoft", "1|0|0|none|"),
    # On a build the own route is not for, an earlier kit's Microsoft route
    # stops a run that would need the own one; /KMDF=none goes on.
    ("WIN98X", "", "/TESTROUTE=microsoft", None),
    ("WIN98N", "", "/TESTROUTE=microsoft", None),
    ("WIN98SEX", "", "/TESTROUTE=microsoft", None),
    ("WINMEX", "", "/TESTROUTE=microsoft", None),
    ("WIN98SEX", "", "/REMOVE-KMDF /TESTROUTE=microsoft", "1|0|0||"),
    ("WIN98SEX", "", "/KMDF=none /TESTROUTE=microsoft", "0|0|0|none|"),
    # A removal an earlier run did not finish is not a choice to keep KMDF;
    # the switch is.
    ("WIN98SE", "own98", "/TESTUNWANTED=1", "1|0|0||"),
    ("WIN98SE", "own98", "/KMDF=own /TESTUNWANTED=1", "1|1|0|own|"),
    ("WIN98SE", "own98", "", "1|1|0|own|"),
    ("WINME", "own98", "/KMDF=own", "1|1|0|own|"),
    ("WIN98SE", "own98", "/REMOVE-KMDF", "1|0|0||"),
    # A removal's record (Kmdf98Setup = retired): not installed, but the
    # removal switch is accepted beside it, and refused beside nothing.
    ("WIN98SE", "retired98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN98SE", "own98", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
]

# The build each refusal of the own route must name (record 0179, section 3.2).
REFUSED_BUILDS = {"WIN98X": "4.10.2183", "WIN98N": "unknown", "WIN98SEX": "4.10.2223", "WINMEX": "4.90.3001"}

# Windows 95 (design record 0123, section 5): the own pair offered unticked
# (maintainers), the WDM level never raised for it, no Microsoft route; an
# earlier kit's Route = microsoft (/TESTROUTE=) selects the own route in a
# run that names none (record 0180), on 98 SE and Me too.
CASES_95 = [
    ("WIN95", "", "", "1|0|0||"),
    ("WIN95R2", "", "", "1|0|0||"),
    ("WIN95", "", "/KMDF=own", "1|1|0|own|"),
    ("WIN95R2", "", "/KMDF=own", "1|1|0|own|"),
    ("WIN95", "", "/KMDF=none", "1|0|0|none|"),
    ("WIN95", "", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("WIN95", "", "/KMDF=1.11 /KMDFDIR=C:\\pair", None),
    ("WIN95", "", "/KMDF=own /ACCEPTMSLICENSE", None),
    ("WIN95", "", "/KMDF=microsoft", None),
    ("WIN95", "", "/TESTROUTE=microsoft", "1|1|0|own|"),
    ("WIN95", "", "/TESTROUTE=own", "1|0|0||"),
    ("WIN95", "", "/KMDF=none /TESTROUTE=microsoft", "1|0|0|none|"),
    ("WIN95", "", "/REMOVE-KMDF /TESTROUTE=microsoft", "1|0|0||"),
    ("WIN95", "", "/KMDF=microsoft /TESTROUTE=microsoft", None),
    ("WIN95", "", "/REMOVE-KMDF", None),
    ("WIN95", "own98", "", "1|1|0|own|"),
    ("WIN95", "own98", "/TESTROUTE=own", "1|1|0|own|"),
    ("WIN95", "own98", "/TESTROUTE=microsoft", "1|1|0|own|"),
    ("WIN95", "own98", "/KMDF=microsoft", None),
    ("WIN95", "own98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN95", "retired98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN95", "own98", "/TESTUNWANTED=1", "1|0|0||"),
    ("WIN95", "removing98", "", "1|0|0||"),
    ("WIN95", "removing98", "/REMOVE-KMDF", "1|0|0||"),
    ("WIN95", "removing98", "/KMDF=own", "1|1|0|own|"),
    ("WIN95", "own98", "/KMDF=1.9 /ACCEPTMSLICENSE", None),
    ("NT4", "", "/KMDF=microsoft", None),
    ("NT4", "retired98", "/REMOVE-KMDF", None),
    ("NT4", "", "/KMDF=none /TESTROUTE=microsoft", "1|0|0|none|"),
    ("WINXP", "", "/KMDF=microsoft", None),
    ("WIN98SE", "", "/KMDF=microsoft", None),
]

REPAIR_CASES = [
    ("NT3", "1.9", "/TESTREPAIR=1", "0|0|0||"),
    ("NT4SP3", "1.11", "/TESTREPAIR=1", "1|0|0||"),
    ("NT4", "1.9", "/TESTREPAIR=1", "1|0|0||"),
    ("WINXP", "1.9", "/TESTREPAIR=1", "1|0|0||"),
    # What a cut run recorded is finished without a switch.
    ("NT4", "own", "/TESTREPAIR=1", "1|1|0|own|"),
    ("NT4", "own", "/TESTREPAIR=2", "1|1|0|own|"),
    ("WINXP", "own", "/TESTREPAIR=2", "1|1|0|own|"),
    ("NT4", "", "/TESTREPAIR=2", "1|0|0||"),
    ("NT4", "own", "/TESTREPAIR=1 /REMOVE-KMDF", None),
    ("WINXP", "own", "/TESTREPAIR=2 /REMOVE-KMDF", None),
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
!include "@REDIST@"
!define ARP "kit"
Var LevelSystem
Var Wdm600Machine
Var Target
Var WdmRequested
Var CurrentApproximate
Var DefaultWdm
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
Var KmdfResult
Var KmdfInstalled
Var KmdfLevelVersion
Var KmdfExplicit
Var TestInstalled
Var TestX64
Var TestNt52
Var Test2000
Var KmdfOwnRecord
Var Kmdf98Record
Var Kmdf98Error
Var KmdfOwnArch
Var KmdfOwnHosted
Var KmdfMsAvail
Var Kmdf98Version
Var TestVersion
Var KmdfLegacyActive
Var KmdfLegacyPrior
Var KmdfLegacyFound
Var KmdfLegacyUnwanted
Var TestRoute
Section /o "KMDF" SecKmdf
SectionEnd
@FUNCTIONS@
; What the registry would say of an earlier kit's Microsoft pair
; (setup_kmdf_legacy_test.py has the reading itself).
Function KmdfLegacyRead
  StrCpy $KmdfLegacyActive 0
  StrCpy $KmdfLegacyFound 0
  ${If} $TestRoute == "microsoft"
    StrCpy $KmdfLegacyActive 1
    StrCpy $KmdfLegacyFound 1
  ${EndIf}
FunctionEnd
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
  ${GetOptions} $0 "/WDM=" $WdmRequested
  StrCpy $TestVersion ""
  ${If} $LevelSystem == "WIN98"
    StrCpy $TestVersion "4.10.1998"
  ${ElseIf} $LevelSystem == "WIN98X"
    StrCpy $LevelSystem "WIN98"
    StrCpy $TestVersion "4.10.2183"
  ${ElseIf} $LevelSystem == "WIN98N"
    StrCpy $LevelSystem "WIN98"
  ${ElseIf} $LevelSystem == "WIN98SE"
    StrCpy $TestVersion "4.10.2222"
  ${ElseIf} $LevelSystem == "WIN98SEX"
    StrCpy $LevelSystem "WIN98SE"
    StrCpy $TestVersion "4.10.2223"
  ${ElseIf} $LevelSystem == "WINME"
    StrCpy $TestVersion "4.90.3000"
  ${ElseIf} $LevelSystem == "WINMEX"
    StrCpy $LevelSystem "WINME"
    StrCpy $TestVersion "4.90.3001"
  ${EndIf}
  ${GetOptions} $0 "/TESTROUTE=" $TestRoute
  ${GetOptions} $0 "/TESTUNWANTED=" $KmdfLegacyUnwanted
  StrCmp $KmdfLegacyUnwanted "" 0 +2
    StrCpy $KmdfLegacyUnwanted 0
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
  Call ApplyWdmRequest
  Call KmdfReadInstalled
  Call KmdfConfigure
FunctionEnd
Section "-x"
  FileOpen $0 "$EXEDIR\result.txt" w
  StrCpy $1 0
  ${If} ${SectionIsSelected} ${SecKmdf}
    StrCpy $1 1
  ${EndIf}
  FileWrite $0 "$KmdfAvail|$1|$KmdfAccepted|$KmdfRequested|$KmdfDir|$KmdfOwnHosted|$KmdfNeedsLevel600"
  ; Model an automatic WDM choice unticked on the levels page (the page itself: run_leave).
  ${If} $KmdfNeedsLevel600 == 1
    ${If} $WdmRequested == ""
      StrCpy $Target "6.00"
    ${EndIf}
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
    ('/A /OTHER="notes /WDM120 more" /B', "/WDM120", "/A /OTHER=_"),
    ('/A /OTHER="notes /REMOVE-KMDF more" /Winmm95Test', "/REMOVE-KMDF", "/Winmm95Test"),
    ('/OTHER="never closed /WDM120 /REMOVE-KMDF', "/WDM120", "/OTHER=_"),
    ("/WDM120 /REMOVE-KMDF", "", "/WDM120 /REMOVE-KMDF"),
    ('/WDM="1.20" /X', "", "/WDM=1.20 /X"),
    ('"/WDM120" /X', "", "/WDM120 /X"),
    ('/KMDFDIR="C:\\a /WDM120 b" /REMOVE-KMDF', "/WDM120", "/REMOVE-KMDF"),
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


REDIST = str(INSTALLER / "setup_redist.nsh")


def run_cases(makensis, functions, define, cases, compile_only=False):
    with tempfile.TemporaryDirectory(prefix="kmdf-policy-",
                                     dir=os.environ.get("WINWDM_POLICY_SCRATCH", SRC / "build")) as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        (scratch / "kmdf.nsi").write_text(PROGRAM.replace("@FUNCTIONS@", functions).replace("@REDIST@", REDIST), encoding="ascii")
        flags = [] if define == "KMDF_NO_PAIR" else ["/DKMDF_OWN_PAIR"]
        if define == "KMDF_OWN_AMD64":
            flags.append("/DKMDF_OWN_AMD64")
        if define in ("KMDF_OWN_98", "KMDF_OWN_9X"):
            flags.append("/DKMDF_OWN_98")
        if define in ("KMDF_OWN_95", "KMDF_OWN_9X"):
            flags.append("/DKMDF_OWN_95")
        if define in ("KMDF_OWN_98", "KMDF_OWN_95", "KMDF_OWN_9X"):
            # (desktop.nsi: either own pair)
            flags.append("/DKMDF_OWN_9X")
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
            if define in ("KMDF_OWN_98", "KMDF_OWN_9X"):
                raised += ("WIN98", "WIN98SE", "WINME")
            needs_600 = system in raised and expected == "1|1|0|own|"
            fields = expected.split("|") if expected else []
            microsoft = (system in ("NT4", "NT4SP3") and fields[1:2] == ["1"] and
                         fields[3:4] in (["1.9"], ["1.11"]) and installed not in ("1.9", "1.11"))
            installed_ms = (system in ("NT3", "NT4", "NT4SP3") and installed in ("1.9", "1.11"))
            back_level = "6.00" if "/WDM=6.00" in switches.split() else "1.20"
            level_result = ("3" if installed_ms else f"1|0|{back_level}" if needs_600
                            else "2|0|1.20|" if microsoft else "0")
            installed_result = ("|" + (installed if installed == "own" else "")) if "/TESTREPAIR=" in switches else ""
            want = ((2, None) if expected is None else
                    (0, f"{expected}|{hosted}|{level_result}{installed_result}"))
            if (run.returncode, result) != want:
                raise RuntimeError(f"{define} {system} {installed} {switches}: got {(run.returncode, result)}, expected {want}")
            if expected is None and (not failure_log.is_file() or
                                     "Setup exit 2" not in failure_log.read_text(encoding="ascii")):
                raise RuntimeError(f"{define} {system} {installed} {switches}: missing silent abort diagnostic")
            build = REFUSED_BUILDS.get(system) if define in ("KMDF_OWN_98", "KMDF_OWN_9X") and "/KMDF=own" in switches.split() else None
            if expected is None and build and (
                    "not offered on this Windows 98 or Me build, version %s (Setup exit 2)" % build
                    not in failure_log.read_text(encoding="ascii")):
                raise RuntimeError(f"{define} {system} {switches}: the refusal does not name version {build}")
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
    with tempfile.TemporaryDirectory(prefix="kmdf-remove-",
                                     dir=os.environ.get("WINWDM_POLICY_SCRATCH", SRC / "build")) as scratch:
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


def run_refused_removal(makensis, source, compile_only):
    """The own removal another owner refuses: the record goes only on the status's word."""
    removal = function(source, "${prefix}KmdfRemove")
    start = removal.index("    ${If} $0 == ${KMDF_OWNERSHIP_REFUSED}\n      ; The record is written")
    branch = removal[start:]
    end = "    StrCmp $0 0 0 fail\n"
    branch = branch[:branch.index(end) + len(end)]
    if branch.count("/SETUP status ") != 1 or "/SETUP remove " in branch:
        raise RuntimeError("The refused removal does not ask the helper's status once")
    if not removal[start + len(branch):].startswith(
            '    ClearErrors\n    DeleteRegValue HKLM "${ARP}" "KmdfOwnSetup"\n'):
        raise RuntimeError("The refused removal does not end in the record's deletion")
    branch = re.sub(r"^\s*Call \$\{prefix\}Kmdf(?:NextReport|ReadLog)\n", "", branch, flags=re.M)
    program = r"""Unicode false
!include LogicLib.nsh
Name "KMDF refused removal"
OutFile "refused.exe"
RequestExecutionLevel user
SilentInstall silent
Var KmdfResult
Var TestStatus
@DEFINES@
!macro KmdfHelper args
  ClearErrors
  StrCpy $0 $TestStatus
!macroend
Function RemovalResult
@BRANCH@
    StrCpy $KmdfResult "gone"
    Goto done
  fail:
    StrCpy $KmdfResult "kept"
  done:
FunctionEnd
Section
  FileOpen $1 "$EXEDIR\result.txt" w
@CASES@
  FileClose $1
SectionEnd
"""
    defines = re.search(r"^!define KMDF_OWNERSHIP_REFUSED \d+$", source, re.M)[0]
    # The removal's answer, the status's: 18 is a newer ledger's.
    cases = {(0, 99): "gone", (5, 5): "gone", (5, 16): "kept", (5, 17): "kept", (5, 18): "kept", (4, 5): "kept"}
    commands = "\n".join(
        f'  StrCpy $0 {code}\n  StrCpy $TestStatus {status}\n'
        f'  Call RemovalResult\n  FileWrite $1 "$KmdfResult$\\r$\\n"'
        for code, status in cases)
    with tempfile.TemporaryDirectory(prefix="kmdf-refused-",
                                     dir=os.environ.get("WINWDM_POLICY_SCRATCH", SRC / "build")) as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        (scratch / "refused.nsi").write_text(
            program.replace("@BRANCH@", branch).replace("@DEFINES@", defines).replace("@CASES@", commands),
            encoding="ascii")
        subprocess.run([makensis, "/V2", "refused.nsi"], cwd=scratch, env=environment,
                       check=True, creationflags=subprocess.CREATE_NO_WINDOW)
        if compile_only:
            return 0
        subprocess.run([str(scratch / "refused.exe"), "/S"], cwd=scratch,
                       env=environment, check=True, timeout=15)
        results = (scratch / "result.txt").read_text(encoding="ascii").splitlines()
        if results != list(cases.values()):
            raise RuntimeError(f"Refused KMDF removal results: {results!r}")
        return len(cases)


# Leaving the levels page (TargetLeave) with the KMDF box ticked or not on a new
# installation, the box unticked when the page opened: the system, whether
# Microsoft's route is offered too, /WDM=, the level the page opened with, the
# box and the level as left, and the same two after going Back ("" when not).
# The result is the level, the route, the level rule and the component; None
# where Setup refuses the choice.
LEAVE_CASES = [case[:6] + ("", "") + case[6:] for case in (
    ("XP", 0, "", "1.20", 0, "1.20", "1.20||0|0"),
    ("XP", 0, "", "1.20", 1, "1.20", "6.00|own|1|1"),
    ("XP", 0, "", "6.00", 1, "6.00", "6.00|own|1|1"),
    ("XP", 0, "", "6.00", 0, "1.20", "1.20||0|0"),
    ("XP", 0, "", "6.00", 1, "1.20", None),
    ("XP", 0, "1.20", "1.20", 1, "1.20", None),
    ("XP", 0, "1.20", "1.20", 0, "1.20", "1.20||0|0"),
    ("2000", 0, "", "1.10", 1, "1.10", "1.10|own|0|1"),
    ("NT4", 1, "", "1.10", 1, "1.10", "1.10||0|1"),
    ("NT4", 1, "", "1.10", 0, "1.10", "1.10||0|0"),
)] + [
    # Unticked again: a level that only the box had raised goes back.
    ("XP", 0, "", "1.20", 1, "1.20", 0, "6.00", "1.20|own|0|0"),
    ("XP", 0, "", "6.00", 1, "6.00", 0, "6.00", "6.00|own|0|0"),
    ("XP", 0, "", "1.20", 1, "6.00", 0, "6.00", "6.00|own|0|0"),
    ("XP", 0, "", "1.20", 0, "6.00", 1, "6.00", "6.00|own|1|1"),
    ("XP", 0, "", "1.20", 1, "1.20", 1, "1.20", None),
]

LEAVE_PROGRAM = r"""Unicode false
Name "KMDF box test"
OutFile "leave.exe"
RequestExecutionLevel user
SilentInstall silent
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"
!include "@REDIST@"
!define BST_CHECKED 1
Var LevelSystem
Var Wdm600Machine
Var Target
Var Approximate
Var WdmRequested
Var LevelWdmInput
Var DefaultWdm
Var WdmLevelPageChoice
Var WdmPageChanged
Var KmdfNeedsLevel600
Var KmdfPreviousWdmTarget
Var KmdfPreviousApproximate
Var Wdm9x
Var WdmNtAddon
Var NativeWdm
Var KmdfBox
Var KmdfRequested
Var KmdfInstalled
Var KmdfOwnArch
Var KmdfMsAvail
Var TestBox
Var TestLevel
Var TestBox2
Var TestLevel2
!define WDM600_VISTA_AMD64 ""
Section /o "KMDF" SecKmdf
SectionEnd
Section "-x"
  FileOpen $0 "$EXEDIR\result.txt" w
  StrCpy $1 0
  ${If} ${SectionIsSelected} ${SecKmdf}
    StrCpy $1 1
  ${EndIf}
  FileWrite $0 "$Target|$KmdfRequested|$KmdfNeedsLevel600|$1"
  FileClose $0
SectionEnd
@FUNCTIONS@
Function .onInit
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTOS=" $1
  ${GetOptions} $0 "/TESTMS=" $KmdfMsAvail
  ${GetOptions} $0 "/TESTWDM=" $WdmRequested
  ${GetOptions} $0 "/TESTTARGET=" $Target
  ${GetOptions} $0 "/TESTBOX=" $TestBox
  ${GetOptions} $0 "/TESTLEVEL=" $TestLevel
  ${GetOptions} $0 "/TESTBOX2=" $TestBox2
  ${GetOptions} $0 "/TESTLEVEL2=" $TestLevel2
  StrCpy $KmdfBox 1
  StrCpy $KmdfNeedsLevel600 0
  StrCpy $KmdfOwnArch "x86"
  StrCpy $NativeWdm "native"
  StrCpy $WdmNtAddon 1
  StrCpy $LevelSystem "WINXP"
  ${If} $1 == "2000"
    StrCpy $LevelSystem "WIN2000"
  ${ElseIf} $1 == "NT4"
    StrCpy $LevelSystem "NT4"
    StrCpy $NativeWdm ""
    StrCpy $WdmNtAddon ""
  ${EndIf}
  ; (TargetPage shows the level it opens with.)
  StrCpy $LevelWdmInput $Target
  Call TargetLeave
  ${If} $TestBox2 != ""
    StrCpy $LevelWdmInput $Target
    StrCpy $TestBox $TestBox2
    StrCpy $TestLevel $TestLevel2
    Call TargetLeave
  ${EndIf}
FunctionEnd
"""


def run_leave(makensis, source, levels, compile_only):
    leave = function(levels, "TargetLeave")
    for read, value in (("${NSD_GetState} $KmdfBox $0", "StrCpy $0 $TestBox"),
                        ("!insertmacro WdmLevels ReadLevel", "StrCpy $LevelWdmInput $TestLevel"),
                        ("${NSD_GetState} $Wdm2 $0", "StrCpy $0 0"), ("${NSD_GetState} $Wdm1 $0", "StrCpy $0 0"),
                        ("  Call ResolveLevels\n  Call ApplyLevelComponents\n  Call PreflightWindows7\n", "")):
        if leave.count(read) != 1:
            raise RuntimeError("TargetLeave: expected one " + read)
        leave = leave.replace(read, value)
    route = "${AndIf} $KmdfMsAvail != 1\n        StrCpy $KmdfRequested \"own\"\n"
    level = "  ${AndIf} $WdmPageChanged != 1\n    StrCpy $Target \"6.00\"\n"
    back = "    StrCpy $Target $KmdfPreviousWdmTarget\n    StrCpy $LevelWdmInput $Target\n"
    rest = function(levels, "ValidateNativeWdmChoice") + function(source, "KmdfUpdateLevel600")
    # The real page, then altered copies, each of which a case must catch.
    copies = [leave]
    for text, change in ((route, ""), (route, route.replace("!= 1", "!= 2")), (level, ""),
                         (level, level.replace("  ${AndIf} $WdmPageChanged != 1\n", "")),
                         (back, "    StrCpy $Target $Target\n"),
                         ("  ${AndIf} $WdmPageChanged != 1\n  ${AndIf} $LevelWdmInput == $R8\n",
                          "  ${AndIf} $LevelWdmInput == $R8\n")):
        if leave.count(text) != 1:
            raise RuntimeError("TargetLeave: expected one alteration site: " + text)
        copies.append(leave.replace(text, change if change else "${AndIf} 1 == 0\n" if text is route
                                    else "    StrCpy $Target $Target\n"))
    for number, copy in enumerate(copies):
        with tempfile.TemporaryDirectory(prefix="kmdf-leave-",
                                         dir=os.environ.get("WINWDM_POLICY_SCRATCH", SRC / "build")) as scratch:
            scratch = Path(scratch)
            environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
            (scratch / "leave.nsi").write_text(LEAVE_PROGRAM.replace("@FUNCTIONS@", rest + copy).replace("@REDIST@", REDIST), encoding="ascii")
            subprocess.run([makensis, "/V2", "leave.nsi"], cwd=scratch, env=environment, check=True,
                           creationflags=subprocess.CREATE_NO_WINDOW)
            if compile_only:
                return 0
            caught = False
            for system, microsoft, wdm, target, box, chosen, box2, chosen2, expected in LEAVE_CASES:
                output = scratch / "result.txt"
                output.unlink(missing_ok=True)
                subprocess.run([str(scratch / "leave.exe"), "/S", "/TESTOS=" + system, f"/TESTMS={microsoft}",
                                "/TESTWDM=" + wdm, "/TESTTARGET=" + target, f"/TESTBOX={box}",
                                "/TESTLEVEL=" + chosen, f"/TESTBOX2={box2}", "/TESTLEVEL2=" + chosen2], cwd=scratch, env=environment, timeout=15)
                result = output.read_text(encoding="ascii") if output.is_file() else None
                if result != expected:
                    caught = True
                    if not number:
                        raise RuntimeError(f"TargetLeave {system} {wdm} {target} {box} {chosen} {box2} {chosen2}: "
                                           f"got {result}, expected {expected}")
            if number and not caught:
                raise RuntimeError(f"TargetLeave: altered copy {number} survived")
    return len(LEAVE_CASES)


def main():
    source = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii").replace("\r\n", "\n")
    levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
    functions = function(levels, "ApplyWdmRequest")
    for name in ("KmdfAvailable", "InvalidKmdf", "ReadKmdfSwitches", "KmdfUpdateLevel600",
                 "KmdfReadInstalled", "KmdfConfigure"):
        functions += function(source, name)
    family = (INSTALLER / "setup_kmdf98.nsh").read_text(encoding="ascii").replace("\r\n", "\n")
    functions += function(family.replace("${prefix}", ""), "Kmdf98Is9x")
    legacy = (INSTALLER / "setup_kmdf_legacy.nsh").read_text(encoding="ascii").replace("\r\n", "\n")
    functions += "".join(line + "\n" for line in legacy.splitlines() if line.startswith("!define KMDF_LEGACY_UNUSED "))
    for name in ("KmdfLegacyRefuse", "KmdfLegacyConfigure"):
        functions += function(legacy, name)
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
    version98 = 'ReadRegStr $Kmdf98Version HKLM "Software\\Microsoft\\Windows\\CurrentVersion" "VersionNumber"'
    if functions.count(version98) != 1:
        raise RuntimeError("Missing the First Edition VersionNumber read")
    functions = functions.replace(version98, "StrCpy $Kmdf98Version $TestVersion")
    read98 = 'Call Kmdf98ReadRecord'
    if functions.count(read98) != 1:
        raise RuntimeError("Missing the 98-family record read")
    if functions.count("Call KmdfLegacyConfigure") != 1:
        raise RuntimeError("Missing the reading of an earlier kit's Microsoft pair")
    functions = functions.replace(read98, '${If} $TestInstalled == "own98"\n'
                                  '      StrCpy $Kmdf98Record "installed"\n'
                                  '      StrCpy $KmdfInstalled ""\n    ${EndIf}\n'
                                  '    ${If} $TestInstalled == "removing98"\n'
                                  '      StrCpy $Kmdf98Record "removing"\n'
                                  '      StrCpy $KmdfInstalled ""\n    ${EndIf}\n'
                                  '    ${If} $TestInstalled == "retired98"\n'
                                  '      StrCpy $Kmdf98Record "retired"\n'
                                  '      StrCpy $KmdfInstalled ""\n    ${EndIf}')
    # The removal switch reads the record itself.
    remove98 = 'ReadRegStr $0 HKLM "${ARP}" "Kmdf98Setup"'
    if functions.count(remove98) != 2:
        raise RuntimeError("Missing the removal switch's record read")
    functions = functions.replace(remove98, 'StrCmp $TestInstalled "retired98" 0 +2\n'
                                  '      StrCpy $0 "retired"\n    StrCmp $TestInstalled "removing98" 0 +2\n'
                                  '      StrCpy $0 "removing"')
    if sys.argv[1:] == ["--source-only"]:
        print("DESKTOP Setup KMDF policy: source checks passed")
        return 0
    makensis = shutil.which("makensis")
    if os.name != "nt" or not makensis:
        print("setup_kmdf_policy_test: needs Windows and makensis, skipped")
        return 0
    writer_calls = ("KmdfInstallOwn", "KmdfInstall")
    for name in writer_calls:
        body = source.partition("Function " + name + "\n")[2].partition("FunctionEnd")[0]
        if "Call UpgradeUninstaller" not in body or "WriteUninstaller" in body:
            raise RuntimeError(name + " must use the staged uninstaller writer")
    compile_only = sys.argv[1:] == ["--compile-only"]
    total = 0
    for define, cases in (("KMDF_OWN_PAIR", CASES_OWN_PAIR + REPAIR_CASES), ("KMDF_NO_PAIR", CASES_NO_PAIR),
                          ("KMDF_OWN_AMD64", CASES_AMD64),
                          ("KMDF_OWN_98", CASES_OWN_PAIR + CASES_98),
                          ("KMDF_OWN_95", [case for case in CASES_OWN_PAIR if case[0] != "WIN95"] + CASES_95
                           + [("WIN98SE", "", "/KMDF=own", None)]),
                          ("KMDF_OWN_9X", [case for case in CASES_OWN_PAIR if case[0] != "WIN95"]
                           + [case for case in CASES_98 if case[0] != "WIN95"] + CASES_95)):
        tokens = TOKEN_CASES
        if define in ("KMDF_OWN_98", "KMDF_OWN_9X"):
            # The component is offered on 98 SE there, so an unclosed quote is refused.
            tokens = [case[:3] + (None,) if case[0] == "WIN98SE" else case for case in TOKEN_CASES]
        total += run_cases(makensis, functions, define, cases + tokens, compile_only)
    total += run_remove_result(makensis, source, compile_only)
    total += run_refused_removal(makensis, source, compile_only)
    total += run_leave(makensis, source, levels, compile_only)
    if compile_only:
        print("DESKTOP Setup KMDF policy: Microsoft-only, x86 and amd64 variants compiled")
        return 0
    total += run_switchline(makensis)
    print(f"DESKTOP Setup KMDF policy: {total} runtime cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
