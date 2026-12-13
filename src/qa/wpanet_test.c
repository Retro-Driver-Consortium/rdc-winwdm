/* wpanet_test.c - the window-free model of the Wi-Fi client windows below XP
 * (wpa/prog/wkwpanet.c; design record 0126, section 4), on the build host.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "wkwpanet.h"

#include "wifi_fixture.h"

static char fixtureSsid1[2];
static char fixtureSsid2[6];
static char fixtureSsid3[5];
static char fixtureSsid4[2];
static char fixtureSsid5[2];
static char fixtureSsid6[5];
static char fixtureSsid7[2];
static char fixtureSsid8[5];
static char fixtureSsid9[4];
static char fixtureSsid10[7];
static char fixtureSsid11[5];
static char fixtureSsid12[5];
static char fixtureSsid13[4];
static char fixtureKey1[65];
static char fixtureKey2[6];
static char fixtureKey3[7];
static char fixtureKey4[6];
static char fixtureKey5[10];
static char fixtureKey6[10];
static char fixtureKey7[6];


static int failures, checks;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

/* wkwpaui.c's PMK is not needed by these tests. */
int WkWpaPmk(const char *passphrase, const unsigned char *ssid, unsigned long ssidLength, unsigned char pmk[32])
{
    (void)passphrase; (void)ssid; (void)ssidLength;
    memset(pmk, 0x11, 32);
    return 0;
}

static void scanItem(WkUiScanItem *s, const char *ssid, int security, int signal)
{
    memset(s, 0, sizeof(*s));
    s->ssidLength = strlen(ssid);
    memcpy(s->ssid, ssid, s->ssidLength);
    s->security = security;
    s->signal = signal;
}

static void savedItem(WkUiSaved *s, unsigned long id, const char *ssid, int disabled)
{
    memset(s, 0, sizeof(*s));
    s->id = id;
    s->ssidLength = strlen(ssid);
    memcpy(s->ssid, ssid, s->ssidLength);
    s->disabled = disabled;
}

static void status(WkUiStatus *s, int state, const char *ssid, int security)
{
    memset(s, 0, sizeof(*s));
    s->state = state;
    s->ssidLength = ssid ? strlen(ssid) : 0;
    if (ssid) memcpy(s->ssid, ssid, s->ssidLength);
    s->security = security;
    s->securityGiven = 1;
}

static int named(const WkNetRow *r, const char *ssid)
{
    return r->ssidLength == strlen(ssid) && !memcmp(r->ssid, ssid, r->ssidLength);
}

static void bars(void)
{
    CHECK(WkNetBars(-40) == 5); CHECK(WkNetBars(-55) == 5); CHECK(WkNetBars(-56) == 4);
    CHECK(WkNetBars(-62) == 4); CHECK(WkNetBars(-63) == 3); CHECK(WkNetBars(-69) == 3);
    CHECK(WkNetBars(-70) == 2); CHECK(WkNetBars(-76) == 2); CHECK(WkNetBars(-77) == 1);
    CHECK(WkNetBars(-83) == 1); CHECK(WkNetBars(-84) == 0); CHECK(WkNetBars(-120) == 0);
    CHECK(WkNetBars(0) == 0); CHECK(WkNetBars(1) == 1); CHECK(WkNetBars(20) == 1);
    CHECK(WkNetBars(21) == 2); CHECK(WkNetBars(81) == 5); CHECK(WkNetBars(100) == 5);
    CHECK(WkNetBars(250) == 5);
    CHECK(!strcmp(WkNetSignalName(5), "Strong")); CHECK(!strcmp(WkNetSignalName(4), "Strong"));
    CHECK(!strcmp(WkNetSignalName(3), "Good")); CHECK(!strcmp(WkNetSignalName(2), "Fair"));
    CHECK(!strcmp(WkNetSignalName(1), "Weak")); CHECK(!strcmp(WkNetSignalName(0), "Very weak"));
    CHECK(!strcmp(WkNetSignalName(-3), "Very weak"));
}

