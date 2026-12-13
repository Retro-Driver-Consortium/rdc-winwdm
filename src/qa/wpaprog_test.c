/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "includes.h"
#include "common.h"
#include "crypto/sha1.h"
#include "wkwpaui.h"
#include "wkwpasd.h"

#include "wifi_fixture.h"

static char fixtureKey1[6];
static char fixtureKey2[14];
static char fixtureKey3[11];
static char fixtureKey4[27];
static char fixtureKey5[7];
static char fixtureKey6[12];
static char fixtureKey7[13];
static char fixtureKey8[11];
static char fixtureKey9[6];
static char fixtureKey10[6];
static char fixtureKey11[6];
static char fixtureKey12[4];
static char fixtureSsid13[5];
static char fixtureSsid14[9];
static char fixtureSsid15[5];
static char fixtureSsid16[6];
static char fixtureSsid17[5];
static char fixtureSsid18[5];
static char fixtureSsid19[4];
static char fixtureSsid20[4];
static char fixtureSsid21[33];
static char fixtureSsid22[34];
static char fixtureSsid23[4];
static char fixtureSsid24[2];
static char fixtureSsid25[7];
static char fixtureSsid26[3];
static char fixtureSsid27[2];
static char validationPassphrase[9];

#ifdef CONFIG_NATIVE_WINDOWS
/* The native host has no os_unix.c. These unused OS facilities fail closed;
 * PBKDF2 takes all its inputs from the published vectors. */
int os_get_time(struct os_time *t) { (void)t; return -1; }
int os_get_random(unsigned char *out, size_t len) { (void)out; (void)len; return -1; }
#endif

static int checks, failures, pmkCalls, pmkFail, allocFail;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define SAME(a,b) CHECK(strcmp((a),(b)) == 0)
int WkWpaPmk(const char *p, const unsigned char *s, unsigned long n, unsigned char out[32])
{
    size_t i, len;
    pmkCalls++;
    if (!p || n > 32 || pmkFail) return WKWPA_ERR_BAD_KEY;
    len = strlen(p);
    if (len < 8 || len > 63) return WKWPA_ERR_BAD_KEY;
    for (i = 0; i < len; i++) if ((unsigned char)p[i] < 32 || (unsigned char)p[i] > 126) return WKWPA_ERR_BAD_KEY;
    return pbkdf2_sha1(p, s, n, 4096, out, 32) ? WKWPA_ERR_BAD_KEY : WKWPA_OK;
}
void *wpaprog_malloc(size_t size)
{
    return allocFail ? NULL : malloc(size);
}

