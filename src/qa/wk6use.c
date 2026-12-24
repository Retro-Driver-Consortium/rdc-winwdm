/* WK6USE.SYS: calls the WDM 6.00 names that known drivers and KMDF 1.11 use
 * (record 0192), under WDMHOST.SYS on NT 3.1 to 4.0 and, for comparison, as
 * a plain driver on Windows 7. Every line gives the value read. On Windows 7
 * the lines also go to C:\WK6USE.TXT, since that system does not show
 * DbgPrint by default, and a value that is the system's own policy is only
 * read, not judged.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stdarg.h>
#include "../kernel/wdxpversion.h"
#include "wk6use_imports.h"

#define CALL(name, signature) ((signature)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define STATUS_NOT_FOUND_ ((NTSTATUS)0xc0000225L)

int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

static BOOLEAN stay;                    /* something may still run this image's code: it is not unloaded */
static BOOLEAN native;                  /* the system's own names, Windows 7 */
static ULONG checks, failed;
static CHAR text[16384];
static ULONG used;

static VOID say(PCSTR format, ...)
{
    CHAR line[256];
    ULONG n;
    va_list args;
    va_start(args, format);
    if (_vsnprintf(line, sizeof(line) - 1, format, args) < 0) line[sizeof(line) - 2] = '\n';
    va_end(args);
    line[sizeof(line) - 1] = 0;
    PRINT("WK6USE: %s", line);
    for (n = 0; line[n] && used < sizeof(text) - 2; ++n) {
        if (line[n] == '\n') text[used++] = '\r';
        text[used++] = line[n];
    }
}

static VOID check(PCSTR name, ULONG value, BOOLEAN good)
{
    ++checks;
    if (!good) ++failed;
    say("%s %s %08lx\n", good ? "PASS" : "FAIL", name, value);
}

/* ---------------------------------------------------- deferred dereference */

typedef PVOID (NTAPI *THREAD)(VOID);
typedef NTSTATUS (NTAPI *CREATE_FILE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK,
    PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *WAIT)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);

static struct {
    KEVENT Event;
    volatile ULONG Count;
    PVOID Thread;
    KIRQL Irql;
} closed;

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    if (IoGetCurrentIrpStackLocation(irp)->MajorFunction == IRP_MJ_CLOSE) {
        closed.Thread = CALL(KeGetCurrentThread, THREAD)();
        closed.Irql = KeGetCurrentIrql();
        ++closed.Count;
        CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&closed.Event, 0, FALSE);
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

/* A file object of this driver's device with one reference and no handle:
 * its close request says when, where and at which IRQL it was deleted. */
static PVOID openFile(void)
{
    static WCHAR name[] = L"\\Device\\WK6USE";
    UNICODE_STRING string;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    HANDLE handle;
    PVOID object = NULL;
    NTSTATUS status;
    string.Buffer = name;
    string.Length = (USHORT)(sizeof(name) - sizeof(WCHAR));
    string.MaximumLength = sizeof(name);
    InitializeObjectAttributes(&attributes, &string, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = CALL(ZwCreateFile, CREATE_FILE)(&handle, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL, 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(status)) {
        say("open %08lx\n", status);
        return NULL;
    }
    status = CALL(ObReferenceObjectByHandle, NTSTATUS (NTAPI *)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE, PVOID *, PVOID))(handle, 0, NULL, KernelMode, &object, NULL);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(handle);
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&closed.Event, NotificationEvent, FALSE);
    closed.Count = 0;
    closed.Thread = NULL;
    return NT_SUCCESS(status) ? object : NULL;
}

static VOID testDefer(PDRIVER_OBJECT driver)
{
    typedef VOID (NTAPI *DEFER)(PVOID);
    static const struct { PCSTR Name; KIRQL Irql; } levels[] = {
        { "ObDereferenceObjectDeferDelete.passive", PASSIVE_LEVEL },
        { "ObDereferenceObjectDeferDelete.apc", APC_LEVEL },
        { "ObDereferenceObjectDeferDelete.dispatch", DISPATCH_LEVEL }
    };
    DEFER defer = CALL(ObDereferenceObjectDeferDelete, DEFER);
    PVOID self = CALL(KeGetCurrentThread, THREAD)(), object;
    PDEVICE_OBJECT device;
    UNICODE_STRING name;
    LARGE_INTEGER limit;
    KIRQL old, after;
    NTSTATUS status;
    ULONG i, early;

    RtlInitUnicodeString(&name, L"\\Device\\WK6USE");
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE,
        ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    check("device", status, (BOOLEAN)NT_SUCCESS(status));
    if (!NT_SUCCESS(status)) return;
    device->Flags &= ~DO_DEVICE_INITIALIZING;

    /* The plain dereference deletes here, before it returns: the control. */
    object = openFile();
    if (object) CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(object);
    check("ObfDereferenceObject.control", closed.Count, (BOOLEAN)(object && closed.Count == 1 && closed.Thread == self));

    for (i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        object = openFile();
        if (!object) { check(levels[i].Name, 0, FALSE); continue; }
        /* A reference that is not the last deletes nothing. */
        CALL(ObReferenceObjectByPointer, NTSTATUS (NTAPI *)(PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE))
            (object, 0, NULL, KernelMode);
        defer(object);
        limit.QuadPart = -2000000;
        CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &limit);
        early = closed.Count;
        KeRaiseIrql(levels[i].Irql, &old);
        defer(object);
        after = KeGetCurrentIrql();
        KeLowerIrql(old);
        limit.QuadPart = -100000000;
        status = CALL(KeWaitForSingleObject, WAIT)(&closed.Event, Executive, KernelMode, FALSE, &limit);
        say("%s kept %lu closed %lu other thread %lu irql %lu after %lu\n", levels[i].Name, early, closed.Count,
            (ULONG)(closed.Thread != self), (ULONG)closed.Irql, (ULONG)after);
        check(levels[i].Name, status, (BOOLEAN)(status == STATUS_SUCCESS && !early && closed.Count == 1 &&
            closed.Thread != self && closed.Irql == PASSIVE_LEVEL && after == levels[i].Irql));
    }
    CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
}

/* ------------------------------------------------------------ threaded DPC */

static struct { KEVENT Event; ULONG Count, Arguments; KIRQL Irql; } dpcSeen;

static VOID NTAPI threadedDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc;
    ++dpcSeen.Count;
    dpcSeen.Irql = KeGetCurrentIrql();
    dpcSeen.Arguments = (context == (PVOID)&dpcSeen) + (a == (PVOID)1) + (b == (PVOID)2);
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&dpcSeen.Event, 0, FALSE);
}

