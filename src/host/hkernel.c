/* NT kernel and HAL services that WDM drivers import but NT 3.1 - 4.0 lack,
 * plus small runtime helpers shared by the host. */
#include "host.h"
#include "hfsdpure.h"
#include "hmsihlpr.h"
#include "hxpdata.h"
#include "htree.h"

#undef ExAllocatePoolWithTag
#undef ExFreePoolWithTag
#undef KeGetCurrentIrql
#undef KeInitializeEvent
NTKERNELAPI PVOID NTAPI ExAllocatePool(POOL_TYPE pool, SIZE_T bytes);
NTKERNELAPI PVOID NTAPI ExAllocatePoolWithQuota(POOL_TYPE pool, SIZE_T bytes);
NTKERNELAPI VOID NTAPI ExFreePool(PVOID block);
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode);
NTHALAPI KIRQL NTAPI KeGetCurrentIrql(void);
NTKERNELAPI LONG NTAPI KeResetEvent(PRKEVENT event);
NTKERNELAPI PVOID NTAPI MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);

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

LONG WhInterlockedAdd(volatile LONG *value, LONG add)
{
    return WK_ADD_FETCH(value, add);
}

/* --------------------------------------------------------------- registry */

NTSTATUS WhOpenKey(PHANDLE key, HANDLE root, PCWSTR path, BOOLEAN create)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    ULONG disposition;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, root, NULL);
    if (create)
        return ZwCreateKey(key, KEY_ALL_ACCESS, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, &disposition);
    return ZwOpenKey(key, KEY_ALL_ACCESS, &attributes);
}

NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    UNICODE_STRING value;
    RtlInitUnicodeString(&value, name);
    return ZwSetValueKey(key, &value, 0, type, (PVOID)data, bytes);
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

static LONG __fastcall interlockedIncrement(volatile LONG *v) { return WK_ADD_FETCH(v, 1); }
static LONG __fastcall interlockedDecrement(volatile LONG *v) { return WK_ADD_FETCH(v, -1); }
static LONG __fastcall interlockedExchange(volatile LONG *v, LONG x) { return WK_XCHG(v, x); }
static LONG __fastcall interlockedExchangeAdd(volatile LONG *v, LONG x) { return WK_FETCH_ADD(v, x); }
static LONG __fastcall interlockedCompareExchange(volatile LONG *v, LONG x, LONG c)
{
    return WK_CMPXCHG(v, x, c);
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

static NTSTATUS __fastcall iofCallDriver(PDEVICE_OBJECT device, PIRP irp) { return IoCallDriver(device, irp); }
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
static KIRQL NTAPI keRaiseIrqlToSynchLevel(void) { return kfRaiseIrql(DISPATCH_LEVEL + 1); }

/* A hosted import does not establish lock ownership. Locks can also
 * reach native NT plain-lock users. Keep all four calls on that protocol
 * until the resolver can prove that every user of a lock is queued. */
static VOID NTAPI keAcquireInStackQueuedSpinLock(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    handle->LockQueue.Lock = lock;
    KeAcquireSpinLock(lock, &handle->OldIrql);
}

static VOID NTAPI keReleaseInStackQueuedSpinLock(PKLOCK_QUEUE_HANDLE handle)
{
    KeReleaseSpinLock(handle->LockQueue.Lock, handle->OldIrql);
}

static VOID __fastcall keAcquireInStackQueuedSpinLockF(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    keAcquireInStackQueuedSpinLock(lock, handle);
}

static VOID __fastcall keReleaseInStackQueuedSpinLockF(PKLOCK_QUEUE_HANDLE handle)
{
    keReleaseInStackQueuedSpinLock(handle);
}

static VOID __fastcall keAcquireInStackQueuedSpinLockAtDpcLevel(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    handle->LockQueue.Lock = lock;
    KeAcquireSpinLockAtDpcLevel(lock);
}

static VOID __fastcall keReleaseInStackQueuedSpinLockFromDpcLevel(PKLOCK_QUEUE_HANDLE handle)
{
    KeReleaseSpinLockFromDpcLevel(handle->LockQueue.Lock);
}

/* FAST_MUTEX as initialized by the DDK's inline ExInitializeFastMutex. */
static VOID __fastcall exAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    KeRaiseIrql(APC_LEVEL, &old);
    if (WK_ADD_FETCH(&mutex->Count, -1) != 0) {
        ++mutex->Contention;
        KeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    }
    mutex->Owner = (PKTHREAD)1;
    mutex->OldIrql = old;
}

