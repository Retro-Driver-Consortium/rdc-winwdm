/* Host test of the small WDM 6.00 names of record 0218.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "h600more_host.h"
#include "../host/h600more.h"
#include "../host/h600pure.h"

#define CHECK(test) do { \
    ++checks; \
    if (!(test)) { printf("FAIL %s\n", #test); exit(1); } \
} while (0)

static unsigned checks;

/* ------------------------------------------------------------- stand-ins */

/* Another processor's step, taken just before the next compare-exchange. */
static void (*between)(void);
static void step(void)
{
    void (*run)(void) = between;
    between = NULL;
    if (run) run();
}

LONG WhInterlockedCompareExchange(volatile LONG *value, LONG exchange, LONG compare)
{
    LONG old;
    step();
    old = *value;
    if (old == compare) *value = exchange;
    return old;
}
LONG WhInterlockedFetchAdd(volatile LONG *value, LONG add)
{
    LONG old = *value;
    *value += add;
    return old;
}

static KIRQL irql;
KIRQL KeGetCurrentIrql(void) { return irql; }
KIRQL FASTCALL KfRaiseIrql(KIRQL to)
{
    KIRQL old = irql;
    CHECK(to >= irql);
    irql = to;
    return old;
}
VOID FASTCALL KfLowerIrql(KIRQL to)
{
    CHECK(to <= irql);
    irql = to;
}

/* The run-down's own lock is the one event made signalled. The others are
 * the waiting threads', the newest last. */
static PVOID lockEvent, events[4];
static unsigned eventCount, signals, waits, locks;
static BOOLEAN lockTaken, told[4];
VOID KeInitializeEvent(PRKEVENT made, EVENT_TYPE type, BOOLEAN state)
{
    CHECK(type == SynchronizationEvent);
    if (state) { lockEvent = made; return; }
    CHECK(eventCount < 4);
    events[eventCount] = made;
    told[eventCount++] = FALSE;
    signals = 0;
}
static unsigned number(PVOID event)
{
    unsigned i;
    for (i = 0; i < eventCount; ++i) if (events[i] == event) return i;
    CHECK(!"an event that was made");
    return 0;
}
LONG KeSetEvent(PRKEVENT set, KPRIORITY increment, BOOLEAN wait)
{
    CHECK(!increment && !wait);
    if (set == lockEvent) {
        CHECK(lockTaken && irql == APC_LEVEL);
        lockTaken = FALSE;
        return 0;
    }
    told[number(set)] = TRUE;
    ++signals;
    return 0;
}
static void (*whileWaiting)(void);
NTSTATUS WhWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    unsigned i;
    CHECK(reason == Executive && mode == KernelMode && !alertable && !timeout);
    if (object == lockEvent) {
        CHECK(!lockTaken && irql == APC_LEVEL);
        lockTaken = TRUE;
        ++locks;
        return STATUS_SUCCESS;
    }
    CHECK(!lockTaken);
    i = number(object);
    ++waits;
    if (whileWaiting) whileWaiting();
    CHECK(told[i]);
    return STATUS_SUCCESS;
}

static jmp_buf raised;
static NTSTATUS raisedStatus;
VOID NTAPI ExRaiseStatus(NTSTATUS status)
{
    raisedStatus = status;
    longjmp(raised, 1);
}

/* ---------------------------------------------------- rundown protection */

static LONG cell;

static void startWait(void)
{
    if (eventCount == 4) eventCount = 0;
    Wh600RundownWait(&cell);
    CHECK(!irql && !lockTaken);
}

static void takeOne(void) { CHECK(Wh600RundownAcquire(&cell)); }
static void dropOne(void) { Wh600RundownRelease(&cell); }
static void beginEnd(void) { Wh600RundownCompleted(&cell); }

/* The holders leave while the owner waits, and nobody new gets in. */
static void leaveThree(void)
{
    CHECK(!Wh600RundownAcquire(&cell) && !Wh600RundownAcquireEx(&cell, 5));
    Wh600RundownReleaseEx(&cell, 2);
    CHECK(!signals);
    Wh600RundownRelease(&cell);
    CHECK(signals == 1);
}
static void leaveOne(void) { Wh600RundownRelease(&cell); CHECK(signals == 1); }