static VOID testDpc(void)
{
    typedef BOOLEAN (NTAPI *INSERT)(PKDPC, PVOID, PVOID);
    static KDPC dpc;
    LARGE_INTEGER limit;
    BOOLEAN first, second;
    KIRQL old;
    NTSTATUS status;
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&dpcSeen.Event, NotificationEvent, FALSE);
    CALL(KeInitializeThreadedDpc, VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))(&dpc, threadedDpc, (PVOID)&dpcSeen);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    first = CALL(KeInsertQueueDpc, INSERT)(&dpc, (PVOID)1, (PVOID)2);
    second = CALL(KeInsertQueueDpc, INSERT)(&dpc, NULL, NULL);
    KeLowerIrql(old);
    limit.QuadPart = -100000000;
    status = CALL(KeWaitForSingleObject, WAIT)(&dpcSeen.Event, Executive, KernelMode, FALSE, &limit);
    say("threaded DPC ran %lu irql %lu arguments %lu inserted %lu %lu\n", dpcSeen.Count, (ULONG)dpcSeen.Irql,
        dpcSeen.Arguments, (ULONG)first, (ULONG)second);
    check("KeInitializeThreadedDpc", status, (BOOLEAN)(status == STATUS_SUCCESS && first && !second &&
        dpcSeen.Count == 1 && dpcSeen.Arguments == 3 && dpcSeen.Irql <= DISPATCH_LEVEL));
}

/* One DPC for each of the first two processors, each with its own object,
 * event and counts, so nothing late from another test counts here. */
typedef struct { KDPC Dpc; KEVENT Event; ULONG Count, Arguments, Processor; KIRQL Irql; } TARGETED;

static VOID NTAPI targetedDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    TARGETED *t = (TARGETED *)context;
    ++t->Count;
    t->Irql = KeGetCurrentIrql();
    t->Processor = KeGetCurrentProcessorNumber();
    t->Arguments = (dpc == &t->Dpc) + (a == (PVOID)1) + (b == (PVOID)2);
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&t->Event, 0, FALSE);
}

static VOID testTarget(void)
{
    static TARGETED targets[2];
    ULONG processors = (ULONG)*(PCCHAR)_imp__KeNumberProcessors, i, good = 0;
    LARGE_INTEGER limit;
    NTSTATUS status = STATUS_SUCCESS;
    if (processors > 2) processors = 2;
    for (i = 0; i < processors; ++i) {
        TARGETED *t = &targets[i];
        CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&t->Event, NotificationEvent, FALSE);
        CALL(KeInitializeDpc, VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))(&t->Dpc, targetedDpc, (PVOID)t);
        CALL(KeSetTargetProcessorDpc, VOID (NTAPI *)(PKDPC, CCHAR))(&t->Dpc, (CCHAR)i);
        CALL(KeInsertQueueDpc, BOOLEAN (NTAPI *)(PKDPC, PVOID, PVOID))(&t->Dpc, (PVOID)1, (PVOID)2);
        limit.QuadPart = -100000000;
        status = CALL(KeWaitForSingleObject, WAIT)(&t->Event, Executive, KernelMode, FALSE, &limit);
        say("DPC for processor %lu of %lu ran %lu on %lu irql %lu arguments %lu\n", i, processors, t->Count, t->Processor,
            (ULONG)t->Irql, t->Arguments);
        if (status == STATUS_SUCCESS && t->Count == 1 && (processors == 1 || t->Processor == i) && t->Arguments == 3 && t->Irql == DISPATCH_LEVEL) ++good;
    }
    check("KeSetTargetProcessorDpc", good, (BOOLEAN)(good && good == processors));
}

/* --------------------------------------------------------- critical regions */

/* The caller must start outside a region: inside one every answer is yes,
 * which tells nothing, so that fails too. On NT 3.1 a mutex the thread owns
 * counts since the host makes it (record 0200). */
static VOID testRegions(void)
{
    typedef BOOLEAN (NTAPI *DISABLED)(VOID);
    typedef VOID (NTAPI *REGION)(VOID);
    DISABLED disabled = CALL(KeAreApcsDisabled, DISABLED);
    REGION enter = CALL(KeEnterCriticalRegion, REGION), leave = CALL(KeLeaveCriticalRegion, REGION);
    static KMUTEX mutex;
    ULONG seen;
    CALL(KeInitializeMutex, VOID (NTAPI *)(PKMUTEX, ULONG))(&mutex, 0);
    seen = disabled() != 0;
    enter(); seen |= (ULONG)(disabled() != 0) << 1;
    enter(); seen |= (ULONG)(disabled() != 0) << 2;
    leave(); seen |= (ULONG)(disabled() != 0) << 3;
    leave(); seen |= (ULONG)(disabled() != 0) << 4;
    CALL(KeWaitForSingleObject, WAIT)(&mutex, Executive, KernelMode, FALSE, NULL);
    seen |= (ULONG)(disabled() != 0) << 5;
    CALL(KeReleaseMutex, LONG (NTAPI *)(PKMUTEX, BOOLEAN))(&mutex, FALSE);
    seen |= (ULONG)(disabled() != 0) << 6;
    say("APCs disabled: before, in, in twice, in, after, with a mutex, after it: %lx\n", seen);
    check("KeAreApcsDisabled", seen, (BOOLEAN)(seen == 0x2eUL));
}

/* ------------------------------------------------------------- the mutex */

/* A driver's mutexes of level 0, as drivers for later Windows make them. NT
 * 3.1 itself stops with 0x0D at the first wait for one (record 0200). A
 * second thread is the other owner and sends this one a kernel APC. */
typedef VOID (NTAPI *INIT_MUTEX)(PKMUTEX, ULONG);
typedef LONG (NTAPI *RELEASE_MUTEX)(PKMUTEX, BOOLEAN);
typedef LONG (NTAPI *STATE_MUTEX)(PKMUTEX);
typedef NTSTATUS (NTAPI *WAIT_MANY)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN,
    PLARGE_INTEGER, PKWAIT_BLOCK);
typedef VOID (NTAPI *SET_EVENT)(PKEVENT, KPRIORITY, BOOLEAN);
typedef VOID (NTAPI *APC_NORMAL)(PVOID, PVOID, PVOID);
typedef VOID (NTAPI *APC_KERNEL)(PVOID, APC_NORMAL *, PVOID *, PVOID *, PVOID *);

static struct {
    KMUTEX First, Second;
    KEVENT Go, Done, Never;
    ULONG Apc[3][32];                   /* three KAPCs, 30h bytes on every system here */
    PVOID Target;
    NTSTATUS Busy, Free;
    ULONG Queued;
    volatile ULONG Ran;
    LONG State;                         /* the first mutex, as the last APC found it */
} mutexes;

