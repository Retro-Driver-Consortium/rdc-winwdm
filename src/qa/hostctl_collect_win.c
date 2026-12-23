/* Read-only Win32 sources and report publishing (record 0145).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "hostctl_collect.h"
#ifdef HOSTCTL_COLLECT_FAKE
#include "hostctl_collect_fake.h"
#else
#include "wkrt.h"
#endif
#include "../host/hcontrol.h"
#include "../include/wk_log.h"
#include "hostctl_kmdf_registry.h"
#include "hostctl_registry_paths.h"
#include "../include/wkwdfx_ledger.h"
#include "wkwdfx/wkwdfx_core.h"
#include "../rt/rtsha256.h"

#define HC_STRINGIFY_INNER(value) #value
#define HC_STRINGIFY(value) HC_STRINGIFY_INNER(value)

#ifndef WK_KIT_VERSION
#error WK_KIT_VERSION is required
#endif
typedef char HC_VERSION_REQUIRED[sizeof(HC_STRINGIFY(WK_KIT_VERSION)) > 1 ? 1 : -1];
#define HC_NATIVE_VIEW 0x0100
#define HC_REPARSE_POINT 0x0400
#define HC_OPEN_REPARSE_POINT 0x00200000UL
#define HC_SERVICES "System\\CurrentControlSet\\Services"
#define HC_CONTROL "System\\CurrentControlSet\\Control\\WdmKit"
#define HC_HOST_DRIVERS HC_SERVICES "\\WDMHOST\\Drivers"

typedef BOOL (WINAPI *HC_DISABLE_FS)(PVOID *);
typedef BOOL (WINAPI *HC_REVERT_FS)(PVOID);

typedef struct {
    HMODULE Kernel;
    HC_DISABLE_FS DisableFs;
    HC_REVERT_FS RevertFs;
    REGSAM View;
    int NineX, X64, Reparse, VistaOrLater, Nt5, Nt3;
    unsigned ImageMachine;
    char Windows[MAX_PATH], Drivers[MAX_PATH], System[MAX_PATH], Temp[MAX_PATH];
} HC_MACHINE;

typedef struct {
    HANDLE File;
    DWORD Error;
    char Temp[MAX_PATH], Destination[MAX_PATH];
} HC_SAVE;

static char reportData[HC_REPORT_BYTES];
static char tailData[HC_TAIL_BYTES];
static unsigned char readBuffer[8192];
typedef char HC_TAIL_FITS[(HC_TAIL_BYTES >= WK_LOG_RING_BYTES) ? 1 : -1];

static HC_RESULT errorReason(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_INVALID_NAME:
    case ERROR_DEV_NOT_EXIST: case ERROR_SERVICE_DOES_NOT_EXIST:
        return HC_MISSING;
    case ERROR_ACCESS_DENIED: return HC_DENIED;
    case ERROR_MORE_DATA: return HC_LIMIT;
    }
    return HC_READ_FAILED;
}

static int absent(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int joinPath(char *out, const char *dir, const char *name)
{
    size_t a = strlen(dir), b = strlen(name);
    int slash = a && dir[a - 1] != '\\';
    if (!a || a + slash + b >= MAX_PATH) return 0;
    memcpy(out, dir, a);
    if (slash) out[a++] = '\\';
    memcpy(out + a, name, b + 1);
    return 1;
}

static int letter(int ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

static int deviceLeaf(const char *leaf)
{
    static const char *const names[] = {"CON", "PRN", "AUX", "NUL", "CLOCK$", "CONIN$", "CONOUT$"};
    unsigned i, bytes = 0;
    while (leaf[bytes] && leaf[bytes] != '.') ++bytes;
    while (bytes && leaf[bytes - 1] == ' ') --bytes;
    for (i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        if (bytes == strlen(names[i]) && !strnicmp(leaf, names[i], bytes)) return 1;
    }
    return bytes == 4 && leaf[3] >= '0' && leaf[3] <= '9' &&
           (!strnicmp(leaf, "COM", 3) || !strnicmp(leaf, "LPT", 3));
}

static int driverLeaf(const char *name)
{
    unsigned i, n = (unsigned)strlen(name);
    if (n <= 4 || n > 120 || stricmp(name + n - 4, ".sys") || deviceLeaf(name)) return 0;
    for (i = 0; i < n; ++i) {
        unsigned ch = (unsigned char)name[i];
        if (letter(ch) || (ch >= '0' && ch <= '9')) continue;
        if (i && (ch == '-' || ch == '_' || ch == '~' || (ch == '.' && name[i - 1] != '.'))) continue;
        return 0;
    }
    return 1;
}

static int localPath(const char *path)
{
    const char *part, *p;
    if (!letter(path[0]) || path[1] != ':' || path[2] != '\\') return 0;
    part = path + 3;
    for (p = part; ; ++p) {
        unsigned ch = (unsigned char)*p;
        if (ch == '\\' || !ch) {
            if (p != part && (p[-1] == ' ' || p[-1] == '.')) return 0;
            if (ch && p == part) return 0;
            if (!ch) return 1;
            part = p + 1;
        } else if (ch < 32 || ch > 126 || strchr("/:*?\"<>|", ch)) return 0;
    }
}

static int safeDestination(const char *path, HC_SAVE *save, char **leaf)
{
    DWORD bytes;
    const char *p;
    if (!*path) return 0;
    if ((path[0] == '\\' || path[0] == '/') && (path[1] == '\\' || path[1] == '/')) return 0;
    for (p = path; *p; ++p)
        if ((*p == ':' && (p != path + 1 || !letter(path[0]))) || strchr("*?\"<>|", *p)) return 0;
    bytes = GetFullPathNameA(path, sizeof(save->Destination), save->Destination, leaf);
    return bytes && bytes < sizeof(save->Destination) && *leaf && **leaf &&
           localPath(save->Destination) && !deviceLeaf(*leaf);
}

static void machineInfo(HC_MACHINE *machine, HC_REPORT *report)
{
    typedef BOOL (WINAPI *VERSION_FN)(LPOSVERSIONINFOA);
    typedef VOID (WINAPI *INFO_FN)(LPSYSTEM_INFO);
    typedef UINT (WINAPI *WINDOWS_FN)(LPSTR, UINT);
    typedef DWORD (WINAPI *TEMP_FN)(DWORD, LPSTR);
    OSVERSIONINFOA version;
    SYSTEM_INFO info;
    const char *arch = "unknown", *csd = NULL;
    ULONG major, minor, build;
    int knownBuild;
    DWORD raw;
    VERSION_FN query;
    INFO_FN system;
    WINDOWS_FN windows;
    TEMP_FN getTemp;
    UINT bytes;

    memset(machine, 0, sizeof(*machine));
    machine->Kernel = GetModuleHandleA("KERNEL32.DLL");
    query = (VERSION_FN)GetProcAddress(machine->Kernel, "GetVersionExA");
    memset(&version, 0, sizeof(version));
    version.dwOSVersionInfoSize = sizeof(version);
    if (query && query(&version) && (version.dwPlatformId == VER_PLATFORM_WIN32_NT ||
                                    version.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS)) {
        machine->NineX = version.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS;
        major = version.dwMajorVersion;
        minor = version.dwMinorVersion;
        build = machine->NineX ? version.dwBuildNumber & 0xffffUL : version.dwBuildNumber;
        knownBuild = 1;
        csd = version.szCSDVersion[sizeof(version.szCSDVersion) - 1] == 0 ?
              version.szCSDVersion : " ";
    } else {
        raw = GetVersion();
        machine->NineX = (raw & 0x80000000UL) != 0;
        major = LOBYTE(LOWORD(raw));
        minor = HIBYTE(LOWORD(raw));
        build = HIWORD(raw);
        knownBuild = !machine->NineX;
    }
    machine->Nt5 = !machine->NineX && major == 5;
    machine->Nt3 = !machine->NineX && major < 4;
    machine->Reparse = !machine->NineX && major >= 5;
    machine->VistaOrLater = !machine->NineX && major >= 6;
    system = (INFO_FN)GetProcAddress(machine->Kernel, "GetNativeSystemInfo");
    if (!system) system = (INFO_FN)GetProcAddress(machine->Kernel, "GetSystemInfo");
    if (system) {
        memset(&info, 0xff, sizeof(info));
        system(&info);
        switch (info.wProcessorArchitecture) {
        case 0: arch = "x86"; machine->ImageMachine = 0x014c; break;
        case 6: arch = "ia64"; break;
        case 9: arch = "x64"; machine->X64 = 1; machine->ImageMachine = 0x8664; break;
        case 12: arch = "arm64"; machine->X64 = 1; break;
        }
    }
    if (machine->X64) {
        machine->View = HC_NATIVE_VIEW;
        machine->DisableFs = (HC_DISABLE_FS)GetProcAddress(machine->Kernel, "Wow64DisableWow64FsRedirection");
        machine->RevertFs = (HC_REVERT_FS)GetProcAddress(machine->Kernel, "Wow64RevertWow64FsRedirection");
    }
    HcReportSystem(report, machine->NineX ? "9x" : "NT", major, minor, knownBuild, build, arch, csd);

    windows = (WINDOWS_FN)GetProcAddress(machine->Kernel, "GetSystemWindowsDirectoryA");
    if (!windows) windows = GetWindowsDirectoryA;
    bytes = windows(machine->Windows, sizeof(machine->Windows));
    if (!bytes || bytes >= sizeof(machine->Windows)) machine->Windows[0] = 0;
    if (machine->X64) {
        if (!joinPath(machine->System, machine->Windows, "System32")) machine->System[0] = 0;
    } else {
        bytes = GetSystemDirectoryA(machine->System, sizeof(machine->System));
        if (!bytes || bytes >= sizeof(machine->System)) machine->System[0] = 0;
    }
    if (!joinPath(machine->Drivers, machine->System, "Drivers")) machine->Drivers[0] = 0;
    getTemp = (TEMP_FN)GetProcAddress(machine->Kernel, "GetTempPathA");
    bytes = getTemp ? getTemp(sizeof(machine->Temp), machine->Temp) : 0;
    if (!bytes || bytes >= sizeof(machine->Temp)) machine->Temp[0] = 0;
}

static HANDLE controlOpen(const char *name, DWORD access)
{
    return CreateFileA(name, access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, 0, NULL);
}

static HC_RESULT controlRead(HANDLE dev, DWORD code, void *request, DWORD requestBytes,
                             void *reply, DWORD capacity, DWORD *got)
{
    *got = 0;
    if (DeviceIoControl(dev, code, request, requestBytes, reply, capacity, got, NULL)) return HC_OK;
    if (GetLastError() == ERROR_INVALID_FUNCTION || GetLastError() == ERROR_NOT_SUPPORTED)
        return HC_INVALID;
    return errorReason(GetLastError());
}

static void commonEvents(HC_REPORT *report, int vxd)
{
    static WK_DIAG_VXD_EVENTS reply;
    WK_EVLOG_REQUEST request = {WK_EVLOG_VERSION, WK_EVLOG_READ, 0};
    const char *source = vxd ? "WKW120" : "WDMHOST";
    HANDLE dev = controlOpen(vxd ? "\\\\.\\WKW120" : "\\\\.\\WDMHOST", vxd ? 0 : GENERIC_READ);
    HC_RESULT result;
    DWORD got;
    unsigned attempt;

    if (dev == INVALID_HANDLE_VALUE) {
        HcStatus(report, source, errorReason(GetLastError()));
        return;
    }
    for (attempt = 0; ; ++attempt) {
        if (vxd)
            result = controlRead(dev, WK_LOG_EVENTS, NULL, 0, &reply, sizeof(reply), &got);
        else
            result = controlRead(dev, WH_IOCTL_EVENTS, &request, sizeof(request),
                                 &reply.Header, sizeof(reply) - offsetof(WK_DIAG_VXD_EVENTS, Header), &got);
        if (result == HC_OK || GetLastError() != ERROR_BUSY || attempt) break;
    }
    CloseHandle(dev);
    if (result != HC_OK) HcStatus(report, source, result);
    else if ((vxd && (got != sizeof(reply) || reply.cbSize != sizeof(reply) ||
                      reply.Version != WK_DIAG_VERSION || reply.Header.Retained > WK_EVLOG_CAPACITY)) ||
             (!vxd && got < sizeof(reply.Header)))
        HcStatus(report, source, HC_INVALID);
    else HcEvents(report, source, &reply.Header, reply.Records,
                  vxd ? sizeof(reply.Header) + reply.Header.Retained * sizeof(reply.Records[0]) : got);
}

static HC_RESULT logInfo(HANDLE dev, WK_LOG_INFO_REPLY *info)
{
    DWORD got;
    HC_RESULT result = controlRead(dev, WK_LOG_INFO, NULL, 0, info, sizeof(*info), &got);
    if (result != HC_OK) return result;
    if (got != sizeof(*info) || info->Version != 2 || info->RingBytes != WK_LOG_RING_BYTES ||
        info->Retained > info->RingBytes) return HC_INVALID;
    return HC_OK;
}

static HC_RESULT liveSnapshot(HANDLE dev, WK_LOG_INFO_REPLY *start)
{
    WK_LOG_INFO_REPLY current;
    WK_LOG_READ_REQUEST request;
    unsigned attempt;
    for (attempt = 0; attempt < 2; ++attempt) {
        HC_RESULT result = logInfo(dev, start);
        if (result != HC_OK) return result;
        request.Offset = 0;
        while (request.Offset < start->Retained) {
            DWORD got = 0, count = start->Retained - request.Offset;
            int shortRead;
            if (count > 2048) count = 2048;
            shortRead = !DeviceIoControl(dev, WK_LOG_READ, &request, sizeof(request),
                                         tailData + request.Offset, count, &got, NULL);
            if (shortRead && GetLastError() != ERROR_MORE_DATA) return errorReason(GetLastError());
            result = logInfo(dev, &current);
            if (result != HC_OK) return result;
            if (current.Generation != start->Generation || current.Lost != start->Lost) break;
            if (got != count) return HC_INVALID;
            request.Offset += got;
        }
        if (request.Offset == start->Retained) return HC_OK;
    }
    return HC_CHANGED;
}

static void liveLog(HC_REPORT *report)
{
    const char *source = "WDMKIT.Text";
    HANDLE dev = controlOpen("\\\\.\\WDMKIT", 0);
    WK_LOG_INFO_REPLY info;
    HC_RESULT result;
    if (dev == INVALID_HANDLE_VALUE) {
        HcStatus(report, source, errorReason(GetLastError()));
        source = "WKW120.Text";
        dev = controlOpen("\\\\.\\WKW120", 0);
    }
    if (dev == INVALID_HANDLE_VALUE) {
        HcStatus(report, source, errorReason(GetLastError()));
        return;
    }
    result = liveSnapshot(dev, &info);
    CloseHandle(dev);
    if (result != HC_OK) {
        HcStatus(report, source, result);
        return;
    }
    HcNumber(report, source, "Generation", info.Generation);
    HcNumber(report, source, "Retained", info.Retained);
    HcNumber(report, source, "Lost", info.Lost);
    HcTextLog(report, source, tailData, (unsigned)info.Retained, 0, 0);
}

static int sameFile(const BY_HANDLE_FILE_INFORMATION *a, const BY_HANDLE_FILE_INFORMATION *b)
{
    return a->nFileSizeLow == b->nFileSizeLow && a->nFileSizeHigh == b->nFileSizeHigh &&
           a->dwVolumeSerialNumber == b->dwVolumeSerialNumber &&
           a->nFileIndexLow == b->nFileIndexLow && a->nFileIndexHigh == b->nFileIndexHigh &&
           a->ftLastWriteTime.dwLowDateTime == b->ftLastWriteTime.dwLowDateTime &&
           a->ftLastWriteTime.dwHighDateTime == b->ftLastWriteTime.dwHighDateTime;
}

static HC_RESULT seekFile(HANDLE file, DWORD offset)
{
    LONG high = 0;
    /* A non-NULL high word makes the low word unsigned, even above 2 GiB. */
    SetLastError(NO_ERROR);
    if (SetFilePointer(file, (LONG)offset, &high, FILE_BEGIN) != offset || high ||
        (offset == 0xffffffffUL && GetLastError() != NO_ERROR)) return HC_READ_FAILED;
    return HC_OK;
}

