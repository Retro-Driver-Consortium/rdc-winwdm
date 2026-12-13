/* Host tests of the NDIS 6 layer's glue to the Native 802.11 face, its
 * pure part (src/ndis/wkn6wglue.c; design record 0115, section 5): the
 * upper NDIS 5.1 OIDs, the pump, the status intake and the upward
 * indications, and the frame calls, on a simulated image.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ndis/wkn6wglue.h"
#include "../ndis/wknwpa.h"
#include "../ndis/ndispure.h"
#include "../wpa/port/wkwpadr.h"

#include "wifi_fixture.h"

/* The 9x door outlasts the face's held SSID set (record 0036, section 3.3;
 * record 0115, section 3.4): a build where it would not fails here. */
typedef char WkDoorOutlastsHold[WKN_WPA_VXD_SET_TIMEOUT_MS > WK6W_HOLD_MS ? 1 : -1];

static char fixtureSsid1[4];
static char fixtureSsid2[5];
static char fixtureSsid3[8];
static char fixtureSsid4[4];

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#ifdef WKN6_TRACE
#include "../ndis/wkn6sys.h"

static char traceLog[32768];
static size_t traceLength;
static int captureTrace;
static WKNW_U32 traceTick;

ULONG WkN6SysTraceTickMs(void)
{
    return traceTick;
}

void WkN6SysTrace(const char *message)
{
    size_t length;
    if (!captureTrace) return;
    length = strlen(message);
    CHECK(length < sizeof traceLog - traceLength);
    if (length >= sizeof traceLog - traceLength) return;
    memcpy(traceLog + traceLength, message, length + 1);
    traceLength += length;
}

void WkN6SysTraceValue(const char *label, ULONG value)
{
    char hex[9];
    snprintf(hex, sizeof hex, "%08lx", value & 0xFFFFFFFFul);
    WkN6SysTrace(label);
    WkN6SysTrace(hex);
}
#endif

static const WKNW_U8 Own[6] = { 0x00, 0x0E, 0x8E, 0x11, 0x22, 0x33 };
static const WKNW_U8 Ap[6] = { 0x02, 0x76, 0x12, 0x00, 0x00, 0x01 };
static const WKNW_U8 Peer[6] = { 0x52, 0x54, 0x00, 0x12, 0x35, 0x02 };

static WKNW_U32 rd32(const WKNW_U8 *p) { return (WKNW_U32)(p[0] | (p[1] << 8) | (p[2] << 16) | ((WKNW_U32)p[3] << 24)); }
static WKNW_U32 rd16(const WKNW_U8 *p) { return (WKNW_U32)(p[0] | (p[1] << 8)); }
static void wr16(WKNW_U8 *p, WKNW_U32 v) { p[0] = (WKNW_U8)v; p[1] = (WKNW_U8)(v >> 8); }
static void wr32(WKNW_U8 *p, WKNW_U32 v) { wr16(p, v); wr16(p + 2, v >> 16); }

static WK6_WIFI *W;
static WKNW_U32 Issued[256];
static unsigned IssuedCount;

/* Run the pump to quiet, completing each request with the given status
 * (an ENUM_BSS_LIST gets *bss, *bssLength copied in). */
static const WKNW_U8 *BssAnswer;
static WKNW_U32 BssAnswerLength;
static WKNW_U32 ResetStatus;                /* the reset confirm's ndisStatus */

/* The reset's DOT11_STATUS_INDICATION, as an image writes it into the
 * method's buffer: DOT11_STATUS_RESET_CONFIRM (4) and its status. */
static WKNW_U32 resetConfirm(WKNW_U32 embedded)
{
    wr32(W->Pump.Data, 4);
    wr32(W->Pump.Data + 4, embedded);
    return 8;
}

static void pump(WKNW_U32 status)
{
    int kind, ready, guard = 0;
    for (;;) {
        WKNW_U32 written = 0;
        /* the layer schedules on Wk6wPumpReady: it must say what PumpNext gives */
        ready = Wk6wPumpReady(W);
        kind = Wk6wPumpNext(W);
        CHECK(ready == (kind != WK6W_PUMP_NONE));
        if (kind == WK6W_PUMP_NONE || guard++ >= 200) break;
        CHECK(!Wk6wPumpReady(W) && Wk6wPumpNext(W) == WK6W_PUMP_NONE);
        if (IssuedCount < 256) Issued[IssuedCount++] = W->Pump.Oid;
#ifdef WKN6_TRACE
        Wk6wTracePumpIssue(W);
#endif
        if (kind == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST)
            written = resetConfirm(ResetStatus);
        if (kind == WK6W_PUMP_BSS) {
            CHECK(W->Pump.Type == WKNW_REQ_METHOD && W->Pump.OutLength == WK6W_BSS_CACHE);
            CHECK(W->Pump.Length == 3 && !W->BssWork[0] && !W->BssWork[1] && !W->BssWork[2]);
            if (BssAnswer) {
                memcpy(W->BssWork, BssAnswer, BssAnswerLength);
                written = BssAnswerLength;
            }
        }
#ifdef WKN6_TRACE
        Wk6wTracePumpComplete(W, status);
#endif
        Wk6wPumpDone(W, status, written);
    }
    CHECK(guard < 200);
}

static int issued(WKNW_U32 oid)
{
    unsigned i;
    for (i = 0; i < IssuedCount; i++) if (Issued[i] == oid) return 1;
    return 0;
}

static WKNW_U32 upper(WKNW_U32 oid, int set, WKNW_U8 *b, WKNW_U32 length, WKNW_U32 *done,
    WKNW_U32 *needed, int *result, WK6W_REQUEST *f)
{
    WKNW_U32 status = 0xDEADu;
    int kick;
    *result = Wk6wUpper(W, oid, set, b, length, done, needed, &status, f, &kick);
    return status;
}

static WKNW_U32 q32(WKNW_U32 oid, WKNW_U32 *value)
{
    WKNW_U8 b[4];
    WKNW_U32 done, needed, st;
    int r;
    WK6W_REQUEST f;
    st = upper(oid, 0, b, 4, &done, &needed, &r, &f);
    CHECK(r == WK6W_ANSWERED);
    *value = st == WKNW_SUCCESS ? rd32(b) : 0xFFFFFFFFu;
    return st;
}

static WKNW_U32 s32(WKNW_U32 oid, WKNW_U32 value)
{
    WKNW_U8 b[4];
    WKNW_U32 done, needed;
    int r;
    WK6W_REQUEST f;
    wr32(b, value);
    return upper(oid, 1, b, 4, &done, &needed, &r, &f);
}

static int nextInd(WKNW_U32 *code)
{
    static WK6W_INDICATION ind;
    if (!Wk6wIndication(W, &ind)) return 0;
    *code = ind.Code;
    return 1;
}

static void fresh(void)
{
    static const WKNW_U32 pairs[][2] = {
        { 1, 0 }, { 1, 0x101 }, { 2, 0x101 }, { 7, 4 }, { 4, 2 }, { 7, 4 }, { 6, 4 }, { 99, 4 }
    };
    if (!W) W = malloc(sizeof *W);
    Wk6wInit(W, Own, 8, pairs, sizeof pairs / sizeof pairs[0]);
    IssuedCount = 0;
    BssAnswer = NULL;
    BssAnswerLength = 0;
    ResetStatus = WKNW_SUCCESS;
}

static void seedList(void);

static void bringUp(void)
{
    WKNW_U32 code;
    Wk6wBringUp(W);
    CHECK(!nextInd(&code));            /* starting disconnected says nothing */
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && !Wk6wFailed(W));
    IssuedCount = 0;
    seedList();
}

static size_t bssEntry(WKNW_U8 *e, const WKNW_U8 *bssid, WKNW_U32 freq, int rssi, WKNW_U32 cap,
    const WKNW_U8 *ies, WKNW_U32 iesLength)
{
    memset(e, 0, 64);
    wr32(e + 4, freq);
    memcpy(e + 16, bssid, 6);
    wr32(e + 24, 1);
    wr32(e + 28, (WKNW_U32)rssi);
    wr16(e + 38, 100);
    wr16(e + 56, cap);
    wr32(e + 60, iesLength);
    memcpy(e + 64, ies, iesLength);
    return 64 + iesLength;
}

static WKNW_U8 BssArray[512];
static const WKNW_U8 EmptyBss[12] = { 0x80, 1, 16 };

static WKNW_U32 makeBss(void)
{
    WKNW_U8 ies[] = { 0, 7, 0, 0, 0, 0, 0, 0, 0, 1, 4, 0x82, 0x84, 0x8B, 0x96, 3, 1, 6 };
    size_t n = 12;
    memcpy(ies + 2, fixtureSsid3, 7);
    memset(BssArray, 0, 12);
    BssArray[0] = 0x80; BssArray[1] = 1; wr16(BssArray + 2, 16);
    n += bssEntry(BssArray + n, Ap, 2437, -45, 0x0411, ies, sizeof ies);
    wr32(BssArray + 4, (WKNW_U32)(n - 12));
    wr32(BssArray + 8, (WKNW_U32)(n - 12));
    return (WKNW_U32)n;
}

/* A list as the face's first scan would have read it, holding the networks
 * the tests connect to (the selected SSID, abc, xyz): an SSID is connected only once
 * it is in a list read (record 0115, section 3.4). The first scan stays out. */
static void seedList(void)
{
    static const char *const names[] = { fixtureSsid3, fixtureSsid1, fixtureSsid4 };
    WKNW_U8 list[400], ies[40];
    size_t n = 12, k, len;
    memset(list, 0, 12);
    list[0] = 0x80; list[1] = 1; wr16(list + 2, 16);
    for (k = 0; k < 3; k++) {
        len = strlen(names[k]);
        ies[0] = 0;
        ies[1] = (WKNW_U8)len;
        memcpy(ies + 2, names[k], len);
        n += bssEntry(list + n, Ap, 2437, -45, 0x0411, ies, (WKNW_U32)(len + 2));
    }
    wr32(list + 4, (WKNW_U32)(n - 12));
    wr32(list + 8, (WKNW_U32)(n - 12));
    memcpy(W->Bss, list, n);
    W->BssLength = (WKNW_U32)n;
}

static void status(WKNW_U32 code, const WKNW_U8 *b, WKNW_U32 length)
{
    Wk6wStatus(W, code, b, length);
}

static void statusOk(WKNW_U32 code)
{
    WKNW_U8 b[8];
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; wr16(b + 2, 8);
    status(code, b, sizeof b);
}

/* NDIS_STATUS_DOT11_SCAN_CONFIRM's buffer is the scan's NDIS_STATUS */
static void scanConfirm(WKNW_U32 st)
{
    WKNW_U8 b[4];
    wr32(b, st);
    status(WKNW_STATUS_SCAN_CONFIRM, b, sizeof b);
}

static WKNW_U8 AssocParams[160];

static WKNW_U32 makeAssoc(void)
{
    /* request body at 88: capability, listen interval, then IEs; response
     * at 120: capability, status, AID, then IEs */
    WKNW_U8 req[] = { 0x11, 0x04, 0x0A, 0x00, 0, 7, 0, 0, 0, 0, 0, 0, 0, 48, 2, 1, 0 };
    static const WKNW_U8 resp[] = { 0x11, 0x04, 0x00, 0x00, 0x01, 0xC0, 1, 1, 0x82 };
    memcpy(req + 2, fixtureSsid3, 7);
    memset(AssocParams, 0, sizeof AssocParams);
    AssocParams[0] = 0x80; AssocParams[1] = 2; wr16(AssocParams + 2, 88);
    memcpy(AssocParams + 4, Ap, 6);
    wr32(AssocParams + 12, 0);
    wr32(AssocParams + 20, 88);
    wr32(AssocParams + 24, sizeof req);
    memcpy(AssocParams + 88, req, sizeof req);
    wr32(AssocParams + 28, 120);
    wr32(AssocParams + 32, sizeof resp);
    memcpy(AssocParams + 120, resp, sizeof resp);
    {
        /* AuthAlgo at 52, UnicastCipher at 56: those the connect enabled */
        WKNW_U32 ids[3];
        if (WkNwAuthAlgorithms(W->Ctl.Latch.Auth, ids)) wr32(AssocParams + 52, ids[0]);
        if (WkNwUnicastCiphers(W->Ctl.Latch.Encryption, ids)) wr32(AssocParams + 56, ids[0]);
        wr32(AssocParams + 60, rd32(AssocParams + 56));     /* the group cipher the same */
    }
    /* one encapsulation entry at 136 (uEncapTableSize its 4 bytes):
     * EtherType 8137h, in network order, to RFC 1042 */
    wr32(AssocParams + 80, 136);
    wr32(AssocParams + 84, 4);
    AssocParams[136] = 0x81;
    AssocParams[137] = 0x37;
    wr16(AssocParams + 138, WKNW_ENCAP_RFC_1042);
    return 140;
}

static void connectWithGroup(WKNW_U32 group)
{
    WKNW_U8 ssid[36];
    WKNW_U32 done, needed, code;
    int r;
    WK6W_REQUEST f;
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    /* held while its connect runs (Wireless Zero Configuration's 2 seconds
     * start at its completion) */
    CHECK(r == WK6W_HOLD && done == 36 && !Wk6wHeldReady(W));
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && W->Ctl.State == WKNW_CONNECTING);
    CHECK(!Wk6wHeldReady(W));
    statusOk(WKNW_STATUS_CONNECTION_START);
    code = makeAssoc();
    if (group != WKNW_DOT11_CIPHER_NONE) wr32(AssocParams + 60, group);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, code);
    /* ready once connected, the media connect queued first */
    CHECK(Wk6wHeldReady(W) && W->IndCount == 1 && W->Ind[0].Code == WK6W_STATUS_MEDIA_CONNECT);
    Wk6wHeldDrop(W);
    CHECK(!Wk6wHeldReady(W));
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_CONNECT);
    CHECK(!nextInd(&code));
    BssAnswer = BssArray;
    BssAnswerLength = makeBss();
    pump(WKNW_SUCCESS);                         /* the BSS list refresh after the connect */
    CHECK(issued(WKNW_OID_DOT11_ENUM_BSS_LIST));
}

static void connect(void)
{
    connectWithGroup(WKNW_DOT11_CIPHER_NONE);
}

static void testBringUp(void)
{
    WKNW_U32 v, code, cachedLength;
    fresh();
    Wk6wBringUp(W);
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_CURRENT_OPERATION_MODE && Issued[1] == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(W->Ctl.State == WKNW_IDLE);
    CHECK(q32(WK6W_OID_GEN_MEDIA_CONNECT_STATUS, &v) == WKNW_SUCCESS && v == WK6W_MEDIA_DISCONNECTED);
    CHECK(q32(WK6W_OID_GEN_PHYSICAL_MEDIUM, &v) == WKNW_SUCCESS && v == WK6W_PHYSICAL_WIRELESS_LAN);
    CHECK(q32(WK6W_OID_802_11_BSSID, &v) == WKNW_ADAPTER_NOT_READY);
    CHECK(q32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, &v) == WKNW_SUCCESS && v == WKNW_INFRA_BSS);
    CHECK(q32(WK6W_OID_802_11_AUTHENTICATION_MODE, &v) == WKNW_SUCCESS && v == WKNW_AUTH_OPEN);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_NONE);
    CHECK(!nextInd(&code));
    seedList();
    cachedLength = W->BssLength;
    scanConfirm(WKNW_SUCCESS);
    CHECK(W->BssRefresh && Wk6wPumpReady(W));
    Wk6wBringUp(W);
    CHECK(!W->BssRefresh && W->BssLength == cachedLength);
    /* the reset's method output: at least a DOT11_STATUS_INDICATION */
    fresh();
    Wk6wBringUp(W);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(W->Pump.Type == WKNW_REQ_METHOD && W->Pump.Length == 12 && W->Pump.OutLength >= 8);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_NONE);  /* one out at a time */
    /* a refused reset fails the initialize */
    Wk6wPumpDone(W, WKNW_NOT_SUPPORTED, 0);
    CHECK(Wk6wFailed(W) && Wk6wPumpNext(W) == WK6W_PUMP_NONE);
    /* a refused default does not */
    fresh();
    Wk6wBringUp(W);
    Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, resetConfirm(WKNW_SUCCESS));
    pump(WKNW_NOT_SUPPORTED);
    CHECK(!Wk6wFailed(W) && W->Ctl.State == WKNW_IDLE);
    /* the reset's own status is its confirm's: a request that succeeds with
     * a failure inside, a confirm longer than the buffer or of another
     * status type fails the initialize, with the confirm's status where
     * there is one */
    {
        static const WKNW_U32 written[4] = { 8, 13, 8, 12 };
        static const WKNW_U32 type[4] = { 4, 4, 1, 4 };
        static const WKNW_U32 expect[4] = { 0xC000009Au, WKNW_INVALID_LENGTH, WKNW_INVALID_DATA, 0xC000009Au };
        unsigned k;
        for (k = 0; k < 4; k++) {
            fresh();
            Wk6wBringUp(W);
            Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
            CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
            resetConfirm(0xC000009Au);
            wr32(W->Pump.Data, type[k]);
            CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, written[k]) == expect[k]);
            CHECK(Wk6wFailed(W) && W->Ctl.State == WKNW_DOWN && Wk6wPumpNext(W) == WK6W_PUMP_NONE);
        }
        /* a confirm of success: up */
        fresh();
        Wk6wBringUp(W);
        Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
        Wk6wPumpNext(W);
        CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, resetConfirm(WKNW_SUCCESS)) == WKNW_SUCCESS && !Wk6wFailed(W));
        /* no confirm in the buffer (the request's own reset type still at 0)
         * and fewer than 8 bytes written, as the RTL8821CU's image on XP:
         * the request's success stands */
        for (k = 0; k < 8; k += 7) {
            fresh();
            Wk6wBringUp(W);
            Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
            Wk6wPumpNext(W);
            CHECK(rd32(W->Pump.Data) == 3);
            CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, k) == WKNW_SUCCESS && !Wk6wFailed(W));
        }
        /* a confirm in the buffer with BytesWritten left 0 (an image that
         * sets BytesRead only): its status decides */
        fresh();
        Wk6wBringUp(W);
        Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
        Wk6wPumpNext(W);
        resetConfirm(0xC000009Au);
        CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, 0) == 0xC000009Au && Wk6wFailed(W));
        /* nothing written but the reset type changed to one no confirm
         * has: not the request's own buffer, so not taken as no confirm */
        for (k = 0; k < 8; k += 7) {
            fresh();
            Wk6wBringUp(W);
            Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
            Wk6wPumpNext(W);
            wr32(W->Pump.Data, 7);
            CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, k) == WKNW_INVALID_DATA && Wk6wFailed(W));
        }
        /* and its failure stands too */
        fresh();
        Wk6wBringUp(W);
        Wk6wPumpNext(W); Wk6wPumpDone(W, WKNW_SUCCESS, 0);
        Wk6wPumpNext(W);
        CHECK(Wk6wPumpDone(W, WKNW_NOT_SUPPORTED, 0) == WKNW_NOT_SUPPORTED && Wk6wFailed(W));
    }
}

static void testScanAndList(void)
{
    WKNW_U8 o[1024], scan[4] = { 0 };
    WKNW_U32 done, needed, st, n;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    W->BssLength = 0;
    scanConfirm(WKNW_FAILURE);                      /* the face's first scan ends with no list */
    /* no list read yet: zero entries */
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 4 && rd32(o) == 0);
    st = upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, scan, 4, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_ANSWERED);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
    /* no refresh before the scan's end */
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_NONE);
    n = makeBss();
    BssAnswer = BssArray;
    BssAnswerLength = n;
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 2 && Issued[1] == WKNW_OID_DOT11_ENUM_BSS_LIST);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(o) == 1 && memcmp(o + 8, Ap, 6) == 0 && rd32(o + 4 + 12) == 7);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, o, 20, &done, &needed, &r, &f);
    CHECK(st == WKNW_BUFFER_TOO_SHORT && needed > 20);
    /* a short answer still keeps what fits; a broken one keeps the old list */
    wr32(BssArray + 4, 4000);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(o) == 1);
    /* reading the list while idle asks for a scan of the face's own, which
     * goes when it is due (testOwnScans) */
    CHECK(!W->ScanOut && W->ScanWanted && !Wk6wPumpReady(W));
    CHECK(Wk6wClock(W, W->Now + 60000));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
    /* a confirmed scan's list is read before another scan: an upper scan
     * then is coalesced, and a scan already queued waits behind the read */
    n = makeBss();
    scanConfirm(WKNW_SUCCESS);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, scan, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(!W->Ctl.Count && !W->ScanOut);
    CHECK(WkNwCtlScan(&W->Ctl) == 1 && Wk6wPumpReady(W));
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS && W->Ctl.Count == 1);
    memcpy(W->BssWork, BssArray, n);
    Wk6wPumpDone(W, WKNW_SUCCESS, n);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_SCAN_REQUEST);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    scanConfirm(WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS);
    memcpy(W->BssWork, BssArray, n);
    Wk6wPumpDone(W, WK6W_STATUS_BUFFER_OVERFLOW, n);
    CHECK(W->BssLength == n);
    /* a failed scan keeps the list and reads nothing; it is not out any more */
    W->ScanOut = 1;
    IssuedCount = 0;
    scanConfirm(WKNW_FAILURE);
    CHECK(!W->ScanOut && !W->BssRefresh && Wk6wPumpNext(W) == WK6W_PUMP_NONE && W->BssLength == n);
    /* an overflow that wrote nothing at the whole cache (the bound) keeps
     * the list and is not asked again at the same size */
    scanConfirm(WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS && W->Pump.OutLength == WK6W_BSS_CACHE);
    Wk6wPumpDone(W, WK6W_STATUS_BUFFER_OVERFLOW, 0);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_NONE && W->BssLength == n);
    /* the next successful scan reads the list again */
    scanConfirm(WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS);
    memcpy(W->BssWork, BssArray, n);
    Wk6wPumpDone(W, WKNW_SUCCESS, n);
    CHECK(W->BssLength == n && Wk6wPumpNext(W) == WK6W_PUMP_NONE);
}

/* The face's own scans (an XP driver's habit), paced (record 0115, section
 * 3.7): one when INIT is reached; then one asked for by an idle read of
 * the list or an upper scan, at most one a minute and only after a few
 * quiet seconds since the latest ask; a connect takes the ask's place; a
 * refused request or a confirm ends one out; a confirm that never comes is
 * settled by a reset while idle. */
