/* wkwpa3.c - RDCWPA3.EXE, the Wireless networks window for Program Manager
 * on NT 3.1, 3.5 and 3.51 (design record 0126, sections 2, 3.2 and 6.2):
 * the service's pipe only, no notification area; a dialog of its own class
 * whose minimized icon shows the state, the networks in an owner-drawn list
 * with the same columns and pictures as the new-shell window, and the same
 * dialogs (wkwpadlg.c) in the 3.x look. It refuses Windows 95, 98 and ME
 * and NT 4.0 and later, where WKWPA.EXE serves. Closing the window ends the
 * program; the service keeps the network. Nothing here was read on a guest
 * yet. The wording is a draft for the maintainers (roadmap question 566).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkwpa.h"
#include "wkwpapipe.h"
#include "wkwpadlg.h"
#include "../../include/rdckver.h"

/* User-visible literals: today's window's wording (wkwpa.c). */
enum {
    T_TITLE, T_EMPTY, T_NO_ADAPTER, T_NO_WPA, T_SERVICE, T_DENIED, T_TRANSPORT,
    T_START, T_NO_NAME, T_SAVE_FAILED
};
static const char *const Text[] = {
    "RDC Wireless Networks", "",
    "No wireless adapter that this program can use was found.",
    "WPA and WPA2 networks cannot be joined with this adapter.",
    "The WPA service is not running.",
    "Only administrators can change wireless networks.",
    "The WPA service could not be reached.",
    "The WPA supplicant could not be started.",
    "Wireless adapter",
    "The network could not be saved."
};

#define CLASS_NAME "RdcWpa3Window"
#define MSG_INIT (WM_USER+100)
#define ID_TICK 1
#define ID_SCAN 2
#define ADAPTERS_MAX 64

typedef struct Adapter {
    char permanent[13];
    int wireless, served;
    char description[256];
} Adapter;

static HINSTANCE Instance;
static HWND Window;
static WkMain Main;
static char Reply[WKUI_REPLY_MAX+1];
static HICON Icons[WKUI_TRAY_COUNT];
static int IconShown = -1;
static int Ready, EventsReady;
static unsigned long Sequence;
static unsigned Tick;
static Adapter Adapters[ADAPTERS_MAX];
static int AdapterCount, ComboMap[ADAPTERS_MAX];

static void Copy(char *out, const char *in, unsigned cap)
{
    unsigned n;
    for (n = 0; n + 1 < cap && in[n]; ++n) out[n] = in[n];
    out[n] = 0;
}

/* The state line and the minimized window's icon (record 0126, section 6.2). */
static void SetState(const char *text, int icon)
{
    SetDlgItemTextA(Window, WKID_STATE, text);
    if (icon < 0 || icon >= WKUI_TRAY_COUNT) icon = WKUI_TRAY_OFF;
    if (icon == IconShown || !Icons[icon]) return;
    IconShown = icon;
    SetClassLongA(Window, GCL_HICON, (LONG)Icons[icon]);
    if (IsIconic(Window)) InvalidateRect(Window, NULL, TRUE);
}

/* No caller interprets a failed transport as a supplicant reply. */
static int Send(const char *command)
{
    DWORD bytes = 0, error;
    Reply[0] = 0;
    if (pipeRequest(command, Reply, WKUI_REPLY_MAX, &bytes)) {
        if (bytes > WKUI_REPLY_MAX) bytes = WKUI_REPLY_MAX;
        Reply[bytes] = 0;
        if (strcmp(Reply, WKUI_STARTING_REPLY)) return 1;
        SetState(Text[T_START], WKUI_TRAY_OFF);
    } else {
        error = GetLastError();
        SetState(Text[error == ERROR_ACCESS_DENIED ? T_DENIED :
                      (error == ERROR_FILE_NOT_FOUND || error == ERROR_PIPE_BUSY || error == ERROR_SEM_TIMEOUT ?
                       T_SERVICE : T_TRANSPORT)], WKUI_TRAY_OFF);
    }
    Reply[0] = 0;
    return 0;
}

static int Ok(const char *command)
{
    unsigned n;
    if (!Send(command)) return 0;
    n = (unsigned)strlen(Reply);
    while (n && (Reply[n-1] == '\r' || Reply[n-1] == '\n')) Reply[--n] = 0;
    return !strcmp(Reply, "OK");
}

static const WkDlgIo Io = { Send, Ok, Reply, NULL, NULL };

static int Decimal(const char *text, unsigned long *value)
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

static void Info(void)
{
    char text[WKUI_TEXT_MAX];
    unsigned long bits = 0;
    if (!Send("WKWPA_INFO") || !Decimal(Reply, &bits)) bits = 0;
    WkUiInfoText(bits, WKUI_FAMILY_NT, text, sizeof(text));
    SetDlgItemTextA(Window, WKID_INFO, text);
}

static char *Token(char **cursor)
{
    char *start, *p;
    p = *cursor;
    while (*p == ' ') ++p;
    start = p;
    while (*p && *p != ' ') ++p;
    if (*p) *p++ = 0;
    *cursor = p;
    return start;
}

