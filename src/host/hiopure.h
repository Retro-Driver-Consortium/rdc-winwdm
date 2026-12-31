/* Host I/O ownership and interrupt generations (design record 0040, 4.2-4.3).
 * System operations are hooks so the same transitions run in host tests.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_IOPURE_H
#define WH_IOPURE_H
#include "../kernel/wkcc.h"

typedef struct {
    void *(*Allocate)(unsigned long bytes);
    void (*Free)(void *p);
    void (*Reference)(void *object);
    void (*Dereference)(void *object);
    void *(*LogAllocate)(void *object, unsigned char size);
    void (*LogWrite)(void *packet);
    void (*Copy)(void *to, const void *from, unsigned long size);
    void (*Lost)(void);
} WH_LOG_OPS;
typedef struct { void *Object; unsigned char Size; } WH_LOG_PACKET;
/* SIZE is the whole entry, the IO_ERROR_LOG_PACKET header included (NT 4.0
 * NTDDK.H, IoAllocateErrorLogEntry): MINIMUM is that header's size. */
static __inline void *WhLogAllocate(const WH_LOG_OPS *ops, void *object, unsigned char size,
                                    unsigned long minimum, unsigned long maximum)
{
    WH_LOG_PACKET *p;
    unsigned i;
    if (!size || size < minimum || size > maximum) return 0;
    p = ops->Allocate(sizeof(*p) + size);
    if (!p) return 0;
    /* Handed out zeroed: no earlier pool contents reach the system's log
     * through a field the driver left unset. */
    for (i = 0; i < size; ++i) ((unsigned char *)(p + 1))[i] = 0;
    p->Object = object;
    p->Size = size;
    ops->Reference(object);
    return p + 1;
}
static __inline void WhLogFree(const WH_LOG_OPS *ops, void *packet)
{
    WH_LOG_PACKET *p;
    if (!packet) return;
    p = (WH_LOG_PACKET *)packet - 1;
    ops->Dereference(p->Object);
    ops->Free(p);
}
static __inline void WhLogWrite(const WH_LOG_OPS *ops, void *packet)
{
    WH_LOG_PACKET *p = (WH_LOG_PACKET *)packet - 1;
    void *system = ops->LogAllocate(p->Object, p->Size);
    if (system) {
        ops->Copy(system, packet, p->Size);
        ops->LogWrite(system);          /* ownership passes to the system */
    } else ops->Lost();
    WhLogFree(ops, packet);
}

#define WH_IRQ_SLOTS 16
#define WH_IRQ_ALIASES 32
enum { WH_IRQ_OPEN, WH_IRQ_CLOSING, WH_IRQ_RETIRED };
struct _KINTERRUPT;
#ifdef NTAPI
#define WH_IRQ_CALL NTAPI
#else
#define WH_IRQ_CALL
#endif
typedef unsigned char (WH_IRQ_CALL *WH_IRQ_ROUTINE)(struct _KINTERRUPT *, void *);
#undef WH_IRQ_CALL
struct WH_IRQ_OPS;
typedef struct WH_IRQ_ENTRY {
    const struct WH_IRQ_OPS *Ops;       /* the atomics its ISR uses */
    void *volatile Object;
    void *volatile Aliases[WH_IRQ_ALIASES];
    struct WH_IRQ_ENTRY *volatile *Slot;
    WH_IRQ_ROUTINE Routine;
    void *Context, *Lock;
    unsigned long OwnLock;              /* x86 KSPIN_LOCK, zero is free */
    unsigned char Irql;
    unsigned long Mask;                 /* the processors asked for (record 0218) */
    volatile long State, Holders;
} WH_IRQ_ENTRY;
typedef struct WH_IRQ_BLOCK {
    struct WH_IRQ_BLOCK *volatile Next;
    WH_IRQ_ENTRY *volatile Slots[WH_IRQ_SLOTS];
} WH_IRQ_BLOCK;
typedef struct {
    WH_IRQ_BLOCK *volatile First;
    volatile long Epoch, Readers[2];
} WH_IRQ_TABLE;
/* FetchAdd and CompareExchange are the only read-modify-write forms used
 * below besides xchg. lock xadd and lock cmpxchg need an i486; the host
 * gives the CPU-selected forms of kernel/wkx86interlock.h, which mask
 * interrupts on a single-processor 386 (design record 0104). */
