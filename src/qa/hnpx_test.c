/* Host test of host/hnpx.h over a simulated processor, coprocessor and the
 * NT 3.x kernels' lazy switching as design record 0183, section 3.1 reads it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hnpx.h"

static int failures;
#define CHECK(c, name) do { if (!(c)) { ++failures; printf("FAIL %s (line %d)\n", name, __LINE__); } } while (0)

/* ------------------------------------------------------------ the model */

#define CW 0                            /* control word, area bytes 0-1 */
#define SW 4                            /* status word: bit 7 (ES) marks a pending exception */
#define VALUE 28                        /* first register byte: the "computation" */

typedef struct {
    unsigned char Object[0x200];        /* the thread object: state byte, initial stack */
    unsigned char Stack[0x100];         /* the area is the last 0x70 bytes */
} THREAD;

typedef struct {
    THREAD *Current, *Idle;
    void *Owner;
    unsigned long Cr0;
} CPU;

static const WH_NPX_ROW *row;
static int mp;                          /* multiprocessor kernel rules */
static CPU cpus[2];
static int on;                          /* the processor running */
static unsigned char fpu[0x6c];         /* the coprocessor's live image */
static int interrupts = 1, irql;
static int allocations, frees, failAllocation;
static void *blocks[64];
static int blockLive[64];

static unsigned char *areaOf(THREAD *t) { return t->Stack + sizeof(t->Stack) - WH_NPX_AREA; }
static unsigned char *stateOf(THREAD *t) { return t->Object + row->StateAt; }
static unsigned long cr0state(const unsigned char *area) { return whNpxAreaCr0(area); }
static void setCr0state(unsigned char *area, unsigned long v)
{
    area[0x6c] = (unsigned char)v; area[0x6d] = (unsigned char)(v >> 8); area[0x6e] = 0; area[0x6f] = 0;
}

static void fninit(void)
{
    memset(fpu, 0, sizeof(fpu));
    fpu[CW] = 0x7f; fpu[CW + 1] = 0x03;
    fpu[8] = 0xff; fpu[9] = 0xff;
}

static void initThread(THREAD *t)
{
    unsigned char *top = t->Stack + sizeof(t->Stack);
    memset(t, 0, sizeof(*t));
    memcpy(t->Object + row->StackAt, &top, sizeof(top));
    *stateOf(t) = row->NotLoaded;
    areaOf(t)[CW] = 0x7f; areaOf(t)[CW + 1] = 0x02;
    areaOf(t)[8] = 0xff; areaOf(t)[9] = 0xff;
}

/* The idle thread of a processor: its InitialStack is the top of the stack it
 * runs on, so the 0x70 bytes PCR+4 names are live frames. All it has of an
 * area is the word the kernel's start leaves at Cr0NpxState: 0Eh, or on the
 * 3.51 multiprocessor kernel the processor's number. */
static void initIdle(THREAD *t, int cpu, unsigned long word)
{
    initThread(t);
    memset(areaOf(t), 0xa5, WH_NPX_CR0_STATE);
    setCr0state(areaOf(t), word);
    cpus[cpu].Idle = t;
}

