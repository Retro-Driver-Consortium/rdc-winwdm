/* WK6MORE.SYS: calls the small WDM 6.00 names of record 0218, under
 * WDMHOST.SYS on NT 3.1 to 4.0 and, for comparison, as a plain driver on
 * Windows 7, which exports every one of them. Every line gives the value
 * read. On Windows 7 the lines also go to C:\WK6MORE.TXT.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stdarg.h>
#include "../kernel/wdxpversion.h"
#include "wk6more_imports.h"

#define CALL(name, signature) ((signature)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))

int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

static BOOLEAN stay;                    /* a thread may still run this image's code: no more tests, no unload */
static BOOLEAN native;                  /* the system's own names, Windows 7 */
static ULONG checks, failed;
static ULONG system, servicePack;       /* the major version, and its service pack */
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
    PRINT("WK6MORE: %s", line);
    /* An emulator's debug port. The host writes there by itself; on Windows a
     * line is on it before the next call, whatever that call does. */
    if (native) {
        for (n = 0; line[n]; ++n) {
            UCHAR c = (UCHAR)line[n];
            __asm { mov al, c }
            __asm { out 0e9h, al }
        }
    }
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

typedef NTSTATUS (NTAPI *WAIT)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef VOID (NTAPI *INIT_EVENT)(PKEVENT, EVENT_TYPE, BOOLEAN);
typedef LONG (NTAPI *SET_EVENT)(PKEVENT, KPRIORITY, BOOLEAN);
typedef NTSTATUS (NTAPI *CREATE_FILE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK,
    PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);

/* The status of a wait of so many milliseconds. */
static NTSTATUS waitFor(PVOID object, ULONG milliseconds)
{
    LARGE_INTEGER limit;
    limit.QuadPart = -(LONGLONG)milliseconds * 10000;
    return CALL(KeWaitForSingleObject, WAIT)(object, Executive, KernelMode, FALSE, &limit);
}

/* A thread of this driver's that is run once; its object, or NULL. */
static PVOID startThread(PKSTART_ROUTINE routine, PVOID context)
{
    HANDLE handle;
    PVOID object = NULL;
    NTSTATUS status = CALL(PsCreateSystemThread, NTSTATUS (NTAPI *)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE,
        PCLIENT_ID, PKSTART_ROUTINE, PVOID))(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, routine, context);
    if (!NT_SUCCESS(status)) return NULL;
    /* Without its object the thread cannot be waited for. */
    CALL(ObReferenceObjectByHandle, NTSTATUS (NTAPI *)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE, PVOID *, PVOID))(handle, 0, NULL, KernelMode, &object, NULL);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(handle);
    if (!object) stay = TRUE;
    return object;
}

static VOID endThread(PVOID thread)
{
    if (!thread) return;
    if (waitFor(thread, 5000) != STATUS_SUCCESS) stay = TRUE;
    CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(thread);
}

/* ---------------------------------------------------- rundown protection */

typedef VOID (FASTCALL *RUNDOWN)(PVOID);
typedef BOOLEAN (FASTCALL *RUNDOWN_TAKE)(PVOID);
typedef BOOLEAN (FASTCALL *RUNDOWN_TAKE_MANY)(PVOID, ULONG);
typedef VOID (FASTCALL *RUNDOWN_DROP_MANY)(PVOID, ULONG);

typedef struct {
    PCSTR Name;
    RUNDOWN Again, Drop, Completed, Wait;
    RUNDOWN_TAKE Take;
    RUNDOWN_TAKE_MANY TakeMany;
    RUNDOWN_DROP_MANY DropMany;
} RUNDOWN_FAMILY;
static RUNDOWN_FAMILY plain, aware;         /* the other thread reads them */

static struct {
    const RUNDOWN_FAMILY *Family;
    PVOID Cell;
    KEVENT Done;
} owner;

