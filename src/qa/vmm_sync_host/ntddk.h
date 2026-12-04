/* Stand-in WDM declarations for the host test of src/kernel/vxd_sync.c
 * (design record 0025): those of the scheduler, objects and I/O manager's
 * test, and the types the module adds. Sizes are the 64-bit host's; the
 * ERESOURCE stand-in is larger than the x86 one and holds the same state.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_SYNC_NTDDK_H
#define WINWDM_QA_VMM_SYNC_NTDDK_H
#include "../vmm_hio_host/ntddk.h"

typedef struct _SINGLE_LIST_ENTRY { struct _SINGLE_LIST_ENTRY *Next; } SINGLE_LIST_ENTRY, *PSINGLE_LIST_ENTRY;
typedef union _SLIST_HEADER {
    ULONGLONG Alignment[2];
    struct { SINGLE_LIST_ENTRY Next; USHORT Depth; USHORT Sequence; };
} SLIST_HEADER, *PSLIST_HEADER;

typedef struct _ERESOURCE { ULONG_PTR Space[24]; } ERESOURCE, *PERESOURCE;

#endif
