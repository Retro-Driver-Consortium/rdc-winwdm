/* The security descriptor cache: see wdmsd.h and design record 0040,
 * section 3.8 (questions 434 and 435). Freestanding, as wdmrtl.c is, so
 * that the same text builds for both backends and for the host test
 * (src/qa/wdmrtl_test.c).
 *
 * The contract, read from ReactOS 0.4.16's ob/obsdcach.c and io/iomgr/file.c
 * as interface documentation (facts only, nothing taken): the log copies the
 * input into a cache shared by equal content and gives the copy with RefBias
 * references, the caller keeping its input, which it may free at once; the
 * references are taken and dropped by count and the last frees the copy.
 *
 * Locks and memory: the cache is under the backend's passive-level lock
 * (WkSdLock, a fast mutex). The log reads the caller's descriptor, which may
 * be pageable, before taking it: its length, hash and a copy into a new
 * nonpaged block with its header; under the lock only the cache's own
 * nonpaged headers and copies are compared and linked, and a new block that
 * met an equal entry is freed after the lock is released. A reference is an
 * interlocked add and takes no lock. A dereference subtracts without the
 * lock only while references remain after it (a compare-exchange from a
 * count it read that is greater than the count to drop, retried on a
 * changed count); one that may be the last is made under the lock instead,
 * as obsdcach.c takes its cache's lock before a subtraction that may reach
 * 0, the entry unlinked only if the subtraction then reached 0, so that a
 * log that took a reference meanwhile keeps it linked; the block is freed
 * after the lock is released.
 *
 * The input is a self-relative descriptor (SE_SELF_RELATIVE), the form the
 * cache copies byte for byte as the implementation read does; an absolute
 * one, whose parts are pointers into the caller's memory, would be copied
 * as pointers the caller may free, and is refused with
 * STATUS_INVALID_PARAMETER (inference: no reading names the absolute form).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdmsd.h"
#include "wkcc.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

/* wkddk.h, which the driver host's build brings in, defines CDECL empty. */
#undef STD
#if defined(_MSC_VER)
#define STD __stdcall
#elif defined(__i386__)
#define STD __attribute__((stdcall))
#else
#define STD
#endif

#define C_OK_STATUS 0
#define C_BAD_PARAMETER ((s32)0xc000000d)
#define C_NO_RESOURCES ((s32)0xc000009a)

/* SECURITY_DESCRIPTOR_RELATIVE and its control bits (the Windows 2000
 * DDK's ntddk.h; facts only), the length as wdmrtl.c's
 * RtlLengthSecurityDescriptor gives it for this form. */
#define C_SE_DACL_PRESENT 0x0004
#define C_SE_SACL_PRESENT 0x0010
#define C_SE_SELF_RELATIVE 0x8000
typedef struct { u8 Revision, Sbz1; u16 Control; u32 Owner, Group, Sacl, Dacl; } SD_RELATIVE;

/* The interlocked forms: lock xadd and lock cmpxchg on the driver host;
 * the VMM backend, built for the i386 and one processor, masks interrupts
 * around a plain read and write (wkcc.h). */
#if defined(WK_VMM) && defined(_MSC_VER)
static long addFetch(volatile long *p, long v)
{
    unsigned long f = WkCcSaveDisable();
    long n = *p + v;
    *p = n;
    WkCcRestore(f);
    return n;
}
static long compareExchange(volatile long *p, long v, long c)
{
    unsigned long f = WkCcSaveDisable();
    long was = *p;
    if (was == c) *p = v;
    WkCcRestore(f);
    return was;
}
#else
static long addFetch(volatile long *p, long v) { return WK_ADD_FETCH(p, v); }
static long compareExchange(volatile long *p, long v, long c) { return WK_CMPXCHG(p, v, c); }
#endif

typedef struct SD_ENTRY {
    struct SD_ENTRY *Next;
    volatile long Refs;
    u32 Hash;
    u32 Length;
} SD_ENTRY;
/* The copy follows its header, 8-byte aligned. */
#define HEADER_BYTES ((sizeof(SD_ENTRY) + 7) & ~(unsigned long)7)
#define BUCKETS 16
static SD_ENTRY *cache[BUCKETS];

static u8 *copyOf(SD_ENTRY *e) { return (u8 *)e + HEADER_BYTES; }
static SD_ENTRY *entryOf(const void *descriptor) { return (SD_ENTRY *)((u8 *)descriptor - HEADER_BYTES); }

/* The copy keeps the parts' offsets, so it holds padding and shared parts
 * as they are: its length is the furthest end of a part, each offset from
 * the descriptor's start (SECURITY_DESCRIPTOR_RELATIVE, the Windows 2000
 * DDK's ntddk.h), checked against overflow before the part is read. */
