; Windows 95 multimedia presentation (design record 0049, section 3).
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

!define WINMM95 "Software\WdmKit\Winmm95"
!define WINMM95_ROOT "Enum\ROOT\WDMWINMM"
!define WINMM95_CLASS "System\CurrentControlSet\Services\Class"
Var Winmm95MediaClass
!define WINMM95_DRIVER "WDMWAV16.DRV"
!define WINMM95_OLD "WKWAVOLD.DRV"
; Under $INSTDIR, which on every upgrade is $WINDIR\WINWDM and so on the volume
; of $SYSDIR: WININIT.INI's rename stays on one volume. Not WDMWAV16.N16, the
; stage by which Setup replaces the AUDIO copy.
!define WINMM95_NEW "AUDIO\WDMWAVQ.NXT"
!define WINMM95_PART "AUDIO\WDMWAVQ.PRT"
Var Winmm95Made
Var Winmm95Backup
Var Winmm95Copied
Var Winmm95WasOwned
Var Winmm95Staged
Var Winmm95Wave
Var Winmm95Midi
Var Winmm95Asked
Var Winmm95Kept
Var Winmm95Unread
Var Winmm95Busy         ; A presentation stayed after a helper ran: a stream of it is open.
!ifdef L95
Var Winmm95WasOn        ; This run has withdrawn an earlier kit's driver.
Var Winmm95Stays        ; This run upgrades a driver that stays on.
!endif

; WININIT.INI can contain multiple NUL lines under [rename].
!macro Winmm95Pending PREFIX
Function ${PREFIX}Winmm95Pending
  ; $0 is the absolute short path. Return 1, 0, or -1 for a file that cannot
  ; be opened or read to its end.
  StrCpy $4 0
  StrCpy $3 0
  Push "$WINDIR\WININIT.INI"
  Call ${PREFIX}WininitCopy
  Pop $1
  StrCmp $1 "none" done
  StrCmp $1 "" unreadable
  ClearErrors
  FileOpen $1 $1 r
  IfErrors unreadable
  loop:
    ClearErrors
    FileRead $1 $2
    IfErrors ended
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
  ended:
    FileSeek $1 0 CUR $2
    FileSeek $1 0 END $5
    StrCmp $2 $5 close
    StrCpy $4 -1
    Goto close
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

; $4 is 1 when the system copy is the kit's own driver, byte for byte, 2 when
; it is the start of it, as a cut copy leaves it, 3 when the kit's is what is
; cut and the start of the system's, -1 when the system's cannot be read to
; its end, and 0 otherwise, as when the kit has nothing to compare with. Uses
; $0 to $5.
!macro Winmm95Same PREFIX
Function ${PREFIX}Winmm95Same
  ; The kit's copy, where an upgrade was cut between its two moves.
  IfFileExists "$INSTDIR\AUDIO\${WINMM95_DRIVER}" there
  IfFileExists "$INSTDIR\AUDIO\WDMWAV16.O15" 0 there
  Rename "$INSTDIR\AUDIO\WDMWAV16.O15" "$INSTDIR\AUDIO\${WINMM95_DRIVER}"
  there:
  StrCpy $4 0
  ClearErrors
  FileOpen $1 "$SYSDIR\${WINMM95_DRIVER}" r
  IfErrors done
  FileOpen $2 "$INSTDIR\AUDIO\${WINMM95_DRIVER}" r
  IfErrors close_first
  compare:
    ClearErrors
    StrCpy $3 ""
    StrCpy $5 ""
    FileReadByte $1 $3
    FileReadByte $2 $5
    StrCmp $3 "" ended
    StrCmp $3 $5 compare
  StrCmp $5 "" 0 close
  FileSeek $2 0 CUR $3
  FileSeek $2 0 END $0
  StrCmp $3 $0 0 close
  StrCpy $4 3
  Goto close
  ended:
  ; At its end, and not where it cannot be read.
  FileSeek $1 0 CUR $3
  FileSeek $1 0 END $0
  StrCpy $4 -1
  StrCmp $3 $0 0 close
  StrCpy $4 2
  StrCmp $5 "" 0 close
  FileSeek $2 0 CUR $3
  FileSeek $2 0 END $5
  StrCmp $3 $5 0 close
  StrCpy $4 1
  close:
  FileClose $2
  close_first:
  FileClose $1
  done:
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Same "un."
!insertmacro Winmm95Same ""

