; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

; A claim has the hash last installed and, during replacement, the hash of
; the staged successor. Either identifies the file after an interrupted move.
; The journal is in the Win32 receipt, even when the option has a native view.
!macro Wdm600ReadJournal name
  !insertmacro Ndis620ReadValue Str $Wdm600Old "${ARP}" "Wdm600${name}" w600_failed
  ${If} $2 != 0
  ${AndIf} $2 != 2
    Goto w600_failed
  ${EndIf}
  !insertmacro Ndis620ReadValue Str $Wdm600Pending "${ARP}" "Wdm600${name}Pending" w600_failed
  ${If} $2 != 0
  ${AndIf} $2 != 2
    Goto w600_failed
  ${EndIf}
!macroend

!macro Wdm600ReadClaim prefix name
  !insertmacro Wdm600ReadJournal ${name}
  Push "$Wdm600Drivers\${name}"
  Call ${prefix}Wdm600FileHash
  IfErrors w600_failed
  StrCpy $Wdm600Live $Wdm600Hash
  ${If} $Wdm600Hash != ""
  ${AndIf} $Wdm600Hash != $Wdm600Old
  ${AndIf} $Wdm600Hash != $Wdm600Pending
    Goto w600_failed
  ${EndIf}
  Push "$Wdm600Drivers\${name}.WKS"
  Call ${prefix}Wdm600FileHash
  IfErrors w600_failed
  StrCpy $Wdm600TempHash $Wdm600Hash
  ; A pending claim reserves .WKS before CopyFile starts. Its bytes may
  ; be incomplete after an interruption. Without a claim, leave it alone.
  ${If} $Wdm600TempHash != ""
    StrLen $0 $Wdm600Pending
    StrCmp $0 64 0 w600_failed
  ${EndIf}
!macroend

!macro Wdm600RetireTemp name
  ClearErrors
  ${If} $Wdm600TempHash != ""
    Delete "$Wdm600Drivers\${name}.WKS"
    IfErrors w600_failed
    StrCpy $Wdm600TempHash ""
  ${EndIf}
  ${If} $Wdm600Pending != ""
    ; A completed move can still be identified only by Pending.
    ${If} $Wdm600Live == $Wdm600Pending
      WriteRegStr HKLM "${ARP}" "Wdm600${name}" "$Wdm600Pending"
      IfErrors w600_failed
      !insertmacro FlushSetupKey "${ARP}" w600_failed
    ${EndIf}
    !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}Pending" w600_failed
    !insertmacro FlushSetupKey "${ARP}" w600_failed
    StrCpy $Wdm600Pending ""
  ${EndIf}
!macroend

!macro Wdm600StageFile name
  !insertmacro Wdm600ReadClaim "" ${name}
  Push "$Wdm600Stage\${name}"
  Call Wdm600FileHash
  IfErrors w600_failed
  StrCmp $Wdm600Hash "" w600_failed
  StrCpy $Wdm600Wanted $Wdm600Hash
  ${If} $Wdm600Live == $Wdm600Wanted
  ${OrIf} $Wdm600TempHash != $Wdm600Wanted
  ${OrIf} $Wdm600Pending != $Wdm600Wanted
    !insertmacro Wdm600RetireTemp ${name}
  ${EndIf}
  ${If} $Wdm600Live != $Wdm600Wanted
    !insertmacro Wdm600PrepareMove ${name} "$Wdm600Stage\${name}"
  ${EndIf}
!macroend

!macro Wdm600PrepareMove name source
  WriteRegStr HKLM "${ARP}" "Wdm600${name}Pending" "$Wdm600Wanted"
  IfErrors w600_failed
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  ${If} $Wdm600TempHash == ""
    System::Call 'kernel32::CopyFileA(t "${source}", t "$Wdm600Drivers\${name}.WKS", i 1) i .r0'
    StrCmp $0 1 0 w600_failed
  ${EndIf}
  Push "$Wdm600Drivers\${name}.WKS"
  Call Wdm600FileHash
  IfErrors w600_failed
  StrCmp $Wdm600Hash $Wdm600Wanted 0 w600_failed
  !insertmacro FlushSetupPath "$Wdm600Drivers\${name}.WKS" w600_failed
  StrCpy $Wdm600Pending $Wdm600Wanted
!macroend

