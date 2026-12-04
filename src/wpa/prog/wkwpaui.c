/* wkwpaui.c - the portable part of the supplicant's programs (wkwpaui.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaui.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* Wording approval: roadmap question 566. */
static const char * const words[] = {
    "Open", "WEP", "WPA-Personal", "WPA2-Personal",
    "WPA3 (cannot be joined with this adapter)", "Not supported",
    "Not connected.", "Looking for networks.", "Connecting to %s.",
    "Connected to %s (%s, %s).", "Connected to %s (%s).",
    "The NDIS layer is not running.",
    "Add and bind the protocol in the network settings, from the kit's NDIS folder.",
    "This program lacks the privilege required by the wireless adapter door.",
    "No wireless adapter that this program can use was found.",
    "This Windows lacks the system's random number service, so WPA and WPA2 networks cannot be joined. Open and WEP networks still can.",
    "The key may be wrong.", "The network did not accept the connection.",
    "The network was not found.", "Run ipconfig /renew to get an address.",
    "Run WINIPCFG and renew to get an address."
};
static unsigned long limited(const char *s, unsigned long max)
{
    unsigned long n;
    if (!s) return 0;
    for (n = 0; n < max && s[n]; n++) {}
    return n;
}
static void copy(char *out, unsigned long cap, const char *s)
{
    unsigned long n;
    if (!cap) return;
    n = limited(s, cap - 1);
    if (n) memcpy(out, s, n);
    out[n] = 0;
}
static int hex(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
int WkUiKeyKind(const char *key)
{
    unsigned long n, i;
    int allhex;
    if (!key) return WKUI_KEY_BAD;
    n = limited(key, 65);
    allhex = 1;
    for (i = 0; i < n; i++) {
        if ((unsigned char)key[i] < 0x20 || (unsigned char)key[i] > 0x7e)
            return WKUI_KEY_BAD;
        if (hex(key[i]) < 0) allhex = 0;
    }
    if (n == 64 && allhex) return WKUI_KEY_HEX64;
    if (n >= 8 && n <= 63) return WKUI_KEY_PASSPHRASE;
    return WKUI_KEY_BAD;
}
unsigned long WkUiHexEncode(const unsigned char *bytes, unsigned long length, char *out)
{
    static const char digits[] = "0123456789abcdef";
    unsigned long i;
    for (i = 0; i < length; i++) {
        out[2*i] = digits[bytes[i] >> 4];
        out[2*i+1] = digits[bytes[i] & 15];
    }
    out[2*length] = 0;
    return 2*length;
}
void WkUiWipe(void *data, unsigned long length)
{
    volatile unsigned char *p;
    p = (volatile unsigned char *)data;
    while (length--) *p++ = 0;
}
int WkUiPskHex(const char *key, const unsigned char *ssid, unsigned long ssidLength, char hex64[65])
{
    unsigned char pmk[32];
    int kind, rc;
    unsigned long i;
    memset(hex64, 0, 65);
    kind = WkUiKeyKind(key);
    if (kind == WKUI_KEY_BAD || ssidLength > 32 || (!ssid && ssidLength))
        return WKWPA_ERR_BAD_KEY;
    if (kind == WKUI_KEY_HEX64) {
        for (i = 0; i < 64; i++) hex64[i] = "0123456789abcdef"[hex(key[i])];
        return WKWPA_OK;
    }
    rc = WkWpaPmk(key, ssid, ssidLength, pmk);
    if (rc == WKWPA_OK) WkUiHexEncode(pmk, 32, hex64);
    WkUiWipe(pmk, sizeof(pmk));
    return rc == WKWPA_OK ? WKWPA_OK : WKWPA_ERR_BAD_KEY;
}
int WkUiWepKey(const char *key, unsigned char *bytes)
{
    unsigned long n, i;
    unsigned char tmp[13];
    if (!key) return 0;
    n = limited(key, 27);
    if (n == 5 || n == 13) {
        for (i = 0; i < n; i++) {
            if ((unsigned char)key[i] < 0x20 || (unsigned char)key[i] > 0x7e) return 0;
            tmp[i] = (unsigned char)key[i];
        }
    } else if (n == 10 || n == 26) {
        for (i = 0; i < n; i++) if (hex(key[i]) < 0) return 0;
        n /= 2;
        for (i = 0; i < n; i++) tmp[i] = (unsigned char)((hex(key[2*i]) << 4) | hex(key[2*i+1]));
    } else return 0;
    if (bytes) memcpy(bytes, tmp, n);
    WkUiWipe(tmp, sizeof(tmp));
    return (int)n;
}
unsigned long WkUiDecodeSsid(const char *text, unsigned char out[WKUI_SSID_MAX])
{
    unsigned long i, n;
    unsigned char c;
    if (!text) return 0;
    n = 0;
    for (i = 0; i < WKUI_REPLY_MAX && text[i]; i++) {
        c = (unsigned char)text[i];
        if (c == '\\' && i + 1 < WKUI_REPLY_MAX && text[i+1]) {
            c = (unsigned char)text[++i];
            if (c == 'x' && i + 2 < WKUI_REPLY_MAX && text[i+1] && text[i+2] &&
                hex(text[i+1]) >= 0 && hex(text[i+2]) >= 0) {
                c = (unsigned char)((hex(text[i+1]) << 4) | hex(text[i+2]));
                i += 2;
            } else if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
            else if (c == 'e') c = 27;
            else if (c != '\\' && c != '"') {
                /* An unknown escape keeps the backslash as an ordinary byte. */
                c = '\\';
                i--;
            }
        }
        if (n == WKUI_SSID_MAX) return 0;
        out[n++] = c;
    }
    return n;
}
void WkUiSsidText(const unsigned char *ssid, unsigned long length, char *out, unsigned long cap)
{
    unsigned long i;
    if (!cap) return;
    for (i = 0; i < length && i < cap-1; i++)
        out[i] = ssid[i] >= 0x20 && ssid[i] <= 0x7e ? (char)ssid[i] : '?';
    out[i] = 0;
}
int WkUiBuildNetwork(const WkUiNetwork *n, unsigned long id, char cmds[][WKUI_CMD_MAX], int max)
{
    char ssid[65], wep[27];
    unsigned char bytes[13];
    int count, k, len;
    if (!n || !cmds || n->ssidLength == 0 || n->ssidLength > 32 ||
        n->security < WKUI_SEC_OPEN || n->security > WKUI_SEC_WPA2) return 0;
    count = 3 + (n->hidden != 0);
    if (n->security == WKUI_SEC_WEP) count += 2;
    if (n->security == WKUI_SEC_WPA || n->security == WKUI_SEC_WPA2) count += 2;
    if (max < count) return 0;
    len = 0;
    if (n->security == WKUI_SEC_WEP) {
        len = WkUiWepKey(n->wepKey, bytes);
        if (!len) return 0;
    }
    if (n->security >= WKUI_SEC_WPA && WkUiKeyKind(n->psk) != WKUI_KEY_HEX64) return 0;
    WkUiHexEncode(n->ssid, n->ssidLength, ssid);
    k = 0;
    sprintf(cmds[k++], "SET_NETWORK %lu ssid %s", id, ssid);
    sprintf(cmds[k++], "SET_NETWORK %lu key_mgmt %s", id, n->security >= WKUI_SEC_WPA ? "WPA-PSK" : "NONE");
    if (n->security >= WKUI_SEC_WPA) {
        sprintf(cmds[k++], "SET_NETWORK %lu proto %s", id, n->security == WKUI_SEC_WPA2 ? "WPA RSN" : "WPA");
        sprintf(cmds[k++], "SET_NETWORK %lu psk %s", id, n->psk);
    } else if (n->security == WKUI_SEC_WEP) {
        WkUiHexEncode(bytes, (unsigned long)len, wep);
        sprintf(cmds[k++], "SET_NETWORK %lu wep_key0 %s", id, wep);
        sprintf(cmds[k++], "SET_NETWORK %lu wep_tx_keyidx 0", id);
    }
    if (n->hidden) sprintf(cmds[k++], "SET_NETWORK %lu scan_ssid 1", id);
    sprintf(cmds[k++], "SET_NETWORK %lu disabled %d", id, n->automatic ? 0 : 1);
    WkUiWipe(bytes, sizeof(bytes));
    WkUiWipe(wep, sizeof(wep));
    return k;
}
int WkUiCommandAllowed(const char *command)
{
    static const char * const allowed[] = {
        "PING", "STATUS", "SCAN", "SCAN_RESULTS", "LIST_NETWORKS", "ADD_NETWORK",
        "SET_NETWORK", "SELECT_NETWORK", "ENABLE_NETWORK", "DISABLE_NETWORK",
        "REMOVE_NETWORK", "SAVE_CONFIG", "DISCONNECT", "RECONNECT", "REASSOCIATE",
        "WKWPA_ADAPTERS", "WKWPA_SELECT", "WKWPA_INFO", "EVENTS"
    };
    unsigned long n, i, word;
    if (!command) return 0;
    n = limited(command, WKUI_COMMAND_MAX);
    if (!n || n == WKUI_COMMAND_MAX) return 0;
    for (i = 0; i < n; i++)
        if (((unsigned char)command[i] < 32 && command[i] != '\t') || (unsigned char)command[i] >= 127) return 0;
    for (word = 0; word < n && command[word] != ' '; word++) {}
    for (i = 0; i < sizeof(allowed)/sizeof(allowed[0]); i++)
        if (strlen(allowed[i]) == word && !strncmp(command, allowed[i], word)) return 1;
    return 0;
}
int WkUiScanSecurity(const char *flags)
{
    const char *p, *end;
    char bracket[128];
    unsigned long n;
    int wpa, sae, unsupported, wep;
    wpa = sae = unsupported = wep = 0;
    if (!flags) return WKUI_SEC_OPEN;
    p = flags;
    while ((p = strchr(p, '[')) != NULL) {
        end = strchr(++p, ']');
        if (!end) break;
        n = (unsigned long)(end-p);
        if (n < sizeof(bracket)) {
            memcpy(bracket, p, n); bracket[n] = 0;
            if (!strncmp(bracket, "WPA2-", 5) || !strncmp(bracket, "RSN-", 4)) {
                if (strstr(bracket, "PSK")) return WKUI_SEC_WPA2;
                if (strstr(bracket, "SAE")) sae = 1;
                else unsupported = 1;
            } else if (!strncmp(bracket, "WPA-", 4)) {
                if (strstr(bracket, "PSK")) wpa = 1;
                else unsupported = 1;
            } else if (!strcmp(bracket, "WEP")) wep = 1;
        }
        p = end + 1;
    }
    if (wpa) return WKUI_SEC_WPA;
    if (sae) return WKUI_SEC_WPA3_ONLY;
    if (unsupported) return WKUI_SEC_UNSUPPORTED;
    return wep ? WKUI_SEC_WEP : WKUI_SEC_OPEN;
}
/* A full reply-sized line avoids silently accepting a truncated SSID. */
static int line(const char **p, unsigned long *left, char *out)
{
    unsigned long n;
    if (!*p || !*left || !**p) return 0;
    n = 0;
    while (*left && **p && **p != '\n') {
        out[n++] = *(*p)++; --*left;
    }
    if (*left && **p == '\n') { ++*p; --*left; }
    if (n && out[n-1] == '\r') n--;
    out[n] = 0;
    return 1;
}
static int columns(char *s, char **v, int count)
{
    int i;
    v[0] = s;
    for (i = 1; i < count; i++) {
        s = strchr(s, '\t');
        if (!s) return 0;
        *s++ = 0; v[i] = s;
    }
    return 1;
}
static int signal_number(const char *s)
{
    unsigned long n, limit, digit;
    int negative;
    negative = *s == '-';
    if (*s == '-' || *s == '+') s++;
    if (!*s) return 0;
    n = 0; limit = negative ? 2147483648UL : 2147483647UL;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        digit = (unsigned long)(*s++ - '0');
        if (n > (limit-digit)/10) return 0;
        n = n*10+digit;
    }
    if (negative && n == 2147483648UL) return -2147483647-1;
    return negative ? -(int)n : (int)n;
}
/* A signal that is not a number reads 0, which is above every real dBm value:
 * it ranks lowest, so that a malformed line never replaces a good one. */
