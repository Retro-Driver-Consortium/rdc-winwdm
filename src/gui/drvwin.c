/* Info's Drivers page over Windows (design record 0197, section 2): the list
 * of the drivers, the page before an install, and the two programs that do
 * the work, INFCONVC.EXE and the HOST folder's HOSTCTL.EXE. Nothing here
 * writes to the registry. The texts are drvtext.h's, what they are chosen by
 * is drvlogic.c's.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../include/wkdrvset.h"
#ifdef WK_DRIVER_SETUP
#include "kit.h"
#include <commdlg.h>
#include <stddef.h>
#include <string.h>
#include <winioctl.h>
#include <winsvc.h>
#include "drvlogic.h"
#include "drvtext.h"
#include "drvwin.h"
#include "hostedwin.h"

#define RUN_TIMER 4
#define RUN_POLL_MS 100
#define PLAN_CAP 65536UL
#define TREE_CAP 65536UL
#define COMMAND_CAP 30000
#define HOST_TREE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define RECORDS "Software\\WdmKit\\Installed"
#define DRIVERS "System\\CurrentControlSet\\Services\\WDMHOST\\Drivers"
#ifndef DETACHED_PROCESS
#define DETACHED_PROCESS 0x00000008
#endif

/* Names that Info's fixed import list does not hold (record 0170, section 6). */
static struct {
    LRESULT (WINAPI *send)(HWND, UINT, WPARAM, LPARAM);
    LONG (WINAPI *enumKey)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR, LPDWORD, PFILETIME);
    LONG (WINAPI *enumValue)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
    UINT (WINAPI *windows)(LPSTR, UINT);
    DWORD (WINAPI *modulePath)(HMODULE, LPSTR, DWORD);
    BOOL (WINAPI *launch)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                          LPSTARTUPINFOA, LPPROCESS_INFORMATION);
    DWORD (WINAPI *wait)(HANDLE, DWORD);
    BOOL (WINAPI *exitCode)(HANDLE, LPDWORD);
    UINT_PTR (WINAPI *timer)(HWND, UINT_PTR, UINT, TIMERPROC);
    BOOL (WINAPI *killTimer)(HWND, UINT_PTR);
    HWND (WINAPI *item)(HWND, int);
    BOOL (WINAPI *read)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
    HANDLE (WINAPI *first)(LPCSTR, LPWIN32_FIND_DATAA);
    BOOL (WINAPI *next)(HANDLE, LPWIN32_FIND_DATAA);
    BOOL (WINAPI *findClose)(HANDLE);
    BOOL (WINAPI *deleteFile)(LPCSTR);
    BOOL (WINAPI *setAttributes)(LPCSTR, DWORD);
    BOOL (WINAPI *rmdir)(LPCSTR);
    BOOL (WINAPI *mkdir)(LPCSTR, LPSECURITY_ATTRIBUTES);
} api;

typedef struct { char name[128], title[128]; int row, recorded; } ENTRY;    /* row: hostedwin's, -1 none */

enum { WORK_NONE, WORK_PLAN, WORK_CHOICE, WORK_INSTALL, WORK_SOUND, WORK_REMOVE };
static HWND window, tab, list, details, installButton, uninstallButton, choice;
static ENTRY entries[WK_HOSTED_ROWS];
static unsigned count;
static int page, work;
static BOOL usable, rights;
static HANDLE child;
static char kit[MAX_PATH], windows[MAX_PATH];
static char prepared[MAX_PATH], result[MAX_PATH];   /* a folder of this page's own, and HOSTCTL's answer in it */
static BOOL owned;                      /* that folder is there, made here */
static char vendor[MAX_PATH], leaf[MAX_PATH], package[MAX_PATH];    /* what was chosen, and its converted form */
static BOOL ours;                       /* the package is a folder that this page made */
static WkPlan plan;
static unsigned chosen;
static WkPlanDriver wanted;             /* the one that the person said yes to, */
static char *devices;                   /* and its devices */
static WkHosted shown;                  /* the drivers as the list shows them, while Info reads them again */
static char *planText, *tree, *text, *command;
static char selected[128];              /* the entry to select once the list is read */
static WkDrvResult answer;
static int took;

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
    LOAD("USER32.DLL", timer, "SetTimer");
    LOAD("USER32.DLL", killTimer, "KillTimer");
    LOAD("USER32.DLL", item, "GetDlgItem");
    LOAD("ADVAPI32.DLL", enumKey, "RegEnumKeyExA");
    LOAD("ADVAPI32.DLL", enumValue, "RegEnumValueA");
    LOAD("KERNEL32.DLL", windows, "GetWindowsDirectoryA");
    LOAD("KERNEL32.DLL", modulePath, "GetModuleFileNameA");
    LOAD("KERNEL32.DLL", launch, "CreateProcessA");
    LOAD("KERNEL32.DLL", wait, "WaitForSingleObject");
    LOAD("KERNEL32.DLL", exitCode, "GetExitCodeProcess");
    LOAD("KERNEL32.DLL", read, "ReadFile");
    LOAD("KERNEL32.DLL", first, "FindFirstFileA");
    LOAD("KERNEL32.DLL", next, "FindNextFileA");
    LOAD("KERNEL32.DLL", findClose, "FindClose");
    LOAD("KERNEL32.DLL", deleteFile, "DeleteFileA");
    LOAD("KERNEL32.DLL", setAttributes, "SetFileAttributesA");
    LOAD("KERNEL32.DLL", rmdir, "RemoveDirectoryA");
    LOAD("KERNEL32.DLL", mkdir, "CreateDirectoryA");
