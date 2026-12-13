/* Host model of the GUI's NT pipe, tray, window opening and event drain.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include "wifi_fixture.h"
#include "wkwpaui.h"

static char command[96];
#include <stdio.h>
#include <string.h>

typedef unsigned long DWORD, SECURITY_INFORMATION, *LPDWORD;
typedef unsigned UINT, WPARAM;
typedef long LPARAM, LRESULT;
typedef int HWND, HICON;
typedef void *HINSTANCE;
typedef int BOOL, *LPBOOL, HANDLE, HMODULE;
typedef const char *LPCSTR;
typedef void *LPVOID, *LPOVERLAPPED, *PSECURITY_DESCRIPTOR;
typedef struct {
    unsigned char revision, count, authority[6];
    DWORD rid[1];
} SID, *PSID;
typedef void (*PROC)(void);

#define WINAPI
#define CALLBACK
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_CLOSE 0x0010
#define WM_QUERYENDSESSION 0x0011
#define WM_ENDSESSION 0x0016
#define WM_COMMAND 0x0111
#define WM_TIMER 0x0113
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONUP 0x0205
#define WM_APP 0x8000
#define MSG_OPEN (WM_APP+2)
#define MSG_INIT (WM_APP+3)
#define ID_OPEN 100
#define ID_EXIT 101
#define SW_HIDE 0
#define SW_SHOW 5
#define SW_RESTORE 9
#define CLASS_NAME "WkWpaWindow"
#define ERROR_ALREADY_EXISTS 183
#define MAKEINTRESOURCEA(id) ((LPCSTR)(size_t)(id))
#define IDI_APPLICATION MAKEINTRESOURCEA(32512)
#define IMAGE_ICON 1
#define LR_SHARED 0x8000
#define LOBYTE(w) ((unsigned char)(w))
#define LOWORD(w) ((unsigned short)(w))
#define FALSE 0
#define TRUE 1
#define NO_ERROR 0
#define ERROR_ACCESS_DENIED 5
#define ERROR_SEM_TIMEOUT 121
#define ERROR_PIPE_BUSY 231
#define ERROR_BROKEN_PIPE 109
#define FILE_GENERIC_READ 0x120089UL
#define FILE_WRITE_DATA 2
#define FILE_WRITE_ATTRIBUTES 0x100
#define FILE_APPEND_DATA 4
#define OPEN_EXISTING 3
#define SECURITY_SQOS_PRESENT 0x100000UL
#define SECURITY_ANONYMOUS 0
#define OWNER_SECURITY_INFORMATION 1
#define PIPE_READMODE_MESSAGE 2
#define INVALID_HANDLE_VALUE (-1)
#define SECURITY_NT_AUTHORITY {0, 0, 0, 0, 0, 5}
#define SECURITY_LOCAL_SYSTEM_RID 18
#define SID_REVISION 1
#define CB_GETCOUNT 0x0146
#define CB_GETCURSEL 0x0147
#define CB_SETCURSEL 0x014e

enum { PIPE = 1, ADVAPI, KERNEL, SHELL, CLIENT_WINDOW, TASKBAR, USER, INSTANCE, MUTEX };
enum { T_TITLE, T_EMPTY, T_SAVE_FAILED };
enum { C_STATE = 200, C_FAILURE, C_FOOTER, C_ADAPTER };
static const char *const Text[] = {"RDC Wireless Networks", "", "Save failed."};
static HWND Window = CLIENT_WINDOW;
static HINSTANCE Instance = (HINSTANCE)(size_t)INSTANCE;
static char StateText[160];
static char Reply[WKUI_REPLY_MAX+1], EventReply[WKUI_REPLY_MAX+1], failureText[WKUI_TEXT_MAX];
static int EventsReady, FailureNotFound, Family, NewShell;
static unsigned long Sequence;
static int selectFails;
static int AdapterOk, AdapterCount, AdapterPosition, ComboMap[2], comboSelection, comboWrites, adapterSwitches;
static struct { char permanent[13]; } Adapters[2];
static const char *eventBatch, *savedReply;
static int reenterNotice, closeInNotice, disconnects;
static unsigned notices;

int WKWPA_CALL WkWpaPmk(const char *key, const unsigned char *ssid, unsigned long length,
             unsigned char pmk[32])
{
    (void)key; (void)ssid; (void)length; (void)pmk;
    assert(0);
    return WKWPA_ERR_BAD_KEY;
}

/* The tip TipText gives for a state line: the title, " - ", the state, cut at 63 bytes. */
static const char *tip(const char *state)
{
    static char out[64];
    char all[256];
    strcpy(all, Text[T_TITLE]);
    if (state[0]) { strcat(all, " - "); strncat(all, state, 200); }
    memcpy(out, all, sizeof(out) - 1);
    out[sizeof(out) - 1] = 0;
    return out;
}
static int Is9x, WantTray, HasTray, Closing, AddingTray, TrayRestarted, TrayMayExist;
static int DestroyAfterTrayAdd;
static int Ready;
static unsigned Tick;
static HMODULE Shell;
static UINT TaskbarMessage;
static int taskbar, shellLoads, adds, deletes, adding, broadcast, stopDuringAdd, hostStops;
static int destroyed, quit, polls, wipes, reenterDelete;
static int modifies, stopDuringModify, opensWindow, menus, stateWrites;
static UINT posted;
static int launcherStep, mutexCloses;
static int hidden, iconic, ScanCount, listedNetworks, stopDuringScanRead, scanRequests, scanTimers;
static int reportedState, stopDuringStatusRead;
/* The icons: LoadImageA's are 100 + id, LoadIconA's 200 + id, the system's 32512. */
static int noLoadImage, imageFail, iconFail, imageLoads, iconLoads, shownIcon;
/* Shell_NotifyIconA fails this many modifies, and adds while addFail is set. */
static int modifyFail, addFail, setStateDuringAdd, setStateDuringModify, restartDuringModify;
static char shownTip[64];
enum { SYSTEM_OWNER, OTHER_OWNER, NO_OWNER, QUERY_FAIL, OWNER_FAIL, EXPORT_MISSING };
static SID systemSid = {1, 1, {0, 0, 0, 0, 0, 5}, {18}};
static SID otherSid = {1, 1, {0, 0, 0, 0, 0, 5}, {19}};
static int scenario, opens, queries, writes, closes, modeChanges, busy, waits, ioFail;
static DWORD lastError, ticks;
static void *queriedDescriptor;

