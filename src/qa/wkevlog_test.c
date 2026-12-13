/* Host checks of the common event log, including its resident seams.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>
#include "wk_evlog.h"

typedef void (*EVENT_SIGNATURE)(ULONG, ULONG, ULONG, ULONG,
                                ULONG, ULONG, ULONG, ULONG);
_Static_assert(_Generic(&WkEvLogEvent, EVENT_SIGNATURE: 1, default: 0),
               "event signature must take eight ULONG scalars");

#if defined(WK_EVLOG_TRY_STRING)
void TryString(void)
{
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, "SentinelPass", 0, 0, 0);
}
#elif defined(WK_EVLOG_TRY_POINTER)
void TryPointer(const char *secret)
{
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, secret, 0, 0, 0);
}
#endif

#ifndef WK_EVLOG_SIGNATURE_ONLY
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Inspect the ring at the seam and seed a 32-bit sequence rollover. */
#include "wkevlog.c"

#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022)
#define STATUS_REVISION_MISMATCH ((NTSTATUS)0xc0000059)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011)
#include "heventctl.h"

#define CHECK(rule, condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s: %s (line %d)\n", rule, #condition, __LINE__); \
        exit(1); \
    } \
} while (0)

#define FIXTURE_EVENT 0x0123U
#define FIXTURE_MAC   0x021a2b3cU
#define FIXTURE_KEY   0x9ee71a55U

static struct {
    int Nt, Masked, Locked, Busy, Nested, ExpectWrite, ChangeLevel;
    ULONG Irql, Tick, Try, Release, Clocks, Increments, Stores;
    ULONG LastToken, ExpectedMirrorToken, MirrorBytes;
    char Mirror[WK_EVLOG_CAPACITY * WK_EVLOG_LINE_BYTES];
} Mock;

typedef struct {
    WK_EVLOG_REPLY Header;
    WK_EVLOG_RECORD Records[WK_EVLOG_CAPACITY];
} SNAPSHOT;

static SNAPSHOT Snapshot;

static ULONG State(void)
{
    return (Mock.Irql << 1) | (ULONG)Mock.Masked;
}

static int TryLock(ULONG *token)
{
    ULONG incoming = State();

    ++Mock.Try;
    Mock.Masked = 1;
    if (Mock.Nt && Mock.Irql < 2)
        Mock.Irql = 2;
    if (Mock.Busy || Mock.Locked) {
        Mock.Masked = (int)(incoming & 1);
        Mock.Irql = incoming >> 1;
        CHECK("seam restore on contention", State() == incoming);
        return 0;
    }
    Mock.Locked = 1;
    Mock.LastToken = *token = incoming;
    if (Mock.ChangeLevel) {
        /* Another writer changed the level before this acquisition. */
        WkEvLevel = WK_EVLOG_WARN;
        Mock.ChangeLevel = 0;
    }
    return 1;
}

static void Unlock(ULONG token)
{
    CHECK("seam unlock", Mock.Locked && Mock.Masked && token == Mock.LastToken);
    if (Mock.ExpectWrite) {
        ULONG last = (WkEvNext + WK_EVLOG_CAPACITY - 1) % WK_EVLOG_CAPACITY;
        CHECK("seam append before unlock", WkEvRing[last].Tick == Mock.Tick - 1);
        CHECK("seam sequence before unlock", WkEvRing[last].Seq == WkEvSequence - 1);
    }
    ++Mock.Release;
    Mock.Locked = 0;
    Mock.Masked = (int)(token & 1);
    Mock.Irql = token >> 1;
}

static ULONG Clock(void)
{
    ULONG attempts = Mock.Try, releases = Mock.Release, incoming = State();

    CHECK("seam clock under lock", Mock.Locked && Mock.Masked);
    CHECK("seam clock IRQL", !Mock.Nt || Mock.Irql >= 2);
    if (Mock.Nested) {
        WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_STOP, WK_EVLOG_ERROR, 0, 0, 0, 0, 0);
        CHECK("seam bounded nested entry", Mock.Try == attempts + 1 && Mock.Release == releases);
        CHECK("seam nested state", State() == incoming && Mock.Locked);
    }
    ++Mock.Clocks;
    return Mock.Tick++;
}

static ULONG Load(const volatile ULONG *value)
{
    CHECK("seam atomic load", value == &WkEvLevel || (value == &WkEvLost && Mock.Locked));
    return *value;
}