static VOID __fastcall exReleaseFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = (KIRQL)mutex->OldIrql;
    mutex->Owner = NULL;
    if (WK_ADD_FETCH(&mutex->Count, 1) != 1)
        KeSetEvent(&mutex->Event, 0, FALSE);
    KeLowerIrql(old);
}

VOID WhExAcquireFastMutex(PFAST_MUTEX mutex) { exAcquireFastMutex(mutex); }
VOID WhExReleaseFastMutex(PFAST_MUTEX mutex) { exReleaseFastMutex(mutex); }

static BOOLEAN __fastcall exTryToAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    KeRaiseIrql(APC_LEVEL, &old);
    if (WK_CMPXCHG(&mutex->Count, 0, 1) == 1) {
        mutex->Owner = (PKTHREAD)1;
        mutex->OldIrql = old;
        return TRUE;
    }
    KeLowerIrql(old);
    return FALSE;
}

static VOID __fastcall exAcquireFastMutexUnsafe(PFAST_MUTEX mutex)
{
    if (WK_ADD_FETCH(&mutex->Count, -1) != 0)
        KeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    mutex->Owner = (PKTHREAD)1;
}

static VOID __fastcall exReleaseFastMutexUnsafe(PFAST_MUTEX mutex)
{
    mutex->Owner = NULL;
    if (WK_ADD_FETCH(&mutex->Count, 1) != 1)
        KeSetEvent(&mutex->Event, 0, FALSE);
}

/* ------------------------------------------------------------------ Ke */

static LONG NTAPI keClearEvent(PRKEVENT event) { return KeResetEvent(event); }

/* Periodic timers: the host re-arms a one-shot timer from its own DPC. */
typedef struct WH_TIMER {
    struct WH_TIMER *Next;
    PKTIMER Timer;
    PKDPC UserDpc;
    KDPC Dpc;
    LONG Period;
    BOOLEAN Active;
} WH_TIMER;
static WH_TIMER *timers;
static KSPIN_LOCK timerLock;

static VOID NTAPI periodicDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    WH_TIMER *t = context;
    LARGE_INTEGER due;
    (void)dpc;
    if (!t->Active) return;
    due.QuadPart = -(LONGLONG)t->Period * 10000;
    KeSetTimer(t->Timer, due, &t->Dpc);
    if (t->UserDpc) t->UserDpc->DeferredRoutine(t->UserDpc, t->UserDpc->DeferredContext, a1, a2);
}

static WH_TIMER *findTimer(PKTIMER timer, BOOLEAN create)
{
    WH_TIMER *t;
    for (t = timers; t; t = t->Next) if (t->Timer == timer) return t;
    if (!create) return NULL;
    t = WhAlloc(NonPagedPool, sizeof(*t));
    if (!t) return NULL;
    t->Timer = timer;
    KeInitializeDpc(&t->Dpc, periodicDpc, t);
    t->Next = timers;
    timers = t;
    return t;
}

static BOOLEAN NTAPI keSetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    KIRQL old;
    WH_TIMER *t;
    BOOLEAN queued;
    KeAcquireSpinLock(&timerLock, &old);
    t = findTimer(timer, (BOOLEAN)(period != 0));
    if (t) {
        t->Active = period != 0;
        t->Period = period;
        t->UserDpc = dpc;
    }
    KeReleaseSpinLock(&timerLock, old);
    if (period && t) return KeSetTimer(timer, due, &t->Dpc);
    queued = dpc ? KeSetTimer(timer, due, dpc) : KeSetTimer(timer, due, NULL);
    return queued;
}

