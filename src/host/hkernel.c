/* NT kernel and HAL services that WDM drivers import but NT 3.1 - 4.0 lack,
 * plus small runtime helpers shared by the host. */
#include "host.h"
#include "hdevqueue.h"
#include "hfsdpure.h"
#include "h600pure.h"
#include "hmsihlpr.h"
#include "hpure.h"
#include "hirp.h"
#include "hxpdata.h"
#include "htimerpure.h"
#include "htree.h"
#include "hirp.h"
#include "hpowerpure.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wkx86interlock.h"
#include "hkelegacy.h"
#include "hsuite.h"
#include "hqlock.h"
#include "hsynctimer.h"

#undef ExAllocatePoolWithTag
#undef ExFreePoolWithTag
#undef KeGetCurrentIrql
#undef KeInitializeEvent
NTKERNELAPI PVOID NTAPI ExAllocatePool(POOL_TYPE pool, SIZE_T bytes);
NTKERNELAPI PVOID NTAPI ExAllocatePoolWithQuota(POOL_TYPE pool, SIZE_T bytes);
NTKERNELAPI VOID NTAPI ExFreePool(PVOID block);
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode);
NTHALAPI KIRQL NTAPI KeGetCurrentIrql(void);
NTKERNELAPI PVOID NTAPI MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
NTKERNELAPI VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER time);

/* ---------------------------------------------------------------- runtime */

PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes)
{
    PVOID p = ExAllocatePool(pool, bytes ? bytes : 1);
    if (p) WhZero(p, bytes);
    return p;
}

void WhFree(PVOID block) { if (block) ExFreePool(block); }

void WhZero(PVOID block, SIZE_T bytes)
{
    PUCHAR p = block;
    while (bytes--) *p++ = 0;
}

void WhCopy(PVOID to, const VOID *from, SIZE_T bytes)
{
    PUCHAR d = to;
    const UCHAR *s = from;
    if (d < s) while (bytes--) *d++ = *s++;
    else if (d > s) { d += bytes; s += bytes; while (bytes--) *--d = *--s; }
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int WhStrICmp(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return lower((UCHAR)*a) - lower((UCHAR)*b);
}

SIZE_T WhStrLen(const char *text) { SIZE_T n = 0; while (text[n]) ++n; return n; }
SIZE_T WhWcsLen(PCWSTR text) { SIZE_T n = 0; while (text[n]) ++n; return n; }

void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity)
{
    SIZE_T i = 0;
    if (!capacity) return;
    while (from && from[i] && i + 1 < capacity) { to[i] = from[i]; ++i; }
    to[i] = 0;
}

void WhWcsAppend(PWCHAR to, PCWSTR from, SIZE_T capacity)
{
    SIZE_T n = WhWcsLen(to);
    if (n < capacity) WhWcsCopy(to + n, from, capacity - n);
}

void WhWcsAppendHex(PWCHAR to, ULONG value, int digits, SIZE_T capacity)
{
    WCHAR text[9];
    int i;
    if (digits > 8) digits = 8;
    for (i = digits - 1; i >= 0; --i, value >>= 4) text[i] = L"0123456789ABCDEF"[value & 15];
    text[digits] = 0;
    WhWcsAppend(to, text, capacity);
}

void WhWcsAppendDec(PWCHAR to, ULONG value, SIZE_T capacity)
{
    WCHAR text[12];
    int i = 11;
    text[i] = 0;
    do { text[--i] = (WCHAR)(L'0' + value % 10); value /= 10; } while (value);
    WhWcsAppend(to, text + i, capacity);
}

/* --------------------------------------------------------------- registry */

typedef struct {
    NTSTATUS (*Action)(PVOID);
    PVOID Context;
    NTSTATUS Code;
    BOOLEAN Raised;
} WH_RELAY;

static NTSTATUS relayOnThread(PVOID context)
{
    WH_RELAY *relay = context;
    NTSTATUS status;
    __try {
        status = relay->Action(relay->Context);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        relay->Code = GetExceptionCode();
        relay->Raised = TRUE;
        status = STATUS_UNSUCCESSFUL;
    }
    return status;
}

/* The action on a new thread; what it raises, on a caller's bad pointer, is
 * raised again here with its status, for the caller's handler. */
static NTSTATUS runRelayed(NTSTATUS (*action)(PVOID), PVOID context)
{
    WH_RELAY relay;
    NTSTATUS status;
    relay.Action = action;
    relay.Context = context;
    relay.Code = STATUS_SUCCESS;
    relay.Raised = FALSE;
    status = WhRunOnNewThread(relayOnThread, &relay);
    if (relay.Raised) ExRaiseStatus(relay.Code);
    return status;
}

/* The action here when the margin is left of this stack, else on a new
 * thread; where none can be made it is not run, and that is the answer. */
NTSTATUS WhRunWithStack(NTSTATUS (*action)(PVOID), PVOID context, ULONG margin)
{
    if (!WhReadOnNewThread(WhStackLeft(), margin)) return action(context);
    return runRelayed(action, context);
}

/* A write that makes a hive grow goes on into the file system, which can
 * need more than half of an NT 3.x kernel stack (8 KB). With less than the
 * margin left it runs on a new thread (design record 0204). Only for a
 * System process caller: the handles are its process's. */
BOOLEAN WhKeyWriteNeedsThread(void)
{
    static volatile LONG logged;
    ULONG left = WhStackLeft();
    if (!WhReadOnNewThread(left, WH_STACK_MARGIN) || IoGetCurrentProcess() != PsInitialSystemProcess) return FALSE;
    if (!logged && WhInterlockedAdd(&logged, 1) == 1)
        WhLog("host: registry writes on a new thread (%u bytes of stack left here)\n", left);
    return TRUE;
}

typedef struct {
    HANDLE Key;                     /* NULL: a key is made */
    PUNICODE_STRING Name;           /* the value's, or the new key's class */
    ULONG Title, Type, Bytes;
    PVOID Data;                     /* NULL with no Name: the key is flushed */
    PHANDLE Result;
    ACCESS_MASK Access;
    POBJECT_ATTRIBUTES Attributes;
    PULONG Disposition;
} WH_KEY_WRITE;

static NTSTATUS keyWriteOnThread(PVOID context)
{
    WH_KEY_WRITE *r = context;
    if (!r->Key) return ZwCreateKey(r->Result, r->Access, r->Attributes, r->Title, r->Name, r->Type, r->Disposition);
    if (r->Name) return ZwSetValueKey(r->Key, r->Name, r->Title, r->Type, r->Data, r->Bytes);
    return ZwFlushKey(r->Key);
}

NTSTATUS NTAPI WhSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG bytes)
{
    WH_KEY_WRITE r;
    if (!key || !name || !WhKeyWriteNeedsThread()) return ZwSetValueKey(key, name, title, type, data, bytes);
    WhZero(&r, sizeof(r));
    r.Key = key;
    r.Name = name;
    r.Title = title;
    r.Type = type;
    r.Data = data;
    r.Bytes = bytes;
    return runRelayed(keyWriteOnThread, &r);
}

/* The new key's owner and default protection are then the System process's:
 * for the host's own keys, or a caller that has seen that it does not
 * impersonate (hreg.c). */
NTSTATUS NTAPI WhCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, ULONG title,
                           PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    WH_KEY_WRITE r;
    if (!WhKeyWriteNeedsThread()) return ZwCreateKey(result, access, attributes, title, className, options, disposition);
    WhZero(&r, sizeof(r));
    r.Result = result;
    r.Access = access;
    r.Attributes = attributes;
    r.Title = title;
    r.Name = className;
    r.Type = options;
    r.Disposition = disposition;
    return runRelayed(keyWriteOnThread, &r);
}

NTSTATUS WhFlushKey(HANDLE key)
{
    WH_KEY_WRITE r;
    if (!key || !WhKeyWriteNeedsThread()) return ZwFlushKey(key);
    WhZero(&r, sizeof(r));
    r.Key = key;
    return runRelayed(keyWriteOnThread, &r);
}

NTSTATUS WhOpenKeyAccess(PHANDLE key, HANDLE root, PCWSTR path, BOOLEAN create, ACCESS_MASK access)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    ULONG disposition;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
    if (create)
        return WhCreateKey(key, access, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, &disposition);
    return ZwOpenKey(key, access, &attributes);
}

NTSTATUS WhOpenKey(PHANDLE key, HANDLE root, PCWSTR path, BOOLEAN create)
{
    return WhOpenKeyAccess(key, root, path, create, KEY_ALL_ACCESS);
}

NTSTATUS WhOpenServiceKey(PHANDLE key, PUNICODE_STRING name)
{
    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(&attributes, name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return ZwOpenKey(key, KEY_READ, &attributes);
}

NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    UNICODE_STRING value;
    RtlInitUnicodeString(&value, name);
    return WhSetValueKey(key, &value, 0, type, (PVOID)data, bytes);
}

NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    UNICODE_STRING value;
    KEY_VALUE_PARTIAL_INFORMATION *info;
    ULONG size = sizeof(*info) + *bytes, got;
    NTSTATUS status;
    RtlInitUnicodeString(&value, name);
    info = WhAlloc(PagedPool, size);
    if (!info) return STATUS_INSUFFICIENT_RESOURCES;
    status = ZwQueryValueKey(key, &value, KeyValuePartialInformation, info, size, &got);
    if (NT_SUCCESS(status)) {
        if (info->DataLength > *bytes) status = STATUS_BUFFER_OVERFLOW;
        else WhCopy(data, info->Data, info->DataLength);
        *bytes = info->DataLength;
        if (type) *type = info->Type;
    } else if ((status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) &&
               got > FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)) {
        /* Too small: the size the value needs, for the caller to ask again. */
        *bytes = got - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
        status = STATUS_BUFFER_OVERFLOW;
    }
    WhFree(info);
    return status;
}

/* ------------------------------------------------------------ pool, Ex, Ob */

static PVOID NTAPI exAllocatePoolWithTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag)
{
    (void)tag;
    return ExAllocatePool(pool, bytes);
}

static PVOID NTAPI exAllocatePoolWithQuotaTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag)
{
    (void)tag;
    return ExAllocatePoolWithQuota(pool, bytes);
}

static VOID NTAPI exFreePoolWithTag(PVOID block, ULONG tag) { (void)tag; ExFreePool(block); }

static WK_X86_INTERLOCK interlockMode;