static DWORD GetLastError(void) { return lastError; }
static void SetLastError(DWORD error) { lastError = error; }
static DWORD GetTickCount(void) { return ticks; }

static HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *attrs,
                          DWORD creation, DWORD flags, void *template)
{
    assert(!strcmp(path, WKUI_PIPE_NAME));
    assert(access == (FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES));
    assert(!(access & FILE_APPEND_DATA));
    assert(!share && !attrs && !template && creation == OPEN_EXISTING);
    assert(flags == (SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS));
    ++opens;
    if (busy) {
        --busy;
        lastError = ERROR_PIPE_BUSY;
        return INVALID_HANDLE_VALUE;
    }
    return PIPE;
}

static BOOL CloseHandle(HANDLE handle)
{
    if (handle == MUTEX) {
        ++mutexCloses;
        return TRUE;
    }
    assert(handle == PIPE && queries == 1);
    ++closes;
    lastError = 999; /* A close must not overwrite the transaction result. */
    return TRUE;
}

static BOOL querySecurity(HANDLE handle, SECURITY_INFORMATION requested,
                          PSECURITY_DESCRIPTOR descriptor, DWORD size, LPDWORD needed)
{
    assert(handle == PIPE && requested == OWNER_SECURITY_INFORMATION);
    assert(size >= 32 && needed && !writes && !modeChanges);
    ++queries;
    queriedDescriptor = descriptor;
    return scenario != QUERY_FAIL;
}

static BOOL queryOwner(PSECURITY_DESCRIPTOR descriptor, PSID *owner, LPBOOL defaulted)
{
    assert(descriptor == queriedDescriptor && queries == 1 && defaulted);
    *owner = scenario == NO_OWNER ? NULL : scenario == OTHER_OWNER ? &otherSid : &systemSid;
    return scenario != OWNER_FAIL;
}

static BOOL equalSid(PSID owner, PSID expected)
{
    assert(owner && expected->count == 1 && expected->revision == 1);
    assert(!memcmp(expected->authority, systemSid.authority, sizeof(expected->authority)));
    return owner->rid[0] == expected->rid[0];
}

static BOOL waitPipe(LPCSTR path, DWORD timeout)
{
    assert(!strcmp(path, WKUI_PIPE_NAME) && timeout == 3000 - ticks);
    ++waits;
    ticks += 1500;
    return TRUE;
}

static BOOL setMode(HANDLE handle, LPDWORD mode, LPDWORD count, LPDWORD timeout)
{
    assert(handle == PIPE && *mode == PIPE_READMODE_MESSAGE && !count && !timeout);
    assert(queries == 1 && scenario == SYSTEM_OWNER);
    ++modeChanges;
    return TRUE;
}

static BOOL transact(HANDLE handle, LPVOID input, DWORD size, LPVOID output,
                     DWORD capacity, LPDWORD bytes, LPOVERLAPPED overlapped)
{
    assert(handle == PIPE && queries == 1 && modeChanges == 1 && !closes);
    assert(!strcmp(input, command) && size == strlen(input));
    assert(capacity == 16 && !overlapped);
    ++writes;
    if (ioFail) {
        lastError = ERROR_BROKEN_PIPE;
        return FALSE;
    }
    memcpy(output, "OK", 2);
    *bytes = 2;
    return TRUE;
}

static HMODULE GetModuleHandleA(const char *name)
{
    if (!strcmp(name, "ADVAPI32.DLL")) return ADVAPI;
    if (!strcmp(name, "USER32.DLL")) return USER;
    assert(!strcmp(name, "KERNEL32.DLL"));
    return KERNEL;
}

static PROC trayProc(void);

static HANDLE WINAPI loadImage(HINSTANCE instance, LPCSTR name, UINT type, int cx, int cy, UINT flags)
{
    size_t id = (size_t)name;
    assert(instance == Instance && type == IMAGE_ICON && cx == 16 && cy == 16 && flags == LR_SHARED);
    assert(id >= 2 && id <= 4);
    ++imageLoads;
    return imageFail ? 0 : (HANDLE)(100 + id);
}

