/* Exercise the hosted NT detection shim against a competing native owner.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <ntddk.h>

#define WINWDM_HOST_H
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bb)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184)
#define FILE_DEVICE_UNKNOWN 0x22
#define PagedPool 1
#define NonPagedPool 0
#define DelayedWorkQueue 1
#define IO_RESOURCE_PREFERRED 0x01
#define IO_RESOURCE_DEFAULT 0x02
#define IO_RESOURCE_ALTERNATIVE 0x08

static DRIVER_OBJECT hosted[2], host;
static PDRIVER_OBJECT WhHostDriver = &host;
static KSPIN_LOCK WhGlobalLock;
static KIRQL irql;
static ULONG owners, references, reports;
static BOOLEAN signaled, noPool, failReport, failRelease, statusConflict;
static ULONG nameCollisions, lastSerial;
static NTSTATUS waitStatus;
typedef struct {
    ULONG Bus, Slot, Function, ResourceBytes;
    INTERFACE_TYPE Interface;
    PCM_RESOURCE_LIST Raw;
} WH_PDO;
typedef struct {
    WH_PDO *HostPdo;
    PVOID Function;
    ULONG State;
    BOOLEAN RemoveComplete;
} WH_NODE;
#define WH_NODE_STARTED 1
static WH_NODE node;
static PDEVICE_OBJECT nodeDevice;
static BOOLEAN pnpHeld, pnpBusy;
static BOOLEAN WhPnpHeldByMe(void) { return pnpHeld; }
static BOOLEAN WhPnpTryLock(void)
{
    assert(!pnpHeld);
    if (pnpBusy) return FALSE;
    return pnpHeld = TRUE;
}
static void WhPnpUnlock(void) { assert(pnpHeld); pnpHeld = FALSE; }
static WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device)
{
    assert(pnpHeld);
    return device == nodeDevice ? &node : NULL;
}
static void WhNodeRelease(WH_NODE *item) { assert(pnpHeld && (!item || item == &node)); }
static void WhCopy(PVOID dst, const VOID *src, SIZE_T bytes) { memcpy(dst, src, bytes); }

typedef struct {
    DEVICE_OBJECT Object;
    ULONG Claim;
    UCHAR Share;
} TEST_OWNER;
static TEST_OWNER *active[4];

static WORK_QUEUE_ITEM *queued;
static BOOLEAN failUsage;

static void ExInitializeWorkItem(WORK_QUEUE_ITEM *item, PWORKER_THREAD_ROUTINE worker, PVOID param)
{
    item->WorkerRoutine = worker;
    item->Parameter = param;
}

static void ExQueueWorkItem(WORK_QUEUE_ITEM *item, int type)
{
    assert(type == DelayedWorkQueue && !queued);
    queued = item;
}

static void KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old) { (void)lock; *old = irql; }
static void KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { (void)lock; irql = old; }
static void KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    (void)event;
    assert(type == SynchronizationEvent);
    signaled = state;
}
static NTSTATUS KeWaitForSingleObject(PVOID event, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    (void)event;
    assert(reason == Executive && mode == KernelMode && !alertable && !timeout && signaled);
    if (waitStatus != STATUS_SUCCESS) return waitStatus;
    signaled = FALSE;
    return STATUS_SUCCESS;
}
static void KeSetEvent(PKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    (void)event;
    assert(!increment && !wait && !signaled);
    signaled = TRUE;
}
static KIRQL KeGetCurrentIrql(void) { return irql; }
static PVOID WhDriverFromObject(PDRIVER_OBJECT driver)
{
    return driver == &hosted[0] || driver == &hosted[1] ? driver : NULL;
}
static PVOID WhAlloc(int pool, SIZE_T bytes) { assert(pool == PagedPool || pool == NonPagedPool); return noPool ? NULL : malloc(bytes); }
static void WhFree(PVOID memory) { free(memory); }
static void WhLog(const char *format, ...) { (void)format; }
static NTSTATUS ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode)
{
    assert(object && !access && !type && mode == KernelMode);
    ++references;
    return STATUS_SUCCESS;
}
static void ObDereferenceObject(PVOID object) { assert(object && references); --references; }
static void WhWcsCopy(PWSTR out, const wchar_t *text, SIZE_T count)
{
    while (--count && *text) *out++ = (WCHAR)*text++;
    *out = 0;
}
static void WhWcsAppendHex(PWSTR out, ULONG value, int digits, SIZE_T count)
{
    assert(out && value == lastSerial + 1 && digits == 8 && count == 32);
    lastSerial = value;
}
static void RtlInitUnicodeString(PUNICODE_STRING name, PWSTR text) { name->Buffer = text; }

static NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extra, PUNICODE_STRING name, ULONG type,
    ULONG flags, BOOLEAN exclusive, PDEVICE_OBJECT *result)
{
    ULONG i;
    TEST_OWNER *owner;
    assert(driver == WhHostDriver && !extra && name->Buffer[0] == '\\' && type == FILE_DEVICE_UNKNOWN &&
        !flags && !exclusive);
    if (nameCollisions) {
        --nameCollisions;
        return STATUS_OBJECT_NAME_COLLISION;
    }
    for (i = 0; i < 4 && active[i]; ++i) ;
    assert(i < 4);
    owner = calloc(1, sizeof(*owner));
    assert(owner);
    active[i] = owner;
    ++owners;
    *result = &owner->Object;
    return STATUS_SUCCESS;
}

static void IoDeleteDevice(PDEVICE_OBJECT device)
{
    ULONG i;
    for (i = 0; i < 4 && (PVOID)active[i] != device; ++i) ;
    assert(i < 4 && active[i] && !active[i]->Claim);
    free(active[i]);
    active[i] = NULL;
    --owners;
}

static NTSTATUS IoReportResourceUsage(PUNICODE_STRING className, PDRIVER_OBJECT driver,
    PCM_RESOURCE_LIST driverList, ULONG driverBytes, PDEVICE_OBJECT device, PCM_RESOURCE_LIST list,
    ULONG bytes, BOOLEAN override, PBOOLEAN conflict)
{
    TEST_OWNER *owner = (TEST_OWNER *)device;
    const CM_PARTIAL_RESOURCE_DESCRIPTOR *d;
    ULONG i, claim;
    if (driver == &hosted[0]) {
        assert(!className && !signaled);
        assert((!device && !list && driverList && driverBytes) ||
               (device && list && bytes && !driverList && !driverBytes));
        if (failUsage) return STATUS_INSUFFICIENT_RESOURCES;
        *conflict = FALSE;
        if (!list) list = driverList;
        claim = list->List[0].PartialResourceList.PartialDescriptors->u.Port.Start.LowPart;
        for (i = 0; i < 4; ++i)
            if (active[i] && active[i]->Claim == claim) *conflict = TRUE;
        return STATUS_SUCCESS;
    }
    d = list->List[0].PartialResourceList.PartialDescriptors;
    assert(!className && driver == WhHostDriver && !driverList && !driverBytes && !override && !signaled);
    ++reports;
    if (failReport || (!list->Count && failRelease)) return STATUS_INSUFFICIENT_RESOURCES;
    if (!list->Count) {
        assert(bytes == sizeof(list->Count));
        owner->Claim = 0;
        return STATUS_SUCCESS;
    }
    assert(bytes == offsetof(CM_RESOURCE_LIST, List) +
        offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors) +
        list->List[0].PartialResourceList.Count * sizeof(*d) && d->Type == CmResourceTypePort);
    claim = d->u.Port.Start.LowPart;
    if (claim == 0x3f8) *conflict = TRUE; /* A foreign native owner of COM1. */
    for (i = 0; i < 4; ++i) {
        if (active[i] && active[i] != owner && active[i]->Claim == claim &&
            (active[i]->Share != CmResourceShareShared || d->ShareDisposition != CmResourceShareShared))
            *conflict = TRUE;
    }
    if (*conflict) {
        if (statusConflict) {
            *conflict = FALSE;
            return STATUS_CONFLICTING_ADDRESSES;
        }
        return STATUS_SUCCESS;
    }
    owner->Claim = claim;
    owner->Share = d->ShareDisposition;
    return STATUS_SUCCESS;
}

