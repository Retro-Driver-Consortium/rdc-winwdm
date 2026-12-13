; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
!include "setup_level_data.nsh"
!include "setup_system.nsh"

Var NativeText
Var NativeWdm
Var NativeNdis
Var DefaultWdm
Var DefaultNdis
Var WdmStates
Var NdisStates
Var WdmReason
Var NdisReason
Var Wdm600Reason
Var Ndis620Reason
Var Target
Var NdisLevel
Var WdmValue
Var NdisValue
Var Approximate
Var ApproxBox
Var Wdm9x
Var NdisEnabled
Var Wdm0
Var Wdm1
Var Wdm2
Var Wdm3
Var Wdm4
Var Ndis0
Var Ndis1
; The NDIS 6.20 choice (design record 0117).
Var Ndis2
Var NdisNoteTop
Var NdisNoteHeight
Var WdmRequested
Var NdisRequested
Var WdmCeiling
Var Wdm600Clicked
Var Wdm600Repair
Var WdmNtAddon
Var Wdm600Machine
Var WdmLevelPageChoice
!ifndef KMDF_NEEDS_LEVEL600_VAR
; 1 for own KMDF on native NT, 2 for a new Microsoft install on legacy NT,
; 3 for Microsoft KMDF already installed on legacy NT.
Var KmdfNeedsLevel600
Var KmdfPreviousWdmTarget
; The approximate opt-in before Microsoft's KMDF route on NT 4.0 raised the
; level to WDM 6.00, restored when that route is no longer chosen.
Var KmdfPreviousApproximate
!endif
; 1 once the NDIS level was chosen by /NDISLEVEL= or on the levels page,
; even when it equals the level Setup found.
Var NdisExplicit
Var NdisOptionRequested
Var NdisAdoptRequested
Var Ndis51Service
Var NdisRouteOffered
Var NdisRouteTarget
Var RemoveNdisRequested
Var RemoveWpaRequested
Var AddWpaRequested
Var Maintenance
Var CurrentWdm
Var CurrentNdis
Var CurrentApproximate
!ifdef WITH_WPA
Var WpaBox
Var WpaEnabled
Var WpaPageChoice
Var WpaNdisReset
Var NdisWasSelected
!endif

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
  !if "${kind}" == "Wdm"
  !if "${version}" == "1.20"
    ; These systems use the 1.20 token for the native choice in Setup.
    ${If} $LevelSystem == "WIN2003"
    ${OrIf} $LevelSystem == "WINVISTA"
      StrCpy $0 "Use the system's WDM level"
    ${EndIf}
  !endif
  !endif
  ; Draft wording for the installed level.
  ${If} $Maintenance == 1
  ${AndIf} $Current${kind} == "${version}"
    StrCpy $0 "$0 (current)"
  ${ElseIf} $Default${kind} == "${version}"
    StrCpy $0 "$0 (default)"
  ${ElseIf} $1 == "A"
    StrCpy $0 "$0 - approximate"
  ${EndIf}
  ; Two columns leave room for the notes and route edit in the MUI page.
  ; The longest captions need a wider left column in each group.
  IntOp $2 ${index} / 2
  IntOp $2 $2 * 16
  ${If} "${kind}" == "Wdm"
    IntOp $2 $2 + 29
    StrCpy $4 151
  ${Else}
    IntOp $2 $2 + 98
    StrCpy $4 166
  ${EndIf}
  IntOp $3 ${index} % 2
  IntOp $3 $3 * $4
  IntOp $3 $3 + 6
  ${If} $3 != 6
    IntOp $4 298 - $3
  ${EndIf}
  StrCpy $1 16
  ${If} "${kind}" == "Ndis"
    StrCpy $1 12
  ${ElseIf} "${index}" == "4"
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
  ${ElseIf} "${kind}" == "Wdm"
    ${If} $0 == "A"
    ${AndIf} $NativeWdm == ""
    ${AndIf} $Approximate != 1
      StrCpy $1 0
    ${EndIf}
  ${ElseIf} $NdisEnabled != 1
  ${AndIf} $NativeNdis != "${version}"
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
Var LevelNdisInput

!define WDM600_VISTA_AMD64 "WDM 6.00 for adopted drivers on 64-bit Windows Vista is deferred to the next release with NDIS route D."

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