static PROC GetProcAddress(HMODULE module, const char *name)
{
    if (module == ADVAPI) {
        if (!strcmp(name, "GetKernelObjectSecurity"))
            return scenario == EXPORT_MISSING ? NULL : (PROC)querySecurity;
        if (!strcmp(name, "GetSecurityDescriptorOwner")) return (PROC)queryOwner;
        assert(!strcmp(name, "EqualSid"));
        return (PROC)equalSid;
    }
    if (module == USER) {
        assert(!strcmp(name, "LoadImageA"));
        return noLoadImage ? NULL : (PROC)loadImage;
    }
    if (module == SHELL) {
        assert(!strcmp(name, "Shell_NotifyIconA"));
        return trayProc();
    }
    assert(module == KERNEL);
    if (!strcmp(name, "WaitNamedPipeA")) return (PROC)waitPipe;
    if (!strcmp(name, "SetNamedPipeHandleState")) return (PROC)setMode;
    assert(!strcmp(name, "TransactNamedPipe"));
    return (PROC)transact;
}

static HWND FindWindowA(const char *name, const char *title)
{
    if (!strcmp(name, CLASS_NAME)) {
        assert(!title && launcherStep == 1);
        return Window;
    }
    assert(!strcmp(name, "Shell_TrayWnd") && !title);
    return taskbar ? TASKBAR : 0;
}

static void Sleep(DWORD ms)
{
    (void)ms;
    assert(0);
}

static HMODULE LoadLibraryA(const char *name)
{
    assert(!strcmp(name, "shell32.dll") && taskbar);
    ++shellLoads;
    return SHELL;
}

static HICON LoadIconA(HINSTANCE instance, LPCSTR name)
{
    size_t id = (size_t)name;
    ++iconLoads;
    if (!instance) {
        assert(name == IDI_APPLICATION);
        return 32512;
    }
    assert(instance == Instance && id >= 2 && id <= 4);
    return iconFail ? 0 : (HICON)(200 + id);
}

static UINT RegisterWindowMessageA(const char *name)
{
    assert(!strcmp(name, "TaskbarCreated"));
    return 0xc000;
}

static BOOL PostMessageA(HWND hwnd, UINT message, unsigned wp, long lp)
{
    assert(hwnd == Window && !wp && !lp && !posted && !adding);
    if (message == MSG_OPEN) {
        assert(launcherStep == 3);
        ++launcherStep;
    }
    posted = message;
    return TRUE;
}

static void KillTimer(HWND hwnd, unsigned id) { assert(hwnd == Window && id); }
static void WipeJoin(void) { ++wipes; }
static void WkHostStop(void) { ++hostStops; }

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp);

static void DestroyWindow(HWND hwnd)
{
    assert(hwnd == Window && !destroyed && !adding && !TrayMayExist);
    ++destroyed;
    WindowProc(hwnd, WM_DESTROY, 0, 0);
}

static void PostQuitMessage(int code)
{
    assert(destroyed && !code);
    ++quit;
}

static BOOL IsWindowVisible(HWND hwnd)
{
    assert(hwnd == Window && !destroyed);
    return !hidden;
}

static BOOL IsIconic(HWND hwnd)
{
    assert(hwnd == Window && !destroyed);
    return iconic;
}

static void CountPoll(void)
{
    assert(!destroyed && !hostStops);
    ++polls;
}

static int Send(const char *request)
{
    const char *reply;
    assert(!Closing && !destroyed);
    Reply[0] = 0;
    if (!strcmp(request, "LIST_NETWORKS")) reply = savedReply;
    else if (!strcmp(request, "WKWPA_ADAPTERS")) {
        CountPoll();
        return 0;
    } else {
        assert(!strncmp(request, "EVENTS ", 7));
        CountPoll();
        reply = eventBatch;
    }
    if (!reply) return 0;
    strcpy(Reply, reply);
    return 1;
}

static void WkNewNotice(const char *text, int inTray);
static void WkNewAdapter(int ok, int unsupported) { (void)ok; (void)unsupported; }
static int lastStale;
static void WkNewLastStale(void) { ++lastStale; }

static void ReadAdapters(void) { (void)Send("WKWPA_ADAPTERS"); }
static void ReadSaved(void) { CountPoll(); }
static void ReadScan(void)
{
    CountPoll();
    ScanCount = listedNetworks;
    if (stopDuringScanRead) Closing = 1;
}
static void ReadStatus(void);
static void SetTimer(HWND hwnd, unsigned id, UINT interval, void *callback)
{
    assert(hwnd == Window && id && interval && !callback && !destroyed);
    if (interval == 3000) ++scanTimers;
}

static int Ok(const char *request)
{
    assert(!Closing && !destroyed);
    if (!strcmp(request, "DISCONNECT")) ++disconnects;
    else if (!strcmp(request, "WKWPA_SELECT 000000000002")) {
        assert(polls == 1);
        ++adapterSwitches;
        if (selectFails) return FALSE;
    } else {
        assert(!strcmp(request, "SCAN") && !hidden);
        ++scanRequests;
    }
    return TRUE;
}

static int CreateControls(void) { return TRUE; }
static void SelectAdapter(void);
static void Command(WPARAM wp)
{
    assert(!Closing && LOWORD(wp) == C_ADAPTER);
    SelectAdapter();
}
static void TrayMenu(void) { assert(!Closing && !destroyed); ++menus; }
static void ShowWindow(HWND hwnd, int how)
{
    assert(!Closing && hwnd == Window);
    if (how != SW_HIDE) {
        assert(how == (iconic ? SW_RESTORE : SW_SHOW));
        iconic = 0;
    }
    hidden = how == SW_HIDE;
    if (launcherStep) {
        assert(launcherStep == 1 && !hidden);
        ++launcherStep;
    }
}