static void rows(void)
{
    WkUiScanItem scan[6];
    WkUiSaved saved[3];
    WkUiStatus st;
    WkNetRow r[8];
    int n;
    scanItem(&scan[0], fixtureSsid6, WKUI_SEC_OPEN, -50);
    scanItem(&scan[1], fixtureSsid10, WKUI_SEC_WPA, -80);
    scanItem(&scan[2], fixtureSsid8, WKUI_SEC_WPA2, -70);
    scanItem(&scan[3], fixtureSsid13, WKUI_SEC_WEP, -50);
    scanItem(&scan[4], fixtureSsid2, WKUI_SEC_WPA2, -50);
    scanItem(&scan[5], "", WKUI_SEC_OPEN, -30);
    savedItem(&saved[0], 3, fixtureSsid10, 0);
    savedItem(&saved[1], 5, fixtureSsid8, 0);
    savedItem(&saved[2], 7, fixtureSsid3, 1);
    status(&st, WKUI_STATE_CONNECTED, fixtureSsid8, WKUI_SEC_WPA2);
    n = WkNetRows(scan, 6, saved, 3, &st, NULL, 0, r, 8);
    CHECK(n == 5);
    /* connected, saved, then by bars, then by name */
    CHECK(named(&r[0], fixtureSsid8) && r[0].state == WKNET_STATE_CONNECTED && r[0].saved && r[0].savedId == 5);
    CHECK(named(&r[1], fixtureSsid10) && r[1].saved && r[1].savedId == 3 && r[1].state == WKNET_STATE_NONE);
    CHECK(named(&r[2], fixtureSsid2) && named(&r[3], fixtureSsid6) && named(&r[4], fixtureSsid13));
    CHECK(r[2].locked && !r[3].locked && r[4].locked && r[0].bars == 2 && r[1].bars == 1 && r[3].bars == 5);
    CHECK(!strcmp(WkNetRowStatus(&r[0]), "Connected")); CHECK(!strcmp(WkNetRowStatus(&r[1]), "Saved"));
    CHECK(!strcmp(WkNetRowStatus(&r[2]), ""));
    CHECK(WkNetFind(r, n, (const unsigned char *)fixtureSsid6, 4, WKUI_SEC_OPEN) == 3);
    CHECK(WkNetFind(r, n, (const unsigned char *)fixtureSsid6, 4, WKUI_SEC_WEP) == -1);
    /* the connected network not in the scan */
    status(&st, WKUI_STATE_CONNECTED, fixtureSsid3, WKUI_SEC_WPA2);
    n = WkNetRows(scan, 5, saved, 3, &st, NULL, 0, r, 8);
    CHECK(n == 6 && named(&r[0], fixtureSsid3) && r[0].bars == 0 && r[0].state == WKNET_STATE_CONNECTED && r[0].saved);
    /* connecting, named by STATUS or by the last asked */
    status(&st, WKUI_STATE_CONNECTING, fixtureSsid6, WKUI_SEC_OPEN);
    n = WkNetRows(scan, 5, saved, 3, &st, NULL, 0, r, 8);
    CHECK(named(&r[0], fixtureSsid6) && r[0].state == WKNET_STATE_CONNECTING);
    CHECK(!strcmp(WkNetRowStatus(&r[0]), "Connecting"));
    status(&st, WKUI_STATE_SCANNING, NULL, 0);
    n = WkNetRows(scan, 5, saved, 3, &st, (const unsigned char *)fixtureSsid13, 3, r, 8);
    CHECK(named(&r[0], fixtureSsid13) && r[0].state == WKNET_STATE_CONNECTING);
    status(&st, WKUI_STATE_NOT_CONNECTED, NULL, 0);
    n = WkNetRows(scan, 5, saved, 3, &st, (const unsigned char *)fixtureSsid13, 3, r, 8);
    CHECK(named(&r[0], fixtureSsid8) && r[0].state == WKNET_STATE_NONE);
    /* the bound, and no status */
    CHECK(WkNetRows(scan, 5, saved, 3, NULL, NULL, 0, r, 2) == 2);
    CHECK(WkNetRows(scan, 5, NULL, 0, NULL, NULL, 0, r, 8) == 5 && named(&r[0], fixtureSsid2));
    /* stable among equals */
    scanItem(&scan[0], fixtureSsid11, WKUI_SEC_OPEN, -50);
    scanItem(&scan[1], fixtureSsid11, WKUI_SEC_WPA2, -50);
    n = WkNetRows(scan, 2, NULL, 0, NULL, NULL, 0, r, 8);
    CHECK(n == 2 && r[0].security == WKUI_SEC_OPEN && r[1].security == WKUI_SEC_WPA2);
    /* rows of one SSID told apart by security: the connected one is the one
     * whose security STATUS gives, not the first of the name */
    status(&st, WKUI_STATE_CONNECTED, fixtureSsid11, WKUI_SEC_WPA2);
    n = WkNetRows(scan, 2, NULL, 0, &st, NULL, 0, r, 8);
    CHECK(n == 2 && r[0].security == WKUI_SEC_WPA2 && r[0].state == WKNET_STATE_CONNECTED);
    CHECK(r[1].security == WKUI_SEC_OPEN && r[1].state == WKNET_STATE_NONE);
    /* WEP is told as open by STATUS: the open-class row */
    scanItem(&scan[0], fixtureSsid11, WKUI_SEC_WPA, -50);
    scanItem(&scan[1], fixtureSsid11, WKUI_SEC_WEP, -50);
    status(&st, WKUI_STATE_CONNECTING, fixtureSsid11, WKUI_SEC_OPEN);
    n = WkNetRows(scan, 2, NULL, 0, &st, NULL, 0, r, 8);
    CHECK(n == 2 && r[0].security == WKUI_SEC_WEP && r[0].state == WKNET_STATE_CONNECTING);
    CHECK(r[1].state == WKNET_STATE_NONE);
    /* STATUS in ASSOCIATING names the network but no security: of one SSID
     * with two securities neither row is marked; a lone SSID is. */
    scanItem(&scan[0], fixtureSsid11, WKUI_SEC_OPEN, -50);
    scanItem(&scan[1], fixtureSsid11, WKUI_SEC_WPA2, -50);
    status(&st, WKUI_STATE_CONNECTING, fixtureSsid11, WKUI_SEC_OPEN); st.securityGiven = 0;
    n = WkNetRows(scan, 2, NULL, 0, &st, NULL, 0, r, 8);
    CHECK(n == 2 && r[0].state == WKNET_STATE_NONE && r[1].state == WKNET_STATE_NONE);
    n = WkNetRows(scan + 1, 1, NULL, 0, &st, NULL, 0, r, 8);
    CHECK(n == 1 && r[0].security == WKUI_SEC_WPA2 && r[0].state == WKNET_STATE_CONNECTING);
    /* The window's own choice, while SCANNING, still marks a row of a
     * shared SSID. */
    status(&st, WKUI_STATE_SCANNING, NULL, 0);
    n = WkNetRows(scan, 2, NULL, 0, &st, (const unsigned char *)fixtureSsid11, strlen(fixtureSsid11), r, 8);
    CHECK(n == 2 && (r[0].state == WKNET_STATE_CONNECTING) != (r[1].state == WKNET_STATE_CONNECTING));

    scanItem(&scan[0], fixtureSsid9, WKUI_SEC_OPEN, -50);
    scanItem(&scan[1], fixtureSsid9, WKUI_SEC_WPA2, -50);
    savedItem(&saved[0], 9, fixtureSsid9, 0);
    status(&st, WKUI_STATE_CONNECTED, fixtureSsid9, WKUI_SEC_WPA2);
    n = WkNetRows(scan, 1, saved, 1, &st, NULL, 0, r, 8);
    CHECK(n == 2 && named(&r[0], fixtureSsid9) && r[0].security == WKUI_SEC_WPA2 &&
          r[0].state == WKNET_STATE_CONNECTED && r[0].bars == 0 && r[0].saved && r[0].savedId == 9 &&
          named(&r[1], fixtureSsid9) && r[1].security == WKUI_SEC_OPEN && r[1].state == WKNET_STATE_NONE);
    n = WkNetRows(scan, 2, saved, 1, &st, NULL, 0, r, 8);
    CHECK(n == 2 && r[0].security == WKUI_SEC_WPA2 && r[0].state == WKNET_STATE_CONNECTED &&
          r[0].bars == 5 && r[1].security == WKUI_SEC_OPEN && r[1].state == WKNET_STATE_NONE);
    status(&st, WKUI_STATE_CONNECTING, fixtureSsid9, WKUI_SEC_WPA2);
    n = WkNetRows(scan, 1, saved, 1, &st, NULL, 0, r, 8);
    CHECK(n == 1 && r[0].security == WKUI_SEC_OPEN && r[0].state == WKNET_STATE_NONE);
    n = WkNetRows(scan, 2, saved, 1, &st, NULL, 0, r, 8);
    CHECK(n == 2 && r[0].security == WKUI_SEC_WPA2 && r[0].state == WKNET_STATE_CONNECTING &&
          r[1].security == WKUI_SEC_OPEN && r[1].state == WKNET_STATE_NONE);
    status(&st, WKUI_STATE_CONNECTED, fixtureSsid9, WKUI_SEC_UNSUPPORTED);
    n = WkNetRows(scan, 1, saved, 1, &st, NULL, 0, r, 8);
    CHECK(n == 1 && r[0].security == WKUI_SEC_OPEN && r[0].state == WKNET_STATE_CONNECTED);
}

