/* Pure pieces of the processor-affinity work of design
 * record 0045: the arrival loop (section 3.2), the active-processors mask
 * (section 3.4) and the attributes copy and
 * forwarding (section 3.6). Nothing here touches the system, so the build
 * host's test (qa/haffinity_test.c) compiles it with the host compiler.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HAFFINITY_H
#define WINWDM_HAFFINITY_H

#include "../kernel/wkcc.h"

/* The processors that run, from a count (design record 0045, section 3.4):
 * none for 0, the low n bits for n below 32, every bit at 32 or more. No
 * shift by the full width. */
static __inline unsigned long WhAffinityMask(unsigned long count)
{
    if (!count) return 0;
    return count >= 32 ? ~0UL : (1UL << count) - 1;
}

/* The arrival loop of section 3.2: one look, then at most 16 waits each
 * followed by a look (17 looks at most). look gives nonzero when the thread
 * is on a processor of the mask; wait is one bounded wait. Returns 1 and
 * *waits the waits taken when arrived; 0 and *waits 16 when not. The count
 * is this call's alone. */
typedef int (*WH_AFFINITY_LOOK)(void *context);
typedef void (*WH_AFFINITY_WAIT)(void *context);
static __inline int WhAffinityArrive(WH_AFFINITY_LOOK look, WH_AFFINITY_WAIT wait, void *context, unsigned long *waits)
{
    unsigned long n = 0;
    if (look(context)) { if (waits) *waits = 0; return 1; }
    for (n = 1; n <= 16; ++n) {
        wait(context);
        if (look(context)) { if (waits) *waits = n; return 1; }
    }
    if (waits) *waits = 16;
    return 0;
}

enum {
    WH_AFFINITY_OCCUPIED, WH_AFFINITY_CURRENT, WH_AFFINITY_FREE, WH_AFFINITY_REAP
};

/* Only a signalled thread can surrender its saved affinity without reverting. */
static __inline int WhAffinitySlot(const void *thread, const void *current, int exited)
{
    if (!thread) return WH_AFFINITY_FREE;
    if (thread == current) return WH_AFFINITY_CURRENT;
    return exited ? WH_AFFINITY_REAP : WH_AFFINITY_OCCUPIED;
}

typedef struct {
    unsigned long Original, Current;
    int Native, Applied, Busy, Stale;
} WH_AFFINITY_STATE;

typedef int (*WH_AFFINITY_APPLY)(void *context, unsigned long mask, unsigned long *previous);

/* The first call returns zero so its matching revert releases the record.
 * After a refused outer set, a successful inner set supplies its own mask. */
static __inline unsigned long WhAffinitySet(WH_AFFINITY_STATE *state, int first,
    unsigned long mask, int valid, int native, WH_AFFINITY_APPLY apply, void *context)
{
    unsigned long saved = state->Applied ? state->Current : 0;
    unsigned long previous = 0;
    if (state->Busy) return 0;
    if (state->Stale) {
        first = 1;
        state->Stale = 0;
    }
    state->Busy = 1;
    if (valid && apply(context, mask, &previous)) {
        if (!state->Applied && previous) {
            state->Original = previous;
            saved = previous;
        }
        if (native || previous) state->Applied = 1;
        state->Current = mask;
        state->Native = native;
    }
    state->Busy = 0;
    return first ? 0 : saved;
}

/* Keep the record on a refused final restore so the thread can retry. */
static __inline int WhAffinityRevert(WH_AFFINITY_STATE *state, unsigned long saved,
    WH_AFFINITY_APPLY apply, void *context)
{
    if (!state || state->Busy) return 0;
    state->Busy = 1;
    if (saved) {
        if (saved != state->Current && apply(context, saved, 0)) state->Current = saved;
    } else if (state->Native) {
        state->Stale = !apply(context, 0, 0);
    } else {
        state->Stale = state->Applied && state->Original != state->Current &&
            !apply(context, state->Original, 0);
    }
    state->Busy = 0;
    return !saved && !state->Stale;
}

/* OBJECT_ATTRIBUTES' six 32-bit fields as the pure header sees them: the
 * layout the DDK gives the structure on x86. */
typedef struct {
    unsigned long Length;
    unsigned long RootDirectory;
    unsigned long ObjectName;
    unsigned long Attributes;
    unsigned long SecurityDescriptor;
    unsigned long SecurityQualityOfService;
} WH_OBJECT_ATTRIBUTES;

/* The pointer to pass to the kernel for a caller's OBJECT_ATTRIBUTES-shaped
 * block (section 3.6): NULL passes through; on a kernel of 5 or later the
 * caller's block unchanged; else a copy into the caller's storage with
 * OBJ_KERNEL_HANDLE (0x200) cleared in Attributes and every other field and
 * bit unchanged. The caller's block is never written. */
static __inline void *WhAttributesCopy(const WH_OBJECT_ATTRIBUTES *attributes, unsigned long ntVersion, WH_OBJECT_ATTRIBUTES *copy)
{
    if (!attributes || ntVersion >= 0x0500) return (void *)attributes;
    *copy = *attributes;
    copy->Attributes &= ~0x200UL;
    return copy;
}

/* The forwarding the three wrappers of section 3.6 share (PsCreateSystemThread
 * in hkernel2.c, ZwOpenKey and ZwCreateKey in hreg.c): the caller's attributes
 * through WhAttributesCopy into a local block, then call(context, that block)
 * and the native routine's status back unchanged. A NULL call is answered
 * 0xC00000BB (STATUS_NOT_SUPPORTED) with nothing called: a wrapper whose
 * native routine did not resolve. */
typedef long (*WH_ATTR_CALL)(void *context, void *attributes);
static __inline long WhAttributesForward(WH_ATTR_CALL call, void *context, const WH_OBJECT_ATTRIBUTES *attributes, unsigned long ntVersion)
{
    WH_OBJECT_ATTRIBUTES copy;
    if (!call) return 0xC00000BBL;
    return call(context, WhAttributesCopy(attributes, ntVersion, &copy));
}

#endif
