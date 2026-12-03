/* Host test of the Windows 95 stage-2 USBD.SYS fallback (record 0073).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"
#include "vxd_modlib.h"
#include <usb.h>
#include <usbdlib.h>

static unsigned checks, failures, blocks, allocations, failAllocation;

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } \
} while (0)

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID block;
    if (++allocations == failAllocation) return NULL;
    block = calloc(1, bytes);
    if (block) ++blocks;
    return block;
}

VOID WkPoolFree(PVOID block)
{
    CHECK(block != NULL && blocks > 0);
    --blocks;
    free(block);
}

/* The kernel's opt-in names are outside the USBD.SYS namespace. */
const WK_EXPORT WkMemoryApproximateExports[] = { { NULL, NULL } };
PVOID WkApproximateLookup(BOOLEAN optedIn, const char *name)
{
    if (optedIn) {
        CHECK(!optedIn);
        printf("unexpected opt-in lookup for %s\n", name);
    }
    return NULL;
}

static const WK_LIBRARY absent = { .Name = "USBD.SYS", .State = WK_LIB_ABSENT };

static PVOID lookup(const char *name)
{
    return WkLoaderLookupUsbd(0x0400, &absent, name);
}

static void testNames(void)
{
    static const char *const names[][2] = {
        { "USBD_CreateConfigurationRequestEx", "_USBD_CreateConfigurationRequestEx@8" },
        { "USBD_CreateConfigurationRequest", "_USBD_CreateConfigurationRequest@8" },
        { "USBD_ParseConfigurationDescriptorEx", "_USBD_ParseConfigurationDescriptorEx@28" },
        { "USBD_ParseConfigurationDescriptor", "_USBD_ParseConfigurationDescriptor@12" },
        { "USBD_ParseDescriptors", "_USBD_ParseDescriptors@16" },
        { "USBD_GetUSBDIVersion", "_USBD_GetUSBDIVersion@4" },
        { "USBD_GetInterfaceLength", "_USBD_GetInterfaceLength@8" },
        { "USBD_CalculateUsbBandwidth", "_USBD_CalculateUsbBandwidth@12" }
    };
    const char *version = "USBD_GetUSBDIVersion";
    WK_LIBRARY search = absent;
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        PVOID plain = lookup(names[i][0]);
        CHECK(plain != NULL);
        CHECK(lookup(names[i][1]) == plain);
    }
    CHECK(lookup("USBD_GetPdoRegistryParameter") == NULL);
    CHECK(lookup("USBD_Debug_LogEntry") == NULL);
    CHECK(lookup("USBD_RegisterHostController") == NULL);
    CHECK(lookup("_USBD_ParseConfigurationDescriptorEx@24") == NULL);
    CHECK(lookup("ExAllocatePool") == NULL);
    CHECK(WkLoaderLookupUsbd(0x030a, &absent, version) == NULL);
    CHECK(WkLoaderLookupUsbd(0x040a, &absent, version) == NULL);
    CHECK(WkLoaderLookupUsbd(0x0400, NULL, version) == NULL);
    search.State = WK_LIB_LOADING;
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
    search.State = WK_LIB_REFUSED;
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
    search.State = WK_LIB_READY;
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
    search.State = WK_LIB_ABSENT;
    strcpy(search.Name, "other.sys");
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
}

