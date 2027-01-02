; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
Unicode false
!pragma warning error 6000 ; unknown variables and constants
SetCompressor zlib
; Source modification times would make the same payload build differently.
SetDateSave off

!ifdef KIT_FOLDER_LEVEL
  !if "${KIT_FOLDER_LEVEL}" == "95"
    !define L95
  !endif
!else
  !define L95
!endif
!ifdef KIT_FOLDER_LEVEL
  !if "${KIT_FOLDER_LEVEL}" == "98ME"
    !define L98ME
  !endif
!else
  !define L98ME
!endif
!ifdef KIT_FOLDER_LEVEL
  !if "${KIT_FOLDER_LEVEL}" == "NT4"
    !define LNT4
  !endif
!else
  !define LNT4
!endif
!ifdef KIT_FOLDER_LEVEL
  !if "${KIT_FOLDER_LEVEL}" == "NT5X86"
    !define LNT5X86
  !endif
!else
  !define LNT5X86
!endif
!ifdef KIT_FOLDER_LEVEL
  !if "${KIT_FOLDER_LEVEL}" == "NT5X64"
    !define LNT5X64
  !endif
!else
  !define LNT5X64
!endif
!ifndef L95 & L98ME & LNT4 & LNT5X86 & LNT5X64
  !error "Unknown KIT_FOLDER_LEVEL: ${KIT_FOLDER_LEVEL}"
!endif
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "setup_levels.nsh"
!include "setup_wininit.nsh"
!insertmacro WininitCopyFunction ""
!insertmacro WininitCopyFunction "un."
!include "winmm95.nsh"
!include "setup_cmdline.nsh"

; Info has no editable data. Close its windows so Setup can replace or remove INFO.EXE.
!macro CloseInfo
  close_info:
    FindWindow $0 "WINWDM Info" ""
    StrCmp $0 0 info_closed
    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000
    FindWindow $1 "WINWDM Info" ""
    StrCmp $1 $0 info_closed close_info
  info_closed:
!macroend

!macro RemoveDesktopStartMenu
  SetShellVarContext all
  Delete "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk"
  Delete "$SMPROGRAMS\RDC WinWDM\RDC INF Converter.lnk"
  RMDir "$SMPROGRAMS\RDC WinWDM"
  SetShellVarContext current
  Delete "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk"
  Delete "$SMPROGRAMS\RDC WinWDM\RDC INF Converter.lnk"
  RMDir "$SMPROGRAMS\RDC WinWDM"
  ClearErrors
!macroend
Var NativeAddon
Var NativeAddonInstalled
; 1 when the interactive Setup may open with the full defaults, 2 once
; ApplyFullDefaults has chosen them (design record 0031).
Var FullDefaults
; Set when a component has published an error and Setup continues.
Var SetupComponentFailed
Var UpgradeFrom
Var WelcomeText
Var ReceiptVersion
Var UpgradeReceiptWdm
Var VersionPublished
Var Wdm95MaxBefore
Var Wdm95ApproxBefore
Var Wdm95MaxRecord
Var Wdm95ApproxRecord
Var Wdm95MaxChanged
Var Wdm95ApproxChanged
Var Wdm95RegistrationStarted
; On Windows 95, 1 once this run has written Wdm600Files, so that a rollback
; takes it away with the StaticVxD value it goes with.
Var Wdm95FilesWritten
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
Var Wdm120ApproxBefore
; The cache extraction directory and its reservation, while each needs cleanup.
Var UsbdScratch
Var UsbdReserved
; How to clear a mark left by a setup, removal, adoption or release that was
; cut off.
!define W120STALE "If none is running, delete the key HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy with the registry editor, then try again."
; Told when setup cannot take its mark away.
!define W120BUSY "Setup could not take away its mark for the WDM 1.20 stubs, the key HKEY_LOCAL_MACHINE\Software\WdmKit\Wdm120Busy. Until it is deleted with the registry editor, HOSTCTL wdm120 adopt and release refuse and removing the kit stops."
!include "kit_version.nsh"
Var AdoptLegacyKit
Var InstalledWdm120
Var InstalledWdm600
Var Wdm600Stage
Var Wdm600Drivers
Var Wdm600Cookie
Var Wdm600Redirected
Var Wdm2000Changed
Var Wdm2000BackedUp
Var Wdm600Changed
Var Wdm600Live
Var Wdm600Hash
Var Wdm600Old
Var Wdm600Pending
Var Wdm600Wanted
Var Wdm600TempHash
Var Wdm600Level
Var Wdm600SoftwareBefore

Var Wdm120Damaged
; 1 when this maintenance run brings this kit's supplement files.
Var Wdm120Refresh
; Supplement98Current: a supplement file beyond this kit's is no difference.
Var Wdm120ExtraOk
; 1 when Refresh98Supplement finishes a run left on the second VxD name.
Var Wdm120Resume
Var Wdm120SideWas
Var Drive9xFlushed
; The handle and the WIN32_FIND_DATAA buffer of Supplement98First's walk.
Var W120Find
Var W120Data
Var HostMade
Var BaseInstallError
Var BaseOperation
Var BaseCheckingVxdRemoval
Var SetupFlushStatus
Var KitServiceAttempted
Var RepairInstall
Var RecoveredHost
Var RecoveredHostCopy
Var ReceiptWdmMax
Var KeptBaseRegistration
Var BaseDriverWritten
Var KmdfAvail
Var KmdfRequested
Var KmdfDir
Var KmdfAccepted
Var KmdfRemoveRequested
Var KmdfInstalled
Var KmdfLevelVersion
Var KmdfVersion
Var KmdfSource
Var KmdfResult
!include "Sections.nsh"
; "" or why the registry of this run is not known to be on disk.
Var RegistryFlushBad
Var HostStartMutex
Var HostStartTries
!define KIT_DISPLAY_NAME "RDC WinWDM"
Name "${KIT_DISPLAY_NAME}"
Caption "${KIT_DISPLAY_NAME} Setup ${KIT_VERSION}"
OutFile "../build/DESKTOP/SETUP.EXE"
InstallDir "$WINDIR\WINWDM"
RequestExecutionLevel admin
!define MUI_ICON "../resources/setup.ico"
!define MUI_UNICON "../resources/remove.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "../resources/wizard.bmp"
!define MUI_UNWELCOMEFINISHPAGE_BITMAP "../resources/wizard.bmp"
!define MUI_WELCOMEPAGE_TITLE "${KIT_DISPLAY_NAME}"
!define MUI_WELCOMEPAGE_TEXT "$WelcomeText"
!insertmacro MUI_PAGE_WELCOME
Page custom TargetPage TargetLeave
; The KMDF route page, then Microsoft's KMDF 1.9 licence terms, only when
; that framework is chosen.
Page custom KmdfRoutePage KmdfRouteLeave
!ifdef LNT4
!define MUI_PAGE_CUSTOMFUNCTION_PRE KmdfLicensePre
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE KmdfLicenseLeave
!define MUI_LICENSEPAGE_CHECKBOX
!insertmacro MUI_PAGE_LICENSE "../build/kmdf/WDF-LICENSE.RTF"
!endif
!ifdef L95 | LNT4
Page custom AudioPage AudioLeave
!endif
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TEXT "If Setup installed components, restart Windows when prompted."
!define MUI_PAGE_CUSTOMFUNCTION_SHOW Kmdf98RestartAsked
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
!define WDMREPORTKEY "System\CurrentControlSet\Control\WdmKit"
!define W120VXD "System\CurrentControlSet\Services\VxD\WKW120"
; The second fixed name of the supplement's VxD, which StaticVxD names while
; Refresh98Supplement swaps the folders (record 0179, section 3.4). It is in
; the kit's fixed folder, as WINWDMB.386 is on Windows 95 (record 0177), so
; that a file of that name is the kit's: not $INSTDIR, which an uninstall
; record or a copied uninstaller can name elsewhere.
!define W120SIDE "$WINDIR\WINWDM\WKW120S.VXD"
!define HOSTKEY "System\CurrentControlSet\Services\WDMHOST"

; Zero selects the driver's build default for LogLevel and disables LogMirror.
!macro InitCommonLogValues KEY
  Push $0
  ; Preserve the caller's error flag while probing optional defaults.
  ${If} ${Errors}
    Push "1"
  ${Else}
    Push "0"
  ${EndIf}
  ClearErrors
  ReadRegStr $0 HKLM "${KEY}" "LogLevel"
  ${If} ${Errors}
  ${AndIf} $0 == ""
    WriteRegDWORD HKLM "${KEY}" "LogLevel" 0
  ${EndIf}
  ClearErrors
  ReadRegStr $0 HKLM "${KEY}" "LogMirror"
  ${If} ${Errors}
  ${AndIf} $0 == ""
    WriteRegDWORD HKLM "${KEY}" "LogMirror" 0
  ${EndIf}
  Pop $0
  ${If} $0 == "1"
    SetErrors
  ${Else}
    ClearErrors
  ${EndIf}
  Pop $0
!macroend
!define KITKEY "System\CurrentControlSet\Services\WdmKit"
!define DESKTOP_RECEIPT "DESKTOP.VER"

!macro FlushSetupPath path failure
  StrCpy $3 -1
  System::Call 'kernel32::CreateFileA(t "${path}", i 0xc0000000, i 3, p 0, i 3, i 0, p 0) p .r3 ?e'
  Pop $SetupFlushStatus
  StrCmp $3 -1 ${failure}
  ; Windows 95, 98 and Me put on the disk only what the flushed handle has
  ; written itself, neither the folder entry nor the data another handle left
  ; in the cache: the whole file is written again through this one.
  ${IfNot} ${IsNT}
    Push $1
    Push $4
    System::Alloc 32768
    Pop $1
    ${Do}
      StrCpy $2 0
      System::Call 'kernel32::ReadFile(p r3, p r1, i 32768, *i .r2, p 0) i .r4'
      ${If} $4 == 0
        StrCpy $2 -1
        ${ExitDo}
      ${EndIf}
      ${If} $2 == 0
        ${ExitDo}
      ${EndIf}
      IntOp $4 0 - $2
      ; Back to where these bytes were read, or nothing is written.
      System::Call 'kernel32::SetFilePointer(p r3, i r4, p 0, i 1) i .r4'
      ${If} $4 == -1
        StrCpy $2 -1
        ${ExitDo}
      ${EndIf}
      System::Call 'kernel32::WriteFile(p r3, p r1, i r2, *i .r4, p 0)'
      ${If} $4 != $2
        StrCpy $2 -1
        ${ExitDo}
      ${EndIf}
    ${Loop}
    System::Free $1
    Pop $4
    Pop $1
    ${If} $2 == -1
      System::Call 'kernel32::CloseHandle(p r3)'
      Goto ${failure}
    ${EndIf}
  ${EndIf}
  !insertmacro FlushSetupHandle ${failure}
!macroend

; $3 is the open handle, closed here.
!macro FlushSetupHandle failure
  StrCpy $2 0
  System::Call 'kernel32::FlushFileBuffers(p r3) i .r2 ?e'
  Pop $SetupFlushStatus
  System::Call 'kernel32::CloseHandle(p r3)'
  StrCmp $2 0 ${failure}
!macroend

!macro FlushSetupVolume path failure
  StrCpy $1 "${path}" 2
  ; Flushed only: nothing is written through a volume's handle.
  StrCpy $3 -1
  System::Call 'kernel32::CreateFileA(t "\\.\$1", i 0xc0000000, i 3, p 0, i 3, i 0, p 0) p .r3 ?e'
  Pop $SetupFlushStatus
  StrCmp $3 -1 ${failure}
  !insertmacro FlushSetupHandle ${failure}
!macroend

; Windows 95, 98 and Me open no volume. FlushFileBuffers saves a new file with
; its name, but no rename. Windows writes what waits for the drive, a rename
; among it, when a program locks the volume: Int 21h, AX=440Dh, CX=484Ah or
; 084Ah, level 1, through VWIN32 (issue 0044). The reset calls, 710Dh and
; 0Dh, were read not to do it.
; A refusal is in Setup's log and goes to the label. NT passes. $3 is changed.
!macro FlushSetupDrive9x path failure
  Push "${path}"
  Call FlushDrive9x
  Pop $3
  StrCmp $3 1 0 ${failure}
!macroend

; One call on the handle $3: $2 is 1 when DOS did it, and $5 is the error
; (Windows' own, or AX when VWIN32 took the call and DOS refused).
; DIOC_REGISTERS: EBX, EDX, ECX, EAX, EDI, ESI, flags (the carry preset).
!macro Drive9xCall ebx edx ecx
  System::Call '*(i ${ebx}, i ${edx}, i ${ecx}, i 0x440D, i 0, i 0, i 1) p .r4'
  StrCpy $2 0
  System::Call 'kernel32::DeviceIoControl(p r3, i 1, p r4, i 28, p r4, i 28, *i 0, p 0) i .r2 ?e'
  Pop $5
  ${If} $2 != 0
    System::Call '*$4(i, i, i, i .r5, i, i, i .r2)'
    IntOp $5 $5 & 0xFFFF
    IntOp $2 $2 & 1
    IntOp $2 1 - $2
  ${EndIf}
  System::Free $4
!macroend

!macro Drive9xFunctions prefix
; Push a path: its drive is locked and let go at once. Gives back 1, or 0.
Function ${prefix}FlushDrive9x
  Exch $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  ${If} ${IsNT}
    StrCpy $0 1
    Goto drive_done
  ${EndIf}
  StrCpy $0 $0 2
  System::Call '*(&t1 r0) p .r4'
  System::Call '*$4(&i1 .r1)'
  System::Free $4
  ; BL is the drive (1 is A:), BH the level; DX 1 lets other programs write.
  IntOp $1 $1 & 0x1F
  IntOp $1 $1 | 0x100
  System::Call 'kernel32::CreateFileA(t "\\.\VWIN32", i 0, i 0, p 0, i 0, i 0x04000000, p 0) p .r3 ?e'
  Pop $5
  StrCpy $2 0
  ${If} $3 != -1
    !insertmacro Drive9xCall r1 1 0x484A
    ${If} $2 == 1
      IntOp $1 $1 & 0x1F
      !insertmacro Drive9xCall r1 0 0x486A
    ${Else}
      !insertmacro Drive9xCall r1 1 0x084A
      StrCmp $2 1 0 drive_close
      IntOp $1 $1 & 0x1F
      StrCpy $2 0
    ${EndIf}
    ${If} $2 != 1
      !insertmacro Drive9xCall r1 0 0x086A
    ${EndIf}
    ${If} $2 != 1
      ; What waited is written; the lock goes with the handle or Setup.
      Push "Setup: the lock on drive $0 could not be given back (error $5)."
      Call ${prefix}AppendSetupLog
      StrCpy $2 1
    ${EndIf}
    drive_close:
    System::Call 'kernel32::CloseHandle(p r3)'
  ${EndIf}
  ${If} $2 != 1
    Push "Setup: drive $0 could not be flushed (error $5)."
    Call ${prefix}AppendSetupLog
  ${EndIf}
  StrCpy $0 $2
  drive_done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd
; $1 is 1 when the file $1 is a VxD of the kit, of any version: "MZ", "LE"
; where its header says, and the module name WDMKIT or WKW120.
Function ${prefix}IsVxd
  Push $0
  Push $2
  Push $3
  System::Call 'kernel32::CreateFileA(t r1, i 0x80000000, i 7, p 0, i 3, i 0, p 0) p .r2'
  StrCpy $1 0
  StrCmp $2 -1 vxd_end
  System::Alloc 4096
  Pop $0
  System::Call 'kernel32::ReadFile(p r2, p r0, i 4096, *i .r3, p 0)'
  System::Call 'kernel32::CloseHandle(p r2)'
  IntCmp $3 4096 0 vxd_free
  System::Call '*$0(&i2 .r2, &i58, i .r3)'
  StrCmp $2 23117 0 vxd_free
  ; 3000, 1000 and the 7 bytes of the name stay within the buffer.
  IntCmpU $3 3000 0 0 vxd_free
  IntOp $3 $0 + $3
  ; 0x58: where the resident names are, the module's the first (6 letters).
  System::Call '*$3(&i2 .r2, &i86, i .r1)'
  StrCpy $1 "$2,$1"
  StrCpy $2 $1 6
  StrCpy $1 $1 "" 6
  StrCmp $2 "17740," 0 vxd_other
  IntCmpU $1 1000 0 0 vxd_other
  IntOp $3 $3 + $1
  System::Call '*$3(&i1 .r2, &m6 .r1)'
  StrCmp "$2$1" "6WDMKIT" vxd_ours
  StrCmp "$2$1" "6WKW120" 0 vxd_other
  vxd_ours:
  StrCpy $1 1
  Goto vxd_free
  vxd_other:
  StrCpy $1 0
  vxd_free:
  System::Free $0
  vxd_end:
  Pop $3
  Pop $2
  Pop $0
FunctionEnd
; Push a VxD's path without its extension, and the extension: one that Windows
; loads at its start and the registry names no more. A registry copy Windows
; goes back to can still name it, and Windows stops at a name whose clusters a
; deletion has freed, where it passes one that is not there. So the name goes
; first, to the first free one from .O15 on, and that onto the disk; only then
; the file is deleted, with what an earlier run left under such names. Until
; the drive is flushed both names can be on the disk, for the same clusters:
; where that is refused nothing is deleted, now or at the next start, and a
; later run ends it. $Drive9xFlushed is 1 when it was flushed. A file there
; that is no VxD of the kit's stays.
Function ${prefix}DropVxd
  Exch $0
  Exch
  Exch $2
  Push $1
  Push $3
  StrCpy $1 ""
  StrCpy $3 14
  drop_next:
  IntOp $3 $3 + 1
  IntCmp $3 99 drop_flush
  IfFileExists "$2.O$3" drop_next
  IfFileExists "$2.$0" 0 drop_flush
  StrCpy $1 "$2.O$3"
  Rename "$2.$0" "$1"
  drop_flush:
  Push "$2"
  Call ${prefix}FlushDrive9x
  Pop $Drive9xFlushed
  StrCmp $Drive9xFlushed 1 0 dropped
  ; A name that could not be taken away: nothing of its clusters goes.
  IfFileExists "$2.$0" dropped
  StrCmp $1 "" +2
    Delete "$1"
  StrCpy $3 14
  drop_sweep:
  IntOp $3 $3 + 1
  IntCmp $3 99 dropped
  StrCpy $1 "$2.O$3"
  IfFileExists "$1" 0 drop_sweep
  Call ${prefix}IsVxd
  StrCmp $1 1 0 drop_sweep
  Delete "$2.O$3"
  Goto drop_sweep
  dropped:
  ClearErrors
  Pop $3
  Pop $1
  Pop $2
  Pop $0
FunctionEnd
!macroend
!insertmacro Drive9xFunctions ""
!insertmacro Drive9xFunctions "un."

; Push as for DropVxd: the VxD written whole as <path>.N16 takes its name. A
; registry copy of an earlier start can hold that name, so no part of a file
; is ever under it. Sets the error flag when it has not.
Function PlaceVxd
  Exch $0
  Exch
  Exch $2
  Push $1
  Push $3
  Push $4
  StrCpy $4 $2
  !insertmacro FlushSetupPath "$4.N16" place_failed
  Push "$4"
  Push "$0"
  Call DropVxd
  ClearErrors
  Rename "$4.N16" "$4.$0"
  IfErrors place_failed
  Push "$4"
  Call FlushDrive9x
  Pop $1
  ClearErrors
  Goto placed
  place_failed:
  SetErrors
  placed:
  Pop $4
  Pop $3
  Pop $1
  Pop $2
  Pop $0
FunctionEnd

; On NT 4.0, Windows' volume right after a key: a hive that grew is on the disk
; in full only then (include/wkhiveflush.h). A volume that cannot be flushed
; fails nothing. $1, $3 and the flush status are as after the key alone.
!macro FlushHiveVolume
  !define HiveLabel hive_flushed_${__COUNTER__}
  ${If} ${IsWinNT4}
    Push $1
    Push $3
    !insertmacro FlushSetupVolume "$WINDIR" ${HiveLabel}
    ${HiveLabel}:
    StrCpy $SetupFlushStatus 0
    Pop $3
    Pop $1
  ${EndIf}
  !undef HiveLabel
!macroend

; KEY_QUERY_VALUE and KEY_SET_VALUE. A failed flush fails the record write.
!macro FlushSetupKey key failure
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i ${UPGRADE_HROOT_HANDLE}, t "${key}", i 0, i 3, *i .r3) i .r2'
  StrCpy $SetupFlushStatus $2
  StrCmp $2 0 0 ${failure}
  StrCpy $2 5
  System::Call 'advapi32::RegFlushKey(i r3) i .r2'
  StrCpy $SetupFlushStatus $2
  System::Call 'advapi32::RegCloseKey(i r3)'
  StrCmp $2 0 0 ${failure}
!ifdef LNT4
  !insertmacro FlushHiveVolume
!endif
!macroend
!include "setup_redist.nsh"
!insertmacro RestartMarkFunctions ""
!insertmacro RestartMarkFunctions "un."
!include "setup_upgrade.nsh"
!include "setup_converter.nsh"
!include "setup_upgrade95.nsh"

; Flush after cleanup on a failed install or uninstall.
!macro FlushRegistryQuietly prefix
  Push $RegistryFlushBad
  Call ${prefix}FlushRegistry9x
  ${If} $RegistryFlushBad != ""
    Push "Setup: $RegistryFlushBad."
    Call ${prefix}AppendSetupLog
  ${EndIf}
  Pop $RegistryFlushBad
!macroend

; Keep the handle open until the process exits, across the wizard pages.
; NT3 Setup and Uninstall use the same name on NT 4.0.
; From Windows 2000 on a second one is seen from every session. It has a name
; of its own, for in a console session both names lie in one place. The starter of
; a /REDIST run holds both and waits for this Setup (record 0220, section 7).
!macro LockKit prefix
  System::Call 'kernel32::SetLastError(i 0)'
  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-Kit-Setup") i .r0 ?e'
  Pop $1
  !insertmacro RedistHeld
  ${If} $0 != 0
  ${AndIf} $1 != 183
  ${AndIf} ${AtLeastWin2000}
    System::Call 'kernel32::SetLastError(i 0)'
    System::Call 'kernel32::CreateMutexA(i 0, i 0, t "Global\WINWDM-Kit-Setup-All") i .r0 ?e'
    Pop $1
    !insertmacro RedistHeld
  ${EndIf}
  ${If} $0 == 0
  ${OrIf} $1 == 183
    Push "Could not acquire the kit mutex (handle=$0, error=$1)"
    Call ${prefix}AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Another RDC WinWDM Setup or Uninstall is running, or Setup could not lock the kit." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
!macroend

; RegOpenKeyExA and RegDeleteValueA return Winerror.h status codes.
; An absent key or value is already removed. Use only KEY_SET_VALUE.
!macro DeleteKitValue key value failure
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 2, *i .r3) i .r2'
  ${If} $2 == 0
    System::Call 'advapi32::RegDeleteValueA(i r3, t "${value}") i .r2'
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
  StrCmp $2 0 +2
  StrCmp $2 2 0 ${failure}
!macroend

; Read a kit value with its status: the value's data in $4, its type in
; $5 and its byte count in $6, $2 the query's status, 13 for a value of
; another type than kind (REG_DWORD 4, REG_SZ 1) or another size. Uses $3
; for the open key (and, once the query is made, its own count).
!macro KitQueryDWORD name
  System::Call 'advapi32::RegQueryValueExA(i r3, t "${name}", i 0, *i .r5, *i .r4, *i 4r6) i .r2'
  ${If} $2 == 0
    ${If} $5 != 4
    ${OrIf} $6 != 4
      StrCpy $2 13
    ${EndIf}
  ${EndIf}
!macroend
; A REG_SZ of the kit's form: its byte count is its length and its
; terminating NUL, no NUL inside it.
!macro KitQueryStr name
  System::Call 'advapi32::RegQueryValueExA(i r3, t "${name}", i 0, *i .r5, t .r4, *i ${NSIS_MAX_STRLEN}r6) i .r2'
  ${If} $2 == 0
    StrLen $3 $4
    IntOp $3 $3 + 1
    ${If} $5 != 1
    ${OrIf} $6 != $3
      StrCpy $2 13
    ${EndIf}
  ${EndIf}
!macroend

; Reads one value of the record into var: "" when it or its key is not
; there, or when it is not in the kit's form (another type, longer than the
; kit writes); to unreadable when the query fails otherwise (access
; denied), which proves nothing either way. The open and the read are one
; query, so that a read cannot fail after a check of the value succeeded.
; Uses $2 to $7; clears the error flag.
!macro KitReadValue kind var key name unreadable
  StrCpy ${var} ""
  ; A call that does not run leaves no status of its own: none is taken
  ; for success.
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 1, *i .r3) i .r2'
  ${If} $2 == 0
    StrCpy $7 $3
    StrCpy $2 5
    !insertmacro KitQuery${kind} "${name}"
    System::Call 'advapi32::RegCloseKey(i r7)'
  ${EndIf}
  ${If} $2 == 0
    StrCpy ${var} $4
  ${ElseIf} $2 == 13
  ${OrIf} $2 == 234
    StrCpy ${var} ""
  ${ElseIf} $2 != 2
    ClearErrors
    Goto ${unreadable}
  ${EndIf}
  ClearErrors
!macroend

Function un.onInit
  !insertmacro LockKit "un."
  Call un.ReadLevelSystem
  Call un.Winmm95Refuse
  ${If} $LevelSystem == "WIN2000"
  ${OrIf} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
  ${OrIf} $LevelSystem == "WINVISTA"
    Call un.Wdm600NativeMachine
  ${EndIf}
FunctionEnd

!macro RemoveKitDisplay
  DeleteRegValue HKLM "${ARP}" "InstallLocation"
  DeleteRegValue HKLM "${ARP}" "DisplayName"
  DeleteRegValue HKLM "${ARP}" "Publisher"
  DeleteRegValue HKLM "${ARP}" "DisplayVersion"
  DeleteRegValue HKLM "${ARP}" "UninstallString"
  DeleteRegValue HKLM "${ARP}" "DisplayIcon"
!macroend

!macro RemoveKitRecords
  !insertmacro RemoveKitDisplay
  DeleteRegValue HKLM "${ARP}" "HostService"
  DeleteRegValue HKLM "${ARP}" "WdmMaxLevelValue"
  DeleteRegValue HKLM "${ARP}" "WdmMaxLevelWritten"
  DeleteRegValue HKLM "${ARP}" "WdmApproximate"
  DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"
  DeleteRegValue HKLM "${ARP}" "Wdm120Moved"
  DeleteRegValue HKLM "${ARP}" "Wdm600Files"
  DeleteRegValue HKLM "${ARP}" "KmdfRegistrationMissing"
  DeleteRegKey /ifempty HKLM "${ARP}"
!macroend

!macro RestoreWdm95Setting entry previous record saved kind
  ClearErrors
  ${If} ${previous} == ""
    DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "${entry}"
  ${Else}
    WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "${entry}" "${previous}"
  ${EndIf}
  IfErrors 0 +2
    StrCpy $1 1
  ClearErrors
  ${If} ${saved} != ""
    WriteReg${kind} HKLM "${ARP}" "${record}" ${saved}
  ${Else}
    ReadReg${kind} $0 HKLM "${ARP}" "${record}"
    ${IfNot} ${Errors}
      DeleteRegValue HKLM "${ARP}" "${record}"
    ${Else}
      ClearErrors
    ${EndIf}
  ${EndIf}
  IfErrors 0 +2
    StrCpy $1 1
!macroend

Function RestoreWdm95Choice
  StrCpy $1 0
  ${If} $Wdm95ApproxChanged == 1
    !insertmacro RestoreWdm95Setting WdmApproximate $Wdm95ApproxBefore WdmApproximate $Wdm95ApproxRecord DWORD
    StrCpy $Wdm95ApproxChanged ""
  ${EndIf}
  ${If} $Wdm95MaxChanged == 1
    !insertmacro RestoreWdm95Setting WdmMaxLevel $Wdm95MaxBefore WdmMaxLevelValue $Wdm95MaxRecord Str
    StrCpy $Wdm95MaxChanged ""
    ; The receipt's W= line was appended before the entry: it follows the
    ; record put back, so a kept receipt never claims an entry not written.
    ${If} ${FileExists} "$INSTDIR\${DESKTOP_RECEIPT}"
      Push $R0
      StrCpy $R0 "W=$Wdm95MaxRecord"
      Call AppendDesktopReceipt
      Pop $R0
      ${If} ${Errors}
        StrCpy $1 1
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $1 == 1
    MessageBox MB_OK|MB_ICONSTOP "Setup could not restore all previous Windows 95 WDM settings." /SD IDOK
    DetailPrint "Setup could not restore all previous Windows 95 WDM settings."
  ${EndIf}
FunctionEnd

Function un.RemoveWdm95Ceiling
  ReadRegStr $0 HKLM "${ARP}" "WdmMaxLevelValue"
  ReadINIStr $1 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ClearErrors
  StrCmp $0 "" done
  StrCmpS $0 $1 0 done
  DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  done:
FunctionEnd

Function CheckWdm95Choice
  ${If} $LevelSystem != "WIN95"
  ${AndIf} $LevelSystem != "WIN95R2"
    Return
  ${EndIf}
