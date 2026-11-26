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

static int sdInitialize(void *sd, unsigned long revision)
{
    return InitializeSecurityDescriptor(sd, revision);
}

static int sdSystem(void **sid)
{
    SID_IDENTIFIER_AUTHORITY authority = {{0, 0, 0, 0, 0, 5}};
    return AllocateAndInitializeSid(&authority, 1, SECURITY_LOCAL_SYSTEM_RID,
                                    0, 0, 0, 0, 0, 0, 0, sid);
}

static int sdAdmins(void **sid)
{
    SID_IDENTIFIER_AUTHORITY authority = {{0, 0, 0, 0, 0, 5}};
    return AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                    DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, sid);
}

static unsigned long sdLength(void *sid) { return GetLengthSid(sid); }
static int sdAcl(void *acl, unsigned long bytes, unsigned long revision)
{
    return InitializeAcl(acl, bytes, revision);
}
static int sdAdd(void *acl, unsigned long revision, unsigned long mask, void *sid)
{
    return AddAccessAllowedAce(acl, revision, mask, sid);
}
static int sdAce(void *acl, unsigned long index, void **ace)
{
    return GetAce(acl, index, ace);
}
static int sdDacl(void *sd, int present, void *acl, int defaulted)
{
    return SetSecurityDescriptorDacl(sd, present, acl, defaulted);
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
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\WINWDM", 0, NULL,
                       REG_OPTION_NON_VOLATILE, KEY_CREATE_SUB_KEY, NULL,
                       &parent, &disposition) != ERROR_SUCCESS) goto done;
    if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, WKWPA_KEY_PREFIX, 0, NULL,
                       REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, &attributes,
                       &key, &disposition) != ERROR_SUCCESS) goto done;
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

static int unregisterService(void)
{
    SC_HANDLE manager, service;
    SERVICE_STATUS status;
    DWORD start;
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
        start = GetTickCount();
        while (status.dwCurrentState != SERVICE_STOPPED && GetTickCount() - start < 10000UL) {
            Sleep(100);
            if (!QueryServiceStatus(service, &status)) goto done;
        }
        if (status.dwCurrentState == SERVICE_STOPPED) ok = DeleteService(service);
    }
done:
    if (service) CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return ok ? 0 : 2;
}

static SERVICE_STATUS_HANDLE statusHandle;
static SERVICE_STATUS serviceStatus;
static CRITICAL_SECTION statusLock;
static HANDLE stopEvent, pipeReady, pipeThread;
static HANDLE serverPipe = INVALID_HANDLE_VALUE;
static volatile LONG stopping;
static DWORD pipeError;
static char command[WKUI_COMMAND_MAX], reply[WKUI_REPLY_MAX];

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
    SetServiceStatus(statusHandle, &serviceStatus);
    LeaveCriticalSection(&statusLock);
}

static void WINAPI control(DWORD code)
{
    if (code == SERVICE_CONTROL_STOP || code == SERVICE_CONTROL_SHUTDOWN) {
        InterlockedExchange(&stopping, 1);
        report(SERVICE_STOP_PENDING, NO_ERROR, 1, 10000);
        SetEvent(stopEvent);
    } else if (code == SERVICE_CONTROL_INTERROGATE) {
        EnterCriticalSection(&statusLock);
        SetServiceStatus(statusHandle, &serviceStatus);
        LeaveCriticalSection(&statusLock);
    }
}

