/* IFSMgr adapter for the Windows 9x log.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WKLOGFILE_H
#define WKLOGFILE_H

#include "wkcc.h"

/* IFSMgr_Ring0_FileIO's input registers. The thunk writes back EAX and ECX
 * and returns nonzero if carry was set. */
typedef struct {
    unsigned long Eax, Ebx, Ecx, Edx, Esi;
} WK_FILE_CALL;
typedef unsigned long (WK_CDECL *WK_LOG_IFS_CALL)(WK_FILE_CALL *call);

/* Task time only. The caller serializes saves and passes a null thunk
 * if IFSMgr is unavailable. Pass the same Windows folder each time,
 * including its trailing backslash, so a failed rollback can be retried. */
int WkLogSaveIfs(const char *dir, WK_LOG_IFS_CALL fileCall);
/* Deletes the four log names (WkLogRemove). Same rules as the save. */
int WkLogRemoveIfs(const char *dir, WK_LOG_IFS_CALL fileCall);

#endif