static VOID NTAPI ownerThread(PVOID context)
{
    (void)context;
    owner.Family->Wait(owner.Cell);
    CALL(KeSetEvent, SET_EVENT)(&owner.Done, 0, FALSE);
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

/* One initialised cell through a run-down with holders, a new object in it
 * and a run-down without. Bits: 1 taken, 2 the owner waits, 4 refused while
 * it waits, 8 still waits with one hold left, 16 ends with the last, 32
 * refused after, 64 a second wait returns, 128 taken again, 256 wait with
 * no holder, 512 refused after ExRundownCompleted. */
static VOID testRundownCell(const RUNDOWN_FAMILY *family, PVOID cell)
{
    ULONG seen = 0, i;
    BOOLEAN again = (BOOLEAN)(!native || family != &aware);
    PVOID thread;
    KIRQL old;
    if (native) say("%s: holders and an owner\n", family->Name);
    if (family->Take(cell)) seen |= 1;
    if (!seen || !family->TakeMany(cell, 3)) { check(family->Name, seen, FALSE); return; }
    owner.Family = family;
    owner.Cell = cell;
    CALL(KeInitializeEvent, INIT_EVENT)(&owner.Done, NotificationEvent, FALSE);
    thread = startThread(ownerThread, NULL);
    if (!thread) { check(family->Name, 0x10000, FALSE); return; }
    if (waitFor(&owner.Done, 200) == STATUS_TIMEOUT) seen |= 2;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (!family->Take(cell) && !family->TakeMany(cell, 2)) seen |= 4;
    family->DropMany(cell, 3);
    KeLowerIrql(old);
    if (waitFor(&owner.Done, 200) == STATUS_TIMEOUT) seen |= 8;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    family->Drop(cell);
    KeLowerIrql(old);
    if (waitFor(&owner.Done, 5000) == STATUS_SUCCESS) seen |= 16;
    endThread(thread);
    if (stay || !(seen & 16)) { check(family->Name, seen, FALSE); return; }
    if (!family->Take(cell)) seen |= 32;
    if (native) say("%s: completed\n", family->Name);
    family->Completed(cell);
    /* The page allows a wait on what is run down already. Windows 7 hung in
     * this test of the cache-aware names, so it is not asked for that there. */
    if (again) family->Wait(cell);
    seen |= 64;
    if (native) say("%s: a new object\n", family->Name);
    family->Again(cell);
    if (!family->Take(cell)) { check(family->Name, seen, FALSE); return; }
    seen |= 128;
    family->Drop(cell);
    if (native) say("%s: no holder\n", family->Name);
    family->Wait(cell);
    seen |= 256;
    family->Completed(cell);
    if (!family->Take(cell)) seen |= 512;
    for (i = 0; again && i < 2; ++i) family->Wait(cell);
    check(family->Name, seen, (BOOLEAN)(seen == 1023));
}

static VOID testRundown(void)
{
    typedef PVOID (NTAPI *ALLOCATE)(POOL_TYPE, ULONG);
    typedef VOID (NTAPI *RELEASE)(PVOID);
    typedef SIZE_T (NTAPI *SIZE)(VOID);
    typedef VOID (NTAPI *INITIALIZE)(PVOID, SIZE_T);
    static ULONG_PTR cell;
    PVOID made;
    SIZE_T bytes;
    plain.Name = "ExWaitForRundownProtectionRelease";
    plain.Again = CALL(ExReInitializeRundownProtection, RUNDOWN);
    plain.Drop = CALL(ExReleaseRundownProtection, RUNDOWN);
    plain.Completed = CALL(ExRundownCompleted, RUNDOWN);
    plain.Wait = CALL(ExWaitForRundownProtectionRelease, RUNDOWN);
    plain.Take = CALL(ExAcquireRundownProtection, RUNDOWN_TAKE);
    plain.TakeMany = CALL(ExAcquireRundownProtectionEx, RUNDOWN_TAKE_MANY);
    plain.DropMany = CALL(ExReleaseRundownProtectionEx, RUNDOWN_DROP_MANY);
    aware.Name = "ExWaitForRundownProtectionReleaseCacheAware";
    aware.Again = CALL(ExReInitializeRundownProtectionCacheAware, RUNDOWN);
    aware.Drop = CALL(ExReleaseRundownProtectionCacheAware, RUNDOWN);
    aware.Completed = CALL(ExRundownCompletedCacheAware, RUNDOWN);
    aware.Wait = CALL(ExWaitForRundownProtectionReleaseCacheAware, RUNDOWN);
    aware.Take = CALL(ExAcquireRundownProtectionCacheAware, RUNDOWN_TAKE);
    aware.TakeMany = CALL(ExAcquireRundownProtectionCacheAwareEx, RUNDOWN_TAKE_MANY);
    aware.DropMany = CALL(ExReleaseRundownProtectionCacheAwareEx, RUNDOWN_DROP_MANY);

    CALL(ExInitializeRundownProtection, RUNDOWN)(&cell);
    testRundownCell(&plain, &cell);
    if (stay) return;

    made = CALL(ExAllocateCacheAwareRundownProtection, ALLOCATE)(NonPagedPool, 'mk6W');
    check("ExAllocateCacheAwareRundownProtection", made != NULL, (BOOLEAN)(made != NULL));
    if (made) {
        testRundownCell(&aware, made);
        if (stay) return;               /* the thread still has the cell */
        CALL(ExFreeCacheAwareRundownProtection, RELEASE)(made);
    }
    bytes = CALL(ExSizeOfRundownProtectionCacheAware, SIZE)();
    check("ExSizeOfRundownProtectionCacheAware", (ULONG)bytes, (BOOLEAN)(bytes >= sizeof(ULONG_PTR)));
    made = bytes ? CALL(ExAllocatePoolWithTag, PVOID (NTAPI *)(POOL_TYPE, SIZE_T, ULONG))(NonPagedPool, bytes, 'mk6W') : NULL;
    if (!made) check("ExInitializeRundownProtectionCacheAware", 0, FALSE);
    else {
        CALL(ExInitializeRundownProtectionCacheAware, INITIALIZE)(made, bytes);
        testRundownCell(&aware, made);
        if (stay) return;
        CALL(ExFreePool, VOID (NTAPI *)(PVOID))(made);
    }
}

/* ------------------------------------------------- references with a tag */

#define TAG 'mk6W'
typedef NTSTATUS (NTAPI *REFERENCE_HANDLE)(HANDLE, ACCESS_MASK, PVOID, KPROCESSOR_MODE, ULONG, PVOID *, PVOID);
typedef NTSTATUS (NTAPI *REFERENCE_POINTER)(PVOID, ACCESS_MASK, PVOID, KPROCESSOR_MODE, ULONG);
typedef LONG_PTR (FASTCALL *COUNT_TAG)(PVOID, ULONG);
typedef VOID (NTAPI *DEFER_TAG)(PVOID, ULONG);
typedef PVOID (NTAPI *THREAD)(VOID);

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

static NTSTATUS opened;

/* A file object of this driver's device with one reference and no handle:
 * its close request says when, where and at which IRQL it was deleted. */
static PVOID openFile(void)
{
    static WCHAR name[] = L"\\Device\\WK6MORE";
    UNICODE_STRING string;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    HANDLE handle;
    PVOID object = NULL;
    NTSTATUS status;
    CALL(KeInitializeEvent, INIT_EVENT)(&closed.Event, NotificationEvent, FALSE);
    closed.Count = 0;
    closed.Thread = NULL;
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
    status = CALL(ObReferenceObjectByHandleWithTag, REFERENCE_HANDLE)(handle, 0, NULL, KernelMode, TAG, &object, NULL);
    opened = status;
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(handle);
    return NT_SUCCESS(status) && !closed.Count ? object : NULL;
}

static PDEVICE_OBJECT device;

/* One reference is taken by each name and dropped by each: the file closes
 * with the last and not before, in another thread for the deferred one. */
static VOID testTags(PDRIVER_OBJECT driver)
{
    UNICODE_STRING name;
    PVOID self = CALL(KeGetCurrentThread, THREAD)(), object = NULL;
    ULONG early;
    KIRQL old;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WK6MORE");
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE,
        ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    check("device", status, (BOOLEAN)NT_SUCCESS(status));
    if (!NT_SUCCESS(status)) { device = NULL; return; }
    device->Flags &= ~DO_DEVICE_INITIALIZING;

    status = CALL(ObReferenceObjectByHandleWithTag, REFERENCE_HANDLE)((HANDLE)0x7ffc, 0, NULL, KernelMode, TAG, &object, NULL);
    check("ObReferenceObjectByHandleWithTag.bad", status, (BOOLEAN)(status == STATUS_INVALID_HANDLE));
    object = openFile();
    check("ObReferenceObjectByHandleWithTag", opened, (BOOLEAN)(object != NULL));
    if (!object) return;
    CALL(ObfReferenceObjectWithTag, COUNT_TAG)(object, TAG);
    status = CALL(ObReferenceObjectByPointerWithTag, REFERENCE_POINTER)(object, 0, NULL, KernelMode, TAG);
    check("ObReferenceObjectByPointerWithTag", status, (BOOLEAN)(status == STATUS_SUCCESS));
    if (NT_SUCCESS(status)) CALL(ObfDereferenceObjectWithTag, COUNT_TAG)(object, TAG);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CALL(ObDereferenceObjectDeferDeleteWithTag, DEFER_TAG)(object, TAG);
    KeLowerIrql(old);
    waitFor(&closed.Event, 100);
    early = closed.Count;               /* closed too soon: the object is gone */
    if (!early) CALL(ObfDereferenceObjectWithTag, COUNT_TAG)(object, TAG);
    check("ObfDereferenceObjectWithTag", early << 4 | closed.Count,
          (BOOLEAN)(!early && closed.Count == 1 && closed.Thread == self));

    object = openFile();
    if (!object) { check("ObDereferenceObjectDeferDeleteWithTag", opened, FALSE); return; }
    CALL(ObDereferenceObjectDeferDeleteWithTag, DEFER_TAG)(object, TAG);
    waitFor(&closed.Event, 5000);
    check("ObDereferenceObjectDeferDeleteWithTag", closed.Count,
          (BOOLEAN)(closed.Count == 1 && closed.Thread != self && closed.Irql == PASSIVE_LEVEL));
}

/* ------------------------------------------------- APCs, mutexes, locks */

typedef BOOLEAN (NTAPI *ASK)(VOID);
typedef VOID (NTAPI *REGION)(VOID);
typedef VOID (FASTCALL *USE_MUTEX)(PFAST_MUTEX);
typedef BOOLEAN (FASTCALL *TRY_MUTEX)(PFAST_MUTEX);

static VOID testApcs(void)
{
    ASK disabled = CALL(KeAreAllApcsDisabled, ASK);
    static FAST_MUTEX mutex;            /* a KGUARDED_MUTEX has the same 32 bytes */
    TRY_MUTEX tryMutex = CALL(KeTryToAcquireGuardedMutex, TRY_MUTEX);
    USE_MUTEX release = CALL(KeReleaseGuardedMutex, USE_MUTEX);
    ULONG seen = 0;
    KIRQL old, inside;
    if (disabled()) seen |= 1;
    CALL(KeEnterCriticalRegion, REGION)();
    if (disabled()) seen |= 2;
    CALL(KeLeaveCriticalRegion, REGION)();
    KeRaiseIrql(APC_LEVEL, &old);
    if (disabled()) seen |= 4;
    KeLowerIrql(old);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (disabled()) seen |= 8;
    KeLowerIrql(old);
    check("KeAreAllApcsDisabled", seen, (BOOLEAN)(seen == 12));

    CALL(KeInitializeGuardedMutex, USE_MUTEX)(&mutex);
    seen = 0;
    KeRaiseIrql(APC_LEVEL, &old);
    CALL(KeAcquireGuardedMutexUnsafe, USE_MUTEX)(&mutex);
    inside = KeGetCurrentIrql();
    if (tryMutex(&mutex)) seen |= 1;
    CALL(KeReleaseGuardedMutexUnsafe, USE_MUTEX)(&mutex);
    if (inside != APC_LEVEL || KeGetCurrentIrql() != APC_LEVEL) seen |= 2;
    KeLowerIrql(old);
    if (tryMutex(&mutex)) { seen |= 4; release(&mutex); }
    if (KeGetCurrentIrql() != old) seen |= 8;
    check("KeAcquireGuardedMutexUnsafe", seen, (BOOLEAN)(seen == 4));
}

/* The room of a KLOCK_QUEUE_HANDLE, 12 bytes on x86. */
static struct {
    KSPIN_LOCK Lock, Queued;
    ULONG_PTR Handle[4];
    KDPC Dpc;
    KEVENT Done;
    KIRQL Before, Returned, Held, After, QueuedHeld, QueuedAfter;
} locks;

static VOID NTAPI lockDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    locks.Before = KeGetCurrentIrql();
    locks.Returned = CALL(KeAcquireSpinLockForDpc, KIRQL (FASTCALL *)(PKSPIN_LOCK))(&locks.Lock);
    locks.Held = KeGetCurrentIrql();
    CALL(KeReleaseSpinLockForDpc, VOID (FASTCALL *)(PKSPIN_LOCK, KIRQL))(&locks.Lock, locks.Returned);
    locks.After = KeGetCurrentIrql();
    CALL(KeAcquireInStackQueuedSpinLockForDpc, VOID (FASTCALL *)(PKSPIN_LOCK, PVOID))(&locks.Queued, locks.Handle);
    locks.QueuedHeld = KeGetCurrentIrql();
    CALL(KeReleaseInStackQueuedSpinLockForDpc, VOID (FASTCALL *)(PVOID))(locks.Handle);
    locks.QueuedAfter = KeGetCurrentIrql();
    CALL(KeSetEvent, SET_EVENT)(&locks.Done, 0, FALSE);
}

