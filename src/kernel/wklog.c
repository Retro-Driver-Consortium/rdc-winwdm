/* Log ring and file saving for the Windows 9x VxDs.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "wklog.h"

static WK_LOG_ENV WkLogEnv;
static unsigned char WkLogRing[WK_LOG_RING_BYTES];
static unsigned long WkLogNext;
static unsigned long WkLogRetained;
static unsigned long WkLogLost;
static unsigned long WkLogEnd;             /* bytes ever logged, never turned back by a clear */
static unsigned long WkLogGeneration;
static unsigned long WkLogSaves;
static unsigned long WkLogSaveErrors;
static unsigned long WkLogLastSaveError;
static unsigned long WkLogSavedBytes;
static int WkLogLineStart;
static unsigned long WkLogLastStamp;
static int WkLogRotated;
static unsigned int WkLogMoves;
static int WkLogAutoSave;

#define WK_LOG_OLD_SAVED  1U
#define WK_LOG_LOG_MOVED  2U
volatile unsigned long WkLogTrace = 0;

void WkLogInit(const WK_LOG_ENV *env)
{
    WkLogEnv.Milliseconds = env->Milliseconds;
    WkLogEnv.Disable = env->Disable;
    WkLogEnv.Restore = env->Restore;
    WkLogClear();
    WkLogEnd = 0;
    WkLogSaves = 0;
    WkLogSaveErrors = 0;
    WkLogLastSaveError = 0;
    WkLogSavedBytes = 0;
    WkLogRotated = 0;
    WkLogMoves = 0;
    WkLogTrace = 0;
    WkLogAutoSave = 0;
}

void WkLogSetAutoSave(int on)
{
    WkLogAutoSave = on != 0;
}

int WkLogGetAutoSave(void)
{
    return WkLogAutoSave;
}

void WkLogSetTrace(unsigned long mask)
{
    WkLogTrace = mask & WK_TRACE_ALL;
}

unsigned long WkLogGetTrace(void)
{
    return WkLogTrace;
}

#define WK_LOG_STAMP_BYTES 11U

static void WkLogCopy(char *dest, const char *source, unsigned long bytes)
{
    unsigned long i;

    for (i = 0; i < bytes; ++i)
        dest[i] = source[i];
}

static unsigned long WkLogCopyRing(unsigned long next, const char *source,
                                   unsigned long bytes)
{
    unsigned long first = WK_LOG_RING_BYTES - next;

    if (bytes < first)
        first = bytes;
    WkLogCopy((char *)WkLogRing + next, source, first);
    if (first < bytes)
        WkLogCopy((char *)WkLogRing, source + first, bytes - first);
    return (next + bytes) % WK_LOG_RING_BYTES;
}

void WkLogWrite(const char *text)
{
    static const char hex[] = "0123456789abcdef";
    static const char cut[] = "[cut]";
    char record[WK_LOG_MAX_RECORD];
    unsigned short stamps[WK_LOG_MAX_RECORD / WK_LOG_STAMP_BYTES];
    char stamp[WK_LOG_STAMP_BYTES];
    unsigned long stampCount, size, start, pos, next, overflow;
    unsigned long ms, i, token;
    int lineStart;

    if (text[0] == '\0')
        return;

    /* Prepare the text and reserve stamp slots before masking. The first
     * slot can be skipped if the preceding record left a line open. */
    size = 0;
    stampCount = 0;
    lineStart = 1;
    for (i = 0; i < WK_LOG_MAX_LINE && text[i] != '\0'; ++i) {
        if (size + 1 + (lineStart ? WK_LOG_STAMP_BYTES : 0)
            > sizeof(record) - WK_LOG_STAMP_BYTES - (sizeof(cut) - 1))
            break;
        if (lineStart) {
            stamps[stampCount++] = (unsigned short)size;
            size += WK_LOG_STAMP_BYTES;
        }
        record[size++] = text[i];
        lineStart = (text[i] == '\n');
    }
    if (text[i] != '\0') {
        if (lineStart) {
            stamps[stampCount++] = (unsigned short)size;
            size += WK_LOG_STAMP_BYTES;
        }
        WkLogCopy(record + size, cut, sizeof(cut) - 1);
        size += sizeof(cut) - 1;
        lineStart = 0;
    }

    token = WkLogEnv.Disable();
    ms = WkLogEnv.Milliseconds ? WkLogEnv.Milliseconds() & 0xffffffffUL : 0;
    if (ms < WkLogLastStamp)
        ms = WkLogLastStamp;
    start = WkLogLineStart ? 0 : WK_LOG_STAMP_BYTES;
    next = WkLogNext;
    pos = start;
    if (start == 0 || stampCount > 1) {
        WkLogLastStamp = ms;
        stamp[0] = '[';
        for (i = 8; i != 0; --i) {
            stamp[i] = hex[ms & 15UL];
            ms >>= 4;
        }
        stamp[9] = ']';
        stamp[10] = ' ';
        for (i = (start != 0); i < stampCount; ++i) {
            next = WkLogCopyRing(next, record + pos, stamps[i] - pos);
            next = WkLogCopyRing(next, stamp, sizeof(stamp));
            pos = stamps[i] + sizeof(stamp);
        }
    }

    /* Copy each byte directly to the ring once, then account for any
     * overwritten bytes as a single record. */
    WkLogNext = WkLogCopyRing(next, record + pos, size - pos);
    size -= start;
    WkLogEnd = (WkLogEnd + size) & 0xffffffffUL;
    overflow = WK_LOG_RING_BYTES - WkLogRetained;
    if (size > overflow) {
        WkLogLost += size - overflow;
        WkLogRetained = WK_LOG_RING_BYTES;
    } else {
        WkLogRetained += size;
    }
    WkLogLineStart = lineStart;
    WkLogEnv.Restore(token);
}

