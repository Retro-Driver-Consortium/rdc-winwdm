/* Host test of the translators' shared part (src/ndis/wkntr.c) and of the
 * NT 3.1 translator's image copy (src/ndis/wknimage.c), design record 0030,
 * sections 3.7 to 3.9: the translator over a fake host that keeps the
 * interface's promises (wkndisif.h) and a fake system that records what the
 * translator gives the system's NDIS. Each scenario names what it checks.
 * Every call into the host and every routine of the system but the lock is
 * checked to come with the instance's lock released, and the lock never to
 * be taken twice. The lock is a real mutex, held per thread, for the one
 * scenario that runs two threads (stop-race).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>

static void nap(long us) { struct timespec d; d.tv_sec = us / 1000000; d.tv_nsec = (us % 1000000) * 1000; nanosleep(&d, 0); }
#include "../ndis/wkntr.h"
#include "../ndis/wknimage.h"

#define TEST_OID 0x0D010102UL /* OID_802_11_SSID, XP DDK ntddndis.h */
#define SECOND_OID 0x0D010101UL /* OID_802_11_BSSID */
#define OFFLOAD_OID 0xFC010201UL
#define POWER_OID 0xFD010101UL
#define GUIDS_OID 0x00010117UL
static int failures, checks;
static const char *scenario;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s (%s:%d) %s\n", scenario, __FILE__, __LINE__, #cond); \
    ++failures; } } while (0)

/* ------------------------------------------------------------ the fake system */

#define MAXLOG 128
typedef struct {
    int lockHeld, lockTwice, outboundLocked;
    int kicks;
    int findTries, findAfter;            /* FindHost answers from try findAfter on */
    int released;
    unsigned slept;
    int indicated, completes, statuses, resetDones, resources;
    unsigned char lastFrame[1600];
    unsigned lastLength;
    unsigned long status[MAXLOG];
    unsigned long resetStatus;
    unsigned char transferred[1600];
    unsigned transferLength;
    int reenter;                         /* Indicate runs WkTrDrain again */
    int realSleep;                       /* a sleep takes real time (stop-race) */
    int noTimer;                         /* a sleep runs no timer (start-no-timer) */
    int guardDiscoveryStartup, discoveryArmed;
    struct timespec discoveryStart;
    unsigned discoverySets, discoveryAge;
    int stuck;                           /* a wait that the timer alone would have ended */
    char log[4096];                      /* in order: Fnn a frame (its first byte), C an end of frames, Snnnnnnnn a status */
    WKT *t;
} SYS;

static SYS sys;
static WKN_HOST_INTERFACE hostTable;

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static _Thread_local int held;          /* this thread holds the instance's lock */
static void out(void) { if (held) sys.outboundLocked++; }
static void fLock(void *c) { (void)c; if (held) sys.lockTwice++; pthread_mutex_lock(&mutex); held = 1; }
static void fUnlock(void *c) { (void)c; held = 0; pthread_mutex_unlock(&mutex); }
static void fKick(void *c) { (void)c; out(); sys.kicks++; }
static const WKN_HOST_INTERFACE *fFind(void *c) { (void)c; out(); return ++sys.findTries > sys.findAfter ? &hostTable : 0; }
static void fRelease(void *c) { (void)c; out(); sys.released++; }
static void fArmDiscovery(void *c)
{
    (void)c;
    out();
    sys.discoveryArmed = 1;
    sys.discoveryAge = 0;
    ++sys.discoverySets;
}
static void markStopWaiting(void);
static void finishStartupList(void);
/* A sleep lets the timer run: what an issuer left to WkTrDrain is given.
 * In stop-race a sleep is the halt's wait for the issuer, marked as such. */
static void fSleep(void *c, unsigned ms)
{
    (void)c;
    out();
    if (sys.guardDiscoveryStartup) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        /* The altered-code runner itself times out after 30 seconds. */
        if (now.tv_sec - sys.discoveryStart.tv_sec >= 5) {
            printf("FAIL %s: startup still waiting for the unanswered OID list\n", scenario);
            printf("wkntr_test: %d checks, %d failures\n", checks, failures + 1);
            exit(1);
        }
    }
    if (ms > 3600000u - sys.slept) { /* an hour of polls: a wait that never ends */
        printf("FAIL %s: simulated sleep passed an hour\n", scenario);
        exit(1);
    }
    sys.slept += ms;
    if (sys.realSleep) { markStopWaiting(); nap(1000); }
    if (sys.noTimer && sys.slept < 60000) return;
    if (sys.noTimer) sys.stuck = 1;      /* a minute with no timer: let it run, and fail */
    finishStartupList();
    if (sys.discoveryArmed && (sys.discoveryAge += ms) >= WKT_OID_DISCOVERY_MS) {
        sys.discoveryArmed = 0;
        WkTrOidDiscoveryTimeout(sys.t);
    }
    if (sys.t) WkTrDrain(sys.t);
}
static void logf_(const char *text)
{
    size_t n = strlen(sys.log);
    if (n + strlen(text) + 1 < sizeof(sys.log)) strcpy(sys.log + n, text);
}

static void fIndicate(void *c, const unsigned char *frame, unsigned length)
{
    char e[8];
    (void)c;
    out();
    sys.indicated++;
    snprintf(e, sizeof(e), "F%02x ", frame[0]);
    logf_(e);
    memcpy(sys.lastFrame, frame, length);
    sys.lastLength = length;
    sys.transferLength = WkTrTransfer(sys.t, 2, sys.transferred, 3);
    if (sys.reenter) WkTrDrain(sys.t);
}
static void fComplete(void *c) { (void)c; out(); sys.completes++; logf_("C "); }
static void fStatus(void *c, unsigned long s)
{
    char e[16];
    (void)c;
    out();
    if (sys.statuses < MAXLOG) sys.status[sys.statuses] = s;
    sys.statuses++;
    snprintf(e, sizeof(e), "S%08lx ", s);
    logf_(e);
}
static void fResetDone(void *c, unsigned long s) { (void)c; out(); sys.resetDones++; sys.resetStatus = s; }
static void fResources(void *c) { (void)c; out(); sys.resources++; }

static const WKT_SYS sysTable = { 0, fLock, fUnlock, fKick, fFind, fRelease, fSleep, fIndicate, fComplete, fStatus,
    fResetDone, fResources };

/* ------------------------------------------------------------ the fake host */

typedef struct { int set, pending; unsigned long oid; void *buffer; unsigned long length; void *cookie; unsigned char data[256]; } HREQ;
typedef struct {
    int claimTries, claimAfter;          /* Claim succeeds from try claimAfter on */
    int claimInstance, claimHasNumber, claimExact;
    unsigned claimNumber;
    const WKN_CLIENT *client;
    void *handle;
    int withdrawInClaim;                 /* the next claim's Withdrawn delivered inside it */
    void *returnInClaim;                 /* and then a Returned with this handle */
    int releases, releasedId;
    int stale;                           /* calls refused on a handle no longer the adapter's */
    void (*onRequest)(unsigned long oid); /* run once, at the next request's entry */
    void (*onReset)(void);               /* run once, at the next reset's entry */
    HREQ req[MAXLOG];
    int reqs;
    int pendQueries;                     /* queries left pending for the test to answer */
    unsigned long answerStatus;          /* of queries answered at once */
    int sends, sendsPending;
    void *sendHandle;
    unsigned char sendFrame[1600];
    unsigned sendLength;
    unsigned long sendResult;
    int sendDoneInside;
    unsigned long resetResult;
    int resetDoneInside;
    int resets;
    unsigned char permanent[6], current[6];
    unsigned long linkSpeed, frameSize, media;
    unsigned long listBytes;
    int deferList, listPending;
    int failCurrent;
    int failPermanentOnTry, failCurrentOnTry; /* the claim try whose address query fails */
    int doneInside;                      /* a set's RequestDone delivered before Request returns */
    int let;                             /* the instance released: no call may follow */
    int afterRelease;                    /* calls that did */
} HOST;

static HOST host;

static void put(unsigned char *b, unsigned long v) { b[0] = (unsigned char)v; b[1] = (unsigned char)(v >> 8); b[2] = (unsigned char)(v >> 16); b[3] = (unsigned char)(v >> 24); }

static unsigned long answerQuery(unsigned long oid, void *buffer, unsigned long length, unsigned long *done)
{
    *done = 0;
    switch (oid) {
    case WKT_OID_GEN_SUPPORTED_LIST:
        if (length < 28) return WKT_INVALID_LENGTH;
        put(buffer, TEST_OID);
        put((unsigned char *)buffer + 4, OFFLOAD_OID);
        put((unsigned char *)buffer + 8, POWER_OID);
        put((unsigned char *)buffer + 12, WKT_OID_GEN_DRIVER_VERSION);
        put((unsigned char *)buffer + 16, GUIDS_OID);
        put((unsigned char *)buffer + 20, SECOND_OID);
        put((unsigned char *)buffer + 24, TEST_OID);
        *done = host.listBytes ? host.listBytes : 28;
        break;
    case TEST_OID:
        if (length < 4) return WKT_INVALID_LENGTH;
        put(buffer, 42);
        *done = 4;
        break;
    case WKT_OID_802_3_PERMANENT_ADDRESS: if (host.failPermanentOnTry == host.claimTries) return WKN_FAILURE; if (length < 6) return WKT_INVALID_LENGTH; memcpy(buffer, host.permanent, 6); *done = 6; break;
    case WKT_OID_802_3_CURRENT_ADDRESS: if (host.failCurrent || host.failCurrentOnTry == host.claimTries) return WKN_FAILURE; if (length < 6) return WKT_INVALID_LENGTH; memcpy(buffer, host.current, 6); *done = 6; break;
    case WKT_OID_GEN_LINK_SPEED: put(buffer, host.linkSpeed); *done = 4; break;
    case WKT_OID_GEN_MAXIMUM_FRAME_SIZE: put(buffer, host.frameSize); *done = 4; break;
    case WKT_OID_GEN_MEDIA_CONNECT_STATUS: put(buffer, host.media); *done = 4; break;
    default: return WKN_NOT_SUPPORTED;
    }
    return WKN_SUCCESS;
}