static void keys(void)
{
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA2, "", "") == WKNET_KEY_EMPTY);
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA2, fixtureKey7, fixtureKey4) == WKNET_KEY_MISMATCH);
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA2, fixtureKey7, fixtureKey7) == WKNET_KEY_BAD_PSK);
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA, fixtureKey5, fixtureKey5) == WKNET_KEY_OK);
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA2, fixtureKey5, fixtureKey6) == WKNET_KEY_MISMATCH);
    CHECK(WkNetKeyCheck(WKUI_SEC_WEP, fixtureKey2, fixtureKey2) == WKNET_KEY_OK);
    CHECK(WkNetKeyCheck(WKUI_SEC_WEP, fixtureKey3, fixtureKey3) == WKNET_KEY_BAD_WEP);
    CHECK(WkNetKeyCheck(WKUI_SEC_OPEN, fixtureKey2, fixtureKey2) == WKNET_KEY_BAD_SECURITY);
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA3_ONLY, fixtureKey5, fixtureKey5) == WKNET_KEY_BAD_SECURITY);
    CHECK(WkNetKeyCheck(WKUI_SEC_WPA2, fixtureKey5, NULL) == WKNET_KEY_MISMATCH);
    CHECK(!strcmp(WkNetKeyError(WKNET_KEY_MISMATCH), "The two keys are not the same."));
    CHECK(!strcmp(WkNetKeyError(WKNET_KEY_OK), "")); CHECK(!strcmp(WkNetKeyError(99), ""));
}

