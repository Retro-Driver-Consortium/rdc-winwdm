; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
!include "setup_level_data.nsh"
!include "setup_system.nsh"

Var NativeText
Var NativeWdm
Var DefaultWdm
Var WdmStates
Var WdmReason
Var Wdm600Reason
Var Target
Var WdmValue
Var Approximate
Var ApproxBox
Var KmdfBox
Var Wdm9x
Var Wdm0
Var Wdm1
Var Wdm2
Var Wdm3
Var Wdm4
Var WdmRequested
Var WdmCeiling
Var Wdm600Clicked
Var Wdm600Repair
Var WdmNtAddon
Var Wdm600Machine
Var WdmLevelPageChoice
Var WdmPageChanged
!ifndef KMDF_NEEDS_LEVEL600_VAR
; 1 for own KMDF on native NT, 2 for a new Microsoft install on legacy NT,
; 3 for Microsoft KMDF already installed on legacy NT.
Var KmdfNeedsLevel600
Var KmdfPreviousWdmTarget
; The approximate opt-in before Microsoft's KMDF route on NT 4.0 raised the
; level to WDM 6.00, restored when that route is no longer chosen.
Var KmdfPreviousApproximate
!endif
Var Maintenance
Var CurrentWdm
Var CurrentApproximate

!macro CheckLevel kind index version number label
  ${If} $Level${kind}Input == "${version}"
    StrCpy $0 $${kind}States 1 ${index}
    ${If} $0 == "O"
    ${OrIf} $0 == "A"
      StrCpy $${kind}Value ${number}
      ${If} $0 == "A"
      ${AndIf} $NativeWdm == ""
      ${AndIf} $Approximate != 1
        StrCpy $${kind}Value ""
      ${EndIf}
    ${EndIf}
  ${EndIf}
!macroend
!macro LevelRadio kind index version number label
  StrCpy $0 "${label}"
  StrCpy $1 $${kind}States 1 ${index}
  !if "${version}" == "1.20"
    ; These systems use the 1.20 token for the native choice in Setup.
    ${If} $LevelSystem == "WIN2003"
    ${OrIf} $LevelSystem == "WINVISTA"
      StrCpy $0 "Use the system's WDM level"
    ${EndIf}
  !endif
  ${If} $Maintenance == 1
  ${AndIf} $Current${kind} == "${version}"
    StrCpy $0 "$0 (current)"
  ${ElseIf} $Default${kind} == "${version}"
    StrCpy $0 "$0 (default)"
  ${ElseIf} $1 == "A"
    StrCpy $0 "$0 - approximate"
  ${EndIf}
  ; Two columns leave room for the longer captions.
  IntOp $2 ${index} / 2
  IntOp $2 $2 * 16
  IntOp $2 $2 + 29
  StrCpy $4 151
  IntOp $3 ${index} % 2
  IntOp $3 $3 * $4
  IntOp $3 $3 + 6
  ${If} $3 != 6
    IntOp $4 298 - $3
  ${EndIf}
  StrCpy $1 16
  ${If} "${index}" == "4"
    StrCpy $1 9
  ${EndIf}
  ${If} "${index}" == "0"
    ${NSD_CreateFirstRadioButton} $3u $2u $4u $1u "$0"
  ${Else}
    ${NSD_CreateRadioButton} $3u $2u $4u $1u "$0"
  ${EndIf}
  Pop $${kind}${index}
  ${If} $Level${kind}Input == "${version}"
    ${NSD_Check} $${kind}${index}
  ${EndIf}
!macroend

!macro EnableLevel kind index version number label
  StrCpy $0 $${kind}States 1 ${index}
  StrCpy $1 1
  ${If} $0 == "G"
    StrCpy $1 0
  ${ElseIf} $0 == "A"
  ${AndIf} $NativeWdm == ""
  ${AndIf} $Approximate != 1
    StrCpy $1 0
  ${EndIf}
  EnableWindow $${kind}${index} $1
!macroend

!macro ReadLevel kind index version number label
  ${NSD_GetState} $${kind}${index} $0
  ${If} $0 == 1
    StrCpy $Level${kind}Input "${version}"
  ${EndIf}
