; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
; Message wording approval: roadmap question 566. On 98, ME and 2000 the protocol door and its INF are
; placed in the kit's NDIS folder for the user to add and bind through the
; network settings; this setup never removes a door the system has installed.
Unicode false
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "FileFunc.nsh"
!include "setup_system.nsh"
Name "WINWDM WPA supplicant"
OutFile "../build/DESKTOP/WPA/SETUP.EXE"
InstallDir "$WINDIR\WINWDM"
RequestExecutionLevel admin
SetCompressor zlib
Page instfiles
UninstPage instfiles
!define KIT "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitWpa"
!define SAVED "SOFTWARE\WINWDM\Supplicant"
!define RUN "Software\Microsoft\Windows\CurrentVersion\RunServices"
!define NETTRANS "SYSTEM\CurrentControlSet\Control\Class\{4D36E975-E325-11CE-BFC1-08002BE10318}"
Var Started
Var Registered
Var Door

!insertmacro LevelSystemProbe ""
!insertmacro LevelSystemProbe "un."

Function .onInit
  Call ReadLevelSystem
  ; Refuse before writing anything, including on an unattended run.
  StrCpy $Door ""
  ${If} ${IsNT}
    ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion" "CurrentVersion"
    StrCmp $0 "3.1" nt3
    StrCmp $0 "3.10" nt3
    StrCmp $0 "3.5" nt3
    StrCmp $0 "3.50" nt3
    StrCmp $0 "3.51" nt3
    StrCmp $0 "4.0" supported
    StrCmp $0 "5.0" door_2000
    MessageBox MB_OK|MB_ICONSTOP \
      "Windows XP and later have their own wireless settings." /SD IDOK
    Goto refuse
  door_2000:
    StrCpy $Door "WKNWPAP"
    Goto supported
  nt3:
    MessageBox MB_OK|MB_ICONSTOP \
      "On NT 3.1 to 3.51 the NT 3.x wizard's supplicant component installs the supplicant." /SD IDOK
    Goto refuse
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Goto supported
  ${ElseIf} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    StrCpy $Door "WKNWPA"
    Goto supported
  ${Else}
    MessageBox MB_OK|MB_ICONSTOP \
      "This setup needs Windows 95, 98, ME, NT 4.0 or 2000." /SD IDOK
    Goto refuse
  ${EndIf}
  supported:
  StrCpy $0 0
  kit_loop:
    EnumRegKey $1 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall" $0
    StrCmp $1 "WdmKit" kit_found
    StrCmp $1 "" no_kit
    IntOp $0 $0 + 1
    Goto kit_loop
  no_kit:
    MessageBox MB_OK|MB_ICONSTOP "Install the WINWDM kit before the supplicant." /SD IDOK
    Goto refuse
  kit_found:
  ReadRegStr $0 HKLM "${KIT}" "InstallLocation"
  StrCmp $0 "" +2
    StrCpy $INSTDIR $0
  ; First Edition requires its supplement. Second Edition, Me and 2000 can
  ; use their native NDIS 5.0 with the standalone protocol door.
  ${If} $LevelSystem == "WIN98"
    ReadRegDWORD $0 HKLM "${KIT}" "Ndis51Vxd"
    StrCmp $0 1 ready
  ${ElseIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
  ${OrIf} ${IsWin2000}
    Goto ready
  ${ElseIf} ${IsNT}
    IfFileExists "$INSTDIR\NDIS\OEMSETUP.INF" ready
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    IfFileExists "$INSTDIR\NDIS\WKNDIS95.INF" ready
  ${EndIf}
  MessageBox MB_OK|MB_ICONSTOP "Install the kit's NDIS layer first." /SD IDOK
  Goto refuse
  ready:
  ; Do not take ownership of another install or its saved keys on rollback.
  IfFileExists "$INSTDIR\NDIS\WKWPA.EXE" in_use
  IfFileExists "$INSTDIR\NDIS\WKWPASVC.EXE" in_use
  IfFileExists "$INSTDIR\NDIS\WKNWPAP.SYS" in_use
  IfFileExists "$INSTDIR\NDIS\WKNWPA.VXD" in_use
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" in_use
  IfFileExists "$DESKTOP\Wireless networks.lnk" in_use
  StrCpy $0 0
  saved_loop:
    EnumRegKey $1 HKLM "SOFTWARE\WINWDM" $0
    StrCmp $1 "Supplicant" in_use
    StrCmp $1 "" saved_clear
    IntOp $0 $0 + 1
    Goto saved_loop
  saved_clear:
  ClearErrors
  ReadRegStr $0 HKLM "${RUN}" "WINWDM WPA"
  IfErrors +2
    Goto in_use
  StrCpy $0 0
  arp_loop:
    EnumRegKey $1 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall" $0
    StrCmp $1 "WdmKitWpa" in_use
    StrCmp $1 "" init_done
    IntOp $0 $0 + 1
    Goto arp_loop
  in_use:
    MessageBox MB_OK|MB_ICONSTOP \
      "Supplicant files or settings already exist. Remove them first." /SD IDOK
  refuse:
    SetErrorLevel 2
    Abort
  init_done:
FunctionEnd

Section "Supplicant"
  StrCpy $Started 1
  ClearErrors
  SetOutPath "$INSTDIR\WPA"
  WriteUninstaller "$INSTDIR\WPA\UNINST.EXE"
  IfErrors failed
  SetOutPath "$INSTDIR\NDIS"
  File "../build/WKWPA.EXE"
  IfErrors failed
  ${If} ${IsNT}
    File "../build/WKWPASVC.EXE"
    IfErrors failed
    ExecWait '"$INSTDIR\NDIS\WKWPASVC.EXE" reg' $0
    IfErrors failed
    StrCmp $0 0 +2
      Goto failed
    StrCpy $Registered 1
  ${Else}
    WriteRegStr HKLM "${SAVED}" "" ""
    WriteRegStr HKLM "${RUN}" "WINWDM WPA" '"$INSTDIR\NDIS\WKWPA.EXE" /background'
    IfErrors failed
  ${EndIf}
  ; The protocol door and its INF in the kit's NDIS folder, for the user to
  ; add and bind through the network settings (question 490); never bound by
  ; this setup itself.
  ${If} $Door == "WKNWPAP"
    File "../build/WKNWPAP.SYS"
    File /oname=WKNWPAP.INF "../ndis/wknwpap.inf"
    IfErrors failed
  ${ElseIf} $Door == "WKNWPA"
    File "../build/WKNWPA.VXD"
    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"
    IfErrors failed
  ${EndIf}
  CreateShortcut "$DESKTOP\Wireless networks.lnk" "$INSTDIR\NDIS\WKWPA.EXE"
  WriteRegStr HKLM "${ARP}" "DisplayName" "WINWDM WPA supplicant"
  WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"
  WriteRegStr HKLM "${ARP}" "UninstallString" '"$INSTDIR\WPA\UNINST.EXE"'
  IfErrors failed
  StrCpy $Started ""
  Goto done
  failed:
    Call Cleanup
    MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK
    SetErrorLevel 2
    Abort
  done:
SectionEnd

Var KitMaintenance

!macro DeleteWpaProgram name
  ${If} $KitMaintenance == 1
    Delete "$INSTDIR\NDIS\${name}"
    IfFileExists "$INSTDIR\NDIS\${name}" keep
  ${Else}
    Delete /REBOOTOK "$INSTDIR\NDIS\${name}"
  ${EndIf}
!macroend

; Stop the service before deleting its executable or saved networks. If
; stopping fails, keep the uninstaller and files so removal can be retried.
!macro Cleanup prefix
Function ${prefix}Cleanup
  ${If} ${IsNT}
    ${If} $Registered == 1
      ClearErrors
      ExecWait '"$INSTDIR\NDIS\WKWPASVC.EXE" unreg' $0
      IfErrors keep
      StrCmp $0 0 +2
        Goto keep
    ${EndIf}
  ${Else}
    DeleteRegValue HKLM "${RUN}" "WINWDM WPA"
    ; The window program holds the adapter's session: end it as a shutdown
    ; does (WM_ENDSESSION, 0016h, with TRUE) and wait up to ten seconds for
    ; its window to go; if it stays, keep the files so removal can be retried.
    FindWindow $0 "WkWpaWindow"
    StrCmp $0 0 stopped
    SendMessage $0 0x0016 1 0 /TIMEOUT=5000
    StrCpy $1 0
    stop_wait:
      Sleep 200
      FindWindow $0 "WkWpaWindow"
      StrCmp $0 0 stopped
      IntOp $1 $1 + 1
      IntCmp $1 50 keep stop_wait keep
    stopped:
  ${EndIf}
  Delete "$DESKTOP\Wireless networks.lnk"
  !insertmacro DeleteWpaProgram WKWPA.EXE
  !insertmacro DeleteWpaProgram WKWPASVC.EXE
  !insertmacro DeleteWpaProgram WKNWPAP.SYS
  !insertmacro DeleteWpaProgram WKNWPAP.INF
  !insertmacro DeleteWpaProgram WKNWPA.VXD
  !insertmacro DeleteWpaProgram WKNWPA.INF
  DeleteRegKey HKLM "${SAVED}"
  DeleteRegKey HKLM "${ARP}"
  SetOutPath "$INSTDIR"
  ; _?= keeps this image open. Setup removes it after the child exits.
  ; Avoid a pending delete of a new copy if WPA is added again before reboot.
  ${If} $KitMaintenance != 1
    Delete /REBOOTOK "$INSTDIR\WPA\UNINST.EXE"
    Delete "$INSTDIR\WPA\SETUP.EXE"
    RMDir /REBOOTOK "$INSTDIR\WPA"
  ${EndIf}
  StrCpy $Started ""
  Return
  keep:
    StrCpy $Started ""
    MessageBox MB_OK|MB_ICONSTOP \
      "The WPA service could not be removed. Retry its uninstaller." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd
!macroend
!insertmacro Cleanup ""
!insertmacro Cleanup "un."
Function .onInstFailed
  StrCmp $Started 1 0 +2
    Call Cleanup
FunctionEnd
Function un.onInit
  Call un.ReadLevelSystem
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/KITMAINT" $1
  IfErrors +2
    StrCpy $KitMaintenance 1
  ; Add/Remove does not supply _?=, so resolve the kit independently.
  ReadRegStr $0 HKLM "${KIT}" "InstallLocation"
  StrCmp $0 "" 0 +2
    StrCpy $0 "$WINDIR\WINWDM"
  StrCpy $INSTDIR $0
  ; On 98, ME and 2000 the door is removed in the network settings first, so
  ; that no file is deleted under a bound protocol (question 484): a door the
  ; system installed refuses the removal. On 2000 that is the protocol's
  ; registration, an instance of the NetTrans class whose ComponentId is
  ; WKNWPAP, which the network settings delete with the protocol; its file
  ; may stay in System32\Drivers until the system restarts. A class key that
  ; cannot be read refuses as well.
  ${If} ${IsWin2000}
    StrCpy $1 0
    door_loop:
      ClearErrors
      EnumRegKey $2 HKLM "${NETTRANS}" $1
      IfErrors door_installed
      StrCmp $2 "" door_clear
      ReadRegStr $3 HKLM "${NETTRANS}\$2" "ComponentId"
      StrCmp $3 "WKNWPAP" door_installed
      IntOp $1 $1 + 1
      Goto door_loop
  ${ElseIf} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    IfFileExists "$SYSDIR\WKNWPA.VXD" door_installed
  ${EndIf}
  Goto door_clear
  door_installed:
    MessageBox MB_OK|MB_ICONSTOP \
      "Remove the WINWDM WPA supplicant door in the network settings before removing the supplicant." /SD IDOK
    Abort
  door_clear:
FunctionEnd
Section "Uninstall"
  StrCpy $Registered 1
  Call un.Cleanup
SectionEnd