static void keys(void)
{
    char key[70], out[65];
    unsigned char b[32];
    int i, before;
    static const char * const pass[] = { "password", "ThisIsAPassword" };
    static const char * const ssid[] = { "IEEE", "ThisIsASSID" };
    static const char * const want[] = {
        "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e",
        "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af"
    };
    for (i = 0; i < 2; i++) {
        before = pmkCalls;
        CHECK(WkUiPskHex(pass[i], (const unsigned char *)ssid[i], (unsigned long)strlen(ssid[i]), out) == WKWPA_OK);
        SAME(out, want[i]); CHECK(pmkCalls == before+1);
    }
    memset(key, 'A', 64); key[64] = 0; before = pmkCalls;
    CHECK(WkUiKeyKind(key) == WKUI_KEY_HEX64);
    CHECK(WkUiPskHex(key, b, 32, out) == WKWPA_OK);
    CHECK(pmkCalls == before);
    memset(key, 'a', 64); key[64] = 0; SAME(key, out);
    key[0] = 'g'; CHECK(WkUiKeyKind(key) == WKUI_KEY_BAD);
    for (i = 0; i <= 65; i++) {
        memset(key, 'z', i); key[i] = 0;
        CHECK(WkUiKeyKind(key) == (i >= 8 && i <= 63 ? WKUI_KEY_PASSPHRASE : WKUI_KEY_BAD));
    }
    for (i = 0; i < 256; i++) {
        strcpy(key, validationPassphrase); key[3] = (char)i;
        CHECK(WkUiKeyKind(key) == (i >= 32 && i <= 126 ? WKUI_KEY_PASSPHRASE : WKUI_KEY_BAD));
    }
    CHECK(WkUiKeyKind(NULL) == 0);
    memset(out, 1, sizeof(out)); CHECK(WkUiPskHex(NULL, b, 1, out) == WKWPA_ERR_BAD_KEY);
    for (i = 0; i < 65; i++) CHECK(out[i] == 0);
    CHECK(WkUiPskHex(validationPassphrase, b, 33, out) == WKWPA_ERR_BAD_KEY);
    CHECK(WkUiPskHex(validationPassphrase, NULL, 1, out) == WKWPA_ERR_BAD_KEY);
    pmkFail = 1; CHECK(WkUiPskHex(validationPassphrase, b, 1, out) == WKWPA_ERR_BAD_KEY);
    for (i = 0; i < 65; i++) CHECK(out[i] == 0);
    pmkFail = 0;
    for (i = 7; i <= 64; i++) {
        if (i != 7 && i != 8 && i != 63 && i != 64) continue;
        memset(key, 'z', i); key[i] = 0; before = pmkCalls;
        CHECK(WkUiPskHex(key, b, 32, out) == (i == 8 || i == 63 ? WKWPA_OK : WKWPA_ERR_BAD_KEY));
        CHECK(pmkCalls == before + (i == 8 || i == 63));
    }
    CHECK(WkUiWepKey(fixtureKey1, b) == 5); CHECK(!memcmp(b, fixtureKey1, 5));
    CHECK(WkUiWepKey(fixtureKey2, b) == 13); CHECK(!memcmp(b, fixtureKey2, 13));
    CHECK(WkUiWepKey(fixtureKey3, b) == 5); CHECK(!memcmp(b, fixtureKey1, 5));
    CHECK(WkUiWepKey(fixtureKey4, b) == 13); CHECK(!memcmp(b, fixtureKey2, 13));
    CHECK(WkUiWepKey(fixtureKey1, NULL) == 5);
    CHECK(!WkUiWepKey(NULL, b)); CHECK(!WkUiWepKey("", b));
    CHECK(!WkUiWepKey(fixtureKey5, b)); CHECK(!WkUiWepKey(fixtureKey6, b));
    CHECK(!WkUiWepKey(fixtureKey7, b)); CHECK(!WkUiWepKey(fixtureKey8, b));
    CHECK(!WkUiWepKey(fixtureKey9, b)); CHECK(!WkUiWepKey(fixtureKey10, b));
    CHECK(!WkUiWepKey(fixtureKey11, b));
    memset(b, 0xaa, sizeof(b)); WkUiWipe(b, sizeof(b));
    for (i = 0; i < 32; i++) CHECK(!b[i]);
}
static void commands(void)
{
    WkUiNetwork n;
    char ssidHex[9], wepHex[11];
    char cmds[8][WKUI_CMD_MAX], want[WKUI_CMD_MAX], key[65], bad[1100];
    int sec, hidden, automatic, count, k, i;
    static const char * const allowed[] = { "PING", "STATUS", "SCAN", "SCAN_RESULTS", "LIST_NETWORKS", "ADD_NETWORK", "SET_NETWORK", "SELECT_NETWORK", "ENABLE_NETWORK", "DISABLE_NETWORK", "REMOVE_NETWORK", "SAVE_CONFIG", "DISCONNECT", "RECONNECT", "REASSOCIATE", "WKWPA_ADAPTERS", "WKWPA_SELECT", "WKWPA_INFO", "EVENTS" };
    memset(key, 'a', 64); key[64] = 0;
    for (sec = 0; sec < 4; sec++) for (hidden = 0; hidden < 2; hidden++) for (automatic = 0; automatic < 2; automatic++) {
        memset(&n, 0, sizeof(n)); memcpy(n.ssid, fixtureSsid13, 4); n.ssidLength = 4;
        n.security = sec; n.hidden = hidden; n.automatic = automatic;
        strcpy(n.psk, key); strcpy(n.wepKey, fixtureKey1);
        count = WkUiBuildNetwork(&n, 42, cmds, 8); k = 0;
        WkUiHexEncode((const unsigned char *)fixtureSsid13, 4, ssidHex);
        sprintf(want, "SET_NETWORK 42 ssid %.8s", ssidHex);
        SAME(cmds[k++], want);
        SAME(cmds[k++], sec < 2 ? "SET_NETWORK 42 key_mgmt NONE" : "SET_NETWORK 42 key_mgmt WPA-PSK");
        if (sec == 1) {
            WkUiHexEncode((const unsigned char *)fixtureKey1, 5, wepHex);
            sprintf(want, "SET_NETWORK 42 wep_key0 %s", wepHex);
            SAME(cmds[k++], want);
            SAME(cmds[k++], "SET_NETWORK 42 wep_tx_keyidx 0");
        } else if (sec >= 2) {
            SAME(cmds[k++], sec == 2 ? "SET_NETWORK 42 proto WPA" : "SET_NETWORK 42 proto WPA RSN");
            sprintf(want, "SET_NETWORK 42 psk %s", key); SAME(cmds[k++], want);
        }
        if (hidden) { SAME(cmds[k++], "SET_NETWORK 42 scan_ssid 1"); }
        SAME(cmds[k++], automatic ? "SET_NETWORK 42 disabled 0" : "SET_NETWORK 42 disabled 1");
        CHECK(count == k); CHECK(WkUiBuildNetwork(&n, 42, cmds, count-1) == 0);
    }
    n.ssidLength = 0; CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    n.ssidLength = 33; CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    n.ssidLength = 32; n.security = 4; CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    n.security = -1; CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    n.security = 1; strcpy(n.wepKey, fixtureKey12); CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    n.security = 3; strcpy(n.psk, validationPassphrase); CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    strcpy(n.psk, key); n.psk[0] = 'g'; CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    CHECK(!WkUiBuildNetwork(NULL, 0, cmds, 8));
    for (i = 0; i < (int)ARRAY_SIZE(allowed); i++) {
        CHECK(WkUiCommandAllowed(allowed[i]));
        sprintf(bad, "%s x", allowed[i]); CHECK(WkUiCommandAllowed(bad));
        sprintf(bad, "%sX", allowed[i]); CHECK(!WkUiCommandAllowed(bad));
        sprintf(bad, "X%s", allowed[i]); CHECK(!WkUiCommandAllowed(bad));
    }
    CHECK(!WkUiCommandAllowed("TERMINATE")); CHECK(!WkUiCommandAllowed("SET"));
    CHECK(!WkUiCommandAllowed("LOG_LEVEL")); CHECK(!WkUiCommandAllowed("GET_NETWORK"));
    /* Record 0126, section 5.3: exactly three GET_NETWORK forms. */
    CHECK(WkUiCommandAllowed("GET_NETWORK 0 priority")); CHECK(WkUiCommandAllowed("GET_NETWORK 12 key_mgmt"));
    CHECK(WkUiCommandAllowed("GET_NETWORK 4294967295 wep_key0"));
    CHECK(!WkUiCommandAllowed("GET_NETWORK 0 psk")); CHECK(!WkUiCommandAllowed("GET_NETWORK 0 wep_key1"));
    CHECK(!WkUiCommandAllowed("GET_NETWORK 0 ssid")); CHECK(!WkUiCommandAllowed("GET_NETWORK priority"));
    CHECK(!WkUiCommandAllowed("GET_NETWORK  0 priority")); CHECK(!WkUiCommandAllowed("GET_NETWORK 0  priority"));
    CHECK(!WkUiCommandAllowed("GET_NETWORK 0 priority x")); CHECK(!WkUiCommandAllowed("GET_NETWORK 0 priority "));
    CHECK(!WkUiCommandAllowed("GET_NETWORK x1 priority")); CHECK(!WkUiCommandAllowed("GET_NETWORK 12345678901 priority"));
    CHECK(!WkUiCommandAllowed("GET_NETWORKS 0 priority")); CHECK(!WkUiCommandAllowed("GET_NETWORK 0 Priority"));
    CHECK(!WkUiCommandAllowed(NULL)); CHECK(!WkUiCommandAllowed(""));
    CHECK(!WkUiCommandAllowed("status")); CHECK(!WkUiCommandAllowed(" STATUS"));
    CHECK(!WkUiCommandAllowed("STATUS\tx")); CHECK(WkUiCommandAllowed("STATUS x\ty"));
    CHECK(!WkUiCommandAllowed("STATUS x\ny")); CHECK(!WkUiCommandAllowed("STATUS \200"));
    memset(bad, 'x', sizeof(bad)); memcpy(bad, "STATUS ", 7);
    bad[1023] = 0; CHECK(WkUiCommandAllowed(bad)); bad[1023] = 'x'; bad[1024] = 0;
    CHECK(!WkUiCommandAllowed(bad));
    for (i = 1; i < 256; i++) {
        strcpy(bad, "STATUS x"); bad[7] = (char)i;
        CHECK(WkUiCommandAllowed(bad) == (i == 9 || (i >= 32 && i < 127)));
    }
}
static void parsing(void)
{
    static const struct { const char *flags; int sec; } cases[] = {
        { "[WPA2-PSK-CCMP][ESS]", 3 }, { "[WPA2-PSK+SAE-CCMP]", 3 },
        { "[WPA-PSK-TKIP][WPA2-PSK-CCMP+TKIP]", 3 }, { "[RSN-PSK-CCMP]", 3 },
        { "[WPA2-EAP-CCMP]", 5 }, { "[WPA-EAP-TKIP]", 5 }, { "[WEP][ESS]", 1 },
        { "[ESS]", 0 }, { "[WPS]", 0 }, { "", 0 }, { "[WPA2-SAE-CCMP]", 4 },
        { "[RSN-SAE-CCMP]", 4 }, { "[WPA-PSK-TKIP]", 2 }, { "[RSN-OTHER-CCMP]", 5 },
        { "[WPA-OTHER-TKIP]", 5 }, { "[WPA-EAP-TKIP][RSN-PSK-CCMP]", 3 }
    };
    static const char * const states[] = { "?", "DISCONNECTED", "INACTIVE", "INTERFACE_DISABLED", "SCANNING", "AUTHENTICATING", "ASSOCIATING", "ASSOCIATED", "4WAY_HANDSHAKE", "GROUP_HANDSHAKE", "COMPLETED" };
    WkUiScanItem scan[64]; WkUiSaved saved[32]; WkUiStatus status;
    char fixtureReply[WKUI_REPLY_MAX], escapedSsid[40], escaped[40], expected[40];
    unsigned char b[32]; char text[64], reply[WKUI_REPLY_MAX], row[256];
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(cases); i++) CHECK(WkUiScanSecurity(cases[i].flags) == cases[i].sec);
    sprintf(escaped, "\\x%02x%.5s\\n\\r\\t", (unsigned char)fixtureSsid25[0], fixtureSsid25 + 1);
    sprintf(expected, "%s\n\r\t", fixtureSsid25);
    CHECK(WkUiDecodeSsid(escaped, b) == 9);
    CHECK(!memcmp(b, expected, 9));
    sprintf(expected, "%.2s\\u%.3sxx", fixtureSsid25, fixtureSsid25 + 2);
    CHECK(WkUiDecodeSsid(expected, b) == 9); CHECK(!memcmp(b, expected, 9));
    CHECK(WkUiDecodeSsid("", b) == 0); CHECK(WkUiDecodeSsid(NULL, b) == 0);
    memset(text, 'a', 32); text[32] = 0; CHECK(WkUiDecodeSsid(text, b) == 32);
    text[32] = 'a'; text[33] = 0; CHECK(WkUiDecodeSsid(text, b) == 0);
    b[0] = 0; b[1] = 0xab; b[2] = 0xff; CHECK(WkUiHexEncode(b, 3, text) == 6); SAME(text, "00abff");
    CHECK(WkUiHexEncode(b, 0, text) == 0); SAME(text, "");
    sprintf(expected, "%c%c%c%s", 1, 0, 127, fixtureSsid26);
    WkUiSsidText((const unsigned char *)expected, 5, text, sizeof(text));
    sprintf(expected, "???%s", fixtureSsid26); SAME(text, expected);
    expected[0] = '?'; expected[1] = 0; WkUiSsidText(b, 3, text, 2); SAME(text, expected); text[0] = 'z'; WkUiSsidText(b, 3, text, 0); CHECK(text[0] == 'z');
    sprintf(escapedSsid, "\\x%02x%s", (unsigned char)fixtureSsid14[0], fixtureSsid14 + 1);
    sprintf(fixtureReply, "bssid / frequency / signal level / flags / ssid\r\n00:01\t2412\t-80\t[WPA2-PSK-CCMP]\t%s\r\n00:02\t2412\t-30\t[WPA2-PSK-CCMP]\t%s\nshort\n00:03\t2412\t-20\t[ESS]\t\n00:04\t2412\tbad\t[ESS]\t%s\n", escapedSsid, fixtureSsid14, fixtureSsid18);
    strcpy(reply, fixtureReply);
    CHECK(WkUiParseScan(reply, scan, 64) == 2); CHECK(scan[0].signal == -30);
    CHECK(scan[0].ssidLength == 8 && !memcmp(scan[0].ssid, fixtureSsid14, 8));
    CHECK(scan[1].signal == 0 && scan[1].security == 0);
    CHECK(WkUiParseScan(reply, scan, 1) == 1 && scan[0].signal == -30);
    sprintf(fixtureReply, "x\t1\t9999999999999999999999999999999\t[ESS]\t%s\n", fixtureSsid19);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 1);
    CHECK(scan[0].signal == 0);
    sprintf(fixtureReply, "x\t1\t-30junk\t[ESS]\t%s\n", fixtureSsid19);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 1 && scan[0].signal == 0);
    memset(row, 'f', 120); row[120] = 0;
    sprintf(reply, "x\t1\t-5\t%s\tflags\n", row);
    CHECK(WkUiParseScan(reply, scan, 64) == 1 && strlen(scan[0].flags) == 95);
    sprintf(fixtureReply, "x\t1\t-1\t[WEP]\t%s", fixtureSsid20);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 1);
    sprintf(fixtureReply, "x\t1\t-50\t[ESS]\t%s\nx\t1\tbad\t[ESS]\t%s\n", fixtureSsid20, fixtureSsid20);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 1 && scan[0].signal == -50);
    sprintf(fixtureReply, "x\t1\tbad\t[ESS]\t%s\nx\t1\t-60\t[ESS]\t%s\n", fixtureSsid20, fixtureSsid20);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 1 && scan[0].signal == -60);
    CHECK(WkUiScanSecurity("[WEP2][ESS]") == 0);
    memset(row, 'W', 130); row[130] = 0; sprintf(reply, "[%s][WPA2-PSK-CCMP]", row);
    CHECK(WkUiScanSecurity(reply) == 3);
    sprintf(fixtureReply, "x\t1\t-1\t[ESS]\t%s\nx\t1\t-2\t[WEP]\t%s", fixtureSsid20, fixtureSsid20);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 2);
    reply[0] = 0;
    for (i = 0; i < 70; i++) { sprintf(row, "x\t1\t-1\t[ESS]\t%s%d\n", fixtureSsid27, i); strcat(reply, row); }
    CHECK(WkUiParseScan(reply, scan, 64) == 64); CHECK(WkUiParseScan(reply, scan, 1) == 1);
    CHECK(WkUiParseScan(reply, scan, 0) == 0);
    SAME(scan[0].flags, "[ESS]");
    sprintf(fixtureReply, "x\t1\t-1\t[ESS]\t%s\nx\t1\t-1\t[ESS]\t%s\n", fixtureSsid21, fixtureSsid22);
    CHECK(WkUiParseScan(fixtureReply, scan, 64) == 1);
    CHECK(scan[0].ssidLength == 32);
    memset(reply, 'x', sizeof(reply)); CHECK(!WkUiParseScan(reply, scan, 64));
    CHECK(!WkUiParseSaved(reply, saved, 32)); WkUiParseStatus(reply, &status); CHECK(status.state == 0);
    sprintf(fixtureReply, "network id / ssid / bssid / flags\r\n2\t%s\tany\t[CURRENT]\r\n7\t%s\tany\t[DISABLED]\nshort\n", escapedSsid, fixtureSsid23);
    CHECK(WkUiParseSaved(fixtureReply, saved, 32) == 2);
    CHECK(saved[0].id == 2 && saved[0].current && !saved[0].disabled);
    CHECK(saved[0].ssidLength == 8 && !memcmp(saved[0].ssid, fixtureSsid14, 8));
    CHECK(saved[1].id == 7 && !saved[1].current && saved[1].disabled);
    sprintf(fixtureReply, "0\t%s\tany\t", fixtureSsid24);
    CHECK(WkUiParseSaved(fixtureReply, saved, 32) == 1);
    sprintf(fixtureReply, "bad\t%s\tany\t\n0\t\tany\t", fixtureSsid24);
    CHECK(!WkUiParseSaved(fixtureReply, saved, 32));
    reply[0] = 0; for (i = 0; i < 40; i++) { sprintf(row, "%d\tn%d\tany\t\n", i, i); strcat(reply, row); }
    CHECK(WkUiParseSaved(reply, saved, 32) == 32); CHECK(saved[31].id == 31);
    CHECK(!WkUiParseSaved(reply, saved, 0));
    sprintf(fixtureReply, "0\t%s\tany\t\n1\t%s\tany\t", fixtureSsid21, fixtureSsid22);
    CHECK(WkUiParseSaved(fixtureReply, saved, 32) == 1);
    for (i = 0; i < (int)ARRAY_SIZE(states); i++) {
        sprintf(fixtureReply, "wpa_state=%s\r\nssid=%s\r\nkey_mgmt=WPA2-PSK\npairwise_cipher=CCMP\n", states[i], fixtureSsid14);
        strcpy(reply, fixtureReply);
        WkUiParseStatus(reply, &status);
        CHECK(status.state == (i == 0 ? 0 : i <= 3 ? 1 : i == 4 ? 2 : i <= 9 ? 3 : 4));
        CHECK(status.security == 3); SAME(status.cipher, "CCMP"); CHECK(status.ssidLength == 8);
    }
    WkUiParseStatus("key_mgmt=WPA2-PSK+SAE", &status); CHECK(status.security == 3 && status.securityGiven);
    WkUiParseStatus("key_mgmt=WPA-PSK", &status); CHECK(status.security == 2);
    WkUiParseStatus("key_mgmt=NONE", &status); CHECK(status.security == 0);
    WkUiParseStatus("key_mgmt=EAP", &status); CHECK(status.security == 5);
    WkUiParseStatus("FAIL", &status); CHECK(status.state == 0 && !status.ssidLength && !status.cipher[0]);
    WkUiParseStatus("", &status); CHECK(status.state == 0);
    WkUiParseStatus(NULL, &status); CHECK(status.state == 0);
    sprintf(fixtureReply, "ssid=%s\npairwise_cipher=12345678901234567890", fixtureSsid22);
    WkUiParseStatus(fixtureReply, &status);
    CHECK(status.ssidLength == 0); SAME(status.cipher, "123456789012345");
}
static void fillReply(char *reply, const char *start, const char *end)
{
    size_t prefix = strlen(start), suffix = strlen(end);
    memcpy(reply, start, prefix);
    memset(reply + prefix, 'x', WKUI_REPLY_MAX - prefix - suffix);
    memcpy(reply + WKUI_REPLY_MAX - suffix, end, suffix + 1);
}

