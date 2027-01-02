; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
;
; The own KMDF pair that Setup lays itself on Windows 98 FE, SE and Me
; (design records 0146 and 0179) and on Windows 95 (design record 0123,
; section 5). Included
; from desktop.nsi after setup_kmdf.nsh. KmdfInstall and KmdfRemove call
; these functions first on those routes ($KmdfOwnArch "x86-98" or "x86-95",
; or the record Kmdf98Setup); they never stage WKWDFX.
;
; The kit's pair and the values Setup compiles in come
; from installer/kmdf98.py (build/KMDF98, KMDF98.NSH; on 95 KMDF95.NSH, the
; x86 pair packed from its build paths). Installation writes the
; record first, then the files (each held to its size and SHA-256), the
; build's metadata (on 98 also its service keys), ActiveBuild and, last,
; Route, always own (record 0180). Removal takes back only what the record says Setup made, and
; keeps the record when anything is left.
;
; One installation function serves both systems (Kmdf98InstallFunctions,
; inserted once per system with the KMDFV_ names): the record, the staging,
; the interruption points and the removal are the same; 95 has no service
; key, no library registration, no PELDR fields and no WKW120.VXD, and its
; preconditions are its own (Kmdf95Check). The record's names (Kmdf98Setup,
; Kmdf98Build, Kmdf98Created) are this Setup-laid pair's on both systems.
;
; The host tests (qa/setup_kmdf98_test.py, qa/setup_kmdf95_test.py) define
; KMDF98_HROOT, KMDF98_PREFIX, KMDF98_VXD_PATH and KMDF95_VXD_KEY to run in
; HKCU and a scratch folder.

!ifndef KMDF98_HROOT
  !define KMDF98_HROOT HKLM
!endif
!ifndef KMDF98_HROOT_HANDLE
  !define KMDF98_HROOT_HANDLE 0x80000002
!endif
!ifndef KMDF98_PREFIX
  !define KMDF98_PREFIX ""
!endif
!ifndef KMDF98_VXD_PATH
  !define KMDF98_VXD_PATH "$SYSDIR\WKW120\WKW120.VXD"
!endif
!define KMDF98_KIT "${KMDF98_PREFIX}${ARP}"
!define KMDF98_CONTROL "${KMDF98_PREFIX}System\CurrentControlSet\Control\WkWdf"
!define KMDF98_SERVICE "${KMDF98_PREFIX}System\CurrentControlSet\Services\WkWdf01000"
!define KMDF98_VERSIONS "${KMDF98_CONTROL}\Kmdf\KmdfLibrary\Versions"
; Kmdf98Created: 1 = the WkWdf01000 service key, 2 = the Versions\1 Service value.
!define KMDF98_MADE_SERVICE 1
!define KMDF98_MADE_LIBRARY 2
; WININIT.INI, whose [rename] section Windows 95, 98 and Me carry out at
; their next start (the host tests name a file of their own).
!ifndef KMDF98_WININIT
  !define KMDF98_WININIT "$WINDIR\WININIT.INI"
!endif
; Where a staged file goes that is not Setup's (Kmdf98Aside).
!ifndef KMDF98_ASIDE
  !define KMDF98_ASIDE "$WINDIR"
!endif
; What a full uninstall leaves for the builds whose images wait for that
; deletion (the kit's own key goes): one subkey per kit folder (the folder
; with / for \, Kmdf98LeftKey) holding the folder and its list; the next
; Setup in that folder, or its removal, takes it over (record 0123, 9.2).
!define KMDF98_LEFT "${KMDF98_PREFIX}Software\WdmKit\KmdfCleanup"
; Preflight's refusal of a build whose images wait for that deletion.
!define KMDF98_PENDING_TEXT "this build of the own KMDF was removed or replaced since Windows last started, and Windows deletes its files when it next starts. Restart Windows, then run Setup again."
;   The test also defines KMDF98_TEST_STOP to stop the process at the
; numbered points of an installation or refresh, as an interruption would.
!ifdef KMDF98_TEST_STOP
  ; A second stop, inside a failure's rollback (/CUT=), so an interrupted
  ; rollback can be read; and a named write or delete of the record made to
  ; fail (/FAULT=, Kmdf98Put and Kmdf98Drop).
  Var Kmdf98Cut
  ; /FAULTAT=n: only the nth time that name is reached.
  Var Kmdf98Fault
  Var Kmdf98FaultAt
  !macro Kmdf98Faulted tag skip
    StrCmp $Kmdf98Fault "${tag}" 0 +6
      StrCmp $Kmdf98FaultAt "" +3
      IntOp $Kmdf98FaultAt $Kmdf98FaultAt - 1
      StrCmp $Kmdf98FaultAt 0 0 +3
      SetErrors
      Goto ${skip}
  !macroend
  !macro Kmdf98FailAt n
    StrCmp $Kmdf98Stop ${n} failed
  !macroend
  !macro Kmdf98CutAt n
    ${If} $Kmdf98Cut == ${n}
      System::Call 'kernel32::ExitProcess(i 9)'
    ${EndIf}
  !macroend
  !macro Kmdf98Point n
    ${If} $Kmdf98Stop == ${n}
      System::Call 'kernel32::ExitProcess(i 9)'
    ${EndIf}
  !macroend
  ; Simulate an absent value or a changed binary of the same length.
  !macro Kmdf98Tamper
    ${If} $Kmdf98Stop == 99
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
    ${ElseIf} $Kmdf98Stop == 98
      WriteRegBin ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "WdfLdrSha256" 0000000000000000000000000000000000000000000000000000000000000000
    ${ElseIf} $Kmdf98Stop == 97
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "WdfLdrSha256"
    ${EndIf}
  !macroend
!else
  !macro Kmdf98Faulted tag skip
  !macroend
  !macro Kmdf98FailAt n
  !macroend
  !macro Kmdf98CutAt n
  !macroend
  !macro Kmdf98Point n
  !macroend
  !macro Kmdf98Tamper
  !macroend
!endif
; Record 0123, section 9.2: every write and delete of the kit's record on
; the paths that move a build's ownership is checked before the next step,
; and a failure stops there with the record as it was (fail is the label).
; Kmdf98Drop reads the value back as gone (Kmdf98ValueGone); it uses $0.
!macro Kmdf98Put tag name value fail
  ClearErrors
  !insertmacro Kmdf98Faulted "${tag}" kmdf98_put_${tag}
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "${name}" "${value}"
  kmdf98_put_${tag}:
  IfErrors ${fail}
!macroend
!macro Kmdf98Drop prefix tag name fail
  ClearErrors
  !insertmacro Kmdf98Faulted "${tag}" kmdf98_drop_${tag}
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "${name}"
  Push "${KMDF98_KIT}"
  Push "${name}"
  Call ${prefix}Kmdf98ValueGone
  StrCmp $0 1 kmdf98_dropped_${tag}
  SetErrors
  kmdf98_drop_${tag}:
  IfErrors ${fail}
  kmdf98_dropped_${tag}:
!macroend

; A value whose absence decides something: read into var, "" only when it is
; not there. One that is there and cannot be read goes to fail. It uses $0.
!macro Kmdf98Get prefix tag var key name fail
  !define KMDF98_GET ${__COUNTER__}
  !insertmacro Kmdf98Faulted "${tag}" ${fail}
  ReadRegStr ${var} ${KMDF98_HROOT} "${key}" "${name}"
  StrCmp ${var} "" 0 kmdf98_got_${KMDF98_GET}
  Push "${key}"
  Push "${name}"
  Call ${prefix}Kmdf98ValueGone
  StrCmp $0 1 0 ${fail}
  StrCpy ${var} ""
  kmdf98_got_${KMDF98_GET}:
  !undef KMDF98_GET
!macroend
!ifndef KMDF98_LOG
  !define KMDF98_LOG "$TEMP\WINWDM-SETUP.LOG"
!endif
!define KMDF98_UNREAD "Setup could not read the KMDF record or selection (${KMDF98_KIT}, ${KMDF98_CONTROL}). Run Setup or Uninstall again."

; The characters of an ordinary 8.3 name besides letters and digits
; (src/kernel/wkw120cold.c, WkColdComponent).
!define KMDF98_PUNCT "!#$$%&'()-@^_`{}~"
; The build this run installs: the settling leaves it, and its images, as
; they are (record 0123, section 9.2); "" for a removal.
Var Kmdf98Incoming
; 1 while a run settles before its own installation is read back: the build
; an interrupted upgrade replaced, and the listed ones, are given to the next
; start's deletion only after.
Var Kmdf98Defer
; 1 while a removal takes the record's builds out of use: the build it still
; names installed is then one to keep on the list (Kmdf98Sweep).
Var Kmdf98Removing
; The Route value before this run's installation; "" for a removal.
Var Kmdf98RouteWas

; Windows 95 (record 0123, section 3.1): WINWDM.386 reads its folder from
; WDMKIT's StaticVxD.
!ifndef KMDF95_VXD_KEY
  !define KMDF95_VXD_KEY "${KMDF98_PREFIX}System\CurrentControlSet\Services\VxD\WDMKIT"
!endif
; The characters besides letters, digits and the backslash that WINWDM.386
; takes in the folder of its StaticVxD (src/kernel/vxd_modlib.h, WkLibFolder:
; printable ASCII), less those a Windows file name cannot hold.
!define KMDF95_PUNCT " !#$$%&'()+,-.;=@[]^_`{}~"

; $Kmdf98Record, $Kmdf98Error and $Kmdf98Made are declared in setup_kmdf.nsh.
!ifdef KMDF_OWN_98 | KMDF_OWN_95
Var Kmdf98LdrMove
Var Kmdf98LibMove
Var Kmdf98Refresh
Var Kmdf98New
Var Kmdf98Step
; The ActiveBuild value before this run (a change of it and of Route applies
; at the next start; a failed commit puts both back), the build an upgrade
; replaces, 1 once this run wrote the selection, and 1 for an upgrade.
Var Kmdf98ActiveWas
Var Kmdf98Old
Var Kmdf98Published
Var Kmdf98Upgrade



