/*
 * INFCONV.EXE: RDC INF Converter (design record 0111). With no
 * argument, the window of section 10; with arguments, the command-line
 * form of section 9 through the same core, no window, its text on the
 * parent's console where AttachConsole exists (Windows XP on) and
 * otherwise only in the /report file.
 *
 * One program for every system, NT 3.1 to Windows 10 (maintainers:
 * "Yes, add to iwl-inf (Recommended)"; record 0111, section 10). The
 * window is built from the controls Windows NT 3.1's user32.dll has
 * (static, edit, combo box, list box, button), in each system's dialog
 * font (DEFAULT_GUI_FONT where the system has it, otherwise the system
 * font), placed in units of that font's average character size so that
 * large fonts do not clip. The image carries a manifest (infconv.rc) that
 * selects the version 6 common controls, the visual styles of Windows XP
 * and later; earlier systems do not read it. The device list (record 0111,
 * rule S9) is the common controls' list view where comctl32.dll gives one,
 * and otherwise a list box of extended selection: the selected devices are
 * the chosen ones. comctl32.dll is loaded and called at run time only, so
 * the image imports nothing a system lacks. The shell's folder picker is
 * used where shell32.dll exports SHBrowseForFolderA (Windows 95 and NT 4.0
 * on); elsewhere the file dialog, where any file chosen in a folder picks
 * the folder.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <commdlg.h>
#include "wkrt.h"
#include "infconv_win.h"
#include "../../include/rdckver.h"
#include "../../include/wkdrvset.h"
#ifdef WK_DRIVER_SETUP
#include "../../gui/drvtext.h"
#endif

/* User-visible strings: drafts until the maintainers approve them
 * (AGENTS.md, "User-visible strings"). */
enum { S_TITLE, S_FOLDER, S_BROWSE, S_INF, S_ALL_INFS, S_TARGET, S_THIS, S_UNSUPPORTED,
       S_BITNESS, S_UNICODE, S_OUT, S_CONVERT, S_RESULT, S_MISSING, S_COPY, S_PICK_FOLDER,
       S_PICK_FILE, S_FILTER, S_NO_FOLDER, S_DONE0, S_DONE1, S_DONE2, S_DONE3, S_REPORT,
       S_NO_MEMORY, S_NO_CLIPBOARD, S_DEVICES, S_LIST, S_ALL, S_NONE, S_PRESENT, S_NO_DEVICE,
       S_FIND, S_LISTED, S_PRESENT_FOUND, S_PRESENT_NONE, S_NOT_LISTED, S_PREVIOUS,
       S_PREVIOUS_ONLY, S_COLUMN_DESCRIPTION, S_COLUMN_ID, S_COLUMN_INF, S_CHOSEN,
       S_PICK_OUT, S_PICK_OUT_FILE };
static const char *const text[] = {
    "RDC INF Converter",
    "Driver folder:",
    "Browse...",
    "INF:",
    "(all INFs in the folder)",
    "Target system:",
    "(this system) ",
    "(this system: not supported)",
    "Bitness:",
    "Keep Unicode text (Windows 2000 and later)",
    "Output folder:",
    "Convert",
    "What was done, and the warnings:",
    "Missing functions:",
    "Copy list",
    "Choose the driver folder.",
    "Pick any file in the driver folder",
    "All files (*.*)\0*.*\0",
    "Choose the driver folder first.",
    "Written. Every import is native or supplied by WinWDM by default.",
    "Written, with missing or not-checked functions (listed below).",
    "Nothing written.",
    "Written, with warnings.",
    "The full report is INFCONV.TXT in the output folder.",
    "Not enough memory.",
    "Could not put the list on the clipboard.",
    "Devices:",
    "List devices",
    "All",
    "None",
    "This computer's",
    "Choose at least one device, or press All.",
    "Find:",
    "Devices listed: %lu. The selected ones are converted.",
    "Devices found on this computer: %lu, selected.",
    "No listed device is on this computer; none is selected.",
    "No device is listed for this INF and target.",
    "Devices previously enumerated on this computer (may not be present now): %lu, selected.",
    "Devices listed: %lu, all selected. Some were enumerated on this computer before; This computer's selects them.",
    "Device",
    "Hardware ID",
    "INF",
    "Devices selected: %lu of %lu.",
    "Choose where the converted package goes. A new folder is made at Convert.",
    "Type the name of the output folder (a new folder is made at Convert)"
};

enum { ID_FOLDER = 100, ID_BROWSE, ID_INF, ID_TARGET, ID_ARCH, ID_UNICODE, ID_OUT,
       ID_CONVERT, ID_RESULT, ID_MISSING, ID_COPY, ID_LIST, ID_FIND, ID_ALL, ID_NONE,
       ID_PRESENT, ID_DEVICES, ID_DEVICE_NOTE, ID_CHOSEN, ID_BROWSE_OUT, ID_INSTALL };

/* The layout is written in pixels of the reference font, 8-point MS Sans
 * Serif at 96 dots per inch, whose average character is 6 by 13 pixels (the
 * dialog base units of Windows 95 and NT 4.0), and scaled by SX and SY to
 * the font the window uses: dialog units, in effect. */
#define BASE_X 6
#define BASE_Y 13
#define SX(n) (((n) * unit_x + BASE_X / 2) / BASE_X)
#define SY(n) (((n) * unit_y + BASE_Y / 2) / BASE_Y)
#define MARGIN SX(8)
#define MARGIN_Y SY(8)
#define LABEL SX(104)
#define ROW SY(26)
#define CONTROL SY(22)
#define TEXT_ROW SY(18)
#define DEVICE_BOX SY(112)
/* The height of the rows that do not grow: six rows of settings and
 * buttons, the Convert row, the two labels' rows and the margins. */
#define FIXED (MARGIN_Y + 6 * ROW + SY(2) + ROW + SY(20) + SY(2) + SY(20) + SY(2) + ROW + MARGIN_Y)

/* The list view of comctl32.dll (the Windows 95 SDK's commctrl.h, whose
 * structures every later comctl32.dll reads): the messages, styles and
 * structures used, declared here so that no newer header's layout is
 * taken. */
#define LVM_GETITEMCOUNT 0x1004
#define LVM_GETITEMA 0x1005
#define LVM_INSERTITEMA 0x1007
#define LVM_DELETEALLITEMS 0x1009
#define LVM_INSERTCOLUMNA 0x101B
#define LVM_SETITEMSTATE 0x102B
#define LVM_GETITEMSTATE 0x102C
#define LVM_SETITEMTEXTA 0x102E
#define LVM_SETEXTENDEDLISTVIEWSTYLE 0x1036
#define LVS_REPORT 0x0001
#define LVS_SHOWSELALWAYS 0x0008
#define LVS_NOSORTHEADER 0x8000
#define LVS_EX_FULLROWSELECT 0x0020
#define LVIF_TEXT 0x0001
#define LVIF_PARAM 0x0004
#define LVIF_STATE 0x0008
#define LVIS_SELECTED 0x0002
#define LVCF_WIDTH 0x0002
#define LVCF_TEXT 0x0004
#define LVN_ITEMCHANGED (0U - 101U)
#define ICC_LISTVIEW_CLASSES 0x00000001UL
typedef struct {
    UINT mask;
    int iItem, iSubItem;
    UINT state, stateMask;
    LPSTR pszText;
    int cchTextMax, iImage;
    LPARAM lParam;
} ListItem;
typedef struct {
    UINT mask;
    int fmt, cx;
    LPSTR pszText;
    int cchTextMax, iSubItem;
} ListColumn;
typedef struct {
    DWORD dwSize, dwICC;
} CommonInit;
/* LVN_ITEMCHANGED's NMLISTVIEW (Windows 95 SDK commctrl.h). */
typedef struct {
    NMHDR hdr;
    int iItem, iSubItem;
    UINT uNewState, uOldState, uChanged;
    POINT ptAction;
    LPARAM lParam;
} ListChange;
typedef BOOL (WINAPI *InitExFn)(const CommonInit *);
typedef void (WINAPI *InitFn)(void);

typedef struct {
    char *s;
    size_t n, cap;
    int failed;
} Text;

static HINSTANCE instance;
static HWND main_window, folder, browse, browse_out, inf, target, arch, unicode, out, convert, result,
    missing, copy, labels[9], list_button, find, all_button, none_button, present_button,
    devices, device_note, chosen_line;

/* S9: the devices the last listing gave (the core's /devices lines, cut
 * in place in listing), and which are chosen. Empty: no listing, every
 * device is converted. */
typedef struct {
    const char *inf, *id, *install, *description, *compatible, *models, *line;
    int chosen, shown;
} Device;
static char *listing;
static Device *device;
static unsigned long device_count;
static char last_default[MAX_PATH + 1];
/* out_picked: the output folder was chosen with its Browse button (kept
 * even when it equals the default; cleared when the field is emptied). */
static int out_picked;
static const char *running;
static int running_x64;
/* The window's font and its average character (pixels); list_view: the
 * device list is comctl32.dll's list view (kept loaded while the window
 * lives), not a list box; filling: the list is being filled, its
 * notifications are not the user's. */
