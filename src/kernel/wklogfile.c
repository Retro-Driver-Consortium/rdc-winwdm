/* The log file operations shared by WINWDM.386 and WKW120.VXD.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "wklog.h"
#include "wklogfile.h"

/* Windows 98 SE DDK IFS.H and IFSMGR.INC (vxd_file.c, record 0008). */
#define R0_OPENCREATFILE   0xD500
#define R0_WRITEFILE       0xD601
#define R0_CLOSEFILE       0xD700
#define R0_DELETEFILE      0x4100
#define R0_RENAMEFILE      0x5600
#define R0_FILEATTRIBUTES  0x4300
#define GET_ATTRIBUTES     0
#define ACCESS_WRITEONLY   0x0001
#define SHARE_DENYWRITE    0x0020
#define OPEN_FLAGS_NOCRITERR 0x2000
#define OPEN_FLAGS_COMMIT  0x4000
#define ACTION_CREATEALWAYS    0x12

static unsigned long logPosition;
static WK_LOG_IFS_CALL logIfsCall;

#define ERROR_FILE_NOT_FOUND 2UL
#define ERROR_PATH_NOT_FOUND 3UL

static int logDelete(const char *path)
{
    WK_FILE_CALL call = {0};
    call.Eax = R0_DELETEFILE;
    call.Ecx = 0x06 /* FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM */;
    call.Esi = (unsigned long)path;
    return logIfsCall &&
           (!logIfsCall(&call) || (call.Eax & 0xffffUL) == ERROR_FILE_NOT_FOUND);
}

static int logRename(const char *from, const char *to)
{
    WK_FILE_CALL call = {0};
    /* Windows 95 DDK, IFSMgr_Ring0_FileIO RenameFile: ESI is the
     * source pathname and EDX is the destination pathname. */
    call.Eax = R0_RENAMEFILE;
    call.Esi = (unsigned long)from;
    call.Edx = (unsigned long)to;
    if (!logIfsCall) return WK_LOG_RENAME_FAILED;
    if (!logIfsCall(&call)) return WK_LOG_RENAME_MOVED;
    if ((call.Eax & 0xffffUL) == ERROR_FILE_NOT_FOUND)
        return WK_LOG_RENAME_MISSING;
    return WK_LOG_RENAME_FAILED;
}

static int logCreate(const char *path, unsigned long *handle)
{
    WK_FILE_CALL call = {0};
    call.Eax = R0_OPENCREATFILE;
    call.Ebx = ACCESS_WRITEONLY | SHARE_DENYWRITE | OPEN_FLAGS_NOCRITERR | OPEN_FLAGS_COMMIT;
    call.Edx = ACTION_CREATEALWAYS;
    call.Esi = (unsigned long)path;
    if (!logIfsCall || logIfsCall(&call)) return 0;
    *handle = call.Eax;
    logPosition = 0;
    return 1;
}

static int logWrite(unsigned long handle, const void *data, unsigned long bytes,
                    unsigned long *written)
{
    WK_FILE_CALL call = {0};
    call.Eax = R0_WRITEFILE;
    call.Ebx = handle;
    call.Ecx = bytes;
    call.Edx = logPosition;
    call.Esi = (unsigned long)data;
    if (logIfsCall(&call)) return 0;
    /* The byte count comes back in EAX (the published correction to the
     * Windows 95 DDK page, which says ECX; Windows 95 leaves ECX at the
     * requested length, record 0072). The caller compares it with bytes. */
    *written = call.Eax;
    logPosition += *written;
    return 1;
}

static int logClose(unsigned long handle)
{
    WK_FILE_CALL call = {0};
    call.Eax = R0_CLOSEFILE;
    call.Ebx = handle;
    return !logIfsCall(&call);
}

/* GET_ATTRIBUTES, as vxd_file.c uses it for FileBasicInformation. */
static int logExists(const char *path)
{
    WK_FILE_CALL call = {0};
    unsigned long error;

    call.Eax = R0_FILEATTRIBUTES | GET_ATTRIBUTES;
    call.Esi = (unsigned long)path;
    if (!logIfsCall) return WK_LOG_FILE_UNKNOWN;
    if (!logIfsCall(&call)) return WK_LOG_FILE_PRESENT;
    error = call.Eax & 0xffffUL;
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return WK_LOG_FILE_MISSING;
    return WK_LOG_FILE_UNKNOWN;
}

static const WK_LOG_FILE_OPS logOps = { logDelete, logRename, logCreate, logWrite, logClose,
                                        logExists };

int WkLogSaveIfs(const char *dir, WK_LOG_IFS_CALL fileCall)
{
    logIfsCall = fileCall;
    return WkLogSave(dir, &logOps);
}

int WkLogRemoveIfs(const char *dir, WK_LOG_IFS_CALL fileCall)
{
    logIfsCall = fileCall;
    return WkLogRemove(dir, &logOps);
}