BOOLEAN WhInterlockedSupported(void)
{
    static volatile LONG logged;

    if (interlockMode != WK_X86_INTERLOCK_REFUSE) return TRUE;
    if (!WK_XCHG(&logged, 1))
        WhLog("host: interlocked operation on a multiprocessor 386 not supported\n");
    return FALSE;
}

BOOLEAN WhInterlockedInit(void)
{
    WhX86Init();
    interlockMode = WkX86InterlockMode(WhX86PageCache(), WhProcessorCount(NULL));
    return WhInterlockedSupported();
}

/* Host startup must admit the CPU before any of these operations run. */
LONG WhInterlockedAdd(volatile LONG *value, LONG add)
{
    return WkX86Add(interlockMode, value, add);
}
LONG WhInterlockedFetchAdd(volatile LONG *v, LONG x)
{
    return WkX86FetchAdd(interlockMode, v, x);
}
LONG WhInterlockedCompareExchange(volatile LONG *v, LONG x, LONG c)
{
    return WkX86CompareExchange(interlockMode, v, x, c);
}

static LONG __fastcall interlockedIncrement(volatile LONG *v)
{
    return WkX86Add(interlockMode, v, 1);
}

static LONG __fastcall interlockedDecrement(volatile LONG *v)
{
    return WkX86Add(interlockMode, v, -1);
}

static LONG __fastcall interlockedExchange(volatile LONG *v, LONG x) { return WK_XCHG(v, x); }

static LONG __fastcall interlockedExchangeAdd(volatile LONG *v, LONG x)
{
    return WkX86FetchAdd(interlockMode, v, x);
}

static LONG __fastcall interlockedCompareExchange(volatile LONG *v, LONG x, LONG c)
{
    return WkX86CompareExchange(interlockMode, v, x, c);
}

static LONG_PTR __fastcall obfReferenceObject(PVOID object)
{
    ObReferenceObjectByPointer(object, 0, NULL, KernelMode);
    return 1;
}

static LONG_PTR __fastcall obfDereferenceObject(PVOID object)
{
    ObDereferenceObject(object);
    return 1;
}

static NTSTATUS __fastcall iofCallDriver(PDEVICE_OBJECT device, PIRP irp) { return WhCallDriver(device, irp); }
static VOID __fastcall iofCompleteRequest(PIRP irp, CCHAR boost) { IoCompleteRequest(irp, boost); }

static VOID __fastcall kefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { KeAcquireSpinLockAtDpcLevel(lock); }
static VOID __fastcall kefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { KeReleaseSpinLockFromDpcLevel(lock); }

static KIRQL __fastcall kfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old;
    KeAcquireSpinLock(lock, &old);
    return old;
}

static VOID __fastcall kfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { KeReleaseSpinLock(lock, old); }

static KIRQL __fastcall kfRaiseIrql(KIRQL level)
{
    KIRQL old;
    KeRaiseIrql(level, &old);
    return old;
}

static VOID __fastcall kfLowerIrql(KIRQL level) { KeLowerIrql(level); }

static KIRQL NTAPI keRaiseIrqlToDpcLevel(void) { return kfRaiseIrql(DISPATCH_LEVEL); }

/* FAST_MUTEX as initialized by the DDK's inline ExInitializeFastMutex. */
static VOID __fastcall exAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    KeRaiseIrql(APC_LEVEL, &old);
    if (WhInterlockedFetchAdd(&mutex->Count, -1) != 1) {
        ++mutex->Contention;
        WhWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    }
    mutex->Owner = (PKTHREAD)1;
    mutex->OldIrql = old;
}

static VOID __fastcall exReleaseFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = (KIRQL)mutex->OldIrql;
    mutex->Owner = NULL;
    if (WhInterlockedFetchAdd(&mutex->Count, 1) != 0)
        KeSetEvent(&mutex->Event, 0, FALSE);
    KeLowerIrql(old);
}

VOID WhExAcquireFastMutex(PFAST_MUTEX mutex) { exAcquireFastMutex(mutex); }
VOID WhExReleaseFastMutex(PFAST_MUTEX mutex) { exReleaseFastMutex(mutex); }

static VOID __fastcall exAcquireFastMutexUnsafe(PFAST_MUTEX mutex)
{
    if (WhInterlockedFetchAdd(&mutex->Count, -1) != 1)
        WhWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    mutex->Owner = (PKTHREAD)1;
}

static VOID __fastcall exReleaseFastMutexUnsafe(PFAST_MUTEX mutex)
{
    mutex->Owner = NULL;
    if (WhInterlockedFetchAdd(&mutex->Count, 1) != 0)
        KeSetEvent(&mutex->Event, 0, FALSE);
}

/* ------------------------------------------------------------------ Ke */


/* Periodic timers: the host re-arms a one-shot timer from its own DPC.
 * KeSetTimer and KeCancelTimer both allow DISPATCH_LEVEL (Windows 2000
 * DDK, Driver Development Reference, their kernel-mode support entries).
 * Each arm owns its private DPC until native cancellation or expiration. */
typedef struct WH_TIMER {
    struct WH_TIMER *Next;
    PKTIMER Timer;
    PKDPC UserDpc;
    KDPC Dpc;
    LONG Period;
} WH_TIMER;
static WH_TIMER *timers;
static KSPIN_LOCK timerLock;

static VOID NTAPI periodicDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    WH_TIMER *t = context;
    LARGE_INTEGER due;
    BOOLEAN rearm;
    (void)dpc;

    KeAcquireSpinLockAtDpcLevel(&timerLock);
    rearm = WhTimerRearmDue(t->Period, &due);
    if (rearm) {
        KeSetTimer(t->Timer, due, &t->Dpc);
        /* Queue the driver's DPC as native expiry would. It may already
         * be queued or running when the driver cancels the timer. */
        if (t->UserDpc) KeInsertQueueDpc(t->UserDpc, a1, a2);
    }
    KeReleaseSpinLockFromDpcLevel(&timerLock);
    if (!rearm) WhFree(t);
}

/* Keep only current generations in the table. An expired generation whose
 * DPC has not taken the lock still owns its record until it observes zero. */
static WH_TIMER *retireTimer(PKTIMER timer)
{
    WH_TIMER **link;
    WH_TIMER *t;
    for (link = &timers; (t = *link) != NULL; link = &t->Next) {
        if (t->Timer == timer) {
            *link = t->Next;
            t->Period = 0;
            return t;
        }
    }
    return NULL;
}

typedef struct WH_SYNC_PERIOD {
    WH_SYNC_TIMER_ENTRY Link;
    KTIMER Cadence;
    KDPC Dpc;
    PKDPC UserDpc;
    ULONGLONG Deadline, Period;
    LONGLONG FirstAbsolute;
    BOOLEAN InitialSignalDelivered;
} WH_SYNC_PERIOD;

static WH_SYNC_TIMER_ENTRY *syncPeriods;
static UCHAR syncTag;
static BOOLEAN syncTimersAvailable;
static ULONGLONG (NTAPI *syncInterruptTime)(VOID);

/* Called with timerLock held. A queued or running DPC owns the detached
 * record whenever the native timer was already off its queue. */
static BOOLEAN detachSyncPeriod(PKTIMER timer)
{
    WH_SYNC_PERIOD *entry = (WH_SYNC_PERIOD *)WhDetachSyncTimer(&syncPeriods, timer);
    if (!entry) return FALSE;
    if (KeCancelTimer(&entry->Cadence)) WhFree(entry);
    return TRUE;
}

static VOID NTAPI syncPeriodDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    WH_SYNC_PERIOD *entry = context;
    KIRQL old;
    LARGE_INTEGER due;
    ULONGLONG now;
    BOOLEAN signal;
    (void)dpc;
    KeAcquireSpinLock(&timerLock, &old);
    if (!entry->Link.Timer) {
        KeReleaseSpinLock(&timerLock, old);
        WhFree(entry);
        return;
    }
    now = syncInterruptTime();
    if (entry->FirstAbsolute) {
        LARGE_INTEGER systemTime;
        KeQuerySystemTime(&systemTime);
        /* The native first arm follows wall-clock changes until it fires. */
        entry->Deadline = now;
        if (systemTime.QuadPart > entry->FirstAbsolute)
            entry->Deadline -= systemTime.QuadPart - entry->FirstAbsolute;
        entry->FirstAbsolute = 0;
    }
    signal = (BOOLEAN)WhAdvanceSyncTimer(&entry->Deadline, now, entry->Period,
                                         entry->InitialSignalDelivered);
    due.QuadPart = (LONGLONG)(now - entry->Deadline);
    KeSetTimer(&entry->Cadence, due, &entry->Dpc);
    if (signal) KeSetEvent((PKEVENT)entry->Link.Timer, 0, FALSE);
    entry->InitialSignalDelivered = FALSE;
    if (entry->UserDpc) KeInsertQueueDpc(entry->UserDpc, a1, a2);
    KeReleaseSpinLock(&timerLock, old);
}

static BOOLEAN isLegacySyncTimer(PKTIMER timer)
{
    return syncTimersAvailable && timer->Header.Type == syncTag;
}

static VOID NTAPI keInitializeTimerEx(PKTIMER timer, TIMER_TYPE type)
{
    KeInitializeTimer(timer);
    timer->Header.Type = (UCHAR)WhSyncTimerTag(timer->Header.Type, syncTag,
                                              syncTimersAvailable && type == SynchronizationTimer);
}