typedef struct WH_IRQ_OPS {
    void *(*Allocate)(unsigned long bytes); /* zeroed, nonpaged */
    void (*Free)(void *p);
    void (*Serialize)(void);
    void (*Unserialize)(void);
    long (*Connect)(void *args, WH_IRQ_ENTRY *entry, void **object);
    void (*Disconnect)(void *object);
    unsigned char (*Raise)(unsigned char level);
    void (*Lower)(unsigned char level);
    void (*Lock)(void *lock);
    void (*Unlock)(void *lock);
    void (*Wait)(void);
    void (*Refused)(void);
    long (*FetchAdd)(volatile long *p, long v);
    long (*CompareExchange)(volatile long *p, long v, long c);
} WH_IRQ_OPS;
static __inline void WhIrqPublish(WH_IRQ_ENTRY *e)
{
    if (!WK_LOAD_PTR(e->Slot)) (void)WK_XCHG_PTR(e->Slot, e);
}
static __inline unsigned char WhIrqDispatch(WH_IRQ_ENTRY *e, struct _KINTERRUPT *interrupt)
{
    unsigned i;
    if (WK_LOAD_PTR(&e->Object) != interrupt) {
        for (i = 0; i < WH_IRQ_ALIASES; ++i) {
            void *seen = WK_LOAD_PTR(&e->Aliases[i]);
            if (!seen) {
                /* An exchange alone could overwrite another processor's alias. */
                seen = (void *)e->Ops->CompareExchange((volatile long *)&e->Aliases[i], (long)interrupt, 0);
                if (!seen) break;
            }
            if (seen == interrupt) break;
        }
    }
    /* The ISR can queue work before native IoConnectInterrupt returns. */
    WhIrqPublish(e);
    return e->Routine(interrupt, e->Context);
}
static __inline WH_IRQ_ENTRY *WhIrqFind(WH_IRQ_TABLE *table, void *object)
{
    WH_IRQ_BLOCK *b;
    unsigned i, j;
    if (!object) return 0;
    for (b = WK_LOAD_PTR(&table->First); b; b = WK_LOAD_PTR(&b->Next))
        for (i = 0; i < WH_IRQ_SLOTS; ++i) {
            WH_IRQ_ENTRY *e = WK_LOAD_PTR(&b->Slots[i]);
            void *known;
            if (!e || WK_LOAD(&e->State) == WH_IRQ_RETIRED) continue;
            known = WK_LOAD_PTR(&e->Object);
            for (j = 0; known != object && j < WH_IRQ_ALIASES; ++j) {
                known = WK_LOAD_PTR(&e->Aliases[j]);
                if (!known) break;
            }
            if (known == object && WK_LOAD(&e->State) != WH_IRQ_RETIRED) return e;
        }
    return 0;
}
static __inline void WhIrqClose(WH_IRQ_ENTRY *e, const WH_IRQ_OPS *ops)
{
    (void)WK_XCHG(&e->State, WH_IRQ_CLOSING);
    while (WK_LOAD(&e->Holders)) ops->Wait();
}
/* Readers can run at the interrupt's IRQL. The writer advances the epoch
 * after unlinking, so only readers that could see the old link must drain. */
static __inline long WhIrqBeginRead(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops)
{
    long epoch;
    for (;;) {
        epoch = WK_LOAD(&table->Epoch);
        (void)ops->FetchAdd(&table->Readers[epoch], 1);
        if (epoch == WK_LOAD(&table->Epoch)) return epoch;
        (void)ops->FetchAdd(&table->Readers[epoch], -1);
    }
}
static __inline void WhIrqEndRead(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, long epoch)
{
    (void)ops->FetchAdd(&table->Readers[epoch], -1);
}
/* Unlink a retired entry, and its block once the block holds no other,
 * then free both after every reader that could see them has left. Called
 * serialized at PASSIVE_LEVEL, after the native disconnect or a failed
 * connect, so no ISR of the entry runs any more. */
