; Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
; SPDX-License-Identifier: GPL-2.0-or-later

!define XP_KMDF_DRIVERS "$SYSDIR\drivers"
!define XP_KMDF_PATH "System32\Drivers\WDF01000.SYS"
!define WKN6_SERVICES "SYSTEM\CurrentControlSet\Services"
!define XP_KMDF_KEY "${WKN6_SERVICES}\WkWdf01000"
!define XP_KMDF_VERSION "SYSTEM\CurrentControlSet\Control\WkWdf\Kmdf\KmdfLibrary\Versions\1"

Var Wkn6Cleaning
Var XpNativeLock
Var XpNativeWriter
Var XpNativeFile
Var XpNativeId
Var XpNativeFileId
Var XpNativeFat
Var XpNativeReceiptHash
Var XpNativeReceiptId
Var XpNativeRecord
Var XpNativeReceipt
Var XpNativeScm
Var XpNativeService
Var XpNativeServiceTag
Var XpNativeServiceDisplay
Var XpNativeNewLoader
Var XpNativeNewCore
Var XpNativeNewService
Var XpNativeResult
Var XpNativeChildRunId

!include "setup_wkn6_guard.nsh"
!include "setup_wkn6_own_signals.nsh"
!insertmacro Wkn6ServiceFunctions "" 0 "${XP_KMDF_DRIVERS}\WKN6.SYS" "${XP_KMDF_DRIVERS}\WKN6.OLD"
!insertmacro Wkn6ServiceFunctions "un." 0 "${XP_KMDF_DRIVERS}\WKN6.SYS" "${XP_KMDF_DRIVERS}\WKN6.OLD"

Var QueuedHit
!include "setup_pending_renames.nsh"

!macro XpNativeQueuedPaths
  ; Session Manager normally records a DOS drive path with the NT prefix.
  StrCpy $2 $7 12
  StrCmp $2 "\DosDevices\" 0 +2
    StrCpy $7 $7 "" 12
  StrCpy $2 $7 12
  StrCmp $2 "\SystemRoot\" 0 +3
    StrCpy $7 $7 "" 12
    StrCpy $7 "$WINDIR\$7"
  StrCpy $2 $7 4
  StrCmp $2 "\\?\" 0 +2
    StrCpy $7 $7 "" 4
  !insertmacro XpNativeQueuedMember WDFLDR
  !insertmacro XpNativeQueuedMember WDF01000
!macroend

!macro XpNativeQueuedMember member
  StrCmp $7 "${XP_KMDF_DRIVERS}\${member}.SYS" q_hit
  StrCmp $7 "${XP_KMDF_DRIVERS}\${member}.SYS.WKN" q_hit
  ; A device or alternate volume path naming the same leaf is inconclusive.
  StrCpy $2 $7 2 1
  ${If} $2 != ":\"
    StrLen $0 "\${member}.SYS"
    IntOp $0 0 - $0
    StrCpy $2 $7 "" $0
    StrCmp $2 "\${member}.SYS" q_unread_free
    StrLen $0 "\${member}.SYS.WKN"
    IntOp $0 0 - $0
    StrCpy $2 $7 "" $0
    StrCmp $2 "\${member}.SYS.WKN" q_unread_free
  ${EndIf}
  ; Compare normalized paths, including an existing file's short name.
  ClearErrors
  GetFullPathName $2 "$7"
  StrCmp $2 "${XP_KMDF_DRIVERS}\${member}.SYS" q_hit
  StrCmp $2 "${XP_KMDF_DRIVERS}\${member}.SYS.WKN" q_hit
  ClearErrors
  ; The folder can have a short name even when the queued leaf is absent.
  GetFullPathName /SHORT $0 "${XP_KMDF_DRIVERS}"
  IfErrors +3
    StrCmp $2 "$0\${member}.SYS" q_hit
    StrCmp $2 "$0\${member}.SYS.WKN" q_hit
  ClearErrors
  GetFullPathName /SHORT $2 "$7"
  ${IfNot} ${Errors}
    GetFullPathName /SHORT $0 "${XP_KMDF_DRIVERS}\${member}.SYS"
    IfErrors +2
      StrCmp $2 $0 q_hit
    ClearErrors
    GetFullPathName /SHORT $0 "${XP_KMDF_DRIVERS}\${member}.SYS.WKN"
    IfErrors +2
      StrCmp $2 $0 q_hit
  ${EndIf}
  ClearErrors
!macroend

!insertmacro ScanPendingRenames XpNativeQueued 2 XpNativeQueuedPaths
!insertmacro ScanPendingRenames un.XpNativeQueued 2 XpNativeQueuedPaths

!macro XpNativePlatform
  ${If} $Wdm600Machine != "x86"
    Return
  ${EndIf}
  ${If} $LevelSystem != "WINXP"
  ${AndIf} $LevelSystem != "WIN2003"
    Return
  ${EndIf}
!macroend

!macro XpNativeMember name record
  StrCpy $XpNativeFile "${XP_KMDF_DRIVERS}\${name}.SYS"
  StrCpy $XpNativeRecord "Ndis620Kmdf${record}"
!macroend

!macro XpNativeFunctions prefix
Function ${prefix}XpNativeRegState
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t R0, i 0, i 1, *p .r3) i .r2'
  ${If} $2 == 0
    ${If} $R3 != ""
      System::Call 'advapi32::RegQueryValueExA(p r3, t R3, p 0, p 0, p 0, p 0) i .r2'
    ${EndIf}
    System::Call 'advapi32::RegCloseKey(p r3)'
  ${EndIf}
FunctionEnd

Function ${prefix}XpNativeLayerState
  StrCpy $R0 "${XPWKN6_ARP}"
  StrCpy $R3 ""
  Call ${prefix}XpNativeRegState
  StrCpy $XpNativeLayer $2
