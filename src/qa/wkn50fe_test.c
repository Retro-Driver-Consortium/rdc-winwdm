/* First Edition control-device and dispatch tests over fake NTKERN.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkn50fe_host.h"

NTSTATUS WkN50RegisterDevice(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link,
    PDRIVER_DISPATCH *dispatch, PDEVICE_OBJECT *device, PVOID *handle);
NTSTATUS WkN50DeregisterDevice(PVOID handle);
ULONG WkN50BufferLength(PMDL buffer);
ULONG WkN50GetVersion(void);
VOID WkN50QueryBufferSafe(PMDL buffer, PVOID *address, unsigned *length, unsigned priority);
VOID WkN50InitializeString(PUNICODE_STRING destination, PUCHAR source);
ULONG WkN50InitializeScatterGatherDma(PVOID adapter, BOOLEAN wide, ULONG maximum);
typedef struct { USHORT LockState; KIRQL OldIrql; } TEST_LOCK_STATE;
VOID WkN50InitializeReadWriteLock(PVOID lock);
VOID WkN50AcquireReadWriteLock(PVOID lock, BOOLEAN write, TEST_LOCK_STATE *state);
VOID WkN50ReleaseReadWriteLock(PVOID lock, TEST_LOCK_STATE *state);
ULONG WkN50SetMiniportSecondary(PVOID miniport, PVOID primary);
ULONG WkN50RemoveMiniport(PVOID miniport);
long WkN50Initialize(void);
VOID WkN50ProcessorCounts(PULONG idle, PULONG combined, PULONG index);
ULONG WkN50InstanceName(PUNICODE_STRING name, PVOID adapter);
VOID WkN50CopySendInfo(WKN_PACKET *destination, WKN_PACKET *source);

VOID WkN50AssociateMiniport(PVOID driver, PVOID protocol);
VOID WkN50ReEnumerateBindings(PVOID protocol);
VOID WkN50SetProtocolFilter(int *status, PVOID binding,
    int (*receive)(PVOID, PVOID, PVOID, unsigned, PVOID, unsigned, unsigned),
    int (*receivePacket)(PVOID, WKN_PACKET *), int medium,
    unsigned offset, unsigned size, PUCHAR pattern);
WKN_PACKET *WkN50GetReceivedPacket(PVOID binding, PVOID context);
int WkN50AssignInstanceName(PVOID vc, PUNICODE_STRING baseName, PUNICODE_STRING vcName);

static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static unsigned sharedInitialized, kernelInitialized;
static MDL mdl;
static unsigned allocated, created, linked, completed, unloaded;
static PVOID unloadDeregister;
static NTSTATUS createError, linkError, unlinkError;
static int failPool;
static WCHAR oldAlias;

void Wk51KernelInitialize(void)
{
    ++kernelInitialized;
}

long WkN51Initialize(void)
{
    CHECK(kernelInitialized == sharedInitialized + 1);
    ++sharedInitialized;
    return 0;
}

VOID NdisQueryBuffer(PMDL buffer, PVOID *address, unsigned *length)
{
    CHECK(buffer == &mdl);
    *address = &mdl;
    *length = 53;
}

static unsigned strings, failString;
ULONG NdisAllocateMemoryWithTag(PVOID *address, unsigned length, ULONG tag)
{
    CHECK(tag == 0x30356b57UL);
    *address = failString ? NULL : malloc(length);
    if (!*address) return 0xc000009aUL;
    ++strings;
    return 0;
}

static ULONG uptime;
/* One processor: the level the lock forms raise to and restore. */
static KIRQL irql;
static DEVICE_OBJECT instancePdo;
static const WCHAR description[] = { 'N', 'e', 't', 0 };
static unsigned opens, closes, queries, properties, keyMode;
static int adapter, registry;

VOID NdisGetSystemUpTime(PULONG now) { *now = uptime; }

NTSTATUS IoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG selector, ACCESS_MASK access, PHANDLE key)
{
    CHECK(device == &instancePdo && selector == PLUGPLAY_REGKEY_DRIVER && access == KEY_QUERY_VALUE);
    if (keyMode == 2) return STATUS_INVALID_PARAMETER;
    ++opens;
    *key = &registry;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG capacity, PULONG returned)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    CHECK(key == &registry && kind == KeyValuePartialInformation);
    CHECK(name->Length == 10 * sizeof(WCHAR) && name->Buffer[0] == 'D' && name->Buffer[9] == 'c');
    CHECK(capacity >= FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(description));
    ++queries;
    if (keyMode == 3) return STATUS_INVALID_PARAMETER;
    value->Type = keyMode == 4 ? 0 : REG_SZ;
    value->DataLength = sizeof(description) - (keyMode == 5);
    *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(description);
    if (keyMode == 6) *returned -= sizeof(description);
    if (keyMode == 7) value->DataLength = sizeof(WCHAR);
    if (keyMode == 8) {
        value->DataLength -= sizeof(WCHAR);
        *returned -= sizeof(WCHAR);
        memset(value->Data, 'X', sizeof(description));
        memcpy(value->Data, description, value->DataLength);
    } else {
        memcpy(value->Data, description, sizeof(description));
    }
    if (keyMode == 7) value->Data[0] = 0;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    CHECK(key == &registry);
    ++closes;
    return STATUS_SUCCESS;
}