static int has(char cmds[][WKUI_CMD_MAX], int n, const char *text)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(cmds[i], text)) return i;
    return -1;
}

static void preferred(void)
{
    WkUiSaved saved[4];
    WkNetPreferred list[4], tmp;
    char cmds[16][WKUI_CMD_MAX], text[64];
    char fixtureText[96], wepHex[11], wepCommand[40];
    int ok, n;
    CHECK(WkNetParsePriority("5\n", &ok) == 5 && ok); CHECK(WkNetParsePriority("-2\r\n", &ok) == -2 && ok);
    CHECK(WkNetParsePriority("FAIL\n", &ok) == 0 && !ok); CHECK(WkNetParsePriority("", &ok) == 0 && !ok);
    CHECK(WkNetParsePriority("1 2", &ok) == 0 && !ok); CHECK(WkNetParsePriority(NULL, &ok) == 0 && !ok);
    CHECK(WkNetParsePriority("1000000000", &ok) == 1000000000L && ok);
    CHECK(WkNetParsePriority("2147483647", &ok) == 2147483647L && ok);
    CHECK(WkNetParsePriority("-2147483648", &ok) == -2147483647L - 1L && ok);
    CHECK(WkNetParsePriority("2147483648", &ok) == 0 && !ok);
    CHECK(WkNetParsePriority("99999999999", &ok) == 0 && !ok);
    CHECK(WkNetParsePriority("-2147483649", &ok) == 0 && !ok);
    CHECK(WkNetParsePriority("00000000001", &ok) == 0 && !ok);
    /* LIST_NETWORKS: the header, or with no adapter served the supplicant's
     * FAIL or nothing (an empty list); anything else refused. */
    CHECK(WkNetSavedReply("network id / ssid / bssid / flags\n", 1) == WKNET_SAVED_LIST);
    sprintf(fixtureText, "network id / ssid / bssid / flags\n0\t%s\tany\t[CURRENT]\n", fixtureSsid1);
    CHECK(WkNetSavedReply(fixtureText, 0) == WKNET_SAVED_LIST);
    CHECK(WkNetSavedReply("FAIL\n", 0) == WKNET_SAVED_NONE); CHECK(WkNetSavedReply("FAIL\r\n", 0) == WKNET_SAVED_NONE);
    CHECK(WkNetSavedReply("FAIL", 0) == WKNET_SAVED_NONE); CHECK(WkNetSavedReply("", 0) == WKNET_SAVED_NONE);
    CHECK(WkNetSavedReply("\n", 0) == WKNET_SAVED_NONE); CHECK(WkNetSavedReply("\r\n", 0) == WKNET_SAVED_NONE);
    CHECK(WkNetSavedReply("FAIL\n\r", 0) == WKNET_SAVED_REFUSED); CHECK(WkNetSavedReply("FAIL\rx", 0) == WKNET_SAVED_REFUSED);
    CHECK(WkNetSavedReply("FAIL\n", 1) == WKNET_SAVED_REFUSED); CHECK(WkNetSavedReply("", 1) == WKNET_SAVED_REFUSED);
    CHECK(WkNetSavedReply("0\tHome\tany\t[CURRENT]\n", 0) == WKNET_SAVED_REFUSED);
    CHECK(WkNetSavedReply("FAIL\n0\tHome\tany\t\n", 0) == WKNET_SAVED_REFUSED);
    CHECK(WkNetSavedReply("FAIL-BUSY\n", 0) == WKNET_SAVED_REFUSED); CHECK(WkNetSavedReply("OK\n", 0) == WKNET_SAVED_REFUSED);
    CHECK(WkNetSavedReply("network\n", 1) == WKNET_SAVED_REFUSED); CHECK(WkNetSavedReply("network\n", 0) == WKNET_SAVED_REFUSED);
    CHECK(WkNetSavedReply(NULL, 0) == WKNET_SAVED_REFUSED);
    CHECK(WkNetPreferredSecurity("WPA-PSK\n", "FAIL\n") == WKNET_PSEC_PSK);
    CHECK(WkNetPreferredSecurity("WPA-PSK WPA-PSK-SHA256", NULL) == WKNET_PSEC_PSK);
    CHECK(WkNetPreferredSecurity("WPA-PSK-SHA256", NULL) == WKNET_PSEC_OTHER);
    CHECK(WkNetPreferredSecurity("NONE\n", "*\n") == WKNET_PSEC_WEP);
    CHECK(WkNetPreferredSecurity("NONE", "FAIL") == WKNET_PSEC_OPEN);
    CHECK(WkNetPreferredSecurity("NONE", NULL) == WKNET_PSEC_OPEN);
    CHECK(WkNetPreferredSecurity("WPA-EAP", NULL) == WKNET_PSEC_OTHER);
    CHECK(WkNetPreferredSecurity(NULL, NULL) == WKNET_PSEC_OTHER);
    savedItem(&saved[0], 0, fixtureSsid1, 0);
    savedItem(&saved[1], 1, fixtureSsid4, 1);
    savedItem(&saved[2], 2, fixtureSsid5, 0);
    savedItem(&saved[3], 3, fixtureSsid7, 0);
    CHECK(WkNetPreferredFrom(saved, 4, list, 4) == 4);
    CHECK(list[0].automatic && !list[1].automatic && list[1].automaticBefore == 0);
    list[0].priority = 0; list[1].priority = 2; list[2].priority = 2; list[3].priority = 1;
    WkNetSortPreferred(list, 4);
    CHECK(list[0].id == 1 && list[1].id == 2 && list[2].id == 3 && list[3].id == 0);
    /* nothing edited: nothing sent */
    CHECK(WkNetApplyCommands(list, 4, cmds, 16) == 0);
    /* automatic changed only */
    list[3].automatic = 0;
    n = WkNetApplyCommands(list, 4, cmds, 16);
    CHECK(n == 2 && !strcmp(cmds[0], "SET_NETWORK 0 disabled 1") && !strcmp(cmds[1], "SAVE_CONFIG"));
    list[3].automatic = 1;
    /* removed only: no renumbering, the others keep their order */
    list[1].removed = 1;
    n = WkNetApplyCommands(list, 4, cmds, 16);
    CHECK(n == 2 && !strcmp(cmds[0], "REMOVE_NETWORK 2") && !strcmp(cmds[1], "SAVE_CONFIG"));
    list[1].removed = 0;
    /* moved: 3 up to the top -> 3,1,2,0 with 4,3,2,1; only differing ones */
    tmp = list[2]; list[2] = list[1]; list[1] = list[0]; list[0] = tmp;
    n = WkNetApplyCommands(list, 4, cmds, 16);
    CHECK(has(cmds, n, "SET_NETWORK 3 priority 4") >= 0 && has(cmds, n, "SET_NETWORK 1 priority 3") >= 0);
    CHECK(has(cmds, n, "SET_NETWORK 2 priority 2") == -1 && has(cmds, n, "SET_NETWORK 0 priority 1") >= 0);
    CHECK(n == 4 && !strcmp(cmds[n-1], "SAVE_CONFIG"));
    CHECK(WkNetApplyCommands(list, 4, cmds, 3) == -1);
    /* The reordered list can start with priorities at either 32-bit limit. */
    list[0].priority = -2147483647L - 1L;
    list[1].priority = 2147483647L;
    list[3].priority = 1000000000L;
    n = WkNetApplyCommands(list, 4, cmds, 16);
    CHECK(n == 4 && !strcmp(cmds[0], "SET_NETWORK 3 priority 4") &&
          !strcmp(cmds[1], "SET_NETWORK 1 priority 3") && !strcmp(cmds[2], "SET_NETWORK 0 priority 1") &&
          !strcmp(cmds[3], "SAVE_CONFIG"));
    /* key changes */
    list[0].security = WKNET_PSEC_PSK;
    CHECK(!WkNetKeyCommands(&list[0], fixtureKey7, NULL));
    CHECK(WkNetKeyCommands(&list[0], fixtureKey1, NULL));
    sprintf(fixtureText, "SET_NETWORK 3 psk %s", fixtureKey1);
    CHECK(list[0].keyCount == 1 && !strcmp(list[0].key[0], fixtureText));
    list[1].security = WKNET_PSEC_WEP;
    CHECK(WkNetKeyCommands(&list[1], NULL, fixtureKey2) && list[1].keyCount == 2);
    WkUiHexEncode((const unsigned char *)fixtureKey2, 5, wepHex);
    sprintf(wepCommand, "SET_NETWORK 1 wep_key0 %s", wepHex);
    CHECK(!strcmp(list[1].key[0], wepCommand) && !strcmp(list[1].key[1], "SET_NETWORK 1 wep_tx_keyidx 0"));
    list[2].security = WKNET_PSEC_OPEN;
    CHECK(!WkNetKeyCommands(&list[2], NULL, fixtureKey2) && list[2].keyCount == 0);
    n = WkNetApplyCommands(list, 4, cmds, 16);
    CHECK(n == 7 && has(cmds, n, "SET_NETWORK 1 wep_tx_keyidx 0") >= 0 && !strcmp(cmds[6], "SAVE_CONFIG"));
    WkNetPreferredText(&list[1], text, sizeof(text));
    sprintf(fixtureText, "%s\tmanual", fixtureSsid4);
    CHECK(!strcmp(text, fixtureText));
    WkNetPreferredText(&list[0], text, 4);
    sprintf(fixtureText, "%s\ta", fixtureSsid7);
    CHECK(!strcmp(text, fixtureText));
    CHECK(!strcmp(WkNetPreferredSecurityName(WKNET_PSEC_PSK), "WPA-Personal or WPA2-Personal"));
    CHECK(!strcmp(WkNetPreferredSecurityName(9), "Other"));
}

