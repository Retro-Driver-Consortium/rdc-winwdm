/* Host model of the XP DDK device-description callback ABI.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WDXPBUSQUERY_MODEL_H
#define WINWDM_QA_WDXPBUSQUERY_MODEL_H
#define REG_SZ 1
typedef enum { ArcSystem = 0, DiskController = 13, MaximumType = 41 } CONFIGURATION_TYPE, *PCONFIGURATION_TYPE;
typedef enum {
    IoQueryDeviceIdentifier, IoQueryDeviceConfigurationData,
    IoQueryDeviceComponentInformation, IoQueryDeviceMaxData
} IO_QUERY_DEVICE_DATA_FORMAT;
typedef struct {
    ULONG TitleIndex, Type, DataOffset, DataLength, NameLength;
    WCHAR Name[1];
} KEY_VALUE_FULL_INFORMATION, *PKEY_VALUE_FULL_INFORMATION;
typedef NTSTATUS (*PIO_QUERY_DEVICE_ROUTINE)(PVOID, PUNICODE_STRING, INTERFACE_TYPE, ULONG,
    PKEY_VALUE_FULL_INFORMATION *, CONFIGURATION_TYPE, ULONG, PKEY_VALUE_FULL_INFORMATION *,
    CONFIGURATION_TYPE, ULONG, PKEY_VALUE_FULL_INFORMATION *);
#endif
