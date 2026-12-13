; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
; Message wording approval: roadmap question 566. On 98, ME and 2000 the protocol door and its INF are
; placed in the kit's NDIS folder for the user to add and bind through the
; network settings; this setup never removes a door the system has installed.
; On Windows XP and Server 2003 (record 0036, section 3.11; question 854) it
; offers the independent WPA supplicant, unticked, needing neither the kit
; nor an NDIS layer. Setup stages the native protocol pair (question 855).
; Matching payloads offer the independent NDIS 6.20 component (record 0117).
Unicode false
!pragma warning error 6000 ; unknown variables and constants
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "FileFunc.nsh"
!include "Sections.nsh"
!include "setup_system.nsh"
!include "kit_version.nsh"
Name "RDC WinWDM WPA supplicant"
Caption "RDC WinWDM WPA supplicant Setup ${KIT_VERSION}"
Icon "../resources/setup.ico"
OutFile "../build/DESKTOP/WPA/SETUP.EXE"
InstallDir "$WINDIR\WINWDM"
RequestExecutionLevel admin
SetCompressor zlib
Page components ComponentsPre
Page instfiles
UninstPage instfiles
!define KIT "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
Var QueuedHit ; shared with the deferred carrier removal in setup_wkn6xp.nsh
; Keep silent diagnostics after the uninstaller exits.
!macro Wkn6RemovalLog prefix
Function ${prefix}Wkn6RemovalLog
  Exch $0
  Push $1
  DetailPrint "$0"
  ClearErrors
  FileOpen $1 "$TEMP\WINWDM-NDIS620.LOG" a
  IfErrors log_done
  FileSeek $1 0 END
  IfErrors log_close
  FileWrite $1 "$0$\r$\n"
  log_close:
    FileClose $1
  log_done:
    Pop $1
    Pop $0
FunctionEnd
!macroend
!insertmacro Wkn6RemovalLog ""

!ifdef WITH_WKN6XP | WITH_WKN62K | WITH_WKN6X64
!define WITH_WKN6
!define WKN6_XP_IMAGE "../build/WKN6XP/WKN6.SYS"
!define WKN6_2K_IMAGE "../build/WKN62K/WKN6.SYS"
!define WKN6_X64_IMAGE "../build/WKN6X64/WKN6.SYS"
!ifdef WITH_WKN6XP
!define /file WKN6_XP_ID "../build/WKN6XP/WKN6.ID"
!endif
!ifdef WITH_WKN62K
!define /file WKN6_2K_ID "../build/WKN62K/WKN6.ID"
!endif
!ifdef WITH_WKN6X64
!define /file WKN6_X64_ID "../build/WKN6X64/WKN6.ID"
!endif
!ifdef WITH_WKN6XP | WITH_WKN62K
!define /file WKN6_WDFLDR_ID "../build/WKN6XP/WDFLDR.ID"
!define /file WKN6_WDFCORE_ID "../build/WKN6XP/WDF01000.ID"
!endif
!insertmacro Wkn6RemovalLog "un."
!include "setup_wkn6xp.nsh"
!endif
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitWpa"
!define SAVED "SOFTWARE\WINWDM\Supplicant"
!define RUN "Software\Microsoft\Windows\CurrentVersion\RunServices"
!define NETTRANS "SYSTEM\CurrentControlSet\Control\Class\{4D36E975-E325-11CE-BFC1-08002BE10318}"
; the binding engine's own registration of the NetTrans class's components on
; 2000, XP and Server 2003: a key per protocol, named by its instance GUID,
; holding its ComponentId (the guest readings of the XP family found the door
; there and no instance under the class key)
!define NETCOMP "SYSTEM\CurrentControlSet\Control\Network\{4D36E975-E325-11CE-BFC1-08002BE10318}"
Var Started
Var Registered
Var Door
Var DoorSource                           ; staged kernel image's leaf name
Var DoorMachine                          ; selected IMAGE_FILE_MACHINE value
Var DoorModel                            ; Manufacturer's model declaration
Var DoorOk
Var DeferredKit
Var XpFamily
Var MadeRoot
Var MadeNdis
Var MadeWpa
Var Prog                                 ; the programs' folder
Var Unin                                 ; the uninstaller's folder
Var HWin                                 ; the XP family: the folders held while Setup works
Var HSvc
Var HoldPath
Var Held
Var FolderOk
Var PlacedInf
Var Rollback
Var InfName                              ; the selected door's INF
Var InfBackup                            ; 1: that INF was there, copied aside
Var InfOk
Var SysInfId                             ; the 98 door INF this install placed in $WINDIR\INF: its identity, else ""
Var InfDoor                              ; DoorInfCheck: 1 when the INF declares the door
Var CleanOk                             ; Cleanup: 1 when all was taken back
Var Pending                              ; Cleanup: a removal left until Windows restarts
Var SvcOk                                ; RemoveService: 1 when the service is gone
Var RmPath
Var RmFailed                             ; RemoveFolder: path of a folder whose removal failed
Var CleanupReason                        ; Cleanup: reason for keeping the install
Var DelPath                              ; DelFile: the file; $DelState 0 gone, 1 at the restart, 2 kept
Var DelState
Var UninState                            ; the uninstaller's own DelState
Var InInstaller                          ; 1 in Setup's own run (its folders held, removed by it)
Var VsKey                                ; ValueState: the key under HKLM
Var VsName                               ; ValueState: the value
Var VsState                              ; ValueState: 0 there, 2 not there, else the error
Var QList                                ; the paths this removal queued, each after a "|"
Var QPath                                ; QListHas: the path
Var QHit                                 ; QListHas: 1 when it was queued
Var Retry                                ; the uninstaller's copy kept outside the folders
Var RetryKept                            ; 1 while that copy is the retry
Var LayoutOk                             ; 1 once the record's folders are written
Var RecordBad                            ; 1 when a write of the INF's record failed
Var SvcOwned                             ; 1 while a service known as this install's is there
Var IdPath                               ; FileIdentity: the file
Var IdValue                              ; FileIdentity: "serial:high:low", or "" when it cannot be read
Var RetryIdRec                           ; the retry copy's identity as its record holds it
Var MarkBad                              ; 1 when a failed install's rollback mark could not be written
Var NoAcls                               ; the XP family: the Windows volume keeps no ACLs
Var Door9xKey                            ; the 98 family: the key that still registers the door
Var Door9xLeft                           ; the 98 family: 1 when the removed door left its VxD

!macro FlushWpaKey9x key
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 3, *i .r1) i .r2'
  ${If} $2 == 0
    StrCpy $2 5
    System::Call 'advapi32::RegFlushKey(i r1) i .r2'
    System::Call 'advapi32::RegCloseKey(i r1)'
  ${EndIf}
  StrCmp $2 0 +2
    StrCpy $0 $2
!macroend

!macro FlushWpaRegistryFunction prefix
Function ${prefix}FlushWpaRegistry9x
  StrCpy $0 0
  ${IfNot} ${IsNT}
    Push $1
    Push $2
    !insertmacro FlushWpaKey9x "System"
    !insertmacro FlushWpaKey9x "Software"
    Pop $2
    Pop $1
  ${EndIf}
FunctionEnd
!macroend
!insertmacro FlushWpaRegistryFunction ""
!insertmacro FlushWpaRegistryFunction "un."

!insertmacro LevelSystemProbe ""
!insertmacro LevelSystemProbe "un."

Function .onInit
  SetShellVarContext all
  ; Validate the command line before probing WPA or dispatching removal.
  Call ReadLevelSystem
  StrCmp $LevelSystem "WINXP" xp_family
  StrCmp $LevelSystem "WIN2003" xp_family
  ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion" "CurrentVersion"
  ClearErrors
  StrCmp $0 "5.1" xp_family
  StrCmp $0 "5.2" 0 validate_levels
  xp_family:
    StrCpy $XpFamily 1
  validate_levels:
  Call XpSelection
!ifdef WITH_WKN6
  Call Wkn6ReadRun
  IfErrors invalid_run_token
  IfSilent 0 wpa_install
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/WKN6UNINSTALL" $1
  IfErrors wpa_install
  StrCmp $1 "" 0 wpa_install
  Call Wkn6RunSilentRemoval
  Goto wpa_install
  invalid_run_token:
    SetErrorLevel 2
    Abort
  wpa_install:
!endif
  StrCmp $XpFamily 1 door_xp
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
      "Windows Vista and later have their own wireless settings." /SD IDOK
    Goto refuse
  door_xp:
    ; SYSTEM_INFO (WDK 7.1 winbase.h) has 36 bytes in this 32-bit installer.
    ; GetNativeSystemInfo reports wProcessorArchitecture under WOW64.
    System::Alloc 36
    Pop $1
    StrCmp $1 0 wrong_machine
    System::Call '*$1(&i2 -1)'
    System::Call 'kernel32::GetNativeSystemInfo(p r1)'
    System::Call '*$1(&i2 .r0)'
    System::Free $1
    ; PROCESSOR_ARCHITECTURE_INTEL and AMD64 (WDK 7.1 winnt.h).
    StrCmp $0 0 xp_folder
    StrCmp $0 9 0 wrong_machine
    StrCpy $DoorSource "WKNWPA64.SYS"
    StrCpy $DoorMachine 0x8664
    StrCpy $DoorModel "RDC, NTamd64"
  xp_folder:
    StrCpy $INSTDIR "$WINDIR\WKWPASVC"
  door_2000:
    StrCpy $Door "WKNWPAP"
    ${If} $DoorSource == ""
      StrCpy $DoorSource "WKNWPAP.SYS"
      StrCpy $DoorMachine 0x014c
      StrCpy $DoorModel "RDC"
    ${EndIf}
    ; Check WPA prerequisites only when that component runs on these targets.
    StrCmp $XpFamily 1 independent
!ifdef WITH_WKN6
    StrCmp $Wkn6Available 1 0 supported
    StrCpy $DeferredKit 1
    Return
!endif
    Goto supported
  independent:
    Return
  wrong_machine:
    MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK
    Goto refuse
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
      "This setup needs Windows 95, 98, ME, NT 4.0, 2000, XP or Server 2003." /SD IDOK
    Goto refuse
  ${EndIf}
  supported:
  Call WpaKitPreflight
  Return
  refuse:
    SetErrorLevel 2
    Abort
FunctionEnd

Function WpaKitPreflight
  StrCpy $0 0
  kit_loop:
    EnumRegKey $1 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall" $0
    StrCmp $1 "WdmKit" kit_found
    StrCmp $1 "" no_kit
    IntOp $0 $0 + 1
    Goto kit_loop
  no_kit:
    MessageBox MB_OK|MB_ICONSTOP "Install the RDC WinWDM kit before the supplicant." /SD IDOK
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
  Call WpaPreflight
  Return
  refuse:
    SetErrorLevel 2
    Abort
FunctionEnd

Function WpaPreflight
  ; Where the programs and the uninstaller go: the kit's NDIS and WPA
  ; folders, or on the XP family one folder of their own in the Windows
  ; folder, which must not be there yet (Setup makes it with its final
  ; permissions) (section 3.13).
  StrCpy $Prog "$INSTDIR\NDIS"
  StrCpy $Unin "$INSTDIR\WPA"
  StrCmp $XpFamily 1 0 +3
    StrCpy $Prog "$INSTDIR"
    StrCpy $Unin "$INSTDIR"
  ; A removal of the supplicant's files still queued for the next restart
  ; would delete a new install's: restart first. Read before the folder's
  ; own checks, so that a folder waiting for the restart is told as such.
  Call QueuedHere
  StrCmp $QueuedHit 1 0 not_queued
    MessageBox MB_OK|MB_ICONSTOP \
      "A removal of the WPA supplicant waits for Windows to restart. Restart Windows, then run Setup again." /SD IDOK
    Goto refuse
  not_queued:
  StrCmp $XpFamily 1 0 folder_ok
    System::Call 'kernel32::GetFullPathNameA(t "$INSTDIR", i ${NSIS_MAX_STRLEN}, t .r1, i 0) i .r2'
    StrCmp $2 0 folder_bad
    StrCmp $1 "$INSTDIR" 0 folder_bad
    Push "$WINDIR"
    Call FolderKind
    Pop $0
    StrCmp $0 1 0 folder_bad
    Push "$INSTDIR"
    Call FolderKind
    Pop $0
    StrCmp $0 0 folder_ok
    MessageBox MB_OK|MB_ICONSTOP \
      "The folder $INSTDIR is already there. Setup makes it itself, for administrators alone: remove the supplicant with its own uninstaller, or remove the folder, then run Setup again." /SD IDOK
    Goto refuse
  folder_bad:
    MessageBox MB_OK|MB_ICONSTOP \
      "The supplicant's folder $INSTDIR is not in a plain Windows folder." /SD IDOK
    Goto refuse
  folder_ok:
  ; Do not take ownership of another install or its saved keys on rollback.
  IfFileExists "$Prog\WKWPA.EXE" in_use
  IfFileExists "$Prog\WKWPASVC.EXE" in_use
  IfFileExists "$Prog\WKNWPAP.SYS" in_use
  IfFileExists "$Prog\WKNWPA.VXD" in_use
  IfFileExists "$Unin\UNINST.EXE" in_use
  SetShellVarContext current
  StrCpy $0 "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"
  SetShellVarContext all
  IfFileExists "$0" in_use
  IfFileExists "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk" in_use
  StrCpy $0 0
  saved_loop:
    EnumRegKey $1 HKLM "SOFTWARE\WINWDM" $0
    StrCmp $1 "Supplicant" in_use
    StrCmp $1 "" saved_clear
    IntOp $0 $0 + 1
    Goto saved_loop
  saved_clear:
  StrCpy $VsKey "${RUN}"
  StrCpy $VsName "WINWDM WPA"
  Call ValueState
  StrCmp $VsState 2 0 in_use
  ; The record itself, read by its own status: none, or one whose entry
  ; names no uninstaller (a failed removal cleared it), is not an install,
  ; and a stale one is deleted before this install writes its own; one that
  ; cannot be read refuses.
  StrCpy $VsKey "${ARP}"
  StrCpy $VsName "UninstallString"
  Call ValueState
  StrCmp $VsState 2 init_done
  StrCmp $VsState 0 0 arp_unread
  ClearErrors
  ReadRegStr $2 HKLM "${ARP}" "UninstallString"
  IfErrors arp_unread
  StrCmp $2 "" init_done in_use
  arp_unread:
    MessageBox MB_OK|MB_ICONSTOP \
      "The WPA supplicant's install record could not be read. Nothing was installed." /SD IDOK
    Goto refuse
  in_use:
    MessageBox MB_OK|MB_ICONSTOP \
      "Supplicant files or settings already exist. Remove them first." /SD IDOK
  refuse:
    SetErrorLevel 2
    Abort
  init_done:
  ; A service named WKWPASVC already there is not this install's: refused
  ; before anything is placed, so that no rollback can take it for one
  ; this run made (SC_MANAGER_CONNECT; SERVICE_QUERY_STATUS; 1060
  ; ERROR_SERVICE_DOES_NOT_EXIST alone is none).
  ${If} ${IsNT}
    System::Call 'advapi32::OpenSCManagerA(i 0, i 0, i 1) i .r1 ?e'
    Pop $2
    StrCmp $1 0 svc_unread
    System::Call 'advapi32::OpenServiceA(i r1, t "WKWPASVC", i 4) i .r3 ?e'
    Pop $2
    System::Call 'advapi32::CloseServiceHandle(i r1)'
    StrCmp $3 0 0 svc_there
    StrCmp $2 1060 svc_none svc_unread
    svc_there:
      System::Call 'advapi32::CloseServiceHandle(i r3)'
      MessageBox MB_OK|MB_ICONSTOP \
        "A service named WKWPASVC is already there. Remove it, or the supplicant with its own uninstaller, then run Setup again." /SD IDOK
      Goto refuse
    svc_unread:
      MessageBox MB_OK|MB_ICONSTOP \
        "The services could not be read. Nothing was installed." /SD IDOK
      Goto refuse
    svc_none:
  ${EndIf}