static void parserBuffers(void)
{
    char fixtureReply[128];
    static char reply[WKUI_REPLY_MAX+1];
    WkUiScanItem scan;
    WkUiSaved saved;
    WkUiStatus status, empty;

    sprintf(fixtureReply, "\t1\t-42\t[WEP]\t%s", fixtureSsid15);
    fillReply(reply, "", fixtureReply);
    CHECK(WkUiParseScan(reply, &scan, 1) == 1);
    CHECK(scan.signal == -42 && scan.security == WKUI_SEC_WEP &&
          scan.ssidLength == 4 && !memcmp(scan.ssid, fixtureSsid15, 4));
    allocFail = 1;
    CHECK(WkUiParseScan(reply, &scan, 1) == 0);
    allocFail = 0;

    sprintf(fixtureReply, "123\t%s\t", fixtureSsid16);
    fillReply(reply, fixtureReply, "\t[CURRENT]");
    CHECK(WkUiParseSaved(reply, &saved, 1) == 1);
    CHECK(saved.id == 123 && saved.current &&
          saved.ssidLength == 5 && !memcmp(saved.ssid, fixtureSsid16, 5));
    allocFail = 1;
    CHECK(WkUiParseSaved(reply, &saved, 1) == 0);
    allocFail = 0;

    fillReply(reply, "", "\nwpa_state=COMPLETED");
    WkUiParseStatus(reply, &status);
    CHECK(status.state == WKUI_STATE_CONNECTED);
    allocFail = 1;
    WkUiParseStatus(reply, &status);
    memset(&empty, 0, sizeof(empty));
    CHECK(!memcmp(&status, &empty, sizeof(status)));
    allocFail = 0;
}

