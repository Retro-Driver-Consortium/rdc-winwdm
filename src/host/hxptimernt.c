/* Hosted NT executive timers. Design record 0090, section 3.21.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_TIMER_HOST_TEST
#include "host.h"
#endif

#define TIMER_QUERY  0x0001
#define TIMER_MODIFY 0x0002
#define TIMER_RIGHTS (STANDARD_RIGHTS_REQUIRED | SYNCHRONIZE | TIMER_QUERY | TIMER_MODIFY)
#define HANDLE_TAG   0xe0000000UL
#define HANDLE_MASK  0xf0000000UL
#define CURRENT_APC_ENVIRONMENT 2
#define STACK_WAIT_BLOCKS 8
#define BAD_IRQL     ((NTSTATUS)0xc0000184L)
#define WAKE_IGNORED ((NTSTATUS)0x40000025L)

typedef VOID (NTAPI *TIMER_APC)(PVOID, ULONG, LONG);
typedef VOID (NTAPI *APC_KERNEL)(PKAPC, TIMER_APC *, PVOID *, PVOID *, PVOID *);
typedef VOID (NTAPI *APC_RUNDOWN)(PKAPC);
typedef VOID (NTAPI *INIT_APC)(PKAPC, PVOID, ULONG, APC_KERNEL, APC_RUNDOWN,
    TIMER_APC, KPROCESSOR_MODE, PVOID);
typedef BOOLEAN (NTAPI *QUEUE_APC)(PKAPC, PVOID, PVOID, KPRIORITY);
typedef VOID (NTAPI *INIT_TIMER)(PKTIMER, TIMER_TYPE);
typedef NTSTATUS (NTAPI *SET_NATIVE_351)(HANDLE, PLARGE_INTEGER, TIMER_APC, PVOID, BOOLEAN, PBOOLEAN);
typedef NTSTATUS (NTAPI *DUPLICATE)(HANDLE, HANDLE, HANDLE, PHANDLE, ACCESS_MASK, ULONG, ULONG);
typedef NTSTATUS (NTAPI *WAIT_MANY)(ULONG, PHANDLE, WAIT_TYPE, BOOLEAN, PLARGE_INTEGER);
typedef PVOID (NTAPI *CURRENT_THREAD)(VOID);
typedef VOID (NTAPI *QUERY_TICKS)(PLARGE_INTEGER);
typedef ULONG (NTAPI *TICK_INCREMENT)(VOID);
typedef LONG_PTR (FASTCALL *OBJECT_REFERENCE)(PVOID);
typedef BOOLEAN (NTAPI *EQUAL_NAME)(const UNICODE_STRING *, const UNICODE_STRING *, BOOLEAN);

typedef struct WH_TIMER WH_TIMER;
typedef struct WH_TIMER_ARM {
    KTIMER Clock;
    KDPC Dpc;
    KAPC Apc;
    WH_TIMER *Timer;
    PVOID Thread;
    WH_DRIVER *Driver;
    TIMER_APC Routine;
    PVOID Context;
    LONG Period;
    ULONG References;
    BOOLEAN ClockPending;
    BOOLEAN SignalAtExpiry;
    BOOLEAN ApcPending;
    BOOLEAN Delivering;
    BOOLEAN OwnerChecked;
} WH_TIMER_ARM;

struct WH_TIMER {
    WH_TIMER *Next;
    WH_TIMER_ARM *Arm;
    KEVENT Signal;
    UNICODE_STRING Name;
    PVOID Root;
    ULONG Handles;
    ULONG References;
    ULONG Arms;
    LONGLONG Deadline;
};

typedef struct WH_TIMER_HANDLE {
    struct WH_TIMER_HANDLE *Next;
    WH_TIMER *Timer;
    HANDLE Value;
    PVOID Process;
    ACCESS_MASK Access;
    ULONG Attributes;
} WH_TIMER_HANDLE;

typedef struct {
    LARGE_INTEGER Remaining;
    BOOLEAN Signalled;
} WH_TIMER_BASIC_INFORMATION;

static KSPIN_LOCK timerLock;
static KMUTEX timerNames;
static OBJECT_REFERENCE nativeReference, nativeDereference;
static WH_TIMER *timers;
static WH_TIMER_HANDLE *handles;
static ULONG nextHandle = HANDLE_TAG;
static POBJECT_TYPE processType, threadType, eventType;
static CURRENT_THREAD currentThread;
static QUERY_TICKS queryTicks;
static ULONG increment;
static INIT_APC initApc;
static QUEUE_APC queueApc;
static INIT_TIMER initTimer;
static SET_NATIVE_351 nativeSet351;
static EQUAL_NAME equalName;
static DUPLICATE nativeDuplicate;
static WH_WAIT_HANDLE nativeWaitOne;
static KTIMER ownerClock;
static KDPC ownerDpc;
static BOOLEAN ownerCheckPending, checkingOwners;
static WAIT_MANY nativeWaitMany;
static BOOLEAN timerReady;
static WH_CLOSE_HANDLE previousClose;

/* DDK KeQueryTickCount/KeQueryTimeIncrement: use interrupt time for
 * relative deadlines even when system time is set after the timer is armed. */
static LONGLONG timerNow(void)
{
    LARGE_INTEGER ticks;
    queryTicks(&ticks);
    return ticks.QuadPart * increment;
}

