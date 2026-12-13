/* Shutdown registration held by an explicitly loaded resident WKW120 driver.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdmshutdown.h"

static WK_SHUTDOWN W120ShutdownState;
static KEVENT W120ShutdownEvent;
static KSPIN_LOCK W120ShutdownLock;
static volatile BOOLEAN W120ShutdownReady;

static PVOID shutdownAllocate(SIZE_T size)
{ return ExAllocatePoolWithTag(NonPagedPool, size, WK_W120_TAG); }
static VOID shutdownFree(PVOID p) { ExFreePool(p); }
static ULONG shutdownLock(VOID) { return KfAcquireSpinLock(&W120ShutdownLock); }
static VOID shutdownUnlock(ULONG old) { KfReleaseSpinLock(&W120ShutdownLock, (KIRQL)old); }
static VOID shutdownReference(PVOID p) { ObfReferenceObject(p); }
static VOID shutdownDereference(PVOID p) { ObfDereferenceObject(p); }
static ULONGLONG shutdownNow(VOID) { return KeQueryInterruptTime(); }
static VOID shutdownSignal(VOID) { KeSetEvent(&W120ShutdownEvent, IO_NO_INCREMENT, FALSE); }
static VOID shutdownWait(ULONG count, PVOID *objects, PLARGE_INTEGER timeout)
{
    KWAIT_BLOCK blocks[WK_SHUTDOWN_GROUP_MAX];
    KeWaitForMultipleObjects(count, objects, WaitAll, Executive, KernelMode, FALSE, timeout, blocks);
}
static BOOLEAN shutdownEnded(PVOID thread)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return KeWaitForSingleObject(thread, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS;
}
static VOID shutdownLog(PVOID thread)
{ DbgPrint("WKW120: shutdown thread %p did not end\n", thread); }
static const WK_SHUTDOWN_OPS W120ShutdownOps = {
    shutdownAllocate, shutdownFree, shutdownLock, shutdownUnlock,
    shutdownReference, shutdownDereference, shutdownNow, shutdownSignal,
    shutdownWait, shutdownEnded, shutdownLog
};

NTSTATUS NTAPI W120_PoRequestShutdownEvent(PVOID *event)
{
    NTSTATUS status;
    if (event) *event = NULL;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (!W120ShutdownReady) return STATUS_NOT_SUPPORTED;
    status = WkShutdownRequest(&W120ShutdownState, &W120ShutdownOps, KeGetCurrentThread());
    if (status == STATUS_INSUFFICIENT_RESOURCES) return STATUS_NO_MEMORY;
    if (NT_SUCCESS(status) && event) *event = &W120ShutdownEvent;
    return status;
}

static NTSTATUS NTAPI W120ShutdownDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    /* Early IoRegisterShutdownNotification runs before filesystem flush.
     * The I/O manager delivers IRP_MJ_SHUTDOWN at <= APC_LEVEL. */
    WkShutdownBegin(&W120ShutdownState, &W120ShutdownOps, KeGetCurrentThread(), WK_SHUTDOWN_GROUP_MAX);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IofCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS W120RegisterShutdown(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT device;
    PDRIVER_DISPATCH previous;
    NTSTATUS status;
    ULONG old;
    /* The adopted import library and the VXDLDR path have no owned
     * DRIVER_OBJECT. Only the service entry can acquire permanent dispatch
     * ownership. The unnamed device is never opened or attached. */
    KeInitializeSpinLock(&W120ShutdownLock);
    KeInitializeEvent(&W120ShutdownEvent, NotificationEvent, FALSE);
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    previous = driver->MajorFunction[IRP_MJ_SHUTDOWN];
    driver->MajorFunction[IRP_MJ_SHUTDOWN] = W120ShutdownDispatch;
    status = IoRegisterShutdownNotification(device);
    if (!NT_SUCCESS(status)) {
        driver->MajorFunction[IRP_MJ_SHUTDOWN] = previous;
        IoDeleteDevice(device);
        return status;
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    old = shutdownLock();
    W120ShutdownReady = TRUE;
    shutdownUnlock(old);
    return STATUS_SUCCESS;
}
