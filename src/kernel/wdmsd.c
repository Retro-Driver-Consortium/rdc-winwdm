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
 * Locks and memory: the 95 VMM, NT driver host and 98-family supplement
 * each hold a fast mutex at APC_LEVEL while comparing a stable caller
 * descriptor. The VMM masks interrupts briefly for mutex initialization,
 * then restores them before acquiring it. The caller must be in a
 * context that can fault in pageable data.
 * A miss allocates outside the mutex and checks again before publishing.
 * A new block that meets an equal entry is freed after unlocking. A reference is an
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
typedef unsigned int u32;
typedef int s32;

#define C_OK_STATUS 0
#define C_BAD_PARAMETER ((s32)0xc000000d)
#define C_NO_RESOURCES ((s32)0xc000009a)

/* WDMHOST supplies the CPU-selected operations for its cache. The
 * VMM backend masks interrupts around the update on its single CPU. */
#if defined(WK_HOST) && defined(_MSC_VER)
long WhInterlockedAdd(volatile long *p, long v);
long WhInterlockedCompareExchange(volatile long *p, long v, long c);
#define addFetch WhInterlockedAdd
#define compareExchange WhInterlockedCompareExchange
#elif defined(WK_VMM) && defined(_MSC_VER)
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

u32 WkSdRelativeLength(const void *descriptor)
{
    const u8 *sd = descriptor;
    const WK_SD_RELATIVE *r = descriptor;
    u32 length = sizeof(*r), i;
    u32 offsets[4];
    offsets[0] = r->Owner; offsets[1] = r->Group;
    offsets[2] = (r->Control & WK_SD_DACL_PRESENT) ? r->Dacl : 0;
    offsets[3] = (r->Control & WK_SD_SACL_PRESENT) ? r->Sacl : 0;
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

/* Windows 2000 DDK ntddk.h, SECURITY_DESCRIPTOR. */
typedef struct {
    u8 Revision, Sbz1;
    unsigned short Control;
    const u8 *Owner, *Group, *Sacl, *Dacl;
} SD_ABSOLUTE;

/* Bound the temporary pool block, including gaps in a relative descriptor. */
#define CAPTURE_LIMIT 65536u

int WkSdCaptureRelative(const void *input, void **copy, u32 *length)
{
    const SD_ABSOLUTE *absolute = input;
    const u8 *source = input, *parts[4] = {0};
    WK_SD_RELATIVE header;
    u32 *offsets[4], sizes[4] = {0};
    u32 used = sizeof(header), i, j;
    u8 *buffer;
    int relative;

    header.Revision = absolute->Revision;
    if (header.Revision != 1) return C_BAD_PARAMETER;
    header.Sbz1 = absolute->Sbz1;
    header.Control = absolute->Control;
    relative = (header.Control & WK_SD_SELF_RELATIVE) != 0;
    if (relative) {
        header = *(const WK_SD_RELATIVE *)input;
    } else {
        header.Control |= WK_SD_SELF_RELATIVE;
        header.Owner = header.Group = header.Sacl = header.Dacl = 0;
        parts[0] = absolute->Owner;
        parts[1] = absolute->Group;
        parts[2] = (header.Control & WK_SD_SACL_PRESENT) ? absolute->Sacl : 0;
        parts[3] = (header.Control & WK_SD_DACL_PRESENT) ? absolute->Dacl : 0;
    }
    offsets[0] = &header.Owner;
    offsets[1] = &header.Group;
    offsets[2] = &header.Sacl;
    offsets[3] = &header.Dacl;
    for (i = 0; i < 4; ++i) {
        const u8 *part;
        u32 at, size;
        if (relative) {
            if (i == 2 && !(header.Control & WK_SD_SACL_PRESENT)) continue;
            if (i == 3 && !(header.Control & WK_SD_DACL_PRESENT)) continue;
            at = *offsets[i];
            if (!at) continue;
            if (at < sizeof(header) || (at & 3) || at > CAPTURE_LIMIT - 8)
                return C_BAD_PARAMETER;
            part = source + at;
        } else {
            part = parts[i];
            if (!part) continue;
            at = used;
        }
        size = i < 2 ? 8 + 4u * part[1] : (u32)(part[2] | part[3] << 8);
        if (size < 8 || size > CAPTURE_LIMIT - at) return C_BAD_PARAMETER;
        if (relative) {
            if (at + size > used) used = at + size;
        } else {
            *offsets[i] = at;
            sizes[i] = size;
            used += (size + 3u) & ~3u;
        }
    }

    buffer = WkSdAllocate(used);
    if (!buffer) return C_NO_RESOURCES;
    *copy = buffer;
    *(WK_SD_RELATIVE *)buffer = header;
    if (relative) {
        for (i = sizeof(header); i < used; ++i) buffer[i] = source[i];
    } else {
        for (i = 0; i < 4; ++i) {
            if (!*offsets[i]) continue;
            for (j = 0; j < sizes[i]; ++j) buffer[*offsets[i] + j] = parts[i][j];
            for (; j & 3; ++j) buffer[*offsets[i] + j] = 0;
        }
    }
    *length = used;
    return C_OK_STATUS;
}

static u32 hashOf(const u8 *p, u32 n)
{
    u32 h = 2166136261u;                 /* FNV-1a */
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

static SD_ENTRY *findContent(const u8 *input, u32 hash, u32 length)
{
    SD_ENTRY *entry;
    for (entry = cache[hash % BUCKETS]; entry; entry = entry->Next) {
        u32 i;
        const u8 *bytes = copyOf(entry);
        if (entry->Hash != hash || entry->Length != length)
            continue;
        for (i = 0; i < length && bytes[i] == input[i]; ++i) ;
        if (i == length)
            return entry;
    }
    return 0;
}

int WK_SD_CALL WkSdLog(const void *input, void **output, unsigned int refBias)
{
    const u8 *in = input;
    SD_ENTRY *fresh, *e;
    u32 length, hash, i;
    if (!(((const WK_SD_RELATIVE *)in)->Control & WK_SD_SELF_RELATIVE)) return C_BAD_PARAMETER;
    length = WkSdRelativeLength(in);
    if (!length || length > 0xffffffffu - HEADER_BYTES) return C_BAD_PARAMETER;
    hash = hashOf(in, length);
    WkSdLock();
    e = findContent(in, hash, length);
    if (e) addFetch(&e->Refs, (long)refBias);
    WkSdUnlock();
    if (e) {
        *output = copyOf(e);
        return C_OK_STATUS;
    }
    fresh = WkSdAllocate((unsigned long)(HEADER_BYTES + length));
    if (!fresh) return C_NO_RESOURCES;
    for (i = 0; i < length; ++i) copyOf(fresh)[i] = in[i];
    fresh->Next = 0;
    fresh->Refs = (long)refBias;
    fresh->Length = length;
    fresh->Hash = hash;
    WkSdLock();
    e = findContent(copyOf(fresh), hash, length);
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

void WK_SD_CALL WkSdReference(void *descriptor, unsigned int count)
{
    addFetch(&entryOf(descriptor)->Refs, (long)count);
}

void WK_SD_CALL WkSdDereference(void *descriptor, unsigned int count)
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
    { "ObLogSecurityDescriptor", (void *)WkSdLog },
    { "ObReferenceSecurityDescriptor", (void *)WkSdReference },
    { "ObDereferenceSecurityDescriptor", (void *)WkSdDereference },
    { 0, 0 }
};
