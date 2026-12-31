/* The small WDM 6.00 names of record 0218, exact on NT 3.1 to 4.0.
 * ABI and IRQL: WDK 7.1 inc/ddk/wdm.h. Contracts: Microsoft's reference
 * page of each routine.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WH_600MORE_TEST
#include "../qa/h600more_host.h"
#else
#include "host.h"
#endif
#include "h600more.h"
#include "../kernel/wkw120downcase.h"

/* ---------------------------------------------------- rundown protection */

/* The cell holds twice the number of holds (EX_RUNDOWN_COUNT_SHIFT) while
 * the object is live. Bit 0 (EX_RUNDOWN_ACTIVE) means that its run-down has
 * begun: alone when it has ended, else with the address of the waiting
 * thread's block, which takes over the count. */
#define RUNDOWN_ACTIVE 1L
#define RUNDOWN_MOST 0x7fffffffUL        /* holds that the cell can count */

typedef struct WH600_RUNDOWN_WAIT {
    volatile LONG Holds;
    KEVENT Done;
    struct WH600_RUNDOWN_WAIT *Others;      /* threads that began to wait after this one */
} WH600_RUNDOWN_WAIT;

/* Held by a thread that ends its wait or joins another's. The cell can be
 * pageable, so this is an event taken at APC_LEVEL, not a spin lock. */
static KEVENT rundownLock;
static KSPIN_LOCK containerLock;

VOID Wh600MoreInit(VOID)
{
    KeInitializeEvent(&rundownLock, SynchronizationEvent, TRUE);
    KeInitializeSpinLock(&containerLock);
}

static VOID lockRundown(PKIRQL old)
{
    KeRaiseIrql(APC_LEVEL, old);
    WhWaitForSingleObject(&rundownLock, Executive, KernelMode, FALSE, NULL);
}

static VOID unlockRundown(KIRQL old)
{
    KeSetEvent(&rundownLock, IO_NO_INCREMENT, FALSE);
    KeLowerIrql(old);
}

VOID FASTCALL Wh600RundownInitialize(PVOID rundown)
{
    *(volatile LONG *)rundown = 0;
}

VOID FASTCALL Wh600RundownCompleted(PVOID rundown)
{
    *(volatile LONG *)rundown = RUNDOWN_ACTIVE;
}

BOOLEAN FASTCALL Wh600RundownAcquireEx(PVOID rundown, ULONG count)
{
    volatile LONG *cell = rundown;
    LONG value = *cell, seen;
    while (!(value & RUNDOWN_ACTIVE)) {
        /* A count that went round would let the owner free what is in use. */
        if (count > RUNDOWN_MOST - ((ULONG)value >> 1)) return FALSE;
        seen = WhInterlockedCompareExchange(cell, value + (LONG)(count << 1), value);
        if (seen == value) return TRUE;
        value = seen;
    }
    return FALSE;
}

BOOLEAN FASTCALL Wh600RundownAcquire(PVOID rundown)
{
    return Wh600RundownAcquireEx(rundown, 1);
}

VOID FASTCALL Wh600RundownReleaseEx(PVOID rundown, ULONG count)
{
    volatile LONG *cell = rundown;
    WH600_RUNDOWN_WAIT *wait;
    LONG value, seen;
    if (!count) return;                 /* holds nothing, so no wait block either */
    value = *cell;
    while (!(value & RUNDOWN_ACTIVE)) {
        seen = WhInterlockedCompareExchange(cell, value - (LONG)(count << 1), value);
        if (seen == value) return;
        value = seen;
    }
    /* This hold keeps the waiting thread, and so its block, where they are. */
    wait = (WH600_RUNDOWN_WAIT *)(ULONG_PTR)(value & ~RUNDOWN_ACTIVE);
    if (WhInterlockedFetchAdd(&wait->Holds, -(LONG)count) == (LONG)count)
        KeSetEvent(&wait->Done, IO_NO_INCREMENT, FALSE);
}

VOID FASTCALL Wh600RundownRelease(PVOID rundown)
{
    Wh600RundownReleaseEx(rundown, 1);
}

/* Another thread waits, and may be about to return and free the cell. Join
 * its list while the cell still names its block, and read the cell no more. */