VOID WhLegacyTimerInit(VOID)
{
    KEVENT event;
    KTIMER timer;
    PVOID objects[2];
    LARGE_INTEGER zero;
    NTSTATUS before, satisfied, after;
    if (WhNtVersion < 0x0310 || WhNtVersion >= 0x0400 ||
        WhSystemRoutine("KeInitializeTimerEx")) return;
    syncInterruptTime = (ULONGLONG (NTAPI *)(VOID))WhResolveImport("ntoskrnl.exe", "KeQueryInterruptTime");

    KeInitializeEvent(&event, SynchronizationEvent, TRUE);
    syncTag = event.Header.Type;
    KeInitializeTimer(&timer);
    if (syncTag != timer.Header.Type) {
        timer.Header.Type = syncTag;
        zero.QuadPart = 0;
        objects[0] = &event;
        objects[1] = &timer;
        before = KeWaitForMultipleObjects(2, objects, WaitAll, Executive, KernelMode, FALSE, &zero, NULL);
        KeSetTimer(&timer, zero, NULL);
        satisfied = KeWaitForMultipleObjects(2, objects, WaitAll, Executive, KernelMode, FALSE, &zero, NULL);
        after = KeWaitForMultipleObjects(2, objects, WaitAny, Executive, KernelMode, FALSE, &zero, NULL);
        KeCancelTimer(&timer);
        KeSetEvent((PKEVENT)&timer, 0, FALSE);
        syncTimersAvailable = before == STATUS_TIMEOUT && satisfied == STATUS_SUCCESS && after == STATUS_TIMEOUT &&
            KeWaitForSingleObject(&timer, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS &&
            KeWaitForSingleObject(&timer, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT;
    }
    if (!syncTimersAvailable)
        WhLog("host: KeInitializeTimerEx: synchronization dispatcher check failed\n");
}

static BOOLEAN NTAPI keSetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc);

/* A one-shot arm also retires a host periodic record of the timer. */
static BOOLEAN NTAPI keSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    BOOLEAN wasPeriodic, wasQueued;
    KIRQL old;
    if (!isLegacySyncTimer(timer)) return keSetTimerEx(timer, due, 0, dpc);
    KeAcquireSpinLock(&timerLock, &old);
    wasPeriodic = detachSyncPeriod(timer);
    wasQueued = KeSetTimer(timer, due, dpc);
    KeReleaseSpinLock(&timerLock, old);
    return wasPeriodic || wasQueued;
}

static BOOLEAN setSyncPeriod(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    WH_SYNC_PERIOD *entry = WhAlloc(NonPagedPool, sizeof(*entry));
    BOOLEAN wasPeriodic, wasQueued;
    KIRQL old;
    LARGE_INTEGER systemTime;
    ULONGLONG delay = 0;
    if (!entry || !syncInterruptTime) {
        WhFree(entry);
        WhLog("host: KeSetTimerEx: %s, synchronization timer armed once\n",
              syncInterruptTime ? "no pool for periodic timer" : "no interrupt clock");
        return keSetTimer(timer, due, dpc);
    }
    entry->Link.Timer = timer;
    entry->UserDpc = dpc;
    entry->Period = (ULONGLONG)period * 10000;
    KeInitializeTimer(&entry->Cadence);
    KeInitializeDpc(&entry->Dpc, syncPeriodDpc, entry);
    KeAcquireSpinLock(&timerLock, &old);
    wasPeriodic = detachSyncPeriod(timer);
    wasQueued = KeCancelTimer(timer);
    KeResetEvent((PKEVENT)timer);
    entry->Link.Next = syncPeriods;
    syncPeriods = &entry->Link;
    if (due.QuadPart < 0) {
        delay = 0 - (ULONGLONG)due.QuadPart;
    } else if (due.QuadPart) {
        KeQuerySystemTime(&systemTime);
        if (due.QuadPart > systemTime.QuadPart) entry->FirstAbsolute = due.QuadPart;
    }
    entry->Deadline = syncInterruptTime() + delay;
    KeSetTimer(&entry->Cadence, due, &entry->Dpc);
    if (KeReadStateTimer(&entry->Cadence)) {
        KeSetEvent((PKEVENT)timer, 0, FALSE);
        entry->InitialSignalDelivered = TRUE;
    }
    KeReleaseSpinLock(&timerLock, old);
    return wasPeriodic || wasQueued;
}

static BOOLEAN NTAPI keSetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    KIRQL old;
    WH_TIMER *t = NULL;
    WH_TIMER *retired;
    BOOLEAN queued;

    if (isLegacySyncTimer(timer))
        return period > 0 ? setSyncPeriod(timer, due, period, dpc) : keSetTimer(timer, due, dpc);
    if (period) {
        t = WhAlloc(NonPagedPool, sizeof(*t));
        if (t) {
            t->Timer = timer;
            t->Period = period;
            t->UserDpc = dpc;
            KeInitializeDpc(&t->Dpc, periodicDpc, t);
        } else {
            /* The return value reports previous queue state. Preserve
             * the first expiration and make the loss of rearm visible. */
            DbgPrint("WINWDM: KeSetTimerEx could only arm a one-shot timer\n");
        }
    }

    KeAcquireSpinLock(&timerLock, &old);
    retired = retireTimer(timer);
    if (t) {
        t->Next = timers;
        timers = t;
        dpc = &t->Dpc;
    }
    queued = KeSetTimer(timer, due, dpc);
    KeReleaseSpinLock(&timerLock, old);
    if (queued && retired) WhFree(retired);
    return queued;
}

static BOOLEAN NTAPI keCancelTimer(PKTIMER timer)
{
    KIRQL old;
    WH_TIMER *t;
    BOOLEAN queued;

    KeAcquireSpinLock(&timerLock, &old);
    if (isLegacySyncTimer(timer)) {
        BOOLEAN wasQueued = detachSyncPeriod(timer) || KeCancelTimer(timer);
        KeReleaseSpinLock(&timerLock, old);
        return wasQueued;
    }
    t = retireTimer(timer);
    queued = KeCancelTimer(timer);
    KeReleaseSpinLock(&timerLock, old);
    if (queued && t) WhFree(t);
    return queued;
}

PVOID WhLegacyTimerInitializer(void)
{
    return syncTimersAvailable ? (PVOID)keInitializeTimerEx : NULL;
}

PVOID WhLegacyTimerOverride(const char *name)
{
    if (WhNtVersion >= 0x0400) return NULL;
    /* Both also retire the host's periodic record (KeSetTimerEx is the
     * host's only where the kernel lacks it, below NT 4.0). */
    if (!WhStrICmp(name, "KeCancelTimer")) return (PVOID)keCancelTimer;
    if (!WhStrICmp(name, "KeSetTimer")) return (PVOID)keSetTimer;
    return NULL;
}

/* ------------------------------------------------------------------ Io */

static PIRP NTAPI ioBuildAsynchronousFsdRequest(ULONG major, PDEVICE_OBJECT device,
                                               PVOID buffer, ULONG length,
                                               PLARGE_INTEGER offset, PIO_STATUS_BLOCK iosb)
{
    LARGE_INTEGER zero;
    ULONG buildMajor = WhFsdBuildMajor(major, &buffer, length);
    PIRP irp = IoBuildAsynchronousFsdRequest(buildMajor, device, buffer, length,
                                            WhFsdOffset(offset, &zero), iosb);
    if (irp && major != buildMajor)
        IoGetNextIrpStackLocation(irp)->MajorFunction = (UCHAR)major;
    return irp;
}

static PIRP NTAPI ioBuildSynchronousFsdRequest(ULONG major, PDEVICE_OBJECT device,
                                              PVOID buffer, ULONG length,
                                              PLARGE_INTEGER offset, PKEVENT event,
                                              PIO_STATUS_BLOCK iosb)
{
    LARGE_INTEGER zero;
    ULONG buildMajor = WhFsdBuildMajor(major, &buffer, length);
    PIRP irp = IoBuildSynchronousFsdRequest(buildMajor, device, buffer, length,
                                           WhFsdOffset(offset, &zero), event, iosb);
    if (irp && major != buildMajor)
        IoGetNextIrpStackLocation(irp)->MajorFunction = (UCHAR)major;
    return irp;
}

const WH_EXPORT WhFsdOverride[] = {
    { "IoBuildAsynchronousFsdRequest", (PVOID)ioBuildAsynchronousFsdRequest },
    { "IoBuildSynchronousFsdRequest", (PVOID)ioBuildSynchronousFsdRequest },
    { NULL, NULL }
};

static NTSTATUS NTAPI ioWmiRegistrationControl(PDEVICE_OBJECT device, ULONG action)
{
    (void)device; (void)action;
    return STATUS_SUCCESS;
}

/* The host reports Windows 2000's WDM 1.10 on NT 3.1 - 4.0 (maintainers:
 * "Report 1.10 (Recommended)"; design record 0003): the drivers it hosts
 * take their NT paths, not the Windows 98 ones that WDM 1.00 selects, and
 * the host gives those paths the Plug and Play manager they expect. Its
 * USBD stand-in reports Windows 2000's USBDI version to match. */
static BOOLEAN NTAPI ioIsWdmVersionAvailable(UCHAR major, UCHAR minor)
{
    return (BOOLEAN)WhLevelAvailable(WhSystemLevel, major, minor);
}

/* The system-wide answer, which MmGetSystemRoutineAddress and an image bound
 * by no choice of its own get: the host's level unless the system-wide value
 * lowers it (design record 0006, section 3, point 5). */
unsigned WhSystemLevel = WH_LEVEL_HOST;

/* One fixed routine per level, to which the loader binds each image's import:
 * no caller's address is looked at (question 50). */
static BOOLEAN NTAPI wdmLevelNone(UCHAR major, UCHAR minor) { (void)major; (void)minor; return FALSE; }
static BOOLEAN NTAPI wdmLevel10(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_10, major, minor); }
static BOOLEAN NTAPI wdmLevel105(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_105, major, minor); }
static BOOLEAN NTAPI wdmLevel110(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_110, major, minor); }
static BOOLEAN NTAPI wdmLevel120(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_120, major, minor); }
static BOOLEAN NTAPI wdmLevel600(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_600, major, minor); }

PVOID WhLevelRoutine(unsigned level)
{
    if (level == WH_LEVEL_600) return (PVOID)wdmLevel600;
    if (level == WH_LEVEL_NONE) return (PVOID)wdmLevelNone;
    return level == WH_LEVEL_10 ? (PVOID)wdmLevel10 : level == WH_LEVEL_105 ? (PVOID)wdmLevel105 : level == WH_LEVEL_120 ? (PVOID)wdmLevel120 : (PVOID)wdmLevel110;
}

static PDEVICE_OBJECT topOf(PDEVICE_OBJECT device)
{
    while (device->AttachedDevice) device = device->AttachedDevice;
    return device;
}

PDEVICE_OBJECT NTAPI WhIoGetAttachedDevice(PDEVICE_OBJECT device);
PDEVICE_OBJECT NTAPI WhIoGetAttachedDeviceReference(PDEVICE_OBJECT device);

/* Publication and lookup share WhGlobalLock with the hosted driver list.
 * Allocate outside the lock; insertion is the point that decides collisions.
 * Driver extension DDI: Windows 2000 DDK ntddk.h. */
