/* Info's Load SYS and Unload SYS (gui/vendor.c) over a fake service manager,
 * registry and volume: what is made or deleted is committed
 * (include/wkhiveflush.h) before the driver is started and before the answer,
 * and each commit flushes the volume before the hive and after it
 * (design record 0177).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "../gui/vendor.c"

static char seen[512];
static DWORD version, lastError, startError, createError, markError, flushError;
static const char *registered;

static void note(const char *what) { strcat(seen, what); strcat(seen, " "); }

BOOL WkNtHost(void) { return TRUE; }
DWORD GetVersion(void) { return version; }
DWORD GetLastError(void) { return lastError; }
DWORD GetTickCount(void) { return 0; }
void Sleep(DWORD ms) { (void)ms; }
UINT GetWindowsDirectoryA(char *path, UINT size) { (void)size; strcpy(path, "C:\\WINNT"); return 8; }
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *security, DWORD how, DWORD flags, HANDLE model)
{
    (void)access; (void)share; (void)security; (void)how; (void)flags; (void)model;
    return strcmp(path, "\\\\.\\C:") ? INVALID_HANDLE_VALUE : (HANDLE)7;
}
BOOL CloseHandle(HANDLE h) { (void)h; return TRUE; }
HMODULE GetModuleHandleA(const char *name) { return (HMODULE)name; }
static BOOL flushVolume(HANDLE h) { note(h == (HANDLE)7 ? "volume" : "file"); return TRUE; }
FARPROC GetProcAddress(HMODULE module, const char *name)
{
    (void)module;
    return strcmp(name, "FlushFileBuffers") ? NULL : (FARPROC)(void (*)(void))flushVolume;
}
DWORD GetFullPathNameA(const char *path, DWORD size, char *full, char **file)
{
    (void)size;
    strcpy(full, path);
    *file = strrchr(full, '\\') ? strrchr(full, '\\') + 1 : NULL;
    return (DWORD)strlen(full);
}
DWORD GetFileAttributesA(const char *path) { (void)path; return 0x20; }
void *LocalAlloc(UINT flags, size_t bytes) { (void)flags; return calloc(1, bytes); }
void *LocalFree(void *memory) { free(memory); return NULL; }
int strnicmp(const char *a, const char *b, size_t n)
{
    for (; n; --n, ++a, ++b) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d || !*a) return d;
    }
    return 0;
}
int lstrcmpiA(const char *a, const char *b) { return strnicmp(a, b, (size_t)-1); }
int wsprintfA(char *out, const char *format, ...)
{
    va_list args;
    int n;
    va_start(args, format);
    n = vsprintf(out, format, args);
    va_end(args);
    return n;
}

LONG RegOpenKeyExA(HKEY root, const char *path, DWORD options, DWORD access, HKEY *key)
{
    (void)root; (void)options; (void)access;
    *key = !strcmp(path, "System") ? (HKEY)2 : !strcmp(path, "Software") ? (HKEY)3 : (HKEY)4;
    return ERROR_SUCCESS;
}
LONG RegSetValueExA(HKEY key, const char *name, DWORD reserved, DWORD type, const BYTE *data, DWORD bytes)
{
    (void)key; (void)name; (void)reserved; (void)type; (void)data; (void)bytes;
    if (markError) return (LONG)markError;
    note("mark");
    return ERROR_SUCCESS;
}
LONG RegQueryValueExA(HKEY key, const char *name, DWORD *reserved, DWORD *type, BYTE *data, DWORD *bytes)
{
    (void)key; (void)name; (void)reserved;
    if (!registered) return ERROR_FILE_NOT_FOUND;
    *type = REG_SZ;
    *bytes = (DWORD)strlen(registered) + 1;
    memcpy(data, registered, *bytes);
    return ERROR_SUCCESS;
}
LONG RegFlushKey(HKEY key) { note(key == (HKEY)2 ? "System" : key == (HKEY)3 ? "Software" : "key"); return (LONG)flushError; }
LONG RegCloseKey(HKEY key) { (void)key; return ERROR_SUCCESS; }

SC_HANDLE OpenSCManagerA(const char *machine, const char *database, DWORD access)
{
    (void)machine; (void)database; (void)access;
    return (SC_HANDLE)5;
}
SC_HANDLE CreateServiceA(SC_HANDLE manager, const char *name, const char *display, DWORD access, DWORD type,
                         DWORD start, DWORD control, const char *path, const char *group, DWORD *tag,
                         const char *depends, const char *account, const char *password)
{
    (void)manager; (void)name; (void)display; (void)access; (void)type; (void)start; (void)control;
    (void)path; (void)group; (void)tag; (void)depends; (void)account; (void)password;
    if (createError) { lastError = createError; return NULL; }
    note("create");
    return (SC_HANDLE)6;
}
SC_HANDLE OpenServiceA(SC_HANDLE manager, const char *name, DWORD access)
{
    (void)manager; (void)name; (void)access;
    if (!registered) { lastError = ERROR_SERVICE_DOES_NOT_EXIST; return NULL; }
    return (SC_HANDLE)6;
}
BOOL QueryServiceConfigA(SC_HANDLE service, QUERY_SERVICE_CONFIGA *config, DWORD bytes, DWORD *needed)
{
    static char image[] = "\\??\\C:\\DRV\\PROBE.SYS", display[] = "WINWDM driver - PROBE";
    (void)service; (void)bytes;
    *needed = sizeof(*config);
    if (!config) { lastError = ERROR_INSUFFICIENT_BUFFER; return FALSE; }
    config->dwServiceType = SERVICE_KERNEL_DRIVER;
    config->dwStartType = SERVICE_DEMAND_START;
    config->lpBinaryPathName = image;
    config->lpDisplayName = display;
    return TRUE;
}
static int stopped;
BOOL QueryServiceStatus(SC_HANDLE service, SERVICE_STATUS *state)
{
    (void)service;
    state->dwCurrentState = stopped ? SERVICE_STOPPED : SERVICE_RUNNING;
    return TRUE;
}
BOOL ControlService(SC_HANDLE service, DWORD control, SERVICE_STATUS *state)
{
    (void)service; (void)control;
    note("stop");
    stopped = 1;
    state->dwCurrentState = SERVICE_STOPPED;
    return TRUE;
}
BOOL StartServiceA(SC_HANDLE service, DWORD argc, const char **argv)
{
    (void)service; (void)argc; (void)argv;
    note("start");
    if (startError) { lastError = startError; return FALSE; }
    return TRUE;
}
BOOL DeleteService(SC_HANDLE service) { (void)service; note("delete"); return TRUE; }
BOOL CloseServiceHandle(SC_HANDLE service) { (void)service; note("close"); return TRUE; }

BOOL GetOpenFileNameA(OPENFILENAMEA *dialog) { (void)dialog; return FALSE; }
DWORD CommDlgExtendedError(void) { return 0; }
BOOL DeviceIoControl(HANDLE h, DWORD code, void *in, DWORD inBytes, void *out, DWORD outBytes, DWORD *got, void *overlapped)
{
    (void)h; (void)code; (void)in; (void)inBytes; (void)out; (void)outBytes; (void)got; (void)overlapped;
    return FALSE;
}
int MessageBoxA(HWND owner, const char *text, const char *title, UINT flags)
{
    (void)owner; (void)text; (void)title; (void)flags;
    return 0;
}
DWORD FormatMessageA(DWORD flags, const void *source, DWORD id, DWORD language, char *out, DWORD size, void *args)
{
    (void)flags; (void)source; (void)id; (void)language; (void)out; (void)size; (void)args;
    return 0;
}

#define NT(major, minor) (0x04000000u | (minor) << 8 | (major))
#define COMMIT "volume System volume Software volume "
#define CLOSED "close close " COMMIT   /* both handles, then the commit */

