/* NT executive resource guest probe (design record 0096).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkres_imports.h"

/* NT 4.0 DDK NTDDK.H gives the x86 resource ABI, including the fastcall
 * release. The Windows 2000 DDK gives the hosted layout used by record 0096.
 * Both layouts have the same offsets for the fields sampled here. */
#define CALL(name, signature) ((signature)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define INIT_EVENT CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))
#define SET_EVENT CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))
#define WAIT CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
#define DELAY CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
#define CURRENT CALL(KeGetCurrentThread, PKTHREAD (NTAPI *)(VOID))
#define IRQL CALL(KeGetCurrentIrql, KIRQL (NTAPI *)(VOID))
#define RAISE CALL(KfRaiseIrql, KIRQL (FASTCALL *)(KIRQL))
#define LOWER CALL(KfLowerIrql, VOID (FASTCALL *)(KIRQL))
#define CREATE CALL(PsCreateSystemThread, NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID))
#define TERMINATE CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))
#define REFERENCE CALL(ObReferenceObjectByHandle, NTSTATUS (NTAPI *)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION))
#define DEREFERENCE CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))
#define CLOSE CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))
#define ALLOC CALL(ExAllocatePool, PVOID (NTAPI *)(POOL_TYPE, SIZE_T))
#define FREE CALL(ExFreePool, VOID (NTAPI *)(PVOID))

typedef NTSTATUS (NTAPI *LIFETIME)(PERESOURCE);
typedef BOOLEAN (NTAPI *ACQUIRE)(PERESOURCE, BOOLEAN);
typedef BOOLEAN (NTAPI *TEST_OWNER)(PERESOURCE);
typedef ULONG (NTAPI *QUERY)(PERESOURCE);
#define XWAIT CALL(ExGetExclusiveWaiterCount, QUERY)
#define SWAIT CALL(ExGetSharedWaiterCount, QUERY)
#define OWNER CALL(ExIsResourceAcquiredSharedLite, QUERY)
#define XOWNER CALL(ExIsResourceAcquiredExclusiveLite, TEST_OWNER)
#define RELEASE CALL(ExReleaseResourceLite, VOID (FASTCALL *)(PERESOURCE))
#define RELEASE_ID CALL(ExReleaseResourceForThreadLite, VOID (NTAPI *)(PERESOURCE, ERESOURCE_THREAD))

#define STEP_MS 350
#define CASE_MS 2200
#define GATE_MS 3000
#define WORKERS 5
#define INFO "WKRES: INFO "
#define ALERT_ACCESS 0x0004

typedef enum { Exclusive, Shared, Starve, Strict } MODE;
typedef enum { Hold, HoldById, TryOther, TryShared, StrictAgain, ReleaseId } ACTION;
typedef struct {
    KAPC Apc;
    KEVENT Delivered;
} APC_SAMPLE;

typedef struct {
    HANDLE Handle;
    PVOID Object;
} THREAD;

typedef struct {
    THREAD Thread;
    PERESOURCE Resource;
    KEVENT Held, Proceed, Release;
    APC_SAMPLE Before, After, Interrupt;
    MODE Mode;
    ACTION Action;
    ULONG Recurse, Count, Mask;
    ERESOURCE_THREAD Id, ReleaseId;
    KIRQL BeforeIrql, AfterIrql;
    BOOLEAN Acquired, Exclusive, ApcBefore, ApcAfter, ApcsQueued, SampleApc;
} WORKER;

typedef struct {
    PCSTR Name;
    ULONG Value[4];
    BOOLEAN Info, Passed;
} RESULT;

typedef struct _CASE {
    ERESOURCE Resource;
    WORKER Workers[WORKERS];
    RESULT Results[64];
    ULONG Used;
    BOOLEAN Retain, Initialized;
    VOID (*Run)(struct _CASE *);
} CASE;

static BOOLEAN waitFor(PVOID object, LONG ms)
{
    LARGE_INTEGER timeout;
    timeout.QuadPart = (LONGLONG)(-10000 * ms);
    return WAIT(object, Executive, KernelMode, FALSE, &timeout) == STATUS_SUCCESS;
}

static VOID pauseFor(LONG ms)
{
    LARGE_INTEGER interval;
    interval.QuadPart = (LONGLONG)(-10000 * ms);
    DELAY(KernelMode, FALSE, &interval);
}

static VOID signal(PKEVENT event) { SET_EVENT(event, IO_NO_INCREMENT, FALSE); }
static VOID eventInit(PKEVENT event) { INIT_EVENT(event, NotificationEvent, FALSE); }

