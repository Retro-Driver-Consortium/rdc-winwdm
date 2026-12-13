/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 * WKWLTEST's host radio. Links hostapd 2.11's authenticator unchanged from
 * the release archive. API: src/ap/wpa_auth.h; wire: ../wkwlwire.h.
 */
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#define close_socket closesocket
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#define close_socket close
#endif
#include "utils/includes.h"
#include "utils/common.h"
#include "utils/eloop.h"
#include "crypto/sha1.h"
#include "ap/wpa_auth.h"
#include "../wkwlwire.h"

#ifdef _WIN32
typedef SOCKET sock_t;
#define BAD_SOCKET INVALID_SOCKET
#else
typedef int sock_t;
#define BAD_SOCKET (-1)
#endif
#define STA_MAX 32
#define FRAME_MAX 65536
struct key { u8 bytes[64]; size_t len; int tkip; };
struct bss {
    const char *ssid;
    u8 addr[6], pmk[32];
    const char *pass;
    struct wpa_authenticator *auth;
    struct key gtk[8];
    long long mic_last, blocked_until;
    int mic_count;
};
struct station {
    struct bss *b;
    u8 addr[6];
    struct wpa_state_machine *sm;
    struct key ptk, driver_ptk, driver_gtk[4];
    long long installed;
    int dead, rekey, mic_sent, rekey_match;
};
static struct bss bsses[6];
static struct station stations[STA_MAX];

static const char *events[] = { "ptk", "gtk", "rekey", "deauth", "countermeasures", "refused", "open", "hello" };
static unsigned seen, expect;
static int show_keys, failed, seconds = 60, rekey_after, mic_after;
static FILE *logfile;
static sock_t peer = BAD_SOCKET;
static long long started;
static long long now_ms(void)
{
    struct os_reltime t;
    os_get_reltime(&t);
    return (long long)t.sec * 1000 + t.usec / 1000;
}
static void log_event(const char *fmt, ...)
{
    char buf[2048]; va_list ap;
    va_start(ap, fmt); vsnprintf(buf, sizeof(buf), fmt, ap); va_end(ap);
    printf("%lld %s\n", now_ms() - started, buf); fflush(stdout);
    if (logfile) { fprintf(logfile, "%lld %s\n", now_ms() - started, buf); fflush(logfile); }
}
static void mark(const char *word)
{
    unsigned i; for (i = 0; i < ARRAY_SIZE(events); ++i)
        if (!strcmp(events[i], word)) seen |= 1u << i;
}
/* Only the timeout side of eloop is needed. Callbacks run in the socket
 * loop's thread; removing a station cancels its hostapd timeouts. */
struct timer { struct timer *next; long long due; eloop_timeout_handler fn; void *a, *b; };
static struct timer *timers;
int eloop_register_timeout(unsigned int sec, unsigned int us,
                           eloop_timeout_handler fn, void *a, void *b)
{
    struct timer *t = malloc(sizeof(*t)), **p = &timers;
    if (!t) { failed = 1; return -1; }
    t->due = now_ms() + (long long)sec * 1000 + (us + 999) / 1000;
    t->fn = fn; t->a = a; t->b = b;
    while (*p && (*p)->due <= t->due) p = &(*p)->next;
    t->next = *p; *p = t; return 0;
}
int eloop_cancel_timeout(eloop_timeout_handler fn, void *a, void *b)
{
    struct timer **p = &timers; int n = 0;
    while (*p) {
        struct timer *t = *p;
        if (t->fn == fn && (a == ELOOP_ALL_CTX || a == t->a) &&
            (b == ELOOP_ALL_CTX || b == t->b)) { *p = t->next; free(t); ++n; }
        else p = &t->next;
    }
    return n;
}
int eloop_deplete_timeout(unsigned int sec, unsigned int us,
                          eloop_timeout_handler fn, void *a, void *b)
{
    struct timer *t;
    for (t = timers; t; t = t->next) if (t->fn == fn && t->a == a && t->b == b) {
        if (t->due > now_ms() + (long long)sec * 1000 + us / 1000) {
            eloop_cancel_timeout(fn, a, b); eloop_register_timeout(sec, us, fn, a, b); return 1;
        }
        return 0;
    }
    return -1;
}
static int send_all(const u8 *p, size_t n)
{
    while (n) { int k = send(peer, (const char *)p, (int)n, 0);
        if (k <= 0) { failed = 1; return -1; } p += k; n -= k; }
    return 0;
}
/* QEMU, switched off with the guest, may end the connection with a reset
 * rather than a close; either is the end of the reading, not a failure. */
