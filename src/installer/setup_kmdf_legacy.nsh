; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
;
; Microsoft's KMDF pair from an earlier kit on Windows 95, 98 and Me (design
; record 0180, section 3.3). This kit's VxDs no longer serve it. Setup finds
; it, installs the own KMDF route over a legacy route that was in use, and
; retires the pair with the kit's own helper (WKWDFX /SETUP retire9x); the
; uninstaller retires it first.
; Included from desktop.nsi after setup_kmdf98.nsh, whose KMDF98_ names give
; the registry keys, on the levels that carry the own pair of those systems.
;
; The kit's uninstall key holds:
;   KmdfFiles, KmdfPending   WKWDFX's ledger and journal (record 0095)
;   Kmdf98PriorRoute         written before a commit that finds another
;                            selector than own: microsoft, or none; a run
;                            that finds it completes or undoes that commit
;   KmdfLegacyDone           the legacy route was dealt with: no later run
;                            selects the own route for it. 1 by migration; 2
;                            KMDF is not wanted (an opt-out or a removal),
;                            written before either changes anything, so that a
;                            later run finishes a removal cut short and does
;                            not repair the own route it was taking out. Only
;                            the uninstaller removes it.
;
; The host test (qa/setup_kmdf_legacy_test.py) defines KMDF_LEGACY_TEST and
; the KMDF98_ names of the 98 harness to run in HKCU and a scratch folder.

!define KMDF_LEGACY_FOLDER "$INSTDIR\WKWDF"
!define KMDF_LEGACY_UNUSED "Setup found settings for Microsoft's KMDF files, which this kit no longer uses. Setup changed nothing."
!define KMDF_LEGACY_RESTART "Restart Windows to start KMDF drivers on the kit's own KMDF."
!define KMDF_LEGACY_OPTOUT "Microsoft's KMDF files from an earlier kit are not used by this kit. KMDF drivers need the kit's own KMDF: run Setup again and keep KMDF framework ticked."
; retire9x's exit codes (qa/wkwdfx/wkwdfx_core.h).
!define KMDF_LEGACY_OWNERSHIP 5
!define KMDF_LEGACY_RECOVER 11
!define KMDF_LEGACY_RETAINED 14
!define KMDF_LEGACY_UNLISTED 15
; own and WkWdf01000 as KmdfLegacyCodes gives them.
!define KMDF_LEGACY_OWN ".111.119.110"
!define KMDF_LEGACY_SERVICE ".119.107.119.100.102.48.49.48.48.48"

; 1 when the uninstall key holds a ledger or a journal, or one of them
; cannot be read.
Var KmdfLegacyRecords
; $KmdfLegacyActive, $KmdfLegacyPrior, $KmdfLegacyFound and
; $KmdfLegacyUnwanted are declared in setup_kmdf.nsh, which reads them.
; KmdfLegacyDone as last read.
Var KmdfLegacyDone
; 1: this run retires nothing (Kmdf98PriorRoute could not be deleted).
Var KmdfLegacyHold
; 1 when this run's commit replaced a legacy route.
Var KmdfLegacyMigrated
; retire9x's exit code, or "failed" with the reason in the log.
Var KmdfLegacyCode
; What Setup says at the end of its KMDF part.
Var KmdfLegacyText

!ifdef KMDF_LEGACY_TEST
  Var KmdfLegacyStop
  !macro KmdfLegacyPoint n
    ${If} $KmdfLegacyStop == ${n}
      System::Call 'kernel32::ExitProcess(i 9)'
    ${EndIf}
  !macroend
  ; A fault: the step is taken for failed.
  !macro KmdfLegacyFault n failed
    StrCmp $KmdfLegacyStop ${n} ${failed}
  !macroend
  ; A fault: the flush before it answers error 1450 in $0.
  !macro KmdfLegacyFlushFault n
    ${If} $KmdfLegacyStop == ${n}
      StrCpy $0 1450
    ${EndIf}
  !macroend
!else
  !macro KmdfLegacyPoint n
  !macroend
  !macro KmdfLegacyFault n failed
  !macroend
  !macro KmdfLegacyFlushFault n
  !macroend
!endif

; ${into} is a value of ${key} as text: "" absent, "?" there but no REG_SZ
; that ends where the registry says it does (the VxDs and the helper refuse
; such a value; ReadRegStr would not say), "!" not known, the read failed.
!macro KmdfLegacyText prefix into key name
  Push "${key}"
  Push "${name}"
  Call ${prefix}KmdfLegacyReadText
  Pop ${into}
!macroend

; ${into} is a value of ${key} when it is a REG_DWORD, else "" (ReadRegDWORD
; also gives a text that looks like a number, with the error flag).
!macro KmdfLegacyNumber into key name
  ClearErrors
  ReadRegDWORD ${into} ${KMDF98_HROOT} "${key}" "${name}"
  ${If} ${Errors}
    StrCpy ${into} ""
  ${EndIf}
!macroend

!macro KmdfLegacyFunctions prefix
Function ${prefix}KmdfLegacyReadText
  Exch $1
  Exch
  Exch $0
  Push $2
  Push $3
  Push $4
  Push $5
  StrCpy $5 "!"
  StrCpy $3 0
  StrCpy $4 0
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t r0, i 0, i 1, *p .r2) i .r0'
  ${If} $0 == 0
    ; (GMEM_ZEROINIT, and longer than what is asked for)
    System::Alloc 1100
    Pop $0
    ${If} $0 != 0
      System::Call 'advapi32::RegQueryValueExA(p r2, t r1, p 0, *i .r3, p r0, *i 1023 r4) i .r1'
      ${If} $1 == 0
        StrCpy $5 "?"
        ${If} $3 == 1
        ${AndIf} $4 > 1
          System::Call 'kernel32::lstrlenA(p r0) i .r1'
          IntOp $1 $1 + 1
          ${If} $1 == $4
            System::Call '*$0(&t1023 .r5)'
          ${EndIf}
        ${EndIf}
      ${ElseIf} $1 == 2
        StrCpy $5 ""
      ${ElseIf} $1 == 234
        ; longer than any of these values
        StrCpy $5 "?"
      ${EndIf}
      System::Free $0
    ${EndIf}
    System::Call 'advapi32::RegCloseKey(p r2)'
  ${ElseIf} $0 == 2
  ${OrIf} $0 == 3
    StrCpy $5 ""
  ${EndIf}
  StrCpy $1 $5
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $0
  Exch $1
FunctionEnd

; Push key, value: $0 is 0 absent, 1 there, -1 unreadable.
Function ${prefix}KmdfLegacyExists
  Exch $1
  Exch
  Exch $3
  Push $2
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t r3, i 0, i 1, *p .r2) i .r0'
  ${If} $0 == 0
    StrCpy $0 5
    System::Call 'advapi32::RegQueryValueExA(p r2, t r1, p 0, p 0, p 0, p 0) i .r0'
    System::Call 'advapi32::RegCloseKey(p r2)'
  ${EndIf}
  ${If} $0 == 0
    StrCpy $0 1
  ${ElseIf} $0 == 2
  ${OrIf} $0 == 3
    StrCpy $0 0
  ${Else}
    StrCpy $0 -1
  ${EndIf}
  Pop $2
  Pop $3
  Pop $1
FunctionEnd
; The same for a value of the kit's key: push its name.
Function ${prefix}KmdfLegacyValue
  Push "${KMDF98_KIT}"
  Exch
  Call ${prefix}KmdfLegacyExists
FunctionEnd

