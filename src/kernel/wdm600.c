/* Portable WDM 6.00 services for the opt-in (record 0083, section 3).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stddef.h>
#include "wdm600.h"
#ifdef _WIN64
void __cpuidex(int registers[4], int leaf, int subleaf);
#pragma intrinsic(__cpuidex)
#endif
#ifdef WK_W600_98
#include "wkw120opt.h"
#endif
#include "wdm600irq.h"
#include "wdmsvc.h"
#include "wdxpversion.h"
#include "wkcc.h"
#include "wkw120downcase.h"
#include "wdm_csq.h"
#include "wdmscanf.h"
#include "wdm600memory.h"
#ifdef WK_W600_98
#define WK600_CAN_RAISE() (Wk600LookupBase("ExRaiseStatus") != NULL)
#else
#define WK600_CAN_RAISE() TRUE
#endif
#include "wdm600compat.h"
#undef WK600_CAN_RAISE
#include "wdm600p2.h"

#ifndef WK_HOST_TEST
/* WDK 7.1 wdm.h: KGUARDED_MUTEX overlays FAST_MUTEX on x86 and on x64
 * (record 0088: the NT stub builds this file for both). */
#ifdef _WIN64
WK_STATIC_ASSERT(sizeof(FAST_MUTEX) == 56);
WK_STATIC_ASSERT(offsetof(FAST_MUTEX, Event) == 24);
WK_STATIC_ASSERT(offsetof(WK_600_CONNECT, u) == 8);
WK_STATIC_ASSERT(offsetof(WK_600_FULLY_SPECIFIED, Group) == 64);
WK_STATIC_ASSERT(offsetof(WK_600_MESSAGE_BASED, Fallback) == 48);
WK_STATIC_ASSERT(offsetof(WK_600_DISCONNECT, Context) == 8);
#else
WK_STATIC_ASSERT(sizeof(FAST_MUTEX) == 32);
WK_STATIC_ASSERT(offsetof(FAST_MUTEX, Event) == 12);
WK_STATIC_ASSERT(offsetof(WK_600_CONNECT, u) == 4);
WK_STATIC_ASSERT(offsetof(WK_600_FULLY_SPECIFIED, Group) == 40);
WK_STATIC_ASSERT(offsetof(WK_600_MESSAGE_BASED, Fallback) == 24);
WK_STATIC_ASSERT(offsetof(WK_600_DISCONNECT, Context) == 4);
#endif
#endif

/* A guarded mutex uses the backend's fast-mutex gate without raising IRQL.
 * There are no APCs. Safe acquire/release also count a guarded region;
 * callers of the unsafe forms manage their own region. */
static VOID FASTCALL keInitializeGuardedMutex(PFAST_MUTEX mutex)
{
    mutex->Count = 1;
    mutex->Owner = NULL;
    mutex->Contention = 0;
    mutex->OldIrql = 0;
    Wk600InitializeGate(&mutex->Event);
}

static VOID NTAPI keEnterGuardedRegion(VOID)
{
    Wk600GuardedRegion(1);
}

static VOID NTAPI keLeaveGuardedRegion(VOID)
{
    Wk600GuardedRegion(-1);
}

/* WDK 7.1 wdm.h: a raised IRQL disables all APCs; a critical region
 * disables only normal APCs. Windows 9x has no APC delivery to defer. */
static BOOLEAN NTAPI keAreAllApcsDisabled(VOID)
{
    typedef KIRQL (NTAPI *GET_IRQL)(VOID);
    GET_IRQL irql = (GET_IRQL)Wk600LookupBase("KeGetCurrentIrql");
    return Wk600GuardedRegion(0) != 0 || (irql && irql() >= APC_LEVEL);
}

static BOOLEAN NTAPI keAreApcsDisabled(VOID)
{
#ifndef WK_W600_98
    if (Wk600NormalApcsDisabled()) return TRUE;
#else
    /* The supplement cannot inspect native critical-region thread state. */
#endif
    return Wk600GuardedRegion(0) != 0;
}

static VOID FASTCALL keAcquireGuardedMutex(PFAST_MUTEX mutex)
{
    keEnterGuardedRegion();
    Wk600AcquireMutex(mutex);
}

static VOID FASTCALL keReleaseGuardedMutex(PFAST_MUTEX mutex)
{
    Wk600ReleaseMutex(mutex);
    keLeaveGuardedRegion();
}

static BOOLEAN FASTCALL keTryToAcquireGuardedMutex(PFAST_MUTEX mutex)
{
    if (!Wk600TryMutex(mutex)) return FALSE;
    keEnterGuardedRegion();
    return TRUE;
}

static const WK_XP_VERSION_FACTS *versionFacts(ULONG level)
{
#ifdef WK_W600_98
    if (!level) return WkW600NativeVersion();
#endif
    return WkXpFactsForWdm(level);
}

/* The NTDDI includes the reported service pack in bits 15:8
 * (WDK 7.1 sdkddkver.h). */
static BOOLEAN NTAPI rtlIsNtDdiVersionAvailable(ULONG version)
{
    ULONG level = Wk600ReportedLevel();
    return level && version <=
        (WkXpNtDdiForWdm(level) | ((ULONG)versionFacts(level)->ServicePackMajor << 8));
}

/* The service pack field occupies bits 15:8 (WDK 7.1 sdkddkver.h). */
static BOOLEAN NTAPI rtlIsServicePackVersionInstalled(ULONG version)
{
    ULONG level = Wk600ReportedLevel();
    ULONG base = version & 0xffff0000UL;
    ULONG current = WkXpNtDdiForWdm(level);
    ULONG sp = (version >> 8) & 0xff;
    if (!level) return FALSE; /* The native Windows 9x version has no NTDDI. */
    return base == current && sp <= versionFacts(level)->ServicePackMajor;
}

/* Windows 9x runs on one processor in group zero. ALL_PROCESSOR_GROUPS
 * (WDK 7.1 wdm.h) also selects that processor. */
static ULONG NTAPI keQueryActiveProcessorCount(KAFFINITY *mask)
{
    if (mask) *mask = 1;
    return 1;
}

static ULONG NTAPI keQueryProcessorCountEx(USHORT group)
{
    return group == 0 || group == 0xffff;
}

static ULONG NTAPI keQueryMaximumProcessorCount(VOID) { return 1; }
static USHORT NTAPI keQueryActiveGroupCount(VOID) { return 1; }

static ULONG NTAPI keGetCurrentProcessorNumberEx(WK_600_PROCESSOR_NUMBER *number)
{
    if (number) {
        number->Group = 0;
        number->Number = 0;
        number->Reserved = 0;
    }
    return 0;
}

static ULONG NTAPI ioSizeofWorkItem(VOID) { return sizeof(WK_600_WORK_ITEM); }

static VOID NTAPI ioInitializeWorkItem(PVOID object, WK_600_WORK_ITEM *item)
{
    Wk600InitWorkItem(item, object);
}

/* Windows 8.1 ExTryQueueWorkItem treats a linked entry as WORKER_INVALID,
 * subcode 1. FALSE is the refusal of a valid direct-handoff request. */
static VOID badWorkSubmission(PVOID item, WORK_QUEUE_TYPE type)
{
    typedef VOID (NTAPI *BUGCHECK)(ULONG, ULONG_PTR, ULONG_PTR, ULONG_PTR, ULONG_PTR);
    BUGCHECK stop = (BUGCHECK)Wk600LookupBase("KeBugCheckEx");
    if (stop) stop(0xe4, 1, (ULONG_PTR)item, (ULONG_PTR)type, 0);
}

#ifdef WK_W600_98
static VOID NTAPI ioUninitializeWorkItem(WK_600_WORK_ITEM *item)
{
    WkW600UninitializeWorkItem(item);
}

static BOOLEAN NTAPI ioTryQueueWorkItem(WK_600_WORK_ITEM *item, WK_600_WORK_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    /* The native executive does not expose direct handoff to a waiter. */
    (void)routine; (void)context;
    if (WkW600WorkPending(item)) badWorkSubmission(item, type);
    return FALSE;
}

static VOID NTAPI ioQueueWorkItemEx(WK_600_WORK_ITEM *item, WK_600_WORK_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    (void)WkW600QueueExtendedWork(item, routine, type, context);
}
#else
static WK_600_HOLD_IMAGE imageHold;
static WK_600_RELEASE_IMAGE imageRelease;
static VOID NTAPI runWorkItem(PVOID parameter);
static PWORKER_THREAD_ROUTINE workEntry = runWorkItem;

VOID Wk600SetImageHolds(WK_600_HOLD_IMAGE hold, WK_600_RELEASE_IMAGE release,
    PWORKER_THREAD_ROUTINE entry)
{
    imageHold = hold;
    imageRelease = release;
    workEntry = entry ? entry : runWorkItem;
}

PVOID NTAPI Wk600RunWorkItem(PVOID parameter)
{
    WK_600_WORK_ITEM *item = parameter;
    ULONG token = Wk600WorkLock();
    PVOID object = item->Object, context = item->Context, hold = item->Hold;
    WK_600_WORK_CALL call = item->Call;
    BOOLEAN legacy = item->Legacy;
    PVOID last;
    item->Hold = NULL;
    item->Queued = FALSE;
    Wk600WorkUnlock(token);
    /* A routine may free its own item (WDK 7.1 wdm.h). */
    if (legacy) call.Legacy(object, context);
    else call.Extended(object, context, item);
    /* The hold's object (the adopted driver object, which keeps the stub's
     * image that runs this code) is dropped last, by the entry: the device
     * may be another driver's, whose reference keeps only that driver. */
    last = hold ? imageRelease(hold) : NULL;
    if (!last) return object;
    Wk600DereferenceObject(object);
    return last;
}

static VOID NTAPI runWorkItem(PVOID parameter)
{
    Wk600DereferenceObject(Wk600RunWorkItem(parameter));
}

static VOID NTAPI ioUninitializeWorkItem(WK_600_WORK_ITEM *item)
{
    ULONG token = Wk600WorkLock();
    if (!item->Queued) {
        item->Object = NULL;
        item->Call.Extended = NULL;
        item->Context = NULL;
    }
    Wk600WorkUnlock(token);
}

static BOOLEAN submitWorkItem(WK_600_WORK_ITEM *item, WK_600_WORK_CALL call,
    WORK_QUEUE_TYPE type, PVOID context, BOOLEAN legacy, BOOLEAN tryOnly)
{
    ULONG token = Wk600WorkLock();
    if (tryOnly && item->Queued) {
        Wk600WorkUnlock(token);
        badWorkSubmission(item, type);
        return FALSE;
    }
    if ((legacy ? !call.Legacy : !call.Extended) || !item->Object || item->Queued ||
        (tryOnly && !Wk600WorkerAvailable())) {
        Wk600WorkUnlock(token);
        return FALSE;
    }
    item->Hold = imageHold ?
        imageHold(legacy ? (PVOID)call.Legacy : (PVOID)call.Extended) : NULL;
    /* An adopting stub's worker entry runs in the stub: an item is queued
     * only with a hold that keeps it, refused when the stub has none to give. */
    if (imageHold && !item->Hold) {
        Wk600WorkUnlock(token);
        return FALSE;
    }
    Wk600ReferenceObject(item->Object);
    item->Call = call;
    item->Legacy = legacy;
    item->Work.WorkerRoutine = workEntry;
    item->Context = context;
    item->Queued = TRUE;
    Wk600QueueWorkItem(&item->Work, type);
    Wk600WorkUnlock(token);
    Wk600SignalWork();
    return TRUE;
}