/* The path is already limited to a documented directory and known leaf.
 * Reject reparse points in the directory chain as well as the leaf. */
static HANDLE openRegular(const HC_MACHINE *machine, char *path, int native)
{
    PVOID previous = NULL;
    HANDLE file = INVALID_HANDLE_VALUE;
    DWORD attributes, error = ERROR_ACCESS_DENIED;
    char *p;
    if (!localPath(path)) {
        SetLastError(ERROR_INVALID_NAME);
        return INVALID_HANDLE_VALUE;
    }
    if (native && machine->X64 &&
        (!machine->DisableFs || !machine->RevertFs || !machine->DisableFs(&previous))) {
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    for (p = path + 3; (p = strchr(p, '\\')) != NULL; ++p) {
        *p = 0;
        attributes = GetFileAttributesA(path);
        *p = '\\';
        if (attributes == 0xffffffffUL) { error = GetLastError(); goto done; }
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & HC_REPARSE_POINT)) goto done;
    }
    attributes = GetFileAttributesA(path);
    if (attributes == 0xffffffffUL) { error = GetLastError(); goto done; }
    if (attributes & (FILE_ATTRIBUTE_DIRECTORY | HC_REPARSE_POINT)) goto done;
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                       machine->Reparse ? HC_OPEN_REPARSE_POINT : 0, NULL);
    if (file == INVALID_HANDLE_VALUE) error = GetLastError();