; $0 is Kmdf98PriorRoute: "" only when it is known to be absent, "unreadable"
; when it is there and cannot be read as text.
Function ${prefix}KmdfLegacyPriorRoute
  !insertmacro KmdfLegacyText "${prefix}" $0 "${KMDF98_KIT}" "Kmdf98PriorRoute"
  StrCmp $0 "" done
  StrCmp $0 "microsoft" done
  StrCmp $0 "none" done
    StrCpy $0 "unreadable"
  done:
FunctionEnd

; $KmdfLegacyRecords, $KmdfLegacyPrior, $KmdfLegacyDone, $KmdfLegacyUnwanted
; and $KmdfLegacyFound.
Function ${prefix}KmdfLegacyDetect
  Push $0
  StrCpy $KmdfLegacyRecords 0
  Push "KmdfFiles"
  Call ${prefix}KmdfLegacyValue
  StrCmp $0 0 +2
    StrCpy $KmdfLegacyRecords 1
  Push "KmdfPending"
  Call ${prefix}KmdfLegacyValue
  StrCmp $0 0 +2
    StrCpy $KmdfLegacyRecords 1
  StrCpy $KmdfLegacyFound $KmdfLegacyRecords
  Call ${prefix}KmdfLegacyPriorRoute
  StrCpy $KmdfLegacyPrior $0
  StrCmp $KmdfLegacyPrior "" +2
    StrCpy $KmdfLegacyFound 1
  !insertmacro KmdfLegacyText "${prefix}" $0 "${KMDF98_CONTROL}" "Route"
  StrCmp $0 "microsoft" 0 +2
    StrCpy $KmdfLegacyFound 1
  !insertmacro KmdfLegacyNumber $KmdfLegacyDone "${KMDF98_KIT}" "KmdfLegacyDone"
  ; Anything but 1 and 2 says nothing.
  ${If} $KmdfLegacyDone != 1
  ${AndIf} $KmdfLegacyDone != 2
    StrCpy $KmdfLegacyDone ""
  ${EndIf}
  StrCpy $KmdfLegacyUnwanted 0
  ${If} $KmdfLegacyDone == 2
    !insertmacro KmdfLegacyText "${prefix}" $0 "${KMDF98_KIT}" "Kmdf98Setup"
    ${If} $0 == "installed"
    ${OrIf} $0 == "pending"
      StrCpy $KmdfLegacyUnwanted 1
    ${EndIf}
  ${EndIf}
  ClearErrors
  Pop $0
FunctionEnd

; Delete the legacy selector, Route = microsoft, that value only, and the
; key if it is then empty. $0 is "" or the reason; a flush that fails after
; the deletion is logged only: the deletion already stands in the registry
; this start of Windows uses and writes at shutdown.
Function ${prefix}KmdfLegacyDropSelector
  Push $1
  !insertmacro KmdfLegacyText "${prefix}" $1 "${KMDF98_CONTROL}" "Route"
  StrCpy $0 ""
  !insertmacro KmdfLegacyFault 59 selector_kept
  StrCmp $1 "!" selector_kept
  StrCmp $1 "microsoft" 0 out
  !insertmacro KmdfLegacyFault 60 selector_kept
  ClearErrors
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
  IfErrors selector_kept
  !insertmacro KmdfLegacyText "${prefix}" $1 "${KMDF98_CONTROL}" "Route"
  StrCmp $1 "" 0 selector_kept
  Push "${KMDF98_CONTROL}"
  Call ${prefix}Kmdf98FlushKey
  !insertmacro KmdfLegacyFlushFault 61
  StrCmp $0 0 +3
    Push "KMDF: Route = microsoft was deleted, but the registry could not be written to disk (error $0)."
    Call ${prefix}AppendSetupLog
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}"
  Push "KMDF: the legacy selector Route = microsoft was deleted."
  Call ${prefix}AppendSetupLog
  StrCpy $0 ""
  Goto out
  selector_kept:
    StrCpy $0 "Setup could not read or delete Route = microsoft in HKEY_LOCAL_MACHINE\${KMDF98_CONTROL}."
    Push "KMDF: $0"
    Call ${prefix}AppendSetupLog
  out:
  ClearErrors
  Pop $1
FunctionEnd

; Run the kit's own helper over $INSTDIR\WKWDF: unpacked to the private
; plug-in folder, held open against writes and deletion, checked against the
; SHA-256 the build took of it, and run by its full path while it is held.
; Its report goes to the setup log. $KmdfLegacyCode is its exit code, or
; "failed" when it did not run.
Function ${prefix}KmdfLegacyRetire
  Push $0
  Push $1
  Push $2
  StrCpy $KmdfLegacyCode "failed"
  InitPluginsDir
  SetOutPath "$PLUGINSDIR"
  Delete "$PLUGINSDIR\RETIRE9X.LOG"
  ; A scanner can refuse or hold a new program for a moment: 25 tries, 5
  ; seconds, to write it and to open it.
  StrCpy $2 0
  retire_write:
  ClearErrors
  ; (a write that fails sets the error flag: no question, no abort)
  SetOverwrite try
  File "/oname=$PLUGINSDIR\RETIRE9X.EXE" "${KMDF_HELPER}"
  SetOverwrite lastused
  ${If} ${Errors}
    StrCpy $0 "not written"
    IntOp $2 $2 + 1
    IntCmp $2 25 retire_unpack 0 retire_unpack
    Sleep 200
    Goto retire_write
  ${EndIf}
  !ifdef KMDF_LEGACY_TEST
    ; The test's fault: the unpacked helper is not the one Setup carries.
    ${If} $KmdfLegacyStop == 62
      FileOpen $1 "$PLUGINSDIR\RETIRE9X.EXE" a
      FileSeek $1 0 END
      FileWrite $1 "x"
      FileClose $1
    ${EndIf}
  !endif
  retire_open:
  System::Call 'kernel32::CreateFileA(t "$PLUGINSDIR\RETIRE9X.EXE", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r1 ?e'
  Pop $0
  ${If} $1 == -1
    StrCpy $0 "error $0"
    IntOp $2 $2 + 1
    IntCmp $2 25 retire_unpack 0 retire_unpack
    Sleep 200
    Goto retire_open
  ${EndIf}
  Push $1
  Call ${prefix}KmdfSha256
  Pop $0
  ${If} $0 != "${KMDF_HELPER_SHA256}"
    System::Call 'kernel32::CloseHandle(p r1)'
    Push "KMDF: the helper for Microsoft's KMDF files is not the one Setup carries; it was not run."
    Call ${prefix}AppendSetupLog
    Goto retire_done
  ${EndIf}
  StrCpy $2 "$PLUGINSDIR\RETIRE9X.EXE"
  !ifdef KMDF_LEGACY_TEST
    StrCmp $KmdfLegacyStop 63 0 +2
      StrCpy $2 "$PLUGINSDIR\MISSING.EXE"
  !endif
  ClearErrors
  ExecWait '"$2" /SETUP retire9x "/DEST=${KMDF_LEGACY_FOLDER}" "/LOG=RETIRE9X.LOG"' $0
  ${If} ${Errors}
    Push "KMDF: the helper for Microsoft's KMDF files could not be started."
    Call ${prefix}AppendSetupLog
  ${Else}
    StrCpy $KmdfLegacyCode $0
  ${EndIf}
  System::Call 'kernel32::CloseHandle(p r1)'
  ClearErrors
  FileOpen $1 "$PLUGINSDIR\RETIRE9X.LOG" r
  IfErrors retire_done
  retire_line:
    FileRead $1 $2
    IfErrors retire_read
    retire_trim:
      StrCpy $0 $2 1 -1
      StrCmp $0 "$\r" +2
      StrCmp $0 "$\n" 0 retire_say
      StrCpy $2 $2 -1
      Goto retire_trim
    retire_say:
    StrCmp $2 "" retire_line
    Push "KMDF: $2"
    Call ${prefix}AppendSetupLog
    Goto retire_line
  retire_read:
    FileClose $1
    Goto retire_done
  retire_unpack:
    Push "KMDF: the helper for Microsoft's KMDF files could not be unpacked ($0)."
    Call ${prefix}AppendSetupLog
  retire_done:
  SetOutPath "$INSTDIR"
  Delete "$PLUGINSDIR\RETIRE9X.EXE"
  Delete "$PLUGINSDIR\RETIRE9X.LOG"
  Push "KMDF: retiring Microsoft's KMDF files: exit $KmdfLegacyCode."
  Call ${prefix}AppendSetupLog
  ClearErrors
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