static unsigned long opIrql(void *c) { (void)c; return (unsigned long)irql; }
static unsigned char *opThread(void *c) { (void)c; return cpus[on].Current->Object; }
static void *opIdle(void *c) { (void)c; return cpus[on].Idle; }
static unsigned char *opArea(void *c) { (void)c; return areaOf(cpus[on].Current); }
static void *opOwner(void *c) { (void)c; return cpus[on].Owner; }
static void opSetOwner(void *c, void *t) { (void)c; cpus[on].Owner = t; }
static unsigned long opCr0(void *c) { (void)c; return cpus[on].Cr0; }
static void opSetCr0(void *c, unsigned long v) { (void)c; cpus[on].Cr0 = v; }
static unsigned long opDisable(void *c) { (void)c; unsigned long f = (unsigned long)interrupts; interrupts = 0; return f; }
static void opEnable(void *c, unsigned long f) { (void)c; interrupts = (int)f; }
static int fnsaves;
static void opFnsave(void *c, unsigned char *area)
{
    (void)c;
    if (cpus[on].Cr0 & WH_NPX_TS) { ++failures; printf("FAIL fnsave with TS set\n"); }
    if (interrupts) { ++failures; printf("FAIL fnsave with interrupts on\n"); }
    memcpy(area, fpu, sizeof(fpu));     /* no wait: a pending exception stays in the image */
    fninit();
    ++fnsaves;
}
static void opFrstor(void *c, const unsigned char *area)
{
    (void)c;
    if (cpus[on].Cr0 & (WH_NPX_TS | WH_NPX_EM)) { ++failures; printf("FAIL frstor with TS or EM set\n"); }
    if (interrupts) { ++failures; printf("FAIL frstor with interrupts on\n"); }
    memcpy(fpu, area, sizeof(fpu));
}
static void *opAllocate(void *c, unsigned long bytes)
{
    int i;
    (void)c;
    if (failAllocation) return NULL;
    for (i = 0; i < 64 && blockLive[i]; ++i) ;
    if (i == 64) return NULL;
    blocks[i] = malloc(bytes);
    blockLive[i] = 1;
    ++allocations;
    return blocks[i];
}
static void opFree(void *c, void *b)
{
    int i;
    (void)c;
    for (i = 0; i < 64 && !(blockLive[i] && blocks[i] == b); ++i) ;
    if (i == 64) { ++failures; printf("FAIL free of a block not allocated or freed twice\n"); return; }
    memset(b, 0xdd, sizeof(WH_NPX_SAVE));
    free(b);
    blockLive[i] = 0;
    ++frees;
}
static int locked;
static unsigned long opLock(void *c) { (void)c; if (locked) { ++failures; printf("FAIL lock taken twice\n"); } locked = 1; return 0; }
static void opUnlock(void *c, unsigned long o) { (void)c; (void)o; locked = 0; }

static const WH_NPX_OPS ops = {
    NULL, opIrql, opThread, opIdle, opArea, opOwner, opSetOwner, opCr0, opSetCr0, opDisable, opEnable,
    opFnsave, opFrstor, opAllocate, opFree, opLock, opUnlock
};
static WH_NPX npx;

/* The kernel's context switch (record 0183, section 3.1). */
static void switchTo(int cpu, THREAD *next)
{
    THREAD *out = cpus[cpu].Current;
    int was = on;
    on = cpu;
    if (mp && out && !*stateOf(out)) {
        unsigned long saved = cpus[cpu].Cr0;
        cpus[cpu].Cr0 &= ~(unsigned long)WH_NPX_BITS;
        interrupts = 0;
        opFnsave(NULL, areaOf(out));
        interrupts = 1;
        cpus[cpu].Cr0 = saved;
        *stateOf(out) = row->NotLoaded;
    }
    cpus[cpu].Current = next;
    cpus[cpu].Cr0 = (cpus[cpu].Cr0 & ~(unsigned long)WH_NPX_BITS) | *stateOf(next) | cr0state(areaOf(next));
    on = was;
    on = cpu;
}

/* Trap 07, from its start to the frstor. */
static void trap07Load(void)
{
    THREAD *t = cpus[on].Current;
    THREAD *owner = (THREAD *)cpus[on].Owner;
    cpus[on].Cr0 &= ~(unsigned long)WH_NPX_BITS;
    interrupts = 0;
    if (!mp && owner) {
        /* the previous owner's object is the THREAD's start */
        opFnsave(NULL, areaOf(owner));
        *stateOf(owner) = row->NotLoaded;
    }
    *stateOf(t) = 0;
    cpus[on].Owner = t;
    memcpy(fpu, areaOf(t), sizeof(fpu));
    interrupts = 1;
}

/* Trap 07 from the frstor's end to its return: 1 if it returns to the
 * faulting instruction (which then runs or faults again), 0 to restart. */
static int trap07Finish(int dpcAt, void (*dpc)(void))
{
    THREAD *t = cpus[on].Current;
    unsigned long ebx;
    if (dpcAt == 1) dpc();
    if (!cr0state(areaOf(t))) return 1;
    interrupts = 0;
    ebx = cpus[on].Cr0 | cr0state(areaOf(t));
    cpus[on].Cr0 = ebx;
    interrupts = 1;
    if (dpcAt == 2) dpc();
    return !(ebx & WH_NPX_TS);
}

