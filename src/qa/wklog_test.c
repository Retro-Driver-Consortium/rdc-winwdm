/* Host test of the 9x log ring (src/kernel/wklog.c, design record 0093,
 * sections 2 to 4): stamps, wrap and lost count, a cut line, bounded reads,
 * the trace mask and its registry value, and recoverable file publication
 * against a fake file layer.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "wklog.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static unsigned long clockMs = 0x1234;
static int disabled, maskedCalls, interruptBeforeMask, interruptInClock;
static int measureAppend, unmaskedSamples, badRestores;
static unsigned long appendedUnderMask;

static void interruptWriter(void)
{
    ++clockMs;
    WkLogWrite("interrupt first\r\ninterrupt second\r\n");
}

static unsigned long msNow(void)
{
    unsigned long sample = clockMs;

    if (disabled == 0)
        ++unmaskedSamples;
    if (interruptInClock) {
        interruptInClock = 0;
        interruptWriter();
    }
    return sample;
}

static unsigned long disableIrq(void)
{
    unsigned long previous;

    if (interruptBeforeMask) {
        interruptBeforeMask = 0;
        CHECK(disabled == 0);
        interruptWriter();
    }
    previous = (unsigned long)disabled;
    ++maskedCalls;
    ++disabled;
    return previous;
}

static void restoreIrq(unsigned long previous)
{
    WK_LOG_INFO_REPLY info;

    if (disabled != (int)previous + 1)
        ++badRestores;
    if (measureAppend) {
        measureAppend = 0;
        WkLogInfo(&info);
        appendedUnderMask = info.Retained + info.Lost;
    }
    disabled = (int)previous;
}

static const WK_LOG_ENV env = { msNow, disableIrq, restoreIrq };

static char all[WK_LOG_RING_BYTES + 512];
static unsigned long readAll(void)
{
    unsigned long total = 0, got = WkLogRead(0, all, sizeof(all) - 1, &total);
    all[got] = 0;
    return got;
}

static void testNestedWriter(void)
{
    static const char expected[] =
        "[00001235] interrupt first\r\n[00001235] interrupt second\r\n"
        "[00001235] outer first\r\n[00001235] outer second\r\n";
    char dense[WK_LOG_MAX_LINE + 1];
    unsigned long got;
    int inClock;

    for (inClock = 0; inClock <= 1; ++inClock) {
        WkLogClear();
        clockMs = 0x1234;
        interruptBeforeMask = !inClock;
        interruptInClock = inClock;
        WkLogWrite("outer first\r\nouter second\r\n");
        readAll();
        CHECK(!strcmp(all, expected));
        CHECK(disabled == 0);
    }

    /* A wrapped clock stays non-decreasing, and clear resets the floor. */
    WkLogClear();
    clockMs = 0xffffffffUL;
    WkLogWrite("before wrap\n");
    clockMs = 0;
    WkLogWrite("after wrap\n");
    readAll();
    CHECK(!strcmp(all, "[ffffffff] before wrap\n[ffffffff] after wrap\n"));
    WkLogClear();
    WkLogWrite("after clear\n");
    readAll();
    CHECK(!strcmp(all, "[00000000] after clear\n"));

    WkLogClear();
    memset(dense, '\n', sizeof(dense) - 1);
    dense[sizeof(dense) - 1] = 0;
    maskedCalls = 0;
    measureAppend = 1;
    WkLogWrite(dense);
    CHECK(maskedCalls == 2); /* One append plus the measuring WkLogInfo. */
    CHECK(appendedUnderMask <= WK_LOG_MAX_RECORD);
    got = readAll();
    CHECK(got == appendedUnderMask);
    CHECK(got >= 16 && !strcmp(all + got - 16, "[00000000] [cut]"));
    CHECK(disabled == 0);
}

/* The fake models distinct files and non-replacing renames. */
enum { LOG, OLD, NEW, BAK, FILES };
enum { FAIL_DELETE = 1, FAIL_MOVE, FAIL_CREATE, FAIL_SHORT, FAIL_CLOSE,
       FAIL_PUBLISH = 8, FAIL_BACKUP = 10, FAIL_WRITE, FAIL_UNDO,
       FAIL_LATE_SHORT, FAIL_CLEANUP, FAIL_UNDO_OLD, FAIL_UNDO_LATER };
