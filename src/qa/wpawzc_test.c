/* Host test of wpa/port/wkwpawzc.c (design record 0036, section 3.11): the
 * Wireless Zero Configuration decision and the choice of the adapter served,
 * over model calls. It checks the GUID text and its comparison; the
 * service's state through a model service control manager (opens failing,
 * the service absent, its query failing, stopped, running, and the pending
 * and paused states, which never authorize), every handle closed once on
 * each path; the setting of an interface through a model Native Wifi API
 * (the open, the enumeration and the query failing, the interface listed
 * with the setting on and off, not listed, a list longer than the bound, a
 * list missing), every block freed once and the handle closed; the verdict
 * for each combination, asked of the door's binding of the adapter alone (no
 * address matched), a missing or malformed binding name refused before the
 * setting is asked; what a served adapter keeps (withdrawn: kept; live: only
 * while free); and the choice: the lowest wireless adapter, a saved one, a
 * saved one refused leaving none, a managed one passed over for the next free
 * one, and no gate on Windows 95, 98 and ME.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../wpa/port/wkwpawzc.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static const unsigned char GUID_A[16] = {
    0x78, 0x56, 0x34, 0x12, 0xBC, 0x9A, 0xF0, 0xDE, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF
};
static const char TEXT_A[] = "{12345678-9ABC-DEF0-0123-456789ABCDEF}";
static const unsigned char GUID_B[16] = {
    1, 0, 0, 0, 2, 0, 3, 0, 4, 5, 6, 7, 8, 9, 10, 11
};
static const char TEXT_B[] = "{00000001-0002-0003-0405-060708090A0B}";

/* ------------------------------------------------- the service control manager */

typedef struct {
    int managerFails, serviceFails, queryFails;
    unsigned long serviceError, state;
    int open, closed, managerOpen, serviceOpen, managerClosed, serviceClosed;
    char name[16];
} Scm;
static int handles[2];
static void *scmOpenManager(void *ctx)
{
    Scm *s = ctx;
    if (s->managerFails) return NULL;
    ++s->open; ++s->managerOpen;
    return &handles[0];
}
static void *scmOpenService(void *ctx, void *manager, const char *name, unsigned long *error)
{
    Scm *s = ctx;
    CHECK(manager == &handles[0]);
    strncpy(s->name, name, sizeof(s->name) - 1);
    if (s->serviceFails) { *error = s->serviceError; return NULL; }
    ++s->open; ++s->serviceOpen;
    return &handles[1];
}
static int scmQuery(void *ctx, void *service, unsigned long *state)
{
    Scm *s = ctx;
    CHECK(service == &handles[1]);
    if (s->queryFails) return 0;
    *state = s->state;
    return 1;
}
static void scmClose(void *ctx, void *handle)
{
    Scm *s = ctx;
    CHECK(handle == &handles[0] || handle == &handles[1]);
    if (handle == &handles[0]) { CHECK(s->serviceClosed == s->serviceOpen); ++s->managerClosed; }
    else ++s->serviceClosed;
    ++s->closed;
}
static const WKWZC_SCM scm = { scmOpenManager, scmOpenService, scmQuery, scmClose };

static int serviceCase(Scm s)
{
    int state = WkWzcServiceState(&scm, &s);
    CHECK(s.open == s.closed);
    CHECK(s.managerClosed == s.managerOpen && s.serviceClosed == s.serviceOpen);
    if (!s.managerFails) CHECK(!strcmp(s.name, "WZCSVC"));
    return state;
}