#include "../host/hresassign.c"

static void selector(void)
{
    union {
        IO_RESOURCE_REQUIREMENTS_LIST Aligned;
        UCHAR Bytes[offsetof(IO_RESOURCE_REQUIREMENTS_LIST, List) + 2 * offsetof(IO_RESOURCE_LIST, Descriptors) +
            4 * sizeof(IO_RESOURCE_DESCRIPTOR)];
    } input = {0};
    PIO_RESOURCE_REQUIREMENTS_LIST req = &input.Aligned;
    IO_RESOURCE_LIST *first = req->List, *second;
    IO_RESOURCE_DESCRIPTOR *d = first->Descriptors;
    PCM_RESOURCE_LIST assigned = NULL;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR irq;
    UNICODE_STRING path = {0};
    ULONG oldReports = reports;

    req->ListSize = sizeof(input.Bytes);
    req->InterfaceType = Isa;
    req->AlternativeLists = 2;
    first->Version = first->Revision = 1;
    first->Count = 1;
    d->Type = CmResourceTypePort;
    d->u.Port.Length = d->u.Port.Alignment = 8;
    d->u.Port.MinimumAddress.LowPart = 0x3f8;
    d->u.Port.MaximumAddress.LowPart = 0x3ff;
    second = (IO_RESOURCE_LIST *)(d + 1);
    second->Version = second->Revision = 1;
    second->Count = 3;
    d = second->Descriptors;
    d[0] = first->Descriptors[0];
    d[0].Option = IO_RESOURCE_PREFERRED;
    d[0].u.Port.MinimumAddress.LowPart = 0x3f4;
    d[1] = d[0];
    d[1].Option = IO_RESOURCE_ALTERNATIVE;
    d[1].u.Port.MinimumAddress.LowPart = 0x2f1;
    d[1].u.Port.MaximumAddress.LowPart = 0x2ff;
    d[2].Type = CmResourceTypeInterrupt;
    d[2].u.Interrupt.MinimumVector = 3;
    d[2].u.Interrupt.MaximumVector = 4;
    assert(WhAssignLegacyResources(&path, NULL, &hosted[0], NULL, req, &assigned) == STATUS_SUCCESS);
    assert(assigned && owners == 1 && active[0]->Claim == 0x2f8 && reports == oldReports + 4);
    irq = (PCM_PARTIAL_RESOURCE_DESCRIPTOR)((PUCHAR)assigned + offsetof(CM_RESOURCE_LIST, List) +
        offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors) + sizeof(*irq));
    assert(assigned->List[0].PartialResourceList.Count == 2 && irq->u.Interrupt.Vector == 3);
    free(assigned);
    assigned = NULL;
    --req->ListSize;
    assert(WhAssignLegacyResources(&path, NULL, &hosted[0], NULL, req, &assigned) == STATUS_INVALID_PARAMETER);
    ++req->ListSize;
    req->BusNumber = 1;
    assert(WhAssignLegacyResources(&path, NULL, &hosted[0], NULL, req, &assigned) == STATUS_NOT_SUPPORTED);
    assert(!assigned && owners == 1 && active[0]->Claim == 0x2f8);
    assert(WhAssignLegacyResources(&path, NULL, &hosted[0], NULL, NULL, &assigned) == STATUS_SUCCESS);
    assert(!assigned && !owners);
    assert(WhAssignLegacyResources(&path, NULL, &hosted[0], NULL, NULL, NULL) == STATUS_SUCCESS);
    assert(!owners);
}

