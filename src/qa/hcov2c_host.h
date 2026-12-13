/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2C_TEST_HOST_H
#define WH_COV2C_TEST_HOST_H

#define FILE_OBJECT WK_TEST_FILE_OBJECT
#define PFILE_OBJECT PWK_TEST_FILE_OBJECT
#include "wkw120_host/ntddk.h"
#undef PFILE_OBJECT
#undef FILE_OBJECT

typedef struct {
    BOOLEAN ReadAccess, WriteAccess, DeleteAccess;
    BOOLEAN SharedRead, SharedWrite, SharedDelete;
} FILE_OBJECT, *PFILE_OBJECT;

#ifndef WINWDM_QA_WDM600_RESOURCE_H   /* else wkw120_host/ntddk.h gave it */
typedef struct {
    ULONG OpenCount, Readers, Writers, Deleters, SharedRead, SharedWrite, SharedDelete;
} SHARE_ACCESS, *PSHARE_ACCESS;
#endif

#define PAGE_SHIFT 12
#define FILE_READ_DATA 1
#define FILE_WRITE_DATA 2
#define FILE_APPEND_DATA 4
#define FILE_EXECUTE 0x20
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_SHARE_DELETE 4
#define DELETE 0x10000
#define READ_CONTROL 0x20000
#define STATUS_SHARING_VIOLATION ((NTSTATUS)0xc0000043L)

extern ULONG WhNtVersion;
BOOLEAN WhNt3RegionIsApproximate(void);
PVOID WhSystemRoutine(const char *name);
PVOID WhResolveImport(const char *module, const char *name);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
void WhFree(PVOID block);
int WhStrICmp(const char *a, const char *b);

#endif
