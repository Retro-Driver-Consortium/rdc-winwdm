/* Host model of the service, compiled against its actual lifecycle, pipe,
 * trace and control functions by wpaprog_alter.py.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned long DWORD;
typedef long LONG;
typedef int HANDLE, BOOL, SC_HANDLE, SERVICE_STATUS_HANDLE, CRITICAL_SECTION;
#undef NULL
#define NULL 0
typedef char *LPSTR;
typedef DWORD (*THREAD)(void *);
typedef struct {
    DWORD dwServiceType, dwCurrentState, dwControlsAccepted, dwWin32ExitCode;
    DWORD dwServiceSpecificExitCode, dwCheckPoint, dwWaitHint;
} SERVICE_STATUS;
#define WINAPI
#define WKWPA_CALL
#define NO_ERROR 0
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_SERVICE_REQUEST_TIMEOUT 1053
#define ERROR_PIPE_CONNECTED 535
#define ERROR_PIPE_LISTENING 536
#define ERROR_NO_DATA 232
#define ERROR_MORE_DATA 234
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define WAIT_FAILED (~0UL)
#define INFINITE (~0UL)
#define INVALID_HANDLE_VALUE (-1)
#define TRUE 1
#define FALSE 0
#define SERVICE_STOPPED 1
#define SERVICE_START_PENDING 2
#define SERVICE_STOP_PENDING 3
#define SERVICE_RUNNING 4
#define SERVICE_CONTROL_STOP 1
#define SERVICE_CONTROL_SHUTDOWN 5
#define SERVICE_CONTROL_INTERROGATE 4
#define SERVICE_WIN32_OWN_PROCESS 16
#define SERVICE_ACCEPT_STOP 1
#define SERVICE_ACCEPT_SHUTDOWN 4
#define GENERIC_WRITE 2
#define FILE_SHARE_READ 1
#define CREATE_ALWAYS 2
#define FILE_ATTRIBUTE_NORMAL 128
#define WKUI_SERVICE_NAME "WKWPASVC"
#define WKUI_COMMAND_MAX 16
#define WKUI_REPLY_MAX 16
#define WKUI_PIPE_IDLE_MS 5000UL
#define WKUI_STARTING_REPLY "STARTING"
#define WKWPA_OK 0

enum { STOP = 1, HOST_STOP, STARTED, LOG_EVENT, TRACE_THREAD, PIPE_THREAD, HOST_THREAD, PIPE, FILE_HANDLE };
static DWORD lastError, ticks, stoppedError;
static int inDispatcher, events, closes, signals, running, stoppedCount;
static int hostExit, hostStuck, pipeStuck, pipeError, startupWait, runningWait;
static int hostStarts, hostStops, hostStartResult, commandCalls, commandError;
static int pipeMode, requests, drained, drainPolls, disconnected, pipeWrites, stopInDrain;
static int stopInCommand, stopAfterHostExit, stopDuringSignal;
static int fileOpens, fileWrites, registryWait;
static char lastReply[WKUI_REPLY_MAX];
static DWORD WINAPI serve(void *context);
static DWORD WINAPI runHost(void *context);
static DWORD WINAPI writeTrace(void *context);
static void WINAPI control(DWORD code);
static void WKWPA_CALL logLine(const char *, const char *, unsigned long, unsigned long, unsigned long);
static int WkHostCommand(const char *, char *, DWORD, DWORD *);

static DWORD GetCurrentThreadId(void) { return 1; }
static DWORD GetLastError(void) { return lastError; }
static void SetLastError(DWORD error) { lastError = error; }
static DWORD GetTickCount(void) { return ticks; }
static void Sleep(DWORD time) { ticks += time; }
static void InitializeCriticalSection(CRITICAL_SECTION *p) { assert(!*p); *p = 1; }
static void DeleteCriticalSection(CRITICAL_SECTION *p) { assert(*p == 1); *p = 0; }
static void EnterCriticalSection(CRITICAL_SECTION *p) { assert(*p == 1); *p = 2; }
static void LeaveCriticalSection(CRITICAL_SECTION *p) { assert(*p == 2); *p = 1; }
static LONG InterlockedExchange(volatile LONG *p, LONG v) { LONG old = *p; *p = v; return old; }
static void WkWpaSetTrace(void (*sink)(const char *, const char *, DWORD, DWORD, DWORD))
{ assert(sink == logLine); }
static int RegisterServiceCtrlHandlerA(const char *name, void (*handler)(DWORD))
{ assert(!strcmp(name, WKUI_SERVICE_NAME) && handler == control); return 1; }

static BOOL SetServiceStatus(SERVICE_STATUS_HANDLE h, const SERVICE_STATUS *s)
{
    assert(h == 1);
    if (s->dwCurrentState == SERVICE_RUNNING) {
        assert(requests == 0 && !pipeError && !running);
        ++running;
    }
    if (s->dwCurrentState == SERVICE_STOPPED) {
        assert(++stoppedCount == 1);
        stoppedError = s->dwWin32ExitCode;
    }
    return TRUE;
}

static BOOL QueryServiceStatus(SC_HANDLE service, SERVICE_STATUS *s)
{
    assert(service == 1);
    if (registryWait && ticks >= 17500) s->dwCurrentState = SERVICE_STOPPED;
    else if (registryWait && ticks >= 12000) {
        s->dwCheckPoint = 2;
        s->dwWaitHint = 10000;
    }
    return TRUE;
}

static HANDLE CreateEventA(void *attrs, int manual, int initial, const char *name)
{
    assert(!attrs && !initial && !name);
    if (!manual) return LOG_EVENT;
    assert(events < 3);
    return STOP + events++;
}

static HANDLE CreateThread(void *attr, DWORD stack, THREAD entry, void *arg, DWORD flags, DWORD *id)
{
    (void)attr; (void)stack; (void)arg; (void)flags; (void)id;
    if (entry == writeTrace) { assert(inDispatcher); return TRACE_THREAD; }
    if (entry == serve) { assert(!pipeError && !running); return PIPE_THREAD; }
    assert(entry == runHost && running == 1);
    return HOST_THREAD;
}

static HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *attrs,
                          DWORD creation, DWORD flags, void *template)
{
    assert(inDispatcher && !strcmp(path, "C:\\WPASVC.LOG"));
    assert(access == GENERIC_WRITE && share == FILE_SHARE_READ && !attrs);
    assert(creation == CREATE_ALWAYS && flags == FILE_ATTRIBUTE_NORMAL && !template);
    ++fileOpens;
    return FILE_HANDLE;
}

static int SetEvent(HANDLE h);
static DWORD makePipe(void);
static DWORD WaitForMultipleObjects(DWORD count, const HANDLE *handles, int all, DWORD timeout);
static DWORD WaitForSingleObject(HANDLE h, DWORD timeout);

static int CloseHandle(HANDLE h)
{
    assert(h > 0 && !(closes & (1 << h)));
    closes |= 1 << h;
    return TRUE;
}

static int ConnectNamedPipe(HANDLE h, void *ov)
{
    assert(h == PIPE && !ov);
    lastError = requests || !pipeMode ? ERROR_PIPE_LISTENING : ERROR_PIPE_CONNECTED;
    return FALSE;
}
static int DisconnectNamedPipe(HANDLE h)
{
    assert(h == PIPE);
    ++disconnected;
    if (pipeMode == 1 && !(signals & (1 << STOP))) control(SERVICE_CONTROL_STOP);
    return TRUE;
}
static BOOL PeekNamedPipe(HANDLE h, void *buf, DWORD cap, void *read, void *available, void *left)
{
    assert(h == PIPE && !buf && !cap && !read && !available && !left);
    ++drainPolls;
    return !drained;
}
static BOOL ReadFile(HANDLE h, char *out, DWORD cap, DWORD *n, void *ov)
{
    assert(h == PIPE && !ov && cap >= 4 && !requests);
    memcpy(out, "PING", 4);
    *n = 4;
    ++requests;
    return TRUE;
}
static BOOL WriteFile(HANDLE h, const char *in, DWORD size, DWORD *n, void *ov)
{
    assert(!ov);
    if (h == FILE_HANDLE) ++fileWrites;
    else {
        assert(h == PIPE && size < sizeof(lastReply));
        memcpy(lastReply, in, size);
        lastReply[size] = 0;
        ++pipeWrites;
    }
    *n = size;
    return TRUE;
}
static void WkUiWipe(void *p, unsigned n) { memset(p, 0, n); }

static int WkHostStart(void) { ++hostStarts; return hostStartResult; }
static void WkHostStop(void) { ++hostStops; }

#include "wpaprog_service_under_test.h"

static DWORD makePipe(void)
{
    if (pipeError) return 8;
    serverPipe = PIPE;
    return 0;
}

static int SetEvent(HANDLE h)
{
    if (h == STOP && stopDuringSignal) {
        /* At the point of the real handler's SetEvent, teardown must
         * still be excluded and the handle must still be live. */
        assert(statusLock == 2 && !(closes & (1 << STOP)));
        --stopDuringSignal;
    }
    assert(h > 0 && !(closes & (1 << h)));
    signals |= 1 << h;
    return TRUE;
}