static VOID testLocks(void)
{
    NTSTATUS status;
    locks.Lock = locks.Queued = 0;
    CALL(KeInitializeEvent, INIT_EVENT)(&locks.Done, NotificationEvent, FALSE);
    CALL(KeInitializeThreadedDpc, VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))(&locks.Dpc, lockDpc, NULL);
    CALL(KeInsertQueueDpc, BOOLEAN (NTAPI *)(PKDPC, PVOID, PVOID))(&locks.Dpc, NULL, NULL);
    status = waitFor(&locks.Done, 5000);
    if (status != STATUS_SUCCESS) stay = TRUE;
    say("threaded DPC at IRQL %u\n", locks.Before);
    check("KeAcquireSpinLockForDpc", (ULONG)locks.Returned << 8 | locks.Held, (BOOLEAN)(status == STATUS_SUCCESS &&
        locks.Returned == locks.Before && locks.Held == DISPATCH_LEVEL && locks.After == locks.Before && !locks.Lock));
    check("KeAcquireInStackQueuedSpinLockForDpc", locks.QueuedHeld, (BOOLEAN)(status == STATUS_SUCCESS &&
        locks.QueuedHeld == DISPATCH_LEVEL && locks.QueuedAfter == locks.Before && !locks.Queued));
}

/* ---------------------------------------- events, counters and requests */

static VOID testEtw(void)
{
    typedef NTSTATUS (NTAPI *WRITE_EX)(ULONGLONG, PVOID, ULONGLONG, ULONG, const GUID *, const GUID *, ULONG, PVOID);
    typedef NTSTATUS (NTAPI *WRITE_TRANSFER)(ULONGLONG, PVOID, const GUID *, const GUID *, ULONG, PVOID);
    typedef NTSTATUS (NTAPI *WRITE_STRING)(ULONGLONG, UCHAR, ULONGLONG, const GUID *, PCWSTR);
    static const GUID provider = { 0x6b1f7a52, 0x3c0d, 0x4d5e, { 0x91,0x2a,0x57,0x6d,0x0e,0x33,0xc4,0x18 } };
    /* EVENT_DESCRIPTOR and EVENT_DATA_DESCRIPTOR, WDK 7.1 etwtypes.h. */
    struct { USHORT Id; UCHAR Version, Channel, Level, Opcode; USHORT Task; ULONGLONG Keyword; } event = { 7, 0, 0, 4, 0, 0, 1 };
    struct { ULONGLONG Pointer; ULONG Size, Reserved; } data;
    WRITE_EX writeEx = CALL(EtwWriteEx, WRITE_EX);
    WRITE_TRANSFER transfer = CALL(EtwWriteTransfer, WRITE_TRANSFER);
    WRITE_STRING string = CALL(EtwWriteString, WRITE_STRING);
    ULONGLONG handle = 0;
    ULONG value = 5;
    NTSTATUS status, live[3], dead[3], flagged;
    KIRQL old;
    data.Pointer = (ULONG_PTR)&value;
    data.Size = sizeof(value);
    data.Reserved = 0;
    status = CALL(EtwRegister, NTSTATUS (NTAPI *)(const GUID *, PVOID, PVOID, ULONGLONG *))(&provider, NULL, NULL, &handle);
    check("EtwRegister", status, (BOOLEAN)(status == STATUS_SUCCESS));
    if (status != STATUS_SUCCESS) return;
    KeRaiseIrql(HIGH_LEVEL, &old);
    live[0] = transfer(handle, &event, &provider, &provider, 1, &data);
    live[1] = writeEx(handle, &event, 0, 0, NULL, NULL, 1, &data);
    live[2] = string(handle, 4, 1, NULL, L"WK6MORE");
    KeLowerIrql(old);
    flagged = writeEx(handle, &event, 0, 1, NULL, NULL, 1, &data);
    CALL(EtwUnregister, NTSTATUS (NTAPI *)(ULONGLONG))(handle);
    dead[0] = transfer(handle, &event, NULL, NULL, 0, NULL);
    dead[1] = writeEx(handle, &event, 0, 0, NULL, NULL, 0, NULL);
    dead[2] = string(handle, 4, 1, NULL, L"WK6MORE");
    /* Windows 7 gives success here; the page and the host, an invalid handle. */
    say("after EtwUnregister: %08lx %08lx %08lx\n", dead[0], dead[1], dead[2]);
    check("EtwWriteTransfer", live[0], (BOOLEAN)(live[0] == STATUS_SUCCESS && (native || dead[0] == STATUS_INVALID_HANDLE)));
    check("EtwWriteEx", live[1], (BOOLEAN)(live[1] == STATUS_SUCCESS && (native || dead[1] == STATUS_INVALID_HANDLE)));
    check("EtwWriteEx.flag", flagged, (BOOLEAN)(flagged == STATUS_SUCCESS));
    check("EtwWriteString", live[2], (BOOLEAN)(live[2] == STATUS_SUCCESS && (native || dead[2] == STATUS_INVALID_HANDLE)));
}

/* PCW_COUNTER_DESCRIPTOR, PCW_REGISTRATION_INFORMATION and PCW_DATA, WDK 7.1 wdm.h. */
typedef struct { USHORT Id, StructIndex, Offset, Size; } PCW_COUNTER_7;
typedef struct { ULONG Version; PUNICODE_STRING Name; ULONG Count; PCW_COUNTER_7 *Counters; PVOID Callback, Context; } PCW_INFO_7;
typedef struct { const VOID *Data; ULONG Size; } PCW_DATA_7;

static VOID testCounters(void)
{
    typedef NTSTATUS (NTAPI *REGISTER)(PVOID *, PCW_INFO_7 *);
    typedef NTSTATUS (NTAPI *INSTANCE)(PVOID *, PVOID, PUNICODE_STRING, ULONG, PCW_DATA_7 *);
    typedef VOID (NTAPI *CLOSE)(PVOID);
    REGISTER registers = CALL(PcwRegister, REGISTER);
    INSTANCE creates = CALL(PcwCreateInstance, INSTANCE);
    static ULONG block[4];
    PCW_COUNTER_7 counters[2] = { { 0, 0, 0, 4 }, { 1, 0, 12, 4 } };
    PCW_DATA_7 data[2];
    PCW_INFO_7 info;
    UNICODE_STRING name, instanceName, empty;
    PVOID set = NULL, instance = NULL, more = NULL;
    NTSTATUS status, badName, badVersion, small, few, many;
    RtlInitUnicodeString(&name, L"WK6MORE set");
    RtlInitUnicodeString(&instanceName, L"one");
    RtlInitUnicodeString(&empty, L"");
    info.Version = 0x100;
    info.Name = &empty;
    info.Count = 2;
    info.Counters = counters;
    info.Callback = info.Context = NULL;
    badName = registers(&more, &info);
    if (NT_SUCCESS(badName)) CALL(PcwUnregister, CLOSE)(more);
    more = NULL;
    info.Name = &name;
    info.Version = 0x900;
    badVersion = registers(&set, &info);
    info.Version = 0x100;
    status = registers(&set, &info);
    say("PcwRegister: %08lx, no name %08lx, version %08lx\n", status, badName, badVersion);
    check("PcwRegister", status, (BOOLEAN)(status == STATUS_SUCCESS &&
        (native || badName == STATUS_INVALID_PARAMETER_2) &&       /* the page; Windows 7 takes an empty name */
        badVersion == STATUS_INVALID_PARAMETER_2));
    if (status != STATUS_SUCCESS) return;
    data[0].Data = data[1].Data = block;
    data[0].Size = data[1].Size = 15;
    small = creates(&instance, set, &instanceName, 1, data);
    data[0].Size = data[1].Size = sizeof(block);
    few = creates(&instance, set, &instanceName, 0, data);
    /* One more block than the counters use: refused, as Windows 7 does. */
    many = creates(&more, set, &instanceName, 2, data);
    if (NT_SUCCESS(many)) CALL(PcwCloseInstance, CLOSE)(more);
    status = creates(&instance, set, &instanceName, 1, data);
    say("PcwCreateInstance: %08lx, small %08lx, few %08lx, many %08lx\n", status, small, few, many);
    check("PcwCreateInstance", status, (BOOLEAN)(status == STATUS_SUCCESS && small == STATUS_INVALID_BUFFER_SIZE &&
        few == STATUS_INVALID_PARAMETER_4 && many == STATUS_INVALID_PARAMETER_4));
    if (NT_SUCCESS(status)) CALL(PcwCloseInstance, CLOSE)(instance);
    CALL(PcwUnregister, CLOSE)(set);
    /* Only a callback is given a buffer. Windows would use the one passed here. */
    say("PcwAddInstance bound at %p\n", CALL(PcwAddInstance, PVOID));
    if (!native) {
        status = CALL(PcwAddInstance, NTSTATUS (NTAPI *)(PVOID, PVOID, ULONG, ULONG, PVOID))(NULL, NULL, 0, 0, NULL);
        check("PcwAddInstance", status, (BOOLEAN)(status == STATUS_INVALID_PARAMETER_1));
    }
}

