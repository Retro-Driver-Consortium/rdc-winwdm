; Microsoft C 64-bit integer helpers that NT 3.1 - 3.51 kernels do not export:
; hmath.S in NASM syntax for the MSVC build (design record 0028, sections 4.5
; and 4.9), each routine instruction for instruction as hmath.S has it. Each
; whAll name the host gives hosted drivers carries beside it the name MSVC's
; compiler calls (__allmul and the others), so that an image built with MSVC
; links its own helpers and imports none of them.
; Stack-argument helpers pop their operands (16 bytes); the shift helpers take
; the value in EDX:EAX and the count in CL.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text

        global  _whAllmul, _whAlldiv, _whAulldiv, _whAllrem, _whAullrem
        global  _whAllshl, _whAllshr, _whAullshr, _whAlldvrm, _whAulldvrm, _whChkstk
        global  __allmul, __alldiv, __aulldiv, __allrem, __aullrem
        global  __allshl, __allshr, __aullshr
        extern  _WhSignedDiv, _WhUnsignedDiv, _WhSignedRem, _WhUnsignedRem
        extern  _WhSignedDivRem, _WhUnsignedDivRem

_whAllmul:
__allmul:
        mov     eax, [esp+8]
        mov     ecx, [esp+16]
        or      ecx, eax
        mov     ecx, [esp+12]
        jnz     .full
        mov     eax, [esp+4]
        mul     ecx
        ret     16
.full:  push    ebx
        mul     ecx                     ; a.hi * b.lo
        mov     ebx, eax
        mov     eax, [esp+8]
        mul     dword [esp+20]          ; a.lo * b.hi
        add     ebx, eax
        mov     eax, [esp+8]
        mul     ecx                     ; a.lo * b.lo
        add     edx, ebx
        pop     ebx
        ret     16

; The division helpers call the C routines in hmathc.c (cdecl, 64-bit args).
%macro DIVHELPER 1
        push    dword [esp+16]
        push    dword [esp+16]
        push    dword [esp+16]
        push    dword [esp+16]
        call    %1
        add     esp, 16
        ret     16
%endmacro

_whAlldiv:
__alldiv:
        DIVHELPER _WhSignedDiv
_whAulldiv:
__aulldiv:
        DIVHELPER _WhUnsignedDiv
_whAllrem:
__allrem:
        DIVHELPER _WhSignedRem
_whAullrem:
__aullrem:
        DIVHELPER _WhUnsignedRem

; Quotient in EDX:EAX, remainder in EBX:ECX.
_whAlldvrm:
        sub     esp, 8
        push    esp                     ; remainder output
        push    dword [esp+28]
        push    dword [esp+28]
        push    dword [esp+28]
        push    dword [esp+28]
        call    _WhSignedDivRem
        add     esp, 20
        mov     ecx, [esp]
        mov     ebx, [esp+4]
        add     esp, 8
        ret     16

_whAulldvrm:
        sub     esp, 8
        push    esp
        push    dword [esp+28]
        push    dword [esp+28]
        push    dword [esp+28]
        push    dword [esp+28]
        call    _WhUnsignedDivRem
        add     esp, 20
        mov     ecx, [esp]
        mov     ebx, [esp+4]
        add     esp, 8
        ret     16

_whAllshl:
__allshl:
        cmp     cl, 64
        jae     .zero
        cmp     cl, 32
        jae     .high
        shld    edx, eax, cl
        shl     eax, cl
        ret
.high:  mov     edx, eax
        xor     eax, eax
        and     cl, 31
        shl     edx, cl
        ret
.zero:  xor     eax, eax
        xor     edx, edx
        ret

_whAllshr:
__allshr:
        cmp     cl, 64
        jae     .sign
        cmp     cl, 32
        jae     .high
        shrd    eax, edx, cl
        sar     edx, cl
        ret
.high:  mov     eax, edx
        sar     edx, 31
        and     cl, 31
        sar     eax, cl
        ret
.sign:  sar     edx, 31
        mov     eax, edx
        ret

_whAullshr:
__aullshr:
        cmp     cl, 64
        jae     .zero
        cmp     cl, 32
        jae     .high
        shrd    eax, edx, cl
        shr     edx, cl
        ret
.high:  mov     eax, edx
        xor     edx, edx
        and     cl, 31
        shr     eax, cl
        ret
.zero:  xor     eax, eax
        xor     edx, edx
        ret

; _chkstk, MSVC's x86 stack probe, which Vista's kernel exports and an XP
; or Windows 7 driver may import: the frame size in EAX; return with ESP
; lowered by it below the caller's ESP before the call, each page of the
; new frame touched in order from the top, ECX kept.
_whChkstk:
        push    ecx
        lea     ecx, [esp+8]            ; ESP before the caller's call
        sub     ecx, eax                ; the frame's new ESP
        mov     eax, esp
.probe: sub     eax, 0x1000
        cmp     eax, ecx
        jbe     .last
        test    [eax], eax              ; touch the next page down
        jmp     .probe
.last:  test    [ecx], eax
        ; Recover both values before moving ESP so an interrupt cannot
        ; overwrite anything still needed below the new stack pointer.
        mov     eax, [esp+4]
        xchg    ecx, [esp]
        mov     esp, [esp]
        push    eax
        ret
