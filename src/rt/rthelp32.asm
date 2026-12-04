; rthelp32.asm - the arithmetic helpers that Open Watcom's 32-bit code
; generator calls, written for this project (design record 0023, section 4).
; Their names and registers are read from wcc386's output with wdis (the
; call sites of src/mmdrv/wdmwave.c, src/qa/hostctl.c and src/qa/wave_client.c);
; nothing of the compiler's library is read or copied.
;
;   __U8M   EDX:EAX = EDX:EAX * ECX:EBX (the low 64 bits)
;   __U8D   EDX:EAX = EDX:EAX / ECX:EBX, ECX:EBX = the remainder, unsigned
;   __I8D   the same, signed: the quotient truncated toward zero, the
;           remainder with the sign of the dividend
;   __U8LS  EDX:EAX = EDX:EAX << EBX (the count's low six bits)
;   __CHP   ST(0) = ST(0) rounded toward zero, before a FISTP
;   IF@DSIN ST(0) = sin(ST(0))
; Every other register is kept, and the FPU control word.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
segment _TEXT public align=16 class=CODE use32
group   FLAT
        global  __U8M, __U8D, __I8D, __U8LS, __CHP, IF@DSIN

__U8M:
        push    esi
        push    edi
        mov     esi, eax
        mov     edi, edx
        imul    edi, ebx                ; high(a) * low(b), low 32 bits
        mov     eax, esi
        imul    eax, ecx                ; low(a) * high(b), low 32 bits
        add     edi, eax
        mov     eax, esi
        mul     ebx                     ; low(a) * low(b), 64 bits
        add     edx, edi
        pop     edi
        pop     esi
        ret

__U8D:
        push    esi
        push    edi
        push    ebp
        test    ecx, ecx
        jnz     .long
        ; a 32-bit divisor: two DIVs (a zero divisor faults in the first)
        mov     esi, eax
        mov     eax, edx
        xor     edx, edx
        div     ebx
        mov     edi, eax
        mov     eax, esi
        div     ebx
        mov     ebx, edx
        mov     edx, edi
        jmp     .done
.long:  ; shift and subtract: the quotient builds in EDX:EAX, the remainder in EDI:ESI
        xor     esi, esi
        xor     edi, edi
        mov     ebp, 64
.step:  shl     eax, 1
        rcl     edx, 1
        rcl     esi, 1
        rcl     edi, 1
        jc      .take                   ; the remainder passed 2^64: above any divisor
        cmp     edi, ecx
        jb      .next
        ja      .take
        cmp     esi, ebx
        jb      .next
.take:  sub     esi, ebx
        sbb     edi, ecx
        or      eax, 1
.next:  dec     ebp
        jnz     .step
        mov     ebx, esi
        mov     ecx, edi
.done:  pop     ebp
        pop     edi
        pop     esi
        ret

__I8D:
        push    ebp
        xor     ebp, ebp                ; bit 0: negate the quotient, bit 1: the remainder
        test    edx, edx
        jns     .a
        neg     edx
        neg     eax
        sbb     edx, 0
        xor     ebp, 3
.a:     test    ecx, ecx
        jns     .b
        neg     ecx
        neg     ebx
        sbb     ecx, 0
        xor     ebp, 1
.b:     call    __U8D
        test    ebp, 1
        jz      .c
        neg     edx
        neg     eax
        sbb     edx, 0
.c:     test    ebp, 2
        jz      .d
        neg     ecx
        neg     ebx
        sbb     ecx, 0
.d:     pop     ebp
        ret

__U8LS:
        push    ecx
        mov     ecx, ebx
        and     cl, 63
        cmp     cl, 32
        jae     .big
        shld    edx, eax, cl
        shl     eax, cl
        pop     ecx
        ret
.big:   mov     edx, eax
        xor     eax, eax
        sub     cl, 32
        shl     edx, cl
        pop     ecx
        ret

__CHP:
        push    eax
        sub     esp, 4
        fstcw   [esp]
        mov     ax, [esp]
        or      ax, 0x0C00              ; rounding control: toward zero
        mov     [esp+2], ax
        fldcw   [esp+2]
        frndint
        fldcw   [esp]
        add     esp, 4
        pop     eax
        ret

IF@DSIN:
        fsin
        ret
