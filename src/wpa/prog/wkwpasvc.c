/* wkwpasvc.c - WKWPASVC.EXE, the LocalSystem supplicant service of the NT
 * family (record 0036, section 3.6): "reg" and "unreg" for the installer, and
 * the named pipe the window reaches the supplicant by, open to LocalSystem and
 * the Administrators group alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <winsvc.h>
#include "wkrt.h"
#include "wkwpahost.h"
#include "wkwpasd.h"

static CRITICAL_SECTION logLock;
#define TRACE_SLOTS 64
#define TRACE_LIMIT (256UL * 1024)
static HANDLE logEvent, logThread;
static unsigned logHead, logCount;
static BOOL logStopping;
static struct {
    DWORD size;
    char text[256];
} logQueue[TRACE_SLOTS];

static void WKWPA_CALL logLine(const char *message, const char *detail,
    unsigned long a, unsigned long b, unsigned long c)
{
    static const char digits[] = "0123456789abcdef";
    char line[256], *end = line, *limit = line + sizeof(line) - 32;
    DWORD saved = GetLastError();
    unsigned long fields[3];
    unsigned i, slot;
    int bit;

    if (!logThread) return;
    fields[0] = a; fields[1] = b; fields[2] = c;
    while (*message && end < limit) *end++ = *message++;
    *end++ = ' ';
    while (*detail && end < limit) *end++ = *detail++;
    for (i = 0; i < 3; ++i) {
        *end++ = ' ';
        for (bit = 28; bit >= 0; bit -= 4)
            *end++ = digits[(fields[i] >> bit) & 15];
    }
    *end++ = '\r';
    *end++ = '\n';
    EnterCriticalSection(&logLock);
    if (!logStopping && logCount < TRACE_SLOTS) {
        slot = (logHead + logCount) % TRACE_SLOTS;
        logQueue[slot].size = (DWORD)(end - line);
        memcpy(logQueue[slot].text, line, logQueue[slot].size);
        ++logCount;
        SetEvent(logEvent);
    }
    LeaveCriticalSection(&logLock);
    SetLastError(saved);
}

/* Only this thread touches the file. A full queue drops new traces so
 * callers can keep reporting status even if the storage stops responding. */
static DWORD WINAPI writeTrace(void *context)
{
    static const char suffix[] = "\\WPASVC.LOG";
    HANDLE file;
    char line[256], path[MAX_PATH];
    UINT length;
    DWORD size, written, total = 0;
    BOOL done;
    (void)context;

    length = GetWindowsDirectoryA(path, sizeof(path));
    if (!length || length >= sizeof(path)) return 0;
    /* A drive root already ends in a backslash. */
    if (path[length - 1] == '\\') --length;
    if (length > sizeof(path) - sizeof(suffix)) return 0;
    memcpy(path + length, suffix, sizeof(suffix));
    file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ,
                       NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    for (;;) {
        EnterCriticalSection(&logLock);
        size = 0;
        done = logStopping;
        if (logCount) {
            size = logQueue[logHead].size;
            memcpy(line, logQueue[logHead].text, size);
            logHead = (logHead + 1) % TRACE_SLOTS;
            --logCount;
        }
        LeaveCriticalSection(&logLock);
        if (size) {
            if (size > TRACE_LIMIT - total ||
                !WriteFile(file, line, size, &written, NULL) || written != size) break;
            total += size;
        } else if (done || WaitForSingleObject(logEvent, INFINITE) != WAIT_OBJECT_0) break;
    }
    CloseHandle(file);
    return 0;
}

static void startTrace(void)
{
    DWORD id;
    InitializeCriticalSection(&logLock);
    logEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (logEvent) logThread = CreateThread(NULL, 0, writeTrace, NULL, 0, &id);
    if (logThread) WkWpaSetTrace(logLine);
}