static WH_EXTENSION *findDriverExtension(WH_DRIVER *driver, PVOID id)
{
    WH_EXTENSION *e;
    for (e = driver->Extensions; e; e = e->Next)
        if (e->Id == id) return e;
    return NULL;
}

static NTSTATUS NTAPI ioAllocateDriverObjectExtension(PDRIVER_OBJECT object, PVOID id, ULONG size, PVOID *out)
{
    WH_DRIVER *driver;
    WH_EXTENSION *e;
    KIRQL old;
    NTSTATUS status;
    *out = NULL;
    if (size > (SIZE_T)-1 - sizeof(*e)) return STATUS_INSUFFICIENT_RESOURCES;
    e = WhAlloc(NonPagedPool, sizeof(*e) + size);
    if (!e) return STATUS_INSUFFICIENT_RESOURCES;
    e->Id = id;
    e->Size = size;
    WhZero(e + 1, size);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(object);
    if (!driver) status = STATUS_INVALID_PARAMETER;
    else if (findDriverExtension(driver, id)) status = STATUS_OBJECT_NAME_COLLISION;
    else {
        e->Next = driver->Extensions;
        driver->Extensions = e;
        *out = e + 1;
        status = STATUS_SUCCESS;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (!NT_SUCCESS(status)) WhFree(e);
    return status;
}

static PVOID NTAPI ioGetDriverObjectExtension(PDRIVER_OBJECT object, PVOID id)
{
    WH_DRIVER *driver;
    WH_EXTENSION *e;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver = WhDriverFromObject(object);
    e = driver ? findDriverExtension(driver, id) : NULL;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return e ? e + 1 : NULL;
}

typedef VOID (NTAPI *WH_WORKITEM_ROUTINE)(PDEVICE_OBJECT, PVOID);
typedef struct {
    WORK_QUEUE_ITEM Item;
    PVOID Object;
    WH_WORKITEM_ROUTINE Routine;
    WH_WORKITEM_EX_ROUTINE RoutineEx;
    PVOID Context;
    WH_DRIVER *Owner;
    WH_DRIVER *ObjectOwner;
    BOOLEAN Referenced;
    volatile LONG Queued;
} WH_WORKITEM;

static VOID NTAPI workItemThunk(PVOID context)
{
    WH_WORKITEM *w = context;
    PVOID object = w->Object, argument = w->Context;
    WH_DRIVER *owner = w->Owner, *objectOwner = w->ObjectOwner;
    WH_WORKITEM_ROUTINE routine = w->Routine;
    WH_WORKITEM_EX_ROUTINE routineEx = w->RoutineEx;
    BOOLEAN referenced = w->Referenced;
    /* A running callback can free or requeue the item. Keep the previous
     * dispatch's references and arguments in locals before publishing it. */
    WK_XCHG(&w->Queued, 0);
    if (routineEx) routineEx(object, argument, w);
    else routine(object, argument);
    if (referenced) ObDereferenceObject(object);
    WhDropDriverWork(objectOwner);
    WhDropDriverWork(owner);
}

ULONG WhWorkItemSize(void) { return sizeof(WH_WORKITEM); }

VOID WhInitializeWorkItem(PVOID item, PVOID ioObject)
{
    WH_WORKITEM *w = item;
    w->Object = ioObject;
    w->Queued = 0;
    w->Item.WorkerRoutine = workItemThunk;
    w->Item.Parameter = w;
}

static PVOID NTAPI ioAllocateWorkItem(PDEVICE_OBJECT device)
{
    WH_WORKITEM *w = WhAlloc(NonPagedPool, sizeof(*w));
    if (w) WhInitializeWorkItem(w, device);
    return w;
}

static VOID NTAPI ioFreeWorkItem(PVOID item) { WhFree(item); }

static BOOLEAN queueWorkItem(WH_WORKITEM *w, WH_WORKITEM_ROUTINE routine,
    WH_WORKITEM_EX_ROUTINE routineEx, WORK_QUEUE_TYPE type, PVOID context)
{
    PVOID object;
    if (!WhInterlockedSupported()) return FALSE;
    if ((routineEx || (WhApproximate600 && WhSystemLevel == WH_LEVEL_600)) &&
        WhInterlockedCompareExchange(&w->Queued, 1, 0) != 0) return FALSE;
    object = Wh600WorkOwnerObject(routineEx != NULL, w->Object);
    w->ObjectOwner = NULL;
    if (object && !WhHoldIoObjectWork(object, &w->ObjectOwner)) {
        WK_XCHG(&w->Queued, 0);
        return FALSE;
    }
    w->Routine = routine;
    w->RoutineEx = routineEx;
    w->Context = context;
    w->Owner = WhHoldDriverWork(routineEx ? (PVOID)routineEx : (PVOID)routine);
    w->Referenced = (BOOLEAN)NT_SUCCESS(ObReferenceObjectByPointer(w->Object, 0, NULL, KernelMode));
    if (routineEx && !w->Referenced) {
        WhDropDriverWork(w->ObjectOwner);
        WhDropDriverWork(w->Owner);
        WK_XCHG(&w->Queued, 0);
        return FALSE;
    }
    w->Item.List.Flink = NULL;
    ExQueueWorkItem(&w->Item, type);
    return TRUE;
}

static VOID NTAPI ioQueueWorkItem(PVOID item, WH_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    queueWorkItem(item, routine, NULL, type, context);
}

BOOLEAN WhQueueWorkItemEx(PVOID item, WH_WORKITEM_EX_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    return queueWorkItem(item, NULL, routine, type, context);
}

static NTSTATUS NTAPI ioReportResourceUsageShim(PUNICODE_STRING className, PDRIVER_OBJECT driver,
    PCM_RESOURCE_LIST driverList, ULONG driverSize, PDEVICE_OBJECT device, PCM_RESOURCE_LIST deviceList,
    ULONG deviceSize, BOOLEAN override, PBOOLEAN conflict)
{
    return WhReportHostedUsage(className, driver, WhRealDriver(driver), driverList, driverSize,
                               device, deviceList, deviceSize, override, conflict);
}

static ULONG xpReinitLock(VOID)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    return old;
}

static VOID xpReinitUnlock(ULONG token) { KeReleaseSpinLock(&WhGlobalLock, (KIRQL)token); }
#define xpReinitAlloc(bytes) WhAlloc(NonPagedPool, (bytes))
#define xpReinitFree WhFree
#define xpReinitIrql KeGetCurrentIrql
#define WK_XP_REINIT_SEH
#include "../kernel/wdxpreinit.h"
#undef WK_XP_REINIT_SEH

NTSTATUS WhXpRunDriverEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = xpRunEntry(entry, driver, path);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

VOID WhXpDropReinit(PDRIVER_OBJECT driver)
{
    xpDropReinit(driver);
}

VOID WhXpFlushReinit(VOID)
{
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        xpFlushReinitFor(NULL, 0, FALSE);
    } __finally {
        WhHostOutsideEnd(marked);
    }
}

static VOID NTAPI ioRegisterDriverReinitialization(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpQueueReinit(driver, routine, context);
}

VOID WhXpBeginStartup(VOID)
{
    xpBeginStartup();
}

/* Both run queued reinitialization routines, so each is marked as a call
 * outside the host like the flush above. */
VOID WhXpBeforeStart(VOID)
{
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        xpFlushBeforeStartFor(NULL, 0);
    } __finally {
        WhHostOutsideEnd(marked);
    }
}

VOID WhXpEndStartup(VOID)
{
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        xpEndStartupFor(NULL, 0);
    } __finally {
        WhHostOutsideEnd(marked);
    }
}

static VOID NTAPI ioRegisterBootDriverReinitialization(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpQueueBootReinit(driver, routine, context);
}

/* --------------------------------------------------------------- Power */

/* PoCallDriver and Calling PoStartNextPowerIrp in the WDK. The device
 * slot is released by its own PoStartNextPowerIrp; an inrush owner holds
 * the global slot through completion. System and device requests must be
 * able to overlap so a system request can wait for a device transition. */
typedef struct {
    WH_POWER_ENTRY Entry;
    WORK_QUEUE_ITEM Work;
    KDPC Dpc;
    PIO_COMPLETION_ROUTINE Completion;
    PVOID Context;
    UCHAR Control;
} WH_POWER_SEND;

#define WH_POWER_INVOKE (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL)
static WH_POWER_QUEUE powerQueue;
static KSPIN_LOCK powerLock;

static NTSTATUS powerCall(PDEVICE_OBJECT device, PIRP irp)
{
    if (WhNtVersion < 0x0400) return WhNt3CallDriver(device, irp);
    return WhCallDriver(device, irp);
}

static VOID NTAPI powerWork(PVOID context)
{
    WH_POWER_SEND *send = context;
    powerCall(send->Entry.Device, send->Entry.Irp);
}

static VOID NTAPI powerDpc(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc; (void)first; (void)second;
    powerWork(context);
}

static VOID powerSchedule(VOID)
{
    WH_POWER_SEND *send;
    PDEVICE_OBJECT device;
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&powerLock, &old);
        send = (WH_POWER_SEND *)WhPowerReady(&powerQueue);
        KeReleaseSpinLock(&powerLock, old);
        if (!send) return;
        device = send->Entry.Device;
        if (device->Flags & DO_POWER_PAGABLE)
            ExQueueWorkItem(&send->Work, DelayedWorkQueue);
        else
            KeInsertQueueDpc(&send->Dpc, NULL, NULL);
    }
}

static NTSTATUS NTAPI powerComplete(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_POWER_SEND *send = context;
    PIO_COMPLETION_ROUTINE completion = send->Completion;
    PVOID original = send->Context;
    PDEVICE_OBJECT target = send->Entry.Device;
    PIO_STACK_LOCATION slot = IoGetCurrentIrpStackLocation(irp) - 1;
    UCHAR control = send->Control;
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;

    slot->CompletionRoutine = completion;
    slot->Context = original;
    KeAcquireSpinLock(&powerLock, &old);
    WhPowerComplete(&powerQueue, &send->Entry);
    KeReleaseSpinLock(&powerLock, old);
    powerSchedule();
    if (completion &&
        ((control & (NT_SUCCESS(irp->IoStatus.Status) ? SL_INVOKE_ON_SUCCESS : SL_INVOKE_ON_ERROR)) ||
         (irp->Cancel && (control & SL_INVOKE_ON_CANCEL))))
        status = completion(device, irp, original);
    else if (irp->PendingReturned && irp->CurrentLocation <= irp->StackCount)
        IoMarkIrpPending(irp);
    ObDereferenceObject(target);
    WhFree(send);
    return status;
}

