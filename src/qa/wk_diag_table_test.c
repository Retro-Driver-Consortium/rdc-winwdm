/* Host checks for the scalar snapshot table (record 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <string.h>
#include <ntddk.h>
#include "wk_diag_table.h"

typedef struct {
    WK_DIAG_ROW Row;
    unsigned char Private[96];
} FAKE_ADAPTER;

static void checkRoute(ULONG route, ULONG provider)
{
    WK_DIAG_TABLE table;
    WK_DIAG_TICKET tickets[WK_DIAG_ROWS + 1], stale;
    FAKE_ADAPTER adapter;
    union {
        WK_DIAG_REPLY Reply;
        WK_DIAG_REQUEST Request;
    } buffer;
    WK_DIAG_REQUEST request;
    WK_DIAG_ROW expected;
    unsigned int i;

    memset(&table, 0, sizeof(table));
    memset(tickets, 0, sizeof(tickets));
    memset(&adapter, 0xa5, sizeof(adapter));
    memset(&buffer, 0xa5, sizeof(buffer));
    request.cbSize = sizeof(request);
    request.Version = WK_DIAG_VERSION;
    assert(WkDiagFill(&table, 1, 0, &request, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_CLOSING);
    assert(WkDiagFill(&table, 0, 0, &request, sizeof(request) - 1, &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_SHORT);
    assert(WkDiagFill(&table, 0, 0, &request, sizeof(request), &buffer.Reply,
        sizeof(buffer) - 1) == WK_DIAG_SHORT);
    assert(WkDiagFill(&table, 0, 0, &request, sizeof(request) + 1, &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_INVALID);
    assert(WkDiagFill(&table, 0, 0, 0, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_INVALID);
    assert(WkDiagFill(&table, 0, 0, &request, sizeof(request), 0,
        sizeof(buffer)) == WK_DIAG_INVALID);
    ++request.Version;
    assert(WkDiagFill(&table, 0, 0, &request, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_INVALID);
    --request.Version;
    --request.cbSize;
    assert(WkDiagFill(&table, 0, 0, &request, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_INVALID);
    ++request.cbSize;
    assert(buffer.Reply.cbSize == 0xa5a5a5a5U);

    adapter.Row.Route = route;
    adapter.Row.Provider = provider;
    adapter.Row.Lifecycle = WK_DIAG_STOPPED;
    adapter.Row.Valid = WK_DIAG_OIDS | WK_DIAG_BSS_AGE | 0x80000000U;
    adapter.Row.OidSubmitted = 0xffffffffU;
    adapter.Row.OidFailed = 1;
    for (i = 0; i <= WK_DIAG_ROWS; ++i)
        WkDiagPublish(&table, WK_DIAG_REGISTER, &tickets[i], &adapter.Row, 0xfffffffeU);
    stale = tickets[0];
    WkDiagPublish(&table, WK_DIAG_WITHDRAW, &tickets[0], 0, 0);
    WkDiagPublish(&table, WK_DIAG_REGISTER, &tickets[0], &adapter.Row, 0xfffffffeU);
    adapter.Row.Lifecycle = WK_DIAG_FAILED;
    WkDiagPublish(&table, WK_DIAG_UPDATE, &stale, &adapter.Row, 3);
    WkDiagPublish(&table, WK_DIAG_WITHDRAW, &stale, 0, 0);
    buffer.Request = request;
    assert(WkDiagFill(&table, 0, 3, &buffer.Request, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_OK);
    assert(buffer.Reply.cbSize == sizeof(buffer));
    assert(buffer.Reply.Version == WK_DIAG_VERSION);
    assert(buffer.Reply.Count == WK_DIAG_ROWS && buffer.Reply.Omitted == 1);

    memset(&expected, 0, sizeof(expected));
    expected.Route = route;
    expected.Provider = provider;
    expected.Lifecycle = WK_DIAG_STOPPED;
    expected.Valid = WK_DIAG_OIDS | WK_DIAG_BSS_AGE;
    expected.OidSubmitted = 0xffffffffU;
    expected.OidFailed = 1;
    expected.BssAgeMs = 5;
    for (i = 0; i < WK_DIAG_ROWS; ++i) {
        expected.Ordinal = i;
        assert(!memcmp(&buffer.Reply.Rows[i], &expected, sizeof(expected)));
    }

    ++adapter.Row.OidSubmitted;
    WkDiagPublish(&table, WK_DIAG_UPDATE, &tickets[0], &adapter.Row, 0xfffffffeU);
    for (i = 1; i <= WK_DIAG_ROWS; ++i)
        WkDiagPublish(&table, WK_DIAG_WITHDRAW, &tickets[i], 0, 0);
    assert(WkDiagFill(&table, 0, 13, &request, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_OK);
    assert(buffer.Reply.Count == 1 && buffer.Reply.Omitted == 0);
    assert(buffer.Reply.Rows[0].Lifecycle == WK_DIAG_FAILED);
    assert(buffer.Reply.Rows[0].OidSubmitted == 0 && buffer.Reply.Rows[0].BssAgeMs == 15);
    memset(&expected, 0, sizeof(expected));
    for (i = 1; i < WK_DIAG_ROWS; ++i)
        assert(!memcmp(&buffer.Reply.Rows[i], &expected, sizeof(expected)));
    WkDiagPublish(&table, WK_DIAG_WITHDRAW, &tickets[0], 0, 0);
    assert(WkDiagFill(&table, 0, 13, &request, sizeof(request), &buffer.Reply,
        sizeof(buffer)) == WK_DIAG_OK);
    assert(buffer.Reply.Count == 0);
    assert(!memcmp(&buffer.Reply.Rows[0], &expected, sizeof(expected)));
}

static void checkClockAndLegacyBss(void)
{
    UCHAR list[4 + 104 + 116] = {0};
    ULONG count = 0;
    ULONGLONG millis = (ULONGLONG)0xffffffffU + 19;
    assert(WkDiagMilliseconds(millis * 10000 + 9999) == millis);
    assert((WK_DIAG_U32)WkDiagMilliseconds(millis * 10000) == 18);
    list[0] = 2;
    list[4] = 104;
    list[108] = 116;
    assert(WkDiagLegacyBss(list, sizeof(list), &count) && count == 2);
    assert(!WkDiagLegacyBss(list, sizeof(list) - 1, &count));
    list[220] = 1;
    assert(!WkDiagLegacyBss(list, sizeof(list), &count));
    list[0] = 0;
    assert(WkDiagLegacyBss(list, 4, &count) && count == 0);
}

int main(void)
{
    checkClockAndLegacyBss();
    assert(WH_IOCTL_NDIS_SNAPSHOT != WK_GATE_NDIS_SNAPSHOT);
    assert(WK51_DIAG_SNAPSHOT != WK_GATE_NDIS_SNAPSHOT);
    assert(IOCTL_WKN_NDIS_SNAPSHOT != IOCTL_WK51_NDIS_SNAPSHOT);
    checkRoute(WK_DIAG_ROUTE_A, WK_DIAG_HOSTED);
    checkRoute(WK_DIAG_ROUTE_A, WK_DIAG_WKN6);
    checkRoute(WK_DIAG_ROUTE_B, WK_DIAG_WKN51);
    checkRoute(WK_DIAG_ROUTE_B, WK_DIAG_WKN6);
    checkRoute(WK_DIAG_ROUTE_2000, WK_DIAG_WKN51);
    checkRoute(WK_DIAG_ROUTE_2000, WK_DIAG_WKN6);
    checkRoute(WK_DIAG_ROUTE_C, WK_DIAG_WKN6);
    return 0;
}
