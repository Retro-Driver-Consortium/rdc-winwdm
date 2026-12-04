/* Read the native verify referral with live device objects and a private IRP.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern PVOID (NTAPI *_imp__KeGetCurrentThread)(VOID);
extern PDEVICE_OBJECT (NTAPI *_imp__IoGetDeviceToVerify)(PVOID);
extern VOID (NTAPI *_imp__IoSetDeviceToVerify)(PVOID, PDEVICE_OBJECT);
extern VOID (NTAPI *_imp__IoSetHardErrorOrVerifyDevice)(PIRP, PDEVICE_OBJECT);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PDEVICE_OBJECT first = NULL, second = NULL, saved;
    PIRP irp = NULL;
    PVOID thread = _imp__KeGetCurrentThread();
    ULONG failures = 0;
    (void)registry;
    if (!NT_SUCCESS(IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &first)) ||
        !NT_SUCCESS(IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &second)) ||
        !(irp = IoAllocateIrp(1, FALSE))) {
        ++failures;
    } else {
        saved = _imp__IoGetDeviceToVerify(thread);
        irp->Tail.Overlay.Thread = (PETHREAD)thread;
        irp->IoStatus.Status = STATUS_VERIFY_REQUIRED;
        irp->IoStatus.Information = 0;
        _imp__IoSetHardErrorOrVerifyDevice(irp, first);
        if (_imp__IoGetDeviceToVerify(thread) != first) ++failures;
        _imp__IoSetHardErrorOrVerifyDevice(irp, second);
        if (_imp__IoGetDeviceToVerify(thread) != second) ++failures;
        _imp__IoSetDeviceToVerify(thread, NULL);
        if (_imp__IoGetDeviceToVerify(thread) != NULL) ++failures;
        _imp__IoSetDeviceToVerify(thread, saved);
        irp->Tail.Overlay.Thread = NULL;
        if (irp->IoStatus.Status != STATUS_VERIFY_REQUIRED || irp->IoStatus.Information)
            ++failures;
    }
    if (irp) IoFreeIrp(irp);
    if (second) IoDeleteDevice(second);
    if (first) IoDeleteDevice(first);
    DbgPrint("WWXPVDV: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