static void testOwnScans(void)
{
    WKNW_U8 o[64];
    WKNW_U32 done, needed, v = 0;
    int r, i;
    WK6W_REQUEST f;
    fresh();
    Wk6wClock(W, 1000);
    Wk6wBringUp(W);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanOut && W->ScanAt == 1000);
    IssuedCount = 0;
    for (i = 0; i < 6; i++) upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 0 && !W->ScanWanted);          /* one out at a time */
    BssAnswer = BssArray;
    BssAnswerLength = makeBss();
    scanConfirm(WKNW_SUCCESS);
    CHECK(!W->ScanOut);
    pump(WKNW_SUCCESS);                                 /* the list is read */
    CHECK(issued(WKNW_OID_DOT11_ENUM_BSS_LIST) && W->BssLength);
    /* an idle read asks; nothing goes before a minute since the last scan */
    IssuedCount = 0;
    Wk6wClock(W, 20000);
    upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(W->ScanWanted && W->ScanWantAt == 20000);
    Wk6wClock(W, 25000);                                /* another read asks only: no restart */
    upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(W->ScanWantAt == 20000);
    CHECK(!Wk6wClock(W, 30000) && !Wk6wClock(W, 60999));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 0);
    /* an upper scan asks again: its quiet seconds start anew */
    Wk6wClock(W, 40000);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->ScanWantAt == 40000 && !Wk6wClock(W, 45999) && !Wk6wClock(W, 46000));
    CHECK(Wk6wClock(W, 61000));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST && W->ScanOut && !W->ScanWanted);
    pump(WKNW_FAILURE);
    /* a refused request: not out any more (the pump completed it above) */
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    /* a connect asked for meanwhile takes the ask's place */
    Wk6wClock(W, 140000);
    upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f);
    CHECK(W->ScanWanted);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f);
    }
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->ScanWanted);
    CHECK(!Wk6wClock(W, 150000));
    /* not while connecting: an ask waits for IDLE or CONNECTED */
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f);
    CHECK(W->ScanWanted && !Wk6wClock(W, 160000) && W->Ctl.State == WKNW_CONNECTING);
    {
        WKNW_U8 b[8];
        memset(b, 0, sizeof b);
        b[0] = 0x80; b[1] = 1; wr16(b + 2, 8);
        wr32(b + 4, 1);
        status(WKNW_STATUS_CONNECTION_COMPLETION, b, sizeof b);
    }
    /* failed: settled by a reset, after which the first list's scan goes;
     * the completion owes a list read, which goes first, and the scan
     * follows it in the same drain with no clock call, though the last
     * scan went a second ago */
    CHECK(W->Ctl.State == WKNW_BRINGUP && W->BssRefresh);
    W->ScanEver = 1;
    W->ScanAt = W->Now - 1000;
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && issued(WKNW_OID_DOT11_RESET_REQUEST) && issued(WKNW_OID_DOT11_ENUM_BSS_LIST));
    CHECK(IssuedCount && Issued[IssuedCount - 1] == WKNW_OID_DOT11_SCAN_REQUEST && W->ScanOut && W->ScanSent);
    CHECK(!W->ScanWanted && !W->ScanFirst && W->ScanAt == 160000);
    /* a confirm that never comes: settled by a reset while idle, after
     * which the first list's scan goes again */
    CHECK(!Wk6wClock(W, 160000 + 119999));
    IssuedCount = 0;
    CHECK(Wk6wClock(W, 160000 + 120000) && W->Ctl.State == WKNW_BRINGUP && !W->ScanOut);
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_RESET_REQUEST && W->Ctl.State == WKNW_IDLE);
    CHECK(Issued[IssuedCount - 1] == WKNW_OID_DOT11_SCAN_REQUEST && W->ScanOut);
    /* in OP a lost confirm stays the face's (no scan, no request) until a
     * confirm, a reset or the return to IDLE; then idle, the reset */
    pump(WKNW_SUCCESS);
    W->Ctl.State = WKNW_CONNECTED;
    W->ScanOut = 1;
    W->ScanAt = W->Now;
    IssuedCount = 0;
    {
        WKNW_U32 v0 = 0;
        upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v0, 4, &done, &needed, &r, &f);
    }
    CHECK(!Wk6wClock(W, W->Now + 300000) && W->ScanOut && W->Ctl.State == WKNW_CONNECTED);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 0);
    W->Ctl.State = WKNW_IDLE;
    CHECK(Wk6wClock(W, W->Now + 1) && W->Ctl.State == WKNW_BRINGUP && !W->ScanOut);
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_RESET_REQUEST && W->ScanOut);
    /* the confirm's wait starts when the scan goes, not when it was queued */
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    W->Now += 200000;
    W->ScanWanted = 1;
    W->ScanWantAt = 0;
    W->ScanAt = 0;
    W->Ctl.Count = 0;
    CHECK(WkNwCtlScan(&W->Ctl));
    W->ScanOut = 1;
    W->Now += 1000;
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_SCAN_REQUEST && W->ScanAt == W->Now);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(!Wk6wClock(W, W->Now + 119999) && W->ScanOut);
    /* a scan queued but not yet sent: no confirm wait counts */
    pump(WKNW_SUCCESS);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    W->Ctl.State = WKNW_IDLE;
    W->BssRefresh = 0;
    W->ScanOut = 0;
    W->ScanEver = 0;
    W->ScanWanted = 1;
    W->ScanWantAt = W->Now - 10000;
    CHECK(Wk6wClock(W, W->Now) && W->ScanOut && !W->ScanSent);
    CHECK(!Wk6wClock(W, W->Now + 500000) && W->ScanOut && W->Ctl.State == WKNW_IDLE);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanSent);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    /* a bring-up drops a scan still out and an ask, and scans again at INIT */
    W->ScanWanted = 1;
    IssuedCount = 0;
    Wk6wBringUp(W);
    CHECK(!W->ScanOut && !W->ScanWanted);
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanOut);
}

static void testConnectOpen(void)
{
    WKNW_U8 o[256];
    WKNW_U32 done, needed, st, v, code;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    CHECK(q32(WK6W_OID_GEN_MEDIA_CONNECT_STATUS, &v) == WKNW_SUCCESS && v == WK6W_MEDIA_CONNECTED);
    st = upper(WK6W_OID_802_11_BSSID, 0, o, 6, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 6 && memcmp(o, Ap, 6) == 0);
    st = upper(WK6W_OID_802_11_SSID, 0, o, 36, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(o) == 7 && memcmp(o + 4, fixtureSsid3, 7) == 0);
    CHECK(q32(WK6W_OID_802_11_RSSI, &v) == WKNW_SUCCESS && (int)v == -45);
    CHECK(q32(WK6W_OID_802_11_NETWORK_TYPE_IN_USE, &v) == WKNW_SUCCESS && v == 1);
    W->Ctl.Latch.Infrastructure = WKNW_INFRA_AUTO;
    CHECK(q32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, &v) == WKNW_SUCCESS && v == WKNW_INFRA_BSS);
    W->Ctl.Latch.Infrastructure = WKNW_INFRA_BSS;
    st = upper(WK6W_OID_802_11_CONFIGURATION, 0, o, 32, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(o) == 32 && rd32(o + 12) == 2437000);
    st = upper(WK6W_OID_802_11_SUPPORTED_RATES, 0, o, 8, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 8 && o[0] == 0x82);
    st = upper(WK6W_OID_802_11_SUPPORTED_RATES, 0, o, 16, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 16);
    /* association information from the completion's bodies */
    st = upper(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(o) == 40 && rd32(o + 16) == 13 && o[40 + 9] == 48);
    CHECK(rd32(o + 32) == 3 && o[40 + 13] == 1);
    st = upper(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 0, o, 30, &done, &needed, &r, &f);
    CHECK(st == WKNW_BUFFER_TOO_SHORT && needed == 40 + 13 + 3);
    /* a receive context from the AP gives the RSSI */
    {
        WKNW_U8 ctx[48];
        memset(ctx, 0, sizeof ctx);
        ctx[0] = 0x80; ctx[1] = 1;
        wr32(ctx + 20, (WKNW_U32)-60);
        Wk6wNoteRssi(W, Peer, ctx, sizeof ctx);
        CHECK(q32(WK6W_OID_802_11_RSSI, &v) == WKNW_SUCCESS && (int)v == -45);
        Wk6wNoteRssi(W, Ap, ctx, 20);
        CHECK(q32(WK6W_OID_802_11_RSSI, &v) == WKNW_SUCCESS && (int)v == -45);
        Wk6wNoteRssi(W, Ap, ctx, sizeof ctx);               /* header size 0 */
        CHECK(q32(WK6W_OID_802_11_RSSI, &v) == WKNW_SUCCESS && (int)v == -45);
        wr16(ctx + 2, 48);
        Wk6wNoteRssi(W, Ap, ctx, sizeof ctx);
        CHECK(q32(WK6W_OID_802_11_RSSI, &v) == WKNW_SUCCESS && (int)v == -60);
    }
    /* the encapsulation table reached the send parameters */
    {
        WK6W_SEND p;
        Wk6wSendParameters(W, &p);
        CHECK(p.EncapCount == 1 && p.Encap[0].EtherType == 0x8137 && p.Encap[0].Type == WKNW_ENCAP_RFC_1042);
        CHECK(memcmp(p.Bssid, Ap, 6) == 0 && !p.Ibss && !p.PairwiseKey);
    }
    /* disassociate: a disconnect request and the media disconnect */
    st = upper(WK6W_OID_802_11_DISASSOCIATE, 1, o, 0, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS);
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_DISCONNECT && !nextInd(&code));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_DISCONNECT_REQUEST && W->Ctl.State == WKNW_IDLE);
    CHECK(W->EncapCount == 0);
    CHECK(q32(WK6W_OID_802_11_BSSID, &v) == WKNW_ADAPTER_NOT_READY);
    CHECK(q32(WK6W_OID_802_11_RSSI, &v) == WKNW_ADAPTER_NOT_READY);
    CHECK(q32(WK6W_OID_GEN_MEDIA_CONNECT_STATUS, &v) == WKNW_SUCCESS && v == WK6W_MEDIA_DISCONNECTED);
}

static void testWpa2Keys(void)
{
    WKNW_U8 key[64], o[64], eth[60], msdu[200], ctx[WKNW_SEND_CONTEXT_SIZE];
    WKNW_U32 done, needed, st, v;
    int r;
    WK6W_REQUEST f;
    WK6W_SEND p;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 7);   /* key absent */
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, 2) == WKNW_INVALID_DATA);
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, 8) == WKNW_INVALID_DATA);
    connect();
    /* EAPOL before the pairwise key goes exempt */
    memset(eth, 0, sizeof eth);
    memcpy(eth, Ap, 6); memcpy(eth + 6, Own, 6); eth[12] = 0x88; eth[13] = 0x8E;
    Wk6wSendParameters(W, &p);
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) == 24 + 8 + 46);
    CHECK(rd16(ctx + 4) == WKNW_EXEMPT_NO_KEY && memcmp(msdu + 4, Ap, 6) == 0);
    /* the pairwise key: forwarded as a key-mapping key */
    memset(key, 0, sizeof key);
    wr32(key, 48); wr32(key + 4, 0xC0000000u); wr32(key + 8, 16);
    memcpy(key + 12, Ap, 6);
    memset(key + 32, 0x5A, 16);
    st = upper(WK6W_OID_802_11_ADD_KEY, 1, key, 48, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    CHECK(f.Type == WKNW_REQ_SET && f.Length == 12 + 20 + 28 && f.KeyId == -1);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 7);   /* not yet set */
    /* a refusal passes through and sets nothing */
    CHECK(Wk6wForwardDone(W, &f, WKNW_INVALID_DATA, &done, &needed) == WKNW_INVALID_DATA && done == 0);
    CHECK(!W->PairwiseKey);
    CHECK(f.UpperLength == 48);
    CHECK(Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed) == WKNW_SUCCESS && done == 48);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_CCMP);
    /* EAPOL after it still goes "exempt on key-mapping key unavailable"
     * (the image encrypts it with the key it holds); any other frame has
     * no exemption */
    Wk6wSendParameters(W, &p);
    CHECK(p.PairwiseKey && Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) &&
        rd16(ctx + 4) == WKNW_EXEMPT_NO_KEY);
    eth[12] = 0x08; eth[13] = 0x00;
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && rd16(ctx + 4) == WKNW_EXEMPT_NONE);
    eth[12] = 0x88; eth[13] = 0x8E;
    /* the group key: a default key, no key id */
    wr32(key + 4, 0x80000001u);
    memset(key + 12, 0xFF, 6);
    st = upper(WK6W_OID_802_11_ADD_KEY, 1, key, 48, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && f.KeyId == -1);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(W->ExtraCount == 0);
    /* removing the pairwise key */
    memset(o, 0, sizeof o);
    wr32(o, 14); wr32(o + 4, 0x40000000u); memcpy(o + 8, Ap, 6);
    st = upper(WK6W_OID_802_11_REMOVE_KEY, 1, o, 14, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(!W->PairwiseKey);
    /* a short key is refused without a forward */
    st = upper(WK6W_OID_802_11_ADD_KEY, 1, key, 20, &done, &needed, &r, &f);
    CHECK(r == WK6W_ANSWERED && st == WKNW_INVALID_LENGTH);
    /* a new association starts without a key */
    W->PairwiseKey = 1;
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(!W->PairwiseKey);
    Wk6wSendParameters(W, &p);
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && rd16(ctx + 4) == WKNW_EXEMPT_NO_KEY);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);         /* no new association: left */
    CHECK(W->MediaStatus == WK6W_MEDIA_DISCONNECTED && W->Ctl.State == WKNW_LEAVING);
    pump(WKNW_SUCCESS);
    while (nextInd(&v)) ;
    /* a roam while associated: the new association's completion, then the
     * roam's, gives MEDIA_CONNECT again with the pairwise key gone and the
     * new BSSID, association information and encapsulation in place */
    connect();
    while (nextInd(&v)) ;
    W->PairwiseKey = 1;
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(W->Ctl.State == WKNW_ROAMING && W->MediaStatus == WK6W_MEDIA_CONNECTED);
    st = makeAssoc();
    memcpy(AssocParams + 4, Peer, 6);
    wr32(AssocParams + 24, 9);                        /* a shorter request: its IEs 5 bytes */
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, st);
    W->PairwiseKey = 1;                               /* a stale key would survive here */
    /* staged: the old association answers until the roam completes */
    CHECK(upper(WK6W_OID_802_11_BSSID, 0, o, 6, &done, &needed, &r, &f) == WKNW_SUCCESS && memcmp(o, Ap, 6) == 0);
    CHECK(upper(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 0, o, sizeof o, &done, &needed, &r, &f) == WKNW_SUCCESS &&
        rd32(o + 16) == 13);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_CONNECT && !nextInd(&v));
    CHECK(W->MediaStatus == WK6W_MEDIA_CONNECTED && !W->PairwiseKey && memcmp(W->Ctl.Bssid, Peer, 6) == 0);
    CHECK(upper(WK6W_OID_802_11_BSSID, 0, o, 6, &done, &needed, &r, &f) == WKNW_SUCCESS && memcmp(o, Peer, 6) == 0);
    CHECK(upper(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 0, o, sizeof o, &done, &needed, &r, &f) == WKNW_SUCCESS &&
        rd32(o + 16) == 5 && !W->RssiValid);
    Wk6wSendParameters(W, &p);
    CHECK(memcmp(p.Bssid, Peer, 6) == 0 && p.EncapCount == W->EncapCount);
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && rd16(ctx + 4) == WKNW_EXEMPT_NO_KEY);
    /* the old AP's disassociation inside a roam: disconnected, then connected */
    statusOk(WKNW_STATUS_ROAMING_START);
    statusOk(WKNW_STATUS_DISASSOCIATION);
    CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_DISCONNECT && W->Ctl.State == WKNW_ROAMING);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_CONNECT && W->MediaStatus == WK6W_MEDIA_CONNECTED);
    /* disassociation first, then the image's roam */
    statusOk(WKNW_STATUS_DISASSOCIATION);
    CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_DISCONNECT && W->Ctl.State == WKNW_CONNECTING);
    statusOk(WKNW_STATUS_ROAMING_START);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_CONNECT && W->Ctl.State == WKNW_CONNECTED && !nextInd(&v));
    /* a roam whose completion is too large to keep: the old association's
     * information is not published for the new one */
    {
        static WKNW_U8 big[WK6W_ASSOC_MAX + 16];
        statusOk(WKNW_STATUS_ROAMING_START);
        memset(big, 0, sizeof big);
        memcpy(big, AssocParams, makeAssoc());
        status(WKNW_STATUS_ASSOCIATION_COMPLETION, big, sizeof big);
        statusOk(WKNW_STATUS_ROAMING_COMPLETION);
        CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_CONNECT && W->Ctl.State == WKNW_CONNECTED);
        CHECK(upper(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 0, o, sizeof o, &done, &needed, &r, &f) ==
            WKNW_ADAPTER_NOT_READY && !W->EncapCount);
    }
}

static void testWep(void)
{
    WKNW_U8 wep[32], idx[4];
    WKNW_U32 done, needed, st, v, i;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 2);   /* WEP, no key */
    memset(wep, 0, sizeof wep);
    wr32(wep, 25); wr32(wep + 4, 0x80000001u); wr32(wep + 8, 13);
    memset(wep + 12, 0x31, 13);
    /* in INIT the key is latched for the connect */
    st = upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_ANSWERED && W->Ctl.Wep[1].Length && W->Ctl.WepTransmit == 1);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_WEP);
    connect();
    CHECK(issued(WKNW_OID_DOT11_CIPHER_DEFAULT_KEY) && issued(WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID));
    /* in OP it goes to the image, and its key id follows */
    wr32(wep + 4, 0x80000002u);
    st = upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && f.KeyId == 2);
    CHECK(!W->Ctl.Wep[2].Length && W->Ctl.WepTransmit == 1);   /* kept once the image takes it */
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(W->Ctl.Wep[2].Length == f.Length && W->Ctl.WepTransmit == 1);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_KEYID && W->Pump.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID);
    CHECK(W->Pump.Length == 4 && rd32(W->Pump.Data) == 2);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(W->Ctl.WepTransmit == 2);                    /* once the image took the key id */
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_NONE);
    /* a refused key id leaves the transmit key as it was; a burst of
     * replacements owes only the latest key id, once */
    wr32(wep + 4, 0x80000003u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f) == WKNW_SUCCESS);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_KEYID && rd32(W->Pump.Data) == 3);
    Wk6wPumpDone(W, WKNW_NOT_SUPPORTED, 0);
    CHECK(W->Ctl.WepTransmit == 2);
    for (i = 0; i < 7; i++) {
        wr32(wep + 4, 0x80000000u | (i & 3u));
        CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f) == WKNW_SUCCESS);
        Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    }
    CHECK(W->ExtraCount == 4 && W->ExtraKeyId[3] == 2);  /* 3, 0, 1, 2: each once, the latest last */
    while (Wk6wPumpNext(W) == WK6W_PUMP_KEYID) Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(W->Ctl.WepTransmit == 2 && !W->ExtraCount);
    /* a transmit WEP key through ADD_KEY names the key id too */
    {
        WKNW_U8 key[48];
        memset(key, 0, sizeof key);
        wr32(key, 45); wr32(key + 4, 0x80000003u); wr32(key + 8, 13);
        st = upper(WK6W_OID_802_11_ADD_KEY, 1, key, 45, &done, &needed, &r, &f);
        CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.KeyId == 3);
    }
    /* remove: the latch cleared and a delete forwarded */
    wr32(idx, 1);
    st = upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
    CHECK(f.Data[18] == 1 && rd32(f.Data + 4) == 1);
    CHECK(W->Ctl.Wep[1].Length);                       /* in OP: gone once the image deletes it */
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(!W->Ctl.Wep[1].Length && W->Ctl.WepTransmit == 2);   /* key 2 (set in OP) stays the transmit key */
    {
        /* a connect queued but unsent is rebuilt without the removed key */
        WK6_WIFI *save = W;
        unsigned k, keys = 0;
        fresh();
        bringUp();
        wr32(wep + 4, 0x80000000u);
        CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_ANSWERED);
        {
            WKNW_U8 ssid[36];
            memset(ssid, 0, sizeof ssid);
            wr32(ssid, 3);
            memcpy(ssid + 4, fixtureSsid1, 3);
            CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
        }
        wr32(idx, 0);
        CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
        for (k = 0; k < W->Ctl.Count; k++)
            if (W->Ctl.Queue[(W->Ctl.Head + k) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY) keys++;
        CHECK(keys == 0 && W->Ctl.State == WKNW_CONNECTING);
        (void)save;
    }
    wr32(idx, 4);
    CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &f) == WKNW_INVALID_DATA);
    /* reload defaults: the latches go and the image is reset */
    CHECK(upper(WK6W_OID_802_11_RELOAD_DEFAULTS, 1, NULL, 0, &done, &needed, &r, &f) == WKNW_SUCCESS && done == 0);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_RESET_REQUEST && W->Ctl.State == WKNW_IDLE);
    for (i = 0; i < WKNW_WEP_KEYS; i++) CHECK(!W->Ctl.Wep[i].Length);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_NONE);
}

