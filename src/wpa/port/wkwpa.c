/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include "crypto/sha1.h"
#include "wkwpajoin.h"

WKWPA_LINK WkWpaPortLink;
WKN_WPA_ADAPTER WkWpaPortAdapter;
int WkWpaPortChosen;
int WkWpaPortReopening;

struct command {
    struct command *next;
    char *text, *answer;
    size_t text_size, length;
    HANDLE done;
    unsigned owners;
    int taken, finished, result;
};
static CRITICAL_SECTION lifecycle, queue_lock, monitor_lock;
static volatile LONG locks_ready;
static LONG locks_spin, info_spin;
static volatile LONG info_bits;
static struct command *first, *last;
static HANDLE worker, initialized, commands;
static DWORD worker_id;
static int started, accepting, stopping, init_result;
static char *configuration, *log_path;
static struct wpa_global *global;
static struct wpa_supplicant *served;
static WkWpaMonitor monitor_callback;
static void *monitor_context;

static void ensure_locks(void)
{
    while (InterlockedExchange(&locks_spin, 1))
        Sleep(0);
    if (!locks_ready) {
        InitializeCriticalSection(&lifecycle);
        InitializeCriticalSection(&queue_lock);
        InitializeCriticalSection(&monitor_lock);
        InterlockedExchange(&locks_ready, 1);
    }
    InterlockedExchange(&locks_spin, 0);
}
void WkWpaPortInfo(unsigned long set, unsigned long clear)
{
    while (InterlockedExchange(&info_spin, 1))
        Sleep(0);
    InterlockedExchange(&info_bits, (LONG) (((unsigned long) info_bits & ~clear) | set));
    InterlockedExchange(&info_spin, 0);
}
unsigned long WKWPA_CALL WkWpaInfo(void) { return (unsigned long) info_bits; }
void WKWPA_CALL WkWpaSetMonitor(WkWpaMonitor callback, void *context)
{
    ensure_locks();
    EnterCriticalSection(&monitor_lock);
    monitor_callback = callback;
    monitor_context = context;
    LeaveCriticalSection(&monitor_lock);
}
void WkWpaPortMessage(void *ctx, int level, enum wpa_msg_type type,
                       const char *text, size_t length)
{
    char *copy;
    ensure_locks();
    EnterCriticalSection(&monitor_lock);
    if (monitor_callback) {
        copy = os_malloc(length + 1);
        if (copy) {
            os_memcpy(copy, text, length);
            copy[length] = 0;
            monitor_callback(monitor_context,
                !ctx || type == WPA_MSG_GLOBAL || type == WPA_MSG_ONLY_GLOBAL ?
                    NULL : WKWPA_IFNAME, level, copy);
            os_free(copy);
        }
    }
    LeaveCriticalSection(&monitor_lock);
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int parse_address(const char *text, unsigned char address[6])
{
    unsigned i;
    int a, b;
    if (os_strlen(text) != 12)
        return -1;
    for (i = 0; i < 6; ++i) {
        a = hex_digit(text[i * 2]);
        b = hex_digit(text[i * 2 + 1]);
        if (a < 0 || b < 0)
            return -1;
        address[i] = (unsigned char) (a * 16 + b);
    }
    return 0;
}
static void address_text(const unsigned char address[6], char text[13])
{
    static const char digits[] = "0123456789abcdef";
    unsigned i;
    for (i = 0; i < 6; ++i) {
        text[i * 2] = digits[address[i] >> 4];
        text[i * 2 + 1] = digits[address[i] & 15];
    }
    text[12] = 0;
}
static int saved_address(unsigned char address[6])
{
    HKEY key;
    DWORD type, size = 13;
    char text[13];
    LONG result;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, WKWPA_KEY_PREFIX, 0, KEY_QUERY_VALUE, &key))
        return -1;
    result = RegQueryValueExA(key, "adapter", NULL, &type, (BYTE *) text, &size);
    RegCloseKey(key);
    if (result || type != REG_SZ || size != 13 || text[12])
        return -1;
    return parse_address(text, address);
}
static int save_address(const char *text)
{
    unsigned char address[6];
    HKEY key;
    LONG result;
    if (parse_address(text, address) ||
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, WKWPA_KEY_PREFIX, 0, KEY_SET_VALUE, &key))
        return -1;
    result = RegSetValueExA(key, "adapter", 0, REG_SZ, (const BYTE *) text, 13);
    RegCloseKey(key);
    return result ? -1 : 0;
}
static int create_configuration(void)
{
    HKEY prefix, configs, config, networks;
    DWORD disposition, enabled = 1;
    LONG result;
    WkWpaTrace("RegCreateKeyExA begin", "prefix", 0, 0, 0);
    result = RegCreateKeyExA(HKEY_LOCAL_MACHINE, WKWPA_KEY_PREFIX, 0, NULL, 0,
                            KEY_READ | KEY_WRITE, NULL, &prefix, &disposition);
    WkWpaTrace("RegCreateKeyExA", "Supplicant result", result, 0, 0);
    if (result)
        return -1;
    WkWpaTrace("RegCreateKeyExA begin", "configs", 0, 0, 0);
    result = RegCreateKeyExA(prefix, "configs", 0, NULL, 0, KEY_READ | KEY_WRITE,
                            NULL, &configs, &disposition);
    WkWpaTrace("RegCreateKeyExA", "configs result", result, 0, 0);
    RegCloseKey(prefix);
    if (result)
        return -1;
    WkWpaTrace("RegCreateKeyExA begin", "config", 0, 0, 0);
    result = RegCreateKeyExA(configs, configuration, 0, NULL, 0, KEY_READ | KEY_WRITE,
                            NULL, &config, &disposition);
    WkWpaTrace("RegCreateKeyExA profile", configuration, result, 0, 0);
    RegCloseKey(configs);
    if (result)
        return -1;
    /* Existing profiles keep their own update_config setting. */
    if (disposition == REG_CREATED_NEW_KEY) {
        WkWpaTrace("RegSetValueExA begin", "update_config", 0, 0, 0);
        result = RegSetValueExA(config, "update_config", 0, REG_DWORD,
                                (const BYTE *) &enabled, sizeof(enabled));
        WkWpaTrace("RegSetValueExA", "update_config result", result, 0, 0);
    }
    if (!result) {
        WkWpaTrace("RegCreateKeyExA begin", "networks", 0, 0, 0);
        result = RegCreateKeyExA(config, "networks", 0, NULL, 0, KEY_READ | KEY_WRITE,
                                NULL, &networks, &disposition);
        WkWpaTrace("RegCreateKeyExA", "networks result", result, 0, 0);
        if (!result)
            RegCloseKey(networks);
    }
    RegCloseKey(config);
    return result ? -1 : 0;
}

