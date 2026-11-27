; Windows 95 multimedia presentation (design record 0049, section 3).
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!define WINMM95 "Software\WdmKit\Winmm95"
!define WINMM95_ROOT "Enum\ROOT\WDMWINMM"
!define WINMM95_CLASS "System\CurrentControlSet\Services\Class"
Var Winmm95MediaClass
!define WINMM95_DRIVER "WDMWAV16.DRV"
Var Winmm95Made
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

!macro Winmm95Remove PREFIX
Function ${PREFIX}Winmm95Remove
  ; The uninstaller removes the MEDIA presentation before the system copy.
  EnumRegKey $0 HKLM "${WINMM95_ROOT}" 0
  StrCmp $0 "" 0 retry
  ClearErrors
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  IfErrors media
  StrCmp $0 1 0 media
  ; Delete only aliases which still name the owned driver.
  ReadRegStr $Winmm95Midi HKLM "${WINMM95}" "Midi"
  ReadRegStr $Winmm95Wave HKLM "${WINMM95}" "Wave"
  StrCmp $Winmm95Midi "" wave
  ReadINIStr $0 "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Midi"
  StrCmp $0 "${WINMM95_DRIVER}" 0 wave
  ClearErrors
  DeleteINIStr "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Midi"
  IfErrors retry
  wave:
  StrCmp $Winmm95Wave "" driver
  ReadINIStr $0 "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Wave"
  StrCmp $0 "${WINMM95_DRIVER}" 0 driver
  ClearErrors
  DeleteINIStr "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Wave"
  IfErrors retry driver
  media:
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
  DeleteRegKey HKLM "${WINMM95}"
  Return
  retry:
  SetErrors
  Return
  done:
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Remove ""
!insertmacro Winmm95Remove "un."

Function un.Winmm95RemoveMedia
  ; Save the exact marked class link before SETUPX removes the instance.
  ; A retry can then finish after the devnode or class key has vanished.
  ReadRegStr $Winmm95MediaClass HKLM "${WINMM95}" "MediaClass"
  EnumRegKey $1 HKLM "${WINMM95_ROOT}" 0
  StrCmp $1 "" class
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

Function Winmm95Alias
  ; $0 is wave or midi. Return the first unused alias or an empty $2.
  StrCpy $1 0
  StrCpy $2 $0
  loop:
    ReadINIStr $3 "$WINDIR\SYSTEM.INI" "drivers" "$2"
    StrCmp $3 "" done
    IntOp $1 $1 + 1
    StrCpy $2 "$0$1"
    IntCmp $1 10 full loop full
  full:
    StrCpy $2 ""
  done:
FunctionEnd

Function Winmm95Install
  EnumRegKey $0 HKLM "${WINMM95_ROOT}" 0
  StrCmp $0 "" 0 failed
  ReadRegStr $0 HKLM "${WINMM95}" "Pending"
  StrCmp $0 "" no_pending
  Call Winmm95Pending
  StrCmp $4 0 0 failed
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" failed
  ClearErrors
  DeleteRegKey HKLM "${WINMM95}"
  IfErrors failed
  no_pending:
  ReadRegStr $0 HKLM "${WINMM95}" "MediaClass"
  StrCmp $0 "" 0 failed
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" failed
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 failed
  StrCpy $0 "wave"
  Call Winmm95Alias
  StrCmp $2 "" failed
  StrCpy $Winmm95Wave $2
  StrCpy $0 "midi"
  Call Winmm95Alias
  StrCmp $2 "" failed
  StrCpy $Winmm95Midi $2
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Owned" 1
  IfErrors failed
  StrCpy $Winmm95Made 1
  WriteRegStr HKLM "${WINMM95}" "Wave" "$Winmm95Wave"
  WriteRegStr HKLM "${WINMM95}" "Midi" "$Winmm95Midi"
  IfErrors failed
  CopyFiles /SILENT "$INSTDIR\AUDIO\${WINMM95_DRIVER}" "$SYSDIR"
  IfErrors failed
  WriteINIStr "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Wave" "${WINMM95_DRIVER}"
  IfErrors failed
  WriteINIStr "$WINDIR\SYSTEM.INI" "drivers" "$Winmm95Midi" "${WINMM95_DRIVER}"
  IfErrors failed
  SetRebootFlag true
  ClearErrors
  Return
  failed:
  SetErrors
FunctionEnd