static BOOLEAN check(CASE *c, PCSTR name, BOOLEAN passed, ULONG detail)
{
    RESULT *result = &c->Results[c->Used++];
    result->Name = name;
    result->Passed = passed;
    result->Value[0] = detail;
    return passed;
}

#define CHECK(c, name, ok, detail) check(c, #name, (BOOLEAN)((ok) != 0), (ULONG)(detail))

static VOID info(CASE *c, PCSTR format, ULONG a, ULONG b, ULONG d, ULONG e)
{
    RESULT *result = &c->Results[c->Used++];
    result->Name = format;
    result->Info = TRUE;
    result->Value[0] = a;
    result->Value[1] = b;
    result->Value[2] = d;
    result->Value[3] = e;
}

static VOID sample(CASE *c, PCSTR format)
{
    PERESOURCE r = &c->Resource;
    info(c, format, XWAIT(r), SWAIT(r), r->ActiveCount, r->ContentionCount);
}

static BOOLEAN acquire(PERESOURCE r, MODE mode, BOOLEAN wait)
{
    switch (mode) {
    case Exclusive: return CALL(ExAcquireResourceExclusiveLite, ACQUIRE)(r, wait);
    case Shared: return CALL(ExAcquireResourceSharedLite, ACQUIRE)(r, wait);
    case Starve: return CALL(ExAcquireSharedStarveExclusive, ACQUIRE)(r, wait);
    case Strict: return CALL(ExAcquireSharedWaitForExclusive, ACQUIRE)(r, wait);
    }
    return FALSE;
}

static BOOLEAN tryExclusive(PERESOURCE r)
{
#ifdef WKRES_NATIVE
    return acquire(r, Exclusive, FALSE);
#else
    return CALL(ExTryToAcquireResourceExclusiveLite, TEST_OWNER)(r);
#endif
}

static VOID enterRegion(VOID)
{
#ifdef WKRES_NATIVE
    CALL(KeEnterCriticalRegion, VOID (NTAPI *)(VOID))();
#endif
}

static VOID leaveRegion(VOID)
{
#ifdef WKRES_NATIVE
    CALL(KeLeaveCriticalRegion, VOID (NTAPI *)(VOID))();
#endif
}

static NTSTATUS startThread(THREAD *t, PKSTART_ROUTINE start, PVOID context)
{
    ACCESS_MASK access = SYNCHRONIZE;
    NTSTATUS status;
#ifdef WKRES_NATIVE
    access |= ALERT_ACCESS;
#endif
    status = CREATE(&t->Handle, access, NULL, NULL, NULL, start, context);
    if (!NT_SUCCESS(status)) {
        t->Handle = NULL;
        return status;
    }
    return REFERENCE(t->Handle, SYNCHRONIZE, NULL, KernelMode, &t->Object, NULL);
}

/* Keep the context until the thread has terminated, including APC rundown. */
static BOOLEAN joinThread(THREAD *t, LONG ms)
{
    BOOLEAN done = !t->Handle || (t->Object && waitFor(t->Object, ms));
    if (t->Object) DEREFERENCE(t->Object);
    if (t->Handle) CLOSE(t->Handle);
    t->Object = NULL;
    t->Handle = NULL;
    return done;
}

static VOID apcNormal(PVOID context, PVOID arg1, PVOID arg2)
{
    (void)arg1; (void)arg2;
    signal(&((APC_SAMPLE *)context)->Delivered);
}

static VOID apcKernel(PKAPC apc, PKNORMAL_ROUTINE *normal, PVOID *context, PVOID *arg1, PVOID *arg2)
{
    (void)context; (void)arg1; (void)arg2;
    if (!*normal) signal(&CONTAINING_RECORD(apc, APC_SAMPLE, Apc)->Delivered);
}

static VOID apcRundown(PKAPC apc) { (void)apc; }

static BOOLEAN queueApc(APC_SAMPLE *sampleApc, PKTHREAD thread, PKNORMAL_ROUTINE normal)
{
    /* The reference kernels have no APC-state query. Use the APC exports
     * and the DDK's KAPC layout to observe delivery without reading KTHREAD. */
    typedef VOID (NTAPI *INIT_APC)(PKAPC, PKTHREAD, ULONG, PKKERNEL_ROUTINE,
        PKRUNDOWN_ROUTINE, PKNORMAL_ROUTINE, KPROCESSOR_MODE, PVOID);
    typedef BOOLEAN (NTAPI *QUEUE_APC)(PKAPC, PVOID, PVOID, KPRIORITY);
    eventInit(&sampleApc->Delivered);
    CALL(KeInitializeApc, INIT_APC)(&sampleApc->Apc, thread, 0 /* OriginalApcEnvironment */,
                                  apcKernel, apcRundown, normal, KernelMode, sampleApc);
    return CALL(KeInsertQueueApc, QUEUE_APC)(&sampleApc->Apc, NULL, NULL, IO_NO_INCREMENT);
}