/* WKWPA_ADAPTERS, as today's window reads it: "<n> <address> yes|no
 * served|- <description>" lines; the choice shown when several are wireless. */
static void ReadAdapters(void)
{
    HWND combo = GetDlgItem(Window, WKID_ADAPTER);
    char *line, *next, *p, *address, *wireless, *served;
    int i, at, selected = -1, wirelessCount = 0, valid, position = -1;
    unsigned j;
    if (!Send("WKWPA_ADAPTERS")) return;
    AdapterCount = 0;
    line = Reply;
    while (*line && AdapterCount < ADAPTERS_MAX) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        p = strchr(line, '\r'); if (p) *p = 0;
        p = line;
        Token(&p); address = Token(&p); wireless = Token(&p); served = Token(&p);
        valid = strlen(address) == 12;
        for (j = 0; address[j]; ++j)
            if (!((address[j] >= '0' && address[j] <= '9') || (address[j] >= 'a' && address[j] <= 'f') ||
                  (address[j] >= 'A' && address[j] <= 'F'))) valid = 0;
        while (*p == ' ') ++p;
        if (valid) {
            i = AdapterCount++;
            Copy(Adapters[i].permanent, address, sizeof(Adapters[i].permanent));
            Copy(Adapters[i].description, *p ? p : Text[T_NO_NAME], sizeof(Adapters[i].description));
            Adapters[i].wireless = !strcmp(wireless, "yes");
            Adapters[i].served = !strcmp(served, "served");
            if (Adapters[i].wireless) ++wirelessCount;
            if (Adapters[i].served) selected = i;
        }
        if (!next) break;
        line = next;
    }
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < AdapterCount; ++i) {
        if (!Adapters[i].wireless) continue;
        at = (int)SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)Adapters[i].description);
        if (at >= 0 && at < ADAPTERS_MAX) {
            ComboMap[at] = i;
            if (i == selected) position = at;
        }
    }
    if (selected < 0 && AdapterCount) selected = 0;
    Main.adapterOk = selected >= 0 && Adapters[selected].wireless && Adapters[selected].served;
    Main.adapterUnsupported = selected >= 0 && !Adapters[selected].wireless;
    if (position >= 0) SendMessageA(combo, CB_SETCURSEL, position, 0);
    ShowWindow(combo, wirelessCount > 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(Window, WKID_ADAPTER_TEXT), wirelessCount > 1 ? SW_HIDE : SW_SHOW);
    SetDlgItemTextA(Window, WKID_ADAPTER_TEXT, selected < 0 ? Text[T_NO_ADAPTER] :
                    (!Adapters[selected].wireless ? Text[T_NO_WPA] :
                     (!Main.adapterOk ? Text[T_NO_ADAPTER] : Adapters[selected].description)));
    WkMainSelection(&Main);
}

static void ReadStatus(void)
{
    WkUiStatus status;
    char text[WKUI_TEXT_MAX];
    if (Send("STATUS")) {
        WkUiParseStatus(Reply, &status);
        WkMainStatus(&Main, &status);
        WkUiStateText(&status, text, sizeof(text));
        SetState(text, WkUiTrayIcon(status.state));
    }
    Info();
}

static void Events(void)
{
    char command[48], text[WKUI_TEXT_MAX], *line, *next, *p;
    unsigned long latest;
    sprintf(command, "EVENTS %lu", Sequence);
    if (!Send(command) || strncmp(Reply, "SEQ ", 4)) return;
    line = strchr(Reply, '\n');
    if (!line) return;
    *line++ = 0;
    if (!Decimal(Reply + 4, &latest)) return;
    if (EventsReady) {
        while (*line) {
            next = strchr(line, '\n'); if (next) *next++ = 0;
            p = line;
            while (*p >= '0' && *p <= '9') ++p;
            if (p != line && *p == ' ' && WkUiFailureText(p + 1, WKUI_FAMILY_NT, text, sizeof(text)))
                SetDlgItemTextA(Window, strstr(p + 1, "WKWPA-RENEW-ADVISE") ? WKID_FOOTER : WKID_FAILURE, text);
            if (!next) break;
            line = next;
        }
    }
    Sequence = latest; EventsReady = 1;
}

static void Refresh(void)
{
    ReadStatus();
    WkMainRead(&Main);
}