static struct { LONG Holds; KEVENT Done; PVOID Others; } first;
static void waiterComes(void)
{
    /* The owner began to wait between the holder's read and its exchange:
     * the cell now names the owner's block. */
    first.Holds = 2;
    first.Others = NULL;
    eventCount = 0;
    KeInitializeEvent(&first.Done, SynchronizationEvent, FALSE);
    cell = (LONG)(ULONG_PTR)&first | 1;
}

/* A second thread waits while the first does: it is on the first's list, and
 * the cell is gone by the time it is told. */
static void secondWaits(void)
{
    static struct { LONG Holds; KEVENT Done; PVOID Others; } *second;
    CHECK(waits == 1 && first.Others && !irql);
    second = first.Others;
    CHECK((PVOID)&second->Done == events[1] && !second->Others);
    cell = 0x5a5a5a5b;
    KeSetEvent(&second->Done, 0, FALSE);
}
/* The holder leaves, and another thread joined the wait before that. */
static struct { LONG Holds; KEVENT Done; PVOID Others; } second, third;
static void othersJoin(void)
{
    struct { LONG Holds; KEVENT Done; PVOID Others; } *mine = (PVOID)(ULONG_PTR)(cell & ~1);
    KeInitializeEvent(&second.Done, SynchronizationEvent, FALSE);
    KeInitializeEvent(&third.Done, SynchronizationEvent, FALSE);
    second.Others = NULL;
    third.Others = &second;
    mine->Others = &third;
    Wh600RundownRelease(&cell);
    CHECK(told[0] && !told[1] && !told[2]);
}
static unsigned poolCalls;
static ULONG poolType, poolTag;
static BOOLEAN poolEmpty;
static LONG poolCell;
static PVOID NTAPI pool(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    ++poolCalls;
    poolType = type;
    poolTag = tag;
    CHECK(bytes == 4);
    poolCell = -1;
    return poolEmpty ? NULL : &poolCell;
}

static void rundown(void)
{
    static const ULONG types[] = { 0, 1, 2, 4, 5, 6 };
    unsigned i;

    Wh600MoreInit();
    cell = -1;
    Wh600RundownInitialize(&cell);
    CHECK(!cell);

    /* No holder: run down at once, and nobody gets in after that. */
    startWait();
    CHECK(!waits && cell == 1 && !Wh600RundownAcquire(&cell));
    startWait();
    CHECK(!waits);
    Wh600RundownCompleted(&cell);
    startWait();
    CHECK(!waits && !Wh600RundownAcquireEx(&cell, 1));

    /* A new object in the same cell. */
    Wh600RundownInitialize(&cell);
    CHECK(Wh600RundownAcquire(&cell) && Wh600RundownAcquireEx(&cell, 4));
    Wh600RundownReleaseEx(&cell, 3);
    CHECK(cell == 4);
    CHECK(Wh600RundownAcquire(&cell));

    /* The owner waits for the three that are left and no longer. */
    whileWaiting = leaveThree;
    startWait();
    CHECK(waits == 1);
    CHECK(cell == 1);
    startWait();
    CHECK(waits == 1);

    /* Another processor changes the count between the read and the exchange. */
    Wh600RundownInitialize(&cell);
    between = takeOne;
    CHECK(Wh600RundownAcquire(&cell));
    CHECK(cell == 4);
    between = dropOne;
    Wh600RundownRelease(&cell);
    CHECK(!cell);
    between = beginEnd;
    CHECK(!Wh600RundownAcquire(&cell));
    CHECK(cell == 1);

    /* The last holder leaves just before the owner would wait. */
    Wh600RundownInitialize(&cell);
    CHECK(Wh600RundownAcquire(&cell));
    waits = 0;
    between = dropOne;
    whileWaiting = NULL;
    startWait();
    CHECK(!waits && cell == 1);

    /* A holder comes just before the owner's exchange, so the owner waits. */
    Wh600RundownInitialize(&cell);
    between = takeOne;
    whileWaiting = leaveOne;
    startWait();
    CHECK(waits == 1 && cell == 1);

    /* The owner begins to wait just before a holder's exchange: the holder
     * counts itself out of the owner's block, not of the cell. */
    Wh600RundownInitialize(&cell);
    CHECK(Wh600RundownAcquireEx(&cell, 2));
    between = waiterComes;
    Wh600RundownRelease(&cell);
    CHECK(!signals && (cell & 1));
    Wh600RundownRelease(&cell);
    CHECK(signals == 1);

    /* A second thread that waits joins the first and reads the cell no more. */
    waiterComes();
    waits = locks = 0;
    whileWaiting = secondWaits;
    startWait();
    CHECK(waits == 1 && locks == 1 && cell == 0x5a5a5a5b);
    /* The first tells every thread that joined, after its last touch of the cell. */
    Wh600RundownInitialize(&cell);
    eventCount = 0;
    CHECK(Wh600RundownAcquire(&cell));
    whileWaiting = othersJoin;
    startWait();
    CHECK(cell == 1 && told[1] && told[2]);

    for (i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        CHECK(Wh600RundownAllocate(pool, types[i] | 0x100, 'abcd') == &poolCell);
        CHECK(!poolCell && poolType == types[i] && poolTag == 'abcd');
    }
    poolCalls = 0;
    CHECK(!Wh600RundownAllocate(pool, 3, 0) && !Wh600RundownAllocate(pool, 7, 0));
    CHECK(!poolCalls);
    poolEmpty = TRUE;
    CHECK(!Wh600RundownAllocate(pool, 0, 0));
    if (!setjmp(raised)) {
        Wh600RundownAllocate(pool, 16, 0);
        CHECK(!"returned after a raise");
    }
    CHECK(raisedStatus == STATUS_INSUFFICIENT_RESOURCES && !poolType);
}

