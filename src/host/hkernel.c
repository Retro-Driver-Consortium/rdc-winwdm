/* NT kernel and HAL services that WDM drivers import but NT 3.1 - 4.0 lack,
 * plus small runtime helpers shared by the host. */
#include "host.h"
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
    return __atomic_add_fetch(value, add, __ATOMIC_SEQ_CST);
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

static LONG __fastcall interlockedIncrement(volatile LONG *v) { return __atomic_add_fetch(v, 1, __ATOMIC_SEQ_CST); }
static LONG __fastcall interlockedDecrement(volatile LONG *v) { return __atomic_sub_fetch(v, 1, __ATOMIC_SEQ_CST); }
static LONG __fastcall interlockedExchange(volatile LONG *v, LONG x) { return __atomic_exchange_n(v, x, __ATOMIC_SEQ_CST); }
static LONG __fastcall interlockedExchangeAdd(volatile LONG *v, LONG x) { return __atomic_fetch_add(v, x, __ATOMIC_SEQ_CST); }
static LONG __fastcall interlockedCompareExchange(volatile LONG *v, LONG x, LONG c)
{
    __atomic_compare_exchange_n(v, &c, x, FALSE, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return c;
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
    if (__atomic_sub_fetch(&mutex->Count, 1, __ATOMIC_SEQ_CST) != 0) {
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
    if (__atomic_add_fetch(&mutex->Count, 1, __ATOMIC_SEQ_CST) != 1)
        KeSetEvent(&mutex->Event, 0, FALSE);
    KeLowerIrql(old);
}

static BOOLEAN __fastcall exTryToAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    LONG one = 1;
    KeRaiseIrql(APC_LEVEL, &old);
    if (__atomic_compare_exchange_n(&mutex->Count, &one, 0, FALSE, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        mutex->Owner = (PKTHREAD)1;
        mutex->OldIrql = old;
        return TRUE;
    }
    KeLowerIrql(old);
    return FALSE;
}

static VOID __fastcall exAcquireFastMutexUnsafe(PFAST_MUTEX mutex)
{
    if (__atomic_sub_fetch(&mutex->Count, 1, __ATOMIC_SEQ_CST) != 0)
        KeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    mutex->Owner = (PKTHREAD)1;
}

static VOID __fastcall exReleaseFastMutexUnsafe(PFAST_MUTEX mutex)
{
    mutex->Owner = NULL;
    if (__atomic_add_fetch(&mutex->Count, 1, __ATOMIC_SEQ_CST) != 1)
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
    t = findTimer(timer, period != 0);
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
    return (BOOLEAN)WhWdmVersionAvailable(major, minor);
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
} WH_WORKITEM;

static VOID NTAPI workItemThunk(PVOID context)
{
    WH_WORKITEM *w = context;
    w->Routine(w->Device, w->Context);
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

typedef VOID (NTAPI *WH_REINIT)(PDRIVER_OBJECT, PVOID, ULONG);
static VOID NTAPI ioRegisterDriverReinitialization(PDRIVER_OBJECT driver, WH_REINIT routine, PVOID context)
{
    /* The host calls the routine once after the driver's entry point. */
    WhLog("host: driver reinitialization requested\n");
    routine(driver, context, 1);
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
    char text[WH_MAX_NAME];
    ULONG i;
    for (i = 0; i < name->Length / 2u && i + 1 < sizeof(text); ++i) text[i] = (char)name->Buffer[i];
    text[i] = 0;
    return WhResolveImport("ntoskrnl.exe", text);
}

static VOID NTAPI rtlAssert(PVOID assertion, PVOID file, ULONG line, PCHAR message)
{
    WhLog("ASSERT %s at %s:%u %s\n", (char *)assertion, (char *)file, line, message ? message : "");
}

static ULONG __cdecl dbgPrint(PCSTR format, ...)
{
    __builtin_va_list args;
    __builtin_va_start(args, format);
    WhLogV(format, args);
    __builtin_va_end(args);
    return 0;
}

static ULONG __cdecl dbgPrintEx(ULONG component, ULONG level, PCSTR format, ...)
{
    __builtin_va_list args;
    (void)component; (void)level;
    __builtin_va_start(args, format);
    WhLogV(format, args);
    __builtin_va_end(args);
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

/* A small formatter for _snwprintf, swprintf, sprintf and _snprintf. */
typedef struct { PVOID Out; SIZE_T Cap, Len; BOOLEAN Wide; } FMT;

static void fput(FMT *f, ULONG c)
{
    if (f->Len + 1 < f->Cap || f->Cap == (SIZE_T)-1) {
        if (f->Wide) ((PWCHAR)f->Out)[f->Len] = (WCHAR)c; else ((PCHAR)f->Out)[f->Len] = (CHAR)c;
    }
    ++f->Len;
}

static void fnum(FMT *f, ULONGLONG v, unsigned base, int width, char pad, BOOLEAN upper, BOOLEAN neg)
{
    char d[24];
    int n = 0;
    do { unsigned x = (unsigned)(v % base); d[n++] = (char)(x < 10 ? '0' + x : (upper ? 'A' : 'a') + x - 10); v /= base; } while (v);
    if (neg) { if (pad == '0') fput(f, '-'); else ++n; }
    while (width-- > n) fput(f, (UCHAR)pad);
    if (neg) { if (pad != '0') { fput(f, '-'); --n; } }
    while (n) fput(f, (UCHAR)d[--n]);
}

static int fmtv(FMT *f, const void *format, __builtin_va_list a)
{
    const UCHAR *n8 = format;
    const WCHAR *n16 = format;
    for (;;) {
        ULONG c = f->Wide ? *n16++ : *n8++;
        int width = 0, longs = 0, shortForm = 0;
        char pad = ' ';
        if (!c) break;
        if (c != '%') { fput(f, c); continue; }
        c = f->Wide ? *n16++ : *n8++;
        while (c == '-' || c == '#' || c == '+' || c == ' ' || c == '0') { if (c == '0') pad = '0'; c = f->Wide ? *n16++ : *n8++; }
        while (c >= '0' && c <= '9') { width = width * 10 + (int)(c - '0'); c = f->Wide ? *n16++ : *n8++; }
        if (c == '.') { c = f->Wide ? *n16++ : *n8++; while (c >= '0' && c <= '9') c = f->Wide ? *n16++ : *n8++; }
        while (c == 'l' || c == 'h' || c == 'w' || c == 'I') {
            if (c == 'l' || c == 'w') ++longs; else if (c == 'h') shortForm = 1;
            else if (c == 'I') { ULONG x = f->Wide ? n16[0] : n8[0], y = f->Wide ? n16[1] : n8[1];
                if (x == '6' && y == '4') { longs = 2; if (f->Wide) n16 += 2; else n8 += 2; } }
            c = f->Wide ? *n16++ : *n8++;
        }
        switch (c) {
        case 'd': case 'i': {
            LONGLONG v = longs >= 2 ? __builtin_va_arg(a, LONGLONG) : __builtin_va_arg(a, LONG);
            fnum(f, v < 0 ? (ULONGLONG)-v : (ULONGLONG)v, 10, width, pad, FALSE, v < 0);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            ULONGLONG v = longs >= 2 ? __builtin_va_arg(a, ULONGLONG) : __builtin_va_arg(a, ULONG);
            fnum(f, v, c == 'u' ? 10 : c == 'o' ? 8 : 16, width, pad, c == 'X', FALSE);
            break;
        }
        case 'p': fnum(f, (ULONG_PTR)__builtin_va_arg(a, PVOID), 16, 8, '0', TRUE, FALSE); break;
        case 'c': case 'C': fput(f, (ULONG)__builtin_va_arg(a, int)); break;
        case 's': case 'S': {
            /* %s is the format's own width, %S and %ls/%hs select the other one. */
            BOOLEAN wideArg = c == 's' ? (shortForm ? FALSE : longs ? TRUE : f->Wide) : (shortForm ? FALSE : !f->Wide || longs);
            PVOID s = __builtin_va_arg(a, PVOID);
            if (!s) s = wideArg ? (PVOID)L"(null)" : (PVOID)"(null)";
            if (wideArg) { PCWSTR w = s; while (*w) fput(f, *w++); }
            else { const UCHAR *b = s; while (*b) fput(f, *b++); }
            break;
        }
        case 'Z': {
            PUNICODE_STRING u = __builtin_va_arg(a, PUNICODE_STRING);
            ULONG i;
            if (u && u->Buffer) for (i = 0; i < u->Length / 2u; ++i) fput(f, u->Buffer[i]);
            break;
        }
        case '%': fput(f, '%'); break;
        default: fput(f, c); break;
        }
    }
    if (f->Cap && f->Cap != (SIZE_T)-1) {
        SIZE_T end = f->Len < f->Cap ? f->Len : f->Cap - 1;
        if (f->Wide) ((PWCHAR)f->Out)[end] = 0; else ((PCHAR)f->Out)[end] = 0;
    } else if (f->Cap == (SIZE_T)-1) {
        if (f->Wide) ((PWCHAR)f->Out)[f->Len] = 0; else ((PCHAR)f->Out)[f->Len] = 0;
    }
    return (int)f->Len;
}

static int __cdecl crtSnwprintf(WCHAR *out, size_t cap, const WCHAR *format, ...)
{
    FMT f = { out, cap, 0, TRUE };
    __builtin_va_list a;
    int n;
    __builtin_va_start(a, format);
    n = fmtv(&f, format, a);
    __builtin_va_end(a);
    return (SIZE_T)n >= cap ? -1 : n;
}

static int __cdecl crtSwprintf(WCHAR *out, const WCHAR *format, ...)
{
    FMT f = { out, (SIZE_T)-1, 0, TRUE };
    __builtin_va_list a;
    int n;
    __builtin_va_start(a, format);
    n = fmtv(&f, format, a);
    __builtin_va_end(a);
    return n;
}

static int __cdecl crtSnprintf(char *out, size_t cap, const char *format, ...)
{
    FMT f = { out, cap, 0, FALSE };
    __builtin_va_list a;
    int n;
    __builtin_va_start(a, format);
    n = fmtv(&f, format, a);
    __builtin_va_end(a);
    return (SIZE_T)n >= cap ? -1 : n;
}

static int __cdecl crtSprintf(char *out, const char *format, ...)
{
    FMT f = { out, (SIZE_T)-1, 0, FALSE };
    __builtin_va_list a;
    int n;
    __builtin_va_start(a, format);
    n = fmtv(&f, format, a);
    __builtin_va_end(a);
    return n;
}

static int __cdecl crtVsnprintf(char *out, size_t cap, const char *format, __builtin_va_list a)
{
    FMT f = { out, cap, 0, FALSE };
    int n = fmtv(&f, format, a);
    return (SIZE_T)n >= cap ? -1 : n;
}

static int __cdecl crtVsnwprintf(WCHAR *out, size_t cap, const WCHAR *format, __builtin_va_list a)
{
    FMT f = { out, cap, 0, TRUE };
    int n = fmtv(&f, format, a);
    return (SIZE_T)n >= cap ? -1 : n;
}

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

/* Data exports newer kernels have: the host keeps their values. */
static ULONG hostHighestUser = 0x7ffeffff;
static PVOID hostHighestUserAddress = (PVOID)0x7ffeffff;
static BOOLEAN hostDebuggerEnabled = FALSE;
static ULONG hostBuildNumber = 0xf0000000 | 528;   /* only used by NT 3.1 (build 528) */

extern char whAllmul[], whAlldiv[], whAulldiv[], whAllrem[], whAullrem[], whAllshl[], whAllshr[], whAullshr[],
            whAlldvrm[], whAulldvrm[];

#define E(name, fn) { name, (PVOID)(fn) }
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
    E("_snwprintf", crtSnwprintf), E("swprintf", crtSwprintf), E("_snprintf", crtSnprintf),
    E("sprintf", crtSprintf), E("_vsnprintf", crtVsnprintf), E("_vsnwprintf", crtVsnwprintf),
    E("_allmul", whAllmul), E("_alldiv", whAlldiv), E("_aulldiv", whAulldiv), E("_allrem", whAllrem),
    E("_aullrem", whAullrem), E("_allshl", whAllshl), E("_allshr", whAllshr), E("_aullshr", whAullshr),
    E("_alldvrm", whAlldvrm), E("_aulldvrm", whAulldvrm),
    E("MmHighestUserAddress", &hostHighestUserAddress),
    E("MmUserProbeAddress", &hostHighestUser),
    E("KdDebuggerEnabled", &hostDebuggerEnabled),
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
