; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
Unicode false
SetCompressor zlib
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "winmm95.nsh"
!include "setup_levels.nsh"
Var NativeAddon
Var NativeAddonInstalled
Var WdmIniWritten
Var ApproximateIniWritten
Var NdisIniWritten
; Whether this run placed the WDM 1.20 supplement: 1 on Windows 98 or Me, 2 on 2000.
Var Wdm120Placed
; On Windows 2000, how many of WKW120.SYS, WKW120L.SYS, WKW120U.SYS and WKW120A.SYS, in
; that order, this run moved into System32\Drivers.
Var Wdm120Moved
; The uninstaller's reading of the 2000 record and of its count, taken once,
; before anything is removed, and used for every later step.
Var Wdm120Record
Var Wdm120Count
; On Windows 2000, 1 while this run holds the kit's mark for the stubs.
Var Wdm120Held
; How to clear a mark left by a setup, removal, adoption or release that was
; cut off.
!define W120STALE "If none is running, delete the key HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy with the registry editor, then try again."
; Told when setup cannot take its mark away.
!define W120BUSY "Setup could not take away its mark for the WDM 1.20 stubs, the key HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy. Until it is deleted with the registry editor, HOSTCTL wdm120 adopt and release refuse and removing the kit stops."
!include "kit_version.nsh"
Var AdoptLegacyKit
Var InstalledNdis
Var InstalledWpa
Var InstalledWdm120
Var HostMade
Var KitServiceAttempted
!include "Sections.nsh"
!ifdef WITH_NDIS
Var NdisStarted
Var NdisHostWritten
Var NdisCapWritten
!ifdef WITH_WPA
Var WpaFound
Var WpaFolder
!endif
Var Ndis51VxdWritten
Var NdisSupplementReady
Var Ndis51Written
Var Ndis51Installed
Var Ndis51Kept
!endif
Name "WINWDM"
OutFile "../build/DESKTOP/SETUP.EXE"
InstallDir "$WINDIR\WINWDM"
RequestExecutionLevel admin
!define MUI_ICON "../resources/kit.ico"
!define MUI_UNICON "../resources/remove.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "../resources/wizard.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "../resources/wizard.bmp"
!define MUI_WELCOMEPAGE_TITLE "WINWDM"
!define MUI_WELCOMEPAGE_TEXT "Choose support for WDM drivers and network adapters on this computer."
!insertmacro MUI_PAGE_WELCOME
!ifdef WITH_NDIS
!define MUI_COMPONENTSPAGE_TEXT_TOP "The NDIS layer runs newer NDIS 5 network adapter drivers on older Windows. Tick it only if your adapter driver needs it."
!endif
!define MUI_COMPONENTSPAGE_NODESC
!insertmacro MUI_PAGE_COMPONENTS
Page custom TargetPage TargetLeave
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TEXT "If Setup installed components, restart Windows when prompted."
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
; The kit's mark for the WDM 1.20 stubs on Windows 2000 (HOSTCTL wdm120
; mark), outside the kit's key, so that the uninstaller can remove that key
; and the record in it while it still holds the mark.
!define W120MARK "Software\WdmKit\Wdm120Busy"
!define VXD "System\CurrentControlSet\Services\VxD\WDMKIT"
; The WDM 1.20 supplement's static VxD on Windows 98 and Me (design record
; 0039, section 5, step 6).
!define N51VXD "System\CurrentControlSet\Services\VxD\WKN51"
!define W120VXD "System\CurrentControlSet\Services\VxD\WKW120"
!define WPAARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitWpa"
!define NETCLASS "System\CurrentControlSet\Services\Class\Net"
!define HOSTKEY "System\CurrentControlSet\Services\WDMHOST"
; Keep the handle open until the process exits, across the wizard pages.
; NT3 Setup and Uninstall use the same name on NT 4.0.
!macro LockKit
  System::Call 'kernel32::SetLastError(i 0)'
  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-Kit-Setup") i .r0 ?e'
  Pop $1
  ${If} $0 == 0
  ${OrIf} $1 == 183
    ; Draft wording.
    MessageBox MB_OK|MB_ICONSTOP "Another WINWDM Setup or Uninstall is running, or Setup could not lock the kit." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
!macroend

Function un.onInit
  !insertmacro LockKit
  Call un.ReadLevelSystem
FunctionEnd

Function .onInit
  !insertmacro LockKit
  Call DetectLevelSystem
  Call ReadLevelSwitches
  StrCpy $Ndis51Service $NdisAdoptRequested
  StrCpy $Target $DefaultWdm
  StrCpy $NdisLevel $DefaultNdis
  Call ReadMaintenance
  StrCmp $WdmRequested "" +2
    StrCpy $Target $WdmRequested
  StrCmp $NdisRequested "" +2
    StrCpy $NdisLevel $NdisRequested
  ${If} $Approximate == 1
  ${AndIf} $NativeWdm != ""
    Call InvalidLevels
  ${EndIf}
  Call ResolveLevels
  StrCmp $WdmValue "" 0 +2
    Call InvalidLevels
  ${If} $NdisRequested != ""
  ${AndIf} $NdisValue == ""
    Call InvalidLevels
  ${EndIf}
  Call ConfigureLevelComponents
  Call ConfigureMaintenanceComponents
!ifdef WITH_WPA
  Call WpaOption
  Call WpaDetect
!endif
FunctionEnd

!macro TargetDriver dir extension
  ${If} $Target == "1.00"
    File /oname=WINWDM.${extension} "../build/${dir}/W100.${extension}"
  ${ElseIf} $Target == "1.05"
    File /oname=WINWDM.${extension} "../build/${dir}/W105.${extension}"
  ${ElseIf} $Target == "1.10"
    File /oname=WINWDM.${extension} "../build/${dir}/W110.${extension}"
  ${Else}
    File /oname=WINWDM.${extension} "../build/${dir}/W120.${extension}"
  ${EndIf}
!macroend