/* -------------------------------------------------------------- forwards */

static PKSPIN_LOCK held;
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = irql;
    CHECK(!held && irql <= DISPATCH_LEVEL);
    held = lock;
    irql = DISPATCH_LEVEL;
    return old;
}
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    CHECK(held == lock);
    held = NULL;
    irql = old;
}

static char asked[64];
static BOOLEAN noBase;
static const char *called;
static PVOID got[4];
static ULONG gotAccess;
static KPROCESSOR_MODE gotMode;

static NTSTATUS NTAPI byHandle(HANDLE handle, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode,
    PVOID *object, PVOID information)
{
    called = "ObReferenceObjectByHandle";
    got[0] = handle; got[1] = type; got[2] = object; got[3] = information;
    gotAccess = access; gotMode = mode;
    return 0x1234;
}
static NTSTATUS NTAPI byPointer(PVOID object, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode)
{
    called = "ObReferenceObjectByPointer";
    got[0] = object; got[1] = type;
    gotAccess = access; gotMode = mode;
    return 0x2345;
}
static LONG_PTR FASTCALL reference(PVOID object) { called = "ObfReferenceObject"; got[0] = object; return 11; }
static LONG_PTR FASTCALL dereference(PVOID object) { called = "ObfDereferenceObject"; got[0] = object; return 12; }
static VOID FASTCALL takeMutex(PVOID mutex) { called = "ExAcquireFastMutexUnsafe"; got[0] = mutex; }
static VOID FASTCALL dropMutex(PVOID mutex) { called = "ExReleaseFastMutexUnsafe"; got[0] = mutex; }
static VOID FASTCALL takeQueued(PKSPIN_LOCK lock, PVOID handle)
{
    called = "KeAcquireInStackQueuedSpinLock"; got[0] = lock; got[1] = handle;
}
static VOID FASTCALL dropQueued(PVOID handle) { called = "KeReleaseInStackQueuedSpinLock"; got[0] = handle; }

static BOOLEAN NTAPI setTimer(PVOID timer, LARGE_INTEGER due, LONG period, PVOID dpc);
static void flushList(void);
static NTSTATUS NTAPI saveFloat(PVOID save) { called = "KeSaveFloatingPointState"; got[0] = save; return 0x3456; }
static NTSTATUS NTAPI restoreFloat(PVOID save) { called = "KeRestoreFloatingPointState"; got[0] = save; return 0; }
static const struct { const char *Name; PVOID Address; } bases[] = {
    { "ObReferenceObjectByHandle", (PVOID)byHandle }, { "ObReferenceObjectByPointer", (PVOID)byPointer },
    { "ObfReferenceObject", (PVOID)reference }, { "ObfDereferenceObject", (PVOID)dereference },
    { "ExAcquireFastMutexUnsafe", (PVOID)takeMutex }, { "ExReleaseFastMutexUnsafe", (PVOID)dropMutex },
    { "KeAcquireInStackQueuedSpinLock", (PVOID)takeQueued }, { "KeReleaseInStackQueuedSpinLock", (PVOID)dropQueued },
    { "KeSetTimerEx", (PVOID)setTimer }, { "ExInterlockedFlushSList", (PVOID)flushList },
    { "KeSaveFloatingPointState", (PVOID)saveFloat }, { "KeRestoreFloatingPointState", (PVOID)restoreFloat },
};
static PVOID find(const char *name)
{
    unsigned i;
    strcpy(asked, name);
    if (noBase) return NULL;
    for (i = 0; i < sizeof(bases) / sizeof(bases[0]); ++i)
        if (!strcmp(bases[i].Name, name)) return bases[i].Address;
    return NULL;
}