FunctionEnd

Function ${prefix}XpNativeAcquire
  System::Call 'kernel32::SetLastError(i 0)'
  System::Call 'kernel32::CreateMutexA(p 0, i 0, t "Global\WdmKitNdis620") p .r0 ?e'
  Pop $1
  StrCmp $0 0 locked
  StrCmp $1 183 0 acquired
  System::Call 'kernel32::CloseHandle(p r0)'
  locked:
    SetErrors
    Return
  acquired:
    StrCpy $XpNativeLock $0
    ; Share WKWDFX and HOSTCTL's writer lock (wkwdfroute.h).
    System::Call 'kernel32::CreateMutexA(p 0, i 0, t "WINWDM_WKWDFX") p .r0'
    StrCmp $0 0 locked
    StrCpy $XpNativeWriter $0
    System::Call 'kernel32::WaitForSingleObject(p r0, i 0) i .r1'
    StrCmp $1 0 acquired_writer
    IntCmp $1 0x80 acquired_writer
    System::Call 'kernel32::CloseHandle(p $XpNativeWriter)'
    StrCpy $XpNativeWriter ""
    Goto locked
  acquired_writer:
    ClearErrors
FunctionEnd

Function ${prefix}XpNativeRelease
  ${If} $XpNativeWriter != ""
    System::Call 'kernel32::ReleaseMutex(p $XpNativeWriter)'
    System::Call 'kernel32::CloseHandle(p $XpNativeWriter)'
    StrCpy $XpNativeWriter ""
  ${EndIf}
  ${If} $XpNativeLock != ""
    System::Call 'kernel32::CloseHandle(p $XpNativeLock)'
    StrCpy $XpNativeLock ""
  ${EndIf}
FunctionEnd

; Read both kinds of identity through one handle without following links.
Function ${prefix}XpNativeIdentity
  StrCpy $R1 "?"
  StrCpy $XpNativeFileId ""
  StrCpy $0 -1
  System::Call 'kernel32::CreateFileA(t R0, i 0x80000000, i 1, p 0, i 3, i 0x00200000, p 0) p .r0 ?e'
  Pop $1
  ${If} $0 == -1
    ${If} $1 == 2
    ${OrIf} $1 == 3
      StrCpy $R1 ""
    ${EndIf}
    Return
  ${EndIf}
  Push $0
  Call ${prefix}Wkn6HeldImageId
  Pop $XpNativeFileId
  StrCmp $XpNativeFileId "" close
  Push $0
  Call ${prefix}Ndis620HeldId
  Pop $R1
  close:
    System::Call 'kernel32::CloseHandle(p r0)'
FunctionEnd

Function ${prefix}XpNativeReadReceipt
  StrCpy $XpNativeReceiptId ""
  StrCpy $XpNativeReceiptHash ""
  !insertmacro Ndis620ReadValue Str $XpNativeReceipt "${ARP}" "$XpNativeRecord" invalid
  StrCmp $2 2 absent
  StrCmp $2 0 0 invalid
  StrCmpS $XpNativeReceipt 0 valid
  StrCpy $R0 $XpNativeReceipt 1 1
  StrCmp $R0 ":" 0 invalid
  StrCpy $R0 $XpNativeReceipt 1
  StrCmpS $R0 S split
  StrCmpS $R0 P split
  StrCmpS $R0 I split invalid
  split:
    ; A content-only receipt does not prove filesystem ownership.
    StrCpy $0 2
  next:
    StrCpy $1 $XpNativeReceipt 1 $0
    StrCmp $1 "" invalid
    StrCmp $1 "|" fields
    StrCpy $XpNativeReceiptHash "$XpNativeReceiptHash$1"
    IntOp $0 $0 + 1
    Goto next
  fields:
    IntOp $0 $0 + 1
    StrCpy $XpNativeReceiptId $XpNativeReceipt "" $0
    StrCmp $XpNativeReceiptId "" invalid
    StrCpy $R6 $XpNativeReceiptHash
    Call ${prefix}Ndis620IdForm
    StrCmp $R0 1 valid invalid
  absent:
    StrCpy $XpNativeReceipt 0
  valid:
    ClearErrors
    Return
  invalid:
    SetErrors
FunctionEnd

; The SCM returns typed configuration. Reject a raw registry key that
; has no SCM registration, and any unreadable or deletion-pending service.
Function ${prefix}XpNativeOpenService
  StrCpy $XpNativeScm 0
  StrCpy $XpNativeService 0
  StrCpy $XpNativeServiceDisplay ""
  StrCpy $0 0
  System::Call 'advapi32::OpenSCManagerA(p 0, p 0, i 3) p .r0'
  StrCmp $0 0 invalid
  StrCpy $XpNativeScm $0
  System::Call 'advapi32::OpenServiceA(p r0, t "WkWdf01000", i 1) p .r0 ?e'
  Pop $1
  ${If} $0 == 0
    StrCmp $1 1060 absent invalid
  ${EndIf}
  StrCpy $XpNativeService $0
  Call ${prefix}XpNativeServiceConfig
  Return
  absent:
    StrCpy $R0 "${XP_KMDF_KEY}"
    StrCpy $R3 ""
    Call ${prefix}XpNativeRegState
    StrCmp $2 2 0 invalid
    ClearErrors
    Return
  invalid:
    SetErrors
FunctionEnd