Section "-WINWDM base"
  ${If} $Maintenance == 1
    ${If} $AdoptLegacyKit == 1
      ClearErrors
      WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"
      IfErrors 0 +2
        Call MaintenanceFailed
    ${EndIf}
    Call RemoveDeselectedComponents
    Goto finished
  ${EndIf}
  Call PlanNativeAddon
  ${If} $NativeWdm != ""
  ${AndIf} $NativeAddon != 1
    Return
  ${EndIf}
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
  ${If} $NativeWdm != ""
    ${If} ${IsWin2000}
      SetOutPath "$INSTDIR\HOST"
      File "../build/HOSTCTL.EXE"
      SetOutPath "$INSTDIR"
      IfErrors failed
    ${EndIf}
  ${ElseIf} ${IsNT}
    File "../build/NT3/INFO.EXE"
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
    ; The host's service, so that a package that needs Services\WDMHOST (as
    ; rdc-usb-windows does) can install over this kit. A service this kit
    ; made is marked in the ARP key, so only it is removed on rollback or
    ; uninstall; a service already there is left as found and not marked.
    ; HostMade says whether this run made it; a mark left by an earlier run
    ; is taken away first, so a retry never takes a found service as its own.
    StrCpy $HostMade "0"
    DeleteRegValue HKLM "${ARP}" "HostService"
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host register' $0
    IfErrors failed
    StrCmp $0 0 host_service_made
    StrCmp $0 1 host_service_kept
      Goto failed
  host_service_made:
    StrCpy $HostMade "1"
    WriteRegStr HKLM "${ARP}" "HostService" "1"
    IfErrors rollback
  host_service_kept:
    ${If} $HostMade == "1"
      WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue
      IfErrors rollback
      ${If} $Approximate == 1
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 1
        IfErrors rollback
      ${EndIf}
    ${ElseIf} $Target != $DefaultWdm
    ${OrIf} $Approximate == 1
      DetailPrint "Kept the WDM reporting settings of the existing WDMHOST service."
    ${EndIf}
    StrCpy $KitServiceAttempted "1"
    ExecWait '"$INSTDIR\NTSVC.EXE" install' $0
    IfErrors rollback
    StrCmp $0 0 +2
      Goto rollback
  ${Else}
    File "../build/NT3/INFO.EXE"
    !insertmacro TargetDriver . 386
    ; The Windows 95 PortCls library, found by WINWDM.386 in its own folder.
    File "../build/WIN95/PORTCLS.SYS"
    IfErrors failed
    ; The stream class library, found by WINWDM.386 in its own folder.
    File "../build/STREAM.SYS"
    IfErrors failed
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      File "../build/WIN95/KS.SYS"
      IfErrors failed
      SetOutPath "$INSTDIR\AUDIO"
      File "../build/WIN95/WDMWAV16.DRV"
      File "../build/WIN95/WDMWAV16.INF"
      SetOutPath "$INSTDIR"
      IfErrors failed
    ${EndIf}
    ReadRegStr $0 HKLM "${VXD}" "StaticVxD"
    StrCmp $0 "" +2
      Goto failed
    ClearErrors
    WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"
    IfErrors failed
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
      ${If} $0 == ""
        ClearErrors
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"
        IfErrors rollback
        StrCpy $WdmIniWritten "1"
        WriteRegDWORD HKLM "${ARP}" "WdmMaxLevelWritten" 1
        IfErrors rollback
      ${Else}
        DetailPrint "Kept the existing SYSTEM.INI setting WdmMaxLevel=$0."
      ${EndIf}
      ${If} $Approximate == 1
        ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
        ${If} $0 == ""
          ClearErrors
          WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "1"
          IfErrors rollback
          StrCpy $ApproximateIniWritten "1"
          WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1
          IfErrors rollback
        ${Else}
          DetailPrint "Kept the existing SYSTEM.INI setting WdmApproximate=$0."
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; The client-exit reading gates legacy registration in ordinary Setup.
      ${GetParameters} $0
      ClearErrors
      ${GetOptions} $0 "/Winmm95Test" $1
      IfErrors winmm95_staged
      Call Winmm95Install
      IfErrors rollback
      winmm95_staged:
    ${EndIf}
  ${EndIf}
  ClearErrors
  WriteUninstaller "$INSTDIR\UNINST.EXE"
  ${If} $NativeWdm == ""
    CreateShortcut "$DESKTOP\WINWDM Info.lnk" "$INSTDIR\INFO.EXE" "" "$INSTDIR\INFO.EXE" 0
  ${EndIf}
  WriteRegStr HKLM "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${ARP}" "DisplayName" "WINWDM"
  WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"
  WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"
  WriteRegStr HKLM "${ARP}" "UninstallString" '"$INSTDIR\UNINST.EXE"'
  WriteRegStr HKLM "${ARP}" "DisplayIcon" "$INSTDIR\UNINST.EXE,0"
  IfErrors rollback
  Goto finished
  rollback:
    ${If} $WdmIniWritten == "1"
      DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
    ${EndIf}
    ${If} $ApproximateIniWritten == "1"
      DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
    ${EndIf}
    Delete "$DESKTOP\WINWDM Info.lnk"
    ${If} ${IsNT}
      ; Remove the host service this run made, whether or not its mark was
      ; written, before the kit's files go. A service that was already there
      ; is left, as is the file beside it.
      StrCmp $HostMade "1" 0 rollback_host_kept
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host unregister' $0
      StrCmp $0 0 rollback_host_kept
        Abort "The host service could not be removed. Driver files were retained."
      rollback_host_kept:
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
    ${AndIf} $Winmm95Made == 1
      Call Winmm95Remove
      IfErrors 0 +2
        Abort
    ${EndIf}
    DeleteRegKey HKLM "${ARP}"
    ${If} $KitServiceAttempted == "1"
      ClearErrors
      ExecWait '"$INSTDIR\NTSVC.EXE" remove' $0
      ${If} ${Errors}
      ${OrIf} $0 != 0
        Abort "The service is still registered. Driver files were retained."
      ${EndIf}
    ${ElseIf} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      DeleteRegValue HKLM "${VXD}" "StaticVxD"
      DeleteRegKey /ifempty HKLM "${VXD}"
    ${EndIf}
  failed:
    Delete "$INSTDIR\UNINST.EXE"
    Delete "$INSTDIR\INFO.EXE"
    Delete "$INSTDIR\WINWDM.386"
    Delete "$INSTDIR\WINWDM.SYS"
    Delete "$INSTDIR\PORTCLS.SYS"
    Delete "$INSTDIR\KS.SYS"
    Delete "$INSTDIR\STREAM.SYS"
    Delete "$INSTDIR\AUDIO\WDMWAV16.INF"
    Delete "$INSTDIR\AUDIO\WDMWAV16.DRV"
    RMDir "$INSTDIR\AUDIO"
    Delete "$INSTDIR\NTSVC.EXE"
    Delete "$INSTDIR\HOST\*.*"
    RMDir "$INSTDIR\HOST"
    RMDir "$INSTDIR"
    SetErrorLevel 2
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
; stubs WKN51.SYS, WKN51U.SYS and WKN51K.SYS go to System32\Drivers without
; replacing an existing file. A miniport named on the command line is adopted through
; HOSTCTL (record 0044, question 466). On 98 Second Edition and Me the
; late static VxD adds the missing native NDIS names (record 0044, 3.3.1).
; The WPA supplicant component (task 6.9) follows it.
Section /o "NDIS layer (optional)" SecNdis
  ${If} $InstalledNdis == 1
    ${If} ${IsWin2000}
      Call ConfigureNdis51Service
      IfErrors 0 +2
        Call MaintenanceFailed
    ${EndIf}
    Goto ndis_done
  ${EndIf}
  StrCpy $NdisStarted "1"
  StrCpy $NdisHostWritten ""
  StrCpy $Ndis51VxdWritten ""
  StrCpy $Ndis51Written ""
  StrCpy $Ndis51Kept ""
  ${If} ${IsWin2000}
    ${If} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKN51U.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKN51K.SYS"
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "WKN51.SYS, WKN51U.SYS or WKN51K.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed." /SD IDOK
      SetErrorLevel 2
      Goto ndis_done
    ${EndIf}
  ${ElseIf} ${IsNT}
    ${If} ${FileExists} "$SYSDIR\drivers\WKNDIS.SYS"
      MessageBox MB_OK|MB_ICONSTOP "WKNDIS.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed." /SD IDOK
      SetErrorLevel 2
      Goto ndis_done
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    Goto ndis51_vxd
  ${ElseIf} $LevelSystem == "WIN98"
    StrCmp $NdisValue "0x500" 0 ndis_unavailable
    StrCpy $0 $NdisStates 1
    StrCmp $0 "O" ndis51_vxd ndis_unavailable
  ${ElseIf} $LevelSystem != "WIN95"
  ${AndIf} $LevelSystem != "WIN95R2"
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONINFORMATION "The NDIS layer was not installed." /SD IDOK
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
    File /oname=WKN51K.TMP "../build/WKN51K.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKN51K.TMP" "$SYSDIR\drivers\WKN51K.SYS"
    IfErrors ndis_failed
    StrCpy $Ndis51Written "3"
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
    ; A kit that placed only WKN51.SYS and WKN51U.SYS sets Ndis51 and no
    ; Ndis51K, so WKN51K.SYS is deleted only when this kit placed it.
    WriteRegDWORD HKLM "${ARP}" "Ndis51K" 1
    IfErrors ndis_failed
    Call ConfigureNdis51Service
    IfErrors ndis_failed
    MessageBox MB_OK|MB_ICONINFORMATION "The NDIS 5.1 loader stubs are installed. For each NDIS 5.1 miniport, after installing it, run $\"$INSTDIR\HOST\HOSTCTL.EXE$\" ndis51 adopt SERVICE, using the miniport's service name. Reporting defaults to 5.0. Run ndis51 version SERVICE 1 with HOSTCTL to enable the 5.1 answer and restart." /SD IDOK
  ${ElseIf} ${IsNT}
    MessageBox MB_OK|MB_ICONINFORMATION "To use a hosted network adapter, add it in Control Panel, Network, Adapters: Add, Have Disk, and give the folder $INSTDIR\NDIS." /SD IDOK
  ${Else}
    MessageBox MB_OK|MB_ICONINFORMATION "When Windows finds a WINWDM network adapter, give the folder $INSTDIR\NDIS for its driver." /SD IDOK
  ${EndIf}
  ${If} $Maintenance == 1
    Goto ndis_installed
  ${EndIf}
  ${If} ${IsWinNT4}
    ${If} $HostMade == "1"
      ClearErrors
      WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue
      IfErrors ndis_failed
      StrCpy $NdisCapWritten "1"
    ${Else}
      ; An existing service owns its settings independently of this kit.
      DetailPrint "Kept the NDIS reporting settings of the existing WDMHOST service."
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    ${If} $0 == ""
      ClearErrors
      WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"
      IfErrors ndis_failed
      StrCpy $NdisIniWritten "1"
      WriteRegDWORD HKLM "${ARP}" "NdisMaxLevelWritten" 1
      IfErrors ndis_failed
    ${Else}
      DetailPrint "Kept the existing SYSTEM.INI setting NdisMaxLevel=$0."
    ${EndIf}
  ${EndIf}
  Goto ndis_installed
  ndis51_vxd:
    ClearErrors
    ReadRegDWORD $1 HKLM "${ARP}" "Ndis51Vxd"
    IfErrors 0 +2
      StrCpy $1 0
    ClearErrors
    ReadRegStr $0 HKLM "${N51VXD}" "StaticVxD"
    StrCmp $0 "$SYSDIR\WKN51\WKN51.VXD" ndis51_registered
    StrCmp $0 "" 0 ndis_unavailable
    IfErrors 0 ndis_unavailable
    ; An owned folder without a registration can contain an interrupted copy.
    StrCmp $1 1 ndis51_copy
    IfFileExists "$SYSDIR\WKN51\." ndis_unavailable
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Ndis51Vxd" 1
    IfErrors ndis_unavailable
    StrCpy $Ndis51VxdWritten "1"
  ndis51_copy:
    ClearErrors
    SetOutPath "$SYSDIR\WKN51"
    IfErrors ndis_failed
    SetOverwrite try
    File "../build/N51/WKN51.VXD"
    IfErrors ndis_failed
    ${If} $LevelSystem == "WIN98"
      File "../build/N51/WKN50F.SYS"
      IfErrors ndis_failed
    ${Else}
      File "../build/N51/WKN51L.SYS"
      IfErrors ndis_failed
      File "../build/N51/WKN51M.SYS"
      IfErrors ndis_failed
      File "../build/N51/WKN51R.SYS"
      IfErrors ndis_failed
      File "../build/HOSTCTL.EXE"
      IfErrors ndis_failed
    ${EndIf}
    File "../build/N51/detect/WKD*.SYS"
    IfErrors ndis_failed
    WriteRegStr HKLM "${N51VXD}" "StaticVxD" "$SYSDIR\WKN51\WKN51.VXD"
    IfErrors ndis_failed
    WriteRegDWORD HKLM "${N51VXD}" "FullLookupProbe" 0
    WriteRegDWORD HKLM "${N51VXD}" "LoaderTrace" 0
    WriteRegDWORD HKLM "${N51VXD}" "FullLookupApply" 0
    ClearErrors
    SetOverwrite lastused
    SetOutPath "$INSTDIR"
    SetRebootFlag true
    Goto ndis51_vxd_ready
  ndis51_registered:
    StrCmp $1 1 ndis51_vxd_ready ndis_unavailable
  ndis51_vxd_ready:
    ${If} $LevelSystem == "WIN98"
      StrCpy $NdisSupplementReady 1
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONINFORMATION "The Windows 98 First Edition NDIS supplement is installed in $SYSDIR\WKN51. See the NDIS guide for supported miniport imports." /SD IDOK
    ${Else}
      MessageBox MB_OK|MB_ICONINFORMATION "The shared NDIS supplement and the per-driver loader stub are installed in $SYSDIR\WKN51. For per-driver adoption and version reporting, follow the Windows 98 Second Edition and Me instructions in the NDIS guide." /SD IDOK
    ${EndIf}
    Goto ndis_installed
  ndis_failed:
    SetOverwrite lastused
    SetOutPath "$INSTDIR"
    Call NdisCleanup
  ndis_unavailable:
    SetErrorLevel 2
    MessageBox MB_OK|MB_ICONSTOP "The NDIS layer could not be installed." /SD IDOK
    Goto ndis_done
  ndis_installed:
    StrCpy $NativeAddonInstalled 1
  ndis_done:
    StrCmp $Maintenance 1 0 +2
      StrCpy $NdisStarted ""
