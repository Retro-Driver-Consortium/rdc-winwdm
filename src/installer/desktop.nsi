; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
!ifndef NDIS620_TRANSACTION_ONLY
Unicode false
!pragma warning error 6000 ; unknown variables and constants
SetCompressor zlib
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "nsDialogs.nsh"
!include "FileFunc.nsh"
!include "WordFunc.nsh"
!insertmacro WordFind
!insertmacro un.WordFind
!include "winmm95.nsh"
!include "setup_levels.nsh"
!include "setup_cmdline.nsh"
!ifdef WITH_WPA & WITH_NDIS & KMDF_OWN_PAIR
  !define XP_NATIVE_KMDF
!endif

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
; XP and Server 2003: the WPA and NDIS 6.20 child this Setup runs after the
; kit, and the child's switches it was given (design record 0111, section 15).
Var XpChildRun
Var XpChildWpa
Var XpChildNdis
Var XpChildNdisBox
Var XpChildRestoreKmdf
Var XpChildFailed
; 1 when the interactive Setup may open with the full defaults, 2 once
; ApplyFullDefaults has chosen them (design record 0031).
Var FullDefaults
; Set when a component has published an error and Setup continues.
Var SetupComponentFailed
!ifdef XP_NATIVE_KMDF
Var XpNativeLayer
Var XpNativeTakeFileId
Var XpNativeRepairRoute
!endif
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
Var InstalledNdis
Var Ndis9xRemovalMutex
Var Ndis9xRefusal                     ; the 9x removal scan's reason, logged
Var InstalledWpa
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
Var ReceiptNdisMax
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
!ifdef WITH_NDIS
Var NdisStarted
Var NdisHostWritten
Var NdisStageOwned
Var NdisCompanionStage
Var NdisNtFiles
Var Ndis95Files
Var NdisCapWritten
!ifdef WITH_WPA
Var WpaFound
Var WpaFolder
!endif
Var Ndis51VxdWritten
Var Ndis51VxdReady
Var NdisSupplementReady
Var Ndis51Written
Var Ndis51Installed
Var Ndis51KPlaced
Var Ndis51RemovalMutex
Var Ndis51Kept
Var Ndis51ReportReady
Var Ndis51ReportAdapter
!endif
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
!define MUI_WELCOMEPAGE_TEXT "Choose support for WDM drivers and network adapters on this computer."
!insertmacro MUI_PAGE_WELCOME
!ifdef WITH_NDIS
!define MUI_COMPONENTSPAGE_TEXT_TOP "The NDIS layer runs newer NDIS 5 and Windows 7 (NDIS 6.20) network adapter drivers on older Windows."
!endif
!define MUI_COMPONENTSPAGE_NODESC
!insertmacro MUI_PAGE_COMPONENTS
; The KMDF route page, then Microsoft's KMDF 1.9 licence terms, only when
; that framework is chosen.
Page custom KmdfRoutePage KmdfRouteLeave
!define MUI_PAGE_CUSTOMFUNCTION_PRE KmdfLicensePre
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE KmdfLicenseLeave
!define MUI_LICENSEPAGE_CHECKBOX
!insertmacro MUI_PAGE_LICENSE "../build/kmdf/WDF-LICENSE.RTF"
Page custom TargetPage TargetLeave
!ifdef WITH_WPA
Page custom XpChildNdisPage XpChildNdisLeave
!define MUI_PAGE_CUSTOMFUNCTION_PRE XpChildKmdfPre
!endif
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TEXT "If Setup installed components, restart Windows when prompted."
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit"
; The XP family child's two records (wpasetup.nsi, setup_wkn6xp.nsh).
!define XPWPA_ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitWpa"
!define XPWKN6_ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitNdis620"
; Hold the child install/removal mutex through KMDF removal. Its native
; receipt is written before the carrier and kept until the carrier is gone.
!macro GuardXpKmdfRemoval prefix
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    ${If} $Wdm600Machine == "amd64"
      System::Call 'kernel32::SetLastError(i 0)'
      System::Call 'kernel32::CreateMutexA(p 0, i 0, t "Global\WdmKitNdis620") p .r0 ?e'
      Pop $1
      StrCmp $0 0 ${prefix}wkn6_kmdf_blocked
      StrCmp $1 183 ${prefix}wkn6_kmdf_blocked
      ; KEY_QUERY_VALUE | KEY_WOW64_64KEY. Only a missing key permits removal.
      StrCpy $2 5
      System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${XPWKN6_ARP}", i 0, i 0x101, *p .r3) i .r2'
      ${If} $2 == 0
        System::Call 'advapi32::RegCloseKey(p r3)'
      ${EndIf}
      StrCmp $2 2 ${prefix}wkn6_kmdf_clear
      ${prefix}wkn6_kmdf_blocked:
        ; Draft wording for the maintainers.
        StrCpy $0 "Remove NDIS 6.20 and finish any pending restart before removing the own KMDF framework."
        Push "Setup: KMDF removal refused (Setup exit 2). $0"
        Call ${prefix}AppendSetupLog
        MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
        SetErrorLevel 2
        Abort
      ${prefix}wkn6_kmdf_clear:
    ${EndIf}
  ${EndIf}
!macroend
; The kit's mark for the WDM 1.20 stubs on Windows 2000 (HOSTCTL wdm120
; mark), outside the kit's key, so that the uninstaller can remove that key
; and the record in it while it still holds the mark.
!define W120MARK "Software\WdmKit\Wdm120Busy"
!define VXD "System\CurrentControlSet\Services\VxD\WDMKIT"
; The WDM 1.20 supplement's static VxD on Windows 98 and Me (design record
; 0039, section 5, step 6).
!define N51REPORTKEY "System\CurrentControlSet\Control\WdmKit"
!define N51VXD "System\CurrentControlSet\Services\VxD\WKN51"
!define W120VXD "System\CurrentControlSet\Services\VxD\WKW120"
!define WPAARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitWpa"
!define NETCLASS "System\CurrentControlSet\Services\Class\Net"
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
  StrCpy $2 0
  System::Call 'kernel32::FlushFileBuffers(p r3) i .r2 ?e'
  Pop $SetupFlushStatus
  System::Call 'kernel32::CloseHandle(p r3)'
  StrCmp $2 0 ${failure}
!macroend

!macro FlushSetupVolume path failure
  StrCpy $1 "${path}" 2
  !insertmacro FlushSetupPath "\\.\$1" ${failure}
!macroend

; KEY_QUERY_VALUE and KEY_SET_VALUE. A failed flush fails the record write.
!macro FlushSetupKey key failure
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 3, *i .r3) i .r2'
  StrCpy $SetupFlushStatus $2
  StrCmp $2 0 0 ${failure}
  StrCpy $2 5
  System::Call 'advapi32::RegFlushKey(i r3) i .r2'
  StrCpy $SetupFlushStatus $2
  System::Call 'advapi32::RegCloseKey(i r3)'
  StrCmp $2 0 0 ${failure}
!macroend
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
!macro LockKit prefix
  System::Call 'kernel32::SetLastError(i 0)'
  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-Kit-Setup") i .r0 ?e'
  Pop $1
  ${If} $0 == 0
  ${OrIf} $1 == 183
    Push "Could not acquire the kit mutex (handle=$0, error=$1)"
    Call ${prefix}AppendSetupLog
    ; Draft wording.
    MessageBox MB_OK|MB_ICONSTOP "Another RDC WinWDM Setup or Uninstall is running, or Setup could not lock the kit." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
!macroend

!endif ; DESKTOP declarations

; RegOpenKeyExA and RegDeleteValueA return Winerror.h status codes.
; An absent key or value is already removed. Use only KEY_SET_VALUE.
!macro DeleteKitValue key value failure
!ifdef KIT_SET_ACCESS
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i ${KIT_SET_ACCESS}, *i .r3) i .r2'
!else
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 2, *i .r3) i .r2'
!endif
  ${If} $2 == 0
    System::Call 'advapi32::RegDeleteValueA(i r3, t "${value}") i .r2'
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
  StrCmp $2 0 +2
  StrCmp $2 2 0 ${failure}
!macroend

!ifdef WITH_NDIS | NDIS620_TRANSACTION_ONLY
; Opens the file for writing and flushes it. Sets the error flag on
; failure and keeps $2 and $3.
!macro Ndis620FlushFile path
  Push $2
  Push $3
  ClearErrors
  StrCpy $3 -1
  System::Call 'kernel32::CreateFile(t "${path}", i 0x40000000, i 0, p 0, i 3, i 0, p 0) p .r3'
  StrCpy $2 0
  ${If} $3 != -1
    System::Call 'kernel32::FlushFileBuffers(p r3) i .r2'
    System::Call 'kernel32::CloseHandle(p r3)'
  ${EndIf}
  ${If} $2 == 0
    SetErrors
  ${EndIf}
  Pop $3
  Pop $2
!macroend

; Makes the kit's record durable before a file step that depends on it
; (design record 0117): Windows 95 writes the registry to the disk later
; than the files, so a power cut after the step could keep the file and
; lose the record that names it. The key is opened to read and to set
; values (KEY_QUERY_VALUE, the right RegFlushKey is documented to need, with
; KEY_SET_VALUE, which Setup's writes already need). Sets the error flag
; when the key cannot be opened or flushed, and leaves it as it was
; otherwise; $2 and $3 are kept.
!macro Ndis620FlushRecord
  Push $2
  Push $3
  StrCpy $2 5
!ifdef KIT_FLUSH_ACCESS
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i ${KIT_FLUSH_ACCESS}, *i .r3) i .r2'
!else
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 3, *i .r3) i .r2'
!endif
  ${If} $2 == 0
    StrCpy $2 5
    System::Call 'advapi32::RegFlushKey(i r3) i .r2'
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
  ${If} $2 != 0
    SetErrors
  ${EndIf}
  Pop $3
  Pop $2
!macroend

!endif

; One value of the NDIS 6.20 layer's record (design record 0117), read
; through one query with its status: the value's data in $4, its type in
; $5 and its byte count in $6, $2 the query's status, 13 for a value of
; another type than kind (REG_DWORD 4, REG_SZ 1) or another size. Uses $3
; for the open key (and, once the query is made, its own count).
!macro Ndis620QueryDWORD name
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
!macro Ndis620QueryStr name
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
!macro Ndis620ReadValue kind var key name unreadable
  StrCpy ${var} ""
  ; A call that does not run leaves no status of its own: none is taken
  ; for success.
  StrCpy $2 5
!ifdef KIT_QUERY_ACCESS
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i ${KIT_QUERY_ACCESS}, *i .r3) i .r2'
!else
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 1, *i .r3) i .r2'
!endif
  ${If} $2 == 0
    StrCpy $7 $3
    StrCpy $2 5
    !insertmacro Ndis620Query${kind} "${name}"
    System::Call 'advapi32::RegCloseKey(i r7)'
  ${EndIf}
  ${If} $2 == 0
    StrCpy ${var} $4
  ${ElseIf} $2 == 13
  ${OrIf} $2 == 234
!ifdef NDIS620_TRANSACTION_ONLY
    ClearErrors
    Goto ${unreadable}
!else
    StrCpy ${var} ""
!endif
  ${ElseIf} $2 != 2
    ClearErrors
    Goto ${unreadable}
  ${EndIf}
  ClearErrors
!macroend

!ifdef WITH_NDIS | NDIS620_TRANSACTION_ONLY
; The NDIS 6.20 layer, WKNDIS6.SYS (design record 0117): where it goes; 1
; once this run began a placement, and once it moved the layer; the copy
; this run staged; the size and SHA-256 recorded; the settled state of the
; kit's record (2 the layer is the kit's, "" nothing of the kit's, "?"
; unsure).
Var Ndis620File
Var Ndis620Started
Var Ndis620Written
Var Ndis620Stage
Var Ndis620Id
Var Ndis620State
; The folder the layer goes in; the identity Ndis620Settle found recorded;
; Ndis620Take's file, folder, identity, whether the record is the file's,
; and its answer.
Var Ndis620Folder
Var Ndis620Recorded
Var Ndis620TakeFile
Var Ndis620TakeDir
Var Ndis620TakeId
Var Ndis620TakeRecord
Var Ndis620Taken
!ifndef NDIS620_TRANSACTION_ONLY
Var Ndis620CngResume
!endif

!endif

!ifndef NDIS620_TRANSACTION_ONLY
!ifdef WITH_NDIS
; The log file is best effort. A failed open or write is ignored and
; never changes the result.
!macro Ndis51Log service step status
  Push $R8
  Push $R9
  StrCpy $R9 0
  IfErrors 0 +2
    StrCpy $R9 1
  DetailPrint "NDIS 5.1 ${step} ${service}: ${status}."
  ClearErrors
  FileOpen $R8 "$TEMP\WINWDM-Setup.log" a
  IfErrors +4
    FileSeek $R8 0 END
    FileWrite $R8 "NDIS 5.1 ${step} ${service}: ${status}.$\r$\n"
    FileClose $R8
  ClearErrors
  StrCmp $R9 0 +2
    SetErrors
  Pop $R9
  Pop $R8
!macroend

!macro Ndis51LogCode service step result
  ${If} ${result} == "could not start"
    !insertmacro Ndis51Log "${service}" "${step}" "could not start"
  ${Else}
    !insertmacro Ndis51Log "${service}" "${step}" "exit code ${result}"
  ${EndIf}
!macroend

!macro Ndis51Result service step result
  IfErrors 0 +2
    StrCpy ${result} "could not start"
  !insertmacro Ndis51LogCode "${service}" "${step}" ${result}
!macroend

; Even an empty or malformed record prevents removal without HOSTCTL.
!macro Ndis51QueryEmpty value
  System::Call 'advapi32::RegQueryValueExA(i r1, t "${value}", i 0, i 0, i 0, i 0) i .r3'
  StrCmp $3 2 0 close
!macroend

; Return zero in $2 only when there is no owner, journal or ownership mark.
!macro Ndis51CheckState prefix
Function ${prefix}Ndis51CheckState
  StrCpy $2 1
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 1, *i .r1) i .r3'
  StrCmp $3 2 empty
  StrCmp $3 3 empty
  StrCmp $3 0 0 done
  !insertmacro Ndis51QueryEmpty "Ndis51Service"
  !insertmacro Ndis51QueryEmpty "Ndis51Pending"
  !insertmacro Ndis51QueryEmpty "Ndis51PendingOp"
  !insertmacro Ndis51QueryEmpty "Ndis51PendingLevel"
  !insertmacro Ndis51QueryEmpty "Ndis51PendingPhase"
  !insertmacro Ndis51QueryEmpty "Ndis51PendingCopy"
  !insertmacro Ndis51QueryEmpty "Ndis51PendingCopyId"
  !insertmacro Ndis51QueryEmpty "Ndis51PendingPrior"
  !insertmacro Ndis51QueryEmpty "Ndis51"
  !insertmacro Ndis51QueryEmpty "Ndis51K"
  StrCpy $2 0
  close:
    System::Call 'advapi32::RegCloseKey(i r1)'
    Return
  empty:
    StrCpy $2 0
  done:
FunctionEnd
!macroend

!insertmacro Ndis51CheckState ""
!insertmacro Ndis51CheckState "un."
!endif

Function un.onInit
  !insertmacro LockKit "un."
  Call un.ReadLevelSystem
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
!ifdef WITH_NDIS
  DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"
  DeleteRegValue HKLM "${ARP}" "Ndis51"
  DeleteRegValue HKLM "${ARP}" "Ndis51K"
  DeleteRegValue HKLM "${ARP}" "Ndis51Vxd"
  DeleteRegValue HKLM "${ARP}" "Ndis620"
  DeleteRegValue HKLM "${ARP}" "Ndis620Id"
  DeleteRegValue HKLM "${ARP}" "Ndis620Stage"
  DeleteRegValue HKLM "${ARP}" "Ndis620Away"
  DeleteRegValue HKLM "${ARP}" "Ndis51Service"
  DeleteRegValue HKLM "${ARP}" "Ndis51Pending"
  DeleteRegValue HKLM "${ARP}" "Ndis51PendingOp"
  DeleteRegValue HKLM "${ARP}" "Ndis51PendingLevel"
  DeleteRegValue HKLM "${ARP}" "Ndis51PendingPhase"
  DeleteRegValue HKLM "${ARP}" "Ndis51PendingCopy"
  DeleteRegValue HKLM "${ARP}" "Ndis51PendingCopyId"
  DeleteRegValue HKLM "${ARP}" "Ndis51PendingPrior"
!endif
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
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not restore all previous Windows 95 WDM settings." /SD IDOK
    DetailPrint "Setup could not restore all previous Windows 95 WDM settings."
  ${EndIf}
FunctionEnd

; Whether the SYSTEM.INI NdisMaxLevel text under the top of the stack...
; Takes the entry's text (top of the stack) and the kit's record
; NdisMaxLevelWritten under it, and leaves 1 when the entry is one the kit
; wrote, 0 when not. The record holds the text Setup wrote, or, while
; maintenance changes the entry, the text before and the text after it,
; joined by "|", so that a run stopped part way still owns the entry it
; leaves (design record 0117). An empty entry is never the kit's.
; The test itself: result 1 when entry is, in full, the record's text
; before its first "|" or the text after it; 0 otherwise. Uses t1 and t2.
!macro NdisLevelOwns marker entry result t1 t2
  StrCpy ${result} 0
  ${If} ${entry} != ""
    StrCpy ${t1} 0
    ${Do}
      StrCpy ${t2} ${marker} 1 ${t1}
      ${If} ${t2} == ""
      ${OrIf} ${t2} == "|"
        ${ExitDo}
      ${EndIf}
      IntOp ${t1} ${t1} + 1
    ${Loop}
    StrCpy ${t2} ${marker} ${t1}
    ${If} ${t2} S== ${entry}
      StrCpy ${result} 1
    ${EndIf}
    IntOp ${t1} ${t1} + 1
    StrCpy ${t2} ${marker} "" ${t1}
    ${If} ${t2} S== ${entry}
      StrCpy ${result} 1
    ${EndIf}
  ${EndIf}
!macroend
!macro NdisLevelOwnedFunction prefix
Function ${prefix}NdisLevelOwned
  Exch $1
  Exch
  Exch $0
  Push $2
  Push $3
  Push $4
  !insertmacro NdisLevelOwns $0 $1 $2 $3 $4
  Pop $4
  Pop $3
  Exch $2
  Exch
  Pop $0
  Exch
  Pop $1
FunctionEnd
!macroend
!insertmacro NdisLevelOwnedFunction "un."
!ifdef WITH_NDIS
!insertmacro NdisLevelOwnedFunction ""
!endif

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
  ReadINIStr $Wdm95MaxBefore "$WINDIR\SYSTEM.INI" "WINWDM" "WdmMaxLevel"
  ReadINIStr $Wdm95ApproxBefore "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate"
  ReadRegStr $Wdm95MaxRecord HKLM "${ARP}" "WdmMaxLevelValue"
  ReadRegDWORD $Wdm95ApproxRecord HKLM "${ARP}" "WdmApproximate"
  ${If} $Wdm95ApproxBefore != ""
  ${AndIf} $Wdm95ApproxBefore != $Approximate
  ${AndIf} $Approximate != ""
    ${If} $Maintenance != 1
    ${OrIf} $Wdm95ApproxBefore != $Wdm95ApproxRecord
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "Setup could not change the existing WdmApproximate setting in SYSTEM.INI." /SD IDOK
      Call MaintenanceFailed
    ${EndIf}
  ${EndIf}
  ${If} $Maintenance != 1
  ${OrIf} $Wdm95MaxBefore != $Wdm95MaxRecord
    Call ReadWdm95Ceiling
    ${If} $0 != ""
    ${AndIf} $0 < $WdmValue
!ifdef WITH_NDIS
      Call CheckNdis620Ceiling
!endif
      ; Draft wording for the maintainers.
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

Function .onInit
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
!ifdef WITH_WPA
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    Call XpChildSwitches
  ${EndIf}
!endif
  Call NoteFullDefaults
  StrCpy $Ndis51Service $NdisAdoptRequested
  StrCpy $Target $DefaultWdm
  StrCpy $NdisLevel $DefaultNdis
  StrCpy $INSTDIR "$WINDIR\WINWDM"
  Call ReadMaintenance
  Call ApplyWdmRequest
  StrCpy $KmdfNeedsLevel600 0
  Call KmdfReadInstalled
  ${If} $WdmRequested == "6.00"
    Call CheckNativeWdmChoice
  ${EndIf}
  StrCmp $NdisRequested "" +2
    StrCpy $NdisLevel $NdisRequested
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
  ${If} $NdisRequested != ""
  ${AndIf} $NdisValue == ""
    StrCpy $0 "Requested NDIS level is unavailable"
    Call InvalidLevels
  ${EndIf}
  Call ConfigureLevelComponents
  Call ConfigureMaintenanceComponents
!ifdef WITH_NDIS
  ; Maintenance selects an installed NDIS component only here: the level
  ; rules that follow from it are applied again (record 0117, question 908).
  Call ApplyLevelComponents
!endif
  Call KmdfConfigure
  Call ApplyFullDefaults
  Call ResolveLevels
  ${If} $WdmRequested != ""
  ${OrIf} ${Silent}
    Call CheckNativeWdmChoice
  ${EndIf}
  StrCmp $WdmValue "" 0 +3
    StrCpy $0 "WDM choice after KMDF configuration is unavailable"
    Call InvalidLevels
  Call ApplyLevelComponents
!ifdef WITH_WPA
  Call WpaOption
  Call WpaDetect
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    Call XpChildPlan
  ${EndIf}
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
    MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not place Windows' own USBD.SYS from the Driver Cache (the installed service pack's cab, then driver.cab). WKW120U.SYS, WKW120A.SYS, WKN51U.SYS and WKN51K.SYS import it and cannot load until USBD.SYS is in System32\Drivers." /SD IDOK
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
  StrCpy $R0 ""
  StrCpy $R1 ""
  StrCpy $R3 ""
  StrCpy $ReceiptWdmMax ""
  StrCpy $ReceiptNdisMax ""
  ClearErrors
  FileOpen $R2 "$INSTDIR\${DESKTOP_RECEIPT}" r
  IfErrors done
  FileRead $R2 $R0
  FileRead $R2 $R1
  FileRead $R2 $R3
  StrCmpS $R0 "${KIT_VERSION}$\r$\n" 0 invalid
  StrCmpS $R1 "pending$\r$\n" valid
  StrCmpS $R1 "placed$\r$\n" 0 invalid
  valid:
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
    ${ElseIf} $R5 S== "N="
      StrCpy $ReceiptNdisMax $R4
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

; $R0 is the phase. A third line of 1 records ownership of WDMHOST.
Function WriteDesktopReceipt
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Push $R0
    Call ReadDesktopReceipt
    StrCpy $R2 $R0
    Pop $R0
    ${If} $R2 != ""
      StrCpy $R0 "P=$R0"
      Call AppendDesktopReceipt
      Return
    ${EndIf}
  ${EndIf}
  ClearErrors
  FileOpen $R2 "$INSTDIR\${DESKTOP_RECEIPT}" w
  IfErrors failed
  FileWrite $R2 "${KIT_VERSION}$\r$\n$R0$\r$\n$RecoveredHost$\r$\n"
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
!ifdef WITH_NDIS
  ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
  ReadRegStr $1 HKLM "${ARP}" "NdisMaxLevelWritten"
  ${If} $1 == ""
    !insertmacro NdisLevelOwns $ReceiptNdisMax $0 $2 $3 $4
    ${If} $2 == 1
      ClearErrors
      WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$0"
      IfErrors failed
    ${EndIf}
  ${EndIf}
!endif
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
  ${If} $NativeWdm == ""
    StrCpy $R0 "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk"
    StrCpy $R1 "$INSTDIR\INFO.EXE"
    Call RetireOwnedShortcut
  ${EndIf}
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
    !insertmacro LegacySetupWitness NT3 SYS
  ${Else}
    !insertmacro LegacySetupWitness . 386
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
  ; Draft wording for the maintainers.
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
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "The WINWDM folder is already in use. Remove the installed kit before installing again." /SD IDOK
      Abort
      found_receipt:
        StrCpy $RecoveredHost $R3
      recover:
        StrCpy $RepairInstall 2
    ${EndIf}
  ${EndIf}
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
    ReadRegStr $0 HKLM "${HOSTKEY}" "ImagePath"
    StrCmp $0 "\SystemRoot\System32\drivers\WDMHOST.SYS" done
      StrCpy $RecoveredHost ""
  ${Else}
    ReadRegStr $0 HKLM "${VXD}" "StaticVxD"
    StrCmp $0 "" done
    StrCmp $RepairInstall "" collision
    StrCmp $0 "$INSTDIR\WINWDM.386" 0 collision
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
  ; base tools: HOSTCTL.EXE at the kit root (record 0145) and RDC INF
  ; Converter (record 0111, section 14).
  ${If} $Maintenance != 1
    Call PlanNativeAddon
    Call CheckInstallDestination
  ${EndIf}
  Call PreflightWindows7
  Call CheckXpKmdfMaintenance
!ifdef XP_NATIVE_KMDF
  Call XpNativeResumeRepairJournal
  Call XpNativePreflight
  Call XpNativeMaintenance
