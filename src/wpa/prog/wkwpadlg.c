/* wkwpadlg.c - what the two Wi-Fi client windows below XP share (design
 * record 0126, sections 3 to 5): the main window's list and commands, the
 * key prompt, the hidden-network dialog, the preferred networks and
 * Properties, and the owner-drawn list. No key is logged, shown or kept
 * here: the PMK goes to the supplicant, and every buffer that held a key or
 * a command carrying one is wiped. The wording is a draft for the maintainers (roadmap question 566).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkwpa.h"
#include "wkwpadlg.h"
#include "wkwpadraw.h"

/* User-visible literals of the shared code; today's window's wording where
 * the meaning is the same (wkwpa.c). */
enum { D_SAVE_FAILED, D_NAME_BAD, D_NO_WPA, D_OPEN_SEC, D_WEP_SEC, D_PSK_SEC, D_EMPTY };
static const char *const Words[] = {
    "The network could not be saved.",
    "The network name must contain 1 to 32 bytes.",
    "WPA and WPA2 networks cannot be joined with this adapter.",
    "Open", "WEP", "WPA-Personal or WPA2-Personal", ""
};

/* Room for the commands of one Advanced OK: a remove, a priority and an
 * automatic change for each saved network, two key lines each, SAVE_CONFIG. */
#define CMDS_MAX (WKUI_SAVED_MAX * 5 + 1)
static char Cmds[CMDS_MAX][WKUI_CMD_MAX];
static WkNetPreferred List[WKUI_SAVED_MAX];

/* text into out, cut at cap - 1 bytes (src/rt has no strncpy). */
static void copyOut(char *out, const char *text, unsigned cap)
{
    unsigned n;
    for (n = 0; text[n] && n + 1 < cap; n++) out[n] = text[n];
    out[n] = 0;
}

static void failure(WkMain *m, const char *text)
{
    if (m->io->failure) m->io->failure(text);
    else SetDlgItemTextA(m->window, WKID_FAILURE, text);
}

static int drainEvents(WkMain *m)
{
    return !m->io->drainEvents || WkUiDrainAllowsCommand(m->io->drainEvents());
}

static int selectedRow(WkMain *m)
{
    int i;
    if (m->selected) i = m->selected(m);
    else {
        i = (int)SendMessageA(m->list, LB_GETCURSEL, 0, 0);
        if (i != LB_ERR) i = (int)SendMessageA(m->list, LB_GETITEMDATA, i, 0);
    }
    return i >= 0 && i < m->rowCount ? i : -1;
}

/* ---- the owner-drawn list ---------------------------------------------------- */