static void coverageCases(void)
{
    UNICODE_STRING name;
    ULONG idle = 1, combined = 2, index = 3;
    uptime = 0xffffffffUL;
    WkN50ProcessorCounts(&idle, &combined, &index);
    CHECK(idle == uptime && combined == uptime && !index);
    uptime = 0;
    WkN50ProcessorCounts(NULL, &combined, NULL);
    WkN50ProcessorCounts(NULL, NULL, NULL);
    CHECK(!combined && idle == 0xffffffffUL);

    CHECK(!WkN50InstanceName(&name, &adapter));
    CHECK(name.Length == 3 * sizeof(WCHAR) && name.MaximumLength == sizeof(description));
    CHECK(name.Buffer && !memcmp(name.Buffer, description, sizeof(description)));
    free(name.Buffer); --strings;
    for (keyMode = 1; keyMode <= 7; ++keyMode) {
        name.Buffer = (PWSTR)1;
        name.Length = name.MaximumLength = 7;
        CHECK(WkN50InstanceName(&name, &adapter) == (ULONG)STATUS_UNSUCCESSFUL);
        CHECK(!name.Buffer && !name.Length && !name.MaximumLength && !strings);
    }
    keyMode = 8;
    CHECK(!WkN50InstanceName(&name, &adapter));
    CHECK(name.Length == 3 * sizeof(WCHAR) && name.MaximumLength == sizeof(description));
    CHECK(name.Buffer && !memcmp(name.Buffer, description, sizeof(description)));
    free(name.Buffer); --strings;
    CHECK(opens == 7 && opens == closes && queries == closes);
    keyMode = 0;
    failString = 1;
    CHECK(WkN50InstanceName(&name, &adapter) == (ULONG)STATUS_INSUFFICIENT_RESOURCES && !name.Buffer);
    CHECK(opens == 8 && opens == closes);
    failString = 0;
    irql = DISPATCH_LEVEL;
    CHECK(WkN50InstanceName(&name, &adapter) == (ULONG)STATUS_UNSUCCESSFUL && !name.Buffer);
    irql = PASSIVE_LEVEL;
    CHECK(WkN50InstanceName(&name, NULL) == (ULONG)STATUS_UNSUCCESSFUL && !name.Buffer);
    CHECK(WkN50InstanceName(NULL, &adapter) == (ULONG)STATUS_UNSUCCESSFUL);
    CHECK(properties == 10 && !strings);
}

typedef struct {
    WKN_PACKET Packet;
    UCHAR Padding[0x40 - sizeof(WKN_PACKET)];
    WKN_PACKET_OOB Oob;
    PVOID Info[4];
    PVOID Guard[3];
} TEST_PACKET;

typedef struct {
    ULONG Unused[4];
    USHORT Stride;
} TEST_POOL;

static void packetCopyCases(void)
{
    TEST_PACKET source = {0}, destination = {0};
    TEST_POOL sourcePool = {{0}, 0x70}, destinationPool = {{0}, 0x70};
    unsigned i;
    CHECK(FIELD_OFFSET(TEST_PACKET, Info) == 0x60 && FIELD_OFFSET(TEST_PACKET, Guard) == 0x70);
    source.Packet.Private.Pool = &sourcePool;
    destination.Packet.Private.Pool = (PVOID)((ULONG_PTR)&destinationPool | 1);
    source.Packet.Private.NdisPacketFlags = destination.Packet.Private.NdisPacketFlags = 0x80;
    source.Packet.Reserved[1] = destination.Packet.Reserved[1] = 0x4b41504eUL;
    source.Packet.Private.NdisPacketOobOffset = destination.Packet.Private.NdisPacketOobOffset = 0x40;
    source.Oob.HeaderSize = 99;
    destination.Oob.HeaderSize = 77;
    for (i = 0; i < 4; ++i) source.Info[i] = (void *)(ULONG_PTR)(i + 1);
    for (i = 0; i < 3; ++i) destination.Guard[i] = (void *)(ULONG_PTR)(i + 27);
    WkN50CopySendInfo(&destination.Packet, &source.Packet);
    CHECK(!memcmp(destination.Info, source.Info, sizeof(destination.Info)));
    CHECK(destination.Oob.HeaderSize == 77);
    for (i = 0; i < 3; ++i) CHECK(destination.Guard[i] == (void *)(ULONG_PTR)(i + 27));
    WkN50CopySendInfo(&destination.Packet, &destination.Packet);
    CHECK(!memcmp(destination.Info, source.Info, sizeof(destination.Info)));

    destination.Info[0] = NULL;
    WkN50CopySendInfo(NULL, &source.Packet);
    WkN50CopySendInfo(&destination.Packet, NULL);
    CHECK(!destination.Info[0]);
    sourcePool.Stride = 0x6c;
    WkN50CopySendInfo(&destination.Packet, &source.Packet);
    CHECK(!destination.Info[0]);
    sourcePool.Stride = 0x70;
    destination.Packet.Private.NdisPacketOobOffset = 0xfffc;
    WkN50CopySendInfo(&destination.Packet, &source.Packet);
    CHECK(!destination.Info[0]);
    destination.Packet.Private.NdisPacketOobOffset = 0x40;
    destination.Packet.Private.Pool = (PVOID)1;
    WkN50CopySendInfo(&destination.Packet, &source.Packet);
    CHECK(!destination.Info[0]);
    destination.Packet.Private.Pool = &destinationPool;
    source.Packet.Private.NdisPacketFlags = 0;
    WkN50CopySendInfo(&destination.Packet, &source.Packet);
    CHECK(!destination.Info[0]);
    source.Packet.Private.NdisPacketFlags = 0x80;
    source.Packet.Reserved[1] = 0;
    WkN50CopySendInfo(&destination.Packet, &source.Packet);
    CHECK(!destination.Info[0]);
}