static const char dir[] = "C:\\WINDOWS\\";
static const char *const names[] = { "WINWDM.LOG", "WINWDM.OLD", "WINWDM.NEW", "WINWDM.BAK" };
static const char previousLog[] = "previous run\r\n";
static const char previousOld[] = "older run\r\n";
static struct {
    int exists;
    unsigned long length;
    char data[WK_LOG_RING_BYTES + 512];
} files[FILES];
static char calls[2048];
static int failStep, failUndo, opened, failExists;
static unsigned long writeCalls;
/* A power loss: after this many changing file calls, every call fails
 * and changes nothing. Zero means no power loss. */
static int crashAfter, changingCalls;
/* Set: at Create, the published log must be back under LOG. */
static const char *logAtCreate;

static int crashed(void)
{
    ++changingCalls;
    return crashAfter >= 0 && changingCalls > crashAfter;
}

static int fileIndex(const char *path)
{
    int i;

    CHECK(!strncmp(path, dir, sizeof(dir) - 1));
    for (i = 0; i < FILES; ++i)
        if (!strcmp(path + sizeof(dir) - 1, names[i]))
            return i;
    CHECK(0);
    return NEW;
}

static void note(const char *s)
{
    strcat(calls, s);
    strcat(calls, ";");
}

static int fDelete(const char *path)
{
    int file = fileIndex(path);

    CHECK(!opened);
    CHECK(file == BAK);
    note("delete");
    if (crashed())
        return 0;
    if ((failStep == FAIL_DELETE && files[file].exists) ||
        (failStep == FAIL_CLEANUP && !files[NEW].exists))
        return 0;
    files[file].exists = 0;
    return 1;
}

static int fRename(const char *from, const char *to)
{
    int source = fileIndex(from);
    int dest = fileIndex(to);
    char move[16];

    CHECK(!opened);
    sprintf(move, "%s>%s", names[source] + 7, names[dest] + 7);
    note(move);
    if (crashed())
        return WK_LOG_RENAME_FAILED;
    if ((source == LOG && dest != NEW && failStep == FAIL_MOVE) ||
        (source == OLD && dest == BAK && failStep == FAIL_BACKUP) ||
        (source == NEW && dest == LOG && failStep == FAIL_PUBLISH) ||
        (source == OLD && dest == LOG && failUndo == FAIL_UNDO) ||
        (source == BAK && dest == OLD && failUndo == FAIL_UNDO_OLD) ||
        (source == BAK && dest == LOG && failUndo == FAIL_UNDO_LATER))
        return WK_LOG_RENAME_FAILED;
    if (!files[source].exists)
        return WK_LOG_RENAME_MISSING;
    if (files[dest].exists)
        return WK_LOG_RENAME_FAILED;
    files[dest] = files[source];
    files[source].exists = 0;
    return WK_LOG_RENAME_MOVED;
}

static int fCreate(const char *path, unsigned long *handle)
{
    int file = fileIndex(path);

    CHECK(!opened);
    CHECK(file == NEW);
    note("create");
    if (logAtCreate) {
        CHECK(files[LOG].exists && strstr(files[LOG].data, logAtCreate) != NULL);
        logAtCreate = NULL;
    }
    if (crashed() || failStep == FAIL_CREATE)
        return 0;
    opened = 1;
    files[file].exists = 1;
    files[file].length = 0;
    files[file].data[0] = 0;
    *handle = 7;
    writeCalls = 0;
    return 1;
}

static int fWrite(unsigned long h, const void *data, unsigned long bytes,
                  unsigned long *written)
{
    CHECK(opened && h == 7);
    CHECK(bytes <= 512 && bytes > 0);
    ++writeCalls;
    if (crashed() && crashAfter + 1 == changingCalls && bytes > 1) {
        /* The power goes during this write: part of it reaches the disk. */
        bytes /= 2;
        memcpy(files[NEW].data + files[NEW].length, data, bytes);
        files[NEW].length += bytes;
        files[NEW].data[files[NEW].length] = 0;
        return 0;
    }
    if (crashAfter >= 0 && changingCalls > crashAfter)
        return 0;
    if (failStep == FAIL_WRITE)
        return 0;
    if (failStep == FAIL_SHORT || (failStep == FAIL_LATE_SHORT && writeCalls == 2))
        --bytes;
    memcpy(files[NEW].data + files[NEW].length, data, bytes);
    files[NEW].length += bytes;
    files[NEW].data[files[NEW].length] = 0;
    *written = bytes;
    return 1;
}

