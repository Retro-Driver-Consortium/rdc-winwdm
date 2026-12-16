/* Host test of the translated unwind table (kernel/wkunwv1.c, design record
 * 0127, sections 4.2 and 6): PE32+ fixtures of every record shape, every
 * terminator of the NT 5.2 epilog scan and every refusal, and a model of the
 * NT 5.2 prologue loop (record 0127, section 2, item 2) run at every byte of
 * every function: no translated record skips a code by 0 slots, and the frame
 * it gives equals the vendor's record read as version 2.
 *
 * usage: wkunwv1_test                      the fixtures
 *        wkunwv1_test FILE...              the fixtures, then each PE32+ file
 *        wkunwv1_test --hang FILE RVA...   for each RVA (a return address in FILE's image),
 *                                          whether the vendor's record hangs the 5.2 loop there
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kernel/wkunwv1.h"

static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static unsigned long r32(const unsigned char *p) { return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24; }
static unsigned r16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static void w16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void w32(unsigned char *p, unsigned long v) { w16(p, (unsigned)(v & 0xFFFF)); w16(p + 2, (unsigned)(v >> 16)); }

/* ---- a mapped image: the vendor's sections, then the translated table at TableRva ---- */

typedef struct {
    unsigned char *Bytes;
    unsigned long Size, ImageSize, VendorRva, Entries, TableRva;
} IMAGE;

static int mapImage(const unsigned char *file, unsigned long size, unsigned long extra, IMAGE *m)
{
    unsigned long pe = r32(file + 0x3C), opt = pe + 24, sections = opt + r16(file + pe + 20), i;
    unsigned count = r16(file + pe + 6);
    m->ImageSize = r32(file + opt + 56);
    m->VendorRva = r32(file + opt + 112 + 24);
    m->Entries = r32(file + opt + 112 + 28) / 12;
    m->TableRva = (m->ImageSize + 0xFFF) & ~0xFFFUL;
    m->Size = m->TableRva + extra;
    m->Bytes = calloc(1, m->Size + 16);
    if (!m->Bytes) return 0;
    for (i = 0; i < count; ++i) {
        const unsigned char *sec = file + sections + 40 * i;
        unsigned long va = r32(sec + 12), span = r32(sec + 8), raw = r32(sec + 16), ptr = r32(sec + 20);
        if (!span) span = raw;
        if (raw > span) raw = span;
        if (va > m->ImageSize || span > m->ImageSize - va || ptr > size || raw > size - ptr) return 0;
        memcpy(m->Bytes + va, file + ptr, raw);
    }
    return 1;
}

/* ---- the frame an unwind gives, symbolically: a location is a base (0: the stack pointer at the
 * program counter, 1 + r: register r's value there) and an offset; registers and the return
 * address are read from memory at their locations ---- */

typedef struct { int Base; long long Offset; } LOC;
typedef struct {
    LOC Rsp, Rip;
    int Has[16], HasXmm[16];
    LOC Reg[16], Xmm[16];
    int Machine;
} FRAME;

static int sameFrame(const FRAME *a, const FRAME *b)
{
    int i;
    if (a->Rsp.Base != b->Rsp.Base || a->Rsp.Offset != b->Rsp.Offset || a->Rip.Base != b->Rip.Base ||
        a->Rip.Offset != b->Rip.Offset || a->Machine != b->Machine) return 0;
    for (i = 0; i < 16; ++i) {
        if (a->Has[i] != b->Has[i] || a->HasXmm[i] != b->HasXmm[i]) return 0;
        if (a->Has[i] && (a->Reg[i].Base != b->Reg[i].Base || a->Reg[i].Offset != b->Reg[i].Offset)) return 0;
        if (a->HasXmm[i] && (a->Xmm[i].Base != b->Xmm[i].Base || a->Xmm[i].Offset != b->Xmm[i].Offset)) return 0;
    }
    return 1;
}

enum { MODEL_OK, MODEL_HANG, MODEL_BAD };

/* The NT 5.2 prologue loop, as read from the Server 2003 x64 and XP x64 kernels (record 0127,
 * section 2, item 2): a code at or below the offset runs through the table of 11 targets, codes
 * 6 and 7 stepping one slot; a code above it is skipped by the slot table, codes 6 and 7 by 0
 * slots, which never moves the loop: a hang. A chained record goes on to its parent with the
 * offset from the chained entry's start. With v2 set, Microsoft's version 2 reading instead: the
 * leading epilog run skipped (record 0127, section 2), the rest as version 1. */
