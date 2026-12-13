/* PE loader for WDM driver images in the VMM backend (WINWDM.386), first stage.
 *
 * A Win32 program passes the bytes of an x86 .SYS file through
 * DeviceIoControl (WK_IOCTL_LOAD). The VxD maps the image into locked system
 * pages, applies its base relocations and links its imports against the
 * kernel services this backend implements. Names the backend lacks are
 * linked to a stub that returns STATUS_NOT_IMPLEMENTED and are reported to
 * the caller, so the same request audits a vendor driver (for example
 * ICHAUD.SYS) without running it. When every import resolved, or the caller
 * asked for it, the loader creates a driver object, calls DriverEntry, sends
 * IRP_MJ_CREATE, one buffered IRP_MJ_DEVICE_CONTROL and IRP_MJ_CLOSE to the
 * driver's first device, calls DriverUnload and frees the image.
 *
 * The second stage (design record 0004) links the same images against its
 * services first (vxd_host.h's export tables), then against the names
 * above; its Plug and Play manager (vxd_pnp.c) maps images through
 * WkLoaderMap and hosts them resident. PortCls, KS and a WinMM bridge are
 * still missing. A module an image imports that the backend does not answer
 * itself is a library, loaded from WINWDM's own folder (design record 0020,
 * vxd_modlib.h). */
#include "wdxpversion.h"
#include <ntddk.h>
#include "wkpe.h"
#include "protocol.h"
#include "resident.h"
#include "vxd_host.h"
#include "vxd_plat31.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wdmrange.h"
#include "wdmsd.h"
#include "wdxpdata.h"
#include "vxd_seh.h"
#include "wdmmodhook.h"
#include "vxd_libinit.h"
#ifndef WK_LOADER_HOST_TEST
#include "vxd_pnp.h"
#include "../ndis/wkndisif.h"
#endif
#include "wkmoduleinfo.h"
#include "../ndis/wkn6lookup.h"
#ifndef WK_LOADER_HOST_TEST
#include "../include/wk_diag_table.h"
VOID NTAPI WkGateNdisPublish(ULONG, WK_DIAG_TICKET *, const WK_DIAG_ROW *, ULONG);
#endif
#include "vxd_imagesection.h"

#ifndef IMAGE_REL_BASED_ABSOLUTE
#define IMAGE_REL_BASED_ABSOLUTE 0
#define IMAGE_REL_BASED_HIGHLOW 3
#endif

extern PVOID WK_CDECL WkGetSystemPages(ULONG pages, PULONG handle);
extern void WK_CDECL WkReturnSystemPages(ULONG handle);
extern KIRQL WK_CDECL WkMaskInterrupts(void);
extern void WK_CDECL WkRestoreInterrupts(KIRQL previous);
#ifndef WK_LOADER_HOST_TEST
#include "wdm600.h"
#include "wdmkmdf.h"
static BOOLEAN kmdfEnabled;
static int kmdfRoute;                   /* record 0123: the boot's route, read once */
static WK_KMDF_OWN kmdfOwn;             /* the own route's active build, read with it */
extern ULONG WK_CDECL WkVmmTestDebugInstalled(VOID);
static NTSTATUS NTAPI kmdfLoadDriver(PUNICODE_STRING service);
static NTSTATUS NTAPI kmdfUnloadDriver(PUNICODE_STRING service);
VOID NTAPI WkIoInitializeRemoveLockEx(PIO_REMOVE_LOCK, ULONG, ULONG, ULONG, ULONG);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PIO_REMOVE_LOCK, PVOID, PCSTR, ULONG, ULONG);
VOID NTAPI WkIoReleaseRemoveLockEx(PIO_REMOVE_LOCK, PVOID, ULONG);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK, PVOID, ULONG);
VOID NTAPI WkIoReuseIrp(PIRP, NTSTATUS);
#endif

/* Request and reply of WK_IOCTL_LOAD (see include/protocol.h). */
typedef struct {
    ULONG Flags;                       /* WK_LOAD_RUN: call DriverEntry even with missing imports */
    ULONG Code;                        /* device control code sent to the first device */
    ULONG Input;                       /* ULONG sent with it */
    ULONG ImageBytes;
    /* image bytes follow */
} WK_LOAD_REQUEST;

typedef struct {
    ULONG Status;                      /* loader result (NTSTATUS) */
    ULONG ImageSize;
    ULONG Imports, Missing;
    ULONG EntryStatus;                 /* DriverEntry result, or STATUS_PENDING when not called */
    ULONG Devices;
    ULONG CreateStatus, ControlStatus, CloseStatus;
    ULONG Reply, ReplyBytes;
    ULONG Unloaded;
    char MissingNames[2048];           /* "module!name" lines */
} WK_LOAD_REPLY;

#define WK_LOAD_RUN 1

static void zero(void *p, ULONG n) { UCHAR *b = p; while (n--) *b++ = 0; }
static void copy(void *d, const void *s, ULONG n) { UCHAR *a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return lower(*a) == lower(*b);
}

static NTSTATUS NTAPI notImplemented(void) { return STATUS_NOT_IMPLEMENTED; }

#ifndef WK_LOADER_HOST_TEST
static void debugText(const char *text)
{
    while (*text) { WkCcOutByte(0xe9, (UCHAR)*text); ++text; }
}

/* ------------------------------------------------ services for drivers */

static PVOID NTAPI exAllocatePool(POOL_TYPE pool, SIZE_T bytes) { (void)pool; return WkResidentAllocate(bytes); }
static PVOID NTAPI exAllocatePoolWithTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag) { (void)tag; return exAllocatePool(pool, bytes); }
static VOID NTAPI exFreePool(PVOID p) { WkResidentFree(p); }
static VOID NTAPI exFreePoolWithTag(PVOID p, ULONG tag) { (void)tag; WkResidentFree(p); }
static KIRQL NTAPI keGetCurrentIrql(void) { KIRQL l = WkMaskInterrupts(); WkRestoreInterrupts(l); return l; }
static ULONG __cdecl dbgPrint(PCSTR format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    WkVxdDebugPrintV(NULL, format, arguments);
    va_end(arguments);
    return STATUS_SUCCESS;
}
static void *__cdecl crtMemset(void *d, int c, size_t n) { UCHAR *p = d; while (n--) *p++ = (UCHAR)c; return d; }
static void *__cdecl crtMemcpy(void *d, const void *s, size_t n) { copy(d, s, (ULONG)n); return d; }

/* Spin locks on uniprocessor Windows 9x / 3.x: DISPATCH_LEVEL is
 * approximated by masking interrupts, as in the rest of this backend. */
static VOID NTAPI keInitializeSpinLock(PKSPIN_LOCK lock) { *lock = 0; }
static KIRQL __fastcall kfAcquireSpinLock(PKSPIN_LOCK lock) { (void)lock; return WkMaskInterrupts(); }
static VOID __fastcall kfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old) { (void)lock; WkRestoreInterrupts(old); }
static VOID __fastcall kefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static VOID __fastcall kefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
static KIRQL __fastcall kfRaiseIrql(KIRQL level) { KIRQL old = WkMaskInterrupts(); if (level < DISPATCH_LEVEL) WkRestoreInterrupts(old); return old; }
static VOID __fastcall kfLowerIrql(KIRQL level) { if (level < DISPATCH_LEVEL) WkRestoreInterrupts(level); }
/* The VxD also runs on a 386 (no XADD or CMPXCHG): uniprocessor interlocked
 * operations mask interrupts around the update. */
static LONG interlockedAdd(volatile LONG *v, LONG add, BOOLEAN returnOld)
{
    KIRQL l = WkMaskInterrupts();
    LONG old = *v;
    LONG updated = (LONG)((ULONG)old + (ULONG)add);
    *v = updated;
    WkRestoreInterrupts(l);
    return returnOld ? old : updated;
}
static LONG __fastcall interlockedIncrement(volatile LONG *v) { return interlockedAdd(v, 1, FALSE); }
static LONG __fastcall interlockedDecrement(volatile LONG *v) { return interlockedAdd(v, -1, FALSE); }
static LONG __fastcall interlockedExchangeAdd(volatile LONG *v, LONG x) { return interlockedAdd(v, x, TRUE); }
static LONG __fastcall interlockedExchange(volatile LONG *v, LONG x)
{
    KIRQL l = WkMaskInterrupts();
    LONG old = *v;
    *v = x;
    WkRestoreInterrupts(l);
    return old;
}
static LONG __fastcall interlockedCompareExchange(volatile LONG *v, LONG x, LONG c)
{
    KIRQL l = WkMaskInterrupts();
    LONG old = *v;
    if (old == c) *v = x;
    WkRestoreInterrupts(l);
    return old;
}
static UCHAR NTAPI readPortUchar(PUCHAR p) { return WkCcInByte((USHORT)(ULONG_PTR)p); }
static USHORT NTAPI readPortUshort(PUSHORT p) { return WkCcInWord((USHORT)(ULONG_PTR)p); }
static ULONG NTAPI readPortUlong(PULONG p) { return WkCcInDword((USHORT)(ULONG_PTR)p); }
static VOID NTAPI writePortUchar(PUCHAR p, UCHAR v) { WkCcOutByte((USHORT)(ULONG_PTR)p, v); }
static VOID NTAPI writePortUshort(PUSHORT p, USHORT v) { WkCcOutWord((USHORT)(ULONG_PTR)p, v); }
static VOID NTAPI writePortUlong(PULONG p, ULONG v) { WkCcOutDword((USHORT)(ULONG_PTR)p, v); }
/* Legacy 3.x binding. */
static VOID NTAPI keStallExecutionProcessor(ULONG us) { while (us--) readPortUchar((PUCHAR)0x61); }

static ULONG pitCount(VOID)
{
    ULONG low;
    WkCcOutByte(0x43, 0);               /* 8254 latch command, channel 0 */
    low = WkCcInByte(0x40);
    return low | ((ULONG)WkCcInByte(0x40) << 8);
}

