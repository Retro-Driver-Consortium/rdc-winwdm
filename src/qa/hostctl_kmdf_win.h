/* Native HOSTCTL KMDF route registry and file operations (record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HOSTCTL_KMDF_WIN_H
#define WINWDM_HOSTCTL_KMDF_WIN_H

#include "../include/wkhiveflush.h"
#include "hostctl_kmdf_registry.h"

static LONG kmdfRouteBuild(HKEY key, char *build)
{
    LONG error = kmdfRouteString(key, "ActiveBuild", build, WK_WDF_BUILD_CHARS, 0);
    if (error != ERROR_SUCCESS) return error;
    return WkWdfBuildValid(build, (unsigned)strlen(build) + 1, 1) ? ERROR_SUCCESS : ERROR_INVALID_DATA;
}

static LONG kmdfRouteReady(HKEY parent, const char *path, HKEY *snapshot)
{
    HKEY key, ready;
    LONG error = RegOpenKeyEx(parent, path, 0, KEY_READ, &key);
    if (error != ERROR_SUCCESS) return error;
    error = RegOpenKeyEx(key, "Ready", 0, KEY_READ, &ready);
    if (error == ERROR_SUCCESS) {
        RegCloseKey(ready);
        *snapshot = key;
    } else {
        RegCloseKey(key);
    }
    return error;
}

/* WDMHOST's State, read whole; missing when the host published none. */
static LONG kmdfHostState(char *state, DWORD capacity)
{
    HKEY key;
    LONG error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, WK_WDF_HOST_KEY_A, 0, KEY_READ, &key);
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteString(key, WK_WDF_HOST_STATE_A, state, capacity, 0);
    RegCloseKey(key);
    return error;
}

#ifndef HOSTCTL_KMDF_TEST
#include "hostctl_kmdf_route.h"
#include "../rt/rtsha256.h"

typedef BOOL (WINAPI *HC_KMDF_UNLOCK)(SC_LOCK);

typedef struct {
    HANDLE Mutex;
    HKEY Root;
    int NoSnapshot;     /* NT 3.1 to 4.0: the publisher made no Boot\Ready */
    int Offline;        /* write under the SCM lock, WDMHOST stopped or not registered */
    /* Without a snapshot the SCM lock is taken before the selection is
     * classified and held until the write is flushed. */
    SC_HANDLE Scm;
    SC_LOCK Lock;
    HC_KMDF_UNLOCK Unlock;
    int Registered;
    unsigned long HostState;
} HC_KMDF_ROUTE_CONTEXT;

static LONG kmdfRouteFixed(HKEY key, const char *name, DWORD type, void *data, DWORD size)
{
    DWORD actual, bytes = size;
    LONG error = RegQueryValueEx(key, name, NULL, &actual, (BYTE *)data, &bytes);
    if (error == ERROR_MORE_DATA) return ERROR_INVALID_DATA;
    if (error != ERROR_SUCCESS) return error;
    return actual == type && bytes == size ? ERROR_SUCCESS : ERROR_INVALID_DATA;
}

static int kmdfRouteDrive(const char *path)
{
    char c = path[0];
    return ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) &&
        path[1] == ':' && path[2] == '\\';
}

/* Convert the local NT path stored in KitRoot or a service's ImagePath to
 * a Win32 path without expanding arbitrary environment variables. */
static LONG kmdfRouteWinPath(const char *source, char *out, int systemRelative)
{
    UINT size, prefix;
    if (!strncmp(source, "\\??\\", 4)) {
        if (!kmdfRouteDrive(source + 4)) return ERROR_INVALID_DATA;
        source += 4;
    } else if (!strnicmp(source, "\\Device\\HarddiskVolume", 22)) {
        const char global[] = "\\\\?\\GLOBALROOT";
        if (sizeof(global) + strlen(source) > MAX_PATH) return ERROR_INVALID_DATA;
        strcpy(out, global);
        strcat(out, source);
        return ERROR_SUCCESS;
    }
    if (kmdfRouteDrive(source)) {
        strcpy(out, source);
        return ERROR_SUCCESS;
    }
    if (!strnicmp(source, "\\SystemRoot\\", 12)) prefix = 12;
    else if (systemRelative && !strnicmp(source, "%SystemRoot%\\", 13)) prefix = 13;
    else if (systemRelative && !strnicmp(source, "System32\\", 9)) prefix = 0;
    else return ERROR_INVALID_DATA;
    source += prefix;
    size = GetWindowsDirectory(out, MAX_PATH);
    if (!size || size >= MAX_PATH) return ERROR_INVALID_DATA;
    if (size + 1 + strlen(source) >= MAX_PATH) return ERROR_INVALID_DATA;
    strcat(out, "\\");
    strcat(out, source);
    return ERROR_SUCCESS;
}