static BOOLEAN NTAPI keCancelTimer(PKTIMER timer)
{
    KIRQL old;
    WH_TIMER *t;
    KeAcquireSpinLock(&timerLock, &old);
    t = findTimer(timer, FALSE);
    if (t) t->Active = FALSE;
    KeReleaseSpinLock(&timerLock, old);
    return KeCancelTimer(timer);
}

static VOID NTAPI keInitializeTimerEx(PKTIMER timer, TIMER_TYPE type)
{
    (void)type;
    KeInitializeTimer(timer);
}

static ULONGLONG NTAPI keQueryInterruptTime(void)
{
    LARGE_INTEGER now;
    KeQuerySystemTime(&now);
    return (ULONGLONG)now.QuadPart;
}

static VOID NTAPI keQueryTickCountShim(PLARGE_INTEGER count)
{
    LARGE_INTEGER now;
    KeQuerySystemTime(&now);
    count->QuadPart = now.QuadPart / 100000;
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
static BOOLEAN NTAPI wdmLevel10(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_10, major, minor); }
static BOOLEAN NTAPI wdmLevel105(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_105, major, minor); }
static BOOLEAN NTAPI wdmLevel110(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_110, major, minor); }
static BOOLEAN NTAPI wdmLevel120(UCHAR major, UCHAR minor) { return (BOOLEAN)WhLevelAvailable(WH_LEVEL_120, major, minor); }

PVOID WhLevelRoutine(unsigned level)
{
    return level == WH_LEVEL_10 ? (PVOID)wdmLevel10 : level == WH_LEVEL_105 ? (PVOID)wdmLevel105 : level == WH_LEVEL_120 ? (PVOID)wdmLevel120 : (PVOID)wdmLevel110;
}

static PDEVICE_OBJECT topOf(PDEVICE_OBJECT device)
{
    while (device->AttachedDevice) device = device->AttachedDevice;
    return device;
}

PDEVICE_OBJECT NTAPI WhIoGetAttachedDevice(PDEVICE_OBJECT device);
PDEVICE_OBJECT NTAPI WhIoGetAttachedDeviceReference(PDEVICE_OBJECT device);

PDEVICE_OBJECT NTAPI WhAttachFallback(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    KIRQL old;
    PDEVICE_OBJECT top;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    top = topOf(target);
    source->StackSize = (CCHAR)(top->StackSize + 1);
    source->AlignmentRequirement = top->AlignmentRequirement;
    if (top->Flags & DO_BUFFERED_IO) source->Flags |= DO_BUFFERED_IO;
    if (top->Flags & DO_DIRECT_IO) source->Flags |= DO_DIRECT_IO;
    top->AttachedDevice = source;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return top;
}



static NTSTATUS NTAPI ioAllocateDriverObjectExtension(PDRIVER_OBJECT object, PVOID id, ULONG size, PVOID *out)
{
    WH_DRIVER *driver = WhDriverFromObject(object);
    WH_EXTENSION *e;
    *out = NULL;
    if (!driver) return STATUS_INVALID_PARAMETER;
    for (e = driver->Extensions; e; e = e->Next)
        if (e->Id == id) return STATUS_OBJECT_NAME_COLLISION;
    e = WhAlloc(NonPagedPool, sizeof(*e) + size);
    if (!e) return STATUS_INSUFFICIENT_RESOURCES;
    e->Id = id;
    e->Size = size;
    e->Next = driver->Extensions;
    driver->Extensions = e;
    *out = e + 1;
    return STATUS_SUCCESS;
}

static PVOID NTAPI ioGetDriverObjectExtension(PDRIVER_OBJECT object, PVOID id)
{
    WH_DRIVER *driver = WhDriverFromObject(object);
    WH_EXTENSION *e;
    if (!driver) return NULL;
    for (e = driver->Extensions; e; e = e->Next) if (e->Id == id) return e + 1;
    return NULL;
}

typedef VOID (NTAPI *WH_WORKITEM_ROUTINE)(PDEVICE_OBJECT, PVOID);
typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Device;
    WH_WORKITEM_ROUTINE Routine;
    PVOID Context;
    WH_DRIVER *Owner;
    BOOLEAN Referenced;
} WH_WORKITEM;

static VOID NTAPI workItemThunk(PVOID context)
{
    WH_WORKITEM *w = context;
    PDEVICE_OBJECT device = w->Device;
    WH_DRIVER *owner = w->Owner;
    BOOLEAN referenced = w->Referenced;
    /* The callback can free or requeue the work item. */
    w->Routine(device, w->Context);
    if (referenced) ObDereferenceObject(device);
    WhDropDriverWork(owner);
}

static PVOID NTAPI ioAllocateWorkItem(PDEVICE_OBJECT device)
{
    WH_WORKITEM *w = WhAlloc(NonPagedPool, sizeof(*w));
    if (w) w->Device = device;
    return w;
}

static VOID NTAPI ioFreeWorkItem(PVOID item) { WhFree(item); }

static VOID NTAPI ioQueueWorkItem(PVOID item, WH_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    WH_WORKITEM *w = item;
    w->Routine = routine;
    w->Context = context;
    w->Owner = WhHoldDriverWork((PVOID)routine);
    w->Referenced = (BOOLEAN)NT_SUCCESS(ObReferenceObjectByPointer(w->Device, 0, NULL, KernelMode));
    w->Item.WorkerRoutine = workItemThunk;
    w->Item.Parameter = w;
    w->Item.List.Flink = NULL;
    ExQueueWorkItem(&w->Item, type);
}

static NTSTATUS NTAPI ioReportResourceUsageShim(PUNICODE_STRING className, PDRIVER_OBJECT driver,
    PCM_RESOURCE_LIST driverList, ULONG driverSize, PDEVICE_OBJECT device, PCM_RESOURCE_LIST deviceList,
    ULONG deviceSize, BOOLEAN override, PBOOLEAN conflict)
{
    return IoReportResourceUsage(className, WhRealDriver(driver), driverList, driverSize, device,
                                 deviceList, deviceSize, override, conflict);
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
#include "../kernel/wdxpreinit.h"

NTSTATUS WhXpRunDriverEntry(WK_XP_DRIVER_ENTRY entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    return xpRunEntry(entry, driver, path);
}

VOID WhXpDropReinit(PDRIVER_OBJECT driver)
{
    xpDropReinit(driver);
}

VOID WhXpFlushReinit(VOID)
{
    xpFlushReinit();
}

static VOID NTAPI ioRegisterDriverReinitialization(PDRIVER_OBJECT driver, WK_XP_REINITIALIZE routine, PVOID context)
{
    xpQueueReinit(driver, routine, context);
}

/* --------------------------------------------------------------- Power */

static NTSTATUS NTAPI poCallDriver(PDEVICE_OBJECT device, PIRP irp) { return IoCallDriver(device, irp); }
static VOID NTAPI poStartNextPowerIrp(PIRP irp) { (void)irp; }

static POWER_STATE NTAPI poSetPowerState(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state)
{
    WH_NODE *n = WhNodeFromDevice(device);
    POWER_STATE old;
    old.DeviceState = PowerDeviceD0;
    if (n && type == DevicePowerState) {
        old.DeviceState = n->Power;
        n->Power = state.DeviceState;
        if (n->HostPdo) n->HostPdo->Power = state.DeviceState;
    }
    WhNodeRelease(n);
    return old;
}

static PVOID NTAPI poRegisterDeviceForIdleDetection(PDEVICE_OBJECT d, ULONG a, ULONG b, DEVICE_POWER_STATE s)
{
    (void)d; (void)a; (void)b; (void)s;
    return NULL;
}

static VOID NTAPI poSetDeviceBusy(PULONG idle) { (void)idle; }
static PVOID NTAPI poRegisterSystemState(PVOID handle, ULONG flags) { (void)flags; return handle ? handle : (PVOID)1; }
static VOID NTAPI poUnregisterSystemState(PVOID handle) { (void)handle; }

typedef VOID (NTAPI *WH_POWER_COMPLETE)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PVOID, PIO_STATUS_BLOCK);
typedef struct {
    WH_POWER_COMPLETE Routine;
    PVOID Context;
    UCHAR Minor;
    POWER_STATE State;
    PDEVICE_OBJECT Device;
} WH_POWER_REQUEST;

static NTSTATUS NTAPI powerRequestDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_POWER_REQUEST *r = context;
    (void)device;
    if (r->Routine) r->Routine(r->Device, r->Minor, r->State, r->Context, &irp->IoStatus);
    IoFreeIrp(irp);
    WhFree(r);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI poRequestPowerIrp(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state,
    WH_POWER_COMPLETE routine, PVOID context, PIRP *out)
{
    PDEVICE_OBJECT top = topOf(device);
    PIRP irp = IoAllocateIrp((CCHAR)(top->StackSize + 1), FALSE);
    PIO_STACK_LOCATION stack;
    WH_POWER_REQUEST *r = WhAlloc(NonPagedPool, sizeof(*r));
    if (out) *out = NULL;
    if (!irp || !r) { if (irp) IoFreeIrp(irp); WhFree(r); return STATUS_INSUFFICIENT_RESOURCES; }
    r->Routine = routine; r->Context = context; r->Minor = minor; r->State = state; r->Device = device;
    IoSetNextIrpStackLocation(irp);
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_POWER;
    stack->MinorFunction = minor;
    stack->Parameters.Power.Type = DevicePowerState;
    stack->Parameters.Power.State = state;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IoSetCompletionRoutine(irp, powerRequestDone, r, TRUE, TRUE, TRUE);
    if (out) *out = irp;
    IoCallDriver(top, irp);
    return STATUS_PENDING;
}

/* ----------------------------------------------------------------- Mm, Rtl */

static PVOID NTAPI mmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, ULONG cache,
    PVOID address, ULONG bugcheck, ULONG priority)
{
    (void)cache; (void)address; (void)bugcheck; (void)priority;
    return MmMapLockedPages(mdl, mode);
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
    (void)component; (void)level;
    va_start(args, format);
    WhLogV(format, args);
    va_end(args);
    return 0;
}

static VOID NTAPI dbgBreakPoint(void) { WhLog("host: DbgBreakPoint ignored\n"); }