static BOOL finishTrace(void)
{
    if (logThread) {
        EnterCriticalSection(&logLock);
        logStopping = TRUE;
        SetEvent(logEvent);
        LeaveCriticalSection(&logLock);
        if (WaitForSingleObject(logThread, 1000) != WAIT_OBJECT_0) return FALSE;
        CloseHandle(logThread);
    }
    logThread = NULL;
    if (logEvent) CloseHandle(logEvent);
    return TRUE;
}

static BOOL logged(const char *name, BOOL ok)
{
    DWORD error = ok ? NO_ERROR : GetLastError();
    logLine(name, "ok Win32", ok, error, 0);
    return ok;
}

static int sdInitialize(void *sd, unsigned long revision)
{
    return logged("InitializeSecurityDescriptor", InitializeSecurityDescriptor(sd, revision));
}

static int sdSystem(void **sid)
{
    SID_IDENTIFIER_AUTHORITY authority = {{0, 0, 0, 0, 0, 5}};
    return logged("AllocateAndInitializeSid SYSTEM",
        AllocateAndInitializeSid(&authority, 1, SECURITY_LOCAL_SYSTEM_RID,
                                 0, 0, 0, 0, 0, 0, 0, sid));
}

static int sdAdmins(void **sid)
{
    SID_IDENTIFIER_AUTHORITY authority = {{0, 0, 0, 0, 0, 5}};
    return logged("AllocateAndInitializeSid Administrators",
        AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, sid));
}

static unsigned long sdLength(void *sid) { return GetLengthSid(sid); }
static int sdAcl(void *acl, unsigned long bytes, unsigned long revision)
{
    return logged("InitializeAcl", InitializeAcl(acl, bytes, revision));
}
static int sdAdd(void *acl, unsigned long revision, unsigned long mask, void *sid)
{
    return logged("AddAccessAllowedAce", AddAccessAllowedAce(acl, revision, mask, sid));
}
static int sdAce(void *acl, unsigned long index, void **ace)
{
    return logged("GetAce", GetAce(acl, index, ace));
}
static int sdDacl(void *sd, int present, void *acl, int defaulted)
{
    return logged("SetSecurityDescriptorDacl", SetSecurityDescriptorDacl(sd, present, acl, defaulted));
}
static void sdFree(void *sid) { FreeSid(sid); }

static const WkWpaSdOps sdOps = {
    sdInitialize, sdSystem, sdAdmins, sdLength, sdAcl, sdAdd, sdAce, sdDacl, sdFree
};

/* path holds the executable name at offset one, with room for quotes. */
static const char *serviceImagePath(char *path, DWORD n, DWORD version)
{
    DWORD i;
    if (!n || n >= MAX_PATH) return NULL;
    if (LOBYTE(LOWORD(version)) == 3 && HIBYTE(LOWORD(version)) < 51) {
        /* The early SCM needs the file name alone. Registering an
         * ambiguous unquoted command line could select a different file. */
        for (i = 1; i <= n; ++i)
            if ((unsigned char)path[i] <= ' ' || path[i] == '"') return NULL;
        path[n + 1] = 0;
        return path + 1;
    }
    /* Keep spaces in the executable name from being treated as arguments. */
    path[0] = '"';
    path[n + 1] = '"';
    path[n + 2] = 0;
    return path;
}