Function ${prefix}XpNativeServiceConfig
  System::Alloc 8192
  Pop $8
  StrCmp $8 0 invalid
  StrCpy $0 0
  System::Call 'advapi32::QueryServiceConfigA(p $XpNativeService, p r8, i 8192, *i .r1) i .r0'
  ${If} $0 != 0
    ; QUERY_SERVICE_CONFIGA on x86 (Winsvc.h).
    System::Call '*$8(i .r2, i .r3, i .r4, p .r5, p .r6, i, p .r7, p, p .R4)'
    System::Call 'kernel32::lstrcpynA(t .R5, p R4, i ${NSIS_MAX_STRLEN})'
    StrCpy $XpNativeServiceDisplay $R5
    System::Call 'kernel32::lstrcpynA(t .r0, p r5, i ${NSIS_MAX_STRLEN})'
    StrCpy $1 0
    StrCpy $9 0
    ${If} $6 != 0
      System::Call '*$6(&i1 .r1)'
    ${EndIf}
    ${If} $7 != 0
      System::Call '*$7(&i1 .r9)'
    ${EndIf}
    System::Free $8
    StrCmp $2 1 0 invalid
    StrCmp $3 3 0 invalid
    StrCmp $4 1 0 invalid
    StrCmp $1 0 0 invalid
    StrCmp $9 0 0 invalid
    StrCmp $0 "${XP_KMDF_PATH}" valid
    StrCmp $0 "\SystemRoot\${XP_KMDF_PATH}" valid invalid
  ${EndIf}
  System::Free $8
  invalid:
    SetErrors
    Return
  valid:
    !insertmacro Ndis620ReadValue DWORD $0 "${XP_KMDF_KEY}" "Type" invalid
    StrCmp $0 1 0 invalid
    !insertmacro Ndis620ReadValue DWORD $0 "${XP_KMDF_KEY}" "Start" invalid
    StrCmp $0 3 0 invalid
    !insertmacro Ndis620ReadValue DWORD $0 "${XP_KMDF_KEY}" "ErrorControl" invalid
    StrCmp $0 1 0 invalid
    ClearErrors
    ReadRegStr $0 HKLM "${XP_KMDF_KEY}" "ImagePath"
    IfErrors invalid
    StrCmp $0 "${XP_KMDF_PATH}" registry_valid
    StrCmp $0 "\SystemRoot\${XP_KMDF_PATH}" 0 invalid
  registry_valid:
    ClearErrors
FunctionEnd

Function ${prefix}XpNativeCloseService
  ${If} $XpNativeService != 0
    System::Call 'advapi32::CloseServiceHandle(p $XpNativeService)'
    StrCpy $XpNativeService 0
  ${EndIf}
  ${If} $XpNativeScm != 0
    System::Call 'advapi32::CloseServiceHandle(p $XpNativeScm)'
    StrCpy $XpNativeScm 0
  ${EndIf}
FunctionEnd

; The caller checks that the staged name is gone before using a P
; receipt at the final name. FAT can assign a new index on rename.
Function ${prefix}XpNativeMovedFile
  StrCmpS $R1 $XpNativeReceiptHash 0 different
  StrCmp $XpNativeFileId "" different
  StrCmpS $XpNativeFileId $XpNativeReceiptId match
  StrCmp $R5 P 0 different
  StrCmp $XpNativeFat 1 0 different
  match:
    ClearErrors
    Return
  different:
    SetErrors
FunctionEnd

; Verify ownership on the deletion handle and queue nothing. Only an S
; receipt can authorize deletion of a stage whose bytes are incomplete.
Function ${prefix}XpNativeTakeFile
  Call ${prefix}XpNativeReadReceipt
  IfErrors failed
  StrCmp $XpNativeReceipt 0 done
  StrCpy $R5 $XpNativeReceipt 1
  StrCpy $Ndis620TakeId $XpNativeReceiptHash
  StrCmp $R5 I final
  StrCpy $R0 "$XpNativeFile.WKN"
  Call ${prefix}XpNativeIdentity
  StrCmp $R1 "" stage_absent
  StrCmp $XpNativeFileId "" failed
  StrCmpS $XpNativeFileId $XpNativeReceiptId 0 replaced
  ${If} $R5 == "S"
    StrCpy $Ndis620TakeId ""
  ${EndIf}
  Goto take
  stage_absent:
    StrCmp $R5 S forget
  final:
    StrCpy $R0 $XpNativeFile
    Call ${prefix}XpNativeIdentity
    StrCmp $R1 "" forget
    StrCmp $R1 "?" failed
    Call ${prefix}XpNativeMovedFile
    IfErrors replaced
  take:
    StrCpy $Ndis620TakeFile $R0
    StrCpy $XpNativeTakeFileId $XpNativeFileId
    StrCpy $Ndis620TakeRecord 3
    Call ${prefix}Ndis620Take
    StrCmp $Ndis620Taken "gone" forget
    StrCmp $Ndis620Taken "none" 0 failed
  replaced:
    Push "Setup dropped the ownership record for $XpNativeFile after finding a different file."
    Call ${prefix}AppendSetupLog
  forget:
    !insertmacro DeleteKitValue "${ARP}" "$XpNativeRecord" failed
  done:
    ClearErrors
    Return
  failed:
    SetErrors
FunctionEnd

Function ${prefix}XpNativeReadServiceTag
  !insertmacro Ndis620ReadValue Str $XpNativeServiceTag "${ARP}" "Ndis620KmdfServiceTag" invalid
  StrCmp $2 2 valid
  StrCmp $2 0 0 invalid
  StrCmp $XpNativeServiceTag "" invalid
  valid:
    ClearErrors
    Return
  invalid:
    SetErrors
FunctionEnd

