; Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
; SPDX-License-Identifier: GPL-2.0-or-later

; The child also instantiates the orphan cleanup pass. DESKTOP only
; needs the read-only service and instance guard.
!macro Wkn6ServiceFunctions prefix clean final away
Function ${prefix}Wkn6ImageIdentity
  StrCpy $R1 ""
  StrCpy $0 -1
  StrCpy $1 5
  System::Call 'kernel32::CreateFileA(t R0, i 0x80, i 7, p 0, i 3, i 0, p 0) p .r0 ?e'
  Pop $1
  ${If} $0 == -1
    StrCmp $1 2 image_id_done
    StrCmp $1 3 image_id_done
    Goto image_id_failed
  ${EndIf}
  Push $0
  Push 0
  Call ${prefix}Wkn6ReadImageId
  Pop $R1
  System::Call 'kernel32::CloseHandle(p r0)'
  StrCmp $R1 "" 0 image_id_done
  image_id_failed:
    StrCpy $R1 "?"
  image_id_done:
FunctionEnd

!if "${clean}" == "0"
!ifndef WKN6_NATIVE_INSTANCE_VARS
!define WKN6_NATIVE_INSTANCE_VARS
Var Wkn6PresentOnly
Var Wkn6InstanceData
!endif
; Native framework ownership requires a plain file with one link.
Function ${prefix}Wkn6HeldImageId
  Push 1
  Call ${prefix}Wkn6ReadImageId
FunctionEnd
!endif

; Replace the file handle and plain-file flag on the stack with
; "volume:indexHigh:indexLow", or "" on failure.
Function ${prefix}Wkn6ReadImageId
  Exch $2
  Exch
  Exch $0
  Push $1
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  StrCpy $7 ""
  System::Alloc 52
  Pop $1
  StrCmp $1 0 done
  StrCpy $6 0
  System::Call 'kernel32::GetFileInformationByHandle(p r0, p r1) i .r6'
  StrCmp $6 0 free
  ; BY_HANDLE_FILE_INFORMATION (Winbase.h).
  System::Call '*$1(i .r6, i, i, i, i, i, i, i .r3, i, i, i .r0, i .r4, i .r5)'
  ${If} $2 == 1
    IntOp $6 $6 & 0x410
    StrCmp $6 0 0 free
    StrCmp $0 1 0 free
    ${If} $4 == 0
    ${AndIf} $5 == 0
      Goto free
    ${EndIf}
  ${EndIf}
  StrCpy $7 "$3:$4:$5"
  free:
    System::Free $1
  done:
    StrCpy $2 $7
    Pop $7
    Pop $6
    Pop $5
    Pop $4
    Pop $3
    Pop $1
    Pop $0
    Exch $2
FunctionEnd

; $R0 is a loader leaf. Windows loads one image file for one service,
; so each converted package has its own 8.3 loader (record 0117, question 916).
Function ${prefix}Wkn6LoaderLeaf
  StrLen $0 $R0
  StrCmp $0 12 0 loader_leaf_invalid
  StrCpy $0 $R0 2
  StrCmp $0 "W6" 0 loader_leaf_invalid
  StrCpy $0 $R0 4 8
  StrCmp $0 ".SYS" 0 loader_leaf_invalid
  StrCpy $0 2
  loader_leaf_next:
    StrCmp $0 8 loader_leaf_valid
    StrCpy $1 $R0 1 $0
    StrCpy $2 0
    loader_leaf_digit:
      StrCpy $3 "0123456789ABCDEFGHIJKLMNOPQRSTUV" 1 $2
      StrCmp $3 "" loader_leaf_invalid
      StrCmp $1 $3 loader_leaf_advance
      IntOp $2 $2 + 1
      Goto loader_leaf_digit
    loader_leaf_advance:
    IntOp $0 $0 + 1
    Goto loader_leaf_next
  loader_leaf_valid:
    ClearErrors
    Return
  loader_leaf_invalid:
    SetErrors
FunctionEnd