; What earlier runs left (record 0123, section 9.2). The selection is
; flushed first, so that nothing is taken out of use before the selection
; that replaced it is on disk; then decided by the selection, which is what
; the next start of Windows takes:
; 1. ActiveBuild names the replaced build: a rollback was cut after it put
;    the selection back; that build is the installed one again, the other
;    one the next build.
; 2. A next build that ActiveBuild names was published: the record names
;    it and the build it replaced is the replaced one; one it does not name
;    is taken out of use, unless it is the build this run installs.
; 3. The replaced build, never the selected, installed or incoming one, is
;    taken out of use (Kmdf98DropBuild: listed, its key gone, its images given to the
;    next start's deletion); the list is flushed before the replaced value
;    goes.
; 4. Each listed build (Kmdf98Sweep).
; A removal's record (Kmdf98Setup = retired) goes with its last listed
; build. Any write that fails stops here, so that every build stays on the
; record; $KmdfResult is then the reason (kept for a retry, and logged).
Function Kmdf98Settle
  Push $1
  Push $2
  Push $3
  Push $5
  Push $7
  StrCpy $KmdfResult ""
  Push "${KMDF98_CONTROL}"
  Call Kmdf98KeyExists
  ${If} $0 == 1
    Push "${KMDF98_CONTROL}"
    Call Kmdf98FlushKey
    ${If} $0 != 0
      StrCpy $0 "the registry did not flush ${KMDF98_CONTROL} (error $0)"
      Goto kept
    ${EndIf}
  ${ElseIf} $0 != 0
    StrCpy $0 "the registry key ${KMDF98_CONTROL} could not be read"
    Goto kept
  ${EndIf}
  !insertmacro Kmdf98Get "" settle_get_build $1 "${KMDF98_KIT}" "Kmdf98Build" unread
  !insertmacro Kmdf98Get "" settle_get_next $2 "${KMDF98_KIT}" "Kmdf98Next" unread
  !insertmacro Kmdf98Get "" settle_get_replaced $7 "${KMDF98_KIT}" "Kmdf98Replaced" unread
  !insertmacro Kmdf98Get "" settle_get_activebuild $5 "${KMDF98_CONTROL}" "ActiveBuild" unread
  ; Each write is checked before the next: the next build first, so that
  ; the build being given back stays the record's whatever fails.
  ${If} $5 != ""
  ${AndIf} $5 != $1
  ${AndIf} $5 == $7
    ${If} $2 == ""
      !insertmacro Kmdf98Put settle_next "Kmdf98Next" $1 unwritten
      StrCpy $2 $1
    ${EndIf}
    !insertmacro Kmdf98Put settle_build "Kmdf98Build" $5 unwritten
    StrCpy $1 $5
    !insertmacro Kmdf98Drop "" settle_replaced "Kmdf98Replaced" unwritten
    StrCpy $7 ""
  ${EndIf}
  ${If} $2 != ""
    ${If} $5 == $2
      ${If} $1 != ""
      ${AndIf} $1 != $2
        !insertmacro Kmdf98Put publish_replaced "Kmdf98Replaced" $1 unwritten
        StrCpy $7 $1
      ${EndIf}
      !insertmacro Kmdf98Put publish_build "Kmdf98Build" $2 unwritten
      !insertmacro Kmdf98Put publish_setup "Kmdf98Setup" "installed" unwritten
      !insertmacro Kmdf98Drop "" publish_next "Kmdf98Next" unwritten
      StrCpy $1 $2
    ${ElseIf} $2 != $Kmdf98Incoming
      Push $2
      Call Kmdf98DropBuild
      StrCmp $0 "" 0 kept
      !insertmacro Kmdf98Drop "" unpublished_next "Kmdf98Next" unwritten
    ${EndIf}
  ${EndIf}
  ; The build this run installs is never taken out of use; while it is the
  ; replaced one, the record keeps naming it so (the run's commit names it
  ; installed). While this run has not read its own build back, the replaced
  ; one waits too (Kmdf98RetireDeferred, or the settling after the commit).
  ${If} $7 != ""
  ${AndIf} $7 != $Kmdf98Incoming
  ${AndIf} $Kmdf98Defer != 1
    ${If} $7 != $5
    ${AndIf} $7 != $1
      Push $7
      Call Kmdf98DropBuild
      StrCmp $0 "" 0 kept
      !insertmacro Kmdf98Point 43
      ; On the disk as listed before it stops being the replaced build.
      Push "${KMDF98_KIT}"
      Call Kmdf98FlushKey
      ${If} $0 != 0
        StrCpy $0 "the registry did not flush ${KMDF98_KIT} (error $0)"
        Goto kept
      ${EndIf}
    ${EndIf}
    !insertmacro Kmdf98Drop "" retire_replaced "Kmdf98Replaced" unwritten
    !insertmacro Kmdf98Point 44
  ${EndIf}
  Call Kmdf98Sweep
  StrCmp $0 "" 0 kept
  !insertmacro Kmdf98Get "" settle_get_retired $3 "${KMDF98_KIT}" "Kmdf98Retired" unread
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  ${If} $0 == "retired"
  ${AndIf} $3 == ""
    !insertmacro Kmdf98Drop "" settle_setup "Kmdf98Setup" unwritten
  ${EndIf}
  Push "${KMDF98_KIT}"
  Call Kmdf98FlushKey
  StrCmp $0 0 done
  StrCpy $0 "the registry did not flush ${KMDF98_KIT} (error $0)"
  Goto kept
  unread:
    StrCpy $0 "${KMDF98_UNREAD}"
    Goto kept
  unwritten:
    StrCpy $0 "the KMDF record in ${KMDF98_KIT} could not be written"
  kept:
    StrCpy $KmdfResult "$0"
    Push "KMDF: the earlier KMDF change is kept for the next run: $0"
    Call AppendSetupLog
  done:
  Pop $7
  Pop $5
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; The end of a run whose build is installed, selected and read back: what the
; settling at its start left waiting, a replaced build and the listed ones'
; images, is taken further now. A failure is logged and left to the next run.
Function Kmdf98RetireDeferred
  StrCpy $Kmdf98Defer 0
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Replaced"
  ReadRegStr $1 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Retired"
  StrCmp "$0$1" "" retired_done
  Call Kmdf98Settle
  ${If} $KmdfResult != ""
    Push "KMDF: the replaced build is taken out of use at the next run of Setup: $KmdfResult"
    Call AppendSetupLog
    StrCpy $KmdfResult ""
  ${EndIf}
  retired_done:
FunctionEnd

; A failed commit: Route and ActiveBuild as they were before this run
; (absent when they were), read back and flushed. $0 is "" or the reason
; they could not be put back; then nothing more is taken away, and the
; next run decides by the selection (Kmdf98Settle).
Function Kmdf98RestoreSelection
  Push $1
  ; Route first: own is never left with no build beside it.
  ${If} $Kmdf98RouteWas == ""
    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
  ${Else}
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route" $Kmdf98RouteWas
  ${EndIf}
  !insertmacro Kmdf98Get "" restore_get_route $1 "${KMDF98_CONTROL}" "Route" bad
  StrCmp $1 $Kmdf98RouteWas 0 bad
!ifdef KMDF98_TEST_STOP
  ; The test's fault: put back part way, ActiveBuild not yet written.
  StrCmp $Kmdf98Cut 38 bad
!endif
  ${If} $Kmdf98ActiveWas == ""
    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild"
  ${Else}
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild" $Kmdf98ActiveWas
  ${EndIf}
  !insertmacro Kmdf98Get "" restore_get_activebuild $1 "${KMDF98_CONTROL}" "ActiveBuild" bad
  StrCmp $1 $Kmdf98ActiveWas 0 bad
!ifdef KMDF98_TEST_STOP
  ; The test's fault: the selection could not be put back.
  StrCmp $Kmdf98Cut 37 bad
!endif
  Push "${KMDF98_CONTROL}"
  Call Kmdf98FlushKey
  StrCmp $0 0 0 +3
    StrCpy $0 ""
    Goto out
  StrCpy $0 "the registry did not flush ${KMDF98_CONTROL} (error $0)"
  Goto out
  bad:
    StrCpy $0 "Route and ActiveBuild did not read back as they were"
  out:
  Push "KMDF: the selection went back to Route $Kmdf98RouteWas, ActiveBuild $Kmdf98ActiveWas ($0)."
  Call AppendSetupLog
  Pop $1
FunctionEnd

; Push a path; $0 is 1 when WKW120's cold reader accepts it as the kit's
; folder: X:\ and 8.3 components, no trailing backslash, 200 characters at
; most (record 0146, section 3, precondition 3).
Function Kmdf98PathOk
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  StrCpy $0 0
  StrLen $2 $1
  IntCmp $2 4 0 bad
  IntCmp $2 200 0 0 bad
  StrCpy $3 $1 1
  StrCpy $4 "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
  Call Kmdf98CharIn
  StrCmp $5 1 0 bad
  StrCpy $3 $1 2 1
  StrCmp $3 ":\" 0 bad
  StrCpy $3 $1 1 -1
  StrCmp $3 "\" bad
  ; $2 index, $6 the current component, $7 its character count.
  StrCpy $2 3
  StrCpy $6 ""
  next:
    StrCpy $3 $1 1 $2
    StrCmp $3 "" last
    StrCmp $3 "\" component
    StrCpy $6 "$6$3"
    IntOp $2 $2 + 1
    Goto next
  component:
    Call Kmdf98NameOk
    StrCmp $5 1 0 bad
    StrCpy $6 ""
    IntOp $2 $2 + 1
    Goto next
  last:
    Call Kmdf98NameOk
    StrCmp $5 1 0 bad
  StrCpy $0 1
  bad:
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; $3 one character, $4 the set: $5 = 1 when the set holds it (StrCmp is
; case-insensitive).
Function Kmdf98CharIn
  Push $R0
  Push $R1
  StrCpy $5 0
  StrCpy $R0 0
  loop:
    StrCpy $R1 $4 1 $R0
    StrCmp $R1 "" done
    StrCmp $R1 $3 0 +3
      StrCpy $5 1
      Goto done
    IntOp $R0 $R0 + 1
    Goto loop
  done:
  Pop $R1
  Pop $R0
FunctionEnd

; $6 one component: $5 = 1 for an ordinary 8.3 name that is not a device.
Function Kmdf98NameOk
  Push $R2
  Push $R3
  Push $R4
  Push $R5
  StrCpy $5 0
  StrCpy $R2 0
  StrCpy $R3 ""
  StrCpy $R4 -1
  StrCpy $4 "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789${KMDF98_PUNCT}"
  loop:
    StrCpy $3 $6 1 $R2
    StrCmp $3 "" end
    StrCmp $3 "." dot
    Push $5
    Call Kmdf98CharIn
    StrCpy $R5 $5
    Pop $5
    StrCmp $R5 1 0 done
    ${If} $R4 < 0
      StrCpy $R3 "$R3$3"
    ${Else}
      IntOp $R4 $R4 + 1
    ${EndIf}
    IntOp $R2 $R2 + 1
    Goto loop
  dot:
    StrCmp $R4 -1 0 done
    StrCmp $R3 "" done
    StrCpy $R4 0
    IntOp $R2 $R2 + 1
    Goto loop
  end:
  StrLen $R5 $R3
  IntCmp $R5 0 done
  IntCmp $R5 8 0 0 done
  IntCmp $R4 0 done
  IntCmp $R4 3 0 0 done
  StrCmp $R3 "CON" done
  StrCmp $R3 "PRN" done
  StrCmp $R3 "AUX" done
  StrCmp $R3 "NUL" done
  StrCmp $R3 "CLOCK$$" done
  ${If} $R5 == 4
    StrCpy $R2 $R3 3
    StrCpy $3 $R3 1 3
    ${If} $R2 == "COM"
    ${OrIf} $R2 == "LPT"
      StrCpy $4 "123456789"
      Call Kmdf98CharIn
      StrCmp $5 1 0 +3
        StrCpy $5 0
        Goto done
    ${EndIf}
  ${EndIf}
  StrCpy $5 1
  done:
  Pop $R5
  Pop $R4
  Pop $R3
  Pop $R2
FunctionEnd

; Push path, size, digest; $0 is 1 when the file has that size and SHA-256.
Function Kmdf98FileOk
  ; Stack in: path, size, digest (top). Saved: old $1 (top), old $3, old $2.
  Exch $3
  Exch
  Exch $2
  Exch 2
  Exch $1
  Push $4
  StrCpy $0 0
  System::Call 'kernel32::CreateFileA(t "$1", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r4'
  StrCmp $4 -1 out
  System::Call 'kernel32::GetFileSize(p r4, p 0) i .r1'
  ${If} $1 == $2
    Push $4
    Call KmdfSha256
    Pop $1
    ${If} $1 == $3
      StrCpy $0 1
    ${EndIf}
  ${EndIf}
  System::Call 'kernel32::CloseHandle(p r4)'
  out:
  Pop $4
  Pop $1
  Pop $3
  Pop $2
FunctionEnd

; Push key, value, expected string; $0 is 1 when the value reads back so.
Function Kmdf98ReadStr
  Exch $3
  Exch
  Exch $2
  Exch 2
  Exch $1
  ClearErrors
  ReadRegStr $0 ${KMDF98_HROOT} "$1" "$2"
  ${If} ${Errors}
  ${OrIf} $0 != $3
    StrCpy $0 0
  ${Else}
    StrCpy $0 1
  ${EndIf}
  Pop $1
  Pop $3
  Pop $2
FunctionEnd

; Push key, value, expected DWORD; $0 is 1 when the value reads back so.
Function Kmdf98ReadDword
  Exch $3
  Exch
  Exch $2
  Exch 2
  Exch $1
  ClearErrors
  ReadRegDWORD $0 ${KMDF98_HROOT} "$1" "$2"
  ${If} ${Errors}
  ${OrIf} $0 != $3
    StrCpy $0 0
  ${Else}
    StrCpy $0 1
  ${EndIf}
  Pop $1
  Pop $3
  Pop $2
FunctionEnd

; Push key, value, expected hex. $0 is 1 for equal bytes, 0 otherwise.
Function Kmdf98ReadSha
  ; Saved registers before the scratch pushes: old $1 (top), old $2, old $3.
  Exch $3
  Exch 2
  Exch $1
  Exch
  Exch $2
  Exch
  Push $4
  Push $5
  Push $6
  Push $7
  Push $8
  Push $9
  StrCpy $4 0
  StrCpy $5 -1
  StrCpy $6 -1
  StrCpy $0 5
  ; Use the same x86 handle and access forms as the other ANSI registry calls.
  System::Call 'advapi32::RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, m r1, i 0, i 0x20019, *i .r8) i .r0'
  StrCmp $0 0 0 bad
  System::Alloc 32
  Pop $4
  StrCpy $0 8
  StrCmp $4 0 close
  StrCmp $4 "" close
  StrCpy $0 5
  System::Call 'advapi32::RegQueryValueExA(i r8, m r2, i 0, *i .r5, i r4, *i 32 r6) i .r0'
  close:
  System::Call 'advapi32::RegCloseKey(i r8)'
  StrCmp $0 0 0 bad
  StrCmp $5 3 0 bad
  StrCmp $6 32 0 bad
  StrCpy $8 0
  byte_next:
    IntOp $9 $4 + $8
    System::Call '*$9(&i1 .r7)'
    IntOp $7 $7 & 0xff
    IntFmt $7 "%02X" $7
    IntOp $9 $8 * 2
    StrCpy $9 $3 2 $9
    StrCmp $7 $9 0 bytes_differ
    IntOp $8 $8 + 1
    IntCmp $8 32 byte_match byte_next bytes_differ
  byte_match:
  StrCpy $0 1
  Goto done

  bytes_differ:
  Push "KMDF: digest $2 not confirmed (bytes differ)"
  Goto log_failure
  bad:
  Push "KMDF: digest $2 not confirmed (API error $0, type $5, size $6)"
  log_failure:
  Call AppendSetupLog
  StrCpy $0 0
  done:
  StrCmp $4 0 restore
  StrCmp $4 "" restore
  System::Free $4
  restore:
  Pop $9
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $1
  Pop $2
  Pop $3
FunctionEnd

!macro Kmdf98Back kind key name want
  Push "${key}"
  Push "${name}"
  Push "${want}"
  Call Kmdf98Read${kind}
  StrCmp $0 1 +3
    StrCpy $Kmdf98Why "${name} did not read back from ${key}"
    Goto failed
!macroend

!macro Kmdf98Flush key
  Push "${key}"
  Call Kmdf98FlushKey
  StrCmp $0 0 +3
    StrCpy $Kmdf98Why "the registry did not flush ${key} (error $0)"
    Goto failed
!macroend

; Push the incoming build. $0 is 1 when every selection, build and folder of
; the kit's key is one the record accounts for: Route absent, Setup's, or an
; earlier kit's microsoft, which the commit writes over (record 0180), the
; active build absent or one of the record's builds (the installed one, an
; upgrade's next one, the retired ones), and the incoming build's key and
; folder absent unless it is one of them; a key that cannot be read counts
; as there (record 0146, section 3; record 0123, section 9). Without a record
; the folder is Setup's only when it holds what a power cut in the first
; installation of this build leaves (Kmdf98CutFolder, issue 0047): this kit's
; files byte for byte, and the staged names, which Setup writes anew. Those
; are its own in a folder that has its name from the digest of the build.
!macro Kmdf98CutFile leaf size sha
  !define KMDF98_CUTFILE ${__COUNTER__}
  IfFileExists "$INSTDIR\KMDF\$R0\${leaf}" 0 kmdf98_cut_${KMDF98_CUTFILE}
    Push "$INSTDIR\KMDF\$R0\${leaf}"
    Push ${size}
    Push ${sha}
    Call Kmdf98FileOk
    StrCmp $0 1 kmdf98_cut_${KMDF98_CUTFILE}
    Goto bad
  kmdf98_cut_${KMDF98_CUTFILE}:
  !undef KMDF98_CUTFILE
!macroend
!macro Kmdf98CutFolder variant
  StrCmp $R0 "${KMDF${variant}_BUILD}" 0 kmdf98_cut_not_${variant}
    !insertmacro Kmdf98CutFile WDFLDR.SYS ${KMDF${variant}_LDR_SIZE} ${KMDF${variant}_LDR_SHA}
    !insertmacro Kmdf98CutFile WDF01000.SYS ${KMDF${variant}_LIB_SIZE} ${KMDF${variant}_LIB_SHA}
  kmdf98_cut_not_${variant}:
!macroend
Function Kmdf98Owned
  Exch $R0
  Push $R2
  Push $R3
  Push $R4
  Push $R5
  Push $R6
  Push $R7
  StrCpy $0 0
  !insertmacro Kmdf98Get "" owned_get_setup $R2 "${KMDF98_KIT}" "Kmdf98Setup" bad
  !insertmacro Kmdf98Get "" owned_get_build $R3 "${KMDF98_KIT}" "Kmdf98Build" bad
  !insertmacro Kmdf98Get "" owned_get_next $R4 "${KMDF98_KIT}" "Kmdf98Next" bad
  !insertmacro Kmdf98Get "" owned_get_retired $R5 "${KMDF98_KIT}" "Kmdf98Retired" bad
  ; The replaced build counts as listed, and so do the builds an uninstall
  ; left for this folder (its subkey of KMDF98_LEFT).
  !insertmacro Kmdf98Get "" owned_get_replaced $0 "${KMDF98_KIT}" "Kmdf98Replaced" bad
  StrCmp $0 "" +2
    StrCpy $R5 "$R5,$0"
  Call Kmdf98LeftKey
  ReadRegStr $0 ${KMDF98_HROOT} $0 "Builds"
  StrCpy $R5 "$R5,$0"
  ; (and under the folder as written, as an older handoff named it)
  Push $INSTDIR
  Call Kmdf98LeftKeyOf
  ReadRegStr $0 ${KMDF98_HROOT} $0 "Builds"
  StrCpy $R5 "$R5,$0"
  !insertmacro Kmdf98Get "" owned_get_route $R6 "${KMDF98_CONTROL}" "Route" bad
  !insertmacro Kmdf98Get "" owned_get_activebuild $R7 "${KMDF98_CONTROL}" "ActiveBuild" bad
  ; Without an installed build (no record, an installation stopped before
  ; it named its build, or a removal's record) there is no active build; the
  ; next and listed builds stay the record's in every state of it.
  ${If} $R2 == ""
  ${OrIf} $R2 == "retired"
  ${OrIf} $R3 == ""
    StrCmp $R7 "" 0 bad
    ${If} $R6 != ""
    ${AndIf} $R6 != "microsoft"
      Goto bad
    ${EndIf}
    StrCpy $R3 ""
  ${Else}
    ${If} $R6 != ""
    ${AndIf} $R6 != "own"
    ${AndIf} $R6 != "microsoft"
      Goto bad
    ${EndIf}
    ${If} $R7 != ""
    ${AndIf} $R7 != $R3
    ${AndIf} $R7 != $R4
      Push $R5
      Push $R7
      Call Kmdf98ListHas
      StrCmp $0 1 0 bad
    ${EndIf}
  ${EndIf}
  ${If} $R0 != $R3
  ${AndIf} $R0 != $R4
    Push $R5
    Push $R0
    Call Kmdf98ListHas
    ${If} $0 != 1
      Push "${KMDF98_CONTROL}\Builds\$R0"
      Call Kmdf98KeyExists
      StrCmp $0 0 0 foreign_key
      ; A folder without a name Setup renames or deletes (left empty by the
      ; deletion at a start of Windows) is reused; with one it is foreign,
      ; unless the files are this kit's own, byte for byte, or staged.
!ifdef KMDF_OWN_98
      !insertmacro Kmdf98CutFolder 98
!endif
!ifdef KMDF_OWN_95
      !insertmacro Kmdf98CutFolder 95
!endif
      IfFileExists "$INSTDIR\KMDF\$R0\WDFLDR.O15" bad
      IfFileExists "$INSTDIR\KMDF\$R0\WDF01000.O15" bad
    ${EndIf}
  ${EndIf}
  StrCpy $0 1
  Goto out
  foreign_key:
  bad:
  StrCpy $0 0
  out:
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R4
  Pop $R3
  Pop $R2
  Pop $R0
FunctionEnd


; Push a folder: $0 is the names in it, each followed by a slash ("" for
; none), or "?" when it cannot be read to its end or they do not fit.
Function Kmdf98FolderNames
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $0 "?"
  ; WIN32_FIND_DATAA (minwinbase.h), including room for the obsolete fields.
  System::Alloc 332
  Pop $3
  StrCmp $3 0 done
  System::Call 'kernel32::FindFirstFileA(t "$1\*", i r3) i .r2'
  StrCmp $2 -1 free
  StrCpy $0 ""
  next:
    IntOp $4 $3 + 44 ; cFileName
    System::Call 'kernel32::lstrcpynA(t .r5, i r4, i 260)'
    ${If} $5 != "."
    ${AndIf} $5 != ".."
      StrCpy $0 "$0$5/"
      StrLen $4 $0
      IntCmp $4 700 0 0 unread
    ${EndIf}
    System::Call 'kernel32::FindNextFileA(i r2, i r3) i .r4 ?e'
    Pop $5
    StrCmp $4 0 0 next
    StrCmp $5 18 close ; ERROR_NO_MORE_FILES
  unread:
    StrCpy $0 "?"
  close:
    System::Call 'kernel32::FindClose(i r2)'
  free:
    System::Free $3
  done:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; $0 is 1 when all the folder $INSTDIR holds is what a full uninstall of the
; own KMDF left there and recorded (KMDF98_LEFT): the KMDF folder, in it the
; recorded builds' folders only, in them the images and staging names only.
; Setup may install over it, and the takeover then finishes it (record 0123,
; section 9.2). A folder holding anything else is another's.
Function Kmdf98LeftOnly
  ; (The combined Setup asks on NT too, whose KMDF takes no such record over.)
  Call Kmdf98Is9x
  StrCmp $0 1 0 no
  Push $INSTDIR
  Call Kmdf98FolderNames
  StrCmp $0 "KMDF/" 0 no
  Call Kmdf98LeftBuilds
  Goto out
  no:
  StrCpy $0 0
  out:
FunctionEnd

; $0 is 1 when $INSTDIR\KMDF holds only builds an uninstall recorded.
Function Kmdf98LeftBuilds
  Push $1
  Push $2
  Push $3
  Push $4
  Call Kmdf98LeftKey
  ReadRegStr $1 ${KMDF98_HROOT} $0 "Builds"
  Push $INSTDIR
  Call Kmdf98LeftKeyOf
  ReadRegStr $2 ${KMDF98_HROOT} $0 "Builds"
  StrCmp "$1$2" "" no
  StrCpy $1 "$1,$2"
  Push "$INSTDIR\KMDF"
  Call Kmdf98FolderNames
  StrCmp $0 "?" no
  StrCpy $2 $0
  build:
    StrCmp $2 "" yes
    Push $2
    Call Kmdf98FirstName
    StrCpy $2 $3
    StrCpy $4 $0
    Push $1
    Push $4
    Call Kmdf98ListHas
    StrCmp $0 1 0 no
    Push "$INSTDIR\KMDF\$4"
    Call Kmdf98FolderNames
    StrCmp $0 "?" no
    file:
      StrCmp $0 "" build
      Push $0
      Call Kmdf98FirstName
      ${If} $0 != "WDFLDR.SYS"
      ${AndIf} $0 != "WDF01000.SYS"
      ${AndIf} $0 != "WDFLDR.N16"
      ${AndIf} $0 != "WDF01000.N16"
      ${AndIf} $0 != "WDFLDR.O15"
      ${AndIf} $0 != "WDF01000.O15"
        Goto no
      ${EndIf}
      StrCpy $0 $3
      Goto file
  yes:
  StrCpy $0 1
  Goto out
  no:
  StrCpy $0 0
  out:
  ClearErrors
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Push names from Kmdf98FolderNames: $0 is the first, $3 the rest.
Function Kmdf98FirstName
  Exch $1
  Push $2
  StrCpy $2 0
  char:
    StrCpy $0 $1 1 $2
    StrCmp $0 "/" cut
    StrCmp $0 "" cut
    IntOp $2 $2 + 1
    Goto char
  cut:
  StrCpy $0 $1 $2
  IntOp $2 $2 + 1
  StrCpy $3 $1 "" $2
  Pop $2
  Pop $1
FunctionEnd

; Push a build: $0 is 1 when WININIT.INI gives one of its images to the next
; start's deletion, or cannot be read (record 0123, section 9.2), else 0.
Function Kmdf98BuildPending
  Exch $1
  Push "$INSTDIR\KMDF\$1\WDFLDR.SYS"
  Call Kmdf98Queued
  StrCmp $0 0 0 pending
  Push "$INSTDIR\KMDF\$1\WDF01000.SYS"
  Call Kmdf98Queued
  StrCmp $0 0 done
  pending:
  StrCpy $0 1
  done:
  Pop $1
FunctionEnd

!endif

!ifdef KMDF_OWN_98
; Record 0146, section 3: the preconditions. $Kmdf98Error is "" or the reason.
Function Kmdf98Check
  StrCpy $Kmdf98Error ""
  ClearErrors
  ReadRegDWORD $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Wdm120Supplement"
  ReadRegDWORD $1 ${KMDF98_HROOT} "${KMDF98_KIT}" "Wdm600Files"
  ${If} $0 != 1
  ${OrIf} $1 != 1
    StrCpy $Kmdf98Error "the kit's WDM supplement with the WDM 6.00 files is not installed."
    Return
  ${EndIf}
  ReadRegDWORD $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "WdmApproximate"
  ${If} $0 != 2
    StrCpy $Kmdf98Error "the WDM 6.00 option is not chosen."
    Return
  ${EndIf}
  Push "${KMDF98_VXD_PATH}"
  Push ${KMDF98_VXD_SIZE}
  Push ${KMDF98_VXD_SHA}
  Call Kmdf98FileOk
  ${If} $0 != 1
    StrCpy $Kmdf98Error "the installed WDM supplement (WKW120.VXD) is not this kit's; remove the kit and install this one."
    Return
  ${EndIf}
  ; WKW120 reads InstallLocation; Setup places the files under $INSTDIR.
  ReadRegStr $2 ${KMDF98_HROOT} "${KMDF98_KIT}" "InstallLocation"
  ${If} $2 != $INSTDIR
    StrCpy $Kmdf98Error "the kit's recorded folder ($2) is not the folder Setup installs to ($INSTDIR)."
    Return
  ${EndIf}
  Push $2
  Call Kmdf98PathOk
  ${If} $0 != 1
    StrCpy $Kmdf98Error "the kit's folder $2 is not a path of 8.3 names of at most 200 characters under a drive letter."
    Return
  ${EndIf}
  Call Kmdf98Preflight
FunctionEnd

; The part of Kmdf98Check that reads only what Setup's own sections have
; not yet written, so .onInit and the route page can run it before any
; write: the kit folder Setup installs to, a build whose images wait for the
; next start's deletion ($Kmdf98Pending 1), the record's ownership, and a
; library registration of another's. $Kmdf98Error is "" or the reason.
Function Kmdf98Preflight
  StrCpy $Kmdf98Error ""
  StrCpy $Kmdf98Pending 0
  Push $INSTDIR
  Call Kmdf98PathOk
  ${If} $0 != 1
    StrCpy $Kmdf98Error "the kit's folder $INSTDIR is not a path of 8.3 names of at most 200 characters under a drive letter."
    Return
  ${EndIf}
  Push "${KMDF98_BUILD}"
  Call Kmdf98BuildPending
  ${If} $0 == 1
    StrCpy $Kmdf98Pending 1
    StrCpy $Kmdf98Error "${KMDF98_PENDING_TEXT}"
    Return
  ${EndIf}
  ReadRegStr $Kmdf98Record ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  Push "${KMDF98_BUILD}"
  Call Kmdf98Owned
  ReadRegStr $1 ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
  ${If} $1 != ""
  ${AndIf} $1 != "WkWdf01000"
    StrCpy $0 0
  ${EndIf}
  ${If} $0 != 1
    StrCpy $Kmdf98Error "a KMDF selection, build or folder that this Setup did not record exists (HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\WkWdf)."
  ${EndIf}
FunctionEnd
!endif

!ifdef KMDF_OWN_95
; Push a path; $0 is 1 when WINWDM.386 takes it as its folder and the
; active build's folder fits its path limit: X:\ and a folder below the
; root, printable ASCII, no trailing backslash, and the library's full name
; at most 259 characters (src/kernel/vxd_kmdf.h, WkLibKmdfOwnFolder).
Function Kmdf95PathOk
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $0 0
  StrLen $2 $1
  IntCmp $2 4 0 bad
  StrLen $2 "$1\KMDF\${KMDF95_BUILD}\WDF01000.SYS"
  IntCmp $2 259 0 0 bad
  StrCpy $3 $1 1
  StrCpy $4 "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
  Call Kmdf98CharIn
  StrCmp $5 1 0 bad
  StrCpy $3 $1 2 1
  StrCmp $3 ":\" 0 bad
  StrCpy $3 $1 1 -1
  StrCmp $3 "\" bad
  StrCpy $4 "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\${KMDF95_PUNCT}"
  StrCpy $2 3
  next:
    StrCpy $3 $1 1 $2
    StrCmp $3 "" good
    Call Kmdf98CharIn
    StrCmp $5 1 0 bad
    IntOp $2 $2 + 1
    Goto next
  good:
  StrCpy $0 1
  bad:
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Record 0123, sections 3.1 and 5: the preconditions on Windows 95.
; $Kmdf98Error is "" or the reason.
Function Kmdf95Check
  StrCpy $Kmdf98Error ""
  ; WINWDM.386 takes its folder from the StaticVxD Setup wrote, whatever
  ; the file's name (WINWDM.386, or WINWDMB.386 while an upgrade publishes
  ; it; src/kernel/vxd_modlib.h, WkLibFolder): printable ASCII, shorter
  ; than 259 characters, the folder Setup installs to.
  ReadRegStr $2 ${KMDF98_HROOT} "${KMDF95_VXD_KEY}" "StaticVxD"
  ; A REG_SZ only (vxd_loader.c, folder: another type falls back to the
  ; Windows folder's WINWDM).
  StrCpy $5 0
  System::Call 'advapi32::RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, t "${KMDF95_VXD_KEY}", i 0, i 0x20019, *i .r3) i .r4'
  ${If} $4 == 0
    System::Call 'advapi32::RegQueryValueExA(i r3, t "StaticVxD", i 0, *i .r5, p 0, p 0) i .r4'
    System::Call 'advapi32::RegCloseKey(i r3)'
  ${EndIf}
  ${If} $4 != 0
  ${OrIf} $5 != 1
    Goto static_bad
  ${EndIf}
  StrLen $3 "$INSTDIR\"
  StrCpy $4 $2 $3
  StrCpy $5 $2 "" $3
  StrLen $6 $2
  ${If} $4 != "$INSTDIR\"
  ${OrIf} $5 == ""
  ${OrIf} $6 > 258
    Goto static_bad
  ${EndIf}
  ; The file's name: no backslash, the characters WkLibFolder takes.
  StrCpy $4 "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789${KMDF95_PUNCT}"
  StrCpy $7 $5
  StrCpy $6 0
  static_next:
    StrCpy $3 $7 1 $6
    StrCmp $3 "" static_ok
    Call Kmdf98CharIn
    StrCmp $5 1 0 static_bad
    IntOp $6 $6 + 1
    Goto static_next
  static_bad:
    StrCpy $Kmdf98Error "WINWDM.386 is not registered from the folder Setup installs to ($INSTDIR)."
    Return
  static_ok:
  Call Kmdf95Preflight
FunctionEnd

; The part of Kmdf95Check that reads only what Setup's own sections have
; not yet written, so .onInit and the route page run it before any write:
; the kit folder Setup installs to, a build whose images wait for the next
; start's deletion ($Kmdf98Pending 1), and the record's ownership.
; $Kmdf98Error is "" or the reason.
Function Kmdf95Preflight
  StrCpy $Kmdf98Error ""
  StrCpy $Kmdf98Pending 0
  Push $INSTDIR
  Call Kmdf95PathOk
  ${If} $0 != 1
    StrCpy $Kmdf98Error "the kit's folder $INSTDIR is not one WINWDM.386 can load the framework from: a folder below a drive's root, in letters, digits and ordinary punctuation, short enough for KMDF\${KMDF95_BUILD}\WDF01000.SYS to fit in 259 characters."
    Return
  ${EndIf}
  Push "${KMDF95_BUILD}"
  Call Kmdf98BuildPending
  ${If} $0 == 1
    StrCpy $Kmdf98Pending 1
    StrCpy $Kmdf98Error "${KMDF98_PENDING_TEXT}"
    Return
  ${EndIf}
  ReadRegStr $Kmdf98Record ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  Push "${KMDF95_BUILD}"
  Call Kmdf98Owned
  StrCmp $0 1 0 foreign
  Return
  foreign:
    StrCpy $Kmdf98Error "a KMDF selection, build or folder that this Setup did not record exists (HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\WkWdf)."
FunctionEnd
!endif

!ifdef KMDF_OWN_98 | KMDF_OWN_95
!macro Kmdf98Made bit
  IntOp $Kmdf98Made $Kmdf98Made | ${bit}
  ClearErrors
  WriteRegDWORD ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created" $Kmdf98Made
  IfErrors failed
!macroend

!macro Kmdf98File stem extension size sha
  Push "${KMDFV_FOLDER}\${stem}.${extension}"
  Push ${size}
  Push ${sha}
  Call Kmdf98FileOk
!macroend


!macro Kmdf98Stage source stem size sha state point copyfail flushfail
  !insertmacro Kmdf98File "${stem}" SYS ${size} ${sha}
  ${If} $0 != 1
    !insertmacro Kmdf98File "${stem}" N16 ${size} ${sha}
    ${If} $0 != 1
      ; A previous rename may have left only the held copy usable.
      ${IfNot} ${FileExists} "${KMDFV_FOLDER}\${stem}.SYS"
      ${AndIf} ${FileExists} "${KMDFV_FOLDER}\${stem}.O15"
        ClearErrors
        Rename "${KMDFV_FOLDER}\${stem}.O15" "${KMDFV_FOLDER}\${stem}.SYS"
        IfErrors failed
        !insertmacro Kmdf98File "${stem}" SYS ${size} ${sha}
        ${If} $0 == 1
          StrCpy ${state} "restored"
          Goto stage_done_${stem}
        ${EndIf}
      ${EndIf}
      Delete "${KMDFV_FOLDER}\${stem}.N16"
      IfFileExists "${KMDFV_FOLDER}\${stem}.N16" failed
      StrCpy $Kmdf98Step "copy ${stem}.N16"
      ClearErrors
      File "/oname=${stem}.N16" "${source}"
      IfErrors failed
      !insertmacro Kmdf98Point ${point}
      !insertmacro Kmdf98FailAt ${copyfail}
      StrCpy $Kmdf98Step "verify ${stem}.N16"
      !insertmacro Kmdf98File "${stem}" N16 ${size} ${sha}
      StrCmp $0 1 0 failed
    ${EndIf}
    StrCpy $Kmdf98Step "flush ${stem}.N16"
    !insertmacro Kmdf98FailAt ${flushfail}
    !insertmacro FlushSetupPath "${KMDFV_FOLDER}\${stem}.N16" failed
  ${EndIf}
  stage_done_${stem}:
!macroend

; A staged name that is not this kit's image goes to the Windows folder, as
; <stem>.B01 or the next free number: in the kit's own folder it would stop a
; new installation after an uninstall.
!macro Kmdf98Aside stem size sha
  ${If} ${FileExists} "${KMDFV_FOLDER}\${stem}.N16"
    !insertmacro Kmdf98File "${stem}" N16 ${size} ${sha}
    ${If} $0 != 1
      ; An empty one holds nothing of anybody's.
      StrCpy $0 1
      FileOpen $1 "${KMDFV_FOLDER}\${stem}.N16" r
      FileSeek $1 0 END $0
      FileClose $1
    ${EndIf}
    ${If} $0 == 0
      Delete "${KMDFV_FOLDER}\${stem}.N16"
    ${Else}
      !insertmacro Kmdf98File "${stem}" N16 ${size} ${sha}
    ${EndIf}
    ${If} $0 != 1
    ${AndIf} ${FileExists} "${KMDFV_FOLDER}\${stem}.N16"
      StrCpy $Kmdf98Step "move ${stem}.N16 away"
      StrCpy $1 0
      ${Do}
        IntOp $1 $1 + 1
        IntCmp $1 99 0 0 unread
        IntFmt $0 "%02u" $1
      ${LoopWhile} ${FileExists} "${KMDF98_ASIDE}\${stem}.B$0"
      ClearErrors
      Rename "${KMDFV_FOLDER}\${stem}.N16" "${KMDF98_ASIDE}\${stem}.B$0"
      IfErrors unread
      Push "KMDF: ${KMDFV_FOLDER}\${stem}.N16 is not this kit's and was moved to ${KMDF98_ASIDE}\${stem}.B$0."
      Call AppendSetupLog
    ${EndIf}
  ${EndIf}
!macroend
!macro Kmdf98AsideBoth
  !insertmacro Kmdf98Aside WDFLDR ${KMDFV_LDR_SIZE} ${KMDFV_LDR_SHA}
  !insertmacro Kmdf98Aside WDF01000 ${KMDFV_LIB_SIZE} ${KMDFV_LIB_SHA}
!macroend

!macro Kmdf98Place stem size sha state held placed renamefail
  !insertmacro Kmdf98File "${stem}" SYS ${size} ${sha}
  ${If} $0 != 1
    StrCpy $Kmdf98Step "rename ${stem}.SYS"
    ${If} ${FileExists} "${KMDFV_FOLDER}\${stem}.SYS"
      Delete "${KMDFV_FOLDER}\${stem}.O15"
      IfFileExists "${KMDFV_FOLDER}\${stem}.O15" failed
      ClearErrors
      Rename "${KMDFV_FOLDER}\${stem}.SYS" "${KMDFV_FOLDER}\${stem}.O15"
      IfErrors failed
    ${EndIf}
    ${If} ${FileExists} "${KMDFV_FOLDER}\${stem}.O15"
      StrCpy ${state} "held"
    ${EndIf}
    !insertmacro Kmdf98Point ${held}
    !insertmacro Kmdf98FailAt ${renamefail}
    ClearErrors
    Rename "${KMDFV_FOLDER}\${stem}.N16" "${KMDFV_FOLDER}\${stem}.SYS"
    IfErrors failed
    ${If} ${state} == "held"
      StrCpy ${state} "replaced"
    ${Else}
      StrCpy ${state} "new"
    ${EndIf}
    !insertmacro Kmdf98Point ${placed}
  ${EndIf}
!macroend

!macro Kmdf98PutBack stem
  ${IfNot} ${FileExists} "${KMDFV_FOLDER}\${stem}.SYS"
  ${AndIf} ${FileExists} "${KMDFV_FOLDER}\${stem}.O15"
    Rename "${KMDFV_FOLDER}\${stem}.O15" "${KMDFV_FOLDER}\${stem}.SYS"
  ${EndIf}
!macroend

!macro Kmdf98Values action
  !insertmacro ${action} Str "${KMDF98_KIT}" "Kmdf98Setup" "installed"
  !insertmacro ${action} Str "${KMDF98_KIT}" "Kmdf98Build" "${KMDFV_BUILD}"
!if "${KMDFV}" == "98"
  !insertmacro ${action} Str "${KMDF98_VERSIONS}\1" "Service" "WkWdf01000"
!endif
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "WdfLdrSize" ${KMDFV_LDR_SIZE}
!if "${KMDFV}" == "98"
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "WdfLdrEntryRva" ${KMDF98_LDR_ENTRY}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "WdfLdrImageSize" ${KMDF98_LDR_IMAGE}
!endif
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "Wdf01000Size" ${KMDFV_LIB_SIZE}
!if "${KMDFV}" == "98"
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "Wdf01000EntryRva" ${KMDF98_LIB_ENTRY}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "Wdf01000ImageSize" ${KMDF98_LIB_IMAGE}
!endif
  !insertmacro ${action} Sha "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "WdfLdrSha256" "${KMDFV_LDR_SHA}"
  !insertmacro ${action} Sha "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}" "Wdf01000Sha256" "${KMDFV_LIB_SHA}"
  !insertmacro ${action} Str "${KMDF98_CONTROL}" "ActiveBuild" "${KMDFV_BUILD}"
  !insertmacro ${action} Str "${KMDF98_CONTROL}" "Route" "own"
!macroend

; $0 is the ownership bits, 0 when the value is not there, -1 when it holds
; none of them, -2 when it is there and cannot be read.
Function Kmdf98ReadCreated
  ClearErrors
  !insertmacro Kmdf98Faulted read_created created_unread
  ReadRegDWORD $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created"
  ${IfNot} ${Errors}
    ${If} $0 < 0
    ${OrIf} $0 > 3
      StrCpy $0 -1
    ${EndIf}
    Return
  ${EndIf}
  created_unread:
  System::Call 'advapi32::RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, t "${KMDF98_KIT}", i 0, i 1, *i .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegQueryValueExA(i r1, t "Kmdf98Created", i 0, p 0, p 0, p 0) i .r0'
    System::Call 'advapi32::RegCloseKey(i r1)'
  ${EndIf}
  ${If} $0 == 2
    StrCpy $0 0
  ${Else}
    StrCpy $0 -2
  ${EndIf}
FunctionEnd

!ifdef KMDF_OWN_95
; The configured route and build, in the log and the details; WINWDM.386
; logs the route it runs at each start (record 0123, section 3.1).
!macro Kmdf95Status
  ${If} $Kmdf98RouteWas != "own"
    DetailPrint "KMDF: the framework route is now own (build ${KMDF95_BUILD}); it applies from the next start of Windows."
  ${EndIf}
  Push "KMDF: configured route own, build ${KMDF95_BUILD}; WINWDM.386 reads it at the next start of Windows."
  Call AppendSetupLog
!macroend
!endif

; The installation of one system's pair, inserted below once for each
; system the kit carries, with these names defined: KMDFV (98 or 95), the
; build, its folder, the payload's sources, sizes and digests, and the
; system's name for the messages.
!macro Kmdf98InstallFunctions
Function Kmdf${KMDFV}ValuesOk
!if "${KMDFV}" == "98"
  Push "${KMDF98_SERVICE}"
  Call Kmdf98KeyExists
  StrCmp $0 1 +3
    StrCpy $Kmdf98Why "the service key ${KMDF98_SERVICE} is missing"
    Goto failed
!endif
  !insertmacro Kmdf98Values Kmdf98Back
  Call Kmdf98ReadCreated
  StrCmp $0 $Kmdf98Made +3
    StrCpy $Kmdf98Why "Kmdf98Created did not read back from ${KMDF98_KIT}"
    Goto failed
  StrCpy $0 1
  Return
  failed:
  StrCpy $0 0
FunctionEnd

; KmdfInstall on the route Setup lays itself. $KmdfResult is "" or the failure.
Function Kmdf${KMDFV}Install
  StrCpy $KmdfResult ""
  StrCpy $Kmdf98Why ""
  StrCpy $Kmdf98Step "prepare the KMDF files"
  ReadRegStr $Kmdf98Record ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  Call KmdfLegacyDetect
  Call Kmdf${KMDFV}Check
  ${If} $Kmdf98Error != ""
    ; (Over an earlier kit's Microsoft pair too: KMDF is off without it.)
    ${If} $KmdfExplicit == 1
    ${OrIf} $Kmdf98Record == "installed"
    ${OrIf} $Kmdf98Pending == 1
    ${OrIf} $KmdfLegacyActive == 1
    ${OrIf} $KmdfLegacyPrior != ""
      StrCpy $KmdfResult "The own KMDF for ${KMDFV_SYSTEM} was not installed: $Kmdf98Error"
    ${Else}
      Push "KMDF: the own KMDF for ${KMDFV_SYSTEM} was left out: $Kmdf98Error"
      Call AppendSetupLog
      ; Ticked on the levels page, for example with a WDM level below
      ; 6.00 chosen: say why it was left out. Silent Setup only logs.
      ${IfNot} ${Silent}
        MessageBox MB_OK|MB_ICONINFORMATION "The own KMDF for ${KMDFV_SYSTEM} was left out: $Kmdf98Error Setup goes on with the other chosen components." /SD IDOK
      ${EndIf}
    ${EndIf}
    Return
  ${EndIf}
  Call KmdfLegacyWanted
  ${If} $0 != ""
    StrCpy $KmdfResult $0
    Return
  ${EndIf}
  StrCpy $Kmdf98Published 0
  StrCpy $Kmdf98Upgrade 0
  StrCpy $Kmdf98Old ""
  StrCpy $Kmdf98Incoming "${KMDFV_BUILD}"
  Call Kmdf98Adopt
  StrCmp $KmdfResult "" +2
    Return
  !insertmacro Kmdf98Get "" install_get_setup $Kmdf98Record "${KMDF98_KIT}" "Kmdf98Setup" unread
  ${If} $Kmdf98Record != ""
    StrCpy $Kmdf98Defer 1
    Call Kmdf98Settle
    StrCpy $Kmdf98Defer 0
    ${If} $KmdfResult != ""
      StrCpy $KmdfResult "Setup could not finish the earlier KMDF change: $KmdfResult Close the program that uses the files, then run Setup again."
      Return
    ${EndIf}
    ; A removal's record of retired builds only (or none, once Settle took
    ; the last): a fresh installation beside them.
    !insertmacro Kmdf98Get "" install_get_setup2 $Kmdf98Record "${KMDF98_KIT}" "Kmdf98Setup" unread
    ${If} $Kmdf98Record == "retired"
      StrCpy $Kmdf98Record ""
    ${EndIf}
  ${EndIf}
  ; Read again after the settling, which may have written WININIT.INI.
  Push "${KMDFV_BUILD}"
  Call Kmdf98BuildPending
  ${If} $0 == 1
    StrCpy $Kmdf98Pending 1
    StrCpy $KmdfResult "The own KMDF for ${KMDFV_SYSTEM} was not installed: ${KMDF98_PENDING_TEXT}"
    Push "KMDF: $KmdfResult"
    Call AppendSetupLog
    Return
  ${EndIf}
  !insertmacro Kmdf98Get "" install_get_route $Kmdf98RouteWas "${KMDF98_CONTROL}" "Route" unread
  !insertmacro Kmdf98Get "" install_get_activebuild $Kmdf98ActiveWas "${KMDF98_CONTROL}" "ActiveBuild" unread
  ${If} $KmdfLegacyPrior != ""
    ; An earlier run's commit over an earlier kit's Microsoft route, not read
    ; back (record 0180, section 3.3): what a rollback puts back is what that
    ; run found.
    StrCpy $Kmdf98Published 1
    StrCpy $Kmdf98RouteWas ""
    StrCmp $KmdfLegacyPrior "microsoft" 0 +2
      StrCpy $Kmdf98RouteWas "microsoft"
    StrCmp $Kmdf98ActiveWas "${KMDFV_BUILD}" 0 +2
      StrCpy $Kmdf98ActiveWas ""
  ${EndIf}
  StrCpy $Kmdf98LdrMove ""
  StrCpy $Kmdf98LibMove ""
  StrCpy $Kmdf98Refresh 0
  StrCpy $Kmdf98New 0
  ; Another build's record: the new build is laid and published beside it,
  ; and the replaced one retired only once the new one is flushed and read
  ; back; the running boot keeps the folder it read at its start (record
  ; 0123, section 9.2).
  !insertmacro Kmdf98Get "" install_get_build $0 "${KMDF98_KIT}" "Kmdf98Build" unread
  ; (An installation stopped before it named its build is finished as one.)
  ${If} $Kmdf98Record != ""
  ${AndIf} $0 != ""
  ${AndIf} $0 != "${KMDFV_BUILD}"
    StrCpy $Kmdf98Old $0
    !insertmacro Kmdf98AsideBoth
    ; A build an interrupted upgrade before this one replaced, still whole:
    ; it joins the list, which the settling after the read-back gives on, or
    ; is this run's own build, the next one now. Only then does the replaced
    ; value go, so that this upgrade can use it.
    !insertmacro Kmdf98Get "" install_get_replaced $1 "${KMDF98_KIT}" "Kmdf98Replaced" unread
    ${If} $1 != ""
    ${AndIf} $1 != $Kmdf98Old
    ${AndIf} $1 != "${KMDFV_BUILD}"
      !insertmacro Kmdf98Get "" install_get_retired $2 "${KMDF98_KIT}" "Kmdf98Retired" unread
      Push $2
      Push $1
      Call Kmdf98ListAdd
      StrCpy $2 $0
      Push $1
      Call Kmdf98ListHolds
      StrCmp $0 "" 0 unlisted
      Push $2
      Call Kmdf98WriteRetired
      StrCmp $0 "" 0 unlisted
    ${EndIf}
    !insertmacro Kmdf98Put install_next "Kmdf98Next" "${KMDFV_BUILD}" unwritten
    ${If} $1 != ""
      !insertmacro Kmdf98Drop "" install_replaced "Kmdf98Replaced" unwritten
    ${EndIf}
    StrCpy $Kmdf98Upgrade 1
    !insertmacro Kmdf98Point 1
    ; A listed build asked for again (its images are not waiting for the next
    ; start's deletion, or the preflight refused it) is laid like any other:
    ; its images are checked against the payload's sizes and SHA-256 and
    ; kept; it stays on the list until the commit has read back
    ; (Kmdf98Settle then takes it off).
    Call Kmdf98ReadCreated
    StrCmp $0 -2 unread
    StrCpy $Kmdf98Made $0
    ${If} $Kmdf98Made < 0
      StrCpy $Kmdf98Made 0
    ${EndIf}
    Goto files
  ${EndIf}
  Call Kmdf98ReadCreated
  StrCmp $0 -2 unread
  StrCpy $Kmdf98Made $0
  ${If} $Kmdf98Made < 0
    StrCpy $Kmdf98Made 0
  ${EndIf}
  !insertmacro Kmdf98Get "" install_get_setup3 $0 "${KMDF98_KIT}" "Kmdf98Setup" unread
  ${If} $0 == ""
  ${OrIf} $0 == "retired"
  ${OrIf} $KmdfLegacyPrior != ""
    StrCpy $Kmdf98New 1
  ${EndIf}
  ; A migration that was not read back is completed, never repaired.
  ${If} $0 == "installed"
  ${AndIf} $KmdfLegacyPrior == ""
    StrCpy $Kmdf98Refresh 1
    !insertmacro Kmdf98File WDFLDR SYS ${KMDFV_LDR_SIZE} ${KMDFV_LDR_SHA}
    ${If} $0 == 1
      !insertmacro Kmdf98File WDF01000 SYS ${KMDFV_LIB_SIZE} ${KMDFV_LIB_SHA}
      ${If} $0 == 1
        Call Kmdf${KMDFV}ValuesOk
        ${If} $0 == 1
          ; These names can survive a cut after the final move.
          IfFileExists "${KMDFV_FOLDER}\WDFLDR.N16" cleanup
          IfFileExists "${KMDFV_FOLDER}\WDF01000.N16" cleanup
          IfFileExists "${KMDFV_FOLDER}\WDFLDR.O15" cleanup
          IfFileExists "${KMDFV_FOLDER}\WDF01000.O15" cleanup
!if "${KMDFV}" == "95"
          !insertmacro Kmdf95Status
!endif
          Call Kmdf98AskRestart
          Call Kmdf98RetireDeferred
          Return
        ${EndIf}
      ${EndIf}
    ${EndIf}
    StrCpy $Kmdf98Why ""
    Goto files
  ${EndIf}
  ; A staged name from before the record: a cut of a kit up to 1.10 leaves one
  ; half written, and nothing else says whose it is. It moves away before the
  ; record claims it.
  ${If} $Kmdf98New == 1
    !insertmacro Kmdf98AsideBoth
  ${EndIf}
  ClearErrors
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup" "pending"
  IfErrors failed
  !insertmacro Kmdf98Point 9
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build" "${KMDFV_BUILD}"
  IfErrors failed
  !insertmacro Kmdf98Point 2
  files:
  ${If} $Kmdf98Refresh == 1
    ; A repair owes the restart from its first file on.
    !insertmacro Kmdf98Put repair_restart "Kmdf98Restart" "1" failed
  ${EndIf}
  ; The record is on the disk before the first file, so that the next run
  ; knows the folder a power cut leaves (issue 0047).
  StrCpy $Kmdf98Step "save the KMDF record"
  !insertmacro Kmdf98Flush "${KMDF98_KIT}"
  ClearErrors
  SetOutPath "${KMDFV_FOLDER}"
  IfErrors failed
  !insertmacro Kmdf98Stage "${KMDFV_LOADER}" WDFLDR ${KMDFV_LDR_SIZE} ${KMDFV_LDR_SHA} $Kmdf98LdrMove 10 30 31
  !insertmacro Kmdf98Point 11
  !insertmacro Kmdf98Stage "${KMDFV_LIBRARY}" WDF01000 ${KMDFV_LIB_SIZE} ${KMDFV_LIB_SHA} $Kmdf98LibMove 12 32 33
  !insertmacro Kmdf98Point 13
  !insertmacro Kmdf98Place WDFLDR ${KMDFV_LDR_SIZE} ${KMDFV_LDR_SHA} $Kmdf98LdrMove 14 3 34
  !insertmacro Kmdf98Place WDF01000 ${KMDFV_LIB_SIZE} ${KMDFV_LIB_SHA} $Kmdf98LibMove 15 16 35
  SetOutPath "$INSTDIR"
  ; The renames are on the disk before the registry names the build or the
  ; one before it is given up, as far as Windows lets Setup ask.
  !insertmacro FlushSetupDrive9x "$INSTDIR" entries
  entries:
  StrCpy $Kmdf98Step "register the KMDF build"
  ${If} $Kmdf98Refresh == 1
    Call Kmdf${KMDFV}ValuesOk
    StrCmp $0 1 success
    StrCpy $Kmdf98Why ""
  ${EndIf}
  ; Before anything under Control\WkWdf: the selector this commit replaces.
  Call KmdfLegacyBeforeCommit
  ${If} $0 != ""
    StrCpy $Kmdf98Why $0
    Goto failed
  ${EndIf}
  StrCpy $1 "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}"
  ClearErrors
  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrSize" ${KMDFV_LDR_SIZE}
  WriteRegBin ${KMDF98_HROOT} $1 "WdfLdrSha256" ${KMDFV_LDR_SHA}
!if "${KMDFV}" == "98"
  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrEntryRva" ${KMDF98_LDR_ENTRY}
  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrImageSize" ${KMDF98_LDR_IMAGE}
!endif
  WriteRegDWORD ${KMDF98_HROOT} $1 "Wdf01000Size" ${KMDFV_LIB_SIZE}
  WriteRegBin ${KMDF98_HROOT} $1 "Wdf01000Sha256" ${KMDFV_LIB_SHA}
!if "${KMDFV}" == "98"
  WriteRegDWORD ${KMDF98_HROOT} $1 "Wdf01000EntryRva" ${KMDF98_LIB_ENTRY}
  WriteRegDWORD ${KMDF98_HROOT} $1 "Wdf01000ImageSize" ${KMDF98_LIB_IMAGE}
!endif
  IfErrors failed
  !insertmacro Kmdf98Point 4
!if "${KMDFV}" == "98"
  !insertmacro Kmdf98Faulted service_probe failed
  Push "${KMDF98_SERVICE}"
  Call Kmdf98KeyExists
  ; One that cannot be read is not Setup's to claim.
  StrCmp $0 -1 failed
  ${If} $0 != 1
    ; The bit before the key: an interruption between them keeps ownership.
    !insertmacro Kmdf98Made ${KMDF98_MADE_SERVICE}
    !insertmacro Kmdf98Point 5
    System::Call 'advapi32::RegCreateKeyA(p ${KMDF98_HROOT_HANDLE}, t "${KMDF98_SERVICE}", *p .r1) i .r0'
    StrCmp $0 0 0 failed
    System::Call 'advapi32::RegCloseKey(p r1)'
  ${EndIf}
  !insertmacro Kmdf98Get "" library_probe $0 "${KMDF98_VERSIONS}\1" "Service" failed
  ${If} $0 == ""
    !insertmacro Kmdf98Made ${KMDF98_MADE_LIBRARY}
    ClearErrors
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service" "WkWdf01000"
    IfErrors failed
  ${EndIf}
!else
  ; Windows 95 has no service key and no library registration of the kit's.
  !insertmacro Kmdf98Point 5
!endif
  ClearErrors
  WriteRegDWORD ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created" $Kmdf98Made
  IfErrors failed
  !insertmacro Kmdf98Point 17
  ; Never select a build whose images wait for the next start's deletion.
  ; The whole wait for a file that is away, whatever an earlier look found.
  StrCpy $Kmdf98Step "check the deletion queue"
  StrCpy $WininitNone 0
  Push "${KMDFV_BUILD}"
  Call Kmdf98BuildPending
  ${If} $0 == 1
    StrCpy $Kmdf98Pending 1
    StrCpy $Kmdf98Why "WININIT.INI names or may name its files for deletion"
    Goto failed
  ${EndIf}
  ; A restart is owed from here on; a run cut before it asks for it leaves
  ; the value, and the next run asks.
  !insertmacro Kmdf98Put commit_restart "Kmdf98Restart" "1" failed
  ; The commit: ActiveBuild, then Route last (WKW120 reads both at Device_Init).
  ClearErrors
  StrCpy $Kmdf98Published 1
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild" "${KMDFV_BUILD}"
  IfErrors failed
  !insertmacro Kmdf98Point 6
  !insertmacro Kmdf98FailAt 36
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route" "own"
  IfErrors failed
  !insertmacro Kmdf98Point 7
  ${If} $Kmdf98Upgrade == 1
    ; Published: the record names the build it replaces, then the new build.
    ; The replaced build is retired only after the flush and read-back.
    ClearErrors
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Replaced" $Kmdf98Old
    IfErrors failed
    !insertmacro Kmdf98Point 40
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build" "${KMDFV_BUILD}"
    IfErrors failed
    !insertmacro Kmdf98Drop "" commit_next "Kmdf98Next" failed
    ; A listed build selected again stays on the list until the read-back.
    !insertmacro Kmdf98Point 41
  ${EndIf}
  ; (ReadRegStr of an absent value sets the error flag.)
  ClearErrors
  ${If} $Kmdf98Refresh == 0
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup" "installed"
    IfErrors failed
  ${EndIf}
  !insertmacro Kmdf98Point 18
  ; Route commits the selection and the kit record marks it installed.
  ; Flush both before reporting success.
  !insertmacro Kmdf98Flush "${KMDF98_KIT}"
!if "${KMDFV}" == "98"
  !insertmacro Kmdf98Flush "${KMDF98_SERVICE}"
  !insertmacro Kmdf98Flush "${KMDF98_VERSIONS}\1"
!endif
  !insertmacro Kmdf98Flush "${KMDF98_CONTROL}\Builds\${KMDFV_BUILD}"
  !insertmacro Kmdf98Flush "${KMDF98_CONTROL}"
  !insertmacro Kmdf98Tamper
  Call Kmdf${KMDFV}ValuesOk
  StrCmp $0 1 0 failed
  Call KmdfLegacyCommitted
  !insertmacro Kmdf98Point 19
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Retired"
  ${If} $Kmdf98Upgrade == 1
  ${OrIf} $0 != ""
    ; Flushed and read back: the replaced build is taken out of use (its
    ; images given to the next start's deletion), and a listed build
    ; selected again leaves the list.
    Call Kmdf98Settle
    ${If} $KmdfResult != ""
      Push "KMDF: the replaced build $Kmdf98Old is taken out of use at the next run of Setup: $KmdfResult"
      Call AppendSetupLog
      StrCpy $KmdfResult ""
    ${EndIf}
    !insertmacro Kmdf98Point 42
  ${EndIf}
  success:
  ${If} $Kmdf98Refresh == 0
  ${OrIf} $Kmdf98LdrMove != ""
  ${OrIf} $Kmdf98LibMove != ""
  ${OrIf} $Kmdf98RouteWas != "own"
    SetRebootFlag true
  ${EndIf}
  cleanup:
  Call Kmdf98AskRestart
  Delete "${KMDFV_FOLDER}\WDFLDR.N16"
  Delete "${KMDFV_FOLDER}\WDF01000.N16"
  Delete "${KMDFV_FOLDER}\WDFLDR.O15"
  Delete "${KMDFV_FOLDER}\WDF01000.O15"
  Call Kmdf98RetireDeferred
  !insertmacro Kmdf98Point 20
  Push "KMDF: own KMDF for ${KMDFV_SYSTEM} installed, build ${KMDFV_BUILD}."
  Call AppendSetupLog
!if "${KMDFV}" == "95"
  !insertmacro Kmdf95Status
!endif
  Goto done
  failed:
    SetOutPath "$INSTDIR"
    ${If} $Kmdf98Why != ""
      Push "KMDF: own KMDF for ${KMDFV_SYSTEM} registration failed: $Kmdf98Why."
      Call AppendSetupLog
    ${EndIf}
    StrCpy $1 0
    ${If} $KmdfLegacyPrior == "unreadable"
      StrCpy $KmdfResult "Setup could not put back the earlier KMDF selection (Kmdf98PriorRoute cannot be read). Run Setup again."
      Goto done
    ${EndIf}
    ${If} $Kmdf98New == 0
    ${OrIf} $Kmdf98RouteWas == "microsoft"
      StrCpy $1 $Kmdf98Published
    ${EndIf}
    ${If} $1 == 1
      ; The selection this run wrote goes back (an earlier kit's Route =
      ; microsoft too, so that the next run takes the own route again; the
      ; VxDs take it as no KMDF until then), read back and flushed,
      ; before anything else; if it cannot, nothing is taken away and the
      ; next run decides by the selection.
      Call Kmdf98RestoreSelection
      ${If} $0 != ""
        StrCpy $KmdfResult "Setup could not put back the earlier KMDF selection ($0). Run Setup again."
        Goto done
      ${EndIf}
      !insertmacro Kmdf98CutAt 50
    ${EndIf}
    ${If} $Kmdf98Upgrade == 1
      ; The installed build stays; the new one is the next build again, kept
      ; for a retry (the next run that installs another build, or a removal,
      ; takes it out of use); then the replaced value goes.
      ; If that write fails, nothing more moves: the record still names the
      ; new build installed and the old one replaced, and the next run's
      ; settling, which finds the old one selected, finishes the rollback.
      ; Each step is checked before the next (the old build given back
      ; before the replaced value goes).
      !insertmacro Kmdf98Put rollback_next "Kmdf98Next" "${KMDFV_BUILD}" rollback_reported
      !insertmacro Kmdf98CutAt 51
      !insertmacro Kmdf98Put rollback_build "Kmdf98Build" $Kmdf98Old rollback_reported
      !insertmacro Kmdf98CutAt 52
      !insertmacro Kmdf98Drop "" rollback_replaced "Kmdf98Replaced" rollback_reported
      !insertmacro Kmdf98CutAt 53
      rollback_reported:
      Push "${KMDF98_KIT}"
      Call Kmdf98FlushKey
      StrCpy $KmdfResult "Setup could not install build ${KMDFV_BUILD} of RDC's own KMDF for ${KMDFV_SYSTEM}; build $Kmdf98Old stays in use. Run Setup again."
      Push "KMDF: the upgrade failed at step: $Kmdf98Step."
      Call AppendSetupLog
      Goto done
    ${EndIf}
    ${If} $Kmdf98New == 0
      ; What is in place was checked against this build and stays; the next
      ; run finishes. Only a file missing between its two renames goes back.
      !insertmacro Kmdf98PutBack WDF01000
      !insertmacro Kmdf98PutBack WDFLDR
      Delete "${KMDFV_FOLDER}\WDFLDR.N16"
      Delete "${KMDFV_FOLDER}\WDF01000.N16"
      StrCpy $KmdfResult "Setup could not refresh RDC's own KMDF for ${KMDFV_SYSTEM}. Run Setup again to finish the repair."
      Push "KMDF: the refresh failed at step: $Kmdf98Step."
      Call AppendSetupLog
      Goto done
    ${EndIf}
    Call Kmdf98Remove
    StrCmp $KmdfResult "" 0 notclean
      ${If} $Kmdf98Why != ""
        StrCpy $KmdfResult "Setup could not register the own KMDF for ${KMDFV_SYSTEM} ($Kmdf98Why); what it placed was taken back."
      ${Else}
        StrCpy $KmdfResult "Setup could not install the own KMDF files for ${KMDFV_SYSTEM}; what it placed was taken back."
      ${EndIf}
      Goto done
    notclean:
    StrCpy $KmdfResult "Setup could not install the own KMDF files for ${KMDFV_SYSTEM}, and could not remove all it placed; run Setup /REMOVE-KMDF. $KmdfResult"
    Goto done
  unwritten:
    StrCpy $0 "the KMDF record in ${KMDF98_KIT} could not be written"
  unlisted:
    StrCpy $KmdfResult "Setup could not start the upgrade of the own KMDF: $0"
    Goto done
  unread:
    StrCpy $KmdfResult "${KMDF98_UNREAD}"
  done:
FunctionEnd
!macroend

!macro Kmdf98UndefVariant
  !undef KMDFV
  !undef KMDFV_SYSTEM
  !undef KMDFV_BUILD
  !undef KMDFV_FOLDER
  !undef KMDFV_LOADER
  !undef KMDFV_LIBRARY
  !undef KMDFV_LDR_SIZE
  !undef KMDFV_LDR_SHA
  !undef KMDFV_LIB_SIZE
  !undef KMDFV_LIB_SHA
!macroend
!endif

!ifdef KMDF_OWN_98
  !define KMDFV 98
  !define KMDFV_SYSTEM "Windows 98"
  !define KMDFV_BUILD "${KMDF98_BUILD}"
  !define KMDFV_FOLDER "$INSTDIR\KMDF\${KMDF98_BUILD}"
  !define KMDFV_LOADER "${KMDF98_LOADER}"
  !define KMDFV_LIBRARY "${KMDF98_LIBRARY}"
  !define KMDFV_LDR_SIZE ${KMDF98_LDR_SIZE}
  !define KMDFV_LDR_SHA ${KMDF98_LDR_SHA}
  !define KMDFV_LIB_SIZE ${KMDF98_LIB_SIZE}
  !define KMDFV_LIB_SHA ${KMDF98_LIB_SHA}
  !insertmacro Kmdf98InstallFunctions
  !insertmacro Kmdf98UndefVariant
!endif
!ifdef KMDF_OWN_95
  !define KMDFV 95
  !define KMDFV_SYSTEM "Windows 95"
  !define KMDFV_BUILD "${KMDF95_BUILD}"
  !define KMDFV_FOLDER "$INSTDIR\KMDF\${KMDF95_BUILD}"
  !define KMDFV_LOADER "${KMDF95_LOADER}"
  !define KMDFV_LIBRARY "${KMDF95_LIBRARY}"
  !define KMDFV_LDR_SIZE ${KMDF95_LDR_SIZE}
  !define KMDFV_LDR_SHA ${KMDF95_LDR_SHA}
  !define KMDFV_LIB_SIZE ${KMDF95_LIB_SIZE}
  !define KMDFV_LIB_SHA ${KMDF95_LIB_SHA}
  !insertmacro Kmdf98InstallFunctions
  !insertmacro Kmdf98UndefVariant
!endif

!macro Kmdf98RegFunctions prefix
!ifdef KMDF98_TEST_STOP
; The host test's stand-in for Delete /REBOOTOK on Windows 9x: the line goes
; to the end of [rename], before a section that follows it.
Function ${prefix}Kmdf98TestQueue
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  StrCpy $4 0
  StrCpy $6 0
  ClearErrors
  IfFileExists "${KMDF98_WININIT}" 0 made
    FileOpen $2 "${KMDF98_WININIT}" r
    IfErrors test_queued
  FileOpen $3 "${KMDF98_WININIT}.NEW" w
  line:
    ClearErrors
    FileRead $2 $5
    IfErrors copied
    StrCpy $0 $5 1
    ${If} $0 == "["
      ${If} $4 == 1
        FileWrite $3 "NUL=$1$\r$\n"
        StrCpy $6 1
      ${EndIf}
      StrCpy $4 0
      StrCpy $0 $5 8
      ${If} $0 == "[rename]"
      ${AndIf} $6 == 0
        StrCpy $4 1
      ${EndIf}
    ${EndIf}
    FileWrite $3 $5
    Goto line
  copied:
    FileClose $2
    Goto ending
  made:
    FileOpen $3 "${KMDF98_WININIT}.NEW" w
  ending:
  ${If} $6 == 0
    ${If} $4 == 0
      FileWrite $3 "[rename]$\r$\n"
    ${EndIf}
    FileWrite $3 "NUL=$1$\r$\n"
  ${EndIf}
  FileClose $3
  Delete "${KMDF98_WININIT}"
  Rename "${KMDF98_WININIT}.NEW" "${KMDF98_WININIT}"
  test_queued:
  ClearErrors
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!endif

; Push an image's path: given to the deletion Windows carries out at its
; next start, never deleted now (record 0123, section 9.2: the running
; WINWDM.386 may still open it by name). Held open, the file cannot be
; deleted now, so NSIS's Delete /REBOOTOK writes it to WININIT.INI's
; [rename] section (NUL=<short path>). NSIS does not report a failed write,
; so WININIT.INI is read again: $0 is 1 when it deletes the file (or there is
; no file), 0 when it does not, which is logged; the next run gives it again.
; A file it only moves, or puts another in place of, is given after that line.
; The host test writes the line to its own WININIT.INI instead.
Function ${prefix}Kmdf98QueueFile
  Exch $1
  Push $2
  Push $1
  Call ${prefix}Kmdf98Queued
  StrCmp $0 1 out
  IfFileExists "$1" given
    ; Gone, unless a move may put a file there at the next start.
    StrCmp $0 0 0 +3
      StrCpy $0 1
      Goto out
    StrCpy $0 0
    Goto out
  given:
!ifdef KMDF98_TEST_STOP
  ; The test's faults: the file cannot be held open (/STOP=47), the write
  ; is lost (/STOP=46).
  StrCmp $Kmdf98Stop 47 unheld
  StrCmp $Kmdf98Stop 46 confirm
  Push $1
  Call ${prefix}Kmdf98TestQueue
!else
  ; Without the handle, Delete would delete the image now: it is not given.
  ClearErrors
  FileOpen $2 "$1" r
  IfErrors unheld
  Delete /REBOOTOK "$1"
  FileClose $2
!endif
  Goto confirm
  unheld:
    Push "KMDF: Setup could not hold $1 open, so it did not give it to the deletion at the next start of Windows; the next run of Setup tries again."
    Call ${prefix}AppendSetupLog
    StrCpy $0 0
    Goto out
  confirm:
  Push $1
  Call ${prefix}Kmdf98Queued
  StrCmp $0 1 out
  Push "KMDF: WININIT.INI does not name $1 for deletion at the next start of Windows; the next run of Setup gives it again."
  Call ${prefix}AppendSetupLog
  StrCpy $0 0
  out:
  Pop $2
  Pop $1
FunctionEnd

; Push a path, compared as written (long) and as its short name, without
; regard to case: $0 is 1 when the last line of WININIT.INI's [rename] section
; that names it is its deletion (NUL=), 2 when that is a move of it or of
; another file into its place, 0 when none names it or there is no
; WININIT.INI, and -1 when the file is there but cannot be read, which callers
; take as named. Windows carries the lines out in their order at its start and
; renames the file WININIT.BAK.
Function ${prefix}Kmdf98Queued
  Exch $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  Push $8
  StrCpy $0 0
  ; Its short form, also for a file that is gone: the nearest folder of the
  ; path that is there, by its short name, with the rest as written (the
  ; names below the kit folder are 8.3 already).
  StrCpy $2 ""
  StrCpy $4 $1
  StrCpy $5 ""
  queued_short:
    IfFileExists "$4" 0 queued_up
      GetFullPathName /SHORT $2 "$4"
      StrCmp $2 "" queued_short_done
      StrCpy $2 "$2$5"
      Goto queued_short_done
    queued_up:
    StrLen $6 $4
    queued_back:
      IntOp $6 $6 - 1
      IntCmp $6 0 queued_short_done queued_short_done
      StrCpy $3 $4 1 $6
      StrCmp $3 "\" 0 queued_back
    StrCpy $3 $4 "" $6
    StrCpy $5 "$3$5"
    StrCpy $4 $4 $6
    Goto queued_short
  queued_short_done:
  Push "${KMDF98_WININIT}"
  Call ${prefix}WininitCopy
  Pop $3
  StrCmp $3 "none" queued_out
  StrCpy $0 -1
  StrCmp $3 "" queued_out
  ClearErrors
  FileOpen $3 $3 r
  IfErrors queued_out
  ; Its size tells the end of the file from a read that failed.
  ; (FileSeek answers -1 when it fails; it sets no error flag.)
  FileSeek $3 0 END $7
  StrCmp $7 -1 queued_bad
  FileSeek $3 0 SET $8
  StrCmp $8 0 0 queued_bad
  StrCpy $0 0
  StrCpy $4 0
  queued_line:
    ClearErrors
!ifdef KMDF98_TEST_STOP
    ; The test's fault (/STOP=48): a read that fails after the open.
    StrCmp $Kmdf98Stop 48 0 +3
      SetErrors
      Goto +2
!endif
    FileRead $3 $5
    IfErrors 0 queued_read
      FileSeek $3 0 CUR $8
      StrCmp $8 -1 queued_bad
      StrCmp $8 $7 queued_close queued_bad
    queued_read:
    queued_trim:
      StrCpy $6 $5 1 -1
      StrCmp $6 "$\r" +3
      StrCmp $6 "$\n" +2
      StrCmp $6 " " 0 queued_trimmed
      StrCpy $5 $5 -1
      Goto queued_trim
    queued_trimmed:
    StrCpy $6 $5 1
    StrCmp $6 "[" 0 queued_entry
      StrCpy $4 0
      StrCmp $5 "[rename]" 0 queued_line
      StrCpy $4 1
      Goto queued_line
    queued_entry:
    StrCmp $4 1 0 queued_line
    ; <to>=<from>: NUL=<path> deletes the file, <other>=<path> moves it away
    ; and <path>=<other> puts another in its place; none is the pair Setup
    ; laid any more. The last line that names it tells how it ends.
    StrLen $8 $1
    IntOp $8 $8 + 1
    StrCpy $6 $5 "" -$8
    StrCmp $6 "=$1" queued_hit
    StrCpy $6 $5 $8
    StrCmp $6 "$1=" queued_hit
    StrCmp $2 "" queued_line
    StrLen $8 $2
    IntOp $8 $8 + 1
    StrCpy $6 $5 "" -$8
    StrCmp $6 "=$2" queued_hit
    StrCpy $6 $5 $8
    StrCmp $6 "$2=" queued_hit queued_line
  queued_hit:
    StrCpy $0 2
    StrCpy $6 $5 4
    StrCmp $6 "NUL=" 0 queued_line
    StrCpy $0 1
    Goto queued_line
  queued_bad:
    StrCpy $0 -1
  queued_close:
  FileClose $3
  queued_out:
  Pop $8
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Push a key, then a value name: $0 is 1 when the value is not there (or the
; key is not), 0 when it is or cannot be read.
Function ${prefix}Kmdf98ValueGone
  Exch $1
  Exch
  Exch $2
  Push $3
  StrCpy $0 0
  System::Call 'advapi32::RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, t r2, i 0, i 0x20019, *i .r2) i .r3'
  ${If} $3 == 2
    StrCpy $0 1
  ${ElseIf} $3 == 0
    System::Call 'advapi32::RegQueryValueExA(i r2, t r1, i 0, p 0, p 0, p 0) i .r3'
    System::Call 'advapi32::RegCloseKey(i r2)'
    StrCmp $3 2 0 +2
      StrCpy $0 1
  ${EndIf}
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Push a folder: $0 = its subkey of KMDF98_LEFT, the folder with / for each
; \, which a key name cannot hold.
Function ${prefix}Kmdf98LeftKeyOf
  Exch $1
  Push $2
  Push $3
  StrCpy $0 ""
  StrCpy $3 0
  left_next:
    StrCpy $2 $1 1 $3
    StrCmp $2 "" left_done
    StrCmp $2 "\" 0 +2
      StrCpy $2 "/"
    StrCpy $0 "$0$2"
    IntOp $3 $3 + 1
    Goto left_next
  left_done:
  StrCpy $0 "${KMDF98_LEFT}\$0"
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; $0 = the subkey for the folder Setup installs to, by its short path: one
; spelling for a folder and its 8.3 alias, which Windows 95 can tell too
; (it has no GetLongPathName).
Function ${prefix}Kmdf98LeftKey
  Push $1
  GetFullPathName /SHORT $1 $INSTDIR
  StrCmp $1 "" 0 +2
    StrCpy $1 $INSTDIR
  Push $1
  Call ${prefix}Kmdf98LeftKeyOf
  Pop $1
FunctionEnd

; Push the list of builds taken out of use: written, or deleted when it is
; empty. $0 is "" or the reason it does not read back.
Function ${prefix}Kmdf98WriteRetired
  Exch $1
  Push $2
!ifdef KMDF98_TEST_STOP
  ; The test's fault (/STOP=45): the list write is lost.
  StrCmp $Kmdf98Stop 45 written
!endif
  ${If} $1 == ""
    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Retired"
  ${Else}
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Retired" $1
  ${EndIf}
  written:
  ; An empty list is a value read as gone, not one that cannot be read.
  ${If} $1 == ""
    Push "${KMDF98_KIT}"
    Push "Kmdf98Retired"
    Call ${prefix}Kmdf98ValueGone
    StrCmp $0 1 0 unwritten
  ${Else}
    ReadRegStr $2 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Retired"
    StrCmp $2 $1 0 unwritten
  ${EndIf}
  ClearErrors
  StrCpy $0 ""
  Goto out
  unwritten:
    StrCpy $0 "the list of retired KMDF builds in ${KMDF98_KIT} could not be written"
  out:
  Pop $2
  Pop $1
FunctionEnd

; $0 = 1 when the registry key exists.
Function ${prefix}Kmdf98KeyExists
  ; 1 there, 0 absent (ERROR_FILE_NOT_FOUND), -1 for any other answer: a
  ; key Setup cannot read counts as there, never as absent.
  Exch $1
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t "$1", i 0, i 0x20019, *p .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegCloseKey(p r1)'
    StrCpy $0 1
  ${ElseIf} $0 == 2
    StrCpy $0 0
  ${Else}
    StrCpy $0 -1
  ${EndIf}
  Pop $1
FunctionEnd

; The retired builds are a comma-separated list (build names hold no comma).
; Push list, push item: $0 is 1 when the list holds the item.
Function ${prefix}Kmdf98ListHas
  Exch $2
  Exch
  Exch $1
  Push $3
  Push $4
  Push $5
  StrCpy $0 0
  StrCmp $2 "" has_done
  StrCpy $1 ",$1,"
  StrCpy $2 ",$2,"
  StrLen $3 $2
  StrCpy $4 0
  has_next:
    StrCpy $5 $1 $3 $4
    StrCmp $5 "" has_done
    StrCmp $5 $2 0 +3
      StrCpy $0 1
      Goto has_done
    IntOp $4 $4 + 1
    Goto has_next
  has_done:
  Pop $5
  Pop $4
  Pop $3
  Pop $1
  Pop $2
FunctionEnd

; Push list, push item: $0 is the list without the item.
Function ${prefix}Kmdf98ListDrop
  Exch $2
  Exch
  Exch $1
  Push $3
  Push $4
  Push $5
  StrCpy $0 ""
  StrCpy $3 ""
  StrCpy $4 0
  drop_next:
    StrCpy $5 $1 1 $4
    StrCmp $5 "" drop_token
    StrCmp $5 "," drop_token
    StrCpy $3 "$3$5"
    IntOp $4 $4 + 1
    Goto drop_next
  drop_token:
    ${If} $3 != ""
    ${AndIf} $3 != $2
      ${If} $0 == ""
        StrCpy $0 $3
      ${Else}
        StrCpy $0 "$0,$3"
      ${EndIf}
    ${EndIf}
    StrCpy $3 ""
    StrCmp $5 "" drop_done
    IntOp $4 $4 + 1
    Goto drop_next
  drop_done:
  Pop $5
  Pop $4
  Pop $3
  Pop $1
  Pop $2
FunctionEnd

; Push list, push item: $0 is the list with the item, once.
Function ${prefix}Kmdf98ListAdd
  Exch $2
  Exch
  Exch $1
  Push $1
  Push $2
  Call ${prefix}Kmdf98ListHas
  ${If} $0 == 1
  ${OrIf} $2 == ""
    StrCpy $0 $1
  ${ElseIf} $1 == ""
    StrCpy $0 $2
  ${Else}
    StrCpy $0 "$1,$2"
  ${EndIf}
  Pop $1
  Pop $2
FunctionEnd

; Push list: $0 is its first item, "" when it is empty.
Function ${prefix}Kmdf98ListFirst
  Exch $1
  Push $2
  Push $3
  StrCpy $0 ""
  StrCpy $2 0
  first_next:
    StrCpy $3 $1 1 $2
    StrCmp $3 "" first_done
    StrCmp $3 "," first_done
    StrCpy $0 "$0$3"
    IntOp $2 $2 + 1
    Goto first_next
  first_done:
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Push the build just added; $0 is the list from Kmdf98ListAdd: "" when it
; names the build whole, else the reason (NSIS cuts a string at its limit).
Function ${prefix}Kmdf98ListHolds
  Exch $1
  Push $0
  Push $1
  Call ${prefix}Kmdf98ListHas
  ${If} $0 == 1
    StrCpy $0 ""
  ${Else}
    StrCpy $0 "The list of retired KMDF builds in ${KMDF98_KIT} is full. Restart Windows, then run Setup again."
  ${EndIf}
  Pop $1
FunctionEnd

; Push key; $0 is 0 when RegFlushKey on that HKLM key succeeded.
Function ${prefix}Kmdf98FlushKey
  Exch $1
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t "$1", i 0, i 3, *p .r1) i .r0'
  ${If} $0 == 0
    StrCpy $0 5
    System::Call 'advapi32::RegFlushKey(p r1) i .r0'
    System::Call 'advapi32::RegCloseKey(p r1)'
  ${EndIf}
  Pop $1
FunctionEnd
!macroend

; Record 0146, section 5, and record 0123, section 9.2: every build the
; record names (the installed one, an upgrade's next one, a retired one).
; The selection goes first and is flushed before any image is deleted, so
; no persisted Route names a deleted build; an earlier kit's Route =
; microsoft goes with it. A key or file that stays
; keeps the record. $KmdfResult is "" when nothing of the record is left,
; else the reason; the record is kept for a retry.
!macro Kmdf98RemoveFunction prefix
!insertmacro Kmdf98RegFunctions "${prefix}"

; Push a build to take out of use (record 0123, section 9.2): it joins the
; list of retired builds first, so it stays the record's; its metadata key
; goes, which must be gone; its images are given to the next start's
; deletion and never deleted now; Setup's staging names (.N16, .O15), which
; WINWDM.386 never opens, go now. $0 is "" or the reason the record stays.
; A full list is swept once first: builds whose images Windows has deleted
; since leave room.
Function ${prefix}Kmdf98DropBuild
  Exch $1
  Push $2
  Push $3
  StrCpy $3 0
  add:
  !insertmacro Kmdf98Get "${prefix}" drop_get_retired $2 "${KMDF98_KIT}" "Kmdf98Retired" unread
  Push $2
  Push $1
  Call ${prefix}Kmdf98ListAdd
  StrCpy $2 $0
  Push $1
  Call ${prefix}Kmdf98ListHolds
  StrCmp $0 "" listed
  StrCmp $3 0 0 out
  StrCpy $3 1
  Call ${prefix}Kmdf98Sweep
  StrCmp $0 "" add out
  listed:
  Push $2
  Call ${prefix}Kmdf98WriteRetired
  StrCmp $0 "" 0 out
  DeleteRegKey ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\$1"
  Push "${KMDF98_CONTROL}\Builds\$1"
  Call ${prefix}Kmdf98KeyExists
  ${If} $0 != 0
    StrCpy $0 "Setup could not delete or read the KMDF build key ${KMDF98_CONTROL}\Builds\$1."
    Goto out
  ${EndIf}
  StrCpy $2 "$INSTDIR\KMDF\$1"
  Delete "$2\WDFLDR.N16"
  Delete "$2\WDFLDR.O15"
  Delete "$2\WDF01000.N16"
  Delete "$2\WDF01000.O15"
  Push "$2\WDFLDR.SYS"
  Call ${prefix}Kmdf98QueueFile
  StrCpy $3 $0
  Push "$2\WDF01000.SYS"
  Call ${prefix}Kmdf98QueueFile
  ${If} "$3$0" == "11"
    Push "KMDF: build $1 taken out of use; its files go when Windows next starts."
  ${Else}
    Push "KMDF: build $1 taken out of use; the next run of Setup deals with its files."
  ${EndIf}
  Call ${prefix}AppendSetupLog
  StrCpy $0 ""
  Goto out
  unread:
    StrCpy $0 "${KMDF98_UNREAD}"
  out:
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; Every run, each build on the list of retired builds (record 0123, section
; 9.2): the selected or installed one leaves the list; the one this run
; installs ($Kmdf98Incoming) stays as it is; one whose images are gone
; (Windows deleted them at its start) loses its key, folder and entry; one
; whose images are there is given to the next start's deletion again where
; WININIT.INI does not name them. $0 is "" or the reason.
Function ${prefix}Kmdf98Sweep
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  !insertmacro Kmdf98Get "${prefix}" sweep_get_build $1 "${KMDF98_KIT}" "Kmdf98Build" sweep_unread
  !insertmacro Kmdf98Get "${prefix}" sweep_get_retired $3 "${KMDF98_KIT}" "Kmdf98Retired" sweep_unread
  !insertmacro Kmdf98Get "${prefix}" sweep_get_activebuild $5 "${KMDF98_CONTROL}" "ActiveBuild" sweep_unread
  StrCmp $Kmdf98Removing 1 0 +2
    StrCpy $1 ""
  StrCpy $4 $3
  sweep_next:
    Push $4
    Call ${prefix}Kmdf98ListFirst
    StrCmp $0 "" sweep_done
    StrCpy $6 $0
    Push $4
    Push $6
    Call ${prefix}Kmdf98ListDrop
    StrCpy $4 $0
    StrCmp $6 $1 sweep_entry
    ; ActiveBuild counts beside an installed build only (a removal took the
    ; record's selection, or kept one that is not Setup's).
    StrCmp $1 "" +2
    StrCmp $6 $5 sweep_entry
    StrCmp $6 $Kmdf98Incoming sweep_next
    StrCpy $2 "$INSTDIR\KMDF\$6"
    IfFileExists "$2\WDFLDR.SYS" sweep_there
    IfFileExists "$2\WDF01000.SYS" sweep_there
    ; A move that may put an image back at the next start keeps the entry.
    Push "$2\WDFLDR.SYS"
    Call ${prefix}Kmdf98Queued
    StrCmp $0 2 sweep_next
    StrCmp $0 -1 sweep_next
    Push "$2\WDF01000.SYS"
    Call ${prefix}Kmdf98Queued
    StrCmp $0 2 sweep_next
    StrCmp $0 -1 sweep_next
    ; Deleted at a start of Windows since: the rest goes now.
    DeleteRegKey ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\$6"
    Push "${KMDF98_CONTROL}\Builds\$6"
    Call ${prefix}Kmdf98KeyExists
    ${If} $0 != 0
      StrCpy $0 "Setup could not delete or read the KMDF build key ${KMDF98_CONTROL}\Builds\$6."
      Goto sweep_out
    ${EndIf}
    Delete "$2\WDFLDR.N16"
    Delete "$2\WDFLDR.O15"
    Delete "$2\WDF01000.N16"
    Delete "$2\WDF01000.O15"
    ; A staging file that stays (in use) keeps the entry, so that the build
    ; stays the record's; the next run tries again.
    IfFileExists "$2\WDFLDR.N16" sweep_next
    IfFileExists "$2\WDFLDR.O15" sweep_next
    IfFileExists "$2\WDF01000.N16" sweep_next
    IfFileExists "$2\WDF01000.O15" sweep_next
    RMDir "$2"
    RMDir "$INSTDIR\KMDF"
    Goto sweep_entry
    sweep_there:
      StrCmp $Kmdf98Defer 1 sweep_next
      Push "$2\WDFLDR.SYS"
      Call ${prefix}Kmdf98QueueFile
      Push "$2\WDF01000.SYS"
      Call ${prefix}Kmdf98QueueFile
      Goto sweep_next
    sweep_entry:
      Push $3
      Push $6
      Call ${prefix}Kmdf98ListDrop
      StrCpy $3 $0
      Push $3
      Call ${prefix}Kmdf98WriteRetired
      StrCmp $0 "" sweep_next sweep_out
  sweep_done:
  StrCpy $0 ""
  Goto sweep_out
  sweep_unread:
    StrCpy $0 "${KMDF98_UNREAD}"
  sweep_out:
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; An uninstall's leftover for this folder (its subkey of KMDF98_LEFT) becomes the kit's
; record of builds out of use again (Kmdf98Setup = retired where there is
; no record), so that the sweep finishes it. $KmdfResult is "" or the reason
; it could not be taken over: the leftover then stays for a retry.
Function ${prefix}Kmdf98Adopt
  StrCpy $KmdfResult ""
  Push $1
  Call ${prefix}Kmdf98LeftKey
  StrCpy $1 $0
  Push $1
  Call ${prefix}Kmdf98AdoptKey
  ; The folder as written too, where that is another spelling.
  Push $INSTDIR
  Call ${prefix}Kmdf98LeftKeyOf
  StrCmp $0 $1 +3
    Push $0
    Call ${prefix}Kmdf98AdoptKey
  Pop $1
FunctionEnd

; Push a subkey of KMDF98_LEFT: its list joins the kit's record.
Function ${prefix}Kmdf98AdoptKey
  Exch $3
  Push $1
  Push $2
  ReadRegStr $2 ${KMDF98_HROOT} $3 "Builds"
  ${If} $2 == ""
    ; No list there, or one that cannot be read, which is a failure.
    Push $3
    Push "Builds"
    Call ${prefix}Kmdf98ValueGone
    StrCmp $0 1 adopt_done
    StrCpy $0 "its list could not be read"
    Goto adopt_kept
  ${EndIf}
  adopt_next:
    Push $2
    Call ${prefix}Kmdf98ListFirst
    StrCmp $0 "" adopt_written
    Push $0
    Push $2
    Push $0
    Call ${prefix}Kmdf98ListDrop
    StrCpy $2 $0
    Pop $1
    !insertmacro Kmdf98Get "${prefix}" adopt_get_retired $0 "${KMDF98_KIT}" "Kmdf98Retired" adopt_unwritten
    Push $0
    Push $1
    Call ${prefix}Kmdf98ListAdd
    Push $0
    Push $1
    Call ${prefix}Kmdf98ListHolds
    Pop $1
    StrCmp $0 "" 0 adopt_kept
    Push $1
    Call ${prefix}Kmdf98WriteRetired
    StrCmp $0 "" adopt_next adopt_kept
  adopt_written:
  !insertmacro Kmdf98Get "${prefix}" adopt_get_setup $0 "${KMDF98_KIT}" "Kmdf98Setup" adopt_unwritten
  ${If} $0 == ""
    !insertmacro Kmdf98Put adopt_setup "Kmdf98Setup" "retired" adopt_unwritten
  ${EndIf}
  DeleteRegKey ${KMDF98_HROOT} $3
  Push $3
  Call ${prefix}Kmdf98KeyExists
  StrCmp $0 0 0 adopt_unwritten
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_LEFT}"
  Push "KMDF: the builds an earlier uninstall left are this record's again."
  Call ${prefix}AppendSetupLog
  Goto adopt_done
  adopt_unwritten:
    StrCpy $0 "the record in ${KMDF98_KIT} or $3 could not be read or written"
  adopt_kept:
    StrCpy $KmdfResult "Setup could not take over the KMDF record an earlier uninstall left in $3 ($0). Run Setup or Uninstall again."
    Push "KMDF: $KmdfResult"
    Call ${prefix}AppendSetupLog
  adopt_done:
  Pop $2
  Pop $1
  Pop $3
FunctionEnd

; $0 is 1 on Windows 95, 98 and Me, else 0.
Function ${prefix}Kmdf98Is9x
  StrCpy $0 $LevelSystem 5
  StrCmp $0 "WIN95" is_9x
  StrCmp $0 "WIN98" is_9x
  StrCmp $0 "WINME" is_9x
  StrCpy $0 0
  Return
  is_9x:
  StrCpy $0 1
FunctionEnd

; $Kmdf98Record is Kmdf98Setup, the record's mark; $KmdfResult is "", or the
; reason it is there and cannot be read (never taken for no record). No
; other system than Windows 95, 98 and Me has such a record.
Function ${prefix}Kmdf98ReadRecord
  StrCpy $KmdfResult ""
  StrCpy $Kmdf98Record ""
  Call ${prefix}Kmdf98Is9x
  StrCmp $0 1 +2
    Return
  !insertmacro Kmdf98Get "${prefix}" record_get_setup $Kmdf98Record "${KMDF98_KIT}" "Kmdf98Setup" record_unread
  Return
  record_unread:
  StrCpy $Kmdf98Record ""
  StrCpy $KmdfResult "${KMDF98_UNREAD}"
FunctionEnd

; After the removal, before a full uninstall deletes the kit's key: while
; the record still lists builds (images waiting for the next start's
; deletion, or a queue write that could not be confirmed), the list goes to
; this folder's subkey of KMDF98_LEFT, read back. If it does not read back,
; $KmdfResult is the reason: the uninstaller keeps the kit, its key and
; record with it, and a later Setup or Uninstall finishes.
Function ${prefix}Kmdf98KeepLeftover
  Push $1
  Push $2
  Push $3
  !insertmacro Kmdf98Get "${prefix}" keep_get_setup $1 "${KMDF98_KIT}" "Kmdf98Setup" left_unread
  !insertmacro Kmdf98Get "${prefix}" keep_get_retired $2 "${KMDF98_KIT}" "Kmdf98Retired" left_unread
  ${If} $1 == "retired"
  ${AndIf} $2 != ""
    Call ${prefix}Kmdf98LeftKey
    StrCpy $3 $0
!ifdef KMDF98_TEST_STOP
    ; The test's fault (/STOP=49): the handoff is lost.
    StrCmp $Kmdf98Stop 49 left_check
!endif
    WriteRegStr ${KMDF98_HROOT} $3 "Builds" $2
    left_check:
    ClearErrors
    ReadRegStr $1 ${KMDF98_HROOT} $3 "Builds"
    ${If} $1 != $2
      StrCpy $KmdfResult "Setup could not keep the KMDF record of build $2 in $3. The kit was retained; run Uninstall again."
      Push "KMDF: $KmdfResult"
    ${Else}
      Push "KMDF: build $2 stays recorded in $3 until its files are gone; the next Setup in $INSTDIR finishes it."
    ${EndIf}
    Call ${prefix}AppendSetupLog
  ${EndIf}
  Goto left_out
  left_unread:
    StrCpy $KmdfResult "${KMDF98_UNREAD}"
    Push "KMDF: $KmdfResult"
    Call ${prefix}AppendSetupLog
  left_out:
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

Function ${prefix}Kmdf98Remove
  StrCpy $Kmdf98Incoming ""
  Call ${prefix}Kmdf98Adopt
  StrCmp $KmdfResult "" +2
    Return
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  !insertmacro Kmdf98Get "${prefix}" remove_get_build $3 "${KMDF98_KIT}" "Kmdf98Build" unread
  !insertmacro Kmdf98Get "${prefix}" remove_get_next $4 "${KMDF98_KIT}" "Kmdf98Next" unread
  !insertmacro Kmdf98Get "${prefix}" remove_get_retired $5 "${KMDF98_KIT}" "Kmdf98Retired" unread
  ; The replaced build, not yet retired, is one of the record's too.
  !insertmacro Kmdf98Get "${prefix}" remove_get_replaced $7 "${KMDF98_KIT}" "Kmdf98Replaced" unread
  StrCmp "$3$4$5$7" "" record
  ; A selection that cannot be read decides nothing: before the record says
  ; anything.
  !insertmacro Kmdf98Get "${prefix}" remove_see_activebuild $0 "${KMDF98_CONTROL}" "ActiveBuild" unread
  !insertmacro Kmdf98Get "${prefix}" remove_see_route $0 "${KMDF98_CONTROL}" "Route" unread
  ; The record says so before anything goes: a removal cut from here on is
  ; finished by the next run, not taken for an installed framework. (A record
  ; that is a removal's already selects nothing and stays so.)
  !insertmacro Kmdf98Get "${prefix}" remove_get_setup $6 "${KMDF98_KIT}" "Kmdf98Setup" unread
  ${If} $6 != "retired"
    !insertmacro Kmdf98Put remove_mark "Kmdf98Setup" "removing" record_unwritten
  ${EndIf}
  ; The ownership bits: none only where the value is not there.
  ClearErrors
  !insertmacro Kmdf98Faulted remove_created unread
  ReadRegDWORD $2 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created"
  ${If} ${Errors}
    Push "${KMDF98_KIT}"
    Push "Kmdf98Created"
    Call ${prefix}Kmdf98ValueGone
    StrCmp $0 1 0 unread
    StrCpy $2 0
  ${EndIf}
  !insertmacro Kmdf98Get "${prefix}" remove_get_activebuild $1 "${KMDF98_CONTROL}" "ActiveBuild" unread
  !insertmacro Kmdf98Get "${prefix}" remove_get_route $0 "${KMDF98_CONTROL}" "Route" unread
  ; Route = own with no ActiveBuild is never written by Setup; it selects
  ; nothing usable, so it goes with the record too.
  ${If} $1 == ""
  ${AndIf} $0 == "own"
    ClearErrors
    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
    IfErrors selection_kept
  ${EndIf}
  ; The selection is the record's when it names one of the record's builds.
  StrCmp $1 "" selection_done
  StrCmp $1 $3 selection_ours
  StrCmp $1 $4 selection_ours
  StrCmp $1 $7 selection_ours
  Push $5
  Push $1
  Call ${prefix}Kmdf98ListHas
  StrCpy $6 $0
  !insertmacro Kmdf98Get "${prefix}" remove_get_route2 $0 "${KMDF98_CONTROL}" "Route" unread
  StrCmp $6 1 selection_ours selection_done
  selection_ours:
    ; (microsoft beside it: an installation stopped before it wrote Route, or
    ; put back; it stays until the pair is settled, setup_kmdf_legacy.nsh)
    StrCmp $0 "microsoft" 0 +3
      StrCpy $0 ""
      Goto route_done
    StrCmp $0 "own" 0 route_done
      ClearErrors
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
      IfErrors selection_kept
      StrCpy $0 ""
    route_done:
    ; An install stopped between ActiveBuild and Route leaves no Route.
    ${If} $0 == ""
      ClearErrors
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild"
      IfErrors selection_kept
    ${EndIf}
  selection_done:
  ; The selection reaches the disk before any build it named goes.
  Push "${KMDF98_CONTROL}"
  Call ${prefix}Kmdf98KeyExists
  StrCmp $0 -1 selection_kept
  ${If} $0 == 1
    Push "${KMDF98_CONTROL}"
    Call ${prefix}Kmdf98FlushKey
    StrCmp $0 0 0 selection_kept
  ${EndIf}
  StrCpy $Kmdf98Removing 1
  StrCmp $3 "" next_build
    Push $3
    Call ${prefix}Kmdf98DropBuild
    StrCmp $0 "" 0 kept_reason
  next_build:
  StrCmp $4 "" replaced_build
    Push $4
    Call ${prefix}Kmdf98DropBuild
    StrCmp $0 "" 0 kept_reason
  replaced_build:
  StrCmp $7 "" retired_builds
    Push $7
    Call ${prefix}Kmdf98DropBuild
    StrCmp $0 "" 0 kept_reason
  retired_builds:
    ; Every listed build, as the list is now (a sweep may have shortened it).
    !insertmacro Kmdf98Get "${prefix}" remove_get_retired2 $5 "${KMDF98_KIT}" "Kmdf98Retired" unread
  next_listed:
    Push $5
    Call ${prefix}Kmdf98ListFirst
    StrCmp $0 "" builds_done
    Push $0
    Push $5
    Push $0
    Call ${prefix}Kmdf98ListDrop
    StrCpy $5 $0
    Call ${prefix}Kmdf98DropBuild
    StrCmp $0 "" next_listed kept_reason
  builds_done:
  IntOp $1 $2 & ${KMDF98_MADE_LIBRARY}
  ${If} $1 != 0
    ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
    StrCmp $0 "WkWdf01000" 0 +2
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
    ; Gone, or another's readable value; anything else keeps the bit.
    ReadRegStr $6 ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
    ${If} $6 == ""
      Push "${KMDF98_VERSIONS}\1"
      Push "Service"
      Call ${prefix}Kmdf98ValueGone
    ${ElseIf} $6 == "WkWdf01000"
      StrCpy $0 0
    ${Else}
      StrCpy $0 1
    ${EndIf}
    ${If} $0 != 1
      StrCpy $0 "Setup could not delete or read the KMDF library registration in ${KMDF98_VERSIONS}\1."
      Goto kept_reason
    ${EndIf}
  ${EndIf}
  IntOp $1 $2 & ${KMDF98_MADE_SERVICE}
  ${If} $1 != 0
    DeleteRegKey ${KMDF98_HROOT} "${KMDF98_SERVICE}"
    Push "${KMDF98_SERVICE}"
    Call ${prefix}Kmdf98KeyExists
    ${If} $0 != 0
      StrCpy $0 "Setup could not delete or read the KMDF service key ${KMDF98_SERVICE}."
      Goto kept_reason
    ${EndIf}
  ${EndIf}
  ; The record names its builds on the list only now; the sweep takes those
  ; whose images are gone (none was ever laid).
  !insertmacro Kmdf98Drop "${prefix}" remove_build "Kmdf98Build" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" remove_next "Kmdf98Next" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" remove_replaced "Kmdf98Replaced" record_unwritten
  Call ${prefix}Kmdf98Sweep
  StrCmp $0 "" 0 kept_reason
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_VERSIONS}"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}\Kmdf\KmdfLibrary"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}\Kmdf"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}"
  record:
  ; Removed for the user now. While images wait for the next start's
  ; deletion, the record keeps only its list (Kmdf98Setup = retired), so
  ; that a later run takes their keys and folders once they are gone.
  !insertmacro Kmdf98Get "${prefix}" remove_get_retired3 $1 "${KMDF98_KIT}" "Kmdf98Retired" unread
  ${If} $1 != ""
    !insertmacro Kmdf98Put remove_retired "Kmdf98Setup" "retired" record_unwritten
    !insertmacro Kmdf98Drop "${prefix}" retired_prior "Kmdf98PriorRoute" record_unwritten
    !insertmacro Kmdf98Drop "${prefix}" retired_created "Kmdf98Created" record_unwritten
    !insertmacro Kmdf98Drop "${prefix}" retired_restart "Kmdf98Restart" record_unwritten
    !insertmacro Kmdf98Drop "${prefix}" retired_missing "KmdfRegistrationMissing" record_unwritten
    Push "KMDF: the own KMDF was removed; the files of build $1 go when Windows next starts, or at a later run of Setup where that could not be asked for."
    Call ${prefix}AppendSetupLog
    Goto done
  ${EndIf}
  ; Kmdf98Setup, which marks the record, goes last; any value that stays
  ; keeps the rest for a retry and is an error.
  !insertmacro Kmdf98Drop "${prefix}" final_prior "Kmdf98PriorRoute" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_created "Kmdf98Created" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_next "Kmdf98Next" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_retired "Kmdf98Retired" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_replaced "Kmdf98Replaced" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_build "Kmdf98Build" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_restart "Kmdf98Restart" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_missing "KmdfRegistrationMissing" record_unwritten
  !insertmacro Kmdf98Drop "${prefix}" final_setup "Kmdf98Setup" record_unwritten
  Goto done
  record_unwritten:
    StrCpy $KmdfResult "Setup could not write the KMDF record in ${KMDF98_KIT}. The files and their record were kept."
    Goto kept
  unread:
    StrCpy $0 "${KMDF98_UNREAD}"
  kept_reason:
    StrCpy $KmdfResult "$0"
    Goto kept
  selection_kept:
    StrCpy $KmdfResult "Setup could not remove the KMDF selection. The files and their record were kept."
  kept:
    Push "KMDF: $KmdfResult"
    Call ${prefix}AppendSetupLog
  done:
  StrCpy $Kmdf98Removing 0
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro Kmdf98RemoveFunction ""
!insertmacro Kmdf98RemoveFunction "un."

; The restart a commit owes (Kmdf98Restart), also one of a run that was cut:
; the value goes only when Setup has asked for the restart (Kmdf98RestartAsked).
Function Kmdf98AskRestart
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Restart"
  StrCmp $0 "" asked
    SetRebootFlag true
  asked:
  ClearErrors
FunctionEnd

; The sweep of a run that keeps the framework and installs none: the build a
; cut run was going to (Kmdf98Next) is left as it is. $0 is "" or the reason.
Function Kmdf98SweepKept
  !insertmacro Kmdf98Get "" kept_get_next $Kmdf98Incoming "${KMDF98_KIT}" "Kmdf98Next" unread
  Call Kmdf98Sweep
  StrCpy $Kmdf98Incoming ""
  Return
  unread:
  StrCpy $Kmdf98Incoming ""
  StrCpy $0 "${KMDF98_UNREAD}"
FunctionEnd

; Called when the finish page, which offers the restart, opens, and at the
; end of a successful Setup. A silent one has its log alone to ask with: the
; value stays when the line cannot be written.
Function Kmdf98RestartAsked
  Call Kmdf98Is9x
  StrCmp $0 1 0 asked
  IfRebootFlag 0 asked
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Restart"
  StrCmp $0 "" asked
  ${If} ${Silent}
    ClearErrors
    !insertmacro Kmdf98Faulted restart_log restart_logged
    FileOpen $0 "${KMDF98_LOG}" a
    IfErrors asked
    FileSeek $0 0 END
    FileWrite $0 "KMDF: restart Windows to use the framework Setup selected.$\r$\n"
    FileClose $0
    restart_logged:
    IfErrors asked
  ${EndIf}
    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Restart"
  asked:
  ClearErrors
FunctionEnd
