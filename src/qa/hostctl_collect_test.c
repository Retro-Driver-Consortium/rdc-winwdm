/* Run the Win32 collector over read-only sources and a separate fake sink.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define HOSTCTL_COLLECT_FAKE
#include "hostctl_collect_win.c"

/* The production bridge calls this same bounded scanner in hostctl.c. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "hostctl_lib.h"
#pragma GCC diagnostic pop

enum { KERNEL = 1, HOST, VXD, LOG, OLD, SETUP, DRIVER, TEMP_OUT,
       ARP, CONTROL, SERVICES, SVC, PARAMETERS, STALE, STALE_PARAMETERS, W120,
       WDF_MAPPING, WDF_SERVICE, WDF_ROOT, WDF_SETUP, WDF_LEDGER, NT_LEDGER,
       WDF_BOOT, WDF_DECISION, WDF_READY };
#define ID(n) ((void *)(intptr_t)(n))

static DWORD lastError, position, outputBytes;
static int nineX, extended, native, redirected, currentFile, sourceMode, failure;
static int exists, closed, published, discarded, writes, ringReads, restored;
static int sourceFailure, largeFile;
static int osMajor, kmdfRegistration, kmdfOwn, kmdfSetupDenied;
static DWORD kmdfSetupType, kmdfLedgerView;
static const char *kmdfSetup, *kmdfLedgerRecord;
static unsigned kmdfLedgerQueries;
static int ntLedger;
static const char *wdmPath, *wdmCopyName, *adoptedLeaf;
static const char *configuredRoute, *bootRoute, *pendingRoute, *bootPair, *activeBuild;
static unsigned vendorOpens, staleOpens, scans;
static int routeChanges, bootUnready, decisionUnready, imageChanges, vendorOpen;
static int osMinor, osBuild, markerError, importReadFails;
static DWORD markerType;
/* Record 0180, section 3.5: Microsoft's pair on 9x. */
static const WkwdfxRegValue *legacyLedger;
static const unsigned char *legacyJournal;
static size_t legacyJournalBytes;
static const char *legacyFile;
static int kitGone; /* no uninstall key */
enum { FAIL_READ = 1, FAIL_CONTROL, FAIL_INFO, FAIL_VALUE, FAIL_PARAMS, FAIL_ENUM, FAIL_MARKER };
static char output[HC_REPORT_BYTES + 1], fixture[HC_TAIL_BYTES + 2048];
static unsigned char driver[512];
static const char destination[] = "C:\\OUT\\REPORT.TXT";
static const char prefix[] = "C:\\OUT\\W";
/* The temporary file is 8.3 (NT 3.1 on FAT): W, seven hex digits, .TMP. */
static int tempName(const char *path)
{
    size_t i, n = strlen(prefix);
    if (strncmp(path, prefix, n) || strlen(path) != n + 11 || strcmp(path + n + 7, ".TMP")) return 0;
    for (i = n; i < n + 7; ++i)
        if (!strchr("0123456789ABCDEF", path[i])) return 0;
    return 1;
}

static DWORD GetLastError(void) { return lastError; }
static void SetLastError(DWORD error) { lastError = error; }
static DWORD GetTickCount(void) { return 12; }
static DWORD GetVersion(void) { return nineX ? 0x80000004UL : (528UL << 16) | (10UL << 8) | 3; }

static HMODULE GetModuleHandleA(LPCSTR name)
{
    if (!strcmp(name, "KERNEL32.DLL")) return ID(KERNEL);
    assert(0);
    return NULL;
}

static UINT copyString(LPSTR out, UINT capacity, LPCSTR in)
{
    assert(strlen(in) < capacity);
    strcpy(out, in);
    return (UINT)strlen(in);
}

static UINT GetWindowsDirectoryA(LPSTR out, UINT capacity) { return copyString(out, capacity, "C:\\WIN"); }
static UINT GetSystemDirectoryA(LPSTR out, UINT capacity)
{
    return copyString(out, capacity, nineX ? "C:\\WIN\\SYSTEM" : "C:\\WIN\\System32");
}

static DWORD tempPath(DWORD capacity, LPSTR out) { return copyString(out, capacity, "C:\\TEMP\\"); }

static BOOL versionEx(LPOSVERSIONINFOA version)
{
    assert(version->dwOSVersionInfoSize == sizeof(*version));
    version->dwPlatformId = nineX ? VER_PLATFORM_WIN32_WINDOWS : VER_PLATFORM_WIN32_NT;
    version->dwMajorVersion = osMajor ? osMajor : (nineX ? 4 : 5);
    version->dwMinorVersion = osMinor >= 0 ? (DWORD)osMinor : (nineX ? 10 : 2);
    version->dwBuildNumber = osBuild ? (DWORD)osBuild :
                             (nineX ? 0xff0008aeUL : 3790);
    strcpy(version->szCSDVersion, nineX ? "" : "Service Pack 2");
    return 1;
}

static void systemInfo(LPSYSTEM_INFO info) { info->wProcessorArchitecture = native ? 9 : 0; }
static BOOL disable(PVOID *state)
{
    assert(native && !redirected);
    redirected = 1;
    *state = ID(1);
    return 1;
}
static BOOL revert(PVOID state)
{
    assert(redirected && state == ID(1));
    redirected = 0;
    ++restored;
    return 1;
}
static DWORD fileType(HANDLE file) { return file ? FILE_TYPE_DISK : 0; }

static void *GetProcAddress(HMODULE module, LPCSTR name)
{
    if (module == ID(KERNEL)) {
        if (!strcmp(name, "GetVersionExA")) return extended ? (void *)versionEx : NULL;
        if (!strcmp(name, "GetNativeSystemInfo")) return native ? (void *)systemInfo : NULL;
        if (!strcmp(name, "GetSystemInfo")) return systemInfo;
        if (!strcmp(name, "GetSystemWindowsDirectoryA")) return NULL;
        if (!strcmp(name, "GetTempPathA")) return tempPath;
        if (!strcmp(name, "GetFileType")) return fileType;
        if (!strcmp(name, "Wow64DisableWow64FsRedirection")) return disable;
        if (!strcmp(name, "Wow64RevertWow64FsRedirection")) return revert;
    }
    assert(0);
    return NULL;
}

static DWORD GetFullPathNameA(LPCSTR path, DWORD capacity, LPSTR out, char **leaf)
{
    DWORD size = copyString(out, capacity, path);
    *leaf = strrchr(out, '\\');
    if (*leaf) ++*leaf;
    return size;
}

static int noShortLog;

static int fileId(LPCSTR path)
{
    if (noShortLog && !strcmp(path, "C:\\TEMP\\WWSETUP.LOG")) return 0;
    if (!strcmp(path, "C:\\WIN\\WINWDM.LOG")) return LOG;
    if (!strcmp(path, "C:\\WIN\\WINWDM.OLD")) return OLD;
    if (!strcmp(path, "C:\\TEMP\\WINWDM-SETUP.LOG") || !strcmp(path, "C:\\TEMP\\WWSETUP.LOG")) return SETUP;
    if (!strcasecmp(path, "C:\\WIN\\SYSTEM32\\Drivers\\WKW120L.SYS") ||
        !strcasecmp(path, "C:\\WIN\\SYSTEM32\\Drivers\\ADOPT.SYS") ||
        (nineX && !strcasecmp(path, "C:\\WIN\\WINWDM\\WINWDMB.386"))) return DRIVER;
    return 0;
}

