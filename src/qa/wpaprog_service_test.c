/* Host model of the service, compiled against its actual lifecycle, pipe,
 * trace and control functions by wpaprog_alter.py.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>

typedef unsigned long DWORD;
typedef unsigned int UINT;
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
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_FUNCTION 1
#define ERROR_GEN_FAILURE 31
#define ERROR_NOT_SUPPORTED 50
#define ERROR_INVALID_PARAMETER 87
#define ERROR_PIPE_NOT_CONNECTED 233
#define FILE_FLAG_FIRST_PIPE_INSTANCE 0x00080000UL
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
#define GENERIC_ALL 0x10000000UL
#define FILE_GENERIC_READ 0x120089UL
#define FILE_WRITE_DATA 2
#define FILE_WRITE_ATTRIBUTES 0x100
#define FILE_CREATE_PIPE_INSTANCE 4
#define FILE_SHARE_READ 1
#define CREATE_ALWAYS 2
#define MAX_PATH 260
#define LOWORD(value) ((value) & 0xffffU)
#define LOBYTE(value) ((value) & 0xffU)
#define HIBYTE(value) (((value) >> 8) & 0xffU)
#define FILE_ATTRIBUTE_NORMAL 128
#define PIPE_ACCESS_DUPLEX 3
#define PIPE_TYPE_MESSAGE 4
#define PIPE_READMODE_MESSAGE 2
#define PIPE_NOWAIT 1
#define WKSD_INHERIT_NONE 0
#define WKUI_PIPE_NAME "WKWPA test pipe"
#define WKUI_SERVICE_NAME "WKWPASVC"
#define WKUI_COMMAND_MAX 16
#define WKUI_REPLY_MAX 16
#define WKUI_PIPE_IDLE_MS 5000UL
#define WKUI_STARTING_REPLY "STARTING"
#define WKWPA_OK 0

enum { STOP = 1, HOST_STOP, STARTED, LOG_EVENT, TRACE_THREAD, PIPE_THREAD,
       PIPE_THREAD2, HOST_THREAD, PIPE, PIPE2, FILE_HANDLE, READY };
typedef struct { char sd[1]; void *systemSid; } WkWpaSd;
typedef struct {
    DWORD nLength;
    void *lpSecurityDescriptor;
    BOOL bInheritHandle;
} SECURITY_ATTRIBUTES;
static const int sdOps;
static int WkWpaBuildSd(const int *ops, WkWpaSd *sd, DWORD systemMask, DWORD adminsMask, int inherit)
{
    assert(ops == &sdOps && sd && systemMask == GENERIC_ALL && !inherit);
    assert(adminsMask == (FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES));
    assert(!(adminsMask & FILE_CREATE_PIPE_INSTANCE));
    sd->systemSid = sd;
    return TRUE;
}
static int ownerSet;
static BOOL SetSecurityDescriptorOwner(void *descriptor, void *sid, BOOL defaulted)
{
    assert(descriptor == sid && !defaulted);
    ownerSet = 1;
    return TRUE;
}
static void WkWpaFreeSd(const int *ops, WkWpaSd *sd) { assert(ops == &sdOps && sd); }
static DWORD lastError, ticks, stoppedError;
static int inDispatcher, events, closes, signals, running, stoppedCount;
static int pipeCreates, serverStarts, threadError, waitAll, delayedWait;
static int firstFlagError, pipeAttempts, connectFailure, earlyExit, lateFailure, probeListener;
static int traceStuck, connectCalls, recoverLate, renewStuck;
static DWORD workerExit[2], processExit;
static jmp_buf processEnd;
static int busy[2], clients, overlap, recycle;
static HANDLE clientPipe;
static int hostExit, hostStuck, pipeStuck, pipeError, startupWait, runningWait;
static int hostStarts, hostStops, hostStartResult, commandCalls, commandError;
static int pipeMode, requests, drained, drainPolls, disconnected, pipeWrites, stopInDrain;
static int stopInCommand, stopAfterHostExit, stopDuringSignal;
static int fileOpens, fileWrites, registryWait;
static char lastReply[WKUI_REPLY_MAX];
static DWORD WINAPI serve(void *context);
static void checkServeArg(void *arg, int index);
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
/* NT 3.x reports the sign of the incremented value. */
static inline LONG InterlockedIncrement(volatile LONG *p)
{
    LONG value = ++*p;
    return (value > 0) - (value < 0);
}
static HANDLE GetCurrentProcess(void) { return -2; }
static BOOL TerminateProcess(HANDLE process, DWORD error)
{
    assert(process == -2 && !stoppedCount);
    processExit = error;
    longjmp(processEnd, 1);
}
static void ExitProcess(DWORD error) { (void)error; assert(0); }
static BOOL GetExitCodeThread(HANDLE thread, DWORD *error)
{
    assert(thread == PIPE_THREAD || thread == PIPE_THREAD2 || thread == HOST_THREAD);
    *error = thread == HOST_THREAD ? (renewStuck ? ERROR_SERVICE_REQUEST_TIMEOUT : NO_ERROR) :
                                    workerExit[thread - PIPE_THREAD];
    return TRUE;
}
static void WkWpaSetTrace(void (*sink)(const char *, const char *, DWORD, DWORD, DWORD))
{ assert(sink == logLine); }
static int RegisterServiceCtrlHandlerA(const char *name, void (*handler)(DWORD))
{ assert(!strcmp(name, WKUI_SERVICE_NAME) && handler == control); return 1; }