#undef LOAD
    return TRUE;
}

static BOOL join(char *out, const char *folder, const char *name)
{
    size_t n = strlen(folder);
    if (n + strlen(name) + 2 > MAX_PATH) return FALSE;
    memmove(out, folder, n + 1);
    if (n && out[n - 1] != '\\') out[n++] = '\\';
    strcpy(out + n, name);
    return TRUE;
}

/* A folder that this page made, with all that is in it. PATH is below
 * PREPARED or that folder itself; a link in it is not followed, there being
 * none on these systems. */
static void removeTree(const char *path)
{
    char below[MAX_PATH];
    WIN32_FIND_DATAA found;
    HANDLE search;
    if (strncmp(path, prepared, strlen(prepared)) || !join(below, path, "*.*")) return;
    search = api.first(below, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(found.cFileName, ".") || !strcmp(found.cFileName, "..") || !join(below, path, found.cFileName)) continue;
            if ((found.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | 0x400)) == FILE_ATTRIBUTE_DIRECTORY) removeTree(below);
            else {
                api.setAttributes(below, FILE_ATTRIBUTE_NORMAL);
                api.deleteFile(below);
            }
        } while (api.next(search, &found));
        api.findClose(search);
    }
    api.rmdir(path);
}

/* A new folder for one install or uninstall. Another Info has its own. */
static BOOL claim(void)
{
    unsigned i;
    if (owned) return TRUE;
    if (strlen(windows) + 32 > sizeof(prepared)) return FALSE;
    for (i = 0; i < 1000; ++i) {
        wsprintfA(prepared, windows[strlen(windows) - 1] == '\\' ? "%sRDCDRV.%03u" : "%s\\RDCDRV.%03u", windows, i);
        if (api.mkdir(prepared, NULL)) { owned = TRUE; return join(result, prepared, "RESULT.TXT"); }
        if (GetLastError() != ERROR_ALREADY_EXISTS) return FALSE;
    }
    return FALSE;
}

static void drop(void)
{
    if (owned) removeTree(prepared);
    owned = FALSE;
}

static BOOL readText(const char *path, char *out, DWORD capacity)
{
    DWORD got = 0;
    BOOL ok;
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    *out = 0;
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    ok = api.read(file, out, capacity - 1, &got, NULL);
    CloseHandle(file);
    out[ok ? got : 0] = 0;
    return ok && got < capacity - 1;
}

/* The right that every change here needs, and that is there to ask for
 * before the driver host is. */
static BOOL mayChange(void)
{
    SC_HANDLE manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE);
    if (!manager) return FALSE;
    CloseServiceHandle(manager);
    return TRUE;
}

/* ------------------------------------------------------------- the list */

static const WkHostedRow *rowOf(int i)
{
    return i < 0 || entries[i].row < 0 ? NULL : &shown.rows[entries[i].row];
}

static int current(void)
{
    LRESULT i = api.send(list, LB_GETCURSEL, 0, 0);
    return i < 0 || (unsigned)i >= count ? -1 : (int)i;
}

static void enableTabs(void)
{
    BOOL idle = !child && !WkAudioRunning();
    EnableWindow(api.item(window, WK_AUDIO_SUMMARY), idle);
    EnableWindow(api.item(window, WK_AUDIO_TAB), idle);
    EnableWindow(tab, idle);
}

static void enable(void)
{
    BOOL idle = !child && page != 2;
    enableTabs();
    EnableWindow(list, !child);
    EnableWindow(choice, !child);
    EnableWindow(installButton, idle && rights);
    EnableWindow(uninstallButton, idle && rights && current() >= 0);
}

static void showDetails(void)
{
    int i = current();
    *text = 0;
    if (i >= 0 && entries[i].row >= 0) WkHostedRenderOne(&shown, (unsigned)entries[i].row, text, WK_DRV_TEXT);
    else if (i >= 0) WkDrvAdd(text, WK_DRV_TEXT, entries[i].title, NULL);
    if (!rights) {
        WkDrvAdd(text, WK_DRV_TEXT, *text ? "\r\n" : "", NULL);
        WkDrvAdd(text, WK_DRV_TEXT, WKT_NO_RIGHTS, NULL);
    }
    SetWindowTextA(details, text);
    enable();
}

/* 1 when a record of NAME is about the driver's key that is there: it has
 * the mark, or nothing yet (HOSTCTL's recMarked and recBare, whose answer
 * this has to be). Not 1 when it cannot be read. */