!endif
  ; Before the first write: a KMDF install refuses a drive-root kit folder.
  Call KmdfCheckDestination
  ; 98/Me maintenance puts the supplement right before any step that can
  ; abort (Recover98Supplement).
  ${If} $Maintenance == 1
  ${AndIf} $Wdm9x == 1
  ${AndIf} $InstalledWdm120 == 1
    Call Recover98Supplement
  ${EndIf}
  Call CheckWdm95Choice
  ${If} $Maintenance == 1
    ; A WINWDM.386 placed by an earlier kit drops WDM 6.00 (value 2) and the
    ; next boot would fall back to the default level; maintenance does not
    ; replace the running VxD, so the choice is refused before any change.
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; Checked whatever the current value: an earlier image under value 2
      ; (set by hand) drops it at boot as well.
      ${If} $Approximate == 2
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        ${If} $0 != 1
          SetErrorLevel 2
          ; Draft wording for the maintainers.
          MessageBox MB_OK|MB_ICONSTOP "The installed WINWDM.386 comes from an earlier kit and does not offer WDM 6.00. Nothing was changed. Remove the kit and install this one to use WDM 6.00." /SD IDOK
          Abort
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
      ${If} $0 == 1
        StrCpy $BaseOperation "commit WinMM registration"
        Call Winmm95Commit
        IfErrors 0 +2
          Call MaintenanceFailed
      ${Else}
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
    ClearErrors
    SetOutPath "$INSTDIR"
    IfErrors 0 +2
      Call MaintenanceFailed
    File "../build/HOSTCTL.EXE"
    IfErrors 0 +2
      Call MaintenanceFailed
    File "../build/INFCONV.EXE"
    IfErrors 0 +2
      Call MaintenanceFailed
    File "../build/INFCONVC.EXE"
    IfErrors 0 +2
      Call MaintenanceFailed
    StrCpy $BaseOperation "create the Start menu items"
    ${If} ${IsNT}
      SetShellVarContext all
    ${Else}
      SetShellVarContext current
    ${EndIf}
    ClearErrors
    CreateDirectory "$SMPROGRAMS\RDC WinWDM"
    ${If} $NativeWdm == ""
      CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk" "$INSTDIR\INFO.EXE" "" "$INSTDIR\INFO.EXE" 0
    ${EndIf}
    CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC INF Converter.lnk" "$INSTDIR\INFCONV.EXE" "" "$INSTDIR\INFCONV.EXE" 0
    SetShellVarContext current
    IfErrors 0 +2
      Call MaintenanceFailed
    ${IfNot} ${IsNT}
      Call RetireLegacyStartMenu
    ${EndIf}
    ${If} $AdoptLegacyKit == 1
      ${If} $WdmNtAddon != 1
        ClearErrors
        StrCpy $BaseOperation "write UNINST.EXE"
        WriteUninstaller "$INSTDIR\UNINST.EXE"
        IfErrors 0 +2
          Call MaintenanceFailed
      ${EndIf}
      ClearErrors
      StrCpy $BaseOperation "record the version"
      WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"
      IfErrors 0 +2
        Call MaintenanceFailed
    ${EndIf}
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
  StrCpy $BaseOperation "write DESKTOP.VER (pending)"
  StrCpy $R0 pending
  Call WriteDesktopReceipt
  IfErrors failed
  ${If} ${IsNT}
    StrCpy $BaseOperation "flush volume $INSTDIR"
    !insertmacro FlushSetupVolume "$INSTDIR" flush_failed
  ${Else}
    StrCpy $BaseOperation "flush path $INSTDIR\${DESKTOP_RECEIPT}"
    !insertmacro FlushSetupPath "$INSTDIR\${DESKTOP_RECEIPT}" flush_failed
  ${EndIf}
  StrCpy $BaseOperation "extract base kit files"
  File "../build/HOSTCTL.EXE"
  IfErrors failed
  ; RDC INF Converter on every system, one x86 image each, run under WOW64
  ; on x64 (design record 0111, sections 2 and 14).
  File "../build/INFCONV.EXE"
  IfErrors failed
  File "../build/INFCONVC.EXE"
  IfErrors failed
  ${If} $NativeWdm != ""
    ${If} $WdmNtAddon == 1
      SetOutPath "$INSTDIR\HOST"
      IfErrors failed
      File "../build/HOSTCTL.EXE"
      IfErrors failed
      SetOutPath "$INSTDIR"
      IfErrors failed
    ${EndIf}
  ${ElseIf} ${IsNT}
    File "../build/NT3/INFO.EXE"
    ${If} $KeptBaseRegistration != 1
    ${OrIfNot} ${FileExists} "$INSTDIR\WINWDM.SYS"
      !insertmacro TargetDriver NT3 SYS
      IfErrors failed
      StrCpy $BaseDriverWritten 1
    ${EndIf}
    File "../build/NT3/NTSVC.EXE"
    IfErrors failed
    ; The WDM driver host and its tools; HOSTCTL installs hosted drivers.
    SetOutPath "$INSTDIR\HOST"
    IfErrors failed
    File "../build/WDMHOST.SYS"
    File "../build/HOSTCTL.EXE"
    File "../build/WDMWAVE.DLL"
    File "../build/WAVETEST.EXE"
    ; The stream class library: HOSTCTL install puts it in System32\Drivers
    ; for a hosted driver that imports it, where none is there.
    File "../build/STREAM.SYS"
    IfErrors failed
    SetOutPath "$INSTDIR"
    IfErrors failed
  ${Else}
    File "../build/NT3/INFO.EXE"
    ${If} $KeptBaseRegistration != 1
    ${OrIfNot} ${FileExists} "$INSTDIR\WINWDM.386"
      !insertmacro TargetDriver . 386
      StrCpy $BaseDriverWritten 1
    ${EndIf}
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
      IfErrors failed
      File "../build/WIN95/WDMWAV16.DRV"
      IfErrors failed
      SetOutPath "$INSTDIR"
      IfErrors failed
    ${EndIf}
  ${EndIf}
  ClearErrors
  StrCpy $BaseOperation "write UNINST.EXE"
  WriteUninstaller "$INSTDIR\UNINST.EXE"
  IfErrors failed
  ${If} ${IsNT}
    StrCpy $BaseOperation "flush volume $INSTDIR"
    !insertmacro FlushSetupVolume "$INSTDIR" flush_failed
  ${Else}
    StrCpy $BaseOperation "flush path $INSTDIR\UNINST.EXE"
    !insertmacro FlushSetupPath "$INSTDIR\UNINST.EXE" flush_failed
    ${If} $NativeWdm == ""
      StrCpy $BaseOperation "flush path $INSTDIR\INFO.EXE"
      !insertmacro FlushSetupPath "$INSTDIR\INFO.EXE" flush_failed
      ${If} $BaseDriverWritten == 1
        StrCpy $BaseOperation "flush path $INSTDIR\WINWDM.386"
        !insertmacro FlushSetupPath "$INSTDIR\WINWDM.386" flush_failed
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
  ${If} $NativeWdm != ""
    Goto write_uninstall_entry
  ${ElseIf} ${IsNT}
    ; The host's service, so that a package that needs Services\WDMHOST (as
    ; rdc-usb-windows does) can install over this kit. A service this kit
    ; made is marked in the ARP key, so only it is removed on rollback or
    ; uninstall. HostMade is restricted to this run. A prior ownership mark is
    ; reusable only when CheckInstallDestination verified the service path.
    StrCpy $HostMade "0"
    ${If} $RecoveredHost == "1"
      ${IfNot} ${FileExists} "$SYSDIR\drivers\WDMHOST.SYS"
        StrCpy $RecoveredHostCopy 1
        ClearErrors
        CopyFiles /SILENT "$INSTDIR\HOST\WDMHOST.SYS" "$SYSDIR\drivers"
        IfErrors failed
        StrCpy $BaseOperation "flush volume $SYSDIR"
        !insertmacro FlushSetupVolume "$SYSDIR" flush_failed
      ${EndIf}
    ${EndIf}
    StrCmp $RecoveredHost "1" +2
    DeleteRegValue HKLM "${ARP}" "HostService"
    ClearErrors
    StrCpy $BaseOperation "start HOSTCTL host register"
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" host register' $0
    IfErrors failed
    StrCpy $BaseOperation "verify HOSTCTL host register (exit $0)"
    StrCmp $0 0 host_service_made
    StrCmp $0 1 host_service_kept
    IfFileExists "$SYSDIR\drivers\WDMHOST.SYS" 0 failed
    Call CheckInstalledHostImage
    IfErrors 0 failed
    ; Draft wording for the maintainers.
    StrCpy $BaseInstallError "Setup could not verify the WDMHOST.SYS in the system's DRIVERS folder."
    Goto failed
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
      ; This host reads WDM 6.00 and loads WKNDIS6.SYS; a later maintenance
      ; run may rely on it.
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
    ${If} $HostMade == "1"
    ${OrIf} $RecoveredHost == "1"
      StrCpy $BaseOperation "flush key ${HOSTKEY}"
      !insertmacro FlushSetupKey "${HOSTKEY}" flush_rollback
    ${EndIf}
    StrCmp $KeptBaseRegistration 1 kit_service_ready
    ClearErrors
    StrCpy $BaseOperation "start NTSVC install"
    ExecWait '"$INSTDIR\NTSVC.EXE" install' $0
    IfErrors rollback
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
    IfErrors failed
    vxd_ready:
    StrCpy $BaseOperation "flush key ${VXD}"
    !insertmacro FlushSetupKey "${VXD}" flush_rollback
    ; From here a failure takes the rollback, which removes StaticVxD before
    ; the files go, so the boot registration never names a deleted file.
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; This WINWDM.386 reads WDM 6.00 (value 2); a later maintenance run
      ; reads this.
      StrCpy $Wdm95FilesWritten 1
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
        StrCpy $R0 "W=$Target"
        Call AppendDesktopReceipt
        IfErrors rollback
        StrCpy $Wdm95MaxChanged 1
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
          WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"
          IfErrors rollback
          WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
          IfErrors rollback
        ${EndIf}
      ${EndIf}
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ; The client-exit reading gates native multimedia enablement in ordinary Setup.
      Call SwitchLine
      StrCpy $BaseOperation "install WinMM registration"
      ClearErrors
      ${GetOptions} $0 "/Winmm95Test" $1
      IfErrors winmm95_staged
      Call Winmm95Install
      IfErrors rollback
      winmm95_staged:
    ${EndIf}
  ${EndIf}
  write_uninstall_entry:
  ; With profiles off, 9x Explorer only shows the current Start menu.
  ; Info is added where installed, and the converter on every system.
  StrCpy $BaseOperation "create the Start menu items"
  ${If} ${IsNT}
    SetShellVarContext all
  ${Else}
    SetShellVarContext current
  ${EndIf}
  ClearErrors
  CreateDirectory "$SMPROGRAMS\RDC WinWDM"
  ${If} $NativeWdm == ""
    CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC WinWDM Info.lnk" "$INSTDIR\INFO.EXE" "" "$INSTDIR\INFO.EXE" 0
  ${EndIf}
  CreateShortcut "$SMPROGRAMS\RDC WinWDM\RDC INF Converter.lnk" "$INSTDIR\INFCONV.EXE" "" "$INSTDIR\INFCONV.EXE" 0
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
  StrCpy $BaseOperation "write ARP DisplayVersion"
  WriteRegStr HKLM "${ARP}" "DisplayVersion" "${KIT_VERSION}"
  IfErrors rollback
  StrCpy $BaseOperation "write ARP UninstallString"
  WriteRegStr HKLM "${ARP}" "UninstallString" '"$INSTDIR\UNINST.EXE"'
  IfErrors rollback
  StrCpy $BaseOperation "write ARP DisplayIcon"
  WriteRegStr HKLM "${ARP}" "DisplayIcon" "$INSTDIR\UNINST.EXE,0"
  IfErrors rollback
  StrCpy $BaseOperation "flush key ${ARP}"
  !insertmacro FlushSetupKey "${ARP}" flush_rollback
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
  ${EndIf}
  Goto finished
  flush_rollback:
    StrCpy $BaseOperation "$BaseOperation (system status $SetupFlushStatus)"
  rollback:
    Call RestoreWdm95Choice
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
      DeleteRegValue HKLM "${VXD}" "StaticVxD"
      ; The delete can report an error if the registration was already absent.
      ; Confirm absence after either result before deleting WINWDM.386.
      IfErrors 0 +2
      ClearErrors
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
    ${EndIf}
  failed:
    StrCpy $BaseCheckingVxdRemoval ""
    Push "Setup: $BaseOperation failed. $BaseInstallError"
    Call AppendSetupLog
    StrCmp $RepairInstall "" 0 recovery_failed
    Delete "$INSTDIR\${DESKTOP_RECEIPT}"
    Delete "$INSTDIR\UNINST.EXE"
    Delete "$INSTDIR\INFO.EXE"
    Delete "$INSTDIR\INFCONV.EXE"
    Delete "$INSTDIR\INFCONVC.EXE"
    Delete "$INSTDIR\WINWDM.386"
    Delete "$INSTDIR\WINWDM.SYS"
    Delete "$INSTDIR\PORTCLS.SYS"
    Delete "$INSTDIR\KS.SYS"
    Delete "$INSTDIR\STREAM.SYS"
    Delete "$INSTDIR\AUDIO\WDMWAV16.INF"
    Delete "$INSTDIR\AUDIO\WDMWAV16.DRV"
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
  finished:
    StrCpy $BaseOperation ""
SectionEnd

!ifdef WITH_NDIS
!macro PlaceNdisFile leaf source owned bit folder reuse
  ; An interrupted extraction leaves only a unique temporary name.
  ClearErrors
  GetTempFileName $NdisCompanionStage "${folder}"
  IfErrors 0 +3
    StrCpy $NdisCompanionStage ""
    Goto ndis_failed
  File "/oname=$NdisCompanionStage" "${source}"
  IfErrors ndis_failed
  ${If} ${reuse} != ""
  ${AndIf} ${FileExists} "${folder}\${leaf}"
    StrCpy $R8 "${folder}\${leaf}"
    StrCpy $R9 $NdisCompanionStage
    Call SameFiles
    IfErrors ndis_failed
    Delete "$NdisCompanionStage"
    IfErrors ndis_failed
  ${Else}
    Rename "$NdisCompanionStage" "${folder}\${leaf}"
    IfErrors ndis_failed
    IntOp ${owned} ${owned} | ${bit}
  ${EndIf}
  StrCpy $NdisCompanionStage ""
!macroend

!macro UndoNdisFile leaf owned bit folder
  ${If} ${owned} & ${bit}
    ClearErrors
    Delete "${folder}\${leaf}"
    ${IfNot} ${Errors}
      IntOp ${owned} ${owned} ^ ${bit}
    ${EndIf}
  ${EndIf}
!macroend

Function PlaceNdis95Time
  SetOverwrite try
  !insertmacro PlaceNdisFile RDCN95.SYS "../build/RDCN95.SYS" $Ndis95Files 4 "$SYSDIR" $RepairInstall
  SetOverwrite lastused
  !insertmacro FlushSetupPath "$SYSDIR\RDCN95.SYS" ndis_failed
  ${If} $Ndis95Files & 4
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Ndis95Time" 1
    IfErrors ndis_failed
    !insertmacro FlushSetupKey "${ARP}" ndis_failed
  ${EndIf}
  ClearErrors
  Return
  ndis_failed:
    SetErrors
FunctionEnd

!macro LogNdis95Result verb prefix
  ; Draft wording for the maintainers.
  DetailPrint "HOSTCTL ndis95 ${verb} result: $0"
  Push "HOSTCTL ndis95 ${verb} result: $0"
  Call ${prefix}AppendSetupLog
  ClearErrors
!macroend

; Preserve HOSTCTL's per-adapter results in the same log as the exit code.
; If redirection is unavailable, still run the command.
!macro Ndis95Logged verb
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  StrCpy $5 '"$INSTDIR\HOSTCTL.EXE" ndis95 ${verb}'
  ; An inheritable handle at the end of the log supplies the child's output.
  System::Call '*(i 12, p 0, i 1) p .r1'
  StrCmp $1 0 ndis95_log_unlogged
  System::Call 'kernel32::CreateFileA(t "$TEMP\WINWDM-SETUP.LOG", i 0xc0000000, i 3, p r1, i 4, i 0x80, p 0) p .r2'
  System::Free $1
  StrCmp $2 -1 ndis95_log_unlogged
  System::Call 'kernel32::SetFilePointer(p r2, i 0, p 0, i 2) i .r0'
  StrCmp $0 -1 ndis95_log_close
  ; STARTUPINFOA: STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW, SW_HIDE.
  System::Call '*(i 68, p 0, p 0, p 0, i 0, i 0, i 0, i 0, i 0, i 0, i 0, i 0x101, i 0, p 0, p r2, p r2, p r2) p .r3'
  StrCmp $3 0 ndis95_log_close
  System::Call '*(p 0, p 0, i 0, i 0) p .r4'
  ${If} $4 == 0
    System::Free $3
    Goto ndis95_log_close
  ${EndIf}
  System::Call 'kernel32::CreateProcessA(p 0, t r5, p 0, p 0, i 1, i 0, p 0, p 0, p r3, p r4) i .r0'
  System::Free $3
  System::Call '*$4(p .r5, p .r6)'
  System::Free $4
  StrCmp $0 0 ndis95_log_close
  System::Call 'kernel32::CloseHandle(p r2)'
  System::Call 'kernel32::CloseHandle(p r6)'
  System::Call 'kernel32::WaitForSingleObject(p r5, i -1) i .r0'
  ${If} $0 == 0
    System::Call 'kernel32::GetExitCodeProcess(p r5, *i .r0) i .r1'
    StrCmp $1 0 0 ndis95_log_finish
  ${EndIf}
  StrCpy $0 "exit code unavailable"
  ndis95_log_finish:
    System::Call 'kernel32::CloseHandle(p r5)'
    Goto ndis95_log_done
  ndis95_log_close:
    System::Call 'kernel32::CloseHandle(p r2)'
  ndis95_log_unlogged:
    ClearErrors
    ExecWait '"$INSTDIR\HOSTCTL.EXE" ndis95 ${verb}' $0
    IfErrors 0 +2
      StrCpy $0 "could not start"
  ndis95_log_done:
    Pop $6
    Pop $5
    Pop $4
    Pop $3
    Pop $2
    Pop $1
!macroend

!macro RunNdis95 verb
  !insertmacro Ndis95Logged "${verb}"
  !insertmacro LogNdis95Result "${verb}" ""
!macroend

; Off by default (/o). Each file goes where its loader looks (design record
; 0031, section 3.5; question 294). On NT 3.1 to 4.0 the host WKNDIS.SYS goes
; to System32\Drivers, the one path WDMHOST.SYS loads it from, never over a
; file already there (question 295), and the translators with their
; OEMSETUP.INF to the kit's NDIS folder, for the system's network setup
; (question 296). On Windows 95 the host goes beside WINWDM.386, where
; WINWDM.386 loads it, and the translator with its INF to the kit's NDIS
; folder, for the new hardware wizard. On Windows 2000 the NDIS 5.1 loader
; stubs WKN51.SYS, WKN51U.SYS and WKN51K.SYS go to System32\Drivers without
; replacing an existing file, after Windows' own USBD.SYS is placed from the
; Driver Cache where System32\Drivers has none (record 0039, section 3.2).
; A miniport named on the command line is adopted through
; HOSTCTL (record 0044, question 466). On 98 Second Edition and Me the
; late static VxD adds the missing native NDIS names (record 0044, 3.3.1).
; The WPA supplicant component (task 6.9) follows it.
!macro CheckRetainedNdis path inf
  ${If} $RepairInstall != ""
  ${AndIf} ${FileExists} "${path}"
  ${AndIf} ${FileExists} "$INSTDIR\NDIS\${inf}"
    InitPluginsDir
    StrCpy $0 0
    ClearErrors
    SetOutPath "$PLUGINSDIR"
    ${IfNot} ${Errors}
      File "../build/WKNDIS.SYS"
      ${IfNot} ${Errors}
        StrCpy $5 "${path}"
        StrCpy $6 "$PLUGINSDIR\WKNDIS.SYS"
        Call SameSetupFile
      ${EndIf}
    ${EndIf}
    ClearErrors
    SetOutPath "$INSTDIR"
    IfErrors 0 +3
      StrCpy $NdisStarted ""
      Goto ndis_unavailable
    StrCmp $0 1 ndis_retained
  ${EndIf}
!macroend

Section /o "NDIS layer (optional)" SecNdis
  ${If} $InstalledNdis == 1
    ${If} ${IsWin2000}
      Call PlaceSystemUsbd
      Call ConfigureNdis51Service
      IfErrors 0 +2
        Call MaintenanceFailed
    ${EndIf}
    StrCmp $LevelSystem "WIN98SE" ndis51_vxd
    StrCmp $LevelSystem "WINME" ndis51_vxd
    StrCmp $LevelSystem "WIN95" ndis95_maintain
    StrCmp $LevelSystem "WIN95R2" ndis95_maintain
    Goto ndis_installed
  ${EndIf}
  StrCpy $NdisStarted "1"
  StrCpy $NdisHostWritten ""
  StrCpy $NdisStageOwned ""
  StrCpy $Ndis51VxdWritten ""
  StrCpy $Ndis51Written ""
  StrCpy $Ndis51Kept ""
  ${If} ${IsWin2000}
    ; v1.2's uninstaller left its WKN51K.SYS behind (it read the Ndis51K
    ; mark after deleting the kit's key). HOSTCTL verifies the size and
    ; SHA-256 and deletes that exact file through the verified handle.
    ; Setup can place the layer once the path is clear.
    ${If} ${FileExists} "$SYSDIR\drivers\WKN51K.SYS"
    ${AndIfNot} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"
    ${AndIfNot} ${FileExists} "$SYSDIR\drivers\WKN51U.SYS"
      ClearErrors
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 oldstub' $0
      IfErrors 0 +2
        StrCpy $0 3
      ${If} $0 == 0
        System::Call 'kernel32::GetFileAttributesA(t "$SYSDIR\drivers\WKN51K.SYS") i .r1 ?e'
        Pop $2
        StrCmp $1 -1 0 ndis51_oldstub_kept
        StrCmp $2 2 0 ndis51_oldstub_kept
        DetailPrint "WKN51K.SYS in the DRIVERS folder was the v1.2 kit's, left by its uninstaller; it was deleted so that this kit's can be placed."
      ${ElseIf} $0 == 4
        ndis51_oldstub_kept:
        DetailPrint "WKN51K.SYS in the DRIVERS folder is the v1.2 kit's, left by its uninstaller, but it could not be deleted."
        Goto ndis51_stub_collision
      ${ElseIf} $0 == 1
        DetailPrint "WKN51K.SYS is no longer in the DRIVERS folder."
      ${ElseIf} $0 == 2
        DetailPrint "WKN51K.SYS in the DRIVERS folder is not the v1.2 kit's; it was kept."
      ${Else}
        DetailPrint "WKN51K.SYS in the DRIVERS folder could not be checked (HOSTCTL ndis51 oldstub exit $0); it was kept."
      ${EndIf}
    ${EndIf}
    ${If} ${FileExists} "$SYSDIR\drivers\WKN51.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKN51U.SYS"
    ${OrIf} ${FileExists} "$SYSDIR\drivers\WKN51K.SYS"
      ndis51_stub_collision:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "WKN51.SYS, WKN51U.SYS or WKN51K.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed." /SD IDOK
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
      Goto ndis_done
    ${EndIf}
  ${ElseIf} ${IsNT}
    ${If} ${FileExists} "$SYSDIR\drivers\WKNDIS.SYS"
      !insertmacro CheckRetainedNdis "$SYSDIR\drivers\WKNDIS.SYS" OEMSETUP.INF
      MessageBox MB_OK|MB_ICONSTOP "WKNDIS.SYS is already in the system's DRIVERS folder. The NDIS layer was not installed." /SD IDOK
      StrCpy $NdisStarted ""
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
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
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${If} ${FileExists} "$INSTDIR\WKNDIS.SYS"
      !insertmacro CheckRetainedNdis "$INSTDIR\WKNDIS.SYS" WKNDIS95.INF
      StrCpy $NdisStarted ""
      Goto ndis_unavailable
    ${EndIf}
  ${EndIf}
  ClearErrors
  SetOutPath "$INSTDIR\NDIS"
  IfErrors ndis_failed
  SetOverwrite try
  ; The host is first written whole under a name of this run's in the NDIS
  ; folder, then moved to where its loader looks: a move does not replace a
  ; file that is there. The name is reserved with CREATE_NEW, so a file
  ; already there is never written over, and NdisCleanup deletes it only
  ; when this run created it.
  ${If} ${IsWin2000}
    Call PlaceSystemUsbd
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
    !insertmacro PlaceNdisFile OEMSETUP.INF "../ndis/oemsetup.inf" $NdisNtFiles 1 "$INSTDIR\NDIS" $RepairInstall
    !insertmacro PlaceNdisFile WKNDIS3.SYS "../build/WKNDIS3.SYS" $NdisNtFiles 2 "$INSTDIR\NDIS" $RepairInstall
    !insertmacro PlaceNdisFile WKNDIS31.SYS "../build/WKNDIS31.SYS" $NdisNtFiles 4 "$INSTDIR\NDIS" $RepairInstall
    Call ReserveNdisStage
    IfErrors ndis_failed
    File /oname=WKNDIS.TMP "../build/WKNDIS.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKNDIS.TMP" "$SYSDIR\drivers\WKNDIS.SYS"
    IfErrors ndis_failed
    StrCpy $NdisStageOwned ""
    StrCpy $NdisHostWritten "1"
  ${Else}
    ${If} $LevelSystem == "WIN95"
      Call PlaceNdis95Time
      IfErrors ndis_failed
    ${EndIf}
    !insertmacro PlaceNdisFile WKNDIS95.INF "../ndis/wkndis95.inf" $Ndis95Files 1 "$INSTDIR\NDIS" $RepairInstall
    !insertmacro PlaceNdisFile WKNDIS95.SYS "../build/WKNDIS95.SYS" $Ndis95Files 2 "$INSTDIR\NDIS" $RepairInstall
    Call ReserveNdisStage
    IfErrors ndis_failed
    File /oname=WKNDIS.TMP "../build/WKNDIS.SYS"
    IfErrors ndis_failed
    Rename "$INSTDIR\NDIS\WKNDIS.TMP" "$INSTDIR\WKNDIS.SYS"
    IfErrors ndis_failed
    StrCpy $NdisStageOwned ""
    StrCpy $NdisHostWritten "1"
  ${EndIf}
  ${If} ${IsNT}
    !insertmacro FlushSetupVolume "$SYSDIR" ndis_failed
  ${Else}
    !insertmacro FlushSetupPath "$INSTDIR\WKNDIS.SYS" ndis_failed
    !insertmacro FlushSetupPath "$INSTDIR\NDIS\WKNDIS95.INF" ndis_failed
    !insertmacro FlushSetupPath "$INSTDIR\NDIS\WKNDIS95.SYS" ndis_failed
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
    !insertmacro FlushSetupKey "${ARP}" ndis_failed
    MessageBox MB_OK|MB_ICONINFORMATION "The NDIS 5.1 loader stubs are installed. For each NDIS 5.1 miniport, after installing it, run $\"$INSTDIR\HOST\HOSTCTL.EXE$\" ndis51 adopt SERVICE, using the miniport's service name. Restart Windows to apply the selected reporting level." /SD IDOK
  ${ElseIf} ${IsNT}
    MessageBox MB_OK|MB_ICONINFORMATION "To use a hosted network adapter, add it in Control Panel, Network, Adapters: Add, Have Disk, and give the folder $INSTDIR\NDIS." /SD IDOK
  ${EndIf}
  ${If} $Maintenance == 1
    Goto ndis_installed
  ${EndIf}
  ndis_settings:
  ; An NdisMaxLevel entry already in SYSTEM.INI is kept on Windows 95, so
  ; with another level there NDIS 6.20 is refused rather than placed under
  ; it (design record 0117).
  ${If} $NdisValue == 0x614
    ${If} $LevelSystem == "WIN95"
    ${OrIf} $LevelSystem == "WIN95R2"
      ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
      ${If} $0 != ""
      ${AndIf} $0 != "6.20"
        ${If} $RepairInstall != ""
          ReadRegStr $1 HKLM "${ARP}" "NdisMaxLevelWritten"
          !insertmacro NdisLevelOwns $1 $0 $2 $3 $4
          StrCmp $2 1 ndis_apply_level
        ${EndIf}
        ; Draft wording for the maintainers.
        MessageBox MB_OK|MB_ICONSTOP "SYSTEM.INI NdisMaxLevel=$0 keeps NDIS below 6.20. Remove that entry, or choose NDIS 5.0 or 5.1, then run Setup again." /SD IDOK
        Goto ndis_failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ; The NDIS 6.20 layer is placed before its level is written, so that a
  ; failure leaves no 6.20 saved without its layer (design record 0117).
  ndis_apply_level:
  Call Ndis620Apply
  IfErrors ndis_failed
  ${If} $RepairInstall != ""
    Goto ndis_installed
  ${EndIf}
  ${If} ${IsWinNT4}
    ${If} $HostMade == "1"
      ClearErrors
      WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue
      IfErrors ndis_failed
      StrCpy $NdisCapWritten "1"
      !insertmacro FlushSetupKey "${HOSTKEY}" ndis_failed
    ${Else}
      ; An existing service owns its settings independently of this kit.
      DetailPrint "Kept the NDIS reporting settings of the existing WDMHOST service."
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    ${If} $0 == ""
      ; The kit's record of the entry first and the entry after it, so that
      ; an entry Setup wrote is never left unrecorded; the record holds the
      ; text written, so that an entry of another text is never taken for
      ; the kit's (design record 0117).
      ClearErrors
      WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"
      IfErrors ndis_failed
      StrCpy $NdisIniWritten "record"
      ; The record on the disk before the entry.
      !insertmacro Ndis620FlushRecord
      IfErrors ndis_failed
      StrCpy $R0 "N=$NdisLevel"
      Call AppendDesktopReceipt
      IfErrors ndis_failed
      WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"
      IfErrors ndis_failed
      StrCpy $NdisIniWritten "1"
      !insertmacro FlushSetupKey "${ARP}" ndis_failed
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
    StrCmp $InstalledNdis 1 ndis51_repair_failed
    ; An owned folder without a registration can contain an interrupted copy.
    StrCmp $1 1 ndis51_copy
    IfFileExists "$SYSDIR\WKN51\." ndis_unavailable
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Ndis51Vxd" 1
    IfErrors ndis_unavailable
    StrCpy $Ndis51VxdWritten "1"
  ndis51_copy:
    StrCmp $LevelSystem "WIN98" ndis51_first_edition
    Call StageNdis6Template
    IfErrors ndis_failed
    StrCpy $R8 "$SYSDIR\WKN51\WKN6R.SYS"
    StrCpy $R9 "$PLUGINSDIR\N6RTPL.TMP"
    Push $1
    Call CheckNdis6TemplateFile
    Pop $1
    IfErrors 0 ndis51_copy_files
    ; Only an owned, unregistered folder can contain an interrupted copy.
    StrCmp $1 1 0 ndis51_repair_failed
    Call CheckNdis9xRemoval
    Delete "$SYSDIR\WKN51\WKN6R.SYS"
    IfFileExists "$SYSDIR\WKN51\WKN6R.SYS" ndis51_repair_failed
    StrCpy $5 1
    Goto ndis51_copy_files
  ndis51_first_edition:
    IfFileExists "$SYSDIR\WKN51\WKN6R.SYS" ndis51_repair_failed
  ndis51_copy_files:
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
      StrCmp $5 0 ndis51_copy_hostctl
      Call CopyNewNdis6File
      IfErrors ndis_failed
      ndis51_copy_hostctl:
      Delete "$R9"
      ClearErrors
      ; The helper must support this kit's Route B commands.
      SetOverwrite on
      File "../build/HOSTCTL.EXE"
      IfErrors ndis_failed
      SetOverwrite try
      Call PlaceNdis6NetDi
      IfErrors ndis_failed
      Call CreateNdis6Shortcuts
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
    SetOverwrite on
    SetOutPath "$INSTDIR"
    SetRebootFlag true
    Goto ndis51_vxd_ready
  ndis51_registered:
    StrCmp $1 1 0 ndis_unavailable
    StrCmp $LevelSystem "WIN98" ndis51_vxd_ready
    Call RepairNdis6Template
    IfErrors ndis51_repair_failed
    Call PlaceNdis6NetDi
    IfErrors ndis51_repair_failed
    Call CreateNdis6Shortcuts
    IfErrors ndis51_repair_failed
    StrCmp $InstalledNdis 1 ndis_installed
  ndis51_vxd_ready:
    StrCpy $Ndis51VxdReady 1
    ${If} $LevelSystem == "WIN98"
      StrCpy $NdisSupplementReady 1
    ${EndIf}
    Goto ndis_installed
  ndis51_repair_failed:
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not verify or restore the NDIS files in $SYSDIR\WKN51. Release any adopted miniports, remove the NDIS component and reinstall it." /SD IDOK
    Abort
  ndis_failed:
    StrCpy $Ndis51VxdReady ""
    SetOverwrite on
    SetOutPath "$INSTDIR"
    Call NdisCleanup
    StrCpy $NdisStarted ""
    ${If} $Maintenance == 1
    ${AndIf} $NdisValue == 0x614
      Call MaintenanceFailed
    ${EndIf}
  ndis_unavailable:
    SetErrorLevel 2
    StrCpy $SetupComponentFailed 1
    ${If} $RepairInstall != ""
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "Setup could not finish repairing the NDIS layer. Retained files are available for another repair." /SD IDOK
    ${Else}
      MessageBox MB_OK|MB_ICONSTOP "The NDIS layer could not be installed." /SD IDOK
    ${EndIf}
    Goto ndis_done
  ndis95_maintain:
    StrCpy $NdisStarted 1
    ${If} $LevelSystem == "WIN95"
      Call PlaceNdis95Time
      IfErrors ndis_failed
    ${EndIf}
    Goto ndis_installed
  ndis_retained:
    ${If} $LevelSystem == "WIN95"
      Call PlaceNdis95Time
      IfErrors ndis_failed
    ${EndIf}
    Goto ndis_settings
  ndis_installed:
    ${If} $Maintenance == 1
      Call Ndis620Apply
      ${If} ${Errors}
        StrCmp $InstalledNdis 1 0 ndis_failed
        Call MaintenanceFailed
      ${EndIf}
    ${EndIf}
    StrCpy $Ndis51ReportReady 1
    StrCpy $NativeAddonInstalled 1
    ${If} $RepairInstall != ""
    ${AndIf} $NdisExplicit == 1
      ${If} $RecoveredHost == "1"
      ${OrIf} $HostMade == "1"
      ${OrIf} $LevelSystem == "WIN95"
      ${OrIf} $LevelSystem == "WIN95R2"
        Call SaveMaintenanceLevels
        StrCpy $NdisStarted ""
        StrCpy $Ndis620Started ""
        ${If} $LevelSystem == "WIN95"
        ${OrIf} $LevelSystem == "WIN95R2"
          ReadINIStr $0 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
          ; A higher foreign ceiling may still need the placed layer.
          StrCmpS $0 $NdisLevel 0 ndis_repair_saved
        ${EndIf}
        Call Ndis620Finish
        ndis_repair_saved:
      ${EndIf}
    ${EndIf}
    ${If} $LevelSystem == "WIN95"
      !insertmacro RunNdis95 scan
      ; Draft wording for the maintainers.
      ${If} $0 == 0
        MessageBox MB_OK|MB_ICONINFORMATION "When Windows finds a WINWDM network adapter, give the folder $INSTDIR\NDIS for its driver.$\r$\n$\r$\nSetup adopted any eligible native network adapters it found. Restart Windows. After installing another native adapter, run HOSTCTL ndis95 scan from the kit folder and restart Windows again." /SD IDOK
      ${Else}
        MessageBox MB_OK|MB_ICONINFORMATION "When Windows finds a WINWDM network adapter, give the folder $INSTDIR\NDIS for its driver.$\r$\n$\r$\nSetup could not finish scanning for eligible native network adapters. See the Setup log for the result. Run HOSTCTL ndis95 scan from the kit folder and restart Windows. Run the same command and restart after installing another native adapter." /SD IDOK
      ${EndIf}
    ${EndIf}
  ndis_done:
SectionEnd

!endif ; WITH_NDIS
!endif ; DESKTOP component