static VOID NTAPI mutexApcKernel(PVOID apc, APC_NORMAL *normal, PVOID *context, PVOID *one, PVOID *two)
{
    (void)apc; (void)normal; (void)context; (void)one; (void)two;
}

static VOID NTAPI mutexApcNormal(PVOID context, PVOID one, PVOID two)
{
    (void)context; (void)one; (void)two;
    mutexes.State = CALL(KeReadStateMutex, STATE_MUTEX)(&mutexes.First);
    ++mutexes.Ran;
}

static VOID NTAPI mutexThread(PVOID unused)
{
    LARGE_INTEGER zero;
    WAIT wait = CALL(KeWaitForSingleObject, WAIT);
    SET_EVENT set = CALL(KeSetEvent, SET_EVENT);
    ULONG i;
    (void)unused;
    zero.QuadPart = 0;
    wait(&mutexes.Go, Executive, KernelMode, FALSE, NULL);          /* the first is owned twice */
    mutexes.Busy = wait(&mutexes.First, Executive, KernelMode, FALSE, &zero);
    set(&mutexes.Done, 0, FALSE);
    mutexes.Free = wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    if (mutexes.Free == STATUS_SUCCESS) CALL(KeReleaseMutex, RELEASE_MUTEX)(&mutexes.First, FALSE);
    set(&mutexes.Done, 0, FALSE);
    for (i = 0; i < 3; ++i) {           /* with a mutex owned, without one, and owned up to a wait */
        wait(&mutexes.Go, Executive, KernelMode, FALSE, NULL);
        CALL(KeInitializeApc, VOID (NTAPI *)(PVOID, PVOID, ULONG, APC_KERNEL, PVOID, APC_NORMAL, KPROCESSOR_MODE, PVOID))
            (mutexes.Apc[i], mutexes.Target, 0, mutexApcKernel, NULL, mutexApcNormal, KernelMode, NULL);
        mutexes.Queued += CALL(KeInsertQueueApc, BOOLEAN (NTAPI *)(PVOID, PVOID, PVOID, KPRIORITY))
            (mutexes.Apc[i], NULL, NULL, 0) != 0;
        set(&mutexes.Done, 0, FALSE);
    }
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID testMutex(void)
{
    typedef NTSTATUS (NTAPI *CREATE)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PVOID, PVOID, PVOID);
    static const struct { PCWSTR Name; PVOID *Import; } names[] = {
        { L"KeInitializeMutex", &_imp__KeInitializeMutex }, { L"KeReleaseMutex", &_imp__KeReleaseMutex },
        { L"KeWaitForSingleObject", &_imp__KeWaitForSingleObject }, { L"KeWaitForMutexObject", &_imp__KeWaitForMutexObject },
        { L"KeWaitForMultipleObjects", &_imp__KeWaitForMultipleObjects }
    };
    UNICODE_STRING name;
    INIT_MUTEX init = CALL(KeInitializeMutex, INIT_MUTEX);
    RELEASE_MUTEX release = CALL(KeReleaseMutex, RELEASE_MUTEX);
    STATE_MUTEX state = CALL(KeReadStateMutex, STATE_MUTEX);
    WAIT wait = CALL(KeWaitForSingleObject, WAIT);
    WAIT_MANY many = CALL(KeWaitForMultipleObjects, WAIT_MANY);
    SET_EVENT set = CALL(KeSetEvent, SET_EVENT);
    BOOLEAN (NTAPI *disabled)(VOID) = CALL(KeAreApcsDisabled, BOOLEAN (NTAPI *)(VOID));
    VOID (NTAPI *event)(PKEVENT, EVENT_TYPE, BOOLEAN) = CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN));
    LARGE_INTEGER time;
    HANDLE thread;
    PVOID list[3], object = NULL;
    NTSTATUS status[4];
    LONG was[4], left[3];
    ULONG early, late, plain, same = 0;

    say("mutexes of level 0\n");
    for (early = 0; early < 5; ++early) {
        RtlInitUnicodeString(&name, names[early].Name);
        if (CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&name) == *names[early].Import) same |= 1ul << early;
    }
    check("MmGetSystemRoutineAddress.mutex", same, (BOOLEAN)(same == 31));
    mutexes.Target = CALL(KeGetCurrentThread, THREAD)();
    event(&mutexes.Go, SynchronizationEvent, FALSE);
    event(&mutexes.Done, SynchronizationEvent, FALSE);
    event(&mutexes.Never, NotificationEvent, FALSE);
    init(&mutexes.First, 0);
    init(&mutexes.Second, 0);
    was[0] = state(&mutexes.First);
    status[0] = wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    status[1] = wait(&mutexes.Second, Executive, KernelMode, FALSE, NULL);
    status[2] = wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    was[1] = state(&mutexes.First);
    was[2] = state(&mutexes.Second);
    say("mutexes: free %ld, two owned %lx %lx, the first twice %lx, then %ld %ld\n", was[0], status[0], status[1],
        status[2], was[1], was[2]);
    check("KeInitializeMutex.two", (ULONG)was[1], (BOOLEAN)(was[0] == 1 && !status[0] && !status[1] && !status[2] &&
        was[1] == -1 && was[2] == 0 && disabled()));

    status[3] = CALL(PsCreateSystemThread, CREATE)(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, (PVOID)mutexThread, NULL);
    if (!NT_SUCCESS(status[3])) {
        check("KeInitializeMutex.thread", status[3], FALSE);
        release(&mutexes.First, FALSE);
        release(&mutexes.First, FALSE);
        release(&mutexes.Second, FALSE);
        return;
    }
    CALL(ObReferenceObjectByHandle, NTSTATUS (NTAPI *)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE, PVOID *, PVOID))(thread, 0, NULL, KernelMode, &object, NULL);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(thread);
    set(&mutexes.Go, 0, FALSE);
    wait(&mutexes.Done, Executive, KernelMode, FALSE, NULL);        /* the other thread found it owned */
    left[0] = release(&mutexes.First, FALSE);
    left[1] = release(&mutexes.First, FALSE);
    wait(&mutexes.Done, Executive, KernelMode, FALSE, NULL);        /* and then had it */
    was[3] = disabled();                                            /* the second is still owned */
    left[2] = release(&mutexes.Second, FALSE);
    say("mutexes: the other thread %lx, then %lx; releases gave %ld %ld %ld\n", mutexes.Busy, mutexes.Free, left[0], left[1], left[2]);
    check("KeInitializeMutex.other", mutexes.Busy, (BOOLEAN)(mutexes.Busy == STATUS_TIMEOUT && mutexes.Free == STATUS_SUCCESS));
    check("KeReleaseMutex", (ULONG)left[0], (BOOLEAN)(left[0] == -1 && !left[1] && !left[2] && was[3] && !disabled() &&
        state(&mutexes.First) == 1 && state(&mutexes.Second) == 1));

    list[0] = &mutexes.Never;
    list[1] = &mutexes.First;
    list[2] = &mutexes.Second;
    time.QuadPart = -100000;
    status[0] = many(2, list, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
    was[0] = disabled();
    release(&mutexes.First, FALSE);
    status[1] = many(3, list, WaitAll, Executive, KernelMode, FALSE, &time, NULL);
    was[1] = disabled();
    status[2] = many(2, list + 1, WaitAll, Executive, KernelMode, FALSE, NULL, NULL);
    was[2] = state(&mutexes.First) | state(&mutexes.Second);
    was[3] = disabled();
    release(&mutexes.Second, FALSE);
    release(&mutexes.First, FALSE);
    say("mutexes: any %lx, all with one missing %lx, all %lx, APCs disabled %ld %ld %ld\n", status[0], status[1], status[2],
        was[0], was[1], was[3]);
    check("KeWaitForMultipleObjects.mutex", status[0], (BOOLEAN)(status[0] == 1 && was[0] && status[1] == STATUS_TIMEOUT && !was[1] &&
        status[2] >= 0 && status[2] < 2 && !was[2] && was[3] && !disabled()));

    /* Released with a wait to follow: at raised IRQL until that wait, which
     * ends at the caller's own. */
    wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    left[0] = release(&mutexes.First, TRUE);
    early = KeGetCurrentIrql();
    status[0] = wait(&mutexes.Never, Executive, KernelMode, FALSE, &time);
    late = KeGetCurrentIrql();
    wait(&mutexes.Second, Executive, KernelMode, FALSE, NULL);
    left[1] = release(&mutexes.Second, TRUE);
    status[1] = wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    was[0] = disabled();
    was[1] = state(&mutexes.Second);
    release(&mutexes.First, FALSE);
    say("mutexes: released for a wait %ld %ld, IRQL %lu then %lu, the waits %lx %lx\n", left[0], left[1], early, late, status[0], status[1]);
    check("KeReleaseMutex.wait", early, (BOOLEAN)(!left[0] && !left[1] && early >= DISPATCH_LEVEL && late == PASSIVE_LEVEL &&
        status[0] == STATUS_TIMEOUT && !status[1] && was[0] && was[1] == 1 && !disabled()));

    /* A normal kernel APC waits until the mutex is released, and comes at
     * once to a thread that owns none. */
    time.QuadPart = -2000000;
    wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    set(&mutexes.Go, 0, FALSE);
    wait(&mutexes.Done, Executive, KernelMode, FALSE, NULL);
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &time);
    early = mutexes.Ran;
    release(&mutexes.First, FALSE);
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &time);
    late = mutexes.Ran;
    set(&mutexes.Go, 0, FALSE);
    wait(&mutexes.Done, Executive, KernelMode, FALSE, NULL);
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &time);
    plain = mutexes.Ran;
    /* Released with a wait to follow: the APC comes in that wait, and finds
     * the mutex free. */
    wait(&mutexes.First, Executive, KernelMode, FALSE, NULL);
    set(&mutexes.Go, 0, FALSE);
    wait(&mutexes.Done, Executive, KernelMode, FALSE, NULL);
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &time);
    mutexes.State = 99;
    release(&mutexes.First, TRUE);
    left[0] = (LONG)mutexes.Ran;
    wait(&mutexes.Never, Executive, KernelMode, FALSE, &time);
    left[1] = (LONG)mutexes.Ran;
    status[3] = STATUS_UNSUCCESSFUL;
    if (object) {                       /* the thread runs this image's code until it ends */
        status[3] = wait(object, Executive, KernelMode, FALSE, NULL);
        CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(object);
    }
    if (status[3] != STATUS_SUCCESS || mutexes.Ran != mutexes.Queued) stay = TRUE;
    say("mutexes: a kernel APC ran %lu times with one owned, %lu after its release, %lu with none\n", early, late, plain);
    check("KeInitializeMutex.join", status[3], (BOOLEAN)(status[3] == STATUS_SUCCESS));
    check("KeInitializeMutex.apc", early, (BOOLEAN)(!early && late == 1 && plain == 2 && mutexes.Queued == 3));
    say("mutexes: released for a wait, the APC ran %ld times before it, %ld with it, the mutex then %ld\n", left[0] - 2, left[1] - 2, mutexes.State);
    check("KeReleaseMutex.wait.apc", (ULONG)left[0], (BOOLEAN)(left[0] == 2 && left[1] == 3 && mutexes.State == 1));
}