Function ${prefix}XpNativeTakeService
  Call ${prefix}XpNativeReadServiceTag
  IfErrors failed
  Call ${prefix}XpNativeOpenService
  IfErrors failed
  StrCmp $XpNativeService 0 forget
  StrCmp $XpNativeServiceTag "" failed
  StrCmpS $XpNativeServiceDisplay $XpNativeServiceTag 0 failed
  System::Call 'advapi32::OpenServiceA(p $XpNativeScm, t "WkWdf01000", i 0x10005) p .r0'
  StrCmp $0 0 failed
  System::Call 'advapi32::CloseServiceHandle(p $XpNativeService)'
  StrCpy $XpNativeService $0
  Call ${prefix}XpNativeServiceConfig
  IfErrors failed
  StrCmpS $XpNativeServiceDisplay $XpNativeServiceTag 0 failed
  System::Alloc 28
  Pop $8
  StrCmp $8 0 failed
  System::Call 'advapi32::QueryServiceStatus(p $XpNativeService, p r8) i .r0'
  System::Call '*$8(i, i .r1)'
  System::Free $8
  StrCmp $0 0 failed
  StrCmp $1 1 0 failed ; SERVICE_STOPPED
  System::Call 'advapi32::DeleteService(p $XpNativeService) i .r0'
  StrCmp $0 0 failed
  Call ${prefix}XpNativeCloseService
  StrCpy $R0 "${XP_KMDF_KEY}"
  StrCpy $R3 ""
  Call ${prefix}XpNativeRegState
  StrCmp $2 2 0 failed
  forget:
    Call ${prefix}XpNativeCloseService
    !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfService" failed
    !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfServiceTag" failed
    ClearErrors
    Return
  failed:
    Call ${prefix}XpNativeCloseService
    SetErrors
FunctionEnd

; PSAPI covers the loader without needing a separate SCM service.
Function ${prefix}XpNativeDriversIdle
  System::Alloc 32768
  Pop $R8
  StrCmp $R8 0 failed
  StrCpy $0 0
  System::Call 'psapi::EnumDeviceDrivers(p R8, i 32768, *i .R7) i .r0'
  StrCmp $0 0 blocked
  IntCmpU $R7 32768 scan scan blocked
  scan:
    StrCmp $R7 0 idle
    IntCmpU $R7 4 0 blocked
    IntOp $R7 $R7 - 4
    IntOp $R6 $R8 + $R7
    System::Call '*$R6(p .r1)'
    StrCpy $0 0
    System::Call 'psapi::GetDeviceDriverBaseNameA(p r1, t .r2, i ${NSIS_MAX_STRLEN}) i .r0'
    StrCmp $0 0 blocked
    IntCmpU $0 ${NSIS_MAX_STRLEN} blocked 0 blocked
    StrCmp $2 "WDFLDR.SYS" loaded
    StrCmp $2 "WDF01000.SYS" loaded
    StrCmp $2 "WKN6.SYS" loaded
    StrCpy $R0 $2
    Call ${prefix}Wkn6LoaderLeaf
    IfErrors scan
    StrCpy $2 $R0
  loaded:
    StrCpy $XpNativeResult "$2 is still loaded"
    Goto blocked
  idle:
    System::Free $R8
    ClearErrors
    Return
  blocked:
    System::Free $R8
  failed:
    SetErrors
FunctionEnd

; Reject junctions in the system destination. On a volume with persistent
; ACLs the directory must belong to SYSTEM or Administrators and must
; have a DACL. On FAT there is no owner or DACL to query.
Function ${prefix}XpNativeDriverDirectory
  StrCpy $XpNativeFat 0
  System::Call 'kernel32::GetFileAttributesA(t "$SYSDIR") i .r0'
  IntOp $0 $0 & 0x410
  IntCmp $0 0x10 0 invalid invalid
  System::Call 'kernel32::GetFileAttributesA(t "${XP_KMDF_DRIVERS}") i .r0'
  IntOp $0 $0 & 0x410
  IntCmp $0 0x10 0 invalid invalid
  StrCpy $0 0
  System::Call 'kernel32::GetVolumePathNameA(t "${XP_KMDF_DRIVERS}", t .r1, i ${NSIS_MAX_STRLEN}) i .r0'
  StrCmp $0 0 invalid
  System::Call 'kernel32::GetVolumeInformationA(t r1, p 0, i 0, p 0, p 0, *i .r2, t .r3, i ${NSIS_MAX_STRLEN}) i .r0'
  StrCmp $0 0 invalid
  ${If} $3 == "FAT"
  ${OrIf} $3 == "FAT32"
    StrCpy $XpNativeFat 1
  ${EndIf}
  IntOp $2 $2 & 8 ; FILE_PERSISTENT_ACLS
  StrCmp $2 0 valid
  StrCpy $0 5
  System::Call 'advapi32::GetNamedSecurityInfoA(t "${XP_KMDF_DRIVERS}", i 1, i 5, *p .r1, p 0, *p .r2, p 0, *p .r3) i .r0'
  StrCmp $0 0 0 invalid
  StrCpy $4 0
  ${If} $1 != 0
  ${AndIf} $2 != 0
    System::Call 'advapi32::IsWellKnownSid(p r1, i 22) i .r4' ; WinLocalSystemSid
    ${If} $4 == 0
      System::Call 'advapi32::IsWellKnownSid(p r1, i 26) i .r4' ; WinBuiltinAdministratorsSid
    ${EndIf}
  ${EndIf}
  System::Call 'kernel32::LocalFree(p r3)'
  StrCmp $4 0 invalid
  valid:
    ClearErrors
    Return
  invalid:
    SetErrors
FunctionEnd

Function ${prefix}XpNativeLayerFilesAbsent
  StrCpy $R0 "${XP_KMDF_DRIVERS}\WKN6.SYS"
  Call ${prefix}Ndis620Absent
  StrCmp $R1 1 0 blocked
  StrCpy $R0 "${XP_KMDF_DRIVERS}\WKN6.OLD"
  Call ${prefix}Ndis620Absent
  StrCmp $R1 1 0 blocked
  StrCpy $R0 "${XP_KMDF_DRIVERS}\WKN6.NEW"
  Call ${prefix}Ndis620Absent
  StrCmp $R1 1 0 blocked
  ClearErrors
  Return
  blocked:
    SetErrors
FunctionEnd