; $3 is the system copy's time and size, which name one file; the time alone,
; ending in a colon, where another process lets nobody read the file; nothing
; where the time, or the size of a file that opens, cannot be read.
!macro Winmm95Stamp PREFIX
Function ${PREFIX}Winmm95Stamp
  ClearErrors
  GetFileTime "$SYSDIR\${WINMM95_DRIVER}" $1 $2
  IfErrors failed
  StrCpy $3 "$1:$2:"
  FileOpen $1 "$SYSDIR\${WINMM95_DRIVER}" r
  IfErrors done
  FileSeek $1 0 END $2
  FileClose $1
  ; NSIS gives a seek that failed as -1, without its error flag.
  StrCmp $2 -1 failed
  StrCpy $3 "$3$2"
  done:
  Return
  failed:
  StrCpy $3 ""
  SetErrors
FunctionEnd
!macroend

!insertmacro Winmm95Stamp "un."
!insertmacro Winmm95Stamp ""

; $4 is 1 when $0, a stamp noted before, names the system copy. Where one of
; the two is the time alone, the times decide.
!macro Winmm95Named PREFIX
Function ${PREFIX}Winmm95Named
  Call ${PREFIX}Winmm95Stamp
  StrCpy $4 0
  StrCpy $1 $3 1 -1
  StrCmp $1 ":" 0 noted
  StrLen $1 $3
  StrCpy $0 $0 $1
  noted:
  StrCpy $1 $0 1 -1
  StrCmp $1 ":" 0 compare
  StrLen $1 $0
  StrCpy $3 $3 $1
  compare:
  StrCmp $0 $3 0 done
  StrCpy $4 1
  done:
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Named "un."
!insertmacro Winmm95Named ""

; $4 is 1 when the system copy may be the one "Owned" speaks of: the file the
; commit noted in "Placed", or the kit's own or the start of it. A kit up to
; 1.6 noted nothing, and its mark is trusted. $4 is -1 when that cannot be
; told, as where the note is there and cannot be read.
!macro Winmm95Placed PREFIX
Function ${PREFIX}Winmm95Placed
  StrCpy $4 1
  ReadRegStr $0 HKLM "${WINMM95}" "Placed"
  StrCmp $0 "" 0 stamped
  StrCpy $1 0
  value:
  EnumRegValue $2 HKLM "${WINMM95}" $1
  StrCmp $2 "" done
  StrCmp $2 "Placed" same
  IntOp $1 $1 + 1
  Goto value
  stamped:
  Call ${PREFIX}Winmm95Named
  StrCmp $4 1 done
  same:
  Call ${PREFIX}Winmm95Same
  StrCmp $4 1 done
  StrCmp $4 2 0 other
  StrCpy $4 1
  Goto done
  other:
  ; Another's, unless the note or the file could not be read.
  StrCpy $4 -1
  ReadRegStr $0 HKLM "${WINMM95}" "Placed"
  StrCmp $0 "" done
  Call ${PREFIX}Winmm95Stamp
  StrCmp $3 "" done
  StrCpy $4 0
  done:
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Placed "un."
!insertmacro Winmm95Placed ""

; $4 is what the command line asks for: 1 /SOUND95=on, 2 /SOUND95=off, 0
; neither, or 3 where either switch is there and cannot be read as one of them,
; by its value or its quotes: nothing is then turned on and no kit removed.
; /Winmm95Test is on for Setup and off for UNINST, as in earlier kits. Only a
; whole word counts, and a blank between quotes ends none.
!macro Winmm95Switch PREFIX
Function ${PREFIX}Winmm95Switch
  ${GetParameters} $0
  StrCpy $4 0
  StrCpy $1 ""
  StrCpy $2 0
  StrCpy $5 ""
  StrCpy $Winmm95Unread 0
  char:
  StrCpy $3 $0 1
  StrCpy $0 $0 "" 1
  StrCmp $3 "" word
  StrCmp $3 "$\"" 0 plain
  IntOp $2 1 - $2
  ; A quote after a backslash is text to some programs and not to others.
  StrCmp $5 "\" 0 char
  StrCpy $Winmm95Unread 1
  Goto char
  plain:
  StrCpy $5 $3
  StrCmp $2 1 add
  StrCmp $3 " " word
  StrCmp $3 "$\t" word
  add:
  StrCpy $1 "$1$3"
  Goto char
  word:
  StrCmp $1 "/SOUND95=off" off
  StrCmp $1 "/SOUND95=0" off
  StrCmp $1 "/Winmm95Test=0" off
  StrCmp $1 "/Winmm95Test" 0 not_test
  StrCmp "${PREFIX}" "un." off on
  not_test:
  StrCmp $1 "/SOUND95=on" on
  StrCmp $1 "/SOUND95=1" on ended
  on:
  StrCmp $4 2 ended
  StrCpy $4 1
  Goto ended
  off:
  StrCpy $4 2
  ended:
  StrCpy $1 ""
  StrCmp $3 "" 0 char
  ; An open quote or such a backslash: what was read may be another's value.
  IntOp $Winmm95Unread $Winmm95Unread + $2
  StrCmp $Winmm95Unread 0 whole
  StrCmp $4 0 0 unread
  whole:
  StrCmp $4 0 0 done
  ; The text alone, without the quotes, wherever it stands.
  ${GetParameters} $0
  StrCpy $1 ""
  search:
  StrCpy $3 $0 1
  StrCpy $0 $0 "" 1
  StrCmp $3 "" done
  StrCmp $3 "$\"" search
  StrCpy $1 "$1$3"
  StrLen $5 $1
  IntCmp $5 13 0 short
  StrCpy $1 $1 "" 1
  short:
  StrCmp $1 "/Winmm95Test" unread
  StrCpy $5 $1 "" -8
  StrCmp $5 "/SOUND95" 0 search
  unread:
  StrCpy $4 3
  done:
  ClearErrors