done:
    if (native && machine->X64 && !machine->RevertFs(previous)) {
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
        error = ERROR_ACCESS_DENIED;
    }
    if (file == INVALID_HANDLE_VALUE) SetLastError(error);
    return file;
}

static int regularInfo(const HC_MACHINE *machine, HANDLE file, BY_HANDLE_FILE_INFORMATION *info)
{
    typedef DWORD (WINAPI *FILE_TYPE_FN)(HANDLE);
    FILE_TYPE_FN type = (FILE_TYPE_FN)GetProcAddress(machine->Kernel, "GetFileType");
    return (!type || type(file) == FILE_TYPE_DISK) && GetFileInformationByHandle(file, info) &&
           !(info->dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | HC_REPARSE_POINT));
}

static void fileLog(HC_REPORT *report, const HC_MACHINE *machine, const char *dir,
                    const char *leaf, int setup)
{
    char path[MAX_PATH];
    HANDLE file;
    BY_HANDLE_FILE_INFORMATION before, after;
    HC_RESULT result = HC_READ_FAILED;
    DWORD offset = 0, bytes = 0, got, limit = setup ? HC_TAIL_BYTES : WK_LOG_RING_BYTES;
    int partial = 0;

    if (!joinPath(path, dir, leaf)) {
        HcStatus(report, leaf, HC_MISSING);
        return;
    }
    file = openRegular(machine, path, 0);
    if (file == INVALID_HANDLE_VALUE) {
        HcStatus(report, leaf, errorReason(GetLastError()));
        return;
    }
    if (regularInfo(machine, file, &before)) {
        if (before.nFileSizeHigh) result = HC_LIMIT;
        else {
            bytes = before.nFileSizeLow;
            if (bytes > limit) {
                offset = bytes - limit;
                bytes = limit;
                partial = 1;
            }
            if (seekFile(file, offset) == HC_OK &&
                (!bytes || (ReadFile(file, tailData, bytes, &got, NULL) && got == bytes)) &&
                regularInfo(machine, file, &after))
                result = sameFile(&before, &after) ? HC_OK : HC_CHANGED;
        }
    }
    if (!CloseHandle(file) && result == HC_OK) result = HC_READ_FAILED;
    if (result != HC_OK) HcStatus(report, leaf, result);
    else HcTextLog(report, leaf, tailData, (unsigned)bytes, partial, setup);
}

/* Setup's log has an 8.3 name on NT 3.x (gui/kmdfnt3.h, WkSetupLogName);
 * an earlier release wrote the long one there, read while the new is absent. */
static const char *setupLog(const HC_MACHINE *machine)
{
    static const char *const leaves[] = { "WWSETUP.LOG", "WINWDM-SETUP.LOG" };
    char path[MAX_PATH];
    HANDLE file;
    int i;
    for (i = machine->Nt3 ? 0 : 1; i < 2; ++i) {
        if (!joinPath(path, machine->Temp, leaves[i])) break;
        file = openRegular(machine, path, 0);
        if (file == INVALID_HANDLE_VALUE) {
            if (errorReason(GetLastError()) == HC_MISSING) continue;
            break;
        }
        CloseHandle(file);
        break;
    }
    return leaves[i < 2 ? i : machine->Nt3 ? 0 : 1];
}

static size_t budgetEnd(size_t start, size_t end, size_t budget)
{
    return start < end && budget < end - start ? start + budget : end;
}

static size_t reserveBudget(const HC_REPORT *report, size_t reserve)
{
    return HcRemaining(report) > reserve ? report->Limit - reserve : report->Used;
}

static HC_RESULT keyOpen(const HC_MACHINE *machine, HKEY base, const char *name, HKEY *key)
{
    LONG err = RegOpenKeyExA(base, name, 0, KEY_READ | machine->View, key);
    return err == ERROR_SUCCESS ? HC_OK : errorReason((DWORD)err);
}

static HC_RESULT numberValue(HKEY key, const char *name, DWORD *value)
{
    DWORD type, bytes = sizeof(*value);
    LONG err = RegQueryValueExA(key, name, NULL, &type, (BYTE *)value, &bytes);
    if (err != ERROR_SUCCESS) return errorReason((DWORD)err);
    return type == REG_DWORD && bytes == sizeof(*value) ? HC_OK : HC_INVALID;
}

static HC_RESULT stringValue(HKEY key, const char *name, char *value, DWORD cap, int expand)
{
    DWORD bytes = cap, type;
    LONG err = RegQueryValueExA(key, name, NULL, &type, (BYTE *)value, &bytes);
    if (err != ERROR_SUCCESS) return errorReason((DWORD)err);
    if ((type != REG_SZ && !(expand && type == REG_EXPAND_SZ)) || !bytes ||
        bytes > cap || value[bytes - 1] || strlen(value) + 1 != bytes) return HC_INVALID;
    return HC_OK;
}

typedef struct {
    const char *Name;
    DWORD Max;
} HC_SETTING;

static void settings(HC_REPORT *report, const char *source, HKEY key, const HC_SETTING *list)
{
    for (; list->Name; ++list) {
        DWORD value;
        HC_RESULT result = numberValue(key, list->Name, &value);
        if (result == HC_OK && value > list->Max) result = HC_INVALID;
        if (result == HC_OK) HcNumber(report, source, list->Name, value);
        else HcField(report, source, list->Name, HcOmission(result));
    }
}

static void settingsKey(HC_REPORT *report, const HC_MACHINE *machine, const char *source,
                        const char *path, const HC_SETTING *list)
{
    HKEY key;
    HC_RESULT result = keyOpen(machine, HKEY_LOCAL_MACHINE, path, &key);
    if (result != HC_OK) HcStatus(report, source, result);
    else {
        settings(report, source, key, list);
        RegCloseKey(key);
    }
}