static int initialized, ringLock, hostBuffers;
static WkUiRing ring;

static void *hostAlloc(int heap, int flags, size_t size)
{
    CHECK(heap == 1 && !flags && !ringLock && !hostBuffers);
    if (allocFail) return NULL;
    ++hostBuffers;
    return malloc(size);
}

static void hostFree(int heap, int flags, void *buffer)
{
    CHECK(heap == 1 && !flags && !ringLock && hostBuffers == 1);
    --hostBuffers;
    free(buffer);
}

static void enterRing(int *lock) { CHECK(!*lock && hostBuffers == 1); ++*lock; }
static void leaveRing(int *lock) { CHECK(*lock == 1); --*lock; }

unsigned long WKWPA_CALL WkWpaInfo(void) { return 0; }

int WKWPA_CALL WkWpaCommand(const char *cmd, char *reply, unsigned long cap,
                            unsigned long *length)
{
    (void)cmd;
    (void)reply;
    (void)cap;
    (void)length;
    CHECK(0);
    return WKWPA_ERR_FAILED;
}

#define GetProcessHeap() 1
#define HeapAlloc hostAlloc
#define HeapFree hostFree
#define EnterCriticalSection enterRing
#define LeaveCriticalSection leaveRing
#include "wpaprog_host_under_test.h"


#undef GetProcessHeap
#undef HeapAlloc
#undef HeapFree
#undef EnterCriticalSection
#undef LeaveCriticalSection

static void hostEvents(void)
{
    char reply[32];
    unsigned long length;

    CHECK(WkHostCommand("EVENTS", reply, sizeof(reply), &length) == WKWPA_OK);
    CHECK(length == 6);
    SAME(reply, "SEQ 0\n");
    initialized = 1;
    WkUiRingInit(&ring);
    WkUiRingPush(&ring, "first");
    WkUiRingPush(&ring, "second");
    CHECK(WkHostCommand("EVENTS 1", reply, sizeof(reply), &length) == WKWPA_OK);
    SAME(reply, "SEQ 2\n2 second\n");
    CHECK(length == strlen(reply));
    CHECK(WkHostCommand("EVENTS", NULL, 0, &length) == WKWPA_OK);
    CHECK(length == strlen("SEQ 2\n1 first\n2 second\n"));
    CHECK(WkHostCommand("EVENTS", reply, 14, &length) == WKWPA_OK);
    SAME(reply, "SEQ 2\n");
    CHECK(length == 6);
    CHECK(WkHostCommand("EVENTS", reply, 1, &length) == WKWPA_OK);
    CHECK(!reply[0] && !length);
    allocFail = 1;
    strcpy(reply, "stale");
    length = 5;
    CHECK(WkHostCommand("EVENTS", reply, sizeof(reply), &length) == WKWPA_ERR_RESOURCES);
    CHECK(!reply[0] && !length && !ringLock && !hostBuffers);
    allocFail = 0;
}

static void drainResults(void)
{
    CHECK(WkUiDrainAllowsCommand(WKUI_DRAIN_DONE));
    CHECK(WkUiDrainAllowsCommand(WKUI_DRAIN_FAILED));
    CHECK(!WkUiDrainAllowsCommand(WKUI_DRAIN_SHUTDOWN));
    CHECK(!WkUiDrainAllowsCommand(WKUI_DRAIN_BUSY));
}

static void savedFailures(void)
{
    static const char header[] = "network id / ssid / bssid / flags\n";
    char reply[4096], *row;
    int i;

    CHECK(WkUiNoEnabledSaved(header));
    CHECK(WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                             "0\t\t01:23:45:aB:Cd:Ef\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\tab\\q\tany\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\tab\\x4\tany\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\tab\\\tany\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\ta\"b\tany\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\ta\rb\tany\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\ta\xe9\tany\t[DISABLED]\n"));
    CHECK(WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                             "0\ta\\x41\\\\\\\"b\tany\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\t\t\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\t\t01:23:45:67:89:ag\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\t\t01-23:45:67:89:ab\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\t\t01:23:45:67:89\t[DISABLED]\n"));
    CHECK(WkUiNoEnabledSaved("network id / ssid / bssid / flags\r\n"
                             "0\twifi\tany\t[DISABLED]\r\n"));
    CHECK(WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                             "0\twifi\tany\t[CURRENT][DISABLED][TEMP-DISABLED][P2P-PERSISTENT]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[CURRENT]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[TEMP-DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[CURRENT]\t[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\tinvalid[DISABLED]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[CURRENT[DISABLED]]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[DISABLED][CURRENT\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[DISABLED-EXTRA]\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\t\tany\t\n"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\twifi\tany\t[DISABLED]"));
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "short\n"));
    CHECK(!WkUiNoEnabledSaved("FAIL\n"));
    CHECK(!WkUiNoEnabledSaved(""));
    CHECK(!WkUiNoEnabledSaved(NULL));
    allocFail = 1;
    CHECK(!WkUiNoEnabledSaved(header));
    allocFail = 0;
    CHECK(!WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                              "0\t012345678901234567890123456789012\tany\t[DISABLED]\n"));
    CHECK(WkUiNoEnabledSaved("network id / ssid / bssid / flags\n"
                             "0\t01234567890123456789012345678901\tany\t[DISABLED]\n"));

    strcpy(reply, header);
    row = reply + strlen(reply);
    for (i = 0; i < WKUI_SAVED_MAX - 1; ++i)
        row += sprintf(row, "%d\twifi\tany\t[DISABLED]\n", i);
    CHECK(WkUiNoEnabledSaved(reply));
    row += sprintf(row, "%d\twifi\tany\t[DISABLED]\n", i);
    CHECK(WkUiNoEnabledSaved(reply));
    row += sprintf(row, "%d\twifi\tany\t[DISABLED]\n", ++i);
    CHECK(WkUiNoEnabledSaved(reply));
    sprintf(row, "%d\twifi\tany\t\n", i + 1);
    CHECK(!WkUiNoEnabledSaved(reply));

    /* The server can truncate at a row boundary, short of its byte limit. */
    strcpy(reply, header);
    row = reply + strlen(reply);
    for (i = 0; i < 27; ++i)
        row += sprintf(row, "%d\t\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\\x01\t00:00:00:00:00:00\t[DISABLED]\n", i);
    CHECK(strlen(reply) >= 4096 - 256 && strlen(reply) < 4096);
    CHECK(!WkUiNoEnabledSaved(reply));
}