static __inline void WhIrqReclaim(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, WH_IRQ_ENTRY *e)
{
    WH_IRQ_BLOCK *b, *empty = 0;
    WH_IRQ_BLOCK *volatile *link;
    long epoch = WK_LOAD(&table->Epoch);
    for (link = &table->First; (b = WK_LOAD_PTR(link)) != 0; link = &b->Next) {
        unsigned i, live = 0;
        if (e->Slot < &b->Slots[0] || e->Slot >= &b->Slots[WH_IRQ_SLOTS]) continue;
        (void)WK_XCHG_PTR(e->Slot, 0);
        for (i = 0; i < WH_IRQ_SLOTS; ++i) if (WK_LOAD_PTR(&b->Slots[i])) ++live;
        if (!live) {
            (void)WK_XCHG_PTR(link, WK_LOAD_PTR(&b->Next));
            empty = b;
        }
        break;
    }
    /* A CPU may still be between lookup and admission at interrupt IRQL. */
    (void)WK_XCHG(&table->Epoch, 1 - epoch);
    while (ops->FetchAdd(&table->Readers[epoch], 0)) ops->Wait();
    ops->Free(e);
    if (empty) ops->Free(empty);
}
static __inline long WhIrqConnect(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, void *args,
                                 void **object, void *lock, unsigned char irql)
{
    WH_IRQ_BLOCK *b, *last = 0;
    WH_IRQ_ENTRY *e;
    void *nativeObject;
    unsigned i = WH_IRQ_SLOTS;
    long status;
    ops->Serialize();
    e = ops->Allocate(sizeof(*e));
    if (!e) { ops->Unserialize(); return (long)(-1073741670L); } /* INSUFFICIENT_RESOURCES */
    for (b = WK_LOAD_PTR(&table->First); b; b = WK_LOAD_PTR(&b->Next)) {
        for (i = 0; i < WH_IRQ_SLOTS; ++i) if (!WK_LOAD_PTR(&b->Slots[i])) break;
        if (i < WH_IRQ_SLOTS) break;
        last = b;
    }
    if (!b) {
        b = ops->Allocate(sizeof(*b));
        if (!b) { ops->Free(e); ops->Unserialize(); return (long)(-1073741670L); }
        /* Linked before the connect: an ISR can publish its entry before the
         * native connect returns. A failed connect reclaims it again. */
        if (last) (void)WK_XCHG_PTR(&last->Next, b);
        else (void)WK_XCHG_PTR(&table->First, b);
        i = 0;
    }
    e->Ops = ops;
    e->Lock = lock ? lock : &e->OwnLock;
    e->Irql = irql;
    e->Slot = &b->Slots[i];
    status = ops->Connect(args, e, &nativeObject);
    if (status >= 0) {
        (void)WK_XCHG_PTR(&e->Object, nativeObject);
        WhIrqPublish(e);
        *object = nativeObject;
    } else {
        /* A partially connected ISR may already have published the entry.
         * Native failure rolls back its ISRs, but lookups can still hold it. */
        WhIrqClose(e, ops);
        (void)WK_XCHG(&e->State, WH_IRQ_RETIRED);
        WhIrqReclaim(table, ops, e);
    }
    ops->Unserialize();
    return status;
}
/* Split out admission so a test can pause after lookup, before increment. */
static __inline int WhIrqAdmit(WH_IRQ_ENTRY *e)
{
    if (!e) return 0;
    (void)e->Ops->FetchAdd(&e->Holders, 1);
    if (WK_LOAD(&e->State) == WH_IRQ_OPEN) return 1;
    (void)e->Ops->FetchAdd(&e->Holders, -1);
    return 0;
}
/* The processors a connected interrupt was given, 0 for any other object.
 * At any IRQL, as the lookup is. */
static __inline unsigned long WhIrqMask(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, void *object)
{
    long epoch = WhIrqBeginRead(table, ops);
    WH_IRQ_ENTRY *e = WhIrqFind(table, object);
    unsigned long mask = e ? e->Mask : 0;
    WhIrqEndRead(table, ops, epoch);
    return mask;
}
static __inline unsigned char WhIrqAcquire(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops,
                                         void *object, unsigned char current)
{
    WH_IRQ_ENTRY *e;
    unsigned char old;
    int admitted;
    long epoch = WhIrqBeginRead(table, ops);
    e = WhIrqFind(table, object);
    admitted = WhIrqAdmit(e);
    WhIrqEndRead(table, ops, epoch);
    if (!admitted) { ops->Refused(); return current; }
    old = ops->Raise(e->Irql);
    ops->Lock(e->Lock);
    return old;
}
/* The release is given only the interrupt and the old IRQL, so a release
 * that follows a refused acquire cannot be told from an admitted one while
 * another hold of the same generation is open; that driver error (an
 * acquire during its own disconnect) is logged at the acquire. */