; Only the recorded SCM display name proves Desktop owns the provider.
Function ${prefix}XpNativeProviderOwnedOrAbsent
  Call ${prefix}XpNativeReadServiceTag
  IfErrors blocked
  Call ${prefix}XpNativeOpenService
  IfErrors blocked
  ${If} $XpNativeService != 0
    StrCmp $XpNativeServiceTag "" blocked
    StrCmpS $XpNativeServiceDisplay $XpNativeServiceTag 0 blocked
    ; Include stopped services with an explicit SCM dependency.
    StrCpy $0 0
    System::Call 'advapi32::OpenServiceA(p $XpNativeScm, t "WkWdf01000", i 8) p .r0'
    StrCmp $0 0 blocked
    StrCpy $1 0
    StrCpy $3 -1
    System::Call 'advapi32::EnumDependentServicesA(p r0, i 3, p 0, i 0, *i .r2, *i .r3) i .r1'
    System::Call 'advapi32::CloseServiceHandle(p r0)'
    StrCmp $1 0 blocked
    StrCmp $3 0 0 blocked
  ${EndIf}
  Call ${prefix}XpNativeCloseService
  ClearErrors
  Return
  blocked:
    Call ${prefix}XpNativeCloseService
    SetErrors
FunctionEnd

Function ${prefix}XpNativeRemovalGuard
  StrCpy $XpNativeResult "the system drivers directory could not be verified"
  Call ${prefix}XpNativeDriverDirectory
  IfErrors blocked
  StrCpy $XpNativeResult "a framework path has a pending rename or the restart queue could not be checked"
  Call ${prefix}XpNativeQueued
  StrCmp $QueuedHit 0 0 blocked
  StrCpy $XpNativeResult "the NDIS 6.20 layer is still present or could not be checked"
  Call ${prefix}XpNativeLayerState
  StrCmp $XpNativeLayer 2 0 blocked
  Call ${prefix}XpNativeLayerFilesAbsent
  IfErrors blocked
  StrCpy $XpNativeResult "WkWdf01000 belongs to another provider or could not be verified"
  Call ${prefix}XpNativeProviderOwnedOrAbsent
  IfErrors blocked
  StrCpy $XpNativeResult "a driver registration still needs KMDF or could not be checked"
  Call ${prefix}Wkn6ServiceGuard
  IfErrors blocked
  StrCpy $XpNativeResult "the loaded drivers could not be checked"
  Call ${prefix}XpNativeDriversIdle
  Return
  blocked:
    SetErrors
FunctionEnd

Function ${prefix}XpNativeRemove
  ClearErrors
  !insertmacro XpNativePlatform
  StrCpy $XpNativeResult "the Desktop ownership record could not be checked"
  !insertmacro XpNativeMember WDFLDR Loader
  Call ${prefix}XpNativeReadReceipt
  IfErrors kept
  StrCmp $XpNativeReceipt 0 0 guard
  !insertmacro XpNativeMember WDF01000 Core
  Call ${prefix}XpNativeReadReceipt
  IfErrors kept
  StrCmp $XpNativeReceipt 0 0 guard
  Call ${prefix}XpNativeReadServiceTag
  IfErrors kept
  StrCmp $XpNativeServiceTag "" forget_unclaimed
  guard:
    StrCpy $XpNativeResult "another framework or NDIS Setup operation is in progress"
    Call ${prefix}XpNativeAcquire
    IfErrors kept
    Call ${prefix}XpNativeRemovalGuard
    IfErrors kept
    StrCpy $XpNativeResult "an owned framework file or registration could not be removed"
    Call ${prefix}XpNativeTakeService
    IfErrors kept
    Call ${prefix}XpNativeProviderOwnedOrAbsent
    IfErrors kept
    !insertmacro XpNativeMember WDF01000 Core
    Call ${prefix}XpNativeTakeFile
    IfErrors kept
    !insertmacro XpNativeMember WDFLDR Loader
    Call ${prefix}XpNativeTakeFile
    IfErrors kept
  forget_unclaimed:
    !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfService" kept
    !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfCore" kept
    !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfLoader" kept
    StrCpy $R0 "${ARP}"
    StrCpy $R3 ""
    Call ${prefix}XpNativeRegState
    StrCmp $2 2 done
    StrCmp $2 0 0 kept
    !insertmacro Ndis620FlushRecord
    IfErrors kept
  done:
    Call ${prefix}XpNativeRelease
    ClearErrors
    Return
  kept:
    Call ${prefix}XpNativeRelease
    Push "Setup kept the remaining native KMDF ownership records because $XpNativeResult."
    Call ${prefix}AppendSetupLog
    ; Draft wording for the maintainers.
!if "${prefix}" == "un."
    MessageBox MB_OK|MB_ICONEXCLAMATION "Uninstall kept the native KMDF framework because $XpNativeResult. See WINWDM-Setup.log in the temporary folder. If you want to remove the framework, remove the devices and drivers that still use it, restart Windows, then run this kit's Setup and Uninstall again." /SD IDOK
    ClearErrors
    Return
!else
    MessageBox MB_OK|MB_ICONSTOP "Setup kept the native KMDF framework because $XpNativeResult. Remove the devices and drivers that still use it, restart Windows, then run Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
!endif
FunctionEnd
!macroend

!insertmacro XpNativeFunctions ""
!insertmacro XpNativeFunctions "un."

!macro XpNativeNoOwnSignal key value
  StrCpy $R0 "${key}"
  StrCpy $R3 "${value}"
  Call XpNativeRegState
  StrCmp $2 2 0 own
!macroend