static DWORD GetFileAttributesA(LPCSTR path)
{
    if (!strcmp(path, destination) && exists) return FILE_ATTRIBUTE_NORMAL;
    if (!strcasecmp(path, "C:\\WIN") || !strcasecmp(path, "C:\\WIN\\SYSTEM") ||
        !strcasecmp(path, "C:\\WIN\\SYSTEM32") || !strcasecmp(path, "C:\\WIN\\SYSTEM32\\Drivers") ||
        !strcasecmp(path, "C:\\TEMP") || !strcasecmp(path, "C:\\OUT"))
        return FILE_ATTRIBUTE_DIRECTORY;
    if (sourceMode && !strcasecmp(path, "C:\\WIN\\WINWDM")) return FILE_ATTRIBUTE_DIRECTORY;
    if (sourceMode && fileId(path)) return FILE_ATTRIBUTE_NORMAL;
    if (sourceMode && !strcmp(path, "C:\\WIN\\SYSTEM.INI")) return FILE_ATTRIBUTE_NORMAL;
    if (sourceMode && legacyFile && !strcmp(path, legacyFile)) return FILE_ATTRIBUTE_NORMAL;
    lastError = ERROR_FILE_NOT_FOUND;
    return 0xffffffffUL;
}

static int contains(const char *text, const char *needle)
{
    for (; *text; ++text) {
        if (!strncasecmp(text, needle, strlen(needle))) return 1;
    }
    return 0;
}

static void assertNoProfile(const char *value)
{
    static const char *const forbidden[] = {
        "Supplicant", "Profile", "AddReg", "Address", "Password", "Passphrase",
        "PSK", "PMK", "SSID", "BSSID", "Credential"
    };
    unsigned i;
    assert(strcasecmp(value, "Key"));
    for (i = 0; i < sizeof(forbidden) / sizeof(*forbidden); ++i)
        assert(!contains(value, forbidden[i]));
}

static HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, void *security,
                          DWORD action, DWORD attributes, HANDLE templateFile)
{
    int id;
    (void)attributes;
    assert(!security && !templateFile);
    if (action == CREATE_NEW) {
        assert(tempName(path) && access == GENERIC_WRITE && !share);
        assert(!currentFile);
        currentFile = TEMP_OUT;
        return ID(TEMP_OUT);
    }
    assert(action == OPEN_EXISTING && (access == GENERIC_READ || !access));
    assertNoProfile(path);
    if (contains(path, "\\STALE.SYS")) ++staleOpens;
    if (sourceMode && !strcmp(path, "\\\\.\\WDMHOST")) {
        assert(access == GENERIC_READ);
        return ID(HOST);
    }
    if (sourceMode == 1 && !strcmp(path, "\\\\.\\WDMKIT")) {
        assert(access == 0);
        return ID(VXD);
    }
    if (sourceMode == 4 && nineX && !strcmp(path, "\\\\.\\WKW120")) {
        assert(access == 0);
        return ID(W120);
    }
    if (sourceMode && (id = fileId(path)) != 0) {
        assert(access == GENERIC_READ && share == FILE_SHARE_READ && !currentFile);
        if (id == DRIVER && native) assert(redirected);
        vendorOpen = id == DRIVER && contains(path, "\\ADOPT.SYS");
        if (vendorOpen) ++vendorOpens;
        currentFile = id;
        position = 0;
        return ID(id);
    }
    lastError = ERROR_FILE_NOT_FOUND;
    return INVALID_HANDLE_VALUE;
}

static DWORD SetFilePointer(HANDLE file, LONG offset, LONG *high, DWORD mode)
{
    assert(file == ID(currentFile) && *high == 0 && mode == FILE_BEGIN);
    if (largeFile && currentFile == LOG) assert(offset < 0);
    return position = (DWORD)offset;
}

static DWORD fileBytes(void)
{
    if (currentFile == DRIVER) return sizeof(driver);
    if (largeFile && currentFile == LOG) return 0x80010000UL;
    return (DWORD)strlen(fixture);
}

static BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *out)
{
    assert(file == ID(currentFile));
    if (sourceFailure == FAIL_INFO && currentFile == LOG) return 0;
    memset(out, 0, sizeof(*out));
    out->nFileSizeLow = fileBytes();
    out->ftLastWriteTime.dwLowDateTime =
        (sourceMode == 3 || (vendorOpen && imageChanges)) && position != 0;
    return 1;
}

static BOOL ReadFile(HANDLE file, void *out, DWORD bytes, DWORD *got, void *overlapped)
{
    const void *data = currentFile == DRIVER ? (const void *)driver : fixture;
    assert(file == ID(currentFile) && !overlapped && !redirected && position <= fileBytes());
    if (sourceFailure == FAIL_READ && currentFile == LOG) return 0;
    if (vendorOpen && importReadFails && position == 452) return 0;
    if (largeFile && currentFile == LOG) {
        assert(bytes == WK_LOG_RING_BYTES && position == fileBytes() - bytes);
        memset(out, '\n', bytes);
        memcpy(out, fixture, strlen(fixture));
        position += bytes;
        *got = bytes;
        return 1;
    }
    if (bytes > fileBytes() - position) bytes = fileBytes() - position;
    memcpy(out, (const char *)data + position, bytes);
    position += bytes;
    *got = bytes;
    return 1;
}

int HcReadDriverImports(HC_IMPORT_READ read, void *context, ULONG size,
                        const char *module, unsigned machine)
{
    assert(currentFile == DRIVER && vendorOpen && !redirected);
    assert(size == sizeof(driver) && !strcmp(module, "WDFLDR.SYS"));
    ++scans;
    return hcReadWks600Imports(read, context, size, module, machine);
}

static BOOL WriteFile(HANDLE file, const void *text, DWORD bytes, DWORD *got, void *overlapped)
{
    assert(file == ID(TEMP_OUT) && currentFile == TEMP_OUT && !overlapped && !closed);
    assert(outputBytes + bytes <= HC_REPORT_BYTES);
    ++writes;
    if (failure == 1) return 0;
    memcpy(output + outputBytes, text, bytes);
    outputBytes += bytes;
    output[outputBytes] = 0;
    *got = bytes;
    return 1;
}

static BOOL CloseHandle(HANDLE file)
{
    if (file == ID(currentFile)) currentFile = 0;
    if (file != ID(TEMP_OUT)) return 1;
    assert(!closed);
    closed = 1;
    return failure != 2;
}

static BOOL MoveFileA(LPCSTR from, LPCSTR to)
{
    assert(!strncmp(from, prefix, strlen(prefix)) && !strcmp(to, destination));
    assert(closed && outputBytes && failure != 1 && failure != 2);
    if (failure == 3) exists = 1;
    if (exists || failure == 4) {
        lastError = exists ? ERROR_ALREADY_EXISTS : ERROR_ACCESS_DENIED;
        return 0;
    }
    published = 1;
    return 1;
}

static BOOL DeleteFileA(LPCSTR path)
{
    assert(closed && !published && !strncmp(path, prefix, strlen(prefix)));
    discarded = 1;
    return 1;
}