static void connect(void)
{
    WkUiSaved saved[3];
    WkNetPreferred list[3];
    char cmds[12][WKUI_CMD_MAX];
    int n, s;
    savedItem(&saved[0], 0, fixtureSsid8, 0);
    savedItem(&saved[1], 1, fixtureSsid6, 1);
    savedItem(&saved[2], 2, fixtureSsid12, 0);
    WkNetPreferredFrom(saved, 3, list, 3);
    list[0].priority = 2; list[1].priority = 0; list[2].priority = 1;
    WkNetSortPreferred(list, 3);   /* highest priority first */
    n = WkNetConnectCommands(list, 3, 1, cmds, 12);
    CHECK(n == 5 && !strcmp(cmds[0], "SET_NETWORK 1 priority 3"));
    CHECK(has(cmds, n, "SET_NETWORK 0 priority 2") == -1 && has(cmds, n, "SET_NETWORK 2 priority 1") == -1);
    s = has(cmds, n, "SELECT_NETWORK 1");
    CHECK(s >= 0 && s > has(cmds, n, "SET_NETWORK 1 priority 3"));
    CHECK(has(cmds, n, "SET_NETWORK 0 disabled 0") > s && has(cmds, n, "SET_NETWORK 2 disabled 0") > s);
    CHECK(has(cmds, n, "SET_NETWORK 1 disabled 0") == -1 && !strcmp(cmds[n-1], "SAVE_CONFIG"));
    /* the first alone at the top: no priority commands */
    n = WkNetConnectCommands(list, 3, 0, cmds, 12);
    CHECK(n == 3 && !strcmp(cmds[0], "SELECT_NETWORK 0") && !strcmp(cmds[1], "SET_NETWORK 2 disabled 0"));
    /* the first but tied: renumbered */
    list[1].priority = 2;
    n = WkNetConnectCommands(list, 3, 0, cmds, 12);
    CHECK(has(cmds, n, "SET_NETWORK 0 priority 3") >= 0 && has(cmds, n, "SET_NETWORK 2 priority 2") == -1);
    CHECK(has(cmds, n, "SET_NETWORK 1 priority 1") >= 0);
    CHECK(WkNetConnectCommands(list, 3, 9, cmds, 12) == -1);
    CHECK(WkNetConnectCommands(list, 3, 0, cmds, 2) == -1);
    CHECK(WkNetConnectCommands(list, 1, 0, cmds, 12) == 2);
}

