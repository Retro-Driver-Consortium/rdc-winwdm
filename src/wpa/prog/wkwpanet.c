/* wkwpanet.c - the window-free model of the Wi-Fi client windows below XP
 * (design record 0126, section 4); see wkwpanet.h. No key is kept here
 * beyond the caller's buffers, which the caller wipes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <string.h>
#include <stdio.h>
#include "wkwpanet.h"

/* Record 0126, section 7: drafts for the maintainers (roadmap question 566). */
static const char * const words[] = {
    "Choose a network, then click Connect:", "Name", "Security", "Signal", "Status",
    "&Connect", "&Disconnect", "Network key", "The network \"%s\" needs a key (%s).",
    "Type the key, then type it again to confirm it.",
    "Add a hidden network", "Preferred networks", "The changes could not all be saved.",
    "Network properties", "automatic", "manual",
    "This program is for Windows NT 3.1 to 3.51. On this system use RDC Wireless Networks (WKWPA.EXE).",
    "RDC Wireless Networks"
};
static const char * const signalWords[] = { "Very weak", "Weak", "Fair", "Good", "Strong" };
static const char * const statusWords[] = { "", "Connecting", "Connected", "Saved" };
static const char * const keyWords[] = {
    "", "Type the network key.", "The two keys are not the same.",
    "The key must be 8 to 63 characters, or 64 hexadecimal digits.",
    "The key must be 5 or 13 characters, or 10 or 26 hexadecimal digits.",
    "This network cannot be joined with a key."
};
static const char * const securityWords[] = { "Other", "Open", "WEP", "WPA-Personal or WPA2-Personal" };
static const char * const noticeWords[] = { "Connected to %s.", "Disconnected from %s." };

const char *WkNetText(int which)
{
    return which >= 0 && which < WKNET_W_COUNT ? words[which] : "";
}

int WkNetBars(int signal)
{
    if (signal < 0) {
        if (signal >= -55) return 5;
        if (signal >= -62) return 4;
        if (signal >= -69) return 3;
        if (signal >= -76) return 2;
        if (signal >= -83) return 1;
        return 0;
    }
    if (signal > 100) return WKNET_BARS_MAX;
    return (signal + 19) / 20;
}

const char *WkNetSignalName(int bars)
{
    if (bars >= 4) return signalWords[4];
    if (bars >= 1) return signalWords[bars];
    return signalWords[0];
}

static int sameSsid(const unsigned char *a, unsigned long al, const unsigned char *b, unsigned long bl)
{
    return al == bl && al && !memcmp(a, b, al);
}

/* The rank of a row in the list's order: smaller first. */
static int before(const WkNetRow *a, const WkNetRow *b)
{
    unsigned long n;
    int c;
    if ((a->state != WKNET_STATE_NONE) != (b->state != WKNET_STATE_NONE)) return a->state != WKNET_STATE_NONE;
    if (a->saved != b->saved) return a->saved;
    if (a->bars != b->bars) return a->bars > b->bars;
    n = a->ssidLength < b->ssidLength ? a->ssidLength : b->ssidLength;
    c = memcmp(a->ssid, b->ssid, n);
    if (c) return c < 0;
    return a->ssidLength < b->ssidLength;
}

/* How well a scanned security fits the security STATUS gives: 3 the same,
 * 2 the same class (STATUS tells WEP from open only by what was joined, and
 * WPA from WPA2 by key_mgmt), 0 another. */
static int fits(int scanned, int told)
{
    if (scanned == told) return 3;
    if ((told == WKUI_SEC_OPEN || told == WKUI_SEC_WEP) && (scanned == WKUI_SEC_OPEN || scanned == WKUI_SEC_WEP)) return 2;
    if ((told == WKUI_SEC_WPA || told == WKUI_SEC_WPA2) && (scanned == WKUI_SEC_WPA || scanned == WKUI_SEC_WPA2)) return 2;
    return 0;
}