FunctionEnd

!ifdef WITH_WKN6
Section "-WPA preflight"
  Call WpaSelectedKitPreflight
SectionEnd

Section /o "NDIS 6.20 (Windows 7)" SecNdis620
  Call Wkn6Install
  ${If} $Wkn6Target == "x64"
  ${OrIf} $Wkn6Target == "xp"
    SetRebootFlag true
  ${EndIf}
  ${If} $Wkn6Target == "x64"
    ; Draft wording for the maintainers.
    Push "Restart Windows before using NDIS 6.20 so the own KMDF boot service can capture its framework."
    Call Wkn6RemovalLog
    MessageBox MB_OK|MB_ICONINFORMATION "Restart Windows before using NDIS 6.20." /SD IDOK
  ${EndIf}
SectionEnd
!endif

Section "WPA and WPA2 for Wi-Fi" SecSupplicant
  ${If} $XpFamily == 1
    Call WpaPreflight
  ${EndIf}
  ; A record left by an earlier run whose uninstaller is gone (its failed
  ; removal cleared the entry) names nothing of this run's: it goes first,
  ; so that no rollback state of that run is read for this one.
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 1, *i .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegCloseKey(i r1)'
    ClearErrors
    DeleteRegKey HKLM "${ARP}"
    IfErrors stale
  ${ElseIf} $0 != 2
    Goto stale
  ${EndIf}
  ; Which folders this run makes, so that a removal takes only those.
  StrCpy $MadeRoot 0
  StrCpy $MadeNdis 0
  StrCpy $MadeWpa 0
  ${If} $XpFamily == 1
    ; Before anything is placed: a refusal here changes nothing of what
    ; was there and removes only the empty folder this run made.
    Call XpFolders
    StrCmp $FolderOk 1 0 refused
    StrCpy $MadeRoot 1
    ; The new protected folder is held. Check the embedded pair before
    ; writing an install record, creating the uninstaller or registering.
    ClearErrors
    SetOutPath "$Prog"
    IfErrors bad_pair
    Call ExtractDoor
    IfErrors bad_pair
    Call VerifyDoorMachine
    StrCmp $DoorOk 1 0 bad_pair
    Call ExtractDoorInf
    IfErrors bad_pair
    ReadINIStr $0 "$Prog\WKNWPAP.INF" "Manufacturer" "%RDC%"
    StrCmp $0 $DoorModel 0 bad_pair
    StrCpy $InfName "WKNWPAP.INF"
    StrCpy $PlacedInf "$InfName"
  ${Else}
    IfFileExists "$INSTDIR\*.*" +2
      StrCpy $MadeRoot 1
    IfFileExists "$INSTDIR\NDIS\*.*" +2
      StrCpy $MadeNdis 1
    IfFileExists "$INSTDIR\WPA\*.*" +2
      StrCpy $MadeWpa 1
  ${EndIf}
  StrCpy $Started 1
  StrCpy $InInstaller 1
  ClearErrors
  SetOutPath "$Unin"
  WriteUninstaller "$Unin\UNINST.EXE"
  IfErrors failed
  ; The record's folders first, so that a removal run from here at any later
  ; point (a retry after a failed install among them) finds them; the entry
  ; itself is shown only once all is in place.
  WriteRegStr HKLM "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegDWORD HKLM "${ARP}" "MadeFolder" $MadeRoot
  WriteRegDWORD HKLM "${ARP}" "MadeNdisFolder" $MadeNdis
  WriteRegDWORD HKLM "${ARP}" "MadeWpaFolder" $MadeWpa
  WriteRegStr HKLM "${ARP}" "ProgramFolder" "$Prog"
  WriteRegStr HKLM "${ARP}" "UninstallFolder" "$Unin"
  ${If} $NoAcls == 1
    WriteRegDWORD HKLM "${ARP}" "NoPersistentAcls" 1
  ${EndIf}
  IfErrors failed
  StrCpy $LayoutOk 1
  ${If} $XpFamily == 1
    ClearErrors
    WriteRegStr HKLM "${ARP}" "InfName" "$InfName"
    IfErrors failed
    WriteRegStr HKLM "${ARP}" "InfPlaced" "$PlacedInf"
    IfErrors failed
  ${EndIf}
  SetOutPath "$Prog"
  File "../build/WKWPA.EXE"
  IfErrors failed
  ${If} $XpFamily == 1
    File "../build/HOSTCTL.EXE"
    IfErrors failed
  ${EndIf}
  ${If} ${IsNT}
    File "../build/WKWPASVC.EXE"
    IfErrors failed
    ; 0 registered; 4 a service of the name was there, never this run's,
    ; and left alone; 3 the service it made is still there after its own
    ; rollback failed; a helper that dies midway may leave one too. No
    ; service was there before (.onInit), so on any failure but 4 the
    ; rollback removes one by this install's image (RemoveService), an
    ; absent one counting as removed.
    StrCpy $Registered 1
    ExecWait '"$Prog\WKWPASVC.EXE" reg' $0
    IfErrors failed
    StrCmp $0 0 reg_done
    StrCmp $0 3 0 +2
      StrCpy $SvcOwned 1
    StrCmp $0 4 0 failed
    StrCpy $Registered 0
    ; recorded, so that a retry of the rollback leaves it alone too; a
    ; record that cannot say so offers no retry
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "ServiceForeign" 1
    IfErrors 0 +2
      StrCpy $RecordBad 1
    Goto failed
    reg_done:
    StrCpy $SvcOwned 1
  ${Else}
    WriteRegStr HKLM "${SAVED}" "" ""
    WriteRegStr HKLM "${RUN}" "WINWDM WPA" '"$Prog\WKWPA.EXE" /background'
    IfErrors failed
  ${EndIf}
  ; The protocol door and its INF in the kit's NDIS folder, for the user to
  ; add and bind through the network settings (question 490); never bound by
  ; this setup itself. An INF already there is copied aside first, so that a
  ; failed install puts it back.
  ${If} $Door == "WKNWPAP"
  ${AndIf} $XpFamily != 1
    Call ExtractDoor
    IfErrors failed
    Call VerifyDoorMachine
    StrCmp $DoorOk 1 0 failed
    StrCpy $InfName "WKNWPAP.INF"
    Call KeepInf
    StrCmp $InfOk 1 0 failed
    Call ExtractDoorInf
    IfErrors failed
    ReadINIStr $0 "$Prog\WKNWPAP.INF" "Manufacturer" "%RDC%"
    StrCmp $0 $DoorModel 0 failed
  ${ElseIf} $Door == "WKNWPA"
    File "../build/WKNWPA.VXD"
    IfErrors failed
    StrCpy $InfName "WKNWPA.INF"
    Call KeepInf
    StrCmp $InfOk 1 0 failed
    File /oname=WKNWPA.INF "../ndis/wknwpa.inf"
    IfErrors failed
    ; 98 first edition and SE search only the INF folder for the door
    ; when it is bound to a further adapter (section 3.13); ME also
    ; searches INF\OTHER, where Have Disk leaves its copy
    ${If} $LevelSystem == "WIN98"
    ${OrIf} $LevelSystem == "WIN98SE"
      Call PlaceSystemInf
      StrCmp $InfOk 1 0 failed
    ${EndIf}
  ${EndIf}
  ; With profiles off, 9x Explorer only shows the current Start menu.
  ${If} ${IsNT}
    SetShellVarContext all
  ${Else}
    SetShellVarContext current
  ${EndIf}
  CreateDirectory "$SMPROGRAMS\RDC WinWDM"
  CreateShortcut "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk" "$Prog\WKWPA.EXE"
  SetShellVarContext all
  IfErrors failed
  ; the entry shown, its record complete, each write read before the next
  WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"
  IfErrors failed
  WriteRegStr HKLM "${ARP}" "UninstallString" '"$Unin\UNINST.EXE"'
  IfErrors failed
  WriteRegStr HKLM "${ARP}" "DisplayName" "RDC WinWDM WPA supplicant"
  IfErrors failed
  ; the original door INF, put aside, no longer needed, nor its record
  ${If} $InfBackup == 1
    Delete "$Prog\$InfName.BAK"
    ${If} ${FileExists} "$Prog\$InfName.BAK"
      DetailPrint "$Prog\$InfName.BAK is kept; the supplicant's removal deletes it."
    ${Else}
      ClearErrors
      WriteRegDWORD HKLM "${ARP}" "InfBackup" 0
      ${If} ${Errors}
        DetailPrint "The install record still names $InfName.BAK, which is gone; its removal passes it over."
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${IfNot} ${IsNT}
    Call FlushWpaRegistry9x
    StrCmp $0 0 0 failed
    ReadRegStr $0 HKLM "${ARP}" "UninstallString"
    StrCmp $0 '$\"$Unin\UNINST.EXE$\"' 0 failed
    ReadRegStr $0 HKLM "${RUN}" "WINWDM WPA"
    StrCmp $0 '$\"$Prog\WKWPA.EXE$\" /background' 0 failed
  ${EndIf}
  StrCpy $Started ""
  Goto done
  bad_pair:
    SetOutPath "$WINDIR"
    Delete "$Prog\$DoorSource"
    Delete "$Prog\WKNWPAP.INF"
    Call CloseHolds
    RMDir "$Prog"
    MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK
    SetErrorLevel 2
    Abort
  refused:
    MessageBox MB_OK|MB_ICONSTOP \
      "The folder $INSTDIR could not be made for administrators alone. Nothing was installed." /SD IDOK
    SetErrorLevel 2
    Abort
  stale:
    MessageBox MB_OK|MB_ICONSTOP \
      "An earlier record of the WPA supplicant could not be cleared. Nothing was installed." /SD IDOK
    SetErrorLevel 2
    Abort
  failed:
    ; Only what this run placed is taken back, the folders still held; then
    ; they are let go and the empty folders this run made removed. A retry
    ; by the uninstaller takes back the same, from the record. A retry
    ; from a record without the mark would take back more than this run
    ; placed: none is offered then.
    StrCpy $Rollback 1
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Rollback" 1
    IfErrors 0 +2
      StrCpy $MarkBad 1
    Call Cleanup
    Call CloseHolds
    Call RemoveMadeFolders
    MessageBox MB_OK|MB_ICONSTOP "The WPA supplicant could not be installed." /SD IDOK
    SetErrorLevel 2
    Abort
  done:
  Call CloseHolds
SectionEnd

!ifdef WITH_WKN6
; Publish the restart result after the supplicant section has also finished.
Function .onInstSuccess
  ${If} ${SectionIsSelected} ${SecNdis620}
    IfRebootFlag 0 +2
      SetErrorLevel 3010
  ${EndIf}
FunctionEnd
!endif

Function ExtractDoor
  ${If} $DoorMachine == 0x8664
    File /oname=WKNWPA64.SYS "../build/WKNWPAPX64/WKNWPAP.SYS"
  ${Else}
    File "../build/WKNWPAP.SYS"
  ${EndIf}
FunctionEnd