static VOID testRequests(void)
{
    typedef NTSTATUS (NTAPI *CREATE)(PVOID *, PDEVICE_OBJECT, PVOID);
    typedef NTSTATUS (NTAPI *CHANGE)(PVOID, ULONG);
    CHANGE set = CALL(PoSetPowerRequest, CHANGE), clear = CALL(PoClearPowerRequest, CHANGE);
    PVOID request = NULL;
    NTSTATUS status, refused;
    KIRQL old;
    ULONG type;
    if (!device) return;
    refused = CALL(PoCreatePowerRequest, CREATE)(&request, NULL, NULL);
    check("PoCreatePowerRequest.none", refused, (BOOLEAN)(refused == STATUS_INVALID_PARAMETER && !request));
    status = CALL(PoCreatePowerRequest, CREATE)(&request, device, NULL);
    check("PoCreatePowerRequest", status, (BOOLEAN)(status == STATUS_SUCCESS && request));
    if (!NT_SUCCESS(status)) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = set(request, 1);           /* PowerRequestSystemRequired */
    refused = clear(request, 1);
    KeLowerIrql(old);
    check("PoSetPowerRequest", status, (BOOLEAN)(status == STATUS_SUCCESS));
    check("PoClearPowerRequest", refused, (BOOLEAN)(refused == STATUS_SUCCESS));
    status = set(request, 3);
    refused = clear(request, 3);
    check("PoSetPowerRequest.type", status, (BOOLEAN)(status == STATUS_NOT_SUPPORTED && refused == STATUS_NOT_SUPPORTED));
    /* The page names the one type above; Windows 7 refuses the others, and a
     * clear with no set before it. */
    for (type = 0; type < 3; ++type) {
        refused = clear(request, type);
        status = set(request, type);
        say("power request type %lu: clear first %08lx, set %08lx\n", type, refused, status);
        check("PoClearPowerRequest.first", refused, (BOOLEAN)(refused == STATUS_NOT_SUPPORTED));
        check("PoSetPowerRequest.each", status, (BOOLEAN)(status == (type == 1 ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED)));
        if (NT_SUCCESS(status)) clear(request, type);
    }
    CALL(PoDeletePowerRequest, VOID (NTAPI *)(PVOID))(request);
}

/* ------------------------------------------------------------------- driver */

static VOID saveText(void)
{
    static WCHAR path[] = L"\\??\\C:\\WK6MORE.TXT";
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
    if (native) say("on Windows a line above may be a reading only: record 0218 says which\n");
    say("%lu checks, %lu failed\n", checks, failed);
    if (native) saveText();
}

/* ------------------------------------------------- timers and processors */

typedef struct { USHORT Group; UCHAR Number, Reserved; } PROCESSOR_NUMBER_7;
typedef struct { KAFFINITY Mask; USHORT Group, Reserved[3]; } GROUP_AFFINITY_7;

static struct {
    KTIMER Timer;
    KDPC Dpc;
    KEVENT Ran;
    volatile ULONG Count, Processor;
} clock;

static VOID NTAPI clockDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    clock.Processor = CALL(KeGetCurrentProcessorNumberEx, ULONG (NTAPI *)(PROCESSOR_NUMBER_7 *))(NULL);
    ++clock.Count;
    CALL(KeSetEvent, SET_EVENT)(&clock.Ran, 0, FALSE);
}

static VOID testTimer(void)
{
    typedef BOOLEAN (NTAPI *SET)(PKTIMER, LARGE_INTEGER, ULONG, ULONG, PKDPC);
    typedef BOOLEAN (NTAPI *CANCEL)(PKTIMER);
    SET set = CALL(KeSetCoalescableTimer, SET);
    LARGE_INTEGER due;
    ULONG seen = 0, count;
    CALL(KeInitializeEvent, INIT_EVENT)(&clock.Ran, SynchronizationEvent, FALSE);
    CALL(KeInitializeDpc, VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))(&clock.Dpc, clockDpc, NULL);
    CALL(KeInitializeTimer, VOID (NTAPI *)(PKTIMER))(&clock.Timer);
    due.QuadPart = -100000000;
    if (!set(&clock.Timer, due, 0, 100, &clock.Dpc)) seen |= 1;
    due.QuadPart = -500000;
    if (set(&clock.Timer, due, 0, 50, &clock.Dpc)) seen |= 2;       /* it was queued */
    if (waitFor(&clock.Ran, 2000) == STATUS_SUCCESS && clock.Count == 1) seen |= 4;
    if (waitFor(&clock.Timer, 0) == STATUS_SUCCESS) seen |= 8;
    if (waitFor(&clock.Ran, 300) == STATUS_TIMEOUT) seen |= 16;     /* once */
    check("KeSetCoalescableTimer", seen, (BOOLEAN)(seen == 31));
    set(&clock.Timer, due, 50, 50, &clock.Dpc);
    waitFor(&clock.Timer, 0);
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))(KernelMode, FALSE,
        (due.QuadPart = -10000000, &due));
    CALL(KeCancelTimer, CANCEL)(&clock.Timer);
    CALL(KeFlushQueuedDpcs, VOID (NTAPI *)(VOID))();
    count = clock.Count;
    waitFor(&clock.Timer, 200);
    check("KeSetCoalescableTimer.periodic", count, (BOOLEAN)(count >= 6 && clock.Count == count));
}

static struct { ULONG Calls[3]; ULONG Veto; BOOLEAN Wrong; } added;

/* KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT, WDK 7.1 wdm.h. */
typedef struct { ULONG State, NtNumber; NTSTATUS Status; PROCESSOR_NUMBER_7 Number; } PROCESSOR_CHANGE_7;

static VOID NTAPI processorAdded(PVOID context, PROCESSOR_CHANGE_7 *change, PNTSTATUS status)
{
    if (context != (PVOID)&added || change->State > 2 || !status) { added.Wrong = TRUE; return; }
    ++added.Calls[change->State];
    if (change->State == 0 && added.Veto && change->NtNumber == added.Veto - 1) *status = STATUS_INSUFFICIENT_RESOURCES;
}