static BOOL SetServiceStatus(SERVICE_STATUS_HANDLE h, const SERVICE_STATUS *s)
{
    assert(h == 1);
    if (s->dwCurrentState == SERVICE_RUNNING) {
        assert(requests == 0 && !pipeError && !running && pipeCreates == 2 && serverStarts == 2);
        assert((signals & (1 << READY)) && !workerExit[0] && !workerExit[1]);
        ++running;
    }
    if (s->dwCurrentState == SERVICE_STOPPED) {
        assert(++stoppedCount == 1);
        assert(!(signals & (1 << STOP)) || (closes & (1 << TRACE_THREAD)));
        if (pipeCreates && pipeError != 1) assert(closes & (1 << PIPE));
        if (pipeCreates == 2 && !pipeError) assert(closes & (1 << PIPE2));
        assert(fileWrites);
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
    assert(events < 4);
    return events == 3 ? (++events, READY) : STOP + events++;
}

static HANDLE CreateThread(void *attr, DWORD stack, THREAD entry, void *arg, DWORD flags, DWORD *id)
{
    (void)attr; (void)stack; (void)arg; (void)flags; (void)id;
    if (entry == writeTrace) { assert(inDispatcher); return TRACE_THREAD; }
    if (entry == serve) {
        assert(!pipeError && !running && arg && pipeCreates == 2 && serverStarts < 2);
        checkServeArg(arg, serverStarts);
        if (++serverStarts == threadError) {
            lastError = ERROR_NOT_ENOUGH_MEMORY;
            return 0;
        }
        return PIPE_THREAD + serverStarts - 1;
    }
    assert(entry == runHost && running == 1);
    return HOST_THREAD;
}

static const char *windowsDirectory = "D:\\WINNT";
static const char *tracePath = "D:\\WINNT\\WPASVC.LOG";

static unsigned GetWindowsDirectoryA(char *path, unsigned capacity)
{
    unsigned length;
    if (!windowsDirectory) return 0;
    length = (unsigned)strlen(windowsDirectory);
    if (length >= capacity) return length + 1;
    memcpy(path, windowsDirectory, length + 1);
    return length;
}

static HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *attrs,
                          DWORD creation, DWORD flags, void *template)
{
    assert(inDispatcher && !strcmp(path, tracePath));
    assert(access == GENERIC_WRITE && share == FILE_SHARE_READ && !attrs);
    assert(creation == CREATE_ALWAYS && flags == FILE_ATTRIBUTE_NORMAL && !template);
    ++fileOpens;
    return FILE_HANDLE;
}

static HANDLE CreateNamedPipeA(const char *name, DWORD access, DWORD mode,
    DWORD instances, DWORD output, DWORD input, DWORD timeout, SECURITY_ATTRIBUTES *attrs)
{
    DWORD expected = PIPE_ACCESS_DUPLEX;
    if (!pipeAttempts++) expected |= FILE_FLAG_FIRST_PIPE_INSTANCE;
    assert(ownerSet && !strcmp(name, WKUI_PIPE_NAME) && access == expected);
    if (access & FILE_FLAG_FIRST_PIPE_INSTANCE && firstFlagError) {
        lastError = firstFlagError;
        return INVALID_HANDLE_VALUE;
    }
    assert(mode == (PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT));
    assert(instances == 2 && output == WKUI_REPLY_MAX && input == WKUI_COMMAND_MAX && !timeout);
    assert(attrs && attrs->nLength == sizeof(*attrs) && attrs->lpSecurityDescriptor &&
           !attrs->bInheritHandle && pipeCreates < 2);
    if (++pipeCreates == pipeError) {
        lastError = ERROR_NOT_ENOUGH_MEMORY;
        return INVALID_HANDLE_VALUE;
    }
    return PIPE + pipeCreates - 1;
}