/* -------------------------------------------------------------- system wake */

typedef PIRP (NTAPI *ALLOCATE_IRP)(CCHAR, BOOLEAN);
typedef VOID (NTAPI *IRP_CALL)(PIRP);
typedef BOOLEAN (NTAPI *IRP_ASK)(PIRP);

static VOID testWake(void)
{
    PIRP irp = CALL(IoAllocateIrp, ALLOCATE_IRP)(2, FALSE), other = CALL(IoAllocateIrp, ALLOCATE_IRP)(2, FALSE);
    static PIRP given[64];
    ULONG seen, i, j, marked = 0, reused = 0;
    if (!irp || !other) { check("PoSetSystemWake", 0, FALSE); return; }
    if (native) return;                 /* not called on Windows with an IRP that has no device */
    seen = CALL(PoGetSystemWake, IRP_ASK)(irp) != 0;
    CALL(PoSetSystemWake, IRP_CALL)(irp);
    seen |= (ULONG)(CALL(PoGetSystemWake, IRP_ASK)(irp) != 0) << 1;
    seen |= (ULONG)(CALL(PoGetSystemWake, IRP_ASK)(other) != 0) << 2;
    check("PoSetSystemWake", seen, (BOOLEAN)(seen == 2));
    CALL(IoReuseIrp, VOID (NTAPI *)(PIRP, NTSTATUS))(irp, STATUS_SUCCESS);
    seen = CALL(PoGetSystemWake, IRP_ASK)(irp) != 0;
    check("PoGetSystemWake.IoReuseIrp", seen, (BOOLEAN)!seen);
    CALL(IoFreeIrp, IRP_CALL)(irp);
    CALL(IoFreeIrp, IRP_CALL)(other);
    /* Each is marked and freed; one that comes back at an address marked
     * before must have no mark. */
    for (i = 0; i < 64; ++i) {
        given[i] = irp = CALL(IoAllocateIrp, ALLOCATE_IRP)(2, FALSE);
        if (!irp) { ++marked; break; }
        if (CALL(PoGetSystemWake, IRP_ASK)(irp)) ++marked;
        for (j = 0; j < i; ++j) if (given[j] == irp) { ++reused; break; }
        CALL(PoSetSystemWake, IRP_CALL)(irp);
        CALL(IoFreeIrp, IRP_CALL)(irp);
    }
    say("IRPs at an address marked before %lu, with a mark %lu\n", reused, marked);
    check("PoGetSystemWake", marked, (BOOLEAN)(!marked && reused));
}