!macroend

Var LevelWdmInput

!define WDM600_VISTA_AMD64 "WDM 6.00 for adopted drivers on 64-bit Windows Vista is deferred."

!macro LevelFunctions
Function DetectLevelSystem
  StrCpy $WdmLevelPageChoice 0
  Call ReadLevelSystem
  StrCmp $LevelSystem "" unknown_system
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
    ; NTKERN can be packed into VMM32.VXD.
    IfFileExists "$SYSDIR\VMM32\NTKERN.VXD" +3
    IfFileExists "$SYSDIR\NTKERN.VXD" +2
      IfFileExists "$SYSDIR\VMM32.VXD" 0 missing_ntkern
  ${EndIf}
  !insertmacro LoadLevelPolicy
  ${If} $LevelSystem == "WIN2000"
    StrCpy $WdmNtAddon 1
  ${ElseIf} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
  ${OrIf} $LevelSystem == "WINVISTA"
    StrCpy $WdmNtAddon 1
    ; Only the separate XP-and-later template path needs the native machine.
    Call Wdm600NativeMachine
    StrCmp $Wdm600Machine "" unknown_machine
  ${EndIf}
  Return
  unknown_system:
    StrCpy $0 "Unsupported or undetected Windows version"
    Goto bad_system
  missing_ntkern:
    StrCpy $0 "Windows 98 has no NTKERN.VXD or VMM32.VXD"
    Goto bad_system
  unknown_machine:
    StrCpy $0 "Unsupported or undetected native architecture"
  bad_system:
    Push "$0 (system=$LevelSystem, machine=$Wdm600Machine)"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Use DESKTOP Setup on Windows 95, 98, Me, NT 4.0, 2000, XP, Server 2003 or Vista on a supported architecture." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

; Read whole switches so a second WDM level cannot hide an invalid one.
Function ReadLevelSwitches
  Call SwitchLine
  StrCpy $1 ""
  next_char:
    StrCpy $2 $0 1
    StrCpy $0 $0 "" 1
    StrCmp $2 '"' next_char
    StrCmp $2 "" token
    StrCmp $2 " " token
    StrCmp $2 "$\t" token
    StrCpy $1 "$1$2"
    Goto next_char
  token:
    StrCpy $3 $1 5
    ${If} $3 == "/WDM="
      StrCmp $WdmRequested "" 0 invalid
      StrCpy $WdmRequested $1 "" 5
      StrCmp $WdmRequested "" invalid
      StrCmp $WdmRequested "1.0" 0 +2
        StrCpy $WdmRequested "1.00"
      StrCmp $WdmRequested "6.0" 0 +2
        StrCpy $WdmRequested "6.00"
    ${ElseIf} $1 == "/WDM120"
      StrCpy $Approximate 1
    ${ElseIf} $1 != ""
      ; The KMDF parser reads its own values, including quoted paths.
      StrCpy $3 $1 6
      StrCpy $4 $1 9
      ${If} $3 != "/KMDF="
      ${AndIf} $4 != "/KMDFDIR="
      ${AndIf} $1 != "/ACCEPTMSLICENSE"
      ${AndIf} $1 != "/REMOVE-KMDF"
      ${AndIf} $1 != "/SOUND95=on"
      ${AndIf} $1 != "/SOUND95=1"
      ${AndIf} $1 != "/SOUND95=off"
      ${AndIf} $1 != "/SOUND95=0"
      ${AndIf} $1 != "/Winmm95Test"
        ; These switches belong to the NSIS engine. /D= consumes the tail.
        StrCpy $3 $1 3
        StrCmpS $3 "/D=" done
        StrCmpS $1 "/S" known_switch
        StrCmpS $1 "/NCRC" known_switch invalid
      ${EndIf}
    ${EndIf}
    known_switch:
    StrCpy $1 ""
    StrCmp $2 "" done next_char
  invalid:
    StrCpy $0 "Unknown Setup switch or malformed, empty or repeated WDM switch"
    Call InvalidLevels
  done:
FunctionEnd