static int SetEvent(HANDLE h);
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
    assert((h == PIPE || h == PIPE2) && !ov);
    if (h == PIPE && recycle && disconnected) {
        assert(busy[0]);
        busy[0] = 0;
        control(SERVICE_CONTROL_STOP);
        return TRUE;
    }
    ++connectCalls;
    assert(connectCalls < 30);
    if (connectFailure == h) {
        lastError = ERROR_INVALID_PARAMETER;
        return FALSE;
    }
    lastError = h == clientPipe ? ERROR_PIPE_CONNECTED : ERROR_PIPE_LISTENING;
    return FALSE;
}
static int DisconnectNamedPipe(HANDLE h)
{
    assert(h == PIPE || h == PIPE2);
    ++disconnected;
    if (h == clientPipe) clientPipe = 0;
    if (pipeMode == 1 && !recycle && !(signals & (1 << STOP))) control(SERVICE_CONTROL_STOP);
    return TRUE;
}
static BOOL PeekNamedPipe(HANDLE h, void *buf, DWORD cap, void *read, void *available, void *left)
{
    assert((h == PIPE || h == PIPE2) && !buf && !cap && !read && !available && !left);
    ++drainPolls;
    return !drained;
}
static BOOL ReadFile(HANDLE h, char *out, DWORD cap, DWORD *n, void *ov)
{
    assert(h == clientPipe && !ov && cap >= 4);
    if (pipeMode == 3) {
        lastError = ERROR_NO_DATA;
        return FALSE;
    }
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
        assert((h == PIPE || h == PIPE2) && size < sizeof(lastReply));
        memcpy(lastReply, in, size);
        lastReply[size] = 0;
        ++pipeWrites;
    }
    *n = size;
    return TRUE;
}
static void WkUiWipe(void *p, unsigned n) { memset(p, 0, n); }

static int WkHostStart(void) { ++hostStarts; return hostStartResult; }
static int WkHostStop(void) { ++hostStops; return !renewStuck; }

#include "wpaprog_service_under_test.h"