!macro Wdm600PublishFile name
  !insertmacro Wdm600ReadClaim "" ${name}
  Push "$Wdm600Stage\${name}"
  Call Wdm600FileHash
  IfErrors w600_failed
  StrCmp $Wdm600Hash "" w600_failed
  ${If} $Wdm600Live != $Wdm600Hash
    StrCmp $Wdm600TempHash $Wdm600Hash 0 w600_failed
    StrCmp $Wdm600Pending $Wdm600Hash 0 w600_failed
    !insertmacro Wdm600Move ${name}
  ${Else}
    StrCmp $Wdm600TempHash "" 0 w600_failed
  ${EndIf}
  ${If} $Wdm600Pending != ""
    !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}Pending" w600_failed
  ${EndIf}
!macroend

!macro Wdm600Move name
  ; Same-directory replacement with MOVEFILE_REPLACE_EXISTING |
  ; MOVEFILE_WRITE_THROUGH. A failed move leaves the old file in place.
  StrCpy $1 8
  ${If} $Wdm600Live != ""
    StrCpy $1 9
  ${EndIf}
  System::Call 'kernel32::MoveFileExA(t "$Wdm600Drivers\${name}.WKS", t "$Wdm600Drivers\${name}", i r1) i .r0'
  StrCmp $0 1 0 w600_failed
  ClearErrors
  WriteRegStr HKLM "${ARP}" "Wdm600${name}" "$Wdm600Pending"
  IfErrors w600_failed
  !insertmacro FlushSetupKey "${ARP}" w600_failed
!macroend

!macro Wdm600RemoveFile prefix name
  !insertmacro Wdm600ReadClaim "${prefix}" ${name}
  ClearErrors
  ${If} $Wdm600TempHash != ""
    Delete "$Wdm600Drivers\${name}.WKS"
    IfErrors w600_failed
  ${EndIf}
  ${If} $Wdm600Live != ""
    Delete "$Wdm600Drivers\${name}"
    IfErrors w600_failed
  ${EndIf}
  !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}Pending" w600_failed
  !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}" w600_failed
!macroend

; Read each view before changing either. Keep absence distinct from DWORD 0.
!macro Wdm600ReadOption key access value failure
  StrCpy ${value} ""
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i ${access}, *i .r3) i .r2'
  ${If} $2 == 0
    StrCpy $7 $3
    StrCpy $2 5
    !insertmacro Ndis620QueryDWORD "WdmApproximate"
    System::Call 'advapi32::RegCloseKey(i r7)'
  ${EndIf}
  ${If} $2 == 0
    StrCpy ${value} $4
  ${ElseIf} $2 != 2
    Goto ${failure}
  ${EndIf}
!macroend

; An absent key has no option to flush. System calls use explicit access
; flags because they do not inherit NSIS's SetRegView.
!macro Wdm600FlushOption key access failure
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${key}", i 0, i ${access}, *i .r3) i .r2'
  ${If} $2 != 2
    StrCmp $2 0 0 ${failure}
    StrCpy $2 5
    System::Call 'advapi32::RegFlushKey(i r3) i .r2'
    System::Call 'advapi32::RegCloseKey(i r3)'
    StrCmp $2 0 0 ${failure}
  ${EndIf}
!macroend

!macro Wdm600DeleteNativeOption failure
  ; System plug-in calls do not inherit NSIS's SetRegView.
  StrCpy $2 5
  System::Call 'advapi32::RegOpenKeyExA(i 0x80000002, t "${ARP}", i 0, i 0x102, *i .r3) i .r2'
  ${If} $2 == 0
    StrCpy $2 5
    System::Call 'advapi32::RegDeleteValueA(i r3, t "WdmApproximate") i .r2'
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
  ${If} $2 != 0
  ${AndIf} $2 != 2
  ${AndIf} $2 != 3
    Goto ${failure}
  ${EndIf}
!macroend