static void SetForegroundWindow(HWND hwnd)
{
    assert(!Closing && hwnd == Window && !hidden && !iconic);
    if (launcherStep) {
        assert(launcherStep == 2);
        ++launcherStep;
    } else ++opensWindow;
}

static HWND Control(int id) { return id; }

static void SetWindowTextA(HWND hwnd, const char *text)
{
    assert(!Closing && !destroyed);
    if (hwnd == C_FAILURE) strcpy(failureText, text);
    else {
        assert(hwnd == C_STATE && text == StateText);
        ++stateWrites;
    }
}

static LRESULT SendMessageA(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    assert(!Closing && !destroyed && hwnd == C_ADAPTER && !lp);
    if (message == CB_GETCOUNT) return AdapterCount;
    if (message == CB_GETCURSEL) return comboSelection;
    assert(message == CB_SETCURSEL);
    ++comboWrites;
    comboSelection = (int)wp;
    return comboSelection;
}
static LRESULT DefWindowProcA(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    assert(hwnd == Window && message && !wp && !lp);
    return 0;
}

#include "wpaprog_client_under_test.h"

/* Model the disconnect caller with the production WkDlgIo and drain decision. */
static void dialogDisconnect(void)
{
    WkMain mainWindow = { &AppIo };
    if (drainEvents(&mainWindow)) mainWindow.io->ok("DISCONNECT");
}

static void WkNewNotice(const char *text, int inTray)
{
    assert(inTray && !Closing && !strcmp(text, failureText));
    ++notices;
    if (reenterNotice) {
        dialogDisconnect();
        comboSelection = 1;
        WindowProc(Window, WM_COMMAND, C_ADAPTER, 0);
        assert(!disconnects && !adapterSwitches && comboSelection == 0);
    }
    if (closeInNotice) WindowProc(Window, WM_ENDSESSION, TRUE, 0);
}

static void ReadStatus(void)
{
    CountPoll();
    StatusState = reportedState;
    if (stopDuringStatusRead) Closing = 1;
}

static void trayUiMessages(void)
{
    WindowProc(Window, MSG_OPEN, 0, 0);
    WindowProc(Window, MSG_TRAY, 0, WM_LBUTTONDBLCLK);
    WindowProc(Window, MSG_TRAY, 0, WM_RBUTTONUP);
}

static BOOL WINAPI notifyIcon(DWORD op, WkTrayData *data)
{
    int addCount;
    assert(data == &Tray && data->hWnd == Window && !adding && !destroyed);
    if (op == 2) {
        ++deletes;
        if (reenterDelete) {
            WindowProc(Window, WM_CLOSE, 0, 0);
            assert(!destroyed);
            WindowProc(Window, WM_COMMAND, ID_EXIT, 0);
            assert(!destroyed);
            WindowProc(Window, WM_COMMAND, ID_OPEN, 0);
            trayUiMessages();
        }
        return TRUE;
    }
    assert(taskbar && !Closing);
    shownIcon = data->hIcon;
    strcpy(shownTip, data->szTip);
    if (op == 1) {
        /* SetState modifies a shown entry; TrayRetry modifies inside its own guard. */
        assert((HasTray || AddingTray) && !strcmp(data->szTip, tip(StateText)));
        ++modifies;
        if (restartDuringModify) {
            restartDuringModify = 0;
            WindowProc(Window, TaskbarMessage, 0, 0);
            assert(!HasTray && TrayRestarted && !posted);
        }
        if (setStateDuringModify) {
            setStateDuringModify = 0;
            SetState("Connected to Cafe.", WKUI_TRAY_ON);
        }
        if (modifyFail) {
            --modifyFail;
            return FALSE;
        }
        if (stopDuringModify) {
            WindowProc(Window, WM_ENDSESSION, TRUE, 0);
            /* The delete and destroy wait for the modify to return. */
            assert(Closing && !destroyed && !deletes);
            trayUiMessages();
        }
        return TRUE;
    }
    assert(op == 0);
    ++adds;
    if (setStateDuringAdd) {
        setStateDuringAdd = 0;
        adding = 1;
        SetState("Connected to Cafe.", WKUI_TRAY_ON);
        adding = 0;
    }
    if (addFail) return FALSE;
    adding = 1;
    if (broadcast) {
        broadcast = 0;
        WindowProc(Window, TaskbarMessage, 0, 0);
        addCount = adds;
        WindowProc(Window, WM_TIMER, ID_TICK, 0);
        assert(adds == addCount);
    }
    if (stopDuringAdd) {
        WindowProc(Window, WM_ENDSESSION, TRUE, 0);
        assert(Closing && !deletes && !destroyed);
    }
    adding = 0;
    return TRUE;
}

static PROC trayProc(void) { return (PROC)notifyIcon; }

static void runPosted(void)
{
    UINT message = posted;
    assert(message == MSG_TRY_TRAY);
    posted = 0;
    WindowProc(Window, message, 0, 0);
}