static VOID joinRundown(volatile LONG *cell, WH600_RUNDOWN_WAIT *wait)
{
    WH600_RUNDOWN_WAIT *first;
    BOOLEAN joined;
    KIRQL old;
    LONG value;
    lockRundown(&old);
    value = *cell;
    joined = (BOOLEAN)((value & RUNDOWN_ACTIVE) && value != RUNDOWN_ACTIVE);
    if (joined) {
        first = (WH600_RUNDOWN_WAIT *)(ULONG_PTR)(value & ~RUNDOWN_ACTIVE);
        wait->Others = first->Others;
        first->Others = wait;
    }
    unlockRundown(old);
    if (joined) WhWaitForSingleObject(&wait->Done, Executive, KernelMode, FALSE, NULL);
}

VOID FASTCALL Wh600RundownWait(PVOID rundown)
{
    volatile LONG *cell = rundown;
    WH600_RUNDOWN_WAIT wait, *other, *next;
    LONG value = *cell, seen;
    KIRQL old;
    KeInitializeEvent(&wait.Done, SynchronizationEvent, FALSE);
    wait.Others = NULL;
    while (!(value & RUNDOWN_ACTIVE)) {
        wait.Holds = (LONG)((ULONG)value >> 1);
        seen = WhInterlockedCompareExchange(cell,
            value ? (LONG)(ULONG_PTR)&wait | RUNDOWN_ACTIVE : RUNDOWN_ACTIVE, value);
        if (seen == value) break;
        value = seen;
    }
    if (!value || value == RUNDOWN_ACTIVE) return;
    if (value & RUNDOWN_ACTIVE) {
        joinRundown(cell, &wait);
        return;
    }
    WhWaitForSingleObject(&wait.Done, Executive, KernelMode, FALSE, NULL);
    /* No later wait or acquire may find this stack frame in the cell. */
    lockRundown(&old);
    *cell = RUNDOWN_ACTIVE;
    other = wait.Others;
    unlockRundown(old);
    for (; other; other = next) {
        next = other->Others;           /* its thread may go once it is told */
        KeSetEvent(&other->Done, IO_NO_INCREMENT, FALSE);
    }
}

/* The page takes every pool type. There is one session here, so a session pool
 * is the ordinary one. Of the flags beside the type these kernels know none:
 * the one with an effect, the raise, is done here. */
PVOID Wh600RundownAllocate(WH600_TAGGED_POOL allocate, ULONG type, ULONG tag)
{
    PVOID rundown;
    if ((type & 3) == 3) return NULL;           /* DontUseThisType and its aligned twin */
    rundown = allocate((POOL_TYPE)(type & 7), sizeof(ULONG_PTR), tag);
    if (rundown) Wh600RundownInitialize(rundown);
    else if (type & 16) ExRaiseStatus(STATUS_INSUFFICIENT_RESOURCES);
    return rundown;
}

/* -------------------------------------------------------------- forwards */

typedef NTSTATUS (NTAPI *BY_HANDLE)(HANDLE, ACCESS_MASK, PVOID, KPROCESSOR_MODE, PVOID *, PVOID);
typedef NTSTATUS (NTAPI *BY_POINTER)(PVOID, ACCESS_MASK, PVOID, KPROCESSOR_MODE);
typedef LONG_PTR (FASTCALL *COUNT_OBJECT)(PVOID);
typedef VOID (FASTCALL *USE_MUTEX)(PVOID);
typedef VOID (FASTCALL *TAKE_QUEUED)(PKSPIN_LOCK, PVOID);
typedef VOID (FASTCALL *DROP_QUEUED)(PVOID);
typedef BOOLEAN (NTAPI *SET_TIMER)(PVOID, LARGE_INTEGER, LONG, PVOID);
typedef NTSTATUS (NTAPI *FLOAT_STATE)(PVOID);

enum {
    BASE_BY_HANDLE, BASE_BY_POINTER, BASE_REFERENCE, BASE_DEREFERENCE, BASE_TAKE_MUTEX, BASE_DROP_MUTEX,
    BASE_TAKE_QUEUED, BASE_DROP_QUEUED, BASE_FLUSH_LIST, BASE_SET_TIMER,
    BASE_SAVE_FLOAT, BASE_RESTORE_FLOAT, BASES
};
static PVOID bases[BASES];