static void testService(void)
{
    Scm s;
    memset(&s, 0, sizeof(s));
    s.managerFails = 1;
    CHECK(serviceCase(s) == WKWZC_SVC_UNKNOWN);
    memset(&s, 0, sizeof(s));
    s.serviceFails = 1; s.serviceError = 1060;
    CHECK(serviceCase(s) == WKWZC_SVC_ABSENT);
    s.serviceError = 5;                          /* access denied */
    CHECK(serviceCase(s) == WKWZC_SVC_UNKNOWN);
    memset(&s, 0, sizeof(s));
    s.queryFails = 1;
    CHECK(serviceCase(s) == WKWZC_SVC_UNKNOWN);
    memset(&s, 0, sizeof(s));
    s.state = 1;                                 /* SERVICE_STOPPED */
    CHECK(serviceCase(s) == WKWZC_SVC_STOPPED);
    s.state = 4;                                 /* SERVICE_RUNNING */
    CHECK(serviceCase(s) == WKWZC_SVC_RUNNING);
    s.state = 2;                                 /* SERVICE_START_PENDING */
    CHECK(serviceCase(s) == WKWZC_SVC_PENDING);
    s.state = 3;                                 /* SERVICE_STOP_PENDING: not stopped yet */
    CHECK(serviceCase(s) == WKWZC_SVC_PENDING);
    s.state = 7;                                 /* SERVICE_PAUSED */
    CHECK(serviceCase(s) == WKWZC_SVC_PENDING);
    s.state = 5;                                 /* SERVICE_CONTINUE_PENDING */
    CHECK(serviceCase(s) == WKWZC_SVC_PENDING);
}

/* ------------------------------------------------------------ the Native Wifi API */

typedef struct {
    int openFails, enumFails, queryFails, queryAllocates, nullList;
    unsigned long count;
    WKWZC_WLAN_IFACE list[80];
    int enabled[80];
    int opened, closed, allocated, freed, queries, listFreed, valueFreed, valueGiven;
} Wlan;
static char blocks[200];
static void *wlanOpen(void *ctx)
{
    Wlan *w = ctx;
    if (w->openFails) return NULL;
    ++w->opened;
    return &blocks[0];
}
static int wlanEnum(void *ctx, void *handle, const WKWZC_WLAN_IFACE **list, unsigned long *count, void **memory)
{
    Wlan *w = ctx;
    CHECK(handle == &blocks[0]);
    if (w->enumFails) return 0;
    *list = w->nullList ? NULL : w->list;
    *count = w->count;
    *memory = &blocks[1];
    ++w->allocated;
    return 1;
}
static int wlanQuery(void *ctx, void *handle, const unsigned char guid[16], int *enabled, void **memory)
{
    Wlan *w = ctx;
    unsigned long i;
    CHECK(handle == &blocks[0]);
    ++w->queries;
    if (w->queryFails) {
        if (w->queryAllocates) { *memory = &blocks[2]; ++w->allocated; ++w->valueGiven; }
        return 0;
    }
    for (i = 0; i < w->count; ++i)
        if (!memcmp(w->list[i].Guid, guid, 16)) break;
    CHECK(i < w->count);
    *enabled = i < w->count ? w->enabled[i] : 0;
    *memory = &blocks[2];
    ++w->allocated; ++w->valueGiven;
    return 1;
}
static void wlanFree(void *ctx, void *memory)
{
    Wlan *w = ctx;
    CHECK(memory == &blocks[1] || memory == &blocks[2]);
    if (memory == &blocks[1]) ++w->listFreed; else ++w->valueFreed;
    ++w->freed;
}
static void wlanClose(void *ctx, void *handle)
{
    Wlan *w = ctx;
    CHECK(handle == &blocks[0]);
    ++w->closed;
}
static const WKWZC_WLAN wlan = { wlanOpen, wlanEnum, wlanQuery, wlanFree, wlanClose };

static int wlanCase(Wlan *w, const char *guid)
{
    int setting;
    w->listFreed = w->valueFreed = w->valueGiven = 0;
    w->allocated = w->freed = 0;
    setting = WkWzcAutoConf(&wlan, w, guid);
    CHECK(w->opened == w->closed);
    CHECK(w->allocated == w->freed);
    CHECK(w->valueFreed == w->valueGiven);
    CHECK(w->listFreed == (w->enumFails || w->openFails ? 0 : 1));
    return setting;
}