!ifdef WITH_NDIS | NDIS620_TRANSACTION_ONLY
; The NDIS 6.20 layer WKNDIS6.SYS (design record 0117) and the kit's record
; of it in its key: Ndis620 1 while a placement is pending (recorded, the
; move perhaps not made), 2 once the layer is placed, 3 while it is being
; removed and 4 while a staged copy whose move was not made is being
; deleted (the layer's place holding nothing of the kit's), Ndis620Id its
; size and SHA-256 ("SIZE:DIGEST"), Ndis620Stage the copy a placement
; staged, Ndis620Away the private name a removal moves the layer to,
; recorded before the move. Both are fixed names, the kit's alone,
; recorded before they are made, so that a run stopped at any step leaves
; no file that no record names: the staged copy WKNDIS6.NEW in the kit's
; NDIS folder, the private name WKNDIS6.OLD in the layer's folder. A
; WKNDIS6.SYS is the kit's only while it is the one recorded. A file of the same bytes put at the layer's path or at a
; name Setup made between runs is outside the design (record 0117, "What
; this design guards against").
!ifndef NDIS620_TRANSACTION_ONLY
!include "setup_ndis620_cng.nsh"
!endif
!macro Ndis620Functions prefix
; Where the layer goes on route A: on NT 4.0 System32\Drivers, the one path
; WDMHOST.SYS loads it from; on Windows 95 the kit's folder beside
; WINWDM.386. Elsewhere the choice is greyed and $Ndis620File stays empty.
Function ${prefix}Ndis620Path
!ifdef NDIS620_TRANSACTION_ONLY
  StrCpy $Ndis620Folder "${NDIS620_FINAL_DIR}"
  StrCpy $Ndis620File "${NDIS620_FINAL}"
!else
  StrCpy $Ndis620File ""
  StrCpy $Ndis620Folder ""
  ${If} ${IsWinNT4}
    StrCpy $Ndis620Folder "$SYSDIR\drivers"
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    StrCpy $Ndis620Folder "$INSTDIR"
  ${EndIf}
  StrCmp $Ndis620Folder "" +2
    StrCpy $Ndis620File "$Ndis620Folder\WKNDIS6.SYS"
!endif
FunctionEnd

; The size and SHA-256 of the file $R0 names, "SIZE:DIGEST", in $R1, read
; through a handle that shares no writing while it is read: "" when the
; file is not there, "?" when it cannot be read.
Function ${prefix}Ndis620Identity
  Push 1
  Call ${prefix}Ndis620IdentityShared
FunctionEnd

; As Ndis620Identity, the handle's share mode taken off the stack: 0 shares
; nothing, so that no other handle is open on the file while it is read.
Function ${prefix}Ndis620IdentityShared
  Exch $R2
  Push $R3
  System::Call 'kernel32::CreateFile(t R0, i 0x80000000, i R2, p 0, i 3, i 0, p 0) p .R2 ?e'
  Pop $R3
  ${If} $R2 == -1
    StrCpy $R1 "?"
    ${If} $R3 == 2
    ${OrIf} $R3 == 3
      StrCpy $R1 ""
    ${EndIf}
  ${Else}
    Push $R2
    Call ${prefix}Ndis620HeldId
    Pop $R1
    System::Call 'kernel32::CloseHandle(p R2)'
  ${EndIf}
  Pop $R3
  Pop $R2
FunctionEnd

; The identity of the file the handle on the stack has open, left on the
; stack in its place: "SIZE:DIGEST"; "LARGE" when the file is larger than
; the hash reads (8 MiB; both words of its size read, so that a file of
; 4 GiB or more is never taken for its size modulo 4 GiB), so larger than
; any layer the kit records: an identity no record holds, the file not the
; kit's; "?" when its size or its bytes cannot be read (GetFileSize's
; INVALID_FILE_SIZE with an error, a low word of all ones with no error
; being a size).
Function ${prefix}Ndis620HeldId
  Exch $R2
  Push $R3
  Push $R4
  Push $R5
  System::Call 'kernel32::SetLastError(i 0)'
  System::Call 'kernel32::GetFileSize(p R2, *i .R5) i .R3 ?e'
  Pop $R4
  ${If} $R3 == -1
  ${AndIf} $R4 != 0
    StrCpy $R4 "?"
  ${ElseIf} $R5 != 0
  ${OrIf} $R3 < 0
  ${OrIf} $R3 > 8388608
    StrCpy $R4 "LARGE"
  ${Else}
    Push $R2
    Call ${prefix}KmdfSha256
    Pop $R4
    ${If} $R4 == ""
      StrCpy $R4 "?"
    ${Else}
      StrCpy $R4 "$R3:$R4"
    ${EndIf}
  ${EndIf}
  StrCpy $R2 $R4
  Pop $R5
  Pop $R4
  Pop $R3
  Exch $R2
FunctionEnd

; Whether the character on top of the stack is in the set under it: 1 or
; 0 left on the stack in their place. StrCmp ignores case.
Function ${prefix}Ndis620CharIn
  Exch $0
  Exch
  Exch $1
  Push $2
  Push $3
  StrCpy $3 0
  in_next:
    StrCpy $2 $1 1 $3
    StrCmp $2 "" in_no
    StrCmp $2 $0 in_yes
    IntOp $3 $3 + 1
    Goto in_next
  in_yes:
    StrCpy $0 1
    Goto in_done
  in_no:
    StrCpy $0 0
  in_done:
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd

; Whether $R6 is an identity of the kit's form, "SIZE:DIGEST": one to nine
; decimal digits, a colon and 64 hexadecimal digits. $R0: 1 when it is, 0
; when not. A record whose identity is not of that form proves nothing.
Function ${prefix}Ndis620IdForm
  Push $R1
  Push $R2
  Push $R3
  StrCpy $R0 0
  StrCpy $R1 0
  form_size:
    StrCpy $R2 $R6 1 $R1
    StrCmp $R2 ":" form_colon
    StrCmp $R2 "" form_done
    Push "0123456789"
    Push $R2
    Call ${prefix}Ndis620CharIn
    Pop $R2
    StrCmp $R2 1 0 form_done
    IntOp $R1 $R1 + 1
    IntCmp $R1 9 form_size form_size form_done
  form_colon:
    StrCmp $R1 0 form_done
    IntOp $R1 $R1 + 1
    StrCpy $R3 $R6 "" $R1
    StrLen $R2 $R3
    IntCmp $R2 64 0 form_done form_done
    StrCpy $R1 0
  form_digit:
    IntCmp $R1 64 form_good
    StrCpy $R2 $R3 1 $R1
    Push "0123456789abcdef"
    Push $R2
    Call ${prefix}Ndis620CharIn
    Pop $R2
    StrCmp $R2 1 0 form_done
    IntOp $R1 $R1 + 1
    Goto form_digit
  form_good:
    StrCpy $R0 1
  form_done:
  Pop $R3
  Pop $R2
  Pop $R1
FunctionEnd

; Whether $R7 is the fixed scratch name on top of the stack (taken off
; it), the one name a record of that kind may name: no other kit file has
; it, and it holds no wildcard for Delete to expand. StrCmp ignores case,
; as the file system does. $R0: 1 when it is, 0 when not.
Function ${prefix}Ndis620StageName
  Exch $R1
  StrCpy $R0 0
  StrCmp $R7 $R1 0 name_done
  StrCpy $R0 1
  name_done:
  Pop $R1
FunctionEnd

; Whether nothing is at the path $R0: $R1 1 when the system answers that
; the file or its folder is not found, 0 when something is there, "?" when
; that cannot be told (a denial). IfFileExists answers "not there" to both.
Function ${prefix}Ndis620Absent
  Push $2
  System::Call 'kernel32::GetFileAttributesA(t R0) i .R1 ?e'
  Pop $2
  ${If} $R1 != -1
    StrCpy $R1 0
  ${ElseIf} $2 == 2
  ${OrIf} $2 == 3
    StrCpy $R1 1
  ${Else}
    StrCpy $R1 "?"
  ${EndIf}
  Pop $2
FunctionEnd

; Deletes the file $Ndis620TakeFile only while it is the one whose identity
; is $Ndis620TakeId, never a file put there after a check: it is first
; moved to its private name in its own folder, $Ndis620TakeDir\WKNDIS6.OLD
; (never over a file there; one there that no record names is not the
; kit's, and nothing is decided), and checked there; on NT it is checked and deleted through one handle that shares
; nothing (NtSetInformationFile with FileDispositionInformation, class 13
; of the DDK's FILE_INFORMATION_CLASS, exported by NTDLL.DLL from NT 3.1;
; Win32 there has no call that deletes the file a handle has open), so that
; the file deleted is the file checked; Windows 95 has no such call, and its
; file is checked through a handle that shares nothing and then deleted by
; its private name. A file that is not the one recorded, or that cannot be
; deleted (a layer in use), is moved back, never over a file. With
; $Ndis620TakeRecord 1 the kit's record is the layer's: the private name is
; recorded (Ndis620Away, then Ndis620 3) before the move, nothing being
; made before it, and the record set
; back to placed after a move back, so that a run stopped part way finds
; the layer; a removal already recorded is not started again over it. With
; $Ndis620TakeRecord 2 the file is a staged copy, already at a name the
; kit made in its own NDIS folder: it is checked and deleted there, as a
; file at a private name is, and never moved, so that no other name holds
; it at any time. A layer in use keeps its record for a retry after the
; restart. On XP, the routed uninstaller may queue the verified file at
; the private name, which its pending record reserves until the retry.
; $Ndis620Taken: "gone" (deleted), "none" (not the file recorded, left at
; its path), "kept" (the file recorded, left at its path, in use), "?"
; (anything else; a record that names the private name stays). XP also
; reports "queued" or "queue failed" while the removal receipt is kept.
Function ${prefix}Ndis620Take
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $R0
  Push $R1
  Push $R7
  StrCpy $Ndis620Taken "?"
  ${If} $Ndis620TakeRecord == 2
!ifdef XP_NATIVE_KMDF
  ${OrIf} $Ndis620TakeRecord == 3
!endif
    StrCpy $R7 $Ndis620TakeFile
    Goto take_check
  ${EndIf}
!ifdef NDIS620_TRANSACTION_ONLY
  StrCpy $R7 "${NDIS620_AWAY}"
!else
  StrCpy $R7 "$Ndis620TakeDir\WKNDIS6.OLD"
!endif
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Absent
  StrCmp $R1 1 0 take_unmade
  ; The private name is recorded before the state that points to it, so
  ; that a run stopped between the two writes leaves the record as it was.
  ${If} $Ndis620TakeRecord == 1
    !insertmacro Ndis620ReadValue DWORD $R1 "${ARP}" "Ndis620" take_done
    ${If} $R1 == 3
      !insertmacro Ndis620ReadValue Str $R1 "${ARP}" "Ndis620Away" take_done
      StrCmp $R1 $R7 0 take_done
      !insertmacro Ndis620ReadValue Str $R1 "${ARP}" "Ndis620Id" take_done
      StrCmpS $R1 $Ndis620TakeId 0 take_done
    ${Else}
      WriteRegStr HKLM "${ARP}" "Ndis620Away" "$R7"
      IfErrors take_unrecorded
      WriteRegDWORD HKLM "${ARP}" "Ndis620" 3
      IfErrors take_unrecorded
    ${EndIf}
    ; A retry can see state 3 in the registry cache after a failed flush.
    !insertmacro Ndis620FlushRecord
    IfErrors take_done
  ${EndIf}
  ClearErrors
  Rename "$Ndis620TakeFile" "$R7"
  ${If} ${Errors}
    ; Not moved: the file at the path, if any, is the one recorded or not.
    StrCpy $R0 $Ndis620TakeFile
    Call ${prefix}Ndis620Identity
    StrCpy $Ndis620Taken "none"
    ${If} $R1 == "?"
      StrCpy $Ndis620Taken "?"
    ${ElseIf} $R1 == $Ndis620TakeId
      StrCpy $Ndis620Taken "kept"
    ${EndIf}
    Goto take_placed
  ${EndIf}
  take_check:
  ${If} ${IsNT}
!ifdef XP_NATIVE_KMDF
    ${If} $Ndis620TakeRecord == 3
      ; FILE_FLAG_OPEN_REPARSE_POINT keeps a replaced link from selecting
      ; a different path for the digest and deletion.
      System::Call 'kernel32::CreateFile(t R7, i 0x80010000, i 0, p 0, i 3, i 0x00200000, p 0) p .R0 ?e'
      Pop $2
      ${If} $R0 == -1
        StrCmp $2 2 take_missing
        StrCmp $2 3 take_missing
      ${EndIf}
    ${Else}
!endif
    System::Call 'kernel32::CreateFile(t R7, i 0x80010000, i 0, p 0, i 3, i 0, p 0) p .R0'
!ifdef XP_NATIVE_KMDF
    ${EndIf}
!endif
    StrCpy $Ndis620Taken "?"
    ${If} $R0 != -1
!ifdef XP_NATIVE_KMDF
      ${If} $Ndis620TakeRecord == 3
        Push $R0
        Call ${prefix}Wkn6HeldImageId
        Pop $2
        StrCmp $2 "" take_close
        StrCmpS $2 $XpNativeTakeFileId +3
          StrCpy $Ndis620Taken "none"
          Goto take_close
        ${If} $Ndis620TakeId == ""
          ; Only the staging receipt allows an incomplete copy.
          StrCpy $2 ""
          Goto take_verified_id
        ${EndIf}
      ${EndIf}
!endif
      ; The identity of the file this handle holds, read as
      ; Ndis620Identity reads one ("LARGE" for a file larger than the hash
      ; reads), so that a staged name's file of any size compares with the
      ; identity Ndis620DiscardOne read.
      Push $R0
      Call ${prefix}Ndis620HeldId
      Pop $2
!ifdef XP_NATIVE_KMDF
      take_verified_id:
!endif
      StrCpy $Ndis620Taken "none"
      ${If} $2 == "?"
        StrCpy $Ndis620Taken "?"
      ${ElseIf} $2 == $Ndis620TakeId
        StrCpy $Ndis620Taken "kept"
        System::Call 'ntdll::NtSetInformationFile(p R0, *l 0, *i 1, i 1, i 13) i .r2'
        StrCmp $2 0 0 +2
          StrCpy $Ndis620Taken "deleting"
      ${EndIf}
!ifdef XP_NATIVE_KMDF
      take_close:
!endif
      System::Call 'kernel32::CloseHandle(p R0)'
    ${EndIf}
    ${If} $Ndis620Taken == "deleting"
      StrCpy $R0 $R7
      Call ${prefix}Ndis620Absent
      StrCmp $R1 1 take_gone
      StrCpy $Ndis620Taken "?"
      Goto take_done
    ${EndIf}
  ${Else}
    StrCpy $R0 $R7
    Push 0
    Call ${prefix}Ndis620IdentityShared
    ${If} $R1 == "?"
      StrCpy $Ndis620Taken "?"
    ${ElseIf} $R1 != $Ndis620TakeId
      StrCpy $Ndis620Taken "none"
    ${Else}
      StrCpy $Ndis620Taken "kept"
      Delete "$R7"
      StrCpy $R0 $R7
      Call ${prefix}Ndis620Absent
      StrCmp $R1 1 take_gone
    ${EndIf}
  ${EndIf}
!ifdef NDIS620_TRANSACTION_ONLY
!if "${prefix}" == "un."
  ; A mapped XP carrier can be renamed but still reject disposition.
  ; The XP worker can queue only this recorded private name.
  ${If} $R7 == "${NDIS620_AWAY}"
  ${AndIf} $Ndis620Taken != "none"
    Call un.Wkn6QueueCarrier
    StrCmp $Ndis620Taken "queued" take_done
    StrCmp $Ndis620Taken "queue failed" take_done
  ${EndIf}
!endif
!endif
  ; A file checked in place stays where it is.
!ifdef XP_NATIVE_KMDF
  StrCmp $Ndis620TakeRecord 3 take_done
!endif
  StrCmp $Ndis620TakeRecord 2 take_done
  ClearErrors
  Rename "$R7" "$Ndis620TakeFile"
  ${If} ${Errors}
    DetailPrint "WKNDIS6.SYS could not be moved back from $R7."
    StrCpy $Ndis620Taken "?"
    Goto take_done
  ${EndIf}
  Goto take_placed
  take_unrecorded:
  take_placed:
  ${If} $Ndis620TakeRecord == 1
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Ndis620" 2
    IfErrors take_failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" take_failed
  ${EndIf}
  Goto take_done
  take_failed:
  StrCpy $Ndis620Taken "?"
  Goto take_done
  take_unmade:
  ${If} $Ndis620TakeRecord == 1
    !insertmacro Ndis620ReadValue DWORD $R1 "${ARP}" "Ndis620" take_done
    StrCmp $R1 3 take_done
  ${EndIf}
  ; A file at the private name: the layer, if it is gone, is gone; if not,
  ; nothing is decided while that file is there.
  StrCpy $R0 $Ndis620TakeFile
  Call ${prefix}Ndis620Absent
  StrCmp $R1 1 0 take_done
  StrCpy $Ndis620Taken "none"
  Goto take_done
  take_gone:
  StrCpy $Ndis620Taken "gone"
!ifdef XP_NATIVE_KMDF
    Goto take_done
  take_missing:
    StrCpy $Ndis620Taken "none"
!endif
  take_done:
  ClearErrors
  Pop $R7
  Pop $R1
  Pop $R0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
FunctionEnd

; Deletes the staged copy of a placement whose move was not made, under
; the record marked as such (Ndis620 4, written by the caller with
; Ndis620Id and Ndis620Stage): the file at its staged name, the payload,
; the empty name made for it or a copy part-written by a run stopped while
; it wrote, checked and deleted there (Ndis620Take in place), none if the
; run stopped before it made the name; then the record. The layer's place is never looked at: whatever it holds is not
; the kit's. A copy that stays keeps the record, so that the next run finds
; it. $Ndis620State "" when done, "?" when a copy or the record stays.
Function ${prefix}Ndis620Discard
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Push $R7
  StrCpy $Ndis620State "?"
  !insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Id" discard_done
  !insertmacro Ndis620ReadValue Str $R7 "${ARP}" "Ndis620Stage" discard_done
  Call ${prefix}Ndis620DiscardOne
  StrCmp $R0 1 0 discard_done
!ifndef NDIS620_TRANSACTION_ONLY
  StrCmp $Ndis620CngResume 1 +3
  Call ${prefix}Ndis620CngRemove
  IfErrors discard_done
!endif
  ; The state goes first: a record left without it claims nothing.
  !insertmacro DeleteKitValue "${ARP}" "Ndis620" discard_done
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Id" discard_done
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" discard_done
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" discard_done
  StrCpy $Ndis620State ""
  discard_done:
  ClearErrors
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
FunctionEnd

; Ndis620Discard's step for the staged name $R7: the staged name in the
; kit's NDIS folder is the run's, whatever it holds (the copy recorded, the
; empty name made for it, or a copy
; part-written by a run stopped while it wrote; a file put there between
; runs is outside the design, record 0117), and the file there is checked
; as read and deleted there (Ndis620Take in place); any other name is left
; alone. $R0 1 when nothing of the kit's stays there, 0 when it cannot be
; told or the copy stays.
Function ${prefix}Ndis620DiscardOne
  StrCpy $R0 1
  StrCmp $R7 "" one_done
!ifdef NDIS620_TRANSACTION_ONLY
  Push "${NDIS620_STAGED}"
!else
  Push "$INSTDIR\NDIS\WKNDIS6.NEW"
!endif
  Call ${prefix}Ndis620StageName
  StrCmp $R0 1 0 one_none
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Identity
  StrCpy $R0 0
  StrCmp $R1 "?" one_done
  StrCmp $R1 "" one_none
  StrCpy $Ndis620TakeFile $R7
!ifdef NDIS620_TRANSACTION_ONLY
  StrCpy $Ndis620TakeDir "${NDIS620_FINAL_DIR}"
!else
  StrCpy $Ndis620TakeDir "$INSTDIR\NDIS"
!endif
  StrCpy $Ndis620TakeId $R1
  StrCpy $Ndis620TakeRecord 2
  Call ${prefix}Ndis620Take
  StrCmp $Ndis620Taken "gone" one_none
  StrCmp $Ndis620Taken "none" one_none one_done
  one_none:
  StrCpy $R0 1
  one_done:
FunctionEnd

!ifndef NDIS620_TRANSACTION_ONLY
!insertmacro Ndis620CngFunctions "${prefix}"
!endif

; Settles the record against the disk: a pending placement (Ndis620 1)
; whose layer is the one recorded is finished; a pending placement whose
; staged copy is still there, as recorded, was never moved, so the record
; is marked as such (Ndis620 4) and the copy deleted under it
; (Ndis620Discard: checked as the run's at a private name, never deleted by
; its path alone), and the layer's place is left alone, whatever it holds;
; a removal (Ndis620 3) stopped with the layer at its private name puts it
; back, and one whose private name is gone deleted it; the record of a
; layer that is gone or was replaced by another file is forgotten (that
; file is not the kit's), as is a record not in the kit's form. A staged
; name that holds another file is not the run's copy and is left alone. A
; record that cannot be read stays. $Ndis620State: 2 when the layer is the
; kit's ($Ndis620Recorded its identity), "" when nothing of the kit's is
; there, "?" when that cannot be told or the record cannot be changed.
Function ${prefix}Ndis620Settle
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $R0
  Push $R1
  Push $R4
  Push $R5
  Push $R6
  Push $R7
  StrCpy $Ndis620State ""
  StrCpy $Ndis620Recorded ""
  Call ${prefix}Ndis620Path
  StrCmp $Ndis620File "" settle_done
  !insertmacro Ndis620ReadValue DWORD $R5 "${ARP}" "Ndis620" settle_unsure
  !insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Id" settle_unsure
  !insertmacro Ndis620ReadValue Str $R7 "${ARP}" "Ndis620Stage" settle_unsure
  !insertmacro Ndis620ReadValue Str $R4 "${ARP}" "Ndis620Away" settle_unsure
!ifdef NDIS620_TRANSACTION_ONLY
  Push $8
  Push $9
  !insertmacro Wkn6CheckPaths "${prefix}" settle_paths_failed
  Pop $9
  Pop $8
  Goto settle_paths_ready
  settle_paths_failed:
  Pop $9
  Pop $8
  Goto settle_unsure
  settle_paths_ready:
!endif
  StrCmp $R6 "" settle_forget
  ; An identity not of the kit's form proves nothing, whatever the state.
  Call ${prefix}Ndis620IdForm
  StrCmp $R0 1 0 settle_forget
  StrCmp $R5 2 settle_check
  StrCmp $R5 3 settle_away
  StrCmp $R5 4 settle_discard
  StrCmp $R5 1 0 settle_forget
  ; A pending record always names its staged copy, the proof of a move not
  ; made; one without it, or with another name, is not the kit's.
  StrCmp $R7 "" settle_forget
!ifdef NDIS620_TRANSACTION_ONLY
  Push "${NDIS620_STAGED}"
!else
  Push "$INSTDIR\NDIS\WKNDIS6.NEW"
!endif
  Call ${prefix}Ndis620StageName
  StrCmp $R0 1 0 settle_forget
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "?" settle_unsure
  StrCmp $R1 $R6 0 settle_check
  ; The move was not made: the record says so before the copy goes, and
  ; stays until it is gone, so that it never comes to prove the layer's
  ; place.
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Ndis620" 4
  IfErrors settle_unsure
!ifdef NDIS620_TRANSACTION_ONLY
  !insertmacro Ndis620FlushRecord
  IfErrors settle_unsure
!endif
  settle_discard:
  Call ${prefix}Ndis620Discard
  StrCmp $Ndis620State "" settle_done settle_unsure
  settle_away:
  ; A removal stopped part way: the private name in the layer's folder
  ; holding the layer is moved back.
  StrCpy $R7 $R4
  StrCmp $R7 "" settle_forget
!ifdef NDIS620_TRANSACTION_ONLY
  Push "${NDIS620_AWAY}"
!else
  Push "$Ndis620Folder\WKNDIS6.OLD"
!endif
  Call ${prefix}Ndis620StageName
  StrCmp $R0 1 0 settle_forget
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "?" settle_unsure
  ; Gone (the layer deleted there, moved back, or the move not made): the
  ; layer's path tells. Another file there was moved away and its move
  ; back failed: nothing is decided while it is there.
  StrCmp $R1 "" settle_check
  StrCmp $R1 $R6 settle_away_back settle_unsure
  settle_away_back:
  ; Put back, then checked at its path as any recorded layer is.
  ClearErrors
  Rename "$R7" "$Ndis620File"
  IfErrors settle_unsure settle_check
  settle_check:
  StrCpy $R0 $Ndis620File
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "?" settle_unsure
  StrCmp $R1 "" settle_forget
  StrCmp $R1 $R6 0 settle_forget
  StrCmp $R5 2 settle_owned_stage
!ifdef NDIS620_TRANSACTION_ONLY
  !insertmacro Ndis620FlushFile $Ndis620File
  IfErrors settle_unsure
!endif
  ; A record left pending or removing proves the layer as it is; a failed
  ; rewrite keeps it so, which proves as much.
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Ndis620" 2
  IfErrors settle_owned
  settle_owned_stage:
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" settle_owned
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" settle_owned
  settle_owned:
  StrCpy $Ndis620State 2
  StrCpy $Ndis620Recorded $R6
  Goto settle_done
  settle_forget:
!ifndef NDIS620_TRANSACTION_ONLY
  StrCmp $Ndis620CngResume 1 +3
  Call ${prefix}Ndis620CngRemove
  IfErrors settle_unsure
!endif
  !insertmacro DeleteKitValue "${ARP}" "Ndis620" settle_unsure
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Id" settle_unsure
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" settle_unsure
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" settle_unsure
  Goto settle_done
  settle_unsure:
  StrCpy $Ndis620State "?"
  settle_done:
  ClearErrors
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R4
  Pop $R1
  Pop $R0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
FunctionEnd

; Removes the layer the kit placed: the record settled, the layer while it
; is the one recorded (Ndis620Take: moved to a private name, checked and
; deleted there), then the record. A layer in use keeps its record for a
; retry after the restart. Errors set when the layer or
; its record stays, with $Ndis620State "?" (unsure) or 2 (the layer stays).
Function ${prefix}Ndis620Remove
  Push $2
  Push $3
  Call ${prefix}Ndis620Settle
  StrCmp $Ndis620State "" remove_done
  StrCmp $Ndis620State "?" remove_failed
  StrCpy $Ndis620TakeFile $Ndis620File
  StrCpy $Ndis620TakeDir $Ndis620Folder
  StrCpy $Ndis620TakeId $Ndis620Recorded
  StrCpy $Ndis620TakeRecord 1
  Call ${prefix}Ndis620Take
  StrCmp $Ndis620Taken "gone" remove_forget
  StrCmp $Ndis620Taken "none" remove_forget
  StrCmp $Ndis620Taken "kept" remove_failed
  StrCpy $Ndis620State "?"
  Goto remove_failed
  remove_forget:
!ifndef NDIS620_TRANSACTION_ONLY
  Call ${prefix}Ndis620CngRemove
  IfErrors remove_failed
!endif
  !insertmacro DeleteKitValue "${ARP}" "Ndis620" remove_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Id" remove_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" remove_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" remove_failed
  StrCpy $Ndis620State ""
  remove_done:
  ClearErrors
  Pop $3
  Pop $2
  Return
  remove_failed:
  Pop $3
  Pop $2
  SetErrors
FunctionEnd
!macroend
!insertmacro Ndis620Functions ""
!insertmacro Ndis620Functions "un."

!ifndef NDIS620_TRANSACTION_ONLY
; Whether the layer is the kit's, read only, for the level shown: the
; record says placed and the layer is the one recorded. $Ndis620State 2
; when it is, "" when not, "?" when that cannot be told.
Function Ndis620Owned
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  StrCpy $Ndis620State ""
  Call Ndis620Path
  StrCmp $Ndis620File "" owned_done
  !insertmacro Ndis620ReadValue DWORD $R5 "${ARP}" "Ndis620" owned_unsure
  !insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Id" owned_unsure
  StrCmp $R5 2 0 owned_done
  StrCmp $R6 "" owned_done
  StrCpy $R0 $Ndis620File
  Call Ndis620Identity
  StrCmp $R1 "?" owned_unsure
  StrCmp $R1 $R6 0 owned_done
  StrCpy $Ndis620State 2
  Goto owned_done
  owned_unsure:
  StrCpy $Ndis620State "?"
  owned_done:
  ClearErrors
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
FunctionEnd

!endif

; The layer's size and SHA-256 ("SIZE:DIGEST", the digest in upper-case
; hexadecimal), written beside it by the build: the identity Setup expects
; of the copy it stages and of the layer it moves, taken from the payload
; itself, never from the copy on the disk, which another file could have
; replaced before it was read.
!ifndef NDIS620_TRANSACTION_ONLY
!define /file NDIS620_PAYLOAD_ID "../build/WKNDIS6.ID"
!define /file NDIS620_CNG_ID "../build/RDCCNG.ID"

!insertmacro Ndis620CngSetup "../build/RDCCNG.SYS"
!endif

; With 6.20 chosen, the layer is placed once, never over a file already
; there: written whole at the staged name in the kit's NDIS folder
; (WKNDIS6.NEW, made new, never a file already there) under a record
; written before the name is made that names it as a placement whose move
; was not made (Ndis620 4), so that a run stopped once it is made finds it;
; checked
; against the payload's size and SHA-256, which are recorded as a pending
; placement before the move, which never replaces a file; the layer checked
; after the move and only then recorded as placed.
; A layer the record names, as it is, is kept. Errors set on a failure;
; Ndis620Undo takes back what this run did. With 5.0 or 5.1 the layer goes
; after the level is saved (Ndis620Finish).
Function Ndis620Apply
  Push $2
  Push $3
  Push $R0
  Push $R1
  Call Ndis620Path
  StrCmp $Ndis620File "" apply_done
!ifndef NDIS620_TRANSACTION_ONLY
  StrCmp $NdisValue 0x614 0 apply_done
!endif
!ifndef NDIS620_TRANSACTION_ONLY
  ; Keep a recoverable companion while replacing an interrupted layer stage.
  StrCpy $Ndis620CngResume 1
!endif
  Call Ndis620Settle
!ifndef NDIS620_TRANSACTION_ONLY
  StrCpy $Ndis620CngResume ""
!endif
!ifdef NDIS620_TRANSACTION_ONLY
  ${If} $Ndis620State == 2
    StrCmpS $Ndis620Recorded "${NDIS620_PAYLOAD_ID}" apply_done apply_failed
  ${EndIf}
!else
  StrCmp $Ndis620State 2 apply_companion
!endif
  StrCmp $Ndis620State "?" apply_failed
  StrCpy $R0 $Ndis620File
  Call Ndis620Absent
  ${If} $R1 == 0
    ; Draft wording for the maintainers.
!ifndef NDIS620_TRANSACTION_ONLY
    MessageBox MB_OK|MB_ICONSTOP "WKNDIS6.SYS is already at $Ndis620File. NDIS 6.20 was not installed. Remove that file, or choose NDIS 5.0 or 5.1." /SD IDOK
!endif
  ${EndIf}
  StrCmp $R1 1 0 apply_failed
  ; A file at the staged name that no record names is not the kit's: it is
  ; neither written over nor deleted.
!ifdef NDIS620_TRANSACTION_ONLY
  StrCpy $Ndis620Stage "${NDIS620_STAGED}"
!else
  StrCpy $Ndis620Stage "$INSTDIR\NDIS\WKNDIS6.NEW"
!endif
  StrCpy $R0 $Ndis620Stage
  Call Ndis620Absent
  ${If} $R1 == 0
    ; Draft wording for the maintainers.
!ifndef NDIS620_TRANSACTION_ONLY
    MessageBox MB_OK|MB_ICONSTOP "$Ndis620Stage is not the kit's. NDIS 6.20 was not installed. Remove that file, or choose NDIS 5.0 or 5.1." /SD IDOK
!endif
    Goto apply_unstaged
  ${EndIf}
  StrCmp $R1 1 0 apply_unstaged
  StrCpy $Ndis620Started 1
  StrCpy $Ndis620Id "${NDIS620_PAYLOAD_ID}"
  ClearErrors
  WriteRegStr HKLM "${ARP}" "Ndis620Id" "$Ndis620Id"
  IfErrors apply_failed
  WriteRegStr HKLM "${ARP}" "Ndis620Stage" "$Ndis620Stage"
  IfErrors apply_failed
  WriteRegDWORD HKLM "${ARP}" "Ndis620" 4
  IfErrors apply_failed
  ; The record on the disk before the name it names is made.
  !insertmacro Ndis620FlushRecord
  IfErrors apply_failed
  ; The name made new under its record: a file that appeared there since
  ; is not the run's, and is left to the run's clean-up as unstaged.
  StrCpy $R0 $Ndis620Stage
  System::Call 'kernel32::CreateFile(t R0, i 0x40000000, i 0, p 0, i 1, i 0x80, p 0) p .R1'
  ${If} $R1 == -1
    StrCpy $Ndis620Stage ""
    Goto apply_failed
  ${EndIf}
  System::Call 'kernel32::CloseHandle(p R1)'
  SetOverwrite try
!ifdef NDIS620_TRANSACTION_ONLY
  !insertmacro Wkn6Payloads Wkn6ExtractRow
!else
  File "/oname=$Ndis620Stage" "../build/WKNDIS6.SYS"
!endif
  SetOverwrite lastused
  IfErrors apply_failed
  StrCpy $R0 $Ndis620Stage
  Call Ndis620Identity
  StrCmp $R1 $Ndis620Id 0 apply_failed
  ; A pending record checks the identity of the whole copy.
  !insertmacro Ndis620FlushFile $Ndis620Stage
  IfErrors apply_failed
!ifndef NDIS620_TRANSACTION_ONLY
  Call Ndis620CngApply
  IfErrors apply_failed
!endif
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Ndis620" 1
  IfErrors apply_failed
  !insertmacro Ndis620FlushRecord
  IfErrors apply_failed
  Rename "$Ndis620Stage" "$Ndis620File"
  IfErrors apply_failed
  StrCpy $Ndis620Written 1
  StrCpy $Ndis620Stage ""
  StrCpy $R0 $Ndis620File
  Call Ndis620Identity
  StrCmp $R1 $Ndis620Id 0 apply_failed
  ; Keep the staged name in the record until the move is flushed.
  !insertmacro Ndis620FlushFile $Ndis620File
  IfErrors apply_failed
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Ndis620" 2
  IfErrors apply_failed
  !insertmacro Ndis620FlushRecord
  IfErrors apply_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" apply_done
!ifndef NDIS620_TRANSACTION_ONLY
  Goto apply_done
  apply_companion:
  ; A second apply in the same run must keep the original rollback state.
  StrCmp $Ndis620Started "" 0 apply_done
  Call Ndis620CngApply
  IfErrors apply_failed
!endif
  apply_done:
  ClearErrors
  Pop $R1
  Pop $R0
  Pop $3
  Pop $2
  Return
  apply_unstaged:
  StrCpy $Ndis620Stage ""
  apply_failed:
  Pop $R1
  Pop $R0
  Pop $3
  Pop $2
  SetErrors
FunctionEnd

; Takes back the placement this run began: the layer only if this run
; moved it there and only while it is the one recorded (Ndis620Take); then
; a staged copy still there is deleted under the record marked as a
; placement whose move was not made (Ndis620 4, Ndis620Discard), checked
; against the payload's identity, so that the record stays while the copy
; does and never comes to prove the layer's place; then the record. A file
; that stays keeps the record, which the next run or the uninstaller
; settles. Errors set when anything stays.
Function Ndis620Undo
  Push $2
  Push $3
  Push $R0
  Push $R1
  Push $R6
  Push $R7
!ifndef NDIS620_TRANSACTION_ONLY
  ${If} $Ndis620Started == "companion"
    Call Ndis620CngRemove
    IfErrors undo_failed
    Goto undo_finished
  ${EndIf}
!endif
  StrCmp $Ndis620Started 1 0 undo_done
  ${If} $Ndis620Written == 1
    Call Ndis620Path
    StrCpy $Ndis620TakeFile $Ndis620File
    StrCpy $Ndis620TakeDir $Ndis620Folder
    StrCpy $Ndis620TakeId $Ndis620Id
    StrCpy $Ndis620TakeRecord 1
    Call Ndis620Take
    ${If} $Ndis620Taken != "gone"
    ${AndIf} $Ndis620Taken != "none"
      Goto undo_failed
    ${EndIf}
    StrCpy $Ndis620Written ""
  ${EndIf}
  StrCpy $R1 1
  ${If} $Ndis620Stage != ""
    StrCpy $R0 $Ndis620Stage
    Call Ndis620Absent
  ${EndIf}
  ${If} $R1 == 1
!ifndef NDIS620_TRANSACTION_ONLY
    Call Ndis620CngRemove
    IfErrors undo_failed
!endif
    !insertmacro DeleteKitValue "${ARP}" "Ndis620" undo_failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis620Id" undo_failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" undo_failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" undo_failed
  ${Else}
    ; The copy, the payload or a part-written one, is deleted at its own
    ; name under the record so marked (Ndis620Discard).
    ClearErrors
    WriteRegStr HKLM "${ARP}" "Ndis620Id" "$Ndis620Id"
    IfErrors undo_unrecorded
    WriteRegStr HKLM "${ARP}" "Ndis620Stage" "$Ndis620Stage"
    IfErrors undo_unrecorded
    WriteRegDWORD HKLM "${ARP}" "Ndis620" 4
    IfErrors undo_unrecorded
    Call Ndis620Discard
    StrCmp $Ndis620State "" 0 undo_failed
  ${EndIf}
  undo_finished:
  StrCpy $Ndis620Stage ""
  StrCpy $Ndis620Started ""
  undo_done:
  ClearErrors
  Pop $R7
  Pop $R6
  Pop $R1
  Pop $R0
  Pop $3
  Pop $2
  Return
  undo_unrecorded:
  ; The key takes no new record (its writes fail): the record as this run
  ; left it still names the staged copy. The copy at the run's own staged
  ; name is deleted there, never moved to another (Ndis620DiscardOne), and
  ; only then what this run wrote of the record goes, the state first, so
  ; that a run stopped between the two finds the copy recorded, and a copy
  ; that stays keeps the record.
  StrCpy $R7 $Ndis620Stage
  StrCpy $R6 $Ndis620Id
  Call Ndis620DiscardOne
  StrCmp $R0 1 0 undo_failed
!ifndef NDIS620_TRANSACTION_ONLY
  Call Ndis620CngRemove
  IfErrors undo_failed
!endif
  !insertmacro DeleteKitValue "${ARP}" "Ndis620" undo_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Id" undo_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Stage" undo_failed
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Away" undo_failed
  Goto undo_finished
  undo_failed:
  Pop $R7
  Pop $R6
  Pop $R1
  Pop $R0
  Pop $3
  Pop $2
  SetErrors
FunctionEnd

!endif

!ifndef NDIS620_TRANSACTION_ONLY
!ifdef WITH_NDIS
; NDIS 6.20 on Windows 95 needs WDM 1.20 or 6.00, which Setup chooses with
; it (question 908); a SYSTEM.INI WdmMaxLevel ceiling ($0, from
; ReadWdm95Ceiling) below 1.20 that the kit does not own would keep the
; kernel's level below that, so the choice is refused and the entry kept.
Function CheckNdis620Ceiling
  ${If} ${SectionIsSelected} ${SecNdis}
  ${AndIf} $NdisValue == 0x614
  ${AndIf} $0 < 0x120
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "SYSTEM.INI WdmMaxLevel=$Wdm95MaxBefore keeps WDM below 1.20, which NDIS 6.20 needs. Remove that entry, or choose NDIS 5.0 or 5.1, then run Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
FunctionEnd

; Maintenance of an installed NDIS layer with 5.0 or 5.1 chosen, after the
; level is saved: the layer the kit placed goes, so that a failed save
; leaves 6.20 with its layer. A layer in use keeps its record, with the new
; level saved, for a retry after a restart.
Function Ndis620Finish
  StrCmp $NdisValue 0x614 finish_done
  Call Ndis620Remove
  ${If} ${Errors}
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "WKNDIS6.SYS at $Ndis620File could not be checked or deleted, perhaps because it is in use. The level was saved and the kit's record of the file was kept. Restart Windows, then run Setup again." /SD IDOK
    Call MaintenanceFailed
  ${EndIf}
  finish_done:
FunctionEnd

; Removing the NDIS layer resets a 6.20 level the kit saved, so that adding
; the layer again places no NDIS 6 layer unasked: on NT 4.0 NdisMaxLevel of
; the WDMHOST service the kit made, on Windows 95 the SYSTEM.INI entry the
; kit's key records writing, while it holds the text recorded. The host then
; reports its default. Errors set on a failure.
Function Ndis620ResetLevel
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $R0
  Push $R1
  ClearErrors
  ${If} ${IsWinNT4}
    ; A value that cannot be read stops the removal: a 6.20 the kit saved
    ; might stay without its layer.
    !insertmacro Ndis620ReadValue Str $R0 "${ARP}" "HostService" reset_failed
    ${If} $R0 == "1"
      !insertmacro Ndis620ReadValue DWORD $R0 "${HOSTKEY}" "NdisMaxLevel" reset_failed
      ${If} $R0 != ""
      ${AndIf} $R0 = 0x614
        DeleteRegValue HKLM "${HOSTKEY}" "NdisMaxLevel"
        IfErrors reset_failed
      ${EndIf}
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    !insertmacro Ndis620ReadValue Str $R0 "${ARP}" "NdisMaxLevelWritten" reset_failed
    ClearErrors
    StrCpy $3 0
    ReadINIStr $R1 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    ${If} ${Errors}
      ; No entry, or SYSTEM.INI that cannot be read: told apart by opening it.
      ClearErrors
      FileOpen $2 "$WINDIR\SYSTEM.INI" r
      IfErrors reset_failed
      FileClose $2
      StrCpy $3 1
    ${EndIf}
    ClearErrors
    ${If} $R0 != ""
      Push $R0
      Push $R1
      Call NdisLevelOwned
      Pop $4
      ${If} $R1 == "6.20"
      ${AndIf} $4 == 1
        DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
        IfErrors reset_failed
        StrCpy $3 1
      ${EndIf}
      ; The kit's record goes once no entry is there, on a retry as well
      ; (an earlier run that deleted the entry and not the record), so that
      ; a record left behind never claims an entry written later.
      ${If} $3 == 1
        StrCpy $R0 "N="
        Call AppendDesktopReceipt
        IfErrors reset_failed
        DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"
        IfErrors reset_failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ClearErrors
  Pop $R1
  Pop $R0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Return
  reset_failed:
  Pop $R1
  Pop $R0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  SetErrors
FunctionEnd

; The report is a four-byte REG_DWORD. Keep the result of the query so a
; missing value can fall back while a malformed or unreadable one cannot.
!macro ReadNdis51Report key value
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i 1, *i .r3) i .r2'
  ${If} $2 == 0
    System::Call 'advapi32::RegQueryValueExA(i r3, t "${value}", i 0, *i .r4, *i .r0, *i 4 r5) i .r2'
    System::Call 'advapi32::RegCloseKey(i r3)'
    ${If} $2 == 0
      ${If} $4 != 4
      ${OrIf} $5 != 4
        StrCpy $2 13 ; ERROR_INVALID_DATA
      ${EndIf}
    ${EndIf}
  ${EndIf}
