/* The floating point state of a hosted driver on NT 3.1, 3.5 and 3.51
 * (design record 0183, section 3). Pure: the processor and the kernel are
 * reached through WH_NPX_OPS, so the host test runs this text.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_NPX_H
#define WH_NPX_H

#define WH_NPX_AREA        0x70u       /* FLOATING_SAVE_AREA, 2000 DDK ntddk.h */
#define WH_NPX_CR0_STATE   0x6cu       /* its Cr0NpxState */
#define WH_NPX_MP          0x2u
#define WH_NPX_EM          0x4u
#define WH_NPX_TS          0x8u
#define WH_NPX_BITS        0xeu
#define WH_NPX_NE          0x20u
#define WH_NPX_CHECK       0x5746504eul
#define WH_NPX_ILLEGAL     (-0x3ffffeb6L)      /* STATUS_ILLEGAL_FLOAT_CONTEXT, 0xC000014A */
#define WH_NPX_NO_MEMORY   (-0x3fffff66L)      /* STATUS_INSUFFICIENT_RESOURCES, 0xC000009A */
#define WH_NPX_REJECTED    (-0x3fffffffL)      /* STATUS_UNSUCCESSFUL, 0xC0000001 */

/* Record 0183, section 3.1: the place of the state byte and of the initial
 * stack in each kernel's thread object, and its not-loaded value, read from
 * each image's trap 07, context switch and flush. */
typedef struct {
    unsigned long Stamp, Size, Checksum;
    unsigned short StateAt, StackAt;
    unsigned char NotLoaded;
} WH_NPX_ROW;