static int failures;

static void run(const char *what, DWORD system, const char *command, const char *existing,
                DWORD answer, const char *want)
{
    DWORD got;
    version = system;
    registered = existing;
    seen[0] = 0;
    stopped = 0;
    got = WkVendorCommand(command);
    if (got != answer || strcmp(seen, want)) {
        printf("FAIL %s: answer %u (want %u)\n  got  %s\n  want %s\n", what, got, answer, seen, want);
        ++failures;
    }
}

int main(void)
{
    static const DWORD old[] = { NT(3, 10), NT(3, 50), NT(3, 51), NT(4, 0) };
    const char *load = "/load C:\\DRV\\PROBE.SYS", *unload = "/unload C:\\DRV\\PROBE.SYS";
    unsigned i;
    int cases = 0;

    for (i = 0; i < sizeof(old) / sizeof(old[0]); ++i) {
        run("a new driver", old[i], load, NULL, ERROR_SUCCESS, "create mark " COMMIT "start " CLOSED);
        startError = 31;
        run("a new driver that does not start", old[i], load, NULL, 31,
            "create mark " COMMIT "start delete " CLOSED);
        startError = 0;
        markError = 5;
        run("a mark that cannot be written", old[i], load, NULL, 5, "create delete " CLOSED);
        markError = 0;
        /* A commit that fails is told, and nothing is started (record 0197). */
        flushError = 5;
        run("a commit that fails", old[i], load, NULL, 5, "create mark " COMMIT "delete close close " COMMIT);
        flushError = 0;
        createError = ERROR_SERVICE_EXISTS;
        run("a driver loaded before", old[i], load, "C:\\DRV\\PROBE.SYS", ERROR_SUCCESS, "start " CLOSED);
        createError = 0;
        run("an unload", old[i], unload, "C:\\DRV\\PROBE.SYS", ERROR_SUCCESS, "stop delete " CLOSED);
        cases += 6;
    }
    /* From NT 5 on the file system and the registry look after each other. */
    run("Windows 2000", NT(5, 0), load, NULL, ERROR_SUCCESS, "create mark start close close ");
    ++cases;
    if (failures) return 1;
    printf("vendor_commit_test: OK, %d cases\n", cases);
    return 0;
}