static DWORD WaitForMultipleObjects(DWORD count, const HANDLE *handles, int all, DWORD timeout)
{
    assert(handles[0] == STOP && handles[1] == HOST_THREAD && !all && running);
    if (count == 3) {
        assert(handles[2] == STARTED && timeout == 60000);
        ++startupWait;
        return hostExit ? WAIT_OBJECT_0 + 1 : hostStuck == 2 ? WAIT_TIMEOUT : WAIT_OBJECT_0 + 2;
    }
    assert(count == 2 && timeout == INFINITE);
    ++runningWait;
    control(SERVICE_CONTROL_STOP);
    assert(signals & (1 << STOP));
    return WAIT_OBJECT_0;
}

static DWORD WaitForSingleObject(HANDLE h, DWORD timeout)
{
    switch (h) {
    case HOST_STOP:
        assert(hostReady && timeout == INFINITE);
        return WAIT_OBJECT_0;
    case HOST_THREAD:
        assert((signals & (1 << HOST_STOP)) && timeout == 10000);
        return hostStuck ? WAIT_TIMEOUT : WAIT_OBJECT_0;
    case TRACE_THREAD:
        assert(timeout == 1000);
        return WAIT_OBJECT_0;
    case PIPE_THREAD:
        assert(timeout == 10000);
        return pipeStuck ? WAIT_TIMEOUT : WAIT_OBJECT_0;
    case STOP:
        assert(timeout == 20);
        if (drainPolls && stopInDrain) control(SERVICE_CONTROL_STOP);
        if (stopping) return WAIT_OBJECT_0;
        ticks += timeout;
        if (pipeMode == 2 && disconnected) control(SERVICE_CONTROL_STOP);
        return WAIT_TIMEOUT;
    default:
        assert(0);
        return WAIT_FAILED;
    }
}