static HGDIOBJ ui_font;
static int unit_x = BASE_X, unit_y = BASE_Y;
static int list_view, filling;
static HMODULE comctl;
/* How many devices are chosen: counted by show_devices and chosen_note,
 * kept by list_changed. */
static unsigned long chosen_total;

#ifdef WK_DRIVER_SETUP
/* Install... beside Convert (design record 0197), on the systems where Info
 * installs drivers; converted is the package it hands over. */
static HWND install;
static char converted[400];

static int can_install(void)
{
    return running && !running_x64 && (!strcmp(running, "nt31") || !strcmp(running, "nt35") || !strcmp(running, "nt351") ||
           !strcmp(running, "nt4"));
}

/* A choice that changed: what was converted is not what the window shows. */
static void converted_is(const char *path)
{
    typedef BOOL (WINAPI *EnableFn)(HWND, BOOL);
    EnableFn enable = (EnableFn)GetProcAddress(GetModuleHandleA("user32.dll"), "EnableWindow");
    strcpy(converted, path);
    if (install && enable)
        enable(install, *converted != 0);
}
#else
#define converted_is(path) ((void)0)
#endif

typedef BOOL (WINAPI *AttachFn)(DWORD);

static void add(Text *t, const char *s)
{
    size_t n = strlen(s), cap;
    char *p;
    if (t->failed)
        return;
    if (t->n + n + 1 > t->cap) {
        cap = t->cap ? t->cap * 2 : 4096;
        while (cap < t->n + n + 1)
            cap *= 2;
        p = malloc(cap);
        if (!p) {
            t->failed = 1;
            return;
        }
        if (t->n)
            memcpy(p, t->s, t->n);
        free(t->s);
        t->s = p;
        t->cap = cap;
    }
    memcpy(t->s + t->n, s, n + 1);
    t->n += n;
}

static void collect(void *arg, const char *s)
{
    add(arg, s);
}

/* The command-line form: the parent's console when AttachConsole exists
 * and succeeds, otherwise no console text at all. */
static void console(void *arg, const char *s)
{
    DWORD done;
    WriteFile((HANDLE)arg, s, (DWORD)strlen(s), &done, NULL);
}

static int command_line(void)
{
    const char *line = GetCommandLineA();
    int argc = WkSplitArgs(line, NULL, NULL), rc;
    char **argv = malloc((size_t)(argc + 1) * sizeof(char *) + strlen(line) + (size_t)argc + 1);
    AttachFn attach = (AttachFn)GetProcAddress(GetModuleHandleA("kernel32.dll"), "AttachConsole");
    HANDLE con = INVALID_HANDLE_VALUE;
    InfConvWin w;
    InfConvIO io;
    if (!argv)
        return 2;
    WkSplitArgs(line, argv, (char *)(argv + argc + 1));
    if (attach && attach(0xFFFFFFFFUL /* ATTACH_PARENT_PROCESS */))
        con = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          NULL, OPEN_EXISTING, 0, NULL);
    InfConvWinSetup(&w, &io, con != INVALID_HANDLE_VALUE ? console : NULL, (void *)con);
    if (con != INVALID_HANDLE_VALUE)
        console(con, "\r\n");
    rc = InfConvRun(argc, (const char *const *)argv, &io, NULL);
    InfConvWinClose(&w);
    if (con != INVALID_HANDLE_VALUE)
        CloseHandle(con);
    free(argv);
    return rc;
}

/* The system's dialog font: DEFAULT_GUI_FONT (Windows 95 and NT 4.0 on;
 * GetStockObject gives none for it on NT 3.x), otherwise the system font;
 * and its average character, from the font's text metrics. The metrics
 * calls are looked up at run time. */
typedef HDC (WINAPI *GetDcFn)(HWND);
typedef int (WINAPI *ReleaseDcFn)(HWND, HDC);
typedef HGDIOBJ (WINAPI *SelectFn)(HDC, HGDIOBJ);
typedef BOOL (WINAPI *MetricsFn)(HDC, TEXTMETRICA *);

static void choose_font(void)
{
    HMODULE user = GetModuleHandleA("user32.dll"), gdi = GetModuleHandleA("gdi32.dll");
    GetDcFn get_dc = user ? (GetDcFn)GetProcAddress(user, "GetDC") : NULL;
    ReleaseDcFn release_dc = user ? (ReleaseDcFn)GetProcAddress(user, "ReleaseDC") : NULL;
    SelectFn select = gdi ? (SelectFn)GetProcAddress(gdi, "SelectObject") : NULL;
    MetricsFn metrics = gdi ? (MetricsFn)GetProcAddress(gdi, "GetTextMetricsA") : NULL;
    TEXTMETRICA tm;
    HDC dc;
    HGDIOBJ old;
    ui_font = GetStockObject(DEFAULT_GUI_FONT);
    if (!ui_font)
        ui_font = GetStockObject(SYSTEM_FONT);
    if (!ui_font || !get_dc || !release_dc || !select || !metrics)
        return;
    dc = get_dc(NULL);
    if (!dc)
        return;
    old = select(dc, ui_font);
    if (metrics(dc, &tm) && tm.tmAveCharWidth > 0 && tm.tmHeight > 0) {
        unit_x = tm.tmAveCharWidth;
        unit_y = tm.tmHeight;
    }
    if (old)
        select(dc, old);
    release_dc(NULL, dc);
}

static HWND control(const char *cls, const char *caption, DWORD style, int id)
{
    HWND h = CreateWindowA(cls, caption, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10,
                           main_window, (HMENU)id, instance, NULL);
    if (h && ui_font)
        SendMessageA(h, WM_SETFONT, (WPARAM)ui_font, 0);
    return h;
}

/* The device list: comctl32.dll's list view in report form (columns of
 * description, hardware ID and INF) where comctl32.dll is there and makes
 * one, otherwise user32's list box. InitCommonControlsEx (comctl32 4.70 on)
 * or else InitCommonControls registers the class; both are looked up at
 * run time, and a list view that cannot be made falls back to the list
 * box. */
static HWND device_list(void)
{
    static const int heads[] = {S_COLUMN_DESCRIPTION, S_COLUMN_ID, S_COLUMN_INF};
    static const int widths[] = {190, 150, 70};
    HWND h = NULL;
    InitExFn init_ex;
    InitFn init;
    ListColumn c;
    int i;
    comctl = LoadLibraryA("comctl32.dll");
    if (comctl) {
        init_ex = (InitExFn)GetProcAddress(comctl, "InitCommonControlsEx");
        init = (InitFn)GetProcAddress(comctl, "InitCommonControls");
        if (init_ex) {
            CommonInit ci;
            ci.dwSize = sizeof(ci);
            ci.dwICC = ICC_LISTVIEW_CLASSES;
            if (!init_ex(&ci) && init)
                init();
        } else if (init) {
            init();
        }
        h = control("SysListView32", "", WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS |
                    LVS_NOSORTHEADER, ID_DEVICES);
    }
    if (h) {
        list_view = 1;
        SendMessageA(h, LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT);
        for (i = 0; i < 3; ++i) {
            memset(&c, 0, sizeof(c));
            c.mask = LVCF_TEXT | LVCF_WIDTH;
            c.cx = SX(widths[i]);
            c.pszText = (LPSTR)text[heads[i]];
            SendMessageA(h, LVM_INSERTCOLUMNA, (WPARAM)i, (LPARAM)&c);
        }
        return h;
    }
    if (comctl) {
        FreeLibrary(comctl);
        comctl = NULL;
    }
    return control("LISTBOX", "", WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_EXTENDEDSEL |
                   LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, ID_DEVICES);
}

/* scroll_x, scroll_y: how far the controls are scrolled left and up, when
 * the window is narrower or shorter than they need (large fonts on a small
 * screen). */
static int scroll_x, scroll_y, client_w, client_h;
/* The least width the rows need: the device buttons' row, the Unicode
 * box's text. */
#define LEAST_WIDTH SX(480)
typedef int (WINAPI *ScrollPosFn)(HWND, int, int, BOOL);
typedef BOOL (WINAPI *ScrollRangeFn)(HWND, int, int, int, BOOL);

static void place(HWND h, int x, int y, int w, int height)
{
    MoveWindow(h, x - scroll_x, y - scroll_y, w > 10 ? w : 10, height > 10 ? height : 10, TRUE);
}

/* One of the window's scroll bars (SB_HORZ, SB_VERT): range 0 hides it.
 * SetScrollRange and SetScrollPos are looked up at run time. */
static void scroll_bar(int bar, int range, int pos)
{
    HMODULE user = GetModuleHandleA("user32.dll");
    ScrollRangeFn set_range = user ? (ScrollRangeFn)GetProcAddress(user, "SetScrollRange") : NULL;
    ScrollPosFn set_pos = user ? (ScrollPosFn)GetProcAddress(user, "SetScrollPos") : NULL;
    if (set_range)
        set_range(main_window, bar, 0, range > 0 ? range : 0, TRUE);
    if (set_pos && range > 0)
        set_pos(main_window, bar, pos, TRUE);
}