static int marked(const char *name)
{
    char path[300], value[32];
    HKEY key;
    DWORD i, size = sizeof(value), type;
    LONG result;
    int is;
    wsprintfA(path, DRIVERS "\\%s", name);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, &key) != ERROR_SUCCESS) return -1;
    result = RegQueryValueExA(key, "Record", NULL, &type, (BYTE *)value, &size);
    if (result == ERROR_SUCCESS) is = type == REG_SZ && size == 2 && value[0] == '1' && !value[1];
    else if (result != ERROR_FILE_NOT_FOUND) is = result == ERROR_MORE_DATA ? 0 : -1;
    else {
        size = sizeof(value);
        is = api.enumKey(key, 0, value, &size, NULL, NULL, NULL, NULL) == ERROR_NO_MORE_ITEMS;
        for (i = 0; is; ++i) {
            size = sizeof(value);
            result = api.enumValue(key, i, value, &size, NULL, &type, NULL, NULL);
            if (result == ERROR_NO_MORE_ITEMS) break;
            is = result == ERROR_SUCCESS &&
                 (!lstrcmpiA(value, "Start") || !lstrcmpiA(value, "HostStatus") || !lstrcmpiA(value, "HostDevices"));
        }
    }
    RegCloseKey(key);
    return is;
}

/* Records: the title for a driver that is there, an entry of its own for one
 * that is not. */
static void readRecords(void)
{
    char name[256], path[300], title[128];
    HKEY key, one;
    DWORD i, size, type;
    unsigned j;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, RECORDS, 0, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS, &key) != ERROR_SUCCESS) return;
    for (i = 0; ; ++i) {
        size = sizeof(name);
        if (api.enumKey(key, i, name, &size, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (strlen(name) >= sizeof(entries[0].name)) continue;
        *title = 0;
        wsprintfA(path, RECORDS "\\%s", name);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &one) == ERROR_SUCCESS) {
            size = sizeof(title);
            if (RegQueryValueExA(one, "Title", NULL, &type, (BYTE *)title, &size) != ERROR_SUCCESS || type != REG_SZ) *title = 0;
            title[sizeof(title) - 1] = 0;
            RegCloseKey(one);
        }
        for (j = 0; j < count; ++j) if (!lstrcmpiA(entries[j].name, name)) break;
        /* A driver without the mark of HOSTCTL's record, on or off, is another
         * program's: the record is left from one that was removed by hand. */
        if (j < count && entries[j].row >= 0 && marked(name) != 1) continue;
        if (j == count) {
            if (count == WK_HOSTED_ROWS) continue;
            entries[count].row = -1;
            strcpy(entries[count++].name, name);
        }
        entries[j].recorded = 1;
        if (strcmp(title, name)) strcpy(entries[j].title, title);
    }
    RegCloseKey(key);
}

void WkDriversList(void)
{
    char line[300];
    unsigned i, longest = 0;
    int at = -1, keep, stops[2];
    BOOL failed = FALSE;
    if (!usable) return;
    keep = current();
    if (!*selected && keep >= 0) strcpy(selected, entries[keep].name);
    shown = *WkHostedList();
    count = 0;
    for (i = 0; i < shown.count && count < WK_HOSTED_ROWS; ++i) {
        memset(&entries[count], 0, sizeof(entries[count]));
        entries[count].row = (int)i;
        strcpy(entries[count++].name, shown.rows[i].name);
    }
    readRecords();
    /* Columns in dialog units, a quarter of an average character; five for
     * one, as capitals are wider. The long name and title are cut here and
     * whole in the details, so that the state keeps its column. */
    for (i = 0; i < count; ++i) if (strlen(entries[i].name) > longest) longest = (unsigned)strlen(entries[i].name);
    if (longest > 16) longest = 16;
    stops[0] = (int)(longest + 1) * 5;
    stops[1] = stops[0] + 27 * 4;
    api.send(list, LB_SETTABSTOPS, 2, (LPARAM)stops);
    api.send(list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < count; ++i) {
        *line = 0;
        WkDrvAdd(line, 17, entries[i].name, NULL);
        WkDrvAdd(line, sizeof(line), "\t", NULL);
        WkDrvAdd(line, strlen(line) + 26, entries[i].title, NULL);
        WkDrvAdd(line, sizeof(line), "\t", NULL);
        WkDrvAdd(line, sizeof(line), WkDriverState(rowOf((int)i), entries[i].recorded, shown.ops->running), NULL);
        /* A line that is not there would give the next ones a wrong driver. */
        if (api.send(list, LB_ADDSTRING, 0, (LPARAM)line) != (LRESULT)i) { failed = TRUE; break; }
        if (!lstrcmpiA(entries[i].name, selected)) at = (int)i;
    }
    if (failed) {
        count = 0;
        api.send(list, LB_RESETCONTENT, 0, 0);
        api.send(list, LB_ADDSTRING, 0, (LPARAM)WKT_LIST_FAILED);
    } else if (!count) api.send(list, LB_ADDSTRING, 0, (LPARAM)WKT_EMPTY);
    else api.send(list, LB_SETCURSEL, (WPARAM)(at < 0 ? 0 : at), 0);
    *selected = 0;
    if (page != 2) showDetails();
}

/* ---------------------------------------------------------- the programs */

static void tell(HWND w, const char *what, BOOL good)
{
    MessageBoxA(w, what, "RDC WinWDM drivers", MB_OK | (good ? MB_ICONINFORMATION : MB_ICONEXCLAMATION));
}

static void refuse(HWND w, const char *reason, const char *name, DWORD error)
{
    memset(&answer, 0, sizeof(answer));
    strcpy(answer.outcome, "refused");
    strcpy(answer.reason, reason);
    if (strlen(name) < sizeof(answer.name)) strcpy(answer.name, name);
    wsprintfA(answer.error, "%lu", error);
    *text = 0;
    if (work == WORK_REMOVE) WkUninstallText(text, WK_DRV_TEXT, &answer);
    else WkInstallText(text, WK_DRV_TEXT, &answer, 0);
    work = WORK_NONE;
    tell(w, text, FALSE);
}

