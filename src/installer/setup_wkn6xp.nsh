; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!define WKN6_ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitNdis620"
!define WKN6_SERVICES "SYSTEM\CurrentControlSet\Services"
!define WKN6_EVENTS "${WKN6_SERVICES}\EventLog\System"
!define WKN6_HOST "${WKN6_SERVICES}\WDMHOST"
!define WKN6_KMDF_LIBRARY "${WKN6_SERVICES}\WkWdf01000"
!define WKN6_KMDF_VERSION "SYSTEM\CurrentControlSet\Control\WkWdf\Kmdf\KmdfLibrary\Versions\1"
!define WKN6_UNINSTALLER "$Wkn6UninstallDir\WKN6UN.EXE"
!define WKN6_UNINSTALL_COMMAND '$\"${WKN6_UNINSTALLER}$\" /WKN6UNINSTALL'

!define NDIS620_FINAL_DIR "$Wkn6SystemDir\drivers"
!define NDIS620_FINAL "${NDIS620_FINAL_DIR}\WKN6.SYS"
!define NDIS620_STAGED "${NDIS620_FINAL_DIR}\WKN6.NEW"
!define NDIS620_AWAY "${NDIS620_FINAL_DIR}\WKN6.OLD"
Var Wkn6SystemDir
Var Wkn6UninstallDir
Var Wkn6Target
Var Wkn6PayloadId
Var Wkn6LoaderId
Var Wkn6CoreId
Var Wkn6QueryAccess
Var Wkn6SetAccess
Var Wkn6FlushAccess
Var Wkn6NativeFs

; The x86 rows pin the native KMDF pair. The x64 row uses the own owner.
!macro Wkn6Payloads action
!ifdef WITH_WKN6XP
  !insertmacro ${action} xp "${WKN6_XP_IMAGE}" "${WKN6_XP_ID}" "${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"
!endif
!ifdef WITH_WKN62K
  !insertmacro ${action} w2k "${WKN6_2K_IMAGE}" "${WKN6_2K_ID}" "${WKN6_WDFLDR_ID}" "${WKN6_WDFCORE_ID}"
!endif
!ifdef WITH_WKN6X64
  !insertmacro ${action} x64 "${WKN6_X64_IMAGE}" "${WKN6_X64_ID}" "" ""
!endif
!macroend

!macro Wkn6SelectRow target image identity loader core
  ${If} $Wkn6Target == "${target}"
    StrCpy $Wkn6Available 1
    StrCpy $Wkn6PayloadId "${identity}"
    StrCpy $Wkn6LoaderId "${loader}"
    StrCpy $Wkn6CoreId "${core}"
  ${EndIf}
!macroend

!macro Wkn6ExtractRow target image identity loader core
  ${If} $Wkn6Target == "${target}"
    File "/oname=$Ndis620Stage" "${image}"
  ${EndIf}
!macroend

!define NDIS620_PAYLOAD_ID "$Wkn6PayloadId"
!define KIT_QUERY_ACCESS "$Wkn6QueryAccess"
!define KIT_SET_ACCESS "$Wkn6SetAccess"
!define KIT_FLUSH_ACCESS "$Wkn6FlushAccess"
!define ARP "${WKN6_ARP}"
!include "setup_ndis620.nsh"
!undef ARP
!include "setup_sha256.nsh"
!insertmacro KmdfSha256Function ""
!insertmacro KmdfSha256Function "un."

Var Wkn6Available
Var Wkn6Run
Var Wkn6Uninstall
Var Wkn6Value
Var Wkn6WasOwned
Var Wkn6HostPresent
Var Wkn6LevelTouched
Var Wkn6UninstallId
Var Wkn6NewUninstallId
Var Wkn6UninstallStage
Var Wkn6NewRegistration
Var Wkn6PublishedUninstaller
Var Wkn6RemovalMessage
Var Wkn6Cleaning
Var Wkn6Orphan
Var Wkn6OrphanLoader
Var Wkn6ReferenceLeaf
Var Wkn6OrphanFailure
Var Wkn6OrphanPending
Var Wkn6Reboot
Var Wkn6Deferred

; SYSTEM_INFO in the Win32 SDK has 36 bytes on x86. Windows 2000 calls
; GetSystemInfo; the XP family needs GetNativeSystemInfo under WOW64.
!macro Wkn6Platform prefix
Function ${prefix}Wkn6Platform
  Push $0
  Push $1
  Push $2
  StrCpy $Wkn6Target ""
  ReadRegStr $0 HKLM "Software\Microsoft\Windows NT\CurrentVersion" "CurrentVersion"
  StrCmp $0 "5.0" version_ok
  StrCmp $0 "5.1" version_ok
  StrCmp $0 "5.2" 0 target_done
  version_ok:
  System::Alloc 36
  Pop $1
  StrCmp $1 0 target_done
  System::Call '*$1(&i2 -1)'
  ${If} $0 == "5.0"
    System::Call 'kernel32::GetSystemInfo(p r1)'
  ${Else}
    System::Call 'kernel32::GetNativeSystemInfo(p r1)'
  ${EndIf}
  System::Call '*$1(&i2 .r2)'
  System::Free $1
  ; The rows go by version and native architecture alone, any service pack
  ; (maintainers). Server 2003 x86 takes the XP x86 row: the same route C
  ; image, whose imports are held to both systems.
  ${If} $2 == 0
  ${AndIf} $0 == "5.1"
    StrCpy $Wkn6Target "xp"
  ${ElseIf} $2 == 0
  ${AndIf} $0 == "5.2"
    StrCpy $Wkn6Target "xp"
  ${ElseIf} $2 == 0
  ${AndIf} $0 == "5.0"
    StrCpy $Wkn6Target "w2k"
  ${ElseIf} $2 == 9
  ${AndIf} $0 == "5.2"
    StrCpy $Wkn6Target "x64"
  ${EndIf}
  target_done:
  ClearErrors
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

; KEY_WOW64_64KEY for direct registry APIs; SetRegView for NSIS commands.
; Keep the x64 uninstaller in the Windows directory so its NSIS bootstrap
; can copy itself to TEMP before un.onInit sets the WOW64 context.
Function ${prefix}Wkn6Enter
  StrCpy $Wkn6SystemDir "$SYSDIR"
  StrCpy $Wkn6UninstallDir "$SYSDIR"
  StrCpy $Wkn6QueryAccess 1
  StrCpy $Wkn6SetAccess 2
  StrCpy $Wkn6FlushAccess 3
  StrCpy $Wkn6NativeFs ""
  ClearErrors
  StrCmp $Wkn6Target "x64" 0 enter_done
  Push $0
  Push $1
  StrCpy $0 0
  System::Call 'kernel32::Wow64DisableWow64FsRedirection(*p .r1) i .r0'
  StrCmp $0 0 enter_failed
  StrCpy $Wkn6NativeFs $1
  Pop $1
  Pop $0
  SetRegView 64
  StrCpy $Wkn6SystemDir "$WINDIR\System32"
  StrCpy $Wkn6UninstallDir "$WINDIR"
  StrCpy $Wkn6QueryAccess 0x101
  StrCpy $Wkn6SetAccess 0x102
  StrCpy $Wkn6FlushAccess 0x103
  Goto enter_done
  enter_failed:
    Pop $1
    Pop $0
    SetErrors
  enter_done:
FunctionEnd

Function ${prefix}Wkn6Leave
  StrCmp $Wkn6NativeFs "" leave_done
  System::Call 'kernel32::Wow64RevertWow64FsRedirection(p $Wkn6NativeFs)'
  SetRegView lastused
  StrCpy $Wkn6NativeFs ""
  leave_done:
FunctionEnd
!macroend
!insertmacro Wkn6Platform ""
!insertmacro Wkn6Platform "un."

Function Wkn6Target
  Call Wkn6Platform
  StrCpy $Wkn6Available 0
  !insertmacro Wkn6Payloads Wkn6SelectRow
FunctionEnd

!macro Wkn6Registry prefix
; This optional token limits embedded rollback to the child's own install.
Function ${prefix}Wkn6ReadRun
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/WKN6RUN=" $Wkn6Run
  IfErrors absent
  StrLen $0 $Wkn6Run
  StrCmp $0 38 0 invalid
  StrCpy $0 $Wkn6Run 1
  StrCmp $0 "{" 0 invalid
  StrCpy $0 $Wkn6Run 1 -1
  StrCmp $0 "}" 0 invalid
  System::Alloc 16
  Pop $1
  StrCmp $1 0 invalid
  StrCpy $0 -1
  System::Call 'ole32::CLSIDFromString(w "$Wkn6Run", p r1) i .r0'
  System::Free $1
  StrCmp $0 0 valid invalid
  absent:
    StrCpy $Wkn6Run ""
  valid:
    ClearErrors
    Return
  invalid:
    SetErrors
FunctionEnd

Function ${prefix}Wkn6Lock
  ClearErrors
  StrCpy $0 0
  System::Call 'kernel32::SetLastError(i 0)'
  System::Call 'kernel32::CreateMutexA(p 0, i 0, t "Global\WdmKitNdis620") p .r0 ?e'
  Pop $1
  StrCmp $0 0 locked
  StrCmp $1 183 already_open
  ClearErrors
  Return
  already_open:
  System::Call 'kernel32::CloseHandle(p r0)'
  locked:
  SetErrors
FunctionEnd