/* The scan item STATUS's network is: of its SSID, the one whose security
 * fits best (record 0126, section 4.2: rows are told apart by SSID and
 * security); -1 for none. With no supported security told, match by SSID;
 * unique: only an SSID that one scan item has (a name STATUS gives before
 * it gives the security). */
static int named(const WkUiScanItem *scan, int scanCount, const unsigned char *ssid, unsigned long length,
                 int security, int told, int unique)
{
    int i, best = -1, score, bestScore = -1;
    for (i = 0; i < scanCount && scan && ssid; i++) {
        if (!sameSsid(scan[i].ssid, scan[i].ssidLength, ssid, length)) continue;
        if (unique && best >= 0) return -1;
        score = told ? fits(scan[i].security, security) : 0;
        if (!score && told && security >= WKUI_SEC_OPEN && security <= WKUI_SEC_WPA2) continue;
        if (score > bestScore) { best = i; bestScore = score; }
    }
    return best;
}

int WkNetRows(const WkUiScanItem *scan, int scanCount, const WkUiSaved *saved, int savedCount,
              const WkUiStatus *status, const unsigned char *last, unsigned long lastLength,
              WkNetRow *rows, int max)
{
    int i, j, n, found, between, current;
    WkNetRow row;
    const unsigned char *who;
    unsigned long whoLength;
    n = 0;
    if (!rows || max <= 0) return 0;
    between = status && (status->state == WKUI_STATE_SCANNING || status->state == WKUI_STATE_CONNECTING);
    who = status && status->ssidLength ? status->ssid : last;
    whoLength = status && status->ssidLength ? status->ssidLength : (last ? lastLength : 0);
    current = -1;
    if (status && status->state == WKUI_STATE_CONNECTED)
        current = named(scan, scanCount, status->ssid, status->ssidLength, status->security, 1, 0);
    else if (between)
        current = named(scan, scanCount, who, whoLength, status->security,
                        status->ssidLength != 0 && status->securityGiven,
                        status->ssidLength != 0 && !status->securityGiven);
    found = 0;
    for (i = 0; i <= scanCount && n < max; i++) {
        memset(&row, 0, sizeof(row));
        if (i < scanCount) {
            if (!scan || !scan[i].ssidLength || scan[i].ssidLength > WKUI_SSID_MAX) continue;
            memcpy(row.ssid, scan[i].ssid, scan[i].ssidLength);
            row.ssidLength = scan[i].ssidLength;
            row.security = scan[i].security;
            row.bars = WkNetBars(scan[i].signal);
        } else {
            /* The network STATUS names, when the scan has not got it. */
            if (found || !status || status->state != WKUI_STATE_CONNECTED || !status->ssidLength ||
                status->ssidLength > WKUI_SSID_MAX) break;
            memcpy(row.ssid, status->ssid, status->ssidLength);
            row.ssidLength = status->ssidLength;
            row.security = status->security;
        }
        row.locked = row.security != WKUI_SEC_OPEN;
        for (j = 0; j < savedCount && saved; j++)
            if (sameSsid(saved[j].ssid, saved[j].ssidLength, row.ssid, row.ssidLength)) {
                row.saved = 1;
                row.savedId = saved[j].id;
                break;
            }
        if (status && status->state == WKUI_STATE_CONNECTED && !found &&
            (i == current || i == scanCount)) {
            row.state = WKNET_STATE_CONNECTED;
            found = 1;
        } else if (between && who && !found && i == current) {
            row.state = WKNET_STATE_CONNECTING;
            found = 1;
        }
        /* Insertion keeps the order stable among rows of equal rank. */
        for (j = n; j > 0 && before(&row, &rows[j-1]); j--) rows[j] = rows[j-1];
        rows[j] = row;
        n++;
    }
    return n;
}

int WkNetFind(const WkNetRow *rows, int count, const unsigned char *ssid, unsigned long length, int security)
{
    int i;
    for (i = 0; i < count; i++)
        if (rows[i].security == security && sameSsid(rows[i].ssid, rows[i].ssidLength, ssid, length)) return i;
    return -1;
}

