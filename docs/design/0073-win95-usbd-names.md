# 0073 - Windows 95 USBD names

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Agreement is pending.

This record extends the Windows 95 path of design record 0024.
The ASIX AX88172 Windows 98/Me build could not link its configuration
request, configuration parser and USBDI version imports on Windows 95
without a USBD.SYS file. Supply the names (maintainers: "Yes, supply them").

Of the distinct binaries in the free and nonfree usb-wdm trees, 110
import USBD.SYS. The supplied survey counts each spelling separately.

| Name | Importers |
|---|---:|
| USBD_CreateConfigurationRequestEx | 54 |
| USBD_ParseConfigurationDescriptorEx | 54 |
| USBD_GetUSBDIVersion | 38 |
| _USBD_CreateConfigurationRequestEx@8 | 25 |
| _USBD_ParseConfigurationDescriptorEx@28 | 22 |
| USBD_CreateConfigurationRequest | 7 |
| USBD_ParseConfigurationDescriptor | 5 |
| USBD_ParseDescriptors | 4 |
| USBD_CalculateUsbBandwidth | 1 |
| USBD_GetPdoRegistryParameter | 1 |
| USBD_GetInterfaceLength | 0 |
| _USBD_ParseDescriptors@16 | 0 |
| USBD_Debug_LogEntry | 0 |

Keep the existing USBD.SYS file search order. When stage 2 on VMM 4.00
searches those folders, it can bind USBD.SYS named imports from its own
table only if every probe reports file or path not found. Any other open
error stops the search and is cached as a refusal. A file that loads
supplies its own names and ordinals. An import missing from that file
uses the loader's usual missing-import stub. An unreadable or refused
image, a cycle or a search rejected before probing its folders does
not select the table. The lookup stays in the USBD.SYS namespace.
The native PE loader and other VMM versions keep their existing paths.

Reuse the configuration and descriptor routines in usbd_legacy.c with
the stage-2 nonpaged pool, which the hosted driver's ExFreePool can
release. Reuse the host's bandwidth calculation (record 0024, section
3.6) and use the standalone helper's existing 0x101 USBDI and 0x100 USB
version answer (records 0003 and 0006). Use the existing helper signatures
from the Windows 2000 DDK usbdi.h and usbdlib.h and, for bandwidth, WDK
7.1 usbdlib.h as cited in usbd_legacy.c. The plain and x86 stdcall
spellings of each entry designate the same routine.

| Plain name | x86 stdcall name |
|---|---|
| USBD_CreateConfigurationRequestEx | _USBD_CreateConfigurationRequestEx@8 |
| USBD_CreateConfigurationRequest | _USBD_CreateConfigurationRequest@8 |
| USBD_ParseConfigurationDescriptorEx | _USBD_ParseConfigurationDescriptorEx@28 |
| USBD_ParseConfigurationDescriptor | _USBD_ParseConfigurationDescriptor@12 |
| USBD_ParseDescriptors | _USBD_ParseDescriptors@16 |
| USBD_GetUSBDIVersion | _USBD_GetUSBDIVersion@4 |
| USBD_GetInterfaceLength | _USBD_GetInterfaceLength@8 |
| USBD_CalculateUsbBandwidth | _USBD_CalculateUsbBandwidth@12 |

Host tests exercise both spellings, the descriptor walk, a select-
configuration URB and its pool ownership, the version and bandwidth
answers, and the file search states that permit or suppress the table.
The loader test checks the import address after an absent file, an open
error, a file exporting the name and a file without that export.
An emulator reading on Windows 95 should check the AX88172 imports
without a file and verify priority with a USBD.SYS file present.

## HC filter chain

The maintainers directed the NT host to build the chain. WDK 7.1
usbdlib.h declares USBD_RegisterHcFilter as a VOID, PASSIVE_LEVEL call
after attachment and describes DeviceObject as the current top of the
stack. The host's decided interface requires the controller object in
that argument. Both x86 spellings use the same host routine. The XP SP3
implementation was not verified.

WINUSB exposes one bridge to the host, so the host presents one logical
FILE_DEVICE_CONTROLLER at \Device\WdmUsbHcd0. A hosted driver opens it once
the bridge has started, attaches with IoAttachDeviceToDeviceStack and
registers its attached object against the controller. The controller has
no PnP node, INF match or automatic UpperFilters loading.

The host holds the top object, and each forwarded request keeps the
original USB PDO alive. Registration accepts only attached filters on
that controller. Detach and full bridge shutdown stop admission and
drain forwarded requests before relinquishing the chain. The hosted
filter detaches before it deletes its object during unload. A request arriving during
detach returns STATUS_DEVICE_BUSY while the chain drains. On full shutdown the host uses its existing
deferred deletion rule if filters are still attached. Without
registration the USB PDO executes the request directly.

The child IRP carries the original internal-control parameters and shares
the URB. The originating stack slot carries the referenced USB PDO, and
the URB handle identifies the same PDO through the chain. The controller
runs the existing USB dispatch. Completion restores the original URB
handle and returns the child status and Information. The original
cancel routine calls IoCancelIrp on the child. The Windows 2000 DDK
wdm.h defines the I/O stack and cancel-lock interfaces. The bridge host
test covers filtering, cancellation and rundown. Windows 95 has no
hosted controller URB path on which to install the chain.

## Open items

- USBD_GetPdoRegistryParameter, USBD_QueryBusTime,
  USBD_GetRegistryKeyValue and USBD_ValidateConfigurationDescriptor are
  in the table since record 0089, section 3b: each answers as Windows 7's
  usbd.sys does (kernel/usbd_w7.c), the first from the PDO's driver key,
  USBD_QueryBusTime with STATUS_NOT_SUPPORTED as Windows 7's; a kernel
  routine the backend looks up and does not find (IoOpenDeviceRegistryKey,
  ZwQueryValueKey, ZwClose, RtlInitUnicodeString) answers
  STATUS_NOT_SUPPORTED instead.
- USBD_Debug_LogEntry, USBD_Debug_GetHeap and USBD_Debug_RetHeap require a
  USBD debug log or heap contract. Stage 2 has no such provider.
- USBD_AllocateDeviceName, USBD_FreeDeviceName and USBD_MakePdoName belong
  to USBD's device naming and lifetime rules.
- USBD_CreateDevice, USBD_InitializeDevice, USBD_RemoveDevice,
  USBD_RestoreDevice, USBD_GetDeviceInformation and USBD_Dispatch require
  USBD's device state and dispatch. USBD_CompleteRequest requires its
  request lifecycle.
- USBD_FreeDeviceMutex and USBD_WaitDeviceMutex require USBD device locks.
  USBD_GetSuspendPowerState and USBD_SetSuspendPowerState require its
  device power state.
- On Windows 95, USBD_RegisterHostController,
  USBD_RegisterHcDeviceCapabilities, _USBD_RegisterHcFilter@8 and
  USBD_RegisterHcFilter require USBD host controller registration or
  filter state.
- The table supplies names only. Ordinals and forwarders remain subject
  to the existing file loader rules.

The other-name limits use the Windows 98 Second Edition column of
rdc-usb-windows docs/gap-analysis/usbd.csv, commit
b22e5a7cc759b389ff95cc42ebad4122d5a0c00f, SHA-256
73550c8a97ad28d18e82f8209cc9da7ceca7adbc50269983487e77021886da43.
That column has 19 entries outside the survey table. The undecorated
USBD_RegisterHcFilter is an additional related name in the catalog.
