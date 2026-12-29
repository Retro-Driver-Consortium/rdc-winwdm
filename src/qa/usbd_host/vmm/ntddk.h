/* Extra DDK names used by the Windows 95 USBD host check.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_QA_USBD_VMM_NTDDK_H
#define WK_QA_USBD_VMM_NTDDK_H
#include "../../vmm_reg_host/ntddk.h"
#include <string.h>

#ifndef GUID_DEFINED
#define GUID_DEFINED
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
#endif

typedef enum {
    NonPagedPool, PagedPool, NonPagedPoolMustSucceed, DontUseThisType,
    NonPagedPoolCacheAligned, PagedPoolCacheAligned, NonPagedPoolCacheAlignedMustS
} POOL_TYPE;
#ifndef PASSIVE_LEVEL
#define PASSIVE_LEVEL 0
#endif
#ifndef APC_LEVEL
#define APC_LEVEL 1
#endif
#ifndef PLUGPLAY_REGKEY_DEVICE
#define PLUGPLAY_REGKEY_DEVICE 1
#endif
#ifndef KEY_QUERY_VALUE
#define KEY_QUERY_VALUE 1
#endif
#ifndef STATUS_INVALID_DEVICE_REQUEST
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xc0000010)
#endif
#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBUL)
#endif
#ifndef STATUS_INVALID_DEVICE_STATE
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184)
#endif
#define RtlCopyMemory(p, s, n) memcpy((p), (s), (n))
#endif
