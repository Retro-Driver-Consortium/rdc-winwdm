#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Compile and run the DESKTOP Setup policy with simulated system identities."""

import configparser
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import stat
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
INSTALLER = SRC / "installer"
sys.path.insert(0, str(INSTALLER))
import gen_levels
from check_nsis import installer_review_source, installer_scripts, xp_native_kmdf_source

# The version the installer stamps, read from the one place it is set.
KIT_VERSION = re.search(r'^!define KIT_VERSION "([0-9.]+)"', (INSTALLER / "kit_version.nsh").read_text(encoding="ascii"), re.M)[1]

# Outcomes are the resolved version strings and packed values, plus the plan
# and selected component flags. None means .onInit rejected the request.
CASES = [
    ("WIN95", "", ("1.00", "5.1", "0x100", "0x501", "0|0|0|0")),
    ("WIN95R2", "/WDM=1.05 /WDM120 /NDISLEVEL=5.0 /NDIS",
     ("1.05", "5.0", "0x105", "0x500", "1|1|0|0")),
    ("WIN95", "/WDM=1.10", None),
    ("WIN95", "/WDM=1.20", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("WIN95", "/WDM120 /WDM=1.20", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("WIN95", "/WDM=6.00", ("6.00", "5.1", "0x600", "0x501", "0|0|0|0")),
    ("WIN95R2", "/WDM=6.00", ("6.00", "5.1", "0x600", "0x501", "0|0|0|0")),
    ("NT4", "/WDM=1.05", ("1.05", "5.1", "0x105", "0x501", "0|0|0|0")),
    ("NT4SP3", "", ("1.10", "5.1", "0x110", "0x501", "0|0|0|0")),
    ("NT4SP3", "/WDM=1.20", None),
    ("NT4SP3", "/WDM=1.20 /WDM120", ("1.20", "5.1", "0x120", "0x501", "0|0|0|0")),
    ("NT4", "/NDIS", ("1.10", "5.1", "0x110", "0x501", "1|1|0|0")),
    ("NT4", "/NDIS /WPA", ("1.10", "5.1", "0x110", "0x501", "1|1|1|0")),
    ("NT4", "/NDIS /WPAfoo", ("1.10", "5.1", "0x110", "0x501", "1|1|0|0")),
    # Design record 0117: the NDIS 6.20 choice, route A only, by its level switch.
    ("NT4", "/NDIS /NDISLEVEL=6.20", ("1.10", "6.20", "0x110", "0x614", "1|1|0|0")),
    # On Windows 95, NDIS 6.20 raises WDM 1.00 to 6.0; 1.20 or 6.0 stands.
    ("WIN95", "/NDISLEVEL=6.20 /NDIS", ("6.00", "6.20", "0x600", "0x614", "1|1|0|0")),
    ("WIN95R2", "/WDM=1.00 /NDIS /NDISLEVEL=6.20", ("6.00", "6.20", "0x600", "0x614", "1|1|0|0")),
    ("WIN95", "/WDM=1.20 /NDIS /NDISLEVEL=6.20", ("1.20", "6.20", "0x120", "0x614", "1|1|0|0")),
    # The level resolved decides, not the /WDM120 opt-in.
    ("WIN95", "/WDM=1.00 /WDM120 /NDIS /NDISLEVEL=6.20", ("6.00", "6.20", "0x600", "0x614", "1|1|0|0")),
    ("WIN95R2", "/WDM=6.00 /NDIS /NDISLEVEL=6.20", ("6.00", "6.20", "0x600", "0x614", "1|1|0|0")),
    ("WIN95", "/NDIS /NDISLEVEL=5.1", ("1.00", "5.1", "0x100", "0x501", "1|1|0|0")),
    ("NT4", "/NDISLEVEL=6.20", None),
    ("NT4", "/NDIS /NDISLEVEL=6.2", None),
    ("NT4", "/NDIS /NDISLEVEL=6.0", None),
    ("NT4", "/NDIS620", None),
    ("NT4", "/NDIS /NDIS620=SERVICE", None),
    ("WIN98SE", "/NDIS /NDISLEVEL=6.20", None),
    ("WIN2000", "/NDIS /NDISLEVEL=6.20", None),
    ("NT4", "/NDISLEVEL=5.0", None),
    ("NT4", "/NDIS /NDISLEVEL=5.0 /NDISLEVEL=5.1", None),
    ("NT4", "/WDM=1.30", None),
    ("NT4", "/WDM=6.0", None),
    ("NT4", "/WDM120 /WDM=6.0", ("6.00", "5.1", "0x600", "0x501", "0|0|0|0")),
    ("NT4SP3", "/WDM=6.00 /WDM120", ("6.00", "5.1", "0x600", "0x501", "0|0|0|0")),
    ("NT4", "/NDIS6", None),
    ("NT4", "/REMOVE-NDIS6", None),
    ("NT4", "/NDIS /NDIS /NDISLEVEL=6.20", ("1.10", "6.20", "0x110", "0x614", "1|1|0|0")),
    ("NT4", "/NDIS /NDISLEVEL=6.20 /WPA", ("1.10", "6.20", "0x110", "0x614", "1|1|1|0")),
    ("NT4", "/NDIS /NDISLEVEL=6.20 /WDM120 /WDM=6.0", ("6.00", "6.20", "0x600", "0x614", "1|1|0|0")),
    ("NT4", "/NDIS /REMOVE-NDIS /NDISLEVEL=6.20", None),
    ("WIN98", "/NDIS /NDISLEVEL=6.20", None),
    ("WINME", "/NDIS /NDISLEVEL=6.20", None),
    # WDM 6.00 is an opt-in on Windows 2000 (docs/using/install.md); the 98
    # supplement's /WDM120 stays refused there.
    ("WIN2000", "/WDM=6.0", ("6.00", "5.0", "0x600", "0x500", "1|0|0|1")),
    ("WIN2000", "/WDM=6.00", ("6.00", "5.0", "0x600", "0x500", "1|0|0|1")),
    ("WIN2000", "/WDM120 /WDM=6.0", None),
    ("WIN2000", "/WDM=6.0 /WDM120", None),
    ("WIN2000", "/WDM120 /WDM=6.00", None),
    ("WIN2000", "/WDM=6.00 /WDM120", None),
    ("NT4", "/WDM=", None),
    ("NT4", "/WDMLEVEL=1.05", None),
    ("NT4", "/NDISLEV=5.0", None),
    ("NT4", "/NDIS /ndis51X=SERVICE", None),
    ("NT4", r"/D=C:\path", ("1.10", "5.1", "0x110", "0x501", "0|0|0|0")),
    ("NT4", "/WDM=1.00 /WDM=1.30", None),
    ("WIN98", "", ("1.00", "", "0x100", "", "0|0|0|0")),
    ("WIN98", "/WDM=1.20", ("1.20", "", "0x120", "", "1|0|0|1")),
    ("WIN98", "/WDM=6.00", ("6.00", "", "0x600", "", "1|0|0|1")),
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
    ("WIN98SE", "/WDM=6.00", ("6.00", "5.0", "0x600", "0x500", "1|0|0|1")),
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
    ("WINME", "/WDM=6.00", ("6.00", "5.0", "0x600", "0x500", "1|0|0|1")),
    ("WINME", "/NDISLEVEL=5.0", None),
    ("WIN2000", "", ("1.10", "5.0", "0x110", "0x500", "0|0|0|0")),
    ("WIN2000", "/WDM120 /WDM=1.20", None),
    ("WIN2000", "/WDM=1.10 /NDISLEVEL=5.0", None),
    ("WIN2000", "/WPA", ("1.10", "5.0", "0x110", "0x500", "1|0|1|0")),
    ("WIN2000", "/WDM=1.20", ("1.20", "5.0", "0x120", "0x500", "1|0|0|1")),
    ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.0", ("1.10", "5.0", "0x110", "0x500", "1|1|0|0")),
    ("WIN2000", "/NDIS /NDISLEVEL=5.1", ("1.10", "5.1", "0x110", "0x501", "1|1|0|0")),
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
    ("WIN95", "", "32201", ["", " (default)"], ""),
    ("WIN95R2", "/WDM120 /WDM=1.20 /NDIS", "23223", ["", " (default)"],
     "0x600|2|0|0x120|1|0|0x100||0"),
    ("NT4", "", "223001", ["", "", " (default)", " - approximate", "", " (default)"], ""),
    ("WIN98", "", "32200", ["", ""], ""),
    ("WIN98", "/TESTNDIS", "32230", ["", ""], "5.0|0x500"),
    ("WIN98SE", "/NDIS /TESTWDMCHOICE=1", "32232", [" (default)", ""], "0x600|2|1|0x120|1|1|0x100||0"),
    ("WINME", "", "32230", [" (default)", ""], ""),
    ("WINME", "/NDIS", "32232", [" (default)", ""], ""),
    ("WIN2000", "", "003230", ["", "", " (default)", " - approximate", " (default)", ""], ""),
]

WDM9X_CAPTIONS = (
    "Report WDM 1.20 (approximate)",
    "Report WDM 6.00 (approximate)",
)
WDM98_CAPTIONS = (
    "Add WDM 1.20 services (approximate)",
    "Add WDM 6.00 services (approximate)",
)
WDM600_EXPLANATION = (
    "WDM 6.00 adds Windows Vista and 7 kernel functions for newer drivers. Approximate: some functions "
    "are simplified, so they work for most drivers but do not behave exactly as on Windows Vista or 7."
)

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
!include "setup_cmdline.nsh"
!include "kit_version.nsh"
!define ARP "kit"
!define WPAARP "wpa"
!define HOSTKEY "host"
!define N51REPORTKEY "machine-report"
!define NETCLASS "System\CurrentControlSet\Services\Class\Net"
!define N51VXD "ndis-vxd"
@REPORT_MACROS@
Var Ndis51Installed
Var Ndis51ReportAdapter
Var TestKey
Var TestAccess
Var TestValue
Var TestRegistryFile
Var TestRegistrySection
Var Ndis51ReportReady
Var AdoptLegacyKit
Var InstalledWdm120
Var NativeAddon
Var NativeAddonInstalled
Var Wdm120Placed
Var Ndis51Kept
Var Ndis51KPlaced
Var TestRemoving
Var Ndis51VxdWritten
Var Ndis620Written
Var NdisSupplementReady
Var NdisStarted
Var Ndis620Started
Var HostMade
Var RepairInstall
Var RecoveredHost
Var RecoveredHostCopy
Var KeptBaseRegistration
Var BaseDriverWritten
Var KitServiceAttempted
Var BaseInstallError
Var BaseOperation
Var BaseCheckingVxdRemoval
Var SetupFlushStatus
Var Wdm95RegistrationStarted
Var Wdm95FilesWritten
Var InstalledNdis
Var InstalledWpa
Var KmdfInstalled
!macro LockKit prefix
!macroend
Var NdisCapWritten
Var TestNativeLabel
Var TestWdmReason
Var TestNdisReason
Var TestBacktrack
Var TestBackWpa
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
Section /o "KMDF" SecKmdf
SectionEnd
Function KmdfConfigure
FunctionEnd
Function KmdfReadInstalled
FunctionEnd
Function KmdfUpdateLevel600
FunctionEnd
Function ConfigureKmdfOnly
FunctionEnd
Function KmdfCheckDestination
FunctionEnd
Function KmdfRemove
FunctionEnd
Function Ndis620CngPreflight
FunctionEnd
@BASE_SECTION@
Section
  Call SaveNdis51Report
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
    ${If} $0 == "repair-refused"
      StrCpy $NativeAddonInstalled "0"
      StrCpy $RepairInstall "1"
    ${EndIf}
    StrCpy $INSTDIR "$EXEDIR\kit"
    SetOutPath "$INSTDIR\HOST"
    FileOpen $0 "$INSTDIR\HOST\HOSTCTL.EXE" w
    FileClose $0
    FileOpen $0 "$INSTDIR\UNINST.EXE" w
    FileClose $0
    FileOpen $0 "$INSTDIR\DESKTOP.VER" w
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
  ${If} $Wdm9x != 1
    !insertmacro ReadRadio $Wdm3
  ${EndIf}
  !insertmacro ReadRadio $Ndis0
  !insertmacro ReadRadio $Ndis1
!macroend

!macro ProbeWdmChoice control
  ${NSD_Check} ${control}
  Call TargetLeave
  StrCpy $0 0
  ${If} ${SectionIsSelected} ${SecWdm120}
    StrCpy $0 1
  ${EndIf}
  FileWrite $R0 "$WdmValue|$Approximate|$0"
  ${NSD_Uncheck} ${control}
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

; The user's tick across level changes and Back/Next with the NDIS layer still
; selected, then across clearing the layer. Each state is the box's, as WriteWpa.
Function ProbeWpaKeep
  FileOpen $R0 "$EXEDIR\wpa.txt" w
  ${NSD_Check} $WpaBox
  !insertmacro Click $WpaBox
  Call TargetLeave
  !insertmacro WriteWpa
  ${NSD_Uncheck} $Ndis0
  ${NSD_Check} $Ndis1
  !insertmacro Click $Ndis1
  !insertmacro WriteWpa
  ${NSD_Uncheck} $Ndis1
  ${NSD_Check} $Ndis0
  !insertmacro Click $Ndis0
  !insertmacro WriteWpa
  Call TargetLeave
  ${If} ${SectionIsSelected} ${SecWpa}
    FileWrite $R0 " on"
  ${EndIf}
  Call RefreshNdisAvailability
  Call CreateWpaChoice
  !insertmacro WriteWpa
  FileWrite $R0 "|"
  !insertmacro UnselectSection ${SecNdis}
  Call .onSelChange
  Call RefreshNdisAvailability
  Call CreateWpaChoice
  !insertmacro WriteWpa
  Call TargetLeave
  ${IfNot} ${SectionIsSelected} ${SecWpa}
    FileWrite $R0 " off"
  ${EndIf}
  ${If} $WpaEnabled == 1
    ${NSD_Check} $WpaBox
    !insertmacro Click $WpaBox
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 " again"
    ${EndIf}
  ${EndIf}
  FileClose $R0
FunctionEnd

; Maintenance with the layer and WPA installed: clearing the layer clears the
; box, and the user may tick it again.
Function ProbeWpaMaint
  FileOpen $R0 "$EXEDIR\wpa.txt" w
  !insertmacro WriteWpa
  !insertmacro UnselectSection ${SecNdis}
  Call .onSelChange
  Call RefreshNdisAvailability
  Call CreateWpaChoice
  !insertmacro WriteWpa
  Call TargetLeave
  ${IfNot} ${SectionIsSelected} ${SecWpa}
    FileWrite $R0 " off"
  ${EndIf}
  ${NSD_Check} $WpaBox
  !insertmacro Click $WpaBox
  Call TargetLeave
  ${If} ${SectionIsSelected} ${SecWpa}
    FileWrite $R0 " again"
  ${EndIf}
  FileClose $R0
FunctionEnd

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
  ${AndIf} $TestBackWpa == ""
    !insertmacro UnselectSection ${SecNdis}
    Call .onSelChange
  ${EndIf}
  System::Call 'user32::PostMessageA(p $HWNDPARENT, i 0x408, p 1, p 0)'
FunctionEnd

Function ProbePage
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTWDM600CLICK=" $1
  ${If} $1 != ""
    ; Leave the page as it opened, or after explicitly selecting WDM 6.00.
    StrCmp $1 "wdm" 0 +2
      !insertmacro Click $Wdm4
    Call TargetLeave
    FileOpen $R0 "$EXEDIR\wdm600click.txt" w
    FileWrite $R0 "$NdisLevel|$NdisValue|$Wdm600Repair"
    FileClose $R0
    Quit
  ${EndIf}
  ${If} $TestBacktrack == 1
  ${AndIf} $TestBackWpa != ""
    ; The real wizard, NDIS still selected: the box is changed and Back is
    ; pressed with no TargetLeave, then Next; the box must come back as left.
    FileOpen $R0 "$EXEDIR\backwpa.txt" a
    FileSeek $R0 0 END
    ${If} $TestRevisited != 1
      !insertmacro WriteWpa
      ${If} $TestBackWpa == "on"
        ${NSD_Check} $WpaBox
      ${Else}
        ${NSD_Uncheck} $WpaBox
      ${EndIf}
      !insertmacro Click $WpaBox
      FileWrite $R0 "|"
      FileClose $R0
      StrCpy $TestRevisited 1
      System::Call 'user32::PostMessageA(p $HWNDPARENT, i 0x408, p -1, p 0)'
      Return
    ${EndIf}
    !insertmacro WriteWpa
    Call TargetLeave
    ${If} ${SectionIsSelected} ${SecWpa}
      FileWrite $R0 "|WPA"
    ${EndIf}
    ${If} ${SectionIsSelected} ${SecNdis}
      FileWrite $R0 "|NDIS"
    ${EndIf}
    FileClose $R0
    Quit
  ${EndIf}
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
  ${ElseIf} $1 == "2"
    Call ProbeWpaKeep
    Quit
  ${ElseIf} $1 == "3"
    Call ProbeWpaMaint
    Quit
  ${EndIf}
  ${If} $NdisRouteTarget != ""
    ; Select 5.1 as if the user had used the page, then run the real leave handler.
    ${NSD_Uncheck} $Ndis0
    ${NSD_Check} $Ndis1
    !insertmacro Click $Ndis1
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
  ${If} $Wdm9x != 1
    !insertmacro WriteCaption $Wdm3
  ${EndIf}
  !insertmacro WriteCaption $Ndis0
  !insertmacro WriteCaption $Ndis1
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    !insertmacro WriteCaption $TestWdmReason
  ${EndIf}
  ${If} $NativeWdm != ""
    !insertmacro WriteCaption $TestNativeLabel
    !insertmacro WriteCaption $TestWdmReason
    !insertmacro WriteCaption $TestNdisReason
  ${EndIf}
  ${If} $LevelSystem == "WIN2000"
    StrCpy $3 ""
    !insertmacro ReadRadio $Wdm4
    FileWrite $R0 "$3$\r$\n"
    !insertmacro WriteCaption $Wdm4
  ${EndIf}
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTWDMCHOICE=" $1
  ${If} $LevelSystem == "WIN95R2"
  ${OrIf} $1 == "1"
    ${NSD_Uncheck} $Wdm0
    ${NSD_Uncheck} $Wdm1
    !insertmacro ProbeWdmChoice $Wdm2
    FileWrite $R0 "|"
    !insertmacro ProbeWdmChoice $Wdm1
    FileWrite $R0 "|"
    !insertmacro ProbeWdmChoice $Wdm0
    FileWrite $R0 "$\r$\n"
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



# Ndis620ReadValue for the policy program: values from the scratch INI files.
TEST_READER = r"""!macro Ndis620ReadValue type dest key name failure
  ; The production reader leaves its key, data, type and byte count in $3
  ; to $7 (a REG_SZ's count is its length and NUL): so does this one, so
  ; that a caller holding a decision there across the read fails here.
  StrCpy $3 0x7A7A
  StrCpy $4 "clobbered"
  StrCpy $5 1
  StrCpy $6 71
  StrCpy $7 0x7A7A
  ReadEnvStr $2 "WK_TEST_READ_FAIL"
  StrCmp $2 "${name}" 0 +3
    ClearErrors
    Goto ${failure}
  ; Another type or length (status 13): the reader answers "".
  ReadEnvStr $2 "WK_TEST_READ_FORM"
  ${If} $2 == "${name}"
    StrCpy ${dest} ""
    StrCpy $2 13
  ${Else}
    ClearErrors
    ${If} "${key}" == "${N51VXD}"
      ReadINIStr ${dest} "$EXEDIR\vxd.ini" "${key}" "${name}"
    ${Else}
      ReadINIStr ${dest} "$EXEDIR\record.ini" "${key}" "${name}"
    ${EndIf}
    StrCpy $2 0
    IfErrors 0 +2
      StrCpy $2 2
  ${EndIf}
  ClearErrors
!macroend
"""


def simulate_report_registry(source):
    """Model the API results while retaining the production control flow."""
    # DESKTOP Setup never defines the KIT_*_ACCESS names (only the WPA child
    # does): read the branch it compiles.
    source = re.sub(r"!ifdef KIT_\w+_ACCESS\n.*?!else\n(.*?)!endif\n", r"\1", source, flags=re.S)
    for signature, replacement in (
        (r'RegOpenKeyExA\(i 0x80000002, t "([^"]+)", i 0, i ([12]), \*i \.r3\) i \.r2',
         r'StrCpy $TestKey "\1"\nStrCpy $TestAccess \2\nCall TestReportOpen'),
        (r'RegQueryValueExA\(i r3, t "([^"]+)", i 0, \*i \.r4, \*i \.r0, \*i 4 r5\) i \.r2',
         r'StrCpy $TestValue "\1"\nCall TestReportQuery\n'
         '${If} $2 == 0\n${AndIf} $5 > 4\nStrCpy $2 234\n${EndIf}'),
        (r'RegQueryValueExA\(i r3, t "([^"]+)", i 0, \*i \.r4, i 0, \*i \.r5\) i \.r2',
         r'StrCpy $TestValue "\1"\nCall TestReportQuery'),
        (r'RegDeleteValueA\(i r3, t "([^"]+)"\) i \.r2',
         r'StrCpy $TestValue "\1"\nCall TestReportDelete'),
        (r'RegCloseKey\(i r3\)', ''),
    ):
        source = re.sub("System::Call 'advapi32::" + signature + "'", replacement, source)
    if "advapi32::" in source:
        raise RuntimeError("Unexpected DESKTOP report registry API call")
    return source


REPORT_REGISTRY = r"""Function TestReportOpen
  ReadEnvStr $2 "WK_TEST_REPORT_OPEN_FAIL"
  ${If} $2 == $TestKey
    StrCpy $2 5
    Return
  ${EndIf}
  StrCpy $2 0
  StrCpy $TestRegistrySection "kit"
  ${If} $TestKey == "${ARP}"
    ${If} $TestRemoving == 1
      StrCpy $TestRegistryFile "$EXEDIR\record.ini"
    ${Else}
      StrCpy $TestRegistryFile "$EXEDIR\ndis51.ini"
    ${EndIf}
  ${ElseIf} $TestKey == "${N51REPORTKEY}"
    StrCpy $TestRegistryFile "$EXEDIR\routed.txt"
  ${ElseIf} $TestKey == "${N51VXD}"
    StrCpy $TestRegistryFile "$EXEDIR\vxd.ini"
    StrCpy $TestRegistrySection "ndis-vxd"
  ${Else}
    StrCpy $TestRegistryFile "$EXEDIR\ndis51.ini"
    ${If} $LevelSystem == "WIN2000"
      StrLen $R7 "System\CurrentControlSet\Services\"
      StrCpy $R8 $TestKey $R7
      StrCpy $R9 $TestKey 11 -11
      StrCmp $R8 "System\CurrentControlSet\Services\" 0 unknown
      StrCmp $R9 "\Parameters" 0 unknown
      StrCpy $TestRegistrySection $TestKey -11 $R7
    ${Else}
      StrLen $R7 "${NETCLASS}\"
      StrCpy $R8 $TestKey $R7
      StrCmp $R8 "${NETCLASS}\" 0 unknown
      StrCpy $TestRegistrySection $TestKey "" $R7
    ${EndIf}
  ${EndIf}
  IfFileExists "$TestRegistryFile" done
  StrCpy $2 2
  done:
    Return
  unknown:
    StrCpy $2 5
FunctionEnd

Function TestReportQuery
  StrCmp $TestAccess 1 0 fail
  ReadEnvStr $2 "WK_TEST_REPORT_QUERY_FAIL"
  StrCmp $2 $TestValue fail
  ClearErrors
  ReadINIStr $0 "$TestRegistryFile" "$TestRegistrySection" "$TestValue"
  IfErrors absent
  StrCpy $2 0
  ReadINIStr $4 "$TestRegistryFile" "$TestRegistrySection.types" "$TestValue"
  ${If} $4 == ""
    StrCpy $4 4
    StrCmp $TestValue "Ndis51Service" 0 +2
      StrCpy $4 1
  ${EndIf}
  ReadINIStr $5 "$TestRegistryFile" "$TestRegistrySection.sizes" "$TestValue"
  ${If} $5 == ""
    ${If} $TestValue == "Ndis51Service"
      StrLen $5 $0
      IntOp $5 $5 + 1
    ${Else}
      StrCpy $5 4
    ${EndIf}
  ${EndIf}
  ClearErrors
  Return
  absent:
    StrCpy $2 2
    ClearErrors
    Return
  fail:
    StrCpy $2 5
FunctionEnd

Function TestReportDelete
  StrCmp $TestAccess 2 0 fail
  ReadEnvStr $2 "WK_TEST_REPORT_DELETE_FAIL"
  StrCmp $2 $TestValue fail
  ClearErrors
  ReadINIStr $R7 "$TestRegistryFile" "$TestRegistrySection" "$TestValue"
  IfErrors absent
  DeleteINIStr "$TestRegistryFile" "$TestRegistrySection" "$TestValue"
  IfErrors fail
  StrCpy $2 0
  Return
  absent:
    StrCpy $2 2
    ClearErrors
    Return
  fail:
    StrCpy $2 5
FunctionEnd
"""


def recovery_program(base):
    # Exercise the production branches with scratch files in place of
    # registry writes and a trace in place of flushes and SCM calls.
    start = base.index("  Call RestoreDesktopReceiptMarks\n")
    end = base.index("  Call Winmm95Commit\n", start)
    rollback = base.index("\n  flush_rollback:\n", end)
    flow = base[start:end] + "\n  Goto success\n" + base[rollback:]
    flow = flow.replace('${IsNT}', '$LevelSystem == "NT4"')
    flow = flow.replace('${IsWin2000}', '$LevelSystem == "WIN2000"')
    # The scratch INI delete represents a successful VxD removal. The
    # following open sees that the registry key is absent.
    flow = re.sub(r"(?m)^([ \t]*)System::Call 'advapi32::RegOpenKeyExA.*$", r"\1StrCpy $2 2", flow)
    flow = re.sub(r'(?m)^([ \t]*)System::Call .*$', r'\1Abort "Unexpected VxD rollback"', flow)
    flow = re.sub(r'(?m)^([ \t]*)File ".*"$', r'\1ClearErrors', flow)
    flow = re.sub(r'(?m)^([ \t]*)!insertmacro TargetDriver \S+ (SYS|386)$',
                  r'\1!insertmacro TraceRecovery "place" "WINWDM.\2"\n'
                  r'\1FileOpen $R8 "$INSTDIR\\WINWDM.\2" w\n\1FileClose $R8', flow)
    flow = flow.replace('$DESKTOP\\', '$EXEDIR\\')
    # The Start menu group (record 0111, section 14) in the scratch folder.
    flow = flow.replace('$SMPROGRAMS\\', '$EXEDIR\\')
    flow = flow.replace(r'$WINDIR\SYSTEM.INI', r'$EXEDIR\SYSTEM.INI')
    flow = flow.replace(r'$SYSDIR\drivers', r'$EXEDIR\drivers')
    flow = flow.replace("${KITKEY}", "base").replace("${VXD}", "vxd")
    flow = re.sub(r'(?m)^([ \t]*)!insertmacro (FlushSetup\w+) (".*") \w+$',
                  r'\1!insertmacro TraceRecovery "\2" \3', flow)
    flow = re.sub(r'(?m)^([ \t]*)WriteReg(?:Str|DWORD) HKLM ("[^"]+") ("[^"]+") (.*)$',
                  r'\1!insertmacro TraceRecovery "write" \3\n'
                  r'\1WriteINIStr "$EXEDIR\\record.ini" \2 \3 \4', flow)
    flow = flow.replace('  Call WriteDesktopReceipt\n  IfErrors rollback',
                        '  Call WriteDesktopReceipt\n'
                        '  StrCmp $TestBaseFailure "receipt" 0 +2\n'
                        '    SetErrors\n'
                        '  IfErrors rollback')
    arp = r'  WriteINIStr "$EXEDIR\record.ini" "${ARP}" "InstallLocation" "$INSTDIR"'
    if arp not in flow:
        raise RuntimeError("Missing DESKTOP recovery ARP install path")
    flow = flow.replace(arp, arp + '\n  StrCmp $TestBaseFailure "arp" 0 +2\n    SetErrors')
    flow = re.sub(r'(?m)^([ \t]*)DeleteRegValue HKLM (.*)$',
                  r'\1DeleteINIStr "$EXEDIR\\record.ini" \2', flow)
    flow = flow.replace('!insertmacro RemoveKitRecords', r'DeleteINISec "$EXEDIR\record.ini" "kit"')
    flow = flow.replace('!insertmacro RemoveKitDisplay', r'DeleteINISec "$EXEDIR\record.ini" "kit"')
    flow = re.sub(r'(?m)^([ \t]*)DeleteRegKey /ifempty HKLM .*$', r'\1ClearErrors', flow)
    flow = flow.replace('!insertmacro DeleteKitValue "${HOSTKEY}" "WdmMaxLevel" rollback',
                        r'DeleteINIStr "$EXEDIR\record.ini" "host" "WdmMaxLevel"' + "\n        ClearErrors")
    flow = flow.replace("Call Winmm95Rollback", "ClearErrors")
    flow = flow.replace("Call RestoreWdm95Choice", "ClearErrors")
    for command in ("host register", "host unregister", 'NTSVC.EXE" install', 'NTSVC.EXE" remove'):
        label = command.replace('.EXE"', '')
        result = ('$TestNtsvc' if label == "NTSVC install" else
                  '$TestHostRegister' if label == "host register" else '0')
        flow = re.sub(rf'(?m)^([ \t]*)ExecWait .*{re.escape(command)}.* \$0$',
                      rf'\1!insertmacro TraceRecovery "service" "{label}"\n\1StrCpy $0 {result}', flow)
    flow = re.sub(r'(?m)^([ \t]*)(?:CreateShortcut|CopyFiles) .*$', r'\1ClearErrors', flow)
    # Setup aborts its section. In a function, Quit carries the recorded
    # errorlevel out of the generated executable as expected.
    flow = re.sub(r'(?m)^([ \t]*)Abort .*$', r'\1SetErrorLevel 2\n\1Quit', flow)
    if re.search(r'(?m)^[ \t]*(?:\w*Reg\w+|ExecWait|System::Call)\b', flow):
        raise RuntimeError("DESKTOP recovery trace contains an unstubbed system operation")
    return r"""
!macro TraceRecovery action value
  FileOpen $R8 "$EXEDIR\recovery-trace.txt" a
  IfErrors failed
  FileSeek $R8 0 END
  FileWrite $R8 "${action}|${value}$\r$\n"
  FileClose $R8
  IfErrors failed
!macroend

Var TestNtsvc
Var TestHostRegister
Var TestBaseFailure
Function TestRecovery
  ReadEnvStr $TestBaseFailure "WK_TEST_BASE_FAILURE"
  ReadEnvStr $TestNtsvc "WK_TEST_NTSVC"
  ReadEnvStr $TestHostRegister "WK_TEST_HOST_REGISTER"
  ${If} $TestNtsvc == ""
    StrCpy $TestNtsvc 0
  ${EndIf}
  ${If} $TestHostRegister == ""
    StrCpy $TestHostRegister 0
  ${EndIf}
  ClearErrors
""" + flow + r"""
  success:
  FileOpen $0 "$EXEDIR\recovery.txt" w
  IfErrors failed
  FileWrite $0 "$RepairInstall|$KeptBaseRegistration"
  FileClose $0
  SetErrorLevel 0
  Return
FunctionEnd
Section "Uninstall"
  SetErrorLevel 0
SectionEnd
"""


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
    preamble, marker, install_body = base.partition("\n  Call RestoreDesktopReceiptMarks")
    if not marker:
        raise RuntimeError("Missing DESKTOP base install path")
    # Run the redirected destination gate before preflight in recovery cases.
    # Policy-only cases stop before touching an installation folder.
    preamble = preamble.replace("    Call CheckInstallDestination\n", r"""    ClearErrors
    ${GetParameters} $0
    ${GetOptions} $0 "/TESTRECOVERY" $1
    ${If} ${Errors}
      ClearErrors
      ${GetOptions} $0 "/TESTREPAIRPREFLIGHT" $1
    ${EndIf}
    ${IfNot} ${Errors}
      Call CheckInstallDestination
      StrCmp $INSTDIR "$EXEDIR\kit" +3
        SetErrorLevel 2
        Quit
    ${EndIf}
""")
    # Keep the actual adoption branch while recording its only registry write.
    preamble = preamble.replace(
        'WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"',
        r'WriteINIStr "$EXEDIR\record.ini" "kit" "DisplayVersion" "${KIT_VERSION}"')
    preamble = preamble.replace("${IsWin2000}", '$LevelSystem == "WIN2000"')
    # Keep maintenance policy but never copy payload, write an uninstaller,
    # or create real Start menu items in this fixture.
    preamble = re.sub(
        r'(?m)^([ \t]*)(?:File "../build/(?:HOSTCTL|INFCONV|INFCONVC)\.EXE"|'
        r'WriteUninstaller "\$INSTDIR\\UNINST\.EXE"|CreateDirectory "\$SMPROGRAMS\\RDC WinWDM"|'
        r'CreateShortcut "\$SMPROGRAMS\\RDC WinWDM\\[^"]+" .*)$',
        r'\1ClearErrors', preamble)
    preamble = preamble.replace(
        'ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"',
        r'ReadINIStr $0 "$EXEDIR\winmm95.ini" "test" "Staged"')
    # Use the actual WDM settings branch and record what it would do to the
    # service. The continuation marker is where Setup proceeds to NTSVC.
    start = "  host_service_ready:\n"
    stop = "    StrCmp $KeptBaseRegistration 1 kit_service_ready"
    _, start_found, rest = install_body.partition(start)
    wdm_settings, stop_found, _ = rest.partition(stop)
    if not start_found or not stop_found:
        raise RuntimeError("Missing DESKTOP WDM settings branch")
    wdm_settings = re.sub(r'(?m)^([ \t]*)!insertmacro (?:FlushSetupKey|DeleteKitValue) .*$', r'\1ClearErrors', wdm_settings)
    for command, trace in (
        ('WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue',
         'FileWrite $R1 "WdmMaxLevel=$WdmValue|"'),
        ('WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 1',
         'FileWrite $R1 "WdmApproximate=1|"'),
        ('WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 2',
         'FileWrite $R1 "WdmApproximate=2|"'),
        ('WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1',
         'FileWrite $R1 "Wdm600Files=1|"'),
        ('DetailPrint "Kept the WDM reporting settings of the existing WDMHOST service."',
         'FileWrite $R1 "kept|"'),
    ):
        if wdm_settings.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP WDM settings command: {command}")
        wdm_settings = wdm_settings.replace(command, trace)
    base_section = r"""Section "-WINWDM base"
""" + preamble + r"""
  ClearErrors
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTRECOVERY" $1
  ${IfNot} ${Errors}
    Call TestRecovery
    Quit
  ${EndIf}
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
""" + cap[1].replace(write, trace).replace(
        '!insertmacro FlushSetupKey "${HOSTKEY}" ndis_failed', 'ClearErrors') + r"""  ${EndIf}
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
    if fresh != expected + '\n    !insertmacro FlushSetupKey "${ARP}" ndis_failed':
        raise RuntimeError("Missing DESKTOP fresh NDIS 5.1 fall-through to service configuration")
    fresh = expected
    fresh = re.sub(r'^    WriteRegDWORD .*$', '    ClearErrors', fresh, flags=re.M)
    fresh = fresh.replace('  SetOutPath "$INSTDIR"', '  ClearErrors')
    ndis_section = (existing + fresh + '\n  ${EndIf}\n').replace(
        "${IsWin2000}", '$LevelSystem == "WIN2000"')
    # The production base runs before SecNdis. This policy fixture runs its
    # stub section first, so leave saving repaired levels to ndis620_cases.
    ready = ndis.split("  ndis_installed:", 1)[1]
    installed = '    StrCpy $NativeAddonInstalled 1\n'
    # Route B file placement is outside this level and report fixture.
    ndis_section += nt_cap + "  ndis51_vxd:\n" + ready.split(installed, 1)[0] + installed
    configure = ndis51_program(source)
    wdm_vars = ["Var Wdm95MaxChanged", "Var Wdm95ApproxChanged",
                "Var Wdm95MaxBefore", "Var Wdm95ApproxBefore",
                "Var Wdm95MaxRecord", "Var Wdm95ApproxRecord"]
    macros = ("DeleteKitValue", "ReadNdis51Report", "ClearNdis51Report",
              "RemoveNdis51VxdValues", "Ndis51VxdOwned", "UnregisterNdis51Vxd",
              "RemoveNdis6NetDiFile", "RemoveNdis6NetDi")
    macro_text = "".join(re.search(rf"^!macro {name} .*?^!macroend\n", source,
                                   re.M | re.S)[0] for name in macros)
    # The WKN51 registration lives in vxd.ini, its files in the harness folder.
    for command, simulation in (('  DeleteRegKey /ifempty HKLM "${N51VXD}"\n', ''),
                                (r'"$SYSDIR\WKN51\WKN51.VXD"', r'"$EXEDIR\WKN51\WKN51.VXD"')):
        if macro_text.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP WKN51 registration command: {command}")
        macro_text = macro_text.replace(command, simulation)
    macro_text = TEST_READER + macro_text
    program = ("Var Winmm95Made\nVar InstalledWdm600\n" + "\n".join(wdm_vars) + "\n" + PROGRAM.replace("@REPORT_MACROS@", simulate_report_registry(macro_text))
               .replace("@BASE_SECTION@", base_section)
               .replace("@NDIS_SECTION@", ndis_section).replace("@WPA_GATE@", wpa_gate))
    writer = function(source, "SaveNdis51Report")
    write = '  WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion" $1'
    if writer.count(write) != 1:
        raise RuntimeError("Missing DESKTOP machine report writer")
    # A HOSTCTL version that runs on 98 SE or Me while Setup is open sets the
    # recorded adapter's override just before Setup takes the mutex.
    lock = """  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-NDIS51-Transaction") i .r6'\n"""
    if writer.count(lock) != 1:
        raise RuntimeError("Missing DESKTOP 98 SE and Me transaction mutex")
    writer = writer.replace(lock, r"""  ReadEnvStr $R7 "WK_TEST_CONCURRENT_OVERRIDE"
  ${If} $R7 != ""
    ReadINIStr $R8 "$EXEDIR\ndis51.ini" "kit" "Ndis51Service"
    WriteINIStr "$EXEDIR\ndis51.ini" "$R8" "WkNdis51ReportVersion" $R7
  ${EndIf}
""" + lock)
    program += writer.replace(write, r"""  ReadEnvStr $0 "WK_TEST_REPORT_FAIL"
  ${If} $0 == 1
    SetErrors
  ${Else}
    ClearErrors
    WriteINIStr "$EXEDIR\routed.txt" "kit" "Ndis51ReportVersion" $1
  ${EndIf}""")
    find_adapter = function(source, "FindNdis51ReportAdapter").replace(
        'ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"',
        r'ReadINIStr $0 "$EXEDIR\ndis51.ini" "kit" "Ndis51Service"')
    program += REPORT_REGISTRY + simulate_report_registry(find_adapter)

    # Run the uninstall section's actual ownership, cleanup and ARP removal.
    uninstall = source.split('Section "Uninstall"\n', 1)[1]
    start = uninstall.index('!ifdef WITH_NDIS\n  StrCpy $Ndis51VxdWritten ""')
    end = uninstall.index('  StrCmp $Wdm120Held "1"', start)
    remove = uninstall[start:end]
    # The production native cleanup must stay inside the harness directory.
    # Win9x reboot queue behavior is exercised by the guest cut checks.
    remove = remove.replace(r"$SYSDIR\WKN51", r"$EXEDIR\WKN51").replace(
        "Call un.Winmm95Pending", "StrCpy $4 0").replace(
        '!insertmacro RemoveNdis6NetDi "un."', '!insertmacro RemoveNdis6NetDi ""')
    marks_start = uninstall.index('  ${If} ${IsNT}')
    marks_end = uninstall.index('  ${If} ${AtLeastWin2000}', marks_start)
    marks = uninstall[marks_start:marks_end].replace('${IsNT}', '$LevelSystem == "WIN2000"')
    placed = re.search(r'^!macro ReadNdis51Placed .*?^!macroend\n', source, re.M | re.S)[0]
    program += placed
    stub = re.search(r'^!macro RemoveNdis51Stub .*?^!macroend\n', source, re.M | re.S)[0]
    for command, simulation in (
        (r'StrCpy $0 "$SYSDIR\drivers\${name}"', 'StrCpy $0 "${name}"'),
        ('Delete /REBOOTOK "$0"', r'''FileOpen $6 "$EXEDIR\stubs.txt" a
  FileSeek $6 0 END
  FileWrite $6 "$0$\n"
  FileClose $6
  ReadEnvStr $1 "WK_TEST_STUB_IN_USE"'''),
        ("System::Call 'kernel32::GetFileAttributesA(t r0) i .r1 ?e'\n  Pop $2",
         """${If} $0 == $1
    StrCpy $1 0
  ${Else}
    StrCpy $1 -1
    StrCpy $2 2
  ${EndIf}"""),
        ("System::Call 'kernel32::MoveFileExA(t r0, p 0, i 4) i .r1'",
         'ReadEnvStr $1 "WK_TEST_STUB_QUEUE_OK"\n    StrCmp $1 1 +2\n      StrCpy $1 0'),
    ):
        if stub.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP stub removal command: {command}")
        stub = stub.replace(command, simulation)
    program += stub
    # Model RemoveKitRecords' own value deletions in the scratch record. Its key
    # delete is /ifempty, so the record file stays while other values remain.
    macro = re.search(r'^!macro RemoveKitRecords$(.*?)^!macroend$', source, re.M | re.S)[1]
    display = re.search(r'^!macro RemoveKitDisplay$(.*?)^!macroend$', source, re.M | re.S)[1]
    macro = macro.replace('!insertmacro RemoveKitDisplay', display)
    names = re.findall(r'^\s*DeleteRegValue HKLM "\$\{ARP\}" "([^"]+)"$', macro, re.M)
    if not {"Ndis51", "Ndis51K", "Ndis51Vxd", "Ndis51Service"} <= set(names):
        raise RuntimeError("RemoveKitRecords no longer deletes each NDIS ownership value")
    records_simulation = "\n".join(
        f'DeleteINIStr "$EXEDIR\\record.ini" "kit" "{name}"' for name in names)
    for command, simulation in (
        ('!insertmacro RemoveKitRecords', records_simulation),
    ):
        if remove.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP uninstall command: {command}")
        remove = remove.replace(command, simulation)
    # The uninstaller's NDIS 5.1 decisions: the native preflight and the one
    # transaction, each exit read from the environment (0 when unset); the
    # transaction itself is exercised by ndis51_cases.
    first = uninstall.index('    ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"')
    last = uninstall.index('    ndis51_uninstall_done:', first) + len('    ndis51_uninstall_done:\n')
    release = re.sub(r'(?m)^ *!insertmacro Ndis51(?:Log|Result) [^\n]*\n', '', uninstall[first:last])
    release = release.replace('${IsWin2000}', '$LevelSystem == "WIN2000"')
    for command, simulation in (
        ('ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"', r'ReadINIStr $0 "$EXEDIR\record.ini" "kit" "Ndis51Service"'),
        ('ReadRegStr $3 HKLM "${ARP}" "Ndis51Pending"', r'ReadINIStr $3 "$EXEDIR\record.ini" "kit" "Ndis51Pending"'),
        (r'${IfNot} ${FileExists} "$INSTDIR\HOST\HOSTCTL.EXE"', '${If} 1 == 0'),
        ('Call un.Ndis51CheckState', 'StrCpy $2 1'),
        (r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 native "$4"' $1""",
         'ReadEnvStr $1 "WK_TEST_NATIVE_EXIT"\n      StrCmp $1 "" 0 +2\n      StrCpy $1 0\n      ClearErrors'),
        (r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact uninstall' $1""",
         r"""FileOpen $3 "$EXEDIR\release-check.txt" w
    FileClose $3
    ReadEnvStr $1 "WK_TEST_RELEASE_EXIT"
    StrCmp $1 "" 0 +2
    StrCpy $1 0
    ClearErrors"""),
    ):
        if release.count(command) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP early release command: {command}")
        release = release.replace(command, simulation)
    program += ('Function TestUninstall\n  StrCpy $TestRemoving 1\n' + marks +
                release + remove + "FunctionEnd\n")
    program += configure
    # The NDIS 6.20 layer's placement, and the check that the recorded layer
    # is the kit's, are run by ndis620_cases (record 0117); here the check's
    # answer is the test's.
    program += ("Function Ndis620Apply\n  ClearErrors\nFunctionEnd\n"
                "Function Ndis620Finish\nFunctionEnd\n")
    program += ("Var Ndis620State\nFunction Ndis620Owned\n"
                "  ReadINIStr $Ndis620State \"$EXEDIR\\record.ini\" \"test620\" \"owned\"\n"
                "  ClearErrors\nFunctionEnd\n")
    program += function(source, "AppendSetupLog")
    program += function(source, "CheckNativeWdmChoice")
    program += 'Function PlaceSystemUsbd\nFunctionEnd\n'
    # The WDM 6.00 tool refresh copies the payload; it is outside this fixture.
    program += 'Function RefreshWdmSetupTools\n  ClearErrors\nFunctionEnd\n'
    init = init.replace(r'"$WINDIR\WINWDM"', r'"$EXEDIR\kit"')
    program += init.replace(probe, r"""Call TestSystem
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/TESTREMOVEREPORT" $1
  ${IfNot} ${Errors}
    Call TestUninstall
    SetErrorLevel 0
    Quit
  ${EndIf}""").replace(
        "Call ReadMaintenance", "Call ReadTestMaintenance").replace("FunctionEnd\n", r'''
  ; Simulate ticking the component on the page after .onInit.
  ${GetParameters} $0
  ${GetOptions} $0 "/TESTBACKTRACK=" $TestBacktrack
  ClearErrors
  ${GetOptions} $0 "/TESTBACKWPA=" $TestBackWpa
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
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      StrCpy $CurrentWdm $DefaultWdm
      StrCpy $CurrentNdis $DefaultNdis
    ${EndIf}
    StrCpy $Target $CurrentWdm
    StrCpy $NdisLevel $CurrentNdis
  ${EndIf}
FunctionEnd

Function CheckWdm95Choice
  ReadINIStr $Wdm95MaxBefore "$EXEDIR\\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ReadINIStr $Wdm95ApproxBefore "$EXEDIR\\SYSTEM.INI" "WINWDM" "WdmApproximate"
  ClearErrors
  StrCpy $Wdm95MaxRecord ""
  StrCpy $Wdm95ApproxRecord ""
FunctionEnd

Function RestoreWdm95Choice
FunctionEnd

; The 98/Me recovery has its own cases (setup_level_policy_test.py).
Function Recover98Supplement
FunctionEnd

Function RemoveDeselectedComponents
FunctionEnd

; The multimedia Setup fixture exercises the called functions themselves.
!macro TraceWinmm95 NAME
Function Winmm95${NAME}
  FileOpen $0 "$EXEDIR\\winmm95.txt" a
  FileSeek $0 0 END
  FileWrite $0 "${NAME}|"
  FileClose $0
  ReadINIStr $0 "$EXEDIR\\winmm95.ini" "test" "Fail"
  StrCmp $0 "${NAME}" 0 +3
    SetErrors
    Return
  ClearErrors
FunctionEnd
!macroend
!insertmacro TraceWinmm95 RemoveMedia
!insertmacro TraceWinmm95 Install
!insertmacro TraceWinmm95 Commit
!insertmacro TraceWinmm95 Aliases

Function WpaDetect
FunctionEnd
'''
    for name in ("ConfigureLevelComponents", "ApplyLevelComponents",
                 "RefreshNdisAvailability", "PlanNativeAddon", "WpaOption",
                 "ConfigureMaintenanceComponents", ".onSelChange"):
        program += function(source, name)
    early = function(source, "PreflightWindows7")
    registration = re.search(r"(?m)^ +System::Call .*RegOpenKeyExA.*$", early)[0]
    early = early.replace(registration, r"""        ${GetParameters} $0
        ${GetOptions} $0 "/TESTHOSTMADE=" $1
        StrCpy $0 2
        ${If} $1 == "0"
          StrCpy $0 0
        ${EndIf}""")
    early = re.sub(r"(?m)^ +System::Call .*RegCloseKey.*\n", "", early)
    early = early.replace(r"$SYSDIR\drivers", r"$EXEDIR\drivers")
    early = early.replace(r'../build/WDMHOST.SYS', 'wdmhost.bin')
    early = re.sub(r'(?m)^([ \t]*)MessageBox .* "((?:The (?:registered|installed|NDIS)|Setup could not verify).*?)" /SD IDOK$',
                   r'\1FileOpen $R4 "$EXEDIR\\refused.txt" w\n'
                   r'\1FileWrite $R4 "\2"\n\1FileClose $R4', early)
    program += function(source, "CheckInstalledHostImage").replace(
        r"$SYSDIR\drivers", r"$EXEDIR\drivers")
    program += function(source, "NotifyRepair").replace(
        r"$TEMP\WINWDM-Setup.log", r"$EXEDIR\recovery.log")
    # The installed NDIS layer is compared with the payload in this Setup;
    # the scratch payload stands for it. The interrupted-run retry has its
    # own cases (ndis620_cases).
    parent = function(source, "SameFiles") + function(source, "CheckInstalledNdisParent")
    program += (parent.replace("../build/WKNDIS.SYS", "ndis-parent.bin")
                .replace("../build/WKNDIS95.SYS", "ndis95-parent.bin")
                .replace("../ndis/oemsetup.inf", "ndis-inf.bin")
                .replace("../build/WKNDIS3.SYS", "ndis3.bin")
                .replace("../build/WKNDIS31.SYS", "ndis31.bin")
                .replace(r"$SYSDIR\drivers", r"$EXEDIR\drivers")
                .replace("${IsNT}", '$LevelSystem == "NT4"'))
    # Read scratch fixture values in the actual preflight decision tree.
    # The 0117 transaction harness exercises production hashing and records.
    functions = source.split("!macro Ndis620Functions prefix\n", 1)[1]
    program += ("Var Ndis620Folder\nVar Ndis620File\n"
                + function(functions, "${prefix}Ndis620Path")
                .replace("${prefix}", "").replace("${IsWinNT4}", '$LevelSystem == "NT4"')
                .replace(r"$SYSDIR\drivers", r"$EXEDIR\drivers")
                + function(functions, "${prefix}Ndis620Absent").replace("${prefix}", ""))
    program += r"""
Function Ndis620Identity
  Push $0
  Call Ndis620Absent
  ${If} $R1 == 1
    StrCpy $R1 ""
  ${Else}
    StrCpy $R1 "?"
    ClearErrors
    FileOpen $0 "$R0" r
    ${IfNot} ${Errors}
      FileRead $0 $R1
      FileClose $0
      ${If} $R1 == "kit layer"
        StrCpy $R1 "9:7DA962E71CD300401775553B5401BA336B73653BA291684A0B9211B4F52E7B89"
      ${Else}
        StrCpy $R1 "foreign"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  Pop $0
  ClearErrors
FunctionEnd
"""
    for name in ("Ndis620CharIn", "Ndis620IdForm"):
        program += function(functions, "${prefix}" + name).replace("${prefix}", "")
    program += function(source, "Ndis620PreflightPaths")
    early = re.sub(r'ReadReg(?:Str|DWORD) (\$\w+) HKLM (.*)', r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', early)
    program += early.replace("${IsWinNT4}", '$LevelSystem == "NT4"').replace(
        "${IsWin2000}", '$LevelSystem == "WIN2000"')
    start = source.index("!macro ReadInstalledLevel")
    program += source[start:source.index("!macroend\n", start) + len("!macroend\n")]
    read = function(source, "ReadMaintenance")
    read = re.sub(r'ReadReg(?:Str|DWORD) \$0 HKLM "System\\CurrentControlSet\\Services\\\$Ndis51Service\\Parameters" (".*")',
                  lambda match: r'ReadINIStr $0 "$EXEDIR\ndis51.ini" "$Ndis51Service" ' + match[1], read)
    read = re.sub(r'ReadReg(?:Str|DWORD) (\$\w+) HKLM (.*)',
                  r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', read)
    read = read.replace(r"$WINDIR\WINWDM", r"$EXEDIR\kit").replace(r"$SYSDIR\drivers", r"$EXEDIR\drivers")
    read = read.replace(r"$WINDIR\SYSTEM.INI", r"$EXEDIR\SYSTEM.INI")
    save = function(source, "SaveMaintenanceLevels")
    save = re.sub(r'ReadReg(?:Str|DWORD) (\$\w+) HKLM (.*)',
                  r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', save)
    save = re.sub(r'^([ \t]*)DetailPrint "Kept the (WDM|NDIS) reporting settings.*$',
                  r'\1FileWrite $R2 "|kept-\2"', save, flags=re.M)
    save = re.sub(r'^(\s*)(?:WriteINIStr|WriteRegDWORD|WriteRegStr|DeleteINIStr|DeleteRegValue) .*$',
                  r'\1FileWrite $R2 "|wrote-level"', save, flags=re.M)
    for is_win, system in (("IsWinNT4", "NT4"), ("IsWin2000", "WIN2000")):
        probe = "${"+is_win+"}"
        condition = f'$LevelSystem == "{system}"'
        read = read.replace(probe, condition)
        save = save.replace(probe, condition)
    program += re.search(r"^!define KIT_DISPLAY_NAME .+$", source, re.M)[0] + "\n"
    # The record's flush is taken for done here; the NDIS 6.20 cases run
    # the production macro with its flush failing.
    program += "!macro Ndis620FlushRecord\n!macroend\n"
    # The Windows 95 NdisMaxLevel ownership test SaveMaintenanceLevels uses.
    program += re.search(r"^!macro NdisLevelOwns .*?^!macroend\n", source, re.M | re.S)[0]
    receipt = re.search(r"^!define DESKTOP_RECEIPT .+$", source, re.M)[0]
    program += receipt + "\n"
    program += ("Var ReceiptWdmMax\nVar ReceiptNdisMax\n"
                "!macro FlushSetupPath path failure\n!macroend\n"
                "!macro FlushSetupKey key failure\n!macroend\n")
    for name in ("ReadDesktopReceipt", "WriteDesktopReceipt", "AppendDesktopReceipt",
                 "RestoreDesktopReceiptMarks"):
        receipt_function = function(source, name)
        receipt_function = re.sub(r'ReadRegStr (\$\w+) HKLM (.*)',
                                  r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', receipt_function)
        receipt_function = re.sub(r'WriteRegStr HKLM (.*)',
                                  r'WriteINIStr "$EXEDIR\\record.ini" \1', receipt_function)
        receipt_function = receipt_function.replace(r"$WINDIR\SYSTEM.INI", r"$EXEDIR\SYSTEM.INI")
        if re.search(r'(?m)^[ \t]*(?:\w*Reg\w+|System::Call)\b', receipt_function):
            raise RuntimeError(f"DESKTOP {name} contains an unstubbed system operation")
        program += receipt_function
    program += read + save

    # The same destination gate and ARP writes used by Setup, with scratch
    # files standing in for the Windows directory and registry.
    destination = function(source, "CheckInstallDestination")
    destination = destination.replace(r'$WINDIR\WINWDM', r'$EXEDIR\kit')
    destination = destination.replace('$DESKTOP\\', '$EXEDIR\\')
    destination = destination.replace("${IsNT}", '$LevelSystem == "NT4"')
    destination = destination.replace('"${KITKEY}"', '"base"').replace('"${VXD}"', '"vxd"')
    destination = re.sub(r'ReadReg(?:Str|DWORD) (\$\w+) HKLM (.*)',
                         r'ReadINIStr \1 "$EXEDIR\\record.ini" \2', destination)
    if re.search(r'(?m)^[ \t]*(?:\w*Reg\w+|System::Call)\b', destination):
        raise RuntimeError("DESKTOP recovery destination contains an unstubbed system operation")
    program += destination
    program += 'Function CheckLegacySetup\n  StrCpy $0 0\nFunctionEnd\n'
    # Keep shortcut cleanup inside the harness's scratch directory.
    menu_cleanup = source.split("!macro RemoveDesktopStartMenu\n", 1)[1].split("!macroend", 1)[0]
    program += "!macro RemoveDesktopStartMenu\n" + menu_cleanup.replace('$SMPROGRAMS\\', '$EXEDIR\\')
    program += "!macroend\n"
    program += recovery_program(base)
    program += 'Function MaintenanceFailed\n  SetErrorLevel 2\n  Quit\nFunctionEnd\n'
    finish = function(source, "FinishNativeAddon")
    # Model registry deletion with a scratch file. The production command
    # must be removed entirely so the harness never touches the real key.
    delete = '!insertmacro RemoveKitRecords'
    if finish.count(delete) != 1:
        raise RuntimeError("Missing DESKTOP registration rollback")
    finish = re.sub(r'(?m)^  ReadRegStr (\$\w+) HKLM "\$\{ARP\}".*$', r'  StrCpy \1 ""', finish)
    program += finish.replace(delete, r'Delete "$EXEDIR\registration"').replace(
        'SetOutPath "$WINDIR"', 'SetOutPath "$EXEDIR"').replace(' /REBOOTOK', '')
    return program + PAGE_PROBE + "!insertmacro LevelFunctions\n"


def wdm120_write_failure_cases(scratch, environment, makensis, source):
    # Start with the Windows 2000 files and mark already placed. Use the
    # production write and cleanup paths with the registry in scratch INIs.
    section = source.split('Section /o "Report WDM 1.20 (approximate)" SecWdm120\n', 1)[1]
    placed = section.split('    w2k_placed:\n  ${EndIf}\n', 1)[1].split("SectionEnd", 1)[0]
    program = r"""
!include "LogicLib.nsh"
Name "WDM 1.20 write failure test"
OutFile "wdm120-write-failure.exe"
RequestExecutionLevel user
SilentInstall silent
!define W120BUSY "mark could not be removed"
Var NativeAddonInstalled
Var Wdm120ApproxBefore
Var Wdm120Held
Var Wdm120Moved
Var Wdm120Placed
Var TestFailure
Var Approximate
Section
  StrCpy $INSTDIR "$EXEDIR"
  StrCpy $Approximate 1
  StrCpy $Wdm120Placed 2
  StrCpy $Wdm120Moved 4
  StrCpy $Wdm120Held 1
  ReadINIStr $TestFailure "$EXEDIR\wdm120-write.ini" "test" "fail"
  Call SaveApproximate
SectionEnd
Function RemoveUsbdScratch
FunctionEnd
Function Remove98Supplement
  SetErrors
FunctionEnd
; The four stubs' WDM 6.00 claims (setup_wks600.nsh), in the scratch record:
; none is seeded, so each deletion finds the value absent, as DeleteKitValue
; accepts.
!macro Wdm2000DropClaims failure
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120.SYS"
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120L.SYS"
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120U.SYS"
  DeleteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm600WKW120A.SYS"
!macroend
Function SaveApproximate
""" + placed + "FunctionEnd\n"
    for name in ("Wdm120Cleanup", "Wdm120Remove", "Wdm120DropMark"):
        program += function(source, name)
    program = program.replace('$SYSDIR', '$EXEDIR')
    program = program.replace(
        r'ReadRegDWORD $Wdm120ApproxBefore HKLM "${N51REPORTKEY}" "WdmApproximate"',
        r'ReadINIStr $Wdm120ApproxBefore "$EXEDIR\wdm120-system.ini" "report" "WdmApproximate"')
    # The first write of the level is the 98 family's ($Wdm120Placed 1).
    program = program.replace(r'WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate',
                              'Abort "Unexpected 98-family path"', 1)
    for key, ini, section, fail in (("N51REPORTKEY", "system", "report", "system"),
                                    ("ARP", "kit", "kit", "kit")):
        write = rf'WriteINIStr "$EXEDIR\wdm120-{ini}.ini" "{section}" "WdmApproximate"'
        program = program.replace(f'WriteRegDWORD HKLM "${{{key}}}" "WdmApproximate" $Approximate',
                                  f'${{If}} $TestFailure == "{fail}"\n'
                                  + ('  ${OrIf} $TestFailure == "kit-and-restore"\n' if fail == "kit" else '')
                                  +
                                  f'  SetErrors\n${{Else}}\n  {write} "$Approximate"\n${{EndIf}}')
        program = program.replace(f'DeleteRegValue HKLM "${{{key}}}" "WdmApproximate"',
                                  write.replace("WriteINIStr", "DeleteINIStr"))
    program = program.replace(
        r'WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore',
        r'WriteINIStr "$EXEDIR\wdm120-system.ini" "report" "WdmApproximate" "$Wdm120ApproxBefore"')
    restore = r'WriteINIStr "$EXEDIR\wdm120-system.ini" "report" "WdmApproximate" "$Wdm120ApproxBefore"'
    program = program.replace(restore, '${If} $TestFailure == "kit-and-restore"\n'
                              '  SetErrors\n${Else}\n  ' + restore + '\n${EndIf}')
    # The harness seeds at most one SYSTEM value.
    program = program.replace(r'DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"',
                              r'DeleteINISec "$EXEDIR\wdm120-system.ini" "report"')
    program = re.sub(r'DeleteRegValue HKLM "\$\{ARP\}" ("Wdm120(?:Supplement|Moved)")',
                     r'DeleteINIStr "$EXEDIR\\wdm120-kit.ini" "kit" \1', program)
    program = program.replace(r'WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" $Wdm120Moved',
                              r'WriteINIStr "$EXEDIR\wdm120-kit.ini" "kit" "Wdm120Moved" "$Wdm120Moved"')
    program = program.replace(r'DeleteRegKey HKLM "${W120MARK}"', r'Delete "$EXEDIR\wdm120.mark"')
    messages = []

    def capture_message(match):
        name = f"TestMessage{len(messages)}"
        messages.append(f"Function {name}\n"
                        r'  FileOpen $9 "$EXEDIR\wdm120-message.txt" a' "\n"
                        "  FileSeek $9 0 END\n"
                        rf'  FileWrite $9 {match[2][:-1]}$\r$\n"' "\n"
                        "  FileClose $9\nFunctionEnd\n")
        return match[1] + "Call " + name

    program = re.sub(r'(?m)^([ \t]*)MessageBox \S+ (".*") /SD IDOK$',
                     capture_message, program) + "".join(messages)
    if re.search(r'(?m)^[ \t]*(?:\w+ HKLM|System::Call|ExecWait|MessageBox)', program):
        raise RuntimeError("WDM 1.20 failure test still contains a live registry, process or message command")
    (scratch / "wdm120-write-failure.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "wdm120-write-failure.nsi"], cwd=scratch, env=environment, check=True)

    drivers = scratch / "drivers"
    drivers.mkdir(exist_ok=True)
    files = [drivers / f"WKW120{suffix}.SYS" for suffix in ("", "L", "U", "A")]
    system = scratch / "wdm120-system.ini"
    kit = scratch / "wdm120-kit.ini"
    mark = scratch / "wdm120.mark"
    message = scratch / "wdm120-message.txt"
    cases = (("system", "2"), ("kit", "0"), ("kit", None), ("kit-and-restore", "2"))
    for fail, previous in cases:
        (scratch / "wdm120-write.ini").write_text(f"[test]\nfail={fail}\n", encoding="ascii")
        system.write_text(f"[report]\nWdmApproximate={previous}\n" if previous is not None else "",
                          encoding="ascii")
        kit.write_text("[kit]\nWdm120Supplement=2\nWdm120Moved=4\nWdmApproximate=2\n", encoding="ascii")
        for path in [*files, mark]:
            path.touch()
        message.unlink(missing_ok=True)
        run = subprocess.run([str(scratch / "wdm120-write-failure.exe"), "/S"],
                             cwd=scratch, env=environment, timeout=15)
        actual = (run.returncode, any(path.exists() for path in [*files, mark]),
                  kit.read_text(encoding="ascii").strip().splitlines(),
                  system.read_text(encoding="ascii").strip().splitlines() if system.exists() else [],
                  message.read_text(encoding="ascii").splitlines() if message.exists() else [])
        remaining = "1" if fail == "kit-and-restore" else previous
        messages_expected = ["The approximate WDM choice could not be saved."]
        if fail == "kit-and-restore":
            messages_expected.insert(0, "Setup could not restore the previous SYSTEM WdmApproximate setting. The new value may still be set.")
        expected = (2, False, ["[kit]", "WdmApproximate=2"],
                    ["[report]", f"WdmApproximate={remaining}"] if remaining is not None else [],
                    messages_expected)
        if actual != expected:
            raise RuntimeError(f"WDM 1.20 {fail} write failure with SYSTEM={previous}: {actual}")
    print(f"DESKTOP Setup Windows 2000 WDM choice: {len(cases)} write failure cases passed")


def wdm_choice_cases(scratch, environment, makensis):
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    preamble = PROGRAM[:PROGRAM.index("!define MUI_PAGE_CUSTOMFUNCTION_PRE")]
    preamble = preamble.replace("!define WITH_NDIS\n!define WITH_WPA\n", "")
    preamble = preamble.replace("@REPORT_MACROS@\n", "")
    preamble = preamble.replace('OutFile "plan.exe"', 'OutFile "wdm-choice.exe"')
    preamble += ("!macro Ndis620ReadValue kind var key name unreadable\n"
                 "  Goto ${unreadable}\n!macroend\n"
                 "Function AppendDesktopReceipt\n  ClearErrors\nFunctionEnd\n")
    preamble += re.search(r"^!define DESKTOP_RECEIPT .+$", source, re.M)[0] + "\n"
    variables = re.findall(r"^Var (?:Wdm(?:95|120)\w+|UsbdScratch|UsbdReserved)$", source, re.M)
    variables = [line for line in variables if line not in preamble]
    variables += ['!define W120VXD "vxd"', '!define W120MARK "mark"',
                  '!define W120BUSY "mark could not be removed"']
    macros = re.findall(r"^!macro (?:RestoreWdm95Setting|MatchWdm95Ceiling|RemoveKitRecords|RemoveKitDisplay)(?: |\n).*?^!macroend\n",
                        source, re.M | re.S)
    base = source.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]
    new_settings = base[base.index('      ${If} $Wdm95MaxBefore'):]
    new_settings = new_settings[:new_settings.index('    ${EndIf}\n    ${If} $LevelSystem')]
    cleanup = function(source, "Wdm120Remove") + function(source, "Wdm120DropMark")
    cleanup += function(source, "${prefix}Remove98Supplement").replace("${prefix}", "")
    # Model registry operations and leave the production removal flow intact.
    cleanup = re.sub(r'(?m)^  System::Call .*RegOpenKeyExA.*W120VXD.*$',
                     lambda _: r'  ReadINIStr $2 "$EXEDIR\test.ini" "test" "open"', cleanup)
    cleanup = re.sub(r'(?m)^  System::Call .*RegQueryValueExA.*$',
                     lambda _: r'  ReadINIStr $2 "$EXEDIR\test.ini" "test" "query"', cleanup)
    cleanup = re.sub(r'(?m)^  System::Call .*RegOpenKeyExA.*ARP.*$',
                     '  StrCpy $2 0', cleanup)
    cleanup = re.sub(r'(?m)^  System::Call .*RegDeleteValueA.*$',
                     lambda _: r'''  DeleteINIStr "$EXEDIR\record.ini" "kit" "WdmApproximate"
  StrCpy $2 0''', cleanup)
    cleanup = re.sub(r"(?m)^  System::Call .*RegCloseKey.*\n", "", cleanup)
    cleanup = cleanup.replace(r'ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"',
                              r'''ReadINIStr $0 "$EXEDIR\test.ini" "test" "static"
  ${If} $0 == ""
    SetErrors
  ${EndIf}''')
    cleanup = cleanup.replace(r'DeleteRegValue HKLM "${W120VXD}" "StaticVxD"', r'''ReadINIStr $1 "$EXEDIR\test.ini" "test" "unregister"
  ${If} $1 == "blocked"
    SetErrors
  ${Else}
    DeleteINIStr "$EXEDIR\test.ini" "test" "static"
    ClearErrors
  ${EndIf}''').replace(r'DeleteRegKey /ifempty HKLM "${W120VXD}"', "ClearErrors")
    cleanup = cleanup.replace(r'Delete "$SYSDIR\WKW120\WKW120.VXD"', r'''ReadINIStr $1 "$EXEDIR\test.ini" "test" "file"
  StrCmp $1 "blocked" +2
  Delete "$SYSDIR\WKW120\WKW120.VXD"''')
    cleanup = cleanup.replace(r'DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"', r'''ReadINIStr $0 "$EXEDIR\test.ini" "test" "record"
  ${If} $0 == "blocked"
    SetErrors
  ${Else}
    ClearErrors
    DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"
  ${EndIf}''')
    program = "\n".join(variables) + "\n" + preamble + "".join(macros) + r'''
Section "-WDM choice"
  ReadINIStr $LevelSystem "$EXEDIR\test.ini" "test" "system"
  ReadINIStr $0 "$EXEDIR\test.ini" "test" "action"
  ${If} $0 == "uninstall"
    Call RemoveWdm95Ceiling
    IfErrors 0 +2
      Call MaintenanceFailed
    !insertmacro RemoveKitRecords
    Return
  ${EndIf}
  !insertmacro LoadLevelPolicy
  StrCpy $Wdm9x 1
  StrCpy $Target $DefaultWdm
  ReadINIStr $Maintenance "$EXEDIR\test.ini" "test" "maintenance"
  ReadINIStr $InstalledWdm120 "$EXEDIR\record.ini" "kit" "Wdm120Supplement"
  ReadINIStr $CurrentWdm "$EXEDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ReadINIStr $CurrentApproximate "$EXEDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
  StrCmp $CurrentWdm "" 0 +2
    StrCpy $CurrentWdm $DefaultWdm
  StrCpy $Target $CurrentWdm
  Call ReadLevelSwitches
  Call ApplyWdmRequest
  Call ResolveLevels
  StrCmp $WdmValue "" 0 +3
    StrCpy $0 "Requested Windows 95 WDM level is unavailable"
    Call InvalidLevels
  Call CheckWdm95Choice
  ${If} $NativeWdm != ""
    StrCpy $INSTDIR "$EXEDIR"
    Call RemoveDeselectedComponents
  ${ElseIf} $Maintenance == 1
    Call SaveMaintenanceLevels
  ${Else}
''' + new_settings + r'''
    ReadINIStr $0 "$EXEDIR\test.ini" "test" "fail"
    StrCmp $0 "later" rollback
  ${EndIf}
  Return
  rollback:
    Call RestoreWdm95Choice
    Call MaintenanceFailed
SectionEnd
Section /o "WDM supplement" SecWdm120
SectionEnd
Var KmdfResult
Var KmdfRemoveRequested
Var KmdfAvail
Var InstalledWdm600
Var KmdfOwnRecord
Var KmdfRequested
; The 98 SE and Me own KMDF record (record 0146).
Var Kmdf98Record
!define KMDF_RESTART "Restart Windows to finish removing the KMDF Setup files."
Section /o "KMDF" SecKmdf
SectionEnd
Function KmdfRemove
FunctionEnd
Function KmdfUpdateLevel600
FunctionEnd
Section /o "NDIS" SecNdis
SectionEnd
Section /o "WPA" SecWpa
SectionEnd

Function MaintenanceFailed
  SetErrorLevel 2
  Quit
FunctionEnd

Function RefreshNdisAvailability
FunctionEnd
Function ApplyLevelComponents
FunctionEnd
'''
    for name in ("CheckWdm95Choice", "ReadWdm95Ceiling", "RestoreWdm95Choice",
                 "SaveMaintenanceLevels", "RemoveDeselectedComponents", "RemoveUsbdScratch", "AppendSetupLog"):
        program += function(source, name)
    program += function(source, "un.RemoveWdm95Ceiling").replace("un.", "")
    # The Windows 2000 claims (setup_wks600.nsh) are dropped only on the 2000
    # route, which this 98 fixture never takes; check_nsis pins their place.
    program += "!macro Wdm2000DropClaims failure\n!macroend\n"
    # No adapter is adopted in this fixture: the 98 SE and Me adoption scan
    # (ndis51_cases runs it) finds none.
    program += "Function CheckNdis9xRemoval\nFunctionEnd\n"
    # The WDM 6.00, Windows 2000 claim and own KMDF routes of the removal are
    # run by their own fixtures; here each stub fails, so that a case that
    # reached one would show.
    for name in ("Wdm600Take", "Wdm600Remove", "Wdm2000CheckClaims", "KmdfMaintainOwn",
                 "KmdfMaintenanceResult", "KmdfRemove"):
        if f"Function {name}\n" not in program:
            program += f"Function {name}\n  SetErrors\n  Call MaintenanceFailed\nFunctionEnd\n"
    program += cleanup
    program = program.replace(r'$WINDIR\SYSTEM.INI', r'$EXEDIR\SYSTEM.INI').replace('$SYSDIR', '$EXEDIR')
    program = re.sub(r'(?m)^(\s*)ReadReg(?:DWORD|Str) (\$\w+) HKLM "\$\{ARP\}" (.*)$',
                     r'\1ReadINIStr \2 "$EXEDIR\\record.ini" "kit" \3', program)
    program = re.sub(r'(?m)^(\s*)WriteReg(?:DWORD|Str) HKLM "\$\{ARP\}" ("[^"]+") ("[^"]*"|\S+)$',
                     lambda m: m[1] + r'WriteINIStr "$EXEDIR\record.ini" "kit" ' + m[2] +
                     ' "' + m[3].strip('"') + '"', program)
    program = re.sub(r'(?m)^(\s*)DeleteRegValue HKLM "\$\{ARP\}" (.*)$',
                     r'\1DeleteINIStr "$EXEDIR\\record.ini" "kit" \2', program)
    program = program.replace(r'WriteReg${kind} HKLM "${ARP}" "${record}" ${saved}',
                              r'WriteINIStr "$EXEDIR\record.ini" "kit" "${record}" "${saved}"')
    program = program.replace(r'ReadReg${kind} $0 HKLM "${ARP}" "${record}"',
                              r'ReadINIStr $0 "$EXEDIR\record.ini" "kit" "${record}"')
    marker = r'WriteINIStr "$EXEDIR\record.ini" "kit" "WdmMaxLevelValue" "$Target"'
    program = program.replace(marker, marker + r'''
        ReadINIStr $0 "$EXEDIR\test.ini" "test" "fail"
        ${If} $0 == "max-record"
          SetErrors
        ${Else}
          ClearErrors
        ${EndIf}''')
    program = program.replace(r'$TEMP\WINWDM-Setup.log', r'$EXEDIR\ceiling.log')
    # Stub the live Windows 2000 mark and HOSTCTL calls. The tested 98
    # path still uses the production cleanup flow and must skip SYSTEM.
    program = re.sub(r'(?m)^([ \t]*)ExecWait .*$', r'\1SetErrors', program)
    program = re.sub(r'(?m)^([ \t]*)DeleteRegKey HKLM "\$\{W120MARK\}"$', r'\1ClearErrors', program)
    program = re.sub(r'(?m)^([ \t]*)System::Call .*RegOpenKeyExA.*N51REPORTKEY.*$',
                     r'\1Call MaintenanceFailed', program)
    program = re.sub(r"(?m)^          System::Call 'advapi32::Reg(?:DeleteValueA|CloseKey)\(i r3.*\n",
                     "", program)
    program = re.sub(r'(?m)^([ \t]*)DeleteRegKey /ifempty HKLM "\$\{N51REPORTKEY\}"$',
                     r'\1Call MaintenanceFailed', program)
    program = re.sub(r'(?m)^([ \t]*)ReadRegStr \$0 HKLM "\$\{HOSTKEY\}".*$', r'\1StrCpy $0 ""', program)
    program = re.sub(r'(?m)^([ \t]*)WriteRegDWORD HKLM "\$\{HOSTKEY\}".*$', r'\1SetErrors', program)
    program = re.sub(r'(?m)^([ \t]*)DeleteRegValue HKLM "\$\{HOSTKEY\}".*$', r'\1ClearErrors', program)
    program = program.replace(r'DeleteRegKey /ifempty HKLM "${ARP}"', "ClearErrors")
    program = program.replace(r'DeleteINIStr "$EXEDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"', r'''ReadINIStr $0 "$EXEDIR\test.ini" "test" "fail"
  ${If} $0 == "max-delete"
    SetErrors
  ${Else}
    ClearErrors
    DeleteINIStr "$EXEDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ${EndIf}''')
    if re.search(r'(?m)^[ \t]*(?:\w+ HKLM|System::Call|ExecWait)', program):
        raise RuntimeError("WDM choice test still contains a live registry or process command")
    program += "Function PreflightWindows7\nFunctionEnd\nFunction ProbePage\nFunctionEnd\n!insertmacro LevelFunctions\n"
    variants = (
        ("wdm-choice.exe", None, None),
        ("wdm-decline.exe", '/SD IDYES IDYES keep_ceiling', '/SD IDNO IDYES keep_ceiling'),
        ("wdm-unowned.exe", "StrCmpS $0 $1 0 done", "StrCmpS $0 $0 0 done"),
        ("wdm-no-retry.exe", '"Wdm120Supplement" "3"', '"Wdm120Supplement" "1"'),
        ("wdm-whole-key.exe", r'DeleteINIStr "$EXEDIR\record.ini" "kit" "HostService"',
         r'Delete "$EXEDIR\record.ini"'),
    )
    for name, old, new in variants:
        variant = program.replace('OutFile "wdm-choice.exe"', f'OutFile "{name}"')
        if old is not None:
            if variant.count(old) != 1:
                raise RuntimeError(f"Cannot apply altered Setup case {name}")
            variant = variant.replace(old, new)
        (scratch / "wdm-choice.nsi").write_text(variant, encoding="ascii")
        build = subprocess.run([makensis, "/V2", "wdm-choice.nsi"], cwd=scratch,
                               env=environment, capture_output=True, text=True)
        if build.returncode:
            raise RuntimeError(build.stdout + build.stderr)

    ini = scratch / "SYSTEM.INI"
    registry = scratch / "record.ini"
    config = scratch / "test.ini"
    log = scratch / "ceiling.log"
    cases = (
        ("1.20", "", "", "", False, "/WDM=6.00", "", 0, ("1.20", "2", "", "2"), True),
        ("0X00000120", "", "", "", False, "/WDM=6.00", "", 0, ("0X00000120", "2", "", "2"), True),
        ("0x1.20", "", "", "", False, "/WDM=6.00", "", 0, ("0x1.20", "2", "", "2"), False),
        ("1.20", "", "", "", False, "/WDM=6.00", "decline", 2, ("1.20", "", "", ""), False),
        ("1.20", "1", "", "1", True, "/WDM=6.00", "", 0, ("1.20", "2", "", "2"), True),
        ("1.20", "1", "1.20", "1", True, "/WDM=6.00", "max-record", 2, ("1.20", "1", "1.20", "1"), False),
        ("", "", "0", "0", False, "/WDM=6.00", "later", 2, ("", "", "0", "0"), False),
        ("1.20", "1", "1.20", "1", True, "/WDM=1.10", "", 2, ("1.20", "1", "1.20", "1"), False),
        ("1.20", "1", "1.20", "1", True, "/WDM=1.10 /WDM120", "", 0, ("1.10", "1", "1.10", "1"), False),
        ("", "", "", "", False, "/WDM=1.20", "", 0, ("1.20", "1", "1.20", "1"), False),
        ("", "2", "", "", False, "/WDM=1.20", "", 2, ("", "2", "", ""), False),
        ("6.00", "2", "6.00", "2", True, "/WDM=1.00", "", 0, ("1.00", "", "1.00", ""), False),
        ("1.05", "1", "1.20", "1", True, "/WDM=6.00", "", 0, ("1.05", "2", "1.20", "2"), True),
        ("6.00", "", "", "", True, "", "", 0, ("6.00", "", "", ""), False),
        ("6.00", "1", "", "1", True, "", "", 0, ("6.00", "1", "", "1"), False),
    )
    def field(path, name):
        return next((line.split("=", 1)[1] for line in path.read_text(encoding="ascii").splitlines()
                     if line.startswith(name + "=")), "")

    for cap, option, cap_mark, opt_mark, maintenance, switch, fault, status, expected, notice in cases:
        cap_line = f"WdmMaxLevel={cap}\n" if cap else ""
        ini.write_text(f"[WINWDM]\n{cap_line}WdmApproximate={option}\n", encoding="ascii")
        registry.write_text(f"[kit]\nWdmMaxLevelValue={cap_mark}\nWdmApproximate={opt_mark}\n", encoding="ascii")
        config.write_text(f"[test]\nsystem=WIN95\nmaintenance={int(maintenance)}\nfail={fault}\n", encoding="ascii")
        log.unlink(missing_ok=True)
        executable = "wdm-decline.exe" if fault == "decline" else "wdm-choice.exe"
        run = subprocess.run([str(scratch / executable), "/S", *switch.split()],
                             cwd=scratch, env=environment, timeout=15)
        actual = (field(ini, "WdmMaxLevel"), field(ini, "WdmApproximate"),
                  field(registry, "WdmMaxLevelValue"), field(registry, "WdmApproximate"))
        logged = log.read_text(encoding="ascii") if log.is_file() else ""
        expected_log = (f"Kept SYSTEM.INI WdmMaxLevel={cap}. The selected WDM 6.00 takes effect "
                        "only up to that ceiling.\n") if notice else ""
        if (run.returncode, actual, logged) != (status, expected, expected_log):
            raise RuntimeError(f"WIN95 {cap!r} {switch} {fault!r}: {run.returncode}, {actual}, {logged!r}")
    print(f"DESKTOP Setup Windows 95 choice and rollback: {len(cases)} runtime cases passed")

    for executable, cap, marker in (("wdm-unowned.exe", "1.05", "1.20"),
                                    ("wdm-whole-key.exe", "1.20", "1.20")):
        ini.write_text(f"[WINWDM]\nWdmMaxLevel={cap}\n", encoding="ascii")
        registry.write_text(f"[kit]\nWdmMaxLevelValue={marker}\nKmdfFiles=drivers\n", encoding="ascii")
        config.write_text("[test]\naction=uninstall\n", encoding="ascii")
        subprocess.run([str(scratch / executable), "/S"], cwd=scratch, env=environment,
                       timeout=15, check=True)
        if executable == "wdm-unowned.exe" and field(ini, "WdmMaxLevel"):
            raise RuntimeError("The altered uninstaller kept the user-edited ceiling")
        if executable == "wdm-whole-key.exe" and registry.exists() and field(registry, "KmdfFiles"):
            raise RuntimeError("The altered uninstaller preserved the shared ownership marker")

    for cap, marker, failure, expected in (
        ("1.20", "1.20", "", (0, "", "")),
        ("1.05", "1.20", "", (0, "1.05", "")),
        ("1.20", "", "", (0, "1.20", "")),
        ("1.20", "1.20", "max-delete", (2, "1.20", "1.20")),
    ):
        ini.write_text(f"[WINWDM]\nWdmMaxLevel={cap}\n", encoding="ascii")
        registry.write_text(f"[kit]\nWdmMaxLevelValue={marker}\nWdmMaxLevelWritten=1\n"
                            "KmdfFiles=drivers\nUnrelated=keep\n", encoding="ascii")
        config.write_text(f"[test]\naction=uninstall\nfail={failure}\n", encoding="ascii")
        run = subprocess.run([str(scratch / "wdm-choice.exe"), "/S"],
                             cwd=scratch, env=environment, timeout=15)
        actual = (run.returncode, field(ini, "WdmMaxLevel"), field(registry, "WdmMaxLevelValue"))
        if actual != expected or field(registry, "KmdfFiles") != "drivers" or field(registry, "Unrelated") != "keep":
            raise RuntimeError(f"WIN95 uninstall {cap} {marker} {failure}: {actual}")
    print("DESKTOP Setup uninstall ceiling and shared-key ownership: 4 runtime cases passed")

    folder = scratch / "WKW120"
    registration = str(folder / "WKW120.VXD")
    cases98 = (
        ("foreign.vxd", 0, 0, "", "", "", (2, True, "1", "2")),
        ("", 0, 5, "", "", "", (2, True, "1", "2")),
        ("", 0, 2, "", "", "", (0, False, "", "")),
        ("", 2, 0, "", "", "", (0, False, "", "")),
        (registration, 0, 0, "blocked", "", "", (2, True, "3", "")),
        (registration, 0, 0, "", "blocked", "", (2, True, "3", "")),
        (registration, 0, 0, "", "", "blocked", (2, False, "3", "")),
        (registration, 0, 0, "", "", "", (0, False, "", "")),
    )
    folder.mkdir(exist_ok=True)
    (folder / "WKW120.VXD").write_bytes(b"probe")
    ini.write_text("[WINWDM]\n", encoding="ascii")
    registry.write_text("[kit]\nWdm120Supplement=1\nWdmApproximate=2\n", encoding="ascii")
    config.write_text(f"[test]\nsystem=WIN98SE\nmaintenance=1\nstatic={registration}\nfile=blocked\n",
                      encoding="ascii")
    run = subprocess.run([str(scratch / "wdm-no-retry.exe"), "/S", "/WDM=1.00"],
                         cwd=scratch, env=environment, timeout=15)
    if run.returncode != 2 or field(registry, "Wdm120Supplement") != "1":
        raise RuntimeError("The altered remover retained the pending removal state")

    for static, open_key, query, unregister, blocked_file, blocked_record, expected in cases98:
        folder.mkdir(exist_ok=True)
        vxd = folder / "WKW120.VXD"
        vxd.write_bytes(b"probe")
        unrelated = folder / "leftover"
        unrelated.touch()
        ini.write_text("[WINWDM]\n", encoding="ascii")
        registry.write_text("[kit]\nWdm120Supplement=1\nWdmApproximate=2\n", encoding="ascii")
        config.write_text(f"[test]\nsystem=WIN98SE\nmaintenance=1\nstatic={static}\nopen={open_key}\n"
                          f"query={query}\nunregister={unregister}\nfile={blocked_file}\n"
                          f"record={blocked_record}\n", encoding="ascii")
        args = [str(scratch / "wdm-choice.exe"), "/S", "/WDM=1.00"]
        run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
        actual = (run.returncode, vxd.exists(), field(registry, "Wdm120Supplement"),
                  field(registry, "WdmApproximate"))
        if actual != expected or not unrelated.exists():
            raise RuntimeError(f"WIN98SE cleanup {static} {query} {blocked_file} {blocked_record}: {actual}")
        if expected[2] == "3":
            remaining = registration if unregister else ""
            config.write_text(f"[test]\nsystem=WIN98SE\nmaintenance=1\nstatic={remaining}\nopen=2\n",
                              encoding="ascii")
            retry = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            state = (retry.returncode, vxd.exists(), field(registry, "Wdm120Supplement"),
                     field(registry, "WdmApproximate"))
            if state != (0, False, "", ""):
                raise RuntimeError(f"WIN98SE removal retry {unregister=} {blocked_file=} {blocked_record=}: {state}")
        vxd.unlink(missing_ok=True)
        unrelated.unlink()
    registry.unlink()
    print(f"DESKTOP Setup 98-family removal and retry: {len(cases98)} runtime cases passed")
    print("DESKTOP Setup altered uninstall ownership and removal state: 3 regressions caught")


def uninstall_retire_cases(scratch, environment, makensis):
    """Runs desktop.nsi's own WK_LOG_RETIRE block (the first lines of the
    uninstall section) with its three system calls answered from mock.ini:
    neither device, an open that fails otherwise, a busy device that then
    agrees, one that stays busy, and a refusal."""
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    head = "  ${IfNot} ${IsNT}\n"
    tail = "    log_retired:\n"
    if head not in uninstall or uninstall.count(tail) != 1:
        raise RuntimeError("Missing DESKTOP log retirement block")
    block = uninstall.split(head, 1)[1].split(tail, 1)[0]
    calls = {
        "System::Call 'kernel32::CreateFileA(t \"\\\\.\\WDMKIT\", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'":
            'ReadINIStr $0 "$EXEDIR\\mock.ini" open wdmkit\n    ReadINIStr $R9 "$EXEDIR\\mock.ini" open wdmkit_error\n    Push $R9',
        "System::Call 'kernel32::CreateFileA(t \"\\\\.\\WKW120\", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'":
            'ReadINIStr $0 "$EXEDIR\\mock.ini" open wkw120\n    ReadINIStr $R9 "$EXEDIR\\mock.ini" open wkw120_error\n    Push $R9',
        "System::Call 'kernel32::DeviceIoControl(i r0, i 0x83372C14, i 0, i 0, i 0, i 0, *i .r4, i 0) i .r1 ?e'":
            'Call MockRetire',
        "System::Call 'kernel32::CloseHandle(i r0)'":
            "IntOp $R7 $R7 + 1",
        "Sleep 250":
            "IntOp $R6 $R6 + 250",
        "Call un.AppendSetupLog":
            "Call MockLog",
    }
    for call, mock in calls.items():
        if call not in block:
            raise RuntimeError(f"DESKTOP log retirement lacks {call}")
        block = block.replace(call, mock)
    if len(re.findall(r'(?m)^\s*Abort\s*$', block)) != 1 or "SetErrorLevel 2" not in block:
        raise RuntimeError("DESKTOP log retirement is not one stop")
    block = re.sub(r'(?m)^\s*Abort\s*$', "    Goto retire_stopped", block)
    program = "\n".join([
        "Unicode false",
        'OutFile "retire.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Var Outcome",
        "Function MockRetire",
        "  IntOp $R8 $R8 + 1",
        '  ReadINIStr $R9 "$EXEDIR\\mock.ini" ioctl busy',
        "  IntCmp $R8 $R9 0 0 mock_answer",
        "  StrCpy $1 0",
        "  Push 170",
        "  Return",
        "  mock_answer:",
        '  ReadINIStr $R9 "$EXEDIR\\mock.ini" ioctl error',
        "  StrCmp $R9 0 0 +4",
        "  StrCpy $1 1",
        "  Push 0",
        "  Return",
        "  StrCpy $1 0",
        "  Push $R9",
        "FunctionEnd",
        "Function MockLog",
        "  Exch $0",
        "  StrCpy $R5 $0",
        "  Pop $0",
        "FunctionEnd",
        "Section",
        "  StrCpy $R5 \"\"",
        "  StrCpy $R6 0",
        "  StrCpy $R7 0",
        "  StrCpy $R8 0",
        block.rstrip("\n"),
        "    log_retired:",
        '  StrCpy $Outcome "go"',
        "  Goto retire_done",
        "  retire_stopped:",
        '  StrCpy $Outcome "stop"',
        "  retire_done:",
        '  FileOpen $9 "$EXEDIR\\retire.txt" w',
        '  FileWrite $9 "$Outcome $R8 $R6 $R7|$R5"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "retire.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "retire.nsi"], cwd=scratch, env=environment, check=True)
    # open: handle or -1 and its error; ioctl: busy answers, then error (0 agrees).
    # result: outcome, ioctl calls, ms slept, handles closed, then the line
    # each stop appends to the setup log.
    logged = "|Uninstall refused: the driver's log could not be stopped (WK_LOG_RETIRE, error %s)"
    cases = (
        ("neither device", ("-1", "2", "-1", "2"), ("0", "0"), "go 0 0 0|"),
        ("WDMKIT path not found, WKW120 not found", ("-1", "3", "-1", "2"), ("0", "0"), "go 0 0 0|"),
        ("an open that fails otherwise", ("-1", "5", "-1", "2"), ("0", "0"), "stop 0 0 0" + logged % 5),
        ("WKW120 open fails otherwise", ("-1", "2", "-1", "5"), ("0", "0"), "stop 0 0 0" + logged % 5),
        ("WDMKIT agrees", ("7", "0", "-1", "2"), ("0", "0"), "go 1 0 1|"),
        ("WKW120 busy three times, then agrees", ("-1", "2", "7", "0"), ("3", "0"), "go 4 750 1|"),
        ("busy for good", ("7", "0", "-1", "2"), ("1000", "0"), "stop 41 10000 1" + logged % 170),
        ("a refusal", ("7", "0", "-1", "2"), ("0", "1"), "stop 1 0 1" + logged % 1),
    )
    for name, opens, ioctl, expected in cases:
        (scratch / "mock.ini").write_text(
            "[open]\nwdmkit=%s\nwdmkit_error=%s\nwkw120=%s\nwkw120_error=%s\n"
            "[ioctl]\nbusy=%s\nerror=%s\n" % (*opens, *ioctl), encoding="ascii")
        result = scratch / "retire.txt"
        result.unlink(missing_ok=True)
        subprocess.run([str(scratch / "retire.exe")], cwd=scratch, env=environment, timeout=30)
        got = result.read_text(encoding="ascii") if result.is_file() else None
        if got != expected:
            raise RuntimeError(f"DESKTOP log retirement, {name}: got {got!r}, expected {expected!r}")
    print(f"DESKTOP uninstall log retirement: {len(cases)} compiled cases passed")


def nsi_text_block(source, start, end):
    """The text from START (included) to END (excluded), each found once."""
    if source.count(start) != 1:
        raise RuntimeError(f"DESKTOP block start {start!r} found {source.count(start)} times")
    tail = start + source.split(start, 1)[1]
    if end not in tail:
        raise RuntimeError(f"DESKTOP block {start!r} lacks {end!r}")
    return tail.split(end, 1)[0]


def mock_calls(block, calls, what):
    for call, mock in calls.items():
        if call not in block:
            raise RuntimeError(f"{what} lacks {call}")
        block = block.replace(call, mock)
    return block


MOCK_LOG = [
    "Function MockLog",
    "  Exch $0",
    '  FileOpen $9 "$EXEDIR\\log.txt" a',
    "  FileSeek $9 0 END",
    '  FileWrite $9 "$0$\\r$\\n"',
    "  FileClose $9",
    "  Pop $0",
    "FunctionEnd",
]


def run_mock_cases(scratch, environment, name, cases, result_name):
    """Runs NAME.exe once per case with mock.ini written from the case's
    sections; returns nothing, raising on the first wrong result or log."""
    for label, ini, expected, log in cases:
        (scratch / "mock.ini").write_text(
            "".join("[%s]\n%s" % (section, "".join("%s=%s\n" % kv for kv in values.items()))
                    for section, values in ini.items()), encoding="ascii")
        result = scratch / result_name
        result.unlink(missing_ok=True)
        (scratch / "log.txt").unlink(missing_ok=True)
        subprocess.run([str(scratch / (name + ".exe"))], cwd=scratch, env=environment, timeout=30)
        got = result.read_text(encoding="ascii") if result.is_file() else None
        if got != expected:
            raise RuntimeError(f"{name}, {label}: got {got!r}, expected {expected!r}")
        written = (scratch / "log.txt").read_text(encoding="ascii") if (scratch / "log.txt").is_file() else ""
        if (log is None and written) or (log is not None and log not in written):
            raise RuntimeError(f"{name}, {label}: log {written!r}, expected {log!r}")


def ndis9x_scan_cases(scratch, environment, makensis):
    """Runs desktop.nsi's own 9x removal scan (CheckNdis9xRemoval, Setup's
    copy, its macros included) with each registry and mutex call answered
    from mock.ini: it passes with no pending key or an empty one and clean
    Net instances, and refuses, logging the reason, on each condition."""
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    marker = nsi_text_block(source, "!macro RefuseNdis9xMarker name\n", "!macroend\n")
    binding = nsi_text_block(source, "!macro RefuseNdis6Binding prefix name\n", "!macroend\n")
    scan = nsi_text_block(source, "!macro CheckNdis9xRemoval prefix\n", "!macroend\n")
    mock = '"$EXEDIR\\mock.ini"'
    marker = mock_calls(marker, {
        "System::Call 'advapi32::RegQueryValueExA(i r4, t \"${name}\", i 0, i 0, i 0, i 0) i .r0'":
            f"ReadINIStr $0 {mock} $3 ${{name}}\n  StrCmp $0 \"\" 0 +2\n  StrCpy $0 2",
    }, "RefuseNdis9xMarker")
    binding = mock_calls(binding, {
        "System::Call 'advapi32::RegQueryValueExA(i r4, t \"${name}\", i 0, i 0, t .r7, *i ${NSIS_MAX_STRLEN}) i .r0'":
            f"ReadINIStr $7 {mock} $3 ${{name}}.data\n  ReadINIStr $0 {mock} $3 ${{name}}\n"
            "  StrCmp $0 \"\" 0 +2\n  StrCpy $0 2",
    }, "RefuseNdis6Binding")
    scan = mock_calls(scan, {
        "System::Call 'kernel32::CreateMutexA(i 0, i 0, t \"WINWDM-NDIS51-Transaction\") i .r6'":
            f"ReadINIStr $6 {mock} mutex create",
        "System::Call 'kernel32::WaitForSingleObject(i r6, i 60000) i .r7'":
            f"ReadINIStr $7 {mock} mutex wait",
        "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"Software\\WINWDM\\Ndis6Pending\", i 0, i 1, *i .r1) i .r0'":
            f"ReadINIStr $0 {mock} pending open",
        "System::Call 'advapi32::RegQueryInfoKeyA(i r1, i 0, i 0, i 0, *i .r2, i 0, i 0, *i .r4, i 0, i 0, i 0, i 0) i .r0'":
            f"ReadINIStr $0 {mock} pending info\n  ReadINIStr $2 {mock} pending subkeys\n"
            f"  ReadINIStr $4 {mock} pending values",
        "EnumRegValue $3 HKLM \"Software\\WINWDM\\Ndis6Pending\" 0":
            f"ReadINIStr $3 {mock} pending name",
        "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${NETCLASS}\", i 0, i 0x20019, *i .r1) i .r0'":
            f"ReadINIStr $0 {mock} net open",
        "System::Call 'advapi32::RegEnumKeyA(i r1, i r2, t .r3, i ${NSIS_MAX_STRLEN}) i .r0'":
            f"ReadINIStr $3 {mock} enum $2\n    ReadINIStr $0 {mock} enum r$2",
        "System::Call 'advapi32::RegOpenKeyExA(i r1, t r3, i 0, i 1, *i .r4) i .r0'":
            f"ReadINIStr $0 {mock} instance $3",
        "System::Call 'advapi32::RegCloseKey(i r1)'": "Nop",
        "System::Call 'advapi32::RegCloseKey(i r4)'": "Nop",
        "Call ${prefix}AppendSetupLog": "Call MockLog",
    }, "CheckNdis9xRemoval")
    if scan.count("    SetErrorLevel 2\n    Abort\n") != 1:
        raise RuntimeError("DESKTOP 9x removal scan is not one stop")
    scan = scan.replace("    SetErrorLevel 2\n    Abort\n", '    StrCpy $Outcome "stop"\n    Return\n')
    program = "\n".join([
        "Unicode false",
        'OutFile "scan9x.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        '!include "LogicLib.nsh"',
        '!include "FileFunc.nsh"',
        '!include "WordFunc.nsh"',
        '!define NETCLASS "System\\CurrentControlSet\\Services\\Class\\Net"',
        "Var Outcome",
        "Var Ndis9xRemovalMutex",
        "Var Ndis9xRefusal",
        *MOCK_LOG,
        marker + "!macroend", binding + "!macroend", scan + "!macroend",
        '!insertmacro CheckNdis9xRemoval ""',
        "Section",
        '  StrCpy $Outcome "go"',
        "  Call CheckNdis9xRemoval",
        '  FileOpen $9 "$EXEDIR\\scan9x.txt" w',
        '  FileWrite $9 "$Outcome|$Ndis9xRefusal|$3"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "scan9x.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "scan9x.nsi"], cwd=scratch, env=environment, check=True)

    def ini(**changes):
        base = {"mutex": {"create": "1", "wait": "0"},
                "pending": {"open": "2", "info": "0", "subkeys": "0", "values": "0", "name": ""},
                "net": {"open": "0"},
                "enum": {"0": "0003", "r0": "0", "1": "", "r1": "259"},
                "instance": {"0003": "0"},
                "0003": {"DeviceVxDs.data": "vendor.sys", "DeviceVxDs": "0"}}
        for key, value in changes.items():
            section, _, name = key.partition("__")
            base.setdefault(section, {})[name] = value
        return base

    refused = "Setup could not confirm that NDIS removal is safe: "
    cases = [
        ("no pending key, no Net class", ini(net__open="2"), None, None),
        ("an empty pending key, a clean instance", ini(pending__open="0"), None, None),
        ("an abandoned mutex", ini(mutex__wait="128"), None, None),
        ("the mutex not created", ini(mutex__create="0"),
         "stop|the NDIS transaction mutex could not be created|(unknown)",
         refused + "the NDIS transaction mutex could not be created"),
        ("the mutex held for 60 s", ini(mutex__wait="258"),
         "stop|another HOSTCTL adoption or release held the NDIS transaction mutex for 60 seconds, or the wait for it failed|(unknown)",
         refused + "another HOSTCTL adoption or release held"),
        ("the pending key unreadable", ini(pending__open="5"),
         "stop|HKLM\\Software\\WINWDM\\Ndis6Pending could not be read, or holds a subkey|(unknown)",
         refused + "HKLM\\Software\\WINWDM\\Ndis6Pending could not be read"),
        ("a pending subkey", ini(pending__open="0", pending__subkeys="1"),
         "stop|HKLM\\Software\\WINWDM\\Ndis6Pending could not be read, or holds a subkey|(unknown)", refused),
        ("a pending value", ini(pending__open="0", pending__values="1", pending__name="0007"),
         "stop|Net instance 0007 has a pending removal under HKLM\\Software\\WINWDM\\Ndis6Pending|0007",
         refused + "Net instance 0007 has a pending removal"),
        ("the Net class unreadable", ini(net__open="5"),
         "stop|the Net class key could not be read|(unknown)", refused + "the Net class key could not be read"),
        ("an instance not enumerated", ini(enum__r0="5", enum__0=""),
         "stop|a Net class instance could not be read|(unknown)", refused + "a Net class instance could not be read"),
        ("an instance not opened", ini(instance__0003="5"),
         "stop|a Net class instance could not be read|0003", refused + "a Net class instance could not be read"),
        ("NTMPDriver names the private stub", ini(**{"0003__NTMPDriver": "0", "0003__NTMPDriver.data": "WK6R0003.SYS"}),
         "stop|the value NTMPDriver of Net instance 0003 names the route B stub WK6R0003.SYS|0003",
         refused + "the value NTMPDriver of Net instance 0003 names the route B stub WK6R0003.SYS"),
        ("DeviceVxDs lists the template", ini(**{"0003__DeviceVxDs.data": "ndis.vxd, C:\\WINDOWS\\SYSTEM\\WKN51\\WKN6R.SYS "}),
         "stop|the value DeviceVxDs of Net instance 0003 names the route B stub WKN6R.SYS|0003",
         refused + "names the route B stub WKN6R.SYS"),
        ("NTMPDriver unreadable", ini(**{"0003__NTMPDriver": "5"}),
         "stop|the value NTMPDriver of Net instance 0003 could not be read|0003",
         refused + "the value NTMPDriver of Net instance 0003 could not be read"),
        ("a long DeviceVxDs", ini(**{"0003__DeviceVxDs": "234"}), None, None),
    ]
    for name in ("WkNdis51Image", "WkNdis6Image", "WkNdis6Companion", "WkNdis6Cleanup",
                 "WkNdis6Intent", "WkNdis6OriginalDriver", "WkNdis6OriginalVxDs"):
        for code in ("0", "5"):
            reason = f"Net instance 0003 has the value {name}, or it could not be read"
            cases.append((f"{name} result {code}", ini(**{"0003__" + name: code}),
                          f"stop|{reason}|0003", refused + reason))
    # None: a pass, with nothing logged (a pass leaves the last reason set).
    checked = []
    for label, values, expected, log in cases:
        if expected is None:
            (scratch / "mock.ini").write_text(
                "".join("[%s]\n%s" % (s, "".join("%s=%s\n" % kv for kv in v.items())) for s, v in values.items()),
                encoding="ascii")
            result = scratch / "scan9x.txt"
            result.unlink(missing_ok=True)
            (scratch / "log.txt").unlink(missing_ok=True)
            subprocess.run([str(scratch / "scan9x.exe")], cwd=scratch, env=environment, timeout=30)
            got = result.read_text(encoding="ascii") if result.is_file() else ""
            if not got.startswith("go|") or (scratch / "log.txt").is_file():
                raise RuntimeError(f"DESKTOP 9x removal scan, {label}: got {got!r}, expected a pass")
        else:
            checked.append((label, values, expected, log))
    run_mock_cases(scratch, environment, "scan9x", checked, "scan9x.txt")
    print(f"DESKTOP 9x removal scan: {len(cases)} compiled cases passed")


def uninstall_wpa_refusal_cases(scratch, environment, makensis):
    """Runs the uninstaller's own WPA step and un.WpaRefusalReason with the
    child's exit answered from mock.ini: exit 0 goes on; exit 2 keeps the
    kit, shows and logs the reason the child appended in this run only."""
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    head = '  IfFileExists "$INSTDIR\\WPA\\UNINST.EXE" 0 wpa_removed\n'
    block = nsi_text_block(uninstall, head, "  wpa_removed:\n")[len(head):]
    reason = nsi_text_block(source, "Function un.WpaRefusalReason\n", "FunctionEnd\n")
    mock = '"$EXEDIR\\mock.ini"'
    block = mock_calls(block, {
        "ExecWait '\"$INSTDIR\\WPA\\UNINST.EXE\" /S _?=$INSTDIR\\WPA' $0": "Call MockChild",
        "ExecWait '\"$INSTDIR\\WPA\\UNINST.EXE\" /S /KITMAINT _?=$INSTDIR\\WPA' $0": "Call MockChild",
        "Call un.WpaRefusalReason": "Call WpaRefusalReason",
        "Call un.AppendSetupLog": "Call MockLog",
        "$TEMP\\WINWDM-SETUP.LOG": "$EXEDIR\\setup.log",
    }, "the uninstaller's WPA step")
    if block.count("      SetErrorLevel 2\n      Abort\n") != 1:
        raise RuntimeError("DESKTOP uninstall WPA step is not one stop")
    block = block.replace("      SetErrorLevel 2\n      Abort\n", '      StrCpy $Outcome "stop"\n      Goto wpa_out\n')
    reason = mock_calls(reason, {
        "Function un.WpaRefusalReason": "Function WpaRefusalReason",
        "$TEMP\\WINWDM-SETUP.LOG": "$EXEDIR\\setup.log",
    }, "un.WpaRefusalReason")
    program = "\n".join([
        "Unicode false",
        '!include "WinVer.nsh"',
        'OutFile "wparef.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Var Outcome",
        *MOCK_LOG,
        "Function MockChild",
        f"  ReadINIStr $0 {mock} child line",
        '  StrCmp $0 "" child_exit',
        '  FileOpen $9 "$EXEDIR\\setup.log" a',
        "  FileSeek $9 0 END",
        '  FileWrite $9 "$0$\\r$\\n"',
        "  FileClose $9",
        "  child_exit:",
        f"  ReadINIStr $0 {mock} child exit",
        "FunctionEnd",
        reason + "FunctionEnd",
        "Section",
        '  StrCpy $6 ""',
        block.rstrip("\n"),
        "  wpa_removed:",
        '  StrCpy $Outcome "go"',
        "  wpa_out:",
        '  FileOpen $9 "$EXEDIR\\wparef.txt" w',
        '  FileWrite $9 "$Outcome|$6"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "wparef.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "wparef.nsi"], cwd=scratch, env=environment, check=True)
    door = ("WPA supplicant removal refused: The protocol WINWDM WPA supplicant protocol is still installed "
            "(Enum\\Network\\WKNWPA\\0000). Remove it in Control Panel, Network, restart Windows, then "
            "remove the supplicant again.")
    shown = door.split(": ", 1)[1]
    stale = "WPA supplicant removal refused: an earlier run's reason"
    cases = (
        ("the child removed the supplicant", {"child": {"exit": "0", "line": ""}}, "go|", None, ""),
        ("the child refused, with its reason", {"child": {"exit": "2", "line": door}},
         "stop|" + shown, "Uninstall refused: the supplicant could not be removed (exit 2). " + shown, stale),
        ("the child refused, no reason this run", {"child": {"exit": "2", "line": ""}},
         "stop|See WINWDM-SETUP.LOG in the temporary folder.",
         "Uninstall refused: the supplicant could not be removed (exit 2). See WINWDM-SETUP.LOG", stale),
    )
    for label, values, expected, log, before in cases:
        (scratch / "setup.log").write_text(before + "\r\n" if before else "", encoding="ascii", newline="")
        run_mock_cases(scratch, environment, "wparef", [(label, values, expected, log)], "wparef.txt")
    print(f"DESKTOP uninstall WPA refusal: {len(cases)} compiled cases passed")


def wpa_door9x_cases(scratch, environment, makensis):
    """Runs wpasetup.nsi's own 98-family door check (un.onInit's branch and
    un.Door9xRegistered) with the file and the registry answered from
    mock.ini: no file or a file no protocol names passes (the second marked
    for deletion); a protocol still installed refuses with a logged reason."""
    source = (INSTALLER / "wpasetup.nsi").read_text(encoding="ascii")
    init = source.split("Function un.onInit\n", 1)[1].split("\nFunctionEnd", 1)[0]
    branch = nsi_text_block(init, '    IfFileExists "$SYSDIR\\WKNWPA.VXD" 0 door_clear\n', "  ${EndIf}\n")
    stops = nsi_text_block(init, "  door_installed_9x:\n", "  door_clear:")
    registered = nsi_text_block(source, "Function un.Door9xRegistered\n", "FunctionEnd\n")
    mock = '"$EXEDIR\\mock.ini"'
    branch = mock_calls(branch, {
        "$SYSDIR\\WKNWPA.VXD": "$EXEDIR\\WKNWPA.VXD",
        "Call un.Door9xRegistered": "Call Door9xRegistered",
    }, "the 98-family door branch")
    stops = mock_calls(stops, {"Call un.WpaSetupLog": "Call MockLog"}, "the door refusal")
    if stops.count("    SetErrorLevel 2\n    Abort\n") != 1:
        raise RuntimeError("wpasetup door refusal is not one stop")
    stops = stops.replace("    SetErrorLevel 2\n    Abort\n", '    StrCpy $Outcome "stop"\n    Goto door_out\n')
    registered = mock_calls(registered, {
        "Function un.Door9xRegistered": "Function Door9xRegistered",
        'EnumRegKey $R5 HKLM "Enum\\Network\\WKNWPA" 0': f"ReadINIStr $R5 {mock} enum 0",
        'EnumRegKey $R5 HKLM "System\\CurrentControlSet\\Services\\Class\\NetTrans" $R6':
            f"ReadINIStr $R5 {mock} nettrans $R6",
        'ReadRegStr $R7 HKLM "System\\CurrentControlSet\\Services\\Class\\NetTrans\\$R5" "DeviceVxDs"':
            f"ReadINIStr $R7 {mock} vxds $R5",
    }, "un.Door9xRegistered")
    program = "\n".join([
        "Unicode false",
        'OutFile "door9x.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Var Outcome",
        "Var Door9xKey",
        "Var Door9xLeft",
        *MOCK_LOG,
        registered + "FunctionEnd",
        "Section",
        '  StrCpy $Door9xLeft ""',
        "  ${If} 1 == 1",
        branch.rstrip("\n"),
        "  ${EndIf}",
        "  Goto door_clear",
        stops.rstrip("\n"),
        "  door_clear:",
        '  StrCpy $Outcome "go"',
        "  door_out:",
        '  FileOpen $9 "$EXEDIR\\door9x.txt" w',
        '  FileWrite $9 "$Outcome|$Door9xKey|$Door9xLeft"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    program = program.replace("SilentInstall silent", 'SilentInstall silent\n!include "LogicLib.nsh"', 1)
    (scratch / "door9x.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "door9x.nsi"], cwd=scratch, env=environment, check=True)
    vxd = scratch / "WKNWPA.VXD"
    nettrans = {"0": "0000", "1": "0001", "2": ""}
    cases = (
        ("no VxD", False, {"enum": {"0": ""}, "nettrans": nettrans, "vxds": {"0000": "vtdi.386", "0001": "wknwpa.vxd"}},
         "go||", None),
        ("a VxD the removed protocol left", True,
         {"enum": {"0": ""}, "nettrans": nettrans, "vxds": {"0000": "vtdi.386", "0001": "nwlink.vxd"}},
         "go||1", None),
        ("a protocol instance in Enum", True,
         {"enum": {"0": "0000"}, "nettrans": nettrans, "vxds": {"0000": "vtdi.386", "0001": "nwlink.vxd"}},
         "stop|Enum\\Network\\WKNWPA\\0000|",
         "WPA supplicant removal refused: The protocol WINWDM WPA supplicant protocol is still installed "
         "(Enum\\Network\\WKNWPA\\0000)."),
        ("a NetTrans key naming the VxD", True,
         {"enum": {"0": ""}, "nettrans": nettrans, "vxds": {"0000": "vtdi.386", "0001": "WKNWPA.VXD"}},
         "stop|Services\\Class\\NetTrans\\0001|",
         "WPA supplicant removal refused: The protocol WINWDM WPA supplicant protocol is still installed "
         "(Services\\Class\\NetTrans\\0001)."),
    )
    for label, present, values, expected, log in cases:
        if present:
            vxd.write_bytes(b"MZ")
        else:
            vxd.unlink(missing_ok=True)
        run_mock_cases(scratch, environment, "door9x", [(label, values, expected, log)], "door9x.txt")
    vxd.unlink(missing_ok=True)
    print(f"WPA Setup 98-family door removal check: {len(cases)} compiled cases passed")


def uninstall_key_cases(scratch, environment, makensis):
    """Runs desktop.nsi's own kit-key check (the lines after the kit key's
    DeleteRegKey up to arp_gone) with a missing key, a key that is still
    there, and an open that fails otherwise: only not found (2) or path not
    found (3) may reach the log deletes."""
    import winreg
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    head = '    DeleteRegKey HKLM "${ARP}"\n'
    if uninstall.count(head) != 1 or uninstall.count("    arp_gone:\n") != 1:
        raise RuntimeError("Missing or ambiguous DESKTOP kit-key check")
    branch = uninstall.split(head, 1)[1].split("    arp_gone:\n", 1)[0]
    probe = "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i 0x20019, *i .r3) i .r2'"
    if branch.count(probe) != 1 or len(re.findall(r'(?m)^\s*Abort "', branch)) != 1:
        raise RuntimeError("DESKTOP kit-key check is not one probe and one stop")
    branch = branch.replace(probe, probe.replace("i 0x80000002", "i r7").replace('t "${ARP}"', "t r6"))
    branch = re.sub(r'(?m)^\s*Abort "[^"]*"$', "    Goto key_kept", branch)
    program = "\n".join([
        "Unicode false",
        'OutFile "keyprobe.exe"',
        "RequestExecutionLevel user",
        "SilentInstall silent",
        "Section",
        '  FileOpen $9 "$EXEDIR\\keyroot.txt" r',
        "  FileRead $9 $7",
        "  FileClose $9",
        '  FileOpen $9 "$EXEDIR\\keyname.txt" r',
        "  FileRead $9 $6",
        "  FileClose $9",
        branch.rstrip("\n"),
        "  arp_gone:",
        '  StrCpy $8 "gone"',
        "  Goto key_done",
        "  key_kept:",
        '  StrCpy $8 "kept"',
        "  key_done:",
        '  FileOpen $9 "$EXEDIR\\keyresult.txt" w',
        '  FileWrite $9 "$8 $2"',
        "  FileClose $9",
        "SectionEnd",
        ""])
    (scratch / "keyprobe.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "keyprobe.nsi"], cwd=scratch, env=environment, check=True)
    # A key of this run's own, so concurrent or earlier runs cannot collide.
    base = "Software\\RdcWinwdmKeyProbe-%d-%s" % (os.getpid(), os.urandom(4).hex())
    cases = (
        ("missing", "0x80000001", base + "\\Missing", "gone 2"),
        ("surviving empty key", "0x80000001", base + "\\Empty", "kept 0"),
        ("open failure (invalid handle)", "0", base + "\\Empty", "kept 6"),
    )
    winreg.CreateKey(winreg.HKEY_CURRENT_USER, base + "\\Empty").Close()
    try:
        for name, root, key, expected in cases:
            (scratch / "keyroot.txt").write_text(root, encoding="ascii")
            (scratch / "keyname.txt").write_text(key, encoding="ascii")
            result = scratch / "keyresult.txt"
            result.unlink(missing_ok=True)
            subprocess.run([str(scratch / "keyprobe.exe")], cwd=scratch, env=environment, timeout=15)
            got = result.read_text(encoding="ascii") if result.is_file() else None
            if got != expected:
                raise RuntimeError(f"DESKTOP kit-key check, {name}: got {got!r}, expected {expected!r}")
    finally:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, base + "\\Empty")
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, base)
    print(f"DESKTOP uninstall kit-key check: {len(cases)} compiled cases passed")

NDIS51_STUBS = r'''
!macro Ndis51TestTrace event
  Push $R6
  FileOpen $R6 "$EXEDIR\ndis51.trace" a
  FileSeek $R6 0 END
  FileWrite $R6 '${event}$\r$\n'
  FileClose $R6
  Pop $R6
!macroend

!macro Ndis51TestQuery value
  ReadINIStr $3 "$EXEDIR\ndis51.ini" "query_errors" "${value}"
  ${If} $3 == ""
    ReadINIStr $3 "$EXEDIR\ndis51.ini" "present" "${value}"
    ${If} $3 == "1"
      StrCpy $3 0
    ${Else}
      StrCpy $3 2
    ${EndIf}
  ${EndIf}
!macroend

!macro Ndis51TestExec helper arguments result
  !insertmacro Ndis51TestTrace '${arguments}'
  ReadINIStr ${result} "$EXEDIR\ndis51.ini" "results" "transact"
  ${If} '${arguments}' == 'ndis51 transact uninstall'
  ${OrIf} '${arguments}' == 'ndis51 transact scan'
    ${IfNot} ${FileExists} "${helper}"
      StrCpy ${result} "missing"
    ${ElseIf} '${arguments}' == 'ndis51 transact scan'
    ${AndIf} "${helper}" == "$INSTDIR\HOST\HOSTCTL.EXE"
      ; The installed helper predates transact scan.
      StrCpy ${result} 2
    ${EndIf}
  ${EndIf}
  ClearErrors
  ${If} ${result} == "missing"
    SetErrors
  ${ElseIf} ${result} == ""
    StrCpy ${result} 0
  ${EndIf}
!macroend
'''


NDIS51_REMOVAL_STUBS = r'''
!macro RemoveOwnedFile path
  ${If} "${path}" == "$SYSDIR\drivers\WKN51.SYS"
    ReadINIStr $R7 "$EXEDIR\ndis51.ini" "kit" "interleave"
    ${If} $R7 == 1
      ; HOSTCTL refuses adoption while the removal object exists.
      ${If} $Ndis51RemovalMutex == 0
        !insertmacro Ndis51TestTrace "concurrent adoption started"
      ${Else}
        !insertmacro Ndis51TestTrace "concurrent adoption refused"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  !insertmacro Ndis51TestTrace 'delete ${path}'
!macroend
Function MaintenanceFailed
  Abort
FunctionEnd
Function NdisCleanup
FunctionEnd
Function CheckNdis9xRemoval
  Abort "Unexpected Win9x removal in the Windows 2000 NDIS fixture."
FunctionEnd
Var NativeNdis
!macro ClearNdis51Report failure
!macroend
!macro DeleteKitValue key value failure
  DeleteINIStr "$EXEDIR\ndis51.ini" "kit" "${value}"
!macroend
'''


def ndis51_stub(text):
    text = re.sub(r"""(?m)^([ \t]*)ExecWait '"([^"]+\\HOSTCTL\.EXE)" (ndis51 [^']+)' (\$\w+)$""",
                  r"""\1!insertmacro Ndis51TestExec "\2" '\3' \4""", text)
    text = text.replace(SCAN_FILE, r'''ReadINIStr $1 "$EXEDIR\ndis51.ini" "kit" "extract_error"
    ${If} $1 == 1
      CreateDirectory "$PLUGINSDIR\HOSTCTL.EXE"
    ${EndIf}
    ClearErrors
    File /oname=$PLUGINSDIR\HOSTCTL.EXE "scan-helper.bin"''')
    text = re.sub(r'(?m)^([ \t]*)ReadReg(?:Str|DWORD) (\$\w+) HKLM "\$\{ARP\}" ("Ndis51\w*")$',
                  r'\1ReadINIStr \2 "$EXEDIR\\ndis51.ini" "kit" \3', text)
    text = re.sub(r'(?m)^([ \t]*)DeleteRegValue HKLM "\$\{ARP\}" ("Ndis51\w*")$',
                  r'\1DeleteINIStr "$EXEDIR\\ndis51.ini" "kit" \2', text)
    text = text.replace(MUTEX_CALL, r'!insertmacro Ndis51TestTrace "removal mutex"'
                        + '\n    ' + r'ReadINIStr $9 "$EXEDIR\ndis51.ini" "kit" "mutex"')
    text = re.sub(r"(?im)^([ \t]*)System::Call[^\n]*CloseHandle[^\n]*"
                  r"(?:\$Ndis51RemovalMutex|\$9\b|\br9\b)[^\n]*$",
                  r'\1!insertmacro Ndis51TestTrace "close removal mutex"'
                  "\n" + r'\1StrCpy $Ndis51RemovalMutex 0', text)
    return re.sub(r'(?m)^([ \t]*)MessageBox \S+ (".*") /SD IDOK$',
                  r'\1WriteINIStr "$EXEDIR\\ndis51.outcome" "outcome" "message" \2', text)


def ndis51_state_macros(source):
    return "".join(re.findall(r"^!macro Ndis51(?:QueryEmpty|CheckState) [^\n]*\n.*?^!macroend\n",
                              source, re.M | re.S))


def ndis51_registry_cases(scratch, environment, makensis, source):
    import winreg

    # Use a private test key while retaining the production System calls.
    key = rf"Software\WINWDM-Policy-{scratch.name}"
    header = r"""Unicode false
Name "NDIS 5.1 registry test"
OutFile "ndis51-registry.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
"""
    header += f'!define ARP "{key}"\n'
    state = ndis51_state_macros(source).replace("0x80000002", "0x80000001")
    cases = r"""
!insertmacro Ndis51CheckState ""
!macro ExpectState expected case
  Call Ndis51CheckState
  StrCmp $2 ${expected} +3
    SetErrorLevel ${case}
    Abort
!macroend
Section
  !insertmacro ExpectState 0 11
  WriteRegStr HKCU "${ARP}" "Ndis51Service" ""
  !insertmacro ExpectState 1 12
  DeleteRegValue HKCU "${ARP}" "Ndis51Service"
  WriteRegDWORD HKCU "${ARP}" "Ndis51" 0
  !insertmacro ExpectState 1 13
  DeleteRegValue HKCU "${ARP}" "Ndis51"
  WriteRegStr HKCU "${ARP}" "Ndis51PendingOp" ""
  !insertmacro ExpectState 1 14
  DeleteRegValue HKCU "${ARP}" "Ndis51PendingOp"
  ; Write a REG_SZ whose stored byte count is zero.
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000001, t "${ARP}", i 0, i 3, *i .r1) i .r3'
  StrCmp $3 0 +3
    SetErrorLevel 21
    Abort
  System::Call 'advapi32::RegSetValueExW(i r1, w "Ndis51PendingCopy", i 0, i 1, w "", i 0) i .r3'
  StrCmp $3 0 +3
    SetErrorLevel 22
    Abort
  System::Call 'advapi32::RegQueryValueExW(i r1, w "Ndis51PendingCopy", i 0, *i .r4, i 0, *i .r7) i .r3'
  System::Call 'advapi32::RegCloseKey(i r1)'
  ${If} $3 != 0
  ${OrIf} $4 != 1
  ${OrIf} $7 != 0
    SetErrorLevel 23
    Abort
  ${EndIf}
  !insertmacro ExpectState 1 15
  DeleteRegValue HKCU "${ARP}" "Ndis51PendingCopy"
  WriteRegDWORD HKCU "${ARP}" "Ndis51K" 0x80000000
  !insertmacro ExpectState 1 16
  DeleteRegValue HKCU "${ARP}" "Ndis51K"
  WriteRegStr HKCU "${ARP}" "Ndis51PendingCopyId" "copy-id"
  !insertmacro ExpectState 1 17
  DeleteRegValue HKCU "${ARP}" "Ndis51PendingCopyId"
  WriteRegStr HKCU "${ARP}" "Ndis51PendingPhase" "1"
  !insertmacro ExpectState 1 18
  DeleteRegValue HKCU "${ARP}" "Ndis51PendingPhase"
  WriteRegStr HKCU "${ARP}" "Ndis51K" ""
  !insertmacro ExpectState 1 19
  DeleteRegValue HKCU "${ARP}" "Ndis51K"
  !insertmacro ExpectState 0 20
  SetErrorLevel 0
SectionEnd
"""

    def run(variant, body, expected):
        (scratch / "ndis51-registry.nsi").write_text(header + variant + body, encoding="ascii")
        subprocess.run([makensis, "/V2", "ndis51-registry.nsi"], cwd=scratch,
                       env=environment, check=True)
        try:
            result = subprocess.run([str(scratch / "ndis51-registry.exe"), "/S"],
                                    cwd=scratch, env=environment, timeout=15)
            if result.returncode != expected:
                raise AssertionError(f"NDIS 5.1 registry state check returned {result.returncode}, "
                                     f"expected {expected}")
        finally:
            try:
                winreg.DeleteKey(winreg.HKEY_CURRENT_USER, key)
            except FileNotFoundError:
                pass

    run(state, cases, 0)
    # Open the existing key with KEY_SET_VALUE only to get a real query error.
    query_only = 't "${ARP}", i 0, i 1, *i .r1'
    set_only = 't "${ARP}", i 0, i 2, *i .r1'
    if state.count(query_only) != 1:
        raise AssertionError("Missing registry query access anchor")
    failed_query = cases.split("Section\n", 1)[0] + r"""
Section
  WriteRegStr HKCU "${ARP}" "Ndis51Service" "OWNER"
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000001, t "${ARP}", i 0, i 2, *i .r1) i .r3'
  StrCmp $3 0 +3
    SetErrorLevel 24
    Abort
  System::Call 'advapi32::RegQueryValueExA(i r1, t "Ndis51Service", i 0, i 0, i 0, i 0) i .r3'
  System::Call 'advapi32::RegCloseKey(i r1)'
  StrCmp $3 5 +3
    SetErrorLevel 25
    Abort
  !insertmacro ExpectState 1 26
  SetErrorLevel 0
SectionEnd
"""
    run(state.replace(query_only, set_only), failed_query, 0)
    print("DESKTOP NDIS51 registry state: 11 runtime cases passed")

    guard = "  StrCmp $3 2 0 close"
    if state.count(guard) != 1:
        raise AssertionError("Missing registry absence guard")
    for value_type, case in ((1, 12), (4, 13)):
        # Reintroduce a payload read for the selected type and accept zero data.
        accept = f"""  ${{If}} $3 == 0
    System::Call 'advapi32::RegQueryValueExA(i r1, t "${{value}}", i 0, *i .r4, *i 0 r5, *i 4 r7) i .r3'
    ${{If}} $3 == 0
    ${{AndIf}} $4 == {value_type}
    ${{AndIf}} $5 == 0
      StrCpy $3 2
    ${{EndIf}}
  ${{EndIf}}
"""
        run(state.replace(guard, accept + guard), cases, case)
        kind = "empty string" if value_type == 1 else "zero DWORD"
        print(f"DESKTOP NDIS51 registry altered copy caught: accepts {kind}")


def ndis51_program(source):
    macros = re.findall(r"^!macro Ndis51(?:Log|LogCode|Result) [^\n]*\n.*?^!macroend\n",
                        source, re.M | re.S)
    state = ndis51_state_macros(source)
    state = re.sub(r"(?m)^  System::Call 'advapi32::RegOpenKeyExA.*$", "  StrCpy $3 0", state)
    state = re.sub(r"""(?m)^  System::Call 'advapi32::RegQueryValueExA.*$""",
                   '  !insertmacro Ndis51TestQuery "${value}"', state)
    state = re.sub(r"(?m)^  System::Call 'advapi32::RegCloseKey[^\n]*\n", "", state)
    return (NDIS51_STUBS + "".join(macros) + state
            + ndis51_stub(function(source, "ConfigureNdis51Service")))


NDIS51_HEADER = r'''Unicode false
Name "NDIS 5.1 transaction test"
OutFile "ndis51-test.exe"
RequestExecutionLevel user
!include "LogicLib.nsh"
!define ARP "kit"
!define NETCLASS "unused"
!define IsNT '$R5 > 0'
!define AtLeastWin2000 '$R5 >= 5'
!define IsWinNT4 '$R4 == "NT4"'
!define IsWin2000 '$R4 == "WIN2000"'
!define IsWinXP '$R4 == "WINXP"'
!define IsWin2003 '$R4 == "WIN2003"'
!macro CheckNetworkKey key
!macroend
Var LevelSystem
Var Ndis51Installed
Var Ndis51KPlaced
Var Ndis51RemovalMutex
Var Ndis51VxdWritten
Var Ndis51Service
Var Wdm600Machine
Var Ndis51Kept
Var NdisAdoptRequested
Var NdisRouteOffered
Var NdisRequested
Var NdisValue
'''
NDIS51_SETUP = r'''
Section
  ReadINIStr $Ndis51Service "$EXEDIR\ndis51.ini" "setup" "service"
  ReadINIStr $NdisAdoptRequested "$EXEDIR\ndis51.ini" "setup" "adopt"
  ReadINIStr $NdisRouteOffered "$EXEDIR\ndis51.ini" "setup" "route"
  ReadINIStr $NdisRequested "$EXEDIR\ndis51.ini" "setup" "requested"
  ReadINIStr $NdisValue "$EXEDIR\ndis51.ini" "setup" "value"
  SetErrors
  Call ConfigureNdis51Service
  StrCpy $0 0
  IfErrors 0 +2
    StrCpy $0 1
  WriteINIStr "$EXEDIR\ndis51.outcome" "outcome" "setup" "$0|$Ndis51Kept"
SectionEnd
'''
MUTEX_CALL = r"""System::Call 'kernel32::CreateMutexA(i 0, i 0, t "Global\WINWDM-NDIS51-Removal") i .r9'"""
UNINSTALL_CALL = r"""ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact uninstall' $1"""
NDIS51_JOURNAL_VALUES = ("Ndis51Pending", "Ndis51PendingOp", "Ndis51PendingLevel",
                        "Ndis51PendingPhase", "Ndis51PendingCopy", "Ndis51PendingCopyId",
                        "Ndis51PendingPrior")
SCAN_CALL = r"""ExecWait '"$PLUGINSDIR\HOSTCTL.EXE" ndis51 transact scan' $1"""
SCAN_FILE = r'File /oname=$PLUGINSDIR\HOSTCTL.EXE "../build/HOSTCTL.EXE"'
INSTALLED_SCAN_CALL = UNINSTALL_CALL.replace("uninstall", "scan")
SETUP_BUSY = ("Another NDIS 5.1 adoption or release is in progress. "
              "Run Setup again when it has finished.")
SETUP_REFUSED = ("Setup already recorded NDIS 5.1 service OTHER. "
                 "To have Setup adopt SERVICE, remove the RDC WinWDM kit first.")
SETUP_USBD = ("Setup did not adopt SERVICE: USBD.SYS is not in System32\\Drivers. After USBD.SYS is "
              "placed there, run \"\\HOST\\HOSTCTL.EXE\" ndis51 transact adopt \"SERVICE\".")
UNINSTALL_NATIVE = ("An adopted NDIS 5.1 miniport cannot load on this Windows without the kit: released, it "
                    "would stop Windows at the next start (STOP c0000263). The kit was kept. Run "
                    "HOST\\HOSTCTL.EXE ndis51 native for its name, remove that device first (for a driver "
                    "that starts with Windows, set its service to start on demand), then remove the kit again.")
UNINSTALL_NATIVE_UNREAD = ("Whether each adopted NDIS 5.1 miniport can load on this Windows without the kit "
                           "could not be read, so the kit was kept. Run HOST\\HOSTCTL.EXE ndis51 native for "
                           "the reason, then remove the kit again.")
UNINSTALL_BUSY = ("Another NDIS 5.1 adoption or release is in progress, so the kit was kept. "
                  "Remove the kit again when it has finished.")
UNINSTALL_KEEP = ("The NDIS 5.1 miniport{} could not be released, so the kit and its "
                  "loader stubs were kept. Release it by hand, then remove the kit again.")
MISSING_HOSTCTL = ("The kit was kept because HOSTCTL.EXE is missing and Setup could not confirm that "
                   "the NDIS 5.1 recovery and ownership records are absent. "
                   "Restore HOSTCTL.EXE from this kit, then run the uninstaller again.")
REMOVAL_BLOCKED = ("NDIS was kept. A miniport is still adopted, the services could not be "
                   "read, or the NDIS 5.1 safety check failed.")
REMOVAL_UNSUPPORTED = "NDIS was kept. The NDIS 5.1 removal scan is not supported on this system."
RECOVERY_INSTRUCTIONS = ("Run HOSTCTL ndis51 transact recover. If that still reports that the "
                         "change could not be completed, leave the adapter disabled until the "
                         "service is repaired (see the NDIS notes), then ")
REMOVAL_RECOVERY = ("Setup could not finish an interrupted NDIS 5.1 change for {}, "
                    "so NDIS was kept. " + RECOVERY_INSTRUCTIONS + "run Setup again.")
SCAN_BLOCKED = ("A miniport is still adopted through the NDIS 5.1 loader stubs, or the services "
                "could not be read, so the kit and its stubs were kept. Release each adopted "
                "miniport with HOSTCTL ndis51 release SERVICE, then remove the kit again.")


def ndis_only_click_case(scratch, environment, makensis):
    """An NDIS build without WPA: the production click handler
    ChooseNdisLevel runs for a click on 5.1, then the page re-entry statement
    of TargetPage (checked to be in it) copies $NdisLevel into the page input,
    as Back and Next rebuild the page. The page input, the level and the
    explicit flag after it must be the level clicked and 1."""
    levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
    choose = function(levels, "ChooseNdisLevel")
    reentry = "  StrCpy $LevelNdisInput $NdisLevel\n"
    if reentry not in function(levels, "TargetPage"):
        raise RuntimeError("Missing DESKTOP levels page re-entry")
    program = ("Unicode false\nOutFile \"ndis-only.exe\"\nRequestExecutionLevel user\nSilentInstall silent\n"
               "!include \"LogicLib.nsh\"\n!define WITH_NDIS\n"
               "Var NdisEnabled\nVar NdisExplicit\nVar LevelNdisInput\nVar Ndis0\nVar Ndis1\nVar Ndis2\nVar NdisLevel\n"
               + choose + "Section\n"
               "  StrCpy $Ndis0 10\n  StrCpy $Ndis1 11\n  StrCpy $NdisEnabled 1\n"
               "  StrCpy $NdisLevel 5.0\n  StrCpy $LevelNdisInput $NdisLevel\n"
               "  Push $Ndis1\n  Call ChooseNdisLevel\n"
               "  ; Back, then Next: the page is built again.\n" + reentry +
               "  FileOpen $0 \"$EXEDIR\\ndis-only.txt\" w\n"
               "  FileWrite $0 \"$LevelNdisInput|$NdisLevel|$NdisExplicit\"\n  FileClose $0\nSectionEnd\n")
    (scratch / "ndis-only.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "ndis-only.nsi"], cwd=scratch, env=environment, check=True)
    subprocess.run([str(scratch / "ndis-only.exe")], cwd=scratch, env=environment, timeout=15, check=True)
    result = (scratch / "ndis-only.txt").read_text(encoding="ascii")
    if result != "5.1|5.1|1":
        raise RuntimeError(f"NDIS-only build: click, Back, Next gave {result!r}, expected '5.1|5.1|1'")
    print("DESKTOP Setup NDIS-only build: the click handler and the page re-entry keep the level clicked "
          "and its explicit flag")


def ndis_repair_cleanup_cases(scratch, environment, makensis, source):
    place = re.search(r"^!macro PlaceNdisFile .*?^!macroend\n", source, re.M | re.S)
    undo = re.search(r"^!macro UndoNdisFile .*?^!macroend\n", source, re.M | re.S)
    cleanup = function(source, "NdisCleanup")
    marker = r'  Delete "$INSTDIR\NDIS\WKN51K.TMP"' + "\n"
    stage = re.search(r'^  \$\{If\} \$NdisCompanionStage != ""\n.*?^  \$\{EndIf\}\n',
                      cleanup, re.M | re.S)
    if not place or not undo or not stage or cleanup.count(marker) != 1:
        raise RuntimeError("Missing DESKTOP NDIS companion cleanup")
    program = r"""Unicode false
OutFile "ndis-repair.exe"
RequestExecutionLevel user
SilentInstall silent
!include "LogicLib.nsh"
Var RepairInstall
Var NdisIniWritten
Var NdisStageOwned
Var NdisCompanionStage
Var NdisNtFiles
Var Ndis95Files
Var Ndis51VxdWritten
Var Ndis51Kept
Var Ndis620Started
""" + place[0] + undo[0] + function(source, "SameFiles") + "Function TestCleanup\n"
    program += stage[0] + cleanup.split(marker, 1)[1] + r"""
Section
  StrCpy $INSTDIR "$EXEDIR\ndis-repair"
  StrCpy $RepairInstall 1
  ReadINIStr $NdisNtFiles "$EXEDIR\ndis-repair.ini" "test" "nt"
  ReadINIStr $Ndis95Files "$EXEDIR\ndis-repair.ini" "test" "95"
  ClearErrors
  ReadINIStr $0 "$EXEDIR\ndis-repair.ini" "test" "place"
  ${If} $0 == "1"
    SetOutPath "$INSTDIR\NDIS"
    !insertmacro PlaceNdisFile OEMSETUP.INF "ndis-inf.bin" $NdisNtFiles 1 "$INSTDIR\NDIS" $RepairInstall
    !insertmacro PlaceNdisFile WKNDIS3.SYS "ndis3.bin" $NdisNtFiles 2 "$INSTDIR\NDIS" $RepairInstall
    WriteINIStr "$EXEDIR\ndis-repair.ini" "test" "owned" "$NdisNtFiles"
  ${EndIf}
  Call TestCleanup
  IfErrors 0 +2
    SetErrorLevel 1
  Goto done
  ndis_failed:
    Call TestCleanup
    SetErrorLevel 2
  done:
SectionEnd
"""
    (scratch / "ndis-repair.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "ndis-repair.nsi"], cwd=scratch,
                   env=environment, check=True)
    translators = scratch / "ndis-repair" / "NDIS"
    translators.mkdir(parents=True)
    for system, kept, placed, nt_mask, w95_mask in (
        ("NT4", "OEMSETUP.INF", "WKNDIS3.SYS", 2, 0),
        ("WIN95", "WKNDIS95.INF", "WKNDIS95.SYS", 0, 2),
    ):
        (translators / kept).write_bytes(b"retained translator")
        (translators / placed).write_bytes(b"new translator")
        (scratch / "ndis-repair.ini").write_text(
            f"[test]\nnt={nt_mask}\n95={w95_mask}\n", encoding="ascii")
        subprocess.run([str(scratch / "ndis-repair.exe")], cwd=scratch,
                       env=environment, timeout=15, check=True)
        if (translators / kept).read_bytes() != b"retained translator" or (translators / placed).exists():
            raise RuntimeError(f"DESKTOP {system} repair did not roll back only its own translator")
    (translators / "WKNDIS95.INF").unlink()
    ini = scratch / "ndis-repair.ini"
    inf = translators / "OEMSETUP.INF"
    adapter = translators / "WKNDIS3.SYS"
    for payload, status in (((scratch / "ndis-inf.bin").read_bytes(), 0), (b"foreign INF", 2)):
        translators.mkdir(exist_ok=True)
        inf.write_bytes(payload)
        adapter.unlink(missing_ok=True)
        ini.write_text("[test]\nnt=0\n95=0\nplace=1\n", encoding="ascii")
        run = subprocess.run([str(scratch / "ndis-repair.exe")], cwd=scratch,
                             env=environment, timeout=15)
        if (run.returncode != status or inf.read_bytes() != payload or adapter.exists()
                or set(translators.iterdir()) != {inf}
                or ("owned=2" in ini.read_text(encoding="ascii")) != (status == 0)):
            raise RuntimeError("DESKTOP repair with missing WKNDIS.SYS and a retained translator")
    print("DESKTOP NDIS translator cleanup: 4 repair cases passed")


def ndis620_cases(scratch, environment, makensis, source):
    """Design record 0117: desktop.nsi's NDIS 6.20 layer code compiled and run
    with the payload, the system folder, SYSTEM.INI and the kit's key
    redirected into the scratch folder (the key into an INI file, whose
    writes and deletions can be made to fail). The layer is placed once,
    never over a file already there, through the staged name made new; its
    size and SHA-256 are recorded as pending before the move and as placed
    only after the moved layer is checked; a recorded layer that is gone or
    was replaced by another file is not the kit's; 5.0 or 5.1 takes back
    only the layer recorded, and only after the level is saved; a failed
    save takes back the placement (the NDIS section, the add-on result
    section and .onInstFailed run as in Setup); a successful move whose
    final record write and clean-up both fail is proved the kit's by the
    next run; the uninstaller queues a layer in use on NT, keeping the
    record if the queue request fails; removing the NDIS layer resets a 6.20
    level the kit saved."""
    shutil.copyfile(INSTALLER / "setup_sha256.nsh", scratch / "setup_sha256.nsh")
    ini = r'"$EXEDIR\layer620.ini"'
    block = re.search(r"^!macro Ndis620Functions prefix\n.*?^!macroend\n", source, re.M | re.S)
    if not block:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 functions")
    block = block[0]
    # Ndis620Take's moves, checks and deletions run as they are (on NT the
    # handle-bound deletion through NTDLL's NtSetInformationFile, on this
    # host's own NT); a held file cannot be moved. On request (fail): the
    # file at the path is replaced just before its move (alterfrom), the
    # deletion is refused as NT refuses it for a loaded driver image (keep),
    # the move back fails (back).
    keep = "        System::Call 'ntdll::NtSetInformationFile(p R0, *l 0, *i 1, i 1, i 13) i .r2'\n"
    away = '  Rename "$Ndis620TakeFile" "$R7"\n'
    back = '  Rename "$R7" "$Ndis620TakeFile"\n'
    stop = (r'^[ \t]*WriteRegStr HKLM "\$\{ARP\}" "Ndis620Away" "\$R7"[ \t]*\n'
            r'^[ \t]*IfErrors take_unrecorded[ \t]*\n')
    stops = list(re.finditer(stop, block, re.M))
    if len(stops) != 1:
        raise RuntimeError("Missing or ambiguous DESKTOP NDIS 6.20 removal record write and error check")
    stop_at = stops[0].end()
    block = (block[:stop_at] + '      ReadINIStr $R1 ' + ini + ' "fail" "stopaway"\n'
             '      StrCmp $R1 "1" 0 +2\n        Quit\n' + block[stop_at:])
    # A removal stopped at its private name and that file replaced before it
    # is put back (alterback).
    restore = '  Rename "$R7" "$Ndis620File"\n  IfErrors settle_unsure settle_check\n'
    for old, new in (
        (restore, '  ReadINIStr $R1 ' + ini + ' "fail" "alterback"\n  ${If} $R1 == "1"\n'
                  '    FileOpen $R1 "$R7" w\n    FileWrite $R1 "replaced"\n    FileClose $R1\n  ${EndIf}\n'
                  '  ClearErrors\n' + restore),
        (keep, '        ReadINIStr $2 ' + ini + ' "fail" "keep"\n        ${If} $2 == "1"\n'
               '          StrCpy $2 -1073741535\n        ${Else}\n  ' + keep + '        ${EndIf}\n'),
        (away, '  ReadINIStr $R1 ' + ini + ' "fail" "alterfrom"\n  ${If} $R1 == "1"\n'
               '    FileOpen $R1 "$Ndis620TakeFile" w\n    FileWrite $R1 "replaced"\n    FileClose $R1\n'
               '  ${ElseIf} $R1 == "large"\n'
               '    FileOpen $R1 "$Ndis620TakeFile" w\n'
               "    System::Call 'kernel32::SetFilePointer(p R1, i 9437184, p 0, i 0)'\n"
               "    System::Call 'kernel32::SetEndOfFile(p R1)'\n    FileClose $R1\n"
               '  ${EndIf}\n  ClearErrors\n' + away),
        (back, '  ReadINIStr $R1 ' + ini + ' "fail" "back"\n  ClearErrors\n  ${If} $R1 == "1"\n    SetErrors\n  ${Else}\n'
               '  ' + back + '  ${EndIf}\n'),
    ):
        if block.count(old) != 1:
            raise RuntimeError(f"Missing or ambiguous DESKTOP NDIS 6.20 command: {old}")
        block = block.replace(old, new)
    apply = function(source, "Ndis620Apply")
    payload = 'File "/oname=$Ndis620Stage" "../build/WKNDIS6.SYS"'
    if apply.count(payload) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 payload")
    apply = apply.replace(payload, 'File "/oname=$Ndis620Stage" "layer620.bin"')
    # The staged copy replaced, on request, once it is written and before it
    # is read (alterstage).
    written = '  SetOverwrite lastused\n  IfErrors apply_failed\n'
    if apply.count(written) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 staged write")
    # A run stopped once its intent is recorded, before the copy is written
    # (stopfile), while it is written, its copy part-written (stoppartial),
    # and once the copy is written and checked, before it is recorded as
    # pending (stopstaged).
    intent = '  WriteRegDWORD HKLM "${ARP}" "Ndis620" 4\n  IfErrors apply_failed\n'
    pending = '  ClearErrors\n  WriteRegDWORD HKLM "${ARP}" "Ndis620" 1\n'
    if apply.count(intent) != 1 or apply.count(pending) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 intent or pending record")
    apply = apply.replace(intent, intent + '  ReadINIStr $R0 ' + ini + ' "fail" "stopfile"\n'
                          '  StrCmp $R0 "1" 0 +2\n    Quit\n  ClearErrors\n')
    apply = apply.replace(pending, '  ReadINIStr $R0 ' + ini + ' "fail" "stopstaged"\n'
                          '  StrCmp $R0 "1" 0 +2\n    Quit\n' + pending)
    apply = apply.replace(written, written + '  ReadINIStr $R1 ' + ini + ' "fail" "stoppartial"\n'
                          '  ${If} $R1 == "1"\n    FileOpen $R1 "$Ndis620Stage" w\n'
                          '    FileWrite $R1 "kit la"\n    FileClose $R1\n    Quit\n  ${EndIf}\n'
                          '  ReadINIStr $R1 ' + ini + ' "fail" "alterstage"\n'
                          '  ${If} $R1 == "1"\n    FileOpen $R1 "$Ndis620Stage" w\n'
                          '    FileWrite $R1 "substituted"\n    FileClose $R1\n  ${EndIf}\n  ClearErrors\n')
    # The moved layer changed, on request, between the move and its check.
    moved = '  Rename "$Ndis620Stage" "$Ndis620File"\n  IfErrors apply_failed\n'
    if apply.count(moved) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 move")
    apply = apply.replace(moved, moved + '  ReadINIStr $R1 ' + ini + ' "fail" "alter"\n'
                          '  ${If} $R1 == "1"\n    FileOpen $R1 "$Ndis620File" w\n'
                          '    FileWrite $R1 "changed"\n    FileClose $R1\n  ${EndIf}\n  ClearErrors\n')
    undo = function(source, "Ndis620Undo")
    # The clean-up's own record of the staged copy refused on request
    # (undorecord), as a key that takes no write.
    unrecorded = '    WriteRegStr HKLM "${ARP}" "Ndis620Id" "$Ndis620Id"\n    IfErrors undo_unrecorded\n'
    if undo.count(unrecorded) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 clean-up record write")
    undo = undo.replace(unrecorded, '    ReadINIStr $R0 ' + ini + ' "fail" "undorecord"\n    StrCmp $R0 "1" undo_unrecorded\n'
                        '    ClearErrors\n' + unrecorded)
    # The clean-up's removal of the moved layer, made to fail on request.
    erase = '    StrCpy $Ndis620TakeRecord 1\n    Call Ndis620Take\n'
    if undo.count(erase) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 clean-up removal")
    undo = undo.replace(erase, '    StrCpy $Ndis620TakeRecord 1\n    ReadINIStr $R0 ' + ini + ' "fail" "undo"\n'
                        '    ${If} $R0 == "1"\n      StrCpy $Ndis620Taken "kept"\n    ${Else}\n'
                        '      Call Ndis620Take\n    ${EndIf}\n')
    # The record's values read through the production macro, its one query
    # answering from the INI file: absent, there, or (failread) there but
    # unreadable.
    read_value = re.search(r"^!macro Ndis620ReadValue .*?^!macroend\n", source, re.M | re.S)
    if not read_value:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 record reader")
    read_value = read_value[0]
    production_reader = read_value
    for old, new in (
        ("System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${key}\", i 0, i 1, *i .r3) i .r2'",
         'StrCpy $3 "${key}"\n  StrCpy $2 0'),
        ("    System::Call 'advapi32::RegCloseKey(i r7)'\n", ""),
    ):
        if read_value.count(old) != 1:
            raise RuntimeError(f"Missing DESKTOP NDIS 6.20 record read: {old}")
        read_value = read_value.replace(old, new)
    # The record's flush through the production macro: its key opens, and
    # its flush fails on request, the flush of that number in the run
    # (flush), as a key that cannot be flushed.
    flush_record = re.search(r"^!macro Ndis620FlushRecord\n.*?^!macroend\n", source, re.M | re.S)
    if not flush_record:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 record flush")
    flush_record = flush_record[0]
    for old, new in (
        ("!ifdef KIT_FLUSH_ACCESS\n  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i ${KIT_FLUSH_ACCESS}, *i .r3) i .r2'\n!else\n",
         "!ifdef KIT_FLUSH_ACCESS\n  StrCpy $2 0\n!else\n"),
        ("  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i 3, *i .r3) i .r2'\n",
         "  StrCpy $2 0\n"),
        ("    System::Call 'advapi32::RegFlushKey(i r3) i .r2'\n", "    !insertmacro TestFlush\n"),
        ("    System::Call 'advapi32::RegCloseKey(i r3)'\n", ""),
    ):
        if flush_record.count(old) != 1:
            raise RuntimeError(f"Missing DESKTOP NDIS 6.20 record flush: {old}")
        flush_record = flush_record.replace(old, new)
    if "System::Call" in flush_record:
        raise RuntimeError("DESKTOP NDIS 6.20 harness: a call of the record flush was not modelled")
    # Keep the real file flush except for the path made to fail.
    flush_file = re.search(r"^!macro Ndis620FlushFile path\n.*?^!macroend\n", source, re.M | re.S)
    file_call = "    System::Call 'kernel32::FlushFileBuffers(p r3) i .r2'\n"
    if not flush_file or flush_file[0].count(file_call) != 1:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 payload flush")
    flush_file = flush_file[0].replace(
        file_call, '    ReadINIStr $2 ' + ini + ' "fail" "fileflush"\n'
        '    ${If} $2 == "${path}"\n      StrCpy $2 0\n    ${Else}\n'
        '      ClearErrors\n  ' + file_call + '    ${EndIf}\n')
    probe = "".join(
        "!macro Ndis620Query" + kind + " name\n"
        "  ReadINIStr $2 " + ini + " \"failread\" \"${name}\"\n"
        "  ${If} $2 == \"1\"\n    StrCpy $2 5\n  ${Else}\n    ClearErrors\n"
        "    ReadINIStr $4 " + ini + " \"$3\" \"${name}\"\n    StrCpy $2 0\n"
        "    IfErrors 0 +2\n      StrCpy $2 2\n  ${EndIf}\n  ClearErrors\n!macroend\n"
        for kind in ("DWORD", "Str"))

    def redirect(text):
        text = re.sub(r'(!insertmacro Ndis620ReadValue \w+ \$\w+ )"\$\{(ARP|HOSTKEY)\}"',
                      lambda m: m[1] + ('"kit"' if m[2] == "ARP" else '"host"'), text)
        text = re.sub(r'ReadReg(?:DWORD|Str) (\$\w+) HKLM "\$\{ARP\}" "(\w+)"',
                      lambda m: f'ReadINIStr {m[1]} {ini} "kit" "{m[2]}"', text)
        text = re.sub(r'ReadRegDWORD (\$\w+) HKLM "\$\{HOSTKEY\}" "(\w+)"',
                      lambda m: f'ReadINIStr {m[1]} {ini} "host" "{m[2]}"', text)
        text = re.sub(r'WriteReg(?:DWORD|Str) HKLM "\$\{ARP\}" "(\w+)" (\S+)',
                      lambda m: f'!insertmacro TestWrite "{m[1]}" {m[2]}', text)
        text = re.sub(r'WriteRegDWORD HKLM "\$\{HOSTKEY\}" "(\w+)" (\S+)',
                      lambda m: f'!insertmacro TestHostWrite "{m[1]}" {m[2]}', text)
        text = re.sub(r'DeleteRegValue HKLM "\$\{(ARP|HOSTKEY)\}" "(\w+)"',
                      lambda m: f'DeleteINIStr {ini} "{"kit" if m[1] == "ARP" else "host"}" "{m[2]}"', text)
        text = text.replace('"$WINDIR\\SYSTEM.INI"', r'"$EXEDIR\system620.ini"').replace("$SYSDIR", r"$EXEDIR\sys620")
        if "HKLM" in text or "$WINDIR\\SYSTEM.INI" in text:
            raise RuntimeError("DESKTOP NDIS 6.20 harness: a registry or SYSTEM.INI command was not redirected")
        return text

    # A run stopped after any step (stopat): a step marker after every file
    # made, written, moved or deleted, and (in TestWrite and DeleteKitValue)
    # every record value written or deleted, so that the run can be stopped
    # after each in turn (Quit), as a process killed there.
    marked = []
    for name, part in (("block", block), ("apply", apply), ("undo", undo)):
        lines = part.split("\n")
        out_lines = []
        for line in lines:
            out_lines.append(line)
            if re.match(r"\s*(?:Rename|Delete|File|GetTempFileName)\s", line) or \
                    "System::Call 'kernel32::CloseHandle(p R0)'" in line or \
                    "System::Call 'kernel32::CreateFile(t R0, i 0x40000000" in line:
                out_lines.append("  !insertmacro TestStep")
        marked.append("\n".join(out_lines))
    block, apply, undo = marked
    for part in marked:
        lines = part.split("\n")
        for at, line in enumerate(lines):
            code = line.split(";", 1)[0]
            for jump in re.findall(r"\s\+(\d+)\b", code):
                if any("TestStep" in later for later in lines[at + 1:at + int(jump) + 1]):
                    raise RuntimeError(f"DESKTOP NDIS 6.20 harness: a step marker inside a relative jump: {line}")
    if apply.count("System::Call 'kernel32::CreateFile(t R0, i 0x40000000, i 0, p 0, i 1, i 0x80, p 0) p .R1'\n"
                   "  !insertmacro TestStep\n") != 1:
        raise RuntimeError("DESKTOP NDIS 6.20 harness: no step marker after the staged name is made")
    text = redirect(block + apply + undo + function(source, "Ndis620Finish") + function(source, "Ndis620ResetLevel")
                    + function(source, "Ndis620Owned"))
    # Uninstall's removal of the Windows 95 NdisMaxLevel entry, as it stands
    # in the Uninstall section, its stops (Abort) recorded and ending it.
    uninstall = re.search(r'^Section "Uninstall"\n(.*?)^SectionEnd\n', source, re.M | re.S)
    level_mark = '    ClearErrors\n    ReadRegStr $0 HKLM "${ARP}" "NdisMaxLevelWritten"\n'
    level_end = '    ; The SYSTEM.INI entry Setup wrote is taken out only when'
    if not uninstall or uninstall[1].count(level_mark) != 1 or level_end not in uninstall[1].split(level_mark, 1)[1]:
        raise RuntimeError("Missing DESKTOP Uninstall NdisMaxLevel removal")
    level = level_mark + uninstall[1].split(level_mark, 1)[1].split(level_end, 1)[0]
    level, stops = re.subn(r'Abort "[^"]*"', 'Goto un95_stopped', level)
    if stops != 4:
        raise RuntimeError("DESKTOP Uninstall NdisMaxLevel removal: unexpected stops")
    level = redirect("Function TestUninstallLevel\n" + level + "  Return\n  un95_stopped:\n"
                     "  WriteINIStr " + ini + " \"out\" \"stopped\" \"1\"\nFunctionEnd\n")
    # The plain read fails as the record's query does for a value made
    # unreadable (failread), as a denied ReadRegStr does.
    plain = '    ReadINIStr $0 ' + ini + ' "kit" "NdisMaxLevelWritten"\n'
    if level.count(plain) != 1:
        raise RuntimeError("Missing DESKTOP Uninstall NdisMaxLevel record read")
    text += level.replace(plain, '    ReadINIStr $9 ' + ini + ' "failread" "NdisMaxLevelWritten"\n    ClearErrors\n'
                          + plain + '    StrCmp $9 "1" 0 +3\n      StrCpy $0 ""\n      SetErrors\n'
                          ).replace("Call un.NdisLevelOwned", "Call NdisLevelOwned")
    # The record's test of ownership, as Setup and Uninstall have it.
    owned = re.search(r"^!macro NdisLevelOwnedFunction prefix\n.*?^!macroend\n", source, re.M | re.S)
    if not owned:
        raise RuntimeError("Missing DESKTOP NdisMaxLevel ownership test")
    owns = re.search(r"^!macro NdisLevelOwns .*?^!macroend\n", source, re.M | re.S)
    if not owns:
        raise RuntimeError("Missing DESKTOP NdisMaxLevel ownership macro")
    text = owns[0] + text + owned[0] + '!insertmacro NdisLevelOwnedFunction ""\n'
    # The production level save (its NDIS part), and the Windows 95 ceiling
    # check, after the sections whose index they read.
    late = redirect(function(source, "SaveMaintenanceLevels") + function(source, "CheckNdis620Ceiling"))
    # A Windows 95 maintenance run stopped once the record names both texts,
    # before the entry is written (stopmarker).
    entry = '    IfErrors failed\n    ; The record on the disk before the entry; a record that cannot be\n'
    if late.count(entry) != 1:
        raise RuntimeError("Missing DESKTOP Windows 95 maintenance level write")
    late = late.replace(entry, '    IfErrors failed\n    ReadINIStr $9 ' + ini + ' "fail" "stopmarker"\n'
                        '    StrCmp $9 "1" 0 +2\n      Quit\n    ClearErrors\n' + entry.split("\n", 1)[1])
    ndis = source.split('Section /o "NDIS layer (optional)" SecNdis\n', 1)[1]
    placed = redirect(ndis.split("  ndis_installed:\n", 1)[1].split("  ndis_done:", 1)[0])
    first_mark = "  ; An NdisMaxLevel entry already in SYSTEM.INI is kept on Windows 95, so\n"
    first_end = "  Call Ndis620Apply\n  IfErrors ndis_failed\n"
    if ndis.count(first_mark) != 1 or first_end not in ndis.split(first_mark, 1)[1]:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 first-installation refusal")
    first = redirect(first_mark + ndis.split(first_mark, 1)[1].split(first_end, 1)[0] + first_end)
    if "Call Ndis620Apply" not in placed:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 placement in the NDIS section")
    result = re.search(r'^Section "-Native add-on result"\n(.*?)^SectionEnd\n', source, re.M | re.S)
    failed = function(source, ".onInstFailed")
    if not result or "Call Ndis620Finish" not in result[1] or "Call Ndis620Undo" not in failed:
        raise RuntimeError("Missing DESKTOP NDIS 6.20 add-on result or failure handling")
    # Represent the installed parent files by a marker. Keep the real scratch
    # cleanup, rollback gate and final error handling.
    cleanup = function(source, "NdisCleanup")
    cleanup_gate = "  Call Ndis620Undo\n  IfErrors cleanup_kept\n"
    if cleanup.count(cleanup_gate) != 1:
        raise RuntimeError("Missing DESKTOP NDIS rollback gate")
    gate, tail = cleanup.split(cleanup_gate)
    companions = re.search(r"^!macro UndoNdisFile .*?^!macroend\n", source, re.M | re.S)
    if not companions or '  !insertmacro UndoNdisFile OEMSETUP.INF ' not in tail:
        raise RuntimeError("Missing DESKTOP NDIS companion cleanup")
    cleanup = redirect(gate) + cleanup_gate + (
        '  WriteINIStr ' + ini + ' "out" "parent-removed" "1"\n'
        '  !insertmacro UndoNdisFile OEMSETUP.INF ' + tail.split('  !insertmacro UndoNdisFile OEMSETUP.INF ', 1)[1])
    cap_delete = '    DeleteINIStr ' + ini + ' "host" "NdisMaxLevel"\n'
    if cleanup.count(cap_delete) != 1:
        raise RuntimeError("Missing DESKTOP cap rollback fault site")
    # A missing fault flag sets Errors. Clear it so the gate sees the
    # result of the deletion (or the injected failure).
    cleanup = cleanup.replace(cap_delete, '    ReadINIStr $0 ' + ini + ' "fail" "rollback-cap"\n'
                              '    ClearErrors\n'
                              '    ${If} $0 == "1"\n      SetErrors\n    ${Else}\n'
                              + cap_delete + '    ${EndIf}\n')
    program = ("Unicode false\nOutFile \"layer620.exe\"\nRequestExecutionLevel user\nSilentInstall silent\n"
               "!include \"LogicLib.nsh\"\n!include \"Sections.nsh\"\n"
               "!define IsWinNT4 '$R4 == \"NT4\"'\n!define IsNT '$TestNT == 1'\n!define WITH_NDIS\n"
               "!define NDIS620_PAYLOAD_ID \"9:" + hashlib.sha256(b"kit layer").hexdigest().upper() + "\"\n"
               "Var LevelSystem\nVar NdisValue\nVar TestNT\nVar TestOp\nVar InstalledNdis\nVar Maintenance\n"
               "Var BaseCheckingVxdRemoval\nVar KmdfOwnOperation\nVar BaseOperation\n"
               # The RDCCNG companion has its own record and file; these tests read the layer
               # alone, so the companion functions answer "nothing to do".
               "Var Ndis620CngResume\n!macro Ndis620CngFunctions prefix\n"
               "Function ${prefix}Ndis620CngRemove\n  ClearErrors\nFunctionEnd\n"
               "Function ${prefix}Ndis620CngPreflight\n  ClearErrors\nFunctionEnd\n"
               "Function ${prefix}Ndis620CngApply\n  ClearErrors\nFunctionEnd\n!macroend\n"
               "Var NdisStarted\nVar NdisCapWritten\nVar NdisIniWritten\nVar Ndis51ReportReady\nVar NativeAddonInstalled\n"
               "Var RepairInstall\nVar RecoveredHost\nVar RecoveredHostCopy\nVar HostMade\nVar NdisExplicit\n"
               "!macro FlushSetupKey key failure\n!macroend\n"
               "Function AppendDesktopReceipt\n  ClearErrors\nFunctionEnd\n"
               + re.search(r"^!define DESKTOP_RECEIPT .+$", source, re.M)[0] + "\n"
               "Var NdisStageOwned\nVar NdisCompanionStage\nVar NdisNtFiles\nVar Ndis95Files\n"
               "Var Ndis51VxdWritten\nVar Ndis51Kept\n"
               "Var Ndis620File\nVar Ndis620Started\nVar Ndis620Written\nVar Ndis620Stage\nVar Ndis620Id\n"
               "Var Ndis620State\nVar Ndis620Folder\nVar Ndis620Recorded\nVar Ndis620TakeFile\n"
               "Var Ndis620TakeDir\nVar Ndis620TakeId\nVar Ndis620TakeRecord\nVar Ndis620Taken\nVar NdisLevel\nVar CurrentNdis\nVar Target\nVar CurrentWdm\nVar WdmValue\n"
               "Var Approximate\nVar CurrentApproximate\nVar Wdm600Repair\nVar Wdm95ApproxChanged\nVar Wdm95ApproxBefore\n"
               "Var Wdm95ApproxRecord\nVar Wdm95MaxChanged\nVar Wdm95MaxBefore\nVar Wdm95MaxRecord\n"
               "Var TestSteps\nVar TestStopAt\nVar TestErr\nVar TestFlushes\n"
               "!macro TestFlush\n"
               "  StrCpy $TestErr 0\n  IfErrors 0 +2\n    StrCpy $TestErr 1\n"
               "  IntOp $TestFlushes $TestFlushes + 1\n"
               "  ReadINIStr $2 " + ini + " \"fail\" \"flush\"\n"
               "  ${If} $2 == $TestFlushes\n    StrCpy $2 5\n  ${Else}\n    StrCpy $2 0\n  ${EndIf}\n"
               "  ClearErrors\n  StrCmp $TestErr 1 0 +2\n    SetErrors\n"
               "!macroend\n"
               "!macro TestStep\n"
               "  StrCpy $TestErr 0\n  IfErrors 0 +2\n    StrCpy $TestErr 1\n"
               "  IntOp $TestSteps $TestSteps + 1\n"
               "  ${If} $TestSteps == $TestStopAt\n    Quit\n  ${EndIf}\n"
               "  ClearErrors\n  StrCmp $TestErr 1 0 +2\n    SetErrors\n"
               "!macroend\n"
               "!include \"setup_sha256.nsh\"\n!insertmacro KmdfSha256Function \"\"\n"
               "!insertmacro KmdfSha256Function \"Un\"\n"
               "!macro TestWrite name value\n"
               "  ReadINIStr $9 " + ini + " \"fail\" \"${name}\"\n"
               "  ClearErrors\n"
               "  ${If} $9 == \"any\"\n    SetErrors\n"
               "  ${ElseIf} $9 != \"\"\n  ${AndIf} $9 == \"${value}\"\n    SetErrors\n"
               "  ${Else}\n    WriteINIStr " + ini + " \"kit\" \"${name}\" \"${value}\"\n  ${EndIf}\n"
               "  !insertmacro TestStep\n"
               "!macroend\n"
               "!macro TestHostWrite name value\n"
               "  ReadINIStr $9 " + ini + " \"fail\" \"host.${name}\"\n"
               "  ClearErrors\n"
               "  ${If} $9 != \"\"\n    SetErrors\n"
               "  ${Else}\n    WriteINIStr " + ini + " \"host\" \"${name}\" \"${value}\"\n  ${EndIf}\n"
               "!macroend\n"
               + probe + read_value + flush_record + flush_file +
               "!macro DeleteKitValue key value failure\n"
               "  ReadINIStr $9 " + ini + " \"faildelete\" \"${value}\"\n"
               "  StrCmp $9 \"1\" ${failure}\n"
               "  DeleteINIStr " + ini + " \"kit\" \"${value}\"\n"
               "  !insertmacro TestStep\n"
               "!macroend\n"
               + text + "!insertmacro Ndis620Functions \"\"\n!insertmacro Ndis620Functions \"Un\"\n"
               + function(source, "MaintenanceFailed") + failed
               + companions[0] + cleanup + "Function Wdm120Cleanup\nFunctionEnd\n"
               + function(source, "AppendSetupLog") +
               "Function KmdfUnstage\nFunctionEnd\nFunction FinishNativeAddon\nFunctionEnd\n"
               "Function SaveNdis51Report\nFunctionEnd\nFunction RestoreWdm95Choice\nFunctionEnd\n"
               r"""Function .onInit
  ReadINIStr $R4 "$EXEDIR\layer620.ini" "kit" "system"
  StrCpy $LevelSystem $R4
  StrCpy $TestNT 1
  StrCmp $R4 "WIN95" 0 +2
    StrCpy $TestNT 0
  StrCmp $R4 "WIN95R2" 0 +2
    StrCpy $TestNT 0
  ReadINIStr $NdisValue "$EXEDIR\layer620.ini" "kit" "level"
  ReadINIStr $TestOp "$EXEDIR\layer620.ini" "kit" "op"
  ReadINIStr $TestStopAt "$EXEDIR\layer620.ini" "kit" "stopat"
  StrCpy $TestSteps 0
  ; The levels as Setup reads them: chosen from the run's level, current
  ; from the saved one; the WDM settings unchanged.
  StrCpy $NdisLevel "5.1"
  StrCmp $NdisValue "0x614" 0 +2
    StrCpy $NdisLevel "6.20"
  StrCmp $NdisValue "0x500" 0 +2
    StrCpy $NdisLevel "5.0"
  ${If} $TestNT == 1
    ReadINIStr $0 "$EXEDIR\layer620.ini" "host" "NdisMaxLevel"
    StrCpy $CurrentNdis ""
    StrCmp $0 "0x614" 0 +2
      StrCpy $CurrentNdis "6.20"
    StrCmp $0 "0x501" 0 +2
      StrCpy $CurrentNdis "5.1"
  ${Else}
    ReadINIStr $CurrentNdis "$EXEDIR\system620.ini" "WINWDM" "NdisMaxLevel"
  ${EndIf}
  ClearErrors
  StrCpy $InstalledNdis 1
  StrCpy $Maintenance 1
  StrCpy $INSTDIR "$EXEDIR\kit620"
FunctionEnd
Function TestResult
  StrCpy $0 0
  IfErrors 0 +2
    StrCpy $0 1
  WriteINIStr "$EXEDIR\layer620.ini" "out" "errors" $0
  WriteINIStr "$EXEDIR\layer620.ini" "out" "file" "$Ndis620File"
  WriteINIStr "$EXEDIR\layer620.ini" "out" "state" "$Ndis620State"
FunctionEnd
Section "NDIS" SecNdis
  StrCmp $TestOp "first" 0 not_first
""" + first + r"""  Call TestResult
  Quit
  not_first:
  ${If} $TestOp == "repair-entry"
    StrCpy $RepairInstall 1
    StrCpy $RecoveredHost 1
    StrCpy $Maintenance ""
    StrCpy $NdisExplicit 1
    Call Ndis620Apply
    IfErrors ndis_failed
    Goto placed
  ${EndIf}
  StrCmp $TestOp "entry" 0 not_entry
  placed:
""" + placed + r"""  Goto entry_done
  ndis_failed:
    SetErrorLevel 3
    Quit
  not_entry:
  ClearErrors
  ${If} $TestOp == "apply"
    Call Ndis620Apply
  ${ElseIf} $TestOp == "applyundo"
    Call Ndis620Apply
    StrCpy $0 0
    IfErrors 0 +2
      StrCpy $0 1
    WriteINIStr "$EXEDIR\layer620.ini" "out" "apply" $0
    Call Ndis620Undo
  ${ElseIf} $TestOp == "rollback-parent"
    Call Ndis620Apply
    IfErrors ndis_failed
    StrCpy $NdisStageOwned 1
    ${If} $TestNT == 1
      StrCpy $NdisCapWritten 1
    ${Else}
      StrCpy $NdisIniWritten 1
    ${EndIf}
    Call NdisCleanup
  ${ElseIf} $TestOp == "undotwice"
    ; Repeating undo must preserve the original removal record.
    Call Ndis620Apply
    Call Ndis620Undo
    Call Ndis620Undo
  ${ElseIf} $TestOp == "retry-take"
    Call Ndis620Path
    StrCpy $Ndis620TakeFile $Ndis620File
    StrCpy $Ndis620TakeDir $Ndis620Folder
    StrCpy $Ndis620TakeId "${NDIS620_PAYLOAD_ID}"
    StrCpy $Ndis620TakeRecord 1
    Call Ndis620Take
    WriteINIStr "$EXEDIR\layer620.ini" "out" "taken" $Ndis620Taken
  ${ElseIf} $TestOp == "finish"
    Call Ndis620Finish
  ${ElseIf} $TestOp == "remove"
    Call Ndis620Remove
  ${ElseIf} $TestOp == "uremove"
    Call UnNdis620Remove
  ${ElseIf} $TestOp == "removereset"
    Call Ndis620ResetLevel
    IfErrors +2
    Call Ndis620Remove
  ${ElseIf} $TestOp == "un95level"
    Call TestUninstallLevel
  ${ElseIf} $TestOp == "owned"
    Call Ndis620Owned
  ${ElseIf} $TestOp == "ceiling"
    ReadINIStr $0 "$EXEDIR\layer620.ini" "kit" "ceiling"
    ReadINIStr $Wdm95MaxBefore "$EXEDIR\layer620.ini" "kit" "ceilingtext"
    Call CheckNdis620Ceiling
  ${EndIf}
  Call TestResult
  Quit
  entry_done:
SectionEnd
Section "-Native add-on result"
""" + '${If} $TestOp != "repair-entry"\n' + result[1] + "${EndIf}\nSectionEnd\n" + late)
    (scratch / "layer620.bin").write_bytes(b"kit layer")
    (scratch / "layer620.nsi").write_text(program, encoding="ascii")
    subprocess.run([makensis, "/V2", "layer620.nsi"], cwd=scratch, env=environment, check=True)
    kit_id = f"9:{hashlib.sha256(b'kit layer').hexdigest().upper()}"
    other_id = f"7:{hashlib.sha256(b'foreign').hexdigest().upper()}"
    nt_layer = scratch / "sys620" / "drivers" / "WKNDIS6.SYS"
    w95_layer = scratch / "kit620" / "WKNDIS6.SYS"
    ndis_dir = scratch / "kit620" / "NDIS"
    record_ini = scratch / "layer620.ini"
    system_ini = scratch / "system620.ini"

    def setup(system, kit=None, host=None, layer=None, folder=True, system_text=None, files=()):
        for old in (scratch / "sys620", scratch / "kit620"):
            shutil.rmtree(old, ignore_errors=True)
        ndis_dir.mkdir(parents=True)
        if folder:
            (scratch / "sys620" / "drivers").mkdir(parents=True)
        path = nt_layer if system == "NT4" else w95_layer
        if layer is not None:
            path.write_bytes(layer)
        for name, data in files:
            (scratch / name).write_bytes(data)
        system_ini.unlink(missing_ok=True)
        if system_text is not None:
            system_ini.write_text(system_text, encoding="ascii")
        kit = dict(kit or {}, system=system)
        record_ini.write_text("[kit]\r\n" + "".join(f"{k}={v}\r\n" for k, v in kit.items())
                              + "[host]\r\n" + "".join(f"{k}={v}\r\n" for k, v in (host or {}).items()),
                              encoding="ascii")
        return path

    def run(op, level, fail=None, delete=None, hold=None, unreadable=None, extra=None):
        parser = configparser.ConfigParser(interpolation=None)
        parser.optionxform = str
        parser.read(record_ini, encoding="ascii")
        parser["kit"]["op"] = op
        parser["kit"]["level"] = level
        for section in ("fail", "faildelete", "failread", "out"):
            parser.remove_section(section)
        parser["fail"] = fail or {}
        parser["faildelete"] = delete or {}
        parser["failread"] = {name: "1" for name in (unreadable or ())}
        for key, value in (extra or {}).items():
            parser["kit"][key] = value
        with open(record_ini, "w", encoding="ascii") as f:
            parser.write(f)
        handle = open(hold, "rb") if hold else None
        try:
            code = subprocess.run([str(scratch / "layer620.exe")], cwd=scratch, env=environment, timeout=60).returncode
        finally:
            if handle:
                handle.close()
        parser = configparser.ConfigParser(interpolation=None)
        parser.optionxform = str
        parser.read(record_ini, encoding="ascii")
        return code, parser

    def staged():
        return sorted(p.name for p in ndis_dir.iterdir() if p.name.upper() not in ("WKNDIS6.TMP",))

    def expect(name, condition):
        if not condition:
            raise RuntimeError(f"DESKTOP NDIS 6.20 layer: {name}")

    count = 0

    def case(name, condition):
        nonlocal count
        expect(name, condition)
        count += 1

    def kit_values(parser):
        return {k: parser["kit"].get(k, "") for k in ("Ndis620", "Ndis620Id", "Ndis620Stage", "Ndis620Away")}

    # A run stopped after each of its steps in turn (stopat): a placement, a
    # placement whose placed record cannot be written so that the clean-up runs,
    # and the uninstaller's removal, on NT 4.0 and Windows 95. Whatever step
    # it stopped after, the uninstaller's removal then leaves no file of the
    # kit's (the kit's NDIS folder and the layer's folder hold nothing, no
    # staged copy or private name among them) and no record, and the next
    # placement succeeds (record 0117).
    def left_files(system):
        files = [p for p in (scratch / "kit620").rglob("*") if p.is_file()]
        if system == "NT4":
            files += list((scratch / "sys620" / "drivers").iterdir())
        return files

    empty = {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""}
    for system in ("NT4", "WIN95"):
        for op, fail, placed in (("apply", None, False), ("applyundo", {"Ndis620": "2"}, False),
                                 ("applyundo", {"alterstage": "1", "undorecord": "1"}, False),
                                 ("uremove", None, True)):
            stops, finished = 0, False
            for at in range(1, 60):
                if placed:
                    path = setup(system, kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
                else:
                    path = setup(system)
                code, out = run(op, "0x614", fail=fail, extra={"stopat": str(at)})
                if "out" in out and "errors" in out["out"]:
                    expect(f"{system} {op}: a run not stopped ends as it does unstopped",
                           out["out"]["errors"] == "0" and (op != "apply" or path.read_bytes() == b"kit layer")
                           and (op != "uremove" or (not left_files(system) and kit_values(out) == empty)))
                    finished = True
                    break
                stops += 1
                code, out = run("uremove", "0x614", extra={"stopat": "0"})
                expect(f"{system} {op} stopped after step {at}: the uninstaller's removal leaves nothing of the kit's",
                       out["out"]["errors"] == "0" and not left_files(system) and kit_values(out) == empty)
                code, out = run("apply", "0x614", extra={"stopat": "0"})
                expect(f"{system} {op} stopped after step {at}: the next placement succeeds",
                       out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer"
                       and kit_values(out)["Ndis620"] == "2" and not staged())
            case(f"{system} {op} stopped after each of its {stops} steps leaves nothing the uninstaller does not take",
                 finished and stops == at - 1 and stops >= 3)
    # Placement, keeping and refusal.
    path = setup("NT4")
    code, out = run("apply", "0x614")
    case("6.20 places the layer and records it as placed",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""} and not staged())
    code, out = run("apply", "0x614")
    case("a recorded layer as it is, is kept", out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer"
         and out["out"]["state"] == "2")
    path.unlink()
    code, out = run("apply", "0x614")
    case("a recorded layer that is gone is placed again",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2")
    path = setup("NT4", layer=b"foreign")
    code, out = run("apply", "0x614")
    case("a file that is not the kit's is refused and kept",
         out["out"]["errors"] == "1" and path.read_bytes() == b"foreign" and kit_values(out)["Ndis620"] == ""
         and not staged())
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"foreign")
    code, out = run("apply", "0x614")
    case("a recorded layer replaced by another file is not the kit's",
         out["out"]["errors"] == "1" and path.read_bytes() == b"foreign"
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    code, out = run("finish", "0x501")
    case("5.1 leaves another file alone", out["out"]["errors"] == "0" and path.read_bytes() == b"foreign")
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("apply", "0x501")
    case("5.1 takes nothing away before its level is saved", path.read_bytes() == b"kit layer")
    code, out = run("finish", "0x501")
    case("5.1 takes the recorded layer away after its level is saved",
         out["out"]["errors"] == "0" and not path.exists() and kit_values(out)["Ndis620"] == "")
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": other_id}, layer=b"kit layer")
    code, out = run("finish", "0x501")
    case("a layer that is not the one recorded is not deleted", path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "")
    # A failed move, then the clean-up.
    path = setup("NT4", folder=False)
    code, out = run("applyundo", "0x614")
    case("a failed move leaves no staged copy and no record",
         out["out"]["apply"] == "1" and not path.exists() and not staged() and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    # Other systems.
    path = setup("WIN95R2")
    code, out = run("apply", "0x614")
    case("Windows 95 OSR2 places the layer in the kit's folder",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["out"]["file"].endswith("kit620\\WKNDIS6.SYS"))
    path = setup("WIN95", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("finish", "0x501")
    case("Windows 95 takes the recorded layer away", not path.exists() and kit_values(out)["Ndis620"] == "")
    path = setup("WIN2000")
    code, out = run("apply", "0x614")
    case("Windows 2000 has no layer to place", out["out"]["errors"] == "0" and out["out"]["file"] == ""
         and not nt_layer.exists() and kit_values(out)["Ndis620"] == "")
    # Pending records a run left.
    stage = ndis_dir / "WKNDIS6.NEW"
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)}, layer=b"kit layer")
    code, out = run("apply", "0x614")
    case("a pending record whose layer was moved is finished",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)})
    stage.write_bytes(b"kit layer")
    code, out = run("apply", "0x614")
    case("a pending record whose move was not made: its copy goes, the layer is placed",
         out["out"]["errors"] == "0" and not stage.exists() and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "2" and not staged())
    kitfile = ndis_dir / "WKNDIS3.SYS"
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(kitfile)},
                 files=(("kit620/NDIS/WKNDIS3.SYS", b"kit file"),))
    code, out = run("apply", "0x614")
    case("a staged name that is not the staged name is never deleted, its record forgotten",
         out["out"]["errors"] == "0" and kitfile.read_bytes() == b"kit file" and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "2")
    outside = scratch / "outside620.tmp"
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(outside)},
                 files=(("outside620.tmp", b"keep"),))
    code, out = run("apply", "0x614")
    case("a staged name outside the kit's NDIS folder is never deleted, its record forgotten",
         out["out"]["errors"] == "0" and outside.read_bytes() == b"keep" and path.read_bytes() == b"kit layer")
    outside.unlink()
    path = setup("NT4", files=(("kit620/NDIS/WKNDIS6.TMP", b"someone's"),))
    code, out = run("apply", "0x614")
    case("a file of the old fixed staging name is left alone",
         out["out"]["errors"] == "0" and (ndis_dir / "WKNDIS6.TMP").read_bytes() == b"someone's"
         and path.read_bytes() == b"kit layer" and not staged())
    # A pending record whose staged copy is still there, as recorded, never
    # moved: the same bytes in the layer's place are not the kit's.
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)}, layer=b"kit layer")
    stage.write_bytes(b"kit layer")
    code, out = run("apply", "0x614")
    case("a staged copy still there proves the move was not made: the same bytes in the layer's place are refused",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer" and not stage.exists()
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)}, layer=b"kit layer")
    stage.write_bytes(b"kit layer")
    code, out = run("uremove", "0x614")
    case("and the uninstaller keeps them",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and not stage.exists()
         and kit_values(out)["Ndis620"] == "")
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)}, layer=b"kit layer")
    stage.write_bytes(b"kit layer")
    code, out = run("uremove", "0x614", delete={"Ndis620": "1"})
    case("a record that cannot be deleted after its staged copy stays marked as a copy not moved",
         out["out"]["errors"] == "1" and not stage.exists() and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "4" and not staged())
    code, out = run("apply", "0x614")
    case("and the next run still refuses the copy in the layer's place",
         out["out"]["errors"] == "1" and not stage.exists() and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "")
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("apply", "0x614")
    case("a pending record naming no staged copy is not the kit's",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "")
    # A staged name of the temporary-name form or with a wildcard, and a
    # staged name that holds another file.
    for name in ("nsA1.tmp", "nsA?.tmp", "WKNDIS6.NE?"):
        path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(ndis_dir / name)},
                     files=(("kit620/NDIS/nsA1.tmp", b"kit layer"),))
        code, out = run("apply", "0x614")
        case(f"a staged name {name} deletes nothing, its record forgotten",
             out["out"]["errors"] == "0" and (ndis_dir / "nsA1.tmp").read_bytes() == b"kit layer"
             and path.read_bytes() == b"kit layer"
             and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)},
                 files=(("kit620/NDIS/WKNDIS6.NEW", b"another file"),))
    code, out = run("apply", "0x614")
    case("a staged name that holds another file is not the run's copy: it is kept and 6.20 refused while it is there",
         out["out"]["errors"] == "1" and stage.read_bytes() == b"another file" and not path.exists()
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", files=(("kit620/NDIS/WKNDIS6.NEW", b"someone's"),))
    code, out = run("apply", "0x614")
    case("a file at the staged name that no record names is neither written over nor deleted",
         out["out"]["errors"] == "1" and stage.read_bytes() == b"someone's" and not path.exists()
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    # The moved layer is checked before it is recorded as placed.
    path = setup("NT4")
    code, out = run("applyundo", "0x614", fail={"alter": "1"})
    case("a layer changed between the move and its check is not recorded, and is kept",
         out["out"]["apply"] == "1" and path.read_bytes() == b"changed" and kit_values(out)["Ndis620"] == ""
         and not staged())
    # A record that is there but cannot be read proves nothing either way.
    for value in ("Ndis620", "Ndis620Id", "Ndis620Stage", "Ndis620Away"):
        path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
        code, out = run("uremove", "0x614", unreadable=(value,))
        case(f"an unreadable {value} keeps the record and the layer",
             out["out"]["errors"] == "1" and out["out"]["state"] == "?" and path.read_bytes() == b"kit layer"
             and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("apply", "0x614", unreadable=("Ndis620",))
    case("6.20 with an unreadable record is refused, the record kept",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2")
    # The level shown where the kit does not write it: the record's placed
    # layer, while it is the one recorded.
    for kit, layer, expected, name in (
        ({"Ndis620": "2", "Ndis620Id": kit_id}, b"kit layer", "2", "placed and as recorded"),
        ({"Ndis620": "2", "Ndis620Id": kit_id}, None, "", "placed, then gone"),
        ({"Ndis620": "2", "Ndis620Id": kit_id}, b"foreign", "", "placed, then replaced"),
        ({"Ndis620": "1", "Ndis620Id": kit_id}, b"kit layer", "", "pending"),
        ({}, b"kit layer", "", "no record"),
    ):
        path = setup("NT4", kit=kit, layer=layer)
        code, out = run("owned", "0x501")
        case(f"the layer reads as the kit's for the level shown: {name}",
             out["out"]["state"] == expected and kit_values(out)["Ndis620"] == kit.get("Ndis620", ""))
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("owned", "0x501", unreadable=("Ndis620Id",))
    case("an unreadable record names no level", out["out"]["state"] == "?")
    # The move made, the placed record not written, the clean-up failing.
    path = setup("NT4")
    code, out = run("applyundo", "0x614", fail={"Ndis620": "2", "undo": "1"})
    case("a failed record write and clean-up after the move keep a pending record",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "1" and kit_values(out)["Ndis620Id"] == kit_id)
    code, out = run("apply", "0x614")
    case("the next run proves the moved layer the kit's",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2")
    path = setup("NT4")
    code, out = run("applyundo", "0x614", fail={"Ndis620Id": "any"})
    case("a failed write of the pending record publishes nothing",
         out["out"]["apply"] == "1" and out["out"]["errors"] == "0" and not path.exists() and not staged() and kit_values(out)["Ndis620"] == "")
    # The staged copy changed once it is written: the identity expected is
    # the payload's, so it is neither recorded as pending nor moved; the
    # run's own staged name is deleted with what it holds.
    path = setup("NT4")
    code, out = run("applyundo", "0x614", fail={"alterstage": "1"})
    case("a staged copy changed after it is written is not recorded or moved, and its name is deleted",
         out["out"]["apply"] == "1" and out["out"]["errors"] == "0" and not path.exists()
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""}
         and not staged())
    # A run stopped between the record of the private name and the state
    # that points to it, the layer placed and its record still pending: the
    # record is as it was, and the next run proves the layer the kit's.
    path = setup("NT4")
    code, out = run("applyundo", "0x614", fail={"Ndis620": "2", "stopaway": "1"})
    case("a clean-up stopped after recording the private name leaves the pending record as it was",
         path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "1"
         and kit_values(out)["Ndis620Id"] == kit_id and Path(kit_values(out)["Ndis620Stage"]).parent == ndis_dir
         and Path(kit_values(out)["Ndis620Away"]).parent == nt_layer.parent
         and not Path(kit_values(out)["Ndis620Away"]).exists())
    code, out = run("apply", "0x614")
    case("and the next run proves the moved layer the kit's, no file left at the private name",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""}
         and sorted(p.name for p in nt_layer.parent.iterdir()) == ["WKNDIS6.SYS"])
    # A staged copy whose move was not made, its deletion refused: the
    # record, marked as such (4), stays naming it, and never proves the copy
    # of the same bytes in the layer's place.
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)}, layer=b"kit layer")
    stage.write_bytes(b"kit layer")
    code, out = run("apply", "0x614", fail={"keep": "1"})
    case("a staged copy that cannot be deleted keeps a record that it was not moved",
         out["out"]["errors"] == "1" and stage.read_bytes() == b"kit layer" and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "4" and kit_values(out)["Ndis620Stage"] == str(stage))
    code, out = run("owned", "0x501")
    case("a record of a copy not moved names no layer", out["out"]["state"] == "")
    code, out = run("apply", "0x614")
    case("the next run deletes the copy and still refuses the copy in the layer's place",
         out["out"]["errors"] == "1" and not stage.exists() and path.read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    # The same, the copy at its private name with its move back failing: the
    # record names the private name, and the next run finds it there.
    path = setup("NT4", kit={"Ndis620": "1", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)}, layer=b"kit layer")
    stage.write_bytes(b"kit layer")
    code, out = run("uremove", "0x614", fail={"keep": "1", "back": "1"})
    case("a staged copy that cannot be deleted stays at its own name, never moved, its record kept",
         out["out"]["errors"] == "1" and stage.read_bytes() == b"kit layer" and staged() == [stage.name]
         and kit_values(out)["Ndis620"] == "4" and kit_values(out)["Ndis620Away"] == ""
         and path.read_bytes() == b"kit layer")
    code, out = run("uremove", "0x614")
    case("and the next run deletes it there, leaving the copy in the layer's place",
         out["out"]["errors"] == "0" and not stage.exists()
         and path.read_bytes() == b"kit layer" and not staged()
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    # A run stopped once its intent is recorded, before the staged name is
    # made, while the copy is written and once it is written: the next run
    # deletes the staged name, whatever it holds, and places the layer.
    for stop, name in (("stopfile", "before the staged name is made"), ("stoppartial", "while the copy is written"),
                       ("stopstaged", "once the copy is written")):
        path = setup("NT4")
        code, out = run("apply", "0x614", fail={stop: "1"})
        case(f"a placement stopped {name} is recorded as a copy not moved",
             kit_values(out)["Ndis620"] == "4" and len(staged()) == (0 if stop == "stopfile" else 1)
             and not path.exists())
        code, out = run("apply", "0x614")
        case(f"and the next run deletes the staged name and places the layer ({name})",
             out["out"]["errors"] == "0" and not staged() and path.read_bytes() == b"kit layer"
             and kit_values(out)["Ndis620"] == "2")
    # Windows 95's check at the private name shares nothing (record 0117).
    take = source.split("Function ${prefix}Ndis620Take\n", 1)[1].split("FunctionEnd\n", 1)[0]
    win95 = take.split("  ${If} ${IsNT}\n", 1)[1].split("\n  ${Else}\n", 1)[1].split("\n  ${EndIf}\n", 1)[0]
    case("Windows 95 checks the file at its private name through a handle that shares nothing",
         "    Push 0\n    Call ${prefix}Ndis620IdentityShared\n" in win95 and "Call ${prefix}Ndis620Identity\n" not in win95)
    # A first installation on Windows 95 refuses 6.20 over an NdisMaxLevel
    # entry of another level, before anything is placed.
    for text, level, refused, name in (
        ("[WINWDM]\r\nNdisMaxLevel=5.1\r\n", "0x614", True, "another level refuses 6.20"),
        ("[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "0x614", False, "a 6.20 entry lets it through"),
        (None, "0x614", False, "no entry lets it through"),
        ("[WINWDM]\r\nNdisMaxLevel=5.1\r\n", "0x501", False, "5.1 places nothing"),
    ):
        path = setup("WIN95", system_text=text)
        code, out = run("first", level)
        placed_now = path.exists()
        case(f"Windows 95 first installation: {name}",
             (code == 3 and not placed_now and not staged() and not out.has_section("out")
              and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
             if refused else
             (code != 3 and out["out"]["errors"] == "0" and placed_now == (level == "0x614")))
    path = setup("NT4", kit={"HostService": "1"}, host={"NdisMaxLevel": "0x501"})
    code, out = run("repair-entry", "0x614")
    case("an owned retained NT host saves 6.20 after placing the layer",
         code == 0 and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"]["NdisMaxLevel"] == "0x614")
    path = setup("WIN95", kit={"NdisMaxLevelWritten": "5.1"},
                 system_text="[WINWDM]\r\nNdisMaxLevel=5.1\r\n")
    code, out = run("repair-entry", "0x500")
    case("repair applies an explicit 5.0 to the retained Windows 95 layer",
         code == 0 and out["kit"].get("NdisMaxLevelWritten") == "5.0")
    path = setup("NT4")
    code, out = run("apply", "0x614", fail={"flush": "3"})
    case("the placed record flush reports a failure with the moved layer still recorded",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer"
         and kit_values(out)["Ndis620"] == "2" and kit_values(out)["Ndis620Stage"] != "")
    # The installer's entry points: a failed save in both directions.
    path = setup("NT4", kit={"HostService": "1"}, host={"NdisMaxLevel": "0x501"})
    code, out = run("entry", "0x614", fail={"host.NdisMaxLevel": "1"})
    case("a failed save of 6.20 takes the placement back",
         code == 2 and not path.exists() and kit_values(out)["Ndis620"] == "" and not staged()
         and out["host"]["NdisMaxLevel"] == "0x501")
    code, out = run("entry", "0x614")
    case("the retry places the layer and saves 6.20",
         code == 0 and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"]["NdisMaxLevel"] == "0x614")
    code, out = run("entry", "0x501", fail={"host.NdisMaxLevel": "1"})
    case("a failed save of 5.1 keeps the layer, its record and 6.20",
         code == 2 and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"]["NdisMaxLevel"] == "0x614")
    code, out = run("entry", "0x501", hold=path)
    case("5.1 saved with the layer in use keeps the layer recorded",
         code == 2 and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"]["NdisMaxLevel"] == "0x501")
    code, out = run("entry", "0x501")
    case("the retry takes the layer away", code == 0 and not path.exists() and kit_values(out)["Ndis620"] == "")
    path = setup("NT4", kit={"HostService": "1"}, host={"NdisMaxLevel": "0x501"})
    code, out = run("entry", "0x614", fail={"host.NdisMaxLevel": "1", "undo": "1"})
    case("a failed save whose clean-up fails keeps the layer recorded and 5.1 saved",
         code == 2 and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"]["NdisMaxLevel"] == "0x501")
    code, out = run("entry", "0x501")
    case("keeping 5.1 then takes the recorded layer away",
         code == 0 and not path.exists() and kit_values(out)["Ndis620"] == "")
    # 6.20 saved, its layer gone: the level is written again, so that its
    # failure takes the new placement back.
    path = setup("NT4", kit={"HostService": "1"}, host={"NdisMaxLevel": "0x614"})
    code, out = run("entry", "0x614", fail={"host.NdisMaxLevel": "1"})
    case("6.20 saved without its layer: the level is written again and a failed write takes the placement back",
         code == 2 and not path.exists() and kit_values(out)["Ndis620"] == "" and not staged())
    # Windows 95: the record of the SYSTEM.INI entry first, the level last.
    def ini_level():
        parser = configparser.ConfigParser(interpolation=None)
        parser.optionxform = str
        parser.read(system_ini, encoding="ascii")
        return parser.get("WINWDM", "NdisMaxLevel", fallback="")
    path = setup("WIN95", system_text="[WINWDM]\r\nNdisMaxLevel=5.1\r\n")
    code, out = run("entry", "0x614", fail={"NdisMaxLevelWritten": "any"})
    case("Windows 95: a failed write of the level's record leaves 5.1 and takes the layer back",
         code == 2 and not path.exists() and kit_values(out)["Ndis620"] == "" and ini_level() == "5.1")
    path = setup("WIN95", system_text="[WINWDM]\r\nNdisMaxLevel=5.1\r\n")
    os.chmod(system_ini, stat.S_IREAD)
    try:
        code, out = run("entry", "0x614")
    finally:
        os.chmod(system_ini, stat.S_IREAD | stat.S_IWRITE)
    case("Windows 95: a failed write of the level takes back its record and the layer",
         code == 2 and not path.exists() and kit_values(out)["Ndis620"] == ""
         and out["kit"].get("NdisMaxLevelWritten", "") == "" and ini_level() == "5.1")
    path = setup("WIN95", system_text="[WINWDM]\r\nNdisMaxLevel=5.1\r\n")
    code, out = run("entry", "0x614")
    case("Windows 95: 6.20 is saved after its layer is placed",
         code == 0 and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["kit"].get("NdisMaxLevelWritten", "") == "6.20" and ini_level() == "6.20")
    path = setup("WIN95")
    code, out = run("apply", "0x614", fail={"fileflush": str(ndis_dir / "WKNDIS6.NEW")})
    case("the staged copy cannot be flushed: the discarding record stays and the copy is not moved",
         out["out"]["errors"] == "1" and kit_values(out)["Ndis620"] == "4"
         and staged() == ["WKNDIS6.NEW"] and not path.exists())
    path = setup("WIN95")
    code, out = run("apply", "0x614", fail={"fileflush": str(path)})
    case("the moved layer cannot be flushed: the pending record still names the staged copy",
         out["out"]["errors"] == "1" and kit_values(out)["Ndis620"] == "1"
         and kit_values(out)["Ndis620Stage"] and not staged() and path.read_bytes() == b"kit layer")
    # A record that cannot be flushed to the disk fails the file step that
    # depends on it, as a failed write does, and the step is not made
    # (question 909).
    placed_record = {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""}
    path = setup("NT4")
    code, out = run("apply", "0x614", fail={"flush": "1"})
    case("a staged name's record that cannot be flushed: the name is not made",
         out["out"]["errors"] == "1" and not staged() and not path.exists() and kit_values(out)["Ndis620"] == "4")
    code, out = run("apply", "0x614")
    case("and the next run places the layer",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and kit_values(out) == placed_record
         and not staged())
    path = setup("NT4")
    code, out = run("apply", "0x614", fail={"flush": "2"})
    case("a pending record that cannot be flushed: the staged copy is not moved",
         out["out"]["errors"] == "1" and staged() == ["WKNDIS6.NEW"] and not path.exists()
         and kit_values(out)["Ndis620"] == "1")
    code, out = run("apply", "0x614")
    case("and the next run deletes the copy and places the layer",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and kit_values(out) == placed_record
         and not staged())
    path = setup("NT4")
    code, out = run("applyundo", "0x614", fail={"flush": "2"})
    case("and the run's own clean-up leaves no staged copy and no record",
         out["out"]["apply"] == "1" and not staged() and not path.exists() and kit_values(out) == empty)
    for system in ("NT4", "WIN95"):
        path = setup(system, kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
        code, out = run("uremove", "0x614", fail={"flush": "1"})
        case(f"{system}: a removal's record that cannot be flushed leaves the layer at its final name",
             out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer"
             and kit_values(out)["Ndis620"] == "3"
             and not (path.parent / "WKNDIS6.OLD").exists())
        code, out = run("retry-take", "0x614", fail={"flush": "1"})
        case(f"{system}: a retry with state 3 must flush again before moving the layer",
             out["out"]["taken"] == "?" and path.read_bytes() == b"kit layer"
             and kit_values(out)["Ndis620"] == "3" and not (path.parent / "WKNDIS6.OLD").exists())
        code, out = run("uremove", "0x614")
        case(f"{system}: and the retry removes the layer",
             out["out"]["errors"] == "0" and not path.exists() and kit_values(out) == empty)
    path = setup("WIN95", kit={"NdisMaxLevelWritten": "6.20", "Ndis620": "2", "Ndis620Id": kit_id},
                 layer=b"kit layer", system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    code, out = run("entry", "0x501", fail={"flush": "1"})
    case("Windows 95: a changed record of the entry that cannot be flushed is put back, the entry unwritten",
         code == 2 and out["kit"].get("NdisMaxLevelWritten", "") == "6.20" and ini_level() == "6.20"
         and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2")
    path = setup("WIN95", system_text="[WINWDM]\r\nNdisMaxLevel=5.1\r\n")
    code, out = run("entry", "0x614", fail={"flush": "4"})
    case("Windows 95: a new record of the entry that cannot be flushed is deleted, the entry unwritten and the layer taken back",
         code == 2 and out["kit"].get("NdisMaxLevelWritten", "") == "" and ini_level() == "5.1"
         and not path.exists() and kit_values(out)["Ndis620"] == "" and not staged())
    # Windows 95 (question 908): a WdmMaxLevel ceiling below 1.20 refuses
    # NDIS 6.20, which needs WDM 1.20 or 6.0.
    # A refusal stops the run before the result is written.
    for ceiling, level, refused, name in (
        ("0x100", "0x614", True, "1.00 refuses 6.20"),
        ("0x110", "0x614", True, "1.10 refuses 6.20"),
        ("0x120", "0x614", False, "1.20 lets 6.20 through"),
        ("0x100", "0x501", False, "1.00 lets 5.1 through"),
    ):
        setup("WIN95")
        code, out = run("ceiling", level, extra={"ceiling": ceiling, "ceilingtext": "1.00"})
        case(f"Windows 95 WdmMaxLevel ceiling: {name}",
             code == 2 and (not out.has_section("out")) == refused)
    # The production record reader against a scratch key of the current
    # user's: one query each, its type and byte count held to the kit's form.
    import winreg
    scratch_key = r"Software\RDC\WinWDM-ndis620-test-" + str(os.getpid())
    reader_program = ("Unicode false\nOutFile \"reader620.exe\"\nRequestExecutionLevel user\nSilentInstall silent\n"
                      "!include \"LogicLib.nsh\"\n!define WITH_NDIS\n"
                      + re.search(r"^!macro Ndis620QueryDWORD .*?^!macroend\n", source, re.M | re.S)[0]
                      + re.search(r"^!macro Ndis620QueryStr .*?^!macroend\n", source, re.M | re.S)[0]
                      + production_reader.replace("i 0x80000002,", "i 0x80000001,")
                      + "Section\n")
    for kind, name in (("DWORD", "Dword"), ("DWORD", "DwordAsText"), ("DWORD", "Absent"), ("DWORD", "DwordLong"),
                       ("DWORD", "DwordShort"), ("Str", "Text"),
                       ("Str", "TextNul"), ("Str", "TextAsDword"), ("Str", "Absent")):
        reader_program += (f'  StrCpy $0 "?"\n  !insertmacro Ndis620ReadValue {kind} $0 "{scratch_key}" "{name}" '
                           f'unread_{kind}{name}\n  unread_{kind}{name}:\n'
                           f'  WriteINIStr "$EXEDIR\\reader620.ini" "{kind}" "{name}" "[$0]"\n')
    reader_program += "SectionEnd\n"
    (scratch / "reader620.nsi").write_text(reader_program, encoding="ascii")
    subprocess.run([makensis, "/V2", "reader620.nsi"], cwd=scratch, env=environment, check=True)
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, scratch_key) as key:
        winreg.SetValueEx(key, "Dword", 0, winreg.REG_DWORD, 2)
        winreg.SetValueEx(key, "DwordAsText", 0, winreg.REG_SZ, "2")
        winreg.SetValueEx(key, "Text", 0, winreg.REG_SZ, "9:ABC")
        winreg.SetValueEx(key, "TextNul", 0, winreg.REG_BINARY, b"9:ABC\0XY\0")
        winreg.SetValueEx(key, "TextAsDword", 0, winreg.REG_DWORD, 9)
    try:
        # REG_BINARY stands in for nothing: the value written as REG_SZ with
        # its bytes, a NUL inside.
        import ctypes
        handle = ctypes.c_void_p()
        advapi = ctypes.windll.advapi32
        expect("the scratch key opens for the fixtures",
               advapi.RegOpenKeyExW(ctypes.c_void_p(0x80000001), scratch_key, 0, 0x20006, ctypes.byref(handle)) == 0)
        try:
            for name, kind, data in ((b"TextNul", 1, b"9:ABC\0XY\0"), (b"DwordLong", 4, b"\2\0\0\0\0\0\0\0"),
                                     (b"DwordShort", 4, b"\2\0")):
                expect(f"the fixture {name} is written", advapi.RegSetValueExA(handle, name, 0, kind, data, len(data)) == 0)
        finally:
            advapi.RegCloseKey(handle)
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, scratch_key) as key:
            for name, kind, size in (("TextNul", winreg.REG_SZ, 9), ("DwordLong", winreg.REG_DWORD, 8),
                                     ("DwordShort", winreg.REG_DWORD, 2)):
                value, found = winreg.QueryValueEx(key, name)
                expect(f"the fixture {name} reads back as written", found == kind)
        (scratch / "reader620.ini").unlink(missing_ok=True)
        subprocess.run([str(scratch / "reader620.exe")], cwd=scratch, env=environment, timeout=60)
        parser = configparser.ConfigParser(interpolation=None)
        parser.optionxform = str
        parser.read(scratch / "reader620.ini", encoding="ascii")
        got = {f"{k}.{n}": parser.get(k, n, fallback="(none)") for k in ("DWORD", "Str")
               for n in parser.options(k) if parser.has_section(k)}
    finally:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, scratch_key)
    case(f"the record reader against the registry: {got}",
         got == {"DWORD.Dword": "[2]", "DWORD.DwordAsText": "[]", "DWORD.Absent": "[]",
                 "DWORD.DwordLong": "[]", "DWORD.DwordShort": "[]",
                 "Str.Text": "[9:ABC]", "Str.TextNul": "[]", "Str.TextAsDword": "[]", "Str.Absent": "[]"})
    # The uninstaller.
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614")
    case("the uninstaller removes the recorded layer and its record",
         out["out"]["errors"] == "0" and not path.exists() and kit_values(out)["Ndis620"] == "")
    drivers = scratch / "sys620" / "drivers"

    def private_names():
        return sorted(p.name for p in drivers.iterdir() if p.name.upper() != "WKNDIS6.SYS")

    # A layer in use on NT: moved to its private name in its folder,
    # its deletion refused there, moved back with its record kept for a retry
    # after the restart; nothing is queued for the restart.
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", fail={"keep": "1"})
    case("the uninstaller keeps a layer in use and its record for a retry after the restart",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer" and not private_names()
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", hold=path)
    case("a layer that cannot be moved to a name of its own keeps the record",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""} and not private_names())
    # The move back failing too: the record names the private name, and the
    # next run puts the layer back.
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", fail={"keep": "1", "back": "1"})
    away = Path(out["kit"].get("Ndis620Away", "") or scratch / "none")
    case("a layer that cannot be moved back stays recorded at its private name",
         out["out"]["errors"] == "1" and not path.exists() and kit_values(out)["Ndis620"] == "3"
         and away.parent == drivers and away.read_bytes() == b"kit layer")
    code, out = run("apply", "0x614")
    case("the next run puts the layer back from its private name",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and not away.exists()
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    # The clean-up run twice (NdisCleanup, then .onInstFailed), its first
    # removal parking the layer: the second does not start another removal
    # over the first, whose record names the layer.
    path = setup("NT4")
    code, out = run("undotwice", "0x614", fail={"keep": "1", "back": "1"})
    away = Path(out["kit"].get("Ndis620Away", "") or scratch / "none")
    case("a second clean-up keeps the first removal's record of the parked layer",
         kit_values(out)["Ndis620"] == "3" and away.parent == drivers and away.read_bytes() == b"kit layer"
         and private_names() == [away.name])
    # A removal whose private name is gone (the layer moved back before the
    # record was set back): the layer's path tells.
    path = setup("NT4", kit={"Ndis620": "3", "Ndis620Id": kit_id, "Ndis620Away": str(drivers / "WKNDIS6.OLD")},
                 layer=b"kit layer")
    code, out = run("apply", "0x614")
    case("a removing record whose private name is gone is settled by the layer's path",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    # A removal stopped with the layer at its private name, a staged name of
    # an earlier placement still recorded beside it: the private name is the
    # one read, and the file at the staged name is left alone.
    path = setup("NT4", kit={"Ndis620": "3", "Ndis620Id": kit_id, "Ndis620Stage": str(ndis_dir / "WKNDIS6.NEW"),
                             "Ndis620Away": str(drivers / "WKNDIS6.OLD")},
                 files=(("sys620/drivers/WKNDIS6.OLD", b"kit layer"), ("kit620/NDIS/WKNDIS6.NEW", b"kit layer")))
    code, out = run("apply", "0x614")
    case("a stopped removal is read from its private name, not from a staged name beside it",
         out["out"]["errors"] == "0" and path.read_bytes() == b"kit layer" and not (drivers / "WKNDIS6.OLD").exists()
         and (ndis_dir / "WKNDIS6.NEW").read_bytes() == b"kit layer"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    # A removal stopped at its private name, the file there replaced before
    # it is put back: the file put back is checked, kept and not recorded.
    path = setup("NT4", kit={"Ndis620": "3", "Ndis620Id": kit_id, "Ndis620Away": str(drivers / "WKNDIS6.OLD")},
                 files=(("sys620/drivers/WKNDIS6.OLD", b"kit layer"),))
    code, out = run("apply", "0x614", fail={"alterback": "1"})
    case("a file put back from the private name is checked before it is recorded",
         out["out"]["errors"] == "1" and path.read_bytes() == b"replaced"
         and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    # A private name holding another file: a file moved away whose move back
    # failed; nothing is decided while it is there.
    path = setup("NT4", kit={"Ndis620": "3", "Ndis620Id": kit_id, "Ndis620Away": str(drivers / "WKNDIS6.OLD")},
                 layer=b"kit layer", files=(("sys620/drivers/WKNDIS6.OLD", b"another file"),))
    code, out = run("uremove", "0x614")
    case("a private name holding another file keeps the record and both files",
         out["out"]["errors"] == "1" and out["out"]["state"] == "?" and path.read_bytes() == b"kit layer"
         and (drivers / "WKNDIS6.OLD").read_bytes() == b"another file" and kit_values(out)["Ndis620"] == "3")
    # A removal stopped before its move (nothing at the private name, which
    # only the move makes): the layer at its path is the kit's.
    path = setup("NT4", kit={"Ndis620": "3", "Ndis620Id": kit_id, "Ndis620Away": str(drivers / "WKNDIS6.OLD")},
                 layer=b"kit layer")
    code, out = run("uremove", "0x614")
    case("a removal stopped before its move removes the layer",
         out["out"]["errors"] == "0" and not path.exists() and kit_values(out)["Ndis620"] == ""
         and not private_names())
    # A removing record naming a private name of another form, or a staged
    # name, is not the kit's: it is forgotten and no file is touched.
    for away_name in ("nsA3.tmp", "WKNDIS6.NEW"):
        path = setup("NT4", kit={"Ndis620": "3", "Ndis620Id": kit_id, "Ndis620Away": str(drivers / away_name)},
                     files=((f"sys620/drivers/{away_name}", b"kit layer"),))
        code, out = run("apply", "0x614")
        case(f"a removing record naming {away_name} touches no file there, its record forgotten",
             (drivers / away_name).read_bytes() == b"kit layer" and out["out"]["errors"] == "0"
             and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2")
    # A file at the private name that no record names: not the kit's, so
    # the removal is not started while it is there.
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer",
                 files=(("sys620/drivers/WKNDIS6.OLD", b"someone's"),))
    code, out = run("uremove", "0x614")
    case("a file at the private name that no record names keeps the layer, its record and that file",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer"
         and (drivers / "WKNDIS6.OLD").read_bytes() == b"someone's"
         and kit_values(out) == {"Ndis620": "2", "Ndis620Id": kit_id, "Ndis620Stage": "", "Ndis620Away": ""})
    # A file put in the layer's place after the check, just before its move:
    # it is checked at the private name, moved back and kept.
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", fail={"alterfrom": "1"})
    case("a replacement put in the layer's place after its check is kept",
         out["out"]["errors"] == "0" and path.read_bytes() == b"replaced" and kit_values(out)["Ndis620"] == ""
         and not private_names())
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("finish", "0x501", fail={"alterfrom": "1"})
    case("and Setup's 5.1 keeps it too",
         out["out"]["errors"] == "0" and path.read_bytes() == b"replaced" and kit_values(out)["Ndis620"] == "")
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", delete={"Ndis620": "1"})
    case("a record that cannot be deleted is reported, naming the private name the layer was deleted at",
         out["out"]["errors"] == "1" and kit_values(out)["Ndis620"] == "3" and not path.exists())
    code, out = run("finish", "0x501")
    case("and the next run forgets it", out["out"]["errors"] == "0" and kit_values(out)["Ndis620"] == "")
    path = setup("WIN95", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", hold=path)
    case("Windows 95 keeps the record of a layer that could not be deleted",
         out["out"]["errors"] == "1" and path.exists() and kit_values(out)["Ndis620"] == "2")
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"x" * (9 << 20))
    code, out = run("uremove", "0x614")
    case("a file too large to hash in the layer's place is not the one recorded: kept, its record forgotten",
         out["out"]["errors"] == "0" and path.stat().st_size == 9 << 20 and kit_values(out)["Ndis620"] == "")
    # Files of 2 GiB and more (made by extending the file, no bytes
    # written): 3 GiB (a low size word read as negative), 4 GiB less one
    # byte (a low word of all ones, GetFileSize's failure value, with no
    # error) and 4 GiB and 9 bytes (a low word equal to the recorded size,
    # its high word making it too large).
    for size, name in (((3 << 30), "3 GiB"), ((4 << 30) - 1, "4 GiB less one byte"),
                       ((4 << 30) + 9, "4 GiB and 9 bytes")):
        path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id})
        with open(path, "wb") as f:
            f.truncate(size)
        try:
            code, out = run("uremove", "0x614")
            case(f"a file of {name} in the layer's place is not the one recorded: kept, its record forgotten",
                 out["out"]["errors"] == "0" and path.stat().st_size == size
                 and kit_values(out)["Ndis620"] == "" and not private_names())
        finally:
            path.unlink(missing_ok=True)
    # A replacement too large to hash put in the layer's place just before
    # its move: checked through the held handle at the private name as
    # too large, so not the one recorded, moved back and kept.
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"kit layer")
    code, out = run("uremove", "0x614", fail={"alterfrom": "large"})
    case("a replacement too large to hash put in the layer's place after its check is kept",
         out["out"]["errors"] == "0" and path.stat().st_size == 9 << 20 and kit_values(out)["Ndis620"] == ""
         and not private_names())
    # Under a discarding record the staged name is the run's whatever it
    # holds, a file too large to hash too: deleted there, then the record.
    for system in ("NT4", "WIN95"):
        stage = ndis_dir / "WKNDIS6.NEW"
        path = setup(system, kit={"Ndis620": "4", "Ndis620Id": kit_id, "Ndis620Stage": str(stage)},
                     files=(("kit620/NDIS/WKNDIS6.NEW", b"x" * (9 << 20)),))
        code, out = run("uremove", "0x614")
        case(f"{system}: a discarding record's staged name holding a file too large to hash is deleted, then the record",
             out["out"]["errors"] == "0" and not stage.exists() and not path.exists()
             and kit_values(out) == {"Ndis620": "", "Ndis620Id": "", "Ndis620Stage": "", "Ndis620Away": ""})
    path = setup("NT4", kit={"Ndis620": "2", "Ndis620Id": kit_id}, layer=b"foreign")
    code, out = run("uremove", "0x614")
    case("the uninstaller keeps a file that is not the one recorded",
         out["out"]["errors"] == "0" and path.read_bytes() == b"foreign" and kit_values(out)["Ndis620"] == "")
    # Removing the NDIS layer resets a 6.20 level the kit saved, and only that.
    for system, kit, host, text, expect_host, expect_ini, name in (
        ("NT4", {"HostService": "1"}, {"NdisMaxLevel": "1556"}, None, "", None, "the kit's service at 6.20"),
        ("NT4", {"HostService": "1"}, {"NdisMaxLevel": "1281"}, None, "1281", None, "the kit's service at 5.1"),
        ("NT4", {}, {"NdisMaxLevel": "1556"}, None, "1556", None, "a service not the kit's"),
        ("WIN95", {"NdisMaxLevelWritten": "6.20"}, {}, "[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "", "", "SYSTEM.INI the kit wrote"),
        ("WIN95R2", {}, {}, "[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "", "6.20", "SYSTEM.INI the kit did not write"),
    ):
        kit = dict(kit, Ndis620="2", Ndis620Id=kit_id)
        path = setup(system, kit=kit, host=host, layer=b"kit layer", system_text=text)
        code, out = run("removereset", "0x614")
        parser = configparser.ConfigParser(interpolation=None)
        parser.optionxform = str
        if system_ini.exists():
            parser.read(system_ini, encoding="ascii")
        level = parser.get("WINWDM", "NdisMaxLevel", fallback="")
        case(f"removing the NDIS layer, {name}",
             out["out"]["errors"] == "0" and not path.exists() and kit_values(out)["Ndis620"] == ""
             and out["host"].get("NdisMaxLevel", "") == expect_host
             and (expect_ini is None or level == expect_ini))
    for text, marker, name in (
        (None, "", "an entry already gone (an earlier run's deletion) takes the marker on the retry"),
        ("[WINWDM]\r\nNdisMaxLevel=5.1\r\n", "6.20", "an entry of another level keeps the marker"),
    ):
        path = setup("WIN95", kit={"NdisMaxLevelWritten": "6.20", "Ndis620": "2", "Ndis620Id": kit_id},
                     layer=b"kit layer", system_text=text if text else "[WINWDM]\r\n")
        code, out = run("removereset", "0x614")
        case(f"Windows 95: removing the NDIS layer, {name}",
             out["out"]["errors"] == "0" and out["kit"].get("NdisMaxLevelWritten", "") == marker
             and not path.exists())
    # Uninstall on Windows 95: the kit's record holds the text Setup wrote;
    # the entry goes only while it holds that text, and the record after it,
    # so that an Uninstall stopped between the two, and an entry of another
    # text written before the retry, keeps that entry (record 0117).
    for kit, text, expect_ini, expect_marker, stopped, name in (
        ({"NdisMaxLevelWritten": "6.20"}, "[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "", "", "",
         "the entry the kit wrote goes, then its record"),
        ({"NdisMaxLevelWritten": "6.20"}, "[WINWDM]\r\n", "", "", "",
         "a retry after a stop between the entry and its record takes the record"),
        ({"NdisMaxLevelWritten": "6.20"}, "[WINWDM]\r\nNdisMaxLevel=5.1\r\n", "5.1", "", "",
         "a retry finding an entry of another text written since keeps it and takes the record"),
        ({"NdisMaxLevelWritten": "5.1"}, "[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "6.20", "", "",
         "an entry of another text than the one recorded is kept"),
        ({}, "[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "6.20", "", "", "an entry with no record is kept"),
        ({"NdisMaxLevelWritten": "6.20|5.1"}, "[WINWDM]\r\nNdisMaxLevel=6.20\r\n", "", "", "",
         "an entry of either text of a change in progress goes"),
        ({"NdisMaxLevelWritten": "6.20|5.1"}, "[WINWDM]\r\nNdisMaxLevel=5.1\r\n", "", "", "",
         "an entry of the new text of a change in progress goes"),
        ({"NdisMaxLevelWritten": "6.20|5.1"}, "[WINWDM]\r\nNdisMaxLevel=5.0\r\n", "5.0", "", "",
         "an entry of a third text is kept"),
        ({"NdisMaxLevelWritten": "6.20|5.1"}, "[WINWDM]\r\nNdisMaxLevel=6.20|5.1\r\n", "6.20|5.1", "", "",
         "an entry holding the record's joined text is kept"),
    ):
        setup("WIN95", kit=kit, system_text=text)
        code, out = run("un95level", "0x614")
        case(f"Windows 95 Uninstall: {name}",
             out["out"].get("stopped", "") == stopped and ini_level() == expect_ini
             and (out["kit"].get("NdisMaxLevelWritten") == expect_marker if expect_marker
                  else "NdisMaxLevelWritten" not in out["kit"]))
    # Windows 95 maintenance from 6.20 to 5.1 stopped once the record names
    # both texts and before the entry is written: the 6.20 entry it leaves is
    # still the kit's, so that removing the NDIS component resets it.
    path = setup("WIN95", kit={"NdisMaxLevelWritten": "6.20", "Ndis620": "2", "Ndis620Id": kit_id},
                 layer=b"kit layer", system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    code, out = run("entry", "0x501", fail={"stopmarker": "1"})
    case("Windows 95: maintenance stopped before the entry is written records both texts",
         out["kit"].get("NdisMaxLevelWritten", "") == "6.20|5.1" and ini_level() == "6.20")
    code, out = run("entry", "0x500", fail={"stopmarker": "1"})
    case("a second maintenance stopped at the same point records only the entry it owns and the new text",
         out["kit"].get("NdisMaxLevelWritten", "") == "6.20|5.0" and ini_level() == "6.20")
    code, out = run("removereset", "0x614")
    case("and removing the NDIS component then resets the 6.20 entry and takes the record",
         out["out"]["errors"] == "0" and ini_level() == "" and "NdisMaxLevelWritten" not in out["kit"]
         and not path.exists())
    # An entry of the text chosen that Setup did not write (a first
    # installation keeps it, unowned): maintenance with 6.20 again leaves it
    # unowned and writes nothing, so that a run stopped there, and then
    # Uninstall, keep it.
    path = setup("WIN95", kit={"Ndis620": "2", "Ndis620Id": kit_id},
                 layer=b"kit layer", system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    code, out = run("entry", "0x614", fail={"stopmarker": "1"})
    case("Windows 95: maintenance with 6.20 over an unowned 6.20 entry records nothing",
         out["kit"].get("NdisMaxLevelWritten", "") == "" and ini_level() == "6.20")
    code, out = run("un95level", "0x614")
    case("and Uninstall keeps that entry", ini_level() == "6.20" and out["out"].get("stopped", "") != "1")
    path = setup("WIN95", kit={"NdisMaxLevelWritten": "6.20", "Ndis620": "2", "Ndis620Id": kit_id},
                 layer=b"kit layer", system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    code, out = run("entry", "0x501")
    case("Windows 95: maintenance from 6.20 to 5.1 leaves the record naming 5.1 alone",
         out["kit"].get("NdisMaxLevelWritten", "") == "5.1" and ini_level() == "5.1")
    # A record whose identity is not of the kit's form proves nothing: a
    # file at the staged name it names is left alone, and the record goes.
    path = setup("NT4", kit={"Ndis620": "4", "Ndis620Id": "garbage", "Ndis620Stage": str(stage)},
                 files=(("kit620/NDIS/WKNDIS6.NEW", b"someone's file"),))
    code, out = run("apply", "0x614")
    case("a discarding record whose identity is not of the kit's form deletes nothing",
         stage.read_bytes() == b"someone's file" and kit_values(out)["Ndis620Id"] in ("", kit_id))
    # A deletion of the entry that fails stops it, the entry and the record kept.
    setup("WIN95", kit={"NdisMaxLevelWritten": "6.20"}, system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    os.chmod(system_ini, stat.S_IREAD)
    try:
        code, out = run("un95level", "0x614")
    finally:
        os.chmod(system_ini, stat.S_IREAD | stat.S_IWRITE)
    case("Windows 95 Uninstall: an entry that cannot be deleted stops it, the entry and the record kept",
         out["out"].get("stopped", "") == "1" and ini_level() == "6.20"
         and out["kit"].get("NdisMaxLevelWritten", "") == "6.20")
    setup("WIN95", kit={"NdisMaxLevelWritten": "6.20"}, system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    code, out = run("un95level", "0x614", unreadable=("NdisMaxLevelWritten",))
    case("Windows 95 Uninstall: a record that cannot be read stops it, the entry and the record kept",
         out["out"].get("stopped", "") == "1" and ini_level() == "6.20"
         and out["kit"].get("NdisMaxLevelWritten", "") == "6.20")
    setup("WIN95", kit={"NdisMaxLevelWritten": "6.20"})
    code, out = run("un95level", "0x614")
    case("Windows 95 Uninstall: SYSTEM.INI that cannot be read stops it, the record kept",
         out["out"].get("stopped", "") == "1" and out["kit"].get("NdisMaxLevelWritten", "") == "6.20")
    path = setup("NT4", kit={"HostService": "1", "Ndis620": "2", "Ndis620Id": kit_id},
                 host={"NdisMaxLevel": "1556"}, layer=b"kit layer")
    code, out = run("removereset", "0x614", unreadable=("NdisMaxLevel",))
    # The harness's IfErrors after the reset clears the flag; the removal
    # not reached shows the stop (no layer path named).
    case("removing the NDIS layer with the level unreadable keeps the level, the layer and its record",
         out["out"]["file"] == "" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"].get("NdisMaxLevel", "") == "1556")
    path = setup("WIN95", kit={"NdisMaxLevelWritten": "6.20", "Ndis620": "2", "Ndis620Id": kit_id},
                 layer=b"kit layer", system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    code, out = run("removereset", "0x614", unreadable=("NdisMaxLevelWritten",))
    case("Windows 95: removing the NDIS layer with its record unreadable keeps 6.20 and the layer",
         out["out"]["file"] == "" and path.read_bytes() == b"kit layer" and ini_level() == "6.20")
    path = setup("NT4", kit={"HostService": "1", "Ndis620": "2", "Ndis620Id": kit_id},
                 host={"NdisMaxLevel": "1556"}, layer=b"kit layer")
    code, out = run("removereset", "0x614", hold=path)
    case("removing the NDIS layer resets 6.20 first, the layer in use staying recorded",
         out["out"]["errors"] == "1" and path.read_bytes() == b"kit layer" and kit_values(out)["Ndis620"] == "2"
         and out["host"].get("NdisMaxLevel", "") == "")
    for fault in ("rollback-cap", "undo", None):
        path = setup("NT4", host={"NdisMaxLevel": "0x614"},
                     files=(("kit620/NDIS/WKNDIS.TMP", b"scratch"),
                            ("kit620/NDIS/OEMSETUP.INF", b"foreign")))
        _, out = run("rollback-parent", "0x614", fail={fault: "1"} if fault else None)
        case(f"rollback keeps the NDIS parent if the 6.20 ceiling or layer stays ({fault})",
             out["out"].get("parent-removed", "") == ("" if fault else "1")
             and path.exists() == bool(fault)
             and out["out"]["errors"] == ("1" if fault else "0")
             and not (ndis_dir / "WKNDIS.TMP").exists()
             and (ndis_dir / "OEMSETUP.INF").read_bytes() == b"foreign"
             and kit_values(out)["Ndis620"] == ("2" if fault else "")
             and out["host"].get("NdisMaxLevel", "") == ("0x614" if fault == "rollback-cap" else ""))
    path = setup("WIN95", kit={"NdisMaxLevelWritten": "6.20"},
                 system_text="[WINWDM]\r\nNdisMaxLevel=6.20\r\n")
    _, out = run("rollback-parent", "0x614", delete={"NdisMaxLevelWritten": "1"})
    case("a failed Windows 95 record deletion reports failure after undoing the layer and parent",
         out["out"]["errors"] == "1" and out["out"].get("parent-removed") == "1"
         and not path.exists() and kit_values(out)["Ndis620"] == "" and ini_level() == ""
         and out["kit"].get("NdisMaxLevelWritten") == "6.20")
    print(f"DESKTOP Setup NDIS 6.20 layer: {count} placement, recovery, removal and level cases passed")


def ndis51_cases(scratch, environment, makensis, source):
    ini = scratch / "ndis51.ini"
    trace = scratch / "ndis51.trace"
    outcome = scratch / "ndis51.outcome"
    log = scratch / "WINWDM-Setup.log"
    kit = scratch / "ndis51-kit"
    nt_major = {"NT351": 3, "NT4": 4, "WIN2000": 5, "WINXP": 5, "WIN2003": 5, "WIN98": 0}

    def build(mode, variant):
        program = NDIS51_HEADER + ndis51_program(variant) + function(variant, "AppendSetupLog")
        if mode == "setup":
            program += NDIS51_SETUP
        else:
            if mode == "remove":
                program += r"""
!include "Sections.nsh"
!define WITH_NDIS
Var InstalledNdis
Var InstalledWpa
Section /o "NDIS" SecNdis
SectionEnd
"""
            if "!macro Ndis51CheckState " in variant:
                program += '\n!insertmacro Ndis51CheckState ""\n'
            program += '\nSection\n  ReadINIStr $R4 "$EXEDIR\\ndis51.ini" "kit" "system"\n'
            program += '  ReadINIStr $Wdm600Machine "$EXEDIR\\ndis51.ini" "kit" "wdm600machine"\n'
            program += '  StrCpy $INSTDIR "$EXEDIR\\ndis51-kit"\n'
            if mode == "remove":
                program += r"""
  ReadINIStr $InstalledNdis "$EXEDIR\ndis51.ini" "kit" "InstalledNdis"
  ReadINIStr $0 "$EXEDIR\ndis51.ini" "kit" "selected"
  ${If} $0 == 1
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
  Call RemoveDeselectedComponents
"""
            else:
                section = variant.split('Section "Uninstall"', 1)[1].split("SectionEnd", 1)[0]
                block = re.search(r'^!ifdef WITH_NDIS\n(?:  \$\{If\} \$\{IsNT\}\n.*?  \$\{EndIf\}\n)?'
                                  r'(  \$\{If\} [^\n]+\n'
                                  # The WDM 6.00 machine's early state check
                                  # (an XP or later system with no NDIS 5.1
                                  # state left skips the transaction).
                                  r'(?:    \$\{If\} \$Wdm600Machine != ""\n'
                                  r'    \$\{AndIfNot\} \$\{IsWin2000\}\n'
                                  r'      Call un\.Ndis51CheckState\n'
                                  r'      StrCmp \$2 0 ndis51_uninstall_done\n'
                                  r'    \$\{EndIf\}\n)?'
                                  r'    ; Keep the removal mutex[^\n]*\n.*?)^!endif',
                                  section, re.M | re.S)
                if block is None:
                    raise RuntimeError("Missing DESKTOP uninstaller NDIS block")
                program += r"""  ReadINIStr $R5 "$EXEDIR\ndis51.ini" "kit" "ntmajor"
"""
                program += ndis51_stub(block.group(1).replace(
                    "Call un.Ndis51CheckState", "Call Ndis51CheckState"))
                cleanup = variant.split("!macro RemoveKitRecords\n", 1)[1].split("!macroend", 1)[0]
                state_deletes = re.findall(
                    r'(?m)^  DeleteRegValue HKLM "\$\{ARP\}" "Ndis51\w*"$', cleanup)
                program += ndis51_stub("\n".join(state_deletes) + "\n")
                program += r"""  Delete "$INSTDIR\HOST\HOSTCTL.EXE"
  RMDir "$INSTDIR\HOST"
  RMDir /REBOOTOK "$INSTDIR"
"""
            program += (r'  WriteINIStr "$EXEDIR\ndis51.outcome" "outcome" "continued" "1"'
                        + "\nSectionEnd\n")
            if mode == "remove":
                program += NDIS51_REMOVAL_STUBS
                deselect = function(variant, "RemoveDeselectedComponents")
                # Exercise the NDIS component branches in this NT fixture.
                desel_ndis = deselect.split("!ifdef WITH_NDIS\n", 1)[1]
                # Up to the end of the NDIS removal block; the WDM 6.00 and
                # 1.20 branches after it are outside this fixture.
                removal = desel_ndis.index("    Call RemoveInstalledNdis\n")
                desel_ndis = desel_ndis[:desel_ndis.index("\n!endif\n", removal) + len("\n!endif")]
                # The 98 SE and Me own KMDF removal (record 0146) is outside this
                # NT fixture; setup_kmdf98_test checks it and its order.
                k98 = desel_ndis.index("  ; The 98-family own KMDF needs")
                desel_ndis = desel_ndis[:k98] + desel_ndis[desel_ndis.index("!ifdef WITH_WPA\n", k98):]
                program += ('Function RemoveDeselectedComponents\n  SetOutPath "$INSTDIR"\n!ifdef WITH_NDIS\n'
                            + desel_ndis + "\nFunctionEnd\n")
                program += ndis51_stub(function(variant, "CheckNdisRemoval"))
                program += ndis51_stub(function(variant, "RemoveInstalledNdis"))
                # Removing NDIS takes the NDIS 6.20 layer too and resets a
                # 6.20 level (record 0117); ndis620_cases runs both.
                program += ("Function Ndis620Remove\n  ClearErrors\nFunctionEnd\n"
                            "Function Ndis620ResetLevel\n  ClearErrors\nFunctionEnd\n"
                            "Function RemoveNdis95Time\n  ClearErrors\nFunctionEnd\n")
        (scratch / "ndis51-test.nsi").write_text(program, encoding="ascii")
        result = subprocess.run([makensis, "/V2", "ndis51-test.nsi"], cwd=scratch,
                                env=environment, capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(f"DESKTOP {mode} transaction test did not compile:\n"
                               f"{result.stdout}{result.stderr}")

    (scratch / "scan-helper.bin").write_bytes(b"kit HOSTCTL")

    def run(mode, state, code=0, hostctl=True):
        ini.write_text(state + f"\n[results]\ntransact={code}\n", encoding="ascii")
        for path in (trace, outcome, log):
            path.unlink(missing_ok=True)
        if mode != "setup":
            kit.mkdir(exist_ok=True)
            host = kit / "HOST"
            executable = host / "HOSTCTL.EXE"
            if hostctl:
                host.mkdir(exist_ok=True)
                executable.touch()
            else:
                executable.unlink(missing_ok=True)
                if host.exists():
                    host.rmdir()
        result = subprocess.run([str(scratch / "ndis51-test.exe"), "/S"],
                                cwd=scratch, env=environment, timeout=15)
        calls = trace.read_text(encoding="ascii").splitlines() if trace.exists() else []
        lines = outcome.read_text(encoding="ascii").splitlines() if outcome.exists() else []
        observed = dict(line.split("=", 1) for line in lines if "=" in line)
        if mode == "setup" and any(call.startswith("ndis51 transact ") for call in calls):
            status = "could not start" if code == "missing" else f"exit code {code}"
            logged = log.read_text(encoding="ascii") if log.exists() else ""
            if not any("transact" in line and status in line for line in logged.splitlines()):
                raise AssertionError(f"{mode} did not log transact {status}: {logged!r}")
        return result.returncode, calls, observed

    def check_log(operation, label, code, called):
        lines = log.read_text(encoding="ascii").splitlines() if log.exists() else []
        status = "could not start" if code == "missing" else f"exit code {code}"
        expected = [f"NDIS 5.1 transact {operation} {label}: {event}."
                    for event in ("starting", status)] if called else []
        if lines != expected:
            raise AssertionError(f"{operation} log got {lines!r}, expected {expected!r}")

    def check_pending(pending):
        if pending and f"Ndis51Pending={pending}" not in ini.read_text(encoding="ascii").splitlines():
            raise AssertionError(f"The pending journal for {pending} was removed")

    def setup(service, adopt, route, level, code, arguments, status, flags, message="",
              pending="", owner="OTHER", log_name=""):
        state = (f"[kit]\nNdis51Service={owner}\nNdis51Pending={pending}\n"
                 f"[setup]\nservice={service}\nadopt={adopt}\n"
                 f"route={route}\nrequested={'5.1' if level else ''}\nvalue={level}\n")
        actual = run("setup", state, code)
        observed = {"setup": flags}
        if message:
            observed["message"] = message
        # HOSTCTL is given the machine-wide level Setup selected; it sets it
        # under the transaction lock (record 0044, section 3.2.1).
        expected = status, ["ndis51 transact " + arguments + f" level {1 if level == '0x501' else 0}"], observed
        if actual != expected:
            raise AssertionError(f"Setup {arguments}, HOSTCTL {code}: got {actual!r}, expected {expected!r}")
        if code != 0:
            check_pending(pending)
        if log_name:
            lines = log.read_text(encoding="ascii").splitlines()
            for event in ("starting", f"exit code {code}"):
                if f"NDIS 5.1 transact recover {log_name}: {event}." not in lines:
                    raise AssertionError(f"Setup recover did not log {log_name!r} for {event}: {lines!r}")

    def uninstall(system, service, pending, code, message="", installed=1, mutex=1, ndis51=True,
                  hostctl=True, extra=None, failed_query=""):
        state = f"[kit]\nsystem={system}\nntmajor={nt_major[system]}\nmutex={mutex}\n"
        records = {"Ndis51": installed, "Ndis51Service": service}
        if pending:
            records.update(zip(NDIS51_JOURNAL_VALUES, (pending, "release", "1281", "3", "WKN51K.SYS", "copy-id", "-")))
        records.update(extra or {})
        records = {key: value for key, value in records.items() if value is not None}
        state += registry_state(records, failed_query)
        actual = run("uninstall", state, code, hostctl)
        calls = ["removal mutex"] if ndis51 else []
        called = ndis51 and mutex and hostctl
        if called:
            calls.append("ndis51 transact uninstall")
        expected = (2 if message else 0), calls, {"message": message} if message else {"continued": "1"}
        if actual != expected:
            raise AssertionError(f"Uninstall {system} {service!r}/{pending!r}, HOSTCTL {code}: "
                                 f"got {actual!r}, expected {expected!r}")
        if kit.exists() != bool(message):
            raise AssertionError(f"Uninstall {system}, HOSTCTL {code}: unexpected kit removal state")
        if message:
            check_records(records)
        else:
            check_records({}, NDIS51_JOURNAL_VALUES + ("Ndis51Service", "Ndis51", "Ndis51K"))
        check_log("uninstall", service or pending or "(all services)", code, called)

    def registry_state(records, failed_query):
        present = "".join(f"{key}=1\n" for key in records)
        errors = f"{failed_query}=5\n" if failed_query else ""
        return ("".join(f"{key}={value}\n" for key, value in records.items())
                + f"[present]\n{present}[query_errors]\n{errors}")

    def check_records(retained, removed=()):
        lines = ini.read_text(encoding="ascii").split("[present]", 1)[0].splitlines()
        for key, value in retained.items():
            if f"{key}={value}" not in lines:
                raise AssertionError(f"The NDIS 5.1 record {key}={value} was removed")
        for key in removed:
            if any(line.startswith(key + "=") for line in lines):
                raise AssertionError(f"The NDIS 5.1 record {key} was kept")

    def remove(pending, code, message="", installed=1, mutex=1, hostctl=True,
               interleave=False, k_mark=1, extra=None, failed_query="", extract_error=0,
               installed_component=1, selected=0):
        records = {"Ndis51Pending": pending, "Ndis51": installed, "Ndis51K": k_mark,
                   **(extra or {})}
        state = (f"[kit]\nsystem=WIN2000\nmutex={mutex}\ninterleave={int(interleave)}\n"
                 f"extract_error={extract_error}\nInstalledNdis={installed_component}\nselected={selected}\n")
        records = {key: value for key, value in records.items() if value is not None}
        state += registry_state(records, failed_query)
        status, calls, observed = run("remove", state, code, hostctl)
        removing = installed_component and not selected
        expected_calls = ["removal mutex"] if removing else []
        called = removing and mutex and hostctl and not extract_error
        if called:
            expected_calls.append("ndis51 transact scan")
        if removing and not message:
            if interleave:
                expected_calls.append("concurrent adoption refused")
            expected_calls.extend("delete WKN51" + suffix + ".SYS" for suffix in ("", "U"))
            if k_mark == 1:
                expected_calls.append("delete WKN51K.SYS")
        calls = ["delete " + Path(call[7:]).name if call.startswith("delete ") else call
                 for call in calls]
        actual = status, calls, observed
        expected = (2 if message else 0), expected_calls, {"message": message} if message else {"continued": "1"}
        if actual != expected:
            raise AssertionError(f"Remove NDIS, records {records!r}, query error {failed_query!r}, "
                                 f"HOSTCTL {code}: got {actual!r}, expected {expected!r}")
        check_log("scan", pending or "(all services)", code, called)
        if message or not removing:
            check_records(records)
        if not kit.exists():
            raise AssertionError("Component removal removed the kit")

    # Setup's level is the machine-wide report: the adoption gets no level
    # and Setup never asks for a version (record 0044, section 3.2.1).
    adopt = 'adopt "SERVICE"'
    enable = ("Setup could not finish the NDIS 5.1 change for {}. The kit was kept. " +
              RECOVERY_INSTRUCTIONS + "run Setup again.")
    un_enable = ("The uninstaller could not finish the NDIS 5.1 change for {}. The kit was kept. " +
                 RECOVERY_INSTRUCTIONS + "remove the kit again.")
    setup_cases = (
        ("SERVICE", "SERVICE", 1, "0x501", 0, adopt, 0, "0|"),
        ("SERVICE", "SERVICE", 1, "0x500", 0, adopt, 0, "0|"),
        ("SERVICE", "SERVICE", 1, "", 0, adopt, 0, "0|"),
        ("SERVICE", "SERVICE", 0, "0x501", 0, adopt, 0, "0|"),
        ("SERVICE", "", 1, "0x500", 0, "recover", 0, "0|"),
        ("SERVICE", "", 1, "", 0, "recover", 0, "0|"),
        ("", "", 1, "0x501", 0, "recover", 0, "0|"),
        *(("SERVICE", "SERVICE", 1, "0x501", c, adopt, 0, "1|", "", "PENDING")
          for c in (1, 2, "missing")),
        ("SERVICE", "SERVICE", 1, "0x501", 3, adopt, 0, "0|", SETUP_USBD, "PENDING"),
        ("", "", 1, "", 4, "recover", 2, "1|1", enable.format("SERVICE"), "SERVICE", "", "SERVICE"),
        ("", "", 1, "", 4, "recover", 2, "1|1",
         enable.format("the network adapter"),
         "", "", "the network adapter"),
        ("SERVICE", "SERVICE", 1, "0x501", 5, adopt, 2, "1|1",
         "Setup already recorded another service for NDIS 5.1. "
         "To have Setup adopt SERVICE, remove the RDC WinWDM kit first.", "PENDING", ""),
        ("SERVICE", "SERVICE", 1, "0x501", 4, adopt, 2, "1|1", enable.format("SERVICE"), "PENDING"),
        ("SERVICE", "SERVICE", 1, "0x501", 5, adopt, 2, "1|1", SETUP_REFUSED, "PENDING"),
        ("SERVICE", "SERVICE", 1, "0x501", 6, adopt, 2, "1|1", SETUP_BUSY, "PENDING"),
    )
    uninstall_cases = (
        *((system, "SERVICE", "PENDING", code, message)
          for system in ("WIN2000", "WINXP", "WIN2003")
          for code, message in (
              (0, ""), (6, UNINSTALL_BUSY), (4, un_enable.format("SERVICE")), (7, SCAN_BLOCKED),
              *((code, UNINSTALL_KEEP.format(" SERVICE")) for code in (1, 2, 99, "missing")))),
        ("WIN2000", "", "", 0, "", 0),
        ("WIN2000", "SERVICE", "PENDING", 8, UNINSTALL_NATIVE),
        ("WIN2000", "SERVICE", "PENDING", 9, UNINSTALL_NATIVE_UNREAD),
        ("WIN2000", None, "", "missing", "", None, 1, True, False),
        ("WIN2000", "", "", "missing", MISSING_HOSTCTL, None, 1, True, False),
        ("WIN2000", None, "", "missing", MISSING_HOSTCTL, 0, 1, True, False),
        ("WIN2000", None, "", "missing", MISSING_HOSTCTL, 2, 1, True, False),
        ("WIN2000", None, "", "missing", MISSING_HOSTCTL, None, 1, True, False,
         {"Ndis51PendingCopyId": "copy-id"}),
        ("WIN2000", None, "", "missing", MISSING_HOSTCTL, None, 1, True, False,
         None, "Ndis51PendingCopyId"),
        ("WIN2000", None, "", "missing", MISSING_HOSTCTL, None, 1, True, False,
         {"Ndis51K": 1}),
        ("WIN2000", None, "", "missing", MISSING_HOSTCTL, None, 1, True, False,
         {"Ndis51PendingOp": ""}),
        ("WIN2000", "SERVICE", "", "missing", MISSING_HOSTCTL, None, 1, True, False),
        ("WIN2000", None, "PENDING", "missing", MISSING_HOSTCTL, None, 1, True, False),
        ("WIN2000", "", "", 1, UNINSTALL_KEEP.format("")),
        ("WIN2000", "", "", 4, un_enable.format("the NDIS 5.1 miniport")),
        ("WIN2000", "SERVICE", "PENDING", 0, UNINSTALL_KEEP.format(""), 1, 0),
        ("WINXP", "", "PENDING", 4, un_enable.format("PENDING")),
        ("WIN2003", "", "PENDING", 1, UNINSTALL_KEEP.format(" PENDING")),
        ("NT4", "", "", 2, "", 0, 0, False),
        ("NT351", "", "", 2, "", 0, 0, False),
        ("WIN98", "", "", 2, "", 0, 0, False),
    )
    removal_cases = (
        ("", 0, "", 1, 1, True, True),
        ("PENDING", 0),
        ("", 0, "", 0),
        ("PENDING", 4, REMOVAL_RECOVERY.format("PENDING")),
        ("", 7, REMOVAL_BLOCKED),
        ("", 4, REMOVAL_RECOVERY.format("the NDIS 5.1 miniport")),
        ("PENDING", 6, SETUP_BUSY),
        ("PENDING", 2, REMOVAL_UNSUPPORTED),
        *(("PENDING", code, REMOVAL_BLOCKED) for code in (1, 3, 5, 99, "missing")),
        (None, "missing", "", None, 1, False, False, None),
        (None, "missing", MISSING_HOSTCTL, 0, 1, False, False, None),
        (None, "missing", MISSING_HOSTCTL, 2, 1, False, False, None),
        ("PENDING", "missing", MISSING_HOSTCTL, None, 1, False, False, None),
        (None, "missing", MISSING_HOSTCTL, None, 1, False, False, 0),
        (None, "missing", MISSING_HOSTCTL, None, 1, False, False, None, {"Ndis51Service": ""}),
        (None, "missing", MISSING_HOSTCTL, None, 1, False, False, None, {"Ndis51PendingOp": ""}),
        (None, "missing", MISSING_HOSTCTL, None, 1, False, False, None, {"Ndis51PendingCopyId": "copy-id"}),
        (None, "missing", MISSING_HOSTCTL, None, 1, False, False, None, None, "Ndis51PendingCopyId"),
        ("", 0, REMOVAL_BLOCKED, 1, 1, True, False, 1, None, "", 1),
        ("", 0, REMOVAL_BLOCKED, 1, 0),
        ("", 7, "", 1, 1, True, False, 1, None, "", 0, 0),
        ("", 7, "", 1, 1, True, False, 1, None, "", 0, 1, 1),
    )
    failures = []
    for mode, check, cases in (("setup", setup, setup_cases), ("uninstall", uninstall, uninstall_cases),
                               ("remove", remove, removal_cases)):
        build(mode, source)
        failed = 0
        for case in cases:
            try:
                check(*case)
            except AssertionError as error:
                failures.append(str(error))
                failed += 1
        print(f"DESKTOP NDIS51 {mode}: {len(cases) - failed}/{len(cases)} runtime cases passed")
    if failures:
        raise AssertionError("\n" + "\n".join(failures))

    read_pending = '    ReadRegStr $3 HKLM "${ARP}" "Ndis51Pending"'
    def altered(old, new):
        if old not in source:
            raise RuntimeError(f"DESKTOP NDIS51: missing altered-copy anchor {old!r}")
        return source.replace(old, new, 1)

    pending_xp = next(c for c in uninstall_cases if c[:3] == ("WINXP", "", "PENDING"))
    mutex_block = (MUTEX_CALL + "\n    StrCpy $Ndis51RemovalMutex $9"
                   "\n    StrCmp $Ndis51RemovalMutex 0 ndis51_mutex_failed")
    removal = function(source, "CheckNdisRemoval")
    remove_mutex = mutex_block.replace("ndis51_mutex_failed", "scan_blocked")

    def altered_removal(old, new):
        if old not in removal:
            raise RuntimeError(f"DESKTOP NDIS51 removal: missing altered-copy anchor {old!r}")
        return altered(removal, removal.replace(old, new, 1))

    for label, mode, variant, check, case in (
        ("removal mutex moved after scan", "remove",
         altered(removal, removal.replace(remove_mutex + "\n    ", "", 1)
                 .replace(SCAN_CALL, SCAN_CALL + "\n    " + remove_mutex, 1)), remove, removal_cases[0]),
        ("removal mutex dropped", "remove",
         altered_removal(MUTEX_CALL, "StrCpy $9 1"), remove, removal_cases[0]),
        ("removal mutex closed after scan", "remove",
         altered_removal(SCAN_CALL, SCAN_CALL + "\n    "
                         "System::Call 'kernel32::CloseHandle(i $Ndis51RemovalMutex)'"),
         remove, removal_cases[0]),
        ("scan uses the installed helper", "remove",
         altered_removal(SCAN_CALL, INSTALLED_SCAN_CALL), remove, removal_cases[0]),
        *((label, mode, altered(old, new), check, next(c for c in cases if marker in c))
          for mode, check, cases in (("remove", remove, removal_cases), ("uninstall", uninstall, uninstall_cases))
          for label, old, new, marker in (
              ("identity is ignored", '!insertmacro Ndis51QueryEmpty "Ndis51PendingCopyId"', "",
               {"Ndis51PendingCopyId": "copy-id"}),
              ("query error looks absent", "StrCmp $3 2 0 close",
               "StrCmp $3 5 +2\n  StrCmp $3 2 0 close", "Ndis51PendingCopyId"))),
        ("old inuse call returns", "remove",
         altered_removal(SCAN_CALL, SCAN_CALL.replace("transact scan", "inuse")), remove, removal_cases[0]),
        ("exit 4 continues", "remove",
         altered_removal("StrCmp $1 4 removal_recovery", "StrCmp $1 4 done"), remove, removal_cases[3]),
        ("exit 7 continues", "remove",
         altered_removal("StrCmp $1 7 scan_blocked", "StrCmp $1 7 done"), remove, removal_cases[4]),
        *(("cleanup leaves " + value, "uninstall",
           altered(f'  DeleteRegValue HKLM "${{ARP}}" "{value}"\n', ""), uninstall, uninstall_cases[0])
          for value in NDIS51_JOURNAL_VALUES),
        ("exit 4 continues", "uninstall",
         altered("StrCmp $1 4 ndis51_recovery", "StrCmp $1 4 ndis51_uninstall_done"), uninstall, uninstall_cases[2]),
        ("removal mutex moved after ExecWait", "uninstall",
         altered(mutex_block, "").replace(UNINSTALL_CALL, UNINSTALL_CALL + "\n    " + mutex_block, 1), uninstall, uninstall_cases[0]),
        ("uninstall transaction runs on all NT", "uninstall",
         altered('  ${If} ${AtLeastWin2000}\n    ${If} $Wdm600Machine != ""',
                 '  ${If} ${IsNT}\n    ${If} $Wdm600Machine != ""'),
         uninstall, next(c for c in uninstall_cases if c[0] == "NT4")),
        ("removal mutex dropped", "uninstall", altered(MUTEX_CALL, "StrCpy $9 1"), uninstall, uninstall_cases[0]),
        ("old inuse call returns", "uninstall",
         altered(UNINSTALL_CALL, UNINSTALL_CALL + "\n    " + UNINSTALL_CALL.replace("transact uninstall", "inuse")),
         uninstall, uninstall_cases[0]),
        ("pending is only read on 2000", "uninstall",
         altered(read_pending, "    ${If} ${IsWin2000}\n" + read_pending + "\n    ${EndIf}"), uninstall, pending_xp),
        ("pending is deleted before transact", "uninstall",
         altered(read_pending, read_pending + '\n    DeleteRegValue HKLM "${ARP}" "Ndis51Pending"'),
         uninstall, uninstall_cases[2]),
        ("exit 4 succeeds", "setup",
         altered("StrCmp $0 4 recovery", "StrCmp $0 4 done"), setup, setup_cases[-3]),
        ("exit 4 drops the keep flag", "setup",
         altered('    StrCpy $Ndis51Kept "1"\n    SetErrorLevel 2', '    SetErrorLevel 2'), setup, setup_cases[-3]),
        ("exit 5 succeeds", "setup",
         altered("StrCmp $0 5 refused", "StrCmp $0 5 done"), setup, setup_cases[-2]),
        ("busy is reported as release failure", "uninstall",
         altered(UNINSTALL_BUSY, UNINSTALL_KEEP.format(" $6")), uninstall, uninstall_cases[1]),
        ("old missing helper message", "uninstall",
         altered(MISSING_HOSTCTL, UNINSTALL_KEEP.format("")), uninstall,
         next(c for c in uninstall_cases if MISSING_HOSTCTL in c)),
        ("old missing helper message", "remove",
         altered_removal(MISSING_HOSTCTL, REMOVAL_BLOCKED), remove,
         next(c for c in removal_cases if MISSING_HOSTCTL in c)),
    ):
        build(mode, variant)
        try:
            check(*case)
        except AssertionError:
            print(f"DESKTOP NDIS51 {mode} altered copy caught: {label}")
        else:
            raise RuntimeError(f"DESKTOP {mode}: altered copy not caught: {label}")
    for path in (ini, trace, outcome, log):
        path.unlink(missing_ok=True)

PARENT_IMAGE = b"this kit's NDIS layer"
NDIS_KIT = (
    ("ndis-inf.bin", "OEMSETUP.INF", b"[kit inf]"),
    ("ndis3.bin", "WKNDIS3.SYS", b"kit NT 3 adapter"),
    ("ndis31.bin", "WKNDIS31.SYS", b"kit NT 3.1 adapter"),
)


def kmdf_level_page(makensis, compile_only=False):
    """Probe the real NT 4.0 levels page before it enters its message loop."""
    levels = (INSTALLER / "setup_levels.nsh").read_text(encoding="ascii")
    kmdf = (INSTALLER / "setup_kmdf.nsh").read_text(encoding="ascii")
    target = function(levels, "TargetPage")
    label = '  Pop $0\n  ${NSD_CreateGroupBox} 0 91u 100% 49u "NDIS level"'
    assert target.count(label) == 1
    target = target.replace(label, label.replace("Pop $0", "Pop $TestWdmReason"))
    target = target.replace("  nsDialogs::Show\n", "  Call ProbeKmdfLevels\n  nsDialogs::Show\n")
    pages = target + "".join(function(levels, name) for name in (
        "ChooseWdm600", "LevelAvailability", "CreateWdm9xChoice", "ToggleApproximate",
        "ChooseNdisLevel", "PlaceNdis620Choice"))
    pages += function(kmdf, "KmdfUpdateLevel600")
    radio_probe = PAGE_PROBE.split("!macro ReadRadios", 1)[0]
    program = r"""Unicode false
Name "KMDF WDM level page test"
OutFile "kmdf-level-page.exe"
RequestExecutionLevel user
!include "MUI2.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "Sections.nsh"
!include "FileFunc.nsh"
!addincludedir "@INSTALLER@"
!include "setup_levels.nsh"
Var TestWdmReason
Var KmdfMsAvail
Var KmdfRequested
Var KmdfOwnArch
Page custom TargetPage
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
Section /o "KMDF" SecKmdf
SectionEnd
Function .onInit
  StrCpy $LevelSystem "NT4"
  !insertmacro LoadLevelPolicy
  StrCpy $Target $DefaultWdm
  StrCpy $NdisLevel $DefaultNdis
  ${GetParameters} $0
  ${GetOptions} $0 "/INSTALLED" $1
  ${If} ${Errors}
    StrCpy $KmdfMsAvail 1
    StrCpy $KmdfRequested "1.9"
    !insertmacro SelectSection ${SecKmdf}
  ${Else}
    StrCpy $KmdfNeedsLevel600 3
  ${EndIf}
FunctionEnd
Function RefreshNdisAvailability
FunctionEnd
@RADIO@
Function ProbeKmdfLevels
  StrCpy $3 ""
  !insertmacro ReadRadio $Wdm0
  !insertmacro ReadRadio $Wdm1
  !insertmacro ReadRadio $Wdm2
  !insertmacro ReadRadio $Wdm3
  !insertmacro ReadRadio $Wdm4
  !insertmacro ReadRadio $ApproxBox
  ${NSD_GetText} $TestWdmReason $0
  FileOpen $1 "$EXEDIR\page.txt" w
  FileWrite $1 "$3$\r$\n$0$\r$\n"
  FileClose $1
  Quit
FunctionEnd
@PAGES@
""".replace("@INSTALLER@", str(INSTALLER)).replace("@RADIO@", radio_probe).replace("@PAGES@", pages)
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="kmdf-level-page-", dir=build) as directory:
        scratch = Path(directory)
        environment = dict(os.environ, TEMP=directory, TMP=directory)
        (scratch / "kmdf-level-page.nsi").write_text(program, encoding="ascii")
        subprocess.run([makensis, "/V2", "kmdf-level-page.nsi"], cwd=scratch,
                       env=environment, check=True)
        if compile_only:
            return
        output = scratch / "page.txt"
        for switches in ([], ["/INSTALLED"]):
            output.unlink(missing_ok=True)
            subprocess.run([str(scratch / "kmdf-level-page.exe"), *switches], cwd=scratch,
                           env=environment, timeout=15, check=True)
            result = output.read_text(encoding="ascii").splitlines()
            want = ["000031", "Microsoft's KMDF requires WDM 6.00."]
            if result != want:
                raise RuntimeError(f"NT4 Microsoft KMDF page {switches}: got {result}, expected {want}")
        print("DESKTOP Setup Microsoft KMDF page: 2 runtime cases passed")


def on_windows(makensis):
    with tempfile.TemporaryDirectory(prefix="desktop-policy-", dir=SRC / "build") as scratch:
        scratch = Path(scratch)
        environment = dict(os.environ, TEMP=str(scratch), TMP=str(scratch))
        for name in ("kit_version.nsh", "setup_level_data.nsh", "setup_system.nsh", "setup_cmdline.nsh"):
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
        label = '    Pop $0\n  ${EndIf}\n  ${NSD_OnClick} $Ndis0'
        if levels.count(label) != 1:
            raise RuntimeError("Missing or ambiguous DESKTOP NDIS note")
        levels = levels.replace(label, label.replace("Pop $0", "Pop $0\n    StrCpy $TestNdisReason $0"))
        source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
        ndis51_registry_cases(scratch, environment, makensis, source)
        ndis51_cases(scratch, environment, makensis, source)
        ndis_only_click_case(scratch, environment, makensis)
        for payload, _, data in NDIS_KIT:
            (scratch / payload).write_bytes(data)
        ndis_repair_cleanup_cases(scratch, environment, makensis, source)
        ndis620_cases(scratch, environment, makensis, source)
        (scratch / "setup_levels.nsh").write_text(
            levels.replace(show, "  Call ProbePage\n" + show), encoding="ascii")
        (scratch / "plan.nsi").write_text(policy_program(), encoding="ascii")
        (scratch / "wdmhost.bin").write_bytes(b"kit host")
        (scratch / "ndis-parent.bin").write_bytes(PARENT_IMAGE)
        (scratch / "ndis95-parent.bin").write_bytes(b"ndis 95 parent")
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
            # Every system installs the base tools with no add-on: HOSTCTL.EXE
            # at the kit root (record 0145) and RDC INF Converter (record 0111,
            # section 14), the 98 family too.
            want_base = expected is not None
            if base_install.is_file() != want_base:
                raise RuntimeError(f"{system} {switches}: wrong base install result")
        print(f"DESKTOP Setup policy: {len(CASES)} runtime cases passed")
        # The NT base-only install places the kit-root HOSTCTL.EXE; Uninstall,
        # the base rollback and the native add-on rollback remove it.
        uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
        base = source.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]
        finish = function(source, "FinishNativeAddon")
        if ('Delete /REBOOTOK "$INSTDIR\\HOSTCTL.EXE"' not in uninstall or
                'Delete "$INSTDIR\\HOSTCTL.EXE"' not in base.split("\n  failed:\n", 1)[-1] or
                'Delete /REBOOTOK "$INSTDIR\\HOSTCTL.EXE"' not in finish or
                'File "../build/HOSTCTL.EXE"' not in base):
            raise RuntimeError("DESKTOP kit-root HOSTCTL.EXE is not placed and removed as record 0145 says")
        print("DESKTOP Setup base-only NT install: kit-root HOSTCTL.EXE placed, uninstall and rollback remove it")
        rollback_cases = (
            ("WIN98SE", ["/NDIS"], "0", False),
            ("WIN2000", ["/WDM=1.20"], "0", False),
            ("WIN98", ["/NDIS", "/WPA"], "0", False),
            ("WIN2000", ["/NDIS", "/WDM=1.20"], "1", True),
            ("WIN2000", ["/NDIS"], "retained", True),
            ("WIN2000", ["/NDIS"], "repair-refused", True),
            ("NT4", ["/NDIS"], "0", True),
        )
        for system, switches, result, keep in rollback_cases:
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system,
                    "/TESTRESULT=" + result, *switches]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            kit = scratch / "kit"
            files = (scratch / "registration", kit / "UNINST.EXE", kit / "DESKTOP.VER",
                     kit / "HOST" / "HOSTCTL.EXE")
            if (run.returncode != (0 if keep else 2) or kit.exists() != keep
                    or any(path.is_file() != keep for path in files)):
                raise RuntimeError(f"{system} {switches} {result}: wrong add-on rollback result")
            if keep:
                for path in files:
                    path.unlink()
                (kit / "HOST").rmdir()
                kit.rmdir()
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
            ("", "", "WdmMaxLevel=0x110|Wdm600Files=1|"),
            ("/WDM=1.05", "kept|", "WdmMaxLevel=0x105|Wdm600Files=1|"),
            ("/WDM120", "kept|", "WdmMaxLevel=0x110|WdmApproximate=1|Wdm600Files=1|"),
            ("/WDM120 /WDM=1.20", "kept|", "WdmMaxLevel=0x120|WdmApproximate=1|Wdm600Files=1|"),
            ("/WDM120 /WDM=6.0", None, "WdmApproximate=2|Wdm600Files=1|"),
        )
        for switches, existing, new in wdm_cases:
            for host_made, expected in (("0", existing), ("1", new)):
                wdm_settings.unlink(missing_ok=True)
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4",
                        "/TESTHOSTMADE=" + host_made, *switches.split()]
                base_install.unlink(missing_ok=True)
                run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
                if expected is None:
                    if run.returncode != 2 or base_install.exists() or wdm_settings.exists():
                        raise RuntimeError("Foreign WDMHOST: Setup wrote files or failed to refuse WDM 6.00")
                    continue
                run.check_returncode()
                result = wdm_settings.read_text(encoding="ascii")
                if result != expected + "continued":
                    raise RuntimeError(f"NT 4.0 WDM settings with HostMade={host_made} "
                                       f"and switches {switches!r}: {result}")
        base_install.unlink(missing_ok=True)
        run = subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=NT4",
                              "/TESTHOSTMADE=0", "/NDIS", "/NDISLEVEL=6.20"],
                             cwd=scratch, env=environment, timeout=15)
        if run.returncode != 2 or base_install.exists():
            raise RuntimeError("Foreign WDMHOST: Setup wrote files or failed to refuse NDIS 6.20")
        print(f"DESKTOP Setup NT 4.0 WDM settings: {2 * len(wdm_cases)} runtime cases passed")

        output = scratch / "page.txt"
        fe_gate = json.loads((INSTALLER / "levels.json").read_text(encoding="ascii"))["gates"]["NDIS98FE"][0]
        for system, switches, states, suffixes, after_toggle in PAGE_CASES:
            output.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, *switches.split()]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            if system in ("NT4", "WIN2000"):
                want = [states, *(label + suffix for label, suffix in zip(PAGE_LABELS, suffixes))]
            else:
                default = "Report WDM 1.00" if system.startswith("WIN95") else "Use the system's WDM level"
                captions = WDM9X_CAPTIONS if system.startswith("WIN95") else WDM98_CAPTIONS
                want = [states, default + " (default)", *captions,
                        *(label + suffix for label, suffix in zip(PAGE_LABELS[4:], suffixes))]
            if system in NATIVE_SYSTEMS:
                wdm_reason = WDM600_EXPLANATION
                ndis_note = "Windows' own NDIS 5.0 is the default and needs no RDC WinWDM components."
                if system == "WIN98":
                    if switches == "/TESTNDIS":
                        ndis_note = ("Setup has selected NDIS 5.0. The supplement adds 5.1 functions. "
                                     "See the NDIS guide for the 9 refused imports.")
                    else:
                        ndis_note = "Windows uses its native NDIS 4.1 without the optional 5.0 supplement."
                if system == "WIN2000":
                    # WDM 6.00 is an opt-in on 2000, so $Wdm600Reason is
                    # empty and the caption ends at the first sentence's period.
                    wdm_reason = "WDM 1.20 supplies limited functions for drivers that use the supplement."
                if system in ("WIN98SE", "WINME") and "/NDIS" in switches:
                    ndis_note = (r"Find Net\NNNN from the adapter's Enum Driver value (see the NDIS guide). "
                                 "After Setup, run HOSTCTL ndis51 adopt NNNN.")
                elif system != "WIN98":
                    ndis_note += " Tick the NDIS layer on the previous page to add WKN51's limited NDIS 5.1 driver support."
                if system != "WIN2000":
                    wdm_reason += " On Windows 98 and Me both choices keep the system's WDM level."
                want.extend((NATIVE_CAPTIONS[system], wdm_reason, ndis_note))
            if system == "WIN2000":
                want.extend(("2", "WDM 6.00 (Windows 7) - approximate"))
            if system == "WIN98" and fe_gate == "greyed":
                want[-1] = "Windows uses its native NDIS 4.1. 5.0: excludes drivers using 13 missing imports."
            if system.startswith("WIN95"):
                # With NDIS 6.20 offered there, the note says it raises WDM
                # 1.00 to 6.00 (design record 0117, section 6).
                want.append(WDM600_EXPLANATION + " On Windows 95, time and processor functions are more limited."
                            " With NDIS 6.20, Setup reports WDM 6.00 in place of 1.00.")
            if after_toggle:
                want.append(after_toggle)
            result = output.read_text(encoding="ascii").splitlines()
            if result != want:
                raise RuntimeError(f"{system} page: got {result}, expected {want}")
        print(f"DESKTOP Setup page: {len(PAGE_CASES)} runtime cases passed")

        wpa_page = scratch / "wpa.txt"
        wpa_cases = (
            ("NT4", "/NDIS", "2", "2 off22 off3 on"),
            ("NT4", "/NDIS /NDISLEVEL=5.0", "2", "2 off22 off3 on"),
            ("NT4", "/NDIS /NDISLEVEL=5.0 /WPA", "3", "2 off22 off3 on"),
            ("NT4", "", "0", ""),
            ("NT4", "/TESTMAINT=11 /REMOVE-NDIS", "0", ""),
            ("WIN95", "", "0", ""),
            ("NT4", "/TESTMAINT=11", "3", "removed"),
            ("NT4", "/TESTMAINT=11 /REMOVE-WPA", "2", ""),
            ("NT4", "/TESTMAINT=10 /NDISLEVEL=5.1", "2", "02"),
            ("WIN98", "", "0", ""),
            ("WIN98", "/TESTNDIS", "2", "with supplement"),
            ("WIN98SE", "/NDIS", "2", "222 off"),
            ("WINME", "/NDIS", "2", "222 off"),
            ("WIN2000", "/NDIS", "2", "222 off"),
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

        keep_cases = (
            ("NT4", "/NDIS", "333 on3|0 off"),
            ("WIN98SE", "/NDIS", "333 on3|2 off again"),
            ("WINME", "/NDIS", "333 on3|2 off again"),
            ("WIN2000", "/NDIS", "333 on3|2 off again"),
        )
        for system, switches, expected in keep_cases:
            wpa_page.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/TESTWPA=2", *switches.split()]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = wpa_page.read_text(encoding="ascii")
            if result != expected:
                raise RuntimeError(f"{system} WPA tick kept {switches}: got {result!r}, expected {expected!r}")
        print(f"DESKTOP Setup WPA tick kept: {len(keep_cases)} runtime cases passed")

        for system in ("WIN98SE", "WINME", "WIN2000"):
            wpa_page.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/TESTWPA=3", "/TESTMAINT=11"]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = wpa_page.read_text(encoding="ascii")
            if result != "32 off again":
                raise RuntimeError(f"{system} maintenance WPA after clearing the layer: got {result!r}")
        print("DESKTOP Setup WPA maintenance clear and re-tick: three runtime cases passed")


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
        for case in (stale_key_with_missing_uninstaller_recovers,
                     files_kept_key_lost_reinstalls, recovery_flush_order,
                     ntsvc_recovery_cases, owned_host_repair_settings, receipt_marks_key_loss,
                     recovery_failure_log):
            with tempfile.TemporaryDirectory(dir=scratch) as directory:
                fixture = Path(directory)
                shutil.copyfile(scratch / "plan.exe", fixture / "plan.exe")
                case(fixture, dict(environment, TEMP=directory, TMP=directory))

        winmm95_ini = scratch / "winmm95.ini"
        winmm95_trace = scratch / "winmm95.txt"
        for system, staged, fail, expected in (
            ("WIN95", "1", "", (0, "Commit|")),
            ("WIN95R2", "1", "Commit", (2, "Commit|")),
            ("WIN95R2", "0", "", (0, "RemoveMedia|Aliases|")),
            ("WIN95", "0", "RemoveMedia", (2, "RemoveMedia|")),
            ("WIN98", "1", "", (0, None)),
        ):
            winmm95_trace.unlink(missing_ok=True)
            winmm95_ini.write_text(f"[test]\nStaged={staged}\nFail={fail}\n", encoding="ascii")
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, "/TESTMAINT=00"]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            trace = winmm95_trace.read_text(encoding="ascii") if winmm95_trace.is_file() else None
            if (run.returncode, trace) != expected:
                raise RuntimeError(f"{system} WinMM maintenance: got {(run.returncode, trace)}, expected {expected}")
        winmm95_ini.unlink()
        print("DESKTOP Setup WinMM maintenance: five runtime cases passed")

        kit = scratch / "kit"
        (kit / "WPA").mkdir(parents=True, exist_ok=True)
        (kit / "WPA" / "UNINST.EXE").touch()
        (kit / "UNINST.EXE").touch()
        record = scratch / "record.ini"
        ownership = scratch / "owned.txt"
        records = (
            ("legacy", "", 2, kit, "RDC WinWDM", "0", 0, 1),
            ("current", KIT_VERSION, 0, kit, "RDC WinWDM", "0", 0, 0),
            ("older", "1.2", 0, kit, "RDC WinWDM", "0", 2, 0),
            ("newer", "9.0", 0, kit, "RDC WinWDM", "0", 2, 0),
            ("empty version", "", 0, kit, "RDC WinWDM", "0", 2, 0),
            ("version unreadable", "", 5, kit, "RDC WinWDM", "0", 2, 0),
            ("old name, no version", "", 2, kit, "WINWDM", "0", 2, 0),
            ("old name, current version", KIT_VERSION, 0, kit, "WINWDM", "0", 2, 0),
            ("foreign name", "", 2, kit, "Other", "0", 2, 0),
            ("foreign icon", "", 2, kit, "RDC WinWDM", "1", 2, 0),
            ("wrong folder", "", 2, kit / "WPA", "RDC WinWDM", "0", 2, 0),
            ("missing uninstaller", KIT_VERSION, 0, kit / "missing", "RDC WinWDM", "0", 2, 0),
        )
        record.write_text("[status]\nkey=0\nversion=2\n[kit]\nKmdfFiles=drivers\n", encoding="ascii")
        ownership.unlink(missing_ok=True)
        subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=WIN98SE", "/WDM=6.00"],
                       cwd=scratch, env=environment, timeout=15, check=True)
        if (ownership.read_text(encoding="ascii").split("|")[0] not in ("", "0") or
                "KmdfFiles=drivers" not in record.read_text(encoding="ascii")):
            raise RuntimeError("Setup treated the shared extractor record as an installed kit")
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
                original_record = record.read_bytes()
                ownership.unlink(missing_ok=True)
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system]
                run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
                if run.returncode != status or ownership.exists() != (status == 0):
                    raise RuntimeError(f"{system} {name}: unexpected status {run.returncode}")
                if status == 2 and record.read_bytes() != original_record:
                    raise RuntimeError(f"{system} {name}: refusal changed the installation record")
                if system in NATIVE_SYSTEMS and status == 0:
                    wdm = {"WIN98": "1.00", "WIN98SE": "1.00", "WINME": "1.05",
                           "WIN2000": "1.10"}[system]
                    ndis_level = "5.0" if ndis else ""
                    expected = f"1|{'1' if adopt else ''}|{wdm}|{ndis_level}|{ndis}|1"
                    if ownership.read_text(encoding="ascii") != expected:
                        raise RuntimeError(f"{system} {name}: ownership or levels changed: "
                                           f"{ownership.read_text(encoding='ascii')!r}, expected {expected!r}")
                    if f"DisplayVersion={KIT_VERSION}" not in record.read_text(encoding="ascii"):
                        raise RuntimeError(f"{system} {name}: version marker missing")
                count += 1
        (kit / "NDIS").mkdir(exist_ok=True)
        (kit / "NDIS" / "OEMSETUP.INF").touch()
        ownership_cases = (("", 1), ("0", 1), ("10", 1), ("1", 1), ("", 0), ("1", 0))
        for mark, approximate in ownership_cases:
            contents = (f"[status]\nkey=0\nversion=0\n[kit]\n"
                        f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                        f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\n"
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
        # Design record 0117: the saved level is the level chosen, a placed
        # NDIS 6.20 layer naming it only where an existing WDMHOST service
        # keeps its own settings, and only while it is the one the kit's
        # record names (Ndis620Owned, its answer "owned" here); a 6.20 left
        # saved without the NDIS layer is not carried over to the layer added
        # again with /NDIS alone, and the level chosen is saved.
        level_cases = (
            (True, "1", "0x501", "2", "2", ["/NDIS"], "5.1"),
            (True, "", "0x501", "2", "2", ["/NDIS"], "6.20"),
            (True, "", "0x501", "2", "", ["/NDIS"], "5.1"),
            (True, "1", "0x614", "2", "2", ["/NDIS"], "6.20"),
            (False, "1", "0x614", "", "", ["/NDIS"], ""),
        )
        for installed, mark, saved, record620, owned, switches, current in level_cases:
            inf = kit / "NDIS" / "OEMSETUP.INF"
            if installed:
                inf.touch()
            else:
                inf.unlink(missing_ok=True)
            contents = (f"[status]\nkey=0\nversion=0\n[kit]\n"
                        f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                        f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\n"
                        + (f"HostService={mark}\n" if mark else "")
                        + (f"Ndis620={record620}\n" if record620 else "")
                        + f"[host]\nWdmMaxLevel=0x110\nNdisMaxLevel={saved}\nWdmApproximate=0\n"
                        + f"[test620]\nowned={owned}\n")
            record.write_text(contents, encoding="ascii")
            ownership.unlink(missing_ok=True)
            subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=NT4"] + switches,
                           cwd=scratch, env=environment, timeout=15, check=True)
            result = ownership.read_text(encoding="ascii").split("|")
            if result[3] != current or (not installed and "wrote-level" not in result):
                raise RuntimeError(f"NT 4.0 maintenance NDIS 6.20 level, installed={installed} "
                                   f"HostService={mark!r} saved={saved} record={record620!r} "
                                   f"owned={owned!r}: {result}")
        (kit / "NDIS" / "OEMSETUP.INF").touch()
        print(f"DESKTOP Setup NT 4.0 maintenance: {len(level_cases)} NDIS 6.20 level cases passed")

        (scratch / "drivers").mkdir(exist_ok=True)
        (kit / "HOST").mkdir(exist_ok=True)
        (kit / "HOST" / "WDMHOST.SYS").write_bytes(b"host image")
        layer_file = scratch / "drivers" / "WKNDIS6.SYS"
        refused = scratch / "refused.txt"
        staging = kit / "NDIS" / "WKNDIS6.NEW"
        live_host = scratch / "drivers" / "WDMHOST.SYS"
        base_image = scratch / "drivers" / "WKNDIS.SYS"
        owns_host = (f"[status]\nkey=0\nversion=0\n[kit]\n"
                     f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                     f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\n"
                     "HostService=1\nWdm600Files=1\n"
                     "[host]\nImagePath=\\SystemRoot\\System32\\drivers\\WDMHOST.SYS\n"
                     "WdmMaxLevel=0x120\nWdmApproximate=1\nNdisMaxLevel=0x500\n")
        for condition, switches, reason in (
                ("foreign host", ["/TESTHOSTMADE=0", "/WDM120", "/WDM=6.0"], "The registered WDMHOST"),
                ("foreign host", ["/TESTHOSTMADE=0", "/NDIS", "/NDISLEVEL=6.20"], "The registered WDMHOST"),
                ("other host image", ["/WDM120", "/WDM=6.0"], "The installed files"),
                ("other host image", ["/NDIS", "/NDISLEVEL=6.20"], "The installed files"),
                ("missing base image", ["/NDIS", "/NDISLEVEL=6.20"], "The installed files"),
                ("other base image", ["/NDIS", "/NDISLEVEL=6.20"], "The installed files"),
                ("other adapter image", ["/NDIS", "/NDISLEVEL=6.20"], "The installed files"),
                ("other adapter INF", ["/NDIS", "/NDISLEVEL=6.20"], "The installed files"),
                ("other second adapter image", ["/NDIS", "/NDISLEVEL=6.20"], "The installed files"),
                ("foreign destination", ["/NDIS", "/NDISLEVEL=6.20"], "The NDIS 6.20 destination"),
                ("foreign staging", ["/NDIS", "/NDISLEVEL=6.20"], "The NDIS 6.20 destination"),
                ("owned destination", ["/NDIS", "/NDISLEVEL=6.20"], None),
                ("already at 6.00", [], None)):
            base_install.unlink(missing_ok=True)
            refused.unlink(missing_ok=True)
            layer_file.unlink(missing_ok=True)
            staging.unlink(missing_ok=True)
            live_host.write_bytes(b"host image")
            base_image.write_bytes(PARENT_IMAGE)
            for _, name, data in NDIS_KIT:
                (kit / "NDIS" / name).write_bytes(data)
            contents = owns_host
            if condition == "foreign host":
                contents = contents.replace("HostService=1\n", "")
            elif condition in ("other host image", "already at 6.00"):
                live_host.write_bytes(b"a different host image")
                if condition == "already at 6.00":
                    contents = contents.replace("WdmApproximate=1", "WdmApproximate=2")
            elif condition == "missing base image":
                base_image.unlink()
            elif condition == "other base image":
                base_image.write_bytes(b"an earlier NDIS layer")
            elif condition == "other adapter image":
                (kit / "NDIS" / "WKNDIS3.SYS").write_bytes(b"an earlier adapter image")
            elif condition == "other adapter INF":
                (kit / "NDIS" / "OEMSETUP.INF").write_bytes(b"[an earlier inf]")
            elif condition == "other second adapter image":
                (kit / "NDIS" / "WKNDIS31.SYS").write_bytes(b"an earlier adapter image")
            elif condition == "foreign destination":
                layer_file.write_bytes(b"foreign")
            elif condition == "foreign staging":
                staging.write_bytes(b"foreign")
            elif condition == "owned destination":
                layer_file.write_bytes(b"kit layer")
                identity = hashlib.sha256(b"kit layer").hexdigest().upper()
                contents = contents.replace("[host]", f"Ndis620=2\nNdis620Id=9:{identity}\n[host]")
            record.write_text(contents, encoding="ascii")
            before = record.read_bytes()
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", *switches]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            if reason is None:
                run.check_returncode()
            elif (run.returncode != 2 or base_install.exists() or record.read_bytes() != before
                  or not refused.exists() or not refused.read_text(encoding="ascii").startswith(reason)):
                raise RuntimeError(f"NT 4.0 maintenance preflight: {condition} {switches}: exit {run.returncode}, "
                                   f"{refused.read_text(encoding='ascii') if refused.exists() else None}")
        # A pending receipt selects repair even with the uninstaller present.
        receipt = kit / "DESKTOP.VER"
        receipt.write_bytes(f"{KIT_VERSION}\r\npending\r\n1\r\n".encode("ascii"))
        repair_record = owns_host.replace("Wdm600Files=1\n", "")
        for image, switches, expected in (
                (b"kit host", ["/WDM120", "/WDM=6.0"], 0),
                (b"kit host", ["/NDIS", "/NDISLEVEL=6.20"], 0),
                (b"foreign host", ["/WDM120", "/WDM=6.0"], 2),
                (None, ["/NDIS", "/NDISLEVEL=6.20"], 0)):
            for path in (base_install, refused, layer_file, staging, live_host):
                path.unlink(missing_ok=True)
            if image is not None:
                live_host.write_bytes(image)
            base_image.write_bytes(PARENT_IMAGE)
            for _, name, data in NDIS_KIT:
                (kit / "NDIS" / name).write_bytes(data)
            record.write_text(repair_record, encoding="ascii")
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/TESTREPAIRPREFLIGHT", *switches]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            if run.returncode != expected or base_install.exists() != (expected == 0):
                raise RuntimeError(f"NT 4.0 repair preflight with {image!r} and {switches}: {run.returncode}")
        receipt.unlink()
        staging.unlink(missing_ok=True)
        layer_file.unlink(missing_ok=True)
        record.unlink(missing_ok=True)
        # WDM 6.00 (opt-in 2) with a WdmMaxLevel that remains: unrelated
        # maintenance keeps it, an explicit /WDM=6.0 checks the installed
        # files and deletes it.
        owned = scratch / "owned.txt"
        capped = owns_host.replace("WdmApproximate=1", "WdmApproximate=2")
        # A WdmMaxLevel of 0 is no ceiling (as NT3 Setup reads it): nothing to repair.
        uncapped = capped.replace("WdmMaxLevel=0x120", "WdmMaxLevel=0")
        for image, switches, status, writes, fixture in (
                (b"host image", [], 0, 0, capped),
                (b"host image", ["/WDM=6.0"], 0, 1, capped),
                (b"host image", ["/WDM=6.0"], 0, 0, uncapped),
                (b"a different host image", ["/WDM=6.0"], 2, None, capped)):
            record.write_text(fixture, encoding="ascii")
            live_host.write_bytes(image)
            if not switches and fixture is capped:
                # On the page, leaving 6.00 as it opened keeps the ceiling
                # and a click on 6.00 asks for the repair.
                for click, want in (("0", ""), ("wdm", "1")):
                    owned.unlink(missing_ok=True)
                    clicked = scratch / "wdm600click.txt"
                    clicked.unlink(missing_ok=True)
                    subprocess.run([str(scratch / "plan.exe"), "/TESTOS=NT4", "/TESTWDM600CLICK=" + click],
                                   cwd=scratch, env=environment, timeout=15)
                    got = clicked.read_text(encoding="ascii") if clicked.is_file() else ""
                    if got.split("|")[2:] != [want]:
                        raise RuntimeError(f"NT 4.0 WDM 6.00 page click {click}: {got!r}")
            base_image.write_bytes(PARENT_IMAGE)
            owned.unlink(missing_ok=True)
            refused.unlink(missing_ok=True)
            run = subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", *switches],
                                 cwd=scratch, env=environment, timeout=15)
            got = (owned.read_text(encoding="ascii").count("wrote-level")
                   if owned.is_file() else None)
            if (run.returncode, got) != (status, writes) or (
                    status == 2 and not refused.read_text(encoding="ascii").startswith("The installed files")):
                raise RuntimeError(f"NT 4.0 WDM 6.00 over a kept ceiling {switches} {fixture is uncapped}: "
                                   f"{(run.returncode, got)}, expected {(status, writes)}")
        record.unlink()
        # A fresh NDIS 6.20 adds the NDIS layer too: a WKNDIS.SYS already in
        # the DRIVERS folder is refused before the base kit is written.
        base_image.write_bytes(b"someone else's WKNDIS.SYS")
        refused.unlink(missing_ok=True)
        base_install.unlink(missing_ok=True)
        drivers_before = sorted(path.name for path in (scratch / "drivers").iterdir())
        run = subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/NDIS", "/NDISLEVEL=6.20"],
                             cwd=scratch, env=environment, timeout=15)
        if (run.returncode != 2 or base_install.exists() or record.exists()
                or base_image.read_bytes() != b"someone else's WKNDIS.SYS"
                or sorted(path.name for path in (scratch / "drivers").iterdir()) != drivers_before
                or not refused.is_file()
                or not refused.read_text(encoding="ascii").startswith("The NDIS layer image WKNDIS.SYS")):
            raise RuntimeError(f"NT 4.0 fresh NDIS 6.20 over a foreign WKNDIS.SYS: exit {run.returncode}")
        base_image.unlink()
        # The same for the parent's staging name in the kit's NDIS folder,
        # writable or held open by another program: it is refused before any
        # write and left as it is.
        parent_stage = kit / "NDIS" / "WKNDIS.TMP"
        for locked in (False, True):
            parent_stage.write_bytes(b"someone else's staging file")
            refused.unlink(missing_ok=True)
            base_install.unlink(missing_ok=True)
            drivers_before = sorted(path.name for path in (scratch / "drivers").iterdir())
            handle = None
            if locked:
                import ctypes
                kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
                kernel32.CreateFileW.restype = ctypes.c_void_p
                handle = kernel32.CreateFileW(str(parent_stage), 0x80000000, 0, None, 3, 0x80, None)
                if handle in (None, ctypes.c_void_p(-1).value):
                    raise RuntimeError("could not hold the staging file open")
            try:
                run = subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/NDIS", "/NDISLEVEL=6.20"],
                                     cwd=scratch, env=environment, timeout=15)
            finally:
                if handle is not None:
                    kernel32.CloseHandle(ctypes.c_void_p(handle))
            if (run.returncode != 2 or base_install.exists() or record.exists()
                    or parent_stage.read_bytes() != b"someone else's staging file"
                    or sorted(path.name for path in (scratch / "drivers").iterdir()) != drivers_before
                    or not refused.is_file()
                    or not refused.read_text(encoding="ascii").startswith("The NDIS layer image WKNDIS.SYS")):
                raise RuntimeError(f"NT 4.0 fresh NDIS 6.20 over a foreign WKNDIS.TMP (locked={locked}): "
                                   f"exit {run.returncode}")
        parent_stage.unlink()
        live_host.unlink()

        # Replay real native maintenance selection against the retained record.
        for system, wdm in (("WIN98", "1.00"), ("WIN98SE", "1.00"),
                            ("WINME", "1.05"), ("WIN2000", "1.10")):
            for wpa, switch, selected in ((False, "/WPA", "1|1|0"),
                                          (True, "/REMOVE-WPA", "1|0|0"),
                                          (True, "/REMOVE-NDIS", "0|0|0")):
                contents = (f"[status]\nkey=0\nversion=0\n[kit]\n"
                            f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                            f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\nNdis51=1\nNdis51Vxd=1\n")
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

        for system, native in (("WIN98", "1.00"), ("WIN98SE", "1.00"), ("WINME", "1.05")):
            for value, current, other in ((1, "1.20", "6.00"), (2, "6.00", "1.20")):
                record.write_text(
                    f"[status]\nkey=0\nversion=0\n[kit]\n"
                    f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                    f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\n"
                    f"Wdm120Supplement=1\nWdmApproximate={value}\n", encoding="ascii")
                for switch, selected in (("", current), ("/WDM=" + other, other),
                                         ("/WDM=" + native, native)):
                    plan.unlink(missing_ok=True)
                    args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system]
                    if switch:
                        args.append(switch)
                    subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
                    result = plan.read_text(encoding="ascii").split("|")
                    want_supplement = "0" if selected == native else "1"
                    if result[0] != selected or result[-1] != want_supplement:
                        raise RuntimeError(f"{system} WdmApproximate={value} {switch!r}: {result}")

            record.write_text(
                f"[status]\nkey=0\nversion=0\n[kit]\n"
                f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\n"
                "Wdm120Supplement=1\n", encoding="ascii")
            subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=" + system],
                           cwd=scratch, env=environment, timeout=15, check=True)
            result = plan.read_text(encoding="ascii").split("|")
            if result[0] != "1.20" or result[-1] != "1":
                raise RuntimeError(f"{system} missing WdmApproximate: {result}")
        record.unlink()
        print("DESKTOP Setup 98-family WDM maintenance: 21 runtime cases passed")
        wdm_choice_cases(scratch, environment, makensis)
        wdm120_write_failure_cases(scratch, environment, makensis, source)
        uninstall_key_cases(scratch, environment, makensis)
        uninstall_retire_cases(scratch, environment, makensis)
        ndis9x_scan_cases(scratch, environment, makensis)
        uninstall_wpa_refusal_cases(scratch, environment, makensis)
        wpa_door9x_cases(scratch, environment, makensis)


        # Exercise the production gate, including the Windows 2000 route.
        route_cases = (
            ("WIN98SE", "/NDIS51=0007 /NDISLEVEL=5.1", 2, None),
            ("WINME", "/NDIS51=0042 /NDISLEVEL=5.0", 2, None),
            ("WINME", "/NDIS /NDISLEVEL=5.1", 0, "1", None),
            ("WIN98SE", "/NDIS /NDISLEVEL=5.0", 0, "0", None),
            ("WIN98SE", "/NDIS", 0, "0", None),
            ("WINME", "/NDIS", 0, "0", None),
            ("WIN2000", "/NDIS", 0, "0", "recover"),
            # The adoption inherits the machine-wide report: no level is
            # given to HOSTCTL, whatever /NDISLEVEL says.
            ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.1", 0, "1", 'adopt "SERVICE"'),
            ("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.0", 0, "0", 'adopt "SERVICE"'),
            ("WIN2000", "/NDIS51=SERVICE", 0, "0", 'adopt "SERVICE"'),
            ("WIN2000", "/NDIS /NDISLEVEL=5.1", 0, "1", "recover"),
            ("WIN98", "/NDIS51=0007 /NDISLEVEL=5.0", 2, None),
            ("WIN98", "/NDIS /NDISLEVEL=5.1", 2, None),
            ("WIN98SE", "", 0, None),
        )
        route = scratch / "routed.txt"
        trace = scratch / "ndis51.trace"
        adoption = scratch / "ndis51.ini"

        def report_value():
            if route.is_file():
                for line in route.read_text(encoding="ascii").splitlines():
                    name, _, value = line.partition("=")
                    if name == "Ndis51ReportVersion":
                        return value
            return None

        def transact_calls():
            # recover and adopt carry the machine-wide level, " level 0|1";
            # its value is checked by the transaction harness.
            if not trace.is_file():
                return []
            calls = [line for line in trace.read_text(encoding="ascii").splitlines()
                     if line.startswith("ndis51 transact ")]
            for call in calls:
                carries = re.search(r" level [01]$", call) is not None
                if carries != (re.match(r"ndis51 transact (?:recover|adopt)\b", call) is not None):
                    raise RuntimeError(f"Setup ran {call!r} with the machine-wide level wrongly given")
            return [re.sub(r" level [01]$", "", call) for call in calls]

        def transact_levels():
            if not trace.is_file():
                return []
            return [m.group(1) for m in (re.search(r" level ([01])$", line) for line in
                    trace.read_text(encoding="ascii").splitlines()) if m]

        def setup_report(system, report):
            # On Windows 2000 Setup writes no level: HOSTCTL is given it.
            if system != "WIN2000":
                return report
            if report is not None and (not transact_levels() or
                                       any(level != report for level in transact_levels())):
                raise RuntimeError(f"Windows 2000: HOSTCTL was given levels {transact_levels()}, expected {report}")
            return None

        def check_route(system, args, status, report, command, silent=True):
            route.unlink(missing_ok=True)
            trace.unlink(missing_ok=True)
            run = subprocess.run([str(scratch / "plan.exe"), "/TESTOS=" + system,
                                  *(["/S"] if silent else []), *args.split()],
                                 cwd=scratch, env=environment, timeout=15)
            result = transact_calls()
            expected = ["ndis51 transact " + command] if command else []
            if (run.returncode, report_value(), result) != (status, setup_report(system, report), expected):
                raise RuntimeError(f"{system} {args}: exit {run.returncode}, report {report_value()}, "
                                   f"commands {result}")

        for case in route_cases:
            system, switches, status, report, command = (*case, None)[:5]
            adoption.unlink(missing_ok=True)
            check_route(system, switches, status, report, command)
        # No USBD.SYS is placed by the harness. transact adopt exit 3 skips
        # the adoption with a logged warning and Setup finishes; exit 1 fails.
        setup_log = scratch / "WINWDM-SETUP.LOG"
        for maintenance in ("", " /TESTMAINT=10"):
            for adopt_exit, status in ((3, 0), (1, 2)):
                setup_log.unlink(missing_ok=True)
                adoption.write_text(f"[results]\ntransact={adopt_exit}\n", encoding="ascii")
                check_route("WIN2000", "/NDIS51=SERVICE /NDISLEVEL=5.1" + maintenance, status,
                            "1" if adopt_exit == 3 else None, 'adopt "SERVICE"')
                log = setup_log.read_text(encoding="ascii") if setup_log.is_file() else ""
                skipped = "USBD.SYS missing: ndis51 adopt of SERVICE skipped\n" in log
                if (skipped != (adopt_exit == 3) or f"transact adopt SERVICE: exit code {adopt_exit}." not in log or
                        "Ndis51Service" in adoption.read_text(encoding="ascii")):
                    raise RuntimeError(f"Windows 2000{maintenance}: wrong adoption result for exit "
                                       f"{adopt_exit}: log={log!r}")
        # Setup never writes the adapter override, adopted or not.
        for adopted in (False, True):
            adoption.unlink(missing_ok=True)
            if adopted:
                adoption.write_text("[SERVICE]\nWkNdis51Image=adapter.sys\nWkNdis51ReportVersion=0\n", encoding="ascii")
            check_route("WIN2000", "/TESTMAINT=10 /NDIS51=SERVICE /NDISLEVEL=5.1", 0, "1", 'adopt "SERVICE"')
            state = adoption.read_text(encoding="ascii") if adoption.exists() else ""
            if ("WkNdis51ReportVersion=0" in state) != adopted or "WkNdis51ReportVersion=1" in state:
                raise RuntimeError("Windows 2000 maintenance changed the adapter override")
        adoption.unlink(missing_ok=True)
        check_route("WIN2000", "/NDIS /TESTMAINT=10", 0, "1", "recover", silent=False)
        print(f"DESKTOP Setup NDIS51 gate: {len(route_cases)} switch cases, four adoption exits, two "
              "maintenance cases and one maintenance route page passed")

        record.write_text(f"[status]\nkey=0\nversion=0\n[kit]\n"
                          f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n"
                          f"DisplayName=RDC WinWDM\nDisplayVersion={KIT_VERSION}\nNdis51=1\n",
                          encoding="ascii")
        first = "[kit]\nNdis51Service=A\n[A]\nWkNdis51ReportVersion=1\n"
        active = first + "WkNdis51Image=adapter.sys\n"
        manual = active + "[B]\nWkNdis51Image=other.sys\nWkNdis51ReportVersion=0\n"
        # HOSTCTL refuses another service while A is recorded (transact 5);
        # a level alone is the machine-wide report, never a version call.
        maintenance_cases = (
            ("", first, 0, "1", "recover"),
            ("/NDIS51=B", active + "[results]\ntransact=5\n", 2, "1", 'adopt "B"'),
            ("/NDIS51=B", manual, 0, "1", 'adopt "B"'),
            ("/NDIS51=B /NDISLEVEL=5.1", manual, 0, "1", 'adopt "B"'),
            ("/NDISLEVEL=5.0", active, 0, "0", "recover"),
        )
        for switches, state, status, report, command in maintenance_cases:
            adoption.write_text(state, encoding="ascii")
            trace.unlink(missing_ok=True)
            route.write_text("[kit]\nNdis51ReportVersion=1\n", encoding="ascii")
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN2000", *switches.split()]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            result = report_value()
            # Setup leaves the seeded machine value; HOSTCTL is given the level.
            setup_report("WIN2000", report)
            if (run.returncode, result, transact_calls()) != (status, "1", ["ndis51 transact " + command]):
                raise RuntimeError(f"Windows 2000 {switches!r}: exit {run.returncode}, report {result}, "
                                   f"commands {transact_calls()}")
            # HOSTCTL, not Setup, deletes the recorded adapter's override on
            # Windows 2000, under its lock: Setup leaves the adoption state.
            expected_state = state
            if adoption.read_text(encoding="ascii").splitlines() != expected_state.splitlines():
                raise RuntimeError(f"Windows 2000 {switches!r}: changed unrelated adoption state")
        trace.unlink(missing_ok=True)
        print(f"DESKTOP Setup NDIS51: {len(maintenance_cases)} recorded-service cases passed")

        # The older version record is refused above. Use its registry layout
        # under an otherwise supported record to exercise migration.
        accepted_record = record.read_text(encoding="ascii") + "Ndis51Vxd=1\nUnrelated=keep\n"

        def record_cleared():
            left = record.read_text(encoding="ascii")
            return ("Unrelated=keep" in left and "DisplayName=" not in left and
                    not any(f"{name}=" in left for name in ("Ndis51", "Ndis51K", "Ndis51Vxd", "Ndis51Service")))
        migration_cases = (
            # machine, adapter, switches, failure, status, preselection, saved
            ("", "1", "", {}, 0, "5.1", "1"),
            ("", "1", "/NDISLEVEL=5.0", {}, 0, "5.1", "0"),
            ("0", "1", "", {}, 0, "5.0", "0"),
            ("", "", "", {}, 0, "5.0", "0"),
            ("", "1", "", {"WK_TEST_REPORT_FAIL": "1"}, 2, "5.1", ""),
            ("", "1", "/NDISLEVEL=5.0", {"WK_TEST_REPORT_DELETE_FAIL": "WkNdis51ReportVersion"}, 2, "5.1", "0"),
            ("key only", "1", "", {}, 0, "5.1", "1"),
            ("key only", "1", "", {"WK_TEST_REPORT_QUERY_FAIL": "Ndis51ReportVersion"}, 2, None, ""),
            ("", "1", "", {"WK_TEST_REPORT_QUERY_FAIL": "WkNdis51ReportVersion"}, 2, None, ""),
            ("", "1", "", {"WK_TEST_REPORT_OPEN_FAIL": "machine-report"}, 2, None, ""),
            ("wrong type", "1", "", {}, 2, None, "1"),
            ("wrong size", "1", "", {}, 2, None, "1"),
            ("too large", "1", "", {}, 2, None, "1"),
            ("wrong value", "1", "", {}, 2, None, "3"),
        )
        for system, adapter in (("WIN2000", "A"), ("WIN98SE", "0007"), ("WINME", "0042")):
            record.write_text(accepted_record, encoding="ascii")
            original_record = record.read_bytes()
            for machine, old, switches, failure, status, level, saved in migration_cases:
                route.unlink(missing_ok=True)
                ownership.unlink(missing_ok=True)
                trace.unlink(missing_ok=True)
                if machine:
                    contents = "[kit]\nOtherSetting=keep\n"
                    if machine != "key only":
                        value = {"0": 0, "wrong value": 3}.get(machine, 1)
                        contents += f"Ndis51ReportVersion={value}\n"
                    if machine == "wrong type":
                        contents += "[kit.types]\nNdis51ReportVersion=1\n"
                    if machine in ("wrong size", "too large"):
                        size = 3 if machine == "wrong size" else 5
                        contents += f"[kit.sizes]\nNdis51ReportVersion={size}\n"
                    route.write_text(contents, encoding="ascii")
                original_adoption = f"[kit]\nNdis51Service={adapter}\n[{adapter}]\nOtherSetting=keep\n"
                if old:
                    original_adoption += f"WkNdis51ReportVersion={old}\n"
                adoption.write_text(original_adoption, encoding="ascii")
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, *switches.split()]
                run = subprocess.run(args, cwd=scratch, timeout=15, env={**environment, **failure})
                actual_level = (ownership.read_text(encoding="ascii").split("|")[3]
                                if ownership.exists() else None)
                actual_saved = report_value() or ""
                commands = [line for line in (trace.read_text(encoding="ascii").splitlines()
                                              if trace.is_file() else [])
                            if line.startswith("ndis51 transact ")]
                expected_commands = []
                if system == "WIN2000":
                    # HOSTCTL sets the level and deletes the recorded adapter's
                    # override under its lock: Setup leaves the machine value
                    # and the override as they were, has no write or delete to
                    # fail, and gives HOSTCTL exactly the level selected, also
                    # when an explicit selection differs from the migrated one.
                    saved = {"": "", "key only": "", "0": "0", "wrong value": "3"}.get(machine, "1")
                    if failure in ({"WK_TEST_REPORT_FAIL": "1"},
                                   {"WK_TEST_REPORT_DELETE_FAIL": "WkNdis51ReportVersion"}):
                        status = 0
                    if not status:
                        selected = "0" if "/NDISLEVEL=5.0" in switches else {"5.1": "1", "5.0": "0"}[level]
                        expected_commands = [f"ndis51 transact recover level {selected}"]
                if (run.returncode, actual_level, actual_saved) != (status, level, saved):
                    raise RuntimeError(f"{system} migration {(machine, old, switches, failure)}: "
                                       f"got {(run.returncode, actual_level, actual_saved)}")
                if commands != expected_commands:
                    raise RuntimeError(f"{system} migration {(machine, old, switches, failure)}: HOSTCTL got "
                                       f"{commands}, expected {expected_commands}")
                expected_adoption = (original_adoption if status or system == "WIN2000" else
                                     original_adoption.replace(f"WkNdis51ReportVersion={old}\n", ""))
                if adoption.read_text(encoding="ascii").splitlines() != expected_adoption.splitlines():
                    raise RuntimeError(f"{system} migration changed unrelated data or lost the override on failure")
                if record.read_bytes() != original_record:
                    raise RuntimeError(f"{system} migration changed the installation record")
        print(f"DESKTOP Setup NDIS51 migration: {3 * len(migration_cases)} runtime cases passed")
        # A concurrent HOSTCTL version on 98 SE and Me: a level left as found
        # is read again under the mutex and migrated; one the user chose, also
        # when it equals the level found, is written as chosen. Either way the
        # override goes. A value read again that is not 0 or 1 stops Setup
        # (exit 2) before it writes or deletes anything.
        concurrent_cases = (("0", "", "1", "1"), ("1", "/NDISLEVEL=5.0", "1", "0"),
                            ("0", "/NDISLEVEL=5.0", "1", "0"), ("0", "", "3", None))
        for system, adapter in (("WIN98SE", "0007"), ("WINME", "0042")):
            for old, switches, concurrent, saved in concurrent_cases:
                route.unlink(missing_ok=True)
                record.write_text(accepted_record, encoding="ascii")
                original_adoption = (f"[kit]\nNdis51Service={adapter}\n[{adapter}]\nOtherSetting=keep\n"
                                     f"WkNdis51ReportVersion={old}\n")
                adoption.write_text(original_adoption, encoding="ascii")
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, *switches.split()]
                run = subprocess.run(args, cwd=scratch, timeout=15,
                                     env={**environment, "WK_TEST_CONCURRENT_OVERRIDE": concurrent})
                left = adoption.read_text(encoding="ascii")
                expected = (0, saved, False) if saved else (2, None, True)
                if not saved and left.replace(f"WkNdis51ReportVersion={concurrent}",
                                              f"WkNdis51ReportVersion={old}") != original_adoption:
                    raise RuntimeError(f"{system} concurrent override {(old, switches, concurrent)}: changed {left!r}")
                if (run.returncode, report_value(), "WkNdis51ReportVersion" in left) != expected:
                    raise RuntimeError(f"{system} concurrent override {(old, switches, concurrent)}: got "
                                       f"{(run.returncode, report_value(), left)}")
        print(f"DESKTOP Setup NDIS51 migration: {2 * len(concurrent_cases)} concurrent override cases passed")
        for metadata in ("[kit.types]\nNdis51Service=4\n", "[kit.sizes]\nNdis51Service=2\n"):
            route.write_text("[kit]\nNdis51ReportVersion=1\n", encoding="ascii")
            adoption.write_text("[kit]\nNdis51Service=SERVICE\n" + metadata, encoding="ascii")
            record.write_text(accepted_record, encoding="ascii")
            original_record = record.read_bytes()
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN2000"]
            run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
            if run.returncode != 2 or record.read_bytes() != original_record or report_value() != "1":
                raise RuntimeError("Malformed Ndis51Service did not keep the installation")
        print("DESKTOP Setup NDIS51: 2 malformed service-record cases passed")
        adoption.unlink()

        removal_cases = (
            ("present", {}),
            ("absent value", {}),
            ("absent key", {}),
            ("present", {"WK_TEST_REPORT_DELETE_FAIL": "Ndis51ReportVersion"}),
            ("present", {"WK_TEST_REPORT_OPEN_FAIL": "machine-report"}),
        )
        for system in ("WIN98SE", "WINME", "WIN2000"):
            for state, failure in removal_cases:
                route.unlink(missing_ok=True)
                if state != "absent key":
                    contents = "[kit]\nOtherSetting=keep\n"
                    if state == "present":
                        contents += "Ndis51ReportVersion=1\n"
                    route.write_text(contents, encoding="ascii")
                record.write_text(accepted_record, encoding="ascii")
                original_record = record.read_bytes()
                args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, "/TESTREMOVEREPORT"]
                run = subprocess.run(args, cwd=scratch, env={**environment, **failure}, timeout=15)
                if (run.returncode, record.exists()) != ((2, True) if failure else (0, True)):
                    raise RuntimeError(f"{system}: wrong removal result for {state=}, {failure=}: {run.returncode}")
                if not failure and not record_cleared():
                    raise RuntimeError(f"{system}: removal left owned values or dropped an unrelated one")
                if failure:
                    if record.read_bytes() != original_record or report_value() != "1":
                        raise RuntimeError(f"{system}: failed report removal changed the record or report")
                    subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
                    if not record_cleared():
                        raise RuntimeError(f"{system}: retry kept owned values in the installation record")
                if state == "absent key":
                    if route.exists():
                        raise RuntimeError(f"{system}: removal created a report key")
                elif report_value() is not None or "OtherSetting=keep" not in route.read_text(encoding="ascii"):
                    raise RuntimeError(f"{system}: report removal changed {route.name} incorrectly")
        print(f"DESKTOP Setup NDIS51 removal: {3 * len(removal_cases)} machine report cases passed")
        wkn51_removal_cases(scratch, environment, record, accepted_record, record_cleared)

        stub_log = scratch / "stubs.txt"
        mark_cases = (
            ("", {}, 0, ["WKN51.SYS", "WKN51U.SYS"]),
            ("Ndis51K=1\n", {}, 0, ["WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS"]),
            ("Ndis51K=0\n", {}, 2, []),
            ("Ndis51K=1\n[kit.types]\nNdis51K=1\n", {}, 2, []),
            ("Ndis51K=1\n[kit.sizes]\nNdis51K=5\n", {}, 2, []),
            ("Ndis51K=1\n", {"WK_TEST_REPORT_QUERY_FAIL": "Ndis51K"}, 2, []),
            ("Ndis51K=1\n", {"WK_TEST_REPORT_QUERY_FAIL": "Ndis51"}, 2, []),
            ("Ndis51K=1\n", {"WK_TEST_STUB_IN_USE": "WKN51K.SYS"}, 2,
             ["WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS"]),
            ("Ndis51K=1\n", {"WK_TEST_STUB_IN_USE": "WKN51U.SYS", "WK_TEST_STUB_QUEUE_OK": "1"}, 0,
             ["WKN51.SYS", "WKN51U.SYS", "WKN51K.SYS"]),
        )
        for mark, settings, status, expected in mark_cases:
            route.unlink(missing_ok=True)
            stub_log.unlink(missing_ok=True)
            mark_value, separator, metadata = mark.partition("[")
            contents = accepted_record.replace("[kit]\n", "[kit]\n" + mark_value)
            record.write_text(contents + separator + metadata, encoding="ascii")
            original_record = record.read_bytes()
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN2000", "/TESTREMOVEREPORT"]
            run = subprocess.run(args, cwd=scratch, env={**environment, **settings}, timeout=15)
            actual = stub_log.read_text(encoding="ascii").splitlines() if stub_log.exists() else []
            if (run.returncode, record.exists(), actual) != (status, True, expected):
                raise RuntimeError(f"Wrong stub removal result for {mark=}, {settings=}: {run.returncode}, {actual}")
            if status == 0 and not record_cleared():
                raise RuntimeError(f"Removal did not clear exactly the owned values for {mark=}")
            if status == 2 and record.read_bytes() != original_record:
                raise RuntimeError("Failed stub removal changed the installation record")
        print(f"DESKTOP Setup NDIS51 removal: {len(mark_cases)} stub record and deletion cases passed")

        release_trace = scratch / "release-check.txt"
        # transact uninstall exits (0 alone continues) and the native
        # preflight's (Ndis51 mark set): a refusal keeps the record and report
        # and never reaches the transaction.
        release_cases = (
            (0, 0, 0, True),
            (1, 0, 2, True),
            (4, 0, 2, True),
            (7, 0, 2, True),
            (8, 0, 2, True),
            (9, 0, 2, True),
            (0, 1, 2, False),
            (0, 2, 2, False),
        )
        for release_exit, native_exit, status, looked in release_cases:
            route.write_text("[kit]\nNdis51ReportVersion=1\n", encoding="ascii")
            release_trace.unlink(missing_ok=True)
            stub_log.unlink(missing_ok=True)
            record.write_text(accepted_record.replace("[kit]\n", "[kit]\nNdis51Service=SERVICE\nNdis51K=1\n"),
                              encoding="ascii")
            original_record = record.read_bytes()
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=WIN2000", "/TESTREMOVEREPORT"]
            settings = {"WK_TEST_RELEASE_EXIT": str(release_exit), "WK_TEST_NATIVE_EXIT": str(native_exit)}
            run = subprocess.run(args, cwd=scratch, env={**environment, **settings}, timeout=15)
            if (run.returncode, release_trace.exists(), stub_log.exists()) != (status, looked, status == 0):
                raise RuntimeError(f"Wrong early release result for {release_exit=}, {native_exit=}: {run.returncode}")
            if status == 2 and (record.read_bytes() != original_record or report_value() != "1"):
                raise RuntimeError("A refused release changed the installation record or report")
            if status == 0 and (not record.exists() or not record_cleared()):
                raise RuntimeError(f"Early release success left owned values for {release_exit=}, {native_exit=}: {record.read_text(encoding="ascii")!r}")
        print(f"DESKTOP Setup NDIS51 removal: {len(release_cases)} early release cases passed")
        record.unlink()

        route.unlink(missing_ok=True)
        backtrack = scratch / "backtrack.txt"
        for system, states in (("WIN98SE", "32230"), ("WINME", "32230"), ("WIN2000", "003230")):
            backtrack.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/NDIS", "/TESTBACKTRACK=1"]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = backtrack.read_text(encoding="ascii")
            if result != f"5.1|0x501|2|{states}|5.0|0x500|2":
                raise RuntimeError(f"{system}: wrong NDIS and WPA choices after backtracking: {result}")
        print("DESKTOP Setup NDIS51 backtracking: three component page cases passed")

        back_wpa = scratch / "backwpa.txt"
        for system, switches, mode, expected in (
            ("WIN98SE", "/NDIS", "on", "2|3|WPA|NDIS"),
            ("WINME", "/NDIS", "on", "2|3|WPA|NDIS"),
            ("WIN2000", "/NDIS", "on", "2|3|WPA|NDIS"),
            ("WIN98SE", "/NDIS /WPA", "off", "3|2|NDIS"),
            ("WINME", "/NDIS /WPA", "off", "3|2|NDIS"),
            ("WIN2000", "/NDIS /WPA", "off", "3|2|NDIS"),
        ):
            back_wpa.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/TESTBACKTRACK=1",
                    "/TESTBACKWPA=" + mode, *switches.split()]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            result = back_wpa.read_text(encoding="ascii")
            if result != expected:
                raise RuntimeError(f"{system} Back/Next with WPA {mode}: got {result!r}, expected {expected!r}")
        print("DESKTOP Setup WPA across real Back/Next with NDIS selected: six cases passed")

        # Grey NDIS51 by itself to check each routed platform can be gated.
        policy = json.loads((INSTALLER / "levels.json").read_text(encoding="ascii"))
        policy["gates"]["NDIS51"] = ["greyed", "unavailable"]
        generated = gen_levels.render(policy)[INSTALLER / "setup_level_data.nsh"]
        (scratch / "setup_level_data.nsh").write_text("\n".join(generated) + "\n", encoding="ascii")
        subprocess.run([makensis, "/V2", "plan.nsi"], cwd=scratch, env=environment, check=True)
        for system, states, service in (("WIN98SE", "32230", ""), ("WINME", "32230", ""),
                                        ("WIN2000", "003230", "/NDIS51=SERVICE")):
            route.unlink(missing_ok=True)
            output.unlink(missing_ok=True)
            args = [str(scratch / "plan.exe"), "/TESTOS=" + system, "/NDIS"]
            subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
            page = output.read_text(encoding="ascii").splitlines()
            note = page[-3] if system == "WIN2000" else page[-1]
            if route.exists() or page[0] != states or not note.endswith("NDIS 5.1: unavailable."):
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


def wkn51_removal_cases(scratch, environment, record, accepted_record, record_cleared):
    """The 98 First Edition, SE and Me removal of the WKN51 VxD (design record 0031): its
    registration goes, and is read back as gone, before its files; a foreign
    registration keeps them; an unreadable or undeletable one keeps the
    files, the registration and the record for a retry. The readers clobber
    $3 to $7 as the production reader does (issue 0013)."""
    registry = scratch / "vxd.ini"
    folder = scratch / "WKN51"
    vxd = folder / "WKN51.VXD"
    own = f"{scratch}\\WKN51\\WKN51.VXD"
    loader = ("FullLookupProbe", "LoaderTrace", "FullLookupApply")
    count = 0

    def state(path):
        return (f"[ndis-vxd]\nStaticVxD={path}\n" + "".join(f"{name}=0\n" for name in loader)
                + "Other=keep\n")

    def values():
        if not registry.exists():
            return None
        parser = configparser.RawConfigParser()
        parser.optionxform = str
        parser.read(registry, encoding="ascii")
        return dict(parser["ndis-vxd"]) if parser.has_section("ndis-vxd") else {}

    cases = (
        # registration, failure, exit, file kept, values left
        ("own", {}, 0, False, {"Other": "keep"}),
        ("missing", {}, 0, False, None),
        ("foreign", {}, 0, True, "same"),
        ("own", {"WK_TEST_REPORT_DELETE_FAIL": "StaticVxD"}, 2, True, {"StaticVxD": own, "Other": "keep"}),
        ("own", {"WK_TEST_READ_FAIL": "StaticVxD"}, 2, True, "same"),
        ("own", {"WK_TEST_READ_FAIL": "Ndis51Vxd"}, 2, True, "same"),
        # StaticVxD of another type or length is not the kit's: kept.
        ("own", {"WK_TEST_READ_FORM": "StaticVxD"}, 0, True, "same"),
    )
    # First Edition runs the same removal (its folder holds WKN50F.SYS).
    for system in ("WIN98", "WIN98SE", "WINME"):
        for registration, failure, status, kept, left in cases:
            registry.unlink(missing_ok=True)
            if registration != "missing":
                registry.write_text(state(own if registration == "own" else r"C:\OTHER\WKN51.VXD"),
                                    encoding="ascii")
            before = values()
            folder.mkdir(exist_ok=True)
            vxd.write_bytes(b"kit vxd")
            record.write_text(accepted_record, encoding="ascii")
            original_record = record.read_bytes()
            args = [str(scratch / "plan.exe"), "/S", "/TESTOS=" + system, "/TESTREMOVEREPORT"]
            run = subprocess.run(args, cwd=scratch, env={**environment, **failure}, timeout=15)
            label = f"{system} WKN51 {registration} {failure}"
            if (run.returncode, vxd.exists()) != (status, kept):
                raise RuntimeError(f"{label}: exit {run.returncode}, VxD kept {vxd.exists()}")
            if values() != (before if left == "same" else left):
                raise RuntimeError(f"{label}: registration left {values()!r}")
            if values() and "StaticVxD" in values() and not vxd.exists():
                raise RuntimeError(f"{label}: a registered VxD lost its file")
            if status == 2 and record.read_bytes() != original_record:
                raise RuntimeError(f"{label}: a refused removal changed the installation record")
            if status == 0 and not record_cleared():
                raise RuntimeError(f"{label}: removal left owned values in the installation record")
            if status == 2:
                # The kept record lets Uninstall run again and finish.
                run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
                if (run.returncode, vxd.exists(), values()) != (0, False, {"Other": "keep"}) or not record_cleared():
                    raise RuntimeError(f"{label}: retry got {run.returncode}, {vxd.exists()}, {values()!r}")
            count += 1
            if folder.exists():
                for leftover in folder.iterdir():
                    leftover.unlink()
                folder.rmdir()
    registry.unlink(missing_ok=True)
    print(f"DESKTOP Setup NDIS51 removal: {count} WKN51 registration cases passed")


def check_uninstall_logs():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    uninstall = source.split('Section "Uninstall"\n', 1)[1].split("\nSectionEnd", 1)[0]
    instructions = [line.strip() for line in uninstall.splitlines()
                    if line.strip() and not line.lstrip().startswith(";")]
    # The kit owns these paths after the child runs with /KITMAINT on 9x.
    wpa_paths = [
        'wpa_removed:',
        r'Delete "$INSTDIR\WPA\UNINST.EXE"',
        r'Delete "$INSTDIR\WPA\SETUP.EXE"',
        r'RMDir "$INSTDIR\WPA"',
        r'RMDir /REBOOTOK "$INSTDIR\NDIS"',
        r'RMDir /REBOOTOK "$INSTDIR"',
    ]
    pos = 0
    for line in wpa_paths:
        try:
            pos = instructions.index(line, pos) + 1
        except ValueError:
            raise RuntimeError("Desktop uninstall is missing WPA kit cleanup: " + line) from None
    # The 9x adoption scan may refuse; it changes nothing of the kit (only the
    # restart's own route B finisher runs first), and it precedes the log retirement.
    scan9x = ['${If} $LevelSystem == "WIN98"', '${OrIf} $LevelSystem == "WIN98SE"',
              '${OrIf} $LevelSystem == "WINME"', 'Call un.CheckNdis9xRemoval', '${EndIf}']
    if instructions[:len(scan9x)] != scan9x:
        raise RuntimeError("Desktop uninstall must start with the read-only 9x adoption scan")
    del instructions[:len(scan9x)]
    cleanup = [
        r'DeleteRegKey HKLM "${ARP}\Diagnostics"',
        r'DeleteRegKey HKLM "${ARP}"',
        "System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t \"${ARP}\", i 0, i 0x20019, *i .r3) i .r2'",
        'StrCmp $2 2 arp_gone',
        'StrCmp $2 3 arp_gone',
        'StrCmp $2 0 0 +2',
        "System::Call 'advapi32::RegCloseKey(i r3)'",
        'Abort "Uninstall could not confirm that the kit\'s registry key is gone. Run UNINST.EXE in the kit\'s folder again."',
        'arp_gone:',
        r'Delete "$WINDIR\WINWDM.LOG"',
        r'Delete "$WINDIR\WINWDM.OLD"',
        r'Delete "$WINDIR\WINWDM.NEW"',
        r'Delete "$WINDIR\WINWDM.BAK"',
        '${EndIf}',
    ]
    if cleanup[0] not in instructions:
        raise RuntimeError("Desktop uninstall does not explicitly remove Diagnostics")
    start = instructions.index(cleanup[0])
    # Record 0093, section 6: the VxD stops saving (WK_LOG_RETIRE), waiting
    # while it answers ERROR_BUSY, before the key and the logs go.
    retire = [
        'StrCpy $5 0',
        "System::Call 'kernel32::CreateFileA(t \"\\\\.\\WDMKIT\", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'",
        'Pop $3',
        'StrCmp $0 -1 0 log_retire',
        'StrCmp $3 2 log_open_wkw120',
        'StrCmp $3 3 log_open_wkw120 log_retire_unsure',
        'log_open_wkw120:',
        "System::Call 'kernel32::CreateFileA(t \"\\\\.\\WKW120\", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'",
        'Pop $3',
        'StrCmp $0 -1 0 log_retire',
        'StrCmp $3 2 log_retired',
        'StrCmp $3 3 log_retired log_retire_unsure',
        'log_retire:',
        "System::Call 'kernel32::DeviceIoControl(i r0, i 0x83372C14, i 0, i 0, i 0, i 0, *i .r4, i 0) i .r1 ?e'",
        'Pop $3',
        'StrCmp $1 0 0 log_retire_done',
        'StrCmp $3 170 0 log_retire_refused',
        'IntCmp $5 40 log_retire_refused',
        'IntOp $5 $5 + 1',
        'Sleep 250',
        'Goto log_retire',
        'log_retire_refused:',
        "System::Call 'kernel32::CloseHandle(i r0)'",
        'log_retire_unsure:',
        'Push "Uninstall refused: the driver\'s log could not be stopped (WK_LOG_RETIRE, error $3)"',
        'Call un.AppendSetupLog',
        'MessageBox MB_OK|MB_ICONSTOP "Uninstall could not stop the driver\'s log. Wait a moment and run Uninstall again." /SD IDOK',
        'SetErrorLevel 2',
        'Abort',
        'log_retire_done:',
        "System::Call 'kernel32::CloseHandle(i r0)'",
        'log_retired:',
    ]
    # First of all on 9x, before any change, so a refusal or a busy timeout
    # leaves the kit as it was. The NDIS 5.1 and XP child blocks run on NT.
    first = 0
    if instructions[:1] == ['!ifdef WITH_NDIS']:
        depth = nest = 0
        for first, line in enumerate(instructions):
            depth += line.startswith('!if') - (line == '!endif')
            if not depth:
                break
            # Each top-level step of the block runs on NT only.
            if line.startswith('${If'):
                if not nest and line not in ('${If} ${IsNT}', '${If} ${AtLeastWin2000}'):
                    raise RuntimeError("Desktop uninstall: the NDIS 5.1 block before the log retirement must be NT only")
                nest += 1
            elif line == '${EndIf}':
                nest -= 1
            elif not nest and depth == 1 and line != '!ifdef WITH_NDIS':
                raise RuntimeError("Desktop uninstall: a step before the log retirement runs on 9x")
        first += 1
    xp_child = ['!ifdef WITH_WPA', '${If} $LevelSystem == "WINXP"', '${OrIf} $LevelSystem == "WIN2003"',
                'Call un.XpChildRemove', '!ifdef XP_NATIVE_KMDF', 'Call un.XpNativeRemove', '!endif',
                '${EndIf}', '!endif',
                '!insertmacro GuardXpKmdfRemoval "un."']
    if instructions[first:first + len(xp_child)] == xp_child:
        first += len(xp_child)
    if instructions[first:first + len(retire) + 2] != ['${IfNot} ${IsNT}', *retire, '${EndIf}']:
        raise RuntimeError("Desktop uninstall must retire the 9x log (WK_LOG_RETIRE) before any change")
    if instructions.count(retire[6]) != 1:
        raise RuntimeError("Desktop uninstall must retire the 9x log once")
    if instructions[start - 1] != '${IfNot} ${IsNT}':
        raise RuntimeError("Desktop log cleanup must run only in the 9x uninstall path")
    records = [
        '!insertmacro RemoveKitRecords',
        'StrCmp $Wdm120Held "1" 0 +4',
        r'DeleteRegKey HKLM "${W120MARK}"',
        r'DeleteRegKey /ifempty HKLM "Software\WdmKit"',
        'StrCpy $Wdm120Held ""',
    ]
    record_start = start - 1 - len(records)
    if instructions[record_start:start - 1] != records:
        raise RuntimeError("Desktop uninstall must remove kit records and the held mark before 9x cleanup")
    prefix = instructions[:record_start]
    for opener, closer in (("${If", "${EndIf}"), ("!if", "!endif")):
        if sum(line.startswith(opener) for line in prefix) != prefix.count(closer):
            raise RuntimeError("Desktop uninstall record removal is inside a conditional")
    if instructions[start:start + len(cleanup)] != cleanup:
        raise RuntimeError("Desktop uninstall must remove the kit key, stop if it remains, then remove all four log names")
    if instructions[start + len(cleanup)] != 'ClearErrors':
        raise RuntimeError("Desktop uninstall must ignore log delete errors")
    print("DESKTOP Setup uninstall records and 9x log cleanup: passed")


def stale_key_with_missing_uninstaller_recovers(scratch, environment):
    kit = scratch / "kit"
    record = scratch / "record.ini"
    entry = (f"[status]\nkey=0\nversion=0\n[kit]\nDisplayName=RDC WinWDM\n"
             f"InstallLocation={kit}\nUninstallString='\"{kit}\\UNINST.EXE\"'\n")
    output = scratch / "recovery.txt"
    args = [str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/TESTRECOVERY"]
    for foreign in (entry + "DisplayVersion=0.0\n",
                    entry.replace("UNINST.EXE", "OTHER.EXE") + f"DisplayVersion={KIT_VERSION}\n"):
        record.write_text(foreign, encoding="ascii")
        run = subprocess.run(args, cwd=scratch, env=environment, timeout=15)
        if run.returncode != 2 or output.exists() or record.read_text(encoding="ascii") != foreign:
            raise RuntimeError("stale_key_with_missing_uninstaller_recovers: changed a foreign record")
    record.write_text(entry + f"DisplayVersion={KIT_VERSION}\n", encoding="ascii")
    subprocess.run(args, cwd=scratch, env=environment, timeout=15, check=True)
    if output.read_text(encoding="ascii") != "1|" or not (kit / "UNINST.EXE").is_file():
        raise RuntimeError("stale_key_with_missing_uninstaller_recovers: no repaired kit")
    if "Setup will repair it" not in (scratch / "recovery.log").read_text(encoding="ascii"):
        raise RuntimeError("stale_key_with_missing_uninstaller_recovers: no silent repair notice")
    print("stale_key_with_missing_uninstaller_recovers: passed")


def files_kept_key_lost_reinstalls(scratch, environment):
    kit = scratch / "kit"
    record = scratch / "record.ini"
    output = scratch / "recovery.txt"
    kit.mkdir()
    (kit / "UNINST.EXE").write_bytes(b"retained uninstaller")
    driver = kit / "WINWDM.SYS"
    driver.write_bytes(b"retained base image")
    receipt = kit / "DESKTOP.VER"
    receipt.write_bytes(f"{KIT_VERSION}\r\nplaced\r\n\r\n".encode("ascii"))
    user_file = kit / "user-notes.txt"
    user_file.write_bytes(b"Keep these notes.\r\n")
    # Keep the service and desktop shortcut alongside the same-version kit.
    record.write_text("[status]\nkey=2\n[base]\nImagePath=\\SystemRoot\\WINWDM\\WINWDM.SYS\n",
                      encoding="ascii")
    shortcut = scratch / "RDC WinWDM Info.lnk"
    shortcut.touch()
    subprocess.run([str(scratch / "plan.exe"), "/S", "/TESTOS=NT4", "/TESTRECOVERY"],
                   cwd=scratch, env=environment, timeout=15, check=True)
    rewritten = record.read_text(encoding="ascii")
    trace = (scratch / "recovery-trace.txt").read_text(encoding="ascii").splitlines()
    if (output.read_text(encoding="ascii") != "2|1" or not shortcut.is_file()
            or user_file.read_bytes() != b"Keep these notes.\r\n"
            or driver.read_bytes() != b"retained base image" or "place|WINWDM.SYS" in trace
            or not receipt.read_bytes().startswith(f"{KIT_VERSION}\r\nplaced\r\n".encode("ascii"))
            or not (kit / "UNINST.EXE").is_file()
            or f"InstallLocation={kit}" not in rewritten or "DisplayName=RDC WinWDM" not in rewritten):
        raise RuntimeError("files_kept_key_lost_reinstalls: the retained kit was not registered")
    print("files_kept_key_lost_reinstalls: passed")


def ntsvc_recovery_cases(scratch, environment):
    for repair in (False, True):
        case = scratch / ("ntsvc-repair" if repair else "ntsvc-fresh")
        case.mkdir()
        shutil.copyfile(scratch / "plan.exe", case / "plan.exe")
        kit = case / "kit"
        if repair:
            kit.mkdir()
            (kit / "DESKTOP.VER").write_bytes(f"{KIT_VERSION}\r\npending\r\n\r\n".encode("ascii"))
        opts = dict(environment, WK_TEST_NTSVC="1")
        run = subprocess.run([str(case / "plan.exe"), "/S", "/TESTOS=NT4", "/TESTRECOVERY"],
                             cwd=case, env=opts, timeout=15)
        trace = (case / "recovery-trace.txt").read_text(encoding="ascii").splitlines()
        install = "service|NTSVC install"
        remove = "service|NTSVC remove"
        if run.returncode != 2 or install not in trace or (remove in trace) == repair:
            raise RuntimeError(f"NTSVC failure repair={repair}: wrong service operations: {trace}")
        for leaf in ("WINWDM.SYS", "UNINST.EXE", "DESKTOP.VER"):
            if (kit / leaf).exists() != repair:
                raise RuntimeError(f"NTSVC failure repair={repair}: wrong state of {leaf}")
    print("DESKTOP Setup NTSVC failure: fresh rollback and repair retention passed")


def owned_host_repair_settings(scratch, environment):
    case = scratch / "owned-host-repair"
    case.mkdir()
    shutil.copyfile(scratch / "plan.exe", case / "plan.exe")
    kit = case / "kit"
    host = kit / "HOST"
    host.mkdir(parents=True)
    drivers = case / "drivers"
    drivers.mkdir()
    for image in (host / "WDMHOST.SYS", drivers / "WDMHOST.SYS"):
        image.write_bytes(b"kit host")
    (kit / "DESKTOP.VER").write_bytes(f"{KIT_VERSION}\r\npending\r\n1\r\n".encode("ascii"))
    record = case / "record.ini"
    record.write_text("[status]\nkey=2\n[host]\n"
                      "ImagePath=\\SystemRoot\\System32\\drivers\\WDMHOST.SYS\n"
                      "WdmMaxLevel=0x110\n", encoding="ascii")
    opts = dict(environment, WK_TEST_HOST_REGISTER="1")
    args = [str(case / "plan.exe"), "/S", "/TESTOS=NT4", "/TESTRECOVERY", "/WDM120", "/WDM=6.0"]
    image = drivers / "WDMHOST.SYS"
    image.write_bytes(b"foreign host")
    before = record.read_bytes()
    receipt = (kit / "DESKTOP.VER").read_bytes()
    attempt = subprocess.run(args, cwd=case, env=opts, timeout=15)
    if (attempt.returncode != 2 or record.read_bytes() != before
            or (kit / "DESKTOP.VER").read_bytes() != receipt or image.read_bytes() != b"foreign host"
            or (kit / "UNINST.EXE").exists()):
        raise RuntimeError("NT 4.0 repair changed the kit with a mismatched WDMHOST image")
    image.write_bytes(b"kit host")
    subprocess.run(args, cwd=case, env=opts, timeout=15, check=True)
    contents = record.read_text(encoding="ascii")
    if "WdmMaxLevel=" in contents or "WdmApproximate=2" not in contents or "Wdm600Files=1" not in contents:
        raise RuntimeError(f"NT 4.0 repair did not save WDM 6.00 settings: {contents}")
    print("DESKTOP Setup NT 4.0 repair refused a mismatched host and saved WDM 6.00 on the matching host")


def receipt_marks_key_loss(scratch, environment):
    for marker in ("5.0", "5.1|5.0", "5.1"):
        case = scratch / ("receipt-" + marker.replace("|", "-"))
        case.mkdir()
        shutil.copyfile(scratch / "plan.exe", case / "plan.exe")
        kit = case / "kit"
        kit.mkdir()
        (kit / "DESKTOP.VER").write_bytes(
            f"{KIT_VERSION}\r\nplaced\r\n\r\nW=1.10\r\nN={marker}\r\n".encode("ascii"))
        (case / "SYSTEM.INI").write_text("[WINWDM]\nWdmMaxLevel=1.10\nNdisMaxLevel=5.0\n",
                                         encoding="ascii")
        subprocess.run([str(case / "plan.exe"), "/S", "/TESTOS=WIN95", "/TESTRECOVERY"],
                       cwd=case, env=environment, timeout=15, check=True)
        record = (case / "record.ini").read_text(encoding="ascii")
        if "WdmMaxLevelValue=1.10" not in record or (
                ("NdisMaxLevelWritten=5.0" in record) != (marker != "5.1")):
            raise RuntimeError(f"Windows 95 receipt: wrong ownership for {marker}: {record}")
    print("DESKTOP Setup Windows 95 receipt: current, transitional and foreign text cases passed")


def recovery_flush_order(scratch, environment):
    for system in ("NT4", "WIN95"):
        case = scratch / system
        case.mkdir()
        shutil.copyfile(scratch / "plan.exe", case / "plan.exe")
        subprocess.run([str(case / "plan.exe"), "/S", f"/TESTOS={system}", "/TESTRECOVERY"],
                       cwd=case, env=environment, timeout=15, check=True)
        trace = (case / "recovery-trace.txt").read_text(encoding="ascii").splitlines()
        events = [line for line in trace if line.startswith(("FlushSetup", "place|", "service|"))
                  or line in ("write|HostService", "write|StaticVxD", "write|UninstallString",
                              "write|Wdm600Files")]
        kit = case / "kit"
        path_flush = f"FlushSetupPath|{kit / 'DESKTOP.VER'}"
        if system == "NT4":
            volume = f"FlushSetupVolume|{kit}"
            expected = [volume, "place|WINWDM.SYS", volume,
                        "service|host register", volume, "write|HostService",
                        "FlushSetupKey|host", "FlushSetupKey|kit", "write|Wdm600Files",
                        "FlushSetupKey|kit", "FlushSetupKey|host", "service|NTSVC install", "FlushSetupKey|base"]
            receipt_flush = volume
        else:
            files = ("UNINST.EXE", "INFO.EXE", "WINWDM.386",
                     "PORTCLS.SYS", "STREAM.SYS", "KS.SYS", "AUDIO/WDMWAV16.DRV")
            expected = [path_flush, "place|WINWDM.386"]
            expected += [f"FlushSetupPath|{kit / name}" for name in files]
            expected += ["write|StaticVxD", "FlushSetupKey|vxd", "write|Wdm600Files"]
            receipt_flush = path_flush
        expected += ["write|UninstallString", "FlushSetupKey|kit", receipt_flush]
        if events != expected:
            raise RuntimeError(f"DESKTOP {system} flush order: expected {expected}, got {events}")
    print("DESKTOP NT and Windows 95 flush order: passed")


def recovery_failure_log(scratch, environment):
    for system in ("NT4", "WIN95"):
        for failure, reason in (("arp", "write ARP InstallLocation"),
                                ("receipt", "write DESKTOP.VER (placed)")):
            case = scratch / (system + "-fail-" + failure)
            case.mkdir()
            shutil.copyfile(scratch / "plan.exe", case / "plan.exe")
            opts = dict(environment, TEMP=str(case), TMP=str(case), WK_TEST_BASE_FAILURE=failure)
            args = [str(case / "plan.exe"), "/S", f"/TESTOS={system}", "/TESTRECOVERY"]
            run = subprocess.run(args, cwd=case, env=opts, timeout=15)
            log_path = case / "WINWDM-SETUP.LOG"
            log = log_path.read_text(encoding="ascii") if log_path.is_file() else ""
            if run.returncode != 2 or reason + " failed" not in log:
                raise RuntimeError(f"DESKTOP {system} {failure}: exit {run.returncode}, log {log!r}")
            if any((case / "kit" / leaf).exists() for leaf in ("UNINST.EXE", "DESKTOP.VER")):
                raise RuntimeError(f"DESKTOP {system} {failure}: rollback left kit files")
    print("DESKTOP NT and Windows 95 silent ARP and receipt failures: logged and rolled back")


def desktop_setup_flushes_files_before_keys():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    base = source.split('Section "-WINWDM base"\n', 1)[1].split("\nSectionEnd", 1)[0]

    def ordered(body, *steps):
        offset = 0
        for step in steps:
            position = body.find(step, offset)
            if position < 0:
                raise RuntimeError("desktop_setup_flushes_files_before_keys: missing or out of order " + step)
            offset = position + len(step)

    ordered(source, "!macro FlushSetupPath", "CreateFileA", "FlushFileBuffers", "CloseHandle")
    ordered(source, "!macro FlushSetupKey", "RegOpenKeyExA", "RegFlushKey", "RegCloseKey")
    ordered(base, "Call CheckInstallDestination", "Call PreflightWindows7",
            "Call NotifyRepair", "Call RestoreDesktopReceiptMarks", 'SetOutPath "$INSTDIR"')
    base = re.sub(r'(?m)^ +StrCpy \$BaseOperation "[^"\n]*"\n', "", base)
    base = base.replace(" flush_failed", " failed").replace(" flush_rollback", " rollback")
    first_install = base.split("  Call RestoreDesktopReceiptMarks\n", 1)[1]
    first_payload = re.search(r'(?m)^[ \t]+(?:File |!insertmacro TargetDriver )', first_install)
    ordered(first_install[:first_payload.start()], "StrCpy $R0 pending", "Call WriteDesktopReceipt",
            "IfErrors failed", "  ${If} ${IsNT}\n"
            '    !insertmacro FlushSetupVolume "$INSTDIR" failed\n'
            "  ${Else}\n"
            r'    !insertmacro FlushSetupPath "$INSTDIR\${DESKTOP_RECEIPT}" failed' "\n"
            "  ${EndIf}\n")
    ordered(base, r'WriteUninstaller "$INSTDIR\UNINST.EXE"', 'FlushSetupVolume "$INSTDIR" failed',
            r'FlushSetupPath "$INSTDIR\UNINST.EXE" failed', "host register", '"HostService" "1"',
            'FlushSetupKey "${ARP}" rollback', "NTSVC.EXE\" install", 'FlushSetupKey "${KITKEY}" rollback')
    ordered(base, 'WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1',
            'FlushSetupKey "${ARP}" rollback', '"UninstallString"')
    ordered(base, r'FlushSetupPath "$INSTDIR\WINWDM.386" failed', r'"StaticVxD" "$INSTDIR\WINWDM.386"',
            'FlushSetupKey "${VXD}" rollback', '"UninstallString"', 'FlushSetupKey "${ARP}" rollback')
    install = base.split("    StrCmp $KeptBaseRegistration 1 kit_service_ready\n", 1)[1].split(
        "    kit_service_ready:\n", 1)[0]
    ordered(install, 'NTSVC.EXE" install', "IfErrors rollback",
            'StrCpy $KitServiceAttempted "1"', "StrCmp $0 0 0 rollback")
    ready = base.split("    kit_service_ready:\n", 1)[1].split("\n  ${Else}\n", 1)[0]
    ordered(ready, 'FlushSetupKey "${KITKEY}" rollback', '${If} $KeptBaseRegistration == 1',
            '${AndIf} $BaseDriverWritten == 1', "SetRebootFlag true", "${EndIf}")
    ordered(base, '${If} $RecoveredHost == "1"',
            r'${IfNot} ${FileExists} "$SYSDIR\drivers\WDMHOST.SYS"', 'StrCpy $RecoveredHostCopy 1',
            r'CopyFiles /SILENT "$INSTDIR\HOST\WDMHOST.SYS" "$SYSDIR\drivers"', 'IfErrors failed')
    rollback = base.split("\n  rollback:\n", 1)[1]
    ordered(rollback, 'StrCmp $RepairInstall "" 0 recovery_failed', '$KitServiceAttempted == "1"',
            'NTSVC.EXE" remove', '$0 != 0', 'Abort "The service is still registered.',
            r'Delete "$INSTDIR\WINWDM.SYS"')
    recovery = rollback.split("\n  recovery_failed:\n", 1)[1]
    ordered(recovery, '${If} $RecoveredHostCopy == 1', r'Delete "$SYSDIR\drivers\WDMHOST.SYS"',
            '${EndIf}', 'SetErrorLevel 2', 'Abort "Setup could not finish repairing the kit.')
    ndis = source.split('Section /o "NDIS layer (optional)" SecNdis\n', 1)[1].split("\nSectionEnd", 1)[0]
    ordered(ndis, 'WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue',
            'IfErrors ndis_failed', 'StrCpy $NdisCapWritten "1"',
            'FlushSetupKey "${HOSTKEY}" ndis_failed', '${Else}')
    ordered(ndis, 'WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"',
            'IfErrors ndis_failed', 'StrCpy $NdisIniWritten "record"',
            '!insertmacro Ndis620FlushRecord', 'IfErrors ndis_failed',
            r'WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"',
            'IfErrors ndis_failed', 'StrCpy $NdisIniWritten "1"',
            'FlushSetupKey "${ARP}" ndis_failed')
    ordered(function(source, "Ndis620Apply"),
            'Ndis620FlushFile $Ndis620File', 'WriteRegDWORD HKLM "${ARP}" "Ndis620" 2',
            'Ndis620FlushRecord', 'IfErrors apply_failed', '"Ndis620Stage" apply_done')
    hostctl = (SRC / "qa" / "hostctl.c").read_text(encoding="ascii")
    library = (SRC / "qa" / "hostctl_lib.h").read_text(encoding="ascii")
    ordered(hostctl, "static int hostPrepare", "CopyFile(", "FlushFileBuffers(")
    ordered(library, "static int HcHostRegister", "ops->prepare(", "ops->create(")
    print("desktop_setup_flushes_files_before_keys: passed")


def repair_message_guard():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    repair = function(source, "NotifyRepair")
    if not re.search(r'(?m)^  MessageBox MB_OK\|MB_ICONEXCLAMATION "\$0" /SD IDOK$', repair):
        raise RuntimeError("DESKTOP repair message needs /SD IDOK for silent Setup")


def display_name_guard():
    """The guard that holds the ARP DisplayName written and compared to one constant."""
    import check_nsis
    source = (INSTALLER / "desktop.nsi").read_bytes().decode("latin-1")
    if check_nsis.display_name_source(source):
        raise RuntimeError("display name guard failed on the production source")
    write = 'WriteRegStr HKLM "${ARP}" "DisplayName" "${KIT_DISPLAY_NAME}"'
    compare = 'StrCmp $0 "${KIT_DISPLAY_NAME}" 0 refuse'
    read = 'ReadRegStr $0 HKLM "${ARP}" "DisplayName"'
    altered = {
        "second write, odd spacing": source.replace(write, write + '\r\n  WriteRegStr  HKLM "${ARP}" "DisplayName" "Other"'),
        "second write, lower case": source.replace(write, write + '\r\n  writeregstr hklm "${ARP}" "displayname" "${KIT_DISPLAY_NAME}"'),
        "second write, unquoted": source.replace(write, write + '\r\n  WriteRegStr HKLM ${ARP} DisplayName Other'),
        "second compare": source.replace(compare, compare + '\r\n  ReadRegStr $0 HKLM "${ARP}" "DisplayName"\r\n  StrCmp $0 "Other" 0 refuse'),
        "read from HKCU": source.replace(read + '\r\n  StrCmp $0 "${KIT_DISPLAY_NAME}"', 'ReadRegStr $0 HKCU "${ARP}" "DisplayName"\r\n  StrCmp $0 "${KIT_DISPLAY_NAME}"'),
        "extra compare": source.replace(compare, compare + '\r\n  StrCmp $0 "Other" 0 refuse'),
        "write to HKCU": source.replace(write, write + '\r\n  WriteRegStr HKCU "${ARP}" "DisplayName" "x"'),
        "name in lower case": source.replace('!define KIT_DISPLAY_NAME "RDC WinWDM"', '!define KIT_DISPLAY_NAME "rdc winwdm"'),
        "empty operand as two quotes": source.replace('StrCmp $0 "" done refuse', "StrCmp $0 '\"\"' done refuse"),
        "literal compare after the version read": source.replace(
            'ReadRegStr $0 HKLM "${ARP}" "DisplayVersion"\r\n  StrCmp $0 "${KIT_VERSION}" current_version',
            'ReadRegStr $0 HKLM "${ARP}" "DisplayVersion"\r\n  StrCmp $0 "WINWDM" 0 refuse\r\n  StrCmp $0 "${KIT_VERSION}" current_version'),
        "literal compare, operands swapped": source.replace(compare, 'StrCmp "WINWDM" $0 0 refuse'),
        "literal write": source.replace(write, 'WriteRegStr HKLM "${ARP}" "DisplayName" "WINWDM"'),
        "literal compare": source.replace(compare, 'StrCmp $0 "WINWDM" 0 refuse'),
        "constant changed": source.replace('!define KIT_DISPLAY_NAME "RDC WinWDM"', '!define KIT_DISPLAY_NAME "WINWDM"'),
    }
    for label, text in altered.items():
        if text == source or not check_nsis.display_name_source(text):
            raise RuntimeError("display name guard missed: " + label)
    gui = (SRC / "gui" / "gui.c").read_bytes().decode("latin-1")
    info = re.search(r'#if defined\(WK_INFO\)\s+#define WINDOW_NAME "([^"]+)"\s+#define CLASS_NAME "([^"]+)"', gui)
    if not info or info[1] == info[2] or 'lpszClassName=CLASS_NAME' not in gui:
        raise RuntimeError("Info window class must be its own constant, apart from the caption")
    finds = re.findall(r'FindWindow \$\d "([^"]+)" "([^"]*)"', source)
    if finds != [(info[2], "")] * 2:
        raise RuntimeError("DESKTOP Setup must look Info up by its class")
    remove = (SRC / "qa" / "desktop_remove.c").read_text(encoding="ascii")
    lookups = re.findall(r'FindWindowA\("([^"]*)",([^)]+)\)', remove)
    if lookups != [(info[2], "NULL")] * 3:
        raise RuntimeError("the guest removal helper must look Info up by its class")
    main_body = gui.partition("int PASCAL WinMain")[2]
    order = [main_body.find(name) for name in ("WkUnsupportedKit()", "WkSetupParse(",
                                               "WkInstalledComponents(", "WkSetupComponents(")]
    if order != sorted(order) or -1 in order:
        raise RuntimeError("NT 3 Setup must refuse an unsupported kit before it judges the switches or the components")
    for old_group in ("ShowGroup(RDC WinWDM,1)", "CreateGroup(RDC WinWDM)", "DeleteGroup(RDC WinWDM)"):
        if old_group not in (SRC / "gui" / "dde.c").read_text(encoding="ascii"):
            raise RuntimeError("NT 3 Setup must use the RDC WinWDM Program Manager group: " + old_group)
    print(f"DESKTOP display name guard: production source clean, {len(altered)} altered copies caught")


def wizard_wpa_guard():
    """The NT 3.x wizard cannot run on the host, so its WPA box transitions are
    held as source: unticked at the start unless /WPA or an installed
    supplicant, untouched by the level radios, cleared only when the NDIS box
    is cleared, and no note that 5.1 ticks it."""
    gui = (SRC / "gui" / "gui.c").read_text(encoding="ascii").replace("\r\n", "\n")

    def faults(text):
        found = []
        radio = text.split("case BOX_NDIS_LEVEL:", 1)[1].split("return 0;", 1)[0]
        if "wpaBox" in radio:
            found.append("a level radio changes the WPA box")
        ndis_box = text.split("case BOX_NDIS:", 1)[1].split("return 0;", 1)[0]
        if "if (wpaBox && !ndisChoice())" not in ndis_box or "BM_SETCHECK,0,0" not in ndis_box:
            found.append("clearing the NDIS box does not clear only the WPA box")
        if "levels.network && levels.wireless,0" not in text or "WkSetupWpaDefault" in text:
            found.append("the WPA box start is not /WPA or installed only")
        if "checks the WPA box" in text:
            found.append("the 5.1 note is back")
        return found
    if faults(gui):
        raise RuntimeError("NT 3 Setup WPA box: " + "; ".join(faults(gui)))
    altered = (
        gui.replace("case BOX_NDIS_LEVEL: case BOX_NDIS_LEVEL+1: case BOX_NDIS_LEVEL+2:\n",
                    "case BOX_NDIS_LEVEL: case BOX_NDIS_LEVEL+1: case BOX_NDIS_LEVEL+2:\n            if (wpaBox) SendMessage(wpaBox,BM_SETCHECK,1,0);\n"),
        gui.replace("levels.network && levels.wireless,0", "levels.network,0"),
        gui.replace("if (wpaBox && !ndisChoice())", "if (wpaBox)"),
    )
    for text in altered:
        if text == gui or not faults(text):
            raise RuntimeError("NT 3 Setup WPA box guard missed an altered copy")
    print("NT 3 Setup WPA box: source guard clean, 3 altered copies caught")



def common_log_defaults():
    """Run the production macro and its two call guards against a mock registry."""
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    macro = re.search(r'^!macro InitCommonLogValues KEY\n(.*?)^!macroend$', source, re.M | re.S)
    host_guard = re.search(r'^  \$\{If\} \$HostMade == "1"\n'
                           r'    !insertmacro InitCommonLogValues "\$\{HOSTKEY\}"\n'
                           r'  \$\{EndIf\}$', source, re.M)
    diagnostics_guard = re.search(r'^    ClearErrors\n    StrCpy \$0 ""\n'
                                  r'    EnumRegValue \$0 HKLM "\$\{ARP\}\\Diagnostics" 0\n'
                                  r'    \$\{IfNot\} \$\{Errors\}\n'
                                  r'    \$\{AndIf\} \$0 != ""\n'
                                  r'      !insertmacro InitCommonLogValues "\$\{ARP\}\\Diagnostics"\n'
                                  r'    \$\{EndIf\}$', source, re.M)
    if not (macro and host_guard and diagnostics_guard and
            source.count("!insertmacro InitCommonLogValues ") == 2):
        raise RuntimeError("DESKTOP common log defaults: unexpected macro or call guards")

    host = "${HOSTKEY}"
    diagnostics = r"${ARP}\Diagnostics"

    def run(block, key, values, errors, host_made="1"):
        registry = {} if values is None else {key: values.copy()}
        r0 = "caller $0"
        stack = []
        active = []
        expanded = block.replace(f'!insertmacro InitCommonLogValues "{key}"',
                                 macro[1].replace("${KEY}", key))
        for line in expanded.splitlines():
            if not line.strip() or line.lstrip().startswith(";"):
                continue
            op, *args = shlex.split(line)
            if op in ("${If}", "${IfNot}", "${AndIf}"):
                conditions = {("${Errors}",): errors,
                              ("$HostMade", "==", "1"): host_made == "1",
                              ("$0", "!=", ""): r0 != "",
                              ("$0", "==", ""): r0 == "",
                              ("$0", "==", "1"): r0 == "1"}
                condition = conditions[tuple(args)]
                if tuple(args) == ("${Errors}",) and all(active):
                    errors = False  # IfErrors clears the flag.
                if op == "${AndIf}":
                    active[-1] = active[-1] and condition
                else:
                    active.append(not condition if op == "${IfNot}" else condition)
            elif op == "${Else}":
                active[-1] = not active[-1]
            elif op == "${EndIf}":
                active.pop()
            elif not all(active):
                continue
            elif op == "Push":
                stack.append(r0 if args == ["$0"] else args[0])
            elif op == "Pop" and args == ["$0"]:
                r0 = stack.pop()
            elif op in ("ClearErrors", "SetErrors") and not args:
                errors = op == "SetErrors"
            elif op == "StrCpy" and args == ["$0", ""]:
                r0 = ""
            elif op == "EnumRegValue" and args == ["$0", "HKLM", key, "0"]:
                r0 = next(iter(registry.get(key, {})), "")
                errors = not r0
            elif op == "ReadRegStr" and args[:3] == ["$0", "HKLM", key]:
                kind, r0 = registry.get(key, {}).get(args[3], (None, ""))
                # NSIS returns a DWORD as decimal text while setting Errors.
                if kind != "REG_SZ":
                    errors = True
            elif op == "WriteRegDWORD" and args[:2] == ["HKLM", key]:
                registry.setdefault(key, {})[args[2]] = ("REG_DWORD", args[3])
            else:
                raise RuntimeError("Unexpected common log instruction: " + line)
        if stack or active:
            raise RuntimeError("DESKTOP common log defaults: unbalanced stack or conditions")
        return registry.get(key), errors, r0

    defaults = {"LogLevel": ("REG_DWORD", "0"), "LogMirror": ("REG_DWORD", "0")}
    dwords = {"LogLevel": ("REG_DWORD", "3"), "LogMirror": ("REG_DWORD", "1")}
    strings = {"LogLevel": ("REG_SZ", ""), "LogMirror": ("REG_SZ", "1")}
    mixed = {"LogLevel": dwords["LogLevel"], "LogMirror": ("REG_SZ", "")}
    partial = {"LogLevel": dwords["LogLevel"]}
    other = {"Trace": ("REG_DWORD", "1")}
    for errors in (False, True):
        for values, expected in (({}, defaults), (dwords, dwords), (strings, strings),
                                 (mixed, mixed), (partial, {**defaults, **partial})):
            if run(host_guard[0], host, values, errors) != (expected, errors, "caller $0"):
                raise RuntimeError("DESKTOP common log defaults: values, error flag or $0 changed unexpectedly")
        if run(host_guard[0], host, None, errors, host_made="0") != (None, errors, "caller $0"):
            raise RuntimeError("DESKTOP common log defaults: wrote values without making a host")
    for values, expected in ((None, None), ({}, {}), (other, {**other, **defaults})):
        if run(diagnostics_guard[0], diagnostics, values, False)[0] != expected:
            raise RuntimeError("DESKTOP common log defaults: unexpected Diagnostics values")
    print("DESKTOP common log defaults: PASS (mock registry and production call guards)")


def info_host_menu_guard():
    """Info's Drivers menu offers the WDM driver host only on NT 3.1 to 4.0:
    its box tells the user to run HOSTCTL install, which Windows 2000 and
    later refuse."""
    gui = (SRC / "gui" / "gui.c").read_text(encoding="ascii").replace("\r\n", "\n")

    def faults(text):
        menu = text.split("if (WkNtHost()) {", 1)[1].split("SetMenu(w, bar)", 1)[0]
        found = []
        if "BOOL host = (GetVersion() & 0xff) < 5;" not in menu:
            found.append("the host item is not tied to NT 3.1 to 4.0")
        guarded = menu.split("(host && (", 1)
        if len(guarded) != 2 or "MENU_HOST_STATUS" not in guarded[1].split(")))", 1)[0] \
                or "MENU_HOST_STATUS" in guarded[0]:
            found.append("the host item is appended outside the NT 3.1 to 4.0 test")
        return found
    if faults(gui):
        raise RuntimeError("Info Drivers menu: " + "; ".join(faults(gui)))
    altered = (
        gui.replace("BOOL host = (GetVersion() & 0xff) < 5;", "BOOL host = TRUE;"),
        gui.replace("(host && (!AppendMenuA(drivers, MF_SEPARATOR, 0, NULL) ||\n"
                    "                          !AppendMenuA(drivers, MF_STRING, MENU_HOST_STATUS, \"WDM driver &host...\"))) ||",
                    "!AppendMenuA(drivers, MF_SEPARATOR, 0, NULL) ||\n"
                    "                !AppendMenuA(drivers, MF_STRING, MENU_HOST_STATUS, \"WDM driver &host...\") ||"),
    )
    for text in altered:
        if text == gui or not faults(text):
            raise RuntimeError("Info Drivers menu guard missed an altered copy")
    print("Info Drivers menu: host item on NT 3.1 to 4.0 only, 2 altered copies caught")


def ndis95_time_faults(source):
    section = nsi_text_block(source, 'Section /o "NDIS layer (optional)" SecNdis', 'SectionEnd')
    uninstall = nsi_text_block(source, 'Section "Uninstall"', 'SectionEnd')
    place = function(source, "PlaceNdis95Time")
    cleanup = function(source, "NdisCleanup")
    release_log = function(source, "un.Ndis95ReleaseLogged")
    remove = function(source, "RemoveNdis95Time")
    run = nsi_text_block(source, "!macro RunNdis95", "!macroend")
    win95 = '  ${If} $LevelSystem == "WIN95"\n  ${OrIf} $LevelSystem == "WIN95R2"\n'
    retail = '    ${If} $LevelSystem == "WIN95"\n'
    placement = (retail + '      Call PlaceNdis95Time\n'
                 '      IfErrors ndis_failed\n    ${EndIf}\n')
    fresh = ('  ${Else}\n' + placement + '    !insertmacro PlaceNdisFile WKNDIS95.INF')
    maintenance = ('  ndis95_maintain:\n    StrCpy $NdisStarted 1\n'
                   + placement + '    Goto ndis_installed\n')
    retained = '  ndis_retained:\n' + placement + '    Goto ndis_settings\n'
    if (fresh not in section or maintenance not in section or retained not in section
            or source.count("Call PlaceNdis95Time\n") != 3
            or '!insertmacro PlaceNdisFile RDCN95.SYS "../build/RDCN95.SYS" '
               '$Ndis95Files 4 "$SYSDIR" $RepairInstall' not in place):
        yield "placement is required on Windows 95 retail only"

    scan = '!insertmacro RunNdis95 scan'
    notices = (r'      [^\n]*\n'
               r'      \$\{If\} \$0 == 0\n'
               r'        MessageBox [^\n]*Setup adopted any eligible native network adapters[^\n]*\n'
               r'      \$\{Else\}\n'
               r'        MessageBox [^\n]*Setup could not finish scanning for eligible native network adapters[^\n]*\n'
               r'      \$\{EndIf\}\n    \$\{EndIf\}\n')
    if (not re.search(re.escape(retail + '      ' + scan + '\n') + notices, section)
            or source.count(scan) != 1
            or not section.find('  ndis_installed:') < section.find(scan)):
        yield "scan and adoption notices are required on Windows 95 retail only"

    logged = (nsi_text_block(source, "!macro Ndis95Logged", "!macroend")
              if "!macro Ndis95Logged" in source else "")
    if ('!insertmacro Ndis95Logged "${verb}"' not in run
            or 'LogNdis95Result "${verb}" ""' not in run
            or 'kernel32::CreateFileA(t "$TEMP\\WINWDM-SETUP.LOG"' not in logged
            or 'kernel32::SetFilePointer(p r2, i 0, p 0, i 2)' not in logged
            or 'p r2, p r2, p r2) p .r3' not in logged
            or 'kernel32::CreateProcessA(p 0, t r5, p 0, p 0, i 1,' not in logged
            or 'kernel32::WaitForSingleObject(p r5, i -1)' not in logged):
        yield "scan must append HOSTCTL output to the Setup log"

    release = 'Call un.Ndis95ReleaseLogged'
    host_delete = r'Delete /REBOOTOK "$INSTDIR\HOSTCTL.EXE"'
    if (win95 + '    ' + release not in uninstall or source.count(release) != 1
            or release + '\n    !insertmacro LogNdis95Result "release all" "un."' not in uninstall
            or '!insertmacro Ndis95Logged "release all"' not in release_log
            or host_delete not in uninstall
            or not uninstall.find(release) < uninstall.find(host_delete)
            or not uninstall.find(release) < uninstall.find("!insertmacro RemoveKitRecords")):
        yield "release must precede removal of HOSTCTL and kit records on Windows 95"

    ownership = r'ReadRegDWORD $0 HKLM "${ARP}" "Ndis95Time"'
    guard = ownership + '\n    ${IfNot} ${Errors}\n    ${AndIf} $0 == 1\n'
    if (guard + r'      ${If} ${FileExists} "$SYSDIR\RDCN95.SYS"' + '\n        ClearErrors\n'
            + r'        Delete /REBOOTOK "$SYSDIR\RDCN95.SYS"' not in uninstall
            or source.count(r'Delete /REBOOTOK "$SYSDIR\RDCN95.SYS"') != 1
            or ownership + '\n  ${IfNot} ${Errors}\n  ${AndIf} $0 == 1\n'
               r'    !insertmacro RemoveOwnedFile "$SYSDIR\RDCN95.SYS"' not in remove
            or r'WriteRegDWORD HKLM "${ARP}" "Ndis95Time" 1' not in place
            or r'!insertmacro FlushSetupPath "$SYSDIR\RDCN95.SYS" ndis_failed' not in place
            or '  ${If} $Ndis95Files & 4\n'
               r'    !insertmacro UndoNdisFile RDCN95.SYS $Ndis95Files 4 "$SYSDIR"' not in cleanup):
        yield "template removal must be ownership-guarded"


def ndis95_time_policy():
    source = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    faults = list(ndis95_time_faults(source))
    if faults:
        raise RuntimeError("; ".join(faults))
    reuse = 'RDCN95.SYS "../build/RDCN95.SYS" $Ndis95Files 4 "$SYSDIR" $RepairInstall'
    changed = source.replace(reuse, reuse.replace("$RepairInstall", "1"))
    if not any(fault.startswith("placement") for fault in ndis95_time_faults(changed)):
        raise RuntimeError("DESKTOP NDIS 95 policy missed unconditional reuse")
    retail = '    ${If} $LevelSystem == "WIN95"\n'
    osr2 = '    ${OrIf} $LevelSystem == "WIN95R2"\n'
    maintenance = '  ndis95_maintain:\n    StrCpy $NdisStarted 1\n'
    for path, gate, old_gate, expected in (
        ("fresh install", '  ${Else}\n' + retail + '      Call PlaceNdis95Time',
         '  ${Else}\n' + retail + osr2 + '      Call PlaceNdis95Time', 'placement'),
        ("maintenance", maintenance + retail,
         maintenance + retail + osr2, 'placement'),
        ("retained files", '  ndis_retained:\n' + retail,
         '  ndis_retained:\n' + retail + osr2, 'placement'),
        ("scan and notice", retail + '      !insertmacro RunNdis95 scan',
         retail + osr2 + '      !insertmacro RunNdis95 scan', 'scan'),
    ):
        if source.count(gate) != 1 or not any(
            fault.startswith(expected)
            for fault in ndis95_time_faults(source.replace(gate, old_gate, 1))
        ):
            raise RuntimeError(f"DESKTOP NDIS 95 policy missed OSR2 in {path}")
        print(f"DESKTOP NDIS 95 policy caught OSR2 in {path}")

    # Remove each protected statement in memory so the production source
    # remains available to the other checks and concurrent readers.
    for snippet, expected in (
        ('  !insertmacro PlaceNdisFile RDCN95.SYS', 'placement'),
        ('      !insertmacro RunNdis95 scan', 'scan'),
        ('  !insertmacro Ndis95Logged "${verb}"', 'scan'),
        ("  System::Call 'kernel32::CreateProcessA(p 0, t r5, p 0, p 0, i 1,",
         'scan'),
        ('    Call un.Ndis95ReleaseLogged', 'release'),
        (r"""    ReadRegDWORD $0 HKLM "${ARP}" "Ndis95Time"
    ${IfNot} ${Errors}
    ${AndIf} $0 == 1""", 'template removal'),
    ):
        pattern = r"(?m)^" + re.escape(snippet) + r"[^\n]*\n"
        changed, count = re.subn(pattern, "", source)
        if count != 1 or not any(fault.startswith(expected) for fault in ndis95_time_faults(changed)):
            raise RuntimeError(f"DESKTOP NDIS 95 policy missed removal of {snippet}")
        print(f"DESKTOP NDIS 95 policy caught removal of {snippet.splitlines()[0].strip()}")


def main():
    desktop = (INSTALLER / "desktop.nsi").read_text(encoding="ascii")
    native = (INSTALLER / "setup_xp_native_kmdf.nsh").read_text(encoding="ascii")
    faults = xp_native_kmdf_source(desktop, native) + installer_review_source(installer_scripts())
    if faults:
        raise RuntimeError("\n".join(faults))
    docs = SRC.parent / "docs" / "using"
    install = (docs / "install.md").read_text(encoding="ascii")
    ndis = (docs / "ndis.md").read_text(encoding="ascii")
    step = next(line for line in install.splitlines() if line.startswith("4. Tick **NDIS 6.20"))
    if ("supplies the compatible RDC WinWDM framework pair" not in step
            or "Prepare both before running Setup" in step):
        raise RuntimeError("DESKTOP Setup instructions must describe automatic x86 framework placement")
    for name, guide in (("install.md", install), ("ndis.md", ndis)):
        if "Silent Setup returns 3010" not in guide:
            raise RuntimeError(f"{name} must describe the silent restart exit code")
    exit_table = install.partition("### Exit codes")[2].partition("\n## ")[0]
    if "| 3010 |" not in exit_table:
        raise RuntimeError("install.md must list 3010 in the exit codes table")
    for name, guide in (("install.md", install), ("ndis.md", ndis)):
        if not re.search(r"(?is)child.{0,100}on Windows 2000.{0,100}returns 3010|"
                         r"child.{0,80}\n.{0,80}on Windows 2000.{0,100}returns 3010|"
                         r"On Windows 2000, the child returns 3010", guide):
            raise RuntimeError(f"{name} must describe the Windows 2000 child restart exit code")
    print("DESKTOP Setup XP native KMDF policy: source and guide checks passed")
    ndis95_time_policy()
    common_log_defaults()
    wizard_wpa_guard()
    info_host_menu_guard()
    display_name_guard()
    check_uninstall_logs()
    repair_message_guard()
    desktop_setup_flushes_files_before_keys()
    if sys.argv[1:] == ["--source-only"]:
        return 0
    if os.name == "nt":
        makensis = shutil.which(os.environ.get("MAKENSIS", "makensis"))
        if makensis:
            kmdf_level_page(makensis)
            if sys.argv[1:] != ["--kmdf-level-page"]:
                on_windows(makensis)
            return 0
    elif sys.platform == "linux":
        # Run the test with native Windows Python under WSL, so both NSIS
        # and the compiled policy program use ordinary Windows paths.
        python = shutil.which("python.exe")
        wslpath = shutil.which("wslpath")
        if python and wslpath and shutil.which("makensis.exe"):
            script = subprocess.check_output([wslpath, "-w", str(Path(__file__).resolve())], text=True).strip()
            return subprocess.run([python, "-B", script, *sys.argv[1:]]).returncode
    print("DESKTOP Setup policy: skipped (requires Windows makensis and Windows execution)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
