; A Setup that another program runs through SETUP.EXE /REDIST (record 0220):
; the finer exit codes, and the mark that says a restart of Windows is
; outstanding, which every run writes.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!ifndef UPGRADE_WINDOWS
  !define UPGRADE_WINDOWS "$WINDIR"
!endif
!define RESTART_KEY "SOFTWARE\WINWDM-Restart"

; 1: the starter runs this Setup and holds the kit's mutex.
Var RedistRun
; The exit code of a stop that the starter tells from a failure.
Var RedistStop
; 1: what is running does not see what this run changed.
Var RestartNoted

!ifndef REDIST_LOCK
  !define REDIST_LOCK "WINWDM-Kit-Setup"
!endif

; The starter names the kit's mutex by the handle that this Setup inherited, so
; that a variable alone, in whatever program's environment, opens no lock. The
; handle is taken by it and given back by the mutex's name: that works when
; both are one mutex, and with no other. Uses $0 to $2.
!macro RedistRead
  StrCpy $RedistRun 0
  ClearErrors
  ReadEnvStr $0 "RDCWINWDM_REDIST"
  ${If} $0 != ""
    StrCpy $1 258
    System::Call 'kernel32::WaitForSingleObject(p $0, i 0) i .r1'
    ${If} $1 == 0
      StrCpy $1 0
      System::Call 'kernel32::CreateMutexA(p 0, i 0, t "${REDIST_LOCK}") p .r2'
      ${If} $2 != 0
        System::Call 'kernel32::ReleaseMutex(p $2) i .r1'
        System::Call 'kernel32::CloseHandle(p $2)'
      ${EndIf}
      ${If} $1 != 0
        StrCpy $RedistRun 1
      ${Else}
        System::Call 'kernel32::ReleaseMutex(p $0)'
      ${EndIf}
    ${EndIf}
    System::Call 'kernel32::SetEnvironmentVariableA(t "RDCWINWDM_REDIST", p 0)'
  ${EndIf}
  ClearErrors
!macroend

; After CreateMutexA: the starter's own mutex, there before this Setup, is none
; of another run's. Uses $0 (the handle) and $1 (the error).
!macro RedistHeld
  ${If} $RedistRun == 1
  ${AndIf} $1 == 183
    StrCpy $1 0
  ${EndIf}
!macroend

; The user has to close a program or restart Windows, and then runs it again.
Function RedistBusy
  StrCmp $RedistRun 1 0 done
    StrCpy $RedistStop 5
    SetErrorLevel 5
  done:
FunctionEnd

; Microsoft's KMDF files are in the way, and the program that runs this Setup
; does not answer for them.
Function RedistBlocked
  StrCmp $RedistRun 1 0 done
    StrCpy $RedistStop 4
    SetErrorLevel 4
  done:
FunctionEnd

; The mark (record 0220, section 4). On NT a key that lives until Windows
; ends; on 95, 98 and Me, which have none, a line that has Windows rename an
; empty file at its next start. The line is written past the profile cache
; and read back (issue 0041). Preserves the registers; the error flag says
; that there is no mark.
!macro RestartMarkFunctions prefix
Function ${prefix}RestartMark
  Push $0
  Push $1
  Push $2
  ClearErrors
  ${If} ${IsNT}
    StrCpy $0 1
    ; REG_OPTION_VOLATILE, KEY_SET_VALUE
    System::Call 'advapi32::RegCreateKeyExA(i 0x80000002, t "${RESTART_KEY}", i 0, p 0, i 1, i 2, p 0, *i .r1, *i .r2) i .r0'
    StrCmp $0 0 0 failed
    System::Call 'advapi32::RegCloseKey(i r1)'
    ClearErrors
    Goto done
  ${EndIf}
  Delete "${UPGRADE_WINDOWS}\WINWDM.RST"
  ClearErrors
  FileOpen $0 "${UPGRADE_WINDOWS}\WINWDM.RSN" w
  IfErrors failed
  FileClose $0
  GetFullPathName /SHORT $1 "${UPGRADE_WINDOWS}"
  StrCmp $1 "" failed
  StrCpy $2 $1 1 -1
  StrCmp $2 "\" 0 +2
    StrCpy $1 $1 -1
  FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
  WriteINIStr "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$1\WINWDM.RST" "$1\WINWDM.RSN"
  FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
  ClearErrors
  ReadINIStr $2 "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$1\WINWDM.RST"
  StrCmp $2 "$1\WINWDM.RSN" done
  failed:
    SetErrors
  done:
  Pop $2
  Pop $1
  Pop $0
FunctionEnd
; Nothing of the kit waits for a restart any more.
Function ${prefix}RestartUnmark
  ${If} ${IsNT}
    DeleteRegKey HKLM "${RESTART_KEY}"
    ClearErrors
    Return
  ${EndIf}
  Push $1
  Push $2
  GetFullPathName /SHORT $1 "${UPGRADE_WINDOWS}"
  StrCpy $2 $1 1 -1
  StrCmp $2 "\" 0 +2
    StrCpy $1 $1 -1
  IfFileExists "${UPGRADE_WINDOWS}\WININIT.INI" 0 no_ini
    FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
    DeleteINIStr "${UPGRADE_WINDOWS}\WININIT.INI" "rename" "$1\WINWDM.RST"
    FlushINI "${UPGRADE_WINDOWS}\WININIT.INI"
  no_ini:
  Delete "${UPGRADE_WINDOWS}\WINWDM.RSN"
  Delete "${UPGRADE_WINDOWS}\WINWDM.RST"
  ClearErrors
  Pop $2
  Pop $1
FunctionEnd
!macroend