NTSTATUS NTAPI WhPoCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION slot;
    WH_POWER_SEND *send;
    BOOLEAN dispatch;
    KIRQL old;
    if (irp->CurrentLocation <= 1) return powerCall(device, irp);
    slot = IoGetNextIrpStackLocation(irp);
    if (slot->MajorFunction != IRP_MJ_POWER ||
        (slot->MinorFunction != IRP_MN_QUERY_POWER && slot->MinorFunction != IRP_MN_SET_POWER))
        return powerCall(device, irp);
    /* NT 3.x: the provenance wrapper may hold this slot (hirp.c). */
    if (WhNtVersion < 0x0400) WhNt3UnwrapSlot(irp, slot);
    send = WhAlloc(NonPagedPool, sizeof(*send));
    if (!send) {
        irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
        irp->IoStatus.Information = 0;
        /* The caller installed its completion in the next slot. */
        slot->DeviceObject = device;
        IoSetNextIrpStackLocation(irp);
        if (WhNtVersion < 0x0400) WhNt3CompleteRequest(irp, IO_NO_INCREMENT);
        else IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    send->Entry.Device = device;
    send->Entry.Irp = irp;
    send->Entry.Stack = slot;
    send->Entry.SystemPower = slot->Parameters.Power.Type == SystemPowerState;
    send->Entry.Inrush = !send->Entry.SystemPower && slot->MinorFunction == IRP_MN_SET_POWER &&
        slot->Parameters.Power.State.DeviceState == PowerDeviceD0 && (device->Flags & DO_POWER_INRUSH);
    send->Completion = slot->CompletionRoutine;
    send->Context = slot->Context;
    send->Control = slot->Control;
    ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    ExInitializeWorkItem(&send->Work, powerWork, send);
    KeInitializeDpc(&send->Dpc, powerDpc, send);
    slot->CompletionRoutine = powerComplete;
    slot->Context = send;
    slot->Control |= WH_POWER_INVOKE;

    KeAcquireSpinLock(&powerLock, &old);
    dispatch = (BOOLEAN)WhPowerSubmit(&powerQueue, &send->Entry);
    if (!dispatch || ((device->Flags & DO_POWER_PAGABLE) && old != PASSIVE_LEVEL))
        slot->Control |= SL_PENDING_RETURNED;
    KeReleaseSpinLock(&powerLock, old);
    if (!dispatch) {
        powerSchedule();
        return STATUS_PENDING;
    }
    if ((device->Flags & DO_POWER_PAGABLE) && old != PASSIVE_LEVEL) {
        ExQueueWorkItem(&send->Work, DelayedWorkQueue);
        return STATUS_PENDING;
    }
    return powerCall(device, irp);
}

static VOID NTAPI poStartNextPowerIrp(PIRP irp)
{
    PIO_STACK_LOCATION slot;
    KIRQL old;
    int advanced;
    if (irp->CurrentLocation <= 0 || irp->CurrentLocation > irp->StackCount) return;
    slot = IoGetCurrentIrpStackLocation(irp);
    KeAcquireSpinLock(&powerLock, &old);
    advanced = WhPowerAdvance(&powerQueue, irp, slot, slot->DeviceObject);
    KeReleaseSpinLock(&powerLock, old);
    if (advanced) powerSchedule();
}

static POWER_STATE NTAPI poSetPowerState(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state)
{
    WH_NODE *n = WhNodeFromDevice(device);
    POWER_STATE old;
    UCHAR kept = PowerDeviceD0;             /* or PowerSystemWorking, the same number */
    BOOLEAN own = WhStartSetPower(device, (BOOLEAN)(type == SystemPowerState), (UCHAR)state.DeviceState, &kept);
    old.DeviceState = (DEVICE_POWER_STATE)kept;
    if (n && type == DevicePowerState) {
        if (!own) old.DeviceState = n->Power;       /* a PDO the host made itself */
        n->Power = state.DeviceState;
        if (n->HostPdo) n->HostPdo->Power = state.DeviceState;
    }
    WhNodeRelease(n);
    return old;
}

/* Windows XP DDK wdm.h defines this as a store through the idle counter. */
static VOID NTAPI poSetDeviceBusy(PULONG idle) { *(volatile ULONG *)idle = 0; }

typedef VOID (NTAPI *WH_POWER_COMPLETE)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PVOID, PIO_STATUS_BLOCK);
typedef struct WH_POWER_REQUEST {
    WORK_QUEUE_ITEM Item;
    struct WH_POWER_REQUEST *Next;
    WH_POWER_COMPLETE Routine;
    PVOID Context;
    PDEVICE_OBJECT Device, Top;
    WH_DRIVER *Owner;
    PIRP Irp;
    LONG Holds;
    POWER_STATE State;
    UCHAR Minor;
    BOOLEAN Inrush, Scheduled;
} WH_POWER_REQUEST;

static KSPIN_LOCK powerRequestLock;
static WH_POWER_REQUEST *powerHead, *powerTail;

/* Requests sharing a target, or the global inrush constraint, run in
 * submission order. The worker queue supplies the passive entry to
 * power dispatch. ExQueueWorkItem does not invoke the worker inline. */
static void schedulePowerRequests(void)
{
    WH_POWER_REQUEST *request, *ahead;
    for (request = powerHead; request; request = request->Next) {
        if (request->Scheduled) continue;
        for (ahead = powerHead; ahead != request; ahead = ahead->Next)
            if (ahead->Top == request->Top || (ahead->Inrush && request->Inrush)) break;
        if (ahead == request) {
            request->Scheduled = TRUE;
            ExQueueWorkItem(&request->Item, DelayedWorkQueue);
        }
    }
}

static void queuePowerRequest(WH_POWER_REQUEST *r)
{
    KIRQL old;
    /* Wait-wake can remain pending across device power transitions. */
    if (r->Minor == IRP_MN_WAIT_WAKE) {
        ExQueueWorkItem(&r->Item, DelayedWorkQueue);
        return;
    }
    KeAcquireSpinLock(&powerRequestLock, &old);
    if (powerTail) powerTail->Next = r;
    else powerHead = r;
    powerTail = r;
    schedulePowerRequests();
    KeReleaseSpinLock(&powerRequestLock, old);
}

static void releasePowerRequest(WH_POWER_REQUEST *r)
{
    WH_POWER_REQUEST **link, *previous = NULL;
    KIRQL old;
    KeAcquireSpinLock(&powerRequestLock, &old);
    if (--r->Holds) {
        KeReleaseSpinLock(&powerRequestLock, old);
        return;
    }
    if (r->Minor != IRP_MN_WAIT_WAKE) {
        for (link = &powerHead; *link != r; link = &previous->Next)
            previous = *link;
        *link = r->Next;
        if (powerTail == r) powerTail = previous;
        schedulePowerRequests();
    }
    KeReleaseSpinLock(&powerRequestLock, old);
    WhReleasePowerTarget(r->Top);
    ObDereferenceObject(r->Device);
    WhDropDriverWork(r->Owner);
    WhFree(r);
}

static NTSTATUS NTAPI powerRequestDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_POWER_REQUEST *r = context;
    (void)device;
    if (r->Routine) r->Routine(r->Device, r->Minor, r->State, r->Context, &irp->IoStatus);
    IoFreeIrp(irp);
    releasePowerRequest(r);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static VOID NTAPI powerRequestDispatch(PVOID context)
{
    WH_POWER_REQUEST *r = context;
    PDEVICE_OBJECT top = r->Top;
    KIRQL old;
    BOOLEAN raised = r->Inrush ||
        (!(top->Flags & DO_POWER_PAGABLE) && r->Minor != IRP_MN_WAIT_WAKE);
    if (r->Minor == IRP_MN_WAIT_WAKE && r->Irp->Cancel) {
        r->Irp->IoStatus.Status = STATUS_CANCELLED;
        powerRequestDone(top, r->Irp, r);
        releasePowerRequest(r);
        return;
    }
    if (raised) KeRaiseIrql(DISPATCH_LEVEL, &old);
    /* Through the per-device power queue, as PoCallDriver. */
    WhPoCallDriver(top, r->Irp);
    if (raised) KeLowerIrql(old);
    releasePowerRequest(r);
}