/* An x87 instruction of the running thread. waiting: it raises a pending
 * exception; fwait: a standalone fwait (traps on TS only with MP). Returns
 * 1 when an exception was raised. value >= 0 is stored. */
static int x87(int fwait, int value, int dpcAt, void (*dpc)(void))
{
    int tries = 0;
    for (;;) {
        unsigned long cr0 = cpus[on].Cr0;
        int trap = (cr0 & WH_NPX_TS) && (!fwait || (cr0 & WH_NPX_MP));
        if (!trap) break;
        if (cpus[on].Current == cpus[on].Idle) {
            /* its live stack loaded as an image, or the emulator's path: a stop */
            ++failures; printf("FAIL trap 07 over the idle thread\n"); return 0;
        }
        if (++tries > 4) { ++failures; printf("FAIL trap 07 loops\n"); return 0; }
        trap07Load();
        if (!trap07Finish(dpcAt, dpc)) { dpcAt = 0; continue; }
        dpcAt = 0;
    }
    if (fpu[SW] & 0x80) {
        fpu[SW] &= 0x7f;
        return 1;
    }
    if (value >= 0) fpu[VALUE] = (unsigned char)value;
    return 0;
}

static void reset(const WH_NPX_ROW *r, int multi)
{
    row = r;
    mp = multi;
    memset(cpus, 0, sizeof(cpus));
    cpus[0].Cr0 = cpus[1].Cr0 = WH_NPX_NE;
    npx.Row = r;
    npx.Live = NULL;
    npx.Sequence = 0;
    fninit();
    irql = 0;
    interrupts = 1;
    failAllocation = 0;
    on = 0;
}

static THREAD threads[4];
static WH_NPX_TOKEN dpcToken;
static long dpcSave, dpcRestore;
static void dpcRun(void)
{
    int old = irql;
    irql = 2;
    dpcSave = WhNpxSave(&npx, &ops, &dpcToken);
    x87(0, 99, 0, NULL);
    dpcRestore = WhNpxRestore(&npx, &ops, &dpcToken);
    irql = old;
}

static int cr0Rule(void)
{
    unsigned long want = WH_NPX_TS | WH_NPX_MP | cr0state(areaOf(cpus[on].Current));
    return (cpus[on].Cr0 & WH_NPX_BITS) == want;
}

/* ------------------------------------------------------------ the tests */

static const WH_NPX_ROW *rowOf(int which)
{
    static const unsigned long ids[][3] = {
        { 0x2c51c0e8, 0x000c2000, 0x000c967a }, { 0x2e6a07f7, 0x000be000, 0x000bcfce },
        { 0x2fc653bc, 0x000bbb80, 0x000cec3e }, { 0x2fc653e6, 0x000be800, 0x000cb271 },
    };
    return WhNpxRow(ids[which][0], ids[which][1], ids[which][2]);
}

static void testRows(void)
{
    const WH_NPX_ROW *r;
    r = WhNpxRow(0x2c51c0e8, 0x000c2000, 0x000c967a);
    CHECK(r && r->StateAt == 0x1d7 && r->StackAt == 0x178 && r->NotLoaded == 8, "row 3.1 511");
    r = WhNpxRow(0x2c921d20, 0x000c2000, 0x000c519c);
    CHECK(r && r->StateAt == 0x1d7 && r->StackAt == 0x178 && r->NotLoaded == 8, "row 3.1 528");
    r = WhNpxRow(0x2c51c08a, 0x000c5000, 0x000ca3d3);
    CHECK(r && r->StateAt == 0x1d7 && r->StackAt == 0x178 && r->NotLoaded == 8, "row 3.1 511 MP");
    r = WhNpxRow(0x2e6a07f7, 0x000be000, 0x000bcfce);
    CHECK(r && r->StateAt == 0x1ad && r->StackAt == 0x168 && r->NotLoaded == 8, "row 3.5");
    r = WhNpxRow(0x2e6a0826, 0x000bf000, 0x000bc81d);
    CHECK(r && r->StateAt == 0x1ad && r->StackAt == 0x168 && r->NotLoaded == 8, "row 3.5 MP");
    r = WhNpxRow(0x2fc653bc, 0x000bbb80, 0x000cec3e);
    CHECK(r && r->StateAt == 0x2d && r->StackAt == 0x18 && r->NotLoaded == 0x0a, "row 3.51");
    r = WhNpxRow(0x2fc653e6, 0x000be800, 0x000cb271);
    CHECK(r && r->StateAt == 0x2d && r->StackAt == 0x18 && r->NotLoaded == 0x0a, "row 3.51 MP");
    CHECK(!WhNpxRow(0x3255a915, 0x000d3fc0, 0x000d90d0), "no row for NT 4.0");
    CHECK(!WhNpxRow(0x2fc653bc, 0x000bbb81, 0x000cec3e), "no row for another size");
}