static BOOLEAN isPrivate(HANDLE handle)
{
    return ((ULONG_PTR)handle & HANDLE_MASK) == HANDLE_TAG;
}

static WH_TIMER_HANDLE **findHandle(HANDLE value, PVOID process, KPROCESSOR_MODE mode)
{
    WH_TIMER_HANDLE **link;
    value = (HANDLE)((ULONG_PTR)value & ~(ULONG_PTR)3);
    for (link = &handles; *link; link = &(*link)->Next) {
        WH_TIMER_HANDLE *entry = *link;
        if (entry->Value == value && (entry->Process == process ||
            (!entry->Process && mode == KernelMode))) return link;
    }
    return NULL;
}

static WH_TIMER *findPointer(PVOID object)
{
    WH_TIMER *timer;
    for (timer = timers; timer; timer = timer->Next)
        if (&timer->Signal == object && timer->References) return timer;
    return NULL;
}

static VOID deleteTimer(WH_TIMER *timer)
{
    WH_TIMER **link;
    if (timer->References || timer->Arms) return;
    for (link = &timers; *link != timer; link = &(*link)->Next) {}
    *link = timer->Next;
    if (timer->Root) ObDereferenceObject(timer->Root);
    WhFree(timer->Name.Buffer);
    WhFree(timer);
}

static VOID dropArm(WH_TIMER_ARM *arm)
{
    WH_TIMER *timer;
    if (--arm->References) return;
    timer = arm->Timer;
    if (arm->Thread) ObDereferenceObject(arm->Thread);
    WhDropDriverWork(arm->Driver);
    WhFree(arm);
    --timer->Arms;
    deleteTimer(timer);
}

static VOID disarm(WH_TIMER *timer)
{
    WH_TIMER_ARM *arm = timer->Arm;
    if (!arm) return;
    timer->Arm = NULL;
    /* A cancelled APC may remain queued in an inactive environment. Its
     * host thunk still owns the arm but it no longer needs the driver. */
    if (!arm->Delivering && arm->Driver) {
        WhDropDriverWork(arm->Driver);
        arm->Driver = NULL;
    }
    if (arm->ClockPending &&
        (KeCancelTimer(&arm->Clock) || KeRemoveQueueDpc(&arm->Dpc))) {
        arm->ClockPending = FALSE;
        dropArm(arm);
    }
    dropArm(arm);
}

static VOID dropTimer(WH_TIMER *timer)
{
    if (--timer->References) return;
    if (timer->Arm) disarm(timer);
    else deleteTimer(timer);
}

static VOID dropHandle(WH_TIMER_HANDLE **link)
{
    WH_TIMER_HANDLE *entry = *link;
    *link = entry->Next;
    --entry->Timer->Handles;
    dropTimer(entry->Timer);
    if (entry->Process) ObDereferenceObject(entry->Process);
    WhFree(entry);
}

static VOID scheduleOwnerCheck(VOID)
{
    LARGE_INTEGER due;
    if (ownerCheckPending) return;
    ownerCheckPending = TRUE;
    due.QuadPart = -WK_S64C(10000000);
    KeSetTimer(&ownerClock, due, &ownerDpc);
}

/* NT 3.1 does not export a process-notify hook. Process and thread
 * objects are waitable and our references keep their termination state
 * readable after exit. Use a zero-timeout kernel wait at DISPATCH_LEVEL. */
static VOID NTAPI checkOwners(PKDPC dpc, PVOID context, PVOID low, PVOID high)
{
    WH_TIMER_HANDLE **link;
    WH_TIMER *timer;
    LARGE_INTEGER zero;
    ULONG_PTR cursor;
    KIRQL old;
    (void)dpc;
    (void)context;
    (void)low;
    (void)high;
    zero.QuadPart = 0;
    KeAcquireSpinLock(&timerLock, &old);
    cursor = (ULONG_PTR)nextHandle + 4;
    for (;;) {
        PVOID process;
        HANDLE handle;
        NTSTATUS status;
        for (link = &handles; *link; link = &(*link)->Next)
            if ((*link)->Process && (ULONG_PTR)(*link)->Value < cursor) break;
        if (!*link) break;
        handle = (*link)->Value;
        cursor = (ULONG_PTR)handle;
        process = (*link)->Process;
        if (!NT_SUCCESS(ObReferenceObjectByPointer(process, 0, NULL, KernelMode))) continue;
        KeReleaseSpinLock(&timerLock, old);
        status = KeWaitForSingleObject(process, Executive, KernelMode, FALSE, &zero);
        KeAcquireSpinLock(&timerLock, &old);
        link = findHandle(handle, process, KernelMode);
        if (link && status == STATUS_SUCCESS) dropHandle(link);
        KeReleaseSpinLock(&timerLock, old);
        ObDereferenceObject(process);
        KeAcquireSpinLock(&timerLock, &old);
    }
    checkingOwners = TRUE;
    for (timer = timers; timer; timer = timer->Next)
        if (timer->Arm) timer->Arm->OwnerChecked = FALSE;
    for (;;) {
        WH_TIMER_ARM *arm;
        NTSTATUS status;
        for (timer = timers; timer; timer = timer->Next)
            if (timer->Arm && timer->Arm->Thread && !timer->Arm->OwnerChecked) break;
        if (!timer) break;
        arm = timer->Arm;
        arm->OwnerChecked = TRUE;
        ++arm->References;
        KeReleaseSpinLock(&timerLock, old);
        status = KeWaitForSingleObject(arm->Thread, Executive, KernelMode, FALSE, &zero);
        KeAcquireSpinLock(&timerLock, &old);
        if (status == STATUS_SUCCESS && timer->Arm == arm) disarm(timer);
        dropArm(arm);
    }
    checkingOwners = ownerCheckPending = FALSE;
    for (link = &handles; *link; link = &(*link)->Next)
        if ((*link)->Process) break;
    for (timer = timers; timer; timer = timer->Next)
        if (timer->Arm && timer->Arm->Thread) break;
    if (*link || timer) scheduleOwnerCheck();
    KeReleaseSpinLock(&timerLock, old);
}