/* A wait/wake request of the power manager's own making, marked by the
 * driver that completes it. */
static struct { KEVENT Event; ULONG Seen; NTSTATUS Status; } wake;

static VOID NTAPI wakeDone(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state, PVOID context, PIO_STATUS_BLOCK io)
{
    (void)device; (void)state; (void)context;
    wake.Status = io->Status;
    if (minor == IRP_MN_WAIT_WAKE) wake.Seen |= 4;
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&wake.Event, 0, FALSE);
}

static VOID testWakeRequest(PDEVICE_OBJECT pdo)
{
    typedef NTSTATUS (NTAPI *REQUEST)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PVOID, PVOID, PIRP *);
    LARGE_INTEGER limit;
    POWER_STATE state;
    NTSTATUS status;
    state.SystemState = PowerSystemWorking;
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&wake.Event, NotificationEvent, FALSE);
    status = CALL(PoRequestPowerIrp, REQUEST)(pdo, IRP_MN_WAIT_WAKE, state, (PVOID)wakeDone, NULL, NULL);
    limit.QuadPart = -100000000;
    if (status == STATUS_PENDING) status = CALL(KeWaitForSingleObject, WAIT)(&wake.Event, Executive, KernelMode, FALSE, &limit);
    say("wait/wake request %08lx completed %08lx seen %lx\n", status, wake.Status, wake.Seen);
    check("PoSetSystemWake.request", wake.Seen, (BOOLEAN)(status == STATUS_SUCCESS && wake.Status == STATUS_SUCCESS && wake.Seen == 6));
}

/* ------------------------------------------------------------------ events */

typedef struct { USHORT Id; UCHAR Version, Channel, Level, Opcode; USHORT Task; ULONGLONG Keyword; } EVENT_6;
typedef struct { ULONGLONG Pointer; ULONG Size, Reserved; } DATA_6;
static const GUID probeGuid = { 0x5f2e8a31, 0x6b0c, 0x4d57, { 0x92,0x1e,0x3a,0x74,0xc8,0x05,0xd1,0x6f } };

static VOID testEvents(void)
{
    typedef NTSTATUS (NTAPI *REGISTER)(const GUID *, PVOID, PVOID, PULONGLONG);
    typedef NTSTATUS (NTAPI *UNREGISTER)(ULONGLONG);
    typedef NTSTATUS (NTAPI *WRITE)(ULONGLONG, const EVENT_6 *, const GUID *, ULONG, const DATA_6 *);
    static DATA_6 data[129];
    static ULONGLONG many[70];
    static const EVENT_6 event = { 1, 0, 0, 4, 0, 0, 0 };
    WRITE write = CALL(EtwWrite, WRITE);
    ULONGLONG handle = 0, stale;
    ULONG i, value = 42, good = 0;
    KIRQL old;
    NTSTATUS status = CALL(EtwRegister, REGISTER)(&probeGuid, NULL, NULL, &handle);
    check("EtwRegister", status, (BOOLEAN)(status == STATUS_SUCCESS && handle));
    if (status != STATUS_SUCCESS) return;
    for (i = 0; i < 129; ++i) {
        data[i].Pointer = (ULONG_PTR)&value;
        data[i].Size = sizeof(value);
    }
    status = write(handle, &event, NULL, 0, NULL);
    check("EtwWrite.nothing", status, (BOOLEAN)(status == STATUS_SUCCESS));
    status = write(handle, &event, &probeGuid, 128, data);
    check("EtwWrite.128", status, (BOOLEAN)(status == STATUS_SUCCESS));
    KeRaiseIrql(HIGH_LEVEL, &old);
    status = write(handle, &event, NULL, 1, data);
    KeLowerIrql(old);
    check("EtwWrite.high", status, (BOOLEAN)(status == STATUS_SUCCESS));
    status = write(handle, &event, NULL, 129, data);
    say("EtwWrite.129 %08lx\n", status);
    /* The page says invalid parameter; Windows 7 looks at the count only for a provider that is enabled. */
    check("EtwWrite.129", status, (BOOLEAN)(status == STATUS_SUCCESS));
    if (!native) {
        /* More providers than one block of the host's table holds. */
        for (i = 0; i < 70; ++i)
            if (CALL(EtwRegister, REGISTER)(&probeGuid, NULL, NULL, &many[i]) == STATUS_SUCCESS &&
                write(many[i], &event, NULL, 0, NULL) == STATUS_SUCCESS) ++good;
        for (i = 0; i < 70; ++i)
            if (CALL(EtwUnregister, UNREGISTER)(many[i]) == STATUS_SUCCESS) ++good;
        check("EtwWrite.70", good, (BOOLEAN)(good == 140));
    }
    stale = handle;
    status = CALL(EtwUnregister, UNREGISTER)(handle);
    check("EtwUnregister", status, (BOOLEAN)(status == STATUS_SUCCESS));
    if (native) return;                 /* a handle that is no registration may stop Windows */
    status = write(stale, &event, NULL, 0, NULL);
    check("EtwWrite.stale", status, (BOOLEAN)(status == STATUS_INVALID_HANDLE));
    status = write(0, &event, NULL, 0, NULL);
    check("EtwWrite.zero", status, (BOOLEAN)(status == STATUS_INVALID_HANDLE));
}

/* ---------------------------------------------------------- power settings */

typedef NTSTATUS (NTAPI *POWER_CB)(const GUID *, PVOID, ULONG, PVOID);
static struct { ULONG Calls, Bytes, Value[4]; PVOID Thread; KIRQL Irql; BOOLEAN Same; } powerSeen;

static NTSTATUS NTAPI powerChanged(const GUID *setting, PVOID data, ULONG bytes, PVOID context)
{
    ULONG i;
    ++powerSeen.Calls;
    powerSeen.Thread = CALL(KeGetCurrentThread, THREAD)();
    powerSeen.Irql = KeGetCurrentIrql();
    powerSeen.Bytes = bytes;
    powerSeen.Same = (BOOLEAN)(RtlCompareMemory(setting, context, sizeof(GUID)) == sizeof(GUID));
    for (i = 0; i < 4 && (i + 1) * sizeof(ULONG) <= bytes; ++i) powerSeen.Value[i] = ((PULONG)data)[i];
    return STATUS_SUCCESS;
}