static int registerService(void)
{
    SC_HANDLE manager = NULL, service = NULL;
    HKEY parent = NULL, key = NULL;
    WkWpaSd sd;
    SECURITY_ATTRIBUTES attributes;
    char path[MAX_PATH + 2];
    DWORD n, disposition;
    const char *imagePath;
    LONG result;
    int created = 0, keyCreated = 0, ok = 0, left = 0, exists = 0;
    memset(&sd, 0, sizeof(sd));
    n = GetModuleFileNameA(NULL, path + 1, MAX_PATH);
    imagePath = serviceImagePath(path, n, GetVersion());
    if (!imagePath) goto done;
    manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!manager) goto done;
    service = CreateServiceA(manager, WKUI_SERVICE_NAME, WKUI_SERVICE_DISPLAY,
        DELETE, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
        imagePath, NULL, NULL, NULL, NULL, NULL);
    /* A service of the name already there is not this install's: refuse it,
     * so that a rollback or an uninstall never deletes what it did not make. */
    if (service) created = 1;
    else {
        /* told apart (4), so that Setup's rollback leaves it alone */
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_EXISTS || error == ERROR_SERVICE_MARKED_FOR_DELETE) exists = 1;
        goto done;
    }
    if (!WkWpaBuildSd(&sdOps, &sd, KEY_ALL_ACCESS, KEY_ALL_ACCESS, WKSD_INHERIT_CONTAINER)) goto done;
    attributes.nLength = sizeof(attributes);
    attributes.lpSecurityDescriptor = sd.sd;
    attributes.bInheritHandle = FALSE;
    result = RegCreateKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\WINWDM", 0, NULL,
                            REG_OPTION_NON_VOLATILE, KEY_CREATE_SUB_KEY, NULL,
                            &parent, &disposition);
    logLine("RegCreateKeyExA", "WINWDM result", result, 0, 0);
    if (result != ERROR_SUCCESS) goto done;
    result = RegCreateKeyExA(HKEY_LOCAL_MACHINE, WKWPA_KEY_PREFIX, 0, NULL,
                            REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, &attributes,
                            &key, &disposition);
    logLine("RegCreateKeyExA", "Supplicant result", result, 0, 0);
    if (result != ERROR_SUCCESS) goto done;
    keyCreated = disposition == REG_CREATED_NEW_KEY;
    if (!keyCreated && RegSetKeySecurity(key, DACL_SECURITY_INFORMATION,
                                        sd.sd) != ERROR_SUCCESS) goto done;
    ok = 1;
done:
    if (key) RegCloseKey(key);
    if (parent) RegCloseKey(parent);
    WkWpaFreeSd(&sdOps, &sd);
    /* its own rollback read: a service it made and could not delete is
     * told apart (3), so that Setup removes it before any file goes */
    if (!ok && created && !DeleteService(service)) left = 1;
    if (service) CloseServiceHandle(service);
    if (manager) CloseServiceHandle(manager);
    return ok ? 0 : left ? 3 : exists ? 4 : 2;
}

#define SERVICE_JOIN_MS 10000UL
#define SERVICE_STOP_MS (2 * SERVICE_JOIN_MS + 1000UL)
#define SERVICE_LISTEN_MS 10000UL
#define SERVICE_DIAG_MS 60000UL
#define SERVICE_START_MS 120000UL
#define SERVICE_POLL_MS 20UL

static BOOL waitStopped(SC_HANDLE service, SERVICE_STATUS *status)
{
    DWORD start = GetTickCount(), progress = start;
    DWORD checkpoint = status->dwCheckPoint, now;

    while (status->dwCurrentState != SERVICE_STOPPED) {
        now = GetTickCount();
        /* Allow one poll beyond the advertised stop budget and cap the
         * total wait even if an unexpected service keeps reporting progress. */
        if (now - start >= SERVICE_STOP_MS + 1000UL) return FALSE;
        if (status->dwCurrentState == SERVICE_STOP_PENDING) {
            if (checkpoint != status->dwCheckPoint) {
                checkpoint = status->dwCheckPoint;
                progress = now;
            }
            if (status->dwWaitHint && now - progress >= status->dwWaitHint + 1000UL)
                return FALSE;
        }
        Sleep(100);
        if (!QueryServiceStatus(service, status)) return FALSE;
    }
    return TRUE;
}

static int unregisterService(void)
{
    SC_HANDLE manager, service;
    SERVICE_STATUS status;
    int ok = 0;
    manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CONNECT);
    if (!manager) return 2;
    service = OpenServiceA(manager, WKUI_SERVICE_NAME,
                          SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE);
    if (!service) ok = GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST;
    else if (QueryServiceStatus(service, &status)) {
        if (status.dwCurrentState != SERVICE_STOPPED &&
            status.dwCurrentState != SERVICE_STOP_PENDING) {
            if (!ControlService(service, SERVICE_CONTROL_STOP, &status) &&
                !QueryServiceStatus(service, &status)) goto done;
        }
        if (waitStopped(service, &status)) ok = DeleteService(service);
    }