!macroend

; Keep the owner in the install record distinct from a requested service.
; Return the adapter path in $Ndis51ReportAdapter and the Winerror.h status
; in $2. A kit that did not record an adapter has nothing to migrate.
Function FindNdis51ReportAdapter
  StrCpy $Ndis51ReportAdapter ""
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 1, *i .r3) i .r2'
  StrCmp $2 0 0 done
  System::Call 'advapi32::RegQueryValueExA(i r3, t "Ndis51Service", i 0, *i .r4, i 0, *i .r5) i .r2'
  System::Call 'advapi32::RegCloseKey(i r3)'
  StrCmp $2 0 0 done
  StrCmp $4 1 0 invalid
  ClearErrors
  ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"
  IfErrors invalid
  StrCmp $0 "" invalid
  StrLen $4 $0
  IntOp $4 $4 + 1
  StrCmp $4 $5 0 invalid
  ${If} $LevelSystem == "WIN2000"
    StrCpy $Ndis51ReportAdapter "System\CurrentControlSet\Services\$0\Parameters"
  ${Else}
    StrCpy $Ndis51ReportAdapter "${NETCLASS}\$0"
  ${EndIf}
  Return
  invalid:
    StrCpy $2 13 ; ERROR_INVALID_DATA
  done:
FunctionEnd

; Save after component install and maintenance, so a failed add-on cannot
; change the report and a failed write can be retried with the layer in place.
; On Windows 2000 HOSTCTL set the level and deleted the recorded adapter's
; override under the transaction lock, before it enabled any adapter
; (ConfigureNdis51Service), and Setup writes neither outside the lock. On 98
; Second Edition and Me Setup holds the NDIS 5.1 transaction mutex that
; HOSTCTL's version, adopt and release take there while it decides, writes
; the level and deletes the recorded adapter's override, so that none of them
; runs in between. A level the user left as Setup found it is read again
; under the mutex (the machine value, else the recorded adapter's override),
; so that a change made since Setup started is migrated, not lost; a level
; the user changed is written as selected.
Function SaveNdis51Report
  ${If} $Ndis51ReportReady != 1
  ${OrIf} $NativeNdis != "5.0"
    Return
  ${EndIf}
  StrCmp $LevelSystem "WIN2000" saved
  ; Win9x has one namespace: the name carries no Global prefix.
  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-NDIS51-Transaction") i .r6'
  StrCmp $6 0 busy
  System::Call 'kernel32::WaitForSingleObject(i r6, i 60000) i .r7'
  ; WAIT_OBJECT_0, or WAIT_ABANDONED by a HOSTCTL that ended.
  StrCmp $7 0 locked
  StrCmp $7 128 locked
  System::Call 'kernel32::CloseHandle(i r6)'
  Goto busy
  locked:
  StrCpy $1 0
  StrCmp $NdisValue 0x501 0 +2
    StrCpy $1 1
  ; Automatic migration only (a level left as Setup found it): a level
  ; chosen by /NDISLEVEL= or on the page, or one Setup reset, is written
  ; as it is. A value that cannot be read or is not 0 or 1
  ; stops Setup before it writes or deletes anything; absence falls through.
  ${If} $NdisExplicit != 1
  ${AndIf} $NdisLevel == $CurrentNdis
    !insertmacro ReadNdis51Report "${N51REPORTKEY}" "Ndis51ReportVersion"
    ${If} $2 == 2
      Call FindNdis51ReportAdapter
      ${If} $2 == 0
        !insertmacro ReadNdis51Report "$Ndis51ReportAdapter" "WkNdis51ReportVersion"
      ${EndIf}
    ${EndIf}
    ${If} $2 == 0
      ${If} $0 == 0
      ${OrIf} $0 == 1
        StrCpy $1 $0
      ${Else}
        StrCpy $2 13 ; ERROR_INVALID_DATA
      ${EndIf}
    ${EndIf}
    StrCmp $2 0 reread_done
    StrCmp $2 2 reread_done
    System::Call 'kernel32::ReleaseMutex(i r6)'
    System::Call 'kernel32::CloseHandle(i r6)'
    Goto reread_failed
    reread_done:
  ${EndIf}
  StrCpy $2 "write"
  ClearErrors
  WriteRegDWORD HKLM "${N51REPORTKEY}" "Ndis51ReportVersion" $1
  IfErrors unlock
  Call FindNdis51ReportAdapter
  StrCmp $2 0 0 unlock
  !insertmacro DeleteKitValue "$Ndis51ReportAdapter" "WkNdis51ReportVersion" unlock
  StrCmp $2 0 0 unlock
    SetRebootFlag true
  unlock:
  System::Call 'kernel32::ReleaseMutex(i r6)'
  System::Call 'kernel32::CloseHandle(i r6)'
  StrCmp $2 "write" write_failed
  StrCmp $2 0 saved
  StrCmp $2 2 saved override_failed
  saved:
    ${If} $NdisLevel != $CurrentNdis
      SetRebootFlag true
    ${EndIf}
    Return
  write_failed:
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not save the selected NDIS reporting level." /SD IDOK
    Goto failed
  busy:
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not save the selected NDIS reporting level: another NDIS 5.1 change is in progress. Run Setup again when it has finished." /SD IDOK
    Goto failed
  reread_failed:
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not save the NDIS reporting level: the current level could not be read as 0 or 1. Nothing was changed. Run Setup again to retry." /SD IDOK
    Goto failed
  override_failed:
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup saved the selected NDIS reporting level. The recorded adapter's override could not be cleared. Run Setup again to retry." /SD IDOK
  failed:
    SetErrors
    SetErrorLevel 2
    StrCpy $SetupComponentFailed 1
FunctionEnd

!macro ClearNdis51Report failure
  !insertmacro DeleteKitValue "${N51REPORTKEY}" "Ndis51ReportVersion" ${failure}
  ; Spares other values: the key is removed only when empty.
  DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"
  ClearErrors
!macroend

; Keep the registration in place if removing a loader setting fails.
!macro RemoveNdis51VxdValues failure
  !insertmacro DeleteKitValue "${N51VXD}" "FullLookupProbe" ${failure}
  !insertmacro DeleteKitValue "${N51VXD}" "LoaderTrace" ${failure}
  !insertmacro DeleteKitValue "${N51VXD}" "EarlyPublish" ${failure}
  !insertmacro DeleteKitValue "${N51VXD}" "FullLookupApply" ${failure}
  !insertmacro DeleteKitValue "${N51VXD}" "StaticVxD" ${failure}
!macroend

; Whether the WKN51 boot registration is the kit's (design record 0031).
; Falls through when StaticVxD names the kit's VxD or is missing (value or
; key, status 2); jumps to foreign, where the payload stays, when it is there
; but is not the kit's (another path, type or length); jumps to failure,
; where the receipt stays for a retry, when it cannot be read. The answer is
; the branch taken, never a register: a register set here and tested after
; another helper can be overwritten by that helper. Uses $0 and $2 to $7.
!macro Ndis51VxdOwned foreign failure
  !insertmacro Ndis620ReadValue Str $0 "${N51VXD}" "StaticVxD" ${failure}
  ${If} $2 != 2
    StrCmp $2 0 0 ${foreign}
    StrCmp $0 "$SYSDIR\WKN51\WKN51.VXD" 0 ${foreign}
  ${EndIf}
!macroend

; Takes the WKN51 boot registration out before any of its files go (design
; record 0031): the loader settings, StaticVxD last, the key if nothing else
; is in it; then reads StaticVxD back and falls through only when it is
; missing. Jumps to failure otherwise, with the receipt kept for a retry; a
; VxD that is still registered must never lose its file. Uses $0 and $2 to
; $7.
!macro UnregisterNdis51Vxd failure
  !insertmacro RemoveNdis51VxdValues ${failure}
  DeleteRegKey /ifempty HKLM "${N51VXD}"
  ClearErrors
  !insertmacro Ndis620ReadValue Str $0 "${N51VXD}" "StaticVxD" ${failure}
  StrCmp $2 2 0 ${failure}
!macroend

!ifdef WITH_WPA
; Selected by the levels page or by unattended component planning.
Section /o "-WPA supplicant" SecWpa
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    ; The XP family's own WPA and NDIS 6.20 Setup runs last, after the kit,
    ; from its own section (design record 0111, section 15). The kit stays
    ; whatever it does.
    StrCpy $XpChildRun 1
    StrCpy $NativeAddonInstalled 1
    Goto wpa_done
  ${EndIf}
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
  ; Windows 2000: the child unticks the supplicant in a silent run without /WPA
  ; when its NDIS 6.20 payload is present, so the parent's WPA choice is passed on.
  ${If} ${IsWin2000}
    ExecWait '"$INSTDIR\WPA\SETUP.EXE" /S /WPA' $0
  ${Else}
    ExecWait '"$INSTDIR\WPA\SETUP.EXE" /S' $0
  ${EndIf}
  IfErrors wpa_failed
  StrCmp $0 0 wpa_installed
  wpa_failed:
    SetOutPath "$INSTDIR"
    Delete /REBOOTOK "$INSTDIR\WPA\SETUP.EXE"
    RMDir /REBOOTOK "$INSTDIR\WPA"
    MessageBox MB_OK|MB_ICONSTOP \
      "WPA setup failed. WDM and the installed NDIS layer were kept." /SD IDOK
    SetErrorLevel 2
    StrCpy $SetupComponentFailed 1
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
  ${OrIf} $LevelSystem == "WIN2000"
!ifdef WITH_WPA
    ; Native NDIS lets WPA stand alone, but clearing the optional layer
    ; clears the box; the user may tick it again on the levels page.
    ${If} $NdisWasSelected == 1
    ${AndIfNot} ${SectionIsSelected} ${SecNdis}
      !insertmacro UnselectSection ${SecWpa}
      StrCpy $WpaPageChoice ""
      StrCpy $WpaNdisReset 1
    ${EndIf}
!endif
    Goto keep
  ${EndIf}
  enforce_dependency:
  ${If} $NativeWdm != ""
  ${AndIf} $LevelSystem != "WIN98"
!ifdef WITH_WPA
    ; Maintenance on 98 SE, Me and 2000: clearing the installed optional
    ; layer clears the box too; the user may tick it again.
    ${If} $LevelSystem == "WIN98SE"
    ${OrIf} $LevelSystem == "WINME"
    ${OrIf} $LevelSystem == "WIN2000"
      ${If} $NdisWasSelected == 1
      ${AndIfNot} ${SectionIsSelected} ${SecNdis}
        !insertmacro UnselectSection ${SecWpa}
        StrCpy $WpaPageChoice ""
        StrCpy $WpaNdisReset 1
      ${EndIf}
      StrCpy $NdisWasSelected 0
      ${If} ${SectionIsSelected} ${SecNdis}
        StrCpy $NdisWasSelected 1
      ${EndIf}
    ${EndIf}
!endif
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
!ifdef WITH_WPA
  StrCpy $NdisWasSelected 0
  ${If} ${SectionIsSelected} ${SecNdis}
    StrCpy $NdisWasSelected 1
  ${EndIf}
!endif
FunctionEnd

Function WpaOption
  StrCmp $Maintenance 1 done
  ; Only the exact switch /WPA, as the parser read it.
  StrCmp $AddWpaRequested 1 +2
    Goto done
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
    Push "/WPA requires the NDIS layer (system=$LevelSystem, machine=$Wdm600Machine)"
    Call AppendSetupLog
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

; Reserves the NDIS host's staging name for this run: CREATE_NEW fails on a
; file that is already there. The error flag is set when it is not reserved.
Function ReserveNdisStage
  Push "$INSTDIR\NDIS\WKNDIS.TMP"
  Call ReserveNdisName
  ${IfNot} ${Errors}
    StrCpy $NdisStageOwned "1"
  ${Else}
    SetErrors
  ${EndIf}
FunctionEnd

Function ReserveNdisName
  Exch $0
  System::Call 'kernel32::CreateFileA(t r0, i 0x40000000, i 0, p 0, i 1, i 0x80, p 0) p .r0'
  IntCmp $0 -1 name_taken
  System::Call 'kernel32::CloseHandle(p r0)'
  Pop $0
  ClearErrors
  Return
  name_taken:
    Pop $0
    SetErrors
FunctionEnd

!macro RemoveNdis6NetDiFile prefix path record failure
  !insertmacro Ndis620ReadValue Str $R5 "${ARP}" "${record}" ${failure}
  ${If} $2 != 2
    StrCmp $2 0 0 ${failure}
    StrCpy $R6 "$R5"
    Call ${prefix}Ndis620IdForm
    StrCmp $R0 1 0 ${failure}
    StrCpy $R0 "${path}"
    Call ${prefix}Ndis620Identity
    StrCmp $R1 "?" ${failure}
    ${If} $R1 == $R5
      ; A reboot queue would delete whatever has this path at restart.
      Delete "${path}"
      Call ${prefix}Ndis620Absent
      StrCmp $R1 1 0 ${failure}
    ${EndIf}
    !insertmacro DeleteKitValue "${ARP}" "${record}" ${failure}
  ${EndIf}
!macroend

; The Route B Start menu items of 98 SE and Me (Setup and Uninstall): the
; two links in either shell folder, then the batch files they run.
!macro RemoveNdis6Shortcuts delete
  SetShellVarContext all
  Delete "$SMPROGRAMS\RDC WinWDM\Adopt network adapters.lnk"
  Delete "$SMPROGRAMS\RDC WinWDM\Release network adapters.lnk"
  RMDir "$SMPROGRAMS\RDC WinWDM"
  SetShellVarContext current
  Delete "$SMPROGRAMS\RDC WinWDM\Adopt network adapters.lnk"
  Delete "$SMPROGRAMS\RDC WinWDM\Release network adapters.lnk"
  RMDir "$SMPROGRAMS\RDC WinWDM"
  Delete ${delete} "$SYSDIR\WKN51\RDCADOPT.BAT"
  Delete ${delete} "$SYSDIR\WKN51\RDCRELSE.BAT"
  ClearErrors
!macroend

!macro RemoveNdis6NetDi prefix failure
  !insertmacro RemoveNdis6NetDiFile "${prefix}" "$SYSDIR\WKN6ADPT.DLL" Ndis6AdptSystem ${failure}
  !insertmacro RemoveNdis6NetDiFile "${prefix}" "$SYSDIR\WKN51\WKN6ADPT.DLL" Ndis6Adpt ${failure}
  !insertmacro RemoveNdis6NetDiFile "${prefix}" "$SYSDIR\WKN51\WKN6A32.DLL" Ndis6A32 ${failure}
!macroend

Function NdisCleanup
  ; These names are scratch even when the placed files have to stay.
  ${If} $NdisStageOwned == "1"
    ClearErrors
    Delete "$INSTDIR\NDIS\WKNDIS.TMP"
    ${IfNot} ${Errors}
      StrCpy $NdisStageOwned ""
    ${EndIf}
  ${EndIf}
  ${If} $NdisCompanionStage != ""
    ClearErrors
    Delete "$NdisCompanionStage"
    ${IfNot} ${Errors}
      StrCpy $NdisCompanionStage ""
    ${EndIf}
  ${EndIf}
  ; A failed level rollback keeps the parent and any placed layer, with
  ; their records, for Uninstall (design record 0117).
  ${If} $NdisCapWritten == "1"
    ClearErrors
    DeleteRegValue HKLM "${HOSTKEY}" "NdisMaxLevel"
    IfErrors cleanup_level_failed
    StrCpy $NdisCapWritten ""
  ${EndIf}
  ${If} $NdisIniWritten != ""
    ${If} $NdisIniWritten == "1"
      ClearErrors
      DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
      IfErrors cleanup_level_failed
      StrCpy $NdisIniWritten "record"
    ${EndIf}
    ; If the flush or entry write failed, only the record was written.
    Push $2
    Push $3
    !insertmacro DeleteKitValue "${ARP}" "NdisMaxLevelWritten" cleanup_record_failed
    Pop $3
    Pop $2
    StrCpy $NdisIniWritten ""
    ; The section's N= line was appended before the entry; the record is gone.
    ${If} ${FileExists} "$INSTDIR\${DESKTOP_RECEIPT}"
      Push $R0
      StrCpy $R0 "N="
      Call AppendDesktopReceipt
      Pop $R0
    ${EndIf}
  ${EndIf}
  Goto cleanup_undo
  cleanup_record_failed:
    ; The entry is gone. Keep the record for retry and undo the layer.
    Pop $3
    Pop $2
  cleanup_undo:
  ClearErrors
  Call Ndis620Undo
  IfErrors cleanup_kept
  ; Take back only the NDIS files; the WDM component stays as installed. The
  ; host is deleted only where this run wrote it.
  SetOutPath "$INSTDIR"
!ifdef WITH_WPA
  StrCmp $Maintenance 1 wpa_preserved
  StrCmp $RepairInstall "" 0 wpa_preserved
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" 0 wpa_removed
    ClearErrors
    ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S _?=$INSTDIR\WPA' $0
    IfErrors wpa_keep
    StrCmp $0 0 wpa_removed
    wpa_keep:
      Push "Setup aborted: The supplicant could not be removed. NDIS files were retained."
      Call AppendSetupLog
      !insertmacro FlushRegistryQuietly ""
      Abort "The supplicant could not be removed. NDIS files were retained."
  wpa_removed:
  Delete "$INSTDIR\WPA\UNINST.EXE"
  Delete "$INSTDIR\WPA\SETUP.EXE"
  RMDir "$INSTDIR\WPA"
  wpa_preserved:
!endif
  ${If} $Ndis51VxdWritten == "1"
    ; Another registration keeps the files; an unreadable one keeps them
    ; and the mark. The registration goes before any file.
    !insertmacro Ndis51VxdOwned ndis51_clean_done ndis51_clean_failed
    Call CheckNdis9xRemoval
    !insertmacro UnregisterNdis51Vxd ndis51_clean_failed
    !insertmacro RemoveNdis6NetDi "" ndis51_clean_failed
    !insertmacro RemoveNdis6Shortcuts ""
    Delete "$SYSDIR\WKN51\WKN6R.SYS.NEW"
    Delete "$SYSDIR\WKN51\HOSTCTL.EXE.NEW"
    Delete "$SYSDIR\WKN51\WKN51.VXD"
    Delete "$SYSDIR\WKN51\WKN50F.SYS"
    Delete "$SYSDIR\WKN51\WKN51L.SYS"
    Delete "$SYSDIR\WKN51\WKN51M.SYS"
    Delete "$SYSDIR\WKN51\WKN51R.SYS"
    Delete "$SYSDIR\WKN51\WKN6R.SYS"
    Delete "$SYSDIR\WKN51\HOSTCTL.EXE"
    Delete "$SYSDIR\WKN51\WKD*.SYS"
    RMDir "$SYSDIR\WKN51"
    IfFileExists "$SYSDIR\WKN51\WKN6R.SYS" ndis51_clean_failed
    IfFileExists "$SYSDIR\WKN51\." ndis51_clean_done
    !insertmacro DeleteKitValue "${ARP}" "Ndis51Vxd" ndis51_clean_failed
    StrCpy $Ndis51VxdWritten ""
    Goto ndis51_clean_done
    ndis51_clean_failed:
    SetErrors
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
  ${If} $Ndis95Files & 4
    !insertmacro UndoNdisFile RDCN95.SYS $Ndis95Files 4 "$SYSDIR"
    ${IfNot} $Ndis95Files & 4
      !insertmacro DeleteKitValue "${ARP}" "Ndis95Time" cleanup_kept
    ${EndIf}
  ${EndIf}
  Call RemoveUsbdScratch
  Delete "$INSTDIR\NDIS\WKN51.TMP"
  Delete "$INSTDIR\NDIS\WKN51U.TMP"
  Delete "$INSTDIR\NDIS\WKN51K.TMP"
  !insertmacro UndoNdisFile OEMSETUP.INF $NdisNtFiles 1 "$INSTDIR\NDIS"
  !insertmacro UndoNdisFile WKNDIS3.SYS $NdisNtFiles 2 "$INSTDIR\NDIS"
  !insertmacro UndoNdisFile WKNDIS31.SYS $NdisNtFiles 4 "$INSTDIR\NDIS"
  !insertmacro UndoNdisFile WKNDIS95.INF $Ndis95Files 1 "$INSTDIR\NDIS"
  !insertmacro UndoNdisFile WKNDIS95.SYS $Ndis95Files 2 "$INSTDIR\NDIS"
  ; Files that predated this run may keep the folder nonempty.
  RMDir "$INSTDIR\NDIS"
  ClearErrors
  ${If} $NdisIniWritten != ""
  ${OrIf} $NdisStageOwned == "1"
  ${OrIf} $NdisCompanionStage != ""
  ${OrIf} $NdisNtFiles > 0
  ${OrIf} $Ndis95Files > 0
  ${OrIf} $Ndis51VxdWritten == "1"
  ${OrIf} $Ndis51Kept == "1"
    Goto cleanup_kept
  ${EndIf}
  Return
  cleanup_level_failed:
    StrCpy $Ndis620Started ""
  cleanup_kept:
    SetErrors
FunctionEnd

!endif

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

; Check the requested Windows 7 levels before changing the installed kit.
; Interrupted placements are settled by Ndis620Apply under the 0117 record.
Function PreflightWindows7
  StrCpy $R6 0
