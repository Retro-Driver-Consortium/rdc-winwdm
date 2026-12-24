/* Host test of the WDM audio pages' windows: Info's gui/audiowin.c over
 * qa/audiowin_fake, and the rows that Setup shares with it
 * (gui/audiorows.h; design records 0170, section 14, and 0181, section 10).
 * A change of page hides the page's controls, and no control or line lies
 * over another or over the footer on a 640x480 screen.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../gui/audiowin.c"

#define CHECK(x) do { if (!(x)) { printf("FAIL %s (line %d, row %d)\n", name, __LINE__, row); failed = 1; } } while (0)

typedef struct { int left, top, right, bottom, visible, id; const char *label; } Box;

static const char *name = "";
static int failed, row = 16, average;
static Box windows[16], texts[16];
static char said[16][128];
static int windowCount, textCount;
static HWND focus;
static int runnerThere = 1;
static int keyThere, keyWritable, driverAnswers;
static WK_AUDIO_POLICY policy;

HMODULE GetModuleHandleA(LPCSTR n) { (void)n; return &windows; }
LONG RegOpenKeyExA(HKEY f, LPCSTR p, DWORD z, DWORD rights, HKEY *key)
{
    (void)f; (void)p; (void)z;
    *key = &keyThere;
    return keyThere && (rights == KEY_QUERY_VALUE || keyWritable) ? ERROR_SUCCESS : 5;
}
LONG RegQueryValueExA(HKEY k, LPCSTR n, LPDWORD z, LPDWORD t, BYTE *d, LPDWORD b)
{
    (void)k; (void)n; (void)z; (void)t; (void)d; (void)b;
    return 2;
}
LONG RegCloseKey(HKEY k) { (void)k; return 0; }
DWORD GetFileAttributesA(LPCSTR p) { (void)p; return runnerThere ? 0 : (DWORD)-1; }
HANDLE CreateFileA(LPCSTR p, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES q, DWORD h, DWORD f, HANDLE l)
{
    (void)p; (void)a; (void)s; (void)q; (void)h; (void)f; (void)l;
    return driverAnswers ? &policy : INVALID_HANDLE_VALUE;
}
BOOL DeviceIoControl(HANDLE f, DWORD c, LPVOID i, DWORD ib, LPVOID out, DWORD ob, LPDWORD got, LPVOID l)
{
    (void)f; (void)c; (void)i; (void)ib; (void)l;
    memcpy(out, &policy, ob);
    *got = ob;
    return TRUE;
}
BOOL CloseHandle(HANDLE h) { (void)h; return TRUE; }
DWORD GetTickCount(void) { return 0; }
BOOL PostMessageA(HWND w, UINT m, WPARAM a, LPARAM b) { (void)w; (void)m; (void)a; (void)b; return TRUE; }
BOOL WkNtHost(void) { return TRUE; }
/* The Drivers tab of drvwin.c, as on a system without it. */
BOOL WkDriversThere(void) { return FALSE; }
int WkDriversPage(void) { return 0; }
void WkDriversTab(int x, int y, int width, int height) { (void)x; (void)y; (void)width; (void)height; }
/* As Windows does it: a control that is disabled gives up the focus. */
BOOL EnableWindow(HWND w, BOOL on) { if (!on && focus == w) focus = NULL; return TRUE; }
HWND SetFocus(HWND w) { HWND was = focus; focus = w; return was; }
HWND GetFocus(void) { return focus; }
BOOL SetWindowTextA(HWND w, LPCSTR t) { ((Box *)w)->label = t; return TRUE; }

HWND CreateWindowA(LPCSTR kind, LPCSTR text, DWORD style, int x, int y, int width, int height, HWND parent, HMENU id,
                   HINSTANCE instance, LPVOID context)
{
    Box *box = &windows[windowCount++];
    static char labels[16][96];
    (void)kind; (void)x; (void)y; (void)width; (void)height; (void)parent; (void)instance; (void)context;
    memset(box, 0, sizeof(*box));
    box->id = (int)(intptr_t)id;
    box->label = strcpy(labels[windowCount - 1], text);
    box->visible = (style & WS_VISIBLE) != 0;
    return box;
}

BOOL MoveWindow(HWND w, int x, int y, int width, int height, BOOL repaint)
{
    Box *box = w;
    CHECK(repaint);
    box->left = x; box->top = y; box->right = x + width; box->bottom = y + height;
    return TRUE;
}

BOOL ShowWindow(HWND w, int how) { ((Box *)w)->visible = how != SW_HIDE; return TRUE; }