static void testCapabilityAndPmkid(void)
{
    WKNW_U8 o[256], p[64];
    WKNW_U32 done, needed, st, v;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    st = upper(WK6W_OID_802_11_CAPABILITY, 0, o, sizeof o, &done, &needed, &r, &f);
    /* pairs: open/none, open/WEP, shared/WEP, WPA2-PSK/CCMP, WPA2/CCMP; the
     * repeated and the unknown dropped, and TKIP unicast omitted. */
    CHECK(st == WKNW_SUCCESS && rd32(o) == 16 + 8 * 5 && done == 16 + 8 * 5);
    CHECK(rd32(o + 4) == 2 && rd32(o + 8) == 8 && rd32(o + 12) == 5);
    CHECK(rd32(o + 16) == WKNW_AUTH_OPEN && rd32(o + 20) == WKNW_ENC_NONE);
    CHECK(rd32(o + 16 + 24) == WKNW_AUTH_WPA2PSK && rd32(o + 16 + 28) == WKNW_ENC_CCMP);
    CHECK(rd32(o + 16 + 32) == WKNW_AUTH_WPA2 && rd32(o + 16 + 36) == WKNW_ENC_CCMP);
    st = upper(WK6W_OID_802_11_CAPABILITY, 0, o, 20, &done, &needed, &r, &f);
    CHECK(st == WKNW_BUFFER_TOO_SHORT && needed == 56);
    /* a cipher no pair names: not supported */
    {
        static const WKNW_U32 openOnly[][2] = { { 1, 0 } };
        Wk6wInit(W, Own, 0, openOnly, 1);
        CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
        CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 3);
        st = upper(WK6W_OID_802_11_CAPABILITY, 0, o, sizeof o, &done, &needed, &r, &f);
        CHECK(st == WKNW_SUCCESS && rd32(o + 8) == 0 && rd32(o + 12) == 1);
    }
    fresh();
    bringUp();
    /* PMKIDs: none, then two set and read back */
    st = upper(WK6W_OID_802_11_PMKID, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 8 && rd32(o) == 8 && rd32(o + 4) == 0);
    memset(p, 0, sizeof p);
    wr32(p, 8 + 44); wr32(p + 4, 2);
    memcpy(p + 8, Ap, 6); memset(p + 14, 0xA1, 16);
    memcpy(p + 30, Peer, 6); memset(p + 36, 0xB2, 16);
    st = upper(WK6W_OID_802_11_PMKID, 1, p, 52, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_PMKID_LIST);
    CHECK(f.Length == 12 + 2 * 28 && rd32(f.Data + 4) == 2 && memcmp(f.Data + 12 + 28, Peer, 6) == 0);
    CHECK(f.Data[12 + 6] == 0xA1 && rd32(f.Data + 12 + 24) == 0 && rd16(f.Data + 2) == 40);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    st = upper(WK6W_OID_802_11_PMKID, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 52 && memcmp(o, p, 52) == 0);
    wr32(p + 4, 3);
    CHECK(upper(WK6W_OID_802_11_PMKID, 1, p, 52, &done, &needed, &r, &f) == WKNW_INVALID_LENGTH);
    /* power mode: the ULONG level and back */
    st = s32(WK6W_OID_802_11_POWER_MODE, 2);
    CHECK(st == WKNW_SUCCESS);
    {
        WKNW_U8 b[4];
        wr32(b, 1);
        st = upper(WK6W_OID_802_11_POWER_MODE, 1, b, 4, &done, &needed, &r, &f);
        CHECK(r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_POWER_MGMT_REQUEST && f.Length == 4 && rd32(f.Data) == 16);
        Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
        CHECK(q32(WK6W_OID_802_11_POWER_MODE, &v) == WKNW_SUCCESS && v == 1);
    }
}

static void testIndications(void)
{
    WKNW_U8 b[64];
    WK6W_INDICATION ind;
    WKNW_U32 code;
    fresh();
    bringUp();
    connect();
    /* a TKIP MIC failure on the group key */
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; b[4] = 1; wr32(b + 8, 1); memcpy(b + 12, Ap, 6);
    status(WK6W_STATUS_TKIPMIC_FAILURE, b, 18);
    CHECK(Wk6wIndication(W, &ind) && ind.Code == WK6W_STATUS_MEDIA_SPECIFIC && ind.Length == 20);
    CHECK(rd32(ind.Data) == 0 && rd32(ind.Data + 4) == 16 && memcmp(ind.Data + 8, Ap, 6) == 0 && rd32(ind.Data + 16) == 0x0E);
    b[4] = 0;
    status(WK6W_STATUS_TKIPMIC_FAILURE, b, 18);
    CHECK(Wk6wIndication(W, &ind) && rd32(ind.Data + 16) == 0x06);
    status(WK6W_STATUS_TKIPMIC_FAILURE, b, 17);
    CHECK(!Wk6wIndication(W, &ind));
    /* a PMKID candidate list of two */
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; wr32(b + 4, 2); wr32(b + 8, 12);
    memcpy(b + 12, Ap, 6); wr32(b + 20, 1);
    memcpy(b + 24, Peer, 6); wr32(b + 32, 0);
    status(WK6W_STATUS_PMKID_CANDIDATE_LIST, b, 36);
    CHECK(Wk6wIndication(W, &ind) && ind.Code == WK6W_STATUS_MEDIA_SPECIFIC && ind.Length == 12 + 24);
    CHECK(rd32(ind.Data) == 2 && rd32(ind.Data + 4) == 1 && rd32(ind.Data + 8) == 2);
    CHECK(memcmp(ind.Data + 12, Ap, 6) == 0 && rd32(ind.Data + 20) == 1 && memcmp(ind.Data + 24, Peer, 6) == 0);
    status(WK6W_STATUS_PMKID_CANDIDATE_LIST, b, 30);          /* the list overruns */
    CHECK(!Wk6wIndication(W, &ind));
    wr32(b + 8, 0);                                           /* inside its parameters */
    status(WK6W_STATUS_PMKID_CANDIDATE_LIST, b, 36);
    CHECK(!Wk6wIndication(W, &ind));
    /* link quality is kept to itself */
    status(WK6W_STATUS_LINK_QUALITY, b, 16);
    CHECK(!nextInd(&code));
    /* the AP leaves: disconnected, and the station may roam back */
    statusOk(WKNW_STATUS_DISASSOCIATION);
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_DISCONNECT);
    statusOk(WKNW_STATUS_ASSOCIATION_START);
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);       /* without a new association: left */
    CHECK(W->Ctl.State == WKNW_LEAVING && !nextInd(&code));
    pump(WKNW_SUCCESS);
    connect();
    statusOk(WKNW_STATUS_DISASSOCIATION);
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_DISCONNECT);
    statusOk(WKNW_STATUS_ASSOCIATION_START);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_CONNECT && !nextInd(&code));
    /* radio off */
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; wr32(b + 4, 0); b[8] = 1; b[9] = 0;
    status(WKNW_STATUS_PHY_STATE_CHANGED, b, 12);
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_DISCONNECT && W->Ctl.State == WKNW_DOWN);
    /* the queue holds eight; more are dropped, not overwritten */
    {
        unsigned i;
        memset(b, 0, sizeof b);
        b[0] = 0x80; b[1] = 1; b[4] = 1;
        for (i = 0; i < WK6W_IND_QUEUE + 2; i++) status(WK6W_STATUS_TKIPMIC_FAILURE, b, 18);
        W->MediaStatus = WK6W_MEDIA_DISCONNECTED;
        W->Ctl.IndCount = 0;
        W->Ctl.Ind[W->Ctl.IndCount++] = WKNW_IND_CONNECT;
        Wk6wPumpDone(W, WKNW_SUCCESS, 0);                    /* pulls the controller's connect */
        for (i = 0; i < WK6W_IND_QUEUE - 1; i++) CHECK(Wk6wIndication(W, &ind) && ind.Code == WK6W_STATUS_MEDIA_SPECIFIC);
        CHECK(Wk6wIndication(W, &ind) && ind.Code == WK6W_STATUS_MEDIA_CONNECT);
        CHECK(!Wk6wIndication(W, &ind));
    }
}

static void testUpperEdges(void)
{
    WKNW_U8 b[64];
    WKNW_U32 done, needed, st, v, list[64];
    unsigned n, i;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    /* not the face's: the layer answers */
    CHECK(upper(0x00010103u, 0, b, 4, &done, &needed, &r, &f) == 0xDEADu && r == WK6W_NOT_OURS);
    CHECK(upper(WK6W_OID_802_3_MULTICAST_LIST, 1, b, 6, &done, &needed, &r, &f) == 0xDEADu && r == WK6W_NOT_OURS);
    /* an 802.11 OID it does not know */
    CHECK(upper(0x0D010205u, 0, b, 4, &done, &needed, &r, &f) == WK6W_INVALID_OID && r == WK6W_ANSWERED);
    CHECK(upper(0x0D010205u, 1, b, 4, &done, &needed, &r, &f) == WK6W_INVALID_OID);
    CHECK(upper(WK6W_OID_GEN_PHYSICAL_MEDIUM, 1, b, 4, &done, &needed, &r, &f) == WKNW_NOT_SUPPORTED);
    /* lengths */
    CHECK(upper(WK6W_OID_802_11_SSID, 1, b, 35, &done, &needed, &r, &f) == WKNW_INVALID_LENGTH && needed == 36);
    wr32(b, 33);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, b, 36, &done, &needed, &r, &f) == WKNW_INVALID_DATA);
    CHECK(upper(WK6W_OID_802_11_INFRASTRUCTURE_MODE, 1, b, 3, &done, &needed, &r, &f) == WKNW_INVALID_LENGTH);
    CHECK(s32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, 3) == WKNW_INVALID_DATA);
    CHECK(s32(WK6W_OID_802_11_PRIVACY_FILTER, 2) == WKNW_INVALID_DATA);
    CHECK(upper(WK6W_OID_GEN_MEDIA_CONNECT_STATUS, 0, b, 3, &done, &needed, &r, &f) == WKNW_BUFFER_TOO_SHORT && needed == 4);
    CHECK(upper(WK6W_OID_802_11_SSID, 0, NULL, 36, &done, &needed, &r, &f) == WKNW_INVALID_DATA);
    /* infrastructure only: IBSS, auto, WPA-None and TKIP unicast refused, the
     * latches unchanged (record 0115, section 3.3; question 874) */
    CHECK(s32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, WKNW_INFRA_IBSS) == WKNW_NOT_SUPPORTED);
    CHECK(s32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, WKNW_INFRA_AUTO) == WKNW_NOT_SUPPORTED);
    CHECK(q32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, &v) == WKNW_SUCCESS && v == WKNW_INFRA_BSS);
    CHECK(s32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, WKNW_INFRA_BSS) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPANONE) == WKNW_NOT_SUPPORTED);
    CHECK(q32(WK6W_OID_802_11_AUTHENTICATION_MODE, &v) == WKNW_SUCCESS && v == WKNW_AUTH_OPEN);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_TKIP) == WKNW_NOT_SUPPORTED);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_NONE);
    /* latches read back */
    CHECK(s32(WK6W_OID_802_11_PRIVACY_FILTER, 1) == WKNW_SUCCESS);
    CHECK(q32(WK6W_OID_802_11_PRIVACY_FILTER, &v) == WKNW_SUCCESS && v == 1);
    memcpy(b, Ap, 6);
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS && W->Ctl.Latch.BssidSet);
    memset(b, 0xFF, 6);
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS && !W->Ctl.Latch.BssidSet);
    CHECK(upper(WK6W_OID_802_11_TEST, 1, b, 8, &done, &needed, &r, &f) == WKNW_SUCCESS);
    /* the SSID query: the latch, else empty */
    CHECK(upper(WK6W_OID_802_11_SSID, 0, b, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && rd32(b) == 0);
    CHECK(q32(WK6W_OID_802_11_ASSOCIATION_INFORMATION, &v) == WKNW_ADAPTER_NOT_READY);
    /* the supported list */
    n = Wk6wSupportedOids(NULL, 0);
    CHECK(n == Wk6wSupportedOids(list, 64) && n >= 20);
    for (i = 0; i < n; i++) CHECK(list[i] != WK6W_OID_GEN_MEDIA_CONNECT_STATUS);
    CHECK(Wk6wSupportedOids(list, 3) == 3);
    /* a scan while connecting: answered, nothing sent (question 872) */
    fresh();
    bringUp();
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 3);
        memcpy(ssid + 4, fixtureSsid1, 3);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
        pump(WKNW_SUCCESS);
        IssuedCount = 0;
        st = upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, b, 4, &done, &needed, &r, &f);
        CHECK(st == WKNW_SUCCESS);
        pump(WKNW_SUCCESS);
        CHECK(IssuedCount == 0);
    }
    CHECK(Wk6wIsDot11Status(0x40030005u) && !Wk6wIsDot11Status(0x4001000Bu));
}

static void testFrames(void)
{
    WKNW_U8 f[128], ta[6];
    size_t w;
    WK6W_SEND p;
    WKNW_U8 eth[60], msdu[200], ctx[WKNW_SEND_CONTEXT_SIZE];
    unsigned i;
    /* an MSDU from the AP to an Ethernet frame, in place */
    memset(f, 0, sizeof f);
    f[0] = 0x08; f[1] = 0x02;
    memcpy(f + 4, Own, 6); memcpy(f + 10, Ap, 6); memcpy(f + 16, Peer, 6);
    f[24] = 0xAA; f[25] = 0xAA; f[26] = 0x03; f[30] = 0x08; f[31] = 0x06;
    for (i = 0; i < 28; i++) f[32 + i] = (WKNW_U8)i;
    CHECK(Wk6wReceive(f, 60, &w, ta) == WKNW_RX_OK && w == 14 + 28);
    CHECK(memcmp(ta, Ap, 6) == 0 && memcmp(f, Own, 6) == 0 && memcmp(f + 6, Peer, 6) == 0);
    CHECK(f[12] == 0x08 && f[13] == 0x06 && f[14] == 0 && f[14 + 27] == 27);
    f[0] = 0x08; f[1] = 0x02;
    CHECK(Wk6wReceive(f, 10, &w, ta) == WKNW_RX_SHORT && ta[0] == 0 && ta[5] == 0);
    f[0] = 0x48;                                    /* null function */
    CHECK(Wk6wReceive(f, 60, &w, ta) == WKNW_RX_NULL);
    /* IBSS refused: sends stay To DS, address 1 the BSSID */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, WKNW_INFRA_IBSS) == WKNW_NOT_SUPPORTED);
    Wk6wSendParameters(W, &p);
    CHECK(!p.Ibss);
    memset(eth, 0, sizeof eth);
    memcpy(eth, Peer, 6); memcpy(eth + 6, Own, 6); eth[12] = 0x08; eth[13] = 0x00;
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && msdu[1] == 0x01 && memcmp(msdu + 16, Peer, 6) == 0);
    CHECK(Wk6wSend(&p, eth, 10, msdu, sizeof msdu, ctx) == 0);
}

/* The encapsulation table: uEncapTableSize in bytes, whole entries only,
 * EtherTypes in network order; an override and the wildcard reach the
 * frames the face sends. */
static void testEncapTable(void)
{
    WKNW_U8 eth[60], msdu[200], ctx[WKNW_SEND_CONTEXT_SIZE];
    WK6W_SEND p;
    WKNW_U32 v, n;
    fresh();
    bringUp();
    connect();
    while (nextInd(&v)) ;
    memset(eth, 0, sizeof eth);
    memcpy(eth, Peer, 6); memcpy(eth + 6, Own, 6);
    /* the override: IPX (8137h, 802.1H by default) to RFC 1042 */
    eth[12] = 0x81; eth[13] = 0x37;
    Wk6wSendParameters(W, &p);
    CHECK(p.EncapCount == 1 && p.Encap[0].EtherType == 0x8137);
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && msdu[29] == 0x00 && msdu[30] == 0x81);
    eth[12] = 0x80; eth[13] = 0xF3;                     /* not named: the 802.1H default */
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && msdu[29] == 0xF8);
    /* a roam to an AP whose table is the wildcard, 802.1H for every EtherType */
    statusOk(WKNW_STATUS_ROAMING_START);
    n = makeAssoc();
    AssocParams[136] = 0;
    AssocParams[137] = 0;
    wr16(AssocParams + 138, WKNW_ENCAP_802_1H);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, n);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    Wk6wSendParameters(W, &p);
    CHECK(p.EncapCount == 1 && p.Encap[0].EtherType == 0);
    eth[12] = 0x08; eth[13] = 0x00;
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && msdu[29] == 0xF8 && msdu[30] == 0x08);
    /* two entries, the wildcard first: the named one still wins for IPX */
    statusOk(WKNW_STATUS_ROAMING_START);
    n = makeAssoc();
    AssocParams[136] = 0;
    AssocParams[137] = 0;
    wr16(AssocParams + 138, WKNW_ENCAP_802_1H);
    AssocParams[140] = 0x81;
    AssocParams[141] = 0x37;
    wr16(AssocParams + 142, WKNW_ENCAP_RFC_1042);
    wr32(AssocParams + 84, 8);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, 144);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    Wk6wSendParameters(W, &p);
    CHECK(p.EncapCount == 2);
    eth[12] = 0x81; eth[13] = 0x37;
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && msdu[29] == 0x00);
    eth[12] = 0x08; eth[13] = 0x00;
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && msdu[29] == 0xF8);
    /* a size that is not whole entries, past the parameters, or huge: no table */
    statusOk(WKNW_STATUS_ROAMING_START);
    n = makeAssoc();
    wr32(AssocParams + 84, 0xFFFFFFFCu);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, n);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->EncapCount == 0);
    statusOk(WKNW_STATUS_ROAMING_START);
    n = makeAssoc();
    wr32(AssocParams + 84, 6);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, n);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->EncapCount == 0);
    statusOk(WKNW_STATUS_ROAMING_START);
    n = makeAssoc();
    wr32(AssocParams + 84, 8);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, n);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->EncapCount == 0);
}

/* The scan confirm: only a whole NDIS_STATUS of success reads the list; an
 * overflow replaces it only with whole entries; a successful empty list
 * replaces it. */
static void testScanConfirms(void)
{
    WK6W_INDICATION ind;
    WKNW_U8 b[4];
    WKNW_U32 n, entry, priorLength;
    fresh();
    bringUp();
    n = makeBss();
    CHECK(W->ScanOut && W->ScanSent);
    scanConfirm(WKNW_SUCCESS);
    CHECK(!Wk6wIndication(W, &ind));
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS && !Wk6wIndication(W, &ind));
    memcpy(W->BssWork, BssArray, n);
    Wk6wPumpDone(W, WKNW_SUCCESS, n);
    CHECK(W->BssLength == n);
    CHECK(Wk6wIndication(W, &ind) && ind.Code == WK6W_STATUS_MEDIA_SPECIFIC && ind.Length == 0);
    CHECK(!Wk6wIndication(W, &ind));

    fresh();
    bringUp();
    CHECK(W->ScanOut && W->ScanSent);
    scanConfirm(WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS && !Wk6wIndication(W, &ind));
    memcpy(W->BssWork, BssArray, n);
    priorLength = W->BssLength;
    Wk6wPumpDone(W, WKNW_FAILURE, n);
    CHECK(W->BssLength == priorLength && !Wk6wIndication(W, &ind));
    scanConfirm(WKNW_SUCCESS);                   /* no face scan is out */
    BssAnswer = BssArray;
    BssAnswerLength = n;
    pump(WKNW_SUCCESS);
    CHECK(W->BssLength == n && !Wk6wIndication(W, &ind));
    /* no buffer, and a short one: not read again, the scan not out any more */
    W->ScanOut = W->ScanSent = 1;
    status(WKNW_STATUS_SCAN_CONFIRM, NULL, 4);
    CHECK(!W->ScanOut && !W->BssRefresh && Wk6wPumpNext(W) == WK6W_PUMP_NONE);
    W->ScanOut = 1;
    wr32(b, 0);
    status(WKNW_STATUS_SCAN_CONFIRM, b, 3);
    CHECK(!W->ScanOut && !W->BssRefresh && Wk6wPumpNext(W) == WK6W_PUMP_NONE && W->BssLength == n);
    /* an overflow that wrote the header only keeps the list */
    W->ScanOut = W->ScanSent = 1;
    scanConfirm(WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS);
    memcpy(W->BssWork, BssArray, 12);
    wr32(W->BssWork + 4, 0);
    Wk6wPumpDone(W, WK6W_STATUS_BUFFER_OVERFLOW, 12);
    CHECK(W->BssLength == n && !W->BssRefreshedEver);
    /* an overflow whose second entry is cut keeps the whole first one */
    entry = n - 12;
    {
        static WKNW_U8 two[1024];
        memcpy(two, BssArray, n);
        memcpy(two + n, BssArray + 12, entry);
        wr32(two + 4, 2 * entry);
        wr32(two + 8, 2 * entry);
        W->ScanOut = W->ScanSent = 1;
        scanConfirm(WKNW_SUCCESS);
        CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS);
        memcpy(W->BssWork, two, n + entry);
        wr32(W->BssWork + 4, 2 * entry - 5);            /* the second entry's last bytes missing */
        Wk6wClock(W, 1000);
        Wk6wPumpDone(W, WK6W_STATUS_BUFFER_OVERFLOW, n + entry - 5);
        CHECK(W->BssLength == n && rd32(W->Bss + 4) == entry);
        CHECK(W->BssRefreshedEver && W->BssRefreshedAt == 1000);
    }
    /* a successful empty list replaces the list */
    scanConfirm(WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS);
    memcpy(W->BssWork, BssArray, 12);
    wr32(W->BssWork + 4, 0);
    wr32(W->BssWork + 8, 0);
    Wk6wPumpDone(W, WKNW_SUCCESS, 12);
    CHECK(W->BssLength == 12);
    {
        WKNW_U8 o[64];
        WKNW_U32 done, needed;
        int r;
        WK6W_REQUEST f;
        W->ScanOut = 1;                                 /* no scan of the face's asked here */
        CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f) == WKNW_SUCCESS &&
            done == 4 && rd32(o) == 0);
    }
    /* scans dropped unsent for a disconnect are not out any more */
    fresh();
    bringUp();
    connect();
    W->Ctl.State = WKNW_IDLE;                           /* the face scans only while idle */
    W->ScanOut = 0;                                     /* the bring-up's scan confirmed */
    CHECK(Wk6wPumpReady(W) == 0);
    {
        WKNW_U8 o[64];
        WKNW_U32 done, needed;
        int r;
        WK6W_REQUEST f;
        upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
        CHECK(W->ScanWanted && Wk6wClock(W, W->Now + 60000));
        CHECK(W->ScanOut && W->Ctl.Count == 1);
        W->Ctl.State = WKNW_CONNECTED;
        CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, o, 0, &done, &needed, &r, &f) == WKNW_SUCCESS);
        CHECK(!W->ScanOut && !W->Ctl.ScanDropped && W->Ctl.Count == 1 &&
            W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    }
}

/* The supplicant's keys against the association: a key naming the
 * broadcast address resolves only to a valid association's AP, and a key
 * request's completion counts only for the association it was made for,
 * through both roam orders. */
static WKNW_U32 addKey(WKNW_U32 index, const WKNW_U8 *bssid, WK6W_REQUEST *f)
{
    WKNW_U8 key[64];
    WKNW_U32 done, needed;
    int r;
    memset(key, 0, sizeof key);
    wr32(key, 48); wr32(key + 4, index); wr32(key + 8, 16);
    memcpy(key + 12, bssid, 6);
    memset(key + 32, 0x5A, 16);
    return upper(WK6W_OID_802_11_ADD_KEY, 1, key, 48, &done, &needed, &r, f);
}

