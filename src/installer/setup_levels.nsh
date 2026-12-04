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
Var Ndis51Service
Var NdisRouteOffered
Var NdisRouteTarget
Var Ndis51Tool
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

!macro LevelFunctions
Function DetectLevelSystem
  ; Windows edition determines the choices, and the native WDM load path
  ; must actually be present before Setup can offer an adjunct to it.
  ; Me can be reported as Windows 98 by WinVer.
  ReadRegStr $0 HKLM "Software\Microsoft\Windows\CurrentVersion" "VersionNumber"
  ClearErrors
  StrCpy $1 $0 4
  ${If} $1 == "4.90"
    StrCpy $LevelSystem "WINME"
    Goto level_detected
  ${ElseIf} $1 == "4.10"
    IfFileExists "$SYSDIR\VMM32\NTKERN.VXD" +3
    IfFileExists "$SYSDIR\NTKERN.VXD" +2
      ; NTKERN can be packed into VMM32.VXD.
      IfFileExists "$SYSDIR\VMM32.VXD" 0 bad_system
    StrCpy $LevelSystem "WIN98"
    StrCpy $0 $0 "" 5
    ${If} $0 >= 2222
      StrCpy $LevelSystem "WIN98SE"
    ${EndIf}
    Goto level_detected
  ${ElseIf} $1 == "4.00"
    StrCpy $LevelSystem "WIN95"
    ${If} ${AtLeastBuild} 1111
      StrCpy $LevelSystem "WIN95R2"
    ${EndIf}
    Goto level_detected
  ${EndIf}
  ${If} ${IsWinME}
    StrCpy $LevelSystem "WINME"
  ${ElseIf} ${IsWin95}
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
  ${ElseIf} ${IsWinNT4}
    StrCpy $LevelSystem "NT4"
    ${If} ${AtLeastServicePack} 3
      StrCpy $LevelSystem "NT4SP3"
    ${EndIf}
  ${ElseIf} ${IsWin2000}
    StrCpy $LevelSystem "WIN2000"
  ${EndIf}
  level_detected:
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
  StrCpy $NdisRouteOffered 0
  StrCpy $0 $NdisStates 1 1
  ${If} $LevelSystem == "WIN2000"
  ${AndIf} $0 == "O"
    StrCpy $NdisRouteOffered 1
  ${EndIf}
  !insertmacro WdmLevels CheckLevel
  !insertmacro NdisLevels CheckLevel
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

Function WriteRoutedNdisVersion
  StrCpy $1 0
  StrCmp $NdisValue 0x501 0 +2
    StrCpy $1 1
  ClearErrors
  ExecWait '"$Ndis51Tool" ndis51 version "$Ndis51Service" $1' $0
  IfErrors failed
  StrCmp $0 0 done
  failed:
    SetErrors
  done:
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

!ifdef WITH_WPA
Function RememberWpaChoice
  Pop $0
  ${NSD_GetState} $WpaBox $WpaPageChoice
FunctionEnd

Function ChooseNdisForWpa
  Pop $0
  StrCmp $NdisEnabled 1 0 done
  StrCmp $WpaEnabled 1 0 done
  StrCpy $WpaPageChoice ${BST_UNCHECKED}
  StrCpy $NdisLevel "5.0"
  ${If} $0 == $Ndis1
    StrCpy $WpaPageChoice ${BST_CHECKED}
    StrCpy $NdisLevel "5.1"
  ${EndIf}
  ${NSD_SetState} $WpaBox $WpaPageChoice
  done:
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
    ${ElseIf} $Maintenance != 1
    ${AndIf} $NdisEnabled == 1
    ${AndIf} $LevelNdisInput == "5.1"
      StrCpy $0 ${BST_CHECKED}
    ${EndIf}
  ${EndIf}
  ${If} $WpaEnabled == 1
  ${AndIf} $WpaNdisReset == 1
    StrCpy $0 ${BST_UNCHECKED}
    ${If} $LevelNdisInput == "5.1"
      StrCpy $0 ${BST_CHECKED}
    ${EndIf}
    StrCpy $WpaPageChoice $0
    StrCpy $WpaNdisReset ""
  ${EndIf}
  ${NSD_SetState} $WpaBox $0
  ${NSD_OnClick} $WpaBox RememberWpaChoice
  ${NSD_OnClick} $Ndis0 ChooseNdisForWpa
  ${NSD_OnClick} $Ndis1 ChooseNdisForWpa
FunctionEnd
!endif