; Normalize the registry's driver path into a local Win32 path, then read
; the identity. An ambiguous path or an unreadable query blocks removal.
; $6 is the path read from ImagePath, $R4/$R5 the final/away identities.
; $8 identifies a match so the caller can check the service's instances.
Function ${prefix}Wkn6CheckServicePath
  StrCpy $8 ""
  StrCpy $R0 $6 1
  ${If} $R0 == '$\"'
    StrCpy $R0 $6 1 -1
    StrCmp $R0 '$\"' 0 service_path_blocked
    StrCpy $6 $6 -1 1
  ${EndIf}
  StrCmp $6 "" service_path_blocked
  StrCpy $0 0
  System::Call 'kernel32::ExpandEnvironmentStringsA(t r6, t .r7, i ${NSIS_MAX_STRLEN}) i .r0'
  IntCmp $0 0 service_path_blocked
  IntCmp $0 ${NSIS_MAX_STRLEN} 0 0 service_path_blocked
  StrCpy $6 ""
  path_slashes:
    StrCpy $R0 $7 1
    StrCmp $R0 "" path_slashes_done
    StrCpy $7 $7 "" 1
    StrCmp $R0 "/" 0 +2
      StrCpy $R0 "\"
    StrCpy $6 "$6$R0"
    Goto path_slashes
  path_slashes_done:
  StrCpy $7 $6
  StrCpy $R0 $7 12
  ${If} $R0 == "\SystemRoot\"
    StrCpy $7 $7 "" 12
    StrCpy $7 "$WINDIR\$7"
  ${EndIf}
  StrCpy $R0 $7 12
  ${If} $R0 == "\DosDevices\"
    StrCpy $7 $7 "" 12
    StrCpy $7 "\??\$7"
  ${EndIf}
  StrCpy $R0 $7 4
  ${If} $R0 == "\??\"
    StrCpy $7 $7 "" 4
    StrCpy $7 "\\?\$7"
  ${EndIf}
  StrCpy $R0 $7 22
  ${If} $R0 == "\Device\HarddiskVolume"
    StrCpy $7 "\\?\GLOBALROOT$7"
  ${EndIf}

  ; Do not follow UNC, device or unexpanded environment paths.
  StrCpy $R0 $7 2
  ${If} $R0 == "\\"
    StrCpy $R0 $7 11
    StrCpy $0 $7 36
    StrCmp $R0 "\\?\Volume{" service_path_root
    StrCmp $0 "\\?\GLOBALROOT\Device\HarddiskVolume" service_path_root
    StrCpy $R0 $7 4
    StrCpy $0 $7 2 5
    StrCmp $R0 "\\?\" 0 service_path_blocked
    StrCmp $0 ":\" 0 service_path_blocked
    StrCpy $7 $7 "" 4
  ${EndIf}
  StrCpy $R0 $7 2 1
  ${If} $R0 != ":\"
    StrCpy $R0 $7 1
    ${If} $R0 == "\"
      StrCpy $R0 $WINDIR 2
      StrCpy $7 "$R0$7"
    ${Else}
      StrCpy $7 "$WINDIR\$7"
    ${EndIf}
  ${EndIf}
  service_path_root:
  StrCpy $0 0
  service_path_char:
    StrCpy $R0 $7 1 $0
    StrCmp $R0 "" service_path_leaf
    StrCmp $R0 "%" service_path_blocked
    StrCmp $R0 '$\"' service_path_blocked
    StrCmp $R0 "*" service_path_blocked
    IntOp $0 $0 + 1
    Goto service_path_char
  service_path_leaf:
  ; An unresolved registration for the conventional leaf can still bind
  ; when a parked driver is recovered or a later Setup places that file.
  StrCpy $R0 $7 9 -9
  StrCmp $R0 "\WKN6.SYS" service_path_match
  StrCpy $R0 $7 1 -13
  StrCmp $R0 "\" 0 service_path_identity
  StrCpy $R0 $7 12 -12
  Call ${prefix}Wkn6LoaderLeaf
  IfErrors service_path_identity
  Goto service_path_match
  service_path_identity:
  StrCpy $R0 $7
  Call ${prefix}Wkn6ImageIdentity
  StrCmp $R1 "?" service_path_blocked
  StrCmp $R1 "" service_path_clear
  StrCmp $R1 $R4 service_path_match
  StrCmp $R1 $R5 0 service_path_clear
  service_path_match:
  StrCpy $8 "match"
  service_path_clear:
  ClearErrors
  Return
  service_path_blocked:
  SetErrors
FunctionEnd

; PnP may leave the service and an empty Enum key after device removal.
; Check the list even if Count is absent or zero. XP uses numbered values
; for instance IDs and keeps Count and NextInstance as bookkeeping.
; $R9 is the open service key and $R8 is the reusable UTF-16 buffer.
Function ${prefix}Wkn6CheckServiceInstances
!if "${clean}" == "0"
  StrCpy $Wkn6InstanceData 0