static LONG kmdfRouteReadFile(const char *path, WkwdfxBlob *image)
{
    HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, high, got, error = ERROR_SUCCESS;
    unsigned char *data = NULL;
    if (file == INVALID_HANDLE_VALUE) return GetLastError();
    SetLastError(ERROR_SUCCESS);
    size = GetFileSize(file, &high);
    if (size == (DWORD)-1 && GetLastError() != ERROR_SUCCESS) error = GetLastError();
    else if (high || !size || size > WK_WDF_FILE_LIMIT) error = ERROR_INVALID_DATA;
    else if (!(data = malloc(size))) error = ERROR_NOT_ENOUGH_MEMORY;
    else if (!ReadFile(file, data, size, &got, NULL)) error = GetLastError();
    else if (got != size) error = ERROR_INVALID_DATA;
    CloseHandle(file);
    if (error == ERROR_SUCCESS) {
        image->data = data;
        image->size = size;
    } else {
        free(data);
    }
    return error;
}

static int kmdfRouteX86(WkwdfxBlob image)
{
    WkwdfxImage meta;
    const unsigned char *p = image.data;
    unsigned long pe;
    if (image.size < 64) return 0;
    pe = p[60] | ((unsigned long)p[61] << 8) |
        ((unsigned long)p[62] << 16) | ((unsigned long)p[63] << 24);
    return pe <= image.size - 6 && p[pe + 4] == 0x4c && p[pe + 5] == 1 &&
        WkwdfxImageMetadata(image, &meta);
}

static LONG kmdfOwnFile(HKEY build, const char *path, const char *sizeName, const char *hashName,
                        unsigned machine)
{
    DWORD size;
    WkwdfxBlob image;
    WkwdfxImage metadata;
    unsigned char expected[32], digest[32];
    LONG error = kmdfRouteFixed(build, sizeName, REG_DWORD, &size, sizeof(size));
    if (error != ERROR_SUCCESS) return error;
    if (!size || size > WK_WDF_FILE_LIMIT) return ERROR_INVALID_DATA;
    error = kmdfRouteFixed(build, hashName, REG_BINARY, expected, sizeof(expected));
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteReadFile(path, &image);
    if (error != ERROR_SUCCESS) return error;
    if (image.size == size && (machine == 0x14c ? kmdfRouteX86(image) :
                                               WkwdfxOwnImage(image, machine, &metadata))) {
        WkSha256(image.data, image.size, digest);
        if (memcmp(digest, expected, sizeof(digest))) error = ERROR_INVALID_DATA;
    } else {
        error = ERROR_INVALID_DATA;
    }
    free((void *)image.data);
    return error;
}