static void testTkipGroup(void)
{
    static const WKNW_U8 Bcast[6] = { 255, 255, 255, 255, 255, 255 };
    WKNW_U8 expected[70] = {
        0x80, 1, 24, 0, 1, 0, 0, 0, 2, 0, 0, 0,          /* header, slot, TKIP */
        0, 0, 0, 0, 0, 0, 0, 0, 48, 0,                  /* BSSID, flags, length */
        1, 2, 3, 4, 5, 6, 0, 0, 16, 0, 0, 0, 16, 0, 0, 0,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
        0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,  /* station receive MIC */
        0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8   /* station transmit MIC */
    };
    WKNW_U8 key[64] = { 0 };
    WKNW_U32 done, needed, v, n;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    wr32(key, sizeof key); wr32(key + 4, 0x20000001u); wr32(key + 8, 32);
    memcpy(key + 12, Bcast, 6);
    memcpy(key + 24, expected + 22, 6);
    key[30] = 0xEE; key[31] = 0xFF;
    memcpy(key + 32, expected + 38, 32);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_NOT_SUPPORTED &&
        r == WK6W_ANSWERED);
    connectWithGroup(WKNW_DOT11_CIPHER_TKIP);
    memcpy(expected + 12, Ap, 6);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_SUCCESS &&
        r == WK6W_FORWARD && f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY &&
        f.Type == WKNW_REQ_SET && f.Length == sizeof expected && f.KeyId == -1);
    CHECK(memcmp(f.Data, expected, sizeof expected) == 0);
    CHECK(Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed) == WKNW_SUCCESS && done == sizeof key);
    CHECK(W->ExtraCount == 0 && !W->PairwiseKey);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 7);
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS && f.Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_CCMP);
    CHECK(addKey(1, Bcast, &f) != WKNW_SUCCESS);            /* CCMP group for a TKIP association */

    wr32(key + 4, 0x60000000u);                          /* TKIP pairwise */
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_NOT_SUPPORTED &&
        r == WK6W_ANSWERED);
    wr32(key + 4, 0x30000001u);                          /* authenticator */
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_NOT_SUPPORTED &&
        r == WK6W_ANSWERED);

    /* Rekey while associated, using another slot and a different counter and GTK. */
    wr32(key + 4, 0x20000002u);
    key[24] = 9; expected[22] = 9;
    key[48] = 0x71; expected[54] = 0x71;
    key[56] = 0xB1; expected[62] = 0xB1;
    expected[4] = 2;
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_SUCCESS &&
        r == WK6W_FORWARD && f.Length == sizeof expected && f.KeyId == -1);
    CHECK(memcmp(f.Data, expected, sizeof expected) == 0);
    CHECK(Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed) == WKNW_SUCCESS && done == sizeof key);

    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_NOT_SUPPORTED &&
        r == WK6W_ANSWERED);
    n = makeAssoc();
    memcpy(AssocParams + 4, Own, 6);
    wr32(AssocParams + 60, WKNW_DOT11_CIPHER_TKIP);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, n);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    memcpy(key + 12, Ap, 6);                              /* the old AP */
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) != WKNW_SUCCESS &&
        r == WK6W_ANSWERED);
    memcpy(key + 12, Own, 6);                             /* the new AP */
    memcpy(expected + 12, Own, 6);
    wr32(key + 4, 2);                                    /* bit 29 clear despite nonzero KeyRSC */
    memset(expected + 22, 0, 6);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_SUCCESS &&
        r == WK6W_FORWARD && f.Length == sizeof expected);
    CHECK(memcmp(f.Data, expected, sizeof expected) == 0);

    statusOk(WKNW_STATUS_ROAMING_START);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());  /* back to CCMP group */
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    memcpy(key + 12, Bcast, 6);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &r, &f) == WKNW_NOT_SUPPORTED &&
        r == WK6W_ANSWERED);
    CHECK(addKey(2, Bcast, &f) == WKNW_SUCCESS && f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
}

/* A pairwise key waits for the EAPOL sends still with the image (the 4-way
 * handshake's message 4 before the key that would encrypt it), at most
 * WK6W_KEY_WAIT_MS from its first ask, the clock wrapping on the way; a
 * group key, a key delete and other forwards never wait (record 0115,
 * section 3.6). */
static void testKeyWaitsForEapol(void)
{
    static const WKNW_U8 Bcast[6] = { 255, 255, 255, 255, 255, 255 };
    WK6W_REQUEST f, g;
    WKNW_U8 o[16];
    WKNW_U32 done, needed, v;
    int r;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    connect();
    /* no EAPOL send out: the key goes at once, as on XP today */
    CHECK(!W->EapolPending);
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS && f.Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    CHECK(!Wk6wKeyHold(W, &f) && !f.KeyWait && !Wk6wKeyHeld(W, &f));
    /* message 4 still with the image: the key waits for its completion */
    Wk6wEapolIssued(W);
    W->Now = 1000;
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS && !f.KeyWait);
    CHECK(Wk6wKeyHold(W, &f) && f.KeyWait && f.KeyWaitAt == 1000 && Wk6wKeyHeld(W, &f));
    W->Now = 1200;
    CHECK(Wk6wKeyHold(W, &f) && f.KeyWaitAt == 1000);   /* asked again: its time kept */
    CHECK(Wk6wEapolDone(W) && !W->EapolPending && !Wk6wKeyHeld(W, &f));
    CHECK(!Wk6wKeyHold(W, &f) && !f.KeyWait);
    CHECK(Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed) == WKNW_SUCCESS && W->PairwiseKey);
    CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_CCMP);
    /* a send the image never completes: the key goes at the limit */
    Wk6wEapolIssued(W);
    W->Now = 0xFFFFFF00u;
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS && Wk6wKeyHold(W, &f));
    W->Now = 0xFFFFFF00u + WK6W_KEY_WAIT_MS - 1;
    CHECK(Wk6wKeyHeld(W, &f) && Wk6wKeyHold(W, &f));
    W->Now++;
    CHECK(!Wk6wKeyHeld(W, &f) && !Wk6wKeyHold(W, &f) && !f.KeyWait && W->EapolPending == 1);
    /* two out: both must complete */
    Wk6wEapolIssued(W);
    W->Now = 5000;
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS && Wk6wKeyHold(W, &f));
    CHECK(!Wk6wEapolDone(W) && Wk6wKeyHeld(W, &f) && Wk6wKeyHold(W, &f));
    CHECK(Wk6wEapolDone(W) && !Wk6wKeyHold(W, &f));
    CHECK(Wk6wEapolDone(W) && !W->EapolPending);         /* never below none */
    /* with a send out, a group key, a pairwise delete and another forward go at once */
    Wk6wEapolIssued(W);
    CHECK(addKey(0x80000001u, Bcast, &g) == WKNW_SUCCESS && g.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY);
    CHECK(!Wk6wKeyHold(W, &g) && !g.KeyWait);
    memset(o, 0, sizeof o);
    wr32(o, 14); wr32(o + 4, 0x40000000u); memcpy(o + 8, Ap, 6);
    CHECK(upper(WK6W_OID_802_11_REMOVE_KEY, 1, o, 14, &done, &needed, &r, &g) == WKNW_SUCCESS &&
        r == WK6W_FORWARD && g.Oid == WKNW_OID_DOT11_CIPHER_KEY_MAPPING_KEY);
    CHECK(!Wk6wKeyHold(W, &g) && !g.KeyWait);
    g.Upper = WK6W_OID_802_11_ADD_KEY;                   /* even named as an add: bDelete set */
    CHECK(!Wk6wKeyHold(W, &g));
    v = 2;
    CHECK(upper(WK6W_OID_802_11_POWER_MODE, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &g) == WKNW_SUCCESS &&
        r == WK6W_FORWARD && !Wk6wKeyHold(W, &g));
    Wk6wEapolDone(W);
}

/* No scan of the face's goes to the image between a WPA or WPA2
 * association and its pairwise key: an ask made while connecting waits,
 * paced as usual, and goes once the key is set; an open association's
 * goes as before (record 0115, section 3.7). */
static void testNoScanInHandshake(void)
{
    WK6W_REQUEST f;
    WKNW_U32 done, needed, code;
    int open;
    for (open = 0; open < 2; open++) {
        fresh();
        bringUp();
        if (!open) {
            CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
            CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
        }
        connect();
        /* the first list's scan, out since the bring-up, confirmed and read */
        scanConfirm(WKNW_SUCCESS);
        pump(WKNW_SUCCESS);
        while (nextInd(&code)) ;
        CHECK(W->Ctl.State == WKNW_CONNECTED && !W->Ctl.ConnectOpen && !W->ScanOut);
        /* an ask left from the connect, its quiet seconds and minute past */
        W->ScanWanted = 1;
        W->ScanConnectedUpper = W->ScanFirst = 0;
        W->ScanWantAt = W->Now;
        W->ScanEver = 0;
        W->BssRefresh = 0;
        IssuedCount = 0;
        if (open) {
            CHECK(Wk6wClock(W, W->Now + 6000) && W->ScanOut);
            continue;
        }
        CHECK(!Wk6wClock(W, W->Now + 6000) && W->ScanWanted && !W->ScanOut);
        pump(WKNW_SUCCESS);
        CHECK(!issued(WKNW_OID_DOT11_SCAN_REQUEST));
        CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS);
        CHECK(Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed) == WKNW_SUCCESS && W->PairwiseKey);
        CHECK(Wk6wClock(W, W->Now + 1) && W->ScanOut);
        pump(WKNW_SUCCESS);
        CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST));
    }
}

/* EAPOL always goes "exempt on key-mapping key unavailable" (record 0115,
 * section 3.5); whether the face holds this association's pairwise key
 * (ENCRYPTION_STATUS's answer) is what the tests below follow. */
static int eapolExempt(void)
{
    WKNW_U8 eth[60], msdu[200], ctx[WKNW_SEND_CONTEXT_SIZE];
    WK6W_SEND p;
    memset(eth, 0, sizeof eth);
    memcpy(eth, W->Ctl.Bssid, 6); memcpy(eth + 6, Own, 6); eth[12] = 0x88; eth[13] = 0x8E;
    Wk6wSendParameters(W, &p);
    CHECK(Wk6wSend(&p, eth, sizeof eth, msdu, sizeof msdu, ctx) && rd16(ctx + 4) == WKNW_EXEMPT_NO_KEY);
    return !p.PairwiseKey;
}

static void testKeyAssociation(void)
{
    static const WKNW_U8 Bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }, Zero[6] = { 0 };
    WK6W_REQUEST f, old;
    WKNW_U8 o[16];
    WKNW_U32 done, needed, v, st;
    int r, order;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    /* before the first association: a broadcast pairwise key names no peer,
     * and a group key carries no address */
    CHECK(addKey(0xC0000000u, Bcast, &f) == WKNW_INVALID_DATA);
    CHECK(addKey(0x80000001u, Bcast, &f) == WKNW_SUCCESS && f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY &&
        memcmp(f.Data + 12, Zero, 6) == 0);
    memset(o, 0, sizeof o);
    wr32(o, 14); wr32(o + 4, 0x40000000u); memset(o + 8, 0xFF, 6);
    CHECK(upper(WK6W_OID_802_11_REMOVE_KEY, 1, o, 14, &done, &needed, &r, &f) == WKNW_INVALID_DATA);
    connect();
    while (nextInd(&v)) ;
    /* associated: the broadcast address is the AP */
    CHECK(addKey(0xC0000000u, Bcast, &f) == WKNW_SUCCESS && memcmp(f.Data + 12, Ap, 6) == 0);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(W->PairwiseKey && !eapolExempt());
    /* a broadcast removal while associated names the AP */
    memset(o, 0, sizeof o);
    wr32(o, 14); wr32(o + 4, 0x40000000u); memset(o + 8, 0xFF, 6);
    CHECK(upper(WK6W_OID_802_11_REMOVE_KEY, 1, o, 14, &done, &needed, &r, &old) == WKNW_SUCCESS &&
        memcmp(old.Data + 12, Ap, 6) == 0);
    /* a key request made before a roam's start, completing inside the roam */
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS);
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(!W->PairwiseKey);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(!W->PairwiseKey && eapolExempt());
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    while (nextInd(&v)) ;
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(W->PairwiseKey);
    /* a key naming the old AP, made and completed inside a roam: nothing */
    statusOk(WKNW_STATUS_ROAMING_START);
    W->PairwiseKey = 0;
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(!W->PairwiseKey && eapolExempt());
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    while (nextInd(&v)) ;
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(W->PairwiseKey);
    /* and one made before a disassociation, completing after it */
    CHECK(addKey(0xC0000000u, Ap, &f) == WKNW_SUCCESS);
    statusOk(WKNW_STATUS_DISASSOCIATION);
    W->PairwiseKey = 0;
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(!W->PairwiseKey);
    CHECK(upper(WK6W_OID_802_11_REMOVE_KEY, 1, o, 14, &done, &needed, &r, &old) == WKNW_INVALID_DATA);
    while (nextInd(&v)) ;
    /* disassociated: the old AP is not taken for the broadcast address */
    statusOk(WKNW_STATUS_DISASSOCIATION);
    CHECK(!W->PairwiseKey);
    CHECK(addKey(0xC0000000u, Bcast, &f) == WKNW_INVALID_DATA);
    /* both roam orders, a key request of the old association completing
     * after the new one is published, then the supplicant keying the new */
    for (order = 0; order < 2; order++) {
        fresh();
        bringUp();
        CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
        CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
        connect();
        while (nextInd(&v)) ;
        CHECK(addKey(0xC0000000u, Ap, &old) == WKNW_SUCCESS);     /* out at the image */
        if (order == 0) {
            /* the roam inside the association */
            statusOk(WKNW_STATUS_ROAMING_START);
        } else {
            /* the old AP's disassociation first, then the image's roam */
            statusOk(WKNW_STATUS_DISASSOCIATION);
            CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_DISCONNECT);
            statusOk(WKNW_STATUS_ROAMING_START);
        }
        /* a reassociation to the same AP: the address alone does not tell */
        status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
        statusOk(WKNW_STATUS_ROAMING_COMPLETION);
        CHECK(nextInd(&v) && v == WK6W_STATUS_MEDIA_CONNECT && !nextInd(&v));
        CHECK(W->Ctl.State == WKNW_CONNECTED && memcmp(W->Ctl.Bssid, Ap, 6) == 0 && !W->PairwiseKey);
        /* the old request completes: the new association's EAPOL stays exempt */
        st = Wk6wForwardDone(W, &old, WKNW_SUCCESS, &done, &needed);
        CHECK(st == WKNW_SUCCESS && done == 48 && !W->PairwiseKey && eapolExempt());
        CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 7);
        /* and an old removal does not undo the new key */
        CHECK(addKey(0xC0000000u, Bcast, &f) == WKNW_SUCCESS && memcmp(f.Data + 12, Ap, 6) == 0);
        memset(o, 0, sizeof o);
        wr32(o, 14); wr32(o + 4, 0x40000000u); memcpy(o + 8, Ap, 6);
        CHECK(upper(WK6W_OID_802_11_REMOVE_KEY, 1, o, 14, &done, &needed, &r, &old) == WKNW_SUCCESS);
        old.Epoch--;                                    /* made before this association */
        Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
        CHECK(W->PairwiseKey && !eapolExempt());
        Wk6wForwardDone(W, &old, WKNW_SUCCESS, &done, &needed);
        CHECK(W->PairwiseKey);
        CHECK(q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_CCMP);
        /* a key for another peer than the AP sets nothing */
        W->PairwiseKey = 0;
        CHECK(addKey(0xC0000000u, Peer, &f) == WKNW_SUCCESS);
        Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
        CHECK(!W->PairwiseKey);
    }
}

/* The supplicant's door (src/ndis/wknwpa.c, record 0036): the face's media
 * statuses go in as the layer passes them up, the supplicant takes its
 * state events, and the port's own decoding of them (WkWpaLinkActions,
 * src/wpa/port/wkwpadr.c, the actions src/wpa/port/wkwpaev.c applies) gives
 * the connect or the disconnect. The fixture stops there: what driver_ndis
 * does on a connect is upstream code, run only in the guest; the queries and
 * the key below stand for the ones it makes, through the face's own OIDs. */
static WKN_WPA_SESSION Door;

static void toDoor(void)
{
    WK6W_INDICATION ind;
    while (Wk6wIndication(W, &ind)) WkWpaStatus(&Door, ind.Code, ind.Length ? ind.Data : NULL, ind.Length);
}

static unsigned long DoorActions;

static unsigned long doorState(void)
{
    static unsigned char data[WKN_WPA_MAX_FRAME];
    WKN_WPA_EVENT e;
    DoorActions = 0;
    if (WkWpaTakeEvent(&Door, &e, data) != WKN_WPA_OK || e.Kind != WKN_WPA_EVENT_STATE) return 0;
    DoorActions = WkWpaLinkActions(&e);
    return e.State;
}

static void supplicantKeys(const WKNW_U8 *ap)
{
    WKNW_U8 o[256], key[64];
    WKNW_U32 done, needed, v;
    int r;
    WK6W_REQUEST f;
    CHECK(upper(WK6W_OID_802_11_BSSID, 0, o, 6, &done, &needed, &r, &f) == WKNW_SUCCESS && memcmp(o, ap, 6) == 0);
    CHECK(upper(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 0, o, sizeof o, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(!W->PairwiseKey && q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == 7);
    memset(key, 0, sizeof key);
    wr32(key, 48); wr32(key + 4, 0xC0000000u); wr32(key + 8, 16);
    memset(key + 12, 0xFF, 6);
    memset(key + 32, 0x5A, 16);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, 48, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(memcmp(f.Data + 12, ap, 6) == 0);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    CHECK(W->PairwiseKey && q32(WK6W_OID_802_11_ENCRYPTION_STATUS, &v) == WKNW_SUCCESS && v == WKNW_ENC_CCMP);
}

static void testOpenAuthOmitted(void)
{
    static const WKNW_U8 ap[6] = { 2, 0x49, 0x65, 0, 0, 1 };
    static const WKNW_U8 ssidIe[] = { 0, 1, 0x41 };
    static const struct {
        WKNW_U32 Auth, Unicast, Multicast;
        WKNW_U8 Revision, Length, WrongPeer, Wildcard, NonOpen, Encrypted, Accept;
    } variants[] = {
        { 0, 0, 0, 1, 195, 0, 0, 0, 0, 1 },
        { 0, 0, 0, 1, 88, 0, 0, 0, 0, 1 },
        { 0, 0, 0, 1, 87, 0, 0, 0, 0, 0 },
        { 0, 0, 0, 2, 195, 0, 0, 0, 0, 0 },
        { WKNW_DOT11_AUTH_SHARED, 0, 0, 1, 195, 0, 0, 0, 0, 0 },
        { 0, WKNW_DOT11_CIPHER_CCMP, 0, 1, 195, 0, 0, 0, 0, 0 },
        { 0, 0, WKNW_DOT11_CIPHER_CCMP, 1, 195, 0, 0, 0, 0, 0 },
        { 0, 0, 0, 1, 195, 1, 0, 0, 0, 0 },
        { 0, 0, 0, 1, 195, 0, 1, 0, 0, 0 },
        { 0, 0, 0, 1, 195, 0, 0, 1, 0, 0 },
        { 0, 0, 0, 1, 195, 0, 0, 0, 1, 0 }
    };
    WKNW_U8 assoc[195], b[36];
    WKNW_U32 done, needed, code;
    WK6W_REQUEST f;
    unsigned i;
    int r;

    for (i = 0; i < sizeof variants / sizeof variants[0]; i++) {
        WKNW_U32 entry;
        fresh();
        bringUp();
        entry = (WKNW_U32)bssEntry(W->Bss + 12, ap, 2437, -45, 0x0401, ssidIe, sizeof ssidIe);
        W->BssLength = 12 + entry;
        wr32(W->Bss + 4, entry);
        wr32(W->Bss + 8, entry);
        if (variants[i].NonOpen)
            CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
        if (variants[i].Encrypted)
            CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
        if (!variants[i].Wildcard) {
            memcpy(b, ap, sizeof ap);
            CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, sizeof ap, &done, &needed, &r, &f) == WKNW_SUCCESS);
        }
        memset(b, 0, sizeof b);
        wr32(b, sizeof ssidIe - 2);
        memcpy(b + 4, ssidIe + 2, sizeof ssidIe - 2);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, b, sizeof b, &done, &needed, &r, &f) == WKNW_SUCCESS);
        pump(WKNW_SUCCESS);
        CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && W->Ctl.ConnectOpen);
        CHECK(W->Ctl.AttemptAuth == (variants[i].NonOpen ? WKNW_AUTH_WPA2PSK : WKNW_AUTH_OPEN));
        CHECK(W->Ctl.AttemptEncryption == (variants[i].Encrypted ? WKNW_ENC_CCMP : WKNW_ENC_NONE));

        memset(assoc, 0, sizeof assoc);
        assoc[0] = 0x80;
        assoc[1] = variants[i].Revision;
        wr16(assoc + 2, 88);
        memcpy(assoc + 4, ap, sizeof ap);
        if (variants[i].WrongPeer) assoc[9] ^= 1;
        wr32(assoc + 52, variants[i].Auth);
        wr32(assoc + 56, variants[i].Unicast);
        wr32(assoc + 60, variants[i].Multicast);
        status(WKNW_STATUS_ASSOCIATION_COMPLETION, assoc, variants[i].Length);
        /* Either policy mismatch can disconnect even if auth was filled in. */
        CHECK(W->Ctl.AssocAuth == (variants[i].Accept ? WKNW_DOT11_AUTH_OPEN : variants[i].Auth));
        statusOk(WKNW_STATUS_CONNECTION_COMPLETION);

        if (!variants[i].Accept) {
            pump(WKNW_SUCCESS);
            CHECK(issued(WKNW_OID_DOT11_DISCONNECT_REQUEST));
            CHECK(!nextInd(&code) && W->MediaStatus == WK6W_MEDIA_DISCONNECTED);
            continue;
        }
        CHECK(!issued(WKNW_OID_DOT11_DISCONNECT_REQUEST) && W->Ctl.State == WKNW_CONNECTED);
        CHECK(upper(WK6W_OID_802_11_BSSID, 0, b, sizeof b, &done, &needed, &r, &f) == WKNW_SUCCESS &&
            done == sizeof ap && memcmp(b, ap, sizeof ap) == 0);
        CHECK(upper(WK6W_OID_802_11_SSID, 0, b, sizeof b, &done, &needed, &r, &f) == WKNW_SUCCESS &&
            done == sizeof b && rd32(b) == sizeof ssidIe - 2 && memcmp(b + 4, ssidIe + 2, sizeof ssidIe - 2) == 0);

        memset(&Door, 0, sizeof Door);
        WkWpaSessionBegin(&Door, 1, 0);
        toDoor();
        CHECK(doorState() & WKN_WPA_STATE_CONNECTED);
        CHECK(DoorActions == WKWPA_ACT_CONNECT && !WkWpaEventReady(&Door));
        statusOk(WKNW_STATUS_ROAMING_START);
        status(WKNW_STATUS_ASSOCIATION_COMPLETION, assoc, sizeof assoc);
        statusOk(WKNW_STATUS_ROAMING_COMPLETION);
        pump(WKNW_SUCCESS);
        CHECK(issued(WKNW_OID_DOT11_DISCONNECT_REQUEST));
        toDoor();
        CHECK(!(doorState() & WKN_WPA_STATE_CONNECTED) && (DoorActions & WKWPA_ACT_DISCONNECT));
        WkWpaSessionEnd(&Door);
    }
}