static int componentEnd(u32 offset, u32 bytes, u32 *length)
{
    u32 end;
    if (offset > 0xffffffffu - bytes) return 0;
    end = offset + bytes;
    if (end > *length) *length = end;
    return 1;
}

static u32 relativeLength(const u8 *sd)
{
    const SD_RELATIVE *r = (const SD_RELATIVE *)sd;
    u32 length = sizeof(SD_RELATIVE), i;
    u32 offsets[4];
    offsets[0] = r->Owner; offsets[1] = r->Group;
    offsets[2] = (r->Control & C_SE_DACL_PRESENT) ? r->Dacl : 0;
    offsets[3] = (r->Control & C_SE_SACL_PRESENT) ? r->Sacl : 0;
    for (i = 0; i < 4; ++i) {
        u32 at = offsets[i], bytes;
        if (!at) continue;
        /* Check header arithmetic before reading a component's size. */
        if (!componentEnd(at, 8, &length)) return 0;
        bytes = i < 2 ? 8 + 4u * sd[at + 1] : (u32)(sd[at + 2] | sd[at + 3] << 8);
        if (!componentEnd(at, bytes, &length)) return 0;
    }
    return length;
}

static u32 hashOf(const u8 *p, u32 n)
{
    u32 h = 2166136261u;                 /* FNV-1a */
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

static int sameContent(const SD_ENTRY *a, const SD_ENTRY *b)
{
    const u8 *x = (const u8 *)a + HEADER_BYTES, *y = (const u8 *)b + HEADER_BYTES;
    u32 i;
    if (a->Hash != b->Hash || a->Length != b->Length) return 0;
    for (i = 0; i < a->Length; ++i) if (x[i] != y[i]) return 0;
    return 1;
}

static s32 STD obLogSecurityDescriptor(const void *input, void **output, u32 refBias)
{
    const u8 *in = input;
    SD_ENTRY *fresh, *e;
    u32 length, i;
    /* The caller's descriptor is read here, before the lock: it may be
     * pageable, and nothing of it is read under the lock. */
    if (!(((const SD_RELATIVE *)in)->Control & C_SE_SELF_RELATIVE)) return C_BAD_PARAMETER;
    length = relativeLength(in);
    if (!length || length > 0xffffffffu - HEADER_BYTES) return C_BAD_PARAMETER;
    fresh = WkSdAllocate((unsigned long)(HEADER_BYTES + length));
    if (!fresh) return C_NO_RESOURCES;
    for (i = 0; i < length; ++i) copyOf(fresh)[i] = in[i];
    fresh->Next = 0;
    fresh->Refs = (long)refBias;
    fresh->Length = length;
    fresh->Hash = hashOf(copyOf(fresh), length);
    WkSdLock();
    for (e = cache[fresh->Hash % BUCKETS]; e; e = e->Next)
        if (sameContent(e, fresh)) break;
    if (e) {
        addFetch(&e->Refs, (long)refBias);
    } else {
        fresh->Next = cache[fresh->Hash % BUCKETS];
        cache[fresh->Hash % BUCKETS] = fresh;
        e = fresh;
        fresh = 0;
    }
    WkSdUnlock();
    if (fresh) WkSdFree(fresh);
    *output = copyOf(e);
    return C_OK_STATUS;
}

static void STD obReferenceSecurityDescriptor(void *descriptor, u32 count)
{
    addFetch(&entryOf(descriptor)->Refs, (long)count);
}

static void STD obDereferenceSecurityDescriptor(void *descriptor, u32 count)
{
    SD_ENTRY *e = entryOf(descriptor), **link;
    long seen = WK_LOAD(&e->Refs);
    while (seen > (long)count) {
        long was = compareExchange(&e->Refs, seen - (long)count, seen);
        if (was == seen) return;
        seen = was;
    }
    WkSdLock();
    if (addFetch(&e->Refs, -(long)count) == 0) {
        for (link = &cache[e->Hash % BUCKETS]; *link && *link != e; link = &(*link)->Next)
            ;
        if (*link) *link = e->Next;
    } else {
        e = 0;
    }
    WkSdUnlock();
    if (e) WkSdFree(e);
}

const WK_RTL_EXPORT WkSdExports[] = {
    { "ObLogSecurityDescriptor", (void *)obLogSecurityDescriptor },
    { "ObReferenceSecurityDescriptor", (void *)obReferenceSecurityDescriptor },
    { "ObDereferenceSecurityDescriptor", (void *)obDereferenceSecurityDescriptor },
    { 0, 0 }
};