Function XpNativeCheck
  !insertmacro Wkn6OwnSignals XpNativeNoOwnSignal "${ARP}"
  StrCpy $XpNativeResult "System32\Drivers"
  Call XpNativeDriverDirectory
  IfErrors failed
  StrCpy $XpNativeResult "a pending framework rename or an unreadable restart queue"
  Call XpNativeQueued
  StrCmp $QueuedHit 0 0 failed
  StrCpy $XpNativeResult "the NDIS 6.20 layer"
  Call XpNativeLayerState
  ${If} $XpNativeLayer == 2
    Call XpNativeLayerFilesAbsent
    IfErrors failed
  ${Else}
    StrCmp $XpNativeLayer 0 0 failed
  ${EndIf}
  !insertmacro XpNativeMember WDFLDR Loader
  StrCpy $XpNativeId "${XP_NATIVE_LOADER_ID}"
  Call XpNativeCheckFile
  IfErrors file_conflict
  !insertmacro XpNativeMember WDF01000 Core
  StrCpy $XpNativeId "${XP_NATIVE_CORE_ID}"
  Call XpNativeCheckFile
  IfErrors file_conflict
  StrCpy $XpNativeResult "the WkWdf01000 service or its KMDF library mapping"
  !insertmacro Ndis620ReadValue Str $0 "${XP_KMDF_VERSION}" "Service" failed
  ${If} $2 != 2
    StrCmp $2 0 0 failed
    StrCmp $0 "WkWdf01000" 0 failed
  ${EndIf}
  !insertmacro Ndis620ReadValue DWORD $0 "${ARP}" "Ndis620KmdfService" failed
  ${If} $2 != 2
    StrCmp $2 0 0 failed
    StrCmp $0 1 valid_receipt
    StrCmp $0 0 0 failed
  ${EndIf}
  valid_receipt:
  Call XpNativeReadServiceTag
  IfErrors failed
  Call XpNativeOpenService
  IfErrors service_conflict
  Call XpNativeCloseService
  ClearErrors
  Return
  service_conflict:
    Call XpNativeCloseService
    Goto failed
  file_conflict:
    StrCpy $XpNativeResult "$XpNativeFile"
    Goto failed
  own:
    StrCpy $XpNativeResult "the kit's own KMDF route"
  failed:
    SetErrors
FunctionEnd

Function XpNativeCheckFile
  Call XpNativeReadReceipt
  IfErrors failed
  StrCpy $R0 "$XpNativeFile.WKN"
  Call XpNativeIdentity
  StrCmp $R1 "" final
  StrCmpS $XpNativeFileId $XpNativeReceiptId 0 failed
  StrCmpS $XpNativeReceiptHash $XpNativeId 0 failed
  StrCpy $R5 $XpNativeReceipt 1
  StrCmp $R5 S stage_owned
  StrCmp $R5 P 0 failed
  StrCmpS $R1 $XpNativeId 0 failed
  stage_owned:
    StrCpy $R0 $XpNativeFile
    Call XpNativeIdentity
    StrCmp $R1 "" valid failed
  final:
    StrCpy $R0 $XpNativeFile
    Call XpNativeIdentity
    StrCmp $R1 "" valid
    StrCmpS $R1 $XpNativeId 0 failed
    StrCmpS $XpNativeReceipt 0 valid
    StrCmpS $XpNativeReceiptHash $XpNativeId 0 failed
    StrCpy $R5 $XpNativeReceipt 1
    StrCmp $R5 I moved
    StrCmp $R5 P 0 failed
  moved:
    Call XpNativeMovedFile
    IfErrors failed
  valid:
    ClearErrors
    Return
  failed:
    SetErrors
FunctionEnd

; Read the native route before the private KMDF default can be selected.
Function XpNativeReadRepairRoute
  !insertmacro XpNativePlatform
  StrCmp $RepairInstall 1 0 done
  Call XpNativeLayerState
  StrCmp $XpNativeLayer 0 layer
  StrCmp $XpNativeLayer 2 0 unclear
  StrCpy $R0 "${ARP}"
  StrCpy $R3 "Ndis620KmdfLoader"
  Call XpNativeRegState
  StrCmp $2 0 native
  StrCmp $2 2 0 unclear
  StrCpy $R3 "Ndis620KmdfCore"
  Call XpNativeRegState
  StrCmp $2 0 native
  StrCmp $2 2 0 unclear
  StrCpy $R3 "Ndis620KmdfServiceTag"
  Call XpNativeRegState
  StrCmp $2 0 native
  StrCmp $2 2 done unclear
  layer:
    StrCmp $RemoveNdisRequested 1 native
    StrCpy $XpChildNdis 1
  native:
    StrCpy $XpNativeRepairRoute 1
  done:
    Return
  unclear:
    StrCpy $0 "Setup could not verify the installed NDIS 6.20 route. Setup stopped before making changes."
    Call XpChildRefuse
FunctionEnd

; Settle an interrupted private-route operation before checking its signals.
Function XpNativeResumeRepairJournal
  StrCmp $XpNativeRepairRoute 1 0 done
  StrCmp $KmdfOwnRecord "" done
  Call KmdfMaintainOwn
  Call KmdfMaintenanceResult
  done:
FunctionEnd

Function XpNativePreflight
  !insertmacro XpNativePlatform
  StrCmp $XpChildNdis 1 0 done
  ${IfNot} ${SectionIsSelected} ${SecWpa}
    Return
  ${EndIf}
  Call XpNativeAcquire
  IfErrors busy
  Call XpNativeCheck
  IfErrors conflict
  Call XpNativeRelease
  done:
    Return
  busy:
    StrCpy $XpNativeResult "another NDIS 6.20 Setup or Uninstall"
  conflict:
    Call XpNativeRelease
    StrCpy $0 "Setup could not use $XpNativeResult for NDIS 6.20. Remove the conflicting framework using its installer, close other Setup or Uninstall programs, or clear the NDIS 6.20 selection and run Setup again. Nothing was changed."
    Call XpChildRefuse
FunctionEnd

