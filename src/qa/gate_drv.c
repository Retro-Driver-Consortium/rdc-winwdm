/* WKGATE.SYS - the test driver of the gateway's guest readings (design record
 * 0029, sections 3.9 and 5). Hosted by WINWDM.386's second stage on a root
 * devnode, it makes a device with the link \DosDevices\WKGATE0 and an
 * interface of class WKGATE_CLASS with the reference string "pin", and
 * answers four buffered or direct controls that GATETEST.EXE sends through
 * \\.\WDMKIT:
 *   WKGATE_ECHO   (buffered) the device's name, the IRP's RequestorMode, the
 *                 FileName of the open and the input, as text;
 *   WKGATE_FILL   (out-direct) the second buffer filled with 'G' for the
 *                 count the input gives (a ULONG), Information that count;
 *   WKGATE_TIMER  (buffered) completed from a timer after the milliseconds
 *                 the input gives (a ULONG);
 *   WKGATE_HOLD   (buffered) held until it is cancelled or its file is
 *                 cleaned up.
 * Every line it logs goes to the debug port through DbgPrint.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#ifdef _MSC_VER
/* The 2000 DDK's IoSetCancelRoutine calls the kernel's InterlockedExchange,
 * which MinGW's DDK has inline: wkcc.h's exchange, as the GCC image has it
 * (design record 0028, section 4.4). */
#include "../kernel/wkcc.h"
#undef IoSetCancelRoutine
#define IoSetCancelRoutine(irp, routine) ((PDRIVER_CANCEL)WK_XCHG_PTR(&(irp)->CancelRoutine, (routine)))
#endif

#define WKGATE_ECHO  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C0, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKGATE_FILL  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C1, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#define WKGATE_TIMER CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C2, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKGATE_HOLD  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C3, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* {6C2E7A31-4D0B-4F57-9A3E-57474B474154} */
static const GUID WKGATE_CLASS = { 0x6c2e7a31, 0x4d0b, 0x4f57, { 0x9a, 0x3e, 0x57, 0x47, 0x4b, 0x47, 0x41, 0x54 } };

#define HELD 8

typedef struct {
    PDEVICE_OBJECT Lower;
    UNICODE_STRING Interface;
    BOOLEAN Linked;
    PIRP Held[HELD];
    PIRP Timed;
    KTIMER Timer;
    KDPC Dpc;
} EXT;

