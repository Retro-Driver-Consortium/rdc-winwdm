; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

; A claim has the hash last installed and, during replacement, the hash of
; the staged successor. Either identifies the file after an interrupted move.
; The journal is in the Win32 receipt, even when the option has a native view.
!macro Wdm600ReadJournal name
  !insertmacro KitReadValue Str $Wdm600Old "${ARP}" "Wdm600${name}" w600_failed
  ${If} $2 != 0
  ${AndIf} $2 != 2
    Goto w600_failed
  ${EndIf}
  !insertmacro KitReadValue Str $Wdm600Pending "${ARP}" "Wdm600${name}Pending" w600_failed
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
    !insertmacro KitQueryDWORD "WdmApproximate"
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
  !insertmacro Wdm600ReadOption "${WDMREPORTKEY}" 1 $Wdm120ApproxBefore failed
  StrCpy $0 1
  ${If} $Wdm600Machine == amd64
    StrCpy $0 0x101
  ${EndIf}
  !insertmacro Wdm600ReadOption "${ARP}" r0 $Wdm600SoftwareBefore failed
  ClearErrors
  ${If} $Wdm600Level == 0
    !insertmacro DeleteKitValue "${WDMREPORTKEY}" "WdmApproximate" rollback
  ${Else}
    WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm600Level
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
  !insertmacro Wdm600FlushOption "${WDMREPORTKEY}" 3 rollback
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
    !insertmacro DeleteKitValue "${WDMREPORTKEY}" "WdmApproximate" system_failed
  ${Else}
    WriteRegDWORD HKLM "${WDMREPORTKEY}" "WdmApproximate" $Wdm120ApproxBefore
    IfErrors system_failed
  ${EndIf}
  !insertmacro Wdm600FlushOption "${WDMREPORTKEY}" 3 system_failed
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
  !insertmacro Wdm2000Claim WKW120L.SYS
  !insertmacro Wdm600CheckPayload WKW120L.SYS $Wdm2000Changed
  !insertmacro Wdm2000Claim WKW120U.SYS
  !insertmacro Wdm600CheckPayload WKW120U.SYS $Wdm2000Changed
  !insertmacro Wdm2000Claim WKW120A.SYS
  !insertmacro Wdm600CheckPayload WKW120A.SYS $Wdm2000Changed
  ; An adopted driver has copies of these three stubs, which a change would
  ; leave behind. WKW120.SYS has no copy: they find it by name, and a new one
  ; is loaded at the next start (record 0177, section 6.4).
  ${If} $Wdm2000Changed == 1
    Call Wdm600Unused
    IfErrors w600_failed
  ${EndIf}
  !insertmacro Wdm2000Claim WKW120.SYS
  !insertmacro Wdm600CheckPayload WKW120.SYS $Wdm2000Changed
  ${If} $Wdm2000Changed == 1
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

!ifdef L95 | LNT4
; WDMHOST and WINWDM.386 load the CNG stand-in from different folders.
Var Wdm600CngFolder
!macro Wdm600CngPath prefix
Function ${prefix}Wdm600CngPath
  StrCpy $Wdm600CngFolder "$INSTDIR"
  ${If} ${IsNT}
    StrCpy $Wdm600CngFolder "$SYSDIR\drivers"
  ${EndIf}
FunctionEnd
!macroend

; Puts the file on the disk, on Windows 95 by writing it again through the
; flushed handle (FlushSetupPath). Sets the error flag on failure and keeps
; $2 and $3.
!macro Wdm600CngFlushFile path
  !define CNG_FLUSH ${__COUNTER__}
  Push $2
  Push $3
  !insertmacro FlushSetupPath "${path}" cng_flush_failed_${CNG_FLUSH}
  ClearErrors
  Goto cng_flush_done_${CNG_FLUSH}
  cng_flush_failed_${CNG_FLUSH}:
  SetErrors
  cng_flush_done_${CNG_FLUSH}:
  Pop $3
  Pop $2
  !undef CNG_FLUSH
!macroend