unsigned long WkLogRead(unsigned long offset, void *out, unsigned long max,
                       unsigned long *total)
{
    unsigned char *dest = (unsigned char *)out;
    unsigned long token;
    unsigned long generation;
    unsigned long lost;
    unsigned long overwritten;
    unsigned long pos;
    unsigned long remaining;
    unsigned long copied;
    unsigned long chunk;
    unsigned long i;

    token = WkLogEnv.Disable();
    *total = WkLogRetained;
    generation = WkLogGeneration;
    lost = WkLogLost;
    remaining = 0;
    if (offset < WkLogRetained)
        remaining = WkLogRetained - offset;
    if (remaining > max)
        remaining = max;

    copied = 0;
    while (copied < remaining) {
        chunk = remaining - copied;
        if (chunk > 256UL)
            chunk = 256UL;

        /* Keep offsets relative to the original oldest byte. Stop if
         * the requested bytes have been cleared or overwritten. */
        overwritten = WkLogLost - lost;
        if (WkLogGeneration != generation || overwritten > offset + copied)
            break;
        pos = (WkLogNext + WK_LOG_RING_BYTES - WkLogRetained
               + offset + copied - overwritten) % WK_LOG_RING_BYTES;
        for (i = 0; i < chunk; ++i) {
            dest[copied + i] = WkLogRing[pos];
            pos = (pos + 1) % WK_LOG_RING_BYTES;
        }
        copied += chunk;
        if (copied < remaining) {
            WkLogEnv.Restore(token);
            token = WkLogEnv.Disable();
        }
    }
    WkLogEnv.Restore(token);
    return copied;
}

unsigned long WkLogPosition(void)
{
    unsigned long token = WkLogEnv.Disable();
    unsigned long end = WkLogEnd;

    WkLogEnv.Restore(token);
    return end;
}

unsigned long WkLogReadAt(unsigned long *position, unsigned long end, void *out,
                          unsigned long max, unsigned long *lost)
{
    unsigned char *dest = (unsigned char *)out;
    unsigned long token, behind, count, asked, pos, i;

    *lost = 0;
    /* Positions wrap: a distance above half the range is one behind end. */
    count = (end - *position) & 0xffffffffUL;
    if (count == 0 || count > 0x7fffffffUL)
        return 0;
    asked = count;
    if (count > max)
        count = max;
    /* The mask is held for one short copy only, as in WkLogRead. */
    if (count > 256UL)
        count = 256UL;
    token = WkLogEnv.Disable();
    behind = (WkLogEnd - *position) & 0xffffffffUL;
    if (behind > WkLogRetained) {
        /* A clear or an overwrite may reach past end: only what was
         * asked for is this write's loss, the rest the next one's. */
        *lost = behind - WkLogRetained;
        if (*lost > asked)
            *lost = asked;
        *position = (*position + *lost) & 0xffffffffUL;
        WkLogEnv.Restore(token);
        return 0;
    }
    pos = (WkLogNext + WK_LOG_RING_BYTES - behind) % WK_LOG_RING_BYTES;
    for (i = 0; i < count; ++i) {
        dest[i] = WkLogRing[pos];
        pos = (pos + 1) % WK_LOG_RING_BYTES;
    }
    *position = (*position + count) & 0xffffffffUL;
    WkLogEnv.Restore(token);
    return count;
}