static __inline void WhIrqRelease(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, void *object, unsigned char old)
{
    WH_IRQ_ENTRY *e;
    long epoch = WhIrqBeginRead(table, ops);
    e = WhIrqFind(table, object);
    if (e && WK_LOAD(&e->Holders)) {
        ops->Unlock(e->Lock);
        ops->Lower(old);
        (void)ops->FetchAdd(&e->Holders, -1);
    } else ops->Refused();
    WhIrqEndRead(table, ops, epoch);
}
static __inline void WhIrqDisconnect(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, void *object)
{
    WH_IRQ_ENTRY *e;
    ops->Serialize();
    e = WhIrqFind(table, object);
    if (e && WK_LOAD_PTR(&e->Object) == object) {
        WhIrqClose(e, ops);
        ops->Disconnect(object);
        (void)WK_XCHG(&e->State, WH_IRQ_RETIRED);
        WhIrqReclaim(table, ops, e);
    } else if (e) ops->Refused();          /* a processor's alias, not the object connected */
    else ops->Disconnect(object);         /* not connected through the host: the kernel's own */
    ops->Unserialize();
}

/* No documented APC-state query exists on the supported kernels. Identity
 * must precede this check; observing a changing field never identifies it. */
typedef struct { unsigned long Stamp, Checksum, Offset; unsigned char Width; } WH_APC_ID;
static __inline const WH_APC_ID *WhApcIdentity(const WH_APC_ID *ids, unsigned count,
                                               unsigned long stamp, unsigned long checksum)
{
    unsigned i;
    for (i = 0; i < count; ++i) if (ids[i].Stamp == stamp && ids[i].Checksum == checksum) return ids + i;
    return 0;
}
static __inline long WhApcValue(const volatile unsigned char *thread, const WH_APC_ID *id)
{
    const volatile unsigned char *p = thread + id->Offset;
    if (id->Width == 1) return (signed char)*p;
    /* NT 3.1 and 4.0 decrement a dword; do not use the test host's long. */
    return (int)((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24));
}

static __inline void WhApcEnterNt31(volatile unsigned char *thread, const WH_APC_ID *id)
{
    --*(volatile int *)(thread + id->Offset);
}

static __inline int WhApcVerify(const WH_APC_ID *id, volatile unsigned char *thread,
                                void (*enter)(void), void (*leave)(void))
{
    int ok;
    long baseline;
    if (!id || (id->Width != 1 && id->Width != 4) || !enter || !leave) return 0;
    /* A newly created system worker may already be in a critical region. */
    baseline = WhApcValue(thread, id);
    if (baseline != 0 && baseline != -1) return 0;
    enter(); ok = WhApcValue(thread, id) == baseline - 1;
    enter(); ok = ok && WhApcValue(thread, id) == baseline - 2;
    leave(); ok = ok && WhApcValue(thread, id) == baseline - 1;
    leave(); ok = ok && WhApcValue(thread, id) == baseline;
    return ok;
}
/* Query a complete descriptor through a handle opened, read and closed in
 * the System process, so that on a kernel with no OBJ_KERNEL_HANDLE the
 * handle is not left in a caller's process: the work runs directly when the
 * caller is the System process, on a system worker thread otherwise
 * (RunInSystem). A sizing race can enlarge it; every unsuccessful attempt
 * gives its buffer back. */
enum WH_SECURITY_PROVIDER {
    WhSecurityUnavailable, WhSecurityNative, WhSecurityZwCopy, WhSecurityNtCopy
};

static __inline enum WH_SECURITY_PROVIDER WhSecurityProvider(int get, int release,
    int open, int zwQuery, int ntQuery, int previousMode, int earlyOptIn)
{
    if (get && release) return WhSecurityNative;
    if (!open) return WhSecurityUnavailable;
    if (zwQuery) return WhSecurityZwCopy;
    if (earlyOptIn && ntQuery && previousMode) return WhSecurityNtCopy;
    return WhSecurityUnavailable;
}

static __inline int WhSecurityQueryInContext(int system, int zwQuery, int kernelMode)
{
    return system && (zwQuery || kernelMode);
}