; Makes the kit's record durable before a file step that depends on it
; (design record 0117): Windows 95 writes the registry to the disk later
; than the files, so a power cut after the step could keep the file and
; lose the record that names it. The key is opened to read and to set
; values (KEY_QUERY_VALUE, the right RegFlushKey is documented to need, with
; KEY_SET_VALUE, which Setup's writes already need). Sets the error flag
; when the key cannot be opened or flushed, and leaves it as it was
; otherwise; $2 and $3 are kept.
!macro Wdm600CngFunctions prefix payload
; The size and SHA-256 of the file $R0 names, "SIZE:DIGEST", in $R1, read
; through a handle that shares no writing while it is read: "" when the
; file is not there, "?" when it cannot be read.
Function ${prefix}Wdm600CngIdentity
  Push 1
  Call ${prefix}Wdm600CngIdentityShared
FunctionEnd

; As Wdm600CngIdentity, the handle's share mode taken off the stack: 0 shares
; nothing, so that no other handle is open on the file while it is read.
Function ${prefix}Wdm600CngIdentityShared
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
    Call ${prefix}Wdm600CngHeldId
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
; any companion the kit records: an identity no record holds, the file not the
; kit's; "?" when its size or its bytes cannot be read (GetFileSize's
; INVALID_FILE_SIZE with an error, a low word of all ones with no error
; being a size).
Function ${prefix}Wdm600CngHeldId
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
Function ${prefix}Wdm600CngCharIn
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
Function ${prefix}Wdm600CngIdForm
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
    Call ${prefix}Wdm600CngCharIn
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
    Call ${prefix}Wdm600CngCharIn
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

; Whether nothing is at the path $R0: $R1 1 when the system answers that
; the file or its folder is not found, 0 when something is there, "?" when
; that cannot be told (a denial). IfFileExists answers "not there" to both.
Function ${prefix}Wdm600CngAbsent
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

; Delete only after checking the same handle on NT. Windows 95 needs a
; closed handle for Delete, so it checks the file at the private name.
; Returns the observed identity in $R1. A matching identity means gone.
Function ${prefix}Wdm600CngDeletePrivate
  Push $2
  Push $R0
  ClearErrors
  ${If} ${IsNT}
    System::Call 'kernel32::CreateFile(t R7, i 0x80010000, i 0, p 0, i 3, i 0, p 0) p .R0 ?e'
    Pop $2
    ${If} $R0 == -1
      StrCpy $R1 ""
      StrCmp $2 2 done
      StrCmp $2 3 done failed
    ${EndIf}
    Push $R0
    Call ${prefix}Wdm600CngHeldId
    Pop $R1
    StrCpy $2 0
    ${If} $R1 == $R6
      System::Call 'ntdll::NtSetInformationFile(p R0, *l 0, *i 1, i 1, i 13) i .r2'
    ${EndIf}
    System::Call 'kernel32::CloseHandle(p R0)'
    StrCmp $2 0 0 failed
  ${Else}
    StrCpy $R0 $R7
    Push 0
    Call ${prefix}Wdm600CngIdentityShared
    ${If} $R1 == $R6
      Delete "$R7"
    ${EndIf}
  ${EndIf}
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 done
  StrCpy $R0 $R7
  Call ${prefix}Wdm600CngAbsent
  StrCmp $R1 1 0 failed
  StrCpy $R1 $R6
  Goto done
  failed:
    SetErrors
    Goto exit
  done:
    ClearErrors
  exit:
  Pop $R0
  Pop $2
FunctionEnd

Function ${prefix}Wdm600CngFlushRecord
  Push $2
  Push $3
  !insertmacro FlushSetupKey "${ARP}" failed
  ClearErrors
  Goto done
  failed:
    SetErrors
  done:
  Pop $3
  Pop $2
FunctionEnd

; Older T receipts named a temporary file. Accept only ns plus one to
; four hex digits and the .tmp suffix.
; Leave a validated basename in $R8 and the remaining identity in $R6.
Function ${prefix}Wdm600CngScratchForm
  Push $1
  Push $2
  StrCpy $1 2
  digit:
  StrCpy $2 $R6 1 $1
  StrCmp $2 "." suffix
  IntCmp $1 6 invalid 0 invalid
  Push "0123456789abcdef"
  Push $2
  Call ${prefix}Wdm600CngCharIn
  Pop $2
  StrCmp $2 1 0 invalid
  IntOp $1 $1 + 1
  Goto digit
  suffix:
  StrCmp $1 2 invalid
  StrCpy $2 $R6 5 $1
  StrCmp $2 ".tmp:" 0 invalid
  IntOp $1 $1 + 4
  StrCpy $R8 $R6 $1
  IntOp $1 $1 + 1
  StrCpy $R6 $R6 "" $1
  ClearErrors
  Goto done
  invalid:
  SetErrors
  done:
  Pop $2
  Pop $1
FunctionEnd