void WkLogClear(void)
{
    unsigned long token = WkLogEnv.Disable();

    WkLogNext = 0;
    WkLogRetained = 0;
    WkLogLost = 0;
    WkLogLineStart = 1;
    WkLogLastStamp = 0;
    ++WkLogGeneration;
    WkLogEnv.Restore(token);
}

void WkLogInfo(WK_LOG_INFO_REPLY *reply)
{
    unsigned long token = WkLogEnv.Disable();

    reply->Version = 2;
    reply->RingBytes = WK_LOG_RING_BYTES;
    reply->Retained = WkLogRetained;
    reply->Lost = WkLogLost;
    reply->Trace = WkLogTrace;
    reply->Saves = WkLogSaves;
    reply->SaveErrors = WkLogSaveErrors;
    reply->LastSaveError = WkLogLastSaveError;
    reply->SavedBytes = WkLogSavedBytes;
    reply->Generation = WkLogGeneration;
    WkLogEnv.Restore(token);
}

static unsigned long WkLogLostLine(char *out, unsigned long lost)
{
    static const char prefix[] = "WINWDM: log lost ";
    static const char suffix[] = " bytes\r\n";
    char digits[sizeof(unsigned long) * 3];
    unsigned long count;
    unsigned long pos;
    unsigned long i;

    count = 0;
    do {
        digits[count++] = (char)('0' + lost % 10UL);
        lost /= 10UL;
    } while (lost != 0);

    pos = 0;
    for (i = 0; i < sizeof(prefix) - 1; ++i)
        out[pos++] = prefix[i];
    while (count != 0)
        out[pos++] = digits[--count];
    for (i = 0; i < sizeof(suffix) - 1; ++i)
        out[pos++] = suffix[i];
    return pos;
}

/* Undo completed moves in reverse order. If the filesystem refuses an
 * undo, leave both copies in place and retry the undo before another save. */
static int WkLogUndo(const WK_LOG_FILE_OPS *ops, const char *logPath,
                    const char *oldPath, const char *backupPath)
{
    const char *previousPath = WkLogRotated ? backupPath : oldPath;

    if (WkLogMoves & WK_LOG_LOG_MOVED) {
        if (ops->Rename(previousPath, logPath) != WK_LOG_RENAME_MOVED)
            return 0;
        WkLogMoves &= ~WK_LOG_LOG_MOVED;
    }
    if (WkLogMoves & WK_LOG_OLD_SAVED) {
        if (ops->Rename(backupPath, oldPath) != WK_LOG_RENAME_MOVED)
            return 0;
        WkLogMoves &= ~WK_LOG_OLD_SAVED;
    }
    return 1;
}

/* Finish or undo a publish that an earlier run left part done, before NEW
 * can be reused. Moves start only after NEW is written and closed, and BAK
 * exists only while a publish is in progress. So with BAK present:
 * - LOG missing: the run stopped after moving LOG aside; NEW, if present,
 *   is complete and newest and becomes LOG (otherwise BAK does). BAK goes.
 * - LOG and NEW present, OLD missing: the run stopped after moving OLD to
 *   BAK on its first save; BAK goes back to OLD.
 * - otherwise BAK is a copy that a finished publish could not delete.
 * Nothing is deleted while it may be the only copy of a published log. */
