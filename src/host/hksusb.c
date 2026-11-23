/* Export tables for the KS.SYS and USBD.SYS names the host provides. */
#include "host.h"
#include <ks.h>
#include <usb.h>
#include <usbdlib.h>

NTSTATUS NTAPI KsCreatePin(HANDLE, PKSPIN_CONNECT, ACCESS_MASK, PHANDLE);
NTSTATUS NTAPI KsValidateConnectRequest(PIRP, ULONG, const KSPIN_DESCRIPTOR *, PKSPIN_CONNECT *);
NTSTATUS NTAPI KsPinDataIntersection(PIRP, PKSP_PIN, PVOID, ULONG, const KSPIN_DESCRIPTOR *, PFNKSINTERSECTHANDLER);
NTSTATUS NTAPI KsPinPropertyHandler(PIRP, PKSPROPERTY, PVOID, ULONG, const KSPIN_DESCRIPTOR *);
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP, PKSPROPERTY, PVOID, const KSTOPOLOGY *);

#define E(name) { #name, (PVOID)name }
const WH_EXPORT WhKsExports[] = {
    E(KsCreatePin), E(KsValidateConnectRequest), E(KsPinDataIntersection), E(KsPinPropertyHandler),
    E(KsTopologyPropertyHandler),
    { NULL, NULL }
};

const WH_EXPORT WhUsbdExports[] = {
    E(USBD_ParseDescriptors), E(USBD_ParseConfigurationDescriptorEx), E(USBD_ParseConfigurationDescriptor),
    E(USBD_GetInterfaceLength), E(USBD_CreateConfigurationRequestEx), E(USBD_CreateConfigurationRequest),
    E(USBD_GetUSBDIVersion),
    { "_USBD_ParseDescriptors@16", (PVOID)USBD_ParseDescriptors },
    { "_USBD_ParseConfigurationDescriptorEx@28", (PVOID)USBD_ParseConfigurationDescriptorEx },
    { "_USBD_CreateConfigurationRequestEx@8", (PVOID)USBD_CreateConfigurationRequestEx },
    { NULL, NULL }
};
