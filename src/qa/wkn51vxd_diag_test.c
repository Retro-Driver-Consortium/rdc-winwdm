/* WKN51.VXD diagnostic dispatch over the existing fake VMM and loader.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <assert.h>
#include <sys/mman.h>
#define main loaderTests
#define WkW120PeldrGetProcAddress loaderGetProc
#define WkN51ProbeCopyPageTable loaderCopyPageTable
#define WkN51ProbeRestore loaderRestore
#include "wkn51vxd_test.c"
#undef WkN51ProbeRestore
#undef WkN51ProbeCopyPageTable
#undef WkW120PeldrGetProcAddress
#undef main

#include "wkw120vxd_types.h"
typedef unsigned long long ULONGLONG;
#define NTAPI WKW120_STDCALL
#include "wk_diag_table.h"

typedef struct {
    unsigned long Internal1, VmHandle, Internal2, Code;
    unsigned long In, InBytes, Out, OutBytes, Returned, Overlapped;
    unsigned long Device, Process;
} TEST_DIOC;

unsigned long WK_CDECL WkN51VxdControl(const TEST_DIOC *);

#define USER_BASE 0x20000000UL
#define USER_PAGES 4

static WK_DIAG_PUBLISH publishDiag;
static ULONG now;
static unsigned clocks, binds, locks[USER_PAGES], ptes[USER_PAGES], failPage;
static WK_DIAG_TICKET retired[WK_DIAG_ROWS + 1];
static const TEST_DIOC *readDuringRestore;
static WK_DIAG_TICKET *updateDuringRestore;
static WK_DIAG_ROW *updatedRow;
static int checkRestore;

void WK_CDECL WkN51ProbeRestore(unsigned flags)
{
    loaderRestore(flags);
    if (checkRestore) {
        const TEST_DIOC *p = readDuringRestore;
        checkRestore = 0;
        CHECK(*(const unsigned char *)p->Out == 0xa5);
        CHECK(WkN51VxdControl(p) == 170);
        CHECK(*(const unsigned char *)p->Out == 0xa5);
        publishDiag(WK_DIAG_UPDATE, updateDuringRestore, updatedRow, now);
    }
}

static ULONG NTAPI diagNow(void)
{
    CHECK(probeMasked);
    ++clocks;
    checkRestore = readDuringRestore != NULL;
    return now;
}

static WK_DIAG_CLOCK NTAPI bindDiag(WK_DIAG_PUBLISH publish)
{
    CHECK(!probeMasked && publish && !published);
    ++binds;
    publishDiag = publish;
    return diagNow;
}

static long WKW120_STDCALL initializeBeforeRollback(void)
{
    const WK_DIAG_ROW row = {0};
    unsigned i;

    for (i = 0; i <= WK_DIAG_ROWS; ++i)
        publishDiag(WK_DIAG_REGISTER, &retired[i], &row, 0);
    CHECK(retired[WK_DIAG_ROWS].Slot == WK_DIAG_ROWS && retired[WK_DIAG_ROWS].Generation);
    return initialize();
}

void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list)
{
    if (!strcmp(name, WK51_BIND_DIAG)) {
        CHECK(module == 20 && !list);
        return (void *)bindDiag;
    }
    if (failAdd && !strcmp(name, "WkN50Initialize"))
        return (void *)initializeBeforeRollback;
    return loaderGetProc(module, name, list);
}

unsigned WK_CDECL WkN51ProbeCopyPageTable(unsigned page, unsigned count, unsigned *entry, unsigned flags)
{
    unsigned index = page - (USER_BASE / PROBE_PAGE);
    if (index >= USER_PAGES) return loaderCopyPageTable(page, count, entry, flags);
    CHECK(!probeMasked && count == 1 && !flags && locks[index]);
    *entry = ptes[index];
    return 1;
}

unsigned long WK_CDECL WkW120LinPageLock(unsigned long page, unsigned long count, unsigned long flags)
{
    unsigned long index = page - USER_BASE / PROBE_PAGE;
    assert(index < USER_PAGES);
    CHECK(!probeMasked && count == 1);
    CHECK(flags == (index ? 0x80000000UL : 0));
    if (index == failPage) return 0;
    ++locks[index];
    return page * PROBE_PAGE;
}

unsigned long WK_CDECL WkW120LinPageUnLock(unsigned long page, unsigned long count, unsigned long flags)
{
    unsigned long index = page - USER_BASE / PROBE_PAGE;
    CHECK(!probeMasked && !flags && count && index + count <= USER_PAGES);
    while (count--) {
        CHECK(locks[index] > 0);
        --locks[index++];
    }
    return 1;
}

static void query(const TEST_DIOC *p, unsigned long status)
{
    unsigned i;
    CHECK(WkN51VxdControl(p) == status && !probeMasked);
    for (i = 0; i < USER_PAGES; ++i) CHECK(locks[i] == 0);
}

static void selectLibrary(unsigned edition, int refuse)
{
    unsigned before = binds;
    reset();
    if (edition == 0) {
        detectors[WKN51_NATIVE_NDIS] = -9;
        detectors[WKN50_MINIPORT] = detectors[WKN50_IM_DEVICE] = 0;
        expected = &WkN50Entry;
    } else if (edition == 2) {
        detectors[WKN51_SAFE_QUERY] = 0;
    }
    failAdd = refuse;
    WkW120VxdDeviceInit();
    CHECK(binds == before + 1 && initialized == 1);
    CHECK((published != 0) == !refuse);
    CHECK(strstr(library, edition == 0 ? "WKN50F.SYS" :
        edition == 1 ? "WKN51L.SYS" : "WKN51M.SYS"));
}

int main(void)
{
    WK_DIAG_REQUEST *request = (void *)(USER_BASE + 32);
    WK_DIAG_REPLY *reply = (void *)(USER_BASE + 2 * PROBE_PAGE - 16);
    WK_DIAG_U32 *returned = (void *)(USER_BASE + 3 * PROBE_PAGE);
    const WK_DIAG_ROW zero = {0};
    WK_DIAG_ROW row = {0};
    WK_DIAG_TICKET ticket = {0}, stale;
    unsigned i, before;
    TEST_DIOC p = {0};

    failFast = 1;
    assert(mmap((void *)USER_BASE, USER_PAGES * PROBE_PAGE, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == (void *)USER_BASE);
    for (i = 0; i < USER_PAGES; ++i) ptes[i] = 7;
    failPage = USER_PAGES;
    request->cbSize = sizeof(*request);
    request->Version = WK_DIAG_VERSION;
    p.In = (unsigned long)request;
    p.Out = (unsigned long)reply;
    p.Returned = (unsigned long)returned;
    p.InBytes = sizeof(*request);
    p.OutBytes = sizeof(*reply);

    query(NULL, 87);
    query(&p, 0);                      /* DIOC_OPEN */
    p.Code = 0xffffffffUL;
    query(&p, 0);                      /* DIOC_CLOSEHANDLE */
    p.Code = WK_LOG_EVENTS;
    query(&p, 1);
    p.Code = WK_GATE_NDIS_SNAPSHOT;
    query(&p, 1);
    p.Code = WK51_DIAG_SNAPSHOT;
    query(&p, 21);                     /* No mapped provider yet. */
    selectLibrary(0, 1);
    query(&p, 21);                     /* Rollback dropped the clock. */
    failAdd = 0;
    WkW120VxdDeviceInit();             /* Retry without resetting the fixture. */
    CHECK(initialized == 2 && published == 1);
    CHECK(companionAdds == 4 && companionRemoves == 2 && companionTables == 6);
    query(&p, 0);
    CHECK(!reply->Count && !reply->Omitted);
    for (i = 0; i < 3; ++i) {
        selectLibrary(i, 0);
        *returned = 0;
        memset(reply, 0xa5, sizeof(*reply));
        query(&p, 0);
        CHECK(*returned == sizeof(*reply) && !reply->Count && !reply->Omitted);
        CHECK(reply->cbSize == sizeof(*reply) && reply->Version == WK_DIAG_VERSION);
        CHECK(!memcmp(&reply->Rows[0], &zero, sizeof(zero)));
    }

    row.Route = WK_DIAG_ROUTE_B;
    row.Provider = WK_DIAG_WKN51;
    row.Lifecycle = WK_DIAG_STARTING;
    row.Valid = WK_DIAG_OIDS | WK_DIAG_BSS_COUNT | WK_DIAG_BSS_AGE;
    row.BssCount = 3;
    row.Association = 99;              /* Invalid fields are cleared. */
    row.OidSubmitted = 9;
    publishDiag(WK_DIAG_REGISTER, &ticket, &row, 0xfffffff0UL);
    CHECK(ticket.Slot == retired[0].Slot && ticket.Generation != retired[0].Generation);
    stale = ticket;
    now = 16;
    memset(reply, 0xa5, sizeof(*reply));
    readDuringRestore = &p;
    updateDuringRestore = &ticket;
    updatedRow = &row;
    row.OidSubmitted = 10;
    query(&p, 0);
    readDuringRestore = NULL;
    CHECK(!checkRestore);
    CHECK(reply->Count == 1 && reply->Rows[0].Ordinal == 0);
    CHECK(reply->Rows[0].Route == WK_DIAG_ROUTE_B && reply->Rows[0].Provider == WK_DIAG_WKN51);
    CHECK(reply->Rows[0].Lifecycle == WK_DIAG_STARTING && reply->Rows[0].OidSubmitted == 9);
    CHECK(reply->Rows[0].BssCount == 3 && reply->Rows[0].BssAgeMs == 32 && !reply->Rows[0].Association);
    now += 9;
    query(&p, 0);
    CHECK(reply->Rows[0].OidSubmitted == 10 && reply->Rows[0].BssAgeMs == 9);
    row.Lifecycle = WK_DIAG_STOPPED;
    publishDiag(WK_DIAG_UPDATE, &ticket, &row, now);
    query(&p, 0);
    CHECK(reply->Rows[0].Lifecycle == WK_DIAG_STOPPED);
    publishDiag(WK_DIAG_WITHDRAW, &ticket, NULL, 0);
    row.Lifecycle = WK_DIAG_RUNNING;
    row.Provider = WK_DIAG_WKN6;
    publishDiag(WK_DIAG_REGISTER, &ticket, &row, now);
    row.Lifecycle = WK_DIAG_FAILED;
    publishDiag(WK_DIAG_UPDATE, &stale, &row, 0);
    query(&p, 0);
    CHECK(reply->Count == 1 && reply->Rows[0].Lifecycle == WK_DIAG_RUNNING);
    CHECK(reply->Rows[0].Provider == WK_DIAG_WKN6);
    publishDiag(WK_DIAG_WITHDRAW, &ticket, NULL, 0);
    query(&p, 0);
    CHECK(!reply->Count && !memcmp(&reply->Rows[0], &zero, sizeof(zero)));

    before = clocks;
    *returned = 0;
    p.Overlapped = 1;
    query(&p, 50);
    p.Overlapped = 0;
    --p.OutBytes;
    query(&p, 122);
    ++p.OutBytes;
    --p.InBytes;
    query(&p, 87);
    --p.OutBytes;
    query(&p, 87);
    ++p.OutBytes;
    p.InBytes += 2;
    query(&p, 87);
    --p.InBytes;
    request->cbSize = 0;
    query(&p, 87);
    request->cbSize = sizeof(*request);
    ++request->Version;
    query(&p, 87);
    --request->Version;
    p.Returned = p.Out + 4;
    query(&p, 87);
    p.Returned = (unsigned long)returned;
    ptes[0] = 3;
    query(&p, 87);
    ptes[0] = 7;
    ptes[2] = 5;
    query(&p, 87);                     /* Unpin the first reply page too. */
    ptes[2] = 7;
    failPage = 3;
    query(&p, 87);                     /* Returned-length mapping failed. */
    CHECK(!*returned && clocks == before);
    CHECK(munmap((void *)USER_BASE, USER_PAGES * PROBE_PAGE) == 0);
    printf("wkn51vxd_diag_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