/* A name is supplied only when its routine is there, and calls that one. */
#define FORWARD(name, base, call) FORWARD_AS(WH600_FORWARD, name, base, call)
#define FORWARD_AS(requirement, name, base, call) do { \
    CHECK(Wh600ExportRequirement(name) == requirement); \
    noBase = TRUE; \
    CHECK(!Wh600ForwardReady(name, find) && !strcmp(asked, base)); \
    noBase = FALSE; \
    CHECK(Wh600ForwardReady(name, find)); \
    called = NULL; \
    memset(got, 0, sizeof(got)); \
    call; \
    CHECK(called && !strcmp(called, base)); \
    noBase = TRUE; \
    CHECK(!Wh600ForwardReady(name, find)); \
    noBase = FALSE; \
    called = NULL; \
    call; \
    CHECK(called && !strcmp(called, base)); \
} while (0)

static LARGE_INTEGER gotDue;
static LONG gotPeriod;
static BOOLEAN NTAPI setTimer(PVOID timer, LARGE_INTEGER due, LONG period, PVOID dpc)
{
    called = "KeSetTimerEx"; got[0] = timer; got[1] = dpc;
    gotDue = due; gotPeriod = period;
    return 7;
}
static void flushList(void) { }

static void forwards(void)
{
    int a, b, c, d;
    KSPIN_LOCK lock = 0;
    PVOID object;

    CHECK(!Wh600ForwardReady("ObReferenceObjectByHandle", find) && !Wh600ForwardReady("", find));
    CHECK(!Wh600ForwardReady("ObfReferenceObjectWithTagX", find));
    FORWARD("ObReferenceObjectByHandleWithTag", "ObReferenceObjectByHandle",
        CHECK(Wh600ReferenceByHandleTag(&a, 0x77, &b, 1, 'abcd', &object, &c) == 0x1234));
    CHECK(got[0] == &a && gotAccess == 0x77 && got[1] == &b && gotMode == 1 && got[2] == &object && got[3] == &c);
    FORWARD("ObReferenceObjectByPointerWithTag", "ObReferenceObjectByPointer",
        CHECK(Wh600ReferenceByPointerTag(&d, 0x88, &c, 0, 'abcd') == 0x2345));
    CHECK(got[0] == &d && gotAccess == 0x88 && got[1] == &c && gotMode == 0);
    FORWARD("ObfReferenceObjectWithTag", "ObfReferenceObject", CHECK(Wh600ReferenceTag(&a, 'abcd') == 11));
    CHECK(got[0] == &a);
    FORWARD("ObfDereferenceObjectWithTag", "ObfDereferenceObject", CHECK(Wh600DereferenceTag(&b, 'abcd') == 12));
    CHECK(got[0] == &b);
    FORWARD("KeAcquireGuardedMutexUnsafe", "ExAcquireFastMutexUnsafe", Wh600AcquireMutexUnsafe(&c));
    CHECK(got[0] == &c);
    FORWARD("KeReleaseGuardedMutexUnsafe", "ExReleaseFastMutexUnsafe", Wh600ReleaseMutexUnsafe(&d));
    CHECK(got[0] == &d);
    FORWARD("KeAcquireInStackQueuedSpinLockForDpc", "KeAcquireInStackQueuedSpinLock",
        Wh600AcquireQueuedLockForDpc(&lock, &a));
    CHECK(got[0] == &lock && got[1] == &a);
    FORWARD("KeReleaseInStackQueuedSpinLockForDpc", "KeReleaseInStackQueuedSpinLock",
        Wh600ReleaseQueuedLockForDpc(&b));
    CHECK(got[0] == &b);

    {
        static const char *const lists[] = { "ExInitializeLookasideListEx", "ExDeleteLookasideListEx",
                                             "ExFlushLookasideListEx" };
        LARGE_INTEGER due;
        KAFFINITY mask = 9;
        unsigned i;
        due.QuadPart = -123456789012LL;
        FORWARD("KeSetCoalescableTimer", "KeSetTimerEx",
            CHECK(Wh600CoalescableTimer(&a, due, 250, 100, &b) == 7));
        CHECK(got[0] == &a && got[1] == &b && gotDue.QuadPart == due.QuadPart && gotPeriod == 250);
        CHECK(Wh600CoalescableTimer(&a, due, 0x7fffffff, 0, NULL) == 7 && gotPeriod == 0x7fffffff && !got[1]);
        called = NULL;
        CHECK(!Wh600CoalescableTimer(&a, due, 0x80000000UL, 0, NULL) && !called);
        for (i = 0; i < 3; ++i) {
            CHECK(Wh600ExportRequirement(lists[i]) == WH600_FORWARD);
            noBase = TRUE;
            CHECK(!Wh600ForwardReady(lists[i], find) && !strcmp(asked, "ExInterlockedFlushSList"));
            noBase = FALSE;
            CHECK(Wh600ForwardReady(lists[i], find) && Wh600FlushList() == (PVOID)flushList);
        }
        CHECK(Wh600InterruptAffinity(0, 3, &mask) == STATUS_INVALID_PARAMETER && mask == 9);
        CHECK(Wh600InterruptAffinity(0xffffffff, 3, &mask) == STATUS_SUCCESS && mask == 3);
        CHECK(Wh600InterruptAffinity(2, 3, &mask) == STATUS_SUCCESS && mask == 2);
        CHECK(Wh600InterruptAffinity(6, 0, &mask) == STATUS_SUCCESS && mask == 6);
    }

    CHECK(Wh600ExportRequirement("ObDereferenceObjectDeferDeleteWithTag") == WH600_DEFER_DELETE);
    CHECK(Wh600PrefersNative(WH600_FORWARD));

    irql = 0;
    CHECK(!Wh600AllApcsDisabled());
    irql = APC_LEVEL;
    CHECK(Wh600AllApcsDisabled());
    irql = DISPATCH_LEVEL;
    CHECK(Wh600AllApcsDisabled());
    CHECK(Wh600AcquireLockForDpc(&lock) == DISPATCH_LEVEL && held == &lock);
    Wh600ReleaseLockForDpc(&lock, DISPATCH_LEVEL);
    CHECK(!held && irql == DISPATCH_LEVEL);
    irql = 0;
    CHECK(Wh600AcquireLockForDpc(&lock) == 0 && held == &lock && irql == DISPATCH_LEVEL);
    Wh600ReleaseLockForDpc(&lock, 0);
    CHECK(!held && !irql);
}

