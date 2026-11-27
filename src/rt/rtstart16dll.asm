; Windows NE DLL loader entry (Windows 95 DDK DLL startup convention).
; DS addresses the shared automatic data segment, DI is the instance and
; CX is the local heap size. LibMain processes an already initialized DGROUP.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu 386

segment _NULL public align=16 class=BEGDATA use16
        times 16 db 0
segment _DATA public align=2 class=DATA use16
segment _BSS public align=2 class=BSS use16
group DGROUP _NULL _DATA _BSS

        extern LOCALINIT, WKDLLMAIN
        global _wdllstart_, __DLLstart_

segment rtstart16dll_TEXT public align=2 class=CODE use16
..start:
_wdllstart_:
__DLLstart_:
        push di
        jcxz .initialized
        xor ax, ax
        push ax                       ; default segment (DS)
        push ax                       ; default low end
        push cx
        call far LOCALINIT
        or ax, ax
        jz .failed
.initialized:
        call far WKDLLMAIN
        retf
.failed:
        pop di
        retf

; Watcom large-model 32-bit integer helpers. The inputs are DX:AX and
; CX:BX. Division returns DX:AX quotient and CX:BX remainder. WIN95
; already requires a 386, so the native 32-bit instructions suffice.
        global __U4D, __I4D, __U4M, __I4M

%macro operands 0
        movzx eax, ax
        movzx esi, dx
        shl esi, 16
        or eax, esi
        movzx esi, cx
        shl esi, 16
        mov si, bx
%endmacro

__U4D:
        push esi
        operands
        xor edx, edx
        div esi
        jmp short divide_done

__I4D:
        push esi
        operands
        cdq
        idiv esi
divide_done:
        mov bx, dx
        shr edx, 16
        mov cx, dx
        mov edx, eax
        shr edx, 16
        pop esi
        retf

__U4M:
__I4M:
        push esi
        operands
        imul eax, esi
        mov edx, eax
        shr edx, 16
        pop esi
        retf