Function ExtractDoorInf
  ${If} $DoorMachine == 0x8664
    File /oname=WKNWPAP.INF "../ndis/wknwpa64.inf"
  ${Else}
    File /oname=WKNWPAP.INF "../ndis/wknwpap.inf"
  ${EndIf}
FunctionEnd

!macro DoorHeaderByte value
  FileReadByte $0 $2
  IfErrors pe_close
  IntCmp $2 ${value} 0 pe_close pe_close
!macroend

; IMAGE_DOS_HEADER.e_lfanew and IMAGE_FILE_HEADER.Machine (WDK 7.1 winnt.h).
Function VerifyDoorMachine
  StrCpy $DoorOk 0
  ClearErrors
  FileOpen $0 "$Prog\$DoorSource" r
  IfErrors pe_done
  !insertmacro DoorHeaderByte 0x4d
  !insertmacro DoorHeaderByte 0x5a
  FileSeek $0 0 END $1
  IfErrors pe_close
  IntOp $1 $1 - 24  ; the PE signature and COFF header must fit
  FileSeek $0 60 SET
  IfErrors pe_close
  StrCpy $3 0
  StrCpy $4 0
  pe_offset:
    FileReadByte $0 $2
    IfErrors pe_close
    IntOp $2 $2 << $4
    IntOp $3 $3 | $2
    IntOp $4 $4 + 8
    IntCmp $4 32 0 pe_offset pe_close
  IntCmp $3 64 0 pe_close
  IntCmp $3 $1 0 0 pe_close
  FileSeek $0 $3 SET
  IfErrors pe_close
  !insertmacro DoorHeaderByte 0x50
  !insertmacro DoorHeaderByte 0x45
  !insertmacro DoorHeaderByte 0
  !insertmacro DoorHeaderByte 0
  FileReadByte $0 $3
  FileReadByte $0 $2
  IfErrors pe_close
  IntOp $2 $2 << 8
  IntOp $3 $3 | $2
  IntCmp $3 $DoorMachine 0 pe_close pe_close
  StrCpy $DoorOk 1
  pe_close:
    FileClose $0
  pe_done:
FunctionEnd

; A queued path in $7 that begins with the given folder path: q_hit.
!macro QueuedPrefix prefix
  StrLen $2 "${prefix}"
  StrCpy $2 $7 $2
  StrCmp $2 "${prefix}" q_hit
!macroend

; The selected door's INF ($InfName) in the programs' folder: noted as this
; run's when it is not there ($PlacedInf), else copied aside beside it, as
; $InfName.BAK ($InfBackup), so that a failed install puts it back and,
; should that fail, the original is still there to be found. $InfOk 0 when
; it cannot be copied (a .BAK already there among the causes).
Function KeepInf
  StrCpy $PlacedInf ""
  StrCpy $InfBackup 0
  StrCpy $InfOk 1
  ; the INF's state recorded before it is replaced, for a retry
  ClearErrors
  WriteRegStr HKLM "${ARP}" "InfName" "$InfName"
  IfErrors inf_record
  IfFileExists "$Prog\$InfName" inf_there
    StrCpy $PlacedInf "$InfName"
    WriteRegStr HKLM "${ARP}" "InfPlaced" "$InfName"
    IfErrors inf_record
    Return
  inf_there:
  System::Call 'kernel32::CopyFileA(t "$Prog\$InfName", t "$Prog\$InfName.BAK", i 1) i .r0'
  StrCmp $0 0 inf_failed
  StrCpy $InfBackup 1
  WriteRegDWORD HKLM "${ARP}" "InfBackup" 1
  IfErrors inf_record
  Return
  ; a record a retry could not follow: none is offered
  inf_record:
  StrCpy $RecordBad 1
  inf_failed:
  StrCpy $InfOk 0
FunctionEnd

