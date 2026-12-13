/* The translated unwind table (wkunwv1.h, design record 0127, section 4.2).
 *
 * Layouts follow Microsoft's PE Format specification ("Optional Header (Image
 * Only)", "Section Table", "The .pdata Section") and "x64 exception handling"
 * (struct RUNTIME_FUNCTION, struct UNWIND_INFO, the unwind operation codes and
 * "Chained unwind info structures"):
 * https://learn.microsoft.com/en-us/windows/win32/debug/pe-format
 * https://learn.microsoft.com/en-us/cpp/build/exception-handling-x64
 * The version 2 epilog codes and the NT 5.2 unwinder are as record 0127,
 * section 2, reads them. Every offset read from the file is checked against it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkunwv1.h"

#define UNW_EHANDLER 0x01
#define UNW_UHANDLER 0x02
#define UNW_HANDLERS 0x03
#define UNW_CHAININFO 0x04
#define UNW_RESERVED 0x18
#define UWOP_PUSH_NONVOL 0
#define UWOP_ALLOC_LARGE 1
#define UWOP_EPILOG 6
#define UWOP_SPARE 7
#define UWOP_PUSH_MACHFRAME 10
#define SECTION_MAX 96
#define PUSH_MAX 16

static unsigned long rd32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static unsigned rd16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static void wr32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static int inside(unsigned long offset, unsigned long length, unsigned long size)
{
    return offset <= size && length <= size - offset;
}

typedef struct {
    const unsigned char *File;
    unsigned long Size, Sections, Count, ImageSize, TableRva, TableSize;
} PEFILE;

static int peOpen(PEFILE *pe, const unsigned char *file, unsigned long size)
{
    unsigned long at, opt, optSize;
    pe->File = file;
    pe->Size = size;
    if (!file || !inside(0, 0x40, size) || file[0] != 'M' || file[1] != 'Z') return 0;
    at = rd32(file + 0x3C);
    if (!inside(at, 24, size) || rd32(file + at) != 0x00004550UL || rd16(file + at + 4) != 0x8664) return 0;
    pe->Count = rd16(file + at + 6);
    optSize = rd16(file + at + 20);
    opt = at + 24;
    if (optSize < 112 + 4 * 8 || !inside(opt, optSize, size) || rd16(file + opt) != 0x20B ||
        rd32(file + opt + 108) < 4) return 0;
    pe->ImageSize = rd32(file + opt + 56);
    pe->TableRva = rd32(file + opt + 112 + 3 * 8);
    pe->TableSize = rd32(file + opt + 112 + 3 * 8 + 4);
    pe->Sections = opt + optSize;
    return pe->Count && pe->Count <= SECTION_MAX && inside(pe->Sections, pe->Count * 40UL, size);
}

/* The section holding rva: its start, its virtual end, the end of its bytes in the file and
 * their file offset. 0 for none. */
static int peSection(const PEFILE *pe, unsigned long rva, unsigned long *start, unsigned long *virtualEnd,
                     unsigned long *rawEnd, unsigned long *pointer)
{
    unsigned long i;
    for (i = 0; i < pe->Count; ++i) {
        const unsigned char *sec = pe->File + pe->Sections + 40 * i;
        unsigned long va = rd32(sec + 12), span = rd32(sec + 8), raw = rd32(sec + 16), ptr = rd32(sec + 20);
        if (!span) span = raw;
        if (rva < va || rva - va >= span) continue;
        if (!inside(va, span, pe->ImageSize)) return 0;
        if (raw > span) raw = span;
        if (raw && !inside(ptr, raw, pe->Size)) return 0;
        *start = va;
        *virtualEnd = va + span;
        *rawEnd = va + raw;
        *pointer = ptr;
        return 1;
    }
    return 0;
}

/* length bytes at rva, wholly in one section's bytes in the file; 0 when not. */
static const unsigned char *peBytes(const PEFILE *pe, unsigned long rva, unsigned long length)
{
    unsigned long start, virtualEnd, rawEnd, ptr;
    if (!peSection(pe, rva, &start, &virtualEnd, &rawEnd, &ptr) || !inside(rva, length, rawEnd)) return 0;
    return pe->File + ptr + (rva - start);
}