; One field in the WDM 6.00 record: T reserves extraction, Q records its
; flushed copy before its move, I records placement, R reserves removal.
; Earlier receipts used S and P for RDCCNG.NEW or T without a scratch name.
Function ${prefix}Wdm600CngRead
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  StrCpy $R8 ""
  !insertmacro KitReadValue Str $R6 "${ARP}" "Wdm600Cng" invalid
  StrCpy $R5 ""
  StrCmp $R6 "" valid
  StrCpy $R5 $R6 1
  StrCpy $R0 $R6 1 1
  StrCmp $R0 ":" 0 invalid
  StrCpy $R6 $R6 "" 2
  StrCmpS $R5 T 0 identity
  StrCpy $R0 $R6 11
  StrCmpS $R0 "RDCCNG.TMP:" 0 old_scratch
  StrCpy $R8 "RDCCNG.TMP"
  StrCpy $R6 $R6 "" 11
  Goto identity
  old_scratch:
  StrCpy $R0 $R6 2
  StrCmp $R0 "ns" 0 identity
  Call ${prefix}Wdm600CngScratchForm
  IfErrors invalid
  identity:
  Call ${prefix}Wdm600CngIdForm
  StrCmp $R0 1 0 invalid
  StrCmpS $R5 S valid
  StrCmpS $R5 P valid
  StrCmpS $R5 T valid
  StrCmpS $R5 Q valid
  StrCmpS $R5 I valid
  StrCmpS $R5 R valid
  invalid:
    SetErrors
    Goto exit
  valid:
    ClearErrors
  exit:
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
FunctionEnd

; Stage path for the receipt phase in $R5, returned in $R7.
Function ${prefix}Wdm600CngStagePath
  StrCpy $R7 "$Wdm600CngFolder\RDCCNG.STG"
  StrCmp $R5 S legacy
  StrCmp $R5 P legacy done
  legacy:
    StrCpy $R7 "$Wdm600CngFolder\RDCCNG.NEW"
  done:
FunctionEnd

Function ${prefix}Wdm600CngPayload
  InitPluginsDir
  ClearErrors
  SetOverwrite on
  File "/oname=$PLUGINSDIR\WDM600-CNG.BIN" "${payload}"
  SetOverwrite lastused
FunctionEnd

; Check the bytes on the open scratch handle in $R2. A complete copy
; can be checked against any recorded hash. A partial copy needs the
; original payload, which is available when the receipt names this build.
Function ${prefix}Wdm600CngScratchMatches
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $R2
  Call ${prefix}Wdm600CngHeldId
  Pop $R1
  StrCmp $R1 $R6 matched
  StrCpy $0 $R1 2
  StrCmp $0 "0:" matched
  StrCmp $R1 "?" mismatch
  StrCmp $R1 "LARGE" mismatch
  StrCmp $R6 "${WDM600_CNG_ID}" 0 mismatch
  Call ${prefix}Wdm600CngPayload
  IfErrors mismatch
  System::Call 'kernel32::SetFilePointer(p R2, i 0, p 0, i 0) i .r0'
  StrCmp $0 0 0 mismatch
  System::Call 'kernel32::CreateFile(t "$PLUGINSDIR\WDM600-CNG.BIN", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r1'
  StrCmp $1 -1 mismatch
  Push $1
  Call ${prefix}Wdm600CngHeldId
  Pop $R1
  StrCmp $R1 $R6 0 close
  System::Call 'kernel32::SetFilePointer(p r1, i 0, p 0, i 0) i .r0'
  StrCmp $0 0 0 close
  compare:
    System::Call 'kernel32::ReadFile(p R2, *i .r2, i 4, *i .r4, p 0) i .r0'
    StrCmp $0 0 close
    StrCmp $4 0 end_of_scratch
    System::Call 'kernel32::ReadFile(p r1, *i .r3, i r4, *i .r5, p 0) i .r6'
    StrCmp $6 0 close
    StrCmp $4 $5 0 close
    ; Ignore the unread high bytes of the last word.
    IntOp $0 $4 * 8
    IntOp $0 32 - $0
    IntOp $2 $2 << $0
    IntOp $3 $3 << $0
    IntCmp $2 $3 compare close close
  end_of_scratch:
    System::Call 'kernel32::CloseHandle(p r1)'
    Goto matched
  close:
    System::Call 'kernel32::CloseHandle(p r1)'
  mismatch:
    StrCpy $R1 0
    Goto done
  matched:
    StrCpy $R1 1
  done:
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