static int WkHostCommand(const char *cmd, char *out, DWORD cap, DWORD *len)
{
    (void)cmd; (void)cap; (void)len;
    ++commandCalls;
    if (stopInCommand) {
        control(SERVICE_CONTROL_STOP);
        assert(!(signals & (1 << HOST_STOP)));
    }
    strcpy(out, "OK");
    return commandError;
}

static void reset(void)
{
    stopEvent = hostStop = startedEvent = pipeThread = hostThread = 0;
    serverPipe = INVALID_HANDLE_VALUE;
    stopping = hostReady = dispatching = abandoned = 0;
    statusHandle = 1;
    statusLock = 1;
    logLock = logEvent = logThread = logStopping = logHead = logCount = 0;
    hostResult = 0;
    inDispatcher = 1;
    stoppedError = events = closes = signals = running = stoppedCount = 0;
    pipeError = hostExit = hostStuck = pipeStuck = startupWait = runningWait = 0;
    commandCalls = commandError = hostStartResult = hostStarts = hostStops = 0;
    pipeMode = requests = drained = drainPolls = disconnected = pipeWrites = stopInDrain = 0;
    stopInCommand = stopAfterHostExit = stopDuringSignal = 0;
    lastError = ticks = fileOpens = fileWrites = registryWait = 0;
}