/* The round trip, at PASSIVE_LEVEL and at DISPATCH_LEVEL, live or spilled. */
static void testRoundTrip(int r, int multi, int dispatch, int live)
{
    THREAD *t = &threads[0];
    WH_NPX_TOKEN token;
    char name[96];
    reset(rowOf(r), multi);
    initThread(t);
    switchTo(0, t);
    x87(0, 5, 0, NULL);                 /* loaded, value 5 */
    fpu[CW] = 0x7f; fpu[CW + 1] = 0x06; /* its own control word */
    if (!live) {                         /* spilled: another thread used the coprocessor (UP) or a switch (MP) */
        initThread(&threads[1]);
        switchTo(0, &threads[1]);
        x87(0, 7, 0, NULL);
        switchTo(0, t);
    }
    irql = dispatch ? 2 : 0;
    sprintf(name, "round trip row %d mp %d dispatch %d live %d", r, multi, dispatch, live);
    CHECK(WhNpxSave(&npx, &ops, &token) == 0, name);
    CHECK(*stateOf(t) == row->NotLoaded && cr0Rule() && interrupts, "after save: not loaded, CR0 rule");
    CHECK(cpus[0].Owner != t, "after save: not the owner");
    x87(0, 9, 0, NULL);
    CHECK(fpu[VALUE] == 9 && fpu[CW] == 0x7f && fpu[CW + 1] == 0x02, "driver state fresh (control word 0x27F)");
    CHECK(WhNpxRestore(&npx, &ops, &token) == 0, name);
    CHECK(*stateOf(t) == row->NotLoaded && cr0Rule(), "after restore: not loaded, CR0 rule");
    x87(0, -1, 0, NULL);
    CHECK(fpu[VALUE] == 5 && fpu[CW + 1] == 0x06, "the interrupted state comes back");
    if (!live) {
        switchTo(0, &threads[1]);
        x87(0, -1, 0, NULL);
        CHECK(fpu[VALUE] == 7, "the other thread's state kept");
    }
    CHECK(!npx.Live && allocations == frees, "no save left");
    irql = 0;
}

static void testNesting(void)
{
    THREAD *t = &threads[0];
    WH_NPX_TOKEN a, b, copy;
    reset(rowOf(2), 0);
    initThread(t);
    switchTo(0, t);
    x87(0, 1, 0, NULL);
    CHECK(WhNpxSave(&npx, &ops, &a) == 0, "nested save 1");
    x87(0, 2, 0, NULL);
    CHECK(WhNpxSave(&npx, &ops, &b) == 0, "nested save 2");
    x87(0, 3, 0, NULL);
    CHECK(WhNpxRestore(&npx, &ops, &a) == WH_NPX_REJECTED, "restore order: older before newer refused");
    copy = b;
    CHECK(WhNpxRestore(&npx, &ops, &copy) == WH_NPX_REJECTED, "copied token refused");
    irql = 1;
    CHECK(WhNpxRestore(&npx, &ops, &b) == WH_NPX_REJECTED, "restore at another IRQL refused");
    irql = 0;
    initThread(&threads[1]);
    switchTo(0, &threads[1]);
    CHECK(WhNpxRestore(&npx, &ops, &b) == WH_NPX_REJECTED, "restore by another thread refused");
    switchTo(0, t);
    b.Sum ^= 1;
    CHECK(WhNpxRestore(&npx, &ops, &b) == WH_NPX_REJECTED, "token with a wrong check refused");
    b.Sum ^= 1;
    CHECK(WhNpxRestore(&npx, &ops, &b) == 0, "valid restore after the refusals");
    CHECK(WhNpxRestore(&npx, &ops, &b) == WH_NPX_REJECTED, "second restore refused");
    x87(0, -1, 0, NULL);
    CHECK(fpu[VALUE] == 2, "nested: inner state back");
    CHECK(WhNpxRestore(&npx, &ops, &a) == 0, "outer restore");
    x87(0, -1, 0, NULL);
    CHECK(fpu[VALUE] == 1, "nested: outer state back");
    CHECK(allocations == frees, "nesting frees each buffer once");
}