static void layout(int width, int height)
{
    int field, y = MARGIN_Y, box, half, x, find_x, gap = SY(2), find_row, fixed, need;
    int least = SY(40) + 2 * CONTROL;
    /* The rows that do not grow, the device list and the two result boxes
     * at their least: when the window is shorter than that, the controls
     * are laid out at that height and the window scrolls. The device list
     * takes a third of what the fixed rows leave (between SY(40) and
     * DEVICE_BOX) and the two result boxes the rest, three fifths and two. */
    int list, shown_w = width, shown_h = height;
    client_w = width;
    client_h = height;
    if (width < LEAST_WIDTH) {
        if (scroll_x > LEAST_WIDTH - width)
            scroll_x = LEAST_WIDTH - width;
        scroll_bar(SB_HORZ, LEAST_WIDTH - width, scroll_x);
        width = LEAST_WIDTH;
    } else {
        scroll_x = 0;
        scroll_bar(SB_HORZ, 0, 0);
    }
    /* Showing or hiding a scroll bar resizes the client area, and the
     * WM_SIZE that follows has laid the window out again for its new size. */
    if (client_w != shown_w || client_h != shown_h)
        return;
    field = width - LABEL - 2 * MARGIN;
    /* Find and its field go on a row of their own when the row of device
     * buttons leaves them less than SX(60) of field. */
    find_row = MARGIN + LABEL + SX(300) + SX(36) + SX(60) > width - MARGIN;
    fixed = FIXED + (find_row ? ROW : 0);
    need = fixed + least;
    if (height < need) {
        if (scroll_y > need - height)
            scroll_y = need - height;
        scroll_bar(SB_VERT, need - height, scroll_y);
        height = need;
    } else {
        scroll_y = 0;
        scroll_bar(SB_VERT, 0, 0);
    }
    /* Showing or hiding the scroll bar resizes the client area, and the
     * WM_SIZE that follows has laid the window out again for its new size. */
    if (client_w != shown_w || client_h != shown_h)
        return;
    list = (height - fixed) / 3;
    if (list > DEVICE_BOX)
        list = DEVICE_BOX;
    if (list < SY(40))
        list = SY(40);
    place(labels[0], MARGIN, y + SY(3), LABEL, TEXT_ROW);
    place(folder, MARGIN + LABEL, y, field - SX(92), CONTROL);
    place(browse, width - MARGIN - SX(84), y, SX(84), CONTROL);
    y += ROW;
    place(labels[1], MARGIN, y + SY(3), LABEL, TEXT_ROW);
    place(inf, MARGIN + LABEL, y, field, SY(200));
    y += ROW;
    place(labels[2], MARGIN, y + SY(3), LABEL, TEXT_ROW);
    place(target, MARGIN + LABEL, y, field, SY(300));
    y += ROW;
    place(labels[3], MARGIN, y + SY(3), LABEL, TEXT_ROW);
    place(arch, MARGIN + LABEL, y, SX(80), SY(100));
    place(unicode, MARGIN + LABEL + SX(96), y, field - SX(96), CONTROL);
    y += ROW;
    place(labels[4], MARGIN, y + SY(3), LABEL, TEXT_ROW);
    place(out, MARGIN + LABEL, y, field - SX(92), CONTROL);
    place(browse_out, width - MARGIN - SX(84), y, SX(84), CONTROL);
    y += ROW;
    /* Devices: the buttons, then Find and its field on the same row, or on
     * the next. */
    x = MARGIN + LABEL;
    place(labels[7], MARGIN, y + SY(3), LABEL, TEXT_ROW);
    place(list_button, x, y, SX(88), CONTROL);
    place(all_button, x + SX(92), y, SX(44), CONTROL);
    place(none_button, x + SX(140), y, SX(44), CONTROL);
    place(present_button, x + SX(188), y, SX(104), CONTROL);
    if (find_row) {
        y += ROW;
        find_x = x;
    } else {
        find_x = x + SX(300);
    }
    place(labels[8], find_x, y + SY(3), SX(34), TEXT_ROW);
    place(find, find_x + SX(36), y, width - MARGIN - find_x - SX(36), CONTROL);
    y += ROW;
    place(devices, MARGIN + LABEL, y, field, list);
    y += list + gap;
    place(convert, MARGIN + LABEL, y, SX(90), CONTROL + gap);
#ifdef WK_DRIVER_SETUP
    if (install) {
        place(install, MARGIN + LABEL + SX(96), y, SX(90), CONTROL + gap);
        place(device_note, MARGIN + LABEL + SX(192), y + SY(4), field - SX(192), TEXT_ROW);
    } else
#endif
    place(device_note, MARGIN + LABEL + SX(96), y + SY(4), field - SX(96), TEXT_ROW);
    y += ROW;
    /* The count of selected devices on a row of its own, so that a long
     * note beside Convert never hides it. */
    place(chosen_line, MARGIN + LABEL, y, field, TEXT_ROW);
    y += SY(20) + gap;
    box = height - y - MARGIN_Y - SY(20) - ROW;
    if (box < 2 * CONTROL)
        box = 2 * CONTROL;
    half = box * 3 / 5;
    place(labels[5], MARGIN, y, width - 2 * MARGIN, TEXT_ROW);
    y += SY(20);
    place(result, MARGIN, y, width - 2 * MARGIN, half);
    y += half + gap;
    place(labels[6], MARGIN, y + SY(3), width - 2 * MARGIN - SX(100), TEXT_ROW);
    place(copy, width - MARGIN - SX(92), y, SX(92), CONTROL);
    y += ROW;
    place(missing, MARGIN, y, width - 2 * MARGIN, height - y - MARGIN_Y);
}

/* WM_VSCROLL and WM_HSCROLL: a line is a row (or SX(24)), a page the
 * window's height (or width); layout() keeps the position in range. */
static void scroll(int *at, int line, int page, int code, int thumb)
{
    int was = *at;
    switch (code) {
    case SB_LINEUP: *at -= line; break;
    case SB_LINEDOWN: *at += line; break;
    case SB_PAGEUP: *at -= page; break;
    case SB_PAGEDOWN: *at += page; break;
    case SB_THUMBPOSITION:
    case SB_THUMBTRACK: *at = thumb; break;
    default: return;
    }
    if (*at < 0)
        *at = 0;
    if (*at != was)
        layout(client_w, client_h);
}

static int selection(HWND combo)
{
    LRESULT i = SendMessageA(combo, CB_GETCURSEL, 0, 0);
    return i == CB_ERR ? 0 : (int)i;
}

static const char *target_id(void)
{
    int i = selection(target);
    return i == 0 ? running : InfConvTargets[i - 1].id;
}

static int ends_inf(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && !stricmp(name + n - 4, ".inf");
}