; Parse whole switches so /NDISLEVEL= never enables /NDIS and a second
; level switch cannot hide a value the installer would reject.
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
    ${ElseIf} $1 == "/REMOVE-NDIS"
      StrCpy $RemoveNdisRequested 1
    ${ElseIf} $1 == "/REMOVE-WPA"
      StrCpy $RemoveWpaRequested 1
    ${ElseIf} $1 == "/WPA"
      StrCpy $AddWpaRequested 1
    ${ElseIf} $1 == "/NDIS"
      StrCpy $NdisOptionRequested 1
    ${Else}
      StrCpy $3 $1 11
      StrCpy $4 $1 8
      ${If} $3 == "/NDISLEVEL="
        StrCmp $NdisRequested "" 0 invalid
        StrCpy $NdisRequested $1 "" 11
        StrCmp $NdisRequested "" invalid
        StrCpy $NdisExplicit 1
      ${ElseIf} $4 == "/NDIS51="
        StrCmp $NdisAdoptRequested "" 0 invalid
        StrCpy $NdisAdoptRequested $1 "" 8
        StrCmp $NdisAdoptRequested "" invalid
        StrCpy $NdisOptionRequested 1
      ${Else}
        StrCpy $3 $1 4
        StrCpy $4 $1 5
        StrCpy $5 $1 12
        ${If} $3 == "/WDM"
        ${OrIf} $4 == "/NDIS"
        ${OrIf} $5 == "/REMOVE-NDIS"
          Goto invalid
        ${EndIf}
      ${EndIf}
    ${EndIf}
    StrCpy $1 ""
    StrCmp $2 "" done next_char
  invalid:
    StrCpy $0 "Malformed, empty or repeated WDM or NDIS switch"
    Call InvalidLevels
  done:
FunctionEnd

Function InvalidLevels
  Push "Invalid or unavailable reported level or Setup switch. $0. $WdmReason $NdisReason (system=$LevelSystem, machine=$Wdm600Machine)"
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable reported level or Setup switch. $WdmReason $NdisReason" /SD IDOK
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

; Draft wording for the maintainers.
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
  StrCpy $NdisValue ""
  StrCpy $LevelWdmInput $Target
  StrCpy $LevelNdisInput $NdisLevel
  StrCpy $NdisRouteOffered 0
  StrCpy $0 $NdisStates 1 1
  ${If} $LevelSystem == "WIN2000"
  ${AndIf} $0 == "O"
    StrCpy $NdisRouteOffered 1
  ${EndIf}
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
  ; The own KMDF route on 98 SE and Me raises the level too (record 0146).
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
  !insertmacro NdisLevels CheckLevel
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
Function ValidateNdisTarget
  ClearErrors
  StrCpy $0 0
  next:
    StrCpy $1 $Ndis51Service 1 $0
    StrCmp $1 "" done
    StrCmp $1 '"' invalid
    IntOp $0 $0 + 1
    Goto next
  invalid:
    SetErrors
  done:
FunctionEnd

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
  !insertmacro NdisLevels EnableLevel
FunctionEnd

Function CreateWdm9xChoice
  ; Draft wording for the maintainers.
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
!ifdef WITH_NDIS
    ; NDIS 6.20 needs WDM 1.20 or 6.00 there (design record 0117).
    ; Draft wording for the maintainers.
    StrCpy $3 $NdisStates 1 2
    StrCmp $3 "G" +2
      StrCpy $2 "$2 With NDIS 6.20, Setup reports WDM 6.00 in place of 1.00."
!endif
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

!ifdef WITH_WPA
Function RememberWpaChoice
  Pop $0
  ${NSD_GetState} $WpaBox $WpaPageChoice
FunctionEnd

Function RefreshWpaAvailability
  StrCpy $WpaEnabled $NdisEnabled
  ; First Edition needs the supplement offered by the 5.0 policy gate.
  ${If} $LevelSystem == "WIN98"
    StrCpy $0 $NdisStates 1
    ${If} $0 != "O"
      StrCpy $WpaEnabled 0
    ${EndIf}
  ${ElseIf} $NativeWdm != ""
    StrCpy $WpaEnabled 1
  ${EndIf}
FunctionEnd