static void Store(volatile ULONG *target, ULONG value)
{
    CHECK("seam atomic level change", Mock.Locked && target == &WkEvLevel);
    ++Mock.Stores;
    *target = value;
}

static void Increment(volatile ULONG *value)
{
    CHECK("seam atomic loss", value == &WkEvLost);
    ++Mock.Increments;
    ++*value;
}

static void Mirror(const char *line, ULONG bytes)
{
    CHECK("seam mirror after unlock", !Mock.Locked && State() == Mock.ExpectedMirrorToken);
    CHECK("mirror length", bytes == strlen(line) && bytes != 0);
    CHECK("mirror capacity", Mock.MirrorBytes + bytes < sizeof(Mock.Mirror));
    memcpy(Mock.Mirror + Mock.MirrorBytes, line, bytes + 1);
    Mock.MirrorBytes += bytes;
}

static void Init(ULONG level, ULONG mirror)
{
    static const WK_EVLOG_ENV env = {Clock, TryLock, Unlock, Load, Store, Increment, Mirror, NULL};

    memset(&Mock, 0, sizeof(Mock));
    WkEvLogInit(&env, level, mirror);
}

static ULONG Read(void)
{
    ULONG bytes = WkEvLogCopy(&Snapshot, sizeof(Snapshot));

    CHECK("copy-out version", Snapshot.Header.Version == 1);
    CHECK("copy-out capacity", Snapshot.Header.Capacity == 256);
    CHECK("copy-out record size", Snapshot.Header.RecordSize == 32);
    CHECK("copy-out length", bytes == 28 + Snapshot.Header.Retained * 32);
    CHECK("copy-out retained", Snapshot.Header.Retained <= 256);
    return Snapshot.Header.Retained;
}

static void Control(void)
{
    union {
        WK_EVLOG_REQUEST Request;
        SNAPSHOT Reply;
    } buffer;
    WK_EVLOG_REQUEST read = {WK_EVLOG_VERSION, WK_EVLOG_READ, 0};
    ULONG written = 42;
    ULONG twoRecords = sizeof(WK_EVLOG_REPLY) + 2 * sizeof(WK_EVLOG_RECORD);

    Init(WK_EVLOG_WARN, 0);
    buffer.Request = read;
    buffer.Request.Version++;
    CHECK("IOCTL version", WhEventControl(&buffer, sizeof(read), sizeof(buffer), 0, &written) ==
          STATUS_REVISION_MISMATCH && !written);
    buffer.Request = read;
    CHECK("IOCTL request size", WhEventControl(&buffer, sizeof(read) - 1, sizeof(buffer), 0, &written) ==
          STATUS_INVALID_PARAMETER && !written);
    buffer.Request.Operation = 0;
    CHECK("IOCTL operation", WhEventControl(&buffer, sizeof(read), sizeof(buffer), 0, &written) ==
          STATUS_INVALID_PARAMETER && !written);
    buffer.Request.Operation = WK_EVLOG_SET_LEVEL;
    buffer.Request.Level = WK_EVLOG_DEBUG;
    CHECK("IOCTL level access", WhEventControl(&buffer, sizeof(read), 0, 0, &written) ==
          STATUS_ACCESS_DENIED && !written && Read() == 0 && Snapshot.Header.Level == WK_EVLOG_WARN);
    CHECK("IOCTL level length", WhEventControl(&buffer, sizeof(read), 1, 1, &written) ==
          STATUS_INVALID_PARAMETER && !written);
    buffer.Request.Level = WK_EVLOG_DEBUG + 1;
    CHECK("IOCTL level range", WhEventControl(&buffer, sizeof(read), 0, 1, &written) ==
          STATUS_INVALID_PARAMETER && !written);
    buffer.Request.Level = WK_EVLOG_DEBUG;
    CHECK("IOCTL level set", WhEventControl(&buffer, sizeof(read), 0, 1, &written) ==
          STATUS_SUCCESS && !written);

    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, 0xc0000001, 0, 0, 0);
    buffer.Request = read;
    buffer.Request.Level = 1;
    CHECK("IOCTL read level", WhEventControl(&buffer, sizeof(read), sizeof(buffer), 0, &written) ==
          STATUS_INVALID_PARAMETER && !written);
    buffer.Request = read;
    CHECK("IOCTL read access", WhEventControl(&buffer, sizeof(read), sizeof(buffer), 1, &written) ==
          STATUS_INVALID_PARAMETER && !written);
    CHECK("IOCTL short reply", WhEventControl(&buffer, sizeof(read), twoRecords - 1, 0, &written) ==
          STATUS_BUFFER_TOO_SMALL && !written && buffer.Request.Operation == WK_EVLOG_READ);
    CHECK("IOCTL read", WhEventControl(&buffer, sizeof(read), twoRecords, 0, &written) ==
          STATUS_SUCCESS && written == twoRecords);
    CHECK("IOCTL snapshot header", buffer.Reply.Header.Version == WK_EVLOG_VERSION &&
          buffer.Reply.Header.RecordSize == sizeof(WK_EVLOG_RECORD) &&
          buffer.Reply.Header.Capacity == WK_EVLOG_CAPACITY && buffer.Reply.Header.Retained == 2 &&
          !buffer.Reply.Header.Lost && buffer.Reply.Header.Generation &&
          buffer.Reply.Header.Level == WK_EVLOG_DEBUG);
    CHECK("IOCTL snapshot records", buffer.Reply.Records[0].Id == WK_EVLOG_START &&
          buffer.Reply.Records[1].Id == WK_EVLOG_FAIL && buffer.Reply.Records[1].Seq == 1 &&
          buffer.Reply.Records[1].Args[0] == 0xc0000001 && !buffer.Reply.Records[1].Args[1]);
}

