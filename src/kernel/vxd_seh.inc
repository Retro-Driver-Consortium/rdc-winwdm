; The switch of FS at the VMM backend's edges (design record 0007, section 4,
; step 3), for vxd.asm and vxd_plat.asm. WINWDM's selector and the block it
; maps are vxd_plat.c's WkSehSelector and WkSehBlock (step 2): the chain's
; head at the block's first doubleword, the stack's base at its second. With
; no block (VMM 3.x, or a service refused) only FS is saved and put back,
; which changes nothing.
;
; Each macro keeps every general register and the flags; SEH_ENTER and
; SEH_OUT leave 12 bytes on the stack (FS, the head and the base as they
; were), which SEH_LEAVE takes off.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

extern _WkSehSelector, _WkSehBlock
%include "kernel/vxd_fpgate.inc"

; An entry of the VMM's into WINWDM: a chain of its own, from the end, its
; base the ESP the entry came with; WINWDM's selector in FS.
%macro SEH_ENTER 0
    lea esp, [esp-12]
    push eax
    push ecx
    pushfd
    mov eax, fs
    mov [esp+12], eax
    mov dword [esp+16], -1          ; what is put back if a block is made inside
    mov dword [esp+20], 0
    mov ecx, [_WkSehBlock]
    jecxz %%idle
    mov eax, [ecx]
    mov [esp+16], eax
    mov eax, [ecx+4]
    mov [esp+20], eax
    mov dword [ecx], -1
    lea eax, [esp+24]
    mov [ecx+4], eax
    mov eax, [_WkSehSelector]
    mov fs, ax
%%idle:
    popfd
    pop ecx
    pop eax
%endmacro

; A call from WINWDM into the VMM or a VxD: the flat data selector (DS's)
; in FS for the call, the head and the base kept to be put back after it.
%macro SEH_OUT 0
    lea esp, [esp-12]
    push eax
    push ecx
    pushfd
    mov eax, fs
    mov [esp+12], eax
    mov dword [esp+16], -1          ; what is put back if a block is made inside
    mov dword [esp+20], 0
    mov ecx, [_WkSehBlock]
    jecxz %%idle
    mov eax, [ecx]
    mov [esp+16], eax
    mov eax, [ecx+4]
    mov [esp+20], eax
    mov eax, ds
    mov fs, ax
%%idle:
    popfd
    pop ecx
    pop eax
%endmacro

; Undoes SEH_ENTER or SEH_OUT: the head, the base and FS put back.
%macro SEH_LEAVE 0
    push eax
    push ecx
    pushfd
    mov ecx, [_WkSehBlock]
    jecxz %%idle
    mov eax, [esp+16]
    mov [ecx], eax
    mov eax, [esp+20]
    mov [ecx+4], eax
%%idle:
    mov eax, [esp+12]
    mov fs, ax
    popfd
    pop ecx
    pop eax
    lea esp, [esp+12]
%endmacro

; A VMM or VxD service by int 20h, with the switch round it; for the
; services whose arguments are in registers (none on the stack).
%macro VMMINT 1
    SEH_OUT
    FPGATE %1
    int 20h
    dd %1
    SEH_LEAVE
%endmacro

; A cdecl service of N stack arguments, called from C: its arguments copied
; below the switch's 12 bytes, so that the service finds them where a C
; caller puts them, and its result (EAX, EDX) and flags kept.
%macro VXDCALL 3
global %1
%1:
    push ebp
    mov ebp, esp
    SEH_OUT
    %assign i %3
    %rep %3
    push dword [ebp + 4 + 4*i]
    %assign i i-1
    %endrep
    FPGATE %2
    int 20h
    dd %2
    lea esp, [esp + 4*%3]
    SEH_LEAVE
    pop ebp
    ret
%endmacro
