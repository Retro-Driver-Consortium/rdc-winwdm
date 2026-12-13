/* The Windows 98 First Edition NDIS 5.0 export supplement (record 0044).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK50_TEST
#include "wkn50fe_host.h"
#else
#include "wkn51.h"
#include "wkn51kern.h"
#endif

/* Receive handlers from XP DDK ndis.h use the build's default convention
 * (stdcall under /Gz). */
typedef int (*WK50_RECEIVE)(PVOID, PVOID, PVOID, unsigned,
    PVOID, unsigned, unsigned);
typedef int (*WK50_RECEIVE_PACKET)(PVOID, WKN_PACKET *);

long __stdcall WkN51Initialize(void);

#define WK50_TAG 0x30356b57UL

typedef struct WK50_DRIVER {
    LIST_ENTRY Link;
    PDRIVER_OBJECT Driver;
    ULONG Devices;
    BOOLEAN Unloading;
    PDRIVER_UNLOAD NativeUnload;
    PDRIVER_DISPATCH Native[IRP_MJ_MAXIMUM_FUNCTION + 1];
} WK50_DRIVER;

typedef struct {
    LIST_ENTRY Link;
    PDEVICE_OBJECT Device;
    WK50_DRIVER *Owner;
    UNICODE_STRING Alias;
    PDRIVER_DISPATCH Dispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
} WK50_DEVICE;

static KMUTEX changes;
static KSPIN_LOCK dispatchLock;
static LIST_ENTRY drivers, devices;

static WK50_DRIVER *findDriver(PDRIVER_OBJECT driver)
{
    PLIST_ENTRY entry;
    for (entry = drivers.Flink; entry != &drivers; entry = entry->Flink) {
        WK50_DRIVER *owner = CONTAINING_RECORD(entry, WK50_DRIVER, Link);
        if (owner->Driver == driver) return owner;
    }
    return NULL;
}

static WK50_DEVICE *findDevice(PVOID handle)
{
    PLIST_ENTRY entry;
    for (entry = devices.Flink; entry != &devices; entry = entry->Flink) {
        WK50_DEVICE *control = CONTAINING_RECORD(entry, WK50_DEVICE, Link);
        if (control->Device == handle) return control;
    }
    return NULL;
}

static NTSTATUS NTAPI dispatchControl(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    PDRIVER_DISPATCH dispatch = NULL;
    WK50_DEVICE *control;
    WK50_DRIVER *owner;
    KIRQL old;
    if (major <= IRP_MJ_MAXIMUM_FUNCTION) {
        KeAcquireSpinLock(&dispatchLock, &old);
        control = findDevice(device);
        if (control) {
            dispatch = control->Dispatch[major];
        } else {
            owner = findDriver(device->DriverObject);
            /* Forward native requests using the live device supplied by the
             * I/O manager. Control requests must drain before deregistration. */
            dispatch = owner ? owner->Native[major] : device->DriverObject->MajorFunction[major];
        }
        KeReleaseSpinLock(&dispatchLock, old);
    }
    if (dispatch && dispatch != dispatchControl) return dispatch(device, irp);
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static VOID NTAPI unloadControl(PDRIVER_OBJECT driver);

static void attachControl(WK50_DEVICE *control, WK50_DRIVER *owner)
{
    PDRIVER_OBJECT driver = owner->Driver;
    unsigned i;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    if (!owner->Devices++) {
        owner->NativeUnload = driver->DriverUnload;
        driver->DriverUnload = unloadControl;
        InsertTailList(&drivers, &owner->Link);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
            owner->Native[i] = driver->MajorFunction[i];
            if (i != IRP_MJ_PNP && i != IRP_MJ_POWER)
                driver->MajorFunction[i] = dispatchControl;
        }
    }
    InsertTailList(&devices, &control->Link);
    KeReleaseSpinLock(&dispatchLock, old);
}

/* Called with the changes mutex and dispatch lock held. */
static void detachDriver(WK50_DRIVER *owner)
{
    PDRIVER_OBJECT driver = owner->Driver;
    unsigned i;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        if (driver->MajorFunction[i] == dispatchControl)
            driver->MajorFunction[i] = owner->Native[i];
    if (driver->DriverUnload == unloadControl)
        driver->DriverUnload = owner->NativeUnload;
    RemoveEntryList(&owner->Link);
}

static void deleteControl(WK50_DEVICE *control)
{
    WK50_DRIVER *owner = control->Owner;
    BOOLEAN detach;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    RemoveEntryList(&control->Link);
    detach = !--owner->Devices && !owner->Unloading;
    if (detach) detachDriver(owner);
    KeReleaseSpinLock(&dispatchLock, old);
    if (detach) ExFreePool(owner);
    IoDeleteDevice(control->Device);
}

static NTSTATUS unlinkControl(WK50_DEVICE *control)
{
    if (control->Alias.Length) return IoDeleteSymbolicLink(&control->Alias);
    return STATUS_SUCCESS;
}

static VOID NTAPI unloadControl(PDRIVER_OBJECT driver)
{
    WK50_DRIVER *owner;
    PDRIVER_UNLOAD nativeUnload;
    PLIST_ENTRY entry, next;
    KIRQL old;
    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    owner = findDriver(driver);
    if (owner) owner->Unloading = TRUE;
    nativeUnload = owner ? owner->NativeUnload : driver->DriverUnload;
    KeReleaseMutex(&changes, FALSE);

    /* Native teardown may call deregistration with the hooks still installed. */
    if (nativeUnload && nativeUnload != unloadControl) nativeUnload(driver);
    if (!owner) return;

    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    for (entry = devices.Flink; entry != &devices; entry = next) {
        WK50_DEVICE *control = CONTAINING_RECORD(entry, WK50_DEVICE, Link);
        next = entry->Flink;
        if (control->Owner != owner) continue;
        unlinkControl(control);
        deleteControl(control);
    }
    KeAcquireSpinLock(&dispatchLock, &old);
    detachDriver(owner);
    KeReleaseSpinLock(&dispatchLock, old);
    ExFreePool(owner);
    KeReleaseMutex(&changes, FALSE);
}

static int validName(const UNICODE_STRING *name)
{
    return name && name->Buffer && name->Length && !(name->Length % sizeof(WCHAR)) &&
        name->Length <= name->MaximumLength;
}

NTSTATUS __stdcall WkN50RegisterDevice(PVOID wrapper, PUNICODE_STRING name,
    PUNICODE_STRING alias, PDRIVER_DISPATCH *dispatch, PDEVICE_OBJECT *result, PVOID *handle)
{
    PDRIVER_OBJECT driver;
    PDEVICE_OBJECT device;
    WK50_DRIVER *owner;
    WK50_DEVICE *control;
    NTSTATUS status;
    unsigned i;
    USHORT length;
    if (result) *result = NULL;
    if (handle) *handle = NULL;
    if (!result || !handle || !wrapper || !dispatch || !validName(name) ||
        (alias && !validName(alias))) return STATUS_INVALID_PARAMETER;

    /* FE NdisInitializeWrapper stores DriverObject in the first word.
     * See the retail array and wrapper reading in ndis-51-catalogs.md. */
    driver = *(PDRIVER_OBJECT *)wrapper;
    if (!driver) return STATUS_INVALID_PARAMETER;
    length = alias ? alias->Length : 0;

    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    owner = findDriver(driver);
    if ((owner && owner->Unloading) ||
        !driver->MajorFunction[IRP_MJ_CREATE]) {
        status = STATUS_INVALID_DEVICE_STATE;
        goto done;
    }
    if (!owner) {
        owner = ExAllocatePoolWithTag(NonPagedPool, sizeof(*owner), WK50_TAG);
        if (!owner) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        owner->Driver = driver;
        owner->Devices = 0;
        owner->Unloading = FALSE;
    }
    status = IoCreateDevice(driver, sizeof(*control) + length, name, FILE_DEVICE_NETWORK,
        0, FALSE, &device);
    if (!NT_SUCCESS(status)) {
        if (!owner->Devices) ExFreePool(owner);
        goto done;
    }
    control = device->DeviceExtension;
    control->Owner = owner;
    control->Device = device;
    control->Alias.Length = control->Alias.MaximumLength = length;
    control->Alias.Buffer = (WCHAR *)(control + 1);
    for (i = 0; i < length / sizeof(WCHAR); ++i)
        control->Alias.Buffer[i] = alias->Buffer[i];
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        control->Dispatch[i] = dispatch[i];

    attachControl(control, owner);
    if (alias) {
        status = IoCreateSymbolicLink(&control->Alias, name);
        if (!NT_SUCCESS(status)) {
            deleteControl(control);
            goto done;
        }
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    *result = device;
    *handle = device;
done:
    KeReleaseMutex(&changes, FALSE);
    return status;
}

NTSTATUS __stdcall WkN50DeregisterDevice(PVOID handle)
{
    WK50_DEVICE *control;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    KeWaitForSingleObject(&changes, Executive, KernelMode, FALSE, NULL);
    control = findDevice(handle);
    if (control) {
        status = unlinkControl(control);
        if (NT_SUCCESS(status) || status == STATUS_OBJECT_NAME_NOT_FOUND) {
            deleteControl(control);
            status = STATUS_SUCCESS;
        }
    }
    KeReleaseMutex(&changes, FALSE);
    return status;
}

/* Let First Edition's NDIS interpret its own buffer descriptor. */
ULONG __stdcall WkN50BufferLength(PMDL buffer)
{
    PVOID va;
    unsigned len;

    NdisQueryBuffer(buffer, &va, &len);
    return len;
}

/* NdisInitializeString (XP DDK ndis.h), which First Edition's NDIS lacks:
 * the ANSI text widened byte by byte into a buffer from the system's
 * NdisAllocateMemoryWithTag, which the caller gives back with
 * NdisFreeString (NdisFreeMemory of Buffer and MaximumLength). A missing
 * source, a text too long for a UNICODE_STRING or a refused allocation
 * leaves the destination empty, as the routed 98 SE form does. */
VOID __stdcall WkN50InitializeString(PUNICODE_STRING destination, PUCHAR source)
{
    const unsigned maxChars = 0xfffeU / sizeof(WCHAR) - 1;
    PVOID buffer = NULL;
    PWSTR wide;
    unsigned count, i;

    if (!destination) return;
    destination->Buffer = NULL;
    destination->Length = destination->MaximumLength = 0;
    if (!source) return;
    for (count = 0; count < maxChars && source[count]; ++count) { }
    if (source[count]) return;
    if (NdisAllocateMemoryWithTag(&buffer, (count + 1) * sizeof(WCHAR), WK50_TAG) != 0 || !buffer)
        return;
    wide = buffer;
    for (i = 0; i < count; ++i) wide[i] = (WCHAR)source[i];
    wide[count] = 0;
    destination->Buffer = wide;
    destination->Length = (USHORT)(count * sizeof(WCHAR));
    destination->MaximumLength = (USHORT)((count + 1) * sizeof(WCHAR));
}

/* NdisQueryBufferSafe (XP DDK ndis.h), which First Edition lacks: its
 * NdisQueryBuffer reads the descriptor's existing address and maps
 * nothing, so it cannot fail, which is what XP's safe query gives for a
 * buffer that maps; the priority has nothing to choose. The address and
 * length outputs are optional, as XP's. */
VOID __stdcall WkN50QueryBufferSafe(PMDL buffer, PVOID *address, unsigned *length, unsigned priority)
{
    PVOID va;
    unsigned len;

    (void)priority;
    NdisQueryBuffer(buffer, &va, &len);
    if (address) *address = va;
    if (length) *length = len;
}

ULONG __stdcall WkN50GetVersion(void)
{
    return 0x00050000UL;
}

/* NDIS 5.0 on FE has no idle counter. Use the same uptime answer as
 * the SE adoption stub (record 0044, section 3.3.3). */
VOID __stdcall WkN50ProcessorCounts(PULONG idle, PULONG kernelAndUser, PULONG index)
{
    ULONG now = 0;
    NdisGetSystemUpTime(&now);
    if (idle) *idle = now;
    if (kernelAndUser) *kernelAndUser = now;
    if (index) *index = 0;
}

/* Retail FE, record 0044 section 3.3.3: both native allocation paths
 * leave four pointers after the OOB. Qualify the native packet and
 * pool before treating those bytes as send information. */
#define WK50_NATIVE_PACKET 0x4b41504eUL
#define WK50_SEND_SLOTS 4

typedef char WK50_PACKET_ABI[
    sizeof(WKN_PACKET_OOB) == 0x20 && sizeof(PVOID) == 4 &&
    FIELD_OFFSET(WKN_PACKET, Reserved) == 0x30 &&
    FIELD_OFFSET(WKN_PACKET, ProtocolReserved) == 0x38 ? 1 : -1];

static PVOID *feSendInfo(WKN_PACKET *packet)
{
    const UCHAR *pool;
    unsigned oob, size;

    if (!packet || !(packet->Private.NdisPacketFlags & 0x80) ||
        packet->Reserved[1] != WK50_NATIVE_PACKET)
        return NULL;
    /* NTKERN's NDIS tags the native pool pointer on overflow packets. */
    pool = (const UCHAR *)((ULONG_PTR)packet->Private.Pool & ~(ULONG_PTR)1);
    oob = packet->Private.NdisPacketOobOffset;
    if (!pool || oob < FIELD_OFFSET(WKN_PACKET, ProtocolReserved) || oob % sizeof(PVOID))
        return NULL;
    size = *(const USHORT *)(pool + 0x10);
    if (oob > size || size - oob != sizeof(WKN_PACKET_OOB) + WK50_SEND_SLOTS * sizeof(PVOID))
        return NULL;
    return (PVOID *)((PUCHAR)packet + oob + sizeof(WKN_PACKET_OOB));
}

VOID __stdcall WkN50CopySendInfo(WKN_PACKET *destination, WKN_PACKET *source)
{
    PVOID *dst, *src;
    unsigned i;
    if (!destination || !source || destination == source) return;
    dst = feSendInfo(destination);
    src = feSendInfo(source);
    if (!dst || !src) return;
    /* The FE descriptor has no room for the later 802.1Q slot. */
    for (i = 0; i < WK50_SEND_SLOTS; ++i) dst[i] = src[i];
}

#define WK50_DESCRIPTION_CHARS 128

/* NTKERN's device software key follows the live PDO. DriverDesc gives
 * the installed display name, without NDIS's instance suffix. */
ULONG __stdcall WkN50InstanceName(PUNICODE_STRING name, PVOID adapter)
{
    static WCHAR description[] = {
        'D', 'r', 'i', 'v', 'e', 'r', 'D', 'e', 's', 'c', 0
    };
    union {
        KEY_VALUE_PARTIAL_INFORMATION Value;
        UCHAR Bytes[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + WK50_DESCRIPTION_CHARS * sizeof(WCHAR)];
    } value;
    UNICODE_STRING valueName;
    PDEVICE_OBJECT pdo = NULL;
    HANDLE key;
    NTSTATUS status;
    ULONG returned = 0, header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    ULONG count, i;
    PWSTR buffer = NULL;
    const WCHAR *text;

    if (!name) return (ULONG)STATUS_UNSUCCESSFUL;
    name->Buffer = NULL;
    name->Length = name->MaximumLength = 0;
    if (!adapter || KeGetCurrentIrql() != PASSIVE_LEVEL) return (ULONG)STATUS_UNSUCCESSFUL;
    NdisMGetDeviceProperty(adapter, &pdo, NULL, NULL, NULL, NULL);
    if (!pdo || !NT_SUCCESS(IoOpenDeviceRegistryKey(pdo, PLUGPLAY_REGKEY_DRIVER, KEY_QUERY_VALUE, &key)))
        return (ULONG)STATUS_UNSUCCESSFUL;
    valueName.Buffer = description;
    valueName.Length = sizeof(description) - sizeof(WCHAR);
    valueName.MaximumLength = sizeof(description);
    status = ZwQueryValueKey(key, &valueName, KeyValuePartialInformation, &value, sizeof(value), &returned);
    ZwClose(key);
    if (!NT_SUCCESS(status) || returned < header || returned > sizeof(value) ||
        value.Value.Type != REG_SZ || value.Value.DataLength > returned - header ||
        value.Value.DataLength % sizeof(WCHAR))
        return (ULONG)STATUS_UNSUCCESSFUL;
    text = (const WCHAR *)value.Value.Data;
    count = value.Value.DataLength / sizeof(WCHAR);
    for (i = 0; i < count && text[i]; ++i) {}
    if (!i || i >= WK50_DESCRIPTION_CHARS) return (ULONG)STATUS_UNSUCCESSFUL;
    if (NdisAllocateMemoryWithTag((PVOID *)&buffer, (i + 1) * sizeof(WCHAR), WK50_TAG) || !buffer)
        return (ULONG)STATUS_INSUFFICIENT_RESOURCES;
    name->Length = (USHORT)(i * sizeof(WCHAR));
    name->MaximumLength = (USHORT)((i + 1) * sizeof(WCHAR));
    name->Buffer = buffer;
    while (i) { --i; buffer[i] = text[i]; }
    buffer[name->Length / sizeof(WCHAR)] = 0;
    return 0;
}

/* Scatter-gather DMA (record 0044, section 3.3.2; questions 1050 and 1051).
 * Second Edition's NDIS.VXD exports this name, and its body answers
 * NDIS_STATUS_NOT_SUPPORTED to every call (record 0129, section 3), so no
 * miniport on the 98 family gets a list from the system; one that imports the
 * map-register set falls back to it. First Edition lacks the name: give it the
 * same answer. A real list would need the send path, which the system owns
 * here. Nothing is read from the handle. */
ULONG __stdcall WkN50InitializeScatterGatherDma(PVOID adapter, BOOLEAN wide, ULONG maximum)
{
    (void)adapter;
    (void)wide;
    (void)maximum;
    return 0xC00000BBUL; /* NDIS_STATUS_NOT_SUPPORTED, Windows 2000 DDK ndis.h */
}

/* The reader-writer lock trio (record 0044, section 3.3.2; question 1052).
 * The caller's storage has the Windows 2000 DDK ndis.h layouts: NDIS_RW_LOCK
 * is a 16-byte prefix (SpinLock, Context) and one 16-byte NDIS_RW_LOCK_REFCOUNT
 * per processor of MAXIMUM_PROCESSORS (32); LOCK_STATE is a USHORT and a KIRQL.
 * First Edition runs on one processor, so the first count serves alone, as
 * record 0128, section 3.6, has it. Readers nest and overlap, a writer
 * excludes everyone, and each acquisition holds DISPATCH_LEVEL until its
 * release restores the level its LOCK_STATE saved (record 0043, section 3.1).
 * A write asked while the same processor holds the lock can never be granted
 * on one processor; it spins, as NT's does on the holding processor. */
typedef struct {
    union {
        struct {
            KSPIN_LOCK SpinLock;
            PVOID Context;              /* non-NULL while held for write */
        } Lock;
        UCHAR Reserved[16];
    } Prefix;
    unsigned int Readers;               /* RefCount[0].RefCount, a UINT (32 bits on x86) */
    UCHAR CacheLine[12];
} WK50_RW_LOCK;

typedef struct {
    USHORT LockState;
    KIRQL OldIrql;
} WK50_LOCK_STATE;

#define WK50_RW_LOCK_SIZE (16 + 32 * 16)
#define WK50_LOCK_READ 1
#define WK50_LOCK_WRITE 2

typedef char WK50_rw_prefix[(FIELD_OFFSET(WK50_RW_LOCK, Readers) == 16 &&
    sizeof(WK50_RW_LOCK) == 32 && sizeof(WK50_RW_LOCK) <= WK50_RW_LOCK_SIZE) ? 1 : -1];
typedef char WK50_lock_state[(sizeof(WK50_LOCK_STATE) == 4 &&
    FIELD_OFFSET(WK50_LOCK_STATE, OldIrql) == 2) ? 1 : -1];

VOID __stdcall WkN50InitializeReadWriteLock(WK50_RW_LOCK *lock)
{
    unsigned i;
    UCHAR *bytes = (UCHAR *)lock;
    /* NT zeroes the whole object, the per-processor counts included. */
    for (i = 0; i < WK50_RW_LOCK_SIZE; ++i) bytes[i] = 0;
    KeInitializeSpinLock(&lock->Prefix.Lock.SpinLock);
}

VOID __stdcall WkN50AcquireReadWriteLock(WK50_RW_LOCK *lock, BOOLEAN write, WK50_LOCK_STATE *state)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    for (;;) {
        KeAcquireSpinLockAtDpcLevel(&lock->Prefix.Lock.SpinLock);
        if (!lock->Prefix.Lock.Context && (!write || !lock->Readers)) break;
        KeReleaseSpinLockFromDpcLevel(&lock->Prefix.Lock.SpinLock);
    }
    if (write) lock->Prefix.Lock.Context = lock;
    else ++lock->Readers;
    KeReleaseSpinLockFromDpcLevel(&lock->Prefix.Lock.SpinLock);
    state->LockState = write ? WK50_LOCK_WRITE : WK50_LOCK_READ;
    state->OldIrql = old;
}

VOID __stdcall WkN50ReleaseReadWriteLock(WK50_RW_LOCK *lock, WK50_LOCK_STATE *state)
{
    KIRQL old = state->OldIrql;
    KeAcquireSpinLockAtDpcLevel(&lock->Prefix.Lock.SpinLock);
    if (state->LockState == WK50_LOCK_WRITE) lock->Prefix.Lock.Context = NULL;
    else if (state->LockState == WK50_LOCK_READ && lock->Readers) --lock->Readers;
    KeReleaseSpinLockFromDpcLevel(&lock->Prefix.Lock.SpinLock);
    state->LockState = 0;
    KeLowerIrql(old);
}

/* NdisMSetMiniportSecondary (question 1054). A bundle is the system's
 * binding of protocols to one primary of several adapters; the system's
 * NDIS owns bindings here and First Edition's has no bundles, so the
 * supplement cannot make one. It refuses, as NDIS does for a miniport it
 * cannot bundle, and the miniport goes on as an adapter of its own. */
ULONG __stdcall WkN50SetMiniportSecondary(PVOID miniport, PVOID primary)
{
    if (!miniport || !primary || miniport == primary) return 0xC0000001UL; /* NDIS_STATUS_FAILURE */
    return 0xC00000BBUL; /* NDIS_STATUS_NOT_SUPPORTED */
}

/* NdisMRemoveMiniport (question 1053). NT marks the adapter failed, calls
 * IoInvalidateDeviceState for its PDO and answers the Plug and Play
 * manager's IRP_MN_QUERY_PNP_DEVICE_STATE with PNP_DEVICE_FAILED, after which
 * the system stops and removes the device. The supplement does the same
 * with what the system gives: the PDO and FDO from NdisMGetDeviceProperty,
 * IoInvalidateDeviceState from First Edition's NTKERN, and the query seen at
 * the adapter driver's Plug and Play entry, where PNP_DEVICE_FAILED is ORed
 * into the IRP's Information before the system's NDIS gets it (the DDK's rule
 * for each driver of a stack). The entry is restored when the driver's last
 * marked device is removed. Whether First Edition sends the query to an
 * NDIS.VXD devnode is unread (record 0128, section 3.5); a system that does
 * not leaves the adapter running, as before the call. */
#define WK50_PNP_DEVICE_FAILED 0x00000004UL   /* Windows 2000 DDK ntddk.h */
#define WK50_QUERY_PNP_DEVICE_STATE 0x14     /* IRP_MN_QUERY_PNP_DEVICE_STATE */

/* One per driver object whose entries carry the wrappers; one mark per FDO.
 * The unload wrapper drops the driver's marks, so no record outlives the
 * driver object even when the system removes the device without an IRP
 * the wrapper sees (record 0128, section 3.5, on 98 SE's unplug). */
typedef struct {
    LIST_ENTRY Link;
    PDRIVER_OBJECT Driver;
    PDRIVER_DISPATCH NativePnp;
    PDRIVER_UNLOAD NativeUnload;
    ULONG Marks;
} WK50_REMOVAL_DRIVER;

typedef struct {
    LIST_ENTRY Link;
    PDEVICE_OBJECT Fdo;
    WK50_REMOVAL_DRIVER *Owner;
    ULONG Queries;
} WK50_REMOVAL;

static LIST_ENTRY removals, removalDrivers;

static WK50_REMOVAL *findRemoval(PDEVICE_OBJECT fdo)
{
    PLIST_ENTRY entry;
    for (entry = removals.Flink; entry != &removals; entry = entry->Flink) {
        WK50_REMOVAL *r = CONTAINING_RECORD(entry, WK50_REMOVAL, Link);
        if (r->Fdo == fdo) return r;
    }
    return NULL;
}

static WK50_REMOVAL_DRIVER *findRemovalDriver(PDRIVER_OBJECT driver)
{
    PLIST_ENTRY entry;
    for (entry = removalDrivers.Flink; entry != &removalDrivers; entry = entry->Flink) {
        WK50_REMOVAL_DRIVER *d = CONTAINING_RECORD(entry, WK50_REMOVAL_DRIVER, Link);
        if (d->Driver == driver) return d;
    }
    return NULL;
}

static NTSTATUS NTAPI removalPnp(PDEVICE_OBJECT device, PIRP irp);
static VOID NTAPI removalUnload(PDRIVER_OBJECT driver);

/* Called with the dispatch lock held. Puts back the Plug and Play entry,
 * and the unload entry while it is still the wrapper; a driver record whose
 * unload wrapper another hook has saved stays, unmarked, to chain the call. */
static WK50_REMOVAL_DRIVER *releaseRemovalDriver(WK50_REMOVAL_DRIVER *d)
{
    WK50_DRIVER *owner = findDriver(d->Driver);
    if (d->Driver->MajorFunction[IRP_MJ_PNP] == removalPnp)
        d->Driver->MajorFunction[IRP_MJ_PNP] = d->NativePnp;
    if (d->Driver->DriverUnload == removalUnload) d->Driver->DriverUnload = d->NativeUnload;
    else if (owner && owner->NativeUnload == removalUnload) owner->NativeUnload = d->NativeUnload;
    else return NULL;
    RemoveEntryList(&d->Link);
    return d;
}

static NTSTATUS NTAPI removalPnp(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    PDRIVER_DISPATCH native = NULL;
    WK50_REMOVAL_DRIVER *d, *goneDriver = NULL;
    WK50_REMOVAL *r, *gone = NULL;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    d = findRemovalDriver(device->DriverObject);
    native = d ? d->NativePnp : NULL;
    if (!d || !native || native == removalPnp)
        native = device->DriverObject->MajorFunction[IRP_MJ_PNP];
    r = findRemoval(device);
    if (r && r->Owner == d) {
        if (minor == WK50_QUERY_PNP_DEVICE_STATE) {
            irp->IoStatus.Information |= WK50_PNP_DEVICE_FAILED;
            irp->IoStatus.Status = STATUS_SUCCESS;
            ++r->Queries;
        } else if (minor == IRP_MN_REMOVE_DEVICE || minor == IRP_MN_START_DEVICE) {
            RemoveEntryList(&r->Link);
            gone = r;
            if (!--d->Marks) goneDriver = releaseRemovalDriver(d);
        }
    }
    KeReleaseSpinLock(&dispatchLock, old);
    if (gone) ExFreePool(gone);
    if (goneDriver) ExFreePool(goneDriver);
    if (native && native != removalPnp) return native(device, irp);
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static VOID NTAPI removalUnload(PDRIVER_OBJECT driver)
{
    PDRIVER_UNLOAD native = NULL;
    WK50_REMOVAL_DRIVER *d;
    WK50_REMOVAL *dropped = NULL;
    PLIST_ENTRY entry, following;
    KIRQL old;
    KeAcquireSpinLock(&dispatchLock, &old);
    d = findRemovalDriver(driver);
    if (d) {
        for (entry = removals.Flink; entry != &removals; entry = following) {
            WK50_REMOVAL *r = CONTAINING_RECORD(entry, WK50_REMOVAL, Link);
            following = entry->Flink;
            if (r->Owner != d) continue;
            RemoveEntryList(entry);
            r->Link.Flink = (PLIST_ENTRY)dropped;
            dropped = r;
        }
        d->Marks = 0;
        native = d->NativeUnload;
        if (driver->MajorFunction[IRP_MJ_PNP] == removalPnp)
            driver->MajorFunction[IRP_MJ_PNP] = d->NativePnp;
        if (driver->DriverUnload == removalUnload) driver->DriverUnload = native;
        else if (findDriver(driver) && findDriver(driver)->NativeUnload == removalUnload)
            findDriver(driver)->NativeUnload = native;
        RemoveEntryList(&d->Link);
    }
    KeReleaseSpinLock(&dispatchLock, old);
    while (dropped) {
        WK50_REMOVAL *r = dropped;
        dropped = (WK50_REMOVAL *)r->Link.Flink;
        ExFreePool(r);
    }
    if (d) ExFreePool(d);
    if (native && native != removalUnload) native(driver);
}

static ULONG requestRemoval(PVOID miniport)
{
    PDEVICE_OBJECT pdo = NULL, fdo = NULL, next = NULL;
    PDRIVER_OBJECT driver;
    WK50_REMOVAL_DRIVER *d, *freshDriver;
    WK50_REMOVAL *mark, *fresh;
    WK50_DRIVER *owner;
    KIRQL old;
    NdisMGetDeviceProperty(miniport, &pdo, &fdo, &next, NULL, NULL);
    if (!pdo || !fdo || !fdo->DriverObject) return 0xC0000001UL;
    driver = fdo->DriverObject;
    fresh = ExAllocatePoolWithTag(NonPagedPool, sizeof(*fresh), WK50_TAG);
    freshDriver = ExAllocatePoolWithTag(NonPagedPool, sizeof(*freshDriver), WK50_TAG);
    KeAcquireSpinLock(&dispatchLock, &old);
    d = findRemovalDriver(driver);
    mark = findRemoval(fdo);
    if ((!d && !freshDriver) || (!mark && !fresh)) {
        KeReleaseSpinLock(&dispatchLock, old);
        if (fresh) ExFreePool(fresh);
        if (freshDriver) ExFreePool(freshDriver);
        return 0xC000009AUL; /* NDIS_STATUS_RESOURCES */
    }
    if (!d) {
        d = freshDriver;
        freshDriver = NULL;
        d->Driver = driver;
        d->Marks = 0;
        /* Beneath the control devices' cleanup entry when it is there, so
         * that either hook can go first and the driver's own entry is
         * still called once. */
        owner = findDriver(driver);
        if (owner && driver->DriverUnload == unloadControl) {
            d->NativeUnload = owner->NativeUnload;
            owner->NativeUnload = removalUnload;
        } else {
            d->NativeUnload = driver->DriverUnload;
            driver->DriverUnload = removalUnload;
        }
        InsertTailList(&removalDrivers, &d->Link);
    }
    if (!d->Marks) {
        /* The first mark of the driver, or the first since its last removal. */
        d->NativePnp = driver->MajorFunction[IRP_MJ_PNP];
        driver->MajorFunction[IRP_MJ_PNP] = removalPnp;
    }
    if (!mark) {
        fresh->Fdo = fdo;
        fresh->Owner = d;
        fresh->Queries = 0;
        ++d->Marks;
        InsertTailList(&removals, &fresh->Link);
        fresh = NULL;
    }
    KeReleaseSpinLock(&dispatchLock, old);
    if (fresh) ExFreePool(fresh);
    if (freshDriver) ExFreePool(freshDriver);
    IoInvalidateDeviceState(pdo);
    return 0; /* NDIS_STATUS_SUCCESS: the request is made, as NDIS answers */
}

typedef struct {
    WORK_QUEUE_ITEM Item;
    PVOID Miniport;
} WK50_REMOVAL_WORK;

static VOID NTAPI runRemoval(PVOID context)
{
    WK50_REMOVAL_WORK *work = context;
    requestRemoval(work->Miniport);
    ExFreePool(work);
}

ULONG __stdcall WkN50RemoveMiniport(PVOID miniport)
{
    WK50_REMOVAL_WORK *work;
    if (!miniport) return 0xC0000001UL; /* NDIS_STATUS_FAILURE */
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) return requestRemoval(miniport);

    work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*work), WK50_TAG);
    if (!work) return 0xC000009AUL; /* NDIS_STATUS_RESOURCES */
    /* The queued request holds the miniport handle unreferenced; before the
     * name is published, the miniport's halt must cancel or wait for that
     * handle's queued request (a HaltHandler wrapper at the gated
     * NdisMRegisterMiniport). */
    work->Miniport = miniport;
    ExInitializeWorkItem(&work->Item, runRemoval, work);
    ExQueueWorkItem(&work->Item, DelayedWorkQueue);
    return 0; /* NDIS_STATUS_SUCCESS */
}

