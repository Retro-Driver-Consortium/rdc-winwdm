; Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
; SPDX-License-Identifier: GPL-2.0-or-later

; Read the paths in NT's PendingFileRenameOperations. $QueuedHit is 0
; when none match and 1 on a match. WPA treats an unreadable queue like
; a match. WKN6 needs to distinguish it from an accepted deferred delete.
!macro ScanPendingRenames name unreadable paths
Function ${name}
  Push $0
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  StrCpy $QueuedHit 0
  ${IfNot} ${IsNT}
    Goto q_done
  ${EndIf}
  System::Call 'advapi32::RegOpenKeyExW(i 0x80000002, w "SYSTEM\CurrentControlSet\Control\Session Manager", i 0, i 1, *i .r1) i .r2'
  StrCmp $2 0 0 q_unread
  System::Call 'advapi32::RegQueryValueExW(i r1, w "PendingFileRenameOperations", i 0, *i .r3, i 0, *i .r4) i .r2'
  StrCmp $2 2 q_close
  StrCmp $2 0 0 q_unread_key
  StrCmp $3 7 0 q_unread_key
  IntCmpU $4 1048576 0 0 q_unread_key
  ; Give lstrlenW one extra zeroed WCHAR beyond the registry buffer.
  IntOp $6 $4 + 2
  System::Alloc $6
  Pop $5
  StrCmp $5 0 q_unread_key
  System::Call 'advapi32::RegQueryValueExW(i r1, w "PendingFileRenameOperations", i 0, *i .r3, i r5, *i r4 r4) i .r2'
  StrCmp $2 0 0 q_unread_free
  ; Reject a malformed UTF-16 value or one whose length changed oddly.
  StrCmp $3 7 0 q_unread_free
  IntCmpU $4 2 0 q_unread_free
  IntOp $2 $4 & 1
  StrCmp $2 0 0 q_unread_free
  ; Scan every string, including the destination of each rename.
  StrCpy $6 $5
  IntOp $4 $5 + $4
  q_scan:
    IntCmpU $6 $4 q_free 0 q_free
    System::Call 'kernel32::lstrlenW(p r6) i .r3'
    StrCmp $3 0 q_next
    IntOp $3 $3 * 2
    IntOp $2 $6 + $3
    IntCmpU $2 $4 q_unread_free 0 q_unread_free
    ; Entries outside Setup's ANSI path representation cannot match.
    ; Keep scanning the remaining source and destination strings.
    StrCpy $0 1
    StrCpy $2 0
    System::Call 'kernel32::WideCharToMultiByte(i 0, i 0x400, p r6, i -1, t .r7, i ${NSIS_MAX_STRLEN}, p 0, *i .r0) i .r2'
    StrCmp $2 0 q_next
    StrCmp $0 0 0 q_next
    ; A queued replacement can prefix the destination with "!".
    StrCpy $2 $7 1
    StrCmp $2 "!" 0 +2
      StrCpy $7 $7 "" 1
    StrCpy $2 $7 4
    StrCmp $2 "\??\" 0 +2
      StrCpy $7 $7 "" 4
    !insertmacro ${paths}
    q_next:
    IntOp $6 $6 + $3
    IntOp $6 $6 + 2
    Goto q_scan
  q_hit:
  StrCpy $QueuedHit 1
  Goto q_free
  q_unread_free:
  StrCpy $QueuedHit ${unreadable}
  q_free:
  System::Free $5
  Goto q_close
  q_unread_key:
  StrCpy $QueuedHit ${unreadable}
  q_close:
  System::Call 'advapi32::RegCloseKey(i r1)'
  Goto q_done
  q_unread:
  ; no Session Manager key to read: nothing is queued there
  StrCmp $2 2 q_done
  StrCpy $QueuedHit ${unreadable}
  q_done:
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
  Pop $0
FunctionEnd
!macroend