static int fClose(unsigned long h)
{
    CHECK(opened && h == 7);
    opened = 0;
    note("close");
    if (crashed())
        return 0;
    return failStep != FAIL_CLOSE;
}

static int fExists(const char *path)
{
    int file = fileIndex(path);

    CHECK(!opened);
    if (failExists == file + 1)
        return WK_LOG_FILE_UNKNOWN;
    return files[file].exists ? WK_LOG_FILE_PRESENT : WK_LOG_FILE_MISSING;
}

static const WK_LOG_FILE_OPS ops = { fDelete, fRename, fCreate, fWrite, fClose, fExists };

/* Removal deletes every name; fDelete accepts BAK only. */
static int refuseDelete;
static int fRemove(const char *path)
{
    int file = fileIndex(path);
    if (refuseDelete == file + 1)
        return 0;
    files[file].exists = 0;
    return 1;
}
static const WK_LOG_FILE_OPS removeOps = { fRemove, fRename, fCreate, fWrite, fClose, fExists };

static void seedFile(int file, const char *content)
{
    files[file].exists = 1;
    files[file].length = strlen(content);
    strcpy(files[file].data, content);
}

static void resetFiles(void)
{
    memset(files, 0, sizeof(files));
    failStep = failUndo = failExists = 0;
    crashAfter = -1;
    changingCalls = 0;
    calls[0] = 0;
    WkLogInit(&env);
}

static void checkPriorFiles(const char *log, const char *old)
{
    CHECK(files[LOG].exists && !strcmp(files[LOG].data, log));
    CHECK(files[OLD].exists && !strcmp(files[OLD].data, old));
    CHECK(!files[BAK].exists);
}

static void testSaveFailures(void)
{
    static const struct { int fault; unsigned long error; } cases[] = {
        { FAIL_DELETE, 1 }, { FAIL_MOVE, 2 }, { FAIL_CREATE, 3 },
        { FAIL_SHORT, 4 }, { FAIL_CLOSE, 5 }, { FAIL_PUBLISH, 8 },
        { FAIL_BACKUP, 2 }, { FAIL_WRITE, 4 }, { FAIL_LATE_SHORT, 4 }
    };
    WK_LOG_INFO_REPLY info;
    char line[WK_LOG_MAX_LINE + 1], current[1024];
    unsigned int i;
    int later, restart;

    memset(line, 'x', sizeof(line) - 1);
    line[sizeof(line) - 1] = 0;
    for (later = 0; later <= 1; ++later) {
        for (restart = 0; restart <= 1; ++restart) {
            for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
                if (later && cases[i].fault == FAIL_BACKUP)
                    continue;
                resetFiles();
                seedFile(LOG, previousLog);
                seedFile(OLD, previousOld);
                if (later) {
                    WkLogWrite("current run\r\n");
                    CHECK(WkLogSave(dir, &ops) == 1);
                    strcpy(current, files[LOG].data);
                } else {
                    strcpy(current, previousLog);
                }
                WkLogWrite(line);
                WkLogWrite(" to save\r\n");
                calls[0] = 0;
                failStep = cases[i].fault;
                if (failStep == FAIL_DELETE)
                    seedFile(BAK, "stale backup");
                CHECK(WkLogSave(dir, &ops) == 0);
                WkLogInfo(&info);
                CHECK(info.Saves == (unsigned long)later && info.SaveErrors == 1);
                CHECK(info.LastSaveError == cases[i].error);
                CHECK(!opened);
                if (failStep == FAIL_DELETE) {
                    CHECK(files[LOG].exists && !strcmp(files[LOG].data, current));
                    CHECK(files[OLD].exists &&
                          !strcmp(files[OLD].data, later ? previousLog : previousOld));
                    CHECK(files[BAK].exists && !strcmp(files[BAK].data, "stale backup"));
                } else
                    checkPriorFiles(current, later ? previousLog : previousOld);
                if (failStep == FAIL_CREATE)
                    CHECK(!strcmp(calls, "create;"));
                if (failStep == FAIL_SHORT || failStep == FAIL_LATE_SHORT ||
                    failStep == FAIL_WRITE || failStep == FAIL_CLOSE)
                    CHECK(!strcmp(calls, "create;close;"));

                if (restart)
                    WkLogInit(&env);
                failStep = 0;
                calls[0] = 0;
                WkLogWrite("saved after failure\r\n");
                CHECK(WkLogSave(dir, &ops) == 1);
                CHECK(strstr(files[LOG].data, "saved after failure") != NULL);
                CHECK(files[OLD].exists &&
                      !strcmp(files[OLD].data, later && !restart ? previousLog : current));
                CHECK(!files[NEW].exists && !files[BAK].exists);
            }
        }
    }

    /* A failed rollback keeps its inputs and resumes before staging. */
    resetFiles();
    seedFile(LOG, previousLog);
    seedFile(OLD, previousOld);
    WkLogWrite("new run\r\n");
    failStep = FAIL_PUBLISH;
    failUndo = FAIL_UNDO;
    CHECK(WkLogSave(dir, &ops) == 0);
    WkLogInfo(&info);
    CHECK(info.LastSaveError == 9 && info.Saves == 0);
    CHECK(files[OLD].exists && !strcmp(files[OLD].data, previousLog));
    CHECK(files[BAK].exists && !strcmp(files[BAK].data, previousOld));
    failStep = failUndo = 0;
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(files[OLD].exists && !strcmp(files[OLD].data, previousLog));
    CHECK(strstr(files[LOG].data, "new run") != NULL);
    CHECK(!files[NEW].exists && !files[BAK].exists);
}

