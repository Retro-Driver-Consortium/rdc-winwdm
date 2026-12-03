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
#define TRACE_SLOTS 32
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
    HANDLE file;
    char line[256];
    DWORD size, written, total = 0;
    BOOL done;
    (void)context;

    file = CreateFileA("C:\\WPASVC.LOG", GENERIC_WRITE, FILE_SHARE_READ,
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

static void finishTrace(void)
{
    if (logThread) {
        EnterCriticalSection(&logLock);
        logStopping = TRUE;
        SetEvent(logEvent);
        LeaveCriticalSection(&logLock);
        if (WaitForSingleObject(logThread, 1000) != WAIT_OBJECT_0) return;
        CloseHandle(logThread);
    }
    /* On abandonment the host may still call the trace sink. The closed
     * queue rejects its messages without touching the event. */
    if (logEvent) CloseHandle(logEvent);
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

static int registerService(void)
{
    SC_HANDLE manager = NULL, service = NULL;
    HKEY parent = NULL, key = NULL;
    WkWpaSd sd;
    SECURITY_ATTRIBUTES attributes;
    char path[MAX_PATH + 2];
    DWORD n, disposition;
    LONG result;
    int created = 0, keyCreated = 0, ok = 0;
    memset(&sd, 0, sizeof(sd));
    n = GetModuleFileNameA(NULL, path + 1, MAX_PATH);
    if (!n || n >= MAX_PATH) goto done;
    /* SCM must not interpret a space in the executable's path as an argument. */
    path[0] = '"';
    path[n + 1] = '"';
    path[n + 2] = 0;
    manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!manager) goto done;
    service = CreateServiceA(manager, WKUI_SERVICE_NAME, WKUI_SERVICE_DISPLAY,
        DELETE, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
        path, NULL, NULL, NULL, NULL, NULL);
    /* A service of the name already there is not this install's: refuse it,
     * so that a rollback or an uninstall never deletes what it did not make. */
    if (service) created = 1;
    else goto done;
    if (!WkWpaBuildSd(&sdOps, &sd, 0x000F003FUL, WKSD_INHERIT_CONTAINER)) goto done;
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
    if (!ok && created) DeleteService(service);
    if (service) CloseServiceHandle(service);
    if (manager) CloseServiceHandle(manager);
    return ok ? 0 : 2;
}

#define SERVICE_JOIN_MS 10000UL
#define SERVICE_STOP_MS (2 * SERVICE_JOIN_MS)
#define SERVICE_START_MS 60000UL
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
static HANDLE stopEvent, hostStop, startedEvent, pipeThread, hostThread;
static HANDLE serverPipe = INVALID_HANDLE_VALUE;
static volatile LONG stopping, hostReady;
static BOOL dispatching, abandoned;
static int hostResult;
static char command[WKUI_COMMAND_MAX], reply[WKUI_REPLY_MAX];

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
        if (!stopping && stopEvent) {
            InterlockedExchange(&stopping, 1);
            SetEvent(stopEvent);
        }
        LeaveCriticalSection(&statusLock);
    } else if (code == SERVICE_CONTROL_INTERROGATE) {
        EnterCriticalSection(&statusLock);
        sendStatus();
        LeaveCriticalSection(&statusLock);
    }
}

static DWORD makePipe(void)
{
    WkWpaSd sd;
    SECURITY_ATTRIBUTES attributes;
    DWORD error = ERROR_NOT_ENOUGH_MEMORY;
    BOOL built;

    memset(&sd, 0, sizeof(sd));
    built = WkWpaBuildSd(&sdOps, &sd, 0x10000000UL, WKSD_INHERIT_NONE);
    logLine("WkWpaBuildSd pipe", "ok", built, 0, 0);
    if (built) {
        attributes.nLength = sizeof(attributes);
        attributes.lpSecurityDescriptor = sd.sd;
        attributes.bInheritHandle = FALSE;
        serverPipe = CreateNamedPipeA(WKUI_PIPE_NAME, PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT, 1,
            WKUI_REPLY_MAX, WKUI_COMMAND_MAX, 0, &attributes);
        error = serverPipe == INVALID_HANDLE_VALUE ? GetLastError() : NO_ERROR;
        logLine("CreateNamedPipeA", "Win32", error, 0, 0);
    }
    WkWpaFreeSd(&sdOps, &sd);
    return error;
}

static void serveCommand(void)
{
    EnterCriticalSection(&statusLock);
    if (stopping || !hostReady) {
        strcpy(reply, stopping ? "FAIL" : WKUI_STARTING_REPLY);
        LeaveCriticalSection(&statusLock);
        return;
    }
    dispatching = TRUE;
    LeaveCriticalSection(&statusLock);

    if (WkHostCommand(command, reply, sizeof(reply), NULL) != WKWPA_OK)
        strcpy(reply, "FAIL");

    EnterCriticalSection(&statusLock);
    dispatching = FALSE;
    if (stopping) SetEvent(hostStop);
    LeaveCriticalSection(&statusLock);
}

