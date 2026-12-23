/* Host test of WKNPX.SYS's own logic (record 0183, section 3.5): the run of
 * saves in a timer DPC, the previous owner's request and the device's
 * dispatch, cut from wknpx_test.c by wknpx_logic_test.py, over a clock, a
 * timer and a DPC of this file's. The coprocessor's part is shown by the
 * guests alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

#define NTAPI
#define VOID void
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_TIMEOUT 0x102
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001u)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000du)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xc0000010u)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011u)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xc00000a3u)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xc00000b5u)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bbu)
#define DISPATCH_LEVEL 2
#define IO_NO_INCREMENT 0
#define Executive 0
#define KernelMode 0
typedef int NTSTATUS, LONG, *PLONG;
typedef unsigned int ULONG, *PULONG;
typedef unsigned char BOOLEAN, *PBOOLEAN, KIRQL;
typedef long long LONGLONG;
typedef void *PVOID;
typedef const char *PCSTR;
typedef union { LONGLONG QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct KDPC { void (*Routine)(struct KDPC *, PVOID, PVOID, PVOID); } KDPC, *PKDPC;
typedef struct { int Armed; LONGLONG Due; KDPC *Dpc; } KTIMER;
enum { NotificationEvent, SynchronizationEvent };
typedef struct { int Kind, Signalled; } KEVENT;
typedef struct { int Unused; } KFLOATING_SAVE;

static int failures, tests;
#define CHECK(c, name) do { ++tests; if (!(c)) { ++failures; printf("FAIL %s (line %d)\n", name, __LINE__); } } while (0)

/* ------------------------------------------------- the clock, a timer, a DPC */

static LONGLONG now, begun;
static int irql, clockBack;
static KTIMER *armed;
static KDPC *queued;
static LONGLONG held;           /* a queued DPC runs only from this time on */
static int fires;               /* how often the timer still fires, -1 always */
static int insideDpc, dpcs, pageFaults;
static void (*whileWaiting)(void);

static void runDpc(void)
{
    KDPC *dpc = queued;
    int old = irql;
    if (!dpc || now < held || irql >= DISPATCH_LEVEL) return;
    queued = NULL;
    irql = DISPATCH_LEVEL;
    insideDpc = 1;
    ++dpcs;
    dpc->Routine(dpc, NULL, NULL, NULL);
    insideDpc = 0;
    irql = old;
}
static void tick(void)
{
    void (*hook)(void) = whileWaiting;
    now += 100144;
    if (now - begun > 6000000000ll) { printf("FAIL a wait without end\n"); fflush(stdout); _Exit(1); }
    if (armed && armed->Due <= now && fires) {
        if (fires > 0) --fires;
        queued = armed->Dpc;
        armed->Armed = 0;
        armed = NULL;
    }
    runDpc();
    whileWaiting = NULL;
    if (hook) hook();
}
static void KeInitializeEvent(KEVENT *e, int kind, int signalled) { e->Kind = kind; e->Signalled = signalled; }
static void KeSetEvent(KEVENT *e, int increment, int wait) { (void)increment; (void)wait; e->Signalled = 1; }
static NTSTATUS KeWaitForSingleObject(PVOID object, int reason, int mode, int alertable, PLARGE_INTEGER timeout)
{
    KEVENT *e = object;
    LONGLONG end = timeout ? now - timeout->QuadPart : 0;
    (void)reason; (void)mode; (void)alertable;
    CHECK(irql == 0 && timeout, "every wait bounded and at PASSIVE_LEVEL");
    while (!e->Signalled) {
        if (timeout && now >= end) return STATUS_TIMEOUT;
        tick();
    }
    if (e->Kind == SynchronizationEvent) e->Signalled = 0;
    return STATUS_SUCCESS;
}
static void KeInitializeTimer(KTIMER *t) { memset(t, 0, sizeof(*t)); }
static void KeInitializeDpc(KDPC *d, void (*routine)(PKDPC, PVOID, PVOID, PVOID), PVOID context) { (void)context; d->Routine = routine; }
static BOOLEAN KeSetTimer(KTIMER *t, LARGE_INTEGER due, KDPC *dpc)
{
    BOOLEAN was = (BOOLEAN)t->Armed;
    t->Armed = 1; t->Due = now - due.QuadPart; t->Dpc = dpc;
    armed = t;
    return was;
}
static BOOLEAN KeCancelTimer(KTIMER *t)
{
    BOOLEAN was = (BOOLEAN)t->Armed;
    t->Armed = 0;
    if (armed == t) armed = NULL;
    return was;
}
static void KeQuerySystemTime(PLARGE_INTEGER t) { tick(); t->QuadPart = now - (clockBack && now - begun > 2000000 ? 1000000000000ll : 0); }
static void KeRaiseIrql(KIRQL to, KIRQL *old) { *old = (KIRQL)irql; irql = to; }
static void KeLowerIrql(KIRQL to) { irql = to; }

