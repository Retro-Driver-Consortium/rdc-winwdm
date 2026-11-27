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