static NTSTATUS NTAPI poRequestPowerIrp(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state,
    WH_POWER_COMPLETE routine, PVOID context, PIRP *out)
{
    PDEVICE_OBJECT top;
    PIRP irp;
    PIO_STACK_LOCATION stack;
    WH_POWER_REQUEST *r;
    if (out) *out = NULL;
    if (minor != IRP_MN_SET_POWER && minor != IRP_MN_QUERY_POWER && minor != IRP_MN_WAIT_WAKE)
        return STATUS_INVALID_PARAMETER_2;
    top = WhReferencePowerTarget(device);
    if (!top) return STATUS_DELETE_PENDING;
    if (WhMajorFunctions(top->DriverObject) <= IRP_MJ_POWER ||
        !top->DriverObject->MajorFunction[IRP_MJ_POWER]) {
        WhReleasePowerTarget(top);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    r = WhAlloc(NonPagedPool, sizeof(*r));
    irp = r && top->StackSize < 127 ? IoAllocateIrp((CCHAR)(top->StackSize + 1), FALSE) : NULL;
    if (!irp) {
        WhFree(r);
        WhReleasePowerTarget(top);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (routine && !WhTryHoldDriverWork((PVOID)routine, &r->Owner)) {
        IoFreeIrp(irp);
        WhFree(r);
        WhReleasePowerTarget(top);
        return STATUS_DELETE_PENDING;
    }
    ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    r->Routine = routine;
    r->Context = context;
    r->Minor = minor;
    r->State = state;
    r->Device = device;
    r->Top = top;
    r->Irp = irp;
    r->Holds = 2;
    r->Inrush = minor == IRP_MN_SET_POWER && state.DeviceState == PowerDeviceD0 &&
        (top->Flags & DO_POWER_INRUSH);
    ExInitializeWorkItem(&r->Item, powerRequestDispatch, r);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_POWER;
    stack->MinorFunction = minor;
    if (minor == IRP_MN_WAIT_WAKE) stack->Parameters.WaitWake.PowerState = state.SystemState;
    else {
        stack->Parameters.Power.Type = DevicePowerState;
        stack->Parameters.Power.State = state;
        stack->Parameters.Power.ShutdownType = PowerActionNone;
    }
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IoSetCompletionRoutine(irp, powerRequestDone, r, TRUE, TRUE, TRUE);
    if (out) *out = irp;
    queuePowerRequest(r);
    return STATUS_PENDING;
}

/* Idle detection's hooks (kernel/wdmpower.c; design record 0185, section
 * 1.4), called under WkSvcLock. Below it come the tree lock, then
 * WhGlobalLock, and the power request's own locks; nothing takes WkSvcLock
 * while it holds one of those, and no node reference is let go here. */
/* The host's own exact increment: the kernel's InterlockedIncrement gives the
 * sign alone before NT 4.0. */
ULONG WkSvcIncrement(volatile ULONG *cell)
{
    return (ULONG)WhInterlockedAdd((volatile LONG *)cell, 1);
}

/* A device of a driver the host did not load is deleted without the host's
 * knowing, so no entry is made for one. */
BOOLEAN WkSvcDeviceRefused(PDEVICE_OBJECT device)
{
    BOOLEAN known;
    KIRQL old;
    if (WhDeletionBegun(device)) return TRUE;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    known = (BOOLEAN)(device->DriverObject == WhBusDriver || WhDriverFromObject(device->DriverObject) != NULL);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return (BOOLEAN)!known;
}

DEVICE_POWER_STATE WkSvcDevicePowerState(PDEVICE_OBJECT device) { return WhNodePower(device); }

NTSTATUS WkSvcRequestPower(PDEVICE_OBJECT device, DEVICE_POWER_STATE state)
{
    POWER_STATE power;
    power.DeviceState = state;
    return poRequestPowerIrp(device, IRP_MN_SET_POWER, power, NULL, NULL, NULL);
}

/* ----------------------------------------------------------------- Mm, Rtl */

typedef VOID (NTAPI *WH_FLUSH_TB)(BOOLEAN invalid, BOOLEAN allProcessors);
static WH_FLUSH_TB lockedPagesFlushTb;
static KSPIN_LOCK lockedPagesLock;

#define WH_MDL_MAPPED (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)

PVOID NTAPI WhMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    KIRQL old;
    PVOID base;
    if (mode != KernelMode) return MmMapLockedPages(mdl, mode);
    KeAcquireSpinLock(&lockedPagesLock, &old);
    base = (mdl->MdlFlags & WH_MDL_MAPPED) ? mdl->MappedSystemVa : MmMapLockedPages(mdl, mode);
    KeReleaseSpinLock(&lockedPagesLock, old);
    return base;
}

typedef enum { WhPteNative, WhPtePhysicalZero, WhPteEmpty, WhPtePresent } WH_PTE_STATE;

/* Validate the entire span before changing any leaf. */
static BOOLEAN editLockedPages(PVOID base, PMDL mdl, ULONG pages, ULONG bits, WH_PTE_STATE state)
{
    ULONG start = (ULONG)base & WH_X86_FRAME, address, i, pde;
    ULONG *pfn = mdl ? (ULONG *)MmGetMdlPfnArray(mdl) : NULL;
    volatile ULONG *directory, *leaf;
    BOOLEAN mp = WhProcessorCount(NULL) != 1;
    BOOLEAN pageCache = WhX86PageCache();

    if (!pages || pages - 1 > ((WH_X86_FRAME - start) >> PAGE_SHIFT) ||
        (bits && !pageCache) || (mp && !lockedPagesFlushTb)) return FALSE;
    directory = WhX86Directory();
    if (!directory) return FALSE;
    for (i = 0; i < pages; ++i) {
        address = start + (i << PAGE_SHIFT);
        pde = directory[address >> 22];
        if ((pde & (WH_X86_PRESENT | WH_X86_PS)) != WH_X86_PRESENT) return FALSE;
        leaf = &WhX86Table(address >> 22)[(address >> PAGE_SHIFT) & 0x3ffUL];
        if (pfn && pfn[i] > (WH_X86_FRAME >> PAGE_SHIFT)) return FALSE;
        switch (state) {
        case WhPteNative:
        case WhPtePhysicalZero:
            if (!WhMdlPteMatches(pde, *leaf, state == WhPtePhysicalZero ? i : pfn[i])) return FALSE;
            break;
        case WhPteEmpty:
            if (*leaf) return FALSE;
            break;
        case WhPtePresent:
            if (!(*leaf & WH_X86_PRESENT)) return FALSE;
            break;
        }
    }
    for (i = 0; i < pages; ++i) {
        address = start + (i << PAGE_SHIFT);
        leaf = &WhX86Table(address >> 22)[(address >> PAGE_SHIFT) & 0x3ffUL];
        /* Valid, writable, kernel-only, accessed and dirty, like SystemPteSpace. */
        *leaf = pfn ? WhMdlPteValue(state == WhPteEmpty ? 0x63UL : *leaf, pfn[i], bits) : 0;
        if (pageCache) WhX86Invalidate(address);
    }
    if (!pageCache) WhX86ReloadDirectory(); /* 386 has no INVLPG. */
    if (mp) lockedPagesFlushTb(TRUE, TRUE);
    return TRUE;
}

static BOOLEAN retagLockedPages(PVOID base, PMDL mdl, ULONG pages, ULONG bits, BOOLEAN reserved)
{
    return editLockedPages(base, mdl, pages, bits, reserved ? WhPtePhysicalZero : WhPteNative);
}

/* XP consults the PFN cache attribute for managed RAM. The legacy
 * kernels give the host no per-PFN cache attribute. Use their native
 * cached policy for ordinary RAM and translate requests for I/O space. */
static ULONG lockedPageCacheBits(PMDL mdl, ULONG requested)
{
    return (mdl->MdlFlags & MDL_IO_SPACE) ? requested : 0;
}

BOOLEAN WhEditReservedPages(PVOID base, ULONG pages, PMDL mdl, ULONG bits, BOOLEAN initial)
{
    return editLockedPages(base, mdl, pages, mdl ? lockedPageCacheBits(mdl, bits) : 0,
        initial ? WhPtePhysicalZero :
        (mdl ? WhPteEmpty : WhPtePresent));
}

void WhReleaseLockedReservation(PVOID base, ULONG bytes)
{
    MDL reservation;
    /* The native kernel unmapper needs only the mapped span to return
     * these PTEs to SystemPteSpace. The caller's MDL is still untouched. */
    WhZero(&reservation, sizeof(reservation));
    reservation.ByteCount = bytes;
    reservation.MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
    reservation.MappedSystemVa = base;
    MmUnmapLockedPages(base, &reservation);
}

static PVOID NTAPI mmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, ULONG cache,
    PVOID address, ULONG bugcheck, ULONG priority)
{
    PHYSICAL_ADDRESS zero;
    KIRQL old;
    ULONG bits, pages, bytes;
    PVOID base;

    /* The legacy pool has no priorities. Every call can reserve until
     * actual exhaustion, regardless of the XP priority hint. */
    (void)priority;
    if (mode == UserMode && address) {
        ULONG_PTR start = (ULONG_PTR)address;
        PVOID const *nativeHighest = WhSystemRoutine("MmHighestUserAddress");
        ULONG_PTR highest = (ULONG_PTR)(nativeHighest ? *nativeHighest : hostHighestUserAddress);
        pages = WhMdlSpanPages((ULONG)mdl->StartVa, mdl->ByteOffset, mdl->ByteCount);
        /* Bound the page count before shifting or adding the span. */
        if ((start & (PAGE_SIZE - 1)) || start > highest ||
            pages > ((highest - start) >> PAGE_SHIFT) + 1) /* XP: the last user page may be used */
            ExRaiseStatus(STATUS_INVALID_ADDRESS);
        WhLog("host: MmMapLockedPagesSpecifyCache user mapping at a requested address refused\n");
        ExRaiseStatus(STATUS_NOT_SUPPORTED);
    }
    if (!WhMdlCacheBits(cache, &bits)) return NULL;
    bits = lockedPageCacheBits(mdl, bits);
    if (mode == UserMode) {
        pages = WhMdlSpanPages((ULONG)mdl->StartVa, mdl->ByteOffset, mdl->ByteCount);
        base = MmMapLockedPages(mdl, UserMode);
        if (base && (!bits || retagLockedPages(base, mdl, pages, bits, FALSE)))
            return WhMappedBufferAddress(base, mdl->ByteOffset);
        if (base) MmUnmapLockedPages(base, mdl);
        ExRaiseStatus(STATUS_INSUFFICIENT_RESOURCES);
        return NULL;
    }

    KeAcquireSpinLock(&lockedPagesLock, &old);
    if (mdl->MdlFlags & WH_MDL_MAPPED) {
        base = WhMappedBufferAddress(mdl->MappedSystemVa, mdl->ByteOffset);
        goto done;
    }
    base = NULL;
    pages = WhMdlSpanPages((ULONG)mdl->StartVa, mdl->ByteOffset, mdl->ByteCount);
    if (!pages) goto done;
    if (pages > (WH_X86_FRAME >> PAGE_SHIFT)) goto failed;
    bytes = pages << PAGE_SHIFT;
    zero.QuadPart = 0;
    /* MmCached is also TRUE for NT 3.1's BOOLEAN CacheEnable. On NT 3.1,
     * 3.5, 3.51 and 4.0 MmMapIoSpace reserves from SystemPteSpace through
     * the same routine as MmMapLockedPages, without the bugcheck, and the
     * kernel branch of MmUnmapLockedPages releases there by the MDL's span
     * (read in each kernel's code); NT 4.0's physical cache-range check
     * returns at once for a start below 1 MB. */
    base = MmMapIoSpace(zero, bytes, MmCached);
    if (!base) {
        if (!bugcheck) goto done;
        base = MmMapLockedPages(mdl, KernelMode);
        if (!base) goto done;
        if ((ULONG)base < 0xa0000000UL ? bits != 0 :
            !retagLockedPages(base, mdl, pages, bits, FALSE)) {
            MmUnmapLockedPages(base, mdl);
            goto failed;
        }
        base = WhMappedBufferAddress(base, mdl->ByteOffset);
        goto done;
    }
    if (!retagLockedPages(base, mdl, pages, bits, TRUE)) {
        WhReleaseLockedReservation(base, bytes);
        WhLog("host: MmMapLockedPagesSpecifyCache could not validate or flush reserved PTEs\n");
        goto failed;
    }
    base = WhMappedBufferAddress(base, mdl->ByteOffset);
    mdl->MappedSystemVa = base;
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    if (mdl->MdlFlags & MDL_PARTIAL) mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;

done:
    KeReleaseSpinLock(&lockedPagesLock, old);
    return base;

failed:
    KeReleaseSpinLock(&lockedPagesLock, old);
    if (bugcheck) KeBugCheckEx(0x3f /* NO_MORE_SYSTEM_PTES */, 0, pages, 0, 0);
    return NULL;
}