static LRESULT send(HWND w, UINT m, WPARAM a, LPARAM b) { (void)w; (void)m; (void)a; (void)b; return 0; }
static DWORD profile(LPCSTR s, LPCSTR k, LPCSTR d, LPSTR out, DWORD cap, LPCSTR f)
{
    (void)s; (void)k; (void)d; (void)cap; (void)f;
    strcpy(out, "wdmwave.dll");
    return 11;
}
static DWORD modulePath(HMODULE m, LPSTR out, DWORD cap) { (void)m; (void)cap; strcpy(out, "C:\\W\\INFO.EXE"); return 13; }
static void never(void) { CHECK(0); }
static BOOL launch(LPCSTR a, LPSTR b, LPSECURITY_ATTRIBUTES c, LPSECURITY_ATTRIBUTES d, BOOL e, DWORD f, LPVOID g, LPCSTR h,
                   LPSTARTUPINFOA i, LPPROCESS_INFORMATION out)
{
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i;
    out->hProcess = out->hThread = &policy;
    return TRUE;
}
static DWORD ended(HANDLE h, DWORD ms) { (void)h; (void)ms; return 0; }
static BOOL exitCode(HANDLE h, LPDWORD code) { (void)h; *code = 0; return TRUE; }
static UINT_PTR timer(HWND w, UINT_PTR id, UINT ms, TIMERPROC f) { (void)w; (void)ms; (void)f; return id; }
static BOOL killTimer(HWND w, UINT_PTR id) { (void)w; (void)id; return TRUE; }

FARPROC GetProcAddress(HMODULE module, LPCSTR n)
{
    (void)module;
    return !strcmp(n, "SendMessageA") ? (FARPROC)send : !strcmp(n, "GetPrivateProfileStringA") ? (FARPROC)profile :
           !strcmp(n, "GetModuleFileNameA") ? (FARPROC)modulePath :
           !strcmp(n, "CreateProcessA") ? (FARPROC)launch : !strcmp(n, "WaitForSingleObject") ? (FARPROC)ended :
           !strcmp(n, "GetExitCodeProcess") ? (FARPROC)exitCode : !strcmp(n, "SetTimer") ? (FARPROC)timer :
           !strcmp(n, "KillTimer") ? (FARPROC)killTimer : never;
}

/* Word wrapping as DrawText does it, every character as wide as the widest
 * average seen of the system font; one more line of pixels, as gui.c adds. */
static int measure(HDC dc, int left, int top, int right, const char *text, COLORREF color, BOOL draw)
{
    int room = (right - left) / average, used = 0, lines = 1;
    const char *p = text;
    (void)dc; (void)color;
    if (!*text) return top;
    while (*p) {
        int word = (int)strcspn(p, " ");
        if (used && used + 1 + word > room) { ++lines; used = word; }
        else used += (used ? 1 : 0) + word;
        p += word;
        while (*p == ' ') ++p;
    }
    if (draw) {
        Box *box = &texts[textCount];
        strcpy(said[textCount++], text);
        box->left = left; box->right = right; box->top = top; box->bottom = top + lines * row + 1;
    }
    return top + lines * row + 1;
}

static int apart(const Box *a, const Box *b)
{
    return a->right <= b->left || b->right <= a->left || a->bottom <= b->top || b->bottom <= a->top;
}