static void release_served(void *eloop_data, void *user_data);
/* The session a queued release is for (wkwpawzc.h): each served session's
 * end moves the ticket on, so a release queued for an ended one does
 * nothing to its replacement. */
static WKWZC_TICKETS tickets;
static void end_session(void);

/* Queues the served session's release, fenced at once; for this session only. */
void WkWpaPortRelease(void)
{
    WkWpaLinkFence(&WkWpaPortLink);
    WkWpaPortInfo(WKWPA_INFO_WZC, 0);
    eloop_cancel_timeout(release_served, ELOOP_ALL_CTX, ELOOP_ALL_CTX);
    eloop_register_timeout(0, 0, release_served, NULL, (void *) (size_t) WkWzcTicket(&tickets));
}

/* The ownership gate of the served adapter's link (record 0036, section
 * 3.11): asked by the link immediately before it takes the door and before
 * every Set and Send. A verdict that is not FREE refuses the write (the link
 * fences itself) and has the interface removed at once, from the event loop,
 * behind the fence, so that its teardown reaches nothing of the radio. */
static int port_gate(void *ctx)
{
    const WKWZC_OPS *ops = WkWpaWzcOps();
    (void) ctx;
    if (!ops || WkWzcState(ops, NULL, &WkWpaPortAdapter) == WKWZC_FREE)
        return 1;
    WkWpaTrace("radio write refused", "Wireless Zero Configuration", 0, 0, 0);
    WkWpaPortRelease();
    return 0;
}

