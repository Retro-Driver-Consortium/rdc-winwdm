; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

; WININIT.INI, which other programs and Windows write while Setup runs (design
; record 0221). NSIS's FileOpen shares a file for reading only: a 16-bit program
; that opens it then gets Windows' box "already in use", and one that writes a
; line loses it without a word. FileRead takes a byte a turn, so a long file
; would be held for long. Setup therefore reads it at once with full sharing,
; and parses a copy of its own.

; How long a file that is held, or is not there, is waited for. The host tests
; make it shorter.
!ifndef WININIT_WAIT
  !define WININIT_WAIT 1000
!endif
; One that has been read and does not stand still is asked for longer.
!define WININIT_MOVING 4
!define WININIT_PAUSE 50
!define WININIT_READS 5
; WININIT_READS looks that found no file, on top of where the count begins.
!define WININIT_AGAIN 10
!define WININIT_LIMIT 1048576

; 1 once a wait has shown that there is no file, until one is seen. Five looks
; in a row are then enough: one can have come and be replaced since.
Var WininitNone
; The copies of this run, each under a name of its own: Windows' profile calls
; answer for a name they have read from their cache.
Var WininitCopies

!macro WininitCopyFunction prefix
; Push the file's path. In its place comes the path of a copy, "none" when
; there is no file, or "" when it cannot be read. As another program can write
; in between, a reading counts when two in a row agree. A file can be away for
; a moment while a program puts a new one in its place, so neither "in use" nor
; "not there" is believed at once, and after "in use" or a reading it must be
; away for five looks in a row. Keeps the registers, clears the error flag.
Function ${prefix}WininitCopy
  Exch $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $8
  Push $9
  Push $R0
  Push $R1
  InitPluginsDir
  StrCpy $R0 ""          ; the answer
  StrCpy $4 0            ; this reading's bytes
  StrCpy $5 0            ; the last one's, and their number
  StrCpy $6 -1
  StrCpy $7 0            ; readings, and those in a row of an empty file
  StrCpy $8 0
  StrCpy $R1 ${WININIT_READS} ; looks in a row that found no file
  System::Call 'kernel32::GetTickCount() i .r9'
  open:
    System::Call 'kernel32::CreateFileA(t r0, i 0x80000000, i 3, p 0, i 3, i 0, p 0) p .r1 ?e'
    Pop $2
    StrCmp $1 -1 0 opened
    ; Whatever was read before does not count as the reading before the next.
    StrCpy $8 0
    StrCmp $5 0 forgotten
      System::Free $5
      StrCpy $5 0
    forgotten:
    ; 2 and 3 not there, 32 in use; any other error stays.
    StrCmp $2 2 absent
    StrCmp $2 3 absent
    StrCmp $2 32 0 copied
      StrCpy $R1 0
      StrCpy $WininitNone 0
      Goto wait
    absent:
      StrCpy $2 2
      IntOp $R1 $R1 + 1
      StrCmp $7 0 0 wait
      StrCmp $WininitNone 1 0 wait
      IntCmp $R1 ${WININIT_AGAIN} none 0 none
    wait:
      System::Call 'kernel32::GetTickCount() i .r3'
      IntOp $3 $3 - $9
      StrCmp $7 0 late
        IntOp $3 $3 / ${WININIT_MOVING}
      late:
      IntCmpU $3 ${WININIT_WAIT} 0 pause
      StrCmp $2 2 0 copied
      IntCmp $R1 ${WININIT_READS} 0 copied
      StrCpy $WininitNone 1
    none:
      StrCpy $R0 "none"
      Goto copied
  pause:
    Sleep ${WININIT_PAUSE}
    Goto open
  opened:
    StrCpy $WininitNone 0
    IntOp $7 $7 + 1
    StrCpy $4 0
    System::Call 'kernel32::GetFileSize(p r1, p 0) i .r2'
    IntCmpU $2 ${WININIT_LIMIT} 0 0 close
    IntOp $3 $2 + 1
    System::Alloc $3     ; filled with zeros
    Pop $4
    StrCmp $4 0 close
    System::Call 'kernel32::ReadFile(p r1, p r4, i r2, *i .r3, p 0) i .R1'
    StrCmp $R1 0 torn
    StrCmp $3 $2 0 torn
    System::Call 'kernel32::GetFileSize(p r1, p 0) i .r3'
    StrCmp $3 $2 close
    torn:
      System::Free $4
      StrCpy $4 0
  close:
    System::Call 'kernel32::CloseHandle(p r1)'
    StrCpy $R1 0
    StrCmp $4 0 0 whole
      StrCpy $8 0
      Goto another
    whole:
    ; An empty file can be one that a program has just cut to write it anew.
    StrCmp $2 0 0 compare
      IntOp $8 $8 + 1
      StrCmp $8 ${WININIT_READS} same another
    compare:
    StrCpy $8 0
    StrCmp $5 0 another
    StrCmp $2 $6 0 another
    System::Call 'crtdll::memcmp(p r4, p r5, i r2) i .r3 ?c'
    ; Without CRTDLL.DLL the plug-in answers with a text.
    StrCmp $3 "error" 0 compared
      ; lstrcmpA stops at a byte of zero, which such a file does not have.
      System::Call 'kernel32::lstrlenA(p r4) i .r3'
      StrCmp $3 $2 0 another
      System::Call 'kernel32::lstrlenA(p r5) i .r3'
      StrCmp $3 $2 0 another
      System::Call 'kernel32::lstrcmpA(p r4, p r5) i .r3'
    compared:
    StrCmp $3 0 same
  another:
    StrCmp $5 0 kept
      System::Free $5
    kept:
    StrCpy $5 $4
    StrCpy $6 $2
    StrCpy $4 0
    IntCmp $7 ${WININIT_READS} 0 pause
    System::Call 'kernel32::GetTickCount() i .r3'
    IntOp $3 $3 - $9
    IntOp $3 $3 / ${WININIT_MOVING}
    IntCmpU $3 ${WININIT_WAIT} copied pause copied
  same:
    IntOp $WininitCopies $WininitCopies + 1
    StrCpy $R0 "$PLUGINSDIR\WININIT.$WininitCopies"
    System::Call 'kernel32::CreateFileA(t R0, i 0x40000000, i 0, p 0, i 2, i 0x80, p 0) p .r1'
    StrCmp $1 -1 unwritten
    StrCpy $3 -1
    System::Call 'kernel32::WriteFile(p r1, p r4, i r2, *i .r3, p 0)'
    System::Call 'kernel32::CloseHandle(p r1)'
    StrCmp $3 $2 copied
    unwritten:
    StrCpy $R0 ""
  copied:
  StrCmp $4 0 freed
    System::Free $4
  freed:
  StrCmp $5 0 last_freed
    System::Free $5
  last_freed:
  ClearErrors
  StrCpy $0 $R0
  Pop $R1
  Pop $R0
  Pop $9
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Exch $0
FunctionEnd
!macroend
