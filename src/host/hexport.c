/* Import resolution for host-mapped images. */
#include "host.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmext.h"
#include "../kernel/wdmsd.h"
#include "hmodules.h"
#include "htree.h"
#include "hxptimer.h"
#include "../kernel/wdxpdata.h"

PVOID WhXpRaiseLookup(const char *name);

extern const WH_EXPORT WhKernelFallback[], WhKernelFallback2[], WhKernelFallback3[], WhKernelOverride[], WhHalFallback[];
extern const WH_EXPORT WhKernelFallback4[], WhKernelFallback5[], WhNt31Override[], WhNt3Formats[];
extern const WH_EXPORT WhMdlOverride[], WhIo120Override[], WhSecurityFallback[], WhApcExports[];
extern const WH_EXPORT WhRegistryOverride[], WhFileFallback[], WhApproximateExports[], WhPsCreateOverride[];
extern const WH_EXPORT WhFsdOverride[], WhNt3IrpOverride[];
PVOID WhApcRoutine(VOID);
BOOLEAN WhRuntimeAvailable(VOID);
PVOID WhXpVersionFallback(void);
PVOID WhXpVerifyVersionFallback(void);
PVOID WhXpConditionMask(void);
PVOID WhXpCompareExchange64(VOID);
PVOID WhXpDecrementLongFallback(VOID);

/* InterlockedIncrement and InterlockedDecrement of NT 3.1 to 3.51 return a
 * value of the right sign only, not the result (exact from NT 4.0); drivers
 * written for later systems use the result (read: rdcuxhci.sys numbered two
 * controllers alike on NT 3.51 and its second device name collided). */
extern const WH_EXPORT WhExactInterlocked[];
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

static PVOID real(const char *module, const char *name)
{
    WH_MODULE *m = WhFindModule(module);
    return m ? WhModuleExport(m, name, 0, FALSE) : NULL;
}

static int sameImport(const char *a, const char *b)
{
    return !WhStrICmp(a, b);
}

static PVOID nt3IrpOverride(const char *name)
{
    return WhNtVersion < 0x0400 ? lookup(WhNt3IrpOverride, name) : NULL;
}

PVOID WhResolveImport(const char *module, const char *name)
{
    PVOID p;
    const WH_EXPORT *approximate = (const WH_EXPORT *)WhLevelApproximateTable(WhApproximate, WhApproximateExports);
    unsigned bytes;
    if (sameImport(module, "ntoskrnl.exe") || sameImport(module, "hal.dll")) {
        bytes = WkXpDataSize(name, sameImport);
        if (bytes) {
            if (!sameImport(module, "ntoskrnl.exe")) return NULL;
            p = WhSystemData(name, bytes);
            return p ? p : lookup(WhXpDataFallback, name);
        }
    }
    if (!WhStrICmp(module, "ntoskrnl.exe")) {
        if (!WhStrICmp(name, "ExfInterlockedCompareExchange64"))
            return WhXpCompareExchange64();
        if (!WhStrICmp(name, "KeQueryRuntimeThread") && !WhRuntimeAvailable()) return NULL;
        if (listed(WhApcExports, name)) return WhApcRoutine();
        if ((p = lookup(WhIo120Override, name))) return p;
        if ((p = lookup(WhRegistryOverride, name))) return p;
        if ((p = lookup(WhKernelOverride, name))) return p;
        if ((p = lookup(WhMdlOverride, name))) return p;      /* hwdm.c: advanced MDLs put back */
        /* The cache's three names are the host's always, never mixed with a
         * system's that would not know its copies (kernel/wdmsd.c). */
        if ((p = lookup((const WH_EXPORT *)WkSdExports, name))) return p;
        if (WhNtVersion < 0x0400 && (p = lookup(exactInterlocked, name))) return p;
        if (WhNtVersion < 0x0400 && listed(WhNt3Formats, name)) return lookup((const WH_EXPORT *)WkRtlExports, name);
        if ((p = nt3IrpOverride(name))) return p;
        if (WhNtVersion < 0x0350 && (p = lookup(WhNt31Override, name))) return p;
        /* PsCreateSystemThread is an exception to the kernel's routine
         * first: on NT 3.1 to 4.0 the host answers it to clear
         * OBJ_KERNEL_HANDLE, which those kernels lack, on a copy before the
         * kernel sees it (design record 0045, section 3.6); on a kernel of 5
         * or later the kernel's routine is found as now. */
        if (WhNtVersion < 0x0500 && (p = lookup(WhPsCreateOverride, name))) return p;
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
        if ((p = real("ntoskrnl.exe", name))) return p;
        if ((p = real("hal.dll", name))) return p;      /* moved between modules across releases */
        if (!WhStrICmp(name, "Exfi386InterlockedDecrementLong") && WhNtVersion == 0x0310)
            return WhXpDecrementLongFallback();
        if (!WhStrICmp(name, "PsGetCurrentProcess"))
            return real("ntoskrnl.exe", "IoGetCurrentProcess");
        if (!WhStrICmp(name, "VerSetConditionMask"))
            return WhXpConditionMask();
        if (!WhStrICmp(name, "RtlVerifyVersionInfo"))
            return approximate ? WhXpVerifyVersionFallback() : NULL;
        if (!WhStrICmp(name, "RtlGetVersion"))
            return approximate ? WhXpVersionFallback() : NULL;
        if ((p = lookup(WhSecurityFallback, name)) &&
            WhSystemRoutine("ObOpenObjectByPointer") && WhSystemRoutine("ZwQuerySecurityObject")) return p;
        if ((p = lookup(WhFileFallback, name))) return p;
        if (approximate && (p = WhXpRaiseLookup(name))) return p;
        if (approximate && (p = lookup(approximate, name))) return p;
        if ((p = lookup(WhKernelFallback, name))) return p;
        if ((p = lookup(WhKernelFallback2, name))) return p;
        if ((p = lookup(WhKernelFallback3, name))) return p;
        if ((p = lookup(WhKernelFallback4, name))) return p;
        if ((p = lookup(WhKernelFallback5, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkSvcExports, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkRtlExports, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkExtExports, name))) return p;
        return lookup(WhHalFallback, name);
    }
    if (!WhStrICmp(module, "hal.dll")) {
        if ((p = lookup(halBusData, name))) return p;
        if ((p = real("hal.dll", name))) return p;
        if ((p = real("ntoskrnl.exe", name))) return p;
        if ((p = lookup(WhHalFallback, name))) return p;
        if ((p = lookup(WhKernelOverride, name))) return p;
        if ((p = lookup(WhKernelFallback, name))) return p;
        if ((p = lookup(WhKernelFallback4, name))) return p;
        if ((p = lookup((const WH_EXPORT *)WkRtlExports, name))) return p;
        return lookup((const WH_EXPORT *)WkExtExports, name);
    }
    if (!WhStrICmp(module, "portcls.sys")) return lookup(WhPortClsExports, name);
    if (!WhStrICmp(module, "ks.sys")) return lookup(WhKsExports, name);
    if (!WhStrICmp(module, "usbd.sys")) return lookup(WhUsbdExports, name);
    {
        const WK_MODULE_HOOK *hook = WhHookedModule(module);    /* hmodules.h */
        if (hook) return hook->Lookup(name);
    }
    {
        WH_MODULE *m = WhFindModule(module);
        return m ? WhModuleExport(m, name, 0, FALSE) : NULL;
    }
}