static VOID NTAPI win95StallExecutionProcessor(ULONG us)
{
    while (us) {
        ULONG chunk = us < 32 ? us : 32;
        /* 1.2 MHz bounds the nominal 1.193182 MHz PIT, including clock
         * tolerance. Allow one tick for phase and at most three decrements
         * per tick (mode 3 odd counts). Ignore reloads and ambiguous zero. */
        ULONG remaining = 3 * ((6 * chunk + 4) / 5 + 1);
        ULONG samples = remaining * 1024;
        ULONG flags = WkPlatDisable(), previous;
        /* A latch already pending can outlive the first latch command. */
        pitCount();
        previous = pitCount();
        while (samples) {
            ULONG count = pitCount();
            if (count && count < previous) {
                ULONG delta = previous - count;
                if (delta >= remaining) break;
                remaining -= delta;
            }
            previous = count;
            --samples;
        }
        WkPlatRestore(flags);
        if (!samples) {
            keStallExecutionProcessor(us);
            return;
        }
        us -= chunk;
    }
}

static VOID NTAPI rtlInitAnsiString(PANSI_STRING s, PCSZ text)
{
    USHORT n = 0;
    if (text) while (n < 0xfffe && text[n]) ++n;
    s->Buffer = (PCHAR)text; s->Length = n; s->MaximumLength = text ? n + 1 : 0;
}
/* Microsoft C 64-bit helpers (src/host/hmath.S). */
extern char whAllmul[], whAlldiv[], whAulldiv[], whAllrem[], whAullrem[], whAllshl[], whAllshr[], whAullshr[],
    whAlldvrm[], whAulldvrm[], whChkstk[];

typedef struct { const char *Name; PVOID Address; } EXPORT;
static const EXPORT kernelExports[] = {
    { "IoCreateDevice", (PVOID)IoCreateDevice },
    { "IoDeleteDevice", (PVOID)IoDeleteDevice },
    { "IoAttachDeviceToDeviceStack", (PVOID)IoAttachDeviceToDeviceStack },
    { "IoDetachDevice", (PVOID)IoDetachDevice },
    { "IoGetAttachedDevice", (PVOID)IoGetAttachedDevice },
    { "IoAllocateIrp", (PVOID)IoAllocateIrp },
    { "IoFreeIrp", (PVOID)IoFreeIrp },
    { "IoInitializeIrp", (PVOID)IoInitializeIrp },
    { "IoReuseIrp", (PVOID)WkIoReuseIrp },
    { "IofCallDriver", (PVOID)IofCallDriver },
    { "IofCompleteRequest", (PVOID)IofCompleteRequest },
    { "IoInitializeRemoveLockEx", (PVOID)WkIoInitializeRemoveLockEx },
    { "IoAcquireRemoveLockEx", (PVOID)WkIoAcquireRemoveLockEx },
    { "IoReleaseRemoveLockEx", (PVOID)WkIoReleaseRemoveLockEx },
    { "IoReleaseRemoveLockAndWaitEx", (PVOID)WkIoReleaseRemoveLockAndWaitEx },
    { "RtlInitUnicodeString", (PVOID)RtlInitUnicodeString },
    { "ExAllocatePool", (PVOID)exAllocatePool },
    { "ExAllocatePoolWithTag", (PVOID)exAllocatePoolWithTag },
    { "ExFreePool", (PVOID)exFreePool },
    { "ExFreePoolWithTag", (PVOID)exFreePoolWithTag },
    { "KeGetCurrentIrql", (PVOID)keGetCurrentIrql },
    { "DbgPrint", (PVOID)dbgPrint },
    { "KeInitializeSpinLock", (PVOID)keInitializeSpinLock },
    { "KfAcquireSpinLock", (PVOID)kfAcquireSpinLock },
    { "KfReleaseSpinLock", (PVOID)kfReleaseSpinLock },
    { "KefAcquireSpinLockAtDpcLevel", (PVOID)kefAcquireSpinLockAtDpcLevel },
    { "KefReleaseSpinLockFromDpcLevel", (PVOID)kefReleaseSpinLockFromDpcLevel },
    { "KfRaiseIrql", (PVOID)kfRaiseIrql },
    { "KfLowerIrql", (PVOID)kfLowerIrql },
    { "InterlockedIncrement", (PVOID)interlockedIncrement },
    { "InterlockedDecrement", (PVOID)interlockedDecrement },
    { "InterlockedExchange", (PVOID)interlockedExchange },
    { "InterlockedExchangeAdd", (PVOID)interlockedExchangeAdd },
    { "InterlockedCompareExchange", (PVOID)interlockedCompareExchange },
    { "READ_PORT_UCHAR", (PVOID)readPortUchar },
    { "READ_PORT_USHORT", (PVOID)readPortUshort },
    { "READ_PORT_ULONG", (PVOID)readPortUlong },
    { "WRITE_PORT_UCHAR", (PVOID)writePortUchar },
    { "WRITE_PORT_USHORT", (PVOID)writePortUshort },
    { "WRITE_PORT_ULONG", (PVOID)writePortUlong },
    { "KeStallExecutionProcessor", (PVOID)keStallExecutionProcessor },
    { "RtlInitAnsiString", (PVOID)rtlInitAnsiString },
    { "_allmul", (PVOID)whAllmul },
    { "_alldiv", (PVOID)whAlldiv },
    { "_aulldiv", (PVOID)whAulldiv },
    { "_allrem", (PVOID)whAllrem },
    { "_aullrem", (PVOID)whAullrem },
    { "_allshl", (PVOID)whAllshl },
    { "_allshr", (PVOID)whAllshr },
    { "_aullshr", (PVOID)whAullshr },
    /* The division helpers that give the remainder too, and the stack
     * probe, as WDMHOST.SYS gives them on NT (src/host/hkernel.c); XP-era
     * and Windows 7 Wi-Fi miniports import _aulldvrm and _chkstk.
     * hmath.asm, tested by qa/hmath_test.c on the MSVC build host. */
    { "_alldvrm", (PVOID)whAlldvrm },
    { "_aulldvrm", (PVOID)whAulldvrm },
    { "_chkstk", (PVOID)whChkstk },
    { "memset", (PVOID)crtMemset },
    { "memcpy", (PVOID)crtMemcpy },
    { NULL, NULL }
};

/* The second stage's services come first: where both stages give a name,
 * a hosted image takes the second stage's (its IRQL, its I/O manager). */
static const WK_EXPORT *const stage2Exports[] = {
    WkSchedExports, WkObjectExports, WkIoExports, WkMemoryExports, WkImageSectionExports, WkPciExports,
    WkDmaExports, WkRegistryExports, WkInterruptExports, WkPnpExports, WkWdmExports, WkFileExports, WkSyncExports,
    WkSehExports, (const WK_EXPORT *)WkSvcExports, (const WK_EXPORT *)WkRtlExports, (const WK_EXPORT *)WkSdExports,
    (const WK_EXPORT *)WkExtExports, NULL
};

#include "vxd_crashdma.h"
PVOID NTAPI WkVxdMapTrackedVideo(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
VOID NTAPI WkVxdUnmapIoSpace(PVOID, SIZE_T);
#include "wdxp9x.h"
#include "wdxp9xapi.h"
#include "wdxp9xversion.h"
#include "wkseh.h"
#include "wkseh_disp.h"
#include "vxd_xpaccess.h"

ULONG WK_CDECL WkVmmTestDebugInstalled(VOID);

static BOOLEAN vmmDebuggerEnabled, vmmDebuggerSampled;
static unsigned short vmm95Csd[WK_9X_CSD_CAPACITY];
static ULONG vmm95Version;          /* minor in the high word and build in the low word */

static long WK_CDECL vmmVersionOpen(unsigned long root, const char *path, unsigned long *key)
{
    WK_HKEY handle;
    LONG status = WkPlatRegOpenKey((WK_HKEY)root, path, &handle);
    if (!status) *key = (unsigned long)handle;
    return status;
}

static long WK_CDECL vmmVersionRead(unsigned long key, const char *name, unsigned long *reserved,
                           unsigned long *type, void *data, unsigned long *bytes)
{
    (void)reserved;
    return WkPlatRegQueryValue((WK_HKEY)key, name, type, data, bytes);
}

static long WK_CDECL vmmVersionClose(unsigned long key)
{
    return WkPlatRegCloseKey((WK_HKEY)key);
}

static BOOLEAN NTAPI vmmPsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    return Wk9xGetVersion(vmm95Version >> 16, vmm95Version & 0xffff, major, minor, build, csd);
}

/* Record 0064 supplies resource reporting in both binding modes. */
static const WK_EXPORT *const resourceExports[] = { WkResExports, NULL };
static const WK_EXPORT *const rangeExports[] = { (const WK_EXPORT *)WkRangeExports, NULL };
NTSTATUS NTAPI WkQueryDeviceDescription(INTERFACE_TYPE *, PULONG, PCONFIGURATION_TYPE,
    PULONG, PCONFIGURATION_TYPE, PULONG, PIO_QUERY_DEVICE_ROUTINE, PVOID);
NTSTATUS NTAPI WkAssignSlotResources(PUNICODE_STRING, PUNICODE_STRING, PDRIVER_OBJECT,
    PDEVICE_OBJECT, INTERFACE_TYPE, ULONG, ULONG, PCM_RESOURCE_LIST *);
static const WK_EXPORT *const controllerExports[] = { WkControllerExports, NULL };
static const WK_EXPORT *const beepExports[] = { WkBeepExports, NULL };

/* ntpnp.sys: the module name under which Windows 95's NTKERN.VXD of the USB
 * supplement registers its Plug and Play calls, imported by that supplement's
 * USBD.SYS (IoInvalidateDeviceRelations, IoOpenDeviceRegistryKey), so that
 * file links when it is the usbd.sys found (design record 0024, question 145):
 * answered by the kernel's names. */
