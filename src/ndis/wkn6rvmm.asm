; WKN6R's 98 SE page services (record 0134).
; Service numbers and arguments are from the Windows 98 DDK VMM.INC,
; VMM.H and VXDWRAPS.H. The cdecl call shape follows wkw120vxd.asm.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later
bits 32
section .text align=4

%ifdef WK_W120_THREAD_ROUTE_0150
; Record 0150 section 4.5 and the Windows 2000 DDK wdm.h
; KeWaitForSingleObject prototype: stdcall, five arguments, ret 0x14.
extern _WkN6RKeWaitSelect@4
global _WkN6RKeWaitEntry
_WkN6RKeWaitEntry:
    push dword [esp]               ; the caller's return PC
    call _WkN6RKeWaitSelect@4      ; EAX = the target for that PC
    jmp eax                        ; stack as the caller left it
%endif

%macro SAVE_NONVOLATILE 0
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi
%endmacro

%macro RESTORE_NONVOLATILE 0
    pop edi
    pop esi
    pop ebx
    pop ebp
%endmacro

%macro VXDCALL 3
global %1
%1:
    SAVE_NONVOLATILE
    %assign arg %3
    %rep %3
    push dword [ebp + 4 + 4*arg]
    %assign arg arg-1
    %endrep
    int 20h
    dd %2
    lea esp, [esp + 4*%3]
    RESTORE_NONVOLATILE
    ret
%endmacro

VXDCALL _WkN6RVmmPageFree,     00010055h, 2
VXDCALL _WkN6RVmmCopyPtes,     00010061h, 4
VXDCALL _WkN6RVmmRegOpen,      00010148h, 3
VXDCALL _WkN6RVmmRegClose,     00010149h, 1
VXDCALL _WkN6RVmmRegRead,      00010151h, 6
; _GetFreePageCount(flags): EAX the free pages, EDX the lockable ones (VMM KERNEL.DOC).
VXDCALL _WkN6RVmmFreePageCounts, 0001005Ah, 1

global _WkN6RVmmVersion
_WkN6RVmmVersion:
    SAVE_NONVOLATILE
    int 20h
    dd 00010000h                 ; Get_VMM_Version returns AH.AL
    movzx eax, ax
    RESTORE_NONVOLATILE
    ret

; WkN6RVmmPageAllocate(pages, &base): EAX is the handle and EDX the base.
global _WkN6RVmmPageAllocate
_WkN6RVmmPageAllocate:
    SAVE_NONVOLATILE
    push dword 8                 ; PAGEFIXED
    push dword 0                 ; physical address output
    push dword 0                 ; maxPhys
    push dword 0                 ; minPhys
    push dword 0                 ; AlignMask
    push dword 0                 ; hvm
    push dword 1                 ; PG_SYS
    push dword [ebp+8]           ; nPages
    int 20h
    dd 00010053h                 ; _PageAllocate
    lea esp, [esp + 32]
    RESTORE_NONVOLATILE
    mov ecx, [esp+8]
    mov [ecx], edx
    ret