static void testWlan(void)
{
    static Wlan w;
    unsigned long i;
    memset(&w, 0, sizeof(w));
    w.openFails = 1;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_FAILED);
    memset(&w, 0, sizeof(w));
    w.enumFails = 1;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_FAILED);
    CHECK(w.closed == 1);
    memset(&w, 0, sizeof(w));
    w.count = 2;
    memcpy(w.list[0].Guid, GUID_B, 16); w.enabled[0] = 1;
    memcpy(w.list[1].Guid, GUID_A, 16); w.enabled[1] = 0;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_OFF);
    CHECK(wlanCase(&w, TEXT_B) == WKWZC_CONF_ON);
    CHECK(wlanCase(&w, "{12345678-9abc-def0-0123-456789abcdef}") == WKWZC_CONF_OFF);
    CHECK(wlanCase(&w, "{00000000-0000-0000-0000-000000000000}") == WKWZC_CONF_NOT_LISTED);
    CHECK(wlanCase(&w, "not a guid") == WKWZC_CONF_NOT_LISTED);
    w.queryFails = 1;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_FAILED);
    w.queryAllocates = 1;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_FAILED);
    w.queryFails = 0; w.queryAllocates = 0;
    w.count = 0;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_NOT_LISTED);
    w.count = 1; w.nullList = 1;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_FAILED);
    /* Past the bound: the 65th interface is not read. */
    memset(&w, 0, sizeof(w));
    w.count = 70;
    for (i = 0; i < 70; ++i) memcpy(w.list[i].Guid, GUID_B, 16);
    memcpy(w.list[64].Guid, GUID_A, 16);
    w.queries = 0;
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_NOT_LISTED);
    CHECK(w.queries == 0);
    memcpy(w.list[63].Guid, GUID_A, 16);
    CHECK(wlanCase(&w, TEXT_A) == WKWZC_CONF_OFF);
}

/* ------------------------------------------------------------------ the GUID text */

static void testGuid(void)
{
    char text[WKWZC_GUID_TEXT];
    WkWzcGuidText(GUID_A, text);
    CHECK(!strcmp(text, TEXT_A));
    WkWzcGuidText(GUID_B, text);
    CHECK(!strcmp(text, TEXT_B));
    CHECK(WkWzcGuidSame(TEXT_A, "{12345678-9abc-def0-0123-456789abcdef}"));
    CHECK(!WkWzcGuidSame(TEXT_A, TEXT_B));
    CHECK(!WkWzcGuidSame(TEXT_A, "{12345678-9ABC-DEF0-0123-456789ABCDEF"));
    CHECK(!WkWzcGuidSame(TEXT_A, "{12345678-9ABC-DEF0-0123-456789ABCDEF}x"));
    CHECK(!WkWzcGuidSame("{1234567G-9ABC-DEF0-0123-456789ABCDEF}", "{1234567G-9ABC-DEF0-0123-456789ABCDEF}"));
    CHECK(!WkWzcGuidSame(NULL, TEXT_A));
}

/* ---------------------------------------------------------------- the verdict */

typedef struct {
    int service;
    int nameKnown;                               /* 1 TEXT_A, 2 a text that is not a GUID's, 0 none */
    int setting;
    int nameCalls, confCalls;
    unsigned long askedNumber;
} Ops;
static int opsService(void *ctx) { Ops *o = ctx; return o->service; }
static int opsName(void *ctx, const WKN_WPA_ADAPTER *a, char guid[WKWZC_GUID_TEXT])
{
    Ops *o = ctx;
    ++o->nameCalls;
    o->askedNumber = a->Number;
    if (o->nameKnown == 1) { memcpy(guid, TEXT_A, WKWZC_GUID_TEXT); return 1; }
    if (o->nameKnown == 2) { strcpy(guid, "adapter0"); return 1; }
    return 0;
}
static int opsAutoConf(void *ctx, const char *guid)
{
    Ops *o = ctx;
    ++o->confCalls;
    CHECK(!strcmp(guid, TEXT_A));
    return o->setting;
}
static const WKWZC_OPS ops = { opsService, opsName, opsAutoConf };

static WKN_WPA_ADAPTER adapter(unsigned long number, unsigned long wireless, unsigned char tag)
{
    WKN_WPA_ADAPTER a;
    memset(&a, 0, sizeof(a));
    a.Number = number;
    a.Wireless = wireless;
    memset(a.Permanent, tag, 6);
    memset(a.Current, tag, 6);
    return a;
}

static int verdict(int service, int nameKnown, int setting)
{
    Ops o;
    WKN_WPA_ADAPTER a = adapter(9, WKN_WPA_YES, 0x10);
    memset(&o, 0, sizeof(o));
    o.service = service; o.nameKnown = nameKnown; o.setting = setting;
    return WkWzcState(&ops, &o, &a);
}