; Read the level, reporting absent and invalid separately. Check SCM as well
; as the registry, since a newly created registration may be visible in only
; one of them. A configuration key can have just the level and no subkeys.
; The level may be 6.0, 6.1 or 6.20: HOSTCTL ndis6 version lowers it in place.
Function ${prefix}Wkn6ReadLevel
  StrCpy $Wkn6Value ""
  StrCpy $Wkn6WasOwned ""
  StrCpy $Wkn6HostPresent 0
  !insertmacro Ndis620ReadValue DWORD $Wkn6WasOwned "${WKN6_ARP}" "NdisLevelOwned" level_failed
  StrCmp $2 0 level_marker_present
  StrCmp $2 2 0 level_failed
  Goto level_scm
  level_marker_present:
  StrCmp $Wkn6WasOwned 1 0 level_failed
  level_scm:
  StrCpy $0 0
  System::Call 'advapi32::OpenSCManagerA(p 0, p 0, i 1) p .r0'
  StrCmp $0 0 level_failed
  StrCpy $2 5
  StrCpy $1 0
  System::Call 'advapi32::OpenServiceA(p r0, t "WDMHOST", i 1) p .r1 ?e'
  Pop $2
  System::Call 'advapi32::CloseServiceHandle(p r0)'
  ${If} $1 != 0
    System::Call 'advapi32::CloseServiceHandle(p r1)'
    Goto level_failed
  ${EndIf}
  StrCmp $2 1060 0 level_failed
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${WKN6_HOST}", i 0, i 1, *p .r3) i .r2'
  StrCmp $2 2 level_done
  StrCmp $2 0 0 level_failed
  StrCpy $Wkn6HostPresent 1
  StrCpy $7 $3
  StrCpy $2 5
  System::Call 'advapi32::RegQueryInfoKeyA(p r3, p 0, p 0, p 0, *i .r0, p 0, p 0, *i .r1, p 0, p 0, p 0, p 0) i .r2'
  ${If} $2 != 0
    StrCpy $2 13
    Goto level_close
  ${EndIf}
  ${If} $0 != 0
  ${OrIf} $1 > 1
    StrCpy $2 13
    Goto level_close
  ${EndIf}
  StrCpy $2 5
  !insertmacro Ndis620QueryDWORD "NdisMaxLevel"
  ${If} $2 == 0
    StrCpy $Wkn6Value $4
  ${ElseIf} $2 == 2
  ${AndIf} $1 != 0
    StrCpy $2 13
  ${EndIf}
  level_close:
  System::Call 'advapi32::RegCloseKey(p r7)'
  StrCmp $2 2 level_done
  StrCmp $2 0 0 level_failed
  IntCmp $Wkn6Value 0x614 level_done
  IntCmp $Wkn6Value 0x601 level_done
  IntCmp $Wkn6Value 0x600 level_done level_failed level_failed
  level_done:
  ClearErrors
  Return
  level_failed:
  SetErrors
FunctionEnd

; The only prior state an owned marker can represent is absence. An equal
; preexisting value without the marker stays foreign.
Function ${prefix}Wkn6UndoLevel
  Call ${prefix}Wkn6ReadLevel
  IfErrors undo_level_failed
  StrCmp $Wkn6WasOwned 1 0 undo_level_done
  ${If} $Wkn6HostPresent == 1
    !insertmacro DeleteKitValue "${WKN6_HOST}" "NdisMaxLevel" undo_level_failed
    !insertmacro Wkn6Flush "${WKN6_HOST}" undo_level_failed
  ${EndIf}
  !insertmacro DeleteKitValue "${WKN6_ARP}" "NdisLevelOwned" undo_level_failed
  !insertmacro Wkn6Flush "${WKN6_ARP}" undo_level_failed
  undo_level_done:
  ClearErrors
  Return
  undo_level_failed:
  SetErrors
FunctionEnd
!macroend

; A caller relying on a write must be able to open and flush its key.
!macro Wkn6Flush key failed
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${key}", i 0, i $Wkn6FlushAccess, *p .r3) i .r2'
  ${If} $2 == 0
    StrCpy $2 5
    System::Call 'advapi32::RegFlushKey(p r3) i .r2'
    System::Call 'advapi32::RegCloseKey(p r3)'
    StrCmp $2 0 0 ${failed}
  ${Else}
    Goto ${failed}
  ${EndIf}
!macroend
!insertmacro Wkn6Registry ""
!insertmacro Wkn6Registry "un."

Function Wkn6WriteLevel
  Call Wkn6ReadLevel
  IfErrors level_failed
  StrCmp $Wkn6Value "" 0 level_present
  StrCpy $Wkn6LevelTouched 1
  ClearErrors
  WriteRegDWORD HKLM "${WKN6_ARP}" "NdisLevelOwned" 1
  IfErrors level_failed
  !insertmacro Wkn6Flush "${WKN6_ARP}" level_failed
  ClearErrors
  WriteRegDWORD HKLM "${WKN6_HOST}" "NdisMaxLevel" 0x614
  IfErrors level_failed
  Goto level_flush
  level_present:
  ; A previous run can have recorded and written the level before its
  ; flush. Recheck durability when that run already owns the value.
  StrCmp $Wkn6WasOwned 1 0 level_done
  level_flush:
  !insertmacro Wkn6Flush "${WKN6_HOST}" level_failed
  level_done:
  ClearErrors
  Return
  level_failed:
  SetErrors
FunctionEnd

; Publish a retry path before placing a driver or changing the level.
; The uninstaller's identity comes from the copy written by this Setup.
Function Wkn6PrepareUninstaller
  StrCpy $Wkn6UninstallStage ""
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_ARP}" "RemovalDeferred" registration_failed
  StrCmp $2 2 0 registration_failed
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_ARP}" "RemovalReady" registration_failed
  StrCmp $2 2 0 registration_failed
  !insertmacro Ndis620ReadValue Str $R0 "${WKN6_ARP}" "UninstallString" registration_failed
  ${If} $2 == 0
    StrCmp $R0 "${WKN6_UNINSTALL_COMMAND}" 0 registration_failed
  ${ElseIf} $2 != 2
    Goto registration_failed
  ${EndIf}
  !insertmacro Ndis620ReadValue Str $Wkn6UninstallId "${WKN6_ARP}" "UninstallerId" registration_failed
  StrCmp $2 0 +2
    StrCmp $2 2 0 registration_failed
  ; Publish a whole file by a same-volume move. An interrupted
  ; WriteUninstaller must never leave a partial file at the registered path.
  InitPluginsDir
  StrCmp $PLUGINSDIR "" registration_failed
  ${GetFileName} "$PLUGINSDIR" $0
  StrCmp $0 "" registration_failed
  StrCpy $1 0
  System::Call 'kernel32::CreateDirectoryA(t "$Wkn6UninstallDir\WKN6-$0", p 0) i .r1'
  StrCmp $1 0 registration_failed
  StrCpy $Wkn6UninstallStage "$Wkn6UninstallDir\WKN6-$0"
  ClearErrors
  WriteUninstaller "$Wkn6UninstallStage\WKN6UN.EXE"
  IfErrors registration_failed
  StrCpy $R0 "$Wkn6UninstallStage\WKN6UN.EXE"
  Call Ndis620Identity
  StrCmp $R1 "?" registration_failed
  StrCmp $R1 "" registration_failed
  StrCpy $Wkn6NewUninstallId $R1
  !insertmacro Ndis620FlushFile "$Wkn6UninstallStage\WKN6UN.EXE"
  IfErrors registration_failed
  StrCpy $R0 "${WKN6_UNINSTALLER}"
  Call Ndis620Identity
  StrCmp $R1 "?" registration_failed
  ${If} $R1 != ""
    StrCmpS $R1 $Wkn6UninstallId 0 registration_failed
    StrCpy $R6 $Wkn6UninstallId
    Call Ndis620IdForm
    StrCmp $R0 1 0 registration_failed
    StrCmpS $R1 $Wkn6NewUninstallId registration_flush
    ; Keep the previous record usable by silent Uninstall during refresh.
    ClearErrors
    WriteRegDWORD HKLM "${WKN6_ARP}" "UninstallerRefresh" 1
    IfErrors registration_failed
    !insertmacro Wkn6Flush "${WKN6_ARP}" registration_failed
    StrCpy $Ndis620TakeFile "${WKN6_UNINSTALLER}"
    StrCpy $Ndis620TakeId $Wkn6UninstallId
    StrCpy $Ndis620TakeRecord 2
    Call Ndis620Take
    StrCmp $Ndis620Taken "gone" 0 registration_failed
  ${EndIf}
  ; Only a new record can be removed on rollback. A refresh keeps its
  ; existing retry record, even if the previous file had gone missing.
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t "${WKN6_ARP}", i 0, i $Wkn6QueryAccess, *p .r3) i .r2'
  ${If} $2 == 0
    System::Call 'advapi32::RegCloseKey(p r3)'
  ${ElseIf} $2 == 2
    StrCpy $Wkn6NewRegistration 1
  ${Else}
    Goto registration_failed
  ${EndIf}
  ClearErrors
  WriteRegStr HKLM "${WKN6_ARP}" "UninstallerId" "$Wkn6NewUninstallId"
  IfErrors registration_failed
  !insertmacro Wkn6Flush "${WKN6_ARP}" registration_failed
  StrCpy $0 0
  ; MOVEFILE_WRITE_THROUGH, with neither replacement nor a copy fallback.
  System::Call 'kernel32::MoveFileExA(t "$Wkn6UninstallStage\WKN6UN.EXE", t "${WKN6_UNINSTALLER}", i 8) i .r0'
  StrCmp $0 0 registration_failed
  StrCpy $Wkn6PublishedUninstaller 1
  StrCpy $R0 "${WKN6_UNINSTALLER}"
  Call Ndis620Identity
  StrCmpS $R1 $Wkn6NewUninstallId 0 registration_failed
  registration_flush:
  !insertmacro Ndis620FlushFile "${WKN6_UNINSTALLER}"
  IfErrors registration_failed
  ClearErrors
  WriteRegStr HKLM "${WKN6_ARP}" "UninstallString" "${WKN6_UNINSTALL_COMMAND}"
  IfErrors registration_failed
  WriteRegStr HKLM "${WKN6_ARP}" "DisplayName" "RDC WinWDM NDIS 6.20"
  IfErrors registration_failed
  !insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallerRefresh" registration_failed
  !insertmacro Wkn6Flush "${WKN6_ARP}" registration_failed
  StrCpy $0 0
  Goto registration_cleanup
  registration_failed:
  StrCpy $0 1
  registration_cleanup:
  ${If} $Wkn6UninstallStage != ""
    Delete "$Wkn6UninstallStage\WKN6UN.EXE"
    ClearErrors
    RMDir "$Wkn6UninstallStage"
    ${If} ${Errors}
      StrCpy $0 1
    ${EndIf}
    StrCpy $Wkn6UninstallStage ""
  ${EndIf}
  ClearErrors
  StrCmp $0 0 +2
    SetErrors