static LONG kmdfCheckOwnRoute(HKEY root)
{
    char id[WK_WDF_BUILD_CHARS], subkey[sizeof(id) + sizeof("Builds\\")];
    char nt[MAX_PATH], path[MAX_PATH];
    HKEY build;
    LONG error;
    DWORD sequence, version = GetVersion();
    unsigned machine = 0x14c;
    const char *prefix = "x86-";
    size_t dir;
    typedef VOID (WINAPI *NativeInfo)(LPSYSTEM_INFO);
    NativeInfo native = (NativeInfo)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "GetNativeSystemInfo");

    if (native) {
        SYSTEM_INFO info;

        native(&info);
        if (info.dwOemId & 0xffff) {
            if ((info.dwOemId & 0xffff) != 9 || (version & 0xffff) != 0x0205)
                return ERROR_NOT_SUPPORTED;
            machine = 0x8664;
            prefix = "amd64-";
        }
    }

    error = kmdfRouteBuild(root, id);
    if (error == ERROR_SUCCESS) error = kmdfRouteString(root, "KitRoot", nt, sizeof(nt), 0);
    if (error == ERROR_SUCCESS) error = kmdfRouteWinPath(nt, path, 0);
    if (error != ERROR_SUCCESS) return error;
    dir = strlen(path);
    if (dir && path[dir - 1] == '\\') path[--dir] = 0;
    if (dir + strlen(id) + sizeof("\\KMDF\\\\WDF01000.SYS") > sizeof(path)) return ERROR_INVALID_DATA;
    strcat(path, "\\KMDF\\");
    strcat(path, id);
    strcat(path, "\\");
    dir = strlen(path);
    strcpy(subkey, "Builds\\");
    strcat(subkey, id);
    error = RegOpenKeyEx(root, subkey, 0, KEY_READ, &build);
    if (error != ERROR_SUCCESS) return error;
    if ((version & 0xff) >= 5) {
        error = kmdfRouteFixed(build, "BuildSequence", REG_DWORD, &sequence, sizeof(sequence));
        if (error == ERROR_SUCCESS && (!sequence || sequence != WkWdfBuildSequence(id, sizeof(id), 1, prefix)))
            error = ERROR_INVALID_DATA;
    }
    strcpy(path + dir, "WDFLDR.SYS");
    if (error == ERROR_SUCCESS) error = kmdfOwnFile(build, path, "WdfLdrSize", "WdfLdrSha256", machine);
    if (error == ERROR_SUCCESS) {
        strcpy(path + dir, "WDF01000.SYS");
        error = kmdfOwnFile(build, path, "Wdf01000Size", "Wdf01000Sha256", machine);
    }
    RegCloseKey(build);
    return error;
}

static LONG kmdfNativeMicrosoftFile(const char *service, const char *fileName,
                                     int hosted, int adopted, char *path, int *mapped)
{
    char keyName[sizeof(HC_KMDF_SERVICES) + 16], image[MAX_PATH], actual[MAX_PATH], role[32];
    const char *leaf;
    HKEY key, parameters;
    DWORD type, start;
    WkwdfxBlob stub;
    LONG error;

    *mapped = 0;
    strcpy(keyName, HC_KMDF_SERVICES);
    strcat(keyName, service);
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, keyName, 0, KEY_READ, &key);
    if (kmdfRouteMissing(error) && hcSame(service, "WdfLdr")) {
        /* An export driver installed by the coinstaller can enter through
         * the kernel's import loader without a service registration. */
        strcpy(image, "System32\\Drivers\\wdfldr.sys");
        return kmdfRouteWinPath(image, path, 1);
    }
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteFixed(key, "Type", REG_DWORD, &type, sizeof(type));
    if (error == ERROR_SUCCESS) error = kmdfRouteFixed(key, "Start", REG_DWORD, &start, sizeof(start));
    if (error == ERROR_SUCCESS && (type != SERVICE_KERNEL_DRIVER || start > SERVICE_DEMAND_START))
        error = ERROR_INVALID_DATA;
    if (error == ERROR_SUCCESS) {
        error = kmdfRouteString(key, "ImagePath", image, sizeof(image), REG_EXPAND_SZ);
        if (kmdfRouteMissing(error)) {
            strcpy(image, "System32\\Drivers\\");
            strcat(image, fileName);
            error = ERROR_SUCCESS;
        }
    }
    if (error == ERROR_SUCCESS) error = kmdfRouteWinPath(image, path, 1);
    if (error == ERROR_SUCCESS && !hosted && !hcSame(hcPathLeaf(path), fileName)) {
        leaf = hcPathLeaf(path);
        strcpy(role, (GetVersion() & 0xffff) == 5 ? "WKW120L_" : "WKS600L_");
        strcat(role, service);
        strcat(role, ".SYS");
        if (!hcSame(leaf, role)) {
            role[6] = 'U';
            if (!hcSame(leaf, role)) error = ERROR_INVALID_DATA;
        }
        if (!adopted) error = ERROR_INVALID_DATA;
        if (error == ERROR_SUCCESS) {
            error = kmdfRouteReadFile(path, &stub);
            if (error == ERROR_SUCCESS) {
                if (!kmdfRouteX86(stub)) error = ERROR_INVALID_DATA;
                free((void *)stub.data);
            }
        }
        if (error == ERROR_SUCCESS) {
            error = RegOpenKeyEx(key, "Parameters", 0, KEY_READ, &parameters);
            if (error == ERROR_SUCCESS) {
                error = kmdfRouteString(parameters, "WkW120Image", actual, sizeof(actual), 0);
                RegCloseKey(parameters);
            }
            if (error == ERROR_SUCCESS) {
                size_t dir = leaf - path;
                if (!*actual || !hcSame(hcPathLeaf(actual), actual) || strchr(actual, ':') ||
                    strchr(actual, '/') || strlen(actual) + dir >= MAX_PATH) error = ERROR_INVALID_DATA;
                else {
                    strcpy(path + dir, actual);
                    *mapped = 1;
                }
            }
        }
    }
    RegCloseKey(key);
    return error;
}