; The 98 door INF, just placed in the programs' folder, copied into the
; system's INF folder as $WINDIR\INF\WKNWPA.INF, where 98 first edition and
; SE look for the door when it is bound to a further adapter (section 3.13).
; Copied only when no file of the name is there (CopyFileA failing when one
; is, so another's is never overwritten); the copy's identity (FileIdentity)
; is then recorded as SystemInfId, by which, with its door content
; (DoorInfCheck), alone a removal deletes it. A file already there is kept:
; one that declares the door serves as well and the index is dropped for it,
; any other is told. The driver search's index is dropped after the copy.
; $InfOk 0 when the copy or its record fails; a copy whose identity is known
; stays in $SysInfId for the rollback, one whose identity cannot be read is
; kept and named, never deleted unchecked.
Function PlaceSystemInf
  StrCpy $InfOk 1
  StrCpy $SysInfId ""
  StrCpy $IdPath "$WINDIR\INF\WKNWPA.INF"
  IfFileExists "$WINDIR\INF\WKNWPA.INF" 0 sys_copy
    Call DoorInfCheck
    StrCmp $InfDoor 1 0 sys_other
    DetailPrint "$WINDIR\INF\WKNWPA.INF is already there and declares the door; this setup did not place it, and keeps it."
    Call DropDriverIndex
    Return
  sys_other:
    Push "WPA supplicant setup: $WINDIR\INF\WKNWPA.INF is not the supplicant's door INF and was kept; Windows 98 may ask for the door's INF for a second network adapter."
    Call WpaSetupLog
    MessageBox MB_OK|MB_ICONEXCLAMATION \
      "$WINDIR\INF\WKNWPA.INF is not the supplicant's door INF, so it was kept; Windows 98 may ask for the door's INF for a second network adapter." /SD IDOK
    Return
  sys_copy:
  System::Call 'kernel32::CopyFileA(t "$Prog\WKNWPA.INF", t "$WINDIR\INF\WKNWPA.INF", i 1) i .r0'
  StrCmp $0 0 sys_failed
  Call FileIdentity
  StrCmp $IdValue "" sys_unread
  StrCpy $SysInfId "$IdValue"
  ClearErrors
  WriteRegStr HKLM "${ARP}" "SystemInfId" "$IdValue"
  IfErrors sys_record
  Call DropDriverIndex
  Return
  ; a record a retry could not follow: none is offered; the copy known by
  ; its identity is taken back by the rollback
  sys_record:
  StrCpy $RecordBad 1
  Goto sys_failed
  sys_unread:
  Push "WPA supplicant setup: the copy at $WINDIR\INF\WKNWPA.INF could not be read and was kept."
  Call WpaSetupLog
  MessageBox MB_OK|MB_ICONEXCLAMATION \
    "Setup could not read the file it copied to $WINDIR\INF\WKNWPA.INF, so it was kept: inspect it." /SD IDOK
  sys_failed:
  StrCpy $InfOk 0
FunctionEnd

; Whether the INF at $IdPath declares the supplicant's door ($InfDoor 1):
; the device ID WKNWPA that NETDI looks for, from this project's provider.
!macro DoorInfCheck prefix
Function ${prefix}DoorInfCheck
  Push $0
  StrCpy $InfDoor 0
  ReadINIStr $0 "$IdPath" "WKNWPA.ndi" "DeviceID"
  StrCmp $0 "WKNWPA" 0 door_inf_done
  ReadINIStr $0 "$IdPath" "Strings" "RDC"
  StrCmp $0 "Retro Driver Consortium" 0 door_inf_done
  StrCpy $InfDoor 1
  door_inf_done:
  ClearErrors
  Pop $0
FunctionEnd
!macroend
!insertmacro DoorInfCheck ""
!insertmacro DoorInfCheck "un."

; The 98 index of the INF folder, DRVIDX.BIN and DRVDATA.BIN, which Windows
; rebuilds at its next driver search when they are gone; until then an INF
; placed in the folder or taken from it is not seen (section 3.13). Only on
; 98 first edition and SE, the systems the INF is placed on. A file that
; stays is told, not refused: the old index only hides the INF; the error
; flag of its deletion is not left to the caller.
!macro DropDriverIndex prefix
Function ${prefix}DropDriverIndex
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
    Delete "$WINDIR\INF\DRVIDX.BIN"
    Delete "$WINDIR\INF\DRVDATA.BIN"
    ${If} ${FileExists} "$WINDIR\INF\DRVIDX.BIN"
    ${OrIf} ${FileExists} "$WINDIR\INF\DRVDATA.BIN"
      Push "WPA supplicant setup: the driver index in $WINDIR\INF could not be deleted; delete DRVIDX.BIN and DRVDATA.BIN there, then restart Windows."
      Call ${prefix}WpaSetupLog
    ${EndIf}
  ${EndIf}
  ClearErrors
FunctionEnd
!macroend
!insertmacro DropDriverIndex ""
!insertmacro DropDriverIndex "un."

!macro WpaQueuedPaths
    !insertmacro QueuedPrefix "$Prog\"
    !insertmacro QueuedPrefix "$Unin\"
    StrCmp $7 "$Prog" q_hit
    StrCmp $7 "$Unin" q_hit
    SetShellVarContext current
    StrCpy $2 "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"
    SetShellVarContext all
    StrCmp $7 $2 q_hit
    StrCmp $7 "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk" q_hit
    StrCmp $7 "$WINDIR\WKWPAUN.EXE" q_hit
    ${If} $XpFamily == 1
      StrCmp $7 "$INSTDIR" q_hit
    ${EndIf}
!macroend
!ifdef WITH_WKN6
!macro Wkn6QueuedPaths
    StrCmp $7 "${NDIS620_AWAY}" q_hit
!macroend
!endif

!include "setup_pending_renames.nsh"
!insertmacro ScanPendingRenames QueuedHere 1 WpaQueuedPaths
!ifdef WITH_WKN6
!insertmacro ScanPendingRenames Wkn6CarrierQueued 2 Wkn6QueuedPaths
!insertmacro ScanPendingRenames un.Wkn6CarrierQueued 2 Wkn6QueuedPaths
!endif

; The empty folders this run made, after a failed install (the holds let go).
; A folder this run made that is still there (files in it wait for the
; restart, or it is held): queued for the restart, its answer read, or named.
!macro QueueMadeFolder path
  ${If} ${FileExists} "${path}\*.*"
    ; never queued on Windows 95, 98 and ME, whose queue's write is not
    ; reported: named there instead
    StrCpy $0 0
    ${If} ${IsNT}
      System::Call 'kernel32::MoveFileExA(t "${path}", i 0, i 4) i .r0'
    ${EndIf}
    ${If} $0 == 0
      MessageBox MB_OK|MB_ICONEXCLAMATION \
        "The folder ${path} was left in place. Remove it before installing the WPA supplicant again." /SD IDOK
    ${Else}
      MessageBox MB_OK|MB_ICONINFORMATION \
        "The folder ${path} is removed when Windows restarts." /SD IDOK
    ${EndIf}
  ${EndIf}
!macroend
Function RemoveMadeFolders
  Push $0
  SetOutPath "$TEMP"
  ${If} $MadeWpa == 1
    RMDir "$INSTDIR\WPA"
    !insertmacro QueueMadeFolder "$INSTDIR\WPA"
  ${EndIf}
  ${If} $MadeNdis == 1
    RMDir "$INSTDIR\NDIS"
    !insertmacro QueueMadeFolder "$INSTDIR\NDIS"
  ${EndIf}
  ${If} $MadeRoot == 1
    RMDir "$INSTDIR"
    !insertmacro QueueMadeFolder "$INSTDIR"
  ${EndIf}
  Pop $0
  StrCpy $MadeRoot 0
  StrCpy $MadeNdis 0
  StrCpy $MadeWpa 0
FunctionEnd

; What the path on the stack is: 0 nothing, 1 a folder that is not a
; reparse point, 2 anything else (a file, a reparse point, an unreadable
; one). GetFileAttributesA: INVALID_FILE_ATTRIBUTES (-1) with
; ERROR_FILE_NOT_FOUND (2) or ERROR_PATH_NOT_FOUND (3) is nothing;
; FILE_ATTRIBUTE_DIRECTORY 0x10, FILE_ATTRIBUTE_REPARSE_POINT 0x400.
!macro FolderKindFunction prefix
Function ${prefix}FolderKind
  Exch $0
  Push $1
  Push $2
  System::Call 'kernel32::GetFileAttributesA(t r0) i .r1 ?e'
  Pop $2
  StrCpy $0 2
  IntCmp $1 -1 0 kind_known kind_known
    StrCmp $2 2 0 +2
      StrCpy $0 0
    StrCmp $2 3 0 +2
      StrCpy $0 0
    Goto kind_done
  kind_known:
  IntOp $2 $1 & 0x410
  IntCmp $2 0x10 0 kind_done kind_done
    StrCpy $0 1
  kind_done:
  Pop $2
  Pop $1
  Exch $0
FunctionEnd
!macroend
!insertmacro FolderKindFunction ""
!insertmacro FolderKindFunction "un."

; The XP family's folder (section 3.13): the service's own, WKWPASVC in the
; Windows folder, made by this run with its final descriptor (the
; Administrators group its owner; a protected DACL: SYSTEM and
; Administrators full control, Users read and execute, inherited), held with
; the Windows folder itself (HoldFolder) until the files are placed and the
; service registered (CloseHolds). The Windows folder's own protection is
; trusted, as every system service trusts it: if ordinary users could change
; it the system would be theirs already, so its ACL is not read. The
; security of a folder already there is never changed. A Windows volume
; that keeps no ACLs (FAT) is noted. $FolderOk 1, else 0, the folder this run
; made removed.
Function XpFolders
  Push $1
  Push $2
  Push $R5
  Push $R6
  StrCpy $FolderOk 0
  StrCpy $HWin 0
  StrCpy $HSvc 0
  ; The volume holding the Windows folder (GetVolumePathNameA), then its
  ; flags: without FILE_PERSISTENT_ACLS (8) any user can already replace the
  ; system's own files there; noted, recorded and logged. Either call
  ; failing notes nothing.
  StrCpy $NoAcls 0
  System::Call 'kernel32::GetVolumePathNameA(t "$WINDIR", t .R5, i ${NSIS_MAX_STRLEN}) i .R6'
  StrCmp $R6 0 xp_acls
  System::Call 'kernel32::GetVolumeInformationA(t R5, i 0, i 0, i 0, i 0, *i .R6, i 0, i 0) i .R5'
  StrCmp $R5 0 xp_acls
  IntOp $R6 $R6 & 8
  StrCmp $R6 0 0 xp_acls
    StrCpy $NoAcls 1
    DetailPrint "The Windows volume keeps no permissions: the supplicant's folder cannot be kept for administrators alone."
  xp_acls:
  System::Call 'advapi32::ConvertStringSecurityDescriptorToSecurityDescriptorA(t "O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)", i 1, *i .r1, i 0) i .r2'
  StrCmp $2 0 xp_done
  ; SECURITY_ATTRIBUTES, allocated and checked before it is filled: its
  ; size, the descriptor, not inherited
  System::Alloc 12
  Pop $2
  StrCmp $2 0 xp_sd
  System::Call '*$2(i 12, i r1, i 0)'
  StrCpy $HoldPath "$WINDIR"
  Call HoldFolder
  StrCpy $HWin $Held
  StrCmp $HWin 0 xp_bad
  ; ERROR_ALREADY_EXISTS or any other failure refuses
  System::Call 'kernel32::CreateDirectoryA(t "$INSTDIR", i r2) i .R5'
  StrCmp $R5 0 xp_bad
  StrCpy $HoldPath "$INSTDIR"
  Call HoldFolder
  StrCpy $HSvc $Held
  StrCmp $HSvc 0 xp_bad_made
  StrCpy $FolderOk 1
  Goto xp_free
  xp_bad_made:
    RMDir "$INSTDIR"
    ${If} ${FileExists} "$INSTDIR\*.*"
      MessageBox MB_OK|MB_ICONEXCLAMATION \
        "The folder $INSTDIR was left in place. Remove it before installing the WPA supplicant again." /SD IDOK
    ${EndIf}
  xp_bad:
    Call CloseHolds
  xp_free:
  System::Free $2
  xp_sd:
  System::Call 'kernel32::LocalFree(i r1)'
  xp_done:
  Pop $R6
  Pop $R5
  Pop $2
  Pop $1
FunctionEnd

; Opens the folder $HoldPath and keeps it open, so that it can be neither
; renamed nor deleted while held (FILE_LIST_DIRECTORY | READ_CONTROL |
; FILE_READ_ATTRIBUTES, 0x00020081, without FILE_SHARE_DELETE;
; FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT), and reads by
; that handle that it is a folder and not a reparse point. $Held the handle,
; else 0 (the handle closed).
Function HoldFolder
  Push $1
  Push $2
  Push $3
  Push $4
  StrCpy $Held 0
  ; FILE_SHARE_READ | FILE_SHARE_WRITE; OPEN_EXISTING
  System::Call 'kernel32::CreateFileA(t "$HoldPath", i 0x00020081, i 3, i 0, i 3, i 0x02200000, i 0) i .r1'
  IntCmp $1 -1 hold_done
  ; BY_HANDLE_FILE_INFORMATION, its attributes first
  System::Alloc 52
  Pop $2
  StrCmp $2 0 hold_close
  System::Call 'kernel32::GetFileInformationByHandle(i r1, i r2) i .r3'
  System::Call '*$2(i .r4)'
  System::Free $2
  StrCmp $3 0 hold_close
  IntOp $4 $4 & 0x410
  IntCmp $4 0x10 0 hold_close hold_close
  StrCpy $Held $1
  hold_close:
  StrCmp $Held 0 0 hold_done
  System::Call 'kernel32::CloseHandle(i r1)'
  hold_done:
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; The held folders let go, the service's first.
Function CloseHolds
  ${If} $HSvc != ""
  ${AndIf} $HSvc != 0
    System::Call 'kernel32::CloseHandle(i $HSvc)'
  ${EndIf}
  ${If} $HWin != ""
  ${AndIf} $HWin != 0
    System::Call 'kernel32::CloseHandle(i $HWin)'
  ${EndIf}
  StrCpy $HSvc 0
  StrCpy $HWin 0
FunctionEnd

; On the XP family the component starts unticked: only the user's tick, or
; on an unattended run (/S) the switch /WPA itself, a whole word, installs it
; (record 0036, section 3.13). An interactive run shows it unticked unless
; /WPA is given (DESKTOP passes it when its own box is ticked); the user
; can clear the box.
Function XpSelection
  ${GetParameters} $0
  StrCpy $8 0
!ifdef WITH_WKN6
  StrCpy $9 0
!endif
  ; Each argument as Windows divides the line: whitespace ends one only
  ; outside quotes; a quote after an even number of backslashes opens or
  ; closes them and is not part of the argument, one after an odd number is
  ; a character of it (an argument holding a backslash is never /WPA, so
  ; the backslashes are kept as they are), and inside quotes two quotes are
  ; one quote, a character of it. /WPA compared with its case.
  StrCpy $2 ""
  StrCpy $3 0
  StrCpy $4 0
  StrCpy $6 0
  StrCpy $7 0
  next_char:
    StrCpy $1 $0 1
    StrCpy $0 $0 "" 1
    StrCmp $1 "" token
    StrCmp $1 '"' quote
    StrCmp $1 "\" slash
    StrCpy $4 0
    StrCmp $3 1 add
    StrCmp $1 " " token
    StrCmp $1 "$\t" token
  add:
    StrCpy $2 "$2$1"
    Goto next_char
  slash:
    IntOp $4 $4 + 1
    Goto add
  quote:
    IntOp $5 $4 % 2
    StrCpy $4 0
    StrCmp $5 1 add
    StrCmp $3 1 0 toggle
    StrCpy $5 $0 1
    StrCmp $5 '"' 0 toggle
    StrCpy $0 $0 "" 1
    Goto add
  toggle:
    IntOp $3 $3 ^ 1
    Goto next_char
  token:
    ; Scan the whole command before changing either selection.
    StrCpy $5 $2 11
    StrCmp $5 "/NDISLEVEL=" level_token
    StrCpy $5 $2 10
    StrCmp $5 "/NDISLEVEL" invalid_level
    ; This prefix covers both rejected aliases and their malformed forms.
    StrCpy $5 $2 6
    StrCmp $5 "/NDIS6" invalid_level
!ifdef WITH_WKN6
    StrCmpS $2 "/XPX64DESKTOP" 0 +2
      StrCpy $8 1
    StrCmpS $2 "/XPX86DESKTOP" 0 +2
      StrCpy $9 1
!endif
    StrCmpS $2 "/WPA" 0 +2
      StrCpy $6 1
    Goto token_done
  level_token:
    StrCmp $3 0 0 invalid_level
    StrCmp $7 0 0 invalid_level
    StrCmp $2 "/NDISLEVEL=6.20" 0 invalid_level
    StrCpy $7 1
  token_done:
    StrCpy $2 ""
    StrCmp $1 "" 0 next_char
!ifdef WITH_WKN6
    Call Wkn6Target
    ; DESKTOP has already offered the x64 choice, before installing KMDF.
    StrCmp $Wkn6Target "x64" 0 desktop_ndis_done
    ${If} $8 == 1
      !insertmacro SetSectionFlag ${SecNdis620} ${SF_RO}
      ${If} $7 == 1
        !insertmacro SelectSection ${SecNdis620}
      ${EndIf}
    ${EndIf}
    desktop_ndis_done:
    ${If} $Wkn6Target == "xp"
      ${If} $9 == 1
        !insertmacro SetSectionFlag ${SecNdis620} ${SF_RO}
        ${If} $7 == 1
          !insertmacro SelectSection ${SecNdis620}
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${If} $Wkn6Available == 1
      ${If} $7 == 1
        IfSilent 0 ndis_selection_done
          !insertmacro SelectSection ${SecNdis620}
        ndis_selection_done:
      ${EndIf}
    ${Else}
      !insertmacro SetSectionFlag ${SecNdis620} ${SF_RO}
      SectionSetText ${SecNdis620} ""
      StrCmp $7 1 invalid_level
    ${EndIf}
!else
    StrCmp $7 1 invalid_level
!endif
!ifdef WITH_WKN6
    StrCmp $Wkn6Available 1 wpa_optional
!endif
    StrCmp $XpFamily 1 0 done
  wpa_optional:
    StrCmp $6 1 done
  untick:
    !insertmacro UnselectSection ${SecSupplicant}
  done:
    Return
  invalid_level:
    ; Draft wording, in the form of DESKTOP Setup's level refusal.
    Push "Invalid or unavailable reported level or Setup switch."
    Call Wkn6RemovalLog
    MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable reported level or Setup switch." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

!ifdef WITH_WKN6
; Check the Windows 2000 kit and WPA prerequisites before NDIS 6.20
; can place anything, and only when WPA was selected.
Function WpaSelectedKitPreflight
  ${If} $DeferredKit == 1
  ${AndIf} ${SectionIsSelected} ${SecSupplicant}
    Call WpaKitPreflight
  ${EndIf}
FunctionEnd
!endif

Function ComponentsPre
!ifdef WITH_WKN6
  StrCmp $Wkn6Available 1 components_done
!endif
  StrCmp $XpFamily 1 components_done
    Abort
  components_done:
FunctionEnd

Var KitMaintenance

; A file of the supplicant's deleted, its result checked ($DelState): 0 gone;
; 1 one that stays queued for deletion at the next restart, on NT alone (by
; MoveFileExA with MOVEFILE_DELAY_UNTIL_REBOOT, its result read), $Pending 1;
; 2 kept for a retry (on 95, 98 and ME always, whose only queue, WININIT.INI,
; is written unreported; on NT when the queue refuses; or the kit's
; maintenance, which cannot wait for a restart).
!macro DelFile prefix
Function ${prefix}DelFile
  Push $0
  StrCpy $DelState 0
  Delete "$DelPath"
  IfFileExists "$DelPath" 0 del_done
  StrCpy $DelState 2
  StrCmp $KitMaintenance 1 del_done
  ; Windows 95, 98 and ME queue a deletion only in WININIT.INI, whose write
  ; is not reported: there the file is kept and the removal retried
  ${IfNot} ${IsNT}
    Goto del_done
  ${EndIf}
  System::Call 'kernel32::MoveFileExA(t "$DelPath", i 0, i 4) i .r0'
  StrCmp $0 0 del_done
  StrCpy $DelState 1
  StrCpy $Pending 1
  StrCpy $QList "$QList|$DelPath"
  del_done:
  Pop $0
FunctionEnd
!macroend
!insertmacro DelFile ""
!insertmacro DelFile "un."
; Whether a value under HKLM is there, by its own status: $VsState 0 there,
; 2 (ERROR_FILE_NOT_FOUND, the key or the value) not there, else the error;
; the key opened with KEY_QUERY_VALUE.
!macro ValueStateFunction prefix
Function ${prefix}ValueState
  Push $1
  Push $2
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "$VsKey", i 0, i 1, *i .r1) i .r2'
  StrCmp $2 0 0 vs_done
  System::Call 'advapi32::RegQueryValueExA(i r1, t "$VsName", i 0, i 0, i 0, i 0) i .r2'
  System::Call 'advapi32::RegCloseKey(i r1)'
  vs_done:
  StrCpy $VsState $2
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro ValueStateFunction ""
!insertmacro ValueStateFunction "un."
; The volume serial (28) is common to both identities. NT uses the file
; index (44, 48). On 9x use the VFAT creation time (4, 8) and size (36)
; so a retry does not depend on the index surviving a restart. Convert the
; returned UTC time back to VFAT's local time for a stable identity.
; 9x does not support FILE_SHARE_DELETE.
!macro FileIdentityFunction prefix
Function ${prefix}FileIdentity
  Push $1
  Push $2
  Push $3
  Push $4
  StrCpy $IdValue ""
  System::Alloc 52
  Pop $2
  StrCmp $2 0 id_done
  ${If} ${IsNT}
    System::Call 'kernel32::CreateFileA(t "$IdPath", i 0x80, i 7, i 0, i 3, i 0, i 0) i .r1'
  ${Else}
    System::Call 'kernel32::CreateFileA(t "$IdPath", i 0x80000000, i 3, i 0, i 3, i 0, i 0) i .r1'
  ${EndIf}
  IntCmp $1 -1 id_free
  System::Call 'kernel32::GetFileInformationByHandle(i r1, i r2) i .r3'
  System::Call 'kernel32::CloseHandle(i r1)'
  StrCmp $3 0 id_free
  IntOp $4 $2 + 28
  System::Call '*$4(i .r3)'
  StrCpy $IdValue "$3"
  ${If} ${IsNT}
    IntOp $4 $2 + 44
    System::Call '*$4(i .r3)'
    StrCpy $IdValue "$IdValue:$3"
    IntOp $4 $2 + 48
    System::Call '*$4(i .r3)'
    StrCpy $IdValue "$IdValue:$3"
  ${Else}
    IntOp $4 $2 + 4
    System::Call 'kernel32::FileTimeToLocalFileTime(i r4, i r4) i .r3'
    ${If} $3 == 0
      StrCpy $IdValue ""
      Goto id_free
    ${EndIf}
    System::Call '*$4(i .r3)'
    StrCpy $IdValue "$IdValue:$3"
    IntOp $4 $2 + 8
    System::Call '*$4(i .r3)'
    StrCpy $IdValue "$IdValue:$3"
    IntOp $4 $2 + 36
    System::Call '*$4(i .r3)'
    StrCpy $IdValue "$IdValue:$3"
  ${EndIf}
  id_free:
  System::Free $2
  id_done:
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro FileIdentityFunction ""
!insertmacro FileIdentityFunction "un."
; A leftover added to $0 by its own status (FolderKind): a file or a folder
; that is there, or a path that cannot be read, to be looked at; $0 shown
; and begun again once it is long, so that no path is cut off.
!macro LeftAdd text
  StrCpy $0 "$0 ${text};"
  StrLen $2 $0
  ${If} $2 > 600
    MessageBox MB_OK|MB_ICONSTOP "Left:$0" /SD IDOK
    StrCpy $0 ""
  ${EndIf}
