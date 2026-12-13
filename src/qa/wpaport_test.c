/* Host test of the supplicant port's door client (wpa/port/wkwpadr.c, design
 * record 0036, step 4, sections 3.3 and 3.6): the link over a model door that
 * records what the link asks and answers as scripted. It checks the list
 * parsed; an open and an attach on a second handle, with the failures closing
 * what was opened; a query and a set carrying the link's epoch and the data
 * both ways; the epoch kept from a reply; a resetting answer retried and then
 * succeeded, and retried 25 times and then answered; a set answered
 * WKN_WPA_EARLIER_FAILED (and one WKN_WPA_EPOCH_ENDED) beginning exactly one
 * epoch, the next set carrying the new epoch; a send answered EPOCH_ENDED
 * sent once more in the new epoch; Wait events decoded; WkWpaLinkActions for
 * each rule and their combinations, NEW_EPOCH never twice; the close order;
 * and the reader loop that turns Wait events into actions, a loss, a reset, a
 * withdrawal and a return each giving a new epoch and a fresh join, a media
 * connect giving CONNECT with no new epoch.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../wpa/port/wkwpadr.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

/* ------------------------------------------------------------ the model door */

enum { MH_FRESH, MH_CONTROL, MH_EVENT };

typedef struct {
    int kind;
    int closed;
} MH;

typedef struct {
    MH handle[16];
    unsigned handleCount;
    const char *openKind[16];

    int session;
    unsigned long token;
    unsigned long tokenCounter;
    unsigned long epoch;
    unsigned char current[6];
    unsigned char permanent[6];

    WKN_WPA_ADAPTER adapters[WKN_WPA_MAX_ADAPTERS];
    unsigned adapterCount;
    unsigned adapterTotal;
    unsigned countExtra;                 /* LIST: a Count above the records returned */

    unsigned long openResult;            /* 0 answers WKN_WPA_OK */
    unsigned long attachResult;          /* 0 answers WKN_WPA_OK */
    int resettingLeft;                   /* answer RESETTING this many times, then oidResult */
    unsigned long oidResult;
    int shortReply;                      /* QUERY, SET and SEND: the common header alone, as a door's early failure */
    unsigned long oidStatus;
    unsigned long oidDone;
    unsigned long oidNeeded;
    unsigned long oidReplyEpoch;         /* when nonzero, the reply's epoch */
    unsigned char oidAnswer[64];
    unsigned char oidData[64];
    unsigned long oidDataLength;
    unsigned long sendScript[16];        /* one result per Send, the last repeated */
    unsigned sendNext;
    unsigned long sendStatus;
    unsigned long sendReplyEpoch;
    unsigned long epochResult;           /* 0 answers WKN_WPA_OK */
    unsigned long lastSleep;
    unsigned long waitCut;               /* WAIT: bytes of the payload not returned */
    unsigned char sendData[WKN_WPA_MAX_FRAME];
    unsigned long sendDataLength;

    WKN_WPA_EVENT events[16];
    unsigned char eventData[16][WKN_WPA_MAX_FRAME];
    unsigned eventCount;
    unsigned eventNext;

    unsigned long logCode[256];
    void *logHandle[256];
    unsigned logEpoch[256];
    unsigned logCount;
    unsigned long epochCalls;
    unsigned sleepCount;

    int closeKind[16];
    unsigned closeCount;

    int failOpen;
    int failControl;

    unsigned long holdingResult;         /* HOLDING: 0 answers WKN_WPA_OK */
    unsigned holdingProbing;             /* HOLDING answers PROBING this many times first */
    unsigned long holdingFlags;
    int noHold;                          /* a door of 2000 built before HOLDING and RESUME */
    unsigned pauses;
    unsigned long holdingGeneration;
    unsigned long holdingAdapter;
    int holdingShort;
    unsigned long resumeResult;          /* RESUME: 0 answers WKN_WPA_OK */
    unsigned long resumedWith;
    unsigned long bindingResult;         /* BINDING: 0 answers WKN_WPA_OK with bindingName */
    char bindingName[WKN_WPA_NAME];
    int bindingUnterminated;
    int noBinding;                       /* a door before the control: the call fails */
} MODEL;

static void modelReset(MODEL *m)
{
    memset(m, 0, sizeof *m);
    m->epoch = 1;
    m->current[0] = 0x02; m->current[1] = 0x11; m->current[2] = 0x22;
    m->current[3] = 0x33; m->current[4] = 0x44; m->current[5] = 0x55;
    memcpy(m->permanent, m->current, 6);
}

static void *modelOpen(void *ctx, const char *kind)
{
    MODEL *m = ctx;
    unsigned i;
    if (m->failOpen)
        return 0;
    if (m->handleCount >= (unsigned)(sizeof m->handle / sizeof m->handle[0]))
        return 0;
    i = m->handleCount++;
    m->openKind[i] = kind;
    m->handle[i].kind = MH_FRESH;
    m->handle[i].closed = 0;
    return &m->handle[i];
}

static void modelClose(void *ctx, void *handle)
{
    MODEL *m = ctx;
    MH *h = handle;
    if (!h || h->closed)
        return;
    h->closed = 1;
    if (m->closeCount < (unsigned)(sizeof m->closeKind / sizeof m->closeKind[0]))
        m->closeKind[m->closeCount++] = h->kind;
}

static void modelSleep(void *ctx, unsigned long ms)
{
    MODEL *m = ctx;
    m->lastSleep = ms;
    ++m->sleepCount;
}