static NTSTATUS accessMask(ACCESS_MASK *access)
{
    ACCESS_MASK mask = *access;
    if (mask & GENERIC_READ) mask |= READ_CONTROL | TIMER_QUERY;
    if (mask & GENERIC_WRITE) mask |= READ_CONTROL | TIMER_MODIFY;
    if (mask & GENERIC_EXECUTE) mask |= READ_CONTROL | SYNCHRONIZE;
    if (mask & (GENERIC_ALL | MAXIMUM_ALLOWED)) mask |= TIMER_RIGHTS;
    mask &= ~(GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE | GENERIC_ALL | MAXIMUM_ALLOWED);
    if (mask & ~TIMER_RIGHTS) return STATUS_ACCESS_DENIED;
    *access = mask;
    return STATUS_SUCCESS;
}

static NTSTATUS insertHandle(WH_TIMER_HANDLE *entry, WH_TIMER *timer, PVOID process,
    ACCESS_MASK access, ULONG attributes, PHANDLE output)
{
    if (nextHandle == (HANDLE_TAG | 0x0ffffffcUL)) return STATUS_INSUFFICIENT_RESOURCES;
    if (process && !NT_SUCCESS(ObReferenceObjectByPointer(process, 0, NULL, KernelMode)))
        return STATUS_INVALID_HANDLE;
    nextHandle += 4;
    entry->Value = (HANDLE)(ULONG_PTR)nextHandle;
    entry->Process = process;
    entry->Access = access;
    entry->Attributes = attributes & OBJ_INHERIT;
    entry->Timer = timer;
    entry->Next = handles;
    handles = entry;
    ++timer->References;
    ++timer->Handles;
    *output = entry->Value;
    if (process) scheduleOwnerCheck();
    return STATUS_SUCCESS;
}