static void testRefusals(void)
{
    WH_NPX_TOKEN token;
    reset(rowOf(1), 0);
    initThread(&threads[0]);
    switchTo(0, &threads[0]);
    irql = 3;
    CHECK(WhNpxSave(&npx, &ops, &token) == WH_NPX_ILLEGAL, "above DISPATCH_LEVEL refused");
    irql = 0;
    cpus[0].Cr0 |= WH_NPX_EM;
    CHECK(WhNpxSave(&npx, &ops, &token) == WH_NPX_ILLEGAL, "CR0.EM refused");
    cpus[0].Cr0 &= ~(unsigned long)WH_NPX_EM;
    setCr0state(areaOf(&threads[0]), WH_NPX_EM);
    CHECK(WhNpxSave(&npx, &ops, &token) == WH_NPX_ILLEGAL, "emulating thread refused");
    setCr0state(areaOf(&threads[0]), 0);
    failAllocation = 1;
    CHECK(WhNpxSave(&npx, &ops, &token) == WH_NPX_NO_MEMORY, "allocation failure answered");
    CHECK(*stateOf(&threads[0]) == row->NotLoaded && !npx.Live, "allocation failure changes nothing");
    failAllocation = 0;
    npx.Row = NULL;
    CHECK(WhNpxSave(&npx, &ops, &token) == WH_NPX_ILLEGAL, "unknown kernel refused");
}

/* Cr0NpxState bits of the interrupted state, and CR0 after the next switch. */
static void testCr0State(void)
{
    WH_NPX_TOKEN token;
    THREAD *t = &threads[0];
    reset(rowOf(2), 0);
    initThread(t);
    switchTo(0, t);
    x87(0, 4, 0, NULL);
    setCr0state(areaOf(t), WH_NPX_TS);
    CHECK(WhNpxSave(&npx, &ops, &token) == 0 && cr0state(areaOf(t)) == 0, "fresh area has no Cr0NpxState");
    CHECK(WhNpxRestore(&npx, &ops, &token) == 0 && cr0state(areaOf(t)) == WH_NPX_TS, "Cr0NpxState restored");
    CHECK(cr0Rule(), "CR0 rebuilt with the restored Cr0NpxState");
    cpus[0].Cr0 |= 0x80000000ul;
    initThread(&threads[1]);
    switchTo(0, &threads[1]);
    switchTo(0, t);
    CHECK((cpus[0].Cr0 & WH_NPX_BITS) == (row->NotLoaded | WH_NPX_TS), "switch formula after the next switch");
}

/* A pending exception: kept by save, raised at the caller's first fwait. */
static void testPending(int r)
{
    WH_NPX_TOKEN token;
    THREAD *t = &threads[0];
    char name[64];
    reset(rowOf(r), 0);
    initThread(t);
    switchTo(0, t);
    x87(0, 4, 0, NULL);
    fpu[SW] |= 0x80;                    /* pending, no waiting instruction yet */
    CHECK(WhNpxSave(&npx, &ops, &token) == 0, "save over a pending exception");
    x87(0, 6, 0, NULL);
    fpu[SW] |= 0x80;                    /* the driver's own pending exception */
    CHECK(WhNpxRestore(&npx, &ops, &token) == 0, "restore over the driver's pending exception");
    sprintf(name, "pending exception at the first fwait, row %d", r);
    CHECK(x87(1, -1, 0, NULL) == 1, name);
    CHECK(x87(0, -1, 0, NULL) == 0, "raised once");
}