static void wording_ring(void)
{
    static const char * const names[] = { "Open", "WEP", "WPA-Personal", "WPA2-Personal", "WPA3 (cannot be joined with this adapter)", "Not supported" };
    WkUiStatus s, t; WkUiRing ring;
    char fixtureReply[256];
    char out[8192], want[8192], temp[256], longline[400];
    int i, f, is;
    unsigned long n;
    for (i = 0; i < 6; i++) SAME(WkUiSecurityName(i), names[i]);
    SAME(WkUiSecurityName(-1), "Not supported"); SAME(WkUiSecurityName(6), "Not supported");
    memset(&s, 0, sizeof(s)); memcpy(s.ssid, fixtureSsid17, 4); s.ssidLength = 4; s.security = 3;
    WkUiStateText(&s, out, sizeof(out)); SAME(out, "Not connected.");
    s.state = 1; WkUiStateText(&s, out, sizeof(out)); SAME(out, "Not connected.");
    s.state = 2; WkUiStateText(&s, out, sizeof(out)); SAME(out, "Looking for networks.");
    sprintf(fixtureReply, "Connecting to %s.", fixtureSsid17);
    s.state = 3; WkUiStateText(&s, out, sizeof(out)); SAME(out, fixtureReply);
    sprintf(fixtureReply, "Connected to %s (WPA2-Personal).", fixtureSsid17);
    s.state = 4; WkUiStateText(&s, out, sizeof(out)); SAME(out, fixtureReply);
    sprintf(fixtureReply, "Connected to %s (WPA2-Personal, CCMP).", fixtureSsid17);
    strcpy(s.cipher, "CCMP"); WkUiStateText(&s, out, sizeof(out)); SAME(out, fixtureReply);
    WkUiStateText(&s, out, 5); SAME(out, "Conn");
    /* The state line names only the network STATUS names, which the port adds
     * from ASSOCIATING on (wpa/port/wkwpajoin.h); the network last chosen in
     * the window never names a join. */
    memset(&t, 0, sizeof(t)); t.state = WKUI_STATE_CONNECTING;
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connecting.");
    /* Cafe chosen, then the supplicant joins the saved Inn by itself: Inn. */
    WkUiParseStatus("wpa_state=ASSOCIATING\naddress=02:00:00:00:00:01\nssid=Inn\n", &t);
    CHECK(!t.securityGiven && t.security == WKUI_SEC_OPEN);
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connecting to Inn.");
    WkUiParseStatus("bssid=02:00:00:00:00:02\nfreq=2412\nssid=Inn\nid=1\nmode=station\nwpa_state=4WAY_HANDSHAKE\n", &t);
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connecting to Inn.");
    /* Cafe chosen and joined: Cafe. */
    WkUiParseStatus("wpa_state=ASSOCIATING\nssid=Cafe\n", &t);
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connecting to Cafe.");
    /* A join STATUS names no network for: no name, never the one last chosen. */
    WkUiParseStatus("wpa_state=ASSOCIATING\n", &t);
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connecting.");
    WkUiParseStatus("wpa_state=SCANNING\n", &t);
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Looking for networks.");
    /* Connected: the network connected to. */
    WkUiParseStatus("bssid=02:00:00:00:00:02\nssid=Inn\npairwise_cipher=CCMP\nkey_mgmt=WPA2-PSK\nwpa_state=COMPLETED\n", &t);
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connected to Inn (WPA2-Personal, CCMP).");
    memset(&t, 0, sizeof(t)); t.state = WKUI_STATE_CONNECTED;
    WkUiStateText(&t, out, sizeof(out)); SAME(out, "Connected to  (Open).");
    /* 95, 98 and ME: only a supplicant not running says it could not be started. */
    CHECK(!WkUiHostLost(WKWPA_OK, WKWPA_OK));
    CHECK(!WkUiHostLost(WKWPA_ERR_BUSY, WKWPA_OK));
    CHECK(!WkUiHostLost(WKWPA_ERR_SHORT, WKWPA_OK));
    CHECK(!WkUiHostLost(WKWPA_ERR_FAILED, WKWPA_OK));
    CHECK(WkUiHostLost(WKWPA_ERR_STATE, WKWPA_OK));
    CHECK(WkUiHostLost(WKWPA_ERR_BUSY, WKWPA_ERR_INIT));
    CHECK(!WkUiHostLost(WKWPA_OK, WKWPA_ERR_INIT));
    /* The notification area's icon follows the same states. */
    CHECK(WkUiTrayIcon(WKUI_STATE_UNKNOWN) == WKUI_TRAY_OFF);
    CHECK(WkUiTrayIcon(WKUI_STATE_NOT_CONNECTED) == WKUI_TRAY_OFF);
    CHECK(WkUiTrayIcon(WKUI_STATE_SCANNING) == WKUI_TRAY_BUSY);
    CHECK(WkUiTrayIcon(WKUI_STATE_CONNECTING) == WKUI_TRAY_BUSY);
    CHECK(WkUiTrayIcon(WKUI_STATE_CONNECTED) == WKUI_TRAY_ON);
    CHECK(WkUiTrayIcon(-1) == WKUI_TRAY_OFF && WkUiTrayIcon(5) == WKUI_TRAY_OFF);
    CHECK(WKUI_TRAY_OFF == 0 && WKUI_TRAY_BUSY == 1 && WKUI_TRAY_ON == 2 && WKUI_TRAY_COUNT == 3);
    sprintf(fixtureReply, "wpa_state=COMPLETED\nssid=%s\n", fixtureSsid17);
    WkUiParseStatus(fixtureReply, &t); CHECK(WkUiTrayIcon(t.state) == WKUI_TRAY_ON);
    WkUiParseStatus("wpa_state=4WAY_HANDSHAKE\n", &t); CHECK(WkUiTrayIcon(t.state) == WKUI_TRAY_BUSY);
    WkUiParseStatus("wpa_state=SCANNING\n", &t); CHECK(WkUiTrayIcon(t.state) == WKUI_TRAY_BUSY);
    WkUiParseStatus("wpa_state=INTERFACE_DISABLED\n", &t); CHECK(WkUiTrayIcon(t.state) == WKUI_TRAY_OFF);
    WkUiParseStatus("FAIL\n", &t); CHECK(WkUiTrayIcon(t.state) == WKUI_TRAY_OFF);
    for (f = 0; f < 4; f++) {
        WkUiInfoText(31, f, out, sizeof(out));
        SAME(out, f == 1 || f == 3 ? "Add and bind the protocol in the network settings, from the kit's NDIS folder." : "The NDIS layer is not running.");
        WkUiInfoText(28, f, out, sizeof(out)); SAME(out, "This program lacks the privilege required by the wireless adapter door.");
        WkUiInfoText(24, f, out, sizeof(out)); SAME(out, "No wireless adapter that this program can use was found.");
        WkUiInfoText(16, f, out, sizeof(out)); SAME(out, "This Windows lacks the system's random number service, so WPA and WPA2 networks cannot be joined. Open and WEP networks still can.");
        WkUiInfoText(1, f, out, sizeof(out)); SAME(out, "");
        CHECK(WkUiFailureText("CTRL-EVENT-SSID-TEMP-DISABLED id=0 reason=WRONG_KEY", f, out, sizeof(out))); SAME(out, "The key may be wrong.");
        CHECK(WkUiFailureText("CTRL-EVENT-DISCONNECTED reason=15", f, out, sizeof(out))); SAME(out, "The key may be wrong.");
        CHECK(!WkUiFailureText("CTRL-EVENT-DISCONNECTED reason=150", f, out, sizeof(out))); SAME(out, "");
        CHECK(WkUiFailureText("CTRL-EVENT-SSID-TEMP-DISABLED reason=OTHER", f, out, sizeof(out))); SAME(out, "The network did not accept the connection.");
        CHECK(WkUiFailureText("CTRL-EVENT-ASSOC-REJECT", f, out, sizeof(out))); SAME(out, "The network did not accept the connection.");
        CHECK(WkUiFailureText("CTRL-EVENT-AUTH-REJECT", f, out, sizeof(out))); SAME(out, "The network did not accept the connection.");
        CHECK(WkUiFailureText("CTRL-EVENT-NETWORK-NOT-FOUND", f, out, sizeof(out))); SAME(out, "The network was not found.");
        CHECK(WkUiFailureText("WKWPA-RENEW-ADVISE", f, out, sizeof(out))); SAME(out, f < 2 ? "Run ipconfig /renew to get an address." : "Run WINIPCFG and renew to get an address.");
        CHECK(!WkUiFailureText("CTRL-EVENT-CONNECTED", f, out, sizeof(out))); SAME(out, "");
    }
    CHECK(!WkUiFailureText(NULL, 0, out, sizeof(out)));
    /* A failure text shown before a later successful join is cleared. */
    CHECK(WkUiFailureCleared("CTRL-EVENT-CONNECTED - Connection to 00:11:22:33:44:55 completed"));
    CHECK(WkUiFailureCleared("CTRL-EVENT-CONNECTED"));
    CHECK(!WkUiFailureCleared("CTRL-EVENT-CONNECTEDX"));
    CHECK(!WkUiFailureCleared("CTRL-EVENT-NETWORK-NOT-FOUND"));
    CHECK(!WkUiFailureCleared("CTRL-EVENT-DISCONNECTED reason=3"));
    CHECK(!WkUiFailureCleared(NULL));
    CHECK(WkUiNetworkNotFound("CTRL-EVENT-NETWORK-NOT-FOUND"));
    CHECK(WkUiNetworkNotFound("CTRL-EVENT-NETWORK-NOT-FOUND detail"));
    CHECK(!WkUiNetworkNotFound("CTRL-EVENT-NETWORK-NOT-FOUNDX"));
    CHECK(!WkUiNetworkNotFound("CTRL-EVENT-ASSOC-REJECT"));
    CHECK(!WkUiNetworkNotFound(NULL));
    WkUiInfoText(16, 0, out, 2); SAME(out, "T");
    WkUiRingInit(&ring); CHECK(ring.last == 0); WkUiRingReply(&ring, 0, out, sizeof(out)); SAME(out, "SEQ 0\n");
    for (i = 1; i <= 40; i++) { sprintf(temp, "event%d", i); WkUiRingPush(&ring, temp); }
    CHECK(ring.last == 40);
    strcpy(want, "SEQ 40\n"); for (i = 9; i <= 40; i++) { sprintf(temp, "%d event%d\n", i, i); strcat(want, temp); }
    n = WkUiRingReply(&ring, 0, out, sizeof(out)); SAME(out, want); CHECK(n == strlen(want));
    WkUiRingReply(&ring, 40, out, sizeof(out)); SAME(out, "SEQ 40\n");
    WkUiRingReply(&ring, 90, out, sizeof(out)); SAME(out, "SEQ 40\n");
    strcpy(want, "SEQ 40\n"); for (i = 31; i <= 40; i++) { sprintf(temp, "%d event%d\n", i, i); strcat(want, temp); }
    WkUiRingReply(&ring, 30, out, sizeof(out)); SAME(out, want);
    WkUiRingReply(&ring, 40, out, sizeof(out)); SAME(out, "SEQ 40\n");
    WkUiRingReply(&ring, 999, out, sizeof(out)); SAME(out, "SEQ 40\n");
    WkUiRingReply(&ring, 0, out, 17); SAME(out, "SEQ 40\n9 event9\n");
    WkUiRingReply(&ring, 0, out, 16); SAME(out, "SEQ 40\n");
    memset(longline, 'x', 399); longline[399] = 0; WkUiRingPush(&ring, longline);
    CHECK(strlen(ring.line[40 % 32]) == 159);
    WkUiRingReply(&ring, 40, out, sizeof(out)); CHECK(strlen(out) == 7+3+159+1);
    CHECK(WkUiEventsArg("EVENTS 23", &is) == 23 && is);
    CHECK(WkUiEventsArg("EVENTS", &is) == 0 && is);
    CHECK(WkUiEventsArg("EVENTS x", &is) == 0 && is);
    CHECK(WkUiEventsArg("EVENTS 2x", &is) == 0 && is);
    CHECK(WkUiEventsArg("EVENTS -1", &is) == 0 && is);
    CHECK(WkUiEventsArg("EVENTS 4294967296", &is) == 0 && is);
    CHECK(WkUiEventsArg("EVENTS 4294967295", &is) == 4294967295UL && is);
    CHECK(WkUiEventsArg("EVENTSX 23", &is) == 0 && !is);
    CHECK(WkUiEventsArg(NULL, &is) == 0 && !is);
}
/* The model checks arguments and order independently of the descriptor bytes. */
static int step, failStep, freed, adds, aceGets, liveSys, liveAdm, longSid;
static unsigned long expectedMask[2];
static unsigned char ace[2][32], sysSid, admSid;
static char calls[64];
static int hit(char c) { calls[step++] = c; calls[step] = 0; return step != failStep; }
static int init_sd(void *sd, unsigned long rev) { CHECK(sd != NULL && rev == 1); return hit('D'); }
static int alloc_sys(void **p) { if (!hit('S')) return 0; *p = &sysSid; liveSys = 1; return 1; }
static int alloc_adm(void **p) { if (!hit('A')) return 0; *p = &admSid; liveAdm = 1; return 1; }
static unsigned long sid_len(void *p) {
    if (!hit('L')) return 0;
    if (longSid == 1 && p == &sysSid) return ~0UL;
    if (longSid == 2 && p == &admSid) return ~0UL;
    if (longSid == 3) return 120;
    return p == &sysSid ? 12 : 16;
}
static int init_acl(void *p, unsigned long bytes, unsigned long rev) { CHECK(p != NULL && bytes == 52 && rev == 2); return hit('I'); }
static int add_ace(void *p, unsigned long rev, unsigned long mask, void *sid) {
    CHECK(p != NULL && rev == 2 && mask == expectedMask[adds < 2 ? adds : 1]);
    CHECK(sid == (adds == 0 ? (void *)&sysSid : (void *)&admSid)); adds++;
    CHECK(adds <= 2); return hit('B');
}
static int get_ace(void *p, unsigned long idx, void **a) { CHECK(p != NULL && idx == (unsigned long)aceGets && idx < 2); *a = ace[idx < 2 ? idx : 0]; aceGets++; return hit('G'); }
static int set_dacl(void *p, int present, void *acl, int def) { CHECK(p != NULL && acl != NULL && present == 1 && def == 0); return hit('T'); }
static void free_sid(void *p) {
    CHECK(p == &sysSid || p == &admSid);
    if (p == &sysSid) { CHECK(liveSys); liveSys = 0; } else { CHECK(liveAdm); liveAdm = 0; }
    freed++;
}
static const WkWpaSdOps model = { init_sd, alloc_sys, alloc_adm, sid_len, init_acl, add_ace, get_ace, set_dacl, free_sid };
static void reset_model(void) { step = freed = adds = aceGets = liveSys = liveAdm = longSid = 0; calls[0] = 0; memset(ace, 0, sizeof(ace)); }
static void descriptors(void)
{
    WkWpaSd sd; WkWpaSdOps ops;
    int i, inherit;
    for (inherit = 0; inherit <= 2; inherit += 2) {
        reset_model(); failStep = 0;
        expectedMask[0] = inherit ? 0xf003fUL : 0x10000000UL;
        expectedMask[1] = inherit ? 0xf003fUL : 0x12018bUL;
        CHECK(WkWpaBuildSd(&model, &sd, expectedMask[0], expectedMask[1], (unsigned char)inherit));
        SAME(calls, "DSALLIBBGGT"); CHECK(adds == 2 && aceGets == 2);
        CHECK(ace[0][1] == inherit && ace[1][1] == inherit);
        WkWpaFreeSd(&model, &sd); CHECK(freed == 2 && !liveSys && !liveAdm);
        CHECK(!sd.systemSid && !sd.adminsSid); WkWpaFreeSd(&model, &sd); CHECK(freed == 2);
    }
    for (i = 1; i <= 11; i++) {
        reset_model(); failStep = i;
        CHECK(!WkWpaBuildSd(&model, &sd, expectedMask[0], expectedMask[1], 2));
        CHECK(!sd.systemSid && !sd.adminsSid && !liveSys && !liveAdm);
        WkWpaFreeSd(&model, &sd); CHECK(!liveSys && !liveAdm);
    }
    for (i = 1; i <= 3; i++) {
        reset_model(); failStep = 0; longSid = i;
        CHECK(!WkWpaBuildSd(&model, &sd, expectedMask[0], expectedMask[1], 2)); CHECK(freed == 2);
        CHECK(!sd.systemSid && !sd.adminsSid && !liveSys && !liveAdm);
        CHECK(adds == 0);
    }
    for (i = 0; i < 9; i++) {
        ops = model;
        switch (i) {
        case 0: ops.InitializeSecurityDescriptor = NULL; break;
        case 1: ops.AllocateSystemSid = NULL; break;
        case 2: ops.AllocateAdminsSid = NULL; break;
        case 3: ops.SidLength = NULL; break;
        case 4: ops.InitializeAcl = NULL; break;
        case 5: ops.AddAccessAllowedAce = NULL; break;
        case 6: ops.GetAce = NULL; break;
        case 7: ops.SetSecurityDescriptorDacl = NULL; break;
        case 8: ops.FreeSid = NULL; break;
        }
        reset_model(); CHECK(!WkWpaBuildSd(&ops, &sd, expectedMask[0], expectedMask[1], 2)); CHECK(step == 0);
        CHECK(!sd.systemSid && !sd.adminsSid);
    }
    CHECK(!WkWpaBuildSd(NULL, &sd, expectedMask[0], expectedMask[1], 0));
    memset(&sd, 0, sizeof(sd)); WkWpaFreeSd(&model, &sd);
}
/* Stopping Wireless Zero Configuration (record 0036, section 3.11): the
 * order (Disabled before the stop), a failure at each step ending it there,
 * an already stopped service, the wait's bound, every handle closed. */
