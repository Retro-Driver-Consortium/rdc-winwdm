/* The host's MSI4HLPR device, design record 0046.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hmsihlpr.h"

typedef char WhMsiProtocolHolds[(sizeof(WK_MSIHLPR_QUERY) == 16 &&
    sizeof(WK_MSIHLPR_REPLY) == 20 && WH_MAX_NAME == 64 &&
    WK_MSIHLPR_IOCTL_QUERY == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8D1, METHOD_BUFFERED, FILE_ANY_ACCESS) &&
    IRP_MJ_CREATE == 0 && IRP_MJ_CLOSE == 2 && IRP_MJ_INTERNAL_DEVICE_CONTROL == 15) ? 1 : -1];
static PDEVICE_OBJECT helper;

static PVOID resolve(const char *name)
{
    return WhResolveImport("ntoskrnl.exe", name);
}

PVOID NTAPI WhMsiHostedRoutine(PUNICODE_STRING name)
{
    return WhMsiHostedLookup(name->Buffer, name->Length, resolve);
}

PVOID NTAPI WhMsiFindRoutine(PUNICODE_STRING name)
{
    /* The loader reader may touch pageable export data. Do not even read
     * the descriptor at an IRQL where a caller might have paged it out. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !name) return NULL;
    return WhMsiLookup(name->Buffer, name->Length, name->MaximumLength, PASSIVE_LEVEL, resolve);
}

NTSTATUS WhMsiDispatch(PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    unsigned long bytes;
    NTSTATUS status;
    ULONG code = 0, input = 0, output = 0;
    if (stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL) {
        code = stack->Parameters.DeviceIoControl.IoControlCode;
        input = stack->Parameters.DeviceIoControl.InputBufferLength;
        output = stack->Parameters.DeviceIoControl.OutputBufferLength;
    }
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
    return helper && device == helper;
}

NTSTATUS WhMsiCreate(PDRIVER_OBJECT driver)
{
    UNICODE_STRING name;
    NTSTATUS status;
    RtlInitUnicodeString(&name, WK_MSIHLPR_DEVICE_NAME);
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &helper);
    if (WhMsiSkipCreate((unsigned int)status)) {
        helper = NULL;
        WhLog("host: Msi4Hlpr already exists; skipping helper device\n");
        return STATUS_SUCCESS;
    }
    return status;
}

/* Publish only after the last fallible startup step, so no caller can
 * retain a pointer into an image whose DriverEntry then fails. */
VOID WhMsiReady(VOID)
{
    if (helper) helper->Flags &= ~DO_DEVICE_INITIALIZING;
}

/* Startup rollback only. Clients retain code pointers after closing the
 * helper, so successful startup must keep the host resident. */
VOID WhMsiDelete(VOID)
{
    if (helper) { IoDeleteDevice(helper); helper = NULL; }
}