static int modelPrologue(const IMAGE *m, unsigned long rf, unsigned long pc, int v2, FRAME *f)
{
    static const unsigned char slots52[11] = { 1, 2, 1, 1, 2, 3, 0, 0, 2, 3, 1 };
    LOC cur = { 0, 0 }, establisher = { 0, 0 };
    unsigned long fn = rf;
    int depth;

    memset(f, 0, sizeof(*f));
    for (depth = 0; depth < 33; ++depth) {
        unsigned long begin, info, offset;
        unsigned flags, prolog, count, frame, frameOffset, i = 0, steps = 0;
        const unsigned char *codes;
        if (fn + 12 > m->Size) return MODEL_BAD;
        begin = r32(m->Bytes + fn);
        info = r32(m->Bytes + fn + 8);
        if (info + 4 > m->Size) return MODEL_BAD;
        flags = m->Bytes[info] >> 3;
        prolog = m->Bytes[info + 1];
        count = m->Bytes[info + 2];
        frame = m->Bytes[info + 3] & 15;
        frameOffset = m->Bytes[info + 3] >> 4;
        codes = m->Bytes + info + 4;
        if (info + 4 + 2UL * ((count + 1) & ~1U) + ((flags & 4) ? 12 : 0) > m->Size) return MODEL_BAD;
        offset = pc - begin;
        if (v2 && (m->Bytes[info] & 7) == 2)
            while (i < count && (codes[2 * i + 1] & 15) == 6) ++i;
        if (!depth) {
            /* The establisher frame, from the record the lookup found. */
            if (!frame) establisher.Base = 0;
            else if (offset >= prolog || (flags & 4)) {
                establisher.Base = 1 + (int)frame;
                establisher.Offset = -16LL * frameOffset;
            } else {
                unsigned j = i;
                while (j < count) {
                    unsigned op = codes[2 * j + 1] & 15;
                    if (op == 3 && codes[2 * j] <= offset) {
                        establisher.Base = 1 + (int)frame;
                        establisher.Offset = -16LL * frameOffset;
                        break;
                    }
                    if (op > 10) return MODEL_BAD;
                    if (!slots52[op]) {
                        if (v2) return MODEL_BAD;
                        return MODEL_HANG;
                    }
                    j += slots52[op] + (op == 1 && (codes[2 * j + 1] >> 4) ? 1 : 0);
                }
            }
        }
        while (i < count) {
            unsigned op = codes[2 * i + 1] & 15, opInfo = codes[2 * i + 1] >> 4;
            if (++steps > 1024) return MODEL_HANG;
            if (op > 10) {
                ++i;
                continue;
            }
            if (offset >= codes[2 * i]) {
                switch (op) {
                case 0:
                    f->Has[opInfo] = 1;
                    f->Reg[opInfo] = cur;
                    cur.Offset += 8;
                    i += 1;
                    break;
                case 1:
                    cur.Offset += opInfo ? (long long)r32(codes + 2 * i + 2) : 8LL * r16(codes + 2 * i + 2);
                    i += opInfo ? 3 : 2;
                    break;
                case 2:
                    cur.Offset += 8LL * opInfo + 8;
                    i += 1;
                    break;
                case 3:
                    cur.Base = 1 + (int)frame;
                    cur.Offset = -16LL * frameOffset;
                    i += 1;
                    break;
                case 4:
                    f->Has[opInfo] = 1;
                    f->Reg[opInfo] = establisher;
                    f->Reg[opInfo].Offset += 8LL * r16(codes + 2 * i + 2);
                    i += 2;
                    break;
                case 5:
                    f->Has[opInfo] = 1;
                    f->Reg[opInfo] = establisher;
                    f->Reg[opInfo].Offset += (long long)r32(codes + 2 * i + 2);
                    i += 3;
                    break;
                case 8:
                    f->HasXmm[opInfo] = 1;
                    f->Xmm[opInfo] = establisher;
                    f->Xmm[opInfo].Offset += 16LL * r16(codes + 2 * i + 2);
                    i += 2;
                    break;
                case 9:
                    f->HasXmm[opInfo] = 1;
                    f->Xmm[opInfo] = establisher;
                    f->Xmm[opInfo].Offset += (long long)r32(codes + 2 * i + 2);
                    i += 3;
                    break;
                case 10:
                    f->Machine = 1;
                    f->Rip = cur;
                    f->Rip.Offset += opInfo ? 8 : 0;
                    f->Rsp = f->Rip;
                    f->Rsp.Offset += 24;
                    return MODEL_OK;
                default:                    /* codes 6 and 7: one slot, nothing done */
                    if (v2) return MODEL_BAD;
                    i += 1;
                    break;
                }
            } else {
                if (!slots52[op]) {
                    if (v2) return MODEL_BAD;
                    return MODEL_HANG;
                }
                i += slots52[op] + (op == 1 && opInfo ? 1 : 0);
            }
        }
        if (!(flags & 4)) break;
        fn = info + 4 + 2UL * ((count + 1) & ~1U);
    }
    if (depth == 33) return MODEL_BAD;
    f->Rip = cur;
    f->Rsp = cur;
    f->Rsp.Offset += 8;
    return MODEL_OK;
}

/* The NT 5.2 scan's own unwinding of an epilog from pc: each pop restores a register from the
 * stack, the terminator returns. MODEL_BAD when the bytes are not pops then a terminator. */
static int modelScan(const IMAGE *m, unsigned long pc, FRAME *f)
{
    LOC cur = { 0, 0 };
    unsigned long p = pc;
    memset(f, 0, sizeof(*f));
    for (;;) {
        unsigned c = m->Bytes[p], d = m->Bytes[p + 1];
        if (c >= 0x58 && c <= 0x5F) {
            f->Has[c - 0x58] = 1;
            f->Reg[c - 0x58] = cur;
            cur.Offset += 8;
            p += 1;
        } else if (c >= 0x40 && c <= 0x4F && d >= 0x58 && d <= 0x5F) {
            unsigned r = ((c & 1) << 3) | (d - 0x58);
            f->Has[r] = 1;
            f->Reg[r] = cur;
            cur.Offset += 8;
            p += 2;
        } else break;
    }
    {
        unsigned c = m->Bytes[p], d = m->Bytes[p + 1];
        if (!(c == 0xC3 || c == 0xC2 || (c == 0xF3 && d == 0xC3) || c == 0xE9 || c == 0xEB ||
              (c == 0xFF && d == 0x25) || ((c & 0xF8) == 0x48 && d == 0xFF && (m->Bytes[p + 2] & 0x38) == 0x20))) return MODEL_BAD;
    }
    f->Rip = cur;
    f->Rsp = cur;
    f->Rsp.Offset += 8;
    return MODEL_OK;
}

/* The vendor's version 2 epilogs of the entry at rf: starts, and the size S. */
static unsigned epilogs(const IMAGE *m, unsigned long rf, unsigned long *starts, unsigned max, unsigned long *size)
{
    unsigned long end = r32(m->Bytes + rf + 4), info = r32(m->Bytes + rf + 8);
    const unsigned char *codes = m->Bytes + info + 4;
    unsigned count = m->Bytes[info + 2], k = 0, n = 0, j;
    if ((m->Bytes[info] & 7) != 2) return 0;
    while (k < count && (codes[2 * k + 1] & 15) == 6) ++k;
    if (!k) return 0;
    *size = codes[0];
    for (j = 0; j < k && n < max; ++j) {
        unsigned long distance;
        if (!j) {
            if (!(codes[1] >> 4 & 1)) continue;
            distance = *size;
        } else {
            distance = codes[2 * j] | (unsigned long)(codes[2 * j + 1] >> 4) << 8;
            if (!distance) continue;
        }
        starts[n++] = end - distance;
    }
    return n;
}

/* Microsoft's version 2 reading inside an epilog: the pops still to run are the prologue's pushes
 * after those already run (counted in the bytes from the epilog's start), then the return. */