!ifdef L95
  ${If} $Maintenance == 1
    Call CheckUpgrade95Registration
    IfErrors 0 +2
      Call MaintenanceFailed
  ${EndIf}
!endif
  ReadINIStr $Wdm95MaxBefore "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ReadINIStr $Wdm95ApproxBefore "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
  ReadRegStr $Wdm95MaxRecord HKLM "${ARP}" "WdmMaxLevelValue"
  ReadRegDWORD $Wdm95ApproxRecord HKLM "${ARP}" "WdmApproximate"
  ${If} $Wdm95ApproxBefore != ""
  ${AndIf} $Wdm95ApproxBefore != $Approximate
  ${AndIf} $Approximate != ""
    ${If} $Maintenance != 1
    ${OrIf} $Wdm95ApproxBefore != $Wdm95ApproxRecord
      MessageBox MB_OK|MB_ICONSTOP "Setup could not change the existing WdmApproximate setting in SYSTEM.INI." /SD IDOK
      Call MaintenanceFailed
    ${EndIf}
  ${EndIf}
  ${If} $Maintenance != 1
  ${OrIf} $Wdm95MaxBefore != $Wdm95MaxRecord
    Call ReadWdm95Ceiling
    ${If} $0 != ""
    ${AndIf} $0 < $WdmValue
      StrCpy $1 "SYSTEM.INI WdmMaxLevel=$Wdm95MaxBefore limits the selected WDM $Target. Continue and keep this ceiling? The choice will take effect only up to the ceiling."
      MessageBox MB_YESNO|MB_ICONEXCLAMATION|MB_DEFBUTTON2 "$1" /SD IDYES IDYES keep_ceiling
      SetErrorLevel 2
      Abort
      keep_ceiling:
      StrCpy $1 "Kept SYSTEM.INI WdmMaxLevel=$Wdm95MaxBefore. The selected WDM $Target takes effect only up to that ceiling."
      DetailPrint "$1"
      ${If} ${Silent}
        ; Silent Setup has no details page to retain the line.
        ClearErrors
        FileOpen $0 "$TEMP\WINWDM-Setup.log" a
        IfErrors ceiling_log_failed
        FileWrite $0 "$1$\r$\n"
        FileClose $0
        IfErrors ceiling_log_failed
      ${EndIf}
      Goto ceiling_done
      ceiling_log_failed:
        SetErrorLevel 2
        Abort
      ceiling_done:
    ${EndIf}
  ${EndIf}
FunctionEnd

!macro MatchWdm95Ceiling kind index version number label
  ${If} $1 == "${version}"
  ${OrIf} $1 == "${number}"
    StrCpy $0 ${number}
  ${EndIf}
!macroend

; SYSTEM.INI accepts the WDM level names and their hexadecimal forms.
Function ReadWdm95Ceiling
  StrCpy $1 $Wdm95MaxBefore
  trim_left:
    StrCpy $2 $1 1
    StrCmp $2 " " trim_next
    StrCmp $2 "$\t" 0 trim_right
    trim_next:
    StrCpy $1 $1 "" 1
    Goto trim_left
  trim_right:
    StrCpy $2 $1 1 -1
    StrCmp $2 " " trim_last
    StrCmp $2 "$\t" 0 parse
    trim_last:
    StrCpy $1 $1 -1
    Goto trim_right
  parse:
  StrCpy $0 ""
  StrCmp $1 "1.0" 0 +2
    StrCpy $1 "1.00"
  StrCpy $2 $1 2
  ${If} $2 == "0x"
    StrCpy $1 $1 "" 2
    StrLen $2 $1
    IntCmp $2 8 0 0 done
    strip_zero:
      StrCpy $2 $1 1
      StrCmp $2 "0" 0 hex
      StrCpy $1 $1 "" 1
      Goto strip_zero
    hex:
    StrCpy $1 "0x$1"
  ${EndIf}
  !insertmacro WdmLevels MatchWdm95Ceiling
  done:
FunctionEnd

!ifdef KIT_FOLDER_LEVEL
Function CheckKitFolder
  ; Classify the OS before opening any files, registry keys or kit mutex.
  StrCpy $0 0
  System::Call 'kernel32::GetVersion() i .r0'
  IntOp $1 $0 & 0xffff
  IntOp $0 $0 & 0x80000000
  StrCpy $2 ""
  StrCpy $3 ""
  ${If} $0 <> 0
    ${If} $1 = 0x0004
      StrCpy $2 95
      StrCpy $3 "95"
    ${ElseIf} $1 = 0x0a04
    ${OrIf} $1 = 0x5a04
      StrCpy $2 98ME
      StrCpy $3 "98-me"
    ${EndIf}
  ${ElseIf} $1 = 0x0004
    StrCpy $2 NT4
    StrCpy $3 "nt3-4\nt4"
  ${ElseIf} $1 = 0x0a03
  ${OrIf} $1 = 0x3203
  ${OrIf} $1 = 0x3303
    StrCpy $3 "nt3-4"
  ${ElseIf} $1 = 0x0005
    StrCpy $2 NT5X86
    StrCpy $3 "nt-x86"
  ${ElseIf} $1 = 0x0105
  ${OrIf} $1 = 0x0205
    Push $1
    Call Wdm600NativeMachine
    Pop $1
    ${If} $Wdm600Machine == "x86"
      StrCpy $2 NT5X86
      StrCpy $3 "nt-x86"
    ${ElseIf} $1 = 0x0205
    ${AndIf} $Wdm600Machine == "amd64"
      StrCpy $2 NT5X64
!ifndef KIT_NO_AMD64
      StrCpy $3 "nt-x64"
!endif
    ${EndIf}
  ${EndIf}
  StrCmp $2 "${KIT_FOLDER_LEVEL}" accepted
!ifdef KIT_NO_AMD64
  ${If} $2 == "NT5X64"
    MessageBox MB_OK|MB_ICONSTOP "This kit has no Setup for this Windows." /SD IDOK
  ${Else}
!endif
  ${If} $3 == ""
    MessageBox MB_OK|MB_ICONSTOP "This version of Windows has no Setup folder in this kit." /SD IDOK
  ${Else}
    MessageBox MB_OK|MB_ICONSTOP "Run SETUP.EXE from the $3 folder for this version of Windows." /SD IDOK
  ${EndIf}
!ifdef KIT_NO_AMD64
  ${EndIf}
!endif
  SetErrorLevel 2
  Abort
  accepted:
FunctionEnd
!endif

Function .onInit
!ifdef KIT_FOLDER_LEVEL
  Call CheckKitFolder
!endif
  !insertmacro RedistRead
  !insertmacro LockKit ""
  Call DetectLevelSystem
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
  ${OrIf} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    StrCpy $Wdm9x 1
  ${EndIf}
  Call ReadLevelSwitches
  Call NoteFullDefaults
  StrCpy $Target $DefaultWdm
  StrCpy $INSTDIR "$WINDIR\WINWDM"
  Call ReadMaintenance
  Call ApplyWdmRequest
  Call SetWelcomeText
  StrCpy $KmdfNeedsLevel600 0
  Call KmdfReadInstalled
  ${If} $WdmRequested == "6.00"
    Call CheckNativeWdmChoice
  ${EndIf}
  ${If} $Approximate == 1
  ${AndIf} $NativeWdm != ""
    ${If} $WdmNtAddon != 1
    ${OrIf} $WdmRequested != "6.00"
      StrCpy $0 "/WDM120 is unavailable for this native WDM choice"
      Call InvalidLevels
    ${EndIf}
  ${EndIf}
  Call ResolveLevels
  StrCmp $WdmValue "" 0 +3
    StrCpy $0 "Initial WDM choice is unavailable"
    Call InvalidLevels
  Call ConfigureLevelComponents
  Call KmdfConfigure
  Call ApplyFullDefaults
  ; A silent Setup has no route page: the KMDF checks that need no write of
  ; Setup's own run here, before anything is written.
  ${If} ${Silent}
    Call KmdfPreflight
  ${EndIf}
  Call ResolveLevels
  ${If} $WdmRequested != ""
  ${OrIf} ${Silent}
    Call CheckNativeWdmChoice
  ${EndIf}
  StrCmp $WdmValue "" 0 +3
    StrCpy $0 "WDM choice after KMDF configuration is unavailable"
    Call InvalidLevels
  Call ApplyLevelComponents
FunctionEnd

!macro TargetDriver dir extension name
  ${If} $Target == "1.00"
    File /oname=${name} "../build/${dir}/W100.${extension}"
  ${ElseIf} $Target == "1.05"
    File /oname=${name} "../build/${dir}/W105.${extension}"
  ${ElseIf} $Target == "1.10"
    File /oname=${name} "../build/${dir}/W110.${extension}"
  ${Else}
    File /oname=${name} "../build/${dir}/W120.${extension}"
  ${EndIf}
!macroend

; Windows 2000 installed without USB may lack the file the stubs import.
; The installed service pack's cabinet has the matching file if it carries it.
Function PlaceSystemUsbd
  Push $0
  Push $1
  Push $2
  Push $3
  ; IfErrors takes the caller's flag. Restore it after cleanup.
  IfErrors usbd_save_error
  Push "clear"
  Goto usbd_saved
  usbd_save_error:
    Push "set"
  usbd_saved:
  IfFileExists "$SYSDIR\drivers\usbd.sys" usbd_finish
  Call RemoveUsbdScratch
  StrCmp $UsbdScratch "" 0 usbd_missing
  StrCmp $UsbdReserved "" 0 usbd_missing
  ReadRegStr $1 HKLM "Software\Microsoft\Windows\CurrentVersion\Setup" "DriverCachePath"
  StrCmp $1 "" usbd_default_cache
  ExpandEnvStrings $1 $1
  Goto usbd_cache_ready
  usbd_default_cache:
    StrCpy $1 "$WINDIR\Driver Cache"
  usbd_cache_ready:
  ClearErrors
  GetTempFileName $3 "$INSTDIR"
  IfErrors usbd_missing
  StrCpy $UsbdReserved $3
  ; Keep the temporary name reserved while creating the scratch directory.
  IfFileExists "$3.dir" usbd_release_temp
  CreateDirectory "$3.dir"
  IfErrors usbd_release_temp
  StrCpy $UsbdScratch "$3.dir"
  usbd_release_temp:
    ClearErrors
    Delete "$UsbdReserved"
    IfErrors usbd_temp_released
    StrCpy $UsbdReserved ""
  usbd_temp_released:
    StrCmp $UsbdScratch "" usbd_missing
  ClearErrors
  ReadRegDWORD $2 HKLM "SYSTEM\CurrentControlSet\Control\Windows" "CSDVersion"
  IfErrors usbd_rtm
  IntOp $2 $2 >> 8
  IntOp $2 $2 & 0xFF
  StrCmp $2 0 usbd_rtm
  StrCpy $2 "sp$2.cab"
  Goto usbd_i386
  usbd_rtm:
    StrCpy $2 "driver.cab"
  usbd_i386:
    StrCpy $3 "$1\i386\$2"
  usbd_extract:
    IfFileExists "$3" 0 usbd_next
    ClearErrors
    ExecWait '"$SYSDIR\expand.exe" "$3" -F:usbd.sys "$UsbdScratch"' $0
    IfErrors usbd_extract_failed
    StrCmp $0 0 0 usbd_extract_failed
    IfFileExists "$UsbdScratch\usbd.sys" 0 usbd_extract_failed
    ; Rename leaves a system file that appeared during extraction in place.
    ClearErrors
    Rename "$UsbdScratch\usbd.sys" "$SYSDIR\drivers\usbd.sys"
    IfErrors usbd_missing usbd_finish
  usbd_extract_failed:
    Delete "$UsbdScratch\usbd.sys"
    ; A partial file must not carry over to the next cabinet.
    IfFileExists "$UsbdScratch\usbd.sys" usbd_missing
  usbd_next:
    StrCmp $3 "$1\$2" usbd_next_cab
    StrCpy $3 "$1\$2"
    Goto usbd_extract
  usbd_next_cab:
    StrCmp $2 "driver.cab" usbd_missing usbd_rtm
  usbd_missing:
    IfFileExists "$SYSDIR\drivers\usbd.sys" usbd_finish
    MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not place Windows' own USBD.SYS from the Driver Cache (the installed service pack's cab, then driver.cab). WKW120U.SYS and WKW120A.SYS import it and cannot load until USBD.SYS is in System32\Drivers." /SD IDOK
    IfSilent 0 usbd_finish
    Push "USBD.SYS could not be placed from the Driver Cache"
    Call AppendSetupLog
  usbd_finish:
    Call RemoveUsbdScratch
    StrCmp $UsbdScratch "" 0 usbd_retry_cleanup
    StrCmp $UsbdReserved "" usbd_restore_error
  usbd_retry_cleanup:
    Call RemoveUsbdScratch
  usbd_restore_error:
    ClearErrors
    Pop $0
    StrCmp $0 "set" 0 usbd_restore_registers
    SetErrors
  usbd_restore_registers:
    Pop $3
    Pop $2
    Pop $1
    Pop $0
FunctionEnd

Function RemoveUsbdScratch
  ClearErrors
  StrCmp $UsbdScratch "" usbd_remove_reservation
  Delete "$UsbdScratch\usbd.sys"
  ClearErrors
  RMDir "$UsbdScratch"
  IfErrors usbd_scratch_failed
  StrCpy $UsbdScratch ""
  Goto usbd_remove_reservation
  usbd_scratch_failed:
    DetailPrint "USBD.SYS cleanup could not remove scratch directory $UsbdScratch"
    IfSilent 0 usbd_remove_reservation
    Push "USBD.SYS cleanup could not remove scratch directory $UsbdScratch"
    Call AppendSetupLog
  usbd_remove_reservation:
    StrCmp $UsbdReserved "" usbd_cleanup_done
    ClearErrors
    Delete "$UsbdReserved"
    IfErrors usbd_reservation_failed
    StrCpy $UsbdReserved ""
    Goto usbd_cleanup_done
  usbd_reservation_failed:
    DetailPrint "USBD.SYS cleanup could not remove reservation file $UsbdReserved"
    IfSilent 0 usbd_cleanup_done
    Push "USBD.SYS cleanup could not remove reservation file $UsbdReserved"
    Call AppendSetupLog
  usbd_cleanup_done:
FunctionEnd

; Hosted sound on Windows 95 (record 0049, "Windows 95 installation and
; removal"): on unless the user turned it off. A failure leaves the kit
; installed and is reported, except under /SOUND95=on, which asks for it.
; /SOUND95=off turns it off, and later Setups keep it so.
Function Winmm95Enable
  Call Winmm95Switch
  StrCpy $Winmm95Asked 0
  StrCmp $4 0 winmm95_on
  StrCmp $4 2 winmm95_off
  StrCpy $Winmm95Asked 1
  StrCmp $4 3 winmm95_asked_failed
  winmm95_on:
!ifdef L95
  ; A driver that stays on has its replacement queued; the kit's copy alone.
  StrCmp $Winmm95Stays 1 winmm95_laying
  Call Winmm95Refresh
  IfErrors winmm95_copy_held
  ; A repair may find the kit's own copy gone or cut too.
  winmm95_laying:
  SetOutPath "$INSTDIR\AUDIO"
  SetOverwrite try
  ClearErrors
  File "../build/WIN95/WDMWAV16.DRV"
  SetOverwrite on
  IfErrors winmm95_copy_held
  SetOutPath "$INSTDIR"
  StrCmp $Winmm95Stays 1 0 winmm95_turn_on
  Return
  winmm95_turn_on:
!endif
  Call Winmm95TurnOn
  IfErrors winmm95_enable_failed
  ${If} $Winmm95Kept == 1
    Call Winmm95Declined
  ${EndIf}
  ClearErrors
  Return
!ifdef L95
  winmm95_copy_held:
    ; Not refreshed, so not trusted: what is on stays, and nothing is put in
    ; place or published.
    SetOutPath "$INSTDIR"
    Push "Setup: AUDIO\WDMWAV16.DRV could not be replaced. Restart Windows and run Setup again."
    Call AppendSetupLog
    StrCpy $Winmm95Kept 1
    ClearErrors
    StrCmp $Winmm95Asked 1 winmm95_asked_failed
    Return
!endif
  winmm95_enable_failed:
    ; Only what /SOUND95 asked for ends Setup.
    StrCmp $Winmm95Asked 1 winmm95_asked_failed
    StrCpy $Winmm95Kept 1
    Call Winmm95Declined
    ClearErrors
    Return
  winmm95_asked_failed:
    SetErrors
    Return
  winmm95_off:
    Call Winmm95TurnOff
    IfErrors 0 winmm95_off_done
      ; Without the record of the choice Setup fails.
      ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
      StrCmp $0 0 0 winmm95_asked_failed
      SetRebootFlag true
      Push "Setup: the WDM sound driver (WDMWAV16.DRV) could not be turned off completely. Restart Windows and run Setup with /SOUND95=off again."
      Call AppendSetupLog
    winmm95_off_done:
    ClearErrors
FunctionEnd

Function Winmm95Declined
  DetailPrint "RDC WinWDM's sound driver was not turned on. Restart Windows and run Setup again."
  Push "Setup: the WDM sound driver (WDMWAV16.DRV) was not turned on. Restart Windows and run Setup again."
  Call AppendSetupLog
FunctionEnd

; Silent warnings remain available after Setup exits.
Function AppendSetupLog
  Exch $0
  Push $1
  ClearErrors
  FileOpen $1 "$TEMP\WINWDM-SETUP.LOG" a
  IfErrors setup_log_done
  FileSeek $1 0 END
  IfErrors setup_log_close
  FileWrite $1 "$0$\r$\n"
  setup_log_close:
    FileClose $1
  setup_log_done:
    Pop $1
    Pop $0
FunctionEnd

Function SetupCheckpoint
  IfErrors checkpoint_preserve
    Call AppendSetupLog
    ClearErrors
    Return
  checkpoint_preserve:
    Call AppendSetupLog
    SetErrors
FunctionEnd

; The same for the uninstaller, whose KMDF removal reports through it.
Function un.AppendSetupLog
  Exch $0
  Push $1
  ClearErrors
  FileOpen $1 "$TEMP\WINWDM-SETUP.LOG" a
  IfErrors un_setup_log_done
  FileSeek $1 0 END
  IfErrors un_setup_log_close
  FileWrite $1 "$0$\r$\n"
  un_setup_log_close:
    FileClose $1
  un_setup_log_done:
    Pop $1
    Pop $0
FunctionEnd

; First-install state is kept beside the files so a missing registry hive
; does not make a known kit folder look like a foreign directory.
Function ReadDesktopReceipt
  StrCpy $ReceiptVersion ""
  StrCpy $R0 ""
  StrCpy $R1 ""
  StrCpy $R3 ""
  StrCpy $ReceiptWdmMax ""
  ClearErrors
  FileOpen $R2 "$INSTDIR\${DESKTOP_RECEIPT}" r
  IfErrors 0 receipt_open
  IfFileExists "$INSTDIR\${DESKTOP_RECEIPT}" done
  ClearErrors
  FileOpen $R2 "$INSTDIR\DESKTOP.O15" r
  IfErrors done
  receipt_open:
  FileRead $R2 $R0
  FileRead $R2 $R1
  FileRead $R2 $R3
  StrCmpS $R0 "${KIT_VERSION}$\r$\n" receipt_version
  !insertmacro KitEarlier $R0 "$\r$\n" receipt_version
  Goto invalid
  receipt_version:
  StrCmpS $R1 "pending$\r$\n" valid
  StrCmpS $R1 "placed$\r$\n" 0 invalid
  valid:
    StrCpy $ReceiptVersion $R0 -2
    StrCpy $R0 "${KIT_VERSION}$\r$\n"
    ${If} $R3 S== "1$\r$\n"
      StrCpy $R3 1
    ${Else}
      StrCpy $R3 ""
    ${EndIf}
  next:
    ClearErrors
    FileRead $R2 $R4
    IfErrors close
    StrCpy $R5 $R4 2 -2
    StrCmpS $R5 "$\r$\n" 0 next
    StrCpy $R5 $R4 2
    StrCpy $R4 $R4 -2 2
    ${If} $R5 S== "P="
      ${If} $R4 S== "pending"
      ${OrIf} $R4 S== "placed"
        StrCpy $R1 "$R4$\r$\n"
      ${EndIf}
    ${ElseIf} $R5 S== "W="
      StrCpy $ReceiptWdmMax $R4
    ${EndIf}
    Goto next
  invalid:
    StrCpy $R0 ""
    StrCpy $R1 ""
    StrCpy $R3 ""
  close:
    FileClose $R2
  done:
    ClearErrors
FunctionEnd

; The receipt is the last file to move. Keep its ownership marks across
; repairs and avoid replacing it during repeated maintenance.
Function PublishDesktopReceipt
  Call ReadDesktopReceipt
  ${If} $Maintenance == 1
    ${If} $R3 == "1"
      StrCpy $RecoveredHost 1
    ${Else}
      ReadRegStr $RecoveredHost HKLM "${ARP}" "HostService"
    ${EndIf}
  ${EndIf}
  ${If} $UpgradeReceiptWdm != ""
    StrCpy $ReceiptWdmMax $UpgradeReceiptWdm
  ${EndIf}
  StrCpy $UpgradeLive "$INSTDIR\${DESKTOP_RECEIPT}"
  StrCpy $UpgradeStage "$INSTDIR\DESKTOP.N16"
  StrCpy $UpgradeHeld "$INSTDIR\DESKTOP.O15"
  ClearErrors
  Delete "$UpgradeStage"
  IfErrors failed
  FileOpen $R2 "$UpgradeStage" w
  IfErrors failed
  FileWrite $R2 "${KIT_VERSION}$\r$\nplaced$\r$\n$RecoveredHost$\r$\n"
  IfErrors close_failed
  ${If} $ReceiptWdmMax != ""
    FileWrite $R2 "W=$ReceiptWdmMax$\r$\n"
    IfErrors close_failed
  ${EndIf}
  FileClose $R2
  !insertmacro FlushSetupPath "$UpgradeStage" failed
  Call UpgradePublishFile
  Return
  close_failed:
    FileClose $R2
  failed:
    SetErrors
FunctionEnd

; $R0 is the phase. A third line of 1 records ownership of WDMHOST.
Function WriteDesktopReceipt
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Push $R0
    Call ReadDesktopReceipt
    StrCpy $R2 $R0
    Pop $R0
    ${If} $R2 != ""
    ${AndIf} $ReceiptVersion == "${KIT_VERSION}"
      StrCpy $R0 "P=$R0"
      Call AppendDesktopReceipt
      Return
    ${EndIf}
  ${EndIf}
  ClearErrors
  FileOpen $R2 "$INSTDIR\${DESKTOP_RECEIPT}" w
  IfErrors failed
  StrCpy $R4 "${KIT_VERSION}"
  ${If} $UpgradeFrom != ""
    StrCpy $R4 $UpgradeFrom
  ${EndIf}
  FileWrite $R2 "$R4$\r$\n$R0$\r$\n$RecoveredHost$\r$\n"
  IfErrors close_failed
  FileClose $R2
  Return
  close_failed:
    FileClose $R2
  failed:
    SetErrors
FunctionEnd

; Keep earlier ownership entries while appending a phase or new marker.
; A blank line separates this entry from any interrupted append.
Function AppendDesktopReceipt
  Push $R2
  Push $2
  Push $3
  ClearErrors
  ${IfNot} ${FileExists} "$INSTDIR\${DESKTOP_RECEIPT}"
    FileOpen $R2 "$INSTDIR\${DESKTOP_RECEIPT}" w
    IfErrors failed
    FileWrite $R2 "${KIT_VERSION}$\r$\nplaced$\r$\n$\r$\n"
    IfErrors close_failed
  ${Else}
    FileOpen $R2 "$INSTDIR\${DESKTOP_RECEIPT}" a
    IfErrors failed
  ${EndIf}
  FileSeek $R2 0 END
  IfErrors close_failed
  FileWrite $R2 "$\n$\r$\n$R0$\r$\n"
  IfErrors close_failed
  FileClose $R2
  !insertmacro FlushSetupPath "$INSTDIR\${DESKTOP_RECEIPT}" failed
  Goto done
  close_failed:
    FileClose $R2
  failed:
    SetErrors
  done:
    Pop $3
    Pop $2
    Pop $R2
FunctionEnd

; The receipt may restore a missing record only for the live text it owns.
Function RestoreDesktopReceiptMarks
  ClearErrors
  ${If} $RepairInstall == ""
    Return
  ${EndIf}
  ${If} $LevelSystem != "WIN95"
  ${AndIf} $LevelSystem != "WIN95R2"
    Return
  ${EndIf}
  ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ReadRegStr $1 HKLM "${ARP}" "WdmMaxLevelValue"
  ${If} $1 == ""
  ${AndIf} $0 != ""
  ${AndIf} $0 S== $ReceiptWdmMax
    ClearErrors
    WriteRegStr HKLM "${ARP}" "WdmMaxLevelValue" "$0"
    IfErrors failed
  ${EndIf}
  ClearErrors
  Return
  failed:
    SetErrors
FunctionEnd

; Compare only installer-supplied witnesses. Never run the retained EXE.
; $5 and $6 are file names. Return 1 in $0 for identical nonempty files.
Function SameSetupFile
  StrCpy $0 0
  ClearErrors
  FileOpen $1 $5 r
  IfErrors done
  FileOpen $2 $6 r
  IfErrors close_first
  FileSeek $1 0 END $3
  FileSeek $2 0 END $4
  IfErrors close_both
  StrCmp $3 0 close_both
  StrCmp $3 $4 0 close_both
  FileSeek $1 0 SET
  FileSeek $2 0 SET
  next_byte:
    FileReadByte $1 $7
    FileReadByte $2 $8
    IfErrors close_both
    StrCmp $7 $8 0 close_both
    IntOp $3 $3 - 1
    StrCmp $3 0 0 next_byte
    StrCpy $0 1
  close_both:
    FileClose $2
  close_first:
    FileClose $1
  done:
FunctionEnd

!macro LegacySetupWitness dir ext
  StrCpy $5 "$INSTDIR\WINWDM.${ext}"
  File "../build/${dir}/W100.${ext}"
  File "../build/${dir}/W105.${ext}"
  File "../build/${dir}/W110.${ext}"
  File "../build/${dir}/W120.${ext}"
  IfErrors witness_failed
  StrCpy $6 "$PLUGINSDIR\W100.${ext}"
  Call SameSetupFile
  StrCmp $0 1 witness_done
  StrCpy $6 "$PLUGINSDIR\W105.${ext}"
  Call SameSetupFile
  StrCmp $0 1 witness_done
  StrCpy $6 "$PLUGINSDIR\W110.${ext}"
  Call SameSetupFile
  StrCmp $0 1 witness_done
  StrCpy $6 "$PLUGINSDIR\W120.${ext}"
  Call SameSetupFile
!macroend

; Read the stored shortcut target without resolving it or starting it.
; $R0 is the old shortcut and $R1 is the expected installed target.
Function RetireOwnedShortcut
  IfFileExists "$R0" 0 done
  StrCpy $0 -1
  System::Call 'ole32::CoInitialize(p 0) i .r0'
  IntCmp $0 0 initialized done initialized
  initialized:
    StrCpy $2 0
    ; CLSID_ShellLink and IID_IShellLinkA (ShlGuid.h).
    System::Call 'ole32::CoCreateInstance(g "{00021401-0000-0000-C000-000000000046}", p 0, i 1, g "{000214EE-0000-0000-C000-000000000046}", *p .r2) i .r0'
    StrCmp $0 0 0 uninitialize
    ; QueryInterface(IID_IPersistFile), then IPersistFile::Load(STGM_READ).
    StrCpy $3 0
    System::Call '$2->0(g "{0000010B-0000-0000-C000-000000000046}", *p .r3) i .r0'
    StrCmp $0 0 0 release_link
    System::Call '$3->5(w R0, i 0) i .r0'
    StrCmp $0 0 0 release_file
    StrCpy $4 ""
    ; IShellLinkA::GetPath(SLGP_RAWPATH).
    System::Call '$2->3(t .r4, i ${NSIS_MAX_STRLEN}, p 0, i 4) i .r0'
    StrCmp $0 0 0 release_file
    StrCmp $4 $R1 owned
    ClearErrors
    GetFullPathName /SHORT $5 "$4"
    IfErrors release_file
    GetFullPathName /SHORT $6 "$R1"
    IfErrors release_file
    StrCmp $5 $6 0 release_file
  owned:
    Delete "$R0"
  release_file:
    System::Call '$3->2()'
  release_link:
    System::Call '$2->2()'
  uninitialize:
    System::Call 'ole32::CoUninitialize()'
  done:
    ClearErrors
FunctionEnd

Function RetireLegacyStartMenu
  ClearErrors
  GetFullPathName /SHORT $R2 "$SMPROGRAMS"
  IfErrors done
  SetShellVarContext all
  GetFullPathName /SHORT $R3 "$SMPROGRAMS"
  IfErrors done
  StrCmp $R2 $R3 done
  StrCpy $R0 "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk"
  StrCpy $R1 "$INSTDIR\INFO.EXE"
  Call RetireOwnedShortcut
  StrCpy $R0 "$SMPROGRAMS\RDC WinWDM\RDC INF Converter.lnk"
  StrCpy $R1 "$INSTDIR\INFCONV.EXE"
  Call RetireOwnedShortcut
  RMDir "$SMPROGRAMS\RDC WinWDM"
  done:
    SetShellVarContext current
    ClearErrors
FunctionEnd

Function CheckLegacySetup
  StrCpy $0 0
  IfFileExists "$INSTDIR\UNINST.EXE" 0 done
  StrCmp $NativeWdm "" 0 done
  InitPluginsDir
  Push $OUTDIR
  ClearErrors
  SetOutPath "$PLUGINSDIR"
  IfErrors witness_failed
  ${If} ${IsNT}
    IfFileExists "$INSTDIR\NTSVC.EXE" 0 witness_done
!ifdef LNT4
    !insertmacro LegacySetupWitness NT3 SYS
!endif
  ${Else}
!ifdef L95
    !insertmacro LegacySetupWitness . 386
!endif
  ${EndIf}
    Goto witness_done
  witness_failed:
    StrCpy $0 0
  witness_done:
    Pop $9
    ClearErrors
    SetOutPath "$9"
    IfErrors 0 done
      StrCpy $0 0
  done:
FunctionEnd

Function NotifyRepair
  StrCpy $0 "The kit's installation is incomplete. Setup will repair it in $INSTDIR."
  DetailPrint "$0"
  ${If} ${Silent}
    ClearErrors
    FileOpen $2 "$TEMP\WINWDM-Setup.log" a
    IfErrors +4
      FileSeek $2 0 END
      FileWrite $2 "$0$\r$\n"
      FileClose $2
    ClearErrors
  ${EndIf}
  MessageBox MB_OK|MB_ICONEXCLAMATION "$0" /SD IDOK
FunctionEnd

!ifdef L95
; A previous uninstall can leave an unverified legacy extraction behind, and
; v1.5's uninstaller does not know the second name an upgrade gave the
; VxD. Allow a fresh install only when nothing else is in the folder.
Function OnlyLegacyCngStage
  Push $1
  Push $2
  Push $3
  Push $4
  StrCpy $0 0
  ; WIN32_FIND_DATAA (minwinbase.h), including room for the obsolete fields.
  System::Alloc 332
  Pop $3
  StrCmp $3 0 done
  System::Call 'kernel32::FindFirstFileA(t "$INSTDIR\*", p r3) p .r1'
  StrCmp $1 -1 free
  next:
    IntOp $4 $3 + 44 ; cFileName
    System::Call 'kernel32::lstrcpynA(t .r2, p r4, i 260)'
    StrCmp $2 "." advance
    StrCmp $2 ".." advance
    StrCmp $2 "RDCCNG.NEW" leftover
    StrCmp $2 "WINWDMB.386" 0 blocked
  leftover:
    System::Call 'kernel32::GetFileAttributesA(t "$INSTDIR\$2") i .r2'
    StrCmp $2 -1 blocked
    IntOp $2 $2 & 0x410
    StrCmp $2 0 0 blocked
    StrCpy $0 1
  advance:
    System::Call 'kernel32::FindNextFileA(p r1, p r3) i .r2 ?e'
    Pop $4
    StrCmp $2 0 0 next
    StrCmp $4 18 close ; ERROR_NO_MORE_FILES
  blocked:
    StrCpy $0 0
  close:
    System::Call 'kernel32::FindClose(p r1)'
  free:
    System::Free $3
  done:
  ClearErrors
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!endif

; A kit that carries the own KMDF of Windows 95, 98 FE, SE or Me (KMDF_OWN_95
; and KMDF_OWN_98, defined with the payloads below).
!ifdef KMDF_OWN_PAIR
  !ifdef L95 | L98ME
    !define KMDF_OWN_9X
  !endif
!endif
; $0 is the first name in a kit folder that has no receipt, or "": Setup's own
; VxDs under the names of a stage (.N16) or of one given up (.O15 on), which
; an uninstall leaves when the drive was not flushed, do not count.
Function KitFolderTaken
  Push $1
  Push $2
  FindFirst $2 $0 "$INSTDIR\*.*"
  taken_next:
    StrCmp $0 "" taken_end
    StrCmp $0 "." taken_step
    StrCmp $0 ".." taken_step
    StrCpy $1 $0 2 -4
    StrCmp $1 ".N" taken_look
    StrCmp $1 ".O" 0 taken_end
    taken_look:
    StrCpy $1 "$INSTDIR\$0"
    Call IsVxd
    StrCmp $1 1 0 taken_end
  taken_step:
    FindNext $2 $0
    Goto taken_next
  taken_end:
  FindClose $2
  ClearErrors
  Pop $2
  Pop $1
FunctionEnd
Function CheckInstallDestination
  ${If} $RepairInstall != 1
    StrCpy $INSTDIR "$WINDIR\WINWDM"
    ReadRegStr $0 HKLM "${ARP}" "UninstallString"
    StrCmp $0 "" +4
      Push "Setup aborted: An uninstall entry for this kit already exists."
      Call AppendSetupLog
      Abort "An uninstall entry for this kit already exists."
    ${DirState} "$INSTDIR" $0
    ${If} $0 == 1
      Call ReadDesktopReceipt
      StrCmpS $R0 "${KIT_VERSION}$\r$\n" found_receipt
      Call CheckLegacySetup
      StrCmp $0 1 recover
!ifdef L95
      Call OnlyLegacyCngStage
      StrCmp $0 1 destination_ready
!endif
!ifdef KMDF_OWN_9X
      ; What an uninstall of the own KMDF left and recorded.
      Call Kmdf98LeftOnly
      StrCmp $0 1 destination_ready
      ; And a folder with Microsoft's pair of an earlier kit (record 0180).
      Call KmdfLegacyFolderOnly
      StrCmp $0 1 destination_ready
!endif
      Call KitFolderTaken
      StrCmp $0 "" destination_free
      Push "Setup aborted: $INSTDIR is not empty: $0 is in it."
      Call AppendSetupLog
      MessageBox MB_OK|MB_ICONSTOP "$INSTDIR is not empty: $0 is in it. Remove the installed RDC WinWDM first, or move the file away. Then run Setup again." /SD IDOK
      Abort
      found_receipt:
        ${If} $ReceiptVersion != ""
        ${AndIf} $ReceiptVersion != "${KIT_VERSION}"
          StrCpy $UpgradeFrom $ReceiptVersion
        ${EndIf}
        StrCpy $RecoveredHost $R3
      recover:
        StrCpy $RepairInstall 2
    ${EndIf}
  ${EndIf}
  destination_free:
!ifdef L95 | KMDF_OWN_9X
  destination_ready:
!endif
  IfFileExists "$DESKTOP\WINWDM Info.lnk" 0 +4
    Push "Setup aborted: A WINWDM Info desktop shortcut already exists."
    Call AppendSetupLog
    Abort "A WINWDM Info desktop shortcut already exists."
  ${If} $RepairInstall == ""
    IfFileExists "$DESKTOP\RDC WinWDM Info.lnk" 0 +4
      Push "Setup aborted: An RDC WinWDM Info desktop shortcut already exists."
      Call AppendSetupLog
      Abort "An RDC WinWDM Info desktop shortcut already exists."
  ${EndIf}
  StrCmp $NativeWdm "" 0 done
  ${If} ${IsNT}
    ReadRegStr $0 HKLM "${KITKEY}" "ImagePath"
    StrCmp $0 "" check_host
    StrCmp $RepairInstall "" collision
    StrCmp $0 "\SystemRoot\WINWDM\WINWDM.SYS" 0 collision
    StrCpy $KeptBaseRegistration 1
    check_host:
    Call HostServiceImage
    StrCmp $0 "${HOST_IMAGE}" done
      StrCpy $RecoveredHost ""
  ${Else}
    !insertmacro KitReadValue Str $0 "${VXD}" "StaticVxD" collision
    StrCmp $2 2 done
    StrCmp $2 0 0 collision
    StrCmp $RepairInstall "" collision
    StrCmp $0 "$INSTDIR\WINWDM.386" registered_vxd
    StrCmp $0 "$INSTDIR\WINWDMB.386" 0 collision
    registered_vxd:
    StrCpy $KeptBaseRegistration 1
  ${EndIf}
  done:
    Return
  collision:
    SetErrorLevel 2
    Push "Setup aborted: A driver registration for the kit's service name is already present."
    Call AppendSetupLog
    Abort "A driver registration for the kit's service name is already present."
FunctionEnd

Section "-WINWDM base"
  StrCpy $BaseInstallError "Setup could not install the driver or register the kit."
  Call KmdfUpdateLevel600
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $Wdm9x == 1
  ${AndIf} $WdmRequested == ""
  ${AndIf} $WdmLevelPageChoice != 1
  ${AndIf} $Target != "6.00"
    ; Record 0146: the 98-family own route raises the level as on XP.
    Call ResolveLevels
    Call ApplyLevelComponents
  ${EndIf}
  ${If} $KmdfNeedsLevel600 == 1
  ${AndIf} $WdmNtAddon == 1
    Call ResolveLevels
    StrCmp $WdmValue "" 0 +3
      StrCpy $0 "KMDF-dependent WDM choice at section entry is unavailable"
      Call InvalidLevels
    Call ApplyLevelComponents
  ${ElseIf} $KmdfNeedsLevel600 == 2
  ${OrIf} $KmdfNeedsLevel600 == 3
    ; Microsoft's KMDF on NT 4.0 (record 0086, section 5).
    Call ResolveLevels
    StrCmp $WdmValue "" 0 +3
      StrCpy $0 "WDM 6.00 for Microsoft's KMDF is unavailable"
      Call InvalidLevels
    Call ApplyLevelComponents
    Push "KMDF: Microsoft's framework on Windows NT 4.0 needs WDM 6.00; WDM 6.00 (WdmApproximate 2) chosen."
    Call AppendSetupLog
    DetailPrint "Microsoft's KMDF on Windows NT 4.0 needs WDM 6.00: WDM 6.00 selected."
  ${EndIf}
  Call CheckNativeWdmChoice
  ; Destination validation establishes repair ownership before preflight.
  ; With no add-on every system, the 98 family too, still places the kit's
  ; base tools: HOSTCTL.EXE (record 0145), RDC INF Converter (record 0111,
  ; section 14) and Info (record 0170) at the kit root.
  ${If} $Maintenance != 1
    Call PlanNativeAddon
    Call CheckInstallDestination
  ${EndIf}
  Call PreflightWindows7
  ${If} $Maintenance == 1
  ${OrIf} $RepairInstall != ""
    !insertmacro CloseInfo
    IfFileExists "$INSTDIR\INFO.EXE" 0 info_replaceable
    StrCpy $0 20
    info_try_open:
    ClearErrors
    FileOpen $1 "$INSTDIR\INFO.EXE" a
    IfErrors 0 info_opened
    IntOp $0 $0 - 1
    StrCmp $0 0 info_locked
    Sleep 250
    Goto info_try_open
    info_opened:
    FileClose $1
    Goto info_replaceable
    info_locked:
      Push "Setup aborted: Close RDC WinWDM Info and run Setup again."
      Call AppendSetupLog
      SetErrorLevel 2
      Call RedistBusy
      Abort "Close RDC WinWDM Info and run Setup again."
    info_replaceable:
  ${EndIf}
!ifdef L95 | LNT4
  ${If} $Target == "6.00"
    Call Wdm600CngPath
    Call Wdm600CngPreflight
    ${If} ${Errors}
      SetErrorLevel 2
      Abort
    ${EndIf}
  ${EndIf}
!endif
  ; Before the first write: a KMDF install refuses a drive-root kit folder.
  Call KmdfCheckDestination
  Call CheckWdm95Choice
  ${If} $AdoptLegacyKit == 1
    ; An adopted pre-maintenance kit keeps its earlier level restriction.
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; Checked whatever the current value: an earlier image under value 2
      ; (set by hand) drops it at boot as well.
      ${If} $Approximate == 2
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        ${If} $0 != 1
          SetErrorLevel 2
          MessageBox MB_OK|MB_ICONSTOP "The installed WINWDM.386 comes from an earlier kit and does not offer WDM 6.00. Nothing was changed. Remove the kit and install this one to use WDM 6.00." /SD IDOK
          Abort
        ${EndIf}
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} $UpgradeFrom != ""
    ${If} ${IsWinNT4}
    ${AndIf} $RepairInstall == ""
      StrCpy $BaseOperation "verify the installed WdmKit service"
      ; The service manager stores this path as REG_EXPAND_SZ.
      ReadRegStr $0 HKLM "${KITKEY}" "ImagePath"
      StrCmp $0 "\SystemRoot\WINWDM\WINWDM.SYS" 0 maintenance_failed
    ${EndIf}
    Call PreflightUpgrade
    Push "Setup: upgrading RDC WinWDM $UpgradeFrom to ${KIT_VERSION}."
    Call AppendSetupLog
  ${EndIf}