FunctionEnd

Function Wkn6UndoRegistration
  StrCmp $Wkn6NewRegistration 1 0 undo_registration_done
  ${If} $Wkn6PublishedUninstaller == 1
    ; Preserve the uninstall retry protocol if cleanup stops part way.
    ClearErrors
    WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalReady" 1
    IfErrors undo_registration_failed
    !insertmacro Wkn6Flush "${WKN6_ARP}" undo_registration_failed
    StrCpy $R0 "${WKN6_UNINSTALLER}"
    Call Ndis620Absent
    StrCmp $R1 1 undo_registration_forget
    StrCmp $R1 0 0 undo_registration_failed
    StrCpy $Ndis620TakeFile "${WKN6_UNINSTALLER}"
    StrCpy $Ndis620TakeId $Wkn6NewUninstallId
    StrCpy $Ndis620TakeRecord 2
    Call Ndis620Take
    StrCmp $Ndis620Taken "gone" 0 undo_registration_failed
  ${EndIf}
  undo_registration_forget:
  !insertmacro DeleteKitValue "${WKN6_ARP}" "DesktopRun" undo_registration_failed
  !insertmacro DeleteKitValue "${WKN6_ARP}" "DisplayName" undo_registration_failed
  !insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallString" undo_registration_failed
  !insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallerId" undo_registration_failed
  ${If} $Wkn6PublishedUninstaller == 1
    !insertmacro Wkn6Flush "${WKN6_ARP}" undo_registration_failed
    !insertmacro DeleteKitValue "${WKN6_ARP}" "RemovalReady" undo_registration_failed
  ${EndIf}
  DeleteRegKey /ifempty HKLM "${WKN6_ARP}"
  undo_registration_done:
  ClearErrors
  Return
  undo_registration_failed:
  SetErrors
FunctionEnd

; Windows 2000 low-memory warning (record 0122, section 5.3). The route B
; NDIS 6 layer for a USB Wi-Fi image can need more than 120 MB of system
; memory when the adapter starts; with under 768 MB installed it may not.
; This is a warning, never a refusal: Continue is the default button, and a
; silent run continues and logs the text. Windows 2000 reports a little less
; than the installed memory, so the figure is rounded up to 16 MB first.
Function Wkn6MemoryPolicy
  ; In: $0 reported MB, $Wkn6Target. Out: $1 = 1 to warn, $0 = rounded MB.
  StrCpy $1 0
  StrCmp $Wkn6Target "w2k" 0 policy_done
  IntOp $0 $0 + 15
  IntOp $0 $0 / 16
  IntOp $0 $0 * 16
  IntCmp $0 768 0 policy_warn policy_done
  Goto policy_done
  policy_warn:
    StrCpy $1 1
  policy_done:
FunctionEnd

Function Wkn6MemoryWarn
  Push $0
  Push $1
  Push $2
  System::Alloc 32
  Pop $1
  StrCmp $1 0 memory_done
  System::Call '*$1(&i4 32)'
  System::Call 'kernel32::GlobalMemoryStatus(p r1)'
  System::Call '*$1(&i4 .r2, &i4 .r2, &i4 .r0)'
  System::Free $1
  ; A negative reading is 2 GB or more.
  IntCmp $0 0 memory_done memory_done 0
  IntOp $0 $0 / 1048576
  Call Wkn6MemoryPolicy
  StrCmp $1 1 0 memory_done
  StrCpy $2 "This computer has $0 MB of memory. On Windows 2000 the driver for this Wi-Fi adapter can need more than 120 MB of system memory when it starts, and with less than 768 MB of memory installed the adapter may not start. You can continue; if the adapter does not start, add memory and restart Windows."
  Push $2
  Call Wkn6RemovalLog
  MessageBox MB_OKCANCEL|MB_ICONEXCLAMATION|MB_DEFBUTTON1 "$2" /SD IDOK IDOK memory_done
  Call Wkn6Leave
  SetErrorLevel 2
  Abort
  memory_done:
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

; Whether a key, or a value in it when $R3 is not "", exists: $R1 1 when
; absent, 0 when present, ? when that cannot be told. $R0 names the key
; under HKLM, $R2 the access (the registry view included).
!macro Wkn6RegStateFunction prefix
Function ${prefix}Wkn6RegState
  Push $2
  Push $3
  StrCpy $R1 "?"
  StrCpy $2 5
  StrCpy $3 0
  System::Call 'advapi32::RegOpenKeyExA(p 0x80000002, t R0, i 0, i R2, *p .r3) i .r2'
  ${If} $2 == 2
    StrCpy $R1 1
  ${ElseIf} $2 == 0
    StrCpy $R1 0
    ${If} $R3 != ""
      StrCpy $2 5
      System::Call 'advapi32::RegQueryValueExA(p r3, t R3, p 0, p 0, p 0, p 0) i .r2'
      ${If} $2 == 2
        StrCpy $R1 1
      ${ElseIf} $2 != 0
        StrCpy $R1 "?"
      ${EndIf}
    ${EndIf}
    System::Call 'advapi32::RegCloseKey(p r3)'
  ${EndIf}
  Pop $3
  Pop $2
FunctionEnd
!macroend
!insertmacro Wkn6RegStateFunction ""

!define WKN6_OWN_CONTROL "SYSTEM\CurrentControlSet\Control\WkWdf"
!define WKN6_OWN_JOURNAL "Software\WINWDM\KmdfOwnSetup64"

; The DESKTOP receipt and the 32-bit WKWDFX journal record ownership.
; The native Control and Services keys describe what the next boot can
; capture. The running kernel verifies the captured build separately.
Function Wkn6RequireOwnKmdf
  SetRegView 32
  ReadRegStr $0 HKLM "${KIT}" "KmdfOwnSetup"
  StrCmp $0 "installed" 0 own_missing_32
  StrCpy $R0 "${WKN6_OWN_JOURNAL}"
  ; KEY_QUERY_VALUE | KEY_WOW64_32KEY
  StrCpy $R2 0x201
  StrCpy $R3 "Prepared"
  Call Wkn6RegState
  StrCmp $R1 0 0 own_missing_32
  StrCpy $R3 "BootRemoval"
  Call Wkn6RegState
  StrCmp $R1 1 0 own_missing_32
  SetRegView 64
  ReadRegStr $0 HKLM "${WKN6_OWN_CONTROL}" "Route"
  StrCmp $0 "own" 0 own_missing
  ; The boot service gives a pending route precedence over Route.
  StrCpy $R0 "${WKN6_OWN_CONTROL}"
  StrCpy $R2 $Wkn6QueryAccess
  StrCpy $R3 "PendingRoute"
  Call Wkn6RegState
  StrCmp $R1 1 own_route_ready
  StrCmp $R1 0 0 own_missing
  ReadRegStr $0 HKLM "${WKN6_OWN_CONTROL}" "PendingRoute"
  StrCmp $0 "own" 0 own_missing
  own_route_ready:
  ReadRegStr $1 HKLM "${WKN6_OWN_CONTROL}" "KitRoot"
  StrCpy $0 $1 4
  StrCmp $0 "\??\" 0 own_missing
  StrCpy $0 $1 2 5
  StrCmp $0 ":\" 0 own_missing
  ReadRegStr $0 HKLM "${WKN6_OWN_CONTROL}" "ActiveBuild"
  StrCpy $2 $0 "" 6
  StrCmp $2 "" own_missing
  StrCpy $0 $0 6
  StrCmp $0 "amd64-" 0 own_missing
  ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfH" "Type"
  StrCmp $0 1 0 own_missing
  ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfH" "Start"
  StrCmp $0 3 0 own_missing
  ReadRegStr $0 HKLM "${WKN6_SERVICES}\WkWdfH" "ImagePath"
  StrCmp $0 "$1\KMDF\amd64\WKWDFH.SYS" 0 own_missing
  ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Type"
  StrCmp $0 1 0 own_missing
  ReadRegDWORD $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Start"
  StrCmp $0 0 0 own_missing
  ReadRegStr $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "Group"
  StrCmp $0 "Boot Bus Extender" 0 own_missing
  ReadRegStr $0 HKLM "${WKN6_SERVICES}\WkWdfBoot" "ImagePath"
  StrCmp $0 "System32\Drivers\WKWDFB.SYS" own_ready
  StrCmp $0 "\SystemRoot\System32\Drivers\WKWDFB.SYS" own_ready own_missing
  own_missing_32:
    SetRegView 64
  own_missing:
    ; Draft wording for the maintainers.
    StrCpy $Wkn6RemovalMessage "NDIS 6.20 on x64 requires the own KMDF framework and its boot service. Install the own KMDF framework with RDC WinWDM Setup, then run this Setup again."
    SetErrors
    Return
  own_ready:
    ClearErrors
