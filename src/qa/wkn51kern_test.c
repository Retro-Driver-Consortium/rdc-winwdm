/* Host tests of the kernel names the NDIS 5.1 loader stubs answer
 * themselves (ndis/wkn51kern.c; design record 0044, sections 3.2.1 and 3.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WK51_KERN_TEST
#include "../ndis/wkn51kern.c"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static void *freed;
static PKSPIN_LOCK initialized, popLock, pushLock;
static int frees, initializations;

void KeInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; initialized = lock; }
void ExFreePool(void *block) { freed = block; ++frees; }
/* The system's forms, as a lock-taking NTKERN keeps the header. */
PSINGLE_LIST_ENTRY ExInterlockedPopEntrySList(PSLIST_HEADER head, PKSPIN_LOCK lock)
{
    PSINGLE_LIST_ENTRY first = head->s.Next.Next;
    popLock = lock;
    if (first) { head->s.Next.Next = first->Next; --head->s.Depth; ++head->s.Sequence; }
    return first;
}
PSINGLE_LIST_ENTRY ExInterlockedPushEntrySList(PSLIST_HEADER head, PSINGLE_LIST_ENTRY entry, PKSPIN_LOCK lock)
{
    PSINGLE_LIST_ENTRY first = head->s.Next.Next;
    pushLock = lock;
    entry->Next = first;
    head->s.Next.Next = entry;
    ++head->s.Depth; ++head->s.Sequence;
    return first;
}
/* As NT's: the whole packet cleared, its size, stack count and current
 * location set, the allocation flags lost. */
void IoInitializeIrp(PIRP irp, USHORT size, CCHAR stacks)
{
    ++initializations;
    memset(irp, 0, sizeof(*irp));
    irp->Size = size;
    irp->StackCount = stacks;
    irp->CurrentLocation = (CCHAR)(stacks + 1);
}

static void freeWithTag(void)
{
    int block;
    puts("free_with_tag_frees_the_block_whatever_the_tag");
    Wk51ExFreePoolWithTag(&block, 0x31356b57UL);
    CHECK(freed == &block && frees == 1);
    Wk51ExFreePoolWithTag(&block, 0);
    CHECK(frees == 2);
}

static void slist(void)
{
    SLIST_HEADER head;
    SINGLE_LIST_ENTRY a, b;
    puts("slist_push_pop_lifo_on_the_system_header_under_one_lock");
    memset(&head, 0, sizeof(head));
    Wk51KernelInitialize();
    CHECK(initialized == &slistLock);
    CHECK(Wk51InterlockedPopEntrySList(&head) == NULL);
    CHECK(Wk51InterlockedPushEntrySList(&head, &a) == NULL);
    CHECK(Wk51InterlockedPushEntrySList(&head, &b) == &a);
    CHECK(head.s.Depth == 2 && pushLock == &slistLock);
    CHECK(Wk51InterlockedPopEntrySList(&head) == &b);
    CHECK(Wk51InterlockedPopEntrySList(&head) == &a);
    CHECK(Wk51InterlockedPopEntrySList(&head) == NULL);
    CHECK(head.s.Depth == 0 && popLock == &slistLock);
}

static void reuse(void)
{
    IRP irp;
    puts("reuse_irp_reinitializes_and_keeps_allocation_flags_and_status");
    memset(&irp, 0, sizeof(irp));
    irp.Size = 0x94; irp.StackCount = 3; irp.CurrentLocation = 1;
    irp.AllocationFlags = 0x5;
    irp.IoStatus.Status = 0; irp.IoStatus.Information = 77;
    Wk51IoReuseIrp(&irp, (long)0xc00000bbL);
    CHECK(initializations == 1);
    CHECK(irp.Size == 0x94 && irp.StackCount == 3 && irp.CurrentLocation == 4);
    CHECK(irp.AllocationFlags == 0x5);
    CHECK(irp.IoStatus.Status == (long)0xc00000bbL && irp.IoStatus.Information == 0);
}