static NTSTATUS finish(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static ULONG put(char *out, ULONG at, ULONG size, const char *text)
{
    while (*text && at + 1 < size) out[at++] = *text++;
    out[at < size ? at : size - 1] = 0;
    return at;
}

static VOID NTAPI timerDone(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    EXT *e = context;
    PIRP irp = e->Timed;
    (void)dpc; (void)a1; (void)a2;
    e->Timed = NULL;
    if (irp) {
        DbgPrint("WKGATE: timer control completed\n");
        finish(irp, STATUS_SUCCESS, 0);
    }
}

static VOID NTAPI cancelHeld(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    ULONG i;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    for (i = 0; i < HELD; ++i) if (e->Held[i] == irp) e->Held[i] = NULL;
    DbgPrint("WKGATE: held control cancelled\n");
    finish(irp, STATUS_CANCELLED, 0);
}

static NTSTATUS control(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    ULONG in = s->Parameters.DeviceIoControl.InputBufferLength;
    ULONG out = s->Parameters.DeviceIoControl.OutputBufferLength;
    PCHAR buffer = irp->AssociatedIrp.SystemBuffer;
    ULONG value = 0, i, at;
    char text[160];
    if (in >= sizeof(ULONG) && buffer) value = *(PULONG)buffer;
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case WKGATE_ECHO: {
        UNICODE_STRING *name = &s->FileObject->FileName;
        at = put(text, 0, sizeof(text), "WKGATE0 mode=");
        at = put(text, at, sizeof(text), irp->RequestorMode == UserMode ? "user" : "kernel");
        at = put(text, at, sizeof(text), " file=");
        for (i = 0; i < (ULONG)name->Length / 2 && at + 1 < sizeof(text); ++i) text[at++] = (char)name->Buffer[i];
        at = put(text, at, sizeof(text), " in=");
        for (i = 0; i < in && at + 1 < sizeof(text); ++i) text[at++] = buffer[i] >= 0x20 && buffer[i] < 0x7f ? buffer[i] : '.';
        text[at++] = 0;
        if (at > out) at = out;
        RtlCopyMemory(buffer, text, at);
        DbgPrint("WKGATE: echo %s\n", text);
        return finish(irp, STATUS_SUCCESS, at);
    }
    case WKGATE_FILL: {
        PUCHAR d;
        if (!irp->MdlAddress) return finish(irp, STATUS_INVALID_PARAMETER, 0);
        d = MmGetSystemAddressForMdl(irp->MdlAddress);
        if (value > out) value = out;
        for (i = 0; i < value; ++i) d[i] = 'G';
        DbgPrint("WKGATE: fill %lu of %lu\n", value, out);
        return finish(irp, STATUS_SUCCESS, value);
    }
    case WKGATE_TIMER: {
        LARGE_INTEGER due;
        if (e->Timed) return finish(irp, STATUS_DEVICE_BUSY, 0);
        IoMarkIrpPending(irp);
        e->Timed = irp;
        due.QuadPart = -(LONGLONG)value * 10000;
        KeSetTimer(&e->Timer, due, &e->Dpc);
        DbgPrint("WKGATE: timer control pending %lu ms\n", value);
        return STATUS_PENDING;
    }
    case WKGATE_HOLD: {
        KIRQL old;
        for (i = 0; i < HELD && e->Held[i]; ++i) ;
        if (i == HELD) return finish(irp, STATUS_DEVICE_BUSY, 0);
        IoMarkIrpPending(irp);
        IoAcquireCancelSpinLock(&old);
        e->Held[i] = irp;
        IoSetCancelRoutine(irp, cancelHeld);
        IoReleaseCancelSpinLock(old);
        DbgPrint("WKGATE: control held\n");
        return STATUS_PENDING;
    }
    }
    return finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    ULONG i;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE:
        DbgPrint("WKGATE: create, mode %s, file name length %u\n", irp->RequestorMode == UserMode ? "user" : "kernel",
            s->FileObject->FileName.Length / 2);
        return finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLEANUP:
        /* What the file still holds is ended, as NT drivers do. */
        for (i = 0; i < HELD; ++i) {
            PIRP held = e->Held[i];
            KIRQL old;
            if (!held || IoGetCurrentIrpStackLocation(held)->FileObject != s->FileObject) continue;
            IoAcquireCancelSpinLock(&old);
            if (!IoSetCancelRoutine(held, NULL)) {
                IoReleaseCancelSpinLock(old);
                continue;                       /* its cancel routine owns it */
            }
            e->Held[i] = NULL;
            IoReleaseCancelSpinLock(old);
            DbgPrint("WKGATE: held control ended at cleanup\n");
            finish(held, STATUS_CANCELLED, 0);
        }
        DbgPrint("WKGATE: cleanup\n");
        return finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLOSE:
        DbgPrint("WKGATE: close\n");
        return finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_DEVICE_CONTROL:
        return control(device, irp);
    }
    return finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    UNICODE_STRING link;
    NTSTATUS status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &done, TRUE, TRUE, TRUE);
        if (IoCallDriver(e->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status) && e->Interface.Buffer) IoSetDeviceInterfaceState(&e->Interface, TRUE);
        DbgPrint("WKGATE: started %08lx\n", status);
        return finish(irp, status, 0);
    }
    case IRP_MN_REMOVE_DEVICE:
        if (e->Interface.Buffer) {
            IoSetDeviceInterfaceState(&e->Interface, FALSE);
            RtlFreeUnicodeString(&e->Interface);
        }
        if (e->Linked) {
            RtlInitUnicodeString(&link, L"\\DosDevices\\WKGATE0");
            IoDeleteSymbolicLink(&link);
        }
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(e->Lower, irp);
        IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
        DbgPrint("WKGATE: removed\n");
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    UNICODE_STRING name, link, reference;
    PDEVICE_OBJECT device;
    EXT *e;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WkGate0");
    status = IoCreateDevice(driver, sizeof(EXT), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    RtlZeroMemory(e, sizeof(*e));
    KeInitializeTimer(&e->Timer);
    KeInitializeDpc(&e->Dpc, timerDone, e);
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKGATE0");
    e->Linked = NT_SUCCESS(IoCreateSymbolicLink(&link, &name));
    RtlInitUnicodeString(&reference, L"pin");
    if (!NT_SUCCESS(IoRegisterDeviceInterface(pdo, &WKGATE_CLASS, &reference, &e->Interface)))
        e->Interface.Buffer = NULL;
    device->Flags |= DO_BUFFERED_IO;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WKGATE: device added, link %s, interface %s\n", e->Linked ? "made" : "refused",
        e->Interface.Buffer ? "registered" : "refused");
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