static void Layout(void)
{
    CHECK("record size", sizeof(WK_EVLOG_RECORD) == 32);
    CHECK("record offsets", offsetof(WK_EVLOG_RECORD, Seq) == 0 &&
          offsetof(WK_EVLOG_RECORD, Tick) == 4 && offsetof(WK_EVLOG_RECORD, Tag) == 8 &&
          offsetof(WK_EVLOG_RECORD, Id) == 12 && offsetof(WK_EVLOG_RECORD, Level) == 14 &&
          offsetof(WK_EVLOG_RECORD, ArgCount) == 15 && offsetof(WK_EVLOG_RECORD, Args) == 16);
    CHECK("request layout", sizeof(WK_EVLOG_REQUEST) == 12 &&
          offsetof(WK_EVLOG_REQUEST, Version) == 0 && offsetof(WK_EVLOG_REQUEST, Operation) == 4 &&
          offsetof(WK_EVLOG_REQUEST, Level) == 8);
    CHECK("reply layout", sizeof(WK_EVLOG_REPLY) == 28 &&
          offsetof(SNAPSHOT, Records) == 28 &&
          offsetof(WK_EVLOG_REPLY, Version) == 0 && offsetof(WK_EVLOG_REPLY, RecordSize) == 4 &&
          offsetof(WK_EVLOG_REPLY, Capacity) == 8 && offsetof(WK_EVLOG_REPLY, Retained) == 12 &&
          offsetof(WK_EVLOG_REPLY, Lost) == 16 && offsetof(WK_EVLOG_REPLY, Generation) == 20 &&
          offsetof(WK_EVLOG_REPLY, Level) == 24);
}