!macroend
!macro LeftFile path
  Push "${path}"
  Call ${prefix}FolderKind
  Pop $2
  ${If} $2 == 1
    !insertmacro LeftAdd "${path} (a folder where a file was expected: inspect it)"
  ${ElseIf} $2 != 0
    !insertmacro LeftAdd "${path}"
  ${EndIf}
!macroend
!macro LeftFolder path
  Push "${path}"
  Call ${prefix}FolderKind
  Pop $2
  ${If} $2 == 1
    !insertmacro LeftAdd "the folder ${path}"
  ${ElseIf} $2 != 0
    !insertmacro LeftAdd "${path} (could not be read: inspect it)"
  ${EndIf}
!macroend
; One of the entry's values deleted when it is there; $1 1 when it stays
; or cannot be read.
!macro DropArpValue prefix name
  StrCpy $VsKey "${ARP}"
  StrCpy $VsName "${name}"
  Call ${prefix}ValueState
  ${If} $VsState == 0
    ClearErrors
    DeleteRegValue HKLM "${ARP}" "${name}"
    IfErrors 0 +2
      StrCpy $1 1
  ${ElseIf} $VsState != 2
    StrCpy $1 1
  ${EndIf}
!macroend
!macro DeleteWpaFile prefix path
  StrCpy $DelPath "${path}"
  Call ${prefix}DelFile
  StrCpy $CleanupReason "Could not remove file $DelPath."
  StrCmp $DelState 2 keep
!macroend
!macro DeleteWpaProgram prefix name
  !insertmacro DeleteWpaFile "${prefix}" "$Prog\${name}"
!macroend

; The supplicant's service removed by the service control manager itself,
; whether its program is there or not: a service that is not there is
; already removed (ERROR_SERVICE_DOES_NOT_EXIST, 1060); one that is there is
; removed only when its registered image is this install's program, stopped
; first (up to 22 seconds: WKWPASVC.EXE allows itself 21 to stop, its
; SERVICE_STOP_MS, and one more). The image is read whole as UTF-16
; (QueryServiceConfigW, its fourth field, the first three skipped: a
; register named for several fields keeps the first one's value) and must be
; one quoted absolute path and nothing
; else; it is this install's when it is the same file as $Prog\WKWPASVC.EXE
; (volume serial and file index, so that a short and a long spelling agree),
; or, the registered file being gone, when its path converts exactly to that
; one. Any other is left, told. $SvcOk 1 when it is gone or left, else 0.
; One field of the two BY_HANDLE_FILE_INFORMATION records in $9: unequal,
; svc_identity_bad (the files are not the same).
!macro SameField offset
  IntOp $3 $9 + ${offset}
  System::Call '*$3(i .r6)'
  IntOp $3 $3 + 52
  System::Call '*$3(i .r8)'
  StrCmp $6 $8 0 svc_identity_bad
!macroend

!macro RemoveService prefix
Function ${prefix}RemoveService
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $8
  Push $9
  Push $R1
  StrCpy $SvcOk 0
  ; SC_MANAGER_CONNECT
  System::Call 'advapi32::OpenSCManagerA(i 0, i 0, i 1) i .r1'
  StrCmp $1 0 svc_done
  ; SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_STOP | DELETE
  System::Call 'advapi32::OpenServiceA(i r1, t "WKWPASVC", i 0x10025) i .r2 ?e'
  Pop $3
  StrCmp $2 0 0 svc_open
    StrCmp $3 1060 0 svc_manager
    StrCpy $SvcOk 1
    StrCpy $SvcOwned 0
    Goto svc_manager
  svc_open:
  ; QUERY_SERVICE_CONFIGW, its image path the fourth field
  System::Alloc 8192
  Pop $4
  StrCmp $4 0 svc_service
  System::Call 'advapi32::QueryServiceConfigW(i r2, i r4, i 8192, *i .r5) i .r6'
  StrCmp $6 0 svc_free
  System::Call '*$4(i, i, i, i .r5)'
  StrCmp $5 0 svc_free
  ; one quoted absolute path: '"', a drive letter's ':' and '\', no other
  ; quote, and '"' last
  System::Call 'kernel32::lstrlenW(i r5) i .r6'
  IntCmp $6 6 0 svc_foreign
  System::Call '*$5(&i2 .r3)'
  StrCmp $3 34 0 svc_foreign
  IntOp $7 $5 + 4
  System::Call '*$7(&i2 .r3)'
  StrCmp $3 58 0 svc_foreign
  IntOp $7 $5 + 6
  System::Call '*$7(&i2 .r3)'
  StrCmp $3 92 0 svc_foreign
  StrCpy $8 1
  IntOp $9 $6 - 1
  svc_quotes:
    IntOp $7 $8 * 2
    IntOp $7 $7 + $5
    System::Call '*$7(&i2 .r3)'
    IntCmp $8 $9 svc_last
    StrCmp $3 34 svc_foreign
    IntOp $8 $8 + 1
    Goto svc_quotes
  svc_last:
  StrCmp $3 34 0 svc_foreign
  ; the path alone: the closing quote ended, the opening one passed
  System::Call '*$7(&i2 0)'
  IntOp $7 $5 + 2
  ; the registered path in the ANSI code page with nothing lost
  ; (WC_NO_BEST_FIT_CHARS, no default character used), else empty
  System::Call 'kernel32::WideCharToMultiByte(i 0, i 0x400, i r7, i -1, t .R1, i ${NSIS_MAX_STRLEN}, i 0, *i 0 r3) i .r6'
  StrCmp $6 0 svc_lossy
  StrCmp $3 0 svc_spelled
  svc_lossy:
  StrCpy $R1 ""
  svc_spelled:
  ; the same file by its identity (opened with FILE_READ_ATTRIBUTES, 0x80):
  ; BY_HANDLE_FILE_INFORMATION's volume
  ; serial (28) and file index (44, 48), two of them in $9; a file not
  ; found (ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND) alone is gone, any
  ; other failure leaves the service for a retry
  System::Alloc 104
  Pop $9
  StrCmp $9 0 svc_free
  System::Call 'kernel32::CreateFileW(i r7, i 0x80, i 7, i 0, i 3, i 0x02000000, i 0) i .r8 ?e'
  Pop $3
  IntCmp $8 -1 0 svc_open_image svc_open_image
    StrCmp $3 2 svc_gone_file
    StrCmp $3 3 svc_gone_file
    Goto svc_identity_unread
  svc_open_image:
  System::Call 'kernel32::GetFileInformationByHandle(i r8, i r9) i .r6'
  System::Call 'kernel32::CloseHandle(i r8)'
  StrCmp $6 0 svc_identity_unread
  System::Call 'kernel32::CreateFileA(t "$Prog\WKWPASVC.EXE", i 0x80, i 7, i 0, i 3, i 0x02000000, i 0) i .r8 ?e'
  Pop $3
  IntCmp $8 -1 0 svc_open_ours svc_open_ours
    ; this install's program gone while the registered one is there
    StrCmp $3 2 svc_identity_bad
    StrCmp $3 3 svc_identity_bad
    Goto svc_identity_unread
  svc_open_ours:
  IntOp $3 $9 + 52
  System::Call 'kernel32::GetFileInformationByHandle(i r8, i r3) i .r6'
  System::Call 'kernel32::CloseHandle(i r8)'
  StrCmp $6 0 svc_identity_unread
  !insertmacro SameField 28
  !insertmacro SameField 44
  !insertmacro SameField 48
  System::Free $9
  Goto svc_ours
  svc_gone_file:
  ; the registered file gone: its path against this one, and against the
  ; spelling an earlier removal recorded once it knew the service as this
  ; install's
  System::Free $9
  StrCmp $R1 "" svc_foreign
  StrCmp $R1 "$Prog\WKWPASVC.EXE" svc_ours
  StrCpy $VsKey "${ARP}"
  StrCpy $VsName "ServiceImage"
  Call ${prefix}ValueState
  StrCmp $VsState 2 svc_foreign
  StrCmp $VsState 0 0 svc_unread
  ClearErrors
  ReadRegStr $8 HKLM "${ARP}" "ServiceImage"
  IfErrors svc_unread
  StrCmp $8 "" svc_foreign
  StrCmp $R1 $8 svc_ours svc_foreign
  svc_identity_bad:
  System::Free $9
  Goto svc_foreign
  svc_identity_unread:
  System::Free $9
  svc_unread:
  MessageBox MB_OK|MB_ICONEXCLAMATION \
    "The program of the service WKWPASVC could not be read; the service was left for a retry." /SD IDOK
  Goto svc_free
  svc_ours:
  StrCpy $SvcOwned 1
  ; its spelling recorded for a retry, should its file go before it does;
  ; a record that cannot be written is logged, and the service, known as
  ; this install's, is removed even so (its file stays until it is)
  ${If} $R1 != ""
    ClearErrors
    WriteRegStr HKLM "${ARP}" "ServiceImage" "$R1"
    ${If} ${Errors}
      DetailPrint "The service's program, $R1, could not be recorded for a retry."
    ${EndIf}
  ${EndIf}
  ; SERVICE_STATUS: its state the second field; SERVICE_STOPPED 1
  System::Call 'advapi32::QueryServiceStatus(i r2, i r4) i .r6'
  StrCmp $6 0 svc_free
  System::Call '*$4(i .r6, i .r5)'
  StrCmp $5 1 svc_delete
  ; SERVICE_CONTROL_STOP; a stop already under way is waited for as well
  System::Call 'advapi32::ControlService(i r2, i 1, i r4) i .r6'
  StrCpy $3 0
  svc_wait:
    System::Call 'advapi32::QueryServiceStatus(i r2, i r4) i .r6'
    StrCmp $6 0 svc_free
    System::Call '*$4(i .r6, i .r5)'
    StrCmp $5 1 svc_delete
    IntOp $3 $3 + 1
    IntCmp $3 220 svc_free
    Sleep 100
    Goto svc_wait
  svc_delete:
  ; ERROR_SERVICE_MARKED_FOR_DELETE (1072): an earlier removal's, completed
  ; at the next restart
  System::Call 'advapi32::DeleteService(i r2) i .r6 ?e'
  Pop $3
  StrCmp $6 0 0 svc_gone
  StrCmp $3 1072 0 svc_free
  StrCpy $Pending 1
  svc_gone:
  StrCpy $SvcOk 1
  StrCpy $SvcOwned 0
  Goto svc_free
  ; a service of that name that is not this install's: left as it is,
  ; told, and the removal goes on
  svc_foreign:
  MessageBox MB_OK|MB_ICONEXCLAMATION \
    "A service named WKWPASVC that is not this supplicant's was left in place." /SD IDOK
  StrCpy $SvcOk 1
  StrCpy $SvcOwned 0
  svc_free:
  System::Free $4
  svc_service:
  System::Call 'advapi32::CloseServiceHandle(i r2)'
  svc_manager:
  System::Call 'advapi32::CloseServiceHandle(i r1)'
  svc_done:
  Pop $R1
  Pop $9
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro RemoveService ""
!insertmacro RemoveService "un."

; The folder $RmPath removed if empty. Still there: when nothing is left in
; it but the supplicant's own files and folders (their removal waiting for a
; restart) or nothing at all (the folder held open), its removal is queued
; for the restart as well ($Pending 1). $RmFailed holds the path when
; removal cannot be arranged. A folder containing other files is kept
; and named, to be cleared before the supplicant is installed again.
; Whether $QPath is one of the paths this removal queued ($QHit 1).
!macro QListHasFunction prefix
Function ${prefix}QListHas
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $QHit 0
  StrCpy $1 "$QList|"
  StrCpy $2 "|$QPath|"
  StrLen $3 $2
  StrCpy $4 0
  ql_scan:
    StrCpy $5 $1 $3 $4
    StrCmp $5 "" ql_done
    StrCmp $5 $2 ql_hit
    IntOp $4 $4 + 1
    Goto ql_scan
  ql_hit:
  StrCpy $QHit 1
  ql_done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro QListHasFunction ""