static void testDoorRoams(void)
{
    WKNW_U32 n;
    unsigned long st;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    memset(&Door, 0, sizeof Door);
    WkWpaSessionBegin(&Door, 1, 0);
    {
        WKNW_U8 ssid[36];
        WKNW_U32 done, needed;
        int r;
        WK6W_REQUEST f;
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    }
    pump(WKNW_SUCCESS);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
    toDoor();
    st = doorState();
    CHECK((st & WKN_WPA_STATE_CONNECTED) && (st & WKN_WPA_STATE_MEDIA_CHANGED) && !WkWpaEventReady(&Door));
    CHECK(DoorActions == WKWPA_ACT_CONNECT);                /* the port's connect, a fresh join */
    supplicantKeys(Ap);
    /* the roam inside the association, to the same AP (a reassociation):
     * the door says the medium changed while connected, and the new
     * association is keyed anew */
    statusOk(WKNW_STATUS_ROAMING_START);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    toDoor();
    st = doorState();
    CHECK((st & WKN_WPA_STATE_CONNECTED) && (st & WKN_WPA_STATE_MEDIA_CHANGED) && !WkWpaEventReady(&Door));
    CHECK(DoorActions == WKWPA_ACT_CONNECT);                /* the port's connect, a fresh join */
    supplicantKeys(Ap);
    /* the old AP's disassociation first, then the image's roam to another
     * AP: the door's latch folds the disconnect and the connect into one
     * state event, connected and changed, and the supplicant keys the new AP */
    statusOk(WKNW_STATUS_DISASSOCIATION);
    statusOk(WKNW_STATUS_ROAMING_START);
    n = makeAssoc();
    memcpy(AssocParams + 4, Peer, 6);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, n);
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    toDoor();
    st = doorState();
    CHECK((st & WKN_WPA_STATE_CONNECTED) && (st & WKN_WPA_STATE_MEDIA_CHANGED) && !WkWpaEventReady(&Door));
    CHECK(DoorActions == WKWPA_ACT_CONNECT);                /* the port's connect, a fresh join */
    supplicantKeys(Peer);
    /* the disassociation taken by the door on its own: disconnected */
    statusOk(WKNW_STATUS_DISASSOCIATION);
    toDoor();
    st = doorState();
    CHECK(!(st & WKN_WPA_STATE_CONNECTED) && (st & WKN_WPA_STATE_MEDIA_CHANGED));
    CHECK(DoorActions == (WKWPA_ACT_NEW_EPOCH | WKWPA_ACT_DISCONNECT));
    WkWpaSessionEnd(&Door);
}

/* The WEP keys replayed at the next connect follow what the image took:
 * a refused replacement or removal changes nothing, an add and a remove
 * completed in turn leave the slot empty and no key id owed for it. */
static void testWepLatch(void)
{
    WKNW_U8 wep[32], idx[4];
    WKNW_U32 done, needed, v, k, keys, ids;
    int r;
    WK6W_REQUEST add, rem;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    memset(wep, 0, sizeof wep);
    wr32(wep, 25); wr32(wep + 4, 0x80000000u); wr32(wep + 8, 13);
    memset(wep + 12, 0x31, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    connect();
    while (nextInd(&v)) ;
    /* a refused replacement of key 0 keeps the latched one */
    memset(wep + 12, 0x77, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(Wk6wForwardDone(W, &add, WKNW_INVALID_DATA, &done, &needed) == WKNW_INVALID_DATA);
    CHECK(W->Ctl.Wep[0].Data[22] == 0x31 && W->Ctl.WepTransmit == 0);
    /* a refused removal keeps it too */
    wr32(idx, 0);
    CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &rem) == WKNW_SUCCESS && r == WK6W_FORWARD);
    Wk6wForwardDone(W, &rem, WKNW_FAILURE, &done, &needed);
    CHECK(W->Ctl.Wep[0].Length && W->Ctl.WepTransmit == 0);
    /* a transmit key 1 added and removed, both forwarded before either
     * completes: the slot ends empty and its key id is not sent */
    wr32(wep + 4, 0x80000001u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && add.KeyId == 1);
    wr32(idx, 1);
    CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &rem) == WKNW_SUCCESS && r == WK6W_FORWARD);
    Wk6wForwardDone(W, &add, WKNW_SUCCESS, &done, &needed);
    CHECK(W->Ctl.Wep[1].Length && W->Ctl.WepTransmit == 0 && W->ExtraCount == 1);
    Wk6wForwardDone(W, &rem, WKNW_SUCCESS, &done, &needed);
    CHECK(!W->Ctl.Wep[1].Length && W->Ctl.WepTransmit == 0 && !W->ExtraCount);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_NONE);
    /* a replacement of key 0 the image took: the next connect sends it */
    wr32(wep + 4, 0x80000000u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS);
    Wk6wForwardDone(W, &add, WKNW_SUCCESS, &done, &needed);
    while (Wk6wPumpNext(W) != WK6W_PUMP_NONE) Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, idx, 0, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    for (k = keys = ids = 0; k < W->Ctl.Count; k++) {
        const WKNW_REQ *q = &W->Ctl.Queue[(W->Ctl.Head + k) % WKNW_QUEUE];
        if (q->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY) {
            keys++;
            CHECK(rd32(q->Data + 4) == 0 && q->Data[22] == 0x77 && q->Data[19] == 1);
        }
        if (q->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID) {
            ids++;
            CHECK(rd32(q->Data) == 0);
        }
    }
    CHECK(keys == 1 && ids == 1 && W->Ctl.State == WKNW_CONNECTING);
    /* a key forwarded in OP and completed after the next connect was
     * queued: that connect is rebuilt with it */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    connect();
    while (nextInd(&v)) ;
    wr32(wep + 4, 0x80000002u);
    memset(wep + 12, 0x42, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, idx, 0, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ConnectIssued);
    Wk6wForwardDone(W, &add, WKNW_SUCCESS, &done, &needed);
    for (k = keys = ids = 0; k < W->Ctl.Count; k++) {
        const WKNW_REQ *q = &W->Ctl.Queue[(W->Ctl.Head + k) % WKNW_QUEUE];
        if (q->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && rd32(q->Data + 4) == 2 && q->Data[22] == 0x42) keys++;
        if (q->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID && rd32(q->Data) == 2) ids++;
    }
    CHECK(keys == 1 && ids == 1);
    /* an SSID change (the disconnect queued: the image still in OP) then a
     * removal the image refuses: the key stays for the next connect */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    wr32(wep + 4, 0x80000000u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    connect();
    while (nextInd(&v)) continue;
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 3);
        memcpy(ssid + 4, fixtureSsid4, 3);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    CHECK(W->Ctl.State == WKNW_LEAVING);
    wr32(idx, 0);
    CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &rem) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(W->Ctl.Wep[0].Length && W->Ctl.WepTransmit == 0);
    Wk6wForwardDone(W, &rem, WKNW_FAILURE, &done, &needed);
    CHECK(W->Ctl.Wep[0].Length && W->Ctl.WepTransmit == 0);
    /* a latched key removed while a key id for it is still owed: dropped */
    fresh();
    bringUp();
    W->ExtraKeyId[0] = 3;
    W->ExtraKeyId[1] = 1;
    W->ExtraCount = 2;
    wr32(idx, 3);
    CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    CHECK(W->ExtraCount == 1 && W->ExtraKeyId[0] == 1);
    /* a transmit id asked by a key taken into a queued connect, then
     * refused by the image: the latched id stays, and a later connect
     * does not send the refused one */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    wr32(wep + 4, 0x80000000u);
    memset(wep + 12, 0x31, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    connect();
    while (nextInd(&v)) continue;
    wr32(wep + 4, 0x80000002u);
    memset(wep + 12, 0x42, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, idx, 0, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    Wk6wForwardDone(W, &add, WKNW_SUCCESS, &done, &needed);
    CHECK(W->Ctl.WepTransmitAsked == 2 && W->Ctl.WepTransmit == 0);
    {
        int guard = 0;
        while (Wk6wPumpNext(W) != WK6W_PUMP_NONE && guard++ < 64)
            Wk6wPumpDone(W, W->Pump.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID ? WKNW_INVALID_DATA : WKNW_SUCCESS, 0);
    }
    CHECK(W->Ctl.WepTransmit == 0 && W->Ctl.WepTransmitAsked == -1);
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, idx, 0, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    for (k = ids = 0; k < W->Ctl.Count; k++) {
        const WKNW_REQ *q = &W->Ctl.Queue[(W->Ctl.Head + k) % WKNW_QUEUE];
        if (q->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID) {
            ids++;
            CHECK(rd32(q->Data) == 0);
        }
    }
    CHECK(ids == 1);
    /* the same taken: it is the replayed id from then on */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    wr32(wep + 4, 0x80000000u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    connect();
    while (nextInd(&v)) continue;
    wr32(wep + 4, 0x80000002u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, idx, 0, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    Wk6wForwardDone(W, &add, WKNW_SUCCESS, &done, &needed);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.WepTransmit == 2 && W->Ctl.WepTransmitAsked == -1);
    /* a key id pulled on its own, completing after a connect was queued
     * behind it: the unsent connect is rebuilt with the id taken */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    wr32(wep + 4, 0x80000000u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    wr32(wep + 4, 1);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    CHECK(W->Ctl.WepTransmit == 0);
    W->ExtraKeyId[0] = 1;
    W->ExtraCount = 1;
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_KEYID);
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ConnectIssued);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(W->Ctl.WepTransmit == 1);
    for (k = ids = 0; k < W->Ctl.Count; k++) {
        const WKNW_REQ *q = &W->Ctl.Queue[(W->Ctl.Head + k) % WKNW_QUEUE];
        if (q->Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID) {
            ids++;
            CHECK(rd32(q->Data) == 1);
        }
    }
    CHECK(ids == 1);
    /* ADD_WEP during LEAVING goes to the image, which still holds its keys */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    wr32(wep + 4, 0x80000000u);
    memset(wep + 12, 0x31, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    connect();
    while (nextInd(&v)) continue;
    {
        WKNW_U8 ssid[36];
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 3);
        memcpy(ssid + 4, fixtureSsid4, 3);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &rem) == WKNW_SUCCESS);
    }
    CHECK(W->Ctl.State == WKNW_LEAVING);
    memset(wep + 12, 0x55, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &add) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(W->Ctl.Wep[0].Data[22] == 0x31);
    Wk6wForwardDone(W, &add, WKNW_INVALID_DATA, &done, &needed);
    CHECK(W->Ctl.Wep[0].Data[22] == 0x31 && W->Ctl.WepTransmit == 0);
}

/* A reset the image confirmed empties its PMKID cache: so does the face's
 * shadow (a recovery reset after a refused disconnect) */
static void testPmkidAfterReset(void)
{
    WKNW_U8 o[256], p[64], idx[4];
    WKNW_U32 done, needed, st, v;
    int r, guard = 0;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    while (nextInd(&v)) continue;
    memset(p, 0, sizeof p);
    wr32(p, 8 + 22); wr32(p + 4, 1);
    memcpy(p + 8, Ap, 6); memset(p + 14, 0xA1, 16);
    CHECK(upper(WK6W_OID_802_11_PMKID, 1, p, 30, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_FORWARD);
    Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
    st = upper(WK6W_OID_802_11_PMKID, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 30);
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, idx, 0, &done, &needed, &r, &f) == WKNW_SUCCESS);
    IssuedCount = 0;
    /* the disconnect refused: the controller recovers with a reset */
    while (Wk6wPumpNext(W) != WK6W_PUMP_NONE && guard++ < 64) {
        WKNW_U32 written = 0;
        if (W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST) written = resetConfirm(WKNW_SUCCESS);
        IssuedCount < 256 ? (void)(Issued[IssuedCount++] = W->Pump.Oid) : (void)0;
        Wk6wPumpDone(W, W->Pump.Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST ? WKNW_FAILURE : WKNW_SUCCESS, written);
    }
    CHECK(issued(WKNW_OID_DOT11_RESET_REQUEST) && !Wk6wFailed(W));
    st = upper(WK6W_OID_802_11_PMKID, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 8 && rd32(o + 4) == 0);
}

/* WEP keys are static: the image keeps them across roams and reconnects
 * (bStatic at 19 of DOT11_CIPHER_DEFAULT_KEY_VALUE); a WPA group key is not */
static void testStaticKeys(void)
{
    WKNW_U8 wep[32], key[64];
    WKNW_U32 done, needed, v;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    memset(wep, 0, sizeof wep);
    wr32(wep, 25); wr32(wep + 4, 0x80000000u); wr32(wep + 8, 13);
    memset(wep + 12, 0x31, 13);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_ANSWERED);
    CHECK(W->Ctl.Wep[0].Data[19] == 1 && W->Ctl.Wep[0].Data[18] == 0);
    connect();
    while (nextInd(&v)) ;
    wr32(wep + 4, 0x80000001u);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(f.Data[19] == 1 && f.Data[12] == 0 && f.Data[17] == 0);
    /* a WEP key through ADD_KEY: static, no address */
    memset(key, 0, sizeof key);
    wr32(key, 45); wr32(key + 4, 0x80000002u); wr32(key + 8, 13);
    memset(key + 12, 0xFF, 6);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, 45, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(f.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY && f.Data[19] == 1 && f.Data[12] == 0);
    /* a WEP key's removal: a delete, not static */
    wr32(wep, 1);
    CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, wep, 4, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(f.Data[18] == 1 && f.Data[19] == 0);
    /* a WPA2 group key: the association's, not static, with the AP's address */
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    connect();
    while (nextInd(&v)) ;
    memset(key, 0, sizeof key);
    wr32(key, 48); wr32(key + 4, 0x80000001u); wr32(key + 8, 16);
    memset(key + 12, 0xFF, 6);
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, 48, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_FORWARD);
    CHECK(f.Data[19] == 0 && memcmp(f.Data + 12, Ap, 6) == 0);
}

/* A connect goes whatever scan is out (its reset ends the scan, as Windows
 * 7's does), only to a network of the list last read, and a reset that
 * wrote no confirm stands only with its input unchanged (section 3.4). */
static void testConnectAvailable(void)
{
    WKNW_U8 ssid[36];
    WKNW_U32 done, needed, v;
    int r, k;
    WK6W_REQUEST f;
    fresh();
    bringUp();                                  /* the face's first scan is out */
    CHECK(W->ScanOut);
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    IssuedCount = 0;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    /* from INIT no reset leads: the connect goes with the scan out, which
     * the image ends (ExtSTA) */
    CHECK(IssuedCount == 10 && Issued[0] == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && W->Ctl.State == WKNW_CONNECTING && W->Ctl.ConnectIssued);
    /* Wireless Zero Configuration's random SSID, not in the list: nothing
     * sent, the medium disconnected; while connected the association is left */
    fresh();
    bringUp();
    BssAnswer = BssArray;
    BssAnswerLength = makeBss();
    W->BssRefresh = 1;
    pump(WKNW_SUCCESS);                         /* the list read: the selected SSID only */
    CHECK(W->BssLength == BssAnswerLength);
    while (nextInd(&v)) continue;
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 32);
    for (k = 0; k < 32; k++) ssid[4 + k] = (WKNW_U8)(k + 1);
    IssuedCount = 0;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && !W->Ctl.Count && !W->Ctl.Latch.SsidSet);
    pump(WKNW_SUCCESS);
    CHECK(!issued(WKNW_OID_DOT11_CONNECT_REQUEST) && !issued(WKNW_OID_DOT11_RESET_REQUEST));
    connect();
    while (nextInd(&v)) continue;
    CHECK(W->Ctl.State == WKNW_CONNECTED);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_LEAVING && nextInd(&v) && v == WK6W_STATUS_MEDIA_DISCONNECT);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_DISCONNECT_REQUEST && W->Ctl.State == WKNW_IDLE);
    /* before any list is read nothing is available: no reset ends the
     * face's first scan, whose confirm then reads the list; the wildcard
     * still connects */
    fresh();
    bringUp();
    W->BssLength = 0;
    IssuedCount = 0;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && !W->Ctl.Count && W->ScanOut);
    pump(WKNW_SUCCESS);
    CHECK(!issued(WKNW_OID_DOT11_CONNECT_REQUEST) && !issued(WKNW_OID_DOT11_RESET_REQUEST));
    wr32(ssid, 0);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST));
    /* the sequence's reset with no confirm written: its input unchanged
     * stands, a changed address or default-MIB flag fails it (and so the
     * connect), whatever the type */
    for (k = 0; k < 3; k++) {
        fresh();
        bringUp();
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        W->Ctl.ImageOp = 1;                     /* in OP: a reset leads */
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
        CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
        if (k == 1) W->Pump.Data[4] ^= 1;
        if (k == 2) W->Pump.Data[10] = 0;
        while (nextInd(&v)) continue;
        Wk6wPumpDone(W, WKNW_SUCCESS, 0);
        if (!k) CHECK(W->Ctl.State == WKNW_CONNECTING && W->Ctl.Count == 10);
        /* refused: still in OP, left by a disconnect */
        else CHECK(W->Ctl.State == WKNW_LEAVING && W->Ctl.Count == 1 &&
            W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
    }
}

/* An SSID set that starts a connect is held until the connect ends or
 * WK6W_HOLD_MS pass (record 0115, section 3.4): Wireless Zero
 * Configuration's 2 seconds start when the set completes. */
static void testHeldSsid(void)
{
    WKNW_U8 ssid[36], fail[8];
    WKNW_U32 done, needed, v;
    int r, k;
    WK6W_REQUEST f;

    /* the cap: the media connect came 3.4 to 6.7 seconds after the set on
     * the real RTL8821CU (record 0115, section 3.4); 15 seconds is more
     * than twice that */
    CHECK(WK6W_HOLD_MS == 15000u);
    /* the 9x door (WKNWPA.VXD) waits for a pending set longer than the
     * hold, so the supplicant's SSID set returns with the connect rather
     * than timed out (record 0036, section 3.3), as the real T2UB's
     * readings on 98 SE and ME showed it doing at 5 seconds */
    CHECK(WKN_WPA_VXD_SET_TIMEOUT_MS >= 2ul * WK6W_HOLD_MS);
    CHECK(WKN_WPA_VXD_TIMEOUT_MS < WK6W_HOLD_MS);   /* queries and sends keep the short limit */

    /* a failed connection: ready, the medium still disconnected */
    fresh();
    bringUp();
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    CHECK(Wk6wClock(W, 1000) == 0);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_HOLD && done == 36 && W->Held && W->HoldAt == 1000 && !Wk6wHeldReady(W));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && !Wk6wHeldReady(W));
    statusOk(WKNW_STATUS_CONNECTION_START);
    CHECK(!Wk6wHeldReady(W));
    memset(fail, 0, sizeof fail);
    fail[0] = 0x80; fail[1] = 1; wr16(fail + 2, 8);
    wr32(fail + 4, 1);                          /* DOT11_CONNECTION_STATUS_FAILURE */
    status(WKNW_STATUS_CONNECTION_COMPLETION, fail, sizeof fail);
    CHECK(W->Ctl.State != WKNW_CONNECTING && Wk6wHeldReady(W));
    CHECK(W->MediaStatus == WK6W_MEDIA_DISCONNECTED);
    while (nextInd(&v)) CHECK(v != WK6W_STATUS_MEDIA_CONNECT);
    Wk6wHeldDrop(W);
    CHECK(!W->Held && !Wk6wHeldReady(W));

    /* the face's scan still out at the image (the connect goes beside it,
     * which the image ends): ready only at the association, whatever the
     * scan's confirm, or else at the cap */
    for (k = 0; k < 2; k++) {
        fresh();
        bringUp();
        CHECK(W->ScanOut && W->ScanSent);
        memset(ssid, 0, sizeof ssid);
        wr32(ssid, 7);
        memcpy(ssid + 4, fixtureSsid3, 7);
        Wk6wClock(W, 5000);
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
        pump(WKNW_SUCCESS);
        CHECK(W->Ctl.ConnectIssued && W->ScanOut && !Wk6wHeldReady(W));
        Wk6wClock(W, 5000 + WK6W_HOLD_MS - 1);
        CHECK(!Wk6wHeldReady(W));
        if (k == 1) {
            Wk6wClock(W, 5000 + WK6W_HOLD_MS);  /* no completion: the cap */
            CHECK(Wk6wHeldReady(W) && W->Ctl.State == WKNW_CONNECTING && W->MediaStatus == WK6W_MEDIA_DISCONNECTED);
            Wk6wHeldDrop(W);
            continue;
        }
        scanConfirm(WKNW_SUCCESS);
        CHECK(!W->ScanOut && !Wk6wHeldReady(W));
        statusOk(WKNW_STATUS_CONNECTION_START);
        CHECK(!Wk6wHeldReady(W));
        v = makeAssoc();
        status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, v);
        CHECK(Wk6wHeldReady(W) && W->IndCount == 1 && W->Ind[0].Code == WK6W_STATUS_MEDIA_CONNECT);
        Wk6wHeldDrop(W);
    }
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);

    /* no completion: ready at the cap, on the clock (here across its wrap) */
    fresh();
    bringUp();
    Wk6wClock(W, 0xFFFFF000u);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && W->Ctl.ConnectIssued && !Wk6wHeldReady(W));
    Wk6wClock(W, 0xFFFFFFFFu);                  /* just before the wrap: a wrap-unsafe cap fails here */
    CHECK(!Wk6wHeldReady(W));
    Wk6wClock(W, 0xFFFFF000u + WK6W_HOLD_MS - 1);
    CHECK(!Wk6wHeldReady(W));
    Wk6wClock(W, 0xFFFFF000u + WK6W_HOLD_MS);
    CHECK(Wk6wHeldReady(W) && W->Ctl.State == WKNW_CONNECTING);
    Wk6wHeldDrop(W);
    CHECK(!Wk6wHeldReady(W));

    /* answered at once: Wireless Zero Configuration's random 32-byte SSID,
     * a network not in the list, the wildcard; and the BSSID set's attempt */
    fresh();
    bringUp();
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 32);
    for (k = 0; k < 32; k++) ssid[4 + k] = (WKNW_U8)(k + 1);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_ANSWERED && done == 36 && !W->Held);
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 3);
    memcpy(ssid + 4, "zz9", 3);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_ANSWERED && !W->Held && W->Ctl.State == WKNW_IDLE);
    wr32(ssid, 0);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_ANSWERED && !W->Held && W->Ctl.State == WKNW_CONNECTING);
    {
        WKNW_U8 b[6];
        memcpy(b, Ap, 6);
        pump(WKNW_SUCCESS);                     /* the wildcard's connect request out */
        CHECK(W->Ctl.ConnectIssued);
        CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
        /* the BSSID set started an attempt (the connect built again), answered at once */
        CHECK(r == WK6W_ANSWERED && !W->Held && W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ConnectIssued);
    }
    /* a refused set is answered with its status, never held */
    wr32(ssid, 33);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_INVALID_DATA);
    CHECK(r == WK6W_ANSWERED && !W->Held);

    /* a connect owed behind a disconnect (LEAVING) is held too, and ready
     * once connected */
    fresh();
    bringUp();
    connect();
    while (nextInd(&v)) continue;
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 32);
    for (k = 0; k < 32; k++) ssid[4 + k] = (WKNW_U8)(k + 1);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_ANSWERED && W->Ctl.State == WKNW_LEAVING);
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_HOLD && W->Ctl.State == WKNW_LEAVING && W->Ctl.ConnectPending && !Wk6wHeldReady(W));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_DISCONNECT_REQUEST) && issued(WKNW_OID_DOT11_CONNECT_REQUEST));
    CHECK(W->Ctl.State == WKNW_CONNECTING && !Wk6wHeldReady(W));
    v = makeAssoc();
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, v);
    CHECK(W->Ctl.State == WKNW_CONNECTED && Wk6wHeldReady(W));
    Wk6wHeldDrop(W);
}