SectionEnd

Function ConfigureNdis51Service
  ClearErrors
  StrCmp $Ndis51Service "" done
  StrCpy $Ndis51Tool "$INSTDIR\HOST\HOSTCTL.EXE"
  ; HOSTCTL version requires a routed image. A service already adopted
  ; through HOSTCTL can be configured without claiming its adoption.
  ReadRegStr $0 HKLM "System\CurrentControlSet\Services\$Ndis51Service\Parameters" "WkNdis51Image"
  ClearErrors
  ${If} $0 != ""
    ${If} $NdisRouteOffered == 1
    ${AndIf} $NdisRequested != ""
      Call WriteRoutedNdisVersion
    ${EndIf}
    Return
  ${EndIf}
  StrCmp $NdisAdoptRequested $Ndis51Service 0 done
  ; The installed uninstaller can release only one recorded service.
  ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"
  StrCmp $0 "" adopt
  StrCmp $0 $Ndis51Service adopt
  ; Draft wording.
  MessageBox MB_OK|MB_ICONSTOP "Setup already recorded NDIS 5.1 service $0. To have Setup adopt $Ndis51Service, remove the WINWDM kit first." /SD IDOK
  Goto failed

  adopt:
  ClearErrors
  ExecWait '"$Ndis51Tool" ndis51 adopt "$Ndis51Service"' $0
  IfErrors failed
  StrCmp $0 0 0 failed
  ${If} $NdisRouteOffered == 1
  ${AndIf} $NdisRequested != ""
    Call WriteRoutedNdisVersion
    IfErrors undo
  ${EndIf}
  WriteRegStr HKLM "${ARP}" "Ndis51Service" "$Ndis51Service"
  IfErrors undo
  Return

  undo:
    ; Keep newly placed stubs if HOSTCTL cannot undo the adoption.
    ClearErrors
    ExecWait '"$Ndis51Tool" ndis51 release "$Ndis51Service"' $0
    IfErrors keep
    StrCmp $0 0 failed
  keep:
    StrCpy $Ndis51Kept "1"
  failed:
    SetErrors
  done:
FunctionEnd

!ifdef WITH_WPA
; Selected by the levels page or by unattended component planning.
Section /o "-WPA supplicant" SecWpa
  StrCmp $InstalledWpa 1 wpa_done
  ; NDIS failure already reports its cause; do not report a WPA failure too.
  ; First Edition requires an existing supplement or a successful SecNdis run.
  ${If} $LevelSystem == "WIN98"
    StrCmp $InstalledNdis 1 wpa_ready
    StrCmp $NdisSupplementReady 1 wpa_ready
  ${ElseIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
  ${OrIf} ${IsWin2000}
    Goto wpa_ready
  ${ElseIf} ${IsNT}
    IfFileExists "$INSTDIR\NDIS\OEMSETUP.INF" wpa_ready
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    IfFileExists "$INSTDIR\NDIS\WKNDIS95.INF" wpa_ready
  ${EndIf}
  DetailPrint "WPA setup skipped because the NDIS layer is not installed."
  Goto wpa_done
  wpa_ready:
  ClearErrors
  SetOutPath "$INSTDIR\WPA"
  File "../build/DESKTOP/WPA/SETUP.EXE"
  IfErrors wpa_failed
  ExecWait '"$INSTDIR\WPA\SETUP.EXE" /S' $0
  IfErrors wpa_failed
  StrCmp $0 0 wpa_installed
  wpa_failed:
    SetOutPath "$INSTDIR"
    Delete /REBOOTOK "$INSTDIR\WPA\SETUP.EXE"
    RMDir /REBOOTOK "$INSTDIR\WPA"
    MessageBox MB_OK|MB_ICONSTOP \
      "WPA setup failed. WDM and the installed NDIS layer were kept." /SD IDOK
    SetErrorLevel 2
    Goto wpa_done
  wpa_installed:
    StrCpy $NativeAddonInstalled 1
  wpa_done:
  SetOutPath "$INSTDIR"
SectionEnd

Function .onSelChange
  StrCmp $Maintenance 1 enforce_dependency
  StrCmp $LevelSystem "WIN98" enforce_dependency
  ${If} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
  ${OrIf} ${IsWin2000}
    Goto keep
  ${EndIf}
  enforce_dependency:
  ${If} $NativeWdm != ""
  ${AndIf} $LevelSystem != "WIN98"
    Return
  ${EndIf}
  ${If} $InstalledWpa == 1
  ${AndIf} $InstalledNdis != 1
  ${AndIf} $NativeWdm != ""
    Return
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecNdis}
    !insertmacro UnselectSection ${SecWpa}
    StrCpy $WpaPageChoice ""
    StrCpy $WpaNdisReset 1
  ${EndIf}
  keep:
FunctionEnd

Function WpaOption
  StrCmp $Maintenance 1 done
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/WPA" $1
  IfErrors done
  ${IfNot} ${SectionIsSelected} ${SecNdis}
    StrCmp $LevelSystem "WIN98" needs_ndis
    ${If} $NativeWdm != ""
      Goto select
    ${EndIf}
    ReadRegStr $2 HKLM "${ARP}" "InstallLocation"
    StrCmp $2 "" 0 +2
      StrCpy $2 "$WINDIR\WINWDM"
    ${If} ${IsNT}
      IfFileExists "$2\NDIS\OEMSETUP.INF" select
    ${ElseIf} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      IfFileExists "$2\NDIS\WKNDIS95.INF" select
    ${EndIf}
  needs_ndis:
    MessageBox MB_OK|MB_ICONSTOP \
      "/WPA needs /NDIS or an installed NDIS layer. Nothing was installed." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
  select:
    !insertmacro SelectSection ${SecWpa}
  done:
FunctionEnd

; Each probe is a separate file: OIDs in different images cannot combine.
Function WpaProbe
  Push $0
  Push $1
  ClearErrors
  ExecWait '"$PLUGINSDIR\WPADET.EXE" "$WpaFolder"' $0
  ${IfNot} ${Errors}
    ${If} $0 == 0
      StrCpy $WpaFound 1
    ${EndIf}
  ${EndIf}
  Pop $1
  Pop $0
FunctionEnd

; Windows 95 network class keys name their driver in values such as
; DriverName and DeviceVxDs, sometimes under Ndi. Inspect string values
; cheaply, splitting file lists, without opening or loading a driver.
Function WpaClassValues
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $0 0
  values:
    ClearErrors
    EnumRegValue $1 HKLM "$6" $0
    IfErrors done
    IntOp $0 $0 + 1
    ReadRegStr $2 HKLM "$6" "$1"
    StrCpy $3 ""
    StrCpy $4 0
  chars:
    StrCpy $5 $2 1 $4
    IntOp $4 $4 + 1
    StrCmp $5 "" token
    StrCmp $5 "," token
    StrCmp $5 ";" token
    StrCmp $5 '"' token
    StrCmp $5 " " token
    StrCpy $3 "$3$5"
    Goto chars
  token:
    StrCpy $1 $3 4 -4
    StrCmp $1 ".sys" 0 next
    ${GetFileName} "$3" $1
    StrCpy $WpaFolder "$SYSDIR\drivers\$1"
    Call WpaProbe
    StrCpy $WpaFolder "$SYSDIR\$1"
    Call WpaProbe
  next:
    StrCpy $3 ""
    StrCmp $5 "" values chars
  done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

Function WpaDetect
  StrCpy $WpaFound 0
  InitPluginsDir
  SetOutPath "$PLUGINSDIR"
  File "../build/WPADET.EXE"
  StrCpy $0 0
  registry:
    ${If} ${IsNT}
      EnumRegKey $1 HKLM "SYSTEM\CurrentControlSet\Services" $0
      StrCmp $1 "" kit
      IntOp $0 $0 + 1
      ReadRegStr $2 HKLM "SYSTEM\CurrentControlSet\Services\$1" "Group"
      StrCmp $2 "NDIS" 0 registry
      ReadRegStr $2 HKLM "SYSTEM\CurrentControlSet\Services\$1" "ImagePath"
      ; A missing ImagePath means the service name with the .SYS suffix.
      StrCmp $2 "" 0 +2
        StrCpy $2 "$1.sys"
      StrCpy $3 $2 1
      StrCmp $3 '"' 0 +2
        StrCpy $2 $2 -1 1
      ${GetFileName} "$2" $1
      StrCpy $2 $1 4 -4
      StrCmp $2 ".sys" 0 registry
      StrCpy $WpaFolder "$SYSDIR\drivers\$1"
      Call WpaProbe
    ${ElseIf} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      EnumRegKey $1 HKLM "System\CurrentControlSet\Services\Class\Net" $0
      StrCmp $1 "" kit
      IntOp $0 $0 + 1
      StrCpy $6 "System\CurrentControlSet\Services\Class\Net\$1"
      Call WpaClassValues
      StrCpy $6 "$6\Ndi"
      Call WpaClassValues
    ${Else}
      Goto kit
    ${EndIf}
    Goto registry
  kit:
    ReadRegStr $2 HKLM "${ARP}" "InstallLocation"
    StrCmp $2 "" 0 +2
      StrCpy $2 "$WINDIR\WINWDM"
    FindFirst $0 $1 "$2\NDIS\*.*"
  files:
    StrCmp $1 "" finished
    StrCmp $1 "WKWPA.EXE" next_file
    StrCmp $1 "WKWPASVC.EXE" next_file
    StrCpy $WpaFolder "$2\NDIS\$1"
    Call WpaProbe
  next_file:
    FindNext $0 $1
    Goto files
  finished:
    FindClose $0
FunctionEnd
!endif

Function NdisCleanup
  ${If} $NdisCapWritten == "1"
    DeleteRegValue HKLM "${HOSTKEY}" "NdisMaxLevel"
    StrCpy $NdisCapWritten ""
  ${EndIf}
  ${If} $NdisIniWritten == "1"
    DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"
    StrCpy $NdisIniWritten ""
  ${EndIf}
  ; Take back only the NDIS files; the WDM component stays as installed. The
  ; host is deleted only where this run wrote it.
  SetOutPath "$INSTDIR"