static void testConfiguration(void)
{
    typedef PURB (NTAPI *CREATE_EX)(PUSB_CONFIGURATION_DESCRIPTOR, PUSBD_INTERFACE_LIST_ENTRY);
    typedef PURB (NTAPI *CREATE)(PUSB_CONFIGURATION_DESCRIPTOR, PUSHORT);
    typedef PUSB_INTERFACE_DESCRIPTOR (NTAPI *PARSE_EX)(PUSB_CONFIGURATION_DESCRIPTOR, PVOID,
                                                       LONG, LONG, LONG, LONG, LONG);
    typedef ULONG (NTAPI *INTERFACE_LENGTH)(PUSB_INTERFACE_DESCRIPTOR, PUCHAR);
    CREATE_EX createEx = (CREATE_EX)lookup("_USBD_CreateConfigurationRequestEx@8");
    CREATE create = (CREATE)lookup("USBD_CreateConfigurationRequest");
    PARSE_EX parseEx = (PARSE_EX)lookup("_USBD_ParseConfigurationDescriptorEx@28");
    INTERFACE_LENGTH interfaceLength = (INTERFACE_LENGTH)lookup("USBD_GetInterfaceLength");
    struct {
        USB_CONFIGURATION_DESCRIPTOR Config;
        USB_INTERFACE_DESCRIPTOR Default;
        USB_INTERFACE_DESCRIPTOR Alternate;
    } descriptors = {
        { sizeof(USB_CONFIGURATION_DESCRIPTOR), USB_CONFIGURATION_DESCRIPTOR_TYPE,
          sizeof(descriptors), 1, 1, 0, 0x80, 50 },
        { sizeof(USB_INTERFACE_DESCRIPTOR), USB_INTERFACE_DESCRIPTOR_TYPE, 0, 0, 1, 8, 6, 0x50, 0 },
        { sizeof(USB_INTERFACE_DESCRIPTOR), USB_INTERFACE_DESCRIPTOR_TYPE, 0, 1, 2, 8, 6, 0x50, 0 }
    };
    USBD_INTERFACE_LIST_ENTRY list[] = { { &descriptors.Alternate, NULL }, { NULL, NULL } };
    PURB urb;
    USHORT size;

    if (!createEx || !create || !parseEx || !interfaceLength) return;
    CHECK(parseEx(&descriptors.Config, &descriptors.Config, 0, 1, 8, 6, 0x50) == &descriptors.Alternate);
    CHECK(parseEx(&descriptors.Config, &descriptors.Config, 0, 1, 9, -1, -1) == NULL);
    CHECK(interfaceLength(&descriptors.Default, (PUCHAR)&descriptors + sizeof(descriptors)) ==
          sizeof(descriptors.Default));
    descriptors.Default.bLength = 0;
    CHECK(parseEx(&descriptors.Config, &descriptors.Config, 0, 1, -1, -1, -1) == NULL);
    descriptors.Default.bLength = sizeof(descriptors.Default);

    urb = createEx(&descriptors.Config, list);
    CHECK(urb != NULL);
    if (urb) {
        CHECK(urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION);
        CHECK(urb->UrbSelectConfiguration.ConfigurationDescriptor == &descriptors.Config);
        CHECK(list[0].Interface == &urb->UrbSelectConfiguration.Interface);
        CHECK(list[0].Interface->AlternateSetting == 1);
        CHECK(list[0].Interface->NumberOfPipes == 2);
        CHECK(list[0].Interface->Pipes[1].MaximumTransferSize == 4096);
        CHECK(list[0].Interface->Pipes[1].PipeFlags == 0);
        CHECK(blocks == 1);
        WkPoolFree(urb);
    }
    urb = create(&descriptors.Config, &size);
    CHECK(urb != NULL);
    if (urb) {
        CHECK(size == urb->UrbHeader.Length);
        CHECK(urb->UrbSelectConfiguration.Interface.AlternateSetting == 0);
        CHECK(blocks == 1);
        WkPoolFree(urb);
    }
    failAllocation = allocations + 2;
    CHECK(create(&descriptors.Config, &size) == NULL && size == 0);
    CHECK(blocks == 0);
}

static void testAnswers(void)
{
    typedef VOID (NTAPI *VERSION)(PUSBD_VERSION_INFORMATION);
    typedef ULONG (NTAPI *BANDWIDTH)(ULONG, UCHAR, BOOLEAN);
    VERSION version = (VERSION)lookup("USBD_GetUSBDIVersion");
    BANDWIDTH bandwidth = (BANDWIDTH)lookup("USBD_CalculateUsbBandwidth");
    USBD_VERSION_INFORMATION info = { 0, 0 };

    if (version) version(&info);
    CHECK(info.USBDI_Version == 0x101);
    CHECK(info.Supported_USB_Version == 0x100);
    if (bandwidth) {
        CHECK(bandwidth(1023, UsbdPipeTypeIsochronous, FALSE) == 9632);
        CHECK(bandwidth(8, UsbdPipeTypeInterrupt, TRUE) == 1568);
        CHECK(bandwidth(64, UsbdPipeTypeBulk, FALSE) == 0);
    }
}

int main(void)
{
    testNames();
    testConfiguration();
    testAnswers();
    printf("%s: %u Windows 95 USBD fallback checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
