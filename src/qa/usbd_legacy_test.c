/* Host test of the USBD routines of src/kernel/usbd_legacy.c as the driver
 * host (WK_HOST) builds them: USBD_CalculateUsbBandwidth and
 * USBD_Debug_LogEntry, which the host's table WhUsbdExports gives since
 * design record 0024, section 3.6, and USBD_GetUSBDIVersion beside them.
 * Windows 7's four, USBD_GetPdoRegistryParameter among them, are
 * kernel/usbd_w7.c's, held to Windows 7's answers by qa/usbd_w7_test.c.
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
PVOID NTAPI USBD_Debug_GetHeap(ULONG, POOL_TYPE, ULONG, ULONG);
VOID NTAPI USBD_Debug_RetHeap(PVOID, ULONG, ULONG);
PURB NTAPI USBD_CreateConfigurationRequest(PUSB_CONFIGURATION_DESCRIPTOR, PUSHORT);

PURB NTAPI USBD_CreateConfigurationRequestEx(PUSB_CONFIGURATION_DESCRIPTOR config,
                                               PUSBD_INTERFACE_LIST_ENTRY list);

static int checks, failures, allocations, failAllocate, hasTaggedPool;
static POOL_TYPE lastPool;
static KIRQL currentIrql;

KIRQL KeGetCurrentIrql(VOID) { return currentIrql; }
static size_t lastBytes;
static ULONG lastTag;

PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes)
{
    PVOID block;
    lastPool = pool;
    lastBytes = bytes;
    if (failAllocate) return NULL;
    block = malloc(bytes);
    if (!block) return NULL;
    ++allocations;
    return block;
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

static PVOID NTAPI taggedPool(POOL_TYPE pool, SIZE_T bytes, ULONG tag)
{
    lastTag = tag;
    return ExAllocatePool(pool, bytes);
}

PVOID WhSystemRoutine(const char *name)
{
    expect("tagged allocator lookup", strcmp(name, "ExAllocatePoolWithTag") == 0, 1);
    return hasTaggedPool ? (PVOID)taggedPool : NULL;
}

static void debugHeap(void)
{
    PVOID block;

    hasTaggedPool = 1;
    block = USBD_Debug_GetHeap(11, PagedPool, 27, 0x12345678);
    expect("tagged allocation", block != NULL, 1);
    expect("passes pool type", lastPool, PagedPool);
    expect("passes size", (unsigned long)lastBytes, 27);
    expect("passes tag", lastTag, 0x12345678);
    if (block) USBD_Debug_RetHeap(block, 22, 33);
    expect("tagged block returned", allocations, 0);
    failAllocate = 1;
    expect("tagged allocation failure", USBD_Debug_GetHeap(0, PagedPool, 27, 0) == NULL, 1);
    hasTaggedPool = 0;
    expect("untagged allocation failure", USBD_Debug_GetHeap(0, NonPagedPool, 17, 0) == NULL, 1);
    failAllocate = 0;
    block = USBD_Debug_GetHeap(0, NonPagedPool, 17, 42);
    expect("untagged allocation", block != NULL, 1);
    expect("untagged pool type", lastPool, NonPagedPool);
    expect("untagged size", (unsigned long)lastBytes, 17);
    expect("tagged allocator not called", lastTag, 0);
    if (block) USBD_Debug_RetHeap(block, 0, 0);
    expect("untagged block returned", allocations, 0);
}

static void bandwidth(ULONG packet, UCHAR type, BOOLEAN low, unsigned long want)
{
    char what[80];
    snprintf(what, sizeof what, "bandwidth of %lu bytes, type %u, %s speed", (unsigned long)packet,
             (unsigned)type, low ? "low" : "full");
    expect(what, USBD_CalculateUsbBandwidth(packet, type, low), want);
}

static void configurationRequest(void)
{
    struct {
        USB_CONFIGURATION_DESCRIPTOR config;
        USB_INTERFACE_DESCRIPTOR interface;
    } descriptor = {
        { sizeof(USB_CONFIGURATION_DESCRIPTOR), USB_CONFIGURATION_DESCRIPTOR_TYPE,
          sizeof(descriptor), 1, 1, 0, 0x80, 50 },
        { sizeof(USB_INTERFACE_DESCRIPTOR), USB_INTERFACE_DESCRIPTOR_TYPE,
          0, 0, 1, 8, 6, 0x50, 0 }
    };
    USBD_INTERFACE_LIST_ENTRY list[2] = { { &descriptor.interface, NULL }, { NULL, NULL } };
    PURB urb = USBD_CreateConfigurationRequestEx(&descriptor.config, list);
    USHORT size = 0x1234;

    expect("configuration URB allocated", urb != NULL, 1);
    if (urb) {
        expect("select configuration", urb->UrbHeader.Function, URB_FUNCTION_SELECT_CONFIGURATION);
        expect("configuration descriptor kept", urb->UrbSelectConfiguration.ConfigurationDescriptor ==
               &descriptor.config, 1);
        expect("interface points into URB", list[0].Interface == &urb->UrbSelectConfiguration.Interface, 1);
        expect("pipe count", urb->UrbSelectConfiguration.Interface.NumberOfPipes, 1);
        expect("default transfer size", urb->UrbSelectConfiguration.Interface.Pipes[0].MaximumTransferSize, 4096);
        expect("one caller-owned allocation", allocations, 1);
        ExFreePool(urb);
    }
    urb = USBD_CreateConfigurationRequest(&descriptor.config, &size);
    expect("deprecated constructor returns NULL", urb == NULL, 1);
    expect("deprecated constructor leaves size alone", size, 0x1234);
    if (urb) ExFreePool(urb);
    expect("deprecated constructor ignores null arguments", USBD_CreateConfigurationRequest(NULL, NULL) == NULL, 1);
    descriptor.config.wTotalLength = sizeof(descriptor.config);
    expect("out-of-range interface rejected",
           USBD_CreateConfigurationRequestEx(&descriptor.config, list) == NULL, 1);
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
    configurationRequest();
    debugHeap();
    expect("pool blocks left", (unsigned long)allocations, 0);

    if (failures) {
        printf("FAIL: %d of %d USBD checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d USBD routine checks\n", checks);
    return 0;
}
