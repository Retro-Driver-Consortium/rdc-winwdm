/* WWXPSCH: the scheduling names of record 0090 (sections 3.3 and 3.4)
 * from a system thread at PASSIVE_LEVEL:
 * KeSetBasePriorityThread's returned increments (XP saturation on 95, 2000 and XP,
 * native effective increments on NT 3.1 through 4.0), whether a lone
 * low-importance DPC has run when KeFlushQueuedDpcs returns (printed as
 * lowflush, not counted: the documented contract says it has, the XP SP3
 * uniprocessor image read returns at once), the queue order of three
 * importances (printed, not counted: NT 3.1 and 3.50 keep the system's
 * order), and KePulseEvent
 * satisfying a blocked waiter, leaving the event clear and handing the
 * dispatcher to the next wait.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern PVOID (NTAPI *_imp__KeGetCurrentThread)(VOID);
extern LONG (NTAPI *_imp__KeSetBasePriorityThread)(PVOID, LONG);
extern VOID (NTAPI *_imp__KeFlushQueuedDpcs)(VOID);
extern LONG (NTAPI *_imp__KePulseEvent)(PRKEVENT, KPRIORITY, BOOLEAN);

static KDPC dpcs[3], lowDpc;
static char order[4];
static ULONG ran, lowFlush;
static KEVENT lowDone;

typedef struct {
    KEVENT Ready, Target, Done;
} PULSE_WAIT;

static PULSE_WAIT pulseWaits[2];

static VOID NTAPI record(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    (void)dpc;
    (void)arg1;
    (void)arg2;
    if (ran < 3) order[ran] = (char)(ULONG_PTR)context;
    ++ran;
}

static VOID NTAPI completeLowDpc(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    (void)dpc;
    (void)context;
    (void)arg1;
    (void)arg2;
    KeSetEvent(&lowDone, 0, FALSE);
}

static VOID NTAPI waiter(PVOID context)
{
    PULSE_WAIT *events = context;
    KeSetEvent(&events->Ready, 0, FALSE);
    if (KeWaitForSingleObject(&events->Target, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS)
        KeSetEvent(&events->Done, 0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static ULONG basePriority(VOID)
{
    /* A new system thread starts at the system process's base, 8. */
    static const LONG set[] = { 2, -3, 20, 0, -16, -20, 7, 0 };
    static const LONG xpSaturation[] = { 0, 2, -3, 16, 0, -16, -16, 7 };
    static const LONG nativeNt[] = { 0, 2, -3, 7, 0, -7, -7, 7 };
    const LONG *want;
    PVOID self;
    ULONG i, failures = 0, major, minor, build;

    PsGetVersion(&major, &minor, &build, NULL);
    /* NT 4.0 and Windows 95 retail both report 4.0. The WINWDM VMM
     * provider reports the Windows build, 950 on retail and 1212+ on OSR2. */
    if (major == 3 || (major == 4 && minor == 0 && (build & 0x3fffUL) == 1381))
        want = nativeNt;
    else if (major == 5 || (major == 4 && ((minor == 0 && build >= 950 && build < 1381) ||
                                         (minor == 3 && build >= 1212))))
        want = xpSaturation;
    else
        return 0;
    self = _imp__KeGetCurrentThread();
    for (i = 0; i < sizeof(set) / sizeof(set[0]); ++i) {
        LONG got = _imp__KeSetBasePriorityThread(self, set[i]);
        if (got != want[i]) {
            ++failures;
            DbgPrint("WWXPSCH: base %ld returned %ld, want %ld\r\n", set[i], got, want[i]);
        }
    }
    return failures;
}