static BOOLEAN NTAPI ioTryQueueWorkItem(WK_600_WORK_ITEM *item, WK_600_WORK_ROUTINE routine,
                                       WORK_QUEUE_TYPE type, PVOID context)
{
    WK_600_WORK_CALL call;
    call.Extended = routine;
    return submitWorkItem(item, call, type, context, FALSE, TRUE);
}

static VOID NTAPI ioQueueWorkItemEx(WK_600_WORK_ITEM *item, WK_600_WORK_ROUTINE routine,
                                    WORK_QUEUE_TYPE type, PVOID context)
{
    WK_600_WORK_CALL call;
    call.Extended = routine;
    (void)submitWorkItem(item, call, type, context, FALSE, FALSE);
}

static WK_600_WORK_ITEM *NTAPI ioAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_600_WORK_ITEM *item = WkSvcAllocate(sizeof(*item));
    if (item) {
        Wk600InitWorkItem(item, device);
        item->Allocated = TRUE;
    }
    return item;
}

static VOID NTAPI ioFreeWorkItem(WK_600_WORK_ITEM *item)
{
    if (item->Allocated) WkSvcFree(item);
}

static VOID NTAPI ioQueueWorkItem(WK_600_WORK_ITEM *item, WK_600_LEGACY_WORK_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    WK_600_WORK_CALL call;
    call.Legacy = routine;
    (void)submitWorkItem(item, call, type, context, TRUE, FALSE);
}

/* The NT binders use one layout for the whole family on kernels predating
 * IoSizeofWorkItem. WkSvcAllocate uses the NT backend's nonpaged pool tag. */
PVOID Wk600LookupWorkItemOverride(const char *name)
{
    static const WK_RTL_EXPORT overrides[] = {
        { "IoAllocateWorkItem", (PVOID)ioAllocateWorkItem },
        { "IoFreeWorkItem", (PVOID)ioFreeWorkItem },
        { "IoQueueWorkItem", (PVOID)ioQueueWorkItem },
        { NULL, NULL }
    };
    const WK_RTL_EXPORT *entry;

    if (!name || Wk600LookupBase("IoSizeofWorkItem")) return NULL;
    for (entry = overrides; entry->Name; ++entry) {
        const char *left = name, *right = entry->Name;
        while (*left && *left == *right) { ++left; ++right; }
        if (*left == *right) return entry->Address;
    }
    return NULL;
}
#endif

static NTSTATUS connectLine(ULONG *version, PDEVICE_OBJECT pdo, PKINTERRUPT *out,
    PKSERVICE_ROUTINE routine, PVOID context, PKSPIN_LOCK lock, KIRQL synchronize,
    BOOLEAN floatingSave)
{
    WK_600_IRQ line;
    NTSTATUS status = Wk600InterruptLine(pdo, &line);
    if (!NT_SUCCESS(status)) {
        /* Retry with the translated interrupt resources supplied by the caller. */
        *version = WK_600_CONNECT_FULLY;
        return status;
    }
    return Wk600ConnectInterrupt(out, routine, context, lock, line.Vector, line.Irql,
        (KIRQL)(synchronize > line.Irql ? synchronize : line.Irql),
        line.Latched ? Latched : LevelSensitive, line.Shared, 1, floatingSave);
}

/* Only line interrupts exist here. If the caller supplies a fallback ISR,
 * report a successful message-based fallback as a line connection. */
static NTSTATUS NTAPI ioConnectInterruptEx(WK_600_CONNECT *parameters)
{
    NTSTATUS status;
    WK_600_FULLY_SPECIFIED *fully;
    WK_600_LINE_BASED *line;
    WK_600_MESSAGE_BASED *message;

    switch (parameters->Version) {
    case WK_600_CONNECT_FULLY:
    case WK_600_CONNECT_GROUP:
        fully = &parameters->u.fully;
        if (parameters->Version == WK_600_CONNECT_GROUP && fully->Group)
            return STATUS_INVALID_PARAMETER;
        return Wk600ConnectInterrupt(fully->Interrupt, fully->Routine, fully->Context, fully->Lock,
            fully->Vector, fully->Irql, fully->Synchronize, fully->Mode, fully->Shared,
            fully->Mask, fully->FloatingSave);
    case WK_600_CONNECT_LINE:
        line = &parameters->u.line;
        return connectLine(&parameters->Version, line->Pdo, line->Interrupt, line->Routine,
            line->Context, line->Lock, line->Synchronize, line->FloatingSave);
    case WK_600_CONNECT_MESSAGE:
        message = &parameters->u.message;
        if (!message->Fallback) {
            parameters->Version = WK_600_CONNECT_FULLY;
            return STATUS_NOT_SUPPORTED;
        }
        status = connectLine(&parameters->Version, message->Pdo, message->Interrupt,
            message->Fallback, message->Context, message->Lock, message->Synchronize,
            message->FloatingSave);
        if (NT_SUCCESS(status)) parameters->Version = WK_600_CONNECT_LINE;
        return status;
    default:
        /* An unknown connection type gets the highest supported version. */
        parameters->Version = WK_600_CONNECT_GROUP;
        return STATUS_NOT_SUPPORTED;
    }
}

/* A live connection is a backend line object, including an MSI fallback. */
static VOID NTAPI ioDisconnectInterruptEx(WK_600_DISCONNECT *parameters)
{
    if (parameters && parameters->Context && parameters->Version != WK_600_CONNECT_MESSAGE)
        Wk600DisconnectInterrupt(parameters->Context);
}

/* There is no VMM power-setting source or ETW session controller. */
typedef struct WK_600_REGISTRATION {
    struct WK_600_REGISTRATION *Next;
    ULONG Handle;
    GUID Id;
    PVOID Callback;
    PVOID Context;
    BOOLEAN Tracing;
} WK_600_REGISTRATION;

static WK_600_REGISTRATION *registrations;
static ULONG lastRegistration;

static ULONG registerCallback(const GUID *id, PVOID callback, PVOID context, BOOLEAN tracing)
{
    WK_600_REGISTRATION *registration = WkSvcAllocate(sizeof(*registration));
    KIRQL irql;
    ULONG handle;
    if (!registration) return 0;
    registration->Id = *id;
    registration->Callback = callback;
    registration->Context = context;
    registration->Tracing = tracing;
    irql = WkSvcLock();
    handle = lastRegistration == 0xffffffffUL ? 0 : ++lastRegistration;
    if (handle) {
        registration->Handle = handle;
        registration->Next = registrations;
        registrations = registration;
    }
    WkSvcUnlock(irql);
    if (!handle) WkSvcFree(registration);
    return handle;
}

static NTSTATUS unregisterCallback(ULONGLONG handle, BOOLEAN tracing)
{
    KIRQL irql = WkSvcLock();
    WK_600_REGISTRATION **link = &registrations;
    WK_600_REGISTRATION *entry;
    while (*link && ((*link)->Handle != handle || (*link)->Tracing != tracing)) link = &(*link)->Next;
    entry = *link;
    if (entry) *link = entry->Next;
    WkSvcUnlock(irql);
    if (!entry) return STATUS_INVALID_HANDLE;
    WkSvcFree(entry);
    return STATUS_SUCCESS;
}

