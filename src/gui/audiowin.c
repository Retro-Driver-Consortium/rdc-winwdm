/* Info's Audio page over Windows (design record 0170, section 14): the
 * settings of hosted audio from the registry and from the running driver,
 * and HOSTCTL.EXE to write them. Nothing here writes to the registry.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "kit.h"
#include <winioctl.h>
#include <string.h>
#include "wkmixio.h"
#include "audiopage.h"
#include "audiorows.h"
#include "audiowin.h"
#include "../include/wkdrvset.h"
#ifdef WK_DRIVER_SETUP
#include "drvwin.h"
#endif

#define RUN_TIMER 3
#define RUN_POLL_MS 100
#define RUN_SLOW_MS 60000UL
#define QUALITIES WK_AUDIO_QUALITIES
#ifndef DETACHED_PROCESS
#define DETACHED_PROCESS 0x00000008
#endif

/* Names that Info's fixed import list does not hold (record 0170, section 6). */
static struct {
    DWORD (WINAPI *profile)(LPCSTR, LPCSTR, LPCSTR, LPSTR, DWORD, LPCSTR);
    LRESULT (WINAPI *send)(HWND, UINT, WPARAM, LPARAM);
    DWORD (WINAPI *modulePath)(HMODULE, LPSTR, DWORD);
    BOOL (WINAPI *launch)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                          LPSTARTUPINFOA, LPPROCESS_INFORMATION);
    DWORD (WINAPI *wait)(HANDLE, DWORD);
    BOOL (WINAPI *exitCode)(HANDLE, LPDWORD);
    UINT_PTR (WINAPI *timer)(HWND, UINT_PTR, UINT, TIMERPROC);
    BOOL (WINAPI *killTimer)(HWND, UINT_PTR);
} api;

static HWND volumeBox, mixerBox, qualityGroup, qualityNote, qualityRadio[QUALITIES], applyButton, tabs[2];
static WkAudioRead state;
static WkAudioShown shown;
static char hostctl[PATH_CAP], result[128];
static const char *hint = "";
static HANDLE child;
static DWORD started;
static int page;
static BOOL usable, runs;

static BOOL resolve(void)
{
    HMODULE module;
    FARPROC entry;
#define LOAD(library, member, name) \
    do { \
        module = GetModuleHandleA(library); \
        if (!module || !(entry = GetProcAddress(module, name))) return FALSE; \
        memcpy(&api.member, &entry, sizeof(entry)); \
    } while (0)
    LOAD("USER32.DLL", send, "SendMessageA");
    LOAD("KERNEL32.DLL", profile, "GetPrivateProfileStringA");
    return TRUE;
}

/* What running HOSTCTL.EXE takes; the page only reads without it. */
static BOOL resolveRunner(void)
{
    HMODULE module;
    FARPROC entry;
    LOAD("KERNEL32.DLL", modulePath, "GetModuleFileNameA");
    LOAD("KERNEL32.DLL", launch, "CreateProcessA");
    LOAD("KERNEL32.DLL", wait, "WaitForSingleObject");
    LOAD("KERNEL32.DLL", exitCode, "GetExitCodeProcess");
    LOAD("USER32.DLL", timer, "SetTimer");
    LOAD("USER32.DLL", killTimer, "KillTimer");
#undef LOAD
    return TRUE;
}

static BOOL waveRegistered(void)
{
    char name[8], driver[64];
    int i;
    for (i = 0; i < 10; ++i) {
        strcpy(name, "wave");
        if (i) { name[4] = (char)('0' + i); name[5] = 0; }
        api.profile("Drivers32", name, "", driver, sizeof(driver), "SYSTEM.INI");
        if (!lstrcmpiA(driver, "wdmwave.dll")) return TRUE;
    }
    return FALSE;
}

static void readState(void)
{
    static const char hostKey[] = "System\\CurrentControlSet\\Services\\WDMHOST", winmmKey[] = "Software\\WdmKit\\Winmm95";
    BOOL nt = WkNtHost();
    const char *path = nt ? hostKey : winmmKey;
    HANDLE driver;
    DWORD got = 0;
    HKEY key;
    unsigned s;
    BOOL busy = state.running;
    memset(&state, 0, sizeof(state));
    state.running = busy;
    for (s = 0; s < WK_AUDIO_SETTINGS; ++s) state.values[s] = WkAudioSettingDefault(s);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        state.installed = !nt || waveRegistered();
        for (s = 0; s < WK_AUDIO_SETTINGS; ++s) {
            DWORD value = 0, type = 0, bytes = sizeof(value);
            LONG error = RegQueryValueExA(key, WkAudioSettingName(s), NULL, &type, (BYTE *)&value, &bytes);
            state.values[s] = WkAudioSettingValue(s, error == ERROR_SUCCESS, type, bytes, value, NULL);
        }
        RegCloseKey(key);
    }
    /* The right the write needs, and no other. */
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        state.writable = 1;
        RegCloseKey(key);
    }
    state.runner = runs && hostctl[0] && GetFileAttributesA(hostctl) != (DWORD)-1;
    driver = CreateFileA(nt ? "\\\\.\\WDMHOST" : "\\\\.\\WDMKIT", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (driver != INVALID_HANDLE_VALUE) {
        state.answered = DeviceIoControl(driver, nt ? WH_IOCTL_AUDIO_POLICY : WK_IOCTL_AUDIO_POLICY, NULL, 0,
                                         &state.use, sizeof(state.use), &got, NULL) &&
                         got == sizeof(state.use) && state.use.Version == WK_AUDIO_POLICY_VERSION;
        CloseHandle(driver);
    }
}