!ifdef WITH_WPA
  StrCmp $Maintenance 1 wpa_preserved
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" 0 wpa_removed
    ClearErrors
    ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S _?=$INSTDIR\WPA' $0
    IfErrors wpa_keep
    StrCmp $0 0 wpa_removed
    wpa_keep:
      Abort "The supplicant could not be removed. NDIS files were retained."
  wpa_removed:
  Delete "$INSTDIR\WPA\UNINST.EXE"
  Delete "$INSTDIR\WPA\SETUP.EXE"
  RMDir "$INSTDIR\WPA"
  wpa_preserved:
!endif
  ${If} $Ndis51VxdWritten == "1"
    ClearErrors
    ReadRegStr $0 HKLM "${N51VXD}" "StaticVxD"
    StrCmp $0 "$SYSDIR\WKN51\WKN51.VXD" ndis51_clean_registration
    StrCmp $0 "" 0 ndis51_clean_done
    IfErrors ndis51_clean_files ndis51_clean_done
    ndis51_clean_registration:
    ClearErrors
    DeleteRegValue HKLM "${N51VXD}" "StaticVxD"
    IfErrors ndis51_clean_done
    DeleteRegValue HKLM "${N51VXD}" "FullLookupProbe"
    DeleteRegValue HKLM "${N51VXD}" "LoaderTrace"
    DeleteRegValue HKLM "${N51VXD}" "EarlyPublish"
    DeleteRegValue HKLM "${N51VXD}" "FullLookupApply"
    DeleteRegKey /ifempty HKLM "${N51VXD}"
    ndis51_clean_files:
    Delete "$SYSDIR\WKN51\WKN51.VXD"
    Delete "$SYSDIR\WKN51\WKN50F.SYS"
    Delete "$SYSDIR\WKN51\WKN51L.SYS"
    Delete "$SYSDIR\WKN51\WKN51M.SYS"
    Delete "$SYSDIR\WKN51\WKN51R.SYS"
    Delete "$SYSDIR\WKN51\HOSTCTL.EXE"
    Delete "$SYSDIR\WKN51\WKD*.SYS"
    RMDir "$SYSDIR\WKN51"
    IfFileExists "$SYSDIR\WKN51\." ndis51_clean_done
    DeleteRegValue HKLM "${ARP}" "Ndis51Vxd"
    StrCpy $Ndis51VxdWritten ""
    ndis51_clean_done:
  ${EndIf}
  ${If} $Ndis51Kept == ""
    ${If} $Ndis51Written >= 3
      Delete "$SYSDIR\drivers\WKN51K.SYS"
    ${EndIf}
    ${If} $Ndis51Written >= 2
      Delete "$SYSDIR\drivers\WKN51U.SYS"
    ${EndIf}
    ${If} $Ndis51Written >= 1
      Delete "$SYSDIR\drivers\WKN51.SYS"
      IfFileExists "$SYSDIR\drivers\WKN51.SYS" ndis51_clean_kept
    ${EndIf}
    ${If} $Ndis51Written >= 2
      IfFileExists "$SYSDIR\drivers\WKN51U.SYS" ndis51_clean_kept
    ${EndIf}
    ${If} $Ndis51Written >= 3
      IfFileExists "$SYSDIR\drivers\WKN51K.SYS" ndis51_clean_kept
    ${EndIf}
    DeleteRegValue HKLM "${ARP}" "Ndis51"
    DeleteRegValue HKLM "${ARP}" "Ndis51K"
    Goto ndis51_clean_stubs_done
    ndis51_clean_kept:
    StrCpy $Ndis51Kept "1"
    ndis51_clean_stubs_done:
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
  Delete "$INSTDIR\NDIS\WKN51K.TMP"
  Delete "$INSTDIR\NDIS\WKNDIS.TMP"
  Delete "$INSTDIR\NDIS\OEMSETUP.INF"
  Delete "$INSTDIR\NDIS\WKNDIS3.SYS"
  Delete "$INSTDIR\NDIS\WKNDIS31.SYS"
  Delete "$INSTDIR\NDIS\WKNDIS95.INF"
  Delete "$INSTDIR\NDIS\WKNDIS95.SYS"
  RMDir "$INSTDIR\NDIS"
FunctionEnd

!endif

; On Windows 98 and Me this section installs the WDM 1.20 supplement beside
; the system's own WDM (record 0039, section 5, step 6). The loader and detector
; images go under System\WKW120, and WKW120.VXD has its own static VxD
; key; the kit's key records that this kit placed them (Wdm120Supplement),
; written before any file, so that the uninstaller and a failed run take
; back only what the kit placed. A supplement already there is left as
; found and the option is not set. On Windows 2000 the choice places the
; supplement and the loader stubs WKW120L.SYS, WKW120U.SYS and WKW120A.SYS in
; System32\Drivers (design record 0039, section 3.2), never over a file
; already there, each first written whole under a name of this run's in the
; kit's folder and then moved, under the same record; a driver is adopted
; afterwards with HOSTCTL wdm120 adopt SERVICE.
Section /o "Report WDM 1.20 (approximate)" SecWdm120
  ${If} $InstalledWdm120 != 0
  ${AndIf} $InstalledWdm120 != ""
    Return
  ${EndIf}
  StrCpy $Wdm120Placed ""
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
    StrCmp $0 "" 0 w120_found
    IfFileExists "$SYSDIR\WKW120\*.*" w120_found
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1
    IfErrors w120_failed
    StrCpy $Wdm120Placed "1"
    SetOutPath "$SYSDIR\WKW120"
    IfErrors w120_failed
    File "../build/WKW120.VXD"
    File "../build/W120/WKW120.SYS"
    File "../build/W120/WKW1209.SYS"
    File "../build/detect/WKD*.SYS"
    IfErrors w120_failed
    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
    IfErrors w120_failed
    SetOutPath "$INSTDIR"
    Goto w120_placed
    w120_found:
      SetErrorLevel 2
      MessageBox MB_OK|MB_ICONSTOP "A WDM 1.20 supplement is already installed (System\WKW120, or the WKW120 VxD key). It was left as found, and Report WDM 1.20 was not set." /SD IDOK
      Return
    w120_failed:
      SetErrorLevel 2
      SetOutPath "$INSTDIR"
      Call Wdm120Cleanup
      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 supplement could not be installed, and Report WDM 1.20 was not set." /SD IDOK
      Return
    w120_placed:
  ${ElseIf} ${IsWin2000}
    ; Setup holds the kit's mark for the stubs (HOSTCTL wdm120 mark, exit 0
    ; when this run made it) from before the first file until it ends or
    ; its cleanup has run, so that no adoption is made through stubs a
    ; failed setup then takes back.
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $0
    IfErrors w2k_unmarked
    StrCmp $0 0 w2k_marked
    w2k_unmarked:
      SetErrorLevel 2
      MessageBox MB_OK|MB_ICONSTOP "A removal of the kit or an adoption through HOSTCTL wdm120 is under way, or the kit could not mark the WDM 1.20 stubs, so they were not installed and Report WDM 1.20 was not set. ${W120STALE}" /SD IDOK
      Return
    w2k_marked:
    StrCpy $Wdm120Held "1"
    ; The four files looked for under the mark, so that another setup
    ; cannot place them between the look and this run's record.
    ${If} ${FileExists} "$SYSDIR\drivers\WKW120.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKW120L.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKW120U.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKW120A.SYS"
      ClearErrors
      DeleteRegKey HKLM "${W120MARK}"
      StrCpy $Wdm120Held ""
      IfErrors 0 +2
        MessageBox MB_OK|MB_ICONEXCLAMATION "${W120BUSY}" /SD IDOK
      SetErrorLevel 2
      MessageBox MB_OK|MB_ICONSTOP "WKW120.SYS, WKW120L.SYS, WKW120U.SYS or WKW120A.SYS is already in the system's DRIVERS folder. It was left as found, and Report WDM 1.20 was not set." /SD IDOK
      Return
    ${EndIf}
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 2
    IfErrors w2k_failed
    StrCpy $Wdm120Placed "2"
    StrCpy $Wdm120Moved "0"
    ; The count is claimed in the record before each move, so that the
    ; record never names fewer files than the kit may have placed.
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 0
    IfErrors w2k_failed
    SetOutPath "$INSTDIR"
    File /oname=WKW120.TMP "../build/W120/WKW120.SYS"
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 1
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120.TMP" "$SYSDIR\drivers\WKW120.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "1"
    File /oname=WKW120L.TMP "../build/W120/WKW120L.SYS"
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 2
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120L.TMP" "$SYSDIR\drivers\WKW120L.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "2"
    File /oname=WKW120U.TMP "../build/W120/WKW120U.SYS"
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 3
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120U.TMP" "$SYSDIR\drivers\WKW120U.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "3"
    File /oname=WKW120A.TMP "../build/W120/WKW120A.SYS"
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 4
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120A.TMP" "$SYSDIR\drivers\WKW120A.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "4"
    Goto w2k_placed
    w2k_failed:
      SetErrorLevel 2
      Call Wdm120Cleanup
      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 supplement could not be installed, and Report WDM 1.20 was not set." /SD IDOK
      Return
    w2k_placed:
  ${EndIf}
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1
  ${If} ${Errors}
    SetErrorLevel 2
    Call Wdm120Cleanup
    MessageBox MB_OK|MB_ICONSTOP "The approximate WDM choice could not be saved." /SD IDOK
    Return
  ${EndIf}
  StrCpy $NativeAddonInstalled 1
  ; Nothing of the option's left to fail: the mark goes, and only then is
  ; the user told to adopt.
  StrCmp $Wdm120Held "1" 0 w120_done
    ClearErrors
    DeleteRegKey HKLM "${W120MARK}"
    StrCpy $Wdm120Held ""
    IfErrors 0 +2
      MessageBox MB_OK|MB_ICONEXCLAMATION "${W120BUSY}" /SD IDOK
    MessageBox MB_OK|MB_ICONINFORMATION "The WDM 1.20 supplement and its loader stubs are installed. For each driver that needs WDM 1.20, after installing it, run $\"$INSTDIR\HOST\HOSTCTL.EXE$\" wdm120 adopt SERVICE, using the driver's service name." /SD IDOK
  w120_done:
SectionEnd

Section "-Native add-on result"
  ${If} $Maintenance == 1
    Call SaveMaintenanceLevels
  ${Else}
    Call FinishNativeAddon
  ${EndIf}
SectionEnd

; Native defaults copied no base driver. Remove the registration when every
; selected add-on failed, unless a partial install still needs the uninstaller.
Function FinishNativeAddon
  ${If} $NativeWdm == ""
  ${OrIf} $NativeAddon != 1
  ${OrIf} $NativeAddonInstalled == 1
  ${OrIf} $Wdm120Placed != ""
    Return
  ${EndIf}
!ifdef WITH_NDIS
  ${If} $Ndis51Kept != ""
  ${OrIf} $Ndis51VxdWritten != ""
    Return
  ${EndIf}
!ifdef WITH_WPA
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" done
!endif
  ; Section cleanup already ran. Abort must not run it again against a
  ; directory that is about to be deleted.
  StrCpy $NdisStarted ""
!endif
  SetErrorLevel 2
  ClearErrors
  DeleteRegKey HKLM "${ARP}"
  IfErrors 0 +2
    Abort "Could not remove the Add/Remove Programs entry. Run Uninstall to retry."
  SetOutPath "$WINDIR"
  Delete /REBOOTOK "$INSTDIR\UNINST.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\HOSTCTL.EXE"
  RMDir /REBOOTOK "$INSTDIR\HOST"
  RMDir /REBOOTOK "$INSTDIR"
  Abort
!ifdef WITH_WPA
  done:
!endif
FunctionEnd

; Take back the supplement this run placed: on Windows 98 or Me the VxD's
; key, the files and the folder, on Windows 2000 the files this run moved
; into System32\Drivers alone; then the kit's record of them, kept while
; anything the run placed is still there, so that the uninstaller can take
; it back later.
Function Wdm120Cleanup
  StrCmp $Wdm120Placed "2" 0 w120_clean_9x
  Delete "$INSTDIR\WKW120.TMP"
  Delete "$INSTDIR\WKW120L.TMP"
  Delete "$INSTDIR\WKW120U.TMP"
  Delete "$INSTDIR\WKW120A.TMP"
  IntCmp $Wdm120Moved 4 0 +2 0
    Delete "$SYSDIR\drivers\WKW120A.SYS"
  IntCmp $Wdm120Moved 3 0 +2 0
    Delete "$SYSDIR\drivers\WKW120U.SYS"
  IntCmp $Wdm120Moved 2 0 +2 0
    Delete "$SYSDIR\drivers\WKW120L.SYS"
  IntCmp $Wdm120Moved 1 0 +2 0
    Delete "$SYSDIR\drivers\WKW120.SYS"
  IntCmp $Wdm120Moved 4 0 +2 0
    IfFileExists "$SYSDIR\drivers\WKW120A.SYS" w120_clean_kept
  IntCmp $Wdm120Moved 3 0 +2 0
    IfFileExists "$SYSDIR\drivers\WKW120U.SYS" w120_clean_kept
  IntCmp $Wdm120Moved 2 0 +2 0
    IfFileExists "$SYSDIR\drivers\WKW120L.SYS" w120_clean_kept
  IntCmp $Wdm120Moved 1 0 +2 0
    IfFileExists "$SYSDIR\drivers\WKW120.SYS" w120_clean_kept
  Goto w120_clean_record
  w120_clean_9x:
  StrCmp $Wdm120Placed "1" 0 w120_clean_done
  DeleteRegValue HKLM "${W120VXD}" "StaticVxD"
  DeleteRegKey /ifempty HKLM "${W120VXD}"
  Delete "$SYSDIR\WKW120\WKW120.VXD"
  Delete "$SYSDIR\WKW120\WKW120.SYS"
  Delete "$SYSDIR\WKW120\WKW1209.SYS"
  Delete "$SYSDIR\WKW120\WKD*.SYS"
  RMDir "$SYSDIR\WKW120"
  IfFileExists "$SYSDIR\WKW120\*.*" w120_clean_kept
  w120_clean_record:
  ; The record's value first, checked alone, then its count: a record that
  ; cannot be removed stays whole, its count with it, and removing the kit
  ; reads it and finds the files gone; a count left without the record names
  ; nothing (HOSTCTL wdm120 placed answers no record).
  ClearErrors
  DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"
  IfErrors w120_clean_record_kept
  DeleteRegValue HKLM "${ARP}" "Wdm120Moved"
  StrCpy $Wdm120Placed ""
  Goto w120_clean_done
  w120_clean_record_kept:
    MessageBox MB_OK|MB_ICONEXCLAMATION "The kit's record of the WDM 1.20 supplement could not be removed. It is kept whole, and removing the kit takes it away." /SD IDOK
    Goto w120_clean_done
  w120_clean_kept:
    ; The record kept names the files the run still owns: the count is set
    ; to the files actually moved, the claim of a move that failed taken
    ; back. If that write fails too, the record may claim one more file than
    ; was moved, never fewer, and the files are named for the user.
    StrCmp $Wdm120Placed "2" 0 w120_clean_kept_note
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" $Wdm120Moved
    IfErrors 0 w120_clean_kept_note
      MessageBox MB_OK|MB_ICONEXCLAMATION "Some files of the WDM 1.20 supplement could not be removed, and the kit's record of them could not be brought up to date. Remove WKW120.SYS, WKW120L.SYS, WKW120U.SYS and WKW120A.SYS from the system's DRIVERS folder by hand if this setup placed them." /SD IDOK
      Goto w120_clean_done
    w120_clean_kept_note:
    MessageBox MB_OK|MB_ICONEXCLAMATION "Some files of the WDM 1.20 supplement could not be removed. The kit's record of them is kept, so that removing the kit takes them back." /SD IDOK
  w120_clean_done:
  ; The mark setup took before its first file, given back once the files
  ; are taken back.
  StrCmp $Wdm120Held "1" 0 w120_clean_end
    ClearErrors
    DeleteRegKey HKLM "${W120MARK}"
    StrCpy $Wdm120Held ""
    IfErrors 0 w120_clean_end
      MessageBox MB_OK|MB_ICONEXCLAMATION "${W120BUSY}" /SD IDOK
  w120_clean_end:
FunctionEnd
; A stopped uninstall gives back the kit's mark it took, never another's.
Function un.onUninstFailed
  StrCmp $Wdm120Held "1" 0 +2
    DeleteRegKey HKLM "${W120MARK}"
FunctionEnd
; A failed install takes back the NDIS files of the run, when the NDIS
; component is built, and the supplement of the run, in every build.
Function .onInstFailed
!ifdef WITH_NDIS
  StrCmp $NdisStarted "1" 0 +2
    Call NdisCleanup
!endif
  Call Wdm120Cleanup
FunctionEnd


; These messages are draft wording for the maintainers.
Function MaintenanceFailed
  MessageBox MB_OK|MB_ICONSTOP "Setup could not complete the component change. Check Network Setup and close any programs using the component before trying again." /SD IDOK
  SetErrorLevel 2
  Abort
FunctionEnd

!macro ReadInstalledLevel kind index version number label
  ${If} $0 = ${number}
    StrCpy $Current${kind} "${version}"
  ${EndIf}
!macroend

; An empty ReadRegStr can also mean a different registry type or a failed
; read. Only ERROR_FILE_NOT_FOUND from the value query admits a legacy kit.
Function ReadInstallRecordState
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 0x20019, *i .r3) i .r2'
  ${If} $2 == 0
    System::Call 'advapi32::RegQueryValueExA(i r3, t "DisplayVersion", i 0, i 0, i 0, *i .r5) i .r4'
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
FunctionEnd

Function ReadMaintenance
  Call ReadInstallRecordState
  StrCmp $2 2 done
  StrCmp $2 0 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "UninstallString"
  ReadRegStr $1 HKLM "${ARP}" "InstallLocation"
  StrCmp $1 "" refuse
  StrCmp $0 '$\"$1\UNINST.EXE$\"' 0 refuse
  IfFileExists "$1\UNINST.EXE" 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayName"
  StrCmp $0 "WINWDM" 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayVersion"
  StrCmp $0 "${KIT_VERSION}" owned
  StrCmp $4 2 0 refuse
  StrCmp $NativeWdm "" refuse
  ; The pre-maintenance DESKTOP kit always used this folder and icon.
  StrCmp $1 "$WINDIR\WINWDM" 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayIcon"
  StrCmp $0 "$1\UNINST.EXE,0" 0 refuse
  StrCpy $AdoptLegacyKit 1
  owned:
  StrCpy $INSTDIR $1
  StrCpy $Maintenance 1
  StrCpy $CurrentWdm $DefaultWdm
  StrCpy $CurrentNdis $DefaultNdis
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
    StrCmp $0 "" +2
      StrCpy $CurrentWdm $0
    ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    StrCmp $0 "" +2
      StrCpy $CurrentNdis $0
    ReadINIStr $CurrentApproximate "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
  ${ElseIf} ${IsWinNT4}
    ReadRegStr $0 HKLM "${ARP}" "HostService"
    ${If} $0 == "1"
      ReadRegDWORD $0 HKLM "${HOSTKEY}" "WdmMaxLevel"
      !insertmacro WdmLevels ReadInstalledLevel
      ReadRegDWORD $0 HKLM "${HOSTKEY}" "NdisMaxLevel"
      !insertmacro NdisLevels ReadInstalledLevel
      ReadRegDWORD $CurrentApproximate HKLM "${HOSTKEY}" "WdmApproximate"
    ${EndIf}
  ${Else}
    ReadRegDWORD $InstalledWdm120 HKLM "${ARP}" "Wdm120Supplement"
    ${If} $InstalledWdm120 == 1
    ${OrIf} $InstalledWdm120 == 2
      StrCpy $CurrentWdm "1.20"
    ${EndIf}
  ${EndIf}
  StrCmp $CurrentWdm "1.0" 0 +2
    StrCpy $CurrentWdm "1.00"
  StrCmp $CurrentApproximate 1 +2
    StrCpy $CurrentApproximate ""
  StrCpy $Target $CurrentWdm
  StrCpy $NdisLevel $CurrentNdis
  ${If} $CurrentApproximate == 1
  ${AndIf} $Approximate == ""
    StrCpy $Approximate 1
  ${EndIf}
