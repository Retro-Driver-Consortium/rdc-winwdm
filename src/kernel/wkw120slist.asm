; The lock-free S-list of WKW120.SYS (design record 0041, section 4.1): pop
; and push over the kit's SLIST_HEADER by CMPXCHG8B, the packed word the Next
; pointer in bits 0-31, the depth in bits 32-47, the sequence in bits 48-63,
; so that they agree with the system's ExInterlockedPopEntrySList and
; ExInterlockedPushEntrySList on one header. A processor without the
; instruction (CPUID's CX8 bit clear) is served by wkw120.c with interrupts
; masked instead.
;
; Copyright (c) 2026 Retro Driver Consortium.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text

        global  _WkW120SlistPop@4
        global  _WkW120SlistPush@8

; PSLIST_ENTRY __stdcall WkW120SlistPop(PSLIST_HEADER head);
; CMPXCHG8B compares EDX:EAX with the header and writes ECX:EBX to it: the low
; 32 bits are the Next pointer, the high 32 the depth and sequence. On
; failure it reloads EDX:EAX from the header, so the loop reads the word
; again.
_WkW120SlistPop@4:
        push    ebx                     ; EBX and ESI are the caller's (stdcall)
        push    esi
        mov     esi, [esp+12]           ; head
        mov     edx, [esi+4]            ; the packed depth and sequence
        mov     eax, [esi]              ; the Next pointer
.retry:
        test    eax, eax
        jz      .done
        mov     ebx, [eax]              ; the new Next, first's
        mov     ecx, edx
        sub     cx, 1                   ; depth - 1
        add     ecx, 10000h             ; sequence + 1
        lock cmpxchg8b qword [esi]
        jnz     .retry
.done:
        pop     esi
        pop     ebx
        ret     4

; PSLIST_ENTRY __stdcall WkW120SlistPush(PSLIST_HEADER head, PSLIST_ENTRY entry);
; EBX stays the entry (the new Next), so a retry writes the new old head into
; the entry again.
_WkW120SlistPush@8:
        push    ebx
        push    esi
        mov     esi, [esp+12]           ; head
        mov     edx, [esi+4]
        mov     eax, [esi]
        mov     ebx, [esp+16]           ; entry
.retry:
        mov     [ebx], eax              ; entry->Next = old head
        mov     ecx, edx
        add     cx, 1                   ; depth + 1
        add     ecx, 10000h             ; sequence + 1
        lock cmpxchg8b qword [esi]
        jnz     .retry
        pop     esi
        pop     ebx
        ret     8
