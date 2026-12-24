/* Info's list of the drivers that use the kit on NT 3.1 to 4.0 and Windows
 * 95: the reads of hosted.c over Windows, and its window (design record
 * 0170, section 13). Nothing here writes to the registry or to a driver.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "kit.h"
#include <winioctl.h>
#include <string.h>
#include "hosted.h"
#include "hostedwin.h"
#ifdef WK_DRIVER_SETUP
#include "drvwin.h"
#endif

#ifndef HKEY_DYN_DATA
#define HKEY_DYN_DATA ((HKEY)0x80000006UL)
#endif
/* HOSTCTL level's request: text the host already keeps, FILE_ANY_ACCESS. */
#define HOST_LEVELS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x909, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define LEVELS_CAP 65536UL
#define LIST_TIMER 2
#define SLICE_MS 40UL

/* Names that Info's fixed import list does not hold (record 0170, section 6). */
static struct {
    LONG (WINAPI *enumKey)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR, LPDWORD, PFILETIME);
    UINT (WINAPI *windows)(LPSTR, UINT);
    DWORD (WINAPI *profile)(LPCSTR, LPCSTR, LPCSTR, LPSTR, DWORD, LPCSTR);
    UINT_PTR (WINAPI *timer)(HWND, UINT_PTR, UINT, TIMERPROC);
    BOOL (WINAPI *killTimer)(HWND, UINT_PTR);
} api;

static HWND edit;
static WkHosted list;
static WkHostedOps ops;
static char *text, *levels;
static BOOL reading;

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
    LOAD("ADVAPI32.DLL", enumKey, "RegEnumKeyExA");
    LOAD("KERNEL32.DLL", windows, "GetWindowsDirectoryA");
    LOAD("KERNEL32.DLL", profile, "GetPrivateProfileStringA");
    LOAD("USER32.DLL", timer, "SetTimer");
    LOAD("USER32.DLL", killTimer, "KillTimer");
#undef LOAD
    return TRUE;
}

static int openKey(void *context, int root, void *parent, const char *name, void **key)
{
    HKEY from = parent ? (HKEY)parent : root == WK_HOSTED_DYNAMIC ? HKEY_DYN_DATA : HKEY_LOCAL_MACHINE, opened;
    LONG result = RegOpenKeyExA(from, name, 0, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, &opened);
    (void)context;
    if (result == ERROR_SUCCESS) {
        *key = opened;
        return WK_HOSTED_FOUND;
    }
    return result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND ? WK_HOSTED_NONE : WK_HOSTED_ERROR;
}

static int subkey(void *context, void *key, unsigned long index, char *name, unsigned long capacity)
{
    DWORD bytes = capacity;
    LONG result = api.enumKey((HKEY)key, index, name, &bytes, NULL, NULL, NULL, NULL);
    (void)context;
    return result == ERROR_SUCCESS ? WK_HOSTED_FOUND :
           result == ERROR_NO_MORE_ITEMS ? WK_HOSTED_NONE : WK_HOSTED_ERROR;
}

static int value(void *context, void *key, const char *name, unsigned long *type,
                 void *data, unsigned long *bytes)
{
    LONG result = RegQueryValueExA((HKEY)key, name, NULL, type, (BYTE *)data, bytes);
    (void)context;
    return result == ERROR_SUCCESS ? WK_HOSTED_FOUND :
           result == ERROR_FILE_NOT_FOUND ? WK_HOSTED_NONE : WK_HOSTED_ERROR;
}

static void closeKey(void *context, void *key)
{
    (void)context;
    RegCloseKey((HKEY)key);
}

static int fileSeen(void *context, const char *path)
{
    DWORD error;
    (void)context;
    if (GetFileAttributesA(path) != (DWORD)-1) return WK_HOSTED_FOUND;
    error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? WK_HOSTED_NONE : WK_HOSTED_ERROR;
}

static int setting(void *context, const char *name, char *out, unsigned capacity)
{
    static const char absent[] = "\001";
    (void)context;
    api.profile("WINWDM", name, absent, out, capacity, "SYSTEM.INI");
    return strcmp(out, absent) != 0;
}