/* PROGRAM with the arguments in COMMAND, hidden; WkDriversTimer sees its end. */
static BOOL start(HWND w, const char *program, int what)
{
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    if (GetFileAttributesA(program) == (DWORD)-1) {
        if (what == WORK_SOUND) return FALSE;
        work = what;
        refuse(w, "notool", "", 0);
        return FALSE;
    }
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    if (!api.timer(w, RUN_TIMER, RUN_POLL_MS, NULL) ||
        !api.launch(program, command, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &startup, &process)) {
        DWORD error = GetLastError();
        api.killTimer(w, RUN_TIMER);
        if (what == WORK_SOUND) return FALSE;       /* the driver is installed: installed() tells */
        work = what;
        refuse(w, "nostart", "", error);
        return FALSE;
    }
    CloseHandle(process.hThread);
    child = process.hProcess;
    work = what;
    SetWindowTextA(details, what == WORK_REMOVE ? WKT_UNINSTALLING : what == WORK_PLAN || what == WORK_CHOICE ? WKT_CHECKING : WKT_INSTALLING);
    /* A control that is disabled with the focus loses it: the window holds it. */
    SetFocus(w);
    enable();
    return TRUE;
}

static BOOL hostctl(char *path)
{
    return join(path, kit, "HOST") && join(path, path, "HOSTCTL.EXE");
}

/* INFCONVC FOLDER /inf INF /out RDCDRV\N /plan, for the whole INF or, with
 * MODELS, for one of its drivers. */
static BOOL convert(HWND w, BOOL models)
{
    char program[MAX_PATH];
    if (!claim()) { refuse(w, "write", "", GetLastError()); return FALSE; }
    if (!join(program, kit, "INFCONVC.EXE") || !join(package, prepared, models ? "2" : "1")) { refuse(w, "files", "", 0); return FALSE; }
    ours = TRUE;
    *command = 0;
    if (!WkDrvArgument(command, COMMAND_CAP, program) || !WkDrvArgument(command, COMMAND_CAP, vendor) ||
        (*leaf && (!WkDrvAdd(command, COMMAND_CAP, " /inf", NULL) || !WkDrvArgument(command, COMMAND_CAP, leaf))) ||
        !WkDrvAdd(command, COMMAND_CAP, " /out", NULL) || !WkDrvArgument(command, COMMAND_CAP, package) ||
        !WkDrvAdd(command, COMMAND_CAP, " /plan /quiet", NULL) ||
        (models && !WkPlanModels(command, COMMAND_CAP, &plan, chosen))) {
        refuse(w, "files", "", 0);
        return FALSE;
    }
    return start(w, program, models ? WORK_CHOICE : WORK_PLAN);
}

static void readTree(void)
{
    DWORD got = 0;
    HANDLE host = CreateFileA("\\\\.\\WDMHOST", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    *tree = 0;
    if (host == INVALID_HANDLE_VALUE) return;
    if (!DeviceIoControl(host, HOST_TREE, NULL, 0, tree, TREE_CAP - 1, &got, NULL) || got >= TREE_CAP) got = 0;
    tree[got] = 0;
    CloseHandle(host);
}

static BOOL kmdfThere(void)
{
    HKEY key;
    LONG found = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1", 0,
                               KEY_QUERY_VALUE, &key);
    if (found != ERROR_SUCCESS)
        found = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\WkWdf\\Builds", 0, KEY_QUERY_VALUE, &key);
    if (found == ERROR_SUCCESS) RegCloseKey(key);
    return found == ERROR_SUCCESS;
}

/* What will be installed, for the driver that is chosen. */
static void describe(void)
{
    const WkPlanDriver *d = &plan.driver[chosen];
    const char *file = strrchr(d->file, '/'), *other = strrchr(d->file, '\\');
    if (other > file) file = other;
    file = file ? file + 1 : d->file;
    *text = 0;
    WkDrvAdd(text, WK_DRV_TEXT, WKT_DRIVER "|", *d->title ? d->title : d->service);
    WkDrvAdd(text, WK_DRV_TEXT, *d->title ? " (|)\r\n" : "\r\n", d->service);
    WkDrvAdd(text, WK_DRV_TEXT, WKT_FILES "|\r\n", file);
    WkDrvAdd(text, WK_DRV_TEXT, WKT_DEVICE "|\r\n\r\n",
             !*tree ? WKT_DEVICE_UNKNOWN : WkPlanPresent(&plan, chosen, tree) ? WKT_DEVICE_YES : WKT_DEVICE_NO);
    if (*plan.missing) {
        WkDrvAdd(text, WK_DRV_TEXT, WKT_WARN_MISSING, plan.missing);
        WkDrvAdd(text, WK_DRV_TEXT, "\r\n\r\n", NULL);
    }
    if (plan.kmdf && !kmdfThere()) WkDrvAdd(text, WK_DRV_TEXT, WKT_WARN_KMDF "\r\n\r\n", NULL);
    if (plan.net) WkDrvAdd(text, WK_DRV_TEXT, WKT_WARN_NET "\r\n\r\n", NULL);
    WkDrvAdd(text, WK_DRV_TEXT, WKT_GOOD, NULL);
    SetWindowTextA(details, text);
}

