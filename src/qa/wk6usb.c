/* Demand-start fixture for import-driven WKS600U selection.
 * Register as a SERVICE_KERNEL_DRIVER with SERVICE_DEMAND_START.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <usb.h>
#include <usbdlib.h>

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
    DbgPrint("WK6USB: unloaded\n");
}

/* Keep a DIR64 relocation so the hosted binder can map at another base. */
static DRIVER_UNLOAD *volatile unloadCallback = unload;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    /* Full-speed interrupt endpoint, as in rel1_host_probe.c. */
    ULONG bandwidth = USBD_CalculateUsbBandwidth(8, 3, FALSE);

    (void)path;
    driver->DriverUnload = unloadCallback;
    DbgPrint("WK6USB: bandwidth %lu\n", bandwidth);
    return STATUS_SUCCESS;
}
