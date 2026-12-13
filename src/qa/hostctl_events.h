/* HOSTCTL's versioned event snapshot reader and text export (record 0140).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINWDM_HOSTCTL_EVENTS_H
#define WINWDM_HOSTCTL_EVENTS_H

#include "../include/wk_evlog.h"

typedef struct {
    WK_EVLOG_REPLY Header;
    WK_EVLOG_RECORD Records[WK_EVLOG_CAPACITY];
} HC_EVENT_SNAPSHOT;

static int HcEventValidHeader(const HC_EVENT_SNAPSHOT *snapshot, ULONG bytes)
{
    const WK_EVLOG_REPLY *header = &snapshot->Header;

    return bytes >= sizeof(*header) && header->Version == WK_EVLOG_VERSION &&
           header->RecordSize == sizeof(WK_EVLOG_RECORD) &&
           header->Capacity == WK_EVLOG_CAPACITY && header->Retained <= header->Capacity &&
           header->Level >= WK_EVLOG_ERROR && header->Level <= WK_EVLOG_DEBUG &&
           bytes == sizeof(*header) + header->Retained * sizeof(WK_EVLOG_RECORD);
}

static const char *HcEventTag(ULONG tag)
{
    switch (tag) {
    case WK_EVLOG_HOST: return "HOST";
    case WK_EVLOG_W120: return "W120";
    case WK_EVLOG_WKN6: return "WKN6";
    case WK_EVLOG_WKN5: return "WKN5";
    case WK_EVLOG_KMDF: return "KMDF";
    case WK_EVLOG_SETP: return "SETP";
    }
    return NULL;
}

typedef int (*HC_EVENT_WRITE)(void *context, const char *line, unsigned bytes);

static int HcWriteEvents(const HC_EVENT_SNAPSHOT *snapshot, HC_EVENT_WRITE writeLine, void *context)
{
    static const struct { USHORT Id; const char *Name; unsigned Args; } events[] = {
#define HC_EVENT_NAME(symbol, id, name, count) {id, name, count},
        WK_EVLOG_COMMON_EVENTS(HC_EVENT_NAME)
#undef HC_EVENT_NAME
    };
    const unsigned count = sizeof(events) / sizeof(events[0]);
    ULONG i;

    for (i = 0; i < snapshot->Header.Retained; ++i) {
        const WK_EVLOG_RECORD *r = &snapshot->Records[i];
        const char *tag = HcEventTag(r->Tag);
        char line[64];
        unsigned j, k, bytes;

        if (!tag || r->Level < WK_EVLOG_ERROR || r->Level > WK_EVLOG_DEBUG)
            return 0;
        for (j = 0; j < count; ++j)
            if (events[j].Id == r->Id) break;
        if (j == count) {
            if (r->Id < WK_EVLOG_COMPONENT_FIRST || r->Id > WK_EVLOG_COMPONENT_LAST || r->ArgCount > 4)
                return 0;
            bytes = sprintf(line, "%08lx %s %u id%04x", (unsigned long)r->Tick, tag,
                            (unsigned)r->Level, (unsigned)r->Id);
        } else {
            if (r->ArgCount != events[j].Args) return 0;
            bytes = sprintf(line, "%08lx %s %u %s", (unsigned long)r->Tick, tag,
                            (unsigned)r->Level, events[j].Name);
        }
        for (k = 0; k < r->ArgCount; ++k)
            bytes += sprintf(line + bytes, " %08lx", (unsigned long)r->Args[k]);
        line[bytes++] = '\r';
        line[bytes++] = '\n';
        if (!writeLine(context, line, bytes)) return 0;
    }
    return 1;
}

typedef struct {
    HC_EVENT_WRITE Write;
    int (*Close)(void *context);
    int (*Replace)(void *context);
    void (*Discard)(void *context);
} HC_EVENT_SAVE;

static int HcSaveEvents(const HC_EVENT_SNAPSHOT *snapshot, const HC_EVENT_SAVE *ops, void *context)
{
    int complete = HcWriteEvents(snapshot, ops->Write, context);
    int closed = ops->Close(context);

    if (complete && closed && ops->Replace(context)) return 1;
    ops->Discard(context);
    return 0;
}

#endif