static BOOL DeviceIoControl(HANDLE file, DWORD code, void *input, DWORD inputBytes,
                            void *out, DWORD capacity, DWORD *got, void *overlapped)
{
    assert(!overlapped);
    switch (code) {
    case WH_IOCTL_EVENTS: {
        WK_EVLOG_REQUEST *r = input;
        WK_EVLOG_REPLY *header = out;
        WK_EVLOG_RECORD *items = (WK_EVLOG_RECORD *)(header + 1);
        unsigned i;
        assert(file == ID(HOST) && inputBytes == sizeof(*r) && r->Operation == WK_EVLOG_READ);
        assert(capacity == WK_EVLOG_MAX_REPLY);
        if (sourceFailure == FAIL_CONTROL) {
            lastError = ERROR_GEN_FAILURE;
            return 0;
        }
        *header = (WK_EVLOG_REPLY){1, sizeof(*items), 256, 256, 7, 2, 4};
        for (i = 0; i < 256; ++i)
            items[i] = (WK_EVLOG_RECORD){i, i, WK_EVLOG_HOST, WK_EVLOG_START, 3, 0, {0}};
        items[1].Tag = 0xffff;
        items[2].ArgCount = 1;
        items[3] = (WK_EVLOG_RECORD){3, 3, WK_EVLOG_HOST, WK_EVLOG_FAIL, 1, 1, {0xc0000001UL}};
        *got = capacity;
        return 1;
    }
    case WK_LOG_EVENTS: {
        WK_DIAG_VXD_EVENTS *reply = out;
        assert(file == ID(W120) && !input && !inputBytes && capacity == 8228);
        memset(reply, 0, capacity);
        reply->cbSize = capacity;
        reply->Version = WK_DIAG_VERSION;
        reply->Header = (WK_EVLOG_REPLY){1, sizeof(WK_EVLOG_RECORD), 256, 1, 3, 2, 4};
        reply->Records[0] = (WK_EVLOG_RECORD){0, 9, WK_EVLOG_W120, WK_EVLOG_START, 3, 0, {0}};
        *got = capacity;
        return 1;
    }
    case WK_LOG_INFO: {
        WK_LOG_INFO_REPLY *info = out;
        assert((file == ID(VXD) || file == ID(W120)) && !input && !inputBytes && capacity == sizeof(*info));
        memset(info, 0, sizeof(*info));
        info->Version = 2;
        info->RingBytes = WK_LOG_RING_BYTES;
        info->Retained = strlen(fixture);
        info->Generation = ringReads ? 2 : 1;
        *got = capacity;
        return 1;
    }
    case WK_LOG_READ: {
        WK_LOG_READ_REQUEST *r = input;
        assert((file == ID(VXD) || file == ID(W120)) && inputBytes == sizeof(*r) && capacity <= 2048);
        ++ringReads;
        memcpy(out, fixture + r->Offset, capacity);
        *got = capacity;
        return 1;
    }
    default:
        return 0;
    }
}

static LONG RegOpenKeyExA(HKEY base, LPCSTR name, DWORD options, REGSAM access, HKEY *key)
{
    assert(!options);
    if (base == HKEY_LOCAL_MACHINE && !strcmp(name, KMDF_OWN_KEY)) {
        assert(access == (KEY_READ | HC_KMDF_VIEW_32) || access == (KEY_READ | HC_KMDF_VIEW_64));
        if (access != (KEY_READ | kmdfLedgerView)) return ERROR_FILE_NOT_FOUND;
        *key = ID(WDF_LEDGER);
        return ERROR_SUCCESS;
    }
    if (base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_DESKTOP_ARP) &&
        access == (KEY_READ | 0x0200)) {
        assert(osMajor >= 6);
        *key = ID(WDF_SETUP);
        return ERROR_SUCCESS;
    }
    if (native && (!strcmp(name, HC_DESKTOP_ARP) || base == ID(ARP))) assert(access == KEY_READ);
    else assert(access == (KEY_READ | (native ? HC_NATIVE_VIEW : 0)));
    assertNoProfile(name);
    if (!sourceMode) return ERROR_FILE_NOT_FOUND;
    if (kitGone && base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_DESKTOP_ARP)) return ERROR_FILE_NOT_FOUND;
    if (base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_DESKTOP_ARP)) *key = ID(ARP);
    else if (kmdfRegistration && base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_KMDF_MS_MAPPING))
        *key = ID(WDF_MAPPING);
    else if (kmdfRegistration && base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_KMDF_SERVICES "Wdf01000"))
        *key = ID(WDF_SERVICE);
    else if ((kmdfOwn || configuredRoute || activeBuild || bootRoute || bootUnready) &&
             base == HKEY_LOCAL_MACHINE && !strcmp(name, WK_WDF_ROOT_A))
        *key = ID(WDF_ROOT);
    else if (base == ID(WDF_ROOT) && !strcmp(name, "Boot") && (bootRoute || bootUnready))
        *key = ID(WDF_BOOT);
    else if (base == ID(WDF_BOOT) && !strcmp(name, "Decision") && (bootPair || decisionUnready))
        *key = ID(WDF_DECISION);
    else if ((base == ID(WDF_BOOT) && !bootUnready) ||
             (base == ID(WDF_DECISION) && !decisionUnready)) {
        if (strcmp(name, "Ready")) return ERROR_FILE_NOT_FOUND;
        *key = ID(WDF_READY);
    }
    else if (ntLedger && base == HKEY_LOCAL_MACHINE && !strcmp(name, WKWDFX_NT_KEY)) {
        assert(!nineX);
        *key = ID(NT_LEDGER);
    }
    else if (base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_CONTROL)) *key = ID(CONTROL);
    else if (base == HKEY_LOCAL_MACHINE && !strcmp(name, HC_SERVICES)) *key = ID(SERVICES);
    else if (base == ID(SERVICES) && !strcmp(name, "fixture")) *key = ID(SVC);
    else if (base == ID(SERVICES) && !strcmp(name, "stale")) *key = ID(STALE);
    else if (base == ID(SVC) && !strcmp(name, "Parameters")) {
        if (sourceFailure == FAIL_PARAMS) return ERROR_ACCESS_DENIED;
        *key = ID(PARAMETERS);
    }
    else if (base == ID(STALE) && !strcmp(name, "Parameters")) *key = ID(STALE_PARAMETERS);
    else return ERROR_FILE_NOT_FOUND;
    return ERROR_SUCCESS;
}