/* ------------------------------------------------- the driver's surroundings */

static ULONG build;
static int badSave;             /* the save that fails, by its number */
static int badRestore, badValue, restores;
static int saves, checksMade, checksFailed;
static NTSTATUS KeSaveFloatingPointState(KFLOATING_SAVE *s)
{
    (void)s;
    if (build >= 1381 && irql) ++pageFaults;
    return ++saves == badSave ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
static NTSTATUS KeRestoreFloatingPointState(KFLOATING_SAVE *s) {
    (void)s;
    return ++restores == badRestore ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}
static ULONG x87Work(ULONG seed) { return saves == badValue ? seed : seed + 1; }
static void check(int ok, PCSTR what) { (void)what; ++checksMade; if (!ok) ++checksFailed; }
#define DbgPrint(...) ((void)0)
static int threadA, threadB;
static PVOID thread = &threadA;
static int threadIdle, overIdle;    /* what the DPCs interrupt, while overIdle */
static PVOID currentThread(void) { return insideDpc && overIdle ? &threadIdle : thread; }
static PVOID idleThread(void) { return &threadIdle; }
static ULONG areaCr0(void) { return 0x0e; }
static ULONG processorCr0(void) { return 0x8000001fu; }
static LONG sampleAnswer = 1;
static int samples, samplesInDpc;
static LONG ownerSample(void) { ++samples; samplesInDpc += insideDpc; CHECK(irql == DISPATCH_LEVEL, "a sample at DISPATCH_LEVEL"); return sampleAnswer; }

enum { IRP_MJ_CREATE = 0, IRP_MJ_DEVICE_CONTROL = 14 };
typedef struct { int Unused; } *PDEVICE_OBJECT;
typedef struct {
    int MajorFunction;
    struct { struct { ULONG IoControlCode, InputBufferLength, OutputBufferLength; } DeviceIoControl; } Parameters;
} *PIO_STACK_LOCATION, STACK;
typedef struct {
    struct { NTSTATUS Status; ULONG Information; } IoStatus;
    struct { PVOID SystemBuffer; } AssociatedIrp;
    STACK Stack;
    int Completed;
} IRP, *PIRP;
#define IoGetCurrentIrpStackLocation(irp) (&(irp)->Stack)
#define IoCompleteRequest(irp, boost) (++(irp)->Completed)
static int resolutionCalls;
static ULONG ExSetTimerResolution(ULONG desired, BOOLEAN set) { (void)set; ++resolutionCalls; return desired; }
#define CTL_CODE(type, function, method, access) (function)

#include "wknpx-logic.h"

/* ------------------------------------------------- the cases */

static void start(ULONG number)
{
    build = number;
    begun = now;
    irql = 0;
    clockBack = 0;
    armed = NULL;
    queued = NULL;
    held = 0;
    fires = -1;
    whileWaiting = NULL;
    dpcs = saves = badSave = checksMade = checksFailed = samples = samplesInDpc = pageFaults = 0;
    badRestore = badValue = restores = overIdle = 0;
    KeInitializeEvent(&sampleGate, SynchronizationEvent, TRUE);
    KeInitializeTimer(&sampleTimer);
    KeInitializeDpc(&sampleDpc, onSample, NULL);
}

static void quiet(const char *name)
{
    int before = dpcRuns, i;
    for (i = 0; i < 50; ++i) tick();
    CHECK(dpcRuns == before && !armed && !queued, name);
}

static void testDpcRun(void)
{
    start(1057);
    CHECK(dpcRun(FALSE) && checksMade == 2 && !checksFailed && dpcRuns == 200 && !dpcIdle && !dpcBad.Step, "a whole run passes");
    quiet("nothing runs after a whole run");
    start(1057);
    badSave = 77;
    dpcRun(FALSE);
    CHECK(checksFailed == 1 && dpcGood == 199, "one failed save fails the run");
    CHECK(dpcBad.Step == 1 && dpcBad.Tick == 77 && dpcBad.Status == STATUS_UNSUCCESSFUL && dpcBad.Thread == thread &&
          dpcBad.Idle == &threadIdle && dpcBad.AreaCr0 == 0x0e && dpcBad.Cr0 == 0x8000001fu, "the failed save told");
    start(1057);
    dpcRun(FALSE);
    CHECK(!checksFailed && !dpcBad.Step, "a run forgets the last one's failure");
    start(1057);
    badRestore = 5;
    badValue = 9;
    dpcRun(FALSE);
    CHECK(checksFailed == 1 && dpcGood == 198 && dpcBad.Status == STATUS_INVALID_PARAMETER && dpcBad.Step == 2,
          "a failed restore told apart");
    CHECK(dpcBad.Tick == 5, "the first failing tick kept");
    start(1057);
    badValue = 9;
    dpcRun(FALSE);
    CHECK(checksFailed == 1 && dpcBad.Step == 3 && dpcBad.Tick == 9 && dpcBad.Value == 41, "a wrong value told apart");
    start(1057);
    overIdle = 1;
    CHECK(dpcRun(TRUE) && checksMade == 2 && !checksFailed && dpcIdle == 200, "a whole run over the idle thread passes");
    start(1057);
    overIdle = 1;
    dpcRun(FALSE);
    CHECK(checksFailed == 1, "a busy run over the idle thread alone fails");
    start(1057);
    dpcRun(TRUE);
    CHECK(checksFailed == 1, "a run without the idle thread fails");
    start(1057);
    fires = 50;                 /* then the timer is never due */
    dpcRun(FALSE);
    CHECK(checksFailed == 1 && dpcRuns == 50, "a run cut short fails");
    quiet("nothing runs after a run cut short");
    start(1057);
    held = now + 105000000;     /* queued, and run only after the time is up */
    dpcRun(FALSE);
    CHECK(checksFailed == 2 && dpcs == 1 && !dpcRuns && !saves, "a queued DPC waited out, and the run fails");
    quiet("nothing counts after the queued DPC");
    start(1057);
    held = now + 5000000000ll;
    CHECK(!dpcRun(FALSE) && checksFailed == 1 && !dpcs, "a DPC that never runs fails, bounded");
}

static NTSTATUS secondStatus;
static LONG secondResult;
static void secondCaller(void)
{
    PVOID old = thread;
    thread = &threadB;
    secondStatus = ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &secondResult);
    thread = old;
}
static int lateHeld;
static void secondWhileHeld(void) { lateHeld = 1; secondCaller(); }

