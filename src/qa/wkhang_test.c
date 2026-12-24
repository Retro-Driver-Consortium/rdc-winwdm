/* Host test of the Windows 9x log that survives a hang (kernel/wkhang.c,
 * design record 0198, section 7), over a fake IFSMgr with one folder.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wklog.h"
#include "wkhang.h"
#include "wk_hang.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; \
    printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

#define ID "0123456789ABCDEF"
#define OTHER_ID "0123456789ABCDEE"
#define NEVER 0x7fffffffL
#define GUARD 4096

static unsigned char disk[WK_HANG_FILE_BYTES + GUARD], before[sizeof(disk)];
static unsigned long diskBytes;
static int present, fileSystem, mayWrite, opened;
static unsigned long masked;
static const char *folder;
static unsigned long calls, writes, sectorsWritten, highestWrite;
/* The call, counted from 1, that is refused; the sectors after which the
 * power goes: the next one is torn and nothing later reaches the disk. */
static long failCall, shortWriteAt, cutAfter;
static unsigned long refusedFunction;
static int cut, failClose, failOpen;
static void (*onWrite)(void);

static unsigned long milliseconds(void) { return 0x123; }
static unsigned long disable(void) { unsigned long t = masked ? 0 : 0x200; masked = 1; return t; }
static void restore(unsigned long token) { masked = !(token & 0x200); }
static int canWrite(void) { return mayWrite; }
static const char *directory(void) { return folder; }
static int hasFileSystem(void) { return fileSystem; }
static void line(const char *text) { WkLogWrite(text); }

static unsigned long WK_CDECL fileCall(WK_FILE_CALL *call)
{
    unsigned long at, count, i;

    ++calls;
    CHECK(!masked);                    /* never with interrupts masked */
    CHECK(mayWrite);
    if ((long)calls == failCall) {
        refusedFunction = call->Eax;
        if (call->Eax == 0xD700) opened = 0;
        call->Eax = 5;
        return 1;
    }
    switch (call->Eax) {
    case 0xD500:
        CHECK(!opened && !strcmp((const char *)call->Esi, "C:\\WINDOWS\\WINWDM.HNG"));
        CHECK(call->Ebx == 0x6022 && call->Edx == 0x101);   /* existing only, committed, not cached, writers kept out */
        if (failOpen) { call->Eax = 32; return 1; }
        if (!present) { call->Eax = 2; return 1; }
        opened = 1;
        call->Eax = 0xC0001234UL;
        return 0;
    case 0xD800:
        CHECK(opened && call->Ebx == 0xC0001234UL);
        call->Eax = diskBytes;
        return 0;
    case 0xD600:
        CHECK(opened && call->Ebx == 0xC0001234UL);
        CHECK(call->Edx + call->Ecx <= WK_HANG_FILE_BYTES);
        CHECK(call->Edx % WK_HANG_SECTOR == 0 && call->Ecx % WK_HANG_SECTOR == 0 && call->Ecx);
        memcpy((void *)call->Esi, disk + call->Edx, call->Ecx);
        call->Eax = call->Ecx;
        return 0;
    case 0xD601:
        CHECK(opened && call->Ebx == 0xC0001234UL);
        at = call->Edx;
        count = call->Ecx;
        CHECK(at % WK_HANG_SECTOR == 0 && count % WK_HANG_SECTOR == 0 && count);
        CHECK(at >= WK_HANG_SECTOR && at + count <= WK_HANG_FILE_BYTES);
        if (at + count > sizeof(disk)) return 1;
        ++writes;
        if (at + count > highestWrite) highestWrite = at + count;
        for (i = 0; i < count; i += WK_HANG_SECTOR) {
            if (!cut && cutAfter-- == 0) {
                memcpy(disk + at + i, (unsigned char *)call->Esi + i, WK_HANG_SECTOR / 2);
                memset(disk + at + i + WK_HANG_SECTOR / 2, 0xEE, WK_HANG_SECTOR / 2);
                cut = 1;
            }
            if (cut) break;
            memcpy(disk + at + i, (unsigned char *)call->Esi + i, WK_HANG_SECTOR);
            ++sectorsWritten;
        }
        call->Eax = (long)writes == shortWriteAt ? count - 1 : count;
        if (onWrite) onWrite();
        return cut != 0;
    case 0xD700:
        CHECK(opened && call->Ebx == 0xC0001234UL);
        opened = 0;
        if (failClose) { call->Eax = 5; return 1; }
        return 0;
    }
    CHECK(!"a file call of no other kind");
    return 1;
}

static const WK_LOG_ENV logEnv = { milliseconds, disable, restore };
/* What a reset leaves: what was on the disk at the last flush. */
static unsigned char medium[sizeof(disk)];
static int flushes, failFlush;
static void (*onFlush)(void);
static int flush(const char *path)
{
    CHECK(!opened && !masked && !strcmp(path, "C:\\WINDOWS\\WINWDM.HNG"));
    ++flushes;
    if (onFlush) onFlush();
    if (failFlush) return 0;
    memcpy(medium, disk, sizeof(medium));
    return 1;
}
static const WK_HANG_ENV hangEnv = { disable, restore, canWrite, directory, hasFileSystem, line, fileCall, 0, 0, flush };

/* As KITCHK makes it. */
static void makeFile(const char *id)
{
    unsigned long i;
    memset(disk, 0xEE, sizeof(disk));
    wkHangMakeFirst(disk, id);
    for (i = 1; i < WK_HANG_SECTORS; ++i) wkHangMakeSector(disk + i * WK_HANG_SECTOR, id, 0, 0, 0);
    diskBytes = WK_HANG_FILE_BYTES;
    present = 1;
}

/* A start of Windows: the driver's memory is new, the disk stays. */
static void boot(void)
{
    masked = 0;
    mayWrite = fileSystem = 1;
    folder = "C:\\WINDOWS\\";
    calls = writes = sectorsWritten = highestWrite = 0;
    failCall = shortWriteAt = -1;
    cutAfter = NEVER;
    cut = failClose = failOpen = opened = 0;
    onWrite = NULL;
    WkLogInit(&logEnv);
    WkHangStart(&hangEnv, ID);
    WkHangReady();
    memcpy(before, disk, sizeof(disk));
}

static int unchanged(void) { return !memcmp(before, disk, sizeof(disk)); }

/* A reader that knows only the format: the text of one run by its sectors'
 * numbers, good check values only. Returns the sectors found. */
static char text[WK_HANG_RUN_SECTORS * WK_HANG_SECTOR + 1];
static unsigned long readBack(unsigned long run)
{
    unsigned long i, found = 0, length = 0, lowest, seen[WK_HANG_SECTORS], n, number, bytes;
    const unsigned char *at[WK_HANG_SECTORS];
    char field[9];

    for (i = 1; i < WK_HANG_SECTORS; ++i) {
        const unsigned char *s = disk + i * WK_HANG_SECTOR;
        unsigned long check;
        memcpy(field, s + WK_HANG_CHECK_AT, 8); field[8] = 0;
        check = strtoul(field, NULL, 16);
        if (memcmp(s, "WKHL R", 6) || check != wkHangCheck(s, WK_HANG_CHECK_AT)) continue;
        memcpy(field, s + WK_HANG_RUN_AT, 8);
        if (strtoul(field, NULL, 16) != run) continue;
        memcpy(field, s + WK_HANG_NUMBER_AT, 8);
        number = strtoul(field, NULL, 16);
        CHECK((i - 1) % WK_HANG_RUN_SECTORS == number % WK_HANG_RUN_SECTORS);
        CHECK(s[510] == '\r' && s[511] == '\n');
        seen[found] = number;
        at[found++] = s;
    }
    for (n = 0; n < found; ++n) {
        lowest = n;
        for (i = n + 1; i < found; ++i) if (seen[i] < seen[lowest]) lowest = i;
        number = seen[lowest]; seen[lowest] = seen[n]; seen[n] = number;
        { const unsigned char *s = at[lowest]; at[lowest] = at[n]; at[n] = s; }
        memcpy(field, at[n] + WK_HANG_LENGTH_AT, 4); field[4] = 0;
        bytes = strtoul(field, NULL, 16);
        CHECK(bytes && bytes <= WK_HANG_TEXT_BYTES);
        memcpy(text + length, at[n] + WK_HANG_TEXT_AT, bytes);
        length += bytes;
    }
    text[length] = 0;
    return found;
}

static int ringHas(const char *part)
{
    static char ring[WK_LOG_RING_BYTES + 1];
    unsigned long total;
    ring[WkLogRead(0, ring, WK_LOG_RING_BYTES, &total)] = 0;
    return strstr(ring, part) != NULL;
}

static void format(void)
{
    unsigned char s[WK_HANG_SECTOR];
    unsigned long i;

    CHECK(WK_HANG_FILE_BYTES == 295424UL);
    /* CRC-32 of 512 '0' characters, worked out with zlib. */
    memset(s, '0', sizeof(s));
    CHECK(wkHangCheck(s, 0) == 0x8FF02E2FUL && wkHangCheck(s, 100) == wkHangCheck(s, 0));
    wkHangMakeSector(s, ID, 0x12, 0x345, 0);
    CHECK(!memcmp(s, "WKHL R00000012 S00000345 L0000 I" ID " C", 50));
    CHECK(s[58] == '\r' && s[59] == '\n' && s[60] == ' ' && s[509] == ' ' && s[510] == '\r' && s[511] == '\n');
    for (i = 0; i < sizeof(s); ++i) CHECK(s[i] < 0x80);
    wkHangMakeFirst(s, ID);
    CHECK(!memcmp(s, "WINWDM hang log 1\r\nI" ID " C", 38) && s[46] == '\r' && s[510] == '\r');
    {
        unsigned char again[WK_HANG_SECTOR];
        wkHangMakeFirst(again, ID);
        CHECK(wkHangSame(s, again));
        wkHangMakeFirst(again, OTHER_ID);
        CHECK(!wkHangSame(s, again));
    }
    CHECK(wkHangIdValid(ID) && !wkHangIdValid("0123456789abcdef") && !wkHangIdValid("0123") &&
          !wkHangIdValid(ID "0"));
    CHECK(WkHangParse(1, 4, 4) && !WkHangParse(0, 4, 4) && !WkHangParse(2, 4, 4) &&
          !WkHangParse(1, 1, 4) && !WkHangParse(1, 4, 2));
}

static void offAndContexts(void)
{
    /* Off: no call and no line. */
    makeFile(ID);
    boot();
    WkHangStart(&hangEnv, NULL);
    WkHangReady();
    CHECK(ringHas("HangLogId is missing or not valid"));
    WkHangPoint("a point\r\n");
    CHECK(!ringHas("a point") && !WkHangWrite() && calls == 0 && unchanged());

    /* Not before Init_Complete; then everything logged since the start. */
    boot();
    WkHangStart(&hangEnv, ID);
    WkHangPoint("early\r\n");
    CHECK(calls == 0 && unchanged());
    WkHangReady();
    mayWrite = 0;
    WkHangPoint("where no write is allowed\r\n");
    CHECK(calls == 0 && unchanged());
    mayWrite = 1;
    WkHangPoint("later\r\n");
    CHECK(readBack(1) == 1);
    CHECK(!strcmp(text, "[00000123] WINWDM: hang log on\r\n[00000123] WINWDM: hang log on\r\n[00000123] early\r\n"
                        "[00000123] where no write is allowed\r\n[00000123] later\r\n"));
    CHECK(!opened);

    /* Nothing new: nothing opened. */
    calls = 0;
    CHECK(WkHangWrite() && calls == 0);

    /* Stopped at System_Exit: the line stays in the ring, no call. */
    WkHangStop();
    WkHangPoint("after the stop\r\n");
    CHECK(calls == 0 && ringHas("after the stop") && !WkHangWrite());
}

static void foreignFiles(void)
{
    unsigned kind, i;

    for (kind = 0; kind < 8; ++kind) {
        makeFile(ID);
        switch (kind) {
        case 0: present = 0; break;
        case 1: diskBytes -= 1; break;
        case 2: diskBytes += WK_HANG_SECTOR; break;
        case 3: makeFile(OTHER_ID); break;
        case 4: memset(disk, 'x', WK_HANG_FILE_BYTES); break;
        case 5: disk[5] ^= 1; break;                 /* the name */
        case 6: disk[300] = 'x'; break;              /* past the texts, under the check value */
        case 7:                                      /* a copied first sector over other content */
            memset(disk + WK_HANG_SECTOR, 'x', WK_HANG_FILE_BYTES - WK_HANG_SECTOR);
            break;
        }
        boot();
        WkHangPoint("one\r\n");
        CHECK(unchanged() && writes == 0 && !opened);
        CHECK(ringHas(kind == 0 ? "WINWDM.HNG is missing" : kind == 7 ? "no part of WINWDM.HNG may be written over" :
                      "is not the file KITCHK made"));
        calls = 0;
        WkHangPoint("two\r\n");
        CHECK(calls == 0 && unchanged());            /* once, then no more in this start */
    }

    /* One run with an edited sector is passed over, the others are used. */
    makeFile(ID);
    disk[WK_HANG_SECTOR + 7 * WK_HANG_SECTOR + 400] = 'x';
    boot();
    WkHangPoint("one\r\n");
    CHECK(writes == 1 && !memcmp(before, disk, (1 + WK_HANG_RUN_SECTORS) * WK_HANG_SECTOR));
    CHECK(readBack(1) == 1 && strstr(text, "one\r\n"));

    /* A sector of another file's log in the run counts as foreign. */
    makeFile(ID);
    for (i = 0; i < WK_HANG_RUNS; ++i)
        wkHangMakeSector(disk + (1 + i * WK_HANG_RUN_SECTORS + 63) * WK_HANG_SECTOR, OTHER_ID, 1, 63, 0);
    boot();
    WkHangPoint("one\r\n");
    CHECK(unchanged());

    /* Swapped after the first write of a start: right size, the copied first
     * sector, other bytes in the run in use only. */
    makeFile(ID);
    boot();
    WkHangPoint("one\r\n");
    CHECK(writes == 1);
    disk[(1 + 40) * WK_HANG_SECTOR + 100] = 'x';
    memcpy(before, disk, sizeof(disk));
    WkHangPoint("two\r\n");
    CHECK(unchanged() && ringHas("this start's part of WINWDM.HNG was changed"));
    /* Foreign bytes outside the run in use are not in the way, and stay. */
    makeFile(ID);
    boot();
    WkHangPoint("one\r\n");
    memset(disk + (1 + 3 * WK_HANG_RUN_SECTORS) * WK_HANG_SECTOR, 'x', WK_HANG_SECTOR);
    memcpy(before, disk, sizeof(disk));
    WkHangPoint("two\r\n");
    CHECK(readBack(1) == 2 && strstr(text, "two\r\n"));
    CHECK(!memcmp(before + (1 + WK_HANG_RUN_SECTORS) * WK_HANG_SECTOR, disk + (1 + WK_HANG_RUN_SECTORS) * WK_HANG_SECTOR,
                  WK_HANG_FILE_BYTES - (1 + WK_HANG_RUN_SECTORS) * WK_HANG_SECTOR));
}

static void starts(void)
{
    unsigned long i, j;
    char name[32];

    makeFile(ID);
    for (i = 1; i <= 30; ++i) {
        boot();
        sprintf(name, "start %lu.\r\n", i);
        WkHangPoint(name);
        CHECK(!opened && highestWrite <= WK_HANG_FILE_BYTES);
        /* This start and the 8 before it at least. */
        for (j = i > 8 ? i - 8 : 1; j <= i; ++j) {
            sprintf(name, "start %lu.\r\n", j);
            CHECK(readBack(j) == 1 && strstr(text, name));
        }
    }
    /* All nine used, the first write of a start torn: the 8 newest stay. */
    boot();
    cutAfter = 0;
    WkHangPoint("torn\r\n");
    CHECK(cut && readBack(31) == 0);
    for (j = 23; j <= 30; ++j) CHECK(readBack(j) == 1);
    /* Its run has a damaged sector and is never taken again; the next start
     * takes the next lowest and keeps its number above all. */
    boot();
    WkHangPoint("after\r\n");
    CHECK(readBack(31) == 1 && strstr(text, "after\r\n") && readBack(23) == 0 && readBack(24) == 1);

    /* A damaged run's good sectors still give the highest number. */
    makeFile(ID);
    wkHangMakeSector(disk + 1 * WK_HANG_SECTOR, ID, 50, 0, 0);
    disk[2 * WK_HANG_SECTOR + 9] ^= 1;
    boot();
    WkHangPoint("one\r\n");
    CHECK(readBack(51) == 1);
    /* No number above the last one. */
    makeFile(ID);
    wkHangMakeSector(disk + 1 * WK_HANG_SECTOR, ID, 0xFFFFFFFFUL, 0, 0);
    boot();
    WkHangPoint("one\r\n");
    CHECK(unchanged() && ringHas("no part of"));
}

static void wrapWithinRun(void)
{
    unsigned long i;
    char name[32];

    makeFile(ID);
    boot();
    for (i = 0; i < 200; ++i) {
        sprintf(name, "line %lu.\r\n", i);
        WkHangPoint(name);
        CHECK(highestWrite <= (1 + WK_HANG_RUN_SECTORS) * WK_HANG_SECTOR);
    }
    CHECK(sectorsWritten == 200);
    CHECK(readBack(1) == 64);
    CHECK(!strstr(text, "line 135.") && strstr(text, "line 136.") && strstr(text, "line 199."));

    /* Three new sectors over the end of the run, the third torn: which old
     * ones are gone and which new ones are there. */
    makeFile(ID);
    boot();
    for (i = 0; i < 126; ++i) { sprintf(name, "line %lu.\r\n", i); WkHangPoint(name); }
    for (i = 0; i < 30; ++i) WkLogWrite("0123456789012345678901234567890\r\n");
    cutAfter = 2;
    WkHangWrite();
    CHECK(cut);
    CHECK(readBack(1) == 63);
    CHECK(!strstr(text, "line 63.") && !strstr(text, "line 64.") && strstr(text, "line 65.") && strstr(text, "line 125."));
    CHECK(strstr(text, "0123456789012345678901234567890"));
}

static void clearLog(void) { WkLogClear(); WkLogWrite("after the clear\r\n"); onWrite = NULL; }

static void lostText(void)
{
    unsigned long i;
    char name[40];

    /* More than the ring between two points: a count, then the ring. */
    makeFile(ID);
    boot();
    WkHangPoint("first\r\n");
    for (i = 0; i < 2000; ++i) { sprintf(name, "flood %lu.\r\n", i); WkLogWrite(name); }
    CHECK(WkHangWrite());
    readBack(1);
    CHECK(strstr(text, "first\r\n(hang log: ") && strstr(text, " bytes of the log lost here)\r\n"));
    CHECK(!strstr(text, "flood 100.") && strstr(text, "flood 1999.\r\n"));
    {
        const char *lost = strstr(text, "(hang log: ");
        unsigned long count = lost ? strtoul(lost + 11, NULL, 10) : 0, logged = 0;
        for (i = 0; i < 2000; ++i) logged += 11 + (unsigned long)sprintf(name, "flood %lu.\r\n", i);
        CHECK(count == logged - WK_LOG_RING_BYTES);
    }

    /* Cleared between two points: the positions go on. */
    WkLogWrite("cleared away\r\n");
    WkLogClear();
    WkHangPoint("after a clear\r\n");
    readBack(1);
    CHECK(!strstr(text, "cleared away") && strstr(text, "(hang log: 25 bytes of the log lost here)\r\n[00000123] after a clear\r\n"));

    /* A clear while a write is under way: what is left of the text asked
     * for is counted, never what came after it, and the next write goes on. */
    makeFile(ID);
    boot();
    for (i = 0; i < 400; ++i) { sprintf(name, "part %lu.\r\n", i); WkLogWrite(name); }
    onWrite = clearLog;
    CHECK(WkHangWrite());
    readBack(1);
    CHECK(strstr(text, "part 0.") && strstr(text, " bytes of the log lost here)") && !strstr(text, "part 399."));
    WkHangPoint("next\r\n");
    readBack(1);
    CHECK(strstr(text, "next\r\n"));
}

/* A close that reports an error leaves whole sectors behind; a clear before
 * the retry must not overwrite them with what came later. */
static void retryAfterClear(void)
{
    const char *old, *new_;

    makeFile(ID);
    boot();
    WkHangPoint("kept\r\n");
    failClose = 1;
    WkHangPoint("sent but not closed\r\n");
    failClose = 0;
    WkLogClear();
    WkHangPoint("after the retry\r\n");
    readBack(1);
    old = strstr(text, "sent but not closed");
    new_ = strstr(text, "after the retry");
    CHECK(strstr(text, "kept") && old && new_ && old < new_);
}

/* A write refused before anything reached the disk, on a run that has gone
 * round: the retry takes the same place, the oldest. */
static void refusedAfterRound(void)
{
    unsigned long i;
    char name[40];

    makeFile(ID);
    boot();
    for (i = 0; i < WK_HANG_RUN_SECTORS; ++i) { sprintf(name, "line %lu.\r\n", i); WkHangPoint(name); }
    failCall = (long)calls + 12;        /* the write of the next point */
    WkHangPoint("refused\r\n");
    failCall = -1;
    CHECK(refusedFunction == 0xD601);      /* the refusal was the write's */
    CHECK(WkHangWrite());
    CHECK(readBack(1) == WK_HANG_RUN_SECTORS);
    CHECK(!strstr(text, "line 0.\r\n") && strstr(text, "line 1.\r\n") && strstr(text, "refused\r\n"));
}

static void failuresOf(void)
{
    unsigned long total, call;
    unsigned kind;

    /* Each call of a first and of a later write made to fail. */
    for (kind = 0; kind < 2; ++kind) {
        makeFile(ID);
        boot();
        if (kind) WkHangPoint("one\r\n");
        calls = 0;
        WkHangPoint("two\r\n");
        total = calls;
        CHECK(total == (kind ? 13 : 77));          /* open, size, first sector, the reads, a write, close */
        for (call = 1; call <= total; ++call) {
            makeFile(ID);
            boot();
            if (kind) WkHangPoint("one\r\n");
            calls = 0;
            failCall = (long)call;
            WkHangPoint("two\r\n");
            CHECK(!opened);                    /* closed after every failure */
            failCall = -1;
            CHECK(WkHangWrite());
            /* Once more when the failed write's sector did reach the disk. */
            { unsigned long n = readBack(1); CHECK((n == kind + 1UL || n == kind + 2UL) && strstr(text, "two\r\n")); }
        }
    }

    /* A failed write moves no cursor: the text again, under a new number. */
    makeFile(ID);
    boot();
    shortWriteAt = 1;
    WkHangPoint("one\r\n");
    CHECK(writes == 1);
    WkHangPoint("two\r\n");
    CHECK(writes == 2 && readBack(1) == 2 && strstr(text, "one\r\n") && strstr(text, "two\r\n"));
    CHECK(strstr(strstr(text, "one\r\n") + 1, "one\r\n"));         /* sent again */

    /* So does a failed close. */
    failClose = 1;
    WkHangPoint("three\r\n");
    failClose = 0;
    WkHangPoint("four\r\n");
    CHECK(readBack(1) == 4 && strstr(text, "three\r\n[00000123] four\r\n"));
    CHECK(strstr(strstr(text, "three\r\n") + 1, "three\r\n"));     /* sent again */

    /* Three refusals in a start end it. */
    makeFile(ID);
    boot();
    failOpen = 1;
    WkHangPoint("one\r\n");
    WkHangPoint("two\r\n");
    CHECK(!ringHas("failed three times"));
    WkHangPoint("three\r\n");
    CHECK(ringHas("failed three times"));
    failOpen = 0;
    calls = 0;
    WkHangPoint("four\r\n");
    CHECK(calls == 0 && unchanged());

    /* IFSMgr or the folder not there: a refusal, no call. */
    boot();
    folder = "";
    WkHangPoint("one\r\n");
    CHECK(calls == 0);
    folder = "C:\\WINDOWS\\";
    fileSystem = 0;
    WkHangPoint("two\r\n");
    CHECK(calls == 0);
    fileSystem = 1;
    WkHangPoint("three\r\n");
    CHECK(readBack(1) == 1 && strstr(text, "one\r\n"));
}

/* The power goes after every possible sector of a write, over new, used and
 * wrapped runs, then a new start: the last whole line written before it and
 * every sector that arrived are there, and the new start writes. */
static void cuts(void)
{
    unsigned long warm, k, i, whole;
    static const unsigned long warmths[] = { 0, 1, 60, 63, 64, 100 };
    char name[40];
    unsigned w;

    for (w = 0; w < sizeof(warmths) / sizeof(warmths[0]); ++w) {
        warm = warmths[w];
        for (k = 0; k < 6; ++k) {
            makeFile(ID);
            boot();
            for (i = 0; i < warm; ++i) { sprintf(name, "warm %lu.\r\n", i); WkHangPoint(name); }
            for (i = 0; i < 60; ++i) { sprintf(name, "big %02lu ..............................\r\n", i); WkLogWrite(name); }
            cutAfter = (long)k;
            WkHangWrite();
            CHECK(cut);
            whole = warm + k < 64 ? warm + k : 63;
            CHECK(readBack(1) == whole);
            if (warm > k + 1) {
                sprintf(name, "warm %lu.", warm - 1);
                CHECK(strstr(text, name) != NULL);
            }
            if (k) CHECK(strstr(text, "big 00 "));
            boot();
            WkHangPoint("next start\r\n");
            CHECK(!opened && readBack(whole ? 2 : 1) == 1 && strstr(text, "next start\r\n"));
            CHECK(readBack(1) == (whole ? whole : 1));
        }
    }
}

static int nested;
static void writeInside(void)
{
    unsigned long at = calls;
    if (nested++) return;
    WkLogWrite("inside\r\n");
    CHECK(!WkHangWrite() && calls == at);     /* one writer at a time */
    CHECK(!WkHangRetire());                   /* no retiring under a write */
}

static void oneWriter(void)
{
    makeFile(ID);
    boot();
    onWrite = writeInside;
    WkHangPoint("outer\r\n");
    onWrite = NULL;
    readBack(1);
    CHECK(nested == 1 && strstr(text, "outer\r\n") && !strstr(text, "inside"));
    CHECK(WkHangWrite());
    readBack(1);
    CHECK(strstr(text, "outer\r\n[00000123] inside\r\n"));

    /* Retired: nothing more is written. */
    CHECK(WkHangRetire());
    calls = 0;
    WkHangPoint("retired\r\n");
    CHECK(!calls);
}

/* A clear that reaches past what was asked for loses only that much. */
static void lostPastEnd(void)
{
    unsigned long position, start, end, lost;
    char out[16];

    boot();
    position = start = WkLogPosition();
    WkLogWrite("asked\r\n");
    end = WkLogPosition();
    WkLogWrite("later, and longer than the first\r\n");
    WkLogClear();
    CHECK(!WkLogReadAt(&position, end, out, sizeof(out), &lost));
    CHECK(lost == end - start && position == end);
}

static WK_HANG_WAIT first, second;
static void askInside(void)
{
    CHECK(WkHangWaitState(&first) == WK_HANG_OPEN);      /* the writer is at work */
    WkHangAskFor(&second, "second\r\n");
}
static int told;
static void tell(WK_HANG_WAIT *wait) { CHECK(wait == &first || wait == &second); ++told; }

/* The records of waiting calls (section 4.2). */
static void records(void)
{
    makeFile(ID);
    boot();
    WkHangWrite();
    calls = 0;
    WkLogWrite("not asked for\r\n");
    CHECK(!WkHangServe(WK_HANG_BY_CALLER) && calls == 0);

    WkHangAskFor(&first, "first\r\n");
    CHECK(first.End - first.First == 18 && WkHangWaitState(&first) == WK_HANG_IDLE);
    onWrite = askInside;
    CHECK(WkHangServe(WK_HANG_BY_CALLER));
    onWrite = NULL;
    CHECK(WkHangWaitState(&first) == WK_HANG_SAVED && WkHangWaitState(&second) == WK_HANG_IDLE);
    readBack(1);
    CHECK(strstr(text, "not asked for\r\n[00000123] first\r\n") && !strstr(text, "second"));
    WkHangForEachWaiter(tell);
    CHECK(told == 2);
    CHECK(WkHangServe(WK_HANG_BY_CALLER) && WkHangWaitState(&second) == WK_HANG_SAVED);
    CHECK(!WkHangServe(WK_HANG_BY_CALLER));
    WkHangForget(&first);              /* the older one first */
    WkHangForEachWaiter(tell);
    CHECK(told == 3);
    WkHangForget(&second);
    WkHangForget(&second);

    /* A failed write ends the wait; a later one that succeeds still saves. */
    WkHangAskFor(&first, "first\r\n");
    failOpen = 1;
    CHECK(!WkHangServe(WK_HANG_BY_CALLER) && WkHangWaitState(&first) == WK_HANG_ENDED);
    failOpen = 0;
    calls = 0;
    CHECK(!WkHangServe(WK_HANG_BY_CALLER) && calls == 0);        /* not again for the same asking */
    WkHangAskFor(&second, "second\r\n");
    CHECK(WkHangServe(WK_HANG_BY_CALLER) && WkHangWaitState(&first) == WK_HANG_SAVED);
    WkHangForget(&first);
    WkHangForget(&second);

    /* Lost whatever follows, and only the line that was cleared. */
    WkHangAskFor(&first, "first\r\n");
    WkLogClear();
    WkHangAskFor(&second, "second\r\n");
    CHECK(WkHangServe(WK_HANG_BY_CALLER));
    CHECK(WkHangWaitState(&first) == WK_HANG_LOST && WkHangWaitState(&second) == WK_HANG_SAVED);
    WkHangPoint("more\r\n");
    CHECK(WkHangWaitState(&first) == WK_HANG_LOST);
    WkHangForget(&first);
    WkHangForget(&second);

    /* Overwritten in part is lost. */
    WkHangAskFor(&first, "first\r\n");
    { unsigned long i; for (i = 0; i < WK_LOG_RING_BYTES / 16; ++i) WkLogWrite("abc\r\n"); }
    CHECK(WkHangServe(WK_HANG_BY_CALLER) && WkHangWaitState(&first) == WK_HANG_LOST);
    WkHangForget(&first);

    WkHangAskFor(&first, "first\r\n");
    WkHangStop();
    CHECK(WkHangWaitState(&first) == WK_HANG_ENDED && !WkHangServe(WK_HANG_BY_CALLER));
    WkHangForget(&first);
}

/* The flush comes after the close and before anyone is told of the write; a
 * write that did not succeed has none. */
static void unsettled(void)
{
    CHECK(WkHangWaitState(&first) == WK_HANG_OPEN && !WkHangRetire());
}
static void flushing(void)
{
    makeFile(ID);
    boot();
    memcpy(medium, disk, sizeof(medium));
    flushes = 0;
    WkHangAskFor(&first, "a line to keep\r\n");
    onFlush = unsettled;
    CHECK(WkHangServe(WK_HANG_BY_CALLER) && flushes == 1);
    onFlush = NULL;
    CHECK(WkHangWaitState(&first) == WK_HANG_SAVED);
    WkHangForget(&first);
    memcpy(disk, medium, sizeof(disk));                  /* a hang and a reset */
    readBack(1);
    CHECK(strstr(text, "a line to keep\r\n") != NULL);
    CHECK(WkHangWrite() && flushes == 1);                /* nothing new: nothing flushed */
    failClose = 1;
    WkHangPoint("not closed\r\n");
    failClose = 0;
    failOpen = 1;
    WkHangPoint("not opened\r\n");
    failOpen = 0;
    CHECK(flushes == 1);

    /* Refused: not told as saved, sent again at the next asking, and the third
     * stops the log. */
    boot();
    WkHangAskFor(&first, "refused once\r\n");
    failFlush = 1;
    CHECK(!WkHangServe(WK_HANG_BY_CALLER) && WkHangWaitState(&first) == WK_HANG_ENDED);
    failFlush = 0;
    WkHangPoint("then saved\r\n");
    CHECK(WkHangWaitState(&first) == WK_HANG_SAVED);
    WkHangForget(&first);
    CHECK(WkHangWrite() && !memcmp(medium, disk, sizeof(disk)));
    failFlush = 1;
    WkHangPoint("two\r\n");
    CHECK(!ringHas("failed three times"));
    WkHangPoint("three\r\n");
    CHECK(ringHas("failed three times"));
    failFlush = 0;
}

/* One asking spends one of the three refusals, whoever tries it. */
static void oneRefusal(void)
{
    int point, i;
    makeFile(ID);
    boot();
    failOpen = 1;
    for (point = 1; point <= 2; ++point) {
        WkHangPoint("refused\r\n");
        CHECK(calls == (unsigned long)point);
        for (i = 0; i < 4; ++i) {
            CHECK(!WkHangServe(WK_HANG_BY_THREAD) && !WkHangServe(WK_HANG_BY_CALLER));
        }
        CHECK(calls == (unsigned long)point && !ringHas("failed three times"));
    }
    failOpen = 0;
    WkHangPoint("written\r\n");
    readBack(1);
    CHECK(strstr(text, "written\r\n") != NULL);
}

/* The log's thread closed: no claim of its own, no waiting for one it has. */
static int closedInside;
static void closeInside(void)
{
    onWrite = NULL;
    closedInside = 1;
    CHECK(WkHangWaitState(&first) == WK_HANG_OPEN);
    WkHangCloseThread();
    CHECK(WkHangThreadClosed() && WkHangWaitState(&first) == WK_HANG_ENDED);
    calls = 0;
    CHECK(!WkHangWrite() && calls == 0 && !WkHangRetire());        /* its claim stays */
    WkHangAskFor(&second, "second\r\n");
    CHECK(WkHangWaitState(&second) == WK_HANG_ENDED);
}
static void callerInside(void)
{
    onWrite = NULL;
    CHECK(WkHangWaitState(&first) == WK_HANG_OPEN);        /* another's write is waited for */
}

static void closedThread(void)
{
    makeFile(ID);
    boot();
    WkHangAskFor(&first, "first\r\n");
    onWrite = closeInside;
    CHECK(WkHangServe(WK_HANG_BY_THREAD) && closedInside);
    CHECK(WkHangWaitState(&first) == WK_HANG_SAVED && WkHangWaitState(&second) == WK_HANG_IDLE);
    calls = 0;
    CHECK(!WkHangServe(WK_HANG_BY_THREAD) && calls == 0);
    WkHangForget(&first);
    WkHangForget(&second);
    WkHangAskFor(&first, "first\r\n");
    onWrite = callerInside;
    CHECK(WkHangServe(WK_HANG_BY_CALLER) && !onWrite && WkHangWaitState(&first) == WK_HANG_SAVED);
    WkHangForget(&first);
    boot();
    CHECK(!WkHangThreadClosed());
}

int main(void)
{
    format();
    records();
    flushing();
    oneRefusal();
    closedThread();
    offAndContexts();
    foreignFiles();
    starts();
    wrapWithinRun();
    lostText();
    failuresOf();
    cuts();
    oneWriter();
    lostPastEnd();
    retryAfterClear();
    refusedAfterRound();
    printf("wkhang_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
