Unicode false
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
Var Target
Var TargetBox
; The section's description, chosen by the system in Wdm120Option: the
; description macro expands to an If of its own and cannot sit in one.
Var Wdm120Text
!include "Sections.nsh"
!ifdef WITH_NDIS
Var NdisStarted
Var NdisHostWritten
!endif
Name "WINWDM"
OutFile "../build/DESKTOP/SETUP.EXE"
InstallDir "$WINDIR\WINWDM"
RequestExecutionLevel admin
SetCompressor zlib
!define MUI_ICON "../resources/kit.ico"
!define MUI_UNICON "../resources/remove.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "../resources/wizard.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "../resources/wizard.bmp"
!define MUI_WELCOMEPAGE_TITLE "WINWDM"
!define MUI_WELCOMEPAGE_TEXT "Install the WDM software driver with bitmap, filter and cancel-safe queue support.$\r$\n$\r$\nOpen WINWDM Info from the desktop. Use Add/Remove Programs to remove the kit."
!insertmacro MUI_PAGE_WELCOME
; The NDIS layer is offered only in a build made with /DWITH_NDIS, once its
; images are in the build. The approximate WDM choice is built always and
; offered on NT 4.0 only. The page's top text has room for a few lines, so the
; option's full text is its description, shown when it is pointed at. The
; option's texts are drafts for the maintainers (record 0040, 5.2).
!ifdef WITH_NDIS
!define MUI_COMPONENTSPAGE_TEXT_TOP "WDM is always installed. The NDIS layer is optional and is not selected by default. Choose it only if you want hosted network adapters. Report WDM 1.20 (approximate), on Windows NT 4.0, is off by default."
!else
!define MUI_COMPONENTSPAGE_TEXT_TOP "WDM is always installed. Report WDM 1.20 (approximate), on Windows NT 4.0, is off by default: point to it to read what it does."
!endif
!insertmacro MUI_PAGE_COMPONENTS
Page custom TargetPage TargetLeave
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TEXT "Open WINWDM Info from the desktop to check the driver. Windows 95 and 98 need a restart to load the VxD."
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
!define VXD "System\CurrentControlSet\Services\VxD\WDMKIT"
Function .onInit
  StrCpy $Target "6.0"
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/WDM=" $1
  IfErrors done
  StrCmp $1 "1.00" valid
  StrCmp $1 "1.05" valid
  StrCmp $1 "1.10" valid
  StrCmp $1 "1.20" valid
  StrCmp $1 "1.30" valid
  StrCmp $1 "6.0" valid
  MessageBox MB_ICONSTOP|MB_OK "Unknown WDM version. Choose 1.00, 1.05, 1.10, 1.20, 1.30 or 6.0." /SD IDOK
  SetErrorLevel 2
  Abort
  valid:
    StrCpy $Target $1
  done:
  Call Wdm120Option
!ifdef WITH_NDIS
  Call NdisOption
!endif
FunctionEnd

Function TargetPage
  !insertmacro MUI_HEADER_TEXT "WDM version" "Choose the WDM target for this computer."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateLabel} 0 5u 100% 11u "WDM target version"
  Pop $0
  ${NSD_CreateDropList} 0 19u 65% 90u ""
  Pop $TargetBox
  ${NSD_CB_AddString} $TargetBox "1.00"
  ${NSD_CB_AddString} $TargetBox "1.05"
  ${NSD_CB_AddString} $TargetBox "1.10"
  ${NSD_CB_AddString} $TargetBox "1.20"
  ${NSD_CB_AddString} $TargetBox "1.30"
  ${NSD_CB_AddString} $TargetBox "6.0"
  ${NSD_CB_SelectString} $TargetBox $Target
  ${NSD_CreateLabel} 0 44u 100% 32u "The 1.x targets use smaller startup checks. Open WINWDM Info after installation to see the active target."
  Pop $0
  nsDialogs::Show
FunctionEnd