static void testOwner(void)
{
    LONG result = -5;
    start(807);
    CHECK(ownerRequest(WKNPX_OWNER_SET, &result) == STATUS_SUCCESS && ownerThread == thread, "the previous owner named");
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE, &result) == STATUS_SUCCESS && result == 1 && samples == 1 && !irql, "a sample in the thread");
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == 1 && samplesInDpc == 1, "a sample in the DPC");
    sampleAnswer = 2;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == 2, "the next request has its own result");
    sampleAnswer = 1;
    /* A second caller while the first one's DPC is queued: it waits, does not
     * get the gate in its time and changes nothing of the first's. */
    start(807);
    held = now + 30000000;
    whileWaiting = secondWhileHeld;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == 1 && lateHeld, "the first request finishes");
    CHECK(secondStatus == STATUS_DEVICE_BUSY && samples == 1, "a second request is refused while one runs");
    CHECK(sampleThread == &threadA, "a second request leaves the first one's thread");
    /* Its DPC comes after the second, while it is waited out. */
    start(807);
    result = -5;
    held = now + 30000000;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_IO_TIMEOUT && !result && dpcs == 1, "a DPC after the second ends the request without a result");
    held = 0;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == 1, "and leaves the next one its own");
    start(807);
    held = now + 100 * 100144 + 1;      /* released in the very reading that passes the second */
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == 1 && dpcs == 1, "a result there when the wait ends is taken");
    /* The timer never fires. */
    start(807);
    fires = 0;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_IO_TIMEOUT && now - begun < 20000000 && !armed, "a timer that never fires ends the request");
    fires = -1;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == 1 && dpcs == 1, "and leaves the next one alone");
    /* The DPC is queued past every bound, and runs after the request. */
    start(807);
    held = now + 200000000;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_IO_TIMEOUT && now - begun < 80000000, "a DPC that does not run ends the request");
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_DEVICE_BUSY, "no later request beside a DPC still queued");
    start(807);
    clockBack = 1;
    held = now + 900000000;
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_IO_TIMEOUT && now - begun < 80000000, "a clock set back does not hold the request");
    start(1381);
    CHECK(ownerRequest(WKNPX_OWNER_SAMPLE_DPC, &result) == STATUS_SUCCESS && result == WKNPX_SAMPLE_NOT_JUDGED && !dpcs && !samples,
          "no sample of NT 4.0's own pair");
}