static int modelControl(void *ctx, void *handle, unsigned long code, const void *in, unsigned long inLength,
                        void *out, unsigned long outCapacity, unsigned long *outLength)
{
    MODEL *m = ctx;
    MH *h = handle;
    unsigned log = m->logCount++;

    (void)inLength;
    m->logCode[log] = code;
    m->logHandle[log] = handle;
    m->logEpoch[log] = 0;
    *outLength = 0;
    if (m->failControl)
        return 0;
    if (m->noHold && (code == WKN_WPA_HOLDING || code == WKN_WPA_RESUME))
        return 0;                        /* an unknown control fails the call */

    switch (code) {
    case WKN_WPA_LIST: {
        WKN_WPA_LIST_REPLY r;
        unsigned i, n = 0;
        memset(&r, 0, sizeof r);
        r.Reply.Result = WKN_WPA_OK;
        r.Level = WKN_WPA_LEVEL;
        r.Total = m->adapterTotal;
        for (i = 0; i < m->adapterCount; ++i) {
            if (outCapacity < sizeof r + (n + 1) * sizeof(WKN_WPA_ADAPTER))
                break;
            memcpy((unsigned char *)out + sizeof r + n * sizeof(WKN_WPA_ADAPTER), &m->adapters[i], sizeof(WKN_WPA_ADAPTER));
            ++n;
        }
        r.Count = n + m->countExtra;
        memcpy(out, &r, sizeof r);
        *outLength = sizeof r + n * sizeof(WKN_WPA_ADAPTER);
        return 1;
    }
    case WKN_WPA_OPEN: {
        WKN_WPA_OPEN_REQUEST req;
        WKN_WPA_OPEN_REPLY r;
        memset(&r, 0, sizeof r);
        memcpy(&req, in, sizeof req);
        if (m->openResult) {
            /* as the doors refuse an open: the common header alone */
            r.Reply.Result = m->openResult;
            memcpy(out, &r, sizeof r);
            *outLength = sizeof r.Reply;
            return 1;
        }
        m->session = 1;
        m->token = ++m->tokenCounter;
        m->epoch = 1;
        h->kind = MH_CONTROL;
        r.Reply.Result = WKN_WPA_OK;
        r.Reply.Epoch = 1;
        r.Token = m->token;
        memcpy(r.Current, m->current, 6);
        memcpy(r.Permanent, m->permanent, 6);
        memcpy(out, &r, sizeof r);
        *outLength = sizeof r;
        return 1;
    }
    case WKN_WPA_ATTACH: {
        WKN_WPA_ATTACH_REQUEST req;
        WKN_WPA_REPLY r;
        memset(&r, 0, sizeof r);
        memcpy(&req, in, sizeof req);
        if (m->attachResult) {
            r.Result = m->attachResult;
            memcpy(out, &r, sizeof r);
            *outLength = sizeof r;
            return 1;
        }
        if (req.Token != m->token) {
            r.Result = WKN_WPA_NO_SESSION;
            memcpy(out, &r, sizeof r);
            *outLength = sizeof r;
            return 1;
        }
        h->kind = MH_EVENT;
        r.Result = WKN_WPA_OK;
        r.Epoch = m->epoch;
        memcpy(out, &r, sizeof r);
        *outLength = sizeof r;
        return 1;
    }
    case WKN_WPA_QUERY:
    case WKN_WPA_SET: {
        WKN_WPA_OID_REQUEST req;
        WKN_WPA_OID_REPLY r;
        int set = (code == WKN_WPA_SET);
        unsigned long n = 0;
        memset(&r, 0, sizeof r);
        memcpy(&req, in, sizeof req);
        m->logEpoch[log] = req.Epoch;
        if (set && req.Length) {
            unsigned long c = req.Length < sizeof m->oidData ? req.Length : sizeof m->oidData;
            memcpy(m->oidData, (const unsigned char *)in + sizeof req, c);
        }
        m->oidDataLength = set ? req.Length : 0;
        if (m->resettingLeft > 0) {
            --m->resettingLeft;
            r.Reply.Result = WKN_WPA_RESETTING;
            r.Reply.Epoch = m->epoch;
            memcpy(out, &r, sizeof r);
            *outLength = m->shortReply ? sizeof r.Reply : sizeof r;
            return 1;
        }
        r.Reply.Result = m->oidResult;
        r.Reply.NdisStatus = m->oidStatus;
        r.Reply.Epoch = m->oidReplyEpoch ? m->oidReplyEpoch : m->epoch;
        r.Done = m->oidDone;
        r.Needed = m->oidNeeded;
        if (!set && m->oidDone) {
            n = m->oidDone;
            if (n > outCapacity - sizeof r)
                n = outCapacity - sizeof r;
            memcpy((unsigned char *)out + sizeof r, m->oidAnswer, n);
        }
        memcpy(out, &r, sizeof r);
        *outLength = m->shortReply ? sizeof r.Reply : sizeof r + n;
        return 1;
    }
    case WKN_WPA_SEND: {
        WKN_WPA_SEND_REQUEST req;
        WKN_WPA_SEND_REPLY r;
        unsigned long result;
        memset(&r, 0, sizeof r);
        memcpy(&req, in, sizeof req);
        m->logEpoch[log] = req.Epoch;
        if (req.Length)
            memcpy(m->sendData, (const unsigned char *)in + sizeof req, req.Length);
        m->sendDataLength = req.Length;
        result = m->sendScript[m->sendNext];
        if (m->sendNext + 1 < (unsigned)(sizeof m->sendScript / sizeof m->sendScript[0]))
            ++m->sendNext;
        r.Reply.Result = result;
        r.Reply.NdisStatus = m->sendStatus;
        r.Reply.Epoch = m->sendReplyEpoch ? m->sendReplyEpoch : m->epoch;
        r.Sequence = 1;
        memcpy(out, &r, sizeof r);
        *outLength = m->shortReply ? sizeof r.Reply : sizeof r;
        return 1;
    }
    case WKN_WPA_EPOCH: {
        WKN_WPA_REPLY r;
        memset(&r, 0, sizeof r);
        ++m->epochCalls;
        m->epoch = (m->epoch + 1) & 0xFFFFFFFFUL;
        if (!m->epoch)
            m->epoch = 1;
        r.Result = m->epochResult ? m->epochResult : WKN_WPA_OK;
        r.Epoch = m->epoch;
        memcpy(out, &r, sizeof r);
        *outLength = sizeof r;
        return 1;
    }
    case WKN_WPA_HOLDING: {
        WKN_WPA_HOLDING_REPLY r;
        memset(&r, 0, sizeof r);
        r.Reply.Result = m->holdingResult ? m->holdingResult : WKN_WPA_OK;
        if (m->holdingProbing) {
            --m->holdingProbing;
            r.Reply.Result = WKN_WPA_PROBING;
        }
        if (r.Reply.Result != WKN_WPA_OK) {
            memcpy(out, &r, sizeof r.Reply);
            *outLength = sizeof r.Reply;
            return 1;
        }
        r.Adapter = m->holdingAdapter;
        r.Generation = m->holdingGeneration;
        r.Flags = m->holdingFlags;
        memcpy(r.Current, m->current, 6);
        strcpy(r.Name, "{0A1B2C3D-4E5F-6071-8293-A4B5C6D7E8F9}");
        memcpy(out, &r, sizeof r);
        *outLength = m->holdingShort ? sizeof r - 1 : sizeof r;
        return 1;
    }
    case WKN_WPA_RESUME: {
        WKN_WPA_RESUME_REQUEST req;
        WKN_WPA_REPLY r;
        memcpy(&req, in, sizeof req);
        m->resumedWith = req.Generation;
        memset(&r, 0, sizeof r);
        r.Result = m->resumeResult ? m->resumeResult : WKN_WPA_OK;
        memcpy(out, &r, sizeof r);
        *outLength = sizeof r;
        return 1;
    }
    case WKN_WPA_BINDING: {
        WKN_WPA_BINDING_REPLY r;
        if (m->noBinding)
            return 0;
        memset(&r, 0, sizeof r);
        r.Reply.Result = m->bindingResult ? m->bindingResult : WKN_WPA_OK;
        if (m->bindingResult) {
            memcpy(out, &r, sizeof r.Reply);
            *outLength = sizeof r.Reply;
            return 1;
        }
        memcpy(r.Name, m->bindingName, sizeof r.Name);
        if (m->bindingUnterminated)
            memset(r.Name, 'A', sizeof r.Name);
        memcpy(out, &r, sizeof r);
        *outLength = sizeof r;
        return 1;
    }
    case WKN_WPA_WAIT: {
        WKN_WPA_EVENT *e;
        unsigned long n;
        if (m->eventNext >= m->eventCount) {
            WKN_WPA_EVENT none;
            memset(&none, 0, sizeof none);
            none.Reply.Result = WKN_WPA_NONE;
            none.Reply.Epoch = m->epoch;
            memcpy(out, &none, sizeof none);
            *outLength = sizeof none;
            return 1;
        }
        e = &m->events[m->eventNext];
        n = e->Length;
        if (n > outCapacity - sizeof(WKN_WPA_EVENT))
            n = outCapacity - sizeof(WKN_WPA_EVENT);
        n = n > m->waitCut ? n - m->waitCut : 0;
        memcpy(out, e, sizeof(WKN_WPA_EVENT));
        if (n)
            memcpy((unsigned char *)out + sizeof(WKN_WPA_EVENT), m->eventData[m->eventNext], n);
        *outLength = sizeof(WKN_WPA_EVENT) + n;
        ++m->eventNext;
        return 1;
    }
    default:
        return 0;
    }
}