static PVOID NTAPI mmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    return WhMsiHostedRoutine(name);
}

static VOID NTAPI rtlAssert(PVOID assertion, PVOID file, ULONG line, PCHAR message)
{
    WhLog("ASSERT %s at %s:%u %s\n", (char *)assertion, (char *)file, line, message ? message : "");
}

static ULONG __cdecl dbgPrint(PCSTR format, ...)
{
    va_list args;
    va_start(args, format);
    WhLogV(format, args);
    va_end(args);
    return 0;
}

static ULONG __cdecl dbgPrintEx(ULONG component, ULONG level, PCSTR format, ...)
{
    va_list args;
    ULONG status;
    va_start(args, format);
    status = WhLogExV(NULL, component, level, format, args);
    va_end(args);
    return status;
}


static NTSTATUS NTAPI rtlUnicodeStringToInteger(PCUNICODE_STRING s, ULONG base, PULONG value)
{
    __try {
        ULONG i = 0, n = s->Length / sizeof(WCHAR), v = 0;
        PCWSTR text = s->Buffer;
        BOOLEAN neg = FALSE;
        while (i < n && text[i] <= 0x20) ++i;
        if (i < n && (text[i] == L'-' || text[i] == L'+')) neg = text[i++] == L'-';
        if (!base) {
            base = 10;
            if (i + 1 < n && text[i] == L'0') {
                WCHAR c = text[i + 1];
                if (c == L'x') base = 16, i += 2;
                else if (c == L'o') base = 8, i += 2;
                else if (c == L'b') base = 2, i += 2;
            }
        } else if (base != 2 && base != 8 && base != 10 && base != 16)
            return STATUS_INVALID_PARAMETER;
        for (; i < n; ++i) {
            WCHAR c = text[i];
            ULONG d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 :
                      c >= L'A' && c <= L'F' ? c - L'A' + 10 : 99;
            if (d >= base) break;
            v = v * base + d;
        }
        *value = neg ? 0u - v : v;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------- C runtime names */

static void *__cdecl crtMemset(void *d, int c, size_t n) { PUCHAR p = d; while (n--) *p++ = (UCHAR)c; return d; }
static void *__cdecl crtMemcpy(void *d, const void *s, size_t n) { WhCopy(d, s, n); return d; }
static int __cdecl crtMemcmp(const void *a, const void *b, size_t n)
{
    const UCHAR *x = a, *y = b;
    for (; n; --n, ++x, ++y) if (*x != *y) return *x - *y;
    return 0;
}
static size_t __cdecl crtStrlen(const char *s) { return WhStrLen(s); }
static size_t __cdecl crtWcslen(const WCHAR *s) { return WhWcsLen(s); }
static char *__cdecl crtStrcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)); return r; }
static WCHAR *__cdecl crtWcscpy(WCHAR *d, const WCHAR *s) { WCHAR *r = d; while ((*d++ = *s++)); return r; }
static WCHAR *__cdecl crtWcscat(WCHAR *d, const WCHAR *s) { crtWcscpy(d + WhWcsLen(d), s); return d; }
static int __cdecl crtStrcmp(const char *a, const char *b) { while (*a && *a == *b) ++a, ++b; return (UCHAR)*a - (UCHAR)*b; }
static int __cdecl crtWcscmp(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) ++a, ++b; return *a - *b; }
static int __cdecl crtStricmp(const char *a, const char *b) { return WhStrICmp(a, b); }
static int __cdecl crtWcsicmp(const WCHAR *a, const WCHAR *b)
{
    WCHAR x, y;
    do {
        x = *a++; y = *b++;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
    } while (x && x == y);
    return x - y;
}
static int __cdecl crtStrncmp(const char *a, const char *b, size_t n)
{
    for (; n; --n, ++a, ++b) if (*a != *b || !*a) return (UCHAR)*a - (UCHAR)*b;
    return 0;
}
static char *__cdecl crtStrncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; ++i) d[i] = s[i];
    for (; i < n; ++i) d[i] = 0;
    return d;
}
static int __cdecl crtToupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int __cdecl crtTolower(int c) { return lower(c); }
static WCHAR __cdecl crtTowupper(WCHAR c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static WCHAR __cdecl crtTowlower(WCHAR c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* ------------------------------------------------- legacy HAL bus access */

static ULONG NTAPI halGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    UCHAR config[256];
    ULONG got;
    if (offset >= sizeof(config)) return 0;
    if (offset + length > sizeof(config)) length = sizeof(config) - offset;
    got = HalGetBusData(type, bus, slot, config, offset + length);
    if (got <= offset) return got ? 2 : 0;
    WhCopy(buffer, config + offset, got - offset);
    return got - offset;
}

static ULONG hostBuildNumber = 0xf0000000 | 528;   /* only used by NT 3.1 (build 528) */

extern char whAllmul[], whAlldiv[], whAulldiv[], whAllrem[], whAullrem[], whAllshl[], whAllshr[], whAullshr[],
            whAlldvrm[], whAulldvrm[], whChkstk[];

#define E(name, fn) { name, (PVOID)(fn) }

static BOOLEAN hostDebuggerEnabled = FALSE;

const WH_EXPORT WhXpDataFallback[] = {
    E("KdDebuggerEnabled", &hostDebuggerEnabled),
    E("MmHighestUserAddress", &hostHighestUserAddress),
    E("MmUserProbeAddress", &hostUserProbeAddress),
    { NULL, NULL }
};
/* Used when the running kernel does not export the name. */
const WH_EXPORT WhKernelFallback[] = {
    E("ExAllocatePoolWithTag", exAllocatePoolWithTag),
    E("ExAllocatePoolWithQuotaTag", exAllocatePoolWithQuotaTag),
    E("ExFreePoolWithTag", exFreePoolWithTag),
    E("InterlockedIncrement", interlockedIncrement),
    E("InterlockedDecrement", interlockedDecrement),
    E("InterlockedExchange", interlockedExchange),
    E("InterlockedExchangeAdd", interlockedExchangeAdd),
    E("InterlockedCompareExchange", interlockedCompareExchange),
    E("ObfReferenceObject", obfReferenceObject),
    E("ObfDereferenceObject", obfDereferenceObject),
    E("IofCallDriver", iofCallDriver),
    E("IofCompleteRequest", iofCompleteRequest),
    E("KefAcquireSpinLockAtDpcLevel", kefAcquireSpinLockAtDpcLevel),
    E("KefReleaseSpinLockFromDpcLevel", kefReleaseSpinLockFromDpcLevel),
    E("KeAcquireInStackQueuedSpinLockAtDpcLevel", keAcquireInStackQueuedSpinLockAtDpcLevel),
    E("KeReleaseInStackQueuedSpinLockFromDpcLevel", keReleaseInStackQueuedSpinLockFromDpcLevel),
    E("KeClearEvent", keClearEvent),
    E("KeSetTimerEx", keSetTimerEx),
    E("IoWMIRegistrationControl", ioWmiRegistrationControl),
    E("IoIsWdmVersionAvailable", ioIsWdmVersionAvailable),
    E("IoGetAttachedDevice", WhIoGetAttachedDevice),
    E("IoGetAttachedDeviceReference", WhIoGetAttachedDeviceReference),

    E("IoAllocateWorkItem", ioAllocateWorkItem),
    E("IoFreeWorkItem", ioFreeWorkItem),
    E("IoQueueWorkItem", ioQueueWorkItem),
    E("IoGetDmaAdapter", WhIoGetDmaAdapter),
    E("WkDmaGetLegacyAdapter", WhDmaGetLegacyAdapter),
    E("IoGetDeviceProperty", WhIoGetDeviceProperty),
    E("IoRegisterDeviceInterface", WhIoRegisterDeviceInterface),
    E("IoSetDeviceInterfaceState", WhIoSetDeviceInterfaceState),
    E("WkQueryDeviceInstanceNameProperty", WhQueryDeviceInstanceNameProperty),
    E("IoOpenDeviceRegistryKey", WhIoOpenDeviceRegistryKey),
    E("PoCallDriver", WhPoCallDriver),
    E("PoStartNextPowerIrp", poStartNextPowerIrp),
    E("PoSetPowerState", poSetPowerState),
    E("PoRequestPowerIrp", poRequestPowerIrp),
    E("PoRegisterDeviceForIdleDetection", WkPoRegisterDeviceForIdleDetection),
    E("PoSetDeviceBusy", poSetDeviceBusy),
    E("MmMapLockedPagesSpecifyCache", mmMapLockedPagesSpecifyCache),
    E("MmGetSystemRoutineAddress", mmGetSystemRoutineAddress),
    E("RtlAssert", rtlAssert),
    E("RtlUnicodeStringToInteger", rtlUnicodeStringToInteger),
    E("DbgPrintEx", dbgPrintEx),
    E("DbgQueryDebugFilterState", WhDbgQueryDebugFilterState),
    E("DbgSetDebugFilterState", WhDbgSetDebugFilterState),
    E("memset", crtMemset), E("memcpy", crtMemcpy), E("memmove", crtMemcpy), E("memcmp", crtMemcmp),
    E("strlen", crtStrlen), E("wcslen", crtWcslen), E("strcpy", crtStrcpy), E("wcscpy", crtWcscpy),
    E("wcscat", crtWcscat), E("strcmp", crtStrcmp), E("wcscmp", crtWcscmp), E("_stricmp", crtStricmp),
    E("_wcsicmp", crtWcsicmp), E("strncmp", crtStrncmp), E("strncpy", crtStrncpy),
    E("toupper", crtToupper), E("tolower", crtTolower), E("towupper", crtTowupper), E("towlower", crtTowlower),
    E("_allmul", whAllmul), E("_alldiv", whAlldiv), E("_aulldiv", whAulldiv), E("_allrem", whAllrem),
    E("_aullrem", whAullrem), E("_allshl", whAllshl), E("_allshr", whAllshr), E("_aullshr", whAullshr),
    E("_alldvrm", whAlldvrm), E("_aulldvrm", whAulldvrm),
    E("_chkstk", whChkstk),
    E("NtBuildNumber", &hostBuildNumber),
    { NULL, NULL }
};

/* Used before the kernel's own on NT 3.1 to 3.51 (hexport.c). */
const WH_EXPORT WhExactInterlocked[] = {
    E("InterlockedIncrement", interlockedIncrement),
    E("InterlockedDecrement", interlockedDecrement),
    { NULL, NULL }
};

/* Used before the kernel's own on NT 3.51 and earlier (hexport.c): NT 3.51
 * exports the first name for a routine of two arguments, which would leave a
 * driver's stack 8 bytes low (design record 0185, section 1.3). */
const WH_EXPORT WhNt3PowerOverride[] = {
    E("PoRegisterDeviceForIdleDetection", WkPoRegisterDeviceForIdleDetection),
    E("PoSetDeviceBusy", poSetDeviceBusy),
    { NULL, NULL }
};

/* Always used, even when the kernel exports the name. */
VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device);