FunctionEnd
!macroend

!insertmacro Winmm95Switch "un."
!insertmacro Winmm95Switch ""

; UNINST with /SOUND95 never removes the kit. Before anything else it is
; refused where there is no hosted sound driver to turn off, and for anything
; but off.
Function un.Winmm95Refuse
  Call un.Winmm95Switch
  StrCmp $4 0 done
  StrCmp $4 2 0 refuse
  StrCmp $LevelSystem "WIN95" done
  StrCmp $LevelSystem "WIN95R2" done
  refuse:
  Push "Invalid or unavailable reported level or Setup switch."
  Call un.AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "Invalid or unavailable reported level or Setup switch." /SD IDOK
  SetErrorLevel 2
  Abort
  done:
FunctionEnd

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

; Takes back the line an upgrade put into WININIT.INI, and its staged file in
; the kit's folder. Only a line that names that file is the kit's; any other is
; left. An error leaves them, and whoever asked goes no further. Uses $0 to $2.
!ifdef L95
!macro Winmm95Unqueue PREFIX
Function ${PREFIX}Winmm95Unqueue
  GetFullPathName /SHORT $0 "$SYSDIR"
  GetFullPathName /SHORT $1 "$INSTDIR\AUDIO"
  ; NSIS writes the line with file calls, past Windows 95's profile cache.
  FlushINI "$WINDIR\WININIT.INI"
  ReadINIStr $2 "$WINDIR\WININIT.INI" "rename" "$0\${WINMM95_DRIVER}"
  StrCmp $2 "$1\WDMWAVQ.NXT" 0 files
  DeleteINIStr "$WINDIR\WININIT.INI" "rename" "$0\${WINMM95_DRIVER}"
  ; On the disk before anything writes the file past the cache.
  FlushINI "$WINDIR\WININIT.INI"
  ReadINIStr $2 "$WINDIR\WININIT.INI" "rename" "$0\${WINMM95_DRIVER}"
  StrCmp $2 "$1\WDMWAVQ.NXT" kept
  files:
  Delete "$INSTDIR\${WINMM95_PART}"
  Delete "$INSTDIR\${WINMM95_NEW}"
  IfFileExists "$INSTDIR\${WINMM95_NEW}" kept
  ClearErrors
  Return
  kept:
  SetErrors
FunctionEnd
!macroend

!insertmacro Winmm95Unqueue "un."
!insertmacro Winmm95Unqueue ""
!endif

!macro Winmm95Retire PREFIX
Function ${PREFIX}Winmm95Retire
  StrCpy $Winmm95Busy 0
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 1 0 check
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Enabled"
  IfErrors retry
  check:
  ; Off from here on. A replacement queued for the next start would put a driver
  ; back, so it goes before anything else can fail; where "Enabled" could not be
  ; cleared it stays, with the driver on and the new VxD to come.
!ifdef L95
  Call ${PREFIX}Winmm95Unqueue
  IfErrors retry