static VOID NTAPI workerEntry(PVOID context)
{
    WORKER *w = context;
    PERESOURCE r = w->Resource;
    ULONG i, holds = 0;
    enterRegion();
    w->Id = (ERESOURCE_THREAD)CURRENT();
    switch (w->Action) {
    case TryOther:
        w->Acquired = tryExclusive(r);
        holds = w->Acquired;
        w->Count = OWNER(r);
        w->Exclusive = XOWNER(r);
        break;
    case TryShared:
        for (i = Shared; i <= Strict; ++i) {
            if (acquire(r, (MODE)i, FALSE)) {
                w->Mask |= 1UL << i;
                RELEASE(r);
            }
        }
        break;
    case ReleaseId:
        for (i = 0; i < w->Recurse; ++i) RELEASE_ID(r, w->ReleaseId);
        break;
    case StrictAgain:
        if (!acquire(r, Shared, FALSE)) break;
        signal(&w->Held);
        if (!waitFor(&w->Proceed, GATE_MS)) break;
        /* The controller releases the original share while this call waits.
         * If the call returns early, it still owns that original share. */
        w->Acquired = acquire(r, Strict, TRUE);
        holds = w->Acquired;
        w->Count = OWNER(r);
        signal(&w->Release);
        break;
    case Hold:
    case HoldById:
        if (w->SampleApc) {
            w->ApcsQueued = queueApc(&w->Before, CURRENT(), apcNormal);
            if (w->ApcsQueued) w->ApcBefore = waitFor(&w->Before.Delivered, 20);
        }
        w->BeforeIrql = IRQL();
        w->Acquired = acquire(r, w->Mode, TRUE);
        w->AfterIrql = IRQL();
        holds = w->Acquired;
        for (i = 1; i < w->Recurse && holds; ++i) {
            if (!acquire(r, w->Mode, FALSE)) break;
            ++holds;
        }
        if (w->SampleApc) {
            BOOLEAN queued = queueApc(&w->After, CURRENT(), apcNormal);
            w->ApcsQueued = w->ApcsQueued && queued;
            if (queued) w->ApcAfter = waitFor(&w->After.Delivered, 20);
        }
        w->Count = OWNER(r);
        w->Exclusive = XOWNER(r);
        signal(&w->Held);
        if (w->Action == HoldById) holds = 0;
        waitFor(&w->Release, GATE_MS);
        break;
    }
    while (holds) {
        RELEASE(r);
        --holds;
    }
    leaveRegion();
    TERMINATE(STATUS_SUCCESS);
}

static BOOLEAN launch(CASE *c, ULONG slot, ACTION action, MODE mode, ULONG count,
                      ERESOURCE_THREAD id, BOOLEAN apc)
{
    WORKER *w = &c->Workers[slot];
    NTSTATUS status;
    RtlZeroMemory(w, sizeof(*w));
    eventInit(&w->Held);
    eventInit(&w->Proceed);
    eventInit(&w->Release);
    w->Resource = &c->Resource;
    w->Action = action;
    w->Mode = mode;
    w->Recurse = count;
    w->ReleaseId = id;
    w->SampleApc = apc;
    status = startThread(&w->Thread, workerEntry, w);
    return CHECK(c, start_worker, NT_SUCCESS(status), status);
}

static BOOLEAN finishWorker(CASE *c, ULONG slot)
{
    if (joinThread(&c->Workers[slot].Thread, STEP_MS)) return TRUE;
    c->Retain = TRUE;
    return CHECK(c, worker_watchdog, FALSE, slot);
}

static BOOLEAN drain(CASE *c)
{
    ULONG i;
    BOOLEAN done = TRUE;
    for (i = 0; i < WORKERS; ++i) {
        if (c->Workers[i].Thread.Handle) signal(&c->Workers[i].Release);
    }
    for (i = 0; i < WORKERS; ++i) {
        if (!finishWorker(c, i)) done = FALSE;
    }
    return done;
}

static BOOLEAN waitCounts(PERESOURCE r, ULONG writers, ULONG readers)
{
    ULONG i;
    for (i = 0; i != STEP_MS / 10; ++i) {
        if (XWAIT(r) == writers && SWAIT(r) == readers) return TRUE;
        pauseFor(10);
    }
    return FALSE;
}

static BOOLEAN queue(CASE *c, ULONG slot, MODE mode, ULONG writers, ULONG readers, BOOLEAN apc)
{
    PERESOURCE r = &c->Resource;
    return launch(c, slot, Hold, mode, 1, 0, apc) &&
        CHECK(c, waiter_queued, waitCounts(r, writers, readers), (writers << 16) | readers);
}

