/* Host test of wkwlpure.c: initial HELLO, OID sizes and supported list,
 * driver_ndis.c's scan, capability and association layouts, mode matching,
 * station security elements, NDIS key layouts and readback, privacy and
 * destination filters, control validation, MIC indications, event ordering,
 * queue overflow, automatic joins, halt and work notification (record 0036,
 * section 5; docs/testing/wpa-test-miniport.md).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "wifi_fixture.h"
#include "wkwlpure.h"

static int checks, failures;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)
static WKWL_STATE s;
static WKWL_U8 b[4096], f[256];
static WKWL_U32 done, needed;
static const WKWL_U8 me[6] = {2, 0x11, 0x22, 0x33, 0x44, 0x55};
static const WKWL_U8 bc[6] = {255, 255, 255, 255, 255, 255};
static const WKWL_U8 rsn[] = {0x30, 0x14, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 4, 1, 0, 0, 15, 172, 2, 0, 0};
static const WKWL_U8 wpa[] = {0xdd, 0x16, 0, 80, 242, 1, 1, 0, 0, 80, 242, 2, 1, 0, 0, 80, 242, 2, 1, 0, 0, 80, 242, 2};
static WKWL_U32 le(const WKWL_U8 *p)
{
    return p[0] | ((WKWL_U32)p[1] << 8) | ((WKWL_U32)p[2] << 16) | ((WKWL_U32)p[3] << 24);
}
static WKWL_U32 be(const WKWL_U8 *p)
{
    return ((WKWL_U32)p[0] << 24) | ((WKWL_U32)p[1] << 16) | ((WKWL_U32)p[2] << 8) | p[3];
}
static void put(WKWL_U8 *p, WKWL_U32 v)
{
    p[0] = (WKWL_U8)v; p[1] = (WKWL_U8)(v >> 8); p[2] = (WKWL_U8)(v >> 16); p[3] = (WKWL_U8)(v >> 24);
}
static WKWL_U32 query(WKWL_U32 oid) { return WkwlQuery(&s, oid, b, sizeof b, &done, &needed); }
static WKWL_U32 set(WKWL_U32 oid, const WKWL_U8 *p, WKWL_U32 n)
{
    return WkwlSet(&s, oid, p, n, &done, &needed);
}
static WKWL_U32 set32(WKWL_U32 oid, WKWL_U32 v)
{
    WKWL_U8 p[4]; put(p, v); return set(oid, p, 4);
}
static WKWL_U32 value(WKWL_U32 oid)
{
    CHECK(query(oid) == WKWL_SUCCESS); CHECK(done == 4); return le(b);
}
static void drain(void) { while (WkwlTakeControl(&s, f, sizeof f)) {} }
static char networkSsids[WKWL_NETS][33];
static char unmatchedSsid[10];

static void begin(void) { WkwlInit(&s, me, networkSsids); drain(); }
static void ssid(const char *name)
{
    WKWL_U8 p[36] = {0};
    put(p, (WKWL_U32)strlen(name)); memcpy(p + 4, name, strlen(name));
    CHECK(set(WKWL_OID_802_11_SSID, p, sizeof p) == WKWL_SUCCESS);
}
static void modes(WKWL_U32 auth, WKWL_U32 enc)
{
    CHECK(set32(WKWL_OID_802_11_AUTHENTICATION_MODE, auth) == WKWL_SUCCESS);
    CHECK(set32(WKWL_OID_802_11_ENCRYPTION_STATUS, enc) == WKWL_SUCCESS);
}
static void joined(unsigned i)
{
    begin(); CHECK(WkwlAutoJoin(&s, i) == 0);
    CHECK(WkwlTakeEvents(&s) == WKWL_EV_CONNECT); drain();
}
static unsigned control(unsigned kind)
{
    unsigned n = WkwlTakeControl(&s, f, sizeof f);
    CHECK(n >= 60); CHECK(f[19] == kind); return n;
}
static void reason(unsigned why)
{
    control(WKWL_W_DISASSOC); CHECK(f[28] == why);
}
/* Bounds-checked element walking as driver_ndis.c consumes the byte layouts. */
static const WKWL_U8 *ie(const WKWL_U8 *p, unsigned n, unsigned id)
{
    while (n >= 2) {
        unsigned l = 2u + p[1];
        CHECK(l <= n); if (l > n) return NULL;
        if (p[0] == id) return p;
        p += l; n -= l;
    }
    CHECK(n == 0); return NULL;
}
static void initial(void)
{
    unsigned i;
    WkwlInit(&s, me, networkSsids);
    CHECK(WkwlHasWork(&s)); CHECK(!s.Associated);
    CHECK(WkwlTakeEvents(&s) == 0);
    CHECK(value(WKWL_OID_GEN_MEDIA_CONNECT_STATUS) == 1);
    CHECK(WkwlTakeControl(&s, f, 59) == 0); CHECK(s.CtrlCount == 1);
    CHECK(control(WKWL_W_HELLO) == 60);
    CHECK(!memcmp(f, bc, 6)); CHECK(!memcmp(f + 6, me, 6));
    CHECK(f[12] == 0x88 && f[13] == 0xb5);
    CHECK(!memcmp(f + 14, "WKWL", 4) && f[18] == 1);
    CHECK(f[20] == 0 && f[21] == 10);
    CHECK(!memcmp(f + 22, me, 6)); CHECK(be(f + 28) == 0x10000);
    for (i = 32; i < 60; ++i) CHECK(f[i] == 0);
    CHECK(WkwlTakeControl(&s, f, sizeof f) == 0); CHECK(!WkwlHasWork(&s));
}
static void queries(void)
{
    WKWL_U8 list[512];
    unsigned i, j, count, n;
    WKWL_U32 st, oid;
    /* All declared OIDs are independently enumerated, including set-only ones. */
    static const WKWL_U32 candidates[] = {
        0x10101,0x10102,0x10103,0x10104,0x10105,0x10106,0x10107,0x10108,
        0x10109,0x1010a,0x1010b,0x1010c,0x1010d,0x1010e,0x1010f,0x10110,
        0x10111,0x10112,0x10113,0x10114,0x10115,0x10116,0x10202,
        0x20101,0x20102,0x20103,0x20104,0x20105,
        0x1010101,0x1010102,0x1010103,0x1010104,0x1020101,0x1020102,0x1020103,
        0xd010101,0xd010102,0xd010203,0xd010204,0xd010206,0xd010108,
        0xd01020e,0xd010211,0xd010113,0xd010114,0xd010115,0xd010118,
        0xd010119,0xd01011a,0xd01011b,0xd01011d,0xd01011e,0xd01011f,
        0xd010122,0xd010123,0xd010217
    };
    static const WKWL_U32 setOnly[] = {
        WKWL_OID_GEN_PROTOCOL_OPTIONS, WKWL_OID_802_11_ADD_WEP, WKWL_OID_802_11_REMOVE_WEP,
        WKWL_OID_802_11_DISASSOCIATE, WKWL_OID_802_11_PRIVACY_FILTER, WKWL_OID_802_11_BSSID_LIST_SCAN,
        WKWL_OID_802_11_ADD_KEY, WKWL_OID_802_11_REMOVE_KEY
    };
    begin();
    CHECK(query(WKWL_OID_GEN_SUPPORTED_LIST) == WKWL_SUCCESS);
    CHECK(done <= sizeof list && done % 4 == 0);
    count = done / 4; memcpy(list, b, done);
    for (i = 0; i < count; ++i) {
        oid = le(list + 4 * i); st = query(oid);
        /* The list names the set-only OIDs too; a query refuses exactly those. */
        for (j = 0; j < sizeof setOnly / sizeof setOnly[0] && setOnly[j] != oid; ++j) {}
        if (j < sizeof setOnly / sizeof setOnly[0]) {
            CHECK(st == WKWL_INVALID_OID);
            continue;
        }
        if (st != WKWL_SUCCESS && st != WKWL_ADAPTER_NOT_READY)
            printf("listed OID %08x returned %08x\n", oid, st);
        CHECK(st == WKWL_SUCCESS || st == WKWL_ADAPTER_NOT_READY);
        if (st != WKWL_SUCCESS || !done || oid == WKWL_OID_802_11_BSSID_LIST) continue;
        n = done;
        CHECK(WkwlQuery(&s, oid, b, n - 1, &done, &needed) == WKWL_INVALID_LENGTH);
        CHECK(needed == n && done == 0);
    }
    for (i = 0; i < sizeof candidates / sizeof candidates[0]; ++i) {
        st = query(candidates[i]);
        if (st == WKWL_INVALID_OID) continue;
        for (j = 0; j < count && le(list + 4 * j) != candidates[i]; ++j) {}
        CHECK(j < count);
    }
    CHECK(query(0xdeadbeefu) == WKWL_INVALID_OID);
    CHECK(value(WKWL_OID_GEN_PHYSICAL_MEDIUM) == 1);
    /* NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA, _TRANSFERS_NOT_PEND, _NO_LOOPBACK. */
    CHECK(value(WKWL_OID_GEN_MAC_OPTIONS) == 0x0Du);
    CHECK(query(WKWL_OID_802_3_PERMANENT_ADDRESS) == WKWL_SUCCESS && done == 6 && !memcmp(b, me, 6));
    CHECK(query(WKWL_OID_802_3_CURRENT_ADDRESS) == WKWL_SUCCESS && done == 6 && !memcmp(b, me, 6));
    CHECK(query(WKWL_OID_802_11_SSID) == WKWL_SUCCESS && done == 36 && le(b) == 0);
    CHECK(query(WKWL_OID_802_11_BSSID) == WKWL_ADAPTER_NOT_READY);
    CHECK(query(WKWL_OID_802_11_RSSI) == WKWL_ADAPTER_NOT_READY);
}
static void scan(void)
{
    unsigned i, pos, total, n, il;
    const WKWL_U8 *p, *e, *r, *v;
    static const char *names[] = {networkSsids[0], networkSsids[1], networkSsids[2], networkSsids[3], networkSsids[4], networkSsids[5]};
    begin();
    CHECK(WkwlQuery(&s, WKWL_OID_802_11_BSSID_LIST, b, 3, &done, &needed) == WKWL_BUFFER_TOO_SHORT);
    total = needed; CHECK(total > 4 && total <= sizeof b && done == 0);
    CHECK(WkwlQuery(&s, WKWL_OID_802_11_BSSID_LIST, b, total - 1, &done, &needed) == WKWL_BUFFER_TOO_SHORT && needed == total);
    CHECK(query(WKWL_OID_802_11_BSSID_LIST) == WKWL_SUCCESS);
    CHECK(done == total && le(b) == 6);
    pos = 4;
    for (i = 0; i < 6; ++i) {
        CHECK(pos + 116 <= total); if (pos + 116 > total) break;
        p = b + pos; n = le(p); il = le(p + 112);
        CHECK(n % 4 == 0 && n >= 128 && n <= total - pos);
        CHECK(il >= 12 && il <= n - 116);
        if (n < 128 || n > total - pos || il < 12 || il > n - 116) break;
        CHECK(le(p + 12) == strlen(names[i]) && !memcmp(p + 16, names[i], strlen(names[i])));
        CHECK(!memcmp(p + 4, WkwlNet(i)->Bssid, 6));
        CHECK(p[4] == 2 && p[9] == i + 1);
        CHECK(le(p + 48) == (i != 4));
        e = ie(p + 128, il - 12, 0);
        CHECK(e && e[1] == strlen(names[i]) && !memcmp(e + 2, names[i], strlen(names[i])));
        r = ie(p + 128, il - 12, 0x30); v = ie(p + 128, il - 12, 0xdd);
        CHECK((r != NULL) == (i == 0 || i == 2 || i == 3));
        CHECK((v != NULL) == (i == 1));
        if (v) CHECK(v[1] >= 4 && !memcmp(v + 2, "\x00\x50\xf2\x01", 4));
        if (r) {
            CHECK(r[1] >= 20); CHECK(r[14] == (i == 2 ? 2 : 1) && r[15] == 0);
            CHECK(!memcmp(r + 16, i == 3 ? "\x00\x0f\xac\x08" : "\x00\x0f\xac\x02", 4));
            if (i == 2) CHECK(r[1] >= 24 && !memcmp(r + 20, "\x00\x0f\xac\x08", 4));
        }
        pos += n;
    }
    CHECK(i == 6 && pos == total);
}
static void capability(void)
{
    unsigned i;
    static const unsigned auth[] = {3, 4, 1, 0};
    static const unsigned enc[] = {6, 4, 0, 1}, shown[] = {7, 5, 2, 1};
    static const unsigned pairs[][2] = {{0,1},{0,0},{1,0},{4,4},{7,6}};
    begin();
    for (i = 0; i < 4; ++i) {
        CHECK(set32(WKWL_OID_802_11_AUTHENTICATION_MODE, auth[i]) == WKWL_SUCCESS);
        CHECK(value(WKWL_OID_802_11_AUTHENTICATION_MODE) == auth[i]);
        CHECK(set32(WKWL_OID_802_11_ENCRYPTION_STATUS, enc[i]) == WKWL_SUCCESS);
        CHECK(value(WKWL_OID_802_11_ENCRYPTION_STATUS) == shown[i]);
    }
    CHECK(set32(WKWL_OID_802_11_AUTHENTICATION_MODE, 8) == WKWL_INVALID_DATA);
    CHECK(set32(WKWL_OID_802_11_AUTHENTICATION_MODE, 0xffffffffu) == WKWL_INVALID_DATA);
    for (i = 2; i <= 8; ++i) if (i != 4 && i != 6)
        CHECK(set32(WKWL_OID_802_11_ENCRYPTION_STATUS, i) == WKWL_INVALID_DATA);
    CHECK(query(WKWL_OID_802_11_CAPABILITY) == WKWL_SUCCESS);
    CHECK(le(b) == done && done == 56 && le(b + 4) == 2 && le(b + 12) == 5);
    for (i = 0; i < 5; ++i) CHECK(le(b + 16 + 8*i) == pairs[i][0] && le(b + 20 + 8*i) == pairs[i][1]);
}
static void association(void)
{
    unsigned i, a, enc, l, req, total;
    static const WKWL_U32 fixed[] = {WKWL_OID_802_11_BSSID, WKWL_OID_802_11_SSID, WKWL_OID_802_11_RSSI};
    const WKWL_U8 *e;
    begin(); modes(7, 6); ssid(networkSsids[0]);
    CHECK(s.Associated && s.Net == 0); CHECK(WkwlHasWork(&s));
    control(WKWL_W_ASSOC);
    CHECK(!memcmp(f, WkwlNet(0)->Bssid, 6) && !memcmp(f + 6, me, 6));
    CHECK(!memcmp(f + 22, WkwlNet(0)->Bssid, 6));
    CHECK(f[28] == 7 && f[29] == 6 && f[30] == 9 && !memcmp(f + 31, networkSsids[0], 9));
    CHECK(f[40] == sizeof rsn && !memcmp(f + 41, rsn, sizeof rsn));
    CHECK(WkwlHasWork(&s)); CHECK(value(WKWL_OID_GEN_MEDIA_CONNECT_STATUS) == 1);
    CHECK(WkwlTakeEvents(&s) == WKWL_EV_CONNECT); CHECK(WkwlTakeEvents(&s) == 0);
    CHECK(value(WKWL_OID_GEN_MEDIA_CONNECT_STATUS) == 0); CHECK(!WkwlHasWork(&s));
    CHECK(query(WKWL_OID_802_11_BSSID) == WKWL_SUCCESS && done == 6 && !memcmp(b, WkwlNet(0)->Bssid, 6));
    CHECK(query(WKWL_OID_802_11_SSID) == WKWL_SUCCESS && done == 36 && le(b) == strlen(networkSsids[0]) && !memcmp(b + 4, networkSsids[0], strlen(networkSsids[0])));
    CHECK(value(WKWL_OID_802_11_RSSI) == (WKWL_U32)-40);
    for (i = 0; i < sizeof fixed / sizeof fixed[0]; ++i) {
        CHECK(query(fixed[i]) == WKWL_SUCCESS); l = done;
        CHECK(WkwlQuery(&s, fixed[i], b, l - 1, &done, &needed) == WKWL_INVALID_LENGTH);
        CHECK(needed == l && done == 0);
    }
    CHECK(query(WKWL_OID_802_11_ASSOCIATION_INFORMATION) == WKWL_SUCCESS);
    total = done; req = le(b + 16);
    CHECK(le(b) == 40 && le(b + 20) == 40 && le(b + 36) == 40 + req);
    /* Its fixed fields: those available, the current access point's address. */
    CHECK(b[4] == 7 && !memcmp(b + 10, WkwlNet(0)->Bssid, 6));
    CHECK(le(b + 32) + le(b + 36) == total && req <= total - 40);
    e = ie(b + 40, req, 0x30); CHECK(e && !memcmp(e, rsn, sizeof rsn));
    CHECK(WkwlQuery(&s, WKWL_OID_802_11_ASSOCIATION_INFORMATION, b, total - 1, &done, &needed) == WKWL_BUFFER_TOO_SHORT && needed == total);
    ssid(networkSsids[0]); reason(3); control(WKWL_W_ASSOC);
    CHECK(WkwlTakeEvents(&s) == (WKWL_EV_DISCONNECT | WKWL_EV_CONNECT));
    CHECK(WkwlTakeEvents(&s) == 0);
    ssid(""); reason(6); CHECK(!s.Associated); CHECK(WkwlTakeEvents(&s) == WKWL_EV_DISCONNECT);
    begin(); modes(4, 4); ssid(networkSsids[1]); control(WKWL_W_ASSOC);
    l = f[30]; CHECK(s.Associated && f[31+l] == sizeof wpa && !memcmp(f + 32+l, wpa, sizeof wpa));
    begin(); modes(7, 6); ssid(networkSsids[2]); CHECK(s.Associated && s.Net == 2);
    control(WKWL_W_ASSOC); l = f[30]; CHECK(f[31+l] == sizeof rsn && !memcmp(f + 32+l, rsn, sizeof rsn));
    for (a = 0; a <= 7; ++a) for (enc = 0; enc <= 6; ++enc) {
        if (enc != 0 && enc != 1 && enc != 4 && enc != 6) continue;
        begin(); modes(a, enc); ssid(networkSsids[3]);
        CHECK(!s.Associated && WkwlTakeEvents(&s) == 0); control(WKWL_W_REFUSED);
    }
    begin(); modes(7, 4); ssid(networkSsids[0]); CHECK(!s.Associated); control(WKWL_W_REFUSED);
    begin(); modes(0, 1); ssid(networkSsids[4]); CHECK(s.Associated && s.Net == 4);
    begin(); modes(0, 0); ssid(networkSsids[5]); CHECK(s.Associated && s.Net == 5);
    begin(); modes(7, 6); ssid(unmatchedSsid); CHECK(!s.Associated && !WkwlHasWork(&s));
    CHECK(set(WKWL_OID_802_11_BSSID, WkwlNet(1)->Bssid, 6) == WKWL_SUCCESS);
    ssid(networkSsids[0]); CHECK(!s.Associated && !WkwlHasWork(&s));
    CHECK(set(WKWL_OID_802_11_BSSID, bc, 6) == WKWL_SUCCESS);
    ssid(networkSsids[0]); CHECK(s.Associated);
    for (i = 0; i <= 6; ++i) {
        begin(); CHECK(WkwlAutoJoin(&s, i) == (i == 3 || i == 6 ? -1 : 0));
        CHECK(s.Associated == (i != 3 && i != 6));
    }
    CHECK(WkwlNet(6) == NULL);
    joined(0); WkwlHalt(&s); reason(4); CHECK(WkwlTakeEvents(&s) == WKWL_EV_DISCONNECT);
}
/* driver_ndis.c: aligned KeyRSC at 24, material at 32, exact Length. */
static void key(WKWL_U8 *p, unsigned index, unsigned len, const WKWL_U8 *ap)
{
    unsigned i;
    memset(p, 0xa5, 64); put(p, 32 + len); put(p + 4, index); put(p + 8, len);
    memcpy(p + 12, ap, 6);
    for (i = 0; i < 8; ++i) p[24+i] = (WKWL_U8)(0x10+i);
    for (i = 0; i < len; ++i) p[32+i] = (WKWL_U8)(0x80+i);
}
static void install(void)
{
    WKWL_U8 p[64]; key(p, 0xe0000000u, 16, WkwlNet(0)->Bssid);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_SUCCESS);
}
static void keys(void)
{
    WKWL_U8 p[64], r[14] = {0}; unsigned i, len;
    joined(0); key(p, 0xe0000000u, 16, WkwlNet(0)->Bssid);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_SUCCESS && done == 48);
    control(WKWL_W_KEY); CHECK(!memcmp(f + 22, WkwlNet(0)->Bssid, 6));
    CHECK(be(f + 28) == 0xe0000000u && f[32] == 0 && f[41] == 16);
    CHECK(!memcmp(f + 33, p + 24, 8) && !memcmp(f + 42, p + 32, 16));
    CHECK(value(WKWL_OID_802_11_ENCRYPTION_STATUS) == 6);
    key(p, 0xc0000000u, 16, WkwlNet(1)->Bssid);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_INVALID_DATA);
    key(p, 0xc0000001u, 16, WkwlNet(0)->Bssid);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_INVALID_DATA);
    key(p, 0xa0000001u, 16, bc);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_SUCCESS);
    control(WKWL_W_KEY); CHECK(be(f + 28) == 0xa0000001u && !memcmp(f + 33, p + 24, 8));
    CHECK(s.Keys[2].Valid && !memcmp(s.Keys[2].Rsc, p + 24, 8));
    key(p, 0xc0000000u, 7, WkwlNet(0)->Bssid);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 39) == WKWL_INVALID_DATA);
    key(p, 0xc0000000u, 16, WkwlNet(0)->Bssid); put(p, 47);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_INVALID_DATA);
    put(p, 48);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 47) == WKWL_INVALID_LENGTH && needed == 48);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 31) == WKWL_INVALID_LENGTH && needed == 32);
    put(r, 14); put(r + 4, 0x40000000); memcpy(r + 8, WkwlNet(0)->Bssid, 6);
    CHECK(set(WKWL_OID_802_11_REMOVE_KEY, r, 13) == WKWL_INVALID_LENGTH && needed == 14);
    CHECK(set(WKWL_OID_802_11_REMOVE_KEY, r, 14) == WKWL_SUCCESS && done == 14 && !s.Keys[0].Valid);
    control(WKWL_W_KEYDEL); CHECK(be(f + 28) == 0x40000000 && f[32] == 0);
    CHECK(value(WKWL_OID_802_11_ENCRYPTION_STATUS) == 7);
    CHECK(set32(WKWL_OID_802_11_INFRASTRUCTURE_MODE, 1) == WKWL_SUCCESS);
    reason(2); CHECK(!s.Associated); for (i = 0; i < 5; ++i) CHECK(!s.Keys[i].Valid);
    CHECK(WkwlTakeEvents(&s) == WKWL_EV_DISCONNECT);
    CHECK(set(WKWL_OID_802_11_ADD_KEY, p, 48) == WKWL_INVALID_DATA);
    joined(5);
    for (len = 5; len <= 13; len += 8) {
        memset(p, 0, sizeof p); put(p, 12 + len); put(p + 4, 0x80000001u); put(p + 8, len);
        for (i = 0; i < len; ++i) p[12+i] = (WKWL_U8)(i+1);
        CHECK(set(WKWL_OID_802_11_ADD_WEP, p, 12 + len) == WKWL_SUCCESS);
        CHECK(value(WKWL_OID_802_11_ENCRYPTION_STATUS) == 0);
        control(WKWL_W_KEY); CHECK(be(f + 28) == 0x80000001u && f[32] == 1 && f[41] == len && !memcmp(f + 42, p + 12, len));
        CHECK(set32(WKWL_OID_802_11_REMOVE_WEP, 1) == WKWL_SUCCESS);
        control(WKWL_W_KEYDEL); CHECK(be(f + 28) == 1 && f[32] == 1 && !s.Keys[2].Valid);
        CHECK(value(WKWL_OID_802_11_ENCRYPTION_STATUS) == 2);
    }
    CHECK(set(WKWL_OID_802_11_DISASSOCIATE, NULL, 0) == WKWL_SUCCESS);
    reason(1); CHECK(WkwlTakeEvents(&s) == WKWL_EV_DISCONNECT);
    /* A WEP key given before the SSID stays over the association it joins
     * (driver_ndis.c's order); a pairwise key does not stay over a new one. */
    joined(5);
    memset(p, 0, sizeof p); put(p, 17); put(p + 4, 0x80000000u); put(p + 8, 5);
    CHECK(set(WKWL_OID_802_11_ADD_WEP, p, 17) == WKWL_SUCCESS); drain();
    ssid(networkSsids[5]); CHECK(s.Associated && s.Keys[1].Valid && s.Keys[1].Kind == WKWL_KEY_WEP);
    CHECK(value(WKWL_OID_802_11_ENCRYPTION_STATUS) == 0);
    joined(0); install(); CHECK(s.Keys[0].Valid);
    ssid(networkSsids[0]); CHECK(s.Associated && !s.Keys[0].Valid);
}
static void frame(WKWL_U8 *p, const WKWL_U8 *dst, unsigned type)
{
    memset(p, 0, 64); memcpy(p, dst, 6); memcpy(p + 6, WkwlNet(0)->Bssid, 6);
    p[12] = (WKWL_U8)(type >> 8); p[13] = (WKWL_U8)type;
}
static void filter(unsigned v) { CHECK(set32(WKWL_OID_GEN_CURRENT_PACKET_FILTER, v) == WKWL_SUCCESS); }
static void frames(void)
{
    WKWL_U8 p[256], mc[198] = {1,0,94,0,0,1};
    unsigned i;
    static const unsigned types[] = {0x0800, 0x888e, 0x88b5};
    begin();
    for (i = 0; i < sizeof types / sizeof types[0]; ++i) {
        frame(p, me, types[i]);
        CHECK(WkwlFrameOut(&s, p, 64) == 0);
        CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    }
    joined(0); filter(1); frame(p, me, 0x0800);
    CHECK(WkwlFrameOut(&s, p, 64) == 0); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    frame(p, me, 0x888e); CHECK(WkwlFrameOut(&s, p, 64) == 1);
    CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    install(); frame(p, me, 0x0800);
    CHECK(WkwlFrameOut(&s, p, 64) == 1); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    frame(p, me, 0x88b5); CHECK(WkwlFrameOut(&s, p, 64) == 0);
    CHECK(WkwlFrameOut(&s, p, 13) == 0); CHECK(WkwlFrameIn(&s, p, 13) == WKWL_IN_DROP);
    joined(4); frame(p, me, 0x0800); filter(0); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    filter(1); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    p[5] ^= 1; CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    frame(p, bc, 0x0800); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    filter(8); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    frame(p, mc, 0x0800); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    filter(4); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    filter(2); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    CHECK(set(WKWL_OID_802_3_MULTICAST_LIST, mc, 6) == WKWL_SUCCESS);
    CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    p[5] ^= 1; CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
    CHECK(set(WKWL_OID_802_3_MULTICAST_LIST, mc, 198) == WKWL_MULTICAST_FULL);
    CHECK(set(WKWL_OID_802_3_MULTICAST_LIST, mc, 7) == WKWL_INVALID_LENGTH);
    filter(32); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    frame(p, me, 0x0800); p[5] ^= 1; CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
    frame(p, bc, 0x0800); CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_INDICATE);
}
static void incoming(WKWL_U8 *p, unsigned kind, unsigned len)
{
    frame(p, me, 0x88b5); memcpy(p + 14, "WKWL", 4); p[18] = 1;
    p[19] = (WKWL_U8)kind; p[20] = 0; p[21] = (WKWL_U8)len;
}
static void controls(void)
{
    WKWL_U8 p[64]; unsigned i, ev;
    joined(0);
    for (i = 0; i < 5; ++i) {
        incoming(p, 0x81, 1); p[22] = 1;
        if (i == 0) p[11] ^= 1;
        if (i == 1) p[5] ^= 1;
        if (i == 2) p[14] ^= 1;
        if (i == 3) p[18] = 2;
        if (i == 4) p[21] = 43;
        CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_DROP);
        CHECK(s.Associated && WkwlTakeEvents(&s) == 0 && s.CtrlCount == 0);
    }
    for (i = 0; i < 2; ++i) {
        ev = i ? WKWL_EV_MIC_GROUP : WKWL_EV_MIC_PAIRWISE;
        incoming(p, 0x82, 4); p[25] = (WKWL_U8)(i ? 14 : 6);
        CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_CONTROL); CHECK(WkwlHasWork(&s));
        CHECK(WkwlTakeEvents(&s) == ev && WkwlTakeEvents(&s) == 0);
        CHECK(WkwlMicStatus(&s, ev, b, 19) == 0);
        CHECK(WkwlMicStatus(&s, ev, b, sizeof b) == 20);
        CHECK(le(b) == 0 && le(b + 4) == 16 && !memcmp(b + 8, WkwlNet(0)->Bssid, 6));
        CHECK(le(b + 16) == (i ? 14u : 6u));
    }
    incoming(p, 0x81, 1); p[22] = 1;
    CHECK(WkwlFrameIn(&s, p, 64) == WKWL_IN_CONTROL);
    CHECK(!s.Associated && WkwlHasWork(&s));
    CHECK(WkwlTakeEvents(&s) == WKWL_EV_DISCONNECT);
    CHECK(WkwlTakeControl(&s, f, sizeof f) == 0 && !WkwlHasWork(&s));
    CHECK(WkwlMicStatus(&s, WKWL_EV_MIC_GROUP, b, sizeof b) == 0);
}
static void queue(void)
{
    unsigned i;
    begin();
    /* Removing keys queues distinguishable reports without an association. */
    for (i = 0; i < 9; ++i) CHECK(set32(WKWL_OID_802_11_REMOVE_WEP, i % 4) == WKWL_SUCCESS);
    CHECK(s.CtrlCount == 8 && s.CtrlLost == 1);
    CHECK(WkwlTakeControl(&s, f, 59) == 0 && s.CtrlCount == 8);
    for (i = 0; i < 8; ++i) { control(WKWL_W_KEYDEL); CHECK(be(f + 28) == i % 4); }
    CHECK(!WkwlHasWork(&s));
    for (i = 0; i < 24; ++i) {
        CHECK(set32(WKWL_OID_802_11_REMOVE_WEP, i % 4) == WKWL_SUCCESS);
        control(WKWL_W_KEYDEL); CHECK(be(f + 28) == i % 4);
    }
    CHECK(!WkwlHasWork(&s));
}
int main(void)
{
    static const unsigned lengths[WKWL_NETS] = { 9, 8, 10, 9, 9, 8 };
    unsigned i;
    for (i = 0; i < WKWL_NETS; ++i)
        WifiFixture(networkSsids[i], lengths[i], i);
    WifiFixture(unmatchedSsid, 9, i);
    initial(); queries(); scan(); capability(); association(); keys(); frames(); controls(); queue();
    printf("wkwlpure: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