/* One byte of the mapped image at rva: the file's, zero past its raw data. -1 outside every section. */
static int peByte(const PEFILE *pe, unsigned long rva)
{
    unsigned long start, virtualEnd, rawEnd, ptr;
    const unsigned char *p;
    if (!peSection(pe, rva, &start, &virtualEnd, &rawEnd, &ptr)) return -1;
    if (rva >= rawEnd) return 0;
    p = peBytes(pe, rva, 1);
    return p ? *p : -1;
}

/* ---- the vendor's table ---- */

static unsigned long entryAt(const PEFILE *pe, unsigned long index, unsigned field)
{
    return rd32(peBytes(pe, pe->TableRva + 12 * index + 4 * field, 4));
}

/* The entry whose function holds rva, by the system's binary search; -1 for none. */
static long entryHolding(const PEFILE *pe, unsigned long entries, unsigned long rva)
{
    unsigned long low = 0, high = entries;
    while (low < high) {
        unsigned long middle = low + (high - low) / 2;
        if (rva < entryAt(pe, middle, 0)) high = middle;
        else if (rva >= entryAt(pe, middle, 1)) low = middle + 1;
        else return (long)middle;
    }
    return -1;
}

/* ---- the model of the NT 5.2 epilog scan (record 0127, section 2, item 3) ---- */

/* Whether the scan, started at rva in the function [begin, end) of an entry, takes an epilog
 * there: pops (REX 40-4F optional), then a terminator. Its pops must be pushes[0..count) in that
 * order, and limit (the end of the version 2 epilog, E + S) inside the terminator. */
static int scanTakes(const PEFILE *pe, unsigned long entries, unsigned long begin, unsigned long end, int chained,
                     unsigned long rva, const unsigned char *pushes, unsigned count, unsigned long limit)
{
    unsigned long p = rva, length = 0;
    unsigned popped = 0;
    int c, d, m;

    for (;;) {
        c = peByte(pe, p);
        if (c < 0) return 0;
        if (c >= 0x58 && c <= 0x5F) {
            if (popped >= count || pushes[popped] != (unsigned)(c - 0x58)) return 0;
            ++popped;
            p += 1;
            continue;
        }
        d = peByte(pe, p + 1);
        if (c >= 0x40 && c <= 0x4F && d >= 0x58 && d <= 0x5F) {
            if (popped >= count || pushes[popped] != (unsigned)(((c & 1) << 3) | (d - 0x58))) return 0;
            ++popped;
            p += 2;
            continue;
        }
        break;
    }
    if (popped != count) return 0;
    d = peByte(pe, p + 1);
    if (c == 0xC3) length = 1;
    else if (c == 0xC2) length = 3;
    else if (c == 0xF3 && d == 0xC3) length = 2;
    else if (c == 0xE9 || c == 0xEB) {
        unsigned long target;
        long found;
        if (c == 0xEB) {
            if (d < 0) return 0;
            length = 2;
            target = p + 2 + (unsigned long)(long)(signed char)d;
        } else {
            int i;
            unsigned long rel = 0;
            for (i = 3; i >= 0; --i) {
                int b = peByte(pe, p + 1 + i);
                if (b < 0) return 0;
                rel = rel << 8 | (unsigned long)b;
            }
            length = 5;
            target = (p + 5 + rel) & 0xFFFFFFFFUL;
        }
        /* Inside the function only its own start, and not from a chained record's entry; outside,
         * a function's start or an address no entry holds. An address past the image is taken as
         * no epilog: the system would look it up in another module. */
        if (target >= begin && target < end) {
            if (target != begin || chained) return 0;
        } else {
            if (target >= pe->ImageSize) return 0;
            found = entryHolding(pe, entries, target);
            if (found >= 0 && entryAt(pe, (unsigned long)found, 0) != target) return 0;
        }
    } else if (c == 0xFF && d == 0x25) length = 6;
    else if ((c & 0xF8) == 0x48 && d == 0xFF) {
        m = peByte(pe, p + 2);
        if (m < 0 || (m & 0x38) != 0x20) return 0;
        length = 3;
        if ((m >> 6) != 3 && (m & 7) == 4) {
            int sib = peByte(pe, p + 3);
            if (sib < 0) return 0;
            length += 1;
            if ((m >> 6) == 0 && (sib & 7) == 5) length += 4;
        } else if ((m >> 6) == 0 && (m & 7) == 5) length += 4;
        if ((m >> 6) == 1) length += 1;
        else if ((m >> 6) == 2) length += 4;
    } else return 0;
    /* Every byte of the terminator, immediates and displacements included, in the image's sections. */
    {
        unsigned long k;
        for (k = 0; k < length; ++k)
            if (peByte(pe, p + k) < 0) return 0;
    }
    return p < limit && limit <= p + length;
}