/* The previous owner's live registers with an exception pending (UP). */
static void testPreviousOwner(int r)
{
    WH_NPX_TOKEN token;
    THREAD *t = &threads[0], *o = &threads[1];
    char name[80];
    reset(rowOf(r), 0);
    initThread(t);
    initThread(o);
    switchTo(0, o);
    x87(0, 8, 0, NULL);
    fpu[SW] |= 0x80;                    /* o's pending exception, live */
    switchTo(0, t);                     /* UP: o's registers stay live */
    CHECK(cpus[0].Owner == o, "previous owner live");
    CHECK(WhNpxSave(&npx, &ops, &token) == 0 && WhNpxRestore(&npx, &ops, &token) == 0, "save and restore over a live owner");
    sprintf(name, "no other thread's exception at the first fwait, row %d", r);
    CHECK(x87(1, -1, 0, NULL) == 0, name);
    CHECK(areaOf(o)[SW] & 0x80, "the owner's exception kept in its image");
    switchTo(0, o);
    CHECK(x87(0, -1, 0, NULL) == 1, "the owner takes its own exception");
}

/* The same with the thread switched out after the restore and back, by a
 * thread that uses no coprocessor: from the switch on the kernel's rule
 * holds (section 3.2). Where not loaded is TS alone, a standalone fwait does
 * not trap and meets the live owner's exception, so a program's own fwait
 * after a call shows nothing of the host there unless no switch came. */
static void testPreviousOwnerSwitched(int r)
{
    WH_NPX_TOKEN token;
    THREAD *t = &threads[0], *o = &threads[1], *other = &threads[2];
    char name[80];
    int raised;
    reset(rowOf(r), 0);
    initThread(t);
    initThread(o);
    initThread(other);
    switchTo(0, o);
    x87(0, 8, 0, NULL);
    fpu[SW] |= 0x80;
    switchTo(0, t);
    CHECK(WhNpxSave(&npx, &ops, &token) == 0 && WhNpxRestore(&npx, &ops, &token) == 0, "save and restore before a switch");
    CHECK(cr0Rule() && cpus[0].Owner == o, "the driver's sample before a switch: TS and MP, the owner's registers live");
    switchTo(0, other);
    switchTo(0, t);
    CHECK((cpus[0].Cr0 & WH_NPX_BITS) == row->NotLoaded, "the kernel's own CR0 after a switch");
    raised = x87(1, -1, 0, NULL);
    sprintf(name, "a standalone fwait after a switch follows the kernel's rule, row %d", r);
    CHECK(raised == !(row->NotLoaded & WH_NPX_MP), name);
}

/* Migration between save and restore on a multiprocessor kernel. */
static void testMigration(void)
{
    WH_NPX_TOKEN token;
    THREAD *t = &threads[0];
    reset(rowOf(3), 1);
    initThread(t);
    initThread(&threads[1]);
    initThread(&threads[2]);
    switchTo(1, &threads[2]);
    switchTo(0, t);
    x87(0, 3, 0, NULL);
    CHECK(WhNpxSave(&npx, &ops, &token) == 0, "MP save");
    x87(0, 11, 0, NULL);
    switchTo(0, &threads[1]);           /* the switch saves the driver's state */
    switchTo(1, t);
    x87(0, -1, 0, NULL);
    CHECK(fpu[VALUE] == 11, "driver state follows the thread");
    CHECK(WhNpxRestore(&npx, &ops, &token) == 0, "MP restore on the other processor");
    CHECK(cpus[0].Owner == t, "the first processor's stale owner left alone");
    CHECK(cpus[1].Owner == NULL, "the current processor's owner cleared");
    x87(0, -1, 0, NULL);
    CHECK(fpu[VALUE] == 3, "MP: interrupted state back");
}