static const WKWPA_DOOR_OPS modelOps = { modelOpen, modelControl, modelClose, modelSleep };
static void modelPause(void *ctx) { ++((MODEL *)ctx)->pauses; }

static void scriptState(MODEL *m, unsigned long state, unsigned long lostFrames, unsigned long lostStatuses)
{
    WKN_WPA_EVENT *e = &m->events[m->eventCount];
    memset(e, 0, sizeof *e);
    e->Reply.Result = WKN_WPA_OK;
    e->Reply.Epoch = m->epoch;
    e->Kind = WKN_WPA_EVENT_STATE;
    e->State = state;
    e->LostFrames = lostFrames;
    e->LostStatuses = lostStatuses;
    ++m->eventCount;
}

static void scriptFrame(MODEL *m, const unsigned char *frame, unsigned long length)
{
    WKN_WPA_EVENT *e = &m->events[m->eventCount];
    memset(e, 0, sizeof *e);
    e->Reply.Result = WKN_WPA_OK;
    e->Reply.Epoch = m->epoch;
    e->Kind = WKN_WPA_EVENT_FRAME;
    e->Length = length;
    memcpy(m->eventData[m->eventCount], frame, length);
    ++m->eventCount;
}

static void scriptStatus(MODEL *m, unsigned long status, const unsigned char *data, unsigned long length, int truncated)
{
    WKN_WPA_EVENT *e = &m->events[m->eventCount];
    memset(e, 0, sizeof *e);
    e->Reply.Result = WKN_WPA_OK;
    e->Reply.Epoch = m->epoch;
    e->Kind = WKN_WPA_EVENT_STATUS;
    e->Status = status;
    e->Length = length;
    e->Truncated = truncated ? 1 : 0;
    if (length)
        memcpy(m->eventData[m->eventCount], data, length);
    ++m->eventCount;
}

/* ------------------------------------------------------------ the tests */

static void testList(void)
{
    MODEL m;
    WKN_WPA_ADAPTER out[WKN_WPA_MAX_ADAPTERS];
    unsigned count = 0xFFFFu;

    modelReset(&m);
    m.adapters[0].Number = 2;
    m.adapters[0].Wireless = WKN_WPA_YES;
    memcpy(m.adapters[0].Permanent, m.permanent, 6);
    memcpy(m.adapters[0].Current, m.current, 6);
    memcpy(m.adapters[0].Description, "test", 5);
    m.adapters[1].Number = 5;
    m.adapters[1].Wireless = WKN_WPA_NO;
    memcpy(m.adapters[1].Permanent, m.permanent, 6);
    memcpy(m.adapters[1].Current, m.current, 6);
    m.adapterCount = 2;
    m.adapterTotal = 2;

    CHECK(WkWpaLinkList(&modelOps, &m, out, WKN_WPA_MAX_ADAPTERS, &count) == WKN_WPA_OK);
    CHECK(count == 2);
    CHECK(out[0].Number == 2 && out[0].Wireless == WKN_WPA_YES);
    CHECK(out[1].Number == 5 && out[1].Wireless == WKN_WPA_NO);
    CHECK(memcmp(out[0].Permanent, m.permanent, 6) == 0);
    CHECK(strcmp(out[0].Description, "test") == 0);
    CHECK(m.handleCount == 1 && m.closeCount == 1);
    CHECK(!strcmp(m.openKind[0], "LIST"));

    /* A Count above the records returned: only those returned are taken. */
    m.countExtra = 3;
    count = 0;
    CHECK(WkWpaLinkList(&modelOps, &m, out, WKN_WPA_MAX_ADAPTERS, &count) == WKN_WPA_OK);
    CHECK(count == 2);

    /* No door, and a failed control. */
    modelReset(&m);
    m.failOpen = 1;
    count = 0;
    CHECK(WkWpaLinkList(&modelOps, &m, out, WKN_WPA_MAX_ADAPTERS, &count) == WKN_WPA_RESOURCES);
    modelReset(&m);
    m.failControl = 1;
    CHECK(WkWpaLinkList(&modelOps, &m, out, WKN_WPA_MAX_ADAPTERS, &count) == WKN_WPA_RESOURCES);
    CHECK(m.closeCount == 1);
}