/* ---- one unwind record ---- */

typedef struct {
    unsigned long Rva;
    unsigned Version, Flags, Count, Skip, EvenCount;
    unsigned char Pushes[PUSH_MAX];
    unsigned PushCount;
    int PushesKnown;                    /* every push recorded and no machine frame */
    unsigned long Tail;                 /* the RVA after the codes: the handler's RVA or the chained entry */
    unsigned long DataLength;           /* the handler data copied */
    unsigned long Size;                 /* the translated record's bytes, a multiple of 4 */
} RECORD;

/* Reads the record at rva: version, flags, the leading epilog run and the codes after it. */
static int readRecord(const PEFILE *pe, unsigned long rva, RECORD *r)
{
    static const unsigned char slots[11] = { 1, 2, 1, 1, 2, 3, 0, 0, 2, 3, 1 };
    const unsigned char *info = peBytes(pe, rva, 4), *codes;
    unsigned i;

    r->Rva = rva;
    if ((rva & 3) || !info) return WKUNW_RANGE;
    r->Version = info[0] & 7;
    r->Flags = info[0] >> 3;
    r->Count = info[2];
    if (r->Version != 1 && r->Version != 2) return WKUNW_VERSION;
    if ((r->Flags & UNW_RESERVED) || ((r->Flags & UNW_CHAININFO) && (r->Flags & UNW_HANDLERS))) return WKUNW_VERSION;
    r->EvenCount = (r->Count + 1) & ~1U;
    codes = peBytes(pe, rva, 4 + 2UL * r->EvenCount);
    if (!codes) return WKUNW_RANGE;
    codes += 4;
    r->Skip = 0;
    if (r->Version == 2)
        while (r->Skip < r->Count && (codes[2 * r->Skip + 1] & 0x0F) == UWOP_EPILOG) ++r->Skip;
    r->PushCount = 0;
    r->PushesKnown = 1;
    for (i = r->Skip; i < r->Count;) {
        unsigned op = codes[2 * i + 1] & 0x0F, opInfo = codes[2 * i + 1] >> 4, need;
        if (op > UWOP_PUSH_MACHFRAME || op == UWOP_EPILOG || op == UWOP_SPARE) return WKUNW_CODES;
        need = slots[op];
        if (op == UWOP_ALLOC_LARGE) {
            if (opInfo > 1) return WKUNW_CODES;
            need += opInfo;
        } else if (op == UWOP_PUSH_MACHFRAME) {
            if (opInfo > 1) return WKUNW_CODES;
            r->PushesKnown = 0;
        } else if (op == UWOP_PUSH_NONVOL) {
            if (r->PushCount < PUSH_MAX) r->Pushes[r->PushCount++] = (unsigned char)opInfo;
            else r->PushesKnown = 0;
        }
        if (need > r->Count - i) return WKUNW_CODES;
        i += need;
    }
    r->Tail = rva + 4 + 2UL * r->EvenCount;
    if ((r->Flags & UNW_HANDLERS) && !peBytes(pe, r->Tail, 4)) return WKUNW_RANGE;
    if ((r->Flags & UNW_CHAININFO) && !peBytes(pe, r->Tail, 12)) return WKUNW_RANGE;
    return WKUNW_OK;
}

/* Every version 2 epilog of the function [begin, end) taken by the model of the 5.2 scan at its
 * start, at each of its pops and at its terminator, its pops the prologue's pushes in order. */