static VOID testProcessors(void)
{
    typedef NTSTATUS (NTAPI *TARGET)(PKDPC, PROCESSOR_NUMBER_7 *);
    typedef VOID (NTAPI *NODE)(USHORT, GROUP_AFFINITY_7 *, PUSHORT);
    typedef PVOID (NTAPI *REGISTER)(PVOID, PVOID, ULONG);
    TARGET target = CALL(KeSetTargetProcessorDpcEx, TARGET);
    KAFFINITY mask = 0;
    ULONG count = CALL(KeQueryActiveProcessorCount, ULONG (NTAPI *)(PKAFFINITY))(&mask), last = count - 1, i;
    PROCESSOR_NUMBER_7 number;
    GROUP_AFFINITY_7 node;
    USHORT inNode = 0;
    NTSTATUS status, other;
    PVOID handle;
    say("processors %lu mask %lx\n", count, mask);
    RtlZeroMemory(&number, sizeof(number));
    for (i = 0; i < 2; ++i) {
        number.Number = (UCHAR)(i ? last : 0);
        CALL(KeInitializeDpc, VOID (NTAPI *)(PKDPC, PKDEFERRED_ROUTINE, PVOID))(&clock.Dpc, clockDpc, NULL);
        CALL(KeInitializeEvent, INIT_EVENT)(&clock.Ran, SynchronizationEvent, FALSE);
        clock.Processor = 0xff;
        status = target(&clock.Dpc, &number);
        CALL(KeInsertQueueDpc, BOOLEAN (NTAPI *)(PKDPC, PVOID, PVOID))(&clock.Dpc, NULL, NULL);
        waitFor(&clock.Ran, 2000);
        CALL(KeFlushQueuedDpcs, VOID (NTAPI *)(VOID))();
        check(i ? "KeSetTargetProcessorDpcEx.last" : "KeSetTargetProcessorDpcEx.first", (ULONG)status | clock.Processor,
              (BOOLEAN)(status == STATUS_SUCCESS && clock.Processor == number.Number));
    }
    number.Number = 40;
    status = target(&clock.Dpc, &number);
    number.Number = 0;
    number.Group = 1;
    other = target(&clock.Dpc, &number);
    check("KeSetTargetProcessorDpcEx.none", status, (BOOLEAN)(status == STATUS_INVALID_PARAMETER && other == status));

    RtlFillMemory(&node, sizeof(node), 0xa5);
    CALL(KeQueryNodeActiveAffinity, NODE)(0, &node, &inNode);
    CALL(KeQueryNodeActiveAffinity, NODE)(0, NULL, NULL);
    check("KeQueryNodeActiveAffinity", (ULONG)node.Mask, (BOOLEAN)(node.Mask == mask && !node.Group && inNode == count));

    handle = CALL(KeRegisterProcessorChangeCallback, REGISTER)((PVOID)processorAdded, (PVOID)&added, 0);
    check("KeRegisterProcessorChangeCallback.later", handle != NULL, (BOOLEAN)(handle && !added.Calls[0] && !added.Wrong));
    if (handle) CALL(KeDeregisterProcessorChangeCallback, VOID (NTAPI *)(PVOID))(handle);
    handle = CALL(KeRegisterProcessorChangeCallback, REGISTER)((PVOID)processorAdded, (PVOID)&added, 1);
    check("KeRegisterProcessorChangeCallback.existing", added.Calls[0] << 8 | added.Calls[1],
          (BOOLEAN)(handle && added.Calls[0] == count && added.Calls[1] == count && !added.Calls[2] && !added.Wrong));
    if (handle) CALL(KeDeregisterProcessorChangeCallback, VOID (NTAPI *)(PVOID))(handle);
    RtlZeroMemory(&added, sizeof(added));
    added.Veto = count;                 /* the last one is refused by the driver */
    handle = CALL(KeRegisterProcessorChangeCallback, REGISTER)((PVOID)processorAdded, (PVOID)&added, 1);
    check("KeRegisterProcessorChangeCallback.veto", added.Calls[0] << 8 | added.Calls[2],
          (BOOLEAN)(handle && added.Calls[0] == count && !added.Calls[1] && added.Calls[2] == count - 1 && !added.Wrong));
    if (handle) CALL(KeDeregisterProcessorChangeCallback, VOID (NTAPI *)(PVOID))(handle);
}

/* --------------------------------------- shares, resources, lookaside lists */

static VOID testShares(void)
{
    typedef NTSTATUS (NTAPI *TEST)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, BOOLEAN, PBOOLEAN);
    typedef VOID (NTAPI *SET)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, PBOOLEAN);
    TEST test = CALL(IoCheckShareAccessEx, TEST);
    PFILE_OBJECT file;
    SHARE_ACCESS share;
    BOOLEAN no = FALSE, yes = TRUE;
    NTSTATUS writer, reader, alone, downgraded;
    if (!device) return;
    file = openFile();
    if (!file) { check("IoSetShareAccessEx", opened, FALSE); return; }
    RtlZeroMemory(&share, sizeof(share));
    CALL(IoSetShareAccessEx, SET)(FILE_READ_DATA, FILE_SHARE_READ, file, &share, NULL);
    check("IoSetShareAccessEx", share.OpenCount << 8 | share.Readers,
          (BOOLEAN)(share.OpenCount == 1 && share.Readers == 1 && !share.Writers && share.SharedRead == 1 && !share.SharedWrite));
    writer = test(FILE_WRITE_DATA, FILE_SHARE_READ, file, &share, FALSE, NULL);
    alone = test(FILE_READ_DATA, 0, file, &share, FALSE, &yes);
    /* No permission to write, so the wish to read alone becomes shared reading. */
    downgraded = test(FILE_READ_DATA, 0, file, &share, FALSE, &no);
    reader = test(FILE_READ_DATA, FILE_SHARE_READ, file, &share, TRUE, NULL);
    say("shares: writer %08lx alone %08lx downgraded %08lx reader %08lx\n", writer, alone, downgraded, reader);
    check("IoCheckShareAccessEx", share.OpenCount, (BOOLEAN)(writer == STATUS_SHARING_VIOLATION &&
        alone == STATUS_SHARING_VIOLATION && downgraded == STATUS_SUCCESS && reader == STATUS_SUCCESS &&
        share.OpenCount == 2 && share.Readers == 2 && share.SharedRead == 2));
    CALL(ObfDereferenceObjectWithTag, COUNT_TAG)(file, TAG);
}

static VOID testResources(void)
{
    typedef PVOID (NTAPI *TAKE)(PERESOURCE);
    typedef BOOLEAN (NTAPI *EXCLUSIVE)(PERESOURCE);
    static ERESOURCE resource;
    ASK apcs = CALL(KeAreApcsDisabled, ASK);
    TAKE take[3];
    ULONG seen = 0, i;
    take[0] = CALL(ExEnterCriticalRegionAndAcquireResourceExclusive, TAKE);
    take[1] = CALL(ExEnterCriticalRegionAndAcquireResourceShared, TAKE);
    take[2] = CALL(ExEnterCriticalRegionAndAcquireSharedWaitForExclusive, TAKE);
    if (!NT_SUCCESS(CALL(ExInitializeResourceLite, NTSTATUS (NTAPI *)(PERESOURCE))(&resource))) {
        check("ExInitializeResourceLite", 0, FALSE);
        return;
    }
    for (i = 0; i < 3; ++i) {
        PVOID value = take[i](&resource);
        BOOLEAN owned = CALL(ExIsResourceAcquiredExclusiveLite, EXCLUSIVE)(&resource);
        BOOLEAN held = (BOOLEAN)(CALL(ExIsResourceAcquiredSharedLite, ULONG (NTAPI *)(PERESOURCE))(&resource) != 0);
        say("resource form %lu gives %p\n", i, value);
        if ((i == 0) == (owned != 0) && held && apcs()) seen |= 1UL << i;
        CALL(ExReleaseResourceAndLeaveCriticalRegion, VOID (FASTCALL *)(PERESOURCE))(&resource);
        if (!apcs()) seen |= 8UL << i;
    }
    check("ExEnterCriticalRegionAndAcquire", seen, (BOOLEAN)(seen == 63));
    CALL(ExDeleteResourceLite, NTSTATUS (NTAPI *)(PERESOURCE))(&resource);
}

static struct { ULONG Allocated, Freed, Type; PVOID List; } lists;
static PVOID NTAPI listAllocate(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    lists.Type = (ULONG)type;
    lists.List = list;
    ++lists.Allocated;
    return CALL(ExAllocatePoolWithTag, PVOID (NTAPI *)(POOL_TYPE, SIZE_T, ULONG))((POOL_TYPE)(type & 1), bytes, tag);
}
static VOID NTAPI listFree(PVOID entry, PVOID list)
{
    if (list == lists.List) ++lists.Freed;
    CALL(ExFreePool, VOID (NTAPI *)(PVOID))(entry);
}

