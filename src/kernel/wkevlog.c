/* Portable common event ring (record 0140).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef WK_EVLOG_VXD
#include "wkw120vxd_types.h"
#else
#include <ntddk.h>
#endif
#include "wk_evlog.h"

static WK_EVLOG_ENV WkEvEnv;
static WK_EVLOG_RECORD WkEvRing[WK_EVLOG_CAPACITY];
static ULONG WkEvNext, WkEvRetained, WkEvSequence, WkEvGeneration;
static volatile ULONG WkEvLost, WkEvLevel;
static int WkEvMirror;

static int WkEvValidTag(ULONG tag)
{
    switch (tag) {
    case WK_EVLOG_HOST:
    case WK_EVLOG_W120:
    case WK_EVLOG_WKN6:
    case WK_EVLOG_WKN5:
    case WK_EVLOG_KMDF:
    case WK_EVLOG_SETP:
        return 1;
    }
    return 0;
}

static int WkEvValidLevel(ULONG level)
{
    return level >= WK_EVLOG_ERROR && level <= WK_EVLOG_DEBUG;
}

static int WkEvValidEvent(ULONG id, ULONG count)
{
    switch (id) {
#define WK_EVLOG_ARGS(symbol, number, name, args) case number: return count == args;
        WK_EVLOG_COMMON_EVENTS(WK_EVLOG_ARGS)
#undef WK_EVLOG_ARGS
    }
    return id >= WK_EVLOG_COMPONENT_FIRST && id <= WK_EVLOG_COMPONENT_LAST &&
           count <= 4;
}

void WkEvLogInit(const WK_EVLOG_ENV *env, ULONG level, ULONG mirror)
{
    WkEvEnv = *env;
    WkEvNext = 0;
    WkEvRetained = 0;
    WkEvSequence = 0;
    WkEvLost = 0;
    ++WkEvGeneration;
    if (!WkEvValidLevel(level)) {
#ifdef WK_CM_TRACE
        level = WK_EVLOG_DEBUG;
#else
        level = WK_EVLOG_WARN;
#endif
    }
    WkEvLevel = level;
    WkEvMirror = mirror == 1;
}

static int WkEvAdmitted(ULONG level)
{
    return level <= WK_EVLOG_WARN || level <= WkEvEnv.Load(&WkEvLevel);
}

void WkEvLogEvent(ULONG tag, ULONG id, ULONG level, ULONG count,
                  ULONG arg0, ULONG arg1, ULONG arg2, ULONG arg3)
{
    WK_EVLOG_RECORD record;
    ULONG token, bytes;
    char line[WK_EVLOG_LINE_BYTES];

    if (!WkEvEnv.TryLock) return;
    if (!WkEvValidLevel(level) || !WkEvAdmitted(level) ||
        !WkEvValidTag(tag) || !WkEvValidEvent(id, count))
        return;

    if (!WkEvEnv.TryLock(&token)) {
        WkEvEnv.Increment(&WkEvLost);
        return;
    }
    /* A level change can win the lock after the first check. */
    if (!WkEvAdmitted(level)) {
        WkEvEnv.Unlock(token);
        return;
    }

    record.Seq = WkEvSequence++;
    record.Tick = WkEvEnv.Milliseconds();
    record.Tag = tag;
    record.Id = (USHORT)id;
    record.Level = (UCHAR)level;
    record.ArgCount = (UCHAR)count;
    record.Args[0] = count > 0 ? arg0 : 0;
    record.Args[1] = count > 1 ? arg1 : 0;
    record.Args[2] = count > 2 ? arg2 : 0;
    record.Args[3] = count > 3 ? arg3 : 0;
    WkEvRing[WkEvNext] = record;
    WkEvNext = (WkEvNext + 1) % WK_EVLOG_CAPACITY;
    if (WkEvRetained == WK_EVLOG_CAPACITY)
        WkEvEnv.Increment(&WkEvLost);
    else
        ++WkEvRetained;
    WkEvEnv.Unlock(token);

    if ((WkEvMirror && WkEvEnv.Mirror) || WkEvEnv.Text) {
        bytes = WkEvLogRender(&record, line, sizeof(line));
        if (WkEvMirror && WkEvEnv.Mirror) WkEvEnv.Mirror(line, bytes);
        if (WkEvEnv.Text) WkEvEnv.Text(line, bytes);
    }
}