static unsigned long hClaim(int instance, int hasNumber, unsigned number, int exact, const WKN_CLIENT *client, void **adapter)
{
    out();
    host.let = 0;
    host.claimInstance = instance;
    host.claimHasNumber = hasNumber;
    host.claimNumber = number;
    host.claimExact = exact;
    host.client = client;
    if (++host.claimTries < host.claimAfter) { *adapter = 0; return WKN_ADAPTER_NOT_FOUND; }
    *adapter = host.handle;
    if (host.withdrawInClaim) {
        host.withdrawInClaim = 0;
        client->Withdrawn(client->Context);
        if (host.returnInClaim) {
            host.handle = host.returnInClaim;
            client->Returned(client->Context, host.handle);
        }
    }
    return WKN_SUCCESS;
}

static void lockEv(void);
static void unlockEv(void);
static void hRelease(int instance)
{
    out();
    lockEv();
    host.releases++;
    unlockEv();
    host.releasedId = instance;
    host.let = 1;
}

static unsigned long hRequest(void *adapter, int set, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *done, unsigned long *needed, void *cookie)
{
    HREQ *r;
    int i;
    out();
    *done = *needed = 0;
    if (host.let) host.afterRelease++;
    if (host.onRequest) {
        void (*hook)(unsigned long) = host.onRequest;
        host.onRequest = 0;
        hook(oid);
    }
    if (adapter != host.handle) { host.stale++; return WKN_ADAPTER_REMOVED; }
    /* the host still holds every pending request's buffer: never given again */
    for (i = 0; i < host.reqs; ++i) CHECK(!(host.req[i].pending && host.req[i].cookie == cookie));
    if (host.reqs >= MAXLOG) return WKN_RESOURCES;
    r = &host.req[host.reqs++];
    r->set = set; r->oid = oid; r->buffer = buffer; r->length = length; r->cookie = cookie; r->pending = 0;
    if (set && length <= sizeof(r->data)) memcpy(r->data, buffer, length);
    if (set && host.doneInside) {
        host.client->RequestDone(host.client->Context, cookie, WKN_SUCCESS, length, 0);
        return WKN_PENDING;
    }
    if (oid == WKT_OID_GEN_SUPPORTED_LIST && host.deferList) {
        r->pending = 1;
        host.listPending = host.reqs;
        return WKN_PENDING;
    }
    if (set || host.pendQueries) { r->pending = 1; return WKN_PENDING; }
    return host.answerStatus ? host.answerStatus : answerQuery(oid, buffer, length, done);
}

/* The test answers the pending request i as the host would deliver it. */
static void finishRequest(int i, unsigned long status)
{
    HREQ *r = &host.req[i];
    unsigned long done = 0;
    if (!r->pending) return;             /* answered once only */
    r->pending = 0;
    if (!r->set && status == WKN_SUCCESS) status = answerQuery(r->oid, r->buffer, r->length, &done);
    host.client->RequestDone(host.client->Context, r->cookie, status, done, 0);
}

static void finishStartupList(void)
{
    if (host.listPending && host.deferList == 1) {
        int index = host.listPending - 1;
        host.listPending = 0;
        finishRequest(index, WKN_SUCCESS);
    }
}

static unsigned long hSend(void *adapter, const WKN_PIECE *pieces, unsigned count, void *cookie)
{
    out();
    host.sends++;
    host.sendHandle = adapter;
    host.sendLength = WkNdisCopyFrame(host.sendFrame, sizeof(host.sendFrame), pieces, count);
    if (host.sendResult != WKN_PENDING) return host.sendResult;
    host.sendsPending++;
    if (host.sendDoneInside) { host.sendsPending--; host.client->SendDone(host.client->Context, cookie, WKN_SUCCESS); }
    return WKN_PENDING;
}

static unsigned long hReset(void *adapter)
{
    out();
    if (host.onReset) {
        void (*hook)(void) = host.onReset;
        host.onReset = 0;
        hook();
    }
    if (adapter != host.handle) { host.stale++; return WKN_ADAPTER_REMOVED; }
    host.resets++;
    if (host.resetResult == WKN_PENDING && host.resetDoneInside) host.client->ResetDone(host.client->Context, WKN_SUCCESS);
    return host.resetResult;
}

static void *sentBinding, *cancelledBinding;
static unsigned long hSendBound(void *adapter, const WKN_PIECE *pieces, unsigned count, void *cookie, void *binding)
{
    sentBinding = binding;
    return hSend(adapter, pieces, count, cookie);
}
static void hCancelBinding(void *adapter, void *binding)
{
    out();
    CHECK(adapter == host.handle);
    cancelledBinding = binding;
}
static WKN_HOST_INTERFACE hostTable = {
    sizeof(WKN_HOST_INTERFACE), hClaim, hRelease, hRequest, hSend, hReset, 0, hSendBound, hCancelBinding, 0, 0
};

/* ------------------------------------------------------------ helpers */

static WKT *tr;

