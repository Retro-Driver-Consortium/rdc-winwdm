/* Import resolution for host-mapped images. */
#include "host.h"
#include "../kernel/wdmwmilib.h"
#include "hcov2c.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmext.h"
#include "../kernel/wdmrange.h"
#include "../kernel/wdmsd.h"
#include "hmodules.h"
#include "htree.h"
#include "hxptimer.h"
#include "h600pure.h"
#include "hpure.h"
#include "hxpframe.h"
#include "hiopure.h"
#include "hres16.h"
#include "../kernel/wdxpdata.h"

PVOID NTAPI WhMapVideoDisplay(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE type);
VOID NTAPI WhUnlockResidentImageSection(PVOID handle);
PVOID WhXpSessionView(ULONG version, BOOLEAN map);
PVOID NTAPI WhAllocatePriorityPool(ULONG type, SIZE_T bytes, ULONG tag, ULONG priority);

PVOID WhXpRaiseLookup(const char *name);

extern const WH_EXPORT WhKernelFallback[], WhKernelFallback2[], WhKernelFallback3[], WhKernelOverride[], WhHalFallback[];
extern const WH_EXPORT WhKernelFallback4[], WhKernelFallback5[], WhKernelFallbackWdf[], WhNt3Formats[];
extern const WH_EXPORT WhMdlOverride[], WhIo120Override[], WhSecurityFallback[], WhApcExports[];
extern const WH_EXPORT WhRegistryOverride[], WhFileFallback[], WhApproximateExports[], WhPsCreateOverride[];
extern const WH_EXPORT WhFsdOverride[], WhNt3IrpOverride[], WhNt31ResourceExports[];
PVOID WhApcRoutine(VOID);
extern const WH_EXPORT WhWdm600Exports[];
BOOLEAN WhWdm600MaySupplyExport(int requirement, const char *name);
PVOID WhNt31ZoneRoutine(void);
PVOID WhRaiseRoutine(VOID);
PVOID WhNativeReleaseResourceLite(VOID);
PVOID WhNt4SuiteRoutine(void);
BOOLEAN WhRuntimeAvailable(VOID);
BOOLEAN WhProcessProbeAvailable(VOID);
BOOLEAN WhPriorityAvailable(VOID);
BOOLEAN WhActiveMaskAvailable(VOID);
PVOID WhXpNt4RangeFallback(void);
PVOID WhXpOemTagFallback(void);
PVOID WhXpIdentityLookup(BOOLEAN process);
PVOID WhXpNt31ProductLookup(VOID);
PVOID WhXpVerifyVersionFallback(void);
PVOID WhXpVersionFallback(void);
PVOID WhXpConditionMask(void);
PVOID WhXpCompareExchange64(VOID);
PVOID WhXpDecrementLongFallback(VOID);
NTSTATUS NTAPI WhReportResourceForDetection(PDRIVER_OBJECT, PCM_RESOURCE_LIST, ULONG,
    PDEVICE_OBJECT, PCM_RESOURCE_LIST, ULONG, PBOOLEAN);
NTSTATUS NTAPI WhAssignLegacyResources(PUNICODE_STRING, PUNICODE_STRING, PDRIVER_OBJECT,
    PDEVICE_OBJECT, PIO_RESOURCE_REQUIREMENTS_LIST, PCM_RESOURCE_LIST *);
NTSTATUS NTAPI WhAssignLegacySlot(PUNICODE_STRING, PUNICODE_STRING, PDRIVER_OBJECT,
    PDEVICE_OBJECT, INTERFACE_TYPE, ULONG, ULONG, PCM_RESOURCE_LIST *);

/* InterlockedIncrement and InterlockedDecrement of NT 3.1 to 3.51 return a
 * value of the right sign only, not the result (exact from NT 4.0); drivers
 * written for later systems use the result (read: rdcuxhci.sys numbered two
 * controllers alike on NT 3.51 and its second device name collided). */
