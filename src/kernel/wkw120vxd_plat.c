/* Platform adapter for WKW120.VXD and WKN51.VXD. It passes the services
 * in wkw120vxd.asm to WkW120VxdRun at Device_Init. Each VxD loads its library
 * and detectors from its own SYSTEM subfolder, WKW120 or WKN51, under
 * the Windows folder returned by the VMM's Get_Config_Directory.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <limits.h>
#include <stddef.h>
#include "wkw120vxd.h"
#include "wkvercap.h"
#include "wkavs9x.h"
#if defined(WK_N51_VXD) && (!defined(WK_N51_VXD_TEST) || defined(WK_N51_DIAG_TEST))
#define WK_N51_DIAG
#include "wkw120vxd_types.h"
#ifdef _MSC_VER
typedef unsigned __int64 ULONGLONG;
#else
typedef unsigned long long ULONGLONG;
#endif
#define NTAPI WKW120_STDCALL
#include "wk_diag_table.h"
#undef NTAPI
#endif
#ifndef WK_N51_VXD
#include "wkw120cold.h"
#include "../rt/rtsha256.h"
#include "wklog.h"
#include "wklogfile.h"
#include "wkw120vxd_types.h"
#include "wk_diag_snapshot.h"
#include "wk_evlog.h"
#include "vxd_kmdf.h"
#endif
#include "ks_avstream_trace.h"
#include "wkwdfx_ledger.h"
#include "wkwdfx_image.h"

#if !defined(WK_N51_VXD) && (defined(_MSC_VER) || defined(WKW120_PLAT_TEST))
#define WKW120_600_PLATFORM
#endif

/* wkw120vxd.asm's thunks, cdecl. */
void *WK_CDECL WkW120HeapAllocate(unsigned long bytes, unsigned long flags);
void WK_CDECL WkW120HeapFree(void *address, unsigned long flags);
long WK_CDECL WkW120PeldrLoadModuleEx(unsigned long *module, const char *file,
    unsigned long list, unsigned long flags);
long WK_CDECL WkW120PeldrLoadModule(unsigned long *module, const char *file, unsigned long list);
#ifndef WK_N51_VXD
void *WK_CDECL WkW120PeldrGetEntryPoint(unsigned long module);
unsigned long WK_CDECL WkW120MaskInterrupts(void);
void WK_CDECL WkW120RestoreInterrupts(unsigned long flags);
#endif
unsigned long WK_CDECL WkW120PeldrGetModuleHandle(const char *name);
long WK_CDECL WkW120PeldrFreeModule(unsigned long module, unsigned long list);
void *WK_CDECL WkW120PeldrGetProcAddress(unsigned long module, const char *name, unsigned long list);
long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list);
long WK_CDECL WkW120PeldrRemoveExportTable(unsigned long table, unsigned long list);
const char *WK_CDECL WkW120ConfigDirectory(void);
unsigned long WK_CDECL WkW120VmmVersion(void);
void WK_CDECL WkW120Debug(const char *text);
#ifndef WK_N51_VXD
void WK_CDECL WkW120OutDebugString(const char *text);
void WK_CDECL WkW120DebugPort(const char *text);
void WK_CDECL WkW120DebugPair(const char *portText, const char *ringText);
void WK_CDECL WkW120DebugPath(const char *prefix, const char *path, const char *suffix);
#endif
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
#define WKN51_CM_REGISTRY_HARDWARE 0UL
#define WKN51_REG_SZ 1UL