static void fits(int left, int right, int footer)
{
    const Box *all[32], *group = qualityGroup, *note = qualityNote;
    int count = 0, want = 0, hintLines = 0, i, j;
    for (i = 0; i < windowCount; ++i)
        if (windows[i].visible && &windows[i] != group && windows[i].id != WK_AUDIO_APPLY) all[count++] = &windows[i];
    for (i = 0; i < textCount; ++i) all[count++] = &texts[i];
    for (i = 0; i < count; ++i) {
        CHECK(all[i]->left >= left && all[i]->right <= right && all[i]->bottom <= footer && all[i]->bottom > all[i]->top);
        for (j = 0; j < i; ++j) CHECK(apart(all[i], all[j]));
        /* In the group box or clear of it. */
        CHECK(apart(all[i], group) || (all[i]->left > group->left && all[i]->right < group->right &&
                                       all[i]->top >= group->top + row + row / 2 && all[i]->bottom < group->bottom));
    }
    CHECK(group->bottom <= footer);
    /* One line for each button's words, right of its circle, and the last
     * one's hint below it and above anything else. */
    for (i = 0; row == 16 && i < windowCount; ++i)
        if (windows[i].id != WK_AUDIO_APPLY && &windows[i] != note)
            CHECK(windows[i].left + row + 2 + average * ((int)strlen(windows[i].label) - (strchr(windows[i].label, '&') != NULL)) <=
                  windows[i].right);
    for (i = 0; i < textCount; ++i)
        if (!strcmp(said[i], hint) && ++hintLines) CHECK(texts[i].top == ((Box *)qualityRadio[2])->bottom && texts[i].bottom - texts[i].top == row + 1);
    CHECK(hintLines == 1);
    /* Every line there is to show is painted; one gives way to large
     * fonts, and never a result. */
    if (*result) CHECK(textCount && !strcmp(said[textCount - 1], result) && texts[textCount - 1].top >= group->bottom);
    for (i = 0; i < windowCount; ++i) CHECK(windows[i].visible || &windows[i] == note);
    for (i = 0; i < WK_AUDIO_SETTINGS; ++i) want += shown.use[i] != NULL;
    want += (*shown.note != 0) + 2;
    CHECK(textCount == want || (row > 16 && !note->visible && textCount == want - 1));
    /* The explanation gives way only to large fonts or, when the right to
     * write went during a run, to the reason and the result together. */
    CHECK(note->visible || ((row > 16 || (*result && *shown.note)) &&
                            (shown.use[0] || shown.use[1] || shown.use[2])));
    if (!note->visible && textCount == want) {
        int lowest = 0;
        for (i = 0; i < textCount; ++i) if (texts[i].bottom > lowest) lowest = texts[i].bottom;
        CHECK(measure(NULL, group->left + (row + 1) / 2, lowest, group->right - (row + 1) / 2, QUALITY_NOTE, 0, FALSE) > footer);
    }
}

/* Info's window as gui.c makes it on a 640x480 screen, down to the tabs. */
static void layoutPage(void)
{
    int width = average * 80 < 616 ? average * 80 : 616, height = row * 25 < 480 - 20 - 24 ? row * 25 : 480 - 20 - 24;
    int gap = (row + 1) / 2, button = row + 10, left = width / 5 + row, right = width - row;
    int footer = height - button - gap * 2 - 2, top = row + row * 3 / 2 + 1 + gap;
    textCount = 0;
    top = WkAudioTabs(left, top, button, average * 12, FALSE) + gap;
    WkAudioLayout(NULL, left, top, right, footer, row, FALSE, measure);
    CHECK(textCount == 0);
    WkAudioApplyButton(right - 1, footer + 2, 1, 1);
    CHECK(WkAudioTabs(left, top - gap - button, button, average * 12, TRUE) + gap == top);
    WkAudioLayout(NULL, left, top, right, footer, row, TRUE, measure);
    if (WkAudioPageShown()) fits(left, right, footer);
}

/* Every control but the tabs in one state. */
static int shownOnPage(int visible)
{
    int i, ok = 1;
    for (i = 0; i < windowCount; ++i) {
        int tab = windows[i].id == WK_AUDIO_SUMMARY || windows[i].id == WK_AUDIO_TAB;
        if (windows[i].visible != (tab ? 1 : visible)) ok = 0;
    }
    return ok;
}

static void pages(void)
{
    name = "pages";
    keyThere = keyWritable = 1;
    WkAudioRefresh();
    CHECK(windowCount == 10);
    WkAudioCommandMessage(NULL, WK_AUDIO_SUMMARY);
    layoutPage();
    CHECK(shownOnPage(0) && !textCount);
    WkAudioCommandMessage(NULL, WK_AUDIO_TAB);
    layoutPage();
    CHECK(shownOnPage(1) && textCount);
    WkAudioCommandMessage(NULL, WK_AUDIO_SUMMARY);
    layoutPage();
    CHECK(shownOnPage(0) && !textCount);
}

static void rooms(void)
{
    int state, lines;
    name = "rooms";
    WkAudioCommandMessage(NULL, WK_AUDIO_TAB);
    for (state = 0; state < 128; ++state) {
        keyThere = (state & 15) != 15;
        runnerThere = !(state & 32);
        keyWritable = !(state & 1);
        driverAnswers = !(state & 2);
        policy.Version = WK_AUDIO_POLICY_VERSION;
        policy.VolumeControl = policy.SoftwareMixer = !(state & 4);
        if (state & 16) policy.SoftwareMixer = 2;
        if (state & 64) policy.SoftwareMixer = 1;
        policy.Quality = (state & 4) != 0;
        policy.BestAllowed = !(state & 8);
        WkAudioRefresh();
        for (lines = 0; lines < 4; ++lines) {
            strcpy(result, lines == 0 ? "" : lines == 1 ? "Saved. Restart Windows to use the new settings." :
                   lines == 2 ? "HOSTCTL.EXE exit code 4294967295 (refused or failed)." :
                   "HOSTCTL.EXE is still running. You can close Info; the change finishes on its own.");
            layoutPage();
        }
    }
    result[0] = 0;
    runnerThere = 1;
}