static int signal_rank(int signal)
{
    return signal ? signal : -2147483647 - 1;
}
/* Watcom builds without stack probes, so a full reply needs heap storage. */
int WkUiParseScan(const char *reply, WkUiScanItem *items, int max)
{
    char *buf, *v[5];
    WkUiScanItem item;
    unsigned long left;
    int count, i;
    buf = malloc(WKUI_REPLY_MAX+1);
    if (!buf) return 0;
    left = WKUI_REPLY_MAX; count = 0;
    while (line(&reply, &left, buf)) {
        if (!columns(buf, v, 5)) continue;
        memset(&item, 0, sizeof(item));
        item.ssidLength = WkUiDecodeSsid(v[4], item.ssid);
        if (!item.ssidLength) continue;
        item.security = WkUiScanSecurity(v[3]);
        item.signal = signal_number(v[2]);
        copy(item.flags, sizeof(item.flags), v[3]);
        for (i = 0; i < count; i++)
            if (items[i].security == item.security && items[i].ssidLength == item.ssidLength &&
                !memcmp(items[i].ssid, item.ssid, item.ssidLength)) break;
        if (i < count) {
            if (signal_rank(item.signal) > signal_rank(items[i].signal)) items[i] = item;
        } else if (count < max) items[count++] = item;
    }
    free(buf);
    return count;
}
static int decimal(const char *s, unsigned long *value)
{
    unsigned long n, digit;
    if (!s || !*s) return 0;
    n = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        digit = (unsigned long)(*s++ - '0');
        /* The protocol is 32-bit even on a wider host. */
        if (n > (0xffffffffUL-digit)/10) return 0;
        n = n*10 + digit;
    }
    *value = n;
    return 1;
}
int WkUiParseSaved(const char *reply, WkUiSaved *items, int max)
{
    char *buf, *v[4];
    WkUiSaved item;
    unsigned long left;
    int count;
    buf = malloc(WKUI_REPLY_MAX+1);
    if (!buf) return 0;
    count = 0; left = WKUI_REPLY_MAX;
    while (line(&reply, &left, buf)) {
        if (!columns(buf, v, 4)) continue;
        memset(&item, 0, sizeof(item));
        if (!decimal(v[0], &item.id)) continue;
        item.ssidLength = WkUiDecodeSsid(v[1], item.ssid);
        if (!item.ssidLength) continue;
        item.current = strstr(v[3], "[CURRENT]") != NULL;
        item.disabled = strstr(v[3], "[DISABLED]") != NULL;
        if (count < max) items[count++] = item;
    }
    free(buf);
    return count;
}
void WkUiParseStatus(const char *reply, WkUiStatus *status)
{
    char *buf, *v;
    unsigned long left;
    memset(status, 0, sizeof(*status));
    buf = malloc(WKUI_REPLY_MAX+1);
    if (!buf) return;
    left = WKUI_REPLY_MAX;
    while (line(&reply, &left, buf)) {
        v = strchr(buf, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(buf, "ssid")) status->ssidLength = WkUiDecodeSsid(v, status->ssid);
        else if (!strcmp(buf, "pairwise_cipher")) copy(status->cipher, sizeof(status->cipher), v);
        else if (!strcmp(buf, "key_mgmt")) {
            if (!strcmp(v, "WPA2-PSK") || !strcmp(v, "WPA2-PSK+SAE")) status->security = WKUI_SEC_WPA2;
            else if (!strcmp(v, "WPA-PSK")) status->security = WKUI_SEC_WPA;
            else if (!strcmp(v, "NONE")) status->security = WKUI_SEC_OPEN;
            else status->security = WKUI_SEC_UNSUPPORTED;
        } else if (!strcmp(buf, "wpa_state")) {
            if (!strcmp(v, "COMPLETED")) status->state = WKUI_STATE_CONNECTED;
            else if (!strcmp(v, "DISCONNECTED") || !strcmp(v, "INACTIVE") || !strcmp(v, "INTERFACE_DISABLED")) status->state = WKUI_STATE_NOT_CONNECTED;
            else if (!strcmp(v, "SCANNING")) status->state = WKUI_STATE_SCANNING;
            else if (!strcmp(v, "AUTHENTICATING") || !strcmp(v, "ASSOCIATING") || !strcmp(v, "ASSOCIATED") || !strcmp(v, "4WAY_HANDSHAKE") || !strcmp(v, "GROUP_HANDSHAKE")) status->state = WKUI_STATE_CONNECTING;
            else status->state = WKUI_STATE_UNKNOWN;
        }
    }
    free(buf);
}
const char *WkUiSecurityName(int security)
{
    return words[security >= 0 && security <= WKUI_SEC_UNSUPPORTED ? security : WKUI_SEC_UNSUPPORTED];
}
void WkUiStateText(const WkUiStatus *status, char *out, unsigned long cap)
{
    char ssid[33], cipher[16], buf[256];
    WkUiSsidText(status->ssid, status->ssidLength > 32 ? 32 : status->ssidLength, ssid, sizeof(ssid));
    copy(cipher, sizeof(cipher), status->cipher);
    if (status->state == WKUI_STATE_CONNECTED) {
        if (cipher[0]) sprintf(buf, words[9], ssid, WkUiSecurityName(status->security), cipher);
        else sprintf(buf, words[10], ssid, WkUiSecurityName(status->security));
    } else if (status->state == WKUI_STATE_CONNECTING) sprintf(buf, words[8], ssid);
    else copy(buf, sizeof(buf), words[status->state == WKUI_STATE_SCANNING ? 7 : 6]);
    copy(out, cap, buf);
}
void WkUiInfoText(unsigned long info, int family, char *out, unsigned long cap)
{
    const char *s;
    s = "";
    if (info & WKWPA_INFO_NO_DOOR) s = words[family == WKUI_FAMILY_2000 || family == WKUI_FAMILY_98ME ? 12 : 11];
    else if (info & WKWPA_INFO_DENIED) s = words[13];
    else if (info & WKWPA_INFO_NO_ADAPTER) s = words[14];
    else if (info & WKWPA_INFO_NO_RANDOM) s = words[15];
    copy(out, cap, s);
}
static int event_is(const char *event, const char *name)
{
    unsigned long n;
    n = (unsigned long)strlen(name);
    return !strncmp(event, name, n) && (!event[n] || event[n] == ' ');
}
static int field_is(const char *event, const char *field)
{
    const char *p;
    unsigned long n;
    n = (unsigned long)strlen(field); p = event;
    while ((p = strstr(p, field)) != NULL) {
        if ((p == event || p[-1] == ' ') && (!p[n] || p[n] == ' ')) return 1;
        p++;
    }
    return 0;
}
int WkUiFailureText(const char *event, int family, char *out, unsigned long cap)
{
    const char *s;
    s = "";
    if (event) {
        if (event_is(event, "CTRL-EVENT-SSID-TEMP-DISABLED")) s = words[field_is(event, "reason=WRONG_KEY") ? 16 : 17];
        else if (event_is(event, "CTRL-EVENT-DISCONNECTED") && field_is(event, "reason=15")) s = words[16];
        else if (event_is(event, "CTRL-EVENT-ASSOC-REJECT") || event_is(event, "CTRL-EVENT-AUTH-REJECT")) s = words[17];
        else if (event_is(event, "CTRL-EVENT-NETWORK-NOT-FOUND")) s = words[18];
        else if (event_is(event, "WKWPA-RENEW-ADVISE")) s = words[family == WKUI_FAMILY_95 || family == WKUI_FAMILY_98ME ? 20 : 19];
    }
    copy(out, cap, s);
    return *s != 0;
}
void WkUiRingInit(WkUiRing *ring)
{
    memset(ring, 0, sizeof(*ring));
}
void WkUiRingPush(WkUiRing *ring, const char *text)
{
    copy(ring->line[ring->last % WKUI_RING_COUNT], WKUI_RING_LINE, text);
    ring->last++;
}
unsigned long WkUiRingReply(const WkUiRing *ring, unsigned long after, char *out, unsigned long cap)
{
    char buf[WKUI_RING_LINE+32];
    unsigned long first, seq, used, n;
    if (!cap) return 0;
    out[0] = 0;
    sprintf(buf, "SEQ %lu\n", ring->last);
    n = (unsigned long)strlen(buf);
    if (n >= cap) return 0;
    memcpy(out, buf, n+1); used = n;
    first = ring->last >= WKUI_RING_COUNT ? ring->last - WKUI_RING_COUNT + 1 : 1;
    if (after >= ring->last) return used;
    if (after >= first) first = after + 1;
    for (seq = first; seq <= ring->last; seq++) {
        sprintf(buf, "%lu %s\n", seq, ring->line[(seq-1) % WKUI_RING_COUNT]);
        n = (unsigned long)strlen(buf);
        if (n >= cap-used) break;
        memcpy(out+used, buf, n+1); used += n;
    }
    return used;
}
unsigned long WkUiEventsArg(const char *command, int *isEvents)
{
    unsigned long n;
    *isEvents = command && !strncmp(command, "EVENTS", 6) && (!command[6] || command[6] == ' ');
    if (!*isEvents || !command[6]) return 0;
    command += 7;
    while (*command == ' ') command++;
    return decimal(command, &n) ? n : 0;
}
