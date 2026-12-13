; Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
; SPDX-License-Identifier: GPL-2.0-or-later
; The optional RDCCNG.SYS companion of the Route A NDIS 6.20 layer.

!macro Ndis620CngFunctions prefix
; One field in the layer record: S reserves the stage, P records the
; flushed copy before its move, I records placement, R reserves removal.
Function ${prefix}Ndis620CngRead
  Push $2
  Push $3
  Push $4
  Push $5
  Push $6
  Push $7
  !insertmacro Ndis620ReadValue Str $R6 "${ARP}" "Ndis620Cng" invalid
  StrCpy $R5 ""
  StrCmp $R6 "" valid
  StrCpy $R5 $R6 1
  StrCpy $R0 $R6 1 1
  StrCmp $R0 ":" 0 invalid
  StrCpy $R6 $R6 "" 2
  Call ${prefix}Ndis620IdForm
  StrCmp $R0 1 0 invalid
  StrCmpS $R5 S valid
  StrCmpS $R5 P valid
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

; The layer is gone or was never moved. Keep the receipt until the
; companion is gone too. On 95 delete it at the private name.
Function ${prefix}Ndis620CngRemove
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Push $R7
  Call ${prefix}Ndis620CngRead
  IfErrors failed
  StrCmp $R5 "" done
  StrCpy $R7 "$Ndis620Folder\RDCCNG.NEW"
  StrCmp $R5 P 0 staged
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "" final
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 forget
  ; Before deleting the stage, stop the record claiming the final path.
  WriteRegStr HKLM "${ARP}" "Ndis620Cng" "S:$R6"
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
  StrCpy $R5 S
  staged:
  StrCmp $R5 S 0 final
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 take forget
  final:
  StrCpy $R7 "$Ndis620Folder\RDCCNG.OLD"
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "" check_final
  StrCmp $R5 R 0 failed
  StrCmp $R1 $R6 take failed
  check_final:
  StrCpy $R0 "$Ndis620Folder\RDCCNG.SYS"
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 forget
  WriteRegStr HKLM "${ARP}" "Ndis620Cng" "R:$R6"
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
  Rename "$Ndis620Folder\RDCCNG.SYS" "$R7"
  IfErrors failed
  take:
  StrCpy $Ndis620TakeFile $R7
  StrCpy $Ndis620TakeId $R6
  StrCpy $Ndis620TakeRecord 2
  Call ${prefix}Ndis620Take
  StrCmp $Ndis620Taken "gone" forget
  ; If the file changed during the rename, put it back without replacing.
  StrCmp $Ndis620Taken "none" 0 failed
  StrCmp $R5 S forget
  StrCpy $R0 $R7
  Call ${prefix}Ndis620Absent
  StrCmp $R1 1 forget
  Rename "$R7" "$Ndis620Folder\RDCCNG.SYS"
  IfErrors failed
  forget:
  !insertmacro DeleteKitValue "${ARP}" "Ndis620Cng" failed
  done:
  ClearErrors
  Goto exit
  failed:
  SetErrors
  exit:
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
FunctionEnd
!macroend

!macro Ndis620CngSetup payload
; Checks the system's own provider before consulting the companion paths.
; $R1 is 1 for absence, 0 for presence or ? when uncertain.
Function Ndis620NativeCng
  Push $R0
  ${If} ${IsNT}
    StrCpy $R0 "$SYSDIR\drivers\CNG.SYS"
    Call Ndis620Absent
  ${Else}
    StrCpy $R0 "$SYSDIR\CNG.SYS"
    Call Ndis620Absent
    ${If} $R1 == 1
      StrCpy $R0 "$Ndis620Folder\CNG.SYS"
      Call Ndis620Absent
    ${EndIf}
  ${EndIf}
  Pop $R0
FunctionEnd