/* The keyboard works after Apply, and another program keeps the focus. */
static void applied(void)
{
    Box window;
    name = "applied";
    keyThere = keyWritable = 1;
    WkAudioRefresh();
    focus = applyButton;
    WkAudioCommandMessage(&window, WK_AUDIO_APPLY);
    CHECK(WkAudioRunning() && focus == &window);
    WkAudioTimer(&window, RUN_TIMER);
    CHECK(!WkAudioRunning() && focus == applyButton && !strncmp(result, "Saved.", 6));
    focus = applyButton;
    WkAudioCommandMessage(&window, WK_AUDIO_APPLY);
    focus = NULL;
    WkAudioTimer(&window, RUN_TIMER);
    CHECK(!focus);
    focus = applyButton;
    WkAudioRefresh();
    WkAudioCommandMessage(&window, WK_AUDIO_APPLY);
    runnerThere = 0;
    WkAudioTimer(&window, RUN_TIMER);
    CHECK(focus == tabs[1]);
    runnerThere = 1;
    result[0] = 0;
}

/* The label's words up to the bracket and the rest. */
static void hints(void)
{
    char button[20];
    name = "hints";
    CHECK(!strcmp(WkAudioHint("Be&st: more (some)", button, sizeof(button)), "(some)") && !strcmp(button, "Be&st: more"));
    CHECK(!*WkAudioHint("&Good", button, sizeof(button)) && !strcmp(button, "&Good"));
    CHECK(!strcmp(WkAudioHint("Longer than the button (some)", button, 8), "(some)") && !strcmp(button, "Longer"));
    CHECK(*hint == '(' && !strchr(((Box *)qualityRadio[2])->label, '('));
}

/* Setup's page: the rows as gui.c asks for them. */
static void setup(void)
{
    WkAudioHeights h;
    WkAudioRows r;
    int gap = (row + 1) / 2, footer = 480 - 20 - 24 - (row + 10) - gap * 2 - 2, pad = WkAudioSetupPad(row, 1), i;
    int width = average * 80 < 616 ? average * 80 : 616, left = width / 5 + row, right = width - row, top;
    name = "setup";
    CHECK(WkAudioSetupPad(row, 0) == row);
    /* As gui.c's layout(): the heading, the page's first text, the rows and
     * the text below them. */
    top = pad + row * 3 / 2 + 1 + pad;
    top = measure(NULL, left, top, right, "Choose how programs play sound through WDM audio drivers.", 0, FALSE);
    WkAudioSetupHeights(row, measure(NULL, left + gap, 0, right - gap, QUALITY_NOTE, 0, FALSE),
                        measure(NULL, left + gap + WK_AUDIO_HINT_INDENT(row), 0, right - gap, hint, 0, FALSE), &h);
    WkAudioPlaceRows(top + pad, gap, &h, &r);
    CHECK(r.mixer >= r.volume + h.box && r.group >= r.mixer + h.box);
    CHECK(r.note >= r.group + row + row / 2 && r.radio[0] >= r.note + h.note);
    for (i = 1; i < WK_AUDIO_QUALITIES; ++i) CHECK(r.radio[i] >= r.radio[i - 1] + h.radio);
    CHECK(h.hint == row + 1 && r.hint == r.radio[WK_AUDIO_QUALITIES - 1] + h.radio && r.bottom > r.hint + h.hint);
    CHECK(measure(NULL, left, r.bottom + pad, right, "The audio settings are used from the next start of Windows.", 0, FALSE) <= footer);
}

int main(void)
{
    if (!WkAudioCreate(NULL, NULL) || !usable) { puts("FAIL create"); return 1; }
    /* The system font that both programs draw with is a bitmap font of two
     * heights: VGASYS.FON's 16 and, with large fonts, 8514SYS.FON's 20. */
    for (row = 16; row <= 20; row += 4) {
        average = row == 16 ? 7 : 9;
        pages();
        rooms();
        applied();
        hints();
        setup();
    }
    if (!failed) puts("The audio pages' windows passed");
    return failed;
}