/* The compiler's handlers for drivers built with __try (kernel/wkseh.c and
 * wkseh.asm; design record 0007, section 4a): no release before Windows 2000
 * exports _except_handler3, so the host gives it, and to an image that
 * imports it gives the three that work with it as one set, in place of a
 * kernel's own: _abnormal_termination knows only the unwind registration of
 * its own _local_unwind2. An image that does not import it (one built for
 * _except_handler2) keeps the kernel's set, through the tables below. */
int __cdecl _except_handler3(void *record, void *registration, void *context, void *dispatcher);
void __cdecl _local_unwind2(void *registration, long stop);
void __cdecl _global_unwind2(void *registration);
int __cdecl _abnormal_termination(void);

const WH_EXPORT WhSehSet[] = {
    E("_except_handler3", _except_handler3),
    E("_local_unwind2", _local_unwind2),
    E("_global_unwind2", _global_unwind2),
    E("_abnormal_termination", _abnormal_termination),
    { NULL, NULL }
};

PVOID WhSehRoutine(const char *name)
{
    const WH_EXPORT *e;
    for (e = WhSehSet; e->Name; ++e)
        if (!crtStrcmp(e->Name, name)) return e->Address;
    return NULL;
}

/* A hosted image is mapped by the host into non-paged memory and is in no
 * list of the kernel's loaded modules, so the kernel's own section locks,
 * which look the address up in that list, fault on it (NT 4.0, the Windows 7
 * MT7612U driver's MmLockPagableDataSection): nothing of a hosted image is
 * paged, the lock's handle is the address, and unlocking does nothing.
 * MmPageEntireDriver answers the image's base, as the kernel's does; NT 3.5
 * to 4.0's MmLockPagableImageSection is the code-section lock's older name.
 * An address or handle in no hosted image (a native image's section) goes to
 * the kernel's own routine of that name, or its kin below where the kernel
 * exports the name as a macro only; a kernel without any answers as for a
 * hosted image. */
typedef PVOID (NTAPI *WH_SECTION_LOCK)(PVOID);
typedef VOID (NTAPI *WH_SECTION_CALL)(PVOID);

/* The kernel's lock of a name, else its older or plainer kin: a code-section
 * lock is NT 3.5 to 4.0's image lock and a macro of the data lock later. */
static WH_SECTION_LOCK nativeLock(const char *name)
{
    PVOID p = WhSystemRoutine(name);
    if (!p) p = WhSystemRoutine("MmLockPagableImageSection");
    if (!p) p = WhSystemRoutine("MmLockPagableDataSection");
    return (WH_SECTION_LOCK)p;
}

static PVOID sectionLock(const char *name, PVOID address)
{
    WH_SECTION_LOCK native;
    if (WhHostedImageBase(address)) return address;
    native = nativeLock(name);
    return native ? native(address) : address;
}

/* A handle no kernel lock made (a kernel with none answers the address) is
 * never given to the kernel's handle routines. */
static VOID sectionCall(const char *name, PVOID handle)
{
    WH_SECTION_CALL native;
    if (WhHostedImageBase(handle) || !nativeLock("MmLockPagableDataSection")) return;
    native = (WH_SECTION_CALL)WhSystemRoutine(name);
    if (native) native(handle);
}

static PVOID NTAPI whLockData(PVOID address) { return sectionLock("MmLockPagableDataSection", address); }
static PVOID NTAPI whLockCode(PVOID address) { return sectionLock("MmLockPagableCodeSection", address); }
static PVOID NTAPI whLockImage(PVOID address) { return sectionLock("MmLockPagableImageSection", address); }
static VOID NTAPI whLockByHandle(PVOID handle) { sectionCall("MmLockPagableSectionByHandle", handle); }
static VOID NTAPI whUnlockSection(PVOID handle) { sectionCall("MmUnlockPagableImageSection", handle); }
static VOID NTAPI whResetPaging(PVOID address)
{
    WH_SECTION_CALL native;
    if (WhHostedImageBase(address)) return;
    native = (WH_SECTION_CALL)WhSystemRoutine("MmResetDriverPaging");
    if (native) native(address);
}
static PVOID NTAPI whPageEntireDriver(PVOID address)
{
    WH_SECTION_LOCK native;
    PVOID base = WhHostedImageBase(address);
    if (base) return base;
    native = (WH_SECTION_LOCK)WhSystemRoutine("MmPageEntireDriver");
    return native ? native(address) : address;
}

const WH_EXPORT WhKernelOverride[] = {
    E("MmLockPagableDataSection", whLockData),
    E("MmLockPagableCodeSection", whLockCode),
    E("MmLockPagableSectionByHandle", whLockByHandle),
    E("MmUnlockPagableImageSection", whUnlockSection),
    E("MmLockPagableImageSection", whLockImage),
    E("MmPageEntireDriver", whPageEntireDriver),
    E("MmResetDriverPaging", whResetPaging),
    E("IoCreateDevice", WhIoCreateDevice),
    E("IoDeleteDevice", WhIoDeleteDevice),
    E("IoDetachDevice", WhIoDetachDevice),
    E("IoAttachDeviceToDeviceStack", WhIoAttachDeviceToDeviceStack),
    E("IoReportResourceUsage", ioReportResourceUsageShim),
    E("IoRegisterBootDriverReinitialization", ioRegisterBootDriverReinitialization),
    E("IoRegisterDriverReinitialization", ioRegisterDriverReinitialization),
    E("IoAllocateDriverObjectExtension", ioAllocateDriverObjectExtension),
    E("IoGetDriverObjectExtension", ioGetDriverObjectExtension),
    E("DbgPrint", dbgPrint),
    { NULL, NULL }
};

const WH_EXPORT WhHalFallback[] = {
    E("KfAcquireSpinLock", kfAcquireSpinLock),
    E("KfReleaseSpinLock", kfReleaseSpinLock),
    E("KfRaiseIrql", kfRaiseIrql),
    E("KfLowerIrql", kfLowerIrql),
    E("KeRaiseIrqlToDpcLevel", keRaiseIrqlToDpcLevel),
    E("KeAcquireInStackQueuedSpinLock", keAcquireInStackQueuedSpinLock),
    E("KeReleaseInStackQueuedSpinLock", keReleaseInStackQueuedSpinLock),
    E("ExAcquireFastMutex", exAcquireFastMutex),
    E("ExReleaseFastMutex", exReleaseFastMutex),
    E("ExTryToAcquireFastMutex", exTryToAcquireFastMutex),
    E("HalGetBusDataByOffset", halGetBusDataByOffset),
    { NULL, NULL }
};

/* NT 3.1 has no fast mutex exports in NTOSKRNL either. */
const WH_EXPORT WhKernelFallback2[] = {
    E("ExAcquireFastMutexUnsafe", exAcquireFastMutexUnsafe),
    E("ExReleaseFastMutexUnsafe", exReleaseFastMutexUnsafe),
    { NULL, NULL }
};

void WhCallbackInit(void);

PVOID WhNt31ZoneRoutine(void)
{
    return whExtendZone ? (PVOID)exInterlockedExtendZone : NULL;
}

PVOID WhNt4SuiteRoutine(void)
{
    return whSuiteAvailable ? (PVOID)exVerifyNt4Suite : NULL;
}

BOOLEAN WhNtVersionSuite(PULONG mask)
{
    *mask = whSuiteMask;
    return WhNtVersion < 0x0400 || whSuiteAvailable;
}

void WhNtExecutiveInit(void)
{
    if (WhNtVersion == 0x0310)
        whExtendZone = (WH_EXTEND_ZONE)WhSystemRoutine("ExExtendZone");
    if (WhNtVersion == 0x0400) {
        const volatile ULONG *sharedMask = NULL;
        const UCHAR *sp3Mask = NULL;
        /* These native exports first appear in SP4 and SP3 respectively.
         * Only SP4 onward publishes SuiteMask in the shared data page. */
        BOOLEAN supportsSuites = WhSystemRoutine("MmHighestUserAddress") != NULL;
        if (WhSystemRoutine("MmMapLockedPagesSpecifyCache")) {
            sharedMask = &SharedUserData->SuiteMask;
        } else if (supportsSuites) {
            WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
            PIMAGE_NT_HEADERS nt = WhImageHeaders(kernel->Base);
            ULONG rva = WhNt4SuiteRva(nt->FileHeader.TimeDateStamp,
                                     nt->OptionalHeader.CheckSum, nt->OptionalHeader.SizeOfImage);
            if (rva && rva < kernel->Size) sp3Mask = kernel->Base + rva;
        }
        WhNt4SuiteInit(supportsSuites, sharedMask, sp3Mask);
    }
}

NTSTATUS WhKernelInit(void)
{
    KeInitializeSpinLock(&timerLock);
    KeInitializeSpinLock(&powerLock);
    KeInitializeSpinLock(&powerRequestLock);
    KeInitializeSpinLock(&lockedPagesLock);
    lockedPagesFlushTb = (WH_FLUSH_TB)WhSystemRoutine("KeFlushEntireTb");
    WhCallbackInit();
    WhSListInitialize();
    return STATUS_SUCCESS;
}