static PVOID ntpnpLookup(const char *name)
{
    return WkLoaderLookup("ntoskrnl.exe", name);
}

/* Modules other than the kernel and the HAL that this backend supplies, each
 * resolved by its own lookup (wdmmodhook.h). The kernel and the HAL are never
 * in it: they are looked up below. Any other module is a library
 * (vxd_modlib.h). */
static PVOID ndisLookup(const char *name);
static PVOID ndis6Lookup(const char *name);

static const WK_MODULE_HOOK loaderModules[] = {
    { "ntpnp.sys", (WK_MODULE_LOOKUP)ntpnpLookup },
    { "ndis.sys", (WK_MODULE_LOOKUP)ndisLookup },
    { "wkndis6.sys", (WK_MODULE_LOOKUP)ndis6Lookup },
    { NULL, NULL }
};

static BOOLEAN NTAPI vmmIsNtAsSystem(VOID) { return FALSE; }

static WK_XP_CONDITIONS NTAPI vmmSetConditionMask(WK_XP_CONDITIONS mask, ULONG type, UCHAR condition)
{
    return WkXpSetCondition(mask, type, condition);
}

PVOID Wk600LookupBase(const char *name)
{
    return WkLoaderLookup("ntoskrnl.exe", name);
}

ULONG NTAPI WkRtlFindNextForwardRunClear(PRTL_BITMAP, ULONG, PULONG);

static ULONG NTAPI firstRunClear95(PRTL_BITMAP map, ULONG *start)
{
    return WkRtlFindNextForwardRunClear(map, 0, start);
}

/* VMM.H separates the private, shared and system arenas. The NT
 * 64 KiB probe gap ends at the top of the VMM private arena. */
static PVOID win95AddressLimit(const char *name)
{
    static PVOID const highestUser = (PVOID)0x7ffeffffUL;
    static const ULONG userProbe = 0x7fff0000UL;
    static PVOID const systemStart = (PVOID)0xc0000000UL;
    if (same(name, "MmHighestUserAddress")) return (PVOID)&highestUser;
    if (same(name, "MmUserProbeAddress")) return (PVOID)&userProbe;
    if (same(name, "MmSystemRangeStart")) return (PVOID)&systemStart;
    return NULL;
}

/* Refuse incomplete implementations before the shared tables can bind
 * them. The ordinary import path records the unresolved name (0094). The
 * section lock routines are not here: hosted images are always resident,
 * so the shared table's handle-returning no-ops keep their contract. */
static BOOLEAN win95RefusedImport(const char *name)
{
    static const char *const refused[] = {
        "RtlAssert", "RtlWalkFrameChain", "RtlVolumeDeviceToDosName",
        "MmAllocateNonCachedMemory", "MmFreeNonCachedMemory",
        "MmPageEntireDriver", "MmResetDriverPaging",
        "MmMapVideoDisplay", "MmUnmapVideoDisplay", "MmMapUserAddressesToPage",
        "MmMapViewInSessionSpace", "MmUnmapViewInSessionSpace",
        "MmMapViewInSystemSpace", "MmUnmapViewInSystemSpace",
        "MmSecureVirtualMemory", "MmUnsecureVirtualMemory",
        "KeRegisterBugCheckReasonCallback", "KeDeregisterBugCheckReasonCallback"
    };
    ULONG i;
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i)
        if (same(name, refused[i])) return TRUE;
    return FALSE;
}

PVOID WkLoaderLookup(const char *module, const char *name)
{
    const EXPORT *e;
    if (!same(module, "ntoskrnl.exe") && !same(module, "hal.dll")) {
        const WK_MODULE_HOOK *hook = WK_MODULE_HOOKS(loaderModules) ? WkModuleHookFind(loaderModules, module, same) : NULL;
        return hook ? hook->Lookup(name) : NULL;
    }
    if (WkXpDataSize(name, same)) {
        if (same(name, "KeNumberProcessors")) return (PVOID)&WkVxdNumberProcessors;
        /* Record 0084, section 3.3: the KMDF step's data cell, which
         * wdf01000.sys imports; the XP data guard would otherwise refuse it. */
        if (kmdfEnabled && !same(module, "hal.dll") && same(name, "KdDebuggerEnabled"))
            return (PVOID)&WkKmdfDebuggerEnabled;
        if (WkPlat31IsWindows95() && same(module, "ntoskrnl.exe")) {
            PVOID limit = win95AddressLimit(name);
            if (limit) return limit;
            if (same(name, "KdDebuggerEnabled")) {
                /* VMM exposes debugger installation, with no independent
                 * enable bit or change notification for this imported cell. */
                if (!vmmDebuggerSampled) {
                    vmmDebuggerEnabled = (BOOLEAN)WkVmmTestDebugInstalled();
                    vmmDebuggerSampled = TRUE;
                }
                return &vmmDebuggerEnabled;
            }
        }
        return NULL;
    }
    {
        BOOLEAN halModule = (BOOLEAN)same(module, "hal.dll");
        BOOLEAN optedIn = WkPlat31WdmOptedIn() != 0 || kmdfEnabled;
        PVOID a;
        if (kmdfEnabled && !halModule) {
            if (same(name, "ZwLoadDriver")) return (PVOID)kmdfLoadDriver;
            if (same(name, "ZwUnloadDriver")) return (PVOID)kmdfUnloadDriver;
            if (same(name, "RtlCaptureStackBackTrace")) return (PVOID)WkVxd95CaptureStackBackTrace;
            a = WkKmdfLookup(TRUE, name, same);
            if (a) return a;
        }
        /* An explicit profile reports the selected NT version. Below it,
         * Windows 95 can answer from its own validated version facts. */
        a = WkLoaderLookupVersions(Wk600VersionExports, halModule, optedIn, name);
        if (a) return a;
        if (halModule && same(name, "HalAllocateCrashDumpRegisters"))
            return WkPlat31IsWindows95() && optedIn && WkDmaCrashReady() ?
                (PVOID)WkHalAllocateCrashDumpRegisters : NULL;
        /* Windows 95 names this backend implements in full: they answer
         * before the refusals of incomplete implementations below. */
        if (WkPlat31IsWindows95() && !halModule) {
            static const WK_EXPORT *const sectionExports[] = { WkSectionExports, NULL };
            a = WkLoaderLookupTables(sectionExports, FALSE, name);
            if (a) return a;
            if (same(name, "MmMapVideoDisplay")) return (PVOID)WkVxdMapTrackedVideo;
            if (same(name, "MmUnmapVideoDisplay")) return (PVOID)WkVxdUnmapIoSpace;
            if (optedIn && same(name, "RtlWalkFrameChain") && WkSehNarrowed())
                return (PVOID)WkVxdXpWalkFrameChain;
            if (same(name, "PsGetVersion")) {
                unsigned minor;
                if (!vmm95Version) {
                    ULONG build = Wk9xQueryVersionAndCsd(vmmVersionOpen, vmmVersionRead,
                                                          vmmVersionClose, &minor, vmm95Csd);
                    if (build > 0xffff || !((minor == 0 && build >= 950) ||
                                            (minor == 3 && build >= 1212)))
                        return NULL;
                    vmm95Version = ((ULONG)minor << 16) | build;
                }
                return (PVOID)vmmPsGetVersion;
            }
        }
        /* The per-thread hard-error state is Windows 95's (record 0090,
         * section 3.9); Windows 3.x and the HAL do not answer it. */
        if ((!WkPlat31IsWindows95() || halModule) &&
            (same(name, "IoGetDeviceToVerify") || same(name, "IoSetThreadHardErrorMode")))
            return NULL;
        if (WkPlat31IsWindows95()) {
            if (win95RefusedImport(name)) return NULL;
            if (same(name, "KeGetRecommendedSharedDataAlignment"))
                return !halModule ? (PVOID)WkVxd95SharedAlignment : NULL;
            if (same(name, "ExUuidCreate")) return !halModule ? (PVOID)WkVxd95UuidCreate : NULL;
            if (WkVxd95ExecutiveOverride(name, &a))
                return !halModule && (optedIn || WkVxd95ExecutiveDefault(name)) ? a : NULL;
            if (same(name, "KeStallExecutionProcessor")) return (PVOID)win95StallExecutionProcessor;
            /* Record 0123: a Windows 7 name of the 6.00 level. */
            if (same(name, "RtlRandomEx"))
                return !halModule && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600 ? (PVOID)WkVxd95RandomEx : NULL;
            if (same(name, "MmBadPointer") || same(name, "IoUnregisterPlugPlayNotificationEx") ||
                same(name, "ObDereferenceObjectDeferDelete")) {
                if (halModule || WkPlat31WdmLevel() != WK_WDM_IMPLEMENTED_600) return NULL;
                if (same(name, "MmBadPointer")) return WkVxd95BadPointerAddress();
                if (same(name, "IoUnregisterPlugPlayNotificationEx"))
                    return (PVOID)WkVxdUnregisterPlugPlayNotificationEx;
                return (PVOID)WkVxdDereferenceObjectDeferDelete;
            }
            if (same(name, "ExRaiseStatus")) return WkVxdXpRaiseLookup(name, same);
            if (same(name, "RtlGetCallersAddress"))
                return !halModule ? (PVOID)WkVxd95GetCallersAddress : NULL;
            if (same(name, "RtlPrefetchMemoryNonTemporal")) return !halModule ? WkVxd95Prefetch() : NULL;
            if (WkVxd95AnsiOverride(name, same, &a)) return !halModule ? a : NULL;
            a = WkRtl95UnicodeLookup(name, optedIn);
            if (a) return !halModule ? a : NULL;
            if (same(name, "RtlGetVersion") || same(name, "RtlVerifyVersionInfo"))
                return !halModule ? WkVxd95VersionLookup(name, same) : NULL;
            if (same(name, "RtlFindFirstRunClear"))
                return !halModule ? (PVOID)firstRunClear95 : NULL;
            if (!halModule && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600)
                a = WkLoaderLookupTables(rangeExports, FALSE, name);
            else
                a = WkVxd95RangeLookup(name, same);
            if (a) return !halModule ? a : NULL;
            if (same(name, "RtlExtendedLargeIntegerDivide") || same(name, "RtlLargeIntegerDivide"))
                return !halModule ? WkVxd95DivideLookup(name, same) : NULL;
            if (same(name, "KeSaveFloatingPointState") || same(name, "KeRestoreFloatingPointState"))
                return NULL;            /* VMCPD ownership is not integrated (record 0094). */
        }
        if (WkPlat31IsWindows95() && !halModule) {
            if (same(name, "MmIsThisAnNtAsSystem")) return (PVOID)vmmIsNtAsSystem;
            if (same(name, "VerSetConditionMask")) return (PVOID)vmmSetConditionMask;
        }
        if (same(name, "ExfInterlockedCompareExchange64"))
            return WkPlat31IsWindows95() && !halModule ? WkVxdXpCompareExchange64() : NULL;
        a = WkVxdXpLockLookup(halModule, name, same);
        if (a) return a;
        a = WkVxdXpDpcLookup(halModule, optedIn, name, same);
        if (a) return a;
        a = WkLoaderLookupTables(resourceExports, FALSE, name);
        if (a) return a;
        a = WkVxdXpMemoryLookup(halModule, optedIn, name);
        if (a) return a;
        a = WkLoaderLookupWdm(stage2Exports, Wk600Exports, halModule,
            optedIn, WkPlat31WdmLevel(), name);
        if (a) return a;
        if (WkPlat31IsWindows95()) {
            a = WkLoaderLookupTables(halModule ? beepExports : controllerExports, FALSE, name);
            if (a) return a;
        }
        if (WkPlat31IsWindows95() && !halModule && optedIn && same(name, "IoQueryDeviceDescription"))
            return (PVOID)WkQueryDeviceDescription;
        if (WkPlat31IsWindows95() && halModule && optedIn && same(name, "HalAssignSlotResources"))
            return (PVOID)WkAssignSlotResources;
        if (WkPlat31VmmVersion() >= 0x0400 && !halModule && optedIn && WkSehNarrowed()) {
            static const WK_EXPORT *const access[] = { ownedAccessExports, NULL };
            a = WkLoaderLookupTables(access, FALSE, name);
            if (a) return a;
        }
#ifdef WK_XP_PRIVATE_TIMERS
        if (WkPlat31VmmVersion() >= 0x0400 && !halModule && optedIn) {
            static const WK_EXPORT *const privateTimers[] = { WkPrivateTimerExports, NULL };
            a = WkLoaderLookupTables(privateTimers, FALSE, name);
            if (a) return a;
        }
#endif
        if (WkPlat31VmmVersion() >= 0x0400 && !halModule) {
            if (optedIn && same(name, "RtlWalkFrameChain") && WkSehNarrowed())
                return (PVOID)WkVxdXpWalkFrameChain;
            if (same(name, "RtlGetCallersAddress")) return (PVOID)WkVxdXpCallersAddress;
        }
        if (WkPlat31IsWindows95() && !halModule) {
            a = WkRtlXpApproximateLookup(name, optedIn);
            if (a) return a;
            if (optedIn) {
                a = WkVxdXpRaiseLookup(name, same);
                if (a) return a;
                if (same(name, "ZwOpenFile")) return WkVxdXpOpenFile();
                a = WkVxdXpDebugLookup(name, same);
                if (a) return a;
            }
            /* The filtered print of record 0108, as DbgPrintEx is bound. */
            if (same(name, "vDbgPrintEx")) return WkVxdXpDebugLookup(name, same);
        }
    }
    for (e = kernelExports; e->Name; ++e) if (same(e->Name, name)) return e->Address;
    return NULL;
}

