/* Log controls shared by the Windows 9x VxDs and KITCHK.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_LOG_H
#define WK_LOG_H

#define WK_TRACE_SETUP 1UL
#define WK_TRACE_IRP   2UL
#define WK_TRACE_TICK  4UL
#define WK_TRACE_ALL   7UL

#define WK_LOG_RING_BYTES 16384UL
#define WK_LOG_MAX_LINE     256UL
#define WK_LOG_PATH_BYTES   260UL

#define WK_LOG_BASE  0x83372C00UL
#define WK_LOG_INFO  (WK_LOG_BASE + 0x00UL)
#define WK_LOG_READ  (WK_LOG_BASE + 0x04UL)
#define WK_LOG_TRACE (WK_LOG_BASE + 0x08UL)
#define WK_LOG_SAVE  (WK_LOG_BASE + 0x0CUL)
#define WK_LOG_CLEAR (WK_LOG_BASE + 0x10UL)
/* The uninstaller's: once this succeeds no save of any kind runs in this
 * Windows session. ERROR_BUSY (170) while a save is under way; retry. */
#define WK_LOG_RETIRE (WK_LOG_BASE + 0x14UL)

typedef struct {
    unsigned long Version;         /* 2 */
    unsigned long RingBytes;
    unsigned long Retained;
    unsigned long Lost;
    unsigned long Trace;
    unsigned long Saves;
    unsigned long SaveErrors;
    unsigned long LastSaveError;
    unsigned long SavedBytes;
    unsigned long Generation;      /* changes at every clear */
} WK_LOG_INFO_REPLY;

/* WK_LOG_READ offsets count from the oldest retained byte. Text read
 * between two WK_LOG_INFO replies with the same Generation and Lost is one
 * snapshot: nothing it covers was cleared or overwritten. */

/* WK_LOG_READ returns raw text up to the output buffer's size. */
typedef struct {
    unsigned long Offset;
} WK_LOG_READ_REQUEST;

/* WK_LOG_TRACE takes one unsigned long mask and optionally returns
 * WK_LOG_INFO_REPLY. */

#endif