static HC_RESULT readyKey(const HC_MACHINE *machine, HKEY base, const char *name, HKEY *key)
{
    HKEY ready;
    HC_RESULT result = keyOpen(machine, base, name, key);
    if (result != HC_OK) return result;
    result = keyOpen(machine, *key, "Ready", &ready);
    if (result == HC_OK) RegCloseKey(ready);
    else RegCloseKey(*key);
    return result == HC_MISSING ? HC_NOT_OBSERVED : result;
}

static int imageFile(HC_REPORT *, const HC_MACHINE *, const char *, const char *,
                     const char *, const char *, int, int *);

static void ownKmdfImages(HC_REPORT *report, const HC_MACHINE *machine, HKEY root, HKEY source,
                          const char *label)
{
    char kit[MAX_PATH], folder[MAX_PATH], path[MAX_PATH], id[WK_WDF_BUILD_CHARS];
    HC_RESULT result = stringValue(root, "KitRoot", kit, sizeof(kit), 0);
    const char *base = kit;
    if (result == HC_OK) result = stringValue(source, "ActiveBuild", id, sizeof(id), 0);
    if (result == HC_OK) {
        if (!strncmp(base, "\\??\\", 4)) base += 4;
        if (!localPath(base) ||
            !WkWdfBuildSequence(id, sizeof(id), 1, machine->X64 ? "amd64-" : "x86-") ||
            !joinPath(folder, base, "KMDF") || !joinPath(path, folder, id)) result = HC_INVALID;
    }
    if (result != HC_OK) HcStatus(report, label, result);
    else {
        char sourceLabel[48];
        HcField(report, label, "Framework", "own");
        sprintf(sourceLabel, "%s.Loader", label);
        imageFile(report, machine, sourceLabel, "kit", path, "WDFLDR.SYS", 0, NULL);
        sprintf(sourceLabel, "%s.Library", label);
        imageFile(report, machine, sourceLabel, "kit", path, "WDF01000.SYS", 0, NULL);
    }
}

enum { CONFIGURED_ROUTE, PENDING_ROUTE, BOOT_ROUTE, BOOT_PAIR, ROUTE_COUNT };

typedef struct {
    int Route[ROUTE_COUNT];
    HC_RESULT Result[ROUTE_COUNT], Boot;
    char Build[WK_WDF_BUILD_CHARS];
} HC_KMDF_ROUTES;

static void kmdf(HC_REPORT *report, const HC_MACHINE *machine, HC_KMDF_ROUTES *routes)
{
    const char *const values[] = {"Route", "PendingRoute", "Route"};
    const char *const labels[] = {"Route", "PendingRoute", "Boot.Route"};
    char value[HC_INPUT_LINE + 1];
    HKEY root, boot;
    HC_RESULT result = keyOpen(machine, HKEY_LOCAL_MACHINE, WK_WDF_ROOT_A, &root);
    HC_RESULT bootResult;
    unsigned i;
    memset(routes, 0, sizeof(*routes));
    routes->Boot = HC_MISSING;
    for (i = 0; i < ROUTE_COUNT; ++i) routes->Result[i] = HC_MISSING;
    if (result != HC_OK) {
        int route = 0;
        /* Record 0180, section 3.5: on Windows 95, 98 and Me the route is the
         * own one or off; Microsoft's pair is reported apart (legacyKmdf). */
        if (result == HC_MISSING && machine->NineX) {
            route = WK_WDF_OFF;
            result = HC_OK;
        } else if (result == HC_MISSING) {
            LONG error = kmdfMicrosoftLegacy(machine->View, machine->VistaOrLater, &route);
            if (error != ERROR_SUCCESS) result = errorReason(error);
        }
        routes->Route[CONFIGURED_ROUTE] = route;
        routes->Result[CONFIGURED_ROUTE] = result;
        if (report) {
            if (route == WK_WDF_MICROSOFT || route == HC_KMDF_BUILT_IN ||
                (machine->NineX && route == WK_WDF_OFF))
                HcField(report, "KMDF", "Route", kmdfRouteToken(route));
            else HcStatus(report, "KMDF", result);
        }
        return;
    }
    routes->Boot = bootResult = readyKey(machine, root, "Boot", &boot);
    for (i = CONFIGURED_ROUTE; i <= BOOT_ROUTE; ++i) {
        int route = 0;
        HKEY source = i == BOOT_ROUTE && bootResult == HC_OK ? boot : root;
        result = i != BOOT_ROUTE || bootResult == HC_OK ?
                 stringValue(source, values[i], value, sizeof(value), 0) : bootResult;
        if (result == HC_OK) {
            route = WkWdfRouteParse(value, (unsigned)strlen(value) + 1, 1, i != PENDING_ROUTE);
            if (!route) result = HC_INVALID;
        }
        if (machine->NineX && i != PENDING_ROUTE && route && route != WK_WDF_OWN)
            route = WK_WDF_OFF;
        if (i == CONFIGURED_ROUTE && result == HC_MISSING && machine->NineX) {
            route = WK_WDF_OFF;
            result = HC_OK;
        } else if (i == CONFIGURED_ROUTE && result == HC_MISSING) {
            int legacy = 0;
            LONG error = kmdfMicrosoftLegacy(machine->View, 0, &legacy);
            if (error != ERROR_SUCCESS) result = errorReason(error);
            else if (legacy == WK_WDF_MICROSOFT) route = legacy;
        }
        routes->Route[i] = route;
        routes->Result[i] = result;
        if (report)
            HcField(report, "KMDF", labels[i], route ? kmdfRouteToken(route) : HcOmission(result));
        if (report && route == WK_WDF_OWN && i != PENDING_ROUTE)
            ownKmdfImages(report, machine, root, source,
                          i == CONFIGURED_ROUTE ? "KMDF.Configured" : "KMDF.Boot");
    }
    if (bootResult == HC_OK) {
        HKEY decision;
        HC_RESULT decisionResult = readyKey(machine, boot, "Decision", &decision);
        result = decisionResult;
        if (result == HC_OK) {
            result = stringValue(decision, "Pair", value, sizeof(value), 0);
            RegCloseKey(decision);
        }
        if (result == HC_OK) {
            routes->Route[BOOT_PAIR] = WkWdfRouteParse(value, (unsigned)strlen(value) + 1, 1, 1);
            if (!routes->Route[BOOT_PAIR]) result = HC_INVALID;
            else if (machine->NineX && routes->Route[BOOT_PAIR] != WK_WDF_OWN)
                routes->Route[BOOT_PAIR] = WK_WDF_OFF;
        }
        routes->Result[BOOT_PAIR] = decisionResult == HC_OK && result == HC_MISSING ?
                                    HC_INVALID : result;
        if (report)
            HcField(report, "KMDF", "Boot.Decision", result == HC_OK ?
                    kmdfRouteToken(routes->Route[BOOT_PAIR]) : HcOmission(result));
    } else if (report) HcField(report, "KMDF", "Boot.Decision", HcOmission(bootResult));
    if (machine->Nt5) {
        unsigned selected = bootResult == HC_OK ? BOOT_ROUTE : CONFIGURED_ROUTE;
        if (routes->Route[selected] == WK_WDF_OWN &&
            stringValue(selected == BOOT_ROUTE ? boot : root, "ActiveBuild",
                        routes->Build, sizeof(routes->Build), 0) != HC_OK)
            routes->Build[0] = 0;
    }
    if (bootResult == HC_OK) RegCloseKey(boot);
    RegCloseKey(root);
}