static LONG RegQueryValueExA(HKEY key, LPCSTR name, DWORD *reserved, DWORD *type,
                             BYTE *data, DWORD *bytes)
{
    const char *text = NULL;
    DWORD valueType = REG_SZ;
    assert(!reserved);
    assertNoProfile(name);
    if (sourceFailure == FAIL_VALUE && key == ID(CONTROL) && !strcmp(name, "WdmApproximate"))
        return ERROR_INVALID_FUNCTION;
    if (sourceFailure == FAIL_MARKER && key == ID(SVC) && !strcmp(name, "ImagePath"))
        return ERROR_ACCESS_DENIED;
    if (key == ID(CONTROL) && !strcmp(name, "WdmApproximate")) {
        DWORD value = 1;
        assert(*bytes == sizeof(value));
        *type = REG_DWORD;
        memcpy(data, &value, sizeof(value));
        return ERROR_SUCCESS;
    }
    /* On NT the ownership ledger is read from the WkWdf key only. */
    if (key == ID(ARP) && !strcmp(name, WKWDFX_FILES_NAME)) assert(nineX);
    if (key == ID(ARP) && !strcmp(name, WKWDFX_FILES_NAME) && legacyLedger) {
        assert(data && type);
        if (*bytes < legacyLedger->size) return ERROR_MORE_DATA;
        *type = legacyLedger->type;
        *bytes = legacyLedger->size;
        memcpy(data, legacyLedger->data, legacyLedger->size);
        return ERROR_SUCCESS;
    }
    if (key == ID(ARP) && !strcmp(name, WKWDFX_PENDING_NAME) && legacyJournal) {
        assert(nineX && data && type);
        if (*bytes < legacyJournalBytes) return ERROR_MORE_DATA;
        *type = REG_BINARY;
        *bytes = (DWORD)legacyJournalBytes;
        memcpy(data, legacyJournal, legacyJournalBytes);
        return ERROR_SUCCESS;
    }
    if (key == ID(NT_LEDGER)) {
        WkwdfxLedger ledger;
        assert(!strcmp(name, WKWDFX_FILES_NAME) && data && type && *bytes >= sizeof(ledger));
        memset(&ledger, 0, sizeof(ledger));
        ledger.version = WKWDFX_LEDGER_VERSION;
        ledger.owner[0] = ledger.owner[1] = 1;
        memcpy(data, &ledger, sizeof(ledger));
        *type = REG_BINARY;
        *bytes = sizeof(ledger);
        return ERROR_SUCCESS;
    }
    if (key == ID(WDF_MAPPING) && !strcmp(name, "Service")) text = "Wdf01000";
    if (key == ID(WDF_SETUP) && !strcmp(name, "KmdfVersion")) {
        if (kmdfSetupDenied) return ERROR_ACCESS_DENIED;
        if (!kmdfSetup) return ERROR_FILE_NOT_FOUND;
        assert(!data);
        if (type) *type = kmdfSetupType;
        *bytes = (DWORD)strlen(kmdfSetup) + 1;
        return ERROR_SUCCESS;
    }
    if (key == ID(WDF_LEDGER)) {
        assert(!data && type);
        assert(!strcmp(name, KMDF_MAPPING_RECORD) || !strcmp(name, KMDF_SERVICE_RECORD));
        ++kmdfLedgerQueries;
        if (!kmdfLedgerRecord || strcmp(name, kmdfLedgerRecord)) return ERROR_FILE_NOT_FOUND;
        *type = REG_BINARY;
        *bytes = 32;
        return ERROR_SUCCESS;
    }
    if (key == ID(WDF_ROOT) && !strcmp(name, "Route"))
        text = routeChanges && scans ? "microsoft" : (kmdfOwn ? "own" : configuredRoute);
    if (key == ID(WDF_ROOT) && !strcmp(name, "PendingRoute")) text = pendingRoute;
    if (key == ID(WDF_BOOT) && !strcmp(name, "Route")) text = bootRoute;
    if (key == ID(WDF_DECISION) && !strcmp(name, "Pair")) text = bootPair;
    if ((key == ID(WDF_ROOT) || key == ID(WDF_BOOT)) && !strcmp(name, "ActiveBuild"))
        text = activeBuild;
    if (key == ID(ARP) && !strcmp(name, "InstallLocation")) text = "C:\\WIN\\WINWDM";
    if (key == ID(SVC) && !strcmp(name, "ImagePath")) text = wdmPath;
    if (key == ID(PARAMETERS) && !strcmp(name, "WkW120StubCopy")) text = wdmCopyName;
    if (key == ID(STALE) && !strcmp(name, "ImagePath")) text = "\\SystemRoot\\System32\\drivers\\OTHER.SYS";
    if (key == ID(PARAMETERS) && !strcmp(name, "WkW120Image")) {
        if (markerError) return markerError;
        valueType = markerType;
        text = adoptedLeaf;
    }
    if (key == ID(STALE_PARAMETERS) && !strcmp(name, "WkW120Image"))
        text = "STALE.SYS";
    if (key == ID(PARAMETERS) && !strcmp(name, "WkW120OriginalImagePath")) text = "\\SystemRoot\\System32\\Drivers\\ADOPT.SYS";
    if (!text) return ERROR_FILE_NOT_FOUND;
    *type = valueType;
    if (strlen(text) >= *bytes) return ERROR_MORE_DATA;
    *bytes = (DWORD)strlen(text) + 1;
    memcpy(data, text, *bytes);
    return ERROR_SUCCESS;
}

static LONG RegEnumKeyA(HKEY key, DWORD index, LPSTR name, DWORD capacity)
{
    assert(key == ID(SERVICES));
    if (index >= 2) return ERROR_NO_MORE_ITEMS;
    if (!index && sourceFailure == FAIL_ENUM) return ERROR_MORE_DATA;
    copyString(name, capacity, index ? "stale" : "fixture");
    return ERROR_SUCCESS;
}

static LONG RegCloseKey(HKEY key) { assert(key); return ERROR_SUCCESS; }

static DWORD GetPrivateProfileStringA(LPCSTR section, LPCSTR name, LPCSTR fallback,
                                      LPSTR out, DWORD capacity, LPCSTR path)
{
    assert(!strcmp(section, "WINWDM") && !strcmp(path, "C:\\WIN\\SYSTEM.INI") && !*fallback);
    return copyString(out, capacity, !strcmp(name, "WdmApproximate") ? "2" : "");
}

static void reset(void)
{
    lastError = outputBytes = 0;
    output[0] = 0;
    sourceFailure = largeFile = importReadFails = 0;
    osMajor = kmdfRegistration = kmdfOwn = kmdfSetupDenied = 0;
    kmdfSetupType = kmdfLedgerView = 0;
    kmdfSetup = kmdfLedgerRecord = NULL;
    kmdfLedgerQueries = 0;
    ntLedger = 0;
    wdmPath = "\\SystemRoot\\System32\\drivers\\WKW120L.SYS";
    wdmCopyName = NULL;
    adoptedLeaf = "ADOPT.SYS";
    vendorOpens = staleOpens = scans = 0;
    osMinor = -1;
    osBuild = markerError = 0;
    markerType = REG_SZ;
    routeChanges = bootUnready = decisionUnready = imageChanges = vendorOpen = 0;
    configuredRoute = bootRoute = pendingRoute = bootPair = activeBuild = NULL;
    legacyLedger = NULL;
    legacyJournal = NULL;
    legacyJournalBytes = 0;
    legacyFile = NULL;
    kitGone = 0;
    memset(driver, 0, sizeof(driver));
    sourceMode = failure = exists = closed = published = discarded = writes = ringReads = 0;
    currentFile = redirected = restored = nineX = extended = native = 0;
}

static void checkText(void)
{
    DWORD i;
    for (i = 0; i < outputBytes; ++i) {
        unsigned char c = (unsigned char)output[i];
        assert((c >= 32 && c <= 126) ||
               (c == '\r' && i + 1 < outputBytes && output[i + 1] == '\n') ||
               (c == '\n' && i > 0 && output[i - 1] == '\r'));
    }
}

static void putWord(unsigned char *out, unsigned n)
{
    out[0] = (unsigned char)n;
    out[1] = (unsigned char)(n >> 8);
}

static void putDword(unsigned char *out, ULONG n)
{
    putWord(out, n & 0xffff);
    putWord(out + 2, n >> 16);
}

static void buildDriver(int pe64)
{
    static const char key[] = "VS_VERSION_INFO";
    unsigned char *coff = driver + 64, *opt = coff + 24, *section = opt + (pe64 ? 136 : 120);
    unsigned char *tree = driver + 272, *fixed = tree + 80;
    unsigned i, dir = pe64 ? 112 : 96;
    memset(driver, 0, sizeof(driver));
    putWord(driver, 0x5a4d);
    putDword(driver + 60, 64);
    putDword(coff, 0x4550);
    putWord(coff + 4, pe64 ? HC_MACHINE_AMD64 : HC_MACHINE_X86);
    putWord(coff + 6, 1);
    putWord(coff + 20, dir + 24);
    putWord(opt, pe64 ? 0x20b : 0x10b);
    putDword(opt + dir - 4, 3);
    putDword(opt + dir + 16, 0x1000);
    putDword(opt + dir + 20, 172);
    putDword(section + 12, 0x1000);
    putDword(section + 16, 240);
    putDword(section + 20, 272);
    putWord(tree + 14, 1);
    putDword(tree + 16, 16);
    putDword(tree + 20, 0x80000018UL);
    putWord(tree + 38, 1);
    putDword(tree + 44, 0x80000030UL);
    putWord(tree + 62, 1);
    putDword(tree + 68, 72);
    putDword(tree + 72, 0x1000 + 88);
    putDword(tree + 76, 92);
    fixed += 8;
    putWord(fixed, 92);
    putWord(fixed + 2, 52);
    for (i = 0; i < sizeof(key); ++i) putWord(fixed + 6 + i * 2, (unsigned char)key[i]);
    putDword(fixed + 40, 0xfeef04bdUL);
    putDword(fixed + 48, 0x00010002);
    putDword(fixed + 52, 0x00030004);
    putDword(opt + dir + 20, 180);
}