static NTSTATUS readName(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name, PVOID *root)
{
    PCUNICODE_STRING input;
    if (!attributes) return STATUS_SUCCESS;
    if (attributes->Length != sizeof(*attributes)) return STATUS_INVALID_PARAMETER;
    if (attributes->SecurityDescriptor || attributes->SecurityQualityOfService ||
        (attributes->Attributes & ~(OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE | OBJ_OPENIF | OBJ_INHERIT)))
        return STATUS_NOT_SUPPORTED;
    input = attributes->ObjectName;
    if (!input || !input->Length)
        return attributes->RootDirectory ? STATUS_OBJECT_NAME_INVALID : STATUS_SUCCESS;
    if (!input->Buffer || (input->Length & 1) || input->Length > input->MaximumLength)
        return STATUS_OBJECT_NAME_INVALID;
    if ((input->Buffer[0] == L'\\') == (attributes->RootDirectory != NULL))
        return STATUS_OBJECT_PATH_SYNTAX_BAD;
    if (attributes->RootDirectory) {
        NTSTATUS status = ObReferenceObjectByHandle(attributes->RootDirectory, 0, NULL,
            KernelMode, root, NULL);
        if (!NT_SUCCESS(status)) return status;
    }
    name->Buffer = WhAlloc(NonPagedPool, input->Length);
    if (!name->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    name->Length = name->MaximumLength = input->Length;
    WhCopy(name->Buffer, input->Buffer, input->Length);
    return STATUS_SUCCESS;
}

static NTSTATUS createOrOpen(PHANDLE output, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    TIMER_TYPE type, BOOLEAN create)
{
    WH_TIMER *made = NULL, *found = NULL;
    WH_TIMER_HANDLE *entry = NULL;
    UNICODE_STRING name;
    PVOID root = NULL, process;
    ULONG flags;
    HANDLE result;
    BOOLEAN named;
    KIRQL old;
    NTSTATUS status;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (!output || (!create && !attributes)) return STATUS_INVALID_PARAMETER;
    if (type != NotificationTimer && type != SynchronizationTimer) return STATUS_INVALID_PARAMETER_4;
    status = accessMask(&access);
    if (!NT_SUCCESS(status)) return status;
    WhZero(&name, sizeof(name));
    status = readName(attributes, &name, &root);
    if (!NT_SUCCESS(status)) goto done;
    flags = attributes ? attributes->Attributes : 0;
    if (!create && !name.Buffer) {
        status = STATUS_OBJECT_NAME_INVALID;
        goto done;
    }
    status = STATUS_INSUFFICIENT_RESOURCES;
    entry = WhAlloc(NonPagedPool, sizeof(*entry));
    if (!entry) goto done;
    if (create) {
        made = WhAlloc(NonPagedPool, sizeof(*made));
        if (!made) goto done;
        KeInitializeEvent(&made->Signal,
            type == NotificationTimer ? NotificationEvent : SynchronizationEvent, FALSE);
    }

    process = flags & OBJ_KERNEL_HANDLE ? NULL : IoGetCurrentProcess();
    /* Insertions are serialized at PASSIVE_LEVEL. A comparison pins its
     * immutable name while close and rundown can still remove handles. */
    named = name.Buffer != NULL;
    if (named) KeWaitForSingleObject(&timerNames, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&timerLock, &old);
    if (name.Buffer) {
        found = timers;
        while (found) {
            WH_TIMER *next;
            if (found->Handles && found->Root == root && found->Name.Buffer) {
                BOOLEAN equal;
                ++found->References;
                KeReleaseSpinLock(&timerLock, old);
                equal = equalName(&found->Name, &name, (BOOLEAN)((flags & OBJ_CASE_INSENSITIVE) != 0));
                KeAcquireSpinLock(&timerLock, &old);
                next = found->Next;
                if (equal && found->Handles) {
                    dropTimer(found);
                    break;
                }
                dropTimer(found);
            } else {
                next = found->Next;
            }
            found = next;
        }
    }
    if (found) {
        status = STATUS_OBJECT_NAME_COLLISION;
        if (!create || (flags & OBJ_OPENIF)) {
            status = insertHandle(entry, found, process, access, flags, &result);
            if (NT_SUCCESS(status)) {
                entry = NULL;
                if (create) status = STATUS_OBJECT_NAME_EXISTS;
            }
        }
    } else if (!create) {
        status = STATUS_OBJECT_NAME_NOT_FOUND;
    } else {
        status = insertHandle(entry, made, process, access, flags, &result);
        if (NT_SUCCESS(status)) {
            made->Name = name;
            made->Root = root;
            made->Next = timers;
            timers = made;
            made = NULL;
            entry = NULL;
            name.Buffer = NULL;
            root = NULL;
        }
    }
    KeReleaseSpinLock(&timerLock, old);
    if (named) KeReleaseMutex(&timerNames, FALSE);
    if (NT_SUCCESS(status)) WhCopy(output, &result, sizeof(result));
done:
    if (root) ObDereferenceObject(root);
    WhFree(name.Buffer);
    WhFree(made);
    WhFree(entry);
    return status;
}

static NTSTATUS NTAPI createTimer(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, TIMER_TYPE type)
{
    return createOrOpen(handle, access, attributes, type, TRUE);
}

static NTSTATUS NTAPI openTimer(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    return createOrOpen(handle, access, attributes, NotificationTimer, FALSE);
}

/* Zw calls enter the service as KernelMode. XP still validates the handle
 * and its type, but only a UserMode reference checks the granted mask. */
static NTSTATUS getTimer(HANDLE handle, WH_TIMER **result)
{
    WH_TIMER_HANDLE **link = findHandle(handle, IoGetCurrentProcess(), KernelMode);
    if (!link) return STATUS_INVALID_HANDLE;
    *result = (*link)->Timer;
    return STATUS_SUCCESS;
}

static NTSTATUS foreignTimer(HANDLE handle)
{
    PVOID object;
    NTSTATUS status = ObReferenceObjectByHandle(handle, 0, NULL, KernelMode, &object, NULL);
    if (!NT_SUCCESS(status)) return status;
    ObDereferenceObject(object);
    return STATUS_OBJECT_TYPE_MISMATCH;
}

static VOID finishApc(WH_TIMER_ARM *arm, BOOLEAN rundown)
{
    arm->ApcPending = FALSE;
    if (rundown && arm->Timer->Arm == arm) disarm(arm->Timer);
    dropArm(arm);
}

static VOID NTAPI apcRundown(PKAPC apc)
{
    WH_TIMER_ARM *arm = CONTAINING_RECORD(apc, WH_TIMER_ARM, Apc);
    KIRQL old;
    KeAcquireSpinLock(&timerLock, &old);
    finishApc(arm, TRUE);
    KeReleaseSpinLock(&timerLock, old);
}

static VOID NTAPI apcKernel(PKAPC apc, TIMER_APC *routine, PVOID *context, PVOID *low, PVOID *high)
{
    WH_TIMER_ARM *arm = CONTAINING_RECORD(apc, WH_TIMER_ARM, Apc);
    KIRQL old;
    (void)context;
    (void)low;
    (void)high;
    KeAcquireSpinLock(&timerLock, &old);
    if (arm->Timer->Arm != arm) {
        *routine = NULL;
        finishApc(arm, FALSE);
    }
    KeReleaseSpinLock(&timerLock, old);
}

static VOID NTAPI apcNormal(PVOID context, ULONG low, LONG high)
{
    WH_TIMER_ARM *arm = context;
    KIRQL old;
    BOOLEAN deliver;
    KeAcquireSpinLock(&timerLock, &old);
    deliver = arm->Timer->Arm == arm;
    arm->Delivering = deliver;
    KeReleaseSpinLock(&timerLock, old);
    if (deliver) arm->Routine(arm->Context, low, high);
    KeAcquireSpinLock(&timerLock, &old);
    arm->Delivering = FALSE;
    if (deliver && !arm->Period && arm->Timer->Arm == arm) disarm(arm->Timer);
    finishApc(arm, FALSE);
    KeReleaseSpinLock(&timerLock, old);
}

static VOID startClock(WH_TIMER_ARM *arm, LARGE_INTEGER due)
{
    ++arm->References;
    arm->ClockPending = TRUE;
    KeSetTimer(&arm->Clock, due, &arm->Dpc);
}

static VOID NTAPI expiry(PKDPC dpc, PVOID context, PVOID low, PVOID high)
{
    WH_TIMER_ARM *arm = context;
    WH_TIMER *timer = arm->Timer;
    LARGE_INTEGER due, fired;
    KIRQL old;
    (void)dpc;
    (void)low;
    (void)high;
    KeAcquireSpinLock(&timerLock, &old);
    arm->ClockPending = FALSE;
    if (timer->Arm == arm) {
        if (arm->SignalAtExpiry) KeSetEvent(&timer->Signal, IO_NO_INCREMENT, FALSE);
        arm->SignalAtExpiry = TRUE;
        if (arm->Routine && !arm->ApcPending) {
            KeQuerySystemTime(&fired);
            if (queueApc(&arm->Apc, (PVOID)(ULONG_PTR)fired.LowPart,
                (PVOID)(ULONG_PTR)(ULONG)fired.HighPart, IO_NO_INCREMENT)) {
                arm->ApcPending = TRUE;
                ++arm->References;
            } else {
                disarm(timer);
            }
        }
        if (timer->Arm == arm) {
            if (arm->Period) {
                due.QuadPart = -((LONGLONG)arm->Period * 10000);
                timer->Deadline = timerNow() - due.QuadPart;
                startClock(arm, due);
            } else if (!arm->ApcPending) {
                disarm(timer);
            }
        }
    }
    dropArm(arm);
    KeReleaseSpinLock(&timerLock, old);
}

static NTSTATUS NTAPI setTimer(HANDLE handle, PLARGE_INTEGER due, TIMER_APC routine,
    PVOID context, BOOLEAN wake, LONG period, PBOOLEAN previous)
{
    WH_TIMER_ARM *arm;
    WH_TIMER *timer;
    NTSTATUS status;
    LARGE_INTEGER when, systemTime;
    BOOLEAN wasSignalled = FALSE;
    LONGLONG now, delta;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (!due) return STATUS_INVALID_PARAMETER;
    if (period < 0) return STATUS_INVALID_PARAMETER_6;
    if (!isPrivate(handle)) {
        if (nativeSet351) {
            if (period) return STATUS_NOT_SUPPORTED;
            status = nativeSet351(handle, due, routine, routine ? context : NULL, FALSE, previous);
            return wake && status == STATUS_SUCCESS ? WAKE_IGNORED : status;
        }
        return foreignTimer(handle);
    }
    when = *due;
    KeAcquireSpinLock(&timerLock, &old);
    status = getTimer(handle, &timer);
    if (NT_SUCCESS(status)) ++timer->References;
    KeReleaseSpinLock(&timerLock, old);
    if (!NT_SUCCESS(status)) return status;
    arm = WhAlloc(NonPagedPool, sizeof(*arm));
    if (!arm) {
        status = STATUS_INSUFFICIENT_RESOURCES;
    } else {
        if (initTimer) initTimer(&arm->Clock, NotificationTimer);
        else KeInitializeTimer(&arm->Clock);
        KeInitializeDpc(&arm->Dpc, expiry, arm);
        arm->Timer = timer;
        arm->Routine = routine;
        arm->Context = context;
        arm->Period = period;
        arm->References = 1;
        if (routine) {
            arm->Thread = currentThread();
            status = ObReferenceObjectByPointer(arm->Thread, 0, NULL, KernelMode);
            if (NT_SUCCESS(status)) {
                arm->Driver = WhHoldDriverWork((PVOID)routine);
                /* The x86 KeInitializeApc exports on NT 3.1 (RVA 0x13b26),
                 * 3.50, 3.51 and 4.0 all translate selector 2 to the issuing
                 * thread's current APC environment, including when attached. */
                initApc(&arm->Apc, arm->Thread, CURRENT_APC_ENVIRONMENT, apcKernel, apcRundown,
                    apcNormal, KernelMode, arm);
            }
        }
    }
    KeAcquireSpinLock(&timerLock, &old);
    if (NT_SUCCESS(status)) {
        wasSignalled = (BOOLEAN)(KeResetEvent(&timer->Signal) != 0);
        disarm(timer);
        arm->OwnerChecked = checkingOwners;
        timer->Arm = arm;
        ++timer->Arms;
        now = timerNow();
        if (when.QuadPart >= 0) {
            KeQuerySystemTime(&systemTime);
            delta = when.QuadPart >= systemTime.QuadPart ? when.QuadPart - systemTime.QuadPart : 0;
        } else {
            delta = when.QuadPart < -WK_S64C(0x7fffffffffffffff) ? WK_S64C(0x7fffffffffffffff) : -when.QuadPart;
        }
        timer->Deadline = delta > WK_S64C(0x7fffffffffffffff) - now ? WK_S64C(0x7fffffffffffffff) : now + delta;
        arm->SignalAtExpiry = (BOOLEAN)(delta != 0);
        if (!delta) KeSetEvent(&timer->Signal, IO_NO_INCREMENT, FALSE);
        startClock(arm, when);
        if (routine) scheduleOwnerCheck();
        status = wake ? WAKE_IGNORED : STATUS_SUCCESS;
    } else {
        WhFree(arm);
    }
    dropTimer(timer);
    KeReleaseSpinLock(&timerLock, old);
    if (NT_SUCCESS(status) && previous) WhCopy(previous, &wasSignalled, sizeof(wasSignalled));
    return status;
}

static NTSTATUS NTAPI cancelTimer(HANDLE handle, PBOOLEAN previous)
{
    WH_TIMER *timer;
    BOOLEAN wasSignalled = FALSE;
    NTSTATUS status;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (!isPrivate(handle))
        return foreignTimer(handle);
    KeAcquireSpinLock(&timerLock, &old);
    status = getTimer(handle, &timer);
    if (NT_SUCCESS(status)) {
        wasSignalled = (BOOLEAN)(KeReadStateEvent(&timer->Signal) != 0);
        disarm(timer);
    }
    KeReleaseSpinLock(&timerLock, old);
    if (NT_SUCCESS(status) && previous) WhCopy(previous, &wasSignalled, sizeof(wasSignalled));
    return status;
}

static NTSTATUS NTAPI queryTimer(HANDLE handle, ULONG type, PVOID output, ULONG size, PULONG returned)
{
    WH_TIMER *timer;
    WH_TIMER_BASIC_INFORMATION value;
    NTSTATUS status;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (type) return STATUS_INVALID_INFO_CLASS;
    if (size != sizeof(value)) return STATUS_INFO_LENGTH_MISMATCH;
    if (!output) return STATUS_INVALID_PARAMETER;
    if (!isPrivate(handle)) return foreignTimer(handle);
    WhZero(&value, sizeof(value));
    KeAcquireSpinLock(&timerLock, &old);
    status = getTimer(handle, &timer);
    if (NT_SUCCESS(status)) {
        value.Remaining.QuadPart = timer->Deadline - timerNow();
        value.Signalled = (BOOLEAN)(KeReadStateEvent(&timer->Signal) != 0);
    }
    KeReleaseSpinLock(&timerLock, old);
    if (NT_SUCCESS(status)) {
        WhCopy(output, &value, sizeof(value));
        if (returned) *returned = sizeof(value);
    }
    return status;
}

static NTSTATUS NTAPI closeTimerHandle(HANDLE handle)
{
    WH_TIMER_HANDLE **link;
    KIRQL old;
    if (!isPrivate(handle)) return previousClose(handle);
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    KeAcquireSpinLock(&timerLock, &old);
    link = findHandle(handle, IoGetCurrentProcess(), KernelMode);
    if (link) dropHandle(link);
    KeReleaseSpinLock(&timerLock, old);
    return link ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

static NTSTATUS NTAPI referenceHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, POBJECT_HANDLE_INFORMATION information)
{
    WH_TIMER_HANDLE **link;
    NTSTATUS status;
    KIRQL old;
    PVOID result;
    OBJECT_HANDLE_INFORMATION info;
    if (!isPrivate(handle)) return ObReferenceObjectByHandle(handle, access, type, mode, object, information);
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (!object) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&timerLock, &old);
    link = findHandle(handle, IoGetCurrentProcess(), mode);
    if (!link) status = STATUS_INVALID_HANDLE;
    else if (type) status = STATUS_OBJECT_TYPE_MISMATCH;
    else if (!NT_SUCCESS(accessMask(&access)) || (mode != KernelMode && (access & ~(*link)->Access)))
        status = STATUS_ACCESS_DENIED;
    else {
        WH_TIMER_HANDLE *entry = *link;
        ++entry->Timer->References;
        result = &entry->Timer->Signal;
        info.GrantedAccess = entry->Access;
        info.HandleAttributes = entry->Attributes;
        status = STATUS_SUCCESS;
    }
    KeReleaseSpinLock(&timerLock, old);
    if (NT_SUCCESS(status)) {
        WhCopy(object, &result, sizeof(result));
        if (information) WhCopy(information, &info, sizeof(info));
    }
    return status;
}