static const char *adoptionFramework(const HC_MACHINE *machine, const HC_KMDF_ROUTES *before)
{
    HC_KMDF_ROUTES after;
    unsigned i;
    int selected;

    if (!machine->Nt5) return HcOmission(HC_MISSING);
    kmdf(NULL, machine, &after);
    for (i = 0; i < ROUTE_COUNT; ++i)
        if (before->Route[i] != after.Route[i] || before->Result[i] != after.Result[i])
            return HcOmission(HC_CHANGED);
    if (before->Boot != after.Boot || strcmp(before->Build, after.Build))
        return HcOmission(HC_CHANGED);
    if (after.Boot == HC_NOT_OBSERVED) return HcOmission(HC_CHANGED);
    selected = after.Boot == HC_MISSING ? after.Route[CONFIGURED_ROUTE] : after.Route[BOOT_ROUTE];
    if (after.Boot == HC_OK && selected == WK_WDF_OWN) {
        /* Only an own boot route can elect a fallback pair. */
        if (after.Result[BOOT_PAIR] == HC_NOT_OBSERVED) return HcOmission(HC_CHANGED);
        if (after.Result[BOOT_PAIR] != HC_MISSING) selected = after.Route[BOOT_PAIR];
    }
    if (selected != WK_WDF_OWN && selected != WK_WDF_MICROSOFT) return HcOmission(HC_MISSING);
    if (after.Route[PENDING_ROUTE] && after.Route[PENDING_ROUTE] != selected)
        return HcOmission(HC_NOT_OBSERVED);
    return kmdfRouteToken(selected);
}

static int imageRead(void *context, ULONG at, void *out, unsigned bytes)
{
    HANDLE file = (HANDLE)context;
    DWORD got;
    return seekFile(file, at) == HC_OK && ReadFile(file, out, bytes, &got, NULL) && got == bytes;
}

typedef struct {
    HANDLE File;
    int Failed;
} HC_IMPORT_SOURCE;

static int imageImportRead(void *context, unsigned long at, void *out, unsigned bytes)
{
    HC_IMPORT_SOURCE *source = context;
    if (imageRead(source->File, at, out, bytes)) return 1;
    source->Failed = 1;
    return 0;
}

static int imageFile(HC_REPORT *report, const HC_MACHINE *machine, const char *source,
                     const char *scope, const char *dir, const char *leaf, int native, int *kmdfImport)
{
    char path[MAX_PATH], digestText[65], versionText[32];
    HANDLE file;
    BY_HANDLE_FILE_INFORMATION before, after;
    HC_RESULT result = HC_READ_FAILED;
    WK_SHA256 hash;
    unsigned char digest[32];
    HC_IMPORT_SOURCE imports;
    DWORD left, got;
    unsigned version[4];
    int hasVersion = 0;

    imports.Failed = 0;

    if (!joinPath(path, dir, leaf)) {
        HcStatus(report, source, *dir ? HC_INVALID : HC_MISSING);
        return 0;
    }
    file = openRegular(machine, path, native);
    if (file == INVALID_HANDLE_VALUE) {
        HcStatus(report, source, errorReason(GetLastError()));
        return 0;
    }
    if (!regularInfo(machine, file, &before)) goto done;
    if (before.nFileSizeHigh || before.nFileSizeLow > 64UL * 1024 * 1024) {
        result = HC_LIMIT;
        goto done;
    }
    WkSha256Start(&hash);
    for (left = before.nFileSizeLow; left; left -= got) {
        DWORD count = left < sizeof(readBuffer) ? left : sizeof(readBuffer);
        if (!ReadFile(file, readBuffer, count, &got, NULL)) goto done;
        if (got != count) { result = HC_CHANGED; goto done; }
        WkSha256Add(&hash, readBuffer, got);
    }
    WkSha256End(&hash, digest);
    hasVersion = HcImageVersion(imageRead, file, before.nFileSizeLow, version);
    if (kmdfImport && machine->ImageMachine) {
        imports.File = file;
        *kmdfImport = HcReadDriverImports(imageImportRead, &imports, before.nFileSizeLow,
                                          "WDFLDR.SYS", machine->ImageMachine) == 1;
    }
    if (regularInfo(machine, file, &after)) result = sameFile(&before, &after) ? HC_OK : HC_CHANGED;
done:
    if (!CloseHandle(file) && result == HC_OK) result = HC_READ_FAILED;
    if (result != HC_OK) {
        HcStatus(report, source, result);
        return 0;
    }
    HcDigestHex(digest, sizeof(digest), digestText);
    if (hasVersion) sprintf(versionText, "%u.%u.%u.%u", version[0], version[1], version[2], version[3]);
    if (!HcField(report, source, "Scope", scope) || !HcField(report, source, "File", leaf) ||
        !HcField(report, source, "Sha256", digestText) ||
        !HcField(report, source, "Version", hasVersion ? versionText : HcOmission(HC_NOT_OBSERVED)) ||
        (imports.Failed && !HcField(report, source, "Kmdf", HcOmission(HC_READ_FAILED)))) {
        HcStatus(report, source, HC_LIMIT);
        return 0;
    }
    return 1;
}

static const char *driverBinding(const HC_MACHINE *machine, const char *path)
{
    static const char *const prefixes[] = {
        "\\SystemRoot\\System32\\Drivers\\", "%SystemRoot%\\System32\\Drivers\\",
        "System32\\Drivers\\"
    };
    unsigned i;
    if (!strncmp(path, "\\??\\", 4)) path += 4;
    for (i = 0; i < sizeof(prefixes) / sizeof(*prefixes); ++i) {
        size_t n = strlen(prefixes[i]);
        if (!strnicmp(path, prefixes[i], n) && driverLeaf(path + n)) return path + n;
    }
    if (machine->Drivers[0]) {
        size_t n = strlen(machine->Drivers);
        if (!strnicmp(path, machine->Drivers, n) && path[n] == '\\' && driverLeaf(path + n + 1))
            return path + n + 1;
    }
    return driverLeaf(path) ? path : NULL;
}

static int kitStub(const char *leaf)
{
    static const char *const names[] = {
        "WKW120L.SYS", "WKW120U.SYS", "WKW120A.SYS", "WKS600L.SYS", "WKS600U.SYS"
    };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(*names); ++i)
        if (!stricmp(names[i], leaf)) return 1;
    return 0;
}

static int copyStub(const char *stub)
{
    unsigned i;
    if (strlen(stub) != 12 || strnicmp(stub, "WK", 2) || stricmp(stub + 8, ".SYS")) return 0;
    if (!strchr("LUA", ((unsigned char)stub[2]) & ~32)) return 0;
    for (i = 3; i < 8; ++i) {
        unsigned ch = (unsigned char)stub[i] | 32;
        if ((stub[i] < '0' || stub[i] > '9') && (ch < 'a' || ch > 'f')) return 0;
    }
    return 1;
}

static void currentAdoption(HC_REPORT *report, const HC_MACHINE *machine, char *label,
                            const char *image, const char *stub,
                            const HC_KMDF_ROUTES *routes)
{
    const char *dir = machine->NineX ? machine->System : machine->Drivers;
    int native = !machine->NineX, kmdfImport = 0;

    HcField(report, label, "Binding", "current");
    if (imageFile(report, machine, label, "adopted", dir, image, native,
                  routes ? &kmdfImport : NULL) && kmdfImport) {
        HcNumber(report, label, "Kmdf", 1);
        HcField(report, label, "Framework", adoptionFramework(machine, routes));
    }
    strcat(label, ".Stub");
    imageFile(report, machine, label, "kit", dir, stub, native, NULL);
}