static void testOpen(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    unsigned i;
    void *openH, *attachH;

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    CHECK(link.Open && link.Token == 1 && link.Epoch == 1 && link.Adapter == 3);
    CHECK(memcmp(link.Current, m.current, 6) == 0);
    CHECK(memcmp(link.Permanent, m.permanent, 6) == 0);
    CHECK(m.handleCount == 2);
    CHECK(!strcmp(m.openKind[0], "OPEN") && !strcmp(m.openKind[1], "ATTACH"));
    openH = 0;
    attachH = 0;
    for (i = 0; i < m.logCount; ++i) {
        if (m.logCode[i] == WKN_WPA_OPEN)
            openH = m.logHandle[i];
        if (m.logCode[i] == WKN_WPA_ATTACH)
            attachH = m.logHandle[i];
    }
    CHECK(openH && attachH && openH != attachH);
    WkWpaLinkClose(&link);
    CHECK(m.closeCount == 2 && m.closeKind[0] == MH_CONTROL && m.closeKind[1] == MH_EVENT);

    /* A denied open closes its handle and answers the door's result. */
    modelReset(&m);
    m.openResult = WKN_WPA_DENIED;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_DENIED);
    CHECK(!link.Open && m.handleCount == 1 && m.closeCount == 1);
    modelReset(&m);
    m.openResult = WKN_WPA_IN_USE;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_IN_USE);
    CHECK(!link.Open && m.closeCount == 1);

    /* An attach refused closes both handles. */
    modelReset(&m);
    m.attachResult = WKN_WPA_NO_SESSION;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_NO_SESSION);
    CHECK(!link.Open && m.handleCount == 2 && m.closeCount == 2);
}

static void testOid(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    unsigned char in[8], out[8];
    unsigned long done, needed, ndisStatus;
    unsigned i;
    unsigned long setEpoch;

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.oidResult = WKN_WPA_NDIS;
    m.oidStatus = 0;
    memcpy(in, "abcdefgh", 8);
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, in, 8) == WKN_WPA_NDIS);
    CHECK(m.oidDataLength == 8 && memcmp(m.oidData, in, 8) == 0);
    setEpoch = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SET) {
            setEpoch = m.logEpoch[i];
            break;
        }
    CHECK(setEpoch == 1);

    memset(m.oidAnswer, 0x5A, 6);
    m.oidDone = 6;
    CHECK(WkWpaLinkQuery(&link, 0x0D010101UL, out, 8, &done, &needed, &ndisStatus) == WKN_WPA_NDIS);
    CHECK(done == 6 && ndisStatus == 0 && memcmp(out, m.oidAnswer, 6) == 0);

    /* The epoch kept from a reply. */
    m.oidResult = WKN_WPA_WITHDRAWN;
    m.oidReplyEpoch = 7;
    m.oidDone = 0;
    CHECK(WkWpaLinkQuery(&link, 0x0D010101UL, out, 8, &done, &needed, &ndisStatus) == WKN_WPA_WITHDRAWN);
    CHECK(link.Epoch == 7);

    WkWpaLinkClose(&link);
}

static void testReset(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    unsigned char b[4];
    unsigned i, calls;

    memset(b, 0, sizeof b);

    /* Two resetting answers, then success. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.resettingLeft = 2;
    m.oidResult = WKN_WPA_NDIS;
    m.oidStatus = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_NDIS);
    calls = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SET)
            ++calls;
    CHECK(calls == 3 && m.sleepCount == 2);

    /* Resetting every time: 25 tries, then answered. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.resettingLeft = 1000;
    m.oidResult = WKN_WPA_NDIS;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_RESETTING);
    calls = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SET)
            ++calls;
    CHECK(calls == 25 && m.sleepCount == 24);
    WkWpaLinkClose(&link);
}

static void testEpochFailures(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    unsigned char b[4];
    unsigned long done, needed, ndisStatus;
    unsigned i;
    unsigned long last;

    memset(b, 0, sizeof b);

    /* A set refused for an earlier failed send: one epoch, the answer kept,
     * the next set in the new epoch. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.oidResult = WKN_WPA_EARLIER_FAILED;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_EARLIER_FAILED);
    CHECK(m.epochCalls == 1 && link.Epoch == 2);
    m.oidResult = WKN_WPA_NDIS;
    m.oidStatus = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_NDIS);
    last = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SET)
            last = m.logEpoch[i];
    CHECK(last == 2);

    /* EPOCH_ENDED the same. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.oidResult = WKN_WPA_EPOCH_ENDED;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_EPOCH_ENDED);
    CHECK(m.epochCalls == 1 && link.Epoch == 2);
    m.oidResult = WKN_WPA_NDIS;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_NDIS);
    last = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SET)
            last = m.logEpoch[i];
    CHECK(last == 2);

    /* A failed control answers RESOURCES, not a retry. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.failControl = 1;
    CHECK(WkWpaLinkQuery(&link, 0x0D010101UL, b, 4, &done, &needed, &ndisStatus) == WKN_WPA_RESOURCES);

    WkWpaLinkClose(&link);
}

/* An adapter that returns with another current address: the link takes the
 * address the door's list now gives it, and keeps its own when the list does
 * not hold the adapter. */
static void testRefresh(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    static const unsigned char moved[6] = { 0x02, 0xA0, 0xB1, 0xC2, 0xD3, 0xE4 };

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 2) == WKN_WPA_OK);
    CHECK(memcmp(link.Current, m.current, 6) == 0);
    m.adapters[0].Number = 5;
    memcpy(m.adapters[0].Current, m.current, 6);
    m.adapters[0].Permanent[0] = 0x0A;    /* another adapter */
    /* Bound again under a new number, its permanent address the same. */
    m.adapters[1].Number = 7;
    memcpy(m.adapters[1].Permanent, m.permanent, 6);
    memcpy(m.adapters[1].Current, moved, 6);
    m.adapterCount = 2;
    m.adapterTotal = 2;
    CHECK(WkWpaLinkRefresh(&link) == WKN_WPA_OK);
    CHECK(memcmp(link.Current, moved, 6) == 0 && memcmp(link.Permanent, m.permanent, 6) == 0);
    CHECK(link.Adapter == 7);
    m.adapterCount = 1;
    m.adapterTotal = 1;
    memcpy(m.adapters[0].Current, m.current, 6);
    CHECK(WkWpaLinkRefresh(&link) == WKN_WPA_NO_ADAPTER);
    CHECK(memcmp(link.Current, moved, 6) == 0 && link.Adapter == 7);
    WkWpaLinkClose(&link);
}

