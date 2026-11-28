; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4
global _CmssDescriptor
extern _CmssControl

; Windows 98 SE DDK VMM.H: static VxD with no exported services.
_CmssDescriptor:
    dd 0
    dw 0400h, 0
    db 1, 0
    dw 0
    db 'WKCMSS  '
    dd 80000000h, control, 0, 0
    dd 0, 0, 0, 0, 0, 0       ; CS:IP, reference data and service tables
    dd 50726576h, .end - _CmssDescriptor, 52737631h, 52737632h, 52737633h
.end:

control:
    cmp eax, 23h              ; W32_DEVICEIOCONTROL (VMM.H)
    jne .done
    pushad
    cld
    push dword [esi+12]       ; DIOCParams.dioc_IOCtlCode (VWIN32.H)
    call _CmssControl
    add esp, 4
    mov [esp+28], eax
    popad
.done:
    clc
    ret

; CONFIGMG.INC gives the service ordinals. CONFIGMG.H's cdecl services
; expect their arguments above the stack
; pointer at the interrupt, before the VMM builds a C call frame.
%macro CM_SERVICE 3
global %1
%1:
    push ebp
    mov ebp, esp
    %assign i %3
    %rep %3
    push dword [ebp + 4 + 4*i]
    %assign i i-1
    %endrep
    int 20h
    dd 00330000h + %2
    lea esp, [esp + 4*%3]
    pop ebp
    ret
%endmacro

CM_SERVICE _CmssLocate, 02h, 3
CM_SERVICE _CmssChild, 04h, 3
CM_SERVICE _CmssSibling, 05h, 3
CM_SERVICE _CmssId, 07h, 4
CM_SERVICE _CmssStatus, 36h, 4
CM_SERVICE _CmssDisable, 40h, 2
CM_SERVICE _CmssEnable, 41h, 2
CM_SERVICE _CmssAtAppy, 4eh, 3

global _CmssExchange, _CmssPrint, _CmssHex
_CmssExchange:
    mov ecx, [esp+4]
    mov eax, [esp+8]
    xchg [ecx], eax
    ret

_CmssPrint:
    mov ecx, [esp+4]
    mov dx, 0e9h
.next:
    mov al, [ecx]
    test al, al
    jz .done
    out dx, al
    inc ecx
    jmp .next
.done:
    ret

_CmssHex:
    push ebx
    mov ebx, [esp+8]
    mov ecx, 8
    mov dx, 0e9h
.next:
    rol ebx, 4
    mov al, bl
    and al, 0fh
    cmp al, 10
    jb .digit
    add al, 'a'-10-'0'
.digit:
    add al, '0'
    out dx, al
    loop .next
    pop ebx
    ret