static void fresh(const char *name, unsigned major, unsigned minor)
{
    static const unsigned char perm[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
    static const unsigned char cur[6] = { 0x02, 0x54, 0x00, 0x12, 0x34, 0x56 };
    scenario = name;
    memset(&sys, 0, sizeof(sys));
    memset(&host, 0, sizeof(host));
    if (!tr) tr = malloc(sizeof(*tr));
    memset(tr, 0xA5, sizeof(*tr));
    sys.t = tr;
    host.handle = (void *)0x1101;
    host.claimAfter = 1;
    host.sendResult = WKN_PENDING;
    host.resetResult = WKN_PENDING;
    memcpy(host.permanent, perm, 6);
    memcpy(host.current, cur, 6);
    host.linkSpeed = 1000000;
    host.frameSize = 1500;
    host.media = 0;
    WkTrInit(tr, &sysTable, 7, major, minor);
}

static void started(const char *name, unsigned major, unsigned minor)
{
    fresh(name, major, minor);
    CHECK(WkTrStart(tr, 0, 0, 5) == WKN_SUCCESS);
    WkTrOpen(tr);
    host.reqs = 0;
}

static unsigned long q32(unsigned long oid)
{
    unsigned char b[4];
    unsigned long w, n;
    CHECK(WkTrQuery(tr, oid, b, 4, &w, &n) == WKN_SUCCESS);
    return (unsigned long)b[0] | ((unsigned long)b[1] << 8) | ((unsigned long)b[2] << 16) | ((unsigned long)b[3] << 24);
}

static unsigned long set32(unsigned long oid, unsigned long v)
{
    unsigned char b[4];
    unsigned long r, n;
    put(b, v);
    return WkTrSet(tr, oid, b, 4, &r, &n);
}

static unsigned long sendBytes(unsigned length)
{
    static unsigned char frame[2000];
    WKN_PIECE p[2];
    unsigned i;
    for (i = 0; i < length && i < sizeof(frame); ++i) frame[i] = (unsigned char)i;
    p[0].Data = frame; p[0].Length = length < 6 ? length : 6;
    p[1].Data = frame + p[0].Length; p[1].Length = length - p[0].Length;
    return WkTrSend(tr, p, 2, NULL);
}

static void frame(unsigned length, unsigned char tag)
{
    unsigned char f[1600];
    unsigned i;
    f[0] = tag;
    for (i = 1; i < sizeof(f); ++i) f[i] = (unsigned char)(tag + i);
    host.client->Receive(host.client->Context, f, length);
}

static void common(void)
{
    CHECK(sys.lockTwice == 0);
    CHECK(sys.outboundLocked == 0);
    CHECK(held == 0);
    CHECK(host.afterRelease == 0);
}

/* ------------------------------------------------------------ scenarios */

static void boundSends(void)
{
    unsigned char frame[60] = { 0 };
    WKN_PIECE p = { frame, sizeof(frame) };
    int binding;
    unsigned long status;
    fresh("bound sends", 3, 0);
    hostTable.Size = WKN_HOST_BASE_SIZE;
    status = WkTrStart(tr, 0, 0, 5);
    CHECK(status == WKN_SUCCESS);
    if (status != WKN_SUCCESS) {
        hostTable.Size = sizeof(WKN_HOST_INTERFACE);
        return;
    }
    WkTrOpen(tr);
    host.sendResult = WKN_SUCCESS;
    CHECK(WkTrSend(tr, &p, 1, &binding) == WKN_SUCCESS && !sentBinding);
    WkTrCancelBinding(tr, &binding);
    CHECK(!cancelledBinding);
    hostTable.Size = offsetof(WKN_HOST_INTERFACE, ReleaseWithSendStatus);
    CHECK(WkTrSend(tr, &p, 1, &binding) == WKN_SUCCESS && sentBinding == &binding);
    WkTrCancelBinding(tr, &binding);
    CHECK(cancelledBinding == &binding);
    WkTrStop(tr);
    cancelledBinding = NULL;
    WkTrCancelBinding(tr, &binding);
    CHECK(!cancelledBinding);
    hostTable.Size = sizeof(WKN_HOST_INTERFACE);
    common();
}

static void startWait(void)
{
    unsigned char b[6];
    unsigned long w, n;
    fresh("start-wait", 4, 0);
    sys.findAfter = 3;                   /* no host for three tries */
    host.claimAfter = 3;                 /* then nothing to claim twice */
    /* the start's queries answered at once here; later in start-pending */
    CHECK(WkTrStart(tr, 1, 2, 30) == WKN_SUCCESS);
    CHECK(sys.findTries == 4 && host.claimTries == 3);
    /* five waits for the claim; the fifth query, past the issuer's share, given by the start itself */
    CHECK(sys.slept == 5 * 250);
    CHECK(host.claimInstance == 7 && host.claimHasNumber == 1 && host.claimNumber == 2 && host.claimExact == 0);
    CHECK(host.reqs == 5);
    CHECK(WkTrQuery(tr, WKT_OID_802_3_PERMANENT_ADDRESS, b, 6, &w, &n) == WKN_SUCCESS && w == 6 && !memcmp(b, host.permanent, 6));
    CHECK(WkTrQuery(tr, WKT_OID_802_3_CURRENT_ADDRESS, b, 6, &w, &n) == WKN_SUCCESS && !memcmp(b, host.current, 6));
    CHECK(q32(WKT_OID_GEN_LINK_SPEED) == 1000000);
    CHECK(q32(WKT_OID_GEN_MEDIA_CONNECT_STATUS) == 0);
    common();
}

/* A fake sleep that answers the start's pending queries on its first call. */
static void sleepAnswers(void *c, unsigned ms)
{
    int i;
    (void)c;
    out();
    sys.slept += ms;
    WkTrDrain(sys.t);
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
}

static void startPending(void)
{
    static WKT_SYS s2;
    unsigned char b[6];
    unsigned long w, n;
    fresh("start-pending", 3, 0);
    s2 = sysTable;
    s2.Sleep = sleepAnswers;
    WkTrInit(tr, &s2, 7, 3, 0);
    host.pendQueries = 1;
    host.media = 1;                      /* disconnected */
    host.current[0] = 0x06;
    CHECK(WkTrStart(tr, 0, 0, 30) == WKN_SUCCESS);
    CHECK(sys.slept > 0);
    CHECK(WkTrQuery(tr, WKT_OID_802_3_CURRENT_ADDRESS, b, 6, &w, &n) == WKN_SUCCESS && b[0] == 0x06);
    CHECK(q32(WKT_OID_GEN_MEDIA_CONNECT_STATUS) == 1);
    /* the current address not answered: the permanent one stands for it */
    fresh("start-pending", 3, 0);
    s2 = sysTable;
    s2.Sleep = sleepAnswers;
    WkTrInit(tr, &s2, 7, 3, 0);
    host.pendQueries = 1;
    host.failCurrent = 1;
    CHECK(WkTrStart(tr, 0, 0, 30) == WKN_SUCCESS);
    CHECK(WkTrQuery(tr, WKT_OID_802_3_CURRENT_ADDRESS, b, 6, &w, &n) == WKN_SUCCESS && !memcmp(b, host.permanent, 6));
    common();
}

static void startTimeout(void)
{
    fresh("start-timeout", 3, 0);
    sys.findAfter = 1000;                /* never a host */
    CHECK(WkTrStart(tr, 0, 0, 2) == WKN_ADAPTER_NOT_FOUND);
    CHECK(sys.slept == 2000 && sys.released == 0 && host.releases == 0);
    fresh("start-timeout", 3, 0);
    host.claimAfter = 1000;              /* a host, never an adapter */
    CHECK(WkTrStart(tr, 0, 0, 1) == WKN_ADAPTER_NOT_FOUND);
    CHECK(host.releases == 1 && host.releasedId == 7 && sys.released == 1);
    CHECK(sendBytes(60) == WKN_FAILURE && host.sends == 0);
    common();
}

static void queries(void)
{
    unsigned char b[512];
    unsigned long w, n, i, count;
    int seen;
    started("queries", 4, 0);
    CHECK(WkTrQuery(tr, WKT_OID_GEN_SUPPORTED_LIST, b, sizeof(b), &w, &n) == WKN_SUCCESS);
    count = w / 4;
    CHECK(count >= 30 && w % 4 == 0);
    for (i = 0; i < count; ++i) {
        unsigned long oid = (unsigned long)b[4 * i] | ((unsigned long)b[4 * i + 1] << 8) | ((unsigned long)b[4 * i + 2] << 16) |
            ((unsigned long)b[4 * i + 3] << 24);
        unsigned char x[512];
        unsigned long xw, xn;
        CHECK(WkTrQuery(tr, oid, x, sizeof(x), &xw, &xn) == WKN_SUCCESS);
        if (xw) {
            CHECK(WkTrQuery(tr, oid, x, xw - 1, &xw, &xn) == WKT_INVALID_LENGTH && xn > 0);
        }
    }
    seen = WkTrQuery(tr, 0x00010201UL, b, sizeof(b), &w, &n) == WKN_NOT_SUPPORTED;
    CHECK(seen);
    CHECK(WkTrQuery(tr, WKT_OID_GEN_DRIVER_VERSION, b, 2, &w, &n) == WKN_SUCCESS && w == 2 && b[0] == 0 && b[1] == 3);
    CHECK(q32(WKT_OID_GEN_MAXIMUM_TOTAL_SIZE) == 1514);
    CHECK(q32(WKT_OID_802_3_MAXIMUM_LIST_SIZE) == 32);
    CHECK(q32(WKT_OID_GEN_MEDIA_IN_USE) == 0);
    CHECK(q32(WKT_OID_GEN_MAC_OPTIONS) == WKT_MAC_OPTIONS);
    CHECK(host.reqs == 0);               /* no query reaches the host */
    common();
}

static void sets(void)
{
    unsigned char m[33 * 6], b[256];
    unsigned long r, n, w;
    started("sets", 4, 0);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);
    CHECK(host.reqs == 1 && host.req[0].set && host.req[0].oid == WKT_OID_GEN_CURRENT_PACKET_FILTER && host.req[0].data[0] == 0x0B);
    CHECK(q32(WKT_OID_GEN_CURRENT_PACKET_FILTER) == 0x0B);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x100) == WKN_NOT_SUPPORTED && host.reqs == 1);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 1501) == WKT_INVALID_DATA && host.reqs == 1);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 256) == WKN_SUCCESS && host.reqs == 2);
    CHECK(q32(WKT_OID_GEN_CURRENT_LOOKAHEAD) == 256);
    memset(m, 1, sizeof(m));
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 33 * 6, &r, &n) == WKN_MULTICAST_FULL && host.reqs == 2);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 7, &r, &n) == WKT_INVALID_LENGTH && n == 12);
    m[6] = 9;
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 12, &r, &n) == WKN_SUCCESS && r == 12 && host.reqs == 3);
    CHECK(host.req[2].length == 12 && host.req[2].data[6] == 9);
    CHECK(WkTrQuery(tr, WKT_OID_802_3_MULTICAST_LIST, b, sizeof(b), &w, &n) == WKN_SUCCESS && w == 12 && b[6] == 9);
    CHECK(WkTrSet(tr, WKT_OID_GEN_CURRENT_PACKET_FILTER, m, 3, &r, &n) == WKT_INVALID_LENGTH && n == 4);
    CHECK(WkTrSet(tr, WKT_OID_GEN_LINK_SPEED, m, 4, &r, &n) == WKN_NOT_SUPPORTED && host.reqs == 3);
    common();
}

static void slots(void)
{
    int i;
    started("slots", 4, 0);
    for (i = 0; i < (int)WKT_SLOTS; ++i) CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 1) == WKN_SUCCESS);
    CHECK(host.reqs == (int)WKT_SLOTS);
    /* every request held by the host: the set answered and kept, not passed yet */
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 3) == WKN_SUCCESS && host.reqs == (int)WKT_SLOTS);
    CHECK(q32(WKT_OID_GEN_CURRENT_PACKET_FILTER) == 3);
    /* a request free again: the kept set given at once, with its value */
    finishRequest(0, WKN_SUCCESS);
    CHECK(host.reqs == (int)WKT_SLOTS + 1 && host.req[WKT_SLOTS].data[0] == 3);
    /* a second completion naming a request already free is ignored: one free, not two */
    finishRequest(1, WKN_SUCCESS);
    host.client->RequestDone(host.client->Context, host.req[1].cookie, WKN_SUCCESS, 0, 0);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 9) == WKN_SUCCESS && host.reqs == (int)WKT_SLOTS + 2);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 9) == WKN_SUCCESS && host.reqs == (int)WKT_SLOTS + 2);
    common();
}

static void sendLimit(void)
{
    unsigned i;
    started("send-limit", 4, 0);
    for (i = 0; i < WKT_SEND_LIMIT; ++i) CHECK(sendBytes(60) == WKN_SUCCESS);
    CHECK(host.sends == (int)WKT_SEND_LIMIT && host.sendLength == 60 && host.sendFrame[59] == 59);
    CHECK(sendBytes(60) == WKN_RESOURCES && host.sends == (int)WKT_SEND_LIMIT);
    CHECK(sendBytes(60) == WKN_RESOURCES);
    WkTrDrain(tr);
    CHECK(sys.resources == 0);
    host.client->SendDone(host.client->Context, tr, WKN_SUCCESS);
    WkTrDrain(tr);
    CHECK(sys.resources == 1);
    WkTrDrain(tr);
    CHECK(sys.resources == 1);           /* once */
    CHECK(sendBytes(60) == WKN_SUCCESS);
    CHECK(sendBytes(60) == WKN_RESOURCES);
    for (i = 0; i < WKT_SEND_LIMIT; ++i) host.client->SendDone(host.client->Context, tr, i ? WKN_SUCCESS : WKN_FAILURE);
    WkTrDrain(tr);
    CHECK(sys.resources == 2);
    CHECK(q32(WKT_OID_GEN_XMIT_OK) == WKT_SEND_LIMIT);
    CHECK(q32(WKT_OID_GEN_XMIT_ERROR) == 1);
    common();
}