; Reserve the stage with CREATE_NEW and journal its identity before
; writing any bytes. Keep the handle exclusive throughout the copy.
; $R0 names the payload in the private plug-in directory.
Function XpNativeStage
  StrCpy $R8 -1
  StrCpy $R9 -1
  StrCpy $R7 0
  StrCpy $R6 0
  System::Call 'kernel32::CreateFileA(t R0, i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .R8'
  StrCmp $R8 -1 done
  System::Call 'kernel32::CreateFileA(t "$XpNativeFile.WKN", i 0xC0010000, i 0, p 0, i 1, i 0x80, p 0) p .R9'
  StrCmp $R9 -1 done
  Push $R9
  Call Wkn6HeldImageId
  Pop $XpNativeReceiptId
  StrCmp $XpNativeReceiptId "" unrecorded
  ClearErrors
  WriteRegStr HKLM "${ARP}" "$XpNativeRecord" "S:$XpNativeId|$XpNativeReceiptId"
  IfErrors unrecorded
  !insertmacro Ndis620FlushRecord
  IfErrors done
  System::Alloc 65536
  Pop $R7
  StrCmp $R7 0 done
  copy:
    System::Call 'kernel32::ReadFile(p R8, p R7, i 65536, *i .r0, p 0) i .r1'
    StrCmp $1 0 done
    StrCmp $0 0 flush
    System::Call 'kernel32::WriteFile(p R9, p R7, i r0, *i .r2, p 0) i .r1'
    StrCmp $1 0 done
    StrCmp $0 $2 copy done
  flush:
    System::Call 'kernel32::FlushFileBuffers(p R9) i .R6'
    Goto done
  unrecorded:
    ; This handle still holds the exclusive file returned by CREATE_NEW.
    System::Call 'ntdll::NtSetInformationFile(p R9, *l 0, *i 1, i 1, i 13)'
  done:
    ${If} $R7 != 0
      System::Free $R7
    ${EndIf}
    ${If} $R9 != -1
      System::Call 'kernel32::CloseHandle(p R9)'
    ${EndIf}
    ${If} $R8 != -1
      System::Call 'kernel32::CloseHandle(p R8)'
    ${EndIf}
    StrCmp $R6 0 failed
    ClearErrors
    Return
  failed:
    SetErrors
FunctionEnd

; 0 marks a borrowed file. S names a reserved stage, P a possible move,
; and I a completed move with the index read at the final path.
!macro XpNativePlace name record pin payload changed
  !insertmacro XpNativeMember ${name} ${record}
  StrCpy $XpNativeId "${pin}"
  Call XpNativeCheckFile
  IfErrors failed
  StrCpy $R0 $XpNativeFile
  Call XpNativeIdentity
  ${If} $R1 == ""
    StrCpy $R0 "$XpNativeFile.WKN"
    Call XpNativeIdentity
    StrCpy $R5 $XpNativeReceipt 1
    ${If} $R1 != ""
    ${AndIf} $R5 == "S"
      Call XpNativeTakeFile
      IfErrors failed
      StrCpy $R1 ""
    ${EndIf}
    StrCpy ${changed} 1
    ${If} $R1 == ""
      ClearErrors
      File "/oname=$PLUGINSDIR\${name}.SYS" "${payload}"
      IfErrors failed
      StrCpy $R0 "$PLUGINSDIR\${name}.SYS"
      Call Ndis620Identity
      StrCmpS $R1 $XpNativeId 0 failed
      Call XpNativeStage
      IfErrors failed
    ${EndIf}
    StrCpy $R0 "$XpNativeFile.WKN"
    Call XpNativeIdentity
    StrCmpS $R1 $XpNativeId 0 failed
    StrCmpS $XpNativeFileId $XpNativeReceiptId 0 failed
    WriteRegStr HKLM "${ARP}" "$XpNativeRecord" "P:$XpNativeId|$XpNativeReceiptId"
    IfErrors failed
    !insertmacro Ndis620FlushRecord
    IfErrors failed
    StrCpy $0 0
    System::Call 'kernel32::MoveFileExA(t "$XpNativeFile.WKN", t "$XpNativeFile", i 8) i .r0'
    StrCmp $0 0 failed
    StrCpy $R0 $XpNativeFile
    Call XpNativeIdentity
    StrCpy $R5 P
    StrCpy $XpNativeReceiptHash $XpNativeId
    Call XpNativeMovedFile
    IfErrors failed
    WriteRegStr HKLM "${ARP}" "$XpNativeRecord" "I:$XpNativeId|$XpNativeFileId"
  ${Else}
    StrCmpS $R1 $XpNativeId 0 failed
    ClearErrors
    StrCpy $R5 $XpNativeReceipt 1
    ${If} $R5 == "P"
      StrCpy ${changed} 1
      Call XpNativeMovedFile
      IfErrors failed
      WriteRegStr HKLM "${ARP}" "$XpNativeRecord" "I:$XpNativeId|$XpNativeFileId"
    ${ElseIf} $XpNativeReceipt == 0
      WriteRegStr HKLM "${ARP}" "$XpNativeRecord" "0"
    ${EndIf}
  ${EndIf}
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
!macroend

; $1 receives a GUID string that is safe to pass as a switch value.
Function XpNativeGuid
  System::Alloc 16
  Pop $R4
  StrCmp $R4 0 failed
  StrCpy $1 -1
  System::Call 'ole32::CoCreateGuid(p R4) i .r1'
  StrCpy $0 0
  ${If} $1 == 0
    System::Call 'ole32::StringFromGUID2(p R4, w .r1, i 39) i .r0'
  ${EndIf}
  System::Free $R4
  StrCmp $0 39 0 failed
  ClearErrors
  Return
  failed:
    SetErrors
FunctionEnd