static VOID testPower(void)
{
    /* The value of each on a legacy system, in bytes and its first dword. */
    static const struct { PCSTR Name; GUID Setting; ULONG Bytes, Value; } settings[] = {
        { "Power.source", { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6,0xbd,0xff,0x34,0xff,0x51,0x65,0x48 } }, 4, 0 },
        { "Power.away", { 0x98a7f580, 0x01f7, 0x48aa, { 0x9c,0x0f,0x44,0x35,0x2c,0x29,0xe5,0xc0 } }, 0, 0 },
        { "Power.video", { 0x3c0bc021, 0xc8a8, 0x4e07, { 0xa9,0x73,0x6b,0x14,0xcb,0xcb,0x2b,0x7e } }, 4, 0 },
        { "Power.disk", { 0x6738e2c4, 0xe8a5, 0x4a42, { 0xb1,0x6a,0xe0,0x40,0xe7,0x69,0x75,0x6e } }, 4, 0 },
        { "Power.standby", { 0x29f6c1db, 0x86da, 0x48c5, { 0x9f,0xdb,0xf2,0xb6,0x7b,0x1f,0x44,0xda } }, 4, 0 },
        { "Power.hibernate", { 0x9d7815a6, 0x7ee4, 0x497e, { 0x88,0x88,0x51,0x5a,0x05,0xf0,0x23,0x64 } }, 4, 0 },
        { "Power.monitor", { 0x02731015, 0x4510, 0x4526, { 0x99,0xe6,0xe5,0xa1,0x7e,0xbd,0x1a,0xea } }, 4, 1 },
        { "Power.console", { 0x6fe69556, 0x704a, 0x47a0, { 0x8f,0x24,0xc2,0x8d,0x93,0x6f,0xda,0x47 } }, 4, 1 },
        { "Power.battery", { 0xa7ad8041, 0xb45a, 0x4cae, { 0x87,0xa3,0xee,0xcb,0xb4,0x68,0xa9,0xe1 } }, 0, 0 },
        { "Power.personality", { 0x245d8541, 0x3943, 0x4422, { 0xb0,0x25,0x13,0xa7,0x84,0xf6,0x79,0xb7 } }, 16, 0x8c5e7fda },
        { "Power.scheme", { 0x31f9f286, 0x5084, 0x42fe, { 0xb7,0x20,0x2b,0x02,0x64,0x99,0x37,0x63 } }, 16, 0x8c5e7fda },
        { "Power.lid", { 0xba3e0f4d, 0xb817, 0x4094, { 0xa2,0xd1,0xd5,0x63,0x79,0xe6,0xa0,0xf3 } }, 0, 0 },
        { "Power.unknown", { 0x5f2e8a31, 0x6b0c, 0x4d57, { 0x92,0x1e,0x3a,0x74,0xc8,0x05,0xd1,0x6f } }, 0, 0 }
    };
    typedef NTSTATUS (NTAPI *REGISTER)(PDEVICE_OBJECT, const GUID *, POWER_CB, PVOID, PVOID *);
    typedef NTSTATUS (NTAPI *UNREGISTER)(PVOID);
    ULONG i;
    for (i = 0; i < sizeof(settings) / sizeof(settings[0]); ++i) {
        PVOID handle = NULL;
        NTSTATUS status, gone;
        LARGE_INTEGER wait;
        ULONG early;
        RtlZeroMemory(&powerSeen, sizeof(powerSeen));
        status = CALL(PoRegisterPowerSettingCallback, REGISTER)(NULL, &settings[i].Setting, powerChanged,
            (PVOID)&settings[i].Setting, &handle);
        early = powerSeen.Calls;
        wait.QuadPart = -10000000;
        CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &wait);
        gone = handle ? CALL(PoUnregisterPowerSettingCallback, UNREGISTER)(handle) : STATUS_UNSUCCESSFUL;
        say("%s status %08lx calls %lu then %lu other thread %u irql %u bytes %lu value %08lx %08lx %08lx %08lx\n", settings[i].Name, status,
            early, powerSeen.Calls, powerSeen.Thread && powerSeen.Thread != CALL(KeGetCurrentThread, THREAD)(), powerSeen.Irql, powerSeen.Bytes, powerSeen.Value[0], powerSeen.Value[1], powerSeen.Value[2], powerSeen.Value[3]);
        check(settings[i].Name, status, (BOOLEAN)(status == STATUS_SUCCESS && gone == STATUS_SUCCESS && (native ||
            (powerSeen.Calls == (ULONG)(settings[i].Bytes != 0) && powerSeen.Bytes == settings[i].Bytes &&
             powerSeen.Value[0] == settings[i].Value && (powerSeen.Same || !settings[i].Bytes)))));
    }
}

/* -------------------------------------------------------------- interrupts */

typedef struct {
    ULONG Version;
    PDEVICE_OBJECT Pdo;
    PVOID *Object;
    PVOID Routine, Context;
    PKSPIN_LOCK Lock;
    KIRQL Synchronize;
    BOOLEAN Floating, Share;
    union { PVOID Fallback; ULONG Vector; } u;
    KIRQL Irql;
    ULONG Mode;
    KAFFINITY Mask;
    USHORT Group;
} CONNECT_6;
typedef struct { ULONG Version; PVOID Object; } DISCONNECT_6;
typedef NTSTATUS (NTAPI *CONNECT)(CONNECT_6 *);

/* QEMU's "edu" device: its interrupt status, raise and acknowledge registers. */
static PUCHAR registers;
static volatile ULONG interrupts[4];    /* one count for each connection */

static BOOLEAN NTAPI lineRoutine(PKINTERRUPT interrupt, PVOID context)
{
    ULONG status = READ_REGISTER_ULONG((PULONG)(registers + 0x24));
    (void)interrupt;
    if (!status) return FALSE;
    WRITE_REGISTER_ULONG((PULONG)(registers + 0x64), status);
    ++*(volatile ULONG *)context;
    return TRUE;
}

static BOOLEAN NTAPI messageRoutine(PKINTERRUPT interrupt, PVOID context, ULONG message)
{
    (void)interrupt; (void)context; (void)message;
    return FALSE;
}

