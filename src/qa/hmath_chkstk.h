/* MSVC's x86 stack probe, _chkstk, which takes the size of the
 * caller's frame in EAX and returns with ESP lowered by it, each page of
 * the new frame touched in order from the top.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HMATH_CHKSTK_H
#define WINWDM_HMATH_CHKSTK_H

static __declspec(naked) void localChkstk(void)
{
    __asm {
        push ecx
        lea ecx, [esp + 8]          ; ESP before the caller's call
        sub ecx, eax                ; the frame's new ESP
        mov eax, esp
    probe:
        sub eax, 0x1000
        cmp eax, ecx
        jbe last
        test dword ptr [eax], eax   ; touch the next page down
        jmp probe
    last:
        test dword ptr [ecx], eax
        ; Recover both values before moving ESP so an interrupt cannot
        ; overwrite anything still needed below the new stack pointer.
        mov eax, dword ptr [esp + 4]
        xchg ecx, dword ptr [esp]
        mov esp, dword ptr [esp]
        push eax
        ret
    }
}

#endif