int WkEvLogSetLevel(ULONG level)
{
    ULONG token;

    if (!WkEvEnv.TryLock || !WkEvValidLevel(level) || !WkEvEnv.TryLock(&token))
        return 0;
    WkEvEnv.Store(&WkEvLevel, level);
    WkEvEnv.Unlock(token);
    return 1;
}

static void WkEvCopyLongs(ULONG *out, const ULONG *in, ULONG bytes)
{
    bytes /= sizeof(ULONG);
    while (bytes--)
        *out++ = *in++;
}

ULONG WkEvLogCopy(void *out, ULONG capacity)
{
    WK_EVLOG_REPLY reply;
    UCHAR *dest = (UCHAR *)out;
    ULONG token, bytes, pos, i;

    if (!WkEvEnv.TryLock || capacity < sizeof(reply) || !WkEvEnv.TryLock(&token))
        return 0;

    bytes = sizeof(reply) + WkEvRetained * sizeof(WK_EVLOG_RECORD);
    if (capacity < bytes) {
        WkEvEnv.Unlock(token);
        return 0;
    }

    pos = (WkEvNext + WK_EVLOG_CAPACITY - WkEvRetained) % WK_EVLOG_CAPACITY;
    for (i = 0; i < WkEvRetained; ++i) {
        WkEvCopyLongs((ULONG *)(dest + sizeof(reply) + i * sizeof(WK_EVLOG_RECORD)),
                      (const ULONG *)&WkEvRing[pos], sizeof(WK_EVLOG_RECORD));
        pos = (pos + 1) % WK_EVLOG_CAPACITY;
    }
    /* Contending producers can update Lost while the records are stable. */
    reply.Lost = WkEvEnv.Load(&WkEvLost);
    reply.Version = WK_EVLOG_VERSION;
    reply.RecordSize = sizeof(WK_EVLOG_RECORD);
    reply.Capacity = WK_EVLOG_CAPACITY;
    reply.Retained = WkEvRetained;
    reply.Generation = WkEvGeneration;
    reply.Level = WkEvEnv.Load(&WkEvLevel);
    WkEvCopyLongs((ULONG *)dest, (const ULONG *)&reply, sizeof(reply));
    WkEvEnv.Unlock(token);
    return bytes;
}

static void WkEvHex(char *out, ULONG digits, ULONG value)
{
    static const char hex[] = "0123456789abcdef";

    while (digits) {
        out[--digits] = hex[value & 15];
        value >>= 4;
    }
}

ULONG WkEvLogRender(const WK_EVLOG_RECORD *record, char *out, ULONG capacity)
{
    ULONG i, length = 20U + record->ArgCount * 9U + 2U;

    if (!WkEvValidTag(record->Tag) || !WkEvValidLevel(record->Level) ||
        !WkEvValidEvent(record->Id, record->ArgCount) || capacity <= length)
        return 0;

    WkEvHex(out, 8, record->Tick);
    out[8] = ' ';
    for (i = 0; i < 4; ++i)
        out[9 + i] = (char)((record->Tag >> (8 * i)) & 0xff);
    out[13] = ' ';
    out[14] = (char)('0' + record->Level);
    out[15] = ' ';
    WkEvHex(out + 16, 4, record->Id);
    out += 20;
    for (i = 0; i < record->ArgCount; ++i) {
        *out++ = ' ';
        WkEvHex(out, 8, record->Args[i]);
        out += 8;
    }
    *out++ = '\r';
    *out++ = '\n';
    *out = '\0';
    return length;
}