static BOOLEAN ownerHold(CASE *c, MODE mode, ULONG *holds)
{
    if (!CHECK(c, acquire_owner, acquire(&c->Resource, mode, FALSE), mode)) return FALSE;
    ++*holds;
    return TRUE;
}

static VOID releaseHolds(PERESOURCE r, ULONG holds)
{
    while (holds) {
        RELEASE(r);
        --holds;
    }
}

static VOID testDispatch(CASE *c)
{
    PERESOURCE r = &c->Resource;
    KIRQL incoming = IRQL(), old = RAISE(DISPATCH_LEVEL);
    BOOLEAN irqlOk, acquired = FALSE;
    ULONG counts, owned;
    BOOLEAN exclusive;
#ifndef WKRES_NATIVE
    acquired = tryExclusive(r);
#endif
    irqlOk = IRQL() == DISPATCH_LEVEL;
    counts = XWAIT(r);
    irqlOk = irqlOk && IRQL() == DISPATCH_LEVEL;
    counts += SWAIT(r);
    irqlOk = irqlOk && IRQL() == DISPATCH_LEVEL;
    exclusive = XOWNER(r);
    irqlOk = irqlOk && IRQL() == DISPATCH_LEVEL;
    owned = OWNER(r);
    irqlOk = irqlOk && IRQL() == DISPATCH_LEVEL;
#ifndef WKRES_NATIVE
    CHECK(c, dispatch_owner_queries, exclusive && owned == 1, owned);
    if (acquired) RELEASE(r);
#else
    CHECK(c, dispatch_owner_queries, !exclusive && !owned, owned);
#endif
    irqlOk = irqlOk && IRQL() == DISPATCH_LEVEL;
    LOWER(old);
#ifndef WKRES_NATIVE
    CHECK(c, dispatch_try_acquire, acquired, acquired);
#else
    info(c, INFO "try_export=absent native_dispatch_queries=1\n", 0, 0, 0, 0);
#endif
    info(c, INFO "dispatch_irql_in=%u raised_from=%u out=%u\n", incoming, old, IRQL(), 0);
    CHECK(c, dispatch_queries_preserve_irql, irqlOk && !counts && IRQL() == incoming, IRQL());
}

static VOID interruptWaiter(CASE *c)
{
    PERESOURCE r = &c->Resource;
    WORKER *w = &c->Workers[0];
    ULONG before = r->ContentionCount;
#ifdef WKRES_NATIVE
    NTSTATUS status = CALL(ZwAlertThread, NTSTATUS (NTAPI *)(HANDLE))(w->Thread.Handle);
    CHECK(c, alert_sent, NT_SUCCESS(status), status);
#else
    /* NT 3.1 exports the APC pair but has no ZwAlertThread export. A special
     * kernel APC exercises dispatcher interruption while the request is queued. */
    info(c, INFO "alert_export=absent using=special-kernel-apc\n", 0, 0, 0, 0);
#endif
    if (CHECK(c, interrupt_enqueued, queueApc(&w->Interrupt, (PKTHREAD)w->Id, NULL), 0))
        CHECK(c, interrupt_delivered, waitFor(&w->Interrupt.Delivered, STEP_MS), STATUS_TIMEOUT);
    CHECK(c, interruption_keeps_waiter, XWAIT(r) == 1 && !waitFor(&w->Held, 0), XWAIT(r));
#ifndef WKRES_NATIVE
    CHECK(c, interruption_counts_once, before == r->ContentionCount, r->ContentionCount);
#else
    info(c, INFO "alert_contention_before=%u after=%u\n", before, r->ContentionCount, 0, 0);
#endif
}