static NTSTATUS control(ULONG code, ULONG a, ULONG b, ULONG in, ULONG out, ULONG *answer)
{
    ULONG buffer[2];
    IRP irp;
    memset(&irp, 0, sizeof(irp));
    buffer[0] = a; buffer[1] = b;
    irp.AssociatedIrp.SystemBuffer = buffer;
    irp.Stack.MajorFunction = IRP_MJ_DEVICE_CONTROL;
    irp.Stack.Parameters.DeviceIoControl.IoControlCode = code;
    irp.Stack.Parameters.DeviceIoControl.InputBufferLength = in;
    irp.Stack.Parameters.DeviceIoControl.OutputBufferLength = out;
    dispatch(NULL, &irp);
    CHECK(irp.Completed == 1, "each request completed once");
    *answer = irp.IoStatus.Information == 4 ? buffer[0] : 0xffffffffu;
    return irp.IoStatus.Status;
}

static void testDispatch(void)
{
    ULONG answer;
    start(1057);
    checksDone = FALSE;
    CHECK(control(IOCTL_WKNPX_TIMER, 10000, 1, 8, 4, &answer) == STATUS_DEVICE_NOT_READY &&
          control(IOCTL_WKNPX_FLOAT, 0, 0, 0, 0, &answer) == STATUS_DEVICE_NOT_READY &&
          control(IOCTL_WKNPX_OWNER, 0, 0, 4, 4, &answer) == STATUS_DEVICE_NOT_READY && !resolutionCalls && !saves,
          "no request during the thread's checks");
    checksDone = TRUE;
    CHECK(control(IOCTL_WKNPX_TIMER, 10000, 1, 8, 4, &answer) == STATUS_SUCCESS && answer == 10000 && resolutionCalls == 1, "a timer request");
    CHECK(control(IOCTL_WKNPX_FLOAT, 0, 0, 0, 0, &answer) == STATUS_SUCCESS && saves == 1, "a float request");
    CHECK(control(IOCTL_WKNPX_OWNER, 2, 0, 4, 4, &answer) == STATUS_SUCCESS && answer == 1, "an owner request");
    CHECK(control(IOCTL_WKNPX_OWNER, 3, 0, 4, 4, &answer) == STATUS_INVALID_PARAMETER &&
          control(IOCTL_WKNPX_OWNER, 1, 0, 2, 4, &answer) == STATUS_INVALID_PARAMETER, "a wrong owner request");
    start(1381);
    CHECK(control(IOCTL_WKNPX_FLOAT, 0, 0, 0, 0, &answer) == STATUS_NOT_SUPPORTED && !saves, "NT 4.0's own pair not used in a program's thread");
    CHECK(!pageFaults, "NT 4.0's own pair never above PASSIVE_LEVEL");
}

int main(void)
{
    testDpcRun();
    testOwner();
    testDispatch();
    if (failures) { printf("wknpx_logic_test: %d of %d failed\n", failures, tests); return 1; }
    printf("wknpx_logic_test: %d checks passed\n", tests);
    return 0;
}