done:
    if (service) CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return ok ? 0 : 2;
}

static SERVICE_STATUS_HANDLE statusHandle;
static SERVICE_STATUS serviceStatus;
static CRITICAL_SECTION statusLock;
#define PIPE_INSTANCES 2
#ifndef FILE_FLAG_FIRST_PIPE_INSTANCE
#define FILE_FLAG_FIRST_PIPE_INSTANCE 0x00080000UL
#endif
typedef struct {
    HANDLE pipe;
    BOOL ready;
    char command[WKUI_COMMAND_MAX], reply[WKUI_REPLY_MAX];
} PipeInstance;

static HANDLE stopEvent, hostStop, startedEvent, hostThread, listenersReady;
static HANDLE pipeThreads[PIPE_INSTANCES];
static PipeInstance pipes[PIPE_INSTANCES];
static volatile LONG stopping, hostReady;
static unsigned dispatching;
static BOOL finalizing;
static int hostResult;

/* Called with statusLock held, including on SCM interrogations. */
static void sendStatus(void)
{
    logLine("SCM status state exit checkpoint", "", serviceStatus.dwCurrentState,
            serviceStatus.dwWin32ExitCode, serviceStatus.dwCheckPoint);
    logLine("SCM status hint controls", "", serviceStatus.dwWaitHint,
            serviceStatus.dwControlsAccepted, 0);
    logged("SetServiceStatus", SetServiceStatus(statusHandle, &serviceStatus));
}

static void report(DWORD state, DWORD error, DWORD checkpoint, DWORD hint)
{
    EnterCriticalSection(&statusLock);
    serviceStatus.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    serviceStatus.dwCurrentState = state;
    serviceStatus.dwControlsAccepted = state == SERVICE_RUNNING ?
        SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    serviceStatus.dwWin32ExitCode = error;
    serviceStatus.dwServiceSpecificExitCode = 0;
    serviceStatus.dwCheckPoint = checkpoint;
    serviceStatus.dwWaitHint = hint;
    sendStatus();
    LeaveCriticalSection(&statusLock);
}

static void WINAPI control(DWORD code)
{
    if (code == SERVICE_CONTROL_STOP || code == SERVICE_CONTROL_SHUTDOWN) {
        EnterCriticalSection(&statusLock);
        if (!finalizing && !stopping && stopEvent) {
            InterlockedExchange(&stopping, 1);
            SetEvent(stopEvent);
        }
        LeaveCriticalSection(&statusLock);
    } else if (code == SERVICE_CONTROL_INTERROGATE) {
        EnterCriticalSection(&statusLock);
        if (!finalizing && serviceStatus.dwCurrentState) sendStatus();
        LeaveCriticalSection(&statusLock);
    }
}

static DWORD makePipes(void)
{
    WkWpaSd sd;
    SECURITY_ATTRIBUTES attributes;
    DWORD access, error = ERROR_NOT_ENOUGH_MEMORY;
    BOOL built;
    unsigned i;

    memset(&sd, 0, sizeof(sd));
    built = WkWpaBuildSd(&sdOps, &sd, GENERIC_ALL, WKUI_PIPE_CLIENT_ACCESS, WKSD_INHERIT_NONE);
    logLine("WkWpaBuildSd pipe", "ok", built, 0, 0);
    if (built && !SetSecurityDescriptorOwner(sd.sd, sd.systemSid, FALSE)) {
        error = GetLastError();
        built = FALSE;
    }
    if (built) {
        attributes.nLength = sizeof(attributes);
        attributes.lpSecurityDescriptor = sd.sd;
        attributes.bInheritHandle = FALSE;
        for (i = 0; i < PIPE_INSTANCES; ++i) {
            logLine("CreateNamedPipeA begin", "instance", i, 0, 0);
            access = PIPE_ACCESS_DUPLEX;
            if (!i) access |= FILE_FLAG_FIRST_PIPE_INSTANCE;
            for (;;) {
                pipes[i].pipe = CreateNamedPipeA(WKUI_PIPE_NAME, access,
                    PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT, PIPE_INSTANCES,
                    WKUI_REPLY_MAX, WKUI_COMMAND_MAX, 0, &attributes);
                error = pipes[i].pipe == INVALID_HANDLE_VALUE ? GetLastError() : NO_ERROR;
                /* Older NPFS can reject the flag. Access denied also means
                 * a server may already own the name. Preserve that error. */
                if (access == PIPE_ACCESS_DUPLEX ||
                    (error != ERROR_INVALID_PARAMETER && error != ERROR_INVALID_FUNCTION &&
                     error != ERROR_NOT_SUPPORTED)) break;
                access = PIPE_ACCESS_DUPLEX;
            }
            logLine("CreateNamedPipeA end", "instance Win32", i, error, 0);
            if (error) break;
        }
    }
    WkWpaFreeSd(&sdOps, &sd);
    return error;
}