static VOID testOrder(CASE *c, MODE mode)
{
    PERESOURCE r = &c->Resource;
    WORKER *w = c->Workers;
    ULONG holds = 0, writers, readers, i, resumed = 0;
    BOOLEAN barged, writerFirst, readerFirst;
    KIRQL old;

    if (!ownerHold(c, mode, &holds)) goto done;
    if (mode == Exclusive) {
        if (!ownerHold(c, mode, &holds)) goto done;
        CHECK(c, exclusive_recursion, XOWNER(r) && OWNER(r) == 2, OWNER(r));
        if (!launch(c, 0, TryOther, Exclusive, 0, 0, FALSE) || !finishWorker(c, 0)) goto done;
        CHECK(c, exclusive_try_other_thread, !w[0].Acquired, w[0].Acquired);
        CHECK(c, exclusive_query_other_thread, !w[0].Exclusive && !w[0].Count, w[0].Count);
        CHECK(c, failed_try_not_counted, !r->ContentionCount && !XWAIT(r), r->ContentionCount);
    }
    if (!queue(c, 0, Exclusive, 1, 0, TRUE)) goto done;
    if (mode == Exclusive) interruptWaiter(c);
    if (!queue(c, 1, Exclusive, 2, 0, FALSE)) goto done;
    for (i = 0; i < 3; ++i) {
        MODE reader = mode == Exclusive ? (MODE)(Shared + i) : Shared;
        if (!queue(c, 2 + i, reader, 2, 1 + i, FALSE)) goto done;
    }
    sample(c, INFO "queued writers=%u readers=%u active=%u contention=%u\n");
#ifndef WKRES_NATIVE
    CHECK(c, one_contention_per_request, r->ContentionCount == 5, r->ContentionCount);
#endif
    if (holds == 2) {
        RELEASE(r);
        --holds;
        CHECK(c, recursive_release_keeps_queue, XOWNER(r) && OWNER(r) == 1 &&
              XWAIT(r) == 2 && SWAIT(r) == 3, OWNER(r));
    }

    /* At DISPATCH_LEVEL a UP waiter cannot run before these observations.
     * On SMP each waiter holds its grant behind a gate. Record any that
     * already returned so the timing window is explicit in the reading. */
    old = RAISE(DISPATCH_LEVEL);
    RELEASE(r);
    --holds;
    writers = XWAIT(r);
    readers = SWAIT(r);
    for (i = 0; i < WORKERS; ++i) {
        if (waitFor(&w[i].Held, 0)) resumed |= 1UL << i;
    }
#ifndef WKRES_NATIVE
    barged = tryExclusive(r);
    LOWER(old);
#else
    LOWER(old);
    barged = tryExclusive(r);
#endif
    if (barged) RELEASE(r);
    writerFirst = writers == 1 && readers == 3;
    readerFirst = writers == 2 && readers == 0;
    if (mode == Exclusive)
        info(c, writerFirst ? INFO "order=exclusive-release:writer-first\n" :
               readerFirst ? INFO "order=exclusive-release:readers-first\n" :
               INFO "order=exclusive-release:unknown\n", 0, 0, 0, 0);
    else
        info(c, writerFirst ? INFO "order=shared-release:writer-first\n" :
               readerFirst ? INFO "order=shared-release:readers-first\n" :
               INFO "order=shared-release:unknown\n", 0, 0, 0, 0);
    if (mode == Exclusive)
        CHECK(c, grant_order_exclusive_release, readerFirst, (writers << 16) | readers);
    else
        CHECK(c, grant_order_shared_release, writerFirst, (writers << 16) | readers);
    info(c, INFO "at_grant writers=%u readers=%u resumed_mask=%x barged=%u\n", writers, readers, resumed, barged);
    sample(c, INFO "after_release writers=%u readers=%u active=%u contention=%u\n");
    CHECK(c, waiter_count_drops_at_grant, writerFirst || readerFirst, (writers << 16) | readers);
    CHECK(c, reserved_handoff, !barged, barged);
    if (writerFirst) {
        /* The API does not promise which of the two writers takes the grant. */
        for (i = 0; i < STEP_MS / 10; ++i) {
            if (waitFor(&w[0].Held, 0) || waitFor(&w[1].Held, 0)) break;
            pauseFor(10);
        }
        CHECK(c, writer_returns_with_grant, i != STEP_MS / 10, i);
    } else if (readerFirst) {
        for (i = 2; i < WORKERS; ++i) {
            BOOLEAN ready = waitFor(&w[i].Held, STEP_MS);
            CHECK(c, reader_returns_with_grant, ready && w[i].Acquired && w[i].Count == 1, i);
        }
    }
done:
    releaseHolds(r, holds);
    if (drain(c) && w[0].SampleApc) {
        CHECK(c, waiting_writer_acquired, w[0].Acquired && w[0].Exclusive, w[0].Count);
        info(c, INFO "wait_irql_in=%u out=%u normal_apc_before=%u after=%u\n",
             w[0].BeforeIrql, w[0].AfterIrql, w[0].ApcBefore, w[0].ApcAfter);
        CHECK(c, wait_preserves_irql_and_apcs, w[0].ApcsQueued && w[0].BeforeIrql == PASSIVE_LEVEL &&
              w[0].AfterIrql == w[0].BeforeIrql && w[0].ApcBefore == w[0].ApcAfter, w[0].AfterIrql);
        for (i = 1; i < WORKERS; ++i) {
            if (w[i].Resource)
                CHECK(c, waiter_eventually_acquired, w[i].Acquired && w[i].Count == 1, i);
        }
        sample(c, INFO "drained writers=%u readers=%u active=%u contention=%u\n");
    }
}