static void fill_infs(void)
{
    char path[MAX_PATH + 1];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    int n = GetWindowTextA(folder, path, MAX_PATH - 6);
    SendMessageA(inf, CB_RESETCONTENT, 0, 0);
    SendMessageA(inf, CB_ADDSTRING, 0, (LPARAM)text[S_ALL_INFS]);
    SendMessageA(inf, CB_SETCURSEL, 0, 0);
    if (n <= 0)
        return;
    if (path[n - 1] != '\\' && path[n - 1] != '/')
        path[n++] = '\\';
    strcpy(path + n, "*.inf");
    h = FindFirstFileA(path, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ends_inf(fd.cFileName))
            SendMessageA(inf, CB_ADDSTRING, 0, (LPARAM)fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* The default output folder of P8 (InfConvOutName): the first that does
 * not exist yet. */
static void default_out(char *dest, size_t cap)
{
    char given[MAX_PATH + 1], *full;
    const char *id = target_id();
    InfConvWin w;
    InfConvIO io;
    size_t n;
    unsigned long i;
    *dest = 0;
    if (!id || GetWindowTextA(folder, given, sizeof(given)) <= 0)
        return;
    InfConvWinSetup(&w, &io, NULL, NULL);
    full = io.absolute(io.context, given);
    if (!full)
        return;
    n = strlen(full);
    while (n > 3 && (full[n - 1] == '\\' || full[n - 1] == '/'))
        full[--n] = 0;
    for (i = 1; i < 1000; ++i) {
        if (!InfConvOutName(dest, cap, full, id, selection(arch) != 0, i) ||
            InfConvWinExists(dest) < 0) {
            *dest = 0;
            break;
        }
        if (InfConvWinExists(dest) == 0)
            break;
        *dest = 0;
    }
    free(full);
}

/* The output field follows the choices while it holds the default or nothing. */
static void update_out(void)
{
    char now[MAX_PATH + 1], fresh[MAX_PATH + 1];
    GetWindowTextA(out, now, sizeof(now));
    if (!*now)
        out_picked = 0;
    if ((*now && out_picked) || InfConvKeepOut(now, last_default))
        return;
    default_out(fresh, sizeof(fresh));
    strcpy(last_default, fresh);
    SetWindowTextA(out, fresh);
}

/* The file dialog, with the process's current folder put back after it on
 * success and on cancel: the dialog can change it, and a relative driver
 * folder is resolved against it at Convert. GetCurrentDirectoryA and
 * SetCurrentDirectoryA are looked up at run time. */
typedef DWORD (WINAPI *GetDirFn)(DWORD, LPSTR);
typedef BOOL (WINAPI *SetDirFn)(LPCSTR);

static BOOL open_file(OPENFILENAMEA *ofn)
{
    HMODULE kernel = GetModuleHandleA("kernel32.dll");
    GetDirFn get_dir = kernel ? (GetDirFn)GetProcAddress(kernel, "GetCurrentDirectoryA") : NULL;
    SetDirFn set_dir = kernel ? (SetDirFn)GetProcAddress(kernel, "SetCurrentDirectoryA") : NULL;
    char was[MAX_PATH + 1];
    DWORD n = get_dir ? get_dir(sizeof(was), was) : 0;
    BOOL ok = GetOpenFileNameA(ofn);
    if (n && n < sizeof(was) && set_dir)
        set_dir(was);
    return ok;
}

/* Browse for the driver folder (output 0) or the output folder (output
 * 1): the shell's folder picker where shell32.dll has it, else the file
 * dialog. For the driver folder any file picked names its folder; for the
 * output folder the file dialog's whole path is taken, so a name typed
 * there that does not exist yet is the new folder made at Convert. */
static void browse_folder(int output)
{
    typedef struct {
        HWND owner;
        void *root;
        LPSTR display;
        LPCSTR title;
        UINT flags;
        void *callback;
        LPARAM param;
        int image;
    } BrowseInfo;
    typedef struct {
        void *query, *addref;
        ULONG (WINAPI *release)(void *);
        void *alloc, *realloc;
        void (WINAPI *free)(void *, void *);
    } MallocVtbl;
    typedef struct { MallocVtbl *v; } ShellMalloc;
    typedef void *(WINAPI *BrowseFn)(BrowseInfo *);
    typedef BOOL (WINAPI *PathFn)(void *, LPSTR);
    typedef HRESULT (WINAPI *MallocFn)(ShellMalloc **);
    HMODULE shell = LoadLibraryA("shell32.dll");
    BrowseFn pick = shell ? (BrowseFn)GetProcAddress(shell, "SHBrowseForFolderA") : NULL;
    PathFn path = shell ? (PathFn)GetProcAddress(shell, "SHGetPathFromIDListA") : NULL;
    MallocFn get_malloc = shell ? (MallocFn)GetProcAddress(shell, "SHGetMalloc") : NULL;
    char name[MAX_PATH + 1], file[MAX_PATH + 1];
    BrowseInfo bi;
    ShellMalloc *m;
    OPENFILENAMEA ofn;
    void *list;
    if (pick && path) {
        memset(&bi, 0, sizeof(bi));
        bi.owner = main_window;
        bi.display = name;
        bi.title = text[output ? S_PICK_OUT : S_PICK_FOLDER];
        bi.flags = 1; /* BIF_RETURNONLYFSDIRS */
        list = pick(&bi);
        if (list) {
            if (path(list, file) && *file) {
                SetWindowTextA(output ? out : folder, file);
                out_picked |= output;
            }
            if (get_malloc && get_malloc(&m) == 0 && m) {
                m->v->free(m, list);
                m->v->release(m);
            }
        }
    } else {
        memset(&ofn, 0, sizeof(ofn));
        file[0] = 0;
#ifdef OPENFILENAME_SIZE_VERSION_400A
        ofn.lStructSize = OPENFILENAME_SIZE_VERSION_400A;
#else
        ofn.lStructSize = sizeof(ofn);
#endif
        ofn.hwndOwner = main_window;
        ofn.lpstrFilter = text[S_FILTER];
        ofn.nFilterIndex = 1;
        ofn.lpstrFile = file;
        ofn.nMaxFile = sizeof(file);
        ofn.lpstrTitle = text[output ? S_PICK_OUT_FILE : S_PICK_FILE];
        ofn.Flags = (output ? 0 : OFN_FILEMUSTEXIST) | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
        if (output) {
            /* Proposed: the current output folder's name, to keep or edit. */
            char now[MAX_PATH + 1], *base;
            GetWindowTextA(out, now, sizeof(now));
            base = strrchr(now, '\\');
            /* now and file are of one size: the copy fits. */
            strcpy(file, base ? base + 1 : now);
            /* The dialog opens in the folder that holds it. */
            if (base) {
                /* A root keeps its backslash: "X:" alone names the drive's
                 * current folder, and "" none (a path such as \name). */
                base[base == now || (base == now + 2 && now[1] == ':')] = 0;
                ofn.lpstrInitialDir = now;
            }
            if (open_file(&ofn) && *file) {
                SetWindowTextA(out, file);
                out_picked = 1;
            }
        } else if (open_file(&ofn) && ofn.nFileOffset > 0 && ofn.nFileOffset < sizeof(file)) {
            file[ofn.nFileOffset] = 0;
            if (ofn.nFileOffset > 3 && file[ofn.nFileOffset - 1] == '\\')
                file[ofn.nFileOffset - 1] = 0;
            SetWindowTextA(folder, file);
        }
    }
    if (shell)
        FreeLibrary(shell);
}

/* The arguments the window's choices give: program, folder, /os, /arch,
 * /inf; name holds the INF's name. Returns the count. */
static int choices(const char **argv, char *path, char *name)
{
    int argc = 0, i;
    argv[argc++] = "INFCONV";
    argv[argc++] = path;
    i = selection(target);
    if (i > 0) {
        argv[argc++] = "/os";
        argv[argc++] = InfConvTargets[i - 1].id;
    }
    if (i > 0 || selection(arch) != running_x64) {
        argv[argc++] = "/arch";
        argv[argc++] = selection(arch) ? "x64" : "x86";
    }
    i = selection(inf);
    if (i > 0 && SendMessageA(inf, CB_GETLBTEXTLEN, (WPARAM)i, 0) < (LRESULT)MAX_PATH &&
        SendMessageA(inf, CB_GETLBTEXT, (WPARAM)i, (LPARAM)name) != CB_ERR) {
        argv[argc++] = "/inf";
        argv[argc++] = name;
    }
    /* The listing and the conversion read [Strings] the same way only
     * when both are given the same /unicode. */
    if (SendMessageA(unicode, BM_GETCHECK, 0, 0) == BST_CHECKED)
        argv[argc++] = "/unicode";
    return argc;
}

static int contains(const char *text, const char *part)
{
    size_t n = strlen(part), i;
    if (!n)
        return 1;
    for (; *text; ++text) {
        for (i = 0; i < n && text[i] &&
             toupper((unsigned char)text[i]) == toupper((unsigned char)part[i]); ++i)
            ;
        if (i == n)
            return 1;
    }
    return 0;
}

/* The listing's note line: how many devices, or what was selected. */
/* The note after a listing or This computer's: what was found, then how
 * many of the listed devices are selected. */
static void device_status(int which, unsigned long n)
{
    char line[320];
    sprintf(line, text[which], n);
    SetWindowTextA(device_note, line);
    sprintf(line, text[S_CHOSEN], chosen_total, device_count);
    SetWindowTextA(chosen_line, line);
}

/* The list box shows the devices the Find text matches (description,
 * hardware ID, compatible IDs, install section, INF), each selected as
 * chosen. */
static void show_devices(void)
{
    char part[128], line[512];
    unsigned long i;
    LRESULT at;
    ListItem it;
    GetWindowTextA(find, part, sizeof(part));
    filling = 1;
    SendMessageA(devices, list_view ? LVM_DELETEALLITEMS : LB_RESETCONTENT, 0, 0);
    for (i = 0; i < device_count; ++i) {
        Device *d = &device[i];
        d->shown = contains(d->description, part) || contains(d->id, part) ||
                   contains(d->compatible, part) || contains(d->install, part) ||
                   contains(d->inf, part);
        if (!d->shown)
            continue;
        if (list_view) {
            /* A row: the description, then the ID and INF as its columns;
             * the device's index in lParam. */
            memset(&it, 0, sizeof(it));
            it.mask = LVIF_TEXT | LVIF_PARAM;
            it.iItem = 0x7fffffff;
            it.pszText = (LPSTR)d->description;
            it.lParam = (LPARAM)i;
            at = SendMessageA(devices, LVM_INSERTITEMA, 0, (LPARAM)&it);
            if (at < 0)
                break;
            it.iSubItem = 1;
            it.pszText = (LPSTR)d->id;
            SendMessageA(devices, LVM_SETITEMTEXTA, (WPARAM)at, (LPARAM)&it);
            it.iSubItem = 2;
            it.pszText = (LPSTR)d->inf;
            SendMessageA(devices, LVM_SETITEMTEXTA, (WPARAM)at, (LPARAM)&it);
            it.stateMask = LVIS_SELECTED;
            it.state = d->chosen ? LVIS_SELECTED : 0;
            SendMessageA(devices, LVM_SETITEMSTATE, (WPARAM)at, (LPARAM)&it);
            continue;
        }
        sprintf(line, "%.200s  -  %.160s  (%.100s)", d->description, d->id, d->inf);
        at = SendMessageA(devices, LB_ADDSTRING, 0, (LPARAM)line);
        if (at == LB_ERR || at == LB_ERRSPACE)
            break;
        SendMessageA(devices, LB_SETITEMDATA, (WPARAM)at, (LPARAM)i);
        SendMessageA(devices, LB_SETSEL, (WPARAM)d->chosen, (LPARAM)at);
    }
    filling = 0;
    for (chosen_total = 0, i = 0; i < device_count; ++i)
        chosen_total += device[i].chosen != 0;
}

/* The note after a change of the selection: how many are selected
 * (chosen_total, counted again by chosen_note and kept by list_changed). */

static void show_total(void)
{
    char line[160];
    converted_is("");
    sprintf(line, text[S_CHOSEN], chosen_total, device_count);
    SetWindowTextA(chosen_line, line);
    /* The note told of the last listing or This computer's; a change of
     * the selection makes it stale. */
    SetWindowTextA(device_note, "");
}

static void chosen_note(void)
{
    unsigned long i;
    chosen_total = 0;
    for (i = 0; i < device_count; ++i)
        chosen_total += device[i].chosen != 0;
    show_total();
}

/* After the user changes the selection: the shown devices take it. */
static void take_selection(void)
{
    LRESULT n, k, i;
    ListItem it;
    if (filling)
        return;
    n = SendMessageA(devices, list_view ? LVM_GETITEMCOUNT : LB_GETCOUNT, 0, 0);
    for (k = 0; k < n; ++k) {
        if (list_view) {
            memset(&it, 0, sizeof(it));
            it.mask = LVIF_PARAM;
            it.iItem = (int)k;
            if (!SendMessageA(devices, LVM_GETITEMA, 0, (LPARAM)&it))
                continue;
            i = it.lParam;
            if (i >= 0 && (unsigned long)i < device_count)
                device[i].chosen = (SendMessageA(devices, LVM_GETITEMSTATE, (WPARAM)k,
                                                 LVIS_SELECTED) & LVIS_SELECTED) != 0;
            continue;
        }
        i = SendMessageA(devices, LB_GETITEMDATA, (WPARAM)k, 0);
        if (i >= 0 && (unsigned long)i < device_count)
            device[i].chosen = SendMessageA(devices, LB_GETSEL, (WPARAM)k, 0) > 0;
    }
}

/* The list view's LVN_ITEMCHANGED: the one row's device takes its
 * selection, so that a click among thousands of rows costs no pass over
 * them all; a change of every row (iItem -1) is read whole. */
static void list_changed(const ListChange *c)
{
    LPARAM i = c->lParam;
    int was;
    if (!(c->uChanged & LVIF_STATE))
        return;
    if (c->iItem < 0) {
        take_selection();
        chosen_note();
        return;
    }
    if (i < 0 || (unsigned long)i >= device_count)
        return;
    was = device[i].chosen != 0;
    device[i].chosen = (c->uNewState & LVIS_SELECTED) != 0;
    if (device[i].chosen && !was)
        ++chosen_total;
    else if (!device[i].chosen && was)
        --chosen_total;
    show_total();
}

/* All or None: every shown device. */
static void choose_shown(int on)
{
    unsigned long i;
    for (i = 0; i < device_count; ++i)
        if (device[i].shown)
            device[i].chosen = on;
    show_devices();
    chosen_note();
}

static void forget_devices(void)
{
    converted_is("");
    free(listing);
    free(device);
    listing = NULL;
    device = NULL;
    device_count = 0;
    if (devices) {
        filling = 1;
        SendMessageA(devices, list_view ? LVM_DELETEALLITEMS : LB_RESETCONTENT, 0, 0);
        filling = 0;
        SetWindowTextA(device_note, "");
        SetWindowTextA(chosen_line, "");
    }
}

/* The hardware IDs of this computer's devices: the instances under
 * HKLM\Enum on 95, 98 and Me (HardwareID a REG_SZ, IDs separated by
 * commas) or HKLM\SYSTEM\CurrentControlSet\Enum on NT (a REG_MULTI_SZ,
 * which ends at its first empty string), three levels down (bus, device,
 * instance). An instance key can outlive its hardware, so each match is
 * checked with the configuration manager's CM_Locate_DevNodeA, which finds
 * only a device that is there (cfgmgr32.dll, 98 and 2000 on; the flag 0 is
 * CM_LOCATE_DEVNODE_NORMAL). A match it does not find, or any match where
 * that call is missing, is only "previously enumerated". Every call is
 * looked up at run time. */
typedef LONG (WINAPI *RegOpenFn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *RegEnumFn)(HKEY, DWORD, LPSTR, DWORD);
typedef LONG (WINAPI *RegQueryFn)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *RegCloseFn)(HKEY);
typedef DWORD (WINAPI *LocateFn)(DWORD *, char *, ULONG);

typedef struct {
    RegOpenFn open;
    RegEnumFn enumerate;
    RegQueryFn query;
    RegCloseFn close;
    LocateFn locate;
    /* found: 2 there now (the configuration manager found it), 1 in the
     * registry only. */
    int *found;
    char path[3 * 260 + 4];
} Registry;

static void match_id(Registry *g, const char *id)
{
    unsigned long i;
    DWORD node;
    int how = -1;
    for (i = 0; *id && i < device_count; ++i) {
        if (!*device[i].id || stricmp(device[i].id, id))
            continue;
        if (how < 0)
            how = g->locate && g->locate(&node, g->path, 0) == 0 ? 2 : 1;
        if (how > g->found[i])
            g->found[i] = how;
    }
}

static void match_ids(Registry *g, HKEY key)
{
    char data[4096], *p, *end, *stop;
    DWORD type, size = sizeof(data) - 2;
    if (g->query(key, "HardwareID", NULL, &type, (LPBYTE)data, &size) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_MULTI_SZ) || size > sizeof(data) - 2)
        return;
    data[size] = 0;
    data[size + 1] = 0;
    stop = data + size;
    if (type == REG_SZ) {
        for (p = data; p < stop && *p; p = end + 1) {
            end = p;
            while (*end && *end != ',')
                ++end;
            if (!*end) {
                match_id(g, p);
                break;
            }
            *end = 0;
            match_id(g, p);
        }
        return;
    }
    for (p = data; p < stop && *p; p += strlen(p) + 1)
        match_id(g, p);
}

