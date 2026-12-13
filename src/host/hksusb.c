/* Export tables for the KS.SYS and USBD.SYS names the host provides. */
#include "host.h"
#include <ks.h>
#include "../kernel/ks_avstream.h"
#ifdef _MSC_VER
/* The Windows 2000 DDK has no usb.h; usbdi.h holds what it declares. */
#include <usbdi.h>
#else
#include <usb.h>
#endif
#include <usbdlib.h>
#include "../kernel/usbd_w7.h"

/* Two routines of src/kernel/usbd_legacy.c that one header or the other
 * leaves out: the 2000 DDK's usbdlib.h has no USBD_CalculateUsbBandwidth,
 * MinGW-w64's no USBD_Debug_LogEntry. */
#ifdef _MSC_VER
ULONG NTAPI USBD_CalculateUsbBandwidth(ULONG, UCHAR, BOOLEAN);
#else
VOID NTAPI USBD_Debug_LogEntry(CHAR *, ULONG, ULONG, ULONG);
#endif

PVOID NTAPI USBD_Debug_GetHeap(ULONG, POOL_TYPE, ULONG, ULONG);
VOID NTAPI USBD_Debug_RetHeap(PVOID, ULONG, ULONG);

NTSTATUS NTAPI KsCreatePin(HANDLE, PKSPIN_CONNECT, ACCESS_MASK, PHANDLE);
NTSTATUS NTAPI KsValidateConnectRequest(PIRP, ULONG, const KSPIN_DESCRIPTOR *, PKSPIN_CONNECT *);
NTSTATUS NTAPI KsPinDataIntersection(PIRP, PKSP_PIN, PVOID, ULONG, const KSPIN_DESCRIPTOR *, PFNKSINTERSECTHANDLER);
NTSTATUS NTAPI KsPinPropertyHandler(PIRP, PKSPROPERTY, PVOID, ULONG, const KSPIN_DESCRIPTOR *);
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP, PKSPROPERTY, PVOID, const KSTOPOLOGY *);

VOID NTAPI KsCompletePendingRequest(PIRP);

#define E(name) { #name, (PVOID)name }
const WH_EXPORT WhKsExports[] = {
    E(KsCreatePin), E(KsValidateConnectRequest), E(KsPinDataIntersection), E(KsPinPropertyHandler),
    E(KsTopologyPropertyHandler), E(KsCompletePendingRequest),
    E(KsPinGetTrailingEdgeStreamPointer), E(KsStreamPointerLock),
#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) { #name, (PVOID)name },
#include "../kernel/ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
    { NULL, NULL }
};

const WH_EXPORT WhUsbdExports[] = {
    E(USBD_ParseDescriptors), E(USBD_ParseConfigurationDescriptorEx), E(USBD_ParseConfigurationDescriptor),
    E(USBD_GetInterfaceLength), E(USBD_CreateConfigurationRequestEx), E(USBD_CreateConfigurationRequest),
    E(USBD_GetUSBDIVersion), E(USBD_CalculateUsbBandwidth), E(USBD_Debug_LogEntry),
    E(USBD_Debug_GetHeap), E(USBD_Debug_RetHeap),
    { "USBD_RegisterHcFilter", (PVOID)WhUsbRegisterHcFilter },
    { "_USBD_RegisterHcFilter@8", (PVOID)WhUsbRegisterHcFilter },
    /* Windows 7's four (src/kernel/usbd_w7.c; design record 0089, section 3b). */
    { "USBD_GetPdoRegistryParameter", (PVOID)WkUsbdGetPdoRegistryParameter },
    { "_USBD_GetPdoRegistryParameter@20", (PVOID)WkUsbdGetPdoRegistryParameter },
    { "USBD_QueryBusTime", (PVOID)WkUsbdQueryBusTime },
    { "_USBD_QueryBusTime@8", (PVOID)WkUsbdQueryBusTime },
    { "USBD_GetRegistryKeyValue", (PVOID)WkUsbdGetRegistryKeyValue },
    { "_USBD_GetRegistryKeyValue@20", (PVOID)WkUsbdGetRegistryKeyValue },
    { "USBD_ValidateConfigurationDescriptor", (PVOID)WkUsbdValidateConfigurationDescriptor },
    { "_USBD_ValidateConfigurationDescriptor@20", (PVOID)WkUsbdValidateConfigurationDescriptor },
    { "_USBD_Debug_GetHeap@16", (PVOID)USBD_Debug_GetHeap },
    { "_USBD_Debug_RetHeap@12", (PVOID)USBD_Debug_RetHeap },
    { "_USBD_Debug_LogEntry@16", (PVOID)USBD_Debug_LogEntry },
    { "_USBD_CalculateUsbBandwidth@12", (PVOID)USBD_CalculateUsbBandwidth },
    { "_USBD_CreateConfigurationRequest@8", (PVOID)USBD_CreateConfigurationRequest },
    { "_USBD_GetInterfaceLength@8", (PVOID)USBD_GetInterfaceLength },
    { "_USBD_GetUSBDIVersion@4", (PVOID)USBD_GetUSBDIVersion },
    { "_USBD_ParseConfigurationDescriptor@12", (PVOID)USBD_ParseConfigurationDescriptor },
    { "_USBD_ParseDescriptors@16", (PVOID)USBD_ParseDescriptors },
    { "_USBD_ParseConfigurationDescriptorEx@28", (PVOID)USBD_ParseConfigurationDescriptorEx },
    { "_USBD_CreateConfigurationRequestEx@8", (PVOID)USBD_CreateConfigurationRequestEx },
    { NULL, NULL }
};
