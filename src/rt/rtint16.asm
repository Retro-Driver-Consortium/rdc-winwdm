; rtint16.asm - MS-DOS function calls for WINWDM's Win16 programs, written
; for this project (design record 0023, section 3). Windows 3.x passes
; INT 21h from a protected-mode program to MS-DOS, translating the
; selectors it is given; the files and folders of rtw16.c go through it.
;
;   int __cdecl WkInt21(WKREGS far *r)
;
; loads AX, BX, CX, DX, SI, DI, DS and ES from *r, issues INT 21h, stores
; the registers and the flags back into *r and returns the carry flag.
; WKREGS is rtw16.c's: nine words, ax bx cx dx si di ds es flags.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     286
        global  _WkInt21

segment rtint16_TEXT public align=2 class=CODE use16

_WkInt21:
        push    bp
        mov     bp, sp
        push    si
        push    di
        push    ds
        les     bx, [bp+6]
        mov     ax, [es:bx]
        mov     cx, [es:bx+4]
        mov     dx, [es:bx+6]
        mov     si, [es:bx+8]
        mov     di, [es:bx+10]
        push    word [es:bx+2]
        push    word [es:bx+12]
        push    word [es:bx+14]
        pop     es
        pop     ds
        pop     bx
        int     0x21
        pushf
        push    ds
        push    es
        push    bx
        push    ax
        les     bx, [bp+6]
        pop     word [es:bx]
        pop     word [es:bx+2]
        pop     word [es:bx+14]
        pop     word [es:bx+12]
        mov     [es:bx+4], cx
        mov     [es:bx+6], dx
        mov     [es:bx+8], si
        mov     [es:bx+10], di
        pop     ax
        mov     [es:bx+16], ax
        and     ax, 1
        pop     ds
        pop     di
        pop     si
        pop     bp
        retf