/* ------------------------------------------------- counters and requests */

static unsigned blocks;
static BOOLEAN noMemory;
PVOID WhAlloc(POOL_TYPE type, SIZE_T bytes)
{
    CHECK(type == NonPagedPool && !held);
    if (noMemory) return NULL;
    ++blocks;
    return memset(malloc(bytes), 0xa5, bytes);
}
VOID WhFree(PVOID block)
{
    CHECK(block && !held);
    --blocks;
    free(block);
}

static void requests(void)
{
    static const WCHAR text[] = { 'a', 0x263a, 'c', 0 }, nothing[] = { 0 };
    DEVICE_OBJECT device;
    PVOID one = &device, two;
    ULONG type, i;

    CHECK(Wh600PcwTooMany(0x20000000, 8) && !Wh600PcwTooMany(0x1fffffff, 8) && !Wh600PcwTooMany(0, 8));
    CHECK(Wh600PcwAddInstance(&device, NULL, 1, 0, NULL) == STATUS_INVALID_PARAMETER_1);
    CHECK(Wh600TextBytes(text) == 8 && Wh600TextBytes(nothing) == 2 && Wh600TextBytes(NULL) == 0);

    CHECK(Wh600CreatePowerRequest(&one, NULL, &device) == STATUS_INVALID_PARAMETER && !one);
    noMemory = TRUE;
    one = &device;
    CHECK(Wh600CreatePowerRequest(&one, &device, &device) == STATUS_INSUFFICIENT_RESOURCES && !one);
    noMemory = FALSE;
    CHECK(Wh600CreatePowerRequest(&one, &device, NULL) == STATUS_SUCCESS && one && blocks == 1);
    CHECK(Wh600CreatePowerRequest(&two, &device, &device) == STATUS_SUCCESS && two != one);
    irql = DISPATCH_LEVEL;
    CHECK(Wh600ClearPowerRequest(one, 1) == STATUS_NOT_SUPPORTED);
    for (i = 0; i < 2; ++i) CHECK(Wh600SetPowerRequest(one, 1) == STATUS_SUCCESS);
    CHECK(Wh600ClearPowerRequest(two, 1) == STATUS_NOT_SUPPORTED);
    for (type = 0; type < 5; ++type)
        if (type != 1)
            CHECK(Wh600SetPowerRequest(one, type) == STATUS_NOT_SUPPORTED && Wh600ClearPowerRequest(one, type) == STATUS_NOT_SUPPORTED);
    for (i = 0; i < 2; ++i) CHECK(Wh600ClearPowerRequest(one, 1) == STATUS_SUCCESS);
    CHECK(Wh600ClearPowerRequest(one, 1) == STATUS_NOT_SUPPORTED);
    ((ULONG *)((KSPIN_LOCK *)one + 1))[0] = 0xffffffff;
    CHECK(Wh600SetPowerRequest(one, 1) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600ClearPowerRequest(one, 1) == STATUS_SUCCESS && Wh600SetPowerRequest(one, 1) == STATUS_SUCCESS);
    CHECK(irql == DISPATCH_LEVEL && !held);
    irql = 0;
    Wh600DeletePowerRequest(one);
    Wh600DeletePowerRequest(two);
    CHECK(!blocks);
}