/* NDIS 5.1: an OID_802_11_BSSID set starts an association attempt when an
 * SSID is set; with none it is latched only. */
static void testBssidStartsAttempt(void)
{
    WKNW_U8 b[6], bc[6];
    WKNW_U32 done, needed, code;
    int r;
    WK6W_REQUEST f;
    memset(bc, 0xFF, 6);
    fresh();
    bringUp();
    memcpy(b, Ap, 6);
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && !W->Ctl.Count && W->Ctl.Latch.BssidSet);
    connect();
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->Ctl.AttemptBssidSet);
    while (nextInd(&code)) {}
    /* the same BSSID again: a reassociation, the sequence led by the reset */
    IssuedCount = 0;
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && nextInd(&code) && code == WK6W_STATUS_MEDIA_DISCONNECT);
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_RESET_REQUEST && issued(WKNW_OID_DOT11_DESIRED_BSSID_LIST) &&
        issued(WKNW_OID_DOT11_CONNECT_REQUEST));
    /* the wildcard during the attempt: built again, holding no AP */
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, bc, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->Ctl.Latch.BssidSet && !W->Ctl.ConnectIssued);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && !W->Ctl.AttemptBssidSet);
    /* a specific BSSID is in the current ESS even when the cache no longer
     * lists the SSID: an attempt, not a disassociate */
    W->BssLength = 12;
    memset(W->Bss, 0, 12);
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && W->Ctl.Latch.SsidSet && W->Ctl.Latch.BssidSet);
    pump(WKNW_SUCCESS);
    seedList();
    /* the restriction cleared with an empty cache: the SSID stays wanted */
    W->BssLength = 12;
    memset(W->Bss, 0, 12);
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, bc, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && W->Ctl.Latch.SsidSet && !W->Ctl.Latch.BssidSet);
    pump(WKNW_SUCCESS);
    seedList();
    /* after a disassociate no SSID counts: latched only */
    CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, b, 0, &done, &needed, &r, &f) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    IssuedCount = 0;
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, b, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 0 && W->Ctl.State == WKNW_IDLE);
}

/* No entries while the radio is off; the associated AP kept in a scan
 * that missed it; a newer latched transmit key supersedes key ids owed for
 * an older one. */
static void testListAndKeys(void)
{
    WKNW_U8 o[1024], wep[24];
    WKNW_U32 done, needed, st;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    BssAnswer = EmptyBss;
    BssAnswerLength = sizeof EmptyBss;
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(o) == 1 && memcmp(o + 8, Ap, 6) == 0);
    W->Ctl.State = WKNW_DOWN;
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 4 && rd32(o) == 0);
    /* the WEP key ids */
    fresh();
    bringUp();
    W->ExtraCount = 2;
    W->ExtraKeyId[0] = 1;
    W->ExtraKeyId[1] = 1;
    memset(wep, 0, sizeof wep);
    wr32(wep, 17);
    wr32(wep + 4, 0x80000002u);                 /* key 2, transmit */
    wr32(wep + 8, 5);
    memcpy(wep + 12, "abcde", 5);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 17, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_ANSWERED && W->Ctl.WepTransmit == 2 && W->ExtraCount == 0);
}

/* The first list's scan after a reset refused when the list read owed
 * before it completes (the radio gone off meanwhile): it stays an ordinary
 * ask, with no lasting bypass of the pacing. */
static void testFirstScanRefused(void)
{
    WKNW_U8 b[12];
    fresh();
    bringUp();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    W->BssRefresh = 1;
    W->ScanWanted = W->ScanFirst = 1;
    W->ScanWantAt = W->Now;
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_BSS);
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; wr32(b + 4, 0); b[8] = 1; b[9] = 0;
    status(WKNW_STATUS_PHY_STATE_CHANGED, b, 12);
    CHECK(W->Ctl.State == WKNW_DOWN);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    CHECK(!W->ScanOut && W->ScanWanted && !W->ScanFirst);
}

/* A forwarded transmit key the image took, then an SSID set queued before
 * the key id owed for it went: the connect sequence carries the new id
 * ahead of its connect request, and none follows it. */
static void testCarriedKeyId(void)
{
    WKNW_U8 wep[24], ssid[36];
    WKNW_U32 done, needed, k, keyIdAt = 0, connectAt = 0, idSent = 0xFFu;
    int r, kind, after = 0;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_WEP) == WKNW_SUCCESS);
    connect();
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->Ctl.WepTransmit < 0);
    memset(wep, 0, sizeof wep);
    wr32(wep, 17);
    wr32(wep + 4, 0x80000001u);                 /* key 1, transmit */
    wr32(wep + 8, 5);
    memcpy(wep + 12, "abcde", 5);
    CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 17, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(r == WK6W_FORWARD && f.KeyId == 1);
    CHECK(Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed) == WKNW_SUCCESS && W->ExtraCount == 1);
    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->ExtraCount && W->Ctl.WepTransmitAsked == 1);
    for (k = 1; k < 80; k++) {
        WKNW_U32 written = 0;
        kind = Wk6wPumpNext(W);
        if (kind == WK6W_PUMP_NONE) break;
        if (W->Pump.Oid == WKNW_OID_DOT11_CIPHER_DEFAULT_KEY_ID) {
            if (connectAt) after = 1;
            else if (!keyIdAt) {
                keyIdAt = k;
                idSent = rd32(W->Pump.Data);
            }
        }
        if (W->Pump.Oid == WKNW_OID_DOT11_CONNECT_REQUEST) connectAt = k;
        if (kind == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST) written = resetConfirm(WKNW_SUCCESS);
        Wk6wPumpDone(W, WKNW_SUCCESS, written);
    }
    CHECK(keyIdAt && connectAt && keyIdAt < connectAt && idSent == 1 && !after);
    CHECK(W->Ctl.WepTransmit == 1 && W->Ctl.WepTransmitAsked < 0 && !W->ExtraCount);
}

/* A scan the hang check queued, the worker not yet at it, and an upper scan
 * first: the quiet seconds start over and the queued scan goes unsent. */
static void testUnsentScanWaits(void)
{
    WKNW_U32 done, needed, v = 0;
    int r;
    unsigned i, scans;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE && !W->ScanOut && W->ScanEver && W->ScanAt == 0);
    Wk6wClock(W, 100000);
    upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f);
    CHECK(W->ScanWanted && W->ScanWantAt == 100000 && !W->ScanOut);
    CHECK(Wk6wClock(W, 106000) && W->ScanOut && !W->ScanSent);   /* the hang check queues it */
    Wk6wClock(W, 108000);
    upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f);
    for (i = scans = 0; i < W->Ctl.Count; i++)
        if (W->Ctl.Queue[(W->Ctl.Head + i) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_SCAN_REQUEST) scans++;
    CHECK(!scans && !W->ScanOut && W->ScanWanted && W->ScanWantAt == 108000);
    CHECK(!Wk6wPumpReady(W));
    /* the dropped scan never went: the pacing counts from the last that did */
    CHECK(W->ScanAt == 0);
    CHECK(!Wk6wClock(W, 113999) && Wk6wClock(W, 114000) && W->ScanOut);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanSent && W->ScanAt == 114000);
}

/* The state of a scan the upper asked for, sent to the image when its quiet
 * seconds ran out: by a scan set (listRead 0), or by a list read that
 * prompted it (listRead 1). */
static void askedScanOut(int listRead)
{
    WKNW_U8 o[64];
    WKNW_U32 done, needed, v = 0;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    BssAnswer = BssArray;
    BssAnswerLength = makeBss();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(!W->ScanOut && W->BssLength);
    Wk6wClock(W, 100000);
    if (listRead) upper(WK6W_OID_802_11_BSSID_LIST, 0, o, sizeof o, &done, &needed, &r, &f);
    else upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f);
    CHECK(Wk6wClock(W, 106000) && W->ScanOut && W->ScanAsked);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanOut && W->ScanSent && W->ScanAsked);
    Wk6wClock(W, 107000);
    IssuedCount = 0;
}

static unsigned queuedResets(void)
{
    unsigned i, n = 0;
    for (i = 0; i < W->Ctl.Count; i++)
        if (W->Ctl.Queue[(W->Ctl.Head + i) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_RESET_REQUEST) n++;
    return n;
}

/* A connect from INIT while a scan the upper asked for (a scan set, or a
 * list read that prompted one) is with the image leads with the reset that
 * ends the scan, not required (record 0115, section 3.4: the real T2UB
 * under 98 SE and ME took the policy only 7 to 8 seconds later); the held
 * set's hold runs as before. The first list's scan after a bring-up is left
 * to finish: no reset leads from INIT then. */
static void testConnectEndsAskedScan(void)
{
    WKNW_U8 ssid[36], random[36], other[36];
    WKNW_U32 done, needed, refreshedAt, cached;
    int r, refreshedEver, k;
    WK6W_REQUEST f;
    const WKNW_REQ *h;

    memset(ssid, 0, sizeof ssid);
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    memset(random, 0x5A, sizeof random);
    wr32(random, 32);
    memset(other, 0, sizeof other);
    wr32(other, 5);
    memcpy(other + 4, "zzzzz", 5);

    /* the first list's scan still out: the connect goes as before */
    fresh();
    bringUp();
    CHECK(W->ScanOut && W->ScanSent && !W->ScanAsked);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    CHECK(W->Ctl.Count && W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST && !W->Ctl.ScanBusy);
    pump(WKNW_SUCCESS);
    CHECK(!issued(WKNW_OID_DOT11_RESET_REQUEST) && issued(WKNW_OID_DOT11_CONNECT_REQUEST) && W->ScanOut);

    /* an asked scan out, by a scan set and by a list read: the reset leads */
    for (k = 0; k < 2; k++) {
        askedScanOut(k);
        refreshedEver = W->BssRefreshedEver;
        refreshedAt = W->BssRefreshedAt;
        cached = W->BssLength;
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
        CHECK(W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ScanBusy && !W->Ctl.ImageOp);
        h = &W->Ctl.Queue[W->Ctl.Head];
        CHECK(W->Ctl.Count && h->Oid == WKNW_OID_DOT11_RESET_REQUEST && !h->Required && h->ScanReset &&
              h->ConnectLedReset && h->Data[10] && queuedResets() == 1);
        CHECK(!Wk6wHeldReady(W));
        pump(WKNW_SUCCESS);
        CHECK(IssuedCount >= 3 && Issued[0] == WKNW_OID_DOT11_RESET_REQUEST &&
              Issued[1] == WKNW_OID_DOT11_DESIRED_SSID_LIST && issued(WKNW_OID_DOT11_CONNECT_REQUEST));
        /* the reset ended the scan, the cache and its markers kept (record
         * 0143); a late confirm is not the face's; the hold runs on */
        CHECK(!W->ScanOut && !Wk6wHeldReady(W) && W->BssLength == cached);
        CHECK(W->BssRefreshedEver == refreshedEver && W->BssRefreshedAt == refreshedAt);
        scanConfirm(WKNW_SUCCESS);
        CHECK(!W->ScanOut && !Wk6wHeldReady(W));
        Wk6wClock(W, 107000 + WK6W_HOLD_MS - 1);
        CHECK(!Wk6wHeldReady(W));
        Wk6wClock(W, 107000 + WK6W_HOLD_MS);
        CHECK(Wk6wHeldReady(W));
        Wk6wHeldDrop(W);
    }

    /* the image refuses the reset mid-scan: the connect goes on behind the
     * scan, as before, rather than failing */
    askedScanOut(0);
    ResetStatus = WKNW_FAILURE;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    pump(WKNW_SUCCESS);
    CHECK(Issued[0] == WKNW_OID_DOT11_RESET_REQUEST && issued(WKNW_OID_DOT11_DESIRED_SSID_LIST) &&
          issued(WKNW_OID_DOT11_CONNECT_REQUEST));
    CHECK(W->Ctl.State == WKNW_CONNECTING && W->Ctl.ConnectIssued && W->ScanOut && !Wk6wHeldReady(W));
    ResetStatus = WKNW_SUCCESS;
    scanConfirm(WKNW_SUCCESS);                  /* the face's scan, still its own, ends */
    CHECK(!W->ScanOut);

    /* an SSID not in the list, or the random 32-byte one, with an asked
     * scan out: answered at once, no reset, the scan left out */
    askedScanOut(0);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, other, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r != WK6W_HOLD);
    CHECK(!W->Ctl.ScanBusy && !queuedResets() && W->ScanOut);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, random, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r != WK6W_HOLD);
    CHECK(!W->Ctl.ScanBusy && !queuedResets() && W->ScanOut);

    /* the image already in OP with an asked scan out: one reset, required */
    askedScanOut(0);
    W->Ctl.ImageOp = 1;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    h = &W->Ctl.Queue[W->Ctl.Head];
    CHECK(queuedResets() == 1 && h->Oid == WKNW_OID_DOT11_RESET_REQUEST && h->Required && !h->ScanReset);

    /* a rebuild before the scan-ending reset goes (a BSSID set starting the
     * attempt again) drops it: the connect goes behind the scan, as before */
    askedScanOut(0);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    CHECK(queuedResets() == 1 && !W->Ctl.HeadIssued);
    CHECK(upper(WK6W_OID_802_11_BSSID, 1, (WKNW_U8 *)Ap, 6, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && !queuedResets() &&
          W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST);
    Wk6wHeldDrop(W);

    /* an issued scan-ending reset taken over by a newer SSID set stays
     * optional while the image is in INIT */
    askedScanOut(0);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST && W->Ctl.HeadIssued);
    Wk6wHeldDrop(W);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    h = &W->Ctl.Queue[W->Ctl.Head];
    CHECK(queuedResets() == 1 && h->Oid == WKNW_OID_DOT11_RESET_REQUEST && !h->Required && h->ScanReset);
    Wk6wPumpDone(W, WKNW_FAILURE, 0);
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && W->Ctl.State == WKNW_CONNECTING);
    Wk6wHeldDrop(W);

    /* the word is the glue's for each held set: a stale one is not taken */
    fresh();
    bringUp();
    W->Ctl.ScanBusy = 1;
    W->ScanOut = W->ScanSent = W->ScanAsked = 0;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, 36, &done, &needed, &r, &f) == WKNW_SUCCESS && r == WK6W_HOLD);
    CHECK(!W->Ctl.ScanBusy && W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_DESIRED_SSID_LIST);
}

static void askScan(void)
{
    WKNW_U8 scan[4] = { 0 };
    WKNW_U32 done, needed;
    int r;
    WK6W_REQUEST f;
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, scan, sizeof scan, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && done == sizeof scan);
}

static void answerBssWithPeer(void)
{
    const WKNW_U8 ies[] = { 3, 1, 1 };
    WKNW_U32 bytes = makeBss();
    bytes += (WKNW_U32)bssEntry(BssArray + bytes, Peer, 2412, -60, 1, ies, sizeof ies);
    wr32(BssArray + 4, bytes - 12);
    wr32(BssArray + 8, bytes - 12);
    BssAnswer = BssArray;
    BssAnswerLength = bytes;
}

static void testConnectedScans(void)
{
    WKNW_U8 list[512];
    WKNW_U32 done, needed, refreshedAt, connectedAt = 100000;
    int r;
    WK6W_REQUEST f;

    fresh();
    bringUp();
    connect();
    Wk6wClock(W, connectedAt);
    answerBssWithPeer();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == connectedAt);
    IssuedCount = 0;
#ifdef WKN6_TRACE
    traceLength = 0;
    traceLog[0] = 0;
    captureTrace = 1;
#endif
    askScan();
    CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, list, sizeof list, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && rd32(list) == 2 && memcmp(list + 8, Ap, 6) == 0);
    CHECK(memcmp(list + 8 + rd32(list + 4), Peer, 6) == 0);
    CHECK(!IssuedCount && !Wk6wClock(W, connectedAt + 600000));
    askScan();                              /* exactly ten minutes is still fresh */
    CHECK(!W->ScanWanted && !W->ScanOut);
    Wk6wClock(W, connectedAt + 600001);
    Wk6wNoteTraffic(W);
    Wk6wClock(W, connectedAt + 630000);
    askScan();                              /* traffic 29999 ms ago */
    CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
    Wk6wClock(W, connectedAt + 630001);
    IssuedCount = 0;
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_ENUM_BSS_LIST);
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->BssRefreshedAt == connectedAt);
    IssuedCount = 0;
    askScan();                              /* traffic exactly 30000 ms ago */
    CHECK(W->ScanWanted && !Wk6wClock(W, connectedAt + 636000));
    CHECK(Wk6wClock(W, connectedAt + 636001) && W->ScanOut && !W->ScanSent);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog, "scan suppressed while connected=00000001\n") != NULL);
    CHECK(strstr(traceLog, "scan suppressed while connected=00000002\n") != NULL);
    CHECK(strstr(traceLog, "scan allowed while connected=00000004\n") != NULL);
    captureTrace = 0;
#endif
    scanConfirm(WKNW_FAILURE);
    CHECK(!W->ScanOut && !W->ScanConnectedUpper);
    Wk6wClock(W, connectedAt + 700000);
    askScan();
    CHECK(!W->ScanWanted && !Wk6wPumpReady(W));   /* a retry below the age ceiling also waits */
    Wk6wClock(W, connectedAt + 1300000);
    askScan();
    CHECK(Wk6wClock(W, connectedAt + 1306000) && Wk6wPumpReady(W));
    Wk6wNoteTraffic(W);                      /* arrived after the scan was queued */
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(!IssuedCount && !W->ScanOut && !W->ScanWanted && !W->ScanConnectedUpper);

    /* An upper ask made during a roam is still issued once it can run,
     * even though the roam refreshes a cache with other entries. */
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(W->Ctl.State == WKNW_ROAMING);
    askScan();
    CHECK(W->ScanWanted && !W->ScanConnectedUpper && !Wk6wClock(W, connectedAt + 1312000));
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->BssRefreshedAt == connectedAt && W->LastTrafficAt == W->Now);
    CHECK(Wk6wClock(W, W->Now));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
    /* Refresh with just the associated BSS. A later upper scan still
     * answers from that cache until its freshness window has passed. */
    BssAnswerLength = makeBss();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    refreshedAt = W->Now;
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);
    Wk6wClock(W, refreshedAt + 60000);
    IssuedCount = 0;
    askScan();
    CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, list, sizeof list, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && rd32(list) == 1 && memcmp(list + 8, Ap, 6) == 0);
    CHECK(!Wk6wClock(W, refreshedAt + 66000));
    pump(WKNW_SUCCESS);
    CHECK(!IssuedCount);

    Wk6wClock(W, refreshedAt + 600001);
    Wk6wNoteTraffic(W);
#ifdef WKN6_TRACE
    traceLength = 0;
    traceLog[0] = 0;
    captureTrace = 1;
#endif
    askScan();
    CHECK(Wk6wClock(W, W->Now + 6000));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog, "scan allowed while connected=00000003\n") != NULL);
    captureTrace = 0;
#endif

    /* A disconnect leaves the station idle. An empty enumeration then
     * replaces its cache and the next upper ask still issues a scan. */
    CHECK(s32(WK6W_OID_802_11_DISASSOCIATE, 0) == WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_IDLE);
    BssAnswer = EmptyBss;
    BssAnswerLength = sizeof EmptyBss;
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssLength == sizeof EmptyBss && rd32(W->Bss + 4) == 0);
    Wk6wClock(W, W->Now + 60000);
    askScan();
    CHECK(Wk6wClock(W, W->Now + 6000));
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
}

static void testConnectedScanNeverRefreshed(void)
{
    WKNW_U32 now;
    for (now = 0; now <= 1; now++) {
        fresh();
        Wk6wClock(W, now);
        bringUp();
        connect();
        answerBssWithPeer();
        statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
        scanConfirm(WKNW_FAILURE);
        pump(WKNW_SUCCESS);
        CHECK(!W->BssRefreshedEver && W->BssLength > sizeof EmptyBss && W->BssLength == BssAnswerLength);
        Wk6wNoteTraffic(W);
        IssuedCount = 0;
        askScan();
        CHECK(W->ScanWanted && Wk6wClock(W, now + 60000));
        pump(WKNW_SUCCESS);
        CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
    }
}