FunctionEnd

; The native x86 pair cannot share the library service with an own route.
!include "setup_wkn6_own_signals.nsh"
!macro Wkn6RejectOwnSignal key value
  StrCpy $R0 "${key}"
  StrCpy $R2 $Wkn6QueryAccess
  StrCpy $R3 "${value}"
  Call Wkn6RegState
  StrCmp $R1 1 0 kmdf_own_conflict
!macroend

Function Wkn6CheckX86KmdfRoute
  !insertmacro Wkn6OwnSignals Wkn6RejectOwnSignal "${KIT}"
  ClearErrors
  Return
  kmdf_own_conflict:
    StrCpy $Wkn6RemovalMessage "NDIS 6.20 on 32-bit Windows needs the framework pair in Windows' standard location (System32\Drivers), and Setup found the kit's own KMDF route on this computer, or could not confirm that it is absent. Run the kit's DESKTOP Setup, untick KMDF (or run it with /REMOVE-KMDF), restart Windows, then run this Setup again. Nothing was changed."
    SetErrors
FunctionEnd

Function Wkn6Install
  StrCpy $Wkn6LevelTouched 0
  StrCpy $Wkn6NewRegistration 0
  StrCpy $Wkn6PublishedUninstaller 0
  StrCpy $Wkn6RemovalMessage ""
  Call Wkn6Lock
  IfErrors install_refused
  Call Wkn6Target
  StrCmp $Wkn6Available 1 0 install_refused
  Call Wkn6Enter
  IfErrors install_refused
  Call Wkn6MemoryWarn
  StrCpy $Wkn6Reboot 0
  StrCmp $Wkn6Target "x64" 0 kmdf_pinned
  Call Wkn6RequireOwnKmdf
  IfErrors install_stop
  Goto kmdf_ready
  kmdf_pinned:
  Call Wkn6CheckX86KmdfRoute
  IfErrors install_stop
  StrCmp $Wkn6LoaderId "" kmdf_missing
  StrCmp $Wkn6CoreId "" kmdf_missing
  StrCpy $R0 "$Wkn6SystemDir\drivers\WDFLDR.SYS"
  Call Ndis620Identity
  StrCmpS $R1 $Wkn6LoaderId 0 kmdf_missing
  StrCpy $R0 "$Wkn6SystemDir\drivers\WDF01000.SYS"
  Call Ndis620Identity
  StrCmpS $R1 $Wkn6CoreId 0 kmdf_missing
  ; The own loader needs a native service even with the matching files.
  ; Honor its default when the optional private mapping is absent.
  !insertmacro Ndis620ReadValue Str $0 "${WKN6_KMDF_VERSION}" "Service" kmdf_unregistered
  StrCmp $2 2 kmdf_service
  StrCmp $0 "WkWdf01000" 0 kmdf_unregistered
  kmdf_service:
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_KMDF_LIBRARY}" "Type" kmdf_unregistered
  StrCmp $0 1 0 kmdf_unregistered
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_KMDF_LIBRARY}" "Start" kmdf_unregistered
  StrCmp $0 "" kmdf_unregistered
  IntCmpU $0 3 0 0 kmdf_unregistered
  ClearErrors
  ReadRegStr $0 HKLM "${WKN6_KMDF_LIBRARY}" "ImagePath"
  IfErrors kmdf_unregistered
  StrCmp $0 "\SystemRoot\System32\Drivers\WDF01000.SYS" kmdf_ready
  StrCmp $0 "System32\Drivers\WDF01000.SYS" 0 kmdf_unregistered
  kmdf_ready:
  Call Wkn6CarrierQueued
  StrCmp $QueuedHit 0 0 install_refused
  Call Ndis620PreflightPaths
  IfErrors install_refused
  Call Wkn6ReadLevel
  IfErrors install_refused
  ; Any subsequent install attempt that can reach placement invalidates
  ; the earlier run's permission to roll back, even when it reuses a layer.
  !insertmacro Ndis620ReadValue Str $0 "${WKN6_ARP}" "DesktopRun" install_refused
  ${If} $2 == 0
    !insertmacro DeleteKitValue "${WKN6_ARP}" "DesktopRun" install_refused
    !insertmacro Wkn6Flush "${WKN6_ARP}" install_refused
  ${EndIf}
  Call Wkn6PrepareUninstaller
  IfErrors install_undo_registration
  Call Ndis620Apply
  IfErrors install_undo_file
  Call Wkn6WriteLevel
  IfErrors install_undo_level
  ${If} $Wkn6Run != ""
  ${AndIf} $Wkn6Target == "xp"
  ${AndIf} $Wkn6NewRegistration == 1
  ${AndIf} $Ndis620Written == 1
    ClearErrors
    WriteRegStr HKLM "${WKN6_ARP}" "DesktopRun" "$Wkn6Run"
    IfErrors install_undo_level
    !insertmacro Wkn6Flush "${WKN6_ARP}" install_undo_level
  ${EndIf}
  StrCpy $Ndis620Started ""
  Goto install_stop

  install_undo_level:
  ${If} $Wkn6LevelTouched == 1
    Call Wkn6UndoLevel
    IfErrors install_retry
  ${EndIf}
  install_undo_file:
  Call Ndis620Undo
  IfErrors install_retry
  install_undo_registration:
  Call Wkn6UndoRegistration
  install_retry:
    StrCpy $Wkn6RemovalMessage "Setup could not install NDIS 6.20. Run Setup again, or use the NDIS 6.20 entry in Add or Remove Programs to finish cleanup."
    Goto install_stop
  kmdf_missing:
    StrCpy $Wkn6RemovalMessage "NDIS 6.20 needs the compatible RDC WinWDM KMDF pair (WDFLDR.SYS and WDF01000.SYS) in System32\Drivers. Install the pair, then run Setup again."
    Goto install_stop
  kmdf_unregistered:
    StrCpy $Wkn6RemovalMessage "NDIS 6.20 needs WkWdf01000 registered as an enabled kernel driver for System32\Drivers\WDF01000.SYS. See the WKN6 instructions in the NDIS guide, then run Setup again."
    Goto install_stop
  install_refused:
    StrCpy $Wkn6RemovalMessage "Setup could not prepare NDIS 6.20. Check for another Setup, conflicting WKN6 files, or a WDMHOST service or setting already in use."
  install_stop:
    Call Wkn6Leave
    ${If} $Wkn6RemovalMessage == ""
      Return
    ${EndIf}
    Push $Wkn6RemovalMessage
    Call Wkn6RemovalLog
    MessageBox MB_OK|MB_ICONSTOP "$Wkn6RemovalMessage" /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd

; The standard NSIS uninstaller launcher detaches. Run a private copy
; directly so its exit code reaches the caller and the installed copy
; can be removed. Use this Setup's removal code for older installs too.
Function Wkn6RunSilentRemoval
  Call Wkn6Platform
  StrCmp $Wkn6Target "" launch_failed
  Call Wkn6Enter
  IfErrors launch_failed
  InitPluginsDir
  ClearErrors
  WriteUninstaller "$PLUGINSDIR\WKN6UN.EXE"
  IfErrors launch_failed
  StrCpy $1 ""
  StrCmp $Wkn6Run "" +2
    StrCpy $1 " /WKN6RUN=$Wkn6Run"
  ; Keep the token before a slash switch so GetOptions stops at its end.
  ExecWait '"$PLUGINSDIR\WKN6UN.EXE" /S$1 /WKN6UNINSTALL _?=$PLUGINSDIR' $0
  IfErrors launch_failed
  Call Wkn6Leave
  SetErrorLevel $0
  Quit
  launch_failed:
    Call Wkn6Leave
    Push "NDIS 6.20 Uninstall could not start."
    Call Wkn6RemovalLog
    SetErrorLevel 2
    Quit
FunctionEnd