/* -------------------------------------- extended state, keys, case, debugger */

static void settleBlock(void)
{
    BOOLEAN high = 0x81;
    CHECK(Wh600KdOption(TRUE, 0, 1, &high, 0, NULL) == STATUS_SUCCESS);
}

static void fullRundown(void)
{
    /* No hold is given back: the cell may name no block. */
    Wh600RundownCompleted(&cell);
    Wh600RundownReleaseEx(&cell, 0);
    CHECK(cell == 1);
    Wh600RundownInitialize(&cell);
    /* The most holds the cell can count, and none beyond them. */
    CHECK(!Wh600RundownAcquireEx(&cell, 0x80000000UL) && !cell && Wh600RundownAcquireEx(&cell, 0x7fffffffUL) && (ULONG)cell == 0xfffffffeUL);
    CHECK(!Wh600RundownAcquire(&cell) && (ULONG)cell == 0xfffffffeUL);
    Wh600RundownReleaseEx(&cell, 0x7ffffffeUL);
    CHECK(cell == 2 && !Wh600RundownAcquireEx(&cell, 0x7fffffffUL) && cell == 2);
    Wh600RundownRelease(&cell);
    CHECK(!cell);
}

static void lastNames(void)
{
    ULONG_PTR save[8];
    static const WCHAR mixed[] = { 'W', 'd', 0x03b1, 0x0436, 0x00ff }, upper[] = { 'w', 'D', 0x0391, 0x0416, 0x0178 };
    BOOLEAN no = FALSE, yes = TRUE;

    FORWARD_AS(WH600_FLOAT_STATE, "KeSaveExtendedProcessorState", "KeSaveFloatingPointState", CHECK(Wh600SaveExtendedState(1, save) == 0x3456));
    CHECK(got[0] == save);
    called = NULL;
    save[0] = 5;
    CHECK(Wh600SaveExtendedState(0, save) == STATUS_SUCCESS && !called && !save[0]);
    Wh600RestoreExtendedState(save);
    CHECK(!called);
    save[0] = 5;                        /* a save that was made */
    called = NULL;
    CHECK(Wh600SaveExtendedState(4, save) == STATUS_NOT_SUPPORTED && !called);
    CHECK(Wh600SaveExtendedState(2, save) == STATUS_NOT_SUPPORTED && Wh600SaveExtendedState(3, save) == STATUS_NOT_SUPPORTED && !called);
    CHECK(Wh600SaveExtendedState((ULONGLONG)1 << 62 | 1, save) == STATUS_NOT_SUPPORTED && !called);
    FORWARD_AS(WH600_FLOAT_STATE, "KeRestoreExtendedProcessorState", "KeRestoreFloatingPointState", Wh600RestoreExtendedState(save));
    CHECK(got[0] == save);

    /* Latin, Greek and Cyrillic; both ends of a stride of two; no letter. */
    CHECK(Wh600DowncaseChar('A') == 'a' && Wh600DowncaseChar('Z') == 'z' && Wh600DowncaseChar('[') == '[' && Wh600DowncaseChar('a') == 'a');
    CHECK(Wh600DowncaseChar(0x0391) == 0x03b1 && Wh600DowncaseChar(0x0416) == 0x0436 && Wh600DowncaseChar(0x0178) == 0x00ff);
    CHECK(Wh600DowncaseChar(0x0100) == 0x0101 && Wh600DowncaseChar(0x0101) == 0x0101 && Wh600DowncaseChar(0x012e) == 0x012f);
    CHECK(Wh600DowncaseChar(0x00d7) == 0x00d7 && Wh600DowncaseChar(0x4e00) == 0x4e00 && Wh600DowncaseChar(0xffff) == 0xffff);
    CHECK(Wh600CompareStrings(mixed, 5, upper, 5, TRUE) == 0 && Wh600CompareStrings(mixed, 5, upper, 5, FALSE) == 'W' - 'w');
    CHECK(Wh600CompareStrings(mixed, 5, upper, 3, TRUE) == 2 && Wh600CompareStrings(mixed, 1, upper, 5, TRUE) == -4);
    CHECK(Wh600CompareStrings(mixed + 1, 1, mixed, 1, TRUE) == 'D' - 'W' && Wh600CompareStrings(mixed, 0, upper, 0, FALSE) == 0);

    CHECK(Wh600KdOption(FALSE, 7, 9, NULL, 1, &no) == STATUS_DEBUGGER_INACTIVE);
    CHECK(Wh600KdOption(TRUE, 1, 1, &no, 0, NULL) == STATUS_INVALID_INFO_CLASS);
    CHECK(Wh600KdOption(TRUE, 0, 4, &no, 0, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600KdOption(TRUE, 0, 1, NULL, 0, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600KdOption(TRUE, 0, 1, &no, 1, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600KdOption(TRUE, 0, 1, &no, 0, &yes) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600KdOption(TRUE, 0, 1, &yes, 0, NULL) == STATUS_SUCCESS && Wh600KdOption(TRUE, 0, 1, &no, 0, NULL) == STATUS_SUCCESS);
    between = settleBlock;              /* another processor settles it after this call's look */
    CHECK(Wh600KdOption(TRUE, 0, 1, &no, 0, NULL) == STATUS_ACCESS_DENIED);
    CHECK(Wh600NoDebugger(NULL, NULL) == TRUE && Wh600NoDebugger(&no, &no) == TRUE && Wh600NoDebugger(&yes, NULL) == FALSE);
    CHECK(Wh600NoDebugger(&yes, &no) == FALSE && Wh600NoDebugger(&yes, &yes) == TRUE);

    CHECK(Wh600WithinLimits(0x1000, 0x3000, 0x1000, 0x2000) == 1 && Wh600WithinLimits(0x1000, 0x3000, 0x2ffc, 4) == 1);
    CHECK(!Wh600WithinLimits(0x1000, 0x3000, 0xfff, 1) && !Wh600WithinLimits(0x1000, 0x3000, 0x2ffd, 4));
    CHECK(!Wh600WithinLimits(0x1000, 0x3000, 0x2000, 0xfffff000) && !Wh600WithinLimits(0x1000, 0x3000, 0x3001, 0));
}

/* ------------------------------------------------------------- containers */

static struct { CSHORT Type; int References; } files[2] = { { 5, 1 }, { 3, 1 } };
NTSTATUS testReference(PVOID object, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode)
{
    CHECK(!access && !type && mode == KernelMode && !held);
    ++*(int *)((char *)object + 4);
    return STATUS_SUCCESS;
}
VOID testDereference(PVOID object) { CHECK(!held); --*(int *)((char *)object + 4); }

static void containerNames(void)
{
    struct { ULONG Size, Flags; PVOID Object; ULONG Mask; PVOID Context; } session = { 20, 0, &files[0], 1, NULL };
    CSHORT wrong = 6;
    PVOID first = &wrong, second = NULL, again = NULL;
    CHECK(Wh600RegisterContainer(1, &wrong, &session, 20, &first) == STATUS_INVALID_PARAMETER_1);
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 19, &first) == STATUS_INVALID_PARAMETER_4);
    CHECK(Wh600RegisterContainer(0, &wrong, NULL, 20, &first) == STATUS_INVALID_PARAMETER_4);
    session.Size = 24;
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &first) == STATUS_INVALID_PARAMETER_4);
    session.Size = 20;
    session.Object = NULL;
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &first) == STATUS_INVALID_PARAMETER_3);
    session.Object = &wrong;
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &first) == STATUS_INVALID_PARAMETER_3);
    session.Object = &files[0];
    noMemory = TRUE;
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &first) == STATUS_INSUFFICIENT_RESOURCES);
    noMemory = FALSE;
    CHECK(first == &wrong && files[0].References == 1 && !blocks);
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &first) == STATUS_SUCCESS && files[0].References == 2);
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &again) == STATUS_ALREADY_COMMITTED && !again);
    CHECK(files[0].References == 2 && blocks == 1);
    session.Object = &files[1];
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &second) == STATUS_SUCCESS && files[1].References == 2);
    Wh600UnregisterContainer(first);
    CHECK(files[0].References == 1 && files[1].References == 2 && blocks == 1);
    session.Object = &files[0];
    CHECK(Wh600RegisterContainer(0, &wrong, &session, 20, &first) == STATUS_SUCCESS);
    Wh600UnregisterContainer(second);
    Wh600UnregisterContainer(first);
    Wh600UnregisterContainer(NULL);
    CHECK(files[0].References == 1 && files[1].References == 1 && !blocks);
    CHECK(Wh600ContainerInformation(1, NULL, NULL, 12) == STATUS_INVALID_PARAMETER_1);
    CHECK(Wh600ContainerInformation(0, NULL, NULL, 11) == STATUS_INVALID_PARAMETER_4);
    CHECK(Wh600ContainerInformation(0, NULL, NULL, 12) == STATUS_INVALID_PARAMETER_2);
}