!ifdef WITH_NDIS
  ${If} ${IsWin2000}
    ReadRegDWORD $InstalledNdis HKLM "${ARP}" "Ndis51"
    ${If} $Ndis51Service == ""
      ReadRegStr $Ndis51Service HKLM "${ARP}" "Ndis51Service"
      ${If} $Ndis51Service != ""
        ReadRegStr $0 HKLM "System\CurrentControlSet\Services\$Ndis51Service\Parameters" "WkNdis51Image"
        StrCmp $0 "" 0 +2
          StrCpy $Ndis51Service ""
      ${EndIf}
    ${EndIf}
    ${If} $Ndis51Service != ""
      ReadRegDWORD $0 HKLM "System\CurrentControlSet\Services\$Ndis51Service\Parameters" "WkNdis51ReportVersion"
      StrCmp $0 1 0 +3
        StrCpy $CurrentNdis "5.1"
        StrCpy $NdisLevel $CurrentNdis
    ${EndIf}
  ${ElseIf} ${IsWinNT4}
    IfFileExists "$INSTDIR\NDIS\OEMSETUP.INF" 0 +2
      StrCpy $InstalledNdis 1
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    IfFileExists "$INSTDIR\NDIS\WKNDIS95.INF" 0 +2
      StrCpy $InstalledNdis 1
  ${Else}
    ReadRegDWORD $InstalledNdis HKLM "${ARP}" "Ndis51Vxd"
    ${If} $LevelSystem == "WIN98"
    ${AndIf} $InstalledNdis == 1
      StrCpy $CurrentNdis "5.0"
      StrCpy $NdisLevel $CurrentNdis
    ${EndIf}
  ${EndIf}
!endif
!ifdef WITH_NDIS
  ReadRegStr $0 HKLM "${WPAARP}" "UninstallString"
  StrCmp $0 '$\"$INSTDIR\WPA\UNINST.EXE$\"' 0 done
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" 0 done
    StrCpy $InstalledWpa 1
!endif
  done:
  Return
  refuse:
    ; Draft wording.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not identify this as a supported WINWDM installation. Use its original uninstaller before running Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

Function ConfigureMaintenanceComponents
  ${If} $Maintenance != 1
    ${If} $RemoveNdisRequested == 1
    ${OrIf} $RemoveWpaRequested == 1
      Call InvalidLevels
    ${EndIf}
    Return
  ${EndIf}
!ifdef WITH_NDIS
  ${If} $RemoveNdisRequested == 1
    ${If} $NdisOptionRequested == 1
    ${OrIf} $NdisRequested != ""
    ${OrIf} $AddWpaRequested == 1
      Call InvalidLevels
    ${EndIf}
    !insertmacro UnselectSection ${SecNdis}
  ${ElseIf} $InstalledNdis == 1
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
!else
  StrCmp $RemoveNdisRequested 1 0 +2
    Call InvalidLevels
!endif
!ifdef WITH_WPA
  ${If} $RemoveWpaRequested == 1
    StrCmp $AddWpaRequested 1 0 +2
      Call InvalidLevels
  ${ElseIf} ${SectionIsSelected} ${SecNdis}
    ${If} $InstalledWpa == 1
    ${OrIf} $AddWpaRequested == 1
      !insertmacro SelectSection ${SecWpa}
    ${EndIf}
  ${ElseIf} $AddWpaRequested == 1
    Call InvalidLevels
  ${ElseIf} $InstalledWpa == 1
  ${AndIf} $InstalledNdis != 1
    ; A standalone WPA installation may use the system's native NDIS.
    !insertmacro SelectSection ${SecWpa}
  ${EndIf}
!else
  ${If} $RemoveWpaRequested == 1
  ${OrIf} $AddWpaRequested == 1
    Call InvalidLevels
  ${EndIf}
!endif
FunctionEnd

!ifdef WITH_NDIS
; The NT translator names come from oemsetup.inf. A registry read error
; other than a missing key is treated as a refusal.
!macro CheckNetworkKey key
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 0x20019, *i .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegCloseKey(i r1)'
  ${EndIf}
!macroend

Function CheckNdisRemoval
  ${If} ${IsWinNT4}
    !insertmacro CheckNetworkKey "System\CurrentControlSet\Services\WKNDIS3"
    StrCmp $0 2 0 blocked
    !insertmacro CheckNetworkKey "System\CurrentControlSet\Services\WKNDIS31"
    StrCmp $0 2 0 blocked
  ${ElseIf} ${IsWin2000}
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 inuse' $0
    IfErrors blocked
    StrCmp $0 0 done blocked
  ${Else}
    ; The 9x INFs and HOSTCTL's Net class adoption route write these
    ; values on the adapter's software key.
    System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${NETCLASS}", i 0, i 0x20019, *i .r1) i .r0'
    StrCmp $0 2 done
    StrCmp $0 0 0 blocked
    StrCpy $2 0
    next_adapter:
      System::Call 'advapi32::RegEnumKeyA(i r1, i r2, t .r3, i ${NSIS_MAX_STRLEN}) i .r0'
      StrCmp $0 259 close_done
      StrCmp $0 0 0 close_blocked
      ${If} $LevelSystem == "WIN95"
      ${OrIf} $LevelSystem == "WIN95R2"
        ReadRegStr $4 HKLM "${NETCLASS}\$3\Ndi" "DeviceID"
        StrCmp $4 "WKNDIS\ADAPTER" close_blocked
      ${Else}
        ClearErrors
        ReadRegStr $4 HKLM "${NETCLASS}\$3" "WkNdis51Image"
        IfErrors +2
          Goto close_blocked
      ${EndIf}
      IntOp $2 $2 + 1
      Goto next_adapter
    close_done:
      System::Call 'advapi32::RegCloseKey(i r1)'
      Goto done
    close_blocked:
      System::Call 'advapi32::RegCloseKey(i r1)'
      Goto blocked
  ${EndIf}
  Goto done
  blocked:
    MessageBox MB_OK|MB_ICONSTOP "Remove the WINWDM network adapter in Network Setup, or release any adopted miniport, before removing NDIS." /SD IDOK
    SetErrorLevel 2
    Abort
  done:
FunctionEnd

!macro RemoveOwnedFile path
  Delete "${path}"
  IfFileExists "${path}" 0 +2
    Call MaintenanceFailed
!macroend

Function RemoveInstalledNdis
  ${If} ${IsWinNT4}
    !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKNDIS.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS3.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS31.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\OEMSETUP.INF"
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    !insertmacro RemoveOwnedFile "$INSTDIR\WKNDIS.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS95.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS95.INF"
  ${ElseIf} ${IsWin2000}
    !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKN51.SYS"
    !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKN51U.SYS"
    ReadRegDWORD $R9 HKLM "${ARP}" "Ndis51K"
    ${If} $R9 == 1
      !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKN51K.SYS"
    ${EndIf}
    DeleteRegValue HKLM "${ARP}" "Ndis51K"
    ClearErrors
    DeleteRegValue HKLM "${ARP}" "Ndis51"
    IfErrors 0 +2
      Call MaintenanceFailed
    DeleteRegValue HKLM "${ARP}" "Ndis51Service"
  ${Else}
    ; Reuse the rollback for exactly the VxD files the kit owns.
    StrCpy $Ndis51VxdWritten 1
    Call NdisCleanup
    StrCmp $Ndis51VxdWritten "" +2
      Call MaintenanceFailed
  ${EndIf}
  RMDir "$INSTDIR\NDIS"
FunctionEnd
!endif

Function RemoveDeselectedComponents
  SetOutPath "$INSTDIR"
!ifdef WITH_NDIS
  ${If} $InstalledNdis == 1
  ${AndIfNot} ${SectionIsSelected} ${SecNdis}
!ifndef WITH_WPA
    StrCmp $InstalledWpa 1 0 +2
      Call MaintenanceFailed
!endif
    Call CheckNdisRemoval
  ${EndIf}
!endif
!ifdef WITH_WPA
  ${If} $InstalledWpa == 1
  ${AndIfNot} ${SectionIsSelected} ${SecWpa}
    ClearErrors
    ${If} $NativeWdm != ""
      ; The pre-maintenance child ignores /KITMAINT and deletes its installed
      ; image. Running a copy keeps that deletion off the reboot queue.
      InitPluginsDir
      CopyFiles /SILENT "$INSTDIR\WPA\UNINST.EXE" "$PLUGINSDIR"
      IfErrors wpa_failed
      ExecWait '"$PLUGINSDIR\UNINST.EXE" /S /KITMAINT _?=$PLUGINSDIR' $0
    ${Else}
      ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S /KITMAINT _?=$INSTDIR\WPA' $0
    ${EndIf}
    IfErrors wpa_failed
    StrCmp $0 0 wpa_removed
    wpa_failed:
      Call MaintenanceFailed
    wpa_removed:
    !insertmacro RemoveOwnedFile "$INSTDIR\WPA\UNINST.EXE"
    Delete "$INSTDIR\WPA\SETUP.EXE"
    RMDir "$INSTDIR\WPA"
  ${EndIf}
!endif
!ifdef WITH_NDIS
  ${If} $InstalledNdis == 1
  ${AndIfNot} ${SectionIsSelected} ${SecNdis}
    Call RemoveInstalledNdis
  ${EndIf}
!endif
  ${If} $InstalledWdm120 == 1
  ${OrIf} $InstalledWdm120 == 2
    ${IfNot} ${SectionIsSelected} ${SecWdm120}
      ${If} $InstalledWdm120 == 2
        ClearErrors
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $0
        IfErrors wdm_blocked
        StrCmp $0 0 0 wdm_blocked
        StrCpy $Wdm120Held 1
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse' $0
        IfErrors wdm_blocked
        StrCmp $0 0 0 wdm_blocked
        ClearErrors
        ReadRegDWORD $Wdm120Moved HKLM "${ARP}" "Wdm120Moved"
        IfErrors wdm_blocked
        IntCmp $Wdm120Moved 4 wdm_remove 0 wdm_blocked
        IntCmp $Wdm120Moved 0 wdm_remove wdm_blocked wdm_remove
        wdm_blocked:
          StrCmp $Wdm120Held 1 0 +3
            DeleteRegKey HKLM "${W120MARK}"
            StrCpy $Wdm120Held ""
          Call MaintenanceFailed
      ${EndIf}
      wdm_remove:
      StrCpy $Wdm120Placed $InstalledWdm120
      Call Wdm120Cleanup
      StrCmp $Wdm120Placed "" 0 wdm_blocked
      DeleteRegValue HKLM "${ARP}" "WdmApproximate"
    ${EndIf}
  ${EndIf}
