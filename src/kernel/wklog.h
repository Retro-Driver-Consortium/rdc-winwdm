/* Log ring for the Windows 9x VxDs.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WKLOG_H
#define WKLOG_H

#include "wk_log.h"

typedef struct {
    unsigned long (*Milliseconds)(void);          /* Optional. */
    unsigned long (*Disable)(void);               /* Returns a restore token. */
    void (*Restore)(unsigned long token);
} WK_LOG_ENV;

/* Rename never replaces a destination and distinguishes a missing source. */
#define WK_LOG_RENAME_FAILED  0
#define WK_LOG_RENAME_MOVED   1
#define WK_LOG_RENAME_MISSING 2

/* Exists answers whether a name is there, or that it could not tell. */
#define WK_LOG_FILE_MISSING   0
#define WK_LOG_FILE_PRESENT   1
#define WK_LOG_FILE_UNKNOWN   2

/* The other operations return nonzero on success. Write reports its count. */
typedef struct {
    int (*Delete)(const char *path);                /* Missing file is OK. */
    int (*Rename)(const char *from, const char *to);
    int (*Create)(const char *path, unsigned long *handle);
    int (*Write)(unsigned long handle, const void *data, unsigned long bytes,
                 unsigned long *written);
    int (*Close)(unsigned long handle);
    int (*Exists)(const char *path);
} WK_LOG_FILE_OPS;

void WkLogInit(const WK_LOG_ENV *env);
extern volatile unsigned long WkLogTrace;
void WkLogSetTrace(unsigned long mask);
unsigned long WkLogGetTrace(void);
/* One atomic append. At most WK_LOG_MAX_RECORD bytes are copied to the
 * ring under one interrupt mask, including line stamps and any [cut] marker.
 * Line stamps use the append-time clock and saturate on a backward sample
 * (including wrap) until the clock catches up or the ring is cleared. */
#define WK_LOG_MAX_RECORD (WK_LOG_MAX_LINE + 27UL)
void WkLogWrite(const char *text);
unsigned long WkLogRead(unsigned long offset, void *out, unsigned long max,
                       unsigned long *total);
/* The count of bytes ever logged in this start, modulo 2^32: a clear does not
 * turn it back (record 0198, section 3). */
unsigned long WkLogPosition(void);
/* The text from *position to end, at most max bytes, *position moved past
 * what was copied. Text no longer in the ring, overwritten or cleared, is
 * passed over: its count goes to *lost and nothing is copied by that call.
 * Returns 0 with *lost 0 at end. */
unsigned long WkLogReadAt(unsigned long *position, unsigned long end, void *out,
                          unsigned long max, unsigned long *lost);
void WkLogClear(void);
void WkLogInfo(WK_LOG_INFO_REPLY *reply);
/* The directory includes a trailing backslash. */
int WkLogSave(const char *dir, const WK_LOG_FILE_OPS *ops);
int WkLogParseTrace(unsigned long value, unsigned long type,
                    unsigned long bytes, unsigned long *mask);
/* The automatic save at shutdown and restart is off unless the DWORD
 * Diagnostics value AutoSave is 1 (record 0093, section 4). Parse returns
 * 0 for a value that is not a four-byte DWORD of 0 or 1. */
int WkLogParseAutoSave(unsigned long value, unsigned long type,
                       unsigned long bytes, int *on);
void WkLogSetAutoSave(int on);
int WkLogGetAutoSave(void);
/* Deletes the four names a save uses; returns nonzero if all are gone. */
int WkLogRemove(const char *dir, const WK_LOG_FILE_OPS *ops);

#endif