!ifdef WITH_NDIS
  ${If} ${SectionIsSelected} ${SecNdis}
  ${AndIf} $NdisValue == 0x614
    StrCpy $R6 1
    ; A saved 6.20 whose placed file is verified can be kept by unrelated
    ; maintenance, including when an existing service keeps its settings.
    ${If} $Maintenance == 1
    ${AndIf} $NdisExplicit != 1
    ${AndIf} $CurrentNdis == "6.20"
      Call Ndis620Owned
      StrCmp $Ndis620State 2 0 +2
        StrCpy $R6 0
    ${EndIf}
  ${EndIf}
!endif
  ${If} ${IsWinNT4}
    StrCpy $R5 $R6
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
          ; Draft wording for the maintainers.
          MessageBox MB_OK|MB_ICONSTOP "The registered WDMHOST keeps its settings. This kit cannot apply WDM 6.00 or NDIS 6.20 to it. Nothing was changed." /SD IDOK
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
          File "/oname=$PLUGINSDIR\HOSTCMP.TMP" "../build/WDMHOST.SYS"
          IfErrors earlier
          StrCpy $R8 "$SYSDIR\drivers\WDMHOST.SYS"
          StrCpy $R9 "$PLUGINSDIR\HOSTCMP.TMP"
          Call SameFiles
          IfErrors repair_image
        ${EndIf}
      ${ElseIf} $Maintenance == 1
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        StrCmp $0 1 0 earlier
        ReadRegStr $0 HKLM "${HOSTKEY}" "ImagePath"
        StrCmp $0 "\SystemRoot\System32\drivers\WDMHOST.SYS" 0 earlier
        Call CheckInstalledHostImage
        IfErrors earlier
      ${EndIf}
    ${EndIf}
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${If} $Maintenance == 1
    ${AndIf} $R6 == 1
      ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
      StrCmp $0 1 0 earlier
      IfFileExists "$INSTDIR\WINWDM.386" 0 earlier
    ${EndIf}
  ${EndIf}
!ifdef WITH_NDIS
  ${If} $R6 == 1
    Call Ndis620PreflightPaths
    IfErrors collision
    Call Ndis620CngPreflight
    IfErrors cng_collision
    ; An installed parent and the adapter files must match this kit.
    ; On a new install, both host names must be free before any kit write.
    ${If} $InstalledNdis == 1
      Call CheckInstalledNdisParent
      IfErrors earlier
    ${Else}
      StrCpy $R0 "$Ndis620Folder\WKNDIS.SYS"
      Call Ndis620Absent
      ${If} $R1 != 1
        ${If} $RepairInstall == ""
          Goto parent_collision
        ${EndIf}
        Call CheckInstalledNdisParent
        IfErrors parent_collision
      ${EndIf}
      StrCpy $R0 "$INSTDIR\NDIS\WKNDIS.TMP"
      Call Ndis620Absent
      StrCmp $R1 1 0 parent_collision
    ${EndIf}
  ${EndIf}
!endif
  ClearErrors
  Return
  repair_image:
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not verify the WDMHOST.SYS image for repair. The service settings were kept." /SD IDOK
    Abort
  earlier:
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The installed files do not support the requested Windows 7 level. Nothing was changed. Remove the kit and install this one to use it." /SD IDOK
    Abort
!ifdef WITH_NDIS
  collision:
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The NDIS 6.20 destination or staging name is already in use. Nothing was changed." /SD IDOK
    Abort
  cng_collision:
    SetErrorLevel 2
    Abort
  parent_collision:
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The NDIS layer image WKNDIS.SYS or its staging name is already in place, so the NDIS 6.20 layer cannot be added. Nothing was changed." /SD IDOK
    Abort
!endif
FunctionEnd

!endif ; DESKTOP maintenance

!ifdef WITH_NDIS | NDIS620_TRANSACTION_ONLY
; Read the existing 0117 record without settling it before ownership and
; collision checks. An interrupted operation may account for an occupied
; scratch name, but a record cannot account for a file at an arbitrary path.
Function Ndis620PreflightPaths
  Call Ndis620Path
  !insertmacro Ndis620ReadValue DWORD $R5 "${ARP}" "Ndis620" blocked
  !insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Id" blocked
  !insertmacro Ndis620ReadValue Str $R7 "${ARP}" "Ndis620Stage" blocked
  !insertmacro Ndis620ReadValue Str $R4 "${ARP}" "Ndis620Away" blocked
!ifdef NDIS620_TRANSACTION_ONLY
  !insertmacro Wkn6CheckPaths "" blocked
!else
  Call Ndis620IdForm
  StrCpy $9 $R0

  StrCpy $R0 "$Ndis620Folder\WKNDIS6.OLD"
  Call Ndis620Identity
  ${If} $R1 != ""
    StrCmp $9 1 0 blocked
    StrCmp $R5 3 0 blocked
    StrCmp $R4 $R0 0 blocked
    StrCmp $R1 $R6 0 blocked
    ; Recovery must be able to move the parked layer back without replacing.
    StrCpy $R0 $Ndis620File
    Call Ndis620Absent
    StrCmp $R1 1 0 blocked
  ${EndIf}

  StrCpy $R0 "$INSTDIR\NDIS\WKNDIS6.NEW"
  Call Ndis620Identity
  StrCpy $8 $R1
  StrCmp $8 "?" blocked
  ${If} $8 != ""
    StrCmp $9 1 0 blocked
    StrCmp $R7 $R0 0 blocked
    StrCmp $R5 4 stage_known
    StrCmp $R5 1 +2
      StrCmp $R5 2 0 blocked
    StrCmp $8 $R6 0 blocked
  ${EndIf}
  stage_known:
  StrCpy $R0 $Ndis620File
  Call Ndis620Identity
  StrCmp $R1 "" clear
  StrCmp $9 1 0 blocked
  StrCmp $R1 $R6 0 blocked
  StrCmp $R5 2 clear
  ${If} $R5 == 3
    StrCmp $R4 "$Ndis620Folder\WKNDIS6.OLD" clear blocked
  ${EndIf}
  StrCmp $R5 1 0 blocked
  StrCmp $R7 "$INSTDIR\NDIS\WKNDIS6.NEW" 0 blocked
  ; The intact staged copy proves the move has not happened.
  StrCmp $8 "" 0 blocked
!endif
  clear:
    ClearErrors
    Return
  blocked:
    SetErrors
FunctionEnd
!endif

!ifndef NDIS620_TRANSACTION_ONLY
; Byte comparison of $R8 with $R9; the error flag when they differ or either
; cannot be read.
Function SameFiles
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

!ifdef WITH_NDIS
; Return $5=1 when the target is absent, 0 when it matches the staged image.
Function CheckNdis6TemplateFile
  StrCpy $5 0
  System::Call 'kernel32::GetFileAttributesA(t R8) i .r0 ?e'
  Pop $1
  StrCmp $0 -1 0 compare
  StrCmp $1 2 absent
  StrCmp $1 3 0 failed
  absent:
  StrCpy $5 1
  ClearErrors
  Return
  compare:
    Call SameFiles
    Return
  failed:
    SetErrors
FunctionEnd

; Copy across volumes under a temporary name, then publish on the same volume.
Function CopyNewNdis6File
  Delete "$R8.NEW"
  System::Call 'kernel32::CopyFileA(t R9, t "$R8.NEW", i 1) i .r0'
  StrCmp $0 0 failed
  Push $R8
  StrCpy $R8 "$R8.NEW"
  Call SameFiles
  Pop $R8
  IfErrors failed
  System::Call 'kernel32::MoveFileA(t "$R8.NEW", t R8) i .r0'
  StrCmp $0 0 failed
  ClearErrors
  Return
  failed:
    Delete "$R8.NEW"
    SetErrors
FunctionEnd

Function StageNdis6Template
  ClearErrors
  InitPluginsDir
  IfErrors done
  SetOverwrite on
  File "/oname=$PLUGINSDIR\N6RTPL.TMP" "../build/N51/WKN6R.SYS"
  done:
FunctionEnd

; An older kit can own WKN51 without owning either DLL. Only a separate
; record of the placed file's identity allows repair or removal.
!macro PlaceNdis6NetDiFile path staged record
  StrCpy $R8 "${path}"
  StrCpy $R9 "$PLUGINSDIR\${staged}"
  StrCpy $R7 "${record}"
  Call PlaceNdis6NetDiFile
  IfErrors failed
!macroend

!macro WriteNdis6Batch file command
  ClearErrors
  FileOpen $R1 "$SYSDIR\WKN51\${file}" w
  IfErrors failed
  FileWrite $R1 "@echo off$\r$\n"
  FileWrite $R1 "$\"$R0$\" ndis6 ${command}$\r$\n"
  FileWrite $R1 "pause$\r$\n"
  FileClose $R1
  IfErrors failed
!macroend

; 98 SE and Me with the NDIS layer: Start menu items that run HOSTCTL
; ndis6 adopt and release over every adapter, from batch files that keep
; the window open, started in SYSTEM\WKN51. No desktop icons.
Function CreateNdis6Shortcuts
  Push $R0
  Push $R1
  Push $OUTDIR
  ClearErrors
  GetFullPathName /SHORT $R0 "$SYSDIR\WKN51\HOSTCTL.EXE"
  IfErrors failed
  StrCmp $R0 "" failed
  !insertmacro WriteNdis6Batch RDCADOPT.BAT adopt
  !insertmacro WriteNdis6Batch RDCRELSE.BAT release
  SetShellVarContext current
  CreateDirectory "$SMPROGRAMS\RDC WinWDM"
  SetOutPath "$SYSDIR\WKN51"
  IfErrors failed
  ; Draft wording for the maintainers.
  CreateShortcut "$SMPROGRAMS\RDC WinWDM\Adopt network adapters.lnk" "$SYSDIR\WKN51\RDCADOPT.BAT"
  CreateShortcut "$SMPROGRAMS\RDC WinWDM\Release network adapters.lnk" "$SYSDIR\WKN51\RDCRELSE.BAT"
  IfErrors failed
  Pop $R1
  SetOutPath $R1
  Pop $R1
  Pop $R0
  ClearErrors
  Return
  failed:
    Pop $R1
    SetOutPath $R1
    Pop $R1
    Pop $R0
    SetErrors
FunctionEnd

Function PlaceNdis6NetDi
  ClearErrors
  InitPluginsDir
  IfErrors failed
  SetOverwrite on
  File "/oname=$PLUGINSDIR\N6ADPT.TMP" "../build/N51/WKN6ADPT.DLL"
  IfErrors failed
  File "/oname=$PLUGINSDIR\N6A32.TMP" "../build/N51/WKN6A32.DLL"
  IfErrors failed
  SetOverwrite lastused
  !insertmacro PlaceNdis6NetDiFile "$SYSDIR\WKN51\WKN6A32.DLL" N6A32.TMP Ndis6A32
  !insertmacro PlaceNdis6NetDiFile "$SYSDIR\WKN51\WKN6ADPT.DLL" N6ADPT.TMP Ndis6Adpt
  ; The converted INF names the Win16 callback by its basename.
  !insertmacro PlaceNdis6NetDiFile "$SYSDIR\WKN6ADPT.DLL" N6ADPT.TMP Ndis6AdptSystem
  ClearErrors
  Return
  failed:
    SetErrors
FunctionEnd

Function PlaceNdis6NetDiFile
  !insertmacro Ndis620ReadValue Str $R5 "${ARP}" "$R7" failed
  StrCmp $2 2 check
  StrCmp $2 0 0 failed
  StrCmp $R5 "" failed
  check:
    StrCpy $R0 "$R9"
    Call Ndis620Identity
    StrCmp $R1 "" failed
    StrCmp $R1 "?" failed
    StrCmp $R1 "LARGE" failed
    StrCpy $R4 "$R1"
    ${If} $R5 != ""
      StrCmp $R5 $R4 0 failed
    ${EndIf}
    StrCpy $R0 "$R8"
    Call Ndis620Identity
    StrCmp $R1 "" absent
    StrCmp $R1 $R5 done failed
  absent:
    ; GetTempFileName creates our scratch file on the destination volume.
    ClearErrors
    GetTempFileName $R6 "$SYSDIR\WKN51"
    IfErrors failed
    System::Call 'kernel32::CopyFileA(t R9, t R6, i 0) i .r0'
    StrCmp $0 0 discard
    Push $R8
    StrCpy $R8 "$R6"
    Call SameFiles
    Pop $R8
    IfErrors discard
    System::Call 'kernel32::MoveFileA(t R6, t R8) i .r0'
    StrCmp $0 0 discard
    StrCmp $R5 $R4 done
    ClearErrors
    WriteRegStr HKLM "${ARP}" "$R7" "$R4"
    IfErrors 0 done
    Delete "$R8"
    Goto failed
  discard:
    Delete "$R6"
  failed:
    SetErrors
    Return
  done:
    ClearErrors
FunctionEnd

Function RepairNdis6Template
  Call StageNdis6Template
  IfErrors failed
  File "/oname=$PLUGINSDIR\N51VXD.TMP" "../build/N51/WKN51.VXD"
  IfErrors failed
  File "/oname=$PLUGINSDIR\N51CTL.TMP" "../build/HOSTCTL.EXE"
  IfErrors failed

  StrCpy $R8 "$SYSDIR\WKN51\WKN51.VXD"
  StrCpy $R9 "$PLUGINSDIR\N51VXD.TMP"
  Call SameFiles
  IfErrors failed
  StrCpy $R8 "$SYSDIR\WKN51\WKN6R.SYS"
  StrCpy $R9 "$PLUGINSDIR\N6RTPL.TMP"
  Call CheckNdis6TemplateFile
  IfErrors failed
  StrCpy $6 $5
  StrCpy $R8 "$SYSDIR\WKN51\HOSTCTL.EXE"
  StrCpy $R9 "$PLUGINSDIR\N51CTL.TMP"
  Call CheckNdis6TemplateFile
  IfErrors failed

  ; Publish the helper before the template so an interrupted repair can retry.
  StrCmp $5 1 0 template
  Call CopyNewNdis6File
  IfErrors failed
  template:
  StrCmp $6 1 0 done
  StrCpy $R8 "$SYSDIR\WKN51\WKN6R.SYS"
  StrCpy $R9 "$PLUGINSDIR\N6RTPL.TMP"
  Call CopyNewNdis6File
  IfErrors 0 done
  StrCmp $5 1 0 failed
  Delete "$SYSDIR\WKN51\HOSTCTL.EXE"
  failed:
    SetErrors
    Return
  done:
    Delete "$PLUGINSDIR\N51VXD.TMP"
    Delete "$PLUGINSDIR\N51CTL.TMP"
    Delete "$PLUGINSDIR\N6RTPL.TMP"
    ClearErrors
FunctionEnd

; The installed NDIS layer carries the 6.20 layer only when its images are
; the ones this Setup holds; a kit file or a record alone does not show that.
; On NT the INF and the adapter images in the kit's NDIS folder are what
; Network Setup reads, so they are compared too (as NT3 Setup does).
Function CheckInstalledNdisParent
  InitPluginsDir
  ClearErrors
  ${If} ${IsNT}
    File "/oname=$PLUGINSDIR\NDISCMP.TMP" "../build/WKNDIS.SYS"
    IfErrors failed
    StrCpy $R8 "$SYSDIR\drivers\WKNDIS.SYS"
    StrCpy $R9 "$PLUGINSDIR\NDISCMP.TMP"
    Call SameFiles
    IfErrors failed
    File "/oname=$PLUGINSDIR\NDISCMP.TMP" "../ndis/oemsetup.inf"
    IfErrors failed
    StrCpy $R8 "$INSTDIR\NDIS\OEMSETUP.INF"
    StrCpy $R9 "$PLUGINSDIR\NDISCMP.TMP"
    Call SameFiles
    IfErrors failed
    File "/oname=$PLUGINSDIR\NDISCMP.TMP" "../build/WKNDIS3.SYS"
    IfErrors failed
    StrCpy $R8 "$INSTDIR\NDIS\WKNDIS3.SYS"
    StrCpy $R9 "$PLUGINSDIR\NDISCMP.TMP"
    Call SameFiles
    IfErrors failed
    File "/oname=$PLUGINSDIR\NDISCMP.TMP" "../build/WKNDIS31.SYS"
    IfErrors failed
    StrCpy $R8 "$INSTDIR\NDIS\WKNDIS31.SYS"
    StrCpy $R9 "$PLUGINSDIR\NDISCMP.TMP"
    Call SameFiles
    IfErrors failed
  ${Else}
    File "/oname=$PLUGINSDIR\NDISCMP.TMP" "../build/WKNDIS.SYS"
    IfErrors failed
    StrCpy $R8 "$INSTDIR\WKNDIS.SYS"
    StrCpy $R9 "$PLUGINSDIR\NDISCMP.TMP"
    Call SameFiles
    IfErrors failed
    File "/oname=$PLUGINSDIR\NDISCMP.TMP" "../build/WKNDIS95.SYS"
    IfErrors failed
    StrCpy $R8 "$INSTDIR\NDIS\WKNDIS95.SYS"
    StrCpy $R9 "$PLUGINSDIR\NDISCMP.TMP"
    Call SameFiles
    IfErrors failed
  ${EndIf}
  Delete "$PLUGINSDIR\NDISCMP.TMP"
  ClearErrors
  Return
  failed:
    Delete "$PLUGINSDIR\NDISCMP.TMP"
    SetErrors
FunctionEnd
!endif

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
      ; whatever the current value, which may have been set by hand.
      ${If} $Approximate == 2
        ClearErrors
        ReadRegDWORD $0 HKLM "${ARP}" "Wdm600Files"
        ${If} $0 != 1
          Call Refresh98Supplement
          ${If} ${Errors}
            ${If} $Wdm120Damaged == 1
              SetErrorLevel 3
              ; Draft wording for the maintainers.
              MessageBox MB_OK|MB_ICONSTOP "Setup could not finish replacing the WDM supplement and could not put the installed one back. Its files are kept in $SYSDIR\WKW120.OLD. Run Setup again, which puts them back when $SYSDIR\WKW120 is missing, or remove the kit before restarting." /SD IDOK
            ${Else}
              SetErrorLevel 2
              StrCpy $SetupComponentFailed 1
              ; Draft wording for the maintainers.
              MessageBox MB_OK|MB_ICONSTOP "Setup could not replace the installed WDM supplement with this kit's files, so the WDM 6.00 services could not be enabled. Run Setup again, or remove the kit and install this one to use these services." /SD IDOK
            ${EndIf}
            Abort
          ${EndIf}
        ${EndIf}
      ${EndIf}
      ${If} $Approximate != $CurrentApproximate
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
      ReadRegDWORD $0 HKLM "${ARP}" "Wdm120Moved"
      ${If} $0 != 4
        Call Wdm600Unused
        IfErrors w2k_change_failed
        ClearErrors
        ReadRegDWORD $Wdm120Moved HKLM "${ARP}" "Wdm120Moved"
        IfErrors w2k_change_failed
        ${If} $Wdm120Moved < 0
        ${OrIf} $Wdm120Moved >= 4
          Goto w2k_change_failed
        ${EndIf}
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
    ; These files read value 2 (WDM 6.00); a later maintenance run reads this.
    WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
    IfErrors w120_failed
    SetOutPath "$INSTDIR"
    Goto w120_placed
    w120_found:
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "A WDM supplement is already installed (System\WKW120, or the WKW120 VxD key). Setup kept the installed supplement." /SD IDOK
      Return
    w120_failed:
      SetErrorLevel 2
      StrCpy $SetupComponentFailed 1
      SetOutPath "$INSTDIR"
      Call Wdm120Cleanup
      ; Draft wording for the maintainers.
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
    ReadRegDWORD $Wdm120ApproxBefore HKLM "${N51REPORTKEY}" "WdmApproximate"
    ${If} ${Errors}
      StrCpy $Wdm120ApproxBefore ""
    ${EndIf}
    ClearErrors
    ; SYSTEM first, as HOSTCTL does, and the kit's copy only after it: a
    ; failed SYSTEM write leaves both as found, and only a failed write
    ; of the kit's copy takes the SYSTEM copy back.
    WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Approximate
    ${If} ${Errors}
      SetErrors
    ${Else}
      WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
      ${If} ${Errors}
        ; A DWORD found before is put back; a value of another type,
        ; which the stubs ignore, is not kept.
        ClearErrors
        ${If} $Wdm120ApproxBefore != ""
          WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore
        ${Else}
          DeleteRegValue HKLM "${N51REPORTKEY}" "WdmApproximate"
        ${EndIf}
        ${If} ${Errors}
          ; Draft wording for the maintainers.
          MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not restore the previous SYSTEM WdmApproximate setting. The new value may still be set." /SD IDOK
        ${ElseIf} $Wdm120ApproxBefore == ""
          DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"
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
!define KMDF_COINSTALLER "../build/kmdf/WdfCoInstaller01009.dll"
!define KMDF_LICENSE "../build/kmdf/WDF-LICENSE.RTF"
!define KMDF_HELPER "../build/WKWDFXG.EXE"
; The helper's SHA-256 (64 upper-case hex digits), written beside it by the
; build: Setup holds the helper it unpacked to these bytes.
!define /file KMDF_HELPER_SHA256 "../build/WKWDFXG.SHA"
!define KMDF_NOTICE "../resources/KMDF-NOTICE.TXT"
!include "x64.nsh"
!ifdef KMDF_OWN_PAIR
  !define KMDF_OWN_X86_LOADER "../build/WDFLDR.SYS"
  !define KMDF_OWN_X86_LIBRARY "../build/kmdf/x86/WDF01000.SYS"
  !define KMDF_OWN_X86_METADATA "../build/kmdf/x86/OWN.MET"
  !define KMDF_OWN_X86_OWNER "../build/WKWDFH.SYS"
  !define /file KMDF_OWN_X86_SHA "../build/kmdf/x86/OWN.SHA"
  !define KMDF_OWN_X86_BOOT "../build/WKWDFB.SYS"
  !ifdef XP_NATIVE_KMDF
    !define /file XP_NATIVE_LOADER_ID "../build/WKN6XP/WDFLDR.ID"
    !define /file XP_NATIVE_CORE_ID "../build/WKN6XP/WDF01000.ID"
  !endif
  !if /FileExists "../build/kmdf/amd64/OWN.SHA"
    !define KMDF_OWN_AMD64
    !define KMDF_OWN_AMD64_LOADER "../build/wdfldr-wdk/amd64/WDFLDR.SYS"
    !define KMDF_OWN_AMD64_LIBRARY "../build/kmdf/amd64/WDF01000.SYS"
    !define KMDF_OWN_AMD64_METADATA "../build/kmdf/amd64/OWN.MET"
    !define KMDF_OWN_AMD64_OWNER "../build/kmdf/amd64/WKWDFH.SYS"
    !define KMDF_OWN_AMD64_BOOT "../build/kmdf/amd64/WKWDFB.SYS"
    !define /file KMDF_OWN_AMD64_SHA "../build/kmdf/amd64/OWN.SHA"
  !endif
  ; The 98 SE and Me cold payload (record 0146): every kit with the own pair
  ; carries it, written by installer/kmdf98.py.
  !define KMDF_OWN_98
  !include "../build/KMDF98/KMDF98.NSH"
  !define KMDF98_LOADER "../build/KMDF98/WDFLDR.SYS"
  !define KMDF98_LIBRARY "../build/KMDF98/WDF01000.SYS"
  !define KMDF98_PROVIDER "../build/KMDF98/WKDPROV.SYS"
!endif
!include "setup_sha256.nsh"
!include "setup_wks600.nsh"

Function Wdm600PayloadX86
  ClearErrors
  File "/oname=$Wdm600Stage\WKS600L.SYS" "../build/W600S/WKS600L.SYS"
  IfErrors failed
  File "/oname=$Wdm600Stage\WKS600U.SYS" "../build/W600S/WKS600U.SYS"
  IfErrors failed
  Return
  failed:
    SetErrors
FunctionEnd

Function Wdm600PayloadAmd64
  ClearErrors
  File "/oname=$Wdm600Stage\WKS600L.SYS" "../build/W600SX64/WKS600L.SYS"
  IfErrors failed
  File "/oname=$Wdm600Stage\WKS600U.SYS" "../build/W600SX64/WKS600U.SYS"
  IfErrors failed
  Return
  failed:
    SetErrors
FunctionEnd

Function RefreshWdmSetupTools
  ; Write both tools whole before replacing either installed executable.
  Call Wdm600StageDirectory
  IfErrors failed
  File "../build/HOSTCTL.EXE"
  IfErrors discard
  WriteUninstaller "$Wdm600Stage\UNINST.EXE"
  IfErrors discard
  IfFileExists "$INSTDIR\HOST\HOSTCTL.EXE" 0 replace_tools
  System::Call 'kernel32::CopyFileA(t "$INSTDIR\HOST\HOSTCTL.EXE", t "$Wdm600Stage\HOSTCTL.OLD", i 1) i .r0'
  StrCmp $0 1 0 discard
  replace_tools:
  System::Call 'kernel32::MoveFileExA(t "$Wdm600Stage\HOSTCTL.EXE", t "$INSTDIR\HOST\HOSTCTL.EXE", i 9) i .r0'
  StrCmp $0 1 0 discard
  System::Call 'kernel32::MoveFileExA(t "$Wdm600Stage\UNINST.EXE", t "$INSTDIR\UNINST.EXE", i 9) i .r0'
  StrCmp $0 1 0 restore_hostctl
  SetOutPath "$INSTDIR"
  Delete "$Wdm600Stage\HOSTCTL.OLD"
  RMDir "$Wdm600Stage"
  ClearErrors
  Return
  restore_hostctl:
    IfFileExists "$Wdm600Stage\HOSTCTL.OLD" restore_previous
    ClearErrors
    Delete "$INSTDIR\HOST\HOSTCTL.EXE"
    IfErrors restore_failed discard
  restore_previous:
    System::Call 'kernel32::MoveFileExA(t "$Wdm600Stage\HOSTCTL.OLD", t "$INSTDIR\HOST\HOSTCTL.EXE", i 9) i .r0'
    StrCmp $0 1 discard
  restore_failed:
    StrCpy $0 "Setup could not restore HOSTCTL after replacing the uninstaller failed. Check $Wdm600Stage."
    MessageBox MB_OK|MB_ICONEXCLAMATION "$0" /SD IDOK
    IfSilent 0 failed
    Push $0
    Call AppendSetupLog
    Goto failed
  discard:
    SetOutPath "$INSTDIR"
    Delete "$Wdm600Stage\HOSTCTL.EXE"
    Delete "$Wdm600Stage\UNINST.EXE"
    Delete "$Wdm600Stage\HOSTCTL.OLD"
    RMDir "$Wdm600Stage"
  failed:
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
  File "../build/W120/WKW120.SYS"
  IfErrors clean_failed
  File "../build/W120/WKW120L.SYS"
  IfErrors clean_failed
  File "../build/W120/WKW120U.SYS"
  IfErrors clean_failed
  File "../build/W120/WKW120A.SYS"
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
!include "setup_kmdf.nsh"
!include "setup_kmdf98.nsh"

Section "-Native add-on result"
  ${If} $Maintenance == 1
    Call SaveMaintenanceLevels
!ifdef WITH_NDIS
    StrCpy $NdisStarted ""
    StrCpy $Ndis620Started ""
    ${If} ${SectionIsSelected} ${SecNdis}
      Call Ndis620Finish
    ${EndIf}
!endif
  ${Else}
    Call FinishNativeAddon
  ${EndIf}
!ifdef WITH_NDIS
  Call SaveNdis51Report
!endif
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
  ${If} $Wdm95RegistrationStarted == 1
    ${If} $NativeWdm == ""
      !insertmacro CheckSetupValue9x Str "${VXD}" "StaticVxD" "$INSTDIR\WINWDM.386"
    ${EndIf}
    !insertmacro CheckSetupValue9x Str "${ARP}" "InstallLocation" "$INSTDIR"
    !insertmacro CheckSetupValue9x Str "${ARP}" "UninstallString" '$\"$INSTDIR\UNINST.EXE$\"'
  ${EndIf}
  ${If} $Wdm120Placed == "1"
  ${OrIf} $InstalledWdm120 == "1"
    !insertmacro CheckSetupValue9x Str "${W120VXD}" "StaticVxD" "$SYSDIR\WKW120\WKW120.VXD"
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "Wdm120Supplement" 1
  ${EndIf}
  ${If} $Wdm120Placed == "1"
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "Wdm600Files" 1
    IntOp $1 $Approximate + 0
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "WdmApproximate" $1
  ${EndIf}
!ifdef WITH_NDIS
  ${If} $Ndis51VxdReady == "1"
    !insertmacro CheckSetupValue9x Str "${N51VXD}" "StaticVxD" "$SYSDIR\WKN51\WKN51.VXD"
    !insertmacro CheckSetupValue9x DWORD "${ARP}" "Ndis51Vxd" 1
  ${EndIf}
!endif
  verified:
  ClearErrors
  Pop $1
  Pop $0
FunctionEnd

; The last install section on 9x: verify the registry before reporting
; success or requesting a restart.
Section "-Registry durability"
  Call CheckRegistry9x
  ${If} $RegistryFlushBad != ""
    SetRebootFlag false
    SetErrorLevel 2
    Push "Setup failed: Windows did not store its registry entries: $RegistryFlushBad."
    Call AppendSetupLog
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not confirm that Windows stored its registry entries: $RegistryFlushBad. The installation is not complete. Run Setup again before you rely on it." /SD IDOK
    Abort
  ${EndIf}
!ifdef WITH_NDIS
  ${If} $Ndis51VxdReady == 1
    ${If} $LevelSystem == "WIN98"
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONINFORMATION "The Windows 98 First Edition NDIS supplement is installed in $SYSDIR\WKN51. See the NDIS guide for supported miniport imports." /SD IDOK
    ${Else}
      MessageBox MB_OK|MB_ICONINFORMATION "The shared NDIS supplement and the NDIS 5.1 and NDIS 6 loader templates are installed in $SYSDIR\WKN51. Follow the Windows 98 Second Edition and Me instructions for NDIS 5.1 or NDIS 6 adoption in the NDIS guide." /SD IDOK
    ${EndIf}
  ${EndIf}
!endif
SectionEnd

!ifdef WITH_WPA
; Windows XP and Server 2003, x86 and x64 (design record 0111, section 15):
; the starter runs this Setup there, which installs the kit and then runs the
; WPA and NDIS 6.20 child, DESKTOP\WPA\SETUP.EXE, when it is chosen: the "WPA
; and WPA2 for Wi-Fi" box, /WPA, or /NDISLEVEL=6.20. The child is this Setup's
; own embedded copy, the same bytes as the kit's. Its switches are the
; child's: kept for it and taken out of this Setup's own level reading, which
; would refuse them on these systems.
Function XpChildSwitches
  StrCpy $XpChildWpa $AddWpaRequested
  StrCpy $XpChildNdis ""
  ${If} $NdisRequested != ""
    ; The child takes /NDISLEVEL=6.20 alone and refuses any other level;
    ; refused here as well, before anything is installed.
    StrCmp $NdisRequested "6.20" 0 xp_child_level
    StrCmp $RemoveNdisRequested 1 xp_child_conflict
    StrCpy $XpChildNdis 1
  ${EndIf}
  StrCpy $AddWpaRequested ""
  StrCpy $NdisRequested ""
  StrCpy $NdisExplicit ""
  ; The child's unattended NDIS 6.20 removal goes to the child, as it did
  ; when the starter ran the child.
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/WKN6UNINSTALL" $1
  ${If} ${Errors}
  ${OrIf} $1 != ""
  ${OrIfNot} ${Silent}
    Return
  ${EndIf}
  Call ExtractXpChild
  IfErrors xp_child_start
  ClearErrors
  ExecWait '"$PLUGINSDIR\WPA\SETUP.EXE" /S /WKN6UNINSTALL' $0
  IfErrors xp_child_start
  SetErrorLevel $0
  Quit
  xp_child_start:
    Push "Setup: the Wi-Fi and NDIS 6.20 Setup could not start for /WKN6UNINSTALL."
    Call AppendSetupLog
    SetErrorLevel 2
    Quit
  xp_child_conflict:
    StrCpy $0 "/REMOVE-NDIS and /NDISLEVEL=6.20 cannot be used together. Setup stopped before making changes."
    Call XpChildRefuse
  xp_child_level:
    ; Draft wording for the maintainers.
    StrCpy $0 "Only /NDISLEVEL=6.20 is offered on Windows XP and Server 2003, by the Wi-Fi and NDIS 6.20 Setup. Setup stopped before making changes."
    Call XpChildRefuse