static DWORD WINAPI serve(void *context)
{
    WkWpaSd sd;
    SECURITY_ATTRIBUTES attributes;
    DWORD available, bytes, start, error;
    BOOL connected, readOk;
    (void)context;
    memset(&sd, 0, sizeof(sd));
    pipeError = ERROR_NOT_ENOUGH_MEMORY;
    if (!WkWpaBuildSd(&sdOps, &sd, 0x10000000UL, WKSD_INHERIT_NONE)) goto ready;
    attributes.nLength = sizeof(attributes);
    attributes.lpSecurityDescriptor = sd.sd;
    attributes.bInheritHandle = FALSE;
    serverPipe = CreateNamedPipeA(WKUI_PIPE_NAME, PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1,
        WKUI_REPLY_MAX, WKUI_COMMAND_MAX, 0, &attributes);
    pipeError = serverPipe == INVALID_HANDLE_VALUE ? GetLastError() : NO_ERROR;
ready:
    WkWpaFreeSd(&sdOps, &sd);
    SetEvent(pipeReady);
    if (pipeError) return pipeError;
    while (!stopping) {
        connected = ConnectNamedPipe(serverPipe, NULL);
        if (!connected && GetLastError() != ERROR_PIPE_CONNECTED) {
            DisconnectNamedPipe(serverPipe);
            if (WaitForSingleObject(stopEvent, 20) != WAIT_TIMEOUT) break;
            continue;
        }
        if (stopping) break;
        start = GetTickCount();
        available = 0;
        while (!stopping && GetTickCount() - start < WKUI_PIPE_IDLE_MS) {
            if (!PeekNamedPipe(serverPipe, NULL, 0, NULL, &available, NULL)) break;
            if (available) break;
            if (WaitForSingleObject(stopEvent, 20) != WAIT_TIMEOUT) break;
        }
        if (!stopping && available) {
            bytes = 0;
            readOk = ReadFile(serverPipe, command, WKUI_COMMAND_MAX - 1, &bytes, NULL);
            error = readOk ? NO_ERROR : GetLastError();
            command[bytes] = 0;
            if (error == ERROR_MORE_DATA ||
                (readOk && memchr(command, 0, bytes) != NULL)) strcpy(reply, "FAIL");
            else if (readOk) {
                if (WkHostCommand(command, reply, sizeof(reply), NULL) != WKWPA_OK)
                    strcpy(reply, "FAIL");
            } else reply[0] = 0;
            if (readOk || error == ERROR_MORE_DATA) {
                if (WriteFile(serverPipe, reply, (DWORD)strlen(reply), &bytes, NULL))
                    FlushFileBuffers(serverPipe);
            }
        }
        DisconnectNamedPipe(serverPipe);
        WkUiWipe(command, sizeof(command));
        WkUiWipe(reply, sizeof(reply));
    }
    DisconnectNamedPipe(serverPipe);
    WkUiWipe(command, sizeof(command));
    WkUiWipe(reply, sizeof(reply));
    /* ServiceMain closes the pipe after joining, so it can interrupt a stalled client. */
    return 0;
}

static void WINAPI serviceMain(DWORD argc, LPSTR *argv)
{
    HANDLE wake;
    DWORD id, error = NO_ERROR;
    int started = 0, result;
    (void)argc;
    (void)argv;
    InitializeCriticalSection(&statusLock);
    stopEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    pipeReady = CreateEventA(NULL, TRUE, FALSE, NULL);
    statusHandle = RegisterServiceCtrlHandlerA(WKUI_SERVICE_NAME, control);
    if (!statusHandle) goto done;
    report(SERVICE_START_PENDING, NO_ERROR, 1, 20000);
    if (!stopEvent || !pipeReady) {
        error = ERROR_NOT_ENOUGH_MEMORY;
        goto stopped;
    }
    result = WkHostStart();
    if (result != WKWPA_OK) {
        error = (DWORD)result;
        goto stopped;
    }
    started = 1;
    /* A stop that came while the supplicant started ends the start here, so
     * that the service never reports itself running after it was told to stop. */
    if (stopping) goto stopped;
    report(SERVICE_START_PENDING, NO_ERROR, 2, 10000);
    pipeThread = CreateThread(NULL, 0, serve, NULL, 0, &id);
    if (!pipeThread) {
        error = GetLastError();
        goto stopped;
    }
    WaitForSingleObject(pipeReady, INFINITE);
    if (pipeError) {
        error = pipeError;
        goto stopped;
    }
    if (stopping) goto stopped;
    report(SERVICE_RUNNING, NO_ERROR, 0, 0);
    WaitForSingleObject(stopEvent, INFINITE);
    report(SERVICE_STOP_PENDING, NO_ERROR, 2, 10000);
stopped:
    InterlockedExchange(&stopping, 1);
    if (stopEvent) SetEvent(stopEvent);
    if (pipeThread) {
        wake = CreateFileA(WKUI_PIPE_NAME, GENERIC_READ | GENERIC_WRITE,
                           0, NULL, OPEN_EXISTING, 0, NULL);
        if (wake != INVALID_HANDLE_VALUE) CloseHandle(wake);
        if (WaitForSingleObject(pipeThread, 10000) == WAIT_TIMEOUT) {
            /* A client may have left a synchronous write or flush waiting. */
            if (serverPipe != INVALID_HANDLE_VALUE) DisconnectNamedPipe(serverPipe);
            WaitForSingleObject(pipeThread, INFINITE);
        }
        CloseHandle(pipeThread);
        pipeThread = NULL;
    }
    if (serverPipe != INVALID_HANDLE_VALUE) {
        CloseHandle(serverPipe);
        serverPipe = INVALID_HANDLE_VALUE;
    }
    if (started) WkHostStop();
    report(SERVICE_STOPPED, error, 0, 0);
done:
    if (pipeReady) CloseHandle(pipeReady);
    if (stopEvent) CloseHandle(stopEvent);
    DeleteCriticalSection(&statusLock);
}

int main(int argc, char **argv)
{
    SERVICE_TABLE_ENTRYA table[2];
    static const char usage[] = "Usage: WKWPASVC [reg|unreg]\r\n";
    DWORD bytes;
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
    return StartServiceCtrlDispatcherA(table) ? 0 : 2;
}