; $0 is 1 when the helper's answer settles the pair: removed (0), removed
; but for what the log names (14, 15), or another's or kept by hand (5, 11).
Function ${prefix}KmdfLegacySettled
  StrCpy $0 1
  StrCmp $KmdfLegacyCode 0 done
  StrCmp $KmdfLegacyCode ${KMDF_LEGACY_UNLISTED} done
  StrCmp $KmdfLegacyCode ${KMDF_LEGACY_RETAINED} done
  StrCmp $KmdfLegacyCode ${KMDF_LEGACY_RECOVER} done
  StrCmp $KmdfLegacyCode ${KMDF_LEGACY_OWNERSHIP} done
  StrCpy $0 0
  done:
FunctionEnd
!macroend
!insertmacro KmdfLegacyFunctions ""
!insertmacro KmdfLegacyFunctions "un."

; The folder a record names. Push the value's name, KmdfFiles or KmdfPending;
; $0 is the folder, "" when there is none, $1 1 for a ledger of the empty
; owner (its length and no more; the older text form names no owner). A
; ledger is held to WkwdfxReadLedger's rules, a journal to the head of
; WkwdfxPendingValid's: one the helper refuses names nothing here.
!define KMDF_LEGACY_LEDGER 392
Function KmdfLegacyRecordFolder
  Exch $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  StrCpy $0 ""
  StrCpy $1 0
  System::Alloc 432
  Pop $4
  StrCmp $4 0 folder_out
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t "${KMDF98_KIT}", i 0, i 1, *p .r5) i .r6'
  StrCmp $6 0 0 folder_free
  ; One read; a journal is longer than the buffer, so its head comes from a
  ; buffer of its own size.
  StrCpy $6 0
  System::Call 'advapi32::RegQueryValueExA(p r5, t r2, p 0, *i .r7, p 0, *i 0 r6) i .r3'
  ${If} $3 != 0
  ${OrIf} $6 <= 0
    Goto folder_close
  ${EndIf}
  System::Free $4
  IntOp $4 $6 + 264
  System::Alloc $4
  Pop $4
  StrCmp $4 0 folder_close
  System::Call 'advapi32::RegQueryValueExA(p r5, t r2, p 0, *i .r7, p r4, *i r6 r6) i .r3'
  StrCmp $3 0 0 folder_close
  ${If} $2 == "KmdfPending"
    ; REG_BINARY; version 1 to 3 (their heads are alike), state 1 or 2,
    ; made_dir at most 1
    StrCmp $7 3 0 folder_close
    IntCmp $6 436 0 folder_close
    System::Call '*$4(i .r2, i .r3, &i1 .r7)'
    IntCmp $2 1 0 folder_close
    IntCmp $2 3 0 0 folder_close
    ${If} $3 != 1
    ${AndIf} $3 != 2
      Goto folder_close
    ${EndIf}
    IntCmp $7 1 0 0 folder_close
    IntCmp $7 0 0 folder_close
    IntOp $3 $4 + 176
    StrCpy $7 260
  ${ElseIf} $7 == 1
    ; The older text form, at most 260 with its end
    IntCmp $6 260 0 0 folder_close
    System::Call 'kernel32::lstrlenA(p r4) i .r3'
    IntOp $3 $3 + 1
    StrCmp $3 $6 0 folder_close
    StrCpy $3 $4
    StrCpy $7 $6
  ${ElseIf} $7 == 3
    IntCmp $6 ${KMDF_LEGACY_LEDGER} 0 folder_close
    ; version 1, made_dir at most 1, each file kept, created or replaced
    System::Call '*$4(&i1 .r2, &i1 .r3, &i1 .r7)'
    StrCmp $2 1 0 folder_close
    IntCmp $3 1 0 0 folder_close
    IntCmp $3 0 0 folder_close
    IntCmp $7 2 0 0 folder_close
    IntCmp $7 0 0 folder_close
    IntOp $3 $4 + 3
    System::Call '*$3(&i1 .r7)'
    IntCmp $7 2 0 0 folder_close
    IntCmp $7 0 0 folder_close
    ; After the ledger nothing, or an owner of 1 to 27 characters and its end
    IntOp $7 $6 - ${KMDF_LEGACY_LEDGER}
    ${If} $7 == 0
      StrCpy $1 1
    ${Else}
      IntCmp $7 2 0 folder_close
      IntCmp $7 28 0 0 folder_close
      IntOp $3 $4 + ${KMDF_LEGACY_LEDGER}
      System::Call 'kernel32::lstrlenA(p r3) i .r3'
      IntOp $3 $3 + 1
      StrCmp $3 $7 0 folder_close
    ${EndIf}
    IntOp $3 $4 + 132
    StrCpy $7 260
  ${Else}
    Goto folder_close
  ${EndIf}
  ; $3 the folder, $7 the bytes it has: its end is among them. (The buffer has
  ; 264 bytes of zeroes after the value.)
  System::Call 'kernel32::lstrlenA(p r3) i .r2'
  ${If} $2 > 0
  ${AndIf} $2 < $7
    System::Call '*$3(&t260 .r0)'
  ${EndIf}
  folder_close:
  System::Call 'advapi32::RegCloseKey(p r5)'
  folder_free:
  ${If} $4 != 0
    System::Free $4
  ${EndIf}
  folder_out:
  ${If} $0 == ""
    StrCpy $1 0
  ${EndIf}
  Pop $7
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $2
FunctionEnd