static ULONG flushAndOrder(VOID)
{
    static const KDPC_IMPORTANCE importance[3] = { LowImportance, MediumImportance, HighImportance };
    static const char names[3] = { 'L', 'M', 'H' };
    ULONG i, failures = 0;
    KIRQL old;
    BOOLEAN queued;
    LARGE_INTEGER limit;

    /* A lone low-importance DPC requests no dispatch on XP. Whether it
     * has run when the flush returns is printed as lowflush. */
    KeInitializeEvent(&lowDone, NotificationEvent, FALSE);
    KeInitializeDpc(&lowDpc, completeLowDpc, NULL);
    KeSetImportanceDpc(&lowDpc, LowImportance);
    old = KeRaiseIrqlToDpcLevel();
    queued = KeInsertQueueDpc(&lowDpc, NULL, NULL);
    KeLowerIrql(old);
    if (!queued) return 1;
    _imp__KeFlushQueuedDpcs();
    lowFlush = KeReadStateEvent(&lowDone) != 0;
    limit.QuadPart = -100 * 10000;
    if (KeWaitForSingleObject(&lowDone, Executive, KernelMode, FALSE, &limit) != STATUS_SUCCESS) {
        DbgPrint("WWXPSCH: low DPC did not complete\r\n");
        return 1;
    }

    for (i = 0; i < 3; ++i) {
        KeInitializeDpc(&dpcs[i], record, (PVOID)(ULONG_PTR)names[i]);
        KeSetImportanceDpc(&dpcs[i], importance[i]);
    }
    ran = 0;
    order[0] = order[1] = order[2] = '-';
    old = KeRaiseIrqlToDpcLevel();
    for (i = 0; i < 3; ++i)
        if (!KeInsertQueueDpc(&dpcs[i], NULL, NULL)) ++failures;
    KeLowerIrql(old);
    _imp__KeFlushQueuedDpcs();
    if (ran != 3) { ++failures; DbgPrint("WWXPSCH: order ran %lu\r\n", ran); }
    return failures;
}

static ULONG pulseCase(PULSE_WAIT *events, BOOLEAN wait)
{
    HANDLE thread;
    LARGE_INTEGER delay, limit;
    ULONG failures = 0;
    LONG previous;
    NTSTATUS status;

    KeInitializeEvent(&events->Ready, NotificationEvent, FALSE);
    KeInitializeEvent(&events->Target, NotificationEvent, FALSE);
    KeInitializeEvent(&events->Done, NotificationEvent, FALSE);
    status = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, waiter, events);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WWXPSCH: waiter thread %08lx\r\n", status);
        return 1;
    }
    ZwClose(thread);
    KeWaitForSingleObject(&events->Ready, Executive, KernelMode, FALSE, NULL);
    delay.QuadPart = -100 * 10000;     /* let the waiter block */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
    limit.QuadPart = -5000 * 10000;
    /* A fresh completion event forces the Wait=TRUE handoff through a wait
     * that can block until this pulse releases the waiter. */
    previous = _imp__KePulseEvent(&events->Target, 0, wait);
    status = KeWaitForSingleObject(&events->Done, Executive, KernelMode, FALSE, &limit);
    if (previous != 0 || KeGetCurrentIrql() != PASSIVE_LEVEL ||
        KeReadStateEvent(&events->Target) != 0) ++failures;
    if (status != STATUS_SUCCESS) {
        ++failures;
        DbgPrint("WWXPSCH: pulsed waiter %08lx\r\n", status);
        KeSetEvent(&events->Target, 0, FALSE);
        return failures;
    }
    if (!wait) {
        /* A pulse on a signalled event returns the previous state. */
        KeSetEvent(&events->Target, 0, FALSE);
        if (_imp__KePulseEvent(&events->Target, 0, FALSE) != 1 ||
            KeReadStateEvent(&events->Target) != 0) ++failures;
    }
    return failures;
}

static ULONG pulse(VOID)
{
    ULONG failures = pulseCase(&pulseWaits[0], FALSE);
    return failures + pulseCase(&pulseWaits[1], TRUE);
}

static VOID NTAPI check(PVOID context)
{
    ULONG failures;
    (void)context;
    failures = basePriority();
    failures += flushAndOrder();
    failures += pulse();
    DbgPrint("WWXPSCH: order=%s lowflush=%lu failures=%lu\r\n", order, lowFlush, failures);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    HANDLE thread;
    PDEVICE_OBJECT keeper;
    NTSTATUS status;
    (void)registry;
    /* The VMM probe loader frees the image of a driver that has no device
     * as soon as DriverEntry returns: a device keeps it for the threads. */
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &keeper);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WWXPSCH: device %08lx\r\n", status);
        DbgPrint("WWXPSCH: failures=1\r\n");
        return status;
    }
    status = PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, check, NULL);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WWXPSCH: thread %08lx\r\n", status);
        DbgPrint("WWXPSCH: failures=1\r\n");
        IoDeleteDevice(keeper);
        return status;
    }
    ZwClose(thread);
    return STATUS_SUCCESS;       /* the thread prints WWXPSCH: failures=N */
}