!macro Wdm600Functions prefix
Function ${prefix}Wdm600NativeMachine
  StrCpy $Wdm600Machine ""
  ; The supported Windows 2000 path is x86 and lacks GetNativeSystemInfo.
  ${If} $LevelSystem == "WIN2000"
    StrCpy $Wdm600Machine x86
    Return
  ${EndIf}
  ; SYSTEM_INFO is 36 bytes in this Win32 installer (WDK 7.1 winbase.h).
  System::Alloc 36
  Pop $1
  StrCmp $1 0 fallback
  ; The API returns void. A sentinel distinguishes a missing result from x86.
  StrCpy $0 -1
  System::Call '*$1(i -1)'
  System::Call 'kernel32::GetNativeSystemInfo(p r1) v'
  System::Call '*$1(i .r0)'
  System::Free $1
  ; The low word of the first DWORD is wProcessorArchitecture.
  IntOp $0 $0 & 0xffff
  ${If} $0 == 0
    StrCpy $Wdm600Machine x86
  ${ElseIf} $0 == 9
    StrCpy $Wdm600Machine amd64
  ${EndIf}
  StrCmp $0 65535 0 done
  fallback:
    ; Prefer the WOW64 native architecture to the process architecture.
    ReadEnvStr $0 "PROCESSOR_ARCHITEW6432"
    StrCmp $0 "" 0 env_machine
    ReadEnvStr $0 "PROCESSOR_ARCHITECTURE"
  env_machine:
    ${If} $0 == "AMD64"
      StrCpy $Wdm600Machine amd64
    ${ElseIf} $0 == "x86"
      StrCpy $Wdm600Machine x86
    ${EndIf}
  done:
    ClearErrors
FunctionEnd

Function ${prefix}Wdm600NativeFiles
  ClearErrors
  StrCpy $Wdm600Drivers "$WINDIR\System32\Drivers"
  StrCmp $Wdm600Machine x86 done
  StrCmp $Wdm600Machine amd64 0 failed
  StrCmp $Wdm600Redirected 1 done
  StrCpy $0 0
  System::Call 'kernel32::Wow64DisableWow64FsRedirection(*p .r1) i .r0'
  ${If} $0 == 1
    StrCpy $Wdm600Cookie $1
    StrCpy $Wdm600Redirected 1
  ${Else}
    Goto failed
  ${EndIf}
  done:
    Return
  failed:
    SetErrors
FunctionEnd

Function ${prefix}Wdm600RestoreFiles
  ${If} $Wdm600Redirected == 1
    System::Call 'kernel32::Wow64RevertWow64FsRedirection(p $Wdm600Cookie) i .r0'
    ${If} $0 == 1
      StrCpy $Wdm600Redirected ""
    ${Else}
      SetErrors
    ${EndIf}
  ${EndIf}
FunctionEnd

Function ${prefix}Wdm600FileHash
  Pop $0
  ClearErrors
  StrCpy $Wdm600Hash ""
  ; Only file-not-found is absence. An inaccessible path must stop a write.
  System::Call 'kernel32::CreateFileA(t r0, i 0x80000000, i 1, p 0, i 3, i 0x80, p 0) p .r1 ?e'
  Pop $2
  ${If} $1 == -1
    ${If} $2 != 2
      SetErrors
    ${EndIf}
    Return
  ${EndIf}
  Push $1
  Call ${prefix}KmdfSha256
  Pop $Wdm600Hash
  System::Call 'kernel32::CloseHandle(p r1)'
  StrCmp $Wdm600Hash "" 0 +2
    SetErrors
FunctionEnd

Function ${prefix}Wdm600Take
  ClearErrors
  ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 mark' $0
  IfErrors failed
  StrCmp $0 0 0 failed
  StrCpy $Wdm120Held 1
  Return
  failed:
    SetErrors
FunctionEnd

Function ${prefix}Wdm600Unused
  ClearErrors
  ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse' $0
  IfErrors failed
  StrCmp $0 0 0 failed
  ExecWait '"$INSTDIR\HOST\HOSTCTL.EXE" wdm120 inuse-kmdf' $0
  IfErrors failed
  StrCmp $0 0 0 failed
  Return
  failed:
    SetErrors
FunctionEnd

; The installer holds Wdm120Busy. Publish the authoritative SYSTEM
; option first and restore both snapshots if any write or flush fails.
Function ${prefix}WdmNtPublish
  !insertmacro Wdm600ReadOption "${N51REPORTKEY}" 1 $Wdm120ApproxBefore failed
  StrCpy $0 1
  ${If} $Wdm600Machine == amd64
    StrCpy $0 0x101
  ${EndIf}
  !insertmacro Wdm600ReadOption "${ARP}" r0 $Wdm600SoftwareBefore failed
  ClearErrors
  ${If} $Wdm600Level == 0
    !insertmacro DeleteKitValue "${N51REPORTKEY}" "WdmApproximate" rollback
  ${Else}
    WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm600Level
    IfErrors rollback
  ${EndIf}
  StrCpy $0 3
  ${If} $Wdm600Machine == amd64
    SetRegView 64
    StrCpy $0 0x103
  ${EndIf}
  ${If} $Wdm600Level == 0
    ${If} $Wdm600Machine == amd64
      !insertmacro Wdm600DeleteNativeOption rollback
    ${Else}
      !insertmacro DeleteKitValue "${ARP}" "WdmApproximate" rollback
    ${EndIf}
  ${Else}
    WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Wdm600Level
    IfErrors rollback
  ${EndIf}
  SetRegView 32
  !insertmacro Wdm600FlushOption "${N51REPORTKEY}" 3 rollback
  !insertmacro Wdm600FlushOption "${ARP}" r0 rollback
  ClearErrors
  Return
  rollback:
    SetRegView 32
    Call ${prefix}Wdm600UndoPublish
  failed:
    SetErrors