static void sendFinal(void)
{
    started("send-final", 4, 0);
    host.sendResult = WKN_FAILURE;
    CHECK(sendBytes(60) == WKN_FAILURE);
    host.sendResult = WKN_RESOURCES;     /* the host without pool: the frame dropped, never left refused */
    CHECK(sendBytes(60) == WKN_FAILURE);
    host.sendResult = WKN_SUCCESS;
    CHECK(sendBytes(60) == WKN_SUCCESS);
    CHECK(q32(WKT_OID_GEN_XMIT_ERROR) == 2 && q32(WKT_OID_GEN_XMIT_OK) == 1);
    /* a send done inside the host's Send, before it answers pending */
    host.sendResult = WKN_PENDING;
    host.sendDoneInside = 1;
    {
        unsigned i;
        for (i = 0; i < WKT_SEND_LIMIT + 4; ++i) CHECK(sendBytes(60) == WKN_SUCCESS);
    }
    CHECK(q32(WKT_OID_GEN_XMIT_OK) == 1 + WKT_SEND_LIMIT + 4);
    common();
}

static void receives(void)
{
    unsigned i;
    fresh("receives", 4, 0);
    CHECK(WkTrStart(tr, 0, 0, 5) == WKN_SUCCESS);
    /* before the system takes indications: kept */
    frame(60, 1);
    frame(1514, 2);
    WkTrDrain(tr);
    CHECK(sys.indicated == 0);
    WkTrOpen(tr);
    CHECK(sys.kicks > 0);
    WkTrDrain(tr);
    CHECK(sys.indicated == 2 && sys.completes == 1 && sys.lastLength == 1514 && sys.lastFrame[0] == 2);
    /* three bytes from offset 2 past the 14-byte header: bytes 16 to 18 of the frame */
    CHECK(sys.transferLength == 3 && sys.transferred[0] == (unsigned char)(2 + 16) && sys.transferred[2] == (unsigned char)(2 + 18));
    /* the transfer only during the indication */
    {
        unsigned char x[4];
        CHECK(WkTrTransfer(tr, 0, x, 4) == 0);
    }
    frame(13, 3);                        /* shorter than a header */
    frame(1515, 3);                      /* longer than a frame */
    CHECK(q32(WKT_OID_GEN_RCV_ERROR) == 2);
    for (i = 0; i < WKT_RING + 3; ++i) frame(64, (unsigned char)(10 + i));
    CHECK(q32(WKT_OID_GEN_RCV_NO_BUFFER) == 3);
    WkTrDrain(tr);
    CHECK(sys.indicated == 2 + (int)WKT_RING && sys.lastFrame[0] == 10 + WKT_RING - 1 && sys.completes == 2);
    CHECK(!strcmp(sys.log, "F01 F02 C F0a F0b F0c F0d F0e F0f F10 F11 F12 F13 F14 F15 F16 F17 F18 F19 C "));
    CHECK(q32(WKT_OID_GEN_RCV_OK) == 2 + WKT_RING);
    /* a drain entered again from within an indication gives each frame once */
    sys.reenter = 1;
    frame(64, 40);
    frame(64, 41);
    WkTrDrain(tr);
    CHECK(sys.indicated == 4 + (int)WKT_RING && sys.lastFrame[0] == 41);
    common();
}

static void statuses(void)
{
    started("status-by-version", 3, 0);
    host.client->Status(host.client->Context, WKN_MEDIA_DISCONNECT, 0, 0);
    host.client->Status(host.client->Context, WKN_RESET_START, 0, 0);
    host.client->Status(host.client->Context, 0x40010012UL, 0, 0);     /* another status: not passed */
    WkTrDrain(tr);
    CHECK(sys.statuses == 1 && sys.status[0] == WKN_RESET_START);
    CHECK(q32(WKT_OID_GEN_MEDIA_CONNECT_STATUS) == 1);
    host.client->Status(host.client->Context, WKN_MEDIA_CONNECT, 0, 0);
    WkTrDrain(tr);
    CHECK(sys.statuses == 1 && q32(WKT_OID_GEN_MEDIA_CONNECT_STATUS) == 0);
    started("status-by-version", 4, 0);
    host.client->Status(host.client->Context, WKN_MEDIA_DISCONNECT, 0, 0);
    host.client->Status(host.client->Context, WKN_MEDIA_DISCONNECT, 0, 0);   /* no change: not told again */
    frame(60, 5);
    host.client->Status(host.client->Context, WKN_MEDIA_CONNECT, 0, 0);
    WkTrDrain(tr);
    CHECK(sys.statuses == 2 && sys.status[0] == WKN_MEDIA_DISCONNECT && sys.status[1] == WKN_MEDIA_CONNECT);
    CHECK(sys.indicated == 1 && sys.completes == 1);
    /* in the order they came: the frame's run ended before the status after it */
    CHECK(!strcmp(sys.log, "S4001000c F05 C S4001000b "));
    common();
}

/* The start's five queries answered at once, with no timer run while the
 * initialization waits (question 287): the start gives what the issuer
 * left past its share itself, and does not wait for the timer. */
static void startNoTimer(void)
{
    int i, media = 0;
    fresh("start-no-timer", 4, 0);
    sys.noTimer = 1;
    CHECK(WkTrStart(tr, 0, 0, 5) == WKN_SUCCESS);
    CHECK(!sys.stuck && sys.slept == 0);
    CHECK(host.reqs == 5);
    for (i = 0; i < host.reqs; ++i) if (host.req[i].oid == WKT_OID_GEN_MEDIA_CONNECT_STATUS) ++media;
    CHECK(media == 1);
    common();
}

/* A media change that finds the ring full (question 286): not dropped,
 * but given once the ring has room, after what was in the ring and
 * before anything later; a later change queued supersedes it. */
static void mediaFullRing(void)
{
    unsigned i;
    started("media-full-ring", 4, 0);
    for (i = 0; i < WKT_RING; ++i) frame(60, (unsigned char)(0x10 + i));
    host.client->Withdrawn(host.client->Context);
    CHECK(q32(WKT_OID_GEN_MEDIA_CONNECT_STATUS) == 1);
    WkTrDrain(tr);
    CHECK(sys.indicated == WKT_RING && sys.statuses == 1 && sys.status[0] == WKN_MEDIA_DISCONNECT);
    CHECK(!strcmp(sys.log + strlen(sys.log) - 10, "S4001000c "));
    WkTrDrain(tr);
    CHECK(sys.statuses == 1);            /* given once */
    host.reqs = 0;
    host.handle = (void *)0x2202;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(tr);
    CHECK(sys.statuses == 2 && sys.status[1] == WKN_MEDIA_CONNECT);
    /* the ring full again, a status last in it: the disconnect late, given after it */
    for (i = 0; i < WKT_RING - 1; ++i) frame(60, (unsigned char)(0x40 + i));
    host.client->Status(host.client->Context, WKN_RESET_START, 0, 0);
    host.client->Status(host.client->Context, WKN_MEDIA_DISCONNECT, 0, 0);
    WkTrDrain(tr);
    CHECK(sys.statuses == 4 && sys.status[2] == WKN_RESET_START && sys.status[3] == WKN_MEDIA_DISCONNECT);
    host.client->Status(host.client->Context, WKN_MEDIA_CONNECT, 0, 0);
    WkTrDrain(tr);
    CHECK(sys.statuses == 5 && sys.status[4] == WKN_MEDIA_CONNECT);
    WkTrDrain(tr);
    CHECK(sys.statuses == 5);
    common();
}

static void withdrawReturn(void)
{
    unsigned char m[12];
    unsigned long r, n;
    int i, filterAt = -1, lookAt = -1, multiAt = -1, mediaAt = -1, permAt = -1;
    started("withdraw-return", 4, 0);
    memset(m, 0x33, sizeof(m));
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0F) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 128) == WKN_SUCCESS);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 12, &r, &n) == WKN_SUCCESS);
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
    host.client->Withdrawn(host.client->Context);
    WkTrDrain(tr);
    CHECK(sys.statuses == 1 && sys.status[0] == WKN_MEDIA_DISCONNECT);
    CHECK(sendBytes(60) == WKN_FAILURE);
    CHECK(q32(WKT_OID_GEN_MEDIA_CONNECT_STATUS) == 1);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);  /* kept for the return */
    frame(60, 1);                        /* nothing of an old claim after Withdrawn */
    WkTrDrain(tr);
    CHECK(sys.indicated == 0);
    host.reqs = 0;
    host.handle = (void *)0x2202;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(tr);                       /* the issuer's share past WKT_PUMP_SHARE */
    for (i = 0; i < host.reqs; ++i) {
        if (host.req[i].oid == WKT_OID_802_3_MULTICAST_LIST) multiAt = i;
        if (host.req[i].oid == WKT_OID_GEN_CURRENT_LOOKAHEAD) lookAt = i;
        if (host.req[i].oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) filterAt = i;
        if (host.req[i].oid == WKT_OID_GEN_MEDIA_CONNECT_STATUS) mediaAt = i;
        if (host.req[i].oid == WKT_OID_802_3_PERMANENT_ADDRESS) permAt = i;
    }
    CHECK(host.reqs == 8 && multiAt == 0 && lookAt == 1 && filterAt == 2 && permAt == 3 && mediaAt == 7);
    CHECK(host.req[0].length == 12 && host.req[0].data[0] == 0x33 && host.req[1].data[0] == 128 && host.req[2].data[0] == 0x0B);
    WkTrDrain(tr);
    CHECK(sys.statuses == 2 && sys.status[1] == WKN_MEDIA_CONNECT);
    CHECK(sendBytes(60) == WKN_SUCCESS && host.sendHandle == (void *)0x2202);
    /* a Returned that is not after a Withdrawn changes nothing */
    host.client->Returned(host.client->Context, (void *)0x3303);
    CHECK(sendBytes(60) == WKN_SUCCESS && host.sendHandle == (void *)0x2202);
    /* on NDIS 3.0 the media changes are kept but not told */
    started("withdraw-return", 3, 0);
    host.client->Withdrawn(host.client->Context);
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(tr);
    CHECK(sys.statuses == 0);
    CHECK(host.reqs == 5 && host.req[0].oid == WKT_OID_802_3_PERMANENT_ADDRESS);   /* nothing set, nothing replayed */
    common();
}

