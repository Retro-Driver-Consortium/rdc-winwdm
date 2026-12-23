; WKFPDOS.COM - the DOS program of design record 0184's guest reading
; (section 7.4), run in a DOS box while WKFP95.SYS holds floating-point
; pairs. Each round: an x87 sum and an MMX sum compared bit for bit with the
; values computed beforehand (qa/wkfpuse.h, qa/wkfpuse_test.c), then an
; unmasked invalid-operation exception made by FSQRT of -1, left pending
; over integer code, and taken by FWAIT. After the integer code the status
; word must still show the exception, unless the handler has had it: that is
; what a pair has to keep. The handler's entries (INT 2, which INT 75h
; reaches) are counted too, to be held against a run with no pair open. For
; 660 seconds; writes its counts and "WKFPDOS: ok" or "WKFPDOS: FAILED".
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

bits 16
org 100h
TERMS equ 2000
SEED equ 12345678h
MMX_SUM equ 3b5099eah
RUN_TICKS equ 12012                     ; 660 s of 18.2 Hz ticks

start:
    cld
    mov ax, 3502h                       ; the old INT 2
    int 21h
    mov [old2], bx
    mov [old2+2], es
    push cs
    pop es
    mov dx, handler
    mov ax, 2502h
    int 21h
    call ticks
    mov [began], eax
round:
    call x87
    call mmx
    call pending
    inc dword [rounds]
    call ticks
    sub eax, [began]
    jns .same_day
    add eax, 1800b0h                    ; ticks in a day: past midnight
.same_day:
    cmp eax, RUN_TICKS
    jb round

    fninit
    lds dx, [old2]
    mov ax, 2502h
    int 21h
    push cs
    pop ds
    mov si, text_rounds
    mov eax, [rounds]
    call number
    mov si, text_wrong
    mov eax, [wrong]
    call number
    mov si, text_made
    mov eax, [made]
    call number
    mov si, text_taken
    mov eax, [taken]
    call number
    mov si, text_lost
    mov eax, [lost]
    call number
    mov dx, text_failed
    mov al, 1
    cmp dword [wrong], 0
    jne .say
    cmp dword [lost], 0
    jne .say
    cmp dword [taken], 0
    je .say
    mov dx, text_ok
    mov al, 0
.say:
    push ax
    mov ah, 9
    int 21h
    pop ax
    mov ah, 4ch
    int 21h

ticks:                                  ; EAX: the BIOS tick count
    push es
    push word 40h
    pop es
    mov eax, [es:6ch]
    pop es
    ret

x87:
    fninit
    fldz
    mov eax, 1
    mov cx, TERMS
.next:
    mov [value], eax
    fild dword [value]
    fsqrt
    inc eax
    mov [value], eax
    fild dword [value]
    fdivp st1, st0
    faddp st1, st0
    dec cx
    jnz .next
    fstp tword [sum]
    fwait
    mov si, sum
    mov di, expected
    mov cx, 5
    repe cmpsw
    je .done
    inc dword [wrong]
.done:
    ret

mmx:
    mov ecx, TERMS
    mov eax, SEED
    movd mm1, eax
    pxor mm0, mm0
.next:
    movd mm2, ecx
    paddd mm0, mm2
    pslld mm0, 1
    pxor mm0, mm1
    dec ecx
    jnz .next
    movd eax, mm0
    emms
    cmp eax, MMX_SUM
    je .done
    inc dword [wrong]
.done:
    ret

pending:
    fninit
    fldcw [unmasked]
    fld1
    fchs
    mov eax, [taken]
    inc dword [made]
    fsqrt                               ; invalid operation, pending
    mov ecx, 200000
.integer:                               ; long enough for a DPC to come between
    dec ecx
    jnz .integer
    fnstsw [status]
    cmp eax, [taken]
    jne .kept
    mov dx, [status]
    and dx, 81h                         ; ES and the invalid operation
    cmp dx, 81h
    je .kept
    inc dword [lost]
.kept:
    fwait
    mov ecx, 1000000                    ; where it comes as an interrupt, after it
.wait:
    cmp eax, [taken]
    jne .done
    dec ecx
    jnz .wait
    fninit                              ; not taken
.done:
    ret

handler:
    push ax
    fnstsw ax
    test al, 1                          ; invalid operation
    jz .other
    fnclex
    inc dword [cs:taken]
    pop ax
    iret
.other:
    pop ax
    jmp far [cs:old2]

number:                                 ; SI the text, EAX the value: one line
    push eax
    mov dx, si
    mov ah, 9
    int 21h
    pop eax
    mov bx, digits_end
    mov ecx, 10
.next:
    xor edx, edx
    div ecx
    add dl, '0'
    dec bx
    mov [bx], dl
    test eax, eax
    jnz .next
    mov dx, bx
    mov ah, 9
    int 21h
    ret

unmasked dw 037eh                       ; extended precision, only invalid operation unmasked
expected dw 0fbd0h, 7e51h, 40a9h, 0ac5bh, 4005h
old2 dw 0, 0
began dd 0
rounds dd 0
wrong dd 0
made dd 0
taken dd 0
lost dd 0
status dw 0
value dd 0
sum times 5 dw 0
text_rounds db 'WKFPDOS: rounds $'
text_wrong db 'WKFPDOS: wrong $'
text_made db 'WKFPDOS: exceptions made $'
text_taken db 'WKFPDOS: exceptions taken $'
text_lost db 'WKFPDOS: exceptions lost while pending $'
text_ok db 'WKFPDOS: ok', 13, 10, '$'
text_failed db 'WKFPDOS: FAILED', 13, 10, '$'
digits times 10 db ' '
digits_end db 13, 10, '$'