extern const WH_EXPORT WhExactInterlocked[];
extern const WH_EXPORT WhNt3PowerOverride[];
#define exactInterlocked WhExactInterlocked

/* The HAL's PCI configuration calls, always the host's: they are the HAL's
 * own wherever it has a handler for the bus, and reach the buses it has
 * none for (hpnp.c). */
static const WH_EXPORT halBusData[] = {
    { "HalGetBusData", (PVOID)WhHalGetBusData },
    { "HalGetBusDataByOffset", (PVOID)WhHalGetBusDataByOffset },
    { "HalSetBusData", (PVOID)WhHalSetBusData },
    { "HalSetBusDataByOffset", (PVOID)WhHalSetBusDataByOffset },
    { NULL, NULL }
};

/* Design record 0077, section 6: on the two kernels that take the early
 * reserve, a hosted image's plain contiguous memory can come from it. */
static const WH_EXPORT WhEarlyContiguousOverride[] = {
    { "MmAllocateContiguousMemory", (PVOID)WhMmAllocateContiguousMemory },
    { "MmFreeContiguousMemory", (PVOID)WhMmFreeContiguousMemory },
    { NULL, NULL }
};

static PVOID lookup(const WH_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) {
        const char *a = table->Name, *b = name;
        while (*a && *a == *b) ++a, ++b;
        if (!*a && !*b) return table->Address;
    }
    return NULL;
}

static BOOLEAN listed(const WH_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) {
        const char *a = table->Name, *b = name;
        while (*a && *a == *b) ++a, ++b;
        if (!*a && !*b) return TRUE;
    }
    return FALSE;
}

static PVOID findApproximate(const char *name, int level600)
{
    int requirement;
    PVOID native;
    if (!level600) return lookup(WhApproximateExports, name);
    if ((native = WhCov2cMappingRoutine(name))) return native;
    requirement = Wh600ExportRequirement(name);
    if (Wh600PrefersNative(requirement)) {
        native = WhSystemRoutine(name);
        if (native) return native;
    }
    return WhWdm600MaySupplyExport(requirement, name) ? lookup(WhWdm600Exports, name) : NULL;
}

static PVOID WhLookupApproximate(const char *name)
{
    return Wh600LookupRoutine(name, WhApproximate,
        WhApproximate600 && WhSystemLevel == WH_LEVEL_600, findApproximate);
}

static PVOID real(const char *module, const char *name, BOOLEAN usbdTable)
{
    WH_MODULE *m = WhFindModule(module);
    return m ? WhModuleExportForLink(m, name, 0, FALSE, usbdTable) : NULL;
}

static int sameImport(const char *a, const char *b)
{
    return !WhStrICmp(a, b);
}

static PVOID nt3IrpOverride(const char *name)
{
    return WhNtVersion < 0x0400 ? lookup(WhNt3IrpOverride, name) : NULL;
}

static PVOID hostedSeExports(void)
{
    /* Both the published block and the SID pointers it holds outlive hosted images. */
    static unsigned int block[WH_SE_EXPORTS_BYTES / 4];
    static PVOID pointer;
    unsigned int snapshot[WH_SE_EXPORTS_BYTES / 4];
    PVOID const *systemCell;
    BOOLEAN initialized;
    KIRQL old;

    KeAcquireSpinLock(&WhGlobalLock, &old);
    initialized = pointer != NULL;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (!initialized) {
        systemCell = WhSystemData("SeExports", sizeof(*systemCell));
        if (!systemCell || !*systemCell) return NULL;
        /* Read the kernel data before raising IRQL to publish the copy. */
        WhBuildSeExports(snapshot, *systemCell, WH_SE_EXPORTS_LEGACY_BYTES);
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (!pointer) {
            WhCopy(block, snapshot, sizeof(block));
            pointer = block;
        }
        KeReleaseSpinLock(&WhGlobalLock, old);
    }
    /* The IAT points to the pointer variable, as for the kernel export. */
    return &pointer;
}