; A pending stage still at its name means the final file is foreign.
Function Ndis620CngPreflight
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Call Ndis620NativeCng
  StrCmp $R1 0 done
  StrCmp $R1 1 0 failed
  Call Ndis620CngRead
  IfErrors failed
  StrCpy $R0 "$Ndis620Folder\RDCCNG.OLD"
  Call Ndis620Absent
  StrCmp $R1 1 stage
  StrCmp $R1 0 0 failed
  StrCmp $R5 R 0 failed
  stage:
  StrCpy $R0 "$Ndis620Folder\RDCCNG.NEW"
  Call Ndis620Identity
  StrCmp $R1 "" final
  StrCmp $R1 "?" failed
  StrCmp $R1 $R6 0 failed
  StrCmp $R5 S final
  StrCmp $R5 P 0 failed
  StrCpy $R5 S
  final:
  StrCpy $R0 "$Ndis620Folder\RDCCNG.SYS"
  Call Ndis620Identity
  StrCmp $R1 "" done
  StrCmp $R1 $R6 0 collision
  StrCmp $R5 I done
  StrCmp $R5 P done
  StrCmp $R5 R done
  collision:
  ; Draft wording for the maintainers.
  MessageBox MB_OK|MB_ICONSTOP "RDCCNG.SYS is already at $R0. NDIS 6.20 was not installed. Remove that file, or choose NDIS 5.0 or 5.1." /SD IDOK
  failed:
  SetErrors
  Goto exit
  done:
  ClearErrors
  exit:
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
FunctionEnd

; Flush the companion before the layer moves. Applying 6.20 again to
; an older layer-only installation also reaches this function.
Function Ndis620CngApply
  Push $R0
  Push $R1
  Push $R5
  Push $R6
  Push $R7
  Call Ndis620CngPreflight
  IfErrors failed
  Call Ndis620NativeCng
  StrCmp $R1 0 done
  StrCmp $R1 1 0 failed
  Call Ndis620CngRead
  IfErrors failed
  StrCpy $R7 "$Ndis620Folder\RDCCNG.NEW"
  StrCpy $R0 "$Ndis620Folder\RDCCNG.SYS"
  Call Ndis620Identity
  StrCmp $R1 "" check_stage
  StrCmp $R1 $R6 0 failed
  StrCmp $R5 I done
  StrCmp $R5 P placed
  StrCmp $R5 R prepare failed
  check_stage:
  StrCmp $R5 S resume
  StrCmp $R5 P 0 prepare
  resume:
  StrCpy $R0 $R7
  Call Ndis620Identity
  StrCmp $R1 "" prepare
  StrCmp $R1 $R6 0 failed
  ; Resume this build's flushed stage. An older build is disposed of
  ; by its receipt before extracting the current payload.
  StrCmp $R6 "${NDIS620_CNG_ID}" 0 prepare
  ${If} $Ndis620Started == ""
    StrCpy $Ndis620Started "companion"
  ${EndIf}
  Goto flush_stage
  prepare:
  Call Ndis620CngRemove
  IfErrors failed
  StrCpy $R0 $R7
  Call Ndis620Absent
  StrCmp $R1 1 0 failed
  ${If} $Ndis620Started == ""
    StrCpy $Ndis620Started "companion"
  ${EndIf}
  WriteRegStr HKLM "${ARP}" "Ndis620Cng" "S:${NDIS620_CNG_ID}"
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
  SetOverwrite off
  File "/oname=$R7" "${payload}"
  SetOverwrite lastused
  IfErrors failed
  StrCpy $R0 $R7
  Call Ndis620Identity
  StrCmp $R1 "${NDIS620_CNG_ID}" 0 failed
  flush_stage:
  !insertmacro Ndis620FlushFile $R7
  IfErrors failed
  WriteRegStr HKLM "${ARP}" "Ndis620Cng" "P:${NDIS620_CNG_ID}"
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
  Rename "$R7" "$Ndis620Folder\RDCCNG.SYS"
  IfErrors failed
  StrCpy $R0 "$Ndis620Folder\RDCCNG.SYS"
  Call Ndis620Identity
  StrCmp $R1 "${NDIS620_CNG_ID}" 0 failed
  StrCpy $R6 "${NDIS620_CNG_ID}"
  placed:
  !insertmacro Ndis620FlushFile "$Ndis620Folder\RDCCNG.SYS"
  IfErrors failed
  WriteRegStr HKLM "${ARP}" "Ndis620Cng" "I:$R6"
  IfErrors failed
  !insertmacro Ndis620FlushRecord
  IfErrors failed
  done:
  ClearErrors
  Goto exit
  failed:
  SetErrors
  exit:
  Pop $R7
  Pop $R6
  Pop $R5
  Pop $R1
  Pop $R0
FunctionEnd
!macroend