; NT binds deletion to the verified handle. Windows 95 needs both exclusive
; handles closed before deleting by name, so check again after truncation.
Function ${prefix}Wdm600CngRemoveScratch
  Push $2
  Push $R2
  StrCmp $R8 "" done
  StrCpy $R0 "$Wdm600CngFolder\$R8"
  System::Call 'kernel32::GetFileAttributesA(t R0) i .R1 ?e'
  Pop $2
  ${If} $R1 == -1
    StrCmp $2 2 done
    StrCmp $2 3 done failed
  ${EndIf}
  IntOp $R1 $R1 & 0x410
  StrCmp $R1 0 0 failed
  ${If} ${IsNT}
    StrCpy $2 0x80010000
  ${Else}
    StrCpy $2 0xc0000000
  ${EndIf}
  System::Call 'kernel32::CreateFile(t R0, i r2, i 0, p 0, i 3, i 0, p 0) p .R2'
  StrCmp $R2 -1 failed
  Call ${prefix}Wdm600CngScratchMatches
  StrCpy $2 0
  ${If} $R1 == 1
    ${If} ${IsNT}
      System::Call 'ntdll::NtSetInformationFile(p R2, *l 0, *i 1, i 1, i 13) i .r2'
    ${Else}
      System::Call 'kernel32::SetFilePointer(p R2, i 0, p 0, i 0) i .r2'
      ${If} $2 == 0
        System::Call 'kernel32::SetEndOfFile(p R2) i .R1'
      ${EndIf}
    ${EndIf}
  ${EndIf}
  System::Call 'kernel32::CloseHandle(p R2)'
  StrCmp $R1 1 0 failed
  StrCmp $2 0 0 failed
  ${IfNot} ${IsNT}
    System::Call 'kernel32::CreateFile(t R0, i 0x80000000, i 0, p 0, i 3, i 0, p 0) p .R2'
    StrCmp $R2 -1 failed
    System::Call 'kernel32::GetFileSize(p R2, *i .r2) i .R1'
    IntOp $2 $2 | $R1
    System::Call 'kernel32::CloseHandle(p R2) i .R1'
    StrCmp $R1 0 failed
    StrCmp $2 0 0 failed
    System::Call 'kernel32::DeleteFileA(t R0)'
  ${EndIf}
  Call ${prefix}Wdm600CngAbsent
  StrCmp $R1 1 done
  failed:
    StrCpy $R1 "Setup could not verify $R0 for the WDM 6.00 companion."
    Push $R1
    Call ${prefix}AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "$R1" /SD IDOK
    SetErrors
    Goto exit
  done:
    ClearErrors
  exit:
  Pop $R2
  Pop $2
FunctionEnd

; Keep the receipt until the private copy is gone.
Function ${prefix}Wdm600CngRemove
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Push $R7
  Push $R8
  Call ${prefix}Wdm600CngRead
  IfErrors failed
  StrCmp $R5 "" done
  Call ${prefix}Wdm600CngRemoveScratch
  IfErrors failed
  Call ${prefix}Wdm600CngStagePath
  StrCmp $R5 P pending
  StrCmp $R5 Q 0 staged
  pending:
  StrCpy $R0 $R7
  Call ${prefix}Wdm600CngIdentity
  StrCmp $R1 "" final
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 forget
  ; Before deleting the stage, stop the record claiming the final path.
  StrCmp $R5 P reserve_legacy
  StrCpy $R5 T
  Goto reserve_stage
  reserve_legacy:
  StrCpy $R5 S
  reserve_stage:
  WriteRegStr HKLM "${ARP}" "Wdm600Cng" "$R5:$R6"
  IfErrors failed
  Call ${prefix}Wdm600CngFlushRecord
  IfErrors failed
  staged:
  StrCmp $R5 S check_stage
  StrCmp $R5 T 0 final
  check_stage:
  StrCpy $R0 $R7
  Call ${prefix}Wdm600CngIdentity
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 take forget
  final:
  StrCpy $R7 "$Wdm600CngFolder\RDCCNG.OLD"
  StrCpy $R0 $R7
  Call ${prefix}Wdm600CngIdentity
  StrCmp $R1 "" check_final
  StrCmp $R5 R 0 failed
  StrCmp $R1 $R6 take failed
  check_final:
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.SYS"
  Call ${prefix}Wdm600CngIdentity
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 forget
  WriteRegStr HKLM "${ARP}" "Wdm600Cng" "R:$R6"
  IfErrors failed
  Call ${prefix}Wdm600CngFlushRecord
  IfErrors failed
  Rename "$Wdm600CngFolder\RDCCNG.SYS" "$R7"
  IfErrors failed
  take:
  Call ${prefix}Wdm600CngDeletePrivate
  IfErrors failed
  StrCmp $R1 $R6 forget
  ; A different file won the race to the private name. Restore it
  ; without replacing a file at the final name.
  StrCmp $R5 S forget
  StrCmp $R5 T forget
  StrCpy $R0 $R7
  Call ${prefix}Wdm600CngAbsent
  StrCmp $R1 1 forget
  Rename "$R7" "$Wdm600CngFolder\RDCCNG.SYS"
  IfErrors failed
  forget:
  !insertmacro DeleteKitValue "${ARP}" "Wdm600Cng" failed
  Call ${prefix}Wdm600CngFlushRecord
  IfErrors failed
  done:
  ClearErrors
  Goto exit
  failed:
  SetErrors
  exit:
  Pop $R8
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
FunctionEnd
!macroend