!endif
  EnumRegValue $0 HKLM "${WINMM95_PRESENTATIONS}" 0
  StrCmp $0 "" done
  ; The kit's own copy first, back in its place after a cut upgrade, and the
  ; system's should a cut Setup have left the kit's cut.
  Call ${PREFIX}Winmm95Same
  StrCpy $4 "$INSTDIR\AUDIO\${WINMM95_DRIVER}"
  helper:
  GetFullPathName /SHORT $0 "$4"
  StrCmp $0 "" next
  ClearErrors
  ExecWait '"$WINDIR\RUNDLL.EXE" $0,REMOVEMEDIA RETIRE'
  ; CONFIGMG may deliver the appy callback after the helper returns.
  StrCpy $5 20
  IfErrors wait
  StrCpy $Winmm95Busy 1
  wait:
  EnumRegValue $0 HKLM "${WINMM95_PRESENTATIONS}" 0
  StrCmp $0 "" done
  Sleep 100
  IntOp $5 $5 - 1
  StrCmp $5 0 0 wait
  next:
  StrCmp $4 "$SYSDIR\${WINMM95_DRIVER}" kept
  Call ${PREFIX}Winmm95Same
  StrCmp $4 1 system
  StrCmp $4 3 0 kept
  system:
  StrCpy $4 "$SYSDIR\${WINMM95_DRIVER}"
  Goto helper
  kept:
  SetRebootFlag true
  retry:
  SetErrors
  Return
  done:
  StrCpy $Winmm95Busy 0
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
  StrCmp $0 "" placed
  Call ${PREFIX}Winmm95Pending
  StrCmp $4 -1 retry
  StrCmp $4 1 reboot
  ; The restart has deleted the kit's copy. A file there now is another
  ; installer's, unless the run was cut before the deletion was queued.
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  ReadRegStr $0 HKLM "${WINMM95}" "Removing"
  StrCmp $0 "" 0 named
  Call ${PREFIX}Winmm95Same
  StrCmp $4 1 delete
  StrCmp $4 2 0 clear
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 delete clear
  placed:
  ; The file a cut removal had set out to delete, by its time: the place was
  ; free once it was gone.
  ReadRegStr $0 HKLM "${WINMM95}" "Removing"
  StrCmp $0 "" first
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  named:
  Call ${PREFIX}Winmm95Named
  StrCmp $4 1 remove
  StrCmp $3 "" retry clear
  first:
  ; Where a cut run had yet to copy, the place was free for another's file.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 vacant
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 owned
  IfFileExists "$SYSDIR\${WINMM95_OLD}" aside
  ; Marked and not yet moved: the driver that was there before.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 owned
  ReadRegStr $0 HKLM "${WINMM95}" "MediaClass"
  StrCmp $0 "" clear delete
  owned:
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  ; Another product may have put its own driver there since.
  Call ${PREFIX}Winmm95Placed
  StrCmp $4 1 delete
  ; Not told now: the marks stay for the next run.
  StrCmp $4 0 clear retry
  aside:
  ; Moved aside, and no copy begun.
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  Call ${PREFIX}Winmm95Same
  StrCmp $4 1 delete clear
  vacant:
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  ; What cannot be compared is left: Setup takes a whole copy back.
  Call ${PREFIX}Winmm95Same
  StrCmp $4 1 delete
  StrCmp $4 2 0 clear
  delete:
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 clear
  Call ${PREFIX}Winmm95Stamp
  WriteRegStr HKLM "${WINMM95}" "Removing" "$3"
  IfErrors retry
  remove:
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
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  DeleteRegValue HKLM "${WINMM95}" "Refresh"
  DeleteRegValue HKLM "${WINMM95}" "Pending"
  ; A mark that stays would take a later file in this place for the kit's.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 "" 0 retry
  ReadRegStr $0 HKLM "${WINMM95}" "MediaClass"
  StrCmp $0 "" 0 retry
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 "" 0 retry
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
  ; After "Owned", which it limits.
  DeleteRegValue HKLM "${WINMM95}" "Placed"
  DeleteRegValue HKLM "${WINMM95}" "Removing"
  ReadRegStr $0 HKLM "${WINMM95}" "Removing"
  StrCmp $0 "" 0 retry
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
  ; The kit's own copy first, back in its place after a cut upgrade: the
  ; system's may be cut, or another installer's. The system's too, should a
  ; cut Setup have left the kit's so.
  Call ${PREFIX}Winmm95Same
  EnumRegKey $1 HKLM "${WINMM95_ROOT}" 0
  StrCpy $0 "$INSTDIR\AUDIO\${WINMM95_DRIVER}"
  IfFileExists "$0" 0 system_copy
  GetFullPathName /SHORT $0 "$0"
  IfErrors retry
  StrCmp $0 "" retry
  ExecWait '"$WINDIR\RUNDLL.EXE" $0,REMOVEMEDIA $1'
  ClearErrors
  EnumRegKey $0 HKLM "${WINMM95_ROOT}" 0
  StrCmp $0 "" class
  Call ${PREFIX}Winmm95Same
  StrCmp $4 1 again
  StrCmp $4 3 0 retry
  again:
  EnumRegKey $1 HKLM "${WINMM95_ROOT}" 0
  system_copy:
  ClearErrors
  GetFullPathName /SHORT $0 "$SYSDIR\${WINMM95_DRIVER}"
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
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 deleted
  ; The kit's own driver, byte for byte, may have been put back since.
  Call Winmm95Same
  StrCmp $4 1 0 failed
  deleted:
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Pending"
  IfErrors failed
  legacy:
  Call Winmm95FindMedia
  IfErrors failed
  ReadRegDWORD $Winmm95WasOwned HKLM "${WINMM95}" "Owned"
  ; A cut removal had freed the place: only the file it set out to delete is
  ; still the kit's.
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 vacated
  ReadRegStr $0 HKLM "${WINMM95}" "Removing"
  StrCmp $0 "" place
  Call Winmm95Named
  StrCmp $4 1 place
  Call Winmm95Same
  StrCmp $4 1 place failed
  vacated:
  ; That file's marks go with it: should this copy fail, the place is anybody's.
  ReadRegStr $0 HKLM "${WINMM95}" "Removing"
  StrCmp $0 "" place
  DeleteRegValue HKLM "${WINMM95}" "Owned"
  DeleteRegValue HKLM "${WINMM95}" "Placed"
  DeleteRegValue HKLM "${WINMM95}" "MediaClass"
  place:
  IfFileExists "$SYSDIR\${WINMM95_OLD}" interrupted
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" existing copy
  interrupted:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 failed
  ; The marked backup is the original, including when a copy was interrupted.
  StrCpy $Winmm95Backup 1
  StrCpy $Winmm95Made 1
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 copy
  Call Winmm95Same
  StrCmp $4 1 ours
  StrCmp $4 2 0 foreign
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 0 foreign
  ours:
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" foreign copy
  existing:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 0 check_existing
  ; A copy that was cut, unless another installer has used the place since.
  Call Winmm95Same
  StrCmp $4 1 cut
  StrCmp $4 2 0 failed
  cut:
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" foreign copy
  check_existing:
  StrCmp $Winmm95WasOwned 1 0 unowned
  Call Winmm95Placed
  StrCmp $4 1 backup failed
  unowned:
  ; A verified legacy MEDIA binding can own a copy without an Owned mark, and
  ; the kit's own driver, byte for byte, is the kit's whoever left it there.
  StrCmp $Winmm95MediaClass "" 0 backup
  Call Winmm95Same
  StrCmp $4 1 0 failed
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
  DeleteRegValue HKLM "${WINMM95}" "Removing"
  ReadRegStr $0 HKLM "${WINMM95}" "Removing"
  StrCmp $0 "" 0 failed
  ClearErrors
  StrCpy $Winmm95Copied 1
  CopyFiles /SILENT "$INSTDIR\AUDIO\${WINMM95_DRIVER}" "$SYSDIR"
  IfErrors failed
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 failed
  ClearErrors
  Return
  undo_backup:
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  Goto failed
  foreign:
  ; Another's file, or one in use: rollback leaves the files and the marks as
  ; they were found.
  StrCpy $Winmm95Backup 0
  StrCpy $Winmm95Made 0
  failed:
  SetErrors