static void resetTray(void)
{
    Is9x = WantTray = HasTray = Closing = AddingTray = TrayRestarted = TrayMayExist = 0;
    DestroyAfterTrayAdd = 0;
    Ready = Tick = 0;
    Shell = 0;
    NotifyIcon = NULL;
    TaskbarMessage = posted = 0;
    launcherStep = mutexCloses = 0;
    hidden = iconic = ScanCount = listedNetworks = stopDuringScanRead = scanRequests = scanTimers = 0;
    StatusState = WKUI_STATE_UNKNOWN;
    reportedState = WKUI_STATE_NOT_CONNECTED;
    stopDuringStatusRead = 0;
    taskbar = shellLoads = adds = deletes = adding = broadcast = stopDuringAdd = hostStops = 0;
    destroyed = quit = polls = wipes = reenterDelete = 0;
    modifies = stopDuringModify = opensWindow = menus = stateWrites = 0;
    noLoadImage = imageFail = iconFail = imageLoads = iconLoads = shownIcon = 0;
    TrayIcon = TrayStale = modifyFail = addFail = setStateDuringAdd = setStateDuringModify = restartDuringModify = 0;
    shownTip[0] = 0;
    memset(TrayIcons, 0, sizeof(TrayIcons));
    StateText[0] = failureText[0] = 0;
    EventsReady = FailureNotFound = NewShell = 0;
    Sequence = 0;
    eventBatch = savedReply = NULL;
    reenterNotice = closeInNotice = disconnects = selectFails = 0;
    notices = 0;
    AdapterCount = 2;
    AdapterPosition = comboSelection = comboWrites = adapterSwitches = 0;
    ComboMap[0] = 0;
    ComboMap[1] = 1;
    strcpy(Adapters[1].permanent, "000000000002");
}

static void testTray(void)
{
    TrayStart(0x3303);
    assert(!WantTray && !shellLoads && !adds);

    Is9x = Ready = 1;
    TrayStart(0x80000a04UL);
    TrayRetry();
    assert(WantTray && !shellLoads && !adds);
    taskbar = broadcast = 1;
    WindowProc(Window, TaskbarMessage, 0, 0);
    assert(!shellLoads && !adds);
    runPosted();
    assert(shellLoads == 1 && adds == 1 && !HasTray && Tick == 1 && polls == 1);
    runPosted();
    assert(shellLoads == 1 && adds == 2 && HasTray);

    WindowProc(Window, TaskbarMessage, 0, 0);
    stopDuringAdd = 1;
    runPosted();
    assert(Closing && adds == 3 && deletes == 1 && !HasTray && hostStops == 1);
    WindowProc(Window, TaskbarMessage, 0, 0);
    WindowProc(Window, MSG_TRY_TRAY, 0, 0);
    assert(adds == 3 && shellLoads == 1 && !posted);
}

/* 98 SE: the shell broadcasts TaskbarCreated as it finishes starting while it
 * still holds the entry added first; the add of that uID fails, the modify
 * that follows shows the tray again and SetState then modifies it. */
static void testTrayHeldOverRestart(void)
{
    resetTray();
    Is9x = taskbar = 1;
    TrayStart(0x80000a04UL);
    assert(adds == 1 && HasTray && TrayMayExist && !modifies);
    WindowProc(Window, TaskbarMessage, 0, 0);
    assert(!HasTray && posted == MSG_TRY_TRAY);
    addFail = 1;
    runPosted();
    assert(adds == 2 && modifies == 1 && HasTray && !TrayStale);
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(modifies == 2 && shownIcon == 104);

    /* Neither call takes: no tray, the next tick tries again. */
    WindowProc(Window, TaskbarMessage, 0, 0);
    modifyFail = 1;
    runPosted();
    assert(adds == 3 && modifies == 3 && !HasTray);
    SetState("Not connected.", WKUI_TRAY_OFF);
    assert(modifies == 3);
    addFail = 0;

    /* A state set during the fallback modify is kept for the next retry. */
    resetTray();
    Is9x = taskbar = 1;
    TrayStart(0x80000a04UL);
    WindowProc(Window, TaskbarMessage, 0, 0);
    addFail = setStateDuringModify = 1;
    runPosted();
    assert(adds == 2 && modifies == 1 && HasTray && TrayStale && TrayIcon == WKUI_TRAY_ON);
    TrayRetry();
    assert(adds == 2 && modifies == 2 && HasTray && !TrayStale && shownIcon == 104);

    /* A restart during the fallback modify posts a fresh retry. */
    resetTray();
    Is9x = taskbar = 1;
    TrayStart(0x80000a04UL);
    WindowProc(Window, TaskbarMessage, 0, 0);
    addFail = restartDuringModify = 1;
    runPosted();
    assert(adds == 2 && modifies == 1 && !HasTray && posted == MSG_TRY_TRAY);
    addFail = 0;
    runPosted();
    assert(adds == 3 && HasTray);
}

static void testTimerShutdownDuringAdd(void)
{
    resetTray();
    Is9x = Ready = 1;
    TrayStart(0x80000a04UL);
    taskbar = stopDuringAdd = 1;

    WindowProc(Window, WM_TIMER, ID_TICK, 0);

    assert(Closing && adds == 1 && deletes == 1 && !HasTray && hostStops == 1);
    assert(destroyed == 1 && quit == 1 && !Tick && !polls && !posted);
}

static void testShutdownBeforePostedRetry(void)
{
    resetTray();
    Is9x = taskbar = broadcast = 1;
    TrayStart(0x80000a04UL);
    assert(adds == 1 && !HasTray && !deletes && posted == MSG_TRY_TRAY);

    WindowProc(Window, WM_ENDSESSION, TRUE, 0);

    assert(Closing && deletes == 1 && hostStops == 1 && destroyed == 1);
    runPosted();
    assert(adds == 1 && deletes == 1 && !posted);
}

static void testNtShutdownReentry(void)
{
    resetTray();
    taskbar = reenterDelete = 1;
    TrayStart(4);
    assert(!Is9x && HasTray && adds == 1);

    WindowProc(Window, WM_ENDSESSION, TRUE, 0);

    assert(Closing && deletes == 1 && !HasTray && wipes == 1 && !hostStops);
    assert(destroyed == 1 && quit == 1);
}