static char wzcCalls[64];
static int wzcStep, wzcFailAt, wzcOpen, wzcClosed, wzcStopError, wzcStoppedAfter, wzcQueries;
static unsigned long wzcSlept;
static int wzcHit(char c) { if (wzcStep < 63) { wzcCalls[wzcStep] = c; wzcCalls[wzcStep + 1] = 0; } return ++wzcStep != wzcFailAt; }
static void *wzcOpenManager(void *ctx)
{
    (void)ctx;
    if (!wzcHit('M')) return NULL;
    ++wzcOpen;
    return &wzcOpen;
}
static void *wzcOpenService(void *ctx, void *m, const char *name)
{
    (void)ctx; CHECK(m == &wzcOpen); SAME(name, "WZCSVC");
    if (!wzcHit('O')) return NULL;
    ++wzcOpen;
    return &wzcClosed;
}
static int wzcDisable(void *ctx, void *s) { (void)ctx; CHECK(s == &wzcClosed); return wzcHit('D'); }
static int wzcStop(void *ctx, void *s, unsigned long *error)
{
    (void)ctx; CHECK(s == &wzcClosed);
    if (wzcHit('S')) return 1;
    *error = (unsigned long)wzcStopError;
    return 0;
}
static int wzcQuery(void *ctx, void *s, unsigned long *state)
{
    (void)ctx; CHECK(s == &wzcClosed);
    if (!wzcHit('Q')) return 0;
    *state = ++wzcQueries > wzcStoppedAfter ? 1UL : 3UL;
    return 1;
}
static void wzcSleep(void *ctx, unsigned long ms) { (void)ctx; CHECK(ms == WKUI_WZC_POLL_MS); wzcSlept += ms; }
static void wzcClose(void *ctx, void *h) { (void)ctx; CHECK(h == &wzcOpen || h == &wzcClosed); ++wzcClosed; }
static const WkUiScmOps wzcOps = { wzcOpenManager, wzcOpenService, wzcDisable, wzcStop, wzcQuery, wzcSleep, wzcClose };
static int wzcRun(int failAt, int stopError, int stoppedAfter)
{
    int result;
    wzcStep = wzcOpen = wzcClosed = wzcQueries = 0; wzcSlept = 0; wzcCalls[0] = 0;
    wzcFailAt = failAt; wzcStopError = stopError; wzcStoppedAfter = stoppedAfter;
    result = WkUiStopWzc(&wzcOps, NULL);
    CHECK(wzcOpen == wzcClosed);
    return result;
}
/* The start with Windows of 95, 98 and ME (RunServices "WINWDM WPA"). */
static int runState, runReadFails, runWriteFails, runDeleteFails, runWrites, runDeletes;
static char runData[WKUI_RUN_MAX];
static int runRead(void *ctx) { (void)ctx; return runReadFails ? WKUI_RUN_UNKNOWN : runState; }
static int runWrite(void *ctx, const char *data)
{
    (void)ctx; ++runWrites;
    if (runWriteFails) return 0;
    strcpy(runData, data); runState = WKUI_RUN_ON; return 1;
}
static int runDelete(void *ctx)
{
    (void)ctx; ++runDeletes;
    if (runDeleteFails) return 0;
    runData[0] = 0; runState = WKUI_RUN_OFF; return 1;
}
static const WkUiRunOps runOps = { runRead, runWrite, runDelete };
static void runReset(int state)
{
    runState = state; runReadFails = runWriteFails = runDeleteFails = runWrites = runDeletes = 0; runData[0] = 0;
}
static void startWithWindows(void)
{
    char out[WKUI_RUN_MAX], path[WKUI_RUN_MAX];
    /* The data Setup writes: the quoted path and /background. */
    CHECK(WkUiRunValue("C:\\WINDOWS\\WINWDM\\WPA\\WKWPA.EXE", out, sizeof(out)));
    SAME(out, "\"C:\\WINDOWS\\WINWDM\\WPA\\WKWPA.EXE\" /background");
    CHECK(!WkUiRunValue("", out, sizeof(out)) && !out[0]);
    CHECK(!WkUiRunValue(NULL, out, sizeof(out)) && !out[0]);
    CHECK(!WkUiRunValue("C:\\A\"B.EXE", out, sizeof(out)) && !out[0]);
    CHECK(WkUiRunValue("C:\\A.EXE", out, 23) && !strcmp(out, "\"C:\\A.EXE\" /background"));
    CHECK(!WkUiRunValue("C:\\A.EXE", out, 22) && !out[0]);
    memset(path, 'a', sizeof(path)); path[sizeof(path) - 1] = 0;
    CHECK(!WkUiRunValue(path, out, sizeof(out)));
    /* Off, as the user turned it: the value goes; on again: it comes back. */
    runReset(WKUI_RUN_ON);
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 0) == WKUI_RUN_OFF && runDeletes == 1 && !runWrites);
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 1) == WKUI_RUN_ON && runWrites == 1);
    SAME(runData, "\"C:\\P\\WKWPA.EXE\" /background");
    /* Already as asked: nothing written or deleted. */
    runReset(WKUI_RUN_ON);
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 1) == WKUI_RUN_ON && !runWrites && !runDeletes);
    runReset(WKUI_RUN_OFF);
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 0) == WKUI_RUN_OFF && !runWrites && !runDeletes);
    /* A failed change answers the state read back. */
    runReset(WKUI_RUN_OFF); runWriteFails = 1;
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 1) == WKUI_RUN_OFF && runWrites == 1);
    runReset(WKUI_RUN_ON); runDeleteFails = 1;
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 0) == WKUI_RUN_ON && runDeletes == 1);
    /* Unreadable: nothing changed. */
    runReset(WKUI_RUN_OFF); runReadFails = 1;
    CHECK(WkUiSetRun(&runOps, NULL, "C:\\P\\WKWPA.EXE", 1) == WKUI_RUN_UNKNOWN && !runWrites && !runDeletes);
    /* No path to write: nothing written, still off. */
    runReset(WKUI_RUN_OFF);
    CHECK(WkUiSetRun(&runOps, NULL, "", 1) == WKUI_RUN_OFF && !runWrites);
}
static void wzcStopping(void)
{
    char out[WKUI_TEXT_MAX];
    CHECK(wzcRun(0, 0, 0) == WKUI_WZC_STOPPED); SAME(wzcCalls, "MODSQ"); CHECK(wzcSlept == 0);
    CHECK(wzcRun(0, 0, 3) == WKUI_WZC_STOPPED); SAME(wzcCalls, "MODSQQQQ"); CHECK(wzcSlept == 3 * WKUI_WZC_POLL_MS);
    CHECK(wzcRun(1, 0, 0) == WKUI_WZC_FAILED); SAME(wzcCalls, "M");
    CHECK(wzcRun(2, 0, 0) == WKUI_WZC_FAILED); SAME(wzcCalls, "MO");
    CHECK(wzcRun(3, 0, 0) == WKUI_WZC_FAILED); SAME(wzcCalls, "MOD");      /* not disabled: never stopped */
    CHECK(wzcRun(4, 5, 0) == WKUI_WZC_DISABLED); SAME(wzcCalls, "MODS");   /* the stop refused */
    CHECK(wzcRun(4, 1062, 0) == WKUI_WZC_STOPPED); SAME(wzcCalls, "MODSQ"); /* already stopped */
    CHECK(wzcRun(5, 0, 0) == WKUI_WZC_DISABLED); SAME(wzcCalls, "MODSQ");  /* its state unreadable */
    /* Never stopping: the wait ends at its bound. */
    CHECK(wzcRun(0, 0, 1000000) == WKUI_WZC_DISABLED);
    CHECK(wzcSlept == WKUI_WZC_STOP_MS);
    CHECK(wzcQueries == (int)(WKUI_WZC_STOP_MS / WKUI_WZC_POLL_MS) + 1);
    /* The notice: after DENIED, before NO_ADAPTER, on every family. */
    WkUiInfoText(WKWPA_INFO_WZC | WKWPA_INFO_NO_ADAPTER, 1, out, sizeof(out));
    SAME(out, "Windows manages this adapter: clear \"Use Windows to configure my wireless network settings\" on its Wireless Networks tab, or stop Wireless Zero Configuration.");
    CHECK(strlen(out) < WKUI_TEXT_MAX - 1);
    WkUiInfoText(WKWPA_INFO_WZC | WKWPA_INFO_DENIED, 1, out, sizeof(out));
    SAME(out, "This program lacks the privilege required by the wireless adapter door.");
    WkUiInfoText(WKWPA_INFO_WZC, 0, out, sizeof(out));
    CHECK(!strncmp(out, "Windows manages this adapter", 28));
    SAME(WkUiWzcText(WKUI_WZC_LABEL), "Stop Wireless Zero Configuration");
    SAME(WkUiWzcText(WKUI_WZC_QUESTION), "Stop the Wireless Zero Configuration service and set it to Disabled? Windows will then configure no wireless adapter until the service is set back to Automatic in Services.");
    SAME(WkUiWzcText(WKUI_WZC_HALF_DONE), "Wireless Zero Configuration is set to Disabled but did not stop. It will not start with Windows; restart Windows or stop it in Services.");
    SAME(WkUiWzcText(WKUI_WZC_DONE), "Wireless Zero Configuration is stopped and disabled.");
    SAME(WkUiWzcText(WKUI_WZC_NOT_DONE), "Wireless Zero Configuration could not be stopped and disabled.");
    SAME(WkUiWzcText(5), ""); SAME(WkUiWzcText(-1), "");
}