FunctionEnd

; Before the kit's AUDIO copy, which tells whose the system's is, is replaced:
; what a cut run staged and did not publish is taken back, and a driver that
; is on and is that copy, byte for byte, is an earlier kit's or this one's, and
; Winmm95TurnOn puts the new one in its place. "Refresh" says so to a run
; after a cut. An error leaves the AUDIO copy as it is needed.
Function Winmm95Refresh
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 1 on
  StrCpy $Winmm95Backup 0
  IfFileExists "$SYSDIR\${WINMM95_OLD}" 0 staged
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 staged
  StrCpy $Winmm95Backup 1
  staged:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 cut_run
  StrCmp $Winmm95Backup 1 cut_run
  ; Marked and not yet moved: the driver that was there before.
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  Goto done
  cut_run:
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 take_back
  Call Winmm95Same
  StrCmp $4 1 take_back
  StrCmp $4 2 take_back
  ; Another's file stays.
  StrCpy $Winmm95Backup 0
  Goto done
  take_back:
  StrCpy $Winmm95Copied 1
  StrCpy $Winmm95Staged 1
  Call Winmm95Rollback
  IfErrors failed
  StrCpy $Winmm95Copied 0
  StrCpy $Winmm95Staged 0
  Goto done
  on:
  Call Winmm95Same
  StrCmp $4 1 ours
  StrCmp $4 -1 failed
  ; One that nobody may read now cannot be told, so the AUDIO copy waits.
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 done
  Call Winmm95Stamp
  StrCmp $3 "" failed
  StrCpy $1 $3 1 -1
  StrCmp $1 ":" failed done
  ours:
  ; A commit that was cut after "Enabled" is ended: its marks need the copy.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 no_backup
  Delete "$SYSDIR\${WINMM95_OLD}"
  IfFileExists "$SYSDIR\${WINMM95_OLD}" failed
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  no_backup:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 0 mark
  SetRebootFlag true
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  IfErrors failed
  mark:
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Refresh" 1
  IfErrors failed
  done:
  ClearErrors
  Return
  failed:
  SetErrors
