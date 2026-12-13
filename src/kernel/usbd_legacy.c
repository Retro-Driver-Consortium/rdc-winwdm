/* USB 1.x descriptor walking and select-configuration URBs. */
#include <ntddk.h>
#include "wkddk.h"
#ifdef _MSC_VER
/* The Windows 2000 DDK has no usb.h; usbdi.h holds what it declares. */
#include <usbdi.h>
#else
#include <usb.h>
#endif
#define _USBD_
#include <usbdlib.h>
#if defined(WK_HOST) || defined(WK_VMM)
#include "usbd_w7.h"
#endif

#ifdef WK_VMM
#include "vxd_host.h"
#include "vxd_modlib.h"
#include "vxd_plat31.h"
/* Hosted ExFreePool releases blocks from the stage-2 pool. */
#define usbdAllocate(bytes) WkPoolAllocate(bytes)
#define usbdFree(block) WkPoolFree(block)
#else
#define usbdAllocate(bytes) ExAllocatePool(NonPagedPool, bytes)
#define usbdFree(block) ExFreePool(block)
#endif

static BOOLEAN validConfig(const USB_CONFIGURATION_DESCRIPTOR *config)
{
    return config && config->bDescriptorType == USB_CONFIGURATION_DESCRIPTOR_TYPE &&
           config->bLength >= sizeof(*config) && config->wTotalLength >= config->bLength;
}

static BOOLEAN fits(const UCHAR *base, ULONG bytes, const UCHAR *pos, ULONG needed)
{
    ULONG_PTR offset = (ULONG_PTR)pos - (ULONG_PTR)base;
    return (ULONG_PTR)pos >= (ULONG_PTR)base && offset <= bytes && needed <= bytes - offset;
}

PUSB_COMMON_DESCRIPTOR NTAPI USBD_ParseDescriptors(PVOID buffer, ULONG length, PVOID start, LONG type)
{
    UCHAR *pos = start;
    if (!buffer || !pos || type < 0 || type > 255) return NULL;
    while (fits(buffer, length, pos, sizeof(USB_COMMON_DESCRIPTOR))) {
        PUSB_COMMON_DESCRIPTOR desc = (PVOID)pos;
        if (desc->bLength < sizeof(*desc) || !fits(buffer, length, pos, desc->bLength)) return NULL;
        if (desc->bDescriptorType == type) return desc;
        pos += desc->bLength;
    }
    return NULL;
}

static BOOLEAN matches(UCHAR value, LONG requested)
{
    return requested == -1 || value == requested;
}

PUSB_INTERFACE_DESCRIPTOR NTAPI USBD_ParseConfigurationDescriptorEx(PUSB_CONFIGURATION_DESCRIPTOR config,
        PVOID start, LONG number, LONG alternate, LONG classCode, LONG subClass, LONG protocol)
{
    PUSB_INTERFACE_DESCRIPTOR iface;
    if (!validConfig(config)) return NULL;
    while ((iface = (PVOID)USBD_ParseDescriptors(config, config->wTotalLength, start,
                                                USB_INTERFACE_DESCRIPTOR_TYPE)) != NULL) {
        if (iface->bLength < sizeof(*iface)) return NULL;
        if (matches(iface->bInterfaceNumber, number) && matches(iface->bAlternateSetting, alternate) &&
            matches(iface->bInterfaceClass, classCode) && matches(iface->bInterfaceSubClass, subClass) &&
            matches(iface->bInterfaceProtocol, protocol)) return iface;
        start = (PUCHAR)iface + iface->bLength;
    }
    return NULL;
}

PUSB_INTERFACE_DESCRIPTOR NTAPI USBD_ParseConfigurationDescriptor(PUSB_CONFIGURATION_DESCRIPTOR config,
                                                                   UCHAR number, UCHAR alternate)
{
    return USBD_ParseConfigurationDescriptorEx(config, config, number, alternate, -1, -1, -1);
}