static void choose_adapter(void)
{
    WKN_WPA_ADAPTER adapters[WKN_WPA_MAX_ADAPTERS];
    unsigned count, i;
    int choice, saved, refused;
    unsigned char address[6];
    char mac[13];
    unsigned long result;
    struct wpa_interface iface;
    if (served)
        return;
    WkWpaPortChosen = 0;
    result = WkWpaLinkList(&WkWpaWin32Ops, NULL, adapters, WKN_WPA_MAX_ADAPTERS, &count);
    if (result != WKN_WPA_OK) {
        WkWpaTrace("no adapter: LIST failed", "Result", result, 0, 0);
        return;
    }
    for (i = 0; i < count; ++i) {
        address_text(adapters[i].Permanent, mac);
        WkWpaTrace("LIST adapter number wireless flags", mac, adapters[i].Number,
                   adapters[i].Wireless, adapters[i].Flags);
    }
    saved = !saved_address(address);
    if (saved) {
        address_text(address, mac);
        WkWpaTrace("saved adapter MAC", mac, 0, 0, 0);
    }
    /* On the XP family an adapter Wireless Zero Configuration manages, or
     * may manage, is not taken (record 0036, section 3.11). */
    choice = WkWzcChoose(adapters, count, saved ? address : NULL, WkWpaWzcOps(), NULL, &refused);
    if (choice < 0) {
        WkWpaTrace("no adapter", refused ? "refused: Wireless Zero Configuration" :
                   count ? "no eligible wireless adapter" : "LIST empty", count, 0, 0);
        WkWpaPortInfo(refused ? WKWPA_INFO_WZC : 0, refused ? 0 : WKWPA_INFO_WZC);
        goto absent;
    }
    WkWpaPortInfo(0, WKWPA_INFO_WZC);
    address_text(adapters[choice].Permanent, mac);
    WkWpaTrace("adapter chosen MAC", mac, adapters[choice].Number, 0, 0);
    WkWpaPortAdapter = adapters[choice];
    WkWpaPortAdapter.Description[WKN_WPA_DESCRIPTION - 1] = 0;
    WkWpaPortChosen = 1;
    /* The link asks the gate again as it opens the door and before every
     * radio write: the verdict above may be stale by then. */
    WkWpaPortLink.Gate = port_gate;
    WkWpaPortLink.GateCtx = NULL;
    os_memset(&iface, 0, sizeof(iface));
    iface.ifname = WKWPA_IFNAME;
    iface.driver = "ndis";
    iface.confname = configuration;
    WkWpaTrace("wpa_supplicant_add_iface begin", mac, 0, 0, 0);
    /* The driver enables bounded OIDs when it opens the session. */
    served = wpa_supplicant_add_iface(global, &iface, NULL);
    WkWpaPortLink.SetupOids = 0;
    WkWpaTrace("wpa_supplicant_add_iface end", mac, served != NULL, 0, 0);
    if (!served) {
        WkWpaTrace("no adapter: add_iface failed", mac, 0, 0, 0);
        WkWpaLinkClose(&WkWpaPortLink);
        end_session();
        WkWpaPortChosen = 0;
        goto absent;
    }
    WkWpaPortInfo(0, WKWPA_INFO_NO_ADAPTER | WKWPA_INFO_WZC);
    return;
absent:
    WkWpaPortInfo(WKWPA_INFO_NO_ADAPTER, 0);
}
/* The served adapter given up to Wireless Zero Configuration (record 0036,
 * section 3.11, question 853): the link is fenced first, so that the
 * interface's removal, which would leave the association and remove the
 * keys, reaches nothing of the radio Windows now configures; then the
 * interface goes and the session is closed. */
/* Ends the served session: no release queued for it outlives it. */
static void end_session(void)
{
    eloop_cancel_timeout(release_served, ELOOP_ALL_CTX, ELOOP_ALL_CTX);
    WkWzcSessionEnded(&tickets);
}
static void release_served(void *eloop_data, void *user_data)
{
    (void) eloop_data;
    /* queued for a session since replaced: nothing of the new one is touched */
    if (!WkWzcTicketDue(&tickets, (unsigned long) (size_t) user_data))
        return;
    WkWpaLinkFence(&WkWpaPortLink);
    if (!served) {
        end_session();
        return;
    }
    WkWpaTrace("served adapter released", "Wireless Zero Configuration", 0, 0, 0);
    wpa_supplicant_remove_iface(global, served, 0);
    served = NULL;
    WkWpaLinkClose(&WkWpaPortLink);
    end_session();
    WkWpaPortChosen = 0;
    WkWpaPortInfo(WKWPA_INFO_NO_ADAPTER | WKWPA_INFO_WZC, 0);
}
/* Every relist while one is served: kept while the verdict is FREE, or while
 * the door has told its withdrawal (its session dormant, nothing reaching
 * the radio); else released. A lookup that fails on a live binding is not
 * a withdrawal and releases it. */