/* A DPC at each interrupt-on point of trap 07. */
static void testTrapWindows(int r)
{
    int at;
    for (at = 1; at <= 2; ++at) {
        THREAD *t = &threads[0];
        char name[64];
        reset(rowOf(r), 0);
        initThread(t);
        switchTo(0, t);
        x87(0, 5, 0, NULL);
        initThread(&threads[1]);
        switchTo(0, &threads[1]);
        x87(0, 2, 0, NULL);
        switchTo(0, t);
        setCr0state(areaOf(t), at == 2 ? WH_NPX_MP : 0);
        dpcSave = dpcRestore = -1;
        x87(0, -1, at, dpcRun);          /* reads only: the thread's value must be 5 */
        sprintf(name, "trap 07 window %d, row %d", at, r);
        CHECK(dpcSave == 0 && dpcRestore == 0 && fpu[VALUE] == 5, name);
        CHECK(*stateOf(t) == 0 && cpus[0].Owner == t, "the thread loaded after the window");
    }
}

/* A DPC over the idle thread, with another thread's state live on the
 * uniprocessor kernels, a nested save in it, and that thread afterwards. */
static void testIdle(int r, int multi, unsigned long word)
{
    static THREAD idle, before, ownerBefore;
    THREAD *t = &threads[0];
    WH_NPX_TOKEN a, b;
    unsigned char live[sizeof(fpu)];
    unsigned long cr0;
    void *owner;
    char name[80];
    reset(rowOf(r), multi);
    initIdle(&idle, 0, word);
    initThread(t);
    switchTo(0, t);
    x87(0, 5, 0, NULL);
    fpu[CW + 1] = 0x06;
    if (!multi) fpu[SW] |= 0x80;        /* its own exception pending */
    switchTo(0, &idle);
    CHECK((cpus[0].Cr0 & WH_NPX_BITS) == ((row->NotLoaded | word) & WH_NPX_BITS), "the switch's CR0 over the idle thread");
    before = idle;
    ownerBefore = *t;
    memcpy(live, fpu, sizeof(live));
    cr0 = cpus[0].Cr0;
    owner = cpus[0].Owner;
    irql = 2;
    cpus[0].Cr0 &= ~(unsigned long)WH_NPX_NE;
    CHECK(WhNpxSave(&npx, &ops, &a) == WH_NPX_ILLEGAL && !npx.Live && cpus[0].Cr0 == (cr0 & ~(unsigned long)WH_NPX_NE) &&
          !memcmp(live, fpu, sizeof(live)), "errors by interrupt 13: refused over the idle thread, nothing touched");
    cpus[0].Cr0 = cr0;
    sprintf(name, "a DPC over the idle thread is served, row %d", r);
    CHECK(WhNpxSave(&npx, &ops, &a) == 0, name);
    CHECK(!memcmp(&idle, &before, sizeof(idle)), "the idle thread's stack left as found");
    if (npx.Live) {
        CHECK(!(cpus[0].Cr0 & WH_NPX_BITS) && interrupts, "the registers usable without trap 07");
        CHECK(x87(1, -1, 0, NULL) == 0, "no other thread's exception in the DPC");
        x87(0, 9, 0, NULL);
        CHECK(fpu[CW] == 0x7f && fpu[CW + 1] == 0x02, "a fresh state in the DPC");
        CHECK(WhNpxSave(&npx, &ops, &b) == 0, "a nested save over the idle thread");
        x87(0, 10, 0, NULL);
        CHECK(WhNpxRestore(&npx, &ops, &a) == WH_NPX_REJECTED, "the order kept over the idle thread");
        CHECK(WhNpxRestore(&npx, &ops, &b) == 0, "the nested restore over the idle thread");
        CHECK(fpu[VALUE] == 9 && !(cpus[0].Cr0 & WH_NPX_BITS), "the outer work back, usable");
        fpu[SW] |= 0x80;                /* the driver's own, dropped */
        CHECK(WhNpxRestore(&npx, &ops, &a) == 0, "the restore over the idle thread");
    }
    CHECK(cpus[0].Cr0 == cr0, "CR0 over the idle thread as found");
    CHECK(!memcmp(live, fpu, sizeof(live)), "the live registers as found");
    CHECK(cpus[0].Owner == owner && !memcmp(t, &ownerBefore, sizeof(*t)), "their owner left alone");
    CHECK(!memcmp(&idle, &before, sizeof(idle)), "the idle thread as found");
    CHECK(!npx.Live && allocations == frees, "no save left over the idle thread");
    irql = 0;
    switchTo(0, t);
    CHECK(x87(0, -1, 0, NULL) == !multi, "the owner takes its own exception after the DPC");
    CHECK(fpu[VALUE] == 5 && fpu[CW + 1] == 0x06, "the owner's state after the DPC");
}