static void allMissing(void)
{
    const char *events, *config;
    reset();
    assert(saveReport(destination) == 0 && closed && published && !discarded);
    assert(!strncmp(output, "RDC WinWDM diagnostic report\r\nFormat=1\r\nCollectorVersion=" HC_STRINGIFY(WK_KIT_VERSION) "\r\n"
                    "SystemVersion=NT 3.10.528 x86\r\nSystemServicePack=not available: not yet observed\r\n\r\n",
                    strlen("RDC WinWDM diagnostic report\r\nFormat=1\r\nCollectorVersion=" HC_STRINGIFY(WK_KIT_VERSION) "\r\n"
                           "SystemVersion=NT 3.10.528 x86\r\nSystemServicePack=not available: not yet observed\r\n\r\n")));
    events = strstr(output, "[Event log rings]\r\n");
    config = strstr(output, "\r\n[Install/config snapshot]\r\n");
    assert(events && config && events < config);
    assert(strstr(output, "WDMHOST.Status=not available: source missing"));
    assert(strstr(output, "WdmKit.Status=not available: not installed"));
    assert(!strstr(output, ".Adoption."));
    /* NT 3.10: Setup's log has its 8.3 name there. */
    assert(strstr(output, "WWSETUP.LOG.Status=not available: source missing"));
    assert(!strstr(output, "WINWDM-SETUP.LOG"));
    checkText();
}

static void nativeSources(void)
{
    unsigned char hash[32];
    char digest[65];
    reset();
    sourceMode = extended = native = ntLedger = 1;
    buildDriver(1);
    WkSha256(driver, sizeof(driver), hash);
    HcDigestHex(hash, sizeof(hash), digest);
    assert(saveReport(destination) == 0 && restored && !redirected);
    assert(strstr(output, "SystemVersion=NT 5.2.3790 x64\r\nSystemServicePack=Service Pack 2\r\n"));
    assert(strstr(output, "WDMHOST.Event.255=000000ff HOST 3 0000"));
    assert(strstr(output, "WDMHOST.Event.1=not available: redacted"));
    assert(strstr(output, "WDMHOST.Event.2=not available: redacted"));
    assert(strstr(output, "WDMHOST.Event.3=00000003 HOST 1 0002 c0000001"));
    assert(strstr(output, "WDMHOST.Lost=7\r\n"));
    assert(strstr(output, "WdmKit.Control.WdmApproximate=1\r\n"));
    assert(strstr(output, "WDM.Adoption.0.File=ADOPT.SYS\r\n"));
    assert(strstr(output, digest));
    assert(strstr(output, "WDM.Adoption.0.Version=1.2.3.4\r\n"));
    assert(strstr(output, "WDM.Adoption.1.Binding=stale or pending\r\n"));
    assert(strstr(output, "KMDF.Ownership=recorded\r\n"));
    assert(strstr(output, "WDM.Adoption.1.File=STALE.SYS\r\n") && !staleOpens);
    checkText();
}

/* On NT 3.x Setup's log is WWSETUP.LOG; an earlier release's long name is
 * read only while that is absent. */
static void setupLogNames(void)
{
    for (noShortLog = 0; noShortLog < 2; ++noShortLog) {
        reset();
        sourceMode = 1;
        assert(saveReport(destination) == 0);
        assert((strstr(output, "WWSETUP.LOG.") != NULL) == !noShortLog);
        assert((strstr(output, "WINWDM-SETUP.LOG.") != NULL) == noShortLog);
    }
    noShortLog = 0;
}

static void ntLoaderCopies(void)
{
    static const char *const paths[] = {
        "System32\\drivers\\wkl0ab12.sys",
        "System32\\drivers\\wkl0ab12.sys",
        "System32\\drivers\\WKL0AB1Z.SYS"
    };
    static const char *const marks[] = {"WKL0AB12.SYS", "WKL0AB13.SYS", "WKL0AB1Z.SYS"};
    unsigned i;

    for (i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
        reset();
        sourceMode = 1;
        wdmPath = paths[i];
        wdmCopyName = marks[i];
        assert(saveReport(destination) == 0);
        assert(strstr(output, i ? "WDM.Adoption.0.Binding=stale or pending\r\n"
                                : "WDM.Adoption.0.Binding=current\r\n"));
        if (i) {
            assert(strstr(output, "WDM.Adoption.0.File=ADOPT.SYS\r\n"));
            assert(!vendorOpens && !staleOpens && !scans);
        }
    }
}

static void alternateVxd(void)
{
    unsigned char hash[32];
    char digest[65], entry[200];

    reset();
    nineX = extended = sourceMode = 1;
    buildDriver(1);
    WkSha256(driver, sizeof(driver), hash);
    HcDigestHex(hash, sizeof(hash), digest);
    assert(saveReport(destination) == 0);
    assert(strstr(output, "KitImage.1.ExpectedFile=WINWDM.386\r\n"));
    sprintf(entry, "KitImage.11.ExpectedFile=WINWDMB.386\r\n"
                   "KitImage.11.Scope=kit\r\nKitImage.11.File=WINWDMB.386\r\n"
                   "KitImage.11.Sha256=%s\r\n", digest);
    assert(strstr(output, entry));
}

static void nineXSources(void)
{
    reset();
    nineX = extended = sourceMode = 1;
    strcpy(fixture, "[00000001] 00000009 W120 3 0000\r\n[00000002] 00000009 W120 1 0002 12345678\r\n");
    assert(saveReport(destination) == 0 && ringReads == 2);
    assert(strstr(output, "SystemVersion=9x 4.10.2222 x86\r\nSystemServicePack=none\r\n"));
    assert(strstr(output, "WDMKIT.Text.Event.0=00000009 W120 3 0000\r\n"));
    assert(strstr(output, "WDMKIT.Text.Event.1=not available: redacted\r\n"));
    assert(strstr(output, "WINWDM.LOG.Event.0=00000009 W120 3 0000\r\n"));
    assert(strstr(output, "WINWDM.OLD.Event.0=00000009 W120 3 0000\r\n"));
    assert(strstr(output, "SYSTEM.INI.WdmApproximate=2\r\n"));
    assert(!strstr(output, "12345678"));
    reset();
    nineX = 1;
    sourceMode = 3;
    strcpy(fixture, "[00000001] 00000009 W120 3 0000\r\n");
    assert(saveReport(destination) == 0);
    assert(strstr(output, "WINWDM.LOG.Status=not available: snapshot changed"));
    assert(strstr(output, "WINWDM.OLD.Status=not available: snapshot changed"));
    reset();
    nineX = extended = 1;
    sourceMode = 4;
    strcpy(fixture, "[00000001] 00000009 W120 3 0000\r\n");
    assert(saveReport(destination) == 0 && ringReads == 2);
    assert(strstr(output, "WKW120.Event.0=00000009 W120 3 0000\r\n"));
    assert(strstr(output, "WKW120.Text.Event.0=00000009 W120 3 0000\r\n"));
    checkText();
}