static void testShutdownDuringModify(void)
{
    resetTray();
    Is9x = taskbar = reenterDelete = stopDuringModify = 1;
    TrayStart(0x80000a04UL);
    assert(!Ready && HasTray);
    trayUiMessages();
    assert(opensWindow == 2 && menus == 1);

    SetState("Starting", WKUI_TRAY_BUSY);

    assert(Closing && modifies == 1 && deletes == 1 && !HasTray);
    assert(hostStops == 1 && destroyed == 1 && quit == 1 && stateWrites == 1);
    assert(opensWindow == 2 && menus == 1);
}

static void testTimerOnlyTaskbar(void)
{
    /* Windows 95's first shell sends no TaskbarCreated: the tick alone adds. */
    resetTray();
    Is9x = Ready = 1;
    TrayStart(0x80000a04UL);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(!shellLoads && !adds && !HasTray && !posted);
    taskbar = 1;
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(shellLoads == 1 && adds == 1 && HasTray && !posted && !Closing);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(shellLoads == 1 && adds == 1 && HasTray);
    WindowProc(Window, WM_ENDSESSION, TRUE, 0);
    assert(Closing && deletes == 1 && !HasTray);
}

/* The tray's icon follows the state: the add shows the state set so far,
 * each SetState shows its own, an unknown value shows OFF. */
static void testTrayIcons(void)
{
    resetTray();
    TrayStart(0x3303);
    assert(!imageLoads && !iconLoads && !TrayIcons[0]);
    SetState("Not connected.", WKUI_TRAY_ON);
    assert(!modifies && !adds);

    resetTray();
    Is9x = taskbar = 1;
    TrayStart(0x80000a04UL);
    assert(imageLoads == 3 && !iconLoads && HasTray && adds == 1 && shownIcon == 102);
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(modifies == 1 && shownIcon == 104 && TrayIcon == WKUI_TRAY_ON);
    SetState("Connecting to Cafe.", WKUI_TRAY_BUSY);
    assert(modifies == 2 && shownIcon == 103);
    SetState("Not connected.", WKUI_TRAY_OFF);
    assert(modifies == 3 && shownIcon == 102);
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    SetState("?", WKUI_TRAY_COUNT);
    assert(modifies == 5 && shownIcon == 102 && TrayIcon == WKUI_TRAY_OFF);
    SetState("?", -1);
    assert(modifies == 6 && shownIcon == 102);

    /* A state set before the shell's tray exists is the one added. */
    resetTray();
    Is9x = Ready = 1;
    TrayStart(0x80000a04UL);
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(!adds && !modifies);
    taskbar = 1;
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(adds == 1 && HasTray && shownIcon == 104);

    /* A state set before the tray starts is kept by TrayStart. */
    resetTray();
    SetState("Looking for networks.", WKUI_TRAY_BUSY);
    taskbar = 1;
    TrayStart(4);
    assert(adds == 1 && shownIcon == 103);

    /* No LoadImageA: the icon of LoadIconA; neither: the system's. */
    resetTray();
    Is9x = taskbar = noLoadImage = 1;
    TrayStart(0x80000a04UL);
    assert(!imageLoads && iconLoads == 3 && shownIcon == 202);
    resetTray();
    Is9x = taskbar = imageFail = iconFail = 1;
    TrayStart(0x80000a04UL);
    assert(imageLoads == 3 && iconLoads == 6 && shownIcon == 32512);
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(modifies == 1 && shownIcon == 32512);
}

/* A failed NIM_MODIFY: the timer modifies again with the newest icon and
 * tip; if the entry is gone it adds it; if both fail it tries again. */
