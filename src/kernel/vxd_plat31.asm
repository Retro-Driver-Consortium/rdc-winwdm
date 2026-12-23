; The Windows 3.x platform's thunks to VMM 3.x (design record 0009, sections
; 3.2 and 3.4). Every service here is in the Windows 3.0 DDK's VMM table, with
; the number it keeps in later tables.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

%include "kernel/vxd_fpgate.inc"

extern _WkIrqDispatchByHandle
global _WkVmm31ProfileFirst, _WkVmm31ProfileNext, _WkVpicdHardwareThunk31
global _WkDos31Int21, _WkVmm31GlobalV86

; WkVmm31ProfileFirst(section, key): Get_Profile_String, ESI the section, EDI
; the entry name, EDX the default (none); the value in EDX, carry set when
; there is none.
_WkVmm31ProfileFirst:
    push esi
    push edi
    mov esi, [esp+12]
    mov edi, [esp+16]
    xor edx, edx
    FPGATE 000100B3h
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
    FPGATE 000100B4h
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

; WkVmm31GlobalV86(bytes, flags): _Allocate_Global_V86_Data_Area, a C-style
; service (its arguments on the stack); the linear address in EAX, 0 when
; none.
_WkVmm31GlobalV86:
    push dword [esp+8]              ; flags
    push dword [esp+8]              ; bytes
    FPGATE 000100A8h
    int 20h
    dd 000100A8h                    ; _Allocate_Global_V86_Data_Area
    add esp, 8
    ret

; The client register structure of VMM.INC (Windows 3.0 DDK), its size and
; the fields used; CB_Client_Pointer in the VM's control block.
CLIENT_SIZE   equ 6Ch
CLIENT_EBX    equ 10h
CLIENT_EDX    equ 14h
CLIENT_ECX    equ 18h
CLIENT_EAX    equ 1Ch
CLIENT_EFLAGS equ 2Ch
CLIENT_DS     equ 3Ch
CB_CLIENT     equ 08h
PDB_USER_STACK equ 2Eh              ; PDB.INC

; WkDos31Int21(registers): one int 21h in the current VM (the System VM at
; Init_Complete) by nested V86 execution, as PAGESWAP of the Windows 3.0
; DDK calls MS-DOS: the current PSP read with 51h and its saved user stack
; put back after the call. Returns the client's carry.
_WkDos31Int21:
    push ebp
    push ebx
    push esi
    push edi
    FPGATE 00010001h
    int 20h
    dd 00010001h                    ; Get_Cur_VM_Handle: EBX
    mov ebp, [ebx+CB_CLIENT]
    sub esp, CLIENT_SIZE            ; Push_Client_State
    mov edi, esp
    FPGATE 0001008Dh
    int 20h
    dd 0001008Dh                    ; Save_Client_State: EDI the buffer
    FPGATE 00010082h
    int 20h
    dd 00010082h                    ; Begin_Nest_V86_Exec
    mov dword [ebp+CLIENT_EAX], 5100h
    mov eax, 21h
    FPGATE 00010084h
    int 20h
    dd 00010084h                    ; Exec_Int
    movzx eax, word [ebp+CLIENT_EBX]
    shl eax, 4                      ; the PSP's linear address
    push eax
    push dword [eax+PDB_USER_STACK]
    mov esi, [esp+CLIENT_SIZE+28]   ; registers (8 pushed, the state, 4 saved, the return)
    mov eax, [esi]
    mov [ebp+CLIENT_EAX], eax
    mov eax, [esi+4]
    mov [ebp+CLIENT_EBX], eax
    mov eax, [esi+8]
    mov [ebp+CLIENT_ECX], eax
    mov eax, [esi+12]
    mov [ebp+CLIENT_EDX], eax
    mov eax, [esi+16]
    mov [ebp+CLIENT_DS], ax
    mov eax, 21h
    FPGATE 00010084h
    int 20h
    dd 00010084h                    ; Exec_Int
    mov esi, [esp+CLIENT_SIZE+28]
    mov eax, [ebp+CLIENT_EAX]
    mov [esi], eax
    mov eax, [ebp+CLIENT_EBX]
    mov [esi+4], eax
    mov eax, [ebp+CLIENT_ECX]
    mov [esi+8], eax
    mov eax, [ebp+CLIENT_EDX]
    mov [esi+12], eax
    mov edi, [ebp+CLIENT_EFLAGS]
    and edi, 1                      ; CF
    pop edx                         ; the saved user stack
    pop eax
    mov [eax+PDB_USER_STACK], edx
    FPGATE 00010086h
    int 20h
    dd 00010086h                    ; End_Nest_Exec
    mov esi, esp
    FPGATE 0001008Eh
    int 20h
    dd 0001008Eh                    ; Restore_Client_State: ESI the buffer
    add esp, CLIENT_SIZE            ; Pop_Client_State
    mov eax, edi
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