FunctionEnd

!ifdef L95
;
; The kit's driver that is on, at an upgrade: Windows has it loaded, so it is
; not moved. Where this kit's differs ($PLUGINSDIR holds it), it is staged in
; the kit's folder and WININIT.INI puts it in place at the next start, which is
; when the new VxD takes over. An error: nothing is to be switched.
Function Winmm95Replace
  StrCpy $R8 "$SYSDIR\${WINMM95_DRIVER}"
  StrCpy $R9 "$PLUGINSDIR\${WINMM95_DRIVER}"
  Call SameFiles
  IfErrors differs
  ; The one in place is this kit's: what an earlier run queued would change it.
  Call Winmm95Unqueue
  IfErrors failed
  Goto done
  differs:
  ; A file that an earlier run staged is not written again.
  StrCpy $R8 "$INSTDIR\${WINMM95_NEW}"
  Call SameFiles
  IfErrors 0 staged
  ; Written beside and only then given the staged name: a line an earlier run
  ; queued never names a part, and stays good where this one fails.
  CreateDirectory "$INSTDIR\AUDIO"
  StrCpy $R8 "$INSTDIR\${WINMM95_PART}"
  ClearErrors
  CopyFiles /SILENT "$PLUGINSDIR\${WINMM95_DRIVER}" "$INSTDIR\${WINMM95_PART}"
  IfErrors failed
  Call SameFiles
  IfErrors failed
  Delete "$INSTDIR\${WINMM95_NEW}"
  IfFileExists "$INSTDIR\${WINMM95_NEW}" failed
  ClearErrors
  Rename "$INSTDIR\${WINMM95_PART}" "$INSTDIR\${WINMM95_NEW}"
  IfErrors failed
  staged:
  GetFullPathName /SHORT $0 "$SYSDIR\${WINMM95_DRIVER}"
  GetFullPathName /SHORT $1 "$INSTDIR\${WINMM95_NEW}"
  StrCmp $0 "" failed
  StrCmp $1 "" failed
  FlushINI "$WINDIR\WININIT.INI"
  ReadINIStr $2 "$WINDIR\WININIT.INI" "rename" "$0"
  StrCmp $2 $1 queued
  ; Another program's line for this file stays as it is.
  StrCmp $2 "" 0 failed
  ClearErrors
  Rename /REBOOTOK "$INSTDIR\${WINMM95_NEW}" "$SYSDIR\${WINMM95_DRIVER}"
  ; NSIS does not report a line it could not write. It writes the line with
  ; file calls, which Windows 95's profile cache does not see until flushed.
  FlushINI "$WINDIR\WININIT.INI"
  ReadINIStr $2 "$WINDIR\WININIT.INI" "rename" "$0"
  StrCmp $2 $1 queued
  ; There was no line before: whatever is there now is this run's, and it must
  ; not put a driver in place while the earlier VxD stays.
  DeleteINIStr "$WINDIR\WININIT.INI" "rename" "$0"
  FlushINI "$WINDIR\WININIT.INI"
  Goto failed
  queued:
  SetRebootFlag true
  Push "Setup: $SYSDIR\${WINMM95_DRIVER} is replaced when Windows next starts."
  Call AppendSetupLog
  done:
  ClearErrors
  Return
  failed:
  Delete "$INSTDIR\${WINMM95_PART}"
  Push "Setup: the earlier WDMWAV16.DRV could not be replaced. Restart Windows and run Setup again to finish the upgrade."
  Call AppendSetupLog
  SetErrors
FunctionEnd