static BOOL readPlan(void)
{
    char path[MAX_PATH];
    return join(path, package, "INFCONV.PLN") && readText(path, planText, PLAN_CAP) &&
           WkPlanRead(&plan, planText, WkPlanTarget(GetVersion())) && plan.count;
}

static void showPlan(HWND w)
{
    HWND button;
    char line[300];
    unsigned i;
    if (!readPlan()) {
        refuse(w, *planText ? "inf" : "convert", "", 0);
        return;
    }
    if (plan.more) { refuse(w, "files", "", 0); return; }
    /* A package of the converter's window with several drivers is converted
     * once more: its plan's keys are for the maker's INF, not for its own. */
    if (!ours && !WkPlanWhole(&plan)) {
        strcpy(vendor, package);
        *leaf = 0;
        convert(w, FALSE);
        return;
    }
    work = WORK_NONE;
    readTree();
    WkPlanTitles(&plan, tree);
    chosen = 0;
    for (i = plan.count; i; --i) if (*tree && WkPlanPresent(&plan, i - 1, tree)) chosen = i - 1;
    api.send(choice, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < plan.count; ++i) {
        *line = 0;
        WkDrvAdd(line, sizeof(line), plan.driver[i].service, NULL);
        WkDrvAdd(line, sizeof(line), "\t|", plan.driver[i].title);
        if (api.send(choice, LB_ADDSTRING, 0, (LPARAM)line) != (LRESULT)i) { refuse(w, "files", "", 0); return; }
    }
    if (api.send(choice, LB_SETCURSEL, chosen, 0) != (LRESULT)chosen) { refuse(w, "files", "", 0); return; }
    page = 2;
    /* Windows only moves between two controls of one letter, a hidden one too. */
    SetWindowTextA(tab, WKT_TAB_HIDDEN);
    WkAudioSelect(0, FALSE);
    describe();
    enable();
    /* The buttons' letters work only when a control has the focus. */
    button = api.item(w, WK_DRV_MAIN);
    if (plan.count > 1) {
        ShowWindow(choice, SW_SHOW);
        SetFocus(choice);
    } else if (button) {
        EnableWindow(button, TRUE);
        SetFocus(button);
    }
}

static void install(HWND w)
{
    char program[MAX_PATH];
    const WkPlanDriver *d = &plan.driver[chosen];
    const char *why;
    if (!claim()) { refuse(w, "write", "", GetLastError()); return; }
    why = hostctl(program) ? WkInstallCommand(command, COMMAND_CAP, program, package, d, result) : "files";
    if (why) { refuse(w, why, d->service, 0); return; }
    strcpy(selected, d->service);
    start(w, program, WORK_INSTALL);
}

/* Back to the list, with what the page made gone. */
static void leave(HWND w)
{
    page = 1;
    WkAudioSelect(0, FALSE);
    SetWindowTextA(tab, WKT_TAB);
    api.send(tab, BM_SETCHECK, 1, 0);
    ShowWindow(tab, SW_SHOW);
    drop();
    ours = FALSE;
    WkHostedRefresh(w);
    showDetails();
    ShowWindow(list, SW_SHOW);          /* a hidden window does not take the focus */
    SetFocus(list);
}

static void chooseInf(HWND w)
{
    char path[MAX_PATH] = "", *slash;
    OPENFILENAMEA dialog;
    memset(&dialog, 0, sizeof(dialog));
    /* NT 3.x accepts the original OPENFILENAME structure size. */
    dialog.lStructSize = offsetof(OPENFILENAMEA, lpTemplateName) + sizeof(dialog.lpTemplateName);
    dialog.hwndOwner = w;
    dialog.lpstrFilter = WKT_PICK_KIND "\0*.inf\0\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = sizeof(path);
    dialog.lpstrTitle = WKT_PICK_TITLE;
    dialog.lpstrDefExt = "inf";
    dialog.Flags = OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST;
    if (!GetOpenFileNameA(&dialog)) {
        DWORD error = CommDlgExtendedError();
        if (!error) return;
        wsprintfA(text, "Windows could not open the file dialog (error %lu).", error);
        tell(w, text, FALSE);
        return;
    }
    slash = strrchr(path, '\\');
    if (!slash) return;
    strcpy(leaf, slash + 1);
    /* The folder of a file in the root keeps its backslash; "X:\." is it too. */
    if (slash == path + 2 && path[1] == ':') strcpy(slash + 1, ".");
    else *slash = 0;
    strcpy(vendor, path);
    convert(w, FALSE);
}

/* The record's files, by whether they were there before. */
static void files(const char *name, char *out, size_t capacity, char kind)
{
    char path[400], file[260];
    BYTE value[160];
    DWORD i, chars, bytes, type;
    HKEY key;
    *out = 0;
    wsprintfA(path, RECORDS "\\%s\\Files", name);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return;
    for (i = 0; ; ++i) {
        chars = sizeof(file);
        bytes = sizeof(value);
        if (api.enumValue(key, i, file, &chars, NULL, &type, value, &bytes) != ERROR_SUCCESS) break;
        if (type != REG_SZ || value[0] != (BYTE)kind) continue;
        WkDrvAdd(out, capacity, *out ? ", |" : "|", file);
    }
    RegCloseKey(key);
}

