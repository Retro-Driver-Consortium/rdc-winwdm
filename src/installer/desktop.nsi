Unicode false
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
Var Target
Var TargetBox
!ifdef WITH_NDIS
!include "Sections.nsh"
Var NdisStarted
Var NdisHostWritten
Var Ndis51Written
Var Ndis51Service
Var Ndis51Installed
Var Ndis51Kept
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
; images are in the build. Without it the installer offers WDM alone.
!ifdef WITH_NDIS
!define MUI_COMPONENTSPAGE_TEXT_TOP "WDM is always installed. The NDIS layer is optional and is not selected by default. Choose it only if you want hosted network adapters."
!insertmacro MUI_PAGE_COMPONENTS
!endif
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
; 0031, section 3.5; question 294). On NT 3.1 to 4.0 the host WKNDIS.SYS goes
; to System32\Drivers, the one path WDMHOST.SYS loads it from, never over a
; file already there (question 295), and the translators with their
; OEMSETUP.INF to the kit's NDIS folder, for the system's network setup
; (question 296). On Windows 95 the host goes beside WINWDM.386, where
; WINWDM.386 loads it, and the translator with its INF to the kit's NDIS
; folder, for the new hardware wizard. On Windows 2000 the NDIS 5.1 loader
; stubs WKN51.SYS and WKN51U.SYS go to System32\Drivers, never over a file
; already there, and a miniport named on the command line is adopted through
; HOSTCTL (record 0044, question 466). Other systems carry an NDIS 5 of their
; own. The WPA supplicant component (task 6.9) is added under it when that
; task lands.
Section /o "NDIS layer (optional)" SecNdis
  StrCpy $NdisStarted "1"
  StrCpy $NdisHostWritten ""
  StrCpy $Ndis51Written ""
  StrCpy $Ndis51Kept ""
  ${If} ${IsWin2000}
    ${If} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKN51U.SYS"
      MessageBox MB_OK|MB_ICONSTOP "WKN51.SYS or WKN51U.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed. WDM is installed." /SD IDOK
      Goto ndis_done
    ${EndIf}
  ${ElseIf} ${IsNT}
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
  ${If} ${IsWin2000}
    File /oname=WKN51.TMP "../build/WKN51.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKN51.TMP" "$SYSDIR\drivers\WKN51.SYS"
    IfErrors ndis_failed
    StrCpy $Ndis51Written "1"
    File /oname=WKN51U.TMP "../build/WKN51U.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKN51U.TMP" "$SYSDIR\drivers\WKN51U.SYS"
    IfErrors ndis_failed
    StrCpy $Ndis51Written "2"
  ${ElseIf} ${IsNT}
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
  ${If} ${IsWin2000}
    WriteRegDWORD HKLM "${ARP}" "Ndis51" 1
    IfErrors ndis_failed
    StrCmp $Ndis51Service "" ndis51_noadopt
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 adopt "$Ndis51Service"' $0
      ${If} $0 == 0
        ClearErrors
        WriteRegStr HKLM "${ARP}" "Ndis51Service" "$Ndis51Service"
        IfErrors 0 ndis51_noadopt
        ; The adoption succeeded but its record could not be written. Undo it,
        ; so the uninstaller is never left a miniport it cannot name, and if
        ; the undo fails too, keep the stubs the miniport now loads from for
        ; the user to release by hand (record 0044, question 466).
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 release "$Ndis51Service"' $1
        IfErrors ndis51_stuck
        StrCmp $1 0 ndis_failed
        ndis51_stuck:
          StrCpy $Ndis51Kept "1"
          Goto ndis_failed
      ${EndIf}
    ndis51_noadopt:
    MessageBox MB_OK|MB_ICONINFORMATION "The NDIS 5.1 loader stubs are installed. For each NDIS 5.1 miniport, after installing it, run $\"$INSTDIR\HOST\HOSTCTL.EXE$\" ndis51 adopt SERVICE, using the miniport's service name." /SD IDOK
  ${ElseIf} ${IsNT}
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
  ${If} $Ndis51Kept == ""
    ${If} $Ndis51Written == "2"
      Delete "$SYSDIR\drivers\WKN51U.SYS"
    ${EndIf}
    ${If} $Ndis51Written == "1"
    ${OrIf} $Ndis51Written == "2"
      Delete "$SYSDIR\drivers\WKN51.SYS"
    ${EndIf}
    DeleteRegValue HKLM "${ARP}" "Ndis51"
  ${EndIf}
  StrCpy $Ndis51Written ""
  ${If} $NdisHostWritten == "1"
    ${If} ${IsNT}
      Delete "$SYSDIR\drivers\WKNDIS.SYS"
    ${Else}
      Delete "$INSTDIR\WKNDIS.SYS"
    ${EndIf}
  ${EndIf}
  StrCpy $NdisHostWritten ""
  Delete "$INSTDIR\NDIS\WKN51.TMP"
  Delete "$INSTDIR\NDIS\WKN51U.TMP"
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
  ; off, as on the components page. /NDIS51=SERVICE also selects it and names
  ; the NDIS 5.1 miniport to adopt on Windows 2000 (record 0044, question 466).
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/NDIS" $1
  ${IfNot} ${Errors}
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
  ClearErrors
  ${GetOptions} $0 "/NDIS51=" $1
  ${IfNot} ${Errors}
    StrCpy $Ndis51Service $1
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
FunctionEnd
!endif
Section "Uninstall"
  ; Info has no editable data. Close its windows so Win9x can release INFO.EXE.
  close_info:
    FindWindow $0 "WINWDM Info" "WINWDM Info"
    StrCmp $0 0 info_closed
    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000
    FindWindow $1 "WINWDM Info" "WINWDM Info"
    StrCmp $1 $0 info_closed close_info
  info_closed:
!ifdef WITH_NDIS
  ${If} ${IsNT}
    ; Release an NDIS 5.1 miniport the install adopted, and find any miniport
    ; still adopted, before the uninstall entry, HOSTCTL.EXE and the
    ; uninstaller are deleted (record 0044, section 3.4; question 466). A
    ; release that fails for a miniport still adopted keeps the kit, so that
    ; its saved ImagePath and HOSTCTL.EXE remain to undo it by hand; a
    ; miniport already released by hand is a success, read from the service's
    ; Parameters having no WkNdis51Image. The stubs are shared by every
    ; adopted miniport, and an adoption made by hand after the install is not
    ; recorded in the entry, so the uninstaller stops here while any adopted
    ; miniport is left, leaving the entry, HOSTCTL.EXE, the uninstaller and
    ; the Ndis51 mark for the user to release the rest and remove the kit
    ; again.
    ReadRegDWORD $Ndis51Installed HKLM "${ARP}" "Ndis51"
    ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"
    StrCmp $0 "" ndis51_check
    IfFileExists "$INSTDIR\HOST\HOSTCTL.EXE" 0 ndis51_check
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 release "$0"' $1
      IfErrors ndis51_keep
      StrCmp $1 0 ndis51_check
      ; HOSTCTL reports a service that is not adopted as a failure (no saved
      ; WkNdis51OriginalImagePath). A release already done by hand leaves no
      ; WkNdis51Image under the service's Parameters; only that absence is a
      ; success, and a service still adopted keeps the kit.
      ClearErrors
      ReadRegStr $2 HKLM "System\CurrentControlSet\Services\$0\Parameters" "WkNdis51Image"
      StrCmp $2 "" ndis51_check
      ndis51_keep:
        MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 miniport $0 could not be released, so the kit and its loader stubs were kept. Release it by hand, then remove the kit again." /SD IDOK
        Abort
    ndis51_check:
      ${If} $Ndis51Installed == 1
        StrCpy $1 0
        ndis51_scan_loop:
          ClearErrors
          EnumRegKey $0 HKLM "System\CurrentControlSet\Services" $1
          IfErrors ndis51_scan_keep
          StrCmp $0 "" ndis51_scan_clear
          ; WkNdis51Image lives under a service's Parameters key (adopt writes
          ; it, release removes it). A service with no Parameters key is free;
          ; a service or Parameters key that cannot be read and a found
          ; WkNdis51Image all stop the scan and keep the kit, so the stubs are
          ; never deleted from under a miniport the scan could not see.
          StrCpy $3 0
          ndis51_scan_params:
            ClearErrors
            EnumRegKey $2 HKLM "System\CurrentControlSet\Services\$0" $3
            IfErrors ndis51_scan_keep
            StrCmp $2 "Parameters" ndis51_scan_values
            StrCmp $2 "" ndis51_scan_next
            IntOp $3 $3 + 1
            Goto ndis51_scan_params
          ndis51_scan_values:
            ; EnumRegKey sets its error flag only when the key cannot be
            ; opened; the end of the subkeys gives an empty name with no
            ; error. WkNdis51Image is read only from a Parameters key proved
            ; readable, so an empty key is free but an unreadable one stops
            ; the scan.
            ClearErrors
            EnumRegKey $2 HKLM "System\CurrentControlSet\Services\$0\Parameters" 0
            IfErrors ndis51_scan_keep
            ClearErrors
            ReadRegStr $2 HKLM "System\CurrentControlSet\Services\$0\Parameters" "WkNdis51Image"
            StrCmp $2 "" ndis51_scan_next
            Goto ndis51_scan_keep
          ndis51_scan_next:
            IntOp $1 $1 + 1
            Goto ndis51_scan_loop
          ndis51_scan_clear:
            Goto ndis51_scan_done
          ndis51_scan_keep:
            MessageBox MB_OK|MB_ICONSTOP "A miniport is still adopted through the NDIS 5.1 loader stubs, so the kit and its stubs were kept. Release each adopted miniport with HOSTCTL ndis51 release SERVICE, then remove the kit again." /SD IDOK
            Abort
          ndis51_scan_done:
      ${EndIf}
  ${EndIf}
!endif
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
    ${If} $Ndis51Installed == 1
      ; The stubs were placed by this kit (the Ndis51 mark), and the scan
      ; above found no adopted miniport left, so they are deleted now (record
      ; 0044, section 3.4).
      Delete /REBOOTOK "$SYSDIR\drivers\WKN51.SYS"
      Delete /REBOOTOK "$SYSDIR\drivers\WKN51U.SYS"
    ${EndIf}
  ${EndIf}
  Delete /REBOOTOK "$INSTDIR\WKNDIS.SYS"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKN51.TMP"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKN51U.TMP"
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