/* Every name of record 0218 that WDMHOST.SYS supplies only on NT 3.1 to 4.0,
 * where no kernel has it. */
static void names(void)
{
    static const char *const legacy[] = {
        "ExInitializeRundownProtection", "ExReInitializeRundownProtection", "ExAcquireRundownProtection",
        "ExAcquireRundownProtectionEx", "ExReleaseRundownProtection", "ExReleaseRundownProtectionEx",
        "ExRundownCompleted", "ExWaitForRundownProtectionRelease",
        "ExReInitializeRundownProtectionCacheAware", "ExAcquireRundownProtectionCacheAware",
        "ExAcquireRundownProtectionCacheAwareEx", "ExReleaseRundownProtectionCacheAware",
        "ExReleaseRundownProtectionCacheAwareEx", "ExRundownCompletedCacheAware",
        "ExWaitForRundownProtectionReleaseCacheAware",
        "KeAreAllApcsDisabled", "KeAcquireSpinLockForDpc", "KeReleaseSpinLockForDpc",
        "IoRegisterContainerNotification", "IoUnregisterContainerNotification", "IoGetContainerInformation",
    };
    unsigned i;
    for (i = 0; i < sizeof(legacy) / sizeof(legacy[0]); ++i)
        CHECK(Wh600ExportRequirement(legacy[i]) == WH600_LEGACY_NT);
    CHECK(Wh600ExportRequirement("CmKeyObjectType") == WH600_KEY_TYPE && Wh600PrefersNative(WH600_KEY_TYPE));
    CHECK(!Wh600MaySupplyExport(WH600_KEY_TYPE, 1, WH600_APC_CRITICAL));
    CHECK(Wh600PrefersNative(WH600_FLOAT_STATE) && !Wh600MaySupplyExport(WH600_FLOAT_STATE, 1, WH600_APC_CRITICAL));
}

int main(void)
{
    rundown();
    forwards();
    requests();
    fullRundown();
    lastNames();
    containerNames();
    names();
    printf("h600more_test: %u checks passed\n", checks);
    return 0;
}
