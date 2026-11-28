; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
!include "setup_level_data.nsh"

Var LevelSystem
Var NativeText
Var NativeWdm
Var NativeNdis
Var DefaultWdm
Var DefaultNdis
Var WdmStates
Var NdisStates
Var WdmReason
Var NdisReason
Var Target
Var NdisLevel
Var WdmValue
Var NdisValue
Var Approximate
Var ApproxBox
Var NdisEnabled
Var Wdm0
Var Wdm1
Var Wdm2
Var Wdm3
Var Ndis0
Var Ndis1
Var WdmRequested
Var NdisRequested
Var NdisOptionRequested
Var NdisAdoptRequested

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
  ${If} $Default${kind} == "${version}"
    StrCpy $0 "$0 (default)"
  ${ElseIf} $1 == "A"
    StrCpy $0 "$0 - approximate"
  ${EndIf}
  IntOp $2 ${index} * 11
  ${If} "${kind}" == "Wdm"
    IntOp $2 $2 + 20
  ${Else}
    IntOp $2 $2 + 65
  ${EndIf}
  ${If} "${index}" == "0"
    ${NSD_CreateFirstRadioButton} 0 $2u 100% 11u "$0"
  ${Else}
    ${NSD_CreateRadioButton} 0 $2u 100% 11u "$0"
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

!macro LevelFunctions
Function DetectLevelSystem
  ; Windows edition determines the choices, and the native WDM load path
  ; must actually be present before Setup can offer an adjunct to it.
  ${If} ${IsWin95}
    StrCpy $LevelSystem "WIN95"
    ${If} ${AtLeastBuild} 1111
      StrCpy $LevelSystem "WIN95R2"
    ${EndIf}
  ${ElseIf} ${IsWin98}
    IfFileExists "$SYSDIR\VMM32\NTKERN.VXD" +3
    IfFileExists "$SYSDIR\NTKERN.VXD" +2
      ; NTKERN can be packed into VMM32.VXD.
      IfFileExists "$SYSDIR\VMM32.VXD" 0 bad_system
    StrCpy $LevelSystem "WIN98"
    ${If} ${AtLeastBuild} 2222
      StrCpy $LevelSystem "WIN98SE"
    ${EndIf}
  ${ElseIf} ${IsWinME}
    StrCpy $LevelSystem "WINME"
  ${ElseIf} ${IsWinNT4}
    StrCpy $LevelSystem "NT4"
    ${If} ${AtLeastServicePack} 3
      StrCpy $LevelSystem "NT4SP3"
    ${EndIf}
  ${ElseIf} ${IsWin2000}
    StrCpy $LevelSystem "WIN2000"
  ${EndIf}
  StrCmp $LevelSystem "" bad_system
  !insertmacro LoadLevelPolicy
  Return
  bad_system:
    MessageBox MB_OK|MB_ICONSTOP "Use DESKTOP Setup on Windows 95, 98, Me, NT 4.0 or 2000." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

; Parse whole switches so /NDISLEVEL= never enables /NDIS and a second
; level switch cannot hide a value the installer would reject.
Function ReadLevelSwitches
  ${GetParameters} $0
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
    ${ElseIf} $1 == "/WDM120"
      StrCpy $Approximate 1
    ${ElseIf} $1 == "/NDIS"
      StrCpy $NdisOptionRequested 1
    ${Else}
      StrCpy $3 $1 11
      StrCpy $4 $1 8
      ${If} $3 == "/NDISLEVEL="
        StrCmp $NdisRequested "" 0 invalid
        StrCpy $NdisRequested $1 "" 11
        StrCmp $NdisRequested "" invalid
      ${ElseIf} $4 == "/NDIS51="
        StrCmp $NdisAdoptRequested "" 0 invalid
        StrCpy $NdisAdoptRequested $1 "" 8
        StrCmp $NdisAdoptRequested "" invalid
        StrCpy $NdisOptionRequested 1
      ${Else}
        StrCpy $3 $1 4
        StrCpy $4 $1 5
        ${If} $3 == "/WDM"
        ${OrIf} $4 == "/NDIS"
          Goto invalid
        ${EndIf}
      ${EndIf}
    ${EndIf}
    StrCpy $1 ""
    StrCmp $2 "" done next_char
  invalid:
    Call InvalidLevels
  done:
FunctionEnd

Function InvalidLevels
  MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable reported level or Setup switch. $WdmReason $NdisReason" /SD IDOK
  SetErrorLevel 2
  Abort
FunctionEnd


; Use the same state for the radio and command line.
Function ResolveLevels
  StrCpy $WdmValue ""
  StrCpy $NdisValue ""
  StrCpy $LevelWdmInput $Target
  StrCpy $LevelNdisInput $NdisLevel
  !insertmacro WdmLevels CheckLevel
  !insertmacro NdisLevels CheckLevel
FunctionEnd

Function LevelAvailability
  !insertmacro WdmLevels EnableLevel
  !insertmacro NdisLevels EnableLevel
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
  !insertmacro MUI_HEADER_TEXT "Reported levels" "Choose reported levels. Tick the optional NDIS layer only if your newer network adapter driver needs it."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateLabel} 0 0 100% 21u "$NativeText"
  Pop $0
  StrCpy $LevelWdmInput $Target
  StrCpy $LevelNdisInput $NdisLevel
  Call RefreshNdisAvailability
  !insertmacro WdmLevels LevelRadio
  !insertmacro NdisLevels LevelRadio
  ${If} $NativeWdm == ""
    ${NSD_CreateCheckbox} 0 88u 100% 12u "Enable approximate WDM"
    Pop $ApproxBox
    ${NSD_SetState} $ApproxBox $Approximate
    ${NSD_OnClick} $ApproxBox ToggleApproximate
    ${If} ${IsWin95}
      ${NSD_CreateLabel} 0 101u 100% 19u "Warning: WDM 1.05 through 1.20 need the opt-in. Time and processor functions are limited."
    ${Else}
      ${NSD_CreateLabel} 0 101u 100% 19u "Warning: WDM 1.20 needs the opt-in; reserved mappings can fail. WDM 1.00 enables Windows 98 driver paths."
    ${EndIf}
  ${Else}
    ${If} $WdmReason != ""
      ${NSD_CreateLabel} 0 89u 100% 23u "WDM 1.20: $WdmReason. Other greyed WDM levels differ from the native level."
    ${Else}
      ${NSD_CreateLabel} 0 89u 100% 25u "Other greyed WDM levels differ from the native level. Warning: WDM 1.20 supplies limited functions for drivers that use the supplement."
    ${EndIf}
  ${EndIf}
  Pop $0
  ${If} $NdisReason != ""
    StrCpy $0 "$NdisReason."
    ${If} $LevelSystem == "WIN98"
      StrCpy $0 "NDIS 4.1 is the default. 5.0: $NdisReason. 5.1 is unavailable."
    ${EndIf}
  ${ElseIf} $NdisEnabled != 1
    StrCpy $0 "Select the NDIS layer on the previous page to choose an NDIS level."
  ${Else}
    StrCpy $0 ""
  ${EndIf}
  ${If} $NativeWdm != ""
    StrCpy $0 "$0 Native defaults need no WINWDM components."
    ${If} $NdisEnabled == 1
    ${AndIf} $NdisReason != ""
      StrCpy $0 "$0 WKN51 adds limited 5.1 driver support."
    ${EndIf}
  ${EndIf}
  ${NSD_CreateLabel} 0 120u 100% 20u "$0"
  Pop $0
  Call LevelAvailability
  nsDialogs::Show
FunctionEnd

Function TargetLeave
  StrCpy $LevelWdmInput $DefaultWdm
  StrCpy $LevelNdisInput $DefaultNdis
  !insertmacro WdmLevels ReadLevel
  !insertmacro NdisLevels ReadLevel
  StrCpy $Target $LevelWdmInput
  StrCpy $NdisLevel $LevelNdisInput
  Call ResolveLevels
  Call ApplyLevelComponents
FunctionEnd
!macroend