static NTSTATUS NTAPI referencePointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    WH_TIMER *timer;
    KIRQL old;
    KeAcquireSpinLock(&timerLock, &old);
    timer = findPointer(object);
    if (timer && !type) ++timer->References;
    KeReleaseSpinLock(&timerLock, old);
    if (!timer) return ObReferenceObjectByPointer(object, access, type, mode);
    return type ? STATUS_OBJECT_TYPE_MISMATCH : STATUS_SUCCESS;
}

static LONG_PTR FASTCALL referenceObject(PVOID object)
{
    WH_TIMER *timer;
    LONG_PTR count = 0;
    KIRQL old;
    KeAcquireSpinLock(&timerLock, &old);
    timer = findPointer(object);
    if (timer) count = ++timer->References;
    KeReleaseSpinLock(&timerLock, old);
    if (timer) return count;
    if (nativeReference) return nativeReference(object);
    return NT_SUCCESS(ObReferenceObjectByPointer(object, 0, NULL, KernelMode));
}

static LONG_PTR FASTCALL dereferenceObject(PVOID object)
{
    WH_TIMER *timer;
    KIRQL old;
    KeAcquireSpinLock(&timerLock, &old);
    timer = findPointer(object);
    if (timer) {
        LONG_PTR count = timer->References - 1;
        dropTimer(timer);
        KeReleaseSpinLock(&timerLock, old);
        return count;
    }
    KeReleaseSpinLock(&timerLock, old);
    if (nativeDereference) return nativeDereference(object);
    ObDereferenceObject(object);
    return 1;
}

