; The Windows 3.x platform's thunks to VMM 3.x (design record 0009, sections
; 3.2 and 3.4). Every service here is in the Windows 3.0 DDK's VMM table, with
; the number it keeps in later tables.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

extern _WkIrqDispatchByHandle
global _WkVmm31ProfileFirst, _WkVmm31ProfileNext, _WkVpicdHardwareThunk31

; WkVmm31ProfileFirst(section, key): Get_Profile_String, ESI the section, EDI
; the entry name, EDX the default (none); the value in EDX, carry set when
; there is none.
_WkVmm31ProfileFirst:
    push esi
    push edi
    mov esi, [esp+12]
    mov edi, [esp+16]
    xor edx, edx
    int 20h
    dd 000100B3h                    ; Get_Profile_String
    mov eax, edx
    jnc .done
    xor eax, eax
.done:
    pop edi
    pop esi
    ret

; WkVmm31ProfileNext(previous, key): Get_Next_Profile_String, EDX the value
; given before, EDI the entry name; the next value in EDX, carry set when
; there is none.
_WkVmm31ProfileNext:
    push edi
    mov edx, [esp+8]
    mov edi, [esp+12]
    int 20h
    dd 000100B4h                    ; Get_Next_Profile_String
    mov eax, edx
    jnc .done
    xor eax, eax
.done:
    pop edi
    ret

; VPICD 3.x's hardware interrupt handler: EAX the IRQ handle, EBX the VM.
; Carry clear when a hosted ISR took the interrupt, set to pass it on, as
; WkVpicdHardwareThunk answers.
_WkVpicdHardwareThunk31:
    sub esp, 4
    pushad
    cld
    push eax
    call _WkIrqDispatchByHandle
    add esp, 4
    mov [esp+32], eax
    popad
    cmp dword [esp], 0
    lea esp, [esp+4]                ; keeps the flags of the compare
    je .not_ours
    clc
    ret
.not_ours:
    stc
    ret