Function InvalidLevels
  Push "Invalid or unavailable reported level or Setup switch. $0. $WdmReason (system=$LevelSystem, machine=$Wdm600Machine)"
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable reported level or Setup switch. $WdmReason" /SD IDOK
  SetErrorLevel 2
  Abort
FunctionEnd

; A new 9x level request stands on its own. Inherit the installed opt-in
; only when Setup is keeping the current choice.
Function ApplyWdmRequest
  ${If} $NativeWdm == ""
  ${AndIf} $Approximate == ""
    ${If} $Wdm9x != 1
    ${OrIf} $WdmRequested == ""
      StrCpy $Approximate $CurrentApproximate
      StrCmp $Approximate 2 0 +2
        StrCpy $Target "6.00"
    ${EndIf}
  ${EndIf}
  ${If} $WdmRequested != ""
    StrCpy $Target $WdmRequested
  ${ElseIf} $Wdm9x == 1
  ${AndIf} $NativeWdm == ""
    ; A ceiling stored in SYSTEM.INI is not an opt-in.
    ${If} $Approximate == ""
      StrCpy $Target $DefaultWdm
    ${ElseIf} $Approximate == 1
    ${AndIf} $Target == "6.00"
      StrCpy $Target "1.20"
    ${EndIf}
  ${EndIf}
FunctionEnd

Function ValidateNativeWdmChoice
  StrCpy $0 ""
  ${If} $LevelSystem == "WINVISTA"
  ${AndIf} $Wdm600Machine == amd64
  ${AndIf} $Target == "6.00"
    StrCpy $0 "${WDM600_VISTA_AMD64}"
  ${ElseIf} $WdmNtAddon == 1
  ${AndIf} $KmdfNeedsLevel600 == 1
  ${AndIf} $Target != "6.00"
    StrCpy $0 "The selected KMDF route requires WDM 6.00."
  ${EndIf}
FunctionEnd

; Use the same state for the radio and command line.
Function ResolveLevels
  StrCpy $WdmValue ""
  StrCpy $LevelWdmInput $Target
  ${If} $Wdm9x == 1
  ${AndIf} $NativeWdm == ""
  ${AndIf} $WdmRequested == "1.20"
  ${AndIf} $Target == "1.20"
    StrCpy $Approximate 1
  ${EndIf}
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $WdmNtAddon == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmLevelPageChoice != 1
    StrCpy $Target "6.00"
    StrCpy $LevelWdmInput $Target
  ${EndIf}
  ; The own KMDF route on 98 FE, SE and Me raises the level too (record 0146).
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $Wdm9x == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmLevelPageChoice != 1
    StrCpy $Target "6.00"
    StrCpy $LevelWdmInput $Target
  ${EndIf}
  ; Microsoft's KMDF route on NT 4.0 binds only at the host's WDM 6.00, the
  ; option WdmApproximate 2 (record 0086, section 5; maintainers): Setup
  ; selects it with that route. A maintenance run adding KMDF first needs
  ; an installed host configured for 6.00.
  ${If} $KmdfNeedsLevel600 == 3
  ${AndIf} $Target != "6.00"
    ${If} $WdmRequested != ""
    ${OrIf} $WdmLevelPageChoice == 1
      StrCpy $WdmReason "Remove Microsoft's KMDF before choosing a WDM level below 6.00."
      StrCpy $0 "Microsoft's KMDF is already installed"
      Call InvalidLevels
    ${EndIf}
  ${EndIf}
  ${If} $KmdfNeedsLevel600 == 2
    ${If} $Target != "6.00"
      ${If} $WdmRequested != ""
      ${OrIf} $WdmLevelPageChoice == 1
        StrCpy $WdmReason "Microsoft's KMDF (/KMDF=1.9 or /KMDF=1.11) on Windows NT 4.0 needs WDM 6.00."
        StrCpy $0 "Microsoft's KMDF route needs WDM 6.00"
        Call InvalidLevels
      ${EndIf}
    ${EndIf}
    ${If} $Maintenance == 1
    ${AndIf} $CurrentWdm != "6.00"
      StrCpy $WdmReason "Microsoft's KMDF on Windows NT 4.0 needs WDM 6.00. Run HOSTCTL wdm120 600, restart Windows, then add KMDF."
      StrCpy $0 "Microsoft's KMDF route needs WDM 6.00 and the installed host keeps a lower level"
      Call InvalidLevels
    ${EndIf}
  ${EndIf}
  ${If} $KmdfNeedsLevel600 == 2
  ${OrIf} $KmdfNeedsLevel600 == 3
    StrCpy $Target "6.00"
    StrCpy $Approximate 1
    StrCpy $LevelWdmInput $Target
  ${EndIf}
  !insertmacro WdmLevels CheckLevel
  ${If} $WdmNtAddon == 1
    StrCpy $Approximate ""
    ${If} $WdmValue == 0x600
      StrCpy $Approximate 2
    ${ElseIf} $LevelSystem == "WIN2000"
    ${AndIf} $WdmValue == 0x120
      StrCpy $Approximate 1
    ${EndIf}
  ${EndIf}
  ${If} $Wdm9x == 1
  ${AndIf} $Target == "6.00"
    StrCpy $Approximate 2
    StrCpy $WdmValue 0x600
  ${ElseIf} $Wdm9x == 1
  ${AndIf} $NativeWdm != ""
    StrCpy $Approximate ""
    ${If} $Target == "1.20"
    ${AndIf} $WdmValue != ""
      StrCpy $Approximate 1
    ${EndIf}
  ${EndIf}
  ; WDM 6.00 is the opt-in value 2 with no WdmMaxLevel. An explicit 6.00
  ; (/WDM=6.0 or a click) clears a remaining nonzero ceiling.
  ; Unrelated maintenance keeps that ceiling.
  StrCpy $Wdm600Repair ""
  ${If} $Maintenance == 1
  ${AndIf} $Target == "6.00"
  ${AndIf} $CurrentWdm == "6.00"
  ${AndIf} $WdmCeiling != ""
  ${AndIf} $WdmCeiling != 0
    ${If} $WdmRequested == "6.00"
    ${OrIf} $Wdm600Clicked == 1
      StrCpy $Wdm600Repair 1
    ${EndIf}
  ${EndIf}