static int checkEpilogs(const PEFILE *pe, unsigned long entries, unsigned long begin, unsigned long end,
                        const RECORD *r)
{
    const unsigned char *codes = peBytes(pe, r->Rva + 4, 2UL * r->EvenCount);
    unsigned long size;
    unsigned j;

    if (!r->Skip) return WKUNW_OK;
    if ((r->Flags & UNW_CHAININFO) || !r->PushesKnown) return WKUNW_EPILOG;
    size = codes[0];
    for (j = 0; j < r->Skip; ++j) {
        unsigned long distance, at, k, p;
        if (!j) {
            if (!(codes[1] >> 4 & 1)) continue;         /* no epilog at the end */
            distance = size;
        } else {
            distance = codes[2 * j] | (unsigned long)(codes[2 * j + 1] >> 4) << 8;
            if (!distance) continue;                    /* padding */
        }
        if (!size || distance > end - begin) return WKUNW_EPILOG;
        at = end - distance;
        /* The scan runs only past the prologue (or for a chained record, refused above). */
        {
            const unsigned char *info = peBytes(pe, r->Rva, 4);
            if (at - begin < info[1]) return WKUNW_EPILOG;
        }
        if (at + size > end) return WKUNW_EPILOG;
        /* At the start and after each pop: the pops still to run are the pushes from k on. */
        for (k = 0, p = at; k <= r->PushCount; ++k) {
            int c;
            if (!scanTakes(pe, entries, begin, end, 0, p, r->Pushes + k, r->PushCount - (unsigned)k, at + size))
                return WKUNW_EPILOG;
            if (k == r->PushCount) break;
            c = peByte(pe, p);
            p += (c >= 0x40 && c <= 0x4F) ? 2 : 1;
        }
    }
    return WKUNW_OK;
}

/* ---- the work buffer: (UnwindData, entry index, translated offset) for each entry ---- */

static unsigned long workAt(const unsigned char *work, unsigned long index, unsigned field)
{
    return rd32(work + 12 * index + 4 * field);
}

static void workSwap(unsigned char *work, unsigned long a, unsigned long b)
{
    unsigned i;
    for (i = 0; i < 12; ++i) {
        unsigned char t = work[12 * a + i];
        work[12 * a + i] = work[12 * b + i];
        work[12 * b + i] = t;
    }
}

static int workLess(const unsigned char *work, unsigned long a, unsigned long b)
{
    unsigned long x = workAt(work, a, 0), y = workAt(work, b, 0);
    return x < y || (x == y && workAt(work, a, 1) < workAt(work, b, 1));
}

static void siftDown(unsigned char *work, unsigned long root, unsigned long count)
{
    for (;;) {
        unsigned long child = 2 * root + 1;
        if (child >= count) return;
        if (child + 1 < count && workLess(work, child, child + 1)) ++child;
        if (!workLess(work, root, child)) return;
        workSwap(work, root, child);
        root = child;
    }
}

/* Heap sort by UnwindData, then entry index: no allocation, n log n. */
static void workSort(unsigned char *work, unsigned long count)
{
    unsigned long i;
    for (i = count / 2; i > 0; --i) siftDown(work, i - 1, count);
    for (i = count; i > 1; --i) {
        workSwap(work, 0, i - 1);
        siftDown(work, 0, i - 1);
    }
}

/* The first work index whose UnwindData is above rva (count when none). */
static unsigned long workAbove(const unsigned char *work, unsigned long count, unsigned long rva)
{
    unsigned long low = 0, high = count;
    while (low < high) {
        unsigned long middle = low + (high - low) / 2;
        if (workAt(work, middle, 0) > rva) high = middle;
        else low = middle + 1;
    }
    return low;
}

/* A work index of the record at rva (every entry naming it has the same offset): -1 when no
 * entry names it. */
static long workFind(const unsigned char *work, unsigned long count, unsigned long rva)
{
    unsigned long at = workAbove(work, count, rva);
    return at > 0 && workAt(work, at - 1, 0) == rva ? (long)(at - 1) : -1;
}

int WkUnwCount(const unsigned char *file, unsigned long size, WKUNW_PLAN *plan)
{
    PEFILE pe;
    unsigned long i;

    plan->ImageSize = plan->VendorRva = plan->VendorSize = plan->Entries = 0;
    plan->Translate = 0;
    plan->WorkSize = plan->OutSize = plan->DirectorySize = 0;
    if (!peOpen(&pe, file, size)) return WKUNW_BAD_IMAGE;
    plan->ImageSize = pe.ImageSize;
    plan->VendorRva = pe.TableRva;
    plan->VendorSize = pe.TableSize;
    if (!pe.TableRva && !pe.TableSize) return WKUNW_OK;
    if (pe.TableSize % 12 || !pe.TableSize) return WKUNW_TABLE;
    if (pe.TableSize > WKUNW_TABLE_MAX) return WKUNW_SIZE;
    if ((pe.TableRva & 3) || !peBytes(&pe, pe.TableRva, pe.TableSize)) return WKUNW_RANGE;
    plan->Entries = pe.TableSize / 12;
    plan->WorkSize = plan->Entries * 12;
    plan->DirectorySize = plan->Entries * 12;
    for (i = 0; i < plan->Entries; ++i) {
        unsigned long info = entryAt(&pe, i, 2);
        const unsigned char *b = peBytes(&pe, info, 1);
        if ((info & 3) || !b) return WKUNW_RANGE;
        if ((*b & 7) != 1 && (*b & 7) != 2) return WKUNW_VERSION;
        if ((*b & 7) == 2) plan->Translate = 1;
    }
    return WKUNW_OK;
}