static void readNtAdoption(HC_REPORT *report, const HC_MACHINE *machine, HKEY service,
                           HKEY params, ULONG *ordinal,
                           const HC_KMDF_ROUTES *routes)
{
    char image[MAX_PATH], path[MAX_PATH], original[MAX_PATH], label[64];
    const char *stub, *saved;
    HC_RESULT result = stringValue(params, "WkW120Image", image, sizeof(image), 0);

    if (result == HC_MISSING) return;
    sprintf(label, "WDM.Adoption.%lu", (unsigned long)(*ordinal)++);
    if (result != HC_OK || !driverLeaf(image)) {
        HcStatus(report, label, result == HC_OK ? HC_INVALID : result);
        return;
    }
    result = stringValue(service, "ImagePath", path, sizeof(path), 1);
    stub = result == HC_OK ? driverBinding(machine, path) : NULL;
    if (result != HC_OK && result != HC_MISSING) {
        HcStatus(report, label, result);
        return;
    }
    if (!stub) {
        HcField(report, label, "Binding", "stale or pending");
        HcField(report, label, "File", image);
        return;
    }
    if (!kitStub(stub)) {
        char copy[MAX_PATH];
        result = copyStub(stub) ?
                 stringValue(params, "WkW120StubCopy", copy, sizeof(copy), 0) : HC_MISSING;
        if (result != HC_OK && result != HC_MISSING) {
            HcStatus(report, label, result);
            return;
        }
        if (result == HC_MISSING || stricmp(copy, stub)) {
            HcField(report, label, "Binding", "stale or pending");
            HcField(report, label, "File", image);
            return;
        }
    }
    result = stringValue(params, "WkW120OriginalImagePath", original, sizeof(original), 1);
    if (result != HC_OK && result != HC_MISSING) {
        HcStatus(report, label, result);
        return;
    }
    saved = result == HC_OK ? driverBinding(machine, original) : NULL;
    if ((result != HC_MISSING && (!saved || stricmp(saved, image))) ||
        !stricmp(image, stub) || kitStub(image)) {
        HcField(report, label, "Binding", "stale or pending");
        HcField(report, label, "File", image);
        return;
    }
    currentAdoption(report, machine, label, image, stub, routes);
}

static void bindings(HC_REPORT *report, const HC_MACHINE *machine, int hosted,
                     const HC_KMDF_ROUTES *routes)
{
    static const HC_SETTING hostSettings[] = {
        {"Start", 4}, {"WdmLevel", 0x600}, {"PortQuirks", 7}, {NULL, 0}
    };
    const char *source = hosted ? "WDMHOST.Drivers" : "NTServices";
    const char *path = hosted ? HC_HOST_DRIVERS : HC_SERVICES;
    HKEY root;
    ULONG ordinal = 0;
    unsigned i;
    HC_RESULT result = keyOpen(machine, HKEY_LOCAL_MACHINE, path, &root);
    if (result != HC_OK) {
        HcStatus(report, source, result);
        return;
    }
    for (i = 0; i < 4096 && HcRemaining(report) > 4096; ++i) {
        char name[256], label[48];
        HKEY key, params;
        LONG err = RegEnumKeyA(root, i, name, sizeof(name));
        if (err == ERROR_NO_MORE_ITEMS) break;
        if (err != ERROR_SUCCESS) {
            HcStatus(report, source, errorReason((DWORD)err));
            if (err == ERROR_MORE_DATA) continue;
            break;
        }
        if (strchr(name, '\\')) continue;
        result = keyOpen(machine, root, name, &key);
        if (result != HC_OK) {
            HcStatus(report, source, result);
            continue;
        }
        if (hosted) {
            sprintf(label, "WDMHOST.Binding.%lu", (unsigned long)ordinal++);
            settings(report, label, key, hostSettings);
        } else {
            result = keyOpen(machine, key, "Parameters", &params);
            if (result == HC_OK) {
                readNtAdoption(report, machine, key, params, &ordinal, routes);
                RegCloseKey(params);
            } else if (result != HC_MISSING) HcStatus(report, source, result);
        }
        RegCloseKey(key);
    }
    RegCloseKey(root);
    HcNumber(report, source, "Count", ordinal);
    if (i == 4096 || HcRemaining(report) <= 4096) HcStatus(report, source, HC_LIMIT);
}

static int iniLevel(const char *value, ULONG *number)
{
    static const struct { const char *Text; ULONG Value; } levels[] = {
        {"1.0", 0x100}, {"1.00", 0x100}, {"1.05", 0x105}, {"1.10", 0x110},
        {"1.20", 0x120}, {"5.0", 0x500}, {"5.00", 0x500}, {"5.1", 0x501},
        {"5.01", 0x501}, {"6.00", 0x600}, {"6.01", 0x601}, {"6.20", 0x614}
    };
    unsigned i;
    if (HcDecimal(value, number)) return 1;
    for (i = 0; i < sizeof(levels) / sizeof(*levels); ++i) {
        if (!strcmp(value, levels[i].Text)) {
            *number = levels[i].Value;
            return 1;
        }
    }
    return 0;
}

static void iniSettings(HC_REPORT *report, const HC_MACHINE *machine)
{
    static const char *const names[] = {"WdmApproximate", "WdmMaxLevel"};
    char path[MAX_PATH], value[HC_INPUT_LINE + 2];
    unsigned i;
    if (!machine->NineX) {
        HcStatus(report, "SYSTEM.INI", HC_NOT_APPLICABLE);
        return;
    }
    if (!joinPath(path, machine->Windows, "SYSTEM.INI")) {
        HcStatus(report, "SYSTEM.INI", machine->Windows[0] ? HC_INVALID : HC_MISSING);
        return;
    }
    if (GetFileAttributesA(path) == 0xffffffffUL) {
        HcStatus(report, "SYSTEM.INI", errorReason(GetLastError()));
        return;
    }
    for (i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        DWORD length = GetPrivateProfileStringA("WINWDM", names[i], "", value, sizeof(value), path);
        ULONG number;
        if (length > HC_INPUT_LINE) HcField(report, "SYSTEM.INI", names[i], HcOmission(HC_LIMIT));
        else if (!length) HcField(report, "SYSTEM.INI", names[i], HcOmission(HC_MISSING));
        else if ((i == 0 ? HcDecimal(value, &number) : iniLevel(value, &number)) &&
                 number <= (i ? 0x614UL : 2UL)) HcNumber(report, "SYSTEM.INI", names[i], number);
        else HcField(report, "SYSTEM.INI", names[i], HcOmission(HC_INVALID));
    }
}

static void installedImages(HC_REPORT *report, const HC_MACHINE *machine, const char *root)
{
    static const char *const nativeFiles[] = {
        "WINWDM.SYS", "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS", "W130.SYS",
        "WDMHOST.SYS",
        "WKW120.SYS", "WKW120A.SYS", "WKW120L.SYS", "WKW120U.SYS", "WKKE2.SYS",
        "WKS600L.SYS", "WKS600U.SYS", "RDCCNG.SYS", "STREAM.SYS"
    };
    static const char *const vxdFiles[] = {
        "WINWDM.386", "W100.386", "W105.386", "W110.386", "W120.386", "W130.386",
        "WKW120.VXD", "RDCCNG.SYS",
        "RDCPCLS.SYS", "RDCKS.SYS"
    };
    static const struct { const char *Folder, *Leaf; } kitFiles[] = {
        {"", "WINWDM.SYS"}, {"", "WINWDM.386"},
        {"HOST", "WDMHOST.SYS"}, {"HOST", "STREAM.SYS"},
        {"", "RDCCNG.SYS"}, {"AUDIO", "PORTCLS.SYS"},
        {"AUDIO", "KS.SYS"}, {"USB", "USBD.SYS"},
        {"", "PORTCLS.SYS"}, {"", "KS.SYS"}, {"", "STREAM.SYS"},
        {"", "WINWDMB.386"}
    };
    const char *const *files = machine->NineX ? vxdFiles : nativeFiles;
    const char *dir = machine->NineX ? machine->System : machine->Drivers;
    unsigned i, count = machine->NineX ? sizeof(vxdFiles) / sizeof(*vxdFiles) :
                                       sizeof(nativeFiles) / sizeof(*nativeFiles);
    char source[32], folder[MAX_PATH];
    for (i = 0; i < count; ++i) {
        sprintf(source, "SystemImage.%u", i);
        HcField(report, source, "ExpectedFile", files[i]);
        imageFile(report, machine, source, "system", dir, files[i], !machine->NineX, NULL);
    }
    if (!*root) {
        HcStatus(report, "KitImage", HC_NOT_INSTALLED);
        return;
    }
    for (i = 0; i < sizeof(kitFiles) / sizeof(*kitFiles); ++i) {
        sprintf(source, "KitImage.%u", i);
        HcField(report, source, "ExpectedFile", kitFiles[i].Leaf);
        if (*kitFiles[i].Folder) {
            if (!joinPath(folder, root, kitFiles[i].Folder)) {
                HcStatus(report, source, HC_INVALID);
                continue;
            }
            dir = folder;
        } else dir = root;
        imageFile(report, machine, source, "kit", dir, kitFiles[i].Leaf, 0, NULL);
    }
}

