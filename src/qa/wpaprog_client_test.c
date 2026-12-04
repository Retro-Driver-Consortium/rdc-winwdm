/* Host model of the GUI's NT pipe transaction and tray lifecycle.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned long DWORD, SECURITY_INFORMATION, *LPDWORD;
typedef unsigned UINT;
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
#define WM_APP 0x8000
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
enum { T_TITLE };
static const char *const Text[] = {"Wireless networks"};
static HWND Window = CLIENT_WINDOW;
static char StateText[160];
static int Is9x, WantTray, HasTray, Closing, AddingTray, TrayRestarted;
static HMODULE Shell;
static UINT TaskbarMessage;
static int taskbar, shellLoads, adds, deletes, adding, broadcast, stopDuringAdd, hostStops;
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
static void WipeJoin(void) {}
static void WkHostStop(void) { ++hostStops; }

#include "wpaprog_client_under_test.h"

static BOOL WINAPI notifyIcon(DWORD op, WkTrayData *data)
{
    assert(data == &Tray && data->hWnd == Window && !adding);
    if (op == 2) {
        ++deletes;
        return TRUE;
    }
    assert(op == 0 && taskbar && !Closing);
    ++adds;
    adding = 1;
    if (broadcast) {
        broadcast = 0;
        assert(TrayMessage(Window, TaskbarMessage));
        TrayRetry();  /* A timer dispatched inside the synchronous shell call. */
    }
    if (stopDuringAdd) Shutdown();
    adding = 0;
    return TRUE;
}

static PROC trayProc(void) { return (PROC)notifyIcon; }

static void runPosted(void)
{
    UINT message = posted;
    assert(message == MSG_TRY_TRAY);
    posted = 0;
    assert(TrayMessage(Window, message));
}

static void testTray(void)
{
    TrayStart(0x3303);
    assert(!WantTray && !shellLoads && !adds);

    Is9x = 1;
    TrayStart(0x80000a04UL);
    TrayRetry();
    assert(WantTray && !shellLoads && !adds);
    taskbar = broadcast = 1;
    assert(TrayMessage(Window, TaskbarMessage));
    assert(!shellLoads && !adds);
    runPosted();
    assert(shellLoads == 1 && adds == 1 && !HasTray);
    runPosted();
    assert(shellLoads == 1 && adds == 2 && HasTray);

    assert(TrayMessage(Window, TaskbarMessage));
    stopDuringAdd = 1;
    runPosted();
    assert(Closing && adds == 3 && deletes == 1 && !HasTray && hostStops == 1);
    assert(TrayMessage(Window, TaskbarMessage));
    assert(TrayMessage(Window, MSG_TRY_TRAY));
    TrayRetry();
    assert(adds == 3 && shellLoads == 1 && !posted);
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
    puts("wpaprog client: pipe and tray lifecycle scenarios passed");
    return 0;
}
