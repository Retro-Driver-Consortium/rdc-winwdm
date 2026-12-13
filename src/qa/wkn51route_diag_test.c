/* WKN51R.SYS scalar publication at the routed miniport boundary.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef INCLUDE_DIAG_DRIVER
/* Reuse the route fixture's kernel fakes, with a separate native probe. */
#undef WkN51NativeProbe
#include "../ndis/wkn51.h"
static ULONGLONG KeQueryInterruptTime(void);
#include "../ndis/wkn51.c"
#define WkN51NativeProbe fixtureNativeProbe
#else
#define WK51_SOURCE "wkn51route_diag_test.c"
#define WK51_DIAG_TEST
#define INCLUDE_DIAG_DRIVER
#define WkN51NativeProbe fixtureNativeProbe
#define main routeTests
#include "wkn51_test.c"
#undef main
#undef WkN51NativeProbe

static WK_DIAG_TABLE table;
static WKN_MINIPORT_BLOCK block[2];
static ULONG lifecycle[WK_DIAG_FAILED + 1], statusSeen, completions;
static unsigned replacementStatusCalls;
static unsigned long long interruptTime;
static unsigned requestKind;

static ULONGLONG KeQueryInterruptTime(void) { return interruptTime; }

PVOID WK51_API WkN51NativeProbe(unsigned operation, PVOID arg, const char *name)
{
    const WK_DIAG_PUBLICATION *p = arg;
    if (operation < WK51_DIAG_REGISTER || operation > WK51_DIAG_WITHDRAW)
        return fixtureNativeProbe(operation, arg, name);
    CHECK(locked && !name && p && p->Ticket && p->Row);
    CHECK(p->Row->Route == WK_DIAG_ROUTE_B && p->Row->Provider == WK_DIAG_WKN51);
    CHECK(p->Row->Lifecycle >= WK_DIAG_STARTING && p->Row->Lifecycle <= WK_DIAG_FAILED);
    ++lifecycle[p->Row->Lifecycle];
    WkDiagPublish(&table, operation - WK51_DIAG_REGISTER, p->Ticket, p->Row, p->RefreshTick);
    return NULL;
}

VOID WK51_API NdisMQueryInformationComplete(PVOID handle, ULONG status)
{
    callback();
    CHECK(handle == &block[0] && status == WK51_FAILURE);
    ++completions;
}

VOID WK51_API NdisMSetInformationComplete(PVOID handle, ULONG status)
{
    NdisMQueryInformationComplete(handle, status);
}

VOID WK51_API NdisMIndicateStatus(PVOID handle, ULONG status, PVOID buffer, unsigned bytes)
{
    callback();
    CHECK(handle == &block[0] && !buffer && !bytes);
    statusSeen = status;
}

static VOID WK51_API replacementStatus(PVOID handle, ULONG status, PVOID buffer, unsigned bytes)
{
    ++replacementStatusCalls;
    NdisMIndicateStatus(handle, status, buffer, bytes);
}

static void replaceStatusSlot(PVOID handle)
{
    WKN_MINIPORT_BLOCK *adapter = handle;
    adapter->StatusHandler = (PVOID)replacementStatus;
}

static ULONG WK51_API diagInitialize(PULONG error, unsigned *selected, unsigned *media,
    unsigned count, PVOID handle, PVOID config)
{
    (void)error; (void)selected; (void)media; (void)count; (void)config;
    Wk51Attributes(handle, handle, 0, 0, 0);
    if (!initializeFail && handle == &block[0]) {
        Wk51AttributesLegacy(handle, handle, FALSE, 0);
        nativeAttributesWrite = replaceStatusSlot;
        Wk51Attributes(handle, handle, 0, 0, 0);
        nativeAttributesWrite = NULL;
        Wk51Attributes(handle, handle, 0, 0, 0);
    }
    return initializeFail ? WK51_FAILURE : WK51_OK;
}

static ULONG WK51_API diagRequest(PVOID context, ULONG oid, PVOID buffer,
    unsigned bytes, unsigned *done, unsigned *needed)
{
    WKN_MINIPORT_BLOCK *adapter = context;
    unsigned char *reply = buffer;
    (void)needed;
    callback();
    if (requestKind == 1) return WK51_PENDING;
    if (requestKind == 2) {
        ((WK51_DIAG_COMPLETE)adapter->SetCompleteHandler)(adapter, WK51_FAILURE);
        return WK51_FAILURE;
    }
    CHECK(oid == 0x0d010217UL && bytes >= 108);
    reply[0] = 1;                      /* One fixed-length legacy BSS entry. */
    reply[4] = 104;
    *done = 108;
    return WK51_OK;
}