/* There is no system power-setting source that would invoke this callback. */
static NTSTATUS NTAPI poRegisterPowerSettingCallback(PDEVICE_OBJECT device, const GUID *setting,
    PVOID callback, PVOID context, PVOID *handle)
{
    (void)device;
    if (!setting || !handle) return STATUS_INVALID_PARAMETER;
    *handle = (PVOID)(ULONG_PTR)registerCallback(setting, callback, context, FALSE);
    return *handle ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS NTAPI poUnregisterPowerSettingCallback(PVOID handle)
{
    return unregisterCallback((ULONG_PTR)handle, FALSE);
}

/* Private hosted IRP bit, outside the WDK 7.1 wdm.h IRP_* flags. */
#define WK_600_SYSTEM_WAKE 0x10000000UL
static VOID NTAPI poSetSystemWake(PIRP irp) { irp->Flags |= WK_600_SYSTEM_WAKE; }
static BOOLEAN NTAPI poGetSystemWake(PIRP irp) { return (irp->Flags & WK_600_SYSTEM_WAKE) != 0; }

/* The VMM has no ETW controller to enable a provider. */
static NTSTATUS NTAPI etwRegister(const GUID *id, PVOID callback, PVOID context, ULONGLONG *handle)
{
    if (!id || !handle) return STATUS_INVALID_PARAMETER;
    *handle = registerCallback(id, callback, context, TRUE);
    return *handle ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS NTAPI etwUnregister(ULONGLONG handle)
{
    return unregisterCallback(handle, TRUE);
}

/* The VMM has no ETW session controller to supply level or keyword filters. */
static BOOLEAN NTAPI etwProviderEnabled(ULONGLONG handle, UCHAR level, ULONGLONG keyword)
{
    (void)handle; (void)level; (void)keyword;
    return FALSE;
}

/* No ETW session controller supplies event filters. */
static BOOLEAN NTAPI etwEventEnabled(ULONGLONG handle, PVOID descriptor)
{
    (void)handle; (void)descriptor;
    return FALSE;
}

/* There is no ETW session buffer or reader to receive a trace event. */
static NTSTATUS NTAPI etwWrite(ULONGLONG handle, PVOID descriptor, const GUID *activity,
    ULONG count, PVOID data)
{
    (void)handle; (void)descriptor; (void)activity; (void)count; (void)data;
    return STATUS_SUCCESS;
}

/* There is no ETW session buffer to receive the related activity ID. */
static NTSTATUS NTAPI etwWriteTransfer(ULONGLONG handle, PVOID descriptor, const GUID *activity,
    const GUID *related, ULONG count, PVOID data)
{
    (void)related;
    return etwWrite(handle, descriptor, activity, count, data);
}

/* WDK 7.1 evntprov.h EVENT_ACTIVITY_CTRL_* operations use a locally
 * unique ID. The sequence is unique for the lifetime of this kernel. */
static NTSTATUS NTAPI etwActivityIdControl(ULONG code, GUID *id)
{
    static volatile LONG sequence;
    static const GUID seed = { 0x877fa2bd, 0x84cb, 0x4300, { 0x80, 0xf9, 0x2a, 0x97, 0x75, 0x99, 0x74, 0x51 } };
    GUID next;
    if (!id || code < 1 || code > 5) return STATUS_INVALID_PARAMETER;
    if (code == 3 || code == 5) {
        ULONG old;
        do {
            old = (ULONG)sequence;
            if (old == 0xffffffffUL) return STATUS_INSUFFICIENT_RESOURCES;
        } while ((ULONG)WK_CMPXCHG(&sequence, old + 1, old) != old);
        next = seed;
        next.Data1 = old + 1;
        if (code == 3) { *id = next; return STATUS_SUCCESS; }
    } else if (code == 2 || code == 4) next = *id;
    return Wk600ThreadActivity(code == 2 ? NULL : id, code == 1 ? NULL : &next);
}

/* The IRP starts at normal priority (2). Store a hint in the hosted IRP's
 * private high flag bits, outside the WDK 7.1 wdm.h IRP_* flags. Zero means
 * unset; the I/O scheduler has no priority-aware dispatch facility. */
#define WK_600_PRIORITY_SHIFT 29
#define WK_600_PRIORITY_MASK (7UL << WK_600_PRIORITY_SHIFT)
static ULONG NTAPI ioGetIoPriorityHint(PIRP irp)
{
    ULONG encoded = irp->Flags >> WK_600_PRIORITY_SHIFT;
    return encoded ? encoded - 1 : 2;
}

static NTSTATUS NTAPI ioSetIoPriorityHint(PIRP irp, ULONG hint)
{
    if (hint > 4) return STATUS_INVALID_PARAMETER;
    irp->Flags = (irp->Flags & ~WK_600_PRIORITY_MASK) | ((hint + 1) << WK_600_PRIORITY_SHIFT);
    return STATUS_SUCCESS;
}

static ULONGLONG NTAPI keQueryUnbiasedInterruptTime(VOID)
{
    return Wk600InterruptTime();
}

static NTSTATUS NTAPI keExpandKernelStackAndCallout(WK_600_CALLOUT callout, PVOID parameter, SIZE_T size)
{
    typedef KIRQL (NTAPI *GET_IRQL)(VOID);
    GET_IRQL irql = (GET_IRQL)Wk600LookupBase("KeGetCurrentIrql");
    KIRQL level;
    /* The Windows 8.1 checked x86 kernel checks the size first. The
     * non-Ex wrapper always requests a wait, which fails at DISPATCH_LEVEL. */
    if (size > WK_600_MAX_EXPANSION) return (NTSTATUS)0xc00000f1L;
    if (!callout || !irql) return STATUS_INVALID_PARAMETER;
    level = irql();
    /* Refuse the invalid IRQL here. The checked kernel bug-checks with 0xA. */
    if (level > DISPATCH_LEVEL) return STATUS_INVALID_PARAMETER;
    if (level == DISPATCH_LEVEL) return (NTSTATUS)0xc00000f2L;
    return Wk600ExpandStack(callout, parameter, size);
}

/* WDK 7.1 devpkey.h and devpropdef.h, with the Windows 2000 DDK's
 * DEVICE_REGISTRY_PROPERTY selectors for the legacy call. */
typedef struct {
    GUID Format;
    ULONG Id;
} WK_600_PROPERTY_KEY;

static const GUID devicePropertyFormat = { 0xa45c254e, 0xdf1c, 0x4efd,
    { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } };
static const GUID interfacePropertyFormat = { 0x026e516e, 0xb814, 0x414b,
    { 0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22 } };

typedef NTSTATUS (NTAPI *WK_600_GET_PROPERTY)(PDEVICE_OBJECT, ULONG, ULONG, PVOID, PULONG);

/* Unlike DEVPKEY_Device_ClassGuid, the legacy selector returns text. */
static NTSTATUS getClassGuid(WK_600_GET_PROPERTY get, PDEVICE_OBJECT object, ULONG size,
    PVOID data, PULONG required)
{
    typedef NTSTATUS (NTAPI *PARSE)(PUNICODE_STRING, GUID *);
    WCHAR buffer[39];
    UNICODE_STRING text;
    GUID guid;
    ULONG bytes;
    NTSTATUS status;
    PARSE parse = (PARSE)Wk600LookupBase("RtlGUIDFromString");
    if (!parse) return STATUS_NOT_SUPPORTED;
    status = get(object, 6, sizeof(buffer), buffer, &bytes);
    if (!NT_SUCCESS(status) && status != STATUS_BUFFER_TOO_SMALL) return status;
    if (!NT_SUCCESS(status) || bytes != sizeof(buffer) || buffer[38]) return STATUS_OBJECT_NAME_NOT_FOUND;
    text.Length = sizeof(buffer) - sizeof(WCHAR);
    text.MaximumLength = sizeof(buffer);
    text.Buffer = buffer;
    if (!NT_SUCCESS(parse(&text, &guid))) return STATUS_OBJECT_NAME_NOT_FOUND;
    *required = sizeof(guid);
    if (size < *required) return STATUS_BUFFER_TOO_SMALL;
    *(GUID *)data = guid;
    return STATUS_SUCCESS;
}

/* DEVPKEY_Device_UINumber (Microsoft Learn) is a signed 32-bit value.
 * The legacy selector uses all ones when the device has no UI number. */
static NTSTATUS getUiNumber(WK_600_GET_PROPERTY get, PDEVICE_OBJECT object, ULONG size,
    PVOID data, PULONG required)
{
    ULONG number, bytes;
    NTSTATUS status = get(object, 17, sizeof(number), &number, &bytes);
    if (!NT_SUCCESS(status) && status != STATUS_BUFFER_TOO_SMALL) return status;
    if (!NT_SUCCESS(status) || bytes != sizeof(number) || number == 0xffffffffUL)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *required = sizeof(number);
    if (size < *required) return STATUS_BUFFER_TOO_SMALL;
    *(PULONG)data = number;
    return STATUS_SUCCESS;
}

static BOOLEAN samePropertyFormat(const WK_600_PROPERTY_KEY *key, const GUID *format)
{
    ULONG i;
    const UCHAR *a = (const UCHAR *)key, *b = (const UCHAR *)format;
    if (!key) return FALSE;
    for (i = 0; i < sizeof(*format); ++i) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

/* The devnode has no unified store for keys outside the legacy properties. */
static NTSTATUS NTAPI ioGetDevicePropertyData(PDEVICE_OBJECT object, const WK_600_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG size, PVOID data, PULONG required, PULONG type)
{
    static const struct { UCHAR Id, Selector; USHORT Type; } map[] = {
        { 2, 0, WK_600_PROP_STRING }, { 3, 1, WK_600_PROP_STRING_LIST },
        { 4, 2, WK_600_PROP_STRING_LIST }, { 9, 5, WK_600_PROP_STRING },
        { 10, 6, WK_600_PROP_GUID }, { 11, 7, WK_600_PROP_STRING },
        { 13, 8, WK_600_PROP_STRING }, { 14, 9, WK_600_PROP_STRING },
        { 15, 10, WK_600_PROP_STRING }, { 16, 11, WK_600_PROP_STRING },
        { 18, 17, WK_600_PROP_INT32 }, { 21, 12, WK_600_PROP_GUID },
        { 22, 13, WK_600_PROP_UINT32 },
        { 23, 14, WK_600_PROP_UINT32 }, { 24, 15, WK_600_PROP_STRING }, { 30, 16, WK_600_PROP_UINT32 },
        { 36, 18, WK_600_PROP_UINT32 }
    };
    ULONG i;
    (void)lcid;
    if (!required || !type || flags || (size && !data)) return STATUS_INVALID_PARAMETER;
    *required = *type = 0;
    if (!samePropertyFormat(key, &devicePropertyFormat)) return STATUS_OBJECT_NAME_NOT_FOUND;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (map[i].Id == key->Id) {
            WK_600_GET_PROPERTY get = (WK_600_GET_PROPERTY)Wk600LookupBase("IoGetDeviceProperty");
            NTSTATUS status;
            if (!get) return STATUS_NOT_SUPPORTED;
            if (key->Id == 10) status = getClassGuid(get, object, size, data, required);
            else if (key->Id == 18) status = getUiNumber(get, object, size, data, required);
            else status = get(object, map[i].Selector, size, data, required);
            if (NT_SUCCESS(status) || status == STATUS_BUFFER_TOO_SMALL) *type = map[i].Type;
            else *required = 0;
            return status == STATUS_INVALID_DEVICE_REQUEST ? STATUS_OBJECT_NAME_NOT_FOUND : status;
        }
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* The legacy registry holds the friendly name; it has no unified store or
 * locale-specific values for the other device and interface property keys. */
static NTSTATUS friendlyName(PVOID object, BOOLEAN interface, BOOLEAN write, ULONG *type,
    ULONG size, PVOID data, PULONG required)
{
    typedef NTSTATUS (NTAPI *OPEN_DEVICE)(PDEVICE_OBJECT, ULONG, ACCESS_MASK, PHANDLE);
    typedef NTSTATUS (NTAPI *OPEN_INTERFACE)(PUNICODE_STRING, ACCESS_MASK, PHANDLE);
    typedef NTSTATUS (NTAPI *KEY_CLOSE)(HANDLE);
    typedef NTSTATUS (NTAPI *KEY_SET)(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
    typedef NTSTATUS (NTAPI *KEY_QUERY)(HANDLE, PUNICODE_STRING, ULONG, PVOID, ULONG, PULONG);
    typedef NTSTATUS (NTAPI *KEY_DELETE)(HANDLE, PUNICODE_STRING);
    static WCHAR name[] = { 'F','r','i','e','n','d','l','y','N','a','m','e',0 };
    UNICODE_STRING value;
    KEY_CLOSE close = (KEY_CLOSE)Wk600LookupBase("ZwClose");
    HANDLE handle;
    ULONG access = write ? 2 : 1; /* KEY_SET_VALUE or KEY_QUERY_VALUE */
    NTSTATUS status;
    if (!close) return STATUS_NOT_SUPPORTED;
    value.Length = sizeof(name) - sizeof(WCHAR);
    value.MaximumLength = sizeof(name);
    value.Buffer = name;
    if (interface) {
        OPEN_INTERFACE open = (OPEN_INTERFACE)Wk600LookupBase("IoOpenDeviceInterfaceRegistryKey");
        status = open ? open(object, access, &handle) : STATUS_NOT_SUPPORTED;
    } else {
        OPEN_DEVICE open = (OPEN_DEVICE)Wk600LookupBase("IoOpenDeviceRegistryKey");
        status = open ? open(object, 1, access, &handle) : STATUS_NOT_SUPPORTED; /* PLUGPLAY_REGKEY_DEVICE */
    }
    if (!NT_SUCCESS(status)) return status;
    if (write && *type == 0) {
        KEY_DELETE remove = (KEY_DELETE)Wk600LookupBase("ZwDeleteValueKey");
        status = remove ? remove(handle, &value) : STATUS_NOT_SUPPORTED;
    } else if (write) {
        KEY_SET set = (KEY_SET)Wk600LookupBase("ZwSetValueKey");
        status = set ? set(handle, &value, 0, 1, data, size) : STATUS_NOT_SUPPORTED; /* REG_SZ */
    } else {
        /* WDK 7.1 wdm.h KEY_VALUE_PARTIAL_INFORMATION, data at byte 12. */
        KEY_QUERY query = (KEY_QUERY)Wk600LookupBase("ZwQueryValueKey");
        ULONG header[3], bytes;
        status = query ? query(handle, &value, 2, header, sizeof(header), &bytes) : STATUS_NOT_SUPPORTED;
        if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) {
            if (bytes < sizeof(header)) status = STATUS_OBJECT_NAME_NOT_FOUND;
            else {
                ULONG payload = bytes - sizeof(header);
                *required = payload;
                *type = WK_600_PROP_STRING;
                if (size < payload) status = STATUS_BUFFER_TOO_SMALL;
                else {
                    PULONG result = WkSvcAllocate(bytes);
                    if (!result) status = STATUS_INSUFFICIENT_RESOURCES;
                    else {
                        status = query(handle, &value, 2, result, bytes, &bytes);
                        if (NT_SUCCESS(status)) {
                            ULONG i;
                            if (result[1] != 1) status = STATUS_OBJECT_NAME_NOT_FOUND;
                            else {
                                *required = result[2];
                                for (i = 0; i < *required; ++i) ((PUCHAR)data)[i] = ((PUCHAR)(result + 3))[i];
                            }
                        } else if ((status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) &&
                                   bytes >= sizeof(header)) {
                            *required = bytes - sizeof(header);
                            status = STATUS_BUFFER_TOO_SMALL;
                        }
                        WkSvcFree(result);
                    }
                }
            }
        } else if (NT_SUCCESS(status)) status = STATUS_OBJECT_NAME_NOT_FOUND;
    }
    close(handle);
    return status;
}

/* There is no unified interface property store for arbitrary property keys. */
static NTSTATUS NTAPI ioGetDeviceInterfacePropertyData(PUNICODE_STRING link, const WK_600_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG size, PVOID data, PULONG required, PULONG type)
{
    (void)lcid;
    if (!required || !type || flags || (size && !data)) return STATUS_INVALID_PARAMETER;
    *required = *type = 0;
    if (!samePropertyFormat(key, &interfacePropertyFormat)) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (key->Id == 2) return friendlyName(link, TRUE, FALSE, type, size, data, required);
#ifndef WK_W600_98
    if (key->Id == 3 || key->Id == 4) {
        NTSTATUS status = Wk600InterfaceProperty(link, key->Id, size, data, required);
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_TOO_SMALL)
            *type = key->Id == 3 ? WK_600_PROP_BOOLEAN : WK_600_PROP_GUID;
        return status;
    }
#else
    /* The system interface registry API exposes no enabled state or class query. */
#endif
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS setFriendlyName(PVOID object, BOOLEAN interface, ULONG lcid,
    ULONG flags, ULONG type, ULONG size, PVOID data)
{
    /* WDK 7.1 wdm.h: PLUGPLAY_PROPERTY_PERSISTENT. The legacy store
     * has no transient or locale-specific property values. */
    if (lcid || (flags & ~1UL)) return STATUS_INVALID_PARAMETER;
    if (!data) {
        if (size) return STATUS_INVALID_PARAMETER;
        type = 0;
    } else if (type != WK_600_PROP_STRING || size < sizeof(WCHAR) || size % sizeof(WCHAR) ||
               ((PWSTR)data)[size / sizeof(WCHAR) - 1] != 0) return STATUS_INVALID_PARAMETER;
    return friendlyName(object, interface, TRUE, &type, size, data, NULL);
}

/* Only the friendly name has a writable legacy property. The backend has no
 * unified property store for custom keys or locale-specific values. */
static NTSTATUS NTAPI ioSetDevicePropertyData(PDEVICE_OBJECT object, const WK_600_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG type, ULONG size, PVOID data)
{
    if (!samePropertyFormat(key, &devicePropertyFormat) || key->Id != 14) return STATUS_NOT_SUPPORTED;
    return setFriendlyName(object, FALSE, lcid, flags, type, size, data);
}

/* Interface state and class belong to the PnP manager. The backend has no
 * unified property store for other writable keys beyond the friendly name. */
static NTSTATUS NTAPI ioSetDeviceInterfacePropertyData(PUNICODE_STRING link, const WK_600_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG type, ULONG size, PVOID data)
{
    if (!samePropertyFormat(key, &interfacePropertyFormat) || key->Id != 2) return STATUS_NOT_SUPPORTED;
    return setFriendlyName(link, TRUE, lcid, flags, type, size, data);
}


#ifndef WK_HOST_TEST
#ifdef _WIN64
WK_STATIC_ASSERT(sizeof(WK_600_GROUP_AFFINITY) == 16);
#else
WK_STATIC_ASSERT(sizeof(WK_600_GROUP_AFFINITY) == 12);
#endif
WK_STATIC_ASSERT(sizeof(WK_600_PROCESSOR_NUMBER) == 4);
WK_STATIC_ASSERT(offsetof(WK_600_RELATIONSHIP, u) == 8);
#ifdef _WIN64
WK_STATIC_ASSERT(sizeof(WK_600_RELATIONSHIP) == 80);
#else
WK_STATIC_ASSERT(sizeof(WK_600_RELATIONSHIP) == 76);
#endif
#endif

/* All execution and interrupts on this backend use group 0, processor 0. */
static KAFFINITY NTAPI keQueryGroupAffinity(USHORT group) { return group == 0; }

static ULONG NTAPI keGetProcessorIndexFromNumber(const WK_600_PROCESSOR_NUMBER *number)
{
    return number && !number->Group && !number->Number ? 0 : (ULONG)-1;
}

static NTSTATUS NTAPI keGetProcessorNumberFromIndex(ULONG index, WK_600_PROCESSOR_NUMBER *number)
{
    if (index || !number) return STATUS_INVALID_PARAMETER;
    keGetCurrentProcessorNumberEx(number);
    return STATUS_SUCCESS;
}

static VOID groupAffinity(WK_600_GROUP_AFFINITY *affinity, KAFFINITY mask)
{
    affinity->Mask = mask;
    affinity->Group = 0;
    affinity->Reserved[0] = affinity->Reserved[1] = affinity->Reserved[2] = 0;
}

/* Affinity changes and restores leave the sole processor eligible. */
static VOID NTAPI keSetSystemGroupAffinityThread(const WK_600_GROUP_AFFINITY *wanted,
                                               WK_600_GROUP_AFFINITY *previous)
{
    (void)wanted;
    if (previous) groupAffinity(previous, 1);
}

static VOID NTAPI keRevertToUserGroupAffinityThread(const WK_600_GROUP_AFFINITY *previous)
{
    (void)previous;
}

static KAFFINITY NTAPI keSetSystemAffinityThreadEx(KAFFINITY affinity)
{
    (void)affinity;
    return 1;
}

static VOID NTAPI keRevertToUserAffinityThreadEx(KAFFINITY previous) { (void)previous; }

static NTSTATUS NTAPI keSetTargetProcessorDpcEx(PKDPC dpc, const WK_600_PROCESSOR_NUMBER *number)
{
    typedef VOID (NTAPI *SET_TARGET)(PKDPC, CCHAR);
    SET_TARGET setTarget = (SET_TARGET)Wk600LookupBase("KeSetTargetProcessorDpc");
    if (!dpc || keGetProcessorIndexFromNumber(number) != 0) return STATUS_INVALID_PARAMETER;
    if (setTarget) setTarget(dpc, 0);
    return STATUS_SUCCESS;
}

/* All memory and devices are local to node zero. */
static USHORT NTAPI keGetCurrentNodeNumber(VOID) { return 0; }
static USHORT NTAPI keQueryNodeMaximumProcessorCount(USHORT node) { return node == 0; }

static VOID NTAPI keQueryNodeActiveAffinity(USHORT node, WK_600_GROUP_AFFINITY *affinity, PUSHORT count)
{
    USHORT processors = keQueryNodeMaximumProcessorCount(node);
    if (affinity) groupAffinity(affinity, processors);
    if (count) *count = processors;
}

static NTSTATUS NTAPI ioGetDeviceNumaNode(PDEVICE_OBJECT device, PUSHORT node)
{
    if (!device || !node) return STATUS_INVALID_PARAMETER;
    *node = keGetCurrentNodeNumber();
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ioGetAffinityInterrupt(PKINTERRUPT interrupt, WK_600_GROUP_AFFINITY *affinity)
{
    if (!interrupt || !affinity) return STATUS_INVALID_PARAMETER;
    groupAffinity(affinity, 1);
    return STATUS_SUCCESS;
}

/* PROCESSOR_CACHE_TYPE's values under private names: the WDK 7.1 and 8.1
 * headers declare CacheUnified and its siblings for every target, the 2000
 * DDK's not at all, so the system's names would build with one kit only. */
enum { WK_600_CACHE_UNIFIED, WK_600_CACHE_INSTRUCTION, WK_600_CACHE_DATA, WK_600_CACHE_TRACE };
#define WK_600_MAX_CACHES 24u
#ifdef _WIN64
#define WK_600_CACHE_RECORD_SIZE 56u
#else
#define WK_600_CACHE_RECORD_SIZE 52u
#endif

typedef struct {
    ULONG Bytes, Type;
    USHORT Line;
    UCHAR Level, Ways;
} WK_600_CACHE;

/* Intel SDM, volume 2A, CPUID and the EFLAGS.ID availability check. */
static BOOLEAN cacheCpuId(ULONG leaf, ULONG subleaf, ULONG registers[4])
{
#ifdef WK_HOST_TEST
    return Wk600TestCpuId(leaf, subleaf, registers);
#elif defined(_WIN64)
    __cpuidex((int *)registers, (int)leaf, (int)subleaf);
    return TRUE;
#else
    ULONG available;
    __asm {
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 0200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        and eax, 0200000h
        mov available, eax
    }
    if (!available) return FALSE;
    __asm {
        mov eax, leaf
        mov ecx, subleaf
        _emit 0x0f
        _emit 0xa2
        mov esi, registers
        mov [esi], eax
        mov [esi + 4], ebx
        mov [esi + 8], ecx
        mov [esi + 12], edx
    }
    return TRUE;
#endif
}

static VOID addCache(WK_600_CACHE *caches, PULONG count, ULONG level, ULONG type,
                     ULONG ways, ULONG line, ULONGLONG bytes)
{
    WK_600_CACHE *cache;
    if (!bytes || bytes > 0xffffffffUL || !ways || *count >= WK_600_MAX_CACHES) return;
    cache = &caches[(*count)++];
    cache->Level = (UCHAR)level;
    cache->Type = type;
    cache->Ways = (UCHAR)(ways > 254 ? 255 : ways);
    cache->Line = (USHORT)line;
    cache->Bytes = (ULONG)bytes;
}

/* Cache descriptors from Intel SDM volume 2A, CPUID leaf 2. Sizes are
 * in KiB, or Ki micro-ops for the three NetBurst trace descriptors. */
static VOID legacyCache(WK_600_CACHE *caches, PULONG count, UCHAR id, ULONG signature)
{
    static const struct {
        UCHAR Id, Level, Type, Ways, Line;
        USHORT Size;
    } desc[] = {
        { 0x06, 1, WK_600_CACHE_INSTRUCTION, 4, 32, 8 },
        { 0x08, 1, WK_600_CACHE_INSTRUCTION, 4, 32, 16 },
        { 0x09, 1, WK_600_CACHE_INSTRUCTION, 4, 64, 32 },
        { 0x0a, 1, WK_600_CACHE_DATA, 2, 32, 8 },
        { 0x0c, 1, WK_600_CACHE_DATA, 4, 32, 16 },
        { 0x0d, 1, WK_600_CACHE_DATA, 4, 64, 16 },
        { 0x0e, 1, WK_600_CACHE_DATA, 6, 64, 24 },
        { 0x1d, 2, WK_600_CACHE_UNIFIED, 2, 64, 128 },
        { 0x21, 2, WK_600_CACHE_UNIFIED, 8, 64, 256 },
        { 0x22, 3, WK_600_CACHE_UNIFIED, 4, 64, 512 },
        { 0x23, 3, WK_600_CACHE_UNIFIED, 8, 64, 1024 },
        { 0x24, 2, WK_600_CACHE_UNIFIED, 16, 64, 1024 },
        { 0x25, 3, WK_600_CACHE_UNIFIED, 8, 64, 2048 },
        { 0x29, 3, WK_600_CACHE_UNIFIED, 8, 64, 4096 },
        { 0x2c, 1, WK_600_CACHE_DATA, 8, 64, 32 },
        { 0x30, 1, WK_600_CACHE_INSTRUCTION, 8, 64, 32 },
        { 0x41, 2, WK_600_CACHE_UNIFIED, 4, 32, 128 },
        { 0x42, 2, WK_600_CACHE_UNIFIED, 4, 32, 256 },
        { 0x43, 2, WK_600_CACHE_UNIFIED, 4, 32, 512 },
        { 0x44, 2, WK_600_CACHE_UNIFIED, 4, 32, 1024 },
        { 0x45, 2, WK_600_CACHE_UNIFIED, 4, 32, 2048 },
        { 0x46, 3, WK_600_CACHE_UNIFIED, 4, 64, 4096 },
        { 0x47, 3, WK_600_CACHE_UNIFIED, 8, 64, 8192 },
        { 0x48, 2, WK_600_CACHE_UNIFIED, 12, 64, 3072 },
        { 0x49, 2, WK_600_CACHE_UNIFIED, 16, 64, 4096 },
        { 0x4a, 3, WK_600_CACHE_UNIFIED, 12, 64, 6144 },
        { 0x4b, 3, WK_600_CACHE_UNIFIED, 16, 64, 8192 },
        { 0x4c, 3, WK_600_CACHE_UNIFIED, 12, 64, 12288 },
        { 0x4d, 3, WK_600_CACHE_UNIFIED, 16, 64, 16384 },
        { 0x4e, 2, WK_600_CACHE_UNIFIED, 24, 64, 6144 },
        { 0x60, 1, WK_600_CACHE_DATA, 8, 64, 16 },
        { 0x66, 1, WK_600_CACHE_DATA, 4, 64, 8 },
        { 0x67, 1, WK_600_CACHE_DATA, 4, 64, 16 },
        { 0x68, 1, WK_600_CACHE_DATA, 4, 64, 32 },
        { 0x70, 1, WK_600_CACHE_TRACE, 8, 0, 12 },
        { 0x71, 1, WK_600_CACHE_TRACE, 8, 0, 16 },
        { 0x72, 1, WK_600_CACHE_TRACE, 8, 0, 32 },
        { 0x78, 2, WK_600_CACHE_UNIFIED, 4, 64, 1024 },
        { 0x79, 2, WK_600_CACHE_UNIFIED, 8, 64, 128 },
        { 0x7a, 2, WK_600_CACHE_UNIFIED, 8, 64, 256 },
        { 0x7b, 2, WK_600_CACHE_UNIFIED, 8, 64, 512 },
        { 0x7c, 2, WK_600_CACHE_UNIFIED, 8, 64, 1024 },
        { 0x7d, 2, WK_600_CACHE_UNIFIED, 8, 64, 2048 },
        { 0x7f, 2, WK_600_CACHE_UNIFIED, 2, 64, 512 },
        { 0x80, 2, WK_600_CACHE_UNIFIED, 8, 64, 512 },
        { 0x82, 2, WK_600_CACHE_UNIFIED, 8, 32, 256 },
        { 0x83, 2, WK_600_CACHE_UNIFIED, 8, 32, 512 },
        { 0x84, 2, WK_600_CACHE_UNIFIED, 8, 32, 1024 },
        { 0x85, 2, WK_600_CACHE_UNIFIED, 8, 32, 2048 },
        { 0x86, 2, WK_600_CACHE_UNIFIED, 4, 64, 512 },
        { 0x87, 2, WK_600_CACHE_UNIFIED, 8, 64, 1024 },
        { 0xd0, 3, WK_600_CACHE_UNIFIED, 4, 64, 512 },
        { 0xd1, 3, WK_600_CACHE_UNIFIED, 4, 64, 1024 },
        { 0xd2, 3, WK_600_CACHE_UNIFIED, 4, 64, 2048 },
        { 0xd6, 3, WK_600_CACHE_UNIFIED, 8, 64, 1024 },
        { 0xd7, 3, WK_600_CACHE_UNIFIED, 8, 64, 2048 },
        { 0xd8, 3, WK_600_CACHE_UNIFIED, 8, 64, 4096 },
        { 0xdc, 3, WK_600_CACHE_UNIFIED, 12, 64, 1536 },
        { 0xdd, 3, WK_600_CACHE_UNIFIED, 12, 64, 3072 },
        { 0xde, 3, WK_600_CACHE_UNIFIED, 12, 64, 6144 },
        { 0xe2, 3, WK_600_CACHE_UNIFIED, 16, 64, 2048 },
        { 0xe3, 3, WK_600_CACHE_UNIFIED, 16, 64, 4096 },
        { 0xe4, 3, WK_600_CACHE_UNIFIED, 16, 64, 8192 },
        { 0xea, 3, WK_600_CACHE_UNIFIED, 24, 64, 12288 },
        { 0xeb, 3, WK_600_CACHE_UNIFIED, 24, 64, 18432 },
        { 0xec, 3, WK_600_CACHE_UNIFIED, 24, 64, 24576 },
    };
    ULONG i, level;
    for (i = 0; i < sizeof(desc) / sizeof(desc[0]); ++i) {
        if (desc[i].Id != id) continue;
        level = id == 0x49 && (signature & 0x0fff0ff0UL) == 0x00000f60UL ? 3 : desc[i].Level;
        addCache(caches, count, level, desc[i].Type, desc[i].Ways, desc[i].Line,
                 (ULONG)desc[i].Size * 1024);
        return;
    }
}

static ULONG cacheCount(WK_600_CACHE *caches)
{
    static const UCHAR amdWays[16] = { 0, 1, 2, 0, 4, 0, 8, 0, 16, 0, 32, 48, 64, 96, 128, 255 };
    static const ULONG types[] = { WK_600_CACHE_DATA, WK_600_CACHE_INSTRUCTION, WK_600_CACHE_UNIFIED };
    ULONG r[4], count = 0, maximum, extended, signature, leaf, i, way, line, value, times;
    UCHAR seen[32] = { 0 };
    BOOLEAN amd;
    if (!cacheCpuId(0, 0, r)) return 0;
    maximum = r[0];
    amd = r[1] == 0x68747541UL && r[3] == 0x69746e65UL && r[2] == 0x444d4163UL;
    cacheCpuId(0x80000000UL, 0, r);
    extended = r[0];
    leaf = amd && extended >= 0x8000001dUL ? 0x8000001dUL : maximum >= 4 ? 4 : 0;
    if (leaf) {
        for (i = 0; i < WK_600_MAX_CACHES; ++i) {
            cacheCpuId(leaf, i, r);
            value = r[0] & 31;
            if (!value) break;
            if (value > 3) continue;
            way = (r[1] >> 22) + 1;
            line = (r[1] & 4095) + 1;
            addCache(caches, &count, (r[0] >> 5) & 7, types[value - 1],
                     r[0] & 0x200 ? 255 : way, line,
                     (ULONGLONG)way * line * (((r[1] >> 12) & 1023) + 1) * ((ULONGLONG)r[2] + 1));
        }
        if (count) return count;
    }
    /* AMD CPUID specification 25481, Fn8000_0005 and Fn8000_0006. */
    if (amd && extended >= 0x80000005UL) {
        cacheCpuId(0x80000005UL, 0, r);
        for (i = 0; i < 2; ++i) {
            value = r[i + 2];
            addCache(caches, &count, 1, types[i], (value >> 16) & 255, value & 255,
                     (value >> 24) * 1024);
        }
        if (extended >= 0x80000006UL) {
            cacheCpuId(0x80000006UL, 0, r);
            addCache(caches, &count, 2, WK_600_CACHE_UNIFIED, amdWays[(r[2] >> 12) & 15], r[2] & 255,
                     (r[2] >> 16) * 1024);
            addCache(caches, &count, 3, WK_600_CACHE_UNIFIED, amdWays[(r[3] >> 12) & 15], r[3] & 255,
                     (ULONGLONG)(r[3] >> 18) * 512 * 1024);
        }
        return count;
    }
    if (maximum < 2) return 0;
    cacheCpuId(1, 0, r);
    signature = r[0];
    cacheCpuId(2, 0, r);
    times = r[0] & 255;
    while (times) {
        for (i = 0; i < 4; ++i) {
            ULONG shift;
            if (r[i] & 0x80000000UL) continue;
            for (shift = i ? 0 : 8; shift < 32; shift += 8) {
                ULONG id = (r[i] >> shift) & 255;
                UCHAR bit = (UCHAR)(1u << (id & 7));
                if (id == 255) return 0;  /* leaf 4 supersedes these descriptors */
                if (!(seen[id / 8] & bit)) legacyCache(caches, &count, (UCHAR)id, signature);
                seen[id / 8] |= bit;
            }
        }
        if (--times) cacheCpuId(2, 0, r);
    }
    return count;
}

/* Expose the schedulable core, node, package, group and hardware caches. */
static NTSTATUS NTAPI keQueryLogicalProcessorRelationship(const WK_600_PROCESSOR_NUMBER *number,
                                                         ULONG kind, PVOID information, PULONG length)
{
    enum { Core, Node, Cache, Package, Group, All = 0xffff };
#ifdef _WIN64
    static const ULONG sizes[] = { 48, 48, 0, 48, 80 };   /* 64-bit affinity masks (WDK 7.1 wdm.h) */
#else
    static const ULONG sizes[] = { 44, 44, 0, 44, 76 };
#endif
    WK_600_CACHE caches[WK_600_MAX_CACHES];
    ULONG first, last, i, total = 0, cachesFound = 0;
    PUCHAR out = (PUCHAR)information;
    if (!length || (number && keGetProcessorIndexFromNumber(number) != 0))
        return STATUS_INVALID_PARAMETER;
    if (kind > Group && kind != All) return STATUS_INVALID_PARAMETER;
    if (kind == Cache || kind == All) cachesFound = cacheCount(caches);
    total = cachesFound * WK_600_CACHE_RECORD_SIZE;
    if (kind == Cache && !total) {
        *length = 0;
        return STATUS_SUCCESS;
    }
    first = kind == All ? Core : kind;
    last = kind == All ? Group : kind;
    for (i = first; i <= last; ++i) total += sizes[i];
    if (!out || *length < total) {
        *length = total;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    *length = total;
    for (i = first; i <= last; ++i) {
        WK_600_RELATIONSHIP *entry;
        ULONG j;
        if (i == Cache) {
            for (j = 0; j < cachesFound; ++j) {
                ULONG k;
                for (k = 0; k < WK_600_CACHE_RECORD_SIZE; ++k) out[k] = 0;
                entry = (WK_600_RELATIONSHIP *)out;
                entry->Relationship = Cache;
                entry->Size = WK_600_CACHE_RECORD_SIZE;
                entry->u.Cache.Level = caches[j].Level;
                entry->u.Cache.Associativity = caches[j].Ways;
                entry->u.Cache.LineSize = caches[j].Line;
                entry->u.Cache.CacheSize = caches[j].Bytes;
                entry->u.Cache.Type = caches[j].Type;
                groupAffinity(&entry->u.Cache.GroupMask, 1);
                out += WK_600_CACHE_RECORD_SIZE;
            }
            continue;
        }
        for (j = 0; j < sizes[i]; ++j) out[j] = 0;
        entry = (WK_600_RELATIONSHIP *)out;
        entry->Relationship = i;
        entry->Size = sizes[i];
        if (i == Group) {
            entry->u.Group.MaximumGroupCount = entry->u.Group.ActiveGroupCount = 1;
            entry->u.Group.MaximumProcessorCount = entry->u.Group.ActiveProcessorCount = 1;
            entry->u.Group.ActiveProcessorMask = 1;
        } else if (i == Node) {
            groupAffinity(&entry->u.Node.GroupMask, 1);
        } else {
            entry->u.Processor.GroupCount = 1;
            groupAffinity(&entry->u.Processor.GroupMask, 1);
        }
        out += sizes[i];
    }
    return STATUS_SUCCESS;
}

/* Local allocation uses the existing cache and address constraints. */
static PVOID NTAPI mmAllocateContiguousMemorySpecifyCacheNode(SIZE_T bytes, PHYSICAL_ADDRESS low,
    PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache, ULONG node)
{
    typedef PVOID (NTAPI *ALLOCATE)(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                                  PHYSICAL_ADDRESS, MEMORY_CACHING_TYPE);
    ALLOCATE allocate = (ALLOCATE)Wk600LookupBase("MmAllocateContiguousMemorySpecifyCache");
    (void)node;
    return allocate ? allocate(bytes, low, high, boundary, cache) : NULL;
}

/* The backend timer queue has no tolerance window for coalescing deadlines. */
static BOOLEAN NTAPI keSetCoalescableTimer(PKTIMER timer, LARGE_INTEGER due, ULONG period, ULONG delay, PKDPC dpc)
{
    typedef BOOLEAN (NTAPI *SET_TIMER)(PKTIMER, LARGE_INTEGER, LONG, PKDPC);
    SET_TIMER setTimer = (SET_TIMER)Wk600LookupBase("KeSetTimerEx");
    (void)delay;
    if (!setTimer || period > 0x7fffffffUL) return FALSE;
    return setTimer(timer, due, (LONG)period, dpc);
}

/* The scheduler has one ordinary DPC queue and no threaded DPCs. */
static VOID NTAPI keInitializeThreadedDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    typedef VOID (NTAPI *INITIALIZE)(PKDPC, PKDEFERRED_ROUTINE, PVOID);
    INITIALIZE initialize = (INITIALIZE)Wk600LookupBase("KeInitializeDpc");
    if (initialize) initialize(dpc, routine, context);
}

/* With flags zero the legacy setter implements the same tagged-pointer
 * handoff where available. NTKERN has neither an owner-pointer setter nor
 * release by owner, so the 98-family fallback leaves the hold with the
 * acquiring thread even with flags zero. There is no thread-owner flag
 * support on NTKERN. */
static VOID NTAPI exSetResourceOwnerPointerEx(PERESOURCE resource, PVOID owner, ULONG flags)
{
    typedef VOID (NTAPI *SET_OWNER)(PERESOURCE, PVOID);
    SET_OWNER setOwner = (SET_OWNER)Wk600LookupBase("ExSetResourceOwnerPointer");
#ifdef WK_W600_98
    if (flags & 1) return;
#else
    /* WINWDM transfers the hold by tagged key. Its resource scheduler
     * has no priority boost tied to a thread-owner flag. */
    (void)flags;
#endif
    if (setOwner) setOwner(resource, owner);
}

static PVOID acquireResourceInRegion(PERESOURCE resource, const char *name)
{
    typedef VOID (NTAPI *REGION)(VOID);
    typedef BOOLEAN (NTAPI *ACQUIRE)(PERESOURCE, BOOLEAN);
    REGION enter = (REGION)Wk600LookupBase("KeEnterCriticalRegion");
    REGION leave = (REGION)Wk600LookupBase("KeLeaveCriticalRegion");
    ACQUIRE acquire = (ACQUIRE)Wk600LookupBase(name);
    if (enter && leave && acquire) {
        enter();
        if (!acquire(resource, TRUE)) leave();
    }
    return NULL; /* The backend has no kernel APC delivery to defer. */
}

static PVOID NTAPI exEnterCriticalRegionAndAcquireResourceExclusive(PERESOURCE resource)
{
    return acquireResourceInRegion(resource, "ExAcquireResourceExclusiveLite");
}

static PVOID NTAPI exEnterCriticalRegionAndAcquireResourceShared(PERESOURCE resource)
{
    return acquireResourceInRegion(resource, "ExAcquireResourceSharedLite");
}

static PVOID NTAPI exEnterCriticalRegionAndAcquireSharedWaitForExclusive(PERESOURCE resource)
{
    return acquireResourceInRegion(resource, "ExAcquireSharedWaitForExclusive");
}

#if defined(WK_VMM) || defined(WK_W600_98) || defined(WK_HOST_TEST)
/* WDK 7.1 wdm.h uses FASTCALL for both x86 release routines.
 * The shared ownership query counts exclusive holds as well. NTKERN's
 * query may return only a USHORT, so only its low word is tested. */
static VOID FASTCALL exReleaseResourceAndLeaveCriticalRegion(PERESOURCE resource)
{
    typedef VOID (NTAPI *REGION)(VOID);
    typedef VOID (FASTCALL *RELEASE)(PERESOURCE);
    typedef ULONG (NTAPI *HELD)(PERESOURCE);
    typedef ULONG (__cdecl *PRINT)(const char *, ...);
    REGION leave = (REGION)Wk600LookupBase("KeLeaveCriticalRegion");
    RELEASE release = (RELEASE)Wk600LookupBase("ExReleaseResourceLite");
    HELD held = (HELD)Wk600LookupBase("ExIsResourceAcquiredSharedLite");

    if (resource && leave && release && held && (USHORT)held(resource)) {
        release(resource);
        leave();
    } else if (resource && leave && release && held) {
        PRINT print = (PRINT)Wk600LookupBase("DbgPrint");
        if (print) print("WINWDM: executive resource released by a caller that holds nothing\r\n");
    }
}
#endif

/* Windows 98 DDK VMM.INC exposes no native ring-0 stack bounds. Only
 * report ranges in the known part of the current page on that family. */
static ULONG NTAPI ioWithinStackLimits(ULONG_PTR start, SIZE_T size)
{
#ifdef WK_W600_98
    ULONG_PTR low, high;
    ULONG_PTR here = (ULONG_PTR)&low;
    if (!WkW600StackLimits(here, &low, &high)) {
        low = here;
        high = (here & ~(ULONG_PTR)4095) + 4096;
    }
#else
    typedef VOID (NTAPI *LIMITS)(ULONG_PTR *, ULONG_PTR *);
    LIMITS limits = (LIMITS)Wk600LookupBase("IoGetStackLimits");
    ULONG_PTR low = 0, high = 0;
    if (limits) limits(&low, &high);
#endif
    return high > low && start >= low && start < high && size <= high - start;
}

static WCHAR unicodeCase(WCHAR ch, const WK_W120_CASE_RANGE *ranges, unsigned count)
{
    unsigned low = 0, high = count;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        const WK_W120_CASE_RANGE *range = &ranges[middle];
        if (ch < range->First)
            high = middle;
        else if (ch > range->Last)
            low = middle + 1;
        else
            return ((ch - range->First) & range->StrideMask) ? ch : (WCHAR)(ch + range->Delta);
    }
    return ch;
}

static WCHAR NTAPI rtlDowncaseUnicodeChar(WCHAR ch)
{
    return unicodeCase(ch, WkW120Lowercase, sizeof(WkW120Lowercase) / sizeof(WkW120Lowercase[0]));
}

static LONG NTAPI rtlCompareUnicodeStrings(const WCHAR *a, SIZE_T na, const WCHAR *b, SIZE_T nb, BOOLEAN ignoreCase)
{
    const unsigned upperCount = sizeof(WkW120Uppercase) / sizeof(WkW120Uppercase[0]);
    SIZE_T i, count = na < nb ? na : nb;
    for (i = 0; i < count; ++i) {
        WCHAR x = a[i], y = b[i];
        if (ignoreCase && x != y) {
            x = unicodeCase(x, WkW120Uppercase, upperCount);
            y = unicodeCase(y, WkW120Uppercase, upperCount);
        }
        if (x != y) return (LONG)x - y;
    }
    return (LONG)(na - nb);
}

/* Reset the legacy idle countdown where available. There is no busy
 * period to end in the legacy idle policy. */
static VOID NTAPI poSetDeviceBusyEx(PULONG idle)
{
    typedef VOID (NTAPI *BUSY)(PULONG);
    BUSY busy = (BUSY)Wk600LookupBase("PoSetDeviceBusy");
    if (busy) busy(idle);
    else if (idle) *idle = 0;
}

static VOID NTAPI poEndDeviceBusy(PULONG idle) { (void)idle; }

static BOOLEAN NTAPI kdRefreshDebuggerNotPresent(VOID)
{
    /* The backend has no debugger attachment notification for its flag. */
    const BOOLEAN *absent = Wk600LookupBase("KdDebuggerNotPresent");
    return absent ? *absent : TRUE;
}


/* Decode one scalar at a time. Malformed input consumes the valid prefix
 * of its sequence and becomes U+FFFD. A short buffer gets whole scalars. */
static ULONG decodeUtf8(const UCHAR **source, ULONG *left, NTSTATUS *status)
{
    ULONG lead = *(*source)++, scalar, more, i;
    --*left;
    if (lead < 0x80) return lead;
    if (lead >= 0xc2 && lead <= 0xdf) { scalar = lead & 31; more = 1; }
    else if (lead >= 0xe0 && lead <= 0xef) { scalar = lead & 15; more = 2; }
    else if (lead >= 0xf0 && lead <= 0xf4) { scalar = lead & 7; more = 3; }
    else goto invalid;
    for (i = 0; i < more; ++i) {
        ULONG next;
        if (!*left) goto invalid;
        next = **source;
        if (next < 0x80 || next > 0xbf) goto invalid;
        if (!i && ((lead == 0xe0 && next < 0xa0) || (lead == 0xed && next > 0x9f) ||
                   (lead == 0xf0 && next < 0x90) || (lead == 0xf4 && next > 0x8f)))
            goto invalid;
        scalar = (scalar << 6) | (next & 63);
        ++*source;
        --*left;
    }
    return scalar;

invalid:
    *status = (NTSTATUS)0x107; /* STATUS_SOME_NOT_MAPPED */
    return 0xfffd;
}

static PVOID copyConversionSource(const VOID *source, ULONG bytes)
{
    PUCHAR copy = WkSvcAllocate(bytes);
    ULONG i;
    if (copy)
        for (i = 0; i < bytes; ++i) copy[i] = ((const UCHAR *)source)[i];
    return copy;
}

/* UTF-8 conversion is independent of the host's ANSI and OEM code pages. */
static NTSTATUS NTAPI rtlUtf8ToUnicodeN(WCHAR *target, ULONG capacity, PULONG actual,
                                      const UCHAR *source, ULONG left)
{
    NTSTATUS status = STATUS_SUCCESS;
    ULONG written = 0;
    PVOID copy = NULL;
    if (!target && !actual) return STATUS_INVALID_PARAMETER;
    if (actual) *actual = 0;
    if (!source) return (NTSTATUS)0xc00000f2UL; /* STATUS_INVALID_PARAMETER_4 */
    if ((const VOID *)target == source && left) {
        copy = copyConversionSource(source, left);
        if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
        source = copy;
    }
    if (!target) capacity = (ULONG)-1;
    while (left) {
        ULONG scalar = decodeUtf8(&source, &left, &status);
        ULONG bytes = scalar > 0xffff ? 4 : 2;
        if (bytes > capacity - written) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        if (target) {
            if (bytes == 4) {
                scalar -= 0x10000;
                *target++ = (WCHAR)(0xd800 | (scalar >> 10));
                scalar = 0xdc00 | (scalar & 1023);
            }
            *target++ = (WCHAR)scalar;
        }
        written += bytes;
    }
    if (copy) WkSvcFree(copy);
    if (actual) *actual = written;
    return status;
}

/* UTF-16 uses well-formed surrogate pairs and replaces isolated halves. */
static NTSTATUS NTAPI rtlUnicodeToUtf8N(UCHAR *target, ULONG capacity, PULONG actual,
                                      const WCHAR *source, ULONG left)
{
    static const UCHAR lead[] = { 0, 0, 0xc0, 0xe0, 0xf0 };
    NTSTATUS status = STATUS_SUCCESS;
    ULONG written = 0;
    PVOID copy = NULL;
    if (!target && !actual) return STATUS_INVALID_PARAMETER;
    if (actual) *actual = 0;
    if (!source) return (NTSTATUS)0xc00000f2UL;
    if (left & 1) return (NTSTATUS)0xc00000f3UL; /* STATUS_INVALID_PARAMETER_5 */
    if ((const VOID *)target == source && left) {
        copy = copyConversionSource(source, left);
        if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
        source = copy;
    }
    if (!target) capacity = (ULONG)-1;
    left /= 2;
    while (left) {
        ULONG scalar = *source++;
        ULONG bytes, i;
        --left;
        if (scalar >= 0xd800 && scalar <= 0xdfff) {
            if (scalar < 0xdc00 && left && *source >= 0xdc00 && *source <= 0xdfff) {
                scalar = 0x10000 + ((scalar - 0xd800) << 10) + (*source++ - 0xdc00);
                --left;
            } else {
                status = (NTSTATUS)0x107;
                scalar = 0xfffd;
            }
        }
        bytes = scalar < 0x80 ? 1 : scalar < 0x800 ? 2 : scalar < 0x10000 ? 3 : 4;
        if (bytes > capacity - written) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        if (target) {
            for (i = bytes; i > 1; --i) {
                target[i - 1] = (UCHAR)(0x80 | (scalar & 63));
                scalar >>= 6;
            }
            target[0] = (UCHAR)(lead[bytes] | scalar);
            target += bytes;
        }
        written += bytes;
    }
    if (copy) WkSvcFree(copy);
    if (actual) *actual = written;
    return status;
}

static ULONG NTAPI mmIsIoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes)
{
#ifndef WK_W600_98
    return Wk600IoSpaceActive(start, bytes);
#else
    /* The supplement cannot inspect mappings held by the system's memory manager. */
    (void)start; (void)bytes;
    return FALSE;
#endif
}

/* Windows 7's kernel carries this run-time routine and XP's does not; the
 * form is the subset of wdmscanf.h (record 0086, amendment 6). A variadic
 * routine is cdecl whatever the image's default convention. */
static int WK_CDECL sscanfS(const char *input, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = wkScanS(input, format, args);
    va_end(args);
    return result;
}

/* The secure run-time routines and the performance counter library of
 * Windows 7's kernel (record 0086, amendment 8), over the backend's
 * nonpaged allocation and service lock. */
#define WK_PCW_ALLOC(bytes) WkSvcAllocate(bytes)
#define WK_PCW_FREE(block) WkSvcFree(block)
#define WK_PCW_LOCK_T KIRQL
#define WK_PCW_LOCK() WkSvcLock()
#define WK_PCW_UNLOCK(token) WkSvcUnlock(token)
#include "wdm7rt.h"
static PVOID NTAPI exAllocateCacheAwareRundownProtection(POOL_TYPE type, ULONG tag)
{
    return wk600AllocateRundown((WK600_TAGGED_POOL)Wk600LookupBase("ExAllocatePoolWithTag"), type, tag);
}

static VOID NTAPI exFreeCacheAwareRundownProtection(PVOID rundown)
{
    WkSvcFree(rundown);
}

static PMDL NTAPI mmAllocatePagesForMdlEx(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS skip, SIZE_T bytes, MEMORY_CACHING_TYPE cache, ULONG flags)
{
    typedef PMDL (NTAPI *ALLOCATE)(PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, SIZE_T);
    typedef VOID (NTAPI *FREE_PAGES)(PMDL);
#ifdef WK_W600_98
    BOOLEAN WkW120ZeroOwnedMdl(PMDL mdl);
#else
    typedef PVOID (NTAPI *MAP)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE, PVOID, ULONG, ULONG);
    typedef VOID (NTAPI *UNMAP)(PVOID, PMDL);
#endif
    ALLOCATE allocate;
    FREE_PAGES release;
    PMDL mdl;
#ifndef WK_W600_98
    MAP map;
    UNMAP unmap;
    PVOID view;
    SIZE_T i;
#endif
    if (!wk600MdlRequest(bytes, cache, flags)) return NULL;
    allocate = (ALLOCATE)Wk600LookupBase("MmAllocatePagesForMdl");
    release = (FREE_PAGES)Wk600LookupBase("MmFreePagesFromMdl");
    if (!allocate || !release) return NULL;
    mdl = allocate(low, high, skip, bytes);
    if (!mdl) return NULL;
    if (!wk600MdlShort(mdl, bytes, flags)) {
        if (flags & WK600_MDL_DONT_ZERO) return mdl;
#ifdef WK_W600_98
        if (WkW120ZeroOwnedMdl(mdl)) return mdl;
#else
        map = (MAP)Wk600LookupBase("MmMapLockedPagesSpecifyCache");
        unmap = (UNMAP)Wk600LookupBase("MmUnmapLockedPages");
        /* KernelMode (0), NormalPagePriority (16), never bug check. */
        view = map && unmap ? map(mdl, 0, MmCached, NULL, FALSE, 16) : NULL;
        if (view) {
            volatile UCHAR *data = view;
            for (i = 0; i < mdl->ByteCount; ++i) data[i] = 0;
            unmap(view, mdl);
            return mdl;
        }
#endif
    }
    release(mdl);
    WkSvcFree(mdl);
    return NULL;
}

static ULONG NTAPI rtlRandomEx600(PULONG seed)
{
    ULONG value = *seed & 0x7fffffffUL;
    do {
        value = (value * 214013UL + 2531011UL) & 0x7fffffffUL;
    } while (value == 0x7fffffffUL);
    *seed = value;
    return value;
}

/* The data import binds to this cell, not to the sentinel it contains.
 * 9x uses an uncommitted system reservation; NT uses its probe gap or, on
 * the 48-bit amd64 targets, a noncanonical address (AMD APM volume 2). */
#if defined(WK_VMM) || defined(WK_W600_98)
PVOID Wk600BadPointer = NULL;
#elif defined(_WIN64)
PVOID Wk600BadPointer = (PVOID)((ULONG_PTR)1 << 47);
#else
PVOID Wk600BadPointer = (PVOID)0x7fff0000UL;
#endif

#include "wdm600more.h"

#if defined(WK_VMM) || defined(WK_HOST_TEST)
#include "wdmbugreason.h"

const WK_RTL_EXPORT Wk95ReasonExports[] = {
    { "KeRegisterBugCheckReasonCallback", (PVOID)wkRegisterBugCheckReason },
    { "KeDeregisterBugCheckReasonCallback", (PVOID)wkDeregisterBugCheckReason },
    { NULL, NULL }
};
#endif

const WK_RTL_EXPORT Wk600Exports[] = {
    { "MmIsIoSpaceActive", (PVOID)mmIsIoSpaceActive },
    { "KeQueryGroupAffinity", (PVOID)keQueryGroupAffinity },
    { "KeGetProcessorIndexFromNumber", (PVOID)keGetProcessorIndexFromNumber },
    { "KeGetProcessorNumberFromIndex", (PVOID)keGetProcessorNumberFromIndex },
    { "KeQueryMaximumGroupCount", (PVOID)keQueryActiveGroupCount },
    { "KeSetSystemGroupAffinityThread", (PVOID)keSetSystemGroupAffinityThread },
    { "KeRevertToUserGroupAffinityThread", (PVOID)keRevertToUserGroupAffinityThread },
    { "KeSetSystemAffinityThreadEx", (PVOID)keSetSystemAffinityThreadEx },
    { "KeRevertToUserAffinityThreadEx", (PVOID)keRevertToUserAffinityThreadEx },
    { "KeSetTargetProcessorDpcEx", (PVOID)keSetTargetProcessorDpcEx },
    { "KeGetCurrentNodeNumber", (PVOID)keGetCurrentNodeNumber },
    { "KeQueryHighestNodeNumber", (PVOID)keGetCurrentNodeNumber },
    { "KeQueryNodeActiveAffinity", (PVOID)keQueryNodeActiveAffinity },
    { "KeQueryNodeMaximumProcessorCount", (PVOID)keQueryNodeMaximumProcessorCount },
    { "KeQueryLogicalProcessorRelationship", (PVOID)keQueryLogicalProcessorRelationship },
    { "IoGetDeviceNumaNode", (PVOID)ioGetDeviceNumaNode },
    { "IoGetAffinityInterrupt", (PVOID)ioGetAffinityInterrupt },
    { "MmAllocateContiguousMemorySpecifyCacheNode", (PVOID)mmAllocateContiguousMemorySpecifyCacheNode },
    { "KeSetCoalescableTimer", (PVOID)keSetCoalescableTimer },
    { "KeInitializeThreadedDpc", (PVOID)keInitializeThreadedDpc },
    { "ExInitializeLookasideListEx", (PVOID)exInitializeLookasideListEx },
    { "ExDeleteLookasideListEx", (PVOID)exDeleteLookasideListEx },
    { "ExFlushLookasideListEx", (PVOID)exFlushLookasideListEx },
    { "ExSetResourceOwnerPointerEx", (PVOID)exSetResourceOwnerPointerEx },
    { "ExEnterCriticalRegionAndAcquireResourceExclusive", (PVOID)exEnterCriticalRegionAndAcquireResourceExclusive },
    { "ExEnterCriticalRegionAndAcquireResourceShared", (PVOID)exEnterCriticalRegionAndAcquireResourceShared },
    { "ExEnterCriticalRegionAndAcquireSharedWaitForExclusive", (PVOID)exEnterCriticalRegionAndAcquireSharedWaitForExclusive },
    { "IoWithinStackLimits", (PVOID)ioWithinStackLimits },
    { "KeFlushQueuedDpcs", (PVOID)Wk600FlushQueuedDpcs },
    { "RtlUTF8ToUnicodeN", (PVOID)rtlUtf8ToUnicodeN },
    { "RtlUnicodeToUTF8N", (PVOID)rtlUnicodeToUtf8N },
    { "RtlCompareUnicodeStrings", (PVOID)rtlCompareUnicodeStrings },
    { "RtlDowncaseUnicodeChar", (PVOID)rtlDowncaseUnicodeChar },
    { "PoCreatePowerRequest", (PVOID)poCreatePowerRequest },
    { "PoSetPowerRequest", (PVOID)poSetPowerRequest },
    { "PoClearPowerRequest", (PVOID)poClearPowerRequest },
    { "PoDeletePowerRequest", (PVOID)poDeletePowerRequest },
    { "PoStartDeviceBusy", (PVOID)poSetDeviceBusyEx },
    { "PoEndDeviceBusy", (PVOID)poEndDeviceBusy },
    { "PoSetDeviceBusyEx", (PVOID)poSetDeviceBusyEx },
    { "KdRefreshDebuggerNotPresent", (PVOID)kdRefreshDebuggerNotPresent },
    { "IoCsqInitializeEx", (PVOID)WkIoCsqInitializeEx },
    { "IoCsqInsertIrpEx", (PVOID)WkIoCsqInsertIrpEx },
    { "KeInitializeGuardedMutex", (PVOID)keInitializeGuardedMutex },
    { "KeAcquireGuardedMutex", (PVOID)keAcquireGuardedMutex },
    { "KeReleaseGuardedMutex", (PVOID)keReleaseGuardedMutex },
    { "KeTryToAcquireGuardedMutex", (PVOID)keTryToAcquireGuardedMutex },
    { "KeAcquireGuardedMutexUnsafe", (PVOID)Wk600AcquireMutex },
    { "KeReleaseGuardedMutexUnsafe", (PVOID)Wk600ReleaseMutex },
    { "KeEnterGuardedRegion", (PVOID)keEnterGuardedRegion },
    { "KeLeaveGuardedRegion", (PVOID)keLeaveGuardedRegion },
    { "KeAreAllApcsDisabled", (PVOID)keAreAllApcsDisabled },
    { "KeAreApcsDisabled", (PVOID)keAreApcsDisabled },
    { "RtlIsNtDdiVersionAvailable", (PVOID)rtlIsNtDdiVersionAvailable },
    { "RtlIsServicePackVersionInstalled", (PVOID)rtlIsServicePackVersionInstalled },
    { "KeQueryActiveProcessorCount", (PVOID)keQueryActiveProcessorCount },
    { "KeQueryActiveProcessorCountEx", (PVOID)keQueryProcessorCountEx },
    { "KeQueryMaximumProcessorCount", (PVOID)keQueryMaximumProcessorCount },
    { "KeQueryMaximumProcessorCountEx", (PVOID)keQueryProcessorCountEx },
    { "KeQueryActiveGroupCount", (PVOID)keQueryActiveGroupCount },
    { "KeGetCurrentProcessorNumberEx", (PVOID)keGetCurrentProcessorNumberEx },
    { "IoSizeofWorkItem", (PVOID)ioSizeofWorkItem },
    { "IoInitializeWorkItem", (PVOID)ioInitializeWorkItem },
    { "IoUninitializeWorkItem", (PVOID)ioUninitializeWorkItem },
    { "IoQueueWorkItemEx", (PVOID)ioQueueWorkItemEx },
    { "IoTryQueueWorkItem", (PVOID)ioTryQueueWorkItem },
    { "IoConnectInterruptEx", (PVOID)ioConnectInterruptEx },
    { "IoDisconnectInterruptEx", (PVOID)ioDisconnectInterruptEx },
    { "PoRegisterPowerSettingCallback", (PVOID)poRegisterPowerSettingCallback },
    { "PoUnregisterPowerSettingCallback", (PVOID)poUnregisterPowerSettingCallback },
    { "PoSetSystemWake", (PVOID)poSetSystemWake },
    { "PoGetSystemWake", (PVOID)poGetSystemWake },
    { "EtwRegister", (PVOID)etwRegister },
    { "EtwUnregister", (PVOID)etwUnregister },
    { "EtwEventEnabled", (PVOID)etwEventEnabled },
    { "EtwProviderEnabled", (PVOID)etwProviderEnabled },
    { "EtwWrite", (PVOID)etwWrite },
    { "EtwWriteTransfer", (PVOID)etwWriteTransfer },
    { "EtwActivityIdControl", (PVOID)etwActivityIdControl },
    { "IoGetIoPriorityHint", (PVOID)ioGetIoPriorityHint },
    { "IoSetIoPriorityHint", (PVOID)ioSetIoPriorityHint },
    { "KeQueryUnbiasedInterruptTime", (PVOID)keQueryUnbiasedInterruptTime },
    { "KeExpandKernelStackAndCallout", (PVOID)keExpandKernelStackAndCallout },
    { "IoGetDevicePropertyData", (PVOID)ioGetDevicePropertyData },
    { "IoSetDevicePropertyData", (PVOID)ioSetDevicePropertyData },
    { "IoGetDeviceInterfacePropertyData", (PVOID)ioGetDeviceInterfacePropertyData },
    { "IoSetDeviceInterfacePropertyData", (PVOID)ioSetDeviceInterfacePropertyData },
    { "sscanf_s", (PVOID)sscanfS },
    /* Record 0086, amendment 8. */
    { "PcwCloseInstance", (PVOID)w7PcwCloseInstance },
    { "PcwCreateInstance", (PVOID)w7PcwCreateInstance },
    { "PcwRegister", (PVOID)w7PcwRegister },
    { "PcwUnregister", (PVOID)w7PcwUnregister },
    { "memcpy_s", (PVOID)w7MemcpyS },
    { "sprintf_s", (PVOID)w7SprintfS },
    { "strcat_s", (PVOID)w7StrcatS },
    { "strcpy_s", (PVOID)w7StrcpyS },
    { "strncpy_s", (PVOID)w7StrncpyS },
    { "strnlen", (PVOID)w7Strnlen },
    /* Record 0083 section 10 (phase 1). */
    { "MmBadPointer", &Wk600BadPointer },
    { "ExAllocateCacheAwareRundownProtection", (PVOID)exAllocateCacheAwareRundownProtection },
    { "ExFreeCacheAwareRundownProtection", (PVOID)exFreeCacheAwareRundownProtection },
    { "MmAllocatePagesForMdlEx", (PVOID)mmAllocatePagesForMdlEx },
    { "RtlRandomEx", (PVOID)rtlRandomEx600 },
    /* Record 0083 section 11 (phase 2). */
    { "FirstEntrySList", (PVOID)firstEntrySList },
    { "RtlNumberOfSetBitsUlongPtr", (PVOID)rtlNumberOfSetBitsUlongPtr },
    { "RtlCmDecodeMemIoResource", (PVOID)rtlCmDecodeMemIoResource },
    { "RtlCmEncodeMemIoResource", (PVOID)rtlCmEncodeMemIoResource },
    { "RtlFindClosestEncodableLength", (PVOID)rtlFindClosestEncodableLength },
    { "RtlIoDecodeMemIoResource", (PVOID)rtlIoDecodeMemIoResource },
    { "RtlIoEncodeMemIoResource", (PVOID)rtlIoEncodeMemIoResource },
    { "RtlGetEnabledExtendedFeatures", (PVOID)rtlGetEnabledExtendedFeatures },
    { "PoQueryWatchdogTime", (PVOID)poQueryWatchdogTime },
    { "KeQueryDpcWatchdogInformation", (PVOID)keQueryDpcWatchdogInformation },
    { "KdChangeOption", (PVOID)kdChangeOption },
    { "PsWrapApcWow64Thread", (PVOID)psWrapApcWow64Thread },
    { "IoCheckShareAccessEx", (PVOID)ioCheckShareAccessEx },
    { "IoSetShareAccessEx", (PVOID)ioSetShareAccessEx },
    { "ExInitializeRundownProtectionCacheAware", (PVOID)exInitializeRundownProtectionCacheAware },
    { "ExSizeOfRundownProtectionCacheAware", (PVOID)exSizeOfRundownProtectionCacheAware },
    { "IoReportInterruptActive", (PVOID)ioReportInterruptActive },
    { "IoReportInterruptInactive", (PVOID)ioReportInterruptInactive },
    { "RtlQueryRegistryValuesEx", (PVOID)rtlQueryRegistryValuesEx },
    { "KeRegisterProcessorChangeCallback", (PVOID)keRegisterProcessorChangeCallback },
    { "KeDeregisterProcessorChangeCallback", (PVOID)keDeregisterProcessorChangeCallback },
#if defined(WK_VMM) || defined(WK_W600_98) || defined(WK_HOST_TEST)
    /* Record 0083 section 11: Windows 95 and the 98 family only. */
    { "KeIpiGenericCall", (PVOID)keIpiGenericCall },
    { "IoRegisterContainerNotification", (PVOID)ioRegisterContainerNotification },
    { "IoUnregisterContainerNotification", (PVOID)ioUnregisterContainerNotification },
    { "IoGetContainerInformation", (PVOID)ioGetContainerInformation },
    { "MmIsDriverVerifyingByAddress", (PVOID)mmIsDriverVerifyingByAddress },
    { "ExReleaseResourceAndLeaveCriticalRegion", (PVOID)exReleaseResourceAndLeaveCriticalRegion },
#endif
    { 0, 0 }
};

/* The loader exposes these independently of the 6.00-only services. */
static NTSTATUS NTAPI rtlGetVersion(WK_XP_VERSION *version)
{
    return WkXpGetVersion(versionFacts(Wk600ReportedLevel()), version);
}

static BOOLEAN NTAPI psGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    static const WK_XP_VERSION_FACTS unknown = { 0 };
    const WK_XP_VERSION_FACTS *facts = versionFacts(Wk600ReportedLevel());
    if (!facts) facts = &unknown;
    if (major) *major = facts->Major;
    if (minor) *minor = facts->Minor;
    if (build) *build = facts->Build;
    if (csd) {
        csd->Length = (USHORT)(facts->CsdUnits * sizeof(WCHAR));
        csd->MaximumLength = facts->Csd ? (USHORT)(csd->Length + sizeof(WCHAR)) : 0;
        csd->Buffer = (PWSTR)facts->Csd;
    }
    return FALSE; /* The compatibility version describes a free build. */
}

static NTSTATUS NTAPI rtlVerifyVersionInfo(WK_XP_VERSION_EX *wanted, ULONG types, WK_XP_CONDITIONS mask)
{
    WK_XP_VERSION_EX version;
    NTSTATUS status;
    version.Basic.Size = sizeof(version);
    status = rtlGetVersion(&version.Basic);
    if (!NT_SUCCESS(status)) return status;
    return Wk600VerifyVersion(&version, wanted, types, mask);
}

const WK_RTL_EXPORT Wk600VersionExports[] = {
    { "PsGetVersion", (PVOID)psGetVersion },
    { "RtlGetVersion", (PVOID)rtlGetVersion },
    { "RtlVerifyVersionInfo", (PVOID)rtlVerifyVersionInfo },
    { NULL, NULL }
};