static unsigned long WkLogRecover(const WK_LOG_FILE_OPS *ops,
                                  const char *logPath, const char *oldPath,
                                  const char *newPath, const char *backupPath)
{
    int haveBackup, haveLog, haveNew, haveOld;

    haveBackup = ops->Exists(backupPath);
    haveLog = ops->Exists(logPath);
    if (haveBackup == WK_LOG_FILE_UNKNOWN || haveLog == WK_LOG_FILE_UNKNOWN)
        return 9;
    /* NEW matters only with BAK present, or with LOG missing. */
    haveNew = WK_LOG_FILE_MISSING;
    if (haveBackup == WK_LOG_FILE_PRESENT || haveLog == WK_LOG_FILE_MISSING) {
        haveNew = ops->Exists(newPath);
        if (haveNew == WK_LOG_FILE_UNKNOWN)
            return 9;
    }
    if (haveBackup == WK_LOG_FILE_MISSING) {
        /* No BAK, LOG missing, NEW present, before this run's first save:
         * either a first save with no earlier OLD stopped after moving LOG
         * to OLD, or a first save with no LOG stopped while writing NEW.
         * OLD back to LOG undoes the first and changes nothing in the
         * second (this run's first save moves it back). */
        if (WkLogRotated || haveLog != WK_LOG_FILE_MISSING ||
            haveNew != WK_LOG_FILE_PRESENT)
            return 0;
        haveOld = ops->Exists(oldPath);
        if (haveOld == WK_LOG_FILE_UNKNOWN)
            return 9;
        if (haveOld == WK_LOG_FILE_PRESENT &&
            ops->Rename(oldPath, logPath) != WK_LOG_RENAME_MOVED)
            return 9;
        return 0;
    }
    if (haveLog == WK_LOG_FILE_MISSING) {
        if (ops->Rename(haveNew == WK_LOG_FILE_PRESENT ? newPath : backupPath,
                        logPath) != WK_LOG_RENAME_MOVED)
            return 9;
        if (haveNew != WK_LOG_FILE_PRESENT)
            return 0;
    } else if (haveNew == WK_LOG_FILE_PRESENT) {
        haveOld = ops->Exists(oldPath);
        if (haveOld == WK_LOG_FILE_UNKNOWN)
            return 9;
        if (haveOld == WK_LOG_FILE_MISSING)
            return ops->Rename(backupPath, oldPath) == WK_LOG_RENAME_MOVED ? 0 : 9;
    }
    return ops->Delete(backupPath) ? 0 : 1;
}

static unsigned long WkLogPublish(const WK_LOG_FILE_OPS *ops,
                                  const char *logPath, const char *oldPath,
                                  const char *newPath, const char *backupPath)
{
    int result;

    /* WkLogRecover left no backup; a refused delete stops here. */
    if (!ops->Delete(backupPath))
        return 1;

    if (!WkLogRotated) {
        /* With no prior LOG, OLD stays where it is. */
        result = ops->Exists(logPath);
        if (result == WK_LOG_FILE_UNKNOWN)
            return 2;
        if (result == WK_LOG_FILE_PRESENT) {
            result = ops->Rename(oldPath, backupPath);
            if (result == WK_LOG_RENAME_FAILED)
                return 2;
            if (result == WK_LOG_RENAME_MOVED)
                WkLogMoves |= WK_LOG_OLD_SAVED;
            if (ops->Rename(logPath, oldPath) != WK_LOG_RENAME_MOVED)
                return 2;
            WkLogMoves |= WK_LOG_LOG_MOVED;
        }
    } else {
        result = ops->Rename(logPath, backupPath);
        if (result == WK_LOG_RENAME_FAILED)
            return 2;
        if (result == WK_LOG_RENAME_MOVED)
            WkLogMoves |= WK_LOG_LOG_MOVED;
    }

    if (ops->Rename(newPath, logPath) != WK_LOG_RENAME_MOVED)
        return 8;
    WkLogMoves = 0;
    WkLogRotated = 1;
    /* The new log is published. If cleanup fails, the next save tries again. */
    (void)ops->Delete(backupPath);
    return 0;
}

static const char WkLogNames[4][11] = {
    "WINWDM.LOG", "WINWDM.OLD", "WINWDM.NEW", "WINWDM.BAK"
};

/* The directory with a trailing backslash, no longer than 200 bytes. */
static unsigned long WkLogDirLength(const char *dir)
{
    unsigned long length = 0;

    while (length < 200UL && dir[length] != '\0')
        ++length;
    if (length == 0 || dir[length] != '\0' || dir[length - 1] != '\\')
        return 0;
    return length;
}

int WkLogRemove(const char *dir, const WK_LOG_FILE_OPS *ops)
{
    char path[WK_LOG_PATH_BYTES];
    unsigned long length = WkLogDirLength(dir);
    unsigned long i, j;
    int removed = 1;

    if (length == 0)
        return 0;
    for (i = 0; i < length; ++i)
        path[i] = dir[i];
    /* All four are tried even if one is refused. */
    for (j = 0; j < 4; ++j) {
        for (i = 0; i < sizeof(WkLogNames[j]); ++i)
            path[length + i] = WkLogNames[j][i];
        if (!ops->Delete(path))
            removed = 0;
    }
    return removed;
}