int main(void)
{
    WifiFixture(fixtureKey1, 5, 1);
    WifiFixture(fixtureKey2, 13, 2);
    WkUiHexEncode((const unsigned char *)fixtureKey1, 5, fixtureKey3);
    WkUiHexEncode((const unsigned char *)fixtureKey2, 13, fixtureKey4);
    WifiFixture(fixtureKey5, 6, 5);
    WifiFixture(fixtureKey6, 11, 6);
    WifiFixture(fixtureKey7, 12, 7);
    WifiFixture(fixtureKey8, 10, 8);
    fixtureKey8[0] = 'g';
    WifiFixture(fixtureKey9, 5, 9);
    fixtureKey9[4] = '\x7f';
    WifiFixture(fixtureKey10, 5, 10);
    fixtureKey10[4] = '\x80';
    WifiFixture(fixtureKey11, 5, 11);
    fixtureKey11[4] = '\x1f';
    WifiFixture(fixtureKey12, 3, 12);
    WifiFixture(fixtureSsid13, 4, 13);
    WifiFixture(fixtureSsid14, 8, 14);
    WifiFixture(fixtureSsid15, 4, 15);
    WifiFixture(fixtureSsid16, 5, 16);
    WifiFixture(fixtureSsid17, 4, 17);
    WifiFixture(fixtureSsid18, 4, 18);
    WifiFixture(fixtureSsid19, 3, 19);
    WifiFixture(fixtureSsid20, 3, 20);
    WifiFixture(fixtureSsid21, 32, 21);
    WifiFixture(fixtureSsid22, 33, 22);
    WifiFixture(fixtureSsid23, 3, 23);
    WifiFixture(fixtureSsid24, 1, 24);
    WifiFixture(fixtureSsid25, 6, 25);
    WifiFixture(fixtureSsid26, 2, 26);
    WifiFixture(fixtureSsid27, 1, 27);
    WifiFixture(validationPassphrase, 8, 28);
    keys(); commands(); parsing(); wording_ring(); descriptors();
    parserBuffers(); drainResults(); savedFailures(); hostEvents(); wzcStopping(); startWithWindows();
    printf("wpaprog_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