static void withdrawRefused(void)
{
    unsigned i;
    started("withdraw-refused", 4, 0);
    for (i = 0; i < WKT_SEND_LIMIT; ++i) CHECK(sendBytes(60) == WKN_SUCCESS);
    CHECK(sendBytes(60) == WKN_RESOURCES);
    for (i = 0; i < WKT_SEND_LIMIT; ++i) host.client->SendDone(host.client->Context, tr, WKN_ADAPTER_REMOVED);
    host.client->Withdrawn(host.client->Context);
    WkTrDrain(tr);
    CHECK(sys.resources == 1);
    CHECK(sendBytes(60) == WKN_FAILURE);
    common();
}

static void withdrawInClaim(void)
{
    unsigned char b[6];
    unsigned long w, n;
    fresh("withdraw-during-claim", 4, 0);
    host.withdrawInClaim = 1;
    /* no address for the claim withdrawn: let go and made again */
    CHECK(WkTrStart(tr, 0, 0, 5) == WKN_SUCCESS);
    CHECK(host.claimTries == 2 && host.releases == 1 && sys.released == 0);
    CHECK(WkTrQuery(tr, WKT_OID_802_3_PERMANENT_ADDRESS, b, 6, &w, &n) == WKN_SUCCESS && !memcmp(b, host.permanent, 6));
    WkTrOpen(tr);
    CHECK(sendBytes(60) == WKN_SUCCESS && host.sendHandle == host.handle);
    /* a Withdrawn and a Returned both inside the claim: the returned handle stands */
    fresh("withdraw-during-claim", 4, 0);
    host.withdrawInClaim = 1;
    host.returnInClaim = (void *)0x5505;
    CHECK(WkTrStart(tr, 0, 0, 5) == WKN_SUCCESS);
    CHECK(host.claimTries == 1 && host.releases == 0);
    WkTrOpen(tr);
    CHECK(sendBytes(60) == WKN_SUCCESS && host.sendHandle == (void *)0x5505);
    CHECK(host.stale == 0);
    common();
}

/* A set's request overtaken, between its slot's reservation and its call
 * into the host, by a Withdrawn and a Returned whose replay asks the host. */
static void overtake(unsigned long oid)
{
    (void)oid;
    host.client->Withdrawn(host.client->Context);
    host.handle = (void *)0x6606;
    host.client->Returned(host.client->Context, host.handle);
}

static void slotRace(void)
{
    int i, pending = 0;
    unsigned char m[6];
    unsigned long r, n;
    started("slot-race", 4, 0);
    memset(m, 1, 6);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 100) == WKN_SUCCESS);
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
    host.reqs = 0;
    host.onRequest = overtake;
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);
    CHECK(host.stale == 1);              /* the overtaken set: refused on the old handle */
    WkTrDrain(tr);
    WkTrDrain(tr);
    /* the replay (3) and the queries (5): each its own slot, none reused while the host holds it */
    CHECK(host.reqs == 8);
    for (i = 0; i < host.reqs; ++i) pending += host.req[i].pending;
    CHECK(pending == 3);
    /* more sets while the replay's are still pending: never a slot the host holds (checked by the host) */
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 200) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 300) == WKN_SUCCESS);
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0F) == WKN_SUCCESS && host.req[host.reqs - 1].data[0] == 0x0F);
    common();
}

/* A set the system makes while the replay of a return is giving the adapter
 * its old settings: the new one reaches the adapter last. */
static unsigned long hookOid;
static void setInReplay(unsigned long oid);
/* runs setInReplay at the request for hookOid, and stays armed until then */
static void hookAt(unsigned long oid)
{
    if (oid == hookOid) setInReplay(oid);
    else host.onRequest = hookAt;
}

static void setInReplay(unsigned long oid)
{
    CHECK(oid == WKT_OID_GEN_CURRENT_PACKET_FILTER);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x2F) == WKN_SUCCESS);
}

static void replayRace(void)
{
    unsigned char m[6];
    unsigned long r, n;
    int i, last = -1, filters = 0;
    started("replay-race", 4, 0);
    memset(m, 1, 6);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
    host.client->Withdrawn(host.client->Context);
    host.reqs = 0;
    host.handle = (void *)0x7707;
    host.onRequest = 0;
    host.client->Returned(host.client->Context, host.handle);
    /* again, the hook at the replay's filter request */
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
    host.client->Withdrawn(host.client->Context);
    host.reqs = 0;
    host.handle = (void *)0x7717;
    hookOid = WKT_OID_GEN_CURRENT_PACKET_FILTER;
    host.onRequest = hookAt;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(tr);
    WkTrDrain(tr);
    for (i = 0; i < host.reqs; ++i) if (host.req[i].oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) { last = i; ++filters; }
    CHECK(filters == 2 && last >= 0 && host.req[last].data[0] == 0x2F);
    CHECK(q32(WKT_OID_GEN_CURRENT_PACKET_FILTER) == 0x2F);
    /* after the replay a set goes at once again */
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x01) == WKN_SUCCESS && host.req[host.reqs - 1].data[0] == 0x01);
    common();
}

/* RequestDone delivered before the host's Request returns: each request
 * free again once both are back, so that sets keep passing. */
static void doneInside(void)
{
    int i;
    started("done-inside", 4, 0);
    host.doneInside = 1;
    for (i = 0; i < 3 * (int)WKT_SLOTS; ++i) CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, (unsigned long)(10 + i)) == WKN_SUCCESS);
    CHECK(host.reqs == 3 * (int)WKT_SLOTS && host.req[host.reqs - 1].data[0] == (unsigned char)(10 + 3 * WKT_SLOTS - 1));
    common();
}

/* A claim let go for want of an address forgets what it answered: the next
 * claim's current address not answered, its permanent one stands for it. */
static void retryForgets(void)
{
    unsigned char b[6];
    unsigned long w, n;
    fresh("retry-forgets", 4, 0);
    host.failPermanentOnTry = 1;         /* the first claim: no permanent address, its current one answered */
    host.failCurrentOnTry = 2;           /* the second: the permanent address, no current one */
    CHECK(WkTrStart(tr, 0, 0, 5) == WKN_SUCCESS);
    CHECK(host.claimTries == 2 && host.releases == 1);
    CHECK(WkTrQuery(tr, WKT_OID_802_3_CURRENT_ADDRESS, b, 6, &w, &n) == WKN_SUCCESS && !memcmp(b, host.permanent, 6));
    common();
}

/* An adapter given back while the system keeps setting its multicast list:
 * the requests of the return held by the host, more sets made, every
 * request of the instance's own out; the return's five queries all given
 * as requests come back, the new answers kept. */
static void refreshPressure(void)
{
    int i, asked[5] = { 0, 0, 0, 0, 0 }, old, rounds;
    static const unsigned long oids[5] = { WKT_OID_802_3_PERMANENT_ADDRESS, WKT_OID_802_3_CURRENT_ADDRESS,
        WKT_OID_GEN_LINK_SPEED, WKT_OID_GEN_MAXIMUM_FRAME_SIZE, WKT_OID_GEN_MEDIA_CONNECT_STATUS };
    unsigned char m[6];
    unsigned long r, n;
    started("refresh-pressure", 4, 0);
    memset(m, 3, 6);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 1) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 64) == WKN_SUCCESS);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n) == WKN_SUCCESS);
    for (i = 0; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);   /* all done before the withdrawal */
    host.client->Withdrawn(host.client->Context);
    old = host.reqs;
    host.handle = (void *)0x9909;
    host.linkSpeed = 2000000;
    host.pendQueries = 1;                /* the new adapter holds every request */
    host.client->Returned(host.client->Context, host.handle);
    /* the system sets its list again and again while the return's requests are held */
    for (rounds = 0; rounds < 20; ++rounds) {
        m[0] = (unsigned char)(10 + rounds);
        CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n) == WKN_SUCCESS);
        WkTrDrain(tr);
    }
    CHECK(host.reqs - old == (int)WKT_SLOTS);   /* every request of its own out */
    for (rounds = 0; rounds < 10; ++rounds) {
        for (i = old; i < host.reqs; ++i) finishRequest(i, WKN_SUCCESS);
        WkTrDrain(tr);
    }
    for (i = old; i < host.reqs; ++i) {
        int k;
        CHECK(!host.req[i].pending);
        for (k = 0; k < 5; ++k) if (host.req[i].oid == oids[k]) asked[k]++;
    }
    for (i = 0; i < 5; ++i) CHECK(asked[i] == 1);
    CHECK(q32(WKT_OID_GEN_LINK_SPEED) == 2000000);
    /* the list's last value is the adapter's last */
    for (i = host.reqs - 1; i >= old && host.req[i].oid != WKT_OID_802_3_MULTICAST_LIST; --i) {}
    CHECK(i >= old && host.req[i].data[0] == 10 + 19);
    common();
}