static int modelV2Epilog(const IMAGE *m, unsigned long rf, unsigned long start, unsigned long pc, FRAME *f)
{
    unsigned long info = r32(m->Bytes + rf + 8), p = start;
    const unsigned char *codes = m->Bytes + info + 4;
    unsigned count = m->Bytes[info + 2], k = 0, i, done = 0, n = 0;
    unsigned char pushes[16];
    LOC cur = { 0, 0 };

    while (k < count && (codes[2 * k + 1] & 15) == 6) ++k;
    for (i = k; i < count;) {
        unsigned op = codes[2 * i + 1] & 15, opInfo = codes[2 * i + 1] >> 4;
        static const unsigned char slots[11] = { 1, 2, 1, 1, 2, 3, 2, 3, 2, 3, 1 };
        if (op == 0 && n < 16) pushes[n++] = (unsigned char)opInfo;
        i += slots[op > 10 ? 0 : op] + (op == 1 && opInfo ? 1 : 0);
    }
    while (p < pc) {
        unsigned c = m->Bytes[p], d = m->Bytes[p + 1];
        if (c >= 0x58 && c <= 0x5F) p += 1;
        else if (c >= 0x40 && c <= 0x4F && d >= 0x58 && d <= 0x5F) p += 2;
        else break;
        ++done;
    }
    if (p != pc || done > n) return MODEL_BAD;
    memset(f, 0, sizeof(*f));
    for (i = done; i < n; ++i) {
        f->Has[pushes[i]] = 1;
        f->Reg[pushes[i]] = cur;
        cur.Offset += 8;
    }
    f->Rip = cur;
    f->Rsp = cur;
    f->Rsp.Offset += 8;
    return MODEL_OK;
}

static int verbose = 1;

typedef struct {
    unsigned long Functions, Positions, EpilogPoints, Hazards, Hangs, Differs, Bad;
} SWEEP;

/* Every byte of every function: outside the version 2 epilogs the translated record, run by the
 * 5.2 loop, terminates and gives the version 2 frame, and the vendor's record gives the same
 * frame wherever it does not hang; at each epilog's start, after each of its pops and at its
 * terminator, the 5.2 scan's unwinding equals the version 2 epilog's. */
static void sweep(const IMAGE *m, SWEEP *s)
{
    unsigned long e;
    memset(s, 0, sizeof(*s));
    for (e = 0; e < m->Entries; ++e) {
        unsigned long vrf = m->VendorRva + 12 * e, trf = m->TableRva + 12 * e;
        unsigned long begin = r32(m->Bytes + vrf), end = r32(m->Bytes + vrf + 4), pc, size = 0;
        unsigned long starts[64];
        unsigned n = epilogs(m, vrf, starts, 64, &size), j;
        ++s->Functions;
        for (pc = begin; pc < end; ++pc) {
            FRAME t, v, o;
            int inEpilog = 0, rt, rv, ro;
            for (j = 0; j < n; ++j)
                if (pc >= starts[j] && pc < starts[j] + size) inEpilog = 1 + (int)j;
            ++s->Positions;
            if (inEpilog) {
                unsigned long start = starts[inEpilog - 1], p = start;
                /* Only instruction starts: the epilog's start, after each pop, the terminator. */
                while (p < pc) {
                    unsigned c = m->Bytes[p], d = m->Bytes[p + 1];
                    if (c >= 0x58 && c <= 0x5F) p += 1;
                    else if (c >= 0x40 && c <= 0x4F && d >= 0x58 && d <= 0x5F) p += 2;
                    else break;
                }
                if (p != pc) continue;
                ++s->EpilogPoints;
                if (modelScan(m, pc, &t) != MODEL_OK || modelV2Epilog(m, vrf, start, pc, &v) != MODEL_OK) {
                    ++s->Bad;
                    continue;
                }
                if (!sameFrame(&t, &v)) {
                    ++s->Differs;
                    if (verbose) printf("  epilog differs at %08lx\n", pc);
                }
                continue;
            }
            rt = modelPrologue(m, trf, pc, 0, &t);
            rv = modelPrologue(m, vrf, pc, 1, &v);
            ro = modelPrologue(m, vrf, pc, 0, &o);
            if (rt == MODEL_HANG) {
                ++s->Hangs;
                if (verbose) printf("  translated hangs at %08lx\n", pc);
                continue;
            }
            if (rt != MODEL_OK || rv != MODEL_OK || ro == MODEL_BAD) {
                ++s->Bad;
                if (verbose) printf("  model refused at %08lx: %d %d %d\n", pc, rt, rv, ro);
                continue;
            }
            if (!sameFrame(&t, &v) || (ro != MODEL_HANG && !sameFrame(&t, &o))) {
                ++s->Differs;
                if (verbose) printf("  frames differ at %08lx\n", pc);
            }
            if (ro == MODEL_HANG) ++s->Hazards;
        }
    }
}

/* Translates file and maps it with its table; 0 when the translation refuses it. */
static int translate(const unsigned char *file, unsigned long size, IMAGE *m, WKUNW_PLAN *plan, int *status)
{
    unsigned char *work;
    *status = WkUnwCount(file, size, plan);
    if (*status != WKUNW_OK) return 0;
    work = malloc(plan->WorkSize + 1);
    if (!work) {
        *status = WKUNW_SMALL;
        return 0;
    }
    *status = WkUnwPlan(file, size, plan, work);
    if (*status == WKUNW_OK && !mapImage(file, size, plan->OutSize, m)) *status = WKUNW_RANGE;
    if (*status == WKUNW_OK)
        *status = WkUnwBuild(file, size, plan, work, m->TableRva, m->Bytes + m->TableRva, plan->OutSize);
    free(work);
    return *status == WKUNW_OK;
}

/* ---- PE32+ fixtures: .text 0x1000, .rdata 0x2000 (the unwind records), .pdata 0x3000 ---- */

#define FIX_BYTES 0x1400
static unsigned char fx[FIX_BYTES];
static unsigned long textAt, dataAt, entries;