/* XP DDK ndis.h declares the PE entry points. The two VOID binding
 * operations follow the native Second Edition bodies (record 0044). */
VOID __stdcall WkN50AssociateMiniport(PVOID driver, PVOID protocol)
{
    (void)driver; (void)protocol;
}

VOID __stdcall WkN50ReEnumerateBindings(PVOID protocol)
{
    (void)protocol;
}

VOID __stdcall WkN50SetProtocolFilter(int *status, PVOID binding,
    WK50_RECEIVE receive, WK50_RECEIVE_PACKET receivePacket, int medium,
    unsigned offset, unsigned size, PUCHAR pattern)
{
    (void)binding; (void)receive; (void)receivePacket; (void)medium;
    (void)offset; (void)size; (void)pattern;
    *status = (int)0xc00000bbUL;
}

WKN_PACKET *__stdcall WkN50GetReceivedPacket(PVOID binding, PVOID receiveContext)
{
    /* A legacy receive handler can continue with lookahead and transfer. */
    (void)binding; (void)receiveContext;
    return NULL;
}

int __stdcall WkN50AssignInstanceName(PVOID vc, PUNICODE_STRING baseName,
    PUNICODE_STRING vcName)
{
    (void)vc; (void)baseName; (void)vcName;
    return (int)0xc000009aUL;
}

long __stdcall WkN50Initialize(void)
{
    KeInitializeMutex(&changes, 0);
    KeInitializeSpinLock(&dispatchLock);
    InitializeListHead(&drivers);
    InitializeListHead(&devices);
    InitializeListHead(&removals);
    InitializeListHead(&removalDrivers);
    Wk51KernelInitialize();
    return WkN51Initialize();
}