Function TargetLeave
  ${NSD_GetText} $TargetBox $Target
FunctionEnd

!macro TargetDriver dir extension
  ${If} $Target == "1.00"
    File /oname=WINWDM.${extension} "../build/${dir}/W100.${extension}"
  ${ElseIf} $Target == "1.05"
    File /oname=WINWDM.${extension} "../build/${dir}/W105.${extension}"
  ${ElseIf} $Target == "1.10"
    File /oname=WINWDM.${extension} "../build/${dir}/W110.${extension}"
  ${ElseIf} $Target == "1.20"
    File /oname=WINWDM.${extension} "../build/${dir}/W120.${extension}"
  ${ElseIf} $Target == "1.30"
    File /oname=WINWDM.${extension} "../build/${dir}/W130.${extension}"
  ${Else}
    File /oname=WINWDM.${extension} "../build/${dir}/WINWDM.${extension}"
  ${EndIf}
!macroend

Section "WDM software driver and WINWDM Info"
  SectionIn RO
  StrCpy $INSTDIR "$WINDIR\WINWDM"
  ReadRegStr $0 HKLM "${ARP}" "UninstallString"
  StrCmp $0 "" +2
    Abort "An uninstall entry for this kit already exists."
  IfFileExists "$DESKTOP\WINWDM Info.lnk" 0 +2
    Abort "A WINWDM Info desktop shortcut already exists."
  ${DirState} "$INSTDIR" $0
  StrCmp $0 1 0 empty
    MessageBox MB_OK|MB_ICONSTOP "The WINWDM folder is already in use. Remove the installed kit before installing again." /SD IDOK
    Abort
  empty:
  ClearErrors
  SetOutPath "$INSTDIR"
  ClearErrors
  File "../build/NT3/INFO.EXE"
  ${If} ${IsNT}
    !insertmacro TargetDriver NT3 SYS
    File "../build/NT3/NTSVC.EXE"
    IfErrors failed
    ; The WDM driver host and its tools; HOSTCTL installs hosted drivers.
    SetOutPath "$INSTDIR\HOST"
    File "../build/WDMHOST.SYS"
    File "../build/HOSTCTL.EXE"
    File "../build/WDMWAVE.DLL"
    File "../build/WAVETEST.EXE"
    ; The stream class library: HOSTCTL install puts it in System32\Drivers
    ; for a hosted driver that imports it, where none is there.
    File "../build/STREAM.SYS"
    SetOutPath "$INSTDIR"
    IfErrors failed
    ExecWait '"$INSTDIR\NTSVC.EXE" install' $0
    IfErrors failed
    StrCmp $0 0 +2
      Goto failed
  ${Else}
    !insertmacro TargetDriver WIN3 386
    ; The Windows 95 PortCls library, found by WINWDM.386 in its own folder.
    File "../build/WIN95/PORTCLS.SYS"
    IfErrors failed
    ; The stream class library, found by WINWDM.386 in its own folder.
    File "../build/STREAM.SYS"
    IfErrors failed
    ReadRegStr $0 HKLM "${VXD}" "StaticVxD"
    StrCmp $0 "" +2
      Goto failed
    ClearErrors
    WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"
    IfErrors failed
  ${EndIf}
  ClearErrors
  WriteUninstaller "$INSTDIR\UNINST.EXE"
  CreateShortcut "$DESKTOP\WINWDM Info.lnk" "$INSTDIR\INFO.EXE" "" "$INSTDIR\INFO.EXE" 0
  WriteRegStr HKLM "${ARP}" "DisplayName" "WINWDM"
  WriteRegStr HKLM "${ARP}" "UninstallString" '"$INSTDIR\UNINST.EXE"'
  WriteRegStr HKLM "${ARP}" "DisplayIcon" "$INSTDIR\UNINST.EXE,0"
  IfErrors rollback
  Goto finished
  rollback:
    Delete "$DESKTOP\WINWDM Info.lnk"
    DeleteRegKey HKLM "${ARP}"
    ${If} ${IsNT}
      ExecWait '"$INSTDIR\NTSVC.EXE" remove' $0
      StrCmp $0 0 +2
        Abort "The service is still registered. Driver files were retained."
    ${Else}
      DeleteRegValue HKLM "${VXD}" "StaticVxD"
      DeleteRegKey /ifempty HKLM "${VXD}"
    ${EndIf}
  failed:
    Delete "$INSTDIR\UNINST.EXE"
    Delete "$INSTDIR\INFO.EXE"
    Delete "$INSTDIR\WINWDM.386"
    Delete "$INSTDIR\WINWDM.SYS"
    Delete "$INSTDIR\PORTCLS.SYS"
    Delete "$INSTDIR\STREAM.SYS"
    Delete "$INSTDIR\NTSVC.EXE"
    Delete "$INSTDIR\HOST\*.*"
    RMDir "$INSTDIR\HOST"
    RMDir "$INSTDIR"
    Abort "Setup could not install the driver or register the kit."
  finished:
SectionEnd
!ifdef WITH_NDIS
; Off by default (/o). Each file goes where its loader looks (design record
; 0031, section 3.5; question 294). On NT the host WKNDIS.SYS goes to
; System32\Drivers, the one path WDMHOST.SYS loads it from, never over a file
; already there (question 295), and the translators with their OEMSETUP.INF
; to the kit's NDIS folder, for the system's network setup (question 296). On
; Windows 95 the host goes beside WINWDM.386, where WINWDM.386 loads it, and
; the translator with its INF to the kit's NDIS folder, for the new hardware
; wizard. Other systems carry an NDIS 5 of their own. The WPA supplicant
; component (task 6.9) is added under it when that task lands.
Section /o "NDIS layer (optional)" SecNdis
  StrCpy $NdisStarted "1"
  StrCpy $NdisHostWritten ""
  ${If} ${IsNT}
    ${If} ${FileExists} "$SYSDIR\drivers\WKNDIS.SYS"
      MessageBox MB_OK|MB_ICONSTOP "WKNDIS.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed. WDM is installed." /SD IDOK
      Goto ndis_done
    ${EndIf}
  ${ElseIfNot} ${IsWin95}
    MessageBox MB_OK|MB_ICONINFORMATION "This version of Windows has an NDIS 5 of its own. The NDIS layer was not installed. WDM is installed." /SD IDOK
    Goto ndis_done
  ${EndIf}
  ClearErrors
  SetOutPath "$INSTDIR\NDIS"
  IfErrors ndis_failed
  SetOverwrite try
  ; The host is first written whole under a name of this run's in the NDIS
  ; folder, then moved to where its loader looks: a move does not replace a
  ; file that is there, and a copy that fails leaves only that name, which
  ; NdisCleanup deletes.
  ${If} ${IsNT}
    File /oname=OEMSETUP.INF "../ndis/oemsetup.inf"
    File "../build/WKNDIS3.SYS"
    File "../build/WKNDIS31.SYS"
    IfErrors ndis_failed
    File /oname=WKNDIS.TMP "../build/WKNDIS.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKNDIS.TMP" "$SYSDIR\drivers\WKNDIS.SYS"
    IfErrors ndis_failed
    StrCpy $NdisHostWritten "1"
  ${Else}
    File /oname=WKNDIS95.INF "../ndis/wkndis95.inf"
    File "../build/WKNDIS95.SYS"
    IfErrors ndis_failed
    File /oname=WKNDIS.TMP "../build/WKNDIS.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKNDIS.TMP" "$INSTDIR\WKNDIS.SYS"
    IfErrors ndis_failed
    StrCpy $NdisHostWritten "1"
  ${EndIf}
  SetOverwrite lastused
  SetOutPath "$INSTDIR"
  IfErrors ndis_failed
  ${If} ${IsNT}
    MessageBox MB_OK|MB_ICONINFORMATION "To use a hosted network adapter, add it in Control Panel, Network, Adapters: Add, Have Disk, and give the folder $INSTDIR\NDIS." /SD IDOK
  ${Else}
    MessageBox MB_OK|MB_ICONINFORMATION "When Windows finds a WINWDM network adapter, give the folder $INSTDIR\NDIS for its driver." /SD IDOK
  ${EndIf}
  Goto ndis_done
  ndis_failed:
    SetOverwrite lastused
    SetOutPath "$INSTDIR"
    Call NdisCleanup
    MessageBox MB_OK|MB_ICONSTOP "The NDIS layer could not be installed. WDM is installed." /SD IDOK
  ndis_done:
SectionEnd
Function NdisCleanup
  ; Take back only the NDIS files; the WDM component stays as installed. The
  ; host is deleted only where this run wrote it.
  SetOutPath "$INSTDIR"
  ${If} $NdisHostWritten == "1"
    ${If} ${IsNT}
      Delete "$SYSDIR\drivers\WKNDIS.SYS"
    ${Else}
      Delete "$INSTDIR\WKNDIS.SYS"
    ${EndIf}
  ${EndIf}
  StrCpy $NdisHostWritten ""
  Delete "$INSTDIR\NDIS\WKNDIS.TMP"
  Delete "$INSTDIR\NDIS\OEMSETUP.INF"
  Delete "$INSTDIR\NDIS\WKNDIS3.SYS"
  Delete "$INSTDIR\NDIS\WKNDIS31.SYS"
  Delete "$INSTDIR\NDIS\WKNDIS95.INF"
  Delete "$INSTDIR\NDIS\WKNDIS95.SYS"
  RMDir "$INSTDIR\NDIS"
FunctionEnd
Function .onInstFailed
  StrCmp $NdisStarted "1" 0 +2
    Call NdisCleanup
FunctionEnd
Function NdisOption
  ; /NDIS on the command line selects the component, so that an unattended
  ; install (/S) can take it (question 293); without it the component stays
  ; off, as on the components page.
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/NDIS" $1
  ${IfNot} ${Errors}
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
FunctionEnd
!endif

; Draft wording for the maintainers, record 0040 section 5.2 (NT) and record
; 0042 section 3.6 (Windows 95). On Windows 95 the choice is a line of
; SYSTEM.INI and a record of the kit's key, which the uninstaller reads.
Section /o "Report WDM 1.20 (approximate)" SecWdm120
  ${If} ${IsWin95}
    ClearErrors
    WriteINIStr $WINDIR\SYSTEM.INI "WINWDM" "WdmApproximate" "1"
    IfErrors 0 +2
      Abort "The approximate WDM choice could not be saved."
  ${EndIf}
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1
  IfErrors 0 +2
    Abort "The approximate WDM choice could not be saved."
SectionEnd

Function Wdm120Option
  ${If} ${IsWin95}
    StrCpy $Wdm120Text "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On Windows 95 some WDM 1.20 services are approximations: the time conversions take the system time as local time, one processor feature is not tested, and some others are limited. Leave this off unless a driver needs WDM 1.20. You can change it later in SYSTEM.INI, [WINWDM] WdmApproximate."
  ${Else}
    StrCpy $Wdm120Text "Report WDM 1.20 (approximate). Tells drivers that this system offers WDM 1.20, the level of Windows XP. On Windows NT 3.1 to 4.0 some WDM 1.20 services are approximations: reserved address mappings are made only when used and can fail, and some others are limited. Leave this off unless a driver needs WDM 1.20. You can change it later with HOSTCTL wdm120."
  ${EndIf}
  ${IfNot} ${IsWinNT4}
  ${AndIfNot} ${IsWin95}
    SectionSetText ${SecWdm120} ""
    SectionSetFlags ${SecWdm120} 0
  ${EndIf}