struct WH_SECURITY_OPS;
typedef struct WH_SECURITY_WORK {
    const struct WH_SECURITY_OPS *Ops;
    void *Object;
    void **Descriptor;
    unsigned char *Allocated;
} WH_SECURITY_WORK;
typedef struct WH_SECURITY_OPS {
    int (*InSystem)(void);
    long (*RunInSystem)(WH_SECURITY_WORK *work);
    long (*Open)(void *object, void **handle);
    long (*Query)(void *handle, void *buffer, unsigned long bytes, unsigned long *needed);
    void (*Close)(void *handle);
    void *(*Allocate)(unsigned long bytes);
    void (*Free)(void *buffer);
} WH_SECURITY_OPS;
#define WH_SECURITY_SMALL (-1073741789L) /* STATUS_BUFFER_TOO_SMALL */
#define WH_SECURITY_NONE  (-1073741609L) /* STATUS_NO_SECURITY_ON_OBJECT */
static __inline long WhSecurityWork(WH_SECURITY_WORK *work)
{
    void *handle, *buffer = 0;
    unsigned long bytes = 0, needed = 0;
    long status;
    *work->Descriptor = 0;
    *work->Allocated = 0;
    status = work->Ops->Open(work->Object, &handle);
    if (status < 0) return status;
    for (;;) {
        status = work->Ops->Query(handle, buffer, bytes, &needed);
        if (status != WH_SECURITY_SMALL || needed <= bytes) break;
        if (buffer) work->Ops->Free(buffer);
        buffer = work->Ops->Allocate(needed);
        if (!buffer) { status = -1073741670L; break; }
        bytes = needed;
    }
    work->Ops->Close(handle);
    if (status == WH_SECURITY_NONE) {
        if (buffer) work->Ops->Free(buffer);
        return 0;
    }
    if (status >= 0) {
        *work->Descriptor = buffer;
        *work->Allocated = buffer != 0;
    } else if (buffer) work->Ops->Free(buffer);
    return status;
}
/* The open, query and close carried on a system worker thread: the object is
 * referenced before the queue and dereferenced after the wait, so it stays
 * alive until the worker is done; the results come back over the caller's
 * pointers, which the caller waits on. The record below is the part the
 * routine owns; the KEVENT and WORK_QUEUE_ITEM stay with the caller, which
 * lays them after it and passes its address as the context. */
typedef struct WH_SECURITY_WORKER {
    WH_SECURITY_WORK Work;
    long Status;
} WH_SECURITY_WORKER;
typedef struct {
    void *(*Allocate)(unsigned long bytes);
    void (*Free)(void *p);
    void (*Reference)(void *object);
    void (*Dereference)(void *object);
    void (*Queue)(void *context, void (*routine)(void *));
    void (*Wait)(void *context);
} WH_SECURITY_WORKER_OPS;
static void WhSecurityRunRoutine(void *context)
{
    WH_SECURITY_WORKER *w = context;
    w->Status = WhSecurityWork(&w->Work);
}
static __inline long WhSecurityRunWorker(const WH_SECURITY_WORKER_OPS *ops, WH_SECURITY_WORK *work)
{
    WH_SECURITY_WORKER *w = ops->Allocate(sizeof(*w));
    long status;
    if (!w) return -1073741670L;    /* STATUS_INSUFFICIENT_RESOURCES */
    w->Work = *work;
    w->Status = 0;
    ops->Reference(w->Work.Object);
    ops->Queue(w, WhSecurityRunRoutine);
    ops->Wait(w);
    status = w->Status;
    ops->Dereference(w->Work.Object);
    ops->Free(w);
    return status;
}
static __inline long WhSecurityGet(const WH_SECURITY_OPS *ops, void *object, void **descriptor, unsigned char *allocated)
{
    WH_SECURITY_WORK work;
    work.Ops = ops;
    work.Object = object;
    work.Descriptor = descriptor;
    work.Allocated = allocated;
    *descriptor = 0;
    *allocated = 0;
    if (ops->InSystem()) return WhSecurityWork(&work);
    return ops->RunInSystem(&work);
}
static __inline void WhSecurityRelease(const WH_SECURITY_OPS *ops, void *descriptor, unsigned char allocated)
{ if (allocated && descriptor) ops->Free(descriptor); }
#endif