FunctionEnd

Function ChooseWdm600
  Pop $0
  StrCpy $Wdm600Clicked 1
FunctionEnd

; An embedded quote could change which arguments reach HOSTCTL.

Function LevelAvailability
  ${If} $Wdm9x != 1
    !insertmacro WdmLevels EnableLevel
    ${If} $KmdfNeedsLevel600 == 2
    ${OrIf} $KmdfNeedsLevel600 == 3
      EnableWindow $Wdm0 0
      EnableWindow $Wdm1 0
      EnableWindow $Wdm2 0
      EnableWindow $Wdm3 0
      EnableWindow $ApproxBox 0
    ${EndIf}
  ${EndIf}
FunctionEnd

Function CreateWdm9xChoice
  StrCpy $0 "Use the system's WDM level"
  ${If} $NativeWdm == ""
    StrCpy $0 "Report WDM 1.00"
  ${EndIf}
  StrCpy $1 "(default)"
  ${If} $Maintenance == 1
  ${AndIf} $CurrentApproximate == ""
    StrCpy $1 "(default, current)"
  ${EndIf}
  ${NSD_CreateFirstRadioButton} 6u 30u 143u 10u "$0 $1"
  Pop $Wdm0
  ; Only the 9x page calls this function. The 98 family keeps its native level.
  ${If} $NativeWdm == ""
    StrCpy $0 "Report WDM 1.20 (approximate)"
    StrCpy $1 "Report WDM 6.00 (approximate)"
  ${Else}
    StrCpy $0 "Add WDM 1.20 services (approximate)"
    StrCpy $1 "Add WDM 6.00 services (approximate)"
  ${EndIf}
  ${NSD_CreateRadioButton} 151u 30u 143u 10u "$0"
  Pop $Wdm1
  ${NSD_CreateRadioButton} 6u 42u 288u 10u "$1"
  Pop $Wdm2
  ${If} $Approximate == 2
    ${NSD_Check} $Wdm2
  ${ElseIf} $Approximate == 1
    ${NSD_Check} $Wdm1
  ${Else}
    ${NSD_Check} $Wdm0
  ${EndIf}
  ; The explanation of "approximate" (maintainers' wording); Windows 95 adds its own limit.
  StrCpy $2 ""
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    StrCpy $2 " On Windows 95, time and processor functions are more limited."
  ${EndIf}
  ${If} $NativeWdm != ""
    StrCpy $2 "$2 On Windows 98 and Me both choices keep the system's WDM level."
  ${EndIf}
  ${NSD_CreateLabel} 6u 54u 288u 32u "WDM 6.00 adds Windows Vista and 7 kernel functions for newer drivers. Approximate: some functions are simplified, so they work for most drivers but do not behave exactly as on Windows Vista or 7.$2"
FunctionEnd

Function ToggleApproximate
  Pop $0
  ${NSD_GetState} $ApproxBox $Approximate
  ${If} $Approximate != 1
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ${NSD_Uncheck} $Wdm1
      ${NSD_Uncheck} $Wdm2
      ${NSD_Uncheck} $Wdm3
      ${NSD_Check} $Wdm0
    ${Else}
      ${NSD_GetState} $Wdm4 $0
      ${If} $0 == 1
        ${NSD_Uncheck} $Wdm4
        ${NSD_Check} $Wdm2
      ${EndIf}
      ${NSD_GetState} $Wdm3 $0
      ${If} $0 == 1
        ${NSD_Uncheck} $Wdm3
        ${NSD_Check} $Wdm2
      ${EndIf}
    ${EndIf}
  ${EndIf}
  Call LevelAvailability
FunctionEnd

Function TargetPage
  !insertmacro MUI_HEADER_TEXT "Reported levels" "Choose reported levels."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateLabel} 0 0 100% 21u "$NativeText"
  Pop $0
  ; MUI's inner page is 300 by 140 dialog units.
  ${NSD_CreateGroupBox} 0 21u 100% 66u "WDM level"
  Pop $0
  Call KmdfUpdateLevel600
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $WdmNtAddon == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmLevelPageChoice != 1
    StrCpy $Target "6.00"
  ${EndIf}
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $Wdm9x == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmLevelPageChoice != 1
    StrCpy $Target "6.00"
  ${EndIf}
  ; Microsoft's KMDF on NT 4.0: the only permitted choice.
  ${If} $KmdfNeedsLevel600 == 2
  ${OrIf} $KmdfNeedsLevel600 == 3
    StrCpy $Target "6.00"
    StrCpy $Approximate 1
  ${EndIf}
  StrCpy $LevelWdmInput $Target
  ${If} $Wdm9x == 1
    Call CreateWdm9xChoice
  ${Else}
    !insertmacro WdmLevels LevelRadio
    ${NSD_OnClick} $Wdm4 ChooseWdm600
  ${EndIf}
  ${If} $Wdm9x == 1
    ; CreateWdm9xChoice leaves its explanation's handle on the stack.
  ${ElseIf} $NativeWdm == ""
    ${NSD_CreateCheckbox} 157u 61u 137u 9u "Enable approximate WDM"
    Pop $ApproxBox
    ${NSD_AddStyle} $ApproxBox ${WS_GROUP}
    ${NSD_SetState} $ApproxBox $Approximate
    ${NSD_OnClick} $ApproxBox ToggleApproximate
    ${If} $KmdfNeedsLevel600 == 2
    ${OrIf} $KmdfNeedsLevel600 == 3
      ${NSD_CreateLabel} 6u 70u 288u 16u "Microsoft's KMDF requires WDM 6.00."
    ${Else}
      ${NSD_CreateLabel} 6u 70u 288u 16u "Warning: WDM 1.20 and 6.00 need the opt-in. WDM 1.00 enables Windows 98 driver paths."
    ${EndIf}
  ${Else}
    ${If} $WdmReason != ""
      StrCpy $0 "WDM 1.20: $WdmReason."
    ${Else}
      StrCpy $0 "WDM 1.20 supplies limited functions for drivers that use the supplement."
    ${EndIf}
    ${If} $Wdm600Reason != ""
      StrCpy $0 "$0 $Wdm600Reason"
    ${EndIf}
    ${NSD_CreateLabel} 6u 71u 288u 16u "$0"
  ${EndIf}
  Pop $0
  ; Match the section's visibility and read-only state on this page.
  StrCpy $KmdfBox 0
  SectionGetText ${SecKmdf} $0
  ${If} $0 != ""
    ${NSD_CreateCheckbox} 6u 93u 288u 12u "KMDF framework (optional)"
    Pop $KmdfBox
    ${NSD_AddStyle} $KmdfBox ${WS_GROUP}
    ${If} ${SectionIsSelected} ${SecKmdf}
      ${NSD_Check} $KmdfBox
    ${EndIf}
    !insertmacro SectionFlagIsSet ${SecKmdf} ${SF_RO} kmdf_read_only kmdf_ready
    kmdf_read_only:
      EnableWindow $KmdfBox 0
    kmdf_ready:
    ${NSD_CreateLabel} 16u 106u 278u 27u "Drivers built on KMDF need this box ticked. You can add KMDF later: run Setup again and tick it."
    Pop $0
  ${EndIf}
  Call LevelAvailability
  nsDialogs::Show