FunctionEnd
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecWdm120} $Wdm120Text
!insertmacro MUI_FUNCTION_DESCRIPTION_END
Section "Uninstall"
  ; Info has no editable data. Close its windows so Win9x can release INFO.EXE.
  close_info:
    FindWindow $0 "WINWDM Info" "WINWDM Info"
    StrCmp $0 0 info_closed
    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000
    FindWindow $1 "WINWDM Info" "WINWDM Info"
    StrCmp $1 $0 info_closed close_info
  info_closed:
  ${If} ${IsNT}
    ClearErrors
    ExecWait '"$INSTDIR\NTSVC.EXE" remove' $0
    IfErrors keep
    StrCmp $0 0 +2
      Goto keep
  ${Else}
    DeleteRegValue HKLM "${VXD}" "StaticVxD"
    DeleteRegKey /ifempty HKLM "${VXD}"
  ${EndIf}
  Delete "$DESKTOP\WINWDM Info.lnk"
  ${If} ${IsWin95}
    ; The SYSTEM.INI entry Setup wrote is taken out only when the kit's key
    ; records that it wrote it (record 0042, section 3.6), before the key goes.
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"
    IfErrors wdm120_ini_kept
    StrCmp $0 1 0 wdm120_ini_kept
    DeleteINIStr $WINDIR\SYSTEM.INI "WINWDM" "WdmApproximate"
    wdm120_ini_kept:
  ${EndIf}
  DeleteRegKey HKLM "${ARP}"
  ClearErrors
  Delete "$INSTDIR\INFO.EXE"
  IfErrors 0 info_removed
    Sleep 250
    Delete /REBOOTOK "$INSTDIR\INFO.EXE"
  info_removed:
  Delete /REBOOTOK "$INSTDIR\WINWDM.386"
  Delete /REBOOTOK "$INSTDIR\WINWDM.SYS"
  Delete /REBOOTOK "$INSTDIR\PORTCLS.SYS"
  Delete /REBOOTOK "$INSTDIR\STREAM.SYS"
  Delete /REBOOTOK "$INSTDIR\NTSVC.EXE"
  ${If} ${IsNT}
    ; Unregister the WinMM driver; a running host stays until restart.
    IfFileExists "$INSTDIR\HOST\HOSTCTL.EXE" 0 +2
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wave remove'
  ${EndIf}
  Delete /REBOOTOK "$INSTDIR\HOST\WDMHOST.SYS"
  Delete /REBOOTOK "$INSTDIR\HOST\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\WDMWAVE.DLL"
  Delete /REBOOTOK "$INSTDIR\HOST\WAVETEST.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\STREAM.SYS"
!ifdef WITH_NDIS
  ; The optional NDIS layer, when it was installed. On NT the host in
  ; System32\Drivers is this kit's only when the component's OEMSETUP.INF is
  ; in the kit's NDIS folder: the install never takes one it found there
  ; (question 295). What the system's network setup or new hardware wizard
  ; copied from that folder is the network settings' to remove (question 300).
  ${If} ${IsNT}
    ${If} ${FileExists} "$INSTDIR\NDIS\OEMSETUP.INF"
      Delete /REBOOTOK "$SYSDIR\drivers\WKNDIS.SYS"
    ${EndIf}
  ${EndIf}
  Delete /REBOOTOK "$INSTDIR\WKNDIS.SYS"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKNDIS.TMP"
  Delete /REBOOTOK "$INSTDIR\NDIS\OEMSETUP.INF"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKNDIS3.SYS"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKNDIS31.SYS"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKNDIS95.INF"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKNDIS95.SYS"
  RMDir /REBOOTOK "$INSTDIR\NDIS"
!endif
  RMDir /REBOOTOK "$INSTDIR\HOST"
  Delete /REBOOTOK "$INSTDIR\UNINST.EXE"
  RMDir /REBOOTOK "$INSTDIR"
  Goto done
  keep:
    Abort "The driver could not be stopped. Close WINWDM Info and retry."
  done:
SectionEnd