static void checkServeArg(void *arg, int index) { assert(arg == &pipes[index]); }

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
    if (all) {
        assert(handles == pipeThreads && count == (threadError ? 1U : 2U));
        assert(handles[0] == PIPE_THREAD && timeout == 10000);
        if (count == 2) assert(handles[1] == PIPE_THREAD2);
        ++waitAll;
        return pipeStuck ? WAIT_TIMEOUT : WAIT_OBJECT_0;
    }
    assert(handles[0] == STOP && handles[1] == PIPE_THREAD && handles[2] == PIPE_THREAD2);
    if (handles[3] == READY) {
        assert(count == 4 && timeout == 10000 && !running);
        /* Run a listener through the first connect. A normal listener is
         * parked at the poll until the service does the rest of its work. */
        probeListener = 1;
        for (unsigned i = 0; i < 2; ++i) {
            if (earlyExit == (int)i + 1) return WAIT_OBJECT_0 + 1 + i;
            workerExit[i] = serve(&pipes[i]);
            if (workerExit[i]) return WAIT_OBJECT_0 + 1 + i;
            if (i == 0) assert(!(signals & (1 << READY)));
        }
        probeListener = 0;
        return signals & (1 << READY) ? WAIT_OBJECT_0 + 3 : WAIT_TIMEOUT;
    }
    assert(handles[3] == HOST_THREAD && running);
    if (count == 5) {
        assert(handles[4] == STARTED && timeout == 60000);
        if (!startupWait++) {
            if (hostStuck || recoverLate) ticks += timeout;
            return hostExit ? WAIT_OBJECT_0 + 3 : hostStuck || recoverLate ?
                WAIT_TIMEOUT : WAIT_OBJECT_0 + 4;
        }
        ++delayedWait;
        PipeInstance *listener = &pipes[handles[2] - PIPE_THREAD];
        serveCommand(listener);
        assert(!strcmp(listener->reply, WKUI_STARTING_REPLY));
        assert(!commandCalls && !(closes & ((1 << PIPE) | (1 << PIPE2))));
        if (!recoverLate) return WAIT_TIMEOUT;
        hostReady = 1;
        return WAIT_OBJECT_0 + 4;
    }
    assert(count == 4 && timeout == INFINITE);
    ++runningWait;
    if (recoverLate) {
        serveCommand(&pipes[0]);
        assert(commandCalls == 1 && !strcmp(pipes[0].reply, "OK"));
    }
    if (lateFailure) {
        connectFailure = PIPE2;
        workerExit[1] = serve(&pipes[1]);
        assert(workerExit[1]);
        return WAIT_OBJECT_0 + 2;
    }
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
        return hostStuck == 2 ? WAIT_TIMEOUT : WAIT_OBJECT_0;
    case TRACE_THREAD:
        assert(timeout == 1000 && logStopping);
        if (traceStuck) return WAIT_TIMEOUT;
        if (logCount) writeTrace(NULL);
        assert(!logCount);
        return WAIT_OBJECT_0;
    case STOP:
        assert(timeout == 20);
        if (probeListener) return WAIT_OBJECT_0;
        if (drainPolls && stopInDrain) control(SERVICE_CONTROL_STOP);
        if (stopping) return WAIT_OBJECT_0;
        ticks += timeout;
        if ((pipeMode == 2 || pipeMode == 3) && disconnected) control(SERVICE_CONTROL_STOP);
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
    if (overlap && commandCalls == 1) {
        assert(dispatching == 1 && !stopping);
        busy[0] = 1;
        assert(pipes[1].pipe == PIPE2 && !busy[1]);
        clientPipe = PIPE2;
        ++clients;
        serve(&pipes[1]);
        assert(dispatching == 1 && pipeWrites == 0 && !(signals & (1 << HOST_STOP)));
    }
    if (stopInCommand) {
        control(SERVICE_CONTROL_STOP);
        assert(!(signals & (1 << HOST_STOP)));
    }
    strcpy(out, "OK");
    return commandError;
}

static void reset(void)
{
    stopEvent = hostStop = startedEvent = hostThread = listenersReady = 0;
    memset(&serviceStatus, 0, sizeof(serviceStatus));
    memset(pipes, 0, sizeof(pipes));
    memset(pipeThreads, 0, sizeof(pipeThreads));
    pipeCreates = serverStarts = threadError = waitAll = delayedWait = 0;
    busy[0] = busy[1] = clients = overlap = recycle = 0;
    clientPipe = 0;
    stopping = hostReady = dispatching = finalizing = 0;
    ownerSet = firstFlagError = pipeAttempts = connectFailure = earlyExit = lateFailure = probeListener = 0;
    workerExit[0] = workerExit[1] = processExit = 0;
    traceStuck = connectCalls = recoverLate = renewStuck = 0;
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
    if (setjmp(processEnd)) return;
    serviceMain(0, NULL);
    control(SERVICE_CONTROL_INTERROGATE);
    if (stopAfterHostExit) control(SERVICE_CONTROL_STOP);
    assert(!(closes & (1 << STOP)));
    finishService();
}

static void testServiceImagePath(void)
{
    static const char plain[] = "C:\\WINNT\\WINWDM\\NDIS\\WKWPASVC.EXE";
    static const char spaces[] = "C:\\WINNT\\WIN WDM\\NDIS\\WKWPASVC.EXE";
    static const char quote[] = "C:\\WINNT\\WIN\"WDM\\NDIS\\WKWPASVC.EXE";
    static const char tab[] = "C:\\WINNT\\WIN\tWDM\\NDIS\\WKWPASVC.EXE";
    static const char quoted[] = "\"C:\\WINNT\\WIN WDM\\NDIS\\WKWPASVC.EXE\"";
    static const DWORD early[] = {3 | (10UL << 8), 3 | (50UL << 8)};
    static const DWORD later[] = {3 | (51UL << 8), 4, 5 | (2UL << 8)};
    char path[MAX_PATH + 2];
    unsigned i;

    for (i = 0; i < sizeof(early) / sizeof(early[0]); ++i) {
        memcpy(path + 1, plain, sizeof(plain) - 1);
        path[sizeof(plain)] = 'x';
        assert(serviceImagePath(path, sizeof(plain) - 1, early[i]) == path + 1);
        assert(!strcmp(path + 1, plain));
        memcpy(path + 1, spaces, sizeof(spaces));
        assert(!serviceImagePath(path, sizeof(spaces) - 1, early[i]));
        memcpy(path + 1, quote, sizeof(quote));
        assert(!serviceImagePath(path, sizeof(quote) - 1, early[i]));
        memcpy(path + 1, tab, sizeof(tab));
        assert(!serviceImagePath(path, sizeof(tab) - 1, early[i]));
    }
    for (i = 0; i < sizeof(later) / sizeof(later[0]); ++i) {
        memcpy(path + 1, spaces, sizeof(spaces));
        assert(serviceImagePath(path, sizeof(spaces) - 1, later[i]) == path);
        assert(!strcmp(path, quoted));
    }
    assert(!serviceImagePath(path, 0, early[0]));
    assert(!serviceImagePath(path, MAX_PATH, later[0]));
}