Function un.Wkn6Remove
  Call un.Wkn6Platform
  StrCmp $Wkn6Target "" removal_retry
  Call un.Wkn6Enter
  IfErrors removal_retry
  StrCpy $Wkn6Reboot 0
  Call un.Wkn6Lock
  IfErrors removal_retry
  ${If} $Wkn6Run != ""
    !insertmacro Ndis620ReadValue Str $0 "${WKN6_ARP}" "DesktopRun" removal_retry
    StrCmp $2 2 removal_skip
    StrCmpS $0 $Wkn6Run 0 removal_skip
  ${EndIf}
  ; A durable final-phase mark survives every partial ARP deletion.
  !insertmacro Ndis620ReadValue DWORD $8 "${WKN6_ARP}" "RemovalReady" removal_retry
  StrCmp $2 2 removal_start
  StrCmp $8 1 0 removal_retry
  Goto removal_read_arp
  removal_start:
  Call un.Wkn6ServiceGuard
  IfErrors adapters_remain
  ${If} $Wkn6Target == "x64"
    Call un.Wkn6LogCarrierResidue
  ${EndIf}
  StrCpy $8 0
  ; Refuse another product's uninstaller record before changing the level.
  removal_read_arp:
  !insertmacro Ndis620ReadValue Str $R0 "${WKN6_ARP}" "UninstallString" removal_retry
  ${If} $2 == 2
    StrCmp $8 1 0 removal_retry
  ${Else}
    StrCmp $R0 "${WKN6_UNINSTALL_COMMAND}" 0 removal_retry
  ${EndIf}
  !insertmacro Ndis620ReadValue Str $Wkn6UninstallId "${WKN6_ARP}" "UninstallerId" removal_retry
  ${If} $2 == 2
    StrCmp $8 1 0 removal_retry
    Goto removal_check_uninstaller
  ${EndIf}
  StrCpy $R6 $Wkn6UninstallId
  Call un.Ndis620IdForm
  StrCmp $R0 1 0 removal_retry
  removal_check_uninstaller:
  StrCpy $R0 "${WKN6_UNINSTALLER}"
  Call un.Ndis620Identity
  ${If} $8 == 1
    StrCmp $R1 "" removal_forget
    StrCmpS $R1 $Wkn6UninstallId removal_take removal_retry
  ${EndIf}
  StrCmpS $R1 $Wkn6UninstallId removal_components
  StrCmp $R1 "" 0 removal_retry
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_ARP}" "UninstallerRefresh" removal_retry
  StrCmp $0 1 0 removal_retry
  removal_components:
  !insertmacro Ndis620ReadValue DWORD $Wkn6Deferred "${WKN6_ARP}" "RemovalDeferred" removal_retry
  StrCmp $2 2 removal_settle
  StrCmp $Wkn6Deferred 1 removal_orphans removal_retry
  removal_settle:
  Call un.Ndis620Settle
  StrCmp $Ndis620State "?" removal_retry
  removal_orphans:
  Call un.Wkn6CleanOrphans
  IfErrors removal_retry
  Call un.Wkn6UndoLevel
  IfErrors removal_retry
  StrCmp $Wkn6Deferred 1 0 removal_carrier
  Call un.Wkn6FinishDeferredCarrier
  IfErrors removal_retry
  StrCmp $Wkn6Deferred 1 removal_restart
  removal_carrier:
  StrCpy $Ndis620Taken ""
  Call un.Ndis620Remove
  IfErrors removal_carrier_kept
  StrCmp $Wkn6Reboot 1 removal_restart
  ClearErrors
  WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalReady" 1
  IfErrors removal_retry
  removal_take:
  !insertmacro Wkn6Flush "${WKN6_ARP}" removal_retry
  StrCpy $R0 "${WKN6_UNINSTALLER}"
  Call un.Ndis620Absent
  StrCmp $R1 1 removal_forget
  StrCmp $R1 0 0 removal_retry
  StrCpy $Ndis620TakeFile "${WKN6_UNINSTALLER}"
  StrCpy $Ndis620TakeId $Wkn6UninstallId
  StrCpy $Ndis620TakeRecord 2
  Call un.Ndis620Take
  StrCmp $Ndis620Taken "gone" 0 removal_retry
  removal_forget:
  !insertmacro DeleteKitValue "${WKN6_ARP}" "DesktopRun" removal_retry
  !insertmacro DeleteKitValue "${WKN6_ARP}" "DisplayName" removal_retry
  !insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallString" removal_retry
  !insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallerRefresh" removal_retry
  !insertmacro DeleteKitValue "${WKN6_ARP}" "UninstallerId" removal_retry
  !insertmacro Wkn6Flush "${WKN6_ARP}" removal_retry
  !insertmacro DeleteKitValue "${WKN6_ARP}" "RemovalReady" removal_retry
  DeleteRegKey /ifempty HKLM "${WKN6_ARP}"
  removal_skip:
  Call un.Wkn6Leave
  Return
  removal_carrier_kept:
    StrCmp $Ndis620Taken "queued" removal_restart
    StrCmp $Wkn6Reboot 1 0 removal_retry
    StrCmp $Ndis620State 2 0 removal_retry
    StrCmp $Ndis620Taken "kept" 0 removal_retry
    Push "The WKN6.SYS carrier was kept with its ownership record for removal after restart."
    Call un.Wkn6RemovalLog
  removal_restart:
    Push "Restart Windows to finish removing NDIS 6.20, then run Uninstall again."
    Call un.Wkn6RemovalLog
    MessageBox MB_OK|MB_ICONINFORMATION "Restart Windows to finish removing NDIS 6.20, then run Uninstall again." /SD IDOK
    Call un.Wkn6Leave
    SetErrorLevel 0
    Return
  adapters_remain:
    StrCpy $Wkn6RemovalMessage "A device still uses WKN6.SYS, or Uninstall could not read the adapter registrations. Remove any converted adapters, then run Uninstall again."
    Goto removal_stop
  removal_retry:
    StrCpy $Wkn6RemovalMessage "NDIS 6.20 could not be removed. Restart Windows if a file is in use, then try again."
  removal_stop:
    Call un.Wkn6Leave
    Push $Wkn6RemovalMessage
    Call un.Wkn6RemovalLog
    MessageBox MB_OK|MB_ICONSTOP "$Wkn6RemovalMessage" /SD IDOK
    SetErrorLevel 2
    Abort
FunctionEnd


Function un.Wkn6LogCarrierResidue
  Push $0
  Push $1
  FindFirst $0 $1 "${NDIS620_FINAL_DIR}\*_wkc.sys"
  IfErrors residue_done
  residue_next:
    Push "Carrier residue kept: ${NDIS620_FINAL_DIR}\$1"
    Call un.Wkn6RemovalLog
    ClearErrors
    FindNext $0 $1
    IfErrors 0 residue_next
  FindClose $0
  residue_done:
  Pop $1
  Pop $0
  ClearErrors
FunctionEnd

; The placement transaction has parked the carrier and flushed its record.
; Only a verified file at that private path can be put in XP's rename queue.
Function un.Wkn6QueueCarrier
  StrCmp $Wkn6Reboot 1 queue_carrier_check
  StrCmp $Wkn6Deferred 1 0 queue_carrier_done
  queue_carrier_check:
  StrCpy $R0 "${NDIS620_FINAL}"
  Call un.Ndis620Absent
  StrCmp $R1 1 0 queue_carrier_done
  ; Hold a plain file open against writes, renames and deletion while
  ; checking its identity and registering the delayed operation.
  StrCpy $R2 -1
  System::Call 'kernel32::CreateFileW(w "${NDIS620_AWAY}", i 0x80000000, i 1, p 0, i 3, i 0x02200000, p 0) p .R2'
  StrCmp $R2 -1 queue_carrier_done
  System::Call 'kernel32::GetFileType(p R2) i .r0'
  StrCmp $0 1 0 queue_carrier_close
  System::Alloc 52
  Pop $3
  StrCmp $3 0 queue_carrier_close
  StrCpy $0 0
  System::Call 'kernel32::GetFileInformationByHandle(p R2, p r3) i .r0'
  System::Call '*$3(i .r1)'
  System::Free $3
  StrCmp $0 0 queue_carrier_close
  IntOp $1 $1 & 0x450
  StrCmp $1 0 0 queue_carrier_close
  Push $R2
  Call un.Ndis620HeldId
  Pop $0
  StrCmpS $0 $Ndis620TakeId 0 queue_carrier_close
  StrCpy $Ndis620Taken "queue failed"
  ClearErrors
  WriteRegDWORD HKLM "${WKN6_ARP}" "RemovalDeferred" 1
  IfErrors queue_carrier_close
  StrCpy $Wkn6Deferred 1
  !insertmacro Wkn6Flush "${WKN6_ARP}" queue_carrier_close
  StrCpy $0 0
  ; MOVEFILE_DELAY_UNTIL_REBOOT (Winbase.h) records the verified private path.
  System::Call 'kernel32::MoveFileExW(w "${NDIS620_AWAY}", p 0, i 4) i .r0 ?e'
  Pop $1
  ${If} $0 != 0
    StrCpy $Ndis620Taken "queued"
    Push "The WKN6.SYS carrier was queued for deletion at restart."
  ${Else}
    Push "Could not queue deletion of WKN6.OLD (MoveFileExW error $1). Its ownership record was kept for retry."
  ${EndIf}
  Call un.Wkn6RemovalLog
  queue_carrier_close:
    System::Call 'kernel32::CloseHandle(p R2)'
  queue_carrier_done:
FunctionEnd

; A retry must never restore a parked carrier while a delayed deletion
; refers to its private name. Keep the receipt until that name is absent
; and the queue no longer refers to it.
Function un.Wkn6FinishDeferredCarrier
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_ARP}" "Ndis620" deferred_carrier_failed
  StrCmp $0 3 0 deferred_carrier_failed
  !insertmacro Ndis620ReadValue Str $0 "${WKN6_ARP}" "Ndis620Away" deferred_carrier_failed
  StrCmp $0 "${NDIS620_AWAY}" 0 deferred_carrier_failed
  !insertmacro Ndis620ReadValue Str $R6 "${WKN6_ARP}" "Ndis620Id" deferred_carrier_failed
  Call un.Ndis620IdForm
  StrCmp $R0 1 0 deferred_carrier_failed
  StrCpy $Ndis620TakeId $R6
  StrCpy $R0 "${NDIS620_FINAL}"
  Call un.Ndis620Absent
  StrCmp $R1 1 0 deferred_carrier_failed
  StrCpy $R0 "${NDIS620_AWAY}"
  Call un.Ndis620Identity
  StrCmp $R1 "" deferred_carrier_queue
  StrCmpS $R1 $Ndis620TakeId 0 deferred_carrier_failed
  deferred_carrier_queue:
  Call un.Wkn6CarrierQueued
  StrCmp $QueuedHit 1 deferred_carrier_done
  StrCmp $QueuedHit 0 0 deferred_carrier_failed
  StrCmp $R1 "" deferred_carrier_forget
  StrCpy $Ndis620TakeFile "${NDIS620_AWAY}"
  StrCpy $Ndis620TakeRecord 2
  Call un.Ndis620Take
  StrCmp $Ndis620Taken "queued" deferred_carrier_done
  StrCmp $Ndis620Taken "gone" 0 deferred_carrier_failed
  deferred_carrier_forget:
  !insertmacro DeleteKitValue "${WKN6_ARP}" "RemovalDeferred" deferred_carrier_failed
  !insertmacro Wkn6Flush "${WKN6_ARP}" deferred_carrier_failed
  StrCpy $Wkn6Deferred 0
  deferred_carrier_done:
  ClearErrors
  Return
  deferred_carrier_failed:
  Push "Could not verify or finish deferred removal of WKN6.OLD."
  Call un.Wkn6RemovalLog
  SetErrors