static void notices(void)
{
    WkUiStatus st;
    char fixtureText[80];
    char text[80];
    status(&st, WKUI_STATE_CONNECTED, fixtureSsid8, WKUI_SEC_WPA2);
    sprintf(fixtureText, "Connected to %s.", fixtureSsid8);
    CHECK(WkNetNotice(WKUI_STATE_CONNECTING, NULL, 0, &st, text, sizeof(text)) && !strcmp(text, fixtureText));
    CHECK(!WkNetNotice(WKUI_STATE_CONNECTED, (const unsigned char *)fixtureSsid8, 4, &st, text, sizeof(text)) && !*text);
    status(&st, WKUI_STATE_NOT_CONNECTED, NULL, 0);
    sprintf(fixtureText, "Disconnected from %s.", fixtureSsid8);
    CHECK(WkNetNotice(WKUI_STATE_CONNECTED, (const unsigned char *)fixtureSsid8, 4, &st, text, sizeof(text)) &&
          !strcmp(text, fixtureText));
    status(&st, WKUI_STATE_UNKNOWN, NULL, 0);
    CHECK(WkNetNotice(WKUI_STATE_CONNECTED, (const unsigned char *)fixtureSsid8, 4, &st, text, sizeof(text)));
    status(&st, WKUI_STATE_SCANNING, NULL, 0);
    CHECK(!WkNetNotice(WKUI_STATE_CONNECTED, (const unsigned char *)fixtureSsid8, 4, &st, text, sizeof(text)));
    CHECK(!WkNetNotice(WKUI_STATE_NOT_CONNECTED, NULL, 0, &st, text, sizeof(text)));
    CHECK(WkNetNotice(WKUI_STATE_UNKNOWN, NULL, 0, NULL, text, sizeof(text)) == 0);
    CHECK(!strcmp(WkNetText(WKNET_W_BALLOON_TITLE), "RDC Wireless Networks") && !strcmp(WkNetText(-1), ""));
}