ULONG NTAPI USBD_GetInterfaceLength(PUSB_INTERFACE_DESCRIPTOR iface, PUCHAR end)
{
    PUCHAR base = (PUCHAR)iface, pos;
    ULONG length;
    if (!iface || (ULONG_PTR)end < (ULONG_PTR)base) return 0;
    length = (ULONG)((ULONG_PTR)end - (ULONG_PTR)base);
    if (length < sizeof(*iface) || iface->bDescriptorType != USB_INTERFACE_DESCRIPTOR_TYPE ||
        iface->bLength < sizeof(*iface) || iface->bLength > length) return 0;
    pos = base + iface->bLength;
    while (pos < end) {
        PUSB_COMMON_DESCRIPTOR desc = (PVOID)pos;
        if (!fits(base, length, pos, sizeof(*desc)) || desc->bLength < sizeof(*desc) ||
            !fits(base, length, pos, desc->bLength)) return 0;
        if (desc->bDescriptorType == USB_INTERFACE_DESCRIPTOR_TYPE ||
            desc->bDescriptorType == USB_CONFIGURATION_DESCRIPTOR_TYPE) break;
        pos += desc->bLength;
    }
    return (ULONG)(pos - base);
}

#define INTF_HEADER FIELD_OFFSET(USBD_INTERFACE_INFORMATION, Pipes)
#define SELECT_HEADER FIELD_OFFSET(struct _URB_SELECT_CONFIGURATION, Interface)

PURB NTAPI USBD_CreateConfigurationRequestEx(PUSB_CONFIGURATION_DESCRIPTOR config,
                                               PUSBD_INTERFACE_LIST_ENTRY list)
{
    ULONG bytes = SELECT_HEADER, count = 0, i, j;
    UCHAR seen[32] = {0}, *cursor;
    PURB urb;
    if (!validConfig(config) || !list) return NULL;
    for (; list[count].InterfaceDescriptor; ++count) {
        PUSB_INTERFACE_DESCRIPTOR d = list[count].InterfaceDescriptor;
        UCHAR bit;
        ULONG size;
        if (count >= config->bNumInterfaces || !fits((PUCHAR)config, config->wTotalLength, (PUCHAR)d, sizeof(*d)) ||
            d->bLength < sizeof(*d) || d->bDescriptorType != USB_INTERFACE_DESCRIPTOR_TYPE ||
            USBD_ParseConfigurationDescriptor(config, d->bInterfaceNumber, d->bAlternateSetting) != d) return NULL;
        bit = 1 << (d->bInterfaceNumber & 7);
        if (seen[d->bInterfaceNumber >> 3] & bit) return NULL;
        seen[d->bInterfaceNumber >> 3] |= bit;
        size = INTF_HEADER + d->bNumEndpoints * sizeof(USBD_PIPE_INFORMATION);
        if (size > 0xffff - bytes) return NULL;
        bytes += size;
    }
    urb = usbdAllocate(bytes);
    if (!urb) return NULL;
#ifndef WK_VMM
    /* The VMM pool already gives zeroed blocks. */
    RtlZeroMemory(urb, bytes);
#endif
    urb->UrbHeader.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    urb->UrbHeader.Length = (USHORT)bytes;
    urb->UrbSelectConfiguration.ConfigurationDescriptor = config;
    cursor = (PUCHAR)urb + SELECT_HEADER;
    for (i = 0; i < count; ++i) {
        PUSB_INTERFACE_DESCRIPTOR d = list[i].InterfaceDescriptor;
        PUSBD_INTERFACE_INFORMATION info = (PVOID)cursor;
        info->Length = (USHORT)(INTF_HEADER + d->bNumEndpoints * sizeof(USBD_PIPE_INFORMATION));
        info->InterfaceNumber = d->bInterfaceNumber;
        info->AlternateSetting = d->bAlternateSetting;
        info->NumberOfPipes = d->bNumEndpoints;
        for (j = 0; j < info->NumberOfPipes; ++j) info->Pipes[j].MaximumTransferSize = 4096;
        list[i].Interface = info;
        cursor += info->Length;
    }
    return urb;
}

PURB NTAPI USBD_CreateConfigurationRequest(PUSB_CONFIGURATION_DESCRIPTOR config, PUSHORT size)
{
#if defined(WK_HOST) || defined(WK_VMM)
    /* The XP deprecated entry returns NULL. Neither argument is needed. */
    (void)config;
    (void)size;
    return NULL;
#else
    PUSBD_INTERFACE_LIST_ENTRY list;
    PUSB_INTERFACE_DESCRIPTOR d;
    PVOID next;
    PURB urb = NULL;
    ULONG i;
    if (!size) return NULL;
    *size = 0;
    if (!validConfig(config)) return NULL;
    list = usbdAllocate((config->bNumInterfaces + 1) * sizeof(*list));
    if (!list) return NULL;
    next = config;
    for (i = 0; i < config->bNumInterfaces; ++i) {
        d = USBD_ParseConfigurationDescriptorEx(config, next, -1, 0, -1, -1, -1);
        if (!d) goto done;
        list[i].InterfaceDescriptor = d;
        next = (PUCHAR)d + d->bLength;
    }
    list[i].InterfaceDescriptor = NULL;
    urb = USBD_CreateConfigurationRequestEx(config, list);
    if (urb) *size = urb->UrbHeader.Length;
done:
    usbdFree(list);
    return urb;
#endif
}