static NTSTATUS cappedAdmission(PVOID context, PCM_RESOURCE_LIST list, ULONG bytes,
    PBOOLEAN conflict)
{
    ULONG *attempts = context;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d = list->List[0].PartialResourceList.PartialDescriptors;
    assert(bytes && list->List[0].PartialResourceList.Count == 1);
    ++*attempts;
    *conflict = d->u.Port.Start.LowPart != 0x2000;
    return STATUS_SUCCESS;
}

static void selectorCap(void)
{
    union {
        IO_RESOURCE_REQUIREMENTS_LIST Aligned;
        UCHAR Bytes[offsetof(IO_RESOURCE_REQUIREMENTS_LIST, List) +
            2 * (offsetof(IO_RESOURCE_LIST, Descriptors) + sizeof(IO_RESOURCE_DESCRIPTOR))];
    } input = {0};
    IO_RESOURCE_REQUIREMENTS_LIST *req = &input.Aligned;
    IO_RESOURCE_LIST *first = req->List, *second;
    IO_RESOURCE_DESCRIPTOR *d = first->Descriptors;
    CM_RESOURCE_LIST assigned;
    ULONG attempts = 0;

    req->ListSize = sizeof(input.Bytes);
    req->InterfaceType = Isa;
    req->AlternativeLists = 2;
    first->Version = first->Revision = first->Count = 1;
    d->Type = CmResourceTypePort;
    d->u.Port.Length = d->u.Port.Alignment = 1;
    d->u.Port.MaximumAddress.LowPart = WH_RES_TRIES + 1;
    second = (IO_RESOURCE_LIST *)(d + 1);
    second->Version = second->Revision = second->Count = 1;
    second->Descriptors[0] = *d;
    second->Descriptors[0].u.Port.MinimumAddress.LowPart = 0x2000;
    second->Descriptors[0].u.Port.MaximumAddress.LowPart = 0x2000;
    assert(WhResSelect(req, &assigned, cappedAdmission, &attempts) == STATUS_SUCCESS);
    assert(attempts == WH_RES_TRIES + 1);
    req->AlternativeLists = 1;
    attempts = 0;
    assert(WhResSelect(req, &assigned, cappedAdmission, &attempts) == STATUS_INSUFFICIENT_RESOURCES);
    assert(attempts == WH_RES_TRIES);
}