static void testState(void)
{
    Ops o;
    WKN_WPA_ADAPTER a = adapter(9, WKN_WPA_YES, 0x10);
    CHECK(verdict(WKWZC_SVC_ABSENT, 0, WKWZC_CONF_ON) == WKWZC_FREE);
    CHECK(verdict(WKWZC_SVC_STOPPED, 0, WKWZC_CONF_ON) == WKWZC_FREE);
    CHECK(verdict(WKWZC_SVC_UNKNOWN, 1, WKWZC_CONF_OFF) == WKWZC_UNKNOWN);
    /* A pending service never authorizes, even with the setting off. */
    CHECK(verdict(WKWZC_SVC_PENDING, 1, WKWZC_CONF_OFF) == WKWZC_UNKNOWN);
    CHECK(verdict(WKWZC_SVC_RUNNING, 0, WKWZC_CONF_OFF) == WKWZC_UNKNOWN);
    CHECK(verdict(WKWZC_SVC_RUNNING, 2, WKWZC_CONF_OFF) == WKWZC_UNKNOWN);
    CHECK(verdict(WKWZC_SVC_RUNNING, 1, WKWZC_CONF_OFF) == WKWZC_FREE);
    CHECK(verdict(WKWZC_SVC_RUNNING, 1, WKWZC_CONF_ON) == WKWZC_MANAGED);
    CHECK(verdict(WKWZC_SVC_RUNNING, 1, WKWZC_CONF_NOT_LISTED) == WKWZC_UNKNOWN);
    CHECK(verdict(WKWZC_SVC_RUNNING, 1, WKWZC_CONF_FAILED) == WKWZC_UNKNOWN);
    CHECK(verdict(99, 1, WKWZC_CONF_OFF) == WKWZC_UNKNOWN);
    /* The binding of this adapter is asked, by its number; nothing else. */
    memset(&o, 0, sizeof(o));
    o.service = WKWZC_SVC_RUNNING; o.nameKnown = 1; o.setting = WKWZC_CONF_OFF;
    CHECK(WkWzcState(&ops, &o, &a) == WKWZC_FREE);
    CHECK(o.nameCalls == 1 && o.askedNumber == 9 && o.confCalls == 1);
    /* No binding name: the setting is never asked. */
    memset(&o, 0, sizeof(o));
    o.service = WKWZC_SVC_RUNNING; o.setting = WKWZC_CONF_OFF;
    CHECK(WkWzcState(&ops, &o, &a) == WKWZC_UNKNOWN);
    CHECK(o.nameCalls == 1 && o.confCalls == 0);
    /* Nothing asked while the service is absent or stopped. */
    memset(&o, 0, sizeof(o));
    o.service = WKWZC_SVC_STOPPED;
    CHECK(WkWzcState(&ops, &o, &a) == WKWZC_FREE);
    CHECK(o.nameCalls == 0);
    /* Kept: a withdrawn adapter whatever its verdict; a live one only FREE. */
    CHECK(WkWzcKeep(WKWZC_FREE, 0) == 1);
    CHECK(WkWzcKeep(WKWZC_MANAGED, 0) == 0);
    CHECK(WkWzcKeep(WKWZC_UNKNOWN, 0) == 0);
    CHECK(WkWzcKeep(WKWZC_UNKNOWN, 1) == 1);
    CHECK(WkWzcKeep(WKWZC_MANAGED, 1) == 1);
}

/* ------------------------------------------------------------------ the choice */

/* A model whose verdict depends on the adapter: tag 0x20 managed, 0x30 its
 * address unknown, any other free. */
static int byTagService(void *ctx) { (void)ctx; return WKWZC_SVC_RUNNING; }
static int byTagName(void *ctx, const WKN_WPA_ADAPTER *a, char guid[WKWZC_GUID_TEXT])
{
    int *calls = ctx;
    ++*calls;
    if (a->Permanent[0] == 0x30) return 0;
    memcpy(guid, a->Permanent[0] == 0x20 ? TEXT_B : TEXT_A, WKWZC_GUID_TEXT);
    return 1;
}
static int byTagAutoConf(void *ctx, const char *guid)
{
    (void)ctx;
    return WkWzcGuidSame(guid, TEXT_B) ? WKWZC_CONF_ON : WKWZC_CONF_OFF;
}
static const WKWZC_OPS byTag = { byTagService, byTagName, byTagAutoConf };