!macro Wdm600CngSetup
; Checks the system's own provider before consulting the companion paths.
; $R0 is the path checked. $R1 is 1 for absence, 0 for presence or ?
; when uncertain.
Function Wdm600CngNative
  ${If} ${IsNT}
    StrCpy $R0 "$SYSDIR\drivers\CNG.SYS"
    Call Wdm600CngAbsent
  ${Else}
    StrCpy $R0 "$SYSDIR\CNG.SYS"
    Call Wdm600CngAbsent
    ${If} $R1 == 1
      StrCpy $R0 "$Wdm600CngFolder\CNG.SYS"
      Call Wdm600CngAbsent
    ${EndIf}
  ${EndIf}
FunctionEnd

; A pending stage still at its name means the final file is foreign.
Function Wdm600CngPreflight
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Push $R7
  Push $R8
  Call Wdm600CngNative
  StrCmp $R1 0 done
  StrCmp $R1 1 0 failed
  Call Wdm600CngRead
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.SYS"
  IfErrors failed
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.OLD"
  Call Wdm600CngAbsent
  StrCmp $R1 1 stage
  StrCmp $R1 0 0 failed
  StrCmp $R5 R 0 failed
  stage:
  Call Wdm600CngStagePath
  StrCpy $R0 $R7
  Call Wdm600CngIdentity
  StrCmp $R1 "" final
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 staged
  ; An older extraction could be interrupted here. Its bytes do not prove
  ; ownership. Leave the file in place and check the new stage is free.
  StrCmp $R5 S 0 failed
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.STG"
  Call Wdm600CngAbsent
  StrCmp $R1 1 final failed
  staged:
  StrCmp $R5 S final
  StrCmp $R5 T final
  StrCmp $R5 P pending
  StrCmp $R5 Q 0 failed
  pending:
  StrCpy $R5 S
  final:
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.SYS"
  Call Wdm600CngIdentity
  StrCmp $R1 "" done
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 collision
  StrCmp $R5 I done
  StrCmp $R5 P done
  StrCmp $R5 Q done
  StrCmp $R5 R done
  collision:
  StrCpy $R1 "RDCCNG.SYS is already at $R0. Setup cannot add the WDM 6.00 companion."
  Goto report
  failed:
  StrCpy $R1 "Setup could not verify $R0 for the WDM 6.00 companion."
  report:
  Push $R1
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "$R1" /SD IDOK
  SetErrors
  Goto exit
  done:
  ClearErrors
  exit:
  Pop $R8
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
FunctionEnd