FunctionEnd

Function SaveMaintenanceLevels
  ${If} ${IsWinNT4}
    ReadRegStr $0 HKLM "${ARP}" "HostService"
    ${If} $0 != "1"
      DetailPrint "Kept the WDM reporting settings of the existing WDMHOST service."
!ifdef WITH_NDIS
      ${If} ${SectionIsSelected} ${SecNdis}
        DetailPrint "Kept the NDIS reporting settings of the existing WDMHOST service."
      ${EndIf}
!endif
      Return
    ${EndIf}
  ${EndIf}
  ClearErrors
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${If} $Target != $CurrentWdm
      WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"
      IfErrors failed
      WriteRegDWORD HKLM "${ARP}" "WdmMaxLevelWritten" 1
      IfErrors failed
    ${EndIf}
    ${If} $Approximate != $CurrentApproximate
      ${If} $Approximate == 1
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "1"
        IfErrors failed
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" 1
      ${Else}
        DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
        IfErrors failed
        DeleteRegValue HKLM "${ARP}" "WdmApproximate"
      ${EndIf}
      IfErrors failed
    ${EndIf}
  ${ElseIf} ${IsWinNT4}
    ${If} $Target != $CurrentWdm
      WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue
      IfErrors failed
    ${EndIf}
    ${If} $Approximate != $CurrentApproximate
      ${If} $Approximate == 1
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 1
      ${Else}
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 0
      ${EndIf}
      IfErrors failed
    ${EndIf}
  ${EndIf}
!ifdef WITH_NDIS
  ${If} ${SectionIsSelected} ${SecNdis}
  ${AndIf} $NdisLevel != $CurrentNdis
    ${If} $InstalledNdis != 1
    ${AndIf} $NativeAddonInstalled != 1
      Goto done
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"
      IfErrors failed
      WriteRegDWORD HKLM "${ARP}" "NdisMaxLevelWritten" 1
    ${ElseIf} ${IsWinNT4}
      WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue
    ${EndIf}
    IfErrors failed
  ${EndIf}
  done:
!endif
  Return
  failed:
    Call MaintenanceFailed
FunctionEnd

Function ConfigureLevelComponents
  ; Keep the supplement section off in the package header. Only the level
  ; choice can select it.
  SectionSetText ${SecWdm120} ""
  SectionSetFlags ${SecWdm120} 0
!ifdef WITH_NDIS
  ${If} $NdisAdoptRequested != ""
  ${AndIf} $LevelSystem != "WIN2000"
    Call InvalidLevels
  ${EndIf}
  ${If} $NdisRequested == "5.1"
  ${AndIf} $NdisRouteOffered == 1
  ${AndIf} $Ndis51Service == ""
    Call InvalidLevels
  ${EndIf}
  Call ValidateNdisTarget
  IfErrors 0 +2
    Call InvalidLevels
  ${If} $NativeNdis == "5.0"
    SectionSetText ${SecNdis} "WKN51 compatibility for newer network adapters (optional)"
  ${EndIf}
  ${If} $LevelSystem == "WIN98"
    StrCpy $0 $NdisStates 1
    ${If} $0 == "G"
      SectionSetText ${SecNdis} ""
      SectionSetFlags ${SecNdis} 0
      StrCmp $NdisOptionRequested "" +2
        Call InvalidLevels
    ${Else}
      ; Draft wording for the maintainers.
      SectionSetText ${SecNdis} "NDIS 5.0 supplement for Windows 98 First Edition (optional)"
      ${If} $NdisOptionRequested == 1
      ${AndIf} $NdisRequested == ""
        StrCpy $NdisLevel "5.0"
        Call ResolveLevels
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $NdisOptionRequested == "1"
    !insertmacro SelectSection ${SecNdis}
  ${ElseIf} $NdisRequested != ""
  ${AndIf} $InstalledNdis != 1
    Call InvalidLevels
  ${EndIf}
!else
  ${If} $NdisOptionRequested != ""
    Call InvalidLevels
  ${EndIf}
  ${If} $NdisRequested != ""
    Call InvalidLevels
  ${EndIf}
!endif
  Call ApplyLevelComponents
FunctionEnd

Function RefreshNdisAvailability
  StrCpy $NdisEnabled 0
!ifdef WITH_NDIS
  ${If} ${SectionIsSelected} ${SecNdis}
    StrCpy $NdisEnabled 1
  ${EndIf}
!endif
FunctionEnd

Function ApplyLevelComponents
!ifdef WITH_NDIS
  ${If} $LevelSystem == "WIN98"
  ${AndIf} $NdisValue != 0x500
    !insertmacro UnselectSection ${SecNdis}
  ${EndIf}
!endif
  !insertmacro UnselectSection ${SecWdm120}
  ${If} $NativeWdm != ""
  ${AndIf} $Target != $NativeWdm
  ${AndIf} $WdmValue != ""
    !insertmacro SelectSection ${SecWdm120}
  ${EndIf}
FunctionEnd

Function PlanNativeAddon
  StrCpy $NativeAddon 0
  ${If} ${SectionIsSelected} ${SecWdm120}
    StrCpy $NativeAddon 1
  ${EndIf}
!ifdef WITH_NDIS
  ${If} ${SectionIsSelected} ${SecNdis}
!ifdef WITH_WPA
  ${OrIf} ${SectionIsSelected} ${SecWpa}
!endif
    StrCpy $NativeAddon 1
  ${EndIf}
!endif
FunctionEnd

Section "Uninstall"
  ${If} ${IsWin2000}
    ; The WDM 1.20 stubs this kit placed are shared by every driver adopted
    ; through them, by hand after the install. Before anything is deleted,
    ; before any component is removed, HOSTCTL walks the services for one
    ; still adopted (its Parameters' WkW120Image, or its ImagePath naming a
    ; stub); exit 0 alone lets the stubs and the kit go, any other exit or
    ; HOSTCTL failing to start keeps everything (design record 0039, section
    ; 3.2).
    ; A record absent is no supplement of the kit's; a record present but
    ; unreadable, or its count unreadable, leaves the kit unable to tell its
    ; files from another's, so everything is kept.
    ; HOSTCTL reads the record, telling an absent value from one it cannot
    ; read, which NSIS's own reads do not: exit 0 none, 100 + the count of
    ; files moved, anything else (or HOSTCTL failing to start) unsure.
    ; The kit's mark for the stubs, taken first of all and held until the
    ; kit's key and the record in it are gone: a key that HOSTCTL
    ; wdm120 mark creates only if it is not there (exit 0), and that setup,
    ; HOSTCTL wdm120 adopt and release take the same way while they work, so
    ; that the record is read, the scan made, the stubs deleted and the
    ; record removed with none of them under way, and one removal at a time
    ; holds it. A removal that finds it there stops, leaving it to its
    ; holder; a stop after it is taken gives it back (un.onUninstFailed).
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $5
    IfErrors wdm120_mark_failed
    StrCmp $5 0 wdm120_marked
    wdm120_mark_failed:
      MessageBox MB_OK|MB_ICONSTOP "Another removal of the kit, its setup, or an adoption or release through HOSTCTL wdm120 is under way, or the kit could not mark the WDM 1.20 stubs as being removed, so the kit was kept. ${W120STALE}" /SD IDOK
      SetErrorLevel 2
      Abort
    wdm120_marked:
    StrCpy $Wdm120Held "1"
    StrCpy $Wdm120Record ""
    StrCpy $Wdm120Count ""
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 placed' $0
    IfErrors wdm120_record_unread
    StrCmp $0 0 wdm120_none
    IntCmp $0 100 wdm120_record_ok wdm120_record_unread 0
    IntCmp $0 104 wdm120_record_ok wdm120_record_ok wdm120_record_unread
    wdm120_record_ok:
    StrCpy $Wdm120Record "2"
    IntOp $Wdm120Count $0 - 100
    Goto wdm120_count_read
    wdm120_none:
      ; No record: nothing of the option's to remove.
      Goto wdm120_scan_done
    wdm120_record_unread:
      MessageBox MB_OK|MB_ICONSTOP "The kit's record of the WDM 1.20 stubs it placed could not be read, so the kit was kept. If no driver is adopted through them (HOSTCTL wdm120 inuse), remove WKW120.SYS, WKW120L.SYS, WKW120U.SYS and WKW120A.SYS from the system's DRIVERS folder by hand, delete the values Wdm120Supplement and Wdm120Moved of HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit with the registry editor, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    wdm120_count_read:
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse' $1
    IfErrors wdm120_scan_keep
    StrCmp $1 0 wdm120_scan_clear
    wdm120_scan_keep:
      MessageBox MB_OK|MB_ICONSTOP "A driver is still adopted through the WDM 1.20 loader stubs, or the services could not be read, so the kit and its stubs were kept. Release each adopted driver with HOSTCTL wdm120 release SERVICE, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    wdm120_scan_clear:
    ; No driver adopted, and none can be while the mark is there: the stubs
    ; the kit moved there (by the count read above) are deleted at once, not
    ; at the next start, before anything else of the kit; one still there
    ; keeps the kit, its record and HOSTCTL, for removing it again.
    StrCmp $Wdm120Record "2" 0 wdm120_scan_done
    IntCmp $Wdm120Count 4 0 +2 0
      Delete "$SYSDIR\drivers\WKW120A.SYS"
    IntCmp $Wdm120Count 3 0 +2 0
      Delete "$SYSDIR\drivers\WKW120U.SYS"
    IntCmp $Wdm120Count 2 0 +2 0
      Delete "$SYSDIR\drivers\WKW120L.SYS"
    IntCmp $Wdm120Count 1 0 +2 0
      Delete "$SYSDIR\drivers\WKW120.SYS"
    IntCmp $Wdm120Count 4 0 +2 0
      IfFileExists "$SYSDIR\drivers\WKW120A.SYS" wdm120_delete_kept
    IntCmp $Wdm120Count 3 0 +2 0
      IfFileExists "$SYSDIR\drivers\WKW120U.SYS" wdm120_delete_kept
    IntCmp $Wdm120Count 2 0 +2 0
      IfFileExists "$SYSDIR\drivers\WKW120L.SYS" wdm120_delete_kept
    IntCmp $Wdm120Count 1 0 +2 0
      IfFileExists "$SYSDIR\drivers\WKW120.SYS" wdm120_delete_kept
    ; The stubs gone, their record goes, still under the mark and while
    ; HOSTCTL and the uninstaller remain: the record's value first, checked
    ; alone, so that a failure keeps the kit with the record whole, and
    ; removing it again finds the stubs gone and finishes; then the count,
    ; which without the record names nothing (HOSTCTL wdm120 placed answers
    ; no record) and goes with the kit's key if it stays.
    ClearErrors
    DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"
    IfErrors 0 wdm120_record_gone
      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 stubs were deleted, but the kit's record of them could not be removed, so the kit was kept. Remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    wdm120_record_gone:
    DeleteRegValue HKLM "${ARP}" "Wdm120Moved"
    Goto wdm120_scan_done
    wdm120_delete_kept:
      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 supplement or a loader stub could not be deleted from the system's DRIVERS folder, so the kit and its record were kept. Remove the kit again after the next start." /SD IDOK
      SetErrorLevel 2
      Abort
    wdm120_scan_done:
  ${EndIf}