static LONG kmdfCheckMicrosoftRoute(void)
{
    char path[MAX_PATH];
    DWORD version = GetVersion();
    unsigned major = version & 0xff;
    WkwdfxVersion library, loader;
    WkwdfxBlob image;
    int libraryMapped, loaderMapped = 0;
    LONG error = kmdfMicrosoftRegistration(0);

    if (error != ERROR_SUCCESS) return error;
    /* NT 3.1 to 4.0: the hosted pair HOSTCTL kmdf register 1 left in the
     * drivers folder, never the WdfLdr service of Windows 2000 and later. */
    error = kmdfNativeMicrosoftFile("Wdf01000", "wdf01000.sys", major <= 4, major == 5,
                                    path, &libraryMapped);
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteReadFile(path, &image);
    if (error != ERROR_SUCCESS) return error;
    if (!kmdfRouteX86(image) || !WkwdfxVersionOf(image, &library)) error = ERROR_INVALID_DATA;
    free((void *)image.data);
    if (error != ERROR_SUCCESS) return error;
    if (major <= 4) {
        if (!HcKmdfReplaceLeaf(path, sizeof(path), hcPathLeaf(path) - path, "wdfldr.sys"))
            return ERROR_INVALID_DATA;
    }
    else error = kmdfNativeMicrosoftFile("WdfLdr", "wdfldr.sys", 0, major == 5, path, &loaderMapped);
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteReadFile(path, &image);
    if (error != ERROR_SUCCESS) return error;
    if (!kmdfRouteX86(image) || !WkwdfxVersionOf(image, &loader) ||
        library.major != 1 || (library.minor != 9 && library.minor != 11) ||
        (major == 5 && (loaderMapped != libraryMapped || (library.minor == 11 && !loaderMapped))) ||
        loader.major != library.major || loader.minor != library.minor ||
        loader.build != library.build || loader.revision != library.revision)
        error = ERROR_INVALID_DATA;
    free((void *)image.data);
    return error;
}

static long kmdfRouteBegin(void *context)
{
    HC_KMDF_ROUTE_CONTEXT *route = context;
    HKEY boot;
    DWORD wait, version = GetVersion();
    int captured;
    char id[WK_WDF_BUILD_CHARS];
    LONG error;

    if (!HcKmdfRouteSupported(version))
        return ERROR_NOT_SUPPORTED;
    route->Mutex = CreateMutex(NULL, FALSE, WK_WDF_WRITER_MUTEX);
    if (!route->Mutex) return GetLastError();
    wait = WaitForSingleObject(route->Mutex, INFINITE);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        error = GetLastError();
        CloseHandle(route->Mutex);
        route->Mutex = NULL;
        return error ? error : ERROR_GEN_FAILURE;
    }
    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, WK_WDF_ROOT_A, 0, KEY_READ | KEY_SET_VALUE, &route->Root);
    if (error != ERROR_SUCCESS) return error;
    error = kmdfRouteReady(route->Root, "Boot", &boot);
    if (error == ERROR_SUCCESS) {
        error = kmdfRouteRead(boot, "Route", 1, &captured);
        if (error == ERROR_SUCCESS && captured == WK_WDF_OWN) error = kmdfRouteBuild(boot, id);
        RegCloseKey(boot);
    } else if (kmdfRouteMissing(error) && HcKmdfRouteHosted(version)) {
        /* WDMHOST's publisher refused this boot: repairs only (record 0101,
         * amendment for NT 3.1 to 3.51, "HOSTCTL"). */
        route->NoSnapshot = 1;
        error = ERROR_SUCCESS;
    }
    return error;
}