static void fixSection(unsigned index, const char *name, unsigned long va, unsigned long raw, unsigned long ptr,
                       unsigned long flags)
{
    unsigned char *sec = fx + 0x40 + 24 + 0xF0 + 40 * index;
    memcpy(sec, name, strlen(name));
    w32(sec + 8, raw);
    w32(sec + 12, va);
    w32(sec + 16, raw);
    w32(sec + 20, ptr);
    w32(sec + 36, flags);
}

static void fixStart(void)
{
    unsigned char *opt = fx + 0x58;
    memset(fx, 0, sizeof(fx));
    fx[0] = 'M'; fx[1] = 'Z';
    w32(fx + 0x3C, 0x40);
    w32(fx + 0x40, 0x4550);
    w16(fx + 0x44, 0x8664);
    w16(fx + 0x46, 3);
    w16(fx + 0x54, 0xF0);
    w16(opt, 0x20B);
    w32(opt + 32, 0x1000);
    w32(opt + 36, 0x200);
    w32(opt + 56, 0x4000);
    w32(opt + 60, 0x400);
    w32(opt + 108, 16);
    fixSection(0, ".text", 0x1000, 0x800, 0x400, 0x60000020);
    fixSection(1, ".rdata", 0x2000, 0x600, 0xC00, 0x40000040);
    fixSection(2, ".pdata", 0x3000, 0x200, 0x1200, 0x40000040);
    memset(fx + 0x400, 0xCC, 0x800);
    textAt = 0x1000;
    dataAt = 0x2000;
    entries = 0;
}

static unsigned char *at(unsigned long rva)
{
    if (rva >= 0x3000) return fx + 0x1200 + (rva - 0x3000);
    if (rva >= 0x2000) return fx + 0xC00 + (rva - 0x2000);
    return fx + 0x400 + (rva - 0x1000);
}

static unsigned long code(const unsigned char *bytes, unsigned long n)
{
    unsigned long rva = textAt;
    memcpy(at(rva), bytes, n);
    textAt += n;
    return rva;
}

/* An unwind record: codes as (CodeOffset, op | OpInfo << 4) pairs, then tail bytes. */
static unsigned long record(unsigned version, unsigned flags, unsigned prolog, unsigned frame,
                            const unsigned char *codes, unsigned count, const unsigned char *tail, unsigned tailBytes)
{
    unsigned long rva = (dataAt + 3) & ~3UL;
    unsigned char *p = at(rva);
    unsigned even = (count + 1) & ~1U;
    p[0] = (unsigned char)(version | flags << 3);
    p[1] = (unsigned char)prolog;
    p[2] = (unsigned char)count;
    p[3] = (unsigned char)frame;
    if (count) memcpy(p + 4, codes, 2UL * count);
    if (tailBytes) memcpy(p + 4 + 2 * even, tail, tailBytes);
    dataAt = rva + 4 + 2 * even + tailBytes;
    return rva;
}

static void entry(unsigned long begin, unsigned long end, unsigned long info)
{
    unsigned char *p = at(0x3000 + 12 * entries++);
    w32(p, begin);
    w32(p + 4, end);
    w32(p + 8, info);
}

static void fixEnd(void)
{
    w32(fx + 0x58 + 112 + 24, 0x3000);
    w32(fx + 0x58 + 112 + 28, 12 * entries);
}

static unsigned long fixEntryUnwind(unsigned long index) { return r32(at(0x3000 + 12 * index + 8)); }

/* A function of this shape: push rbx; sub rsp, 20h; nop; call; nop; add rsp, 20h; pop rbx;
 * then term (n bytes). Its start, its epilog's start (the pop) and its end. */
static unsigned long simple(const unsigned char *term, unsigned n, unsigned long *epilog, unsigned long *end)
{
    static const unsigned char body[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x90, 0xE8, 0, 0, 0, 0, 0x90,
                                          0x48, 0x83, 0xC4, 0x20 };
    unsigned long begin = code(body, sizeof(body));
    static const unsigned char pop[] = { 0x5B };
    *epilog = code(pop, 1);
    code(term, n);
    *end = textAt;
    return begin;
}

/* The version 2 record of simple(): an epilog at the end of size S, then
 * UWOP_ALLOC_SMALL 0x20 at 6 and UWOP_PUSH_NONVOL rbx at 2. */
static unsigned long simpleRecord(unsigned size, unsigned flags, const unsigned char *tail, unsigned tailBytes)
{
    unsigned char codes[] = { (unsigned char)size, 0x16, 6, 0x32, 2, 0x30 };
    return record(2, flags, 6, 0, codes, 3, tail, tailBytes);
}

static const unsigned char RET[] = { 0xC3 };

static int fixStatus(void)
{
    WKUNW_PLAN plan;
    IMAGE m;
    int status;
    memset(&m, 0, sizeof(m));
    fixEnd();
    translate(fx, sizeof(fx), &m, &plan, &status);
    free(m.Bytes);
    return status;
}

/* ---- the fixtures ---- */

static void versionOne(void)
{
    WKUNW_PLAN plan;
    unsigned long e, end;
    unsigned char codes[] = { 6, 0x32, 2, 0x30 };
    fixStart();
    {
        unsigned long begin = simple(RET, 1, &e, &end);
        entry(begin, end, record(1, 0, 6, 0, codes, 2, NULL, 0));
    }
    fixEnd();
    CHECK(WkUnwCount(fx, sizeof(fx), &plan) == WKUNW_OK && plan.Entries == 1 && !plan.Translate);
    CHECK(plan.DirectorySize == 12 && plan.WorkSize == 12);
    /* No directory at all: nothing to translate. */
    w32(fx + 0x58 + 112 + 24, 0);
    w32(fx + 0x58 + 112 + 28, 0);
    CHECK(WkUnwCount(fx, sizeof(fx), &plan) == WKUNW_OK && !plan.Entries && !plan.Translate);
}

