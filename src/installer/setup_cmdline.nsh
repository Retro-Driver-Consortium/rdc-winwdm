; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
;
; The one place DESKTOP Setup turns its command line into text a switch
; reader may search: SwitchLine leaves in $0 the parameters with the quotes
; dropped. A quoted stretch that holds a space or a tab (a value with several
; words, such as /OTHER="notes /WDM120 more") is replaced by underscores, so a
; switch name inside it can never be read as a switch; a quoted stretch
; without one ("1.20", "/WDM120") keeps its text, as the level reader always
; took it. An unbalanced quote makes the rest of the line the stretch.
; The KMDF switches, whose values are needed as typed, are read by
; ReadKmdfSwitches in setup_kmdf.nsh from the same quote rule.

Function SwitchLine
  Push $R6
  Push $R7
  Push $R8
  Push $R9
  ${GetParameters} $0
  StrCpy $R7 ""
  StrCpy $R6 ""
  StrCpy $R9 0
  switch_next:
    StrCpy $R8 $0 1
    StrCpy $0 $0 "" 1
    StrCmp $R8 "" switch_end
    StrCmp $R8 '"' switch_flip
    StrCmp $R9 1 switch_in
    StrCpy $R7 "$R7$R8"
    Goto switch_next
  switch_in:
    StrCpy $R6 "$R6$R8"
    Goto switch_next
  switch_flip:
    IntOp $R9 $R9 ^ 1
    ; A quote closed: the stretch goes in as it is or hidden.
    StrCmp $R9 0 0 switch_next
    Call SwitchLineStretch
    Goto switch_next
  switch_end:
  StrCmp $R9 1 0 switch_done
    Call SwitchLineStretch
  switch_done:
  StrCpy $0 $R7
  Pop $R9
  Pop $R8
  Pop $R7
  Pop $R6
FunctionEnd

; Appends the quoted stretch in $R6 to $R7 (hidden when it holds a blank).
Function SwitchLineStretch
  Push $R5
  Push $R4
  StrCpy $R5 $R6
  StrCpy $R4 0
  stretch_scan:
    StrCmp $R5 "" stretch_decide
    StrCpy $R8 $R5 1
    StrCpy $R5 $R5 "" 1
    StrCmp $R8 " " stretch_blank
    StrCmp $R8 "$\t" stretch_blank
    Goto stretch_scan
  stretch_blank:
    StrCpy $R4 1
  stretch_decide:
  StrCmp $R4 1 stretch_hide
    StrCpy $R7 "$R7$R6"
    Goto stretch_done
  stretch_hide:
    StrLen $R5 $R6
    stretch_fill:
      StrCmp $R5 0 stretch_done
      StrCpy $R7 "$R7_"
      IntOp $R5 $R5 - 1
      Goto stretch_fill
  stretch_done:
  StrCpy $R6 ""
  Pop $R4
  Pop $R5
FunctionEnd