static void snapshot(WK_DIAG_REPLY *reply)
{
    const WK_DIAG_REQUEST request = { sizeof(request), WK_DIAG_VERSION };
    CHECK(WkDiagFill(&table, 0, (ULONG)WkDiagMilliseconds(interruptTime),
        &request, sizeof(request), reply, sizeof(*reply)) == WK_DIAG_OK);
}

int main(void)
{
    WK51_CHARS c = sample();
    WK_DIAG_REPLY reply;
    UCHAR bss[108] = {0};
    ULONG error;
    unsigned selected, media, done = 0, needed = 0;

    failFast = 1;
    c.InitializeHandler = diagInitialize;
    c.QueryInformationHandler = c.SetInformationHandler = diagRequest;
    begin(&c);
    block[0].QueryCompleteHandler = (PVOID)NdisMQueryInformationComplete;
    block[0].SetCompleteHandler = (PVOID)NdisMSetInformationComplete;
    block[0].StatusHandler = (PVOID)NdisMIndicateStatus;

    initializeFail = 1;
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &block[0], NULL) == WK51_FAILURE);
    snapshot(&reply);
    CHECK(!reply.Count && lifecycle[WK_DIAG_FAILED]);
    CHECK(block[0].QueryCompleteHandler == (PVOID)NdisMQueryInformationComplete);
    initializeFail = 0;
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &block[0], NULL) == WK51_OK);
    CHECK(registered.InitializeHandler(&error, &selected, &media, 1, &block[1], NULL) == WK51_OK);
    snapshot(&reply);
    CHECK(reply.Count == 2 && reply.Rows[0].Lifecycle == WK_DIAG_RUNNING);
    CHECK(reply.Rows[0].Valid == WK_DIAG_OIDS && !reply.Rows[0].OidSubmitted);

    ((WK51_DIAG_STATUS)block[0].StatusHandler)(&block[0], 0x4001000bUL, NULL, 0);
    CHECK(statusSeen == 0x4001000bUL && replacementStatusCalls == 1);
    snapshot(&reply);
    CHECK(!(reply.Rows[0].Valid & WK_DIAG_ASSOCIATION)); /* Wireless not established yet. */
    CHECK(!find(&block[0], 1)->DiagRow.Association);

    interruptTime = 23 * 10000ULL;
    CHECK(registered.QueryInformationHandler(&block[0], 0x0d010217UL, bss, sizeof(bss),
        &done, &needed) == WK51_OK);
    interruptTime = 47 * 10000ULL;
    snapshot(&reply);
    CHECK(reply.Rows[0].OidSubmitted == 1 && !reply.Rows[0].OidFailed);
    CHECK(reply.Rows[0].Valid == (WK_DIAG_OIDS | WK_DIAG_ASSOCIATION | WK_DIAG_BSS_COUNT | WK_DIAG_BSS_AGE));
    CHECK(reply.Rows[0].Association == WK_DIAG_CONNECTED && reply.Rows[0].BssCount == 1);
    CHECK(reply.Rows[0].BssAgeMs == 24);

    requestKind = 1;
    CHECK(registered.QueryInformationHandler(&block[0], 7, bss, sizeof(bss),
        &done, &needed) == WK51_PENDING);
    snapshot(&reply);
    CHECK(reply.Rows[0].OidSubmitted == 2 && !reply.Rows[0].OidFailed);
    ((WK51_DIAG_COMPLETE)block[0].QueryCompleteHandler)(&block[0], WK51_FAILURE);
    snapshot(&reply);
    CHECK(completions == 1 && reply.Rows[0].OidFailed == 1);
    requestKind = 2;
    CHECK(registered.SetInformationHandler(&block[0], 7, bss, sizeof(bss),
        &done, &needed) == WK51_FAILURE);
    snapshot(&reply);
    CHECK(completions == 2 && reply.Rows[0].OidSubmitted == 3 && reply.Rows[0].OidFailed == 2);
    CHECK(!reply.Rows[1].OidSubmitted && !reply.Rows[1].OidFailed);

    registered.HaltHandler(&block[0]);
    snapshot(&reply);
    CHECK(reply.Count == 1 && reply.Rows[0].Ordinal == 0 && !reply.Rows[0].OidSubmitted);
    CHECK(block[0].StatusHandler == (PVOID)replacementStatus);
    registered.HaltHandler(&block[1]);
    snapshot(&reply);
    CHECK(!reply.Count && !reply.Omitted && !allocations);
    CHECK(lifecycle[WK_DIAG_STARTING] && lifecycle[WK_DIAG_STOPPING] && lifecycle[WK_DIAG_STOPPED]);
    printf("wkn51route_diag_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
#endif