static void testChoose(void)
{
    WKN_WPA_ADAPTER list[5];
    unsigned char saved[6];
    int refused = 7, calls = 0;
    list[0] = adapter(4, WKN_WPA_YES, 0x10);
    list[1] = adapter(1, WKN_WPA_NO, 0x11);
    list[2] = adapter(2, WKN_WPA_YES, 0x20);     /* managed */
    list[3] = adapter(3, WKN_WPA_YES, 0x30);     /* unknown */
    list[4] = adapter(5, WKN_WPA_UNKNOWN, 0x12);

    /* No gate (Windows 95, 98 and ME): the lowest wireless number. */
    CHECK(WkWzcChoose(list, 5, NULL, NULL, NULL, &refused) == 2);
    CHECK(refused == 0);
    /* The gate: 2 managed, 3 unknown, 4 free and taken. */
    CHECK(WkWzcChoose(list, 5, NULL, &byTag, &calls, &refused) == 0);
    CHECK(refused == 1);
    /* Nothing free: none, refused. */
    CHECK(WkWzcChoose(list + 1, 3, NULL, &byTag, &calls, &refused) == -1);
    CHECK(refused == 1);
    /* Nothing wireless: none, not refused. */
    CHECK(WkWzcChoose(list + 1, 1, NULL, &byTag, &calls, &refused) == -1);
    CHECK(refused == 0);
    /* A saved adapter, free: taken, wireless or not. */
    memcpy(saved, list[1].Permanent, 6);
    CHECK(WkWzcChoose(list, 5, saved, &byTag, &calls, &refused) == 1);
    CHECK(refused == 0);
    /* A saved adapter that is managed: none, rather than another. */
    memcpy(saved, list[2].Permanent, 6);
    CHECK(WkWzcChoose(list, 5, saved, &byTag, &calls, &refused) == -1);
    CHECK(refused == 1);
    CHECK(WkWzcChoose(list, 5, saved, NULL, NULL, &refused) == 2);
    CHECK(refused == 0);
    /* A saved adapter with no binding name: none. */
    memcpy(saved, list[3].Permanent, 6);
    CHECK(WkWzcChoose(list, 5, saved, &byTag, &calls, &refused) == -1);
    CHECK(refused == 1);
    /* A saved adapter not in the list: the lowest free wireless one. */
    memset(saved, 0x55, 6);
    CHECK(WkWzcChoose(list, 5, saved, &byTag, &calls, &refused) == 0);
    CHECK(refused == 1);
    /* An empty list. */
    CHECK(WkWzcChoose(list, 0, NULL, &byTag, &calls, &refused) == -1);
    CHECK(refused == 0);
}

/* ------------------------------------------------------- a return, a release */

typedef struct {
    unsigned long holding, generation, resume;
    int gate;
    int holdingCalls, gateCalls, resumeCalls;
    unsigned long resumedWith;
    char order[8];
} Ret;
static void retStep(Ret *r, char c)
{
    size_t n = strlen(r->order);
    if (n + 1 < sizeof r->order) { r->order[n] = c; r->order[n + 1] = 0; }
}
static unsigned long retHolding(void *ctx, unsigned long *generation)
{
    Ret *r = ctx;
    ++r->holdingCalls;
    retStep(r, 'H');
    if (r->holding == WKN_WPA_OK) *generation = r->generation;
    return r->holding;
}
static int retGate(void *ctx) { Ret *r = ctx; ++r->gateCalls; retStep(r, 'G'); return r->gate; }
static unsigned long retResume(void *ctx, unsigned long generation)
{
    Ret *r = ctx;
    ++r->resumeCalls;
    retStep(r, 'R');
    r->resumedWith = generation;
    return r->resume;
}
static const WKWZC_RETURN_OPS retOps = { retHolding, retGate, retResume };
static int returnCase(unsigned long holding, unsigned long generation, int gate, unsigned long resume, Ret *r)
{
    memset(r, 0, sizeof(*r));
    r->holding = holding; r->generation = generation; r->gate = gate; r->resume = resume;
    return WkWzcReturn(&retOps, r);
}