; Push two folders: $0 is 1 when they name the same one, also when one is
; spelled by its short name (WKWDFX records the full form of the names).
Function KmdfLegacySameFolder
  Exch $1
  Exch
  Exch $2
  Push $3
  Push $4
  StrCpy $0 1
  StrCmp $1 $2 same_out
  StrCpy $3 ""
  StrCpy $4 ""
  System::Call 'kernel32::GetShortPathNameA(t r1, t .r3, i ${NSIS_MAX_STRLEN})'
  System::Call 'kernel32::GetShortPathNameA(t r2, t .r4, i ${NSIS_MAX_STRLEN})'
  StrCmp $3 "" same_no
  StrCmp $3 $4 same_out
  same_no:
  StrCpy $0 0
  same_out:
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; $0 is 1 when the ledger is the kit's: the empty owner and <kit>\WKWDF of
; the installed kit, or of the folder Setup installs to when none is
; installed.
Function KmdfLegacyLedgerOurs
  Push $1
  Push $2
  !insertmacro KmdfLegacyText "" $2 "${KMDF98_KIT}" "InstallLocation"
  ; (one that is no folder's name stops the run at the gate)
  StrCmp $2 "" +3
  StrCmp $2 "!" +2
  StrCmp $2 "?" 0 +2
    StrCpy $2 $INSTDIR
  Push "KmdfFiles"
  Call KmdfLegacyRecordFolder
  ${If} $1 == 1
  ${AndIf} $0 != ""
    Push $0
    Push "$2\WKWDF"
    Call KmdfLegacySameFolder
  ${Else}
    StrCpy $0 0
  ${EndIf}
  ClearErrors
  Pop $2
  Pop $1
FunctionEnd

; Detection, and $KmdfLegacyActive: whether a legacy route was in use. An
; own route this Setup installed, whole or to be repaired, suppresses it, as
; does KmdfLegacyDone.
Function KmdfLegacyRead
  Push $0
  Push $1
  Push $2
  Call KmdfLegacyDetect
  StrCpy $KmdfLegacyActive 0
  StrCmp $KmdfLegacyDone "" 0 read_done
  !insertmacro KmdfLegacyText "" $0 "${KMDF98_KIT}" "Kmdf98Setup"
  !insertmacro KmdfLegacyText "" $1 "${KMDF98_KIT}" "Kmdf98Build"
  !insertmacro KmdfLegacyText "" $2 "${KMDF98_CONTROL}" "Route"
  ${If} $0 == "installed"
  ${AndIf} $1 != ""
  ${AndIf} $1 != "?"
  ${AndIf} $1 != "!"
  ${AndIf} $KmdfLegacyPrior == ""
    StrCmp $2 "own" read_done
    StrCmp $2 "" read_done
  ${EndIf}
  ${If} $2 == "microsoft"
    StrCpy $KmdfLegacyActive 1
  ${Else}
    Call KmdfLegacyLedgerOurs
    StrCpy $KmdfLegacyActive $0
  ${EndIf}
!ifdef KMDF_OWN_95
  ; Windows 95's earlier loader served a registered pair with no ledger too
  ; (section 3.4).
  ${If} $KmdfLegacyActive == 0
  ${AndIf} $KmdfOwnArch == "x86-95"
    Call KmdfLegacyRegistered95
    ${If} $0 == 1
      StrCpy $KmdfLegacyActive 1
      StrCpy $KmdfLegacyFound 1
    ${EndIf}
  ${EndIf}
!endif
  read_done:
  ClearErrors
  Pop $2
  Pop $1
  Pop $0
FunctionEnd

!ifdef KMDF_OWN_95
; $0 is 1 when the earlier WINWDM.386 would serve Microsoft's pair from the
; kit's WKWDF folder without a ledger: no Route, no journal, Versions\1
; Service = Wdf01000, and the service's ImagePath the library there, with or
; without a leading \??\ (NSIS compares without regard to case). Only over
; an installed kit: with none, no loader served that registration.
Function KmdfLegacyRegistered95
  Push $1
  Push $2
  Push "${KMDF98_CONTROL}"
  Push "Route"
  Call KmdfLegacyExists
  StrCmp $0 0 0 registered_no
  Push "KmdfPending"
  Call KmdfLegacyValue
  StrCmp $0 0 0 registered_no
  !insertmacro KmdfLegacyText "" $0 "${KMDF98_PREFIX}System\CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions\1" "Service"
  StrCmp $0 "Wdf01000" 0 registered_no
  !insertmacro KmdfLegacyText "" $1 "${KMDF98_PREFIX}System\CurrentControlSet\Services\Wdf01000" "ImagePath"
  StrCpy $0 $1 4
  StrCmp $0 "\??\" 0 +2
    StrCpy $1 $1 "" 4
  !insertmacro KmdfLegacyText "" $2 "${KMDF98_KIT}" "InstallLocation"
  StrCmp $2 "" registered_no
  StrCmp $1 "$2\WKWDF\wdf01000.sys" 0 registered_no
  StrCpy $0 1
  Goto registered_out
  registered_no:
  StrCpy $0 0
  registered_out:
  ClearErrors
  Pop $2
  Pop $1
FunctionEnd
!endif

; Push KmdfLegacyDone's new value, 1 or 2: written and flushed whatever it
; held. $0 is "" when it is on disk, else the reason, and what was there
; before is put back.
Function KmdfLegacyMark
  Exch $2
  Push $1
  !insertmacro KmdfLegacyNumber $1 "${KMDF98_KIT}" "KmdfLegacyDone"
  ClearErrors
  !insertmacro KmdfLegacyFault 64 mark_failed
  WriteRegDWORD ${KMDF98_HROOT} "${KMDF98_KIT}" "KmdfLegacyDone" $2
  IfErrors mark_failed
  Push "${KMDF98_KIT}"
  Call Kmdf98FlushKey
  !insertmacro KmdfLegacyFlushFault 65
  !insertmacro KmdfLegacyFlushFault 66
  !insertmacro KmdfLegacyFlushFault 79
  StrCmp $0 0 0 mark_failed
  StrCpy $0 ""
  Goto mark_out
  mark_failed:
  StrCpy $0 "${KMDF_LEGACY_UNMARKED} KMDF was not changed. Run Setup again."
  StrCmp $1 $2 mark_out
  Push $0
  !insertmacro KmdfLegacyFault 66 mark_stays
  ${If} $1 == ""
    ; (one that says nothing and is still there was not written over)
    !insertmacro KmdfLegacyNumber $0 "${KMDF98_KIT}" "KmdfLegacyDone"
    StrCmp $0 $2 0 +2
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "KmdfLegacyDone"
  ${Else}
    WriteRegDWORD ${KMDF98_HROOT} "${KMDF98_KIT}" "KmdfLegacyDone" $1
  ${EndIf}
  ClearErrors
  !insertmacro KmdfLegacyNumber $2 "${KMDF98_KIT}" "KmdfLegacyDone"
  StrCmp $1 $2 0 mark_stays
  ; The registry may have written the new value: what was there goes to the
  ; disk too.
  Push "${KMDF98_KIT}"
  Call Kmdf98FlushKey
  !insertmacro KmdfLegacyFlushFault 79
  StrCmp $0 0 0 mark_stays
  Pop $0
  Goto mark_out
  mark_stays:
  Pop $0
  StrCpy $0 "$0 A setting that keeps the next Setup from selecting KMDF may remain; tick KMDF framework in the next Setup to select it."
  mark_out:
  ClearErrors
  Pop $1
  Pop $2
FunctionEnd

; The own route is wanted after all (its installation calls this before it
; writes anything): KmdfLegacyDone = 2 becomes 1. A value that already reads
; 1, or none, may be what an earlier run could not flush, so the key is
; flushed either way. $0 is "" or the reason.
Function KmdfLegacyWanted
  Push $1
  StrCpy $0 ""
  !insertmacro KmdfLegacyNumber $1 "${KMDF98_KIT}" "KmdfLegacyDone"
  ; A value that says nothing stays so until the own route reads back.
  ${If} $1 == 1
  ${OrIf} $1 == 2
    Push 1
    Call KmdfLegacyMark
  ${Else}
    Push "${KMDF98_KIT}"
    Call Kmdf98FlushKey
    !insertmacro KmdfLegacyFlushFault 65
    ; (2: a first installation has no kit key yet)
    StrCmp $0 0 +2
    StrCmp $0 2 0 +2
      StrCpy $0 ""
  ${EndIf}
  StrCmp $0 "" +2
    StrCpy $0 "Setup could not record that KMDF is wanted. Run Setup again and keep KMDF framework ticked."
  ClearErrors
  Pop $1
FunctionEnd

; What the own route needs of the system, beyond Kmdf98Preflight, that a
; run over a legacy route must know before it changes anything:
; $Kmdf98Error is "" or the reason. (Kmdf98Check reads the same later.)
Function KmdfLegacyConditions
  Push $0
  StrCpy $Kmdf98Error ""
  !insertmacro KmdfLegacyText "" $0 "${KMDF98_KIT}" "InstallLocation"
  ${If} $0 != ""
  ${AndIf} $0 != $INSTDIR
    StrCpy $Kmdf98Error "the kit's recorded folder ($0) is not the folder Setup installs to ($INSTDIR)."
    Goto conditions_out
  ${EndIf}
  ; Absent, or ours; one that cannot be read is neither.
  Push "${KMDF98_VERSIONS}\1"
  Push "Service"
  Call KmdfLegacyExists
  StrCmp $0 0 conditions_out
  Push "${KMDF98_VERSIONS}\1"
  Push "Service"
  Call KmdfLegacyCodes
  ${If} $0 != "${KMDF_LEGACY_SERVICE}"
    StrCpy $Kmdf98Error "a KMDF selection, build or folder that this Setup did not record exists (HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\WkWdf)."
  ${EndIf}
  conditions_out:
  ClearErrors
  Pop $0
FunctionEnd

; Before the commit writes anything under Control\WkWdf: a selector other
; than own is recorded, so that a rollback, also in a later run, knows what
; to put back. $0 is "" or the reason.
Function KmdfLegacyBeforeCommit
  Push $1
  StrCpy $0 ""
  Call KmdfLegacyPriorRoute
  StrCpy $1 $0
  StrCpy $0 ""
  StrCmp $1 "microsoft" before_out
  StrCmp $1 "none" before_out
  !insertmacro KmdfLegacyText "" $1 "${KMDF98_CONTROL}" "Route"
  StrCmp $1 "own" before_out
  ${If} $1 != "microsoft"
    StrCmp $KmdfLegacyActive 1 0 before_out
    StrCpy $1 "none"
  ${EndIf}
  ClearErrors
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98PriorRoute" $1
  IfErrors before_failed
  Push "${KMDF98_KIT}"
  Call Kmdf98FlushKey
  StrCmp $0 0 0 before_failed
  StrCpy $0 ""
  StrCpy $KmdfLegacyPrior $1
  !insertmacro KmdfLegacyPoint 70
  Goto before_out
  before_failed:
    StrCpy $0 "the earlier KMDF selection could not be recorded"
  before_out:
  ClearErrors
  Pop $1
FunctionEnd

; After the own route's commit was flushed and read back: the prior selector
; goes, deleted, found absent and flushed before the pair is retired; then
; the migration is recorded as done. A step that fails keeps the pair for the
; next run.
Function KmdfLegacyCommitted
  Push $0
  Call KmdfLegacyPriorRoute
  StrCmp $0 "" committed_out
  !insertmacro KmdfLegacyFault 67 committed_kept
  ClearErrors
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98PriorRoute"
  IfErrors committed_kept
  Push "Kmdf98PriorRoute"
  Call KmdfLegacyValue
  StrCmp $0 0 0 committed_kept
  Push "${KMDF98_KIT}"
  Call Kmdf98FlushKey
  !insertmacro KmdfLegacyFlushFault 69
  StrCmp $0 0 0 committed_kept
  StrCpy $KmdfLegacyPrior ""
  StrCpy $KmdfLegacyMigrated 1
  !insertmacro KmdfLegacyPoint 71
  ; A failure here is logged only: the own route already runs.
  Push 1
  Call KmdfLegacyMark
  StrCmp $0 "" committed_out
    Push "KMDF: the migration from Microsoft's KMDF files could not be recorded as done."
    Call AppendSetupLog
  Goto committed_out
  committed_kept:
    StrCpy $KmdfLegacyHold 1
    Push "KMDF: Kmdf98PriorRoute could not be deleted on disk; Microsoft's KMDF files are retired by the next run of Setup."
    Call AppendSetupLog
  committed_out:
  ClearErrors
  Pop $0
FunctionEnd

; The own route as it stands: $0 is 1 installed (KmdfLegacyOwnWhole says
; whether its selection and files still stand), 2 Setup's own partial
; registration with Route = own, 3 one cut before that, 0 none.
Function KmdfLegacyOwnRoute
  Push $1
  Push $2
  !insertmacro KmdfLegacyText "" $1 "${KMDF98_KIT}" "Kmdf98Setup"
  !insertmacro KmdfLegacyText "" $2 "${KMDF98_CONTROL}" "Route"
  Call KmdfLegacyPriorRoute
  ${If} $1 != "installed"
  ${AndIf} $1 != "pending"
    StrCpy $0 0
  ${ElseIf} $1 == "installed"
  ${AndIf} $0 == ""
    StrCpy $0 1
  ${ElseIf} $2 != "own"
    StrCpy $0 3
  ${Else}
    StrCpy $0 2
  ${EndIf}
  ClearErrors
  Pop $2
  Pop $1
FunctionEnd

; $0 is 1 when the installed own route is whole, whichever kit's build it is:
; the build the record names is the active one, its two images have the size
; and SHA-256 its key gives, the service and library registrations stand, and
; the name and the numbers are ones the VxDs take (WkLibKmdfBuildName,
; WkWdfImageMetadataValid and WK_LIB_FILE_LIMIT).
!macro KmdfLegacyImage file name
  StrCpy $0 0
  System::Call 'kernel32::CreateFileA(t "$INSTDIR\KMDF\$1\${file}", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r2'
  StrCmp $2 -1 whole_no
  System::Call 'kernel32::GetFileSize(p r2, p 0) i .r3'
  Push $2
  Call KmdfSha256
  Pop $4
  System::Call 'kernel32::CloseHandle(p r2)'
  !insertmacro KmdfLegacyNumber $2 "${KMDF98_CONTROL}\Builds\$1" "${name}Size"
  StrCmp $2 "" whole_no
  StrCmp $2 $3 0 whole_no
  IntCmp $2 0 whole_no whole_no
  IntCmp $2 8388608 0 0 whole_no
  Push "${KMDF98_CONTROL}\Builds\$1"
  Push "${name}Sha256"
  Push $4
  Call Kmdf98ReadSha
  StrCmp $0 1 0 whole_no
  ; (Windows 95's loader reads no more.)
  StrCmp $KmdfOwnArch "x86-95" whole_image_${name}
  !insertmacro KmdfLegacyNumber $2 "${KMDF98_CONTROL}\Builds\$1" "${name}EntryRva"
  !insertmacro KmdfLegacyNumber $3 "${KMDF98_CONTROL}\Builds\$1" "${name}ImageSize"
  IntCmp $2 0 whole_no whole_no
  IntCmp $2 $3 whole_no 0 whole_no
  IntCmp $3 67108864 0 0 whole_no
  whole_image_${name}:
!macroend
; Push key, value: $0 is the value as the codes of its characters in lower
; case, ".111.119.110" for own, so that two of them compare by their bytes
; whatever the system's language takes as equal; "" for anything but a REG_SZ
; that is one name WkLibKmdfBuildName takes (letters and digits, and . _ - but
; not first, no . last, 32 at most) and its end. Read once, into one buffer.
; $KmdfLegacyName is the same name as text.
Var KmdfLegacyName
Function KmdfLegacyCodes
  Exch $2
  Exch
  Exch $1
  Push $3
  Push $4
  Push $5
  Push $6
  StrCpy $0 ""
  StrCpy $KmdfLegacyName ""
  System::Alloc 64
  Pop $4
  StrCmp $4 0 codes_out
  StrCpy $5 0
  StrCpy $6 0
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t r1, i 0, i 1, *p .r3) i .r1'
  StrCmp $1 0 0 codes_free
  System::Call 'advapi32::RegQueryValueExA(p r3, t r2, p 0, *i .r5, p r4, *i 33 r6) i .r1'
  System::Call 'advapi32::RegCloseKey(p r3)'
  StrCmp $1 0 0 codes_free
  StrCmp $5 1 0 codes_free
  ; $6 characters and the end
  IntCmp $6 2 0 codes_free
  IntOp $6 $6 - 1
  StrCpy $2 0
  codes_next:
    IntOp $3 $4 + $2
    System::Call '*$3(&i1 .r1)'
    StrCmp $2 $6 codes_end
    ${If} $1 >= 65
    ${AndIf} $1 <= 90
      IntOp $1 $1 + 32
    ${EndIf}
    ${If} $1 >= 97
    ${AndIf} $1 <= 122
      Goto codes_add
    ${EndIf}
    ${If} $1 >= 48
    ${AndIf} $1 <= 57
      Goto codes_add
    ${EndIf}
    StrCmp $2 0 codes_bad
    StrCmp $1 95 codes_add
    StrCmp $1 45 codes_add
    StrCmp $1 46 0 codes_bad
    IntOp $3 $2 + 1
    StrCmp $3 $6 codes_bad
    codes_add:
    StrCpy $0 "$0.$1"
    IntFmt $1 "%c" $1
    StrCpy $KmdfLegacyName "$KmdfLegacyName$1"
    IntOp $2 $2 + 1
    Goto codes_next
  codes_end:
    StrCmp $1 0 codes_free
  codes_bad:
    StrCpy $0 ""
    StrCpy $KmdfLegacyName ""
  codes_free:
    System::Free $4
  codes_out:
  Pop $6
  Pop $5
  Pop $4
  Pop $3
  Pop $1
  Pop $2
FunctionEnd
Function KmdfLegacyOwnWhole
  Push $1
  Push $2
  Push $3
  Push $4
  Push "${KMDF98_CONTROL}"
  Push "Route"
  Call KmdfLegacyCodes
  StrCmp $0 "${KMDF_LEGACY_OWN}" 0 whole_no
  Push "${KMDF98_KIT}"
  Push "Kmdf98Build"
  Call KmdfLegacyCodes
  StrCpy $2 $0
  Push "${KMDF98_CONTROL}"
  Push "ActiveBuild"
  Call KmdfLegacyCodes
  StrCmp $0 "" whole_no
  StrCmp $0 $2 0 whole_no
  ; What was checked names the images and the key, not another read.
  StrCpy $1 $KmdfLegacyName
  !insertmacro KmdfLegacyImage WDFLDR.SYS WdfLdr
  !insertmacro KmdfLegacyImage WDF01000.SYS Wdf01000
  ; What Setup made there, for a later removal: readable, no other bits.
  Call Kmdf98ReadCreated
  IntCmp $0 0 0 whole_no
  ; Windows 95 has no service key and no library registration of the kit's.
  StrCmp $KmdfOwnArch "x86-95" whole_yes
  Push "${KMDF98_SERVICE}"
  Call Kmdf98KeyExists
  StrCmp $0 1 0 whole_no
  Push "${KMDF98_VERSIONS}\1"
  Push "Service"
  Call KmdfLegacyCodes
  StrCmp $0 "${KMDF_LEGACY_SERVICE}" 0 whole_no
  whole_yes:
  StrCpy $0 1
  Goto whole_out
  whole_no:
  StrCpy $0 0
  whole_out:
  ClearErrors
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; What Setup says of the helper's answer, in $KmdfLegacyText.
Function KmdfLegacyAnswer
  ${If} $KmdfLegacyCode == 0
    StrCpy $KmdfLegacyText ""
  ${ElseIf} $KmdfLegacyCode == ${KMDF_LEGACY_UNLISTED}
    StrCpy $KmdfLegacyText "Microsoft's KMDF files from an earlier kit were dealt with. Setup could not check whether anything is left in ${KMDF_LEGACY_FOLDER}; anything there is not used."
  ${ElseIf} $KmdfLegacyCode == ${KMDF_LEGACY_RETAINED}
    StrCpy $KmdfLegacyText "Microsoft's KMDF files from an earlier kit were dealt with. Some files or settings in ${KMDF_LEGACY_FOLDER} were kept; they are not used. Setup's log names them."
  ${ElseIf} $KmdfLegacyCode == ${KMDF_LEGACY_OWNERSHIP}
    StrCpy $KmdfLegacyText "Microsoft's KMDF files in ${KMDF_LEGACY_FOLDER} belong to another installation. They are not used and were left."
  ${ElseIf} $KmdfLegacyCode == ${KMDF_LEGACY_RECOVER}
    StrCpy $KmdfLegacyText "Microsoft's KMDF files in ${KMDF_LEGACY_FOLDER} were changed after they were laid and were kept for a check by hand. They are not used."
  ${Else}
    StrCpy $KmdfLegacyText "Setup could not finish removing Microsoft's KMDF files that an earlier kit laid in ${KMDF_LEGACY_FOLDER}. They are not used. Run Setup again to finish."
  ${EndIf}
FunctionEnd

; The end of Setup's KMDF part: once the run's own route stands, or the run
; goes on without one, the legacy pair is retired. $KmdfOwnWanted (pushed)
; is 1 when the run installs or keeps the own route by its component. Not
; after an own route that was selected and did not come to stand: the pair
; then stays for the next run.
Function KmdfLegacyFinish
  Exch $2
  Push $0
  Push $1
  Call KmdfLegacyOwnRoute
  StrCpy $1 $0
  ${If} $KmdfLegacyHold == 1
  ${OrIf} $1 == 2
  ${OrIf} $1 == 3
    Goto finish_later
  ${EndIf}
  ${If} $2 == 1
  ${AndIf} $1 != 1
    Goto finish_later
  ${EndIf}
  ; Kmdf98PriorRoute's deletion may be an earlier run's, whose flush failed:
  ; the kit's key is on the disk before anything is retired.
  Push "${KMDF98_KIT}"
  Call Kmdf98FlushKey
  !insertmacro KmdfLegacyFlushFault 78
  StrCmp $0 0 0 finish_later
  !insertmacro KmdfLegacyPoint 72
  StrCpy $KmdfLegacyCode 0
  ${If} $KmdfLegacyRecords == 1
    Call KmdfLegacyRetire
  ${EndIf}
  !insertmacro KmdfLegacyPoint 73
  Call KmdfLegacyAnswer
  ${If} $1 == 1
    StrCpy $0 "${KMDF_LEGACY_RESTART}"
    SetRebootFlag true
  ${Else}
    Call KmdfLegacySettled
    ${If} $0 == 1
      ; A failure is logged and leaves the selector for the next run.
      Call KmdfLegacyDropSelector
    ${EndIf}
    StrCpy $0 "${KMDF_LEGACY_OPTOUT}"
  ${EndIf}
  ${If} $KmdfLegacyText == ""
    StrCpy $KmdfLegacyText $0
  ${Else}
    StrCpy $KmdfLegacyText "$KmdfLegacyText$\r$\n$\r$\n$0"
  ${EndIf}
  Goto finish_out
  finish_later:
    Push "KMDF: Microsoft's KMDF files were left for the next run of Setup."
    Call AppendSetupLog
  finish_out:
  ClearErrors
  Pop $1
  Pop $0
  Pop $2
FunctionEnd

; Whether this run ends with the own route: $0 is 1 when the component is
; selected, or when /KMDF=none leaves one that is installed (or Setup's own
; partial registration that already selects it) and what it needs stays.
Function KmdfLegacyKeepsOwn
  StrCpy $0 1
  ${If} ${SectionIsSelected} ${SecKmdf}
    Return
  ${EndIf}
  ${If} $KmdfRequested == "none"
  ${AndIf} $KmdfLegacyUnwanted == 0
    Call KmdfLegacyOwnRoute
    ; (Windows 95's route needs no level.)
    ${If} $KmdfOwnArch != "x86-95"
      ${If} $Approximate != 2
      ${OrIfNot} ${SectionIsSelected} ${SecWdm120}
        StrCpy $0 0
      ${EndIf}
    ${EndIf}
    ${If} $0 == 1
    ${OrIf} $0 == 2
      StrCpy $0 1
      Return
    ${EndIf}
  ${EndIf}
  StrCpy $0 0
FunctionEnd

; .onInit, after the KMDF switches are read: over an active legacy route a
; run that names neither /KMDF nor /REMOVE-KMDF selects the own route, as
; /KMDF=own does, also in a maintenance run.
Function KmdfLegacyConfigure
  Push $0
  Call KmdfLegacyRead
  ${If} $KmdfLegacyActive == 1
  ${AndIf} $KmdfRequested == ""
  ${AndIf} $KmdfRemoveRequested == 0
  ${AndIf} $KmdfInstalled == ""
    StrCpy $KmdfRequested "own"
    Push "KMDF: an earlier kit's Microsoft KMDF files were in use; the kit's own KMDF is selected."
    Call AppendSetupLog
  ${EndIf}
  ${If} $KmdfLegacyUnwanted == 1
  ${AndIf} $KmdfRequested == ""
    ; KmdfConfigure then leaves the component unticked.
    Push "KMDF: an earlier removal of the kit's own KMDF did not finish; this run finishes it."
    Call AppendSetupLog
  ${EndIf}
  Pop $0
FunctionEnd

; In the base section, before Setup's first write, with every choice made.
; An own route that this run would install over an active legacy route and
; that the system or the final WDM level refuses stops Setup, the earlier
; kit left as it was. Writes nothing.
Function KmdfLegacyGate
  Push $0
  Call KmdfLegacyRead
  ; A program that carries this kit does not answer for Microsoft's files.
  ${If} $RedistRun == 1
  ${AndIf} $KmdfLegacyFound == 1
    Push "Setup aborted: Microsoft's KMDF files of an earlier kit are for the user to decide about. Run Setup without /REDIST."
    Call AppendSetupLog
    Call RedistBlocked
    Quit
  ${EndIf}
  Call KmdfLegacyKeepsOwn
  ${If} $0 == 1
    StrCmp $KmdfLegacyActive 1 0 gate_out
    ${IfNot} ${SectionIsSelected} ${SecKmdf}
      Goto gate_out
    ${EndIf}
    StrCpy $Kmdf98Error ""
    ${If} $KmdfOwnArch != "x86-95"
      ${If} $Approximate != 2
      ${OrIfNot} ${SectionIsSelected} ${SecWdm120}
        StrCpy $Kmdf98Error "the WDM 6.00 option is not chosen."
      ${EndIf}
    ${EndIf}
    StrCmp $Kmdf98Error "" 0 gate_refused
    Call KmdfLegacyConditions
    StrCmp $Kmdf98Error "" 0 gate_refused
!ifdef KMDF_OWN_95
    ${If} $KmdfOwnArch == "x86-95"
      Call Kmdf95Preflight
    ${EndIf}
!endif
!ifdef KMDF_OWN_98
    ${If} $KmdfOwnArch == "x86-98"
      Call Kmdf98Preflight
    ${EndIf}
!endif
    StrCmp $Kmdf98Error "" gate_out
    gate_refused:
    Call KmdfLegacyRefuse
  ${EndIf}
  gate_out:
  Pop $0
FunctionEnd

; In the base section once this kit's uninstaller is in place (record 0177,
; section 5: an earlier kit's does not know the value; with no kit installed
; there is none to put in place, and the next Setup reads the value) and
; before anything of KMDF, the supplement's refresh or a level changes: a run that ends without the own route records that, so that
; no later run selects it for the legacy pair. (KmdfLegacyGate has read.)
Function KmdfLegacyOptOut
  Push $0
  Call KmdfLegacyKeepsOwn
  StrCmp $0 1 optout_out
  ; (also over a removal cut short with no legacy pair: 2 may not be on the
  ; disk yet)
  ${If} $KmdfLegacyFound != 1
  ${AndIf} $KmdfLegacyUnwanted != 1
    Goto optout_out
  ${EndIf}
  Push 2
  Call KmdfLegacyMark
  StrCmp $0 "" optout_out
    Push "KMDF: $0"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONSTOP "$0" /SD IDOK
    SetErrorLevel 2
    Quit
  optout_out:
  !insertmacro KmdfLegacyPoint 75
  Pop $0
FunctionEnd

; Stop before any change, $Kmdf98Error the reason.
Function KmdfLegacyRefuse
  Push "KMDF: the own KMDF was not installed (Setup exit 2): $Kmdf98Error ${KMDF_LEGACY_UNUSED}"
  Call AppendSetupLog
  MessageBox MB_OK|MB_ICONSTOP "The own KMDF was not installed: $Kmdf98Error ${KMDF_LEGACY_UNUSED}" /SD IDOK
  SetErrorLevel 2
  Call RedistBlocked
  Quit
FunctionEnd

; The end of Setup's KMDF part, in every run. A run without the component
; first finishes a removal that was cut short; /KMDF=none completes, or takes
; back, a registration that an earlier run over a legacy pair left partial,
; and retires nothing beside an own route that is not whole. $KmdfResult
; comes in with the KMDF section's result, whose failure (a repair's too)
; leaves the pair for the next run, and goes out with this step's.
Function KmdfLegacyEnd
  Push $0
  StrCpy $KmdfLegacyText ""
  Call KmdfLegacyDetect
  ; A pair with neither ledger nor journal: its files may be the user's.
  ${If} $KmdfLegacyRecords == 0
  ${AndIf} ${FileExists} "${KMDF_LEGACY_FOLDER}\wdf01000.sys"
    Push "KMDF: Microsoft's KMDF files in ${KMDF_LEGACY_FOLDER} have no record of an earlier kit's. They are not used and were left."
    Call AppendSetupLog
  ${EndIf}
  ${If} $KmdfLegacyUnwanted == 1
  ${AndIfNot} ${SectionIsSelected} ${SecKmdf}
    StrCpy $KmdfResult ""
    Call Kmdf98Remove
    StrCmp $KmdfResult "" 0 end_later
  ${EndIf}
  ; ($KmdfLegacyActive is the gate's: a Windows 95 pair with no ledger.)
  ${If} $KmdfLegacyFound != 1
  ${AndIf} $KmdfLegacyMigrated != 1
  ${AndIf} $KmdfLegacyActive != 1
    Goto end_out
  ${EndIf}
  ${If} ${SectionIsSelected} ${SecKmdf}
    StrCmp $KmdfResult "" 0 end_later
    Push 1
  ${Else}
    StrCpy $KmdfResult ""
    Call KmdfLegacyOwnRoute
    ${If} $0 == 2
      ; (a build no longer offered it: left for a run that removes it)
      StrCpy $KmdfResult "The kit's own KMDF is not installed whole. Run Setup /REMOVE-KMDF."
!ifdef KMDF_OWN_95
      StrCmp $KmdfOwnArch "x86-95" 0 +2
        Call Kmdf95Install
!endif
!ifdef KMDF_OWN_98
      StrCmp $KmdfOwnArch "x86-98" 0 +2
        Call Kmdf98Install
!endif
    ${ElseIf} $0 == 3
      Call Kmdf98Remove
    ${ElseIf} $0 == 1
      Call KmdfLegacyOwnWhole
      ${If} $0 != 1
        Push "KMDF: the kit's own KMDF is installed but not whole. Run Setup again without /KMDF=none to repair it."
        Call AppendSetupLog
        Goto end_later
      ${EndIf}
    ${EndIf}
    StrCmp $KmdfResult "" 0 end_later
    Push 0
  ${EndIf}
  Call KmdfLegacyFinish
  StrCmp $KmdfLegacyText "" end_out
    Push "KMDF: $KmdfLegacyText"
    Call AppendSetupLog
    MessageBox MB_OK|MB_ICONINFORMATION "$KmdfLegacyText" /SD IDOK
  Goto end_out
  end_later:
    Push "KMDF: Microsoft's KMDF files were left for the next run of Setup."
    Call AppendSetupLog
  end_out:
  Pop $0
FunctionEnd

; The folder Setup installs to exists and no kit is installed: $0 is 1 when
; it holds nothing but WKWDF, and either a record names that folder or it
; holds nothing but the files an uninstall can leave there. A KMDF folder
; beside it holds only builds an uninstall recorded.
Function KmdfLegacyFolderOnly
  Push $1
  Push $2
  Push $3
  StrCpy $3 0
  ; (The combined Setup asks on NT too, whose folder rule stays as it was.)
  Call Kmdf98Is9x
  StrCmp $0 1 0 folder_no
  ClearErrors
  FindFirst $1 $2 "$INSTDIR\*.*"
  IfErrors folder_no
  folder_next:
    StrCmp $2 "." folder_step
    StrCmp $2 ".." folder_step
    ${If} $2 == "KMDF"
      Call Kmdf98LeftBuilds
      StrCmp $0 1 folder_step folder_foreign
    ${EndIf}
    StrCmp $2 "WKWDF" 0 folder_foreign
    IfFileExists "$INSTDIR\WKWDF\*.*" 0 folder_foreign
    StrCpy $3 1
    folder_step:
    ClearErrors
    FindNext $1 $2
    IfErrors 0 folder_next
  FindClose $1
  StrCmp $3 1 0 folder_no
  Push "KmdfFiles"
  Call KmdfLegacyRecordFolder
  Push $0
  Push "$INSTDIR\WKWDF"
  Call KmdfLegacySameFolder
  StrCmp $0 1 folder_yes
  Push "KmdfPending"
  Call KmdfLegacyRecordFolder
  Push $0
  Push "$INSTDIR\WKWDF"
  Call KmdfLegacySameFolder
  StrCmp $0 1 folder_yes
  ClearErrors
  FindFirst $1 $2 "$INSTDIR\WKWDF\*.*"
  IfErrors folder_no
  file_next:
    StrCmp $2 "." file_step
    StrCmp $2 ".." file_step
    StrCmp $2 "wdfldr.sys" file_known
    StrCmp $2 "wdf01000.sys" file_known
    StrCmp $2 "Windows6.1-KB2685811-x86.cab" file_known
    StrCmp $2 "Windows6.0-KB2685811-x86.cab" file_known folder_foreign
    file_known:
    IfFileExists "$INSTDIR\WKWDF\$2\*.*" folder_foreign
    file_step:
    ClearErrors
    FindNext $1 $2
    IfErrors 0 file_next
  FindClose $1
  folder_yes:
  StrCpy $0 1
  Goto folder_out
  folder_foreign:
  FindClose $1
  folder_no:
  StrCpy $0 0
  folder_out:
  ClearErrors
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

; The uninstaller's first step: the pair retired before anything of the kit
; goes, then the legacy selector. $0 is "" or the reason to stop, with the
; kit, its own KMDF and the records in place.
Function un.KmdfLegacyFirst
  Call un.KmdfLegacyDetect
  StrCpy $KmdfLegacyCode 0
  ${If} $KmdfLegacyRecords == 1
    Call un.KmdfLegacyRetire
  ${EndIf}
  !insertmacro KmdfLegacyPoint 74
  Call un.KmdfLegacySettled
  ${If} $0 == 1
    Call un.KmdfLegacyDropSelector
    ${If} $0 != ""
      StrCpy $0 "Uninstall could not finish removing the setting of Microsoft's KMDF files. The kit and its KMDF framework are still installed. Restart Windows and run Uninstall again."
    ${EndIf}
  ${Else}
    StrCpy $0 "Uninstall could not finish removing Microsoft's KMDF files in ${KMDF_LEGACY_FOLDER}; a file may be in use. The kit and its KMDF framework are still installed. Restart Windows and run Uninstall again."
  ${EndIf}
FunctionEnd

; $1 a value's name: $0 is 1 for the legacy values the uninstaller never
; deletes, a ledger or journal the helper left and the image values.
Function un.KmdfLegacyKeeps
  StrCpy $0 1
  StrCmp $1 "KmdfFiles" done
  StrCmp $1 "KmdfPending" done
  StrCmp $1 "KmdfLdrEntryRva" done
  StrCmp $1 "KmdfLdrImageSize" done
  StrCmp $1 "KmdfLibEntryRva" done
  StrCmp $1 "KmdfLibImageSize" done
  StrCpy $0 0
  done:
FunctionEnd

; The kit's key goes, but for the legacy values the helper kept for their
; owner: $0 is 1 when the key is gone or holds only those. Anything that
; cannot be listed or deleted answers 0, with what is left in place. Every
; deletion starts the listing again, so that its last pass, which deletes
; nothing, has seen every value left. (A value's name has at most 255
; characters on Windows 95, 98 and Me.)
Function un.KmdfLegacyDropKey
  Push $1
  Push $2
  Push $4
  StrCpy $2 0
  StrCpy $4 0
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t "${KMDF98_KIT}", i 0, i 0xF003F, *p .r4) i .r0'
  ${If} $0 == 2
  ${OrIf} $0 == 3
    Goto drop_gone
  ${EndIf}
  StrCmp $0 0 0 drop_failed
  drop_value:
    StrCpy $0 5
    StrCpy $1 ""
    System::Call 'advapi32::RegEnumValueA(p r4, i r2, t .r1, *i ${NSIS_MAX_STRLEN}, p 0, p 0, p 0, p 0) i .r0'
    !insertmacro KmdfLegacyFlushFault 76
    ; No more items.
    StrCmp $0 259 drop_subkey
    StrCmp $0 0 0 drop_close
    Call un.KmdfLegacyKeeps
    ${If} $0 == 1
      IntOp $2 $2 + 1
      Goto drop_value
    ${EndIf}
    ; (the key's own, unnamed value too)
    StrCpy $0 5
    System::Call 'advapi32::RegDeleteValueA(p r4, t r1) i .r0'
    StrCpy $2 0
    StrCmp $0 0 drop_value drop_close
  drop_subkey:
    StrCpy $0 5
    StrCpy $1 ""
    System::Call 'advapi32::RegEnumKeyA(p r4, i 0, t .r1, i ${NSIS_MAX_STRLEN}) i .r0'
    !insertmacro KmdfLegacyFlushFault 77
    StrCmp $0 259 drop_listed
    StrCmp $0 0 0 drop_close
    ClearErrors
    DeleteRegKey ${KMDF98_HROOT} "${KMDF98_KIT}\$1"
    IfErrors drop_close drop_subkey
  drop_listed:
  System::Call 'advapi32::RegCloseKey(p r4)'
  ${If} $2 != 0
    Push "KMDF: records of Microsoft's KMDF files were kept in HKEY_LOCAL_MACHINE\${KMDF98_KIT} for their owner."
    Call un.AppendSetupLog
    Goto drop_gone
  ${EndIf}
  ; Empty, so it goes; gone means the open answers not found (2) or path not
  ; found (3).
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_KIT}"
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t "${KMDF98_KIT}", i 0, i 0x20019, *p .r4) i .r0'
  StrCmp $0 2 drop_gone
  StrCmp $0 3 drop_gone
  StrCmp $0 0 0 drop_failed
  drop_close:
    System::Call 'advapi32::RegCloseKey(p r4)'
  drop_failed:
    StrCpy $0 0
    Goto drop_out
  drop_gone:
    StrCpy $0 1
  drop_out:
  ClearErrors
  Pop $4
  Pop $2
  Pop $1
FunctionEnd