Function TargetPage
  !insertmacro MUI_HEADER_TEXT "Reported levels" "Choose reported levels. Tick the optional NDIS layer only if your newer network adapter driver needs it."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateLabel} 0 0 100% 21u "$NativeText"
  Pop $0
  ; MUI's inner page is 300 by 140 dialog units.
  ${NSD_CreateGroupBox} 0 21u 100% 66u "WDM level"
  Pop $0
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
  ${EndIf}
  !insertmacro WdmLevels LevelRadio
  ${If} $NativeWdm == ""
    ${NSD_CreateCheckbox} 6u 61u 288u 9u "Enable approximate WDM"
    Pop $ApproxBox
    ${NSD_AddStyle} $ApproxBox ${WS_GROUP}
    ${NSD_SetState} $ApproxBox $Approximate
    ${NSD_OnClick} $ApproxBox ToggleApproximate
    ${If} ${IsWin95}
      ${NSD_CreateLabel} 6u 70u 288u 16u "Warning: WDM 1.05 through 1.20 need the opt-in. Time and processor functions are limited."
    ${Else}
      ${NSD_CreateLabel} 6u 70u 288u 16u "Warning: WDM 1.20 needs the opt-in; reserved mappings can fail. WDM 1.00 enables Windows 98 driver paths."
    ${EndIf}
  ${Else}
    ${If} $WdmReason != ""
      ${NSD_CreateLabel} 6u 62u 288u 24u "WDM 1.20: $WdmReason. Other greyed WDM levels differ from the native level."
    ${Else}
      ${If} $LevelSystem == "WIN98SE"
        ${NSD_CreateLabel} 6u 62u 288u 24u "Other greyed WDM levels differ from the native level. Warning: WDM 1.20 supplies limited functions for drivers that use the supplement; the system keeps reporting 1.00."
      ${ElseIf} $LevelSystem == "WINME"
        ${NSD_CreateLabel} 6u 62u 288u 24u "Other greyed WDM levels differ from the native level. Warning: WDM 1.20 supplies limited functions for drivers that use the supplement; the system keeps reporting 1.05."
      ${ElseIf} $LevelSystem == "WIN98"
        ${NSD_CreateLabel} 6u 62u 288u 24u "Other greyed WDM levels differ from the native level. Warning: WDM 1.20 supplies limited functions for drivers that use the supplement; with it the system reports 1.20."
      ${Else}
        ${NSD_CreateLabel} 6u 62u 288u 24u "Other greyed WDM levels differ from the native level. Warning: WDM 1.20 supplies limited functions for drivers that use the supplement."
      ${EndIf}
    ${EndIf}
  ${EndIf}
  Pop $0
  ${NSD_CreateGroupBox} 0 91u 100% 49u "NDIS level"
  Pop $0
  ${NSD_AddStyle} $0 ${WS_GROUP}
  !insertmacro NdisLevels LevelRadio
!ifdef WITH_WPA
  Call CreateWpaChoice
!endif
  ${If} $LevelSystem == "WIN98"
    ; Draft wording for the maintainers.
    ${If} $LevelNdisInput == "5.0"
      StrCpy $0 "Setup has selected NDIS 5.0. The supplement adds 5.1 functions. See the NDIS guide for the 13 refused imports."
    ${ElseIf} $NdisReason != ""
      StrCpy $0 "Windows uses its native NDIS 4.1. 5.0: $NdisReason."
    ${Else}
      StrCpy $0 "Windows uses its native NDIS 4.1 without the optional 5.0 supplement."
    ${EndIf}
  ${ElseIf} $NdisReason == "pending NDIS 5.1 completion"
    ; Draft wording: the native NDIS 5.0 is the default on 98 SE, Me and 2000.
    StrCpy $0 "Windows' own NDIS 5.0 is the default and needs no WINWDM components."
  ${ElseIf} $NdisReason != ""
    StrCpy $0 "$NdisReason."
  ${ElseIf} $NdisEnabled != 1
    StrCpy $0 "Select the NDIS layer on the previous page to choose an NDIS level."
  ${Else}
    StrCpy $0 ""
  ${EndIf}
  ${If} $NativeWdm != ""
  ${AndIf} $LevelSystem != "WIN98"
    ${If} $NdisReason == "pending NDIS 5.1 completion"
      ${If} $NdisEnabled == 1
        StrCpy $0 "$0 WKN51 adds limited NDIS 5.1 driver support."
      ${Else}
        StrCpy $0 "$0 Tick the NDIS layer on the previous page to add WKN51's limited NDIS 5.1 driver support."
      ${EndIf}
    ${Else}
      StrCpy $0 "$0 Native defaults need no WINWDM components."
      ${If} $NdisEnabled == 1
      ${AndIf} $NdisReason != ""
        StrCpy $0 "$0 WKN51 adds limited 5.1 driver support."
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $NdisRouteOffered != 1
  ${OrIf} $NdisEnabled != 1
    ${NSD_CreateLabel} 6u 120u 288u 19u "$0"
    Pop $0
  ${EndIf}
  StrCpy $NdisRouteTarget ""
  ${If} $NdisRouteOffered == 1
  ${AndIf} $NdisEnabled == 1
    ${NSD_CreateLabel} 6u 128u 60% 10u "NDIS 5.1 requires a target service name:"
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
  !insertmacro WdmLevels ReadLevel
  !insertmacro NdisLevels ReadLevel
  StrCpy $Target $LevelWdmInput
  StrCpy $NdisLevel $LevelNdisInput
  Call ResolveLevels
  ${If} $NdisRouteTarget != ""
    ${NSD_GetText} $NdisRouteTarget $Ndis51Service
    ${If} $NdisValue == "0x501"
    ${AndIf} $Ndis51Service == ""
      MessageBox MB_OK|MB_ICONEXCLAMATION "Enter the target driver for the NDIS 5.1 report."
      Abort
    ${EndIf}
    Call ValidateNdisTarget
    IfErrors 0 +3
      MessageBox MB_OK|MB_ICONEXCLAMATION "Enter the target name without quotation marks."
      Abort
  ${EndIf}
  Call ApplyLevelComponents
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