static void uninstall(HWND w)
{
    char program[MAX_PATH], names[2000];
    int i = current();
    static ENTRY e;                     /* the list may be read again behind the question */
    if (i < 0) return;
    e = entries[i];
    *text = 0;
    if (!e.recorded) {
        WkDrvAdd(text, WK_DRV_TEXT, WKT_ASK_FOREIGN, e.name);
        WkDrvAdd(text, WK_DRV_TEXT, "\r\n\r\n" WKT_ASK_ANYWAY, NULL);
    } else {
        WkDrvAdd(text, WK_DRV_TEXT, WKT_ASK, *e.title ? e.title : e.name);
        files(e.name, names, sizeof(names), '1');
        if (*names) WkDrvAdd(text, WK_DRV_TEXT, "\r\n\r\n" WKT_ASK_DELETE, names);
        files(e.name, names, sizeof(names), '0');
        if (*names) WkDrvAdd(text, WK_DRV_TEXT, "\r\n" WKT_ASK_KEEP, names);
        if (rowOf(i) && !rowOf(i)->disabled) WkDrvAdd(text, WK_DRV_TEXT, "\r\n\r\n" WKT_ASK_STOP, NULL);
    }
    if (MessageBoxA(w, text, "RDC WinWDM drivers", MB_YESNO | (e.recorded ? MB_ICONQUESTION : MB_ICONEXCLAMATION | MB_DEFBUTTON2)) != IDYES)
        return;
    if (!claim()) {
        work = WORK_REMOVE;
        refuse(w, "write", "", GetLastError());
        return;
    }
    *command = 0;
    if (!hostctl(program) || !WkDrvArgument(command, COMMAND_CAP, program) || !WkDrvAdd(command, COMMAND_CAP, " remove", NULL) ||
        !WkDrvArgument(command, COMMAND_CAP, e.name) || !WkDrvAdd(command, COMMAND_CAP, e.recorded ? " /files /result" : " /files /foreign /result", NULL) ||
        !WkDrvArgument(command, COMMAND_CAP, result)) {
        work = WORK_REMOVE;
        refuse(w, "files", "", 0);
        drop();
        return;
    }
    if (!start(w, program, WORK_REMOVE)) drop();
}

static void installed(HWND w)
{
    char program[MAX_PATH], question[600] = "";
    took = 0;
    if (!strcmp(answer.outcome, "done") && !strcmp(answer.sound, "left")) {
        WkDrvAdd(question, sizeof(question), WKT_OTHER_SOUND, answer.other);
        took = -1;
        if (MessageBoxA(w, question, "RDC WinWDM drivers", MB_YESNO | MB_ICONQUESTION) == IDYES && hostctl(program)) {
            *command = 0;
            WkDrvArgument(command, COMMAND_CAP, program);
            WkDrvAdd(command, COMMAND_CAP, " winmm take", NULL);
            took = 1;
            if (WkDrvArgument(command, COMMAND_CAP, answer.other) && start(w, program, WORK_SOUND)) return;
            strcpy(answer.sound, "failed");
        }
    }
    work = WORK_NONE;
    WkInstallText(text, WK_DRV_TEXT, &answer, took);
    tell(w, text, !strcmp(answer.outcome, "done") && strcmp(answer.sound, "failed") && strcmp(answer.state, "notstarted"));
    leave(w);
}

BOOL WkDriversTimer(HWND w, WPARAM id)
{
    static char told[16384];
    DWORD code;
    int was = work;
    if (id != RUN_TIMER) return FALSE;
    if (!child) return TRUE;
    code = api.wait(child, 0);
    if (code == WAIT_TIMEOUT) return TRUE;
    api.killTimer(w, RUN_TIMER);
    if (code != WAIT_OBJECT_0 || !api.exitCode(child, &code)) {
        /* Nothing is known of it, and it may still use the folder. */
        code = (DWORD)-1;
        owned = FALSE;
    }
    CloseHandle(child);
    child = NULL;
    switch (was) {
    case WORK_PLAN:
        if (code > 3 || code == 2) refuse(w, "convert", "", 0);
        else showPlan(w);
        if (page != 2 && !child) leave(w);
        break;
    case WORK_CHOICE:
        *command = 0;
        if (code > 3 || code == 2 || !readPlan() || !WkPlanIsOnly(&plan, &wanted) ||
            !WkPlanModels(command, COMMAND_CAP, &plan, 0) || strcmp(command, devices)) { refuse(w, "convert", "", 0); leave(w); break; }
        WkPlanTitles(&plan, tree);
        chosen = 0;
        work = WORK_NONE;
        install(w);
        if (!child) leave(w);
        break;
    case WORK_INSTALL:
        if (code == (DWORD)-1 || !readText(result, told, sizeof(told))) *told = 0;
        WkResultRead(&answer, told);
        WkResultCheck(&answer, code);
        installed(w);
        break;
    case WORK_SOUND:
        /* The driver is installed whatever became of this step. */
        strcpy(answer.sound, code == (DWORD)-1 ? "" : code ? "failed" : "connected");
        work = WORK_NONE;
        WkInstallText(text, WK_DRV_TEXT, &answer, took);
        if (code == (DWORD)-1) {
            WkDrvAdd(text, WK_DRV_TEXT, "\r\n", NULL);
            WkDrvAdd(text, WK_DRV_TEXT, WKT_NO_ANSWER, NULL);
        }
        tell(w, text, !code);
        leave(w);
        break;
    case WORK_REMOVE:
        if (code == (DWORD)-1 || !readText(result, told, sizeof(told))) *told = 0;
        WkResultRead(&answer, told);
        WkResultCheck(&answer, code);
        work = WORK_NONE;
        WkUninstallText(text, WK_DRV_TEXT, &answer);
        tell(w, text, !strcmp(answer.outcome, "done"));
        drop();
        WkHostedRefresh(w);
        showDetails();
        SetFocus(list);
        break;
    }
    PostMessageA(w, WM_SIZE, 0, 0);
    return TRUE;
}