#else
/* The import-link test supplies the built-in lookup and models file I/O. */
static PVOID ndisLookup(const char *name);
static PVOID ndis6Lookup(const char *name);
static const WK_MODULE_HOOK loaderModules[] = {
    { "ndis.sys", (WK_MODULE_LOOKUP)ndisLookup },
    { NULL, NULL }
};
#endif

/* Whether this backend answers module itself: the kernel, the HAL or a
 * module of loaderModules. */
static int supplied(const char *module)
{
    return same(module, "ntoskrnl.exe") || same(module, "hal.dll") ||
        (WK_MODULE_HOOKS(loaderModules) && WkModuleHookFind(loaderModules, module, same));
}

/* ------------------------------------------------------------ libraries */

/* Design record 0020: the libraries loaded for the images' imports, newest
 * first, kept for the session; and WINWDM's own folder, found once. */
static WK_LIBRARY *libraries;
static char libraryFolder[WK_LIB_PATH_CHARS];
static char driversFolder[WK_LIB_PATH_CHARS], systemFolder[WK_LIB_PATH_CHARS];
static UNICODE_STRING libraryRegistryPath;

typedef struct {
    VOID (*Note)(PVOID context, const char *module, const char *name);
    PVOID Context;
    int CheckOpenError;
} LIBRARY_CONTEXT;

static NTSTATUS mapImage(const char *path, const UCHAR *file, ULONG size, unsigned depth, PUCHAR *base, PULONG pageHandle,
    PULONG mappedSize, PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context);

static void *libAllocate(void *context, unsigned long bytes) { (void)context; return WkPoolAllocate(bytes); }
static void libFree(void *context, unsigned char *bytes) { (void)context; WkPoolFree(bytes); }

static unsigned char *libRead(void *context, const char *path, unsigned long limit, unsigned long *size, int *probe)
{
    LIBRARY_CONTEXT *c = context;
    ULONG error, done = 0;
    ULONG file = WkImageFileOpenStatus(path, c->CheckOpenError ? &error : NULL);
    PUCHAR bytes = NULL;
    if (!file) {
        *probe = c->CheckOpenError && error != WK_ERROR_FILE_NOT_FOUND && error != WK_ERROR_PATH_NOT_FOUND
            ? WK_LIB_OPEN_FAILED : WK_LIB_NOT_FOUND;
        return NULL;
    }
    *probe = WK_LIB_FOUND;
    *size = WkImageFileSize(file);
    if (*size && *size <= limit) bytes = WkPoolAllocate(*size);
    while (bytes && done < *size) {
        ULONG n = WkImageFileRead(file, done, bytes + done, *size - done > 32768 ? 32768 : *size - done);
        if (!n) break;
        done += n;
    }
    WkImageFileClose(file);
    if (bytes && done != *size) { WkPoolFree(bytes); bytes = NULL; }
    return bytes;
}

typedef struct _WK_MAPPED_IMAGE {
    struct _WK_MAPPED_IMAGE *Next;
    ULONG Handle;
    WK_MODULE_INFORMATION Information;
} WK_MAPPED_IMAGE;

static WK_MAPPED_IMAGE *mappedImages;
static WK_MAPPED_IMAGE **mappedImagesEnd = &mappedImages;
static unsigned int mappedImageCount;

static void recordImage(WK_MAPPED_IMAGE *module)
{
    KIRQL old = WkMaskInterrupts();
    *mappedImagesEnd = module;
    mappedImagesEnd = &module->Next;
    ++mappedImageCount;
    WkRestoreInterrupts(old);
}

static WK_MAPPED_IMAGE *forgetImage(ULONG handle)
{
    WK_MAPPED_IMAGE **link, *module;
    KIRQL old = WkMaskInterrupts();
    for (link = &mappedImages; *link && (*link)->Handle != handle; link = &(*link)->Next) {}
    module = *link;
    if (module) {
        *link = module->Next;
        if (!*link) mappedImagesEnd = link;
        --mappedImageCount;
    }
    WkRestoreInterrupts(old);
    return module;
}

NTSTATUS WkLoaderQueryModules(PVOID buffer, ULONG size, PULONG returned)
{
    WK_MODULES *modules = buffer;
    const WK_MAPPED_IMAGE *module;
    unsigned long length, capacity = WkModuleInformationCapacity(size);
    unsigned int index = 0;
    KIRQL old = WkMaskInterrupts();
    NTSTATUS status = (NTSTATUS)WkModuleInformationBuffer(modules, size, mappedImageCount, &length);
    for (module = mappedImages; modules && module && index < capacity; module = module->Next, ++index) {
        WK_MODULE_INFORMATION *out = WkModuleInformationAt(modules, index);
        copy(out, &module->Information, sizeof(*out));
        out->LoadOrderIndex = out->InitOrderIndex = (USHORT)index;
    }
    WkRestoreInterrupts(old);
    if (returned) *returned = (ULONG)length;
    return status;
}

/* An image's pages given back: its range of record 0007, step 7, taken
 * back first. */
BOOLEAN WkSehUncover(ULONG handle);
BOOLEAN WkSehCover(ULONG start, ULONG bytes, ULONG handle, const char *name);
VOID WkLoaderReleaseImagePages(ULONG handle)
{
    /* A range the VMM would not give back keeps its pages: a fault there
     * would still come to its handler. */
    if (WkSehUncover(handle)) {
        WK_MAPPED_IMAGE *module = forgetImage(handle);
        WkReturnSystemPages(handle);
        if (module) WkPoolFree(module);
    }
}

static void returnImage(ULONG handle)
{
    if (WkImageSectionsRetire(handle)) return;
    WkLoaderReleaseImagePages(handle);
}

/* Refused by record 0007's check: whole, any structured exceptions; narrowed
 * (step 8), only an image the check cannot look through. */
static int libExceptions(void *context, const unsigned char *bytes, unsigned long size)
{
    unsigned long where;
    int found;
    (void)context;
    found = WkSehScan(bytes, size, &where);
    if (WkSehNarrowed()) return found == WK_SEH_BAD_IMAGE;
    return found != WK_SEH_NONE;
}

