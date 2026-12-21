; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
;
; The own KMDF cold payload on Windows 98 SE and Me (design record 0146).
; Included from desktop.nsi after setup_kmdf.nsh. KmdfInstall and
; KmdfRemove call these functions first on the 98-family route
; ($KmdfOwnArch "x86-98" or the record Kmdf98Setup); they never stage WKWDFX.
;
; The kit's pair and the values Setup compiles in come
; from installer/kmdf98.py (build/KMDF98, KMDF98.NSH). Installation writes the
; record first, then the files (each held to its size and SHA-256), the
; build's metadata and service keys, ActiveBuild and, last, Route = own.
; Removal takes back only what the record says Setup made, and keeps the
; record when anything is left.
;
; The host test (qa/setup_kmdf98_test.py) defines KMDF98_HROOT, KMDF98_PREFIX
; and KMDF98_VXD_PATH to run in HKCU and a scratch folder.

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
; The NT route's locked-file message (setup_kmdf.nsh).
!define KMDF98_LOCKED "${KMDF_LOCKED}"
;   The test also defines KMDF98_TEST_STOP to stop the process at the
; numbered points of an installation or refresh, as an interruption would.
!ifdef KMDF98_TEST_STOP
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
      WriteRegBin ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "WdfLdrSha256" 0000000000000000000000000000000000000000000000000000000000000000
    ${ElseIf} $Kmdf98Stop == 97
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "WdfLdrSha256"
    ${EndIf}
  !macroend
!else
  !macro Kmdf98Point n
  !macroend
  !macro Kmdf98Tamper
  !macroend
!endif
; The characters of an ordinary 8.3 name besides letters and digits
; (src/kernel/wkw120cold.c, WkColdComponent).
!define KMDF98_PUNCT "!#$$%&'()-@^_`{}~"

; $Kmdf98Record, $Kmdf98Error and $Kmdf98Made are declared in setup_kmdf.nsh.
!ifdef KMDF_OWN_98
!define KMDF98_FOLDER "$INSTDIR\KMDF\${KMDF98_BUILD}"
!define KMDF98_METADATA "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}"

Var Kmdf98LdrMove
Var Kmdf98LibMove
Var Kmdf98Refresh
Var Kmdf98New
Var Kmdf98Step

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

; $0 = 1 when the registry key exists.
Function Kmdf98KeyExists
  Exch $1
  StrCpy $0 5
  System::Call 'advapi32::RegOpenKeyExA(p ${KMDF98_HROOT_HANDLE}, t "$1", i 0, i 0x20019, *p .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegCloseKey(p r1)'
    StrCpy $0 1
  ${Else}
    StrCpy $0 0
  ${EndIf}
  Pop $1
FunctionEnd

; Push key; $0 is 0 when RegFlushKey on that HKLM key succeeded.
Function Kmdf98FlushKey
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
  ReadRegStr $Kmdf98Record ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  ReadRegStr $3 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build"
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
  ReadRegStr $1 ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild"
  ${If} $Kmdf98Record != ""
  ${AndIf} $3 != ""
    ; Ours: the selection may only be absent or the recorded one.
    ${If} $0 != ""
    ${AndIf} $0 != "own"
      Goto foreign
    ${EndIf}
    ${If} $1 != ""
    ${AndIf} $1 != $3
      Goto foreign
    ${EndIf}
  ${Else}
    StrCmp "$0$1" "" 0 foreign
    Push "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}"
    Call Kmdf98KeyExists
    StrCmp $0 1 foreign
    IfFileExists "$INSTDIR\KMDF\${KMDF98_BUILD}\*.*" foreign
  ${EndIf}
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
  ${If} $0 != ""
  ${AndIf} $0 != "WkWdf01000"
    Goto foreign
  ${EndIf}
  Return
  foreign:
    StrCpy $Kmdf98Error "a KMDF selection, build or folder that this Setup did not record exists (HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\WkWdf)."
FunctionEnd