; An upgrade, before the VxD is switched. The kit's driver that is on stays on,
; its replacement queued here where it differs. Anything else that is on is
; turned off and its presentation retired, until Winmm95Commit publishes this
; kit's. The mark by which Winmm95TurnOn would turn the earlier driver on again
; goes, also one of an earlier run. A driver that cannot be retired now, a
; stream of it still open, stays on, and is an error.
Function Winmm95Withdraw
  StrCpy $Winmm95WasOn 0
  StrCpy $Winmm95Stays 0
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 1 0 unmark
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 0 retire
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 retire
  Call Winmm95Placed
  StrCmp $4 1 0 retire
  StrCpy $Winmm95Stays 1
  DeleteRegValue HKLM "${WINMM95}" "Refresh"
  Call Winmm95Replace
  Return
  retire:
  Call Winmm95Retire
  IfErrors stays
  StrCpy $Winmm95WasOn 1
  unmark:
  DeleteRegValue HKLM "${WINMM95}" "Refresh"
  ReadRegDWORD $0 HKLM "${WINMM95}" "Refresh"
  StrCmp $0 "" 0 marked
  ClearErrors
  Return
  marked:
  StrCmp $Winmm95WasOn 1 0 failed
  StrCpy $Winmm95WasOn 0
  stays:
  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1
  failed:
  SetErrors
FunctionEnd

; An upgrade, after Winmm95Enable: the VxD and the driver are of one version.
; An earlier kit's driver that is still in the system's folder is an error,
; which keeps the earlier version recorded; Winmm95Withdraw has turned it off,
; and it stays so until the next run replaces it. Another product's file there is not the kit's to pair.
Function Winmm95Paired
  ; A driver that stays on is this kit's, now or from the next start.
  StrCmp $Winmm95Stays 1 paired
  StrCmp $Winmm95Kept 1 0 paired
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 0 paired
  Call Winmm95Placed
  StrCmp $4 0 paired
  Push "Setup: the earlier WDMWAV16.DRV could not be replaced. Restart Windows and run Setup again to finish the upgrade."
  Call AppendSetupLog
  SetErrors
  Return
  paired:
  ClearErrors
FunctionEnd
!endif

; Turns the driver on, for Winmm95Commit to publish, unless it is on or the
; user turned it off ("Enabled" 0, which /SOUND95=off leaves).
; $Winmm95Asked 1, the /SOUND95=on switch, asks for it whatever was chosen
; before, and a failure is then an error. Otherwise the kit goes on without
; it: the driver stays as it was and $Winmm95Kept is 1.
Function Winmm95TurnOn
  StrCpy $Winmm95Kept 0
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 1 0 chosen
  ; On: a driver that is missing or cut is put back.
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" 0 enable
  Call Winmm95Same
  StrCmp $4 1 whole
  StrCmp $4 2 enable
!ifdef L95
  ; Queued for the next start by an upgrade: the earlier file until then. The
  ; staged file is there only as long as it waits.
  GetFullPathName /SHORT $0 "$SYSDIR\${WINMM95_DRIVER}"
  GetFullPathName /SHORT $1 "$INSTDIR\${WINMM95_NEW}"
  StrCmp $1 "" unqueued
  FlushINI "$WINDIR\WININIT.INI"
  ReadINIStr $2 "$WINDIR\WININIT.INI" "rename" "$0"
  StrCmp $2 $1 whole
  unqueued:
!endif
  ReadRegDWORD $0 HKLM "${WINMM95}" "Refresh"
  StrCmp $0 1 enable
  ; Another file in its place stays, and is reported.
  StrCmp $Winmm95Asked 1 failed
  StrCpy $Winmm95Kept 1
  Goto done
  whole:
  DeleteRegValue HKLM "${WINMM95}" "Refresh"
  Goto done
  chosen:
  StrCmp $0 0 0 install
  StrCmp $Winmm95Asked 1 0 done
  ; Asking for it ends the choice, so that a later Setup finishes a cut run.
  enable:
  ClearErrors
  DeleteRegValue HKLM "${WINMM95}" "Enabled"
  IfErrors failed
  install:
  Call Winmm95Install
  IfErrors 0 done
  StrCpy $Winmm95Kept 1
  StrCmp $Winmm95Made 1 0 restored
  Call Winmm95Rollback
  IfErrors failed
  StrCpy $Winmm95Made 0
  restored:
  ; The earlier driver is there, and on as it was.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Refresh"
  StrCmp $0 1 0 not_on
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1
  IfErrors failed
  not_on:
  StrCmp $Winmm95Asked 1 failed
  done:
  ClearErrors
  Return
  failed:
  SetErrors
FunctionEnd

; Setup's /SOUND95=off: the choice first, so that a cut run keeps it, then the
; removal. An error leaves the driver off and its file for a later removal.
Function Winmm95TurnOff
  StrCpy $Winmm95Kept 2
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 0
  IfErrors failed
  Call Winmm95Retire
  IfErrors failed
  Call Winmm95RemoveMedia
  IfErrors failed
  Call Winmm95Remove
  IfErrors failed
  Return
  failed:
  SetErrors
FunctionEnd

; UNINST /SOUND95=off, before the driver is removed, so that a cut run keeps
; the choice: a later Setup keeps it off.
Function un.Winmm95TurnedOff
  ClearErrors
  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 0