!endif
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p R9, w "Enum", i 0, i 1, *p .r5) i .r0'
  StrCmp $0 2 instances_clear
  StrCmp $0 0 0 instances_failed
!if "${clean}" == "0"
  ${If} $Wkn6PresentOnly == 1
    IntOp $0 ${NSIS_MAX_STRLEN} * 2
    System::Alloc $0
    Pop $Wkn6InstanceData
    StrCmp $Wkn6InstanceData 0 instances_close instances_list
  ${EndIf}
!endif
  StrCpy $0 5
  System::Call 'advapi32::RegQueryValueExW(p r5, w "Count", p 0, *i .r1, *i .r2, *i 4r3) i .r0'
  StrCmp $0 2 instances_list
  StrCmp $0 0 0 instances_close
  StrCmp $1 4 0 instances_close
  StrCmp $3 4 0 instances_close
  StrCmp $2 0 0 instances_close
  instances_list:
  StrCpy $4 0
  instances_next:
    StrCpy $0 5
!if "${clean}" == "0"
    ${If} $Wkn6PresentOnly == 1
      IntOp $3 ${NSIS_MAX_STRLEN} * 2
      System::Call 'advapi32::RegEnumValueW(p r5, i r4, p R8, *i ${NSIS_MAX_STRLEN}, p 0, *i .r1, p $Wkn6InstanceData, *i r3 r3) i .r0'
    ${Else}
!endif
      System::Call 'advapi32::RegEnumValueW(p r5, i r4, p R8, *i ${NSIS_MAX_STRLEN}, p 0, p 0, p 0, p 0) i .r0'
!if "${clean}" == "0"
    ${EndIf}
!endif
    StrCmp $0 259 instances_empty
    StrCmp $0 0 0 instances_close
    System::Call 'kernel32::lstrcmpiW(p R8, w "Count") i .r0'
    StrCmp $0 0 instances_metadata
    System::Call 'kernel32::lstrcmpiW(p R8, w "NextInstance") i .r0'
    StrCmp $0 0 instances_metadata
!if "${clean}" == "0"
    StrCmp $Wkn6PresentOnly 1 0 instances_close
    StrCmp $1 1 0 instances_close ; REG_SZ
    IntCmpU $3 4 0 instances_close
    IntOp $0 $3 & 1
    StrCmp $0 0 0 instances_close
    IntOp $0 $3 - 2
    IntOp $0 $Wkn6InstanceData + $0
    System::Call '*$0(&i2 .r0)'
    StrCmp $0 0 0 instances_close
    System::Call 'kernel32::lstrlenW(p $Wkn6InstanceData) i .r0'
    IntOp $0 $0 * 2
    IntOp $0 $0 + 2
    StrCmp $0 $3 0 instances_close
    ; CM_LOCATE_DEVNODE_NORMAL finds only devices in the current tree.
    StrCpy $0 -1
    System::Call 'cfgmgr32::CM_Locate_DevNodeW(*i .r2, p $Wkn6InstanceData, i 0) i .r0'
    IntCmp $0 0x0D instances_metadata ; CR_NO_SUCH_DEVNODE
!endif
    Goto instances_close
    instances_metadata:
    IntOp $4 $4 + 1
    Goto instances_next
  instances_empty:
!if "${clean}" == "0"
    ${If} $Wkn6InstanceData != 0
      System::Free $Wkn6InstanceData
    ${EndIf}
!endif
    System::Call 'advapi32::RegCloseKey(p r5)'
  instances_clear:
    ClearErrors
    Return
  instances_close:
!if "${clean}" == "0"
    ${If} $Wkn6InstanceData != 0
      System::Free $Wkn6InstanceData
    ${EndIf}
!endif
    System::Call 'advapi32::RegCloseKey(p r5)'
  instances_failed:
    SetErrors
FunctionEnd