FunctionEnd

Function TargetLeave
  StrCpy $R9 $KmdfNeedsLevel600
  StrCpy $R8 $LevelWdmInput    ; the level the page showed
  ${If} $KmdfBox != 0
    ${NSD_GetState} $KmdfBox $0
    ${If} $0 == ${BST_CHECKED}
      !insertmacro SelectSection ${SecKmdf}
      ; Where only the own route is offered the box chooses it, so that its
      ; level rule holds for this page's choice too.
      ${If} $KmdfRequested == ""
      ${AndIf} $KmdfInstalled == ""
      ${AndIf} $KmdfOwnArch != ""
      ${AndIf} $KmdfMsAvail != 1
        StrCpy $KmdfRequested "own"
      ${EndIf}
    ${Else}
      !insertmacro UnselectSection ${SecKmdf}
    ${EndIf}
  ${EndIf}
  Call KmdfUpdateLevel600
  StrCpy $LevelWdmInput $Target
  ${If} $R9 == 2
  ${AndIf} $KmdfNeedsLevel600 == 0
    Goto validate_choice
  ${EndIf}
  ${If} $Wdm9x == 1
    StrCpy $LevelWdmInput $DefaultWdm
    StrCpy $Approximate ""
    ${NSD_GetState} $Wdm2 $0
    ${If} $0 == ${BST_CHECKED}
      StrCpy $LevelWdmInput "6.00"
      StrCpy $Approximate 2
    ${Else}
      ${NSD_GetState} $Wdm1 $0
      ${If} $0 == ${BST_CHECKED}
        StrCpy $LevelWdmInput "1.20"
        StrCpy $Approximate 1
      ${EndIf}
    ${EndIf}
  ${Else}
    !insertmacro WdmLevels ReadLevel
  ${EndIf}
  ; The box unticked and the level left as it was: a level that only the box
  ; had raised goes back.
  ${If} $R9 == 1
  ${AndIf} $KmdfNeedsLevel600 == 0
  ${AndIf} $WdmNtAddon == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmPageChanged != 1
  ${AndIf} $LevelWdmInput == $R8
    StrCpy $Target $KmdfPreviousWdmTarget
    StrCpy $LevelWdmInput $Target
  ${EndIf}
  StrCmp $Target $LevelWdmInput +2
    StrCpy $WdmPageChanged 1
  StrCpy $Target $LevelWdmInput
  ; The box ticked and the level left as it was: the level goes with it.
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $WdmNtAddon == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmPageChanged != 1
    StrCpy $Target "6.00"
  ${EndIf}
  validate_choice:
  Call ValidateNativeWdmChoice
  ${If} $0 != ""
    MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
    Abort
  ${EndIf}
  StrCpy $WdmLevelPageChoice 1
  Call ResolveLevels
  Call ApplyLevelComponents
  Call PreflightWindows7
FunctionEnd
!macroend