static int peer_reset(void)
{
#ifdef _WIN32
    return WSAGetLastError() == WSAECONNRESET;
#else
    return errno == ECONNRESET;
#endif
}
static int ethernet(struct bss *b, const u8 *dst, unsigned type, const u8 *p, size_t n)
{
    u8 buf[FRAME_MAX + 4]; size_t len = n + 14;
    if (peer == BAD_SOCKET || len > FRAME_MAX) return -1;
    WPA_PUT_BE32(buf, len); memcpy(buf + 4, dst, 6); memcpy(buf + 10, b->addr, 6);
    WPA_PUT_BE16(buf + 16, type); memcpy(buf + 18, p, n);
    return send_all(buf, len + 4);
}
static void control(struct station *s, int kind, const u8 *body, size_t n)
{
    u8 buf[64]; memset(buf, 0, sizeof(buf)); memcpy(buf, "WKWL", 4);
    buf[4] = 1; buf[5] = kind; WPA_PUT_BE16(buf + 6, n); memcpy(buf + 8, body, n);
    ethernet(s->b, s->addr, WKWL_ETHERTYPE, buf, 46);
}
static struct station *find_sta(struct bss *b, const u8 *addr)
{
    int i; for (i = 0; i < STA_MAX; ++i)
        if (stations[i].b == b && !memcmp(stations[i].addr, addr, 6)) return &stations[i];
    return NULL;
}
static void end_sta(struct station *s)
{
    if (s->sm) { wpa_auth_sm_event(s->sm, WPA_DISASSOC); wpa_auth_sta_deinit(s->sm); }
    memset(s, 0, sizeof(*s));
}
static void disconnect_cb(void *ctx, const u8 *addr, u16 reason)
{
    struct station *s = find_sta(ctx, addr); u8 r = (u8)reason;
    if (!s || s->dead) return;
    control(s, WKWL_W_DEAUTH, &r, 1); log_event("DEAUTH sent " MACSTR " reason %u", MAC2STR(addr), reason);
    mark("deauth"); s->dead = 1;
    /* Defer destruction until hostapd returns from its state-machine step. */
}
static int mic_cb(void *ctx, const u8 *addr)
{
    struct bss *b = ctx; long long now = now_ms();
    log_event("MIC-REPORT " MACSTR, MAC2STR(addr));
    b->mic_count = b->mic_count && now - b->mic_last <= 60000 ? b->mic_count + 1 : 1;
    b->mic_last = now;
    if (b->mic_count >= 2) {
        int i; log_event("COUNTERMEASURES %s", b->ssid); mark("countermeasures");
        b->blocked_until = now + 60000;
        wpa_auth_countermeasures_start(b->auth);
        for (i = 0; i < STA_MAX; ++i) if (stations[i].b == b) disconnect_cb(b, stations[i].addr, 14);
    }
    return 0;
}
static const u8 *psk_cb(void *ctx, const u8 *addr, const u8 *p2p,
                      const u8 *prev, size_t *len, int *vlan)
{
    struct bss *b = ctx; (void)addr; (void)p2p;
    if (len) *len = 32;
    if (vlan) *vlan = 0;
    return prev ? NULL : b->pmk;
}
static void compare_key(struct station *s, int idx, int pair)
{
    struct key *a = pair ? &s->ptk : &s->b->gtk[idx];
    struct key *d = pair ? &s->driver_ptk : &s->driver_gtk[idx];
    u8 expected[64]; int match;
    if (!a->len || !d->len) return;
    /* The station's key is the authenticator's as it is: for TKIP the
     * supplicant swaps the two MIC keys (rsn_supp/wpa.c,
     * wpas_swap_tkip_mic_keys and wpa_supplicant_install_gtk) and
     * driver_ndis.c swaps them back into NDIS_802_11_KEY. */
    memcpy(expected, a->bytes, a->len);
    match = a->len == d->len && !memcmp(expected, d->bytes, a->len);
    if (pair) log_event("KEYCHECK PTK %s", match ? "match" : "MISMATCH");
    else log_event("KEYCHECK GTK %d %s", idx, match ? "match" : "MISMATCH");
    if (!match) failed = 1;
    else { mark(pair ? "ptk" : "gtk"); if (!pair && s->rekey) { mark("rekey"); s->rekey_match = 1; } }
}
static void key_dump(const char *label, const struct key *k)
{
    char hex[129]; size_t i;
    if (!show_keys) return;
    for (i = 0; i < k->len; ++i) sprintf(hex + 2*i, "%02x", k->bytes[i]);
    hex[2*k->len] = 0; log_event("%s %s", label, hex);
}
static int key_cb(void *ctx, int vlan, enum wpa_alg alg, const u8 *addr,
                  int idx, u8 *key, size_t len, enum key_flag flags)
{
    struct bss *b = ctx; struct key *k; struct station *s = NULL; int i, pair;
    (void)vlan; (void)flags;
    if (!len || alg == WPA_ALG_NONE) return 0;
    if (len > 64 || idx < 0 || idx >= 8) return -1;
    pair = addr && !(addr[0] & 1);
    if (pair) { s = find_sta(b, addr); if (!s) return -1; k = &s->ptk; }
    else k = &b->gtk[idx];
    memcpy(k->bytes, key, len); k->len = len; k->tkip = alg == WPA_ALG_TKIP;
    if (pair) {
        log_event("PTK installed " MACSTR, MAC2STR(addr));
        if (!s->installed) s->installed = now_ms();
        compare_key(s, idx, 1);
    } else {
        log_event("%s installed %s idx %d", idx < 4 ? "GTK" : "IGTK", b->ssid, idx);
        if (idx < 4)
            for (i = 0; i < STA_MAX; ++i) if (stations[i].b == b) compare_key(&stations[i], idx, 0);
    }
    key_dump(pair ? "AUTH PTK" : "AUTH GTK", k); return 0;
}
static int seq_cb(void *ctx, const u8 *addr, int idx, u8 *seq)
{ (void)ctx; (void)addr; (void)idx; memset(seq, 0, 8); return 0; }
static int tx_cb(void *ctx, const u8 *addr, const u8 *data, size_t len, int enc)
{
    (void)enc; log_event("EAPOL-TX " MACSTR " %zu", MAC2STR(addr), len);
    return ethernet(ctx, addr, WKWL_EAPOL_TYPE, data, len);
}
static int each_sta(void *ctx, int (*cb)(struct wpa_state_machine *, void *), void *arg)
{
    int i, r; for (i = 0; i < STA_MAX; ++i)
        if (stations[i].b == ctx && stations[i].sm && !stations[i].dead) {
            r = cb(stations[i].sm, arg); if (r) return r;
        }
    return 0;
}
static int each_auth(void *ctx, int (*cb)(struct wpa_authenticator *, void *), void *arg)
{ return cb(((struct bss *)ctx)->auth, arg); }
static void logger_cb(void *ctx, const u8 *addr, logger_level level, const char *txt)
{ (void)ctx; (void)addr; if (level != LOGGER_DEBUG) log_event("AUTH %s", txt); }
static const struct wpa_auth_callbacks callbacks = {
    .logger = logger_cb, .disconnect = disconnect_cb, .mic_failure_report = mic_cb,
    .get_psk = psk_cb, .set_key = key_cb, .get_seqnum = seq_cb,
    .send_eapol = tx_cb, .for_each_sta = each_sta, .for_each_auth = each_auth
};
static void receive_frame(u8 *f, size_t n)
{
    struct bss *b = NULL; struct station *s; u8 *p; size_t len; unsigned type; int i, kind;
    if (n < 14) return;
    type = WPA_GET_BE16(f + 12);
    if (type != WKWL_ETHERTYPE && type != WKWL_EAPOL_TYPE) return;
    for (i = 0; i < 6; ++i) if (!memcmp(f, bsses[i].addr, 6)) b = &bsses[i];
    if (type == WKWL_EAPOL_TYPE) {
        if (b && (s = find_sta(b, f + 6)) != NULL && s->sm && !s->dead) {
            log_event("EAPOL-RX " MACSTR " %zu", MAC2STR(f + 6), n - 14);
            wpa_receive(b->auth, s->sm, f + 14, n - 14);
        }
        return;
    }
    if (n < 22 || memcmp(f + 14, "WKWL", 4) || f[18] != 1) return;
    len = WPA_GET_BE16(f + 20); p = f + 22; kind = f[19];
    if (len > WKWL_WIRE_BODY_MAX || len > n - 22) return;
    if (kind == WKWL_W_HELLO && len == 10 && !memcmp(p, f + 6, 6)) {
        log_event("HELLO " MACSTR, MAC2STR(f + 6)); mark("hello"); return;
    }
    if (!b || len < 6 || memcmp(p, b->addr, 6)) return;
    s = find_sta(b, f + 6);
    if (kind == WKWL_W_REFUSED && len >= 9 && len == (size_t)9 + p[8] &&
        strlen(b->ssid) == p[8] && !memcmp(p + 9, b->ssid, p[8])) {
        log_event("REFUSED %s", b->ssid); mark("refused");
    } else if (kind == WKWL_W_ASSOC) {
        size_t ss, ie;
        if (len < 10) return;
        ss = p[8];
        if (ss > 32 || len < 10 + ss) return;
        ie = p[9 + ss];
        if (len != 10 + ss + ie || strlen(b->ssid) != ss || memcmp(p + 9, b->ssid, ss)) return;
        log_event("ASSOC " MACSTR " %s auth %u encr %u", MAC2STR(f + 6), b->ssid, p[6], p[7]);
        if (b == &bsses[3] || now_ms() < b->blocked_until) { log_event("REFUSED %s", b->ssid); mark("refused"); return; }
        if (s) end_sta(s);
        for (i = 0; i < STA_MAX; ++i) if (!stations[i].b) break;
        if (i == STA_MAX) { failed = 1; return; }
        s = &stations[i]; s->b = b; memcpy(s->addr, f + 6, 6);
        if (!b->auth) { log_event("OPEN %s", b->ssid); mark("open"); return; }
        s->sm = wpa_auth_sta_init(b->auth, s->addr, NULL);
        if (!s->sm || wpa_validate_wpa_ie(b->auth, s->sm, 2437, p + 10 + ss, ie,
                NULL, 0, NULL, 0, NULL, 0, NULL) != WPA_IE_OK) {
            log_event("REFUSED %s", b->ssid); mark("refused"); end_sta(s); return;
        }
        wpa_auth_sm_event(s->sm, WPA_ASSOC); wpa_auth_sta_associated(b->auth, s->sm);
    } else if (kind == WKWL_W_DISASSOC && len == 7) {
        log_event("DISASSOC reason %u", p[6]); if (s) end_sta(s);
    } else if (kind == WKWL_W_KEY && s && len >= 20 && len == (size_t)20 + p[19]) {
        u32 raw = WPA_GET_BE32(p + 6); int pair = !!(raw & 0x40000000u); unsigned idx = raw & 0xffu;
        struct key *k;
        if (idx >= 4 || p[19] > 64 || p[10] > WKWL_KEY_WEP) return;
        k = pair ? &s->driver_ptk : &s->driver_gtk[idx];
        k->len = p[19]; memcpy(k->bytes, p + 20, k->len);
        log_event("STA-KEY " MACSTR " %s idx %u len %zu", MAC2STR(s->addr), pair ? "PTK" : "GTK", idx, k->len);
        key_dump("STA KEY", k); compare_key(s, idx, pair);
    } else if (kind == WKWL_W_KEYDEL && s && len == 11) {
        u32 raw = WPA_GET_BE32(p + 6); unsigned idx = raw & 0xffu;
        log_event("STA-KEYDEL " MACSTR " idx %u", MAC2STR(s->addr), idx);
        if (idx < 4) memset(raw & 0x40000000u ? &s->driver_ptk : &s->driver_gtk[idx], 0, sizeof(struct key));
    }
}
static void tick(void)
{
    int i; long long now = now_ms();
    while (timers && timers->due <= now) {
        struct timer *t = timers; eloop_timeout_handler fn = t->fn; void *a = t->a, *b = t->b;
        timers = t->next; free(t); fn(a, b);
        now = now_ms();
    }
    for (i = 0; i < STA_MAX; ++i) {
        struct station *s = &stations[i];
        if (!s->b) continue;
        if (s->dead) { end_sta(s); continue; }
        if (!s->installed) continue;
        if (rekey_after && !s->rekey && now - s->installed >= (long long)rekey_after * 1000) {
            s->rekey = 1; memset(s->driver_gtk, 0, sizeof(s->driver_gtk));
            /* In 2.11 wpa_gtk_rekey() only replaces local keys; the
             * control-interface API below runs the group handshake. */
            log_event("REKEY %s", s->b->ssid);
            if (wpa_auth_rekey_gtk(s->b->auth)) failed = 1;
        }
        if (mic_after && s->mic_sent < 2 && now - s->installed >= (long long)(mic_after + 5*s->mic_sent) * 1000) {
            u8 flags[4] = {0, 0, 0, 6}; control(s, WKWL_W_MICFAIL, flags, 4);
            ++s->mic_sent; log_event("MICFAIL sent " MACSTR, MAC2STR(s->addr));
        }
    }
}
static int number(const char *s, int min, int max)
{
    char *end; long v = strtol(s, &end, 10);
    return !*s || *end || v < min || v > max ? -1 : (int)v;
}
int main(int argc, char **argv)
{
    int i, j, port = 18120, rc = 2, connected = 0;
    sock_t listener = BAD_SOCKET; struct sockaddr_in address;
    u8 input[FRAME_MAX + 4]; size_t used = 0;
#ifdef _WIN32
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd)) return 2;
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    started = now_ms(); wpa_debug_level = MSG_ERROR; wpa_debug_show_keys = 0;
    for (i = 0; i < 6; ++i) {
        char ssid_env[] = "WKWL_SSID_0";
        char psk_env[] = "WKWL_PSK_0";
        ssid_env[sizeof(ssid_env) - 2] += i;
        psk_env[sizeof(psk_env) - 2] += i;
        bsses[i].ssid = getenv(ssid_env);
        bsses[i].pass = i < 3 ? getenv(psk_env) : NULL;
        if (!bsses[i].ssid || !*bsses[i].ssid || strlen(bsses[i].ssid) > 32 ||
            bsses[i].ssid[strspn(bsses[i].ssid, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")])
            goto usage;
        for (j = 0; j < i; ++j)
            if (!strcmp(bsses[i].ssid, bsses[j].ssid)) goto usage;
        memcpy(bsses[i].addr, "\x02\x57\x4b\x57\x4c", 5); bsses[i].addr[5] = i + 1;
    }
    for (i = 1; i < argc; ++i) {
        const char *v;
        if (!strcmp(argv[i], "--show-keys")) { show_keys = 1; continue; }
        if (i + 1 == argc) goto usage;
        v = argv[++i];
        if (!strcmp(argv[i-1], "--port")) { port = number(v, 1, 65535); if (port < 0) goto usage; }
        else if (!strcmp(argv[i-1], "--seconds")) { seconds = number(v, 1, 86400); if (seconds < 0) goto usage; }
        else if (!strcmp(argv[i-1], "--rekey-after")) { rekey_after = number(v, 1, 86400); if (rekey_after < 0) goto usage; }
        else if (!strcmp(argv[i-1], "--micfail-after")) { mic_after = number(v, 1, 86400); if (mic_after < 0) goto usage; }
        else if (!strcmp(argv[i-1], "--log")) { if (logfile) fclose(logfile); logfile = fopen(v, "w"); if (!logfile) goto cleanup; }
        else if (!strcmp(argv[i-1], "--expect")) {
            for (j = 0; j < (int)ARRAY_SIZE(events); ++j) if (!strcmp(v, events[j])) break;
            if (j == (int)ARRAY_SIZE(events)) goto usage;
            expect |= 1u << j;
        } else if (!strcmp(argv[i-1], "--psk")) {
            const char *eq = strchr(v, '='); if (!eq || strlen(eq+1) < 8 || strlen(eq+1) > 63) goto usage;
            for (j = 0; j < 6; ++j) if (strlen(bsses[j].ssid) == (size_t)(eq-v) && !memcmp(v, bsses[j].ssid, eq-v)) break;
            if (j == 6) goto usage;
            bsses[j].pass = eq+1;
        } else goto usage;
    }
    for (i = 0; i < 3; ++i) {
        struct bss *b = &bsses[i]; struct wpa_auth_config c; memset(&c, 0, sizeof(c));
        if (!b->pass || strlen(b->pass) < 8 || strlen(b->pass) > 63) goto usage;
        c.wpa = i == 1 ? WPA_PROTO_WPA : WPA_PROTO_RSN;
        c.wpa_key_mgmt = WPA_KEY_MGMT_PSK;
        if (i == 2) c.wpa_key_mgmt |= WPA_KEY_MGMT_SAE;
        c.wpa_pairwise = c.rsn_pairwise = c.wpa_group = i == 1 ? WPA_CIPHER_TKIP : WPA_CIPHER_CCMP;
        c.ieee80211w = i == 2 ? MGMT_FRAME_PROTECTION_OPTIONAL : NO_MGMT_FRAME_PROTECTION;
        c.group_mgmt_cipher = WPA_CIPHER_AES_128_CMAC;
        c.eapol_version = 2; c.wpa_pairwise_update_count = c.wpa_group_update_count = 4;
        c.disable_pmksa_caching = 1; c.ssid_len = strlen(b->ssid); memcpy(c.ssid, b->ssid, c.ssid_len);
        if (pbkdf2_sha1(b->pass, (const u8 *)b->ssid, c.ssid_len, 4096, b->pmk, 32)) goto cleanup;
        b->auth = wpa_init(b->addr, &c, &callbacks, b);
        if (!b->auth || wpa_init_keys(b->auth)) goto cleanup;
    }
    listener = socket(AF_INET, SOCK_STREAM, 0); if (listener == BAD_SOCKET) goto cleanup;
    memset(&address, 0, sizeof(address)); address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); address.sin_port = htons((unsigned short)port);
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) || listen(listener, 1)) goto cleanup;
    log_event("LISTEN 127.0.0.1:%d", port);
    rc = 0;
    while (!failed && now_ms() - started < (long long)seconds * 1000) {
        fd_set reads; struct timeval wait = {0, 10000}; sock_t fd = connected ? peer : listener; int r;
        tick(); FD_ZERO(&reads); FD_SET(fd, &reads);
        r = select((int)fd + 1, &reads, NULL, NULL, &wait);
        if (r < 0) { failed = 1; break; }
        if (!r) continue;
        if (!connected) { peer = accept(listener, NULL, NULL); if (peer == BAD_SOCKET) { failed = 1; break; } connected = 1; continue; }
        r = recv(peer, (char *)input + used, (int)(sizeof(input) - used), 0);
        if (!r) { log_event("END closed"); break; }
        if (r < 0) { if (peer_reset()) { log_event("END reset"); break; } failed = 1; break; }
        used += r;
        while (used >= 4) {
            size_t n = WPA_GET_BE32(input);
            if (n < 14 || n > FRAME_MAX) { failed = 1; break; }
            if (used < n + 4) break;
            receive_frame(input + 4, n); tick(); used -= n + 4;
            memmove(input, input + n + 4, used);
        }
    }
    if (used) failed = 1;
    rc = failed || (seen & expect) != expect ? 1 : 0;
    log_event("SUMMARY seen=0x%x expected=0x%x result=%s", seen, expect, rc ? "FAIL" : "PASS");
    goto cleanup;
usage:
    fprintf(stderr, "Set WKWL_SSID_0 through WKWL_SSID_5 and WKWL_PSK_0 through WKWL_PSK_2.\n");
    fprintf(stderr, "usage: wkwlauth [--port N] [--seconds N] [--psk SSID=passphrase] [--expect WORD] [--rekey-after N] [--micfail-after N] [--log FILE] [--show-keys]\n");
cleanup:
    for (i = 0; i < STA_MAX; ++i) if (stations[i].b) end_sta(&stations[i]);
    for (i = 0; i < 4; ++i) if (bsses[i].auth) wpa_deinit(bsses[i].auth);
    while (timers) { struct timer *t = timers; timers = t->next; free(t); }
    if (peer != BAD_SOCKET) close_socket(peer);
    if (listener != BAD_SOCKET) close_socket(listener);
    if (logfile) fclose(logfile);
#ifdef _WIN32
    WSACleanup();
#endif
    if (rc == 2) fprintf(stderr, "wkwlauth: setup failed\n");
    return rc;
}