static void ownerFill(WkMain *m, int keep)
{
    int i;
    SendMessageA(m->list, WM_SETREDRAW, FALSE, 0);
    SendMessageA(m->list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < m->rowCount; i++) SendMessageA(m->list, LB_ADDSTRING, 0, (LPARAM)i);
    if (keep >= 0) SendMessageA(m->list, LB_SETCURSEL, keep, 0);
    SendMessageA(m->list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(m->list, NULL, TRUE);
}

static int dialogX(HWND dialog, int units)
{
    RECT r;
    r.left = units; r.right = units; r.top = 0; r.bottom = 0;
    MapDialogRect(dialog, &r);
    return r.left;
}

int WkMainOwnerList(WkMain *m)
{
    static const int at[4] = { 0, 112, 182, 222 };   /* dialog units */
    RECT place, place2;
    HWND placeholder, head;
    HFONT font;
    POINT corner;
    int i, headHeight;
    placeholder = GetDlgItem(m->window, WKID_PLACE);
    if (!placeholder) return 0;
    GetWindowRect(placeholder, &place);
    corner.x = place.left; corner.y = place.top;
    ScreenToClient(m->window, &corner);
    place.right += corner.x - place.left; place.bottom += corner.y - place.top;
    place.left = corner.x; place.top = corner.y;
    font = (HFONT)SendMessageA(m->window, WM_GETFONT, 0, 0);
    /* the column names' line: 10 dialog units high */
    place2.left = 0; place2.right = 0; place2.top = 10; place2.bottom = 10;
    MapDialogRect(m->window, &place2);
    headHeight = place2.top;
    for (i = 0; i < 4; i++) {
        /* the picture's cell comes before the name */
        m->column[i] = dialogX(m->window, at[i]) + (i ? 0 : WKDRAW_CELL + 6);
        head = CreateWindowA("STATIC", WkNetText(WKNET_W_COL_NAME + i), WS_CHILD | WS_VISIBLE | SS_LEFT,
                             place.left + m->column[i] + 2, place.top,
                             (i < 3 ? dialogX(m->window, at[i+1]) : place.right - place.left) - m->column[i] - 2,
                             headHeight, m->window, (HMENU)(WKID_HEAD + i), m->instance, NULL);
        if (head && font) SendMessageA(head, WM_SETFONT, (WPARAM)font, FALSE);
    }
    m->list = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_TABSTOP |
                            LBS_OWNERDRAWFIXED | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                            place.left, place.top + headHeight, place.right - place.left,
                            place.bottom - place.top - headHeight, m->window, (HMENU)WKID_LIST,
                            m->instance, NULL);
    if (!m->list) return 0;
    if (font) SendMessageA(m->list, WM_SETFONT, (WPARAM)font, FALSE);
    /* in the placeholder's place in the tab order */
    SetWindowPos(m->list, placeholder, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(placeholder, SW_HIDE);
    return 1;
}

void WkMainMeasure(WkMain *m, MEASUREITEMSTRUCT *item)
{
    TEXTMETRICA tm;
    HDC dc;
    HFONT font, old;
    int height = WKDRAW_CELL + 2;
    dc = GetDC(m->window);
    if (dc) {
        font = (HFONT)SendMessageA(m->window, WM_GETFONT, 0, 0);
        old = font ? (HFONT)SelectObject(dc, font) : NULL;
        if (GetTextMetricsA(dc, &tm) && tm.tmHeight + 2 > height) height = tm.tmHeight + 2;
        if (old) SelectObject(dc, old);
        ReleaseDC(m->window, dc);
    }
    m->itemHeight = height;
    item->itemHeight = (UINT)height;
}

static void cellText(HDC dc, const RECT *row, int left, int right, const char *text)
{
    RECT r;
    r = *row;
    r.left = row->left + left + 2;
    r.right = right > 0 ? row->left + right - 2 : row->right;
    if (r.right <= r.left) return;
    ExtTextOutA(dc, r.left, r.top + 1, ETO_CLIPPED, &r, text, (UINT)strlen(text), NULL);
}

void WkMainDraw(WkMain *m, const DRAWITEMSTRUCT *item)
{
    const WkNetRow *row;
    char name[WKUI_SSID_MAX + 1];
    HBRUSH brush;
    int selected, i;
    if (item->CtlID != WKID_LIST) return;
    selected = (item->itemState & ODS_SELECTED) != 0;
    if (item->itemID != (UINT)-1 && (item->itemAction & (ODA_DRAWENTIRE | ODA_SELECT))) {
        brush = CreateSolidBrush(GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        if (brush) { FillRect(item->hDC, &item->rcItem, brush); DeleteObject(brush); }
        i = (int)item->itemData;
        if (i >= 0 && i < m->rowCount) {
            row = &m->rows[i];
            WkDrawNetwork(item->hDC, item->rcItem.left + 2,
                          item->rcItem.top + (item->rcItem.bottom - item->rcItem.top - WKDRAW_CELL) / 2,
                          row->bars, row->locked, selected, m->highContrast);
            SetBkMode(item->hDC, TRANSPARENT);
            SetTextColor(item->hDC, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
            WkUiSsidText(row->ssid, row->ssidLength, name, sizeof(name));
            cellText(item->hDC, &item->rcItem, m->column[0], m->column[1], name);
            cellText(item->hDC, &item->rcItem, m->column[1], m->column[2], WkUiSecurityName(row->security));
            cellText(item->hDC, &item->rcItem, m->column[2], m->column[3], WkNetSignalName(row->bars));
            cellText(item->hDC, &item->rcItem, m->column[3], 0, WkNetRowStatus(row));
        }
    }
    if (item->itemAction & ODA_FOCUS || (item->itemAction & ODA_DRAWENTIRE && item->itemState & ODS_FOCUS))
        DrawFocusRect(item->hDC, &item->rcItem);
}

/* ---- the rows ---------------------------------------------------------------- */

static void showRows(WkMain *m, int force)
{
    static WkNetRow before[WKNET_ROWS_MAX];
    WkNetRow was;
    int i, count, keep = -1;
    i = selectedRow(m);
    if (i >= 0) was = m->rows[i];
    count = m->rowCount;
    memcpy(before, m->rows, sizeof(before));
    memset(m->rows, 0, sizeof(m->rows));
    /* STATUS names the network from ASSOCIATING on; before that (SCANNING)
     * only a join asked here, not yet done, marks its row. */
    m->rowCount = WkNetRows(m->scan, m->scanCount, m->saved, m->savedCount, &m->status,
                            m->last, m->lastUncertain ? 0 : m->lastLength, m->rows, WKNET_ROWS_MAX);
    if (i >= 0) keep = WkNetFind(m->rows, m->rowCount, was.ssid, was.ssidLength, was.security);
    if (force || count != m->rowCount || memcmp(before, m->rows, sizeof(WkNetRow) * (unsigned)count) || keep != i) {
        if (m->fill) m->fill(m, keep);
        else ownerFill(m, keep);
    }
    WkMainSelection(m);
}

void WkMainStatus(WkMain *m, WkUiStatus *status)
{
    if (m->lastWep && status->security == WKUI_SEC_OPEN && status->ssidLength == m->lastLength &&
        !memcmp(status->ssid, m->last, m->lastLength)) status->security = WKUI_SEC_WEP;
    /* Once connected (SELECT_NETWORK leaves the network it replaces at once)
     * the network is no longer the one being joined: a later SCANNING may
     * lead to an automatic join of another network. */
    if (status->state == WKUI_STATE_CONNECTED) m->lastUncertain = 1;
    m->status = *status;
    showRows(m, 0);
}

void WkMainRead(WkMain *m)
{
    if (m->io->send("LIST_NETWORKS")) m->savedCount = WkUiParseSaved(m->io->reply, m->saved, WKUI_SAVED_MAX);
    if (m->io->send("SCAN_RESULTS")) m->scanCount = WkUiParseScan(m->io->reply, m->scan, WKUI_SCAN_MAX);
    showRows(m, 0);
}

void WkMainSelection(WkMain *m)
{
    const WkNetRow *row;
    int i, connected, joinable;
    i = selectedRow(m);
    row = i >= 0 ? &m->rows[i] : NULL;
    connected = row && row->state == WKNET_STATE_CONNECTED;
    joinable = row && m->adapterOk && row->security <= WKUI_SEC_WPA2;
    if (connected && !m->adapterOk) connected = -1;
    SetDlgItemTextA(m->window, WKID_CONNECT, WkNetText(connected ? WKNET_W_DISCONNECT : WKNET_W_CONNECT));
    EnableWindow(GetDlgItem(m->window, WKID_CONNECT), connected > 0 || joinable);
    SetDlgItemTextA(m->window, WKID_REASON, m->adapterUnsupported ? Words[D_NO_WPA] :
                    (row && row->security > WKUI_SEC_WPA2 ? WkUiSecurityName(row->security) : Words[D_EMPTY]));
}

/* ---- the supplicant's commands -------------------------------------------------- */

static int decimal(const char *text, unsigned long *value)
{
    unsigned long n = 0, digit;
    if (*text < '0' || *text > '9') return 0;
    while (*text >= '0' && *text <= '9') {
        digit = (unsigned long)(*text++ - '0');
        if (n > (0xffffffffUL - digit) / 10UL) return 0;
        n = n * 10 + digit;
    }
    if (*text == '\r') ++text;
    if (*text == '\n') ++text;
    if (*text) return 0;
    *value = n;
    return 1;
}

/* The network lines of a LIST_NETWORKS reply: those after the header that
 * start with a digit. */
static int savedLines(const char *reply)
{
    const char *p = strchr(reply, '\n');
    int n = 0;
    while (p) {
        ++p;
        if (*p >= '0' && *p <= '9') ++n;
        p = strchr(p, '\n');
    }
    return n;
}

static int readSaved(WkMain *m, int adding)
{
    int kind;
    if (!m->io->send("LIST_NETWORKS")) return 0;
    kind = WkNetSavedReply(m->io->reply, m->adapterOk);
    if (kind == WKNET_SAVED_REFUSED) return 0;
    /* No adapter is served: an empty list (Advanced still opens), and
     * nothing to add to. */
    if (kind == WKNET_SAVED_NONE) {
        m->savedCount = 0;
        return !adding;
    }
    m->savedCount = WkUiParseSaved(m->io->reply, m->saved, WKUI_SAVED_MAX);
    /* More saved networks than the window can hold: their order and their
     * "Connect automatically" could not be kept, so nothing is changed. */
    if (savedLines(m->io->reply) > m->savedCount) return 0;
    /* ADD_NETWORK needs a slot so joinSaved can still read the whole list. */
    return !adding || m->savedCount < WKUI_SAVED_MAX;
}

static int readSecurity(WkMain *m, unsigned long id)
{
    char command[64], keyMgmt[64];
    sprintf(command, "GET_NETWORK %lu key_mgmt", id);
    if (!m->io->send(command)) return -1;
    copyOut(keyMgmt, m->io->reply, sizeof(keyMgmt));
    sprintf(command, "GET_NETWORK %lu wep_key0", id);
    if (!m->io->send(command)) return -1;
    return WkNetPreferredSecurity(keyMgmt, m->io->reply);
}

/* The saved networks with their priorities (and their security, for
 * Advanced), sorted; the count, or -1 when the list could not be read. */
static int readPreferred(WkMain *m, int withSecurity)
{
    char command[64];
    int i, count;
    if (!readSaved(m, 0)) return -1;
    count = WkNetPreferredFrom(m->saved, m->savedCount, List, WKUI_SAVED_MAX);
    for (i = 0; i < count; i++) {
        sprintf(command, "GET_NETWORK %lu priority", List[i].id);
        if (!m->io->send(command)) return -1;
        List[i].priority = WkNetParsePriority(m->io->reply, NULL);
        if (!withSecurity) continue;
        List[i].security = readSecurity(m, List[i].id);
        if (List[i].security < 0) return -1;
    }
    WkNetSortPreferred(List, count);
    return count;
}

/* Sends cmds[0..count-1], stopping at the first that fails; wipes them all.
 * 1 when every one answered OK. */
static int run(WkMain *m, int count)
{
    int i, ok = count >= 0;
    for (i = 0; i < count; i++) {
        if (ok) ok = m->io->ok(Cmds[i]);
        WkUiWipe(Cmds[i], sizeof(Cmds[i]));
    }
    return ok;
}

static void joined(WkMain *m, const unsigned char *ssid, unsigned long length, int security)
{
    memcpy(m->last, ssid, length);
    m->lastLength = length;
    m->lastWep = security == WKUI_SEC_WEP;
    m->lastUncertain = 0;
}

/* A saved network: moved first, selected, the others' automatic kept
 * (record 0126, section 4.5). */
static int joinSaved(WkMain *m, unsigned long id)
{
    int count = readPreferred(m, 0);
    if (count < 0) return 0;
    return run(m, WkNetConnectCommands(List, count, id, Cmds, CMDS_MAX));
}

/* A network not saved: added, then joined as a saved one; removed again
 * when any step fails, as today's window does. */
static int joinNew(WkMain *m, WkUiNetwork *network)
{
    unsigned long id;
    char command[64];
    int ok, count;
    network->automatic = 1;
    if (!readSaved(m, 1) || !m->io->send("ADD_NETWORK") || !decimal(m->io->reply, &id)) {
        WkUiWipe(network, sizeof(*network));
        return 0;
    }
    count = WkUiBuildNetwork(network, id, Cmds, 8);
    ok = count > 0 && run(m, count);
    WkUiWipe(network, sizeof(*network));
    if (ok) ok = m->io->ok("SAVE_CONFIG");
    if (ok) ok = joinSaved(m, id);
    if (!ok) {
        sprintf(command, "REMOVE_NETWORK %lu", id);
        m->io->ok(command);
        m->io->ok("SAVE_CONFIG");
    }
    return ok;
}

/* ---- the key prompt -------------------------------------------------------------- */

typedef struct KeyPrompt {
    const WkNetRow *row;
    char key[65];
} KeyPrompt;

static void emptyKeys(HWND dialog)
{
    SetDlgItemTextA(dialog, WKID_KEY1, "");
    SetDlgItemTextA(dialog, WKID_KEY2, "");
}

/* Reads both boxes and checks them for security; on an error says so,
 * empties both and puts the focus on the first. The key, when right, in key. */
static int takeKey(HWND dialog, int security, char key[65])
{
    char first[65], second[65];
    int result;
    GetDlgItemTextA(dialog, WKID_KEY1, first, sizeof(first));
    GetDlgItemTextA(dialog, WKID_KEY2, second, sizeof(second));
    emptyKeys(dialog);
    result = WkNetKeyCheck(security, first, second);
    if (result == WKNET_KEY_OK) memcpy(key, first, sizeof(first));
    WkUiWipe(first, sizeof(first));
    WkUiWipe(second, sizeof(second));
    if (result == WKNET_KEY_OK) return 1;
    SetDlgItemTextA(dialog, WKID_ERROR, WkNetKeyError(result));
    SetFocus(GetDlgItem(dialog, WKID_KEY1));
    return 0;
}

static BOOL CALLBACK keyProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    KeyPrompt *prompt;
    char name[WKUI_SSID_MAX + 1], text[WKUI_TEXT_MAX];
    if (message == WM_INITDIALOG) {
        prompt = (KeyPrompt *)lp;
        SetWindowLongA(dialog, DWL_USER, (LONG)lp);
        WkUiSsidText(prompt->row->ssid, prompt->row->ssidLength, name, sizeof(name));
        sprintf(text, WkNetText(WKNET_W_KEY_NEEDS), name, WkUiSecurityName(prompt->row->security));
        SetDlgItemTextA(dialog, WKID_NEEDS, text);
        SendDlgItemMessageA(dialog, WKID_KEY1, EM_LIMITTEXT, 64, 0);
        SendDlgItemMessageA(dialog, WKID_KEY2, EM_LIMITTEXT, 64, 0);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    prompt = (KeyPrompt *)GetWindowLongA(dialog, DWL_USER);
    if (LOWORD(wp) == IDOK) {
        if (takeKey(dialog, prompt->row->security, prompt->key)) EndDialog(dialog, IDOK);
        return TRUE;
    }
    if (LOWORD(wp) == IDCANCEL) {
        emptyKeys(dialog);
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

/* The network to add, its key made ready: the PMK for WPA and WPA2 (once,
 * as today), the WEP key as typed. 0 when the key is not right. */
static int prepare(WkUiNetwork *network, const char *key)
{
    HCURSOR old;
    int ok = 1;
    if (network->security == WKUI_SEC_WEP) {
        if (!WkUiWepKey(key, NULL)) return 0;
        copyOut(network->wepKey, key, sizeof(network->wepKey));
    } else if (network->security == WKUI_SEC_WPA || network->security == WKUI_SEC_WPA2) {
        old = SetCursor(LoadCursorA(NULL, IDC_WAIT));
        ok = WkUiPskHex(key, network->ssid, network->ssidLength, network->psk) == WKWPA_OK;
        SetCursor(old);
    }
    return ok;
}

/* LIST_NETWORKS gives no security. Return 1 with the first matching id,
 * 0 for no match, or -1 when a security read fails. */
static int savedMatch(WkMain *m, const unsigned char *ssid, unsigned long length,
                      int wanted, unsigned long *id)
{
    int i, expected, security;
    if (wanted == WKUI_SEC_OPEN) expected = WKNET_PSEC_OPEN;
    else if (wanted == WKUI_SEC_WEP) expected = WKNET_PSEC_WEP;
    else if (wanted == WKUI_SEC_WPA || wanted == WKUI_SEC_WPA2) expected = WKNET_PSEC_PSK;
    else return 0;
    for (i = 0; i < m->savedCount; i++) {
        if (m->saved[i].ssidLength != length || memcmp(m->saved[i].ssid, ssid, length)) continue;
        security = readSecurity(m, m->saved[i].id);
        if (security < 0) return -1;
        if (security == expected) {
            *id = m->saved[i].id;
            return 1;
        }
    }
    return 0;
}

void WkMainConnect(WkMain *m, void (*refresh)(void))
{
    WkNetRow row;
    WkUiNetwork network;
    KeyPrompt prompt;
    unsigned long id;
    int i, match, ok;
    i = selectedRow(m);
    if (i < 0) return;
    row = m->rows[i];
    if (row.state == WKNET_STATE_CONNECTED) {
        if (!m->adapterOk || !drainEvents(m)) return;
        /* A nested poll can have changed the adapter or the connection. */
        i = selectedRow(m);
        if (i < 0 || !m->adapterOk || m->rows[i].state != WKNET_STATE_CONNECTED ||
            m->rows[i].ssidLength != row.ssidLength ||
            memcmp(m->rows[i].ssid, row.ssid, row.ssidLength)) return;
        /* the supplicant then joins nothing by itself until a Connect */
        failure(m, m->io->ok("DISCONNECT") ? Words[D_EMPTY] : Words[D_SAVE_FAILED]);
        refresh();
        return;
    }
    if (!m->adapterOk || row.security > WKUI_SEC_WPA2 || !drainEvents(m)) return;
    failure(m, Words[D_EMPTY]);
    match = readSaved(m, 0) ? savedMatch(m, row.ssid, row.ssidLength, row.security, &id) : -1;
    if (match < 0) ok = 0;
    else if (match) ok = joinSaved(m, id);
    else {
        memset(&network, 0, sizeof(network));
        memset(&prompt, 0, sizeof(prompt));
        memcpy(network.ssid, row.ssid, row.ssidLength);
        network.ssidLength = row.ssidLength;
        network.security = row.security;
        if (row.security != WKUI_SEC_OPEN) {
            prompt.row = &row;
            if (DialogBoxParamA(m->instance, MAKEINTRESOURCEA(WKID_DLG_KEY), m->window,
                                (DLGPROC)keyProc, (LPARAM)&prompt) != IDOK) {
                WkUiWipe(&prompt, sizeof(prompt));
                return;
            }
            /* Events can arrive while the key prompt is open. */
            if (m->io->drainEvents) {
                if (!drainEvents(m)) {
                    WkUiWipe(&prompt, sizeof(prompt));
                    WkUiWipe(&network, sizeof(network));
                    return;
                }
                failure(m, Words[D_EMPTY]);
            }
        }
        ok = prepare(&network, prompt.key);
        WkUiWipe(&prompt, sizeof(prompt));
        ok = ok && joinNew(m, &network);
        WkUiWipe(&network, sizeof(network));
    }
    if (ok) joined(m, row.ssid, row.ssidLength, row.security);
    else {
        m->lastUncertain = 1;
        failure(m, Words[D_SAVE_FAILED]);
    }
    refresh();
}

/* ---- Add a hidden network ---------------------------------------------------------- */

typedef struct Hidden {
    char name[WKUI_SSID_MAX + 2];
    int security;
    char key[65];
} Hidden;

static int hiddenSecurity(HWND dialog)
{
    int index = (int)SendDlgItemMessageA(dialog, WKID_SECURITY, CB_GETCURSEL, 0, 0);
    return index == 0 ? WKUI_SEC_OPEN : (index == 1 ? WKUI_SEC_WEP : WKUI_SEC_WPA2);
}

static void hiddenKeys(HWND dialog)
{
    BOOL on = hiddenSecurity(dialog) != WKUI_SEC_OPEN;
    EnableWindow(GetDlgItem(dialog, WKID_KEY1_LABEL), on);
    EnableWindow(GetDlgItem(dialog, WKID_KEY1), on);
    EnableWindow(GetDlgItem(dialog, WKID_KEY2_LABEL), on);
    EnableWindow(GetDlgItem(dialog, WKID_KEY2), on);
    if (!on) emptyKeys(dialog);
}

static BOOL CALLBACK hiddenProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    Hidden *hidden;
    int length;
    if (message == WM_INITDIALOG) {
        SetWindowLongA(dialog, DWL_USER, (LONG)lp);
        SendDlgItemMessageA(dialog, WKID_NAME, EM_LIMITTEXT, WKUI_SSID_MAX, 0);
        SendDlgItemMessageA(dialog, WKID_KEY1, EM_LIMITTEXT, 64, 0);
        SendDlgItemMessageA(dialog, WKID_KEY2, EM_LIMITTEXT, 64, 0);
        SendDlgItemMessageA(dialog, WKID_SECURITY, CB_ADDSTRING, 0, (LPARAM)Words[D_OPEN_SEC]);
        SendDlgItemMessageA(dialog, WKID_SECURITY, CB_ADDSTRING, 0, (LPARAM)Words[D_WEP_SEC]);
        SendDlgItemMessageA(dialog, WKID_SECURITY, CB_ADDSTRING, 0, (LPARAM)Words[D_PSK_SEC]);
        SendDlgItemMessageA(dialog, WKID_SECURITY, CB_SETCURSEL, 2, 0);
        hiddenKeys(dialog);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    hidden = (Hidden *)GetWindowLongA(dialog, DWL_USER);
    if (LOWORD(wp) == WKID_SECURITY && HIWORD(wp) == CBN_SELCHANGE) {
        hiddenKeys(dialog);
        return TRUE;
    }
    if (LOWORD(wp) == IDOK) {
        length = GetDlgItemTextA(dialog, WKID_NAME, hidden->name, sizeof(hidden->name));
        if (length < 1 || length > WKUI_SSID_MAX) {
            SetDlgItemTextA(dialog, WKID_ERROR, Words[D_NAME_BAD]);
            SetFocus(GetDlgItem(dialog, WKID_NAME));
            return TRUE;
        }
        hidden->security = hiddenSecurity(dialog);
        if (hidden->security == WKUI_SEC_OPEN || takeKey(dialog, hidden->security, hidden->key))
            EndDialog(dialog, IDOK);
        return TRUE;
    }
    if (LOWORD(wp) == IDCANCEL) {
        emptyKeys(dialog);
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

void WkMainHidden(WkMain *m, void (*refresh)(void))
{
    Hidden hidden;
    WkUiNetwork network;
    unsigned char ssid[WKUI_SSID_MAX];
    unsigned long id, length;
    int match, ok, count, sec;
    if (!m->adapterOk || !drainEvents(m)) return;
    memset(&hidden, 0, sizeof(hidden));
    if (DialogBoxParamA(m->instance, MAKEINTRESOURCEA(WKID_DLG_HIDDEN), m->window,
                        (DLGPROC)hiddenProc, (LPARAM)&hidden) != IDOK) {
        WkUiWipe(&hidden, sizeof(hidden));
        return;
    }
    if (!drainEvents(m)) {
        WkUiWipe(&hidden, sizeof(hidden));
        return;
    }
    failure(m, Words[D_EMPTY]);
    memset(&network, 0, sizeof(network));
    network.ssidLength = (unsigned long)strlen(hidden.name);
    memcpy(network.ssid, hidden.name, network.ssidLength);
    network.security = hidden.security;
    network.hidden = 1;
    memcpy(ssid, network.ssid, network.ssidLength);
    length = network.ssidLength;
    sec = hidden.security;
    /* Rewriting a different class could leave its old key in the profile. */
    match = readSaved(m, 0) ? savedMatch(m, ssid, length, sec, &id) : -1;
    ok = match >= 0 && prepare(&network, hidden.key);
    WkUiWipe(&hidden, sizeof(hidden));
    if (ok && match) {
        network.automatic = 1;
        count = WkUiBuildNetwork(&network, id, Cmds, 8);
        ok = count > 0 && run(m, count) && m->io->ok("SAVE_CONFIG") && joinSaved(m, id);
    } else if (ok) ok = joinNew(m, &network);
    WkUiWipe(&network, sizeof(network));
    if (ok) joined(m, ssid, length, sec);
    else {
        m->lastUncertain = 1;
        failure(m, Words[D_SAVE_FAILED]);
    }
    refresh();
}

/* ---- Advanced and Properties ---------------------------------------------------------- */

typedef struct Advanced {
    WkMain *m;
    int count;
} Advanced;

/* The buttons for the row selected. */
static void advancedButtons(HWND dialog)
{
    int select, shown;
    select = (int)SendDlgItemMessageA(dialog, WKID_PREF, LB_GETCURSEL, 0, 0);
    shown = (int)SendDlgItemMessageA(dialog, WKID_PREF, LB_GETCOUNT, 0, 0);
    EnableWindow(GetDlgItem(dialog, WKID_UP), select > 0);
    EnableWindow(GetDlgItem(dialog, WKID_DOWN), select >= 0 && select < shown - 1);
    EnableWindow(GetDlgItem(dialog, WKID_REMOVE), select >= 0);
    EnableWindow(GetDlgItem(dialog, WKID_PROPERTIES), select >= 0);
}

static void advancedFill(HWND dialog, int count, int select)
{
    HWND box = GetDlgItem(dialog, WKID_PREF);
    char text[WKUI_SSID_MAX + 24];
    int i, at, shown = 0;
    SendMessageA(box, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < count; i++) {
        if (List[i].removed) continue;
        WkNetPreferredText(&List[i], text, sizeof(text));
        at = (int)SendMessageA(box, LB_ADDSTRING, 0, (LPARAM)text);
        if (at >= 0) SendMessageA(box, LB_SETITEMDATA, at, i);
        ++shown;
    }
    if (select >= shown) select = shown - 1;
    if (select >= 0) SendMessageA(box, LB_SETCURSEL, select, 0);
    advancedButtons(dialog);
}

static int keyBoxes(int security)
{
    return security == WKNET_PSEC_PSK || security == WKNET_PSEC_WEP;
}

static BOOL CALLBACK propsProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    WkNetPreferred *item, edited;
    char name[WKUI_SSID_MAX + 1], key[65], psk[65];
    int security, ok, checked;
    if (message == WM_INITDIALOG) {
        item = (WkNetPreferred *)lp;
        SetWindowLongA(dialog, DWL_USER, (LONG)lp);
        WkUiSsidText(item->ssid, item->ssidLength, name, sizeof(name));
        SetDlgItemTextA(dialog, WKID_PNAME, name);
        SetDlgItemTextA(dialog, WKID_PSEC, WkNetPreferredSecurityName(item->security));
        CheckDlgButton(dialog, WKID_AUTO, item->automatic ? BST_CHECKED : BST_UNCHECKED);
        SendDlgItemMessageA(dialog, WKID_KEY1, EM_LIMITTEXT, 64, 0);
        SendDlgItemMessageA(dialog, WKID_KEY2, EM_LIMITTEXT, 64, 0);
        security = keyBoxes(item->security);
        EnableWindow(GetDlgItem(dialog, WKID_KEY1_LABEL), security);
        EnableWindow(GetDlgItem(dialog, WKID_KEY1), security);
        EnableWindow(GetDlgItem(dialog, WKID_KEY2_LABEL), security);
        EnableWindow(GetDlgItem(dialog, WKID_KEY2), security);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    item = (WkNetPreferred *)GetWindowLongA(dialog, DWL_USER);
    if (LOWORD(wp) == IDCANCEL) {
        emptyKeys(dialog);
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    edited = *item;
    edited.automatic = IsDlgButtonChecked(dialog, WKID_AUTO) == BST_CHECKED;
    ok = 1;
    if (keyBoxes(item->security) &&
        (GetWindowTextLengthA(GetDlgItem(dialog, WKID_KEY1)) || GetWindowTextLengthA(GetDlgItem(dialog, WKID_KEY2)))) {
        security = item->security == WKNET_PSEC_WEP ? WKUI_SEC_WEP : WKUI_SEC_WPA2;
        ok = checked = takeKey(dialog, security, key);
        if (ok && security == WKUI_SEC_WEP) ok = WkNetKeyCommands(&edited, NULL, key);
        else if (ok) {
            ok = WkUiPskHex(key, item->ssid, item->ssidLength, psk) == WKWPA_OK &&
                 WkNetKeyCommands(&edited, psk, NULL);
            WkUiWipe(psk, sizeof(psk));
        }
        WkUiWipe(key, sizeof(key));
        if (checked && !ok)
            SetDlgItemTextA(dialog, WKID_ERROR, WkNetKeyError(security == WKUI_SEC_WEP ? WKNET_KEY_BAD_WEP : WKNET_KEY_BAD_PSK));
    }
    if (ok) {
        *item = edited;
        EndDialog(dialog, IDOK);
    }
    WkUiWipe(&edited, sizeof(edited));
    return TRUE;
}

static BOOL CALLBACK advancedProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    Advanced *advanced;
    WkNetPreferred swap;
    int at, i, j, other;
    if (message == WM_INITDIALOG) {
        advanced = (Advanced *)lp;
        SetWindowLongA(dialog, DWL_USER, (LONG)lp);
        i = 120;   /* the automatic column, in dialog units */
        SendDlgItemMessageA(dialog, WKID_PREF, LB_SETTABSTOPS, 1, (LPARAM)&i);
        advancedFill(dialog, advanced->count, 0);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    advanced = (Advanced *)GetWindowLongA(dialog, DWL_USER);
    at = (int)SendDlgItemMessageA(dialog, WKID_PREF, LB_GETCURSEL, 0, 0);
    i = at >= 0 ? (int)SendDlgItemMessageA(dialog, WKID_PREF, LB_GETITEMDATA, at, 0) : -1;
    switch (LOWORD(wp)) {
    case WKID_PREF:
        if (HIWORD(wp) == LBN_SELCHANGE) advancedButtons(dialog);
        else if (HIWORD(wp) == LBN_DBLCLK && i >= 0)
            PostMessageA(dialog, WM_COMMAND, WKID_PROPERTIES, 0);
        return TRUE;
    case WKID_UP:
    case WKID_DOWN:
        other = LOWORD(wp) == WKID_UP ? at - 1 : at + 1;
        if (i < 0 || other < 0) return TRUE;
        j = (int)SendDlgItemMessageA(dialog, WKID_PREF, LB_GETITEMDATA, other, 0);
        if (j < 0 || j >= advanced->count) return TRUE;
        swap = List[i]; List[i] = List[j]; List[j] = swap;
        WkUiWipe(&swap, sizeof(swap));
        advancedFill(dialog, advanced->count, other);
        return TRUE;
    case WKID_REMOVE:
        if (i < 0) return TRUE;
        List[i].removed = 1;
        advancedFill(dialog, advanced->count, at);
        return TRUE;
    case WKID_PROPERTIES:
        if (i < 0) return TRUE;
        DialogBoxParamA(advanced->m->instance, MAKEINTRESOURCEA(WKID_DLG_PROPS), dialog,
                        (DLGPROC)propsProc, (LPARAM)&List[i]);
        advancedFill(dialog, advanced->count, at);
        return TRUE;
    case IDOK:
    case IDCANCEL:
        EndDialog(dialog, LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}

void WkMainAdvanced(WkMain *m, void (*refresh)(void))
{
    Advanced advanced;
    int result;
    if (!drainEvents(m)) return;
    advanced.m = m;
    advanced.count = readPreferred(m, 1);
    if (advanced.count < 0) {
        failure(m, WkNetText(WKNET_W_ADV_SAVE_FAILED));
        WkUiWipe(List, sizeof(List));
        return;
    }
    result = DialogBoxParamA(m->instance, MAKEINTRESOURCEA(WKID_DLG_ADVANCED), m->window,
                             (DLGPROC)advancedProc, (LPARAM)&advanced);
    if (result == IDOK) {
        if (!drainEvents(m)) {
            WkUiWipe(List, sizeof(List));
            return;
        }
        /* What went before a failed command stays: the supplicant applied it. */
        failure(m, run(m, WkNetApplyCommands(List, advanced.count, Cmds, CMDS_MAX)) ?
                Words[D_EMPTY] : WkNetText(WKNET_W_ADV_SAVE_FAILED));
    }
    WkUiWipe(List, sizeof(List));
    refresh();
}