FunctionEnd

; Compare the image path with the common driver's file identity as well
; as its leaf. The identity catches short directory names, volume aliases
; and hard links. A missing image alone is ordinary for a stopped driver.
!include "setup_wkn6_guard.nsh"
!insertmacro Wkn6ServiceFunctions "un." 1 "${NDIS620_FINAL}" "${NDIS620_AWAY}"

; The scan has checked Enum. The converter's marks and the canonical
; path of its loader copy authorize SCM removal.
Function un.Wkn6CleanOrphan
  StrCpy $0 0
  StrCpy $1 1
  StrCpy $Wkn6Orphan "(unreadable name)"
  System::Call 'kernel32::WideCharToMultiByte(i 0, i 0x400, p R7, i -1, t .r6, i ${NSIS_MAX_STRLEN}, p 0, *i .r1) i .r0'
  StrCmp $0 0 orphan_unproven
  StrCmp $1 0 0 orphan_unproven
  StrCpy $Wkn6Orphan $6
  ; The registry read uses $7, so keep the normalized path in $8.
  StrCpy $8 $7
  StrLen $0 $Wkn6Orphan
  StrCmp $0 57 0 orphan_unproven
  StrCpy $0 $Wkn6Orphan 8
  StrCmpS $0 "rdcwkn6_" 0 orphan_unproven
  StrCpy $0 $Wkn6Orphan 1 40
  StrCmp $0 "_" 0 orphan_unproven
  StrCpy $0 8
  orphan_hex:
    StrCmp $0 57 orphan_name
    ${If} $0 != 40
      StrCpy $1 $Wkn6Orphan 1 $0
      StrCpy $2 0
      orphan_digit:
        StrCpy $3 "0123456789abcdef" 1 $2
        StrCmp $3 "" orphan_unproven
        StrCmpS $1 $3 orphan_next
        IntOp $2 $2 + 1
        Goto orphan_digit
    ${EndIf}
    orphan_next:
    IntOp $0 $0 + 1
    Goto orphan_hex
  orphan_name:
  !insertmacro Ndis620ReadValue Str $Wkn6OrphanLoader "${WKN6_SERVICES}\$Wkn6Orphan\Parameters" "WkNdis6Loader" orphan_read_failed
  StrCmp $2 0 0 orphan_unproven
  StrCpy $R0 $Wkn6OrphanLoader
  Call un.Wkn6LoaderLeaf
  IfErrors orphan_unproven
  StrCmp $8 "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader" 0 orphan_unproven
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_SERVICES}\$Wkn6Orphan" "Type" orphan_read_failed
  StrCmp $2 0 0 orphan_unproven
  StrCmp $0 1 0 orphan_unproven
  !insertmacro Ndis620ReadValue DWORD $0 "${WKN6_SERVICES}\$Wkn6Orphan" "Start" orphan_read_failed
  StrCmp $2 0 0 orphan_unproven
  StrCmp $0 3 0 orphan_unproven
  !insertmacro Ndis620ReadValue Str $0 "${WKN6_SERVICES}\$Wkn6Orphan\Parameters" "WkNdis6Conversion" orphan_read_failed
  StrCmp $2 0 0 orphan_unproven
  StrCmpS $0 $Wkn6Orphan 0 orphan_unproven
  !insertmacro Ndis620ReadValue Str $0 "${WKN6_SERVICES}\$Wkn6Orphan\Parameters" "WkNdis6Image" orphan_read_failed
  StrCmp $2 0 0 orphan_unproven
  StrCmpS $0 "$Wkn6Orphan.sys" 0 orphan_unproven

  StrCpy $R2 0
  StrCpy $0 5
  System::Call 'advapi32::OpenSCManagerW(p 0, p 0, i 1) p .R2 ?e'
  Pop $0
  StrCpy $Wkn6OrphanFailure "OpenSCManagerW error $0"
  StrCmp $R2 0 orphan_retry
  StrCpy $R3 0
  StrCpy $0 5
  System::Call 'advapi32::OpenServiceW(p R2, w "$Wkn6Orphan", i 0x10004) p .R3 ?e'
  Pop $0
  ${If} $R3 == 0
    System::Call 'advapi32::CloseServiceHandle(p R2)'
    StrCpy $Wkn6OrphanFailure "OpenServiceW error $0"
    StrCmp $0 1060 orphan_unproven
    StrCmp $0 1072 orphan_pending orphan_retry
  ${EndIf}
  Call un.Wkn6StopOrphan
  IfErrors orphan_close_manager_failed
  System::Call 'advapi32::CloseServiceHandle(p R2)'
  StrCpy $Wkn6OrphanFailure "adapter registrations present or unreadable"
  Call un.Wkn6CheckServiceInstances
  IfErrors orphan_close_failed
  StrCpy $Wkn6OrphanFailure "vendor driver cleanup"
  Call un.Wkn6CleanVendor
  IfErrors orphan_close_failed
  StrCpy $Wkn6OrphanFailure "Event Log source cleanup"
  Call un.Wkn6CleanEvent
  IfErrors orphan_close_failed
  StrCpy $Wkn6OrphanFailure "loader copy cleanup"
  Call un.Wkn6CleanLoader
  IfErrors orphan_close_failed
  StrCpy $Wkn6OrphanFailure "adapter registrations present or unreadable"
  Call un.Wkn6CheckServiceInstances
  IfErrors orphan_close_failed
  StrCpy $0 0
  System::Call 'advapi32::DeleteService(p R3) i .r0 ?e'
  Pop $1
  System::Call 'advapi32::CloseServiceHandle(p R3)'
  StrCpy $Wkn6OrphanFailure "DeleteService error $1"
  ${If} $0 == 0
    StrCmp $1 1072 orphan_pending orphan_retry
  ${EndIf}
  StrCmp $Wkn6OrphanPending 1 orphan_pending
  ; DeleteService can succeed while an outside handle delays deletion.
  System::Call 'advapi32::RegCloseKey(p R9)'
  StrCpy $R9 0
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p R6, w "$Wkn6Orphan", i 0, i 1, *p .R9) i .r0'
  StrCpy $Wkn6OrphanFailure "service key still present or unreadable (status $0)"
  StrCmp $0 2 orphan_gone
  StrCmp $0 1018 orphan_gone
  StrCmp $0 0 orphan_pending orphan_retry
  orphan_pending:
  StrCpy $Wkn6Reboot 1
  Push "Adapter service $Wkn6Orphan is marked for deletion by SCM."
  Call un.Wkn6RemovalLog
  orphan_gone:
  ClearErrors
  Return
  orphan_close_manager_failed:
    System::Call 'advapi32::CloseServiceHandle(p R2)'
  orphan_close_failed:
    System::Call 'advapi32::CloseServiceHandle(p R3)'
    Goto orphan_retry
  orphan_read_failed:
    StrCmp $2 13 orphan_unproven
    StrCmp $2 234 orphan_unproven
    StrCpy $Wkn6OrphanFailure "service ownership record unreadable (status $2)"
  orphan_retry:
    Push "Could not remove adapter service $Wkn6Orphan ($Wkn6OrphanFailure). Its Setup record was kept for retry."
    Call un.Wkn6RemovalLog
    SetErrors
    Return
  orphan_unproven:
    Push "Retained adapter service $Wkn6Orphan and its files and Event Log source: ownership could not be established."
    Call un.Wkn6RemovalLog
    ClearErrors
FunctionEnd