int main(void)
{
    WifiFixture(fixtureSsid1, 1, 1);
    WifiFixture(fixtureSsid2, 5, 2);
    WifiFixture(fixtureSsid3, 4, 3);
    WifiFixture(fixtureSsid4, 1, 4);
    WifiFixture(fixtureSsid5, 1, 5);
    WifiFixture(fixtureSsid6, 4, 6);
    WifiFixture(fixtureSsid7, 1, 7);
    WifiFixture(fixtureSsid8, 4, 8);
    WifiFixture(fixtureSsid9, 3, 9);
    WifiFixture(fixtureSsid10, 6, 10);
    WifiFixture(fixtureSsid11, 4, 11);
    WifiFixture(fixtureSsid12, 4, 12);
    WifiFixture(fixtureSsid13, 3, 13);
    WifiFixture(fixtureKey1, 64, 14);
    for (unsigned i = 0; i < 64; ++i) fixtureKey1[i] = (char)('0' + fixtureKey1[i] % 10);
    WifiFixture(fixtureKey2, 5, 15);
    WifiFixture(fixtureKey3, 6, 16);
    WifiFixture(fixtureKey4, 5, 17);
    WifiFixture(fixtureKey5, 9, 18);
    WifiFixture(fixtureKey6, 9, 19);
    WifiFixture(fixtureKey7, 5, 20);
    bars();
    rows();
    keys();
    preferred();
    connect();
    notices();
    printf("wpanet_test: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