!ifdef LNT4
  ; Before the first write, also in a repair.
  ${If} ${IsWinNT4}
    ${If} $Maintenance == 1
    ${OrIf} $RepairInstall != ""
      Call CheckSystemNames
      IfErrors maintenance_failed
    ${EndIf}
  ${EndIf}
!endif
!ifdef KMDF_OWN_9X
  ; An earlier kit's Microsoft KMDF pair: the last stop before the first
  ; write (record 0180, section 3.3).
  Call Kmdf98Is9x
  ${If} $0 == 1
    Call KmdfLegacyGate
  ${EndIf}
!endif
  ; The last step that changes nothing, but for what a cut run left of the
  ; converter: whether it is there to be installed.
  Call ConverterFind
  ; 98/Me maintenance puts the supplement back (Recover98Supplement) after
  ; the checks that write nothing and before any step that can abort.
  ${If} $Maintenance == 1
  ${AndIf} $Wdm9x == 1
  ${AndIf} $InstalledWdm120 == 1
    Call Recover98Supplement
  ${EndIf}
  ${If} $Maintenance == 1
  ${OrIf} $RepairInstall != ""
    Call UpgradeUninstaller
    IfErrors maintenance_failed
  ${EndIf}
!ifdef KMDF_OWN_9X
  ; The choice to go without KMDF over that pair is recorded once this kit's
  ; uninstaller, which knows it, is in place (records 0177 and 0180).
  Call Kmdf98Is9x
  ${If} $0 == 1
    Call KmdfLegacyOptOut
  ${EndIf}
!endif
!ifdef L95
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ; A presentation that cannot be retired now, a stream of it still open,
    ; would leave the earlier driver beside the new VxD: nothing is switched
    ; then, and the next run of Setup does both.
    StrCpy $Winmm95WasOn 0
    ${If} $UpgradeFrom != ""
      StrCpy $BaseOperation "retire the WinMM presentation"
      InitPluginsDir
      ; The flag may still be set by an earlier step that went on.
      ClearErrors
      File "/oname=$PLUGINSDIR\WDMWAV16.DRV" "../build/WIN95/WDMWAV16.DRV"
      IfErrors maintenance_failed
      Call Winmm95Withdraw
      IfErrors maintenance_failed
    ${EndIf}
    ${If} $Maintenance == 1
    ${OrIf} $KeptBaseRegistration == 1
      Call Upgrade95Vxd
      ${If} ${Errors}
        ; Not switched: the earlier driver goes on with the earlier VxD, so
        ; nothing is to replace it at the next start.
        ReadRegStr $0 HKLM "${VXD}" "StaticVxD"
        ${If} $Winmm95WasOn == 1
        ${AndIf} $0 == $Upgrade95Active
          WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1
        ${EndIf}
        ; Only where the registration still names the earlier VxD: a failed
        ; flush can leave this kit's named, and then its driver comes too.
        ${If} $Winmm95Stays == 1
        ${AndIf} $0 == $Upgrade95Active
          Call Winmm95Unqueue
        ${EndIf}
        Goto maintenance_failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
!endif
  ${If} $Maintenance == 1
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      StrCpy $BaseOperation "install WinMM registration"
      Call Winmm95Enable
      IfErrors maintenance_failed
!ifdef L95
      ${If} $UpgradeFrom != ""
        StrCpy $BaseOperation "replace the WinMM driver"
        Call Winmm95Paired
        IfErrors maintenance_failed
      ${EndIf}
!endif
      ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
      ${If} $0 == 1
      ${AndIf} $Winmm95Kept == 0
        StrCpy $BaseOperation "commit WinMM registration"
        Call Winmm95Commit
        IfErrors 0 +2
          Call MaintenanceFailed
      ${ElseIf} $AdoptLegacyKit == 1
      ${AndIf} $Winmm95Kept != 1
        Call Winmm95RemoveMedia
        IfErrors 0 +2
          Call MaintenanceFailed
        Call Winmm95Aliases
        IfErrors 0 +2
          Call MaintenanceFailed
      ${EndIf}
    ${EndIf}
    ; Repair the tools on this path as well as on a fresh native add-on.
    ${If} $WdmNtAddon == 1
      Call RefreshWdmSetupTools
      IfErrors 0 +2
        Call MaintenanceFailed
    ${EndIf}
    Call RefreshDesktopTools
    IfErrors maintenance_failed
    Call RefreshKitDrivers
    IfErrors maintenance_failed
    StrCpy $BaseOperation "create the Start menu items"
    ${If} ${IsNT}
      SetShellVarContext all
    ${Else}
      SetShellVarContext current
    ${EndIf}
    ClearErrors
    CreateDirectory "$SMPROGRAMS\RDC WinWDM"
    CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk" "$INSTDIR\INFO.EXE" "" "$INSTDIR\INFO.EXE" 0
    !insertmacro ConverterShortcut
    SetShellVarContext current
    IfErrors 0 +2
      Call MaintenanceFailed
    ${IfNot} ${IsNT}
      Call RetireLegacyStartMenu
    ${EndIf}
!ifdef LNT4
    ${If} ${IsWinNT4}
    ${AndIf} $UpgradeFrom != ""
      Call AudioRefreshWave
      IfErrors maintenance_failed
    ${EndIf}
    ${If} ${IsWinNT4}
      Call AudioConnectSound
    ${EndIf}
!endif
!ifdef L95 | LNT4
    Call AudioSave
    IfErrors maintenance_failed
!endif
    Call RemoveDeselectedComponents
    Goto finished
  ${EndIf}
  ${If} $RepairInstall == 1
    Call NotifyRepair
  ${EndIf}
  StrCpy $BaseOperation "restore receipt ownership records"
  Call RestoreDesktopReceiptMarks
  IfErrors failed
  ClearErrors
  StrCpy $BaseOperation "create the kit directory"
  SetOutPath "$INSTDIR"
  IfErrors failed
  ; Leave a durable receipt even if the payload copy is interrupted.
  ${If} $UpgradeFrom == ""
    StrCpy $BaseOperation "write DESKTOP.VER (pending)"
    StrCpy $R0 pending
    Call WriteDesktopReceipt
    IfErrors failed
  ${EndIf}
  ${If} ${IsNT}
    StrCpy $BaseOperation "flush volume $INSTDIR"
    !insertmacro FlushSetupVolume "$INSTDIR" flush_failed
  ${ElseIf} $UpgradeFrom == ""
    StrCpy $BaseOperation "flush path $INSTDIR\${DESKTOP_RECEIPT}"
    !insertmacro FlushSetupPath "$INSTDIR\${DESKTOP_RECEIPT}" flush_failed
  ${EndIf}
  ${If} $UpgradeFrom != ""
    Call RefreshDesktopTools
    IfErrors failed
    ; Before the files below are laid again: the kit's old copy tells whose
    ; the one in the system's folder is.
    Call RefreshKitDrivers
    IfErrors failed
  ${Else}
    StrCpy $BaseOperation "extract base kit files"
    File "../build/HOSTCTL.EXE"
    IfErrors failed
    ; RDC INF Converter on every system, one x86 image each, run under WOW64
    ; on x64 (design record 0111, sections 2 and 14), from beside Setup.
    Call ConverterPlace
    IfErrors failed
    File "../build/NT3/INFO.EXE"
    IfErrors failed
  ${EndIf}
  ${If} $NativeWdm != ""
    ${If} $WdmNtAddon == 1
      SetOutPath "$INSTDIR\HOST"
      IfErrors failed
      ${If} $UpgradeFrom != ""
        Call RefreshWdmSetupTools
      ${Else}
        File "../build/HOSTCTL.EXE"
      ${EndIf}
      IfErrors failed
      SetOutPath "$INSTDIR"
      IfErrors failed
    ${EndIf}
  ${ElseIf} ${IsNT}
    ; The WDM driver host and its tools; HOSTCTL installs hosted drivers. An
    ; upgrade that repairs has them from RefreshKitDrivers, each moved into
    ; place whole: none is extracted over again.
    ${If} $UpgradeFrom != ""
      SetOutPath "$INSTDIR\HOST"
      IfErrors failed
    ${Else}
      ${If} $KeptBaseRegistration != 1
      ${OrIfNot} ${FileExists} "$INSTDIR\WINWDM.SYS"
!ifdef LNT4
        !insertmacro TargetDriver NT3 SYS WINWDM.SYS
!endif
        IfErrors failed
        StrCpy $BaseDriverWritten 1
      ${EndIf}
!ifdef LNT4
      File "../build/NT3/NTSVC.EXE"
!endif
      IfErrors failed
      SetOutPath "$INSTDIR\HOST"
      IfErrors failed
!ifdef LNT4
      File "../build/WDMHOST.SYS"
!endif
      File "../build/HOSTCTL.EXE"
      IfErrors failed
!ifdef LNT4
      File "../build/WDMWAVE.DLL"
!endif
!ifdef LNT4
      File "../build/WAVETEST.EXE"
!endif
      ; The stream class library: HOSTCTL install puts it in System32\Drivers
      ; for a hosted driver that imports it, where none is there.
!ifdef LNT4
      File "../build/STREAM.SYS"
!endif
      IfErrors failed
    ${EndIf}
    SetOutPath "$INSTDIR"
    IfErrors failed
  ${Else}
    ${If} $KeptBaseRegistration != 1
!ifdef L95
      !insertmacro TargetDriver . 386 WINWDM.N16
!endif
      StrCpy $BaseDriverWritten 1
    ${EndIf}
    ; (An upgrade that repairs has the class drivers from RefreshKitDrivers.)
    ${If} $UpgradeFrom == ""
      ; The Windows 95 PortCls library, found by WINWDM.386 in its own folder.
!ifdef L95
      File "../build/WIN95/PORTCLS.SYS"
!endif
      IfErrors failed
      ; The stream class library, found by WINWDM.386 in its own folder.
!ifdef L95
      File "../build/STREAM.SYS"
!endif
      IfErrors failed
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ${If} $UpgradeFrom == ""
!ifdef L95
        File "../build/WIN95/KS.SYS"
!endif
      ${EndIf}
      IfErrors failed
      ${If} $UpgradeFrom == ""
        ; What is on is noted as the kit's while the copy it came from is there.
        Call Winmm95Refresh
        IfErrors 0 winmm95_lay
          ; An earlier copy stays, for Winmm95Enable to report.
          IfFileExists "$INSTDIR\AUDIO\WDMWAV16.DRV" winmm95_laid
        winmm95_lay:
        SetOutPath "$INSTDIR\AUDIO"
        IfErrors failed
!ifdef L95
        File "../build/WIN95/WDMWAV16.DRV"
!endif
        IfErrors failed
        SetOutPath "$INSTDIR"
        IfErrors failed
        winmm95_laid:
        ClearErrors
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ClearErrors
  ${If} $RepairInstall == ""
    Call UpgradeUninstaller
    IfErrors failed
  ${EndIf}
  ${If} ${IsNT}
    StrCpy $BaseOperation "flush volume $INSTDIR"
    !insertmacro FlushSetupVolume "$INSTDIR" flush_failed
  ${Else}
    StrCpy $BaseOperation "flush path $INSTDIR\UNINST.EXE"
    !insertmacro FlushSetupPath "$INSTDIR\UNINST.EXE" flush_failed
    StrCpy $BaseOperation "flush path $INSTDIR\INFO.EXE"
    !insertmacro FlushSetupPath "$INSTDIR\INFO.EXE" flush_failed
    ${If} $NativeWdm == ""
      ${If} $BaseDriverWritten == 1
        StrCpy $BaseOperation "place $INSTDIR\WINWDM.386"
        Push "$INSTDIR\WINWDM"
        Push "386"
        Call PlaceVxd
        IfErrors flush_failed
      ${EndIf}
      StrCpy $BaseOperation "flush path $INSTDIR\PORTCLS.SYS"
      !insertmacro FlushSetupPath "$INSTDIR\PORTCLS.SYS" flush_failed
      StrCpy $BaseOperation "flush path $INSTDIR\STREAM.SYS"
      !insertmacro FlushSetupPath "$INSTDIR\STREAM.SYS" flush_failed
      ${If} $LevelSystem == "WIN95"
      ${OrIf} $LevelSystem == "WIN95R2"
        StrCpy $BaseOperation "flush path $INSTDIR\KS.SYS"
        !insertmacro FlushSetupPath "$INSTDIR\KS.SYS" flush_failed
        StrCpy $BaseOperation "flush path $INSTDIR\AUDIO\WDMWAV16.DRV"
        !insertmacro FlushSetupPath "$INSTDIR\AUDIO\WDMWAV16.DRV" flush_failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
!ifdef L95 | LNT4
  ; Keep the pending receipt on a CNG error so a retry can resume placement.
  ; A fresh install can publish WDM 6.00 only after the companion is durable.
  ${If} $Target == "6.00"
    StrCpy $BaseOperation "place RDCCNG.SYS for WDM 6.00"
    Call Wdm600CngPath
    Call Wdm600CngApply
    ${If} ${Errors}
      Push "Setup could not $BaseOperation. Run Setup again to resume installation."
      Call AppendSetupLog
      MessageBox MB_OK|MB_ICONSTOP "Setup could not $BaseOperation. Run Setup again to resume installation." /SD IDOK
      SetErrorLevel 2
      Abort
    ${EndIf}
  ${EndIf}
!endif
  ${If} $NativeWdm != ""
    Goto write_uninstall_entry
  ${ElseIf} ${IsNT}
    ; The host's service, so that a package that needs Services\WDMHOST (as
    ; rdc-usb-windows does) can install over this kit. A service this kit
    ; made is marked in the ARP key, so only it is removed on rollback or
    ; uninstall. HostMade is restricted to this run. A prior ownership mark is
    ; reusable only when CheckInstallDestination verified the service path.
    StrCpy $HostMade "0"
!ifdef LNT4
    ${If} $RecoveredHost == "1"
      ${IfNot} ${FileExists} "$SYSDIR\drivers\WDMHOST.SYS"
        ; Staged and moved: part of a file here would stop the next repair.
        !insertmacro SystemPaths WDMHOST RDCWDMH
        StrCpy $UpgradeWitness "$INSTDIR\HOST\WDMHOST.SYS"
        ClearErrors
        Call UpgradeSystemFile
        ; A failure takes back only a file that this run made, not one that
        ; comes from a stage that was there. (The error flag stays.)
        StrCpy $RecoveredHostCopy $SystemMade
        IfErrors rollback
        StrCpy $BaseOperation "flush volume $SYSDIR"
        !insertmacro FlushSetupVolume "$SYSDIR" flush_rollback
      ${EndIf}
    ${EndIf}
!endif
    StrCmp $RecoveredHost "1" +2
    DeleteRegValue HKLM "${ARP}" "HostService"
    ClearErrors
    StrCpy $BaseOperation "start HOSTCTL host register"
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host register /setup' $0
    IfErrors rollback
    Call SettleSystemHive
    StrCpy $BaseOperation "verify HOSTCTL host register (exit $0)"
    StrCmp $0 0 host_service_made
    StrCmp $0 1 host_service_kept
    IfFileExists "$SYSDIR\drivers\WDMHOST.SYS" 0 rollback
    Call CheckInstalledHostImage
    IfErrors 0 rollback
    StrCpy $BaseInstallError "Setup could not verify the WDMHOST.SYS in the system's DRIVERS folder."
    Goto rollback
  host_service_made:
    StrCpy $HostMade "1"
    StrCpy $RecoveredHost "1"
    StrCpy $BaseOperation "write DESKTOP.VER (pending)"
    StrCpy $R0 pending
    Call WriteDesktopReceipt
    IfErrors rollback
    StrCpy $BaseOperation "flush volume $INSTDIR"
    !insertmacro FlushSetupVolume "$INSTDIR" flush_rollback
    Goto host_service_record
  host_service_kept:
    StrCmp $RecoveredHost "1" 0 host_service_ready
  host_service_record:
    StrCpy $BaseOperation "write ARP HostService"
    WriteRegStr HKLM "${ARP}" "HostService" "1"
    IfErrors rollback
    StrCpy $BaseOperation "flush key ${HOSTKEY}"
    !insertmacro FlushSetupKey "${HOSTKEY}" flush_rollback
    StrCpy $BaseOperation "flush key ${ARP}"
    !insertmacro FlushSetupKey "${ARP}" flush_rollback
  host_service_ready:
    ${If} $HostMade == "1"
    ${OrIf} $RecoveredHost == "1"
      ${If} $HostMade != "1"
        Call CheckInstalledHostImage
        ${If} ${Errors}
          StrCpy $RecoveredHost ""
          Goto settings_kept
        ${EndIf}
      ${EndIf}
      ; WDM 6.00 is the host's own approximate level: WdmApproximate = 2 and
      ; no WdmMaxLevel, since the host's ceilings stay 1.0 to 1.20.
      ${If} $Target != "6.00"
      ${AndIf} $HostMade == "1"
        StrCpy $BaseOperation "write WDMHOST WdmMaxLevel"
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue
        IfErrors rollback
      ${EndIf}
      ${If} $Approximate == 1
        StrCpy $BaseOperation "write WDMHOST WdmApproximate"
        ${If} $Target == "6.00"
          WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 2
        ${Else}
          WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 1
        ${EndIf}
        IfErrors rollback
      ${EndIf}
      ${If} $Target == "6.00"
      ${AndIf} $HostMade != "1"
        !insertmacro DeleteKitValue "${HOSTKEY}" "WdmMaxLevel" rollback
      ${EndIf}
      ; Later maintenance checks whether the installed host supports WDM 6.00.
      StrCpy $BaseOperation "write ARP Wdm600Files"
      WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
      IfErrors rollback
      StrCpy $BaseOperation "flush key ${ARP}"
      !insertmacro FlushSetupKey "${ARP}" flush_rollback
    ${ElseIf} $Target != $DefaultWdm
    ${OrIf} $Approximate == 1
      settings_kept:
      DetailPrint "Kept the WDM reporting settings of the existing WDMHOST service."
    ${EndIf}