/* NdisInitializeString: widened, terminated, the caller's to free. */
static void stringCases(void)
{
    UNICODE_STRING s;
    UCHAR text[] = "Net \x7f\xe9";
    static UCHAR longText[0x8000];
    unsigned i;
    WkN50InitializeString(&s, text);
    CHECK(strings == 1 && s.Buffer && s.Length == 6 * sizeof(WCHAR) && s.MaximumLength == 7 * sizeof(WCHAR));
    for (i = 0; i <= 6; ++i) CHECK(s.Buffer && s.Buffer[i] == (WCHAR)text[i]);
    free(s.Buffer); --strings;
    WkN50InitializeString(&s, (PUCHAR)"");
    CHECK(strings == 1 && s.Buffer && !s.Length && s.MaximumLength == sizeof(WCHAR) && !s.Buffer[0]);
    free(s.Buffer); --strings;
    s.Buffer = (PWSTR)1; s.Length = s.MaximumLength = 9;
    WkN50InitializeString(&s, NULL);
    CHECK(!s.Buffer && !s.Length && !s.MaximumLength && !strings);
    failString = 1;
    WkN50InitializeString(&s, text);
    CHECK(!s.Buffer && !s.Length && !s.MaximumLength && !strings);
    failString = 0;
    /* 0x7ffe characters and the terminator fill a USHORT count; one more does not fit. */
    memset(longText, 'a', sizeof(longText) - 1);
    WkN50InitializeString(&s, longText);
    CHECK(!s.Buffer && !strings);
    longText[0x7ffe] = 0;
    WkN50InitializeString(&s, longText);
    CHECK(s.Buffer && s.Length == 0xfffc && s.MaximumLength == 0xfffe);
    free(s.Buffer); --strings;
    WkN50InitializeString(NULL, text);
    CHECK(!strings);
}

void KeInitializeMutex(KMUTEX *mutex, ULONG level) { CHECK(!level); mutex->Held = 0; }
NTSTATUS KeWaitForSingleObject(PVOID mutex, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    KMUTEX *lock = mutex;
    CHECK(!lock->Held && reason == Executive && mode == KernelMode && !alertable && !timeout);
    lock->Held = 1;
    return STATUS_SUCCESS;
}
LONG KeReleaseMutex(KMUTEX *mutex, BOOLEAN wait)
{
    CHECK(mutex->Held && !wait);
    mutex->Held = 0;
    return 0;
}
VOID KeInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; }
static PWORK_QUEUE_ITEM queuedWork;
KIRQL KeGetCurrentIrql(VOID) { return irql; }
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(!queuedWork && item && type == DelayedWorkQueue);
    queuedWork = item;
}

static void runQueuedWork(void)
{
    PWORK_QUEUE_ITEM item = queuedWork;
    CHECK(irql == PASSIVE_LEVEL && item);
    queuedWork = NULL;
    if (item) item->WorkerRoutine(item->Parameter);
}
VOID KeRaiseIrql(KIRQL to, PKIRQL old) { CHECK(to >= irql); *old = irql; irql = to; }
VOID KeLowerIrql(KIRQL to) { CHECK(to <= irql); irql = to; }
VOID KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { CHECK(irql == DISPATCH_LEVEL && !*lock); *lock = 1; }
VOID KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { CHECK(irql == DISPATCH_LEVEL && *lock); *lock = 0; }