!ifdef WITH_WPA
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" 0 wpa_removed
    ClearErrors
    ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S _?=$INSTDIR\WPA' $0
    IfErrors wpa_keep
    StrCmp $0 0 wpa_removed
    wpa_keep:
      SetErrorLevel 2
      Abort "The supplicant could not be removed. The kit was retained."
  wpa_removed:
  Delete "$INSTDIR\WPA\UNINST.EXE"
  Delete "$INSTDIR\WPA\SETUP.EXE"
  RMDir "$INSTDIR\WPA"
!endif
  ; Info has no editable data. Close its windows so Win9x can release INFO.EXE.
  close_info:
    FindWindow $0 "WINWDM Info" "WINWDM Info"
    StrCmp $0 0 info_closed
    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000
    FindWindow $1 "WINWDM Info" "WINWDM Info"
    StrCmp $1 $0 info_closed close_info
  info_closed:
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Call un.Winmm95RemoveMedia
    IfErrors keep
    Call un.Winmm95Remove
    IfErrors keep
  ${EndIf}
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
        ; The stubs are shared by every adopted miniport, and an adoption made
        ; by hand after the install is not recorded in the entry. Ask HOSTCTL
        ; to walk the services for one whose Parameters holds WkNdis51Image
        ; (adopt writes it, release removes it): RegEnumKey and RegQueryValueEx
        ; tell a clean end and an absent value from a failure, which NSIS's
        ; EnumRegKey cannot, so an unreadable key or value keeps the kit,
        ; never a silent pass. Exit 0 alone lets the stubs and the kit go;
        ; any other exit, or HOSTCTL failing to start, stops the uninstall
        ; before anything is deleted (record 0044, section 3.4; question 466).
        ClearErrors
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 inuse' $1
        IfErrors ndis51_scan_keep
        StrCmp $1 0 ndis51_scan_done
        ndis51_scan_keep:
          MessageBox MB_OK|MB_ICONSTOP "A miniport is still adopted through the NDIS 5.1 loader stubs, or the services could not be read, so the kit and its stubs were kept. Release each adopted miniport with HOSTCTL ndis51 release SERVICE, then remove the kit again." /SD IDOK
          Abort
        ndis51_scan_done:
      ${EndIf}
  ${EndIf}
!endif
  ${If} ${IsWinNT4}
    ; MIDI registration is made by HOSTCTL after Setup. Keep the kit and
    ; the retry state if the registration cannot be removed.
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" midi remove' $0
    IfErrors midi_keep
    StrCmp $0 0 midi_removed
    midi_keep:
      ; Draft wording.
      Abort "The MIDI registration could not be removed. The kit was retained."
    midi_removed:
    ; Remove the host service this kit marked as its own, before its files
    ; go. A service another install made is left, as is the file beside it.
    ClearErrors
    ReadRegStr $9 HKLM "${ARP}" "HostService"
    IfErrors host_removed
    StrCmp $9 "1" 0 host_removed
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host unregister' $0
    IfErrors host_keep
    StrCmp $0 0 host_removed
    host_keep:
      Abort "The host service could not be removed. The kit was retained."
    host_removed:
    ClearErrors
    ExecWait '"$INSTDIR\NTSVC.EXE" remove' $0
    IfErrors keep
    StrCmp $0 0 +2
      Goto keep
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    DeleteRegValue HKLM "${VXD}" "StaticVxD"
    DeleteRegKey /ifempty HKLM "${VXD}"
  ${EndIf}
  Delete "$DESKTOP\WINWDM Info.lnk"
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ; The WDM 1.20 supplement is taken back only when the kit's key records
    ; that this kit placed it, before the key goes; the VxD stays loaded
    ; until the next start, so its files go then.
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"
    IfErrors wdm120_supplement_kept
    StrCmp $0 1 0 wdm120_supplement_kept
    DeleteRegValue HKLM "${W120VXD}" "StaticVxD"
    DeleteRegKey /ifempty HKLM "${W120VXD}"
    Delete /REBOOTOK "$SYSDIR\WKW120\WKW120.VXD"
    Delete /REBOOTOK "$SYSDIR\WKW120\WKW120.SYS"
    Delete /REBOOTOK "$SYSDIR\WKW120\WKW1209.SYS"
    Delete /REBOOTOK "$SYSDIR\WKW120\WKD*.SYS"
    RMDir /REBOOTOK "$SYSDIR\WKW120"
    wdm120_supplement_kept:
  ${EndIf}
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ReadRegDWORD $0 HKLM "${ARP}" "WdmMaxLevelWritten"
    ${If} $0 == 1
      DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
    ${EndIf}
    ReadRegDWORD $0 HKLM "${ARP}" "NdisMaxLevelWritten"
    ${If} $0 == 1
      DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    ${EndIf}
    ; The SYSTEM.INI entry Setup wrote is taken out only when the kit's key
    ; records that it wrote it (record 0042, section 3.6), before the key goes.
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"
    IfErrors wdm120_ini_kept
    StrCmp $0 1 0 wdm120_ini_kept
    DeleteINIStr $WINDIR\SYSTEM.INI "WINWDM" "WdmApproximate"
    wdm120_ini_kept:
  ${EndIf}
  ; The kit's key and its record, and only then the uninstaller's mark.
!ifdef WITH_NDIS
  StrCpy $Ndis51VxdWritten ""
  ClearErrors
  ReadRegDWORD $0 HKLM "${ARP}" "Ndis51Vxd"
  IfErrors ndis51_vxd_kept
  StrCmp $0 1 0 ndis51_vxd_kept
  ClearErrors
  ReadRegStr $0 HKLM "${N51VXD}" "StaticVxD"
  StrCmp $0 "$SYSDIR\WKN51\WKN51.VXD" ndis51_vxd_unregister
  StrCmp $0 "" 0 ndis51_vxd_kept
  IfErrors ndis51_vxd_owned ndis51_vxd_kept
  ndis51_vxd_unregister:
  ClearErrors
  DeleteRegValue HKLM "${N51VXD}" "StaticVxD"
  IfErrors ndis51_vxd_kept
    DeleteRegValue HKLM "${N51VXD}" "FullLookupProbe"
    DeleteRegValue HKLM "${N51VXD}" "LoaderTrace"
    DeleteRegValue HKLM "${N51VXD}" "EarlyPublish"
    DeleteRegValue HKLM "${N51VXD}" "FullLookupApply"
  DeleteRegKey /ifempty HKLM "${N51VXD}"
  ndis51_vxd_owned:
  StrCpy $Ndis51VxdWritten "1"
  ndis51_vxd_kept:
!endif
  DeleteRegKey HKLM "${ARP}"
  StrCmp $Wdm120Held "1" 0 +4
    DeleteRegKey HKLM "${W120MARK}"
    DeleteRegKey /ifempty HKLM "Software\WdmKit"
    StrCpy $Wdm120Held ""
  ClearErrors
  Delete "$INSTDIR\INFO.EXE"
  IfErrors 0 info_removed
    Sleep 250
    Delete /REBOOTOK "$INSTDIR\INFO.EXE"
  info_removed:
  Delete /REBOOTOK "$INSTDIR\WINWDM.386"
  Delete /REBOOTOK "$INSTDIR\WINWDM.SYS"
  Delete /REBOOTOK "$INSTDIR\PORTCLS.SYS"
  Delete /REBOOTOK "$INSTDIR\KS.SYS"
  Delete /REBOOTOK "$INSTDIR\STREAM.SYS"
  Delete "$INSTDIR\AUDIO\WDMWAV16.INF"
  Delete "$INSTDIR\AUDIO\WDMWAV16.DRV"
  RMDir "$INSTDIR\AUDIO"
  Delete /REBOOTOK "$INSTDIR\NTSVC.EXE"
  ${If} ${IsWinNT4}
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
      ReadRegDWORD $R9 HKLM "${ARP}" "Ndis51K"
      ${If} $R9 == 1
        Delete /REBOOTOK "$SYSDIR\drivers\WKN51K.SYS"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $Ndis51VxdWritten == "1"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51.VXD"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN50F.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51L.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51M.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51R.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\HOSTCTL.EXE"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKD*.SYS"
    RMDir /REBOOTOK "$SYSDIR\WKN51"
  ${EndIf}
  Delete /REBOOTOK "$INSTDIR\WKNDIS.SYS"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKN51.TMP"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKN51U.TMP"
  Delete /REBOOTOK "$INSTDIR\NDIS\WKN51K.TMP"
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

!insertmacro LevelSystemProbe ""
!insertmacro LevelSystemProbe "un."
!insertmacro LevelFunctions