!ifdef L95 | LNT4
    Call AudioSave
    IfErrors rollback
!endif
    ${If} $HostMade == "1"
    ${OrIf} $RecoveredHost == "1"
      StrCpy $BaseOperation "flush key ${HOSTKEY}"
      !insertmacro FlushSetupKey "${HOSTKEY}" flush_rollback
      Call SettleSystemHive
    ${EndIf}
    StrCmp $KeptBaseRegistration 1 kit_service_ready
    ClearErrors
    StrCpy $BaseOperation "start NTSVC install"
    ExecWait '"$INSTDIR\NTSVC.EXE" install' $0
    IfErrors rollback
    Call SettleSystemHive
    ; NTSVC tries to delete the service if its start fails. An error
    ; exit cannot tell us whether that delete succeeded.
    StrCpy $KitServiceAttempted "1"
    StrCpy $BaseOperation "NTSVC install (exit $0)"
    StrCmp $0 0 0 rollback
    kit_service_ready:
    StrCpy $BaseOperation "flush key ${KITKEY}"
    !insertmacro FlushSetupKey "${KITKEY}" flush_rollback
    ${If} $KeptBaseRegistration == 1
    ${AndIf} $BaseDriverWritten == 1
      SetRebootFlag true
    ${EndIf}
  ${Else}
    StrCmp $KeptBaseRegistration 1 vxd_ready
    ClearErrors
    StrCpy $BaseOperation "write StaticVxD"
    WriteRegStr HKLM "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"
    IfErrors rollback
    vxd_ready:
    StrCpy $BaseOperation "flush key ${VXD}"
    !insertmacro FlushSetupKey "${VXD}" flush_rollback
    ; Rollback removes StaticVxD before the files go, so the boot
    ; registration never names a deleted file.
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; This WINWDM.386 reads WDM 6.00 (value 2); a later maintenance run
      ; reads this.
      StrCpy $Wdm95FilesWritten 1
      ; The driver that was registered is loaded at the next start.
      StrCpy $RestartNoted 1
      StrCpy $BaseOperation "write ARP Wdm600Files"
      WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
      IfErrors rollback
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ${If} $Wdm95MaxBefore == ""
        ClearErrors
        ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
        StrCmpS $0 $Wdm95MaxBefore 0 rollback
        ClearErrors
        ${If} $UpgradeFrom != ""
          StrCpy $UpgradeReceiptWdm $Target
        ${Else}
          StrCpy $R0 "W=$Target"
          Call AppendDesktopReceipt
          IfErrors rollback
        ${EndIf}
        StrCpy $Wdm95MaxChanged 1
        StrCpy $RestartNoted 1
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"
        IfErrors rollback
        WriteRegStr HKLM "${ARP}" "WdmMaxLevelValue" "$Target"
        IfErrors rollback
      ${Else}
        DetailPrint "Kept the existing SYSTEM.INI setting WdmMaxLevel=$Wdm95MaxBefore."
      ${EndIf}
      ${If} $Approximate == 1
      ${OrIf} $Approximate == 2
        ${If} $Wdm95ApproxBefore == ""
          ClearErrors
          StrCpy $Wdm95ApproxChanged 1
        StrCpy $RestartNoted 1
          WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"
          IfErrors rollback
          WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
          IfErrors rollback
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      StrCpy $BaseOperation "install WinMM registration"
      Call Winmm95Enable
      IfErrors rollback
!ifdef L95
      ${If} $UpgradeFrom != ""
        StrCpy $BaseOperation "replace the WinMM driver"
        Call Winmm95Paired
        IfErrors rollback
      ${EndIf}
!endif
!ifdef L95 | LNT4
      Call AudioSave
      IfErrors rollback
!endif
    ${EndIf}
  ${EndIf}
  write_uninstall_entry:
  ; With profiles off, 9x Explorer only shows the current Start menu.
  StrCpy $BaseOperation "create the Start menu items"
  ${If} ${IsNT}
    SetShellVarContext all
  ${Else}
    SetShellVarContext current
  ${EndIf}
  ClearErrors
  CreateDirectory "$SMPROGRAMS\RDC WinWDM"
  CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk" "$INSTDIR\INFO.EXE" "" "$INSTDIR\INFO.EXE" 0
  !insertmacro ConverterShortcut
  SetShellVarContext current
  IfErrors rollback
  ClearErrors
  StrCpy $Wdm95RegistrationStarted 1
  StrCpy $BaseOperation "write ARP InstallLocation"
  WriteRegStr HKLM "${ARP}" "InstallLocation" "$INSTDIR"
  IfErrors rollback
  StrCpy $BaseOperation "write the ARP display name"
  WriteRegStr HKLM "${ARP}" "DisplayName" "${KIT_DISPLAY_NAME}"
  IfErrors rollback
  StrCpy $BaseOperation "write ARP Publisher"
  WriteRegStr HKLM "${ARP}" "Publisher" "Retro Driver Consortium"
  IfErrors rollback
  ${If} $UpgradeFrom == ""
    StrCpy $BaseOperation "write ARP DisplayVersion"
    WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"
    IfErrors rollback
  ${EndIf}
  StrCpy $BaseOperation "write ARP UninstallString"
  WriteRegStr HKLM "${ARP}" "UninstallString" '"$INSTDIR\UNINST.EXE"'
  IfErrors rollback
  StrCpy $BaseOperation "write ARP DisplayIcon"
  WriteRegStr HKLM "${ARP}" "DisplayIcon" "$INSTDIR\UNINST.EXE,0"
  IfErrors rollback
  StrCpy $BaseOperation "flush key ${ARP}"
  !insertmacro FlushSetupKey "${ARP}" flush_rollback
  ${If} $UpgradeFrom == ""
    StrCpy $BaseOperation "write DESKTOP.VER (placed)"
    StrCpy $R0 placed
    Call WriteDesktopReceipt
    IfErrors rollback
    ${If} ${IsNT}
      StrCpy $BaseOperation "flush volume $INSTDIR"
      !insertmacro FlushSetupVolume "$INSTDIR" flush_rollback
    ${Else}
      StrCpy $BaseOperation "flush path $INSTDIR\${DESKTOP_RECEIPT}"
      !insertmacro FlushSetupPath "$INSTDIR\${DESKTOP_RECEIPT}" flush_rollback
    ${EndIf}
  ${EndIf}
  StrCpy $BaseOperation "commit WinMM registration"
  Call Winmm95Commit
  IfErrors 0 +2
    Call MaintenanceFailed
  ${IfNot} ${IsNT}
    Call RetireLegacyStartMenu
  ${EndIf}
  ; Only a newly registered host gets defaults, after the last rollback point.
  ${If} $HostMade == "1"
    !insertmacro InitCommonLogValues "${HOSTKEY}"
    Call SettleSystemHive
  ${EndIf}
  Goto finished
  flush_rollback:
    StrCpy $BaseOperation "$BaseOperation (system status $SetupFlushStatus)"
  rollback:
    Call RestoreWdm95Choice
    Call SettleSystemHive
!ifdef L95 | LNT4
    Call AudioRestore
!endif
    StrCmp $RepairInstall "" 0 recovery_failed
    !insertmacro RemoveDesktopStartMenu
    ${If} ${IsNT}
      ; Remove the host service this run made, whether or not its mark was
      ; written, before the kit's files go. A service that was already there
      ; is left, as is the file beside it.
      StrCmp $HostMade "1" 0 rollback_host_kept
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host unregister' $0
      StrCmp $0 0 rollback_host_kept
        Push "Setup rollback: HOSTCTL host unregister failed (exit $0). Driver files were retained."
        Call AppendSetupLog
        Abort "The host service could not be removed. Driver files were retained."
      rollback_host_kept:
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
    ${AndIf} $Winmm95Made == 1
      Call Winmm95Rollback
      IfErrors 0 +2
        Abort
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; The two WDM ownership records have just been restored.
      ${If} $Wdm95RegistrationStarted == 1
        !insertmacro RemoveKitDisplay
      ${EndIf}
      ${If} $Wdm95FilesWritten == 1
        DeleteRegValue HKLM "${ARP}" "Wdm600Files"
      ${EndIf}
      DeleteRegKey /ifempty HKLM "${ARP}"
    ${Else}
      !insertmacro RemoveKitRecords
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; Keep the registration check together and report an abort in .onInstFailed.
      StrCpy $BaseCheckingVxdRemoval 1
    ${EndIf}
    ${If} $KitServiceAttempted == "1"
      ClearErrors
      ExecWait '"$INSTDIR\NTSVC.EXE" remove' $0
      ${If} ${Errors}
      ${OrIf} $0 != 0
        Push "Setup rollback: NTSVC remove failed (launch error or exit $0). Driver files were retained."
        Call AppendSetupLog
        Abort "The service is still registered. Driver files were retained."
      ${EndIf}
    ${ElseIf} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ClearErrors
      ReadRegStr $0 HKLM "${VXD}" "StaticVxD"
      StrCmp $0 "" win95_verify_unregistered
      StrCmp $0 "$INSTDIR\WINWDM.386" win95_delete_vxd
      StrCmp $0 "$INSTDIR\WINWDMB.386" 0 win95_unreg_uncertain
      win95_delete_vxd:
      ClearErrors
      DeleteRegValue HKLM "${VXD}" "StaticVxD"
      ; The delete can report an error if the registration was already absent.
      ; Confirm absence after either result before deleting WINWDM.386.
      IfErrors 0 +2
      ClearErrors
      win95_verify_unregistered:
      System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${VXD}", i 0, i 0x20019, *i .r3) i .r2'
      StrCmp $2 2 win95_unregistered
      StrCmp $2 0 0 win95_unreg_uncertain
      System::Call 'advapi32::RegQueryValueExA(i r3, t "StaticVxD", i 0, i 0, i 0, *i .r4) i .r2'
      System::Call 'advapi32::RegCloseKey(i r3)'
      StrCmp $2 2 win95_unregistered
      win95_unreg_uncertain:
        SetErrorLevel 2
        Abort "Setup could not remove the WINWDM.386 boot registration. Driver files were retained."
      win95_unregistered:
      DeleteRegKey /ifempty HKLM "${VXD}"
      !insertmacro FlushSetupKey "System" win95_unreg_uncertain
    ${EndIf}
    StrCpy $BaseCheckingVxdRemoval ""
!ifdef L95 | LNT4
    ${If} $Target == "6.00"
      Call Wdm600CngPath
      Call Wdm600CngRemove
      IfErrors recovery_failed
      DeleteRegKey /ifempty HKLM "${ARP}"
    ${EndIf}
!endif
  failed:
    StrCpy $BaseCheckingVxdRemoval ""
    Push "Setup: $BaseOperation failed. $BaseInstallError"
    Call AppendSetupLog
    StrCmp $RepairInstall "" 0 recovery_failed
    Delete "$INSTDIR\${DESKTOP_RECEIPT}"
    Delete "$INSTDIR\UNINST.EXE"
    !insertmacro RemoveUpgradeStages ""
    Delete "$INSTDIR\INFO.EXE"
    Delete "$INSTDIR\INFCONV.EXE"
    Delete "$INSTDIR\INFCONVC.EXE"
    ${IfNot} ${IsNT}
      Push "$INSTDIR\WINWDM"
      Push "386"
      Call DropVxd
      Push "$INSTDIR\WINWDMB"
      Push "386"
      Call DropVxd
    ${EndIf}
    Delete "$INSTDIR\WINWDM.386"
    Delete "$INSTDIR\WINWDMB.386"
    Delete "$INSTDIR\WINWDM.SYS"
    Delete "$INSTDIR\PORTCLS.SYS"
    Delete "$INSTDIR\KS.SYS"
    Delete "$INSTDIR\STREAM.SYS"
    Delete "$INSTDIR\AUDIO\WDMWAV16.INF"
    Delete "$INSTDIR\AUDIO\WDMWAV16.DRV"
    !insertmacro RemoveUpgradePair "" "$INSTDIR\AUDIO\WDMWAV16"
    RMDir "$INSTDIR\AUDIO"
    Delete "$INSTDIR\NTSVC.EXE"
    Delete "$INSTDIR\HOST\WDMHOST.SYS"
    Delete "$INSTDIR\HOST\HOSTCTL.EXE"
    Delete "$INSTDIR\HOSTCTL.EXE"
    Delete "$INSTDIR\HOST\WDMWAVE.DLL"
    Delete "$INSTDIR\HOST\WAVETEST.EXE"
    Delete "$INSTDIR\HOST\STREAM.SYS"
    RMDir "$INSTDIR\HOST"
    RMDir "$INSTDIR"
    Push "Setup aborted: $BaseInstallError"
    Call AppendSetupLog
    SetErrorLevel 2
    Abort "$BaseInstallError"
  recovery_failed:
    ${If} $RecoveredHostCopy == 1
      ClearErrors
      Delete "$SYSDIR\drivers\WDMHOST.SYS"
      ${If} ${Errors}
        Push "Setup rollback: could not remove the recovered WDMHOST.SYS."
        Call AppendSetupLog
      ${EndIf}
    ${EndIf}
    SetErrorLevel 2
    Push "Setup aborted: Setup could not finish repairing the kit. The files were retained for another run."
    Call AppendSetupLog
    Abort "Setup could not finish repairing the kit. The files were retained for another run."
  flush_failed:
    StrCpy $BaseOperation "$BaseOperation (system status $SetupFlushStatus)"
    Goto failed
  maintenance_failed:
    Call MaintenanceFailed
  finished:
    StrCpy $BaseOperation ""
SectionEnd

Function CheckNativeWdmChoice
  Call ValidateNativeWdmChoice
  StrCmp $0 "" done
  Push "$0 (system=$LevelSystem, machine=$Wdm600Machine)"
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
  SetErrorLevel 2
  Abort
  done:
FunctionEnd

; Verify that the installed host can report WDM 6.00 before changing it.
Function PreflightWindows7
  ${If} ${IsWinNT4}
    StrCpy $R5 0
    ${If} $Target == "6.00"
    ${AndIf} $CurrentWdm != "6.00"
      StrCpy $R5 1
    ${EndIf}
    ${If} $Wdm600Repair == 1
      StrCpy $R5 1
    ${EndIf}
    ${If} $R5 == 1
      ClearErrors
      ReadRegStr $0 HKLM "${ARP}" "HostService"
      ; Only an existing kit can have an ownership mark for its service.
      StrCmp $RecoveredHost "1" host_checked
      ${If} $Maintenance != 1
      ${OrIf} $0 != "1"
        ; Detect the registration itself, including a service with no ImagePath.
        StrCpy $0 5
        System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${HOSTKEY}", i 0, i 1, *p .r1) i .r0'
        ${If} $0 == 0
          System::Call 'advapi32::RegCloseKey(p r1)'
        ${EndIf}
        ${If} $0 != 2
          SetErrorLevel 2
          MessageBox MB_OK|MB_ICONSTOP "The registered WDMHOST keeps its settings. This kit cannot apply WDM 6.00 to it. Nothing was changed." /SD IDOK
          Abort
        ${EndIf}
      ${EndIf}
      host_checked:
      ${If} $RecoveredHost == "1"
        ; A missing image will be placed by repair. An image at the
        ; service path must match the payload before the higher levels
        ; can be applied.
        ${If} ${FileExists} "$SYSDIR\drivers\WDMHOST.SYS"
          InitPluginsDir
          ClearErrors
!ifdef LNT4
          File "/oname=$PLUGINSDIR\HOSTCMP.TMP" "../build/WDMHOST.SYS"
!endif
          IfErrors earlier
          StrCpy $R8 "$SYSDIR\drivers\WDMHOST.SYS"
          StrCpy $R9 "$PLUGINSDIR\HOSTCMP.TMP"
          Call SameFiles
          IfErrors 0 repair_checked
          ; An upgrade replaces the earlier kit's image (RefreshKitDrivers).
          StrCmp $UpgradeFrom "" repair_image
          Call CheckInstalledHostImage
          IfErrors repair_image
          repair_checked:
        ${EndIf}
      ${ElseIf} $Maintenance == 1
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        StrCmp $0 1 0 earlier
        Call HostServiceImage
        StrCmp $0 "${HOST_IMAGE}" 0 earlier
        ; A file a cut move lost is put back (RefreshKitDrivers).
        IfFileExists "$SYSDIR\drivers\WDMHOST.SYS" 0 image_checked
        Call CheckInstalledHostImage
        IfErrors 0 image_checked
        ; An upgrade cut between the system's copy and the kit's.
        StrCmp $UpgradeFrom "" earlier
        InitPluginsDir
        ClearErrors
!ifdef LNT4
        File "/oname=$PLUGINSDIR\HOSTCMP.TMP" "../build/WDMHOST.SYS"
!endif
        IfErrors earlier
        StrCpy $R8 "$SYSDIR\drivers\WDMHOST.SYS"
        StrCpy $R9 "$PLUGINSDIR\HOSTCMP.TMP"
        Call SameFiles
        IfErrors earlier
        image_checked:
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ClearErrors
  Return
  repair_image:
    SetErrorLevel 2
    MessageBox MB_OK|MB_ICONSTOP "Setup could not verify the WDMHOST.SYS image for repair. The service settings were kept." /SD IDOK
    Abort
  earlier:
    SetErrorLevel 2
    MessageBox MB_OK|MB_ICONSTOP "The installed files do not support the requested Windows 7 level. Nothing was changed. Remove the kit and install this one to use it." /SD IDOK
    Abort
FunctionEnd

; Byte comparison of $R8 with $R9; the error flag when they differ or either
; cannot be read.
Function SameFiles
  Push $5
  Push $6
  Push $7
  Push $8
  Push $9
  StrCpy $4 0
  StrCpy $7 ""
  System::Call 'kernel32::CreateFileA(t R8, i 0x80000000, i 3, p 0, i 3, i 0, p 0) p .r0'
  StrCmp $0 -1 different
  System::Call 'kernel32::CreateFileA(t R9, i 0x80000000, i 3, p 0, i 3, i 0, p 0) p .r1'
  StrCmp $1 -1 close_first
  System::Call 'kernel32::GetFileSize(p r0, p 0) i .r2'
  System::Call 'kernel32::GetFileSize(p r1, p 0) i .r3'
  StrCmp $2 0 close_both
  StrCmp $2 -1 close_both
  StrCmp $2 $3 0 close_both
  System::Alloc 65536
  Pop $4
  StrCmp $4 0 close_both
  IntOp $5 $4 + 32768
  next_block:
    System::Call 'kernel32::ReadFile(p r0, p r4, i 32768, *i .r6, p 0) i .r7'
    StrCmp $7 0 free_blocks
    System::Call 'kernel32::ReadFile(p r1, p r5, i 32768, *i .r8, p 0) i .r7'
    StrCmp $7 0 free_blocks
    StrCpy $7 1
    StrCmp $6 0 free_blocks
    StrCmp $6 $8 0 free_blocks
    System::Call 'crtdll::memcmp(p r4, p r5, i r6) i .r7 ?c'
    StrCmp $7 0 0 free_blocks
    IntOp $2 $2 - $6
    StrCmp $2 0 free_blocks next_block
  free_blocks:
    System::Free $4
  close_both:
    System::Call 'kernel32::CloseHandle(p r1)'
  close_first:
    System::Call 'kernel32::CloseHandle(p r0)'
  different:
  StrCpy $4 $7
  Pop $9
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  ClearErrors
  ; Without CRTDLL.DLL the plug-in answers with a text, not a number.
  StrCmp $4 "error" 0 +3
    Call SameFilesByByte
    Return
  StrCmp $4 "0" 0 +3
    StrCmp $2 0 0 +2
      Return
  SetErrors
FunctionEnd

; A byte a turn takes minutes for a driver on a machine of these systems' time.
Function SameFilesByByte
  ClearErrors
  FileOpen $0 "$R8" r
  IfErrors failed
  FileOpen $1 "$R9" r
  IfErrors close_first
  FileSeek $0 0 END $2
  FileSeek $1 0 END $3
  IfErrors close_both
  IntCmp $2 0 close_both
  IntCmp $2 $3 0 close_both close_both
  FileSeek $0 0 SET
  FileSeek $1 0 SET
  compare:
    FileReadByte $0 $3
    FileReadByte $1 $4
    IfErrors close_both
    IntCmp $3 $4 0 close_both close_both
    IntOp $2 $2 - 1
    IntCmp $2 0 0 compare compare
    FileClose $1
    FileClose $0
    ClearErrors
    Return
  close_both:
    FileClose $1
  close_first:
    FileClose $0
  failed:
    SetErrors
FunctionEnd

; Check the service image against the copy kept by the kit with the capability
; mark. A reporting setting cannot tell which image the service will load.
Function CheckInstalledHostImage
  StrCpy $R8 "$INSTDIR\HOST\WDMHOST.SYS"
  StrCpy $R9 "$SYSDIR\drivers\WDMHOST.SYS"
  Call SameFiles
FunctionEnd

; On Windows 98 and Me this section installs the WDM 1.20 supplement beside
; the system's own WDM (record 0039, section 5, step 6). The loader and detector
; images go under System\WKW120, and WKW120.VXD has its own static VxD
; key; the kit's key records that this kit placed them (Wdm120Supplement),
; written before any file, so that the uninstaller and a failed run take
; back only what the kit placed. A supplement already there is left as
; found and the option is not set. On Windows 2000 the choice places the
; supplement and the loader stubs WKW120L.SYS, WKW120U.SYS and WKW120A.SYS in
; System32\Drivers after Windows' own USBD.SYS is placed from the Driver Cache
; where System32\Drivers has none (record 0039, section 3.2), never over a
; file already there, each first written whole under a name of this run's in the
; kit's folder and then moved, under the same record; a driver is adopted
; afterwards with HOSTCTL wdm120 adopt SERVICE.
Section /o "Report WDM 1.20 (approximate)" SecWdm120
  ${If} $Wdm600Machine != ""
    ${If} $WdmValue == 0x600
      Call CheckNativeWdmChoice
      Call Wdm600Install
    ${EndIf}
    Return
  ${EndIf}
  ${If} $InstalledWdm120 != 0
  ${AndIf} $InstalledWdm120 != ""
    ${If} $Wdm9x == 1
    ${AndIf} $InstalledWdm120 == 1
      Call Recover98Supplement
      ; A supplement placed by an earlier kit does not read value 2: the
      ; 6.00 choice brings this kit's files first, or sets nothing. Checked
      ; whatever the current value, which may have been set by hand. A set
      ; that is not this kit's, as after a kit that changed a file of the
      ; supplement, is replaced at any level (records 0177, section 6.2,
      ; and 0179, section 3.4), so that the own KMDF finds this kit's VxD.
      ClearErrors
      ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
      StrCpy $Wdm120Refresh 0
      ${If} $Approximate == 2
      ${AndIf} $0 != 1
        StrCpy $Wdm120Refresh 1
      ${Else}
        Call Supplement98Current
        ${If} ${Errors}
          StrCpy $Wdm120Refresh 1
        ${ElseIf} $0 != 1
          ; This kit's set without its marker, as a run stopped after the
          ; swap leaves it: the earlier VxD can still be running.
          SetRebootFlag true
          ClearErrors
          WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
          ${If} ${Errors}
            StrCpy $Wdm120Refresh 1
          ${EndIf}
        ${EndIf}
      ${EndIf}
      ${If} $Wdm120Refresh == 1
        Call Refresh98Supplement
        ${If} ${Errors}
          ${If} $Wdm120Damaged == 1
            SetErrorLevel 3
            Push "Setup could not finish replacing the WDM supplement and could not put the installed one back. Its files are kept in $SYSDIR\WKW120.OLD. Run Setup again, which puts them back when $SYSDIR\WKW120 is missing, or remove the kit before restarting."
            Call AppendSetupLog
            MessageBox MB_OK|MB_ICONSTOP "Setup could not finish replacing the WDM supplement and could not put the installed one back. Its files are kept in $SYSDIR\WKW120.OLD. Run Setup again, which puts them back when $SYSDIR\WKW120 is missing, or remove the kit before restarting." /SD IDOK
          ${ElseIf} $Wdm120Damaged == 2
          ${OrIf} $Wdm120Damaged == 3
            ; 2: this kit's set is in place, 3: the installed set is; either
            ; way StaticVxD names the second file, a whole VxD (0179).
            SetErrorLevel 2
            StrCpy $SetupComponentFailed 1
            Push "Setup could not finish registering the WDM supplement in $SYSDIR\WKW120. Run Setup again before restarting Windows."
            Call AppendSetupLog
            MessageBox MB_OK|MB_ICONSTOP "Setup could not finish registering the WDM supplement in $SYSDIR\WKW120. Run Setup again before restarting Windows." /SD IDOK
          ${ElseIf} $Approximate == 2
            SetErrorLevel 2
            StrCpy $SetupComponentFailed 1
            Push "Setup could not replace the installed WDM supplement with this kit's files, so the WDM 6.00 services could not be enabled. Run Setup again, or remove the kit and install this one to use these services."
            Call AppendSetupLog
            MessageBox MB_OK|MB_ICONSTOP "Setup could not replace the installed WDM supplement with this kit's files, so the WDM 6.00 services could not be enabled. Run Setup again, or remove the kit and install this one to use these services." /SD IDOK
          ${Else}
            SetErrorLevel 2
            StrCpy $SetupComponentFailed 1
            Push "Setup could not replace the installed WDM supplement with this kit's files. The installed supplement was kept. Run Setup again, or remove the kit and install this one."
            Call AppendSetupLog
            MessageBox MB_OK|MB_ICONSTOP "Setup could not replace the installed WDM supplement with this kit's files. The installed supplement was kept. Run Setup again, or remove the kit and install this one." /SD IDOK
          ${EndIf}
          Abort
        ${EndIf}
        SetRebootFlag true
      ${EndIf}
      ; An upgrade that goes on after a cut may find the set replaced and the
      ; earlier VxD still running.
      ${If} $UpgradeFrom != ""
        SetRebootFlag true
      ${EndIf}
      ${If} $Approximate != $CurrentApproximate
        StrCpy $RestartNoted 1
        ClearErrors
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
        IfErrors 0 +2
          Call MaintenanceFailed
      ${EndIf}
    ${EndIf}
    ${If} ${IsWin2000}
    ${AndIf} $InstalledWdm120 == 2
      Call Wdm600Take
      ${If} ${Errors}
        Call MaintenanceFailed
      ${EndIf}
      ClearErrors
      ReadRegDWORD $Wdm120Moved HKLM "${ARP}" "Wdm120Moved"
      IfErrors w2k_change_failed
      ${If} $Wdm120Moved < 0
      ${OrIf} $Wdm120Moved > 4
        Goto w2k_change_failed
      ${EndIf}
      Call Wdm120Settle
      IfErrors w2k_change_failed
      ${If} $Wdm120Moved != 4
        Call Wdm600Unused
        IfErrors w2k_change_failed
        StrCpy $Wdm120Placed 2
        Call Wdm120Remove
        ${If} $Wdm120Placed != ""
          StrCpy $Wdm120Placed ""
          Goto w2k_change_failed
        ${EndIf}
        StrCpy $InstalledWdm120 ""
        Call Wdm120DropMark
        Goto w120_fresh
      ${EndIf}
      ${If} $Approximate == 1
      ${AndIf} $CurrentApproximate == 2
        Call Wdm600Unused
        IfErrors w2k_change_failed
      ${EndIf}
      Call Wdm2000Repair
      IfErrors w2k_change_failed
      Call PlaceSystemUsbd
      ${If} $Wdm2000Changed == 1
        SetRebootFlag true
      ${EndIf}
      ${If} $Approximate != $CurrentApproximate
        SetRebootFlag true
      ${EndIf}
      Call Wdm120DropMark
      Goto w2k_change_done
      w2k_change_failed:
        Call Wdm120DropMark
        Call MaintenanceFailed
      w2k_change_done:
    ${EndIf}
    Return
  ${EndIf}
  w120_fresh:
  StrCpy $Wdm120Placed ""
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
    StrCmp $0 "" 0 w120_found
    ; Others' files, which an uninstall leaves there, are no supplement.
    IfFileExists "$SYSDIR\WKW120\*.*" 0 w120_clear
    StrCpy $R7 "$SYSDIR\WKW120"
    ClearErrors
    Call Supplement98First
    ; First the whole folder is looked at, and nothing is changed when a
    ; supplement is there. Then ($R9 1) a detector's name on something else,
    ; such as what a cut left, goes to a free name, one in each round.
    StrCpy $R9 0
    w120_look:
      IfErrors w120_found
      StrCmp $6 "" w120_looked
      Call Supplement98Ours
      StrCmp $R8 1 w120_look_ours
    w120_look_step:
      Call Supplement98Step
      Goto w120_look
    w120_looked:
      StrCmp $R9 1 w120_clear
      StrCpy $R9 1
      Call Supplement98First
      Goto w120_look
    w120_look_ours:
      StrCpy $R8 $6 3
      StrCmp $R8 "WKD" 0 w120_look_found
      StrCpy $1 "$SYSDIR\WKW120"
      StrCpy $3 $6
      Call Detector98Image
      StrCmp $5 1 w120_look_found
      StrCmp $R9 1 0 w120_look_step
      System::Call 'kernel32::FindClose(p $W120Find)'
      System::Free $W120Data
      StrCpy $R8 0
      w120_look_taken:
        IntOp $R8 $R8 + 1
        IntCmp $R8 999 0 0 w120_found
        IfFileExists "$SYSDIR\WKW120\$6.$R8" w120_look_taken
      ClearErrors
      Rename "$SYSDIR\WKW120\$6" "$SYSDIR\WKW120\$6.$R8"
      IfErrors w120_found
      StrCpy $R7 "$SYSDIR\WKW120"
      Call Supplement98First
      Goto w120_look
    w120_look_found:
      System::Call 'kernel32::FindClose(p $W120Find)'
      System::Free $W120Data
      Goto w120_found
    w120_clear:
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 1
    IfErrors w120_failed
    StrCpy $Wdm120Placed "1"
    SetOutPath "$SYSDIR\WKW120"
    IfErrors w120_failed
