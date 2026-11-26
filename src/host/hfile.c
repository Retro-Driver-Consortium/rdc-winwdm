/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* NT 3.1 set-file fallback (record 0040, 4.6). A synchronous file's
 * I/O-manager lock is not taken: hosted callers must serialize with any
 * concurrent system calls on that same file object. Rename/link refused. */
#include "host.h"
#include "htree.h"
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, POBJECT_HANDLE_INFORMATION information);
#define WK_FILE_NO_DOS_TIME
#include "../kernel/wdmfile.h"

static NTSTATUS NTAPI setDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}
static NTSTATUS NTAPI setInformation(HANDLE handle, PIO_STATUS_BLOCK iosb, PVOID information,
    ULONG length, FILE_INFORMATION_CLASS kind)
{
    typedef PVOID (NTAPI *CURRENT_THREAD)(VOID);
    CURRENT_THREAD current = (CURRENT_THREAD)WhSystemRoutine("KeGetCurrentThread");
    PFILE_OBJECT file;
    PDEVICE_OBJECT device;
    PIRP irp;
    PIO_STACK_LOCATION next;
    KEVENT done;
    NTSTATUS status;
    ULONG_PTR moved = 0;
    if (!iosb || !information) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    status = ObReferenceObjectByHandle(handle, 0, *IoFileObjectType, KernelMode, (PVOID *)&file, NULL);
    if (!NT_SUCCESS(status)) return status;
    /* A Zw call's previous mode is KernelMode, under which NT 4.0's
     * NtSetInformationFile checks no access of the handle's: none here. */
    status = WkFileSetClass(kind, length, (ACCESS_MASK)~0UL, (BOOLEAN)((file->Flags & FO_SYNCHRONOUS_IO) != 0), FALSE);
    if (NT_SUCCESS(status) && kind == FilePositionInformation) {
        LARGE_INTEGER position = ((FILE_POSITION_INFORMATION *)information)->CurrentByteOffset;
        if (!WkFilePositionValid(position.QuadPart, file->Flags, file->DeviceObject->SectorSize))
            status = STATUS_INVALID_PARAMETER;
        else file->CurrentByteOffset = position;
    } else if (NT_SUCCESS(status)) {
        /* NT 4.0 NTDDK.H 13355, 13812: allocate for the related device's
         * full stack; SET_INFORMATION's buffer is a system buffer. */
        device = IoGetRelatedDeviceObject(file);
        irp = IoAllocateIrp(device->StackSize, FALSE);
        if (!irp) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            irp->AssociatedIrp.SystemBuffer = WhAlloc(NonPagedPool, length);
            if (!irp->AssociatedIrp.SystemBuffer) status = STATUS_INSUFFICIENT_RESOURCES;
            else {
                WhCopy(irp->AssociatedIrp.SystemBuffer, information, length);
                irp->RequestorMode = KernelMode;
                irp->Flags = IRP_BUFFERED_IO | IRP_SYNCHRONOUS_API;
                irp->IoStatus.Status = STATUS_SUCCESS;
                irp->Tail.Overlay.OriginalFileObject = file;
                irp->Tail.Overlay.Thread = current ? current() : NULL;
                next = IoGetNextIrpStackLocation(irp);
                next->MajorFunction = IRP_MJ_SET_INFORMATION;
                next->FileObject = file;
                next->Parameters.SetFile.Length = length;
                next->Parameters.SetFile.FileInformationClass = kind;
                /* As NT's own: the handle given with a disposition. */
                if (kind == FileDispositionInformation) next->Parameters.SetFile.DeleteHandle = handle;
                KeInitializeEvent(&done, NotificationEvent, FALSE);
                IoSetCompletionRoutine(irp, setDone, &done, TRUE, TRUE, TRUE);
                IoCallDriver(device, irp);
                KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
                status = irp->IoStatus.Status;
                moved = irp->IoStatus.Information;
                WhFree(irp->AssociatedIrp.SystemBuffer);
                irp->AssociatedIrp.SystemBuffer = NULL;
            }
            IoFreeIrp(irp);
        }
    }
    ObDereferenceObject(file);
    iosb->Status = status;
    iosb->Information = moved;
    return status;
}
const WH_EXPORT WhFileFallback[] = {
    { "ZwSetInformationFile", (PVOID)setInformation },
    { NULL, NULL }
};