static void shapes(void)
{
    static const unsigned char handlerData[12] = { 1, 0, 0, 0, 0x10, 0x10, 0, 0, 0x20, 0x10, 0, 0 };
    WKUNW_PLAN plan;
    IMAGE m;
    SWEEP s;
    int status;
    unsigned long b1, e1, end1, b2, e2, end2, mid, b3, e3, end3, b4, e4, end4, b5, e5, end5, b6, end6, b7, end7;
    unsigned long r1, r2, r3, r4, r6, r7, handler, tail, chainParent;
    unsigned char t[16];

    fixStart();
    handler = code(RET, 1);
    /* 1: version 1, kept as it is. */
    {
        unsigned char codes[] = { 6, 0x32, 2, 0x30 };
        b1 = simple(RET, 1, &e1, &end1);
        r1 = record(1, 0, 6, 0, codes, 2, NULL, 0);
    }
    /* 2: version 2 with two epilogs, one in the middle, one at the end, and a padding code:
     * push rbp; push rdi; sub rsp, 28h; ...; add rsp, 28h; pop rdi; pop rbp; ret; ...; again. */
    {
        static const unsigned char pro[] = { 0x55, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x90, 0xE8, 0, 0, 0, 0, 0x85, 0xC0,
                                             0x75, 0x08, 0x48, 0x83, 0xC4, 0x28 };
        static const unsigned char epi[] = { 0x5F, 0x5D, 0xC3 };
        static const unsigned char more[] = { 0x90, 0xE8, 0, 0, 0, 0, 0x48, 0x83, 0xC4, 0x28 };
        unsigned char codes[12];
        b2 = code(pro, sizeof(pro));
        mid = code(epi, 3);
        code(more, sizeof(more));
        e2 = code(epi, 3);
        end2 = textAt;
        codes[0] = 3; codes[1] = 0x16;                       /* S = 3, an epilog at the end */
        codes[2] = (unsigned char)(end2 - mid); codes[3] = (unsigned char)(0x06 | ((end2 - mid) >> 8) << 4);
        codes[4] = 0; codes[5] = 0x06;                       /* padding */
        codes[6] = 6; codes[7] = 0x42;                       /* UWOP_ALLOC_SMALL 0x28 */
        codes[8] = 2; codes[9] = 0x70;                       /* UWOP_PUSH_NONVOL rdi */
        codes[10] = 1; codes[11] = 0x50;                     /* UWOP_PUSH_NONVOL rbp */
        r2 = record(2, 0, 6, 0, codes, 6, NULL, 0);
    }
    /* 3: version 2 with a handler and its data, the function ending in a tail jump to function 1. */
    {
        unsigned char jump[5] = { 0xE9 };
        unsigned char tailBytes[16];
        unsigned long here;
        b3 = simple(jump, 5, &e3, &end3);
        here = end3;
        w32(at(here - 4), (b1 - here) & 0xFFFFFFFFUL);
        w32(tailBytes, handler);
        memcpy(tailBytes + 4, handlerData, 12);
        r3 = simpleRecord(6, 1, tailBytes, 16);
    }
    /* 4 and 5: two functions naming one version 2 record, written once. */
    b4 = simple(RET, 1, &e4, &end4);
    b5 = simple(RET, 1, &e5, &end5);
    r4 = simpleRecord(2, 0, NULL, 0);
    /* 6 and 7: a frame register, and a chained record for the second part of function 6. */
    {
        /* push rbp; sub rsp, 30h; lea rbp, [rsp+20h]; ...; lea rsp, [rbp+10h]; pop rbp; ret */
        static const unsigned char pro[] = { 0x55, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x6C, 0x24, 0x20, 0x90, 0xE8, 0, 0, 0, 0 };
        static const unsigned char part[] = { 0x90, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x65, 0x10, 0x5D, 0xC3 };
        /* an epilog run with no epilog at the end (the epilog is the second part's), then
         * UWOP_SET_FPREG at 10, UWOP_ALLOC_SMALL 0x30 at 5, UWOP_PUSH_NONVOL rbp at 1 */
        unsigned char codes[] = { 2, 0x06, 10, 0x03, 5, 0x52, 1, 0x50 };
        unsigned char chain[12];
        b6 = code(pro, sizeof(pro));
        end6 = textAt;
        b7 = code(part, sizeof(part));
        end7 = textAt;
        /* frame register rbp (5) at offset 2 * 16 */
        r6 = record(2, 0, 10, 0x25, codes, 4, NULL, 0);
        /* the chained record: version 2, no codes of its own, its parent 6 */
        chainParent = r6;
        w32(chain, b6);
        w32(chain + 4, end6);
        w32(chain + 8, chainParent);
        r7 = record(2, 4, 0, 0, NULL, 0, chain, 12);
        /* The second part's epilog is the parent's: the 5.2 scan reads it from the bytes. */
    }
    entry(b1, end1, r1);
    entry(b2, end2, r2);
    entry(b3, end3, r3);
    entry(b4, end4, r4);
    entry(b5, end5, r4);
    entry(b6, end6, r6);
    entry(b7, end7, r7);
    fixEnd();
    memset(&m, 0, sizeof(m));
    CHECK(translate(fx, sizeof(fx), &m, &plan, &status));
    CHECK(status == WKUNW_OK && plan.Translate && plan.Entries == 7 && plan.DirectorySize == 84);
    if (status != WKUNW_OK) { free(m.Bytes); return; }
    {
        const unsigned char *table = m.Bytes + m.TableRva;
        unsigned long t1 = r32(table + 8), t2 = r32(table + 20), t3 = r32(table + 32), t4 = r32(table + 44),
                      t5 = r32(table + 56), t6 = r32(table + 68), t7 = r32(table + 80);
        const unsigned char *x;
        /* Every entry keeps its function; its record is in the table, after the entries. */
        CHECK(r32(table) == b1 && r32(table + 4) == end1 && r32(table + 72) == b7 && r32(table + 76) == end7);
        CHECK(t1 >= m.TableRva + 84 && t7 < m.TableRva + plan.OutSize);
        /* 1: version 1, the same bytes. */
        CHECK(!memcmp(m.Bytes + t1, m.Bytes + r1, 8));
        /* 2: version 1, the three epilog codes dropped, CountOfCodes 3, padded to 4 slots with a zero slot. */
        x = m.Bytes + t2;
        CHECK(x[0] == 1 && x[1] == 6 && x[2] == 3 && x[3] == 0);
        CHECK(!memcmp(x + 4, m.Bytes + r2 + 4 + 6, 6) && x[10] == 0 && x[11] == 0);
        /* 3: the handler's RVA and its data, up to the next record. */
        x = m.Bytes + t3;
        CHECK(x[0] == (1 | 1 << 3) && x[2] == 2 && r32(x + 8) == handler && !memcmp(x + 12, handlerData, 12));
        tail = r4 - (r3 + 4 + 8 + 4);
        CHECK(t4 - t3 == 4 + 4 + 4 + ((tail + 3) & ~3UL));
        /* 4 and 5: one record. */
        CHECK(t4 == t5);
        /* 6: byte 3, the frame register and its offset, kept. */
        x = m.Bytes + t6;
        CHECK(x[0] == 1 && x[1] == 10 && x[2] == 3 && x[3] == 0x25);
        /* 7: the chained entry names the translated parent. */
        x = m.Bytes + t7;
        CHECK(x[0] == (1 | 4 << 3) && x[2] == 0 && r32(x + 4) == b6 && r32(x + 8) == end6 && r32(x + 12) == t6);
        memcpy(t, x, 16);
    }
    /* The model: every byte of every function. */
    sweep(&m, &s);
    printf("fixtures: functions=%lu positions=%lu epilog points=%lu vendor hangs=%lu\n",
           s.Functions, s.Positions, s.EpilogPoints, s.Hazards);
    CHECK(s.Functions == 7 && !s.Hangs && !s.Differs && !s.Bad && s.Hazards > 0);
    CHECK(s.EpilogPoints == 3 + 3 + 2 + 2 + 2);
    /* The vendor's record of 2 hangs the loop in its prologue (its first epilog code above the offset). */
    {
        FRAME f;
        CHECK(modelPrologue(&m, m.VendorRva + 12, b2 + 1, 0, &f) == MODEL_HANG);
        CHECK(modelPrologue(&m, m.TableRva + 12, b2 + 1, 0, &f) == MODEL_OK && f.Has[5] && !f.Has[7]);
    }
    (void)e1; (void)e2; (void)e3; (void)e4; (void)e5;
    /* Deterministic: the same table again, and a small buffer refused. */
    {
        unsigned char *work = malloc(plan.WorkSize), *out = malloc(plan.OutSize);
        WKUNW_PLAN again = plan;
        CHECK(WkUnwPlan(fx, sizeof(fx), &again, work) == WKUNW_OK && again.OutSize == plan.OutSize);
        CHECK(WkUnwBuild(fx, sizeof(fx), &again, work, m.TableRva, out, plan.OutSize) == WKUNW_OK);
        CHECK(!memcmp(out, m.Bytes + m.TableRva, plan.OutSize));
        CHECK(WkUnwBuild(fx, sizeof(fx), &again, work, m.TableRva, out, plan.OutSize - 1) == WKUNW_SMALL);
        again.Entries = 6;
        CHECK(WkUnwBuild(fx, sizeof(fx), &again, work, m.TableRva, out, plan.OutSize) == WKUNW_MISMATCH);
        CHECK(WkUnwPlan(fx, sizeof(fx), &again, work) == WKUNW_MISMATCH);
        free(work);
        free(out);
    }
    (void)t;
    free(m.Bytes);
}

