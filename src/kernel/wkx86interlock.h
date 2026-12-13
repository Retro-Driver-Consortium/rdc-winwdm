/* Exact interlocked results on Intel386 and later (design record 0104).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_X86_INTERLOCK_H
#define WK_X86_INTERLOCK_H

typedef enum {
    WK_X86_INTERLOCK_REFUSE,
    WK_X86_INTERLOCK_UP,
    WK_X86_INTERLOCK_NATIVE
} WK_X86_INTERLOCK;

static __inline WK_X86_INTERLOCK WkX86InterlockMode(int hasXadd, ULONG processors)
{
    if (hasXadd) return WK_X86_INTERLOCK_NATIVE;
    return processors == 1 ? WK_X86_INTERLOCK_UP : WK_X86_INTERLOCK_REFUSE;
}

/* Publish callers only after rejecting WK_X86_INTERLOCK_REFUSE. */
static __inline LONG WkX86FetchAdd(WK_X86_INTERLOCK mode, volatile LONG *value, LONG add)
{
    unsigned long flags;
    LONG old;
    if (mode == WK_X86_INTERLOCK_NATIVE) return WK_FETCH_ADD(value, add);
    flags = WkCcSaveDisable();
    old = *value;
    *value = (LONG)((ULONG)old + (ULONG)add);
    WkCcRestore(flags);
    return old;
}

static __inline LONG WkX86Add(WK_X86_INTERLOCK mode, volatile LONG *value, LONG add)
{
    return (LONG)((ULONG)WkX86FetchAdd(mode, value, add) + (ULONG)add);
}

static __inline LONG WkX86CompareExchange(WK_X86_INTERLOCK mode, volatile LONG *value, LONG exchange, LONG compare)
{
    unsigned long flags;
    LONG old;
    if (mode == WK_X86_INTERLOCK_NATIVE) return WK_CMPXCHG(value, exchange, compare);
    flags = WkCcSaveDisable();
    old = *value;
    if (old == compare) *value = exchange;
    WkCcRestore(flags);
    return old;
}

#endif
