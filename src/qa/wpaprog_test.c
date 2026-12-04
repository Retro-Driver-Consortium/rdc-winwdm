/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "includes.h"
#include "common.h"
#include "crypto/sha1.h"
#include "wkwpaui.h"
#include "wkwpasd.h"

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
        strcpy(key, "password"); key[3] = (char)i;
        CHECK(WkUiKeyKind(key) == (i >= 32 && i <= 126 ? WKUI_KEY_PASSPHRASE : WKUI_KEY_BAD));
    }
    CHECK(WkUiKeyKind(NULL) == 0);
    memset(out, 1, sizeof(out)); CHECK(WkUiPskHex(NULL, b, 1, out) == WKWPA_ERR_BAD_KEY);
    for (i = 0; i < 65; i++) CHECK(out[i] == 0);
    CHECK(WkUiPskHex("password", b, 33, out) == WKWPA_ERR_BAD_KEY);
    CHECK(WkUiPskHex("password", NULL, 1, out) == WKWPA_ERR_BAD_KEY);
    pmkFail = 1; CHECK(WkUiPskHex("password", b, 1, out) == WKWPA_ERR_BAD_KEY);
    for (i = 0; i < 65; i++) CHECK(out[i] == 0);
    pmkFail = 0;
    for (i = 7; i <= 64; i++) {
        if (i != 7 && i != 8 && i != 63 && i != 64) continue;
        memset(key, 'z', i); key[i] = 0; before = pmkCalls;
        CHECK(WkUiPskHex(key, b, 32, out) == (i == 8 || i == 63 ? WKWPA_OK : WKWPA_ERR_BAD_KEY));
        CHECK(pmkCalls == before + (i == 8 || i == 63));
    }
    CHECK(WkUiWepKey("abcde", b) == 5); CHECK(!memcmp(b, "abcde", 5));
    CHECK(WkUiWepKey("abcdefghijklm", b) == 13); CHECK(!memcmp(b, "abcdefghijklm", 13));
    CHECK(WkUiWepKey("012345aBcD", b) == 5); CHECK(b[0] == 1 && b[4] == 0xcd);
    CHECK(WkUiWepKey("0123456789aBcDeF0123456789", b) == 13); CHECK(b[12] == 0x89);
    CHECK(WkUiWepKey("abcde", NULL) == 5);
    CHECK(!WkUiWepKey(NULL, b)); CHECK(!WkUiWepKey("", b));
    CHECK(!WkUiWepKey("abcdef", b)); CHECK(!WkUiWepKey("abcdefghijk", b));
    CHECK(!WkUiWepKey("abcdefghijkl", b)); CHECK(!WkUiWepKey("012345678g", b));
    CHECK(!WkUiWepKey("abcd\177", b)); CHECK(!WkUiWepKey("abcd\200", b));
    CHECK(!WkUiWepKey("abcd\037", b));
    memset(b, 0xaa, sizeof(b)); WkUiWipe(b, sizeof(b));
    for (i = 0; i < 32; i++) CHECK(!b[i]);
}
static void commands(void)
{
    WkUiNetwork n;
    char cmds[8][WKUI_CMD_MAX], want[WKUI_CMD_MAX], key[65], bad[1100];
    int sec, hidden, automatic, count, k, i;
    static const char * const allowed[] = { "PING", "STATUS", "SCAN", "SCAN_RESULTS", "LIST_NETWORKS", "ADD_NETWORK", "SET_NETWORK", "SELECT_NETWORK", "ENABLE_NETWORK", "DISABLE_NETWORK", "REMOVE_NETWORK", "SAVE_CONFIG", "DISCONNECT", "RECONNECT", "REASSOCIATE", "WKWPA_ADAPTERS", "WKWPA_SELECT", "WKWPA_INFO", "EVENTS" };
    memset(key, 'a', 64); key[64] = 0;
    for (sec = 0; sec < 4; sec++) for (hidden = 0; hidden < 2; hidden++) for (automatic = 0; automatic < 2; automatic++) {
        memset(&n, 0, sizeof(n)); memcpy(n.ssid, "Test", 4); n.ssidLength = 4;
        n.security = sec; n.hidden = hidden; n.automatic = automatic;
        strcpy(n.psk, key); strcpy(n.wepKey, "abcde");
        count = WkUiBuildNetwork(&n, 42, cmds, 8); k = 0;
        SAME(cmds[k++], "SET_NETWORK 42 ssid 54657374");
        SAME(cmds[k++], sec < 2 ? "SET_NETWORK 42 key_mgmt NONE" : "SET_NETWORK 42 key_mgmt WPA-PSK");
        if (sec == 1) {
            SAME(cmds[k++], "SET_NETWORK 42 wep_key0 6162636465");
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
    n.security = 1; strcpy(n.wepKey, "bad"); CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
    n.security = 3; strcpy(n.psk, "password"); CHECK(!WkUiBuildNetwork(&n, 0, cmds, 8));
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
    unsigned char b[32]; char text[64], reply[WKUI_REPLY_MAX], row[256];
    int i;
    for (i = 0; i < (int)ARRAY_SIZE(cases); i++) CHECK(WkUiScanSecurity(cases[i].flags) == cases[i].sec);
    CHECK(WkUiDecodeSsid("A\\x00B\\\\\\\"\\e\\n\\r\\t", b) == 9);
    CHECK(!memcmp(b, "A\0B\\\"\033\n\r\t", 9));
    CHECK(WkUiDecodeSsid("\\q\\xG0\\x1", b) == 9); CHECK(!memcmp(b, "\\q\\xG0\\x1", 9));
    CHECK(WkUiDecodeSsid("", b) == 0); CHECK(WkUiDecodeSsid(NULL, b) == 0);
    memset(text, 'a', 32); text[32] = 0; CHECK(WkUiDecodeSsid(text, b) == 32);
    text[32] = 'a'; text[33] = 0; CHECK(WkUiDecodeSsid(text, b) == 0);
    b[0] = 0; b[1] = 0xab; b[2] = 0xff; CHECK(WkUiHexEncode(b, 3, text) == 6); SAME(text, "00abff");
    CHECK(WkUiHexEncode(b, 0, text) == 0); SAME(text, "");
    WkUiSsidText((const unsigned char *)"A\001\177\200~", 5, text, sizeof(text)); SAME(text, "A???~");
    WkUiSsidText(b, 3, text, 2); SAME(text, "?"); text[0] = 'z'; WkUiSsidText(b, 3, text, 0); CHECK(text[0] == 'z');
    strcpy(reply, "bssid / frequency / signal level / flags / ssid\r\n00:01\t2412\t-80\t[WPA2-PSK-CCMP]\tCafe\\x20Net\r\n00:02\t2412\t-30\t[WPA2-PSK-CCMP]\tCafe Net\nshort\n00:03\t2412\t-20\t[ESS]\t\n00:04\t2412\tbad\t[ESS]\tOpen\n");
    CHECK(WkUiParseScan(reply, scan, 64) == 2); CHECK(scan[0].signal == -30);
    CHECK(scan[0].ssidLength == 8 && !memcmp(scan[0].ssid, "Cafe Net", 8));
    CHECK(scan[1].signal == 0 && scan[1].security == 0);
    CHECK(WkUiParseScan(reply, scan, 1) == 1 && scan[0].signal == -30);
    CHECK(WkUiParseScan("x\t1\t9999999999999999999999999999999\t[ESS]\tbad\n", scan, 64) == 1);
    CHECK(scan[0].signal == 0);
    CHECK(WkUiParseScan("x\t1\t-30junk\t[ESS]\tbad\n", scan, 64) == 1 && scan[0].signal == 0);
    memset(row, 'f', 120); row[120] = 0;
    sprintf(reply, "x\t1\t-5\t%s\tflags\n", row);
    CHECK(WkUiParseScan(reply, scan, 64) == 1 && strlen(scan[0].flags) == 95);
    CHECK(WkUiParseScan("x\t1\t-1\t[WEP]\tabc", scan, 64) == 1);
    CHECK(WkUiParseScan("x\t1\t-50\t[ESS]\tabc\nx\t1\tbad\t[ESS]\tabc\n", scan, 64) == 1 && scan[0].signal == -50);
    CHECK(WkUiParseScan("x\t1\tbad\t[ESS]\tabc\nx\t1\t-60\t[ESS]\tabc\n", scan, 64) == 1 && scan[0].signal == -60);
    CHECK(WkUiScanSecurity("[WEP2][ESS]") == 0);
    memset(row, 'W', 130); row[130] = 0; sprintf(reply, "[%s][WPA2-PSK-CCMP]", row);
    CHECK(WkUiScanSecurity(reply) == 3);
    CHECK(WkUiParseScan("x\t1\t-1\t[ESS]\tabc\nx\t1\t-2\t[WEP]\tabc", scan, 64) == 2);
    reply[0] = 0;
    for (i = 0; i < 70; i++) { sprintf(row, "x\t1\t-1\t[ESS]\tn%d\n", i); strcat(reply, row); }
    CHECK(WkUiParseScan(reply, scan, 64) == 64); CHECK(WkUiParseScan(reply, scan, 1) == 1);
    CHECK(WkUiParseScan(reply, scan, 0) == 0);
    SAME(scan[0].flags, "[ESS]");
    CHECK(WkUiParseScan("x\t1\t-1\t[ESS]\t12345678901234567890123456789012\nx\t1\t-1\t[ESS]\t123456789012345678901234567890123\n", scan, 64) == 1);
    CHECK(scan[0].ssidLength == 32);
    memset(reply, 'x', sizeof(reply)); CHECK(!WkUiParseScan(reply, scan, 64));
    CHECK(!WkUiParseSaved(reply, saved, 32)); WkUiParseStatus(reply, &status); CHECK(status.state == 0);
    CHECK(WkUiParseSaved("network id / ssid / bssid / flags\r\n2\tCafe\\x20Net\tany\t[CURRENT]\r\n7\tOff\tany\t[DISABLED]\nshort\n", saved, 32) == 2);
    CHECK(saved[0].id == 2 && saved[0].current && !saved[0].disabled);
    CHECK(saved[0].ssidLength == 8 && !memcmp(saved[0].ssid, "Cafe Net", 8));
    CHECK(saved[1].id == 7 && !saved[1].current && saved[1].disabled);
    CHECK(WkUiParseSaved("0\tx\tany\t", saved, 32) == 1);
    CHECK(!WkUiParseSaved("bad\tx\tany\t\n0\t\tany\t", saved, 32));
    reply[0] = 0; for (i = 0; i < 40; i++) { sprintf(row, "%d\tn%d\tany\t\n", i, i); strcat(reply, row); }
    CHECK(WkUiParseSaved(reply, saved, 32) == 32); CHECK(saved[31].id == 31);
    CHECK(!WkUiParseSaved(reply, saved, 0));
    CHECK(WkUiParseSaved("0\t12345678901234567890123456789012\tany\t\n1\t123456789012345678901234567890123\tany\t", saved, 32) == 1);
    for (i = 0; i < (int)ARRAY_SIZE(states); i++) {
        sprintf(reply, "wpa_state=%s\r\nssid=Cafe\\x20Net\r\nkey_mgmt=WPA2-PSK\npairwise_cipher=CCMP\n", states[i]);
        WkUiParseStatus(reply, &status);
        CHECK(status.state == (i == 0 ? 0 : i <= 3 ? 1 : i == 4 ? 2 : i <= 9 ? 3 : 4));
        CHECK(status.security == 3); SAME(status.cipher, "CCMP"); CHECK(status.ssidLength == 8);
    }
    WkUiParseStatus("key_mgmt=WPA2-PSK+SAE", &status); CHECK(status.security == 3);
    WkUiParseStatus("key_mgmt=WPA-PSK", &status); CHECK(status.security == 2);
    WkUiParseStatus("key_mgmt=NONE", &status); CHECK(status.security == 0);
    WkUiParseStatus("key_mgmt=EAP", &status); CHECK(status.security == 5);
    WkUiParseStatus("FAIL", &status); CHECK(status.state == 0 && !status.ssidLength && !status.cipher[0]);
    WkUiParseStatus("", &status); CHECK(status.state == 0);
    WkUiParseStatus(NULL, &status); CHECK(status.state == 0);
    WkUiParseStatus("ssid=123456789012345678901234567890123\npairwise_cipher=12345678901234567890", &status);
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
    static char reply[WKUI_REPLY_MAX+1];
    WkUiScanItem scan;
    WkUiSaved saved;
    WkUiStatus status, empty;

    fillReply(reply, "", "\t1\t-42\t[WEP]\tScan");
    CHECK(WkUiParseScan(reply, &scan, 1) == 1);
    CHECK(scan.signal == -42 && scan.security == WKUI_SEC_WEP &&
          scan.ssidLength == 4 && !memcmp(scan.ssid, "Scan", 4));
    allocFail = 1;
    CHECK(WkUiParseScan(reply, &scan, 1) == 0);
    allocFail = 0;

    fillReply(reply, "123\tSaved\t", "\t[CURRENT]");
    CHECK(WkUiParseSaved(reply, &saved, 1) == 1);
    CHECK(saved.id == 123 && saved.current &&
          saved.ssidLength == 5 && !memcmp(saved.ssid, "Saved", 5));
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

static void wording_ring(void)
{
    static const char * const names[] = { "Open", "WEP", "WPA-Personal", "WPA2-Personal", "WPA3 (cannot be joined with this adapter)", "Not supported" };
    WkUiStatus s; WkUiRing ring;
    char out[8192], want[8192], temp[256], longline[400];
    int i, f, is;
    unsigned long n;
    for (i = 0; i < 6; i++) SAME(WkUiSecurityName(i), names[i]);
    SAME(WkUiSecurityName(-1), "Not supported"); SAME(WkUiSecurityName(6), "Not supported");
    memset(&s, 0, sizeof(s)); memcpy(s.ssid, "Cafe", 4); s.ssidLength = 4; s.security = 3;
    WkUiStateText(&s, out, sizeof(out)); SAME(out, "Not connected.");
    s.state = 1; WkUiStateText(&s, out, sizeof(out)); SAME(out, "Not connected.");
    s.state = 2; WkUiStateText(&s, out, sizeof(out)); SAME(out, "Looking for networks.");
    s.state = 3; WkUiStateText(&s, out, sizeof(out)); SAME(out, "Connecting to Cafe.");
    s.state = 4; WkUiStateText(&s, out, sizeof(out)); SAME(out, "Connected to Cafe (WPA2-Personal).");
    strcpy(s.cipher, "CCMP"); WkUiStateText(&s, out, sizeof(out)); SAME(out, "Connected to Cafe (WPA2-Personal, CCMP).");
    WkUiStateText(&s, out, 5); SAME(out, "Conn");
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
int main(void)
{
    keys(); commands(); parsing(); wording_ring(); descriptors();
    parserBuffers(); hostEvents();
    printf("wpaprog_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