/* The bytes of handler data copied for record r: to the next record or the vendor's table,
 * or the end of its section, at most WKUNW_DATA_MAX. */
static int dataLength(const PEFILE *pe, const unsigned char *work, unsigned long entries, const RECORD *r,
                      unsigned long *length)
{
    unsigned long start = r->Tail + 4, limit, base, virtualEnd, rawEnd, ptr, next;
    if (!peSection(pe, r->Tail, &base, &virtualEnd, &rawEnd, &ptr) || start > virtualEnd) return WKUNW_RANGE;
    limit = virtualEnd;
    if (limit - start > WKUNW_DATA_MAX) limit = start + WKUNW_DATA_MAX;
    next = workAbove(work, entries, start - 1);
    if (next < entries && workAt(work, next, 0) < limit) limit = workAt(work, next, 0);
    if (pe->TableRva >= start && pe->TableRva < limit) limit = pe->TableRva;
    *length = limit - start;
    return WKUNW_OK;
}

int WkUnwPlan(const unsigned char *file, unsigned long size, WKUNW_PLAN *plan, unsigned char *work)
{
    PEFILE pe;
    WKUNW_PLAN check;
    unsigned long i, previous = 0, offset = 0;
    int status = WkUnwCount(file, size, &check);
    RECORD r;

    if (status != WKUNW_OK) return status;
    if (check.Entries != plan->Entries || check.VendorRva != plan->VendorRva ||
        check.VendorSize != plan->VendorSize || check.DirectorySize != plan->DirectorySize ||
        check.WorkSize != plan->WorkSize) return WKUNW_MISMATCH;
    peOpen(&pe, file, size);
    plan->OutSize = plan->DirectorySize;
    if (!plan->Entries) return WKUNW_OK;
    if (!work) return WKUNW_SMALL;
    /* The system's binary search needs the table sorted, without overlap, inside the image. */
    for (i = 0; i < plan->Entries; ++i) {
        unsigned long begin = entryAt(&pe, i, 0), end = entryAt(&pe, i, 1);
        if (begin >= end || begin < previous || end > pe.ImageSize) return WKUNW_TABLE;
        previous = end;
        wr32(work + 12 * i, entryAt(&pe, i, 2));
        wr32(work + 12 * i + 4, i);
        wr32(work + 12 * i + 8, 0);
    }
    workSort(work, plan->Entries);
    for (i = 0; i < plan->Entries; ++i) {
        unsigned long rva = workAt(work, i, 0), index = workAt(work, i, 1);
        int first = !i || workAt(work, i - 1, 0) != rva;
        if (first) {
            status = readRecord(&pe, rva, &r);
            if (status != WKUNW_OK) return status;
            r.DataLength = 0;
            if (r.Flags & UNW_HANDLERS) {
                status = dataLength(&pe, work, plan->Entries, &r, &r.DataLength);
                if (status != WKUNW_OK) return status;
            }
            /* A chained record names its parent's record: it is written once, for an entry. */
            if ((r.Flags & UNW_CHAININFO) &&
                workFind(work, plan->Entries, rd32(peBytes(&pe, r.Tail, 12) + 8)) < 0) return WKUNW_TABLE;
            r.Size = 4 + 2UL * (((r.Count - r.Skip) + 1) & ~1U);
            if (r.Flags & UNW_HANDLERS) r.Size += 4 + ((r.DataLength + 3) & ~3UL);
            if (r.Flags & UNW_CHAININFO) r.Size += 12;
        }
        status = checkEpilogs(&pe, plan->Entries, entryAt(&pe, index, 0), entryAt(&pe, index, 1), &r);
        if (status != WKUNW_OK) return status;
        if (first) {
            wr32(work + 12 * i + 8, offset);
            offset += r.Size;
            if (offset > WKUNW_TABLE_MAX) return WKUNW_SIZE;
        } else {
            wr32(work + 12 * i + 8, workAt(work, i - 1, 2));
        }
    }
    if (offset > WKUNW_TABLE_MAX - plan->DirectorySize) return WKUNW_SIZE;
    plan->OutSize = plan->DirectorySize + offset;
    return WKUNW_OK;
}