static BOOLEAN sameName(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return (BOOLEAN)(*a == *b);
}

BOOLEAN Wh600ForwardReady(const char *name, WH600_LOOKUP lookup)
{
    static const struct { const char *Name, *Base; ULONG Index; } forwards[] = {
        { "ObReferenceObjectByHandleWithTag", "ObReferenceObjectByHandle", BASE_BY_HANDLE },
        { "ObReferenceObjectByPointerWithTag", "ObReferenceObjectByPointer", BASE_BY_POINTER },
        { "ObfReferenceObjectWithTag", "ObfReferenceObject", BASE_REFERENCE },
        { "ObfDereferenceObjectWithTag", "ObfDereferenceObject", BASE_DEREFERENCE },
        { "KeAcquireGuardedMutexUnsafe", "ExAcquireFastMutexUnsafe", BASE_TAKE_MUTEX },
        { "KeReleaseGuardedMutexUnsafe", "ExReleaseFastMutexUnsafe", BASE_DROP_MUTEX },
        { "KeAcquireInStackQueuedSpinLockForDpc", "KeAcquireInStackQueuedSpinLock", BASE_TAKE_QUEUED },
        { "KeReleaseInStackQueuedSpinLockForDpc", "KeReleaseInStackQueuedSpinLock", BASE_DROP_QUEUED },
        { "ExInitializeLookasideListEx", "ExInterlockedFlushSList", BASE_FLUSH_LIST },
        { "ExDeleteLookasideListEx", "ExInterlockedFlushSList", BASE_FLUSH_LIST },
        { "ExFlushLookasideListEx", "ExInterlockedFlushSList", BASE_FLUSH_LIST },
        { "KeSetCoalescableTimer", "KeSetTimerEx", BASE_SET_TIMER },
        { "KeSaveExtendedProcessorState", "KeSaveFloatingPointState", BASE_SAVE_FLOAT },
        { "KeRestoreExtendedProcessorState", "KeRestoreFloatingPointState", BASE_RESTORE_FLOAT },
    };
    PVOID base;
    ULONG i;
    for (i = 0; i < sizeof(forwards) / sizeof(forwards[0]); ++i) {
        if (!sameName(forwards[i].Name, name)) continue;
        base = lookup(forwards[i].Base);
        /* A driver already bound to the name keeps what it was given. */
        if (base) bases[forwards[i].Index] = base;
        return (BOOLEAN)(base != NULL);
    }
    return FALSE;
}

NTSTATUS NTAPI Wh600ReferenceByHandleTag(HANDLE handle, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode,
    ULONG tag, PVOID *object, PVOID information)
{
    (void)tag;
    return ((BY_HANDLE)bases[BASE_BY_HANDLE])(handle, access, type, mode, object, information);
}

NTSTATUS NTAPI Wh600ReferenceByPointerTag(PVOID object, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode,
    ULONG tag)
{
    (void)tag;
    return ((BY_POINTER)bases[BASE_BY_POINTER])(object, access, type, mode);
}

LONG_PTR FASTCALL Wh600ReferenceTag(PVOID object, ULONG tag)
{
    (void)tag;
    return ((COUNT_OBJECT)bases[BASE_REFERENCE])(object);
}

LONG_PTR FASTCALL Wh600DereferenceTag(PVOID object, ULONG tag)
{
    (void)tag;
    return ((COUNT_OBJECT)bases[BASE_DEREFERENCE])(object);
}

/* A guarded region cannot be entered here, so the IRQL alone decides. */
BOOLEAN NTAPI Wh600AllApcsDisabled(VOID)
{
    return (BOOLEAN)(KeGetCurrentIrql() >= APC_LEVEL);
}

/* The guarded mutex is a fast mutex here, and a caller that may use this pair
 * is at APC_LEVEL already: neither form touches the IRQL. */
VOID FASTCALL Wh600AcquireMutexUnsafe(PVOID mutex)
{
    ((USE_MUTEX)bases[BASE_TAKE_MUTEX])(mutex);
}

VOID FASTCALL Wh600ReleaseMutexUnsafe(PVOID mutex)
{
    ((USE_MUTEX)bases[BASE_DROP_MUTEX])(mutex);
}