VOID NTAPI USBD_GetUSBDIVersion(PUSBD_VERSION_INFORMATION info)
{
    if (info) {
#ifdef WK_HOST
        /* The driver host reports WDM 1.10, Windows 2000's; its USBD gives
         * Windows 2000's USBDI and USB versions so that a driver sees one
         * system (src/host/htree.h, WH_USBDI_VERSION and WH_USB_VERSION). */
        info->USBDI_Version = 0x300;
        info->Supported_USB_Version = 0x110;
#else
        info->USBDI_Version = 0x101;
        info->Supported_USB_Version = 0x100;
#endif
    }
}

#if defined(WK_HOST) || defined(WK_VMM)
/* The 2000 DDK does not declare this under _USBD_. WDK 7.1's usbdlib.h
 * gives the form. The calculation matches rdcuusbd.sys (record 0024). */
ULONG NTAPI USBD_CalculateUsbBandwidth(ULONG maxPacketSize, UCHAR endpointType, BOOLEAN lowSpeed);

/* Bits a frame for an endpoint's largest packet with worst-case bit stuffing:
 * the packet and its protocol overhead, 8 bits a byte, 7/6 for the stuffing;
 * 0 for control and bulk endpoints, which reserve no periodic bandwidth. The
 * overheads are USB 2.0's full-speed ones, 9 bytes for isochronous (table
 * 5-4) and 13 for interrupt (table 5-7); a low-speed bit takes eight
 * full-speed bit times. */
ULONG NTAPI USBD_CalculateUsbBandwidth(ULONG maxPacketSize, UCHAR endpointType, BOOLEAN lowSpeed)
{
    ULONG bits;
    if (endpointType == UsbdPipeTypeIsochronous) bits = maxPacketSize + 9;
    else if (endpointType == UsbdPipeTypeInterrupt) bits = maxPacketSize + 13;
    else return 0;
    bits = bits * 8 * 7 / 6;
    return lowSpeed ? bits * 8 : bits;
}
#endif

#ifdef WK_HOST
PVOID WhSystemRoutine(const char *name);
#endif

#if defined(WK_HOST) || defined(WK_VMM)
PVOID NTAPI USBD_Debug_GetHeap(ULONG reserved, POOL_TYPE type, ULONG bytes, ULONG tag)
{
    typedef PVOID (NTAPI *ALLOCATE_TAGGED)(POOL_TYPE, SIZE_T, ULONG);
#ifdef WK_VMM
    ALLOCATE_TAGGED allocate = (ALLOCATE_TAGGED)WkLoaderLookup("ntoskrnl.exe", "ExAllocatePoolWithTag");
    (void)reserved;
    return allocate ? allocate(type, bytes, tag) : NULL;
#else
    ALLOCATE_TAGGED allocate = (ALLOCATE_TAGGED)WhSystemRoutine("ExAllocatePoolWithTag");
    (void)reserved;
    return allocate ? allocate(type, bytes, tag) : ExAllocatePool(type, bytes);
#endif
}

VOID NTAPI USBD_Debug_RetHeap(PVOID block, ULONG reserved1, ULONG reserved2)
{
#ifdef WK_VMM
    typedef VOID (NTAPI *FREE_POOL)(PVOID);
    FREE_POOL release = (FREE_POOL)WkLoaderLookup("ntoskrnl.exe", "ExFreePool");
#endif
    (void)reserved1;
    (void)reserved2;
#ifdef WK_VMM
    if (release) release(block);
#else
    ExFreePool(block);
#endif
}

#endif

#if defined(WK_HOST) || defined(WK_VMM)
VOID NTAPI USBD_Debug_LogEntry(CHAR *name, ULONG info1, ULONG info2, ULONG info3);

/* The host keeps no debugging log of USBD's: an entry is accepted and dropped,
 * as rdcuusbd.sys does. */
