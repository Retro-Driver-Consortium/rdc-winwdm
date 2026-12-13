; Windows 95 multimedia presentation (design record 0049, section 3).
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!define WINMM95 "Software\WdmKit\Winmm95"
!define WINMM95_ROOT "Enum\ROOT\WDMWINMM"
!define WINMM95_CLASS "System\CurrentControlSet\Services\Class"
Var Winmm95MediaClass
!define WINMM95_DRIVER "WDMWAV16.DRV"
!define WINMM95_OLD "WKWAVOLD.DRV"
Var Winmm95Made
Var Winmm95Backup
Var Winmm95Copied
Var Winmm95WasOwned
Var Winmm95Staged
Var Winmm95Wave
Var Winmm95Midi

; WININIT.INI can contain multiple NUL lines under [rename].
!macro Winmm95Pending PREFIX
Function ${PREFIX}Winmm95Pending
  ; $0 is the absolute short path. Return 1, 0, or -1 for open failure.
  StrCpy $4 0
  StrCpy $3 0
  IfFileExists "$WINDIR\WININIT.INI" 0 done
  ClearErrors
  FileOpen $1 "$WINDIR\WININIT.INI" r
  IfErrors unreadable
  loop:
    ClearErrors
    FileRead $1 $2
    IfErrors close
    StrCmp $2 "[rename]$\r$\n" rename
    StrCmp $2 "[rename]$\n" rename
    StrCpy $5 $2 1
    StrCmp $5 "[" other
    StrCmp $3 1 0 loop
    StrCmp $2 "NUL=$0$\r$\n" found
    StrCmp $2 "NUL=$0$\n" found
    StrCmp $2 "NUL=$0" found loop
  rename:
    StrCpy $3 1
    Goto loop
  other:
    StrCpy $3 0
    Goto loop
  found:
    StrCpy $4 1
  close:
    FileClose $1
    Goto done
  unreadable:
    StrCpy $4 -1
  done:
FunctionEnd
!macroend

!insertmacro Winmm95Pending ""
!insertmacro Winmm95Pending "un."

!define WINMM95_PRESENTATIONS "${WINMM95}\Presentations"

!macro Winmm95Aliases PREFIX
Function ${PREFIX}Winmm95Aliases
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 0 done
  ReadRegStr $Winmm95Midi HKLM "${WINMM95}" "Midi"
  ReadRegStr $Winmm95Wave HKLM "${WINMM95}" "Wave"
  StrCmp $Winmm95Midi "" wave
  ReadINIStr $0 "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Midi"
  StrCmp $0 "${WINMM95_DRIVER}" 0 wave
  ClearErrors
  DeleteINIStr "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Midi"
  IfErrors retry
  wave:
  StrCmp $Winmm95Wave "" done
  ReadINIStr $0 "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Wave"
  StrCmp $0 "${WINMM95_DRIVER}" 0 done
  ClearErrors
  DeleteINIStr "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Wave"
  IfErrors retry
  done:
  ClearErrors
  Return
  retry:
  SetErrors
FunctionEnd
!macroend

!insertmacro Winmm95Aliases ""
!insertmacro Winmm95Aliases "un."

!macro Winmm95Retire PREFIX
Function ${PREFIX}Winmm95Retire
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 1 0 check
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Enabled"
  IfErrors retry
  check:
  EnumRegValue $0 HKLM "${WINMM95_PRESENTATIONS}" 0
  StrCmp $0 "" done
  GetFullPathName /SHORT $0 "$INSTDIR\AUDIO\${WINMM95_DRIVER}"
  StrCmp $0 "" retry
  ExecWait '"$WINDIR\RUNDLL.EXE" $0,REMOVEMEDIA RETIRE'
  ; CONFIGMG may deliver the appy callback after the helper returns.
  StrCpy $5 20
  wait:
  EnumRegValue $0 HKLM "${WINMM95_PRESENTATIONS}" 0
  StrCmp $0 "" done
  Sleep 100
  IntOp $5 $5 - 1
  StrCmp $5 0 0 wait
  SetRebootFlag true
  retry:
  SetErrors
  Return
  done:
  DeleteRegKey /ifempty HKLM "${WINMM95_PRESENTATIONS}"
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Retire ""
!insertmacro Winmm95Retire "un."