static PDEVICE_OBJECT propertyPdo, propertyFdo;
static PVOID propertyMiniport;
static unsigned propertyLookups, invalidated, nativePnpCalls;
static ULONG_PTR nativeSawInformation;
static NTSTATUS nativeSawStatus;
VOID NdisMGetDeviceProperty(PVOID miniport, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo,
    PDEVICE_OBJECT *next, PVOID resources, PVOID translated)
{
    if (miniport == &adapter) {
        /* The instance-name tests: the miniport's handle, no other object asked for. */
        CHECK(!fdo && !next && !resources && !translated);
        ++properties;
        if (keyMode != 1) *pdo = &instancePdo;
        return;
    }
    CHECK(irql == PASSIVE_LEVEL);
    CHECK(miniport == propertyMiniport && pdo && fdo && !resources && !translated);
    ++propertyLookups;
    (void)next;
    *pdo = propertyPdo;
    *fdo = propertyFdo;
}
VOID IoInvalidateDeviceState(PDEVICE_OBJECT pdo)
{
    CHECK(irql == PASSIVE_LEVEL && pdo == propertyPdo);
    ++invalidated;
}
static unsigned vendorUnloads;
static void vendorUnload(PDRIVER_OBJECT driver) { CHECK(driver != NULL); ++vendorUnloads; }
static NTSTATUS nativePnp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device && irp);
    ++nativePnpCalls;
    nativeSawInformation = irp->IoStatus.Information;
    nativeSawStatus = irp->IoStatus.Status;
    return 300;
}
VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old) { CHECK(!*lock); *old = 0; *lock = 1; }
VOID KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { CHECK(*lock && !old); *lock = 0; }

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    PVOID block = failPool ? NULL : calloc(1, bytes);
    CHECK(type == NonPagedPool && tag && bytes);
    if (block) ++allocated;
    return block;
}
VOID ExFreePool(PVOID block) { CHECK(block && allocated); --allocated; free(block); }

NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG size, PUNICODE_STRING name,
    ULONG type, ULONG flags, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    CHECK(driver && size && name->Length && type == FILE_DEVICE_NETWORK && !flags && !exclusive);
    if (createError) return createError;
    *device = calloc(1, sizeof(**device) + size);
    if (!*device) abort();
    (*device)->DeviceExtension = *device + 1;
    (*device)->DriverObject = driver;
    (*device)->Flags = DO_DEVICE_INITIALIZING;
    ++created;
    return STATUS_SUCCESS;
}
VOID IoDeleteDevice(PDEVICE_OBJECT device)
{
    CHECK(created && device);
    --created;
    free(device);
}
NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING alias, PUNICODE_STRING name)
{
    CHECK(alias->Length == sizeof(WCHAR) && alias->Buffer[0] == 'L' && name->Length);
    if (linkError) return linkError;
    oldAlias = alias->Buffer[0];
    ++linked;
    return STATUS_SUCCESS;
}
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING alias)
{
    CHECK(linked && alias->Length == sizeof(WCHAR) && alias->Buffer[0] == oldAlias);
    if (unlinkError) return unlinkError;
    --linked;
    return STATUS_SUCCESS;
}
VOID IofCompleteRequest(PIRP irp, CCHAR boost)
{
    CHECK(irp->IoStatus.Status == STATUS_INVALID_DEVICE_REQUEST && !irp->IoStatus.Information && !boost);
    ++completed;
}

static NTSTATUS nativeRequest(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device && irp);
    return 100;
}
static NTSTATUS controlRequest(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device && irp && !(device->Flags & DO_DEVICE_INITIALIZING));
    return 200;
}

static void nativeUnload(PDRIVER_OBJECT driver)
{
    CHECK(driver->DriverUnload != nativeUnload);
    ++unloaded;
    if (unloadDeregister) {
        CHECK(!WkN50DeregisterDevice(unloadDeregister));
        CHECK(driver->DriverUnload != nativeUnload);
        if (failures) exit(1);
    }
}

static void bindingCases(void)
{
    int status[] = { 0x11111111, 0x22222222, 0x33333333 };
    WCHAR text[] = { 'v', 'c' };
    UNICODE_STRING name = { sizeof(text), sizeof(text), text };
    PVOID opaque = (PVOID)1;
    unsigned before = allocated, beforeStrings = strings;

    WkN50SetProtocolFilter(&status[1], opaque, NULL, NULL, -1, 5, 8, opaque);
    CHECK(status[0] == 0x11111111 && status[1] == (int)0xc00000bbUL && status[2] == 0x33333333);
    WkN50AssociateMiniport(&status[0], &status[2]);
    WkN50AssociateMiniport(opaque, opaque);
    WkN50ReEnumerateBindings(&status[0]);
    WkN50ReEnumerateBindings(opaque);
    CHECK(status[0] == 0x11111111 && status[1] == (int)0xc00000bbUL && status[2] == 0x33333333);
    CHECK(!WkN50GetReceivedPacket(opaque, opaque));
    CHECK(WkN50AssignInstanceName(opaque, (PUNICODE_STRING)opaque, &name) == (int)0xc000009aUL);
    CHECK(WkN50AssignInstanceName(opaque, &name, NULL) == (int)0xc000009aUL);
    CHECK(name.Buffer == text && name.Length == sizeof(text) && name.MaximumLength == sizeof(text));
    CHECK(text[0] == 'v' && text[1] == 'c' && allocated == before && strings == beforeStrings);
}