static long libMap(void *context, const char *path, const unsigned char *bytes, unsigned long size, unsigned depth,
    unsigned char **base, unsigned long *mappedSize, unsigned long *pages, unsigned long *missing)
{
    LIBRARY_CONTEXT *c = context;
    PVOID entry;
    ULONG imports, handle = 0, mapped = 0, absent = 0;
    PUCHAR image = NULL;
    NTSTATUS status = mapImage(path, bytes, size, depth, &image, &handle, &mapped, &entry, &imports, &absent,
        c->Note, c->Context);
    /* Narrowed (record 0007, step 8): a library is linked only once its own
     * range is installed, as an image is run. */
    if (NT_SUCCESS(status) && WkSehNarrowed() && !WkSehIsCovered(handle)) {
        returnImage(handle);
        image = NULL;
        handle = mapped = 0;
        status = STATUS_NOT_SUPPORTED;
    }
    *base = image;
    *mappedSize = mapped;
    *pages = handle;
    *missing = absent;
    return status;
}

static void libUnmap(void *context, unsigned long pages) { (void)context; returnImage(pages); }

#ifdef WK_LOADER_HOST_TEST
/* The host test runs no image's code: it is given the library whose
 * DllInitialize would run here, and answers for it. */
long WkLoaderTestInitialize(const WK_LIBRARY *library, void *routine);
#endif

/* The host's own key in the form stage 2 gives a driver whose devnode has no
 * software key: relative to HKEY_LOCAL_MACHINE, no \Registry prefix (record
 * 0004, section 3.15, R1; record 0020, section 3.5). */
static long libInitialize(void *context, const WK_LIBRARY *library, void *routine)
{
    (void)context;
#ifdef WK_LOADER_HOST_TEST
    if (library) return WkLoaderTestInitialize(library, routine);
#endif
    if (!libraryRegistryPath.Buffer)
        RtlInitUnicodeString(&libraryRegistryPath, L"System\\CurrentControlSet\\Services\\WinWdm");
    return WkLibInitialize(library, (DLL_INITIALIZE)routine, &libraryRegistryPath, WkLibExport);
}

static const char *logBasename(const char *path)
{
    const char *name = path;
    for (; *path; ++path)
        if (*path == '\\' || *path == '/' || *path == ':') name = path + 1;
    return name;
}

static void libLog(void *context, const char *library, const char *what)
{
    const char *detail = what;
    (void)context;
    WkPlatDebug("WINWDM loader: library ");
    WkPlatDebugPair(library, logBasename(library));
    WkPlatDebug(" ");
    WkPlatDebugPair(what, WkLibPrefix(&detail, "read from ") ? "file read" : what);
    WkPlatDebug("\r\n");
}

#ifndef WK_LOADER_HOST_TEST
static long libStartDriver(const WK_LIBRARY *library, void *entry, int *started)
{
    static UNICODE_STRING loaderKey, frameworkKey;
    PUNICODE_STRING key;
    PDRIVER_OBJECT driver;
    /* The own pair's objects and services are the kit's own (record 0101,
     * section 9), and the library's path is the full form, which the own
     * loader takes as the identity of the service it loaded (wkwdfldr.h). */
    BOOLEAN own = (BOOLEAN)(kmdfRoute == WK_KMDF_ROUTE_OWN);
    if (same(library->Name, WK_KMDF_LOADER)) {
        RtlInitUnicodeString(&loaderKey, own ? L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WkWdfLdr"
                                             : L"System\\CurrentControlSet\\Services\\WdfLdr");
        key = &loaderKey;
        driver = WkIoCreateDriver(own ? L"\\Driver\\WkWdfLdr" : L"\\Driver\\WdfLdr");
    } else {
        RtlInitUnicodeString(&frameworkKey, own ? L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WkWdf01000"
                                                : L"System\\CurrentControlSet\\Services\\Wdf01000");
        key = &frameworkKey;
        driver = WkIoCreateDriver(own ? L"\\Driver\\WkWdf01000" : L"\\Driver\\Wdf01000");
    }
    if (!driver) return STATUS_INSUFFICIENT_RESOURCES;
    driver->DriverStart = library->Base;
    driver->DriverSize = library->Size;
    driver->DriverInit = (PDRIVER_INITIALIZE)entry;
    *started = 1;
    {
        NTSTATUS status = WkXpRunDriverEntry(driver->DriverInit, driver, key);
        /* As for a hosted driver, retain its objects once its code has run. */
        if (!NT_SUCCESS(status)) WkXpDropReinit(driver);
        return status;
    }
}

/* Record 0123: on the own route each image of the pair is mapped only when
 * the bytes read are the active build's, by size and SHA-256; the bytes
 * checked are the bytes mapped, this loader mapping from its own copy. */
static long libVerify(void *context, const char *name, const unsigned char *bytes, unsigned long size)
{
    (void)context;
    if (kmdfRoute != WK_KMDF_ROUTE_OWN) return 0;
    return WkLibKmdfVerify(&kmdfOwn, name, bytes, size);
}
#endif

static const WK_LIB_CALLS libraryCalls = {
    libAllocate, libRead, libFree, libExceptions, libMap, libUnmap, libInitialize, libLog,
#ifndef WK_LOADER_HOST_TEST
    libStartDriver, libVerify
#else
    NULL, NULL
#endif
};

#ifndef WK_LOADER_HOST_TEST
static void libraryFolders(const char *name, const char *list[WK_LIB_FOLDERS + 1]);
static void noNote(PVOID context, const char *module, const char *name) { (void)context; (void)module; (void)name; }

extern UCHAR WkDescriptor[];            /* vxd.asm: this VxD's descriptor */
#define DDB_REFERENCE_DATA 0x2C          /* VxD_Desc_Block's DDB_Reference_Data */

/* ndis.sys: WKNDIS.SYS, the NDIS 5 miniport host, as a library of its own
 * name (design record 0030, section 3.2); the names it lacks are logged as
 * the importing image's. Once loaded, its WkNdisAnchor is published in the
 * descriptor's reference data, where a translator loaded by NDIS.VXD finds
 * it (section 3.5). */
static PVOID ndisLookup(const char *name)
{
    LIBRARY_CONTEXT c;
    const char *folders[WK_LIB_FOLDERS + 1];
    WK_LIBRARY *library;
    int forwarded;
    c.Note = noNote;
    c.Context = NULL;
    c.CheckOpenError = 0;
    libraryFolders("wkndis.sys", folders);
    library = WkLibLoadFrom(&libraries, "wkndis.sys", folders, 0, WkSchedInThread(), &libraryCalls, &c);
    if (!library) return NULL;
    if (!*(PULONG)(WkDescriptor + DDB_REFERENCE_DATA)) {
        PVOID anchor = WkLibExport(library->Base, library->Size, "WkNdisAnchor", 0, 0, &forwarded);
        PVOID setQuery = WkLibExport(library->Base, library->Size, "WkNdisSetIrqQuery", 0, 0, &forwarded);
        if (setQuery) ((VOID (NTAPI *)(WKN_QUERY_CONTROLLER_IRQS))setQuery)(WkPnpQueryControllerIrqs);
        if (anchor) *(PULONG)(WkDescriptor + DDB_REFERENCE_DATA) = (ULONG)(ULONG_PTR)anchor;
        {
            WK_DIAG_BIND bind = (WK_DIAG_BIND)WkLibExport(library->Base, library->Size,
                "WkNdisBindDiag", 0, 0, &forwarded);
            if (bind) bind(WkGateNdisPublish);
        }
        /* Each device object's deletion asked about and reported to the
         * host (section 3.4f); NULL first, to say this backend reports. The
         * question's hook is set before the report's, which removeDevice
         * tests. */
        {
            PVOID deleted = WkLibExport(library->Base, library->Size, "WkNdisDeviceDeleted", 0, 0, &forwarded);
            PVOID deleting = WkLibExport(library->Base, library->Size, "WkNdisDeviceDeleting", 0, 0, &forwarded);
            if (deleted && deleting && !WkNdisDeviceDeletedHook) {
                ((VOID (NTAPI *)(PVOID))deleted)(NULL);
                WkNdisDeviceDeletingHook = (PVOID (NTAPI *)(PDEVICE_OBJECT))deleting;
                WkNdisDeviceDeletedHook = (VOID (NTAPI *)(PVOID))deleted;
            }
        }
        /* Windows 95's device nodes, one per ready adapter, on which the
         * translator's INF installs (section 3.8; question 266). */
        {
            PVOID nodes = WkLibExport(library->Base, library->Size, "WkNdisNodes", 0, 0, &forwarded);
            if (nodes) ((VOID (NTAPI *)(VOID))nodes)();
        }
    }
    return WkLibExport(library->Base, library->Size, name, 0, 0, &forwarded);
}

typedef VOID (NTAPI *WK_NDIS_ENTRY_RESULT)(PDRIVER_OBJECT, NTSTATUS);
static WK_NDIS_ENTRY_RESULT ndis6EntryResult;

VOID WkNdisEntryResult(PDRIVER_OBJECT object, NTSTATUS status)
{
    if (ndis6EntryResult) ndis6EntryResult(object, status);
}