/* The doors answer an early failure with the common header alone
 * (wkndwpa.c's answer): its result is read, so that a reset is still retried,
 * an epoch's end still begins a new epoch, and a send of the old epoch is
 * still sent once more. And a miniport's completion is WKN_WPA_NDIS with its
 * status, success only with NDIS_STATUS_SUCCESS. */
static void testShortReplies(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    unsigned char b[4], frame[60];
    unsigned long done, needed, ndisStatus;
    unsigned i, calls;

    memset(b, 0, sizeof b);
    memset(frame, 0xAB, sizeof frame);

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.shortReply = 1;
    m.resettingLeft = 2;
    m.oidResult = WKN_WPA_WITHDRAWN;
    CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_WITHDRAWN);
    calls = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SET)
            ++calls;
    CHECK(calls == 3 && m.sleepCount == 2);

    m.oidResult = WKN_WPA_EPOCH_ENDED;
    done = needed = 99;
    CHECK(WkWpaLinkQuery(&link, 0x0D010101UL, b, 4, &done, &needed, &ndisStatus) == WKN_WPA_EPOCH_ENDED);
    CHECK(m.epochCalls == 1 && done == 0 && needed == 0);

    m.sendScript[0] = WKN_WPA_EPOCH_ENDED;
    m.sendScript[1] = WKN_WPA_OK;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_OK);
    CHECK(m.epochCalls == 2);
    WkWpaLinkClose(&link);

    /* The answer of a completed Set and Query, read as Packet32's success. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.oidResult = WKN_WPA_NDIS;
    m.oidStatus = 0xC0010017UL;          /* NDIS_STATUS_INVALID_LENGTH */
    ndisStatus = 0;
    CHECK(WkWpaLinkSetStatus(&link, 0x0D010101UL, b, 4, &ndisStatus) == WKN_WPA_NDIS);
    CHECK(ndisStatus == 0xC0010017UL);
    CHECK(!WkWpaLinkSucceeded(WKN_WPA_NDIS, ndisStatus));
    m.oidStatus = 0;
    CHECK(WkWpaLinkSetStatus(&link, 0x0D010101UL, b, 4, &ndisStatus) == WKN_WPA_NDIS);
    CHECK(ndisStatus == 0 && WkWpaLinkSucceeded(WKN_WPA_NDIS, ndisStatus));
    CHECK(WkWpaLinkSucceeded(WKN_WPA_OK, 0));
    CHECK(!WkWpaLinkSucceeded(WKN_WPA_RESETTING, 0));
    CHECK(!WkWpaLinkSucceeded(WKN_WPA_REFUSED, 0));
    WkWpaLinkClose(&link);
}

static void testSend(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    unsigned char frame[60];
    unsigned i, sends;
    unsigned long last;

    memset(frame, 0xAB, sizeof frame);
    frame[12] = 0x88;
    frame[13] = 0x8E;

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.sendScript[0] = WKN_WPA_OK;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_OK);
    CHECK(m.sendDataLength == sizeof frame && memcmp(m.sendData, frame, sizeof frame) == 0);
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SEND)
            CHECK(m.logEpoch[i] == 1);

    /* EPOCH_ENDED: one epoch, then sent once more in the new epoch. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.sendScript[0] = WKN_WPA_EPOCH_ENDED;
    m.sendScript[1] = WKN_WPA_OK;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_OK);
    CHECK(m.epochCalls == 1);
    sends = 0;
    last = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SEND) {
            ++sends;
            last = m.logEpoch[i];
        }
    CHECK(sends == 2 && last == 2);

    /* EPOCH_ENDED twice: resent once only. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.sendScript[0] = WKN_WPA_EPOCH_ENDED;
    m.sendScript[1] = WKN_WPA_EPOCH_ENDED;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_EPOCH_ENDED);
    sends = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SEND)
            ++sends;
    CHECK(sends == 2 && m.epochCalls == 1);

    /* EPOCH_ENDED and the Epoch control refused: not sent again. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.sendScript[0] = WKN_WPA_EPOCH_ENDED;
    m.sendScript[1] = WKN_WPA_OK;
    m.epochResult = WKN_WPA_RESETTING;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_RESETTING);
    sends = 0;
    for (i = 0; i < m.logCount; ++i)
        if (m.logCode[i] == WKN_WPA_SEND)
            ++sends;
    CHECK(sends == 1);

    /* RESETTING on a send: retried after 200 ms, the reply's epoch kept. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    m.sendScript[0] = WKN_WPA_RESETTING;
    m.sendScript[1] = WKN_WPA_OK;
    m.sendReplyEpoch = 7;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_OK);
    CHECK(m.sleepCount == 1 && m.lastSleep == 200 && link.Epoch == 7);

    /* A frame over the largest is refused before the door. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);
    sends = m.logCount;
    CHECK(WkWpaLinkSend(&link, frame, WKN_WPA_MAX_FRAME + 1) == WKN_WPA_BAD_REQUEST);
    CHECK(m.logCount == sends);

    WkWpaLinkClose(&link);
}

static void testWait(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    WKN_WPA_EVENT ev;
    unsigned char data[WKN_WPA_MAX_FRAME];
    unsigned char frame[16];

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 0) == WKN_WPA_OK);

    memset(frame, 0xCC, sizeof frame);
    frame[12] = 0x88;
    frame[13] = 0x8E;
    scriptFrame(&m, frame, sizeof frame);
    scriptStatus(&m, WKWPA_STATUS_MEDIA_SPECIFIC, (const unsigned char *)"xyz", 3, 0);
    scriptState(&m, WKN_WPA_STATE_ASSOC_LOST, 1, 0);

    CHECK(WkWpaLinkWait(&link, &ev, data, sizeof data) == WKN_WPA_OK);
    CHECK(ev.Kind == WKN_WPA_EVENT_FRAME && ev.Length == 16);
    CHECK(data[12] == 0x88 && data[13] == 0x8E && data[15] == 0xCC);

    CHECK(WkWpaLinkWait(&link, &ev, data, sizeof data) == WKN_WPA_OK);
    CHECK(ev.Kind == WKN_WPA_EVENT_STATUS && ev.Status == WKWPA_STATUS_MEDIA_SPECIFIC);
    CHECK(ev.Length == 3 && !ev.Truncated && memcmp(data, "xyz", 3) == 0);

    CHECK(WkWpaLinkWait(&link, &ev, data, sizeof data) == WKN_WPA_OK);
    CHECK(ev.Kind == WKN_WPA_EVENT_STATE && ev.State == WKN_WPA_STATE_ASSOC_LOST && ev.LostFrames == 1);

    CHECK(WkWpaLinkWait(&link, &ev, data, sizeof data) == WKN_WPA_NONE);

    /* A payload over the caller's capacity, or not all returned: not given,
     * the caller's buffer untouched past its capacity. */
    scriptFrame(&m, frame, sizeof frame);
    memset(data, 0x5A, sizeof data);
    CHECK(WkWpaLinkWait(&link, &ev, data, 8) == WKN_WPA_RESOURCES);
    CHECK(ev.Kind == 0 && ev.Length == 0 && data[0] == 0x5A && data[8] == 0x5A);
    scriptFrame(&m, frame, sizeof frame);
    m.waitCut = 4;
    CHECK(WkWpaLinkWait(&link, &ev, data, sizeof data) == WKN_WPA_RESOURCES);
    CHECK(ev.Kind == 0 && ev.Length == 0);
    m.waitCut = 0;

    WkWpaLinkClose(&link);
}