static void testTrayRecovery(void)
{
    resetTray();
    Is9x = Ready = taskbar = 1;
    TrayStart(0x80000a04UL);
    assert(adds == 1 && HasTray && !TrayStale);
    modifyFail = 2;
    SetState("Connecting to Cafe.", WKUI_TRAY_BUSY);
    assert(modifies == 1 && TrayStale && HasTray && shownIcon == 103);
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(modifies == 2 && TrayStale);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 3 && adds == 1 && !TrayStale && HasTray && shownIcon == 104);
    assert(!strcmp(Tray.szTip, tip("Connected to Cafe.")));
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 3 && adds == 1);

    /* The entry is gone: the modify fails again and the add restores it. */
    modifyFail = 2;
    SetState("Not connected.", WKUI_TRAY_OFF);
    assert(TrayStale && modifies == 4);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 5 && adds == 2 && HasTray && !TrayStale && shownIcon == 102);

    /* Both fail: the next tick modifies, then adds, again. */
    modifyFail = 3; addFail = 1;
    SetState("Looking for networks.", WKUI_TRAY_BUSY);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 7 && adds == 3 && !HasTray && TrayStale);
    addFail = 0;
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 8 && adds == 4 && HasTray && !TrayStale && shownIcon == 103);

    /* A stale entry is still deleted at shutdown, once. */
    modifyFail = 1;
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(TrayStale);
    WindowProc(Window, WM_ENDSESSION, TRUE, 0);
    assert(Closing && deletes == 1 && destroyed == 1 && !HasTray);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 9 && adds == 4 && deletes == 1 && !TrayMayExist);

    /* A state set while the retry's add is in the shell is not sent then;
     * the next tick modifies with it. */
    resetTray();
    Is9x = Ready = taskbar = 1;
    TrayStart(0x80000a04UL);
    modifyFail = 2; setStateDuringAdd = 1;
    SetState("Looking for networks.", WKUI_TRAY_BUSY);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 2 && adds == 2 && HasTray && TrayStale && shownIcon == 103);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 3 && adds == 2 && HasTray && !TrayStale && shownIcon == 104);
    assert(!strcmp(Tray.szTip, tip("Connected to Cafe.")));

    /* A newer state set during a successful modify: the next tick sends it. */
    resetTray();
    Is9x = Ready = taskbar = 1;
    TrayStart(0x80000a04UL);
    setStateDuringModify = 1;
    SetState("Connecting to Cafe.", WKUI_TRAY_BUSY);
    assert(modifies == 1 && shownIcon == 103 && !strcmp(shownTip, tip("Connecting to Cafe.")));
    assert(HasTray && TrayStale && !AddingTray);
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 2 && adds == 1 && !TrayStale && shownIcon == 104);
    assert(!strcmp(shownTip, tip("Connected to Cafe.")));

    /* A state set during the retry's failed modify: the add carries its
     * icon and its tip. */
    modifyFail = 2;
    SetState("Not connected.", WKUI_TRAY_OFF);
    assert(modifies == 3 && TrayStale);
    setStateDuringModify = 1;
    WindowProc(Window, WM_TIMER, ID_TICK, 0);
    assert(modifies == 4 && adds == 2 && HasTray && !TrayStale);
    assert(shownIcon == 104 && !strcmp(shownTip, tip("Connected to Cafe.")));

    /* A TaskbarCreated during SetState's modify posts the retry, which adds
     * the entry again with the newest state. */
    resetTray();
    Is9x = Ready = taskbar = 1;
    TrayStart(0x80000a04UL);
    restartDuringModify = 1;
    SetState("Connected to Cafe.", WKUI_TRAY_ON);
    assert(modifies == 1 && !HasTray && posted == MSG_TRY_TRAY && !AddingTray);
    runPosted();
    assert(adds == 2 && HasTray && shownIcon == 104 && !strcmp(shownTip, tip("Connected to Cafe.")));
}

static void testSecondLaunch(void)
{
    int minimized;
    for (minimized = 0; minimized <= 1; ++minimized) {
        resetTray();
        hidden = !minimized;
        iconic = minimized;
        launcherStep = 1;
        assert(secondLaunch(ERROR_ALREADY_EXISTS, MUTEX) == 0);
        assert(launcherStep == 4 && posted == MSG_OPEN && mutexCloses == 1);
    }
}

static void testScanOnOpen(void)
{
    static const int blockedStates[] = {
        WKUI_STATE_CONNECTED, WKUI_STATE_CONNECTING, WKUI_STATE_SCANNING, WKUI_STATE_UNKNOWN
    };
    unsigned i;

    resetTray();
    WindowProc(Window, MSG_INIT, 0, 0);
    assert(scanRequests == 1 && scanTimers == 1);
    WindowProc(Window, WM_TIMER, ID_SCAN, 0);
    assert(scanRequests == 1 && scanTimers == 1);

    resetTray();
    hidden = 1;
    WindowProc(Window, MSG_INIT, 0, 0);
    assert(!scanRequests);
    WindowProc(Window, MSG_TRAY, 0, WM_LBUTTONDBLCLK);
    assert(scanRequests == 1 && scanTimers == 1);

    resetTray();
    WindowProc(Window, MSG_OPEN, 0, 0);
    assert(!scanRequests);
    WindowProc(Window, MSG_INIT, 0, 0);
    assert(scanRequests == 1);

    resetTray();
    listedNetworks = 1;
    WindowProc(Window, MSG_INIT, 0, 0);
    WindowProc(Window, MSG_OPEN, 0, 0);
    assert(!scanRequests);

    resetTray();
    stopDuringScanRead = 1;
    WindowProc(Window, MSG_INIT, 0, 0);
    WindowProc(Window, MSG_OPEN, 0, 0);
    assert(Closing && !scanRequests);

    for (i = 0; i < sizeof(blockedStates) / sizeof(blockedStates[0]); ++i) {
        resetTray();
        reportedState = blockedStates[i];
        WindowProc(Window, MSG_INIT, 0, 0);
        assert(!scanRequests && !scanTimers);

        resetTray();
        hidden = 1;
        WindowProc(Window, MSG_INIT, 0, 0);
        reportedState = blockedStates[i];
        WindowProc(Window, MSG_TRAY, 0, WM_LBUTTONDBLCLK);
        assert(!scanRequests && !scanTimers);
    }

    resetTray();
    hidden = 1;
    reportedState = WKUI_STATE_CONNECTED;
    WindowProc(Window, MSG_INIT, 0, 0);
    reportedState = WKUI_STATE_NOT_CONNECTED;
    WindowProc(Window, MSG_OPEN, 0, 0);
    assert(scanRequests == 1 && scanTimers == 1);

    resetTray();
    hidden = 1;
    WindowProc(Window, MSG_INIT, 0, 0);
    stopDuringStatusRead = 1;
    WindowProc(Window, MSG_OPEN, 0, 0);
    assert(Closing && !scanRequests && !scanTimers);
}

static void setupEventBatch(void)
{
    resetTray();
    NewShell = EventsReady = Ready = hidden = 1;
    eventBatch = "SEQ 1\n1 CTRL-EVENT-NETWORK-NOT-FOUND\n";
}