static void projections(void)
{
    char secret[5][65], line[512];
    unsigned i, j;
    HC_REPORT report = {output, 0, sizeof(output) - 1};
    for (i = 0; i < 5; ++i) {
        const unsigned size[] = {25, 64, 32, 10, 17};
        for (j = 0; j < size[i]; ++j) secret[i][j] = "0123456789abcdef"[(i * 3 + j * 11 + j / 5) & 15];
        secret[i][size[i]] = 0;
    }
    sprintf(line, "[00000001] %s\r\n[00000002] %s.sys\r\n[00000003] %s\r\n",
            secret[0], secret[1], secret[2]);
    HcTextLog(&report, "WINWDM.LOG", line, strlen(line), 0, 0);
    HcTextLog(&report, "WINWDM.OLD", line, strlen(line), 0, 0);
    sprintf(line, "Setup: %s\r\nSetup: %s\r\n", secret[3], secret[4]);
    HcTextLog(&report, "WINWDM-SETUP.LOG", line, strlen(line), 0, 1);
    output[report.Used] = 0;
    for (i = 0; i < 5; ++i) assert(!strstr(output, secret[i]));
    assert(strstr(output, "WINWDM.LOG.Omitted=3\r\n"));
    assert(strstr(output, "WINWDM-SETUP.LOG.Omitted=2\r\n"));
    assert(strstr(output, "WINWDM.OLD.Omitted=3\r\n"));
    outputBytes = (DWORD)report.Used;
    checkText();
}

static void savedLogPrivacy(void)
{
    char value[48];
    unsigned i;
    reset();
    nineX = 1;
    sourceMode = 2;
    strcpy(value, "C:\\PRIVATE\\");
    for (i = (unsigned)strlen(value); i < sizeof(value) - 1; ++i)
        value[i] = (char)('a' + i % 19);
    value[i] = 0;
    sprintf(fixture, "[00000001] %s\r\nSetup: %s\r\n", value, value);
    assert(saveReport(destination) == 0);
    assert(!strstr(output, value) && !strstr(output, "C:\\PRIVATE\\"));
    assert(strstr(output, "WINWDM.LOG.Omitted=2\r\n"));
    assert(strstr(output, "WINWDM.OLD.Omitted=2\r\n"));
    assert(strstr(output, "WINWDM-SETUP.LOG.Omitted=2\r\n"));
    checkText();
}

static void failedSources(void)
{
    static const char *const expected[] = {
        "WINWDM.LOG.Status=not available: read failed\r\n",
        "WDMHOST.Status=not available: read failed\r\n",
        "WINWDM.LOG.Status=not available: read failed\r\n",
        "WdmKit.Control.WdmApproximate=not available: read failed\r\n",
        "NTServices.Status=not available: access denied\r\n",
        "NTServices.Status=not available: size limit\r\n",
        "WDM.Adoption.0.Status=not available: access denied\r\n",
    };
    unsigned i;
    for (i = 0; i < sizeof(expected) / sizeof(*expected); ++i) {
        reset();
        sourceMode = 1;
        sourceFailure = i + 1;
        nineX = sourceFailure == FAIL_READ || sourceFailure == FAIL_INFO;
        strcpy(fixture, "[00000001] 00000009 W120 3 0000\r\n");
        assert(saveReport(destination) == 0 && published);
        if (!strstr(output, expected[i])) fprintf(stderr, "Missing source line: %s", expected[i]);
        assert(strstr(output, expected[i]));
        if (nineX) assert(strstr(output, "WINWDM.OLD.Event.0="));
        checkText();
    }
    reset();
}

static void projectionLimits(void)
{
    WK_EVLOG_REPLY header = {1, sizeof(WK_EVLOG_RECORD), 256, 4, 0, 0, 4};
    WK_EVLOG_RECORD events[] = {
        {0, 1, WK_EVLOG_HOST, WK_EVLOG_START, 3, 0, {0}},
        {1, 2, WK_EVLOG_HOST, WK_EVLOG_START, 3, 0, {0}},
        {2, 3, WK_EVLOG_HOST, WK_EVLOG_START, 3, 0, {0}},
        {3, 4, WK_EVLOG_HOST, WK_EVLOG_STOP, 0, 0, {0}}
    };
    HC_REPORT report = {output, 0, 268};
    HC_MACHINE machine = {0};
    HcEvents(&report, "WDMHOST", &header, events, sizeof(header) + sizeof(events));
    output[report.Used] = 0;
    assert(strstr(output, "WDMHOST.Omitted=1\r\n"));
    assert(strstr(output, "WDMHOST.Status=not available: size limit\r\n"));
    report.Used = 0;
    report.Limit = 60;
    HcReportSystem(&report, "NT", 3, 10, 1, 528, "x86", NULL);
    output[report.Used] = 0;
    assert(!strcmp(output, "SystemVersion=NT 3.10.528 x86\r\n"));
    report.Used = 0;
    report.Used = report.Limit + 1;
    assert(!HcRaw(&report, "x"));
    assert(!HcStatus(&report, "NT", HC_LIMIT));
    reset();
    report.Used = 0;
    output[report.Limit] = '~';
    machine.NineX = nineX = 1;
    snapshot(&report, &machine);
    assert(report.Used <= report.Limit && report.Limit == 60 && output[60] == '~');
    reset();
    nineX = sourceMode = largeFile = 1;
    strcpy(fixture, "[00000001] 00000009 W120 3 0000\r\n"
                    "[00000002] 0000000a W120 3 0000\r\n");
    assert(saveReport(destination) == 0);
    assert(strstr(output, "WINWDM.LOG.Event.0=0000000a W120 3 0000\r\n"));
    assert(strstr(output, "WINWDM.LOG.Status=not available: size limit\r\n"));
    assert(strstr(output, "WINWDM.OLD.Event.0=00000009 W120 3 0000\r\n"));
    checkText();
}

static void boundsAndPublish(void)
{
    unsigned i;
    for (i = 1; i <= 4; ++i) {
        reset();
        failure = (int)i;
        assert(saveReport(destination) == (i == 3 ? 2 : 1));
        assert(closed && discarded && !published);
    }
    reset();
    exists = 1;
    assert(saveReport(destination) == 2 && !writes && !discarded);
    assert(saveReport("C:\\OUT\\NUL.TXT") == 1);
    assert(saveReport("\\\\.\\WDMHOST") == 1);
    assert(saveReport("C:\\OUT\\A.TXT:stream") == 1);
    /* An input log, the NT 3.x Setup log included, is never the report. */
    assert(saveReport("C:\\TEMP\\WWSETUP.LOG") == 1 && saveReport("C:\\TEMP\\WINWDM-SETUP.LOG") == 1);
    reset();
    nineX = sourceMode = 1;
    for (i = 0; i < sizeof(fixture) - 1; ++i) fixture[i] = (i & 1) ? '\n' : 'X';
    fixture[sizeof(fixture) - 1] = 0;
    strcpy(fixture + sizeof(fixture) - 90, "Setup: could not complete the component change.\r\n");
    /* Saved and Setup snapshots have independent input and output budgets. */
    sourceMode = 2;
    assert(saveReport(destination) == 0 && outputBytes <= HC_REPORT_BYTES);
    assert(strstr(output, "WINWDM.LOG.Status=not available: size limit"));
    assert(strstr(output, "WINWDM.OLD.Status=not available: size limit"));
    assert(strstr(output, "WINWDM-SETUP.LOG.Status=not available: size limit"));
    checkText();
}