!macro Kmdf98Made bit
  IntOp $Kmdf98Made $Kmdf98Made | ${bit}
  ClearErrors
  WriteRegDWORD ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created" $Kmdf98Made
  IfErrors failed
!macroend

!macro Kmdf98File stem extension size sha
  Push "${KMDF98_FOLDER}\${stem}.${extension}"
  Push ${size}
  Push ${sha}
  Call Kmdf98FileOk
!macroend

!macro Kmdf98FailAt n
  !ifdef KMDF98_TEST_STOP
    StrCmp $Kmdf98Stop ${n} failed
  !endif
!macroend

!macro Kmdf98Stage source stem size sha state point copyfail flushfail
  !insertmacro Kmdf98File "${stem}" SYS ${size} ${sha}
  ${If} $0 != 1
    !insertmacro Kmdf98File "${stem}" N16 ${size} ${sha}
    ${If} $0 != 1
      ; A previous rename may have left only the held copy usable.
      ${IfNot} ${FileExists} "${KMDF98_FOLDER}\${stem}.SYS"
      ${AndIf} ${FileExists} "${KMDF98_FOLDER}\${stem}.O15"
        ClearErrors
        Rename "${KMDF98_FOLDER}\${stem}.O15" "${KMDF98_FOLDER}\${stem}.SYS"
        IfErrors failed
        !insertmacro Kmdf98File "${stem}" SYS ${size} ${sha}
        ${If} $0 == 1
          StrCpy ${state} "restored"
          Goto stage_done_${stem}
        ${EndIf}
      ${EndIf}
      Delete "${KMDF98_FOLDER}\${stem}.N16"
      IfFileExists "${KMDF98_FOLDER}\${stem}.N16" failed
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
    !insertmacro FlushSetupPath "${KMDF98_FOLDER}\${stem}.N16" failed
  ${EndIf}
  stage_done_${stem}:
!macroend

!macro Kmdf98Place stem size sha state held placed renamefail
  !insertmacro Kmdf98File "${stem}" SYS ${size} ${sha}
  ${If} $0 != 1
    StrCpy $Kmdf98Step "rename ${stem}.SYS"
    ${If} ${FileExists} "${KMDF98_FOLDER}\${stem}.SYS"
      Delete "${KMDF98_FOLDER}\${stem}.O15"
      IfFileExists "${KMDF98_FOLDER}\${stem}.O15" failed
      ClearErrors
      Rename "${KMDF98_FOLDER}\${stem}.SYS" "${KMDF98_FOLDER}\${stem}.O15"
      IfErrors failed
    ${EndIf}
    ${If} ${FileExists} "${KMDF98_FOLDER}\${stem}.O15"
      StrCpy ${state} "held"
    ${EndIf}
    !insertmacro Kmdf98Point ${held}
    !insertmacro Kmdf98FailAt ${renamefail}
    ClearErrors
    Rename "${KMDF98_FOLDER}\${stem}.N16" "${KMDF98_FOLDER}\${stem}.SYS"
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
  ${IfNot} ${FileExists} "${KMDF98_FOLDER}\${stem}.SYS"
  ${AndIf} ${FileExists} "${KMDF98_FOLDER}\${stem}.O15"
    Rename "${KMDF98_FOLDER}\${stem}.O15" "${KMDF98_FOLDER}\${stem}.SYS"
  ${EndIf}
!macroend