static void testStaleBackup(void)
{
    WK_LOG_INFO_REPLY info;
    int haveOld;

    for (haveOld = 0; haveOld <= 1; ++haveOld) {
        resetFiles();
        seedFile(LOG, previousLog);
        if (haveOld) seedFile(OLD, previousOld);
        seedFile(BAK, "stale backup");
        WkLogWrite("after restart\r\n");
        CHECK(WkLogSave(dir, &ops) == 1);
        CHECK(files[LOG].exists && strstr(files[LOG].data, "after restart"));
        CHECK(files[OLD].exists && !strcmp(files[OLD].data, previousLog));
        CHECK(!files[BAK].exists);
    }

    resetFiles();
    seedFile(LOG, previousLog);
    seedFile(OLD, previousOld);
    WkLogWrite("published\r\n");
    failStep = FAIL_CLEANUP;
    CHECK(WkLogSave(dir, &ops) == 1);
    WkLogInfo(&info);
    CHECK(info.Saves == 1 && info.SaveErrors == 0);
    CHECK(files[LOG].exists && strstr(files[LOG].data, "published"));
    CHECK(files[OLD].exists && !strcmp(files[OLD].data, previousLog));
    CHECK(files[BAK].exists && !strcmp(files[BAK].data, previousOld));
    CHECK(!files[NEW].exists);

    failStep = 0;
    WkLogWrite("next save\r\n");
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(files[LOG].exists && strstr(files[LOG].data, "next save"));
    CHECK(files[OLD].exists && !strcmp(files[OLD].data, previousLog));
    CHECK(!files[BAK].exists);
}

static int fileIs(int file, const char *text)
{
    return files[file].exists && strstr(files[file].data, text) != NULL;
}

/* One cut: the fake fails every changing file call after the first cut
 * calls (cut -1: none), then a fresh start. innerCut cuts that start's own
 * save the same way (recovery included), and a third start saves whole.
 * File-operation fault coverage: it models a cut between calls, not what
 * a real disk keeps of a call in flight. */
static void powerCut(int haveOld, int later, int cut, int innerCut, int *count)
{
    const char *prior = later ? "first save" : "previous run";
    int published;

    resetFiles();
    seedFile(LOG, previousLog);
    if (haveOld) seedFile(OLD, previousOld);
    if (later) {
        WkLogWrite("first save\r\n");
        CHECK(WkLogSave(dir, &ops) == 1);
    }
    WkLogWrite("interrupted save\r\n");
    crashAfter = cut;
    changingCalls = 0;
    (void)WkLogSave(dir, &ops);
    if (count) *count = changingCalls;
    /* Moving LOG aside is the point after which NEW is the newest log. */
    /* The ring keeps every line, so a later save's text holds the first. */
    published = !files[LOG].exists || fileIs(LOG, "interrupted save");
    /* LOG moved to OLD with no BAK: the next save undoes it before NEW is
     * reused, so the published log is under LOG again at Create. */
    if (innerCut < 0 && !files[LOG].exists && files[NEW].exists &&
        files[OLD].exists && !files[BAK].exists)
        logAtCreate = prior;
    if (innerCut < 0 && !haveOld && !later)
        published = fileIs(LOG, "interrupted save");

    if (innerCut >= 0) {
        WkLogInit(&env);
        WkLogWrite("recovery run\r\n");
        crashAfter = innerCut;
        changingCalls = 0;
        (void)WkLogSave(dir, &ops);
    }
    WkLogInit(&env);
    crashAfter = -1;
    calls[0] = 0;
    WkLogWrite("next start\r\n");
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(!logAtCreate);
    logAtCreate = NULL;
    CHECK(fileIs(LOG, "next start") && !fileIs(LOG, "interrupted"));
    /* The last published log, or a newer complete one, is never lost. */
    CHECK(fileIs(OLD, "interrupted save") || fileIs(OLD, prior) ||
          (innerCut >= 0 && fileIs(OLD, "recovery run")));
    if (innerCut < 0) {
        if (published)
            CHECK(fileIs(OLD, "interrupted save"));
        else
            CHECK(fileIs(OLD, prior) && !fileIs(OLD, "interrupted"));
    }
    if (innerCut < 0 && cut < 0)
        CHECK(fileIs(OLD, "interrupted save"));
    CHECK(!files[NEW].exists && !files[BAK].exists);
}

/* A cut before every changing file call of a first and a later save, with
 * and without an earlier OLD, through the final BAK delete, and a second
 * cut at every call of the next start's save. */
static void testPowerLoss(void)
{
    int haveOld, later, cut, innerCut, total;

    for (haveOld = 0; haveOld <= 1; ++haveOld) {
        for (later = 0; later <= 1; ++later) {
            total = 0;
            powerCut(haveOld, later, -1, -1, &total);
            CHECK(total > 4);
            for (cut = 0; cut <= total; ++cut)
                for (innerCut = -1; innerCut <= 12; ++innerCut)
                    powerCut(haveOld, later, cut, innerCut, NULL);
        }
    }

    /* Each refused undo, then a power loss, then a fresh start. */
    {
        static const int undo[] = { FAIL_UNDO, FAIL_UNDO_OLD, FAIL_UNDO_LATER };
        WK_LOG_INFO_REPLY info;
        unsigned int i;

        for (i = 0; i < sizeof(undo) / sizeof(undo[0]); ++i) {
            later = undo[i] == FAIL_UNDO_LATER;
            resetFiles();
            seedFile(LOG, previousLog);
            seedFile(OLD, previousOld);
            if (later) {
                WkLogWrite("first save\r\n");
                CHECK(WkLogSave(dir, &ops) == 1);
            }
            WkLogWrite("refused undo\r\n");
            failStep = FAIL_PUBLISH;
            failUndo = undo[i];
            CHECK(WkLogSave(dir, &ops) == 0);
            WkLogInfo(&info);
            CHECK(info.LastSaveError == 9);
            CHECK(files[BAK].exists && files[NEW].exists);

            WkLogInit(&env);
            failStep = failUndo = 0;
            WkLogWrite("next start\r\n");
            CHECK(WkLogSave(dir, &ops) == 1);
            CHECK(fileIs(LOG, "next start"));
            /* With LOG moved aside the complete NEW is promoted; with only
             * OLD's backup left, OLD comes back. */
            if (undo[i] == FAIL_UNDO_OLD)
                CHECK(fileIs(OLD, "previous run"));
            else
                CHECK(fileIs(OLD, "refused undo"));
            CHECK(!files[NEW].exists && !files[BAK].exists);
        }
    }

    /* A name whose presence cannot be told stops the save before NEW is
     * reused, and changes nothing. */
    resetFiles();
    seedFile(OLD, previousOld);
    seedFile(BAK, "last published\r\n");
    seedFile(NEW, "complete newer\r\n");
    failExists = NEW + 1;
    WkLogWrite("unsure\r\n");
    CHECK(WkLogSave(dir, &ops) == 0);
    CHECK(fileIs(BAK, "last published") && fileIs(NEW, "complete newer"));
    CHECK(!files[LOG].exists && !strcmp(calls, ""));

    /* A first save with no OLD stops after moving LOG to OLD. With no BAK,
     * an unpublished NEW cannot be told from one cut short, so it is not
     * promoted: the published log stays as OLD and is not lost. */
    resetFiles();
    seedFile(LOG, previousLog);
    WkLogWrite("cut off\r\n");
    crashAfter = 6;            /* create, write, close, delete, OLD>BAK, LOG>OLD */
    changingCalls = 0;
    CHECK(WkLogSave(dir, &ops) == 0);
    CHECK(!files[LOG].exists && fileIs(OLD, "previous run") && files[NEW].exists);
    WkLogInit(&env);
    crashAfter = -1;
    changingCalls = 0;
    WkLogWrite("next start\r\n");
    logAtCreate = "previous run";      /* the publish undone before NEW is reused */
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(!logAtCreate);
    CHECK(fileIs(LOG, "next start") && fileIs(OLD, "previous run"));
    CHECK(!files[NEW].exists && !files[BAK].exists);

    /* BAK alone with LOG missing becomes LOG again. */
    resetFiles();
    seedFile(OLD, previousOld);
    seedFile(BAK, "last published\r\n");
    WkLogWrite("after\r\n");
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(fileIs(LOG, "after") && fileIs(OLD, "last published"));
    CHECK(!files[BAK].exists && !files[NEW].exists);
}