static void testResetDiscardsPendingScanRefresh(void)
{
    WKNW_U32 done, needed;
    int r;
    WK6W_REQUEST f;

    fresh();
    bringUp();
    connect();
    Wk6wClock(W, 1000);
    answerBssWithPeer();
    CHECK(W->ScanOut && W->ScanSent);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);

    Wk6wClock(W, 601001);
    askScan();
    CHECK(Wk6wClock(W, 607001));
    pump(WKNW_SUCCESS);
    scanConfirm(WKNW_SUCCESS);
    CHECK(W->BssRefresh && Wk6wPumpReady(W));
    CHECK(W->BssRefreshedEver && W->BssTriedEver);

    CHECK(upper(WK6W_OID_802_11_RELOAD_DEFAULTS, 1, NULL, 0, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(W->BssRefresh);
    CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, resetConfirm(WKNW_SUCCESS)) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_BRINGUP);
    CHECK(!W->BssRefresh && !W->BssRefreshedEver && !W->BssTriedEver);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanOut && W->ScanSent);
    CHECK(!issued(WKNW_OID_DOT11_ENUM_BSS_LIST) && !W->BssRefreshedEver);

    /* The new scan can mark the cache refreshed once it confirms. */
    Wk6wClock(W, 608001);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_ENUM_BSS_LIST) && W->BssLength == BssAnswerLength);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == 608001);
}

static void testResetTakenOverByConnect(int recovery)
{
    WKNW_U8 ssid[36] = { 0 };
    WKNW_U32 done, needed;
    int r;
    WK6W_REQUEST f;

    fresh();
    bringUp();
    connect();
    W->BssRefreshedEver = W->BssTriedEver = 1;
    if (recovery) {
        CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, NULL, 0, &done, &needed, &r, &f) == WKNW_SUCCESS);
        CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_DISCONNECT_REQUEST);
        CHECK(Wk6wPumpDone(W, WKNW_FAILURE, 0) == WKNW_FAILURE);
        CHECK(W->Ctl.State == WKNW_BRINGUP);
    } else {
        CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, sizeof ssid, &done, &needed, &r, &f) ==
            WKNW_SUCCESS && W->Ctl.State == WKNW_CONNECTING);
    }
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(W->Ctl.Queue[W->Ctl.Head].ConnectLedReset == !recovery);

    /* BRINGUP normally defers the SSID. Stage IDLE with the reset still
     * out so the set exercises queueConnect's issued-reset takeover. The
     * forced IDLE stands for the window between the reset's completion and
     * the controller's move to IDLE. */
    if (recovery) W->Ctl.State = WKNW_IDLE;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, sizeof ssid, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED);
    CHECK(W->Ctl.State == WKNW_CONNECTING && W->Ctl.HeadIssued && W->Ctl.Queue[W->Ctl.Head].Required);
    CHECK(W->Ctl.Queue[W->Ctl.Head].ConnectLedReset == !recovery);
    CHECK(W->BssRefreshedEver && W->BssTriedEver);
    CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, resetConfirm(WKNW_SUCCESS)) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ImageOp);
    CHECK(W->BssRefreshedEver == !recovery && W->BssTriedEver == !recovery);
}

static void testDisassociateAfterConnectReset(int radioOff)
{
    WKNW_U8 ssid[36] = { 0 };
    WKNW_U32 done, needed;
    int r;
    WK6W_REQUEST f;
    enum WKNW_STATE state = radioOff ? WKNW_DOWN : WKNW_IDLE;

    fresh();
    bringUp();
    connect();
    W->BssRefreshedEver = W->BssTriedEver = 1;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, sizeof ssid, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && W->Ctl.State == WKNW_CONNECTING);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
    CHECK(W->Ctl.Count && W->Ctl.HeadIssued && W->Ctl.Queue[W->Ctl.Head].ConnectLedReset);

    if (radioOff) {
        /* PHY zero's hardware is on and its software radio is off. */
        WKNW_U8 phy[12] = { 0x80, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0 };
        status(WKNW_STATUS_PHY_STATE_CHANGED, phy, sizeof phy);
    } else {
        CHECK(upper(WK6W_OID_802_11_DISASSOCIATE, 1, NULL, 0, &done, &needed, &r, &f) ==
            WKNW_SUCCESS && r == WK6W_ANSWERED);
    }
    CHECK(W->Ctl.State == state && W->Ctl.Count == 1 && W->Ctl.HeadIssued);
    CHECK(!W->Ctl.Queue[W->Ctl.Head].ConnectLedReset);
    CHECK(W->BssRefreshedEver && W->BssTriedEver);

    CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, resetConfirm(WKNW_SUCCESS)) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == state);
    CHECK(!W->BssRefreshedEver && !W->BssTriedEver);
}

static void testConnectedScanEmptyCache(void)
{
    fresh();
    bringUp();
    W->Ctl.State = WKNW_CONNECTED;
    memcpy(W->Ctl.Bssid, Peer, 6);
    BssAnswer = EmptyBss;
    BssAnswerLength = sizeof EmptyBss;
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == 0 && W->BssLength == sizeof EmptyBss);
    Wk6wClock(W, 60000);
    IssuedCount = 0;
    askScan();
    CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
    CHECK(!Wk6wClock(W, 66000));
    pump(WKNW_SUCCESS);
    CHECK(!IssuedCount);

    Wk6wClock(W, 600001);
    Wk6wNoteTraffic(W);
    askScan();
    CHECK(W->ScanWanted && Wk6wClock(W, 606001));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
}

static void testConnectedScanCeiling(void)
{
    WKNW_U32 age, refreshedAt = 1000;

    fresh();
    bringUp();
    connect();
    Wk6wClock(W, refreshedAt);
    answerBssWithPeer();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    IssuedCount = 0;
    for (age = 0; age < 1800000; age += 5000) {
        CHECK(!Wk6wClock(W, refreshedAt + age));
        Wk6wNoteTraffic(W);
        if (age >= 660000 && age % 60000 == 0) {
            askScan();
            CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
        }
    }
    Wk6wClock(W, refreshedAt + 1799999);
    askScan();
    CHECK(!W->ScanWanted && !Wk6wPumpReady(W) && !IssuedCount);

    Wk6wClock(W, refreshedAt + 1800001);
    Wk6wNoteTraffic(W);
#ifdef WKN6_TRACE
    traceLength = 0;
    traceLog[0] = 0;
    captureTrace = 1;
#endif
    askScan();
    CHECK(W->ScanWanted && !Wk6wClock(W, W->Now + 3000));
    Wk6wNoteTraffic(W);
    CHECK(Wk6wClock(W, W->Now + 3000));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog, "scan allowed while connected=00000005\n") != NULL);
    captureTrace = 0;
#endif
    askScan();
    CHECK(W->ScanSent && !W->ScanWanted);
    scanConfirm(WKNW_SUCCESS);
    askScan();
    CHECK(W->BssRefresh && !W->ScanWanted);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 2 && Issued[1] == WKNW_OID_DOT11_ENUM_BSS_LIST);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == W->Now);
    Wk6wClock(W, W->Now + 60000);
    Wk6wNoteTraffic(W);
    askScan();
    CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
    CHECK(!Wk6wClock(W, W->Now + 6000));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 2);
}

static void testConnectedScanRetry(int confirmFails)
{
    const WKNW_U32 refreshedAt = 1000;
    WKNW_U32 triedAt, age, done, needed;
    WKNW_U8 list[512];
    int r;
    WK6W_REQUEST f;

    fresh();
    bringUp();
    connect();
    Wk6wClock(W, refreshedAt);
    answerBssWithPeer();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);

    IssuedCount = 0;
    Wk6wClock(W, refreshedAt + 1800001);
    Wk6wNoteTraffic(W);
    askScan();
    triedAt = W->Now + 6000;
    CHECK(Wk6wClock(W, triedAt));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
    CHECK(W->BssTriedEver && W->BssTriedAt == triedAt);
    scanConfirm(confirmFails ? WKNW_FAILURE : WKNW_SUCCESS);
    pump(WKNW_FAILURE);
    CHECK(IssuedCount == (confirmFails ? 1u : 2u));
    if (!confirmFails) CHECK(Issued[1] == WKNW_OID_DOT11_ENUM_BSS_LIST);
    CHECK(!W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);

#ifdef WKN6_TRACE
    traceLength = 0;
    traceLog[0] = 0;
    captureTrace = 1;
#endif
    IssuedCount = 0;
    for (age = 60000; age < 600000; age += 60000) {
        CHECK(!Wk6wClock(W, triedAt + age));
        askScan();
        CHECK(!W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
        CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, list, sizeof list, &done, &needed, &r, &f) ==
            WKNW_SUCCESS && r == WK6W_ANSWERED && rd32(list) == 2 && memcmp(list + 8, Ap, 6) == 0);
        pump(WKNW_SUCCESS);
        CHECK(!IssuedCount);
    }
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog, "scan suppressed while connected=00000006\n") != NULL);
    captureTrace = 0;
#endif
    Wk6wClock(W, triedAt + 599999);
    askScan();
    CHECK(!W->ScanWanted && !Wk6wPumpReady(W));
    Wk6wClock(W, triedAt + 600000);
    CHECK(!W->BssTriedEver);
    askScan();
    CHECK(W->ScanWanted && Wk6wClock(W, triedAt + 606000));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
}

static void testConnectedScanAfterConnectReset(int withinRetry)
{
    const WKNW_U32 refreshedAt = 1000, triedAt = 607001;
    WKNW_U8 ssid[36] = { 0 }, list[512];
    WKNW_U32 done, needed, cacheAnswers, attemptAt, length;
    int r;
    WK6W_REQUEST f;

    fresh();
    bringUp();
    connect();
    Wk6wClock(W, refreshedAt);
    answerBssWithPeer();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);

    if (withinRetry) {
        IssuedCount = 0;
        Wk6wClock(W, triedAt - 6000);
        askScan();
        CHECK(Wk6wClock(W, triedAt));
        pump(WKNW_SUCCESS);
        CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
        scanConfirm(WKNW_FAILURE);
        CHECK(W->BssTriedAt == triedAt);
    }
    CHECK(W->BssTriedEver == withinRetry);
    attemptAt = W->BssTriedAt;

    /* Switch from the selected SSID to the wildcard with the image in OP. */
    CHECK(W->Ctl.State == WKNW_CONNECTED && W->Ctl.ImageOp && W->Ctl.Latch.SsidLength);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, sizeof ssid, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && W->Ctl.State == WKNW_CONNECTING);
    CHECK(Wk6wPumpNext(W) == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST);
    if (withinRetry) {
        /* An upper WEP key add and remove while the connect-led reset is out
         * rebuild the queued connect through the glue's setOid path (the key
         * latched by WkNwCtlWep, then REMOVE_WEP); the issued reset stays
         * connect-led. */
        WKNW_U8 wep[32], idx[4];
        memset(wep, 0, sizeof wep);
        wr32(wep, 25); wr32(wep + 4, 1); wr32(wep + 8, 13);
        memset(wep + 12, 0x31, 13);
        CHECK(upper(WK6W_OID_802_11_ADD_WEP, 1, wep, 25, &done, &needed, &r, &f) == WKNW_SUCCESS &&
            r == WK6W_ANSWERED);
        CHECK(W->Ctl.Wep[1].Length && W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ConnectIssued);
        CHECK(W->Ctl.Count && W->Ctl.HeadIssued && W->Ctl.Queue[W->Ctl.Head].ConnectLedReset == 1);
        wr32(idx, 1);
        CHECK(upper(WK6W_OID_802_11_REMOVE_WEP, 1, idx, 4, &done, &needed, &r, &f) == WKNW_SUCCESS &&
            r == WK6W_FORWARD && f.Data[18] == 1);
        Wk6wForwardDone(W, &f, WKNW_SUCCESS, &done, &needed);
        CHECK(!W->Ctl.Wep[1].Length);
        CHECK(W->Ctl.Count && W->Ctl.HeadIssued && W->Ctl.Queue[W->Ctl.Head].ConnectLedReset == 1);
    }
    CHECK(Wk6wPumpDone(W, WKNW_SUCCESS, resetConfirm(WKNW_SUCCESS)) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTING && !W->Ctl.ImageOp);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);
    CHECK(W->BssTriedEver == withinRetry && W->BssTriedAt == attemptAt);

    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_CONNECT_REQUEST) && !issued(WKNW_OID_DOT11_SCAN_REQUEST));
    statusOk(WKNW_STATUS_CONNECTION_START);
    length = makeAssoc();
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, length);
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTED && !W->Ctl.ConnectOpen);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);
    CHECK(W->BssTriedEver == withinRetry && W->BssTriedAt == attemptAt);

    IssuedCount = 0;
    Wk6wClock(W, W->Now + 60000);
    cacheAnswers = W->DiagScanCache;
    askScan();
    CHECK(W->DiagScanCache == cacheAnswers + 1 && !W->ScanWanted && !W->ScanOut);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, list, sizeof list, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && rd32(list) == 2);
    CHECK(!Wk6wClock(W, W->Now + 6000));
    pump(WKNW_SUCCESS);
    CHECK(!IssuedCount);

    if (withinRetry) {
        /* The retry marker expires before the refresh ceiling. */
        Wk6wClock(W, triedAt + 599999);
        CHECK(W->BssTriedEver && W->BssRefreshedEver);
        Wk6wClock(W, triedAt + 600000);
        CHECK(!W->BssTriedEver && W->BssRefreshedEver);
        Wk6wClock(W, refreshedAt + 1799999);
        Wk6wNoteTraffic(W);
        askScan();
        CHECK(W->BssRefreshedEver && !W->ScanWanted);
        Wk6wClock(W, refreshedAt + 1800000);
        CHECK(!W->BssRefreshedEver && !W->BssTriedEver);
        askScan();
        CHECK(W->ScanWanted && Wk6wClock(W, W->Now + 6000));
        pump(WKNW_SUCCESS);
        CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
    }
}

static void testConnectedScanFreshAcrossWrap(void)
{
    const WKNW_U32 refreshedAt = 0xFFFFFC18u;
    WKNW_U8 list[512];
    WKNW_U32 done, needed;
    int r;
    WK6W_REQUEST f;

    fresh();
    Wk6wClock(W, refreshedAt);
    bringUp();
    connect();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver && W->BssRefreshedAt == refreshedAt);

    IssuedCount = 0;
    Wk6wClock(W, 0x3E8u);
    askScan();
    CHECK(W->BssRefreshedEver && !W->ScanWanted && !W->ScanOut && !Wk6wPumpReady(W));
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, list, sizeof list, &done, &needed, &r, &f) ==
        WKNW_SUCCESS && r == WK6W_ANSWERED && rd32(list) == 1 && memcmp(list + 8, Ap, 6) == 0);
    CHECK(!Wk6wClock(W, 31000) && !Wk6wClock(W, 61000) && !Wk6wClock(W, 67000));
    pump(WKNW_SUCCESS);
    CHECK(!IssuedCount);
}

static void testConnectedScanClockWrap(void)
{
    unsigned long long elapsed;
    WKNW_U32 refreshedAt = 1000;

    fresh();
    bringUp();
    connect();
    Wk6wClock(W, refreshedAt);
    answerBssWithPeer();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    Wk6wNoteTraffic(W);
    W->BssTriedEver = 1;
    W->BssTriedAt = refreshedAt;
    for (elapsed = 30000; elapsed < 0x100000000ull; elapsed += 30000)
        Wk6wClock(W, refreshedAt + (WKNW_U32)elapsed);
    Wk6wClock(W, refreshedAt + 1);           /* 2^32 + 1 ms since refresh and traffic */
    CHECK(!W->BssRefreshedEver && !W->BssTriedEver && !W->TrafficRecent);
    Wk6wNoteTraffic(W);
    IssuedCount = 0;
    askScan();
    CHECK(W->ScanWanted && Wk6wClock(W, W->Now + 60000));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
}

static void testConnectedFirstScan(void)
{
    fresh();
    bringUp();
    CHECK(W->ScanSent && !W->BssTriedEver);
    BssAnswer = BssArray;
    BssAnswerLength = makeBss();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver);
    IssuedCount = 0;
    /* A first scan still owed after bring-up, with a fresh non-peer cache. */
    W->ScanWanted = W->ScanFirst = 1;
    W->Ctl.State = WKNW_CONNECTED;
    memcpy(W->Ctl.Bssid, Peer, 6);
    askScan();
    CHECK(W->ScanOut && !W->ScanSent && !W->ScanConnectedUpper);
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
}

static void testSuppressedScanAlreadyDropped(void)
{
    fresh();
    bringUp();
    BssAnswer = BssArray;
    BssAnswerLength = makeBss();
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssRefreshedEver);
    IssuedCount = 0;
    W->Ctl.State = WKNW_CONNECTED;
    memcpy(W->Ctl.Bssid, Peer, 6);
    Wk6wClock(W, 700000);
    askScan();
    CHECK(Wk6wClock(W, 706000) && W->ScanOut && !W->ScanSent && W->ScanConnectedUpper);
    /* The controller removed the queue entry before the face rechecks it. */
    CHECK(WkNwCtlDropScans(&W->Ctl));
    Wk6wNoteTraffic(W);
    CHECK(!Wk6wClock(W, 706000) && !W->ScanOut && !W->ScanWanted && !W->ScanConnectedUpper);
    Wk6wClock(W, 736000);
    askScan();
    CHECK(Wk6wClock(W, 742000));
    pump(WKNW_SUCCESS);
    CHECK(IssuedCount == 1 && Issued[0] == WKNW_OID_DOT11_SCAN_REQUEST);
}

/* A roam starts before the worker sends the scan. The ask stays due for
 * when the station is free again. */
static void testUnsentScanRoam(void)
{
    WKNW_U32 done, needed, v = 0;
    unsigned i, scans;
    int r, ready, kind;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    scanConfirm(WKNW_FAILURE);                  /* keep the association list unrefreshed by a scan */
    Wk6wClock(W, 100000);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wClock(W, 106000) && W->ScanOut && !W->ScanSent);
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(W->Ctl.State == WKNW_ROAMING);
    for (i = scans = 0; i < W->Ctl.Count; i++)
        if (W->Ctl.Queue[(W->Ctl.Head + i) % WKNW_QUEUE].Oid == WKNW_OID_DOT11_SCAN_REQUEST) scans++;
    CHECK(!scans && !W->ScanOut && W->ScanWanted && W->ScanWantAt == 100000);
    ready = Wk6wPumpReady(W);
    kind = Wk6wPumpNext(W);
    CHECK(!ready && kind == WK6W_PUMP_NONE);
    if (kind != WK6W_PUMP_NONE) Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTED && Wk6wClock(W, 107000) && W->ScanOut && !W->ScanSent);
}

/* A confirm for another scan leaves the face's scan queued for the
 * roam to drop. The ask stays due for when the station is free again. */
static void testUnsentScanConfirmRoam(void)
{
    WKNW_U32 done, needed, v = 0;
    unsigned i;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    scanConfirm(WKNW_FAILURE);
    Wk6wClock(W, 100000);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wClock(W, 106000) && W->ScanOut && !W->ScanSent);
    scanConfirm(WKNW_SUCCESS);
    CHECK(W->ScanOut && !W->ScanSent && W->Ctl.Count && !W->Ctl.HeadIssued &&
        W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_SCAN_REQUEST);
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(W->Ctl.State == WKNW_ROAMING);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(!issued(WKNW_OID_DOT11_SCAN_REQUEST));
    for (i = 0; i < W->Ctl.Count; i++)
        CHECK(W->Ctl.Queue[(W->Ctl.Head + i) % WKNW_QUEUE].Oid != WKNW_OID_DOT11_SCAN_REQUEST);
    CHECK(!W->ScanOut && W->ScanWanted && W->ScanWantAt == 100000);
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, makeAssoc());
    statusOk(WKNW_STATUS_ROAMING_COMPLETION);
    pump(WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_CONNECTED && Wk6wClock(W, 107000) && W->ScanOut && !W->ScanSent);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanSent);
}

/* A refused scan request can finish after another scan's confirm ended
 * its wait and the next scan queued: the refusal is the old scan's, the
 * next one stays out unsent, and the roam drops it with its ask kept. */
static void testOldScanRefusedRoam(void)
{
    WKNW_U32 done, needed, v = 0;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    scanConfirm(WKNW_FAILURE);
    Wk6wClock(W, 100000);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wClock(W, 106000) && Wk6wPumpNext(W) == WK6W_PUMP_CTL &&
        W->Pump.Oid == WKNW_OID_DOT11_SCAN_REQUEST && W->ScanSent);
    scanConfirm(WKNW_FAILURE);
    Wk6wClock(W, 706000);                        /* the first attempt's retry window has passed */
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wClock(W, 712000) && W->ScanOut && !W->ScanSent);
    Wk6wPumpDone(W, WKNW_FAILURE, 0);
    CHECK(W->ScanOut && !W->ScanSent && W->Ctl.Count == 1 && !W->Ctl.HeadIssued &&
        W->Ctl.Queue[W->Ctl.Head].Oid == WKNW_OID_DOT11_SCAN_REQUEST);
    statusOk(WKNW_STATUS_ROAMING_START);
    CHECK(W->Ctl.State == WKNW_ROAMING && !W->Ctl.Count && !W->ScanOut);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(!issued(WKNW_OID_DOT11_SCAN_REQUEST) && !W->Ctl.Count);
    CHECK(W->ScanWanted && W->ScanWantAt == 706000);
}

/* Another scan's confirm leaves the face's scan out. A new upper ask
 * restarts the quiet seconds while the confirmed scan's list is read. */
static void testUnsentScanConfirmAllowed(void)
{
    WKNW_U32 done, needed, v = 0;
    unsigned i;
    int r;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    scanConfirm(WKNW_FAILURE);
    Wk6wClock(W, 100000);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wClock(W, 106000) && W->ScanOut && !W->ScanSent);
    scanConfirm(WKNW_SUCCESS);
    CHECK(W->ScanOut && !W->ScanSent && W->BssRefresh);
    Wk6wClock(W, 107000);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(!W->ScanOut && W->ScanWanted && W->ScanWantAt == 107000);
    for (i = 0; i < W->Ctl.Count; i++)
        CHECK(W->Ctl.Queue[(W->Ctl.Head + i) % WKNW_QUEUE].Oid != WKNW_OID_DOT11_SCAN_REQUEST);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_ENUM_BSS_LIST) && !issued(WKNW_OID_DOT11_SCAN_REQUEST));
    CHECK(!Wk6wClock(W, 112999) && !Wk6wPumpReady(W));
    CHECK(Wk6wClock(W, 113000) && W->ScanOut && !W->ScanSent);
    IssuedCount = 0;
    pump(WKNW_SUCCESS);
    CHECK(issued(WKNW_OID_DOT11_SCAN_REQUEST) && W->ScanOut && W->ScanSent && W->ScanAt == 113000);
    scanConfirm(WKNW_SUCCESS);
    CHECK(!W->ScanOut);
}