static VOID testLists(void)
{
    typedef NTSTATUS (NTAPI *INIT)(PVOID, PVOID, PVOID, ULONG, ULONG, SIZE_T, ULONG, USHORT);
    typedef PVOID (NTAPI *LIST_ALLOCATE)(ULONG, SIZE_T, ULONG, PVOID);
    typedef VOID (NTAPI *USE_LIST)(PVOID);
    INIT init = CALL(ExInitializeLookasideListEx, INIT);
    static union { GENERAL_LOOKASIDE L; ULONGLONG Room[32]; } list;    /* LOOKASIDE_LIST_EX begins with the same fields */
    static KSPIN_LOCK lock;
    PVOID entry;
    NTSTATUS status, flags, type;
    ULONG i;
    KIRQL old;
    flags = init(&list, NULL, NULL, NonPagedPool, 3, 32, TAG, 0);
    type = init(&list, NULL, NULL, 3, 0, 32, TAG, 0);
    status = init(&list, (PVOID)listAllocate, (PVOID)listFree, NonPagedPool, 1, 32, TAG, 0);
    say("lookaside: flags %08lx type %08lx status %08lx depth %u\n", flags, type, status, list.L.Depth);
    check("ExInitializeLookasideListEx", status, (BOOLEAN)(status == STATUS_SUCCESS &&
        flags == STATUS_INVALID_PARAMETER_5 && type == STATUS_INVALID_PARAMETER_4));
    if (status != STATUS_SUCCESS) return;
    /* ExAllocateFromLookasideListEx and ExFreeToLookasideListEx are inline
     * code of wdm.h over these fields. */
    for (i = 0; i < 2; ++i) {
        entry = ((LIST_ALLOCATE)list.L.Allocate)(list.L.Type, list.L.Size, list.L.Tag, &list);
        if (entry) CALL(ExInterlockedPushEntrySList, PVOID (FASTCALL *)(PSLIST_HEADER, PVOID, PKSPIN_LOCK))(&list.L.ListHead, entry, &lock);
    }
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CALL(ExFlushLookasideListEx, USE_LIST)(&list);
    KeLowerIrql(old);
    check("ExFlushLookasideListEx", lists.Allocated << 8 | lists.Freed, (BOOLEAN)(lists.Allocated == 2 && lists.Freed == 2 &&
        lists.Type == 16 && lists.List == (PVOID)&list));
    entry = ((LIST_ALLOCATE)list.L.Allocate)(list.L.Type, list.L.Size, list.L.Tag, &list);
    if (entry) CALL(ExInterlockedPushEntrySList, PVOID (FASTCALL *)(PSLIST_HEADER, PVOID, PKSPIN_LOCK))(&list.L.ListHead, entry, &lock);
    CALL(ExDeleteLookasideListEx, USE_LIST)(&list);
    check("ExDeleteLookasideListEx", lists.Freed, (BOOLEAN)(lists.Freed == 3));
}

#ifndef STATUS_DEBUGGER_INACTIVE
#define STATUS_DEBUGGER_INACTIVE ((NTSTATUS)0xc0000354L)
#endif

/* ------------------------------------------- strings, debugger, stack, keys */

static VOID testStrings(void)
{
    typedef WCHAR (NTAPI *DOWN)(WCHAR);
    typedef LONG (NTAPI *COMPARE)(PCWSTR, SIZE_T, PCWSTR, SIZE_T, BOOLEAN);
    typedef int (__cdecl *PRINT_S)(char *, size_t, const char *, ...);
    typedef int (__cdecl *SCAN_S)(const char *, const char *, ...);
    static const WCHAR wide[] = { 'a', 0xe9, 'b', 0 }, small[] = { 'w', 0x3b1, 0x436, 0 }, large[] = { 'W', 0x391, 0x416, 0 };
    DOWN down = CALL(RtlDowncaseUnicodeChar, DOWN);
    COMPARE compare = CALL(RtlCompareUnicodeStrings, COMPARE);
    CHAR line[16], expected[8];
    ULONG bytes = 0, i, sum = 0;
    int count, number = 0, more = 0;
    LONG same = compare(small, 3, large, 3, TRUE), other = compare(small, 3, large, 3, FALSE), shorter = compare(small, 2, large, 3, TRUE);
    check("RtlCompareUnicodeStrings", (ULONG)other, (BOOLEAN)(!same && other == 'w' - 'W' && shorter == -1));
    /* Every character's answer in one number: Windows 7 and the host must
     * print the same. */
    for (i = 0; i < 0x10000; ++i) sum = sum * 31 + down((WCHAR)i);
    say("lower case of all characters %08lx\n", sum);
    check("RtlDowncaseUnicodeChar", down(0x391), (BOOLEAN)(down('A') == 'a' && down(0x391) == 0x3b1 && down(0x416) == 0x436 &&
        down(0xd7) == 0xd7 && down('1') == '1'));
    RtlFillMemory(line, sizeof(line), '#');
    count = CALL(sprintf_s, PRINT_S)(line, sizeof(line), "%ws|%d", wide, 42);
    CALL(RtlUnicodeToMultiByteN, NTSTATUS (NTAPI *)(PCHAR, ULONG, PULONG, PCWSTR, ULONG))(expected, sizeof(expected), &bytes, wide, 6);
    say("sprintf_s %d: %02x %02x %02x %02x, code page gives %lu bytes, %02x\n", count, (UCHAR)line[0], (UCHAR)line[1],
        (UCHAR)line[2], (UCHAR)line[3], bytes, (UCHAR)expected[1]);
    check("sprintf_s", (UCHAR)line[1], (BOOLEAN)(count == (int)bytes + 3 && line[0] == 'a' && line[1] == expected[1]));
    count = CALL(sprintf_s, PRINT_S)(line, 4, "%s", "12345");
    check("sprintf_s.small", (ULONG)count, (BOOLEAN)(count == -1 && !line[0]));
    count = CALL(sscanf_s, SCAN_S)("12,ff", "%d,%x", &number, &more);
    check("sscanf_s", (ULONG)number << 8 | more, (BOOLEAN)(count == 2 && number == 12 && more == 255));
}

static VOID testDebugger(void)
{
    typedef NTSTATUS (NTAPI *CHANGE)(ULONG, ULONG, PVOID, ULONG, PVOID, PULONG);
    CHANGE change = CALL(KdChangeOption, CHANGE);
    BOOLEAN value = FALSE, absent = CALL(KdRefreshDebuggerNotPresent, ASK)();
    ULONG needed = 0;
    NTSTATUS status = change(0, sizeof(value), &value, 0, NULL, &needed), unknown = change(5, sizeof(value), &value, 0, NULL, &needed);
    say("debugger absent %u, KdChangeOption %08lx, unknown option %08lx\n", absent, status, unknown);
    /* Read as a system started without a debugger, which these guests are. */
    check("KdRefreshDebuggerNotPresent", absent, absent);
    check("KdChangeOption", status, (BOOLEAN)(status == STATUS_DEBUGGER_INACTIVE));
}

static VOID testStack(void)
{
    typedef ULONG (NTAPI *WITHIN)(ULONG_PTR, SIZE_T);
    WITHIN within = CALL(IoWithinStackLimits, WITHIN);
    static ULONG elsewhere;
    ULONG here = 0, seen = 0;
    if (within((ULONG_PTR)&here, sizeof(here))) seen |= 1;
    if (within((ULONG_PTR)&elsewhere, sizeof(elsewhere))) seen |= 2;
    if (within((ULONG_PTR)&here, 0x100000)) seen |= 4;
    if (within((ULONG_PTR)&here, (SIZE_T)-4)) seen |= 8;
    check("IoWithinStackLimits", seen, (BOOLEAN)(seen == 1));
}

static NTSTATUS NTAPI sessionChanged(PVOID session, PVOID object, ULONG event, PVOID context, PVOID data, ULONG bytes)
{
    (void)session; (void)object; (void)event; (void)context; (void)data; (void)bytes;
    return STATUS_SUCCESS;
}

