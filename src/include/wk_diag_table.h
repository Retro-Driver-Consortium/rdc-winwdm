/* Resident scalar publications and snapshot encoding (record 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DIAG_TABLE_H
#define WK_DIAG_TABLE_H

#include "wk_diag_snapshot.h"

/* NdisGetSystemUpTimeEx's InterruptTime source counts 100 ns units.
 * Divide the two DWORDs without requiring a compiler runtime helper. */
static __inline ULONGLONG WkDiagMilliseconds(ULONGLONG ticks)
{
    union {
        ULONGLONG Quad;
        struct { WK_DIAG_U32 Low, High; } Word;
    } in, out;
    unsigned i, remainder;
    in.Quad = ticks;
    remainder = in.Word.High % 10000;
    out.Word.High = in.Word.High / 10000;
    out.Word.Low = 0;
    for (i = 0; i < 32; ++i) {
        remainder = (remainder << 1) | (in.Word.Low >> 31);
        in.Word.Low <<= 1;
        out.Word.Low <<= 1;
        if (remainder >= 10000) {
            remainder -= 10000;
            out.Word.Low |= 1;
        }
    }
    return out.Quad;
}

typedef struct {
    ULONG Slot, Generation;
} WK_DIAG_TICKET;

typedef struct {
    ULONG Generation, RefreshTick;
    WK_DIAG_ROW Row;
} WK_DIAG_ENTRY;

typedef struct {
    ULONG Generation, Omitted;
    WK_DIAG_ENTRY Entries[WK_DIAG_ROWS];
} WK_DIAG_TABLE;

enum { WK_DIAG_REGISTER, WK_DIAG_UPDATE, WK_DIAG_WITHDRAW };
typedef void (NTAPI *WK_DIAG_PUBLISH)(ULONG operation, WK_DIAG_TICKET *ticket,
    const WK_DIAG_ROW *row, ULONG refreshTick);

typedef void (NTAPI *WK_DIAG_BIND)(WK_DIAG_PUBLISH publish);

/* WkN51NativeProbe carries one synchronous, private x86 publication.
 * These native pointers never enter the fixed-width IOCTL reply. The
 * resident owner copies the row before returning. */
typedef struct {
    WK_DIAG_TICKET *Ticket;
    const WK_DIAG_ROW *Row;
    ULONG RefreshTick;
} WK_DIAG_PUBLICATION;

typedef ULONG (NTAPI *WK_DIAG_CLOCK)(void);
typedef WK_DIAG_CLOCK (NTAPI *WK_DIAG_BIND_9X)(WK_DIAG_PUBLISH publish);

enum {
    WK_DIAG_OK, WK_DIAG_SHORT, WK_DIAG_INVALID, WK_DIAG_CLOSING
};

/* The dispatch owner serializes publication and fill with the same lock.
 * Only the lifecycle owner registers or withdraws its ticket. A producer
 * can update only the generation that it registered. */
static __inline void WkDiagPublish(WK_DIAG_TABLE *table, ULONG operation,
    WK_DIAG_TICKET *ticket, const WK_DIAG_ROW *row, ULONG refreshTick)
{
    WK_DIAG_ENTRY *entry;
    ULONG i;

    if (operation == WK_DIAG_REGISTER) {
        if (ticket->Generation) return;
        for (i = 0; i < WK_DIAG_ROWS && table->Entries[i].Generation; ++i) {}
        if (++table->Generation == 0) ++table->Generation;
        ticket->Generation = table->Generation;
        ticket->Slot = i;
        if (i == WK_DIAG_ROWS) {
            ++table->Omitted;
            return;
        }
        table->Entries[i].Generation = ticket->Generation;
    }
    if (!ticket->Generation) return;
    if (ticket->Slot == WK_DIAG_ROWS) {
        if (operation == WK_DIAG_WITHDRAW) {
            --table->Omitted;
            ticket->Generation = 0;
        }
        return;
    }
    if (ticket->Slot > WK_DIAG_ROWS) return;
    entry = &table->Entries[ticket->Slot];
    if (entry->Generation != ticket->Generation) return;
    if (operation == WK_DIAG_WITHDRAW) {
        entry->Generation = 0;
        ticket->Generation = 0;
        return;
    }
    entry->Row = *row;
    entry->RefreshTick = refreshTick;
}

/* The request may alias the reply (METHOD_BUFFERED). Validate it before
 * clearing output. No producer context or private wire data enters here. */
static __inline int WkDiagFill(const WK_DIAG_TABLE *table, int closing, ULONG now,
    const WK_DIAG_REQUEST *request, ULONG inputLength,
    WK_DIAG_REPLY *reply, ULONG outputLength)
{
    unsigned char *bytes;
    ULONG i;

    if (closing) return WK_DIAG_CLOSING;
    if (inputLength < sizeof(*request) || outputLength < sizeof(*reply))
        return WK_DIAG_SHORT;
    if (!request || !reply || inputLength != sizeof(*request) ||
        request->cbSize != sizeof(*request) || request->Version != WK_DIAG_VERSION)
        return WK_DIAG_INVALID;
    bytes = (unsigned char *)reply;
    for (i = 0; i < sizeof(*reply); ++i) bytes[i] = 0;
    reply->cbSize = sizeof(*reply);
    reply->Version = WK_DIAG_VERSION;
    reply->Omitted = table->Omitted;
    for (i = 0; i < WK_DIAG_ROWS; ++i) {
        const WK_DIAG_ENTRY *entry = &table->Entries[i];
        const WK_DIAG_ROW *source = &entry->Row;
        WK_DIAG_ROW *row;
        if (!entry->Generation) continue;
        row = &reply->Rows[reply->Count];
        row->Ordinal = reply->Count++;
        row->Route = source->Route;
        row->Provider = source->Provider;
        row->Lifecycle = source->Lifecycle;
        row->Valid = source->Valid & WK_DIAG_VALID;
        if (row->Valid & WK_DIAG_OIDS) {
            row->OidSubmitted = source->OidSubmitted;
            row->OidFailed = source->OidFailed;
        }
        if (row->Valid & WK_DIAG_ASSOCIATION) row->Association = source->Association;
        if (row->Valid & WK_DIAG_BSS_COUNT) row->BssCount = source->BssCount;
        if (row->Valid & WK_DIAG_BSS_AGE) row->BssAgeMs = now - entry->RefreshTick;
        if (row->Valid & WK_DIAG_SCAN_CACHE) row->ScanCacheFresh = source->ScanCacheFresh;
        if (row->Valid & WK_DIAG_SCAN_LINK) row->ScanLinkActive = source->ScanLinkActive;
    }
    return WK_DIAG_OK;
}

/* XP DDK ndis.h, NDIS_802_11_BSSID_LIST and its EX form.
 * Read only the count, entry lengths and EX IEs length. */
static __inline ULONG WkDiagWireUlong(const UCHAR *p)
{
    return (ULONG)p[0] | (ULONG)p[1] << 8 | (ULONG)p[2] << 16 | (ULONG)p[3] << 24;
}

static __inline int WkDiagLegacyBss(const UCHAR *p, ULONG length, ULONG *count)
{
    ULONG n, i, size;
    if (!p || length < 4) return 0;
    n = WkDiagWireUlong(p);
    p += 4;
    length -= 4;
    if (n > length / 104) return 0;
    for (i = 0; i < n; ++i) {
        if (length < 104) return 0;
        size = WkDiagWireUlong(p);
        if (size > length ||
            (size != 104 && (size < 116 || WkDiagWireUlong(p + 112) > size - 116)))
            return 0;
        p += size;
        length -= size;
    }
    *count = n;
    return 1;
}

#endif