static void query(void)
{
    unsigned char buffer[16];
    unsigned long returned = 99;
    unsigned long i;
    puts("query_system_information_answers_invalid_class_and_writes_nothing");
    memset(buffer, 0xa5, sizeof(buffer));
    CHECK(Wk51QuerySystemInformation(76, buffer, sizeof(buffer), &returned) == (long)0xc0000003L);
    CHECK(returned == 0);
    for (i = 0; i < sizeof(buffer); ++i) CHECK(buffer[i] == 0xa5);
    CHECK(Wk51QuerySystemInformation(0, buffer, sizeof(buffer), NULL) == (long)0xc0000003L);
    returned = 5;
    CHECK(Wk51QuerySystemInformation(11, NULL, 0, &returned) == (long)0xc0000003L && returned == 0);
}

static void routedForms(void)
{
    void *object = (void *)1;
    unsigned long size = 5;
    puts("wmi_block_absent_and_bugcheck_reason_refused");
    CHECK(Wk51WmiOpenBlock((void *)2, 1, &object) == (long)0xc0000295L && object == NULL);
    CHECK(Wk51WmiOpenBlock((void *)2, 1, NULL) == (long)0xc0000295L);
    CHECK(Wk51WmiQueryAllData((void *)3, &size, NULL) == (long)0xc0000008L && size == 5);
    CHECK(Wk51RegisterBugCheckReason((void *)4, (void *)5, 1, (unsigned char *)"x") == 0);
    CHECK(Wk51DeregisterBugCheckReason((void *)4) == 0);
}

typedef struct {
    IO_CSQ csq;
    PIRP entries[3];
    unsigned count, inserts, removes, completes, extendedInserts;
    NTSTATUS insertStatus;
    int locked;
    PIRP completedIrp;
} TEST_QUEUE;

static int cancelLockHeld;
static unsigned cancelReleases;

void IoReleaseCancelSpinLock(KIRQL irql)
{
    CHECK(cancelLockHeld && irql == 1);
    cancelLockHeld = 0;
    ++cancelReleases;
}

static void NTAPI queueAcquire(PIO_CSQ q, PKIRQL irql)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    CHECK(!queue->locked && !cancelLockHeld);
    queue->locked = 1;
    *irql = 2;
}

static void NTAPI queueRelease(PIO_CSQ q, KIRQL irql)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    CHECK(queue->locked && irql == 2);
    queue->locked = 0;
}

static void NTAPI queueInsert(PIO_CSQ q, PIRP irp)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    CHECK(queue->locked && queue->count < 3);
    queue->entries[queue->count++] = irp;
    ++queue->inserts;
}

static NTSTATUS NTAPI queueInsertEx(PIO_CSQ q, PIRP irp, PVOID insertContext)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    CHECK(queue->locked && insertContext == NULL);
    ++queue->extendedInserts;
    if (NT_SUCCESS(queue->insertStatus))
        queueInsert(q, irp);
    return queue->insertStatus;
}

static void NTAPI queueRemove(PIO_CSQ q, PIRP irp)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    unsigned i;
    CHECK(queue->locked);
    for (i = 0; i < queue->count; ++i)
        if (queue->entries[i] == irp)
            break;
    CHECK(i < queue->count);
    if (i == queue->count)
        return;
    --queue->count;
    for (; i < queue->count; ++i)
        queue->entries[i] = queue->entries[i + 1];
    ++queue->removes;
}

static PIRP NTAPI queuePeek(PIO_CSQ q, PIRP previous, PVOID match)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    unsigned i = 0;
    CHECK(queue->locked);
    if (previous) {
        while (i < queue->count && queue->entries[i] != previous)
            ++i;
        CHECK(i < queue->count);
        ++i;
    }
    for (; i < queue->count; ++i)
        if (!match || match == queue->entries[i])
            return queue->entries[i];
    return NULL;
}

static void NTAPI queueComplete(PIO_CSQ q, PIRP irp)
{
    TEST_QUEUE *queue = (TEST_QUEUE *)q;
    CHECK(!queue->locked && !cancelLockHeld);
    CHECK(irp->Cancel && irp->PendingMarked && !irp->CancelRoutine);
    CHECK(!irp->Tail.Overlay.DriverContext[3]);
    ++queue->completes;
    queue->completedIrp = irp;
}