PVOID WhLookupUsbdTable(const char *name)
{
    return lookup(WhUsbdExports, name);
}

/* NT 3.50 to 4.0 return a 16-bit count from ExIsResourceAcquiredSharedLite
 * (hres16.h); the native routine is stdcall with one argument. */
static ULONG NTAPI whIsResourceAcquiredShared16(PERESOURCE resource)
{
    static ULONG (NTAPI *native)(PERESOURCE);
    if (!native) native = (ULONG (NTAPI *)(PERESOURCE))WhSystemRoutine("ExIsResourceAcquiredSharedLite");
    return native ? WhResourceSharedWiden(native(resource)) : 0;
}

static BOOLEAN fastMutexFallbackAllowed(const char *name)
{
    return !(sameImport(name, "ExAcquireFastMutex") ||
             sameImport(name, "ExReleaseFastMutex") ||
             sameImport(name, "ExTryToAcquireFastMutex") ||
             sameImport(name, "ExAcquireFastMutexUnsafe") ||
             sameImport(name, "ExReleaseFastMutexUnsafe")) || WhInterlockedSupported();
}

static PVOID resolveImport(const char *module, const char *name, BOOLEAN runtime, BOOLEAN usbdTable)
{
    PVOID p;
    const WH_EXPORT *approximate = (const WH_EXPORT *)WhLevelApproximateTable(WhApproximate, WhApproximateExports);
    unsigned bytes;
    if (sameImport(module, "ntoskrnl.exe") || sameImport(module, "hal.dll")) {
        if (WhNtVersion < 0x0400) {
            if (sameImport(name, "KeEnterCriticalRegion") && (p = WhNt3RegionOverride(TRUE))) return p;
            if (sameImport(name, "KeLeaveCriticalRegion") && (p = WhNt3RegionOverride(FALSE))) return p;
            if ((p = WhMutexRoutine(name))) return p;       /* NT 3.1 (record 0200) */
        }
        bytes = WkXpDataSize(name, sameImport);
        if (bytes) {
            if (!sameImport(module, "ntoskrnl.exe")) return NULL;
            p = WhSystemData(name, bytes);
            if (p) return p;
            if (sameImport(name, "MmSystemRangeStart")) return WhXpNt4RangeFallback();
            if (sameImport(name, "NlsMbOemCodePageTag")) return WhXpOemTagFallback();
            return lookup(WhXpDataFallback, name);
        }
    }
    if ((sameImport(module, "ntoskrnl.exe") || sameImport(module, "hal.dll")) &&
        (listed(exactInterlocked, name) || sameImport(name, "InterlockedExchangeAdd") ||
         sameImport(name, "InterlockedCompareExchange")) && !WhInterlockedSupported())
        return NULL;
    if (!WhStrICmp(module, "ntoskrnl.exe")) {
        BOOLEAN level600 = (BOOLEAN)(WhApproximate600 && WhSystemLevel == WH_LEVEL_600);
        /* The image linker restores native imports where the client and level
         * permit it (record 0086, section 5). */
        if (level600 || WhNtVersion < 0x0500) {
            if (sameImport(name, "ZwLoadDriver")) return (PVOID)WhLoadKmdfDriver;
            if (sameImport(name, "ZwUnloadDriver")) return (PVOID)WhUnloadKmdfDriver;
        }
        if (sameImport(name, "SeExports"))
            return WhNtVersion < 0x0500 ? hostedSeExports() : real("ntoskrnl.exe", "SeExports", usbdTable);
        if (!runtime && !WhStrICmp(name, "KiBugCheckData")) {
            p = WhSystemData(name, 4 * sizeof(ULONG));
            return p ? p : lookup(WhKernelFallbackWdf, name);
        }
        if (!WhStrICmp(name, "ExfInterlockedCompareExchange64"))
            return WhXpCompareExchange64();
        /* Private handles must reach this family before any ordinary
         * handle provider. Its close delegates non-timers to hreg.c. */
        if (WhApproximate && WhNtVersion < 0x0500 && WhTimerAvailable() &&
            (p = lookup(WhTimerExports, name))) return p;
        if (!level600 && listed(WhApcExports, name)) return WhApcRoutine();
        if ((p = lookup(WhIo120Override, name))) return p;
        if ((p = lookup(WhRegistryOverride, name))) return p;
        if ((p = WhLegacyTimerOverride(name))) return p;
        if ((p = lookup(WhKernelOverride, name))) return p;
        if ((p = lookup(WhMdlOverride, name))) return p;      /* hwdm.c: advanced MDLs put back */
        /* The cache's three names are the host's always, never mixed with a
         * system's that would not know its copies (kernel/wdmsd.c). */
        if ((p = lookup((const WH_EXPORT *)WkSdExports, name)))
            return WhInterlockedSupported() ? p : NULL;
        if (WhNtVersion < 0x0400 && (p = lookup(exactInterlocked, name))) return p;
        if (WhNtVersion < 0x0500 && listed(WhNt3Formats, name)) return lookup((const WH_EXPORT *)WkRtlExports, name);
        if ((p = nt3IrpOverride(name))) return p;
        if (WhNtVersion < 0x0400 && (p = lookup(WhNt3PowerOverride, name))) return p;
        /* PsCreateSystemThread is an exception to the kernel's routine
         * first: on NT 3.1 to 4.0 the host answers it to clear
         * OBJ_KERNEL_HANDLE, which those kernels lack, on a copy before the
         * kernel sees it (design record 0045, section 3.6); on a kernel of 5
         * or later the kernel's routine is found as now. */
        if (WhNtVersion < 0x0500 && (p = lookup(WhPsCreateOverride, name))) return p;
        if (sameImport(name, "ExIsResourceAcquiredSharedLite") &&
            (p = WhResourceSharedBinding(WhNtVersion, WhSystemRoutine(name), (PVOID)whIsResourceAcquiredShared16)))
            return p;
        if ((p = lookup(halBusData, name))) return p;
        if (WhNtVersion < 0x0500 && (p = lookup(WhFsdOverride, name))) return p;
        if (WhNtVersion == 0x0351) {
            if (!WhStrICmp(name, "ZwCreateTimer") && WhSystemRoutine("ZwCreateTimer"))
                return (PVOID)xpCreateTimer351;
            if (!WhStrICmp(name, "ZwSetTimer") && WhSystemRoutine("ZwSetTimer"))
                return (PVOID)xpSetTimer351;
        }
        if ((WhNtVersion == 0x0310 || WhNtVersion == 0x0350) &&
            (p = lookup(WhEarlyContiguousOverride, name))) return p;
        /* The host's SpecifyCache blocks can also be freed by the plain API. */
        if (WhNtVersion < 0x0500 && !WhStrICmp(name, "MmFreeContiguousMemory"))
            return (PVOID)WhMmFreeContiguousMemory;
        /* The fallback revert must see the matching set even when the
         * kernel exports only the setter. */
        if (level600 && !WhStrICmp(name, "KeSetSystemAffinityThread") &&
            !WhSystemRoutine("KeRevertToUserAffinityThread"))
            return (PVOID)WhSetHostedSystemAffinityThread;
        /* RtlGetVersion and PoGetSystemWake also have opt-in dynamic
         * lookup entries. Their import bindings always prefer the kernel. */
        if (level600 && WhStrICmp(name, "RtlGetVersion") && WhStrICmp(name, "PoGetSystemWake") &&
            WhStrICmp(name, "ZwWaitForSingleObject") && (p = WhLookupApproximate(name))) return p;
        if (level600 && !WhStrICmp(name, "ZwDeviceIoControlFile")) return real("ntoskrnl.exe", name, usbdTable);
        if (WhNtVersion >= 0x0310 && WhNtVersion <= 0x0351 &&
            sameImport(name, "MmMapIoSpace") && WhSystemRoutine("MmMapIoSpace") &&
            WhSystemRoutine("MmUnmapIoSpace")) return (PVOID)WhMapVideoDisplay;
        if ((p = lookup(WhSecurityFallback, name))) {
            PVOID get = WhSystemRoutine("ObGetObjectSecurity");
            PVOID release = WhSystemRoutine("ObReleaseObjectSecurity");
            enum WH_SECURITY_PROVIDER provider = WhSecurityProvider(get != NULL, release != NULL,
                WhSystemRoutine("ObOpenObjectByPointer") != NULL,
                WhSystemRoutine("ZwQuerySecurityObject") != NULL,
                WhSystemRoutine("NtQuerySecurityObject") != NULL,
                WhSystemRoutine("KeGetPreviousMode") != NULL,
                WhApproximate && (WhNtVersion == 0x0310 || WhNtVersion == 0x0350));
            /* A borrowed descriptor must always go back to the same owner. */
            if (provider == WhSecurityNative)
                return sameImport(name, "ObGetObjectSecurity") ? get : release;
            return provider != WhSecurityUnavailable ? p : NULL;
        }
        /* Route both handle kinds when the hosted data lock below coexists
         * with a native unlock. Keep a native pair intact. */
        if (WhNtVersion == 0x0350 && !WhStrICmp(name, "MmUnlockPagableImageSection") &&
            !WhSystemRoutine("MmLockPagableDataSection") && real("ntoskrnl.exe", name, usbdTable))
            return (PVOID)WhUnlockResidentImageSection;
        if (WhXpSListLookup(name, TRUE, &p)) return p;
        if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;
        if (WhNtVersion >= 0x0310 && WhNtVersion <= 0x0351) {
            if (!WhStrICmp(name, "MmMapVideoDisplay") &&
                WhSystemRoutine("MmMapIoSpace") && WhSystemRoutine("MmUnmapIoSpace"))
                return (PVOID)WhMapVideoDisplay;
            if (!WhStrICmp(name, "MmUnmapVideoDisplay") &&
                (p = WhSystemRoutine("MmUnmapIoSpace"))) return p;
        }
        if ((p = real("hal.dll", name, usbdTable))) return p;      /* moved between modules across releases */
        if (!fastMutexFallbackAllowed(name)) return NULL;
        /* The hosted S-list family, whole or withheld (record 0090, 3.2). */
        if (WhXpSListLookup(name, FALSE, &p)) return p;
        /* Record 0090, sections 3.3 and 3.4, where the kernel has none. */
        if (!WhStrICmp(name, "KePulseEvent")) return WhXpPulseEvent();
        if (!WhStrICmp(name, "KeFlushQueuedDpcs")) return WhFlushQueuedDpcsRoutine();
        /* One processor is every DPC's target. With several, NT 3.1 and 3.5
         * cannot choose one, so the name stays unresolved (record 0194). */
        if (sameImport(name, "KeSetTargetProcessorDpc")) return WhSingleTargetDpc();
        if (!WhStrICmp(name, "ZwWaitForSingleObject"))
            return WhNtVersion == 0x0310 ? WhNt31ZwWait() : NULL;
        /* Record 0183: the host's own, where the kernel lacks the name and
         * the host's start verified the kernel's row. */
        if ((p = WhNpxTimerLookup(name))) return p;
        /* NT 3.1 and 3.5: the host's own raise (hwdm.c). */
        if (sameImport(name, "RtlRaiseException") && (p = WhRaiseRoutine())) return p;
        if (sameImport(name, "KeQueryPriorityThread") && !WhPriorityAvailable()) return NULL;
        if (sameImport(name, "KeQueryRuntimeThread") && !WhRuntimeAvailable()) return NULL;
        if (sameImport(name, "KeQueryActiveProcessors") && !WhActiveMaskAvailable()) return NULL;
        if (sameImport(name, "RtlxAnsiStringToUnicodeSize"))
            return real("ntoskrnl.exe", "RtlAnsiStringToUnicodeSize", usbdTable);
        if (sameImport(name, "RtlxUnicodeStringToAnsiSize"))
            return real("ntoskrnl.exe", "RtlUnicodeStringToAnsiSize", usbdTable);
        if (WhNtVersion == 0x0310 && sameImport(name, "ExInterlockedExtendZone"))
            return WhNt31ZoneRoutine();
        if (WhNtVersion == 0x0400 && sameImport(name, "ExVerifySuite"))
            return WhNt4SuiteRoutine();
        /* Resolve the legacy version fallback before the KMDF table. */
        if (!WhStrICmp(name, "RtlGetVersion")) {
            int provider = Wh600VersionFallback(level600, approximate != NULL);
            if (provider == WH600_VERSION_XP) return WhXpVersionFallback();
            if (provider == WH600_VERSION_NONE) return NULL;
        }
        if (sameImport(name, "KeInitializeTimerEx")) return WhLegacyTimerInitializer();
        if ((p = WhLegacySecurityRoutine(name))) return p;
        /* KMDF needs these static imports even below 6.00. The
         * hosted routine lookup only adds names from the opt-in table. */
        if (!runtime && (p = lookup(WhKernelFallbackWdf, name)) &&
            (level600 || WhStrICmp(name, "KeRevertToUserAffinityThread"))) return p;
        if (level600 && listed(WhApcExports, name)) return WhApcRoutine();
        if (!WhStrICmp(name, "Exfi386InterlockedDecrementLong") && WhNtVersion == 0x0310)
            return WhXpDecrementLongFallback();
        if (!WhStrICmp(name, "PsGetCurrentProcessId"))
            return WhXpIdentityLookup(TRUE);
        if (!WhStrICmp(name, "PsGetCurrentThreadId"))
            return WhXpIdentityLookup(FALSE);
        if (!WhStrICmp(name, "PsGetCurrentProcess"))
            return real("ntoskrnl.exe", "IoGetCurrentProcess", usbdTable);
        if (WhNtVersion == 0x0310 && !WhStrICmp(name, "MmIsThisAnNtAsSystem")) {
            p = WhXpNt31ProductLookup();
            if (p) return p;
        }
        if (!WhStrICmp(name, "VerSetConditionMask"))
            return WhXpConditionMask();
        if (!WhStrICmp(name, "RtlVerifyVersionInfo"))
            return approximate ? WhXpVerifyVersionFallback() : NULL;
        if (!WhStrICmp(name, "MmProbeAndLockProcessPages") && !WhProcessProbeAvailable()) return NULL;
        if ((p = lookup(WhFileFallback, name))) return p;
        if (!WhStrICmp(name, "RtlWalkFrameChain")) return WhXpFrameLookup();
        if ((p = WhXpRaiseLookup(name))) return p;
        if (sameImport(name, "MmMapViewInSessionSpace")) return WhXpSessionView(WhNtVersion, TRUE);
        if (sameImport(name, "MmUnmapViewInSessionSpace")) return WhXpSessionView(WhNtVersion, FALSE);
        if (WhApproximate && sameImport(name, "ExAllocatePoolWithTagPriority"))
            return (PVOID)WhAllocatePriorityPool;
        if (WhApproximate && sameImport(name, "IoReportResourceForDetection"))
            return (PVOID)WhReportResourceForDetection;
        if (WhApproximate && WhNtVersion == 0x0310 && sameImport(name, "IoAssignResources"))
            return (PVOID)WhAssignLegacyResources;
        if (!level600 && approximate && (p = lookup(approximate, name))) return p;
        if ((p = lookup(WhKernelFallback, name))) return p;
        if (!WhStrICmp(name, "IoGetInitialStack") && !WhSystemRoutine("KeGetCurrentThread")) return NULL;
        if (!WhStrICmp(name, "IoReportTargetDeviceChange") && !WhCustomAvailable()) return NULL;
        if ((p = lookup(WhKernelFallback2, name))) return p;
        if (WhNtVersion == 0x0310 && (p = lookup(WhNt31ResourceExports, name))) return p;
        /* A kernel with the Lite family but not its fastcall release
         * (NT 3.50): the kernel's own release for the current thread. */
        if (sameImport(name, "ExReleaseResourceLite") && (p = WhNativeReleaseResourceLite())) return p;
        if ((p = lookup(WhKernelFallback3, name))) return p;
        if ((p = lookup(WhKernelFallback4, name))) return p;
        if ((p = lookup(WhKernelFallback5, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkSvcExports, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkRtlExports, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkExtExports, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkRangeExports, name))) return p;
        return lookup(WhHalFallback, name);
    }
    if (!WhStrICmp(module, "hal.dll")) {
        if (WhApproximate600 && WhSystemLevel == WH_LEVEL_600 &&
            (sameImport(name, "ZwLoadDriver") || sameImport(name, "ZwUnloadDriver"))) return NULL;
        if ((p = lookup(halBusData, name))) return p;
        if (WhXpSListLookup(name, TRUE, &p)) return p;
        if ((p = real("hal.dll", name, usbdTable))) return p;
        if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;
        if (!fastMutexFallbackAllowed(name)) return NULL;
        if (WhXpSListLookup(name, FALSE, &p)) return p;
        /* NT 3.1's wait under either module's name is the trap stub (record 0105). */
        if (!WhStrICmp(name, "ZwWaitForSingleObject")) return WhNtVersion == 0x0310 ? WhNt31ZwWait() : NULL;
        if ((p = lookup(WhHalFallback, name))) return p;
        /* After the HAL's own and the host's table: neither has it on NT 3.1. */
        if (WhApproximate && WhNtVersion == 0x0310 && sameImport(name, "HalAssignSlotResources"))
            return (PVOID)WhAssignLegacySlot;
        if ((p = lookup(WhKernelOverride, name))) return p;
        if ((p = lookup(WhKernelFallback, name))) return p;
        if ((p = lookup(WhKernelFallback4, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkRtlExports, name))) return p;
        return lookup((const WH_EXPORT *)WkExtExports, name);
    }
    if (!WhStrICmp(module, "portcls.sys")) return lookup(WhPortClsExports, name);
    if (!WhStrICmp(module, "ks.sys")) return lookup(WhKsExports, name);
    if (!WhStrICmp(module, "usbd.sys")) return NULL;
    {
        const WK_MODULE_HOOK *hook = WhHookedModule(module);    /* hmodules.h */
        if (hook) return hook->Lookup(name);
    }
    {
        /* An aliased module answers by its stand-in too (WhFindDependency). */
        WH_MODULE *m = WhFindDependency(module);
        if (m) return WhModuleExportForLink(m, name, 0, FALSE, usbdTable);
        /* No WMILIB.SYS file was found (record 0213). */
        return WhStrICmp(module, "wmilib.sys") ? NULL : WkWmiLookup(name);
    }
}

PVOID WhResolveImport(const char *module, const char *name)
{
    return resolveImport(module, name, FALSE, FALSE);
}

PVOID WhResolveImportForLink(const char *module, const char *name, BOOLEAN usbdTable)
{
    return resolveImport(module, name, FALSE, usbdTable);
}

static PVOID resolveHostedBase(const char *name)
{
    return resolveImport("ntoskrnl.exe", name, TRUE, FALSE);
}

static PVOID resolveHosted600(const char *name)
{
    return findApproximate(name, TRUE);
}

PVOID WhResolveHostedRoutine(const char *name)
{
    return Wh600RuntimeLookup(name, WhApproximate600 && WhSystemLevel == WH_LEVEL_600,
        resolveHostedBase, resolveHosted600);
}