FunctionEnd

; A child request this Setup refuses before anything is installed: $0 says
; why, and Setup exits 2.
Function XpChildRefuse
  Push "Setup refused the Wi-Fi and NDIS 6.20 request (Setup exit 2, system=$LevelSystem): $0"
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
  SetErrorLevel 2
  Quit
FunctionEnd

; A silent NDIS request selects its framework. With a WPA-only switch and
; no KMDF request, keep the framework as Setup found it.
Function XpChildPlan
!ifdef XP_NATIVE_KMDF
  ${If} $Wdm600Machine == "x86"
  ${AndIf} $Maintenance == 1
  ${AndIfNot} ${Silent}
    Call XpNativeLayerState
    ${If} $XpNativeLayer == 0
      StrCpy $XpChildNdis 1
    ${EndIf}
  ${EndIf}
!endif
  ; On x86 NDIS 6.20 needs the native KMDF pair (record 0117, section 9.3).
  ${If} $XpChildNdis == 1
  ${AndIf} $Wdm600Machine != "amd64"
  ${AndIf} ${Silent}
    Call XpChildReadX86Kmdf
    ${If} $KmdfExplicit == 1
    ${AndIf} $KmdfRequested == "own"
    ${OrIf} $2 == "own"
      StrCpy $0 "NDIS 6.20 on x86 requires the native KMDF pair and is not offered with the own KMDF framework. Remove the own KMDF (/REMOVE-KMDF) or leave out /KMDF=own, then run Setup again. Setup stopped before making changes."
      Call XpChildRefuse
    ${EndIf}
  ${EndIf}
  ${If} $XpChildWpa == 1
  ${OrIf} $XpChildNdis == 1
    !insertmacro SelectSection ${SecWpa}
    ${If} $XpChildNdis == 1
    ${AndIf} $Wdm600Machine == "amd64"
    ${AndIf} ${Silent}
      Call XpChildSelectKmdf
    ${ElseIf} $KmdfExplicit != 1
    ${AndIf} $KmdfInstalled == ""
    ${AndIf} $FullDefaults != 2
      ; The interactive x86 page saves the selection before clearing it.
      ${If} $XpChildNdis != 1
      ${OrIf} $Wdm600Machine == "amd64"
      ${OrIf} ${Silent}
        !insertmacro UnselectSection ${SecKmdf}
      ${EndIf}
    ${EndIf}
  ${EndIf}
FunctionEnd

; Collect the NDIS choice before the KMDF section can run.
Function XpChildNdisPage
  ; The full defaults chose NDIS 6.20 with the WPA box: clearing the box
  ; clears that choice too, since this page is not shown to keep it.
  ${If} $FullDefaults == 2
  ${AndIfNot} ${SectionIsSelected} ${SecWpa}
    StrCpy $XpChildNdis ""
  ${EndIf}
  ${If} $LevelSystem != "WINXP"
  ${AndIf} $LevelSystem != "WIN2003"
    Abort
  ${EndIf}
  ${IfNot} ${SectionIsSelected} ${SecWpa}
    Abort
  ${EndIf}
  ; Draft wording for the maintainers.
  !insertmacro MUI_HEADER_TEXT "NDIS 6.20" "Choose whether to install the NDIS layer."
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
    Abort
  ${NSD_CreateCheckbox} 0 5u 100% 12u "NDIS 6.20 (Windows 7)"
  Pop $XpChildNdisBox
  ${If} $XpChildNdis == 1
    ${NSD_Check} $XpChildNdisBox
  ${EndIf}
  ${If} $Wdm600Machine == "amd64"
    ${NSD_CreateLabel} 0 25u 100% 26u "NDIS 6.20 selects the own KMDF framework. Restart Windows after Setup before using NDIS 6.20."
  ${Else}
    ${NSD_CreateLabel} 0 25u 100% 40u "NDIS 6.20 on 32-bit Windows uses the framework in Windows' standard location. Setup places the kit's framework files there and leaves out the kit's own KMDF framework. Restart Windows after Setup before using NDIS 6.20."
  ${EndIf}
  Pop $0
  nsDialogs::Show
FunctionEnd

Function XpChildNdisLeave
  ${NSD_GetState} $XpChildNdisBox $XpChildNdis
  ${If} $Wdm600Machine == "amd64"
    Return
  ${EndIf}
  ${If} $XpChildNdis == 1
    Call XpChildReadX86Kmdf
    ${If} $2 == "own"
      StrCpy $0 "NDIS 6.20 on 32-bit Windows cannot be used while the kit's own KMDF framework is installed. Remove the own KMDF (run Setup again, untick KMDF, or use /REMOVE-KMDF), restart Windows, then run Setup again. Setup stopped before making changes."
      Call XpChildRefuse
    ${EndIf}
    ${If} ${SectionIsSelected} ${SecKmdf}
      StrCpy $XpChildRestoreKmdf 1
      !insertmacro UnselectSection ${SecKmdf}
    ${EndIf}
  ${Else}
    Call XpChildRestoreX86Kmdf
  ${EndIf}
FunctionEnd

Function XpChildRestoreX86Kmdf
  ${If} $XpChildRestoreKmdf == 1
    !insertmacro SelectSection ${SecKmdf}
    StrCpy $XpChildRestoreKmdf ""
  ${EndIf}
FunctionEnd

Function XpChildReadX86Kmdf
  StrCpy $2 $KmdfInstalled
  ${If} $RepairInstall == 1
    ; Repair does not populate KmdfInstalled. The own route has its own receipt.
    ReadRegStr $2 HKLM "${ARP}" "KmdfOwnSetup"
    ${If} $2 != ""
      StrCpy $2 "own"
    ${EndIf}
  ${EndIf}
FunctionEnd

Function XpChildKmdfPre
  ${If} $LevelSystem != "WINXP"
  ${AndIf} $LevelSystem != "WIN2003"
    Return
  ${EndIf}
  ${If} $Wdm600Machine == "amd64"
  ${AndIf} $XpChildNdis == 1
    !insertmacro SelectSection ${SecWpa}
    Call XpChildSelectKmdf
  ${ElseIf} $Wdm600Machine != "amd64"
  ${AndIfNot} ${SectionIsSelected} ${SecWpa}
    ; Going Back and clearing WPA skips the NDIS choice page.
    Call XpChildRestoreX86Kmdf
  ${EndIf}
FunctionEnd

Function XpChildSelectKmdf
  StrCpy $2 $KmdfInstalled
  ${If} $RepairInstall == 1
    ; Read the kit's route for this check without setting maintenance state.
    !insertmacro KmdfReadMicrosoftRoute $2
  ${EndIf}
  ${If} $2 != ""
  ${AndIf} $2 != "own"
    ; Draft wording for the maintainers.
    StrCpy $0 "NDIS 6.20 on x64 requires the own KMDF framework. Remove the installed KMDF (/REMOVE-KMDF), restart Windows, then run Setup again. Setup stopped before making changes."
    Call XpChildRefuse
  ${EndIf}
  ${If} $KmdfExplicit == 1
  ${AndIf} $KmdfRequested != "own"
  ${OrIf} $KmdfRemoveRequested == 1
    ; Draft wording for the maintainers.
    StrCpy $0 "NDIS 6.20 on x64 requires /KMDF=own. Setup stopped before making changes."
    Call XpChildRefuse
  ${EndIf}
  ${If} $KmdfOwnArch != "amd64"
  ${AndIf} $KmdfOwnRecord != "installed"
    StrCpy $0 "NDIS 6.20 on x64 requires the own KMDF framework. Run Setup from a kit with the amd64 framework."
    Call XpChildRefuse
  ${EndIf}
  !insertmacro SelectSection ${SecKmdf}
  ${If} $KmdfOwnArch == "amd64"
    StrCpy $KmdfRequested "own"
  ${EndIf}
  Push "Setup: selected the own KMDF component for amd64 NDIS 6.20."
  Call AppendSetupLog
FunctionEnd

Function ExtractXpChild
  InitPluginsDir
  ClearErrors
  SetOutPath "$PLUGINSDIR\WPA"
  File "../build/DESKTOP/WPA/SETUP.EXE"
  SetOutPath "$PLUGINSDIR"
FunctionEnd

!ifdef XP_NATIVE_KMDF
!include "setup_xp_native_kmdf.nsh"

Section "-XP native KMDF for NDIS 6.20"
  Call XpNativeInstall
  ${If} ${Errors}
    SetErrorLevel 2
    MessageBox MB_OK|MB_ICONSTOP "Setup could not prepare the KMDF framework for NDIS 6.20. Close other Setup programs, resolve any conflicting framework installation, and run Setup again." /SD IDOK
    Abort
  ${EndIf}
SectionEnd
!endif

; Last, after the kit and its components: the child, which shows its own
; page (the supplicant and NDIS 6.20) or, unattended, takes /S and the
; child's switches it was given. A child that needs a restart sets Setup's
; reboot flag. Child failures pass through their exit code and keep the kit.
Section "-XP Wi-Fi and NDIS 6.20 Setup"
  StrCmp $XpChildRun 1 0 xp_child_done
  Call ExtractXpChild
  IfErrors xp_child_failed
!ifdef XP_NATIVE_KMDF
  ${If} $Wdm600Machine == "x86"
  ${AndIf} $XpChildNdis == 1
    Call XpNativeGuid
    IfErrors xp_child_failed
    StrCpy $XpNativeChildRunId $1
  ${EndIf}
!endif
  StrCpy $1 ""
  IfSilent xp_child_silent
  ; DESKTOP made the NDIS choice before SecKmdf. The child still offers WPA.
  StrCmp $Wdm600Machine "amd64" 0 xp_child_x86
  StrCpy $1 " /XPX64DESKTOP"
  Goto xp_child_ndis
  xp_child_x86:
    StrCpy $1 " /XPX86DESKTOP"
    Goto xp_child_ndis
  xp_child_silent:
    StrCpy $1 " /S"
  xp_child_ndis:
    ; The parent's WPA choice goes to the child in both paths; an interactive
    ; child starts its supplicant box ticked for it. The levels page's box,
    ; where it was shown, is the choice then.
    StrCpy $2 $XpChildWpa
    StrCmp $WpaPageChoice "" +2
      StrCpy $2 $WpaPageChoice
    StrCmp $2 1 0 +2
      StrCpy $1 "$1 /WPA"
    StrCmp $XpChildNdis 1 0 +2
      StrCpy $1 "$1 /NDISLEVEL=6.20"
!ifdef XP_NATIVE_KMDF
    StrCmp $XpNativeChildRunId "" +2
      StrCpy $1 "$1 /WKN6RUN=$XpNativeChildRunId"
!endif
  DetailPrint "Running the Wi-Fi and NDIS 6.20 Setup"
  ClearErrors
  ExecWait '"$PLUGINSDIR\WPA\SETUP.EXE"$1' $0
  IfErrors xp_child_failed
  SetOutPath "$INSTDIR"
  StrCmp $0 0 xp_child_done
  StrCmp $0 3010 0 xp_child_error
    SetRebootFlag true
    Push "Setup: the Wi-Fi and NDIS 6.20 Setup completed (restart flagged)."
    Call AppendSetupLog
    Goto xp_child_done
  xp_child_error:
    StrCpy $XpChildFailed 1
!ifdef XP_NATIVE_KMDF
    Push $0
    ${If} $XpNativeChildRunId != ""
      ; The worker checks this token under its own NDIS lock.
      ExecWait '"$PLUGINSDIR\WPA\SETUP.EXE" /S /WKN6UNINSTALL /WKN6RUN=$XpNativeChildRunId' $0
    ${EndIf}
    Call XpNativeUndo
    Pop $0
!endif
    Push "Setup: the Wi-Fi and NDIS 6.20 Setup exited $0. The kit was kept."
    Call AppendSetupLog
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONEXCLAMATION "The Wi-Fi and NDIS 6.20 Setup did not finish. RDC WinWDM was installed and kept." /SD IDOK
    SetErrorLevel $0
    Goto xp_child_done
  xp_child_failed:
    StrCpy $XpChildFailed 1
!ifdef XP_NATIVE_KMDF
    Call XpNativeUndo
!endif
    SetOutPath "$INSTDIR"
    Push "Setup: the Wi-Fi and NDIS 6.20 Setup could not start. The kit was kept."
    Call AppendSetupLog
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The Wi-Fi and NDIS 6.20 Setup could not start. RDC WinWDM was installed and kept." /SD IDOK
    SetErrorLevel 2
  xp_child_done:
SectionEnd

; The uninstall command's program: the text inside its leading quotes, or
; up to its first space.
Function un.XpUninstallImage
  Exch $0
  Push $1
  Push $2
  StrCpy $1 $0 1
  StrCpy $2 " "
  ${If} $1 == '"'
    StrCpy $0 $0 "" 1
    StrCpy $2 '"'
  ${EndIf}
  Push $3
  StrCpy $1 0
  image_scan:
    StrCpy $3 $0 1 $1
    StrCmp $3 "" image_end
    StrCmp $3 $2 image_end
    IntOp $1 $1 + 1
    Goto image_scan
  image_end:
  StrCpy $0 $0 $1
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd

; Before anything of the kit's is removed on XP and Server 2003: the
; child's components, the supplicant first and NDIS 6.20 after it, the
; reverse of the child's install. Each runs from a private copy with _?=,
; so that Uninstall waits for it and reads its exit code. A removal that
; fails, or that waits for a restart (its record still there), keeps the
; whole kit.
Function un.XpChildRemove
  Push $2
  InitPluginsDir
  ClearErrors
  ReadRegStr $0 HKLM "${XPWPA_ARP}" "UninstallString"
  ${If} $0 != ""
    Push $0
    Call un.XpUninstallImage
    Pop $0
    ClearErrors
    CopyFiles /SILENT "$0" "$PLUGINSDIR\WPAUN.EXE"
    IfErrors xp_remove_failed
    ExecWait '"$PLUGINSDIR\WPAUN.EXE" /S _?=$WINDIR\WKWPASVC' $1
    IfErrors xp_remove_failed
    StrCmp $1 0 0 xp_remove_failed
    ClearErrors
    ReadRegStr $0 HKLM "${XPWPA_ARP}" "UninstallString"
    StrCmp $0 "" 0 xp_remove_restart
  ${EndIf}
  ${If} ${RunningX64}
    SetRegView 64
  ${EndIf}
  ClearErrors
  ReadRegStr $0 HKLM "${XPWKN6_ARP}" "UninstallString"
  ${If} ${RunningX64}
    SetRegView 32
  ${EndIf}
  ${If} $0 != ""
    Push $0
    Call un.XpUninstallImage
    Pop $0
    ClearErrors
    CopyFiles /SILENT "$0" "$PLUGINSDIR\WKN6UN.EXE"
    IfErrors xp_remove_failed
    ExecWait '"$PLUGINSDIR\WKN6UN.EXE" /S /WKN6UNINSTALL _?=$PLUGINSDIR' $1
    IfErrors xp_remove_failed
    StrCmp $1 0 0 xp_remove_failed
    ${If} ${RunningX64}
      SetRegView 64
    ${EndIf}
    ClearErrors
    ReadRegStr $0 HKLM "${XPWKN6_ARP}" "UninstallString"
    ${If} ${RunningX64}
      SetRegView 32
    ${EndIf}
    StrCmp $0 "" 0 xp_remove_restart
  ${EndIf}
  Pop $2
  Return
  xp_remove_restart:
    Pop $2
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    Abort "The Wi-Fi supplicant or NDIS 6.20 finishes its removal when Windows restarts. Restart Windows, then remove RDC WinWDM again."
  xp_remove_failed:
    Pop $2
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    Abort "Uninstall could not remove the Wi-Fi supplicant or NDIS 6.20. Remove them in Add or Remove Programs, then remove RDC WinWDM again."
FunctionEnd
!endif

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
  Delete /REBOOTOK "$INSTDIR\HOST\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\INFCONV.EXE"
  Delete /REBOOTOK "$INSTDIR\INFCONVC.EXE"
  !insertmacro RemoveDesktopStartMenu
  RMDir /REBOOTOK "$INSTDIR\HOST"
  RMDir /REBOOTOK "$INSTDIR"
  Abort
!ifdef WITH_WPA
  done:
!endif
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
  StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" 0 failed
  start_removal:
  ; State 3 retains ownership during removal. Setup resumes it before
  ; changing the selected level, and Uninstall can retry after a restart.
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Wdm120Supplement" 3
  IfErrors failed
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
  DeleteRegKey /ifempty HKLM "${W120VXD}"
  Delete "$SYSDIR\WKW120\WKW120.VXD"
  Delete "$SYSDIR\WKW120\WKW120.SYS"
  Delete "$SYSDIR\WKW120\WKW1209.SYS"
  Delete "$SYSDIR\WKW120\WKD*.SYS"
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" failed
  IfFileExists "$SYSDIR\WKW120\WKW120.SYS" failed
  IfFileExists "$SYSDIR\WKW120\WKW1209.SYS" failed
  IfFileExists "$SYSDIR\WKW120\WKD*.SYS" failed
  RMDir "$SYSDIR\WKW120"
  ; Side folders a failed maintenance replacement may have left.
  RMDir /r "$SYSDIR\WKW120.NEW"
  RMDir /r "$SYSDIR\WKW120.OLD"
  DeleteRegValue HKLM "${ARP}" "Wdm600Files"
  ClearErrors
  DeleteRegValue HKLM "${ARP}" "Wdm120Supplement"
  Return
  failed:
  SetErrors
FunctionEnd
!macroend
!insertmacro DefineRemove98Supplement ""
!insertmacro DefineRemove98Supplement "un."

; Any maintenance on Windows 98 or Me with the supplement installed, first
; (the base section, before any step that can abort; again in the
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
  IfFileExists "$SYSDIR\WKW120.OLD\WKW120.VXD" 0 recover_done
  ClearErrors
  Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"
  IfErrors 0 recover_put_back
    SetErrorLevel 3
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not put back the WDM supplement kept in $SYSDIR\WKW120.OLD. Remove the kit before restarting." /SD IDOK
    Abort
  recover_put_back:
    DetailPrint "Put back the WDM supplement kept in $SYSDIR\WKW120.OLD."
    Goto recover_done
  recover_live:
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" 0 recover_done
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" 0 recover_refused
  IfFileExists "$SYSDIR\WKW120\WKW120.SYS" 0 recover_refused
  RMDir /r "$SYSDIR\WKW120.OLD"
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" recover_refused
  DetailPrint "Removed the replaced WDM supplement left in $SYSDIR\WKW120.OLD."
  Goto recover_done
  recover_refused:
    SetErrorLevel 3
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not finish recovering the WDM supplement. Files may remain in $SYSDIR\WKW120 and $SYSDIR\WKW120.OLD. Remove the kit and install this one." /SD IDOK
    Abort
  recover_done:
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
  ReadRegStr $0 HKLM "${W120VXD}" "StaticVxD"
  StrCmp $0 "$SYSDIR\WKW120\WKW120.VXD" 0 refresh_refused
  IfFileExists "$SYSDIR\WKW120.OLD\*.*" refresh_refused
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" 0 refresh_refused
  RMDir /r "$SYSDIR\WKW120.NEW"
  IfFileExists "$SYSDIR\WKW120.NEW\*.*" refresh_refused
  ClearErrors
  SetOutPath "$SYSDIR\WKW120.NEW"
  File "../build/WKW120.VXD"
  File "../build/W120/WKW120.SYS"
  File "../build/W120/WKW1209.SYS"
  File "../build/detect/WKD*.SYS"
  SetOutPath "$INSTDIR"
  IfErrors refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKW120.VXD" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKW120.SYS" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKW1209.SYS" 0 refresh_clean
  IfFileExists "$SYSDIR\WKW120.NEW\WKD*.SYS" 0 refresh_clean
  ClearErrors
  Rename "$SYSDIR\WKW120" "$SYSDIR\WKW120.OLD"
  IfErrors refresh_clean
  IfFileExists "$SYSDIR\WKW120\*.*" refresh_restore
  Rename "$SYSDIR\WKW120.NEW" "$SYSDIR\WKW120"
  IfErrors refresh_restore
  IfFileExists "$SYSDIR\WKW120\WKW120.VXD" 0 refresh_swap_back
  IfFileExists "$SYSDIR\WKW120\WKW120.SYS" 0 refresh_swap_back
  ClearErrors
  WriteRegDWORD HKLM "${ARP}" "Wdm600Files" 1
  IfErrors refresh_swap_back
  RMDir /r "$SYSDIR\WKW120.OLD"
  ClearErrors
  Return
  refresh_swap_back:
    ; This kit's set is in place but cannot be recorded: it goes back to
    ; WKW120.NEW and the installed set returns.
    ClearErrors
    Rename "$SYSDIR\WKW120" "$SYSDIR\WKW120.NEW"
    IfErrors refresh_damaged
  refresh_restore:
    ClearErrors
    Rename "$SYSDIR\WKW120.OLD" "$SYSDIR\WKW120"
    IfErrors refresh_damaged
  refresh_clean:
    SetOutPath "$INSTDIR"
    RMDir /r "$SYSDIR\WKW120.NEW"
  refresh_refused:
    SetErrors
    Return
  refresh_damaged:
    StrCpy $Wdm120Damaged 1
    SetErrors
FunctionEnd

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
FunctionEnd
Function .onInstSuccess
  IfRebootFlag setup_finished_reboot
    Push "Setup: section script completed (no restart flagged)."
    Goto setup_finished_log
  setup_finished_reboot:
!ifdef WITH_WPA
    ${If} $SetupComponentFailed != 1
    ${AndIf} $XpChildFailed != 1
    ${AndIf} $XpChildRun == 1
    ${AndIf} $XpChildNdis == 1
    ${AndIf} ${Silent}
      SetErrorLevel 3010
    ${EndIf}
!endif
    Push "Setup: section script completed (restart flagged)."
  setup_finished_log:
    Call SetupCheckpoint
FunctionEnd

; A failed install takes back the NDIS files of the run, when the NDIS
; component is built, and the supplement of the run, in every build.
Function .onInstFailed
!ifdef XP_NATIVE_KMDF
  Call XpNativeUndo
!endif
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
  StrCmp $RegistryFlushBad "" 0 failed_unstage
!ifdef WITH_NDIS
  ${If} $NdisStarted == "1"
    Call NdisCleanup
  ${Else}
    ; The installed parent stays if saving the new level failed.
    ; A committed placement has already cleared Ndis620Started.
    Call Ndis620Undo
  ${EndIf}
!endif
  Call Wdm120Cleanup
  failed_unstage:
  ; And the KMDF helper's private folder, whatever stopped the run.
  Call KmdfUnstage
  !insertmacro FlushRegistryQuietly ""
FunctionEnd


; These messages are draft wording for the maintainers.
Function MaintenanceFailed
  Push "Setup: could not complete the component change."
  Call AppendSetupLog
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
  ${If} $0 == ""
  ${AndIf} $1 == ""
  ${AndIf} $4 == 2
    ReadRegStr $0 HKLM "${ARP}" "DisplayName"
    StrCmp $0 "" done refuse
  ${EndIf}
  StrCmp $1 "" refuse
  StrCmp $0 '$\"$1\UNINST.EXE$\"' 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayName"
  StrCmp $0 "${KIT_DISPLAY_NAME}" 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayVersion"
  StrCmp $0 "${KIT_VERSION}" current_version
  StrCmp $4 2 0 refuse
  StrCmp $NativeWdm "" refuse
  ; The pre-maintenance DESKTOP kit always used this folder and icon.
  StrCmp $1 "$WINDIR\WINWDM" 0 refuse
  ReadRegStr $0 HKLM "${ARP}" "DisplayIcon"
  StrCmp $0 "$1\UNINST.EXE,0" 0 refuse
  IfFileExists "$1\UNINST.EXE" 0 refuse
  StrCpy $AdoptLegacyKit 1
  Goto owned
  current_version:
  StrCmp $1 "$WINDIR\WINWDM" 0 other_location
  StrCpy $INSTDIR $1
  Call ReadDesktopReceipt
  StrCmpS $R0 "${KIT_VERSION}$\r$\n" 0 check_uninstaller
  StrCmpS $R1 "pending$\r$\n" repair
  check_uninstaller:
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
      StrCpy $WdmCeiling $0
      !insertmacro WdmLevels ReadInstalledLevel
      ReadRegDWORD $0 HKLM "${HOSTKEY}" "NdisMaxLevel"
      !insertmacro NdisLevels ReadInstalledLevel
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
      !insertmacro Ndis620ReadValue DWORD $InstalledWdm600 "${ARP}" "Wdm600Templates" refuse
      ${If} $2 != 2
        ${If} $InstalledWdm600 != 1
        ${AndIf} $InstalledWdm600 != 2
          Goto refuse
        ${EndIf}
      ${EndIf}
      ${If} $InstalledWdm120 == 2
      ${OrIf} $InstalledWdm600 == 1
      ${OrIf} $InstalledWdm600 == 2
        !insertmacro Ndis620ReadValue DWORD $CurrentApproximate "${N51REPORTKEY}" "WdmApproximate" refuse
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
!ifdef WITH_NDIS
  ; The saved level is the level chosen (record 0117). Where an existing
  ; WDMHOST service keeps its own settings on NT 4.0 and Setup writes none,
  ; a placed NDIS 6.20 layer names it, while it is the one the kit's record
  ; names: a record whose layer is gone or was replaced names no level.
  ${If} ${IsWinNT4}
    ReadRegStr $0 HKLM "${ARP}" "HostService"
    ${If} $0 != "1"
      Call Ndis620Owned
      StrCmp $Ndis620State 2 0 +2
        StrCpy $CurrentNdis "6.20"
      ClearErrors
    ${EndIf}
  ${EndIf}
!endif
  StrCpy $Target $CurrentWdm
  StrCpy $NdisLevel $CurrentNdis
!ifdef WITH_NDIS
  ${If} $NativeNdis == "5.0"
  ${OrIf} ${IsWin2000}
    Call FindNdis51ReportAdapter
    StrCmp $2 2 n51_service_done
    StrCmp $2 0 0 n51_service_invalid
    ${If} ${IsWin2000}
    ${AndIf} $Ndis51Service == ""
      StrCpy $Ndis51Service $0
      ReadRegStr $0 HKLM "System\CurrentControlSet\Services\$Ndis51Service\Parameters" "WkNdis51Image"
      StrCmp $0 "" 0 +2
        StrCpy $Ndis51Service ""
    ${EndIf}
    n51_service_done:
  ${EndIf}
  ${If} ${IsWin2000}
    ReadRegDWORD $InstalledNdis HKLM "${ARP}" "Ndis51"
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
  ; Without the NDIS layer, 6.20 is not carried over: adding the layer again
  ; places the NDIS 6.20 layer only when 6.20 is chosen again, and the level
  ; chosen is saved, so that a 6.20 left saved does not stay (record 0117).
  ${If} $InstalledNdis != 1
  ${AndIf} $CurrentNdis == "6.20"
    StrCpy $CurrentNdis ""
    StrCpy $NdisLevel $DefaultNdis
  ${EndIf}
  ${If} $InstalledNdis == 1
  ${AndIf} $NativeNdis == "5.0"
    !insertmacro ReadNdis51Report "${N51REPORTKEY}" "Ndis51ReportVersion"
    StrCmp $2 13 n51_report_invalid
    StrCmp $2 234 n51_report_invalid ; ERROR_MORE_DATA
    ${If} $2 == 0
    ${AndIf} $0 != 0
    ${AndIf} $0 != 1
      Goto n51_report_invalid
    ${EndIf}
    ${If} $2 == 2
    ${AndIf} $Ndis51ReportAdapter != ""
      !insertmacro ReadNdis51Report "$Ndis51ReportAdapter" "WkNdis51ReportVersion"
    ${EndIf}
    StrCmp $2 2 n51_report_done
    StrCmp $2 0 0 refuse
    ${If} $0 == 1
      StrCpy $CurrentNdis "5.1"
      StrCpy $NdisLevel $CurrentNdis
    ${EndIf}
    n51_report_done:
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
!ifdef WITH_NDIS
  n51_report_invalid:
    Push "Invalid Ndis51ReportVersion in the installation record (system=$LevelSystem, machine=$Wdm600Machine)"
    Call AppendSetupLog
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 reporting level value Ndis51ReportVersion under HKEY_LOCAL_MACHINE\${N51REPORTKEY} is not a REG_DWORD of 0 or 1. Delete it or set it to 0 or 1, then run Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
  n51_service_invalid:
    Push "Invalid or unreadable Ndis51Service in the installation record (system=$LevelSystem, machine=$Wdm600Machine)"
    Call AppendSetupLog
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 service value Ndis51Service under HKEY_LOCAL_MACHINE\${ARP} could not be read as a nonempty REG_SZ. Correct the installation record, then run Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
!endif
  refuse:
    Push "Unrecognized or unreadable installation record (system=$LevelSystem, machine=$Wdm600Machine)"
    Call AppendSetupLog
    ; Draft wording.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

Function ConfigureMaintenanceComponents
  ${If} $Maintenance != 1
    ${If} $RemoveNdisRequested == 1
    ${OrIf} $RemoveWpaRequested == 1
      StrCpy $0 "Component removal requires an existing installation"
      Call InvalidLevels
    ${EndIf}
    Return
  ${EndIf}
!ifdef WITH_NDIS
  ${If} $RemoveNdisRequested == 1
    ${If} $NdisOptionRequested == 1
    ${OrIf} $NdisRequested != ""
    ${OrIf} $AddWpaRequested == 1
      StrCpy $0 "/REMOVE-NDIS conflicts with an NDIS or WPA selection"
      Call InvalidLevels
    ${EndIf}
    !insertmacro UnselectSection ${SecNdis}
  ${ElseIf} $InstalledNdis == 1
    !insertmacro SelectSection ${SecNdis}
  ${EndIf}
!else
  StrCmp $RemoveNdisRequested 1 0 +3
    StrCpy $0 "/REMOVE-NDIS requires a kit with the NDIS component"
    Call InvalidLevels
!endif
!ifdef WITH_WPA
  ${If} $RemoveWpaRequested == 1
    StrCmp $AddWpaRequested 1 0 +3
      StrCpy $0 "/REMOVE-WPA conflicts with /WPA"
      Call InvalidLevels
  ${ElseIf} ${SectionIsSelected} ${SecNdis}
    ${If} $InstalledWpa == 1
    ${OrIf} $AddWpaRequested == 1
      !insertmacro SelectSection ${SecWpa}
    ${EndIf}
  ${ElseIf} $AddWpaRequested == 1
    StrCpy $0 "/WPA requires the selected NDIS component"
    Call InvalidLevels
  ${ElseIf} $InstalledWpa == 1
  ${AndIf} $InstalledNdis != 1
    ; A standalone WPA installation may use the system's native NDIS.
    !insertmacro SelectSection ${SecWpa}
  ${EndIf}
!else
  ${If} $RemoveWpaRequested == 1
  ${OrIf} $AddWpaRequested == 1
    StrCpy $0 "WPA maintenance switches require a kit with the WPA component"
    Call InvalidLevels
  ${EndIf}
!endif
!ifdef WITH_WPA
  StrCpy $NdisWasSelected 0
  ${If} ${SectionIsSelected} ${SecNdis}
    StrCpy $NdisWasSelected 1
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

!macro RemoveOwnedFile path
  Delete "${path}"
  IfFileExists "${path}" 0 +2
    Call MaintenanceFailed
!macroend

Function RemoveNdis95Time
  !insertmacro RunNdis95 "release all"
  ClearErrors
  ReadRegDWORD $0 HKLM "${ARP}" "Ndis95Time"
  ${IfNot} ${Errors}
  ${AndIf} $0 == 1
    !insertmacro RemoveOwnedFile "$SYSDIR\RDCN95.SYS"
    !insertmacro DeleteKitValue "${ARP}" "Ndis95Time" failed
  ${EndIf}
  Return
  failed:
    Call MaintenanceFailed
FunctionEnd

Function RemoveInstalledNdis
  ; Keep the component's ownership record if the report could not be removed.
  ${If} $NativeNdis == "5.0"
    !insertmacro ClearNdis51Report failed
  ${EndIf}
  ; A 6.20 level the kit saved is reset, and then the NDIS 6.20 layer goes
  ; with the component, so that a failure leaves no 6.20 saved without its
  ; layer (design record 0117).
  Call Ndis620ResetLevel
  IfErrors failed
  Call Ndis620Remove
  IfErrors failed
  ${If} ${IsWinNT4}
    !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKNDIS.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS3.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS31.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\OEMSETUP.INF"
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    !insertmacro RemoveOwnedFile "$INSTDIR\WKNDIS.SYS"
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS95.SYS"
    Call RemoveNdis95Time
    !insertmacro RemoveOwnedFile "$INSTDIR\NDIS\WKNDIS95.INF"
  ${ElseIf} ${IsWin2000}
    !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKN51.SYS"
    !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKN51U.SYS"
    ReadRegDWORD $R9 HKLM "${ARP}" "Ndis51K"
    ${If} $R9 == 1
      !insertmacro RemoveOwnedFile "$SYSDIR\drivers\WKN51K.SYS"
    ${EndIf}
    !insertmacro DeleteKitValue "${ARP}" "Ndis51K" failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis51Service" failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis51" failed
  ${Else}
    ; Reuse the rollback for exactly the VxD files the kit owns.
    StrCpy $Ndis51VxdWritten 1
    Call NdisCleanup
    StrCmp $Ndis51VxdWritten "" +2
      Call MaintenanceFailed
  ${EndIf}
  RMDir "$INSTDIR\NDIS"
  Return
  failed:
    SetErrors
    Call MaintenanceFailed
FunctionEnd
!endif

!macro RefuseNdis9xMarker name
  StrCpy $Ndis9xRefusal "Net instance $3 has the value ${name}, or it could not be read"
  System::Call 'advapi32::RegQueryValueExA(i r4, t "${name}", i 0, i 0, i 0, i 0) i .r0'
  StrCmp $0 2 0 close_adapter
!macroend

!macro RefuseNdis6Binding prefix name
  StrCpy $Ndis9xRefusal "the value ${name} of Net instance $3 could not be read"
  System::Call 'advapi32::RegQueryValueExA(i r4, t "${name}", i 0, i 0, t .r7, *i ${NSIS_MAX_STRLEN}) i .r0'
  ${If} $0 != 2
  ${AndIf} $0 != 234
    StrCmp $0 0 0 close_adapter
    ; A hand-written DeviceVxDs list can put the driver after NDIS.VXD.
    ${${prefix}WordFind} "$7" "," "-1" $7
    StrCpy $0 $7 1
    ${While} $0 == " "
      StrCpy $7 $7 "" 1
      StrCpy $0 $7 1
    ${EndWhile}
    StrCpy $0 $7 1 -1
    ${While} $0 == " "
      StrCpy $7 $7 -1
      StrCpy $0 $7 1 -1
    ${EndWhile}
    ${${prefix}GetFileName} "$7" $7
    StrCpy $Ndis9xRefusal "the value ${name} of Net instance $3 names the route B stub $7"
    ; HOSTCTL writes the private leaf to both bindings. Match the template
    ; name too, for a Net instance configured by hand. Both schemes (record 0148).
    StrCmp $7 "WK6R$3.SYS" close_adapter
    StrCmp $7 "WKN6R.SYS" close_adapter
    StrCmp $7 "WK51$3.SYS" close_adapter
    StrCmp $7 "WKN51R.SYS" close_adapter
  ${EndIf}
!macroend

; A Device Manager removal leaves a pending value under Ndis6Pending (or, for
; the NDIS 5 scheme of record 0148, Ndis51Pending), which
; HOSTCTL ndis6 settle-removed clears at the next start (RunServicesOnce,
; record 0135). A finisher that failed then is not scheduled again, so the
; uninstaller runs the same command once for each value, before it takes
; the transaction mutex the command takes too. The command keeps a value
; whose adapter or files are still in use, and the scan below refuses it.
Function un.SettleNdisPendingKey
  Pop $6
  IfFileExists "$SYSDIR\WKN51\HOSTCTL.EXE" 0 settle_done
  StrCpy $2 0
  StrCpy $5 0
  settle_next:
    IntCmp $5 64 settle_done 0 settle_done
    IntOp $5 $5 + 1
    ClearErrors
    EnumRegValue $3 HKLM $6 $2
    IfErrors settle_done
    StrCmp $3 "" settle_done
    StrLen $0 $3
    StrCmp $0 4 settle_run
    StrCpy $0 "not run, not a Net number"
    Goto settle_skip
    settle_run:
    StrCpy $0 "not run"
    ClearErrors
    ExecWait '"$SYSDIR\WKN51\HOSTCTL.EXE" ndis6 settle-removed $3' $0
    IfErrors settle_skip
    ; Settled: the value is gone and the next one moved to this index.
    StrCmp $0 0 settle_next
    settle_skip:
      Push "HOSTCTL ndis6 settle-removed $3 kept its pending removal (exit $0)"
      Call un.AppendSetupLog
      IntOp $2 $2 + 1
      Goto settle_next
  settle_done:
FunctionEnd

Function un.SettleNdis6Pending
  Push "Software\WINWDM\Ndis6Pending"
  Call un.SettleNdisPendingKey
  Push "Software\WINWDM\Ndis51Pending"
  Call un.SettleNdisPendingKey
FunctionEnd

; HOSTCTL serializes 9x adoption and release with this mutex. Hold it
; through removal, including the WDM supplement and WPA steps.
!macro CheckNdis9xRemoval prefix
Function ${prefix}CheckNdis9xRemoval
  StrCmp $Ndis9xRemovalMutex "" 0 done
!if "${prefix}" == "un."
  Call un.SettleNdis6Pending
!endif
  StrCpy $3 ""
  StrCpy $Ndis9xRefusal "the NDIS transaction mutex could not be created"
  System::Call 'kernel32::CreateMutexA(i 0, i 0, t "WINWDM-NDIS51-Transaction") i .r6'
  StrCmp $6 0 blocked
  StrCpy $Ndis9xRefusal "another HOSTCTL adoption or release held the NDIS transaction mutex for 60 seconds, or the wait for it failed"
  System::Call 'kernel32::WaitForSingleObject(i r6, i 60000) i .r7'
  StrCmp $7 0 locked
  StrCmp $7 128 locked blocked
  locked:
  StrCpy $Ndis9xRemovalMutex $6
  StrCpy $Ndis9xRefusal "HKLM\Software\WINWDM\Ndis6Pending could not be read, or holds a subkey"
  ; A Device Manager removal can retire its class key before restart.
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "Software\WINWDM\Ndis6Pending", i 0, i 1, *i .r1) i .r0'
  StrCmp $0 2 pending51
  StrCmp $0 0 0 blocked
  System::Call 'advapi32::RegQueryInfoKeyA(i r1, i 0, i 0, i 0, *i .r2, i 0, i 0, *i .r4, i 0, i 0, i 0, i 0) i .r0'
  System::Call 'advapi32::RegCloseKey(i r1)'
  StrCmp $0 0 0 blocked
  StrCmp $2 0 0 blocked
  StrCmp $4 0 0 pending
  pending51:
  ; The NDIS 5 scheme's pending removals (record 0148).
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "Software\WINWDM\Ndis51Pending", i 0, i 1, *i .r1) i .r0'
  StrCmp $0 2 net_class
  StrCmp $0 0 0 blocked
  System::Call 'advapi32::RegQueryInfoKeyA(i r1, i 0, i 0, i 0, *i .r2, i 0, i 0, *i .r4, i 0, i 0, i 0, i 0) i .r0'
  System::Call 'advapi32::RegCloseKey(i r1)'
  StrCmp $0 0 0 blocked
  StrCmp $2 0 0 blocked
  StrCmp $4 0 0 pending_ndis51
  net_class:
  StrCpy $Ndis9xRefusal "the Net class key could not be read"
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${NETCLASS}", i 0, i 0x20019, *i .r1) i .r0'
  StrCmp $0 2 done
  StrCmp $0 0 0 blocked
  StrCpy $2 0
  next_adapter:
    StrCpy $3 ""
    StrCpy $Ndis9xRefusal "a Net class instance could not be read"
    System::Call 'advapi32::RegEnumKeyA(i r1, i r2, t .r3, i ${NSIS_MAX_STRLEN}) i .r0'
    StrCmp $0 259 close_done
    StrCmp $0 0 0 close_blocked
    System::Call 'advapi32::RegOpenKeyExA(i r1, t r3, i 0, i 1, *i .r4) i .r0'
    StrCmp $0 0 0 close_blocked
    ; Any present marker blocks, even when its type or contents are invalid.
    !insertmacro RefuseNdis9xMarker "WkNdis51Image"
    !insertmacro RefuseNdis9xMarker "WkNdis51Companion"
    !insertmacro RefuseNdis9xMarker "WkNdis51Cleanup"
    !insertmacro RefuseNdis9xMarker "WkNdis51Intent"
    !insertmacro RefuseNdis9xMarker "WkNdis51OriginalDriver"
    !insertmacro RefuseNdis9xMarker "WkNdis51OriginalVxDs"
    !insertmacro RefuseNdis9xMarker "WkNdis6Image"
    !insertmacro RefuseNdis9xMarker "WkNdis6Companion"
    !insertmacro RefuseNdis9xMarker "WkNdis6Cleanup"
    !insertmacro RefuseNdis9xMarker "WkNdis6Intent"
    !insertmacro RefuseNdis9xMarker "WkNdis6OriginalDriver"
    !insertmacro RefuseNdis9xMarker "WkNdis6OriginalVxDs"
    !insertmacro RefuseNdis6Binding "${prefix}" "NTMPDriver"
    !insertmacro RefuseNdis6Binding "${prefix}" "DeviceVxDs"
    System::Call 'advapi32::RegCloseKey(i r4)'
    IntOp $2 $2 + 1
    Goto next_adapter
  close_adapter:
    System::Call 'advapi32::RegCloseKey(i r4)'
    Goto close_blocked
  close_done:
    System::Call 'advapi32::RegCloseKey(i r1)'
    Goto done
  pending:
    ; The key is closed; name the first value that stayed.
    EnumRegValue $3 HKLM "Software\WINWDM\Ndis6Pending" 0
    StrCpy $Ndis9xRefusal "Net instance $3 has a pending removal under HKLM\Software\WINWDM\Ndis6Pending"
    Goto blocked
  pending_ndis51:
    EnumRegValue $3 HKLM "Software\WINWDM\Ndis51Pending" 0
    StrCpy $Ndis9xRefusal "Net instance $3 has a pending removal under HKLM\Software\WINWDM\Ndis51Pending"
    Goto blocked
  close_blocked:
    System::Call 'advapi32::RegCloseKey(i r1)'
  blocked:
    StrCmp $3 "" 0 +2
      StrCpy $3 "(unknown)"
    Push "Setup could not confirm that NDIS removal is safe: $Ndis9xRefusal"
    Call ${prefix}AppendSetupLog
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "Setup could not confirm that NDIS removal is safe: $Ndis9xRefusal. If Net instance $3 is adopted, disable the adapter and restart Windows. Run HOSTCTL ndis51 release or HOSTCTL ndis6 release, or remove the adapter in Device Manager. A pending removal finishes when Windows restarts; if it stays, run HOSTCTL ndis6 settle-removed $3 from SYSTEM\WKN51 in the Windows folder. Then try again." /SD IDOK
    SetErrorLevel 2
    Abort
  done:
FunctionEnd
!macroend
!insertmacro CheckNdis9xRemoval ""
!insertmacro CheckNdis9xRemoval "un."

Function CheckXpKmdfMaintenance
  ${If} $Maintenance == 1
  ${AndIf} $KmdfOwnRecord != ""
  ${AndIf} $KmdfRequested != "none"
  ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
    !insertmacro GuardXpKmdfRemoval ""
  ${EndIf}
FunctionEnd

Function RemoveDeselectedComponents
  SetOutPath "$INSTDIR"
  ${If} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    ${If} $InstalledWdm120 == 1
    ${OrIf} $InstalledWdm120 == 2
    ${OrIf} $InstalledWdm120 == 3
      ${IfNot} ${SectionIsSelected} ${SecWdm120}
      ${OrIf} $InstalledWdm120 == 3
        Call CheckNdis9xRemoval
      ${EndIf}
    ${EndIf}
  ${EndIf}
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
  ; The 98-family own KMDF needs the supplement at WDM 6.00: when either
  ; leaves it goes after every removal refusal above (so a refused
  ; maintenance changes nothing) and before any supplement or level change
  ; below; a failed removal stops maintenance (record 0146, section 4).
  ReadRegStr $Kmdf98Record HKLM "${ARP}" "Kmdf98Setup"
  ${If} $Kmdf98Record != ""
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
        System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${N51REPORTKEY}", i 0, i 2, *i .r3) i .r2'
        ${If} $2 == 0
          System::Call 'advapi32::RegDeleteValueA(i r3, t "WdmApproximate") i .r2'
          System::Call 'advapi32::RegCloseKey(i r3)'
        ${EndIf}
        ${If} $2 != 0
        ${AndIf} $2 != 2
          ; .onInstFailed gives back the mark on Abort.
          Call MaintenanceFailed
        ${EndIf}
        DeleteRegKey /ifempty HKLM "${N51REPORTKEY}"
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
  ; Last, so that a refused NDIS change leaves the framework in place.
  ; Unticked on the components page, or /REMOVE-KMDF (which unticks it).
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
  StrCmp $KmdfResult "${KMDF_RESTART}" +2
    Call MaintenanceFailed
  MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
  SetErrorLevel 2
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
!ifdef WITH_NDIS
      ${If} ${SectionIsSelected} ${SecNdis}
        DetailPrint "Kept the NDIS reporting settings of the existing WDMHOST service."
      ${EndIf}
!endif
      Return
    ${EndIf}
  ${EndIf}
  ClearErrors
!ifdef WITH_NDIS
  ${If} $RepairInstall != ""
    StrCmp $NdisExplicit 1 save_ndis
    Return
  ${EndIf}
!endif
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${If} $Approximate != $CurrentApproximate
      ${If} $Approximate == 1
      ${OrIf} $Approximate == 2
        StrCpy $Wdm95ApproxChanged 1
        WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "WdmApproximate" "$Approximate"
        IfErrors failed
        WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Approximate
        IfErrors failed
      ${ElseIf} $Wdm95ApproxRecord == 1
      ${OrIf} $Wdm95ApproxRecord == 2
        StrCpy $Wdm95ApproxChanged 1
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
        StrCpy $R0 "W=$Target"
        Call AppendDesktopReceipt
        IfErrors failed
        StrCpy $Wdm95MaxChanged 1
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
      !insertmacro Ndis620ReadValue DWORD $R8 "${HOSTKEY}" "WdmMaxLevel" failed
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
!ifdef WITH_NDIS
  save_ndis:
  ; NDIS 6.20 is written again even when it reads as current, so that a
  ; layer this run placed has its level saved, and a failed save takes the
  ; placement back (record 0117).
  ${IfNot} ${SectionIsSelected} ${SecNdis}
    Goto done
  ${EndIf}
  ${If} $NdisLevel == $CurrentNdis
  ${AndIf} $NdisValue != 0x614
    Goto done
  ${EndIf}
  ${If} $InstalledNdis != 1
  ${AndIf} $NativeAddonInstalled != 1
    Goto done
  ${EndIf}
  ClearErrors
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ; The kit's record of the entry first and the level itself last, so
    ; that a failed write leaves the level as it was, in step with the NDIS
    ; 6.20 layer, which a failed save takes back (record 0117).
    ; The record holds the text written. While the entry changes it holds
    ; the entry as it is, only while the record owns it, and the new text,
    ; joined by "|", so that a run stopped part way owns the entry it leaves
    ; and the record never names more than those two; the new text alone
    ; once the entry is written. A failed write of the entry puts back the
    ; record as it was.
    ClearErrors
    ReadRegStr $1 HKLM "${ARP}" "NdisMaxLevelWritten"
    IfErrors 0 +2
      StrCpy $1 ""
    Push $2
    Push $3
    Push $4
    Push $5
    ClearErrors
    ReadINIStr $2 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
    !insertmacro NdisLevelOwns $1 $2 $3 $4 $5
    ${If} $RepairInstall != ""
    ${AndIf} $3 != 1
    ${AndIf} $2 != ""
      Pop $5
      Pop $4
      Pop $3
      Pop $2
      Goto ndis95_kept
    ${EndIf}
    ; An entry of the text chosen that the record does not own was there
    ; before Setup (a first installation keeps one, unowned): it stays so,
    ; nothing written.
    ${If} $3 != 1
    ${AndIf} $2 S== $NdisLevel
      Pop $5
      Pop $4
      Pop $3
      Pop $2
      Goto ndis95_kept
    ${EndIf}
    ${If} $3 == 1
    ${AndIf} $2 S!= $NdisLevel
      StrCpy $2 "$2|$NdisLevel"
    ${Else}
      StrCpy $2 $NdisLevel
    ${EndIf}
    ClearErrors
    WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$2"
    Pop $5
    Pop $4
    Pop $3
    Pop $2
    IfErrors failed
    ; The record on the disk before the entry; a record that cannot be
    ; flushed is put back as it was, the entry unwritten. The error flag
    ; is read once for each step (reading it clears it).
    !insertmacro Ndis620FlushRecord
    IfErrors ndis95_back
    ; Use the same transition marker in the receipt and the key.
    ReadRegStr $R0 HKLM "${ARP}" "NdisMaxLevelWritten"
    IfErrors ndis95_back
    StrCpy $R0 "N=$R0"
    Call AppendDesktopReceipt
    IfErrors ndis95_back
    WriteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel" "$NdisLevel"
    IfErrors 0 ndis95_written
    ndis95_back:
      ${If} $1 == ""
        DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"
      ${Else}
        WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$1"
      ${EndIf}
      ; The receipt follows the record put back.
      ${If} ${FileExists} "$INSTDIR\${DESKTOP_RECEIPT}"
        StrCpy $R0 "N=$1"
        Call AppendDesktopReceipt
      ${EndIf}
      Goto failed
    ndis95_written:
    ; The entry is written: a record left naming both texts still owns it,
    ; so a failure here keeps the save rather than taking back the layer.
    WriteRegStr HKLM "${ARP}" "NdisMaxLevelWritten" "$NdisLevel"
    StrCpy $R0 "N=$NdisLevel"
    Call AppendDesktopReceipt
    ndis95_kept:
    ClearErrors
  ${ElseIf} ${IsWinNT4}
    ${If} $RepairInstall != ""
      !insertmacro Ndis620ReadValue DWORD $R7 "${HOSTKEY}" "NdisMaxLevel" failed
      ${If} $2 != 0
      ${AndIf} $2 != 2
        Goto failed
      ${EndIf}
    ${EndIf}
    WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $NdisValue
    IfErrors failed
    ${If} $RepairInstall != ""
      !insertmacro FlushSetupKey "${HOSTKEY}" ndis_cap_back
    ${EndIf}
  ${EndIf}
  Goto done
  ndis_cap_back:
    ClearErrors
    ${If} $R7 == ""
      DeleteRegValue HKLM "${HOSTKEY}" "NdisMaxLevel"
    ${Else}
      WriteRegDWORD HKLM "${HOSTKEY}" "NdisMaxLevel" $R7
    ${EndIf}
    IfErrors ndis_cap_keep
    !insertmacro FlushSetupKey "${HOSTKEY}" ndis_cap_keep
    Goto failed
  ndis_cap_keep:
    ; Keep a newly placed layer if its level could still be saved.
    StrCpy $Ndis620Started ""
    StrCpy $NdisStarted ""
    Goto failed
  done:
!endif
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
!ifdef WITH_NDIS
  ; NDIS on these hosts is covered by their separate package routes.
  ${If} $Wdm600Machine != ""
    SectionSetText ${SecNdis} ""
    SectionSetFlags ${SecNdis} 0
    ${If} $NdisOptionRequested != ""
    ${OrIf} $NdisRequested != ""
      StrCpy $0 "NDIS switches require a separate package on this host"
      Call InvalidLevels
    ${EndIf}
    Return
  ${EndIf}
  ${If} $NdisAdoptRequested != ""
  ${AndIf} $LevelSystem != "WIN2000"
    StrCpy $0 "/NDIS51 requires Windows 2000"
    Call InvalidLevels
  ${EndIf}
  Call ValidateNdisTarget
  IfErrors 0 +3
    StrCpy $0 "/NDIS51 service name contains a quote"
    Call InvalidLevels
  ; Draft wording for the maintainers. Windows 98 Second Edition and Me keep the
  ; section's own title "NDIS layer (optional)": the component also carries the
  ; NDIS 6.20 route B template. Windows 2000 has a separate NDIS 6.20 component.
  ${If} $NativeNdis == "5.0"
  ${AndIf} $LevelSystem == "WIN2000"
    SectionSetText ${SecNdis} "NDIS 5.1 layer (optional)"
  ${EndIf}
  ${If} $LevelSystem == "WIN98"
    StrCpy $0 $NdisStates 1
    ${If} $0 == "G"
      SectionSetText ${SecNdis} ""
      SectionSetFlags ${SecNdis} 0
      StrCmp $NdisOptionRequested "" +3
        StrCpy $0 "The Windows 98 First Edition NDIS supplement is unavailable"
        Call InvalidLevels
    ${Else}
      ; Draft wording for the maintainers.
      SectionSetText ${SecNdis} "NDIS 5.0 layer (optional)"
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
    StrCpy $0 "/NDISLEVEL requires /NDIS or an installed NDIS component"
    Call InvalidLevels
  ${EndIf}
!else
  ${If} $NdisOptionRequested != ""
    StrCpy $0 "/NDIS or /NDIS51 requires a kit with the NDIS component"
    Call InvalidLevels
  ${EndIf}
  ${If} $NdisRequested != ""
    StrCpy $0 "/NDISLEVEL requires a kit with the NDIS component"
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
  ; NDIS 6.20 on Windows 95 (design record 0117): Windows 7 network drivers
  ; import kernel names of WDM 1.20 and 6.00 (Windows 7's Intel E1G60I32.SYS
  ; imports ZwOpenFile), which Windows 95 serves only with an approximate
  ; WDM level. With the NDIS layer and 6.20 chosen, a WDM level below 1.20
  ; is raised to WDM 6.00 (approximate); 1.20 or 6.00 chosen stands. The
  ; level resolved decides, not the /WDM120 opt-in.
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${If} ${SectionIsSelected} ${SecNdis}
    ${AndIf} $NdisValue == 0x614
    ${AndIf} $WdmValue != ""
    ${AndIf} $WdmValue < 0x120
      StrCpy $Target "6.00"
      StrCpy $Approximate 2
      StrCpy $WdmValue 0x600
    ${EndIf}
  ${EndIf}
!endif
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
!ifdef WITH_WPA
  StrCpy $NdisWasSelected 0
  ${If} ${SectionIsSelected} ${SecNdis}
    StrCpy $NdisWasSelected 1
  ${EndIf}
!endif
FunctionEnd

; The interactive Setup's first window (design record 0031): on a first
; installation it opens with every optional component this system offers
; ticked and each reported level at its highest offered choice, the
; combination the all-options readings install with their switches. A silent
; Setup, maintenance, a repair and a command line with any level, component
; or KMDF switch keep the earlier defaults, so unattended Setup installs as
; before. A component Setup hides or refuses here stays off, and the user can
; untick any box or lower any level.
; After XpChildSwitches, which moves the XP family's /WPA and /NDISLEVEL to
; the child's variables.
Function NoteFullDefaults
  StrCpy $FullDefaults 0
  ${IfNot} ${Silent}
  ${AndIf} $WdmRequested == ""
  ${AndIf} $NdisRequested == ""
  ${AndIf} $NdisOptionRequested == ""
  ${AndIf} $NdisAdoptRequested == ""
  ${AndIf} $AddWpaRequested == ""
  ${AndIf} $RemoveNdisRequested == ""
  ${AndIf} $RemoveWpaRequested == ""
  ${AndIf} $Approximate == ""
  ${AndIf} $XpChildWpa == ""
  ${AndIf} $XpChildNdis == ""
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
; The highest offered NDIS choice in $3.
!macro FullNdisLevel kind index version number label
  StrCpy $0 $NdisStates 1 ${index}
  ${If} $0 == "O"
    StrCpy $3 "${version}"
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
  StrCpy $FullDefaults 2
  ; NT 4.0 with a WDMHOST registration this kit did not make: Windows 7
  ; levels are refused for it (PreflightWindows7), so the defaults stop
  ; below them.
  StrCpy $6 0
  ${If} ${IsWinNT4}
    StrCpy $0 5
    System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${HOSTKEY}", i 0, i 1, *p .r1) i .r0'
    ${If} $0 == 0
      System::Call 'advapi32::RegCloseKey(p r1)'
    ${EndIf}
    ${If} $0 != 2
      StrCpy $6 1
    ${EndIf}
  ${EndIf}
  ; WDM. 64-bit systems keep their default: 64-bit Vista refuses WDM 6.00,
  ; and the all-options readings of XP and Server 2003 x64 keep it.
  ${If} $Wdm600Machine != "amd64"
    StrCpy $1 ""
    StrCpy $2 ""
    !insertmacro WdmLevels FullWdmLevel
    ${If} $6 == 1
    ${AndIf} $1 == "6.00"
      StrCpy $1 "1.20"
      StrCpy $2 $WdmStates 1 3
    ${EndIf}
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
      ${ElseIf} $NativeWdm == ""
      ${AndIf} $2 == "A"
        StrCpy $Approximate 1
      ${EndIf}
      Call ValidateNativeWdmChoice
      ${If} $0 != ""
        StrCpy $Target $4
        StrCpy $Approximate $5
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ; KMDF. On 98 SE and Me the own route is offered but left unticked by
  ; default (record 0146, section 3); here it is ticked, as /KMDF=own does.
  ; Elsewhere KmdfConfigure has already ticked the route it offers, and a
  ; system that refuses the own route shows no KMDF component.
  ${If} $KmdfAvail == 1
  ${AndIf} $KmdfOwnArch == "x86-98"
  ${AndIf} $KmdfInstalled == ""
    !insertmacro SelectSection ${SecKmdf}
    StrCpy $KmdfRequested "own"
    Call KmdfUpdateLevel600
  ${EndIf}
!ifdef WITH_NDIS
  ; The NDIS layer where its component is shown, at the highest offered level.
  SectionGetText ${SecNdis} $0
  ${If} $0 != ""
    StrCpy $3 ""
    !insertmacro NdisLevels FullNdisLevel
    ${If} $6 == 1
    ${AndIf} $3 == "6.20"
      StrCpy $3 "5.1"
    ${EndIf}
    ${If} $3 != ""
      !insertmacro SelectSection ${SecNdis}
      StrCpy $NdisLevel $3
    ${EndIf}
  ${EndIf}
!endif
!ifdef WITH_WPA
  ; WPA where the levels page enables its box. On XP and Server 2003 the
  ; box runs the Wi-Fi and NDIS 6.20 Setup, and NDIS 6.20 is ticked on its
  ; page where Setup can supply the framework it needs.
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    StrCpy $XpChildWpa 1
    ${If} $Wdm600Machine == "amd64"
      ${If} $KmdfInstalled == ""
      ${OrIf} $KmdfInstalled == "own"
        ${If} $KmdfOwnArch == "amd64"
        ${OrIf} $KmdfOwnRecord == "installed"
          StrCpy $XpChildNdis 1
        ${EndIf}
      ${EndIf}
!ifdef XP_NATIVE_KMDF
    ${ElseIf} $KmdfInstalled == ""
      ; Only where the native pair's read-only preflight passes, so that
      ; accepting the default never meets its refusal.
      ClearErrors
      Call XpNativeCheck
      ${IfNot} ${Errors}
        StrCpy $XpChildNdis 1
      ${EndIf}
      ClearErrors
!endif
    ${EndIf}
  ${ElseIf} $LevelSystem != "WINVISTA"
    Call RefreshNdisAvailability
    Call RefreshWpaAvailability
    ${If} $WpaEnabled == 1
      !insertmacro SelectSection ${SecWpa}
    ${EndIf}
  ${EndIf}
!endif
  full_done:
FunctionEnd

Function PlanNativeAddon
  StrCpy $NativeAddon 0
  ${If} ${SectionIsSelected} ${SecWdm120}
  ${OrIf} ${SectionIsSelected} ${SecKmdf}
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

!ifdef WITH_NDIS
!macro ReadNdis51Placed value placed
  StrCpy ${placed} ""
  !insertmacro ReadNdis51Report "${ARP}" "${value}"
  ${If} $2 != 2
    ${If} $2 != 0
    ${OrIf} $0 != 1
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "The installation record value ${value} under HKEY_LOCAL_MACHINE\${ARP} could not be read as REG_DWORD 1. The kit and its record were kept." /SD IDOK
      SetErrorLevel 2
      Abort
    ${EndIf}
    StrCpy ${placed} 1
  ${EndIf}
!macroend

!macro RemoveNdis51Stub name failure
  StrCpy $0 "$SYSDIR\drivers\${name}"
  ClearErrors
  Delete /REBOOTOK "$0"
  System::Call 'kernel32::GetFileAttributesA(t r0) i .r1 ?e'
  Pop $2
  ${If} $1 == -1
    StrCmp $2 2 0 ${failure}
  ${Else}
    IntOp $2 $1 & 0x10 ; FILE_ATTRIBUTE_DIRECTORY
    StrCmp $2 0 0 ${failure}
    ; NSIS sets its reboot flag even if its queue operation fails.
    ; Require a successful NT queue request for each file still present.
    System::Call 'kernel32::MoveFileExA(t r0, p 0, i 4) i .r1'
    StrCmp $1 0 ${failure}
    SetRebootFlag true
  ${EndIf}
!macroend
!endif