static void queueInit(TEST_QUEUE *queue)
{
    memset(queue, 0, sizeof(*queue));
    queue->csq.ReservePointer = queue;
    CHECK(Wk51IoCsqInitialize(&queue->csq, queueInsert, queueRemove, queuePeek,
                              queueAcquire, queueRelease, queueComplete) == STATUS_SUCCESS);
    CHECK(queue->csq.Type == IO_TYPE_CSQ && !queue->csq.ReservePointer);
    CHECK(queue->csq.CsqInsertIrp == queueInsert && queue->csq.CsqRemoveIrp == queueRemove);
    CHECK(queue->csq.CsqPeekNextIrp == queuePeek && queue->csq.CsqCompleteCanceledIrp == queueComplete);
    CHECK(queue->csq.CsqAcquireLock == queueAcquire && queue->csq.CsqReleaseLock == queueRelease);
}

static void csqNullAndEmpty(void)
{
    TEST_QUEUE queue;
    IO_CSQ_IRP_CONTEXT context = {0};
    IRP irp = {0};
    puts("csq_initializes_and_handles_null_and_empty_queue");
    queueInit(&queue);
    CHECK(Wk51IoCsqInitialize(NULL, queueInsert, queueRemove, queuePeek, queueAcquire,
                              queueRelease, queueComplete) == STATUS_INVALID_PARAMETER);
    CHECK(Wk51IoCsqInitialize(&queue.csq, queueInsert, queueRemove, queuePeek, queueAcquire,
                              queueRelease, NULL) == STATUS_INVALID_PARAMETER);
    Wk51IoCsqInsertIrp(NULL, &irp, &context);
    Wk51IoCsqInsertIrp(&queue.csq, NULL, &context);
    CHECK(!queue.inserts && !context.Irp && !irp.PendingMarked);
    CHECK(Wk51IoCsqRemoveIrp(NULL, &context) == NULL);
    CHECK(Wk51IoCsqRemoveIrp(&queue.csq, NULL) == NULL);
    CHECK(Wk51IoCsqRemoveIrp(&queue.csq, &context) == NULL);
    CHECK(Wk51IoCsqRemoveNextIrp(NULL, NULL) == NULL);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, NULL) == NULL);
    CHECK(!queue.locked);
}

static void csqInsertEx(void)
{
    TEST_QUEUE queue;
    IO_CSQ_IRP_CONTEXT context = {0};
    IRP accepted = {0}, rejected = {0};
    INSERT_CALLBACK callback;

    puts("csq_plain_insert_passes_null_to_extended_callback_and_honors_failure");
    queueInit(&queue);
    callback.extended = queueInsertEx;
    queue.csq.CsqInsertIrp = callback.basic;
    queue.csq.Type = IO_TYPE_CSQ_EX;

    queue.insertStatus = STATUS_INVALID_PARAMETER;
    Wk51IoCsqInsertIrp(&queue.csq, &rejected, &context);
    CHECK(!queue.locked && !queue.count && !queue.inserts && !queue.completes);
    CHECK(queue.extendedInserts == 1);
    CHECK(context.Type == IO_TYPE_CSQ_IRP_CONTEXT && context.Csq == &queue.csq && !context.Irp);
    CHECK(!rejected.CancelRoutine && !rejected.PendingMarked && !rejected.Tail.Overlay.DriverContext[3]);

    queue.insertStatus = STATUS_SUCCESS;
    Wk51IoCsqInsertIrp(&queue.csq, &accepted, &context);
    CHECK(queue.extendedInserts == 2);
    CHECK(!queue.locked && queue.count == 1 && queue.inserts == 1);
    CHECK(context.Irp == &accepted && accepted.CancelRoutine && accepted.PendingMarked);
    CHECK(accepted.Tail.Overlay.DriverContext[3] == &context);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, NULL) == &accepted);
    CHECK(!queue.count && queue.removes == 1 && !context.Irp);
}