const char *WkNetRowStatus(const WkNetRow *row)
{
    if (row->state == WKNET_STATE_CONNECTED || row->state == WKNET_STATE_CONNECTING) return statusWords[row->state];
    return row->saved ? statusWords[3] : statusWords[0];
}

int WkNetKeyCheck(int security, const char *key, const char *confirm)
{
    if (security != WKUI_SEC_WEP && security != WKUI_SEC_WPA && security != WKUI_SEC_WPA2)
        return WKNET_KEY_BAD_SECURITY;
    if (!key || !*key) return WKNET_KEY_EMPTY;
    if (!confirm || strcmp(key, confirm)) return WKNET_KEY_MISMATCH;
    if (security == WKUI_SEC_WEP) return WkUiWepKey(key, NULL) ? WKNET_KEY_OK : WKNET_KEY_BAD_WEP;
    return WkUiKeyKind(key) != WKUI_KEY_BAD ? WKNET_KEY_OK : WKNET_KEY_BAD_PSK;
}

const char *WkNetKeyError(int result)
{
    return result > 0 && result <= WKNET_KEY_BAD_SECURITY ? keyWords[result] : keyWords[0];
}

int WkNetSavedReply(const char *reply, int served)
{
    static const char header[] = "network id / ssid / bssid / flags";
    if (!reply) return WKNET_SAVED_REFUSED;
    if (!strncmp(reply, header, sizeof(header) - 1)) return WKNET_SAVED_LIST;
    if (served) return WKNET_SAVED_REFUSED;
    if (!strncmp(reply, "FAIL", 4)) reply += 4;
    if (*reply == '\r') reply++;
    if (*reply == '\n') reply++;
    return *reply ? WKNET_SAVED_REFUSED : WKNET_SAVED_NONE;
}

long WkNetParsePriority(const char *reply, int *ok)
{
    unsigned long n = 0, limit, digit;
    int negative = 0, digits = 0;
    if (ok) *ok = 0;
    if (!reply) return 0;
    if (*reply == '-') { negative = 1; reply++; }
    limit = negative ? 2147483648UL : 2147483647UL;
    while (*reply >= '0' && *reply <= '9') {
        digit = (unsigned long)(*reply++ - '0');
        if (digits == 10 || n > (limit - digit) / 10UL) return 0;
        n = n * 10UL + digit;
        digits++;
    }
    if (*reply == '\r') reply++;
    if (*reply == '\n') reply++;
    if (!digits || *reply) return 0;
    if (ok) *ok = 1;
    if (negative && n == 2147483648UL) return -2147483647L - 1L;
    return negative ? -(long)n : (long)n;
}

/* A reply with its line end taken off, into out (cap bytes). */
/* text into out, cut at cap - 1 bytes; cap is not 0 (src/rt has no strncpy). */
static void copyOut(char *out, const char *text, unsigned long cap)
{
    unsigned long n;
    for (n = 0; text[n] && n + 1 < cap; n++) out[n] = text[n];
    out[n] = 0;
}

static void line(const char *reply, char *out, unsigned long cap)
{
    unsigned long n = 0;
    while (reply && reply[n] && reply[n] != '\r' && reply[n] != '\n' && n + 1 < cap) {
        out[n] = reply[n];
        n++;
    }
    out[n] = 0;
}

int WkNetPreferredSecurity(const char *keyMgmt, const char *wepKey0)
{
    char mgmt[64], wep[8];
    const char *p;
    line(keyMgmt, mgmt, sizeof(mgmt));
    line(wepKey0, wep, sizeof(wep));
    /* key_mgmt is a space-separated list of names. */
    for (p = mgmt; (p = strstr(p, "WPA-PSK")) != NULL; p++)
        if ((p == mgmt || p[-1] == ' ') && (!p[7] || p[7] == ' ')) return WKNET_PSEC_PSK;
    if (strcmp(mgmt, "NONE")) return WKNET_PSEC_OTHER;
    return !strcmp(wep, "*") ? WKNET_PSEC_WEP : WKNET_PSEC_OPEN;
}