#ifdef WK_DRIVER_SETUP
void (*WkAudioTabsEnable)(void);
#endif

static void enable(void)
{
    int i;
    EnableWindow(volumeBox, shown.controls);
    EnableWindow(mixerBox, shown.controls);
    for (i = 0; i < QUALITIES; ++i) EnableWindow(qualityRadio[i], i == 2 ? shown.best : shown.controls);
    EnableWindow(applyButton, shown.apply);
#ifdef WK_DRIVER_SETUP
    if (WkAudioTabsEnable) { WkAudioTabsEnable(); return; }
#endif
    EnableWindow(tabs[0], !state.running);
    EnableWindow(tabs[1], !state.running);
}

void WkAudioRefresh(void)
{
    int i;
    if (!usable) return;
    readState();
    WkAudioShow(&state, &shown);
    SetWindowTextA(mixerBox, shown.mixerLabel);
    api.send(volumeBox, BM_SETCHECK, shown.volume, 0);
    api.send(mixerBox, BM_SETCHECK, shown.mixer, 0);
    for (i = 0; i < QUALITIES; ++i) api.send(qualityRadio[i], BM_SETCHECK, shown.quality == i, 0);
    enable();
}

/* The group's first line, a control of its own. */
#define QUALITY_NOTE "Used when a program plays at a different sample rate than the sound device."

static HWND control(HWND w, HINSTANCE instance, const char *label, DWORD style, int id)
{
    return CreateWindowA("BUTTON", label, WS_CHILD | style, 0, 0, 0, 0, w, (HMENU)(UINT_PTR)id, instance, NULL);
}

BOOL WkAudioCreate(HWND w, HINSTANCE instance)
{
    static const char *const labels[QUALITIES] = { "&Good: lowest processor load",
        "B&etter: cleaner sound, more load",
        "Be&st: cleanest sound, highest load (Pentium or later recommended)" };
    DWORD length;
    char *leaf;
    int i;
    char best[64];
    /* Every system that Info runs on has these two. */
    if (!resolve()) return TRUE;
    tabs[0] = control(w, instance, "S&ummary", WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, WK_AUDIO_SUMMARY);
    tabs[1] = control(w, instance, "&Audio", WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE, WK_AUDIO_TAB);
    volumeBox = control(w, instance, "Let Windows' &Volume Control set the volume of WDM audio",
                        WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX, WK_AUDIO_VOLUME);
    mixerBox = control(w, instance, "", WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX, WK_AUDIO_MIXER);
    qualityGroup = control(w, instance, "Sample rate conversion quality", WS_GROUP | BS_GROUPBOX, WK_AUDIO_GROUP);
    qualityNote = CreateWindowA("STATIC", QUALITY_NOTE, WS_CHILD, 0, 0, 0, 0, w, NULL, instance, NULL);
    if (!tabs[0] || !tabs[1] || !volumeBox || !mixerBox || !qualityGroup || !qualityNote) return FALSE;
    hint = WkAudioHint(labels[2], best, sizeof(best));
    for (i = 0; i < QUALITIES; ++i) {
        qualityRadio[i] = control(w, instance, i == 2 ? best : labels[i], WS_TABSTOP | (i ? 0 : WS_GROUP) | BS_AUTORADIOBUTTON, WK_AUDIO_QUALITY + i);
        if (!qualityRadio[i]) return FALSE;
    }
    applyButton = control(w, instance, "A&pply", WS_TABSTOP | WS_GROUP | BS_PUSHBUTTON, WK_AUDIO_APPLY);
    if (!applyButton) return FALSE;
    runs = resolveRunner();
    length = runs ? api.modulePath(NULL, hostctl, sizeof(hostctl)) : 0;
    leaf = length && length < sizeof(hostctl) ? strrchr(hostctl, '\\') : NULL;
    if (leaf && (size_t)(leaf + 1 - hostctl) + sizeof("HOSTCTL.EXE") <= sizeof(hostctl)) strcpy(leaf + 1, "HOSTCTL.EXE");
    else hostctl[0] = 0;
    usable = TRUE;
    api.send(tabs[0], BM_SETCHECK, 1, 0);
    WkAudioRefresh();
    return TRUE;
}