/* Record 0180, section 3.5: Microsoft's pair on Windows 95, 98 and Me, by
 * what WKWDFX retire9x does with it: the live ledger and a pending journal
 * judged together for the empty owner and <kit>\WKWDF. key is NULL with no
 * kit installed: a Wdf01000 registration can outlive the kit. */
static void legacyKmdf(HC_REPORT *report, const HC_MACHINE *machine, HKEY key, const char *install)
{
    static const char *const files[] = {
        "wdfldr.sys", "wdf01000.sys", "Windows6.1-KB2685811-x86.cab", "Windows6.0-KB2685811-x86.cab"
    };
    static BYTE journal[sizeof(WkwdfxPending)];
    static WkwdfxPending pending;
    WkwdfxRegValue ledger;
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD type, bytes;
    LONG err;
    HKEY probe;
    int legacy = WKWDFX_LEGACY_NONE, journaled = 0, folder = install && *install &&
                 joinPath(dir, install, "WKWDF");
    unsigned i;

    memset(&ledger, 0, sizeof(ledger));
    bytes = sizeof(ledger.data);
    err = !key ? ERROR_FILE_NOT_FOUND : RegQueryValueExA(key, WKWDFX_FILES_NAME, NULL, &type, ledger.data, &bytes);
    if (err == ERROR_SUCCESS) {
        ledger.present = 1;
        ledger.type = type;
        ledger.size = bytes;
    } else if (err == ERROR_MORE_DATA) {
        legacy = WKWDFX_LEGACY_KEPT;
    } else if (!absent((DWORD)err)) {
        HcField(report, "KMDF", "Legacy", HcOmission(errorReason((DWORD)err)));
        return;
    }
    bytes = sizeof(journal);
    err = !key ? ERROR_FILE_NOT_FOUND :
        RegQueryValueExA(key, WKWDFX_PENDING_NAME, NULL, &type, journal, &bytes);
    if (err == ERROR_SUCCESS) {
        journaled = type == REG_BINARY && WkwdfxPendingDecode(&pending, journal, bytes) &&
                    pending.version == WKWDFX_PENDING_VERSION;
        if (!journaled) legacy = WKWDFX_LEGACY_KEPT;
    } else if (err == ERROR_MORE_DATA) {
        legacy = WKWDFX_LEGACY_KEPT;
    } else if (!absent((DWORD)err)) {
        HcField(report, "KMDF", "Legacy", HcOmission(errorReason((DWORD)err)));
        return;
    }
    if (legacy == WKWDFX_LEGACY_NONE) {
        if (folder) legacy = WkwdfxRetireLegacy(&ledger, journaled ? &pending : NULL, dir);
        else if (ledger.present || journaled) legacy = WKWDFX_LEGACY_KEPT;
    }
    /* A Wdf01000 registration or files with no ledger: not Setup's to remove. */
    if (legacy == WKWDFX_LEGACY_NONE) {
        if (kmdfMicrosoftRegistration(machine->View) == ERROR_SUCCESS) {
            legacy = WKWDFX_LEGACY_KEPT;
        } else if (keyOpen(machine, HKEY_LOCAL_MACHINE, HC_KMDF_SERVICES "Wdf01000", &probe) == HC_OK) {
            RegCloseKey(probe);
            legacy = WKWDFX_LEGACY_KEPT;
        }
    }
    for (i = 0; folder && legacy == WKWDFX_LEGACY_NONE && i < sizeof(files) / sizeof(*files); ++i)
        if (joinPath(path, dir, files[i]) && GetFileAttributesA(path) != 0xffffffffUL)
            legacy = WKWDFX_LEGACY_KEPT;
    if (legacy != WKWDFX_LEGACY_NONE)
        HcField(report, "KMDF", "Legacy", legacy == WKWDFX_LEGACY_REMOVABLE ? "removable" :
                legacy == WKWDFX_LEGACY_EXTRACTION ? "extraction" : "kept");
}

static void arp(HC_REPORT *report, const HC_MACHINE *machine, char *install)
{
    static const HC_SETTING components[] = {
        {"Wdm600Files", 1}, {"WdmApproximate", 2}, {"Wdm120Supplement", 3},
        {"Wdm120Moved", 4}, {NULL, 0}
    };
    static const HC_SETTING diagnostics[] = {
        {"LogLevel", 4}, {"LogMirror", 1}, {"Trace", 7}, {"AutoSave", 1}, {NULL, 0}
    };
    HKEY key, diagnostic, ledgerKey;
    HC_MACHINE arpView = *machine;
    char folder[MAX_PATH], value[HC_INPUT_LINE + 1];
    HC_RESULT result;
    WkwdfxLedger ledger;
    BYTE data[sizeof(ledger) + 28];
    DWORD type, bytes = sizeof(data);
    LONG err;

    arpView.View = 0;
    result = keyOpen(&arpView, HKEY_LOCAL_MACHINE, HC_DESKTOP_ARP, &key);
    if (result == HC_MISSING && arpView.View != machine->View) {
        arpView.View = machine->View;
        result = keyOpen(&arpView, HKEY_LOCAL_MACHINE, HC_DESKTOP_ARP, &key);
    }
    if (result != HC_OK) {
        HcStatus(report, HC_DESKTOP_PRODUCT, result == HC_MISSING ? HC_NOT_INSTALLED : result);
        if (machine->NineX && result == HC_MISSING) legacyKmdf(report, machine, NULL, NULL);
        return;
    }
    HcField(report, HC_DESKTOP_PRODUCT, "Registered", "1");
    result = stringValue(key, "InstallLocation", folder, sizeof(folder), 0);
    if (result == HC_OK && (!localPath(folder) || strlen(folder) <= 3)) result = HC_INVALID;
    HcField(report, HC_DESKTOP_PRODUCT, "InstallLocation", result == HC_OK ? "configured" : HcOmission(result));
    if (result == HC_OK) strcpy(install, folder);
    settings(report, HC_DESKTOP_PRODUCT, key, components);
    result = stringValue(key, "HostService", value, sizeof(value), 0);
    HcField(report, HC_DESKTOP_PRODUCT, "HostService", result == HC_OK && !strcmp(value, "1") ?
            "1" : HcOmission(result == HC_OK ? HC_INVALID : result));
    result = stringValue(key, "KmdfVersion", value, sizeof(value), 0);
    if (result == HC_OK && strcmp(value, "1.9") && strcmp(value, "1.11") && strcmp(value, "cleanup"))
        result = HC_INVALID;
    HcField(report, "KMDF", "KitVersion", result == HC_OK ? value : HcOmission(result));
    /* On NT the ledger lives under the protected WkWdf key (record 0101).
     * On 9x the uninstall key's ledger is Microsoft's pair laid by hand,
     * never Setup's (record 0180, section 3.5). */
    ledgerKey = key;
    result = machine->NineX ? HC_MISSING :
        keyOpen(machine, HKEY_LOCAL_MACHINE, WKWDFX_NT_KEY, &ledgerKey);
    if (machine->NineX) legacyKmdf(report, machine, key, install);
    else if (result == HC_OK) {
        err = RegQueryValueExA(ledgerKey, WKWDFX_FILES_NAME, NULL, &type, data, &bytes);
        if (ledgerKey != key) RegCloseKey(ledgerKey);
        if (err == ERROR_SUCCESS) {
            result = HC_INVALID;
            if (type == REG_BINARY && bytes >= sizeof(ledger) && bytes <= sizeof(data)) {
                memcpy(&ledger, data, sizeof(ledger));
                if (ledger.version == WKWDFX_LEDGER_VERSION && ledger.made_dir <= 1 &&
                    ledger.owner[0] <= 2 && ledger.owner[1] <= 2) result = HC_OK;
            }
        } else result = errorReason(err);
    }
    HcField(report, "KMDF", "Ownership", result == HC_OK ? "recorded" : HcOmission(result));
    HcField(report, "KMDF", "SourceKind", HcOmission(HC_NOT_OBSERVED));
    result = keyOpen(&arpView, key, "Diagnostics", &diagnostic);
    if (result != HC_OK) HcStatus(report, HC_DESKTOP_PRODUCT ".Diagnostics", result);
    else {
        settings(report, HC_DESKTOP_PRODUCT ".Diagnostics", diagnostic, diagnostics);
        RegCloseKey(diagnostic);
    }
    RegCloseKey(key);
}

