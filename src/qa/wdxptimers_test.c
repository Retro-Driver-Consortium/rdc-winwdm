/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define main schedulerFixture
#include "vmm_sched_test.c"
#undef main

static PVOID namedObject;
static UCHAR namedKind;
static int nameFailure, nameInserts, nameRemoves;

NTSTATUS WkNameForObject(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name, UCHAR *kind, PVOID *object)
{
    if (nameFailure) return STATUS_OBJECT_NAME_INVALID;
    *name = *attributes->ObjectName;
    name->Buffer = WkPoolAllocate(name->MaximumLength);
    if (!name->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    memcpy(name->Buffer, attributes->ObjectName->Buffer, name->Length);
    *kind = namedKind;
    *object = namedObject;
    return STATUS_SUCCESS;
}
NTSTATUS WkNameInsert(PCUNICODE_STRING name, UCHAR kind, PVOID object)
{
    CHECK(name->Length > 0 && !namedObject);
    namedKind = kind;
    namedObject = object;
    ++nameInserts;
    return STATUS_SUCCESS;
}
BOOLEAN WkNameRemove(PCUNICODE_STRING name, UCHAR kind)
{
    CHECK(name->Length > 0 && namedObject && namedKind == kind);
    namedObject = NULL;
    namedKind = 0;
    ++nameRemoves;
    return TRUE;
}
NTSTATUS WkObjectSetSecurity(PVOID object, const void *descriptor)
{
    CHECK(WkObjectIs(object, WK_OBJECT_TIMER) && descriptor);
    return STATUS_INVALID_PARAMETER;
}

typedef VOID (*APC)(PVOID, ULONG, LONG);
typedef NTSTATUS (*CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, TIMER_TYPE);
typedef NTSTATUS (*OPEN)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
typedef NTSTATUS (*SET)(HANDLE, PLARGE_INTEGER, APC, PVOID, BOOLEAN, LONG, PBOOLEAN);
typedef NTSTATUS (*CANCEL)(HANDLE, PBOOLEAN);
typedef NTSTATUS (*WAIT)(HANDLE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (*WAIT_MANY)(ULONG, HANDLE[], WAIT_TYPE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (*DUPLICATE)(HANDLE, HANDLE, HANDLE, PHANDLE, ACCESS_MASK, ULONG, ULONG);
typedef NTSTATUS (*QUERY)(HANDLE, ULONG, PVOID, ULONG, PULONG);

typedef struct {
    LARGE_INTEGER Remaining;
    BOOLEAN Signalled;
} TIMER_INFORMATION;

#define TEST_QUERY 1U
#define TEST_MODIFY 2U
#define TEST_WAIT 0x100000U
#define TEST_ACCESS (TEST_QUERY | TEST_MODIFY | TEST_WAIT)
#define TEST_DENIED ((NTSTATUS)0xc0000022L)
#define TEST_UNSUPPORTED ((NTSTATUS)0xc00000bbL)
#define TEST_WRONG_IRQL ((NTSTATUS)0xc0000184L)
#define TEST_BAD_TYPE ((NTSTATUS)0xc00000f2L)
#define TEST_BAD_PERIOD ((NTSTATUS)0xc00000f4L)
#define TEST_WAKE_IGNORED ((NTSTATUS)0x40000025L)

static PVOID timerExport(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkPrivateTimerExports; e->Name; ++e)
        if (!strcmp(e->Name, name)) return e->Address;
    return NULL;
}

static VOID unexpectedApc(PVOID context, ULONG low, LONG high)
{
    (void)context; (void)low; (void)high;
    CHECK(FALSE);
}

static NTSTATUS timerWaitResult[2];
static VOID waiting(PVOID argument)
{
    HANDLE *handle = argument;
    WAIT one = CALL(WAIT, "ZwWaitForSingleObject");
    timerWaitResult[handle[1] != NULL] = one(handle[0], FALSE, NULL);
}

typedef struct {
    HANDLE Timer;
    PVOID Thread;
    ULONG Calls;
    NTSTATUS Result;
    int Exit, Cancel;
} APC_TEST;

static VOID timerCompletion(PVOID context, ULONG low, LONG high)
{
    APC_TEST *test = context;
    CHECK(WkSchedCurrentThread() == test->Thread && WkIrql == PASSIVE_LEVEL);
    CHECK((((ULONGLONG)(ULONG)high << 32) | low) ==
          WkPlatBootSystemTime() + WkSchedInterruptTime());
    ++test->Calls;
}

static VOID apcIssuer(PVOID context)
{
    APC_TEST *test = context;
    SET set = (SET)timerExport("ZwSetTimer");
    WAIT wait = CALL(WAIT, "ZwWaitForSingleObject");
    LARGE_INTEGER due, zero;
    HANDLE other;
    CREATE create = (CREATE)timerExport("ZwCreateTimer");

    test->Thread = WkSchedCurrentThread();
    due.QuadPart = -100000;
    zero.QuadPart = 0;
    CHECK(set(test->Timer, &due, timerCompletion, test, FALSE, 0, NULL) == STATUS_SUCCESS);
    if (test->Exit) return;
    CHECK(create(&other, TEST_ACCESS, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(wait(other, FALSE, &zero) == STATUS_TIMEOUT && !test->Calls);
    if (test->Cancel) CHECK(((CANCEL)timerExport("ZwCancelTimer"))(test->Timer, NULL) == STATUS_SUCCESS);
    test->Result = wait(other, FALSE, &due);
    CHECK(WkVxdClosePrivateTimer(other) == STATUS_SUCCESS);
}

typedef struct {
    HANDLE First, Second, Idle;
    PVOID Thread;
    ULONG Order;
} APC_ORDER;

static VOID recordFirstApc(PVOID context, ULONG low, LONG high)
{
    APC_ORDER *order = context;
    (void)low; (void)high;
    CHECK(WkSchedCurrentThread() == order->Thread && order->Order == 0);
    order->Order = 1;
}

static VOID recordSecondApc(PVOID context, ULONG low, LONG high)
{
    APC_ORDER *order = context;
    (void)low; (void)high;
    CHECK(WkSchedCurrentThread() == order->Thread && order->Order == 1);
    order->Order = 12;
}

static VOID orderedIssuer(PVOID context)
{
    APC_ORDER *order = context;
    LARGE_INTEGER times[3];
    SET set = (SET)timerExport("ZwSetTimer");
    WAIT wait = CALL(WAIT, "ZwWaitForSingleObject");
    typedef NTSTATUS (*DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
    DELAY delay = CALL(DELAY, "KeDelayExecutionThread");

    order->Thread = WkSchedCurrentThread();
    times[0].QuadPart = -100000;
    times[1].QuadPart = -200000;
    times[2].QuadPart = -300000;
    CHECK(set(order->Second, &times[1], recordSecondApc, order, FALSE, 0, NULL) == STATUS_SUCCESS);
    CHECK(set(order->First, &times[0], recordFirstApc, order, FALSE, 0, NULL) == STATUS_SUCCESS);
    CALL(void (*)(void), "KeEnterCriticalRegion")();
    CHECK(wait(order->Idle, FALSE, &times[2]) == STATUS_TIMEOUT && !order->Order);
    /* Inside a floating-point pair neither the end of the region nor a wait
     * that is over at once runs them; the pair closed, the next end does. */
    times[2].QuadPart = 0;
    WkFpuDepth = 1;
    CALL(void (*)(void), "KeLeaveCriticalRegion")();
    CHECK(wait(order->Idle, FALSE, &times[2]) == STATUS_TIMEOUT && !order->Order);
    WkFpuDepth = 0;
    CALL(void (*)(void), "KeEnterCriticalRegion")();
    CALL(void (*)(void), "KeLeaveCriticalRegion")();
    CHECK(order->Order == 12);
    CHECK(delay(KernelMode, FALSE, &times[0]) == STATUS_SUCCESS && order->Order == 12);
}

static VOID delayWithoutInterval(PVOID context)
{
    NTSTATUS *status = context;
    *status = CALL(DELAY, "KeDelayExecutionThread")(KernelMode, FALSE, NULL);
}

int main(void)
{
    CREATE create = (CREATE)timerExport("ZwCreateTimer");
    OPEN open = (OPEN)timerExport("ZwOpenTimer");
    SET set = (SET)timerExport("ZwSetTimer");
    CANCEL cancel = (CANCEL)timerExport("ZwCancelTimer");
    QUERY query = (QUERY)timerExport("ZwQueryTimer");
    WAIT_MANY many = (WAIT_MANY)timerExport("ZwWaitForMultipleObjects");
    WAIT one = CALL(WAIT, "ZwWaitForSingleObject");
    DUPLICATE duplicate = (DUPLICATE)timerExport("ZwDuplicateObject");
    HANDLE process = (HANDLE)(ULONG_PTR)-1, copy;
    PVOID reference;
    APC_TEST apc = {0};
    APC_ORDER order = {0};
    HANDLE a, b, noModify, stale, guard = (HANDLE)4, pair[2], args[2][2], allSlots[64];
    WCHAR nameBuffer[3] = {'\\', 'A', 0};
    UNICODE_STRING name = {2 * sizeof(WCHAR), sizeof(nameBuffer), nameBuffer};
    OBJECT_ATTRIBUTES attributes = {0};
    TIMER_INFORMATION info;
    LARGE_INTEGER now, due, zero;
    ULONG i, bytes;
    BOOLEAN previous;
    long baseline, objectBaseline;

    CHECK(WkSchedInitialize());
    WkSchedPass();
    baseline = blocksOut;
    objectBaseline = objectsOut;
    zero.QuadPart = 0;
    due.QuadPart = -100000;
    {
        /* Anonymous sections are not dispatcher objects. */
        PVOID section = WkObjectCreate(sizeof(DISPATCHER_HEADER), WK_OBJECT_SECTION, NULL);
        HANDLE sectionHandle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)section);
        CHECK(many(1, &sectionHandle, WaitAny, FALSE, &zero) == STATUS_OBJECT_TYPE_MISMATCH);
        closeHandle(sectionHandle);
    }
    CHECK(create(NULL, TEST_ACCESS, NULL, NotificationTimer) == STATUS_INVALID_PARAMETER);
    CHECK(create(&guard, TEST_ACCESS, NULL, (TIMER_TYPE)7) == TEST_BAD_TYPE && guard == (HANDLE)4);
    CHECK(create(&guard, 0x100, NULL, NotificationTimer) == TEST_DENIED && guard == (HANDLE)4);
    CHECK(create(&guard, TEST_ACCESS, &attributes, NotificationTimer) == TEST_UNSUPPORTED);
    attributes.Length = sizeof(attributes);
    attributes.ObjectName = &name;
    nameFailure = 1;
    CHECK(create(&guard, TEST_ACCESS, &attributes, NotificationTimer) == STATUS_OBJECT_NAME_INVALID);
    nameFailure = 0;
    CHECK(open(&guard, TEST_ACCESS, &attributes) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(open(&guard, TEST_ACCESS, NULL) == STATUS_INVALID_PARAMETER);
    attributes.SecurityDescriptor = &name;
    CHECK(create(&a, TEST_ACCESS, &attributes, NotificationTimer) == STATUS_SUCCESS);
    attributes.SecurityDescriptor = NULL;
    CHECK(create(&guard, TEST_ACCESS, &attributes, NotificationTimer) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(open(&copy, TEST_ACCESS, &attributes) == STATUS_SUCCESS && a != copy);
    attributes.Attributes = OBJ_OPENIF;
    CHECK(create(&b, TEST_QUERY, &attributes, SynchronizationTimer) == STATUS_OBJECT_NAME_EXISTS);
    CHECK(set(a, &zero, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    CHECK(one(copy, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(WkVxdClosePrivateTimer(a) == STATUS_SUCCESS);
    CHECK(WkVxdClosePrivateTimer(copy) == STATUS_SUCCESS && namedObject);
    CHECK(WkVxdClosePrivateTimer(b) == STATUS_SUCCESS && !namedObject);
    CHECK(nameInserts == 1 && nameRemoves == 1);
    CHECK(open(&guard, TEST_ACCESS, &attributes) == STATUS_OBJECT_NAME_NOT_FOUND);
    attributes.ObjectName = NULL;
    attributes.Attributes = 0x200;
    objectFail = 1;
    CHECK(create(&guard, TEST_ACCESS, NULL, NotificationTimer) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(guard == (HANDLE)4 && blocksOut == baseline);

    CHECK(create(&a, TEST_ACCESS, &attributes, NotificationTimer) == STATUS_SUCCESS);
    CHECK(create(&b, TEST_ACCESS, NULL, SynchronizationTimer) == STATUS_SUCCESS);
    CHECK(create(&noModify, 0x80000000U, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(WkVxdIsPrivateTimerHandle(a) && !WkVxdIsPrivateTimerHandle(guard));
    CHECK(open && duplicate && (WAIT)timerExport("NtWaitForSingleObject") == one);
    CHECK(duplicate(NULL, a, process, &copy, 0, 0, 2) == TEST_UNSUPPORTED);
    CHECK(duplicate(process, a, process, NULL, 0, 0, 2) == STATUS_INVALID_PARAMETER);
    CHECK(duplicate(process, guard, process, &copy, 0, 0, 2) == STATUS_INVALID_HANDLE);
    CHECK(duplicate(process, a, process, &copy, 4, 0, 0) == TEST_DENIED);
    CHECK(duplicate(process, a, process, &copy, 0x80000000UL, 0, 0) == STATUS_SUCCESS);
    CHECK(one(copy, FALSE, &zero) == STATUS_TIMEOUT);
    {
        HANDLE expanded;
        ULONG info[2];
        CHECK(duplicate(process, copy, process, &expanded, 0x40000000UL, 0, 0) == STATUS_SUCCESS);
        CHECK(WkVxdReferencePrivateTimer(expanded, TEST_MODIFY, NULL, UserMode, &reference, info) == STATUS_SUCCESS);
        CHECK(info[1] == (0x00020000UL | TEST_MODIFY));
        WkObjectDereference(reference);
        CHECK(WkVxdClosePrivateTimer(expanded) == STATUS_SUCCESS);
    }
    CHECK(WkVxdReferencePrivateTimer(copy, TEST_MODIFY, NULL, UserMode, &reference, NULL) == TEST_DENIED);
    CHECK(WkVxdReferencePrivateTimer(copy, TEST_QUERY, NULL, UserMode, &reference, NULL) == STATUS_SUCCESS);
    WkObjectDereference(reference);
    CHECK(WkVxdReferencePrivateTimer(copy, TEST_QUERY, (POBJECT_TYPE)1, KernelMode, &reference, NULL) ==
          STATUS_OBJECT_TYPE_MISMATCH);
    CHECK(WkVxdReferencePrivateTimer(copy, TEST_QUERY, NULL, KernelMode, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(WkVxdReferencePrivateTimer(copy, TEST_MODIFY, NULL, KernelMode, &reference, NULL) == STATUS_SUCCESS);
    CHECK(WkObjectIs(reference, WK_OBJECT_TIMER));
    CHECK(WkVxdClosePrivateTimer(copy) == STATUS_SUCCESS);
    CHECK(WkVxdReferencePrivateTimer(copy, TEST_QUERY, NULL, KernelMode, &reference, NULL) == STATUS_INVALID_HANDLE);
    WkObjectDereference(reference);
    CHECK(one(noModify, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(one(a, TRUE, &zero) == STATUS_TIMEOUT);
    previous = 9;
    CHECK(set(noModify, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_SUCCESS && !previous);
    CHECK(cancel(noModify, &previous) == STATUS_SUCCESS && !previous);
    previous = 9;
    CHECK(set(guard, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_INVALID_HANDLE);
    CHECK(cancel(guard, &previous) == STATUS_INVALID_HANDLE && previous == 9);
    CHECK(set(a, NULL, NULL, NULL, FALSE, 0, &previous) == STATUS_INVALID_PARAMETER);
    CHECK(set(a, &due, NULL, NULL, FALSE, -1, &previous) == TEST_BAD_PERIOD && previous == 9);
    CHECK(set(a, &due, unexpectedApc, NULL, FALSE, 0, &previous) == TEST_UNSUPPORTED && previous == 9);
    WkIrql = DISPATCH_LEVEL;
    CHECK(set(a, &due, NULL, NULL, FALSE, 0, NULL) == TEST_WRONG_IRQL);
    CHECK(cancel(a, NULL) == TEST_WRONG_IRQL && WkVxdClosePrivateTimer(a) == TEST_WRONG_IRQL);
    CHECK(one(a, FALSE, &zero) == TEST_WRONG_IRQL);
    WkIrql = PASSIVE_LEVEL;

    CHECK(query(a, 1, &info, sizeof(info), NULL) == (NTSTATUS)0xc0000003L);
    CHECK(query(a, 0, &info, sizeof(info) - 1, NULL) == (NTSTATUS)0xc0000004L);
    CHECK(query(a, 0, &info, sizeof(info) + 1, NULL) == (NTSTATUS)0xc0000004L);
    CHECK(query(a, 0, NULL, sizeof(info), NULL) == STATUS_INVALID_PARAMETER);
    CHECK(set(a, &due, NULL, NULL, TRUE, 0, &previous) == TEST_WAKE_IGNORED && !previous);
    CHECK(query(a, 0, &info, sizeof(info), &bytes) == STATUS_SUCCESS &&
          info.Remaining.QuadPart == 100000 && !info.Signalled && bytes == sizeof(info));
    CHECK(one(a, FALSE, &zero) == STATUS_TIMEOUT);
    clockMs += 10;
    WkSchedPass();
    CHECK(cancel(a, &previous) == STATUS_SUCCESS && previous);
    CHECK(one(a, FALSE, &zero) == STATUS_SUCCESS && one(a, FALSE, &zero) == STATUS_SUCCESS);

    now.QuadPart = WkPlatBootSystemTime() + WkSchedInterruptTime() + 100000;
    CHECK(set(b, &now, NULL, NULL, FALSE, 10, &previous) == STATUS_SUCCESS && !previous);
    clockMs += 10;
    WkSchedPass();
    pair[0] = b; pair[1] = a;
    CHECK(many(2, pair, WaitAll, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(one(b, FALSE, &zero) == STATUS_TIMEOUT);
    clockMs += 10;
    WkSchedPass();
    CHECK(one(b, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(set(b, &due, NULL, NULL, FALSE, 10, NULL) == STATUS_SUCCESS);
    CHECK(cancel(b, &previous) == STATUS_SUCCESS && !previous);
    CHECK(query(b, 0, &info, sizeof(info), NULL) == STATUS_SUCCESS &&
          info.Remaining.QuadPart == 100000 && !info.Signalled);
    clockMs += 20;
    WkSchedPass();
    CHECK(query(b, 0, &info, sizeof(info), NULL) == STATUS_SUCCESS &&
          info.Remaining.QuadPart == -100000 && !info.Signalled);
    CHECK(one(b, FALSE, &zero) == STATUS_TIMEOUT);

    now.QuadPart = WkPlatBootSystemTime() + WkSchedInterruptTime() - 1;
    CHECK(set(b, &now, NULL, NULL, FALSE, 5, NULL) == STATUS_SUCCESS);
    CHECK(one(b, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(one(b, FALSE, &zero) == STATUS_TIMEOUT);
    clockMs += 5;
    WkSchedPass();
    CHECK(one(b, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(cancel(b, NULL) == STATUS_SUCCESS);

    CHECK(many(0, pair, WaitAny, FALSE, &zero) == STATUS_INVALID_PARAMETER);
    CHECK(many(2, pair, (WAIT_TYPE)4, FALSE, &zero) == STATUS_INVALID_PARAMETER);
    pair[1] = b;
    CHECK(many(2, pair, WaitAll, FALSE, &zero) == (NTSTATUS)0xc0000030L);
    CHECK(many(2, pair, WaitAny, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(set(b, &now, NULL, NULL, FALSE, 0, NULL) == STATUS_SUCCESS);
    CHECK(many(2, pair, WaitAny, FALSE, &zero) == STATUS_WAIT_0);
    pair[1] = noModify;
    CHECK(many(2, pair, WaitAny, FALSE, &zero) == STATUS_TIMEOUT);
    pair[1] = guard;
    CHECK(many(2, pair, WaitAny, FALSE, &zero) == STATUS_INVALID_HANDLE);

    CHECK(set(a, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_SUCCESS && previous);
    args[0][0] = args[1][0] = a;
    args[0][1] = NULL; args[1][1] = (HANDLE)1;
    timerWaitResult[0] = timerWaitResult[1] = STATUS_PENDING;
    CHECK(WkSchedCreateThread(waiting, args[0], NULL) == STATUS_SUCCESS);
    CHECK(WkSchedCreateThread(waiting, args[1], NULL) == STATUS_SUCCESS);
    WkSchedPass();
    CHECK(timerWaitResult[0] == STATUS_PENDING && timerWaitResult[1] == STATUS_PENDING);
    stale = a;
    CHECK(WkVxdClosePrivateTimer(a) == STATUS_SUCCESS);
    CHECK(create(&a, 0x02000000U, NULL, NotificationTimer) == STATUS_SUCCESS && a != stale);
    CHECK(WkVxdClosePrivateTimer(stale) == STATUS_INVALID_HANDLE);
    CHECK(cancel(stale, NULL) == STATUS_INVALID_HANDLE);
    clockMs += 10;
    WkSchedPass();
    CHECK(timerWaitResult[0] == STATUS_SUCCESS && timerWaitResult[1] == STATUS_SUCCESS);
    CHECK(one(a, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(WkVxdClosePrivateTimer(a) == STATUS_SUCCESS &&
          WkVxdClosePrivateTimer(b) == STATUS_SUCCESS &&
          WkVxdClosePrivateTimer(noModify) == STATUS_SUCCESS);
    for (i = 0; i < 64; ++i)
        CHECK(create(&allSlots[i], TEST_ACCESS, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(create(&guard, TEST_ACCESS, NULL, NotificationTimer) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(guard == (HANDLE)4);
    for (i = 0; i < 64; ++i) CHECK(WkVxdClosePrivateTimer(allSlots[i]) == STATUS_SUCCESS);
    CHECK(create(&apc.Timer, TEST_ACCESS, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(WkSchedCreateThread(apcIssuer, &apc, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    CHECK(!apc.Calls);
    clockMs += 10;
    WkSchedPass();
    CHECK(apc.Calls == 1 && apc.Result == STATUS_TIMEOUT);
    apc.Calls = 0;
    apc.Cancel = 1;
    CHECK(WkSchedCreateThread(apcIssuer, &apc, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    clockMs += 10;
    WkSchedPass();
    CHECK(!apc.Calls && apc.Result == STATUS_TIMEOUT);
    apc.Cancel = 0;
    apc.Exit = 1;
    CHECK(WkSchedCreateThread(apcIssuer, &apc, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    clockMs += 10;
    WkSchedPass();
    CHECK(!apc.Calls && one(apc.Timer, FALSE, &zero) == STATUS_TIMEOUT);
    CHECK(WkVxdClosePrivateTimer(apc.Timer) == STATUS_SUCCESS);

    {
        NTSTATUS delayStatus = STATUS_PENDING;
        CHECK(WkSchedCreateThread(delayWithoutInterval, &delayStatus, NULL) == STATUS_SUCCESS);
        WkSchedPass();
        CHECK(delayStatus == STATUS_INVALID_PARAMETER);
    }

    /* Reverse handle order so slot order cannot pass the APC FIFO check. */
    CHECK(create(&order.Second, TEST_ACCESS, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(create(&order.First, TEST_ACCESS, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(create(&order.Idle, TEST_ACCESS, NULL, NotificationTimer) == STATUS_SUCCESS);
    CHECK(WkSchedCreateThread(orderedIssuer, &order, NULL) == STATUS_SUCCESS);
    WkSchedPass();
    CHECK(!order.Order);
    clockMs += 30;
    WkSchedPass();
    CHECK(order.Order == 12);
    clockMs += 10;
    WkSchedPass();
    CHECK(duplicate(process, order.Second, NULL, NULL, 0, 0, 1) == STATUS_SUCCESS);
    CHECK(cancel(order.Second, NULL) == STATUS_INVALID_HANDLE);
    CHECK(WkVxdClosePrivateTimer(order.First) == STATUS_SUCCESS);
    CHECK(WkVxdClosePrivateTimer(order.Idle) == STATUS_SUCCESS);
    CHECK(blocksOut == baseline && objectsOut == objectBaseline && !masked);
    printf("wdxptimers_test: %d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