int main(void)
{
    SERVICE_STATUS status = {0};

    testServiceImagePath();
    reset();
    serveCommand(&pipes[0]);
    assert(!commandCalls && !strcmp(pipes[0].reply, "STARTING"));
    hostStop = HOST_STOP;
    startedEvent = STARTED;
    runHost(NULL);
    assert(hostStarts == 1 && hostStops == 1 && hostReady && (signals & (1 << STARTED)));
    serveCommand(&pipes[0]);
    assert(commandCalls == 1 && !strcmp(pipes[0].reply, "OK"));
    commandError = 1;
    serveCommand(&pipes[0]);
    assert(!strcmp(pipes[0].reply, "FAIL"));

    reset();
    hostStartResult = 2;
    runHost(NULL);
    assert(hostResult == 2 && !hostReady && hostStops == 1);

    reset();
    stopDuringSignal = 1;
    dispatcher();
    assert(running == 1 && stoppedCount == 1 && !stoppedError && !stopDuringSignal);
    assert(startupWait == 1 && runningWait == 1 && waitAll == 1);
    assert((closes & ((1 << HOST_STOP) | (1 << PIPE) | (1 << PIPE2) | (1 << STOP))) ==
                     ((1 << HOST_STOP) | (1 << PIPE) | (1 << PIPE2) | (1 << STOP)));

    reset();
    pipeError = 1;
    dispatcher();
    assert(!running && !pipeThreads[0] && !hostThread && stoppedError == 8);

    reset();
    pipeError = 2;
    dispatcher();
    assert(!running && !serverStarts && !hostThread && stoppedError == 8);
    assert((closes & (1 << PIPE)) && !(closes & (1 << PIPE2)));

    reset();
    threadError = 2;
    dispatcher();
    assert(!running && !hostThread && stoppedError == 8 && waitAll == 1);
    assert(closes & (1 << PIPE_THREAD));
    assert((closes & ((1 << PIPE) | (1 << PIPE2))) == ((1 << PIPE) | (1 << PIPE2)));

    reset();
    hostExit = stopAfterHostExit = 1;
    hostResult = 2;
    dispatcher();
    assert(running == 1 && stoppedError == 2 && (closes & (1 << STOP)));

    reset();
    recoverLate = 1;
    dispatcher();
    assert(startupWait == 2 && delayedWait == 1 && runningWait == 1 && !stoppedError);

    reset();
    hostStuck = 1;
    dispatcher();
    assert(startupWait == 2 && delayedWait == 1 && !runningWait);
    assert(stoppedCount == 1 && stoppedError == ERROR_SERVICE_REQUEST_TIMEOUT);

    reset();
    hostStuck = 2;
    dispatcher();
    assert(processExit == ERROR_SERVICE_REQUEST_TIMEOUT && !stoppedCount);
    assert(!(closes & ((1 << HOST_STOP) | (1 << HOST_THREAD) | (1 << STOP) | (1 << LOG_EVENT))));

    reset();
    pipeStuck = 1;
    dispatcher();
    assert(processExit == ERROR_SERVICE_REQUEST_TIMEOUT && !stoppedCount && !disconnected);
    assert(!(closes & ((1 << PIPE) | (1 << PIPE2) | (1 << PIPE_THREAD) | (1 << PIPE_THREAD2))));
    assert((signals & (1 << HOST_STOP)) && (closes & (1 << HOST_THREAD)));

    reset();
    renewStuck = 1;
    hostStop = HOST_STOP;
    startedEvent = STARTED;
    assert(runHost(NULL) == ERROR_SERVICE_REQUEST_TIMEOUT);
    dispatcher();
    assert(processExit == ERROR_SERVICE_REQUEST_TIMEOUT && !stoppedCount);
    assert(!(closes & ((1 << PIPE) | (1 << PIPE2) | (1 << LOG_EVENT))));

    reset();
    traceStuck = 1;
    dispatcher();
    assert(processExit == ERROR_SERVICE_REQUEST_TIMEOUT && !stoppedCount);
    assert(!(closes & ((1 << LOG_EVENT) | (1 << TRACE_THREAD))));

    reset();
    firstFlagError = ERROR_INVALID_PARAMETER;
    dispatcher();
    assert(pipeAttempts == 3 && running == 1 && !stoppedError);

    reset();
    firstFlagError = ERROR_ACCESS_DENIED;
    dispatcher();
    assert(pipeAttempts == 1 && !running && stoppedError == ERROR_ACCESS_DENIED);

    reset();
    connectFailure = PIPE2;
    dispatcher();
    assert(!running && !hostThread && stoppedError == ERROR_INVALID_PARAMETER);
    assert(connectCalls == 2);

    reset();
    earlyExit = 2;
    dispatcher();
    assert(!running && !hostThread && stoppedError == ERROR_GEN_FAILURE);

    reset();
    lateFailure = 1;
    dispatcher();
    assert(running == 1 && stoppedError == ERROR_INVALID_PARAMETER);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    listenersReady = READY;
    pipes[0].pipe = clientPipe = PIPE;
    pipeMode = stopInDrain = 1;
    serve(&pipes[0]);
    assert(ticks == 0 && requests == 1 && pipeWrites == 1 && !strcmp(lastReply, "STARTING"));
    assert(stopping && drainPolls == 1 && disconnected == 1);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    listenersReady = READY;
    pipes[0].pipe = clientPipe = PIPE;
    pipeMode = 2;
    serve(&pipes[0]);
    assert(ticks >= 5000 && ticks < 5100 && disconnected == 1);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    listenersReady = READY;
    pipes[0].pipe = clientPipe = PIPE;
    pipeMode = 3;
    serve(&pipes[0]);
    assert(ticks >= 5000 && ticks < 5100 && !pipeWrites && disconnected == 1);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    listenersReady = READY;
    pipes[0].pipe = clientPipe = PIPE;
    busy[0] = recycle = drained = pipeMode = 1;
    serve(&pipes[0]);
    assert(ticks == 0 && !busy[0] && stoppedError == 0 && !closes);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    listenersReady = READY;
    assert(!makePipes());
    clientPipe = PIPE;
    hostReady = stopInCommand = overlap = 1;
    serve(&pipes[0]);
    assert(clients == 1 && commandCalls == 2 && disconnected == 2 && !dispatching);
    assert((signals & (1 << HOST_STOP)) && !closes);

    reset();
    stopEvent = STOP;
    hostStop = HOST_STOP;
    hostReady = stopInCommand = 1;
    serveCommand(&pipes[0]);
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
    startTrace();
    logStopping = TRUE;
    windowsDirectory = NULL;
    assert(!writeTrace(NULL) && !fileOpens);
    {
        char longDirectory[MAX_PATH + 1], fittingPath[MAX_PATH];
        memset(longDirectory, 'x', sizeof(longDirectory));
        longDirectory[MAX_PATH] = 0;
        windowsDirectory = longDirectory;
        assert(!writeTrace(NULL) && !fileOpens);
        longDirectory[MAX_PATH - sizeof("\\WPASVC.LOG") + 1] = 0;
        assert(!writeTrace(NULL) && !fileOpens);
        longDirectory[MAX_PATH - sizeof("\\WPASVC.LOG")] = 0;
        strcpy(fittingPath, longDirectory);
        strcat(fittingPath, "\\WPASVC.LOG");
        tracePath = fittingPath;
        assert(!writeTrace(NULL) && fileOpens == 1);
    }
    finishTrace();

    reset();
    startTrace();
    logStopping = TRUE;
    windowsDirectory = "D:\\";
    tracePath = "D:\\WPASVC.LOG";
    assert(!writeTrace(NULL) && fileOpens == 1);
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