; A unique display name identifies the SCM registration after interruption.
Function XpNativeJournalService
  Call XpNativeGuid
  IfErrors failed
  StrCpy $XpNativeServiceTag "RDC WinWDM KMDF for NDIS 6.20 $1"
  WriteRegStr HKLM "${ARP}" "Ndis620KmdfServiceTag" "$XpNativeServiceTag"
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  Return
  failed:
    SetErrors
FunctionEnd

Function XpNativeInstall
  ClearErrors
  !insertmacro XpNativePlatform
  StrCmp $XpChildNdis 1 0 done
  StrCmp $XpChildRun 1 0 done
  Call XpNativeAcquire
  IfErrors failed
  Call XpNativeCheck
  IfErrors failed
  InitPluginsDir
  !insertmacro XpNativePlace WDFLDR Loader "${XP_NATIVE_LOADER_ID}" "${KMDF_OWN_X86_LOADER}" $XpNativeNewLoader
  !insertmacro XpNativePlace WDF01000 Core "${XP_NATIVE_CORE_ID}" "${KMDF_OWN_X86_LIBRARY}" $XpNativeNewCore
  Call XpNativeOpenService
  IfErrors failed
  ${If} $XpNativeService == 0
    Call XpNativeJournalService
    IfErrors failed
    StrCpy $0 0
    System::Call 'advapi32::CreateServiceA(p $XpNativeScm, t "WkWdf01000", t "$XpNativeServiceTag", i 0x10005, i 1, i 3, i 1, t "${XP_KMDF_PATH}", p 0, p 0, p 0, p 0, p 0) p .r0'
    ${If} $0 == 0
      !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfServiceTag" failed
      !insertmacro Ndis620FlushRecord
      Goto failed
    ${EndIf}
    StrCpy $XpNativeService $0
    StrCpy $XpNativeNewService 1
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Ndis620KmdfService" 1
    IfErrors failed
    !insertmacro Ndis620FlushRecord
    IfErrors failed
    StrCpy $2 5
    System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${XP_KMDF_KEY}", i 0, i 1, *p .r3) i .r2'
    StrCmp $2 0 0 failed
    System::Call 'advapi32::RegFlushKey(p r3) i .r2'
    System::Call 'advapi32::RegCloseKey(p r3)'
    StrCmp $2 0 0 failed
  ${Else}
    Call XpNativeReadServiceTag
    IfErrors failed
    ${If} $XpNativeServiceTag != ""
    ${AndIf} $XpNativeServiceTag == $XpNativeServiceDisplay
      WriteRegDWORD HKLM "${ARP}" "Ndis620KmdfService" 1
    ${Else}
      !insertmacro DeleteKitValue "${ARP}" "Ndis620KmdfServiceTag" failed
      WriteRegDWORD HKLM "${ARP}" "Ndis620KmdfService" 0
    ${EndIf}
  ${EndIf}
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
  Call XpNativeCloseService
  Call XpNativeRelease
  SetRebootFlag true
  done:
    ClearErrors
    Return
  failed:
    Call XpNativeCloseService
    Call XpNativeRelease
    SetErrors
FunctionEnd

Function XpNativeUndo
  ${If} $XpNativeNewLoader == ""
  ${AndIf} $XpNativeNewCore == ""
  ${AndIf} $XpNativeNewService == ""
    Return
  ${EndIf}
  StrCpy $XpNativeResult "another framework or NDIS Setup operation is in progress"
  Call XpNativeAcquire
  IfErrors kept
  Call XpNativeRemovalGuard
  IfErrors kept
  StrCpy $XpNativeResult "an owned framework file or registration could not be removed"
  ${If} $XpNativeNewService == 1
    Call XpNativeTakeService
    IfErrors kept
    StrCpy $XpNativeNewService ""
  ${EndIf}
  Call XpNativeProviderOwnedOrAbsent
  IfErrors kept
  ${If} $XpNativeNewCore == 1
    !insertmacro XpNativeMember WDF01000 Core
    Call XpNativeTakeFile
    IfErrors kept
    StrCpy $XpNativeNewCore ""
  ${EndIf}
  ${If} $XpNativeNewLoader == 1
    !insertmacro XpNativeMember WDFLDR Loader
    Call XpNativeTakeFile
    IfErrors kept
    StrCpy $XpNativeNewLoader ""
  ${EndIf}
  !insertmacro Ndis620FlushRecord
  Call XpNativeRelease
  Return
  kept:
    Call XpNativeRelease
    Push "Setup kept native KMDF after failure because $XpNativeResult. The Desktop ownership record is available for retry."
    Call AppendSetupLog
FunctionEnd

Function XpNativeRemoveChild
  Call XpNativeLayerState
  StrCmp $XpNativeLayer 2 done
  StrCmp $XpNativeLayer 0 0 failed
  Call ExtractXpChild
  IfErrors failed
  ExecWait '"$PLUGINSDIR\WPA\SETUP.EXE" /S /WKN6UNINSTALL' $0
  IfErrors failed
  StrCmp $0 0 0 failed
  Call XpNativeLayerState
  StrCmp $XpNativeLayer 2 done
  failed:
    SetErrors
    Return
  done:
    ClearErrors
FunctionEnd

Function XpNativeMaintenance
  !insertmacro XpNativePlatform
  StrCmp $Maintenance 1 0 done
  ${If} ${Silent}
    StrCmp $RemoveNdisRequested 1 0 done
  ${ElseIf} $XpChildNdis == 1
  ${AndIf} ${SectionIsSelected} ${SecWpa}
    Return
  ${EndIf}
  Call XpNativeRemoveChild
  IfErrors blocked
  Call XpNativeRemove
  done:
    Return
  blocked:
    Push "Setup kept native KMDF because NDIS 6.20 removal did not finish."
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "Remove converted network adapters and finish removing NDIS 6.20, then run Setup again." /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd
