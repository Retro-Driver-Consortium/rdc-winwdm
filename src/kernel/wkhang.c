/* The Windows 9x log that survives a hang (design record 0198).
 *
 * The file is made by KITCHK and never created, lengthened, renamed or
 * deleted here. Every write opens it, checks through the same handle that
 * it is the log's own and that every sector of the run in use is the log's,
 * writes whole sectors of that run and closes it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "wklog.h"
#include "wkhang.h"
#include "wk_hang.h"

/* Windows 95 DDK IFS.INC and IFSMGR.INC (as in wklogfile.c). */
#define R0_OPENCREATFILE     0xD500
#define R0_READFILE          0xD600
#define R0_WRITEFILE         0xD601
#define R0_CLOSEFILE         0xD700
#define R0_GETFILESIZE       0xD800
#define ACCESS_READWRITE     0x0002
#define SHARE_DENYWRITE      0x0020
#define OPEN_FLAGS_NOCRITERR 0x2000
#define OPEN_FLAGS_COMMIT    0x4000
#define ACTION_OPENEXISTING  0x01
/* DH of the open (as in vxd_file.c). With the commit flag alone a write that
 * succeeded can stay in the system's cache, where a hang loses it; on the
 * first Windows 95 it can without the cache too, so Flush follows. Every
 * transfer here is whole sectors at a sector's offset, as this asks. */
#define R0_NO_CACHE          0x0100
#define ERROR_FILE_NOT_FOUND 2UL
#define ERROR_PATH_NOT_FOUND 3UL

#define MASK32          0xFFFFFFFFUL
#define BUFFER_SECTORS  8UL
#define REFUSALS        3U      /* refused file calls before the log stops */
#define PATH_BYTES      216     /* a folder of 200 bytes and the name */

/* What one write came to. */
#define WRITE_DONE      0
#define WRITE_REFUSED   1       /* a file call failed: again at the next point */
#define WRITE_STOP      2       /* the file is not one to write */

static WK_HANG_ENV hangEnv;
volatile int WkHangActive = 0;
static int hangReady;
static volatile int hangStopped;
static volatile int hangWriting;        /* who holds the claim, WK_HANG_BY_...; 0: no one */
static volatile int hangThreadClosed;   /* the log's thread takes no claim any more */
static unsigned hangRefusals;
static unsigned long hangFailures;      /* writes that did not succeed */
static unsigned long hangAsked;         /* the highest position asked for */
static unsigned long hangAsks;          /* how often it was asked */
static unsigned long hangBegun;         /* writes begun, whatever came of them */
static unsigned long hangRefusedAsk;    /* the last asking a refused write was for */
static WK_HANG_WAIT *hangWaits;
static unsigned long hangDisk;          /* the ring's position the file holds */
static unsigned long hangRun;           /* the place of this start's run, 0 to 8 */
static unsigned long hangRunNumber;     /* its number; 0 until one is taken */
static unsigned long hangNext;          /* the number of its next sector */
static char hangId[WK_HANG_ID_CHARS + 1];
static char hangPath[PATH_BYTES];
/* Used by the one writer only. */
/* Aligned: uncached, a disk driver may transfer straight to it. */
static union {
    unsigned long Align;
    unsigned char Bytes[BUFFER_SECTORS * WK_HANG_SECTOR];
} hangStorage;
#define hangBuffer hangStorage.Bytes
static unsigned char hangExpected[WK_HANG_SECTOR];

int WkHangParse(unsigned long value, unsigned long type, unsigned long bytes)
{
    return type == 4UL && bytes == 4UL && value == 1UL;
}

