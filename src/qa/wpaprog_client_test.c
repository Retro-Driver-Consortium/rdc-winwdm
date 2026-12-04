/* Host model of the GUI's NT pipe transaction and tray lifecycle.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned long DWORD, SECURITY_INFORMATION, *LPDWORD;
typedef unsigned UINT, WPARAM;
typedef long LPARAM, LRESULT;
typedef int HWND, HICON;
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
#define IDI_APPLICATION 32512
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
#define WKUI_PIPE_NAME "pipe"

enum { PIPE = 1, ADVAPI, KERNEL, SHELL, CLIENT_WINDOW, TASKBAR };
enum { T_TITLE, C_STATE };
static const char *const Text[] = {"Wireless networks"};
static HWND Window = CLIENT_WINDOW;
static char StateText[160];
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
    assert(!strcmp(input, "SET_NETWORK 0 psk mock") && size == strlen(input));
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
    assert(!strcmp(name, "KERNEL32.DLL"));
    return KERNEL;
}

static PROC trayProc(void);

static PROC GetProcAddress(HMODULE module, const char *name)
{
    if (module == ADVAPI) {
        if (!strcmp(name, "GetKernelObjectSecurity"))
            return scenario == EXPORT_MISSING ? NULL : (PROC)querySecurity;
        if (!strcmp(name, "GetSecurityDescriptorOwner")) return (PROC)queryOwner;
        assert(!strcmp(name, "EqualSid"));
        return (PROC)equalSid;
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
    assert(!strcmp(name, "Shell_TrayWnd") && !title);
    return taskbar ? TASKBAR : 0;
}

static HMODULE LoadLibraryA(const char *name)
{
    assert(!strcmp(name, "shell32.dll") && taskbar);
    ++shellLoads;
    return SHELL;
}

static HICON LoadIconA(void *instance, int icon)
{
    assert(!instance && icon == IDI_APPLICATION);
    return icon;
}

static UINT RegisterWindowMessageA(const char *name)
{
    assert(!strcmp(name, "TaskbarCreated"));
    return 0xc000;
}

static BOOL PostMessageA(HWND hwnd, UINT message, unsigned wp, long lp)
{
    assert(hwnd == Window && !wp && !lp && !posted && !adding);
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
    return TRUE;
}

static BOOL IsIconic(HWND hwnd)
{
    assert(hwnd == Window && !destroyed);
    return FALSE;
}

static void Events(void)
{
    assert(!destroyed && !hostStops);
    ++polls;
}

static void ReadAdapters(void) { Events(); }
static void ReadSaved(void) { Events(); }
static void ReadScan(void) { Events(); }
static void ReadStatus(void) { Events(); }
static void SetTimer(HWND hwnd, unsigned id, UINT interval, void *callback)
{
    assert(hwnd == Window && id && interval && !callback && !destroyed);
}

static int CreateControls(void) { return TRUE; }
static void Open(void) { assert(!Closing && !destroyed); ++opensWindow; }
static void Command(WPARAM wp) { (void)wp; assert(!Closing); }
static void TrayMenu(void) { assert(!Closing && !destroyed); ++menus; }
static void ShowWindow(HWND hwnd, int how)
{
    assert(!Closing && hwnd == Window && how == SW_HIDE);
}

static void Put(int id, const char *text)
{
    assert(!Closing && !destroyed && id == C_STATE && text == StateText);
    ++stateWrites;
}
static LRESULT DefWindowProcA(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    assert(hwnd == Window && message && !wp && !lp);
    return 0;
}

#include "wpaprog_client_under_test.h"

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
    if (op == 1) {
        assert(HasTray && !strcmp(data->szTip, StateText));
        ++modifies;
        if (stopDuringModify) {
            WindowProc(Window, WM_ENDSESSION, TRUE, 0);
            assert(Closing && destroyed == 1);
            trayUiMessages();
        }
        return TRUE;
    }
    assert(op == 0);
    ++adds;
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
    taskbar = shellLoads = adds = deletes = adding = broadcast = stopDuringAdd = hostStops = 0;
    destroyed = quit = polls = wipes = reenterDelete = 0;
    modifies = stopDuringModify = opensWindow = menus = stateWrites = 0;
    StateText[0] = 0;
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

    SetState("Starting");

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

static void reset(int test)
{
    scenario = test;
    opens = queries = writes = closes = modeChanges = busy = waits = ioFail = 0;
    lastError = ticks = 0;
    queriedDescriptor = NULL;
}

int main(void)
{
    static const char command[] = "SET_NETWORK 0 psk mock";
    char reply[16];
    DWORD bytes;
    int test;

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
    testTimerShutdownDuringAdd();
    testShutdownBeforePostedRetry();
    testNtShutdownReentry();
    testShutdownDuringModify();
    testTimerOnlyTaskbar();
    puts("wpaprog client: pipe and tray lifecycle scenarios passed");
    return 0;
}
