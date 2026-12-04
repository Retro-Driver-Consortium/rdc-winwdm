/* Platform adapter for WKW120.VXD and WKN51.VXD. It passes the services
 * in wkw120vxd.asm to WkW120VxdRun at Device_Init. Each VxD loads its library
 * and detectors from its own SYSTEM subfolder, WKW120 or WKN51, under
 * the Windows folder returned by the VMM's Get_Config_Directory.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "wkw120vxd.h"
#include "wkvercap.h"

/* wkw120vxd.asm's thunks, cdecl. */
void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags);
void WK_CDECL WkW120HeapFree(void *address, unsigned long flags);
long WK_CDECL WkW120PeldrLoadModuleEx(unsigned long *module, const char *file,
    unsigned long list, unsigned long flags);
long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list);
unsigned long WK_CDECL WkW120PeldrGetModuleHandle(const char *name);
long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list);
void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list);
long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list);
long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list);
const char *WK_CDECL WkW120ConfigDirectory(void);
void WK_CDECL WkW120Debug(const char *text);
long WK_CDECL WkW120RegOpenKey(unsigned long key, const char *subkey, unsigned long *result);
long WK_CDECL WkW120RegCloseKey(unsigned long key);
long WK_CDECL WkW120RegDeleteValue(unsigned long key, const char *name);
long WK_CDECL WkW120RegQueryValueEx(unsigned long key, const char *name, unsigned long *reserved,
    unsigned long *type, void *data, unsigned long *bytes);
long WK_CDECL WkW120RegSetValueEx(unsigned long key, const char *name, unsigned long reserved,
    unsigned long type, const void *data, unsigned long bytes);
long WK_CDECL WkW120RegFlushKey(unsigned long key);

#ifdef WK_N51_VXD
/* CONFIGMG.H, CONFIGMG.INC, CFG.H and VMMREG.H (record 0080). */
#define WKN51_CM_PROB_DEVLOADER_FAILED 2UL
#define WKN51_DN_HAS_PROBLEM 0x400UL
#define WKN51_CM_SETUP_DEVNODE_READY 0UL
#define WKN51_CM_REENUMERATE_NORMAL 0UL
#define WKN51_CM_REGISTRY_HARDWARE 0UL
#define WKN51_CM_REGISTRY_SOFTWARE 1UL
#define WKN51_REG_SZ 1UL