int WkNetPreferredFrom(const WkUiSaved *saved, int savedCount, WkNetPreferred *list, int max)
{
    int i, n = 0;
    for (i = 0; i < savedCount && n < max; i++) {
        memset(&list[n], 0, sizeof(list[n]));
        list[n].id = saved[i].id;
        list[n].ssidLength = saved[i].ssidLength <= WKUI_SSID_MAX ? saved[i].ssidLength : 0;
        memcpy(list[n].ssid, saved[i].ssid, list[n].ssidLength);
        list[n].automaticBefore = list[n].automatic = !saved[i].disabled;
        n++;
    }
    return n;
}

static int preferredBefore(const WkNetPreferred *a, const WkNetPreferred *b)
{
    if (a->priority != b->priority) return a->priority > b->priority;
    return a->id < b->id;
}

void WkNetSortPreferred(WkNetPreferred *list, int count)
{
    int i, j;
    WkNetPreferred item;
    for (i = 1; i < count; i++) {
        item = list[i];
        for (j = i; j > 0 && preferredBefore(&item, &list[j-1]); j--) list[j] = list[j-1];
        list[j] = item;
    }
    WkUiWipe(&item, sizeof(item));
}

/* Appends one command; 0 when cmds is full. */
static int put(char cmds[][WKUI_CMD_MAX], int *n, int max, const char *text)
{
    if (*n >= max || strlen(text) >= WKUI_CMD_MAX) return 0;
    strcpy(cmds[(*n)++], text);
    return 1;
}

/* The priority commands that give the remaining entries of list, in order,
 * the priorities remaining - position: only those that differ. order[] holds
 * the remaining entries' indexes. */
static int priorities(const WkNetPreferred *list, const int *order, int remaining,
                      char cmds[][WKUI_CMD_MAX], int *n, int max)
{
    int p;
    char text[64];
    for (p = 0; p < remaining; p++) {
        if (list[order[p]].priority == (long)(remaining - p)) continue;
        sprintf(text, "SET_NETWORK %lu priority %d", list[order[p]].id, remaining - p);
        if (!put(cmds, n, max, text)) return 0;
    }
    return 1;
}

/* Whether the entries order[] lists are in their order by priority as read. */
static int inReadOrder(const WkNetPreferred *list, const int *order, int remaining)
{
    int p;
    for (p = 1; p < remaining; p++)
        if (!preferredBefore(&list[order[p-1]], &list[order[p]])) return 0;
    return 1;
}

int WkNetApplyCommands(const WkNetPreferred *list, int count, char cmds[][WKUI_CMD_MAX], int max)
{
    int i, k, n = 0, remaining = 0;
    int order[WKUI_SAVED_MAX];
    char text[64];
    if (count < 0 || count > WKUI_SAVED_MAX) return -1;
    for (i = 0; i < count; i++) {
        if (list[i].removed) {
            sprintf(text, "REMOVE_NETWORK %lu", list[i].id);
            if (!put(cmds, &n, max, text)) return -1;
        } else order[remaining++] = i;
    }
    if (!inReadOrder(list, order, remaining) && !priorities(list, order, remaining, cmds, &n, max)) return -1;
    for (i = 0; i < count; i++) {
        if (list[i].removed) continue;
        if (list[i].automatic != list[i].automaticBefore) {
            sprintf(text, "SET_NETWORK %lu disabled %d", list[i].id, list[i].automatic ? 0 : 1);
            if (!put(cmds, &n, max, text)) return -1;
        }
        for (k = 0; k < list[i].keyCount && k < 2; k++)
            if (!put(cmds, &n, max, list[i].key[k])) return -1;
    }
    if (n && !put(cmds, &n, max, "SAVE_CONFIG")) return -1;
    return n;
}