/* A threaded DPC runs at DISPATCH_LEVEL here, where these raise nothing. The
 * plain forms also hold for a caller below it. */
KIRQL FASTCALL Wh600AcquireLockForDpc(PKSPIN_LOCK lock)
{
    KIRQL old;
    KeAcquireSpinLock(lock, &old);
    return old;
}

VOID FASTCALL Wh600ReleaseLockForDpc(PKSPIN_LOCK lock, KIRQL old)
{
    KeReleaseSpinLock(lock, old);
}

VOID FASTCALL Wh600AcquireQueuedLockForDpc(PKSPIN_LOCK lock, PVOID handle)
{
    ((TAKE_QUEUED)bases[BASE_TAKE_QUEUED])(lock, handle);
}

VOID FASTCALL Wh600ReleaseQueuedLockForDpc(PVOID handle)
{
    ((DROP_QUEUED)bases[BASE_DROP_QUEUED])(handle);
}

PVOID Wh600FlushList(VOID)
{
    return bases[BASE_FLUSH_LIST];
}

/* The delay is one the caller allows, not one it asks for. A period above
 * MAXLONG is not a valid one. */
BOOLEAN NTAPI Wh600CoalescableTimer(PVOID timer, LARGE_INTEGER due, ULONG period, ULONG tolerance, PVOID dpc)
{
    (void)tolerance;
    return period <= 0x7fffffffUL ? ((SET_TIMER)bases[BASE_SET_TIMER])(timer, due, (LONG)period, dpc) : FALSE;
}

NTSTATUS Wh600InterruptAffinity(KAFFINITY connected, KAFFINITY active, KAFFINITY *mask)
{
    if (!connected) return STATUS_INVALID_PARAMETER;
    *mask = active ? connected & active : connected;
    return STATUS_SUCCESS;
}

/* The one feature that can be saved here is x87. These systems do not turn SSE
 * on and have no XSAVE, and where a driver has turned SSE on, its registers
 * cannot be kept: a call that asks for any other feature is refused. Not for
 * NT 4.0: hwdm600.c. */
#define XSTATE_LEGACY_FLOATING_POINT 1

NTSTATUS NTAPI Wh600SaveExtendedState(ULONGLONG mask, PVOID save)
{
    if (mask & ~(ULONGLONG)XSTATE_LEGACY_FLOATING_POINT) return STATUS_NOT_SUPPORTED;
    /* Nothing is asked for: the x87 state of the interrupted code stays in
     * use. A save of the host's has its entry's address in the first word. */
    if (!mask) {
        *(PVOID *)save = NULL;
        return STATUS_SUCCESS;
    }
    return ((FLOAT_STATE)bases[BASE_SAVE_FLOAT])(save);
}

VOID NTAPI Wh600RestoreExtendedState(PVOID save)
{
    if (*(PVOID *)save) ((FLOAT_STATE)bases[BASE_RESTORE_FLOAT])(save);
}

/* --------------------------------------------------- case, debugger, stack */

static WCHAR changeCase(WCHAR c, const WK_W120_CASE_RANGE *ranges, ULONG count)
{
    ULONG low = 0, high = count;
    while (low < high) {
        ULONG middle = low + (high - low) / 2;
        const WK_W120_CASE_RANGE *range = &ranges[middle];
        if (c < range->First) high = middle;
        else if (c > range->Last) low = middle + 1;
        else return (WCHAR)(((c - range->First) & range->StrideMask) ? c : c + range->Delta);
    }
    return c;
}

WCHAR NTAPI Wh600DowncaseChar(WCHAR c)
{
    return changeCase(c, WkW120Lowercase, sizeof(WkW120Lowercase) / sizeof(WkW120Lowercase[0]));
}

LONG NTAPI Wh600CompareStrings(const WCHAR *a, SIZE_T na, const WCHAR *b, SIZE_T nb, BOOLEAN ignoreCase)
{
    const ULONG count = sizeof(WkW120Uppercase) / sizeof(WkW120Uppercase[0]);
    SIZE_T i, common = na < nb ? na : nb;
    for (i = 0; i < common; ++i) {
        WCHAR x = a[i], y = b[i];
        if (ignoreCase && x != y) {
            x = changeCase(x, WkW120Uppercase, count);
            y = changeCase(y, WkW120Uppercase, count);
        }
        if (x != y) return (LONG)x - (LONG)y;
    }
    return (LONG)(na - nb);
}