; The WPA uninstaller, run silent, appends "WPA supplicant removal refused:
; REASON" to the setup log. $5 is where the log ended before it ran; $6
; returns the last such reason written since, or a pointer to the log.
Function un.WpaRefusalReason
  ; Draft wording for the maintainers.
  StrCpy $6 "See WINWDM-SETUP.LOG in the temporary folder."
  ClearErrors
  FileOpen $4 "$TEMP\WINWDM-SETUP.LOG" r
  IfErrors reason_done
  ClearErrors
  FileSeek $4 $5 SET
  IfErrors reason_close
  reason_next:
    ClearErrors
    FileRead $4 $7
    IfErrors reason_close
    StrCpy $8 $7 32
    StrCmp $8 "WPA supplicant removal refused: " 0 reason_next
    StrCpy $6 $7 "" 32
    reason_trim:
      StrCpy $8 $6 1 -1
      StrCmp $8 "$\r" +2
      StrCmp $8 "$\n" 0 reason_next
      StrCpy $6 $6 -1
      Goto reason_trim
  reason_close:
    FileClose $4
  reason_done:
FunctionEnd

!ifdef WITH_NDIS
Function un.Ndis95ReleaseLogged
  !insertmacro Ndis95Logged "release all"
FunctionEnd
!endif

Section "Uninstall"
  ${If} $LevelSystem == "WIN98"
  ${OrIf} $LevelSystem == "WIN98SE"
  ${OrIf} $LevelSystem == "WINME"
    Call un.CheckNdis9xRemoval
  ${EndIf}
!ifdef WITH_NDIS
  ${If} ${IsNT}
    !insertmacro ReadNdis51Placed "Ndis51" $Ndis51Installed
    !insertmacro ReadNdis51Placed "Ndis51K" $Ndis51KPlaced
  ${EndIf}
  ${If} ${AtLeastWin2000}
    ${If} $Wdm600Machine != ""
    ${AndIfNot} ${IsWin2000}
      Call un.Ndis51CheckState
      StrCmp $2 0 ndis51_uninstall_done
    ${EndIf}
    ; Keep the removal mutex until the uninstaller exits.
    ; Everything NDIS 5.1 decides comes before the first component is
    ; removed or any file deleted, so that a refusal keeps the whole kit
    ; (record 0044, sections 3.4 and 3.8); no adoption can begin meanwhile.
    System::Call 'kernel32::CreateMutexA(i 0, i 0, t "Global\WINWDM-NDIS51-Removal") i .r9'
    StrCpy $Ndis51RemovalMutex $9
    StrCmp $Ndis51RemovalMutex 0 ndis51_mutex_failed
    ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"
    ReadRegStr $3 HKLM "${ARP}" "Ndis51Pending"
    ${If} $0 != ""
      StrCpy $6 $0
    ${ElseIf} $3 != ""
      StrCpy $6 $3
    ${Else}
      StrCpy $6 "(all services)"
    ${EndIf}
    ${IfNot} ${FileExists} "$INSTDIR\HOST\HOSTCTL.EXE"
      Call un.Ndis51CheckState
      StrCmp $2 0 ndis51_uninstall_done
      MessageBox MB_OK|MB_ICONSTOP "The kit was kept because HOSTCTL.EXE is missing and Setup could not confirm that the NDIS 5.1 recovery and ownership records are absent. Restore HOSTCTL.EXE from this kit, then run the uninstaller again." /SD IDOK
      SetErrorLevel 2
      Abort
    ${EndIf}
    ${If} ${IsWin2000}
    ${If} $Ndis51Installed == 1
    ${OrIf} $Ndis51KPlaced == 1
      ; A miniport the kit releases is loaded by Windows 2000 itself from
      ; the next start: one whose saved original imports a name the system
      ; does not export (an XP miniport's NdisGetVersion on 2000 RTM) stops
      ; Windows (STOP c0000263) when the system loads it. HOSTCTL ndis51
      ; native reads each adopted miniport's saved original against the
      ; system's own modules, for each service the system would load (Start
      ; below 3, or a device instance, present or not, naming the service),
      ; and writes the drivers it names to the note; any exit but 0, or
      ; HOSTCTL failing to start, keeps the whole kit (exit 2). transact
      ; uninstall checks again under the transaction lock before it releases
      ; anything (exits 8 and 9).
      StrCpy $1 ""
      StrCpy $2 ""
      ClearErrors
      GetTempFileName $4 "$TEMP"
      IfErrors ndis51_native_unread
      ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 native "$4"' $1
      IfErrors ndis51_native_keep
      StrCmp $1 0 ndis51_native_done
      ndis51_native_keep:
        StrCpy $2 ""
        ClearErrors
        FileOpen $3 "$4" r
        IfErrors ndis51_native_read
          FileRead $3 $2
          FileClose $3
        ndis51_native_read:
        Delete "$4"
        ; Draft wording for the maintainers.
        StrCmp $1 1 0 ndis51_native_unread
          MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 miniport $2 cannot load on this Windows without the kit: released, it would stop Windows at the next start (STOP c0000263). The kit was kept. Remove that device first (for a driver that starts with Windows, set its service to start on demand), then remove the kit again." /SD IDOK
          Goto ndis51_native_stop
        ndis51_native_unread:
          MessageBox MB_OK|MB_ICONSTOP "Whether each adopted NDIS 5.1 miniport can load on this Windows without the kit could not be read, so the kit was kept. $2" /SD IDOK
        ndis51_native_stop:
        SetErrorLevel 2
        Abort
      ndis51_native_done:
      Delete "$4"
    ${EndIf}
    ${EndIf}
    !insertmacro Ndis51Log "$6" "transact uninstall" "starting"
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact uninstall' $1
    !insertmacro Ndis51Result "$6" "transact uninstall" $1
    StrCmp $1 0 ndis51_uninstall_done
    StrCmp $1 6 ndis51_busy
    StrCmp $1 4 ndis51_recovery
    StrCmp $1 7 ndis51_scan_keep
    StrCmp $1 8 ndis51_native_late
    StrCmp $1 9 ndis51_native_late_unread
    Goto ndis51_keep
    ndis51_mutex_failed:
      StrCpy $6 "(all services)"
      Goto ndis51_keep
    ndis51_busy:
      MessageBox MB_OK|MB_ICONSTOP "Another NDIS 5.1 adoption or release is in progress, so the kit was kept. Remove the kit again when it has finished." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis51_recovery:
      StrCpy $5 $6
      ${If} $6 == "(all services)"
        StrCpy $5 "the NDIS 5.1 miniport"
      ${EndIf}
      MessageBox MB_OK|MB_ICONEXCLAMATION "The uninstaller could not finish the NDIS 5.1 change for $5. The kit was kept. Run HOSTCTL ndis51 transact recover. If that still reports that the change could not be completed, leave the adapter disabled until the service is repaired (see the NDIS notes), then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis51_scan_keep:
      MessageBox MB_OK|MB_ICONSTOP "A miniport is still adopted through the NDIS 5.1 loader stubs, or the services could not be read, so the kit and its stubs were kept. Release each adopted miniport with HOSTCTL ndis51 release SERVICE, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis51_native_late:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "An adopted NDIS 5.1 miniport cannot load on this Windows without the kit: released, it would stop Windows at the next start (STOP c0000263). The kit was kept. Run HOST\HOSTCTL.EXE ndis51 native for its name, remove that device first (for a driver that starts with Windows, set its service to start on demand), then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis51_native_late_unread:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "Whether each adopted NDIS 5.1 miniport can load on this Windows without the kit could not be read, so the kit was kept. Run HOST\HOSTCTL.EXE ndis51 native for the reason, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis51_keep:
      StrCpy $5 ""
      ${If} $6 != "(all services)"
        StrCpy $5 " $6"
      ${EndIf}
      MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 miniport$5 could not be released, so the kit and its loader stubs were kept. Release it by hand, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis51_uninstall_done:
  ${EndIf}
!endif
!ifdef WITH_WPA
  ${If} $LevelSystem == "WINXP"
  ${OrIf} $LevelSystem == "WIN2003"
    Call un.XpChildRemove
!ifdef XP_NATIVE_KMDF
    Call un.XpNativeRemove
!endif
  ${EndIf}
!endif
  !insertmacro GuardXpKmdfRemoval "un."
  ; Before anything is changed on Windows 95, 98 and Me (the NDIS 5.1
  ; block above runs on NT only): the resident VxD stops saving its log,
  ; so a refusal or a busy timeout leaves the kit as it was (record 0093,
  ; section 6).
  ${IfNot} ${IsNT}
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
      ; Draft wording for the maintainers.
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
    !insertmacro Ndis620ReadValue DWORD $InstalledWdm600 "${ARP}" "Wdm600Templates" w600_uninstall_failed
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
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ${GetParameters} $0
    ClearErrors
    ${GetOptions} $0 "/Winmm95Test" $1
    IfErrors winmm_remove_kit
    Call un.Winmm95Retire
    IfErrors keep
    Call un.Winmm95RemoveMedia
    IfErrors keep
    Call un.Winmm95Remove
    IfErrors keep
    Return
    winmm_remove_kit:
  ${EndIf}
!ifdef WITH_WPA
  IfFileExists "$INSTDIR\WPA\UNINST.EXE" 0 wpa_removed
    ; The child runs silent and logs its refusal to the same log; remember
    ; where the log ends so that only this run's reason is shown.
    StrCpy $5 0
    ClearErrors
    FileOpen $4 "$TEMP\WINWDM-SETUP.LOG" r
    IfErrors +3
      FileSeek $4 0 END $5
      FileClose $4
    StrCpy $0 ""
    ; On 9x the child cannot delete the image held open by _?=.
    ${If} ${IsNT}
      ClearErrors
      ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S _?=$INSTDIR\WPA' $0
    ${Else}
      ClearErrors
      ExecWait '"$INSTDIR\WPA\UNINST.EXE" /S /KITMAINT _?=$INSTDIR\WPA' $0
    ${EndIf}
    IfErrors un_wpa_keep
    StrCmp $0 0 wpa_removed
    un_wpa_keep:
      Call un.WpaRefusalReason
      Push "Uninstall refused: the supplicant could not be removed (exit $0). $6"
      Call un.AppendSetupLog
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "The supplicant could not be removed, so the kit was kept. $6" /SD IDOK
      SetErrorLevel 2
      Abort
  wpa_removed:
  Delete "$INSTDIR\WPA\UNINST.EXE"
  Delete "$INSTDIR\WPA\SETUP.EXE"
  RMDir "$INSTDIR\WPA"
!endif
  ; Info has no editable data. Close its windows so Win9x can release INFO.EXE.
  close_info:
    FindWindow $0 "WINWDM Info" ""
    StrCmp $0 0 info_closed
    SendMessage $0 ${WM_CLOSE} 0 0 /TIMEOUT=1000
    FindWindow $1 "WINWDM Info" ""
    StrCmp $1 $0 info_closed close_info
  info_closed:
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Call un.Winmm95Retire
    IfErrors keep
    Call un.Winmm95RemoveMedia
    IfErrors keep
    Call un.Winmm95Remove
    IfErrors keep
  ${EndIf}
  ReadRegStr $KmdfOwnRecord HKLM "${ARP}" "KmdfOwnSetup"
  ReadRegStr $Kmdf98Record HKLM "${ARP}" "Kmdf98Setup"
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
      MessageBox MB_OK|MB_ICONEXCLAMATION "$KmdfResult" /SD IDOK
      SetErrorLevel 2
      Abort "$KmdfResult"
    ${EndIf}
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
      ; Draft wording.
      Abort "The MIDI registration could not be removed. The kit was retained."
    midi_removed:
    ClearErrors
    ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wave remove' $0
    IfErrors wave_keep
    StrCmp $0 0 wave_removed
    wave_keep:
      SetErrorLevel 2
      ; Draft wording.
      Abort "The wave registration could not be removed. The kit was retained."
    wave_removed:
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
    !insertmacro DeleteKitValue "${VXD}" "StaticVxD" keep_vxd
    DeleteRegKey /ifempty HKLM "${VXD}"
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
    ClearErrors
    ReadRegStr $0 HKLM "${ARP}" "NdisMaxLevelWritten"
!ifdef WITH_NDIS
    ${If} ${Errors}
      ; Absent, not readable or of another type: a record that cannot be
      ; read stops the removal before the key goes.
      Push $2
      Push $3
      Push $4
      Push $5
      Push $6
      Push $7
      !insertmacro Ndis620ReadValue Str $0 "${ARP}" "NdisMaxLevelWritten" ndis_marker_unread
      Pop $7
      Pop $6
      Pop $5
      Pop $4
      Pop $3
      Pop $2
      Goto ndis_marker_read
      ndis_marker_unread:
        ; Draft wording for the maintainers.
        Abort "Uninstall could not read the kit's record of the NdisMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry."
      ndis_marker_read:
    ${EndIf}
!endif
    ${If} $0 != ""
      ; The kit's record holds the text Setup wrote: the entry goes only
      ; while it holds that text, and the record after it, so that a run
      ; stopped between the two, or a record left by one, never takes an
      ; entry of another text written since (design record 0117).
      ClearErrors
      ReadINIStr $1 "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
      ${If} ${Errors}
        ; No entry, or SYSTEM.INI that cannot be read: told apart by
        ; opening it.
        ClearErrors
        FileOpen $1 "$WINDIR\SYSTEM.INI" r
        IfErrors 0 +2
          ; Draft wording for the maintainers.
          Abort "Uninstall could not remove the NdisMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry."
        FileClose $1
        StrCpy $1 ""
      ${EndIf}
      Push $0
      Push $1
      Call un.NdisLevelOwned
      Pop $1
      ${If} $1 == 1
        ClearErrors
        DeleteINIStr "$WINDIR\SYSTEM.INI" "WINWDM" "NdisMaxLevel"
        IfErrors 0 +2
          ; Draft wording for the maintainers.
          Abort "Uninstall could not remove the NdisMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry."
      ${EndIf}
      ClearErrors
      DeleteRegValue HKLM "${ARP}" "NdisMaxLevelWritten"
      IfErrors 0 +2
        Abort "Uninstall could not remove the NdisMaxLevel entry in SYSTEM.INI. Run Uninstall again to retry."
    ${EndIf}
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
      ; Draft wording for the maintainers.
      Abort "Uninstall could not remove the WdmApproximate entry in SYSTEM.INI. Run Uninstall again to retry."
    wdm120_ini_kept:
  ${EndIf}
!ifdef WITH_NDIS
  ; The NDIS 6.20 layer the kit placed, only at the one place it was placed
  ; and only while it is the one recorded; its record goes once the layer is
  ; deleted or queued for deletion at the restart (design record 0117).
  Call un.Ndis620Remove
  ${If} ${Errors}
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "WKNDIS6.SYS at $Ndis620File could not be checked or deleted, perhaps because it is in use. The installation record was kept. Restart Windows, then remove the kit again." /SD IDOK
    SetErrorLevel 2
    Abort
  ${EndIf}
  ${If} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    Call un.Ndis95ReleaseLogged
    !insertmacro LogNdis95Result "release all" "un."
    ClearErrors
    ReadRegDWORD $0 HKLM "${ARP}" "Ndis95Time"
    ${IfNot} ${Errors}
    ${AndIf} $0 == 1
      ${If} ${FileExists} "$SYSDIR\RDCN95.SYS"
        ClearErrors
        Delete /REBOOTOK "$SYSDIR\RDCN95.SYS"
        IfErrors ndis95_remove_failed
      ${EndIf}
      !insertmacro DeleteKitValue "${ARP}" "Ndis95Time" ndis95_remove_failed
    ${EndIf}
    Goto ndis95_remove_done
    ndis95_remove_failed:
      ; Draft wording for the maintainers.
      SetErrorLevel 2
      Abort "Uninstall could not remove RDCN95.SYS or clear its ownership record. Run Uninstall again to retry."
    ndis95_remove_done:
  ${EndIf}
!endif
  ; The kit's key and its record, and only then the uninstaller's mark.
!ifdef WITH_NDIS
  StrCpy $Ndis51VxdWritten ""
  ; Each answer below is the branch taken: the helpers between a decision
  ; and its use overwrite $0 to $9. An unreadable receipt or registration
  ; keeps the installation record, so that Uninstall can be run again.
  !insertmacro Ndis620ReadValue DWORD $0 "${ARP}" "Ndis51Vxd" ndis51_vxd_registry_keep
  StrCmp $2 0 0 ndis51_vxd_kept
  StrCmp $0 1 0 ndis51_vxd_kept
  !insertmacro Ndis51VxdOwned ndis51_vxd_kept ndis51_vxd_registry_keep
  ; The VMM halts at startup over a registered VxD whose file is gone: the
  ; registration goes, and is read back as gone, before any file.
  !insertmacro UnregisterNdis51Vxd ndis51_vxd_registry_keep
    StrCpy $Ndis51VxdWritten "1"
    !insertmacro RemoveNdis6NetDi "un." ndis6_dlls_kept
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN6R.SYS"
    System::Call 'kernel32::GetFileAttributesA(t "$SYSDIR\WKN51\WKN6R.SYS") i .r1 ?e'
    Pop $2
    ${If} $1 == -1
      StrCmp $2 2 ndis6_template_removed
      StrCmp $2 3 ndis6_template_removed ndis6_template_kept
    ${EndIf}
    ClearErrors
    GetFullPathName /SHORT $0 "$SYSDIR\WKN51\WKN6R.SYS"
    IfErrors ndis6_template_kept
    StrCmp $0 "" ndis6_template_kept
    Call un.Winmm95Pending
    StrCmp $4 1 ndis6_template_removed
    ndis6_template_kept:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "WKN6R.SYS could not be deleted or queued for deletion. The installation record was kept. Restart Windows, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis6_dlls_kept:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "The Route B installer files could not be removed. The installation record was kept. Restart Windows, then remove the kit again." /SD IDOK
      SetErrorLevel 2
      Abort
    ndis6_template_removed:
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN6R.SYS.NEW"
    Delete /REBOOTOK "$SYSDIR\WKN51\HOSTCTL.EXE.NEW"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51.VXD"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN50F.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51L.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51M.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKN51R.SYS"
    Delete /REBOOTOK "$SYSDIR\WKN51\HOSTCTL.EXE"
    Delete /REBOOTOK "$SYSDIR\WKN51\WKD*.SYS"
    !insertmacro RemoveNdis6Shortcuts /REBOOTOK
    RMDir /REBOOTOK "$SYSDIR\WKN51"
  ndis51_vxd_kept:
  ${If} $Ndis51Installed == 1
  ${OrIf} $Ndis51VxdWritten == 1
    ${If} $LevelSystem == "WIN2000"
    ${OrIf} $LevelSystem == "WIN98SE"
    ${OrIf} $LevelSystem == "WINME"
      !insertmacro ClearNdis51Report ndis51_registry_keep
    ${EndIf}
  ${EndIf}
  Goto ndis51_registry_done
  ndis51_registry_keep:
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The NDIS registry settings could not be removed. The installation record was kept. Remove the kit again to retry." /SD IDOK
    SetErrors
    SetErrorLevel 2
    Abort
  ndis51_vxd_registry_keep:
    ; Reached before any WKN51 file is deleted: the receipt, or the boot
    ; registration, could not be read, or the registration could not be
    ; removed (issue 0013).
    MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 boot registration (WKN51) could not be read or removed. Nothing was deleted from WKN51 and the installation record was kept. Restart Windows, then remove the kit again." /SD IDOK
    SetErrors
    SetErrorLevel 2
    Abort
  ndis51_registry_done:
  ${If} $Ndis51Installed == 1
    !insertmacro RemoveNdis51Stub WKN51.SYS ndis51_stub_kept
    !insertmacro RemoveNdis51Stub WKN51U.SYS ndis51_stub_kept
  ${EndIf}
  ${If} $Ndis51KPlaced == 1
    !insertmacro RemoveNdis51Stub WKN51K.SYS ndis51_stub_kept
  ${EndIf}
  Goto ndis51_stubs_done
  ndis51_stub_kept:
    ; Draft wording for the maintainers.
    MessageBox MB_OK|MB_ICONSTOP "The NDIS 5.1 stub $0 could not be deleted or queued for deletion. The installation record was kept. Remove the kit again to retry." /SD IDOK
    SetErrorLevel 2
    Abort
  ndis51_stubs_done:
!endif
  !insertmacro RemoveKitRecords
  StrCmp $Wdm120Held "1" 0 +4
    DeleteRegKey HKLM "${W120MARK}"
    DeleteRegKey /ifempty HKLM "Software\WdmKit"
    StrCpy $Wdm120Held ""
  ${IfNot} ${IsNT}
    ; The kit key must be gone before the logs: the resident VxD checks it
    ; before and after an automatic save and removes what that save wrote
    ; once the key is gone.
    DeleteRegKey HKLM "${ARP}\Diagnostics"
    DeleteRegKey HKLM "${ARP}"
    ; Gone means the open answers not found (2) or path not found (3); an
    ; open that succeeds or fails otherwise keeps the files.
    System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 0x20019, *i .r3) i .r2'
    StrCmp $2 2 arp_gone
    StrCmp $2 3 arp_gone
    StrCmp $2 0 0 +2
      System::Call 'advapi32::RegCloseKey(i r3)'
    ; Draft wording for the maintainers.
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
  Delete /REBOOTOK "$INSTDIR\WINWDM.386"
  Delete /REBOOTOK "$INSTDIR\WINWDM.SYS"
  Delete /REBOOTOK "$INSTDIR\PORTCLS.SYS"
  Delete /REBOOTOK "$INSTDIR\KS.SYS"
  Delete /REBOOTOK "$INSTDIR\STREAM.SYS"
  Delete "$INSTDIR\AUDIO\WDMWAV16.INF"
  Delete "$INSTDIR\AUDIO\WDMWAV16.DRV"
  RMDir "$INSTDIR\AUDIO"
  Delete /REBOOTOK "$INSTDIR\NTSVC.EXE"
  Delete /REBOOTOK "$INSTDIR\HOST\WDMHOST.SYS"
  Delete /REBOOTOK "$INSTDIR\HOST\HOSTCTL.EXE"
  Delete /REBOOTOK "$INSTDIR\HOSTCTL.EXE"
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
  Call un.FlushRegistry9x
  ${If} $RegistryFlushBad != ""
    SetRebootFlag false
    SetErrorLevel 2
    Push "Uninstall failed: $RegistryFlushBad."
    Call un.AppendSetupLog
    ; Draft wording for the maintainers.
    Abort "Uninstall could not confirm that Windows stored its registry changes. Run UNINST.EXE in the kit's folder again."
  ${EndIf}
  Delete /REBOOTOK "$INSTDIR\${DESKTOP_RECEIPT}"
  Delete /REBOOTOK "$INSTDIR\UNINST.EXE"
  RMDir /REBOOTOK "$INSTDIR"
  Goto done
  keep_vxd:
    SetErrorLevel 2
    ; Draft wording for the maintainers.
    Abort "Uninstall could not remove the WINWDM.386 boot registration. Driver files were retained."
  keep:
    Abort "The driver could not be stopped. Close RDC WinWDM Info and retry."
  done:
SectionEnd

!ifdef WITH_NDIS
; Keep the removal mutex through RemoveInstalledNdis and until Setup exits.
Function CheckNdisRemoval
  ${If} ${IsWinNT4}
    !insertmacro CheckNetworkKey "System\CurrentControlSet\Services\WKNDIS3"
    StrCmp $0 2 0 blocked
    !insertmacro CheckNetworkKey "System\CurrentControlSet\Services\WKNDIS31"
    StrCmp $0 2 0 blocked
  ${ElseIf} ${IsWin2000}
    System::Call 'kernel32::CreateMutexA(i 0, i 0, t "Global\WINWDM-NDIS51-Removal") i .r9'
    StrCpy $Ndis51RemovalMutex $9
    StrCmp $Ndis51RemovalMutex 0 scan_blocked
    ReadRegStr $0 HKLM "${ARP}" "Ndis51Pending"
    ${IfNot} ${FileExists} "$INSTDIR\HOST\HOSTCTL.EXE"
      Call Ndis51CheckState
      StrCmp $2 0 done
      MessageBox MB_OK|MB_ICONSTOP "The kit was kept because HOSTCTL.EXE is missing and Setup could not confirm that the NDIS 5.1 recovery and ownership records are absent. Restore HOSTCTL.EXE from this kit, then run the uninstaller again." /SD IDOK
      SetErrorLevel 2
      Abort
    ${EndIf}
    StrCpy $6 $0
    ${If} $6 == ""
      StrCpy $6 "(all services)"
    ${EndIf}
    ; Maintenance has not extracted the new helper into the kit directory.
    ClearErrors
    InitPluginsDir
    IfErrors scan_blocked
    SetOverwrite try
    File /oname=$PLUGINSDIR\HOSTCTL.EXE "../build/HOSTCTL.EXE"
    SetOverwrite lastused
    IfErrors scan_blocked
    !insertmacro Ndis51Log "$6" "transact scan" "starting"
    ClearErrors
    ExecWait '"$PLUGINSDIR\HOSTCTL.EXE" ndis51 transact scan' $1
    !insertmacro Ndis51Result "$6" "transact scan" $1
    StrCmp $1 0 done
    StrCmp $1 6 removal_busy
    StrCmp $1 4 removal_recovery
    StrCmp $1 2 scan_unsupported
    StrCmp $1 7 scan_blocked
    Goto scan_blocked
    removal_busy:
      MessageBox MB_OK|MB_ICONSTOP "Another NDIS 5.1 adoption or release is in progress. Run Setup again when it has finished." /SD IDOK
      SetErrorLevel 2
      Abort
    removal_recovery:
      StrCpy $5 $6
      ${If} $6 == "(all services)"
        StrCpy $5 "the NDIS 5.1 miniport"
      ${EndIf}
      MessageBox MB_OK|MB_ICONSTOP "Setup could not finish an interrupted NDIS 5.1 change for $5, so NDIS was kept. Run HOSTCTL ndis51 transact recover. If that still reports that the change could not be completed, leave the adapter disabled until the service is repaired (see the NDIS notes), then run Setup again." /SD IDOK
      SetErrorLevel 2
      Abort
    scan_unsupported:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "NDIS was kept. The NDIS 5.1 removal scan is not supported on this system." /SD IDOK
      SetErrorLevel 2
      Abort
    scan_blocked:
      ; Draft wording for the maintainers.
      MessageBox MB_OK|MB_ICONSTOP "NDIS was kept. A miniport is still adopted, the services could not be read, or the NDIS 5.1 safety check failed." /SD IDOK
      SetErrorLevel 2
      Abort
  ${ElseIf} $LevelSystem == "WIN95"
  ${OrIf} $LevelSystem == "WIN95R2"
    ; The Windows 95 INF writes the adapter ID in the Ndi subkey.
    System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${NETCLASS}", i 0, i 0x20019, *i .r1) i .r0'
    StrCmp $0 2 done
    StrCmp $0 0 0 blocked
    StrCpy $2 0
    next_adapter:
      System::Call 'advapi32::RegEnumKeyA(i r1, i r2, t .r3, i ${NSIS_MAX_STRLEN}) i .r0'
      StrCmp $0 259 close_done
      StrCmp $0 0 0 close_blocked
      ReadRegStr $4 HKLM "${NETCLASS}\$3\Ndi" "DeviceID"
      StrCmp $4 "WKNDIS\ADAPTER" close_blocked
      IntOp $2 $2 + 1
      Goto next_adapter
    close_done:
      System::Call 'advapi32::RegCloseKey(i r1)'
      Goto done
    close_blocked:
      System::Call 'advapi32::RegCloseKey(i r1)'
      Goto blocked
  ${Else}
    Call CheckNdis9xRemoval
  ${EndIf}
  Goto done
  blocked:
    MessageBox MB_OK|MB_ICONSTOP "Remove the WINWDM network adapter in Network Setup, or release any adopted miniport, before removing NDIS." /SD IDOK
    SetErrorLevel 2
    Abort
  done:
FunctionEnd

; Setup's NDIS level is the machine-wide Ndis51ReportVersion (record 0044,
; section 3.2.1): an adoption inherits it, so Setup gives transact adopt no
; adapter level and writes no adapter override. HOSTCTL sets the machine-wide
; level ("level 0|1") under the transaction lock once recovery has succeeded,
; and in the same journaled write deletes the override of the adopted or
; recorded service, before the adoption enables the adapter again; it puts
; the earlier level and override back when the write or the adoption does not
; take place. On Windows 2000 SaveNdis51Report writes neither. A loaded stub
; reads either only when it loads, so every successful level transaction
; (exit 0 or 3) asks for a restart.
Function ConfigureNdis51Service
  StrCpy $1 "recover"
  StrCpy $2 ""
  ${If} $Ndis51Service != ""
  ${AndIf} $NdisAdoptRequested == $Ndis51Service
    StrCpy $1 "adopt"
    StrCpy $2 ' "$Ndis51Service"'
  ${EndIf}
  StrCpy $3 " level 0"
  StrCmp $NdisValue 0x501 0 +2
    StrCpy $3 " level 1"
  StrCpy $4 $Ndis51Service
  ${If} $1 == "recover"
    ReadRegStr $4 HKLM "${ARP}" "Ndis51Pending"
    StrCmp $4 "" 0 +2
      StrCpy $4 $Ndis51Service
  ${EndIf}
  ${If} $4 == ""
    StrCpy $4 "the network adapter"
  ${EndIf}
  !insertmacro Ndis51Log "$4" "transact $1" "starting"
  ClearErrors
  ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" ndis51 transact $1$2$3' $0
  !insertmacro Ndis51Result "$4" "transact $1" $0
  StrCmp $0 0 done
  StrCmp $0 3 usbd_missing
  StrCmp $0 4 recovery
  StrCmp $0 5 refused
  StrCmp $0 6 busy
  Goto failed

  usbd_missing:
    ; Exit 3 comes from adopt alone: the chosen stub imports USBD.SYS,
    ; which is missing; nothing was adopted, recorded or journaled, and
    ; Setup finishes.
    DetailPrint "USBD.SYS missing: ndis51 adopt of $Ndis51Service skipped"
    MessageBox MB_OK|MB_ICONEXCLAMATION "Setup did not adopt $Ndis51Service: USBD.SYS is not in System32\Drivers. After USBD.SYS is placed there, run $\"$INSTDIR\HOST\HOSTCTL.EXE$\" ndis51 transact adopt $\"$Ndis51Service$\"." /SD IDOK
    IfSilent 0 adopt_skipped
    Push "USBD.SYS missing: ndis51 adopt of $Ndis51Service skipped"
    Call AppendSetupLog
    adopt_skipped:
    Goto done
  recovery:
    MessageBox MB_OK|MB_ICONEXCLAMATION "Setup could not finish the NDIS 5.1 change for $4. The kit was kept. Run HOSTCTL ndis51 transact recover. If that still reports that the change could not be completed, leave the adapter disabled until the service is repaired (see the NDIS notes), then run Setup again." /SD IDOK
    Goto keep
  refused:
    ReadRegStr $0 HKLM "${ARP}" "Ndis51Service"
    ${If} $0 == ""
      StrCpy $0 "another service for NDIS 5.1"
    ${Else}
      StrCpy $0 "NDIS 5.1 service $0"
    ${EndIf}
    MessageBox MB_OK|MB_ICONSTOP "Setup already recorded $0. To have Setup adopt $4, remove the RDC WinWDM kit first." /SD IDOK
    Goto keep
  busy:
    MessageBox MB_OK|MB_ICONSTOP "Another NDIS 5.1 adoption or release is in progress. Run Setup again when it has finished." /SD IDOK
  keep:
    StrCpy $Ndis51Kept "1"
    SetErrorLevel 2
  failed:
    SetErrors
    Return
  done:
    SetRebootFlag true
    ClearErrors
FunctionEnd
!endif

!insertmacro LevelSystemProbe ""
!insertmacro LevelSystemProbe "un."
!insertmacro LevelFunctions

!endif ; DESKTOP installer