static void testJudge(void)
{
    const WH_NPX_ROW *r = rowOf(0);
    THREAD t;
    WH_NPX_PROBE p;
    row = r;
    initThread(&t);
    memset(&p, 0, sizeof(p));
    p.ThreadObject = t.Object;
    memcpy(&p.Stack, t.Object + r->StackAt, sizeof(p.Stack));
    p.PcrThread = t.Object;
    p.PcrArea = areaOf(&t);
    p.LoadedOwner = t.Object;
    p.SpilledState = r->NotLoaded;
    p.SpilledControl = p.Reloaded = p.Marker = 0x067f;
    CHECK(WhNpxJudge(r, &p, 0) == 0, "probe: good readings pass");
    CHECK(WhNpxJudge(NULL, &p, 0) == 1, "probe step 1");
    p.PcrThread = t.Object + 1; CHECK(WhNpxJudge(r, &p, 0) == 2, "probe step 2 thread"); p.PcrThread = t.Object;
    p.PcrArea += 1; CHECK(WhNpxJudge(r, &p, 0) == 2, "probe step 2 stack"); p.PcrArea -= 1;
    p.Cr0 = WH_NPX_EM; CHECK(WhNpxJudge(r, &p, 1) == 3, "probe step 3 CR0"); p.Cr0 = 0;
    p.AreaCr0 = WH_NPX_EM; CHECK(WhNpxJudge(r, &p, 1) == 3, "probe step 3 area"); p.AreaCr0 = 0;
    p.LoadedState = 1; CHECK(WhNpxJudge(r, &p, 1) == 0 && WhNpxJudge(r, &p, 0) == 4, "probe step 4 load"); p.LoadedState = 0;
    p.LoadedCr0 = WH_NPX_TS; CHECK(WhNpxJudge(r, &p, 0) == 4, "probe step 4 TS"); p.LoadedCr0 = 0;
    p.SpilledState = 0; CHECK(WhNpxJudge(r, &p, 0) == 4, "probe step 4 spill"); p.SpilledState = r->NotLoaded;
    p.SpilledControl = 0x27f; CHECK(WhNpxJudge(r, &p, 0) == 4, "probe step 4 marker"); p.SpilledControl = 0x067f;
    p.Reloaded = 0x37f; CHECK(WhNpxJudge(r, &p, 0) == 4, "probe step 4 reload");
}

int main(void)
{
    int r, m, d, l;
    testRows();
    for (r = 0; r < 4; ++r)
        for (m = 0; m < 2; ++m)
            for (d = 0; d < 2; ++d)
                for (l = 0; l < 2; ++l) testRoundTrip(r, m, d, l);
    testNesting();
    testRefusals();
    testCr0State();
    for (r = 0; r < 4; ++r) testPending(r);
    for (r = 0; r < 3; ++r) testPreviousOwner(r);
    for (r = 0; r < 3; ++r) testPreviousOwnerSwitched(r);
    testMigration();
    for (r = 0; r < 3; ++r) testTrapWindows(r);
    for (r = 0; r < 3; ++r) {
        testIdle(r, 0, 0x0e);
        if (r < 2) testIdle(r, 1, 0x0e);    /* 3.1 and 3.5 have one row's values for both kernels */
    }
    testIdle(3, 1, 0);
    testIdle(3, 1, 1);
    testJudge();
    if (failures) { printf("hnpx_test: %d failed\n", failures); return 1; }
    printf("hnpx_test: passed\n");
    return 0;
}