static void slotAssignment(void)
{
    WH_PDO pdo = {0};
    CM_RESOURCE_LIST raw = {0};
    PCM_RESOURCE_LIST assigned = NULL;
    DEVICE_OBJECT device = {0};
    UNICODE_STRING path = {0};
    device.DriverObject = &hosted[0];
    nodeDevice = &device;
    node.Function = device.DriverObject;
    node.HostPdo = &pdo;
    node.State = WH_NODE_STARTED;
    pdo.Bus = 2;
    pdo.Slot = 1;
    pdo.Function = 3;
    pdo.Interface = PCIBus;
    pdo.ResourceBytes = sizeof(raw);
    pdo.Raw = &raw;
    raw.Count = 1;
    raw.List[0].InterfaceType = PCIBus;
    raw.List[0].BusNumber = 2;
    raw.List[0].PartialResourceList.Count = 1;
    raw.List[0].PartialResourceList.PartialDescriptors->Type = CmResourceTypePort;
    raw.List[0].PartialResourceList.PartialDescriptors->u.Port.Start.LowPart = 0x2f8;
#define SLOT(bus, slot, driver, device) \
    WhAssignLegacySlot(&path, NULL, (driver), (device), PCIBus, (bus), (slot), &assigned)
    assert(SLOT(3, 97, &hosted[0], &device) == STATUS_NOT_SUPPORTED);
    assert(SLOT(2, 98, &hosted[0], &device) == STATUS_NOT_SUPPORTED);
    assert(SLOT(2, 97, &hosted[1], &device) == STATUS_NOT_SUPPORTED);
    assert(SLOT(2, 97, &hosted[0], NULL) == STATUS_NOT_SUPPORTED);
    node.RemoveComplete = TRUE;
    assert(SLOT(2, 97, &hosted[0], &device) == STATUS_NOT_SUPPORTED);
    node.RemoveComplete = FALSE;
    assert(!assigned && !owners && !pnpHeld);
    failReport = TRUE;
    assert(SLOT(2, 97, &hosted[0], &device) == STATUS_INSUFFICIENT_RESOURCES && !owners);
    failReport = FALSE;
    pnpBusy = TRUE;
    assert(SLOT(2, 97, &hosted[0], &device) == STATUS_DEVICE_BUSY && !assigned);
    pnpBusy = FALSE;
    assert(WhPnpTryLock());
    assert(SLOT(2, 97, &hosted[0], &device) == STATUS_SUCCESS && pnpHeld);
    WhPnpUnlock();
    assert(assigned && assigned != &raw && !memcmp(assigned, &raw, sizeof(raw)) && owners == 1);
    free(assigned);
    WhReleaseDetectionClaims(&hosted[0], &device);
    assert(!owners && !references);
#undef SLOT
}