/* A multicast list set again inside each of its own requests, the host
 * answering every request at once: the round's other settings and the
 * five queries still given, in a bounded number of the list's requests. */
static int replenished;
static void replenish(unsigned long oid)
{
    unsigned char m[6];
    unsigned long r, n;
    if (oid == WKT_OID_802_3_MULTICAST_LIST && replenished < 50) {
        ++replenished;
        memset(m, replenished, 6);
        WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n);
    }
    host.onRequest = replenish;
}

static void fairRounds(void)
{
    int i, asked[5] = { 0, 0, 0, 0, 0 }, filters = 0, lists = 0;
    static const unsigned long oids[5] = { WKT_OID_802_3_PERMANENT_ADDRESS, WKT_OID_802_3_CURRENT_ADDRESS,
        WKT_OID_GEN_LINK_SPEED, WKT_OID_GEN_MAXIMUM_FRAME_SIZE, WKT_OID_GEN_MEDIA_CONNECT_STATUS };
    unsigned char m[6];
    unsigned long r, n;
    started("fair-rounds", 4, 0);
    host.doneInside = 1;
    memset(m, 1, 6);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);
    host.client->Withdrawn(host.client->Context);
    host.reqs = 0;
    host.handle = (void *)0xBB0B;
    replenished = 0;
    host.onRequest = replenish;
    host.client->Returned(host.client->Context, host.handle);
    /* one issuer's share, then the timer's */
    CHECK(host.reqs <= (int)WKT_PUMP_SHARE);
    for (i = 0; i < 3; ++i) WkTrDrain(tr);
    /* within the first two shares: the round's filter and five queries, the list only twice */
    CHECK(host.reqs >= 2 * (int)WKT_PUMP_SHARE);
    for (i = 0; i < 2 * (int)WKT_PUMP_SHARE && i < host.reqs; ++i) {
        int k;
        if (host.req[i].oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) filters++;
        if (host.req[i].oid == WKT_OID_802_3_MULTICAST_LIST) lists++;
        for (k = 0; k < 5; ++k) if (host.req[i].oid == oids[k]) asked[k]++;
    }
    CHECK(filters == 1);
    for (i = 0; i < 5; ++i) CHECK(asked[i] == 1);
    CHECK(lists == 2);                   /* once a round */
    host.onRequest = 0;
    common();
}

/* A set overtaken inside its own request by a withdrawal, a return and a
 * newer set: the newer value is the adapter's last. */
static void newerSet(unsigned long oid)
{
    (void)oid;
    host.client->Withdrawn(host.client->Context);
    host.handle = (void *)0xAA0A;
    host.client->Returned(host.client->Context, host.handle);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x02) == WKN_SUCCESS);
}

static void delayedSet(void)
{
    int i, filters = 0, last = -1;
    started("delayed-set", 4, 0);
    host.onRequest = newerSet;
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x01) == WKN_SUCCESS);
    CHECK(host.stale == 1);
    for (i = 0; i < host.reqs; ++i) if (host.req[i].oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) { filters++; last = i; }
    CHECK(filters == 1 && host.req[last].data[0] == 0x02);
    CHECK(q32(WKT_OID_GEN_CURRENT_PACKET_FILTER) == 0x02);
    common();
}

/* A second withdrawal and return while the first return's round is still
 * being given: the new claim begins a round of its own, its settings
 * before its queries. */
static void freshRound(void)
{
    int i, first;
    unsigned char m[6];
    unsigned long r, n;
    started("fresh-round", 4, 0);
    host.doneInside = 1;
    memset(m, 1, 6);
    CHECK(WkTrSet(tr, WKT_OID_802_3_MULTICAST_LIST, m, 6, &r, &n) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_LOOKAHEAD, 64) == WKN_SUCCESS);
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);
    host.client->Withdrawn(host.client->Context);
    host.handle = (void *)0xCC0C;
    host.client->Returned(host.client->Context, host.handle);   /* a share given, four queries left */
    host.client->Withdrawn(host.client->Context);
    host.handle = (void *)0xDD0D;
    first = host.reqs;
    host.client->Returned(host.client->Context, host.handle);
    for (i = 0; i < 3; ++i) WkTrDrain(tr);
    CHECK(host.reqs - first == 8);
    CHECK(host.req[first].oid == WKT_OID_802_3_MULTICAST_LIST && host.req[first + 1].oid == WKT_OID_GEN_CURRENT_LOOKAHEAD &&
        host.req[first + 2].oid == WKT_OID_GEN_CURRENT_PACKET_FILTER && host.req[first + 3].oid == WKT_OID_802_3_PERMANENT_ADDRESS);
    common();
}

/* The halt while the timer's issuer is inside the host's Request: the
 * release waits for it, and nothing reaches the host after the release. */
/* The events of stop-race, each set under ev and waited for with a bound.
 * A synchronization error, or an event that does not come in time, ends
 * the whole test unsuccessfully at once, and a watchdog (alarm) ends it if
 * the scenario takes longer than 30 s in all, so that it cannot hang. */
static pthread_mutex_t ev = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t evc = PTHREAD_COND_INITIALIZER;
static int entered, resumed, stopWaiting, stopDone;

static void die(const char *what)
{
    printf("FAIL %s: %s\n", scenario, what);
    fflush(stdout);
    exit(1);
}

static void lockEv(void) { if (pthread_mutex_lock(&ev)) die("mutex lock"); }
static void unlockEv(void) { if (pthread_mutex_unlock(&ev)) die("mutex unlock"); }

static void setEvent(int *flag)
{
    lockEv();
    *flag = 1;
    if (pthread_cond_broadcast(&evc)) die("condition broadcast");
    unlockEv();
}

static void markStopWaiting(void) { setEvent(&stopWaiting); }