!ifdef L98ME
    File /oname=WKW120.N16 "../build/WKW120.VXD"
!endif
!ifdef L98ME
    File "../build/W120/WKW120.SYS"
!endif
!ifdef L98ME
    File "../build/W120/WKW1209.SYS"
!endif
!ifdef L98ME
    File "../build/RDCCNG.SYS"
!endif
!ifdef L98ME
    File "../build/detect/WKD*.SYS"
!endif
    IfErrors w120_failed
    ; Windows loads the VxD by this value, and the VxD the rest: each file of
    ; the kit's in the folder is on the disk first.
    StrCpy $R7 "$SYSDIR\WKW120"
    Call Supplement98First
    w120_flush_next:
      IfErrors w120_failed
      StrCmp $6 "" w120_flushed
      Call Supplement98Ours
      StrCmp $R8 1 0 w120_flush_step
      !insertmacro FlushSetupPath "$SYSDIR\WKW120\$6" w120_flush_failed
      w120_flush_step:
      Call Supplement98Step
      Goto w120_flush_next
    w120_flush_failed:
      System::Call 'kernel32::FindClose(p $W120Find)'
      System::Free $W120Data
      Goto w120_failed
    w120_flushed:
    Push "$SYSDIR\WKW120\WKW120"
    Push "VXD"
    Call PlaceVxd
    IfErrors w120_failed
    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
    IfErrors w120_failed
    ; These files read value 2 (WDM 6.00); a later maintenance run reads this.
    WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
    IfErrors w120_failed
    SetOutPath "$INSTDIR"
    Goto w120_placed
    w120_found:
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
      MessageBox MB_OK|MB_ICONSTOP "A WDM supplement is already installed (System\WKW120, or the WKW120 VxD key). Setup kept the installed supplement." /SD IDOK
      Return
    w120_failed:
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
      SetOutPath "$INSTDIR"
      Call Wdm120Cleanup
      Push "Setup could not install the WDM supplement."
      Call AppendSetupLog
      MessageBox MB_OK|MB_ICONSTOP "Setup could not install the WDM supplement." /SD IDOK
      Return
    w120_placed:
    ; Creating Diagnostics here would change the legacy missing-Trace line.
    ClearErrors
    StrCpy $0 ""
    EnumRegValue $0 HKLM "${ARP}\Diagnostics" 0
    ${IfNot} ${Errors}
    ${AndIf} $0 != ""
      !insertmacro InitCommonLogValues "${ARP}\Diagnostics"
    ${EndIf}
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
      StrCpy $SetupComponentFailed 1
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
      StrCpy $SetupComponentFailed 1
      MessageBox MB_OK|MB_ICONSTOP "WKW120.SYS, WKW120L.SYS, WKW120U.SYS or WKW120A.SYS is already in the system's DRIVERS folder. It was left as found, and Report WDM 1.20 was not set." /SD IDOK
      Return
    ${EndIf}
    Call PlaceSystemUsbd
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
!ifdef LNT5X86
    File /oname=WKW120.TMP "../build/W120/WKW120.SYS"
!endif
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 1
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120.TMP" "$SYSDIR\drivers\WKW120.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "1"
!ifdef LNT5X86
    File /oname=WKW120L.TMP "../build/W120/WKW120L.SYS"
!endif
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 2
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120L.TMP" "$SYSDIR\drivers\WKW120L.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "2"
!ifdef LNT5X86
    File /oname=WKW120U.TMP "../build/W120/WKW120U.SYS"
!endif
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 3
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120U.TMP" "$SYSDIR\drivers\WKW120U.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "3"
!ifdef LNT5X86
    File /oname=WKW120A.TMP "../build/W120/WKW120A.SYS"
!endif
    IfErrors w2k_failed
    WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" 4
    IfErrors w2k_failed
    Rename "$INSTDIR\WKW120A.TMP" "$SYSDIR\drivers\WKW120A.SYS"
    IfErrors w2k_failed
    StrCpy $Wdm120Moved "4"
    Goto w2k_placed
    w2k_failed:
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
      Call Wdm120Cleanup
      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 supplement could not be installed, and Report WDM 1.20 was not set." /SD IDOK
      Return
    w2k_placed:
  ${EndIf}
  ; The NT stubs read SYSTEM first (record 0099, item 4a). The 98
  ; family reads only the kit's key.
  ClearErrors
  ${If} $Wdm120Placed == "1"
    WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
  ${Else}
    ClearErrors
    ReadRegDWORD $Wdm120ApproxBefore HKLM "${WDMREPORTKEY}" "WdmApproximate"
    ${If} ${Errors}
      StrCpy $Wdm120ApproxBefore ""
    ${EndIf}
    ClearErrors
    ; SYSTEM first, as HOSTCTL does, and the kit's copy only after it: a
    ; failed SYSTEM write leaves both as found, and only a failed write
    ; of the kit's copy takes the SYSTEM copy back.
    WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Approximate
    ${If} ${Errors}
      SetErrors
    ${Else}
      WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
      ${If} ${Errors}
        ; A DWORD found before is put back; a value of another type,
        ; which the stubs ignore, is not kept.
        ClearErrors
        ${If} $Wdm120ApproxBefore != ""
          WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore
        ${Else}
          DeleteRegValue HKLM "${WDMREPORTKEY}" "WdmApproximate"
        ${EndIf}
        ${If} ${Errors}
          MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not restore the previous SYSTEM WdmApproximate setting. The new value may still be set." /SD IDOK
        ${ElseIf} $Wdm120ApproxBefore == ""
          DeleteRegKey /ifempty HKLM "${WDMREPORTKEY}"
        ${EndIf}
        SetErrors
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ${If} ${Errors}
    SetErrorLevel 2
    StrCpy $SetupComponentFailed 1
    Call Wdm120Cleanup
    MessageBox MB_OK|MB_ICONSTOP "The approximate WDM choice could not be saved." /SD IDOK
    Return
  ${EndIf}
  StrCpy $NativeAddonInstalled 1
  StrCpy $RestartNoted 1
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

; Quoted ../ paths belong here, not in an include file (a Windows makensis
; needs them converted, which only the main script gets).
!ifdef LNT4
!define KMDF_COINSTALLER "../build/kmdf/WdfCoInstaller01009.dll"
!define KMDF_LICENSE "../build/kmdf/WDF-LICENSE.RTF"
!define KMDF_NOTICE "../resources/KMDF-NOTICE.TXT"
!endif
; The helper also removes an earlier kit's Microsoft pair on Windows 95, 98 and
; Me (setup_kmdf_legacy.nsh).
!ifdef LNT4 | LNT5X86 | LNT5X64 | KMDF_OWN_9X
!define KMDF_HELPER "../build/WKWDFXG.EXE"
; The helper's SHA-256 (64 upper-case hex digits), written beside it by the
; build: Setup holds the helper it unpacked to these bytes.
!define /file KMDF_HELPER_SHA256 "../build/WKWDFXG.SHA"
!endif
!include "x64.nsh"
!ifdef KMDF_OWN_PAIR
!ifdef LNT4 | LNT5X86 | L95
  ; The kit's x86 own pair: NT 4.0, 2000, XP and Server 2003 hand it to WKWDFX,
  ; Windows 95 lays it itself (record 0123, section 5).
  !define KMDF_X86_PAIR_LOADER "../build/WDFLDR.SYS"
  !define KMDF_X86_PAIR_LIBRARY "../build/kmdf/x86/WDF01000.SYS"
!endif
!ifdef LNT4 | LNT5X86
  !define KMDF_OWN_X86_LOADER "${KMDF_X86_PAIR_LOADER}"
  !define KMDF_OWN_X86_LIBRARY "${KMDF_X86_PAIR_LIBRARY}"
  !define KMDF_OWN_X86_METADATA "../build/kmdf/x86/OWN.MET"
!ifdef LNT5X86
  !define KMDF_OWN_X86_OWNER "../build/WKWDFH.SYS"
  !define KMDF_OWN_X86_BOOT "../build/WKWDFB.SYS"
!endif
  !define /file KMDF_OWN_X86_SHA "../build/kmdf/x86/OWN.SHA"
!endif
!ifdef LNT5X64
  !if /FileExists "../build/kmdf/amd64/OWN.SHA"
    !define KMDF_OWN_AMD64
    !define KMDF_OWN_AMD64_LOADER "../build/wdfldr-wdk/amd64/WDFLDR.SYS"
    !define KMDF_OWN_AMD64_LIBRARY "../build/kmdf/amd64/WDF01000.SYS"
    !define KMDF_OWN_AMD64_METADATA "../build/kmdf/amd64/OWN.MET"
    !define KMDF_OWN_AMD64_OWNER "../build/kmdf/amd64/WKWDFH.SYS"
    !define KMDF_OWN_AMD64_BOOT "../build/kmdf/amd64/WKWDFB.SYS"
    !define /file KMDF_OWN_AMD64_SHA "../build/kmdf/amd64/OWN.SHA"
  !endif
!endif
!ifdef L98ME
  ; The 98 FE, SE and Me cold payload (records 0146 and 0179): every kit with the own pair
  ; carries it, written by installer/kmdf98.py.
  !define KMDF_OWN_98
  !include "../build/KMDF98/KMDF98.NSH"
  !define KMDF98_LOADER "../build/KMDF98/WDFLDR.SYS"
  !define KMDF98_LIBRARY "../build/KMDF98/WDF01000.SYS"
!endif
!ifdef L95
  ; The Windows 95 payload (record 0123, section 5): the x86 pair above and
  ; its build ID, sizes and SHA-256, written by installer/kmdf98.py --family 95.
  !define KMDF_OWN_95
  !include "../build/KMDF95/KMDF95.NSH"
  !define KMDF95_LOADER "${KMDF_X86_PAIR_LOADER}"
  !define KMDF95_LIBRARY "${KMDF_X86_PAIR_LIBRARY}"
!endif
!endif
; Setup and its uninstaller take each SHA-256 through this DLL (rt/rdcsha.c).
!define KMDF_SHA_DLL "../build/RDCSHA.DLL"
!include "setup_sha256.nsh"
!ifdef L95
  !insertmacro Upgrade95Function "../build/W100.386" "../build/W105.386" "../build/W110.386" "../build/W120.386"
!endif
!ifdef L95 | LNT4
; Pin the CNG stand-in to the identity produced by the build.
!define /file WDM600_CNG_ID "../build/RDCCNG.ID"
!endif
; The 98 family lays the same image beside the supplement, unpinned.
!ifdef L95 | LNT4 | L98ME
!define WDM600_CNG_PAYLOAD "../build/RDCCNG.SYS"
!endif
!include "setup_wks600.nsh"

Function Wdm600PayloadX86
!ifdef LNT5X86
  ClearErrors
  File "/oname=$Wdm600Stage\WKS600L.SYS" "../build/W600S/WKS600L.SYS"
  IfErrors failed
  File "/oname=$Wdm600Stage\WKS600U.SYS" "../build/W600S/WKS600U.SYS"
  IfErrors failed
  Return
  failed:
    SetErrors
!else
  SetErrors
!endif
FunctionEnd

Function Wdm600PayloadAmd64
!ifdef LNT5X64
  ClearErrors
  File "/oname=$Wdm600Stage\WKS600L.SYS" "../build/W600SX64/WKS600L.SYS"
  IfErrors failed
  File "/oname=$Wdm600Stage\WKS600U.SYS" "../build/W600SX64/WKS600U.SYS"
  IfErrors failed
  Return
  failed:
    SetErrors
!else
  SetErrors
!endif
FunctionEnd

Function RefreshDesktopTools
  !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR" HOSTCTL EXE tools_failed
  Call ConverterPlace
  IfErrors tools_failed
  !insertmacro UpgradePayload "../build/NT3/INFO.EXE" "$INSTDIR" INFO EXE tools_failed
  ${If} ${IsWinNT4}
    !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR\HOST" HOSTCTL EXE tools_failed
  ${EndIf}
  Return
  tools_failed:
    SetErrors
FunctionEnd

!ifdef LNT4
!define WDMWAVE_PAYLOAD "../build/WDMWAVE.DLL"
!endif
!include "setup_audio.nsh"
; The driver files of the kit whose bytes are not this kit's, in an upgrade
; and in any maintenance run. On 98 and Me the supplement has its own
; refresh; on 2000 and later the components have theirs.
!ifdef LNT4
!insertmacro RefreshBaseDriverFunction "../build/NT3/W100.SYS" "../build/NT3/W105.SYS" "../build/NT3/W110.SYS" "../build/NT3/W120.SYS"
!endif
!ifdef LNT4
; $SystemOwned for WDMHOST.SYS. Setup's mark holds only while the service still
; names that file. A file that is gone while the service names it is the kit's
; to put back, also when HOSTCTL made the service. Uses $0.
Function SystemHostOwned
  ReadRegStr $SystemOwned HKLM "${ARP}" "HostService"
  Call HostServiceImage
  ${If} $0 != "${HOST_IMAGE}"
    StrCpy $SystemOwned ""
  ${ElseIfNot} ${FileExists} "${UPGRADE_SYSTEM}\drivers\WDMHOST.SYS"
    StrCpy $SystemOwned 1
  ${EndIf}
FunctionEnd

Function CheckSystemNames
  ; An upgrade and maintenance refresh the drivers (RefreshKitDrivers). The
  ; repair of a cut installation does not: it only puts back a WDMHOST.SYS that
  ; is missing, by the staged name alone.
  StrCpy $SystemRefresh 1
  ${If} $Maintenance != 1
  ${AndIf} $UpgradeFrom == ""
    StrCpy $SystemRefresh 0
  ${EndIf}
  Call SystemHostOwned
  ${If} $RepairInstall != ""
  ${AndIf} $RecoveredHost == "1"
  ${AndIfNot} ${FileExists} "${UPGRADE_SYSTEM}\drivers\WDMHOST.SYS"
    StrCpy $SystemOwned 1
  ${ElseIf} $SystemRefresh == 0
    Goto checked
  ${EndIf}
  !insertmacro CheckSystemNames "../build/WDMHOST.SYS" WDMHOST RDCWDMH taken failed
  StrCmp $SystemRefresh 1 0 checked
  StrCpy $SystemOwned ""
  !insertmacro CheckSystemNames "../build/STREAM.SYS" STREAM RDCSTRM taken failed
  checked:
  ClearErrors
  Return
  taken:
    Push "Setup: $R8 is another program's file, or cannot be read."
    Call AppendSetupLog
  failed:
    SetErrors
FunctionEnd
!endif
Function RefreshKitDrivers
!ifdef LNT4
  ${If} ${IsWinNT4}
    Call SystemHostOwned
    !insertmacro RefreshSystemDriver "../build/WDMHOST.SYS" WDMHOST RDCWDMH $SystemOwned drivers_failed
    !insertmacro RefreshSystemDriver "../build/STREAM.SYS" STREAM RDCSTRM "" drivers_failed
    !insertmacro RefreshDriver "../build/WDMHOST.SYS" "$INSTDIR\HOST" WDMHOST SYS drivers_failed
    !insertmacro RefreshDriver "../build/STREAM.SYS" "$INSTDIR\HOST" STREAM SYS drivers_failed
    !insertmacro UpgradePayload "../build/WAVETEST.EXE" "$INSTDIR\HOST" WAVETEST EXE drivers_failed
    ; What HOSTCTL wave install copies; the system's copy is HOSTCTL's.
    !insertmacro UpgradePayload "../build/WDMWAVE.DLL" "$INSTDIR\HOST" WDMWAVE DLL drivers_failed
    !insertmacro UpgradePayload "../build/NT3/NTSVC.EXE" "$INSTDIR" NTSVC EXE drivers_failed
    Call RefreshBaseDriver
    IfErrors drivers_failed
    ; An upgrade that goes on after a cut may find the files placed and the
    ; old drivers still running.
    ${If} $UpgradeFrom != ""
      SetRebootFlag true
    ${EndIf}
  ${EndIf}
!endif
!ifdef L95
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ; After the VxD, which serves the earlier class drivers too. None of the
    ; three imports another, so a cut between them leaves each one usable.
    !insertmacro QueueDriver "../build/WIN95/KS.SYS" "$INSTDIR" KS drivers_failed
    !insertmacro QueueDriver "../build/STREAM.SYS" "$INSTDIR" STREAM drivers_failed
    !insertmacro QueueDriver "../build/WIN95/PORTCLS.SYS" "$INSTDIR" PORTCLS drivers_failed
    ; The kit's copy of the WinMM driver, on or off: this turns nothing on.
    InitPluginsDir
    File "/oname=$PLUGINSDIR\WDMWAV16.DRV" "../build/WIN95/WDMWAV16.DRV"
    IfErrors drivers_failed
    StrCpy $R8 "$INSTDIR\AUDIO\WDMWAV16.DRV"
    StrCpy $R9 "$PLUGINSDIR\WDMWAV16.DRV"
    Call SameFiles
    IfErrors winmm95_refresh
    ; What a cut run staged is taken back all the same.
    ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
    StrCmp $0 1 winmm95_current
    winmm95_refresh:
    Call Winmm95Refresh
    IfErrors winmm95_copy_kept
    winmm95_current:
    !insertmacro UpgradePayload "../build/WIN95/WDMWAV16.DRV" "$INSTDIR\AUDIO" WDMWAV16 DRV drivers_failed
    Goto winmm95_copy_done
    winmm95_copy_kept:
      Push "Setup: AUDIO\WDMWAV16.DRV could not be replaced. Restart Windows and run Setup again."
      Call AppendSetupLog
    winmm95_copy_done:
  ${EndIf}
!endif
  ClearErrors
  Return
!ifdef LNT4 | L95
  drivers_failed:
    SetErrors
!endif
FunctionEnd

Function RefreshWdmSetupTools
  Call UpgradeUninstaller
  IfErrors refresh_failed
  !insertmacro UpgradePayload "../build/HOSTCTL.EXE" "$INSTDIR\HOST" HOSTCTL EXE refresh_failed
  Return
  refresh_failed:
    SetErrors
FunctionEnd

Function Wdm600StageDirectory
  ; A private extraction directory keeps unclaimed paths out of the journal.
  ClearErrors
  CreateDirectory "$INSTDIR\HOST"
  IfErrors failed
  GetTempFileName $Wdm600Stage "$INSTDIR\HOST"
  IfErrors failed
  Delete "$Wdm600Stage"
  IfErrors failed
  SetOutPath "$Wdm600Stage"
  Return
  failed:
    SetErrors
FunctionEnd

Function Wdm2000Repair
  StrCpy $Wdm2000BackedUp ""
  Call Wdm600StageDirectory
  IfErrors failed
!ifdef LNT5X86
  File "../build/W120/WKW120.SYS"
!endif
  IfErrors clean_failed
!ifdef LNT5X86
  File "../build/W120/WKW120L.SYS"
!endif
  IfErrors clean_failed
!ifdef LNT5X86
  File "../build/W120/WKW120U.SYS"
!endif
  IfErrors clean_failed
!ifdef LNT5X86
  File "../build/W120/WKW120A.SYS"
!endif
  IfErrors clean_failed
  Call Wdm2000Commit
  IfErrors clean_failed
  Call Wdm2000DiscardStage
  ClearErrors
  Return
  clean_failed:
    Call Wdm2000DiscardStage
  failed:
    SetErrors
FunctionEnd

Function Wdm2000DiscardStage
  SetOutPath "$INSTDIR"
  StrCmp $Wdm2000BackedUp 2 staged
  Delete "$Wdm600Stage\WKW120.SYS.OLD"
  Delete "$Wdm600Stage\WKW120L.SYS.OLD"
  Delete "$Wdm600Stage\WKW120U.SYS.OLD"
  Delete "$Wdm600Stage\WKW120A.SYS.OLD"
  staged:
  Delete "$Wdm600Stage\WKW120.SYS"
  Delete "$Wdm600Stage\WKW120L.SYS"
  Delete "$Wdm600Stage\WKW120U.SYS"
  Delete "$Wdm600Stage\WKW120A.SYS"
  StrCmp $Wdm2000BackedUp 2 done
  RMDir "$Wdm600Stage"
  done:
FunctionEnd

Function Wdm600Install
  Call Wdm600Take
  IfErrors failed
  Call Wdm600StageDirectory
  IfErrors failed
  ${If} $Wdm600Machine == amd64
    Call Wdm600PayloadAmd64
  ${Else}
    Call Wdm600PayloadX86
  ${EndIf}
  IfErrors discard
  Call Wdm600Commit
  IfErrors discard
  Call Wdm600DiscardStage
  Call Wdm120DropMark
  StrCpy $NativeAddonInstalled 1
  ${If} ${IsWin2000}
    StrCpy $RestartNoted 1
  ${EndIf}
  Return
  discard:
    Call Wdm600DiscardStage
  failed:
    Call Wdm120DropMark
    SetErrorLevel 2
    Abort "Setup could not stage the WDM 6.00 loader stubs or save the level. Check the files and run Setup again. ${W120STALE}"
FunctionEnd

Function Wdm600DiscardStage
  SetOutPath "$INSTDIR"
  Delete "$Wdm600Stage\WKS600L.SYS"
  Delete "$Wdm600Stage\WKS600U.SYS"
  RMDir "$Wdm600Stage"
FunctionEnd
!ifdef L95 | LNT4
Section "-WDM 6.00 CNG companion"
  ${If} $Maintenance == 1
  ${AndIf} $Target == "6.00"
    StrCpy $BaseOperation "place RDCCNG.SYS for WDM 6.00"
    Call Wdm600CngPath
    Call Wdm600CngApply
    IfErrors 0 +2
      Call MaintenanceFailed
    StrCpy $BaseOperation ""
  ${EndIf}
SectionEnd
!endif

!include "setup_kmdf.nsh"
!include "setup_kmdf98.nsh"
!ifdef KMDF_OWN_9X
  !include "setup_kmdf_legacy.nsh"
!endif

Section "-Native add-on result"
  ${If} $Maintenance == 1
    Call SaveMaintenanceLevels
!ifdef L95 | LNT4
    ${If} $Target != "6.00"
      StrCpy $BaseOperation "remove RDCCNG.SYS after lowering the WDM level"
      Call Wdm600CngPath
      Call Wdm600CngRemove
      IfErrors 0 +2
        Call MaintenanceFailed
      StrCpy $BaseOperation ""
    ${EndIf}
!endif
  ${Else}
    Call FinishNativeAddon
  ${EndIf}
SectionEnd

; An upgrade ends here: the receipt, then the version, and neither when a
; component failed. Until then the next run is an upgrade again.
Section "-Publish kit version"
  ${If} $UpgradeFrom == ""
  ${AndIf} $AdoptLegacyKit != 1
    Goto version_done
  ${EndIf}
  ${If} $SetupComponentFailed == 1
    SetErrorLevel 2
    ${If} $UpgradeFrom != ""
      Push "Setup: a component failed; the installed kit version was kept."
      Call AppendSetupLog
      MessageBox MB_OK|MB_ICONEXCLAMATION "The upgrade is not finished, because a component could not be installed. Run Setup again to retry." /SD IDOK
    ${EndIf}
  ${Else}
    ; Windows 95, 98 and Me: what the version vouches for must be stored.
    StrCpy $BaseOperation "verify the registry entries"
    Call CheckRegistry9x
    StrCmp $RegistryFlushBad "" 0 version_failed
    StrCpy $BaseOperation "publish DESKTOP.VER"
    Call PublishDesktopReceipt
    IfErrors version_failed
    ReadRegStr $0 HKLM "${ARP}" "DisplayVersion"
    ${If} $0 != "${KIT_VERSION}"
      ClearErrors
      StrCpy $BaseOperation "publish DisplayVersion"
      WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"
      IfErrors version_failed
      !insertmacro FlushSetupKey "${ARP}" version_not_stored
    ${EndIf}
    StrCpy $VersionPublished 1
  ${EndIf}
  Goto version_done
  version_not_stored:
    ; Other packages read this value: a failed upgrade must not show this version.
    ${If} $UpgradeFrom != ""
      WriteRegStr HKLM "${ARP}" "DisplayVersion" "$UpgradeFrom"
    ${EndIf}
  version_failed:
    Call MaintenanceFailed
  version_done:
SectionEnd

; Windows 95, 98 and Me can lose registry writes that have not reached disk
; when the system stops soon after Setup (a forced power off at the restart):
; flush both HKLM trees that Setup writes before offering a restart.
!macro RegistryFlushFunction prefix
Function ${prefix}FlushRegistry9x
  StrCpy $RegistryFlushBad ""
  ${If} ${IsNT}
    Return
  ${EndIf}
  Push $0
  Push $1
  Push $2
  Push $3
  !insertmacro FlushSetupKey "System" system_bad
  system_next:
  !insertmacro FlushSetupKey "Software" software_bad
  Goto done
  system_bad:
    StrCpy $RegistryFlushBad "HKEY_LOCAL_MACHINE\System did not flush (error $SetupFlushStatus)"
    Goto system_next
  software_bad:
    StrCpy $RegistryFlushBad "HKEY_LOCAL_MACHINE\Software did not flush (error $SetupFlushStatus)"
  done:
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd
!macroend
!insertmacro RegistryFlushFunction ""
!insertmacro RegistryFlushFunction "un."

!macro CheckSetupValue9x kind key name expected
  ClearErrors
  ReadReg${kind} $0 HKLM "${key}" "${name}"
  ${If} ${Errors}
  !if "${kind}" == "DWORD"
    ${OrIf} $0 <> ${expected}
  !else
    ${OrIf} $0 != "${expected}"
  !endif
    StrCpy $RegistryFlushBad "HKLM\${key}, ${name} did not read back"
    Goto verified
  ${EndIf}
!macroend

; The completed registrations, read back from the registry after the
; flush; $RegistryFlushBad names the first that is not there.
Function CheckRegistry9x
  Call FlushRegistry9x
  ${If} ${IsNT}
  ${OrIf} $RegistryFlushBad != ""
    Return
  ${EndIf}
  ${If} $Kmdf98Why != ""
    StrCpy $RegistryFlushBad "$Kmdf98Why"
    Return
  ${EndIf}
  Push $0
  Push $1
  ${If} $VersionPublished == 1
    !insertmacro CheckSetupValue9x Str "${ARP}" "DisplayVersion" "${KIT_VERSION}"
  ${ElseIf} $UpgradeFrom != ""
    ReadRegStr $0 HKLM "${ARP}" "DisplayVersion"
    ${If} $0 != ""
    ${AndIf} $0 != $UpgradeFrom
      StrCpy $RegistryFlushBad "HKLM\${ARP}, DisplayVersion did not read back"
      Goto verified
    ${EndIf}
  ${EndIf}
!ifdef L95
  ${If} $Upgrade95Active != ""
    !insertmacro CheckSetupValue9x Str "${VXD}" "StaticVxD" "$Upgrade95Active"
  ${ElseIf} $Wdm95RegistrationStarted == 1
  ${AndIf} $NativeWdm == ""
    !insertmacro CheckSetupValue9x Str "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"
  ${EndIf}