static int kmdfRouteProcessorLimit(void *context)
{
    char state[WK_WDF_HOST_STATE_CHARS];
    DWORD version = GetVersion();
    (void)context;
    if (!HcKmdfRouteNt3(version)) return 0;
    return HcKmdfProcessorLimit(version, kmdfHostState(state, sizeof(state)) == ERROR_SUCCESS ? state : NULL);
}

/* Whether the build that ActiveBuild names fails today's checks as missing
 * or invalid. */
static int kmdfOwnMissing(void *context)
{
    LONG error = kmdfCheckOwnRoute(((HC_KMDF_ROUTE_CONTEXT *)context)->Root);
    return kmdfRouteMissing(error) || error == ERROR_INVALID_DATA;
}

/* Without a snapshot: a broken selection is repaired (own after Verify's
 * checks of ActiveBuild's build; Microsoft's clears it); a healthy one
 * keeps every normal check. Either needs a time no capture runs. */
/* The service database lock, then WDMHOST's state under it (record 0101,
 * amendment for NT 3.1 to 3.51, "HOSTCTL"). LockServiceDatabase and
 * QueryServiceStatus are taken at run time, as adoptionApply and
 * serviceStopped do (both in NT 3.1's advapi32). */
static void kmdfRouteLock(HC_KMDF_ROUTE_CONTEXT *state)
{
    typedef SC_LOCK (WINAPI *LockDatabase)(SC_HANDLE);
    typedef BOOL (WINAPI *ServiceStatusQuery)(SC_HANDLE, LPSERVICE_STATUS);
    HMODULE advapi = GetModuleHandle("ADVAPI32.DLL");
    LockDatabase lockDatabase = advapi ? (LockDatabase)GetProcAddress(advapi, "LockServiceDatabase") : NULL;
    ServiceStatusQuery query = advapi ? (ServiceStatusQuery)GetProcAddress(advapi, "QueryServiceStatus") : NULL;
    SC_HANDLE svc;
    SERVICE_STATUS status;

    state->Unlock = advapi ? (HC_KMDF_UNLOCK)GetProcAddress(advapi, "UnlockServiceDatabase") : NULL;
    state->Registered = 1;
    state->HostState = 0;
    if (!lockDatabase || !state->Unlock || !query) return;
    state->Scm = OpenSCManager(NULL, NULL, SC_MANAGER_LOCK | SC_MANAGER_CONNECT);
    if (state->Scm) state->Lock = lockDatabase(state->Scm);
    if (!state->Lock) return;
    svc = OpenService(state->Scm, HC_HOST_SERVICE, SERVICE_QUERY_STATUS);
    if (svc) {
        if (query(svc, &status)) state->HostState = status.dwCurrentState;
        CloseServiceHandle(svc);
    } else if (GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) {
        state->Registered = 0;
    }
}

static void kmdfRouteUnlock(HC_KMDF_ROUTE_CONTEXT *state)
{
    if (state->Lock) state->Unlock(state->Lock);
    if (state->Scm) CloseServiceHandle(state->Scm);
    state->Lock = NULL;
    state->Scm = NULL;
}

static int kmdfRouteRepairable(void *context, int route)
{
    HC_KMDF_ROUTE_CONTEXT *state = context;
    char host[WK_WDF_HOST_STATE_CHARS];
    int pending, configured = WK_WDF_INVALID, write, mode;
    LONG error;
    HKEY boot;

    (void)route;
    if (!state->NoSnapshot) return HC_KMDF_ROUTE_NORMAL;
    /* The lock first, then the publication and the selection read again
     * under it: no capture can start from here to the flushed write. A
     * snapshot published meanwhile asks for the command again. */
    kmdfRouteLock(state);
    if (kmdfRouteReady(state->Root, "Boot", &boot) == ERROR_SUCCESS) {
        RegCloseKey(boot);
        return HC_KMDF_ROUTE_REFUSE;
    }
    write = HcKmdfNoSnapshotWrite(kmdfHostState(host, sizeof(host)) == ERROR_SUCCESS ? host : NULL);
    error = kmdfRouteRead(state->Root, "PendingRoute", 0, &pending);
    if (error == ERROR_SUCCESS)
        pending = pending == WK_WDF_OWN ? HC_KMDF_PENDING_OWN : HC_KMDF_PENDING_MICROSOFT;
    else if (kmdfRouteMissing(error)) pending = HC_KMDF_PENDING_NONE;
    else if (error == ERROR_INVALID_DATA) pending = HC_KMDF_PENDING_MALFORMED;
    else pending = -1;
    if (kmdfRouteRead(state->Root, "Route", 0, &configured) != ERROR_SUCCESS)
        configured = WK_WDF_INVALID;
    /* The effective selection: a valid PendingRoute, else Route. A healthy
     * one is switched only offline, with every normal check. */
    mode = HcKmdfRepairMode(pending, configured == WK_WDF_OWN, kmdfOwnMissing, state);
    write = HcKmdfNoSnapshotPlan(mode, write);
    if (write == HC_KMDF_WRITE_REFUSED) return HC_KMDF_ROUTE_REFUSE;
    state->Offline = write == HC_KMDF_WRITE_OFFLINE;
    return mode;
}

