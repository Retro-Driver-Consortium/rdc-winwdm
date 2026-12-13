; The system worker's routine for the portable work items of an adopting
; stub on x64 (record 0088): wk600nt.c, workEntry, says why it ends in a jump
; to the kernel's dereference rather than a return into the stub.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

EXTERN Wk600RunWorkItem:PROC
EXTERN Wk600NtDereference:QWORD

.code
Wk600NtWorkEntryX64 PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    call Wk600RunWorkItem
    mov rcx, rax
    add rsp, 28h
    jmp qword ptr [Wk600NtDereference]
Wk600NtWorkEntryX64 ENDP
END