static void Command(int id, int notice)
{
    char command[48];
    int index;
    if (!Ready) return;
    switch (id) {
    case IDCANCEL:
        /* IsDialogMessage sends this on Escape; only WM_CLOSE closes here. */
        break;
    case WKID_REFRESH:
        if (notice == BN_CLICKED && Ok("SCAN")) SetTimer(Window, ID_SCAN, 3000, NULL);
        break;
    case WKID_CONNECT:
        if (notice == BN_CLICKED) WkMainConnect(&Main, Refresh);
        break;
    case WKID_HIDDEN:
        if (notice == BN_CLICKED) WkMainHidden(&Main, Refresh);
        break;
    case WKID_ADVANCED:
        if (notice == BN_CLICKED) WkMainAdvanced(&Main, Refresh);
        break;
    case WKID_LIST:
        if (notice == LBN_SELCHANGE) WkMainSelection(&Main);
        else if (notice == LBN_DBLCLK) WkMainConnect(&Main, Refresh);
        break;
    case WKID_ADAPTER:
        if (notice != CBN_SELCHANGE) break;
        index = (int)SendDlgItemMessageA(Window, WKID_ADAPTER, CB_GETCURSEL, 0, 0);
        if (index >= 0 && index < ADAPTERS_MAX) index = ComboMap[index];
        if (index < 0 || index >= AdapterCount) break;
        sprintf(command, "WKWPA_SELECT %s", Adapters[index].permanent);
        if (!Ok(command)) SetDlgItemTextA(Window, WKID_FAILURE, Text[T_SAVE_FAILED]);
        else Main.lastUncertain = 1;
        ReadAdapters();
        Refresh();
        break;
    }
}

static BOOL CALLBACK DialogProc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
    (void)wp;
    switch (message) {
    case WM_INITDIALOG:
        Main.window = dialog;
        SetDlgItemTextA(dialog, WKID_CHOOSE, WkNetText(WKNET_W_CHOOSE));
        ShowWindow(GetDlgItem(dialog, WKID_ADAPTER), SW_HIDE);
        WkMainOwnerList(&Main);
        WkMainSelection(&Main);
        /* the focus starts on the list */
        if (Main.list) SetFocus(Main.list);
        return Main.list ? FALSE : TRUE;
    case WM_MEASUREITEM:
        WkMainMeasure(&Main, (MEASUREITEMSTRUCT *)lp);
        return TRUE;
    case WM_DRAWITEM:
        WkMainDraw(&Main, (const DRAWITEMSTRUCT *)lp);
        return TRUE;
    }
    return FALSE;
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    switch (message) {
    case WM_CREATE:
        Window = hwnd;
        break;
    case MSG_INIT:
        Ready = 1;
        Events();
        ReadAdapters();
        Refresh();
        SetTimer(hwnd, ID_TICK, 1000, NULL);
        return 0;
    case WM_COMMAND:
        Command(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_TIMER:
        if (!Ready) return 0;
        if (wp == ID_SCAN) {
            KillTimer(hwnd, ID_SCAN);
            WkMainRead(&Main);
            return 0;
        }
        ++Tick;
        Events();
        /* minimized too: the icon shows the state */
        if (Tick % 2 == 0) ReadStatus();
        if (Tick % 10 == 0 && !IsIconic(hwnd)) {
            ReadAdapters();
            WkMainRead(&Main);
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, ID_TICK);
        KillTimer(hwnd, ID_SCAN);
        PostQuitMessage(0);
        break;
    }
    return DefDlgProcA(hwnd, message, wp, lp);
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR tail, int show)
{
    WNDCLASSA wc;
    MSG msg;
    HWND first;
    DWORD version;
    int i, result;
    (void)previous; (void)tail;
    Instance = instance;
    version = GetVersion();
    if ((version & 0x80000000UL) || LOBYTE(LOWORD(version)) >= 4) {
        MessageBoxA(NULL, WkNetText(WKNET_W_NT3_ONLY), Text[T_TITLE], MB_OK | MB_ICONINFORMATION);
        return 1;
    }
    first = FindWindowA(CLASS_NAME, NULL);
    if (first) {
        ShowWindow(first, IsIconic(first) ? SW_RESTORE : SW_SHOW);
        BringWindowToTop(first);
        return 0;
    }
    for (i = 0; i < WKUI_TRAY_COUNT; ++i) Icons[i] = LoadIconA(instance, MAKEINTRESOURCEA(WKID_ICON_STATE + i));
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = WindowProc;
    wc.cbWndExtra = DLGWINDOWEXTRA;
    wc.hInstance = instance;
    wc.hIcon = Icons[WKUI_TRAY_OFF] ? Icons[WKUI_TRAY_OFF] : LoadIconA(NULL, IDI_APPLICATION);
    IconShown = WKUI_TRAY_OFF;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = CLASS_NAME;
    if (!RegisterClassA(&wc)) return 1;
    memset(&Main, 0, sizeof(Main));
    Main.io = &Io;
    Main.instance = instance;
    if (!CreateDialogParamA(instance, MAKEINTRESOURCEA(WKID_DLG_MAIN), NULL, (DLGPROC)DialogProc, 0))
        return 1;
    SetWindowTextA(Window, WK_KIT_CAPTION("RDC Wireless Networks"));
    ShowWindow(Window, show);
    UpdateWindow(Window);
    PostMessageA(Window, MSG_INIT, 0, 0);
    while ((result = GetMessageA(&msg, NULL, 0, 0)) > 0) {
        if (!IsDialogMessageA(Window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    return result < 0 ? 1 : 0;
}