void WkHangStart(const WK_HANG_ENV *env, const char *id)
{
    unsigned long i;

    hangEnv.Disable = env->Disable;
    hangEnv.Restore = env->Restore;
    hangEnv.MayWrite = env->MayWrite;
    hangEnv.Directory = env->Directory;
    hangEnv.FileSystem = env->FileSystem;
    hangEnv.LogLine = env->LogLine;
    hangEnv.FileCall = env->FileCall;
    hangEnv.Wake = env->Wake;
    hangEnv.Settled = env->Settled;
    hangEnv.Flush = env->Flush;
    WkHangActive = hangReady = hangStopped = hangWriting = hangThreadClosed = 0;
    hangRefusals = 0;
    hangFailures = hangAsked = hangAsks = hangRefusedAsk = 0;
    hangWaits = 0;
    hangDisk = hangRun = hangRunNumber = hangNext = 0;
    hangPath[0] = 0;
    if (!id || !wkHangIdValid(id)) {
        hangEnv.LogLine("WINWDM: hang log off, Diagnostics\\HangLogId is missing or not valid, run KITCHK /HANGLOG=1\r\n");
        return;
    }
    for (i = 0; i <= WK_HANG_ID_CHARS; ++i) hangId[i] = id[i];
    WkHangActive = 1;
    hangEnv.LogLine("WINWDM: hang log on\r\n");
}

void WkHangReady(void)
{
    hangReady = 1;
}

static int makePath(void)
{
    static const char name[] = WK_HANG_FILE_NAME;
    const char *dir = hangEnv.Directory();
    unsigned long n = 0, i;

    if (hangPath[0]) return 1;
    if (!dir) return 0;
    while (n < 200UL && dir[n]) ++n;
    if (!n || dir[n] || dir[n - 1] != '\\') return 0;
    for (i = 0; i < sizeof(name); ++i) hangPath[n + i] = name[i];
    for (i = n; i; --i) hangPath[i - 1] = dir[i - 1];
    return 1;
}

/* One transfer of count sectors between the file and hangBuffer. */
static int transfer(unsigned long function, unsigned long handle, unsigned long sector,
                    unsigned long count)
{
    WK_FILE_CALL call = {0};

    /* Never outside the file, whatever the caller worked out. */
    if (!count || count > BUFFER_SECTORS || sector >= WK_HANG_SECTORS ||
        count > WK_HANG_SECTORS - sector) return 0;
    call.Eax = function;
    call.Ebx = handle;
    call.Ecx = count * WK_HANG_SECTOR;
    call.Edx = sector * WK_HANG_SECTOR;
    call.Esi = (unsigned long)hangBuffer;
    /* The count comes back in EAX (wklogfile.c). */
    return !hangEnv.FileCall(&call) && call.Eax == count * WK_HANG_SECTOR;
}

static int getHex(const unsigned char *in, unsigned digits, unsigned long *value)
{
    *value = 0;
    while (digits--) {
        unsigned long c = *in++;
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'A' && c <= 'F') c -= 'A' - 10;
        else return 0;
        *value = (*value << 4) | c;
    }
    return 1;
}

/* A sector of this file's log, blank (run 0) or written: its check value and
 * identity hold. */
static int ownSector(const unsigned char *sector, unsigned long *run)
{
    unsigned long check, i;

    if (sector[0] != 'W' || sector[1] != 'K' || sector[2] != 'H' || sector[3] != 'L' ||
        !getHex(sector + WK_HANG_RUN_AT, 8, run) ||
        !getHex(sector + WK_HANG_CHECK_AT, 8, &check) ||
        check != wkHangCheck(sector, WK_HANG_CHECK_AT)) return 0;
    for (i = 0; i < WK_HANG_ID_CHARS; ++i)
        if (sector[WK_HANG_ID_AT + i] != (unsigned char)hangId[i]) return 0;
    return 1;
}

/* Every sector of one run read: *whole when each is the log's own, *number
 * the highest run number among those that are, and *next one above the
 * highest sector number of the run this start writes (0 when the disk holds
 * none). Returns 0 at a refused read. */
static int readRun(unsigned long handle, unsigned long run, int *whole, unsigned long *number,
                   unsigned long *next)
{
    unsigned long at, i, found, sector;

    *whole = 1;
    *number = 0;
    *next = 0;
    for (at = 0; at < WK_HANG_RUN_SECTORS; at += BUFFER_SECTORS) {
        if (!transfer(R0_READFILE, handle, 1 + run * WK_HANG_RUN_SECTORS + at, BUFFER_SECTORS))
            return 0;
        for (i = 0; i < BUFFER_SECTORS; ++i) {
            const unsigned char *s = hangBuffer + i * WK_HANG_SECTOR;
            if (!ownSector(s, &found)) {
                *whole = 0;
                continue;
            }
            if (found > *number) *number = found;
            if (found && found == hangRunNumber &&
                getHex(s + WK_HANG_NUMBER_AT, 8, &sector) && sector >= *next)
                *next = sector + 1;
        }
    }
    return 1;
}