!macro Kmdf98Values action
  !insertmacro ${action} Str "${KMDF98_KIT}" "Kmdf98Setup" "installed"
  !insertmacro ${action} Str "${KMDF98_KIT}" "Kmdf98Build" "${KMDF98_BUILD}"
  !insertmacro ${action} Str "${KMDF98_VERSIONS}\1" "Service" "WkWdf01000"
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "WdfLdrSize" ${KMDF98_LDR_SIZE}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "WdfLdrEntryRva" ${KMDF98_LDR_ENTRY}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "WdfLdrImageSize" ${KMDF98_LDR_IMAGE}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "Wdf01000Size" ${KMDF98_LIB_SIZE}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "Wdf01000EntryRva" ${KMDF98_LIB_ENTRY}
  !insertmacro ${action} Dword "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "Wdf01000ImageSize" ${KMDF98_LIB_IMAGE}
  !insertmacro ${action} Sha "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "WdfLdrSha256" "${KMDF98_LDR_SHA}"
  !insertmacro ${action} Sha "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}" "Wdf01000Sha256" "${KMDF98_LIB_SHA}"
  !insertmacro ${action} Str "${KMDF98_CONTROL}" "ActiveBuild" "${KMDF98_BUILD}"
  !insertmacro ${action} Str "${KMDF98_CONTROL}" "Route" "own"
!macroend

Function Kmdf98ReadCreated
  ClearErrors
  ReadRegDWORD $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created"
  ${IfNot} ${Errors}
    ${If} $0 < 0
    ${OrIf} $0 > 3
      StrCpy $0 -1
    ${EndIf}
    Return
  ${EndIf}
  System::Call 'advapi32::RegOpenKeyExA(i ${KMDF98_HROOT_HANDLE}, t "${KMDF98_KIT}", i 0, i 1, *i .r1) i .r0'
  ${If} $0 == 0
    System::Call 'advapi32::RegQueryValueExA(i r1, t "Kmdf98Created", i 0, p 0, p 0, p 0) i .r0'
    System::Call 'advapi32::RegCloseKey(i r1)'
  ${EndIf}
  ${If} $0 == 2
    StrCpy $0 0
  ${Else}
    StrCpy $0 -1
  ${EndIf}
FunctionEnd

Function Kmdf98ValuesOk
  Push "${KMDF98_SERVICE}"
  Call Kmdf98KeyExists
  StrCmp $0 1 +3
    StrCpy $Kmdf98Why "the service key ${KMDF98_SERVICE} is missing"
    Goto failed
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

