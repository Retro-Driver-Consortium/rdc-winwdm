; Structured exceptions: what needs a register (design record 0007, sections
; 4 and 4a; wkseh.c holds the rest). FS:[0] is the chain's head: the
; kernel's on NT, the thread's own in a Win32 program, WINWDM's segment on
; the VMM backend.
;
; _global_unwind2 unwinds every frame below a routine's registration through
; RtlUnwind, which continues at the address given it with the registers it
; was called with: the kernel's import in WDMHOST.SYS (WK_SEH_IMPORT), a
; pointer the build host's Win32 test sets (WK_SEH_POINTER), else WINWDM's
; own (WkRtlUnwind, wkseh_disp.c).
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

global _WkSehCallFrame, _WkSehJumpFrame, _WkSehHead, _WkSehSetHead
global __global_unwind2, __abnormal_termination, __except_list
extern _WkSehLocalUnwindHandler

; The offset of the chain's head in FS, which the compiler's __try code names
; (fs:__except_list) and its library defines; an absolute symbol.
__except_list equ 0

%ifdef WK_SEH_IMPORT
extern __imp__RtlUnwind@16
%define UNWIND [__imp__RtlUnwind@16]
%elifdef WK_SEH_POINTER
extern _WkSehUnwindRoutine
%define UNWIND [_WkSehUnwindRoutine]
%else
extern _WkRtlUnwind@16
%define UNWIND _WkRtlUnwind@16
%endif

; WkSehCallFrame(routine, ebp): a filter or a termination handler, which the
; compiler writes as code of its routine reached with that routine's EBP;
; the registers a C caller keeps are kept across it.
_WkSehCallFrame:
    push ebp
    push ebx
    push esi
    push edi
    mov eax, [esp+20]
    mov ebp, [esp+24]
    call eax
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; WkSehJumpFrame(routine, ebp): an __except block, entered with its
; routine's EBP; its code loads ESP from the frame. Does not return.
_WkSehJumpFrame:
    mov eax, [esp+4]
    mov ebp, [esp+8]
    jmp eax

_WkSehHead:
    mov eax, [fs:0]
    ret

_WkSehSetHead:
    mov eax, [esp+4]
    mov [fs:0], eax
    ret

; _global_unwind2(registration): RtlUnwind(registration, back, 0, 0); the
; unwind continues at back with ESP as after the call.
__global_unwind2:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    push ebp
    push dword 0                    ; ReturnValue
    push dword 0                    ; ExceptionRecord
    push dword .back                ; TargetIp
    push dword [ebp+8]              ; TargetFrame
    call UNWIND
.back:
    pop ebp
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret

; _abnormal_termination(): nonzero inside a termination handler that an
; unwind runs (_local_unwind2's frame at the head, unwinding the routine of
; the caller's EBP), zero on the normal path out of the __try.
__abnormal_termination:
    xor eax, eax
    mov ecx, [fs:0]
    cmp ecx, -1
    je .done
    cmp dword [ecx+4], _WkSehLocalUnwindHandler
    jne .done
    mov ecx, [ecx+8]                ; WK_SEH_LOCAL's Unwound
    add ecx, 16                     ; its routine's EBP
    cmp ecx, ebp
    jne .done
    inc eax
.done:
    ret