static void Ring(void)
{
    unsigned char shortReply[sizeof(Snapshot)], saved[sizeof(Snapshot)];
    ULONG generation, i, j, n;

    Init(WK_EVLOG_DEBUG, 0);
    CHECK("empty ring", Read() == 0 && Snapshot.Header.Lost == 0);
    generation = Snapshot.Header.Generation;
    Mock.Tick = WkEvSequence = 0xffffffffU;
    for (i = 0; i < 2; ++i)
        WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_WARN, 0, 1, 2, 3, 4);
    CHECK("clock and sequence wrap", Read() == 2 && Snapshot.Records[0].Seq == 0xffffffffU &&
          Snapshot.Records[0].Tick == 0xffffffffU && Snapshot.Records[1].Seq == 0 &&
          Snapshot.Records[1].Tick == 0 && Snapshot.Header.Generation == generation);

    for (i = 1; i <= WK_EVLOG_CAPACITY + 9; ++i)
        WkEvLogEvent(WK_EVLOG_W120, FIXTURE_EVENT, WK_EVLOG_DEBUG, i % 5, i, i, i, i);
    CHECK("full ring", Read() == WK_EVLOG_CAPACITY);
    CHECK("lost on overwrite", Snapshot.Header.Lost == 11 && Mock.Increments == 11);
    CHECK("generation on overwrite", Snapshot.Header.Generation == generation);
    for (i = 0; i < WK_EVLOG_CAPACITY; ++i) {
        n = i + 10;
        CHECK("overwrite order", Snapshot.Records[i].Seq == n && Snapshot.Records[i].Tick == n);
        CHECK("record payload", Snapshot.Records[i].Tag == WK_EVLOG_W120 &&
              Snapshot.Records[i].Id == FIXTURE_EVENT && Snapshot.Records[i].Level == WK_EVLOG_DEBUG &&
              Snapshot.Records[i].ArgCount == n % 5);
        for (j = 0; j < 4; ++j)
            CHECK("zero unused slots", Snapshot.Records[i].Args[j] == (j < n % 5 ? n : 0));
    }

    memset(shortReply, 0xcd, sizeof(shortReply));
    memcpy(saved, shortReply, sizeof(saved));
    CHECK("short header", !WkEvLogCopy(shortReply, sizeof(WK_EVLOG_REPLY) - 1));
    CHECK("short snapshot", !WkEvLogCopy(shortReply, sizeof(shortReply) - 1));
    CHECK("short snapshot untouched", !memcmp(saved, shortReply, sizeof(saved)));
    memcpy(saved, &Snapshot, sizeof(saved));
    CHECK("read leaves ring intact", Read() == WK_EVLOG_CAPACITY &&
          !memcmp(saved, &Snapshot, sizeof(saved)));

    Init(WK_EVLOG_DEBUG, 0);
    CHECK("reinitialization", Read() == 0 && Snapshot.Header.Generation == generation + 1 &&
          Snapshot.Header.Lost == 0);
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
    CHECK("new sequence", Read() == 1 && Snapshot.Records[0].Seq == 0);
}

static void EmitLevels(void)
{
    ULONG level;
    for (level = 1; level <= 4; ++level)
        WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, level, 0, 0, 0, 0, 0);
}

static void Levels(void)
{
#ifdef WK_CM_TRACE
    const ULONG defaultLevel = WK_EVLOG_DEBUG;
#else
    const ULONG defaultLevel = WK_EVLOG_WARN;
#endif
    ULONG level, accepted, i;

    Init(0, 0);
    EmitLevels();
    Read();
    CHECK("errors always on", Snapshot.Header.Retained >= 1 &&
          Snapshot.Records[0].Level == WK_EVLOG_ERROR);
    CHECK("level gate", Snapshot.Header.Retained == defaultLevel);
    CHECK("startup default", Snapshot.Header.Level == defaultLevel);
    Init(5, 0);
    CHECK("invalid startup override", Read() == 0 && Snapshot.Header.Level == defaultLevel);
    for (level = 1; level <= 4; ++level) {
        Init(level, 0);
        CHECK("startup override", Read() == 0 && Snapshot.Header.Level == level);
        CHECK("reject invalid level", !WkEvLogSetLevel(0) && !WkEvLogSetLevel(5));
        CHECK("level change", WkEvLogSetLevel(5 - level));
        CHECK("atomic level change", Mock.Stores == 1);
        EmitLevels();
        Read();
        CHECK("snapshot level", Snapshot.Header.Level == 5 - level);
        CHECK("errors always on", Snapshot.Header.Retained >= 1 &&
              Snapshot.Records[0].Level == WK_EVLOG_ERROR);
        CHECK("warnings always on", Snapshot.Header.Retained >= 2 &&
              Snapshot.Records[1].Level == WK_EVLOG_WARN);
        accepted = level == 4 ? 2 : 5 - level;
        CHECK("level gate", Snapshot.Header.Retained == accepted && Mock.Clocks == accepted);
        for (i = 0; i < accepted; ++i)
            CHECK("level order", Snapshot.Records[i].Level == i + 1);
    }

    Init(WK_EVLOG_DEBUG, 0);
    Mock.ChangeLevel = 1;
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_DEBUG, 0, 0, 0, 0, 0);
    CHECK("gate after acquisition", Read() == 0 && !Mock.Clocks);
    Mock.Busy = 1;
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
    CHECK("filtered event skips lock", Mock.Try == 2 && !Mock.Increments);
}