static void testActions(void)
{
    WKN_WPA_EVENT e;

    memset(&e, 0, sizeof e);
    e.Kind = WKN_WPA_EVENT_FRAME;
    CHECK(WkWpaLinkActions(&e) == WKWPA_ACT_FRAME);

    e.Kind = WKN_WPA_EVENT_STATUS;
    e.Status = WKWPA_STATUS_MEDIA_SPECIFIC;
    CHECK(WkWpaLinkActions(&e) == WKWPA_ACT_MEDIA_SPECIFIC);
    e.Status = WKWPA_STATUS_MEDIA_CONNECT;
    CHECK(WkWpaLinkActions(&e) == WKWPA_ACT_CONNECT);
    e.Status = WKWPA_STATUS_MEDIA_DISCONNECT;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.Status = 0x40010099UL;
    CHECK(WkWpaLinkActions(&e) == WKWPA_ACT_NONE);

    e.Kind = WKN_WPA_EVENT_STATE;
    e.Status = 0;
    e.LostFrames = 0;
    e.LostStatuses = 0;

    e.State = WKN_WPA_STATE_WITHDRAWN;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL));
    e.State = WKN_WPA_STATE_RETURNED;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_ARRIVAL));
    e.State = WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_CONNECTED;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_ARRIVAL));
    e.State = WKN_WPA_STATE_MEDIA_CHANGED | WKN_WPA_STATE_CONNECTED | WKN_WPA_STATE_RESET_ENDED;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.State = WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.State = WKN_WPA_STATE_RESET_BEGUN;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.State = WKN_WPA_STATE_RESET_ENDED;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.State = WKN_WPA_STATE_RESET_FAILED;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));

    e.State = 0;
    e.LostFrames = 2;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.LostFrames = 0;
    e.LostStatuses = 3;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    e.LostStatuses = 0;

    e.State = WKN_WPA_STATE_MEDIA_CHANGED | WKN_WPA_STATE_CONNECTED;
    CHECK(WkWpaLinkActions(&e) == WKWPA_ACT_CONNECT);
    e.State = WKN_WPA_STATE_MEDIA_CHANGED;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));

    /* A withdrawal as the door latches it: WITHDRAWN and ASSOC_LOST combine. */
    e.State = WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL | WKWPA_ACT_DISCONNECT));
    /* A return as the door latches it. */
    e.State = WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_ARRIVAL | WKWPA_ACT_DISCONNECT));
    /* A withdrawal and a return between two waits: the removal, then the arrival. */
    e.State = WKN_WPA_STATE_WAS_WITHDRAWN | WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL | WKWPA_ACT_ARRIVAL |
                                   WKWPA_ACT_DISCONNECT));
    /* A withdrawal as the door reports it, WAS_WITHDRAWN with it: one removal. */
    e.State = WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_WAS_WITHDRAWN | WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL | WKWPA_ACT_DISCONNECT));
    /* A return, then a withdrawal again, between two waits: withdrawn now,
     * so the removal alone. */
    e.State = WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_WITHDRAWN | WKN_WPA_STATE_WAS_WITHDRAWN |
              WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL | WKWPA_ACT_DISCONNECT));
    e.State = WKN_WPA_STATE_RETURNED | WKN_WPA_STATE_WITHDRAWN;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_REMOVAL));
    /* A reset begun and ended between two waits. */
    e.State = WKN_WPA_STATE_RESET_BEGUN | WKN_WPA_STATE_RESET_ENDED | WKN_WPA_STATE_ASSOC_LOST;
    CHECK(WkWpaLinkActions(&e) == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
}

static void eloop(void)
{
    MODEL m;
    WKWPA_LINK link;
    memset(&link, 0, sizeof link);
    WKN_WPA_EVENT ev;
    unsigned char data[WKN_WPA_MAX_FRAME];
    unsigned long result;
    unsigned long epochs;
    int nConnect = 0, nDisconnect = 0, nRemoval = 0, nArrival = 0;

    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    epochs = m.epochCalls;

    scriptState(&m, WKN_WPA_STATE_ASSOC_LOST, 0, 0);                                   /* a loss */
    scriptState(&m, WKN_WPA_STATE_RESET_BEGUN | WKN_WPA_STATE_RESET_ENDED, 0, 0);     /* a reset */
    scriptState(&m, WKN_WPA_STATE_WITHDRAWN, 0, 0);                                   /* a withdrawal */
    scriptState(&m, WKN_WPA_STATE_RETURNED, 0, 0);                                    /* a return */
    scriptState(&m, WKN_WPA_STATE_MEDIA_CHANGED | WKN_WPA_STATE_CONNECTED, 0, 0);     /* a connect */

    for (;;) {
        unsigned long actions;
        result = WkWpaLinkWait(&link, &ev, data, sizeof data);
        if (result == WKN_WPA_NONE || result == WKN_WPA_ENDED)
            break;
        if (result != WKN_WPA_OK)
            continue;
        actions = WkWpaLinkActions(&ev);
        if (actions & WKWPA_ACT_NEW_EPOCH)
            WkWpaLinkEpoch(&link);
        if (actions & WKWPA_ACT_REMOVAL)
            ++nRemoval;
        if (actions & WKWPA_ACT_DISCONNECT)
            ++nDisconnect;
        if (actions & WKWPA_ACT_ARRIVAL)
            ++nArrival;
        if (actions & WKWPA_ACT_CONNECT)
            ++nConnect;
    }

    CHECK(m.epochCalls - epochs == 4);       /* the loss, reset, withdrawal and return */
    CHECK(nDisconnect == 2);                 /* the loss and the reset */
    CHECK(nRemoval == 1);
    CHECK(nArrival == 1);
    CHECK(nConnect == 1);                    /* the connect, with no new epoch */

    WkWpaLinkClose(&link);
    CHECK(m.closeCount == 2 && m.closeKind[0] == MH_CONTROL && m.closeKind[1] == MH_EVENT);
}