static void release_if_managed(void)
{
    const WKWZC_OPS *ops = WkWpaWzcOps();
    if (!served || !ops)
        return;
    if (WkWzcKeep(WkWpaPortLink.Withdrawn ? WKWZC_UNKNOWN : WkWzcState(ops, NULL, &WkWpaPortAdapter),
                  WkWpaPortLink.Withdrawn))
        return;
    WkWpaLinkFence(&WkWpaPortLink);
    release_served(NULL, (void *) (size_t) WkWzcTicket(&tickets));
}
static void relist(void *eloop_data, void *user_data)
{
    (void) eloop_data;
    (void) user_data;
    if (served)
        release_if_managed();
    else
        choose_adapter();
    eloop_register_timeout(WKWPA_RELIST_MS / 1000, 0, relist, NULL, NULL);
}
static char *adapter_list(size_t *length)
{
    WKN_WPA_ADAPTER adapters[WKN_WPA_MAX_ADAPTERS];
    unsigned count, i;
    char *buf, address[13];
    size_t used = 0, capacity = WKN_WPA_MAX_ADAPTERS * (WKN_WPA_DESCRIPTION + 80);
    int n;
    if (WkWpaLinkList(&WkWpaWin32Ops, NULL, adapters, WKN_WPA_MAX_ADAPTERS, &count) != WKN_WPA_OK)
        return os_strdup("FAIL\n");
    if (!count)
        return os_strdup("NONE\n");
    buf = os_malloc(capacity);
    if (!buf)
        return NULL;
    for (i = 0; i < count; ++i) {
        adapters[i].Description[WKN_WPA_DESCRIPTION - 1] = 0;
        address_text(adapters[i].Permanent, address);
        n = os_snprintf(buf + used, capacity - used, "%lu %s %s %s %s\n",
            adapters[i].Number, address,
            adapters[i].Wireless == WKN_WPA_YES ? "yes" :
                adapters[i].Wireless == WKN_WPA_NO ? "no" : "unknown",
            served && !os_memcmp(adapters[i].Permanent, WkWpaPortAdapter.Permanent, 6) ? "served" : "-",
            adapters[i].Description);
        if (os_snprintf_error(capacity - used, n)) {
            os_free(buf);
            return NULL;
        }
        used += n;
    }
    *length = used;
    return buf;
}
static char *literal_reply(const char *text, size_t *length)
{
    *length = os_strlen(text);
    return os_strdup(text);
}
static char *process_command(char *text, size_t *length)
{
    char *answer;
    int status;
    if (!os_strncmp(text, "WKWPA_ADAPTERS", 14)) {
        if (text[14])
            return literal_reply("FAIL\n", length);
        answer = adapter_list(length);
        if (answer)
            *length = os_strlen(answer);
        return answer;
    }
    if (!os_strncmp(text, "WKWPA_SELECT", 12)) {
        if (text[12] != ' ' || save_address(text + 13))
            return literal_reply("FAIL\n", length);
        if (served) {
            wpa_supplicant_remove_iface(global, served, 0);
            served = NULL;
        }
        WkWpaLinkClose(&WkWpaPortLink);
        end_session();
        WkWpaPortChosen = 0;
        choose_adapter();
        return literal_reply("OK\n", length);
    }
    if (!served)
        return literal_reply("FAIL\n", length);
    status = !os_strcmp(text, "STATUS");
    answer = wpa_supplicant_ctrl_iface_process(served, text, length);
    /* NULL with length 1 is the processor's own allocation failing: no reply,
     * WKWPA_ERR_FAILED; with length 2 it means "OK" (ctrl_iface_named_pipe.c) */
    if (!answer && *length == 2)
        answer = literal_reply("OK\n", length);
    /* The window names the network being joined from STATUS alone. */
    if (status && answer && served->current_ssid)
        answer = WkWpaJoiningStatus(answer, length, served->wpa_state,
                                    served->current_ssid->ssid,
                                    served->current_ssid->ssid_len);
    return answer;
}
/* Both owners release under queue_lock. Nothing points into a caller's
 * buffer, including when the caller's wait expires during a command. */
