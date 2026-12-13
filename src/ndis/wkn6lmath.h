/* WKN6R.SYS's local forms of two compiler helpers that Windows Vista and
 * later export from the kernel and the 98 family's NTKERN does not (design
 * record 0119, section 4.3): _aulldvrm, unsigned 64-bit division giving the
 * quotient in EDX:EAX and the remainder in EBX:ECX, its operands (dividend,
 * divisor) popped by the helper; and _chkstk, which takes the size of the
 * caller's frame in EAX and returns with ESP lowered by it, each page of
 * the new frame touched in order from the top. MSVC's x86 calling
 * conventions for these helpers, as Microsoft's compiler emits calls to
 * them; this file holds only this project's own code.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6LMATH_H
#define WINWDM_WKN6LMATH_H

/* The quotient, the remainder through the pointer. */
static unsigned __int64 __stdcall localDivRem(unsigned __int64 dividend, unsigned __int64 divisor,
    unsigned __int64 *remainder)
{
    *remainder = dividend % divisor;
    return dividend / divisor;
}

static __declspec(naked) void localAulldvrm(void)
{
    __asm {
        sub esp, 8                  ; the remainder's slot
        push esp                    ; its address (push esp stores the value before the push)
        push dword ptr [esp + 28]   ; divisor high
        push dword ptr [esp + 28]   ; divisor low
        push dword ptr [esp + 28]   ; dividend high
        push dword ptr [esp + 28]   ; dividend low
        call localDivRem            ; quotient in EDX:EAX, 20 bytes popped
        mov ecx, [esp]
        mov ebx, [esp + 4]
        add esp, 8
        ret 16
    }
}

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
        mov eax, esp                ; the saved ECX, the return address above it
        mov esp, ecx
        mov ecx, [eax]
        push dword ptr [eax + 4]
        ret
    }
}

#endif