/* The ownership gate (record 0036, section 3.11): asked before the door is
 * taken and before every Set and Send, never before a Query; a refusal
 * fences the link, after which no Set or Send reaches the door, whatever the
 * gate says; a withdrawn link refuses writes without asking or fencing. */
static int gateAnswer, gateCalls, gateAllow = -1;
static int gate(void *ctx)
{
    (void)ctx;
    ++gateCalls;
    return gateAnswer && (gateAllow < 0 || gateCalls <= gateAllow);
}
static unsigned countCode(const MODEL *m, unsigned long code)
{
    unsigned i, n = 0;
    for (i = 0; i < m->logCount; ++i)
        if (m->logCode[i] == code)
            ++n;
    return n;
}
static void testGate(void)
{
    static MODEL m;
    static WKWPA_LINK link;
    unsigned char data[4] = { 1, 2, 3, 4 }, answer[8];
    unsigned char frame[60];
    unsigned long done = 0;

    /* Refused before the door is taken: no handle opened at all. */
    modelReset(&m);
    memset(&link, 0, sizeof link);
    link.Gate = gate;
    gateAnswer = 0; gateCalls = 0;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_REFUSED);
    /* asked right before the OPEN control: its handle closed, no OPEN sent */
    CHECK(m.handleCount == 1 && m.closeCount == 1 && countCode(&m, WKN_WPA_OPEN) == 0);
    CHECK(!link.Open && link.Fenced && gateCalls == 1);
    CHECK(link.Gate == gate);

    /* Allowed: open, a Set and a Send reach the door, each asking first. */
    modelReset(&m);
    gateAnswer = 1; gateCalls = 0;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    CHECK(!link.Fenced && gateCalls == 1);
    m.oidResult = WKN_WPA_OK;
    CHECK(WkWpaLinkSet(&link, 0x0D010118UL, data, 4) == WKN_WPA_OK);
    CHECK(gateCalls == 2 && countCode(&m, WKN_WPA_SET) == 1);
    memset(frame, 0, sizeof frame);
    frame[12] = 0x88; frame[13] = 0x8E;
    m.sendScript[0] = WKN_WPA_OK;
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_OK);
    CHECK(gateCalls == 3 && countCode(&m, WKN_WPA_SEND) == 1);
    /* A Query does not ask. */
    CHECK(WkWpaLinkQuery(&link, 0x0D010102UL, answer, sizeof answer, &done, 0, 0) == WKN_WPA_OK);
    CHECK(gateCalls == 3);

    /* Ownership lost: the Set is refused and never reaches the door. */
    gateAnswer = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D01011DUL, data, 4) == WKN_WPA_REFUSED);
    CHECK(link.Fenced && countCode(&m, WKN_WPA_SET) == 1);
    /* Fenced for good: the gate allowing again changes nothing. */
    gateAnswer = 1; gateCalls = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D010115UL, data, 4) == WKN_WPA_REFUSED);
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_REFUSED);
    CHECK(gateCalls == 0 && countCode(&m, WKN_WPA_SET) == 1 && countCode(&m, WKN_WPA_SEND) == 1);
    /* The teardown's query, the epoch and the close still pass. */
    CHECK(WkWpaLinkQuery(&link, 0x0D010102UL, answer, sizeof answer, &done, 0, 0) == WKN_WPA_OK);
    CHECK(WkWpaLinkEpoch(&link) == WKN_WPA_OK);
    WkWpaLinkClose(&link);
    CHECK(m.closeCount == 2);

    /* A reset retried: each retry of a Set asks again, and a refusal midway
     * ends it with nothing more sent. */
    modelReset(&m);
    gateAnswer = 1;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    m.resettingLeft = 2;
    m.oidResult = WKN_WPA_OK;
    gateCalls = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D010118UL, data, 4) == WKN_WPA_OK);
    CHECK(gateCalls == 3 && countCode(&m, WKN_WPA_SET) == 3);
    m.resettingLeft = 5;
    gateCalls = 0;
    gateAllow = 1;                               /* the gate refuses on its second asking */
    CHECK(WkWpaLinkSet(&link, 0x0D010118UL, data, 4) == WKN_WPA_REFUSED);
    CHECK(gateCalls == 2 && countCode(&m, WKN_WPA_SET) == 4 && link.Fenced);
    gateAllow = -1;
    WkWpaLinkClose(&link);

    /* A withdrawn link: writes refused, the gate not asked, not fenced. */
    modelReset(&m);
    gateAnswer = 1;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    link.Withdrawn = 1;
    gateCalls = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D010118UL, data, 4) == WKN_WPA_REFUSED);
    CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_REFUSED);
    CHECK(gateCalls == 0 && !link.Fenced && countCode(&m, WKN_WPA_SET) == 0 && countCode(&m, WKN_WPA_SEND) == 0);
    link.Withdrawn = 0;
    CHECK(WkWpaLinkSet(&link, 0x0D010118UL, data, 4) == WKN_WPA_OK && gateCalls == 1);
    WkWpaLinkClose(&link);

    /* An explicit fence. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    WkWpaLinkFence(&link);
    CHECK(WkWpaLinkSet(&link, 0x0D010118UL, data, 4) == WKN_WPA_REFUSED && countCode(&m, WKN_WPA_SET) == 0);
    WkWpaLinkClose(&link);
    /* Opened again: a fresh session starts unfenced. */
    modelReset(&m);
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK && !link.Fenced);
    WkWpaLinkClose(&link);
}