int WkNetConnectCommands(const WkNetPreferred *list, int count, unsigned long chosenId,
                         char cmds[][WKUI_CMD_MAX], int max)
{
    int i, n = 0, chosen = -1, remaining = 0;
    int order[WKUI_SAVED_MAX];
    char text[64];
    if (count < 0 || count > WKUI_SAVED_MAX) return -1;
    for (i = 0; i < count; i++)
        if (list[i].id == chosenId) chosen = i;
    if (chosen < 0) return -1;
    order[remaining++] = chosen;
    for (i = 0; i < count; i++)
        if (i != chosen) order[remaining++] = i;
    /* Already alone at the highest priority: the scan joins it as it is. */
    if (!(chosen == 0 && (count == 1 || list[0].priority > list[1].priority)) &&
        !priorities(list, order, remaining, cmds, &n, max)) return -1;
    sprintf(text, "SELECT_NETWORK %lu", chosenId);
    if (!put(cmds, &n, max, text)) return -1;
    for (i = 0; i < count; i++) {
        if (i == chosen || !list[i].automaticBefore) continue;
        sprintf(text, "SET_NETWORK %lu disabled 0", list[i].id);
        if (!put(cmds, &n, max, text)) return -1;
    }
    if (!put(cmds, &n, max, "SAVE_CONFIG")) return -1;
    return n;
}

int WkNetKeyCommands(WkNetPreferred *item, const char *psk64, const char *wepKey)
{
    unsigned char bytes[13];
    char hex[27];
    int length;
    item->keyCount = 0;
    if (item->security == WKNET_PSEC_PSK) {
        if (!psk64 || WkUiKeyKind(psk64) != WKUI_KEY_HEX64) return 0;
        sprintf(item->key[0], "SET_NETWORK %lu psk %s", item->id, psk64);
        item->keyCount = 1;
        return 1;
    }
    if (item->security != WKNET_PSEC_WEP || !wepKey) return 0;
    length = WkUiWepKey(wepKey, bytes);
    if (!length) return 0;
    WkUiHexEncode(bytes, (unsigned long)length, hex);
    sprintf(item->key[0], "SET_NETWORK %lu wep_key0 %s", item->id, hex);
    sprintf(item->key[1], "SET_NETWORK %lu wep_tx_keyidx 0", item->id);
    item->keyCount = 2;
    WkUiWipe(bytes, sizeof(bytes));
    WkUiWipe(hex, sizeof(hex));
    return 1;
}

void WkNetPreferredText(const WkNetPreferred *item, char *out, unsigned long cap)
{
    char name[WKUI_SSID_MAX + 1], text[WKUI_SSID_MAX + 24];
    WkUiSsidText(item->ssid, item->ssidLength, name, sizeof(name));
    sprintf(text, "%s\t%s", name, item->automatic ? words[WKNET_W_AUTOMATIC] : words[WKNET_W_MANUAL]);
    if (!cap) return;
    copyOut(out, text, cap);
}

const char *WkNetPreferredSecurityName(int security)
{
    return security >= WKNET_PSEC_OTHER && security <= WKNET_PSEC_PSK ? securityWords[security] : securityWords[0];
}

int WkNetNotice(int previousState, const unsigned char *previousSsid, unsigned long previousLength,
                const WkUiStatus *status, char *out, unsigned long cap)
{
    char name[WKUI_SSID_MAX + 1], text[WKUI_SSID_MAX + 32];
    if (!cap) return 0;
    out[0] = 0;
    if (!status) return 0;
    if (status->state == WKUI_STATE_CONNECTED && previousState != WKUI_STATE_CONNECTED) {
        WkUiSsidText(status->ssid, status->ssidLength, name, sizeof(name));
        sprintf(text, noticeWords[0], name);
    } else if (previousState == WKUI_STATE_CONNECTED &&
               (status->state == WKUI_STATE_NOT_CONNECTED || status->state == WKUI_STATE_UNKNOWN)) {
        WkUiSsidText(previousSsid, previousLength, name, sizeof(name));
        sprintf(text, noticeWords[1], name);
    } else return 0;
    copyOut(out, text, cap);
    return 1;
}
