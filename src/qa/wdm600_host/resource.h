/* Resource descriptor fields used by the WDM 6.00 host fixtures.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WDM600_RESOURCE_H
#define WINWDM_QA_WDM600_RESOURCE_H

#pragma pack(push, 4)
typedef struct {
    UCHAR Type, ShareDisposition;
    USHORT Flags;
    union {
        struct { LARGE_INTEGER Start; ULONG Length; } Memory;
        struct { ULONG Level, Vector; ULONG_PTR Affinity; } Interrupt;
        struct { ULONG DataSize; } DeviceSpecificData;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;
#pragma pack(pop)

typedef struct {
    UCHAR Option, Type, ShareDisposition, Spare1;
    USHORT Flags, Spare2;
    union {
        struct { ULONG Length, Alignment; LARGE_INTEGER MinimumAddress, MaximumAddress; } Memory;
    } u;
} IO_RESOURCE_DESCRIPTOR, *PIO_RESOURCE_DESCRIPTOR;

/* WDK 7.1 wdm.h, shared by the check and set calls. */
typedef struct {
    ULONG OpenCount, Readers, Writers, Deleters, SharedRead, SharedWrite, SharedDelete;
} SHARE_ACCESS, *PSHARE_ACCESS;

#ifndef FILE_SHARE_READ
#define FILE_SHARE_READ 1
#endif

#endif