static void snapshot(HC_REPORT *report, const HC_MACHINE *machine)
{
    static const HC_SETTING host[] = {
        {"Start", 4}, {"Type", 1}, {"ErrorControl", 3}, {"WdmApproximate", 2},
        {"WdmMaxLevel", 0x600}, {"WdmLevel", 0x600},
        {"IgnoreLevels", 1}, {"LevelsPending", 1}, {"BootQuietMs", 0xffffffffUL},
        {"BootWaitMs", 0xffffffffUL}, {"BootDiskWaitMs", 25000},
        {"LogLevel", 4}, {"LogMirror", 1}, {NULL, 0}
    };
    static const HC_SETTING control[] = {
        {"WdmApproximate", 2}, {"WdmMaxLevel", 0x600},
        {"LogLevel", 4}, {"LogMirror", 1}, {NULL, 0}
    };
    char install[MAX_PATH] = "";
    HC_KMDF_ROUTES routes;
    size_t end = report->Limit;
    report->Limit = reserveBudget(report, 128 * 1024);
    arp(report, machine, install);
    settingsKey(report, machine, "WdmKit.Control", HC_CONTROL, control);
    settingsKey(report, machine, "WDMHOST.Config", HC_SERVICES "\\WDMHOST", host);
    settingsKey(report, machine, "WDMHOST.Parameters", HC_SERVICES "\\WDMHOST\\Parameters", control);
    kmdf(report, machine, &routes);
    iniSettings(report, machine);
    installedImages(report, machine, install);
    if (!machine->NineX) {
        size_t max = report->Limit;
        report->Limit = budgetEnd(report->Used, max, 64 * 1024);
        bindings(report, machine, 1, &routes);
        report->Limit = max;
    }
    if (!machine->NineX) bindings(report, machine, 0, &routes);
    report->Limit = end;
    report->Limit = reserveBudget(report, 64 * 1024);
    fileLog(report, machine, machine->Temp, setupLog(machine), 1);
    report->Limit = end;
}

static int inputDestination(const HC_MACHINE *machine, const char *destination)
{
    static const char *const leaves[] = {
        "WINWDM-SETUP.LOG", "WINWDM.LOG", "WINWDM.OLD", "SYSTEM.INI", "WWSETUP.LOG"
    };
    char path[MAX_PATH];
    unsigned i;
    for (i = 0; i < sizeof(leaves) / sizeof(*leaves); ++i)
        if (joinPath(path, i == 0 || i == 4 ? machine->Temp : machine->Windows, leaves[i]) &&
            !stricmp(path, destination)) return 1;
    return 0;
}

static int collectReport(HC_REPORT *report, const char *destination)
{
    HC_MACHINE machine;
    size_t headerBytes;
    report->Limit = HC_SNAPSHOT_BYTES;
    HcRaw(report, "RDC WinWDM diagnostic report\r\nFormat=1\r\nCollectorVersion="
          HC_STRINGIFY(WK_KIT_VERSION) "\r\n");
    machineInfo(&machine, report);
    if (inputDestination(&machine, destination)) return 0;
    headerBytes = report->Used;
    report->Limit = headerBytes + HC_EVENT_BYTES;
    HcRaw(report, "[Event log rings]\r\n");
    if (machine.NineX) {
        size_t end = report->Limit;
        commonEvents(report, 1);
        report->Limit = headerBytes + 112 * 1024;
        liveLog(report);
        report->Limit = headerBytes + 184 * 1024;
        fileLog(report, &machine, machine.Windows, "WINWDM.LOG", 0);
        report->Limit = end - 2;
        fileLog(report, &machine, machine.Windows, "WINWDM.OLD", 0);
    } else {
        commonEvents(report, 0);
        HcStatus(report, "WKW120", HC_NOT_APPLICABLE);
        HcStatus(report, "WINWDM.LOG", HC_NOT_APPLICABLE);
        HcStatus(report, "WINWDM.OLD", HC_NOT_APPLICABLE);
    }
    report->Limit = headerBytes + HC_EVENT_BYTES;
    HcRaw(report, "\r\n");
    report->Limit = report->Used - headerBytes + HC_SNAPSHOT_BYTES;
    HcRaw(report, "[Install/config snapshot]\r\n");
    snapshot(report, &machine);
    return 1;
}

static int writeReport(void *context, const char *text, unsigned bytes)
{
    HC_SAVE *save = context;
    DWORD written;
    return WriteFile(save->File, text, bytes, &written, NULL) && written == bytes;
}

static int closeReport(void *context)
{
    return CloseHandle(((HC_SAVE *)context)->File) != 0;
}

static int publishReport(void *context)
{
    HC_SAVE *save = context;
    if (MoveFileA(save->Temp, save->Destination)) return 1;
    save->Error = GetLastError();
    if (GetFileAttributesA(save->Destination) != 0xffffffffUL) save->Error = ERROR_ALREADY_EXISTS;
    return 0;
}

static void discardReport(void *context)
{
    DeleteFileA(((HC_SAVE *)context)->Temp);
}

static int saveReport(const char *path)
{
    static const HC_REPORT_SAVE ops = {writeReport, closeReport, publishReport, discardReport};
    HC_REPORT report = {reportData, 0, sizeof(reportData)};
    HC_SAVE save;
    char *leaf = NULL;
    unsigned prefix, attempt;
    DWORD stamp = GetTickCount();

    if (!safeDestination(path, &save, &leaf)) return 1;
    if (GetFileAttributesA(save.Destination) != 0xffffffffUL) return 2;
    if (!absent(GetLastError())) return 1;
    prefix = (unsigned)(leaf - save.Destination);
    if (prefix + sizeof("W0000000.TMP") > sizeof(save.Temp)) return 1;
    if (!collectReport(&report, save.Destination)) return 1;
    memcpy(save.Temp, save.Destination, prefix);
    save.Error = NO_ERROR;
    for (attempt = 0; attempt < 256; ++attempt) {
        DWORD error;
        /* An 8.3 name: NT 3.1 on FAT takes no longer one. */
        sprintf(save.Temp + prefix, "W%07lX.TMP",
            (unsigned long)(((stamp << 8) + attempt) & 0x0fffffffUL));
        if (!stricmp(save.Temp, save.Destination)) continue;
        save.File = CreateFileA(save.Temp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (save.File != INVALID_HANDLE_VALUE) {
            if (HcPublishReport(&ops, &save, &report)) return 0;
            return save.Error == ERROR_ALREADY_EXISTS || save.Error == ERROR_FILE_EXISTS ? 2 : 1;
        }
        error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) break;
    }
    return 1;
}

int HcCollectCommand(int argc, char **argv)
{
    int result;
    if (argc != 4 || !argv[3][0]) {
        fprintf(stderr, "Usage: HOSTCTL log collect FILE\n");
        return 2;
    }
    result = saveReport(argv[3]);
    if (!result) printf("Diagnostic report saved.\n");
    else if (result == 2) fprintf(stderr, "Diagnostic report already exists.\n");
    else fprintf(stderr, "Diagnostic report could not be saved.\n");
    return result ? 1 : 0;
}