static VOID NTAPI dereferenceStdcall(PVOID object)
{
    dereferenceObject(object);
}

/* Referencing with a known dispatcher type avoids interpreting a file,
 * registry key or another executive object as a dispatcher header. */
static NTSTATUS referenceNativeWaitable(HANDLE handle, PVOID *object)
{
    NTSTATUS status;
    status = ObReferenceObjectByHandle(handle, SYNCHRONIZE, processType, KernelMode, object, NULL);
    if (status != STATUS_OBJECT_TYPE_MISMATCH) return status;
    status = ObReferenceObjectByHandle(handle, SYNCHRONIZE, threadType, KernelMode, object, NULL);
    if (status != STATUS_OBJECT_TYPE_MISMATCH) return status;
    if (eventType) {
        status = ObReferenceObjectByHandle(handle, SYNCHRONIZE, eventType, KernelMode, object, NULL);
        if (status != STATUS_OBJECT_TYPE_MISMATCH) return status;
    }
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS NTAPI waitOne(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    WH_TIMER *timer;
    NTSTATUS status;
    KIRQL old;
    /* The native Zw entry owns object-type handling and previous mode. */
    if (!isPrivate(handle))
        return nativeWaitOne ? nativeWaitOne(handle, alertable, timeout) : STATUS_NOT_SUPPORTED;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    KeAcquireSpinLock(&timerLock, &old);
    status = getTimer(handle, &timer);
    if (NT_SUCCESS(status)) ++timer->References;
    KeReleaseSpinLock(&timerLock, old);
    if (!NT_SUCCESS(status)) return status;
    status = KeWaitForSingleObject(&timer->Signal, Executive, KernelMode, alertable, timeout);
    dereferenceObject(&timer->Signal);
    return status;
}

static NTSTATUS NTAPI waitMany(ULONG count, PHANDLE values, WAIT_TYPE type,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PVOID objects[MAXIMUM_WAIT_OBJECTS];
    KWAIT_BLOCK stackBlocks[STACK_WAIT_BLOCKS];
    PKWAIT_BLOCK blocks = stackBlocks;
    WH_TIMER *timer;
    ULONG i, privateCount = 0;
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (!values || !count || count > MAXIMUM_WAIT_OBJECTS || (type != WaitAll && type != WaitAny))
        return STATUS_INVALID_PARAMETER;
    for (i = 0; i < count; ++i) if (isPrivate(values[i])) ++privateCount;
    if (!privateCount && nativeWaitMany) return nativeWaitMany(count, values, type, alertable, timeout);
    if (count > STACK_WAIT_BLOCKS) {
        blocks = WhAlloc(NonPagedPool, count * sizeof(*blocks));
        if (!blocks) return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0; i < count; ++i) {
        ULONG j;
        if (isPrivate(values[i])) {
            KeAcquireSpinLock(&timerLock, &old);
            status = getTimer(values[i], &timer);
            if (NT_SUCCESS(status)) {
                ++timer->References;
                objects[i] = &timer->Signal;
            }
            KeReleaseSpinLock(&timerLock, old);
        } else {
            status = referenceNativeWaitable(values[i], &objects[i]);
        }
        if (!NT_SUCCESS(status)) break;
        if (type != WaitAll) continue;
        for (j = 0; j < i && objects[j] != objects[i]; ++j) {}
        if (j < i) {
            ++i; /* The duplicate slot acquired its own reference. */
            status = STATUS_INVALID_PARAMETER_MIX;
            break;
        }
    }
    if (NT_SUCCESS(status))
        status = KeWaitForMultipleObjects(count, objects, type, Executive, KernelMode, alertable, timeout, blocks);
    while (i) dereferenceObject(objects[--i]);
    if (blocks != stackBlocks) WhFree(blocks);
    return status;
}

static NTSTATUS NTAPI duplicateHandle(HANDLE sourceProcess, HANDLE source, HANDLE targetProcess,
    PHANDLE output, ACCESS_MASK access, ULONG attributes, ULONG options)
{
    PVOID from = NULL, to = NULL;
    HANDLE result = NULL;
    WH_TIMER_HANDLE **link, *entry = NULL;
    NTSTATUS status;
    KIRQL old;
    if (!isPrivate(source)) return nativeDuplicate(sourceProcess, source, targetProcess,
        output, access, attributes, options);
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return BAD_IRQL;
    if (options & ~(DUPLICATE_SAME_ACCESS | DUPLICATE_SAME_ATTRIBUTES | DUPLICATE_CLOSE_SOURCE))
        return STATUS_INVALID_PARAMETER;
    status = ObReferenceObjectByHandle(sourceProcess, PROCESS_DUP_HANDLE, processType, KernelMode, &from, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (targetProcess) {
        status = ObReferenceObjectByHandle(targetProcess, PROCESS_DUP_HANDLE, processType, KernelMode, &to, NULL);
        if (NT_SUCCESS(status)) {
            entry = WhAlloc(NonPagedPool, sizeof(*entry));
            if (!entry) status = STATUS_INSUFFICIENT_RESOURCES;
        }
    } else if (!(options & DUPLICATE_CLOSE_SOURCE)) {
        status = STATUS_INVALID_PARAMETER;
    }
    KeAcquireSpinLock(&timerLock, &old);
    link = findHandle(source, from, KernelMode);
    if (!link) {
        status = STATUS_INVALID_HANDLE;
    } else {
        WH_TIMER_HANDLE *original = *link;
        if (NT_SUCCESS(status) && entry) {
            if (options & DUPLICATE_SAME_ACCESS) access = original->Access;
            if (options & DUPLICATE_SAME_ATTRIBUTES) attributes = original->Attributes;
            status = accessMask(&access);
            if (NT_SUCCESS(status) && (access & ~original->Access)) status = STATUS_ACCESS_DENIED;
            if (NT_SUCCESS(status)) {
                status = insertHandle(entry, original->Timer, to, access, attributes, &result);
                if (NT_SUCCESS(status)) entry = NULL;
            }
        }
        if (options & DUPLICATE_CLOSE_SOURCE) dropHandle(findHandle(source, from, KernelMode));
    }
    KeReleaseSpinLock(&timerLock, old);
    if (result && output) WhCopy(output, &result, sizeof(result));
    WhFree(entry);
    if (to) ObDereferenceObject(to);
    ObDereferenceObject(from);
    return status;
}

static POBJECT_TYPE lookupObjectType(const char *name)
{
    POBJECT_TYPE *type = (POBJECT_TYPE *)WhSystemData(name, sizeof(*type));
    return type ? *type : NULL;
}

VOID WhTimerInit(ULONG version, WH_CLOSE_HANDLE olderClose, WH_WAIT_HANDLE olderWait)
{
    TICK_INCREMENT getIncrement = (TICK_INCREMENT)WhSystemRoutine("KeQueryTimeIncrement");
    previousClose = olderClose;
    KeInitializeSpinLock(&timerLock);
    KeInitializeMutex(&timerNames, 0);
    nativeReference = (OBJECT_REFERENCE)WhSystemRoutine("ObfReferenceObject");
    nativeDereference = (OBJECT_REFERENCE)WhSystemRoutine("ObfDereferenceObject");
    checkingOwners = ownerCheckPending = FALSE;
    KeInitializeTimer(&ownerClock);
    KeInitializeDpc(&ownerDpc, checkOwners, NULL);
    currentThread = (CURRENT_THREAD)WhSystemRoutine("KeGetCurrentThread");
    initApc = (INIT_APC)WhSystemRoutine("KeInitializeApc");
    queueApc = (QUEUE_APC)WhSystemRoutine("KeInsertQueueApc");
    initTimer = (INIT_TIMER)WhSystemRoutine("KeInitializeTimerEx");
    /* NT 3.51 alone exports ZwSetTimer, with no period (stub RVA 1bb74).
     * None of the supported NT kernels exports ZwCancelTimer or ZwQueryTimer. */
    nativeSet351 = version == 0x0351 ? (SET_NATIVE_351)WhDirectKernelRoutine("ZwSetTimer") : NULL;
    queryTicks = (QUERY_TICKS)WhSystemRoutine("KeQueryTickCount");
    equalName = (EQUAL_NAME)WhSystemRoutine("RtlEqualUnicodeString");
    nativeDuplicate = (DUPLICATE)WhSystemRoutine("ZwDuplicateObject");
    /* NT 3.1 uses the trap when the direct kernel wait is absent. */
    nativeWaitOne = version >= 0x0350 ?
        (WH_WAIT_HANDLE)WhDirectKernelRoutine("ZwWaitForSingleObject") : olderWait;
    nativeWaitMany = version >= 0x0351 ?
        (WAIT_MANY)WhDirectKernelRoutine("ZwWaitForMultipleObjects") : NULL;
    processType = lookupObjectType("PsProcessType");
    threadType = lookupObjectType("PsThreadType");
    eventType = lookupObjectType("ExEventObjectType");
    increment = getIncrement ? getIncrement() : 0;
    timerReady = (BOOLEAN)(processType && threadType && currentThread && initApc && queueApc &&
        queryTicks && equalName && nativeDuplicate && previousClose && increment);
}

const WH_EXPORT WhTimerExports[] = {
    { "ZwCreateTimer", (PVOID)createTimer },
    { "ZwOpenTimer", (PVOID)openTimer },
    { "ZwSetTimer", (PVOID)setTimer },
    { "ZwCancelTimer", (PVOID)cancelTimer },
    { "ZwQueryTimer", (PVOID)queryTimer },
    { "ZwClose", (PVOID)closeTimerHandle },
    { "ZwDuplicateObject", (PVOID)duplicateHandle },
    { "ZwWaitForSingleObject", (PVOID)waitOne },
    { "ZwWaitForMultipleObjects", (PVOID)waitMany },
    { "ObReferenceObjectByHandle", (PVOID)referenceHandle },
    { "ObReferenceObjectByPointer", (PVOID)referencePointer },
    { "ObfReferenceObject", (PVOID)referenceObject },
    { "ObfDereferenceObject", (PVOID)dereferenceObject },
    { "ObDereferenceObject", (PVOID)dereferenceStdcall },
    { NULL, NULL }
};

BOOLEAN WhTimerAvailable(VOID)
{
    return timerReady;
}