/* KdBlockEnable of Windows: whether a program may enable the debugger later,
 * and in its high bit whether that is settled for good. On these systems
 * nothing can enable it later, so the value has no effect to give up. */
static volatile LONG blockEnable;

NTSTATUS Wh600KdOption(BOOLEAN debugger, ULONG option, ULONG inBytes, const VOID *in, ULONG outBytes,
    const VOID *out)
{
    LONG old;
    if (!debugger) return STATUS_DEBUGGER_INACTIVE;
    if (option) return STATUS_INVALID_INFO_CLASS;       /* 0: KD_OPTION_SET_BLOCK_ENABLE */
    if (inBytes != sizeof(BOOLEAN) || !in || outBytes || out) return STATUS_INVALID_PARAMETER;
    /* Once settled for good it stays, also for a call that began before. */
    do {
        old = blockEnable;
        if (old & 0x80) return STATUS_ACCESS_DENIED;
    } while (WhInterlockedCompareExchange(&blockEnable, *(const BOOLEAN *)in, old) != old);
    return STATUS_SUCCESS;
}

BOOLEAN Wh600NoDebugger(const volatile BOOLEAN *enabled, const volatile BOOLEAN *absent)
{
    if (!enabled || !*enabled) return TRUE;
    return (BOOLEAN)(absent && *absent);
}

ULONG Wh600WithinLimits(ULONG_PTR low, ULONG_PTR high, ULONG_PTR start, SIZE_T bytes)
{
    return start >= low && start <= high && bytes <= high - start;
}

/* ------------------------------------------------------------- containers */

/* IO_SESSION_STATE_NOTIFICATION and IO_SESSION_STATE_INFORMATION, WDK 7.1
 * wdm.h. The one class of container is the user session, and these systems
 * have none: a registration is kept, checked for a second one of its object
 * and never called. */
typedef struct {
    ULONG Size, Flags;
    PVOID Object;
    ULONG EventMask;
    PVOID Context;
} SESSION_NOTIFICATION;

typedef struct {
    ULONG SessionId, SessionState;
    BOOLEAN LocalSession;
} SESSION_INFORMATION;

typedef struct CONTAINER_REGISTRATION {
    struct CONTAINER_REGISTRATION *Next;
    PVOID Object;
} CONTAINER_REGISTRATION;

static CONTAINER_REGISTRATION *containers;

NTSTATUS NTAPI Wh600RegisterContainer(ULONG kind, PVOID callback, const VOID *information, ULONG bytes, PVOID *registration)
{
    const SESSION_NOTIFICATION *session = information;
    CONTAINER_REGISTRATION *made, *other;
    CSHORT type;
    KIRQL old;
    if (kind) return STATUS_INVALID_PARAMETER_1;        /* 0: IoSessionStateNotification */
    if (!session || bytes != sizeof(*session) || session->Size != sizeof(*session)) return STATUS_INVALID_PARAMETER_4;
    if (!session->Object) return STATUS_INVALID_PARAMETER_3;
    if (!callback || !registration) return STATUS_INVALID_PARAMETER;
    type = *(const CSHORT *)session->Object;
    if (type != IO_TYPE_DEVICE && type != IO_TYPE_DRIVER && type != IO_TYPE_FILE) return STATUS_INVALID_PARAMETER_3;
    made = WhAlloc(NonPagedPool, sizeof(*made));
    if (!made) return STATUS_INSUFFICIENT_RESOURCES;
    made->Object = session->Object;
    ObReferenceObjectByPointer(made->Object, 0, NULL, KernelMode);
    KeAcquireSpinLock(&containerLock, &old);
    for (other = containers; other && other->Object != made->Object; other = other->Next) ;
    if (!other) {
        made->Next = containers;
        containers = made;
    }
    KeReleaseSpinLock(&containerLock, old);
    if (other) {
        ObDereferenceObject(made->Object);
        WhFree(made);
        return STATUS_ALREADY_COMMITTED;
    }
    *registration = made;
    return STATUS_SUCCESS;
}