/* BINDING on a fresh handle, closed on every path. */
static void testBinding(void)
{
    static MODEL m;
    char name[WKN_WPA_NAME];
    modelReset(&m);
    strcpy(m.bindingName, "{0A1B2C3D-4E5F-6071-8293-A4B5C6D7E8F9}");
    CHECK(WkWpaLinkBinding(&modelOps, &m, 4, name) == WKN_WPA_OK);
    CHECK(!strcmp(name, "{0A1B2C3D-4E5F-6071-8293-A4B5C6D7E8F9}"));
    CHECK(m.handleCount == 1 && m.closeCount == 1 && !strcmp(m.openKind[0], "LIST"));
    modelReset(&m);
    m.bindingResult = WKN_WPA_NO_ADAPTER;
    CHECK(WkWpaLinkBinding(&modelOps, &m, 4, name) == WKN_WPA_NO_ADAPTER && !name[0] && m.closeCount == 1);
    modelReset(&m);
    m.bindingResult = WKN_WPA_REFUSED;
    CHECK(WkWpaLinkBinding(&modelOps, &m, 4, name) == WKN_WPA_REFUSED && !name[0]);
    modelReset(&m);
    m.noBinding = 1;
    CHECK(WkWpaLinkBinding(&modelOps, &m, 4, name) == WKN_WPA_RESOURCES && !name[0] && m.closeCount == 1);
    modelReset(&m);
    m.bindingUnterminated = 1;
    CHECK(WkWpaLinkBinding(&modelOps, &m, 4, name) == WKN_WPA_REFUSED && !name[0]);
    modelReset(&m);
    m.failOpen = 1;
    CHECK(WkWpaLinkBinding(&modelOps, &m, 4, name) == WKN_WPA_RESOURCES && !name[0]);
}

/* HOLDING and RESUME on the control handle. */
static void testHolding(void)
{
    static MODEL m;
    static WKWPA_LINK link;
    WKN_WPA_HOLDING_REPLY h;
    modelReset(&m);
    memset(&link, 0, sizeof link);
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_RESOURCES);           /* no session */
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK && link.Binding == 0);
    m.holdingGeneration = 9; m.holdingAdapter = 3;
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_OK);
    CHECK(h.Generation == 9 && h.Adapter == 3 && !strcmp(h.Name, "{0A1B2C3D-4E5F-6071-8293-A4B5C6D7E8F9}"));
    CHECK(m.logHandle[m.logCount - 1] == link.Control);
    m.holdingGeneration = 0;
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_RESOURCES && h.Generation == 0);
    m.holdingGeneration = 9; m.holdingShort = 1;
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_RESOURCES);
    m.holdingShort = 0; m.holdingResult = WKN_WPA_WITHDRAWN;
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_WITHDRAWN);
    m.resumeResult = WKN_WPA_WITHDRAWN;
    CHECK(WkWpaLinkResume(&link, 9) == WKN_WPA_WITHDRAWN && link.Binding == 0 && m.resumedWith == 9);
    m.resumeResult = 0;
    CHECK(WkWpaLinkResume(&link, 11) == WKN_WPA_OK && link.Binding == 11);
    m.failControl = 1;
    CHECK(WkWpaLinkResume(&link, 12) == WKN_WPA_RESOURCES && link.Binding == 11);
    m.failControl = 0;
    /* PROBING asked again, Pause between the tries, up to the bound */
    link.Pause = modelPause;
    m.holdingResult = 0; m.holdingProbing = 3; m.pauses = 0;
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_OK && h.Generation == 9 && m.pauses == 3);
    m.holdingProbing = 1000; m.pauses = 0;
    CHECK(WkWpaLinkHolding(&link, &h) == WKN_WPA_PROBING && h.Generation == 0);
    CHECK(m.pauses == WKWPA_HOLDING_TRIES - 1 && m.holdingProbing == 1000 - WKWPA_HOLDING_TRIES);
    m.holdingProbing = 0;
    /* the open's hold: kept only on the adapter opened and not given back */
    link.Binding = 0;
    m.holdingAdapter = 4;
    CHECK(WkWpaLinkTakeHold(&link, 3) == WKN_WPA_NO_ADAPTER && link.Binding == 0);
    m.holdingAdapter = 3; m.holdingFlags = WKN_WPA_HOLDING_HELD;
    CHECK(WkWpaLinkTakeHold(&link, 3) == WKN_WPA_NO_ADAPTER && link.Binding == 0);
    m.holdingFlags = 0; m.holdingResult = WKN_WPA_WITHDRAWN;
    CHECK(WkWpaLinkTakeHold(&link, 3) == WKN_WPA_WITHDRAWN && link.Binding == 0);
    m.holdingResult = 0;
    CHECK(WkWpaLinkTakeHold(&link, 3) == WKN_WPA_OK && link.Binding == 9);
    WkWpaLinkClose(&link);

    /* A door of 2000 without HOLDING and RESUME: the session it opens
     * serves sets and frames as before (the XP family's hold not asked
     * there), and a hold asked of it fails. */
    modelReset(&m);
    memset(&link, 0, sizeof link);
    m.noHold = 1;
    CHECK(WkWpaLinkOpen(&link, &modelOps, &m, 3) == WKN_WPA_OK);
    CHECK(countCode(&m, WKN_WPA_HOLDING) == 0 && countCode(&m, WKN_WPA_RESUME) == 0);
    {
        unsigned char frame[60], b[4] = { 0, 0, 0, 0 };
        memset(frame, 0xAB, sizeof frame);
        frame[12] = 0x88; frame[13] = 0x8E;
        m.oidResult = WKN_WPA_NDIS;
        CHECK(WkWpaLinkSet(&link, 0x0D010101UL, b, 4) == WKN_WPA_NDIS);
        m.sendScript[0] = WKN_WPA_OK;
        CHECK(WkWpaLinkSend(&link, frame, sizeof frame) == WKN_WPA_OK);
    }
    CHECK(WkWpaLinkTakeHold(&link, 3) == WKN_WPA_RESOURCES);
    WkWpaLinkClose(&link);
}

int main(void)
{
    testGate();
    testHolding();
    testBinding();
    testList();
    testOpen();
    testOid();
    testReset();
    testEpochFailures();
    testSend();
    testShortReplies();
    testRefresh();
    testWait();
    testActions();
    eloop();
    printf("wpaport: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