!if "${clean}" == "0"
; A loaded client or a client with a present device still needs KMDF.
; The WKN6 carrier is checked separately by the instance guard.
Function ${prefix}Wkn6CheckFrameworkDependency
  System::Call 'kernel32::lstrcmpiW(p R7, w "WKN6") i .r0'
  StrCmp $0 0 clear
  ; The caller has separately verified this provider's ownership.
  System::Call 'kernel32::lstrcmpiW(p R7, w "WkWdf01000") i .r0'
  StrCmp $0 0 clear
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p R9, w "Wdf", i 0, i 1, *p .r5) i .r0'
  StrCmp $0 0 present
  StrCmp $0 2 0 blocked
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p R9, w "Parameters\Wdf", i 0, i 1, *p .r5) i .r0'
  StrCmp $0 0 present
  StrCmp $0 2 clear blocked
  present:
    System::Call 'advapi32::RegCloseKey(p r5)'
    Call ${prefix}Wkn6FrameworkServiceStopped
    IfErrors blocked
    StrCpy $Wkn6PresentOnly 1
    Call ${prefix}Wkn6CheckServiceInstances
    StrCpy $Wkn6PresentOnly 0
    Return
  blocked:
    SetErrors
    Return
  clear:
    ClearErrors
FunctionEnd

; An active non-PnP driver can have no device instances.
Function ${prefix}Wkn6FrameworkServiceStopped
  StrCpy $0 0
  System::Call 'advapi32::OpenSCManagerW(p 0, p 0, i 1) p .r0'
  StrCmp $0 0 blocked
  StrCpy $1 0
  System::Call 'advapi32::OpenServiceW(p r0, p R7, i 4) p .r1 ?e'
  Pop $2
  System::Call 'advapi32::CloseServiceHandle(p r0)'
  ${If} $1 == 0
    StrCmp $2 1060 clear blocked ; ERROR_SERVICE_DOES_NOT_EXIST
  ${EndIf}
  System::Alloc 28
  Pop $3
  ${If} $3 == 0
    System::Call 'advapi32::CloseServiceHandle(p r1)'
    Goto blocked
  ${EndIf}
  StrCpy $0 0
  System::Call 'advapi32::QueryServiceStatus(p r1, p r3) i .r0'
  ${If} $0 != 0
    ; SERVICE_STATUS starts with the service type and current state.
    System::Call '*$3(i, i .r2)'
  ${EndIf}
  System::Free $3
  System::Call 'advapi32::CloseServiceHandle(p r1)'
  StrCmp $0 0 blocked
  StrCmp $2 1 clear ; SERVICE_STOPPED
  blocked:
    SetErrors
    Return
  clear:
    ClearErrors
FunctionEnd
!endif

; Enumerate registered kernel and file-system drivers, without filtering
; by their running state. Keep service names as UTF-16 throughout the
; enumeration. A driver without ImagePath uses its service name as a leaf.
Function ${prefix}Wkn6ServiceGuard
  StrCpy $Wkn6Cleaning 0
  Call ${prefix}Wkn6ScanServices
FunctionEnd

!if "${clean}" == "1"
Function ${prefix}Wkn6CleanOrphans
  StrCpy $Wkn6Cleaning 1
  Call ${prefix}Wkn6ScanServices
FunctionEnd

!endif
Function ${prefix}Wkn6ScanServices
  StrCpy $R0 "${final}"
  Call ${prefix}Wkn6ImageIdentity
  StrCmp $R1 "?" service_guard_failed
  StrCpy $R4 $R1
  StrCpy $R0 "${away}"
  Call ${prefix}Wkn6ImageIdentity
  StrCmp $R1 "?" service_guard_failed
  StrCpy $R5 $R1
  StrCpy $R6 0
  StrCpy $R7 0
  StrCpy $R8 0
  StrCpy $R9 0
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p 0x80000002, w "${WKN6_SERVICES}", i 0, i 9, *p .R6) i .r0'
  StrCmp $0 0 0 service_guard_failed
  System::Alloc 512
  Pop $R7
  StrCmp $R7 0 service_guard_cleanup
  ; ImagePath uses a second buffer so that a missing value can use the
  ; original UTF-16 service name. Both reads include the terminating NUL.
  IntOp $0 ${NSIS_MAX_STRLEN} * 2
  System::Alloc $0
  Pop $R8
  StrCmp $R8 0 service_guard_cleanup
  StrCpy $9 0
  ${If} $Wkn6Cleaning == 1
    ; Walk backwards because DeleteService can remove the current key.
    StrCpy $0 5
    System::Call 'advapi32::RegQueryInfoKeyW(p R6, p 0, p 0, p 0, *i .r9, p 0, p 0, p 0, p 0, p 0, p 0, p 0) i .r0'
    StrCmp $0 0 0 service_guard_cleanup
    IntOp $9 $9 - 1
  ${EndIf}
  service_guard_next:
    IntCmp $9 -1 service_guard_clear service_guard_cleanup
    StrCpy $7 ""
    StrCpy $0 5
    System::Call 'advapi32::RegEnumKeyExW(p R6, i r9, p R7, *i 256, p 0, p 0, p 0, p 0) i .r0'
    ${If} $0 == 259
      StrCmp $Wkn6Cleaning 1 service_guard_cleanup service_guard_clear
    ${EndIf}
    StrCmp $0 0 0 service_guard_cleanup
    StrCpy $0 5
    System::Call 'advapi32::RegOpenKeyExW(p R6, p R7, i 0, i 1, *p .R9) i .r0'
    StrCmp $0 0 0 service_guard_cleanup