int WkAudioPageShown(void)
{
    return page;
}

#ifdef WK_DRIVER_SETUP
void WkAudioSelect(int which, BOOL chosen)
{
    if (!usable) return;
    page = which;
    api.send(tabs[0], BM_SETCHECK, chosen && !which, 0);
    api.send(tabs[1], BM_SETCHECK, chosen && which, 0);
    result[0] = 0;
}
#endif

int WkAudioTabs(int left, int top, int height, int width, BOOL draw)
{
    if (!usable) return top;
    if (!draw) {
#ifdef WK_DRIVER_SETUP
        int i, at = WkDriversThere() ? 2 : 1;         /* the Drivers tab stands between them */
        MoveWindow(tabs[1], left + at * width, top, width, height, TRUE);
        WkDriversTab(left + width, top, width, height);
        for (i = 0; i < 2; ++i) ShowWindow(tabs[i], WkDriversPage() == 2 ? SW_HIDE : SW_SHOW);
#else
        MoveWindow(tabs[1], left + width, top, width, height, TRUE);
#endif
        MoveWindow(tabs[0], left, top, width, height, TRUE);
    }
    return top + height;
}

static void place(HWND window, int left, int top, int width, int height)
{
    BOOL visible = page && height;
    if (visible) MoveWindow(window, left, top, width, height, TRUE);
    ShowWindow(window, visible ? SW_SHOW : SW_HIDE);
}

/* The value in use, below its setting. */
static int useLine(HDC dc, int left, int top, int right, unsigned setting, BOOL draw, WK_AUDIO_TEXT text)
{
    char line[80];
    if (!page || !shown.use[setting]) return top;
    wsprintfA(line, "In use until Windows restarts: %s", shown.use[setting]);
    return text(dc, left, top, right, line, RGB(0, 0, 0), draw);
}

void WkAudioLayout(HDC dc, int left, int top, int right, int bottom, int row, BOOL draw, WK_AUDIO_TEXT text)
{
    int gap = (row + 1) / 2, inner = left + gap, noteTop = top, width, i;
    const char *last = *result ? result : "Changes take effect when Windows restarts.";
    const char *note = shown.note;
    WkAudioHeights heights;
    WkAudioRows rows;
    if (!usable) return;
    memset(&heights, 0, sizeof(heights));
    memset(&rows, 0, sizeof(rows));
    if (page) {
        int start = top - gap / 2;
        heights.row = row;
        heights.box = row + 4;
        heights.radio = row + 2;
        heights.volumeUse = useLine(dc, inner, 0, right, WK_AUDIO_SETTING_VOLUME, FALSE, text);
        heights.mixerUse = useLine(dc, inner, 0, right, WK_AUDIO_SETTING_MIXER, FALSE, text);
        heights.qualityUse = useLine(dc, inner, 0, right - gap, WK_AUDIO_SETTING_QUALITY, FALSE, text);
        heights.note = text(dc, inner, 0, right - gap, QUALITY_NOTE, RGB(0, 0, 0), FALSE);
        heights.hint = text(dc, inner + WK_AUDIO_HINT_INDENT(row), 0, right - gap, hint, RGB(0, 0, 0), FALSE);
        if (*shown.note) top = text(dc, left, top, right, shown.note, RGB(0, 0, 0), FALSE) + gap;
        WkAudioPlaceRows(top, gap / 2, &heights, &rows);
        if (text(dc, left, rows.bottom + gap, right, last, RGB(0, 0, 0), FALSE) > bottom) {
            /* Every line at once on a 640x480 screen: the same, closer. */
            heights.box = row + 1;
            heights.radio = row;
            noteTop = start;
            top = text(dc, left, start, right, shown.note, RGB(0, 0, 0), FALSE);
            gap = 3;
            WkAudioPlaceRows(top, 0, &heights, &rows);
            if (text(dc, left, rows.bottom + gap, right, last, RGB(0, 0, 0), FALSE) > bottom) {
                /* Large fonts too: the state goes before the explanation. */
                heights.note = 0;
                WkAudioPlaceRows(top, 0, &heights, &rows);
                /* And a result before the reason why the page only reads, or
                 * that reason before the line that always stands there. */
                if (text(dc, left, rows.bottom + gap, right, last, RGB(0, 0, 0), FALSE) > bottom) {
                    if (*result) {
                        note = "";
                        WkAudioPlaceRows(start, 0, &heights, &rows);
                    } else last = "";
                }
            }
        }
        text(dc, left, noteTop, right, note, RGB(0, 0, 0), draw);
        useLine(dc, inner, rows.volumeUse, right, WK_AUDIO_SETTING_VOLUME, draw, text);
        useLine(dc, inner, rows.mixerUse, right, WK_AUDIO_SETTING_MIXER, draw, text);
        useLine(dc, inner, rows.qualityUse, right - (inner - left), WK_AUDIO_SETTING_QUALITY, draw, text);
        text(dc, inner + WK_AUDIO_HINT_INDENT(row), rows.hint, right - (inner - left), hint,
             shown.best ? RGB(0, 0, 0) : RGB(128, 128, 128), draw);
        text(dc, left, rows.bottom + gap, right, last, RGB(0, 0, 0), draw);
    }
    if (draw) return;
    width = right - inner - (inner - left);
    place(volumeBox, left, rows.volume, right - left, heights.box);
    place(mixerBox, left, rows.mixer, right - left, heights.box);
    place(qualityGroup, left, rows.group, right - left, rows.bottom - rows.group);
    place(qualityNote, inner, rows.note, width, heights.note);
    for (i = 0; i < QUALITIES; ++i) place(qualityRadio[i], inner, rows.radio[i], width, heights.radio);
}