static void Seams(void)
{
    ULONG mode, incoming;

    for (mode = 0; mode < 3; ++mode) {
        Init(WK_EVLOG_WARN, 1);
        Mock.Nt = mode != 0;
        Mock.Masked = mode != 1;
        Mock.Irql = mode == 2 ? 7 : 0;
        incoming = Mock.ExpectedMirrorToken = State();
        Mock.Nested = mode == 2;
        Mock.ExpectWrite = 1;
        WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
        Mock.ExpectWrite = 0;
        CHECK("seam bounded acquisition", Mock.Try == (mode == 2 ? 2U : 1U) && Mock.Release == 1);
        CHECK("seam original state", State() == incoming && !Mock.Locked);
        CHECK("seam single append", Mock.Clocks == 1 && Read() == 1);
        CHECK("nested contention lost", Snapshot.Header.Lost == (mode == 2 ? 1U : 0U));
        Mock.Busy = 1;
        CHECK("busy snapshot", !WkEvLogCopy(&Snapshot, sizeof(Snapshot)));
        CHECK("busy level change", !WkEvLogSetLevel(WK_EVLOG_DEBUG));
        WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_STOP, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
        CHECK("contended append does not render", Mock.MirrorBytes == 22 && Mock.Clocks == 1);
        CHECK("contended append restores state", State() == incoming && !Mock.Locked);
        Mock.Busy = 0;
        CHECK("contended append only counts loss", Read() == 1 && Snapshot.Header.Level == WK_EVLOG_WARN &&
              Snapshot.Header.Lost == (mode == 2 ? 2U : 1U) && Mock.Increments == Snapshot.Header.Lost);
    }
}

static void MirrorDefault(void)
{
    Init(WK_EVLOG_WARN, 0);
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
    CHECK("mirror default off", Mock.MirrorBytes == 0);
    Init(WK_EVLOG_WARN, 2);
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
    CHECK("invalid mirror override", Mock.MirrorBytes == 0);
}

static void Renderer(void)
{
    static const char expected[] = "89abcdef W120 1 0123 00000000 00000001 abcdef01 ffffffff\r\n";
    char line[WK_EVLOG_LINE_BYTES];
    ULONG mirror;

    Init(WK_EVLOG_WARN, 1);
    Mock.Tick = 0x89abcdef;
    WkEvLogEvent(WK_EVLOG_W120, FIXTURE_EVENT, WK_EVLOG_ERROR, 4, 0, 1, 0xabcdef01, 0xffffffff);
    CHECK("mirror enabled", Mock.MirrorBytes == sizeof(expected) - 1 && !strcmp(Mock.Mirror, expected));
    mirror = Mock.MirrorBytes;
    CHECK("renderer snapshot", Read() == 1);
    memset(line, '!', sizeof(line));
    CHECK("short renderer buffer", !WkEvLogRender(&Snapshot.Records[0], line, mirror));
    CHECK("short renderer untouched", line[0] == '!' && line[sizeof(line) - 1] == '!');
    CHECK("renderer exact output", WkEvLogRender(&Snapshot.Records[0], line, sizeof(line)) == mirror &&
          !strcmp(line, expected));
    Snapshot.Records[0].ArgCount = 5;
    CHECK("renderer invalid count", !WkEvLogRender(&Snapshot.Records[0], line, sizeof(line)));
    WkEvLogEvent(WK_EVLOG_W120, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 4, 0, 1, 2, 3);
    WkEvLogEvent(0, WK_EVLOG_START, WK_EVLOG_ERROR, 0, 0, 0, 0, 0);
    WkEvLogEvent(WK_EVLOG_W120, 0x1000, WK_EVLOG_ERROR, 0, 0, 0, 0, 0);
    CHECK("invalid event rejected", Read() == 1 && Mock.MirrorBytes == mirror);
}

static int HexDigits(const char *text, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i)
        if (!isxdigit((unsigned char)text[i]))
            return 0;
    return 1;
}