; $R2 and $R3 hold the SCM and the proven orphan's service handle.
; SERVICE_STATUS has seven DWORDs (WinSvc.h). Keep the query/delete handle
; and ask for SERVICE_STOP separately, only when the service needs a stop.
Function un.Wkn6StopOrphan
  StrCpy $Wkn6OrphanPending 0
  System::Alloc 28
  Pop $6
  StrCpy $Wkn6OrphanFailure "could not allocate SERVICE_STATUS"
  StrCmp $6 0 stop_failed
  StrCpy $4 20
  StrCpy $7 0
  stop_query:
    StrCpy $0 0
    System::Call 'advapi32::QueryServiceStatus(p R3, p r6) i .r0 ?e'
    Pop $5
    StrCpy $Wkn6OrphanFailure "QueryServiceStatus error $5"
    StrCmp $0 0 stop_close_failed
    StrCpy $1 0
    System::Call '*$6(i, i .r1)'
    StrCpy $Wkn6OrphanFailure "service state $1"
    StrCmp $1 1 stop_done
    StrCmp $1 3 stop_wait
    StrCmp $1 4 0 stop_close_failed
    StrCmp $7 "unsupported" stop_pending
    StrCmp $7 0 0 stop_wait
    ; PnP can attach another instance between the scan and the SCM query.
    Call un.Wkn6CheckServiceInstances
    StrCpy $Wkn6OrphanFailure "adapter registrations present or unreadable"
    IfErrors stop_close_failed
    StrCpy $7 0
    System::Call 'advapi32::OpenServiceW(p R2, w "$Wkn6Orphan", i 0x20) p .r7 ?e'
    Pop $5
    StrCpy $Wkn6OrphanFailure "OpenServiceW for stop error $5"
    StrCmp $7 0 stop_close_failed
    StrCpy $0 0
    System::Call 'advapi32::ControlService(p r7, i 1, p r6) i .r0 ?e'
    Pop $5
    System::Call 'advapi32::CloseServiceHandle(p r7)'
    StrCpy $Wkn6OrphanFailure "ControlService stop error $5"
    StrCmp $0 0 0 stop_poll
    StrCmp $5 1052 stop_unsupported
    StrCmp $5 1062 0 stop_close_failed
    ; ERROR_SERVICE_NOT_ACTIVE can mean PnP just finished the stop.
    ; Requery after either answer, without using the old state as proof.
  stop_poll:
    StrCpy $7 1
    StrCpy $4 20
    Goto stop_query
  stop_unsupported:
    StrCpy $7 "unsupported"
    StrCpy $4 20
    Goto stop_query
  stop_wait:
    StrCmp $4 0 stop_close_failed
    IntOp $4 $4 - 1
    Sleep 250
    Goto stop_query
  stop_pending:
    ; XP can reject the stop control for a loaded PnP driver after DIF_REMOVE.
    ; The caller rechecks Enum and proves ownership of each artifact.
    StrCpy $Wkn6OrphanPending 1
    Push "Adapter service $Wkn6Orphan is still running after ControlService stop error 1052."
    Call un.Wkn6RemovalLog
  stop_done:
    System::Free $6
    ClearErrors
    Return
  stop_close_failed:
    System::Free $6
  stop_failed:
    SetErrors
FunctionEnd

; Check both the long and DOS leaf in the raw and expanded registry value.
; Match conservatively even when the path is quoted or has arguments.
!macro Wkn6VendorReference key value
    IntOp $2 ${NSIS_MAX_STRLEN} * 2
    StrCpy $0 5
    System::Call 'advapi32::RegQueryValueExW(p ${key}, w "${value}", p 0, *i .r1, p r9, *i r2 r2) i .r0'
    ${If} $0 != 2
      StrCmp $0 0 0 vendor_refs_failed
      StrCmp $1 1 +2
        StrCmp $1 2 0 vendor_refs_failed
      IntCmp $2 2 0 vendor_refs_failed
      IntOp $1 $2 & 1
      StrCmp $1 0 0 vendor_refs_failed
      IntOp $3 $2 - 2
      IntOp $3 $9 + $3
      System::Call '*$3(&i2 .r4)'
      StrCmp $4 0 0 vendor_refs_failed
      System::Call 'kernel32::lstrlenW(p r9) i .r4'
      IntOp $4 $4 * 2
      IntOp $4 $4 + 2
      StrCmp $4 $2 0 vendor_refs_failed
      System::Call 'shlwapi::StrStrIW(p r9, w "$Wkn6ReferenceLeaf") p .r4'
      StrCmp $4 0 0 vendor_refs_shared
      System::Call 'shlwapi::StrStrIW(p r9, p r5) p .r4'
      StrCmp $4 0 0 vendor_refs_shared
      StrCpy $4 0
      System::Call 'kernel32::ExpandEnvironmentStringsW(p r9, p R0, i ${NSIS_MAX_STRLEN}) i .r4'
      IntCmp $4 0 vendor_refs_failed
      IntCmp $4 ${NSIS_MAX_STRLEN} 0 0 vendor_refs_failed
      System::Call 'shlwapi::StrStrIW(p R0, w "$Wkn6ReferenceLeaf") p .r4'
      StrCmp $4 0 0 vendor_refs_shared
      System::Call 'shlwapi::StrStrIW(p R0, p r5) p .r4'
      StrCmp $4 0 0 vendor_refs_shared
    ${EndIf}
!macroend

; All service registrations count, including Win32 services. Keep the
; names in UTF-16 and fail closed when a key or value cannot be read.
; $Wkn6ReferenceLeaf is the file being removed. Loader copies only need
; the ImagePath check. Vendor images are also named in conversion marks.
Function un.Wkn6VendorReferences
  Push $9
  Push $R2
  Push $R4
  Push $R5
  StrCpy $6 0
  StrCpy $7 0
  StrCpy $8 0
  StrCpy $9 0
  StrCpy $R0 0
  StrCpy $R1 0
  StrCpy $R2 0
  StrCpy $R4 0
  System::Alloc 512
  Pop $8
  StrCmp $8 0 vendor_refs_failed
  IntOp $0 ${NSIS_MAX_STRLEN} * 2
  System::Alloc $0
  Pop $9
  StrCmp $9 0 vendor_refs_failed
  System::Alloc $0
  Pop $R0
  StrCmp $R0 0 vendor_refs_failed
  System::Alloc $0
  Pop $R1
  StrCmp $R1 0 vendor_refs_failed
  StrCpy $4 0
  System::Call 'kernel32::GetShortPathNameW(w "${NDIS620_FINAL_DIR}\$Wkn6ReferenceLeaf", p R1, i ${NSIS_MAX_STRLEN}) i .r4'
  IntCmp $4 0 vendor_refs_failed
  IntCmp $4 ${NSIS_MAX_STRLEN} vendor_refs_failed 0 vendor_refs_failed
  System::Call 'shlwapi::PathFindFileNameW(p R1) p .r5'
  StrCmp $5 0 vendor_refs_failed
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p 0x80000002, w "${WKN6_SERVICES}", i 0, i 9, *p .r6) i .r0'
  StrCmp $0 0 0 vendor_refs_failed
  vendor_refs_next:
    StrCpy $0 5
    System::Call 'advapi32::RegEnumKeyExW(p r6, i R4, p r8, *i 256, p 0, p 0, p 0, p 0) i .r0'
    StrCmp $0 259 vendor_refs_clear
    StrCmp $0 0 0 vendor_refs_failed
    IntOp $R4 $R4 + 1
    System::Call 'kernel32::lstrcmpiW(p r8, w "$Wkn6Orphan") i .r0'
    StrCmp $0 0 vendor_refs_next
    StrCpy $0 5
    System::Call 'advapi32::RegOpenKeyExW(p r6, p r8, i 0, i 1, *p .r7) i .r0'
    StrCmp $0 0 0 vendor_refs_failed
    !insertmacro Wkn6VendorReference r7 "ImagePath"
    StrCmp $Wkn6ReferenceLeaf "$Wkn6Orphan.sys" 0 vendor_refs_next_service
    !insertmacro Wkn6VendorReference r7 "WkNdis6Image"
    StrCpy $0 5
    System::Call 'advapi32::RegOpenKeyExW(p r7, w "Parameters", i 0, i 1, *p .R2) i .r0'
    ${If} $0 != 2
      StrCmp $0 0 0 vendor_refs_failed
      !insertmacro Wkn6VendorReference R2 "WkNdis6Image"
      System::Call 'advapi32::RegCloseKey(p R2)'
      StrCpy $R2 0
    ${EndIf}
    vendor_refs_next_service:
    System::Call 'advapi32::RegCloseKey(p r7)'
    StrCpy $7 0
    Goto vendor_refs_next
  vendor_refs_clear:
    StrCpy $R5 "clear"
    Goto vendor_refs_close
  vendor_refs_shared:
    StrCpy $R5 "shared"
    Goto vendor_refs_close
  vendor_refs_failed:
    StrCpy $R5 "unreadable service reference"
  vendor_refs_close:
    ${If} $R2 != 0
      System::Call 'advapi32::RegCloseKey(p R2)'
    ${EndIf}
    ${If} $7 != 0
      System::Call 'advapi32::RegCloseKey(p r7)'
    ${EndIf}
    ${If} $6 != 0
      System::Call 'advapi32::RegCloseKey(p r6)'
    ${EndIf}
    System::Free $R1
    System::Free $R0
    System::Free $9
    System::Free $8
    StrCpy $0 $R5
    Pop $R5
    Pop $R4
    Pop $R2
    Pop $9
FunctionEnd

; Hash and delete through one unshared handle so a replacement cannot be
; mistaken for the file we verified. Open reparse points themselves.
Function un.Wkn6CleanVendor
  StrCpy $2 "file inaccessible"
  StrCpy $0 -1
  System::Call 'kernel32::CreateFileW(w "${NDIS620_FINAL_DIR}\$Wkn6Orphan.sys", i 0x80010000, i 0, p 0, i 3, i 0x02200000, p 0) p .r0 ?e'
  Pop $1
  StrCmp $0 -1 0 vendor_open
  StrCmp $1 2 vendor_done
  StrCmp $1 3 vendor_done vendor_kept
  vendor_open:
  StrCpy $R2 $0
  StrCpy $2 "expected a plain file"
  System::Call 'kernel32::GetFileType(p R2) i .r0'
  StrCmp $0 1 0 vendor_close
  System::Alloc 52
  Pop $3
  StrCmp $3 0 vendor_close
  StrCpy $0 0
  System::Call 'kernel32::GetFileInformationByHandle(p R2, p r3) i .r0'
  System::Call '*$3(i .r1)'
  System::Free $3
  StrCmp $0 0 vendor_close
  ; DIRECTORY, DEVICE and REPARSE_POINT.
  IntOp $1 $1 & 0x450
  StrCmp $1 0 0 vendor_close
  StrCpy $2 "SHA-256 could not be verified"
  Push $R2
  Call un.KmdfSha256
  Pop $0
  StrCpy $0 $0 32
  StrCpy $1 $Wkn6Orphan 32 8
  StrCmp $0 $1 0 vendor_close
  StrCpy $Wkn6ReferenceLeaf "$Wkn6Orphan.sys"
  Call un.Wkn6VendorReferences
  StrCpy $2 $0
  StrCmp $0 "clear" 0 vendor_close
  Call un.Wkn6CheckServiceInstances
  StrCpy $2 "adapter instances present or unreadable"
  IfErrors vendor_close
  StrCpy $2 "file deletion failed"
  System::Call 'ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13) i .r0'
  StrCmp $0 0 0 vendor_close
  StrCpy $0 0
  System::Call 'kernel32::CloseHandle(p R2) i .r0'
  StrCmp $0 0 vendor_kept
  System::Call 'kernel32::GetFileAttributesW(w "${NDIS620_FINAL_DIR}\$Wkn6Orphan.sys") i .r0 ?e'
  Pop $1
  StrCpy $2 "absence could not be confirmed"
  StrCmp $0 -1 0 vendor_kept
  StrCmp $1 2 vendor_done
  StrCmp $1 3 vendor_done vendor_kept
  vendor_close:
    System::Call 'kernel32::CloseHandle(p R2)'
  vendor_kept:
    Push "Retained vendor driver $Wkn6Orphan.sys ($2). Its ownership marks were kept for retry."
    Call un.Wkn6RemovalLog
    SetErrors
    Return
  vendor_done:
    ClearErrors