!insertmacro QListHasFunction "un."
!macro RemoveFolder prefix
Function ${prefix}RemoveFolder
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  ; RemoveDirectoryA, its status read: removed, or not there
  ; (ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND), is settled; anything else
  ; goes through the listing, which keeps it for a retry on any failure
  System::Call 'kernel32::RemoveDirectoryA(t "$RmPath") i .r1 ?e'
  Pop $5
  StrCmp $1 0 0 rm_done
  StrCmp $5 2 rm_done
  StrCmp $5 3 rm_done
  ; What is left, listed by the system's own calls so that a failed listing
  ; is told from its end (ERROR_NO_MORE_FILES, 18): each entry only one of
  ; the paths this removal queued; WIN32_FIND_DATAA, its name at 44.
  System::Alloc 320
  Pop $3
  StrCmp $3 0 rm_failed
  System::Call 'kernel32::FindFirstFileA(t "$RmPath\*.*", i r3) i .r1 ?e'
  Pop $5
  IntCmp $1 -1 0 rm_scan rm_scan
    System::Free $3
    ; the folder gone meanwhile (ERROR_PATH_NOT_FOUND); anything else,
    ; ERROR_FILE_NOT_FOUND on a folder that always lists "." among them, is
    ; a failure
    StrCmp $5 3 rm_done
    Goto rm_failed
  rm_scan:
    IntOp $4 $3 + 44
    System::Call 'kernel32::lstrcpynA(t .r2, i r4, i 260)'
    StrCmp $2 "." rm_next
    StrCmp $2 ".." rm_next
    StrCpy $QPath "$RmPath\$2"
    Call ${prefix}QListHas
    StrCmp $QHit 1 rm_next
    System::Call 'kernel32::FindClose(i r1)'
    System::Free $3
    Goto rm_left
  rm_next:
    System::Call 'kernel32::FindNextFileA(i r1, i r3) i .r4 ?e'
    Pop $5
    StrCmp $4 0 0 rm_scan
  System::Call 'kernel32::FindClose(i r1)'
  System::Free $3
  StrCmp $5 18 0 rm_failed
  ; queued after what is in it, which is queued already; never on Windows
  ; 95, 98 and ME, whose queue's write is not reported
  ${IfNot} ${IsNT}
    Goto rm_failed
  ${EndIf}
  System::Call 'kernel32::MoveFileExA(t "$RmPath", i 0, i 4) i .r1'
  StrCmp $1 0 rm_failed
  StrCpy $Pending 1
  StrCpy $QList "$QList|$RmPath"
  Goto rm_done
  rm_failed:
  StrCpy $RmFailed "$RmPath"
  Goto rm_done
  rm_left:
    MessageBox MB_OK|MB_ICONEXCLAMATION \
      "The folder $RmPath holds files this setup did not place, so it was kept. Remove it before installing the supplicant again." /SD IDOK
  rm_done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro RemoveFolder ""
!insertmacro RemoveFolder "un."