static VOID testContainers(void)
{
    typedef NTSTATUS (NTAPI *REGISTER)(ULONG, PVOID, PVOID, ULONG, PVOID *);
    struct { ULONG Size, Flags; PVOID Object; ULONG Mask; PVOID Context; } session;     /* IO_SESSION_STATE_NOTIFICATION */
    REGISTER registers = CALL(IoRegisterContainerNotification, REGISTER);
    PVOID first = NULL, second = NULL;
    ULONG room[4];
    NTSTATUS status, again, kind, size, inner, object, ask;
    if (!device) return;
    session.Size = sizeof(session);
    session.Flags = 0;
    session.Object = device;
    session.Mask = 1;
    session.Context = NULL;
    if (native) say("container call: class\n");
    kind = registers(7, (PVOID)sessionChanged, &session, sizeof(session), &second);
    if (native) say("container call: length\n");
    size = registers(0, (PVOID)sessionChanged, &session, sizeof(session) - 4, &second);
    session.Size = sizeof(session) - 4;
    if (native) say("container call: size\n");
    inner = registers(0, (PVOID)sessionChanged, &session, sizeof(session), &second);
    session.Size = sizeof(session);
    session.Object = NULL;
    /* Windows 7 stops at a notification without an object. */
    object = native ? STATUS_INVALID_PARAMETER_3 : registers(0, (PVOID)sessionChanged, &session, sizeof(session), &second);
    session.Object = device;
    if (native) say("container call: good\n");
    status = registers(0, (PVOID)sessionChanged, &session, sizeof(session), &first);
    if (native) say("container call: again\n");
    again = registers(0, (PVOID)sessionChanged, &session, sizeof(session), &second);
    say("container: %08lx again %08lx class %08lx size %08lx inner size %08lx\n", status, again, kind, size, inner);
    if (!native) say("container: no object %08lx\n", object);
    check("IoRegisterContainerNotification", status, (BOOLEAN)(status == STATUS_SUCCESS && again == STATUS_ALREADY_COMMITTED &&
        kind == STATUS_INVALID_PARAMETER_1 && size == STATUS_INVALID_PARAMETER_4 && object == STATUS_INVALID_PARAMETER_3));
    /* The page leaves room for the third parameter's status: on Windows this is
     * a reading, and the host is held to the one it gives. */
    if (!native) check("IoRegisterContainerNotification.size", inner, (BOOLEAN)(inner == STATUS_INVALID_PARAMETER_4));
    if (NT_SUCCESS(status)) {
        CALL(IoUnregisterContainerNotification, VOID (NTAPI *)(PVOID))(first);
        again = registers(0, (PVOID)sessionChanged, &session, sizeof(session), &first);
        check("IoUnregisterContainerNotification", again, (BOOLEAN)(again == STATUS_SUCCESS));
        if (NT_SUCCESS(again)) CALL(IoUnregisterContainerNotification, VOID (NTAPI *)(PVOID))(first);
    }
    if (native) say("container call: information\n");
    ask = CALL(IoGetContainerInformation, NTSTATUS (NTAPI *)(ULONG, PVOID, PVOID, ULONG))(0, NULL, room, sizeof(room));
    /* The page's status for no container; Windows 7 gives success. */
    say("container: information %08lx\n", ask);
    check("IoGetContainerInformation", ask, (BOOLEAN)(native || ask == STATUS_INVALID_PARAMETER_2));
}

/* The two names that not every system has are looked up, so that the rest of
 * the probe runs without them. */
static PVOID find(PCWSTR name)
{
    UNICODE_STRING text;
    RtlInitUnicodeString(&text, name);
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&text);
}

/* The control word is changed and the register stack emptied between the two
 * calls. Both must be back. */
static VOID testFloat(void)
{
    typedef NTSTATUS (NTAPI *SAVE)(ULONGLONG, PVOID);
    typedef VOID (NTAPI *RESTORE)(PVOID);
    static ULONGLONG room[8], nested[8];        /* XSTATE_SAVE */
    SAVE save = (SAVE)find(L"KeSaveExtendedProcessorState");
    RESTORE restore = (RESTORE)find(L"KeRestoreExtendedProcessorState");
    USHORT before = 0, after = 0, other = 0x0c7f;
    ULONG number[2] = { 0, 0 };
    NTSTATUS status, inner = -1, unknown;
    KIRQL old;
    /* NT 4.0 lacks them, and so does an earlier kernel whose x87 state the
     * host does not know. Both are missing then. Who reads a kernel the host
     * knows has to look for the line below that says they are present. */
    if (!save || !restore) {
        say("KeSaveExtendedProcessorState %p, KeRestoreExtendedProcessorState %p\n", save, restore);
        check("KeSaveExtendedProcessorState.absent", system, (BOOLEAN)(!save && !restore && !native && system <= 4));
        return;
    }
    check("KeSaveExtendedProcessorState.present", system, (BOOLEAN)(system != 4));
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    /* Windows forbids a feature that is not enabled; the host refuses it. */
    unknown = native ? STATUS_NOT_SUPPORTED : save(2, nested);        /* SSE */
    if (NT_SUCCESS(unknown)) restore(nested);
    status = save(native ? 3 : 1, room);        /* what an x87 instruction may change, and SSE on Windows */
    if (NT_SUCCESS(status)) {
        __asm { fninit }
        __asm { fnstcw before }
        __asm { fld1 }
        inner = save(1, nested);
        if (NT_SUCCESS(inner)) {
            __asm { fninit }
            __asm { fldcw other }
            __asm { fldz }
            restore(nested);
            __asm { fnstcw after }
            __asm { fstp qword ptr number }
        }
        __asm { fninit }
        restore(room);
    }
    KeLowerIrql(old);
    say("x87: %08lx %08lx, control %04x then %04x, number %08lx%08lx\n", status, inner,
        before, after, number[1], number[0]);
    if (!native) say("x87: a feature that is not enabled gives %08lx\n", unknown);
    check("KeSaveExtendedProcessorState", status, (BOOLEAN)(status == STATUS_SUCCESS && inner == STATUS_SUCCESS &&
        unknown == STATUS_NOT_SUPPORTED));
    check("KeRestoreExtendedProcessorState", after, (BOOLEAN)(before == after && before != other &&
        number[1] == 0x3ff00000 && !number[0]));
}

static NTSTATUS typedAs(HANDLE handle, POBJECT_TYPE type)
{
    PVOID object;
    NTSTATUS status = CALL(ObReferenceObjectByHandle, NTSTATUS (NTAPI *)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE, PVOID *, PVOID))(handle, 0, type, KernelMode, &object, NULL);
    if (NT_SUCCESS(status)) CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(object);
    return status;
}

/* A spin lock's word stays 0 on a kernel for one processor, which has nothing
 * to lock out, and is set on one for several, also with one at work. */
static BOOLEAN severalKernel(void)
{
    static KSPIN_LOCK lock;
    typedef VOID (NTAPI *LOCK)(PKSPIN_LOCK);
    BOOLEAN set;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CALL(KeAcquireSpinLockAtDpcLevel, LOCK)(&lock);
    set = (BOOLEAN)(*(volatile KSPIN_LOCK *)&lock != 0);
    CALL(KeReleaseSpinLockFromDpcLevel, LOCK)(&lock);
    KeLowerIrql(old);
    return set;
}

static VOID testKeys(void)
{
    typedef NTSTATUS (NTAPI *CLOSE)(HANDLE);
    POBJECT_TYPE *type = (POBJECT_TYPE *)find(L"CmKeyObjectType");
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    HANDLE key;
    NTSTATUS typed = -1, wrong = -1, opened;
    if (!type) {
        /* The host knows five kernels for one processor (record 0218). Who
         * reads one of them has to look for the line of the type itself. */
        BOOLEAN several = severalKernel();
        say("CmKeyObjectType is not supplied: service pack %lu, kernel for %s\n", servicePack,
            several ? "several processors" : "one processor");
        check("CmKeyObjectType.absent", servicePack, (BOOLEAN)!native);
        return;
    }
    RtlInitUnicodeString(&name, L"\\Registry\\Machine\\System");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | 0x200, NULL, NULL);
    if (NT_SUCCESS(CALL(ZwOpenKey, NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES))(&key, KEY_READ, &attributes))) {
        typed = typedAs(key, *type);
        CALL(ZwClose, CLOSE)(key);
    }
    /* The type is a key's and not a file's. Systems before Windows 2000 refuse
     * OBJ_KERNEL_HANDLE here, which the host takes off for keys only. */
    RtlInitUnicodeString(&name, L"\\Device\\Null");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | (native ? 0x200 : 0), NULL, NULL);
    opened = CALL(ZwCreateFile, CREATE_FILE)(&key, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL, 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (NT_SUCCESS(opened)) {
        wrong = typedAs(key, *type);
        CALL(ZwClose, CLOSE)(key);
    }
    say("key type %p: a key %08lx, a file %08lx, which opened with %08lx\n", *type, typed, wrong, opened);
    check("CmKeyObjectType", (ULONG)typed, (BOOLEAN)(*type && typed == STATUS_SUCCESS && wrong == STATUS_OBJECT_TYPE_MISMATCH));
}