FunctionEnd

; The kit's own removal forgets that choice.
Function un.Winmm95Forget
  ; The settings and levels of hosted audio (design record 0181).
  DeleteRegValue HKLM "${WINMM95}" "VolumeControl"
  DeleteRegValue HKLM "${WINMM95}" "SoftwareMixer"
  DeleteRegValue HKLM "${WINMM95}" "RateConversionQuality"
  DeleteRegKey HKLM "${WINMM95}\Levels"
  DeleteRegValue HKLM "${WINMM95}" "Enabled"
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  DeleteRegKey /ifempty HKLM "${WINMM95}"
  ClearErrors
  StrCmp $0 "" +2
    SetErrors
FunctionEnd

Function Winmm95Rollback
  ; The legacy binding and aliases are still in place until commit.
  StrCmp $Winmm95Copied 1 0 restore
  Delete "$SYSDIR\${WINMM95_DRIVER}"
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" kept
  StrCpy $Winmm95Copied 0
  restore:
  ; The mark goes before the old driver is back, which it would call another's.
  StrCmp $Winmm95Staged 1 0 unmarked
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  unmarked:
  StrCmp $Winmm95Backup 1 0 clear
  ClearErrors
  Rename "$SYSDIR\${WINMM95_OLD}" "$SYSDIR\${WINMM95_DRIVER}"
  IfErrors kept
  StrCpy $Winmm95Backup 0
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  clear:
  ; An empty place is anybody's, and the driver that is back there is not the
  ; file a cut commit noted.
  IfFileExists "$SYSDIR\${WINMM95_DRIVER}" held
  DeleteRegValue HKLM "${WINMM95}" "Owned"
  DeleteRegValue HKLM "${WINMM95}" "MediaClass"
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 "" 0 noted
  DeleteRegValue HKLM "${WINMM95}" "Placed"
  Goto noted
  held:
  ReadRegDWORD $0 HKLM "${WINMM95}" "Owned"
  StrCmp $0 1 0 noted
  Call Winmm95Stamp
  StrCmp $3 "" noted
  WriteRegStr HKLM "${WINMM95}" "Placed" "$3"
  noted:
  DeleteRegKey /ifempty HKLM "${WINMM95}"
  ClearErrors
  Return
  kept:
  SetErrors
FunctionEnd

Function Winmm95Commit
  ; Setup has just declined to put the driver in place: one there may be on
  ; its way out at the restart.
  StrCmp $Winmm95Kept 1 done
  ; Nor after /SOUND95=off.
  StrCmp $Winmm95Kept 2 done
  ReadRegDWORD $0 HKLM "${WINMM95}" "Staged"
  StrCmp $0 1 0 done
  ; Turned off after a cut run staged it: the removal takes the copy.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Enabled"
  StrCmp $0 0 done
  ; Only the whole driver is published, not a cut copy or another's file.
  Call Winmm95Same
  StrCmp $4 1 whole
  Goto kept
  whole:
  ; SETUPX removal is the commit point. A failure here keeps the staged
  ; installation for maintenance to finish, with publication disabled.
  Call Winmm95RemoveMedia
  IfErrors kept
  Call Winmm95Aliases
  IfErrors kept
  Call Winmm95Stamp
  StrCmp $3 "" kept
  ClearErrors
  WriteRegStr HKLM "${WINMM95}" "Placed" "$3"
  IfErrors kept
  WriteRegDWORD HKLM "${WINMM95}" "Owned" 1
  IfErrors kept
  WriteRegDWORD HKLM "${WINMM95}" "Enabled" 1
  IfErrors kept
  SetRebootFlag true
  DeleteRegValue HKLM "${WINMM95}" "Refresh"
  DeleteRegValue HKLM "${WINMM95}" "MediaClass"
  ; Staged goes last, so that a cut run comes back here.
  ReadRegDWORD $0 HKLM "${WINMM95}" "Backup"
  StrCmp $0 1 0 committed
  Delete "$SYSDIR\${WINMM95_OLD}"
  IfFileExists "$SYSDIR\${WINMM95_OLD}" committed
  DeleteRegValue HKLM "${WINMM95}" "Backup"
  committed:
  DeleteRegValue HKLM "${WINMM95}" "Staged"
  done:
  ClearErrors
  Return
  kept:
  ; Not asked for by name: the rest of the kit is installed all the same, and
  ; the next Setup begins again.
  StrCmp $Winmm95Asked 1 0 declined
  SetErrors
  Return
  declined:
  StrCpy $Winmm95Kept 1
  Call Winmm95Declined
  ClearErrors
FunctionEnd