/* One function of simple()'s shape ending in term, as a version 2 record with an epilog at the
 * end of size S; another function at 0x1400, and an entry-less gap at 0x1600. */
static int terminator(const unsigned char *term, unsigned n, unsigned size, unsigned long jumpAt, unsigned long target,
                      int rel8)
{
    unsigned long e, end, begin;
    fixStart();
    begin = simple(term, n, &e, &end);
    if (jumpAt) {
        unsigned long site = e + 1 + jumpAt;
        if (rel8) *at(site) = (unsigned char)(target - (site + 1));
        else w32(at(site), (target - (site + 4)) & 0xFFFFFFFFUL);
    }
    entry(begin, end, simpleRecord(size, 0, NULL, 0));
    {
        unsigned long other = 0x1400, r;
        textAt = other;
        r = simpleRecord(2, 0, NULL, 0);
        begin = simple(RET, 1, &e, &end);
        entry(begin, end, r);
    }
    return fixStatus();
}

/* simple()'s shape with a middle epilog ending in term (n bytes) and an epilog at the end ending in
 * last (n2 bytes), both of the size S given (the last's must be exact). */
static int middle(const unsigned char *term, unsigned n, const unsigned char *last, unsigned n2, unsigned size)
{
    static const unsigned char pro[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x90, 0xE8, 0, 0, 0, 0,
                                         0x48, 0x83, 0xC4, 0x20, 0x5B };
    static const unsigned char more[] = { 0x90, 0x48, 0x83, 0xC4, 0x20, 0x5B };
    unsigned long begin, mid, end;
    unsigned char codes[8];
    fixStart();
    begin = code(pro, sizeof(pro));
    mid = textAt - 1;
    code(term, n);
    code(more, sizeof(more));
    code(last, n2);
    end = textAt;
    codes[0] = (unsigned char)size; codes[1] = 0x16;
    codes[2] = (unsigned char)(end - mid); codes[3] = 0x06;
    codes[4] = 6; codes[5] = 0x32;
    codes[6] = 2; codes[7] = 0x30;
    entry(begin, end, record(2, 0, 6, 0, codes, 4, NULL, 0));
    return fixStatus();
}