static void kmdfRoutes(void)
{
    static const struct {
        int major, registered, own, denied;
        DWORD setupType, ledgerView;
        const char *setup, *ledgerRecord, *line;
    } cases[] = {
        {6, 1, 0, 0, 0, HC_KMDF_VIEW_32, NULL, NULL, "KMDF.Route=Microsoft KMDF built into Windows\r\n"},
        {10, 1, 0, 0, 0, 0, NULL, NULL, "KMDF.Route=Microsoft KMDF built into Windows\r\n"},
        {5, 1, 0, 0, 0, 0, NULL, NULL, "KMDF.Route=microsoft\r\n"},
        {6, 0, 0, 0, 0, 0, NULL, NULL, "KMDF.Status=not available: source missing\r\n"},
        {4, 1, 0, 0, 0, 0, NULL, NULL, "KMDF.Route=microsoft\r\n"},
        {4, 1, 0, 0, REG_SZ, 0, "1.9", NULL, "KMDF.Route=microsoft\r\n"},
        {4, 1, 0, 0, REG_SZ, 0, "1.11", NULL, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, REG_SZ, 0, "1.9", NULL, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, REG_SZ, 0, "1.11", NULL, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, REG_EXPAND_SZ, 0, "1.9.0", NULL, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, REG_SZ, 0, "a record longer than 15 characters", NULL, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 1, REG_SZ, 0, "1.9", NULL, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, 0, HC_KMDF_VIEW_32, NULL, KMDF_SERVICE_RECORD, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, 0, HC_KMDF_VIEW_64, NULL, KMDF_SERVICE_RECORD, "KMDF.Route=microsoft\r\n"},
        {6, 1, 0, 0, 0, HC_KMDF_VIEW_32, NULL, KMDF_MAPPING_RECORD, "KMDF.Route=microsoft\r\n"},
        {6, 1, 1, 0, 0, 0, NULL, NULL, "KMDF.Route=own\r\n"}
    };
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        reset();
        extended = sourceMode = 1;
        kmdfRegistration = cases[i].registered;
        osMajor = cases[i].major;
        native = osMajor >= 6;
        kmdfSetup = cases[i].setup;
        kmdfSetupType = cases[i].setupType;
        kmdfSetupDenied = cases[i].denied;
        kmdfLedgerView = cases[i].ledgerView;
        kmdfLedgerRecord = cases[i].ledgerRecord;
        kmdfOwn = cases[i].own;
        assert(saveReport(destination) == 0);
        assert(strstr(output, cases[i].line));
        if (kmdfLedgerView && !kmdfLedgerRecord)
            assert(kmdfLedgerQueries == 2);
    }
}

/* Record 0180, section 3.5: on Windows 95, 98 and Me the route is the own one
 * or off, with no legacy probe, and Microsoft's pair has a line of its own. */
#define LEGACY_DIR "C:\\WIN\\WINWDM\\WKWDF"
static void legacyLedgerValue(WkwdfxRegValue *marker, const char *owner, const char *dir)
{
    WkwdfxLedger record;

    memset(&record, 0, sizeof(record));
    record.version = WKWDFX_LEDGER_VERSION;
    record.owner[0] = record.owner[1] = 1;
    strcpy(record.dir, dir);
    assert(WkwdfxWriteLedger(marker, &record, owner));
}

static size_t legacyJournalValue(unsigned char *out, unsigned long kind, unsigned long state,
                                 const char *dir, const WkwdfxRegValue *marker)
{
    WkwdfxPending p;

    memset(&p, 0, sizeof(p));
    p.version = WKWDFX_PENDING_VERSION;
    p.kind = kind;
    p.state = state;
    strcpy(p.dir, dir);
    if (marker) p.before[WKWDFX_MARKER] = p.after[WKWDFX_MARKER] = *marker;
    assert(WkwdfxPendingValid(&p) && WkwdfxPendingEncode(&p, out));
    return WkwdfxPendingSize(&p);
}

/* One 9x report over the given ledger, journal (kind 0: none) and file. */
static int legacyLine(const WkwdfxRegValue *ledger, unsigned long kind, unsigned long state,
                      const char *dir, const WkwdfxRegValue *marker, const char *file, const char *line)
{
    static unsigned char journal[sizeof(WkwdfxPending)];

    reset();
    nineX = extended = sourceMode = 1;
    legacyLedger = ledger;
    legacyFile = file;
    if (kind) {
        legacyJournal = journal;
        legacyJournalBytes = legacyJournalValue(journal, kind - 1, state, dir, marker);
    }
    assert(saveReport(destination) == 0);
    checkText();
    assert(!strstr(output, "KMDF.Ownership=recorded") && strstr(output, "KMDF.Route=off\r\n"));
    return line ? strstr(output, line) != NULL : !strstr(output, "KMDF.Legacy=");
}

static void kmdfNineX(void)
{
    static const char *const routes[] = {"microsoft", NULL, "own"};
    WkwdfxRegValue ledger, foreign;
    const unsigned long extract = WKWDFX_PENDING_EXTRACT + 1;
    unsigned i;

    legacyLedgerValue(&ledger, "", LEGACY_DIR);
    legacyLedgerValue(&foreign, "WdmKit", LEGACY_DIR);
    /* The route: microsoft, a missing Route value and a missing key are off,
     * a Wdf01000 registration notwithstanding; own stays own. */
    for (i = 0; i < 4; ++i) {
        reset();
        nineX = extended = sourceMode = 1;
        kmdfRegistration = 1;
        if (i < 3) configuredRoute = routes[i];
        if (i == 1) activeBuild = "x86-1";
        assert(saveReport(destination) == 0);
        assert(strstr(output, i == 2 ? "KMDF.Route=own\r\n" : "KMDF.Route=off\r\n"));
        assert(!strstr(output, "KMDF.Route=microsoft") && !strstr(output, "KMDF.Status="));
        /* The registration alone is not Setup's to remove. */
        assert(strstr(output, "KMDF.Legacy=kept\r\n"));
    }
    /* An eligible ledger: removable, and never "recorded" ownership. */
    assert(legacyLine(&ledger, 0, 0, NULL, NULL, NULL, "KMDF.Legacy=removable\r\n"));
    /* Beside a matching extraction journal, prepared and committed: removable. */
    for (i = WKWDFX_PENDING_PREPARED; i <= WKWDFX_PENDING_COMMITTED; ++i)
        assert(legacyLine(&ledger, extract, i, LEGACY_DIR, &ledger, NULL, "KMDF.Legacy=removable\r\n"));
    /* Beside a foreign pending journal: not removed. */
    assert(legacyLine(&ledger, extract, WKWDFX_PENDING_PREPARED, "C:\\WIN\\SYSTEM\\DRIVERS", &ledger,
                      NULL, "KMDF.Legacy=kept\r\n"));
    assert(legacyLine(&ledger, WKWDFX_PENDING_INSTALL + 1, WKWDFX_PENDING_PREPARED, LEGACY_DIR, &foreign,
                      NULL, "KMDF.Legacy=kept\r\n"));
    /* An eligible prepared extraction alone, and a foreign one alone. */
    assert(legacyLine(NULL, WKWDFX_PENDING_CAB_61 + 1, WKWDFX_PENDING_PREPARED, LEGACY_DIR, NULL, NULL,
                      "KMDF.Legacy=extraction\r\n"));
    assert(legacyLine(NULL, extract, WKWDFX_PENDING_PREPARED, "C:\\WIN\\SYSTEM\\DRIVERS", NULL, NULL,
                      "KMDF.Legacy=kept\r\n"));
    /* A ledger of another owner; extracted files with no records. */
    assert(legacyLine(&foreign, 0, 0, NULL, NULL, NULL, "KMDF.Legacy=kept\r\n"));
    assert(legacyLine(NULL, 0, 0, NULL, NULL, LEGACY_DIR "\\wdf01000.sys", "KMDF.Legacy=kept\r\n"));
    /* Nothing of the pair: no line. */
    assert(legacyLine(NULL, 0, 0, NULL, NULL, NULL, NULL));
    /* With no kit installed, a registration left behind still has its line. */
    for (i = 0; i < 2; ++i) {
        reset();
        nineX = extended = sourceMode = kitGone = 1;
        kmdfRegistration = !i;
        assert(saveReport(destination) == 0);
        assert((strstr(output, "KMDF.Legacy=kept\r\n") != NULL) == !i);
        assert(strstr(output, "KMDF.Legacy=") || i);
    }
}

