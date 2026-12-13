/* Stand-in WDM declarations for the host test of the gateway (src/kernel/
 * vxd_gate.c, design record 0029): those of qa/vmm_file_host/ntddk.h, which
 * the files, the hosted I/O manager, the scheduler and the objects it is
 * linked with take, and the few the gateway adds.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_GATE_NTDDK_H
#define WINWDM_QA_VMM_GATE_NTDDK_H
#include "../vmm_file_host/ntddk.h"

#define FILE_ANY_ACCESS 0
#define FILE_READ_ACCESS 1
#define FILE_WRITE_ACCESS 2
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023L)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011L)
#define STATUS_DEVICE_DOES_NOT_EXIST ((NTSTATUS)0xc00000c0L)

#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005L)
#define STATUS_INVALID_USER_BUFFER ((NTSTATUS)0xc00000e8L)
#define STATUS_INVALID_BUFFER_SIZE ((NTSTATUS)0xc0000206L)
#define STATUS_NOT_FOUND ((NTSTATUS)0xc0000225L)
#define STATUS_NO_MATCH ((NTSTATUS)0xc0000272L)
#define MDL_PAGES_LOCKED 0x0002

typedef struct {
    ULONG Data1;
    USHORT Data2, Data3;
    UCHAR Data4[8];
} GUID;
#endif