static void testEventDrain(void)
{
    setupEventBatch();
    reenterNotice = 1;
    dialogDisconnect();
    assert(disconnects == 1 && polls == 1 && notices == 1 && Sequence == 1);
    assert(comboWrites == 1 && FailureNotFound);

    setupEventBatch();
    eventBatch = "SEQ 2\n1 CTRL-EVENT-NETWORK-NOT-FOUND\n"
                 "2 CTRL-EVENT-NETWORK-NOT-FOUND\n";
    closeInNotice = 1;
    dialogDisconnect();
    assert(Closing && destroyed && !disconnects && notices == 1 && Sequence == 0);

    setupEventBatch();
    closeInNotice = 1;
    comboSelection = 1;
    WindowProc(Window, WM_COMMAND, C_ADAPTER, 0);
    assert(Closing && destroyed && !adapterSwitches && !comboWrites);

    setupEventBatch();
    reenterNotice = 1;
    comboSelection = 1;
    lastStale = 0;
    assert(NewShell);
    WindowProc(Window, WM_COMMAND, C_ADAPTER, 0);
    /* The network last joined does not mark a join on the new adapter. */
    assert(lastStale == 1);
    assert(adapterSwitches == 1 && notices == 1 && !FailureNotFound && !failureText[0]);
    assert(polls == 5 && comboWrites == 2 && comboSelection == 1 && AdapterPosition == 1);

    /* A rejected switch puts the combo back on the served adapter. */
    setupEventBatch();
    selectFails = 1;
    comboSelection = 1;
    lastStale = 0;
    WindowProc(Window, WM_COMMAND, C_ADAPTER, 0);
    assert(adapterSwitches == 1 && comboSelection == AdapterPosition && !lastStale);
    selectFails = 0;

    resetTray();
    Ready = comboSelection = 1;
    WindowProc(Window, WM_COMMAND, C_ADAPTER, 0);
    assert(adapterSwitches == 1);

    setupEventBatch();
    assert(DrainEvents() == WKUI_DRAIN_DONE && FailureNotFound && !Reply[0]);
    savedReply = "network id / ssid / bssid / flags\n";
    assert(DrainEvents() == WKUI_DRAIN_DONE && !FailureNotFound && !failureText[0]);
    PutFailure("Save failed.");
    assert(DrainEvents() == WKUI_DRAIN_DONE && !FailureNotFound && notices == 1);
    assert(!strcmp(failureText, "Save failed."));
    assert(AppIo.send("LIST_NETWORKS") && !strcmp(failureText, "Save failed."));
    savedReply = NULL;
    assert(DrainEvents() == WKUI_DRAIN_DONE && FailureNotFound && !Reply[0]);
    savedReply = "network id / ssid / bssid / flags\n";
    assert(AppIo.send("LIST_NETWORKS") && !FailureNotFound && !failureText[0]);

    setupEventBatch();
    PutFailure("Save failed.");
    savedReply = "network id / ssid / bssid / flags\n";
    eventBatch = "SEQ 2\n1 CTRL-EVENT-NETWORK-NOT-FOUND\n"
                 "2 CTRL-EVENT-CONNECTED\n";
    assert(DrainEvents() == WKUI_DRAIN_DONE && Sequence == 2);
    assert(!strcmp(Reply, savedReply) && !notices && !failureText[0]);
}

static void reset(int test)
{
    scenario = test;
    opens = queries = writes = closes = modeChanges = busy = waits = ioFail = 0;
    lastError = ticks = 0;
    queriedDescriptor = NULL;
}

int main(void)
{
    char psk[5];
    char reply[16];
    DWORD bytes;
    int test;

    WifiFixture(psk, 4, 1);
    snprintf(command, sizeof(command), "SET_NETWORK 0 psk %s", psk);
    reset(SYSTEM_OWNER);
    busy = 1;
    assert(pipeRequest(command, reply, sizeof(reply), &bytes));
    assert(opens == 2 && waits == 1 && writes == 1 && closes == 1);
    assert(bytes == 2 && !memcmp(reply, "OK", 2) && lastError == NO_ERROR);

    for (test = OTHER_OWNER; test <= EXPORT_MISSING; ++test) {
        reset(test);
        assert(!pipeRequest(command, reply, sizeof(reply), &bytes));
        assert(!writes && !modeChanges && lastError == ERROR_ACCESS_DENIED);
        assert(opens == (test != EXPORT_MISSING) && closes == opens);
    }

    reset(SYSTEM_OWNER);
    busy = 3;
    assert(!pipeRequest(command, reply, sizeof(reply), &bytes));
    assert(opens == 3 && waits == 2 && !queries && !writes && !closes);
    assert(lastError == ERROR_SEM_TIMEOUT);

    reset(SYSTEM_OWNER);
    ioFail = 1;
    assert(!pipeRequest(command, reply, sizeof(reply), &bytes));
    assert(writes == 1 && closes == 1 && lastError == ERROR_BROKEN_PIPE);

    testTray();
    testTrayHeldOverRestart();
    testTimerShutdownDuringAdd();
    testShutdownBeforePostedRetry();
    testNtShutdownReentry();
    testShutdownDuringModify();
    testTimerOnlyTaskbar();
    testTrayIcons();
    testTrayRecovery();
    testSecondLaunch();
    testScanOnOpen();
    testEventDrain();
    puts("wpaprog client: pipe, tray, window opening and event drain scenarios passed");
    return 0;
}