static void terminators(void)
{
    static const unsigned char retn[] = { 0xC2, 0x08, 0x00 }, repret[] = { 0xF3, 0xC3 };
    static const unsigned char jmprip[] = { 0xFF, 0x25, 0, 0, 0, 0 }, rexrip[] = { 0x48, 0xFF, 0x25, 0, 0, 0, 0 };
    static const unsigned char reg[] = { 0x49, 0xFF, 0xE3 }, disp8[] = { 0x49, 0xFF, 0x63, 0x10 };
    static const unsigned char disp32[] = { 0x4F, 0xFF, 0xA3, 0, 1, 0, 0 }, sib[] = { 0x48, 0xFF, 0x24, 0x25, 0, 0x10, 0, 0 };
    static const unsigned char sibbase[] = { 0x48, 0xFF, 0x64, 0x24, 0x08 };
    static const unsigned char rexb[] = { 0x41, 0xFF, 0xE3 }, notjmp[] = { 0x48, 0xFF, 0xD0 };
    static const unsigned char near32[] = { 0xE9, 0, 0, 0, 0 }, near8[] = { 0xEB, 0 };
    static const unsigned char call[] = { 0xE8, 0, 0, 0, 0 };

    CHECK(terminator(RET, 1, 2, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(retn, 3, 4, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(repret, 2, 3, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(jmprip, 6, 7, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(rexrip, 7, 8, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(reg, 3, 4, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(disp8, 4, 5, 0, 0, 0) == WKUNW_OK);          /* pop rdi; jmp [r11+10h] in the library */
    CHECK(terminator(disp32, 7, 8, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(sib, 8, 9, 0, 0, 0) == WKUNW_OK);
    CHECK(terminator(sibbase, 5, 6, 0, 0, 0) == WKUNW_OK);
    /* Tail jumps: to another function's start, to an address no entry holds, to its own start. */
    CHECK(terminator(near32, 5, 6, 1, 0x1400, 0) == WKUNW_OK);
    CHECK(terminator(near32, 5, 6, 1, 0x1600, 0) == WKUNW_OK);
    CHECK(terminator(near32, 5, 6, 1, 0x1000, 0) == WKUNW_OK);
    CHECK(terminator(near8, 2, 3, 1, 0x1000, 1) == WKUNW_OK);
    /* Not taken by the 5.2 scan: refused. */
    CHECK(terminator(rexb, 3, 4, 0, 0, 0) == WKUNW_EPILOG);       /* REX without W */
    CHECK(terminator(notjmp, 3, 4, 0, 0, 0) == WKUNW_EPILOG);     /* FF /2, a call */
    CHECK(terminator(call, 5, 6, 0, 0, 0) == WKUNW_EPILOG);
    CHECK(terminator(near32, 5, 6, 1, 0x1404, 0) == WKUNW_EPILOG); /* into another function's body */
    CHECK(terminator(near32, 5, 6, 1, 0x1002, 0) == WKUNW_EPILOG); /* into its own body */
    CHECK(terminator(near32, 5, 6, 1, 0x7000, 0) == WKUNW_EPILOG); /* past the image */
    CHECK(terminator(near8, 2, 3, 1, 0x1004, 1) == WKUNW_EPILOG);
    CHECK(terminator(RET, 1, 3, 0, 0, 0) == WKUNW_EPILOG);        /* an epilog at the end starting before the pop */
    CHECK(terminator(retn, 3, 1, 0, 0, 0) == WKUNW_EPILOG);       /* ... or inside the terminator */
    /* A middle epilog: E + S inside its terminator, past it, at its start. */
    CHECK(middle(retn, 3, RET, 1, 2) == WKUNW_OK);
    CHECK(middle(RET, 1, retn, 3, 4) == WKUNW_EPILOG);
    CHECK(middle(retn, 3, RET, 1, 1) == WKUNW_EPILOG);
}

static void refusals(void)
{
    unsigned long e, end, begin;
    unsigned char codes[8];
    WKUNW_PLAN plan;

    /* pops that are not the pushes: pop rsi where rbx was pushed */
    fixStart();
    {
        static const unsigned char popRsi[] = { 0x5E, 0xC3 };
        begin = simple(RET, 1, &e, &end);
        memcpy(at(e), popRsi, 2);
        entry(begin, end, simpleRecord(2, 0, NULL, 0));
    }
    CHECK(fixStatus() == WKUNW_EPILOG);
    /* a terminator whose last byte lies past its section (ret 8 at the end of .text) */
    fixStart();
    {
        static const unsigned char retn[] = { 0xC2, 0x08, 0x00 };
        textAt = 0x1800 - 20;
        begin = simple(retn, 3, &e, &end);
        entry(begin, end, simpleRecord(4, 0, NULL, 0));
    }
    CHECK(end == 0x1801 && fixStatus() == WKUNW_EPILOG);
    /* an epilog inside the prologue */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, end, simpleRecord((unsigned)(end - begin - 2), 0, NULL, 0));
    CHECK(fixStatus() == WKUNW_EPILOG);
    /* a version 2 epilog in a chained record */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    {
        unsigned char chain[12];
        unsigned char c1[] = { 6, 0x32, 2, 0x30 }, c2[] = { 2, 0x16 };
        unsigned long parent = record(1, 0, 6, 0, c1, 2, NULL, 0);
        w32(chain, begin); w32(chain + 4, end); w32(chain + 8, parent);
        entry(begin, end - 1, parent);
        entry(end - 1, end, record(2, 4, 0, 0, c2, 1, chain, 12));
    }
    CHECK(fixStatus() == WKUNW_EPILOG);
    /* version 3 */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, end, record(3, 0, 6, 0, codes, 0, NULL, 0));
    CHECK(fixStatus() == WKUNW_VERSION);
    /* a flag version 1 does not define, and a handler with a chain */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, end, record(1, 8, 6, 0, codes, 0, NULL, 0));
    CHECK(fixStatus() == WKUNW_VERSION);
    /* an epilog code after another code */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    codes[0] = 2; codes[1] = 0x30; codes[2] = 2; codes[3] = 0x16;
    entry(begin, end, record(2, 0, 6, 0, codes, 2, NULL, 0));
    CHECK(fixStatus() == WKUNW_CODES);
    /* code 7, and an epilog code in version 1 */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    codes[0] = 2; codes[1] = 0x07; codes[2] = 2; codes[3] = 0x30;
    entry(begin, end, record(2, 0, 6, 0, codes, 2, NULL, 0));
    CHECK(fixStatus() == WKUNW_CODES);
    fixStart();
    begin = simple(RET, 1, &e, &end);
    codes[0] = 2; codes[1] = 0x16; codes[2] = 2; codes[3] = 0x30;
    entry(begin, end, record(1, 0, 6, 0, codes, 2, NULL, 0));
    CHECK(fixStatus() == WKUNW_CODES);
    /* operands past the count: UWOP_ALLOC_LARGE with one slot */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    codes[0] = 6; codes[1] = 0x01;
    entry(begin, end, record(1, 0, 6, 0, codes, 1, NULL, 0));
    CHECK(fixStatus() == WKUNW_CODES);
    /* The same missing operand in version 2, after a one-slot epilog descriptor. */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    codes[0] = 2; codes[1] = 0x16; codes[2] = 6; codes[3] = 0x01;
    entry(begin, end, record(2, 0, 6, 0, codes, 2, NULL, 0));
    CHECK(fixStatus() == WKUNW_CODES);
    /* The record header fits at the end of .rdata, with no room for its counted slots. */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    dataAt = 0x25FC;
    entry(begin, end, record(2, 0, 6, 0, NULL, 0, NULL, 0));
    at(0x25FC)[2] = 1;
    CHECK(fixStatus() == WKUNW_RANGE);
    /* a record outside the file's sections, and an unaligned one */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, end, 0x2800);
    CHECK(fixStatus() == WKUNW_RANGE);
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, end, simpleRecord(2, 0, NULL, 0) + 1);
    CHECK(fixStatus() == WKUNW_RANGE);
    /* a handler's RVA past its section */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    dataAt = 0x2600 - 12;
    entry(begin, end, simpleRecord(2, 1, NULL, 0));
    CHECK(fixStatus() == WKUNW_RANGE);
    /* the table: out of order, empty function, a size not a whole number of entries, above 16 MB */
    fixStart();
    {
        unsigned long r = simpleRecord(2, 0, NULL, 0), b2, e2;
        begin = simple(RET, 1, &e, &end);
        b2 = simple(RET, 1, &e, &e2);
        entry(b2, e2, r);
        entry(begin, end, r);
    }
    CHECK(fixStatus() == WKUNW_TABLE);
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, begin, simpleRecord(2, 0, NULL, 0));
    CHECK(fixStatus() == WKUNW_TABLE);
    fixStart();
    begin = simple(RET, 1, &e, &end);
    entry(begin, end, simpleRecord(2, 0, NULL, 0));
    fixEnd();
    w32(fx + 0x58 + 112 + 28, 13);
    CHECK(WkUnwCount(fx, sizeof(fx), &plan) == WKUNW_TABLE);
    w32(fx + 0x58 + 112 + 28, (WKUNW_TABLE_MAX / 12 + 1) * 12);
    CHECK(WkUnwCount(fx, sizeof(fx), &plan) == WKUNW_SIZE);
    w32(fx + 0x58 + 112 + 28, 0x300);
    CHECK(WkUnwCount(fx, sizeof(fx), &plan) == WKUNW_RANGE);        /* past the .pdata bytes */
    /* a chain to a record no entry names */
    fixStart();
    begin = simple(RET, 1, &e, &end);
    {
        unsigned char chain[12];
        unsigned long lone = simpleRecord(2, 0, NULL, 0);
        w32(chain, begin); w32(chain + 4, end); w32(chain + 8, lone);
        entry(begin, end, record(1, 4, 0, 0, NULL, 0, chain, 12));
    }
    CHECK(fixStatus() == WKUNW_TABLE);
    /* not a PE32+ file */
    fixStart();
    w16(fx + 0x58, 0x10B);
    CHECK(WkUnwCount(fx, sizeof(fx), &plan) == WKUNW_BAD_IMAGE);
    (void)fixEntryUnwind;
}

/* A file of the user's, when given: translated, and the model run at every byte. */
static unsigned char *readFile(const char *path, unsigned long *size)
{
    FILE *f = fopen(path, "rb");
    unsigned char *bytes;
    long n;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) <= 0 ||
        (unsigned long)(size_t)n != (unsigned long)n || fseek(f, 0, SEEK_SET)) {
        fclose(f);
        return NULL;
    }
    bytes = malloc((size_t)n);
    if (!bytes || fread(bytes, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(bytes); return NULL; }
    fclose(f);
    *size = (unsigned long)n;
    return bytes;
}