static void adoptionFixture(int pe64, unsigned imports)
{
    unsigned char *opt = driver + 64 + 24;
    unsigned char *directory = opt + (pe64 ? 112 : 96);
    unsigned char *entry = driver + 452;

    reset();
    sourceMode = extended = 1;
    native = pe64;
    buildDriver(pe64);
    if (!imports) return;
    putDword(directory + 8, 0x1000 + 180);
    putDword(directory + 12, imports == 2 ? 20 : 40); /* No terminator in case 2. */
    putDword(entry + 12, 0x1000 + 220);
    memcpy(entry + 40, "wDfLdR.sYs", sizeof("wDfLdR.sYs"));
    if (imports == 3)
        putWord(driver + 64 + 4, pe64 ? HC_MACHINE_X86 : HC_MACHINE_AMD64);
}

static int adoptionField(unsigned ordinal, const char *field, const char *value)
{
    char line[160];
    sprintf(line, "\r\nWDM.Adoption.%u.%s=%s%s", ordinal, field,
            value ? value : "", value ? "\r\n" : "");
    return strstr(output, line) != NULL;
}

static void adoptionImages(int dump)
{
    unsigned imports;

    for (imports = 0; imports < 5; ++imports) {
        int kmdf = imports == 1;
        adoptionFixture(0, imports == 4 ? 1 : imports);
        imageChanges = imports == 4;
        configuredRoute = "own";
        activeBuild = "x86-1";
        assert(saveReport(destination) == 0 && vendorOpens == 1 && scans == 1 && !staleOpens);
        assert(adoptionField(0, "Binding", "current"));
        assert(adoptionField(0, "File", "ADOPT.SYS") == !imageChanges);
        assert(adoptionField(0, "Version", "1.2.3.4") == !imageChanges);
        assert(!adoptionField(0, "Converted", NULL));
        assert(adoptionField(0, "Kmdf", "1") == kmdf);
        assert(adoptionField(0, "Framework", "own") == kmdf);
        if (!kmdf) assert(!adoptionField(0, "Framework", NULL));
        if (imageChanges)
            assert(adoptionField(0, "Status", HcOmission(HC_CHANGED)));
        assert(adoptionField(1, "Binding", "stale or pending"));
        assert(adoptionField(1, "File", "STALE.SYS"));
        assert(!adoptionField(1, "Kmdf", NULL));
        assert(!adoptionField(1, "Framework", NULL));
        assert(!adoptionField(1, "Sha256", NULL));
        assert(!adoptionField(1, "Version", NULL));
        assert(!strstr(output, "C:\\WIN"));
        if (dump && imports == 1) fputs(output, stdout);
    }

    adoptionFixture(0, 1);
    importReadFails = 1;
    assert(saveReport(destination) == 0 && vendorOpens == 1 && scans == 1);
    assert(adoptionField(0, "Binding", "current"));
    assert(adoptionField(0, "Sha256", NULL));
    assert(adoptionField(0, "Kmdf", HcOmission(HC_READ_FAILED)));
    assert(!adoptionField(0, "Framework", NULL));
    if (dump) fputs(output, stdout);

    adoptionFixture(0, 1);
    adoptedLeaf = "PRIVATE\\INVALID.SYS";
    assert(saveReport(destination) == 0 && !vendorOpens && !scans);
    assert(adoptionField(0, "Status", HcOmission(HC_INVALID)));
    assert(!adoptionField(0, "File", NULL) && !strstr(output, adoptedLeaf));

    adoptionFixture(0, 1);
    markerType = REG_EXPAND_SZ;
    assert(saveReport(destination) == 0 && !vendorOpens && !scans);
    assert(adoptionField(0, "Status", HcOmission(HC_INVALID)));
    assert(!adoptionField(0, "File", NULL));

    adoptionFixture(0, 1);
    markerError = ERROR_ACCESS_DENIED;
    assert(saveReport(destination) == 0 && !vendorOpens && !scans);
    assert(adoptionField(0, "Status", HcOmission(HC_DENIED)));
    assert(!adoptionField(0, "File", NULL));
}

static void adoptionRoutes(void)
{
    static const struct {
        const char *configured, *boot, *pair, *pending;
        int changing, unready, legacy;
        const char *framework;
    } nt[] = {
        {"own", NULL, NULL, NULL, 0, 0, 0, "own"},
        {NULL, NULL, NULL, NULL, 0, 0, 1, "microsoft"},
        {NULL, NULL, NULL, NULL, 0, 0, 0, "not available: source missing"},
        {"own", "microsoft", NULL, NULL, 0, 0, 0, "microsoft"},
        {"microsoft", "own", NULL, NULL, 0, 0, 0, "own"},
        {"own", "own", "microsoft", NULL, 0, 0, 0, "microsoft"},
        {"own", "own", "own", "own", 0, 0, 0, "own"},
        {"own", "own", "own", "microsoft", 0, 0, 0, "not available: not yet observed"},
        {"own", NULL, NULL, NULL, 1, 0, 0, "not available: snapshot changed"},
        {"own", "own", NULL, NULL, 0, 1, 0, "not available: snapshot changed"},
        {"own", "own", "microsoft", NULL, 0, 2, 0, "not available: snapshot changed"},
        {"own", "off", NULL, NULL, 0, 0, 0, "not available: source missing"}
    };
    unsigned i;
    for (i = 0; i < sizeof(nt) / sizeof(*nt); ++i) {
        adoptionFixture(i % 3 == 2, 1);
        osMinor = i % 3;
        osBuild = osMinor == 0 ? 2195 : osMinor == 1 ? 2600 : 3790;
        configuredRoute = nt[i].configured;
        bootRoute = nt[i].boot;
        bootPair = nt[i].pair;
        pendingRoute = nt[i].pending;
        routeChanges = nt[i].changing;
        bootUnready = nt[i].unready == 1;
        decisionUnready = nt[i].unready == 2;
        kmdfRegistration = nt[i].legacy;
        activeBuild = configuredRoute ? (native ? "amd64-1" : "x86-1") : NULL;
        assert(saveReport(destination) == 0 && vendorOpens == 1 && scans == 1);
        assert(adoptionField(0, "Kmdf", "1"));
        assert(adoptionField(0, "Framework", nt[i].framework));
    }
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--adoptions")) {
        adoptionImages(1);
        return 0;
    }
    assert(argc == 1);
    allMissing();
    nativeSources();
    setupLogNames();
    ntLoaderCopies();
    nineXSources();
    alternateVxd();
    projections();
    kmdfRoutes();
    kmdfNineX();
    adoptionImages(0);
    adoptionRoutes();
    savedLogPrivacy();
    failedSources();
    projectionLimits();
    boundsAndPublish();
    puts("PASS hostctl_collect_test: read-only Win32 sources, report projections, bounds and publish");
    return 0;
}