static VOID testExclusive(CASE *c) { testOrder(c, Exclusive); }
static VOID testShared(CASE *c) { testOrder(c, Shared); }

static VOID testFairness(CASE *c)
{
    PERESOURCE r = &c->Resource;
    ULONG holds = 0, i, mask = 0;
    if (!ownerHold(c, Shared, &holds) || !queue(c, 0, Exclusive, 1, 0, FALSE)) goto done;
    for (i = Shared; i <= Strict; ++i) {
        if (acquire(r, (MODE)i, FALSE)) {
            mask |= 1UL << i;
            RELEASE(r);
        }
    }
    CHECK(c, shared_owner_with_writer, mask == ((1UL << Shared) | (1UL << Starve)), mask);
    if (launch(c, 1, TryShared, Shared, 0, 0, FALSE) && finishWorker(c, 1))
        CHECK(c, unrelated_reader_with_writer, c->Workers[1].Mask == (1UL << Starve), c->Workers[1].Mask);
done:
    releaseHolds(r, holds);
    drain(c);
}

static VOID testStrict(CASE *c)
{
    PERESOURCE r = &c->Resource;
    WORKER *reader = &c->Workers[0];
    BOOLEAN ready;
    if (!launch(c, 0, StrictAgain, Strict, 0, 0, FALSE)) goto done;
    if (!CHECK(c, strict_original_share, waitFor(&reader->Held, STEP_MS), STATUS_TIMEOUT)) goto done;
    ready = queue(c, 1, Exclusive, 1, 0, FALSE);
    signal(&reader->Proceed);
    if (ready) {
        ready = waitCounts(r, 1, 1);
        CHECK(c, strict_owner_queues, ready, SWAIT(r));
    }
    /* Only release an original hold that still exists. If the nested call
     * returned early, the worker has released just the nested acquisition. */
    RELEASE_ID(r, reader->Id);
    if (ready) {
        BOOLEAN writer = waitFor(&c->Workers[1].Held, STEP_MS);
        CHECK(c, strict_writer_precedes_reader, writer && c->Workers[1].Acquired &&
              !waitFor(&reader->Release, 0), writer);
        signal(&c->Workers[1].Release);
    }
    if (finishWorker(c, 0))
        CHECK(c, strict_recursion_after_cross_thread_release, reader->Acquired && reader->Count == 1, reader->Count);
done:
    drain(c);
}

static VOID testConvert(CASE *c)
{
    PERESOURCE r = &c->Resource;
    ULONG holds = 0, i, writers, readers;
    BOOLEAN retained;
    KIRQL old;
    static const MODE modes[] = { Shared, Starve, Strict };
    if (!ownerHold(c, Exclusive, &holds) || !ownerHold(c, Exclusive, &holds) ||
        !queue(c, 0, Exclusive, 1, 0, FALSE)) goto done;
    for (i = 0; i < 3; ++i) {
        if (!queue(c, i + 1, modes[i], 1, i + 1, FALSE)) goto done;
    }
    old = RAISE(APC_LEVEL);
    CALL(ExConvertExclusiveToSharedLite, VOID (NTAPI *)(PERESOURCE))(r);
    retained = !XOWNER(r) && OWNER(r) == 2;
    writers = XWAIT(r);
    readers = SWAIT(r);
    LOWER(old);
    CHECK(c, convert_retains_two_shares, retained, OWNER(r));
    holds = OWNER(r);
    CHECK(c, convert_grants_readers_only, writers == 1 && !readers, (writers << 16) | readers);
    sample(c, INFO "converted writers=%u readers=%u active=%u contention=%u\n");
    for (i = 1; i <= 3; ++i) {
        BOOLEAN ready = waitFor(&c->Workers[i].Held, STEP_MS);
        CHECK(c, convert_reader_owns_share, ready && c->Workers[i].Acquired &&
              c->Workers[i].Count == 1, i);
    }
    CHECK(c, convert_writer_waits, !waitFor(&c->Workers[0].Held, 0) && XWAIT(r) == 1, XWAIT(r));
    if (holds) {
        RELEASE(r);
        --holds;
        CHECK(c, converted_share_recursion_decrements, OWNER(r) == holds, OWNER(r));
    }
    releaseHolds(r, holds);
    holds = 0;
    CHECK(c, convert_writer_waits_for_other_readers, !waitFor(&c->Workers[0].Held, 0) &&
          XWAIT(r) == 1, XWAIT(r));
    for (i = 1; i <= 2; ++i) {
        signal(&c->Workers[i].Release);
        if (!finishWorker(c, i)) goto done;
    }
    CHECK(c, convert_writer_waits_for_last_reader, !waitFor(&c->Workers[0].Held, 0) &&
          XWAIT(r) == 1, XWAIT(r));
done:
    releaseHolds(r, holds);
    if (drain(c) && c->Workers[0].Resource)
        CHECK(c, convert_writer_eventually_granted, c->Workers[0].Acquired &&
              c->Workers[0].Exclusive, c->Workers[0].Acquired);
}