static const WH_NPX_ROW *WhNpxRow(unsigned long stamp, unsigned long size, unsigned long checksum)
{
    static const WH_NPX_ROW rows[] = {
        { 0x2c51c0e8, 0x000c2000, 0x000c967a, 0x1d7, 0x178, 0x08 },    /* 3.1 build 511 */
        { 0x2c921d20, 0x000c2000, 0x000c519c, 0x1d7, 0x178, 0x08 },    /* 3.1 build 528 */
        { 0x2c51c08a, 0x000c5000, 0x000ca3d3, 0x1d7, 0x178, 0x08 },    /* 3.1 build 511, NTKRNLMP */
        { 0x2e6a07f7, 0x000be000, 0x000bcfce, 0x1ad, 0x168, 0x08 },    /* 3.5 */
        { 0x2e6a0826, 0x000bf000, 0x000bc81d, 0x1ad, 0x168, 0x08 },    /* 3.5, NTKRNLMP */
        { 0x2fc653bc, 0x000bbb80, 0x000cec3e, 0x02d, 0x018, 0x0a },    /* 3.51 */
        { 0x2fc653e6, 0x000be800, 0x000cb271, 0x02d, 0x018, 0x0a }     /* 3.51, NTKRNLMP */
    };
    unsigned int i;
    for (i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
        if (rows[i].Stamp == stamp && rows[i].Size == size && rows[i].Checksum == checksum) return &rows[i];
    return 0;
}

/* One save not yet restored: its header and the interrupted state's image. */
typedef struct WH_NPX_SAVE {
    struct WH_NPX_SAVE *Next;
    void *Thread, *Caller;
    unsigned long Irql, Sequence;
    unsigned long Cr0;                  /* over the idle thread: CR0's bits as found */
    unsigned char Image[WH_NPX_AREA];
} WH_NPX_SAVE;

typedef struct {
    void *Context;
    unsigned long (*Irql)(void *context);
    unsigned char *(*Thread)(void *context);            /* PCR+0x124 */
    void *(*Idle)(void *context);                       /* PCR+0x12C, the processor's idle thread */
    unsigned char *(*Area)(void *context);              /* PCR+4 */
    void *(*Owner)(void *context);                      /* PCR+0x2DC */
    void (*SetOwner)(void *context, void *thread);
    unsigned long (*Cr0)(void *context);
    void (*SetCr0)(void *context, unsigned long value);
    unsigned long (*Disable)(void *context);            /* pushfd; cli */
    void (*Enable)(void *context, unsigned long flags); /* popfd */
    void (*Fnsave)(void *context, unsigned char *area); /* fnsave, fwait: CR0.TS clear */
    void (*Frstor)(void *context, const unsigned char *area);   /* fninit, frstor: the same */
    void *(*Allocate)(void *context, unsigned long bytes);
    void (*Free)(void *context, void *block);
    unsigned long (*Lock)(void *context);
    void (*Unlock)(void *context, unsigned long old);
} WH_NPX_OPS;

typedef struct {
    const WH_NPX_ROW *Row;              /* NULL: refused */
    WH_NPX_SAVE *Live;                  /* newest first */
    unsigned long Sequence;
} WH_NPX;

static unsigned long whNpxAreaCr0(const unsigned char *area)
{
    return (unsigned long)area[WH_NPX_CR0_STATE] | (unsigned long)area[WH_NPX_CR0_STATE + 1] << 8 |
           (unsigned long)area[WH_NPX_CR0_STATE + 2] << 16 | (unsigned long)area[WH_NPX_CR0_STATE + 3] << 24;
}

static void whNpxCopy(unsigned char *to, const unsigned char *from)
{
    unsigned int i;
    for (i = 0; i < WH_NPX_AREA; ++i) to[i] = from[i];
}

/* Section 3.2, "CR0 rule": rebuilt, with MP so that a standalone fwait
 * traps as well (section 3.2, "Why MP"). */
static void whNpxLeave(const WH_NPX_OPS *ops, const unsigned char *area)
{
    ops->SetCr0(ops->Context, (ops->Cr0(ops->Context) & ~(unsigned long)WH_NPX_BITS) | WH_NPX_TS | WH_NPX_MP |
                whNpxAreaCr0(area));
}

/* Save step 4: the kernel's flush, with interrupts off, but no fwait before
 * the fnsave, so a pending exception stays in the image. */
static void whNpxFlush(const WH_NPX *npx, const WH_NPX_OPS *ops, unsigned char *thread, unsigned char *area)
{
    volatile unsigned char *state = thread + npx->Row->StateAt;
    if (*state) return;
    ops->SetCr0(ops->Context, ops->Cr0(ops->Context) & ~(unsigned long)WH_NPX_BITS);
    ops->Fnsave(ops->Context, area);
    *state = npx->Row->NotLoaded;
    if (ops->Owner(ops->Context) == (void *)thread) ops->SetOwner(ops->Context, 0);
}

static void whNpxFresh(unsigned char *area)
{
    unsigned int i;
    for (i = 0; i < WH_NPX_AREA; ++i) area[i] = 0;
    area[0] = 0x7f; area[1] = 0x02;    /* control word 0x27F */
    area[8] = 0xff; area[9] = 0xff;    /* tag word: empty */
}

/* A DPC over the idle thread (section 3.2, "Over the idle thread"). That
 * thread has no area: the 0x70 bytes PCR+4 names are its live stack, which
 * the DPC runs on, and trap 07 must not be entered over it. The registers,
 * whoever owns them, are lent to the driver and put back by the restore;
 * area, state byte and PRCB.NpxThread are neither read nor written. No
 * thread switch comes between, since a DPC runs to its end. */
static void whNpxBorrow(const WH_NPX_OPS *ops, WH_NPX_SAVE *entry)
{
    unsigned char fresh[WH_NPX_AREA];
    unsigned long flags, cr0;
    whNpxFresh(fresh);
    flags = ops->Disable(ops->Context);
    cr0 = ops->Cr0(ops->Context);
    entry->Cr0 = cr0 & WH_NPX_BITS;
    ops->SetCr0(ops->Context, cr0 & ~(unsigned long)WH_NPX_BITS);
    ops->Fnsave(ops->Context, entry->Image);
    ops->Frstor(ops->Context, fresh);
    ops->Enable(ops->Context, flags);
}

static void whNpxGiveBack(const WH_NPX_OPS *ops, const WH_NPX_SAVE *entry)
{
    unsigned long flags = ops->Disable(ops->Context);
    unsigned long cr0 = ops->Cr0(ops->Context) & ~(unsigned long)WH_NPX_BITS;
    ops->SetCr0(ops->Context, cr0);
    ops->Frstor(ops->Context, entry->Image);
    ops->SetCr0(ops->Context, cr0 | entry->Cr0);
    ops->Enable(ops->Context, flags);
}

/* What the caller's KFLOATING_SAVE (32 bytes, 2000 DDK wdm.h) holds; the
 * glue checks that it fits. */
typedef struct {
    void *Entry, *Thread;
    unsigned long Irql, Sequence, Sum;
} WH_NPX_TOKEN;

static unsigned long whNpxSum(const WH_NPX_TOKEN *token)
{
    return token->Irql ^ token->Sequence ^ (token->Sequence << 7) ^ WH_NPX_CHECK;
}

static long WhNpxSave(WH_NPX *npx, const WH_NPX_OPS *ops, WH_NPX_TOKEN *save)
{
    unsigned char *thread, *area;
    unsigned long flags, irql = ops->Irql(ops->Context), old;
    WH_NPX_SAVE *entry;
    int idle;
    if (!npx->Row || irql > 2) return WH_NPX_ILLEGAL;
    /* The idle thread's EM is not emulation: section 3.1. The current thread
     * stays the same one until this returns, on whatever processor. */
    thread = ops->Thread(ops->Context);
    idle = irql == 2 && (void *)thread == ops->Idle(ops->Context);
    if (!idle && ((ops->Cr0(ops->Context) & WH_NPX_EM) || (whNpxAreaCr0(ops->Area(ops->Context)) & WH_NPX_EM)))
        return WH_NPX_ILLEGAL;
    /* CR0.NE clear, a 386: x87 errors come by interrupt 13, whose handler
     * may come during a loan and set TS, and trap 07 would follow over the
     * idle stack. */
    if (idle && !(ops->Cr0(ops->Context) & WH_NPX_NE)) return WH_NPX_ILLEGAL;
    entry = (WH_NPX_SAVE *)ops->Allocate(ops->Context, sizeof(*entry));
    if (!entry) return WH_NPX_NO_MEMORY;
    if (idle) whNpxBorrow(ops, entry);
    else {
        flags = ops->Disable(ops->Context);
        area = ops->Area(ops->Context);
        whNpxFlush(npx, ops, thread, area);
        whNpxCopy(entry->Image, area);
        whNpxFresh(area);
        whNpxLeave(ops, area);
        ops->Enable(ops->Context, flags);
    }
    entry->Thread = thread;
    entry->Caller = save;
    entry->Irql = irql;
    old = ops->Lock(ops->Context);
    entry->Sequence = ++npx->Sequence;
    entry->Next = npx->Live;
    npx->Live = entry;
    ops->Unlock(ops->Context, old);
    save->Entry = entry;
    save->Thread = thread;
    save->Irql = irql;
    save->Sequence = entry->Sequence;
    save->Sum = whNpxSum(save);
    return 0;
}

static long WhNpxRestore(WH_NPX *npx, const WH_NPX_OPS *ops, WH_NPX_TOKEN *save)
{
    unsigned char *thread, *area;
    unsigned long flags, irql = ops->Irql(ops->Context), old;
    WH_NPX_SAVE **link, *entry = 0, *at;
    if (!npx->Row || irql > 2) return WH_NPX_REJECTED;
    thread = ops->Thread(ops->Context);
    if (save->Sum != whNpxSum(save)) return WH_NPX_REJECTED;
    old = ops->Lock(ops->Context);
    /* The newest save of this thread must be the one named. */
    for (link = &npx->Live; (at = *link) != 0; link = &at->Next)
        if (at->Thread == (void *)thread) break;
    if (at && save->Entry == (void *)at && at->Caller == (void *)save && save->Thread == (void *)thread &&
        at->Irql == irql && save->Irql == irql && at->Sequence == save->Sequence) {
        *link = at->Next;
        entry = at;
    }
    ops->Unlock(ops->Context, old);
    if (!entry) return WH_NPX_REJECTED;
    if (irql == 2 && (void *)thread == ops->Idle(ops->Context)) whNpxGiveBack(ops, entry);
    else {
        flags = ops->Disable(ops->Context);
        area = ops->Area(ops->Context);
        whNpxFlush(npx, ops, thread, area);
        whNpxCopy(area, entry->Image);
        whNpxLeave(ops, area);
        ops->Enable(ops->Context, flags);
    }
    ops->Free(ops->Context, entry);
    return 0;
}

/* Section 3.4, steps 2 to 4: what the probe threads read, judged here.
 * The answer is the number of the first step that failed, 0 if none. */
typedef struct {
    void *ThreadObject;                 /* A's object, from its creation handle */
    void *Stack;                        /* the pointer at A's object + the row's InitialStack */
    void *PcrThread;                    /* PCR+0x124 on A */
    unsigned char *PcrArea;             /* PCR+4 on A */
    unsigned long Cr0, AreaCr0;         /* on A, before any floating point */
    unsigned char LoadedState;          /* A's state byte after its load, interrupts off */
    void *LoadedOwner;                  /* PRCB.NpxThread then */
    unsigned long LoadedCr0;
    unsigned char SpilledState;         /* A's state byte as B reads it */
    unsigned short SpilledControl;      /* A's area's control word as B reads it */
    unsigned short Reloaded;            /* A's fnstcw after B */
    unsigned short Marker;
} WH_NPX_PROBE;

/* early: steps 1 to 3 only, read before any floating point instruction runs. */
static unsigned int WhNpxJudge(const WH_NPX_ROW *row, const WH_NPX_PROBE *p, int early)
{
    if (!row) return 1;
    if (p->PcrThread != p->ThreadObject || p->PcrArea + WH_NPX_AREA != (unsigned char *)p->Stack) return 2;
    if ((p->Cr0 & WH_NPX_EM) || (p->AreaCr0 & WH_NPX_EM)) return 3;
    if (early) return 0;
    if (p->LoadedState || p->LoadedOwner != p->ThreadObject || (p->LoadedCr0 & WH_NPX_TS)) return 4;
    if (p->SpilledState != row->NotLoaded || p->SpilledControl != p->Marker || p->Reloaded != p->Marker) return 4;
    return 0;
}
#endif