static LONG kmdfRouteWrite(HKEY root, const char *route)
{
    LONG error = RegSetValueEx(root, "PendingRoute", 0, REG_SZ,
                               (const BYTE *)route, (DWORD)strlen(route) + 1);
    return error == ERROR_SUCCESS ? WkRegFlushKey(root) : error;
}

/* Offline (record 0101, amendment for NT 3.1 to 3.51, "HOSTCTL"): every
 * service start fails while the lock is held, so WDMHOST, stopped under
 * it, runs no capture until the write is flushed and the lock released.
 * LockServiceDatabase and QueryServiceStatus are taken at run time, as
 * adoptionApply and serviceStopped do (both in NT 3.1's advapi32). */
static long kmdfRouteWriteOffline(HC_KMDF_ROUTE_CONTEXT *state, const char *route)
{
    if (!HcKmdfOfflineAllowed(state->Lock != NULL, state->Registered, state->HostState))
        return HC_KMDF_ROUTE_NOT_OFFLINE;
    return kmdfRouteWrite(state->Root, route);
}

static long kmdfRouteVerify(void *context, int route, int *invalid)
{
    HC_KMDF_ROUTE_CONTEXT *state = context;
    LONG error = route == WK_WDF_OWN ? kmdfCheckOwnRoute(state->Root) : kmdfCheckMicrosoftRoute();
    *invalid = kmdfRouteMissing(error) || error == ERROR_INVALID_DATA;
    return error;
}

static long kmdfRouteSetPending(void *context, const char *route)
{
    HC_KMDF_ROUTE_CONTEXT *state = context;
    /* Flushed either way: "for the next Windows start" is said only of a
     * value that is on the disk. */
    return state->Offline ? kmdfRouteWriteOffline(state, route) : kmdfRouteWrite(state->Root, route);
}

/* Microsoft's route on NT 3.1 to 4.0 binds only at the host's WDM 6.00
 * (record 0086, section 5); the own route and the native systems at any. */
static int kmdfRouteLevelMissing(void *context, int route)
{
    DWORD version = GetVersion();
    (void)context;
    return route == WK_WDF_MICROSOFT && !(version & 0x80000000UL) && (version & 0xff) < 5 &&
        configuredApproximate() != WH_LEVEL_600;
}

static int kmdfRouteCommand(int argc, char **argv)
{
    HC_KMDF_ROUTE_CONTEXT state = { NULL, NULL, 0, 0, NULL, NULL, NULL, 1, 0 };
    HC_KMDF_ROUTE_OPS ops;
    char line[256];
    int result;
    ops.Context = &state;
    ops.Begin = kmdfRouteBegin;
    ops.Verify = kmdfRouteVerify;
    ops.SetPending = kmdfRouteSetPending;
    ops.LevelMissing = kmdfRouteLevelMissing;
    ops.ProcessorLimit = kmdfRouteProcessorLimit;
    ops.Repairable = kmdfRouteRepairable;
    result = HcKmdfRouteCommand(argc, argv, &ops, line);
    kmdfRouteUnlock(&state);
    if (state.Root) RegCloseKey(state.Root);
    if (state.Mutex) {
        ReleaseMutex(state.Mutex);
        CloseHandle(state.Mutex);
    }
    printf("%s\n", line);
    return result;
}

#endif