FunctionEnd

Function ${prefix}Wdm600UndoPublish
  ClearErrors
  ${If} $Wdm120ApproxBefore == ""
    !insertmacro DeleteKitValue "${N51REPORTKEY}" "WdmApproximate" system_failed
  ${Else}
    WriteRegDWORD HKLM "${N51REPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore
    IfErrors system_failed
  ${EndIf}
  !insertmacro Wdm600FlushOption "${N51REPORTKEY}" 3 system_failed
  Goto software
  system_failed:
    DetailPrint "Setup could not restore the previous SYSTEM WdmApproximate value."
  software:
    ClearErrors
    StrCpy $0 3
    ${If} $Wdm600Machine == amd64
      SetRegView 64
      StrCpy $0 0x103
    ${EndIf}
    ${If} $Wdm600SoftwareBefore != ""
      WriteRegDWORD HKLM "${ARP}" "WdmApproximate" $Wdm600SoftwareBefore
      IfErrors software_failed
    ${ElseIf} $Wdm600Machine == amd64
      !insertmacro Wdm600DeleteNativeOption software_failed
    ${Else}
      !insertmacro DeleteKitValue "${ARP}" "WdmApproximate" software_failed
    ${EndIf}
    SetRegView 32
    !insertmacro Wdm600FlushOption "${ARP}" r0 software_failed
    Return
  software_failed:
    SetRegView 32
    DetailPrint "Setup could not restore the previous SOFTWARE WdmApproximate value."
FunctionEnd

Function ${prefix}Wdm600Remove
  ; Keep a pending receipt until both files are gone. Disable the option
  ; before deleting either template so a partial removal can be retried.
  Call ${prefix}Wdm600Unused
  IfErrors w600_failed
  Call ${prefix}Wdm600NativeFiles
  IfErrors w600_failed
  !insertmacro Wdm600ReadClaim "${prefix}" WKS600L.SYS
  !insertmacro Wdm600ReadClaim "${prefix}" WKS600U.SYS
  WriteRegDWORD HKLM "${ARP}" "Wdm600Templates" 1
  IfErrors w600_failed
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  StrCpy $Wdm600Level 0
  Call ${prefix}WdmNtPublish
  IfErrors w600_failed
!if "${prefix}" == "un."
  ${If} $Wdm600Machine == amd64
    SetRegView 64
    DeleteRegKey /ifempty HKLM "${ARP}"
    SetRegView 32
  ${EndIf}
!endif
  !insertmacro Wdm600RemoveFile "${prefix}" WKS600L.SYS
  !insertmacro Wdm600RemoveFile "${prefix}" WKS600U.SYS
  Call ${prefix}Wdm600RestoreFiles
  IfErrors w600_failed
  !insertmacro DeleteKitValue "${ARP}" "Wdm600Templates" w600_failed
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  Return
  w600_failed:
    Call ${prefix}Wdm600RestoreFiles
    SetErrors
FunctionEnd
!macroend

!insertmacro Wdm600Functions ""
!insertmacro Wdm600Functions "un."

!macro Wdm600CheckPayload name changed
  !insertmacro Wdm600ReadClaim "" ${name}
  Push "$Wdm600Stage\${name}"
  Call Wdm600FileHash
  IfErrors w600_failed
  StrCmp $Wdm600Hash "" w600_failed
  ${If} $Wdm600Hash != $Wdm600Live
    StrCpy ${changed} 1
  ${EndIf}
!macroend

