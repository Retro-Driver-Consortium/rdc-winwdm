; WhStreamProbeAndLock(Mdl, AccessMode, Operation): the kernel's
; MmProbeAndLockPages for this project's STREAM.SYS, called under an
; exception frame of its own, so that a buffer the kernel raises for returns
; with the MDL not locked, as WINWDM.386's MmProbeAndLockPages returns, and
; the class's check of MDL_PAGES_LOCKED is the same on both backends (design
; record 0033, section 3.10, question 348). hload.c links an image's import
; to it as hpure.h's WhStreamLockImage says; every other image keeps the
; kernel's routine.
;
; The frame and all that resuming needs are on the calling thread's own
; stack, one per call, so that any number of threads may be in it at once.
; The registration (the layout every i386 NT handler chain has: the next
; record, then the handler) is put at FS:[0] on entry and taken off on both
; ways out, the chain then as it was. Its handler, for an exception raised
; beneath it, unwinds the frames between the raise and its own by the
; kernel's RtlUnwind, with no exception record, as a compiler's __except
; unwinds, so that the kernel's own handlers below run as they would there;
; then resumes in the routine with ESP at the registration and the routine's
; EBP. An exception it is being unwound through (EXCEPTION_UNWINDING,
; EXCEPTION_EXIT_UNWIND), or one dispatched to it while it is itself running
; a handler's work (EXCEPTION_NESTED_CALL), it passes on.
;
; The kernel's routine and RtlUnwind are WDMHOST.SYS's imports; the build
; host's Win32 test (qa/strlock_w32.c) sets pointers in their place
; (WK_STRLOCK_POINTER).
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

global _WhStreamProbeAndLock@12
extern _WhStreamLockFailed@8

%ifdef WK_STRLOCK_POINTER
extern _WhStrLockProbeRoutine, _WhStrLockUnwindRoutine
%define PROBE [_WhStrLockProbeRoutine]
%define UNWIND [_WhStrLockUnwindRoutine]
%else
extern __imp__MmProbeAndLockPages@12, __imp__RtlUnwind@16
%define PROBE [__imp__MmProbeAndLockPages@12]
%define UNWIND [__imp__RtlUnwind@16]
%endif

; The registration, from ESP while the kernel's routine runs.
R_NEXT   equ 0
R_HANDLE equ 4
R_EBP    equ 8                      ; the routine's EBP
R_CAUGHT equ 12                     ; nonzero once the handler took a raise
R_CODE   equ 16                     ; its exception code
R_SIZE   equ 20

; The flags of an exception record (ntddk.h's EXCEPTION_UNWINDING,
; EXCEPTION_EXIT_UNWIND, EXCEPTION_NESTED_CALL) and the handler's answer
; ExceptionContinueSearch.
PASS_ON  equ 2h | 4h | 10h
CONTINUE_SEARCH equ 1

_WhStreamProbeAndLock@12:
    push ebp
    mov ebp, esp                    ; [ebp+8] Mdl, [ebp+12] AccessMode, [ebp+16] Operation
    push ebx
    push esi
    push edi
    push dword 0                    ; R_CODE
    push dword 0                    ; R_CAUGHT
    push ebp                        ; R_EBP
    push dword handler              ; R_HANDLE
    push dword [fs:0]               ; R_NEXT
    mov [fs:0], esp
    push dword [ebp+16]
    push dword [ebp+12]
    push dword [ebp+8]
    call PROBE                      ; stdcall: returns with ESP at the registration
resume:
    cld
    mov eax, [esp+R_NEXT]
    mov [fs:0], eax                 ; the chain as on entry
    cmp dword [esp+R_CAUGHT], 0
    je .out
    push dword [esp+R_CODE]
    push dword [ebp+8]
    call _WhStreamLockFailed@8
.out:
    add esp, R_SIZE
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret 12

; handler(ExceptionRecord, EstablisherFrame, ContextRecord, DispatcherContext),
; cdecl, as the system calls a frame's handler; named for the Win32 test.
%ifdef WK_STRLOCK_POINTER
global _WhStrLockHandler
_WhStrLockHandler:
%endif
handler:
    mov eax, [esp+4]
    test dword [eax+4], PASS_ON     ; ExceptionFlags
    jnz .search
    mov edx, [esp+8]                ; this call's registration
    mov ecx, [eax]                  ; ExceptionCode
    mov dword [edx+R_CAUGHT], 1
    mov [edx+R_CODE], ecx
    push dword 0                    ; ReturnValue
    push dword 0                    ; ExceptionRecord: RtlUnwind's own
    push dword .back                ; TargetIp
    push edx                        ; TargetFrame: frames above it are taken off
    call UNWIND
.back:
    ; RtlUnwind returns with ESP as after the call: the arguments still above
    ; the return address. The chain's head is now the registration.
    mov esp, [esp+8]
    mov ebp, [esp+R_EBP]
    jmp resume
.search:
    mov eax, CONTINUE_SEARCH
    ret