!if "${clean}" == "0"
    Call ${prefix}Wkn6CheckFrameworkDependency
    IfErrors service_guard_cleanup
!endif
    StrCpy $0 5
    System::Call 'advapi32::RegQueryValueExW(p R9, w "Type", p 0, *i .r1, *i .r2, *i 4r3) i .r0'
    StrCmp $0 2 service_guard_skip
    StrCmp $0 0 0 service_guard_cleanup
    StrCmp $1 4 0 service_guard_cleanup
    StrCmp $3 4 0 service_guard_cleanup
    IntOp $2 $2 & 3
    StrCmp $2 0 service_guard_skip
    IntOp $2 ${NSIS_MAX_STRLEN} * 2
    StrCpy $0 5
    System::Call 'advapi32::RegQueryValueExW(p R9, w "ImagePath", p 0, *i .r1, p R8, *i r2 r2) i .r0'
    ${If} $0 == 2
      System::Call 'kernel32::lstrcmpiW(p R7, w "WKN6") i .r0'
      StrCmp $0 0 service_guard_instances service_guard_skip
    ${EndIf}
    StrCmp $0 0 0 service_guard_cleanup
    StrCmp $1 1 +2
      StrCmp $1 2 0 service_guard_cleanup
    IntCmp $2 4 0 service_guard_cleanup
    IntOp $1 $2 & 1
    StrCmp $1 0 0 service_guard_cleanup
    ; Validate the NUL before any Windows API sees this as a string.
    IntOp $1 $2 - 2
    IntOp $1 $R8 + $1
    System::Call '*$1(&i2 .r0)'
    StrCmp $0 0 0 service_guard_cleanup
    System::Call 'kernel32::lstrlenW(p R8) i .r0'
    IntOp $0 $0 * 2
    IntOp $0 $0 + 2
    StrCmp $0 $2 0 service_guard_cleanup
    StrCpy $0 0
    StrCpy $1 1
    ; Refuse lossy conversion in ANSI Setup. It might hide a service
    ; reference or cause an unrelated path to be opened.
    System::Call 'kernel32::WideCharToMultiByte(i 0, i 0x400, p R8, i -1, t .r6, i ${NSIS_MAX_STRLEN}, p 0, *i .r1) i .r0'
    StrCmp $0 0 service_guard_cleanup
    StrCmp $1 0 0 service_guard_cleanup
    Call ${prefix}Wkn6CheckServicePath
    IfErrors service_guard_cleanup
    StrCmp $8 "match" 0 service_guard_skip
    service_guard_instances:
    Call ${prefix}Wkn6CheckServiceInstances
    IfErrors service_guard_cleanup
!if "${clean}" == "1"
    ${If} $Wkn6Cleaning == 1
      Call ${prefix}Wkn6CleanOrphan
      IfErrors service_guard_cleanup
    ${EndIf}
!endif
    service_guard_skip:
    ${If} $R9 != 0
      System::Call 'advapi32::RegCloseKey(p R9)'
      StrCpy $R9 0
    ${EndIf}
    ${If} $Wkn6Cleaning == 1
      IntOp $9 $9 - 1
    ${Else}
      IntOp $9 $9 + 1
    ${EndIf}
    Goto service_guard_next
  service_guard_clear:
    StrCpy $9 "clear"
    Goto service_guard_close
  service_guard_cleanup:
    StrCpy $9 ""
  service_guard_close:
    ${If} $R9 != 0
      System::Call 'advapi32::RegCloseKey(p R9)'
    ${EndIf}
    ${If} $R8 != 0
      System::Free $R8
    ${EndIf}
    ${If} $R7 != 0
      System::Free $R7
    ${EndIf}
    System::Call 'advapi32::RegCloseKey(p R6)'
    StrCmp $9 "clear" 0 service_guard_failed
    ClearErrors
    Return
  service_guard_failed:
    SetErrors
FunctionEnd

!macroend