int main(void)
{
    CM_RESOURCE_LIST list = {0}, bad = {0}, empty = {0};
    CM_PARTIAL_RESOURCE_DESCRIPTOR *d = list.List[0].PartialResourceList.PartialDescriptors;
    DEVICE_OBJECT dev = {0};
    BOOLEAN conflict = TRUE;
    ULONG n;
    dev.DriverObject = &hosted[0];
    list.Count = 1;
    list.List[0].PartialResourceList.Count = 1;
    d->Type = CmResourceTypePort;
    d->u.Port.Start.LowPart = 0x2f8;
    d->ShareDisposition = CmResourceShareDeviceExclusive;
    bad.Count = 0xffffffffUL;

#define CLAIM(driver) WhReportResourceForDetection(driver, &list, sizeof(list), NULL, NULL, 0, &conflict)
#define RELEASE(driver) WhReportResourceForDetection(driver, &empty, sizeof(empty.Count), NULL, NULL, 0, &conflict)
    assert(WhReportResourceForDetection(&host, NULL, 0, NULL, NULL, 0, NULL) == STATUS_INVALID_PARAMETER);
    assert(CLAIM(&host) == STATUS_NOT_SUPPORTED && !conflict);
    irql = DISPATCH_LEVEL;
    assert(CLAIM(&hosted[0]) == STATUS_INVALID_DEVICE_STATE);
    irql = PASSIVE_LEVEL;
    assert(WhReportResourceForDetection(&hosted[0], &bad, sizeof(bad), NULL, NULL, 0, &conflict) == STATUS_UNSUCCESSFUL);
    bad = list;
    bad.List[0].PartialResourceList.Count = 2;
    assert(!WhResValid(&bad, sizeof(bad)));
    bad = list;
    bad.List[0].PartialResourceList.PartialDescriptors[0].Type = CmResourceTypeDeviceSpecific;
    bad.List[0].PartialResourceList.PartialDescriptors[0].u.DeviceSpecificData.DataSize = 1;
    assert(!WhResValid(&bad, sizeof(bad)));
    assert(!WhResValid(&empty, 0));
    assert(WhReportResourceForDetection(&hosted[1], &bad, sizeof(bad), &dev, &list,
        sizeof(list), &conflict) == STATUS_UNSUCCESSFUL);
    assert(RELEASE(&hosted[0]) == STATUS_SUCCESS && !reports && !owners);
    waitStatus = STATUS_TIMEOUT;
    assert(CLAIM(&hosted[0]) == STATUS_TIMEOUT && !owners);
    waitStatus = STATUS_SUCCESS;
    noPool = TRUE;
    assert(CLAIM(&hosted[0]) == STATUS_INSUFFICIENT_RESOURCES && !owners);
    noPool = FALSE;
    nameCollisions = 32;
    assert(CLAIM(&hosted[0]) == STATUS_OBJECT_NAME_COLLISION && !owners && !nameCollisions);
    failReport = TRUE;
    assert(CLAIM(&hosted[0]) == STATUS_INSUFFICIENT_RESOURCES && !conflict && !owners);
    failReport = FALSE;
    d->u.Port.Start.LowPart = 0x3f8;
    assert(CLAIM(&hosted[0]) == STATUS_CONFLICTING_ADDRESSES && conflict && !owners);
    d->u.Port.Start.LowPart = 0x2f8;
    nameCollisions = 1;
    assert(CLAIM(&hosted[0]) == STATUS_SUCCESS && !conflict && owners == 1 && !nameCollisions);
    statusConflict = TRUE;
    assert(CLAIM(&hosted[1]) == STATUS_CONFLICTING_ADDRESSES && conflict && owners == 1);
    d->u.Port.Start.LowPart = 0x3f8;
    assert(CLAIM(&hosted[0]) == STATUS_CONFLICTING_ADDRESSES && conflict && active[0]->Claim == 0x2f8);
    d->u.Port.Start.LowPart = 0x278;
    d->ShareDisposition = CmResourceShareShared;
    assert(CLAIM(&hosted[0]) == STATUS_SUCCESS && active[0]->Claim == 0x278 && owners == 1);
    assert(CLAIM(&hosted[1]) == STATUS_SUCCESS && owners == 2);
    assert(WhReportResourceForDetection(&hosted[0], &bad, sizeof(bad), &dev, &list,
        sizeof(list), &conflict) == STATUS_SUCCESS && owners == 3 && references == 1);
    n = reports;
    irql = APC_LEVEL;
    WhReleaseDetectionClaims(&hosted[0], &dev);
    assert(queued && owners == 3 && references == 1 && reports == n);
    irql = PASSIVE_LEVEL;
    queued->WorkerRoutine(queued->Parameter);
    queued = NULL;
    assert(owners == 2 && !references && reports == n + 1);
    assert(RELEASE(&hosted[0]) == STATUS_SUCCESS && owners == 1);
    failRelease = TRUE;
    assert(RELEASE(&hosted[1]) == STATUS_INSUFFICIENT_RESOURCES && owners == 1);
    WhReleaseDetectionClaims(&hosted[1], NULL);
    assert(owners == 1 && claims && !claims->Driver);
    failRelease = FALSE;
    WhReleaseDetectionClaims(&hosted[0], NULL);
    assert(!owners && !references && !claims && signaled);
    d->ShareDisposition = CmResourceShareDeviceExclusive;
    assert(CLAIM(&hosted[0]) == STATUS_SUCCESS && owners == 1);
    failUsage = TRUE;
    assert(WhReportHostedUsage(NULL, &hosted[0], &hosted[0], &list, sizeof(list), NULL,
        NULL, 0, FALSE, &conflict) == STATUS_INSUFFICIENT_RESOURCES);
    assert(owners == 1 && active[0]->Claim == d->u.Port.Start.LowPart);
    failUsage = FALSE;
    assert(WhReportHostedUsage(NULL, &hosted[0], &hosted[0], &list, sizeof(list), NULL,
        NULL, 0, FALSE, &conflict) == STATUS_SUCCESS && !conflict && !owners);
    assert(CLAIM(&hosted[0]) == STATUS_SUCCESS && owners == 1);
    assert(WhReportHostedUsage(NULL, &hosted[0], &hosted[0], NULL, 0, &dev,
        &list, sizeof(list), FALSE, &conflict) == STATUS_SUCCESS && !conflict && !owners);
    selector();
    selectorCap();
    slotAssignment();
    puts("hresassign_test: native conflicts, sharing, replacement, alternatives and owner release passed");
    return 0;
}
