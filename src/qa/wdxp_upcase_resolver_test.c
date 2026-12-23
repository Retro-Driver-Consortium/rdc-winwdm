/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <string.h>

typedef void *PVOID;
typedef unsigned long ULONG;
typedef unsigned char BOOLEAN;
typedef struct { PVOID (*Lookup)(const char *); } WK_MODULE_HOOK;
typedef struct { const char *Name; PVOID Address; } EXPORT, WK_EXPORT;

#define FALSE 0
#define TRUE 1
#define WK_WDM_IMPLEMENTED_600 0x0600
#define WK_MODULE_HOOKS(t) 0
#define WkModuleHookFind(...) NULL
/* Only the two upcase providers and their gates are under test. */
#define WkXpDataSize(...) 0
#define win95AddressLimit(...) NULL
#define WkVmmTestDebugInstalled(...) 0
#define WkKmdfLookup(...) NULL
#define WkDmaCrashReady(...) 0
#define Wk9xQueryVersionAndCsd(o, r, c, minor, csd) (*(minor) = 0, 0)
#define WkVxdXpCompareExchange64(...) NULL
#define WkLoaderLookupVersions(...) NULL
#define WkLoaderLookup600(...) NULL
#define WkLoaderLookupWdm(base, tier, hal, opted, level, name) \
    WkLoaderLookupTables(base, opted, name)
#define rangeExports empty
#define win95RefusedImport(...) 0
#define WkVxd95ExecutiveOverride(...) 0
#define WkVxd95ExecutiveDefault(...) NULL
#define WkVxd95UuidCreate NULL
#define WkVxd95Prefetch(...) NULL
#define WkVxd95AnsiOverride(...) 0
#define WkVxdKeSaveFloatingPointState NULL
#define WkVxdKeRestoreFloatingPointState NULL
#define WkVxd95VersionLookup(...) NULL
#define WkPlat31WdmLevel(...) 0
#define WkVxd95RangeLookup(...) NULL
#define WkVxd95DivideLookup(...) NULL
#define WkVxdXpLockLookup(...) NULL
#define WkVxdXpDpcLookup(...) NULL
#define WkVxdXpMemoryLookup(...) NULL
#define WkSehNarrowed(...) 0
#define WkRtlXpApproximateLookup(...) NULL
#define WkVxdXpRaiseLookup(...) NULL
#define WkVxdXpOpenFile(...) NULL
#define WkVxdXpDebugLookup(...) NULL

static ULONG version, vmm95Version;
static BOOLEAN option, kmdfEnabled, WkKmdfDebuggerEnabled, vmmDebuggerEnabled, vmmDebuggerSampled;
static int xpChar, xpString, legacyChar, legacyString;
static int WkVxdNumberProcessors;
static char WkVxdMapTrackedVideo[1], WkVxdUnmapIoSpace[1], vmmIsNtAsSystem[1];
static char vmmPsGetVersion[1], kmdfLoadDriver[1], kmdfUnloadDriver[1];
static char vmmSetConditionMask[1], WkHalAllocateCrashDumpRegisters[1], WkQueryDeviceDescription[1];
static char WkAssignSlotResources[1], WkVxdXpWalkFrameChain[1], WkVxdXpCallersAddress[1];
static char WkVxd95SharedAlignment[1], win95StallExecutionProcessor[1], WkVxd95GetCallersAddress[1];
static char WkVxd95CaptureStackBackTrace[1], WkVxd95RandomEx[1];
static char win95PageEntireDriver[1], win95ResetDriverPaging[1];
static char WkVxdUnregisterPlugPlayNotificationEx[1], WkVxdDereferenceObjectDeferDelete[1];
static PVOID WkVxd95BadPointerAddress(void) { return NULL; }
static char firstRunClear95[1];
static const WK_EXPORT WkSectionExports[] = {{NULL, NULL}}, ownedAccessExports[] = {{NULL, NULL}};
static const EXPORT kernelExports[] = {{NULL, NULL}};
static const WK_EXPORT *const empty[] = {NULL}, *const stage2Exports[] = {WkSectionExports, NULL};
#define resourceExports empty
#define beepExports empty
#define controllerExports empty

static int same(const char *a, const char *b) { return !strcmp(a, b); }
static ULONG WkPlat31VmmVersion(void) { return version; }
static BOOLEAN WkPlat31IsWindows95(void) { return version >= 0x0400 && version < 0x040a; }
static BOOLEAN WkPlat31WdmOptedIn(void) { return option; }

/* The Windows 95 provider: the XP case table for both upcase names. */
static PVOID WkRtl95UnicodeLookup(const char *name, int optedIn)
{
    (void)optedIn;
    if (same(name, "RtlUpcaseUnicodeChar")) return &xpChar;
    if (same(name, "RtlUpcaseUnicodeString")) return &xpString;
    return NULL;
}

static PVOID WkLoaderLookupTables(const WK_EXPORT *const *tables, BOOLEAN optedIn, const char *name)
{
    (void)optedIn;
    if (tables != stage2Exports) return NULL;
    if (same(name, "RtlUpcaseUnicodeChar")) return &legacyChar;
    if (same(name, "RtlUpcaseUnicodeString")) return &legacyString;
    return NULL;
}

#include "wdxp_upcase_resolver.inc"

int main(void)
{
    static const ULONG later[] = {0x040a, 0x045a};
    unsigned i;
    for (option = FALSE; option <= TRUE; ++option) {
        version = 0x0400;
        assert(WkLoaderLookup("ntoskrnl.exe", "RtlUpcaseUnicodeChar") == &xpChar);
        assert(WkLoaderLookup("ntoskrnl.exe", "RtlUpcaseUnicodeString") == &xpString);
        assert(WkLoaderLookup("hal.dll", "RtlUpcaseUnicodeChar") != &xpChar);
        assert(WkLoaderLookup("hal.dll", "RtlUpcaseUnicodeString") != &xpString);
        assert(!WkLoaderLookup("ntoskrnl.exe", "RtlUpcaseUnicodeStringUnknown"));
        for (i = 0; i < sizeof(later) / sizeof(*later); ++i) {
            version = later[i];
            assert(WkLoaderLookup("ntoskrnl.exe", "RtlUpcaseUnicodeChar") == &legacyChar);
            assert(WkLoaderLookup("ntoskrnl.exe", "RtlUpcaseUnicodeString") == &legacyString);
        }
    }
    return 0;
}