/* Nonzero once *flag is set, 0 after ms milliseconds without it. */
static int waitEvent(int *flag, long ms)
{
    struct timespec until;
    int set, rc = 0;
    if (clock_gettime(CLOCK_REALTIME, &until)) die("clock");
    until.tv_sec += ms / 1000;
    until.tv_nsec += (ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
    lockEv();
    while (!*flag && rc != ETIMEDOUT) {
        rc = pthread_cond_timedwait(&evc, &ev, &until);
        if (rc && rc != ETIMEDOUT) die("condition wait");
    }
    set = *flag;
    unlockEv();
    return set;
}

/* The issuer held inside the host's Request until the test resumes it. */
static void pauseHere(unsigned long oid)
{
    (void)oid;
    setEvent(&entered);
    if (!waitEvent(&resumed, 10000)) die("the issuer was not resumed");
}
static void *drainThread(void *arg) { (void)arg; WkTrDrain(tr); return 0; }
static void *stopThread(void *arg) { (void)arg; WkTrStop(tr); setEvent(&stopDone); return 0; }

static void stopRace(void)
{
    pthread_t a, b;
    int releases, done;
    started("stop-race", 4, 0);
    host.doneInside = 1;
    CHECK(set32(WKT_OID_GEN_CURRENT_PACKET_FILTER, 0x0B) == WKN_SUCCESS);
    host.client->Withdrawn(host.client->Context);
    host.handle = (void *)0xEE0E;
    host.client->Returned(host.client->Context, host.handle);   /* a share given, the rest left to the timer */
    entered = resumed = stopWaiting = stopDone = 0;
    sys.realSleep = 1;
    host.onRequest = pauseHere;
    alarm(30);                           /* the watchdog: SIGALRM ends the process */
    if (pthread_create(&a, 0, drainThread, 0)) die("thread create");
    if (!waitEvent(&entered, 5000)) die("the timer's issuer never reached the host");
    if (pthread_create(&b, 0, stopThread, 0)) die("thread create");
    if (!waitEvent(&stopWaiting, 5000)) die("the halt never waited for the issuer");
    lockEv();
    releases = host.releases;
    done = stopDone;
    unlockEv();
    CHECK(releases == 0 && !done);       /* not released while the issuer is held in the host */
    setEvent(&resumed);
    if (pthread_join(a, 0)) die("thread join");
    if (!waitEvent(&stopDone, 5000)) die("the halt never ended");
    if (pthread_join(b, 0)) die("thread join");
    alarm(0);
    sys.realSleep = 0;
    CHECK(host.releases == 1 && sys.released == 1);
    WkTrDrain(tr);
    common();
}

/* A withdrawal while a reset's call is still being made, the host then
 * refusing the old handle: no reset end is told for a reset never pending. */
static void withdrawInReset(void)
{
    host.client->Withdrawn(host.client->Context);
    host.handle = (void *)0x8808;
}

static void resetRace(void)
{
    started("reset-race", 4, 0);
    host.onReset = withdrawInReset;
    CHECK(WkTrReset(tr) == WKN_SUCCESS);
    CHECK(host.stale == 1);
    WkTrDrain(tr);
    CHECK(sys.resetDones == 0);
    common();
}

static void resets(void)
{
    started("reset", 4, 0);
    CHECK(WkTrReset(tr) == WKN_PENDING && host.resets == 1);
    CHECK(WkTrReset(tr) == WKN_SUCCESS && host.resets == 1);   /* one at a time */
    WkTrDrain(tr);
    CHECK(sys.resetDones == 0);
    host.client->ResetDone(host.client->Context, WKN_FAILURE);
    WkTrDrain(tr);
    CHECK(sys.resetDones == 1 && sys.resetStatus == WKN_FAILURE);
    host.client->ResetDone(host.client->Context, WKN_SUCCESS);  /* not asked: ignored */
    WkTrDrain(tr);
    CHECK(sys.resetDones == 1);
    host.resetDoneInside = 1;            /* done before Reset answers pending */
    CHECK(WkTrReset(tr) == WKN_PENDING);
    WkTrDrain(tr);
    CHECK(sys.resetDones == 2 && sys.resetStatus == WKN_SUCCESS);
    host.resetDoneInside = 0;
    host.resetResult = WKN_RESET_IN_PROGRESS;
    CHECK(WkTrReset(tr) == WKN_SUCCESS);
    host.resetResult = WKN_PENDING;
    CHECK(WkTrReset(tr) == WKN_PENDING);
    host.client->Withdrawn(host.client->Context);   /* a reset asked and the adapter gone: told done */
    WkTrDrain(tr);
    CHECK(sys.resetDones == 3);
    CHECK(WkTrReset(tr) == WKN_SUCCESS && host.resets == 4);
    common();
}

static void stop(void)
{
    started("stop", 4, 0);
    frame(60, 1);
    WkTrStop(tr);
    CHECK(host.releases == 1 && host.releasedId == 7 && sys.released == 1);
    WkTrDrain(tr);
    CHECK(sys.indicated == 0);
    CHECK(sendBytes(60) == WKN_FAILURE);
    common();
}

/* ------------------------------------------------------------ the image copy */

static void image(void)
{
    unsigned char *mem = aligned_alloc(WKN_IMAGE_PAGE, 4 * WKN_IMAGE_PAGE), *img = mem + WKN_IMAGE_PAGE, *copy;
    unsigned long pe = 0x80, opt = pe + 24, i;
    scenario = "image";
    memset(mem, 0, 4 * WKN_IMAGE_PAGE);
    img[0] = 'M'; img[1] = 'Z'; put(img + 0x3C, pe);
    img[pe] = 'P'; img[pe + 1] = 'E';
    img[opt] = 0x0B; img[opt + 1] = 0x01;
    put(img + opt + 0x38, 3 * WKN_IMAGE_PAGE);                   /* SizeOfImage */
    put(img + opt + 0x5C, 16);                                    /* NumberOfRvaAndSizes */
    put(img + opt + 0x60 + 40, 0x2000);                           /* the relocations at 2000h */
    put(img + opt + 0x60 + 44, 16);
    put(img + 0x2000, 0x1000); put(img + 0x2004, 16);             /* one block for page 1000h */
    img[0x2008] = 0x10; img[0x2009] = 0x30;                       /* HIGHLOW at 1010h */
    img[0x200A] = 0x00; img[0x200B] = 0x00;                       /* ABSOLUTE */
    img[0x200C] = 0xFC; img[0x200D] = 0x3F;                       /* HIGHLOW at 1FFCh */
    img[0x200E] = 0x00; img[0x200F] = 0x00;
    put(img + 0x1010, 0x10001234);
    put(img + 0x1FFC, 0x10005678);
    img[0x1F00] = 'M'; img[0x1F01] = 'Z';                         /* not at a page start: never taken */
    CHECK(WkImageSize(img) == 3 * WKN_IMAGE_PAGE);
    CHECK(WkImageSize(img + WKN_IMAGE_PAGE) == 0);
    CHECK(WkImageBase(img + 0x1800) == img);
    CHECK(WkImageBase(img) == img);
    CHECK(WkImageBase(img + 0x2FFF) == img);
    copy = malloc(3 * WKN_IMAGE_PAGE);
    memcpy(copy, img, 3 * WKN_IMAGE_PAGE);
    CHECK(WkImageRelocate(copy, 3 * WKN_IMAGE_PAGE, 0x00200000UL) == 1);
    CHECK(copy[0x1010] == 0x34 && copy[0x1012] == 0x20 && copy[0x1013] == 0x10);
    CHECK(copy[0x1FFC] == 0x78 && copy[0x1FFE] == 0x20);
    for (i = 0; i < 3 * WKN_IMAGE_PAGE; ++i) if (i < 0x1010 || (i > 0x1013 && i < 0x1FFC) || i > 0x1FFF) if (copy[i] != img[i]) break;
    CHECK(i == 3 * WKN_IMAGE_PAGE);      /* nothing else moved */
    /* a negative delta wraps */
    memcpy(copy, img, 3 * WKN_IMAGE_PAGE);
    CHECK(WkImageRelocate(copy, 3 * WKN_IMAGE_PAGE, 0xFFFFF000UL) == 1 && copy[0x1011] == 0x02 && copy[0x1013] == 0x10);
    /* another type refused */
    memcpy(copy, img, 3 * WKN_IMAGE_PAGE);
    copy[0x200B] = 0xA0;
    CHECK(WkImageRelocate(copy, 3 * WKN_IMAGE_PAGE, 0x1000) == 0);
    /* a site past the image refused */
    memcpy(copy, img, 3 * WKN_IMAGE_PAGE);
    put(copy + 0x2000, 0x2FF0);
    copy[0x2008] = 0x0E; copy[0x2009] = 0x30;
    CHECK(WkImageRelocate(copy, 3 * WKN_IMAGE_PAGE, 0x1000) == 0);
    /* a block longer than the directory refused */
    memcpy(copy, img, 3 * WKN_IMAGE_PAGE);
    put(copy + 0x2004, 24);
    CHECK(WkImageRelocate(copy, 3 * WKN_IMAGE_PAGE, 0x1000) == 0);
    /* a copy shorter than its image refused */
    memcpy(copy, img, 3 * WKN_IMAGE_PAGE);
    CHECK(WkImageRelocate(copy, 2 * WKN_IMAGE_PAGE, 0x1000) == 0);
    free(copy);
    free(mem);
}

static unsigned oidCompletions;
static unsigned oidBuffers;
static int completedSet;
static unsigned long completedStatus;

static void *oidAllocate(unsigned long size)
{
    void *buffer;
    out();
    buffer = malloc(size);
    if (buffer) ++oidBuffers;
    return buffer;
}

static void oidFree(void *buffer, unsigned long size)
{
    (void)size;
    out();
    CHECK(oidBuffers != 0);
    --oidBuffers;
    free(buffer);
}

static void oidComplete(void *c, int set, unsigned long status)
{
    (void)c;
    out();
    ++oidCompletions;
    completedSet = set;
    completedStatus = status;
}

static void checkOidCompletedBeforeReset(void)
{
    CHECK(oidCompletions == 7 && !completedSet && completedStatus == WKN_SUCCESS);
}

static unsigned long getOid(const unsigned char *b)
{
    return b[0] | ((unsigned long)b[1] << 8) | ((unsigned long)b[2] << 16) | ((unsigned long)b[3] << 24);
}

static void classifiedOids(void)
{
    static WKT t;
    static WKT_OIDS o;
    unsigned char data[256];
    unsigned long done, needed, otherDone, otherNeeded, plainLength, i;
    int request, kicks, resets;
    scenario = "classified OIDs";
    WkTrInit(&t, &sysTable, 1, 4, 0);
    WkTrQuery(&t, WKT_OID_GEN_SUPPORTED_LIST, data, sizeof(data), &plainLength, &needed);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    sys.t = &t;
    sys.findAfter = 0;
    host.claimAfter = 0;
    host.answerStatus = 0;
    host.pendQueries = 0;
    host.reqs = 0;
    host.handle = &host;
    host.deferList = 1;
    o.Complete = oidComplete;
    o.Allocate = oidAllocate;
    o.Free = oidFree;
    t.Oids = &o;
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_FAILURE);
    CHECK(WkTrStart(&t, 0, 0, 0) == WKN_SUCCESS);
    CHECK(!host.listPending && o.ListCount == 2);
    host.deferList = 0;
    WkTrOpen(&t);
    CHECK(WkTrQuery(&t, WKT_OID_GEN_SUPPORTED_LIST, data, 0, &done, &needed) == WKT_INVALID_LENGTH);
    CHECK(!done && needed == plainLength + 8);
    CHECK(WkTrQuery(&t, WKT_OID_GEN_SUPPORTED_LIST, data, sizeof(data), &done, &needed) == WKN_SUCCESS);
    CHECK(done == plainLength + 8 && !needed);
    CHECK(getOid(data + done - 8) == SECOND_OID && getOid(data + done - 4) == TEST_OID);
    for (i = 4; i < done; i += 4) CHECK(getOid(data + i - 4) < getOid(data + i));

    request = host.reqs;
    CHECK(WkTrForwardOid(&t, 1, OFFLOAD_OID, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    CHECK(WkTrForwardOid(&t, 1, POWER_OID, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    CHECK(WkTrForwardOid(&t, 0, GUIDS_OID, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    CHECK(WkTrForwardOid(&t, 1, WKT_OID_GEN_DRIVER_VERSION, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    CHECK(WkTrForwardOid(&t, 0, 0x0D010103UL, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    CHECK(host.reqs == request);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_SUCCESS);
    CHECK(done == 4 && getOid(data) == 42 && !oidCompletions);

    host.pendQueries = 1;
    request = host.reqs;
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 2, &done, &needed) == WKN_PENDING);
    CHECK(WkTrForwardOid(&t, 0, SECOND_OID, data, 4, &otherDone, &otherNeeded) == WKN_RESOURCES);
    kicks = sys.kicks;
    host.req[request].pending = 0;
    host.client->RequestDone(host.client->Context, host.req[request].cookie, WKT_INVALID_LENGTH, 0, 4);
    host.client->RequestDone(host.client->Context, host.req[request].cookie, WKN_SUCCESS, 0, 0);
    CHECK(!oidCompletions && !needed && sys.kicks == kicks + 1);
    WkTrDrain(&t);
    WkTrDrain(&t);
    CHECK(oidCompletions == 1 && !completedSet && completedStatus == WKT_INVALID_LENGTH && !done && needed == 4);

    host.doneInside = 1;
    kicks = sys.kicks;
    memset(data, 0xab, 4);
    CHECK(WkTrForwardOid(&t, 1, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    CHECK(oidCompletions == 1 && !done && sys.kicks == kicks + 1);
    CHECK(host.req[host.reqs - 1].set && host.req[host.reqs - 1].data[0] == 0xab);
    WkTrDrain(&t);
    CHECK(oidCompletions == 2 && completedSet && completedStatus == WKN_SUCCESS && done == 4 && !needed);

    request = host.reqs;
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    finishRequest(request, WKN_ADAPTER_REMOVED);
    host.client->Withdrawn(host.client->Context);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &otherDone, &otherNeeded) == WKN_FAILURE);
    WkTrDrain(&t);
    CHECK(oidCompletions == 3 && !completedSet && completedStatus == WKN_ADAPTER_REMOVED && !done && !needed);

    host.listBytes = 27;
    host.pendQueries = 0;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(&t);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    host.client->Withdrawn(host.client->Context);
    host.listBytes = WKT_OID_LIST_BYTES + 4;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(&t);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_NOT_SUPPORTED);
    host.listBytes = 0;
    host.client->Withdrawn(host.client->Context);
    WkTrDrain(&t);
    kicks = sys.statuses;
    host.deferList = 2;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(&t);
    CHECK(host.listPending && sys.statuses == kicks);
    host.deferList = 1;
    finishStartupList();
    host.deferList = 0;
    WkTrDrain(&t);
    CHECK(sys.statuses == kicks + 1 && sys.status[kicks] == WKN_MEDIA_CONNECT);
    host.pendQueries = 1;
    request = host.reqs;
    memset(data, 0xab, 4);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    finishRequest(request, WKN_SUCCESS);
    CHECK(getOid(data) == 0xababababUL && !done && !needed);
    WkTrDrain(&t);
    CHECK(oidCompletions == 4 && !completedSet && completedStatus == WKN_SUCCESS && done == 4 && !needed);
    CHECK(getOid(data) == 42);

    request = host.reqs;
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    host.req[request].pending = 0;
    host.client->RequestDone(host.client->Context, host.req[request].cookie, WKN_SUCCESS, 5, 0);
    WkTrDrain(&t);
    CHECK(oidCompletions == 5 && completedStatus == WKN_FAILURE && !done && !needed);

    host.pendQueries = 0;
    host.answerStatus = WKN_RESOURCES;
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_RESOURCES);
    WkTrDrain(&t);
    CHECK(oidCompletions == 5 && !done && !needed);

    host.pendQueries = 1;
    request = host.reqs;
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    host.resetResult = WKN_SUCCESS;
    CHECK(WkTrReset(&t) == WKN_SUCCESS);
    CHECK(o.Phase == WKT_OID_IDLE && !o.SystemBuffer && !o.SystemDone && !o.SystemNeeded);
    if (o.Phase != WKT_OID_IDLE) {
        WkTrStop(&t);
        return;
    }
    CHECK(oidBuffers == 1);

    /* Reuse the native request fields while the old host answer can still
     * arrive. It must neither write them nor complete the new request. */
    memset(data, 0xcc, 4);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    CHECK(host.req[request].buffer != host.req[request + 1].buffer && oidBuffers == 2);
    done = 19;
    needed = 23;
    finishRequest(request, WKN_SUCCESS);
    CHECK(o.Phase == WKT_OID_PENDING);
    if (o.Phase != WKT_OID_PENDING) {
        WkTrStop(&t);
        return;
    }
    WkTrDrain(&t);
    CHECK(getOid(data) == 0xccccccccUL && done == 19 && needed == 23);
    CHECK(oidCompletions == 5 && oidBuffers == 1);
    finishRequest(request + 1, WKN_SUCCESS);
    WkTrDrain(&t);
    CHECK(oidCompletions == 6 && !completedSet && completedStatus == WKN_SUCCESS);
    CHECK(getOid(data) == 42 && done == 4 && !needed && !oidBuffers);

    /* Reset after the host's answer but before the native timer publishes it. */
    request = host.reqs;
    memset(data, 0xee, 4);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    finishRequest(request, WKN_SUCCESS);
    CHECK(o.Phase == WKT_OID_DONE && oidBuffers == 1);
    host.onReset = checkOidCompletedBeforeReset;
    CHECK(WkTrReset(&t) == WKN_SUCCESS && !host.onReset);
    CHECK(oidCompletions == 7 && getOid(data) == 42 && done == 4 && !needed && !oidBuffers);
    WkTrDrain(&t);
    CHECK(oidCompletions == 7);

    /* Even when another reset is outstanding, deliver the OID answer. */
    host.resetResult = WKN_PENDING;
    kicks = sys.resetDones;
    CHECK(WkTrReset(&t) == WKN_PENDING);
    request = host.reqs;
    memset(data, 0xee, 4);
    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 2, &done, &needed) == WKN_PENDING);
    host.req[request].pending = 0;
    host.client->RequestDone(host.client->Context, host.req[request].cookie, WKT_INVALID_LENGTH, 0, 4);
    resets = host.resets;
    CHECK(WkTrReset(&t) == WKN_SUCCESS && host.resets == resets);
    CHECK(oidCompletions == 8 && !completedSet && completedStatus == WKT_INVALID_LENGTH);
    CHECK(getOid(data) == 0xeeeeeeeeUL && !done && needed == 4 && !oidBuffers);
    host.client->ResetDone(host.client->Context, WKN_SUCCESS);
    WkTrDrain(&t);
    CHECK(sys.resetDones == kicks + 1 && sys.resetStatus == WKN_SUCCESS && oidCompletions == 8);

    CHECK(WkTrForwardOid(&t, 0, TEST_OID, data, 4, &done, &needed) == WKN_PENDING);
    WkTrStop(&t);
    WkTrDrain(&t);
    CHECK(oidCompletions == 8 && o.Phase == WKT_OID_IDLE && !o.SystemBuffer && !o.SystemDone && !o.SystemNeeded);
    CHECK(!oidBuffers && getOid(data) == 0xeeeeeeeeUL && !done && !needed);
    CHECK(!sys.outboundLocked && !host.afterRelease);
}

static void boundedOidDiscovery(void)
{
    static WKT_OIDS o;
    WKT *t;
    int statuses;

    fresh("bounded OID discovery", 4, 0);
    t = tr;
    host.deferList = 2;
    o.DiscoveryTimer = fArmDiscovery;
    t->Oids = &o;
    clock_gettime(CLOCK_MONOTONIC, &sys.discoveryStart);
    sys.guardDiscoveryStartup = 1;
    CHECK(WkTrStart(t, 0, 0, 0) == WKN_SUCCESS);
    sys.guardDiscoveryStartup = 0;
    CHECK(sys.slept == WKT_OID_DISCOVERY_MS && host.listPending && !o.ListCount);
    host.deferList = 1;
    host.listBytes = 27;
    finishStartupList();
    CHECK(!o.ListCount);
    fSleep(NULL, 2000); /* Let the first claim age before the return. */
    host.deferList = 2;
    host.listBytes = 0;
    host.client->Withdrawn(host.client->Context);
    WkTrDrain(t);
    statuses = sys.statuses;
    host.client->Returned(host.client->Context, host.handle);
    WkTrDrain(t);
    /* A scheduler turn after startup must leave a mode-2 reply pending. */
    fSleep(NULL, 1);
    CHECK(host.listPending && sys.statuses == statuses && o.Reconnecting);
    CHECK(sys.discoveryArmed && sys.discoverySets == 1);
    fSleep(NULL, WKT_OID_DISCOVERY_MS - 2);
    CHECK(o.Reconnecting && sys.discoveryArmed);
    fSleep(NULL, 1);
    CHECK(!sys.discoveryArmed && !o.Reconnecting && t->Connected && sys.statuses == statuses);
    WkTrOpen(t);
    WkTrDrain(t);
    CHECK(sys.statuses > statuses && sys.status[sys.statuses - 1] == WKN_MEDIA_CONNECT && !o.ListCount);
    host.deferList = 1;
    finishStartupList();
    CHECK(o.ListCount == 2);
    WkTrStop(t);
}

int main(void)
{
    classifiedOids();
    boundedOidDiscovery();
    startWait();
    boundSends();
    startNoTimer();
    startPending();
    startTimeout();
    queries();
    sets();
    slots();
    sendLimit();
    sendFinal();
    receives();
    statuses();
    withdrawReturn();
    mediaFullRing();
    withdrawRefused();
    withdrawInClaim();
    slotRace();
    replayRace();
    resetRace();
    doneInside();
    retryForgets();
    refreshPressure();
    fairRounds();
    freshRound();
    stopRace();
    delayedSet();
    resets();
    stop();
    image();
    free(tr);
    printf("wkntr_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