/* ------------------------------------------------------------- the page */

BOOL WkDriversCreate(HWND w, HINSTANCE instance, const char *given)
{
    char *slash;
    int stop;
    DWORD n;
    if (!WkNtHost() || (GetVersion() & 0xff) >= 5 || !resolve()) return TRUE;
    n = api.windows(windows, sizeof(windows));
    if (!n || n >= sizeof(windows)) return TRUE;
    n = api.modulePath(NULL, kit, sizeof(kit));
    slash = n && n < sizeof(kit) ? strrchr(kit, '\\') : NULL;
    if (!slash) return TRUE;
    *slash = 0;
    planText = LocalAlloc(LPTR, PLAN_CAP);
    tree = LocalAlloc(LPTR, TREE_CAP);
    text = LocalAlloc(LPTR, WK_DRV_TEXT);
    command = LocalAlloc(LPTR, COMMAND_CAP);
    devices = LocalAlloc(LPTR, COMMAND_CAP);
    if (!planText || !tree || !text || !command || !devices) return TRUE;
    tab = CreateWindowA("BUTTON", WKT_TAB, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                        0, 0, 0, 0, w, (HMENU)WK_DRV_TAB, instance, NULL);
    choice = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | WS_VSCROLL | WS_TABSTOP | WS_GROUP | LBS_NOTIFY | LBS_USETABSTOPS |
                           LBS_NOINTEGRALHEIGHT, 0, 0, 0, 0, w, (HMENU)WK_DRV_CHOICE, instance, NULL);
    list = CreateWindowA("LISTBOX", "", WS_CHILD | WS_BORDER | WS_VSCROLL | WS_TABSTOP | WS_GROUP | LBS_NOTIFY | LBS_USETABSTOPS |
                         LBS_NOINTEGRALHEIGHT, 0, 0, 0, 0, w, (HMENU)WK_DRV_LIST, instance, NULL);
    details = CreateWindowA("EDIT", "", WS_CHILD | WS_BORDER | WS_VSCROLL | WS_TABSTOP | WS_GROUP | ES_MULTILINE | ES_READONLY |
                            ES_AUTOVSCROLL, 0, 0, 0, 0, w, (HMENU)WK_DRV_DETAILS, instance, NULL);
    installButton = CreateWindowA("BUTTON", WKT_INSTALL_BUTTON, WS_CHILD | WS_TABSTOP | WS_GROUP | BS_PUSHBUTTON,
                                  0, 0, 0, 0, w, (HMENU)WK_DRV_INSTALL, instance, NULL);
    uninstallButton = CreateWindowA("BUTTON", WKT_UNINSTALL_BUTTON, WS_CHILD | WS_TABSTOP | WS_GROUP | BS_PUSHBUTTON,
                                    0, 0, 0, 0, w, (HMENU)WK_DRV_UNINSTALL, instance, NULL);
    if (!tab || !choice || !list || !details || !installButton || !uninstallButton) {
        /* Info without the page is still Info. */
        if (tab) DestroyWindow(tab);
        if (choice) DestroyWindow(choice);
        if (list) DestroyWindow(list);
        if (details) DestroyWindow(details);
        if (installButton) DestroyWindow(installButton);
        if (uninstallButton) DestroyWindow(uninstallButton);
        return TRUE;
    }
    stop = 17 * 4;                      /* dialog units, a quarter of an average character */
    api.send(choice, LB_SETTABSTOPS, 1, (LPARAM)&stop);
    rights = mayChange();
    window = w;
    usable = TRUE;
    WkAudioTabsEnable = enableTabs;
    enable();
    if (*given) strcpy(package, given); /* WK_DRV_GIVEN opens it, once the window is there */
    if (!WkHostedReading()) WkDriversList();
    return TRUE;
}

BOOL WkDriversThere(void) { return usable; }

int WkDriversPage(void) { return page; }
BOOL WkDriversRunning(void) { return child != NULL; }
const char *WkDriversMainLabel(void) { return page == 2 ? WKT_INSTALL : "&Refresh"; }
const char *WkDriversCancelLabel(void) { return page == 2 ? WKT_CANCEL : "&Close"; }

void WkDriversTab(int x, int y, int width, int height)
{
    if (usable) MoveWindow(tab, x, y, width, height, TRUE);
}

static void place(HWND window, BOOL shown, int left, int top, int width, int height)
{
    if (shown) MoveWindow(window, left, top, width, height, TRUE);
    ShowWindow(window, shown ? SW_SHOW : SW_HIDE);
}