static VOID testRefusals(void)
{
    static const ULONG versions[] = { 0, 9 };
    CONNECT_6 p;
    PVOID object = NULL;
    NTSTATUS status;
    ULONG i;
    for (i = 0; i < 2; ++i) {
        RtlZeroMemory(&p, sizeof(p));
        p.Version = versions[i];
        status = CALL(IoConnectInterruptEx, CONNECT)(&p);
        say("connect version %lu status %08lx then version %lu\n", versions[i], status, p.Version);
        check("IoConnectInterruptEx.version", status, (BOOLEAN)(status == STATUS_NOT_SUPPORTED && p.Version == 3));
    }
    RtlZeroMemory(&p, sizeof(p));
    p.Version = 1;                      /* CONNECT_FULLY_SPECIFIED, no processor */
    p.Object = &object;
    p.Routine = (PVOID)lineRoutine;
    p.u.Vector = 0x33;
    p.Irql = p.Synchronize = 5;
    p.Mode = LevelSensitive;
    p.Share = TRUE;
    status = CALL(IoConnectInterruptEx, CONNECT)(&p);
    say("connect no processor status %08lx then version %lu object %u\n", status, p.Version, object != NULL);
    if (native) return;                 /* Windows may follow the device pointer unchecked */
    RtlZeroMemory(&p, sizeof(p));
    p.Version = 2;                      /* CONNECT_LINE_BASED, no device */
    p.Object = &object;
    p.Routine = (PVOID)lineRoutine;
    status = CALL(IoConnectInterruptEx, CONNECT)(&p);
    say("connect no device status %08lx then version %lu\n", status, p.Version);
    check("IoConnectInterruptEx.device", status, (BOOLEAN)(status == STATUS_INVALID_PARAMETER));
}

static VOID testLine(PDEVICE_OBJECT pdo, PCM_RESOURCE_LIST translated)
{
    PCM_PARTIAL_RESOURCE_LIST list = translated ? &translated->List[0].PartialResourceList : NULL;
    CONNECT_6 p;
    DISCONNECT_6 gone;
    PVOID object = NULL;
    LARGE_INTEGER wait;
    NTSTATUS status;
    ULONG i, pass;
    PHYSICAL_ADDRESS memory;
    ULONG bytes = 0, vector = 0;
    KIRQL irql = 0;
    KAFFINITY mask = 0;

    memory.QuadPart = 0;
    for (i = 0; list && i < list->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &list->PartialDescriptors[i];
        if (d->Type == CmResourceTypeMemory && !bytes) { memory = d->u.Memory.Start; bytes = d->u.Memory.Length; }
        if (d->Type == CmResourceTypeInterrupt) {
            vector = d->u.Interrupt.Vector; irql = (KIRQL)d->u.Interrupt.Level; mask = d->u.Interrupt.Affinity;
        }
    }
    check("resources", vector, (BOOLEAN)(bytes && vector));
    if (!bytes || !vector) return;
    registers = CALL(MmMapIoSpace, PVOID (NTAPI *)(PHYSICAL_ADDRESS, ULONG, MEMORY_CACHING_TYPE))(memory, PAGE_SIZE, MmNonCached);
    check("registers", registers ? READ_REGISTER_ULONG((PULONG)registers) : 0,
          (BOOLEAN)(registers && (READ_REGISTER_ULONG((PULONG)registers) & 0xff) == 0xed));
    if (!registers) return;

    RtlZeroMemory(&p, sizeof(p));
    p.Version = 3;                      /* messages wanted, no routine for a line */
    p.Pdo = pdo;
    p.Object = &object;
    p.Routine = (PVOID)messageRoutine;
    status = CALL(IoConnectInterruptEx, CONNECT)(&p);
    check("IoConnectInterruptEx.message", status, (BOOLEAN)(status == STATUS_NOT_FOUND_ && p.Version == 3 && !object));

    /* By line, by message with a line routine, fully specified, and by line
     * again. The line is shared, and a connection left from an earlier pass
     * comes first on it: it would take the interrupt, count it as its own
     * and leave the count of this pass at 0. */
    for (pass = 0; pass < 4; ++pass) {
        static const PCSTR names[] = { "IoConnectInterruptEx.line", "IoConnectInterruptEx.fallback", "IoConnectInterruptEx.full", "IoConnectInterruptEx.again" };
        RtlZeroMemory(&p, sizeof(p));
        object = NULL;
        p.Version = pass == 1 ? 3 : pass == 2 ? 1 : 2;
        p.Pdo = pdo;
        p.Object = &object;
        p.Context = (PVOID)&interrupts[pass];
        p.Routine = pass == 1 ? (PVOID)messageRoutine : (PVOID)lineRoutine;
        if (pass == 1) p.u.Fallback = (PVOID)lineRoutine;
        if (pass == 2) {
            p.Share = TRUE;
            p.u.Vector = vector;
            p.Irql = p.Synchronize = irql;
            p.Mode = LevelSensitive;
            status = CALL(IoConnectInterruptEx, CONNECT)(&p);
            check("IoConnectInterruptEx.mask", status, (BOOLEAN)(status == STATUS_INVALID_PARAMETER && !object));
            p.Mask = mask;
        }
        status = CALL(IoConnectInterruptEx, CONNECT)(&p);
        if (NT_SUCCESS(status)) {
            WRITE_REGISTER_ULONG((PULONG)(registers + 0x60), 1);
            wait.QuadPart = -5000000;
            CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &wait);
        }
        say("%s status %08lx version %lu interrupts %lu\n", names[pass], status, p.Version, interrupts[pass]);
        check(names[pass], status, (BOOLEAN)(status == STATUS_SUCCESS && object &&
            p.Version == (pass == 2 ? 1UL : 2UL) && interrupts[pass] == 1));
        if (!NT_SUCCESS(status)) continue;
        gone.Version = p.Version;
        gone.Object = object;
        CALL(IoDisconnectInterruptEx, VOID (NTAPI *)(DISCONNECT_6 *))(&gone);
    }
    /* No connection is left for this one: every count stays as it was. */
    WRITE_REGISTER_ULONG((PULONG)(registers + 0x60), 1);
    wait.QuadPart = -1000000;
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE, &wait);
    say("after the last disconnect the device asks with %lx\n", READ_REGISTER_ULONG((PULONG)(registers + 0x24)));
    check("IoDisconnectInterruptEx.last", READ_REGISTER_ULONG((PULONG)(registers + 0x24)),
          (BOOLEAN)(READ_REGISTER_ULONG((PULONG)(registers + 0x24)) == 1));
    WRITE_REGISTER_ULONG((PULONG)(registers + 0x64), 1);
    for (i = 0, pass = 0; pass < 4; ++pass) i |= interrupts[pass] << (8 * pass);
    check("IoDisconnectInterruptEx", i, (BOOLEAN)(i == 0x01010101UL));
    CALL(MmUnmapIoSpace, VOID (NTAPI *)(PVOID, ULONG))(registers, PAGE_SIZE);
}

/* ------------------------------------------------------- random and version */