/* The levels the running host told its images. It is one read of text the
 * host has at hand; no driver is asked. */
static void askHost(void)
{
    HANDLE host;
    DWORD got = 0;
    ops.running = 0;
    ops.levels = "";
    if (!levels) return;
    host = CreateFileA("\\\\.\\WDMHOST", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (host == INVALID_HANDLE_VALUE) return;
    ops.running = 1;
    if (DeviceIoControl(host, HOST_LEVELS, NULL, 0, levels, LEVELS_CAP - 1, &got, NULL) && got < LEVELS_CAP) {
        levels[got] = 0;
        ops.levels = levels;
    }
    CloseHandle(host);
}

static void show(HWND w)
{
    WkHostedRender(&list, text, WK_HOSTED_TEXT);
    SetWindowTextA(edit, text);
    api.killTimer(w, LIST_TIMER);
    reading = FALSE;
#ifdef WK_DRIVER_SETUP
    WkDriversList();
#endif
}

#ifdef WK_DRIVER_SETUP
BOOL WkHostedReading(void)
{
    return reading;
}

const WkHosted *WkHostedList(void)
{
    return &list;
}
#endif

void WkHostedRefresh(HWND w)
{
    if (!text) return;
    WkHostedEnd(&list);
    if (ops.nt) askHost();
    WkHostedBegin(&list, &ops);
    SetWindowTextA(edit, "Reading the driver list...");
    reading = TRUE;
    if (!api.timer(w, LIST_TIMER, 10, NULL)) {
        /* No timer left: read it all now. */
        while (WkHostedStep(&list)) {}
        show(w);
    }
}

/* A slice of the walk, so that the window answers while a machine with many
 * device keys is read. */
BOOL WkHostedTimer(HWND w, WPARAM id)
{
    DWORD start;
    if (id != LIST_TIMER) return FALSE;
    if (!reading) return TRUE;
    start = GetTickCount();
    do {
        if (!WkHostedStep(&list)) {
            show(w);
            break;
        }
    } while (GetTickCount() - start < SLICE_MS);
    return TRUE;
}

BOOL WkHostedCreate(HWND w, HINSTANCE instance, int id)
{
    UINT length;
    edit = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL | WS_HSCROLL |
                         ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                         0, 0, 0, 0, w, (HMENU)id, instance, NULL);
    if (!edit) return FALSE;
    PostMessageA(edit, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), FALSE);
    PostMessageA(edit, EM_LIMITTEXT, WK_HOSTED_TEXT, 0);
    if (!resolve()) {
        SetWindowTextA(edit, "The driver list is not available on this system.");
        return TRUE;
    }
    ops.nt = WkNtHost();
    ops.open = openKey; ops.subkey = subkey; ops.value = value;
    ops.close = closeKey; ops.file = fileSeen; ops.setting = setting;
    ops.levels = "";
    length = api.windows(ops.windows, sizeof(ops.windows));
    if (!length || length >= sizeof(ops.windows)) ops.windows[0] = 0;
    text = LocalAlloc(LPTR, WK_HOSTED_TEXT);
    if (ops.nt) levels = LocalAlloc(LPTR, LEVELS_CAP);
    if (!text) SetWindowTextA(edit, "There is not enough memory for the driver list.");
    WkHostedRefresh(w);
    return TRUE;
}

void WkHostedPlace(int left, int top, int width, int height)
{
    if (edit) MoveWindow(edit, left, top, width, height > 0 ? height : 0, TRUE);
}

void WkHostedShow(BOOL visible)
{
    if (edit) ShowWindow(edit, visible ? SW_SHOW : SW_HIDE);
}

/* Tabbing into the list selects all of its text; put the caret at the top. */
void WkHostedCommand(WPARAM wp)
{
    if (HIWORD(wp) == EN_SETFOCUS) PostMessageA(edit, EM_SETSEL, 0, 0);
}

void WkHostedDestroy(HWND w)
{
    if (reading) api.killTimer(w, LIST_TIMER);
    reading = FALSE;
    WkHostedEnd(&list);
    if (text) LocalFree(text);
    if (levels) LocalFree(levels);
    text = levels = NULL;
}