int main(void)
{
    DRIVER_OBJECT driver = {0}, unrelated = {0};
    DEVICE_OBJECT adapter = {0};
    PDRIVER_OBJECT wrapper = &driver, secondWrapper = &unrelated;
    PDRIVER_DISPATCH table[IRP_MJ_MAXIMUM_FUNCTION + 1] = {0}, fetched;
    PDEVICE_OBJECT first, second, third;
    PVOID firstHandle, secondHandle, thirdHandle;
    WCHAR nm[] = {'D'}, ln[] = {'L'};
    UNICODE_STRING name = {sizeof(nm), sizeof(nm), nm};
    UNICODE_STRING alias = {sizeof(ln), sizeof(ln), ln};
    IO_STACK_LOCATION stack = {0};
    IRP irp = {0};

    CHECK(!WkN50Initialize());
    CHECK(sharedInitialized == 1 && kernelInitialized == 1);
    CHECK(WkN50GetVersion() == 0x00050000UL);
    /* The native query and the NT MDL field deliberately disagree. */
    mdl.ByteCount = 7;
    CHECK(WkN50BufferLength(&mdl) == 53);
    {
        PVOID va = NULL;
        unsigned len = 0;
        WkN50QueryBufferSafe(&mdl, &va, &len, 32);
        CHECK(va == &mdl && len == 53);
        len = 0;
        WkN50QueryBufferSafe(&mdl, NULL, &len, 16);
        CHECK(len == 53);
        va = NULL;
        WkN50QueryBufferSafe(&mdl, &va, NULL, 16);
        CHECK(va == &mdl);
        WkN50QueryBufferSafe(&mdl, NULL, NULL, 16);
    }
    stringCases();
    bindingCases();
    coverageCases();
    packetCopyCases();
    /* Second Edition's own answer, whatever the arguments (question 1050). */
    CHECK(WkN50InitializeScatterGatherDma(NULL, FALSE, 0) == 0xC00000BBUL);
    CHECK(WkN50InitializeScatterGatherDma(&wrapper, FALSE, 0x600) == 0xC00000BBUL);
    CHECK(WkN50InitializeScatterGatherDma(&wrapper, TRUE, 0xFFFFFFFFUL) == 0xC00000BBUL);
    CHECK(!allocated && !created && !linked);
    CHECK(WkN50RegisterDevice(&wrapper, &name, NULL, table, &first, &firstHandle) ==
          STATUS_INVALID_DEVICE_STATE);
    CHECK(!first && !firstHandle && !allocated && !created);
    driver.DriverUnload = unrelated.DriverUnload = nativeUnload;
    CHECK(WkN50RegisterDevice(&wrapper, &name, NULL, table, &first, &firstHandle) ==
          STATUS_INVALID_DEVICE_STATE);
    CHECK(!first && !firstHandle && !allocated && !created);
    driver.MajorFunction[IRP_MJ_CREATE] = nativeRequest;
    unrelated.MajorFunction[IRP_MJ_CREATE] = nativeRequest;
    driver.MajorFunction[IRP_MJ_POWER] = nativeRequest;
    driver.MajorFunction[IRP_MJ_PNP] = nativeRequest;
    table[IRP_MJ_CREATE] = controlRequest;
    adapter.DriverObject = &driver;
    irp.Current = &stack;

    failPool = 1;
    CHECK(WkN50RegisterDevice(&wrapper, &name, &alias, table, &first, &firstHandle) ==
          STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!first && !firstHandle && !allocated && !created && !linked);
    failPool = 0;
    createError = STATUS_OBJECT_NAME_COLLISION;
    CHECK(WkN50RegisterDevice(&wrapper, &name, &alias, table, &first, &firstHandle) == createError);
    CHECK(!first && !firstHandle && !allocated && !created && !linked);
    createError = 0;
    linkError = STATUS_OBJECT_NAME_COLLISION;
    CHECK(WkN50RegisterDevice(&wrapper, &name, &alias, table, &first, &firstHandle) == linkError);
    CHECK(!first && !firstHandle && !allocated && !created && !linked);
    CHECK(driver.MajorFunction[IRP_MJ_CREATE] == nativeRequest);
    CHECK(driver.DriverUnload == nativeUnload);
    linkError = 0;
    if (failures) return 1;

    CHECK(!WkN50RegisterDevice(&wrapper, &name, &alias, table, &first, &firstHandle));
    CHECK(first && firstHandle == first && allocated == 1 && created == 1 && linked == 1);
    CHECK(!(first->Flags & DO_DEVICE_INITIALIZING));
    CHECK(driver.MajorFunction[IRP_MJ_POWER] == nativeRequest);
    CHECK(driver.MajorFunction[IRP_MJ_PNP] == nativeRequest);
    CHECK(!WkN50RegisterDevice(&wrapper, &name, NULL, table, &second, &secondHandle));
    CHECK(!WkN50RegisterDevice(&secondWrapper, &name, NULL, table, &third, &thirdHandle));
    CHECK(second && third && allocated == 2 && created == 3 && linked == 1);
    if (failures) return 1;

    ln[0] = 'X';
    table[IRP_MJ_CREATE] = NULL;
    fetched = driver.MajorFunction[IRP_MJ_CREATE];
    CHECK(fetched(first, &irp) == 200);
    CHECK(fetched(&adapter, &irp) == 100);
    CHECK(unrelated.MajorFunction[IRP_MJ_CREATE](third, &irp) == 200);
    stack.MajorFunction = IRP_MJ_CLEANUP;
    irp.IoStatus.Information = 99;
    CHECK(driver.MajorFunction[IRP_MJ_CLEANUP](first, &irp) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(completed == 1);
    stack.MajorFunction = IRP_MJ_CREATE;

    CHECK(WkN50DeregisterDevice(&adapter) == STATUS_INVALID_PARAMETER);
    unlinkError = STATUS_UNSUCCESSFUL;
    CHECK(WkN50DeregisterDevice(firstHandle) == unlinkError);
    CHECK(allocated == 2 && created == 3 && linked == 1);
    unlinkError = 0;
    CHECK(!WkN50DeregisterDevice(firstHandle));
    CHECK(allocated == 2 && created == 2 && !linked);
    CHECK(fetched(second, &irp) == 200);
    CHECK(!WkN50DeregisterDevice(secondHandle));
    CHECK(driver.MajorFunction[IRP_MJ_CREATE] == nativeRequest);
    CHECK(fetched(&adapter, &irp) == 100);
    CHECK(!WkN50DeregisterDevice(thirdHandle));
    CHECK(unrelated.MajorFunction[IRP_MJ_CREATE] == nativeRequest);
    CHECK(driver.DriverUnload == nativeUnload && unrelated.DriverUnload == nativeUnload);
    CHECK(!allocated && !created && !linked && !unloaded);

    ln[0] = 'L';
    table[IRP_MJ_CREATE] = controlRequest;
    CHECK(!WkN50RegisterDevice(&wrapper, &name, &alias, table, &first, &firstHandle));
    CHECK(!WkN50RegisterDevice(&wrapper, &name, NULL, table, &second, &secondHandle));
    CHECK(!WkN50RegisterDevice(&secondWrapper, &name, NULL, table, &third, &thirdHandle));
    if (failures) return 1;
    unlinkError = STATUS_UNSUCCESSFUL;
    CHECK(WkN50DeregisterDevice(firstHandle) == unlinkError);
    unlinkError = 0;
    unloadDeregister = secondHandle;
    driver.DriverUnload(&driver);
    CHECK(unloaded == 1 && allocated == 1 && created == 1 && !linked);
    CHECK(driver.DriverUnload == nativeUnload && driver.MajorFunction[IRP_MJ_CREATE] == nativeRequest);
    CHECK(unrelated.MajorFunction[IRP_MJ_CREATE](third, &irp) == 200);
    unloadDeregister = thirdHandle;
    unrelated.DriverUnload(&unrelated);
    CHECK(unloaded == 2 && !allocated && !created && !linked);
    CHECK(unrelated.DriverUnload == nativeUnload && unrelated.MajorFunction[IRP_MJ_CREATE] == nativeRequest);

    driver.DriverUnload = NULL;
    CHECK(!WkN50RegisterDevice(&wrapper, &name, &alias, table, &first, &firstHandle));
    CHECK(driver.DriverUnload && allocated == 1 && created == 1 && linked == 1);
    if (failures) return 1;
    driver.DriverUnload(&driver);
    CHECK(unloaded == 2 && !allocated && !created && !linked);
    CHECK(!driver.DriverUnload && driver.MajorFunction[IRP_MJ_CREATE] == nativeRequest);

    /* The reader-writer lock trio over the DDK's 528-byte NDIS_RW_LOCK (question 1052). */
    {
        UCHAR lock[16 + 32 * 16 + 8];
        TEST_LOCK_STATE outer, inner, writer;
        unsigned k, dirty = 0;
        memset(lock, 0xAA, sizeof(lock));
        WkN50InitializeReadWriteLock(lock);
        for (k = 0; k < 528; ++k) dirty |= lock[k];
        CHECK(!dirty && lock[528] == 0xAA && irql == PASSIVE_LEVEL);
        WkN50AcquireReadWriteLock(lock, FALSE, &outer);
        CHECK(irql == DISPATCH_LEVEL && outer.OldIrql == PASSIVE_LEVEL && outer.LockState == 1);
        CHECK(*(unsigned int *)(lock + 16) == 1 && !*(PVOID *)(lock + sizeof(KSPIN_LOCK)) && !*(KSPIN_LOCK *)lock);
        WkN50AcquireReadWriteLock(lock, FALSE, &inner);
        CHECK(irql == DISPATCH_LEVEL && inner.OldIrql == DISPATCH_LEVEL && *(unsigned int *)(lock + 16) == 2);
        WkN50ReleaseReadWriteLock(lock, &inner);
        CHECK(irql == DISPATCH_LEVEL && *(unsigned int *)(lock + 16) == 1 && !inner.LockState);
        WkN50ReleaseReadWriteLock(lock, &outer);
        CHECK(irql == PASSIVE_LEVEL && !*(unsigned int *)(lock + 16));
        WkN50AcquireReadWriteLock(lock, TRUE, &writer);
        CHECK(irql == DISPATCH_LEVEL && writer.LockState == 2 && *(PVOID *)(lock + sizeof(KSPIN_LOCK)) &&
              !*(unsigned int *)(lock + 16));
        WkN50ReleaseReadWriteLock(lock, &writer);
        CHECK(irql == PASSIVE_LEVEL && !*(PVOID *)(lock + sizeof(KSPIN_LOCK)) && !*(KSPIN_LOCK *)lock);
        /* From a DPC: the level the caller had is kept. */
        irql = DISPATCH_LEVEL;
        WkN50AcquireReadWriteLock(lock, TRUE, &writer);
        CHECK(writer.OldIrql == DISPATCH_LEVEL);
        WkN50ReleaseReadWriteLock(lock, &writer);
        CHECK(irql == DISPATCH_LEVEL);
        irql = PASSIVE_LEVEL;
    }

    /* NdisMSetMiniportSecondary: no bundle on this system (question 1054). */
    CHECK(WkN50SetMiniportSecondary(NULL, &driver) == 0xC0000001UL);
    CHECK(WkN50SetMiniportSecondary(&driver, NULL) == 0xC0000001UL);
    CHECK(WkN50SetMiniportSecondary(&driver, &driver) == 0xC0000001UL);
    CHECK(WkN50SetMiniportSecondary(&driver, &unrelated) == 0xC00000BBUL);
    CHECK(!allocated);

    /* NdisMRemoveMiniport: the PDO invalidated and the query answered failed (question 1053). */
    {
        DRIVER_OBJECT miniDriver = {0};
        DEVICE_OBJECT pdo = {0}, fdo = {0}, sibling = {0};
        IO_STACK_LOCATION pnpStack = {0};
        IRP pnpIrp = {0};
        PDRIVER_DISPATCH savedPnp;
        unsigned lookups;
        int miniport;
        pnpIrp.Current = &pnpStack;
        pnpStack.MajorFunction = IRP_MJ_PNP;
        fdo.DriverObject = sibling.DriverObject = &miniDriver;
        miniDriver.MajorFunction[IRP_MJ_PNP] = nativePnp;
        miniDriver.DriverUnload = vendorUnload;
        propertyMiniport = &miniport;

        CHECK(WkN50RemoveMiniport(NULL) == 0xC0000001UL);
        CHECK(WkN50RemoveMiniport(&miniport) == 0xC0000001UL);   /* no PDO given */
        propertyPdo = &pdo;
        CHECK(WkN50RemoveMiniport(&miniport) == 0xC0000001UL);   /* no FDO given */
        propertyFdo = &fdo;
        failPool = 1;
        CHECK(WkN50RemoveMiniport(&miniport) == 0xC000009AUL);
        failPool = 0;
        CHECK(!allocated && !invalidated && miniDriver.MajorFunction[IRP_MJ_PNP] == nativePnp);

        lookups = propertyLookups;
        irql = DISPATCH_LEVEL;
        failPool = 1;
        CHECK(WkN50RemoveMiniport(&miniport) == 0xC000009AUL);
        CHECK(!queuedWork && !allocated && propertyLookups == lookups && !invalidated);
        failPool = 0;
        CHECK(WkN50RemoveMiniport(&miniport) == 0);
        CHECK(queuedWork && allocated == 1 && propertyLookups == lookups && !invalidated);
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP] == nativePnp);
        irql = PASSIVE_LEVEL;
        runQueuedWork();
        savedPnp = miniDriver.MajorFunction[IRP_MJ_PNP];
        CHECK(!queuedWork && propertyLookups == lookups + 1 && invalidated == 1);
        CHECK(allocated == 2 && savedPnp != nativePnp);
        CHECK(WkN50RemoveMiniport(&miniport) == 0);
        CHECK(invalidated == 2 && allocated == 2);

        failPool = 1;
        CHECK(WkN50RemoveMiniport(&miniport) == 0);
        CHECK(invalidated == 3 && allocated == 2);
        propertyFdo = &sibling;
        CHECK(WkN50RemoveMiniport(&miniport) == 0xC000009AUL);
        CHECK(invalidated == 3 && allocated == 2);
        propertyFdo = &fdo;
        failPool = 0;

        pnpStack.MinorFunction = 0x14;   /* IRP_MN_QUERY_PNP_DEVICE_STATE */
        pnpIrp.IoStatus.Status = STATUS_NOT_SUPPORTED;
        pnpIrp.IoStatus.Information = 0x20;
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP](&fdo, &pnpIrp) == 300);
        CHECK(nativePnpCalls == 1 && nativeSawInformation == 0x24 && nativeSawStatus == STATUS_SUCCESS);
        /* Another device of the same driver passes untouched. */
        pnpIrp.IoStatus.Status = STATUS_NOT_SUPPORTED;
        pnpIrp.IoStatus.Information = 0;
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP](&sibling, &pnpIrp) == 300);
        CHECK(nativePnpCalls == 2 && !nativeSawInformation && nativeSawStatus == STATUS_NOT_SUPPORTED);
        pnpStack.MinorFunction = IRP_MN_START_DEVICE;
        CHECK(savedPnp(&fdo, &pnpIrp) == 300 && nativePnpCalls == 3);
        CHECK(!allocated && miniDriver.MajorFunction[IRP_MJ_PNP] == nativePnp &&
              miniDriver.DriverUnload == vendorUnload);

        /* An IRP can enter the old wrapper after the last mark restores dispatch. */
        pnpStack.MinorFunction = 0x14;
        CHECK(savedPnp(&fdo, &pnpIrp) == 300 && nativePnpCalls == 4);
        CHECK(!nativeSawInformation && nativeSawStatus == STATUS_NOT_SUPPORTED);

        CHECK(WkN50RemoveMiniport(&miniport) == 0 && allocated == 2);
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP](&fdo, &pnpIrp) == 300);
        CHECK(nativePnpCalls == 5 && nativeSawInformation == 4 && nativeSawStatus == STATUS_SUCCESS);

        pnpStack.MinorFunction = IRP_MN_REMOVE_DEVICE;
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP](&fdo, &pnpIrp) == 300 && nativePnpCalls == 6);
        CHECK(!allocated && miniDriver.MajorFunction[IRP_MJ_PNP] == nativePnp);

        CHECK(miniDriver.DriverUnload == vendorUnload);

        /* A saved dispatch that points back to the wrapper uses the live entry. */
        miniDriver.MajorFunction[IRP_MJ_PNP] = savedPnp;
        CHECK(WkN50RemoveMiniport(&miniport) == 0 && allocated == 2);
        miniDriver.MajorFunction[IRP_MJ_PNP] = nativePnp;
        CHECK(savedPnp(&fdo, &pnpIrp) == 300 && nativePnpCalls == 7);
        CHECK(!allocated && miniDriver.DriverUnload == vendorUnload);

        /* A NULL saved dispatch also uses the live entry. */
        miniDriver.MajorFunction[IRP_MJ_PNP] = NULL;
        CHECK(WkN50RemoveMiniport(&miniport) == 0 && allocated == 2);
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP] == savedPnp);
        miniDriver.MajorFunction[IRP_MJ_PNP] = nativePnp;
        CHECK(savedPnp(&fdo, &pnpIrp) == 300 && nativePnpCalls == 8);
        CHECK(!allocated && miniDriver.DriverUnload == vendorUnload);

        /* Removed without an IRP the wrapper sees: the unload drops the marks. */
        CHECK(WkN50RemoveMiniport(&miniport) == 0 && allocated == 2);
        propertyFdo = &sibling;
        CHECK(WkN50RemoveMiniport(&miniport) == 0 && allocated == 3);
        CHECK(miniDriver.DriverUnload != vendorUnload && miniDriver.MajorFunction[IRP_MJ_PNP] != nativePnp);
        pnpStack.MinorFunction = IRP_MN_START_DEVICE;
        CHECK(savedPnp(&fdo, &pnpIrp) == 300 && allocated == 2);
        CHECK(miniDriver.MajorFunction[IRP_MJ_PNP] == savedPnp);
        pnpStack.MinorFunction = 0x14;
        pnpIrp.IoStatus.Status = STATUS_NOT_SUPPORTED;
        pnpIrp.IoStatus.Information = 0;
        CHECK(savedPnp(&fdo, &pnpIrp) == 300 && !nativeSawInformation);
        CHECK(savedPnp(&sibling, &pnpIrp) == 300 && nativeSawInformation == 4);
        miniDriver.DriverUnload(&miniDriver);
        CHECK(vendorUnloads == 1 && !allocated && miniDriver.DriverUnload == vendorUnload &&
              miniDriver.MajorFunction[IRP_MJ_PNP] == nativePnp);

        /* Beside a control device registered first: either hook may go first,
         * and the driver's own unload entry runs once. */
        {
            PDRIVER_OBJECT miniWrapper = &miniDriver;
            PDEVICE_OBJECT control;
            PVOID controlHandle;
            miniDriver.MajorFunction[IRP_MJ_CREATE] = nativeRequest;
            CHECK(!WkN50RegisterDevice(&miniWrapper, &name, NULL, table, &control, &controlHandle));
            CHECK(miniDriver.DriverUnload != vendorUnload);
            propertyFdo = &fdo;
            CHECK(WkN50RemoveMiniport(&miniport) == 0);
            CHECK(!WkN50DeregisterDevice(controlHandle));
            CHECK(miniDriver.DriverUnload != vendorUnload);
            miniDriver.DriverUnload(&miniDriver);
            CHECK(vendorUnloads == 2 && !allocated && !created && miniDriver.DriverUnload == vendorUnload);

            /* The removal first, the control device after, the removal's IRP last. */
            CHECK(WkN50RemoveMiniport(&miniport) == 0);
            CHECK(!WkN50RegisterDevice(&miniWrapper, &name, NULL, table, &control, &controlHandle));
            pnpStack.MinorFunction = IRP_MN_REMOVE_DEVICE;
            CHECK(miniDriver.MajorFunction[IRP_MJ_PNP](&fdo, &pnpIrp) == 300);
            CHECK(miniDriver.MajorFunction[IRP_MJ_PNP] == nativePnp && allocated == 1);
            CHECK(!WkN50DeregisterDevice(controlHandle));
            CHECK(miniDriver.DriverUnload == vendorUnload && !allocated && !created);
            miniDriver.MajorFunction[IRP_MJ_CREATE] = NULL;
        }
    }
    printf("wkn50fe: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
