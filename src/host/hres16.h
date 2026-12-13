/* ExIsResourceAcquiredSharedLite on NT 3.50 to 4.0 (record 0098).
 *
 * The retail kernels of NT 3.50, 3.51 and 4.0 end the routine with
 * "mov ax, di; pop edi; pop esi; ret 4": it returns a 16-bit count and
 * leaves the high half of EAX as it was, the high half of the current
 * thread pointer. Every WDM header declares ULONG, so a hosted driver
 * testing the result reads a count of 0 as true. The host widens the
 * native answer. NT 3.1 supplies its own 32-bit resource family and
 * NT 2000 and later return a full ULONG.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_RES16_H
#define WH_RES16_H

static __inline int WhResourceSharedNeedsWiden(ULONG version)
{
    return version != 0x0310 && version < 0x0500;
}

static __inline ULONG WhResourceSharedWiden(ULONG raw)
{
    return (ULONG)(unsigned short)raw;
}

/* The binding decision: the wrapper where the kernel's routine exists and
 * returns 16 bits, else nothing (the caller continues as before). */
static __inline PVOID WhResourceSharedBinding(ULONG version, PVOID native, PVOID wrapper)
{
    return native && WhResourceSharedNeedsWiden(version) ? wrapper : NULL;
}

#endif