unsigned long WK_CDECL WkN51LocateDevNode(unsigned long *node, const char *id, unsigned long flags);
unsigned long WK_CDECL WkN51GetParent(unsigned long *parent, unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetChild(unsigned long *child, unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetSibling(unsigned long *sibling, unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51GetDevNodeStatus(unsigned long *status, unsigned long *problem,
    unsigned long node, unsigned long flags);
unsigned long WK_CDECL WkN51ReadRegistryValue(unsigned long node, const char *subkey, const char *name,
    unsigned long type, void *data, unsigned long *bytes, unsigned long flags);

typedef struct {
    int FirstEdition;
    int Early;
    unsigned long OrdinalBase;
} WKN51_PUBLICATION;

static int wkN51TablePublished, wkN51Publishing;
static const char *wkN51PublishedLibrary;
static void wkN51ReportDevNodes(const char *phase);
const char *WK_CDECL WkN51ProfileString(const char *section, const char *key);
#endif

static int wkExactName(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* VMM.H: HEAPZEROINIT; VXDLDR.H: PELDR_LOADFLAG_KEEP_INIT and
 * PELDR_ERR_FILE_UNABLETOOPEN, PELDR_ERR_IMAGE_UNDEFINEDIMPORT and
 * PELDR_ERR_IMAGE_UNDEFINEDDLL
 * (0039, section 2; 0041, section 5). */
#define WKW120_HEAP_ZEROINIT 1UL     /* VMM.H, HEAPZEROINIT */
#define WKW120_PELDR_KEEP_INIT 4UL
#define WKW120_PELDR_UNDEFINEDIMPORT (-9L)
#define WKW120_PELDR_UNDEFINEDDLL (-12L)

#ifndef WK_N51_VXD
#include "wdxp9xversion.h"
#include "wdxpcmbus.h"
#include "wdxp9xpages.h"
#include "wkw120vxd_pci.h"

unsigned long WK_CDECL WkW120PageReserve(unsigned long, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120PageCommit(unsigned long, unsigned long, unsigned long,
                                       unsigned long, unsigned long);
unsigned long WK_CDECL WkW120PageFree(unsigned long, unsigned long);
unsigned long WK_CDECL WkW120PageCommitPhys(unsigned long, unsigned long, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120PageDecommit(unsigned long, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120LinPageLock(unsigned long, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120LinPageUnLock(unsigned long, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120PageModifyPermissions(unsigned long, unsigned long, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120SupervisorWriteProtect(void);
unsigned long WK_CDECL WkW120AllocatePages(unsigned long, unsigned long, unsigned long, unsigned long,
                                           unsigned long, unsigned long, unsigned long *, unsigned long);
static WK_XP_9X_PAGES wkPageServices = {
    WkW120PageReserve, WkW120PageCommit, WkW120PageFree, WkW120PageCommitPhys,
    WkW120PageDecommit, WkW120LinPageLock, WkW120LinPageUnLock,
    WkW120PageModifyPermissions, WkW120SupervisorWriteProtect, WkW120AllocatePages, 0
};

/* The supplement's MmBadPointer cell (its Wk600BadPointer, which
 * WkW120CanSupply98 reads): VMM.H _PageReserve(PR_SYSTEM, 1, PR_FIXED), one
 * uncommitted page kept in the VxD across supplement reloads. Without the
 * reservation the cell keeps NULL and the supplement withholds the name;
 * the cell is never written with NULL. */
static unsigned long wkBadPointer;

int WkW120PublishBadPointer(void **cell)
{
    if (!cell) return 0;
    if (!wkBadPointer) {
        unsigned long page = WkW120PageReserve(0x80080000UL, 1, 0x00000008UL);
        if (page && page != 0xffffffffUL) wkBadPointer = page;
    }
    if (!wkBadPointer) return 0;
    *cell = (void *)wkBadPointer;
    return 1;
}

unsigned long WK_CDECL WkW120TestDebugInstalled(void);
unsigned long WK_CDECL WkW120CmLocate(unsigned long *, const char *, unsigned long);
unsigned long WK_CDECL WkW120CmId(unsigned long, char *, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120CmChild(unsigned long *, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120CmSibling(unsigned long *, unsigned long, unsigned long);
unsigned long WK_CDECL WkW120CmParent(unsigned long *, unsigned long, unsigned long);
static const WK_XP_CM_TREE wkCmTree = {
    WkW120CmLocate, WkW120CmId, WkW120CmChild, WkW120CmSibling, WkW120CmParent
};

static int WK_CDECL wkCmBusSource(WK_XP_CM_VISIT visit, void *context)
{
    return WkXpCmWalk(&wkCmTree, visit, context);
}

static int wkVersionQualified, wkLaterVersionQualified, wkPageQueryQualified, wkOemQualified, wkBusQualified;
static int wkUncachedQualified;
static int wkCmBusBound;
static unsigned long wkKernel, wkHal;

/* The resident system modules can be queried without acquiring a reference
 * to an arbitrary driver. Some PELDR profiles expose these namespaces only
 * to imports, in which case the existing scoped lookup remains in use. */
static void *WK_CDECL wkNativeExport(const char *name)
{
    void *address = wkKernel ? WkW120PeldrGetProcAddress(wkKernel, name, 0) : 0;
    return address ? address : wkHal ? WkW120PeldrGetProcAddress(wkHal, name, 0) : 0;
}

static int wkFindSystemExports(void)
{
    wkKernel = WkW120PeldrGetModuleHandle("ntoskrnl.exe");
    if (wkKernel && !WkW120PeldrGetProcAddress(wkKernel, "KeInitializeEvent", 0))
        wkKernel = 0;
    wkHal = WkW120PeldrGetModuleHandle("hal.dll");
    if (wkHal && (wkHal == wkKernel ||
                  !WkW120PeldrGetProcAddress(wkHal, "HalGetBusData", 0)))
        wkHal = 0;
    return wkKernel != 0 || wkHal != 0;
}

typedef unsigned long (WK_CDECL *WK_W120_COPY_PTES)(unsigned long, unsigned long,
                                                    unsigned long *, unsigned long);
unsigned long WK_CDECL WkW120CopyPageTable(unsigned long page, unsigned long count,
                                            unsigned long *entries, unsigned long flags);

#define WKW120_PELDR_UNABLETOOPEN (-3L)

/* The kit's settings key and its values (0042, sections 4.1 and 4.5). */
#define WKW120_HKEY_LOCAL_MACHINE 0x80000002UL   /* VMM.H */
#define WKW120_KEY WKWDFX_PENDING_KEY
#define WKW120_OPTION_VALUE "WdmApproximate"
#define WKW120_MARK_VALUE "LevelsPending"
#define WKW120_REG_BINARY 3
#define WKW120_KMDF_VALUE "KmdfFiles"  /* WKWDFX writes this after installing the pair */
#define WKW120_REG_SZ 1UL
#define WKW120_REG_DWORD 4UL    /* the registry's DWORD type (0042, section 4.1) */
#define WKW120_ERROR_MORE_DATA 234L   /* WINERROR.H: the value is longer than the buffer */
#define WKW120_ERROR_FILE_NOT_FOUND 2L /* WINERROR.H: no such value */

/* The mark to delete at Kernel32_Initialized, remembered when ReadOption
 * found it or wrote it (0042, section 4.5). */
static int wkMarkDelete;
static int wkKmdfOption;
static unsigned long wkUsbdTable;
static unsigned long wkPortClsTable;
#endif

/* The active supplement's SYSTEM subfolder, built once. */
static char wkFolder[256];
static int wkFolderReady;
#ifdef WK_N51_VXD
static char wkN51WindowsDirectory[WK_AVS_9X_CONFIG_DIRECTORY_MAX + 1];
static char wkN51NdisLevel[8];           /* record 0119, section 4.8 */
#else
static char wkLogWindowsDirectory[sizeof(wkFolder) - 32 + 2];
#endif
#ifdef WK_AVS_9X
static char wkAvsWindowsDirectory[sizeof(wkFolder) - 32 + 1];
#endif

#ifndef WK_N51_VXD
/* The system's ANSI code page from the registry, 0 when it cannot be read. */
static unsigned long wkAcp(void)
{
    unsigned long key = 0, type = 0, bytes = 8, value = 0, i;
    char text[8];
    if (WkW120RegOpenKey(0x80000002UL, "System\\CurrentControlSet\\Control\\Nls\\CodePage", &key))
        return 0;
    if (!WkW120RegQueryValueEx(key, "ACP", 0, &type, text, &bytes) && type == 1 &&
        bytes >= 2 && bytes <= sizeof(text) && !text[bytes - 1]) {
        for (i = 0; i + 1 < bytes && text[i] >= '0' && text[i] <= '9'; ++i)
            value = value * 10 + (unsigned long)(text[i] - '0');
        if (i + 1 != bytes) value = 0;
    }
    WkW120RegCloseKey(key);
    return value;
}
#endif

/* Whether the last character of the folder is a backslash. The last byte
 * is a backslash for a character of a double-byte code page whose trail
 * byte is 0x5C as well (Shift-JIS 0x83 0x5C), so a folder with bytes
 * above 0x80 is read character by character with the lead bytes of the
 * system's code page (932: 81-9F and E0-FC; 936, 949 and 950: 81-FE).
 * Where the code page is not known the last byte decides, as it does for
 * a folder of single-byte characters only. */
static int wkTrailingSeparator(const char *dir, unsigned long n)
{
    unsigned long i, last = 0, acp = 0;
    int high = 0;
    if (!n || (unsigned char)dir[n - 1] != 0x5c) return 0;
    for (i = 0; i < n; ++i)
        if ((unsigned char)dir[i] >= 0x81) high = 1;
    if (!high) return 1;
#ifndef WK_N51_VXD
    acp = wkAcp();
#endif
    if (acp != 932 && acp != 936 && acp != 949 && acp != 950) return 1;
    for (i = 0; i < n; ) {
        unsigned char c = (unsigned char)dir[i];
        int lead = acp == 932 ? ((c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc)) :
                                (c >= 0x81 && c <= 0xfe);
        last = i;
        i += (lead && i + 1 < n) ? 2 : 1;
    }
    return last == n - 1;
}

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
    if (n > WK_AVS_9X_CONFIG_DIRECTORY_MAX) return (const char *)0;
#ifdef WK_N51_VXD
    /* VMM.H marks Get_Config_Directory as VMM_ICODE. The routed
     * callbacks can run after that service and its string are gone. */
    {
        unsigned long i;
        for (i = 0; i <= n; ++i) wkN51WindowsDirectory[i] = dir[i];
    }
#endif
#ifdef WK_AVS_9X
    /* Get_Config_Directory is an initialization service (VMM.H). Its bytes
     * are kept for the image routes and for the stub, which converts them
     * before interpreting any trailing separator. */
    {
        unsigned long i;
        for (i = 0; i <= n; ++i) wkAvsWindowsDirectory[i] = dir[i];
    }
#endif
    p = wkFolder;
    while (*dir) *p++ = *dir++;
    if (p == wkFolder || !wkTrailingSeparator(wkFolder, (unsigned long)(p - wkFolder)))
        *p++ = '\\';
#ifndef WK_N51_VXD
    /* Keep the Windows prefix for task time, after VMM_ICODE is gone. */
    {
        size_t i, bytes = (size_t)(p - wkFolder);
        if (bytes < sizeof(wkLogWindowsDirectory) && bytes <= 200) {
            for (i = 0; i < bytes; ++i) wkLogWindowsDirectory[i] = wkFolder[i];
            wkLogWindowsDirectory[bytes] = 0;
        } else
            wkLogWindowsDirectory[0] = 0;
    }
#endif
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

static void wkFormatHex(char *hex, unsigned long value)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;
    hex[0] = '0';
    hex[1] = 'x';
    hex[10] = 0;
    for (i = 9; i >= 2; --i) {
        hex[i] = digits[value & 15];
        value >>= 4;
    }
}

static void wkDebugHex(unsigned long value)
{
    char hex[11];
    wkFormatHex(hex, value);
    WkW120Debug(hex);
}

#ifndef WK_N51_VXD
static void wkDebugPortHex(unsigned long value)
{
    char hex[11];
    wkFormatHex(hex, value);
    WkW120DebugPort(hex);
}

static const char *wkLogBasename(const char *path)
{
    const char *name = path;
    for (; *path; ++path)
        if (*path == '\\' || *path == '/' || *path == ':') name = path + 1;
    return name;
}

static void wkPortClsFailure(const char *operation, const char *target, long rc)
{
    char suffix[sizeof(" failed, rc=0x00000000")] = " failed, rc=";
    char prefix[48] = "WKW120: ";
    char *end = prefix + sizeof("WKW120: ") - 1;

    while (*operation && end < prefix + sizeof(prefix) - 2) *end++ = *operation++;
    *end++ = ' ';
    *end = 0;
    wkFormatHex(suffix + sizeof(" failed, rc=") - 1, (unsigned long)rc);
    WkW120DebugPath(prefix, target, suffix);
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

/* A loadable probe means another table already answers the name. */
static long wkProbeUsbdAlias(const char *detector)
{
    unsigned long probe = 0;
    char path[280];
    long rc;

    if (!wkLibraryPath(path, detector)) return -1;
    rc = WkW120PeldrLoadModule(&probe, path, 0);
    if (rc == 0) WkW120PeldrFreeModule(probe, 0);
    return rc;
}

/* The usbd.sys names the 98 family's USBD.SYS may lack, registered as one
 * export table under usbd.sys for those it lacks, its names in sorted order:
 * USBD_CreateConfigurationRequestEx and USBD_ParseConfigurationDescriptorEx
 * (record 0041, section 4.9) alias decorated stdcall exports. Two other names are
 * Windows 7's four, USBD_GetRegistryKeyValue and
 * USBD_ValidateConfigurationDescriptor (record 0089, section 3b), which 98
 * SE's and Me's USBD.SYS do not export and WKW120.SYS answers as Windows 7's
 * usbd.sys does (kernel/usbd_w7.c). */
enum { WK_USBD_CREATE, WK_USBD_GET_KEY, WK_USBD_PARSE, WK_USBD_VALIDATE, WK_USBD_NAMES };
#define WK_USBD_W7_MASK ((1u << WK_USBD_GET_KEY) | (1u << WK_USBD_VALIDATE))
static void wkAddUsbdAlias(int option)
{
    static const char *const wanted[WK_USBD_NAMES] = {
        "USBD_CreateConfigurationRequestEx", "USBD_GetRegistryKeyValue",
        "USBD_ParseConfigurationDescriptorEx", "USBD_ValidateConfigurationDescriptor"
    };
    static const char *const own[WK_USBD_NAMES] = {
        NULL, "WkW120UsbdGetRegistryKeyValue", NULL, "WkW120UsbdValidate"
    };
    static const char *names[WK_USBD_NAMES];
    static unsigned short ordinals[WK_USBD_NAMES];
    static void *addresses[WK_USBD_NAMES];
    void *found[WK_USBD_NAMES] = { 0 };
    unsigned long resident, native, fallback = 0, table = 0, ks = 0;
    unsigned missing = 0, count = 0, i;
    int fromFallback = 0, absent = 0;
    char path[280];
    long rc;

    if (wkUsbdTable) return;
    resident = WkW120PeldrGetModuleHandle("usbd.sys");
    for (i = 0; i < WK_USBD_NAMES; ++i)
        if (!resident || !WkW120PeldrGetProcAddress(resident, wanted[i], 0)) missing |= 1u << i;
    if (!missing) return;
    /* Each folder's refusal is logged with its code (wkLoadSystemClass). */
    native = wkLoadSystemClass(resident, "USBD.SYS", &absent);
    if (!native && !absent) {
        /* Me's USBD.SYS imports ks.sys, not yet loaded at this callback: the
         * system's KS.SYS first, its reference kept while the table stands,
         * then USBD.SYS once more. */
        ks = wkLoadSystemClass(WkW120PeldrGetModuleHandle("ks.sys"), "KS.SYS", &absent);
        if (ks) native = wkLoadSystemClass(resident, "USBD.SYS", &absent);
    }
    if (!native) goto unavailable;
    for (i = 0; i < WK_USBD_NAMES; ++i)
        if ((missing & (1u << i)) && WkW120PeldrGetProcAddress(native, wanted[i], 0)) missing &= ~(1u << i);

    if (missing & (1u << WK_USBD_CREATE)) {
        rc = wkProbeUsbdAlias("WKDUSBD.SYS");
        if (rc == WKW120_PELDR_UNDEFINEDIMPORT) {
            /* The decorated native constructor takes precedence. The fallback
             * requires the approximation option and a native stack we can retain. */
            found[WK_USBD_CREATE] = WkW120PeldrGetProcAddress(native, "_USBD_CreateConfigurationRequestEx@8", 0);
            if (!found[WK_USBD_CREATE] && option && resident && wkLibraryPath(path, WKW120_SUPPLEMENT)) {
                if (WkW120PeldrLoadModuleEx(&fallback, path, 0, WKW120_PELDR_KEEP_INIT) != 0)
                    fallback = 0;
                if (fallback)
                    found[WK_USBD_CREATE] = WkW120PeldrGetProcAddress(fallback, "WkW120BuildUsbRequest", 0);
                fromFallback = found[WK_USBD_CREATE] != 0;
            }
            if (!found[WK_USBD_CREATE])
                WkW120Debug("WKW120: USBD_CreateConfigurationRequestEx unavailable\r\n");
        } else if (rc != 0) {
            WkW120Debug("WKW120: USBD_CreateConfigurationRequestEx unavailable\r\n");
        }
    }
    if (missing & (1u << WK_USBD_PARSE)) {
        rc = wkProbeUsbdAlias("WKDUSBP.SYS");
        if (rc == WKW120_PELDR_UNDEFINEDIMPORT)
            found[WK_USBD_PARSE] = WkW120PeldrGetProcAddress(native, "_USBD_ParseConfigurationDescriptorEx@28", 0);
        if (rc != 0 && !found[WK_USBD_PARSE])
            WkW120Debug("WKW120: USBD_ParseConfigurationDescriptorEx unavailable\r\n");
    }
    if (missing & WK_USBD_W7_MASK) {
        /* Windows 7's names: WKW120.SYS's own routines, the supplement kept loaded.
         * Assumed: this function's table is the only export table registered
         * under usbd.sys that answers these two names. No probe image
         * looks for these names. A second
         * registrant would need such a probe here. */
        if (!fallback && wkLibraryPath(path, WKW120_SUPPLEMENT) &&
            WkW120PeldrLoadModuleEx(&fallback, path, 0, WKW120_PELDR_KEEP_INIT) != 0)
            fallback = 0;
        for (i = 0; i < WK_USBD_NAMES; ++i)
            if (own[i] && (missing & (1u << i)) && fallback) {
                found[i] = WkW120PeldrGetProcAddress(fallback, own[i], 0);
                if (found[i]) fromFallback = 1;
            }
        if (((missing & (1u << WK_USBD_GET_KEY)) && !found[WK_USBD_GET_KEY]) ||
            ((missing & (1u << WK_USBD_VALIDATE)) && !found[WK_USBD_VALIDATE]))
            WkW120Debug("WKW120: USBD Windows 7 names unavailable\r\n");
    }

    for (i = 0; i < WK_USBD_NAMES; ++i) {
        if (!found[i]) continue;
        names[count] = wanted[i];
        ordinals[count] = (unsigned short)count;
        addresses[count] = found[i];
        ++count;
    }
    if (fallback && !fromFallback) {
        /* Nothing of the supplement's taken: its reference is not kept. */
        WkW120PeldrFreeModule(fallback, 0);
        fallback = 0;
    }
    if (!count) goto release;
    rc = WkW120PeldrAddExportTable(&table, "usbd.sys", count, count, 1, names, ordinals, addresses, 0);
    if (rc == 0 && table) {
        wkUsbdTable = table;
        WkW120Debug("WKW120: USBD configuration alias registered\r\n");
        return;
    }
    WkW120Debug("WKW120: USBD alias registration failed\r\n");
    for (i = 0; i < count; ++i) {
        WkW120Debug("WKW120: ");
        WkW120Debug(names[i]);
        WkW120Debug(" registration failed\r\n");
        addresses[i] = 0;
    }
    goto release;
unavailable:
    WkW120Debug("WKW120: USBD.SYS unavailable, no USBD alias\r\n");
    if (missing & (1u << WK_USBD_PARSE))
        WkW120Debug("WKW120: USBD_ParseConfigurationDescriptorEx unavailable\r\n");
release:
    if (fallback) WkW120PeldrFreeModule(fallback, 0);
    if (native) WkW120PeldrFreeModule(native, 0);
    if (ks) WkW120PeldrFreeModule(ks, 0);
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
        WkW120DebugPair("WKW120: PortCls interrupt synchronization alias registered, native=",
            "WKW120: PortCls interrupt synchronization alias registered\r\n");
        wkDebugPortHex((unsigned long)(size_t)factory);
        WkW120DebugPort(" registered=");
        wkDebugPortHex((unsigned long)(size_t)addresses[0]);
        WkW120DebugPort("\r\n");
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
#include <limits.h>

typedef void *(WK_CDECL *WK51_LOOKUP)(unsigned, void *, const char *);
typedef void (WKW120_STDCALL *WK51_SET_LOOKUP)(WK51_LOOKUP);
typedef void (WKW120_STDCALL *WK51_POWER_SOURCE)(unsigned);
static WK51_POWER_SOURCE wkN51Power;
#ifdef WK_N51_DIAG
static WK_DIAG_TABLE wkN51Diag, wkN51Snapshot;
static WK_DIAG_CLOCK wkN51DiagClock;
static int wkN51SnapshotBusy;
unsigned WK_CDECL WkN51ProbeMask(void);
void WK_CDECL WkN51ProbeRestore(unsigned);
unsigned WK_CDECL WkN51ProbeCopyPageTable(unsigned page, unsigned count,
                                        unsigned *entries, unsigned flags);

/* Loader rollback, before freeing the mapped library. Preserve the
 * sequence so a retired ticket cannot name a row in the next load. */
static void wkN51ResetDiag(void)
{
    unsigned flags = WkN51ProbeMask();
    unsigned i;

    wkN51TablePublished = 0;
    wkN51DiagClock = 0;
    wkN51Diag.Omitted = 0;
    for (i = 0; i < WK_DIAG_ROWS; ++i) wkN51Diag.Entries[i].Generation = 0;
    WkN51ProbeRestore(flags);
}

/* Called by resident NDIS adapters at <= DISPATCH_LEVEL (Windows 98
 * DDK ndis.h), with the producer lock held. On the uniprocessor VMM
 * this takes only the interrupt mask and retains only scalars. */
static void WKW120_STDCALL wkN51DiagPublish(ULONG operation, WK_DIAG_TICKET *ticket,
    const WK_DIAG_ROW *row, ULONG refreshTick)
{
    unsigned flags = WkN51ProbeMask();
    if (wkN51DiagClock)
        WkDiagPublish(&wkN51Diag, operation, ticket, row, refreshTick);
    WkN51ProbeRestore(flags);
}
#endif
static void wkN51Log(const char *message, const char *name);
static void *wkN51RemovalListen(void *listener, unsigned long node);
static unsigned long wkN51RouteDevNode(void *pdo, const char *listener);
static int wkN51SeRegistration, wkN51InitComplete;
static void wkN51DropRouteDevNode(unsigned long node);
unsigned long WK_CDECL WkN51PdoToDevNode(void *pdo);

typedef struct {
    unsigned char AcLine, BatteryFlag, BatteryPercent, Reserved;
    unsigned long BatteryLife, BatteryFullLife;
} WK51_VPOWER_STATUS;
int WK_CDECL WkN51GetPowerStatus(WK51_VPOWER_STATUS *status);
long WK_CDECL WkN51RegisterPower(long (WK_CDECL *handler)(unsigned long, unsigned long),
    unsigned long priority);
int WK_CDECL WkW120VpowerdService(unsigned long service);
static enum {
    WKN51_POWER_UNTRIED,
    WKN51_POWER_RETRY,
    WKN51_POWER_DONE
} wkN51PowerState;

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

/* A system set up without APM or ACPI loads no VPOWERD, and APM shares
 * its device ID; an int 20h link to an absent device or service stops the
 * boot (docs/issues/0010). Both services are checked before either is
 * called. VPOWERD may finish its Device_Init after this VxD's, so an
 * absent answer at Device_Init is asked again once at Init_Complete. */
static void wkN51TryPowerRegistration(int retry)
{
    wkN51PowerState = WKN51_POWER_DONE;
    if (!wkN51Power) return;
    if (!WkW120VpowerdService(0x0a) || !WkW120VpowerdService(0x0c)) {
        if (!retry) {
            wkN51PowerState = WKN51_POWER_RETRY;
            return;
        }
        wkN51Log("VPOWERD power services unavailable, no AC line reports for: ",
            wkN51PublishedLibrary ? wkN51PublishedLibrary : "the library");
        return;
    }
    wkN51PowerEvent(7, 0);
    if (WkN51RegisterPower(wkN51PowerEvent, 0x80000000UL) != 0)
        wkN51Log("could not register power callback: ",
            wkN51PublishedLibrary ? wkN51PublishedLibrary : "the library");
}

static size_t wkN51LoaderValue(const unsigned char *p, unsigned bytes)
{
    size_t value = 0;
    while (bytes) value = (value << 8) | p[--bytes];
    return value;
}

/* VXDLDR.H exposes HPEMODULE without a bounds query. The 98 SE and Me
 * VXDLDR _PELDR_GetProcAddress checks its result against the live handle's
 * section table: pointer at 21h, count at 3Ch, records of 14h bytes with
 * linear base and byte count at offsets 0 and 4 (the 98 first-edition
 * VXDLDR.VXD has the same instruction sequence). Use the containing section
 * because separately loaded sections need not form one contiguous image.
 * The handle comes from LoadModuleEx with KEEP_INIT and stays referenced.
 */
static size_t wkN51SectionBytes(const unsigned char *module, size_t address)
{
    const unsigned char *section;
    unsigned count;
    if (!module || !address) return 0;
    section = (const unsigned char *)wkN51LoaderValue(module + 0x21, sizeof(size_t));
    count = (unsigned)wkN51LoaderValue(module + 0x3c, 4);
    if (!section) return 0;
    for (; count; --count, section += 0x14) {
        size_t base = wkN51LoaderValue(section, 4);
        size_t length = wkN51LoaderValue(section + 4, 4);
        if (base && address >= base && address - base < length)
            return length - (address - base);
    }
    return 0;
}

static unsigned wkN51RouteThreadTable(unsigned long module,
    const WKW120_ROUTE_THREAD_TABLE_V1 **table)
{
    WKW120_ROUTE_THREAD_QUERY_FN query;
    const WKW120_ROUTE_THREAD_TABLE_V1 *candidate = 0;
    unsigned result;

    *table = 0;
    query = module ? (WKW120_ROUTE_THREAD_QUERY_FN)WkW120PeldrGetProcAddress(
        module, WKW120_ROUTE_THREAD_QUERY, 0) : 0;
    if (!query)
        return WKW120_ROUTE_THREAD_UNAVAILABLE;
    result = query(&candidate);
    if (result != WKW120_ROUTE_THREAD_READY)
        return result;
    if (!candidate || candidate->Size != sizeof(*candidate) ||
        !candidate->CreateOwned || !candidate->NewOwner)
        return WKW120_ROUTE_THREAD_NOT_READY;
#define WKW120_ROUTE_THREAD_REQUIRE(name) \
    if (!candidate->name) return WKW120_ROUTE_THREAD_NOT_READY;
    WKW120_THREAD_NAMES(WKW120_ROUTE_THREAD_REQUIRE)
#undef WKW120_ROUTE_THREAD_REQUIRE
    *table = candidate;
    return WKW120_ROUTE_THREAD_READY;
}

static int wkN51SeNameAbsent(const char *name);

static void *WK_CDECL wkN51Lookup(unsigned operation, void *lease, const char *name)
{
    const char *dir;
    char path[300], *end = path;
    unsigned long handle = (unsigned long)(size_t)lease;
    void **iat;
    long rc;
    switch (operation) {
    case WK51_ROUTE_THREAD_TABLE_V1:
        if (!lease) return 0;
        handle = WkW120PeldrGetModuleHandle(WKW120_SUPPLEMENT);
        return (void *)(size_t)wkN51RouteThreadTable(handle, lease);
    case WK51_ROUTE_THREAD_STOPPING_V1: {
        const WKW120_ROUTE_THREAD_TABLE_V1 *table;
        handle = WkW120PeldrGetModuleHandle(WKW120_SUPPLEMENT);
        if (wkN51RouteThreadTable(handle, &table) != WKW120_ROUTE_THREAD_READY)
            return 0;
        return WkW120PeldrGetProcAddress(handle, WKW120_ROUTE_THREAD_STOPPING, 0);
    }
    case WK51_KMDF_ADOPTED_ENTRY_V1:
        /* The registered WKW120 supplement owns this export for the boot. */
        handle = WkW120PeldrGetModuleHandle(WKW120_SUPPLEMENT);
        return handle ? WkW120PeldrGetProcAddress(handle, WKW120_KMDF_ADOPTED_ENTRY, 0) : 0;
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
    case WK51_IMAGE_START:
        return handle ? WkW120PeldrGetProcAddress(handle, "WkN51ImageStart", 0) : 0;
    case WK51_IMAGE_END:
        return handle ? WkW120PeldrGetProcAddress(handle, "WkN51ImageEnd", 0) : 0;
    case WK51_IMAGE_SECTION_BYTES:
        return (void *)wkN51SectionBytes(lease, (size_t)name);
    case WK51_NATIVE_FIND:
        if (!handle || !name) return 0;
        iat = WkW120PeldrGetProcAddress(handle, name, 0);
        return iat ? *iat : 0;
    case WK51_NATIVE_CLOSE:
        if (handle) WkW120PeldrFreeModule(handle, 0);
        return 0;
    case WK51_NDIS_LEVEL:
        return wkN51NdisLevel[0] ? wkN51NdisLevel : 0;
    case WK51_PDO_DEVNODE:
        return lease ? (void *)(size_t)WkN51PdoToDevNode(lease) : 0;
    case WK51_REMOVAL_LISTEN:
        return wkN51RemovalListen(lease, (unsigned long)(size_t)name);
    case WK51_ROUTE_DEVNODE_ADD:
        return (void *)(size_t)wkN51RouteDevNode(lease, 0);
    case WK51_SE_REGISTRATION:
        return (void *)(size_t)(wkN51SeRegistration ? 1 + wkN51InitComplete : 0);
    case WK51_SE_NDIS_ABSENT:
        return wkN51SeNameAbsent(name) ? (void *)1 : 0;
    case WK51_SE_ROUTE_DEVNODE_ADD:
        return wkN51SeRegistration && name ? (void *)(size_t)wkN51RouteDevNode(lease, name) : 0;
    case WK51_ROUTE_DEVNODE_REMOVE:
        wkN51DropRouteDevNode((unsigned long)(size_t)lease);
        return 0;
    }
    return 0;
}

static signed char wkN51Detection[WKN51_DETECTOR_COUNT];

static unsigned wkN51SeAbsent;

static int wkN51FeSeDetector(unsigned detector)
{
    return detector >= WKN51_FE_SE_FIRST && detector < WKN51_FE_SE_FIRST + WKN51_FE_SE_COUNT;
}

static int wkN51SeNameAbsent(const char *name)
{
    const WKW120_ENTRY *entry = &WkW120Entries[0];
    unsigned i;
    if (!name || !wkN51SeRegistration) return 0;
    for (i = 0; i < entry->Count; ++i) {
        unsigned detector = entry->Names[i].Detect;
        if (wkN51FeSeDetector(detector) && wkExactName(entry->Names[i].Name, name))
            return (wkN51SeAbsent & (1u << (detector - WKN51_FE_SE_FIRST))) != 0;
    }
    return 0;
}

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
    if (*firstEdition) {
        const WKW120_ENTRY *const companions[] = { &WkN50KernelEntry, &WkN50HalEntry };
        unsigned k;
        for (k = 0; k < sizeof(companions) / sizeof(companions[0]); ++k) {
            for (i = 0; i < companions[k]->Count; ++i) {
                const WKW120_NAME *name = &companions[k]->Names[i];
                long answer;
                if (!name->Detect) {
                    wkN51Log("detector missing: ", name->Name);
                    return 0;
                }
                answer = wkReadDetection(name->Detect);
                /* Deliberately withhold all First Edition tables on an unknown answer. */
                if (answer < 0) {
                    wkN51Log("detector failed: ", name->Name);
                    return 0;
                }
                wkN51Detection[name->Detect - 1] = (signed char)answer;
            }
        }
    }
    for (i = 0; i < entry->Count; ++i) {
        unsigned short detector = entry->Names[i].Detect;
        long answer;
        if (!detector) {
            if (!*firstEdition) continue;
            wkN51Log("detector missing: ", entry->Names[i].Name);
            return 0;
        }
        if (safe && wkN51FeSeDetector(detector)) continue;
        answer = detector == WKN51_NATIVE_NDIS ? native : wkReadDetection(detector);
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
    wkN51SeRegistration = native && !safe;
    wkN51SeAbsent = 0;
    if (wkN51SeRegistration) {
        unsigned fullLookup = WkN51FullLookupBase();
        for (i = 0; i < entry->Count; ++i) {
            const WKW120_NAME *name = &entry->Names[i];
            unsigned detector = name->Detect;
            if (wkN51FeSeDetector(detector) && !wkN51Detection[detector - 1] &&
                (!fullLookup || !WkN51FullLookupHas(name->Name)))
                wkN51SeAbsent |= 1u << (detector - WKN51_FE_SE_FIRST);
        }
    }
    return 1;
}

void WK_CDECL WkN51RegistrationControl(unsigned message)
{
    if (message == 2) wkN51InitComplete = 1;  /* INIT_COMPLETE, Windows 98 DDK VMM.H */
}

/* The detector cache still drives the ordinary path if we refuse the full
 * lookup. Keep the original order of the names that both readings lack. */
static unsigned long wkN51Apply(WKW120_ENTRY *entry, WKW120_NAME *missing)
{
    unsigned base = WkN51FullLookupBase();
    unsigned short i, kept = 0;
    if (!base) return 0;
    for (i = 0; i < entry->Count; ++i) {
        const WKW120_NAME *name = &entry->Names[i];
        int hooked = WkN51FullLookupHas(name->Name);
        int detected = name->Detect && wkN51Detection[name->Detect - 1];
        if (name->Detect && hooked != detected)
            wkN51Log("full lookup disagrees with detector: ", name->Name);
        if (!hooked && !detected) missing[kept++] = *name;
    }
    if (kept && (unsigned)(kept - 1) > UINT_MAX - base) {
        wkN51Log("supplement exceeds the ordinal range", "");
        return 0;
    }
    entry->Names = missing;
    entry->Count = kept;
    return base;
}

/* Me owns the four common entries, even if a companion or a native
 * lookup exposes only a subset of its names. */
static void wkN51KeepPlatformNames(WKW120_ENTRY *entry, WKW120_NAME *names)
{
    unsigned short i, kept = 0;
    for (i = 0; i < entry->Count; ++i) {
        unsigned detector = entry->Names[i].Detect;
        if (!wkN51FeSeDetector(detector))
            names[kept++] = entry->Names[i];
    }
    entry->Names = names;
    entry->Count = kept;
}

static void wkN51Fallback(WKW120_ENTRY *entry, WKW120_NAME *missing)
{
    unsigned short i, kept = 0;
    int haveNames = WkN51FullLookupBase() != 0;
    for (i = 0; i < entry->Count; ++i) {
        const WKW120_NAME *name = &entry->Names[i];
        if (!name->Detect) continue;
        /* Ordinal overflow does not invalidate known native names. */
        if (haveNames && WkN51FullLookupHas(name->Name)) continue;
        missing[kept++] = *name;
    }
    entry->Names = missing;
    entry->Count = kept;
}
#endif

#ifndef WK_N51_VXD
unsigned WK_CDECL WkW120PageAllocate(unsigned first, unsigned last, unsigned *linear);
unsigned WK_CDECL WkW120GetDdb(unsigned device);

static int wkQualifyVmmPageServices(int allowReservations, int *copyAvailable, int *fixedAvailable,
                                    unsigned long *gone)
{
    /* Windows 98 DDK VMM.H, VxD_Desc_Block, and the VMM.INC service
     * ordinals used in wkw120vxd.asm. SupervisorWriteProtect reads CR0. */
    enum { VMM_DEVICE_ID = 1, DDB_BYTES = 80, DDB_SERVICES = 48,
           DDB_SERVICE_COUNT = 52, VMM_MAX_SERVICES = 0x1000 };
    const unsigned systemArena = 0xc0000000u;
    /* The VMM's page-table windows start here (Windows 95 System
     * Programming Secrets, "Page Tables and Global Memory"). */
    const unsigned pageTableWindow = 0xff800000u;
    enum { COPY_SLOT = 1, ALLOCATE_SLOT = 2, FREE_SLOT = 4,
           FIXED_SLOTS = COPY_SLOT | ALLOCATE_SLOT | FREE_SLOT };
    static const struct {
        unsigned Slot;
        const char *Name;
        unsigned PlatformUse;
        unsigned long Bit;
    } required[] = {
        { 0x61, "_CopyPageTable", COPY_SLOT, WK_9X_SLOT_QUERY },
        { 0x53, "_PageAllocate", ALLOCATE_SLOT, WK_9X_SLOT_ALLOCATE },
        { 0x55, "_PageFree", FREE_SLOT, WK_9X_SLOT_FREE },
        { 0x11d, "_PageReserve", 0, WK_9X_SLOT_RESERVE },
        { 0x11e, "_PageCommit", 0, WK_9X_SLOT_COMMIT },
        { 0x128, "_PageCommitPhys", 0, WK_9X_SLOT_COMMITPHYS },
        { 0x11f, "_PageDecommit", 0, WK_9X_SLOT_DECOMMIT },
        { 0x63, "_LinPageLock", 0, WK_9X_SLOT_LOCK },
        { 0x64, "_LinPageUnLock", 0, WK_9X_SLOT_UNLOCK },
        { 0x133, "_PageModifyPermissions", 0, WK_9X_SLOT_MODIFY }
    };
    unsigned ddb = WkW120GetDdb(VMM_DEVICE_ID);
    unsigned table = 0, count = 0, i;
    unsigned found = 0;
    const char *missing = required[0].Name;
    unsigned long flags = WkCcSaveDisable();

    *gone = WK_9X_SLOTS_ALL;
    /* Windows 98 DDK VMM.INC: Declare_Virtual_Device emits the DDB in
     * "VxD_LOCKED_DATA_SEG"; BST2 emits the service table in
     * "Def_Segment&_LOCKED_DATA_SEG". The Windows 95 DDK KERNEL.DOC
     * describes LDATA_OBJ as a "Locked data segment". Get_DDB for
     * device 1 refers to the resident VMM. The range checks depend on
     * that residency.
     * _PageCheckLinRange tests commitment, not presence, and takes
     * the memory-manager mutex in all three retail VMMs. */
    if (ddb >= systemArena && ddb <= pageTableWindow - DDB_BYTES) {
        const volatile unsigned *descriptor = (const volatile unsigned *)(size_t)ddb;
        table = descriptor[DDB_SERVICES / sizeof(*descriptor)];
        count = descriptor[DDB_SERVICE_COUNT / sizeof(*descriptor)];
    }
    if (table >= systemArena && count && count <= VMM_MAX_SERVICES &&
        table <= pageTableWindow - count * sizeof(unsigned)) {
        missing = 0;
        for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
            unsigned offset = required[i].Slot * sizeof(unsigned);
            if (required[i].Slot < count &&
                *(const volatile unsigned *)(size_t)(table + offset)) {
                found |= required[i].PlatformUse;
                *gone &= ~required[i].Bit;
            } else if (allowReservations || required[i].PlatformUse) {
                if (!missing) missing = required[i].Name;
            }
        }
    }
    WkCcRestore(flags);
    /* FE fingerprinting and fixed-page callbacks can still run if
     * their own services are present. */
    *copyAvailable = (found & COPY_SLOT) != 0;
    *fixedAvailable = (found & FIXED_SLOTS) == FIXED_SLOTS;
    if (!missing) return allowReservations;
    WkW120Debug("WKW120: VMM service table lacks ");
    WkW120Debug(missing);
    WkW120Debug("\r\n");
    return 0;
}

static int wkReadPte(unsigned page, unsigned *entry)
{
    unsigned long value = 0;
    unsigned long copied = WkW120CopyPageTable(page, 1, &value, 0);
    *entry = (unsigned)value;
    return copied && (value & 1);
}

static unsigned WK_CDECL wkAllocateFixedPage(unsigned first, unsigned last, unsigned *frame,
                                             unsigned *address)
{
    unsigned linear, entry;
    unsigned handle = WkW120PageAllocate(first, last, &linear);
    if (!handle)
        return 0;
    if (linear && !(linear & 0xfff) && wkReadPte(linear >> 12, &entry)) {
        unsigned pfn = entry >> 12;
        if (pfn >= first && pfn <= last) {
            *frame = pfn;
            *address = linear;
            return handle;
        }
    }
    WkW120PageFree(handle, 0);
    return 0;
}

static void WK_CDECL wkFreeFixedPage(unsigned handle)
{
    WkW120PageFree(handle, 0);
}

/* FNV-1a over invariant bytes of loaded FE NTKERN object 1. The masked
 * DWORDs are the LE fixups from the retail file. All other bytes in the
 * entries, including local call displacements and return instructions,
 * must match before any private address is passed to the supplement. */
#define WKW120_FE_WAIT_OFFSET 0xae5bu
#define WKW120_FE_CRITICAL_OFFSET 0xad24u
#define WKW120_FE_CRITICAL_SIZE 66
#define WKW120_FE_MAX_WINDOW 136

static int wkReadable98(const unsigned char *code, unsigned size)
{
    unsigned begin = (unsigned)(size_t)code;
    unsigned end = begin + size - 1, entry;
    return size && begin >= 0xc0000000u && end >= begin &&
        wkReadPte(begin >> 12, &entry) &&
        ((end >> 12) == (begin >> 12) || wkReadPte(end >> 12, &entry));
}

static void wkFingerprintBytes(const unsigned char *code, unsigned size,
    const unsigned char *fixup, unsigned count, unsigned *hash, char *hex)
{
    static const char digits[] = "0123456789ABCDEF";
    unsigned i, next = 0, maskedUntil = 0;
    *hash = 2166136261u;
    for (i = 0; i < size; ++i) {
        unsigned byte = 0;
        if (next < count && i == fixup[next]) {
            ++next;
            maskedUntil = i + 4;
        }
        if (i >= maskedUntil) {
            byte = code[i];
            *hash = (*hash ^ byte) * 16777619u;
        }
        if (hex) {
            hex[2 * i] = digits[byte >> 4];
            hex[2 * i + 1] = digits[byte & 15u];
        }
    }
    if (hex)
        hex[2 * size] = '\0';
}

static int wkNtKernFingerprint(const unsigned char *code, unsigned size,
    const unsigned char *fixup, unsigned count, unsigned *hash, char *hex)
{
    if (!wkReadable98(code, size))
        return 0;
    wkFingerprintBytes(code, size, fixup, count, hash, hex);
    return 1;
}

static unsigned wkFeMismatchLogged;
#define WKW120_FE_LOG_CRITICAL 1u

static int wkFeCriticalMismatch(const char *branch, const char *kind,
    const unsigned char *address, const char *reason)
{
    if (!(wkFeMismatchLogged & WKW120_FE_LOG_CRITICAL)) {
        wkFeMismatchLogged |= WKW120_FE_LOG_CRITICAL;
        WkW120Debug("WKW120: FE NTKERN critical ");
        if (branch) {
            WkW120Debug(branch);
            WkW120Debug(kind);
            WkW120DebugPort("=");
            wkDebugPortHex((unsigned)(size_t)address);
            WkW120Debug(" ");
        }
        WkW120Debug(reason);
        WkW120Debug("\r\n");
    }
    return 0;
}

static unsigned wkFeRel32(const unsigned char *operand)
{
    return (unsigned)operand[0] | ((unsigned)operand[1] << 8) |
        ((unsigned)operand[2] << 16) | ((unsigned)operand[3] << 24);
}

static int wkFeCriticalThunk(const unsigned char *thunk, unsigned selectorByte,
    const unsigned char *service)
{
    if (thunk[0] == 0xb8)
        return thunk[1] == selectorByte && thunk[2] == 1 && thunk[3] == 0 &&
            thunk[4] == 0x80 && thunk[5] == 0xcd && thunk[6] == 0x2e &&
            thunk[7] == 0x90 && thunk[8] == 0x90 && thunk[9] == 0x90;

    /* If INT 2Eh found a tail jump to the thunk, the FE VMM linker
     * can rewrite the thunk instead of the incoming branch. */
    return thunk[0] == 0xe9 && thunk[5] == 0x0d && !wkFeRel32(thunk + 6) &&
        (unsigned)(size_t)thunk + 5u + wkFeRel32(thunk + 1) == (unsigned)(size_t)service &&
        wkReadable98(service, 1);
}

static int wkFeCriticalBranch(unsigned char *branch, unsigned char opcode,
    const unsigned char *liveBranch, const unsigned char *thunk,
    unsigned selectorByte, const unsigned char *service)
{
    unsigned i, disk;
    const unsigned char *target;
    const char *name = opcode == 0xe8 ? "call" : "jmp";
    if (branch[0] != opcode)
        return wkFeCriticalMismatch(name, " site", liveBranch, "opcode mismatch");
    target = (const unsigned char *)(size_t)((unsigned)(size_t)liveBranch + 5u +
        wkFeRel32(branch + 1));
    if (target == thunk) {
        if (!wkReadable98(thunk, 10))
            return wkFeCriticalMismatch(name, " thunk", thunk, "unreadable");
        if (!wkFeCriticalThunk(thunk, selectorByte, service))
            return wkFeCriticalMismatch(name, " thunk", thunk, "mismatch");
        return 1;
    }
    /* Never read through an arbitrary relative target for diagnostics.
     * Only the fixed thunk or the independently resolved HAL entry is safe. */
    if (target != service)
        return wkFeCriticalMismatch(name, " target", target, "unexpected");
    if (!wkReadable98(service, 1))
        return wkFeCriticalMismatch(name, " target", target, "unreadable");
    /* Hash the disk displacement after separately verifying the exact
     * bound HAL address. Only the four original LE fixups are masked. */
    disk = (unsigned)(size_t)thunk - ((unsigned)(size_t)liveBranch + 5u);
    for (i = 1; i <= 4; ++i, disk >>= 8)
        branch[i] = (unsigned char)disk;
    return 1;
}

static int wkMatchFeCritical(const unsigned char *base, WKW120_GET98_IRQL_TARGET_FN resolve)
{
    static const unsigned char fixups[] = { 1, 27, 36, 53 };
    const unsigned char *site = base + WKW120_FE_CRITICAL_OFFSET;
    unsigned char window[WKW120_FE_CRITICAL_SIZE];
    unsigned i, hash;
    if (!wkReadable98(site, sizeof(window)))
        return wkFeCriticalMismatch(NULL, NULL, NULL, "window unreadable");
    for (i = 0; i < sizeof(window); ++i)
        window[i] = site[i];
    if (!wkFeCriticalBranch(window + 20, 0xe8, site + 20, base + 0xdd07,
            0x0f, resolve ? resolve(0x8000010fu) : 0) ||
        !wkFeCriticalBranch(window + 60, 0xe9, site + 60, base + 0xdd11,
            0x0e, resolve ? resolve(0x8000010eu) : 0))
        return 0;
    wkFingerprintBytes(window, sizeof(window), fixups, sizeof(fixups), &hash, 0);
    return hash == 0x407dba66u ||
        wkFeCriticalMismatch(NULL, NULL, NULL, "fingerprint mismatch");
}

static int wkMatchFeSite(const unsigned char *base, unsigned offset, unsigned peer,
    unsigned size, const unsigned char *fixup, unsigned count, unsigned expected,
    unsigned logBit)
{
    char hex[2 * WKW120_FE_MAX_WINDOW + 1];
    unsigned hash;
    int readable = wkNtKernFingerprint(base + offset, size, fixup, count, &hash,
        wkFeMismatchLogged & logBit ? (char *)0 : hex);
    if (readable && hash == expected)
        return 1;
    if (!(wkFeMismatchLogged & logBit)) {
        wkFeMismatchLogged |= logBit;
        WkW120Debug("WKW120: FE NTKERN wait=");
        wkDebugHex(WKW120_FE_WAIT_OFFSET);
        WkW120Debug(" site=");
        wkDebugHex(offset);
        if (peer) {
            WkW120Debug(" peer=");
            wkDebugHex(peer);
        }
        if (readable) {
            char length[11];
            WkW120Debug(" hash=");
            wkDebugHex(hash);
            wkFormatHex(length, size);
            WkW120DebugPair(" bytes=", " length=");
            WkW120DebugPair(hex, length);
            WkW120Debug("\r\n");
        } else {
            WkW120Debug(" unreadable\r\n");
        }
    }
    return 0;
}

static void wkIdentifyFe(const unsigned char *wait, WKW120_PLATFORM98 *platform,
    WKW120_GET98_IRQL_TARGET_FN resolve)
{
    static const unsigned char waitFixup[] = { 1 };
    static const unsigned char powerFixup[] = { 28, 101 };
    static const unsigned char powerLockFixup[] = { 8, 18, 23, 30, 36, 53, 59 };
    const unsigned char *base;
    unsigned waitHash;
    int power, powerLock;
    if ((size_t)wait < 0xc0000000UL + WKW120_FE_WAIT_OFFSET ||
        !wkNtKernFingerprint(wait, 48, waitFixup, sizeof(waitFixup), &waitHash, 0) ||
        waitHash != 0xe76e57feu)
        return;
    base = wait - WKW120_FE_WAIT_OFFSET;
    if (wkMatchFeCritical(base, resolve)) {
        platform->EnterCritical = (void (WKW120_STDCALL *)(void))(base + WKW120_FE_CRITICAL_OFFSET);
        platform->LeaveCritical = (void (WKW120_STDCALL *)(void))(base + 0xad47);
    }
    /* Read both windows even if one fails, so both mismatches can be diagnosed. */
    power = wkMatchFeSite(base, 0x3a44, 0, WKW120_FE_MAX_WINDOW, powerFixup,
        sizeof(powerFixup), 0x4fe9dc42u, 2u);
    powerLock = wkMatchFeSite(base, 0x5cea, 0x5d06, 80, powerLockFixup,
        sizeof(powerLockFixup), 0x15ac388au, 4u);
    if (power && powerLock) {
        platform->LockPower = (void (WKW120_STDCALL *)(void))(base + 0x5cea);
        platform->UnlockPower = (void (WKW120_STDCALL *)(unsigned))(base + 0x5d06);
        platform->UpdatePower = (void (WKW120_STDCALL *)(unsigned, unsigned))(base + 0x3a44);
    }
}

static void *WK_CDECL wkNativeAddress(unsigned short number);

static int wkListEq(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* The system's own routine behind a supplement name, read through the
 * name's detector image (its one import), or 0 where the list has no
 * detector for it or the system has no such export. */
static void *wkListedNative(const WKW120_ENTRY *entries, unsigned short count, const char *name)
{
    unsigned short e, k;
    for (e = 0; e < count; ++e) {
        if (!wkListEq(entries[e].Library, WKW120_SUPPLEMENT) || !wkListEq(entries[e].Module, "ntoskrnl.exe"))
            continue;
        for (k = 0; k < entries[e].Count; ++k)
            if (entries[e].Names[k].Detect && wkListEq(entries[e].Names[k].Name, name))
                return wkNativeAddress(entries[e].Names[k].Detect);
    }
    return 0;
}

static int wkSetPlatform98From(unsigned long module, const WKW120_ENTRY *entries, unsigned short count,
                               int copyAvailable, int fixedAvailable)
{
    WKW120_PLATFORM98 platform = { wkAllocateFixedPage, wkFreeFixedPage, 0, 0, 0, 0, 0 };
    WKW120_SET98_PLATFORM_FN setPlatform = (WKW120_SET98_PLATFORM_FN)
        WkW120PeldrGetProcAddress(module, WKW120_SET98_PLATFORM, 0);
    WKW120_GET98_ANCHOR_FN getAnchor;
    WKW120_GET98_IRQL_TARGET_FN resolve;
    typedef void (WKW120_STDCALL *SET_NATIVE_EJECT)(void *);
    SET_NATIVE_EJECT setEject;
    if (!setPlatform)
        return 0;
    getAnchor = (WKW120_GET98_ANCHOR_FN)WkW120PeldrGetProcAddress(module, WKW120_GET98_ANCHOR, 0);
    resolve = (WKW120_GET98_IRQL_TARGET_FN)WkW120PeldrGetProcAddress(
        module, WKW120_GET98_IRQL_TARGET, 0);
    if (copyAvailable && getAnchor)
        wkIdentifyFe(getAnchor(), &platform, resolve);
    if (!fixedAvailable) {
        platform.AllocatePage = 0;
        platform.FreePage = 0;
    }
    if (!platform.EnterCritical || !platform.LeaveCritical) {
        /* SE and Me export the pair FE keeps private (record 0109,
         * section 4): the supplement's own 6.00 forms call the system's.
         * NTKERN's export table is no module _PELDR_GetModuleHandle finds,
         * so each address is read through the name's detector image. */
        void *enter = wkListedNative(entries, count, "KeEnterCriticalRegion");
        void *leave = enter ? wkListedNative(entries, count, "KeLeaveCriticalRegion") : 0;
        if (enter && leave) {
            platform.EnterCritical = (void (WKW120_STDCALL *)(void))enter;
            platform.LeaveCritical = (void (WKW120_STDCALL *)(void))leave;
            WkW120Debug("WKW120: the system's critical region pair bound\r\n");
        } else {
            WkW120Debug("WKW120: no system critical region pair\r\n");
        }
    }
    setPlatform(&platform);
    setEject = (SET_NATIVE_EJECT)WkW120PeldrGetProcAddress(module, "WkW120SetNativeEject", 0);
    if (setEject) {
        /* The supplement is opened again by the AVStream setup and the
         * detector may fail then: a verified address is kept, never cleared. */
        void *eject = wkListedNative(entries, count, "IoRequestDeviceEject");
        if (eject)
            setEject(eject);
    }
    return 1;
}

static void wkSetSeLater(unsigned long module)
{
    typedef void (WKW120_STDCALL *SET_SE_LATER)(void);
    SET_SE_LATER set = (SET_SE_LATER)WkW120PeldrGetProcAddress(module, "WkW120SetSeLater", 0);
    /* Use the native remove-lock detector, as the publication core
     * does. The direct AVStream load also needs the family set before
     * it installs page services and calls the initializer. */
    if (set && wkListedNative(WkW120Entries, WkW120EntryCount, "IoAcquireRemoveLockEx"))
        set();
}

static int wkReadNativeVersion(unsigned long values[3])
{
    unsigned long key, bytes, type;
    char text[32];
    const char *cursor = text;
    int i;
    long status;

    if (WkW120RegOpenKey(0x80000002UL,
            "Software\\Microsoft\\Windows\\CurrentVersion", &key) != 0) return 0;
    bytes = sizeof(text);
    status = WkW120RegQueryValueEx(key, "VersionNumber", 0, &type, text, &bytes);
    WkW120RegCloseKey(key);
    if (status || type != 1 || !bytes || bytes > sizeof(text) || text[bytes - 1]) return 0;
    for (i = 0; i < 3; ++i) {
        unsigned long value = 0;
        if (*cursor < '0' || *cursor > '9') return 0;
        do {
            value = value * 10 + (unsigned long)(*cursor++ - '0');
            if (value > 65535) return 0;
        } while (*cursor >= '0' && *cursor <= '9');
        values[i] = value;
        if (i < 2 && *cursor++ != '.') return 0;
    }
    return !*cursor;
}

static void wkSetNativeVersion(unsigned long module)
{
    typedef void (WKW120_STDCALL *SET_VERSION)(unsigned long, unsigned long, unsigned long);
    SET_VERSION set = (SET_VERSION)WkW120PeldrGetProcAddress(module, "WkW120SetNativeVersion", 0);
    unsigned long values[3];

    if (set && wkReadNativeVersion(values)) set(values[0], values[1], values[2]);
}
#endif

#ifndef WK_N51_VXD
unsigned long WK_CDECL WkW600VmmCurrentThread(void);
unsigned long WK_CDECL WkW120ScheduleThreadDrain(void);
unsigned long WK_CDECL WkW120Mask(void);
void WK_CDECL WkW120Unmask(unsigned long flags);

/* Keep the release mask at zero until the guest readings in record 0137
 * qualify the entire profile. */
#define WK_W120_THREAD_PROFILES 0u

typedef struct {
    WK_W120_THREAD_ALLOCATE_FN Allocate;
    WK_W120_THREAD_FREE_FN Free;
    WK_W120_THREAD_DRAIN_FN Drain;
    WKW120_PREPARE_THREAD_FN Prepare;
    WKW120_THREAD_STATE_FN Activate;
    WKW120_THREAD_STATE_FN Ready;
    WKW120_THREAD_CONTROL_FN Control;
} WK_THREAD_EXPORTS;

typedef struct {
    /* Verify resident providers (including the native boot slots), the
     * entire service profile, and the loader's publication exclusion. */
    int (WK_CDECL *Verify)(unsigned long, unsigned, const WK_THREAD_EXPORTS *);
    void *(WKW120_STDCALL *HandleNamespace)(void *, void *);
    unsigned char (WKW120_STDCALL *IsThread)(void *, void *);
    void *(WKW120_STDCALL *HandleWaitTarget)(void *, void *);
    /* Each accepted wake delivers once. Retry uses an independent service. */
    unsigned long (WK_CDECL *Schedule)(void);
    unsigned long (WK_CDECL *ArmRetry)(void);
} WK_THREAD_CANDIDATE;

typedef enum {
    WK_THREAD_IDLE, WK_THREAD_SCHEDULED, WK_THREAD_RUNNING, WK_THREAD_RETRY
} WK_THREAD_DRAIN_STATE;

typedef struct {
    int Pending;
    WK_THREAD_DRAIN_STATE State;
    unsigned long (WK_CDECL *Schedule)(void);
    unsigned long (WK_CDECL *ArmRetry)(void);
    WK_W120_THREAD_DRAIN_FN Drain;
} WK_THREAD_PROVIDER;

static WK_THREAD_PROVIDER wkThreadProvider;
static WK_W120_THREAD_SERVICES wkThreadServices;
static WK_W120_THREAD_QUALIFIED_PLATFORM wkThreadPlatform;
static WK_THREAD_EXPORTS wkThreadExports;
static WKW120_THREAD_CONTROL_FN wkThreadControl;
static int wkThreadPreparing;

#ifdef WK_W120_THREAD_TRACE
#define WK_THREAD_TRACE_COUNT 64u
typedef struct {
    unsigned long Message;
    unsigned long Subject;
    unsigned long Flags;
} WK_THREAD_TRACE_ENTRY;

/* Inspect the last 64 messages while the guest is stopped. The trace build
 * records only VMM inputs and makes no NTKERN or dispatcher calls. */
volatile WK_THREAD_TRACE_ENTRY WkW120ThreadTraceEntries[WK_THREAD_TRACE_COUNT] = { { 0, 0, 0 } };
volatile unsigned long WkW120ThreadTraceNext = 0;

/* The guest rig reads port E9 in time order with the fixture's own lines,
 * so each traced message is also written there. Port output and the VMM
 * current-thread query are the only additions. */
static void wkThreadTracePort(unsigned long message, unsigned long subject,
    unsigned long flags)
{
    static const char *const label[] = {
        "WKW120: thread trace message ", " subject ", " current ", " flags "
    };
    unsigned long value[4];
    char line[4 * (29 + 10) + 3];
    char *at = line;
    unsigned i;

    value[0] = message;
    value[1] = subject;
    value[2] = WkW600VmmCurrentThread();
    value[3] = flags;
    for (i = 0; i < 4; ++i) {
        const char *text = label[i];
        while (*text) *at++ = *text++;
        wkFormatHex(at, value[i]);
        at += 10;
    }
    *at++ = '\r';
    *at++ = '\n';
    *at = 0;
    WkW120DebugPort(line);
}

void WK_CDECL WkW120ThreadTrace(unsigned long message, unsigned long subject,
    unsigned long flags)
{
    unsigned long irq = WkW120Mask();
    unsigned long next = WkW120ThreadTraceNext;
    volatile WK_THREAD_TRACE_ENTRY *entry = &WkW120ThreadTraceEntries[next % WK_THREAD_TRACE_COUNT];

    entry->Message = message;
    entry->Subject = subject;
    entry->Flags = flags;
    WkW120ThreadTraceNext = next + 1;
    WkW120Unmask(irq);
    wkThreadTracePort(message, subject, flags);
}
#endif

static WK_W120_THREAD_WORD WKW120_STDCALL wkThreadLock(void *context)
{
    (void)context;
    return WkW120Mask(); /* M2: qualify uniprocessor IRQ exclusion. */
}

static void WKW120_STDCALL wkThreadUnlock(void *context, WK_W120_THREAD_WORD flags)
{
    (void)context;
#ifdef MUTATE_THREAD_IRQ_RESTORE
    WkW120Unmask((unsigned long)flags | 0x200UL);
#else
    WkW120Unmask((unsigned long)flags);
#endif
}

#ifdef WK_W120_THREAD_CANDIDATE
volatile unsigned long WkW120ThreadRetryRejected = 0;
#endif

static void wkThreadArmRetry(WK_THREAD_PROVIDER *provider)
{
    WK_W120_THREAD_WORD flags;

    if (provider->ArmRetry())
        return;
    /* No callback owns the request. Leave it pending for a later kick. */
    flags = wkThreadLock(provider);
#ifdef WK_W120_THREAD_CANDIDATE
    ++WkW120ThreadRetryRejected;
#endif
    provider->State = WK_THREAD_IDLE;
    wkThreadUnlock(provider, flags);
}

static void wkThreadKick(WK_THREAD_PROVIDER *provider)
{
    WK_W120_THREAD_WORD flags = wkThreadLock(provider);

    if (!provider->Pending || provider->State != WK_THREAD_IDLE) {
        wkThreadUnlock(provider, flags);
        return;
    }
    provider->State = WK_THREAD_SCHEDULED;
    wkThreadUnlock(provider, flags);
    if (provider->Schedule())
        return;

    flags = wkThreadLock(provider);
    provider->State = WK_THREAD_RETRY;
    wkThreadUnlock(provider, flags);
#ifndef MUTATE_THREAD_DROP_SCHEDULE_RETRY
    wkThreadArmRetry(provider);
#endif
}

static unsigned char WKW120_STDCALL wkThreadRequestDrain(void *context)
{
    WK_THREAD_PROVIDER *provider = &wkThreadProvider;
    WK_W120_THREAD_WORD flags;
    unsigned char owned;

    if (context != provider || !wkThreadControl)
        return 0;
    flags = wkThreadLock(provider);
    provider->Pending = 1;
    wkThreadUnlock(provider, flags);
    wkThreadKick(provider);
    flags = wkThreadLock(provider);
    owned = !provider->Pending || provider->State != WK_THREAD_IDLE;
    wkThreadUnlock(provider, flags);
    return owned;
}

/* Call only from a measured dispatcher- and release-safe context (D1).
 * The queue owns delivery even when a later control message never arrives. */
void WK_CDECL WkW120ThreadDrainEvent(void)
{
    WK_THREAD_PROVIDER *provider = &wkThreadProvider;
    WK_W120_THREAD_WORD flags = wkThreadLock(provider);
    unsigned char done;

    if (provider->State != WK_THREAD_SCHEDULED) {
        wkThreadUnlock(provider, flags);
        return;
    }
    provider->State = WK_THREAD_RUNNING;
    provider->Pending = 0;
    wkThreadUnlock(provider, flags);
    done = provider->Drain();

    flags = wkThreadLock(provider);
#ifndef MUTATE_THREAD_DROP_DRAIN_RETRY
    if (!done)
        provider->Pending = 1;
#endif
    provider->State = done ? WK_THREAD_IDLE : WK_THREAD_RETRY;
    wkThreadUnlock(provider, flags);
    if (!done)
        wkThreadArmRetry(provider);
#ifndef MUTATE_THREAD_DROP_REENTRY
    else
        wkThreadKick(provider);
#endif
}

/* D2: the retry wake must run independently of thread notifications.
 * The scheduler must arrange delivery in the required handle namespace. */
void WK_CDECL WkW120ThreadRetryDrain(void)
{
    WK_THREAD_PROVIDER *provider = &wkThreadProvider;
    WK_W120_THREAD_WORD flags = wkThreadLock(provider);

    if (provider->State != WK_THREAD_RETRY) {
        wkThreadUnlock(provider, flags);
        return;
    }
    provider->State = WK_THREAD_IDLE;
    wkThreadUnlock(provider, flags);
    wkThreadKick(provider);
}

#ifdef WK_W120_THREAD_CANDIDATE
unsigned long WK_CDECL WkW120SetThreadRetryTimer(void);

static const WK_THREAD_CANDIDATE wkIsolatedThreadCandidate = {
    0, 0, 0, 0, WkW120ScheduleThreadDrain, WkW120SetThreadRetryTimer
};
#endif

#ifdef WKW120_PLAT_TEST
static const WK_THREAD_CANDIDATE *wkThreadTestCandidate;
#endif

static const WK_THREAD_CANDIDATE *wkThreadCandidate(void)
{
#ifdef WKW120_PLAT_TEST
    return wkThreadTestCandidate;
#elif defined(WK_W120_THREAD_CANDIDATE)
    return &wkIsolatedThreadCandidate;
#else
    /* B1/B2: provider residency and loader exclusion are unverified.
     * H1/H2: need a stable namespace and native access enforcement.
     * T1/T2: need positive thread classification and dispatcher mapping.
     * C1/C2 and D1/D2: need exact stop identity, context and retry delivery.
     * M1/M2 and R1 also need allocation, exclusion and route readings. */
    return 0;
#endif
}

static unsigned wkThreadProfile(void)
{
    unsigned long version[3];
    unsigned long vmm = WkW120VmmVersion() & 0xffffUL;
    if (!wkReadNativeVersion(version) || version[0] != 4) return 0;
    if (vmm == 0x040aUL && version[1] == 10 && version[2] == 2222) return WKW120_THREAD_SE;
    if (vmm == 0x045aUL && version[1] == 90 && version[2] == 3000) return WKW120_THREAD_ME;
    return 0;
}

const WKW120_THREAD_PLATFORM *WK_CDECL WkW120QualifiedThreadPlatform(unsigned long module,
    unsigned profile, WKW120_VMM_THREAD_FN currentVmmThread)
{
    const WK_THREAD_CANDIDATE *candidate = wkThreadCandidate();
    WK_THREAD_EXPORTS exports;
#ifdef WK_W120_THREAD_CANDIDATE
    WKW120_SET_THREAD_PRINT_LOG_FN setPrintLog;
#endif

    if (!candidate || !module || !profile || profile != wkThreadProfile() ||
        currentVmmThread != WkW600VmmCurrentThread || wkThreadPlatform.Base.Profile ||
#ifndef WK_W120_THREAD_CANDIDATE
        !candidate->Verify || !candidate->HandleNamespace || !candidate->IsThread ||
        !candidate->HandleWaitTarget ||
#endif
        !candidate->Schedule || !candidate->ArmRetry)
        return 0;

    exports.Allocate = (WK_W120_THREAD_ALLOCATE_FN)WkW120PeldrGetProcAddress(module, WKW120_THREAD_ALLOCATE, 0);
    exports.Free = (WK_W120_THREAD_FREE_FN)WkW120PeldrGetProcAddress(module, WKW120_THREAD_FREE, 0);
    exports.Drain = (WK_W120_THREAD_DRAIN_FN)WkW120PeldrGetProcAddress(module, WKW120_THREAD_DRAIN, 0);
    exports.Prepare = (WKW120_PREPARE_THREAD_FN)WkW120PeldrGetProcAddress(module, WKW120_PREPARE_THREAD_GROUP, 0);
    exports.Activate = (WKW120_THREAD_STATE_FN)WkW120PeldrGetProcAddress(module, WKW120_ACTIVATE_THREAD_GROUP, 0);
    exports.Ready = (WKW120_THREAD_STATE_FN)WkW120PeldrGetProcAddress(module, WKW120_THREAD_READY, 0);
    exports.Control = (WKW120_THREAD_CONTROL_FN)WkW120PeldrGetProcAddress(module, WKW120_THREAD_CONTROL, 0);
    if (!exports.Allocate || !exports.Free || !exports.Drain || !exports.Prepare ||
        !exports.Activate || !exports.Ready || !exports.Control)
        return 0;
#if !defined(MUTATE_THREAD_SKIP_RESIDENCY) && !defined(WK_W120_THREAD_CANDIDATE)
    if (!candidate->Verify(module, profile, &exports))
        return 0;
#endif

#ifdef WK_W120_THREAD_CANDIDATE
    setPrintLog = (WKW120_SET_THREAD_PRINT_LOG_FN)WkW120PeldrGetProcAddress(
        module, WKW120_SET_THREAD_PRINT_LOG, 0);
    if (!setPrintLog) return 0;
    setPrintLog(WkW120Debug);
#endif

    wkThreadProvider.Schedule = candidate->Schedule;
    wkThreadProvider.ArmRetry = candidate->ArmRetry;
    wkThreadProvider.Drain = exports.Drain;
    wkThreadServices.Context = &wkThreadProvider;
    wkThreadServices.Allocate = exports.Allocate;
    wkThreadServices.Free = exports.Free;
    wkThreadServices.Lock = wkThreadLock;
    wkThreadServices.Unlock = wkThreadUnlock;
    wkThreadServices.HandleNamespace = candidate->HandleNamespace;
    wkThreadServices.IsThread = candidate->IsThread;
    wkThreadServices.HandleWaitTarget = candidate->HandleWaitTarget;
    wkThreadServices.RequestDrain = wkThreadRequestDrain;
    wkThreadExports = exports;
    wkThreadPlatform.Services = &wkThreadServices;
    wkThreadPlatform.Base.CurrentVmmThread = currentVmmThread;
#ifdef WK_W120_THREAD_CANDIDATE
    wkThreadPlatform.Base.Abi = WK_W120_THREAD_CANDIDATE_ABI;
#else
    wkThreadPlatform.Base.Abi = WK_W120_THREAD_QUALIFIED_ABI;
#endif
    wkThreadPlatform.Base.Profile = profile;
    return &wkThreadPlatform.Base;
}

unsigned WK_CDECL WkW120ThreadControl(unsigned long message, unsigned long subject)
{
    if (!wkThreadControl) return 0;
    wkThreadControl(message, subject);
    return 1;
}

static int wkPrepareThreadProfiles(unsigned long module, unsigned profiles,
    WKW120_THREAD_STATE_FN *activate, WKW120_THREAD_STATE_FN *ready)
{
    const WKW120_THREAD_PLATFORM *platform;
    int prepared = 0;

    if (!profiles || wkThreadPreparing || wkThreadControl)
        return 0;
    wkThreadPreparing = 1;
    platform = WkW120QualifiedThreadPlatform(module, wkThreadProfile() & profiles,
        WkW600VmmCurrentThread);
    if (platform) {
        prepared = wkThreadExports.Prepare(platform) != 0;
        if (prepared) {
            *activate = wkThreadExports.Activate;
            *ready = wkThreadExports.Ready;
            wkThreadControl = wkThreadExports.Control;
        } else {
            /* A refused SYS prepare retains no callback or context. */
            wkThreadProvider.Drain = 0;
            wkThreadPlatform.Base.Profile = 0;
        }
    }
    wkThreadPreparing = 0;
    return prepared;
}

static int WK_CDECL wkPrepareThreadGroup(void *ctx, unsigned long module,
    WKW120_THREAD_STATE_FN *activate, WKW120_THREAD_STATE_FN *ready)
{
#if defined(WK_W120_THREAD_CANDIDATE) || defined(MUTATE_THREAD_RELEASE_MASK)
    unsigned profiles = WKW120_THREAD_SE | WKW120_THREAD_ME;
#else
    unsigned profiles = WK_W120_THREAD_PROFILES;
#endif
    (void)ctx;
#ifdef WK_W120_THREAD_ROUTE_0150
    profiles &= WKW120_THREAD_SE | WKW120_THREAD_ME;
#endif
    return wkPrepareThreadProfiles(module, profiles, activate, ready);
}
#endif

#ifdef WKW120_600_PLATFORM
typedef void (WKW120_STDCALL *WK600_NOTIFY)(unsigned long, unsigned long);
typedef unsigned long (WK_CDECL *WK600_CURRENT_THREAD)(void);
typedef void (WK_CDECL *WK600_STACK_CALLBACK)(void *);
typedef void (WK_CDECL *WK600_STACK_SWITCH)(WK600_STACK_CALLBACK, void *, void *, unsigned long);
typedef WK600_NOTIFY (WKW120_STDCALL *WK600_SET_PLATFORM)(WK600_CURRENT_THREAD, WK600_STACK_SWITCH);

void WK_CDECL WkW600CallOnMyStack(WK600_STACK_CALLBACK callback, void *argument, void *top, unsigned long bytes);
int WK_CDECL WkW600PowerAvailable(void);
unsigned long WK_CDECL WkW600RegisterPower(unsigned long (WK_CDECL *handler)(unsigned long,
    unsigned long), unsigned long priority);

static unsigned long wk600Module;
static WK600_NOTIFY wk600Notify;
static enum {
    WK600_POWER_UNTRIED,
    WK600_POWER_RETRY,
    WK600_POWER_DONE
} wk600PowerState;

void WK_CDECL WkW600DestroyThread(unsigned long thread)
{
    static int logged;
    if (!wk600Notify) return;
    if (!logged) {
        logged = 1;
        WkW120Debug("WKW120: 6.00 Destroy_Thread notify\r\n");
    }
    wk600Notify(0, thread);
}

static unsigned long WK_CDECL wk600Power(unsigned long event, unsigned long flags)
{
    /* VPOWERD.H: PF_SUSPEND_INTS_OFF is past the veto phases. Resume
     * phase 1 runs after the interrupt-off phase and timer update. */
    (void)flags;
    if (!wk600Notify) return 0;
    if (event == 2) wk600Notify(1, 0);
    else if (event == 5) wk600Notify(2, 0);
    return 0;
}

static void wk600TryPowerRegistration(int retry)
{
    wk600PowerState = WK600_POWER_DONE;
    if (!wk600Notify) return;
    if (retry)
        WkW120Debug("WKW120: 6.00 power handler retry at Init_Complete\r\n");
    if (!WkW600PowerAvailable()) {
        if (!retry) wk600PowerState = WK600_POWER_RETRY;
        WkW120Debug("WKW120: 6.00 VPOWERD registration service unavailable\r\n");
        return;
    }
    WkW120Debug("WKW120: 6.00 registering power handler\r\n");
    /* VPOWERD.H: PHPL_UNKNOWN with PHPL_HANDLE_INTS_OFF in the low byte. */
    if (WkW600RegisterPower(wk600Power, 0x800000a5UL))
        WkW120Debug("WKW120: VPOWERD power handler registration failed\r\n");
    else
        WkW120Debug("WKW120: 6.00 power handler registered\r\n");
}

void WK_CDECL WkW120VxdInitComplete(void)
{
    if (wk600PowerState == WK600_POWER_RETRY) wk600TryPowerRegistration(1);
}

static void wk600SetPlatform(void)
{
    WK600_SET_PLATFORM set;
    if (!wk600Module) {
        WkW120Debug("WKW120: 6.00 supplement unavailable\r\n");
        return;
    }
    WkW120Debug("WKW120: 6.00 resolving platform setter\r\n");
    set = (WK600_SET_PLATFORM)WkW120PeldrGetProcAddress(wk600Module, "WkW600SetPlatform", 0);
    if (!set) {
        WkW120Debug("WKW120: 6.00 platform setter unavailable\r\n");
        return;
    }
    WkW120Debug("WKW120: 6.00 calling platform setter\r\n");
    wk600Notify = set(WkW600VmmCurrentThread, WkW600CallOnMyStack);
    if (!wk600Notify) {
        WkW120Debug("WKW120: 6.00 platform notify unavailable\r\n");
        return;
    }
    WkW120Debug("WKW120: 6.00 platform set\r\n");
    if (wk600PowerState == WK600_POWER_UNTRIED) wk600TryPowerRegistration(0);
}
#endif

#ifdef WKW120_600_PLATFORM
/* Driver image lifetime (record 0083, section 3.3): VXDLDR counts a
 * reference acquired by the supplement using the module's base name.
 * Count includes Base while NTKERN owns its reference and one per hold.
 * With Base clear, holds share the most recent reference until Count is
 * zero. Owed also counts references superseded by reloads. Bindings
 * remember a generation without contributing to Count.
 *
 * The mutex serializes the supplement's loader calls and slot creation
 * and retirement. The interrupt mask protects counts and tokens at
 * DISPATCH_LEVEL. Loader calls can block. */
#define WK_IMAGE_SLOTS 256
#define WK_IMAGE_GEN_MASK 0x00ffffffUL
#define WK_IMAGE_RETIRE_SLOTS 16
#define WK_IMAGE_NAME_PART 255
typedef struct {
    unsigned long Module;
    unsigned long NameHash;
    void *Entry;
    unsigned long Count;
    int Base;
    unsigned long Owed;
    unsigned long Gen;
} WK_IMAGE_SLOT;
static WK_IMAGE_SLOT wkImages[WK_IMAGE_SLOTS];
static struct {
    unsigned long Seq;
    unsigned long Module;
    unsigned long NameHash;
} wkImageRetired[WK_IMAGE_RETIRE_SLOTS];
static unsigned long wkImageRetireSeq, wkImageMutex;
static int wkImageLive, wkImageFull, wkMeThunks, wkEntryHooked, wkLoadHooked;
/* NTKERN's free routine follows its entry thunk by 0x12 bytes on 98 FE,
 * SE and Me (0x1efc6, 0x1f1c6, 0x213bc); its call returns at +0xe. No
 * reference is taken until that free is recognised (record 0083, 3.3). */
static int wkNtkernFreeKnown;

/* The load windows (record 0083, section 3.3). NTKERN.VXD's loaders ask
 * _PELDR_GetEntryPoint for a driver image's entry just before they create
 * its driver object and call DriverEntry (98 SE file offset 0x1f4a1, FE
 * 0x1f2ab, Me 0x216b3), call _PELDR_InitCompleted when DriverEntry has
 * succeeded (SE 0x873e through 0x8720 from 0x266a2 and 0x26bbc, FE 0x8522,
 * Me 0x9ae0) and free the image by _PELDR_FreeModule when it has failed.
 * Between the two a driver is inside DriverEntry. NTKERN's IoDeleteDevice
 * of a driver's last device runs an unload unless the driver object's
 * Flags bit 0 (DRVO_UNLOAD_INVOKED) is set (SE 0xee0e, set at 0xeecf; FE
 * 0xe903, 0xe9c1; Me 0x10635, 0x106f9), which no other code of NTKERN reads
 * or writes; a failing DriverEntry's loader then releases the same driver
 * object and service name again. Windows unloads only after an unload
 * request. The guard of the 98-family IoDeleteDevice form sets the flag for
 * a driver whose image is in a window, and the success of its DriverEntry
 * clears it again, so that NTKERN's own unload of a loaded driver's last
 * device stays as it is. A window the table cannot take is not opened:
 * that load keeps NTKERN's behaviour.
 *
 * Only NTKERN's loader opens a window and only NTKERN's free closes one
 * as failed: each hook is given its caller's return address, and the code
 * there is compared with NTKERN's. The entry lookup's caller (98 FE
 * 0x1f28e, SE 0x1f484, Me 0x21696, the one routine both loaders of each
 * system use) calls the VxDJmp thunk and stores the entry in its module
 * record: E8 rel32, then 59 89 46 0C (FE, SE) or 85 C0 59 89 46 0C (Me).
 * The free (FE 0x1efc6, SE 0x1f1c6, Me 0x213bc) is push 0, push [ebp+8],
 * the six-byte VxDCall, then 83 C4 08 C9 C3. The completion (FE 0x8504,
 * SE 0x8720, Me 0x9abc) is push [eax+4] (FF 70 04; on Me then or byte
 * [eax+10h], 2, 80 48 10 02), E8 rel32 to the VxDJmp thunk, then 59 C2 04
 * 00. Other callers (the supplement's own lookups, other VxDs) change
 * nothing. A window is matched at the free and the completion by the module
 * NTKERN asked for, so that nothing is looked up or read there. */
#define WK_ENTRY_SLOTS 16
typedef struct {
    void *Entry;                 /* the image's entry point, 0 when free */
    unsigned long Module;        /* the module NTKERN asked for */
    unsigned char *Driver;       /* the driver object whose flag the guard set */
} WK_ENTRY_SLOT;
static WK_ENTRY_SLOT wkEntries[WK_ENTRY_SLOTS];
static unsigned long wkEntriesBusy;
static int wkEntryFull, wkGuardLive, wkFreeHooked;

#ifdef WK_AVS_9X
#define WK_PREDEVICEINIT 0x10000000UL
typedef struct {
    unsigned long Module, Thread, Vm;
    void *Entry;
    void *Driver;
} WK_COLD_NATIVE;
static WK_COLD_NATIVE wkColdNative;
static WK_COLD_NATIVE wkColdScope;
static int wkColdBootSelected;
static int wkIfsMgrReady(void);
unsigned long WK_CDECL WkW120CurrentVm(void);
long WK_CDECL WkW120PeldrGetModuleUsage(unsigned long module);
static int wkColdBoot(void);
#endif

static int wkCodeIs(const unsigned char *at, const char *bytes, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; ++i)
        if (at[i] != (unsigned char)bytes[i]) return 0;
    return 1;
}

/* Recognise the NTKERN callers by the code around each service call
 * (record 0083, section 3.3). The entry and completion sites call (E8)
 * a VxDJmp thunk (int 20h with the jump bit, or FF 25 after VMM links it).
 * The free and load use a VxDCall (int 20h, or FF 15 after linking).
 * The load call is at FE 0x1effe, SE 0x1f1fe and Me 0x213f4. */
#define WK_CALLER_ENTRY 0
#define WK_CALLER_FREE 1
#define WK_CALLER_DONE 2
#define WK_CALLER_LOAD 3
#define WK_PELDR_ENTRY_JMP 0x0027800AUL
#define WK_PELDR_DONE_JMP 0x00278010UL
#define WK_PELDR_FREE_CALL 0x0027000EUL
#define WK_PELDR_LOAD_CALL 0x00270012UL

static unsigned long wkRead32(const unsigned char *p);

/* A VxDCall (link 0x15) or VxDJmp (link 0x25) of a service at code. */
static int wkServiceAt(const unsigned char *at, unsigned long service, unsigned char link)
{
    if (at[0] == 0xcd && at[1] == 0x20) return wkRead32(at + 2) == service;
    return at[0] == 0xff && at[1] == link;
}

/* The target of the E8 call whose return address is ret. */
static const unsigned char *wkCallTarget(const unsigned char *ret)
{
    return ret + (long)wkRead32(ret - 4);
}
static int wkNtkernCaller(const unsigned char *ret, int kind)
{
    if (!ret) return 0;
    if (kind == WK_CALLER_FREE)
        return wkCodeIs(ret - 11, "\x6a\x00\xff\x75\x08", 5) && wkCodeIs(ret, "\x83\xc4\x08\xc9\xc3", 5) &&
            wkServiceAt(ret - 6, WK_PELDR_FREE_CALL, 0x15);
    if (kind == WK_CALLER_LOAD)
        return wkCodeIs(ret - 14, "\x6a\x00\xff\x75\x08\xff\x75\x0c", 8) &&
            wkCodeIs(ret, "\x83\xc4\x20\xc9\xc3", 5) &&
            wkServiceAt(ret - 6, WK_PELDR_LOAD_CALL, 0x15);
    if (kind == WK_CALLER_DONE)
        return ret[-5] == 0xe8 && wkCodeIs(ret, "\x59\xc2\x04\x00", 4) &&
            (wkCodeIs(ret - 8, "\xff\x70\x04", 3) || wkCodeIs(ret - 12, "\xff\x70\x04\x80\x48\x10\x02", 7)) &&
            wkServiceAt(wkCallTarget(ret), WK_PELDR_DONE_JMP, 0x25);
    return ret[-5] == 0xe8 &&
        (wkCodeIs(ret, "\x59\x89\x46\x0c", 4) || wkCodeIs(ret, "\x85\xc0\x59\x89\x46\x0c", 6)) &&
        wkServiceAt(wkCallTarget(ret), WK_PELDR_ENTRY_JMP, 0x25);
}
/* DRIVER_OBJECT (ntddk.h, x86): Flags at +0x8, DriverInit at +0x2c. */
#define WK_DRIVER_FLAGS 0x8
#define WK_DRIVER_INIT 0x2c
#define WK_DRVO_UNLOAD_INVOKED 1UL

/* Packed VXDLDR.H DeviceInfo and ObjectInfo (98 DDK). A PE module
 * embeds DeviceInfo at +0x29 and gives DI_DDB the value 1 (record 0083,
 * section 3.3). Only the fields through DI_ObjInfo are used here. */
#pragma pack(push, 1)
typedef struct {
    unsigned int LinearAddress, Size, ObjType, Resident;
} WK_LOADER_OBJECT;
typedef struct WK_LOADER_DEVICE {
    struct WK_LOADER_DEVICE *Next;
    unsigned char LoadCount;
    void *Ddb;
    unsigned short DeviceId;
    char *ModuleName;
    unsigned int Signature, ObjCount;
    const WK_LOADER_OBJECT *ObjInfo;
} WK_LOADER_DEVICE;
#pragma pack(pop)

#define WK_IMAGE_MUTEX_WAIT 5UL  /* VMM.H: BLOCK_SVC_INTS | BLOCK_ENABLE_INTS */
WK_LOADER_DEVICE *WK_CDECL WkW120GetDeviceList(void);
unsigned long WK_CDECL WkW120CreateMutex(long boost, unsigned long flags);
void WK_CDECL WkW120EnterMutex(unsigned long mutex, unsigned long flags);
void WK_CDECL WkW120LeaveMutex(unsigned long mutex);
int WK_CDECL WkW120HookEntryAsked(void);
int WK_CDECL WkW120HookLoad(void);
long WK_CDECL WkW120LoadModule2Below(const unsigned long *args);
void *WK_CDECL WkW120ImageEntryPoint(unsigned long module);
int WK_CDECL WkW120HookImageFree(void);
long WK_CDECL WkW120ImageFreeNow(unsigned long module, unsigned long list);

static unsigned long wkRead32(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 |
        (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

/* On Me, DriverInit names a thunk at +0x11 of NTKERN's nonpaged
 * record. The thunk pushes that record, pushes a routine, then returns.
 * The record stores the entry at +0xc (record 0083, section 3.3). */
static void *wkImageEntryOf(void *init)
{
    const unsigned char *code = (const unsigned char *)init;
    if (!wkMeThunks || !code) return init;
    if (code[0] != 0x68 || code[5] != 0x68 || code[10] != 0xc3 ||
        wkRead32(code + 1) != ((unsigned long)(size_t)(code - 0x11) & 0xffffffffUL))
        return init;
    return (void *)(size_t)wkRead32(code - 0x11 + 0xc);
}

/* Fold the loader's name as its comparison does (record 0083, section 3.3). */
static unsigned long wkImageNameHash(const char *s)
{
    unsigned long hash = 2166136261UL;
    unsigned char c;
    while ((c = (unsigned char)*s++) != 0) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        hash = (hash ^ c) * 16777619UL;
    }
    return hash & 0xffffffffUL;
}

/* Publish a new base reference under the mutex. Callbacks can still
 * change Count and Owed while LoadModule runs. */
static WK_IMAGE_SLOT *wkImageAddBase(unsigned long module, void *entry)
{
    WK_IMAGE_SLOT *slot = 0, *empty = 0;
    unsigned long flags, hash, loaded = 0;
    unsigned i;
    flags = WkW120Mask();
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) {
        if (wkImages[i].Module == module) {
            slot = &wkImages[i];
            break;
        }
        if (!wkImages[i].Module && !empty) empty = &wkImages[i];
    }
    if (slot && slot->Base) {
        WkW120Unmask(flags);
        return slot;
    }
    WkW120Unmask(flags);

    if (!slot) slot = empty;
    if (!slot) {
        if (!wkImageFull) {
            wkImageFull = 1;
            WkW120Debug("WKW120: image hold table full\r\n");
        }
        return 0;
    }
    if (WkW120PeldrLoadModule(&loaded, *(const char **)(size_t)(module + 8), 0) != 0) {
        WkW120Debug("WKW120: image loader reference refused\r\n");
        return 0;
    }
    if (loaded != module) {
        if (loaded) (void)WkW120ImageFreeNow(loaded, 0);
        WkW120Debug("WKW120: image loader reference returned a different module\r\n");
        return 0;
    }
    hash = wkImageNameHash(*(const char **)(size_t)(module + 8));
    flags = WkW120Mask();
    if (slot->Count) ++slot->Owed;  /* The new reference covers surviving holds. */
    slot->Module = module;
    slot->NameHash = hash;
    slot->Entry = entry;
    slot->Base = 1;
    ++slot->Count;
    WkW120Unmask(flags);
    return slot;
}

static long wkImageBound(void *entry, void **token)
{
    unsigned long flags = WkW120Mask();
    long result = -1;
    unsigned i;
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) {
        WK_IMAGE_SLOT *slot = &wkImages[i];
        if (slot->Entry != entry) continue;
        result = -2;
        if (slot->Count) {
            *token = (void *)(size_t)((slot->Gen << 8) | i);
            result = 0;
            break;
        }
    }
    WkW120Unmask(flags);
    return result;
}

/* VXDLDR's device list and object arrays are locked. Walk them with
 * interrupts masked, then confirm the entry through PELDR at PASSIVE_LEVEL. */
static unsigned long wkImageFindModule(void *entry)
{
    unsigned long flags = WkW120Mask();
    const WK_LOADER_DEVICE *device = WkW120GetDeviceList();
    unsigned long module = 0;
    size_t address = (size_t)entry;
    for (; device && !module; device = device->Next) {
        unsigned i;
        if (device->Ddb != (void *)1) continue;
        for (i = 0; i < device->ObjCount; ++i) {
            const WK_LOADER_OBJECT *object = &device->ObjInfo[i];
            if (address >= object->LinearAddress &&
                address - object->LinearAddress < object->Size) {
                module = (unsigned long)(size_t)((const unsigned char *)device - 0x29);
                break;
            }
        }
    }
    WkW120Unmask(flags);
    return module;
}

static long WKW120_STDCALL wkImageBind(void *init, int passive, void **token)
{
    void *entry;
    long result;
    unsigned long module;
    *token = 0;
    if (!wkNtkernFreeKnown) return 0;   /* nothing to hold on this NTKERN */
    entry = wkImageEntryOf(init);
    if (!entry) return -1;
    result = wkImageBound(entry, token);
    if (result != -1 || !passive) return result;

    WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
    result = wkImageBound(entry, token);
    if (result == -1) {
        module = wkImageFindModule(entry);
        if (module && WkW120ImageEntryPoint(module) == entry && wkImageAddBase(module, entry))
            result = wkImageBound(entry, token);
    }
    WkW120LeaveMutex(wkImageMutex);
    return result;
}

/* A token can be stale even when its slot holds a different live image. */
static WK_IMAGE_SLOT *wkImageToken(void *token)
{
    size_t value = (size_t)token;
    WK_IMAGE_SLOT *slot = &wkImages[value & (WK_IMAGE_SLOTS - 1)];
    return value && slot->Count && slot->Gen == (value >> 8) ? slot : 0;
}

static int WKW120_STDCALL wkImageHold(void *token)
{
    unsigned long flags = WkW120Mask();
    WK_IMAGE_SLOT *slot = wkImageToken(token);
    if (slot) ++slot->Count;
    WkW120Unmask(flags);
    return slot != 0;
}

static int WKW120_STDCALL wkImageRelease(void *token)
{
    unsigned long flags = WkW120Mask();
    WK_IMAGE_SLOT *slot = wkImageToken(token);
    int owed = 0;
    if (slot && --slot->Count == 0) {
        ++slot->Owed;
        owed = 1;
    }
    WkW120Unmask(flags);
    return owed;
}

/* Drain one slot under the mutex. Keep its entry visible with Count zero
 * during the service so a concurrent bind can report -2. */
static void wkImageDrain(WK_IMAGE_SLOT *slot)
{
    unsigned long flags = WkW120Mask();
    while (slot->Owed) {
        --slot->Owed;
        WkW120Unmask(flags);
        if (WkW120ImageFreeNow(slot->Module, 0) != 0)
            WkW120Debug("WKW120: image loader reference free failed\r\n");
        flags = WkW120Mask();
    }
    if (slot->Module && !slot->Count && !slot->Base) {
        unsigned long seq = ++wkImageRetireSeq;
        unsigned index = (unsigned)(seq % WK_IMAGE_RETIRE_SLOTS);
        wkImageRetired[index].Seq = seq;
        wkImageRetired[index].Module = slot->Module;
        wkImageRetired[index].NameHash = slot->NameHash;
        slot->Module = 0;
        slot->Entry = 0;
        slot->Gen = (slot->Gen + 1) & WK_IMAGE_GEN_MASK;
        if (!slot->Gen) slot->Gen = 1;
    }
    WkW120Unmask(flags);
}

static void WKW120_STDCALL wkImageFreeOwed(void)
{
    unsigned i;
    WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) wkImageDrain(&wkImages[i]);
    WkW120LeaveMutex(wkImageMutex);
}

static int wkImageNameMatches(const char *name, const char *base)
{
    for (;;) {
        unsigned char a = (unsigned char)*name++, b = (unsigned char)*base++;
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return 0;
        if (!a) return 1;
    }
}

/* Retail VXDLDR SplitPath (record 0083, section 3.3; FE 0x4ee0,
 * SE 0x5110, Me 0x78b0). LoadModule2 appends the extension including
 * its dot to the stem and compares the name at record +8 (SE 0x4ff0). */
static void wkImageLoadKey(char *key, const char *path)
{
    const char *base, *dot = 0;
    unsigned n;

    if (*path && path[1] == ':') path += 2;
    base = path;
    for (; *path; ++path) {
        if (*path == '/' || *path == '\\') {
            base = path + 1;
            dot = 0;
        } else if (*path == '.') {
            dot = path;
        }
    }
    if (!dot) dot = path;
    for (n = 0; base != dot && n < WK_IMAGE_NAME_PART; ++n)
        *key++ = *base++;
    for (n = 0; dot != path && n < WK_IMAGE_NAME_PART; ++n)
        *key++ = *dot++;
    *key = 0;
}

/* Give the key its own frame so it is gone before the loader call.
 * Read the pageable path before taking the mutex (record 0083, section 3.3). */
static int wkImageLoadKept(const char *path, unsigned long *seq, unsigned long *keyHash)
{
    char key[2 * WK_IMAGE_NAME_PART + 1];
    unsigned i;
    wkImageLoadKey(key, path);
    *keyHash = wkImageNameHash(key);
    WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) {
        const WK_IMAGE_SLOT *slot = &wkImages[i];
        if (slot->Module && !slot->Base &&
            wkImageNameMatches(*(const char **)(size_t)(slot->Module + 8), key)) {
            WkW120LeaveMutex(wkImageMutex);
            return 1;
        }
    }
    *seq = wkImageRetireSeq;
    WkW120LeaveMutex(wkImageMutex);
    return 0;
}

/* Refuse to reopen an image whose INIT was discarded (record 0083,
 * section 3.3). File I/O below can wait for a worker that needs the mutex,
 * so check for a lost base or a same-name retirement after the service. */
long WK_CDECL WkW120LoadHook(const unsigned long *args, const unsigned char *caller)
{
    const char *path;
    unsigned long seq, keyHash, module, retired;
#ifdef WK_AVS_9X
    unsigned long thread = 0, vm = 0;
    char key[2 * WK_IMAGE_NAME_PART + 1];
#endif
    unsigned i;
    long result;
    if (!wkImageLive || !wkNtkernCaller(caller, WK_CALLER_LOAD))
        return WkW120LoadModule2Below(args);

    path = (const char *)(size_t)args[1];
    if (wkImageLoadKept(path, &seq, &keyHash)) goto refused_unlocked;

#ifdef WK_AVS_9X
    if (wkColdBoot()) {
        unsigned long flags;
        thread = WkW600VmmCurrentThread();
        vm = WkW120CurrentVm();
        flags = WkW120Mask();
        if (wkColdNative.Thread == thread) wkColdNative.Module = 0;
        WkW120Unmask(flags);
        wkImageLoadKey(key, path);
        /* VXDLDR.H: distinguish a file load from a cached handle. */
        if (!key[0] || WkW120PeldrGetModuleHandle(key)) thread = 0;
    }
#endif
    result = WkW120LoadModule2Below(args);
    if (result != 0) return result;

    module = *(const unsigned long *)(size_t)args[0];
    WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) {
        const WK_IMAGE_SLOT *slot = &wkImages[i];
        if (slot->Module == module && !slot->Base) goto drop_reference;
    }
    retired = wkImageRetireSeq - seq;
    for (i = 0; i < retired && i < WK_IMAGE_RETIRE_SLOTS; ++i) {
        unsigned long recent = wkImageRetireSeq - i;
        unsigned index = (unsigned)(recent % WK_IMAGE_RETIRE_SLOTS);
        if (wkImageRetired[index].Seq == recent && wkImageRetired[index].Module == module &&
            wkImageRetired[index].NameHash == keyHash)
            goto drop_reference;
    }
    if (retired <= WK_IMAGE_RETIRE_SLOTS) {
        WkW120LeaveMutex(wkImageMutex);
#ifdef WK_AVS_9X
        if (thread && vm && module && wkColdBoot() &&
            thread == WkW600VmmCurrentThread() && vm == WkW120CurrentVm() &&
            WkW120PeldrGetModuleUsage(module) == 1) {
            unsigned long flags = WkW120Mask();
            wkColdNative.Module = module;
            wkColdNative.Thread = thread;
            wkColdNative.Vm = vm;
            wkColdNative.Entry = 0;
            WkW120Unmask(flags);
            WkW120DebugPath("WKW120: KMDF cold observed fresh NTKERN LoadModule2 ", key, "");
        }
#endif
        return result;
    }
    WkW120Debug("WKW120: image retirement history overflowed\r\n");
    goto drop_reference;

refused:
    WkW120LeaveMutex(wkImageMutex);
refused_unlocked:
    WkW120Debug("WKW120: load of an image still held refused\r\n");
    return -11;                  /* PELDR_ERR_INIT_WASCOMPLETED */

drop_reference:
    (void)WkW120ImageFreeNow(module, 0);
    goto refused;
}

/* After NTKERN's entry lookup, acquire the base reference once its free
 * is recognised. Keep the refusal of a Base-clear image as a backstop
 * to the load hook (record 0083, section 3.3). If the delete guard is
 * live, open the load window for an accepted lookup. */
int WK_CDECL WkW120EntryAsked(unsigned long module, void *entry, const unsigned char *caller)
{
    unsigned long flags;
    unsigned i, empty = WK_ENTRY_SLOTS;
    if (!module || !entry || !wkNtkernCaller(caller, WK_CALLER_ENTRY)) return 0;
    if (!wkNtkernFreeKnown)
        wkNtkernFreeKnown = wkNtkernCaller(wkCallTarget(caller) + 0x12 + 0xe, WK_CALLER_FREE);
    if (wkImageLive && wkNtkernFreeKnown) {
        int kept = 0;
        WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
        flags = WkW120Mask();
        for (i = 0; i < WK_IMAGE_SLOTS; ++i)
            if (wkImages[i].Module == module) {
                kept = !wkImages[i].Base;
                break;
            }
        WkW120Unmask(flags);
        /* A mapping whose INIT the loader already discarded (record 0083,
         * section 3.3) never takes DriverEntry again. InitCompleted sets
         * VXDLDR +0x25 and discards INIT if +4 bit 1 KEEP_INIT is clear
         * (FE 0x4da3/0x4daa, SE 0x4fa3/0x4faa, Me 0x7745/0x774c). */
        if (!kept && wkRead32((const unsigned char *)(size_t)(module + 0x25)) &&
            !(*(const unsigned char *)(size_t)(module + 4) & 2))
            kept = 1;
        if (!kept) (void)wkImageAddBase(module, entry);
        WkW120LeaveMutex(wkImageMutex);
        if (kept) {
            WkW120Debug("WKW120: load of an image still held refused\r\n");
            return 1;
        }
    }
#ifdef WK_AVS_9X
    if (wkColdBoot()) {
        unsigned long thread = WkW600VmmCurrentThread(), vm = WkW120CurrentVm();
        flags = WkW120Mask();
        if (wkColdNative.Module == module) {
            if (wkColdNative.Thread == thread && wkColdNative.Vm == vm && !wkColdNative.Entry)
                wkColdNative.Entry = entry;
            else
                wkColdNative.Module = 0;
        }
        WkW120Unmask(flags);
    }
#endif
    if (!wkGuardLive) return 0;
    flags = WkW120Mask();
    for (i = 0; i < WK_ENTRY_SLOTS; ++i) {
        if (wkEntries[i].Entry == entry) break;
        if (!wkEntries[i].Entry && empty == WK_ENTRY_SLOTS) empty = i;
    }
    if (i == WK_ENTRY_SLOTS && empty < WK_ENTRY_SLOTS) {
        i = empty;
        wkEntries[i].Entry = entry;
        wkEntries[i].Driver = 0;
        ++wkEntriesBusy;
    }
    if (i < WK_ENTRY_SLOTS && wkEntries[i].Module != module) {
        wkEntries[i].Driver = 0;
        wkEntries[i].Module = module;
    }
    WkW120Unmask(flags);
    if (i == WK_ENTRY_SLOTS && !wkEntryFull) {
        wkEntryFull = 1;
        WkW120Debug("WKW120: load window table full; a DriverEntry is not guarded\r\n");
    }
    return 0;
}

/* A window ends: on success (completed) the flag the guard set is cleared. */
static int wkEntryClose(unsigned long module, int completed)
{
    unsigned long flags = WkW120Mask();
    unsigned char *driver = 0;
    unsigned i;
    int found = 0;
#ifdef WK_AVS_9X
    if (wkColdNative.Module == module) wkColdNative.Module = 0;
#endif
    if (wkEntriesBusy) for (i = 0; i < WK_ENTRY_SLOTS; ++i)
        if (wkEntries[i].Entry && wkEntries[i].Module == module) {
            driver = wkEntries[i].Driver;
            found = 1;
            wkEntries[i].Entry = 0;
            wkEntries[i].Module = 0;
            wkEntries[i].Driver = 0;
            --wkEntriesBusy;
            break;
        }
    if (completed && driver)
        *(unsigned long *)(driver + WK_DRIVER_FLAGS) &= ~WK_DRVO_UNLOAD_INVOKED;
    WkW120Unmask(flags);
    return found;
}

/* The _PELDR_FreeModule hook, before the service: NTKERN's free of an
 * image in a window ends it, DriverEntry having failed (the flag the guard
 * set stays, as Windows never unloads a driver whose DriverEntry failed).
 * The window has no effect on the image reference. */
int WK_CDECL WkW120EntryFreed(unsigned long module, const unsigned char *caller)
{
    return module && (wkEntriesBusy
#ifdef WK_AVS_9X
        || wkColdNative.Module == module
#endif
        ) && wkNtkernCaller(caller, WK_CALLER_FREE) && wkEntryClose(module, 0);
}

/* Under the mutex, after the owner's free: drop Base and drain a slot
 * that has no surviving holds; surviving holds drain it later
 * (record 0083, section 3.3). */
static void wkImageDropBase(unsigned long module)
{
    unsigned i;
    for (i = 0; i < WK_IMAGE_SLOTS; ++i) {
        WK_IMAGE_SLOT *slot = &wkImages[i];
        unsigned long flags;
        int idle;
        if (slot->Module != module || !slot->Base) continue;
        flags = WkW120Mask();
        slot->Base = 0;
        idle = --slot->Count == 0;
        if (idle) ++slot->Owed;
        WkW120Unmask(flags);
        if (idle) wkImageDrain(slot);
        break;
    }
}

/* Always pass the caller's free through and return its result. NTKERN's
 * free runs at PASSIVE_LEVEL. Serialize it with the supplement's calls
 * so lazy lookup cannot race that free, then drop Base and drain a slot
 * that has no surviving holds (record 0083, section 3.3). */
long WK_CDECL WkW120ImageFreeHook(unsigned long module, unsigned long list,
    const unsigned char *caller)
{
    long result;
    (void)WkW120EntryFreed(module, caller);
    if (!wkImageLive || !module || !wkNtkernCaller(caller, WK_CALLER_FREE))
        return WkW120ImageFreeNow(module, list);

    WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
    result = WkW120ImageFreeNow(module, list);
    wkImageDropBase(module);
    WkW120LeaveMutex(wkImageMutex);
    return result;
}

/* The KMDF bridge owns the loader reference of wdfldr.sys and
 * wdf01000.sys as NTKERN owns a driver's. A lazy bind during their
 * DriverEntry can give such an image a base, so the bridge's free goes
 * through the same serialized release: Base drops once the bridge's free
 * has succeeded (record 0084). */
static long WK_CDECL wkFreeKmdf(void *ctx, unsigned long module)
{
    long result;
    (void)ctx;
    if (!wkImageLive || !module) return WkW120PeldrFreeModule(module, 0);
    WkW120EnterMutex(wkImageMutex, WK_IMAGE_MUTEX_WAIT);
    result = WkW120PeldrFreeModule(module, 0);
    if (result == 0) wkImageDropBase(module);
    WkW120LeaveMutex(wkImageMutex);
    return result;
}

/* The _PELDR_InitCompleted hook, before the service: DriverEntry succeeded. */
void WK_CDECL WkW120EntryCompleted(unsigned long module, const unsigned char *caller)
{
    if (module && (wkEntriesBusy
#ifdef WK_AVS_9X
        || wkColdNative.Module == module
#endif
        ) && wkNtkernCaller(caller, WK_CALLER_DONE)) (void)wkEntryClose(module, 1);
}

/* The guard (WkW120SetDeleteGuard), from the IoDeleteDevice form at
 * PASSIVE_LEVEL: a driver whose image is in a window gets the flag set,
 * once, remembered for the clear. */
static void WKW120_STDCALL wkDeleteGuard(void *driverObject)
{
    unsigned char *driver = (unsigned char *)driverObject;
    unsigned long flags, *driverFlags;
    void *entry;
    unsigned i;
    if (!driver || !wkEntriesBusy) return;
    entry = wkImageEntryOf(*(void **)(driver + WK_DRIVER_INIT));
    if (!entry) return;
    driverFlags = (unsigned long *)(driver + WK_DRIVER_FLAGS);
    flags = WkW120Mask();
    for (i = 0; i < WK_ENTRY_SLOTS; ++i)
        if (wkEntries[i].Entry && wkEntries[i].Entry == entry) {
            if (!(*driverFlags & WK_DRVO_UNLOAD_INVOKED)) {
                *driverFlags |= WK_DRVO_UNLOAD_INVOKED;
                wkEntries[i].Driver = driver;
            }
            break;
        }
    WkW120Unmask(flags);
}

static unsigned long wkHoldModule;

/* Install the image hold hooks before publishing any option names.
 * A refused hook leaves the option off (record 0083, section 3.3).
 * Get_VMM_Version returns 045Ah on Me. */
static int wkHookImageHold(void)
{
    unsigned i;
    wkMeThunks = (WkW120VmmVersion() & 0xffffUL) >= 0x045aUL;
    if (!wkFreeHooked) wkFreeHooked = WkW120HookImageFree();
    if (!wkFreeHooked) {
        WkW120Debug("WKW120: _PELDR_FreeModule hook refused\r\n");
        return 0;
    }
    if (!wkEntryHooked) wkEntryHooked = WkW120HookEntryAsked();
    if (!wkEntryHooked) {
        WkW120Debug("WKW120: _PELDR_GetEntryPoint hook refused\r\n");
        return 0;
    }
    if (!wkLoadHooked) wkLoadHooked = WkW120HookLoad();
    if (!wkLoadHooked) {
        WkW120Debug("WKW120: _PELDR_LoadModule2 hook refused\r\n");
        return 0;
    }
    if (!wkImageMutex) wkImageMutex = WkW120CreateMutex(0, 0);
    if (!wkImageMutex) {
        WkW120Debug("WKW120: image hold mutex refused\r\n");
        return 0;
    }
    if (!wkImageLive) {
        for (i = 0; i < WK_IMAGE_SLOTS; ++i) wkImages[i].Gen = 1;
        wkImageLive = 1;
    }
    return 1;
}

/* Give the SYS image its four routines after the hooks are live. */
static void wkBindImageHold(void)
{
    typedef void (WKW120_STDCALL *SET_HOLD)(void *, void *, void *, void *);
    SET_HOLD set;
    if (!wkHoldModule || !wkImageLive) return;
    set = (SET_HOLD)WkW120PeldrGetProcAddress(wkHoldModule, "WkW120SetImageHold", 0);
    if (!set) return;
    set((void *)wkImageBind, (void *)wkImageHold, (void *)wkImageRelease, (void *)wkImageFreeOwed);
    WkW120Debug(wkMeThunks ? "WKW120: image hold bound (Me thunks)\r\n" : "WKW120: image hold bound\r\n");
}

int WK_CDECL WkW120HookEntryCompleted(void);
static unsigned long wkDeleteTable;

/* The image hold's hooks open the window and end a failed load's window.
 * Install the completion hook and register IoDeleteDevice before
 * enabling windows (record 0083, section 3.3). */
static void wkBindDeleteGuard(void)
{
    typedef void (WKW120_STDCALL *SET_GUARD)(void *);
    static const char *names[] = { "IoDeleteDevice" };
    static const unsigned short ordinals[] = { 0 };
    static void *addresses[1];
    SET_GUARD set;
    unsigned long table = 0;
    long rc;
    if (!wkHoldModule || !wkImageLive || wkDeleteTable) return;
    set = (SET_GUARD)WkW120PeldrGetProcAddress(wkHoldModule, "WkW120SetDeleteGuard", 0);
    addresses[0] = WkW120PeldrGetProcAddress(wkHoldModule, "W120_IoDeleteDevice98", 0);
    if (!set || !addresses[0]) return;
    if (!WkW120HookEntryCompleted()) {
        WkW120Debug("WKW120: VXDLDR hook refused; IoDeleteDevice is the system's\r\n");
        addresses[0] = 0;
        return;
    }
    rc = WkW120PeldrAddExportTable(&table, "ntoskrnl.exe", 1, 1, 1, names, ordinals, addresses, 0);
    if (rc == 0 && table) {
        wkDeleteTable = table;
        set((void *)wkDeleteGuard);
        wkGuardLive = 1;
        WkW120Debug("WKW120: IoDeleteDevice guard registered\r\n");
        return;
    }
    addresses[0] = 0;
    WkW120Debug("WKW120: IoDeleteDevice guard registration failed\r\n");
}
#endif

#ifndef WK_N51_VXD
/* A supplement load's hand-offs. The primary open (wkLoad) also gives the
 * debug sink and, with the option or the KMDF option, the native version,
 * the 6.00 module and the image hold; the AVStream probe's own open
 * (wkAvsOpen) leaves those as the primary open left them. Everything else
 * runs on every load, with no early return: the facts, the VMM
 * qualification, the platform, the remove-lock family, the page query and
 * the page services (handed over or withdrawn), the bus sources and the
 * system lookup. */
static void wkSupplementLoaded(unsigned long module, int option, int primary)
{
    typedef void (WKW120_STDCALL *SET_FACTS)(unsigned long, unsigned long, unsigned long);
    typedef unsigned long (WKW120_STDCALL *QUALIFY_PAGE_QUERY)(WK_W120_COPY_PTES);
    typedef void *(WK_CDECL *NATIVE_EXPORT)(const char *);
    typedef unsigned long (WKW120_STDCALL *SET_LOOKUP)(NATIVE_EXPORT);
    typedef void (WKW120_STDCALL *SET_CSD)(const unsigned short *);
    typedef void (WKW120_STDCALL *SET_CM_BUS)(WK_XP_CM_SOURCE);
    typedef void (WKW120_STDCALL *SET_PCI_READER)(WK_XP_PCI_READ);
    typedef unsigned long (WKW120_STDCALL *SET_PAGE_SERVICES)(const WK_XP_9X_PAGES *);
    typedef void (WKW120_STDCALL *SET_DEBUG_SINK)(void (WK_CDECL *)(const char *));
    SET_FACTS setFacts;
    SET_CSD setCsd;
    SET_LOOKUP setLookup;
    SET_PAGE_SERVICES setPages;
    QUALIFY_PAGE_QUERY qualifyPageQuery;
    unsigned minor = 0;
    unsigned long build = 0;
    int copyAvailable, fixedAvailable, pageServicesAvailable, platform;
    unsigned long gone = WK_9X_SLOTS_ALL;

    if (primary) {
        SET_DEBUG_SINK setSink = (SET_DEBUG_SINK)WkW120PeldrGetProcAddress(module, "WkW120SetDebugSink", 0);
        if (setSink) setSink(WkW120OutDebugString);
    }
    wkPageQueryQualified = wkUncachedQualified = 0;
    setFacts = (SET_FACTS)WkW120PeldrGetProcAddress(module, "WkW120Set9xFacts", 0);
    wkVersionQualified = wkLaterVersionQualified = wkOemQualified = wkBusQualified = wkCmBusBound = 0;
    if (setFacts) {
        unsigned short csd[WK_9X_CSD_CAPACITY];
        build = Wk9xQueryVersionAndCsd(WkW120RegOpenKey, WkW120RegQueryValueEx,
                                      WkW120RegCloseKey, &minor, csd);
        setCsd = (SET_CSD)WkW120PeldrGetProcAddress(module, "WkW120Set9xCsd", 0);
        if (setCsd) setCsd(csd);
        wkLaterVersionQualified = (minor == 10 && build == 2222) ||
                                  (minor == 90 && build == 3000);
        wkVersionQualified = wkLaterVersionQualified || (minor == 10 && build == 1998);
        /* The facts first: the platform, option and page hand-offs follow. */
        setFacts(minor, build, WkW120TestDebugInstalled());
    }
    pageServicesAvailable = wkQualifyVmmPageServices(wkVersionQualified, &copyAvailable, &fixedAvailable,
                                                     &gone);
    /* Reservations made earlier keep this table: they see what the
     * running VMM has lost before they call one of its services. */
    wkPageServices.Missing = gone;
    platform = wkSetPlatform98From(module, WkW120Entries, WkW120EntryCount, copyAvailable, fixedAvailable);
    /* The option's hand-offs are conditional; the page services below are
     * handed over (or withdrawn) on every load. */
    if (primary && (option || wkKmdfOption)) {
        if (option) wkSetNativeVersion(module);
#ifdef WKW120_600_PLATFORM
        if (platform && option == 2) wk600Module = module;
        /* Detection needs the hold before registration. The 6.00 power
         * bridge still binds after registration and is independent. */
        if (platform && WkW120PeldrGetProcAddress(module, "WkW120SetImageHold", 0)) {
            wkHoldModule = module;
            wkBindImageHold();
        }
#endif
    }
#ifndef WKW120_600_PLATFORM
    (void)platform;
#endif
    /* An FE reload can see the remove locks we published earlier.
     * Use the early detector only on a qualified later build. */
    if (wkLaterVersionQualified)
        wkSetSeLater(module);
    qualifyPageQuery = (QUALIFY_PAGE_QUERY)WkW120PeldrGetProcAddress(
        module, "WkW120QualifyPageQuery", 0);
    if (qualifyPageQuery)
        wkPageQueryQualified = qualifyPageQuery(copyAvailable ? WkW120CopyPageTable : NULL) != 0;

    /* Reserved aliases use the page-by-page query even when the recursive
     * view is unavailable. The allowlisted VMMs' _PageDecommit reloads
     * CR3 (98 FE/SE 14:01810, Me 7:01795) and can block on its mutex,
     * limiting the chain to APC_LEVEL. */
    setPages = (SET_PAGE_SERVICES)WkW120PeldrGetProcAddress(module, "WkW120SetPageServices", 0);
    if (setPages)
        wkUncachedQualified = setPages(pageServicesAvailable && qualifyPageQuery ? &wkPageServices : NULL) != 0;

    if (primary && option == 2 && !(gone & WK_9X_SLOT_RESERVE))
        WkW120PublishBadPointer((void **)WkW120PeldrGetProcAddress(module, "MmBadPointer", 0));

    if (wkVersionQualified) {
        SET_PCI_READER setPci = (SET_PCI_READER)WkW120PeldrGetProcAddress(module, "WkW120SetPciReader", 0);
        SET_CM_BUS setCmBus = (SET_CM_BUS)WkW120PeldrGetProcAddress(module, "WkW120SetCmBusSource", 0);
        unsigned long root;
        if (setPci) setPci(pciMechanism1Present() ? wkReadPci : 0);
        if (setCmBus && !WkW120CmLocate(&root, 0, 0) && root) {
            setCmBus(wkCmBusSource);
            wkCmBusBound = 1;
        }
        /* The supplement reads bus data through its own boot import
         * hal.dll!HalGetBusData (wkw120.common), bound by PELDR before
         * this load answered 0. The resident module lookup above is
         * no witness for it: _PELDR_GetModuleHandle answers 0 for
         * hal.dll and ntoskrnl.exe on these systems (record 0039,
         * section 2). */
        wkBusQualified = 1;
    }
    if (wkLaterVersionQualified) {
        setLookup = (SET_LOOKUP)WkW120PeldrGetProcAddress(module, "WkW120Set9xLookup", 0);
        if (setLookup && wkFindSystemExports())
            wkOemQualified = setLookup(wkNativeExport) != 0;
    }
}
#endif

static long WK_CDECL wkLoad(void *ctx, const char *file, unsigned long *module)
{
    char path[280];
    long rc;
#ifdef WK_N51_VXD
    int firstEdition = ((const WKN51_PUBLICATION *)ctx)->FirstEdition;
    WK51_SET_LOOKUP setLookup;
#endif
    if (!wkLibraryPath(path, file)) {
        WkW120Debug("WKW120: the Windows folder is not known; nothing loaded\r\n");
        return -1;
    }
#ifdef WK_N51_VXD
    rc = WkW120PeldrLoadModuleEx(module, path, 0, WKW120_PELDR_KEEP_INIT);
    if (rc || !*module) return rc ? rc : -1;
    setLookup = firstEdition ? 0 :
        (WK51_SET_LOOKUP)WkW120PeldrGetProcAddress(*module, "WkN51SetNativeLookup", 0);
    if ((!firstEdition && !setLookup) ||
        !WkW120PeldrGetProcAddress(*module, WKW120_SET_REGISTERED, 0)) {
        if (WkW120PeldrFreeModule(*module, 0) != 0)
            wkN51Log("could not release library: ", file);
        *module = 0;
        return -1;
    }
#ifdef WK_N51_DIAG
    {
        /* Bind all mapped variants, including FE, which has no
         * WkN51NativeProbe export. Older libraries still load normally. */
        WK_DIAG_BIND_9X bind = (WK_DIAG_BIND_9X)
            WkW120PeldrGetProcAddress(*module, WK51_BIND_DIAG, 0);
        if (bind) wkN51DiagClock = bind(wkN51DiagPublish);
    }
#endif
    if (!setLookup) return 0;
    setLookup(wkN51Lookup);
    wkN51Power = (WK51_POWER_SOURCE)WkW120PeldrGetProcAddress(*module, "WkN51PowerSource", 0);
    return 0;
#else
    rc = WkW120PeldrLoadModuleEx(module, path, 0, WKW120_PELDR_KEEP_INIT);
    if (rc || !*module) return rc;
    if (!wkListEq(file, WKW120_SUPPLEMENT)) return 0;
    wkSupplementLoaded(*module, ctx ? *(const int *)ctx : 0, 1);
    return 0;
#endif
}

#if defined(WKW120_600_PLATFORM) && !defined(WKW120_PLAT_TEST)
int WK_CDECL WkW600EjectAvailable(void);
typedef unsigned long (WK_CDECL *WK600_EJECT_SERVICE)(unsigned long, unsigned long);
unsigned long WK_CDECL WkW600RequestDeviceEjection(unsigned long node, unsigned long flags);

static int WK_CDECL wkBindDeviceEject(unsigned long module)
{
    typedef void (WKW120_STDCALL *SET_EJECT)(WK600_EJECT_SERVICE);
    SET_EJECT set;
    int available = WkW600EjectAvailable();
    if (available <= 0) return available;
    set = (SET_EJECT)WkW120PeldrGetProcAddress(module, "WkW120SetDeviceEject", 0);
    if (!set) return -1;
    set(WkW600RequestDeviceEjection);
    return 1;
}
#endif

static void *WK_CDECL wkResolve(void *ctx, unsigned long module, const char *name)
{
    (void)ctx;
#if defined(WKW120_600_PLATFORM) && !defined(WKW120_PLAT_TEST)
    {
        const char *probe = WKW120_BIND_DEVICE_EJECT, *p = name;
        while (*p && *p == *probe) { ++p; ++probe; }
        if (*p == *probe) return (void *)wkBindDeviceEject;
    }
#endif
    return WkW120PeldrGetProcAddress(module, name, 0);
}

#ifndef WK_N51_VXD
static void *wkBoundDetectorImport(const char *path)
{
    unsigned long module = 0;
    void **slot, *address;
    if (WkW120PeldrLoadModule(&module, path, 0) || !module) return 0;
    slot = (void **)WkW120PeldrGetProcAddress(module, "WkDetectedImport", 0);
    address = slot ? *slot : 0;
    if (WkW120PeldrFreeModule(module, 0)) return 0;
    return address;
}

static void *WK_CDECL wkNativeAddress(unsigned short number)
{
    char path[280];
    return wkDetectorPath(path, number) ? wkBoundDetectorImport(path) : 0;
}

void *WK_CDECL WkW120SehNativeHandler(void)
{
    char path[280];

    /* The native tables have no module handle (record 0039, section 2).
     * Let VXDLDR bind the detector's import before publishing our table. */
    return wkLibraryPath(path, "WKDSEH3.SYS") ? wkBoundDetectorImport(path) : 0;
}
#endif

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
#ifdef WK_N51_VXD
    (void)ctx;
    if (!number || number > WKN51_DETECTOR_COUNT) return -1;
    return wkN51Detection[number - 1];
#else
    unsigned short e, k;
    int baselineVersion = ctx && *(const int *)ctx;
    if (!wkVersionQualified || !wkLaterVersionQualified || !wkPageQueryQualified ||
        !wkOemQualified || !wkBusQualified || !wkCmBusBound || !wkUncachedQualified) {
        for (e = 0; e < WkW120EntryCount; ++e)
            for (k = 0; k < WkW120Entries[e].Count; ++k) {
                const WKW120_NAME *name = &WkW120Entries[e].Names[k];
                if (name->Detect != number) continue;
                if ((!baselineVersion && !wkLaterVersionQualified && wkExactName(name->Name, "PsGetVersion")) ||
                    (!baselineVersion && !wkVersionQualified && (wkExactName(name->Name, "RtlGetVersion") ||
                     wkExactName(name->Name, "RtlVerifyVersionInfo"))) ||
                    (!wkPageQueryQualified && wkExactName(name->Name, "MmIsAddressValid")) ||
                    (!wkUncachedQualified && (wkExactName(name->Name, "MmAllocateNonCachedMemory") ||
                     wkExactName(name->Name, "MmFreeNonCachedMemory") ||
                     wkExactName(name->Name, "MmAllocateContiguousMemorySpecifyCache") ||
                     wkExactName(name->Name, "MmFreeContiguousMemorySpecifyCache") ||
                     wkExactName(name->Name, "MmIsNonPagedSystemAddressValid"))) ||
                    (!wkOemQualified && wkExactName(name->Name, "NlsMbOemCodePageTag")) ||
                    (!wkBusQualified && wkExactName(name->Name, "HalGetBusDataByOffset")) ||
                    (!wkCmBusBound && wkExactName(name->Name, "IoQueryDeviceDescription")))
                    return -1;
            }
    }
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
    unsigned long override = publication->OrdinalBase;

    if (override) ordinalBase = override;
    if (publication->FirstEdition && !wkExactName(module, "ndis.sys")) {
        /* Keep the companion tables away from native and WKW120 ranges. */
        ordinalBase = wkExactName(module, "hal.dll") ? 0x1200 : 0x1100;
        rc = WkW120PeldrAddExportTable(table, module, functions, names, ordinalBase,
            nameList, ordinals, addresses, 0);
        return !rc && !*table ? -1 : rc;
    }
    if (publication->Early) {
        /* CONFIGMG is still setting up devloaders. Walk the tree only
         * when Device_Init handles publication. */
        WkW120Debug("WKN51: Register_DevLoader publishing ndis.sys\r\n");
    } else {
        wkN51ReportDevNodes("Device_Init before ndis.sys publication");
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
        WkW120Debug(publication->Early ? "WKN51: registered ndis.sys via Register_DevLoader\r\n" :
            "WKN51: registered ndis.sys via Device_Init\r\n");
    }
#endif
#ifdef WK_N51_VXD
    if (publication->FirstEdition && !rc && !*table) return -1;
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
#ifdef WK_N51_DIAG
    wkN51ResetDiag();
#else
    wkN51TablePublished = 0;
#endif
#elif defined(WKW120_600_PLATFORM)
    if (module == wk600Module) {
        /* VPOWERD may still call the registered handler after the free. */
        wk600Notify = 0;
        wk600PowerState = WK600_POWER_DONE;
        wk600Module = 0;
    }
    if (module == wkHoldModule) wkHoldModule = 0;
#endif
    return WkW120PeldrFreeModule(module, 0);
}

#ifndef WK_N51_VXD
/* WkLogWrite restores the caller's interrupt state before port output. */
void WK_CDECL WkW120DebugPair(const char *portText, const char *ringText)
{
    if (ringText) WkLogWrite(ringText);
    if (portText) WkW120DebugPort(portText);
}

/* The caller supplies the text around the path without the CRLF.
 * Preserve the port fragments and give the ring one bounded line. */
static void wkDebugPathPair(const char *prefix, const char *path,
    const char *portSuffix, const char *ringSuffix)
{
    const char *parts[3];
    char line[WK_LOG_MAX_LINE];
    unsigned at = 0, i;

    parts[0] = prefix;
    parts[1] = wkLogBasename(path);
    parts[2] = ringSuffix;
    for (i = 0; i < 3; ++i) {
        const char *p = parts[i];
        while (*p && at < sizeof(line) - 3) line[at++] = *p++;
    }
    line[at++] = '\r';
    line[at++] = '\n';
    line[at] = 0;
    WkW120DebugPair(prefix, line);
    WkW120DebugPort(path);
    WkW120DebugPort(portSuffix);
    WkW120DebugPort("\r\n");
}

void WK_CDECL WkW120DebugPath(const char *prefix, const char *path, const char *suffix)
{
    wkDebugPathPair(prefix, path, suffix, suffix);
}
#endif

/* The core supplies a bounded, NUL-terminated body without a line ending.
 * Preserve the complete body at the port, even when it exceeds the ring limit. */
static void WK_CDECL wkLog(void *ctx, const char *text)
{
#ifdef WK_N51_VXD
    (void)ctx;
    WkW120Debug(text);
#else
    char line[WK_LOG_MAX_LINE];
    unsigned long at = 0;

    (void)ctx;
    while (at < sizeof(line) - 3 && text[at]) {
        line[at] = text[at];
        ++at;
    }
    line[at++] = '\r';
    line[at++] = '\n';
    line[at] = 0;
    WkW120DebugPair(text, line);
    WkW120DebugPort("\r\n");
#endif
}

/* The option in force (0042, sections 4.1 and 4.5): the setting read by
 * WkVerCapOptIn's rule; with it on, the mark found ignores it for the start
 * (logged) and is deleted at Kernel32_Initialized, or the mark is written
 * and flushed first, the selected option returned only when both succeeded. */
#if !defined(WK_N51_VXD) || defined(WK_N51_DIAG)
#define WKW120_ERROR_INVALID_FUNCTION 1UL
#define WKW120_ERROR_NOT_READY        21UL
#define WKW120_ERROR_WRITE_FAULT      29UL
#define WKW120_ERROR_NOT_SUPPORTED    50UL
#define WKW120_ERROR_INVALID_PARAMETER 87UL
#define WKW120_ERROR_INSUFFICIENT_BUFFER 122UL
#define WKW120_ERROR_BUSY             170UL

unsigned long WK_CDECL WkW120LinPageLock(unsigned long page, unsigned long count, unsigned long flags);
unsigned long WK_CDECL WkW120LinPageUnLock(unsigned long page, unsigned long count, unsigned long flags);
#ifdef WK_N51_DIAG
#define WK_CALLER_LIMIT (sizeof(WK_DIAG_REQUEST) > sizeof(WK_DIAG_REPLY) ? \
                         sizeof(WK_DIAG_REQUEST) : sizeof(WK_DIAG_REPLY))
#else
#define WK_CALLER_LIMIT WK_LOG_RING_BYTES
#endif

/* Windows 98 SE DDK VWIN32.H DIOCParams and VMM.H DIOC_OPEN (0) and
 * DIOC_CLOSEHANDLE (-1), as in the WINWDM.386 gateway. */
typedef struct {
    unsigned long Internal1, VmHandle, Internal2, Code;
    unsigned long In, InBytes, Out, OutBytes, Returned, Overlapped;
    unsigned long Device, Process;
} WKW120_DIOC;

static void wkUnlockCaller(unsigned long address, unsigned long bytes)
{
    if (bytes) WkW120LinPageUnLock(address >> 12, ((address + bytes - 1) >> 12) - (address >> 12) + 1, 0);
}

static int wkLockCaller(unsigned long address, unsigned long bytes, int write)
{
    unsigned long first, last, page;
#ifdef WK_N51_DIAG
    unsigned entry;
#else
    unsigned long entry;
#endif
    /* VMM.H P_PRES, P_USER and P_WRITE; see vxd_plat.c's caller arena. */
    unsigned long need = write ? 7UL : 5UL;

    if (!bytes) return 1;
    if (address < 0x00400000UL || bytes > WK_CALLER_LIMIT ||
        address > 0xC0000000UL - bytes) return 0;
    first = address >> 12;
    last = (address + bytes - 1) >> 12;
    for (page = first; page <= last; ++page) {
        /* PAGEMARKDIRTY (VMM.H). Keep the caller's pages resident
         * across the copy. */
        if (!WkW120LinPageLock(page, 1, write ? 0x80000000UL : 0)) break;
#ifdef WK_N51_DIAG
        if (!WkN51ProbeCopyPageTable((unsigned)page, 1, &entry, 0) || (entry & need) != need) {
#else
        if (!WkW120CopyPageTable(page, 1, &entry, 0) || (entry & need) != need) {
#endif
            WkW120LinPageUnLock(page, 1, 0);
            break;
        }
    }
    if (page > last) return 1;
    if (page > first) WkW120LinPageUnLock(first, page - first, 0);
    return 0;
}

#endif

#ifdef WK_N51_DIAG
/* W32_DEVICEIOCONTROL runs in the issuing Win32 thread (PASSIVE_LEVEL
 * equivalent), per the Windows 98 DDK VMM documentation and VWIN32.H
 * DIOCParams. Pin the caller pages first. The mask protects the table
 * copy and its resident uptime thunk against publication and rollback.
 * Encode the reply and touch caller pages with the incoming flags restored. */
unsigned long WK_CDECL WkN51VxdControl(const WKW120_DIOC *p)
{
    const unsigned long inBytes = sizeof(WK_DIAG_REQUEST);
    const unsigned long outBytes = sizeof(WK_DIAG_REPLY);
    const unsigned long countBytes = sizeof(WK_DIAG_U32);
    unsigned long status = WKW120_ERROR_INVALID_PARAMETER;
    WK_DIAG_REQUEST request;
    unsigned flags;
    ULONG now = 0;

    if (!p) return status;
    if (p->Code == 0 || p->Code == 0xffffffffUL) return 0;
    if (p->Code != WK51_DIAG_SNAPSHOT) return WKW120_ERROR_INVALID_FUNCTION;
    if (p->Overlapped) return WKW120_ERROR_NOT_SUPPORTED;
    if (p->InBytes != inBytes) return status;
    if (p->OutBytes < outBytes) return WKW120_ERROR_INSUFFICIENT_BUFFER;
    if (!p->Returned ||
        (p->Returned >= p->Out ? p->Returned - p->Out < outBytes :
                                p->Out - p->Returned < countBytes))
        return status;

    if (!wkLockCaller(p->In, inBytes, 0)) return status;
    request = *(const WK_DIAG_REQUEST *)p->In;
    wkUnlockCaller(p->In, inBytes);
    if (request.cbSize != inBytes || request.Version != WK_DIAG_VERSION) return status;
    if (!wkLockCaller(p->Out, outBytes, 1)) return status;
    if (wkLockCaller(p->Returned, countBytes, 1)) {
        flags = WkN51ProbeMask();
        if (!wkN51TablePublished || !wkN51DiagClock) {
            status = WKW120_ERROR_NOT_READY;
        } else if (wkN51SnapshotBusy) {
            status = WKW120_ERROR_BUSY;
        } else {
            unsigned i;
            wkN51SnapshotBusy = 1;
            wkN51Snapshot.Omitted = wkN51Diag.Omitted;
            for (i = 0; i < WK_DIAG_ROWS; ++i)
                wkN51Snapshot.Entries[i] = wkN51Diag.Entries[i];
            now = wkN51DiagClock();
            status = 0;
        }
        WkN51ProbeRestore(flags);
        if (!status) {
            int fill = WkDiagFill(&wkN51Snapshot, 0, now, &request, inBytes,
                (WK_DIAG_REPLY *)p->Out, outBytes);
            flags = WkN51ProbeMask();
            wkN51SnapshotBusy = 0;
            WkN51ProbeRestore(flags);
            if (fill == WK_DIAG_OK) *(WK_DIAG_U32 *)p->Returned = outBytes;
            else status = WKW120_ERROR_INVALID_PARAMETER;
        }
        wkUnlockCaller(p->Returned, countBytes);
    }
    wkUnlockCaller(p->Out, outBytes);
    return status;
}
#endif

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
/* The clock and interrupt thunks use the driver's default convention,
 * the same as the WK_LOG_ENV callbacks. */
unsigned long WkW120LogTime(void);
unsigned long WkW120LogDisable(void);
void WkW120LogRestore(unsigned long token);
unsigned long WK_CDECL WkW120IfsPresent(void);
unsigned long WK_CDECL WkW120FileCall(WK_FILE_CALL *call);
unsigned long WK_CDECL WkW120ScheduleLogSave(void);

static int wkLogReady, wkLogSaving, wkLogRetired, wkLogExitRequested, wkLogExitPending;
static int wkLogAutoSave;
static int wkEventReady, wkEventHeld;

static ULONG wkEventTime(void)
{
    return (ULONG)WkW120LogTime();
}

static int wkEventLock(ULONG *token)
{
    *token = (ULONG)WkW120LogDisable();
    if (wkEventHeld) {
        WkW120LogRestore(*token);
        return 0;
    }
    wkEventHeld = 1;
    return 1;
}

static void wkEventUnlock(ULONG token)
{
    wkEventHeld = 0;
    WkW120LogRestore(token);
}

static ULONG wkEventLoad(const volatile ULONG *value)
{
    return *value;
}

static void wkEventStore(volatile ULONG *value, ULONG level)
{
    *value = level;
}

static void wkEventLost(volatile ULONG *value)
{
    unsigned long token = WkW120LogDisable();
    ++*value;
    WkW120LogRestore(token);
}

static void wkEventMirror(const char *line, ULONG bytes)
{
    unsigned long token = WkW120LogDisable();
    (void)bytes;
    WkW120DebugPort(line);
    WkW120LogRestore(token);
}

static void wkEventText(const char *line, ULONG bytes)
{
    (void)bytes;
    WkLogWrite(line);
}

static unsigned long wkEventSetting(unsigned long key, const char *name)
{
    unsigned long type = 0, value = 0, bytes = sizeof(value);
    if (WkW120RegQueryValueEx(key, name, 0, &type, &value, &bytes) ||
        type != 4 /* REG_DWORD */ || bytes != sizeof(value))
        return 0;
    return value;
}

static void wkEventInit(void)
{
    static const WK_EVLOG_ENV env = {
        wkEventTime, wkEventLock, wkEventUnlock, wkEventLoad,
        wkEventStore, wkEventLost, wkEventMirror, wkEventText
    };
    unsigned long key = 0, level = 0, mirror = 0;

    if (wkEventReady) return;
    if (!WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KEY "\\Diagnostics", &key) && key) {
        level = wkEventSetting(key, "LogLevel");
        mirror = wkEventSetting(key, "LogMirror");
        WkW120RegCloseKey(key);
    }
    WkEvLogInit(&env, level, mirror);
    wkEventReady = 1;
    WkEvLogEvent(WK_EVLOG_W120, WK_EVLOG_START, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
}

static void wkDetectLogAutoSave(void)
{
    unsigned long vmmVersion = WkW120VmmVersion() & 0xffffUL;
    unsigned long version[3];

    /* Only 98 second edition: the queued save hung Millennium Edition's
     * restart after `leaving Windows, saving the log` (record 0093,
     * section 4), and first edition has no handoff shown. The VMM major and
     * minor do not identify the 4.10 edition: read the system build while
     * the registry is available at Device_Init. */
    wkLogAutoSave = vmmVersion == 0x040aUL && wkReadNativeVersion(version) &&
        version[0] == 4 && version[1] == 10 && version[2] >= 2222;
}

/* 1: the kit key is there; 0: it is gone; -1: the registry did not say.
 * Only a key known to be gone stops a save or removes files. */
static int wkLogKitState(void)
{
    unsigned long key = 0;
    long rc = WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KEY, &key);

    if (rc == WKW120_ERROR_FILE_NOT_FOUND || rc == 3 /* ERROR_PATH_NOT_FOUND */)
        return 0;
    if (rc != 0 || !key)
        return -1;
    WkW120RegCloseKey(key);
    return 1;
}

void WK_CDECL WkW120LogInit(void)
{
    static const WK_LOG_ENV env = { WkW120LogTime, WkW120LogDisable, WkW120LogRestore };

    if (wkLogReady) return;
    WkLogInit(&env);
#ifdef WK_CM_TRACE
    WkLogSetTrace(WK_TRACE_ALL);
#endif
    wkLogReady = 1;
}

static void wkReadLogTrace(void)
{
    static int read;
    unsigned long key = 0, value = 0, type = 0, bytes = 4, mask = 0;
    long rc;

    if (read) return;
    read = 1;
    rc = WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KEY "\\Diagnostics", &key);
    if (rc == 0 && key) {
        unsigned long autoValue = 0, autoType = 0, autoBytes = 4;
        long autoRc;
        int autoSave = 0;

        rc = WkW120RegQueryValueEx(key, "Trace", 0, &type, &value, &bytes);
        /* Record 0093, section 4: the automatic save is off unless this is 1. */
        autoRc = WkW120RegQueryValueEx(key, "AutoSave", 0, &autoType, &autoValue, &autoBytes);
        if (autoRc == WKW120_ERROR_MORE_DATA ||
            (autoRc == 0 && !WkLogParseAutoSave(autoValue, autoType, autoBytes, &autoSave)))
            WkW120Debug("WKW120: Diagnostics\\AutoSave is not a DWORD of 0 or 1, ignored\r\n");
        WkLogSetAutoSave(autoSave);
        WkW120RegCloseKey(key);
        if (rc == WKW120_ERROR_FILE_NOT_FOUND)
            WkW120Debug("WKW120: Diagnostics\\Trace is missing\r\n");
        else if (rc == WKW120_ERROR_MORE_DATA ||
                 (rc == 0 && !WkLogParseTrace(value, type, bytes, &mask))) {
            WkW120Debug("WKW120: Diagnostics\\Trace is not a DWORD of the defined bits, ignored\r\n");
            rc = 0;
        }
    }
    if (rc != 0 && rc != WKW120_ERROR_FILE_NOT_FOUND && rc != 3 /* ERROR_PATH_NOT_FOUND */)
        WkW120Debug("WKW120: the registry was not readable for Diagnostics\\Trace\r\n");
#ifdef WK_CM_TRACE
    mask |= WK_TRACE_ALL;
#endif
    WkLogSetTrace(mask);
}

/* WinError.h statuses returned to VWIN32. */
static unsigned long wkSaveLog(int automatic)
{
    unsigned long token = WkW120LogDisable();
    int saved = 0, kit = 1;

    /* A flush can wait, and two flushes would race the file rotation.
     * After WK_LOG_RETIRE no save starts at all. */
    if (wkLogSaving || wkLogRetired || !(token & 0x200UL)) {
        int retired = wkLogRetired;
        WkW120LogRestore(token);
        if (retired && automatic) WkW120Debug("WKW120: kit removal began, log not saved\r\n");
        return WKW120_ERROR_BUSY;
    }
    wkLogSaving = 1;
    WkW120LogRestore(token);
    if (automatic && (kit = wkLogKitState()) != 1) {
        /* Removal began (the uninstaller deletes the kit key first), or the
         * registry cannot tell: no save that could outlive the removal. */
        WkW120Debug(kit ? "WKW120: the kit key could not be read, log not saved\r\n"
                        : "WKW120: kit removed, log not saved\r\n");
    } else if (WkW120IfsPresent()) {
        if (automatic) WkW120Debug("WKW120: leaving Windows, saving the log\r\n");
        saved = WkLogSaveIfs(wkLogWindowsDirectory, WkW120FileCall);
        /* The uninstaller deletes the key before the files. A key gone now
         * may mean it deleted the files while this save ran: take back what
         * the save wrote (record 0093, section 6). */
        if (automatic && (kit = wkLogKitState()) == 0) {
            WkW120Debug(WkLogRemoveIfs(wkLogWindowsDirectory, WkW120FileCall)
                ? "WKW120: kit removed during the save, log files removed\r\n"
                : "WKW120: kit removed during the save, not every log file could be removed\r\n");
            saved = 0;
        } else if (automatic && kit < 0)
            WkW120Debug("WKW120: the kit key could not be read after the save, files kept\r\n");
    } else if (!automatic)
        saved = WkLogSaveIfs(wkLogWindowsDirectory, 0);
    else
        WkW120Debug("WKW120: log not saved: IFSMgr unavailable\r\n");
    token = WkW120LogDisable();
    wkLogSaving = 0;
    WkW120LogRestore(token);
    return saved ? 0 : WKW120_ERROR_WRITE_FAULT;
}

void WK_CDECL WkW120LogSaveEvent(void)
{
    unsigned long token = WkW120LogDisable();
    int pending = wkLogExitPending;

    wkLogExitPending = 0;
    WkW120LogRestore(token);
    if (pending) wkSaveLog(1);
}

void WK_CDECL WkW120VxdSystemExit(void)
{
    unsigned long token;

    if (!wkLogReady) return;
    token = WkW120LogDisable();
    if (wkLogExitRequested) {
        WkW120LogRestore(token);
        return;
    }
    wkLogExitRequested = 1;
    WkW120LogRestore(token);
    if (wkEventReady)
        WkEvLogEvent(WK_EVLOG_W120, WK_EVLOG_STOP, WK_EVLOG_INFO, 0, 0, 0, 0, 0);
    if (!WkLogGetAutoSave()) {
        WkW120Debug("WKW120: automatic log save is off (Diagnostics\\AutoSave), use KITCHK /LOG\r\n");
        return;
    }
    if (!wkLogAutoSave) {
        WkW120Debug("WKW120: automatic log save is off on this system, use KITCHK /LOG\r\n");
        return;
    }
    wkLogExitPending = 1;
    if (!WkW120ScheduleLogSave()) {
        wkLogExitPending = 0;
        WkW120Debug("WKW120: automatic log save is off on this system, use KITCHK /LOG\r\n");
    }
}

/* Caller thread level (PASSIVE_LEVEL equivalent), Windows 98 DDK
 * VWIN32.H DIOCParams and VMM.H _LinPageLock/_LinPageUnLock. Output
 * is resident here. WkEvLogCopy uses the existing bounded ring lock
 * and restores the incoming interrupt state on every return. */
static unsigned long wkLogEvents(const WKW120_DIOC *p, unsigned long *count)
{
    WK_DIAG_VXD_EVENTS *reply = (WK_DIAG_VXD_EVENTS *)p->Out;
    unsigned long bytes = 0, i;
    UCHAR *unused;

    if (p->InBytes || !p->Returned) return WKW120_ERROR_INVALID_PARAMETER;
    if (p->OutBytes < sizeof(*reply)) return WKW120_ERROR_INSUFFICIENT_BUFFER;
    if (p->Returned >= p->Out ? p->Returned - p->Out < sizeof(*reply) :
        p->Out - p->Returned < sizeof(*count)) return WKW120_ERROR_INVALID_PARAMETER;
    if (!wkEventReady) return WKW120_ERROR_NOT_READY;
    for (i = 0; i < 2 && !bytes; ++i)
        bytes = WkEvLogCopy(&reply->Header, sizeof(*reply) - offsetof(WK_DIAG_VXD_EVENTS, Header));
    if (!bytes) return WKW120_ERROR_BUSY;
    unused = (UCHAR *)&reply->Header + bytes;
    while (unused < (UCHAR *)(reply + 1)) *unused++ = 0;
    reply->cbSize = sizeof(*reply);
    reply->Version = WK_DIAG_VERSION;
    *count = sizeof(*reply);
    return 0;
}

static unsigned long wkLogControl(const WKW120_DIOC *p, unsigned long *count)
{
    unsigned long offset, total, mask;

    switch (p->Code) {
    case WK_LOG_EVENTS:
        return wkLogEvents(p, count);
    case WK_LOG_READ:
        if (p->InBytes != sizeof(WK_LOG_READ_REQUEST)) return WKW120_ERROR_INVALID_PARAMETER;
        offset = ((const WK_LOG_READ_REQUEST *)p->In)->Offset;
        *count = WkLogRead(offset, (void *)p->Out, p->OutBytes, &total);
        return offset < total && *count < total - offset ? WKW120_ERROR_MORE_DATA : 0;
    case WK_LOG_TRACE:
        if (p->InBytes != sizeof(mask)) return WKW120_ERROR_INVALID_PARAMETER;
        mask = *(const unsigned long *)p->In;
        if (mask & ~WK_TRACE_ALL) return WKW120_ERROR_INVALID_PARAMETER;
        if (p->OutBytes && p->OutBytes < sizeof(WK_LOG_INFO_REPLY))
            return WKW120_ERROR_INSUFFICIENT_BUFFER;
        WkLogSetTrace(mask);
        if (!p->OutBytes) return 0;
        break;
    case WK_LOG_SAVE:
        return wkSaveLog(0);
    case WK_LOG_CLEAR:
        WkLogClear();
        return 0;
    case WK_LOG_RETIRE: {
        /* Under the save's mask: a save finished before, or never starts. */
        unsigned long token = WkW120LogDisable();
        int busy = wkLogSaving;
        if (!busy) wkLogRetired = 1;
        WkW120LogRestore(token);
        return busy ? WKW120_ERROR_BUSY : 0;
    }
    case WK_LOG_INFO:
        if (p->OutBytes < sizeof(WK_LOG_INFO_REPLY)) return WKW120_ERROR_INSUFFICIENT_BUFFER;
        break;
    default:
        return WKW120_ERROR_INVALID_FUNCTION;
    }
    WkLogInfo((WK_LOG_INFO_REPLY *)p->Out);
    *count = sizeof(WK_LOG_INFO_REPLY);
    return 0;
}

unsigned long WK_CDECL WkW120VxdControl(const WKW120_DIOC *p)
{
    unsigned long count = 0, status = WKW120_ERROR_INVALID_PARAMETER;
    unsigned long countBytes;

    if (!p) return status;
    if (p->Code == 0 || p->Code == 0xffffffffUL) return 0;
    if (p->Code != WK_LOG_INFO && p->Code != WK_LOG_READ && p->Code != WK_LOG_TRACE &&
        p->Code != WK_LOG_SAVE && p->Code != WK_LOG_CLEAR && p->Code != WK_LOG_RETIRE &&
        p->Code != WK_LOG_EVENTS)
        return WKW120_ERROR_INVALID_FUNCTION;
    if (!wkLogReady) return WKW120_ERROR_NOT_READY;
    if (p->Overlapped) return WKW120_ERROR_NOT_SUPPORTED;
    countBytes = p->Returned ? sizeof(count) : 0;
    if (!wkLockCaller(p->In, p->InBytes, 0)) return status;
    if (wkLockCaller(p->Out, p->OutBytes, 1)) {
        if (wkLockCaller(p->Returned, countBytes, 1)) {
            status = wkLogControl(p, &count);
            if (countBytes) *(unsigned long *)p->Returned = count;
            wkUnlockCaller(p->Returned, countBytes);
        }
        wkUnlockCaller(p->Out, p->OutBytes);
    }
    wkUnlockCaller(p->In, p->InBytes);
    return status;
}

static long wkReadRegString(unsigned long key, const char *value, char *text, unsigned long capacity)
{
    unsigned long bytes = capacity, type = 0, n;
    long rc = WkW120RegQueryValueEx(key, value, 0, &type, text, &bytes);
    if (rc) return rc;
    if (type != WKW120_REG_SZ || bytes < 2 || bytes > capacity)
        return WKW120_ERROR_MORE_DATA;
    for (n = 0; n < bytes && text[n]; ++n) {}
    return n == bytes - 1 ? 0 : WKW120_ERROR_MORE_DATA;
}

static int wkReadPath(unsigned long key, const char *value, char *path)
{
    return wkReadRegString(key, value, path, WKW120_KMDF_PATH) == 0;
}

static int wkReadKmdfFolder(unsigned long key, char *path)
{
    WkwdfxLedger ledger;
    unsigned long bytes = sizeof(ledger), type = 0, n;
    const char *dir = (const char *)&ledger;

    if (WkW120RegQueryValueEx(key, WKW120_KMDF_VALUE, 0, &type, &ledger, &bytes) != 0)
        return 0;
    if (type == WKW120_REG_BINARY && bytes == sizeof(ledger) &&
        ledger.version == WKWDFX_LEDGER_VERSION) {
        dir = ledger.dir;
        bytes = sizeof(ledger.dir);
    } else if (type != WKW120_REG_SZ || bytes < 2 || bytes > WKW120_KMDF_PATH) {
        return 0;
    }
    for (n = 0; n < bytes && dir[n]; ++n) {}
    if (!n || n == bytes || (type == WKW120_REG_SZ && n != bytes - 1))
        return 0;
    do {
        path[n] = dir[n];
    } while (n--);
    return 1;
}

static int WK_CDECL wkKmdfImagePath(char *path)
{
    unsigned long key = 0;
    int ok;
    if (WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KMDF_SERVICE, &key) != 0 || !key)
        return 0;
    ok = wkReadPath(key, "ImagePath", path);
    WkW120RegCloseKey(key);
    return ok;
}

static WKW120_KMDF_IMAGE wkKmdfImages[WK_KMDF_OWN_IMAGES];
#if defined(WK_KMDF_COLD_ENABLED)
#include "wkw120cold-builds.h"
#endif
static const WK_COLD_BUILD wkKmdfColdBuilds[] = {
#ifdef WK_KMDF_COLD_BUILDS
    WK_KMDF_COLD_BUILDS
#endif
    { 0, { { 0, { 0 }, { 0, 0 } }, { 0, { 0 }, { 0, 0 } } } }
};
typedef struct {
    const char *Module, *Name, *Export;
} WK_COLD_PROVIDER;
typedef struct {
    const char *Build;
    const WK_COLD_PROVIDER *Names;
    unsigned Count, Length;
    unsigned char Hash[32];
} WK_COLD_PROVIDERS;
#if defined(_M_IX86) || defined(__i386__)
typedef char WK_COLD_PROVIDERS_X86_LAYOUT[
    (sizeof(WK_COLD_PROVIDERS) == 48 && offsetof(WK_COLD_PROVIDERS, Names) == 4 &&
     offsetof(WK_COLD_PROVIDERS, Count) == 8 && offsetof(WK_COLD_PROVIDERS, Length) == 12 &&
     offsetof(WK_COLD_PROVIDERS, Hash) == 16) ? 1 : -1];
#endif
#define WK_COLD_PROVIDER_MAX 192
#ifdef WK_KMDF_COLD_PROVIDERS
WK_KMDF_COLD_PROVIDERS
#endif
static const WK_COLD_PROVIDERS wkKmdfProviderSets[] = {
#ifdef WK_KMDF_COLD_PROVIDER_SETS
    WK_KMDF_COLD_PROVIDER_SETS
#endif
    { 0, 0, 0, 0, { 0 } }
};
static struct {
    const WK_COLD_PROVIDERS *Set;
    unsigned long Module;
    void *Addresses[WK_COLD_PROVIDER_MAX];
} wkKmdfLease;
static char wkKmdfProviderPath[WKW120_KMDF_PATH];
static const WK_COLD_BUILD *wkKmdfColdBuild;
static long wkKmdfColdSelection;
static long WK_CDECL wkKmdfColdContext(void *driver, void **proof);
static long WKW120_STDCALL wkKmdfColdAdoptedEntry(void *stub, const WKW120_KMDF_VENDOR *vendor,
                                                void *driver, void *path);
static const WK_COLD_IO wkKmdfColdIo;

static WK_KMDF_OWN wkKmdfOwn;

static int wkKmdfDword(unsigned long key, const char *name, unsigned long *value)
{
    unsigned int data;
    unsigned long bytes = sizeof(data), type = 0;
    if (WkW120RegQueryValueEx(key, name, 0, &type, &data, &bytes) != 0 ||
        type != WKW120_REG_DWORD || bytes != sizeof(data)) return 0;
    *value = data;
    return 1;
}

static int wkKmdfReadOwnBuild(unsigned long key)
{
    static const char *const sizes[] = { WK_KMDF_LDR_SIZE, WK_KMDF_LIB_SIZE };
    static const char *const sums[] = { WK_KMDF_LDR_SHA256, WK_KMDF_LIB_SHA256 };
    static const char *const entries[] = { "WdfLdrEntryRva", "Wdf01000EntryRva" };
    static const char *const images[] = { "WdfLdrImageSize", "Wdf01000ImageSize" };
    unsigned i;
    for (i = 0; i < WK_KMDF_OWN_IMAGES; ++i) {
        unsigned long bytes = sizeof(wkKmdfOwn.Sha256[i]), type = 0;
        if (!wkKmdfDword(key, sizes[i], &wkKmdfOwn.Size[i]) ||
            !wkKmdfOwn.Size[i] || wkKmdfOwn.Size[i] > WK_LIB_FILE_LIMIT ||
            WkW120RegQueryValueEx(key, sums[i], 0, &type, wkKmdfOwn.Sha256[i], &bytes) ||
            type != WKW120_REG_BINARY || bytes != sizeof(wkKmdfOwn.Sha256[i]) ||
            !wkKmdfDword(key, entries[i], &wkKmdfImages[i].EntryRva) ||
            !wkKmdfDword(key, images[i], &wkKmdfImages[i].Size) ||
            !WkWdfImageMetadataValid(wkKmdfImages[i].EntryRva, wkKmdfImages[i].Size))
            return 0;
    }
    return 1;
}

/* The Route value or its key was absent at Device_Init. */
static int wkKmdfSelectionMissing;
#define WKW120_KMDF_MISSING_VALUE "KmdfRegistrationMissing"

/* Read the active build at Device_Init and keep its metadata for the boot.
 * A missing route preserves WKWDFX for earlier installations. */
static int wkKmdfReadRoute(int qualified)
{
    char route[sizeof("microsoft") + 1];
    char path[sizeof(WK_KMDF_KIT_KEY "\\Builds\\") + WK_KMDF_BUILD_CHARS];
    unsigned long key = 0, n = 0;
    long rc = WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WK_KMDF_KIT_KEY, &key);
    wkKmdfOwn.Build[0] = 0;
    wkKmdfColdBuild = 0;
    wkKmdfColdSelection = 0;
    wkKmdfSelectionMissing = 0;
    if (rc == WKW120_ERROR_FILE_NOT_FOUND || rc == 3 /* ERROR_PATH_NOT_FOUND */) {
        wkKmdfSelectionMissing = 1;
        return WK_KMDF_ROUTE_MICROSOFT;
    }
    if (rc || !key) {
        WkW120Debug("WKW120: KMDF off: the kit's route key cannot be read\r\n");
        return WK_KMDF_ROUTE_OFF;
    }
    rc = wkReadRegString(key, "Route", route, sizeof(route));
    if (rc == WKW120_ERROR_FILE_NOT_FOUND || (!rc && WkLibSameName(route, "microsoft"))) {
        WkW120RegCloseKey(key);
        wkKmdfSelectionMissing = rc == WKW120_ERROR_FILE_NOT_FOUND;
        return WK_KMDF_ROUTE_MICROSOFT;
    }
    if (rc || !WkLibSameName(route, "own")) {
        WkW120RegCloseKey(key);
        WkW120Debug("WKW120: KMDF off: Route is not own or microsoft\r\n");
        return WK_KMDF_ROUTE_OFF;
    }
    rc = wkReadRegString(key, "ActiveBuild", wkKmdfOwn.Build, sizeof(wkKmdfOwn.Build));
    WkW120RegCloseKey(key);
    if (rc || !WkLibKmdfBuildName(wkKmdfOwn.Build)) {
        if (qualified && wkKmdfColdBuilds[0].Build) {
            wkKmdfColdSelection = rc ? WK_COLD_HASH : WK_COLD_PATH;
            return WK_KMDF_ROUTE_OWN;
        }
        WkW120Debug("WKW120: KMDF off: the own route has no valid ActiveBuild\r\n");
        return WK_KMDF_ROUTE_OFF;
    }
    if (qualified) wkKmdfColdBuild = WkColdSelect(wkKmdfColdBuilds, wkKmdfOwn.Build);
    if (wkKmdfColdBuild) {
        unsigned i, j;
        for (i = 0; i < WK_KMDF_OWN_IMAGES; ++i) {
            const WK_COLD_METADATA *record = &wkKmdfColdBuild->Images[i];
            wkKmdfOwn.Size[i] = record->Length;
            wkKmdfImages[i] = record->Image;
            for (j = 0; j < sizeof(record->Hash); ++j)
                wkKmdfOwn.Sha256[i][j] = record->Hash[j];
        }
        return WK_KMDF_ROUTE_OWN;
    }
    if (qualified && wkKmdfColdBuilds[0].Build) {
        const char *end = WkColdComponent(wkKmdfOwn.Build);
        wkKmdfColdSelection = !end || *end ? WK_COLD_PATH : WK_COLD_HASH;
    }
    WkLibCopy(path, sizeof(path), &n, WK_KMDF_KIT_KEY "\\Builds\\");
    WkLibCopy(path, sizeof(path), &n, wkKmdfOwn.Build);
    key = 0;
    if (WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, path, &key) || !key) {
        WkW120Debug("WKW120: KMDF off: the active build key cannot be read\r\n");
        return WK_KMDF_ROUTE_OFF;
    }
    rc = wkKmdfReadOwnBuild(key);
    WkW120RegCloseKey(key);
    if (!rc) {
        WkW120Debug("WKW120: KMDF off: invalid active build metadata\r\n");
        return WK_KMDF_ROUTE_OFF;
    }
    return WK_KMDF_ROUTE_OWN;
}

static long WK_CDECL wkLoadOwnKmdf(int framework, const char *path, unsigned long *module);

static long WK_CDECL wkValidateKmdfImage(int framework, const char *path,
    const void *entry, WKW120_KMDF_IMAGE *image)
{
    const WKW120_KMDF_IMAGE *record = &wkKmdfImages[framework];
    size_t address = (size_t)entry;
    unsigned long base, page, last;

    /* VXDLDR.H gives the entry address. The original PE32 header values
     * locate the image even when PELDR puts it inside a heap page. */
    if (!WkWdfImageMetadataValid(record->EntryRva, record->Size)) {
        WkW120Debug("WKW120: KMDF off: image metadata missing or invalid\r\n");
        return WKW120_KMDF_BAD_IMAGE;
    }
    if (address < record->EntryRva ||
        address - record->EntryRva > 0xffffffffUL - (record->Size - 1))
        goto bad;
    base = (unsigned long)(address - record->EntryRva);
    last = (base + (record->Size - 1)) >> 12;
    for (page = base >> 12; page <= last; ++page) {
        unsigned long pte = 0;
        unsigned long flags = WkW120MaskInterrupts();
        int present = WkW120CopyPageTable(page, 1, &pte, 0) && (pte & 1);
        WkW120RestoreInterrupts(flags);
        if (!present) goto bad;
    }
    *image = *record;
    {
        char portSuffix[sizeof(" base 0x00000000 size 0x00000000")] = " base 0x00000000 size ";
        char ringSuffix[sizeof(" size 0x00000000")] = " size ";
        unsigned at = sizeof(" base ") - 1;

        wkFormatHex(portSuffix + at, base);
        portSuffix[at + 10] = ' ';
        wkFormatHex(portSuffix + sizeof(" base 0x00000000 size ") - 1, record->Size);
        wkFormatHex(ringSuffix + sizeof(" size ") - 1, record->Size);
        wkDebugPathPair("WKW120: KMDF image ", path, portSuffix, ringSuffix);
    }
    return 0;

bad:
    WkW120DebugPath("WKW120: KMDF invalid mapped image ", path, "");
    return WKW120_KMDF_BAD_IMAGE;
}

static long WK_CDECL wkLoadKmdf(void *ctx, const char *file, unsigned long *module)
{
    (void)ctx;
    return WkW120PeldrLoadModuleEx(module, file, 0, WKW120_PELDR_KEEP_INIT);
}

static void *WK_CDECL wkKmdfNativeRemoveLockRelease(void)
{
    typedef void *(WK_CDECL *READ_IMPORT)(void);
    char path[280];
    unsigned long module = 0;
    READ_IMPORT readImport;
    void *release;
    if (!wkLibraryPath(path, "WKDREML.SYS") ||
        WkW120PeldrLoadModuleEx(&module, path, 0, WKW120_PELDR_KEEP_INIT) || !module)
        return 0;
    readImport = (READ_IMPORT)WkW120PeldrGetEntryPoint(module);
    release = readImport ? readImport() : 0;
    /* The address belongs to resident NTKERN, independent of this image. */
    if (WkW120PeldrFreeModule(module, 0)) return 0;
    return release;
}

/* The bridge's frees release a base a lazy bind gave its images. */
#ifdef WKW120_600_PLATFORM
#define WK_KMDF_FREE wkFreeKmdf
#else
#define WK_KMDF_FREE wkFreeLibrary
#endif
static const WKW120_LOADER wkKmdfLoader = {
    0, wkAllocate, wkFree, wkLoadKmdf, wkResolve, wkDetect,
    wkAddTable, wkRemoveTable, WK_KMDF_FREE, wkLog, 0, 0, 0, 0
};

/* Retain the boot diagnostic for KITCHK until the next good selection. */
static void wkKmdfNoteMissing(unsigned long key)
{
    char record[sizeof("installed") + 1];
    unsigned long previous, data = 1;
    if (wkKmdfSelectionMissing && !wkReadRegString(key, "Kmdf98Setup", record, sizeof(record)) &&
        WkLibSameName(record, "installed")) {
        WkW120Debug("WKW120: own KMDF registration missing: "
                    "Control\\WkWdf or its Route value is missing; re-run Setup\r\n");
        if (wkKmdfDword(key, WKW120_KMDF_MISSING_VALUE, &previous) && previous == 1)
            return;
        if (WkW120RegSetValueEx(key, WKW120_KMDF_MISSING_VALUE, 0, WKW120_REG_DWORD, &data, 4) == 0)
            WkW120RegFlushKey(key);
        return;
    }
    if (WkW120RegDeleteValue(key, WKW120_KMDF_MISSING_VALUE) == 0)
        WkW120RegFlushKey(key);
}

static int wkKmdfInstalled(unsigned long key)
{
    static const WKW120_KMDF_LOADER platform = {
        &wkKmdfLoader, WkW120PeldrGetEntryPoint, wkKmdfImagePath, wkValidateKmdfImage,
        wkKmdfNativeRemoveLockRelease, wkLoadOwnKmdf, wkKmdfColdContext,
        wkKmdfColdAdoptedEntry, &wkKmdfColdIo
    };
    char folder[WKW120_KMDF_PATH], kit[WKW120_KMDF_PATH];
    unsigned long pending, size = sizeof(pending), type = 0;
    unsigned minor = 0;
    unsigned long build = 0, vmm = WkW120VmmVersion() & 0xffffUL;
    int route, coldEdition;
    if (vmm == 0x040a || vmm == 0x045a)
        build = Wk9xQueryVersion(WkW120RegOpenKey, WkW120RegQueryValueEx,
                                  WkW120RegCloseKey, &minor);
    coldEdition = WkColdEdition(vmm, minor, build);
    wkColdBootSelected = 0;
    wkKmdfProviderPath[0] = 0;
    route = wkKmdfReadRoute(coldEdition);
    wkKmdfNoteMissing(key);
    if (route == WK_KMDF_ROUTE_OFF) return 0;
    if (route == WK_KMDF_ROUTE_OWN) {
        if (!wkReadPath(key, "InstallLocation", kit) ||
            !WkLibKmdfOwnFolder(folder, kit, wkKmdfOwn.Build)) {
            WkW120Debug("WKW120: KMDF off: the active build's folder is unavailable\r\n");
            return 0;
        }
        if (!WkW120KmdfPrepareOwn(&platform, folder, WkW120DebugPath)) return 0;
        if (coldEdition && wkKmdfColdBuilds[0].Build) {
            unsigned end = 0;
            while (folder[end]) ++end;
            /* WkLibKmdfOwnFolder appends one delimiter for PELDR. */
            if (!end || folder[end - 1] != '\\' ||
                end > sizeof(wkKmdfProviderPath) - sizeof("WKDPROV.SYS")) {
                if (!wkKmdfColdSelection) wkKmdfColdSelection = WK_COLD_PATH;
            } else {
                static const char leaf[] = "WKDPROV.SYS";
                unsigned i;
                for (i = 0; i < end; ++i) wkKmdfProviderPath[i] = folder[i];
                for (i = 0; i < sizeof(leaf); ++i) wkKmdfProviderPath[end + i] = leaf[i];
                folder[end - 1] = 0;
            }
            WkW120KmdfSetColdBuild(wkKmdfColdBuild, folder, wkKmdfColdSelection);
            wkColdBootSelected = wkKmdfColdBuild && !wkKmdfColdSelection;
            WkW120Debug("WKW120: KMDF cold Device_Init captured build\r\n");
        }
        WkW120Debug("WKW120: own KMDF active build registered\r\n");
        return 1;
    }
    /* Only a missing value clears the journal gate, irrespective of format. */
    if (WkW120RegQueryValueEx(key, WKWDFX_PENDING_NAME, 0, &type, &pending, &size)
        != WKW120_ERROR_FILE_NOT_FOUND) {
        WkW120Debug("WKW120: KMDF off: KmdfPending present or unreadable; run WKWDFX to recover\r\n");
        return 0;
    }
    if (!wkReadKmdfFolder(key, folder)) {
        WkW120Debug("WKW120: KMDF off: KmdfFiles not read\r\n");
        return 0;
    }
    if (!wkReadPath(key, "InstallLocation", kit)) {
        WkW120Debug("WKW120: KMDF off: InstallLocation not read\r\n");
        return 0;
    }
    if (!wkKmdfDword(key, "KmdfLdrEntryRva", &wkKmdfImages[0].EntryRva) ||
        !wkKmdfDword(key, "KmdfLdrImageSize", &wkKmdfImages[0].Size) ||
        !wkKmdfDword(key, "KmdfLibEntryRva", &wkKmdfImages[1].EntryRva) ||
        !wkKmdfDword(key, "KmdfLibImageSize", &wkKmdfImages[1].Size) ||
        !WkWdfImageMetadataValid(wkKmdfImages[0].EntryRva, wkKmdfImages[0].Size) ||
        !WkWdfImageMetadataValid(wkKmdfImages[1].EntryRva, wkKmdfImages[1].Size)) {
        WkW120Debug("WKW120: KMDF off: image metadata missing or invalid\r\n");
        return 0;
    }
    if (!WkW120KmdfPrepareWithLogPath(&platform, folder, kit, WkW120DebugPath)) {
        WkW120Debug("WKW120: KMDF off: KmdfFiles is not the kit's WKWDF folder\r\n");
        return 0;
    }
    WkW120Debug("WKW120: KMDF files and kit registered\r\n");
    return 1;
}

static long WK_CDECL wkReadOption(void *ctx)
{
    unsigned long key = 0, type = 0, data = 0, size = 0;
    long rc;
    int option = 0;
    wkKmdfOption = 0;
    if (ctx) *(int *)ctx = 0;
    rc = WkW120RegOpenKey(WKW120_HKEY_LOCAL_MACHINE, WKW120_KEY, &key);
    if (rc != 0 || !key) return 0;
    /* The size is the buffer's on the way in: a value longer than a DWORD
     * answers ERROR_MORE_DATA with its length, found but not understood. */
    size = sizeof(data);
    rc = WkW120RegQueryValueEx(key, WKW120_OPTION_VALUE, 0, &type, &data, &size);
    if (rc == 0 || rc == WKW120_ERROR_MORE_DATA) {
        unsigned notes = 0;
        option = (int)WkVerCapOptInLevel(1, type, size, rc == 0 ? data : 0UL, &notes);
        if (notes)
            WkW120Debug("WKW120: WdmApproximate not understood; the option is off\r\n");
    }
    wkKmdfOption = wkKmdfInstalled(key);
    if (option || wkKmdfOption) {
        type = 0; data = 0; size = sizeof(data);
        rc = WkW120RegQueryValueEx(key, WKW120_MARK_VALUE, 0, &type, &data, &size);
        if (rc == 0 || rc == WKW120_ERROR_MORE_DATA) {
            WkW120Debug("WKW120: LevelsPending found; the option is off for this start\r\n");
            option = 0;
            wkKmdfOption = 0;
            wkMarkDelete = 1;
        } else if (rc != WKW120_ERROR_FILE_NOT_FOUND) {
            /* A mark that cannot be read may be there: no recovery start is
             * lost by leaving the option off once. */
            WkW120Debug("WKW120: LevelsPending not read; the option is off for this start\r\n");
            option = 0;
            wkKmdfOption = 0;
        } else {
            data = 1;
            rc = WkW120RegSetValueEx(key, WKW120_MARK_VALUE, 0, WKW120_REG_DWORD, &data, 4);
            if (rc != 0) {
                WkW120Debug("WKW120: LevelsPending write failed; the option is off for this start\r\n");
                option = 0;
                wkKmdfOption = 0;
            } else {
                wkMarkDelete = 1;
                if (WkW120RegFlushKey(key) != 0) {
                    WkW120Debug("WKW120: LevelsPending flush failed; the option is off for this start\r\n");
                    option = 0;
                    wkKmdfOption = 0;
                }
            }
        }
    }
    WkW120RegCloseKey(key);
#ifdef WKW120_600_PLATFORM
    if ((option || wkKmdfOption) && !wkHookImageHold()) {
        WkW120Debug("WKW120: image hold unavailable; the option and KMDF are off for this start\r\n");
        option = 0;
        wkKmdfOption = 0;
    }
#endif
    option = option == 0x600 ? 2 : option != 0;
    if (ctx) *(int *)ctx = option;
    return option + (wkKmdfOption ? WKW120_KMDF_OPTION : 0);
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
static int wkNameEqual(const char *a, const char *b, int fold)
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

#include "wkavs9x.h"
#include "wkavs9x_names.h"
#include "ks_avstream_trace.h"

typedef char WK_AVS_LEASE_CAPACITY[(sizeof(wkAvsNames) / sizeof(wkAvsNames[0]) <= WK_AVS_9X_LEASES) ? 1 : -1];
typedef void *(WKW120_STDCALL *WK_AVS_PROVIDER)(const char *);
typedef void *(WK_CDECL *WK_AVS_DETECTOR)(void);
static WK_AVS_PROVIDER wkAvsProvider;
static unsigned long wkAvsSupplement;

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
    /* This resolver fills only the adopted image's imports. Native images
     * continue to bind the system's original HAL and NTKERN addresses. */
    if ((wkNameEqual(module, "hal.dll", 1) &&
         wkNameEqual(name, "KeAcquireSpinLockRaiseToSynch", 0)) ||
        (wkNameEqual(module, "ntoskrnl.exe", 1) &&
         wkNameEqual(name, "KeDelayExecutionThread", 0))) {
        if (wkAvsSupplement)
            *out = wkResolve(0, wkAvsSupplement, name);
        return *out ? 1 : -1;
    }
    for (i = 0; i < sizeof(wkAvsNames) / sizeof(wkAvsNames[0]); ++i) {
        WK_AVS_DETECTOR entry;
        if (!wkNameEqual(module, wkAvsNames[i].Module, 1) ||
            !wkNameEqual(name, wkAvsNames[i].Name, 0)) continue;
        if (!leases[i]) {
            unsigned long handle = 0;
            long rc = wkAvsLoadDetector(wkAvsNames[i].Detect, &handle);
#ifdef WK_AVS_QEMU_TRACE
            if (rc) WkAvsTraceValue("WKW120: AVStream detector rc=0x", rc);
#endif
            /* UNDEFINEDDLL: the detector's one imported module cannot be
             * found or loaded, so no native object of it can exist and an
             * alias in that module cannot resolve either. */
            if (rc == WKW120_PELDR_UNDEFINEDIMPORT && wkAvsNames[i].Alias) {
                rc = wkAvsLoadDetector(wkAvsNames[i].Alias, &handle);
#ifdef WK_AVS_QEMU_TRACE
                if (rc) WkAvsTraceValue("WKW120: AVStream detector rc=0x", rc);
#endif
            }
            if (rc == WKW120_PELDR_UNDEFINEDDLL || rc == WKW120_PELDR_UNDEFINEDIMPORT)
                return 0;
            if (rc || !handle) return -1;
            leases[i] = handle;
        }
        entry = (WK_AVS_DETECTOR)WkW120PeldrGetEntryPoint(leases[i]);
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

/* FE VXDLDR object 4+0304/0542 enters/leaves the transfer setup in
 * object 3+00e0/0160. Its 4+0a40/0a60 thunks get/set the current VM's
 * V86MMGR translation state. With no buffer, allocate 64 KB temporarily,
 * set AX to its paragraph and ECX/EDX to its size, then restore the saved
 * state before freeing it. Use VMMCall inside the register-saving thunks
 * where VXDLDR uses tail-jump thunks at 3+01d0/01d8.
 * Exec_VxD_Int takes flat protected-mode pointers
 * (DDK VMM.H VxDint; FE object 8+0fda/0fe9/0ff8/100d). */
typedef struct {
    unsigned long Available, Capacity, Segment, Vm;
} WK_AVS_XLAT;

typedef struct {
    unsigned long Ax, Bx, Cx, Dx;
    const void *Buffer;
} WK_AVS_DOS_REGS;

#define WK_AVS_XLAT_BYTES 0x10000UL

#ifdef WK_AVS_TRACE_TEST
unsigned long WK_CDECL wkAvsInitState(void);
void WK_CDECL wkAvsGetXlat(WK_AVS_XLAT *state);
void WK_CDECL wkAvsSetXlat(const WK_AVS_XLAT *state);
unsigned long WK_CDECL wkAvsAllocXlat(void);
unsigned long WK_CDECL wkAvsFreeXlat(void);
unsigned long WK_CDECL wkAvsDosInt(WK_AVS_DOS_REGS *regs);
#else
static __declspec(naked) unsigned long WK_CDECL wkAvsInitState(void)
{
    __asm {
        push fs
        pushad
        int 20h
        _emit 11h
        _emit 01h
        _emit 01h
        _emit 00h
        mov [esp+28], eax
        popad
        pop fs
        ret
    }
}

static __declspec(naked) void WK_CDECL wkAvsGetXlat(WK_AVS_XLAT *state)
{
    __asm {
        push fs
        pushad
        int 20h             /* Get_Cur_VM_Handle */
        _emit 01h
        _emit 00h
        _emit 01h
        _emit 00h
        mov edi, [esp+40]
        mov [edi+12], ebx
        int 20h             /* V86MMGR_Get_Xlat_Buff_State */
        _emit 0ah
        _emit 00h
        _emit 06h
        _emit 00h
        mov edi, [esp+40]
        mov [edi], ecx
        mov [edi+4], edx
        movzx eax, ax
        mov [edi+8], eax
        popad
        pop fs
        ret
    }
}

static __declspec(naked) void WK_CDECL wkAvsSetXlat(const WK_AVS_XLAT *state)
{
    __asm {
        push fs
        pushad
        mov edi, [esp+40]
        mov ecx, [edi]
        mov edx, [edi+4]
        mov eax, [edi+8]
        mov ebx, [edi+12]
        int 20h             /* V86MMGR_Set_Xlat_Buff_State */
        _emit 0bh
        _emit 00h
        _emit 06h
        _emit 00h
        popad
        pop fs
        ret
    }
}

static __declspec(naked) unsigned long WK_CDECL wkAvsAllocXlat(void)
{
    __asm {
        push fs
        pushad
        push 0
        push 10000h
        int 20h             /* _Allocate_Temp_V86_Data_Area */
        _emit 0a9h
        _emit 00h
        _emit 01h
        _emit 00h
        add esp, 8
        mov [esp+28], eax
        popad
        pop fs
        ret
    }
}

static __declspec(naked) unsigned long WK_CDECL wkAvsFreeXlat(void)
{
    __asm {
        push fs
        pushad
        int 20h             /* _Free_Temp_V86_Data_Area */
        _emit 0aah
        _emit 00h
        _emit 01h
        _emit 00h
        mov [esp+28], eax
        popad
        pop fs
        ret
    }
}

static __declspec(naked) unsigned long WK_CDECL wkAvsDosInt(WK_AVS_DOS_REGS *regs)
{
    __asm {
        push fs
        pushad
        mov edi, [esp+40]
        mov eax, [edi]
        mov ebx, [edi+4]
        mov ecx, [edi+8]
        mov edx, [edi+16]    /* Flat I/O pointer or zero for the seek offset. */
        push 21h
        int 20h             /* Exec_VxD_Int consumes the interrupt number. */
        _emit 8fh
        _emit 00h
        _emit 01h
        _emit 00h
        mov edi, [esp+40]
        movzx eax, ax
        mov [edi], eax
        movzx edx, dx
        mov [edi+12], edx
        sbb eax, eax
        neg eax
        mov [esp+28], eax
        cld
        popad
        pop fs
        ret
    }
}
#endif

static unsigned long wkAvsDosCall(unsigned long ax, unsigned long handle,
                                  unsigned long count, const void *buffer,
                                  unsigned long *result, int cold)
{
    WK_AVS_DOS_REGS regs = { ax, handle, count, 0, buffer };
    unsigned long carry = wkAvsDosInt(&regs);
    WkAvsTraceValue("WKW120: DOS function=0x", ax);
    WkAvsTraceValue("WKW120: DOS carry=0x", carry);
    WkAvsTraceValue("WKW120: DOS AX error=0x", carry ? regs.Ax : 0);
    if (cold) {
        char detail[] = " function 0x00000000 carry 0x00000000 AX 0x00000000";
        wkFormatHex(detail + sizeof(" function ") - 1, ax);
        detail[sizeof(" function 0x00000000") - 1] = ' ';
        wkFormatHex(detail + sizeof(" function 0x00000000 carry ") - 1, carry);
        detail[sizeof(" function 0x00000000 carry 0x00000000") - 1] = ' ';
        wkFormatHex(detail + sizeof(" function 0x00000000 carry 0x00000000 AX ") - 1, regs.Ax);
        WkW120DebugPath("WKW120: KMDF cold DOS", detail, "");
    }
    *result = (regs.Dx << 16) | regs.Ax;
    return carry;
}

/* An unsuccessful close or restore can leave the DOS context owned by
 * this attempt. Prevent a new transaction from using that context. */
static int wkKmdfDosRetained;
static int wkKmdfProviderHandleUncertain;

static int wkDosTransferEqual(const WK_AVS_XLAT *a, const WK_AVS_XLAT *b)
{
    return a->Available == b->Available && a->Capacity == b->Capacity &&
           a->Segment == b->Segment && a->Vm == b->Vm;
}

typedef long (*WK_DOS_INSPECT)(const char *path, const unsigned char *buffer, void *context);

static long wkDosReadImage(const char *path, unsigned char **buffer, unsigned long *size,
                           WK_AVS_IMAGE_ALLOC allocate, WK_DOS_INSPECT inspect, void *context)
{
    unsigned long area = 0, result, handle, bytes = 0, copied = 0, count;
    WK_AVS_XLAT saved, temporary, observed = { 0, 0, 0, 0 };
    const int cold = allocate == 0;
    int restore = 0;
    long status = WK_COLD_UNABLE;

    wkAvsGetXlat(&saved);
    if (!saved.Available) {
        area = wkAvsAllocXlat();
        if (!area) {
            if (cold) WkW120Debug("WKW120: KMDF cold V86 allocation failed\r\n");
            return status;
        }
        temporary.Available = temporary.Capacity = WK_AVS_XLAT_BYTES;
        temporary.Segment = (area >> 4) & 0xffffUL;
        temporary.Vm = saved.Vm;
        wkAvsSetXlat(&temporary);
    }
    if (cold) {
        wkAvsGetXlat(&observed);
        if (!observed.Available || !observed.Capacity || !observed.Segment ||
            observed.Available > observed.Capacity || observed.Vm != saved.Vm ||
            (area && !wkDosTransferEqual(&temporary, &observed))) {
            WkW120Debug("WKW120: KMDF cold V86 setup failed\r\n");
            goto done;
        }
        WkW120Debug("WKW120: KMDF cold V86 transfer ready\r\n");
    }

    /* Record 0050, section 4.1: read-only, deny-write DOS open; positive
     * short reads are consumed until the exact selected length is read. */
    if (wkAvsDosCall(0x3d20, 0, 0, path, &result, cold)) goto done;
    handle = result & 0xffffUL;
    if (wkAvsDosCall(0x4202, handle, 0, 0, &bytes, cold)) goto close;
    if (cold && bytes != *size) {
        status = WK_COLD_HASH;
        goto close;
    }
    if (!bytes || bytes > 0x1000000UL ||
        wkAvsDosCall(0x4200, handle, 0, 0, &result, cold) || result) goto close;
    if (allocate) *buffer = allocate(bytes);
    if (!*buffer) {
        status = WK_COLD_RESOURCES;
        goto close;
    }
    while (copied != bytes) {
        count = bytes - copied;
        if (count > 0x8000UL) count = 0x8000UL;
        if (cold && count > observed.Available) count = observed.Available;
        if (wkAvsDosCall(0x3f00, handle, count, *buffer + copied, &result, cold)) goto close;
        result &= 0xffffUL;
        if (!result || result > count) goto close;
        copied += result;
    }
    status = inspect ? inspect(path, *buffer, context) : 0;
    if (cold && inspect) {
        WK_AVS_XLAT current;
        wkAvsGetXlat(&current);
        if (!wkDosTransferEqual(&observed, &current)) {
            status = WK_COLD_UNABLE;
            restore = 1;
            WkW120Debug("WKW120: KMDF cold nested loader changed V86 state\r\n");
            wkAvsSetXlat(&observed);
            wkAvsGetXlat(&current);
            if (!wkDosTransferEqual(&observed, &current)) {
                wkKmdfDosRetained = 1;
                WkW120Debug("WKW120: KMDF cold DOS handle state uncertain\r\n");
                goto done;
            }
        }
    }
close:
    if (wkAvsDosCall(0x3e00, handle, 0, 0, &result, cold)) {
        if (cold) {
            wkKmdfDosRetained = 1;
            WkW120Debug("WKW120: KMDF cold DOS handle state uncertain\r\n");
        }
        if (cold || !status) status = WK_COLD_UNABLE;
    }
done:
    if (area || restore) {
        wkAvsSetXlat(&saved);
        if (cold) {
            wkAvsGetXlat(&observed);
            if (!wkDosTransferEqual(&saved, &observed)) {
                wkKmdfDosRetained = 1;
                WkW120Debug("WKW120: KMDF cold V86 restore failed; transfer storage retained\r\n");
                return WK_COLD_UNABLE;
            }
            WkW120Debug("WKW120: KMDF cold V86 transfer restored\r\n");
        }
        if (area && !wkAvsFreeXlat()) {
            if (cold) {
                wkKmdfDosRetained = 1;
                WkW120Debug("WKW120: KMDF cold V86 release failed\r\n");
            }
            return WK_COLD_UNABLE;
        }
    }
    if (!status) *size = bytes;
    return status;
}

static void *WK_CDECL wkAvsReadDosImage(const char *leaf, WK_AVS_IMAGE_ALLOC allocate,
                                      WK_AVS_IMAGE_FREE release, unsigned long *size)
{
    static const char subdir[] = "SYSTEM32\\DRIVERS\\";
    const char *dir = wkAvsWindowsDirectory, *s, *end;
    char path[sizeof(wkAvsWindowsDirectory) + sizeof(subdir) + 13], *p = path;
    unsigned char *data = 0;

    *size = 0;
    if (!((dir[0] >= 'A' && dir[0] <= 'Z') || (dir[0] >= 'a' && dir[0] <= 'z')) ||
        dir[1] != ':' || dir[2] != '\\') return 0;
    for (s = dir + 3; *s; s = end + 1) {
        end = WkColdComponent(s);
        if (!end) return 0;
        if (!*end) break;
    }
    end = WkColdComponent(leaf);
    if (!end || *end) return 0;
    while (*dir) *p++ = *dir++;
    if (p[-1] != '\\') *p++ = '\\';
    for (s = subdir; *s; ++s) *p++ = *s;
    while ((*p++ = *leaf++) != 0) { }

    if (wkDosReadImage(path, &data, size, allocate, 0, 0)) {
        if (data) release(data);
        return 0;
    }
    return data;
}

static int wkColdBoot(void)
{
    return wkColdBootSelected && wkAvsInitState() == WK_PREDEVICEINIT && !wkIfsMgrReady();
}

static int wkKmdfSameRoute(const WK_COLD_NATIVE *proof)
{
    return proof && proof == &wkColdScope && proof->Module &&
           proof->Thread == WkW600VmmCurrentThread() && proof->Vm == WkW120CurrentVm() &&
           wkColdBoot() && !wkKmdfDosRetained;
}

static long WK_CDECL wkKmdfColdRead(void *context, const char *path, unsigned char *bytes,
                                  unsigned long length)
{
    if (!wkKmdfSameRoute(context)) {
        WkW120Debug("WKW120: KMDF cold DOS read refused; native scope lost\r\n");
        return WK_COLD_UNABLE;
    }
    return wkDosReadImage(path, &bytes, &length, 0, 0, 0);
}

#ifdef WK_AVS_QEMU_TRACE
/* Windows 98 DDK VMM.H and IFSMGR.INC, and the register contract in
 * record 0008, section 3.3. As in WkPlatFileCall, keep the NTKERN caller's
 * FS and save the nonvolatile registers across IFSMgr_Ring0_FileIO.
 * Keep the service calls here so the release VxD has neither call site. */
typedef struct {
    unsigned long Eax, Ebx, Ecx, Edx;
    const void *Esi;
} WK_AVS_FILE_REGS;

#ifdef WK_AVS_TRACE_TEST
unsigned long WK_CDECL wkAvsFileCall(WK_AVS_FILE_REGS *);
#else
static __declspec(naked) unsigned long WK_CDECL wkAvsFileCall(WK_AVS_FILE_REGS *regs)
{
    __asm {
        push ebx
        push esi
        push edi
        mov edi, [esp+16]
        mov eax, [edi]
        mov ebx, [edi+4]
        mov ecx, [edi+8]
        mov edx, [edi+12]
        mov esi, [edi+16]
        int 20h
        _emit 32h
        _emit 00h
        _emit 40h
        _emit 00h
        mov edi, [esp+16]
        mov [edi], eax
        mov [edi+8], ecx
        sbb eax, eax
        neg eax
        pop edi
        pop esi
        pop ebx
        ret
    }
}
#endif

static unsigned long wkAvsImageCall(const char *operation, WK_AVS_FILE_REGS *regs)
{
    unsigned long carry;
    WkAvsTraceParts("WKW120: IFSMgr ", operation, "\r\n");
    carry = wkAvsFileCall(regs);
    WkAvsTraceValue("WKW120: IFSMgr carry=0x", carry);
    WkAvsTraceValue("WKW120: IFSMgr error=0x", carry ? regs->Eax & 0xffffUL : 0);
    (void)operation;
    return carry;
}

static void *WK_CDECL wkAvsReadImage(const char *leaf, WK_AVS_IMAGE_ALLOC allocate,
                                   WK_AVS_IMAGE_FREE release, unsigned long *size)
{
    static const char subdir[] = "SYSTEM32\\DRIVERS\\";
    const char *dir = wkAvsWindowsDirectory, *s;
    char path[sizeof(wkAvsWindowsDirectory) + sizeof(subdir) + 256], *p = path;
    unsigned long bytes = 0, handle;
    void *data = 0;
    int readOk = 0;
    WK_AVS_FILE_REGS regs = { 0xd500, 0x20, 0, 1, path }; /* R0_OPENCREATFILE, read/deny-write, existing */
    *size = 0;
    if (!((dir[0] >= 'A' && dir[0] <= 'Z') || (dir[0] >= 'a' && dir[0] <= 'z')) ||
        dir[1] != ':' || dir[2] != '\\') {
        WkAvsTrace("WKW120: IFSMgr Windows directory unavailable or nonabsolute\r\n");
        return 0;
    }
    while (*dir) *p++ = *dir++;
    if (p[-1] != '\\') *p++ = '\\';
    for (s = subdir; *s; ++s) *p++ = *s;
    for (s = leaf; *s; ++s) {
        char c = *s;
        if (s - leaf == 255 ||
            !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) break;
        *p++ = c;
    }
    if (*s || s == leaf || s[-1] == '.') {
        WkAvsTrace("WKW120: IFSMgr refused image leaf\r\n");
        return 0;
    }
    *p = 0;
    WkAvsTraceParts("WKW120: IFSMgr DOS path ", path, "\r\n");
    WkAvsTraceValue("WKW120: IFSMgr VMM init state=0x", wkAvsInitState());
    if (wkAvsImageCall("open", &regs)) return 0;
    handle = regs.Eax;
    regs.Eax = 0xd800;  /* R0_GETFILESIZE */
    regs.Ebx = handle;
    if (!wkAvsImageCall("size", &regs)) {
        bytes = regs.Eax;
        WkAvsTraceValue("WKW120: IFSMgr size bytes=0x", bytes);
        /* A driver image; a larger file is not one (16 MB bound). */
        if (bytes && bytes <= 0x1000000UL) data = allocate(bytes);
        if (data) {
            regs.Eax = 0xd600;  /* R0_READFILE, offset zero */
            regs.Ebx = handle;
            regs.Ecx = bytes;
            regs.Edx = 0;
            regs.Esi = data;
            readOk = !wkAvsImageCall("read", &regs);
            /* The bytes read are EAX; ECX keeps the count asked
             * (record 0008, section 3.4). */
            WkAvsTraceValue("WKW120: IFSMgr read bytes=0x", readOk ? regs.Eax : 0);
            readOk = readOk && regs.Eax == bytes;
        } else if (bytes) WkAvsTrace("WKW120: IFSMgr buffer allocation failed\r\n");
    }
    regs.Eax = 0xd700;  /* R0_CLOSEFILE */
    regs.Ebx = handle;
    if (wkAvsImageCall("close", &regs) || !readOk) {
        if (data) release(data);
        return 0;
    }
    *size = bytes;
    return data;
}
#endif

static void *WK_CDECL wkAvsPrivateKs(const char *name)
{
#ifdef WK_AVS_QEMU_TRACE
    static const WK_AVS_IMAGE_PROBE probe = { wkAvsInitState, wkAvsReadImage };
#endif
    static const WK_AVS_IMAGE_PROBE dos = { wkAvsInitState, wkAvsReadDosImage };
    if (wkNameEqual(name, WK_AVS_9X_IMAGE_DOS, 0)) return (void *)&dos;
#ifdef WK_AVS_QEMU_TRACE
    if (wkNameEqual(name, WK_AVS_9X_IMAGE_PROBE, 0)) return (void *)&probe;
#endif
    return wkAvsProvider(name);
}

static const char *WK_CDECL wkAvsConfigDirectory(void)
{
    return wkFolderOk ? wkAvsWindowsDirectory : NULL;
}

/* IFSMgr_Ring0_FileIO (Windows 98 DDK IFS.H, IFSMgr service 32h): the
 * function in EAX, its operands in EBX, ECX, EDX and ESI; 0 with EAX's
 * answer in *result, or IFSMgr's error code when carry is set. */
long WK_CDECL WkW120Ring0FileIo(unsigned long function, unsigned long ebx, unsigned long ecx,
                                unsigned long edx, void *esi, unsigned long *result);
#define WKW120_R0_OPENCREATFILE 0xD500UL
#define WKW120_R0_READFILE 0xD600UL
#define WKW120_R0_CLOSEFILE 0xD700UL
#define WKW120_R0_GETFILESIZE 0xD800UL
/* Windows 98 DDK IFS.H: ACCESS_READONLY (0) | SHARE_DENYWRITE (20h) |
 * OPEN_FLAGS_NOCRITERR (2000h) in BX, attributes 0 in CX and
 * ACTION_OPENEXISTING (1) in DX; IFSMGR.INC lists IFSMgr_Ring0_FileIO as
 * service 32h. */
#define WKW120_R0_OPEN_MODE 0x2020UL
#define WKW120_R0_ACTION_OPENEXISTING 1UL
/* IFSMgr_Get_Version (IFSMgr service 0), asked only after Get_DDB finds
 * IFSMgr (device 0040h): its version, or 0 when IFSMgr is absent or the
 * service answers with carry set. */
unsigned long WK_CDECL WkW120IfsMgrVersion(void);

/* IFSMgr can service a ring-0 file call once its own Device_Init has run:
 * its DDB (Get_DDB, device 0040h) carries DDB_DEVICE_INIT_DONE in
 * DDB_Flags, its service table holds a nonzero IFSMgr_Ring0_FileIO slot,
 * and it answers its version (Windows 98 DDK VMM.INC VxD_Desc_Block,
 * IFSMGR.INC). A DDB or table outside the locked system arena is not
 * read. CONFIGMG can enumerate, and NTKERN load a driver, before IFSMgr's
 * Device_Init (record 0109, section 6). */
static int wkIfsMgrReady(void)
{
    enum { IFSMGR_DEVICE_ID = 0x40, DDB_BYTES = 80, DDB_FLAGS = 0x0a, DDB_SERVICES = 48,
           DDB_SERVICE_COUNT = 52, DDB_DEVICE_INIT_DONE = 2, RING0_FILEIO = 0x32,
           IFSMGR_MAX_SERVICES = 0x1000 };
    const unsigned systemArena = 0xc0000000u, pageTableWindow = 0xff800000u;
    unsigned ddb = WkW120GetDdb(IFSMGR_DEVICE_ID);
    unsigned table, count, flags;
    if (ddb < systemArena || ddb > pageTableWindow - DDB_BYTES) return 0;
    flags = *(const volatile unsigned short *)(size_t)(ddb + DDB_FLAGS);
    table = *(const volatile unsigned *)(size_t)(ddb + DDB_SERVICES);
    count = *(const volatile unsigned *)(size_t)(ddb + DDB_SERVICE_COUNT);
    if (!(flags & DDB_DEVICE_INIT_DONE)) return 0;
    if (table < systemArena || count <= RING0_FILEIO || count > IFSMGR_MAX_SERVICES ||
        table > pageTableWindow - count * sizeof(unsigned))
        return 0;
    if (!*(const volatile unsigned *)(size_t)(table + RING0_FILEIO * sizeof(unsigned))) return 0;
    return WkW120IfsMgrVersion() != 0;
}

static long WKW120_STDCALL wkKmdfColdAdoptedEntry(void *stub, const WKW120_KMDF_VENDOR *vendor,
                                                void *driver, void *path)
{
    unsigned long flags, thread, vm;
    long status;
    if (!driver || !stub || !wkColdBoot() ||
        wkImageEntryOf(*(void **)((unsigned char *)driver + WK_DRIVER_INIT)) != stub)
        return vendor->Invoke(vendor->Entry, driver, path);

    thread = WkW600VmmCurrentThread();
    vm = WkW120CurrentVm();
    flags = WkW120Mask();
    if (wkColdScope.Module || !wkColdNative.Module || wkColdNative.Entry != stub ||
        wkColdNative.Thread != thread || wkColdNative.Vm != vm) {
        WkW120Unmask(flags);
        WkW120Debug("WKW120: KMDF cold adopted entry has no matching fresh VXDLDR load\r\n");
        return vendor->Invoke(vendor->Entry, driver, path);
    }
    wkColdScope = wkColdNative;
    wkColdNative.Module = 0;
    wkColdScope.Driver = driver;
    WkW120Unmask(flags);
    WkW120Debug("WKW120: KMDF cold adopted entry matched native VXDLDR load\r\n");
    status = vendor->Invoke(vendor->Entry, driver, path);
    flags = WkW120Mask();
    wkColdScope.Module = 0;
    WkW120Unmask(flags);
    WkW120Debug("WKW120: KMDF cold adopted entry scope closed\r\n");
    return status;
}

static long WK_CDECL wkKmdfColdContext(void *driver, void **proof)
{
    const WK_COLD_NATIVE *scope = &wkColdScope;
    unsigned long state = wkAvsInitState();
    char stateText[11];
    if (proof) *proof = 0;
    if (wkKmdfDosRetained) return WK_COLD_UNABLE;
    if (wkIfsMgrReady()) return WK_COLD_USE_PELDR;

    wkFormatHex(stateText, state);
    WkW120DebugPath("WKW120: KMDF cold IFSMgr unready, VMM init state ", stateText, "");
    /* DOSMGR.H declares no readiness query for this translation. Its DDB
     * is diagnostic only. Record 0050 section 4.1 reads the early path
     * through the NTKERN _PELDR_LoadModule2 call recognized above. */
    wkFormatHex(stateText, WkW120GetDdb(0x15) != 0);
    WkW120DebugPath("WKW120: KMDF cold DOSMGR descriptor present ", stateText, "");
    if (!proof || !wkKmdfSameRoute(scope) || scope->Driver != driver ||
        !WkColdContext(state, 1, 0, 1)) {
        WkW120Debug("WKW120: KMDF cold native DOS route unproven\r\n");
        return WK_COLD_UNABLE;
    }
    *proof = (void *)scope;
    WkW120Debug("WKW120: KMDF cold native DOS route admitted\r\n");
    return 0;
}

static void WK_CDECL wkKmdfColdTrace(const char *message, const char *detail, long value);

static void WK_CDECL wkKmdfColdRelease(void *context, void *lease)
{
    (void)context;
    if (lease != &wkKmdfLease || !wkKmdfLease.Module) return;
    wkKmdfLease.Set = 0;
    if (WkW120PeldrFreeModule(wkKmdfLease.Module, 0)) {
        WkW120Debug("WKW120: KMDF cold provider release failed; handle retained\r\n");
        return;
    }
    wkKmdfLease.Module = 0;
    WkW120Debug("WKW120: KMDF cold provider lease released\r\n");
}

static long wkKmdfLoadProviders(const char *path, const unsigned char *bytes, void *context)
{
    const WK_COLD_PROVIDERS *set = context;
    unsigned char digest[32];
    unsigned i;
    long status;
    WkSha256(bytes, set->Length, digest);
    for (i = 0; i < sizeof(digest); ++i)
        if (set->Hash[i] != digest[i]) {
            WkW120DebugPath("WKW120: KMDF cold provider detector SHA-256 mismatch ", path, "");
            return WK_COLD_HASH;
        }
    if (WkW120PeldrGetModuleHandle("WKDPROV.SYS")) return WKW120_KMDF_NOT_READY;
    WkW120DebugPath("WKW120: KMDF cold provider detector SHA-256 verified ", path, "");
    status = WkW120PeldrLoadModuleEx(&wkKmdfLease.Module, path, 0, WKW120_PELDR_KEEP_INIT);
    if (!status && wkKmdfLease.Module) return 0;
    /* An error with a nonzero handle gives no verified ownership.
     * Leave that handle quarantined without publishing any addresses. */
    if (wkKmdfLease.Module) wkKmdfProviderHandleUncertain = 1;
    wkKmdfColdTrace("WKW120: KMDF cold provider detector load refused ", path, status);
    return WKW120_KMDF_NOT_READY;
}

static long wkKmdfPinProviders(const WK_COLD_PROVIDERS *set, const char *path, void **lease)
{
    unsigned i;
    unsigned long length = set->Length;
    unsigned char *bytes;
    long status;
    if (!set->Build || !set->Count || set->Count > WK_COLD_PROVIDER_MAX ||
        !length || length > 24576 || !*path || wkKmdfLease.Module) {
        WkW120Debug("WKW120: KMDF cold provider inventory or fresh handle unavailable\r\n");
        return WKW120_KMDF_NOT_READY;
    }

    /* Only the generated, data-only import detector goes through PELDR.
     * Its imports name the native kernel/HAL and the resident supplement's
     * registered kernel names. The held detector reference outlives both
     * private mappings. The binder only reads the completed address table. */
    bytes = wkAllocate(0, length);
    if (!bytes) return WK_COLD_RESOURCES;
    /* The deny-write DOS handle stays open until PELDR has read the verified file. */
    status = wkDosReadImage(path, &bytes, &length, 0, wkKmdfLoadProviders, (void *)set);
    wkFree(0, bytes);
    if (status) {
        if (!wkKmdfProviderHandleUncertain) wkKmdfColdRelease(0, &wkKmdfLease);
        wkKmdfColdTrace("WKW120: KMDF cold provider gate refused ", path, status);
        return status == WK_COLD_UNABLE && !wkKmdfDosRetained ? WKW120_KMDF_NOT_READY : status;
    }
    for (i = 0; i < set->Count; ++i) {
        const WK_COLD_PROVIDER *name = &set->Names[i];
        void **slot = (void **)WkW120PeldrGetProcAddress(wkKmdfLease.Module, name->Export, 0);
        if (!slot || !*slot) {
            WkW120DebugPath("WKW120: KMDF cold provider absent ", name->Export, "");
            wkKmdfColdRelease(0, &wkKmdfLease);
            return WKW120_KMDF_NOT_READY;
        }
        wkKmdfLease.Addresses[i] = *slot;
        WkW120DebugPath("WKW120: KMDF cold provider leased ", name->Export, "");
    }
    wkKmdfLease.Set = set;
    *lease = &wkKmdfLease;
    WkW120Debug("WKW120: KMDF cold provider lease complete; resolver loads disabled\r\n");
    return 0;
}

static long WK_CDECL wkKmdfColdAcquire(void *context, const WK_COLD_BUILD *build, void **lease)
{
    const WK_COLD_PROVIDERS *set = wkKmdfProviderSets;
    *lease = 0;
    if (!wkKmdfSameRoute(context)) return WK_COLD_UNABLE;
    while (set->Build && !wkNameEqual(set->Build, build->Build, 1)) ++set;
    return wkKmdfPinProviders(set, wkKmdfProviderPath, lease);
}

static void *WK_CDECL wkKmdfColdLookup(void *lease, const char *module, const char *name, unsigned ordinal)
{
    const WK_COLD_PROVIDERS *set = wkKmdfLease.Set;
    unsigned i;
    if (lease != &wkKmdfLease || !set || !name || ordinal) return 0;
    for (i = 0; i < set->Count; ++i)
        if (wkNameEqual(module, set->Names[i].Module, 1) && wkNameEqual(name, set->Names[i].Name, 0))
            return wkKmdfLease.Addresses[i];
    return 0;
}

static void WK_CDECL wkKmdfColdTrace(const char *message, const char *detail, long value)
{
    char text[sizeof(" 0x00000000")];
    text[0] = ' ';
    wkFormatHex(text + 1, (unsigned long)value);
    WkW120DebugPath(message, detail, text);
}

static const WK_COLD_IO wkKmdfColdIo = {
    0, 0, 0, wkKmdfColdAcquire, wkKmdfColdRelease, wkKmdfColdLookup,
    wkKmdfColdRead, wkKmdfColdTrace, 0
};

static long WK_CDECL wkLoadOwnKmdf(int framework, const char *path, unsigned long *module)
{
    const char *leaf = framework ? WK_KMDF_LIBRARY : WK_KMDF_LOADER;
    unsigned long handle, length = 0, done = 0, ignored;
    void *bytes = 0;
    long rc;
    const char *reason = "WKW120: KMDF cannot open active build image ";

    /* IFS.H has read sharing with writes denied and no delete sharing
     * option. Keep the open file protected from replacement while PELDR
     * opens the same absolute path and finishes the map (0101, step 7). */
    if (!wkIfsMgrReady()) {
        WkW120DebugPath("WKW120: KMDF IFSMgr not ready for active build image ", path, "");
        return WKW120_KMDF_NOT_READY;
    }
    if (WkW120Ring0FileIo(WKW120_R0_OPENCREATFILE, WKW120_R0_OPEN_MODE, 0,
                         WKW120_R0_ACTION_OPENEXISTING, (void *)path, &handle)) {
        WkW120DebugPath(reason, path, "");
        return WKW120_KMDF_NOT_FOUND;
    }
    reason = "WKW120: KMDF cannot read active build image ";
    rc = WkW120Ring0FileIo(WKW120_R0_GETFILESIZE, handle, 0, 0, 0, &length);
    if (!rc && length != wkKmdfOwn.Size[framework]) {
        reason = "WKW120: KMDF wrong active build file size ";
        rc = (long)(int)WK_KMDF_BAD_HASH;
    }
    if (!rc) {
        bytes = wkAllocate(0, length);
        if (!bytes) rc = (long)(int)0xc000009aUL; /* STATUS_INSUFFICIENT_RESOURCES */
    }
    if (!rc) {
        rc = WkW120Ring0FileIo(WKW120_R0_READFILE, handle, length, 0, bytes, &done);
        if (!rc && done != length) rc = WKW120_KMDF_BAD_IMAGE;
    }
    if (!rc && WkLibKmdfVerify(&wkKmdfOwn, leaf, bytes, length)) {
        reason = "WKW120: KMDF wrong active build SHA-256 ";
        rc = (long)(int)WK_KMDF_BAD_HASH;
    }
    if (bytes) wkFree(0, bytes);
    if (!rc) {
        rc = wkLoadKmdf(0, path, module);
        if (rc || !*module) {
            reason = "WKW120: KMDF PELDR refused active build image ";
            rc = rc == -3L ? WKW120_KMDF_NOT_FOUND : WKW120_KMDF_BAD_IMAGE;
        }
    }
    if (rc) WkW120DebugPath(reason, path, "");
    /* Once PELDR maps the image, the caller owns it. A close error
     * cannot undo that map. */
    if (WkW120Ring0FileIo(WKW120_R0_CLOSEFILE, handle, 0, 0, 0, &ignored))
        WkW120DebugPath("WKW120: KMDF cannot close active build image ", path, "");
    return rc > 0 ? WKW120_KMDF_BAD_IMAGE : rc;
}

/* The running VMM first (record 0109, section 6): FE runs VMM 4.10, which
 * it shares with SE alone, so under any other VMM the answer is 0 (not FE)
 * whatever the registry says. Under 4.10, VersionNumber 4.10.1998 is FE
 * (1), 4.10.2222 SE (0), and any other value, or none, -1: the build may be
 * FE, whose ZwCreateFile open of the image stops the system, so the stub
 * takes the VxD read. Read on every call: the stub asks once per
 * DriverEntry. */
static int WK_CDECL wkAvsFirstEdition(void)
{
    unsigned minor = 0;
    unsigned long build;
    if ((WkW120VmmVersion() & 0xffffUL) != 0x040aUL) return 0;
    build = Wk9xQueryVersion(WkW120RegOpenKey, WkW120RegQueryValueEx, WkW120RegCloseKey, &minor);
    if (minor == 10 && build == 1998) return 1;
    if (minor == 10 && build == 2222) return 0;
    return -1;
}

/* <Windows folder>\SYSTEM32\DRIVERS\<name>, read whole: the stub's path
 * (\SystemRoot\System32\Drivers) under the folder Get_Config_Directory
 * gave at initialization, so this read can only reach that folder. The name
 * follows the stub's rule: no separator or drive colon, a dot neither first
 * nor doubled. */
static long WK_CDECL wkAvsReadDriverImage(const char *name, void *buffer, unsigned long capacity,
                                          unsigned long *size)
{
    static const char drivers[] = "SYSTEM32\\DRIVERS\\";
    char path[WK_AVS_9X_CONFIG_DIRECTORY_MAX + 1 + sizeof(drivers) + WK_AVS_9X_IMAGE_NAME_MAX];
    char *p = path;
    const char *q;
    unsigned long handle = 0, length = 0, done = 0, n;
    long rc, closed;

    if (!name || !size || (buffer && !capacity) || !wkFolderOk || !wkAvsWindowsDirectory[0])
        return WK_AVS_9X_READ_REFUSED;
    /* The bridge is published at Device_Init, before CONFIGMG enumerates:
     * a read waits for IFSMgr's Device_Init, and is refused before (no file
     * call is made, and the stub makes no ZwCreateFile). */
    if (!wkIfsMgrReady())
        return WK_AVS_9X_READ_NOT_READY;
    for (n = 0; name[n]; ++n) {
        char c = name[n];
        if (n >= WK_AVS_9X_IMAGE_NAME_MAX || c == '\\' || c == '/' || c == ':' ||
            (c == '.' && (n == 0 || name[n - 1] == '.')))
            return WK_AVS_9X_READ_REFUSED;
    }
    if (!n) return WK_AVS_9X_READ_REFUSED;
    for (q = wkAvsWindowsDirectory; *q; ) *p++ = *q++;
    if (!wkTrailingSeparator(path, (unsigned long)(p - path))) *p++ = '\\';
    for (q = drivers; *q; ) *p++ = *q++;
    for (q = name; *q; ) *p++ = *q++;
    *p = 0;

    rc = WkW120Ring0FileIo(WKW120_R0_OPENCREATFILE, WKW120_R0_OPEN_MODE, 0,
                           WKW120_R0_ACTION_OPENEXISTING, path, &handle);
    if (rc) return rc;
    rc = WkW120Ring0FileIo(WKW120_R0_GETFILESIZE, handle, 0, 0, (void *)0, &length);
    if (!rc && buffer) {
        if (length != capacity) rc = WK_AVS_9X_READ_CHANGED;
        else {
            rc = WkW120Ring0FileIo(WKW120_R0_READFILE, handle, capacity, 0, buffer, &done);
            if (!rc && done != capacity) rc = WK_AVS_9X_READ_CHANGED;
        }
    }
    /* An earlier size or read error stands; otherwise a failed close is
     * the answer, as the handle's release is not confirmed. */
    closed = WkW120Ring0FileIo(WKW120_R0_CLOSEFILE, handle, 0, 0, (void *)0, &n);
    if (!rc) rc = closed;
    if (!rc) *size = buffer ? done : length;
    return rc;
}

/* The user mapper of the private KS (record 0050, section 4): a range of the
 * Win32 arenas, 400000h to C0000000h, locked with _LinPageLock and
 * PAGEMAPGLOBAL in the requesting thread, which answers the linear address
 * of a global alias of the same pages (0 on failure); every original page
 * must then read present and user, and writable for a range the class
 * writes, in _CopyPageTable (VMM.H P_PRES, P_WRITE, P_USER), as WINWDM's
 * caller lock checks them (vxd_plat.c). The unlock names the alias's page
 * with PAGEMAPGLOBAL, as the Windows 98 DDK's asyncw32 and ndis3\packet
 * samples unlock a global lock; it is valid in any memory context. */
unsigned long WK_CDECL WkW120LinPageLock(unsigned long page, unsigned long count, unsigned long flags);
unsigned long WK_CDECL WkW120LinPageUnLock(unsigned long page, unsigned long count, unsigned long flags);
#define WK_AVS_PAGEMAPGLOBAL  0x40000000UL
#define WK_AVS_PAGEMARKDIRTY  0x80000000UL
#define WK_AVS_ARENA_LOW      0x00400000UL
#define WK_AVS_ARENA_HIGH     0xC0000000UL
#define WK_AVS_PTE_PRESENT    0x001UL
#define WK_AVS_PTE_WRITE      0x002UL
#define WK_AVS_PTE_USER       0x004UL

static unsigned long wkAvsSpan(unsigned long address, unsigned long bytes, unsigned long *first)
{
    *first = address >> 12;
    return ((address + bytes - 1) >> 12) - *first + 1;
}

static void *WK_CDECL wkAvsLockUser(void *address, unsigned long bytes, int write)
{
    unsigned long user = (unsigned long)address, first, count, alias, i;
    unsigned long entry;
    unsigned long need = WK_AVS_PTE_PRESENT | WK_AVS_PTE_USER | (write ? WK_AVS_PTE_WRITE : 0);
    if (!bytes || user < WK_AVS_ARENA_LOW || bytes > WK_AVS_ARENA_HIGH || user > WK_AVS_ARENA_HIGH - bytes)
        return (void *)0;
    count = wkAvsSpan(user, bytes, &first);
    alias = WkW120LinPageLock(first, count, WK_AVS_PAGEMAPGLOBAL | (write ? WK_AVS_PAGEMARKDIRTY : 0));
    if (!alias) return (void *)0;
    for (i = 0; i < count; ++i) {
        entry = 0;
        if (!WkW120CopyPageTable(first + i, 1, &entry, 0) || (entry & need) != need) {
            WkW120LinPageUnLock(alias >> 12, count, WK_AVS_PAGEMAPGLOBAL);
            return (void *)0;
        }
    }
    return (void *)(alias + (user & 0xfffUL));
}

static void WK_CDECL wkAvsUnlockUser(void *alias, unsigned long bytes)
{
    unsigned long first, count;
    if (!alias || !bytes) return;
    count = wkAvsSpan((unsigned long)alias, bytes, &first);
    WkW120LinPageUnLock(first, count, WK_AVS_PAGEMAPGLOBAL);
}

/* Version 4 only. Versions 1 and 2 belonged to stubs with a 96-slot
 * lease array, which this resolver (WK_AVS_9X_LEASES slots) could
 * overrun; version 3 (the user lock alone) never shipped. */
static const void *WK_CDECL wkAvsApi(unsigned abi)
{
    static const WK_AVS_9X_API api = {
        wkAvsResolve, wkAvsRelease, wkAvsPrivateKs, WkW120Debug,
        wkAvsLockUser, wkAvsUnlockUser,
        wkAvsConfigDirectory, wkAvsFirstEdition, wkAvsReadDriverImage
    };
    if (abi == WK_AVS_9X_ABI) return &api;
    return NULL;
}

/* The probe opens the supplement again and owns only that loader
 * reference: the primary registration's debug sink, hold binding, its
 * module and the 6.00 power state stay as they are. The supplement is
 * qualified again (facts, VMM page services, platform, page query and
 * services, bus sources, lookup), as the primary open may not have run. */
static long wkAvsOpen(unsigned long *module)
{
    char path[280];
    long rc;
    if (!wkLibraryPath(path, WKW120_SUPPLEMENT)) {
        WkW120Debug("WKW120: the Windows folder is not known; nothing loaded\r\n");
        return -1;
    }
    rc = WkW120PeldrLoadModuleEx(module, path, 0, WKW120_PELDR_KEEP_INIT);
    if (!rc && *module) wkSupplementLoaded(*module, 0, 0);
    return rc;
}

static long wkAvsClose(unsigned long module)
{
    if (module == wkAvsSupplement) {
        wkAvsSupplement = 0;
        wkAvsProvider = 0;
    }
    return WkW120PeldrFreeModule(module, 0);
}

static long WK_CDECL wkAvsLoad(void *ctx, const char *file, unsigned long *module)
{
    long rc;
    (void)file;
    rc = wkAvsOpen(module);
    if (rc || !*module) return rc ? rc : -1L;
    {
        /* The supplement was qualified again by this load: a load that no
         * longer qualifies takes the four names' table out as well. */
        static const WKW120_LOADER withdrawer = {
            (void *)0, wkAllocate, wkFree, 0, 0, 0, wkAddTable, wkRemoveTable, 0, wkLog, 0, 0, 0, 0
        };
        WkW120VxdWithdrawReservations(&withdrawer, *module,
            (WKW120_CAN_SUPPLY98_FN)wkResolve(ctx, *module, WKW120_CAN_SUPPLY98));
    }
    wkAvsProvider = (WK_AVS_PROVIDER)wkResolve(ctx, *module, "WkW120AvsAddress");
    if (wkAvsProvider) {
        /* The supplement takes the bridge table, user mapper included, before
         * its initialization; one without the entry is not this bridge's. */
        typedef void (WKW120_STDCALL *WK_AVS_SET_API)(const WK_AVS_9X_API *);
        WK_AVS_SET_API setApi = (WK_AVS_SET_API)wkAvsProvider(WK_AVS_9X_SET_API);
        WKW120_INITIALIZER initialize = (WKW120_INITIALIZER)wkResolve(ctx, *module, "WkW120Initialize");
        if (setApi) setApi((const WK_AVS_9X_API *)wkAvsApi(WK_AVS_9X_ABI));
        else initialize = (WKW120_INITIALIZER)0;
        if (initialize && !initialize()) {
            wkAvsSupplement = *module;
            return 0;
        }
    }
    wkAvsProvider = 0;
    if (wkAvsClose(*module) != 0)
        WkW120Debug("WKW120: could not release the AVStream probe's supplement\r\n");
    *module = 0;
    return -1L;
}

static void *WK_CDECL wkAvsExport(void *ctx, unsigned long module, const char *name)
{
    (void)ctx;
    (void)module;
    return wkNameEqual(name, "WkAvs9xApi", 0) ? (void *)wkAvsApi : (void *)0;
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
static long WK_CDECL wkAvsFree(void *ctx, unsigned long module)
{
    (void)ctx;
    return wkAvsClose(module);
}

static void wkInstallAvsProbe(void)
{
    static const WKW120_NAME name = { "WkAvs9xApi", WK_AVS_9X_GATE_DETECT, 0, -1 };
    static const WKW120_ENTRY entry = { WK_AVS_9X_MODULE, "AVStream probe", 0, &name, 1 };
    static const WKW120_LOADER loader = {
        (void *)0, wkAllocate, wkFree, wkAvsLoad, wkAvsExport, wkAvsDetect,
        wkAddTable, wkRemoveTable, wkAvsFree, wkLog, 0, 0, 0, 0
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

/* A routed devnode's configuration handler (NDIS.VXD's) is called
 * through this VxD, so that the routed image (WKN6R.SYS) hears of a removal
 * before NDIS.VXD acts on it: NDIS.VXD closes the protocols' bindings inside
 * the removal, and a close waits for the open's sends, which an NDIS 6 image
 * completes only once told that the device is gone (record 0119, section
 * 4.7). The calls of every other devnode are unchanged, and every call is
 * handed on with its own arguments. Windows 98 DDK CONFIGMG.H:
 * CMCONFIGHANDLER and the CONFIG_ functions. */
#define WKN51_CFG_SLOTS 16
#define WKN51_CONFIG_TEST 0x03UL
#define WKN51_CONFIG_REMOVE 0x04UL
#define WKN51_CONFIG_TEST_FAILED 0x09UL
#define WKN51_CONFIG_PREREMOVE 0x0CUL
#define WKN51_CONFIG_PREREMOVE2 0x0EUL
#define WKN51_CR_SUCCESS 0x00UL
#define WKN51_CR_DEFAULT 0x01UL

typedef unsigned long (WK_CDECL *WKN51_CONFIG_HANDLER)(unsigned long, unsigned long,
    unsigned long, unsigned long, unsigned long);
typedef void (WKW120_STDCALL *WKN51_REMOVAL_LISTENER)(unsigned long, unsigned long, unsigned long);
typedef int (WKW120_STDCALL *WKN51_SE_REMOVAL_LISTENER)(unsigned long, unsigned long, unsigned long);

typedef WKN51_CONFIG_HANDLER (WK_CDECL *WKN51_CONFIG_SELECT)(WKN51_CONFIG_HANDLER);
WKN51_CONFIG_SELECT WK_CDECL WkN51GetConfigSelector(WKN51_CONFIG_HANDLER);
int WK_CDECL WkN51HookRegisterDriver(void);
int WK_CDECL WkN51HookGetHandler(void);
unsigned WK_CDECL WkN51ProbeMask(void);
void WK_CDECL WkN51ProbeRestore(unsigned);
static unsigned long wkN51RoutedNodes[WKN51_CFG_SLOTS];
static WKN51_SE_REMOVAL_LISTENER wkN51SeListeners[WKN51_CFG_SLOTS];
static unsigned char wkN51RouteBlocked[WKN51_CFG_SLOTS];
static unsigned long wkN51CfgNodes[WKN51_CFG_SLOTS];
static WKN51_CONFIG_SELECT wkN51ConfigSelect;
static unsigned wkN51RegTrace[2];
static WKN51_CONFIG_HANDLER wkN51CfgHandlers[WKN51_CFG_SLOTS];
static WKN51_REMOVAL_LISTENER volatile wkN51Removal;
static int wkN51CfgHooked, wkN51CfgFullLogged, wkN51PendingFullLogged;
static int wkN51GetHooked;
static unsigned wkN51GetTrace;
/* Calls of the listener under way: the image may go only when none is. */
static unsigned wkN51RemovalCalls;
/* The registrations under way, one record each (nested or interleaved
 * calls each have their own): the slot, what it held, and the number of the
 * call's own registration; a refused call puts the slot back if it still
 * holds its own. */
#define WKN51_PENDING 8
static struct {
    int Used, Slot;
    unsigned long OldStamp, NewStamp;    /* the slot's registration before and by this call */
    unsigned long OldNode;
    WKN51_CONFIG_HANDLER OldHandler;
    unsigned long TraceNode, TraceHandler;
} wkN51Pending[WKN51_PENDING];
/* Each slot's registration, numbered: a later registration of the same
 * handler is told from this call's own. */
static unsigned long wkN51CfgStamps[WKN51_CFG_SLOTS], wkN51CfgClock;

static int wkN51CfgSlot(unsigned long node)
{
    int i;
    for (i = 0; i < WKN51_CFG_SLOTS; ++i)
        if (wkN51CfgNodes[i] == node) return i;
    return -1;
}

/* The adapter owns this qualification from native AddDevice to teardown.
 * A live delegate with no qualification can still receive CONFIGMG calls;
 * refuse to associate it with a new adapter reusing the same devnode. */
static int wkN51RouteSlot(unsigned long node)
{
    int i;
    for (i = 0; i < WKN51_CFG_SLOTS; ++i)
        if (wkN51RoutedNodes[i] == node) return i;
    return -1;
}

static unsigned long wkN51RouteDevNode(void *pdo, const char *listener)
{
    unsigned long node;
    unsigned mask;
    int slot = -1;

    if (!pdo || !wkN51CfgHooked || !wkN51ConfigSelect) return 0;
    node = WkN51PdoToDevNode(pdo);
    if (!node) return 0;
    mask = WkN51ProbeMask();
    if (wkN51RouteSlot(node) < 0 && wkN51CfgSlot(node) < 0)
        slot = wkN51RouteSlot(0);
    if (slot >= 0) {
        wkN51RoutedNodes[slot] = node;
        wkN51SeListeners[slot] = (WKN51_SE_REMOVAL_LISTENER)(size_t)listener;
    }
    WkN51ProbeRestore(mask);
    return slot >= 0 ? node : 0;
}

static void wkN51DropRouteDevNode(unsigned long node)
{
    unsigned mask;
    int slot;

    if (!node) return;
    mask = WkN51ProbeMask();
    slot = wkN51RouteSlot(node);
    if (slot >= 0) {
        wkN51RoutedNodes[slot] = 0;
        wkN51SeListeners[slot] = 0;
        wkN51RouteBlocked[slot] = 0;
    }
    WkN51ProbeRestore(mask);
}

static void wkN51RegLog(const char *message, unsigned long node, unsigned long handler)
{
    WkW120Debug(message);
    wkDebugHex(node);
    WkW120Debug(" handler=");
    wkDebugHex(handler);
    WkW120Debug("\r\n");
}

static unsigned long WK_CDECL wkN51ConfigThunk(unsigned long function, unsigned long sub,
    unsigned long node, unsigned long reference, unsigned long flags)
{
    WKN51_REMOVAL_LISTENER listener = 0;
    WKN51_SE_REMOVAL_LISTENER seListener = 0;
    WKN51_CONFIG_HANDLER handler;
    unsigned long result, stamp;
    unsigned mask;
    int slot, heard, route, report = 0;

    heard = function == WKN51_CONFIG_TEST || function == WKN51_CONFIG_TEST_FAILED ||
        function == WKN51_CONFIG_PREREMOVE || function == WKN51_CONFIG_PREREMOVE2 ||
        function == WKN51_CONFIG_REMOVE;
    mask = WkN51ProbeMask();
    slot = node ? wkN51CfgSlot(node) : -1;
    handler = slot >= 0 ? wkN51CfgHandlers[slot] : 0;
    stamp = slot >= 0 ? wkN51CfgStamps[slot] : 0;
    route = node ? wkN51RouteSlot(node) : -1;
    if (handler && heard && route >= 0 && !wkN51RouteBlocked[route]) {
        /* Counted with the read, so a stop that finds no call under way
         * finds none about to start. */
        seListener = wkN51SeListeners[route];
        if (!seListener) listener = wkN51Removal;
        if (listener || seListener) ++wkN51RemovalCalls;
    }
    WkN51ProbeRestore(mask);
    if (!handler) return WKN51_CR_DEFAULT;
    /* The listener reads the query-remove (CONFIG_TEST) and its failure,
     * and is told of each removal call before NDIS.VXD. */
    if (seListener) report = seListener(node, function, sub);
    else if (listener) listener(node, function, sub);
    if ((seListener || listener) && !report) {
        mask = WkN51ProbeMask();
        --wkN51RemovalCalls;
        WkN51ProbeRestore(mask);
    }
    result = handler(function, sub, node, reference, flags);
    if (function == WKN51_CONFIG_REMOVE && result == WKN51_CR_SUCCESS) {
        /* The registration ends with the devnode's removal; one the
         * handler did not accept keeps reaching it. */
        mask = WkN51ProbeMask();
        slot = wkN51CfgSlot(node);
        if (slot >= 0 && wkN51CfgStamps[slot] == stamp) {
            /* The devnode may be reused before the old adapter releases it. */
            route = wkN51RouteSlot(node);
            if (route >= 0) wkN51RouteBlocked[route] = 1;
            wkN51CfgNodes[slot] = 0;
            wkN51CfgHandlers[slot] = 0;
            wkN51CfgStamps[slot] = ++wkN51CfgClock;   /* an undo under way finds it gone */
        }
        WkN51ProbeRestore(mask);
    }
    if (report) {
        seListener(node, WK51_CONFIG_REMOVE_RESULT, result);
        mask = WkN51ProbeMask();
        --wkN51RemovalCalls;
        WkN51ProbeRestore(mask);
    }
    return result;
}

/* frame[0] is the caller's return address. Only a qualified devnode can
 * get a replacement handler. The predecessor's SEH selector must see the
 * original callback, even when it runs under an active NTKERN scope. */
unsigned long WK_CDECL WkN51ObserveRegisterDriver(unsigned long *frame)
{
    unsigned long node = frame[1], address = frame[2];
    WKN51_CONFIG_HANDLER handler = (WKN51_CONFIG_HANDLER)(size_t)address;
    unsigned mask;
    int slot, record = -1, i, route, routed, trace;
    const char *limit = 0;

    mask = WkN51ProbeMask();
    route = node ? wkN51RouteSlot(node) : -1;
    routed = handler && handler != wkN51ConfigThunk && route >= 0 && !wkN51RouteBlocked[route];
    trace = wkN51RegTrace[routed] < 32;
    if (trace) ++wkN51RegTrace[routed];
    WkN51ProbeRestore(mask);
    if (trace) wkN51RegLog("WKN51: reg hook enter devnode=", node, address);
    if (routed) {
        handler = wkN51ConfigSelect(handler);
        mask = WkN51ProbeMask();
        if (wkN51RoutedNodes[route] == node && !wkN51RouteBlocked[route]) {
            slot = wkN51CfgSlot(node);
            if (slot < 0) slot = wkN51CfgSlot(0);
            for (i = 0; i < WKN51_PENDING && record < 0; ++i)
                if (!wkN51Pending[i].Used) record = i;
            if (slot < 0) {
                if (!wkN51CfgFullLogged) {
                    wkN51CfgFullLogged = 1;
                    limit = "WKN51: routed configuration handler table full\r\n";
                }
                record = -1;
            } else if (record < 0) {
                /* The native call could replace an earlier captured handler. */
                wkN51RouteBlocked[route] = 1;
                if (!wkN51PendingFullLogged) {
                    wkN51PendingFullLogged = 1;
                    limit = "WKN51: routed configuration registration records full\r\n";
                }
            } else {
                wkN51Pending[record].Used = 1;
                wkN51Pending[record].Slot = slot;
                wkN51Pending[record].OldNode = wkN51CfgNodes[slot];
                wkN51Pending[record].OldHandler = wkN51CfgHandlers[slot];
                wkN51Pending[record].OldStamp = wkN51CfgStamps[slot];
                wkN51Pending[record].NewStamp = wkN51CfgStamps[slot] = ++wkN51CfgClock;
                wkN51Pending[record].TraceNode = node;
                wkN51Pending[record].TraceHandler = trace ? address : 0;
                wkN51CfgHandlers[slot] = handler;
                wkN51CfgNodes[slot] = node;
                frame[2] = (unsigned long)(size_t)wkN51ConfigThunk;
            }
        }
        WkN51ProbeRestore(mask);
    }
    if (limit) WkW120Debug(limit);
    if (record >= 0) return (unsigned long)record + 1;
    if (trace) wkN51RegLog("WKN51: reg hook exit passthrough devnode=", node, address);
    return 0;
}

/* CONFIGMG's answer (CR_SUCCESS or a refusal) to the registration whose
 * record the observer gave (0: none). A refused registration is taken out
 * of the slot's history: if the slot still holds it, the slot gets back
 * what it held before; if a later registration under way took the slot
 * after it, that one's record is given what it held before instead, so its
 * own refusal never brings this one back. */
void WK_CDECL WkN51RegisterDriverDone(unsigned long result, unsigned long record)
{
    unsigned mask;
    int slot, i;
    unsigned long node, handler;
    if (!record || record > WKN51_PENDING) return;
    --record;
    mask = WkN51ProbeMask();
    slot = wkN51Pending[record].Slot;
    if (wkN51Pending[record].Used && result != WKN51_CR_SUCCESS) {
        if (wkN51CfgStamps[slot] == wkN51Pending[record].NewStamp) {
            wkN51CfgNodes[slot] = wkN51Pending[record].OldNode;
            wkN51CfgHandlers[slot] = wkN51Pending[record].OldHandler;
            wkN51CfgStamps[slot] = wkN51Pending[record].OldStamp;
        } else {
            for (i = 0; i < WKN51_PENDING; ++i)
                if (wkN51Pending[i].Used && (unsigned long)i != record && wkN51Pending[i].Slot == slot &&
                        wkN51Pending[i].OldStamp == wkN51Pending[record].NewStamp) {
                    wkN51Pending[i].OldNode = wkN51Pending[record].OldNode;
                    wkN51Pending[i].OldHandler = wkN51Pending[record].OldHandler;
                    wkN51Pending[i].OldStamp = wkN51Pending[record].OldStamp;
                }
        }
    }
    node = wkN51Pending[record].TraceNode;
    handler = wkN51Pending[record].TraceHandler;
    wkN51Pending[record].Used = 0;
    WkN51ProbeRestore(mask);
    if (handler) wkN51RegLog("WKN51: reg hook exit devnode=", node, handler);
}

/* CONFIGMG's answer to _CONFIGMG_Get_DevNode_Handler (Windows 98 DDK
 * CONFIGMG.H; arguments[0] the devnode, arguments[1] the place of the
 * address). NDIS.VXD reads a WDM devnode's handler, NTKERN's, with this
 * service before it registers its own, keeps it, and calls it from its own
 * handler for every function but CONFIG_STOP and CONFIG_REMOVE. Both
 * registrations of a qualified devnode are this VxD's one thunk to CONFIGMG,
 * and the thunk calls the devnode's newest handler: given the thunk as
 * NTKERN's handler, NDIS.VXD's handler would reach itself through it without
 * end at the devnode's first configuration call. So an asker is given the
 * handler the thunk stands for at that moment, which is what CONFIGMG would
 * hold without this VxD (record 0119, section 4.7). */
void WK_CDECL WkN51GetHandlerDone(unsigned long result, unsigned long *arguments)
{
    unsigned long node = arguments[0], *address = (unsigned long *)(size_t)arguments[1];
    unsigned long handler = 0;
    unsigned mask;
    int slot, trace = 0;

    if (result != WKN51_CR_SUCCESS || !node || !address) return;
    mask = WkN51ProbeMask();
    if (*address == (unsigned long)(size_t)wkN51ConfigThunk) {
        slot = wkN51CfgSlot(node);
        if (slot >= 0 && wkN51CfgHandlers[slot]) {
            handler = (unsigned long)(size_t)wkN51CfgHandlers[slot];
            *address = handler;
            trace = wkN51GetTrace < 32;
            if (trace) ++wkN51GetTrace;
        }
    }
    WkN51ProbeRestore(mask);
    if (trace) wkN51RegLog("WKN51: handler asked devnode=", node, handler);
}

static void wkN51ConfigInstall(void)
{
    if (wkN51CfgHooked) return;
    /* The thunk is given to CONFIGMG only once what CONFIGMG then says of
     * the devnode's handler can be put right. */
    if (!wkN51GetHooked) wkN51GetHooked = WkN51HookGetHandler();
    if (!wkN51GetHooked) {
        WkW120Debug("WKN51: Get_DevNode_Handler hook refused\r\n");
        return;
    }
    wkN51CfgHooked = WkN51HookRegisterDriver();
    if (wkN51CfgHooked) {
        wkN51ConfigSelect = WkN51GetConfigSelector(wkN51ConfigThunk);
        if (!wkN51ConfigSelect) WkW120Debug("WKN51: CONFIGMG selector unavailable\r\n");
    }
    WkW120Debug(wkN51CfgHooked ? "WKN51: Register_Device_Driver hooked\r\n" :
        "WKN51: Register_Device_Driver hook refused\r\n");
}

/* WK51_REMOVAL_LISTEN: the image's listener, and the answer whether
 * removals can reach it; or NULL to stop, and the answer whether no call of
 * the old listener is under way (the image may go only then; it asks
 * again). */
static void *wkN51RemovalListen(void *listener, unsigned long node)
{
    unsigned mask, calls;
    int slot, i, route;

    mask = WkN51ProbeMask();
    if (listener) {
        route = node ? wkN51RouteSlot(node) : -1;
        slot = route >= 0 && !wkN51RouteBlocked[route] ? wkN51CfgSlot(node) : -1;
        if (slot >= 0) {
            for (i = 0; i < WKN51_PENDING; ++i)
                if (wkN51Pending[i].Used &&
                        wkN51Pending[i].NewStamp == wkN51CfgStamps[slot]) {
                    slot = -1;
                    break;
                }
        }
        if (slot < 0) {
            WkN51ProbeRestore(mask);
            return 0;
        }
    }
    calls = wkN51RemovalCalls;
    wkN51Removal = (WKN51_REMOVAL_LISTENER)(size_t)listener;
    WkN51ProbeRestore(mask);
    return (void *)(size_t)(listener || !calls);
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

static void wkN51ReportDevNodes(const char *phase)
{
    unsigned long root, node, failed = 0, net = 0;
    unsigned long result = WkN51LocateDevNode(&root, 0, 0);

    WkW120Debug("WKN51: ");
    WkW120Debug(phase);
    if (result != 0) {
        WkW120Debug(": CONFIGMG root unavailable, result ");
        wkDebugHex(result);
        WkW120Debug("\r\n");
        return;
    }
    for (node = wkN51NextDevNode(root, root); node; node = wkN51NextDevNode(node, root)) {
        if (!wkN51DevloaderFailed(node)) continue;
        ++failed;
        if (wkN51NetDevNode(node)) ++net;
    }
    WkW120Debug(": Problem-02 devnodes ");
    wkDebugHex(failed);
    WkW120Debug(", Net ");
    wkDebugHex(net);
    WkW120Debug("\r\n");
}

/* Record 0119, section 4.8: the NDIS 6 level Setup wrote, NdisMaxLevel in
 * SYSTEM.INI's [WINWDM] section, for the routed NDIS 6.20 stub, which cannot
 * read SYSTEM.INI. Read before ndis.sys is published (the routed stubs
 * load from the early publication, before this VxD's Device_Init), while
 * Get_Profile_String still answers; the text is copied, since VMM's copy of
 * SYSTEM.INI goes after initialization. The uninstall key's IgnoreLevels
 * (REG_DWORD 1) suppresses it. A text longer than any level is kept as one
 * character no level has, so the stub gives it the core's answer for an
 * invalid value. */
#define WKN51_LEVEL_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
static void wkN51ReadNdisLevel(void)
{
    const char *text;
    unsigned long key = 0, type = 0, bytes = sizeof(unsigned int);
    unsigned int ignore = 0;
    unsigned i;
    wkN51NdisLevel[0] = 0;
    text = WkN51ProfileString("WINWDM", "NdisMaxLevel");
    if (!text) return;
    if (WkW120RegOpenKey(0x80000002UL, WKN51_LEVEL_KEY, &key) == 0 && key) {
        if (WkW120RegQueryValueEx(key, "IgnoreLevels", 0, &type, &ignore, &bytes) == 0 &&
            type == 4UL && bytes == sizeof(ignore) && ignore == 1) text = 0;
        WkW120RegCloseKey(key);
    }
    if (!text) {
        wkN51Log("NdisMaxLevel ignored: ", "IgnoreLevels");
        return;
    }
    for (i = 0; i + 1 < sizeof(wkN51NdisLevel) && text[i]; ++i) wkN51NdisLevel[i] = text[i];
    wkN51NdisLevel[i] = 0;
    if (text[i]) {
        wkN51NdisLevel[0] = '?';
        wkN51NdisLevel[1] = 0;
    }
    wkN51Log("NdisMaxLevel from SYSTEM.INI: ", wkN51NdisLevel);
}

void WK_CDECL WkN51Publish(int early)
{
    WKW120_ENTRY entry = WkW120Entries[0], firstEdition[3];
    WKN51_PUBLICATION publication;
    WKW120_NAME missing[WKN51_EXPORT_COUNT];
    const WKW120_LOADER loader = {
        &publication, wkAllocate, wkFree, wkLoad, wkResolve, wkDetect,
        wkAddTable, wkRemoveTable, wkFreeLibrary, wkLog, wkReadOption, 0, 0, 0
    };

    if (wkN51TablePublished || wkN51Publishing) return;
    wkN51Publishing = 1;
    wkN51ReadNdisLevel();
    publication.FirstEdition = 0;
    publication.Early = early;
    if (wkN51Prepare(&entry, &publication.FirstEdition)) {
        /* The FE native array occupies ordinals 1 through 261. */
        if (publication.FirstEdition) publication.OrdinalBase = 0x1000;
        else {
            if (!wkN51SeRegistration) wkN51KeepPlatformNames(&entry, missing);
            publication.OrdinalBase = wkN51Apply(&entry, missing);
            if (publication.OrdinalBase) WkN51FullLookupReport(entry.Count);
            else wkN51Fallback(&entry, missing);
        }
        if (entry.Count) {
            wkN51Log("selected library: ", entry.Library);
            if (publication.FirstEdition) {
                /* Register NDIS last so no failed companion can expose it. */
                firstEdition[0] = WkN50KernelEntry;
                firstEdition[1] = WkN50HalEntry;
                firstEdition[2] = entry;
                WkW120VxdRun(&loader, firstEdition, 3);
            } else
                WkW120VxdRun(&loader, &entry, 1);
            if (wkN51TablePublished) {
                wkN51PublishedLibrary = entry.Library;
                /* The hook goes in with the publication: at the early one
                 * (NDIS.VXD's Register_DevLoader) the routed image loads,
                 * NDIS.VXD registers the Net devnode's handler and the image
                 * asks for the listener, all before this VxD's Device_Init
                 * (record 0119, section 4.7). */
                wkN51ConfigInstall();
            }
        }
    }
    wkN51Publishing = 0;
}

#ifdef WK_N51_VXD_TEST
void WK_CDECL WkN51TestResetPublication(void)
{
    unsigned i;
    for (i = 0; i < WKN51_CFG_SLOTS; ++i) {
        wkN51RoutedNodes[i] = wkN51CfgNodes[i] = 0;
        wkN51RouteBlocked[i] = 0;
        wkN51CfgHandlers[i] = 0;
        wkN51SeListeners[i] = 0;
    }
    wkN51SeRegistration = wkN51InitComplete = 0;
    wkN51CfgHooked = wkN51CfgFullLogged = wkN51PendingFullLogged = 0;
    wkN51RegTrace[0] = wkN51RegTrace[1] = 0;
    wkN51GetHooked = 0;
    wkN51GetTrace = 0;
    wkN51ConfigSelect = 0;
    wkN51Removal = 0;
    wkN51RemovalCalls = 0;
    for (i = 0; i < WKN51_PENDING; ++i) wkN51Pending[i].Used = 0;
    wkN51Power = 0;
#ifdef WK_N51_DIAG
    wkN51ResetDiag();
#else
    wkN51TablePublished = 0;
#endif
    wkN51PublishedLibrary = 0;
    wkN51PowerState = WKN51_POWER_UNTRIED;
}
#endif

void WK_CDECL WkW120VxdInitComplete(void)
{
    if (wkN51PowerState == WKN51_POWER_RETRY) wkN51TryPowerRegistration(1);
}
#endif

#ifndef WK_N51_VXD
typedef struct {
    int Option;          /* wkReadOption receives this initial member. */
    int AddedOtherTables;
} WK_W120_START;

static void WK_CDECL wkAddOtherTables(void *ctx)
{
    WK_W120_START *start = (WK_W120_START *)ctx;
    start->AddedOtherTables = 1;
#ifdef WKW120_600_PLATFORM
    if (start->Option == 2) wk600SetPlatform();
    if (start->Option || wkKmdfOption) wkBindDeleteGuard();
#endif
    wkAddUsbdAlias(start->Option);
    wkAddPortClsAlias(start->Option);
#ifdef WK_AVS_9X
    wkInstallAvsProbe();
#endif
}
#endif

void WK_CDECL WkW120VxdDeviceInit(void)
{
#ifdef WK_N51_VXD
    WkW120Debug("WKN51: Device_Init\r\n");
    WkN51Publish(0);
    if (!wkN51TablePublished)
        WkW120Debug("WKN51: Device_Init did not publish ndis.sys\r\n");
    wkN51TryPowerRegistration(0);
#else
    WK_W120_START start = { 0, 0 };
    unsigned long supplement;
    const WKW120_LOADER loader = {
        &start, wkAllocate, wkFree, wkLoad, wkResolve, wkDetect,
        wkAddTable, wkRemoveTable, wkFreeLibrary, wkLog, wkReadOption, wkNativeAddress,
        wkAddOtherTables,
#ifdef WK_W120_THREAD_CANDIDATE
        wkPrepareThreadGroup
#else
        WK_W120_THREAD_PROFILES ? wkPrepareThreadGroup : 0
#endif
    };
    WkW120LogInit();
    wkReadLogTrace();
    wkDetectLogAutoSave();
    wkSystemFolder();
    WkW120Debug("WKW120: Device_Init\r\n");
    wkEventInit();
    supplement = WkW120VxdRun(&loader, WkW120Entries, WkW120EntryCount);
    if (!start.AddedOtherTables) wkAddOtherTables(&start);
    /* The KMDF tables need the supplement's handle, known only once the
     * run has registered its tables, so they follow every other table. */
    if (wkKmdfOption)
        WkW120KmdfPublish(supplement, start.Option == 2 ? 0x600UL : start.Option ? 0x120UL : 0,
                         WkW120KmdfNames, WkW120KmdfNameCount);
#endif
}