void WkAudioApplyButton(int x, int y, int width, int height)
{
    if (usable) place(applyButton, x, y, width, height);
}

static BOOL ticked(HWND window)
{
    return api.send(window, BM_GETCHECK, 0, 0) == 1;
}

static void apply(HWND w)
{
    unsigned long values[WK_AUDIO_SETTINGS];
    char command[PATH_CAP + 80];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    if (!shown.apply || child) return;
    WkAudioWanted(&state, ticked(volumeBox), ticked(mixerBox), ticked(qualityRadio[2]) ? 2 : ticked(qualityRadio[1]), values);
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    if (!WkAudioCommand(command, sizeof(command), hostctl, values) ||
        !api.launch(hostctl, command, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &startup, &process)) {
        strcpy(result, "Could not obtain a result from HOSTCTL.EXE.");
        return;
    }
    CloseHandle(process.hThread);
    child = process.hProcess;
    started = GetTickCount();
    strcpy(result, "Running HOSTCTL.EXE...");
    state.running = 1;
    WkAudioShow(&state, &shown);
    /* A control that is disabled with the focus loses it, and the keyboard
     * with it: the window holds it until the run ends. */
    SetFocus(w);
    enable();
    if (!api.timer(w, RUN_TIMER, RUN_POLL_MS, NULL)) {
        /* No timer left: wait here. */
        api.wait(child, INFINITE);
        WkAudioTimer(w, RUN_TIMER);
    }
}

BOOL WkAudioTimer(HWND w, WPARAM id)
{
    DWORD code;
    if (id != RUN_TIMER) return FALSE;
    if (!child) return TRUE;
    if (api.wait(child, 0) == WAIT_TIMEOUT) {
        if (GetTickCount() - started < RUN_SLOW_MS || result[0] == 'H') return TRUE;
        strcpy(result, "HOSTCTL.EXE is still running. You can close Info; the change finishes on its own.");
        PostMessageA(w, WM_SIZE, 0, 0);
        return TRUE;
    }
    api.killTimer(w, RUN_TIMER);
    if (!api.exitCode(child, &code)) strcpy(result, "Could not obtain a result from HOSTCTL.EXE.");
    else if (code) wsprintfA(result, "HOSTCTL.EXE exit code %lu (refused or failed).", code);
    else strcpy(result, "Saved. Restart Windows to use the new settings.");
    CloseHandle(child);
    child = NULL;
    state.running = 0;
    WkAudioRefresh();
    if (GetFocus() == w) SetFocus(shown.apply ? applyButton : tabs[1]);
    PostMessageA(w, WM_SIZE, 0, 0);
    return TRUE;
}

BOOL WkAudioRunning(void)
{
    return child != NULL;
}

BOOL WkAudioCommandMessage(HWND w, int id)
{
    if (!usable || id < WK_AUDIO_FIRST || id > WK_AUDIO_TAB) return FALSE;
    if (id == WK_AUDIO_APPLY) apply(w);
    else if (id >= WK_AUDIO_SUMMARY && !child) {
        page = id == WK_AUDIO_TAB;
        api.send(tabs[0], BM_SETCHECK, !page, 0);
        api.send(tabs[1], BM_SETCHECK, page, 0);
        result[0] = 0;
    }
    return TRUE;
}

/* A run that is under way finishes on its own. */
void WkAudioDestroy(HWND w)
{
    if (!child) return;
    api.killTimer(w, RUN_TIMER);
    CloseHandle(child);
    child = NULL;
}