/* The first write of a start: a run never used, else the one with the lowest
 * number, of those that may be written over; its number one above the
 * highest in the file. */
static int takeRun(unsigned long handle)
{
    unsigned long run, number, next, highest = 0, best = 0, bestNumber = 0;
    int whole, have = 0;

    for (run = 0; run < WK_HANG_RUNS; ++run) {
        if (!readRun(handle, run, &whole, &number, &next)) return WRITE_REFUSED;
        if (number > highest) highest = number;
        if (whole && (!have || number < bestNumber)) {
            have = 1;
            best = run;
            bestNumber = number;
        }
    }
    if (!have || highest == MASK32) {
        hangEnv.LogLine("WINWDM: hang log stopped, no part of WINWDM.HNG may be written over\r\n");
        return WRITE_STOP;
    }
    hangRun = best;
    hangRunNumber = highest + 1;
    hangNext = 0;
    return WRITE_DONE;
}

/* The checks of section 3 through the handle that writes. */
static int checkFile(unsigned long handle)
{
    WK_FILE_CALL call = {0};
    unsigned long number;
    int whole;

    call.Eax = R0_GETFILESIZE;
    call.Ebx = handle;
    if (hangEnv.FileCall(&call)) return WRITE_REFUSED;
    if (call.Eax != WK_HANG_FILE_BYTES) goto foreign;
    if (!transfer(R0_READFILE, handle, 0, 1)) return WRITE_REFUSED;
    wkHangMakeFirst(hangExpected, hangId);
    if (!wkHangSame(hangBuffer, hangExpected)) goto foreign;
    if (!hangRunNumber) return takeRun(handle);
    /* The numbers go on from what is on the disk: one that reached it is not
     * used again, whatever its write reported, and one that did not is. */
    if (!readRun(handle, hangRun, &whole, &number, &hangNext)) return WRITE_REFUSED;
    if (whole) return WRITE_DONE;
    hangEnv.LogLine("WINWDM: hang log stopped, this start's part of WINWDM.HNG was changed\r\n");
    return WRITE_STOP;
foreign:
    hangEnv.LogLine("WINWDM: hang log stopped, WINWDM.HNG is not the file KITCHK made\r\n");
    return WRITE_STOP;
}

/* Positions wrap: a is at or past b. */
static int reached(unsigned long a, unsigned long b)
{
    return ((a - b) & MASK32) <= 0x7FFFFFFFUL;
}

/* Text from first to end was gone before it could be copied. */
static void markLost(unsigned long first, unsigned long end)
{
    unsigned long token = hangEnv.Disable();
    WK_HANG_WAIT *wait;

    for (wait = hangWaits; wait; wait = wait->Next)
        if (!reached(wait->First, end) && !reached(first, wait->End)) wait->Lost = 1;
    hangEnv.Restore(token);
}

static unsigned long lostLine(unsigned char *out, unsigned long lost)
{
    static const char before[] = "(hang log: ", after[] = " bytes of the log lost here)\r\n";
    unsigned char digits[10];
    unsigned long n = 0, i;
    unsigned count = 0;

    do {
        digits[count++] = (unsigned char)('0' + lost % 10UL);
        lost /= 10UL;
    } while (lost && count < sizeof(digits));
    for (i = 0; before[i]; ++i) out[n++] = (unsigned char)before[i];
    while (count) out[n++] = digits[--count];
    for (i = 0; after[i]; ++i) out[n++] = (unsigned char)after[i];
    return n;
}

/* The ring from the file's position to target, in new sectors of the run.
 * *position is the caller's: it counts only when the close has succeeded too.
 * *next is the number of the next sector made. */