static PVOID ndis6Lookup(const char *name)
{
    typedef BOOLEAN (NTAPI *BIND_NAMES)(WK6_NAME_LOOKUP);
    typedef PVOID (NTAPI *LOOKUP)(const char *);
    LIBRARY_CONTEXT c;
    const char *folders[WK_LIB_FOLDERS + 1];
    WK_LIBRARY *library;
    BIND_NAMES bind;
    LOOKUP lookup;
    int forwarded;
    c.Note = noNote;
    c.Context = NULL;
    c.CheckOpenError = 0;
    if (WkPlatKind() != WK_PLATFORM_95) return NULL;
    libraryFolders("wkndis6.sys", folders);
    library = WkLibLoadFrom(&libraries, "wkndis6.sys", folders, 0, WkSchedInThread(), &libraryCalls, &c);
    if (!library) return NULL;
    bind = (BIND_NAMES)WkLibExport(library->Base, library->Size, "Wk6BindLowerNames", 0, 0, &forwarded);
    lookup = (LOOKUP)WkLibExport(library->Base, library->Size, "Wk6Lookup", 0, 0, &forwarded);
    if (!bind || !lookup || !bind(ndisLookup)) return NULL;
    ndis6EntryResult = (WK_NDIS_ENTRY_RESULT)
        WkLibExport(library->Base, library->Size, "Wk6HostedEntryResult", 0, 0, &forwarded);
    return lookup(name);
}

#endif

/* WINWDM's own folder (record 0020, section 3.3): that of the StaticVxD value
 * of its VxD key, which the installer writes, else the Windows folder's
 * WINWDM. */
static const char *folder(void)
{
    if (!libraryFolder[0]) {
        char value[WK_LIB_PATH_CHARS];
        ULONG type = 0, bytes = sizeof(value) - 1;
        WK_HKEY key;
        int have = 0;
        if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\VxD\\WDMKIT", &key) == WK_ERROR_SUCCESS) {
            have = WkPlatRegQueryValue(key, "StaticVxD", &type, value, &bytes) == WK_ERROR_SUCCESS && type == 1 && bytes < sizeof(value);
            WkPlatRegCloseKey(key);
        }
        if (have) value[bytes] = 0;
        if (!WkLibFolder(libraryFolder, sizeof(libraryFolder), have ? value : NULL, WkPlatWindowsDirectory()))
            libraryFolder[0] = 0;
    }
    return libraryFolder;
}

#ifndef WK_LOADER_HOST_TEST
static char kmdfFolder[WK_LIB_PATH_CHARS];

/* Setup's KMDF Versions\1 registration is the option marker. Merely finding
 * a framework file does not enable the option. */
VOID WkVxdKmdfStart(VOID)
{
    static ULONG deviceType = WK_OBJECT_DEVICE;
    kmdfEnabled = FALSE;
    kmdfRoute = WK_KMDF_ROUTE_OFF;
    if (!WkPlat31IsWindows95()) return;
    /* Record 0123: the route and, on the own route, the active build are
     * read here once and kept for the boot (record 0101, section 9). */
    switch (WkLibKmdfRoute(&kmdfOwn)) {
    case WK_KMDF_ROUTE_OWN:
        if (!WkLibKmdfOwnFolder(kmdfFolder, folder(), kmdfOwn.Build)) {
            WkLibKmdfLog("off: the active build's folder does not fit: ", kmdfOwn.Build);
            return;
        }
        kmdfRoute = WK_KMDF_ROUTE_OWN;
        WkLibKmdfLog("route own, build ", kmdfOwn.Build);
        break;
    case WK_KMDF_ROUTE_MICROSOFT:
        if (!WkLibKmdfFolder(kmdfFolder, folder())) return;
        kmdfRoute = WK_KMDF_ROUTE_MICROSOFT;
        WkLibKmdfLog("route microsoft", 0);
        break;
    default:
        return;
    }
    WkKmdfDebuggerEnabled = WkVmmTestDebugInstalled() != 0;
    WkKmdfDeviceObjectType = &deviceType;
    kmdfEnabled = TRUE;
}

static long kmdfImagePath(void *context, char *path, unsigned long capacity)
{
    ULONG bytes = capacity, type = 0, i;
    WK_HKEY key;
    LONG error;
    (void)context;
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_KMDF_SERVICE, &key);
    if (error != WK_ERROR_SUCCESS)
        return error == WK_ERROR_FILE_NOT_FOUND ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_UNSUCCESSFUL;
    error = WkPlatRegQueryValue(key, "ImagePath", &type, path, &bytes);
    WkPlatRegCloseKey(key);
    if (error == WK_ERROR_FILE_NOT_FOUND) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (error != WK_ERROR_SUCCESS || (type != 1 && type != 2) || !bytes || bytes > capacity)
        return STATUS_NOT_SUPPORTED;
    for (i = 0; i < bytes && path[i]; ++i) ;
    if (i != bytes - 1) return STATUS_NOT_SUPPORTED;
    return STATUS_SUCCESS;
}

static void noteKmdfImport(PVOID context, const char *module, const char *name)
{
    (void)context;
    WkPlatDebug("WINWDM loader: wdf01000.sys missing import ");
    WkPlatDebugPair(module, logBasename(module));
    WkPlatDebug("!");
    WkPlatDebug(name);
    WkPlatDebug("\r\n");
}

static void kmdfTrace(const char *what, ULONG value)
{
    char hex[11] = "0x00000000";
    int i;
    for (i = 9; i >= 2; --i) { hex[i] = "0123456789ABCDEF"[value & 15]; value >>= 4; }
    WkPlatDebug("WINWDM loader: KMDF service ");
    WkPlatDebug(what);
    WkPlatDebug(hex);
    WkPlatDebug("\r\n");
}

static NTSTATUS kmdfDriverService(PUNICODE_STRING service, int unload)
{
    NTSTATUS status;
    char name[sizeof("\\Registry\\Machine\\" WK_KMDF_OWN_SERVICE)];
    unsigned i;
    LIBRARY_CONTEXT context = { noteKmdfImport, NULL, 1 };
    if (!service || !service->Buffer || service->Length % sizeof(WCHAR) ||
        !WkUnicodeToAnsi(service, name, sizeof(name))) return STATUS_NOT_SUPPORTED;
    for (i = 0; name[i]; ++i) ;
    if (i != service->Length / sizeof(WCHAR)) return STATUS_NOT_SUPPORTED;
    kmdfTrace(unload ? "unload called, enabled " : "load called, enabled ", kmdfEnabled);
    status = (NTSTATUS)WkLibKmdfService(&libraries, kmdfEnabled, kmdfRoute == WK_KMDF_ROUTE_OWN, name, kmdfFolder,
        WkIrql == PASSIVE_LEVEL && WkSchedInThread(), unload, kmdfImagePath, &libraryCalls, &context);
    kmdfTrace("returned ", (ULONG)status);
    return status;
}

static NTSTATUS NTAPI kmdfLoadDriver(PUNICODE_STRING service) { return kmdfDriverService(service, 0); }
static NTSTATUS NTAPI kmdfUnloadDriver(PUNICODE_STRING service) { return kmdfDriverService(service, 1); }

static WK_LIBRARY *kmdfImport(const char *module, unsigned depth, LIBRARY_CONTEXT *context)
{
    if (!kmdfEnabled) return NULL;
    if (same(module, WK_KMDF_LOADER)) {
        context->CheckOpenError = 1;
        return WkLibKmdfImage(&libraries, WK_KMDF_LOADER, kmdfFolder, depth,
            WkSchedInThread() && WkIrql == PASSIVE_LEVEL, &libraryCalls, context);
    }
    /* The service image is started only through ZwLoadDriver. */
    return NULL;
}
#endif

/* The folders a library is looked for in, in order (record 0024): the
 * system's SYSTEM32\DRIVERS and SYSTEM, found once, are listed for usbd.sys
 * alone (WkLibFolders). */
static void libraryFolders(const char *name, const char *list[WK_LIB_FOLDERS + 1])
{
    const char *own = folder();
    if (!driversFolder[0] && !WkLibSystemFolder(driversFolder, sizeof(driversFolder), WkPlatWindowsDirectory(), "SYSTEM32\\DRIVERS\\"))
        driversFolder[0] = 0;
    if (!systemFolder[0] && !WkLibSystemFolder(systemFolder, sizeof(systemFolder), WkPlatWindowsDirectory(), "SYSTEM\\"))
        systemFolder[0] = 0;
    (void)WkLibFolders(name, own, driversFolder, systemFolder, list);
}

/* ------------------------------------------------------------- loader */

#ifdef WK_KIT_LOAD                     /* WK_IOCTL_LOAD: test builds only (design record 0029, section 8) */
static void noteMissing(PVOID context, const char *module, const char *name)
{
    WK_LOAD_REPLY *r = context;
    ULONG used = 0, i;
    char line[96];
    ULONG n = 0;
    for (i = 0; module[i] && n < 40; ++i) line[n++] = module[i];
    line[n++] = '!';
    for (i = 0; name[i] && n < 92; ++i) line[n++] = name[i];
    line[n++] = '\n';
    while (used < sizeof(r->MissingNames) && r->MissingNames[used]) ++used;
    if (used + n + 1 < sizeof(r->MissingNames)) { copy(r->MissingNames + used, line, n); r->MissingNames[used + n] = 0; }
}
#endif

/* Map, relocate and link an image; each name not supplied is linked to a
 * stub and reported through note. *entry is the entry point. */
/* Record 0123, section 3.5: the level the next image mapped at depth 0 is
 * told by its own WdmLevel (vxd_pnp.c sets it around WkLoaderMap); 0 for no
 * override. Only that image's import slot of IoIsWdmVersionAvailable takes
 * it: a library it loads (depth above 0) and every run-time lookup
 * (MmGetSystemRoutineAddress) keep the system-wide answer. */
static ULONG imageLevel;
VOID WkLoaderSetImageLevel(ULONG level) { imageLevel = level; }

NTSTATUS WkLoaderMap(const char *path, const UCHAR *file, ULONG size, PUCHAR *base, PULONG pageHandle, PULONG mappedSize,
    PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context)
{
    return mapImage(path, file, size, 0, base, pageHandle, mappedSize, entry, imports, missing, note, context);
}

/* An image WkLoaderMap mapped that is not to be run, given back: its range
 * of record 0007, step 7, first, then its pages. */