FunctionEnd

; Keep the loader's ownership marks until the held copy is gone.
Function un.Wkn6CleanLoader
  StrCpy $2 "file inaccessible"
  StrCpy $0 -1
  System::Call 'kernel32::CreateFileW(w "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader", i 0x80010000, i 0, p 0, i 3, i 0x02200000, p 0) p .r0 ?e'
  Pop $1
  StrCmp $0 -1 0 loader_open
  StrCmp $1 2 loader_done
  StrCmp $1 3 loader_done loader_kept
  loader_open:
  StrCpy $R2 $0
  StrCpy $2 "expected a plain file"
  System::Call 'kernel32::GetFileType(p R2) i .r0'
  StrCmp $0 1 0 loader_close
  System::Alloc 52
  Pop $3
  StrCmp $3 0 loader_close
  StrCpy $0 0
  System::Call 'kernel32::GetFileInformationByHandle(p R2, p r3) i .r0'
  System::Call '*$3(i .r1)'
  System::Free $3
  StrCmp $0 0 loader_close
  ; DIRECTORY, DEVICE and REPARSE_POINT.
  IntOp $1 $1 & 0x450
  StrCmp $1 0 0 loader_close
  !insertmacro Ndis620ReadValue Str $8 "${WKN6_SERVICES}\$Wkn6Orphan\Parameters" "WkNdis6LoaderSha256" loader_bad_hash
  StrCmp $2 0 0 loader_bad_hash
  StrLen $0 $8
  StrCmp $0 64 0 loader_bad_hash
  StrCpy $0 0
  loader_hash_next:
    StrCmp $0 64 loader_hash
    StrCpy $1 $8 1 $0
    StrCpy $2 0
    loader_hash_digit:
      StrCpy $3 "0123456789abcdef" 1 $2
      StrCmp $3 "" loader_bad_hash
      StrCmpS $1 $3 loader_hash_advance
      IntOp $2 $2 + 1
      Goto loader_hash_digit
    loader_hash_advance:
    IntOp $0 $0 + 1
    Goto loader_hash_next
  loader_hash:
  StrCpy $2 "SHA-256 could not be verified"
  Push $R2
  Call un.KmdfSha256
  Pop $0
  StrCmp $0 $8 0 loader_close
  StrCpy $Wkn6ReferenceLeaf $Wkn6OrphanLoader
  Call un.Wkn6VendorReferences
  StrCpy $2 $0
  StrCmp $0 "clear" 0 loader_close
  Call un.Wkn6CheckServiceInstances
  StrCpy $2 "adapter instances present or unreadable"
  IfErrors loader_close
  StrCpy $2 "file deletion failed"
  System::Call 'ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13) i .r0'
  StrCmp $0 0 0 loader_close
  StrCpy $0 0
  System::Call 'kernel32::CloseHandle(p R2) i .r0'
  StrCmp $0 0 loader_kept
  StrCpy $0 0
  System::Call 'kernel32::GetFileAttributesW(w "${NDIS620_FINAL_DIR}\$Wkn6OrphanLoader") i .r0 ?e'
  Pop $1
  StrCpy $2 "absence could not be confirmed"
  StrCmp $0 -1 0 loader_kept
  StrCmp $1 2 loader_done
  StrCmp $1 3 loader_done loader_kept
  loader_bad_hash:
    StrCpy $2 "missing, malformed or unreadable SHA-256 mark"
  loader_close:
    System::Call 'kernel32::CloseHandle(p R2)'
  loader_kept:
    Push "Retained WKN6 loader copy $Wkn6OrphanLoader ($2). Its ownership marks were kept for retry."
    Call un.Wkn6RemovalLog
    SetErrors
    Return
  loader_done:
    ClearErrors
FunctionEnd

; Use the raw REG_EXPAND_SZ from the same-name System source. Preserve
; unfamiliar values and subkeys, including additions made after install.
Function un.Wkn6CleanEvent
  !insertmacro Ndis620ReadValue DWORD $7 "${WKN6_SERVICES}\$Wkn6Orphan\Parameters" "WkNdis6Event" event_mark_failed
  StrCmp $2 0 0 event_unproven
  StrCmp $7 1 event_driver
  StrCmp $7 2 0 event_unproven
  StrCpy $7 "%SystemRoot%\System32\netevent.dll;"
  Goto event_source
  event_driver:
  StrCpy $7 ""
  event_source:
  StrCpy $7 "$7%SystemRoot%\System32\drivers\$Wkn6Orphan.sys"
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p 0x80000002, w "${WKN6_EVENTS}", i 0, i 9, *p .R1) i .r0'
  StrCmp $0 2 event_done
  StrCmp $0 0 0 event_retry
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExW(p R1, w "$Wkn6Orphan", i 0, i 9, *p .r5) i .r0'
  StrCmp $0 2 event_flush
  StrCmp $0 0 0 event_close_result
  StrCpy $0 5
  System::Call 'advapi32::RegQueryInfoKeyW(p r5, p 0, p 0, p 0, *i .r1, p 0, p 0, *i .r6, p 0, p 0, p 0, p 0) i .r0'
  StrCmp $0 0 0 event_close_retry
  StrCmp $1 0 0 event_close_unproven
  StrCmp $6 1 event_message
  StrCmp $6 2 0 event_close_unproven
  StrCpy $0 5
  System::Call 'advapi32::RegQueryValueExW(p r5, w "TypesSupported", p 0, *i .r1, *i .r2, *i 4r3) i .r0'
  StrCmp $0 2 event_close_unproven
  StrCmp $0 234 event_close_unproven
  StrCmp $0 0 0 event_close_retry
  StrCmp $1 4 0 event_close_unproven
  StrCmp $3 4 0 event_close_unproven
  StrCmp $2 7 0 event_close_unproven
  event_message:
  IntOp $2 ${NSIS_MAX_STRLEN} * 2
  StrCpy $0 5
  System::Call 'advapi32::RegQueryValueExW(p r5, w "EventMessageFile", p 0, *i .r1, p R8, *i r2 r2) i .r0'
  StrCmp $0 2 event_close_unproven
  StrCmp $0 234 event_close_unproven
  StrCmp $0 0 0 event_close_retry
  StrCmp $1 2 0 event_close_unproven
  StrLen $3 $7
  IntOp $3 $3 + 1
  IntOp $3 $3 * 2
  StrCmp $2 $3 0 event_close_unproven
  IntOp $3 $2 - 2
  IntOp $3 $R8 + $3
  System::Call '*$3(&i2 .r0)'
  StrCmp $0 0 0 event_close_unproven
  System::Call 'kernel32::lstrcmpiW(p R8, w r7) i .r0'
  StrCmp $0 0 0 event_close_unproven
  ; XP RegDeleteKey will also refuse if a subkey appeared.
  StrCpy $0 5
  System::Call 'advapi32::RegDeleteKeyW(p R1, w "$Wkn6Orphan") i .r0'
  System::Call 'advapi32::RegCloseKey(p r5)'
  StrCmp $0 0 event_flush
  StrCmp $0 2 event_flush
  Goto event_close_result
  event_flush:
  ; Keep the service's marks until the Event Log deletion is durable.
  StrCpy $0 5
  System::Call 'advapi32::RegFlushKey(p R1) i .r0'
  Goto event_close_result
  event_close_retry:
    System::Call 'advapi32::RegCloseKey(p r5)'
  event_close_result:
  System::Call 'advapi32::RegCloseKey(p R1)'
  StrCmp $0 0 event_done
  event_retry:
  Push "Could not remove Event Log source $Wkn6Orphan. Its Setup record was kept for retry."
  Call un.Wkn6RemovalLog
  SetErrors
  Return
  event_close_unproven:
    System::Call 'advapi32::RegCloseKey(p r5)'
    System::Call 'advapi32::RegCloseKey(p R1)'
    Goto event_unproven
  event_mark_failed:
    StrCmp $2 13 event_unproven
    StrCmp $2 234 event_unproven event_retry
  event_unproven:
    Push "Retained any Event Log source for $Wkn6Orphan: ownership could not be established."
    Call un.Wkn6RemovalLog
  event_done:
    ClearErrors
FunctionEnd

!undef KIT_QUERY_ACCESS
!undef KIT_SET_ACCESS
!undef KIT_FLUSH_ACCESS