VOID NTAPI USBD_Debug_LogEntry(CHAR *name, ULONG info1, ULONG info2, ULONG info3)
{
    (void)name; (void)info1; (void)info2; (void)info3;
}
#endif

#ifdef WK_VMM
/* Module-specific stage-2 exports, used only after the USBD.SYS file
 * search on Windows 95 (record 0073). Keep them out of the kernel and HAL. */
static const WK_EXPORT WkUsbdExports[] = {
    { "USBD_CreateConfigurationRequestEx", (PVOID)USBD_CreateConfigurationRequestEx },
    { "_USBD_CreateConfigurationRequestEx@8", (PVOID)USBD_CreateConfigurationRequestEx },
    { "USBD_CreateConfigurationRequest", (PVOID)USBD_CreateConfigurationRequest },
    { "_USBD_CreateConfigurationRequest@8", (PVOID)USBD_CreateConfigurationRequest },
    { "USBD_ParseConfigurationDescriptorEx", (PVOID)USBD_ParseConfigurationDescriptorEx },
    { "_USBD_ParseConfigurationDescriptorEx@28", (PVOID)USBD_ParseConfigurationDescriptorEx },
    { "USBD_ParseConfigurationDescriptor", (PVOID)USBD_ParseConfigurationDescriptor },
    { "_USBD_ParseConfigurationDescriptor@12", (PVOID)USBD_ParseConfigurationDescriptor },
    { "USBD_ParseDescriptors", (PVOID)USBD_ParseDescriptors },
    { "_USBD_ParseDescriptors@16", (PVOID)USBD_ParseDescriptors },
    { "USBD_GetUSBDIVersion", (PVOID)USBD_GetUSBDIVersion },
    { "_USBD_GetUSBDIVersion@4", (PVOID)USBD_GetUSBDIVersion },
    { "USBD_GetInterfaceLength", (PVOID)USBD_GetInterfaceLength },
    { "_USBD_GetInterfaceLength@8", (PVOID)USBD_GetInterfaceLength },
    { "USBD_Debug_LogEntry", (PVOID)USBD_Debug_LogEntry },
    { "_USBD_Debug_LogEntry@16", (PVOID)USBD_Debug_LogEntry },
    { "USBD_Debug_GetHeap", (PVOID)USBD_Debug_GetHeap },
    { "_USBD_Debug_GetHeap@16", (PVOID)USBD_Debug_GetHeap },
    { "USBD_Debug_RetHeap", (PVOID)USBD_Debug_RetHeap },
    { "_USBD_Debug_RetHeap@12", (PVOID)USBD_Debug_RetHeap },
    /* Windows 7's four (kernel/usbd_w7.c; design record 0089, section 3b). */
    { "USBD_GetPdoRegistryParameter", (PVOID)WkUsbdGetPdoRegistryParameter },
    { "_USBD_GetPdoRegistryParameter@20", (PVOID)WkUsbdGetPdoRegistryParameter },
    { "USBD_QueryBusTime", (PVOID)WkUsbdQueryBusTime },
    { "_USBD_QueryBusTime@8", (PVOID)WkUsbdQueryBusTime },
    { "USBD_GetRegistryKeyValue", (PVOID)WkUsbdGetRegistryKeyValue },
    { "_USBD_GetRegistryKeyValue@20", (PVOID)WkUsbdGetRegistryKeyValue },
    { "USBD_ValidateConfigurationDescriptor", (PVOID)WkUsbdValidateConfigurationDescriptor },
    { "_USBD_ValidateConfigurationDescriptor@20", (PVOID)WkUsbdValidateConfigurationDescriptor },
    { "USBD_CalculateUsbBandwidth", (PVOID)USBD_CalculateUsbBandwidth },
    { "_USBD_CalculateUsbBandwidth@12", (PVOID)USBD_CalculateUsbBandwidth },
    { NULL, NULL }
};

PVOID WkLoaderLookupUsbd(const WK_LIBRARY *search, const char *name)
{
    static const WK_EXPORT *const stage2UsbdExports[] = { WkUsbdExports, NULL };

    if (!WkPlat31IsWindows95() || !search || search->State != WK_LIB_ABSENT ||
        !WkLibSameName(search->Name, "usbd.sys"))
        return NULL;
    return WkLoaderLookupTables(stage2UsbdExports, FALSE, name);
}
#endif

#if !defined(WK_HOST) && !defined(WK_W120) && !defined(WK_VMM)
static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
#endif
