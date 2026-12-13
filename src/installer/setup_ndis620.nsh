; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

; Instantiate the NT placement transaction for the routed image. DESKTOP
; retains the source entry point used by its route A fault fixtures.
; The caller supplies ARP, NDIS620_FINAL_DIR, NDIS620_FINAL, NDIS620_STAGED,
; NDIS620_AWAY, NDIS620_PAYLOAD_ID and the Wkn6Payloads table.
; Check only literal paths, using the record fields already queried by the
; caller. The pending staged copy proves the move has yet to happen.
!macro Wkn6CheckPaths prefix blocked
  Call ${prefix}Ndis620IdForm
  StrCpy $9 $R0
  ${If} $R5 != ""
    StrCmp $9 1 0 ${blocked}
    ${If} $R5 == 1
    ${OrIf} $R5 == 4
      StrCmp $R7 "${NDIS620_STAGED}" 0 ${blocked}
    ${ElseIf} $R5 == 3
      StrCmp $R4 "${NDIS620_AWAY}" 0 ${blocked}
    ${ElseIf} $R5 != 2
      Goto ${blocked}
    ${EndIf}
  ${ElseIf} $R6 != ""
    StrCmp $9 1 0 ${blocked}
  ${EndIf}
  ${If} $R7 != ""
    StrCmp $R7 "${NDIS620_STAGED}" 0 ${blocked}
    StrCmp $9 1 0 ${blocked}
  ${EndIf}
  ${If} $R4 != ""
    StrCmp $R4 "${NDIS620_AWAY}" 0 ${blocked}
    StrCmp $9 1 0 ${blocked}
  ${EndIf}

  StrCpy $R0 "${NDIS620_AWAY}"
  Call ${prefix}Ndis620Identity
  ${If} $R1 != ""
    StrCmp $9 1 0 ${blocked}
    StrCmp $R5 3 0 ${blocked}
    StrCmp $R4 $R0 0 ${blocked}
    StrCmp $R1 $R6 0 ${blocked}
    ; Recovery must be able to move the parked layer back without replacing.
    StrCpy $R0 $Ndis620File
    Call ${prefix}Ndis620Absent
    StrCmp $R1 1 0 ${blocked}
  ${EndIf}

  StrCpy $R0 "${NDIS620_STAGED}"
  Call ${prefix}Ndis620Identity
  StrCpy $8 $R1
  StrCmp $8 "?" ${blocked}
  ${If} $8 != ""
    StrCmp $9 1 0 ${blocked}
    StrCmp $R7 $R0 0 ${blocked}
    StrCmp $R5 4 wkn6_stage_known
    StrCmp $R5 1 +2
      StrCmp $R5 2 0 ${blocked}
    StrCmp $8 $R6 0 ${blocked}
  ${EndIf}
  wkn6_stage_known:
  StrCpy $R0 $Ndis620File
  Call ${prefix}Ndis620Identity
  StrCmp $R1 "" wkn6_checked
  StrCmp $9 1 0 ${blocked}
  StrCmp $R1 $R6 0 ${blocked}
  StrCmp $R5 2 wkn6_checked
  ${If} $R5 == 3
    StrCmp $R4 "${NDIS620_AWAY}" wkn6_checked ${blocked}
  ${EndIf}
  StrCmp $R5 1 0 ${blocked}
  StrCmp $R7 "${NDIS620_STAGED}" 0 ${blocked}
  ; The intact staged copy proves the move has not happened.
  StrCmp $8 "" 0 ${blocked}
  wkn6_checked:
!macroend

!define NDIS620_TRANSACTION_ONLY
!include "desktop.nsi"
!undef NDIS620_TRANSACTION_ONLY
