/* Secure device creation shared by the native controls and KMDF.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DEVICESEC_H
#define WK_DEVICESEC_H

#define WK_DEVICESEC_DIAG_SDDL L"D:P(A;;GR;;;SY)(A;;GR;;;BA)"

/* PASSIVE_LEVEL. Types and contract from WDK 7.1 IoCreateDeviceSecure. */
NTSTATUS NTAPI WdmlibIoCreateDeviceSecure(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
    ULONG, ULONG, BOOLEAN, PCUNICODE_STRING, LPCGUID, PDEVICE_OBJECT *);

#endif