static void serveCommand(PipeInstance *p)
{
    int result;

    EnterCriticalSection(&statusLock);
    if (stopping || !hostReady) {
        strcpy(p->reply, stopping ? "FAIL" : WKUI_STARTING_REPLY);
        LeaveCriticalSection(&statusLock);
        return;
    }
    ++dispatching;
    LeaveCriticalSection(&statusLock);

    logLine("WkHostCommand begin", "thread", GetCurrentThreadId(), 0, 0);
    result = WkHostCommand(p->command, p->reply, sizeof(p->reply), NULL);
    logLine("WkHostCommand end", "thread result", GetCurrentThreadId(), result, 0);
    if (result != WKWPA_OK) strcpy(p->reply, "FAIL");

    EnterCriticalSection(&statusLock);
    --dispatching;
    if (stopping && !dispatching) SetEvent(hostStop);
    LeaveCriticalSection(&statusLock);
}

static DWORD WINAPI serve(void *context)
{
    PipeInstance *p = context;
    DWORD bytes, start, error, length, previous = NO_ERROR;
    DWORD id = GetCurrentThreadId();
    BOOL ok, first, ready = FALSE;

    logLine("serve thread entry", "thread instance", id, p - pipes, 0);
    while (!stopping) {
        /* A successful NOWAIT connect advertises a listener. Only
         * ERROR_PIPE_CONNECTED says that a client has attached. */
        if (previous != ERROR_PIPE_LISTENING)
            logLine("ConnectNamedPipe begin", "thread", id, 0, 0);
        ok = ConnectNamedPipe(p->pipe, NULL);
        error = ok ? ERROR_PIPE_LISTENING : GetLastError();
        if (error != previous)
            logLine("ConnectNamedPipe end", "thread Win32", id, error, 0);
        previous = error;
        if (error == ERROR_NO_DATA) {
            if (!DisconnectNamedPipe(p->pipe)) {
                error = GetLastError();
                if (error != ERROR_PIPE_NOT_CONNECTED) return error;
            }
            continue;
        }
        if (error != ERROR_PIPE_LISTENING && error != ERROR_PIPE_CONNECTED) return error;
        if (!ready) {
            unsigned i;

            ready = TRUE;
            /* NT 3.x InterlockedIncrement returns only the sign. */
            EnterCriticalSection(&statusLock);
            p->ready = TRUE;
            for (i = 0; i < PIPE_INSTANCES && pipes[i].ready; ++i)
                ;
            LeaveCriticalSection(&statusLock);
            if (i == PIPE_INSTANCES && !SetEvent(listenersReady)) return GetLastError();
        }
        if (error == ERROR_PIPE_LISTENING) {
            error = WaitForSingleObject(stopEvent, SERVICE_POLL_MS);
            if (error == WAIT_FAILED) return GetLastError();
            if (error == WAIT_OBJECT_0) break;
            continue;
        }

        start = GetTickCount();
        first = TRUE;
        while (!stopping && GetTickCount() - start < WKUI_PIPE_IDLE_MS) {
            bytes = 0;
            if (first) logLine("pipe ReadFile begin", "thread", id, 0, 0);
            ok = ReadFile(p->pipe, p->command, WKUI_COMMAND_MAX - 1, &bytes, NULL);
            error = ok ? NO_ERROR : GetLastError();
            if (first || error != ERROR_NO_DATA)
                logLine("pipe ReadFile end", "thread Win32 bytes", id, error, bytes);
            first = FALSE;
            if (error != ERROR_NO_DATA) {
                if (ok) p->command[bytes] = 0;
                if (error == ERROR_MORE_DATA ||
                    (ok && memchr(p->command, 0, bytes) != NULL)) strcpy(p->reply, "FAIL");
                else if (ok) serveCommand(p);
                if (!stopping && (ok || error == ERROR_MORE_DATA)) {
                    length = (DWORD)strlen(p->reply);
                    logLine("pipe WriteFile begin", "thread bytes", id, length, 0);
                    ok = WriteFile(p->pipe, p->reply, length, &bytes, NULL);
                    logLine("pipe WriteFile end", "thread Win32 bytes", id,
                            ok ? 0 : GetLastError(), bytes);
                    if (ok && bytes == length) {
                        /* The client closes its end after reading. Bound
                         * the wait so a client can only hold this slot briefly. */
                        start = GetTickCount();
                        logLine("pipe reply drain begin", "thread", id, 0, 0);
                        while (!stopping && GetTickCount() - start < WKUI_PIPE_IDLE_MS &&
                               PeekNamedPipe(p->pipe, NULL, 0, NULL, NULL, NULL) &&
                               WaitForSingleObject(stopEvent, SERVICE_POLL_MS) == WAIT_TIMEOUT)
                            ;
                        logLine("pipe reply drain end", "thread elapsed ms", id,
                                GetTickCount() - start, 0);
                    }
                }
                break;
            }
            if (WaitForSingleObject(stopEvent, SERVICE_POLL_MS) != WAIT_TIMEOUT) break;
        }
        logLine("DisconnectNamedPipe begin", "thread", id, 0, 0);
        ok = DisconnectNamedPipe(p->pipe);
        error = ok ? NO_ERROR : GetLastError();
        logLine("DisconnectNamedPipe end", "thread Win32", id, error, 0);
        WkUiWipe(p->command, sizeof(p->command));
        WkUiWipe(p->reply, sizeof(p->reply));
        if (!ok && error != ERROR_PIPE_NOT_CONNECTED) return error;
    }
    logLine("serve thread exit", "thread", id, 0, 0);
    return 0;
}