int WkUnwBuild(const unsigned char *file, unsigned long size, const WKUNW_PLAN *plan, const unsigned char *work,
               unsigned long tableRva, unsigned char *out, unsigned long outSize)
{
    PEFILE pe;
    WKUNW_PLAN check;
    unsigned long i, records = plan->DirectorySize;
    int status = WkUnwCount(file, size, &check);

    if (status != WKUNW_OK) return status;
    if (check.Entries != plan->Entries || check.VendorRva != plan->VendorRva ||
        check.VendorSize != plan->VendorSize || plan->DirectorySize != plan->Entries * 12 ||
        plan->OutSize < plan->DirectorySize || plan->OutSize > WKUNW_TABLE_MAX) return WKUNW_MISMATCH;
    if (outSize < plan->OutSize || !out || (plan->Entries && !work)) return WKUNW_SMALL;
    if (tableRva & 3 || tableRva > 0xFFFFFFFFUL - plan->OutSize) return WKUNW_MISMATCH;
    peOpen(&pe, file, size);
    for (i = 0; i < plan->OutSize; ++i) out[i] = 0;
    for (i = 0; i < plan->Entries; ++i) {
        unsigned long rva = workAt(work, i, 0), index = workAt(work, i, 1), at = workAt(work, i, 2);
        unsigned char *entry = out + 12 * index;
        RECORD r;
        if (index >= plan->Entries || entryAt(&pe, index, 2) != rva || at > plan->OutSize - records) return WKUNW_MISMATCH;
        wr32(entry, entryAt(&pe, index, 0));
        wr32(entry + 4, entryAt(&pe, index, 1));
        wr32(entry + 8, tableRva + records + at);
        if (i && workAt(work, i - 1, 0) == rva) continue;
        status = readRecord(&pe, rva, &r);
        if (status != WKUNW_OK) return status;
        {
            const unsigned char *from = peBytes(&pe, rva, 4 + 2UL * r.EvenCount);
            unsigned char *to = out + records + at;
            unsigned long count = r.Count - r.Skip, even = (count + 1) & ~1UL, j, tail;
            unsigned long need = 4 + 2 * even;
            if (r.Flags & UNW_HANDLERS) {
                if (dataLength(&pe, work, plan->Entries, &r, &r.DataLength) != WKUNW_OK) return WKUNW_MISMATCH;
                need += 4 + ((r.DataLength + 3) & ~3UL);
            }
            if (r.Flags & UNW_CHAININFO) need += 12;
            if (need > plan->OutSize - records - at) return WKUNW_MISMATCH;
            /* Version 1, the same flags, prologue size, frame register and offset; the codes after
             * the epilog run, CountOfCodes their slots (the padding slot never counted). */
            to[0] = (unsigned char)(r.Flags << 3 | 1);
            to[1] = from[1];
            to[2] = (unsigned char)count;
            to[3] = from[3];
            for (j = 0; j < 2 * count; ++j) to[4 + j] = from[4 + 2 * r.Skip + j];
            tail = 4 + 2 * even;
            if (r.Flags & UNW_HANDLERS) {
                const unsigned char *handler = peBytes(&pe, r.Tail, 4);
                for (j = 0; j < 4; ++j) to[tail + j] = handler[j];
                for (j = 0; j < r.DataLength; ++j) {
                    int b = peByte(&pe, r.Tail + 4 + j);
                    if (b < 0) return WKUNW_RANGE;
                    to[tail + 4 + j] = (unsigned char)b;
                }
            }
            if (r.Flags & UNW_CHAININFO) {
                const unsigned char *chained = peBytes(&pe, r.Tail, 12);
                long parent = workFind(work, plan->Entries, rd32(chained + 8));
                if (parent < 0) return WKUNW_TABLE;
                for (j = 0; j < 8; ++j) to[tail + j] = chained[j];
                wr32(to + tail + 8, tableRva + records + workAt(work, (unsigned long)parent, 2));
            }
        }
    }
    return WKUNW_OK;
}