static int writeText(unsigned long handle, unsigned long target, unsigned long *position,
                     unsigned long *next)
{
    unsigned char line[64];
    unsigned long lost = 0, made = 0, first = *next;
    int more = 1;

    while (more) {
        unsigned char *sector = hangBuffer + made * WK_HANG_SECTOR;
        unsigned char *text = sector + WK_HANG_TEXT_AT;
        unsigned long length = 0, count, i;

        while (length < WK_HANG_TEXT_BYTES) {
            if (lost) {
                count = lostLine(line, lost);
                if (count > WK_HANG_TEXT_BYTES - length) break;
                for (i = 0; i < count; ++i) text[length++] = line[i];
                lost = 0;
            }
            count = WkLogReadAt(position, target, text + length, WK_HANG_TEXT_BYTES - length, &lost);
            length += count;
            if (lost) markLost((*position - lost) & MASK32, *position);
            if (!count && !lost) {
                more = 0;
                break;
            }
        }
        if (length) {
            wkHangMakeSector(sector, hangId, hangRunNumber, *next, length);
            ++*next;
            ++made;
        }
        /* The sectors made go out when the buffer or the run's end is
         * reached, or there is no more text. */
        if (made && (!more || made == BUFFER_SECTORS || *next % WK_HANG_RUN_SECTORS == 0)) {
            if (!transfer(R0_WRITEFILE, handle, 1 + hangRun * WK_HANG_RUN_SECTORS +
                          first % WK_HANG_RUN_SECTORS, made)) return WRITE_REFUSED;
            made = 0;
            first = *next;
        }
    }
    return WRITE_DONE;
}

static int writeOnce(unsigned long target)
{
    WK_FILE_CALL call = {0};
    unsigned long handle, position = hangDisk, next, token;
    int result;

    if (!makePath() || !hangEnv.FileSystem()) return WRITE_REFUSED;
    call.Eax = R0_OPENCREATFILE;
    call.Ebx = ACCESS_READWRITE | SHARE_DENYWRITE | OPEN_FLAGS_NOCRITERR | OPEN_FLAGS_COMMIT;
    call.Edx = ACTION_OPENEXISTING | R0_NO_CACHE;
    call.Esi = (unsigned long)hangPath;
    if (hangEnv.FileCall(&call)) {
        unsigned long error = call.Eax & 0xFFFFUL;
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return WRITE_REFUSED;
        hangEnv.LogLine("WINWDM: hang log stopped, WINWDM.HNG is missing\r\n");
        return WRITE_STOP;
    }
    handle = call.Eax;
    result = checkFile(handle);
    next = hangNext;
    if (result == WRITE_DONE) result = writeText(handle, target, &position, &next);
    call.Eax = R0_CLOSEFILE;
    call.Ebx = handle;
    if (hangEnv.FileCall(&call) && result == WRITE_DONE) result = WRITE_REFUSED;
    /* Until the flush returns the lines may be in the cache only. */
    if (result == WRITE_DONE && hangEnv.Flush && !hangEnv.Flush(hangPath)) result = WRITE_REFUSED;
    if (result == WRITE_DONE) {
        token = hangEnv.Disable();
        hangDisk = position;
        hangEnv.Restore(token);
    }
    return result;
}

/* One write, up to where the ring is now, if no one else writes. */
static int claim(int writer)
{
    unsigned long target, token, asks;
    WK_HANG_WAIT *wait;
    int result, stop = 0, more, waiters;

    if (!hangReady || !hangEnv.MayWrite()) return 0;
    token = hangEnv.Disable();
    target = WkLogPosition();
    if (hangStopped || hangWriting || target == hangDisk) {
        result = !hangStopped && !hangWriting;
        hangEnv.Restore(token);
        return result;
    }
    /* One refusal for one asking: the thread's queued wakes and the next
     * passes of the same loop wait for a newer one. */
    asks = hangAsks;
    if ((writer == WK_HANG_BY_THREAD && hangThreadClosed) || (asks && asks == hangRefusedAsk)) {
        hangEnv.Restore(token);
        return 0;
    }
    ++hangBegun;
    hangWriting = writer;
    hangEnv.Restore(token);
    result = writeOnce(target);
    if (result == WRITE_REFUSED && ++hangRefusals >= REFUSALS) {
        hangEnv.LogLine("WINWDM: hang log stopped, writing WINWDM.HNG failed three times\r\n");
        stop = 1;
    }
    token = hangEnv.Disable();
    if (stop || result == WRITE_STOP) hangStopped = 1;
    if (result != WRITE_DONE) {
        ++hangFailures;
        hangRefusedAsk = asks;
    }
    /* A result once set stays: a later write does not make a lost line saved. */
    for (wait = hangWaits; wait; wait = wait->Next) {
        if (wait->Result != WK_HANG_OPEN) continue;
        if (wait->Lost) wait->Result = WK_HANG_LOST;
        else if (result == WRITE_DONE && reached(hangDisk, wait->End)) wait->Result = WK_HANG_SAVED;
    }
    hangWriting = 0;
    waiters = hangWaits != 0;
    more = (result == WRITE_DONE || hangAsks != asks) && !hangStopped && !reached(hangDisk, hangAsked);
    hangEnv.Restore(token);
    if (waiters && hangEnv.Settled) hangEnv.Settled();
    /* Asked for while this write ran: its asker found the flag taken. */
    if (more && hangEnv.Wake) hangEnv.Wake();
    return result == WRITE_DONE;
}

