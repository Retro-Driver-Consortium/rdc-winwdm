/* Host test of the USBD routines of src/kernel/usbd_legacy.c as the driver
 * host (WK_HOST) builds them: USBD_CalculateUsbBandwidth and
 * USBD_Debug_LogEntry, which the host's table WhUsbdExports gives since
 * design record 0024, section 3.6, and USBD_GetUSBDIVersion beside them.
 * The expected values are rdc-usb-windows' rdcuusbd.sys's (question 255).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <ntddk.h>
#include <usb.h>
#include <usbdlib.h>

ULONG NTAPI USBD_CalculateUsbBandwidth(ULONG maxPacketSize, UCHAR endpointType, BOOLEAN lowSpeed);
VOID NTAPI USBD_Debug_LogEntry(CHAR *name, ULONG info1, ULONG info2, ULONG info3);
VOID NTAPI USBD_GetUSBDIVersion(PUSBD_VERSION_INFORMATION info);

static int checks, failures, allocations;

PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes)
{
    (void)pool;
    ++allocations;
    return malloc(bytes);
}

VOID ExFreePool(PVOID block)
{
    --allocations;
    free(block);
}

static void expect(const char *what, unsigned long got, unsigned long want)
{
    ++checks;
    if (got != want) {
        ++failures;
        printf("FAIL: %s: %lu, expected %lu\n", what, got, want);
    }
}

static void bandwidth(ULONG packet, UCHAR type, BOOLEAN low, unsigned long want)
{
    char what[80];
    snprintf(what, sizeof what, "bandwidth of %lu bytes, type %u, %s speed", (unsigned long)packet,
             (unsigned)type, low ? "low" : "full");
    expect(what, USBD_CalculateUsbBandwidth(packet, type, low), want);
}

int main(void)
{
    USBD_VERSION_INFORMATION version = { 0, 0 };
    CHAR tag[] = "test";

    /* Isochronous: 9 bytes of overhead; (1023 + 9) * 8 * 7 / 6 = 9632. */
    bandwidth(1023, UsbdPipeTypeIsochronous, FALSE, 9632);
    bandwidth(0, UsbdPipeTypeIsochronous, FALSE, 84);
    bandwidth(0, UsbdPipeTypeIsochronous, TRUE, 672);
    /* Interrupt: 13 bytes; (64 + 13) * 56 / 6 = 718, the fraction dropped. */
    bandwidth(64, UsbdPipeTypeInterrupt, FALSE, 718);
    bandwidth(8, UsbdPipeTypeInterrupt, FALSE, 196);
    bandwidth(8, UsbdPipeTypeInterrupt, TRUE, 1568);
    /* Control and bulk reserve nothing; nor does a type past the four. */
    bandwidth(64, UsbdPipeTypeControl, FALSE, 0);
    bandwidth(8, UsbdPipeTypeControl, TRUE, 0);
    bandwidth(512, UsbdPipeTypeBulk, FALSE, 0);
    bandwidth(64, 4, FALSE, 0);
    bandwidth(64, 255, TRUE, 0);

    /* The log takes any entry, a null name too, and changes nothing. */
    USBD_Debug_LogEntry(tag, 1, 2, 3);
    USBD_Debug_LogEntry(NULL, 0, 0, 0);
    expect("log entry name unchanged", tag[0] == 't' && tag[3] == 't', 1);

    /* The host's versions, Windows 2000's (src/host/htree.h). */
    USBD_GetUSBDIVersion(&version);
    expect("USBDI version", version.USBDI_Version, 0x300);
    expect("USB version", version.Supported_USB_Version, 0x110);
    USBD_GetUSBDIVersion(NULL);
    expect("pool blocks left", (unsigned long)allocations, 0);

    if (failures) {
        printf("FAIL: %d of %d USBD checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d USBD checks of the host's table (design record 0024, section 3.6)\n", checks);
    return 0;
}
