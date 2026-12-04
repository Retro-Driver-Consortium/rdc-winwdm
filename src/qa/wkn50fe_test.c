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
long WkN50Initialize(void);

static unsigned checks, failures;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

static unsigned sharedInitialized;
static MDL mdl;
static unsigned allocated, created, linked, completed, unloaded;
static PVOID unloadDeregister;
static NTSTATUS createError, linkError, unlinkError;
static int failPool;
static WCHAR oldAlias;

long WkN51Initialize(void)
{
    ++sharedInitialized;
    return 0;
}

VOID NdisQueryBuffer(PMDL buffer, PVOID *address, unsigned *length)
{
    CHECK(buffer == &mdl);
    *address = &mdl;
    *length = 53;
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
    CHECK(sharedInitialized == 1);
    CHECK(WkN50GetVersion() == 0x00050000UL);
    /* The native query and the NT MDL field deliberately disagree. */
    mdl.ByteCount = 7;
    CHECK(WkN50BufferLength(&mdl) == 53);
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
    printf("wkn50fe: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