!endif
  ${If} $Wdm95RegistrationStarted == 1
    !insertmacro CheckSetupValue9x Str "${ARP}" "InstallLocation" "$INSTDIR"
    !insertmacro CheckSetupValue9x Str "${ARP}" "UninstallString" '$\"$INSTDIR\UNINST.EXE$\"'
  ${EndIf}
  ${If} $Wdm120Placed == "1"
  ${OrIf} $InstalledWdm120 == "1"
    ; The second name stays when the drive was not flushed (issue 0044).
    ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
    ${If} $0 != "${W120SIDE}"
    ${OrIfNot} ${FileExists} "${W120SIDE}"
      !insertmacro CheckSetupValue9x Str "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
    ${EndIf}
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "Wdm120Supplement" 1
  ${EndIf}
  ${If} $Wdm120Placed == "1"
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "Wdm600Files" 1
    IntOp $1 $Approximate + 0
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "WdmApproximate" $1
  ${EndIf}
  verified:
  ClearErrors
  Pop $1
  Pop $0
FunctionEnd

; After everything that can fail on NT 4.0 (the section after this one checks
; nothing there): a Setup that does not finish leaves the start of the driver
; host as it was.
Section "-Driver host start"
  ${If} ${IsWinNT4}
    ; A driver host that is there starts with Windows from now on, unless
    ; the user chose otherwise (design record 0190). The kit is installed
    ; whatever this answers; 3 is a PC that starts from USB.
    StrCpy $0 -1
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" early auto' $0
    Call SettleSystemHive
    ClearErrors
    ${If} $0 != 0
    ${AndIf} $0 != 3
      Push "Setup: HOSTCTL early auto did not finish (exit $0). Run HOSTCTL early on."
      Call AppendSetupLog
      DetailPrint "Early start could not be set. Run HOSTCTL early on."
    ${EndIf}
  ${EndIf}
SectionEnd

; The last install section on 9x: verify the registry before reporting
; success or requesting a restart.
Section "-Registry durability"
  Call CheckRegistry9x
  ${If} $RegistryFlushBad != ""
    ${If} $UpgradeFrom != ""
      ; As in the section before: a failed upgrade must not show its version.
      WriteRegStr HKLM "${ARP}" "DisplayVersion" "$UpgradeFrom"
    ${EndIf}
    SetRebootFlag false
    SetErrorLevel 2
    Push "Setup failed: Windows did not store its registry entries: $RegistryFlushBad."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Setup could not confirm that Windows stored its registry entries: $RegistryFlushBad. The installation is not complete. Run Setup again before you rely on it." /SD IDOK
    Abort
  ${EndIf}
SectionEnd

; Native defaults copied no base driver. Remove the registration when every
; selected add-on failed, unless a partial install still needs the uninstaller.
Function FinishNativeAddon
  ${If} $NativeWdm == ""
  ${OrIf} $NativeAddon != 1
  ${OrIf} $RepairInstall != ""
  ${OrIf} $NativeAddonInstalled == 1
  ${OrIf} $Wdm120Placed != ""
  ${OrIf} $KmdfInstalled != ""
    Return
  ${EndIf}
  SetErrorLevel 2
  !insertmacro RemoveKitRecords
  ReadRegStr $0 HKLM "${ARP}" "DisplayName"
  ReadRegStr $1 HKLM "${ARP}" "UninstallString"
  ${If} $0 != ""
  ${OrIf} $1 != ""
    Push "Setup aborted: Could not remove the Add/Remove Programs entry. Run Uninstall to retry."
    Call AppendSetupLog
    Abort "Could not remove the Add/Remove Programs entry. Run Uninstall to retry."
  ${EndIf}
  SetOutPath "$WINDIR"
  Delete /REBOOTOK "$INSTDIR\${DESKTOP_RECEIPT}"
  Delete /REBOOTOK "$INSTDIR\UNINST.EXE"
  Delete /REBOOTOK "$INSTDIR\INFO.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\INFCONV.EXE"
  Delete /REBOOTOK "$INSTDIR\INFCONVC.EXE"
  !insertmacro RemoveDesktopStartMenu
  RMDir /REBOOTOK "$INSTDIR\HOST"
  RMDir /REBOOTOK "$INSTDIR"
  Abort
FunctionEnd

!macro DefineRemove98Supplement prefix
Function ${prefix}Remove98Supplement
  ; Verify the registration before writing the retry state. A missing
  ; registration is normal after an interrupted removal or install.
  ClearErrors
  ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
  IfErrors 0 compare
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${W120VXD}", i 0, i 0x20019, *i .r3) i .r2'
  StrCmp $2 2 start_removal
  StrCmp $2 0 0 failed
  System::Call 'advapi32::RegQueryValueExA(i r3, t "StaticVxD", i 0, i 0, i 0, *i .r4) i .r2'
  System::Call 'advapi32::RegCloseKey(i r3)'
  StrCmp $2 2 start_removal failed
  compare:
  ; The second name is left only by a refresh cut off mid-swap (0179).
  StrCmp $0 "${W120SIDE}" start_removal
  StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" 0 failed
  start_removal:
  ; State 3 retains ownership during removal. Setup resumes it before
  ; changing the selected level, and Uninstall can retry after a restart.
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 3
  IfErrors failed
  ; The retry state is on disk before the unregistration (0179).
  !insertmacro FlushSetupKey "${ARP}" failed
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 2, *i .r3) i .r2'
  StrCmp $2 0 0 failed
  System::Call 'advapi32::RegDeleteValueA(i r3, t "WdmApproximate") i .r2'
  System::Call 'advapi32::RegCloseKey(i r3)'
  StrCmp $2 0 +2
  StrCmp $2 2 0 failed
  StrCmp $0 "" unregistered
  ClearErrors
  DeleteRegValue HKLM "${W120VXD}" "StaticVxD"
  IfErrors failed
  unregistered:
  ; The unregistration is on disk before any file it named goes, also when
  ; an earlier attempt already removed the value in memory (0179).
  !insertmacro FlushSetupKey "System" failed
  DeleteRegKey /ifempty HKLM "${W120VXD}"
  Push "$SYSDIR\WKW120\WKW120"
  Push "VXD"
  Call ${prefix}DropVxd
  Push "$WINDIR\WINWDM\WKW120S"
  Push "VXD"
  Call ${prefix}DropVxd
  Delete "$SYSDIR\WKW120\WKW120.VXD"
  Delete "$SYSDIR\WKW120\WKW120.N16"
  Delete "$WINDIR\WINWDM\WKW120S.N16"
  Delete "$SYSDIR\WKW120\WKW120.SYS"
  Delete "$SYSDIR\WKW120\WKW1209.SYS"
  Delete "$SYSDIR\WKW120\RDCCNG.SYS"
  Push "$SYSDIR\WKW120"
  Call ${prefix}Delete98Detectors
  StrCmp $0 0 0 failed
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" failed
  IfFileExists "$SYSDIR\WKW120\WKW120.SYS" failed
  IfFileExists "$SYSDIR\WKW120\WKW1209.SYS" failed
  IfFileExists "$SYSDIR\WKW120\RDCCNG.SYS" failed
  ; Side folders and the second VxD name a failed maintenance replacement
  ; may have left.
  RMDir /r "$SYSDIR\WKW120.NEW"
  ; The set aside folder can still have the live one's name on the disk: it
  ; stays when the drive was not flushed.
  ${If} $Drive9xFlushed == 1
    Call ${prefix}Discard98Supplement
    IfFileExists "$SYSDIR\WKW120.OLD\*.*" failed
  ${EndIf}
  RMDir "$SYSDIR\WKW120"
  Delete "${W120SIDE}"
  IfFileExists "$SYSDIR\WKW120.NEW\*.*" failed
  IfFileExists "${W120SIDE}" failed
  ; Only an empty folder, which a kit recorded elsewhere leaves, goes here.
  RMDir "$WINDIR\WINWDM"
  DeleteRegValue HKLM "${ARP}" "Wdm600Files"
  ClearErrors
  DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"
  Return
  failed:
  SetErrors
FunctionEnd
!macroend

; Issue 0045: the replaced set goes from WKW120.OLD by the kit's own names, as
; the removal above takes them from the folder, and everything else there, files
; and folders of others, moves into the live folder, under a name of its own
; where its name is taken. What cannot move stays in WKW120.OLD.
!macro Discard98SupplementFunction prefix
; $5 is 1 when $3 is the name of a detector, as all kits since 1.5 have them:
; WKD and five digits, WKDCNG and two digits, or one of four. Changes $4.
Function ${prefix}Detector98Name
  StrCpy $5 $3 3
  StrCmp $5 "WKD" 0 other
  StrCmp $3 "WKDREML.SYS" detector
  StrCmp $3 "WKDSEH3.SYS" detector
  StrCmp $3 "WKDUSBD.SYS" detector
  StrCmp $3 "WKDUSBP.SYS" detector
  StrCpy $5 $3 "" 8
  StrCmp $5 ".SYS" 0 other
  StrCpy $5 3
  StrCpy $4 $3 3 3
  StrCmp $4 "CNG" 0 digit
    StrCpy $5 6
  digit:
    StrCpy $4 $3 1 $5
    ; A letter has the value 0.
    Push $4
    IntOp $4 $4 + 0
    Exch $5
    StrCmp $4 $5 0 no_digit
    Pop $5
    IntOp $5 $5 + 1
    StrCmp $5 8 detector digit
  no_digit:
  Pop $5
  other:
  StrCpy $5 0
  Return
  detector:
  StrCpy $5 1
FunctionEnd
; $5 is 1 when the file $1\$3 is a detector by what it holds: 1024 bytes, each
; the same image but for its imports in every kit. One that is held so that it
; cannot be read counts as one: then it cannot go either, and the removal
; keeps its record for the next try. Changes $4.
Function ${prefix}Detector98Image
  Push $0
  Push $2
  StrCpy $5 1
  System::Call 'kernel32::CreateFileA(t "$1\$3", i 0x80000000, i 7, p 0, i 3, i 0, p 0) p .r2'
  StrCmp $2 -1 image_end
  StrCpy $5 0
  System::Alloc 1028
  Pop $0
  StrCpy $4 0
  System::Call 'kernel32::ReadFile(p r2, p r0, i 1025, *i .r4, p 0)'
  System::Call 'kernel32::CloseHandle(p r2)'
  StrCmp $4 1024 0 image_free
  ; "MZ" and zeros, e_lfanew 0x40, and "PE" there.
  System::Call '*$0(i .r2, i .r4)'
  StrCmp "$2,$4" "23117,0" 0 image_free
  System::Call '*$0(&i60, i .r2, i .r4)'
  StrCmp "$2,$4" "64,17744" 0 image_free
  StrCpy $5 1
  image_free:
  System::Free $0
  image_end:
  Pop $2
  Pop $0
FunctionEnd
; Push a folder: its detectors go; $0 is 1 when one stays. A file with such a
; name that holds something else is another's.
Function ${prefix}Delete98Detectors
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $0 0
  ClearErrors
  FindFirst $2 $3 "$1\WKD*.SYS"
  detector:
    StrCmp $3 "" detectors_end
    Call ${prefix}Detector98Name
    StrCmp $5 1 0 detector_next
    Call ${prefix}Detector98Image
    StrCmp $5 1 0 detector_next
    Delete "$1\$3"
    IfFileExists "$1\$3" 0 detector_next
      StrCpy $0 1
  detector_next:
    FindNext $2 $3
    Goto detector
  detectors_end:
  FindClose $2
  ClearErrors
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
Function ${prefix}Discard98Supplement
  Push $0
  Push $1
  Push $2
  Push $3
  Delete "$SYSDIR\WKW120.OLD\WKW120.VXD"
  Delete "$SYSDIR\WKW120.OLD\WKW120.N16"
  Delete "$SYSDIR\WKW120.OLD\WKW120.SYS"
  Delete "$SYSDIR\WKW120.OLD\WKW1209.SYS"
  Delete "$SYSDIR\WKW120.OLD\RDCCNG.SYS"
  Push "$SYSDIR\WKW120.OLD"
  Call ${prefix}Delete98Detectors
  StrCmp $0 0 0 discard_end
  ; A listing of its own for each move: the folder changes under it.
  discard_next:
  ClearErrors
  FindFirst $0 $1 "$SYSDIR\WKW120.OLD\*.*"
  discard_name:
    StrCmp $1 "" discard_listed
    StrCmp $1 "." discard_skip
    StrCmp $1 ".." discard_skip
    FindClose $0
    CreateDirectory "$SYSDIR\WKW120"
    StrCpy $2 0
    StrCpy $3 $1
    discard_taken:
    IfFileExists "$SYSDIR\WKW120\$3" 0 discard_move
      IntOp $2 $2 + 1
      StrCpy $3 "$1.$2"
      IntCmp $2 999 discard_end discard_taken discard_end
    discard_move:
    ClearErrors
    Rename "$SYSDIR\WKW120.OLD\$1" "$SYSDIR\WKW120\$3"
    IfErrors discard_end discard_next
  discard_skip:
    FindNext $0 $1
    Goto discard_name
  discard_listed:
  FindClose $0
  RMDir "$SYSDIR\WKW120.OLD"
  discard_end:
  ClearErrors
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd
!macroend
!insertmacro Discard98SupplementFunction ""
!insertmacro Discard98SupplementFunction "un."
!insertmacro DefineRemove98Supplement ""
!insertmacro DefineRemove98Supplement "un."

; Any maintenance on Windows 98 or Me with the supplement installed, first
; (the base section, after the refusals that stop before any write and
; before any later step that can abort; again in the
; supplement's section, where it finds nothing): a replacement (below) cut
; off between its two folder renames leaves the installed set in WKW120.OLD
; and no WKW120, where the VxD's StaticVxD points; it is put back. One cut
; off after the second rename, before Wdm600Files is written or WKW120.OLD
; removed, leaves the new set live and whole and the replaced set in
; WKW120.OLD, which is then removed, so that the run (and a 6.00 replacement
; in it) goes on. Both folders with no whole live set are refused, with the
; remedy named.
Function Recover98Supplement
  IfFileExists "$SYSDIR\WKW120\*.*" recover_live
  ; Under the second name (0179) the set aside folder goes back whatever it
  ; holds: the refresh of this run then brings this kit's set under it.
  ClearErrors
  ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
  IfErrors recover_old_whole
  StrCmp $0 "${W120SIDE}" 0 recover_old_whole
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" recover_old_back recover_done
  recover_old_whole:
  IfFileExists "$SYSDIR\WKW120.OLD\WKW120.VXD" 0 recover_done
  recover_old_back:
  ClearErrors
  Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"
  IfErrors 0 recover_put_back
    SetErrorLevel 3
    Push "Setup could not put back the WDM supplement kept in $SYSDIR\WKW120.OLD. Remove the kit before restarting."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Setup could not put back the WDM supplement kept in $SYSDIR\WKW120.OLD. Remove the kit before restarting." /SD IDOK
    Abort
  recover_put_back:
    DetailPrint "Put back the WDM supplement kept in $SYSDIR\WKW120.OLD."
    ; As far as the system lets Setup ask (record 0179, section 3.4).
    !insertmacro FlushSetupDrive9x "$SYSDIR" recover_put_back_volume
    recover_put_back_volume:
    Goto recover_done
  recover_live:
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" 0 recover_done
  ; The set aside folder goes only beside a live folder that holds every file
  ; of this kit's set byte for byte; a file more is no harm. No set records an
  ; identity of its own, so no other set is known to be complete: beside it,
  ; or one that cannot be compared, both stay, Setup stops and the log says
  ; so. Which folder is the better one is not known, and neither is deleted on
  ; a guess. An unreadable value keeps it too.
  ClearErrors
  ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
  IfErrors recover_refused
  StrCmp $0 "${W120SIDE}" recover_live_side
  StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" recover_live_check recover_refused
  recover_live_side:
  IfFileExists "${W120SIDE}" 0 recover_refused
  recover_live_check:
  StrCpy $Wdm120ExtraOk 1
  Call Supplement98Current
  StrCpy $Wdm120ExtraOk ""
  IfErrors recover_refused
  recover_live_whole:
  ; The live folder's name is on the disk before the other's files go.
  ; Without that both stay, and the next run asks again.
  !insertmacro FlushSetupDrive9x "$SYSDIR" recover_end
  Call Discard98Supplement
  Call Report98Left
  Goto recover_done
  recover_refused:
    SetErrorLevel 3
    Push "Setup could not finish recovering the WDM supplement. Files may remain in $SYSDIR\WKW120 and $SYSDIR\WKW120.OLD. Remove the kit and install this one."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Setup could not finish recovering the WDM supplement. Files may remain in $SYSDIR\WKW120 and $SYSDIR\WKW120.OLD. Remove the kit and install this one." /SD IDOK
    Abort
  recover_unnamed:
    ; The set is whole; the folder's name may not be on disk.
    SetErrorLevel 2
    Push "Setup could not finish registering the WDM supplement in $SYSDIR\WKW120. Run Setup again before restarting Windows."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Setup could not finish registering the WDM supplement in $SYSDIR\WKW120. Run Setup again before restarting Windows." /SD IDOK
    Abort
  recover_done:
  ; A refresh cut off while StaticVxD held the second name (0179): the
  ; folder is whole again here, so its VxD is named again, on disk. The
  ; second file stays: a start since the cut can have put its name into the
  ; registry copy Windows goes back to (RB00x.CAB). Uninstall ends it. An
  ; unreadable value, or one that names another place, leaves the staging
  ; folder alone.
  ClearErrors
  ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
  IfErrors recover_end
  StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" recover_side_done
  StrCmp $0 "${W120SIDE}" 0 recover_end
  ; Only this kit's whole set in the folder is named again; any other keeps
  ; the second name, a whole VxD, and the refresh of this run brings this
  ; kit's set and names it.
  Call Supplement98Current
  IfErrors recover_side_done
  ; The folder's renames as far as the system lets Setup ask, before its
  ; VxD is named.
  ; Without that the second name stays, which is a whole VxD as well.
  !insertmacro FlushSetupDrive9x "$SYSDIR" recover_side_done
  ClearErrors
  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
  IfErrors recover_unnamed
  !insertmacro FlushSetupKey "System" recover_unnamed
  DetailPrint "Named the WDM supplement in $SYSDIR\WKW120 again."
  recover_side_done:
  ; The staging folder of a cut-off refresh: nothing names it, and a refresh
  ; stages its own again. One that cannot go stays for the next run.
  RMDir /r "$SYSDIR\WKW120.NEW"
  recover_end:
  ClearErrors
FunctionEnd

; Maintenance on Windows 98 or Me: the supplement an earlier kit placed is
; replaced by this kit's files before WDM 6.00 is set, since the earlier VxD
; drops value 2 and the next boot would fall back to the default level. The
; kit's files are first written whole into WKW120.NEW beside the folder and
; checked there; then two folder renames swap the sets (WKW120 to WKW120.OLD,
; WKW120.NEW to WKW120), so the live folder is never a mix of the two. A
; failed second rename moves the installed set back. A WKW120.OLD left by an
; interrupted run is never deleted here: Recover98Supplement put it back (no
; WKW120) or removed it (a whole WKW120) before this; one still there is
; refused.
; Sets the error flag when the supplement was not replaced, and
; $Wdm120Damaged to 1 when the installed set could not be put back.
Function Refresh98Supplement
  StrCpy $Wdm120Damaged ""
  StrCpy $Wdm120Resume 0
  ; A second file from before stays at the end too: a registry copy that
  ; Windows goes back to can name it.
  StrCpy $Wdm120SideWas 0
  IfFileExists "${W120SIDE}" 0 +2
    StrCpy $Wdm120SideWas 1
  ClearErrors
  ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
  IfErrors refresh_refused
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" refresh_refused
  ; A run left on the second name over a folder that is not whole: that
  ; whole VxD stays named while this kit's set moves in.
  StrCmp $0 "${W120SIDE}" 0 refresh_primary
  IfFileExists "${W120SIDE}" 0 refresh_refused
  StrCpy $Wdm120Resume 1
  ; The second name must be the one on disk before a folder moves. If it
  ; cannot be flushed, Setup must run again before Windows restarts.
  !insertmacro FlushSetupKey "System" refresh_resume_failed
  Goto refresh_stage
  refresh_primary:
  StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" 0 refresh_refused
  ; A second file left from before is written anew only once the folder's
  ; name is on disk, and not at all when it is this kit's.
  IfFileExists "${W120SIDE}" 0 refresh_stage
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" refresh_side_old
    ; The folder's VxD is gone and the second file is the only one left: it
    ; is named again, on disk, and this kit's set moves in under it.
    ClearErrors
    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"
    IfErrors refresh_resume_failed
    StrCpy $Wdm120Resume 1
    !insertmacro FlushSetupKey "System" refresh_resume_failed
    Goto refresh_stage
  refresh_side_old:
  !insertmacro FlushSetupKey "System" refresh_resume_failed
  refresh_stage:
  ; After the registration is settled above, so that no failure from here on
  ; hides a name that may not be on disk.
  RMDir /r "$SYSDIR\WKW120.NEW"
  IfFileExists "$SYSDIR\WKW120.NEW\*.*" 0 refresh_stage_clear
    StrCmp $Wdm120Resume 1 refresh_resume_failed refresh_refused
  refresh_stage_clear:
  ClearErrors
  SetOutPath "$SYSDIR\WKW120.NEW"
!ifdef L98ME
  File "../build/WKW120.VXD"
!endif
!ifdef L98ME
  File "../build/W120/WKW120.SYS"
!endif
!ifdef L98ME
  File "../build/W120/WKW1209.SYS"
!endif
!ifdef L98ME
  File "../build/RDCCNG.SYS"
!endif
!ifdef L98ME
  File "../build/detect/WKD*.SYS"
!endif
  SetOutPath "$INSTDIR"
  IfErrors refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKW120.VXD" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKW120.SYS" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKW1209.SYS" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\RDCCNG.SYS" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKD*.SYS" 0 refresh_clean
  ; Each staged file is flushed before anything names the set.
  StrCpy $R7 "$SYSDIR\WKW120.NEW"
  ClearErrors
  Call Supplement98First
  refresh_flush_next:
    IfErrors refresh_clean
    StrCmp $6 "" refresh_flush_end
    !insertmacro FlushSetupPath "$SYSDIR\WKW120.NEW\$6" refresh_flush_failed
    Call Supplement98Step
    Goto refresh_flush_next
  refresh_flush_failed:
    System::Call 'kernel32::FindClose(p $W120Find)'
    System::Free $W120Data
    Goto refresh_clean
  refresh_flush_end:
  ; The second name (0179, as record 0177 gives Windows 95 two names): this
  ; kit's VxD is written outside the folder, checked and flushed, and
  ; StaticVxD names it, flushed, before either folder rename. A start cut
  ; off in the swap so loads a whole VxD instead of stopping at a missing
  ; device file.
  StrCmp $Wdm120Resume 1 refresh_named
  ClearErrors
  CreateDirectory "$WINDIR\WINWDM"
  IfErrors refresh_clean
  StrCpy $R8 "$SYSDIR\WKW120.NEW\WKW120.VXD"
  StrCpy $R9 "${W120SIDE}"
  Call SameFiles
  IfErrors 0 refresh_side_whole
  ClearErrors
!ifdef L98ME
  File "/oname=$WINDIR\WINWDM\WKW120S.N16" "../build/WKW120.VXD"
!endif
  IfErrors refresh_clean
  StrCpy $R8 "$SYSDIR\WKW120.NEW\WKW120.VXD"
  StrCpy $R9 "$WINDIR\WINWDM\WKW120S.N16"
  Call SameFiles
  IfErrors refresh_clean
  Push "$WINDIR\WINWDM\WKW120S"
  Push "VXD"
  Call PlaceVxd
  IfErrors refresh_clean
  refresh_side_whole:
  ClearErrors
  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "${W120SIDE}"
  IfErrors refresh_unnamed
  !insertmacro FlushSetupKey "System" refresh_unnamed
  refresh_named:
  ; An installed folder that lost files still holds the rest: it is set
  ; aside whole. No folder at all leaves only the new set to move in.
  IfFileExists "$SYSDIR\WKW120\*.*" 0 refresh_into
  ClearErrors
  Rename "$SYSDIR\WKW120" "$SYSDIR\WKW120.OLD"
  IfErrors refresh_unnamed
  IfFileExists "$SYSDIR\WKW120\*.*" refresh_restore
  refresh_into:
  ClearErrors
  Rename "$SYSDIR\WKW120.NEW" "$SYSDIR\WKW120"
  IfErrors refresh_restore
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" 0 refresh_swap_back
  IfFileExists "$SYSDIR\WKW120\WKW120.SYS" 0 refresh_swap_back
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
  IfErrors refresh_swap_back
  ; The renames reach the disk before the folder's VxD is named again and the
  ; old set goes (issue 0044). Without that the second name and the old set
  ; stay, and the next run ends it.
  !insertmacro FlushSetupDrive9x "$SYSDIR" refresh_kept
  ; This kit's set is live and recorded; the folder's VxD is named again.
  ; Until that name is on disk the second file stays.
  ClearErrors
  WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
  IfErrors refresh_new_live
  !insertmacro FlushSetupKey "System" refresh_new_live
  Call Discard98Supplement
  Call Report98Left
  ${If} $Wdm120SideWas != 1
    Push "$WINDIR\WINWDM\WKW120S"
    Push "VXD"
    Call DropVxd
  ${EndIf}
  ClearErrors
  Return
  refresh_kept:
    ClearErrors
    Return
  refresh_swap_back:
    ; This kit's set is in place but cannot be recorded: it goes back to
    ; WKW120.NEW and the installed set returns.
    ClearErrors
    Rename "$SYSDIR\WKW120" "$SYSDIR\WKW120.NEW"
    IfErrors refresh_new_live
  refresh_restore:
    IfFileExists "$SYSDIR\WKW120.OLD\*.*" 0 refresh_unnamed
    ClearErrors
    Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"
    IfErrors refresh_damaged
    !insertmacro FlushSetupDrive9x "$SYSDIR" refresh_side_kept
  refresh_unnamed:
    ; The installed set is back in the folder: its VxD is named again, on
    ; disk, before the second file goes. A folder without its VxD, and a
    ; resumed run, whose folder was not whole, keep the second name, a
    ; whole VxD.
    StrCmp $Wdm120Resume 1 refresh_side_kept
    IfFileExists "$SYSDIR\WKW120\WKW120.VXD" 0 refresh_side_kept
    ClearErrors
    WriteRegStr HKLM "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
    IfErrors refresh_side_kept
    !insertmacro FlushSetupKey "System" refresh_side_kept
  refresh_clean:
    SetOutPath "$INSTDIR"
    RMDir /r "$SYSDIR\WKW120.NEW"
    StrCmp $Wdm120Resume 1 refresh_resume_failed
    ${If} $Wdm120SideWas != 1
      Push "$WINDIR\WINWDM\WKW120S"
      Push "VXD"
      Call DropVxd
    ${EndIf}
  refresh_refused:
    SetErrors
    Return
  refresh_new_live:
    ; This kit's set is live in the folder and StaticVxD still names the
    ; second file, the same VxD: the next run names the folder's again.
    StrCpy $Wdm120Damaged 2
    SetErrors
    Return
  refresh_side_kept:
    ; The installed set is in the folder and StaticVxD still names the
    ; second file; Recover98Supplement names the folder's VxD next time.
    StrCpy $Wdm120Damaged 3
    SetErrors
    Return
  refresh_resume_failed:
    StrCpy $Wdm120Damaged 3
    SetErrors
    Return
  refresh_damaged:
    StrCpy $Wdm120Damaged 1
    SetErrors
FunctionEnd

; What another program holds open cannot move; the next run tries again.
Function Report98Left
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" 0 left_none
    Push "Setup left files in $SYSDIR\WKW120.OLD that it could not move to $SYSDIR\WKW120. Close the programs that use them and run Setup again."
    Call AppendSetupLog
  left_none:
  ClearErrors
FunctionEnd

; Walks the files of folder $R7 one at a time: Supplement98First gives the
; first name in $6, Supplement98Step the next, and "" once the folder is
; listed to its end. Only ERROR_NO_MORE_FILES (18) ends a listing; any other
; failure sets the error flag and ends the walk. Folders are passed over in
; a loop. Changes $6 alone; one walk at a time.
Function Supplement98First
  Push $0
  Push $1
  StrCpy $6 ""
  System::Alloc 320
  Pop $W120Data
  StrCmp $W120Data 0 first_failed
  System::Call 'kernel32::FindFirstFileA(t "$R7\*.*", p $W120Data) p .r0 ?e'
  Pop $1
  StrCmp $0 -1 first_free
  StrCpy $W120Find $0
  ; WIN32_FIND_DATAA: dwFileAttributes first, cFileName at offset 44.
  System::Call '*$W120Data(i .r0, &i40, &m260 .r6)'
  IntOp $0 $0 & 0x10
  StrCmp $0 0 first_file
  Pop $1
  Pop $0
  Call Supplement98Step
  Return
  first_file:
  Pop $1
  Pop $0
  ClearErrors
  Return
  first_free:
    System::Free $W120Data
  first_failed:
  Pop $1
  Pop $0
  SetErrors
FunctionEnd

Function Supplement98Step
  Push $0
  Push $1
  step_next:
  System::Call 'kernel32::FindNextFileA(p $W120Find, p $W120Data) i .r0 ?e'
  Pop $1
  StrCmp $0 0 step_end
  System::Call '*$W120Data(i .r0, &i40, &m260 .r6)'
  IntOp $0 $0 & 0x10
  StrCmp $0 0 0 step_next
  Pop $1
  Pop $0
  ClearErrors
  Return
  step_end:
  System::Call 'kernel32::FindClose(p $W120Find)'
  System::Free $W120Data
  StrCpy $6 ""
  StrCmp $1 18 0 step_failed
  Pop $1
  Pop $0
  ClearErrors
  Return
  step_failed:
  Pop $1
  Pop $0
  SetErrors
FunctionEnd

; $R8 is 1 when $6 is a name of the kit's supplement, as a removal takes them.
Function Supplement98Ours
  StrCpy $R8 1
  StrCmp $6 "WKW120.VXD" ours
  StrCmp $6 "WKW120.N16" ours
  StrCmp $6 "WKW120.SYS" ours
  StrCmp $6 "WKW1209.SYS" ours
  StrCmp $6 "RDCCNG.SYS" ours
  Push $3
  Push $4
  Push $5
  StrCpy $3 $6
  Call Detector98Name
  StrCpy $R8 $5
  Pop $5
  Pop $4
  Pop $3
  ours:
FunctionEnd

; Clears the error flag when the installed supplement (System\WKW120) is this
; kit's set, file for file and byte for byte, and sets it otherwise or when
; either folder cannot be listed to its end. Preserves the registers.
Function Supplement98Current
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $8
  Push $R5
  Push $R6
  Push $R7
  Push $R8
  Push $R9
  StrCpy $Wdm120Refresh 1
  InitPluginsDir
  RMDir /r "$PLUGINSDIR\W120KIT"
  ClearErrors
  SetOutPath "$PLUGINSDIR\W120KIT"
!ifdef L98ME
  File "../build/WKW120.VXD"
!endif
!ifdef L98ME
  File "../build/W120/WKW120.SYS"
!endif
!ifdef L98ME
  File "../build/W120/WKW1209.SYS"
!endif
!ifdef L98ME
  File "../build/RDCCNG.SYS"
!endif
!ifdef L98ME
  File "../build/detect/WKD*.SYS"
!endif
  SetOutPath "$INSTDIR"
  IfErrors current_done
  ; Each of this kit's files is installed with the same bytes.
  StrCpy $7 0
  StrCpy $8 0
  StrCpy $R7 "$PLUGINSDIR\W120KIT"
  ClearErrors
  Call Supplement98First
  current_kit:
    IfErrors current_done
    StrCmp $6 "" current_kit_done
    IntOp $7 $7 + 1
    StrCpy $R8 "$PLUGINSDIR\W120KIT\$6"
    StrCpy $R9 "$SYSDIR\WKW120\$6"
    Call SameFiles
    IfErrors current_abandon
    Call Supplement98Step
    Goto current_kit
  current_kit_done:
  ; Recovery asks for this kit's files alone.
  StrCmp $Wdm120ExtraOk 1 0 current_list
  IntCmp $7 0 current_done
  StrCpy $Wdm120Refresh 0
  Goto current_done
  current_list:
  ; And the folder holds no supplement file this kit does not bring, by the
  ; names a removal takes; another file there is not a kit's and is no reason
  ; to replace the set.
  StrCpy $R7 "$SYSDIR\WKW120"
  ClearErrors
  Call Supplement98First
  current_live:
    IfErrors current_done
    StrCmp $6 "" current_live_done
    Call Supplement98Ours
    StrCmp $R8 1 0 current_live_next
    IfFileExists "$PLUGINSDIR\W120KIT\$6" current_live_count
    ; A name of a detector on something else is another's.
    StrCpy $1 "$SYSDIR\WKW120"
    StrCpy $3 $6
    Call Detector98Image
    StrCmp $5 1 current_abandon current_live_next
  current_live_count:
    IntOp $8 $8 + 1
  current_live_next:
    Call Supplement98Step
    Goto current_live
  current_abandon:
    System::Call 'kernel32::FindClose(p $W120Find)'
    System::Free $W120Data
    Goto current_done
  current_live_done:
  ; Both folders listed to their ends: the same names, as many of each.
  IntCmp $7 0 current_done
  IntCmp $7 $8 0 current_done current_done
  StrCpy $Wdm120Refresh 0
  current_done:
  RMDir /r "$PLUGINSDIR\W120KIT"
  Pop $R9
  Pop $R8
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
  ClearErrors
  StrCmp $Wdm120Refresh 0 +2
    SetErrors
FunctionEnd

; Issue 0036: Setup writes the count of stubs before it moves the next one,
; whose staged copy in the kit's folder is there until then. $Wdm120Moved is
; lowered by the one that was claimed and not moved, so that the count names
; the kit's files alone. A cut on FAT can leave the moved file under both names:
; equal bytes are the kit's. The error flag: it cannot be told. Uses $0-$2.
!macro Wdm120SettleFunction prefix
Function ${prefix}Wdm120Settle
  Push $3
  Push $4
  StrCpy $3 ""
  ${If} $Wdm120Moved == 1
    StrCpy $3 "WKW120"
  ${ElseIf} $Wdm120Moved == 2
    StrCpy $3 "WKW120L"
  ${ElseIf} $Wdm120Moved == 3
    StrCpy $3 "WKW120U"
  ${ElseIf} $Wdm120Moved == 4
    StrCpy $3 "WKW120A"
  ${EndIf}
  ClearErrors
  StrCmp $3 "" settled
  IfFileExists "$INSTDIR\$3.TMP" 0 settled
  IfFileExists "$SYSDIR\drivers\$3.SYS" 0 lower
    Push "$INSTDIR\$3.TMP"
    Call ${prefix}Wdm600FileHash
    IfErrors unread
    StrCpy $4 $Wdm600Hash
    Push "$SYSDIR\drivers\$3.SYS"
    Call ${prefix}Wdm600FileHash
    IfErrors unread
    StrCmp $4 $Wdm600Hash settled
  lower:
  IntOp $Wdm120Moved $Wdm120Moved - 1
  settled:
  Pop $4
  Pop $3
  ClearErrors
  Return
  unread:
  Pop $4
  Pop $3
  SetErrors
FunctionEnd
!macroend
!insertmacro Wdm120SettleFunction ""
!insertmacro Wdm120SettleFunction "un."

; Take back the supplement this run placed: on Windows 98 or Me the VxD's
; key, the files and the folder, on Windows 2000 the files this run moved
; into System32\Drivers alone; then the kit's record of them, kept while
; anything the run placed is still there, so that the uninstaller can take
; it back later.
Function Wdm120Cleanup
  Call Wdm120Remove
  Call Wdm120DropMark
FunctionEnd

Function Wdm120Remove
  Call RemoveUsbdScratch
  StrCmp $Wdm120Placed "2" 0 w120_clean_9x
  ; The staged copies tell a claimed move from a made one (Wdm120Settle), so
  ; they go only once the record has the count of the files moved.
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Wdm120Moved" $Wdm120Moved
  IfErrors w120_clean_files
  Delete "$INSTDIR\WKW120.TMP"
  Delete "$INSTDIR\WKW120L.TMP"
  Delete "$INSTDIR\WKW120U.TMP"
  Delete "$INSTDIR\WKW120A.TMP"
  w120_clean_files:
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
  StrCmp $Wdm120Placed "1" +2
  StrCmp $Wdm120Placed "3" 0 w120_clean_done
  Call Remove98Supplement
  IfErrors w120_clean_kept
  StrCpy $Wdm120Placed ""
  Goto w120_clean_done
  w120_clean_record:
  ${If} $Wdm120Moved == 4
    !insertmacro Wdm2000DropClaims w120_clean_record_kept
  ${EndIf}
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
FunctionEnd

Function Wdm120DropMark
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
  ; A stopped uninstall lets go of the KMDF helper's private folder.
  Call un.KmdfUnstage
  !insertmacro FlushRegistryQuietly "un."
  Call un.SettleSystemHive
FunctionEnd
; Files kept for the next start are named in the SYSTEM hive.
Function un.onUninstSuccess
  ${If} ${RebootFlag}
    Call un.RestartMark
  ${Else}
    Call un.RestartUnmark
  ${EndIf}
  ClearErrors
  Call un.SettleSystemHive
FunctionEnd
Function .onInstSuccess
  IfRebootFlag setup_finished_reboot
    Push "Setup: section script completed (no restart flagged)."
    Goto setup_finished_log
  setup_finished_reboot:
    Push "Setup: section script completed (restart flagged)."
  setup_finished_log:
    Call SetupCheckpoint
  ${If} ${RebootFlag}
    StrCpy $RestartNoted 1
  ${EndIf}
  ${If} $RestartNoted == 1
    Call RestartMark
    ${If} ${Errors}
      Push "Setup: could not note that Windows has to be restarted."
      Call AppendSetupLog
      ClearErrors
    ${EndIf}
    ; A component that failed has set its own code.
    GetErrorLevel $0
    ${If} $RedistRun == 1
    ${AndIf} $0 <= 0
      SetErrorLevel 10
    ${EndIf}
  ${EndIf}
  Call Kmdf98RestartAsked
FunctionEnd

; A failed install takes back the WDM supplement placed by this run.
Function .onInstFailed
  StrCmp $RedistStop "" +2
    SetErrorLevel $RedistStop
  ${If} $BaseCheckingVxdRemoval == 1
    Push "Setup aborted: Setup could not remove the WINWDM.386 boot registration. Driver files were retained."
    Call AppendSetupLog
  ${EndIf}
  ${If} $KmdfOwnOperation != ""
    Push "Setup aborted during KMDF: $KmdfOwnOperation."
  ${ElseIf} $BaseOperation != ""
    Push "Setup aborted in the base section: $BaseOperation."
  ${Else}
    Push "Setup aborted during component installation. See preceding entries for the failed operation."
  ${EndIf}
  Call AppendSetupLog
  ; At the last section, keep the files and receipts together for repair.
  ; Removing WKW120 here would strand committed KMDF.
  StrCmp $UpgradeFrom "" 0 failed_unstage
  StrCmp $RegistryFlushBad "" 0 failed_unstage
  Call Wdm120Cleanup
  failed_unstage:
  ; And the KMDF helper's private folder, whatever stopped the run.
  Call KmdfUnstage
  !insertmacro FlushRegistryQuietly ""
  Call SettleSystemHive
FunctionEnd

Function MaintenanceFailed
  Call SettleSystemHive
  ${If} $UpgradeFrom != ""
    Push "Setup: the upgrade is not finished."
    Call AppendSetupLog
!ifdef L95
    ; A stream of the earlier sound driver is still open: running Setup again
    ; fails the same way until the program that plays it is closed.
    ${If} $BaseOperation == "retire the WinMM presentation"
    ${AndIf} $Winmm95Busy == 1
      MessageBox MB_OK|MB_ICONSTOP "Setup could not finish the upgrade. Close all programs that play sound, then run Setup again." /SD IDOK
      SetErrorLevel 2
      Call RedistBusy
      Abort
    ${EndIf}
!endif
    MessageBox MB_OK|MB_ICONSTOP "Setup could not finish the upgrade. Run Setup again to retry." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
  Push "Setup: could not complete the component change."
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "Setup could not complete the component change. Close any programs using the component before trying again." /SD IDOK
  SetErrorLevel 2
  Abort
FunctionEnd

!macro ReadInstalledLevel kind index version number label
  ${If} $0 = ${number}
    StrCpy $Current${kind} "${version}"
  ${EndIf}
!macroend

; Check whether the uninstall key can be read before looking for recovery state.
Function ReadInstallRecordState
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 0x20019, *i .r3) i .r2'
  ${If} $2 == 0
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
FunctionEnd