static void testReturn(void)
{
    Ret r;
    WKWZC_TICKETS t;
    unsigned long a, b;
    /* all passed: resumed by the generation the binding was read with */
    CHECK(returnCase(WKN_WPA_OK, 7, 1, WKN_WPA_OK, &r) == WKWZC_RETURN_RESUMED);
    CHECK(r.gateCalls == 1 && r.resumeCalls == 1 && r.resumedWith == 7);
    /* the binding read first, then asked about, then resumed */
    CHECK(r.holdingCalls == 1 && !strcmp(r.order, "HGR"));
    /* withdrawn again before it was read: dormant, nothing else asked */
    CHECK(returnCase(WKN_WPA_WITHDRAWN, 0, 1, WKN_WPA_OK, &r) == WKWZC_RETURN_DORMANT);
    CHECK(r.gateCalls == 0 && r.resumeCalls == 0);
    /* the binding unreadable: released, never resumed */
    CHECK(returnCase(WKN_WPA_RESOURCES, 0, 1, WKN_WPA_OK, &r) == WKWZC_RETURN_RELEASE);
    CHECK(r.gateCalls == 0 && r.resumeCalls == 0);
    CHECK(returnCase(WKN_WPA_NO_SESSION, 0, 1, WKN_WPA_OK, &r) == WKWZC_RETURN_RELEASE);
    CHECK(returnCase(WKN_WPA_OK, 0, 1, WKN_WPA_OK, &r) == WKWZC_RETURN_RELEASE && r.resumeCalls == 0);
    /* the gate refusing the returned binding: released, never resumed */
    CHECK(returnCase(WKN_WPA_OK, 7, 0, WKN_WPA_OK, &r) == WKWZC_RETURN_RELEASE);
    CHECK(r.gateCalls == 1 && r.resumeCalls == 0 && !strcmp(r.order, "HG"));
    /* withdrawn again between the gate and the resume: dormant */
    CHECK(returnCase(WKN_WPA_OK, 7, 1, WKN_WPA_WITHDRAWN, &r) == WKWZC_RETURN_DORMANT);
    /* the resume refused otherwise: released */
    CHECK(returnCase(WKN_WPA_OK, 7, 1, WKN_WPA_RESOURCES, &r) == WKWZC_RETURN_RELEASE);

    /* A release queued for a session that a selection then replaced does
     * nothing to the replacement: the old session ends (its teardown
     * refused by the gate queues a release), the new one is chosen, and the
     * queued ticket is no longer due. */
    memset(&t, 0, sizeof(t));
    a = WkWzcTicket(&t);
    CHECK(a != 0 && WkWzcTicketDue(&t, a));
    WkWzcSessionEnded(&t);                       /* WKWPA_SELECT tears the old one down */
    b = WkWzcTicket(&t);                         /* the replacement */
    CHECK(b != a && !WkWzcTicketDue(&t, a) && WkWzcTicketDue(&t, b));
    CHECK(!WkWzcTicketDue(&t, 0));
    t.Current = 0xFFFFFFFFUL;
    WkWzcSessionEnded(&t);
    CHECK(WkWzcTicket(&t) != 0 && !WkWzcTicketDue(&t, 0xFFFFFFFFUL));
}

/* The XP family by GetVersion's answer: NT 5.1 and 5.2 only. */
static void testHolds(void)
{
    CHECK(WkWzcHolds(0x0A280105UL));            /* XP */
    CHECK(WkWzcHolds(0x0ECE0205UL));            /* Server 2003, XP x64 */
    CHECK(!WkWzcHolds(0x08930005UL));           /* 2000 */
    CHECK(!WkWzcHolds(0x05650004UL));           /* NT 4.0 */
    CHECK(!WkWzcHolds(0x17700006UL));           /* Vista */
    CHECK(!WkWzcHolds(0x00000305UL));           /* a 5.3 that no Windows is */
    CHECK(!WkWzcHolds(0xC0000A04UL));           /* 98 */
    CHECK(!WkWzcHolds(0x80000105UL));           /* a 9x answer with 5.1's numbers */
}

int main(void)
{
    testHolds();
    testReturn();
    testService();
    testWlan();
    testGuid();
    testState();
    testChoose();
    printf("wpawzc: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