static void userFile(const char *path)
{
    unsigned long size;
    unsigned char *file = readFile(path, &size);
    WKUNW_PLAN plan;
    IMAGE m;
    SWEEP s;
    int status;
    memset(&m, 0, sizeof(m));
    if (!file) {
        printf("%s: not read\n", path);
        ++failures;
        return;
    }
    if (!translate(file, size, &m, &plan, &status)) {
        printf("%s: refused status=%d\n", path, status);
        ++failures;
    } else {
        sweep(&m, &s);
        printf("%s: entries=%lu translate=%d table=%lu functions=%lu positions=%lu epilog points=%lu "
               "vendor hangs=%lu translated hangs=%lu differ=%lu bad=%lu\n", path, plan.Entries, plan.Translate,
               plan.OutSize, s.Functions, s.Positions, s.EpilogPoints, s.Hazards, s.Hangs, s.Differs, s.Bad);
        CHECK(!s.Hangs && !s.Differs && !s.Bad);
    }
    free(m.Bytes);
    free(file);
}

/* Whether the vendor's record hangs the 5.2 loop at each return address given (as RVAs). */
static int hangs(int argc, char **argv)
{
    unsigned long size;
    unsigned char *file = readFile(argv[0], &size);
    IMAGE m;
    int i;
    if (!file || !mapImage(file, size, 0, &m)) return 2;
    for (i = 1; i < argc; ++i) {
        unsigned long pc = strtoul(argv[i], NULL, 16), e;
        FRAME f;
        for (e = 0; e < m.Entries; ++e) {
            unsigned long rf = m.VendorRva + 12 * e;
            if (pc >= r32(m.Bytes + rf) && pc < r32(m.Bytes + rf + 4)) {
                printf("rva=%08lx function=%08lx-%08lx %s\n", pc, r32(m.Bytes + rf), r32(m.Bytes + rf + 4),
                       modelPrologue(&m, rf, pc, 0, &f) == MODEL_HANG ? "hang" : "no-hang");
                break;
            }
        }
        if (e == m.Entries) printf("rva=%08lx no function\n", pc);
    }
    free(m.Bytes);
    free(file);
    return 0;
}

int main(int argc, char **argv)
{
    int i;
    if (argc > 2 && !strcmp(argv[1], "--hang")) return hangs(argc - 2, argv + 2);
    versionOne();
    shapes();
    terminators();
    refusals();
    for (i = 1; i < argc; ++i) userFile(argv[i]);
    printf("wkunwv1_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