Function ReadMaintenance
  ; A legacy child can outlive the base kit even with no values left.
  ; On amd64 the old child wrote its receipt in the native registry view.
  StrCpy $1 1
  child_view:
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${ARP}Ndis620", i 0, i r1, *p .r3) i .r2'
  ${If} $2 == 0
    System::Call 'advapi32::RegCloseKey(p r3)'
    Goto refuse
  ${EndIf}
  StrCmp $2 2 child_missing
  StrCmp $2 3 0 refuse
  child_missing:
  ${If} $Wdm600Machine == "amd64"
  ${AndIf} $1 == 1
    StrCpy $1 0x101
    Goto child_view
  ${EndIf}
  Call ReadInstallRecordState
  StrCmp $2 2 record_absent
  StrCmp $2 0 0 refuse
  !insertmacro KitReadValue Str $0 "${ARP}" "UninstallString" refuse
  !insertmacro KitReadValue Str $1 "${ARP}" "InstallLocation" refuse
  ${If} ${IsWinNT4}
  ${AndIf} $1 == ""
    IfFileExists "$WINDIR\WINWDM\KIT.ID" wizard
  ${EndIf}
  ${If} $0 == ""
  ${AndIf} $1 == ""
    !insertmacro KitReadValue Str $0 "${ARP}" "DisplayName" refuse
    StrCmp $2 2 0 refuse
    !insertmacro KitReadValue Str $0 "${ARP}" "DisplayVersion" refuse
    StrCmp $2 2 done refuse
  ${EndIf}
  StrCmp $1 "" refuse
  ; UninstallString is written last: without it a run was cut while it wrote
  ; the record, and the receipt tells, as it does with no record at all.
  ${If} $0 == ""
  ${AndIf} $1 == "$WINDIR\WINWDM"
    !insertmacro KitReadValue Str $0 "${ARP}" "UninstallString" refuse
    StrCmp $2 2 0 refuse
    !insertmacro KitReadValue Str $0 "${ARP}" "DisplayVersion" refuse
    StrCmp $2 2 cut_record
    StrCmpS $0 "${KIT_VERSION}" cut_record
    !insertmacro KitEarlier $0 "" cut_record
    Goto refuse
    cut_record:
    Call ReadDesktopReceipt
    StrCmp $ReceiptVersion "" refuse record_absent
  ${EndIf}
  StrCmpS $0 '$\"$1\UNINST.EXE$\"' 0 refuse
  !insertmacro KitReadValue Str $0 "${ARP}" "DisplayName" refuse
  StrCmpS $0 "${KIT_DISPLAY_NAME}" 0 refuse
  !insertmacro KitReadValue Str $0 "${ARP}" "DisplayVersion" refuse
  StrCmpS $0 "${KIT_VERSION}" current_version
  !insertmacro KitEarlier $0 "" earlier_version
  Goto versionless
  earlier_version:
  StrCmp $1 "$WINDIR\WINWDM" 0 refuse
  StrCpy $UpgradeFrom $0
  Goto current_version
  versionless:
  StrCmp $2 2 0 refuse
  StrCpy $INSTDIR $1
  Call ReadDesktopReceipt
  StrCmp $ReceiptVersion "" versionless_legacy
  StrCmp $1 "$WINDIR\WINWDM" 0 refuse
  ${If} $ReceiptVersion != ""
  ${AndIf} $ReceiptVersion != "${KIT_VERSION}"
    StrCpy $UpgradeFrom $ReceiptVersion
  ${EndIf}
  Goto repair
  versionless_legacy:
  StrCmp $NativeWdm "" refuse
  ; The pre-maintenance DESKTOP kit always used this folder and icon.
  StrCmp $1 "$WINDIR\WINWDM" 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayIcon"
  StrCmp $0 "$1\UNINST.EXE,0" 0 refuse
  IfFileExists "$1\UNINST.EXE" 0 refuse
  StrCpy $AdoptLegacyKit 1
  Goto owned
  current_version:
  StrCpy $INSTDIR $1
  StrCmp $1 "$WINDIR\WINWDM" 0 other_location
  Call ReadDesktopReceipt
  StrCmpS $R1 "pending$\r$\n" repair
  ; An upgrade writes UNINST.EXE first and can be cut between its two renames.
  ; Its choices must be read as in any maintenance run.
  StrCmp $UpgradeFrom "" 0 owned
  IfFileExists "$1\UNINST.EXE" owned
  repair:
  StrCpy $RepairInstall 1
  StrCpy $RecoveredHost $R3
  ReadRegStr $0 HKLM "${ARP}" "HostService"
  StrCmp $0 "1" 0 +2
    StrCpy $RecoveredHost "1"
  Return
  other_location:
  IfFileExists "$1\UNINST.EXE" 0 refuse
  owned:
  StrCpy $INSTDIR $1
  StrCpy $Maintenance 1
  StrCpy $CurrentWdm $DefaultWdm
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
    StrCmp $0 "" +2
      StrCpy $CurrentWdm $0
    ReadINIStr $CurrentApproximate "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
  ${ElseIf} ${IsWinNT4}
    ReadRegStr $0 HKLM "${ARP}" "HostService"
    ${If} $0 == "1"
      ReadRegDWORD $0 HKLM "${HOSTKEY}" "WdmMaxLevel"
      StrCpy $WdmCeiling $0
      !insertmacro WdmLevels ReadInstalledLevel
      ReadRegDWORD $CurrentApproximate HKLM "${HOSTKEY}" "WdmApproximate"
      ; The host's value 2 is the approximate WDM 6.00 level; the choice
      ; here is the opt-in plus the level.
      ${If} $CurrentApproximate == 2
        StrCpy $CurrentWdm "6.00"
        StrCpy $CurrentApproximate 1
      ${EndIf}
    ${EndIf}
  ${Else}
    ReadRegDWORD $InstalledWdm120 HKLM "${ARP}" "Wdm120Supplement"
    ${If} $WdmNtAddon == 1
      !insertmacro KitReadValue DWORD $InstalledWdm600 "${ARP}" "Wdm600Templates" refuse
      ${If} $2 != 2
        ${If} $InstalledWdm600 != 1
        ${AndIf} $InstalledWdm600 != 2
          Goto refuse
        ${EndIf}
      ${EndIf}
      ${If} $InstalledWdm120 == 2
      ${OrIf} $InstalledWdm600 == 1
      ${OrIf} $InstalledWdm600 == 2
        !insertmacro KitReadValue DWORD $CurrentApproximate "${WDMREPORTKEY}" "WdmApproximate" refuse
        ${If} $2 == 2
          ${If} $Wdm600Machine == amd64
            SetRegView 64
          ${EndIf}
          ReadRegDWORD $CurrentApproximate HKLM "${ARP}" "WdmApproximate"
          SetRegView 32
        ${EndIf}
        ${If} $CurrentApproximate == 2
          StrCpy $CurrentWdm "6.00"
        ${ElseIf} $InstalledWdm120 == 2
          StrCpy $CurrentWdm "1.20"
        ${ElseIf} $InstalledWdm600 == 1
          ; Resume staging when Setup left a claim before publishing the level.
          StrCpy $CurrentWdm "6.00"
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${If} $Wdm9x == 1
    ${AndIf} $InstalledWdm120 == 1
      ReadRegDWORD $CurrentApproximate HKLM "${ARP}" "WdmApproximate"
      ${If} $CurrentApproximate == 2
        StrCpy $CurrentWdm "6.00"
      ${Else}
        StrCpy $CurrentWdm "1.20"
      ${EndIf}
    ${ElseIf} $InstalledWdm120 == 1
      StrCpy $CurrentWdm "1.20"
    ${EndIf}
  ${EndIf}
  StrCmp $CurrentWdm "1.0" 0 +2
    StrCpy $CurrentWdm "1.00"
  ${If} $CurrentApproximate != 1
  ${AndIf} $CurrentApproximate != 2
    StrCpy $CurrentApproximate ""
  ${ElseIf} $Wdm9x != 1
  ${AndIf} $WdmNtAddon != 1
  ${AndIf} $CurrentApproximate == 2
    StrCpy $CurrentApproximate ""
  ${EndIf}
  StrCpy $Target $CurrentWdm
  done:
  Return
  record_absent:
    ${If} ${IsWinNT4}
      IfFileExists "$WINDIR\WINWDM\KIT.ID" wizard
    ${EndIf}
    Call ReadDesktopReceipt
    ${If} $ReceiptVersion != ""
    ${AndIf} $ReceiptVersion != "${KIT_VERSION}"
      StrCpy $UpgradeFrom $ReceiptVersion
      StrCpy $RepairInstall 2
    ${EndIf}
    Return
  wizard:
    Push "RDC WinWDM was installed with nt3-4\SETUP.EXE. Run that program to upgrade it. Nothing was changed."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "RDC WinWDM was installed with nt3-4\SETUP.EXE. Run that program to upgrade it. Nothing was changed." /SD IDOK
    SetErrorLevel 2
    Abort
  refuse:
    Push "Unrecognized or unreadable installation record (system=$LevelSystem, machine=$Wdm600Machine)"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

; What the first page says, by what ReadMaintenance found (roadmap task 7.22).
Function SetWelcomeText
  StrCpy $WelcomeText "Choose support for WDM drivers on this computer."
  ${If} $UpgradeFrom != ""
  ${AndIf} $RepairInstall != ""
    StrCpy $WelcomeText "RDC WinWDM $UpgradeFrom is not completely installed. Setup finishes it as ${KIT_VERSION} and keeps its settings.$\r$\n$\r$\n$WelcomeText"
  ${ElseIf} $UpgradeFrom != ""
    StrCpy $WelcomeText "RDC WinWDM $UpgradeFrom is installed. Setup upgrades it to ${KIT_VERSION} and keeps its settings.$\r$\n$\r$\n$WelcomeText"
  ${ElseIf} $AdoptLegacyKit == 1
    StrCpy $WelcomeText "An earlier version of RDC WinWDM is installed. Setup updates it to ${KIT_VERSION} and keeps its settings.$\r$\n$\r$\n$WelcomeText"
  ${ElseIf} $Maintenance == 1
    StrCpy $WelcomeText "RDC WinWDM ${KIT_VERSION} is already installed. Setup can change its settings or repair it.$\r$\n$\r$\n$WelcomeText"
  ${ElseIf} $RepairInstall != ""
  ${OrIf} $ReceiptVersion != ""
    StrCpy $WelcomeText "RDC WinWDM ${KIT_VERSION} is not completely installed. Setup finishes the installation.$\r$\n$\r$\n$WelcomeText"
  ${EndIf}
FunctionEnd

Function RemoveDeselectedComponents
  SetOutPath "$INSTDIR"
  ; The 98-family own KMDF needs the supplement at WDM 6.00: when either
  ; leaves, remove KMDF before changing the supplement or reporting level
  ; (record 0146, section 4). A 98 or Me build not offered KMDF takes an
  ; earlier uninstall's record further too ($Kmdf98Version, KmdfAvailable).
  ${If} $KmdfOwnArch == "x86-95"
  ${OrIf} $KmdfOwnArch == "x86-98"
  ${OrIf} $Kmdf98Version != ""
    Call Kmdf98Adopt
    ${If} $KmdfRemoveRequested == 1
      Call KmdfMaintenanceResult
    ${EndIf}
  ${EndIf}
  ; (A record that cannot be read stops here, before anything it needs goes.)
  Call Kmdf98ReadRecord
  Call KmdfMaintenanceResult
  ; A removal's record (record 0123, section 9.2): every run takes the
  ; builds whose files Windows has deleted since, and gives the rest again;
  ; a run that installs KMDF leaves that to its own section, which must not
  ; find the build it installs given to the deletion here.
  ; A removal cut part way (removing) is finished the same way.
  ${If} $Kmdf98Record != "retired"
  ${AndIf} $Kmdf98Record != "removing"
    Goto removal_done
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecKmdf}
    ; (The mark as read here: KmdfRemove reads it again, and may not be able to.)
    Push $Kmdf98Record
    Call KmdfRemove
    Pop $Kmdf98Record
    ${If} $KmdfResult != ""
      Push "KMDF: $KmdfResult"
      Call AppendSetupLog
      ; /REMOVE-KMDF asked for it, or a removal was cut before the framework
      ; was out of use: its failure stops maintenance with an error.
      ${If} $KmdfRemoveRequested == 1
      ${OrIf} $Kmdf98Record == "removing"
        Call KmdfMaintenanceResult
      ${EndIf}
    ${EndIf}
    Call Kmdf98ReadRecord
    Call KmdfMaintenanceResult
  ${EndIf}
  removal_done:
  ; Windows 95's own pair (record 0123) needs no level or supplement.
  ${If} $Kmdf98Record != ""
  ${AndIf} $KmdfOwnArch != "x86-95"
    ${IfNot} ${SectionIsSelected} ${SecWdm120}
    ${OrIf} $Approximate != 2
      Call KmdfRemove
      ; A failure stops maintenance here (MaintenanceFailed aborts).
      Call KmdfMaintenanceResult
      ${If} $KmdfResult == ""
        StrCpy $KmdfInstalled ""
        StrCpy $Kmdf98Record ""
        !insertmacro UnselectSection ${SecKmdf}
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ; A framework this run keeps without installing it (/KMDF=none) may still
  ; owe the restart of a cut run. It also takes the retired builds whose files
  ; Windows has deleted since; a run that installs KMDF does so in its own
  ; section, and one that unticks it goes on to KmdfRemove below.
  Call Kmdf98Is9x
  ${If} $0 == 1
    ${If} $Kmdf98Record == "installed"
    ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
      ; The build a cut run was installing is not a retired one's leftover.
      Call Kmdf98SweepKept
      ${If} $0 != ""
        Push "KMDF: $0"
        Call AppendSetupLog
      ${EndIf}
    ${EndIf}
    Call Kmdf98AskRestart
  ${EndIf}
  ${If} $InstalledWdm600 != ""
  ${AndIfNot} ${SectionIsSelected} ${SecWdm120}
    Call Wdm600Take
    IfErrors w600_remove_failed
    Call Wdm600Remove
    IfErrors w600_remove_failed
    Call Wdm120DropMark
    Goto w600_removed
    w600_remove_failed:
      Call Wdm120DropMark
      Call MaintenanceFailed
    w600_removed:
  ${EndIf}
  ${If} $InstalledWdm120 == 1
  ${OrIf} $InstalledWdm120 == 2
  ${OrIf} $InstalledWdm120 == 3
    ${IfNot} ${SectionIsSelected} ${SecWdm120}
    ${OrIf} $InstalledWdm120 == 3
      ${If} $InstalledWdm120 == 2
        ClearErrors
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $0
        IfErrors wdm_blocked
        StrCmp $0 0 0 wdm_blocked
        StrCpy $Wdm120Held 1
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse' $0
        IfErrors wdm_blocked
        StrCmp $0 0 0 wdm_blocked
        ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse-kmdf' $0
        IfErrors wdm_blocked
        StrCmp $0 0 0 wdm_blocked
        ClearErrors
        ReadRegDWORD $Wdm120Moved HKLM "${ARP}" "Wdm120Moved"
        IfErrors wdm_blocked
        Call Wdm120Settle
        IfErrors wdm_blocked
        IntCmp $Wdm120Moved 4 wdm_clear_claims 0 wdm_blocked
        IntCmp $Wdm120Moved 0 wdm_remove wdm_blocked wdm_remove
        wdm_clear_claims:
          Call Wdm2000CheckClaims
          IfErrors wdm_blocked
          Goto wdm_remove
        wdm_blocked:
          StrCmp $Wdm120Held 1 0 +3
            DeleteRegKey HKLM "${W120MARK}"
            StrCpy $Wdm120Held ""
          Call MaintenanceFailed
      ${EndIf}
      wdm_remove:
      ; Keep the record and files if the SYSTEM value cannot be removed.
      ${If} $Wdm9x != 1
        System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${WDMREPORTKEY}", i 0, i 2, *i .r3) i .r2'
        ${If} $2 == 0
          System::Call 'advapi32::RegDeleteValueA(i r3, t "WdmApproximate") i .r2'
          System::Call 'advapi32::RegCloseKey(i r3)'
        ${EndIf}
        ${If} $2 != 0
        ${AndIf} $2 != 2
          ; .onInstFailed gives back the mark on Abort.
          Call MaintenanceFailed
        ${EndIf}
        DeleteRegKey /ifempty HKLM "${WDMREPORTKEY}"
      ${EndIf}
      StrCpy $Wdm120Placed $InstalledWdm120
      Call Wdm120Remove
      ${If} $Wdm120Placed != ""
        ; Keep the retry state for another maintenance or uninstall run.
        Call Wdm120DropMark
        StrCpy $Wdm120Placed ""
        Goto wdm_blocked
      ${EndIf}
      StrCpy $InstalledWdm120 0
      ${If} $Wdm9x != 1
        DeleteRegValue HKLM "${ARP}" "WdmApproximate"
      ${EndIf}
      Call Wdm120DropMark
    ${EndIf}
  ${EndIf}
  ${If} $KmdfOwnRecord != ""
  ${AndIf} $KmdfRequested == "none"
    Call KmdfMaintainOwn
    Call KmdfMaintenanceResult
  ${EndIf}
  ; Unticked on the levels page, or /REMOVE-KMDF (which unticks it).
  ${If} $KmdfInstalled != ""
  ${AndIf} $KmdfAvail == 1
  ${AndIf} $KmdfRequested != "none"
  ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
    Call KmdfRemove
    Call KmdfMaintenanceResult
  ${EndIf}
FunctionEnd