!macro Winmm95Remove PREFIX
Function ${PREFIX}Winmm95Remove
  Call ${PREFIX}Winmm95Retire
  IfErrors retry
  EnumRegKey $0 HKLM "${WINMM95_ROOT}" 0
  StrCmp $0 "" 0 retry
  Call ${PREFIX}Winmm95Aliases
  IfErrors retry
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 driver
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 driver
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 driver
  ReadRegStr $0 HKLM "${WINMM95}" "MediaClass"
  StrCmp $0 "" done
  driver:
  ReadRegStr $0 HKLM "${WINMM95}" "Pending"
  StrCmp $0 "" delete
  Call ${PREFIX}Winmm95Pending
  StrCmp $4 -1 retry
  StrCmp $4 1 reboot
  delete:
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  ClearErrors
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  ClearErrors
  GetFullPathName /SHORT $0 "$SYSDIR\${WINMM95_DRIVER}"
  IfErrors retry
  StrCmp $0 "" retry
  WriteRegStr HKLM "${WINMM95}" "Pending" "$0"
  IfErrors retry
  ; On Windows 95 NSIS appends a short-path deletion to WININIT.INI.
  Delete /REBOOTOK "$SYSDIR\${WINMM95_DRIVER}"
  ReadRegStr $0 HKLM "${WINMM95}" "Pending"
  Call ${PREFIX}Winmm95Pending
  StrCmp $4 1 reboot
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" retry clear
  reboot:
  SetRebootFlag true
  ClearErrors
  Return
  clear:
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Owned"
  DeleteRegValue HKLM "${WINMM95}" "Wave"
  DeleteRegValue HKLM "${WINMM95}" "Midi"
  DeleteRegValue HKLM "${WINMM95}" "MediaClass"
  DeleteRegValue HKLM "${WINMM95}" "Pending"
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 done
  ClearErrors
  Delete "$SYSDIR\${WINMM95_OLD}"
  IfFileExists "$SYSDIR\${WINMM95_OLD}" retry
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  Goto done
  retry:
  SetErrors
  Return
  done:
  DeleteRegKey /ifempty HKLM "${WINMM95}"
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Remove ""
!insertmacro Winmm95Remove "un."

!macro Winmm95RemoveMedia PREFIX
Function ${PREFIX}Winmm95FindMedia
  ReadRegStr $Winmm95MediaClass HKLM "${WINMM95}" "MediaClass"
  EnumRegKey $1 HKLM "${WINMM95_ROOT}" 0
  StrCmp $1 "" done
  EnumRegKey $0 HKLM "${WINMM95_ROOT}" 1
  StrCmp $0 "" 0 retry
  ReadRegStr $2 HKLM "${WINMM95_ROOT}\$1" "Driver"
  StrCpy $0 $2 6
  StrCmp $0 "MEDIA\" 0 retry
  StrLen $0 $2
  StrCmp $0 10 0 retry
  StrCmp $Winmm95MediaClass "" check_class
  StrCmp $Winmm95MediaClass $2 0 retry
  check_class:
  ReadRegStr $0 HKLM "${WINMM95_CLASS}\$2" "WkWinmm95"
  StrCmp $0 "${WINMM95_DRIVER}" 0 retry
  ReadRegStr $0 HKLM "${WINMM95_CLASS}\$2\Drivers\wave" "Driver"
  StrCmp $0 "${WINMM95_DRIVER}" 0 retry
  ReadRegStr $0 HKLM "${WINMM95_CLASS}\$2\Drivers\midi" "Driver"
  StrCmp $0 "${WINMM95_DRIVER}" 0 retry
  StrCpy $Winmm95MediaClass $2
  done:
  ClearErrors
  Return
  retry:
  SetErrors
FunctionEnd

Function ${PREFIX}Winmm95RemoveMedia
  ; Save the exact marked class link before SETUPX removes the instance.
  ; A retry can then finish after the devnode or class key has vanished.
  Call ${PREFIX}Winmm95FindMedia
  IfErrors retry
  StrCmp $1 "" class
  ClearErrors
  WriteRegStr HKLM "${WINMM95}" "MediaClass" "$2"
  IfErrors retry
  StrCpy $Winmm95MediaClass $2
  ClearErrors
  StrCpy $0 "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$0" short_path
  StrCpy $0 "$INSTDIR\AUDIO\${WINMM95_DRIVER}"
  short_path:
  GetFullPathName /SHORT $0 "$0"
  IfErrors retry
  StrCmp $0 "" retry
  ExecWait '"$WINDIR\RUNDLL.EXE" $0,REMOVEMEDIA $1'
  IfErrors retry
  EnumRegKey $0 HKLM "${WINMM95_ROOT}" 0
  StrCmp $0 "" 0 retry
  class:
  StrCmp $Winmm95MediaClass "" done
  ReadRegStr $0 HKLM "${WINMM95_CLASS}\$Winmm95MediaClass" "WkWinmm95"
  StrCmp $0 "${WINMM95_DRIVER}" delete
  ; SETUPX may already have deleted the class key.
  EnumRegValue $0 HKLM "${WINMM95_CLASS}\$Winmm95MediaClass" 0
  StrCmp $0 "" 0 retry
  EnumRegKey $0 HKLM "${WINMM95_CLASS}\$Winmm95MediaClass" 0
  StrCmp $0 "" done retry
  delete:
  ClearErrors
  DeleteRegKey HKLM "${WINMM95_CLASS}\$Winmm95MediaClass"
  IfErrors retry
  done:
  ClearErrors
  Return
  retry:
  SetErrors