static void csqRemove(void)
{
    TEST_QUEUE queue, other;
    IRP first = {0}, middle = {0}, last = {0}, absent = {0};
    IO_CSQ_IRP_CONTEXT context = {0};
    puts("csq_removes_by_context_and_peek_filter_then_in_fifo_order");
    queueInit(&queue);
    queueInit(&other);
    Wk51IoCsqInsertIrp(&queue.csq, &first, NULL);
    Wk51IoCsqInsertIrp(&queue.csq, &middle, &context);
    Wk51IoCsqInsertIrp(&queue.csq, &last, NULL);
    CHECK(context.Type == IO_TYPE_CSQ_IRP_CONTEXT && context.Irp == &middle && context.Csq == &queue.csq);
    CHECK(middle.PendingMarked && middle.Tail.Overlay.DriverContext[3] == &context);
    CHECK(Wk51IoCsqRemoveIrp(&other.csq, &context) == NULL && context.Irp == &middle);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, &absent) == NULL && queue.count == 3);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, &last) == &last);
    CHECK(Wk51IoCsqRemoveIrp(&queue.csq, &context) == &middle);
    CHECK(!context.Irp && !middle.CancelRoutine && !middle.Tail.Overlay.DriverContext[3]);
    CHECK(Wk51IoCsqRemoveIrp(&queue.csq, &context) == NULL);
    Wk51IoCsqInsertIrp(&queue.csq, &last, NULL);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, NULL) == &first);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, NULL) == &last);
    CHECK(!queue.count && queue.inserts == 4 && queue.removes == 4 && !queue.completes);
}

static void csqCancellation(void)
{
    TEST_QUEUE queue;
    IRP preCanceled = {0}, queued = {0}, contextless = {0}, survivor = {0};
    IO_CSQ_IRP_CONTEXT preContext = {0}, liveContext = {0};
    PDRIVER_CANCEL routine;
    puts("csq_completes_pre_canceled_and_queued_irps_once");
    queueInit(&queue);
    preCanceled.Cancel = 1;
    Wk51IoCsqInsertIrp(&queue.csq, &preCanceled, &preContext);
    CHECK(queue.inserts == 1 && queue.removes == 1 && !queue.count);
    CHECK(queue.completes == 1 && queue.completedIrp == &preCanceled && !preContext.Irp);
    Wk51IoCsqInsertIrp(&queue.csq, &queued, &liveContext);
    Wk51IoCsqInsertIrp(&queue.csq, &survivor, NULL);

    /* Choose the ordering where IoCancelIrp claims the first IRP before
     * the driver attempts removal. RemoveNext must continue past it. */
    queued.Cancel = 1;
    routine = WK_XCHG_PTR(&queued.CancelRoutine, NULL);
    CHECK(routine != NULL);
    CHECK(Wk51IoCsqRemoveIrp(&queue.csq, &liveContext) == NULL && liveContext.Irp == &queued);
    CHECK(Wk51IoCsqRemoveNextIrp(&queue.csq, NULL) == &survivor);
    CHECK(queue.count == 1 && queue.completes == 1);
    queued.CancelIrql = 1;
    cancelLockHeld = 1;
    if (routine)
        routine(NULL, &queued);
    CHECK(cancelReleases == 1 && !cancelLockHeld);
    CHECK(queue.completes == 2 && queue.completedIrp == &queued && !liveContext.Irp);
    CHECK(Wk51IoCsqRemoveIrp(&queue.csq, &liveContext) == NULL);

    Wk51IoCsqInsertIrp(&queue.csq, &contextless, NULL);
    contextless.Cancel = 1;
    contextless.CancelIrql = 1;
    routine = WK_XCHG_PTR(&contextless.CancelRoutine, NULL);
    CHECK(routine != NULL);
    cancelLockHeld = 1;
    if (routine)
        routine(NULL, &contextless);
    CHECK(cancelReleases == 2 && !cancelLockHeld);
    CHECK(queue.completes == 3 && queue.completedIrp == &contextless);
    CHECK(queue.removes == 4 && Wk51IoCsqRemoveNextIrp(&queue.csq, NULL) == NULL);
}

static void traceCases(void)
{
    ULONG output = 17, needed = 23;
#ifdef WK51_KERN_9X
    NTSTATUS queryStatus = STATUS_NOT_SUPPORTED, messageStatus = (NTSTATUS)0xc0000008L;
    ULONG expectedLength = needed;
#else
    NTSTATUS queryStatus = (NTSTATUS)0xc0000225L, messageStatus = STATUS_SUCCESS;
    ULONG expectedLength = 0;
#endif
    CHECK(Wk51WmiQueryTraceInformation(1, &output, sizeof(output), &needed, &output) == queryStatus);
    CHECK(output == 17 && needed == expectedLength);
    CHECK(Wk51WmiQueryTraceInformation((ULONG)0xffffffffU, NULL, 0, NULL, NULL) == queryStatus);
    CHECK(Wk51WmiTraceMessage(0xfedcba9876543210ULL, 1, &output, 12, &needed, sizeof(needed), NULL)
          == messageStatus);
    CHECK(Wk51WmiTraceMessage(0, 0, NULL, 0) == messageStatus);
}