VOID WkLoaderUnmap(ULONG pageHandle)
{
    if (pageHandle) returnImage(pageHandle);
}

/* The Route A Realtek image needs 0x969000 bytes of resident pages.
 * Keep the cap page-aligned so checking before rounding bounds both. */
#define WK_LOADER_MAX_IMAGE_BYTES (12UL * 1024 * 1024)

/* depth: how many libraries' links this one is inside. */
static NTSTATUS mapImage(const char *path, const UCHAR *file, ULONG size, unsigned depth, PUCHAR *base, PULONG pageHandle,
    PULONG mappedSize, PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)file;
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_SECTION_HEADER *section;
    PUCHAR image;
    ULONG imageSize, i;
    LONG delta;
    WK_MAPPED_IMAGE *module = NULL;
    ULONG ownLevel = depth ? 0 : imageLevel;
    *imports = *missing = 0;
    if (size < sizeof(*dos) || size < sizeof(*nt) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        (ULONG)dos->e_lfanew > size - sizeof(*nt))
        return STATUS_INVALID_IMAGE_FORMAT;
    nt = (const IMAGE_NT_HEADERS *)(file + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return STATUS_INVALID_IMAGE_FORMAT;
    imageSize = nt->OptionalHeader.SizeOfImage;
    if (!imageSize || imageSize > WK_LOADER_MAX_IMAGE_BYTES || nt->OptionalHeader.SizeOfHeaders > size ||
        nt->OptionalHeader.SizeOfHeaders > imageSize ||
        (ULONG)dos->e_lfanew + sizeof(*nt) > nt->OptionalHeader.SizeOfHeaders)
        return STATUS_INVALID_IMAGE_FORMAT;
    imageSize = (imageSize + 4095UL) & ~4095UL;
    image = WkGetSystemPages(imageSize / 4096, pageHandle);
    if (!image) return STATUS_INSUFFICIENT_RESOURCES;
    zero(image, imageSize);
    copy(image, file, nt->OptionalHeader.SizeOfHeaders);
    section = IMAGE_FIRST_SECTION(nt);
    if ((const UCHAR *)section > file + nt->OptionalHeader.SizeOfHeaders ||
        nt->FileHeader.NumberOfSections >
        (ULONG)(file + nt->OptionalHeader.SizeOfHeaders - (const UCHAR *)section) / sizeof(*section))
        goto bad;
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG raw = section->SizeOfRawData, virt = section->Misc.VirtualSize ? section->Misc.VirtualSize : raw;
        if (section->VirtualAddress > imageSize || virt > imageSize - section->VirtualAddress) goto bad;
        if (raw > virt) raw = virt;
        if (raw && (section->PointerToRawData > size || raw > size - section->PointerToRawData)) goto bad;
        if (raw) copy(image + section->VirtualAddress, file + section->PointerToRawData, raw);
    }
    nt = (const IMAGE_NT_HEADERS *)(image + dos->e_lfanew);
    delta = (LONG)((ULONG_PTR)image - nt->OptionalHeader.ImageBase);
    if (delta) {
        const IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        PUCHAR p, end;
        if (!dir->Size && (nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED)) goto bad;
        if (dir->VirtualAddress > imageSize || dir->Size > imageSize - dir->VirtualAddress) goto bad;
        p = image + dir->VirtualAddress;
        end = p + dir->Size;
        while (p + sizeof(IMAGE_BASE_RELOCATION) <= end) {
            PIMAGE_BASE_RELOCATION block = (PIMAGE_BASE_RELOCATION)p;
            PUSHORT entry = (PUSHORT)(block + 1);
            ULONG count;
            if (block->SizeOfBlock < sizeof(*block) || block->SizeOfBlock > (ULONG)(end - p) ||
                block->VirtualAddress >= imageSize) goto bad;
            count = (block->SizeOfBlock - sizeof(*block)) / 2;
            for (i = 0; i < count; ++i) {
                ULONG type = entry[i] >> 12, offset = block->VirtualAddress + (entry[i] & 0xfff);
                if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
                if (type != IMAGE_REL_BASED_HIGHLOW || offset > imageSize - 4) goto bad;
                *(PLONG)(image + offset) += delta;
            }
            p += block->SizeOfBlock;
        }
    }
    {
        const IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (dir->Size) {
            const IMAGE_IMPORT_DESCRIPTOR *d, *first;
            ULONG descriptors = Wk6ImportSlots(imageSize, dir->VirtualAddress, dir->Size, sizeof(*d));
            ULONG index;
            const char *ndis6Module = NULL;
            if (!descriptors) goto bad;
            first = (const IMAGE_IMPORT_DESCRIPTOR *)(image + dir->VirtualAddress);
            for (index = 0; index < descriptors && first[index].Name; ++index) {
                d = &first[index];
                if (!Wk6ImportString(image, imageSize, d->Name, 0)) goto bad;
                if (same((const char *)image + d->Name, "ndis.sys") &&
                    Wk6ImportsRegistration(image, imageSize, d->OriginalFirstThunk ?
                        d->OriginalFirstThunk : d->FirstThunk)) ndis6Module = (const char *)image + d->Name;
            }
            if (index == descriptors) goto bad;
            if (ndis6Module && !ndis6Lookup("NdisMRegisterMiniportDriver")) {
                ++*missing;
                note(context, ndis6Module, "NdisMRegisterMiniportDriver");
                goto missingNdis6;
            }
            /* Required built-in bindings for data cannot use a code stub.
             * Check them before importing any session-resident libraries. */
            for (d = first; d->Name; ++d) {
                const char *module = (const char *)image + d->Name;
                ULONG lookupRva = d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk;
                PULONG names;
                if (!same(module, "ntoskrnl.exe") && !same(module, "hal.dll")) continue;
                if (!lookupRva || lookupRva >= imageSize) goto bad;
                names = (PULONG)(image + lookupRva);
                for (i = 0; i < (imageSize - lookupRva) / sizeof(ULONG) && names[i]; ++i) {
                    const char *name;
                    if (names[i] & 0x80000000UL) continue;
                    if (!Wk6ImportString(image, imageSize, names[i], 2)) goto bad;
                    name = (const char *)image + names[i] + 2;
                    if (WkXpDataSize(name, same) && !WkLoaderLookup(module, name)) {
                        ++*imports;
                        ++*missing;
                        note(context, module, name);
                        WkReturnSystemPages(*pageHandle);
                        *pageHandle = 0;
                        return STATUS_PROCEDURE_NOT_FOUND;
                    }
                }
            }
        }
        if (!WkImageSectionsAdd(image, imageSize, *pageHandle, IMAGE_FIRST_SECTION(nt),
                                nt->FileHeader.NumberOfSections)) {
            WkReturnSystemPages(*pageHandle);
            *pageHandle = 0;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        if (dir->Size) {
            const IMAGE_IMPORT_DESCRIPTOR *d, *first = (const IMAGE_IMPORT_DESCRIPTOR *)(image + dir->VirtualAddress);
            const char *ndis6Module = NULL;
            for (d = first; d->Name; ++d)
                if (same((const char *)image + d->Name, "ndis.sys") &&
                    Wk6ImportsRegistration(image, imageSize, d->OriginalFirstThunk ?
                        d->OriginalFirstThunk : d->FirstThunk)) ndis6Module = (const char *)image + d->Name;
            for (d = first; d->Name; ++d) {
                const char *module = (const char *)image + d->Name;
                ULONG lookupRva = d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk;
                ULONG slotsRva = d->FirstThunk, thunks;
                ULONG nameCount;
                PULONG names, slots;
                WK_LIBRARY *library = NULL;
                const WK_LIBRARY *usbdSearch = NULL;
                WK6_NAME_LOOKUP ndisUpper = ndis6Module && same(module, "ndis.sys") ? ndis6Lookup : NULL;
                if (!lookupRva || lookupRva >= imageSize || !slotsRva || slotsRva >= imageSize)
                    goto bad;
                thunks = (imageSize - (lookupRva > slotsRva ? lookupRva : slotsRva)) / sizeof(ULONG);
                names = (PULONG)(image + lookupRva);
                slots = (PULONG)(image + slotsRva);
                /* Reject malformed names before opening a dependency. */
                for (nameCount = 0; nameCount < thunks && names[nameCount]; ++nameCount)
                    if (!(names[nameCount] & 0x80000000UL) &&
                        !Wk6ImportString(image, imageSize, names[nameCount], 2)) goto bad;
                if (nameCount == thunks) goto bad;
                if (!supplied(module)) {
                    LIBRARY_CONTEXT c;
                    const char *folders[WK_LIB_FOLDERS + 1];
                    c.Note = note;
                    c.Context = context;
                    c.CheckOpenError = same(module, "usbd.sys") && WkPlat31IsWindows95();
#ifndef WK_LOADER_HOST_TEST
                    if (same(module, WK_KMDF_LOADER) || same(module, WK_KMDF_LIBRARY))
                        library = kmdfImport(module, depth, &c);
                    else
#endif
                    {
                        /* An aliased import opens its rdc-prefixed stand-in
                         * first, then the import name (wkalias.h). Either
                         * name of the pair already held (ready, loading or
                         * refused) answers both, so the pair never has two
                         * providers and a later import keeps the file chosen. */
                        const char *file = WkLibFileFor(module);
                        const char *held = WkLibAliasHeld(libraries, module);
                        if (held) {
                            libraryFolders(held, folders);
                            library = WkLibLoadFrom(&libraries, held, folders, depth, WkSchedInThread(), &libraryCalls, &c);
                        } else {
                            /* The pair's opens read their status: only no
                             * such file or folder passes from the stand-in to
                             * the import name; a file there that cannot be
                             * opened (a sharing violation) is refused, not
                             * passed over (question 143's rule). Windows 3.x's
                             * open tells no status, so there every failure
                             * refuses. */
                            int checkOpen = c.CheckOpenError;
                            if (WkAliasPartner(module)) c.CheckOpenError = 1;
                            libraryFolders(file, folders);
                            library = WkLibLoadFrom(&libraries, file, folders, depth, WkSchedInThread(), &libraryCalls, &c);
                            if (!library && file != module && WkLibAliasAbsent(libraries, file)) {
                                libraryFolders(module, folders);
                                library = WkLibLoadFrom(&libraries, module, folders, depth, WkSchedInThread(), &libraryCalls, &c);
                            }
                            c.CheckOpenError = checkOpen;
                        }
                    }
                    if (!library && same(module, "usbd.sys") && WkSchedInThread())
                        usbdSearch = WkLibFind(libraries, module);
                }
                for (i = 0; i < nameCount; ++i) {
                    PVOID address;
                    int forwarded = 0;
                    ++*imports;
                    if (names[i] & 0x80000000UL) {
                        /* By ordinal: a library's alone, from its export table. */
                        address = library ? WkLibExport(library->Base, library->Size, NULL,
                            (unsigned)(names[i] & 0xffff), 1, &forwarded) : NULL;
                        if (!address) {
                            ++*missing;
                            note(context, module, forwarded ? "#ordinal (forwarded)" : "#ordinal");
                            if (ndisUpper) goto missingNdis6;
                            address = (PVOID)notImplemented;
                        }
                        slots[i] = (ULONG)(ULONG_PTR)address;
                        continue;
                    }
                    {
                        const char *name;
                        if (!Wk6ImportString(image, imageSize, names[i], 2)) goto bad;
                        name = (const char *)image + names[i] + 2;
                        if (library)
                            address = WkLibExport(library->Base, library->Size, name, 0, 0, &forwarded);
                        else if (usbdSearch)
                            address = WkLoaderLookupUsbd(usbdSearch, name);
                        else if (ndisUpper)
                            address = Wk6LookupForImage(ndisUpper, ndisLookup, name);
                        else if (ownLevel && same(module, "ntoskrnl.exe") &&
                                 same(name, "IoIsWdmVersionAvailable") &&
                                 (address = WkIoWdmVersionRoutine(ownLevel)) != NULL)
                            ;
                        else
                            address = WkLoaderLookup(module, name);
                    }
                    if (!address) {
                        ++*missing;
                        note(context, module, (const char *)image + names[i] + 2);
                        if (ndisUpper) goto missingNdis6;
                        address = (PVOID)notImplemented;
                    }
                    slots[i] = (ULONG)(ULONG_PTR)address;
                }
            }
        }
    }
    if (WkPlat31IsWindows95()) {
        module = WkPoolAllocate(sizeof(*module));
        if (!module) {
            returnImage(*pageHandle);
            *pageHandle = 0;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        module->Handle = *pageHandle;
        WkModuleInformationEntry(&module->Information, (ULONG)(ULONG_PTR)image, imageSize, 0, path);
    }
    *mappedSize = imageSize;
    *entry = image + nt->OptionalHeader.AddressOfEntryPoint;
    *base = image;
    /* Its faults given to the chain (record 0007, section 4, step 7); a
     * refusal is logged there. */
    (void)WkSehCover((ULONG)(ULONG_PTR)image, imageSize, *pageHandle, "a hosted image");
    if (module) recordImage(module);
    return STATUS_SUCCESS;
    /* Both exits can follow WkImageSectionsAdd: its record goes with the
     * pages. */
missingNdis6:
    returnImage(*pageHandle);
    *pageHandle = 0;
    return STATUS_PROCEDURE_NOT_FOUND;
bad:
    returnImage(*pageHandle);
    return STATUS_INVALID_IMAGE_FORMAT;
}

#ifdef WK_KIT_LOAD                     /* WK_IOCTL_LOAD: test builds only (design record 0029, section 8) */
static NTSTATUS NTAPI captureStatus(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)context;
    (void)irp;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* One synchronous request to the top of the driver's first device stack. */
static NTSTATUS request(PDEVICE_OBJECT device, UCHAR major, ULONG code, PULONG buffer, ULONG *information)
{
    PDEVICE_OBJECT top = IoGetAttachedDevice(device);
    PIRP irp = IoAllocateIrp(top->StackSize, FALSE);
    PIO_STACK_LOCATION s;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = major;
    if (major == IRP_MJ_DEVICE_CONTROL) {
        s->Parameters.DeviceIoControl.IoControlCode = code;
        s->Parameters.DeviceIoControl.InputBufferLength = sizeof(ULONG);
        s->Parameters.DeviceIoControl.OutputBufferLength = sizeof(ULONG);
        irp->Flags = IRP_BUFFERED_IO;
        irp->AssociatedIrp.SystemBuffer = buffer;
    }
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IoSetCompletionRoutine(irp, captureStatus, NULL, TRUE, TRUE, TRUE);
    status = IoCallDriver(top, irp);
    /* The first stage has no waiting path for drivers that pend requests. */
    if (status != STATUS_PENDING) status = irp->IoStatus.Status;
    if (information) *information = (ULONG)irp->IoStatus.Information;
    IoFreeIrp(irp);
    return status;
}

typedef NTSTATUS (NTAPI *ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);

/* DIOCParams of a W32_DEVICEIOCONTROL call: the buffers are the caller's
 * linear addresses, valid in the current memory context. */
typedef struct {
    ULONG Internal1, VMHandle, Internal2, Code;
    PVOID In; ULONG InBytes; PVOID Out; ULONG OutBytes; PULONG Returned;
} DIOC_PARAMS;

int WK_CDECL WkVxdLoad(DIOC_PARAMS *p)
{
    WK_LOAD_REQUEST *q = p->In;
    WK_LOAD_REPLY *r;
    PUCHAR image = NULL;
    ULONG handle = 0, i;
    struct { DRIVER_OBJECT Object; DRIVER_EXTENSION Extension; } *driver = NULL;
    if (!q || p->InBytes < sizeof(*q) || q->ImageBytes > p->InBytes - sizeof(*q) || !p->Out || p->OutBytes < sizeof(*r))
        return 0;
    r = WkResidentAllocate(sizeof(*r));
    if (!r) return 0;
    zero(r, sizeof(*r));
    r->EntryStatus = r->CreateStatus = r->ControlStatus = r->CloseStatus = STATUS_PENDING;
    {
        PVOID entry;
        /* The test IOCTL supplies bytes with no source path. */
        r->Status = WkLoaderMap("", (const UCHAR *)(q + 1), q->ImageBytes, &image, &handle, &r->ImageSize,
            &entry, &r->Imports, &r->Missing, noteMissing, r);
    }
    {
        unsigned long where;
        int exceptions = WkSehScan((const UCHAR *)(q + 1), q->ImageBytes, &where);
        /* Reported with the missing names, so that only WK_LOAD_RUN runs it. */
        if (NT_SUCCESS(r->Status) && exceptions != WK_SEH_NONE) {
            ++r->Missing;
            noteMissing(r, "fs", "structured exceptions");
        }
    }
    debugText(NT_SUCCESS(r->Status) ? "WINWDM loader: image mapped\r\n" : "WINWDM loader: image rejected\r\n");
    if (NT_SUCCESS(r->Status) && (!r->Missing || (q->Flags & WK_LOAD_RUN))) {
        const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(image + ((PIMAGE_DOS_HEADER)image)->e_lfanew);
        UNICODE_STRING path;
        driver = WkResidentAllocate(sizeof(*driver));
        if (!driver) r->Status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            zero(driver, sizeof(*driver));
            driver->Object.Type = IO_TYPE_DRIVER;
            driver->Object.Size = sizeof(driver->Object);
            driver->Object.DriverStart = image;
            driver->Object.DriverSize = r->ImageSize;
            driver->Object.DriverExtension = &driver->Extension;
            driver->Extension.DriverObject = &driver->Object;
            RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WinWdmLoad");
            r->EntryStatus = WkXpRunTestEntry((ENTRY)(image + nt->OptionalHeader.AddressOfEntryPoint),
                &driver->Object, &path);
            WkNdisEntryResult(&driver->Object, r->EntryStatus);
            debugText(NT_SUCCESS(r->EntryStatus) ? "WINWDM loader: DriverEntry succeeded\r\n" : "WINWDM loader: DriverEntry failed\r\n");
        }
    }
    if (driver && NT_SUCCESS(r->EntryStatus)) {
        PDEVICE_OBJECT d;
        for (d = driver->Object.DeviceObject; d; d = d->NextDevice) ++r->Devices;
        d = driver->Object.DeviceObject;
        if (d) {
            ULONG buffer = q->Input, info = 0;
            d->Flags &= ~DO_DEVICE_INITIALIZING;
            r->CreateStatus = request(d, IRP_MJ_CREATE, 0, NULL, NULL);
            r->ControlStatus = request(d, IRP_MJ_DEVICE_CONTROL, q->Code, &buffer, &info);
            r->Reply = buffer;
            r->ReplyBytes = info;
            r->CloseStatus = request(d, IRP_MJ_CLOSE, 0, NULL, NULL);
        }
        if (driver->Object.DriverUnload) {
            WkXpDropReinit(&driver->Object);
            driver->Object.DriverUnload(&driver->Object);
            WkResRelease(&driver->Object);
            r->Unloaded = 1;
        }
    }
    /* A driver that kept devices cannot have its image freed. */
    if (image && (!driver || !driver->Object.DeviceObject)) {
        if (driver) WkXpDropReinit(&driver->Object);
        returnImage(handle);
        if (driver) {
            if (!r->Unloaded) WkResRelease(&driver->Object);
            WkResidentFree(driver);
        }
    }
    for (i = 0; i < sizeof(*r); ++i) ((PUCHAR)p->Out)[i] = ((PUCHAR)r)[i];
    if (p->Returned) *p->Returned = sizeof(*r);
    WkResidentFree(r);
    return 1;
}
#endif