/* The associated AP's entry with a full enumeration that misses it: the
 * last entries give way for it; a later empty one still lists it; and no
 * entries while every PHY is off with a reset still under way. */
static WKNW_U8 BigList[WK6W_BSS_CACHE];
static WKNW_U8 BigOut[65536];

static int listHas(const WKNW_U8 *o, const WKNW_U8 *bssid, int *last)
{
    WKNW_U32 n = rd32(o), i, at = 4, found = 0;
    for (i = 0; i < n; i++) {
        if (memcmp(o + at + 4, bssid, 6) == 0) {
            found = 1;
            *last = i + 1 == n;
        }
        at += rd32(o + at);
    }
    return (int)found;
}

static void testCurrentKept(void)
{
    WKNW_U8 ies[] = { 0, 4, 0, 0, 0, 0, 221, 24, 0, 0x50, 0xF2, 4, 1, 2, 3, 4, 5, 6, 7, 8, 9,
        10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
    WKNW_U8 b[12], other[6], small[8];
    WKNW_U32 done, needed, full, st, n = 12;
    memcpy(ies + 2, fixtureSsid2, 4);
    int r, last = 0;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    connect();
    CHECK(W->CurrentLength && memcmp(W->Current + 16, Ap, 6) == 0);
    memset(BigList, 0, 12);
    BigList[0] = 0x80; BigList[1] = 1; wr16(BigList + 2, 16);
    memcpy(other, Peer, 6);
    while (n + 64 + sizeof ies <= WK6W_BSS_CACHE) {
        other[5] = (WKNW_U8)n;
        other[4] = (WKNW_U8)(n >> 8);
        n += bssEntry(BigList + n, other, 2412, -70, 0x0401, ies, sizeof ies);
    }
    CHECK(n + W->CurrentLength > WK6W_BSS_CACHE);   /* no room left for the AP */
    wr32(BigList + 4, n - 12);
    wr32(BigList + 8, n - 12);
    BssAnswer = BigList;
    BssAnswerLength = n;
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, BigOut, sizeof BigOut, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && listHas(BigOut, Ap, &last) && last);
    full = done;
    /* the size it asks for counts the AP's entry */
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, small, sizeof small, &done, &needed, &r, &f);
    CHECK(st == WKNW_BUFFER_TOO_SHORT && needed == full);
    /* then an empty enumeration: the AP still listed */
    BssAnswer = EmptyBss;
    BssAnswerLength = sizeof EmptyBss;
    W->Now += 600001;
    upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, b, 4, &done, &needed, &r, &f);
    W->Now += 6000;
    CHECK(Wk6wClock(W, W->Now));
    pump(WKNW_SUCCESS);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, BigOut, sizeof BigOut, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && rd32(BigOut) == 1 && listHas(BigOut, Ap, &last));
    /* every PHY off while a reset is under way: none, a populated cache too */
    seedList();
    CHECK(upper(WK6W_OID_802_11_RELOAD_DEFAULTS, 1, b, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(W->Ctl.State == WKNW_BRINGUP);
    memset(b, 0, sizeof b);
    b[0] = 0x80; b[1] = 1; wr32(b + 4, 0); b[8] = 1; b[9] = 0;
    status(WKNW_STATUS_PHY_STATE_CHANGED, b, 12);
    CHECK(W->Ctl.State == WKNW_BRINGUP && W->BssLength > 12);
    st = upper(WK6W_OID_802_11_BSSID_LIST, 0, BigOut, sizeof BigOut, &done, &needed, &r, &f);
    CHECK(st == WKNW_SUCCESS && done == 4 && rd32(BigOut) == 0);
}

/* The refresh after the association finds its first entry. An entry too
 * large to keep follows, then an empty list that still needs the AP. */
static void testCurrentFirstFit(void)
{
    WKNW_U8 ssid[] = { 0, 7, 0, 0, 0, 0, 0, 0, 0 };
    static const WKNW_U8 largeIes[1100] = { 0 };
    WKNW_U32 done, needed, length, n, v = 0;
    memcpy(ssid + 2, fixtureSsid3, 7);
    int r, last = 0;
    WK6W_REQUEST f;
    fresh();
    bringUp();
    memcpy(W->Bss, EmptyBss, sizeof EmptyBss);
    n = (WKNW_U32)bssEntry(W->Bss + 12, Peer, 2437, -45, 0x0411, ssid, sizeof ssid);
    wr32(W->Bss + 4, n);
    wr32(W->Bss + 8, n);
    W->BssLength = 12 + n;
    connect();
    length = BssAnswerLength - 12;
    CHECK(W->CurrentLength == length && memcmp(W->Current, BssArray + 12, length) == 0);

    memcpy(BigList, EmptyBss, sizeof EmptyBss);
    n = (WKNW_U32)bssEntry(BigList + 12, Ap, 2437, -45, 0x0411, largeIes, sizeof largeIes);
    CHECK(n > WK6W_CURRENT_MAX);
    wr32(BigList + 4, n);
    wr32(BigList + 8, n);
    BssAnswer = BigList;
    BssAnswerLength = 12 + n;
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(W->BssLength == BssAnswerLength);
    CHECK(W->CurrentLength == length && memcmp(W->Current, BssArray + 12, length) == 0);

    BssAnswer = EmptyBss;
    BssAnswerLength = sizeof EmptyBss;
    Wk6wClock(W, W->BssRefreshedAt + 600001);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST_SCAN, 1, (WKNW_U8 *)&v, 4, &done, &needed, &r, &f) == WKNW_SUCCESS);
    CHECK(Wk6wClock(W, W->Now + 6000));
    pump(WKNW_SUCCESS);
    scanConfirm(WKNW_SUCCESS);
    pump(WKNW_SUCCESS);
    CHECK(upper(WK6W_OID_802_11_BSSID_LIST, 0, BigOut, sizeof BigOut, &done, &needed, &r, &f) == WKNW_SUCCESS &&
            rd32(BigOut) == 1 && listHas(BigOut, Ap, &last));
}

#ifdef WKN6_TRACE
static void checkPrivate(const WKNW_U8 *bytes, size_t length)
{
    char hex[9];
    size_t i;
    for (i = 0; i + 4 <= length; i++) {
        snprintf(hex, sizeof hex, "%02x%02x%02x%02x",
            bytes[i], bytes[i + 1], bytes[i + 2], bytes[i + 3]);
        CHECK(strstr(traceLog, hex) == NULL);
        snprintf(hex, sizeof hex, "%08x", rd32(bytes + i));
        CHECK(strstr(traceLog, hex) == NULL);
    }
}

static void checkTraceValue(const char *trace, const char *label, WKNW_U32 value)
{
    char line[128];
    snprintf(line, sizeof line, "WKN6T: wifi face %s=%08x\n", label, value);
    CHECK(strstr(trace, line) != NULL);
}

static const char *traceQuery(WKNW_U32 oid, WKNW_U32 capacity, WKNW_U32 status,
    WKNW_U32 bytes, int scalar)
{
    WKNW_U8 out[256] = { 0 };
    WKNW_U32 done, needed;
    int result;
    WK6W_REQUEST f;
    const char *trace = traceLog + traceLength;

    CHECK(upper(oid, 0, out, capacity, &done, &needed, &result, &f) == status);
    CHECK(result == WK6W_ANSWERED && done == bytes);
    checkTraceValue(trace, "legacy oid", oid);
    checkTraceValue(trace, "legacy status", status);
    checkTraceValue(trace, "legacy returned bytes", bytes);
    if (scalar)
        checkTraceValue(trace, "legacy answer first dword", rd32(out));
    else
        CHECK(strstr(trace, "legacy answer first dword=") == NULL);
    return trace;
}

static void testTraceTiming(void)
{
    WKNW_U8 ssid[36] = { 0 };
    WKNW_U32 done, needed, code;
    int result, kind;
    WK6W_REQUEST f;
    const char *trace;

    fresh();
    bringUp();
    captureTrace = 1;
    trace = traceLog;
    traceTick = 30;
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, NULL, 0);
    checkTraceValue(trace, "tick ms", 30);
    checkTraceValue(trace, "connect elapsed ms from ssid set", 0xFFFFFFFFu);

    trace = traceLog + traceLength;
    traceTick = 40;
    CHECK(s32(WK6W_OID_802_11_BSSID_LIST_SCAN, 0) == WKNW_SUCCESS);
    checkTraceValue(trace, "legacy oid", WK6W_OID_802_11_BSSID_LIST_SCAN);
    checkTraceValue(trace, "tick ms", 40);
    trace = traceLog + traceLength;
    traceTick = 50;
    scanConfirm(WKNW_SUCCESS);
    checkTraceValue(trace, "scan confirm status", WKNW_SUCCESS);
    checkTraceValue(trace, "tick ms", 50);

    trace = traceLog + traceLength;
    traceTick = 0xFFFFFFF0u;
    wr32(ssid, 7);
    memcpy(ssid + 4, fixtureSsid3, 7);
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, sizeof ssid, &done, &needed, &result, &f) == WKNW_SUCCESS);
    checkTraceValue(trace, "real ssid set accepted", 1);
    checkTraceValue(trace, "tick ms", 0xFFFFFFF0u);

    while ((kind = Wk6wPumpNext(W)) == WK6W_PUMP_CTL && W->Pump.Oid != WKNW_OID_DOT11_CONNECT_REQUEST)
        Wk6wPumpDone(W, WKNW_SUCCESS, W->Pump.Oid == WKNW_OID_DOT11_RESET_REQUEST ? resetConfirm(0) : 0);
    CHECK(kind == WK6W_PUMP_CTL && W->Pump.Oid == WKNW_OID_DOT11_CONNECT_REQUEST);
    trace = traceLog + traceLength;
    traceTick = 0xFFFFFFF8u;
    Wk6wTracePumpIssue(W);
    checkTraceValue(trace, "dot11 connect request oid", WKNW_OID_DOT11_CONNECT_REQUEST);
    checkTraceValue(trace, "tick ms", 0xFFFFFFF8u);
    trace = traceLog + traceLength;
    traceTick = 4;
    Wk6wTracePumpComplete(W, WKNW_SUCCESS);
    Wk6wPumpDone(W, WKNW_SUCCESS, 0);
    checkTraceValue(trace, "dot11 connect request complete status", WKNW_SUCCESS);
    checkTraceValue(trace, "dot11 connect request elapsed ms from issue", 12);
    checkTraceValue(trace, "tick ms", 4);

    statusOk(WKNW_STATUS_CONNECTION_START);
    trace = traceLog + traceLength;
    traceTick = 20;
    code = makeAssoc();
    status(WKNW_STATUS_ASSOCIATION_COMPLETION, AssocParams, code);
    checkTraceValue(trace, "association completion status", 0);
    checkTraceValue(trace, "connect elapsed ms from ssid set", 36);
    checkTraceValue(trace, "tick ms", 20);
    trace = traceLog + traceLength;
    traceTick = 21;
    statusOk(WKNW_STATUS_CONNECTION_COMPLETION);
    checkTraceValue(trace, "connection completion status", 0);
    checkTraceValue(trace, "tick ms", 21);
    trace = traceLog + traceLength;
    traceTick = 25;
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_CONNECT);
    checkTraceValue(trace, "publish media status", WK6W_STATUS_MEDIA_CONNECT);
    checkTraceValue(trace, "connect elapsed ms from ssid set", 41);
    checkTraceValue(trace, "tick ms", 25);

    captureTrace = 0;
    traceLength = 0;
    traceLog[0] = '\0';
}

static void testTrace(void)
{
    static const char keyText[] = "trace-fake-key!!";
    static const char trickSsid[] = "0123456789abcdefghijklmnopqrstuv";
    static const WKNW_U32 scalarOids[] = {
        WK6W_OID_GEN_PHYSICAL_MEDIUM, WK6W_OID_GEN_MEDIA_CONNECT_STATUS,
        WK6W_OID_802_11_INFRASTRUCTURE_MODE, WK6W_OID_802_11_AUTHENTICATION_MODE,
        WK6W_OID_802_11_ENCRYPTION_STATUS, WK6W_OID_802_11_PRIVACY_FILTER,
        WK6W_OID_802_11_NETWORK_TYPE_IN_USE, WK6W_OID_802_11_RSSI,
        WK6W_OID_802_11_POWER_MODE
    };
    WKNW_U8 ies[] = {
        0, 7, 0, 0, 0, 0, 0, 0, 0,
        48, 12, 1, 0, 0, 0x0F, 0xAC, 2, 1, 0, 0, 0x0F, 0xAC, 4,
        221, 16, 0, 0x50, 0xF2, 1, 1, 0, 0, 0x50, 0xF2, 2, 1, 0, 0, 0x50, 0xF2, 4,
        48, 15                              /* truncated IE after both valid ones */
    };
    WKNW_U8 key[48] = { 0 }, ssid[36];
    WKNW_U32 done, needed, bytes, code;
    const char *trace;
    unsigned i;
    int result;
    WK6W_REQUEST f;

    fresh();
    captureTrace = 1;
    traceTick = 500;
    bringUp();
    checkTraceValue(traceLog, "supported list face oid count", Wk6wSupportedOids(NULL, 0));
    checkTraceValue(traceLog, "dot11 scan request oid", WKNW_OID_DOT11_SCAN_REQUEST);
    checkTraceValue(traceLog, "tick ms", 500);
    trace = traceQuery(WK6W_OID_802_11_BSSID, 6, WKNW_ADAPTER_NOT_READY, 0, 0);
    checkTraceValue(trace, "answer equals connected bssid", 0);
    checkTraceValue(trace, "associated()", 0);
    checkTraceValue(trace, "association known", 0);
    memcpy(ies + 2, fixtureSsid3, 7);
    bytes = (WKNW_U32)bssEntry(W->Bss + 12, Ap, 2437, -45, 0x0411, ies, sizeof ies);
    wr32(W->Bss + 4, bytes);
    wr32(W->Bss + 8, bytes);
    W->BssLength = 12 + bytes;
    trace = traceQuery(WK6W_OID_802_11_BSSID_LIST, 256, WKNW_SUCCESS, 4 + ((116 + 12 + sizeof ies + 3) & ~3u), 1);
    checkTraceValue(trace, "legacy answer first dword", 1);
    CHECK(s32(WK6W_OID_802_11_AUTHENTICATION_MODE, WKNW_AUTH_WPA2PSK) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_ENCRYPTION_STATUS, WKNW_ENC_CCMP) == WKNW_SUCCESS);
    CHECK(s32(WK6W_OID_802_11_INFRASTRUCTURE_MODE, 0) == WKNW_NOT_SUPPORTED);
    connectWithGroup(WKNW_DOT11_CIPHER_TKIP);
    checkTraceValue(traceLog, "set ssid length is 32 (the disassociate trick)", 0);
    checkTraceValue(traceLog, "set ssid ctl state before", WKNW_IDLE);
    checkTraceValue(traceLog, "set ssid ctl state after", WKNW_CONNECTING);

    for (i = 0; i < sizeof scalarOids / sizeof scalarOids[0]; i++)
        traceQuery(scalarOids[i], 4, WKNW_SUCCESS, 4, 1);
    trace = traceQuery(WK6W_OID_802_11_SSID, 36, WKNW_SUCCESS, 36, 1);
    checkTraceValue(trace, "answer equals connected ssid", 1);
    checkTraceValue(trace, "associated()", 1);
    checkTraceValue(trace, "association known", 1);
    trace = traceQuery(WK6W_OID_802_11_BSSID, 6, WKNW_SUCCESS, 6, 0);
    checkTraceValue(trace, "answer equals connected bssid", 1);
    checkTraceValue(trace, "associated()", 1);
    checkTraceValue(trace, "association known", 1);
    traceQuery(WK6W_OID_802_11_CONFIGURATION, 32, WKNW_SUCCESS, 32, 0);
    traceQuery(WK6W_OID_802_11_SUPPORTED_RATES, 8, WKNW_SUCCESS, 8, 0);
    traceQuery(WK6W_OID_802_11_SUPPORTED_RATES, 16, WKNW_SUCCESS, 16, 0);
    trace = traceQuery(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 256, WKNW_SUCCESS, 56, 0);
    checkTraceValue(trace, "association request ie bytes", 13);
    checkTraceValue(trace, "association response ie bytes", 3);
    checkTraceValue(trace, "association ie lengths fit", 1);
    trace = traceQuery(WK6W_OID_802_11_ASSOCIATION_INFORMATION, 30, WKNW_BUFFER_TOO_SHORT, 0, 0);
    checkTraceValue(trace, "association ie lengths fit", 0);
    CHECK(strstr(trace, "legacy refused oid=0d01011f status=c0010016\n") != NULL);

    wr32(key, sizeof key);
    wr32(key + 4, 0x40000000u);
    wr32(key + 8, sizeof keyText - 1);
    memcpy(key + 12, Ap, sizeof Ap);
    memcpy(key + 32, keyText, sizeof keyText - 1);
    trace = traceLog + traceLength;
    traceTick = 525;
    CHECK(upper(WK6W_OID_802_11_ADD_KEY, 1, key, sizeof key, &done, &needed, &result, &f) ==
        WKNW_SUCCESS && result == WK6W_FORWARD);
    checkTraceValue(trace, "tick ms", 525);
    CHECK(Wk6wForwardDone(W, &f, WKNW_NOT_SUPPORTED, &done, &needed) == WKNW_NOT_SUPPORTED);
    wr32(ssid, sizeof ssid - 4);
    memcpy(ssid + 4, trickSsid, sizeof ssid - 4);
    trace = traceLog + traceLength;
    traceTick = 540;
    CHECK(upper(WK6W_OID_802_11_SSID, 1, ssid, sizeof ssid, &done, &needed, &result, &f) ==
        WKNW_SUCCESS);
    checkTraceValue(trace, "set ssid length is 32 (the disassociate trick)", 1);
    checkTraceValue(trace, "set ssid ctl state before", WKNW_CONNECTED);
    checkTraceValue(trace, "set ssid ctl state after", WKNW_LEAVING);
    checkTraceValue(trace, "tick ms", 540);
    CHECK(strstr(trace, "real ssid set accepted=") == NULL);
    trace = traceLog + traceLength;
    traceTick = 545;
    CHECK(nextInd(&code) && code == WK6W_STATUS_MEDIA_DISCONNECT);
    checkTraceValue(trace, "publish media status", WK6W_STATUS_MEDIA_DISCONNECT);
    checkTraceValue(trace, "connect elapsed ms from ssid set", 45);
    checkTraceValue(trace, "tick ms", 545);
    captureTrace = 0;

    CHECK(strstr(traceLog, "bss returned entries=00000001\n") != NULL);
    CHECK(strstr(traceLog, "bss rsn present=00000001\n") != NULL);
    CHECK(strstr(traceLog, "bss wpa present=00000001\n") != NULL);
    CHECK(strstr(traceLog, "bss group suite type=00000002\n") != NULL);
    CHECK(strstr(traceLog, "bss pairwise suite type=00000004\n") != NULL);
    CHECK(strstr(traceLog, "set ssid length=00000007\n") != NULL);
    CHECK(strstr(traceLog, "dot11 requested auth=00000007\n") != NULL);
    CHECK(strstr(traceLog, "dot11 requested pairwise cipher=00000004\n") != NULL);
    CHECK(strstr(traceLog, "mixed policy accepted=00000001\n") != NULL);
    CHECK(strstr(traceLog, "add key bytes=00000010\n") != NULL);
    CHECK(strstr(traceLog, "forwarded status=c00000bb\n") != NULL);
    CHECK(strstr(traceLog, "legacy refused oid=0d010108 status=c00000bb\n") != NULL);
    CHECK(strstr(traceLog, "legacy refused oid=0d01011d status=c00000bb\n") != NULL);
    CHECK(strstr(traceLog, "publish link state=00000000\n") != NULL);
    CHECK(strstr(traceLog, "publish link state=00000001\n") != NULL);
    CHECK(strstr(traceLog, fixtureSsid3) == NULL);
    CHECK(strstr(traceLog, keyText) == NULL);
    CHECK(strstr(traceLog, trickSsid) == NULL);
    checkPrivate((const WKNW_U8 *)fixtureSsid3, 7);
    checkPrivate((const WKNW_U8 *)keyText, sizeof keyText - 1);
    checkPrivate((const WKNW_U8 *)trickSsid, sizeof trickSsid - 1);
    checkPrivate(Ap, sizeof Ap);
    checkPrivate(Own, sizeof Own);
}
#endif

int main(void)
{
    WifiFixture(fixtureSsid1, 3, 1);
    WifiFixture(fixtureSsid2, 4, 2);
    WifiFixture(fixtureSsid3, 7, 3);
    WifiFixture(fixtureSsid4, 3, 4);
    testBringUp();
    testScanAndList();
    testOwnScans();
    testBssidStartsAttempt();
    testListAndKeys();
    testCarriedKeyId();
    testFirstScanRefused();
    testUnsentScanWaits();
    testConnectEndsAskedScan();
    testConnectedScans();
    testConnectedScanNeverRefreshed();
    testResetDiscardsPendingScanRefresh();
    testResetTakenOverByConnect(1);
    testResetTakenOverByConnect(0);
    testDisassociateAfterConnectReset(0);
    testDisassociateAfterConnectReset(1);
    testConnectedScanEmptyCache();
    testConnectedScanCeiling();
    testConnectedScanRetry(1);
    testConnectedScanRetry(0);
    testConnectedScanAfterConnectReset(0);
    testConnectedScanAfterConnectReset(1);
    testConnectedScanFreshAcrossWrap();
    testConnectedScanClockWrap();
    testConnectedFirstScan();
    testSuppressedScanAlreadyDropped();
    testUnsentScanRoam();
    testUnsentScanConfirmRoam();
    testOldScanRefusedRoam();
    testUnsentScanConfirmAllowed();
    testCurrentKept();
    testCurrentFirstFit();
    testConnectOpen();
    testWpa2Keys();
    testTkipGroup();
    testWep();
    testCapabilityAndPmkid();
    testIndications();
    testUpperEdges();
    testFrames();
    testEncapTable();
    testScanConfirms();
    testKeyAssociation();
    testKeyWaitsForEapol();
    testNoScanInHandshake();
    testOpenAuthOmitted();
    testDoorRoams();
    testStaticKeys();
    testWepLatch();
    testPmkidAfterReset();
    testConnectAvailable();
#ifdef WKN6_TRACE
    testTraceTiming();
    testTrace();
#endif
    testHeldSsid();
    free(W);
    if (failures) {
        printf("wkn6wglue_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("wkn6wglue_test: OK\n");
    return 0;
}