FunctionEnd

!macroend

!insertmacro Winmm95RemoveMedia ""
!insertmacro Winmm95RemoveMedia "un."

Function Winmm95Install
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 1 failed
  Call Winmm95Retire
  IfErrors failed
  ReadRegStr $0 HKLM "${WINMM95}" "Pending"
  StrCmp $0 "" legacy
  Call Winmm95Pending
  StrCmp $4 0 0 failed
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" failed
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Pending"
  IfErrors failed
  legacy:
  Call Winmm95FindMedia
  IfErrors failed
  ReadRegDWORD $Winmm95WasOwned HKLM "${WINMM95}" "Owned"
  IfFileExists "$SYSDIR\${WINMM95_OLD}" interrupted
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" existing copy
  interrupted:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 failed
  ; The marked backup is the original, including when a copy was interrupted.
  StrCpy $Winmm95Backup 1
  StrCpy $Winmm95Made 1
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 copy
  StrCpy $Winmm95Copied 1
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" failed copy
  existing:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 0 check_existing
  StrCpy $Winmm95Made 1
  StrCpy $Winmm95Staged 1
  StrCpy $Winmm95Copied 1
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" failed copy
  check_existing:
  StrCmp $Winmm95WasOwned 1 backup
  ; A verified legacy MEDIA binding can own a copy without an Owned mark.
  StrCmp $Winmm95MediaClass "" failed
  backup:
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Backup" 1
  IfErrors failed
  Rename "$SYSDIR\${WINMM95_DRIVER}" "$SYSDIR\${WINMM95_OLD}"
  IfErrors undo_backup
  StrCpy $Winmm95Backup 1
  StrCpy $Winmm95Made 1
  copy:
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Staged" 1
  IfErrors failed
  StrCpy $Winmm95Staged 1
  StrCpy $Winmm95Made 1
  StrCpy $Winmm95Copied 1
  CopyFiles /SILENT "$INSTDIR\AUDIO\${WINMM95_DRIVER}" "$SYSDIR"
  IfErrors failed
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 failed
  ClearErrors
  Return
  undo_backup:
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  failed:
  SetErrors
FunctionEnd

Function Winmm95Rollback
  ; The legacy binding and aliases are still in place until commit.
  StrCmp $Winmm95Copied 1 0 restore
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" kept
  StrCpy $Winmm95Copied 0
  restore:
  StrCmp $Winmm95Backup 1 0 clear
  ClearErrors
  Rename "$SYSDIR\${WINMM95_OLD}" "$SYSDIR\${WINMM95_DRIVER}"
  IfErrors kept
  StrCpy $Winmm95Backup 0
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  clear:
  StrCmp $Winmm95Staged 1 0 done
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  done:
  DeleteRegKey /ifempty HKLM "${WINMM95}"
  ClearErrors
  Return
  kept:
  SetErrors
FunctionEnd

Function Winmm95Commit
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 0 done
  ; SETUPX removal is the commit point. A failure here keeps the staged
  ; installation for maintenance to finish, with publication disabled.
  Call Winmm95RemoveMedia
  IfErrors kept
  Call Winmm95Aliases
  IfErrors kept
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Owned" 1
  IfErrors kept
  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1
  IfErrors kept
  SetRebootFlag true
  DeleteRegValue HKLM "${WINMM95}" "MediaClass"
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 done
  Delete "$SYSDIR\${WINMM95_OLD}"
  IfFileExists "$SYSDIR\${WINMM95_OLD}" done
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  done:
  ClearErrors
  Return
  kept:
  SetErrors
FunctionEnd