static DWORD WINAPI runHost(void *context)
{
    DWORD wait;
    (void)context;
    logLine("host thread entry", "", GetCurrentThreadId(), 0, 0);
    logLine("WkHostStart begin", "", 0, 0, 0);
    hostResult = WkHostStart();
    logLine("WkHostStart result", "hex", hostResult, 0, 0);
    if (hostResult == WKWPA_OK) {
        InterlockedExchange(&hostReady, 1);
        SetEvent(startedEvent);
        logLine("wait host stop begin", "", 0, 0, 0);
        wait = WaitForSingleObject(hostStop, INFINITE);
        logLine("wait host stop end", "wait", wait, 0, 0);
    }
    logLine("WkHostStop begin", "", 0, 0, 0);
    if (!WkHostStop()) return ERROR_SERVICE_REQUEST_TIMEOUT;
    logLine("WkHostStop end", "", 0, 0, 0);
    return 0;
}

static DWORD workerError(HANDLE thread)
{
    DWORD error;
    if (!GetExitCodeThread(thread, &error)) return GetLastError();
    return error ? error : ERROR_GEN_FAILURE;
}

static void exitTimedOut(void)
{
    /* DLL detach could wait on a lock held by a stuck worker. End the
     * process with its handles intact and let the SCM observe the exit. */
    TerminateProcess(GetCurrentProcess(), ERROR_SERVICE_REQUEST_TIMEOUT);
    ExitProcess(ERROR_SERVICE_REQUEST_TIMEOUT);
}

