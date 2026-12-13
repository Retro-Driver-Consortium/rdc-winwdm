/* WWXPHEV: the current thread's hard-error mode and device to verify with
 * no IoSetDeviceToVerify, which Windows 95 does not have (record 0090,
 * section 3.9): the mode's previous value returned, the device set
 * through an IRP that names the thread, an IRP naming none leaving the
 * thread's device alone, and both restored before the probe returns.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern PVOID (NTAPI *_imp__KeGetCurrentThread)(VOID);
extern BOOLEAN (NTAPI *_imp__IoSetThreadHardErrorMode)(BOOLEAN);
extern PDEVICE_OBJECT (NTAPI *_imp__IoGetDeviceToVerify)(PVOID);
extern VOID (NTAPI *_imp__IoSetHardErrorOrVerifyDevice)(PIRP, PDEVICE_OBJECT);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PDEVICE_OBJECT device = NULL, saved;
    PIRP irp = NULL;
    PVOID thread = _imp__KeGetCurrentThread();
    ULONG failures = 0;
    BOOLEAN mode;
    (void)registry;
    mode = _imp__IoSetThreadHardErrorMode(FALSE);
    if (_imp__IoSetThreadHardErrorMode(FALSE)) ++failures;
    if (_imp__IoSetThreadHardErrorMode(TRUE)) ++failures;
    if (!_imp__IoSetThreadHardErrorMode(mode)) ++failures;
    if (!NT_SUCCESS(IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device)) ||
        !(irp = IoAllocateIrp(1, FALSE))) {
        ++failures;
    } else {
        saved = _imp__IoGetDeviceToVerify(thread);
        irp->Tail.Overlay.Thread = NULL;
        _imp__IoSetHardErrorOrVerifyDevice(irp, device);
        if (_imp__IoGetDeviceToVerify(thread) != saved) ++failures;
        irp->Tail.Overlay.Thread = (PETHREAD)thread;
        irp->IoStatus.Status = STATUS_VERIFY_REQUIRED;
        _imp__IoSetHardErrorOrVerifyDevice(irp, device);
        if (_imp__IoGetDeviceToVerify(thread) != device) ++failures;
        _imp__IoSetHardErrorOrVerifyDevice(irp, saved);
        if (_imp__IoGetDeviceToVerify(thread) != saved) ++failures;
        if (irp->IoStatus.Status != STATUS_VERIFY_REQUIRED) ++failures;
        irp->Tail.Overlay.Thread = NULL;
    }
    if (irp) IoFreeIrp(irp);
    if (device) IoDeleteDevice(device);
    DbgPrint("WWXPHEV: failures=%lu mode=%u\r\n", failures, (ULONG)mode);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