static void walk(Registry *g, HKEY key, int depth)
{
    char name[260];
    DWORD i;
    HKEY child;
    size_t at;
    if (depth == 3) {
        match_ids(g, key);
        return;
    }
    at = strlen(g->path);
    for (i = 0; g->enumerate(key, i, name, sizeof(name)) == ERROR_SUCCESS; ++i) {
        name[sizeof(name) - 1] = 0;
        if (g->open(key, name, 0, KEY_READ, &child) != ERROR_SUCCESS)
            continue;
        if (at)
            g->path[at] = '\\';
        strcpy(g->path + at + (at != 0), name);
        walk(g, child, depth + 1);
        g->path[at] = 0;
        g->close(child);
    }
}

/* Fills found (one per listed device). Returns 0 when nothing was read. */
static int find_present(int *found)
{
    HMODULE advapi = LoadLibraryA("advapi32.dll"), cm = LoadLibraryA("cfgmgr32.dll");
    Registry g;
    HKEY root;
    int ok = 0;
    memset(&g, 0, sizeof(g));
    g.found = found;
    if (!advapi)
        goto done;
    g.open = (RegOpenFn)GetProcAddress(advapi, "RegOpenKeyExA");
    g.enumerate = (RegEnumFn)GetProcAddress(advapi, "RegEnumKeyA");
    g.query = (RegQueryFn)GetProcAddress(advapi, "RegQueryValueExA");
    g.close = (RegCloseFn)GetProcAddress(advapi, "RegCloseKey");
    g.locate = cm ? (LocateFn)GetProcAddress(cm, "CM_Locate_DevNodeA") : NULL;
    if (!g.open || !g.enumerate || !g.query || !g.close)
        goto done;
    if (g.open(HKEY_LOCAL_MACHINE, (GetVersion() & 0x80000000UL) ? "Enum" :
               "SYSTEM\\CurrentControlSet\\Enum", 0, KEY_READ, &root) == ERROR_SUCCESS) {
        walk(&g, root, 0);
        g.close(root);
        ok = 1;
    }
done:
    if (cm)
        FreeLibrary(cm);
    if (advapi)
        FreeLibrary(advapi);
    return ok;
}

/* "This computer's": the listed devices there now are chosen; failing
 * those, with explicit (the button) the previously enumerated ones; failing
 * both, with explicit, none (never every row). Returns the number found;
 * *registry_only says which kind they were. */