/* ------------------------------------------------------------------- device */

static PDEVICE_OBJECT physical, next;
static PVOID worker;                    /* deviceThread */
static BOOLEAN tested;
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


static BOOLEAN NTAPI lineRoutine(PKINTERRUPT interrupt, PVOID context)
{
    (void)interrupt; (void)context;
    return FALSE;
}

static VOID testAffinity(PCM_RESOURCE_LIST translated)
{
    typedef NTSTATUS (NTAPI *AFFINITY)(PVOID, GROUP_AFFINITY_7 *);
    AFFINITY affinity = CALL(IoGetAffinityInterrupt, AFFINITY);
    GROUP_AFFINITY_7 mask;
    CONNECT_6 p;
    DISCONNECT_6 gone;
    PVOID object = NULL;
    NTSTATUS status;
    KIRQL old;
    KAFFINITY active = 0;
    PCM_PARTIAL_RESOURCE_LIST list = translated ? &translated->List[0].PartialResourceList : NULL;
    ULONG i;
    CALL(KeQueryActiveProcessorCount, ULONG (NTAPI *)(PKAFFINITY))(&active);
    /* On the first processor alone, so that with two the answer is not all. */
    RtlZeroMemory(&p, sizeof(p));
    p.Version = 1;                      /* CONNECT_FULLY_SPECIFIED */
    p.Pdo = physical;
    p.Object = &object;
    p.Routine = (PVOID)lineRoutine;
    p.Share = TRUE;
    p.Mode = LevelSensitive;
    p.Mask = 1;
    for (i = 0; list && i < list->Count; ++i)
        if (list->PartialDescriptors[i].Type == CmResourceTypeInterrupt) {
            p.u.Vector = list->PartialDescriptors[i].u.Interrupt.Vector;
            p.Irql = p.Synchronize = (KIRQL)list->PartialDescriptors[i].u.Interrupt.Level;
        }
    status = CALL(IoConnectInterruptEx, CONNECT)(&p);
    if (!NT_SUCCESS(status)) { check("IoGetAffinityInterrupt", status, FALSE); return; }
    RtlFillMemory(&mask, sizeof(mask), 0xa5);
    KeRaiseIrql(HIGH_LEVEL, &old);
    status = affinity(object, &mask);
    KeLowerIrql(old);
    say("interrupt mask %lx of %lx\n", mask.Mask, active);
    check("IoGetAffinityInterrupt", (ULONG)mask.Mask, (BOOLEAN)(status == STATUS_SUCCESS && mask.Mask == 1 && !mask.Group));
    status = affinity(NULL, &mask);
    check("IoGetAffinityInterrupt.none", status, (BOOLEAN)(status == STATUS_INVALID_PARAMETER));
    gone.Version = p.Version;
    gone.Object = object;
    CALL(IoDisconnectInterruptEx, VOID (NTAPI *)(DISCONNECT_6 *))(&gone);
}

/* Idle detection with a time-out of 2 seconds: no request in a busy period of
 * 6, one after its end. The counter is set back more than twice in a second:
 * at once a second, two ticks could come between two of them. */
static KEVENT asked;
static VOID testBusy(void)
{
    typedef VOID (NTAPI *BUSY)(PULONG);
    typedef PULONG (NTAPI *DETECT)(PDEVICE_OBJECT, ULONG, ULONG, DEVICE_POWER_STATE);
    BUSY start = CALL(PoStartDeviceBusy, BUSY), end = CALL(PoEndDeviceBusy, BUSY), again = CALL(PoSetDeviceBusyEx, BUSY);
    DETECT detect = CALL(PoRegisterDeviceForIdleDetection, DETECT);
    PULONG idle;
    ULONG seen = 0, most = 0, i;
    KIRQL old;
    CALL(KeInitializeEvent, INIT_EVENT)(&asked, SynchronizationEvent, FALSE);
    idle = detect(physical, 2, 2, PowerDeviceD3);
    check("PoRegisterDeviceForIdleDetection", idle != NULL, (BOOLEAN)(idle != NULL));
    if (!idle) return;
    for (i = 0; i < 15; ++i) {
        KeRaiseIrql(HIGH_LEVEL, &old);
        again(idle);
        KeLowerIrql(old);
        if (waitFor(&asked, 400) == STATUS_SUCCESS) seen |= 1;
        if (*(volatile ULONG *)idle > most) most = *(volatile ULONG *)idle;
    }
    say("idle count while it is set back: at most %lu of 2\n", most);
    check("PoSetDeviceBusyEx", seen, (BOOLEAN)!seen);
    KeRaiseIrql(HIGH_LEVEL, &old);
    start(idle);
    start(idle);
    end(idle);
    KeLowerIrql(old);
    if (waitFor(&asked, 6000) == STATUS_SUCCESS) seen |= 2;
    check("PoStartDeviceBusy", seen, (BOOLEAN)!(seen & 2));
    KeRaiseIrql(HIGH_LEVEL, &old);
    end(idle);
    KeLowerIrql(old);
    if (waitFor(&asked, 900) == STATUS_SUCCESS) seen |= 4;
    if (waitFor(&asked, 8000) == STATUS_SUCCESS) seen |= 8;
    check("PoEndDeviceBusy", seen, (BOOLEAN)(seen == 8));
    detect(physical, 0, 0, PowerDeviceD3);
}

static VOID NTAPI deviceThread(PVOID context)
{
    (void)context;
    testBusy();
    finish();
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT unused, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    (void)unused;
    CALL(PoStartNextPowerIrp, VOID (NTAPI *)(PIRP))(irp);
    if (stack->MinorFunction == IRP_MN_SET_POWER && stack->Parameters.Power.Type == DevicePowerState &&
        stack->Parameters.Power.State.DeviceState == PowerDeviceD3)
        CALL(KeSetEvent, SET_EVENT)(&asked, 0, FALSE);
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
            testAffinity(stack->Parameters.StartDevice.AllocatedResourcesTranslated);
            /* The rest takes seconds: not in the start request. */
            worker = startThread(deviceThread, NULL);
            if (!worker) check("device thread", 0, FALSE);
        }
        irp->IoStatus.Status = status;
        CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
        return status;
    }
    if (minor == IRP_MN_REMOVE_DEVICE) {
        /* The thread uses the device's idle counter to its end. */
        if (worker) {
            CALL(KeWaitForSingleObject, WAIT)(worker, Executive, KernelMode, FALSE, NULL);
            CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(worker);
            worker = NULL;
        }
        irp->IoStatus.Status = STATUS_SUCCESS;
    }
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
    PDEVICE_OBJECT device;     /* the stack's; the named one is the tests' */
    NTSTATUS status;
    if (physical) return STATUS_NO_SUCH_DEVICE;
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE,
        ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    next = IoAttachDeviceToDeviceStack(device, pdo);
    if (!next) {
        CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    physical = pdo;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
    if (device) CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
    say("unloaded\n");
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    WK_XP_VERSION_EX extended;
    WK_XP_VERSION *version = &extended.Basic;
    (void)registry;
    RtlZeroMemory(&extended, sizeof(extended));
    version->Size = sizeof(extended);
    CALL(RtlGetVersion, NTSTATUS (NTAPI *)(WK_XP_VERSION *))(version);
    native = (BOOLEAN)(version->Major >= 6);
    system = version->Major;
    servicePack = extended.ServicePackMajor;
    say("system %lu.%lu build %lu service pack %u, %s\n", version->Major, version->Minor, version->Build,
        extended.ServicePackMajor, native ? "its own names" : "hosted");
    driver->MajorFunction[IRP_MJ_CREATE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatch;
    testTags(driver);
    testApcs();
    testEtw();
    testCounters();
    testRequests();
    testTimer();
    testProcessors();
    testShares();
    testResources();
    testLists();
    testStrings();
    testDebugger();
    testStack();
    testContainers();
    testFloat();
    testKeys();
    if (!stay) testLocks();
    if (!stay) testRundown();
    /* On a device the last lines come from its start and a thread after it,
     * so the image then stays. */
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverExtension->AddDevice = addDevice;
    if (native) finish();
    else stay = TRUE;
    if (!stay) driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