static DWORD WINAPI serve(void *context)
{
    DWORD bytes, start, error, length;
    BOOL readOk;
    (void)context;
    logLine("serve thread entry", "", GetCurrentThreadId(), 0, 0);
    while (!stopping) {
        /* With PIPE_NOWAIT a successful connect call can just advertise
         * a new listener. ERROR_PIPE_CONNECTED means a client is present. */
        if (ConnectNamedPipe(serverPipe, NULL)) error = ERROR_PIPE_LISTENING;
        else error = GetLastError();
        if (error != ERROR_PIPE_CONNECTED) {
            if (error != ERROR_PIPE_LISTENING) DisconnectNamedPipe(serverPipe);
            if (WaitForSingleObject(stopEvent, SERVICE_POLL_MS) != WAIT_TIMEOUT) break;
            continue;
        }
        start = GetTickCount();
        while (!stopping && GetTickCount() - start < WKUI_PIPE_IDLE_MS) {
            bytes = 0;
            readOk = ReadFile(serverPipe, command, WKUI_COMMAND_MAX - 1, &bytes, NULL);
            error = readOk ? NO_ERROR : GetLastError();
            if (error != ERROR_NO_DATA) {
                command[bytes] = 0;
                if (error == ERROR_MORE_DATA ||
                    (readOk && memchr(command, 0, bytes) != NULL)) strcpy(reply, "FAIL");
                else if (readOk) serveCommand();
                if (readOk || error == ERROR_MORE_DATA) {
                    length = (DWORD)strlen(reply);
                    if (!stopping &&
                        WriteFile(serverPipe, reply, length, &bytes, NULL) && bytes == length) {
                        /* CallNamedPipe closes its end after reading. Give
                         * it time to read without flushing to a stalled client. */
                        start = GetTickCount();
                        while (!stopping && GetTickCount() - start < WKUI_PIPE_IDLE_MS &&
                               PeekNamedPipe(serverPipe, NULL, 0, NULL, NULL, NULL) &&
                               WaitForSingleObject(stopEvent, SERVICE_POLL_MS) == WAIT_TIMEOUT)
                            ;
                    }
                }
                break;
            }
            if (WaitForSingleObject(stopEvent, SERVICE_POLL_MS) != WAIT_TIMEOUT) break;
        }
        DisconnectNamedPipe(serverPipe);
        WkUiWipe(command, sizeof(command));
        WkUiWipe(reply, sizeof(reply));
    }
    return 0;
}

static DWORD WINAPI runHost(void *context)
{
    (void)context;
    logLine("host thread entry", "", GetCurrentThreadId(), 0, 0);
    hostResult = WkHostStart();
    logLine("WkHostStart result", "hex", hostResult, 0, 0);
    if (hostResult == WKWPA_OK) {
        InterlockedExchange(&hostReady, 1);
        SetEvent(startedEvent);
        WaitForSingleObject(hostStop, INFINITE);
        WkHostStop();
    }
    return 0;
}

static void WINAPI serviceMain(DWORD argc, LPSTR *argv)
{
    HANDLE waits[3];
    DWORD id, wait, error = NO_ERROR;
    (void)argc;
    (void)argv;
    stopEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    hostStop = CreateEventA(NULL, TRUE, FALSE, NULL);
    startedEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    statusHandle = RegisterServiceCtrlHandlerA(WKUI_SERVICE_NAME, control);
    if (!statusHandle) return;
    report(SERVICE_START_PENDING, NO_ERROR, 1, 20000);
    startTrace();
    logLine("serviceMain entry", "", GetCurrentThreadId(), 0, 0);
    if (!stopEvent || !hostStop || !startedEvent) {
        error = ERROR_NOT_ENOUGH_MEMORY;
        goto stopped;
    }
    error = makePipe();
    if (error) goto stopped;
    pipeThread = CreateThread(NULL, 0, serve, NULL, 0, &id);
    error = pipeThread ? NO_ERROR : GetLastError();
    if (error) goto stopped;
    /* The control endpoint is ready while the radio is still being found. */
    report(SERVICE_RUNNING, NO_ERROR, 0, 0);
    if (!stopping) {
        hostThread = CreateThread(NULL, 0, runHost, NULL, 0, &id);
        error = hostThread ? NO_ERROR : GetLastError();
        if (hostThread) {
            waits[0] = stopEvent;
            waits[1] = hostThread;
            waits[2] = startedEvent;
            /* Includes the synchronous OIDs issued by interface setup. */
            wait = WaitForMultipleObjects(3, waits, FALSE, SERVICE_START_MS);
            if (wait == WAIT_OBJECT_0 + 2)
                wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (wait == WAIT_FAILED) error = GetLastError();
            if (wait == WAIT_TIMEOUT) error = ERROR_SERVICE_REQUEST_TIMEOUT;
            if (wait == WAIT_OBJECT_0 + 1) error = (DWORD)hostResult;
            logLine("wait service", "wait Win32", wait, error, 0);
        }
    }
    report(SERVICE_STOP_PENDING, NO_ERROR, 1, SERVICE_STOP_MS);
stopped:
    EnterCriticalSection(&statusLock);
    InterlockedExchange(&stopping, 1);
    if (stopEvent) SetEvent(stopEvent);
    if (hostStop && !dispatching) SetEvent(hostStop);
    LeaveCriticalSection(&statusLock);

    if (pipeThread) {
        wait = WaitForSingleObject(pipeThread, SERVICE_JOIN_MS);
        logLine("wait serve thread", "wait", wait, 0, 0);
        if (wait != WAIT_OBJECT_0) abandoned = TRUE;
        else CloseHandle(pipeThread);
    }
    if (hostThread) {
        report(SERVICE_STOP_PENDING, NO_ERROR, 2, SERVICE_JOIN_MS);
        wait = WaitForSingleObject(hostThread, SERVICE_JOIN_MS);
        logLine("wait host thread", "wait", wait, 0, 0);
        if (wait != WAIT_OBJECT_0) abandoned = TRUE;
        else CloseHandle(hostThread);
    }
    if (abandoned) error = ERROR_SERVICE_REQUEST_TIMEOUT;
    report(SERVICE_STOPPED, error, 0, 0);
}

/* The SCM handler can still be running while serviceMain returns. On a
 * timed-out join, workers can also still touch these objects until exit. */
static void finishService(void)
{
    if (abandoned) return;
    if (serverPipe != INVALID_HANDLE_VALUE) CloseHandle(serverPipe);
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
    finishTrace();
    return ok ? 0 : 2;
}
