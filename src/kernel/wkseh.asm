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

%ifndef WK_SEH_IMPORT
; ------------------------------------------------ the dispatcher's part
; (wkseh_disp.c; record 0007, section 4, step 5): not in WDMHOST.SYS, where
; the kernel raises and unwinds.
global _WkSehBase, _WkRtlRaiseException@4, _WkRtlUnwind@16
extern _WkSehRaiseCore, _WkSehUnwindCore

CONTEXT_BYTES equ 2cch             ; the DDK's i386 CONTEXT
CX_FLAGS equ 0
CX_EDI equ 9ch
CX_ESI equ 0a0h
CX_EBX equ 0a4h
CX_EDX equ 0a8h
CX_ECX equ 0ach
CX_EAX equ 0b0h
CX_EBP equ 0b4h
CX_EIP equ 0b8h
CX_CS equ 0bch
CX_EFLAGS equ 0c0h
CX_ESP equ 0c4h
CX_SS equ 0c8h

_WkSehBase:
    mov eax, [fs:4]
    ret

; The caller's context on this stack, as it will be after the call returns
; (args: the number of argument bytes it pops); EBP this routine's frame.
%macro CAPTURE 1
    sub esp, CONTEXT_BYTES
    mov [esp+CX_EAX], eax
    mov [esp+CX_ECX], ecx
    mov [esp+CX_EDX], edx
    mov [esp+CX_EBX], ebx
    mov [esp+CX_ESI], esi
    mov [esp+CX_EDI], edi
    mov eax, [ebp]
    mov [esp+CX_EBP], eax
    mov eax, [ebp+4]
    mov [esp+CX_EIP], eax
    lea eax, [ebp+8+%1]
    mov [esp+CX_ESP], eax
    pushfd
    pop eax
    mov [esp+CX_EFLAGS], eax
    xor eax, eax
    mov ax, cs
    mov [esp+CX_CS], eax
    mov ax, ss
    mov [esp+CX_SS], eax
    mov dword [esp+CX_FLAGS], 10007h ; CONTEXT_FULL
%endmacro

; RtlRaiseException(record): dispatched with its caller's context; the core
; returns only for a handler that continues execution, which goes on with
; the context as the handlers left it.
_WkRtlRaiseException@4:
    push ebp
    mov ebp, esp
    CAPTURE 4
    mov eax, esp
    push eax
    push dword [ebp+8]
    call _WkSehRaiseCore
    add esp, 8
    mov ebx, esp
    jmp continue_context

; RtlUnwind(target, targetIp, record, returnValue): the x86 contract, the
; target address not used; returns to its caller with the return value.
_WkRtlUnwind@16:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    CAPTURE 16
    mov eax, esp
    push eax
    push dword [ebp+16]
    push dword [ebp+8]
    call _WkSehUnwindCore
    add esp, 12 + CONTEXT_BYTES
    pop edi
    pop esi
    pop ebx
    mov eax, [ebp+20]
    pop ebp
    ret 16

; Goes on with the context at EBX: EAX, EFLAGS and EIP put below its ESP
; first, so that the last three registers come off the target stack.
continue_context:
    mov ecx, [ebx+CX_ESP]
    sub ecx, 12
    mov eax, [ebx+CX_EAX]
    mov [ecx], eax
    mov eax, [ebx+CX_EFLAGS]
    mov [ecx+4], eax
    mov eax, [ebx+CX_EIP]
    mov [ecx+8], eax
    mov edi, [ebx+CX_EDI]
    mov esi, [ebx+CX_ESI]
    mov edx, [ebx+CX_EDX]
    mov ebp, [ebx+CX_EBP]
    mov eax, [ebx+CX_ECX]
    mov esp, ecx
    mov ecx, eax
    mov ebx, [ebx+CX_EBX]
    pop eax
    popfd
    ret
%endif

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