static VOID testTransfer(CASE *c, MODE mode)
{
#if defined(WKRES_NATIVE351)
    (void)mode;
    info(c, INFO "owner_pointer_export=absent\n", 0, 0, 0, 0);
#else
    PERESOURCE r = &c->Resource;
    ERESOURCE_THREAD tag = (ERESOURCE_THREAD)&c->Workers[1] | 3;
    ULONG holds = 0;
    if (!ownerHold(c, mode, &holds) || !ownerHold(c, mode, &holds)) {
        releaseHolds(r, holds);
        return;
    }
#ifndef WKRES_NATIVE
    RELEASE_ID(r, (ERESOURCE_THREAD)&c->Workers[2] | 3);
    CHECK(c, unknown_owner_leaves_holds, OWNER(r) == 2, OWNER(r));
#endif
    CALL(ExSetResourceOwnerPointer, VOID (NTAPI *)(PERESOURCE, PVOID))(r, (PVOID)tag);
#ifndef WKRES_NATIVE
    CHECK(c, former_owner_has_no_hold, !OWNER(r) && !XOWNER(r), OWNER(r));
#endif
    if (!launch(c, 0, ReleaseId, mode, holds, tag, FALSE) || !finishWorker(c, 0)) return;
    CHECK(c, other_thread_released_tag, !r->ActiveCount, r->ActiveCount);
#endif
}

static VOID testSharedTag(CASE *c) { testTransfer(c, Shared); }
static VOID testExclusiveTag(CASE *c) { testTransfer(c, Exclusive); }

static VOID releaseGrowth(CASE *c)
{
    ULONG i, n;
    for (i = 0; i < 4; ++i) {
        WORKER *w = &c->Workers[i];
        if (!w->Thread.Handle || !waitFor(&w->Held, 0)) continue;
        for (n = 0; n < w->Count; ++n) RELEASE_ID(&c->Resource, w->Id);
    }
}

static VOID testGrowth(CASE *c)
{
    PERESOURCE r = &c->Resource;
    ULONG cycle, i;
    NTSTATUS status;
    PRINT(INFO "growth_begin resource=%p\n", r);
    for (cycle = 0; cycle < 4; ++cycle) {
        for (i = 0; i < 4; ++i) {
            if (!launch(c, i, HoldById, Shared, i + 1, 0, FALSE) ||
                !CHECK(c, growth_worker_holds, waitFor(&c->Workers[i].Held, STEP_MS) &&
                       c->Workers[i].Count == i + 1, i)) goto done;
        }
        CHECK(c, shared_owner_table_grew, r->OwnerTable && r->ActiveCount == 4, r->ActiveCount);
        CHECK(c, unrelated_shared_count_zero, !OWNER(r), OWNER(r));
        PRINT(INFO "growth_cycle=%u resource=%p table=%p active=%u\n",
              cycle, r, r->OwnerTable, (ULONG)r->ActiveCount);
        /* Parked workers won't touch their shares after the controller
         * releases by ID. ReleaseResourceForThreadLite is the owner-ID ABI. */
        releaseGrowth(c);
        if (!drain(c)) return;
        CHECK(c, release_all_by_id, !r->ActiveCount, r->ActiveCount);
        if (cycle == 3) break;
        if (cycle == 2) {
            status = CALL(ExDeleteResourceLite, LIFETIME)(r);
            if (!CHECK(c, delete_grown_resource, status == STATUS_SUCCESS, status)) {
                c->Retain = TRUE;
                return;
            }
            c->Initialized = FALSE;
            PRINT(INFO "growth_deleted cycle=%u resource=%p\n", cycle, r);
            status = CALL(ExInitializeResourceLite, LIFETIME)(r);
            if (!CHECK(c, initialize_after_delete, status == STATUS_SUCCESS, status)) {
                c->Retain = TRUE;
                return;
            }
            c->Initialized = TRUE;
        } else {
            status = CALL(ExReinitializeResourceLite, LIFETIME)(r);
            if (!CHECK(c, reinitialize, status == STATUS_SUCCESS, status)) return;
        }
        CHECK(c, reset_fields, !r->ActiveCount && !XWAIT(r) && !SWAIT(r) &&
              !OWNER(r) && !XOWNER(r), r->Flag);
#ifndef WKRES_NATIVE
        CHECK(c, hosted_reset_discards_table, !r->OwnerTable && !r->ContentionCount, r->ContentionCount);
#endif
        PRINT(INFO "reset_cycle=%u resource=%p table=%p contention=%u\n",
              cycle, r, r->OwnerTable, r->ContentionCount);
    }
    return;
done:
    releaseGrowth(c);
    drain(c);
}