static int kmdfRouteStatus(void)
{
    HKEY root, boot, decision, check;
    char hostState[WK_WDF_HOST_STATE_CHARS];
    int rc = 0, configured = 0, pending = 0, running = 0, selected = 0;
    DWORD os = GetVersion();
    LONG error;
    char active[WK_WDF_BUILD_CHARS], captured[WK_WDF_BUILD_CHARS];
    const char *activeBuild = "unavailable", *runningBuild = "unavailable";
    const char *pendingRoute = "unavailable", *pair = "unavailable";
    int election = !(os & 0x80000000UL) && ((os & 0xff) == 5 || (os & 0xffff) == 6);

    error = RegOpenKeyEx(HKEY_LOCAL_MACHINE, WK_WDF_ROOT_A, 0, KEY_READ, &root);
    if (kmdfRouteMissing(error)) {
        (void)kmdfMicrosoftLegacy(0, !(os & 0x80000000UL) && (os & 0xff) >= 6, &configured);
        activeBuild = pendingRoute = "none";
        rc = 1;                     /* No running snapshot was published. */
    } else if (error != ERROR_SUCCESS) {
        rc = 1;
    } else {
        error = kmdfRouteRead(root, "Route", 0, &configured);
        if (kmdfRouteMissing(error)) error = kmdfMicrosoftLegacy(0, 0, &configured);
        if (error != ERROR_SUCCESS) rc = 1;
        error = kmdfRouteBuild(root, active);
        if (error == ERROR_SUCCESS) activeBuild = active;
        else if (kmdfRouteMissing(error)) {
            activeBuild = "none";
            if (configured == WK_WDF_OWN) rc = 1;
        } else rc = 1;
        error = kmdfRouteRead(root, "PendingRoute", 0, &pending);
        if (error == ERROR_SUCCESS) pendingRoute = kmdfRouteToken(pending);
        else if (kmdfRouteMissing(error)) pendingRoute = "none";
        else rc = 1;
        error = kmdfRouteReady(root, "Boot", &boot);
        if (error == ERROR_SUCCESS) {
            error = kmdfRouteRead(boot, "Route", 1, &running);
            if (error == ERROR_SUCCESS && running == WK_WDF_OWN) {
                error = kmdfRouteBuild(boot, captured);
                if (error == ERROR_SUCCESS) runningBuild = captured;
            } else if (error == ERROR_SUCCESS) {
                runningBuild = "none";
            }
            if (error == ERROR_SUCCESS) {
                if (!election || running == WK_WDF_OFF) pair = "n/a";
                else if (running == WK_WDF_MICROSOFT) pair = "microsoft";
                else {
                    error = RegOpenKeyEx(boot, "Decision", 0, KEY_READ, &check);
                    if (kmdfRouteMissing(error)) {
                        pair = "undecided";
                        error = ERROR_SUCCESS;
                    } else if (error == ERROR_SUCCESS) {
                        RegCloseKey(check);
                        error = kmdfRouteReady(boot, "Decision", &decision);
                        if (error == ERROR_SUCCESS) {
                            error = kmdfRouteRead(decision, "Pair", 0, &selected);
                            if (error == ERROR_SUCCESS) pair = kmdfRouteToken(selected);
                            RegCloseKey(decision);
                        }
                    }
                }
            }
            RegCloseKey(boot);
        }
        if (error != ERROR_SUCCESS) rc = 1;
        RegCloseKey(root);
    }
    printf("Configured route: %s\nActive build: %s\nPending route: %s\n"
           "Running route: %s\nRunning build: %s\nAdopted-driver pair: %s\n",
           kmdfRouteToken(configured), activeBuild, pendingRoute, kmdfRouteToken(running),
           runningBuild, pair);
    /* NT 3.1 to 4.0: WDMHOST's own decision, whether or not Boot\Ready
     * exists (record 0101, amendment for NT 3.1 to 3.51). */
    if (!(os & 0x80000000UL) && (os & 0xff) <= 4) {
        error = kmdfHostState(hostState, sizeof(hostState));
        if (error == ERROR_SUCCESS) {
            printf("Host state: %s\n", hostState);
        } else if (kmdfRouteMissing(error)) {
            printf("Host state: unknown (the host did not publish its state this boot)\n");
        } else {
            printf("Host state: unavailable\n");
            rc = 1;
        }
    }
    return rc;
}
#endif