static unsigned long choose_present(int explicit, int *registry_only)
{
    int *found = device_count ? malloc(device_count * sizeof(int)) : NULL;
    unsigned long i, now = 0, before = 0;
    *registry_only = 0;
    if (!found)
        return 0;
    memset(found, 0, device_count * sizeof(int));
    if (find_present(found)) {
        for (i = 0; i < device_count; ++i) {
            now += found[i] == 2;
            before += found[i] == 1;
        }
    }
    if (now) {
        for (i = 0; i < device_count; ++i)
            device[i].chosen = found[i] == 2;
    } else if (before && explicit) {
        for (i = 0; i < device_count; ++i)
            device[i].chosen = found[i] == 1;
        *registry_only = 1;
    } else if (before) {
        *registry_only = 1;
    } else if (explicit) {
        for (i = 0; i < device_count; ++i)
            device[i].chosen = 0;
    }
    free(found);
    return now ? now : before;
}

/* List devices: the core's /devices for the window's choices. Each line
 * is INF, hardware ID, install section, description and compatible IDs,
 * separated by tabs. Every device starts chosen; for this system, the
 * devices this computer has are chosen when any is listed. */
static void list_devices(void)
{
    char path[MAX_PATH + 1], name[MAX_PATH + 1], *p, *eol, *fields[7];
    const char *argv[12];
    int argc, rc, k, registry_only;
    unsigned long lines = 0, present;
    Text t = {0};
    InfConvWin w;
    InfConvIO io;
    HCURSOR old;
    forget_devices();
    if (GetWindowTextA(folder, path, sizeof(path)) <= 0) {
        MessageBoxA(main_window, text[S_NO_FOLDER], text[S_TITLE], MB_OK | MB_ICONINFORMATION);
        return;
    }
    argc = choices(argv, path, name);
    argv[argc++] = "/devices";
    argv[argc] = NULL;
    old = SetCursor(LoadCursorA(NULL, IDC_WAIT));
    InfConvWinSetup(&w, &io, collect, &t);
    rc = InfConvRun(argc, argv, &io, NULL);
    InfConvWinClose(&w);
    SetCursor(old);
    if (t.failed) {
        free(t.s);
        SetWindowTextA(device_note, text[S_NO_MEMORY]);
        return;
    }
    if (rc != 0 || !t.s) {
        SetWindowTextA(result, t.s ? t.s : "");
        free(t.s);
        SetWindowTextA(device_note, text[S_NOT_LISTED]);
        return;
    }
    for (p = t.s; *p; ++p)
        lines += *p == '\n';
    device = lines ? malloc(lines * sizeof(*device)) : NULL;
    if (lines && !device) {
        free(t.s);
        SetWindowTextA(device_note, text[S_NO_MEMORY]);
        return;
    }
    if (device)
        memset(device, 0, lines * sizeof(*device));
    listing = t.s;
    for (p = listing; *p && device_count < lines; p = eol + 1) {
        eol = strchr(p, '\n');
        if (!eol)
            break;
        *eol = 0;
        if (eol > p && eol[-1] == '\r')
            eol[-1] = 0;
        for (k = 0; k < 7; ++k) {
            fields[k] = p;
            while (*p && *p != '\t')
                ++p;
            if (*p && k == 6)
                break;
            if (*p)
                *p++ = 0;
        }
        /* Every row has exactly seven fields (the core prints no tab inside
         * one) and its key: INF, models section and a line number. */
        for (k = 0; fields[6][k] >= '0' && fields[6][k] <= '9'; ++k)
            ;
        if (*p || !*fields[0] || !*fields[5] || !k || fields[6][k]) {
            forget_devices();
            SetWindowTextA(device_note, text[S_NOT_LISTED]);
            return;
        }
        device[device_count].models = fields[5];
        device[device_count].line = fields[6];
        device[device_count].inf = fields[0];
        device[device_count].id = fields[1];
        device[device_count].install = fields[2];
        device[device_count].description = fields[3];
        device[device_count].compatible = fields[4];
        device[device_count].chosen = 1;
        ++device_count;
    }
    if (!device_count) {
        forget_devices();
        SetWindowTextA(device_note, text[S_NOT_LISTED]);
        return;
    }
    present = selection(target) == 0 ? choose_present(0, &registry_only) : 0;
    show_devices();
    device_status(present && !registry_only ? S_PRESENT_FOUND :
                  present ? S_PREVIOUS_ONLY : S_LISTED,
                  present && !registry_only ? present : device_count);
}