static VOID NTAPI caseEntry(PVOID context)
{
    CASE *c = context;
    PERESOURCE r = &c->Resource;
    NTSTATUS status;
    enterRegion();
    RtlFillMemory(r, sizeof(*r), 0xa5);
    status = CALL(ExInitializeResourceLite, LIFETIME)(r);
    if (CHECK(c, initialize, status == STATUS_SUCCESS, status)) {
        c->Initialized = TRUE;
        CHECK(c, initial_fields, !r->ActiveCount && !r->Flag && !r->OwnerTable &&
              !r->OwnerThreads[0].OwnerThread && !r->OwnerThreads[1].OwnerThread &&
              !r->OwnerThreads[0].OwnerCount && !r->OwnerThreads[1].OwnerCount &&
              !XWAIT(r) && !SWAIT(r) && !r->ContentionCount, r->Flag);
        c->Run(c);
        if (!c->Retain && c->Initialized &&
            CHECK(c, quiescent, !r->ActiveCount && !XWAIT(r) && !SWAIT(r), r->ActiveCount)) {
            status = CALL(ExDeleteResourceLite, LIFETIME)(r);
            if (!CHECK(c, delete, status == STATUS_SUCCESS, status)) c->Retain = TRUE;
            else if (c->Run == testGrowth) PRINT(INFO "growth_deleted cycle=3 resource=%p\n", r);
        } else c->Retain = TRUE;
    } else c->Retain = TRUE;
    leaveRegion();
    TERMINATE(STATUS_SUCCESS);
}

#ifndef WKRES_NATIVE
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    (void)driver; (void)device;
    return STATUS_SUCCESS;
}
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    static const struct { PCSTR Name; VOID (*Run)(CASE *); } cases[] = {
        { "dispatch", testDispatch }, { "exclusive_order", testExclusive }, { "shared_order", testShared },
        { "shared_modes", testFairness }, { "strict_recursion", testStrict }, { "convert", testConvert },
        { "shared_tag", testSharedTag }, { "exclusive_tag", testExclusiveTag }, { "owner_table", testGrowth }
    };
    ULONG i, j, checks = 0, failed = 0;
    (void)registry;
#ifndef WKRES_NATIVE
    if (!driver->DriverExtension) return STATUS_UNSUCCESSFUL;
    driver->DriverExtension->AddDevice = addDevice;
#else
    (void)driver;
#endif
    /* Nine independent cases at 2.2 seconds each. The resource acquire DDI
     * has no timeout, so a stuck case keeps its context and cannot block
     * another case. Keep the image resident for any outstanding threads. */
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        CASE *c = ALLOC(NonPagedPool, sizeof(*c));
        THREAD thread = { NULL, NULL };
        NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
        BOOLEAN joined = FALSE;
        if (c) {
            RtlZeroMemory(c, sizeof(*c));
            c->Run = cases[i].Run;
            status = startThread(&thread, caseEntry, c);
            joined = joinThread(&thread, CASE_MS);
        }
        if (!joined || !NT_SUCCESS(status)) {
            ++checks;
            ++failed;
            PRINT("WKRES: FAIL %s watchdog_or_start=%08x\n", cases[i].Name,
                  NT_SUCCESS(status) ? STATUS_TIMEOUT : status);
            if (joined) FREE(c);
            else if (c) PRINT("WKRES: INFO retained_case_context=%p\n", c);
            continue;
        }
        PRINT("WKRES: INFO case=%s resource=%p\n", cases[i].Name, &c->Resource);
        for (j = 0; j < c->Used; ++j) {
            RESULT *r = &c->Results[j];
            if (r->Info) {
                PRINT(r->Name, r->Value[0], r->Value[1], r->Value[2], r->Value[3]);
                continue;
            }
            ++checks;
            if (r->Passed) PRINT("WKRES: PASS %s\n", r->Name);
            else {
                ++failed;
                PRINT("WKRES: FAIL %s detail=%08x\n", r->Name, r->Value[0]);
            }
        }
        if (!c->Retain) FREE(c);
    }
    PRINT("WKRES: %u checks, %u failed\n", checks, failed);
    return STATUS_SUCCESS;
}