int WkLogSave(const char *dir, const WK_LOG_FILE_OPS *ops)
{
    static const char *const errors[] = {
        "WINWDM: log save could not delete WINWDM.BAK\r\n",
        "WINWDM: log save could not move the previous log\r\n",
        "WINWDM: log save could not create WINWDM.NEW\r\n",
        "WINWDM: log save could not write WINWDM.NEW\r\n",
        "WINWDM: log save could not close WINWDM.NEW\r\n",
        "WINWDM: log save has no usable Windows directory\r\n",
        "WINWDM: log save was overtaken by new log data or a clear\r\n",
        "WINWDM: log save could not publish WINWDM.NEW\r\n",
        "WINWDM: log save could not restore the previous log files\r\n"
    };
    char logPath[WK_LOG_PATH_BYTES];
    char oldPath[WK_LOG_PATH_BYTES];
    char newPath[WK_LOG_PATH_BYTES];
    char backupPath[WK_LOG_PATH_BYTES];
    char buffer[256];
    unsigned long length;
    unsigned long i;
    unsigned long handle;
    unsigned long token;
    unsigned long retained;
    unsigned long generation;
    unsigned long lost;
    unsigned long total;
    unsigned long offset;
    unsigned long bytes;
    unsigned long written;
    unsigned long count;
    unsigned long error;

    error = 0;
    written = 0;
    length = WkLogDirLength(dir);
    if (length == 0) {
        error = 6;
        goto done;
    }
    for (i = 0; i < length; ++i) {
        logPath[i] = dir[i];
        oldPath[i] = dir[i];
        newPath[i] = dir[i];
        backupPath[i] = dir[i];
    }
    for (i = 0; i < sizeof(WkLogNames[0]); ++i) {
        logPath[length + i] = WkLogNames[0][i];
        oldPath[length + i] = WkLogNames[1][i];
        newPath[length + i] = WkLogNames[2][i];
        backupPath[length + i] = WkLogNames[3][i];
    }

    /* This run's own unfinished moves first; then what an earlier run left. */
    if (!WkLogUndo(ops, logPath, oldPath, backupPath)) {
        error = 9;
        goto done;
    }
    error = WkLogRecover(ops, logPath, oldPath, newPath, backupPath);
    if (error != 0)
        goto done;
    if (!ops->Create(newPath, &handle)) {
        error = 3;
        goto done;
    }

    token = WkLogEnv.Disable();
    retained = WkLogRetained;
    generation = WkLogGeneration;
    lost = WkLogLost;
    WkLogEnv.Restore(token);

    if (lost != 0) {
        bytes = WkLogLostLine(buffer, lost);
        if (!ops->Write(handle, buffer, bytes, &count) || count != bytes)
            error = 4;
        else
            written = bytes;
    }

    for (offset = 0; error == 0 && offset < retained; offset += bytes) {
        bytes = retained - offset;
        if (bytes > sizeof(buffer))
            bytes = sizeof(buffer);
        /* Keep every chunk relative to the same oldest byte. A single
         * WkLogRead chunk keeps the mask held until the copy is complete. */
        token = WkLogEnv.Disable();
        if (WkLogGeneration != generation || WkLogLost - lost > offset) {
            WkLogEnv.Restore(token);
            error = 7;
            break;
        }
        bytes = WkLogRead(offset - (WkLogLost - lost), buffer, bytes, &total);
        WkLogEnv.Restore(token);
        if (!ops->Write(handle, buffer, bytes, &count) || count != bytes)
            error = 4;
        else
            written += bytes;
    }
    if (!ops->Close(handle) && error == 0)
        error = 5;
    if (error == 0) {
        error = WkLogPublish(ops, logPath, oldPath, newPath, backupPath);
        if (error != 0 && !WkLogUndo(ops, logPath, oldPath, backupPath))
            error = 9;
    }

done:
    token = WkLogEnv.Disable();
    if (error != 0) {
        ++WkLogSaveErrors;
        WkLogLastSaveError = error;
    } else {
        ++WkLogSaves;
        WkLogSavedBytes = written;
    }
    WkLogEnv.Restore(token);

    if (error != 0)
        WkLogWrite(errors[error - 1]);
    return error == 0;
}

int WkLogParseTrace(unsigned long value, unsigned long type,
                    unsigned long bytes, unsigned long *mask)
{
    if (type == 4UL && bytes == 4UL && (value & ~WK_TRACE_ALL) == 0) {
        *mask = value;
        return 1;
    }
    *mask = 0;
    return 0;
}

int WkLogParseAutoSave(unsigned long value, unsigned long type,
                       unsigned long bytes, int *on)
{
    *on = 0;
    if (type != 4UL || bytes != 4UL || value > 1UL)
        return 0;
    *on = value == 1UL;
    return 1;
}