VOID NTAPI Wh600UnregisterContainer(PVOID registration)
{
    CONTAINER_REGISTRATION **link, *entry;
    KIRQL old;
    KeAcquireSpinLock(&containerLock, &old);
    for (link = &containers; (entry = *link) != NULL && entry != registration; link = &entry->Next) ;
    if (entry) *link = entry->Next;
    KeReleaseSpinLock(&containerLock, old);
    if (!entry) return;
    ObDereferenceObject(entry->Object);
    WhFree(entry);
}

/* Only a session's notification hands a driver a container to ask about. */
NTSTATUS NTAPI Wh600ContainerInformation(ULONG kind, PVOID container, PVOID buffer, ULONG bytes)
{
    (void)container; (void)buffer;
    if (kind) return STATUS_INVALID_PARAMETER_1;        /* 0: IoSessionStateInformation */
    if (bytes < sizeof(SESSION_INFORMATION)) return STATUS_INVALID_PARAMETER_4;
    return STATUS_INVALID_PARAMETER_2;
}

/* ------------------------------------------------- counters and requests */

BOOLEAN Wh600PcwTooMany(ULONG count, ULONG bytes)
{
    return (BOOLEAN)(count > 0xffffffffUL / bytes);
}

/* Only a counter set's callback is given a buffer to add to, for a reader of
 * the counters. There is no reader here and no callback is made, so a call
 * cannot have one. */
NTSTATUS NTAPI Wh600PcwAddInstance(PVOID buffer, PVOID name, ULONG id, ULONG count, PVOID data)
{
    (void)buffer; (void)name; (void)id; (void)count; (void)data;
    return STATUS_INVALID_PARAMETER_1;
}

ULONG Wh600TextBytes(PCWSTR text)
{
    ULONG chars = 0;
    if (!text) return 0;
    while (text[chars]) ++chars;
    return (chars + 1) * sizeof(WCHAR);
}

/* POWER_REQUEST_TYPE has three values (WDK 7.1 wdm.h). The page gives a driver
 * the one for the system, and Windows 7 refuses the other two. A request
 * holds off idle sleep, which these systems do not have, so the count is all
 * there is to keep. */
#define POWER_SYSTEM_REQUIRED 1

typedef struct {
    KSPIN_LOCK Lock;
    ULONG Active;
} WH600_POWER_REQUEST;

/* The page lets the reason be NULL. */
NTSTATUS NTAPI Wh600CreatePowerRequest(PVOID *request, PDEVICE_OBJECT device, PVOID reason)
{
    WH600_POWER_REQUEST *made;
    (void)reason;
    if (!request) return STATUS_INVALID_PARAMETER;
    *request = NULL;
    if (!device) return STATUS_INVALID_PARAMETER;
    made = WhAlloc(NonPagedPool, sizeof(*made));
    if (!made) return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeSpinLock(&made->Lock);
    made->Active = 0;
    *request = made;
    return STATUS_SUCCESS;
}

static NTSTATUS countRequest(WH600_POWER_REQUEST *request, ULONG type, BOOLEAN set)
{
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    if (!request) return STATUS_INVALID_PARAMETER;
    if (type != POWER_SYSTEM_REQUIRED) return STATUS_NOT_SUPPORTED;
    KeAcquireSpinLock(&request->Lock, &old);
    /* Windows 7 gives this status for a clear with no set before it. What a
     * full count gives is not known. */
    if (!set && !request->Active) status = STATUS_NOT_SUPPORTED;
    else if (set && request->Active == 0xffffffffUL) status = STATUS_INVALID_PARAMETER;
    else request->Active += set ? 1 : (ULONG)-1;
    KeReleaseSpinLock(&request->Lock, old);
    return status;
}

NTSTATUS NTAPI Wh600SetPowerRequest(PVOID request, ULONG type)
{
    return countRequest(request, type, TRUE);
}

NTSTATUS NTAPI Wh600ClearPowerRequest(PVOID request, ULONG type)
{
    return countRequest(request, type, FALSE);
}

VOID NTAPI Wh600DeletePowerRequest(PVOID request)
{
    if (request) WhFree(request);
}