Function CreateWpaChoice
  Call RefreshWpaAvailability
  ; Unticked by default, even with NDIS 5.1 chosen (maintainers).
  ${NSD_CreateCheckbox} 184u 110u 114u 10u "WPA and WPA2 for Wi-Fi"
  Pop $WpaBox
  ${NSD_AddStyle} $WpaBox ${WS_GROUP}
  EnableWindow $WpaBox $WpaEnabled
  StrCpy $0 $WpaPageChoice
  ${If} $WpaEnabled != 1
    StrCpy $0 ${BST_UNCHECKED}
    StrCpy $WpaPageChoice ""
  ${ElseIf} $0 == ""
    StrCpy $0 ${BST_UNCHECKED}
    ${If} ${SectionIsSelected} ${SecWpa}
      StrCpy $0 ${BST_CHECKED}
    ${ElseIf} $InstalledWpa == 1
    ${AndIf} $RemoveWpaRequested != 1
      StrCpy $0 ${BST_CHECKED}
    ${EndIf}
  ${EndIf}
  ${If} $WpaEnabled == 1
  ${AndIf} $WpaNdisReset == 1
    StrCpy $0 ${BST_UNCHECKED}
    StrCpy $WpaPageChoice $0
    StrCpy $WpaNdisReset ""
  ${EndIf}
  ${NSD_SetState} $WpaBox $0
  ${NSD_OnClick} $WpaBox RememberWpaChoice
FunctionEnd
!endif

Function ChooseNdisLevel
  Pop $0
  StrCmp $NdisEnabled 1 0 done
  StrCpy $NdisExplicit 1
  StrCpy $LevelNdisInput "5.0"
  ${If} $0 == $Ndis1
    StrCpy $LevelNdisInput "5.1"
  ${EndIf}
  ${If} $0 == $Ndis2
    StrCpy $LevelNdisInput "6.20"
  ${EndIf}
  ; Kept at once, so that Back and Next show and save the level chosen,
  ; which is explicit from here on.
  StrCpy $NdisLevel $LevelNdisInput
  ; The Wi-Fi client choice is the user's own: choosing a level leaves it as it is.
  done:
FunctionEnd

; The NDIS 6.20 radio (design record 0117) stands below NDIS 5.0 where the
; system has the layer's route; elsewhere it is hidden, so the note keeps
; its place, and greyed, so no click selects it.
Function PlaceNdis620Choice
  StrCpy $NdisNoteTop 120u
  StrCpy $NdisNoteHeight 19u
  StrCpy $0 $NdisStates 1 2
  ${If} $0 == "G"
    ShowWindow $Ndis2 ${SW_HIDE}
  ${Else}
    StrCpy $NdisNoteTop 127u
    StrCpy $NdisNoteHeight 12u
  ${EndIf}
  ; Draft wording for the maintainers.
  ; Windows 98 SE and Me keep the 6.20 radio hidden, so the one-line
  ; information label stands at 111u (9u high) left of the WPA box (x 184u
  ; and up), and the note moves down to 121u to 139u, inside the 140u page.
  ${If} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    StrCpy $NdisNoteTop 121u
    StrCpy $NdisNoteHeight 18u
  ${EndIf}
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
  StrCpy $LevelNdisInput $NdisLevel
  Call RefreshNdisAvailability
  ${If} $LevelSystem == "WIN98"
    StrCpy $LevelNdisInput ""
    StrCpy $0 $NdisStates 1
    ${If} $NdisEnabled == 1
    ${AndIf} $0 == "O"
      StrCpy $LevelNdisInput "5.0"
    ${EndIf}
  ${ElseIf} $NativeNdis == "5.0"
  ${AndIf} $NdisEnabled != 1
  ${AndIf} $NdisLevel == "5.1"
    StrCpy $NdisLevel $DefaultNdis
    StrCpy $LevelNdisInput $DefaultNdis
!ifdef WITH_WPA
    StrCpy $WpaNdisReset 1
!endif
  ${EndIf}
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
  ${NSD_CreateGroupBox} 0 91u 100% 49u "NDIS level"
  Pop $0
  ${NSD_AddStyle} $0 ${WS_GROUP}
  !insertmacro NdisLevels LevelRadio
  Call PlaceNdis620Choice
!ifdef WITH_WPA
  Call CreateWpaChoice