#ifdef WK51_KERN_9X
static KIRQL irql;
static ULONG bugCode;
static unsigned stops, fileCalls;
static int file, attributes, ioStatus;

KIRQL KfRaiseIrql(KIRQL level)
{
    KIRQL old = irql;
    CHECK(level == DISPATCH_LEVEL);
    irql = level;
    return old;
}
void KfLowerIrql(KIRQL level) { irql = level; }

void KeBugCheckEx(ULONG code, ULONG a, ULONG b, ULONG c, ULONG d)
{
    CHECK(!a && !b && !c && !d);
    bugCode = code;
    ++stops;
}

NTSTATUS ZwCreateFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs,
    PIO_STATUS_BLOCK iosb, PVOID size, ULONG flags, ULONG share, ULONG disposition,
    ULONG options, PVOID ea, ULONG eaLength)
{
    ++fileCalls;
    CHECK(access == 0x30 && iosb == &ioStatus && !size && !flags && share == 3);
    CHECK(disposition == FILE_OPEN && options == 4 && !ea && !eaLength);
    if (!handle || !attrs) return STATUS_INVALID_PARAMETER;
    CHECK(attrs == &attributes);
    *handle = &file;
    return STATUS_SUCCESS;
}

static void legacyCases(void)
{
    HANDLE handle = NULL;
    ULONG value = 99;
    CHECK(Wk51KeRaiseIrqlToDpcLevel() == 0 && irql == DISPATCH_LEVEL);
    CHECK(Wk51KeRaiseIrqlToDpcLevel() == DISPATCH_LEVEL && irql == DISPATCH_LEVEL);
    Wk51KeLowerIrql(DISPATCH_LEVEL);
    CHECK(irql == DISPATCH_LEVEL);
    Wk51KeLowerIrql(0);
    CHECK(!irql);
    Wk51KeBugCheck(0x01234567);
    CHECK(stops == 1 && bugCode == 0x01234567);
    Wk51KeBugCheck(0);
    CHECK(stops == 2 && !bugCode);
    CHECK(Wk51ZwOpenFile(&handle, 0x30, &attributes, &ioStatus, 3, 4) == STATUS_SUCCESS && handle == &file);
    CHECK(Wk51ZwOpenFile(NULL, 0x30, NULL, &ioStatus, 3, 4) == STATUS_INVALID_PARAMETER);
    CHECK(fileCalls == 2);
    CHECK(Wk51RtlCharToInteger(" -0x100000001", 0, &value) == STATUS_SUCCESS && value == 0xffffffffU);
    CHECK(Wk51RtlCharToInteger("101x", 2, &value) == STATUS_SUCCESS && value == 5);
    CHECK(Wk51RtlCharToInteger("0o17", 0, &value) == STATUS_SUCCESS && value == 15);
    CHECK(Wk51RtlCharToInteger("  +0b11", 0, &value) == STATUS_SUCCESS && value == 3);
    CHECK(Wk51RtlCharToInteger("Ff", 16, &value) == STATUS_SUCCESS && value == 255);
    CHECK(Wk51RtlCharToInteger("123", 3, &value) == STATUS_INVALID_PARAMETER && value == 255);
    CHECK(Wk51RtlCharToInteger(NULL, 0, &value) == STATUS_INVALID_PARAMETER && value == 255);
    CHECK(Wk51RtlCharToInteger("10", 10, NULL) == STATUS_INVALID_PARAMETER);
}
#endif

int main(void)
{
    traceCases();
#ifdef WK51_KERN_9X
    legacyCases();
#endif
    freeWithTag();
    slist();
    reuse();
    query();
    csqNullAndEmpty();
    csqInsertEx();
    csqRemove();
    csqCancellation();
    routedForms();
    if (failures) { printf("%d failures\n", failures); return 1; }
    puts("wkn51kern_test: all passed");
    return 0;
}