static int Forbidden(const char *text)
{
    static const char *const words[] = {"ssid", "key", "pass", "021a2b3c", "9ee71a55"};
    size_t i, j, left = strlen(text);

    for (; left; ++text, --left) {
        for (i = 0; i < sizeof(words) / sizeof(words[0]); ++i) {
            for (j = 0; words[i][j] && tolower((unsigned char)text[j]) == words[i][j]; ++j)
                ;
            if (!words[i][j])
                return 1;
        }
        if (left >= 3 && isalpha((unsigned char)text[0]) && text[1] == ':' && text[2] == '\\')
            return 1;
        if (left >= 8 && HexDigits(text, 2) && text[2] == ':' &&
            HexDigits(text + 3, 2) && text[5] == ':' && HexDigits(text + 6, 2))
            return 1;
        if (left >= 38 && text[0] == '{' && HexDigits(text + 1, 8) && text[9] == '-' &&
            HexDigits(text + 10, 4) && text[14] == '-' && HexDigits(text + 15, 4) &&
            text[19] == '-' && HexDigits(text + 20, 4) && text[24] == '-' &&
            HexDigits(text + 25, 12) && text[37] == '}')
            return 1;
    }
    return 0;
}

static void Privacy(void)
{
#define EVENT_NAME(symbol, id, name, count) {id, name, count},
    static const struct {
        ULONG Id;
        const char *Name;
        ULONG Count;
    } names[] = {WK_EVLOG_COMMON_EVENTS(EVENT_NAME)};
#undef EVENT_NAME
    static const char *const forbidden[] = {"SSid", "KeY", "PaSs", "aB:CD:23",
        "X:\\folder", "{01234567-89aB-cdEF-0123-456789ABCDEF}", "021A2b3C", "9Ee71a55"};
    static const struct {
        ULONG Status, Mac, Key;
    } producer = {0xc0000001, FIXTURE_MAC, FIXTURE_KEY};
    static char dump[WK_EVLOG_CAPACITY * WK_EVLOG_LINE_BYTES];
    ULONG i, bytes, used = 0;

    for (i = 0; i < sizeof(forbidden) / sizeof(forbidden[0]); ++i)
        CHECK("privacy scan positive controls", Forbidden(forbidden[i]));
    CHECK("privacy scan negative control", !Forbidden("00000000 W120 1 0002 c0000001"));
    CHECK("name table coverage", sizeof(names) / sizeof(names[0]) == 5);
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        CHECK("common name schema", names[i].Id == i && names[i].Count == (i >= 2));
        CHECK("name privacy", !Forbidden(names[i].Name));
    }

    Init(WK_EVLOG_WARN, 1);
    CHECK("private fixture inputs", producer.Mac == FIXTURE_MAC && producer.Key == FIXTURE_KEY);
    for (i = 0; i < WK_EVLOG_CAPACITY; ++i)
        WkEvLogEvent(WK_EVLOG_WKN6, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, producer.Status, 0, 0, 0);
    CHECK("privacy full ring", Read() == WK_EVLOG_CAPACITY);
    for (i = 0; i < WK_EVLOG_CAPACITY; ++i) {
        const WK_EVLOG_RECORD *record = &Snapshot.Records[i];
        CHECK("privacy scalar provenance", record->Args[0] == producer.Status &&
              !record->Args[1] && !record->Args[2] && !record->Args[3]);
        bytes = WkEvLogRender(record, dump + used, sizeof(dump) - used);
        CHECK("privacy rendered record", bytes != 0);
        used += bytes;
    }
    CHECK("renderer redaction scan", !Forbidden(dump));
    CHECK("mirror redaction scan", !Forbidden(Mock.Mirror));
    CHECK("full mirror matches dump", used == Mock.MirrorBytes && !strcmp(dump, Mock.Mirror));
}

static void BeforeInit(void)
{
    WK_EVLOG_REPLY reply;

    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
    WkEvLogEvent(WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_WARN, 0, 0, 0, 0, 0);
    CHECK("event before init", !WkEvRetained && !WkEvSequence && !WkEvLost);
    CHECK("level before init", !WkEvLogSetLevel(WK_EVLOG_DEBUG));
    reply.Version = 42;
    CHECK("copy before init", !WkEvLogCopy(&reply, sizeof(reply)) && reply.Version == 42);
}

int main(void)
{
    BeforeInit();
    Layout();
    MirrorDefault();
    Ring();
    Levels();
    Seams();
    Privacy();
    Renderer();
    Control();
#ifdef WK_CM_TRACE
    puts("wkevlog_test: passed (trace default)");
#else
    puts("wkevlog_test: passed (release default)");
#endif
    return 0;
}
#endif
