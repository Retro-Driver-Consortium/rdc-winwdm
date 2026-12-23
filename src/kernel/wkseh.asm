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

; The offset of the chain's head in FS, which the compiler's __try code names
; (fs:__except_list) and its library defines; an absolute symbol.
global __except_list
__except_list equ 0

; WKW120.SYS imports the system's exception handler and needs only the offset.
%ifndef WK_SEH_OFFSET_ONLY
global _WkSehCallFrame, _WkSehJumpFrame, _WkSehHead, _WkSehSetHead
global __global_unwind2, __abnormal_termination
extern _WkSehLocalUnwindHandler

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

%ifdef WK_SEH_HOST_RAISE
%define WK_SEH_RAISE
%endif
%ifndef WK_SEH_IMPORT
%define WK_SEH_RAISE
%define WK_SEH_UNWIND
%endif

%ifdef WK_SEH_RAISE
; ------------------------------------------------ the dispatcher's part
; (wkseh_disp.c; record 0007, section 4, step 5). WDMHOST.SYS takes the raise
; alone (WK_SEH_HOST_RAISE; record 0185, section 3.3), for NT 3.1 and 3.5:
; the unwinding is the kernel's on every release.
global _WkSehBase, _WkSehCallHandler, _WkRtlRaiseException@4
extern _WkSehRaiseCore
%ifdef WK_SEH_UNWIND
global _WkRtlUnwind@16
extern _WkSehUnwindCore
%endif

CONTEXT_BYTES equ 2cch             ; the DDK's i386 CONTEXT
CX_FLAGS equ 0
CX_GS equ 8ch
CX_FS equ 90h
CX_ES equ 94h
CX_DS equ 98h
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

; WkSehCallHandler(handler, record, frame, context, dispatcher): the
; handler called with the four arguments; ESP is put back from EBP after it,
; so that a handler that pops them (stdcall, as the system's own handlers
; on a Win32 thread's chain are) and one that does not (cdecl, the
; compiler's _except_handler3) both come back right; the registers a C
; caller keeps are kept.
_WkSehCallHandler:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    push dword [ebp+24]
    push dword [ebp+20]
    push dword [ebp+16]
    push dword [ebp+12]
    call [ebp+8]
    lea esp, [ebp-12]
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; The caller's context on this stack, as it will be after the call returns
; (args: the number of argument bytes it pops); EBP this routine's frame.
; Nothing before the PUSHFD changes a flag (LEA, MOV), so the flags are the
; caller's.
%macro CAPTURE 1
    lea esp, [esp-CONTEXT_BYTES]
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
    mov ax, ds
    mov [esp+CX_DS], eax
    mov ax, es
    mov [esp+CX_ES], eax
    mov ax, fs
    mov [esp+CX_FS], eax
    mov ax, gs
    mov [esp+CX_GS], eax
    mov dword [esp+CX_FLAGS], 10007h ; CONTEXT_FULL: control, integer, segments
%endmacro

; RtlRaiseException(record): dispatched with its caller's context; the core
; returns only for a handler that continues execution, which goes on with
; the context sanitised by the core.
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

%ifdef WK_SEH_HOST_RAISE
; WkHostRaiseException(record), what a hosted driver's RtlRaiseException is
; bound to on NT 3.1 and 3.5 (record 0185, section 3.3): the driver's own
; call lands here, and WkRtlRaiseException goes on from it with the caller's
; registers, flags and ESP untouched, so that the context is the driver's.
; Only below DISPATCH_LEVEL, on the stack the PCR names, with room for the
; capture and the dispatch, and with a chain on that stack; anything else
; gets what the host gave before, ExRaiseStatus (WkHostRaiseFallback, with
; the same argument and return address). Until that is known it writes the
; four doublewords below the return address alone.
global _WkHostRaiseException@4
extern _WkHostRaiseFallback@4, _WkSehHostReady
%ifdef WK_SEH_POINTER
extern _WkSehIrqlRoutine
%define IRQL [_WkSehIrqlRoutine]
%else
extern __imp__KeGetCurrentIrql@0
%define IRQL [__imp__KeGetCurrentIrql@0]
%endif
HOST_ROOM equ 1000h
_WkHostRaiseException@4:
    pushfd
    push eax
    push ecx
    push edx
    cmp dword [_WkSehHostReady], byte 0
    je .fallback
    mov eax, [fs:8]                 ; the stack's limit
    add eax, HOST_ROOM
    jc .fallback
    cmp esp, eax
    jb .fallback
    mov eax, [fs:4]                 ; and its base
    cmp esp, eax
    jae .fallback
    mov ecx, [fs:0]
    cmp ecx, byte -1
    je .level
    cmp ecx, esp
    jb .fallback
    add ecx, byte 8
    cmp ecx, eax
    ja .fallback
.level:
    call IRQL                       ; keeps EBX, ESI, EDI and EBP
    cmp al, 2
    jae .fallback
    pop edx
    pop ecx
    pop eax
    popfd
    jmp _WkRtlRaiseException@4
.fallback:
    pop edx
    pop ecx
    pop eax
    popfd
    jmp _WkHostRaiseFallback@4
%endif

%ifdef WK_SEH_UNWIND
; RtlUnwind(target, targetIp, record, returnValue): the x86 contract, the
; target address not used; returns to its caller with the return value.
_WkRtlUnwind@16:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
    CAPTURE 16
    mov eax, [ebp+20]               ; the context's EAX is the return value,
    mov [esp+CX_EAX], eax           ; as the unwind handlers are to see it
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

%endif

; WkSehContinue(context): the VMM has already returned to the range stub.
; Resume in the same CS and SS, with the same restore as RtlRaiseException.
global _WkSehContinue
_WkSehContinue:
    mov ebx, [esp+4]

; Put EBX, EAX, EIP, CS and EFLAGS below the target ESP. Same-privilege
; IRETD pops only EIP, CS and EFLAGS and arms TF for the resumed instruction
; (Intel SDM Vol. 2 IRET, Vol. 3 Single-Step Exception). CS is WINWDM's
; saved selector. As in NT's kernel continue, the flags mask clears RF;
; both capture paths also omit RF in the saved flags used without control.
; With ESP unchanged, the first write is at context+2bch for the fault
; entry (FX_BYTES=2cch plus the stub's range word), or context+2c4h
; for RtlRaiseException (CAPTURE 4: 2cch plus saved EBP, return and argument).
; ESP cannot be lowered, so neither write range overlaps the fields still
; read (at or below CX_ESP=0c4h). Load DS last and then switch ESP.
continue_context:
    mov ecx, [ebx+CX_ESP]
    sub ecx, 20
    mov eax, [ebx+CX_EBX]
    mov [ecx], eax
    mov eax, [ebx+CX_EAX]
    mov [ecx+4], eax
    mov eax, [ebx+CX_EIP]
    mov [ecx+8], eax
    mov eax, [ebx+CX_CS]
    mov [ecx+12], eax
    mov eax, [ebx+CX_EFLAGS]
    mov [ecx+16], eax
    mov edi, [ebx+CX_EDI]
    mov esi, [ebx+CX_ESI]
    mov edx, [ebx+CX_EDX]
    mov ebp, [ebx+CX_EBP]
    mov es, [ebx+CX_ES]
    mov fs, [ebx+CX_FS]
    mov gs, [ebx+CX_GS]
    mov eax, [ebx+CX_ECX]
    mov ds, [ebx+CX_DS]
    mov esp, ecx
    mov ecx, eax
    pop ebx
    pop eax
    iretd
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
%endif