void WkDriversLayout(HDC dc, int left, int top, int right, int bottom, int row, int buttonWidth, BOOL draw, WK_AUDIO_TEXT words)
{
    int gap = (row + 1) / 2, y;
    WkDrvRows rows;
    BOOL several = page == 2 && plan.count > 1;
    if (!usable) return;
    if (!draw) {
        ShowWindow(tab, page == 2 ? SW_HIDE : SW_SHOW);
        ShowWindow(list, page == 1 ? SW_SHOW : SW_HIDE);
        ShowWindow(choice, several ? SW_SHOW : SW_HIDE);
        ShowWindow(details, page ? SW_SHOW : SW_HIDE);
        ShowWindow(installButton, page == 1 ? SW_SHOW : SW_HIDE);
        ShowWindow(uninstallButton, page == 1 ? SW_SHOW : SW_HIDE);
    }
    if (!page) return;
    y = page == 1 ? words(dc, left, top, right, WKT_LIST, RGB(0, 0, 0), draw) + gap / 2 :
        several ? words(dc, left, top, right, WKT_CHOOSE, RGB(0, 0, 0), draw) + gap / 2 : top;
    if (draw) return;
    if (page == 2) {
        WkPlanRows(&rows, y, bottom, row, several);
        if (several) place(choice, TRUE, left, rows.listTop, right - left, rows.listHeight);
        place(details, TRUE, left, rows.detailsTop, right - left, rows.detailsHeight);
        return;
    }
    WkListRows(&rows, y, bottom, row);
    place(list, TRUE, left, rows.listTop, right - left, rows.listHeight);
    place(details, TRUE, left, rows.detailsTop, right - left, rows.detailsHeight);
    place(installButton, TRUE, left, rows.buttonTop, buttonWidth, rows.buttonHeight);
    place(uninstallButton, TRUE, left + buttonWidth + gap, rows.buttonTop, buttonWidth, rows.buttonHeight);
}

BOOL WkDriversAnswer(HWND w, int doIt)
{
    if (page != 2) return FALSE;
    if (child) return TRUE;
    if (!doIt) { leave(w); return TRUE; }
    /* Several drivers: the one that is chosen gets a package of its own, as
     * HOSTCTL gives a driver every ID of its INF. */
    wanted = plan.driver[chosen];
    *devices = 0;
    if (WkPlanWhole(&plan)) install(w);
    else if (!WkPlanModels(devices, COMMAND_CAP, &plan, chosen)) refuse(w, "files", "", 0);
    else convert(w, TRUE);
    if (!child) leave(w);
    return TRUE;
}

BOOL WkDriversCommand(HWND w, WPARAM wp)
{
    int id = LOWORD(wp);
    if (id == WK_DRV_GIVEN && !usable) {
        MessageBoxA(w, WKT_NO_PAGE, "RDC WinWDM drivers", MB_OK | MB_ICONEXCLAMATION);
        return TRUE;
    }
    if (!usable) return FALSE;
    if (child && (id == WK_AUDIO_SUMMARY || id == WK_AUDIO_TAB)) return TRUE;
    /* Another tab. */
    if (page == 1 && !child && (id == WK_AUDIO_SUMMARY || id == WK_AUDIO_TAB)) {
        page = 0;
        api.send(tab, BM_SETCHECK, 0, 0);
        return FALSE;                   /* the audio page takes it from here */
    }
    if (id < WK_DRV_FIRST || id > WK_DRV_LAST) return FALSE;
    if (page == 2 && (id == WK_DRV_TAB || id == WK_DRV_GIVEN)) return TRUE;     /* Install or Cancel first */
    /* One program at a time, the Audio page's too. */
    if (child || WkAudioRunning()) {
        if (id == WK_DRV_TAB) api.send(tab, BM_SETCHECK, page == 1, 0);
        return TRUE;
    }
    switch (id) {
    case WK_DRV_TAB:
        page = 1;
        WkAudioSelect(0, FALSE);
        showDetails();
        break;
    case WK_DRV_LIST:
        if (HIWORD(wp) == LBN_SELCHANGE) showDetails();
        break;
    case WK_DRV_CHOICE:
        if (HIWORD(wp) == LBN_SELCHANGE) {
            LRESULT i = api.send(choice, LB_GETCURSEL, 0, 0);
            if (i >= 0 && (unsigned)i < plan.count) chosen = (unsigned)i;
            describe();
        }
        break;
    case WK_DRV_DETAILS:
        /* Tabbing into the box selects all of its text. */
        if (HIWORD(wp) == EN_SETFOCUS) PostMessageA(details, EM_SETSEL, 0, 0);
        break;
    case WK_DRV_INSTALL: chooseInf(w); break;
    case WK_DRV_GIVEN:
        page = 1;
        WkAudioSelect(0, FALSE);
        api.send(tab, BM_SETCHECK, 1, 0);
        showDetails();
        if (!rights) refuse(w, "rights", "", 0);
        else showPlan(w);
        break;
    case WK_DRV_UNINSTALL: uninstall(w); break;
    }
    return TRUE;
}

/* A run that is under way finishes on its own; its folder goes at the next. */
void WkDriversDestroy(HWND w)
{
    WkAudioTabsEnable = NULL;
    if (!usable) return;
    if (child) {
        api.killTimer(w, RUN_TIMER);
        CloseHandle(child);
        child = NULL;
    } else drop();
    LocalFree(planText); LocalFree(tree); LocalFree(text); LocalFree(command); LocalFree(devices);
}
#endif