static void dispatcher(void)
{
    serviceMain(0, NULL);
    if (stopAfterHostExit) control(SERVICE_CONTROL_STOP);
    assert(!(closes & (1 << STOP)));
    finishService();
    finishTrace();
}

int main(void)
{
    SERVICE_STATUS status = {0};

    reset();
    serveCommand();
    assert(!commandCalls && !strcmp(reply, "STARTING"));
    hostStop = HOST_STOP;
    startedEvent = STARTED;
    runHost(NULL);
    assert(hostStarts == 1 && hostStops == 1 && hostReady && (signals & (1 << STARTED)));
    serveCommand();
    assert(commandCalls == 1 && !strcmp(reply, "OK"));
    commandError = 1;
    serveCommand();
    assert(!strcmp(reply, "FAIL"));

    reset();
    hostStartResult = 2;
    runHost(NULL);
    assert(hostResult == 2 && !hostReady && !hostStops);

    reset();
    stopDuringSignal = 1;
    dispatcher();
    assert(running == 1 && stoppedCount == 1 && !stoppedError && !stopDuringSignal);
    assert(startupWait == 1 && runningWait == 1);
    assert((closes & ((1 << HOST_STOP) | (1 << PIPE) | (1 << STOP))) ==
                     ((1 << HOST_STOP) | (1 << PIPE) | (1 << STOP)));

    reset();
    pipeError = 1;
    dispatcher();
    assert(!running && !pipeThread && !hostThread && stoppedError == 8);

    reset();
    hostExit = stopAfterHostExit = 1;
    hostResult = 2;
    dispatcher();
    assert(running == 1 && stoppedError == 2 && (closes & (1 << STOP)));

    reset();
    hostStuck = 2;
    dispatcher();
    assert(startupWait == 1 && !runningWait && stoppedError == ERROR_SERVICE_REQUEST_TIMEOUT);
    assert(!(closes & ((1 << HOST_STOP) | (1 << HOST_THREAD) | (1 << STOP))));

    reset();
    pipeStuck = 1;
    dispatcher();
    assert(stoppedError == ERROR_SERVICE_REQUEST_TIMEOUT && !disconnected);
    assert(!(closes & ((1 << PIPE) | (1 << PIPE_THREAD))));
    assert((signals & (1 << HOST_STOP)) && (closes & (1 << HOST_THREAD)));

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    serverPipe = PIPE;
    pipeMode = stopInDrain = 1;
    serve(NULL);
    assert(ticks == 0 && requests == 1 && pipeWrites == 1 && !strcmp(lastReply, "STARTING"));
    assert(stopping && drainPolls == 1 && disconnected == 1);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    serverPipe = PIPE;
    pipeMode = 2;
    serve(NULL);
    assert(ticks >= 5000 && ticks < 5100 && disconnected == 1);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    hostReady = stopInCommand = 1;
    serveCommand();
    assert(commandCalls == 1 && (signals & (1 << HOST_STOP)) && !dispatching);

    reset();
    startTrace();
    for (int i = 0; i < 100; ++i) logLine("test", "", 0, 0, 0);
    assert(!fileOpens && !fileWrites && logCount == TRACE_SLOTS);
    logStopping = TRUE;
    writeTrace(NULL);
    assert(fileOpens == 1 && fileWrites == TRACE_SLOTS && !logCount);
    finishTrace();

    reset();
    status.dwCurrentState = SERVICE_STOP_PENDING;
    status.dwCheckPoint = 1;
    status.dwWaitHint = 20000;
    registryWait = 1;
    assert(waitStopped(1, &status) && ticks == 17500);
    ticks = 0;
    status.dwCurrentState = SERVICE_STOP_PENDING;
    status.dwWaitHint = 1000;
    registryWait = 0;
    assert(!waitStopped(1, &status) && ticks == 2000);

    puts("wpaprog service: startup, trace, pipe, stop and installer scenarios passed");
    return 0;
}