static VOID testRandom(void)
{
    typedef ULONG (NTAPI *RANDOM)(PULONG);
    static ULONG third[3];
    ULONG seed = 1, again = 1, i, value, last = 0, outside = 0, same = 0, unmoved = 0, before;
    for (i = 0; i < 30000; ++i) {
        before = seed;
        value = CALL(RtlRandomEx, RANDOM)(&seed);
        if (value > 0x7ffffffeUL) ++outside;
        else ++third[value / 0x2aaaaaabUL];
        if (i && value == last) ++same;
        if (seed == before) ++unmoved;
        last = value;
    }
    value = CALL(RtlRandomEx, RANDOM)(&again);
    say("random thirds %lu %lu %lu outside %lu repeated %lu seed kept %lu\n", third[0], third[1], third[2], outside, same, unmoved);
    check("RtlRandomEx", value, (BOOLEAN)(!outside && same < 10 && unmoved < 10 &&
        third[0] > 9000 && third[1] > 9000 && third[2] > 9000));
}

static VOID testVersion(void)
{
    /* NTDDI values of sdkddkver.h, and what Windows 7 answers. */
    static const struct { ULONG Version; UCHAR Ddi, Pack; } rows[] = {
        { 0x05000000, 1, 0 }, { 0x05010000, 1, 0 }, { 0x05020000, 1, 0 }, { 0x06000000, 1, 0 },
        { 0x06010000, 1, 1 }, { 0x06020000, 0, 0 },
        { 0x05000400, 0, 0 }, { 0x05010200, 0, 0 }, { 0x05010300, 0, 0 }, { 0x05020200, 0, 0 },
        { 0x06000100, 0, 0 }, { 0x06000200, 0, 0 }, { 0x06010100, 0, 0 }, { 0x06010001, 0, 1 }
    };
    typedef BOOLEAN (NTAPI *DDI)(ULONG);
    typedef BOOLEAN (NTAPI *WDM)(UCHAR, UCHAR);
    ULONG i, minor, wdm = 0;
    for (i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        ULONG ddi = CALL(RtlIsNtDdiVersionAvailable, DDI)(rows[i].Version) != 0;
        ULONG pack = CALL(RtlIsServicePackVersionInstalled, DDI)(rows[i].Version) != 0;
        say("version %08lx ddi %lu pack %lu\n", rows[i].Version, ddi, pack);
        check("RtlIsNtDdiVersionAvailable", rows[i].Version, (BOOLEAN)(ddi == rows[i].Ddi));
        check("RtlIsServicePackVersionInstalled", rows[i].Version, (BOOLEAN)(pack == rows[i].Pack));
    }
    for (minor = 0; minor < 4; ++minor)
        if (CALL(IoIsWdmVersionAvailable, WDM)(6, (UCHAR)minor)) wdm |= 1UL << minor;
    say("IoIsWdmVersionAvailable(6, 0 to 3) mask %lx\n", wdm);
}

/* ------------------------------------------------------------------- driver */

static VOID saveText(void)
{
    static WCHAR path[] = L"\\??\\C:\\WK6USE.TXT";
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    HANDLE file;
    name.Buffer = path;
    name.Length = (USHORT)(sizeof(path) - sizeof(WCHAR));
    name.MaximumLength = sizeof(path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | 0x200, NULL, NULL);
    if (!NT_SUCCESS(CALL(ZwCreateFile, CREATE_FILE)(&file, GENERIC_WRITE | SYNCHRONIZE, &attributes, &io, NULL,
            FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) return;
    CALL(ZwWriteFile, NTSTATUS (NTAPI *)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG,
        PLARGE_INTEGER, PULONG))(file, NULL, NULL, NULL, &io, text, used, NULL, NULL);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(file);
}

static VOID finish(void)
{
    say("%lu checks, %lu failed\n", checks, failed);
    if (native) saveText();
}

static PDEVICE_OBJECT physical, next;
static BOOLEAN tested;

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    CALL(PoStartNextPowerIrp, IRP_CALL)(irp);
    if (IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_WAIT_WAKE) {
        if (CALL(PoGetSystemWake, IRP_ASK)(irp)) wake.Seen |= 1;
        CALL(PoSetSystemWake, IRP_CALL)(irp);
        if (CALL(PoGetSystemWake, IRP_ASK)(irp)) wake.Seen |= 2;
        irp->IoStatus.Status = STATUS_SUCCESS;
        CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return CALL(PoCallDriver, NTSTATUS (NTAPI *)(PDEVICE_OBJECT, PIRP))(next, irp);
}

static NTSTATUS NTAPI started(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))((PKEVENT)context, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    UCHAR minor = stack->MinorFunction;
    NTSTATUS status;
    if (minor == IRP_MN_START_DEVICE) {
        /* The bus starts the device first. */
        KEVENT done;
        CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, started, &done, TRUE, TRUE, TRUE);
        status = IoCallDriver(next, irp);
        if (status == STATUS_PENDING) {
            CALL(KeWaitForSingleObject, WAIT)(&done, Executive, KernelMode, FALSE, NULL);
            status = irp->IoStatus.Status;
        }
        if (NT_SUCCESS(status) && !tested) {
            tested = TRUE;
            testLine(physical, stack->Parameters.StartDevice.AllocatedResourcesTranslated);
            testWakeRequest(physical);
            finish();
        }
        irp->IoStatus.Status = status;
        CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
        return status;
    }
    if (minor == IRP_MN_REMOVE_DEVICE) irp->IoStatus.Status = STATUS_SUCCESS;
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(next, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(next);
        CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
    }
    return status;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    NTSTATUS status;
    if (physical) return STATUS_NO_SUCH_DEVICE;
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE,
        ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    physical = pdo;
    next = IoAttachDeviceToDeviceStack(device, pdo);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return next ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    WK_XP_VERSION_EX extended;
    WK_XP_VERSION *version = &extended.Basic;
    (void)registry;
    RtlZeroMemory(&extended, sizeof(extended));
    version->Size = sizeof(extended);
    CALL(RtlGetVersion, NTSTATUS (NTAPI *)(WK_XP_VERSION *))(version);
    native = (BOOLEAN)(version->Major >= 6);
    say("system %lu.%lu build %lu service pack %u, %s\n", version->Major, version->Minor, version->Build,
        extended.ServicePackMajor, native ? "its own names" : "hosted");
    driver->MajorFunction[IRP_MJ_CREATE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatch;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverUnload = unload;
    driver->DriverExtension->AddDevice = addDevice;
    testDefer(driver);
    testDpc();
    testTarget();
    testRegions();
    testMutex();
    testWake();
    testEvents();
    testPower();
    testRefusals();
    testRandom();
    testVersion();
    if (native) finish();
    if (stay) driver->DriverUnload = NULL;
    return STATUS_SUCCESS;
}
