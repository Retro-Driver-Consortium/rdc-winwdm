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

/* Two routines of src/kernel/usbd_legacy.c that one header or the other
 * leaves out: the 2000 DDK's usbdlib.h has no USBD_CalculateUsbBandwidth,
 * MinGW-w64's no USBD_Debug_LogEntry. */
#ifdef _MSC_VER
ULONG NTAPI USBD_CalculateUsbBandwidth(ULONG, UCHAR, BOOLEAN);
#else
VOID NTAPI USBD_Debug_LogEntry(CHAR *, ULONG, ULONG, ULONG);
#endif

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
#define WK_AVS_HOST_2(name) { #name, (PVOID)name },
#define WK_AVS_HOST_3(name)
#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) WK_AVS_HOST_##step(name)
#include "../kernel/ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
#undef WK_AVS_HOST_3
#undef WK_AVS_HOST_2
    { NULL, NULL }
};

const WH_EXPORT WhUsbdExports[] = {
    E(USBD_ParseDescriptors), E(USBD_ParseConfigurationDescriptorEx), E(USBD_ParseConfigurationDescriptor),
    E(USBD_GetInterfaceLength), E(USBD_CreateConfigurationRequestEx), E(USBD_CreateConfigurationRequest),
    E(USBD_GetUSBDIVersion), E(USBD_CalculateUsbBandwidth), E(USBD_Debug_LogEntry),
    { "_USBD_ParseDescriptors@16", (PVOID)USBD_ParseDescriptors },
    { "_USBD_ParseConfigurationDescriptorEx@28", (PVOID)USBD_ParseConfigurationDescriptorEx },
    { "_USBD_CreateConfigurationRequestEx@8", (PVOID)USBD_CreateConfigurationRequestEx },
    { NULL, NULL }
};