!endif
  ${If} $LevelSystem == "WIN98"
    ; Draft wording for the maintainers.
    ${If} $LevelNdisInput == "5.0"
      StrCpy $0 "Setup has selected NDIS 5.0. The supplement adds 5.1 functions. See the NDIS guide for the 9 refused imports."
    ${ElseIf} $NdisReason != ""
      StrCpy $0 "Windows uses its native NDIS 4.1. 5.0: $NdisReason."
    ${Else}
      StrCpy $0 "Windows uses its native NDIS 4.1 without the optional 5.0 supplement."
    ${EndIf}
  ${ElseIf} $NativeNdis == "5.0"
    ; Draft wording for the maintainers.
    StrCpy $0 "Windows' own NDIS 5.0 is the default and needs no RDC WinWDM components."
    StrCpy $1 $NdisStates 1 1
    ${If} $1 == "G"
      StrCpy $0 "$0 NDIS 5.1: $NdisReason."
    ${ElseIf} $NdisEnabled != 1
      StrCpy $0 "$0 Tick the NDIS layer on the previous page to add WKN51's limited NDIS 5.1 driver support."
    ${ElseIf} $NdisReason != ""
      StrCpy $0 $NdisReason
    ${EndIf}
  ${ElseIf} $NdisEnabled != 1
    ; Draft wording for the maintainers (record 0117).
    StrCpy $0 "The NDIS levels, NDIS 6.20 among them, are active only with the NDIS layer ticked on the previous page."
  ${Else}
    StrCpy $0 ""
  ${EndIf}
  ${If} $Ndis620Reason != ""
    StrCpy $0 "$0 $Ndis620Reason"
  ${EndIf}
  ${If} $NdisRouteOffered != 1
  ${OrIf} $NdisEnabled != 1
    ${NSD_CreateLabel} 6u $NdisNoteTop 288u $NdisNoteHeight "$0"
    Pop $0
  ${EndIf}
  ${If} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ; Draft wording for the maintainers.
    ${NSD_CreateLabel} 6u 111u 177u 9u "NDIS 6.20 drivers: through the NDIS layer."
    Pop $0
  ${EndIf}
  ${NSD_OnClick} $Ndis0 ChooseNdisLevel
  ${NSD_OnClick} $Ndis1 ChooseNdisLevel
  ${NSD_OnClick} $Ndis2 ChooseNdisLevel
  StrCpy $NdisRouteTarget ""
  ${If} $NdisRouteOffered == 1
  ${AndIf} $NdisEnabled == 1
    ${NSD_CreateLabel} 6u 128u 60% 10u "Service to adopt (optional):"
    Pop $0
    ${NSD_CreateText} 62% 126u 35% 12u "$Ndis51Service"
    Pop $NdisRouteTarget
    ${NSD_AddStyle} $NdisRouteTarget ${WS_GROUP}
  ${EndIf}
  Call LevelAvailability
  nsDialogs::Show
FunctionEnd

Function TargetLeave
  StrCpy $LevelWdmInput $Target
  StrCpy $LevelNdisInput $NdisLevel
  StrCmp $LevelSystem "WIN98" 0 +2
    StrCpy $LevelNdisInput ""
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
  !insertmacro NdisLevels ReadLevel
  StrCpy $Target $LevelWdmInput
  StrCpy $NdisLevel $LevelNdisInput
  Call ValidateNativeWdmChoice
  ${If} $0 != ""
    MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
    Abort
  ${EndIf}
  StrCpy $WdmLevelPageChoice 1
  Call ResolveLevels
  ${If} $NdisRouteTarget != ""
    ${NSD_GetText} $NdisRouteTarget $0
    ${If} $0 != $Ndis51Service
      StrCpy $NdisAdoptRequested $0
      StrCpy $Ndis51Service $0
    ${EndIf}
    Call ValidateNdisTarget
    IfErrors 0 +3
      MessageBox MB_OK|MB_ICONEXCLAMATION "Enter the target name without quotation marks."
      Abort
  ${EndIf}
  Call ApplyLevelComponents
  Call PreflightWindows7
!ifdef WITH_WPA
  ${If} $WpaEnabled == 1
    Call RefreshNdisAvailability
    Call RefreshWpaAvailability
    ${NSD_GetState} $WpaBox $WpaPageChoice
    ${If} $WpaEnabled == 1
    ${AndIf} $WpaPageChoice == ${BST_CHECKED}
      !insertmacro SelectSection ${SecWpa}
    ${Else}
      !insertmacro UnselectSection ${SecWpa}
    ${EndIf}
  ${ElseIf} $NativeWdm == ""
    !insertmacro UnselectSection ${SecWpa}
  ${EndIf}
!endif
FunctionEnd
!macroend
