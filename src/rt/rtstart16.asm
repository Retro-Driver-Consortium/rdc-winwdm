; rtstart16.asm - the start-up of WINWDM's Win16 programs, written for this
; project in place of Open Watcom's (design record 0023, section 3).
;
; Windows 3.x starts a program at its entry point with DS the automatic
; data segment. The program calls KERNEL's InitTask, which returns AX
; nonzero on success, DI the instance, SI the previous instance, ES:BX the
; command tail in the program segment prefix (its length at ES:80h) and DX
; the show command; then WaitEvent(0) and USER's InitApp(instance); then
; WinMain; then ends with MS-DOS function 4Ch. InitTask writes the first
; sixteen bytes of the automatic data segment (its stack bounds), so they
; are kept free here, in a segment of class BEGDATA that the linker places
; first in DGROUP.
;
; The command tail is copied into DGROUP without the blanks before it and
; without the CR after it, and ended by a zero byte, so that WinMain's
; lpCmdLine compares as the user typed it.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     286

segment _NULL public align=16 class=BEGDATA use16
        times 16 db 0

segment _DATA public align=2 class=DATA use16

segment _BSS public align=2 class=BSS use16
command resb    128

group   DGROUP _NULL _DATA _BSS

        extern  INITTASK, WAITEVENT, INITAPP, WINMAIN
        global  _wstart_

segment rtstart16_TEXT public align=2 class=CODE use16

..start:
_wstart_:
        xor     bp, bp                  ; the end of the frame chain
        push    bp
        call    far INITTASK
        or      ax, ax
        jz      .fail
        push    di                      ; WinMain(hInstance,
        push    si                      ;         hPrevInstance,
        push    ds                      ;         lpCmdLine,
        mov     ax, command
        push    ax
        push    dx                      ;         nCmdShow)
        ; the command tail: ES:BX, at most the length byte at ES:80h
        mov     cl, [es:0x80]
        xor     ch, ch
        cmp     cx, 126
        jbe     .length
        mov     cx, 126
.length:
        mov     si, bx
        mov     di, command
.blank: jcxz    .copied
        mov     al, [es:si]
        cmp     al, ' '
        je      .skip
        cmp     al, 9
        jne     .copy
.skip:  inc     si
        dec     cx
        jmp     .blank
.copy:  jcxz    .copied
        mov     al, [es:si]
        cmp     al, 13
        je      .copied
        or      al, al
        jz      .copied
        mov     [di], al
        inc     si
        inc     di
        dec     cx
        jmp     .copy
.copied:
        mov     byte [di], 0
        xor     ax, ax
        push    ax
        call    far WAITEVENT
        mov     bp, sp
        push    word [bp+8]             ; the instance, pushed first above
        call    far INITAPP
        or      ax, ax
        jz      .failApp
        xor     bp, bp
        call    far WINMAIN
        mov     ah, 0x4C
        int     0x21
.failApp:
        add     sp, 10
.fail:  mov     ax, 0x4CFF
        int     0x21
