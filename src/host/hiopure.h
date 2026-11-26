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
enum { WH_IRQ_OPEN, WH_IRQ_CLOSING, WH_IRQ_RETIRED };
typedef struct {
    void *Object, *Lock;
    unsigned long OwnLock;              /* x86 KSPIN_LOCK, zero is free */
    unsigned char Irql;
    volatile long State, Holders;
} WH_IRQ_ENTRY;
typedef struct WH_IRQ_BLOCK {
    struct WH_IRQ_BLOCK *volatile Next;
    WH_IRQ_ENTRY *volatile Slots[WH_IRQ_SLOTS];
} WH_IRQ_BLOCK;
typedef struct { WH_IRQ_BLOCK *volatile First; } WH_IRQ_TABLE;
typedef struct {
    void *(*Allocate)(unsigned long bytes); /* zeroed, nonpaged */
    void (*Free)(void *p);
    void (*Serialize)(void);
    void (*Unserialize)(void);
    long (*Connect)(void *args, void **object, void *lock);
    void (*Disconnect)(void *object);
    unsigned char (*Raise)(unsigned char level);
    void (*Lower)(unsigned char level);
    void (*Lock)(void *lock);
    void (*Unlock)(void *lock);
    void (*Wait)(void);
    void (*Refused)(void);
} WH_IRQ_OPS;
static __inline WH_IRQ_ENTRY *WhIrqFind(WH_IRQ_TABLE *table, void *object)
{
    WH_IRQ_BLOCK *b;
    unsigned i;
    for (b = WK_LOAD_PTR(&table->First); b; b = WK_LOAD_PTR(&b->Next))
        for (i = 0; i < WH_IRQ_SLOTS; ++i) {
            WH_IRQ_ENTRY *e = WK_LOAD_PTR(&b->Slots[i]);
            if (e && e->Object == object && WK_LOAD(&e->State) != WH_IRQ_RETIRED) return e;
        }
    return 0;
}
static __inline long WhIrqConnect(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, void *args,
                                 void **object, void *lock, unsigned char irql)
{
    WH_IRQ_BLOCK *b, *last = 0;
    WH_IRQ_ENTRY *e;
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
        if (last) (void)WK_XCHG_PTR(&last->Next, b);
        else (void)WK_XCHG_PTR(&table->First, b);
        i = 0;
    }
    e->Lock = lock ? lock : &e->OwnLock;
    e->Irql = irql;
    status = ops->Connect(args, &e->Object, e->Lock);
    if (status >= 0) {
        e->State = WH_IRQ_OPEN;
        (void)WK_XCHG_PTR(&b->Slots[i], e);     /* publish only the complete record */
        *object = e->Object;
    } else ops->Free(e);
    ops->Unserialize();
    return status;
}
/* Split out admission so a test can pause after lookup, before increment. */
static __inline int WhIrqAdmit(WH_IRQ_ENTRY *e)
{
    if (!e) return 0;
    (void)WK_ADD_FETCH(&e->Holders, 1);
    if (WK_LOAD(&e->State) == WH_IRQ_OPEN) return 1;
    (void)WK_ADD_FETCH(&e->Holders, -1);
    return 0;
}
static __inline unsigned char WhIrqAcquire(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops,
                                         void *object, unsigned char current)
{
    WH_IRQ_ENTRY *e = WhIrqFind(table, object);
    unsigned char old;
    if (!WhIrqAdmit(e)) { ops->Refused(); return current; }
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
    WH_IRQ_ENTRY *e = WhIrqFind(table, object);
    if (!e || !WK_LOAD(&e->Holders)) { ops->Refused(); return; }
    ops->Unlock(e->Lock);
    ops->Lower(old);
    (void)WK_ADD_FETCH(&e->Holders, -1);
}
static __inline void WhIrqDisconnect(WH_IRQ_TABLE *table, const WH_IRQ_OPS *ops, void *object)
{
    WH_IRQ_ENTRY *e;
    ops->Serialize();
    e = WhIrqFind(table, object);
    if (e) {
        (void)WK_XCHG(&e->State, WH_IRQ_CLOSING);
        while (WK_LOAD(&e->Holders)) ops->Wait();
        ops->Disconnect(object);
        (void)WK_XCHG(&e->State, WH_IRQ_RETIRED);
        /* The entry and its lock remain readable for the host's lifetime. */
    } else ops->Refused();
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
static __inline int WhApcVerify(const WH_APC_ID *id, volatile unsigned char *thread,
                                void (*enter)(void), void (*leave)(void))
{
    int ok;
    if (!id || (id->Width != 1 && id->Width != 4) || !enter || !leave) return 0;
    ok = WhApcValue(thread, id) == 0;
    enter(); ok = ok && WhApcValue(thread, id) == -1;
    enter(); ok = ok && WhApcValue(thread, id) == -2;
    leave(); ok = ok && WhApcValue(thread, id) == -1;
    leave(); ok = ok && WhApcValue(thread, id) == 0;
    return ok;
}
/* Query a complete descriptor through a handle opened, read and closed in
 * the System process, so that on a kernel with no OBJ_KERNEL_HANDLE the
 * handle is not left in a caller's process: the work runs directly when the
 * caller is the System process, on a system worker thread otherwise
 * (RunInSystem). A sizing race can enlarge it; every unsuccessful attempt
 * gives its buffer back. */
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
    if (ops->InSystem()) return WhSecurityWork(&work);
    return ops->RunInSystem(&work);
}
static __inline void WhSecurityRelease(const WH_SECURITY_OPS *ops, void *descriptor, unsigned char allocated)
{ if (allocated && descriptor) ops->Free(descriptor); }
#endif