static void run_conversion(void)
{
    char path[MAX_PATH + 1], dest[MAX_PATH + 1], name[MAX_PATH + 1];
    const char **argv;
    char **chosen_ids = NULL;
    int argc, rc;
    unsigned long i, chosen = 0;
    Text t = {0};
    char *list = NULL;
    InfConvWin w;
    InfConvIO io;
    HCURSOR old;
    if (GetWindowTextA(folder, path, sizeof(path)) <= 0) {
        MessageBoxA(main_window, text[S_NO_FOLDER], text[S_TITLE], MB_OK | MB_ICONINFORMATION);
        return;
    }
    for (i = 0; i < device_count; ++i)
        chosen += device[i].chosen != 0;
    if (device_count && !chosen) {
        MessageBoxA(main_window, text[S_NO_DEVICE], text[S_TITLE], MB_OK | MB_ICONINFORMATION);
        return;
    }
    /* All rows chosen converts the INF whole, unless a row is a model line
     * the INF has commented out: only its /model key enables it (S10). */
    if (chosen == device_count) {
        size_t mark = strlen(INFCONV_COMMENTED_ROW);
        for (i = 0; i < device_count; ++i) {
            size_t n = strlen(device[i].description);
            if (n >= mark && !strcmp(device[i].description + n - mark, INFCONV_COMMENTED_ROW))
                break;
        }
        if (i == device_count)
            chosen = 0;
    }
    argv = malloc((16 + chosen) * sizeof(*argv));
    chosen_ids = chosen ? malloc(chosen * sizeof(*chosen_ids)) : NULL;
    if (!argv || (chosen && !chosen_ids)) {
        free(argv);
        free(chosen_ids);
        MessageBoxA(main_window, text[S_NO_MEMORY], text[S_TITLE], MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    argc = choices(argv, path, name);
    converted_is("");
#ifdef WK_DRIVER_SETUP
    if (install)
        argv[argc++] = "/plan";
#endif
    if (GetWindowTextA(out, dest, sizeof(dest)) > 0) {
        argv[argc++] = "/out";
        argv[argc++] = dest;
    }
    /* Each chosen row by its own key, /model:INF|models section|line, so
     * that exactly the rows shown selected are kept (rule S9). */
    for (i = 0, chosen = 0; chosen_ids && i < device_count; ++i) {
        Device *d = &device[i];
        size_t n;
        if (!d->chosen)
            continue;
        n = strlen(d->inf) + strlen(d->models) + strlen(d->line) + 10;
        chosen_ids[chosen] = malloc(n);
        if (!chosen_ids[chosen])
            break;
        sprintf(chosen_ids[chosen], "/model:%s|%s|%s", d->inf, d->models, d->line);
        argv[argc++] = chosen_ids[chosen++];
    }
    argv[argc] = NULL;
    if (chosen_ids && i < device_count) {
        for (i = 0; i < chosen; ++i)
            free(chosen_ids[i]);
        free(chosen_ids);
        free(argv);
        MessageBoxA(main_window, text[S_NO_MEMORY], text[S_TITLE], MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    old = SetCursor(LoadCursorA(NULL, IDC_WAIT));
    InfConvWinSetup(&w, &io, collect, &t);
    rc = InfConvRun(argc, argv, &io, &list);
    InfConvWinClose(&w);
    SetCursor(old);
    for (i = 0; i < chosen; ++i)
        free(chosen_ids[i]);
    free(chosen_ids);
    free(argv);
    {
        Text shown = {0};
        add(&shown, rc == 0 ? text[S_DONE0] : rc == 1 ? text[S_DONE1] :
                    rc == 3 ? text[S_DONE3] : text[S_DONE2]);
        add(&shown, "\r\n");
        if (rc != 2) {
            add(&shown, text[S_REPORT]);
            add(&shown, "\r\n");
        }
        add(&shown, "\r\n");
        if (t.s)
            add(&shown, t.s);
        SetWindowTextA(result, shown.failed ? text[S_NO_MEMORY] : shown.s ? shown.s : "");
        free(shown.s);
    }
    SetWindowTextA(missing, list ? list : "");
    InfConvFree(list);
    free(t.s);
    update_out();
#ifdef WK_DRIVER_SETUP
    if (install && rc != 2 && target_id() && !strcmp(target_id(), running) && !selection(arch))
        converted_is(w.folder);
#endif
}

#ifdef WK_DRIVER_SETUP
/* Info of the RDC WinWDM that is installed takes the package from here: its
 * page asks, installs and tells the result. */
static void install_converted(void)
{
    typedef BOOL (WINAPI *LaunchFn)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                                    LPSTARTUPINFOA, LPPROCESS_INFORMATION);
    LaunchFn launch = (LaunchFn)GetProcAddress(GetModuleHandleA("kernel32.dll"), "CreateProcessA");
    char program[MAX_PATH + 24], line[MAX_PATH + 460];
    UINT n = GetWindowsDirectoryA(program, MAX_PATH);
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    if (!*converted || !n || n >= MAX_PATH)
        return;
    strcpy(program + n, program[n - 1] == '\\' ? "WINWDM\\INFO.EXE" : "\\WINWDM\\INFO.EXE");
    /* Info holds a path of the system's length, and names below it. */
    if (strlen(converted) + 32 > MAX_PATH) {
        MessageBoxA(main_window, WKT_CONVERTER_PATH, text[S_TITLE], MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (InfConvWinExists(program) != 1) {
        MessageBoxA(main_window, WKT_CONVERTER_NO_KIT, text[S_TITLE], MB_OK | MB_ICONINFORMATION);
        return;
    }
    sprintf(line, "\"%s\" /install \"%s\"", program, converted);
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    if (!launch || !launch(program, line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
        MessageBoxA(main_window, WKT_CONVERTER_NO_START, text[S_TITLE], MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}
#endif

static void copy_list(void)
{
    int n = GetWindowTextLengthA(missing);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, (DWORD)n + 1);
    char *p;
    int ok = 0;
    if (g && (p = GlobalLock(g)) != NULL) {
        GetWindowTextA(missing, p, n + 1);
        p[n] = 0;
        GlobalUnlock(g);
        if (OpenClipboard(main_window)) {
            if (EmptyClipboard() && SetClipboardData(CF_TEXT, g))
                ok = 1;
            CloseClipboard();
        }
    }
    if (!ok) {
        if (g)
            GlobalFree(g);
        MessageBoxA(main_window, text[S_NO_CLIPBOARD], text[S_TITLE], MB_OK | MB_ICONEXCLAMATION);
    }
}

static void create_controls(void)
{
    static const int label_text[9] = {S_FOLDER, S_INF, S_TARGET, S_BITNESS, S_OUT, S_RESULT,
                                      S_MISSING, S_DEVICES, S_FIND};
    char item[160];
    unsigned long build;
    InfConvWin w;
    InfConvIO io;
    size_t i;
    const DWORD view = ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL |
                       WS_VSCROLL | WS_HSCROLL | WS_BORDER | WS_TABSTOP;
    InfConvWinSetup(&w, &io, NULL, NULL);
    running = InfConvWinSystem(&w, &running_x64, &build);
    for (i = 0; i < 9; ++i)
        labels[i] = control("STATIC", text[label_text[i]], SS_LEFT, -1);
    folder = control("EDIT", "", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, ID_FOLDER);
    browse = control("BUTTON", text[S_BROWSE], WS_TABSTOP | BS_PUSHBUTTON, ID_BROWSE);
    inf = control("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, ID_INF);
    target = control("COMBOBOX", "", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, ID_TARGET);
    arch = control("COMBOBOX", "", WS_TABSTOP | CBS_DROPDOWNLIST, ID_ARCH);
    unicode = control("BUTTON", text[S_UNICODE], WS_TABSTOP | BS_AUTOCHECKBOX, ID_UNICODE);
    out = control("EDIT", "", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, ID_OUT);
    browse_out = control("BUTTON", text[S_BROWSE], WS_TABSTOP | BS_PUSHBUTTON, ID_BROWSE_OUT);
    list_button = control("BUTTON", text[S_LIST], WS_TABSTOP | BS_PUSHBUTTON, ID_LIST);
    all_button = control("BUTTON", text[S_ALL], WS_TABSTOP | BS_PUSHBUTTON, ID_ALL);
    none_button = control("BUTTON", text[S_NONE], WS_TABSTOP | BS_PUSHBUTTON, ID_NONE);
    present_button = control("BUTTON", text[S_PRESENT], WS_TABSTOP | BS_PUSHBUTTON, ID_PRESENT);
    find = control("EDIT", "", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, ID_FIND);
    devices = device_list();
    /* SS_LEFTNOWORDWRAP: a long note is cut at the edge, not wrapped out
     * of its one row. */
    device_note = control("STATIC", "", SS_LEFTNOWORDWRAP, ID_DEVICE_NOTE);
    chosen_line = control("STATIC", "", SS_LEFTNOWORDWRAP, ID_CHOSEN);
    convert = control("BUTTON", text[S_CONVERT], WS_TABSTOP | BS_DEFPUSHBUTTON, ID_CONVERT);
#ifdef WK_DRIVER_SETUP
    if (can_install()) {
        install = control("BUTTON", WKT_CONVERTER_BUTTON, WS_TABSTOP | BS_PUSHBUTTON, ID_INSTALL);
        converted_is("");
    }
#endif
    result = control("EDIT", "", view, ID_RESULT);
    copy = control("BUTTON", text[S_COPY], WS_TABSTOP | BS_PUSHBUTTON, ID_COPY);
    missing = control("EDIT", "", view, ID_MISSING);
    strcpy(item, running ? text[S_THIS] : text[S_UNSUPPORTED]);
    for (i = 0; running && i < InfConvTargetCount; ++i)
        if (!strcmp(InfConvTargets[i].id, running))
            strcat(item, InfConvTargets[i].name);
    if (running)
        strcat(item, running_x64 ? " x64" : " x86");
    SendMessageA(target, CB_ADDSTRING, 0, (LPARAM)item);
    for (i = 0; i < InfConvTargetCount; ++i) {
        sprintf(item, "%s (%s)", InfConvTargets[i].name, InfConvTargets[i].id);
        SendMessageA(target, CB_ADDSTRING, 0, (LPARAM)item);
    }
    SendMessageA(target, CB_SETCURSEL, 0, 0);
    SendMessageA(arch, CB_ADDSTRING, 0, (LPARAM)"x86");
    SendMessageA(arch, CB_ADDSTRING, 0, (LPARAM)"x64");
    SendMessageA(arch, CB_SETCURSEL, (WPARAM)running_x64, 0);
    fill_infs();
}

/* The list view's custom draw (NM_CUSTOMDRAW, comctl32 4.70 on; the
 * NMLVCUSTOMDRAW of the Internet Explorer 3 SDK's commctrl.h, up to its
 * text colours). LVS_SHOWSELALWAYS keeps a selection shown when the list
 * has not the focus, but in a pale grey that the visual styles make hard
 * to see; so a selected row of an unfocused list is drawn in the
 * highlight colours, as when it has the focus. */
#define NM_CUSTOMDRAW_CODE (0U - 12U)
#define CDDS_PREPAINT 0x00000001UL
#define CDDS_ITEMPREPAINT 0x00010001UL
#define CDRF_DODEFAULT 0x00000000L
#define CDRF_NEWFONT 0x00000002L
#define CDRF_NOTIFYITEMDRAW 0x00000020L
#define CDIS_SELECTED 0x0001
typedef struct {
    NMHDR hdr;
    DWORD dwDrawStage;
    HDC hdc;
    RECT rc;
    DWORD dwItemSpec;
    UINT uItemState;
    LPARAM lItemlParam;
    COLORREF clrText, clrTextBk;
} ListDraw;
typedef HWND (WINAPI *GetFocusFn)(void);
typedef DWORD (WINAPI *SysColorFn)(int);

static LRESULT list_draw(ListDraw *d)
{
    HMODULE user = GetModuleHandleA("user32.dll");
    GetFocusFn get_focus = user ? (GetFocusFn)GetProcAddress(user, "GetFocus") : NULL;
    SysColorFn sys_color = user ? (SysColorFn)GetProcAddress(user, "GetSysColor") : NULL;
    if (d->dwDrawStage == CDDS_PREPAINT)
        return CDRF_NOTIFYITEMDRAW;
    if (d->dwDrawStage != CDDS_ITEMPREPAINT || !get_focus || !sys_color || get_focus() == devices)
        return CDRF_DODEFAULT;
    if (SendMessageA(devices, LVM_GETITEMSTATE, (WPARAM)d->dwItemSpec, LVIS_SELECTED) & LVIS_SELECTED) {
        d->uItemState &= ~CDIS_SELECTED;
        d->clrText = (COLORREF)sys_color(COLOR_HIGHLIGHTTEXT);
        d->clrTextBk = (COLORREF)sys_color(COLOR_HIGHLIGHT);
        return CDRF_NEWFONT;
    }
    return CDRF_DODEFAULT;
}

/* The dialog face's brush: GetSysColorBrush (Windows 95 and NT 4.0 on),
 * otherwise one solid brush of GetSysColor(COLOR_BTNFACE) made once and
 * kept for the window's life; every call is looked up at run time. */
typedef HBRUSH (WINAPI *SysBrushFn)(int);
typedef HBRUSH (WINAPI *SolidFn)(COLORREF);
typedef int (WINAPI *BkModeFn)(HDC, int);
typedef COLORREF (WINAPI *BkColorFn)(HDC, COLORREF);

static HBRUSH face_brush(void)
{
    static HBRUSH made;
    HMODULE user = GetModuleHandleA("user32.dll"), gdi = GetModuleHandleA("gdi32.dll");
    SysBrushFn sys_brush = user ? (SysBrushFn)GetProcAddress(user, "GetSysColorBrush") : NULL;
    SysColorFn sys_color = user ? (SysColorFn)GetProcAddress(user, "GetSysColor") : NULL;
    SolidFn solid = gdi ? (SolidFn)GetProcAddress(gdi, "CreateSolidBrush") : NULL;
    HBRUSH b = sys_brush ? sys_brush(COLOR_BTNFACE) : NULL;
    if (b)
        return b;
    if (!made && sys_color && solid)
        made = solid((COLORREF)sys_color(COLOR_BTNFACE));
    return made;
}

/* The text of a control on the face: drawn on the face's colour. */
static void face_text(HDC dc)
{
    HMODULE user = GetModuleHandleA("user32.dll"), gdi = GetModuleHandleA("gdi32.dll");
    SysColorFn sys_color = user ? (SysColorFn)GetProcAddress(user, "GetSysColor") : NULL;
    BkModeFn mode = gdi ? (BkModeFn)GetProcAddress(gdi, "SetBkMode") : NULL;
    BkColorFn color = gdi ? (BkColorFn)GetProcAddress(gdi, "SetBkColor") : NULL;
    if (sys_color && color)
        color(dc, (COLORREF)sys_color(COLOR_BTNFACE));
    if (mode)
        mode(dc, TRANSPARENT);
}

static LRESULT CALLBACK window_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        main_window = h;
        create_controls();
        return 0;
    case WM_SIZE:
        layout(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_VSCROLL:
        if (!lp)
            scroll(&scroll_y, ROW, client_h, LOWORD(wp), (short)HIWORD(wp));
        return 0;
    case WM_HSCROLL:
        /* A scroll bar control sends these too (lp its window); only the
         * window's own bars (lp 0) scroll the layout. */
        if (!lp)
            scroll(&scroll_x, SX(24), client_w, LOWORD(wp), (short)HIWORD(wp));
        return 0;
    case WM_CTLCOLORBTN:
        /* The check box asks with WM_CTLCOLORBTN on some systems and
         * WM_CTLCOLORSTATIC on others; the push buttons are left alone. */
        if ((HWND)lp != unicode)
            break;
        /* fall through */
    case WM_CTLCOLORSTATIC:
        /* Labels, notes and the check box on the dialog face; the
         * read-only edit boxes keep their own colours. */
        if ((HWND)lp != result && (HWND)lp != missing) {
            HBRUSH face = face_brush();
            if (face) {
                face_text((HDC)wp);
                return (LRESULT)face;
            }
        }
        break;
    case WM_NOTIFY:
        /* The list view's selection changed (LVN_ITEMCHANGED). */
        if (lp && ((NMHDR *)lp)->idFrom == ID_DEVICES && ((NMHDR *)lp)->code == LVN_ITEMCHANGED &&
            !filling)
            list_changed((const ListChange *)lp);
        if (lp && ((NMHDR *)lp)->idFrom == ID_DEVICES && ((NMHDR *)lp)->code == NM_CUSTOMDRAW_CODE)
            return list_draw((ListDraw *)lp);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_FOLDER:
            if (HIWORD(wp) == EN_CHANGE) {
                forget_devices();
                fill_infs();
                update_out();
            }
            return 0;
        case ID_TARGET:
        case ID_ARCH:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                layout(client_w, client_h);
                forget_devices();
                update_out();
            }
            return 0;
        case ID_INF:
            if (HIWORD(wp) == CBN_SELCHANGE)
                forget_devices();
            return 0;
        case ID_UNICODE:
            if (HIWORD(wp) == BN_CLICKED)
                forget_devices();
            return 0;
        case ID_LIST:
            list_devices();
            return 0;
        case ID_FIND:
            if (HIWORD(wp) == EN_CHANGE)
                show_devices();
            return 0;
        case ID_DEVICES:
            if (HIWORD(wp) == LBN_SELCHANGE && !filling) {
                take_selection();
                chosen_note();
            }
            return 0;
        case ID_ALL:
        case ID_NONE:
            choose_shown(LOWORD(wp) == ID_ALL);
            return 0;
        case ID_PRESENT:
            if (device_count) {
                int registry_only;
                unsigned long found = choose_present(1, &registry_only);
                show_devices();
                device_status(!found ? S_PRESENT_NONE : registry_only ? S_PREVIOUS : S_PRESENT_FOUND,
                              found);
            }
            return 0;
        case ID_BROWSE:
        case ID_BROWSE_OUT:
            browse_folder(LOWORD(wp) == ID_BROWSE_OUT);
            return 0;
        case ID_CONVERT:
        case IDOK:
            run_conversion();
            return 0;
#ifdef WK_DRIVER_SETUP
        case ID_INSTALL:
            install_converted();
            return 0;
#endif
        case ID_COPY:
            copy_list();
            return 0;
        }
        break;
    case WM_DESTROY:
        /* comctl32.dll is not freed: it stays loaded until the process
         * ends, after its list view is gone. */
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE self, HINSTANCE previous, LPSTR tail, int show)
{
    WNDCLASSA wc;
    MSG msg;
    HWND h;
    (void)previous;
    while (*tail == ' ' || *tail == '\t')
        ++tail;
    if (*tail)
        return command_line();
    instance = self;
    choose_font();
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = window_proc;
    wc.hInstance = self;
    /* The program's own icon (infconv.rc, icon 1), the system's where the
     * resource cannot be loaded. */
    wc.hIcon = LoadIconA(self, MAKEINTRESOURCEA(1));
    if (!wc.hIcon)
        wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "RdcInfConv";
    {
        /* Where RegisterClassExA and LoadImageA exist (Windows 95 and NT 4.0
         * on), the class also gets the 16 by 16 image for the title bar and
         * the taskbar; both are looked up at run time. */
        typedef ATOM (WINAPI *RegisterExFn)(const WNDCLASSEXA *);
        typedef HANDLE (WINAPI *LoadImageFn)(HINSTANCE, LPCSTR, UINT, int, int, UINT);
        HMODULE user = GetModuleHandleA("user32.dll");
        RegisterExFn register_ex = user ? (RegisterExFn)GetProcAddress(user, "RegisterClassExA") : NULL;
        LoadImageFn load_image = user ? (LoadImageFn)GetProcAddress(user, "LoadImageA") : NULL;
        WNDCLASSEXA wx;
        ATOM done = 0;
        if (register_ex && load_image) {
            memset(&wx, 0, sizeof(wx));
            wx.cbSize = sizeof(wx);
            wx.lpfnWndProc = wc.lpfnWndProc;
            wx.hInstance = wc.hInstance;
            wx.hIcon = wc.hIcon;
            wx.hIconSm = (HICON)load_image(self, MAKEINTRESOURCEA(1), IMAGE_ICON, 16, 16, 0);
            wx.hCursor = wc.hCursor;
            wx.hbrBackground = wc.hbrBackground;
            wx.lpszClassName = wc.lpszClassName;
            done = register_ex(&wx);
        }
        if (!done && !RegisterClassA(&wc))
            return 2;
    }
    {
        /* The first window: 640 by 640, or the work area (the screen less the
         * taskbar) where that is smaller, centred in it. SPI_GETWORKAREA is
         * Windows 95's and NT 4.0's; where it fails, the screen's size from
         * GetSystemMetrics (SM_CXSCREEN, SM_CYSCREEN). The calls are looked up
         * at run time. */
        typedef BOOL (WINAPI *SpiFn)(UINT, UINT, PVOID, UINT);
        typedef HWND (WINAPI *FocusFn)(HWND);
        typedef int (WINAPI *MetricFn)(int);
        HMODULE user = GetModuleHandleA("user32.dll");
        SpiFn spi = user ? (SpiFn)GetProcAddress(user, "SystemParametersInfoA") : NULL;
        FocusFn focus = user ? (FocusFn)GetProcAddress(user, "SetFocus") : NULL;
        MetricFn metric = user ? (MetricFn)GetProcAddress(user, "GetSystemMetrics") : NULL;
        int known = 0;
        RECT area;
        /* 640 by 640 in the reference font, scaled to the window's. */
        int x = CW_USEDEFAULT, y = CW_USEDEFAULT, w = SX(640), high = SY(640);
        if (spi && spi(48 /* SPI_GETWORKAREA */, 0, &area, 0) &&
            area.right > area.left && area.bottom > area.top)
            known = 1;
        if (!known && metric) {
            area.left = area.top = 0;
            area.right = metric(0 /* SM_CXSCREEN */);
            area.bottom = metric(1 /* SM_CYSCREEN */);
            known = area.right > 0 && area.bottom > 0;
        }
        if (known) {
            if (w > area.right - area.left)
                w = area.right - area.left;
            if (high > area.bottom - area.top)
                high = area.bottom - area.top;
            x = area.left + (area.right - area.left - w) / 2;
            y = area.top + (area.bottom - area.top - high) / 2;
        }
        h = CreateWindowA("RdcInfConv", WK_KIT_CAPTION("RDC INF Converter"),
                          WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VSCROLL | WS_HSCROLL,
                          x, y, w, high, NULL, NULL, self, NULL);
        if (!h)
            return 2;
        ShowWindow(h, show);
        UpdateWindow(h);
        /* The driver folder field takes the keyboard first. */
        if (focus && folder)
            focus(folder);
    }
    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageA(h, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return (int)msg.wParam;
}
