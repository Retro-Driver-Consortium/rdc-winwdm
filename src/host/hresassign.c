/* Temporary detection claims owned by the native NT resource arbiter.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hresassign.h"
#include "hresselect.h"

typedef struct WH_DETECT_CLAIM {
    struct WH_DETECT_CLAIM *Next;
    PDRIVER_OBJECT Driver;
    PDEVICE_OBJECT Device;
    PDEVICE_OBJECT Owner;
    PCM_RESOURCE_LIST Resources;
    ULONG Bytes;
    BOOLEAN Assignment, DeletePending;
} WH_DETECT_CLAIM;

static WH_DETECT_CLAIM *claims;
static KEVENT claimLock;
static BOOLEAN lockReady;
static ULONG serial;
static WORK_QUEUE_ITEM releaseWork;
static BOOLEAN releaseQueued;

static VOID unlinkClaim(WH_DETECT_CLAIM **link)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    *link = (*link)->Next;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

static VOID insertClaim(WH_DETECT_CLAIM **link, WH_DETECT_CLAIM *claim)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    *link = claim;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

static NTSTATUS lockClaims(void)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (!lockReady) {
        KeInitializeEvent(&claimLock, SynchronizationEvent, TRUE);
        lockReady = TRUE;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return KeWaitForSingleObject(&claimLock, Executive, KernelMode, FALSE, NULL);
}

static NTSTATUS report(PVOID owner, PCM_RESOURCE_LIST list, ULONG bytes, PBOOLEAN conflict)
{
    return IoReportResourceUsage(NULL, WhHostDriver, NULL, 0, owner, list, bytes, FALSE, conflict);
}

static NTSTATUS createOwner(PDEVICE_OBJECT *owner)
{
    WCHAR text[32];
    UNICODE_STRING name;
    ULONG tries;
    NTSTATUS status;
    /* ResourceMap keys by the native device name. Independent host
     * instances can reach the same serial; let the object manager arbitrate. */
    for (tries = 0; tries < 32; ++tries) {
        WhWcsCopy(text, L"\\Device\\WdmDetect", 32);
        WhWcsAppendHex(text, ++serial, 8, 32);
        RtlInitUnicodeString(&name, text);
        status = IoCreateDevice(WhHostDriver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, owner);
        if (status != STATUS_OBJECT_NAME_COLLISION) return status;
    }
    return STATUS_OBJECT_NAME_COLLISION;
}

static VOID deleteClaim(WH_DETECT_CLAIM *claim)
{
    IoDeleteDevice(claim->Owner);
    if (claim->Device) ObDereferenceObject(claim->Device);
    WhFree(claim->Resources);
    WhFree(claim);
}

static NTSTATUS updateClaim(PDRIVER_OBJECT driver, PDEVICE_OBJECT key, PCM_RESOURCE_LIST list,
    ULONG bytes, BOOLEAN assignment, PBOOLEAN conflict)
{
    WH_DETECT_CLAIM **link, *claim;
    PCM_RESOURCE_LIST backup = NULL;
    BOOLEAN fresh, release = !WhResCount((const UCHAR *)list);
    NTSTATUS status;

    status = lockClaims();
    if (status != STATUS_SUCCESS) return status;
    for (link = &claims; *link; link = &(*link)->Next)
        if ((*link)->Driver == driver && (*link)->Device == key && (*link)->Assignment == assignment) break;
    claim = *link;
    fresh = !claim;
    if (!release) {
        backup = WhAlloc(PagedPool, bytes);
        if (!backup) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        WhCopy(backup, list, bytes);
    }
    if (fresh) {
        if (release) goto done;
        claim = WhAlloc(NonPagedPool, sizeof(*claim));
        if (!claim) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        if (key) {
            status = ObReferenceObjectByPointer(key, 0, NULL, KernelMode);
            if (!NT_SUCCESS(status)) {
                WhFree(claim);
                goto done;
            }
        }
        status = createOwner(&claim->Owner);
        if (!NT_SUCCESS(status)) {
            if (key) ObDereferenceObject(key);
            WhFree(claim);
            goto done;
        }
        claim->Driver = driver;
        claim->Device = key;
        claim->Assignment = assignment;
        claim->Resources = NULL;
        claim->DeletePending = FALSE;
        claim->Next = NULL;
    }
    status = WhResReport(report, claim->Owner, list, release ? sizeof(list->Count) : bytes, conflict);
    if (NT_SUCCESS(status) && !release) {
        WhFree(claim->Resources);
        claim->Resources = backup;
        claim->Bytes = bytes;
        backup = NULL;
        if (fresh) insertClaim(link, claim);
    } else if (fresh || (release && NT_SUCCESS(status))) {
        if (!fresh) unlinkClaim(link);
        deleteClaim(claim);
    }
done:
    WhFree(backup);
    KeSetEvent(&claimLock, 0, FALSE);
    return status;
}

/* XP DDK kmarch.chm k104_1wky.htm. DeviceList takes precedence, and
 * Count == 0 releases the corresponding claim. XP SP3 RVA 0xef027
 * selects the driver list when DeviceList is NULL, regardless of DeviceListSize. */
NTSTATUS NTAPI WhReportResourceForDetection(PDRIVER_OBJECT driver, PCM_RESOURCE_LIST driverList,
    ULONG driverSize, PDEVICE_OBJECT device, PCM_RESOURCE_LIST deviceList,
    ULONG deviceSize, PBOOLEAN conflict)
{
    PCM_RESOURCE_LIST list = deviceList ? deviceList : driverList;
    ULONG bytes = deviceList ? deviceSize : driverSize;
    if (!conflict) return STATUS_INVALID_PARAMETER;
    *conflict = FALSE;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (!driver || !WhDriverFromObject(driver)) return STATUS_NOT_SUPPORTED;
    if ((deviceList && (!device || device->DriverObject != driver)) || !WhResValid(list, bytes))
        return STATUS_UNSUCCESSFUL;
    return updateClaim(driver, deviceList ? device : NULL, list, bytes, FALSE, conflict);
}

typedef struct {
    PDRIVER_OBJECT Driver;
    PDEVICE_OBJECT Device;
} WH_ASSIGN_OWNER;

static NTSTATUS admit(PVOID context, PCM_RESOURCE_LIST list, ULONG bytes, PBOOLEAN conflict)
{
    WH_ASSIGN_OWNER *owner = context;
    return updateClaim(owner->Driver, owner->Device, list, bytes, TRUE, conflict);
}

/* XP DDK ntddk.h HalAssignSlotResources. For a hosted PCI function with
 * firmware decode already accepted by the host, claim the raw list before
 * returning it. Touching the BARs of an unknown function would be unsafe. */
NTSTATUS NTAPI WhAssignLegacySlot(PUNICODE_STRING path, PUNICODE_STRING className,
    PDRIVER_OBJECT driver, PDEVICE_OBJECT device, INTERFACE_TYPE type, ULONG bus, ULONG slot,
    PCM_RESOURCE_LIST *allocated)
{
    WH_ASSIGN_OWNER owner;
    WH_NODE *node;
    WH_PDO *pdo;
    PCM_RESOURCE_LIST copy;
    NTSTATUS status = STATUS_NOT_SUPPORTED;
    BOOLEAN held, conflict;
    ULONG bytes;

    if (!path || !allocated || !driver) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (className || !WhDriverFromObject(driver) || !device || device->DriverObject != driver ||
        type != PCIBus || bus > 255 || slot > 255) return STATUS_NOT_SUPPORTED;
    held = WhPnpHeldByMe();
    /* The PnP owner may be waiting for an IRP this caller must complete. */
    if (!held && !WhPnpTryLock()) return STATUS_DEVICE_BUSY;
    node = WhNodeFromDevice(device);
    pdo = node ? node->HostPdo : NULL;
    if (pdo && node->Function == WhDriverFromObject(driver) && pdo->Interface == PCIBus &&
        pdo->Bus == bus && pdo->Slot == (slot & 31) && pdo->Function == (slot >> 5) && pdo->Raw &&
        !node->RemoveComplete && node->State == WH_NODE_STARTED &&
        WhResValid(pdo->Raw, pdo->ResourceBytes) && pdo->Raw->Count) {
        bytes = pdo->ResourceBytes;
        copy = WhAlloc(PagedPool, bytes);
        if (copy) {
            owner.Driver = driver;
            owner.Device = device;
            WhCopy(copy, pdo->Raw, bytes);
            status = WhResReport(admit, &owner, copy, bytes, &conflict);
            if (status == STATUS_SUCCESS) *allocated = copy;
            else WhFree(copy);
        } else status = STATUS_INSUFFICIENT_RESOURCES;
    }
    WhNodeRelease(node);
    if (!held) WhPnpUnlock();
    return status;
}

/* IoAssignResources on NT 3.1. Legacy ISA decodes are supplied by the
 * caller. PCI placement requires authority to program and verify a BAR. */
NTSTATUS NTAPI WhAssignLegacyResources(PUNICODE_STRING path, PUNICODE_STRING className,
    PDRIVER_OBJECT driver, PDEVICE_OBJECT device, PIO_RESOURCE_REQUIREMENTS_LIST requirements,
    PCM_RESOURCE_LIST *allocated)
{
    WH_ASSIGN_OWNER owner;
    PCM_RESOURCE_LIST resources;
    CM_RESOURCE_LIST empty;
    BOOLEAN conflict;
    NTSTATUS status;
    if (!path || (requirements && !allocated)) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (!driver || !WhDriverFromObject(driver) || (device && device->DriverObject != driver) || className)
        return STATUS_NOT_SUPPORTED;
    owner.Driver = driver;
    owner.Device = device;
    if (!requirements) {
        empty.Count = 0;
        status = WhResReport(admit, &owner, &empty, sizeof(empty.Count), &conflict);
        if (status == STATUS_SUCCESS && allocated) *allocated = NULL;
        return status;
    }
    if (requirements->InterfaceType != Isa || requirements->BusNumber != 0) return STATUS_NOT_SUPPORTED;
    resources = WhAlloc(PagedPool, sizeof(*resources) +
        (WH_RES_GROUPS - 1) * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR));
    if (!resources) return STATUS_INSUFFICIENT_RESOURCES;
    status = WhResSelect(requirements, resources, admit, &owner);
    if (status == STATUS_SUCCESS) *allocated = resources;
    else WhFree(resources);
    return status;
}

static BOOLEAN sameResources(const WH_DETECT_CLAIM *claim, PCM_RESOURCE_LIST list, ULONG bytes)
{
    const UCHAR *from = (const UCHAR *)claim->Resources, *to = (const UCHAR *)list;
    ULONG i;
    if (!list || bytes != claim->Bytes) return FALSE;
    for (i = 0; i < bytes; ++i)
        if (from[i] != to[i]) return FALSE;
    return TRUE;
}

/* Exchange the synthetic detection owner for the ordinary native owner.
 * Serialize hosted reporters and restore each relinquished claim on failure. */
NTSTATUS WhReportHostedUsage(PUNICODE_STRING className, PDRIVER_OBJECT driver, PDRIVER_OBJECT real,
    PCM_RESOURCE_LIST driverList, ULONG driverSize, PDEVICE_OBJECT device,
    PCM_RESOURCE_LIST deviceList, ULONG deviceSize, BOOLEAN override, PBOOLEAN conflict)
{
    WH_DETECT_CLAIM **link, *claim, *released[2];
    CM_RESOURCE_LIST empty;
    ULONG count = 0;
    BOOLEAN collision;
    NTSTATUS status;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !driver || !conflict)
        return IoReportResourceUsage(className, real, driverList, driverSize, device,
                                     deviceList, deviceSize, override, conflict);
    status = lockClaims();
    if (status != STATUS_SUCCESS) return status;
    empty.Count = 0;
    for (claim = claims; claim; claim = claim->Next) {
        if (claim->Driver != driver || claim->Assignment ||
            (claim->Device ? claim->Device != device || !deviceList :
             !driverList && !sameResources(claim, deviceList, deviceSize)))
            continue;
        status = WhResReport(report, claim->Owner, &empty, sizeof(empty.Count), &collision);
        if (!NT_SUCCESS(status)) break;
        released[count++] = claim;
    }
    if (NT_SUCCESS(status))
        status = IoReportResourceUsage(className, real, driverList, driverSize, device,
                                       deviceList, deviceSize, override, conflict);
    while (count) {
        claim = released[--count];
        if (NT_SUCCESS(status) && (!*conflict || override)) {
            for (link = &claims; *link != claim; link = &(*link)->Next) ;
            unlinkClaim(link);
            deleteClaim(claim);
        } else if (!NT_SUCCESS(WhResReport(report, claim->Owner, claim->Resources,
                                          claim->Bytes, &collision))) {
            WhLog("host: native detection claim restore failed for %p\n", claim->Owner);
        }
    }
    KeSetEvent(&claimLock, 0, FALSE);
    return status;
}

static VOID releaseDetectionClaims(PDRIVER_OBJECT driver, PDEVICE_OBJECT device, BOOLEAN pending)
{
    WH_DETECT_CLAIM **link, *claim;
    CM_RESOURCE_LIST empty;
    BOOLEAN conflict;
    if (lockClaims() != STATUS_SUCCESS) return;
    empty.Count = 0;
    for (link = &claims; (claim = *link) != NULL;) {
        BOOLEAN selected;
        KIRQL old;
        KeAcquireSpinLock(&WhGlobalLock, &old);
        selected = pending ? claim->DeletePending :
            ((!claim->Driver || claim->Driver == driver) &&
             (!claim->Driver || !device || claim->Device == device));
        if (selected) claim->DeletePending = FALSE;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (selected) {
            PDEVICE_OBJECT owned = claim->Device;
            if (NT_SUCCESS(WhResReport(report, claim->Owner, &empty, sizeof(empty.Count), &conflict))) {
                unlinkClaim(link);
                deleteClaim(claim);
                continue;
            }
            /* Do not reuse a stale owner's identity. Retry release on
             * the next cleanup and keep the native owner valid until then. */
            KeAcquireSpinLock(&WhGlobalLock, &old);
            claim->Device = NULL;
            claim->Driver = NULL;
            KeReleaseSpinLock(&WhGlobalLock, old);
            if (owned) ObDereferenceObject(owned);
            WhLog("host: native detection claim release failed for %p\n", claim->Owner);
        }
        link = &claim->Next;
    }
    KeSetEvent(&claimLock, 0, FALSE);
}

static VOID NTAPI releaseWorker(PVOID unused)
{
    WH_DETECT_CLAIM *claim;
    KIRQL old;
    (void)unused;
    for (;;) {
        releaseDetectionClaims(NULL, NULL, TRUE);
        KeAcquireSpinLock(&WhGlobalLock, &old);
        for (claim = claims; claim && !claim->DeletePending; claim = claim->Next) ;
        if (!claim) releaseQueued = FALSE;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (!claim) return;
    }
}

VOID WhReleaseDetectionClaims(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    WH_DETECT_CLAIM *claim;
    BOOLEAN queue = FALSE;
    KIRQL old;
    KIRQL irql = KeGetCurrentIrql();
    if (!driver || irql > APC_LEVEL) return;
    if (irql == PASSIVE_LEVEL) {
        releaseDetectionClaims(driver, device, FALSE);
        return;
    }
    /* Claim records already pin their devices. Mark them without
     * allocating or waiting at APC_LEVEL. */
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (claim = claims; claim; claim = claim->Next) {
        if (claim->Driver != driver || (device && claim->Device != device)) continue;
        claim->DeletePending = TRUE;
        if (!releaseQueued) {
            releaseQueued = queue = TRUE;
            ExInitializeWorkItem(&releaseWork, releaseWorker, NULL);
        }
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (queue) ExQueueWorkItem(&releaseWork, DelayedWorkQueue);
}
