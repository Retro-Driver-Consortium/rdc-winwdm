/* The Windows 9x log that survives a hang (design record 0198): the ring's
 * new text written in place, at named points, into a file made beforehand.
 * Shared by WINWDM.386 and WKW120.VXD, which are never both loaded.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WKHANG_H
#define WKHANG_H

#include "wklogfile.h"

typedef struct {
    unsigned long (*Disable)(void);           /* returns a restore token */
    void (*Restore)(unsigned long token);
    /* Nonzero only with interrupts on, the VMM not reentered and, where the
     * VxD has one, its IRQL at PASSIVE_LEVEL (section 4). */
    int (*MayWrite)(void);
    /* The Windows folder with its trailing backslash, asked at the first
     * write; NULL or empty when it is not known. */
    const char *(*Directory)(void);
    int (*FileSystem)(void);                  /* nonzero when IFSMgr is loaded */
    void (*LogLine)(const char *text);        /* the ring and the debug port */
    WK_LOG_IFS_CALL FileCall;
    /* WINWDM.386's only, NULL in WKW120.VXD, which has no thread for the log
     * and nothing that waits. Wake: more was asked for than is on the disk;
     * neither blocks nor switches. Settled: a write has ended or the log has
     * stopped, and WkHangForEachWaiter's records are to look again. */
    void (*Wake)(void);
    void (*Settled)(void);
    /* What the system still holds of the volume of path put on the disk, after
     * a write whose close succeeded; 0 when refused, and the write with it.
     * NULL in WKW120.VXD (section 4). */
    int (*Flush)(const char *path);
} WK_HANG_ENV;

/* One waiting call's own result (section 4.2), on the caller's stack, linked
 * from WkHangAskFor to WkHangForget. */
#define WK_HANG_OPEN   0       /* not settled, a writer at work */
#define WK_HANG_IDLE   1       /* not settled, no writer at work */
#define WK_HANG_SAVED  2       /* a write that succeeded copied the whole line */
#define WK_HANG_LOST   3       /* cleared or overwritten before it was copied */
#define WK_HANG_ENDED  4       /* a write failed since the asking, the log stopped, or
                                * the writer at work is the log's closed thread */
typedef struct WK_HANG_WAIT {
    struct WK_HANG_WAIT *Next;
    unsigned long First, End;                 /* the line's positions */
    unsigned long Failures;                   /* the count when it asked */
    int Lost;                                 /* a part of it was found gone */
    int Result;                               /* WK_HANG_OPEN, SAVED or LOST */
} WK_HANG_WAIT;

/* The settings of the Diagnostics key, as read: HangLog and HangLogId.
 * WkHangParse says whether HangLog asks for the log (section 5). */
int WkHangParse(unsigned long value, unsigned long type, unsigned long bytes);
/* Turns the log on for this start; id is the NUL-terminated value HangLogId
 * or NULL where it could not be read. Without this call every other
 * function here returns at one test. */
void WkHangStart(const WK_HANG_ENV *env, const char *id);
/* Init_Complete has come: no write is made before it. */
void WkHangReady(void);
/* Nonzero from WkHangStart to the end of the run: the one test the callers
 * make with the log off. */
extern volatile int WkHangActive;
/* A line naming the point, then the ring written up to it. After the log
 * has stopped the line still goes to the ring and the debug port. */
void WkHangPointOn(const char *line);
#define WkHangPoint(line) do { if (WkHangActive) WkHangPointOn(line); } while (0)
/* The ring's text so far put into the file where this caller may write.
 * Returns nonzero when it is all there. */
int WkHangWrite(void);
/* The ring written only when more was asked for than is on the disk: the
 * pumping caller's and the log's thread. A refused write is tried again only
 * for a newer asking. Nonzero when a write succeeded. */
#define WK_HANG_BY_CALLER 1
#define WK_HANG_BY_THREAD 2
int WkHangServe(int writer);
/* The writes begun so far: a change across a call says that it was in the file system. */
unsigned long WkHangBegun(void);
/* Kernel32_Shutdown: the log's thread may not run again. It takes no write
 * from here on; one it has begun keeps its claim until it returns, and no
 * waiting call depends on it. */
void WkHangCloseThread(void);
int WkHangThreadClosed(void);
/* The line logged and asked for, its record linked, in one step. */
void WkHangAskFor(WK_HANG_WAIT *wait, const char *line);
int WkHangWaitState(const WK_HANG_WAIT *wait);
void WkHangForget(WK_HANG_WAIT *wait);
void WkHangForEachWaiter(void (*each)(WK_HANG_WAIT *wait));
int WkHangRetire(void);                 /* 0 while a write is under way */
/* System_Exit, after its last point: no write from here on. */
void WkHangStop(void);

#endif