static NTSTATUS NTAPI rtlUnicodeStringToInteger(PCUNICODE_STRING s, ULONG base, PULONG value)
{
    ULONG i = 0, n = s->Length / 2u, v = 0;
    BOOLEAN neg = FALSE;
    while (i < n && s->Buffer[i] == L' ') ++i;
    if (i < n && (s->Buffer[i] == L'-' || s->Buffer[i] == L'+')) neg = s->Buffer[i++] == L'-';
    if (!base) {
        base = 10;
        if (i + 1 < n && s->Buffer[i] == L'0') {
            WCHAR c = s->Buffer[i + 1];
            if (c == L'x') base = 16, i += 2; else if (c == L'o') base = 8, i += 2; else if (c == L'b') base = 2, i += 2;
        }
    }
    for (; i < n; ++i) {
        WCHAR c = s->Buffer[i];
        ULONG d = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 :
                  c >= L'A' && c <= L'F' ? c - L'A' + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
    }
    *value = neg ? (ULONG)-(LONG)v : v;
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
            whAlldvrm[], whAulldvrm[];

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
    E("KeInitializeTimerEx", keInitializeTimerEx),
    E("KeQueryInterruptTime", keQueryInterruptTime),
    E("KeQueryTickCount", keQueryTickCountShim),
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
    E("IoOpenDeviceRegistryKey", WhIoOpenDeviceRegistryKey),
    E("PoCallDriver", poCallDriver),
    E("PoStartNextPowerIrp", poStartNextPowerIrp),
    E("PoSetPowerState", poSetPowerState),
    E("PoRequestPowerIrp", poRequestPowerIrp),
    E("PoRegisterDeviceForIdleDetection", poRegisterDeviceForIdleDetection),
    E("PoSetDeviceBusy", poSetDeviceBusy),
    E("PoRegisterSystemState", poRegisterSystemState),
    E("PoUnregisterSystemState", poUnregisterSystemState),
    E("MmMapLockedPagesSpecifyCache", mmMapLockedPagesSpecifyCache),
    E("MmGetSystemRoutineAddress", mmGetSystemRoutineAddress),
    E("RtlAssert", rtlAssert),
    E("RtlUnicodeStringToInteger", rtlUnicodeStringToInteger),
    E("DbgPrintEx", dbgPrintEx),
    E("memset", crtMemset), E("memcpy", crtMemcpy), E("memmove", crtMemcpy), E("memcmp", crtMemcmp),
    E("strlen", crtStrlen), E("wcslen", crtWcslen), E("strcpy", crtStrcpy), E("wcscpy", crtWcscpy),
    E("wcscat", crtWcscat), E("strcmp", crtStrcmp), E("wcscmp", crtWcscmp), E("_stricmp", crtStricmp),
    E("_wcsicmp", crtWcsicmp), E("strncmp", crtStrncmp), E("strncpy", crtStrncpy),
    E("toupper", crtToupper), E("tolower", crtTolower), E("towupper", crtTowupper), E("towlower", crtTowlower),
    E("_allmul", whAllmul), E("_alldiv", whAlldiv), E("_aulldiv", whAulldiv), E("_allrem", whAllrem),
    E("_aullrem", whAullrem), E("_allshl", whAllshl), E("_allshr", whAllshr), E("_aullshr", whAullshr),
    E("_alldvrm", whAlldvrm), E("_aulldvrm", whAulldvrm),
    E("NtBuildNumber", &hostBuildNumber),
    { NULL, NULL }
};

/* Used before the kernel's own on NT 3.1 to 3.51 (hexport.c). */
const WH_EXPORT WhExactInterlocked[] = {
    E("InterlockedIncrement", interlockedIncrement),
    E("InterlockedDecrement", interlockedDecrement),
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

const WH_EXPORT WhKernelOverride[] = {
    E("IoCreateDevice", WhIoCreateDevice),
    E("IoDeleteDevice", WhIoDeleteDevice),
    E("IoDetachDevice", WhIoDetachDevice),
    E("IoAttachDeviceToDeviceStack", WhIoAttachDeviceToDeviceStack),
    E("KeCancelTimer", keCancelTimer),
    E("IoReportResourceUsage", ioReportResourceUsageShim),
    E("IoRegisterDriverReinitialization", ioRegisterDriverReinitialization),
    E("IoAllocateDriverObjectExtension", ioAllocateDriverObjectExtension),
    E("IoGetDriverObjectExtension", ioGetDriverObjectExtension),
    E("DbgPrint", dbgPrint),
    E("DbgBreakPoint", dbgBreakPoint),
    { NULL, NULL }
};

const WH_EXPORT WhHalFallback[] = {
    E("KfAcquireSpinLock", kfAcquireSpinLock),
    E("KfReleaseSpinLock", kfReleaseSpinLock),
    E("KfRaiseIrql", kfRaiseIrql),
    E("KfLowerIrql", kfLowerIrql),
    E("KeRaiseIrqlToDpcLevel", keRaiseIrqlToDpcLevel),
    E("KeRaiseIrqlToSynchLevel", keRaiseIrqlToSynchLevel),
    E("KeAcquireInStackQueuedSpinLock", keAcquireInStackQueuedSpinLockF),
    E("KeReleaseInStackQueuedSpinLock", keReleaseInStackQueuedSpinLockF),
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

NTSTATUS WhKernelInit(void)
{
    KeInitializeSpinLock(&timerLock);
    WhCallbackInit();
    return STATUS_SUCCESS;
}