/* The position asked for raised to the ring's. */
static void ask(void)
{
    unsigned long token = hangEnv.Disable();

    hangAsked = WkLogPosition();
    ++hangAsks;
    hangEnv.Restore(token);
    if (hangEnv.Wake) hangEnv.Wake();
}

int WkHangWrite(void)
{
    if (!WkHangActive) return 0;
    ask();
    return claim(WK_HANG_BY_CALLER);
}

unsigned long WkHangBegun(void)
{
    return hangBegun;
}

int WkHangServe(int writer)
{
    unsigned long token;
    int behind;

    if (!WkHangActive) return 0;
    token = hangEnv.Disable();
    behind = !reached(hangDisk, hangAsked);
    hangEnv.Restore(token);
    return behind && claim(writer);
}

void WkHangPointOn(const char *line)
{
    hangEnv.LogLine(line);
    WkHangWrite();
}

void WkHangAskFor(WK_HANG_WAIT *wait, const char *line)
{
    unsigned long token = hangEnv.Disable();

    /* In one step, so that no write comes between the line and its record. */
    wait->First = WkLogPosition();
    hangEnv.LogLine(line);
    wait->End = WkLogPosition();
    wait->Failures = hangFailures;
    wait->Lost = 0;
    wait->Result = WK_HANG_OPEN;
    wait->Next = hangWaits;
    hangWaits = wait;
    hangAsked = wait->End;
    ++hangAsks;
    hangEnv.Restore(token);
    if (hangEnv.Wake) hangEnv.Wake();
}

int WkHangWaitState(const WK_HANG_WAIT *wait)
{
    unsigned long token = hangEnv.Disable();
    int state = wait->Result;

    if (state == WK_HANG_OPEN) {
        if (hangFailures != wait->Failures || hangStopped ||
            (hangThreadClosed && hangWriting == WK_HANG_BY_THREAD)) state = WK_HANG_ENDED;
        else if (!hangWriting) state = WK_HANG_IDLE;
    }
    hangEnv.Restore(token);
    return state;
}

void WkHangCloseThread(void)
{
    hangThreadClosed = 1;
    if (WkHangActive && hangEnv.Settled) hangEnv.Settled();
}

int WkHangThreadClosed(void) { return hangThreadClosed; }

void WkHangForget(WK_HANG_WAIT *wait)
{
    unsigned long token = hangEnv.Disable();
    WK_HANG_WAIT **link;

    for (link = &hangWaits; *link; link = &(*link)->Next)
        if (*link == wait) {
            *link = wait->Next;
            break;
        }
    hangEnv.Restore(token);
}

void WkHangForEachWaiter(void (*each)(WK_HANG_WAIT *wait))
{
    WK_HANG_WAIT *wait;

    for (wait = hangWaits; wait; wait = wait->Next) each(wait);
}

/* WK_LOG_RETIRE (record 0093, section 6): no write after this one, unless one
 * is under way. */
int WkHangRetire(void)
{
    unsigned long token;
    int free;

    if (!WkHangActive) return 1;
    token = hangEnv.Disable();
    free = !hangWriting;
    if (free) hangStopped = 1;
    hangEnv.Restore(token);
    if (free && hangEnv.Settled) hangEnv.Settled();
    return free;
}

void WkHangStop(void)
{
    hangStopped = 1;
    if (WkHangActive && hangEnv.Settled) hangEnv.Settled();
}