; Keep the receipt durable across each rename so maintenance can resume.
Function Wdm600CngApply
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Push $R7
  Push $R8
  Call Wdm600CngPreflight
  IfErrors failed
  Call Wdm600CngRead
  IfErrors failed
  Call Wdm600CngRemoveScratch
  IfErrors failed
  Call Wdm600CngNative
  StrCmp $R1 0 done
  StrCmp $R1 1 0 failed
  Call Wdm600CngStagePath
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.SYS"
  Call Wdm600CngIdentity
  StrCmp $R1 "" check_stage
  StrCmp $R1 $R6 0 failed
  ; A retry after a failed final flush must make the installed receipt durable.
  StrCmp $R5 I 0 not_installed
    ; An earlier kit's file is taken back by its receipt and this one placed.
    StrCmp $R6 "${WDM600_CNG_ID}" flush_installed prepare
  not_installed:
  StrCmp $R5 P check_moved
  StrCmp $R5 Q check_moved
  StrCmp $R5 R prepare failed
  check_moved:
  ; The final path can acquire a foreign file after preflight.
  StrCpy $R0 $R7
  Call Wdm600CngAbsent
  StrCmp $R1 1 placed failed
  check_stage:
  StrCmp $R5 S resume
  StrCmp $R5 P resume
  StrCmp $R5 T resume
  StrCmp $R5 Q 0 prepare
  resume:
  StrCpy $R0 $R7
  Call Wdm600CngIdentity
  StrCmp $R1 "" prepare
  StrCmp $R1 $R6 complete_stage
  StrCmp $R1 "?" failed
  StrCmp $R5 S prepare failed
  complete_stage:
  ; Resume this build's flushed stage. An older build is disposed of
  ; by its receipt before extracting the current payload.
  StrCmp $R6 "${WDM600_CNG_ID}" 0 prepare
  Goto flush_stage
  prepare:
  Call Wdm600CngRemove
  IfErrors failed
  StrCpy $R7 "$Wdm600CngFolder\RDCCNG.STG"
  StrCpy $R0 $R7
  Call Wdm600CngAbsent
  StrCmp $R1 1 0 failed
  StrCpy $R5 T
  ; Reserve the exact name before creating anything on the destination.
  StrCpy $R8 "$Wdm600CngFolder\RDCCNG.TMP"
  StrCpy $R0 $R8
  Call Wdm600CngAbsent
  StrCmp $R1 1 0 scratch_collision
  WriteRegStr HKLM "${ARP}" "Wdm600Cng" "T:RDCCNG.TMP:${WDM600_CNG_ID}"
  IfErrors failed
  Call Wdm600CngFlushRecord
  IfErrors failed
  Call Wdm600CngPayload
  IfErrors failed
  System::Call 'kernel32::CopyFileA(t "$PLUGINSDIR\WDM600-CNG.BIN", t R8, i 1) i .R1'
  StrCmp $R1 1 0 discard_scratch
  StrCpy $R0 $R8
  Call Wdm600CngIdentity
  StrCmp $R1 "${WDM600_CNG_ID}" 0 discard_scratch
  !insertmacro Wdm600CngFlushFile $R8
  IfErrors discard_scratch
  Rename "$R8" "$R7"
  IfErrors discard_scratch
  flush_stage:
  !insertmacro Wdm600CngFlushFile $R7
  IfErrors failed
  StrCmp $R5 S legacy_pending
  StrCmp $R5 P legacy_pending
  WriteRegStr HKLM "${ARP}" "Wdm600Cng" "Q:${WDM600_CNG_ID}"
  Goto pending
  legacy_pending:
  WriteRegStr HKLM "${ARP}" "Wdm600Cng" "P:${WDM600_CNG_ID}"
  pending:
  IfErrors failed
  Call Wdm600CngFlushRecord
  IfErrors failed
  Rename "$R7" "$Wdm600CngFolder\RDCCNG.SYS"
  IfErrors failed
  StrCpy $R0 "$Wdm600CngFolder\RDCCNG.SYS"
  Call Wdm600CngIdentity
  StrCmp $R1 "${WDM600_CNG_ID}" 0 failed
  StrCpy $R6 "${WDM600_CNG_ID}"
  placed:
  !insertmacro Wdm600CngFlushFile "$Wdm600CngFolder\RDCCNG.SYS"
  IfErrors failed
  WriteRegStr HKLM "${ARP}" "Wdm600Cng" "I:$R6"
  IfErrors failed
  flush_installed:
  Call Wdm600CngFlushRecord
  IfErrors failed
  done:
  ClearErrors
  Goto exit
  discard_scratch:
  Call Wdm600CngRemove
  Goto failed
  scratch_collision:
  StrCpy $R1 "Setup could not verify $R0 for the WDM 6.00 companion."
  Push $R1
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "$R1" /SD IDOK
  failed:
  SetErrors
  exit:
  Pop $R8
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
FunctionEnd
!macroend

!insertmacro Wdm600CngPath ""
!insertmacro Wdm600CngPath "un."
!insertmacro Wdm600CngFunctions "" "${WDM600_CNG_PAYLOAD}"
!insertmacro Wdm600CngFunctions "un." "${WDM600_CNG_PAYLOAD}"
!insertmacro Wdm600CngSetup
!endif