; Stop the service before deleting its executable or saved networks. If
; stopping fails, keep the uninstaller and files so removal can be retried.
; $CleanOk 1 when all was taken back (removals left until Windows restarts
; told); it never aborts, so that its caller lets go of what it holds. On a
; failed install ($Rollback 1, or a retry of one, from the record) only what
; that run placed is taken back. Every write and delete is read; the
; uninstaller goes after everything else it could retry, and the record
; last. A hard failure keeps the record, shown in Add or Remove Programs for
; a retry while its uninstaller is there; otherwise the entry is cleared and
; what is left is named.
!macro Cleanup prefix
Function ${prefix}Cleanup
  ClearErrors
  StrCpy $CleanOk 0
  StrCpy $Pending 0
  StrCpy $RmFailed ""
  StrCpy $UninState 0
  StrCpy $QList ""
  StrCpy $Retry "$WINDIR\WKWPAUN.EXE"
  StrCpy $RetryKept 0
  ; the copy is this install's only when its record names it and the file
  ; there is the one it recorded (its identity); any other is another's,
  ; and kept (3)
  StrCpy $RetryIdRec ""
  ${If} $InInstaller != 1
  ${AndIf} ${FileExists} "$Retry"
    StrCpy $RetryKept 3
    StrCpy $VsKey "${ARP}"
    StrCpy $VsName "RetryCopy"
    Call ${prefix}ValueState
    ${If} $VsState == 0
      ClearErrors
      ReadRegStr $0 HKLM "${ARP}" "RetryCopy"
      StrCpy $CleanupReason "Could not read RetryCopy in the supplicant uninstall record for $Retry."
      IfErrors keep
      ${If} $0 == "$Retry"
        StrCpy $VsName "RetryId"
        Call ${prefix}ValueState
        ${If} $VsState == 0
          ClearErrors
          ReadRegStr $RetryIdRec HKLM "${ARP}" "RetryId"
          StrCpy $CleanupReason "Could not read RetryId in the supplicant uninstall record for $Retry."
          IfErrors keep
          StrCpy $IdPath "$Retry"
          Call ${prefix}FileIdentity
          ${If} $IdValue != ""
          ${AndIf} $IdValue == $RetryIdRec
            StrCpy $RetryKept 1
          ${EndIf}
        ${ElseIf} $VsState != 2
          StrCpy $CleanupReason "Could not check RetryId in the supplicant uninstall record for $Retry."
          Goto keep
        ${EndIf}
      ${EndIf}
    ${ElseIf} $VsState != 2
      StrCpy $CleanupReason "Could not check RetryCopy in the supplicant uninstall record for $Retry."
      Goto keep
    ${EndIf}
  ${EndIf}
  ; The door INF of a failed install, whatever becomes of the service: the
  ; one that run made goes; one that was there is put back from its copy,
  ; which is kept, and named, if that fails; each outcome recorded.
  ${If} $Rollback == 1
    ${If} $PlacedInf != ""
      !insertmacro DeleteWpaFile "${prefix}" "$Prog\$PlacedInf"
      StrCpy $VsKey "${ARP}"
      StrCpy $VsName "InfPlaced"
      Call ${prefix}ValueState
      ${If} $VsState == 0
        ClearErrors
        DeleteRegValue HKLM "${ARP}" "InfPlaced"
        StrCpy $CleanupReason "Could not delete InfPlaced from the supplicant uninstall record."
        IfErrors keep
      ${ElseIf} $VsState != 2
        StrCpy $CleanupReason "Could not check InfPlaced in the supplicant uninstall record."
        Goto keep
      ${EndIf}
    ${EndIf}
    ${If} $InfBackup == 1
    ${AndIf} ${FileExists} "$Prog\$InfName.BAK"
      System::Call 'kernel32::CopyFileA(t "$Prog\$InfName.BAK", t "$Prog\$InfName", i 0) i .r0'
      ${If} $0 != 0
        !insertmacro DeleteWpaFile "${prefix}" "$Prog\$InfName.BAK"
        ClearErrors
        WriteRegDWORD HKLM "${ARP}" "InfBackup" 0
        StrCpy $CleanupReason "Could not clear InfBackup in the supplicant uninstall record."
        IfErrors keep
      ${Else}
        MessageBox MB_OK|MB_ICONSTOP \
          "The original $InfName could not be put back; it is kept as $Prog\$InfName.BAK." /SD IDOK
        StrCpy $CleanupReason "Could not restore $Prog\$InfName from $Prog\$InfName.BAK."
        Goto keep
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ; The door INF this install placed in the system's INF folder for the 98
  ; driver search (PlaceSystemInf), on a removal and a failed install alike:
  ; deleted only while it is still the file recorded and declares the door,
  ; then the driver index dropped; any other file of the name is another's,
  ; and kept. A record that cannot be read, or a file that cannot be told
  ; from another's (its identity unread, or the recorded identity without
  ; the door), keeps the install for a retry.
  ${If} $InInstaller != 1
    StrCpy $VsKey "${ARP}"
    StrCpy $VsName "SystemInfId"
    Call ${prefix}ValueState
    StrCpy $SysInfId ""
    ${If} $VsState == 0
      ClearErrors
      ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"
      StrCpy $CleanupReason "Could not read SystemInfId in the supplicant uninstall record."
      IfErrors keep
      StrCpy $CleanupReason "SystemInfId in the supplicant uninstall record is empty."
      StrCmp $SysInfId "" keep
    ${ElseIf} $VsState != 2
      StrCpy $CleanupReason "Could not check SystemInfId in the supplicant uninstall record."
      Goto keep
    ${EndIf}
  ${EndIf}
  ${If} $SysInfId != ""
    Push "$WINDIR\INF\WKNWPA.INF"
    Call ${prefix}FolderKind
    Pop $0
    ${If} $0 != 0
      StrCpy $IdPath "$WINDIR\INF\WKNWPA.INF"
      Call ${prefix}FileIdentity
      Call ${prefix}DoorInfCheck
      ${If} $IdValue == $SysInfId
      ${AndIf} $InfDoor == 1
        !insertmacro DeleteWpaFile "${prefix}" "$WINDIR\INF\WKNWPA.INF"
        ; gone only when its absence is read (FolderKind 0)
        Push "$WINDIR\INF\WKNWPA.INF"
        Call ${prefix}FolderKind
        Pop $0
        StrCpy $CleanupReason "Could not confirm the removal of $WINDIR\INF\WKNWPA.INF."
        StrCmp $0 0 0 keep
        Call ${prefix}DropDriverIndex
      ${ElseIf} $IdValue == ""
      ${OrIf} $IdValue == $SysInfId
        StrCpy $CleanupReason "Could not tell whether $WINDIR\INF\WKNWPA.INF is the copy this supplicant placed: inspect it."
        Goto keep
      ${Else}
        DetailPrint "$WINDIR\INF\WKNWPA.INF is not the copy this supplicant placed; it is kept."
      ${EndIf}
    ${Else}
      ; gone already (a retry after its deletion): the index still dropped
      Call ${prefix}DropDriverIndex
    ${EndIf}
  ${EndIf}
  ${If} ${IsNT}
    ${If} $Registered == 1
      Call ${prefix}RemoveService
      StrCpy $CleanupReason "Could not verify, stop or delete the WKWPASVC service."
      StrCmp $SvcOk 1 0 keep
    ${EndIf}
  ${Else}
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
      StrCpy $CleanupReason "The WPA supplicant window did not close."
      IntCmp $1 50 keep stop_wait keep
    stopped:
    ; The startup value once the window is gone, so that its menu cannot
    ; write it again after the check.
    StrCpy $VsKey "${RUN}"
    StrCpy $VsName "WINWDM WPA"
    Call ${prefix}ValueState
    ${If} $VsState == 0
      ClearErrors
      DeleteRegValue HKLM "${RUN}" "WINWDM WPA"
      StrCpy $CleanupReason "Could not delete the WINWDM WPA startup value."
      IfErrors keep
    ${ElseIf} $VsState != 2
      StrCpy $CleanupReason "Could not check the WINWDM WPA startup value."
      Goto keep
    ${EndIf}
  ${EndIf}
  ; Remove each group only when its last shortcut is gone.
  SetShellVarContext current
  StrCpy $DelPath "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"
  Call ${prefix}DelFile
  StrCpy $1 ""
  ${If} $DelState == 2
    StrCpy $1 $DelPath
  ${EndIf}
  RMDir "$SMPROGRAMS\RDC WinWDM"
  SetShellVarContext all
  !insertmacro DeleteWpaFile "${prefix}" "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"
  RMDir "$SMPROGRAMS\RDC WinWDM"
  ${If} $1 != ""
    StrCpy $CleanupReason "Could not remove file $1."
    Goto keep
  ${EndIf}
  !insertmacro DeleteWpaProgram "${prefix}" WKWPA.EXE
  !insertmacro DeleteWpaProgram "${prefix}" WKWPASVC.EXE
  ${If} $Prog == "$WINDIR\WKWPASVC"
    !insertmacro DeleteWpaProgram "${prefix}" HOSTCTL.EXE
  ${EndIf}
  ${If} $DoorSource == "WKNWPA64.SYS"
    !insertmacro DeleteWpaProgram "${prefix}" WKNWPA64.SYS
  ${Else}
    !insertmacro DeleteWpaProgram "${prefix}" WKNWPAP.SYS
  ${EndIf}
  !insertmacro DeleteWpaProgram "${prefix}" WKNWPA.VXD
  ${If} $Rollback != 1
    !insertmacro DeleteWpaProgram "${prefix}" WKNWPAP.INF
    !insertmacro DeleteWpaProgram "${prefix}" WKNWPA.INF
    ; an earlier INF's copy a finished install could not delete
    ${If} $InfBackup == 1
    ${AndIf} $InfName != ""
      !insertmacro DeleteWpaFile "${prefix}" "$Prog\$InfName.BAK"
    ${EndIf}
  ${EndIf}
  ; the saved networks: KEY_QUERY_VALUE opens it when it is there
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${SAVED}", i 0, i 1, *i .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegCloseKey(i r1)'
    ClearErrors
    DeleteRegKey HKLM "${SAVED}"
    StrCpy $CleanupReason "Could not delete the registry key for the saved WPA networks."
    IfErrors keep
  ${ElseIf} $0 != 2
    StrCpy $CleanupReason "Could not open the registry key for the saved WPA networks (error $0)."
    Goto keep
  ${EndIf}
  SetOutPath "$TEMP"
  ; _?= keeps this image open. Setup removes it after the child exits.
  ; Avoid a pending delete of a new copy if WPA is added again before reboot.
  ${If} $KitMaintenance != 1
    ${If} $Rollback != 1
      !insertmacro DeleteWpaFile "${prefix}" "$Unin\SETUP.EXE"
    ${EndIf}
    ; While a folder this setup made is still to be removed, a copy of the
    ; uninstaller outside the folders is the retry, so that a removal that
    ; fails among them can still be retried; it goes once they are settled.
    ${If} $InInstaller != 1
    ${AndIf} $RetryKept != 1
      ; each made folder by its own status (FolderKind): there, or not
      ; readable, needs the retry
      StrCpy $1 0
      ${If} $MadeWpa == 1
        Push "$INSTDIR\WPA"
        Call ${prefix}FolderKind
        Pop $0
        StrCmp $0 0 +2
          StrCpy $1 1
      ${EndIf}
      ${If} $MadeNdis == 1
        Push "$INSTDIR\NDIS"
        Call ${prefix}FolderKind
        Pop $0
        StrCmp $0 0 +2
          StrCpy $1 1
      ${EndIf}
      ${If} $MadeRoot == 1
        Push "$INSTDIR"
        Call ${prefix}FolderKind
        Pop $0
        StrCmp $0 0 +2
          StrCpy $1 1
      ${EndIf}
      ${If} $1 == 1
        ; another's file of that name kept: the original stays the retry
        StrCmp $RetryKept 3 keep_conflict
        ; the copy made exclusively (CopyFileA failing if a file of the name
        ; is there), and only then its identity and ownership recorded; a
        ; copy that cannot be recorded is taken away again, the original
        ; kept as the retry
        System::Call 'kernel32::CopyFileA(t "$Unin\UNINST.EXE", t "$Retry", i 1) i .r0'
        StrCpy $CleanupReason "Could not copy $Unin\UNINST.EXE to $Retry."
        StrCmp $0 0 keep_copy
        StrCpy $IdPath "$Retry"
        Call ${prefix}FileIdentity
        StrCmp $IdValue "" keep_copy_ours
        ClearErrors
        WriteRegStr HKLM "${ARP}" "RetryId" "$IdValue"
        WriteRegStr HKLM "${ARP}" "RetryCopy" "$Retry"
        IfErrors keep_copy_ours
        StrCpy $RetryIdRec "$IdValue"
        StrCpy $RetryKept 1
      ${EndIf}
    ${EndIf}
    ; the entry pointed at the copy, once the file there is still the one
    ; recorded, and read back before the original goes, on the first run
    ; and on every retry; a handoff that fails keeps the original as the
    ; retry (2: the copy stays this install's)
    ${If} $RetryKept == 1
      StrCpy $IdPath "$Retry"
      Call ${prefix}FileIdentity
      ${If} $IdValue == ""
      ${OrIf} $IdValue != $RetryIdRec
        StrCpy $RetryKept 3
        StrCpy $CleanupReason "Could not verify the recorded identity of $Retry."
        Goto keep
      ${EndIf}
      ClearErrors
      WriteRegStr HKLM "${ARP}" "UninstallString" '"$Retry"'
      IfErrors retry_handoff
      ReadRegStr $0 HKLM "${ARP}" "UninstallString"
      StrCmp $0 '"$Retry"' 0 retry_handoff
    ${EndIf}
    ; the uninstaller last of the files, once nothing else is left to retry
    !insertmacro DeleteWpaFile "${prefix}" "$Unin\UNINST.EXE"
    StrCpy $UninState $DelState
    ; The folders this setup made go too, each only if it is left empty, the
    ; ones within first; Setup's own failed run removes them itself once it
    ; lets go of them.
    ${If} $InInstaller != 1
      ${If} $MadeWpa == 1
        StrCpy $RmPath "$INSTDIR\WPA"
        Call ${prefix}RemoveFolder
      ${EndIf}
      ${If} $MadeNdis == 1
        StrCpy $RmPath "$INSTDIR\NDIS"
        Call ${prefix}RemoveFolder
      ${EndIf}
      ${If} $MadeRoot == 1
        StrCpy $RmPath "$INSTDIR"
        Call ${prefix}RemoveFolder
      ${EndIf}
      StrCpy $CleanupReason "Could not remove folder $RmFailed."
      StrCmp $RmFailed "" 0 keep
    ${EndIf}
  ${EndIf}
  ${If} $RetryKept == 1
    ; deleted only while it is still the file recorded
    StrCpy $IdPath "$Retry"
    Call ${prefix}FileIdentity
    ${If} $IdValue == ""
    ${OrIf} $IdValue != $RetryIdRec
      StrCpy $RetryKept 3
      StrCpy $CleanupReason "Could not verify the recorded identity of $Retry."
      Goto keep
    ${EndIf}
    !insertmacro DeleteWpaFile "${prefix}" "$Retry"
    StrCpy $RetryKept 0
  ${EndIf}
  ; the record goes last, once nothing is left to retry
  ClearErrors
  DeleteRegKey HKLM "${ARP}"
  ${If} ${Errors}
    ; the entry, at least, cleared: what is left is a record a new
    ; install deletes
    StrCpy $1 0
    !insertmacro DropArpValue "${prefix}" DisplayName
    !insertmacro DropArpValue "${prefix}" UninstallString
    ${If} $1 == 1
      MessageBox MB_OK|MB_ICONEXCLAMATION \
        "The WPA supplicant was removed, but its entry in Add or Remove Programs could not be." /SD IDOK
    ${EndIf}
  ${EndIf}
  Call ${prefix}FlushWpaRegistry9x
  ${If} $0 != 0
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONEXCLAMATION "WPA supplicant removal completed. Setup could not confirm that Windows stored the registry changes." /SD IDOK
  ${EndIf}
  ${If} $Pending == 1
    MessageBox MB_OK|MB_ICONINFORMATION \
      "Restart Windows to finish removing the WPA supplicant from $INSTDIR." /SD IDOK
  ${EndIf}
  StrCpy $Started ""
  StrCpy $CleanOk 1
  Return
  keep_conflict:
    MessageBox MB_OK|MB_ICONSTOP \
      "$Retry is not this supplicant's, so it was kept. A retry needs that name while the folders are removed: move that file, then retry." /SD IDOK
    StrCpy $CleanupReason "The retry path $Retry is occupied by a file this install did not record."
    Goto keep
  retry_handoff:
    StrCpy $RetryKept 2
    StrCpy $CleanupReason "Could not point the supplicant uninstall record at $Retry."
    Goto keep
  keep_copy_ours:
    ; this install's copy, never recorded: taken away, or named
    Delete "$Retry"
    ${If} ${FileExists} "$Retry"
      MessageBox MB_OK|MB_ICONEXCLAMATION \
        "$Retry is a copy of this supplicant's uninstaller that could not be recorded or deleted: delete it by hand." /SD IDOK
    ${EndIf}
    StrCpy $CleanupReason "Could not record the identity and ownership of $Retry."
  keep_copy:
    MessageBox MB_OK|MB_ICONSTOP \
      "The uninstaller could not be copied to $Retry, which a retry needs while the folders are removed." /SD IDOK
  keep:
    Push "WPA supplicant removal refused: $CleanupReason"
    Call ${prefix}WpaSetupLog
    StrCpy $Started ""
    ; what was queued is told even so
    ${If} $Pending == 1
      MessageBox MB_OK|MB_ICONINFORMATION \
        "Some of the WPA supplicant's files are removed when Windows restarts." /SD IDOK
    ${EndIf}
    ; the record kept, and shown, for a retry, while its uninstaller is there
    ; and not queued for deletion; else the entry cleared
    StrCmp $MarkBad 1 keep_manual
    StrCmp $RecordBad 1 keep_manual
    ${If} $InInstaller == 1
    ${AndIf} $LayoutOk != 1
      Goto keep_manual
    ${EndIf}
    ${If} $RetryKept == 1
      StrCpy $0 "$Retry"
    ${Else}
      StrCmp $UninState 0 0 keep_manual
      StrCpy $0 "$Unin\UNINST.EXE"
    ${EndIf}
    IfFileExists "$0" 0 keep_manual
    ClearErrors
    WriteRegStr HKLM "${ARP}" "UninstallString" '"$0"'
    IfErrors keep_manual
    WriteRegStr HKLM "${ARP}" "DisplayName" "RDC WinWDM WPA supplicant"
    IfErrors keep_manual
    Call ${prefix}FlushWpaRegistry9x
    ${If} $0 == 0
      MessageBox MB_OK|MB_ICONSTOP \
        "The WPA supplicant could not be removed. Close its programs, or restart Windows, then retry its uninstaller." /SD IDOK
    ${Else}
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "Setup could not confirm that Windows stored the WPA registry changes." /SD IDOK
    ${EndIf}
    Return
  keep_manual:
    StrCpy $1 0
    !insertmacro DropArpValue "${prefix}" DisplayName
    !insertmacro DropArpValue "${prefix}" UninstallString
    ${If} $1 == 1
      MessageBox MB_OK|MB_ICONEXCLAMATION \
        "The WPA supplicant's entry in Add or Remove Programs could not be cleared; it does nothing now." /SD IDOK
    ${EndIf}
    ; what is left of this install's, named exactly: the service only when
    ; it is known as this install's, each of its files and the shortcut
    ; that is still there, the folders it made that are still there, an
    ; earlier INF's copy with where it goes back, and its retry copy
    MessageBox MB_OK|MB_ICONSTOP \
      "The WPA supplicant could not be removed, and no retry can be offered. What is left of it follows: remove it by hand." /SD IDOK
    StrCpy $0 ""
    ${If} $SvcOwned == 1
      !insertmacro LeftAdd "the service WKWPASVC"
    ${EndIf}
    !insertmacro LeftFile "$Prog\WKWPA.EXE"
    !insertmacro LeftFile "$Prog\WKWPASVC.EXE"
    ${If} $Prog == "$WINDIR\WKWPASVC"
      !insertmacro LeftFile "$Prog\HOSTCTL.EXE"
    ${EndIf}
    ${If} $DoorSource == "WKNWPA64.SYS"
      !insertmacro LeftFile "$Prog\WKNWPA64.SYS"
    ${Else}
      !insertmacro LeftFile "$Prog\WKNWPAP.SYS"
    ${EndIf}
    !insertmacro LeftFile "$Prog\WKNWPA.VXD"
    ${If} $Rollback == 1
      ${If} $PlacedInf != ""
        !insertmacro LeftFile "$Prog\$PlacedInf"
      ${EndIf}
    ${Else}
      !insertmacro LeftFile "$Prog\WKNWPAP.INF"
      !insertmacro LeftFile "$Prog\WKNWPA.INF"
      !insertmacro LeftFile "$Unin\SETUP.EXE"
    ${EndIf}
    ; the door INF in the INF folder: named when it is the copy recorded,
    ; for inspection when that cannot be told
    ${If} $SysInfId != ""
      Push "$WINDIR\INF\WKNWPA.INF"
      Call ${prefix}FolderKind
      Pop $2
      ${If} $2 != 0
        StrCpy $IdPath "$WINDIR\INF\WKNWPA.INF"
        Call ${prefix}FileIdentity
        Call ${prefix}DoorInfCheck
        ${If} $IdValue == $SysInfId
        ${AndIf} $InfDoor == 1
          !insertmacro LeftFile "$WINDIR\INF\WKNWPA.INF"
        ${ElseIf} $IdValue == ""
        ${OrIf} $IdValue == $SysInfId
          !insertmacro LeftAdd "$WINDIR\INF\WKNWPA.INF (could not be told from another's: inspect it)"
        ${EndIf}
      ${EndIf}
    ${ElseIf} $InInstaller != 1
      ; a record whose SystemInfId is there but could not be read
      StrCpy $VsKey "${ARP}"
      StrCpy $VsName "SystemInfId"
      Call ${prefix}ValueState
      ${If} $VsState != 2
        Push "$WINDIR\INF\WKNWPA.INF"
        Call ${prefix}FolderKind
        Pop $2
        ${If} $2 != 0
          !insertmacro LeftAdd "$WINDIR\INF\WKNWPA.INF (could not be told from another's: inspect it)"
        ${EndIf}
      ${EndIf}
    ${EndIf}
    !insertmacro LeftFile "$Unin\UNINST.EXE"
    !insertmacro LeftFile "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"
    SetShellVarContext current
    !insertmacro LeftFile "$SMPROGRAMS\RDC WinWDM\Wireless networks.lnk"
    SetShellVarContext all
    ${If} $RetryKept == 1
    ${OrIf} $RetryKept == 2
      !insertmacro LeftFile "$Retry"
    ${EndIf}
    ; an earlier INF's copy: after a finished install, one more file to
    ; delete; after a failed one, the original to put back
    ${If} $InfBackup == 1
    ${AndIf} $Rollback != 1
      !insertmacro LeftFile "$Prog\$InfName.BAK"
    ${EndIf}
    ${If} $MadeWpa == 1
      !insertmacro LeftFolder "$INSTDIR\WPA"
    ${EndIf}
    ${If} $MadeNdis == 1
      !insertmacro LeftFolder "$INSTDIR\NDIS"
    ${EndIf}
    ${If} $MadeRoot == 1
      !insertmacro LeftFolder "$INSTDIR"
    ${EndIf}
    ${If} $0 != ""
      MessageBox MB_OK|MB_ICONSTOP "Left:$0" /SD IDOK
    ${EndIf}
    ${If} $Rollback == 1
    ${AndIf} $InfBackup == 1
    ${AndIf} ${FileExists} "$Prog\$InfName.BAK"
      MessageBox MB_OK|MB_ICONSTOP \
        "$Prog\$InfName.BAK holds the original $InfName: copy it back over $Prog\$InfName, then delete the copy." /SD IDOK
    ${EndIf}
FunctionEnd
!macroend
!insertmacro Cleanup ""
!insertmacro Cleanup "un."
Function .onInstFailed
  StrCmp $Started 1 0 failed_holds
    StrCpy $Rollback 1
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Rollback" 1
    IfErrors 0 +2
      StrCpy $MarkBad 1
    Call Cleanup
  failed_holds:
  Call CloseHolds
  StrCmp $Rollback 1 0 +2
    Call RemoveMadeFolders
  Call FlushWpaRegistry9x
FunctionEnd

; One character of the validated ComponentId in $R0, at offset bytes, read as
; UTF-16 and folded to lower case (A to Z alone), against the code of the
; same character of "wknwpap"; any other jumps to value_other.
!macro WkWchar offset code
  IntOp $R1 $R0 + ${offset}
  System::Call '*$R1(&i2 .r3)'
  IntCmp $3 65 0 +3
  IntCmp $3 90 0 0 +2
    IntOp $3 $3 + 32
  IntCmp $3 ${code} 0 value_other value_other
!macroend

Function un.onInit
  SetShellVarContext all
!ifdef WITH_WKN6
  Call un.Wkn6ReadRun
  IfErrors 0 +3
    SetErrorLevel 2
    Abort
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/WKN6UNINSTALL" $1
  IfErrors wpa_uninstall
  StrCmp $1 "" wkn6_uninstall
    SetErrorLevel 2
    Abort
  wkn6_uninstall:
    StrCpy $Wkn6Uninstall 1
    Return
  wpa_uninstall:
!endif
  Call un.ReadLevelSystem
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/KITMAINT" $1
  IfErrors +2
    StrCpy $KitMaintenance 1
  ; Add/Remove does not supply _?=: on the XP family the folder is its own
  ; fixed one, whatever the record holds; else the one this supplicant's
  ; own record names, else (a record written before it named one) the
  ; kit's, else the Windows folder's WINWDM.
  StrCpy $MadeRoot 0
  StrCpy $MadeNdis 0
  ; a record from before it named the WPA folder: removed as it always was
  StrCpy $MadeWpa 1
  ; a failed install's retry: what that run placed, from its record
  ReadRegDWORD $Rollback HKLM "${ARP}" "Rollback"
  ReadRegStr $InfName HKLM "${ARP}" "InfName"
  ReadRegStr $PlacedInf HKLM "${ARP}" "InfPlaced"
  ReadRegDWORD $InfBackup HKLM "${ARP}" "InfBackup"
  ReadRegStr $SysInfId HKLM "${ARP}" "SystemInfId"
  ; the XP family: its own folder, as a whole, whatever the record holds
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    StrCpy $0 "$WINDIR\WKWPASVC"
    StrCpy $Prog $0
    StrCpy $Unin $0
    ; The protected XP folder has only the source Setup selected.
    IfFileExists "$Prog\WKNWPA64.SYS" 0 +2
      StrCpy $DoorSource "WKNWPA64.SYS"
    StrCpy $MadeRoot 1
    StrCpy $MadeNdis 0
    StrCpy $MadeWpa 0
    Goto folder_known
  ${EndIf}
  ReadRegStr $0 HKLM "${ARP}" "InstallLocation"
  StrCmp $0 "" 0 own_folder
  ReadRegStr $0 HKLM "${KIT}" "InstallLocation"
  StrCmp $0 "" 0 +2
    StrCpy $0 "$WINDIR\WINWDM"
  Goto folder_known
  own_folder:
    ReadRegDWORD $MadeRoot HKLM "${ARP}" "MadeFolder"
    ReadRegDWORD $MadeNdis HKLM "${ARP}" "MadeNdisFolder"
    ClearErrors
    ReadRegDWORD $1 HKLM "${ARP}" "MadeWpaFolder"
    IfErrors +2
      StrCpy $MadeWpa $1
    ReadRegStr $Prog HKLM "${ARP}" "ProgramFolder"
    ReadRegStr $Unin HKLM "${ARP}" "UninstallFolder"
  folder_known:
  StrCpy $INSTDIR $0
  ; a record from before it named them: the kit's layout
  StrCmp $Prog "" 0 +2
    StrCpy $Prog "$INSTDIR\NDIS"
  StrCmp $Unin "" 0 +2
    StrCpy $Unin "$INSTDIR\WPA"
  ; On 98, ME, 2000 and the XP family the door is removed in the network
  ; settings first, so that no file is deleted under a bound protocol
  ; (question 484): a door the system installed refuses the removal. On 2000,
  ; XP and Server 2003 that is the protocol's
  ; registration, an instance of the NetTrans class whose ComponentId is
  ; WKNWPAP, which the network settings delete with the protocol; its file
  ; may stay in System32\Drivers until the system restarts. Both keys an
  ; instance can be under are walked: the class key (NETTRANS), and the
  ; binding engine's own key of the class (NETCOMP), where XP and Server
  ; 2003 keep their protocols while the class key holds none. A key or
  ; an instance that cannot be read refuses as well, and so does a
  ; ComponentId that is there but cannot be read as a string; only an
  ; instance whose values, all read, hold no ComponentId is passed over, and
  ; only the binding engine's key may be absent (no protocol registered).
  ${If} ${AtLeastWin2000}
    ; The class and each instance read by the registry's own calls: the
    ; class opened (KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, 9), its
    ; instances walked by RegEnumKeyExW until ERROR_NO_MORE_ITEMS (259) and
    ; nothing else; each instance's ComponentId read as stored, UTF-16, by
    ; RegQueryValueExW into a buffer of its own, 260 bytes, with its type and
    ; byte count (the count an in and out pointer, its destination written
    ; without a dot, which would drop it). Only a value that is not there (ERROR_FILE_NOT_FOUND, 2) is
    ; passed over; anything but a REG_SZ (1) of an even byte count from 2 to
    ; 260 whose first UTF-16 NUL is its last character refuses, as does every
    ; other failure (a longer value, ERROR_MORE_DATA, among them); it is
    ; compared as UTF-16, never converted. Each key is closed and each buffer
    ; freed on every path.
    ; $R4: 0 while the class key is walked, 1 for the binding engine's key
    StrCpy $R4 0
    System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETTRANS}", i 0, i 9, *i .r7) i .r5'
    StrCmp $5 0 0 door_installed
    door_walk:
    ; each instance's name as stored, UTF-16, in a buffer of its own (255
    ; characters and the NUL), passed back to RegOpenKeyExW unconverted
    System::Alloc 512
    Pop $R3
    StrCmp $R3 0 0 +3
      System::Call 'advapi32::RegCloseKey(i r7)'
      Goto door_installed
    StrCpy $1 0
    door_loop:
      System::Call 'advapi32::RegEnumKeyExW(i r7, i r1, i R3, *i 256, i 0, i 0, i 0, i 0) i .r5'
      StrCmp $5 259 door_walked
      StrCmp $5 0 0 door_found
      System::Call 'advapi32::RegOpenKeyExW(i r7, i R3, i 0, i 1, *i .r4) i .r5'
      StrCmp $5 0 0 door_found
      System::Alloc 260
      Pop $R0
      StrCmp $R0 0 0 +3
        System::Call 'advapi32::RegCloseKey(i r4)'
        Goto door_found
      System::Call 'advapi32::RegQueryValueExW(i r4, w "ComponentId", i 0, *i .r6, i R0, *i 260 r8) i .r5'
      System::Call 'advapi32::RegCloseKey(i r4)'
      StrCmp $5 2 value_absent
      StrCmp $5 0 0 value_bad
      StrCmp $6 1 0 value_bad
      IntCmp $8 2 0 value_bad
      IntCmp $8 260 0 0 value_bad
      IntOp $9 $8 % 2
      IntCmp $9 0 0 value_bad value_bad
      StrCpy $9 0
      value_scan:
        IntOp $R1 $R0 + $9
        System::Call '*$R1(&i2 .r3)'
        IntOp $9 $9 + 2
        IntCmp $9 $8 value_last
        StrCmp $3 0 value_bad value_scan
      value_last:
      StrCmp $3 0 0 value_bad
      ; WKNWPAP compared as UTF-16, its ASCII case folded: 16 bytes with the
      ; NUL, then each character
      IntCmp $8 16 0 value_other value_other
      !insertmacro WkWchar 0 119
      !insertmacro WkWchar 2 107
      !insertmacro WkWchar 4 110
      !insertmacro WkWchar 6 119
      !insertmacro WkWchar 8 112
      !insertmacro WkWchar 10 97
      !insertmacro WkWchar 12 112
      System::Free $R0
      Goto door_found
      value_other:
      System::Free $R0
      Goto next_instance
      value_bad:
      System::Free $R0
      Goto door_found
      value_absent:
      System::Free $R0
      next_instance:
      IntOp $1 $1 + 1
      Goto door_loop
    door_found:
      System::Free $R3
      System::Call 'advapi32::RegCloseKey(i r7)'
      Goto door_installed
    door_walked:
      System::Free $R3
      System::Call 'advapi32::RegCloseKey(i r7)'
      StrCmp $R4 0 0 door_clear
      StrCpy $R4 1
      ; ERROR_FILE_NOT_FOUND (2) alone is no protocol registered; any other
      ; failure refuses
      System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "${NETCOMP}", i 0, i 9, *i .r7) i .r5'
      StrCmp $5 0 door_walk
      StrCmp $5 2 door_clear door_installed
  ${ElseIf} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ; The protocol's registration decides, not its file: the network
    ; settings' removal deletes WKNWPA.VXD only at the next start when
    ; NDIS.VXD has it loaded, and may leave it. A file without a
    ; registration is deleted with the rest (Door9xLeft).
    IfFileExists "$SYSDIR\WKNWPA.VXD" 0 door_clear
    Call un.Door9xRegistered
    StrCmp $Door9xKey "" 0 door_installed_9x
    StrCpy $Door9xLeft 1
  ${EndIf}
  Goto door_clear
  door_installed_9x:
    Push "WPA supplicant removal refused: The protocol WINWDM WPA supplicant protocol is still installed ($Door9xKey). Remove it in Control Panel, Network, restart Windows, then remove the supplicant again."
    Goto door_refused
  door_installed:
    Push "WPA supplicant removal refused: The protocol WINWDM WPA supplicant protocol is still registered, or its registration could not be read. Remove it in the network settings, restart Windows if asked, then remove the supplicant again."
  door_refused:
    Call un.WpaSetupLog
    MessageBox MB_OK|MB_ICONSTOP \
      "Remove the WINWDM WPA supplicant protocol in the network settings before removing the RDC WinWDM WPA supplicant." /SD IDOK
    SetErrorLevel 2
    Abort
  door_clear:
FunctionEnd

; The 98 family keeps a protocol as an instance of Enum\Network\WKNWPA and
; a NetTrans class key naming its VxD; the network settings delete both
; when the protocol is removed. $Door9xKey returns the first key found, or
; "" when neither is there.
Function un.Door9xRegistered
  StrCpy $Door9xKey ""
  EnumRegKey $R5 HKLM "Enum\Network\WKNWPA" 0
  StrCmp $R5 "" 0 door9x_enum
  StrCpy $R6 0
  door9x_class:
    EnumRegKey $R5 HKLM "System\CurrentControlSet\Services\Class\NetTrans" $R6
    StrCmp $R5 "" door9x_done
    ReadRegStr $R7 HKLM "System\CurrentControlSet\Services\Class\NetTrans\$R5" "DeviceVxDs"
    StrCmp $R7 "wknwpa.vxd" door9x_found
    IntOp $R6 $R6 + 1
    Goto door9x_class
  door9x_enum:
    StrCpy $Door9xKey "Enum\Network\WKNWPA\$R5"
    Goto door9x_done
  door9x_found:
    StrCpy $Door9xKey "Services\Class\NetTrans\$R5"
  door9x_done:
FunctionEnd

; The kit's uninstaller runs this one silent and shows the reason from the
; setup log it shares with it (desktop.nsi, un.WpaRefusalReason).
!macro WpaSetupLog prefix
Function ${prefix}WpaSetupLog
  Exch $0
  Push $1
  ClearErrors
  FileOpen $1 "$TEMP\WINWDM-SETUP.LOG" a
  IfErrors wpa_log_done
  FileSeek $1 0 END
  IfErrors wpa_log_close
  FileWrite $1 "$0$\r$\n"
  wpa_log_close:
    FileClose $1
  wpa_log_done:
    Pop $1
    Pop $0
FunctionEnd
!macroend
!insertmacro WpaSetupLog ""
!insertmacro WpaSetupLog "un."

Function un.onUninstFailed
  Call un.FlushWpaRegistry9x
FunctionEnd

Section "Uninstall"
!ifdef WITH_WKN6
  ${If} $Wkn6Uninstall == 1
    Call un.Wkn6Remove
    Goto uninstall_done
  ${EndIf}
!endif
  ; a service of the name a failed install found there is not removed
  StrCpy $Registered 1
  StrCpy $VsKey "${ARP}"
  StrCpy $VsName "ServiceForeign"
  Call un.ValueState
  ${If} $VsState == 0
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "ServiceForeign"
    IfErrors svc_record_unread
    StrCmp $0 1 0 +2
      StrCpy $Registered 0
  ${ElseIf} $VsState != 2
    svc_record_unread:
    Push "WPA supplicant removal refused: Could not read ServiceForeign in the supplicant uninstall record."
    Call un.WpaSetupLog
    MessageBox MB_OK|MB_ICONSTOP \
      "The WPA supplicant's install record could not be read. Nothing was removed." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
  Call un.Cleanup
  StrCmp $CleanOk 1 +3
    SetErrorLevel 2
    Abort
  ; The door's VxD that its removed protocol left (un.onInit). No protocol
  ; names it, so a copy Windows still holds is only reported.
  ${If} $Door9xLeft == 1
    StrCpy $DelPath "$SYSDIR\WKNWPA.VXD"
    Call un.DelFile
    ${If} $DelState != 0
      Push "WKNWPA.VXD is still in use in the system folder; delete it after Windows restarts"
      Call un.WpaSetupLog
    ${EndIf}
  ${EndIf}
!ifdef WITH_WKN6
  uninstall_done:
!endif
SectionEnd