Function Wdm600Commit
  Call Wdm600NativeFiles
  IfErrors w600_failed
  StrCpy $Wdm600Changed ""
  !insertmacro Wdm600CheckPayload WKS600L.SYS $Wdm600Changed
  !insertmacro Wdm600CheckPayload WKS600U.SYS $Wdm600Changed
  ${If} $Wdm600Changed == 1
    Call Wdm600RestoreFiles
    IfErrors w600_failed
    Call Wdm600Unused
    IfErrors w600_failed
    Call Wdm600NativeFiles
    IfErrors w600_failed
  ${EndIf}
  WriteRegDWORD HKLM "${ARP}" "Wdm600Templates" 1
  IfErrors w600_failed
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  !insertmacro Wdm600StageFile WKS600L.SYS
  !insertmacro Wdm600StageFile WKS600U.SYS
  !insertmacro Wdm600PublishFile WKS600L.SYS
  !insertmacro Wdm600PublishFile WKS600U.SYS
  Call Wdm600RestoreFiles
  IfErrors w600_failed
  StrCpy $Wdm600Level 2
  Call WdmNtPublish
  IfErrors w600_failed
  WriteRegDWORD HKLM "${ARP}" "Wdm600Templates" 2
  IfErrors undo_publish
  !insertmacro FlushSetupKey "${ARP}" undo_publish
  Return
  undo_publish:
    Call Wdm600UndoPublish
    ; Keep the templates with a pending receipt for repair or removal.
    ClearErrors
    WriteRegDWORD HKLM "${ARP}" "Wdm600Templates" 1
    IfErrors w600_failed
    !insertmacro FlushSetupKey "${ARP}" w600_failed
  w600_failed:
    Call Wdm600RestoreFiles
    SetErrors
FunctionEnd

; The four-file Windows 2000 receipt pre-dates the hash journal. An intact
; placement record is the ownership proof for the inherited files.
!macro Wdm2000Claim name
  !insertmacro Wdm600ReadJournal ${name}
  ${If} $Wdm600Old == ""
  ${AndIf} $Wdm600Pending == ""
    Push "$Wdm600Drivers\${name}"
    Call Wdm600FileHash
    IfErrors w600_failed
    ${If} $Wdm600Hash != ""
      WriteRegStr HKLM "${ARP}" "Wdm600${name}" "$Wdm600Hash"
      IfErrors w600_failed
    ${EndIf}
  ${EndIf}
!macroend

!macro Wdm2000BackUp name
  !insertmacro Wdm600ReadClaim "" ${name}
  ${If} $Wdm600Live != ""
    System::Call 'kernel32::CopyFileA(t "$Wdm600Drivers\${name}", t "$Wdm600Stage\${name}.OLD", i 1) i .r0'
    StrCmp $0 1 0 w600_failed
    Push "$Wdm600Stage\${name}.OLD"
    Call Wdm600FileHash
    IfErrors w600_failed
    StrCmp $Wdm600Hash $Wdm600Live 0 w600_failed
  ${EndIf}
!macroend

!macro Wdm2000Restore name
Function Wdm2000Restore_${name}
  !insertmacro Wdm600ReadClaim "" ${name}.SYS
  !insertmacro Wdm600RetireTemp ${name}.SYS
  ${If} $Wdm2000Changed == 1
    Push "$Wdm600Stage\${name}.SYS.OLD"
    Call Wdm600FileHash
    IfErrors w600_failed
    ${If} $Wdm600Hash != $Wdm600Live
      ${If} $Wdm600Hash == ""
        !insertmacro Wdm600RemoveFile "" ${name}.SYS
      ${Else}
        StrCpy $Wdm600Wanted $Wdm600Hash
        !insertmacro Wdm600PrepareMove ${name}.SYS "$Wdm600Stage\${name}.SYS.OLD"
        !insertmacro Wdm600Move ${name}.SYS
        !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}.SYSPending" w600_failed
      ${EndIf}
    ${EndIf}
  ${EndIf}
  ClearErrors
  Return
  w600_failed:
    SetErrors
FunctionEnd
!macroend

!insertmacro Wdm2000Restore WKW120
!insertmacro Wdm2000Restore WKW120L
!insertmacro Wdm2000Restore WKW120U
!insertmacro Wdm2000Restore WKW120A

!macro Wdm2000TryRestore name
  ClearErrors
  Call Wdm2000Restore_${name}
  IfErrors 0 +2
    StrCpy $Wdm2000BackedUp 2
!macroend

Function Wdm2000Rollback
  ; Persist the claims from publication before any restore changes a file.
  ; A blocked file still leaves the other entries safe to roll back.
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  !insertmacro Wdm2000TryRestore WKW120A
  !insertmacro Wdm2000TryRestore WKW120U
  !insertmacro Wdm2000TryRestore WKW120L
  !insertmacro Wdm2000TryRestore WKW120
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  StrCmp $Wdm2000BackedUp 2 w600_failed
  ClearErrors
  Return
  w600_failed:
    SetErrors
