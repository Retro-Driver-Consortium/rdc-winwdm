#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Compile and run the DESKTOP Setup policy with simulated system identities."""

import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
import gen_levels

# The version the installer stamps, read from the one place it is set.
KIT_VERSION = re.search(r'^!define KIT_VERSION "([0-9.]+)"', (INSTALLER / "kit_version.nsh").read_text(encoding="ascii"), re.M)[1]

# Outcomes are the resolved version strings and packed values, plus the plan
# and selected component flags. None means .onInit rejected the request.
CASES = [
    ("WIN95", "", ("1.00", "5.1", "0x100", "0x501", "0|0|0|0")),
    ("WIN95R2", "/WDM=1.05 /WDM120 /NDISLEVEL=5.0 /NDIS",
     ("1.05", "5.0", "0x105", "0x500", "1|1|0|0")),
    ("WIN95", "/WDM=1.10", None),
    ("WIN95", "/WDM120 /WDM=1.20", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("NT4", "/WDM=1.05", ("1.05", "5.1", "0x105", "0x501", "0|0|0|0")),
    ("NT4SP3", "", ("1.10", "5.1", "0x110", "0x501", "0|0|0|0")),
    ("NT4SP3", "/WDM=1.20", None),
    ("NT4SP3", "/WDM=1.20 /WDM120", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("NT4", "/NDIS", ("1.10", "5.1", "0x110", "0x501", "1|1|0|0")),
    ("NT4", "/NDIS /WPA", ("1.10", "5.1", "0x110", "0x501", "1|1|1|0")),
    ("NT4", "/NDISLEVEL=5.0", None),
    ("NT4", "/NDIS /NDISLEVEL=5.0 /NDISLEVEL=5.1", None),
    ("NT4", "/WDM=1.30", None),
    ("NT4", "/WDM=6.0", None),
    ("NT4", "/WDM=", None),
    ("NT4", "/WDMLEVEL=1.05", None),
    ("NT4", "/NDISLEV=5.0", None),
    ("NT4", "/NDIS /ndis51X=SERVICE", None),
    ("NT4", r"/D=C:\path", ("1.10", "5.1", "0x110", "0x501", "0|0|0|0")),
    ("NT4", "/WDM=1.00 /WDM=1.30", None),
    ("WIN98", "", ("1.00", "", "0x100", "", "0|0|0|0")),
    ("WIN98", "/WDM=1.20", ("1.20", "", "0x120", "", "1|0|0|1")),
    ("WIN98", "/WDM120", None),
    ("WIN98", "/NDISLEVEL=5.0", None),
    ("WIN98", "/NDIS /NDISLEVEL=5.0", ("1.00", "5.0", "0x100", "0x500", "1|1|0|0")),
    ("WIN98", "/NDIS", ("1.00", "5.0", "0x100", "0x500", "1|1|0|0")),
    ("WIN98", "/WPA", None),
    ("WIN98", "/NDIS /WPA", ("1.00", "5.0", "0x100", "0x500", "1|1|1|0")),
    ("WIN98", "/NDIS /NDISLEVEL=5.0 /WPA", ("1.00", "5.0", "0x100", "0x500", "1|1|1|0")),
    ("WIN98", "/NDIS /NDISLEVEL=5.1", None),
    ("WIN98", "/NDIS51=SERVICE", None),
    ("WIN98SE", "", ("1.00", "5.0", "0x100", "0x500", "0|0|0|0")),
    ("WIN98SE", "/NDIS", ("1.00", "5.0", "0x100", "0x500", "1|1|0|0")),
    ("WIN98SE", "/NDIS /WPA", ("1.00", "5.0", "0x100", "0x500", "1|1|1|0")),
    ("WINME", "/NDIS /WPA", ("1.05", "5.0", "0x105", "0x500", "1|1|1|0")),
    ("WIN2000", "/NDIS /WPA", ("1.10", "5.0", "0x110", "0x500", "1|1|1|0")),
    ("WIN98SE", "/WPA", ("1.00", "5.0", "0x100", "0x500", "1|0|1|0")),
    ("WIN98SE", "/NDISLEVEL=5.0", None),
    ("WIN98SE", "/NDIS /NDISLEVEL=5.1", ("1.00", "5.1", "0x100", "0x501", "1|1|0|0")),
    ("WINME", "/NDIS /NDISLEVEL=5.1", ("1.05", "5.1", "0x105", "0x501", "1|1|0|0")),
    ("WIN98SE", "/NDIS51=0007", None),
    ("WINME", "/NDIS51=0042", None),
    ("WINME", "", ("1.05", "5.0", "0x105", "0x500", "0|0|0|0")),
    ("WINME", "/WPA /WDM=1.05", ("1.05", "5.0", "0x105", "0x500", "1|0|1|0")),
    ("WINME", "/WDM=1.20", ("1.20", "5.0", "0x120", "0x500", "1|0|0|1")),
    ("WINME", "/NDISLEVEL=5.0", None),
    ("WIN2000", "", ("1.10", "5.0", "0x110", "0x500", "0|0|0|0")),
    ("WIN2000", "/WDM120 /WDM=1.20", None),
    ("WIN2000", "/WDM=1.10 /NDISLEVEL=5.0", None),
    ("WIN2000", "/WPA", ("1.10", "5.0", "0x110", "0x500", "1|0|1|0")),
    ("WIN2000", "/WDM=1.20", ("1.20", "5.0", "0x120", "0x500", "1|0|0|1")),
    ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.0", ("1.10", "5.0", "0x110", "0x500", "1|1|0|0")),
    ("WIN2000", "/NDIS /NDISLEVEL=5.1", None),
]

NATIVE_SYSTEMS = {"WIN98", "WIN98SE", "WINME", "WIN2000"}

# The six radios are in WDM then NDIS order. Each digit encodes
# enabled (2) and checked (1). Captions are read from the controls.
PAGE_LABELS = (
    "WDM 1.00 (Windows 98)", "WDM 1.05 (Windows Me)",
    "WDM 1.10 (Windows 2000)", "WDM 1.20 (Windows XP)",
    "NDIS 5.0 (Windows 98 SE/Me/2000)", "NDIS 5.1 (Windows XP)",
)
PAGE_CASES = [
    ("WIN95", "", "300001", [" (default)", " - approximate", " - approximate",
                             " - approximate", "", " (default)"], ""),
    ("WIN95R2", "/WDM120 /WDM=1.20 /NDIS", "222323",
     [" (default)", " - approximate", " - approximate", " - approximate", "", " (default)"],
     "300023|1.00|0x100|0x501"),
    ("NT4", "", "223001", ["", "", " (default)", " - approximate", "", " (default)"], ""),
    ("WIN98", "", "300200", [" (default)", "", "", " - approximate", "", ""], ""),
    ("WIN98", "/TESTNDIS", "300230", [" (default)", "", "", " - approximate", "", ""], "5.0|0x500"),
    ("WIN98SE", "/NDIS", "300232", [" (default)", "", "", " - approximate", " (default)", ""], ""),
    ("WINME", "", "030230", ["", " (default)", "", " - approximate", " (default)", ""], ""),
    ("WINME", "/NDIS", "030232", ["", " (default)", "", " - approximate", " (default)", ""], ""),
    ("WIN2000", "", "003230", ["", "", " (default)", " - approximate", " (default)", ""], ""),
]

# Exact text from the page's native, WDM reason and NDIS reason/note labels.
NATIVE_CAPTIONS = {
    "WIN98": "This system: WDM 1.00 (Windows 98), NDIS 4.1 (Windows NT 4.0 SP3/98)",
    "WIN98SE": "This system: WDM 1.00 (Windows 98), NDIS 5.0 (Windows 98 SE/Me/2000)",
    "WINME": "This system: WDM 1.05 (Windows Me), NDIS 5.0 (Windows 98 SE/Me/2000)",
    "WIN2000": "This system: WDM 1.10 (Windows 2000), NDIS 5.0 (Windows 98 SE/Me/2000)",
}

PROGRAM = r'''Unicode false
SetCompressor zlib
Name "DESKTOP policy test"
OutFile "plan.exe"
RequestExecutionLevel user
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"
!define WITH_NDIS
!define WITH_WPA
!include "setup_levels.nsh"
!include "kit_version.nsh"
!define ARP "kit"
!define WPAARP "wpa"
!define HOSTKEY "host"
Var AdoptLegacyKit
Var InstalledWdm120
Var NativeAddon
Var NativeAddonInstalled
Var Wdm120Placed
Var Ndis51Kept
Var Ndis51VxdWritten
Var NdisSupplementReady
Var NdisStarted
Var HostMade
Var InstalledNdis
Var InstalledWpa
!macro LockKit
!macroend
Var NdisCapWritten
Var TestNativeLabel
Var TestWdmReason
Var TestNdisReason
Var TestBacktrack
Var TestRevisited
Var TestRoutePage
!define MUI_PAGE_CUSTOMFUNCTION_PRE BacktrackPre
!define MUI_PAGE_CUSTOMFUNCTION_SHOW BacktrackComponents
!insertmacro MUI_PAGE_COMPONENTS
Page custom TargetPage TargetLeave
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section /o "NDIS" SecNdis
@NDIS_SECTION@
SectionEnd
Section /o "WPA" SecWpa
@WPA_GATE@
SectionEnd
Section /o "WDM 1.20" SecWdm120
SectionEnd
@BASE_SECTION@
Section
  StrCmp $TestRoutePage 1 0 +3
    SetErrorLevel 0
    Quit
  Call PlanNativeAddon
  IfFileExists "$EXEDIR\record.ini" 0 no_record
    FileOpen $R2 "$EXEDIR\owned.txt" w
    FileWrite $R2 "$Maintenance|$AdoptLegacyKit|$CurrentWdm|$CurrentNdis|$InstalledNdis|$InstalledWpa"
    Call SaveMaintenanceLevels
    ${If} $LevelSystem == "NT4"
      FileWrite $R2 "|approx=$CurrentApproximate"
    ${EndIf}
    FileClose $R2
  no_record:
  StrCpy $1 0
  StrCpy $2 0
  StrCpy $3 0
  ${If} ${SectionIsSelected} ${SecNdis}
    StrCpy $1 1
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecWpa}
    StrCpy $2 1
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecWdm120}
    StrCpy $3 1
  ${EndIf}
  FileOpen $0 "$EXEDIR\plan.txt" w
  FileWrite $0 "$Target|$NdisLevel|$WdmValue|$NdisValue|$NativeAddon|$1|$2|$3"
  FileClose $0
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTRESULT=" $0
  ${If} $0 != ""
    StrCpy $NativeAddonInstalled $0
    StrCpy $Wdm120Placed ""
    StrCpy $Ndis51Kept ""
    StrCpy $Ndis51VxdWritten ""
    StrCmp $0 "retained" 0 +2
      StrCpy $Ndis51Kept "1"
    StrCpy $INSTDIR "$EXEDIR\kit"
    SetOutPath "$INSTDIR\HOST"
    FileOpen $0 "$INSTDIR\HOST\HOSTCTL.EXE" w
    FileClose $0
    FileOpen $0 "$INSTDIR\UNINST.EXE" w
    FileClose $0
    FileOpen $0 "$EXEDIR\registration" w
    FileClose $0
    Call FinishNativeAddon
  ${EndIf}
SectionEnd
'''

PAGE_PROBE = r'''
!macro ReadRadio control
  System::Call 'user32::IsWindowEnabled(p ${control}) i .r1'
  ${NSD_GetState} ${control} $2
  IntOp $1 $1 * 2
  IntOp $1 $1 + $2
  StrCpy $3 "$3$1"
!macroend

!macro ReadRadios
  StrCpy $3 ""
  !insertmacro ReadRadio $Wdm0
  !insertmacro ReadRadio $Wdm1
  !insertmacro ReadRadio $Wdm2
  !insertmacro ReadRadio $Wdm3
  !insertmacro ReadRadio $Ndis0
  !insertmacro ReadRadio $Ndis1
!macroend

!macro WriteCaption control
  ${NSD_GetText} ${control} $2
  FileWrite $R0 "$2$\r$\n"
!macroend

!macro Click control
  System::Call 'user32::GetDlgCtrlID(p ${control}) i .r1'
  System::Call 'user32::GetParent(p ${control}) p .r2'
  SendMessage $2 ${WM_COMMAND} $1 ${control}
!macroend

!macro WriteWpa
  StrCpy $3 ""
  !insertmacro ReadRadio $WpaBox
  FileWrite $R0 "$3"
!macroend

Function ProbeWpa
  FileOpen $R0 "$EXEDIR\wpa.txt" w
  !insertmacro WriteWpa
  !insertmacro WriteCaption $WpaBox
  ${If} $LevelSystem == "NT4"
  ${AndIf} $WpaEnabled == 1
  ${AndIf} $Maintenance != 1
    ${NSD_Uncheck} $WpaBox
    !insertmacro Click $WpaBox
    Call LevelAvailability
    !insertmacro WriteWpa
    Call TargetLeave
    ${IfNot} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 " off"
    ${EndIf}
    ${NSD_Uncheck} $Ndis0
    ${NSD_Check} $Ndis1
    !insertmacro Click $Ndis1
    !insertmacro WriteWpa
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 " on"
    ${EndIf}
    ${NSD_Uncheck} $Ndis1
    ${NSD_Check} $Ndis0
    !insertmacro Click $Ndis0
    !insertmacro WriteWpa
    Call TargetLeave
    ${IfNot} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 " off"
    ${EndIf}
    ${NSD_Check} $WpaBox
    !insertmacro Click $WpaBox
    !insertmacro WriteWpa
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 " on"
    ${EndIf}
  ${ElseIf} $NativeNdis == "5.0"
  ${AndIf} $NdisEnabled == 1
  ${AndIf} $Maintenance != 1
    StrCpy $3 ""
    !insertmacro ReadRadio $Ndis1
    FileWrite $R0 "$3"
    ${NSD_Uncheck} $Ndis0
    ${NSD_Check} $Ndis1
    !insertmacro Click $Ndis1
    !insertmacro WriteWpa
    ${If} $NdisRouteTarget != ""
      ${NSD_SetText} $NdisRouteTarget "ADAPTER"
    ${EndIf}
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
    ${AndIf} $NdisValue == 0x501
      FileWrite $R0 " on"
    ${EndIf}
    ${NSD_Uncheck} $WpaBox
    !insertmacro Click $WpaBox
    !insertmacro WriteWpa
    Call TargetLeave
    ${IfNot} ${SectionIsSelected} ${SecWpa}
    ${AndIf} $NdisValue == 0x501
      FileWrite $R0 " off"
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN98"
  ${AndIf} $WpaEnabled == 1
    ${NSD_Check} $WpaBox
    !insertmacro Click $WpaBox
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
    ${AndIf} ${SectionIsSelected} ${SecNdis}
      FileWrite $R0 "with supplement"
    ${EndIf}
  ${ElseIf} $LevelSystem == "NT4"
  ${AndIf} $Maintenance == 1
  ${AndIf} $NdisRequested == "5.1"
    !insertmacro UnselectSection ${SecNdis}
    Call .onSelChange
    Call RefreshNdisAvailability
    Call CreateWpaChoice
    !insertmacro WriteWpa
    !insertmacro SelectSection ${SecNdis}
    Call RefreshNdisAvailability
    Call CreateWpaChoice
    !insertmacro WriteWpa
  ${ElseIf} $Maintenance == 1
  ${AndIf} $WpaEnabled == 1
  ${AndIf} $InstalledWpa == 1
  ${AndIf} $RemoveWpaRequested != 1
    ${NSD_Uncheck} $WpaBox
    !insertmacro Click $WpaBox
    Call TargetLeave
    ${IfNot} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 "removed"
    ${EndIf}
  ${ElseIf} $NativeWdm != ""
  ${AndIf} $WpaEnabled == 1
  ${AndIf} $NdisEnabled != 1
    ${NSD_Check} $WpaBox
    !insertmacro Click $WpaBox
    !insertmacro Click $Ndis0
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
    ${AndIfNot} ${SectionIsSelected} ${SecNdis}
      FileWrite $R0 "standalone"
    ${EndIf}
  ${EndIf}
  FileClose $R0
FunctionEnd

Function BacktrackPre
  StrCmp $TestBacktrack 1 +2
    Abort
FunctionEnd

Function BacktrackComponents
  ${If} $TestRevisited == 1
    !insertmacro UnselectSection ${SecNdis}
    Call .onSelChange
  ${EndIf}
  System::Call 'user32::PostMessageA(p $HWNDPARENT, i 0x408, p 1, p 0)'
FunctionEnd

Function ProbePage
  ${If} $TestBacktrack == 1
    ; WM_NOTIFY_OUTER_NEXT moves between the real wizard pages.
    FileOpen $R0 "$EXEDIR\backtrack.txt" a
    FileSeek $R0 0 END
    ${If} $TestRevisited != 1
      ${NSD_Uncheck} $Ndis0
      ${NSD_Check} $Ndis1
      !insertmacro Click $Ndis1
      ${If} $NdisRouteTarget != ""
        ${NSD_SetText} $NdisRouteTarget "ADAPTER"
      ${EndIf}
      Call TargetLeave
      FileWrite $R0 "$NdisLevel|$NdisValue|"
      !insertmacro WriteWpa
      FileClose $R0
      StrCpy $TestRevisited 1
      System::Call 'user32::PostMessageA(p $HWNDPARENT, i 0x408, p -1, p 0)'
      Return
    ${EndIf}
    !insertmacro ReadRadios
    FileWrite $R0 "|$3|"
    Call TargetLeave
    FileWrite $R0 "$NdisLevel|$NdisValue|"
    !insertmacro WriteWpa
    ${If} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 "|WPA"
    ${EndIf}
    FileClose $R0
    Quit
  ${EndIf}
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTWPA=" $1
  ${If} $1 == "1"
    Call ProbeWpa
    Quit
  ${EndIf}
  ${If} $NdisRouteTarget != ""
    ; Select 5.1 as if the user had used the page, then run the real leave handler.
    ${NSD_Uncheck} $Ndis0
    ${NSD_Check} $Ndis1
    !insertmacro Click $Ndis1
    ${NSD_SetText} $NdisRouteTarget "ADAPTER"
    StrCpy $TestRoutePage 1
    System::Call 'user32::PostMessageA(p $HWNDPARENT, i 0x408, p 1, p 0)'
    Return
  ${EndIf}
  FileOpen $R0 "$EXEDIR\page.txt" w
  !insertmacro ReadRadios
  FileWrite $R0 "$3$\r$\n"
  !insertmacro WriteCaption $Wdm0
  !insertmacro WriteCaption $Wdm1
  !insertmacro WriteCaption $Wdm2
  !insertmacro WriteCaption $Wdm3
  !insertmacro WriteCaption $Ndis0
  !insertmacro WriteCaption $Ndis1
  ${If} $NativeWdm != ""
    !insertmacro WriteCaption $TestNativeLabel
    !insertmacro WriteCaption $TestWdmReason
    !insertmacro WriteCaption $TestNdisReason
    ${If} $NdisNote != ""
      ${NSD_Uncheck} $Ndis0
      ${NSD_Check} $Ndis1
      !insertmacro Click $Ndis1
      !insertmacro WriteCaption $TestNdisReason
    ${EndIf}
  ${EndIf}
  ${If} $LevelSystem == "WIN95R2"
    ${NSD_Uncheck} $ApproxBox
    Push $ApproxBox
    Call ToggleApproximate
    !insertmacro ReadRadios
    Push $3
    Call TargetLeave
    Pop $3
    FileWrite $R0 "$3|$Target|$WdmValue|$NdisValue$\r$\n"
  ${EndIf}
  ${If} $LevelSystem == "WIN98"
  ${AndIf} ${SectionIsSelected} ${SecNdis}
    Call TargetLeave
    FileWrite $R0 "$NdisLevel|$NdisValue$\r$\n"
  ${EndIf}
  FileClose $R0
  Quit
FunctionEnd
'''


def function(source, name):
    match = re.search(r"^Function " + re.escape(name) + r"\n.*?^FunctionEnd\n", source, re.M | re.S)
    if match is None:
        raise RuntimeError("Missing DESKTOP function " + name)
    return match.group()


def policy_program():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    # Substitute the system probe. Avoid scanning live adapters, registry
    # entries and payload files during the test. Keep .onInit's policy calls.
    init = function(source, ".onInit")
    probe = "Call DetectLevelSystem"
    if probe not in init:
        raise RuntimeError("Missing DESKTOP system probe")
    # Execute the real base section up to the first install operation.
    # Record entry to the install body without copying or registering files.
    base = source.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]
    preamble, marker, install_body = base.partition('\n  StrCpy $INSTDIR "$WINDIR\\WINWDM"')
    if not marker:
        raise RuntimeError("Missing DESKTOP base install path")
    # Keep the actual adoption branch while recording its only registry write.
    preamble = preamble.replace(
        'WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"',
        r'WriteINIStr "$EXEDIR\record.ini" "kit" "DisplayVersion" "${KIT_VERSION}"')
    # Use the actual WDM settings branch and record what it would do to the
    # service. The continuation marker is where Setup proceeds to NTSVC.
    start = "  host_service_kept:\n"
    stop = '    StrCpy $KitServiceAttempted "1"'
    _, start_found, rest = install_body.partition(start)
    wdm_settings, stop_found, _ = rest.partition(stop)
    if not start_found or not stop_found:
        raise RuntimeError("Missing DESKTOP WDM settings branch")
    for command, trace in (
        ('WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue',
         'FileWrite $R1 "WdmMaxLevel=$WdmValue|"'),
        ('WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 1',
         'FileWrite $R1 "WdmApproximate=1|"'),
        ('DetailPrint "Kept the WDM reporting settings of the existing WDMHOST service."',
         'FileWrite $R1 "kept|"'),
    ):
        if wdm_settings.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP WDM settings command: {command}")
        wdm_settings = wdm_settings.replace(command, trace)
    base_section = r"""Section "-WINWDM base"
""" + preamble + r"""
  FileOpen $0 "$EXEDIR\base-install.txt" w
  FileClose $0
  ${If} $LevelSystem == "NT4"
    ${GetParameters} $0
    ClearErrors
    ${GetOptions} $0 "/TESTHOSTMADE=" $HostMade
    ${IfNot} ${Errors}
      FileOpen $R1 "$EXEDIR\nt-wdm-settings.txt" w
      IfErrors failed
""" + wdm_settings + r"""      FileWrite $R1 "continued"
      FileClose $R1
    ${EndIf}
  ${EndIf}
  Goto finished
  rollback:
  failed:
    FileClose $R1
    SetErrorLevel 2
    Quit
  finished:
SectionEnd"""
    # Run the NT 4.0 cap branch from SecNdis with the service ownership
    # supplied by the test and the registry write redirected to a file.
    cap = re.search(r'(?m)^  \$\{If\} \$\{IsWinNT4\}\n(.*?)^  \$\{ElseIf\} \$LevelSystem == "WIN95"',
                    source.split('Section /o "NDIS layer (optional)"', 1)[1].split("\nSectionEnd", 1)[0],
                    re.S)
    if not cap:
        raise RuntimeError("Missing DESKTOP NT 4.0 cap branch")
    write = '      WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue'
    if cap[1].count(write) != 1:
        raise RuntimeError("Missing DESKTOP NDIS cap write")
    trace = r"""      FileOpen $0 "$EXEDIR\nt-cap.txt" w
      FileWrite $0 "$NdisValue"
      FileClose $0"""
    nt_cap = r"""  ${If} $LevelSystem == "NT4"
    ${GetParameters} $0
    ${GetOptions} $0 "/TESTHOSTMADE=" $HostMade
""" + cap[1].replace(write, trace) + r"""  ${EndIf}
  Goto ndis_installed
  ndis_failed:
    SetErrorLevel 2
    Quit
  ndis_installed:"""
    # Execute the production WPA gate and record entry to the payload.
    wpa = source.split('Section /o "-WPA supplicant" SecWpa\n', 1)[1]
    wpa_gate = wpa.split("  wpa_ready:\n", 1)[0]
    for probe_name, condition in (
        ("IsWin2000", '$LevelSystem == "WIN2000"'),
        ("IsNT", '$LevelSystem == "NT4"'),
    ):
        wpa_gate = wpa_gate.replace("${" + probe_name + "}", condition)
    wpa_gate += r"""  wpa_ready:
    FileOpen $0 "$EXEDIR\wpa-ready.txt" w
    FileClose $0
  wpa_done:"""
    # Exercise both production SecNdis routes with payload staging stubbed.
    ndis = source.split('Section /o "NDIS layer (optional)" SecNdis\n', 1)[1]
    existing = ndis.split('  StrCpy $NdisStarted "1"', 1)[0]
    # Check the production fall-through from payload staging through the
    # configuration call, then run that block with the two writes stubbed.
    fresh = ndis.split("  SetOverwrite lastused\n", 1)[1].split("    MessageBox", 1)[0]
    fresh = "\n".join(line for line in fresh.splitlines() if not line.lstrip().startswith(";"))
    expected = """  SetOutPath "$INSTDIR"
  IfErrors ndis_failed
  ${If} ${IsWin2000}
    WriteRegDWORD HKLM "${ARP}" "Ndis51" 1
    IfErrors ndis_failed
    WriteRegDWORD HKLM "${ARP}" "Ndis51K" 1
    IfErrors ndis_failed
    Call ConfigureNdis51Service
    IfErrors ndis_failed"""
    if fresh != expected:
        raise RuntimeError("Missing DESKTOP fresh NDIS 5.1 fall-through to service configuration")
    fresh = re.sub(r'^    WriteRegDWORD .*$', '    ClearErrors', fresh, flags=re.M)
    fresh = fresh.replace('  SetOutPath "$INSTDIR"', '  ClearErrors')
    ndis_section = (existing + fresh + '\n  ${EndIf}\n').replace(
        "${IsWin2000}", '$LevelSystem == "WIN2000"')
    ndis_section += nt_cap + '\n  ndis_done:'
    configure = function(source, "ConfigureNdis51Service")
    for command, trace in (
        (r'ReadRegStr $0 HKLM "System\CurrentControlSet\Services\$Ndis51Service\Parameters" "WkNdis51Image"',
         r'ReadINIStr $0 "$EXEDIR\ndis51.ini" "$Ndis51Service" "WkNdis51Image"'),
        ("""ExecWait '"$Ndis51Tool" ndis51 adopt "$Ndis51Service"' $0""",
         r"""ReadINIStr $0 "$EXEDIR\ndis51.ini" "$Ndis51Service" "WkNdis51Image"
  StrCmp $0 "" 0 failed
  ClearErrors
  WriteINIStr "$EXEDIR\ndis51.ini" "$Ndis51Service" "WkNdis51Image" "adapter.sys"
  StrCpy $0 0"""),
        ("""ExecWait '"$Ndis51Tool" ndis51 release "$Ndis51Service"' $0""",
         r"""DeleteINISec "$EXEDIR\ndis51.ini" "$Ndis51Service"
    StrCpy $0 0"""),
        ('ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"',
         r'ReadINIStr $0 "$EXEDIR\ndis51.ini" "kit" "Ndis51Service"'),
        ('WriteRegStr HKLM "${ARP}" "Ndis51Service" "$Ndis51Service"',
         r'WriteINIStr "$EXEDIR\ndis51.ini" "kit" "Ndis51Service" "$Ndis51Service"'),
    ):
        if configure.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP adoption command: {command}")
        configure = configure.replace(command, trace)
    program = (PROGRAM.replace("@BASE_SECTION@", base_section)
               .replace("@NDIS_SECTION@", ndis_section).replace("@WPA_GATE@", wpa_gate))
    program += configure
    program += init.replace(probe, "Call TestSystem").replace(
        "Call ReadMaintenance", "Call ReadTestMaintenance").replace("FunctionEnd\n", r'''
  ; Simulate ticking the component on the page after .onInit.
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTBACKTRACK=" $TestBacktrack
  ClearErrors
  ${GetOptions} $0 "/TESTNDIS" $1
  ${IfNot} ${Errors}
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
  ; Reach the install-time gate even if .onInit would refuse /WPA.
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/TESTWPAGATE=" $1
  ${IfNot} ${Errors}
    !insertmacro SelectSection ${SecWpa}
    StrCpy $NativeAddonInstalled $1 1 0
    StrCpy $InstalledNdis $1 1 1
    StrCpy $NdisSupplementReady $1 1 2
  ${EndIf}
FunctionEnd
''')
    program += '''
Function TestSystem
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTOS=" $LevelSystem
  !insertmacro LoadLevelPolicy
FunctionEnd

Function ReadInstallRecordState
  ReadINIStr $2 "$EXEDIR\\record.ini" "status" "key"
  ReadINIStr $4 "$EXEDIR\\record.ini" "status" "version"
FunctionEnd

Function ReadTestMaintenance
  IfFileExists "$EXEDIR\\record.ini" 0 simulated
    Call ReadMaintenance
    Return
  simulated:
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTMAINT=" $1
  ${If} $1 != ""
    StrCpy $Maintenance 1
    StrCpy $InstalledNdis $1 1
    StrCpy $InstalledWpa $1 1 1
    StrCpy $CurrentWdm 1.05
    ${If} $NativeWdm != ""
      StrCpy $CurrentWdm $NativeWdm
    ${EndIf}
    StrCpy $CurrentNdis 5.0
    StrCpy $Target $CurrentWdm
    StrCpy $NdisLevel $CurrentNdis
  ${EndIf}
FunctionEnd

Function RemoveDeselectedComponents
FunctionEnd

Function WpaDetect
FunctionEnd
'''
    for name in ("ConfigureLevelComponents", "ApplyLevelComponents",
                 "RefreshNdisAvailability", "PlanNativeAddon", "WpaOption",
                 "ConfigureMaintenanceComponents", ".onSelChange"):
        program += function(source, name)
    start = source.index("!macro ReadInstalledLevel")
    program += source[start:source.index("!macroend\n", start) + len("!macroend\n")]
    read = function(source, "ReadMaintenance")
    read = read.replace('ReadRegStr $Ndis51Service HKLM "${ARP}" "Ndis51Service"',
                        r'ReadINIStr $Ndis51Service "$EXEDIR\ndis51.ini" "kit" "Ndis51Service"')
    read = re.sub(r'ReadReg(?:Str|DWORD) \$0 HKLM "System\\CurrentControlSet\\Services\\\$Ndis51Service\\Parameters" (".*")',
                  lambda match: r'ReadINIStr $0 "$EXEDIR\ndis51.ini" "$Ndis51Service" ' + match[1], read)
    read = re.sub(r'ReadReg(?:Str|DWORD) (\$\w+) HKLM (.*)',
                  r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', read)
    read = read.replace(r"$WINDIR\WINWDM", r"$EXEDIR\kit")
    save = function(source, "SaveMaintenanceLevels")
    save = re.sub(r'ReadRegStr (\$\w+) HKLM (.*)',
                  r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', save)
    save = re.sub(r'^([ \t]*)DetailPrint "Kept the (WDM|NDIS) reporting settings.*$',
                  r'\1FileWrite $R2 "|kept-\2"', save, flags=re.M)
    save = re.sub(r'^(\s*)(?:WriteINIStr|WriteRegDWORD|DeleteINIStr|DeleteRegValue) .*$',
                  r'\1FileWrite $R2 "|wrote-level"', save, flags=re.M)
    for is_win, system in (("IsWinNT4", "NT4"), ("IsWin2000", "WIN2000")):
        probe = "${"+is_win+"}"
        condition = f'$LevelSystem == "{system}"'
        read = read.replace(probe, condition)
        save = save.replace(probe, condition)
    program += read + save
    program += 'Function MaintenanceFailed\n  SetErrorLevel 2\n  Quit\nFunctionEnd\n'
    finish = function(source, "FinishNativeAddon")
    # Model registry deletion with a scratch file. The production command
    # must be removed entirely so the harness never touches the real key.
    delete = 'DeleteRegKey HKLM "${ARP}"'
    if finish.count(delete) != 1:
        raise RuntimeError("Missing DESKTOP registration rollback")
    program += finish.replace(delete, r'Delete "$EXEDIR\registration"').replace(
        'SetOutPath "$WINDIR"', 'SetOutPath "$EXEDIR"').replace(' /REBOOTOK', '')
    return program + PAGE_PROBE + "!insertmacro LevelFunctions\n"


def on_windows(makensis):
    with tempfile.TemporaryDirectory(prefix="desktop-policy-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        for name in ("kit_version.nsh", "setup_level_data.nsh", "setup_system.nsh"):
            shutil.copyfile(INSTALLER / name, scratch / name)
        levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
        # TestSystem replaces this function in the generated harness.
        levels = levels.replace(function(levels, "DetectLevelSystem"), "")
        show = "  nsDialogs::Show\n"
        if levels.count(show) != 1:
            raise RuntimeError("Missing DESKTOP level page show")
        # Retain the HWNDs of the real labels in the scratch build.
        for anchor, handle in (
            (r'"\$NativeText"\n  Pop \$0', "$TestNativeLabel"),
            (r'  Pop \$0\n  \$\{NSD_CreateGroupBox\} [^\n]*"NDIS level"', "$TestWdmReason"),
        ):
            matches = list(re.finditer(anchor, levels))
            if len(matches) != 1:
                raise RuntimeError(f"Missing or ambiguous DESKTOP label: {handle}")
            matched = matches[0].group()
            levels = levels.replace(matched, matched.replace("Pop $0", "Pop " + handle))
        # Inspect all controls before nsDialogs enters its message loop.
        label = '    Pop $0\n    ${If} $0 != ""'
        if levels.count(label) != 1:
            raise RuntimeError("Missing or ambiguous DESKTOP NDIS note")
        levels = levels.replace(label, label.replace("Pop $0", "Pop $0\n    StrCpy $TestNdisReason $0"))
        # HOSTCTL rejects version writes until the service has been adopted.
        command = """  ExecWait '"$Ndis51Tool" ndis51 version "$Ndis51Service" $1' $0"""
        if levels.count(command) != 1:
            raise RuntimeError("Missing or ambiguous routed version command")
        trace = r'''  ReadINIStr $0 "$EXEDIR\ndis51.ini" "$Ndis51Service" "WkNdis51Image"
  StrCmp $0 "" failed
  FileOpen $0 "$EXEDIR\routed.txt" w
  FileWrite $0 "$Ndis51Service|$1"
  FileClose $0
  StrCpy $0 0'''
        (scratch / "setup_levels.nsh").write_text(
            levels.replace(show, "  Call ProbePage\n" + show).replace(command, trace), encoding="ascii")
        (scratch / "plan.nsi").write_text(policy_program(), encoding="ascii")
        subprocess.run([makensis, "/V2", "plan.nsi"], cwd=scratch, env=environment, check=True)
        output = scratch / "plan.txt"
        base_install = scratch / "base-install.txt"
        for system, switches, expected in CASES:
            output.unlink(missing_ok=True)
            base_install.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, *switches.split()]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            result = output.read_text(encoding="ascii") if output.is_file() else None
            want = (2, None) if expected is None else (0, "|".join(expected))
            if (run.returncode, result) != want:
                raise RuntimeError(f"{system} {switches}: got {(run.returncode, result)}, expected {want}")
            want_base = expected is not None and (
                system not in NATIVE_SYSTEMS or expected[-1].startswith("1|"))
            if base_install.is_file() != want_base:
                raise RuntimeError(f"{system} {switches}: wrong base install result")
        print(f"DESKTOP Setup policy: {len(CASES)} runtime cases passed")
        rollback_cases = (
            ("WIN98SE", ["/NDIS"], "0", False),
            ("WIN2000", ["/WDM=1.20"], "0", False),
            ("WIN98", ["/NDIS", "/WPA"], "0", False),
            ("WIN2000", ["/NDIS", "/WDM=1.20"], "1", True),
            ("WIN2000", ["/NDIS"], "retained", True),
            ("NT4", ["/NDIS"], "0", True),
        )
        for system, switches, result, keep in rollback_cases:
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system,
                    "/TESTRESULT=" + result, *switches]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            paths = [scratch / "registration", scratch / "kit"]
            if run.returncode != (0 if keep else 2) or any(path.exists() != keep for path in paths):
                raise RuntimeError(f"{system} {switches}: wrong add-on rollback result")
            if keep:
                paths[0].unlink()
                (paths[1] / "UNINST.EXE").unlink()
                (paths[1] / "HOST" / "HOSTCTL.EXE").unlink()
                (paths[1] / "HOST").rmdir()
                paths[1].rmdir()
        print(f"DESKTOP Setup add-on rollback: {len(rollback_cases)} runtime cases passed")
        wpa_ready = scratch / "wpa-ready.txt"
        # State digits represent a successful native add-on, an existing
        # supplement and a supplement installed during this run.
        wpa_gate_cases = (
            ("WIN98", "", "000", False),
            ("WIN98", "", "100", False),  # Only the approximate WDM add-on succeeded.
            ("WIN98", "/NDIS", "100", False),  # The selected supplement failed.
            ("WIN98", "", "010", True),
            ("WIN98", "/NDIS", "101", True),
            ("WIN98SE", "", "000", True),
            ("WINME", "", "000", True),
            ("WIN2000", "", "000", True),
            ("WIN98SE", "/TESTMAINT=00", "000", True),
            ("WIN98", "/TESTMAINT=00", "000", False),
        )
        for system, switches, state, expected in wpa_gate_cases:
            wpa_ready.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system,
                    "/TESTWPAGATE=" + state, *switches.split()]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            if wpa_ready.is_file() != expected:
                raise RuntimeError(f"{system} {switches}: wrong WPA readiness with state {state}")
        print(f"DESKTOP Setup WPA gate: {len(wpa_gate_cases)} runtime cases passed")

        cap = scratch / "nt-cap.txt"
        for host_made, expected in (("0", None), ("1", "0x500")):
            cap.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/NDIS",
                    "/NDISLEVEL=5.0", "/TESTHOSTMADE=" + host_made]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = cap.read_text(encoding="ascii") if cap.is_file() else None
            if result != expected:
                raise RuntimeError(f"NT 4.0 NDIS cap write with HostMade={host_made}: {result}")
        print("DESKTOP Setup NT 4.0 NDIS install: existing and new service cases passed")

        wdm_settings = scratch / "nt-wdm-settings.txt"
        wdm_cases = (
            ("", "", "WdmMaxLevel=0x110|"),
            ("/WDM=1.05", "kept|", "WdmMaxLevel=0x105|"),
            ("/WDM120", "kept|", "WdmMaxLevel=0x110|WdmApproximate=1|"),
            ("/WDM120 /WDM=1.20", "kept|", "WdmMaxLevel=0x120|WdmApproximate=1|"),
        )
        for switches, existing, new in wdm_cases:
            for host_made, expected in (("0", existing), ("1", new)):
                wdm_settings.unlink(missing_ok=True)
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4",
                        "/TESTHOSTMADE=" + host_made, *switches.split()]
                subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
                result = wdm_settings.read_text(encoding="ascii")
                if result != expected + "continued":
                    raise RuntimeError(f"NT 4.0 WDM settings with HostMade={host_made} "
                                       f"and switches {switches!r}: {result}")
        print(f"DESKTOP Setup NT 4.0 WDM settings: {2 * len(wdm_cases)} runtime cases passed")

        output = scratch / "page.txt"
        fe_gate = json.loads((INSTALLER / "levels.json").read_text(encoding="ascii"))["gates"]["NDIS98FE"][0]
        for system, switches, states, suffixes, after_toggle in PAGE_CASES:
            output.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, *switches.split()]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            want = [states, *(label + suffix for label, suffix in zip(PAGE_LABELS, suffixes))]
            if system in NATIVE_SYSTEMS:
                wdm_reason = ("Other greyed WDM levels differ from the native level. Warning: "
                              "WDM 1.20 supplies limited functions for drivers that use the supplement" +
                              {"WIN98": "; with it the system reports 1.20.",
                               "WIN98SE": "; the system keeps reporting 1.00.",
                               "WINME": "; the system keeps reporting 1.05."}.get(system, "."))
                ndis_note = "Windows' own NDIS 5.0 is the default and needs no WINWDM components."
                if system == "WIN98":
                    if switches == "/TESTNDIS":
                        ndis_note = ("Setup has selected NDIS 5.0. The supplement adds 5.1 functions. "
                                     "See the NDIS guide for the 13 refused imports.")
                    else:
                        ndis_note = "Windows uses its native NDIS 4.1 without the optional 5.0 supplement."
                if system == "WIN2000":
                    wdm_reason = ("Other greyed WDM levels differ from the native level. Warning: "
                                  "WDM 1.20 supplies limited functions for drivers that use the supplement.")
                if system in ("WIN98SE", "WINME") and "/NDIS" in switches:
                    ndis_note = (r"Find Net\NNNN from the adapter's Enum Driver value (see the NDIS guide). "
                                 "After Setup, run HOSTCTL ndis51 adopt NNNN, then HOSTCTL ndis51 version NNNN 0.")
                elif system != "WIN98":
                    ndis_note += " Tick the NDIS layer on the previous page to add WKN51's limited NDIS 5.1 driver support."
                want.extend((NATIVE_CAPTIONS[system], wdm_reason, ndis_note))
                if system in ("WIN98SE", "WINME") and "/NDIS" in switches:
                    want.append(ndis_note[:-2] + "1.")
            if system == "WIN98" and fe_gate == "greyed":
                want[-1] = "Windows uses its native NDIS 4.1. 5.0: excludes drivers using 13 missing imports."
            if after_toggle:
                want.append(after_toggle)
            result = output.read_text(encoding="ascii").splitlines()
            if result != want:
                raise RuntimeError(f"{system} page: got {result}, expected {want}")
        print(f"DESKTOP Setup page: {len(PAGE_CASES)} runtime cases passed")

        wpa_page = scratch / "wpa.txt"
        wpa_cases = (
            ("NT4", "/NDIS", "3", "2 off3 on2 off3 on"),
            ("NT4", "/NDIS /NDISLEVEL=5.0", "2", "2 off3 on2 off3 on"),
            ("NT4", "/NDIS /NDISLEVEL=5.0 /WPA", "3", "2 off3 on2 off3 on"),
            ("NT4", "", "0", ""),
            ("NT4", "/TESTMAINT=11 /REMOVE-NDIS", "0", ""),
            ("WIN95", "", "0", ""),
            ("NT4", "/TESTMAINT=11", "3", "removed"),
            ("NT4", "/TESTMAINT=11 /REMOVE-WPA", "2", ""),
            ("NT4", "/TESTMAINT=10 /NDISLEVEL=5.1", "2", "03"),
            ("WIN98", "", "0", ""),
            ("WIN98", "/TESTNDIS", "2", "with supplement"),
            ("WIN98SE", "/NDIS", "2", "23 on2 off"),
            ("WINME", "/NDIS", "2", "23 on2 off"),
            ("WIN2000", "/NDIS", "2", "23 on2 off"),
        ) + tuple(
            (system, switches, initial, outcome)
            for system in ("WIN98SE", "WINME", "WIN2000")
            for switches, initial, outcome in (
                ("", "2", "standalone"),
                ("/TESTMAINT=00", "2", "standalone"),
                ("/TESTMAINT=01", "3", "removed"),
            )
        )
        for system, switches, initial, toggles in wpa_cases:
            wpa_page.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/TESTWPA=1", *switches.split()]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            expected = initial + "WPA and WPA2 for Wi-Fi\n" + toggles
            result = wpa_page.read_text(encoding="ascii")
            if result != expected:
                raise RuntimeError(f"{system} WPA page {switches}: got {result!r}, expected {expected!r}")
        print(f"DESKTOP Setup WPA page: {len(wpa_cases)} runtime cases passed")


        maintenance_cases = (
            ("", "", 0, "0|0|0"),
            ("", "/REMOVE-NDIS", 2, None),
            ("00", "/NDIS /WPA", 0, "1|1|0"),
            ("00", "/WPA", 2, None),
            ("10", "/WPA", 0, "1|1|0"),
            ("11", "", 0, "1|1|0"),
            ("11", "/REMOVE-NDIS", 0, "0|0|0"),
            ("11", "/REMOVE-WPA", 0, "1|0|0"),
            ("11", "/NDIS /REMOVE-NDIS", 2, None),
            ("11", "/WPA /REMOVE-WPA", 2, None),
        )
        plan = scratch / "plan.txt"
        for installed, switches, status, selection in maintenance_cases:
            plan.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4"]
            if installed:
                args.append("/TESTMAINT=" + installed)
            run = subprocess.run([*args, *switches.split()], cwd=scratch, env=environment, timeout=15)
            result = plan.read_text(encoding="ascii").split("|") if plan.is_file() else None
            actual = "|".join(result[-3:]) if result else None
            if (run.returncode, actual) != (status, selection):
                raise RuntimeError(f"DESKTOP maintenance {installed} {switches}: {run.returncode}, {result}")
            if installed and result and result[:2] != ["1.05", "5.0"]:
                raise RuntimeError(f"DESKTOP maintenance lost current levels: {result}")
        print(f"DESKTOP Setup maintenance: {len(maintenance_cases)} switch cases passed")

        kit = scratch / "kit"
        (kit / "WPA").mkdir(parents=True, exist_ok=True)
        (kit / "WPA" / "UNINST.EXE").touch()
        (kit / "UNINST.EXE").touch()
        record = scratch / "record.ini"
        ownership = scratch / "owned.txt"
        records = (
            ("legacy", "", 2, kit, "WINWDM", "0", 0, 1),
            ("current", KIT_VERSION, 0, kit, "WINWDM", "0", 0, 0),
            ("newer", "9.0", 0, kit, "WINWDM", "0", 2, 0),
            ("empty version", "", 0, kit, "WINWDM", "0", 2, 0),
            ("version unreadable", "", 5, kit, "WINWDM", "0", 2, 0),
            ("foreign name", "", 2, kit, "Other", "0", 2, 0),
            ("foreign icon", "", 2, kit, "WINWDM", "1", 2, 0),
            ("wrong folder", "", 2, kit / "WPA", "WINWDM", "0", 2, 0),
            ("missing uninstaller", KIT_VERSION, 0, kit / "missing", "WINWDM", "0", 2, 0),
        )
        count = 0
        for system in ("WIN98SE", "WINME", "WIN2000", "WIN98", "NT4"):
            for name, version, query, folder, display, icon, status, adopt in records:
                if system == "NT4" and adopt:
                    status, adopt = 2, 0
                # Keep coverage for older First Edition kits that installed WPA alone.
                ndis = "" if system == "WIN98" and name == "legacy" else "1"
                contents = (f"[status]\nkey=0\nversion={query}\n[kit]\n"
                            f'InstallLocation={folder}\nUninstallString= "{folder}\\UNINST.EXE"\n'
                            f"DisplayName={display}\nDisplayIcon={folder}\\UNINST.EXE,{icon}\n"
                            f"Ndis51={ndis}\nNdis51Vxd={ndis}\n"
                            f'[wpa]\nUninstallString= "{kit}\\WPA\\UNINST.EXE"\n')
                if query == 0:
                    contents = contents.replace("[wpa]", f"DisplayVersion={version}\n[wpa]")
                # INI string readers strip an enclosing pair of quotes.
                contents = contents.replace('= "', '=\'"').replace('EXE"\n', 'EXE"\'\n')
                record.write_text(contents, encoding="ascii")
                ownership.unlink(missing_ok=True)
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system]
                run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
                if run.returncode != status or ownership.exists() != (status == 0):
                    raise RuntimeError(f"{system} {name}: unexpected status {run.returncode}")
                if system in NATIVE_SYSTEMS and status == 0:
                    wdm = {"WIN98": "1.00", "WIN98SE": "1.00", "WINME": "1.05",
                           "WIN2000": "1.10"}[system]
                    ndis_level = "5.0" if ndis else ""
                    expected = f"1|{'1' if adopt else ''}|{wdm}|{ndis_level}|{ndis}|1"
                    if ownership.read_text(encoding="ascii") != expected:
                        raise RuntimeError(f"{system} {name}: ownership or levels changed")
                    if f"DisplayVersion={KIT_VERSION}" not in record.read_text(encoding="ascii"):
                        raise RuntimeError(f"{system} {name}: version marker missing")
                count += 1
        (kit / "NDIS").mkdir(exist_ok=True)
        (kit / "NDIS" / "OEMSETUP.INF").touch()
        ownership_cases = (("", 1), ("0", 1), ("10", 1), ("1", 1), ("", 0), ("1", 0))
        for mark, approximate in ownership_cases:
            contents = (f"[status]\nkey=0\nversion=0\n[kit]\n"
                        f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                        f"DisplayName=WINWDM\nDisplayVersion={KIT_VERSION}\n"
                        + (f"HostService={mark}\n" if mark else "")
                        + f"[host]\nWdmMaxLevel=0x100\nNdisMaxLevel=0x500\nWdmApproximate={approximate}\n")
            record.write_text(contents, encoding="ascii")
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/NDIS",
                    "/WDM=1.05", "/NDISLEVEL=5.1"]
            if not approximate:
                args.append("/WDM120")
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = ownership.read_text(encoding="ascii").split("|")
            if mark == "1":
                expected = (["1.00", "5.0", "1", ""]
                            + ["wrote-level"] * (2 if approximate else 3)
                            + [f"approx={'1' if approximate else ''}"])
            else:
                expected = ["1.10", "5.1", "1", "", "kept-WDM", "kept-NDIS", "approx="]
            if result[2:] != expected:
                raise RuntimeError(f"NT 4.0 maintenance HostService={mark!r}: {result}")
        print(f"DESKTOP Setup NT 4.0 maintenance: {len(ownership_cases)} ownership cases passed")

        # Replay real native maintenance selection against the retained record.
        for system, wdm in (("WIN98", "1.00"), ("WIN98SE", "1.00"),
                            ("WINME", "1.05"), ("WIN2000", "1.10")):
            for wpa, switch, selected in ((False, "/WPA", "1|1|0"),
                                          (True, "/REMOVE-WPA", "1|0|0"),
                                          (True, "/REMOVE-NDIS", "0|0|0")):
                contents = (f"[status]\nkey=0\nversion=0\n[kit]\n"
                            f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                            f"DisplayName=WINWDM\nDisplayVersion={KIT_VERSION}\nNdis51=1\nNdis51Vxd=1\n")
                if wpa:
                    contents += f"[wpa]\nUninstallString='\"{kit}\\WPA\\UNINST.EXE\"'\n"
                record.write_text(contents, encoding="ascii")
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, switch]
                subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
                if not plan.read_text(encoding="ascii").endswith("|" + selected):
                    raise RuntimeError(f"{system} {switch}: wrong maintenance selection")
                expected = f"1||{wdm}|5.0|1|{'1' if wpa else ''}"
                if ownership.read_text(encoding="ascii") != expected:
                    raise RuntimeError(f"{system} {switch}: ownership or levels changed")
                count += 1
        record.unlink()
        print(f"DESKTOP Setup adoption and native maintenance: {count} runtime cases passed")

        # Exercise the production gate, including the Windows 2000 route.
        route_cases = (
            ("WIN98SE", "/NDIS51=0007 /NDISLEVEL=5.1", 2, None),
            ("WINME", "/NDIS51=0042 /NDISLEVEL=5.0", 2, None),
            ("WINME", "/NDIS /NDISLEVEL=5.1", 0, None),
            ("WIN98SE", "/NDIS /NDISLEVEL=5.0", 0, None),
            ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.1", 0, "SERVICE|1"),
            ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.0", 0, "SERVICE|0"),
            ("WIN2000", "/NDIS51=SERVICE", 0, None),
            ("WIN2000", "/NDIS /NDISLEVEL=5.1", 2, None),
            ("WIN98", "/NDIS51=0007 /NDISLEVEL=5.0", 2, None),
            ("WIN98", "/NDIS /NDISLEVEL=5.1", 2, None),
            ("WIN98SE", "", 0, None),
        )
        route = scratch / "routed.txt"
        adoption = scratch / "ndis51.ini"
        for system, switches, status, expected in route_cases:
            route.unlink(missing_ok=True)
            adoption.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, *switches.split()]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            result = route.read_text(encoding="ascii") if route.is_file() else None
            if (run.returncode, result) != (status, expected):
                raise RuntimeError(f"{system} {switches}: wrong routed version result: {result}")
            if system == "WIN2000" and "/NDIS51=SERVICE" in switches:
                state = adoption.read_text(encoding="ascii")
                if "WkNdis51Image=adapter.sys" not in state or "Ndis51Service=SERVICE" not in state:
                    raise RuntimeError(f"{system} {switches}: fresh adoption was not recorded")
        for adopted in (False, True):
            route.unlink(missing_ok=True)
            adoption.unlink(missing_ok=True)
            if adopted:
                adoption.write_text("[SERVICE]\nWkNdis51Image=adapter.sys\n", encoding="ascii")
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN2000", "/TESTMAINT=10",
                    "/NDIS51=SERVICE", "/NDISLEVEL=5.1"]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            if route.read_text(encoding="ascii") != "SERVICE|1":
                raise RuntimeError(f"Windows 2000 maintenance: no report with adopted={adopted}")
            if ("Ndis51Service=SERVICE" in adoption.read_text(encoding="ascii")) == adopted:
                raise RuntimeError(f"Windows 2000 maintenance: wrong ownership with adopted={adopted}")
        route.unlink(missing_ok=True)
        adoption.unlink(missing_ok=True)
        args = [str(scratch / "plan.exe"), "/TESTOS=WIN2000", "/NDIS", "/TESTMAINT=10"]
        subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
        if route.read_text(encoding="ascii") != "ADAPTER|1":
            raise RuntimeError("Selecting NDIS 5.1 on the maintenance page did not set the report")
        print(f"DESKTOP Setup NDIS51 gate: {len(route_cases)} switch cases, two maintenance cases "
              "and one maintenance route page passed")

        record.write_text(f"[status]\nkey=0\nversion=0\n[kit]\n"
                          f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                          f"DisplayName=WINWDM\nDisplayVersion={KIT_VERSION}\nNdis51=1\n",
                          encoding="ascii")
        first = "[kit]\nNdis51Service=A\n[A]\nWkNdis51ReportVersion=1\n"
        active = first + "WkNdis51Image=adapter.sys\n"
        manual = active + "[B]\nWkNdis51Image=other.sys\nWkNdis51ReportVersion=0\n"
        maintenance_cases = (
            ("", first, 0, None),
            ("/NDIS51=B", active, 2, None),
            ("/NDIS51=B", manual, 0, None),
            ("/NDIS51=B /NDISLEVEL=5.1", manual, 0, "B|1"),
            ("/NDISLEVEL=5.0", active, 0, "A|0"),
        )
        for switches, state, status, report in maintenance_cases:
            route.unlink(missing_ok=True)
            adoption.write_text(state, encoding="ascii")
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN2000", *switches.split()]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            result = route.read_text(encoding="ascii") if route.is_file() else None
            if (run.returncode, result) != (status, report):
                raise RuntimeError(f"Windows 2000 {switches!r}: exit {run.returncode}, report {result}")
            if adoption.read_text(encoding="ascii") != state:
                raise RuntimeError(f"Windows 2000 {switches!r}: changed adoption state")
        record.unlink()
        adoption.unlink()
        print(f"DESKTOP Setup NDIS51: {len(maintenance_cases)} recorded-service cases passed")

        backtrack = scratch / "backtrack.txt"
        for system, states in (("WIN98SE", "300230"), ("WINME", "030230"), ("WIN2000", "003230")):
            backtrack.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/NDIS", "/TESTBACKTRACK=1"]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = backtrack.read_text(encoding="ascii")
            if result != f"5.1|0x501|3|{states}|5.0|0x500|2":
                raise RuntimeError(f"{system}: wrong NDIS and WPA choices after backtracking: {result}")
        print("DESKTOP Setup NDIS51 backtracking: three component page cases passed")

        # Grey NDIS51 by itself to check each routed platform can be gated.
        policy = json.loads((INSTALLER / "levels.json").read_text(encoding="ascii"))
        policy["gates"]["NDIS51"] = ["greyed", "unavailable"]
        generated = gen_levels.render(policy)[INSTALLER / "setup_level_data.nsh"]
        (scratch / "setup_level_data.nsh").write_text("\n".join(generated) + "\n", encoding="ascii")
        subprocess.run([makensis, "/V2", "plan.nsi"], cwd=scratch, env=environment, check=True)
        for system, states, service in (("WIN98SE", "300230", ""), ("WINME", "030230", ""),
                                        ("WIN2000", "003230", "/NDIS51=SERVICE")):
            route.unlink(missing_ok=True)
            output.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/NDIS"]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            page = output.read_text(encoding="ascii").splitlines()
            if route.exists() or page[0] != states or not page[-1].endswith("NDIS 5.1: unavailable."):
                raise RuntimeError(f"{system}: wrong greyed NDIS 5.1 page")
            run = subprocess.run([*args, "/S", "/NDISLEVEL=5.1", *service.split()],
                                 cwd=scratch, env=environment, timeout=15)
            if run.returncode != 2 or route.exists():
                raise RuntimeError(f"{system}: greyed NDIS 5.1 switch accepted")
        print("DESKTOP Setup NDIS51 greyed gate: three page and three switch cases passed")

        # Grey the FE gate again. Both ways of selecting the supplement must
        # now fail, while the untouched default still uses native NDIS.
        policy["gates"]["NDIS98FE"][0] = "greyed"
        generated = gen_levels.render(policy)[INSTALLER / "setup_level_data.nsh"]
        (scratch / "setup_level_data.nsh").write_text("\n".join(generated) + "\n", encoding="ascii")
        subprocess.run([makensis, "/V2", "plan.nsi"], cwd=scratch, env=environment, check=True)
        output = scratch / "plan.txt"
        fe_cases = (
            ("", 0, "1.00||0x100||0|0|0|0"),
            ("/NDIS", 2, None),
            ("/NDIS /NDISLEVEL=5.0", 2, None),
            ("/NDIS /WPA", 2, None),
        )
        for switches, status, expected in fe_cases:
            output.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN98", *switches.split()]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            result = output.read_text(encoding="ascii") if output.is_file() else None
            if (run.returncode, result) != (status, expected):
                raise RuntimeError(f"First Edition {switches}: greyed gate got {(run.returncode, result)}")
        print(f"DESKTOP Setup First Edition greyed gate: {len(fe_cases)} switch cases passed")


def main():
    if os.name == "nt":
        makensis = shutil.which(os.environ.get("MAKENSIS", "makensis"))
        if makensis:
            on_windows(makensis)
            return 0
    elif sys.platform == "linux":
        # Run the test with native Windows Python under WSL, so both NSIS
        # and the compiled policy program use ordinary Windows paths.
        python = shutil.which("python.exe")
        wslpath = shutil.which("wslpath")
        if python and wslpath and shutil.which("makensis.exe"):
            script = subprocess.check_output([wslpath, "-w", str(Path(__file__).resolve())], text=True).strip()
            return subprocess.run([python, "-B", script]).returncode
    print("DESKTOP Setup policy: skipped (requires Windows makensis and Windows execution)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
