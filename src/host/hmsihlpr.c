/* The host's MSI4HLPR and RDC helper devices, design record 0046.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hmsihlpr.h"

typedef char WhMsiProtocolHolds[(sizeof(WK_MSIHLPR_QUERY) == 16 &&
    sizeof(WK_MSIHLPR_REPLY) == 20 && WH_MAX_NAME == 64 &&
    WK_MSIHLPR_IOCTL_QUERY == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8D1, METHOD_BUFFERED, FILE_ANY_ACCESS) &&
    WK_RDCHLPR_IOCTL_QUERY == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_NEITHER, FILE_ANY_ACCESS) &&
    IRP_MJ_CREATE == 0 && IRP_MJ_CLOSE == 2 && IRP_MJ_INTERNAL_DEVICE_CONTROL == 15) ? 1 : -1];
static PDEVICE_OBJECT helper, rdcHelper;

static PVOID resolve(const char *name)
{
    return WhResolveImport("ntoskrnl.exe", name);
}

PVOID NTAPI WhMsiHostedRoutine(PUNICODE_STRING name)
{
    if (!name || !name->Buffer) return NULL;
    return WhMsiHostedLookup(name->Buffer, name->Length, WhResolveHostedRoutine);
}

PVOID NTAPI WhMsiFindRoutine(PUNICODE_STRING name)
{
    /* The loader reader may touch pageable export data. Do not even read
     * the descriptor at an IRQL where a caller might have paged it out. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !name) return NULL;
    return WhMsiLookup(name->Buffer, name->Length, name->MaximumLength, PASSIVE_LEVEL, resolve);
}

NTSTATUS WhMsiDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    unsigned long bytes;
    NTSTATUS status;
    ULONG code = 0, input = 0, output = 0;
    PVOID type3 = NULL;
    if (stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL) {
        code = stack->Parameters.DeviceIoControl.IoControlCode;
        input = stack->Parameters.DeviceIoControl.InputBufferLength;
        output = stack->Parameters.DeviceIoControl.OutputBufferLength;
        type3 = stack->Parameters.DeviceIoControl.Type3InputBuffer;
    }
    if (device == rdcHelper)
        status = (NTSTATUS)WhRdcRequest(stack->MajorFunction, code,
            type3, input, output, irp->RequestorMode == KernelMode,
            (unsigned int)(ULONG_PTR)WhMsiFindRoutine, &bytes);
    else
        status = (NTSTATUS)WhMsiRequest(stack->MajorFunction, code,
            irp->AssociatedIrp.SystemBuffer, input, output, irp->RequestorMode == KernelMode,
            (PVOID)WhMsiFindRoutine, &bytes);
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

BOOLEAN WhMsiDevice(PDEVICE_OBJECT device)
{
    return device && (device == helper || device == rdcHelper);
}

static NTSTATUS createHelper(PDRIVER_OBJECT driver, PCWSTR path,
    const char *label, PDEVICE_OBJECT *device)
{
    UNICODE_STRING name;
    NTSTATUS status;
    RtlInitUnicodeString(&name, path);
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, device);
    if (!NT_SUCCESS(status)) *device = NULL;
    if (WhMsiSkipCreate((unsigned int)status)) {
        WhLog("host: %s already exists; skipping helper device\n", label);
        return STATUS_SUCCESS;
    }
    return status;
}

NTSTATUS WhMsiCreate(PDRIVER_OBJECT driver)
{
    NTSTATUS status = createHelper(driver, WK_MSIHLPR_DEVICE_NAME, "Msi4Hlpr", &helper);
    if (NT_SUCCESS(status))
        status = createHelper(driver, WK_RDCHLPR_DEVICE_NAME, "RdcuHelper", &rdcHelper);
    if (!NT_SUCCESS(status)) WhMsiDelete();
    return status;
}

/* Publish only after the last fallible startup step, so no caller can
 * retain a pointer into an image whose DriverEntry then fails. */
VOID WhMsiReady(VOID)
{
    if (helper) helper->Flags &= ~DO_DEVICE_INITIALIZING;
    if (rdcHelper) rdcHelper->Flags &= ~DO_DEVICE_INITIALIZING;
}

/* Startup rollback only. Clients retain code pointers after closing the
 * helper, so successful startup must keep the host resident. */
VOID WhMsiDelete(VOID)
{
    if (rdcHelper) { IoDeleteDevice(rdcHelper); rdcHelper = NULL; }
    if (helper) { IoDeleteDevice(helper); helper = NULL; }
}