int main(void)
{
    WK_LOG_INFO_REPLY info;
    unsigned long mask, total, got, i;
    char line[300], piece[64];

    WkLogInit(&env);
    CHECK(WkLogGetTrace() == 0);
    CHECK(WkLogTrace == 0);

    /* Stamps: at the first byte of a line only, from the VMM clock. */
    WkLogWrite("WINWDM: one\r\n");
    clockMs = 0xABCDEF;
    WkLogWrite("two ");
    WkLogWrite("still two\r\nthree\r\n");
    readAll();
    CHECK(!strcmp(all, "[00001234] WINWDM: one\r\n[00abcdef] two still two\r\n[00abcdef] three\r\n"));
    CHECK(disabled == 0);

    /* A call longer than the line limit is cut and says so; the call after it starts a stamp only after a line end. */
    WkLogClear();
    memset(line, 'x', sizeof(line) - 1); line[sizeof(line) - 1] = 0;
    WkLogWrite(line);
    readAll();
    CHECK(strstr(all, "[cut]") != NULL);
    CHECK(strlen(all) <= 11 + WK_LOG_MAX_LINE + 16);
    CHECK(disabled == 0);

    testNestedWriter();
    clockMs = 0xABCDEF;

    /* Wrap: far more than the ring holds. The newest text survives, Lost counts the rest. */
    WkLogClear();
    for (i = 0; i < 2000; ++i) { sprintf(piece, "line %04lu\r\n", i); WkLogWrite(piece); }
    WkLogInfo(&info);
    CHECK(info.Version == 2 && info.RingBytes == WK_LOG_RING_BYTES);
    {
        unsigned long generation = info.Generation;
        WkLogClear();
        WkLogInfo(&info);
        CHECK(info.Generation == generation + 1);
        for (i = 0; i < 2000; ++i) { sprintf(piece, "line %04lu\r\n", i); WkLogWrite(piece); }
        WkLogInfo(&info);
        CHECK(info.Generation == generation + 1);
    }
    CHECK(info.Retained <= WK_LOG_RING_BYTES && info.Retained > WK_LOG_RING_BYTES - 64);
    CHECK(info.Lost > 0);
    readAll();
    CHECK(strstr(all, "line 1999\r\n") != NULL);
    CHECK(strstr(all, "line 0000") == NULL);
    CHECK(info.Retained + info.Lost == 2000UL * 22);   /* 11 text + 11 stamp bytes per call */

    /* A read from an offset, and a read with a short buffer, never past the retained text. */
    got = WkLogRead(info.Retained - 5, piece, sizeof(piece), &total);
    CHECK(got == 5 && total == info.Retained);
    got = WkLogRead(0, piece, 10, &total);
    CHECK(got == 10);
    got = WkLogRead(info.Retained + 3, piece, 10, &total);
    CHECK(got == 0);

    /* The interrupt mask is released between chunks of a long read. */
    maskedCalls = 0;
    WkLogRead(0, all, sizeof(all), &total);
    CHECK(maskedCalls >= (int)(total / 256));
    CHECK(disabled == 0);

    /* Trace mask: only the defined bits; the registry value is judged by type, size and bits. */
    WkLogSetTrace(0xFFFFFFF9UL);
    CHECK(WkLogGetTrace() == (0xFFFFFFF9UL & WK_TRACE_ALL));
    WkLogSetTrace(0);
    CHECK(WkLogParseTrace(5, 4, 4, &mask) == 1 && mask == 5);
    CHECK(WkLogParseTrace(8, 4, 4, &mask) == 0 && mask == 0);
    CHECK(WkLogParseTrace(1, 1, 4, &mask) == 0 && mask == 0);
    CHECK(WkLogParseTrace(1, 4, 3, &mask) == 0 && mask == 0);
    CHECK(WkLogParseTrace(0, 4, 4, &mask) == 1 && mask == 0);
    {
        /* AutoSave: off unless a four-byte DWORD of 1; a fresh start is off. */
        int on = 7;
        CHECK(WkLogParseAutoSave(1, 4, 4, &on) == 1 && on == 1);
        CHECK(WkLogParseAutoSave(0, 4, 4, &on) == 1 && on == 0);
        on = 7;
        CHECK(WkLogParseAutoSave(2, 4, 4, &on) == 0 && on == 0);
        on = 7;
        CHECK(WkLogParseAutoSave(1, 1, 4, &on) == 0 && on == 0);
        on = 7;
        CHECK(WkLogParseAutoSave(1, 4, 2, &on) == 0 && on == 0);
        WkLogSetAutoSave(5);
        CHECK(WkLogGetAutoSave() == 1);
        WkLogInit(&env);
        CHECK(WkLogGetAutoSave() == 0);
    }

    /* Publish only after close, rotating once per run. */
    resetFiles();
    seedFile(LOG, previousLog);
    seedFile(OLD, previousOld);
    WkLogWrite("alpha\r\n");
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(!strcmp(calls, "create;close;delete;OLD>BAK;LOG>OLD;NEW>LOG;delete;"));
    checkPriorFiles("[00abcdef] alpha\r\n", previousLog);
    WkLogWrite("beta\r\n");
    calls[0] = 0;
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(!strcmp(calls, "create;close;delete;LOG>BAK;NEW>LOG;delete;"));
    checkPriorFiles("[00abcdef] alpha\r\n[00abcdef] beta\r\n", previousLog);
    WkLogInfo(&info);
    CHECK(info.Saves == 2 && info.SaveErrors == 0 && info.SavedBytes == files[LOG].length);

    /* A save does not clear the ring. */
    readAll();
    CHECK(strstr(all, "alpha") && strstr(all, "beta"));

    /* With no LOG, an existing OLD still holds the last saved run. */
    resetFiles();
    seedFile(OLD, previousOld);
    WkLogWrite("with no prior LOG\r\n");
    CHECK(WkLogSave(dir, &ops) == 1);
    checkPriorFiles("[00abcdef] with no prior LOG\r\n", previousOld);

    /* A ring that has lost bytes says how many at the top of the file. */
    resetFiles();
    for (i = 0; i < 2000; ++i) { sprintf(piece, "line %04lu\r\n", i); WkLogWrite(piece); }
    CHECK(WkLogSave(dir, &ops) == 1);
    CHECK(files[LOG].exists && !strncmp(files[LOG].data, "WINWDM: log lost ", 17));

    testSaveFailures();
    testStaleBackup();
    testPowerLoss();

    /* Removal: all four names go; a refused delete is reported but the
     * others are still tried. */
    resetFiles();
    seedFile(LOG, previousLog);
    seedFile(OLD, previousOld);
    seedFile(NEW, "partial");
    seedFile(BAK, "backup");
    CHECK(WkLogRemove(dir, &removeOps) == 1);
    CHECK(!files[LOG].exists && !files[OLD].exists && !files[NEW].exists && !files[BAK].exists);
    seedFile(LOG, previousLog);
    seedFile(BAK, "backup");
    refuseDelete = LOG + 1;
    CHECK(WkLogRemove(dir, &removeOps) == 0);
    CHECK(files[LOG].exists && !files[BAK].exists);
    refuseDelete = 0;
    CHECK(WkLogRemove("C:\\WINDOWS", &removeOps) == 0);
    CHECK(unmaskedSamples == 0);
    CHECK(badRestores == 0 && disabled == 0);

    printf("wklog_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
