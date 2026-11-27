/* Pure pieces of the processor-affinity and host's-word work of design
 * record 0045: the arrival loop (section 3.2), the active-processors mask
 * (section 3.4), the word's rule (section 3.3) and the attributes copy and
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

/* The word's inputs (section 3.3): points 1 to 4 kept from the start, the
 * System-process look of point 5 at each call. */
typedef struct {
    unsigned long NtVersion;     /* the host's version word, 0x0310..0x0400 */
    int CountKnown;              /* *KeNumberProcessors read and positive */
    unsigned long Count;         /* the count's value, 0 when not known */
    int ZwSetInfoFound;          /* ZwSetInformationThread resolves */
    int KeDelayFound;            /* KeDelayExecutionThread resolves */
    int PsCreateFound;           /* PsCreateSystemThread resolves */
    int ProcessNamesFound;       /* IoGetCurrentProcess and PsInitialSystemProcess resolve */
    int LibraryNamesFound;       /* every name the library asks for resolves, KeGetCurrentProcessorNumber among them */
    int CallerIsSystem;          /* point 5: the caller is in the System process */
} WH_VOUCH_INPUTS;

/* Points 1 to 4, kept from the start. */
static __inline int WhVouchPoints14(const WH_VOUCH_INPUTS *in)
{
    int point1, point2, point3;
    /* Point 1: NT 3.1 to 4.0. None of those kernels exports
     * KeSetSystemAffinityThread, so the record's "a kernel that exports it
     * gives no word" cannot arise. */
    point1 = in->NtVersion >= 0x0310 && in->NtVersion <= 0x0400;
    /* Point 2: the count read and positive, and 1 or the system service is
     * there. */
    point2 = in->CountKnown && (in->Count == 1 || in->ZwSetInfoFound);
    /* Point 3: every routine the host's answers here call resolves; the
     * service and the delay only when the count is above 1. */
    point3 = (in->Count <= 1 || (in->ZwSetInfoFound && in->KeDelayFound))
             && in->PsCreateFound && in->ProcessNamesFound;
    return point1 && point2 && point3 && in->LibraryNamesFound;
}

/* The word: points 1 to 4 and, at the call, the caller in the System process. */
static __inline int WhVouchWord(const WH_VOUCH_INPUTS *in)
{
    return WhVouchPoints14(in) && in->CallerIsSystem;
}

/* The PIC word's points (section 3.9): the affinity word's points 1 to 4
 * and one processor, kept from the start. */
static __inline int WhVouchPicPoints(const WH_VOUCH_INPUTS *in)
{
    return WhVouchPoints14(in) && in->Count == 1;
}

/* The answer to WkHostVouch(service) (sections 3.3 and 3.9), from the
 * points kept at the start for each word and the System-process look of
 * point 5: 1 for service 1 (WK_VOUCH_AFFINITY) or 2 (WK_VOUCH_PIC) when
 * that word's points and point 5 hold, 0 otherwise and for any other
 * service. The look is asked for only when the word's points hold, so the
 * routines it calls are known to resolve. */
typedef int (*WH_CALLER_IS_SYSTEM)(void);
static __inline unsigned long WhVouchAnswer(unsigned long service, int points14, int picPoints, WH_CALLER_IS_SYSTEM callerIsSystem)
{
    int points = service == 1 ? points14 : service == 2 ? picPoints : 0;
    return points && callerIsSystem() ? 1UL : 0UL;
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