unsigned long WK_CDECL WkN51LocateDevNode(unsigned long *node, const char *id, unsigned long flags);
unsigned long WK_CDECL WkN51GetParent(unsigned long *parent, unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetChild(unsigned long *child, unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetSibling(unsigned long *sibling, unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51ReenumerateDevNode(unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51SetupDevNode(unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetDevNodeStatus(unsigned long *status, unsigned long *problem,
    unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetDevNodeKey(unsigned long node, const char *subkey, char *key,
    unsigned long bytes, unsigned long flags);
unsigned long WK_CDECL WkN51ReadRegistryValue(unsigned long node, const char *subkey, const char *name,
    unsigned long type, void *data, unsigned long *bytes, unsigned long flags);
unsigned long WK_CDECL WkN51CallAtAppyTime(void (WK_CDECL *handler)(unsigned long),
    unsigned long refData, unsigned long flags);

typedef struct {
    int FirstEdition;
    int Early;
} WKN51_PUBLICATION;

static int wkN51TablePublished, wkN51Publishing, wkN51EarlyPublished;
static const char *wkN51PublishedLibrary;
static int wkN51RetrySubmitted;
static int wkN51ReportDevNodes(const char *phase, unsigned long *root);
#endif

/* VMM.H: HEAPZEROINIT; VXDLDR.H: PELDR_LOADFLAG_KEEP_INIT and
 * PELDR_ERR_FILE_UNABLETOOPEN and PELDR_ERR_IMAGE_UNDEFINEDIMPORT
 * (0039, section 2; 0041, section 5). */
#define WKW120_HEAP_ZEROINIT 1UL     /* VMM.H, HEAPZEROINIT */
#define WKW120_PELDR_KEEP_INIT 4UL
#define WKW120_PELDR_UNDEFINEDIMPORT (-9L)
#define WKW120_PELDR_UNDEFINEDDLL (-12L)

#ifndef WK_N51_VXD
#define WKW120_PELDR_UNABLETOOPEN (-3L)

/* The kit's settings key and its values (0042, sections 4.1 and 4.5). */
#define WKW120_HKEY_LOCAL_MACHINE 0x80000002UL   /* VMM.H */
#define WKW120_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
#define WKW120_OPTION_VALUE "WdmApproximate"
#define WKW120_MARK_VALUE "LevelsPending"
#define WKW120_REG_DWORD 4UL    /* the registry's DWORD type (0042, section 4.1) */
#define WKW120_ERROR_MORE_DATA 234L   /* WINERROR.H: the value is longer than the buffer */
#define WKW120_ERROR_FILE_NOT_FOUND 2L /* WINERROR.H: no such value */

/* The mark to delete at Kernel32_Initialized, remembered when ReadOption
 * found it or wrote it (0042, section 4.5). */
static int wkMarkDelete;
static unsigned long wkUsbdTable;
static unsigned long wkPortClsTable;
#endif

/* The active supplement's SYSTEM subfolder, built once. */
static char wkFolder[256];
static int wkFolderReady;
#ifdef WK_N51_VXD
static char wkN51WindowsDirectory[sizeof(wkFolder) - 32 + 1];
#endif

/* Get_Config_Directory answers the Windows folder, with or without its
 * trailing backslash (vxd_plat.c's keepWindowsDirectory takes either); a
 * folder too long for the buffer leaves the path empty, so every load and
 * detection fails, logged, and nothing is registered. */
static int wkFolderOk;
static const char *wkSystemFolder(void)
{
    const char *dir;
    char *p;
    unsigned long n = 0;
    if (wkFolderReady) return wkFolderOk ? wkFolder : (const char *)0;
    wkFolderReady = 1;
    dir = WkW120ConfigDirectory();
    if (!dir || !dir[0]) return (const char *)0;
    while (dir[n]) ++n;
    if (n > sizeof(wkFolder) - 32) return (const char *)0;
#ifdef WK_N51_VXD
    /* VMM.H marks Get_Config_Directory as VMM_ICODE. The routed
     * callbacks can run after that service and its string are gone. */
    {
        unsigned long i;
        for (i = 0; i <= n; ++i) wkN51WindowsDirectory[i] = dir[i];
    }
#endif
    p = wkFolder;
    while (*dir) *p++ = *dir++;
    if (p == wkFolder || p[-1] != '\\') *p++ = '\\';
    *p++ = 'S'; *p++ = 'Y'; *p++ = 'S'; *p++ = 'T'; *p++ = 'E'; *p++ = 'M';
    *p++ = '\\';
#ifdef WK_N51_VXD
    *p++ = 'W'; *p++ = 'K'; *p++ = 'N'; *p++ = '5'; *p++ = '1';
#else
    *p++ = 'W'; *p++ = 'K'; *p++ = 'W'; *p++ = '1'; *p++ = '2'; *p++ = '0';
#endif
    *p++ = '\\';
    *p = 0;
    wkFolderOk = 1;
    return wkFolder;
}

static void wkPutNum(char **p, unsigned short number)
{
    char digits[5];
    int n = 0, i;
    do { digits[n++] = (char)('0' + (char)(number % 10)); number = (unsigned short)(number / 10); } while (number);
    while (n < 5) digits[n++] = '0';
    for (i = n - 1; i >= 0; --i) *(*p)++ = digits[i];
}

/* A detector's file name, WKDnnnnn.SYS, after the folder; 0 when the folder
 * is not known, so that nothing is loaded by a relative name. The folder is
 * at most 224 characters, so the 280 bytes of the callers' buffers hold it
 * with any of the names. */
static int wkDetectorPath(char *out, unsigned short number)
{
    const char *folder = wkSystemFolder();
    char *p = out;
    if (!folder) return 0;
    while (*folder) *p++ = *folder++;
    *p++ = 'W'; *p++ = 'K'; *p++ = 'D';
    wkPutNum(&p, number);
    *p++ = '.'; *p++ = 'S'; *p++ = 'Y'; *p++ = 'S';
    *p = 0;
    return 1;
}

/* Append the selected library's file name to the supplement folder. */
static int wkLibraryPath(char *out, const char *file)
{
    const char *folder = wkSystemFolder();
    char *p = out;
    unsigned long n = 0;
    if (!folder) return 0;
    while (file[n]) ++n;
    if (n > 40) return 0;
    while (*folder) *p++ = *folder++;
    while (*file) *p++ = *file++;
    *p = 0;
    return 1;
}

static void wkDebugHex(unsigned long value)
{
    static const char digits[] = "0123456789ABCDEF";
    char hex[11] = "0x00000000";
    int i;
    for (i = 9; i >= 2; --i) {
        hex[i] = digits[value & 15];
        value >>= 4;
    }
    WkW120Debug(hex);
}

#ifndef WK_N51_VXD
static void wkPortClsFailure(const char *operation, const char *target, long rc)
{
    WkW120Debug("WKW120: ");
    WkW120Debug(operation);
    WkW120Debug(" ");
    WkW120Debug(target);
    WkW120Debug(" failed, rc=");
    wkDebugHex((unsigned long)rc);
    WkW120Debug("\r\n");
}

static void wkReleaseClass(unsigned long module, const char *file, int report)
{
    long rc = WkW120PeldrFreeModule(module, 0);
    if (rc && report) wkPortClsFailure("_PELDR_FreeModule", file, rc);
}

/* Match the resident handle so a KEEP_INIT reference pins the image
 * that native imports use (0041, 4.9). The PortCls caller also needs
 * to distinguish a missing optional file from a failed bind. */
static unsigned long wkLoadSystemClass(unsigned long resident, const char *file, int *absent)
{
    static const char *const folders[] = { "SYSTEM32\\DRIVERS\\", "SYSTEM\\" };
    char path[280];
    const char *dir = WkW120ConfigDirectory();
    unsigned long length = 0;
    unsigned i;
    int unableToOpen = 1;

    if (absent) *absent = 0;
    if (dir) while (dir[length]) ++length;
    if (!length || length >= sizeof(path) - 32) {
        if (absent) wkPortClsFailure("building system path for", file, 0);
        return 0;
    }
    for (i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) {
        const char *src = dir;
        char *dst = path;
        unsigned long module = 0;
        long rc;
        while (*src) *dst++ = *src++;
        if (dst[-1] != '\\') *dst++ = '\\';
        src = folders[i];
        while (*src) *dst++ = *src++;
        src = file;
        while ((*dst++ = *src++) != 0) {}
        rc = WkW120PeldrLoadModuleEx(&module, path, 0, WKW120_PELDR_KEEP_INIT);
        if (rc == 0 && module) {
            if (!resident || resident == module) return module;
            if (absent) wkPortClsFailure("matching resident handle for", path, rc);
            wkReleaseClass(module, path, absent != 0);
        } else if (absent) {
            wkPortClsFailure("_PELDR_LoadModuleEx", path, rc);
        }
        if (rc != WKW120_PELDR_UNABLETOOPEN) unableToOpen = 0;
    }
    if (absent) *absent = !resident && unableToOpen;
    return 0;
}

static void wkAddUsbdAlias(int option)
{
    static const char *names[] = { "USBD_CreateConfigurationRequestEx" };
    static const unsigned short ordinals[] = { 0 };
    static void *addresses[1];
    unsigned long resident, native, fallback = 0, probe = 0, table = 0;
    void *address;
    char path[280];
    long rc;

    if (wkUsbdTable) return;
    resident = WkW120PeldrGetModuleHandle("usbd.sys");
    if (resident && WkW120PeldrGetProcAddress(resident, names[0], 0)) return;
    native = wkLoadSystemClass(resident, "USBD.SYS", 0);
    if (!native) return;
    if (WkW120PeldrGetProcAddress(native, names[0], 0) ||
        !wkLibraryPath(path, "WKDUSBD.SYS")) goto release;
    rc = WkW120PeldrLoadModule(&probe, path, 0);
    if (rc == 0) WkW120PeldrFreeModule(probe, 0);
    if (rc != WKW120_PELDR_UNDEFINEDIMPORT) goto release;

    address = WkW120PeldrGetProcAddress(native, "_USBD_CreateConfigurationRequestEx@8", 0);
    if (!address && option && resident && wkLibraryPath(path, WKW120_SUPPLEMENT)) {
        if (WkW120PeldrLoadModuleEx(&fallback, path, 0, WKW120_PELDR_KEEP_INIT) != 0)
            fallback = 0;
        if (fallback)
            address = WkW120PeldrGetProcAddress(fallback, "WkW120BuildUsbRequest", 0);
    }
    if (!address) goto release;

    addresses[0] = address;
    rc = WkW120PeldrAddExportTable(&table, "usbd.sys", 1, 1, 1, names, ordinals, addresses, 0);
    if (rc == 0 && table) {
        wkUsbdTable = table;
        WkW120Debug("WKW120: USBD configuration alias registered\r\n");
        return;
    }
    addresses[0] = 0;
    WkW120Debug("WKW120: USBD configuration alias registration failed\r\n");
release:
    if (fallback) WkW120PeldrFreeModule(fallback, 0);
    WkW120PeldrFreeModule(native, 0);
}

/* Resolve the native factory before the alias is visible. Keep every
 * reference for as long as the registered address can be called. */
static void wkAddPortClsAlias(int option)
{
    static const char *const files[] = { "KS.SYS", "DRMK.SYS", "PORTCLS.SYS" };
    static const char *const modules[] = { "ks.sys", "drmk.sys", "portcls.sys" };
    static const char *names[] = { "PcNewInterruptSync" };
    static const unsigned short ordinals[] = { 0 };
    static void *addresses[1];
    typedef long (WKW120_STDCALL *SET_FACTORY)(void *);
    SET_FACTORY setFactory;
    unsigned long classes[3] = { 0, 0, 0 }, supplement = 0, table = 0;
    unsigned long loaded = 0;
    void *factory;
    char path[280];
    long rc;
    int absent;

    if (!option || wkPortClsTable) return;
    while (loaded < sizeof(files) / sizeof(files[0])) {
        classes[loaded] = wkLoadSystemClass(WkW120PeldrGetModuleHandle(modules[loaded]),
            files[loaded], &absent);
        if (!classes[loaded] && !(loaded == 1 && absent)) goto failed;
        ++loaded;
    }

    factory = WkW120PeldrGetProcAddress(classes[2], names[0], 0);
    if (!factory) {
        wkPortClsFailure("_PELDR_GetProcAddress", "PORTCLS.SYS!PcNewInterruptSync", 0);
        goto failed;
    }
    if (!wkLibraryPath(path, WKW120_SUPPLEMENT)) {
        wkPortClsFailure("building supplement path for", WKW120_SUPPLEMENT, 0);
        goto failed;
    }
    rc = WkW120PeldrLoadModuleEx(&supplement, path, 0, WKW120_PELDR_KEEP_INIT);
    if (rc != 0 || !supplement) {
        wkPortClsFailure("_PELDR_LoadModuleEx", path, rc);
        supplement = 0;
        goto failed;
    }
    setFactory = (SET_FACTORY)WkW120PeldrGetProcAddress(supplement, "WkW120SetPortClsFactory", 0);
    if (!setFactory) {
        wkPortClsFailure("_PELDR_GetProcAddress", "WKW120.SYS!WkW120SetPortClsFactory", 0);
        goto failed;
    }
    addresses[0] = WkW120PeldrGetProcAddress(supplement, "W120_PcNewInterruptSync", 0);
    if (!addresses[0]) {
        wkPortClsFailure("_PELDR_GetProcAddress", "WKW120.SYS!W120_PcNewInterruptSync", 0);
        goto failed;
    }
    rc = setFactory(factory);
    if (rc != 0) {
        wkPortClsFailure("WkW120SetPortClsFactory", WKW120_SUPPLEMENT, rc);
        goto failed;
    }

    /* All three native export ordinal ranges end below 0x100 (0042, 4.12). */
    rc = WkW120PeldrAddExportTable(&table, modules[2], 1, 1, 0x100, names, ordinals, addresses, 0);
    if (rc == 0 && table) {
        wkPortClsTable = table;
        WkW120Debug("WKW120: PortCls interrupt synchronization alias registered, native=");
        wkDebugHex((unsigned long)factory);
        WkW120Debug(" registered=");
        wkDebugHex((unsigned long)addresses[0]);
        WkW120Debug("\r\n");
        return;
    }
    wkPortClsFailure("_PELDR_AddExportTable", files[2], rc);
    setFactory(0);
failed:
    addresses[0] = 0;
    if (supplement) wkReleaseClass(supplement, WKW120_SUPPLEMENT, 1);
    while (loaded) {
        --loaded;
        if (classes[loaded]) wkReleaseClass(classes[loaded], files[loaded], 1);
    }
    WkW120Debug("WKW120: PortCls interrupt synchronization alias registration failed\r\n");
}
#endif

static void *WK_CDECL wkAllocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    return WkW120HeapAllocate(bytes, WKW120_HEAP_ZEROINIT);
}

static void WK_CDECL wkFree(void *ctx, void *address)
{
    (void)ctx;
    if (address) WkW120HeapFree(address, 0);
}

#ifdef WK_N51_VXD
#include "wkn51detect.h"

typedef void *(WK_CDECL *WK51_LOOKUP)(unsigned, void *, const char *);
typedef void (WKW120_STDCALL *WK51_SET_LOOKUP)(WK51_LOOKUP);
typedef void (WKW120_STDCALL *WK51_POWER_SOURCE)(unsigned);
static WK51_POWER_SOURCE wkN51Power;
static void wkN51Log(const char *message, const char *name);

typedef struct {
    unsigned char AcLine, BatteryFlag, BatteryPercent, Reserved;
    unsigned long BatteryLife, BatteryFullLife;
} WK51_VPOWER_STATUS;
int WK_CDECL WkN51GetPowerStatus(WK51_VPOWER_STATUS *status);
long WK_CDECL WkN51RegisterPower(long (WK_CDECL *handler)(unsigned long, unsigned long),
    unsigned long priority);

/* Windows 98 DDK VPOWERD.INC and Me DDK vpowerd.h: only the power
 * status change callback reports the state of the AC line. */
static long WK_CDECL wkN51PowerEvent(unsigned long function, unsigned long flags)
{
    WK51_VPOWER_STATUS status;
    (void)flags;
    if (function == 7 && wkN51Power && WkN51GetPowerStatus(&status) && status.AcLine <= 1)
        wkN51Power(status.AcLine);
    return 0;  /* PR_SUCCESS: never veto a power transition */
}

static void *WK_CDECL wkN51Lookup(unsigned operation, void *lease, const char *name)
{
    const char *dir;
    char path[300], *end = path;
    unsigned long handle = (unsigned long)(size_t)lease;
    void **iat;
    long rc;
    switch (operation) {
    case WK51_NATIVE_DIRECTORY:
        return wkN51WindowsDirectory[0] ? wkN51WindowsDirectory : 0;
    case WK51_NATIVE_OPEN:
        dir = wkN51WindowsDirectory;
        if (!dir || !*dir || !name || !*name) return 0;
        while (*dir && end < path + sizeof(path) - 1) *end++ = *dir++;
        if (*dir || end > path + sizeof(path) - 9) return 0;
        if (end[-1] != '\\') *end++ = '\\';
        for (dir = "SYSTEM\\"; *dir; ++dir) *end++ = *dir;
        while (*name && end < path + sizeof(path) - 1) *end++ = *name++;
        if (*name) return 0;
        *end = 0;
        wkN51Log("companion file: ", path);
        rc = WkW120PeldrLoadModuleEx(&handle, path, 0, WKW120_PELDR_KEEP_INIT);
        if (rc || !handle) {
            static const char digits[] = "0123456789abcdef";
            char status[9];
            unsigned i;
            for (i = 0; i < sizeof(status) - 1; ++i)
                status[i] = digits[((unsigned long)rc >> (28 - i * 4)) & 15];
            status[i] = 0;
            wkN51Log("companion loader status: ", status);
            return 0;
        }
        return (void *)(size_t)handle;
    case WK51_NATIVE_FIND:
        if (!handle || !name) return 0;
        iat = WkW120PeldrGetProcAddress(handle, name, 0);
        return iat ? *iat : 0;
    case WK51_NATIVE_CLOSE:
        if (handle) WkW120PeldrFreeModule(handle, 0);
        return 0;
    }
    return 0;
}

static signed char wkN51Detection[WKN51_DETECTOR_COUNT];
static long wkReadDetection(unsigned short number);

static void wkN51Log(const char *message, const char *name)
{
    WkW120Debug("WKN51: ");
    WkW120Debug(message);
    WkW120Debug(name);
    WkW120Debug("\r\n");
}

/* Capture every answer before loading a library that the core can
 * register. Unknown is fatal for this table, including its platform gate. */
static int wkN51Prepare(WKW120_ENTRY *entry, int *firstEdition)
{
    long native = wkReadDetection(WKN51_NATIVE_NDIS);
    long safe;
    unsigned short i;
    if (native < 0) {
        wkN51Log("native gate could not be determined: ", "NdisMRegisterDevice");
        return 0;
    }
    safe = wkReadDetection(WKN51_SAFE_QUERY);
    if (safe < 0) {
        wkN51Log("detector failed: ", "NdisQueryBufferSafe");
        return 0;
    }
    if (!native) {
        long miniport = wkReadDetection(WKN50_MINIPORT);
        long imDevice = wkReadDetection(WKN50_IM_DEVICE);
        if (miniport < 0 || imDevice < 0) {
            wkN51Log("detector failed (could not be determined): ",
                miniport < 0 ? "NdisMRegisterMiniport" : "NdisIMRegisterDevice");
            return 0;
        }
        if (!miniport || !imDevice) {
            wkN51Log("native gate absent: ", !miniport ? "NdisMRegisterMiniport" : "NdisIMRegisterDevice");
            return 0;
        }
        if (safe) {
            wkN51Log("unexpected native gate present: ", "NdisQueryBufferSafe");
            return 0;
        }
        *entry = WkN50Entry;
        *firstEdition = 1;
    } else if (safe) {
        entry->Library = "WKN51M.SYS";
    }
    for (i = 0; i < entry->Count; ++i) {
        unsigned short detector = entry->Names[i].Detect;
        long answer = detector == WKN51_NATIVE_NDIS ? native : wkReadDetection(detector);
        if (answer < 0) {
            wkN51Log("detector failed: ", entry->Names[i].Name);
            return 0;
        }
        /* A native deregistration routine cannot consume our handle. */
        if (!native && detector == WKN50_DEREGISTER && answer) {
            wkN51Log("control pair differs from First Edition: ", entry->Names[i].Name);
            return 0;
        }
        wkN51Detection[detector - 1] = (signed char)answer;
    }
    return 1;
}
#endif

static long WK_CDECL wkLoad(void *ctx, const char *file, unsigned long *module)
{
    char path[280];
#ifdef WK_N51_VXD
    long rc;
    WK51_SET_LOOKUP setLookup;
#else
    (void)ctx;
#endif
    if (!wkLibraryPath(path, file)) {
        WkW120Debug("WKW120: the Windows folder is not known; nothing loaded\r\n");
        return -1;
    }
#ifdef WK_N51_VXD
    rc = WkW120PeldrLoadModuleEx(module, path, 0, WKW120_PELDR_KEEP_INIT);
    if (rc || !*module) return rc ? rc : -1;
    if (((const WKN51_PUBLICATION *)ctx)->FirstEdition) return 0;
    setLookup = (WK51_SET_LOOKUP)WkW120PeldrGetProcAddress(*module, "WkN51SetNativeLookup", 0);
    if (!setLookup || !WkW120PeldrGetProcAddress(*module, WKW120_SET_REGISTERED, 0)) {
        if (WkW120PeldrFreeModule(*module, 0) != 0)
            wkN51Log("could not release library: ", file);
        *module = 0;
        return -1;
    }
    setLookup(wkN51Lookup);
    wkN51Power = (WK51_POWER_SOURCE)WkW120PeldrGetProcAddress(*module, "WkN51PowerSource", 0);
    return 0;
#else
    return WkW120PeldrLoadModuleEx(module, path, 0, WKW120_PELDR_KEEP_INIT);
#endif
}

static void *WK_CDECL wkResolve(void *ctx, unsigned long module, const char *name)
{
    (void)ctx;
    return WkW120PeldrGetProcAddress(module, name, 0);
}

static long wkDetectorStatus(unsigned short number)
{
    char path[280];
    unsigned long module = 0;
    long rc;
    if (!wkDetectorPath(path, number)) return -1;
    rc = WkW120PeldrLoadModule(&module, path, 0);
    if (rc) return rc;
    if (!module) return -1;
    if (WkW120PeldrFreeModule(module, 0) != 0) {
#ifdef WK_N51_VXD
        wkN51Log("could not release detector: ", path);
        return -1;
#endif
    }
    return 0;
}

static long wkReadDetection(unsigned short number)
{
    long rc = wkDetectorStatus(number);
    if (rc == WKW120_PELDR_UNDEFINEDIMPORT) return 0;
    return rc == 0 ? 1 : -1;
}

static long WK_CDECL wkDetect(void *ctx, unsigned short number)
{
    (void)ctx;
#ifdef WK_N51_VXD
    if (!number || number > WKN51_DETECTOR_COUNT) return -1;
    return wkN51Detection[number - 1];
#else
    return wkReadDetection(number);
#endif
}

static long WK_CDECL wkAddTable(void *ctx, unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses)
{
    long rc;
#ifdef WK_N51_VXD
    const WKN51_PUBLICATION *publication = (const WKN51_PUBLICATION *)ctx;
    unsigned long root;

    /* The FE native array occupies ordinals 1 through 261. */
    if (publication->FirstEdition) ordinalBase = 0x1000;
    if (publication->Early) {
        /* CONFIGMG is still setting up devloaders. The normal tree walk
         * is a retry diagnostic and is only needed on the fallback path. */
        WkW120Debug("WKN51: Register_DevLoader publishing ndis.sys\r\n");
    } else {
        (void)wkN51ReportDevNodes("Device_Init before ndis.sys publication", &root);
        WkW120Debug("WKN51: Device_Init publishing ndis.sys\r\n");
    }
#else
    (void)ctx;
#endif
    rc = WkW120PeldrAddExportTable(table, module, functions, names, ordinalBase,
        nameList, ordinals, addresses, 0);
#ifdef WK_N51_VXD
    if (!rc && *table) {
        wkN51TablePublished = 1;
        wkN51EarlyPublished = publication->Early;
        WkW120Debug(publication->Early ? "WKN51: registered ndis.sys via Register_DevLoader\r\n" :
            "WKN51: registered ndis.sys via Device_Init\r\n");
    }
#endif
    return rc;
}

static long WK_CDECL wkRemoveTable(void *ctx, unsigned long table)
{
    (void)ctx;
    return WkW120PeldrRemoveExportTable(table, 0);
}

static long WK_CDECL wkFreeLibrary(void *ctx, unsigned long module)
{
    (void)ctx;
#ifdef WK_N51_VXD
    wkN51Power = 0;
#endif
    return WkW120PeldrFreeModule(module, 0);
}

static void WK_CDECL wkLog(void *ctx, const char *text)
{
    (void)ctx;
    WkW120Debug(text);
}

/* The option in force (0042, sections 4.1 and 4.5): the setting read by
 * WkVerCapOptIn's rule; with it on, the mark found ignores it for the start
 * (logged) and is deleted at Kernel32_Initialized, or the mark is written
 * and flushed first, the option answered 1 only when both succeeded. */
#ifdef WK_N51_VXD
static long WK_CDECL wkReadOption(void *ctx)
{
    (void)ctx;
    return 0;
}

void WK_CDECL WkW120VxdKernel32(void)
{
}
#else
static long WK_CDECL wkReadOption(void *ctx)
{
    unsigned long key = 0, type = 0, data = 0, size = 0;
    long rc;
    int option = 0;
    if (ctx) *(int *)ctx = 0;
    rc = WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KEY, &key);
    if (rc != 0 || !key) return 0;
    /* The size is the buffer's on the way in: a value longer than a DWORD
     * answers ERROR_MORE_DATA with its length, found but not understood. */
    size = sizeof(data);
    rc = WkW120RegQueryValueEx(key, WKW120_OPTION_VALUE, 0, &type, &data, &size);
    if (rc == 0 || rc == WKW120_ERROR_MORE_DATA) {
        unsigned notes = 0;
        option = WkVerCapOptIn(1, type, size, rc == 0 ? data : 0UL, &notes);
        if (notes)
            WkW120Debug("WKW120: WdmApproximate not understood; the option is off\r\n");
    }
    if (option) {
        type = 0; data = 0; size = sizeof(data);
        rc = WkW120RegQueryValueEx(key, WKW120_MARK_VALUE, 0, &type, &data, &size);
        if (rc == 0 || rc == WKW120_ERROR_MORE_DATA) {
            WkW120Debug("WKW120: LevelsPending found; the option is off for this start\r\n");
            option = 0;
            wkMarkDelete = 1;
        } else if (rc != WKW120_ERROR_FILE_NOT_FOUND) {
            /* A mark that cannot be read may be there: no recovery start is
             * lost by leaving the option off once. */
            WkW120Debug("WKW120: LevelsPending not read; the option is off for this start\r\n");
            option = 0;
        } else {
            data = 1;
            rc = WkW120RegSetValueEx(key, WKW120_MARK_VALUE, 0, WKW120_REG_DWORD, &data, 4);
            if (rc != 0) {
                WkW120Debug("WKW120: LevelsPending write failed; the option is off for this start\r\n");
                option = 0;
            } else {
                wkMarkDelete = 1;
                if (WkW120RegFlushKey(key) != 0) {
                    WkW120Debug("WKW120: LevelsPending flush failed; the option is off for this start\r\n");
                    option = 0;
                }
            }
        }
    }
    WkW120RegCloseKey(key);
    if (ctx) *(int *)ctx = option;
    return option ? 1 : 0;
}

/* Kernel32_Initialized: delete the mark and flush (0042, section 4.5). A
 * delete that fails leaves the mark, and a flush that fails leaves its
 * durable state uncertain, each logged. */
void WK_CDECL WkW120VxdKernel32(void)
{
    unsigned long key = 0;
    if (!wkMarkDelete) return;
    wkMarkDelete = 0;
    if (WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KEY, &key) != 0 || !key) return;
    if (WkW120RegDeleteValue(key, WKW120_MARK_VALUE) != 0)
        WkW120Debug("WKW120: LevelsPending delete failed\r\n");
    if (WkW120RegFlushKey(key) != 0)
        WkW120Debug("WKW120: LevelsPending flush failed\r\n");
    WkW120RegCloseKey(key);
}

#endif

#ifdef WK_AVS_9X
#include "wkavs9x.h"
#include "wkavs9x_names.h"
#include "ks_avstream_trace.h"

typedef char WK_AVS_LEASE_CAPACITY[(sizeof(wkAvsNames) / sizeof(wkAvsNames[0]) <= WK_AVS_9X_LEASES) ? 1 : -1];
typedef void *(WKW120_STDCALL *WK_AVS_PROVIDER)(const char *);
typedef void *(WK_CDECL *WK_AVS_DETECTOR)(void);
static WK_AVS_PROVIDER wkAvsProvider;
WK_AVS_DETECTOR WK_CDECL WkW120PeldrGetEntryPoint(unsigned long module);

static int wkAvsNameEqual(const char *a, const char *b, int fold)
{
    unsigned x, y;
    do {
        x = (unsigned char)*a++;
        y = (unsigned char)*b++;
        if (fold) {
            if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
            if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        }
        if (x != y) return 0;
    } while (x);
    return 1;
}

static long wkAvsLoadDetector(unsigned short number, unsigned long *handle)
{
    char path[280];
    if (!wkDetectorPath(path, number)) return -1;
    return WkW120PeldrLoadModuleEx(handle, path, 0, WKW120_PELDR_KEEP_INIT);
}

static int WK_CDECL wkAvsResolve(const char *module, const char *name, unsigned long *leases, void **out)
{
    unsigned i;
    *out = (void *)0;
    for (i = 0; i < sizeof(wkAvsNames) / sizeof(wkAvsNames[0]); ++i) {
        WK_AVS_DETECTOR entry;
        if (!wkAvsNameEqual(module, wkAvsNames[i].Module, 1) ||
            !wkAvsNameEqual(name, wkAvsNames[i].Name, 0)) continue;
        if (!leases[i]) {
            unsigned long handle = 0;
            long rc = wkAvsLoadDetector(wkAvsNames[i].Detect, &handle);
            if (rc == WKW120_PELDR_UNDEFINEDIMPORT && wkAvsNames[i].Alias)
                rc = wkAvsLoadDetector(wkAvsNames[i].Alias, &handle);
            if (rc == WKW120_PELDR_UNDEFINEDIMPORT) return 0;
            if (rc || !handle) return -1;
            leases[i] = handle;
        }
        entry = WkW120PeldrGetEntryPoint(leases[i]);
        if (!entry) return -1;
        *out = entry();
        return *out ? 1 : -1;
    }
    return -1;
}

static void WK_CDECL wkAvsRelease(unsigned long *leases)
{
    unsigned i;
    for (i = 0; i < WK_AVS_9X_LEASES; ++i) {
        if (leases[i] && WkW120PeldrFreeModule(leases[i], 0))
            WkW120Debug("WKW120: could not release AVStream detector\r\n");
        leases[i] = 0;
    }
}

static void *WK_CDECL wkAvsPrivateKs(const char *name)
{
    return wkAvsProvider(name);
}

static const WK_AVS_9X_API *WK_CDECL wkAvsApi(unsigned abi)
{
    static const WK_AVS_9X_API api = { wkAvsResolve, wkAvsRelease, wkAvsPrivateKs, WkW120Debug };
    return abi == WK_AVS_9X_ABI ? &api : (const WK_AVS_9X_API *)0;
}

static long WK_CDECL wkAvsLoad(void *ctx, const char *file, unsigned long *module)
{
    long rc;
    (void)file;
    rc = wkLoad(ctx, WKW120_SUPPLEMENT, module);
    if (rc || !*module) return rc ? rc : -1L;
    wkAvsProvider = (WK_AVS_PROVIDER)wkResolve(ctx, *module, "WkW120AvsAddress");
    if (wkAvsProvider) {
        WKW120_INITIALIZER initialize = (WKW120_INITIALIZER)wkResolve(ctx, *module, "WkW120Initialize");
        if (initialize && !initialize()) return 0;
    }
    wkFreeLibrary(ctx, *module);
    *module = 0;
    return -1L;
}

static void *WK_CDECL wkAvsExport(void *ctx, unsigned long module, const char *name)
{
    (void)ctx;
    (void)module;
    return wkAvsNameEqual(name, "WkAvs9xApi", 0) ? (void *)wkAvsApi : (void *)0;
}

static long WK_CDECL wkAvsDetect(void *ctx, unsigned short number)
{
    long rc = wkDetectorStatus(number);
    (void)ctx;
    WkAvsTraceValue("WKW120: AVStream bridge detector status=0x", rc);
    /* VXDLDR.H distinguishes an undefined DLL from an undefined import.
     * An absent private module is also safe to supply. */
    if (rc == WKW120_PELDR_UNDEFINEDDLL || rc == WKW120_PELDR_UNDEFINEDIMPORT)
        return 0;
    return rc == 0 ? 1 : -1;
}

/* Publish one private entry only after the normal WDM registration. Its
 * rollback releases its own reference and leaves WDM's tables alone. */
static void wkInstallAvsProbe(void)
{
    static const WKW120_NAME name = { "WkAvs9xApi", WK_AVS_9X_GATE_DETECT, 0, -1 };
    static const WKW120_ENTRY entry = { WK_AVS_9X_MODULE, "AVStream probe", 0, &name, 1 };
    static const WKW120_LOADER loader = {
        (void *)0, wkAllocate, wkFree, wkAvsLoad, wkAvsExport, wkAvsDetect,
        wkAddTable, wkRemoveTable, wkFreeLibrary, wkLog, 0
    };
    WkW120VxdRun(&loader, &entry, 1);
#ifdef WK_AVS_QEMU_TRACE
    WkAvsTraceValue("WKW120: AVStream bridge recheck status=0x",
                    wkDetectorStatus(WK_AVS_9X_GATE_DETECT));
#endif
}
#endif

#ifdef WK_N51_VXD
static int wkN51DevloaderFailed(unsigned long node)
{
    unsigned long status, problem;

    return WkN51GetDevNodeStatus(&status, &problem, node, 0) == 0 &&
        (status & WKN51_DN_HAS_PROBLEM) && problem == WKN51_CM_PROB_DEVLOADER_FAILED;
}

static int wkN51NetDevNode(unsigned long node)
{
    char className[4];
    unsigned long bytes = sizeof(className);

    if (WkN51ReadRegistryValue(node, 0, "Class", WKN51_REG_SZ, className, &bytes,
            WKN51_CM_REGISTRY_HARDWARE) != 0 || bytes != sizeof(className))
        return 0;
    return (className[0] == 'N' || className[0] == 'n') &&
        (className[1] == 'E' || className[1] == 'e') &&
        (className[2] == 'T' || className[2] == 't') && !className[3];
}

/* Use the parent links so even a deep device tree needs no extra stack. */
static unsigned long wkN51NextDevNode(unsigned long node, unsigned long root)
{
    unsigned long next;
    if (WkN51GetChild(&next, node, 0) == 0) return next;
    while (node != root) {
        if (WkN51GetSibling(&next, node, 0) == 0) return next;
        if (WkN51GetParent(&next, node, 0) != 0) break;
        node = next;
    }
    return 0;
}

static int wkN51ReportDevNodes(const char *phase, unsigned long *root)
{
    unsigned long node, failed = 0, net = 0;
    unsigned long result = WkN51LocateDevNode(root, 0, 0);

    WkW120Debug("WKN51: ");
    WkW120Debug(phase);
    if (result != 0) {
        WkW120Debug(": CONFIGMG root unavailable, result ");
        wkDebugHex(result);
        WkW120Debug("\r\n");
        return 0;
    }
    for (node = wkN51NextDevNode(*root, *root); node; node = wkN51NextDevNode(node, *root)) {
        if (!wkN51DevloaderFailed(node)) continue;
        ++failed;
        if (wkN51NetDevNode(node)) ++net;
    }
    WkW120Debug(": Problem-02 devnodes ");
    wkDebugHex(failed);
    WkW120Debug(", Net ");
    wkDebugHex(net);
    WkW120Debug("\r\n");
    return 1;
}

static int wkN51HasNtDriver(unsigned long node)
{
    char driver[260];
    unsigned long bytes = sizeof(driver);

    return WkN51ReadRegistryValue(node, 0, "NTMPDriver", WKN51_REG_SZ, driver, &bytes,
        WKN51_CM_REGISTRY_SOFTWARE) == 0 && bytes > 1 && bytes <= sizeof(driver) &&
        driver[0] && !driver[bytes - 1];
}

static void wkN51LogRetryResult(const char *action, const char *key, unsigned long result)
{
    WkW120Debug("WKN51: ");
    WkW120Debug(action);
    WkW120Debug(" for ");
    WkW120Debug(key);
    WkW120Debug(", CONFIGRET ");
    wkDebugHex(result);
}

static int wkN51RetryStatus(const char *action, const char *key, unsigned long node)
{
    unsigned long status, problem;
    unsigned long result = WkN51GetDevNodeStatus(&status, &problem, node, 0);
    int failed = result == 0 && (status & WKN51_DN_HAS_PROBLEM) &&
        problem == WKN51_CM_PROB_DEVLOADER_FAILED;

    wkN51LogRetryResult(action, key, result);
    WkW120Debug(", Problem 02 still present: ");
    if (result != 0)
        WkW120Debug("unknown\r\n");
    else {
        WkW120Debug(failed ? "yes" : "no");
        WkW120Debug(", DN status ");
        wkDebugHex(status);
        WkW120Debug("\r\n");
    }
    return failed;
}

static void WK_CDECL wkN51RetryDevNodes(unsigned long refData)
{
    unsigned long root, node, next, result, parent;
    char key[260];
    (void)refData;

    if (!wkN51ReportDevNodes("appy time before retry", &root)) return;
    for (node = wkN51NextDevNode(root, root); node; node = next) {
        /* Get the next link before setup can call back into a driver. */
        next = wkN51NextDevNode(node, root);
        if (!wkN51DevloaderFailed(node) || !wkN51NetDevNode(node) || !wkN51HasNtDriver(node))
            continue;
        key[0] = 0;
        result = WkN51GetDevNodeKey(node, 0, key, sizeof(key), WKN51_CM_REGISTRY_HARDWARE);
        if (result != 0 || !key[0]) {
            WkW120Debug("WKN51: could not get registry key for Net devnode ");
            wkDebugHex(node);
            WkW120Debug(", result ");
            wkDebugHex(result);
            WkW120Debug("\r\n");
            continue;
        }
        key[sizeof(key) - 1] = 0;
        /* READY asks CONFIGMG to reenable the installed problem devnode. */
        result = WkN51SetupDevNode(node, WKN51_CM_SETUP_DEVNODE_READY);
        wkN51LogRetryResult("stage 1 READY", key, result);
        WkW120Debug("\r\n");
        if (!wkN51RetryStatus("stage 1 status", key, node)) continue;

        result = WkN51GetParent(&parent, node, 0);
        wkN51LogRetryResult("stage 2 Get_Parent", key, result);
        WkW120Debug("\r\n");
        if (result == 0) {
            /* NORMAL requests asynchronous enumeration in this DDK. */
            result = WkN51ReenumerateDevNode(parent, WKN51_CM_REENUMERATE_NORMAL);
            wkN51LogRetryResult("stage 2 Reenumerate_DevNode", key, result);
            WkW120Debug("\r\n");
        }
        (void)wkN51RetryStatus("stage 2 status", key, node);
    }
}

void WK_CDECL WkN51InitComplete(void)
{
    unsigned long result;

    if (!wkN51TablePublished || wkN51RetrySubmitted) return;
    if (wkN51EarlyPublished) return;
    /* CONFIGMG can call back inline. Consume the boot's pass first. */
    wkN51RetrySubmitted = 1;
    result = WkN51CallAtAppyTime(wkN51RetryDevNodes, 0, 0);
    WkW120Debug("WKN51: CONFIGMG appy-time queue result ");
    wkDebugHex(result);
    WkW120Debug("\r\n");
}

void WK_CDECL WkN51Publish(int early)
{
    WKW120_ENTRY entry = WkW120Entries[0];
    WKN51_PUBLICATION publication;
    const WKW120_LOADER loader = {
        &publication, wkAllocate, wkFree, wkLoad, wkResolve, wkDetect,
        wkAddTable, wkRemoveTable, wkFreeLibrary, wkLog, wkReadOption
    };

    if (wkN51TablePublished || wkN51Publishing) return;
    wkN51Publishing = 1;
    publication.FirstEdition = 0;
    publication.Early = early;
    if (wkN51Prepare(&entry, &publication.FirstEdition)) {
        wkN51Log("selected library: ", entry.Library);
        WkW120VxdRun(&loader, &entry, 1);
        if (wkN51TablePublished) wkN51PublishedLibrary = entry.Library;
    }
    wkN51Publishing = 0;
}

#ifdef WK_N51_VXD_TEST
void WK_CDECL WkN51TestResetPublication(void)
{
    wkN51Power = 0;
    wkN51TablePublished = wkN51EarlyPublished = wkN51RetrySubmitted = 0;
    wkN51PublishedLibrary = 0;
}
#endif
#endif

void WK_CDECL WkW120VxdDeviceInit(void)
{
#ifdef WK_N51_VXD
    WkW120Debug("WKN51: Device_Init\r\n");
    WkN51Publish(0);
    if (!wkN51TablePublished)
        WkW120Debug("WKN51: Device_Init did not publish ndis.sys\r\n");
    if (wkN51Power) {
        wkN51PowerEvent(7, 0);
        if (WkN51RegisterPower(wkN51PowerEvent, 0x80000000UL) != 0)
            wkN51Log("could not register power callback: ", wkN51PublishedLibrary);
    }
#else
    int option = 0;
    const WKW120_LOADER loader = {
        &option, wkAllocate, wkFree, wkLoad, wkResolve, wkDetect,
        wkAddTable, wkRemoveTable, wkFreeLibrary, wkLog, wkReadOption
    };
    WkW120Debug("WKW120: Device_Init\r\n");
    WkW120VxdRun(&loader, WkW120Entries, WkW120EntryCount);
    wkAddUsbdAlias(option);
    wkAddPortClsAlias(option);
#ifdef WK_AVS_9X
    wkInstallAvsProbe();
#endif
#endif
}