static void release_request(struct command *p)
{
    if (--p->owners)
        return;
    CloseHandle(p->done);
    /* SET_NETWORK splits the text in place and may leave a key after a NUL. */
    forced_memzero(p->text, p->text_size);
    os_free(p->text);
    os_free(p->answer);
    os_free(p);
}
static void fail_waiters(void)
{
    struct command *p;
    while ((p = first) != NULL) {
        first = p->next;
        p->result = WKWPA_ERR_STATE;
        p->finished = 1;
        SetEvent(p->done);
        release_request(p);
    }
    last = NULL;
}
static void command_ready(void *eloop_data, void *user_data)
{
    struct command *p;
    char *answer;
    size_t length;
    (void) eloop_data;
    (void) user_data;
    for (;;) {
        EnterCriticalSection(&queue_lock);
        if (stopping) {
            fail_waiters();
            LeaveCriticalSection(&queue_lock);
            eloop_terminate();
            return;
        }
        p = first;
        if (!p) {
            LeaveCriticalSection(&queue_lock);
            return;
        }
        first = p->next;
        if (!first)
            last = NULL;
        p->taken = 1;
        LeaveCriticalSection(&queue_lock);
        length = 0;
        answer = process_command(p->text, &length);
        EnterCriticalSection(&queue_lock);
        p->answer = answer;
        /* Upstream replies are counted buffers, not necessarily NUL-ended. */
        p->length = answer ? length : 0;
        p->result = answer ? WKWPA_OK : WKWPA_ERR_FAILED;
        p->finished = 1;
        SetEvent(p->done);
        release_request(p);
        LeaveCriticalSection(&queue_lock);
    }
}
static DWORD WINAPI supplicant_thread(void *arg)
{
    struct wpa_params params;
    int program_ready = 0;
    BOOL signalled;
    (void) arg;
    WkWpaTrace("supplicant thread entry", "", GetCurrentThreadId(), 0, 0);
    init_result = WKWPA_ERR_INIT;
    WkWpaTrace("os_program_init begin", "", 0, 0, 0);
    if (os_program_init()) {
        WkWpaTrace("os_program_init failed", "", 0, 0, 0);
        goto failed;
    }
    WkWpaTrace("os_program_init end", "ok", 1, 0, 0);
    program_ready = 1;
    os_memset(&params, 0, sizeof(params));
    params.wpa_debug_level = log_path ? MSG_DEBUG : MSG_ERROR;
    params.wpa_debug_file_path = log_path;
    params.wpa_debug_show_keys = 0;
    wpa_debug_show_keys = 0;
    WkWpaTrace("wpa_supplicant_init begin", "", 0, 0, 0);
    global = wpa_supplicant_init(&params);
    WkWpaTrace("wpa_supplicant_init", "ok", global != NULL, 0, 0);
    if (!global)
        goto failed;
    if (eloop_register_event(commands, sizeof(HANDLE), command_ready, NULL, NULL))
        goto failed;
    WkWpaTrace("initial adapter discovery begin", "", 0, 0, 0);
    choose_adapter();
    WkWpaTrace("initial adapter discovery end", "", 0, 0, 0);
    if (eloop_register_timeout(WKWPA_RELIST_MS / 1000, 0, relist, NULL, NULL))
        goto failed;
    EnterCriticalSection(&queue_lock);
    accepting = 1;
    init_result = WKWPA_OK;
    WkWpaPortInfo(WKWPA_INFO_RUNNING, 0);
    LeaveCriticalSection(&queue_lock);
    signalled = SetEvent(initialized);
    WkWpaTrace("SetEvent initialized", "ok Win32 init_result", signalled,
               signalled ? 0 : GetLastError(), init_result);
    WkWpaTrace("supplicant event loop begin", "", 0, 0, 0);
    wpa_supplicant_run(global);
    WkWpaTrace("supplicant event loop end", "", 0, 0, 0);
failed:
    EnterCriticalSection(&queue_lock);
    accepting = 0;
    stopping = 1;
    fail_waiters();
    LeaveCriticalSection(&queue_lock);
    WkWpaPortInfo(0, WKWPA_INFO_RUNNING);
    if (global) {
        WkWpaTrace("wpa_supplicant_deinit begin", "", 0, 0, 0);
        wpa_supplicant_deinit(global);
        WkWpaTrace("wpa_supplicant_deinit end", "", 0, 0, 0);
        global = NULL;
        served = NULL;
    }
    WkWpaLinkClose(&WkWpaPortLink);
    WkWpaPortChosen = 0;
    if (program_ready)
        os_program_deinit();
    signalled = SetEvent(initialized);
    WkWpaTrace("SetEvent initialized", "ok Win32 init_result", signalled,
               signalled ? 0 : GetLastError(), init_result);
    return 0;
}
int WKWPA_CALL WkWpaStart(const char *name, const char *path)
{
    int result = WKWPA_ERR_INIT;
    DWORD waited;
    WkWpaTrace("start ensure locks begin", "", 0, 0, 0);
    ensure_locks();
    WkWpaTrace("start lifecycle lock begin", "", 0, 0, 0);
    EnterCriticalSection(&lifecycle);
    WkWpaTrace("start lifecycle lock acquired", "", 0, 0, 0);
    if (started) {
        LeaveCriticalSection(&lifecycle);
        return WKWPA_ERR_STATE;
    }
    started = 1;
    WkWpaTrace("start configuration allocation begin", "", 0, 0, 0);
    configuration = os_strdup(name ? name : WKWPA_CONFIG);
    log_path = path ? os_strdup(path) : NULL;
    WkWpaTrace("start configuration allocation end", "", 0, 0, 0);
    if (!configuration || (path && !log_path)) {
        result = WKWPA_ERR_RESOURCES;
        goto failed;
    }
    if (create_configuration()) {
        result = WKWPA_ERR_RESOURCES;
        goto failed;
    }
    WkWpaTrace("port CreateEventA begin", "initialized", 0, 0, 0);
    initialized = CreateEventA(NULL, TRUE, FALSE, NULL);
    WkWpaTrace("port CreateEventA", "initialized Win32", initialized ? 0 : GetLastError(), 0, 0);
    WkWpaTrace("port CreateEventA begin", "commands", 0, 0, 0);
    commands = CreateEventA(NULL, FALSE, FALSE, NULL);
    WkWpaTrace("port CreateEventA", "commands Win32", commands ? 0 : GetLastError(), 0, 0);
    if (!initialized || !commands) {
        result = WKWPA_ERR_RESOURCES;
        goto failed;
    }
    WkWpaTrace("port CreateThread begin", "worker", 0, 0, 0);
    worker = CreateThread(NULL, 0, supplicant_thread, NULL, 0, &worker_id);
    WkWpaTrace("port CreateThread", "worker Win32", worker ? 0 : GetLastError(), 0, 0);
    if (!worker)
        goto failed;
    WkWpaTrace("wait initialized begin", "", 0, 0, 0);
    waited = WaitForSingleObject(initialized, INFINITE);
    WkWpaTrace("wait initialized", "wait Win32", waited,
               waited == WAIT_FAILED ? GetLastError() : 0, 0);
    result = init_result;
    if (result == WKWPA_OK) {
        LeaveCriticalSection(&lifecycle);
        return result;
    }
    WkWpaTrace("wait failed startup worker begin", "", 0, 0, 0);
    waited = WaitForSingleObject(worker, INFINITE);
    WkWpaTrace("wait failed startup worker end", "wait", waited, 0, 0);
failed:
    if (worker) CloseHandle(worker);
    worker = NULL;
    if (commands) CloseHandle(commands);
    commands = NULL;
    if (initialized) CloseHandle(initialized);
    initialized = NULL;
    os_free(configuration);
    configuration = NULL;
    os_free(log_path);
    log_path = NULL;
    LeaveCriticalSection(&lifecycle);
    return result;
}
int WKWPA_CALL WkWpaCommand(const char *text, char *reply, unsigned long capacity, unsigned long *length)
{
    struct command *p, *prev, *cur;
    int result;
    size_t copied;
    DWORD waited;
    if (length)
        *length = 0;
    if (!text || !reply || !capacity)
        return WKWPA_ERR_RESOURCES;
    reply[0] = 0;
    ensure_locks();
    p = os_zalloc(sizeof(*p));
    if (!p)
        return WKWPA_ERR_RESOURCES;
    p->text_size = os_strlen(text) + 1;
    p->text = os_malloc(p->text_size);
    if (p->text) os_memcpy(p->text, text, p->text_size);
    p->done = CreateEventA(NULL, TRUE, FALSE, NULL);
    p->owners = 1;
    if (!p->text || !p->done) {
        if (p->done) CloseHandle(p->done);
        if (p->text) forced_memzero(p->text, p->text_size);
        os_free(p->text);
        os_free(p);
        return WKWPA_ERR_RESOURCES;
    }
    EnterCriticalSection(&queue_lock);
    if (!accepting || GetCurrentThreadId() == worker_id) {
        release_request(p);
        LeaveCriticalSection(&queue_lock);
        return WKWPA_ERR_STATE;
    }
    p->owners = 2;
    if (last)
        last->next = p;
    else
        first = p;
    last = p;
    SetEvent(commands);
    LeaveCriticalSection(&queue_lock);
    WkWpaTrace("wait supplicant command begin", "thread", GetCurrentThreadId(), 0, 0);
    waited = WaitForSingleObject(p->done, WKWPA_COMMAND_MS);
    WkWpaTrace("wait supplicant command end", "thread wait", GetCurrentThreadId(), waited, 0);
    EnterCriticalSection(&queue_lock);
    if (!p->finished) {
        if (!p->taken) {
            prev = NULL;
            for (cur = first; cur && cur != p; cur = cur->next)
                prev = cur;
            if (cur) {
                if (prev) prev->next = p->next;
                else first = p->next;
                if (last == p) last = prev;
                release_request(p);
            }
        }
        /* a command being run keeps the supplicant's owner and is freed
         * by it when it ends */
        result = WKWPA_ERR_BUSY;
    } else {
        result = p->result;
        if (result == WKWPA_OK) {
            if (length)
                *length = (unsigned long) p->length;
            copied = p->length;
            if (copied >= capacity) {
                copied = capacity - 1;
                result = WKWPA_ERR_SHORT;
            }
            os_memcpy(reply, p->answer, copied);
            reply[copied] = 0;
        }
    }
    release_request(p);
    LeaveCriticalSection(&queue_lock);
    return result;
}
void WKWPA_CALL WkWpaStop(void)
{
    DWORD waited;
    ensure_locks();
    EnterCriticalSection(&lifecycle);
    if (worker && GetCurrentThreadId() != worker_id) {
        EnterCriticalSection(&queue_lock);
        accepting = 0;
        stopping = 1;
        fail_waiters();
        SetEvent(commands);
        LeaveCriticalSection(&queue_lock);
        WkWpaTrace("wait supplicant worker stop begin", "", 0, 0, 0);
        waited = WaitForSingleObject(worker, INFINITE);
        WkWpaTrace("wait supplicant worker stop end", "wait", waited, 0, 0);
        CloseHandle(worker);
        worker = NULL;
        CloseHandle(commands);
        commands = NULL;
        CloseHandle(initialized);
        initialized = NULL;
        os_free(configuration);
        configuration = NULL;
        os_free(log_path);
        log_path = NULL;
    }
    LeaveCriticalSection(&lifecycle);
}
int WKWPA_CALL WkWpaPmk(const char *passphrase, const unsigned char *ssid, unsigned long ssidLength,
              unsigned char pmk[32])
{
    size_t i, n;
    if (!passphrase || !pmk || (!ssid && ssidLength) || ssidLength > 32)
        return WKWPA_ERR_BAD_KEY;
    n = os_strlen(passphrase);
    if (n < 8 || n > 63)
        return WKWPA_ERR_BAD_KEY;
    for (i = 0; i < n; ++i)
        if ((unsigned char) passphrase[i] < 0x20 || (unsigned char) passphrase[i] > 0x7e)
            return WKWPA_ERR_BAD_KEY;
    return pbkdf2_sha1(passphrase, ssid, ssidLength, 4096, pmk, 32) ?
        WKWPA_ERR_FAILED : WKWPA_OK;
}