FunctionEnd

Function Wdm2000Commit
  StrCpy $Wdm600Drivers "$SYSDIR\drivers"
  StrCpy $Wdm2000Changed ""
  StrCpy $Wdm2000BackedUp ""
  !insertmacro Wdm2000Claim WKW120.SYS
  !insertmacro Wdm600CheckPayload WKW120.SYS $Wdm2000Changed
  !insertmacro Wdm2000Claim WKW120L.SYS
  !insertmacro Wdm600CheckPayload WKW120L.SYS $Wdm2000Changed
  !insertmacro Wdm2000Claim WKW120U.SYS
  !insertmacro Wdm600CheckPayload WKW120U.SYS $Wdm2000Changed
  !insertmacro Wdm2000Claim WKW120A.SYS
  !insertmacro Wdm600CheckPayload WKW120A.SYS $Wdm2000Changed
  ${If} $Wdm2000Changed == 1
    Call Wdm600Unused
    IfErrors w600_failed
    !insertmacro Wdm2000BackUp WKW120.SYS
    !insertmacro Wdm2000BackUp WKW120L.SYS
    !insertmacro Wdm2000BackUp WKW120U.SYS
    !insertmacro Wdm2000BackUp WKW120A.SYS
  ${EndIf}
  ; Until here only live ownership was recorded. Rollback may use .OLD
  ; only after all backups for changed payloads have been verified.
  StrCpy $Wdm2000BackedUp 1
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  !insertmacro Wdm600StageFile WKW120.SYS
  !insertmacro Wdm600StageFile WKW120L.SYS
  !insertmacro Wdm600StageFile WKW120U.SYS
  !insertmacro Wdm600StageFile WKW120A.SYS
  !insertmacro Wdm600PublishFile WKW120.SYS
  !insertmacro Wdm600PublishFile WKW120L.SYS
  !insertmacro Wdm600PublishFile WKW120U.SYS
  !insertmacro Wdm600PublishFile WKW120A.SYS
  !insertmacro FlushSetupKey "${ARP}" w600_failed
  StrCpy $Wdm600Level $Approximate
  Call WdmNtPublish
  IfErrors w600_failed
  ClearErrors
  Return
  w600_failed:
    ${If} $Wdm2000BackedUp == 1
      Call Wdm2000Rollback
      ${If} ${Errors}
        StrCpy $Wdm2000BackedUp 2
        DetailPrint "Setup could not restore all previous WDM files. Backups are in $Wdm600Stage."
      ${EndIf}
    ${EndIf}
    SetErrors
FunctionEnd

!macro Wdm2000CheckRemoval prefix name
  !insertmacro Wdm600ReadJournal ${name}
  ${If} $Wdm600Old != ""
  ${OrIf} $Wdm600Pending != ""
  ${OrIf} ${FileExists} "$Wdm600Drivers\${name}.WKS"
    !insertmacro Wdm600ReadClaim "${prefix}" ${name}
    !insertmacro Wdm600RetireTemp ${name}
  ${EndIf}
!macroend

!macro Wdm2000DropClaim name failure
  !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}Pending" ${failure}
  !insertmacro DeleteKitValue "${ARP}" "Wdm600${name}" ${failure}
!macroend

!macro Wdm2000DropClaims failure
  !insertmacro Wdm2000DropClaim WKW120.SYS ${failure}
  !insertmacro Wdm2000DropClaim WKW120L.SYS ${failure}
  !insertmacro Wdm2000DropClaim WKW120U.SYS ${failure}
  !insertmacro Wdm2000DropClaim WKW120A.SYS ${failure}
  !insertmacro FlushSetupKey "${ARP}" ${failure}
!macroend

!macro Wdm2000ClaimCleanup prefix
Function ${prefix}Wdm2000CheckClaims
  ; Preserve live-file hashes until all deletions have been verified.
  StrCpy $Wdm600Drivers "$SYSDIR\drivers"
  !insertmacro Wdm2000CheckRemoval "${prefix}" WKW120.SYS
  !insertmacro Wdm2000CheckRemoval "${prefix}" WKW120L.SYS
  !insertmacro Wdm2000CheckRemoval "${prefix}" WKW120U.SYS
  !insertmacro Wdm2000CheckRemoval "${prefix}" WKW120A.SYS
  ClearErrors
  Return
  w600_failed:
    SetErrors
FunctionEnd
!macroend

!insertmacro Wdm2000ClaimCleanup ""
!insertmacro Wdm2000ClaimCleanup "un."
