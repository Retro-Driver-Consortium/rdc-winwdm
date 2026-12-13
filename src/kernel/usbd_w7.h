/* Windows 7's four usbd.sys routines, as rdc-winwdm answers them (design
 * record 0089, section 3b): src/kernel/usbd_w7.c. The prototypes are WDK
 * 7.1's usbdlib.h; USBD_GetRegistryKeyValue, in no kit header, takes the five
 * arguments Windows 7's usbd.sys takes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_USBD_W7_H
#define WK_USBD_W7_H

NTSTATUS NTAPI WkUsbdValidateConfigurationDescriptor(PVOID configDesc, ULONG bufferLength, USHORT level,
                                                     PUCHAR *offset, ULONG tag);
NTSTATUS NTAPI WkUsbdGetRegistryKeyValue(HANDLE handle, PWSTR keyName, ULONG keyNameLength, PVOID data,
                                         ULONG dataLength);
#ifndef WK_USBD_W7_TWO
NTSTATUS NTAPI WkUsbdQueryBusTime(PDEVICE_OBJECT rootHubPdo, PULONG currentFrame);
NTSTATUS NTAPI WkUsbdGetPdoRegistryParameter(PDEVICE_OBJECT pdo, PVOID parameter, ULONG parameterLength,
                                             PWSTR keyName, ULONG keyNameLength);
#endif

#endif