; KmdfInstall on the 98-family route. $KmdfResult is "" or the failure.
Function Kmdf98Install
  StrCpy $KmdfResult ""
  StrCpy $Kmdf98Why ""
  StrCpy $Kmdf98Step "prepare the KMDF files"
  ReadRegStr $Kmdf98Record ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  Call Kmdf98Check
  ${If} $Kmdf98Error != ""
    ${If} $KmdfExplicit == 1
    ${OrIf} $Kmdf98Record == "installed"
      StrCpy $KmdfResult "The own KMDF for Windows 98 was not installed: $Kmdf98Error"
    ${Else}
      Push "KMDF: the own KMDF for Windows 98 was left out: $Kmdf98Error"
      Call AppendSetupLog
      ; Ticked on the levels page, for example with a WDM level below
      ; 6.00 chosen: say why it was left out. Silent Setup only logs.
      ${IfNot} ${Silent}
        MessageBox MB_OK|MB_ICONINFORMATION "The own KMDF for Windows 98 was left out: $Kmdf98Error Setup goes on with the other chosen components." /SD IDOK
      ${EndIf}
    ${EndIf}
    Return
  ${EndIf}
  ; Another build's record: remove it whole first (section 4).
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build"
  ${If} $Kmdf98Record != ""
  ${AndIf} $0 != "${KMDF98_BUILD}"
    Call Kmdf98Remove
    StrCmp $KmdfResult "" 0 done
    !insertmacro Kmdf98Point 1
  ${EndIf}
  StrCpy $Kmdf98LdrMove ""
  StrCpy $Kmdf98LibMove ""
  StrCpy $Kmdf98Refresh 0
  StrCpy $Kmdf98New 0
  Call Kmdf98ReadCreated
  StrCpy $Kmdf98Made $0
  ${If} $Kmdf98Made < 0
    StrCpy $Kmdf98Made 0
  ${EndIf}
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  ${If} $0 == ""
    StrCpy $Kmdf98New 1
  ${EndIf}
  ${If} $0 == "installed"
    StrCpy $Kmdf98Refresh 1
    !insertmacro Kmdf98File WDFLDR SYS ${KMDF98_LDR_SIZE} ${KMDF98_LDR_SHA}
    ${If} $0 == 1
      !insertmacro Kmdf98File WDF01000 SYS ${KMDF98_LIB_SIZE} ${KMDF98_LIB_SHA}
      ${If} $0 == 1
        Call Kmdf98ValuesOk
        ${If} $0 == 1
          ; These names can survive a cut after the final move.
          IfFileExists "${KMDF98_FOLDER}\WDFLDR.N16" cleanup
          IfFileExists "${KMDF98_FOLDER}\WDF01000.N16" cleanup
          IfFileExists "${KMDF98_FOLDER}\WDFLDR.O15" cleanup
          IfFileExists "${KMDF98_FOLDER}\WDF01000.O15" cleanup
          Return
        ${EndIf}
      ${EndIf}
    ${EndIf}
    StrCpy $Kmdf98Why ""
    Goto files
  ${EndIf}
  ClearErrors
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup" "pending"
  IfErrors failed
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build" "${KMDF98_BUILD}"
  IfErrors failed
  !insertmacro Kmdf98Point 2
  files:
  ClearErrors
  SetOutPath "${KMDF98_FOLDER}"
  IfErrors failed
  !insertmacro Kmdf98Stage "${KMDF98_LOADER}" WDFLDR ${KMDF98_LDR_SIZE} ${KMDF98_LDR_SHA} $Kmdf98LdrMove 10 30 31
  !insertmacro Kmdf98Point 11
  !insertmacro Kmdf98Stage "${KMDF98_LIBRARY}" WDF01000 ${KMDF98_LIB_SIZE} ${KMDF98_LIB_SHA} $Kmdf98LibMove 12 32 33
  !insertmacro Kmdf98Point 13
  !insertmacro Kmdf98Place WDFLDR ${KMDF98_LDR_SIZE} ${KMDF98_LDR_SHA} $Kmdf98LdrMove 14 3 34
  !insertmacro Kmdf98Place WDF01000 ${KMDF98_LIB_SIZE} ${KMDF98_LIB_SHA} $Kmdf98LibMove 15 16 35
  SetOutPath "$INSTDIR"
  StrCpy $Kmdf98Step "register the KMDF build"
  ${If} $Kmdf98Refresh == 1
    Call Kmdf98ValuesOk
    StrCmp $0 1 success
    StrCpy $Kmdf98Why ""
  ${EndIf}
  StrCpy $1 "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}"
  ClearErrors
  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrSize" ${KMDF98_LDR_SIZE}
  WriteRegBin ${KMDF98_HROOT} $1 "WdfLdrSha256" ${KMDF98_LDR_SHA}
  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrEntryRva" ${KMDF98_LDR_ENTRY}
  WriteRegDWORD ${KMDF98_HROOT} $1 "WdfLdrImageSize" ${KMDF98_LDR_IMAGE}
  WriteRegDWORD ${KMDF98_HROOT} $1 "Wdf01000Size" ${KMDF98_LIB_SIZE}
  WriteRegBin ${KMDF98_HROOT} $1 "Wdf01000Sha256" ${KMDF98_LIB_SHA}
  WriteRegDWORD ${KMDF98_HROOT} $1 "Wdf01000EntryRva" ${KMDF98_LIB_ENTRY}
  WriteRegDWORD ${KMDF98_HROOT} $1 "Wdf01000ImageSize" ${KMDF98_LIB_IMAGE}
  IfErrors failed
  !insertmacro Kmdf98Point 4
  Push "${KMDF98_SERVICE}"
  Call Kmdf98KeyExists
  ${If} $0 != 1
    ; The bit before the key: an interruption between them keeps ownership.
    !insertmacro Kmdf98Made ${KMDF98_MADE_SERVICE}
    !insertmacro Kmdf98Point 5
    System::Call 'advapi32::RegCreateKeyA(p ${KMDF98_HROOT_HANDLE}, t "${KMDF98_SERVICE}", *p .r1) i .r0'
    StrCmp $0 0 0 failed
    System::Call 'advapi32::RegCloseKey(p r1)'
  ${EndIf}
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
  ${If} $0 == ""
    !insertmacro Kmdf98Made ${KMDF98_MADE_LIBRARY}
    ClearErrors
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service" "WkWdf01000"
    IfErrors failed
  ${EndIf}
  ClearErrors
  WriteRegDWORD ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created" $Kmdf98Made
  IfErrors failed
  !insertmacro Kmdf98Point 17
  ; The commit: ActiveBuild, then Route last (WKW120 reads both at Device_Init).
  ClearErrors
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild" "${KMDF98_BUILD}"
  IfErrors failed
  !insertmacro Kmdf98Point 6
  !insertmacro Kmdf98FailAt 36
  WriteRegStr ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route" "own"
  IfErrors failed
  !insertmacro Kmdf98Point 7
  ${If} $Kmdf98Refresh == 0
    WriteRegStr ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup" "installed"
    IfErrors failed
  ${EndIf}
  !insertmacro Kmdf98Point 18
  ; Route commits the selection and the kit record marks it installed.
  ; Flush both before reporting success.
  !insertmacro Kmdf98Flush "${KMDF98_KIT}"
  !insertmacro Kmdf98Flush "${KMDF98_SERVICE}"
  !insertmacro Kmdf98Flush "${KMDF98_VERSIONS}\1"
  !insertmacro Kmdf98Flush "${KMDF98_CONTROL}\Builds\${KMDF98_BUILD}"
  !insertmacro Kmdf98Flush "${KMDF98_CONTROL}"
  !insertmacro Kmdf98Tamper
  Call Kmdf98ValuesOk
  StrCmp $0 1 0 failed
  !insertmacro Kmdf98Point 19
  success:
  ${If} $Kmdf98Refresh == 0
  ${OrIf} $Kmdf98LdrMove != ""
  ${OrIf} $Kmdf98LibMove != ""
    SetRebootFlag true
  ${EndIf}
  cleanup:
  Delete "${KMDF98_FOLDER}\WDFLDR.N16"
  Delete "${KMDF98_FOLDER}\WDF01000.N16"
  Delete "${KMDF98_FOLDER}\WDFLDR.O15"
  Delete "${KMDF98_FOLDER}\WDF01000.O15"
  !insertmacro Kmdf98Point 20
  Push "KMDF: own KMDF for Windows 98 installed, build ${KMDF98_BUILD}."
  Call AppendSetupLog
  Goto done
  failed:
    SetOutPath "$INSTDIR"
    ${If} $Kmdf98Why != ""
      Push "KMDF: own KMDF for Windows 98 registration failed: $Kmdf98Why."
      Call AppendSetupLog
    ${EndIf}
    ${If} $Kmdf98New == 0
      ; What is in place was checked against this build and stays; the next
      ; run finishes. Only a file missing between its two renames goes back.
      !insertmacro Kmdf98PutBack WDF01000
      !insertmacro Kmdf98PutBack WDFLDR
      Delete "${KMDF98_FOLDER}\WDFLDR.N16"
      Delete "${KMDF98_FOLDER}\WDF01000.N16"
      StrCpy $KmdfResult "Setup could not refresh RDC's own KMDF for Windows 98. Run Setup again to finish the repair."
      Push "KMDF: the refresh failed at step: $Kmdf98Step."
      Call AppendSetupLog
      Goto done
    ${EndIf}
    Call Kmdf98Remove
    StrCmp $KmdfResult "" 0 notclean
      ${If} $Kmdf98Why != ""
        StrCpy $KmdfResult "Setup could not register the own KMDF for Windows 98 ($Kmdf98Why); what it placed was removed, and no restart is needed for it."
      ${Else}
        StrCpy $KmdfResult "Setup could not install the own KMDF files for Windows 98; what it placed was removed."
      ${EndIf}
      Goto done
    notclean:
    StrCpy $KmdfResult "Setup could not install the own KMDF files for Windows 98, and could not remove all it placed; run Setup /REMOVE-KMDF. $KmdfResult"
  done:
FunctionEnd
!endif

; Record 0146, section 5. $KmdfResult is "" when nothing of the record is
; left, else the reason; the record is kept for a retry.
!macro Kmdf98RemoveFunction prefix
Function ${prefix}Kmdf98Remove
  StrCpy $KmdfResult ""
  Push $1
  Push $2
  Push $3
  ReadRegStr $3 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build"
  StrCmp $3 "" record
  ReadRegDWORD $2 ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created"
  StrCmp $2 "" 0 +2
    StrCpy $2 0
  ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
  ReadRegStr $1 ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild"
  ; Route = own with no ActiveBuild is never written by Setup; it selects
  ; nothing usable, so it goes with the record too.
  ${If} $1 == ""
  ${AndIf} $0 == "own"
    ClearErrors
    DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
    IfErrors selection_kept
  ${EndIf}
  ${If} $1 == $3
    ${If} $0 == "own"
      ClearErrors
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "Route"
      IfErrors selection_kept
      StrCpy $0 ""
    ${EndIf}
    ; An install stopped between ActiveBuild and Route leaves no Route.
    ${If} $0 == ""
      ClearErrors
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_CONTROL}" "ActiveBuild"
      IfErrors selection_kept
    ${EndIf}
  ${EndIf}
  DeleteRegKey ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds\$3"
  IntOp $1 $2 & ${KMDF98_MADE_LIBRARY}
  ${If} $1 != 0
    ReadRegStr $0 ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
    StrCmp $0 "WkWdf01000" 0 +2
      DeleteRegValue ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1" "Service"
  ${EndIf}
  IntOp $1 $2 & ${KMDF98_MADE_SERVICE}
  ${If} $1 != 0
    DeleteRegKey ${KMDF98_HROOT} "${KMDF98_SERVICE}"
  ${EndIf}
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}\Builds"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_VERSIONS}\1"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_VERSIONS}"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}\Kmdf\KmdfLibrary"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}\Kmdf"
  DeleteRegKey /ifempty ${KMDF98_HROOT} "${KMDF98_CONTROL}"
  ; No deletion is left to a restart (section 5, step 3).
  StrCpy $1 "$INSTDIR\KMDF\$3"
  Delete "$1\WDFLDR.SYS"
  Delete "$1\WDF01000.SYS"
  Delete "$1\WDFLDR.N16"
  Delete "$1\WDFLDR.O15"
  Delete "$1\WDF01000.N16"
  Delete "$1\WDF01000.O15"
  IfFileExists "$1\WDFLDR.SYS" locked
  IfFileExists "$1\WDF01000.SYS" locked
  IfFileExists "$1\WDFLDR.N16" locked
  IfFileExists "$1\WDFLDR.O15" locked
  IfFileExists "$1\WDF01000.N16" locked
  IfFileExists "$1\WDF01000.O15" locked
  RMDir "$1"
  RMDir "$INSTDIR\KMDF"
  record:
  ClearErrors
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Created"
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Build"
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "Kmdf98Setup"
  DeleteRegValue ${KMDF98_HROOT} "${KMDF98_KIT}" "KmdfRegistrationMissing"
  Goto done
  locked:
    StrCpy $KmdfResult "${KMDF98_LOCKED}"
    Goto kept
  selection_kept:
    StrCpy $KmdfResult "Setup could not remove the KMDF selection. The files and their record were kept."
  kept:
    Push "KMDF: $KmdfResult"
    Call ${prefix}AppendSetupLog
  done:
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro Kmdf98RemoveFunction ""
!insertmacro Kmdf98RemoveFunction "un."