static void WINAPI serviceMain(DWORD argc, LPSTR *argv)
{
    HANDLE waits[PIPE_INSTANCES + 3];
    DWORD id, wait, start, elapsed, hostExit, error = NO_ERROR;
    unsigned i, servers = 0;
    BOOL abandoned = FALSE;
    (void)argc;
    (void)argv;
    stopEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    hostStop = CreateEventA(NULL, TRUE, FALSE, NULL);
    startedEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    listenersReady = CreateEventA(NULL, TRUE, FALSE, NULL);
    statusHandle = RegisterServiceCtrlHandlerA(WKUI_SERVICE_NAME, control);
    if (!statusHandle) return;
    report(SERVICE_START_PENDING, NO_ERROR, 1, 20000);
    startTrace();
    logLine("serviceMain entry", "", GetCurrentThreadId(), 0, 0);
    if (!stopEvent || !hostStop || !startedEvent || !listenersReady) {
        error = ERROR_NOT_ENOUGH_MEMORY;
        goto stopped;
    }
    error = makePipes();
    if (error) goto stopped;
    waits[0] = stopEvent;
    /* Each instance has its own command and I/O thread so a client on
     * one instance leaves the other available to accept a connection. */
    for (i = 0; i < PIPE_INSTANCES; ++i) {
        logLine("CreateThread serve begin", "instance", i, 0, 0);
        pipeThreads[i] = CreateThread(NULL, 0, serve, &pipes[i], 0, &id);
        error = pipeThreads[i] ? NO_ERROR : GetLastError();
        logLine("CreateThread serve end", "instance Win32", i, error, 0);
        if (error) goto stopped;
        waits[i + 1] = pipeThreads[i];
        ++servers;
    }
    /* Thread exits take priority over readiness if both are signalled. */
    waits[PIPE_INSTANCES + 1] = listenersReady;
    wait = WaitForMultipleObjects(PIPE_INSTANCES + 2, waits, FALSE, SERVICE_LISTEN_MS);
    if (wait != WAIT_OBJECT_0 + PIPE_INSTANCES + 1) goto serviceWaitEnded;

    /* The control endpoint is ready while the radio is still being found. */
    report(SERVICE_RUNNING, NO_ERROR, 0, 0);
    if (stopping) goto stopped;
    logLine("CreateThread host begin", "", 0, 0, 0);
    hostThread = CreateThread(NULL, 0, runHost, NULL, 0, &id);
    error = hostThread ? NO_ERROR : GetLastError();
    logLine("CreateThread host end", "Win32", error, 0, 0);
    if (!hostThread) goto stopped;
    waits[PIPE_INSTANCES + 1] = hostThread;
    waits[PIPE_INSTANCES + 2] = startedEvent;
    /* WkWpaStart may be blocked in discovery with its lifecycle lock held.
     * Enforce the deadline here so that shutdown can still run. */
    logLine("wait host startup begin", "", 0, 0, 0);
    start = GetTickCount();
    wait = WaitForMultipleObjects(PIPE_INSTANCES + 3, waits, FALSE, SERVICE_DIAG_MS);
    logLine("wait host startup end", "wait", wait, 0, 0);
    if (wait == WAIT_TIMEOUT) {
        logLine("wait delayed host startup begin", "", 0, 0, 0);
        elapsed = GetTickCount() - start;
        if (elapsed < SERVICE_START_MS)
            wait = WaitForMultipleObjects(PIPE_INSTANCES + 3, waits, FALSE,
                                          SERVICE_START_MS - elapsed);
        logLine("wait delayed host startup end", "wait", wait, 0, 0);
    }
    if (wait == WAIT_OBJECT_0 + PIPE_INSTANCES + 2) {
        logLine("wait running service begin", "", 0, 0, 0);
        wait = WaitForMultipleObjects(PIPE_INSTANCES + 2, waits, FALSE, INFINITE);
        logLine("wait running service end", "wait", wait, 0, 0);
    }
serviceWaitEnded:
    if (wait == WAIT_FAILED) error = GetLastError();
    else if (wait == WAIT_TIMEOUT) error = ERROR_SERVICE_REQUEST_TIMEOUT;
    else if (wait > WAIT_OBJECT_0 && wait <= WAIT_OBJECT_0 + PIPE_INSTANCES)
        error = workerError(waits[wait - WAIT_OBJECT_0]);
    else if (hostThread && wait == WAIT_OBJECT_0 + PIPE_INSTANCES + 1)
        error = hostResult ? (DWORD)hostResult : ERROR_GEN_FAILURE;
    logLine("wait service", "wait Win32", wait, error, 0);
stopped:
    EnterCriticalSection(&statusLock);
    InterlockedExchange(&stopping, 1);
    if (stopEvent) SetEvent(stopEvent);
    if (hostStop && !dispatching) SetEvent(hostStop);
    LeaveCriticalSection(&statusLock);
    report(SERVICE_STOP_PENDING, NO_ERROR, 1, SERVICE_STOP_MS);

    if (servers) {
        logLine("wait serve threads begin", "count", servers, 0, 0);
        wait = WaitForMultipleObjects(servers, pipeThreads, TRUE, SERVICE_JOIN_MS);
        logLine("wait serve threads end", "wait", wait, 0, 0);
        if (wait != WAIT_OBJECT_0) abandoned = TRUE;
        else for (i = 0; i < servers; ++i) CloseHandle(pipeThreads[i]);
    }
    if (hostThread) {
        report(SERVICE_STOP_PENDING, NO_ERROR, 2, SERVICE_JOIN_MS + 1000UL);
        logLine("wait host thread begin", "", 0, 0, 0);
        wait = WaitForSingleObject(hostThread, SERVICE_JOIN_MS);
        logLine("wait host thread", "wait", wait, 0, 0);
        if (wait != WAIT_OBJECT_0) abandoned = TRUE;
        else {
            if (!GetExitCodeThread(hostThread, &hostExit) || hostExit) abandoned = TRUE;
            CloseHandle(hostThread);
        }
    }
    if (abandoned) {
        exitTimedOut();
        return;
    }
    EnterCriticalSection(&statusLock);
    finalizing = TRUE;
    LeaveCriticalSection(&statusLock);
    for (i = 0; i < PIPE_INSTANCES; ++i)
        if (pipes[i].pipe && pipes[i].pipe != INVALID_HANDLE_VALUE) CloseHandle(pipes[i].pipe);
    if (!finishTrace()) {
        exitTimedOut();
        return;
    }
    report(SERVICE_STOPPED, error, 0, 0);
}

/* Keep the control handler's lock and events until the dispatcher returns. */
static void finishService(void)
{
    if (listenersReady) CloseHandle(listenersReady);
    if (startedEvent) CloseHandle(startedEvent);
    if (hostStop) CloseHandle(hostStop);
    if (stopEvent) CloseHandle(stopEvent);
    DeleteCriticalSection(&statusLock);
}

int main(int argc, char **argv)
{
    SERVICE_TABLE_ENTRYA table[2];
    static const char usage[] = "Usage: WKWPASVC [reg|unreg]\r\n";
    DWORD bytes;
    BOOL ok;
    if (argc == 2 && !strcmp(argv[1], "reg")) return registerService();
    if (argc == 2 && !strcmp(argv[1], "unreg")) return unregisterService();
    if (argc != 1) {
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), usage, sizeof(usage) - 1, &bytes, NULL);
        return 1;
    }
    table[0].lpServiceName = WKUI_SERVICE_NAME;
    table[0].lpServiceProc = serviceMain;
    table[1].lpServiceName = NULL;
    table[1].lpServiceProc = NULL;
    InitializeCriticalSection(&statusLock);
    ok = StartServiceCtrlDispatcherA(table);
    finishService();
    return ok ? 0 : 2;
}