Function KmdfMaintenanceResult
  StrCmp $KmdfResult "" done
  StrCmp $KmdfResult "${KMDF_RESTART}" restart
  StrCmp $KmdfResult "${KMDF_MAINTAIN_RESTART}" restart
  ; (a removal that could not record its decision says so itself)
  StrLen $0 "${KMDF_LEGACY_UNMARKED}"
  StrCpy $0 $KmdfResult $0
  StrCmp $0 "${KMDF_LEGACY_UNMARKED}" restart
  Call MaintenanceFailed
  restart:
  ; Setup asks the user to restart Windows, then retry removal or run Setup again.
  MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
  SetErrorLevel 2
  Call RedistBusy
  Call RestartMark
  ClearErrors
  Push "Setup aborted: $KmdfResult"
  Call AppendSetupLog
  Abort "$KmdfResult"
  done:
FunctionEnd

Function SaveMaintenanceLevels
  ${If} ${IsWinNT4}
    ReadRegStr $0 HKLM "${ARP}" "HostService"
    ${If} $0 != "1"
      DetailPrint "Kept the WDM reporting settings of the existing WDMHOST service."
      Return
    ${EndIf}
  ${EndIf}
  ClearErrors
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${If} $Approximate != $CurrentApproximate
      ${If} $Approximate == 1
      ${OrIf} $Approximate == 2
        StrCpy $Wdm95ApproxChanged 1
        StrCpy $RestartNoted 1
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"
        IfErrors failed
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
        IfErrors failed
      ${ElseIf} $Wdm95ApproxRecord == 1
      ${OrIf} $Wdm95ApproxRecord == 2
        StrCpy $Wdm95ApproxChanged 1
        StrCpy $RestartNoted 1
        ${If} $Wdm95ApproxBefore == $Wdm95ApproxRecord
          DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
          IfErrors failed
        ${EndIf}
        DeleteRegValue HKLM "${ARP}" "WdmApproximate"
        IfErrors failed
      ${EndIf}
    ${EndIf}
    ${If} $Target != $CurrentWdm
      ${If} $Wdm95MaxBefore == $Wdm95MaxRecord
      ${OrIf} $Wdm95MaxBefore == ""
        ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
        StrCmpS $0 $Wdm95MaxBefore 0 failed
        ClearErrors
        ${If} $UpgradeFrom != ""
          StrCpy $UpgradeReceiptWdm $Target
        ${Else}
          StrCpy $R0 "W=$Target"
          Call AppendDesktopReceipt
          IfErrors failed
        ${EndIf}
        StrCpy $Wdm95MaxChanged 1
        StrCpy $RestartNoted 1
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel" "$Target"
        IfErrors failed
        WriteRegStr HKLM "${ARP}" "WdmMaxLevelValue" "$Target"
        IfErrors failed
      ${EndIf}
    ${EndIf}
  ${ElseIf} ${IsWinNT4}
    StrCpy $R9 0
    ${If} $Target != $CurrentWdm
    ${OrIf} $Wdm600Repair == 1
      !insertmacro KitReadValue DWORD $R8 "${HOSTKEY}" "WdmMaxLevel" failed
      ${If} $2 != 0
      ${AndIf} $2 != 2
        Goto failed
      ${EndIf}
      ${If} $Target == "6.00"
        ; The host's ceilings stay 1.0 to 1.20: 6.00 is WdmApproximate = 2.
        ${If} $R8 != ""
          DeleteRegValue HKLM "${HOSTKEY}" "WdmMaxLevel"
          IfErrors failed
          StrCpy $R9 1
        ${EndIf}
      ${Else}
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $WdmValue
        IfErrors failed
        StrCpy $R9 1
      ${EndIf}
    ${EndIf}
    ; The opt-in value changes with the level only when 6.00 is involved.
    StrCpy $1 0
    ${If} $Approximate != $CurrentApproximate
      StrCpy $1 1
    ${ElseIf} $Target != $CurrentWdm
      ${If} $Target == "6.00"
      ${OrIf} $CurrentWdm == "6.00"
        StrCpy $1 1
      ${EndIf}
    ${EndIf}
    ${If} $R9 == 1
    ${OrIf} $1 == 1
      StrCpy $RestartNoted 1
    ${EndIf}
    ${If} $1 == 1
      ${If} $Approximate == 1
      ${AndIf} $Target == "6.00"
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 2
      ${ElseIf} $Approximate == 1
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 1
      ${Else}
        WriteRegDWORD HKLM "${HOSTKEY}" "WdmApproximate" 0
      ${EndIf}
      ${If} ${Errors}
        ${If} $R9 == 1
          ${If} $R8 == ""
            DeleteRegValue HKLM "${HOSTKEY}" "WdmMaxLevel"
          ${Else}
            WriteRegDWORD HKLM "${HOSTKEY}" "WdmMaxLevel" $R8
          ${EndIf}
        ${EndIf}
        Goto failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
  Call SettleSystemHive
  Return
  failed:
    Call RestoreWdm95Choice
    Call MaintenanceFailed
FunctionEnd

Function ConfigureLevelComponents
  ; Keep the supplement section off in the package header. Only the level
  ; choice can select it.
  SectionSetText ${SecWdm120} ""
  SectionSetFlags ${SecWdm120} 0
  Call ApplyLevelComponents
FunctionEnd

Function ApplyLevelComponents
  !insertmacro UnselectSection ${SecWdm120}
  ${If} $WdmNtAddon == 1
    ${If} $Approximate != ""
      !insertmacro SelectSection ${SecWdm120}
    ${EndIf}
  ${ElseIf} $NativeWdm != ""
  ${AndIf} $Target != $NativeWdm
  ${AndIf} $WdmValue != ""
    !insertmacro SelectSection ${SecWdm120}
  ${EndIf}
FunctionEnd

; The interactive Setup's first window (design record 0031): on a first
; installation it opens with every optional component this system offers
; ticked and, on a system with a WDM of its own, each reported level at its
; highest offered choice, the combination the all-options readings install
; with their switches. Windows 95 and NT 4.0, which have none, keep the
; fully supported level (1.00 and 1.10) with the approximate choices
; offered but not chosen (maintainers; record 0031, amendment "The first
; window's WDM level on Windows 95 and NT 4.0"). A silent
; Setup, maintenance, a repair and a command line with any level, component
; or KMDF switch keep the earlier defaults, so unattended Setup installs as
; before. A component Setup hides or refuses here stays off, and the user can
; untick any box or lower any level.
Function NoteFullDefaults
  StrCpy $FullDefaults 0
  ${IfNot} ${Silent}
  ${AndIf} $WdmRequested == ""
  ${AndIf} $Approximate == ""
    StrCpy $FullDefaults 1
  ${EndIf}
FunctionEnd

; The highest offered WDM choice in $1 and its state in $2; an approximate
; choice counts, with its opt-in.
!macro FullWdmLevel kind index version number label
  StrCpy $0 $WdmStates 1 ${index}
  ${If} $0 == "O"
  ${OrIf} $0 == "A"
    StrCpy $1 "${version}"
    StrCpy $2 $0
  ${EndIf}
!macroend
; After KmdfConfigure: ResolveLevels and ApplyLevelComponents follow, and
; apply the level rules to this choice as they do to a click.
Function ApplyFullDefaults
  StrCmp $FullDefaults 1 0 full_done
  StrCpy $FullDefaults 0
  StrCmp $Maintenance 1 full_done
  StrCmp $RepairInstall "" 0 full_done
  StrCmp $KmdfExplicit 1 full_done
  StrCmp $KmdfRemoveRequested 1 full_done
  StrCmp $KmdfAccepted 1 full_done
  ; A kit folder already in place is a recovery (CheckInstallDestination
  ; repairs it after the pages) or a refusal: the earlier defaults.
  ${DirState} "$WINDIR\WINWDM" $0
  StrCmp $0 1 full_done
!ifdef KMDF_OWN_9X
  ; So is a run cut short once it had recorded the choice to go without KMDF.
  StrCmp $KmdfLegacyDone 2 full_done
!endif
  StrCpy $FullDefaults 2
  ; WDM. Only a system with a WDM of its own is raised: Windows 95 and
  ; NT 4.0 keep their default level. 64-bit systems keep their default:
  ; 64-bit Vista refuses WDM 6.00, and the all-options readings of XP and
  ; Server 2003 x64 keep it.
  ${If} $NativeWdm != ""
  ${AndIf} $Wdm600Machine != "amd64"
    StrCpy $1 ""
    StrCpy $2 ""
    !insertmacro WdmLevels FullWdmLevel
    ${If} $1 != ""
      StrCpy $4 $Target
      StrCpy $5 $Approximate
      StrCpy $Target $1
      ${If} $Wdm9x == 1
        ${If} $1 == "6.00"
          StrCpy $Approximate 2
        ${ElseIf} $2 == "A"
          StrCpy $Approximate 1
        ${EndIf}
      ${EndIf}
      Call ValidateNativeWdmChoice
      ${If} $0 != ""
        StrCpy $Target $4
        StrCpy $Approximate $5
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ; KMDF stays as KmdfConfigure left it: unticked (record 0101, amendment
  ; "Unticked on a new installation").
  full_done:
FunctionEnd

Function PlanNativeAddon
  StrCpy $NativeAddon 0
  ${If} ${SectionIsSelected} ${SecWdm120}
  ${OrIf} ${SectionIsSelected} ${SecKmdf}
    StrCpy $NativeAddon 1
  ${EndIf}
FunctionEnd

Section "Uninstall"
  ; /SOUND95=off removes the hosted sound driver alone, before anything of the
  ; kit is touched. un.onInit has refused every other system and value.
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Call un.Winmm95Switch
    StrCmp $4 0 winmm_remove_kit
    StrCmp $4 2 0 keep
    Call un.Winmm95TurnedOff
    IfErrors keep
    Call un.Winmm95Retire
    IfErrors keep
    Call un.Winmm95RemoveMedia
    IfErrors keep
    Call un.Winmm95Remove
    IfErrors keep
    Return
    winmm_remove_kit:
  ${EndIf}
  ${If} ${IsWinNT4}
    ; While WDMHOST has Start 0 Windows itself starts from a USB disk through
    ; it (design record 0190): nothing is removed, whoever made the service.
    ; Nobody changes how it starts between this look and the end of this
    ; uninstaller, except while HOSTCTL, which takes the mutex and looks for
    ; itself, has it.
    System::Call 'kernel32::CreateMutexA(i 0, i 0, t "RDC-WDMHOST-Start") i .s'
    Pop $HostStartMutex
    StrCpy $HostStartTries 0
    usb_boot_look:
    StrCpy $1 -1
    ${If} $HostStartMutex != 0
      System::Call 'kernel32::WaitForSingleObject(i $HostStartMutex, i 60000) i .r1'
    ${EndIf}
    ${If} $1 != 0
    ${AndIf} $1 != 128
      Goto usb_boot_unread
    ${EndIf}
    !insertmacro KitReadValue DWORD $0 "${HOSTKEY}" "Start" usb_boot_unread
    StrCmp $2 2 usb_boot_off
    StrCmp $2 0 0 usb_boot_unread
    ${If} $0 == "0"
      MessageBox MB_OK|MB_ICONSTOP "Windows starts from a USB disk through RDC WinWDM, so it cannot be removed now. Turn USB boot off in RDC USB Setup, restart Windows, then run Uninstall again. Nothing was removed." /SD IDOK
      SetErrorLevel 2
      Abort
    ${EndIf}
    Goto usb_boot_off
    usb_boot_unread:
      MessageBox MB_OK|MB_ICONSTOP "Uninstall could not read or put back how the WDMHOST service starts. Run Uninstall again. Nothing was removed." /SD IDOK
      SetErrorLevel 2
      Abort
    usb_boot_off:
    ; A service another install made stays, with the start it had before this
    ; kit set it: while the record has a State (section 4) there is something
    ; to put back. Then look again: the mutex was free in between.
    !insertmacro KitReadValue Str $9 "${ARP}" "HostService" usb_boot_unread
    !insertmacro KitReadValue DWORD $0 "${HOSTKEY}\EarlyStart" "State" usb_boot_unread
    ${If} $9 != "1"
    ${AndIf} $2 != 2
      IntOp $HostStartTries $HostStartTries + 1
      StrCmp $HostStartTries 4 usb_boot_unread
      System::Call 'kernel32::ReleaseMutex(i $HostStartMutex)'
      StrCpy $0 -1
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" early restore' $0
      Call un.SettleSystemHive
      StrCmp $0 0 usb_boot_look
      StrCmp $0 3 usb_boot_look usb_boot_unread
    ${EndIf}
    ClearErrors
  ${EndIf}
  ${IfNot} ${IsNT}
!ifdef KMDF_OWN_9X
    ; An earlier kit's Microsoft KMDF pair goes before anything of this kit's
    ; (record 0180, section 3.3).
    Call un.KmdfLegacyFirst
    ${If} $0 != ""
      ; A silent uninstall says it nowhere else.
      Push "KMDF: $0"
      Call un.AppendSetupLog
      MessageBox MB_OK|MB_ICONEXCLAMATION "$0" /SD IDOK
      SetErrorLevel 2
      Abort "$0"
    ${EndIf}
!endif
    ; The resident VxD stops saving its log first (WK_LOG_RETIRE); it
    ; answers ERROR_BUSY (170) while a save runs, retried for 10 s. Neither
    ; device there (2 or 3): no driver to save. Anything else keeps the key
    ; and the files (record 0093, section 6).
    StrCpy $5 0
    System::Call 'kernel32::CreateFileA(t "\\.\WDMKIT", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'
    Pop $3
    StrCmp $0 -1 0 log_retire
    StrCmp $3 2 log_open_wkw120
    StrCmp $3 3 log_open_wkw120 log_retire_unsure
    log_open_wkw120:
    System::Call 'kernel32::CreateFileA(t "\\.\WKW120", i 0, i 0, i 0, i 3, i 0, i 0) i .r0 ?e'
    Pop $3
    StrCmp $0 -1 0 log_retire
    StrCmp $3 2 log_retired
    StrCmp $3 3 log_retired log_retire_unsure
    log_retire:
    System::Call 'kernel32::DeviceIoControl(i r0, i 0x83372C14, i 0, i 0, i 0, i 0, *i .r4, i 0) i .r1 ?e'
    Pop $3
    StrCmp $1 0 0 log_retire_done
    StrCmp $3 170 0 log_retire_refused
    IntCmp $5 40 log_retire_refused
    IntOp $5 $5 + 1
    Sleep 250
    Goto log_retire
    log_retire_refused:
      System::Call 'kernel32::CloseHandle(i r0)'
    log_retire_unsure:
      Push "Uninstall refused: the driver's log could not be stopped (WK_LOG_RETIRE, error $3)"
      Call un.AppendSetupLog
      MessageBox MB_OK|MB_ICONSTOP "Uninstall could not stop the driver's log. Wait a moment and run Uninstall again." /SD IDOK
      SetErrorLevel 2
      Abort
    log_retire_done:
    System::Call 'kernel32::CloseHandle(i r0)'
    log_retired:
  ${EndIf}
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
  ${OrIf} $LevelSystem == "WINVISTA"
    !insertmacro KitReadValue DWORD $InstalledWdm600 "${ARP}" "Wdm600Templates" w600_uninstall_failed
    ${If} $2 != 2
      ${If} $InstalledWdm600 != 1
      ${AndIf} $InstalledWdm600 != 2
        Goto w600_uninstall_failed
      ${EndIf}
    ${EndIf}
    ${If} $InstalledWdm600 != ""
    ${OrIf} ${FileExists} "$INSTDIR\HOST\HOSTCTL.EXE"
      StrCmp $Wdm600Machine "" w600_uninstall_failed
      Call un.Wdm600Take
      IfErrors w600_uninstall_failed
      ; Refuse before KMDF detaches if an adopted driver is still present.
      Call un.Wdm600Unused
      IfErrors w600_uninstall_failed
    ${EndIf}
  ${EndIf}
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
    ; The kit's mark for the stubs, taken before reading the WDM placement
    ; record and held until the kit's key is gone: a key that HOSTCTL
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
    StrCpy $Wdm120Moved $Wdm120Count
    Call un.Wdm120Settle
    IfErrors wdm120_record_unread
    StrCpy $Wdm120Count $Wdm120Moved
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
    StrCmp $1 0 0 wdm120_scan_keep
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse-kmdf' $1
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
    ${If} $Wdm120Count == 4
      Call un.Wdm2000CheckClaims
      IfErrors wdm120_delete_kept
    ${EndIf}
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
    ${If} $Wdm120Count == 4
      !insertmacro Wdm2000DropClaims wdm120_delete_kept
    ${EndIf}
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
    Delete "$INSTDIR\WKW120.TMP"
    Delete "$INSTDIR\WKW120L.TMP"
    Delete "$INSTDIR\WKW120U.TMP"
    Delete "$INSTDIR\WKW120A.TMP"
    Goto wdm120_scan_done
    wdm120_delete_kept:
      MessageBox MB_OK|MB_ICONSTOP "The WDM 1.20 supplement or a loader stub could not be deleted from the system's DRIVERS folder, so the kit and its record were kept. Remove the kit again after the next start." /SD IDOK
      SetErrorLevel 2
      Abort
    wdm120_scan_done:
    StrCpy $Wdm600Level 0
    Call un.WdmNtPublish
    IfErrors wdm120_delete_kept
  ${EndIf}
  !insertmacro CloseInfo
  ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"
  ; An earlier uninstall's leftover for this folder (record 0123, 9.2).
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
  ${OrIf} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    Call un.Kmdf98Adopt
    ${If} $KmdfResult != ""
      Abort "$KmdfResult"
    ${EndIf}
  ${EndIf}
  ; A record that cannot be read is not no record: the kit's key stays.
  Call un.Kmdf98ReadRecord
  ${If} $KmdfResult != ""
    Abort "$KmdfResult"
  ${EndIf}
  ${If} ${IsWinNT4}
  ${OrIf} $KmdfOwnRecord != ""
  ${OrIf} $Kmdf98Record != ""
    ; The framework goes first, with the uninstaller's own copy of WKWDFX
    ; (on the 98 family, record 0146, the 98 removal, before the supplement).
    Call un.KmdfRemove
    ${If} $KmdfResult != ""
      ${If} $KmdfResult != "${KMDF_RESTART}"
        Abort "The KMDF framework could not be removed. The kit was retained."
      ${EndIf}
      MessageBox MB_OK|MB_ICONEXCLAMATION "${KMDF_UNINSTALL_RESTART}" /SD IDOK
      SetErrorLevel 2
      Abort "${KMDF_UNINSTALL_RESTART}"
    ${EndIf}
    ; Builds whose files wait for the next start keep a record of their own
    ; past the kit's key; if it cannot be kept, neither is the kit removed.
    ${If} $Kmdf98Record != ""
      Call un.Kmdf98KeepLeftover
      ${If} $KmdfResult != ""
        Abort "$KmdfResult"
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ; WinMM on 95 after the KMDF part, whose stop must find it whole.
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Call un.Winmm95Retire
    IfErrors keep
    Call un.Winmm95RemoveMedia
    IfErrors keep
    Call un.Winmm95Remove
    IfErrors keep
    Call un.Winmm95Forget
    IfErrors keep
  ${EndIf}
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
  ${OrIf} $LevelSystem == "WINVISTA"
    ; Keep the level and templates available if KMDF removal needs a retry.
    ${If} $Wdm120Held == 1
      ${If} $InstalledWdm600 != ""
        Call un.Wdm600Remove
        IfErrors w600_uninstall_failed
      ${Else}
        ; HOSTCTL can set the level independently of template placement.
        StrCpy $Wdm600Level 0
        Call un.WdmNtPublish
        IfErrors w600_uninstall_failed
      ${EndIf}
    ${EndIf}
    Goto w600_uninstall_done
    w600_uninstall_failed:
      SetErrorLevel 2
      Abort "The WDM 6.00 loader stubs could not be removed. Release adopted drivers and run Uninstall again. ${W120STALE}"
    w600_uninstall_done:
  ${EndIf}
  ${If} ${IsWinNT4}
    ; MIDI registration is made by HOSTCTL after Setup. Keep the kit and
    ; the retry state if the registration cannot be removed.
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" midi remove' $0
    IfErrors midi_keep
    StrCmp $0 0 midi_removed
    midi_keep:
      Abort "The MIDI registration could not be removed. The kit was retained."
    midi_removed:
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wave remove' $0
    IfErrors wave_keep
    StrCmp $0 0 wave_removed
    wave_keep:
      SetErrorLevel 2
      Abort "The wave registration could not be removed. The kit was retained."
    wave_removed:
    ; Remove the host service this kit marked as its own, before its files
    ; go. A service another install made is left, as is the file beside it.
    ClearErrors
    ReadRegStr $9 HKLM "${ARP}" "HostService"
    IfErrors host_removed
    StrCmp $9 "1" 0 host_removed
    ; A host with drivers registered in it stays: deleting its service would
    ; delete their keys. Another program or the user put them there.
    ClearErrors
    EnumRegKey $9 HKLM "SYSTEM\CurrentControlSet\Services\WDMHOST\Drivers" 0
    StrCmp $9 "" host_unused
      Push "The driver host was not removed, because drivers are registered in it."
      Call un.AppendSetupLog
      MessageBox MB_OK|MB_ICONEXCLAMATION "The driver host was not removed, because drivers are registered in it." /SD IDOK
      Goto host_removed
    host_unused:
    ; HOSTCTL takes the mutex for itself.
    System::Call 'kernel32::ReleaseMutex(i $HostStartMutex)'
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
    !insertmacro KitReadValue Str $0 "${VXD}" "StaticVxD" keep_vxd
    StrCmp $2 2 un_vxd_gone
    StrCmp $2 0 0 keep_vxd
    StrCmp $0 "$INSTDIR\WINWDM.386" un_vxd_delete
    StrCmp $0 "$INSTDIR\WINWDMB.386" 0 keep_vxd
    un_vxd_delete:
    !insertmacro DeleteKitValue "${VXD}" "StaticVxD" keep_vxd
    un_vxd_gone:
    DeleteRegKey /ifempty HKLM "${VXD}"
    !insertmacro FlushSetupKey "System" keep_vxd
  ${EndIf}
  Delete "$DESKTOP\RDC WinWDM Info.lnk"
  !insertmacro RemoveDesktopStartMenu
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ; The WDM 1.20 supplement is taken back only when the kit's key records
    ; that this kit placed it, before the key goes; the VxD stays loaded
    ; until the next start, so its files go then.
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Supplement"
    IfErrors wdm120_supplement_kept
    StrCmp $0 1 wdm120_remove_98
    StrCmp $0 3 0 wdm120_supplement_kept
    wdm120_remove_98:
    Call un.Remove98Supplement
    IfErrors 0 wdm120_supplement_kept
      SetErrorLevel 2
      Abort "Uninstall could not remove the WDM supplement. Run Uninstall again to retry."
    wdm120_supplement_kept:
  ${EndIf}
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Call un.RemoveWdm95Ceiling
    IfErrors 0 +2
      Abort "Uninstall could not remove the WdmMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry."
    ; The SYSTEM.INI entry Setup wrote is taken out only when the kit's key
    ; records that it wrote it (record 0042, section 3.6), before the key goes.
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "WdmApproximate"
    IfErrors wdm120_ini_kept
    StrCmp $0 1 wdm120_ini_owned
    StrCmp $0 2 0 wdm120_ini_kept
    wdm120_ini_owned:
    ReadINIStr $1 "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
    StrCmp $1 $0 0 wdm120_ini_kept
    ClearErrors
    DeleteINIStr $WINDIR\SYSTEM.INI "WINWDM" "WdmApproximate"
    IfErrors 0 wdm120_ini_kept
      Abort "Uninstall could not remove the WdmApproximate entry in SYSTEM.INI. Run Uninstall again to retry."
    wdm120_ini_kept:
  ${EndIf}
!ifdef L95 | LNT4
  ; Keep the uninstaller and the receipt if the companion is still in use.
  Call un.Wdm600CngPath
  Call un.Wdm600CngRemove
  IfErrors 0 cng_removed
    SetErrorLevel 2
    Abort "Uninstall could not remove RDCCNG.SYS. Run Uninstall again to retry."
  cng_removed:
!endif
  ; The kit's key and its record, and only then the uninstaller's mark.
  !insertmacro RemoveKitRecords
  StrCmp $Wdm120Held "1" 0 +4
    DeleteRegKey HKLM "${W120MARK}"
    DeleteRegKey /ifempty HKLM "Software\WdmKit"
    StrCpy $Wdm120Held ""
  ${IfNot} ${IsNT}
    ; The kit key must be gone before the logs: the resident VxD checks it
    ; before and after an automatic save and removes what that save wrote
    ; once the key is gone.
!ifdef KMDF_OWN_9X
    ; But for what the helper kept of Microsoft's pair for its owner.
    Call un.KmdfLegacyDropKey
    StrCmp $0 1 arp_gone
!else
    DeleteRegKey HKLM "${ARP}\Diagnostics"
    DeleteRegKey HKLM "${ARP}"
!endif
    ; Gone means the open answers not found (2) or path not found (3); an
    ; open that succeeds or fails otherwise keeps the files.
    System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 0x20019, *i .r3) i .r2'
    StrCmp $2 2 arp_gone
    StrCmp $2 3 arp_gone
    StrCmp $2 0 0 +2
      System::Call 'advapi32::RegCloseKey(i r3)'
    Abort "Uninstall could not confirm that the kit's registry key is gone. Run UNINST.EXE in the kit's folder again."
    arp_gone:
    Delete "$WINDIR\WINWDM.LOG"
    Delete "$WINDIR\WINWDM.OLD"
    Delete "$WINDIR\WINWDM.NEW"
    Delete "$WINDIR\WINWDM.BAK"
  ${EndIf}
  ClearErrors
  Delete "$INSTDIR\INFO.EXE"
  IfErrors 0 info_removed
    Sleep 250
    Delete /REBOOTOK "$INSTDIR\INFO.EXE"
  info_removed:
  ; The converter keeps its window open over a conversion; one in use goes
  ; at the next start.
  ClearErrors
  Delete "$INSTDIR\INFCONV.EXE"
  IfErrors 0 infconv_removed
    Sleep 250
    Delete /REBOOTOK "$INSTDIR\INFCONV.EXE"
  infconv_removed:
  ClearErrors
  Delete "$INSTDIR\INFCONVC.EXE"
  IfErrors 0 infconvc_removed
    Sleep 250
    Delete /REBOOTOK "$INSTDIR\INFCONVC.EXE"
  infconvc_removed:
  ${IfNot} ${IsNT}
    Push "$INSTDIR\WINWDM"
    Push "386"
    Call un.DropVxd
    Push "$INSTDIR\WINWDMB"
    Push "386"
    Call un.DropVxd
  ${EndIf}
  Delete /REBOOTOK "$INSTDIR\WINWDM.386"
  Delete /REBOOTOK "$INSTDIR\WINWDMB.386"
  Delete /REBOOTOK "$INSTDIR\WINWDM.SYS"
  !insertmacro RemoveQueuedDrivers
  Delete /REBOOTOK "$INSTDIR\PORTCLS.SYS"
  Delete /REBOOTOK "$INSTDIR\KS.SYS"
  Delete /REBOOTOK "$INSTDIR\STREAM.SYS"
  Delete "$INSTDIR\AUDIO\WDMWAV16.INF"
  Delete "$INSTDIR\AUDIO\WDMWAV16.DRV"
  !insertmacro RemoveUpgradePair "" "$INSTDIR\AUDIO\WDMWAV16"
  RMDir "$INSTDIR\AUDIO"
  Delete /REBOOTOK "$INSTDIR\NTSVC.EXE"
  !insertmacro RemoveHostStages "/REBOOTOK"
  Delete /REBOOTOK "$INSTDIR\HOST\WDMHOST.SYS"
  Delete /REBOOTOK "$INSTDIR\HOST\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\WDMWAVE.DLL"
  Delete /REBOOTOK "$INSTDIR\HOST\WAVETEST.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\STREAM.SYS"
  !insertmacro RemoveUpgradePair "/REBOOTOK" "$INSTDIR\HOST\HOSTCTL"
  !insertmacro RemoveUpgradePair "/REBOOTOK" "$INSTDIR\HOST\WDMWAVE"
  RMDir /REBOOTOK "$INSTDIR\HOST"
  Call un.SettleSystemHive
  Call un.FlushRegistry9x
  ${If} $RegistryFlushBad != ""
    SetRebootFlag false
    SetErrorLevel 2
    Push "Uninstall failed: $RegistryFlushBad."
    Call un.AppendSetupLog
    Abort "Uninstall could not confirm that Windows stored its registry changes. Run UNINST.EXE in the kit's folder again."
  ${EndIf}
  !insertmacro RemoveUpgradeStages "/REBOOTOK"
  Delete /REBOOTOK "$INSTDIR\${DESKTOP_RECEIPT}"
  Delete /REBOOTOK "$INSTDIR\UNINST.EXE"
  RMDir /REBOOTOK "$INSTDIR"
  Call un.SettleSystemHive
  Goto done
  keep_vxd:
    SetErrorLevel 2
    Abort "Uninstall could not remove the WINWDM.386 boot registration. Driver files were retained."
  keep:
    Abort "The driver could not be stopped. Close RDC WinWDM Info and retry."
  done:
SectionEnd

!insertmacro LevelSystemProbe ""
!insertmacro LevelSystemProbe "un."
!insertmacro LevelFunctions
