/* PE image loader for kernel-mode drivers that NT's own loader rejects or
 * cannot link (NT 3.1 rejects 32-byte section alignment; NT 3.1 - 4.0 lack
 * many WDM imports). The image is mapped into non-paged pool, relocated and
 * linked against the loaded system modules and the host's export tables. */
#ifndef WH_LINK_HOST_TEST
#include "host.h"
#include "hcov2d.h"

#include "hkmdfroute.h"
#include "hmsihlpr.h"
#include "../kernel/wdxpversion.h"

PVOID WhBindWdfLdrPsGetVersion(PVOID address);
NTSTATUS NTAPI WhRtlGetVersion600(WK_XP_VERSION *version);
NTSTATUS NTAPI WhWdfLdrRtlGetVersion(WK_XP_VERSION *version);
NTSTATUS NTAPI WhWdfLdrXpRtlGetVersion(WK_XP_VERSION *version);
NTSTATUS NTAPI WhWdfLdrBasicRtlGetVersion(WK_XP_VERSION *version);
PVOID WhWdfXpVersionFallback(void);
PVOID WhXpVersionFallback(void);
#endif
#include "../kernel/wdxpdata.h"
#include "../include/wkwdfx_image.h"
#include "../include/wkwdfx_ledger.h"
#include "../rt/rtsha256.h"

/* PE section flags (older DDK headers omit them). */
#ifndef IMAGE_SCN_CNT_INITIALIZED_DATA
#define IMAGE_SCN_CNT_INITIALIZED_DATA 0x00000040UL
#endif
#ifndef IMAGE_SCN_MEM_WRITE
#define IMAGE_SCN_MEM_WRITE 0x80000000UL
#endif
#ifndef IMAGE_SCN_MEM_DISCARDABLE
#define IMAGE_SCN_MEM_DISCARDABLE 0x02000000UL
#endif
#ifndef IMAGE_SCN_MEM_EXECUTE
#define IMAGE_SCN_MEM_EXECUTE 0x20000000UL
#endif
#ifndef IMAGE_SCN_MEM_READ
#define IMAGE_SCN_MEM_READ 0x40000000UL
#endif

#ifndef WH_LINK_HOST_TEST
static const WH_EXPORT hcKernelRoutines[] = {
    { "IoAttachDeviceToDeviceStack", (PVOID)WhUsbHcAttach },
    { "IoDetachDevice", (PVOID)WhUsbHcDetach },
    { "IoDeleteDevice", (PVOID)WhUsbHcDelete },
    { NULL, NULL }
};

static PVOID hcKernelRoutine(const char *name)
{
    const WH_EXPORT *entry;
    for (entry = hcKernelRoutines; entry->Name; ++entry)
        if (!WhStrICmp(name, entry->Name)) return entry->Address;
    return NULL;
}

/* A name asked at run time gets the host's run-time answer (the WDM 6.00
 * level lookup of WhResolveHostedRoutine), with the HC rundown routines
 * put in front as for an image import. */
static PVOID hostedRuntimeRoutine(const char *name)
{
    PVOID address = hcKernelRoutine(name);
    return address ? address : WhResolveHostedRoutine(name);
}

static PVOID NTAPI hostedSystemRoutine(PUNICODE_STRING name)
{
    if (!name || !name->Buffer) return NULL;
    return WhMsiHostedLookup(name->Buffer, name->Length, hostedRuntimeRoutine);
}

/* NT 3.1 refuses a level-zero mutex wait. The own loader drops gLock
 * before calls that can re-enter it (record 0101, section 9). A kernel
 * mutex also disables normal kernel APCs while it is held; the event gets
 * that from the critical region the host verified for this kernel
 * (hio120.c), entered before a wait on a recorded event and left on its
 * release or a failed wait (record 0101, amendment for NT 3.1 to 3.51,
 * "NT 3.1's mutex"). The loader initialises one mutex (gLock); the table
 * leaves room and a full one fails the loader's initialisation. */
typedef char WH_LOADER_EVENT_FITS[(sizeof(KEVENT) <= sizeof(KMUTEX)) ? 1 : -1];
typedef VOID (NTAPI *WH_LOADER_REGION)(VOID);
#define WH_LOADER_MUTEXES 4
static PVOID loaderMutexes[WH_LOADER_MUTEXES];
static ULONG loaderMutexCount;
static BOOLEAN loaderMutexOverflow;
static WH_LOADER_REGION loaderEnter, loaderLeave;

static BOOLEAN loaderMutexRecorded(PVOID object)
{
    ULONG i;
    for (i = 0; i < loaderMutexCount; ++i)
        if (loaderMutexes[i] == object) return TRUE;
    return FALSE;
}

/* DllInitialize runs before the loader's exports are published, so no
 * wait reads the table while it grows. */
static VOID NTAPI kmdfLoaderInitializeMutex(PRKMUTEX mutex, ULONG level)
{
    (void)level;
    KeInitializeEvent((PKEVENT)mutex, SynchronizationEvent, TRUE);
    if (loaderMutexRecorded(mutex)) return;
    if (loaderMutexCount < WH_LOADER_MUTEXES) {
        loaderMutexes[loaderMutexCount++] = mutex;
    } else if (!loaderMutexOverflow) {
        loaderMutexOverflow = TRUE;
        WhLog("host: WDFLDR.SYS: more than %u loader mutexes; its initialisation fails\n",
              (ULONG)WH_LOADER_MUTEXES);
    }
}

static NTSTATUS NTAPI kmdfLoaderWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    NTSTATUS status;
    BOOLEAN recorded = loaderMutexRecorded(object);
    if (recorded) loaderEnter();
    status = KeWaitForSingleObject(object, reason, mode, alertable, timeout);
    if (recorded && status != STATUS_SUCCESS) loaderLeave();
    return status;
}

/* The event is set without the Wait form: that form returns at
 * DISPATCH_LEVEL with the dispatcher held, where the region cannot be
 * left. A caller's next wait is then an ordinary one. */
static LONG NTAPI kmdfLoaderReleaseMutex(PRKMUTEX mutex, BOOLEAN wait)
{
    LONG previous;
    (void)wait;
    previous = KeSetEvent((PKEVENT)mutex, IO_NO_INCREMENT, FALSE);
    if (loaderMutexRecorded(mutex)) loaderLeave();
    return previous;
}

/* The verified KMDF library's MmGetSystemRoutineAddress (record 0086,
 * section 5; record 0101, section 9). The framework looks RtlGetVersion up
 * and calls it with no NULL check (globals.cpp, FxLibraryGlobalsCommission),
 * as every Windows it was written for exports it. NT 3.1 to 4.0 do not, and
 * below 6.00 the lookup answers NULL, so the library alone gets the host's
 * version provider by lookup at every level. KeSetTargetProcessorDpc, which
 * the framework also looks up, is answered by kmdfTargetDpcRoutine on NT
 * 3.1 to 4.0 (record 0101, amendment for NT 3.1 to 3.51, "Processors").
 * Every other name as for any hosted image. */
static PVOID kmdfTargetDpcRoutine(void);
static PVOID NTAPI kmdfLibrarySystemRoutine(PUNICODE_STRING name)
{
    static const WCHAR rtlGetVersion[] = L"RtlGetVersion";
    static const WCHAR targetDpc[] = L"KeSetTargetProcessorDpc";
    PVOID address;
    if (WhNtVersion < 0x0500 && name && name->Buffer &&
        name->Length == sizeof(targetDpc) - sizeof(WCHAR) &&
        RtlCompareMemory(name->Buffer, targetDpc, name->Length) == name->Length)
        return kmdfTargetDpcRoutine();
    address = hostedSystemRoutine(name);
    if (!address && WhNtVersion < 0x0500 && name && name->Buffer &&
        name->Length == sizeof(rtlGetVersion) - sizeof(WCHAR) &&
        RtlCompareMemory(name->Buffer, rtlGetVersion, name->Length) == name->Length)
        address = (PVOID)WhRtlGetVersion600;
    return address;
}
#endif

/* Hosted stack mutations must participate in HC rundown. The normal
 * driver host entry points still implement the mutation itself. */
static PVOID hostedImport(const char *dll, const char *name, BOOLEAN usbdTable)
{
#ifndef WH_LINK_HOST_TEST
    if (!WhStrICmp(dll, "ntoskrnl.exe")) {
        PVOID address;
        if (!WhStrICmp(name, "MmGetSystemRoutineAddress")) return (PVOID)hostedSystemRoutine;
        address = hcKernelRoutine(name);
        if (address) return address;
    }
#endif
    return WhResolveImportForLink(dll, name, usbdTable);
}

static int sameDataImport(const char *a, const char *b)
{
    return !WhStrICmp(a, b);
}

#include "hmodules.h"
#include "htree.h"
#include "hpure.h"
#include "h600pure.h"

static WH_MODULE *WhModules;
#ifndef WH_LINK_HOST_TEST
/* The verified NT 3.1 enter (nt31EnterCriticalRegion, the only routine
 * WhNt3RegionOverride(TRUE) gives that is not the approximate no-op) and
 * the kernel's own leave, or FALSE when the kernel has none verified. */
static BOOLEAN kmdfLoaderRegion(void)
{
    PVOID enter = WhNt3RegionOverride(TRUE);
    PVOID leave = WhSystemRoutine("KeLeaveCriticalRegion");
    int mode = WhKmdfLoaderMutexMode(WhNtVersion, TRUE,
        enter != NULL && !WhNt3RegionIsApproximate(), leave != NULL);
    if (mode != WH_KMDF_MUTEX_EVENT) return FALSE;
    loaderEnter = (WH_LOADER_REGION)enter;
    loaderLeave = (WH_LOADER_REGION)leave;
    return TRUE;
}

/* The kernel's export first (NT 3.51 and 4.0); else the host's no-op of
 * hwdmwdf.c only on one processor of a read mask, where every DPC already
 * runs on the processor it would name; else none: on a multiprocessor NT
 * 3.1 or 3.50 no routine would target, the per-processor flush verified or
 * not (the framework stores the answer for an ASSERT only). */
static PVOID kmdfTargetDpcRoutine(void)
{
    PVOID native = WhSystemRoutine("KeSetTargetProcessorDpc");
    switch (Wh600KmdfTargetAnswer(native != NULL, WhActiveProcessorMask(NULL))) {
    case WH600_TARGET_NATIVE: return native;
    case WH600_TARGET_HOST: return WhKmdfImportFallback("ntoskrnl.exe", "KeSetTargetProcessorDpc", TRUE);
    default: return NULL;
    }
}

/* For the host's state at its start (hkmdfroute.c, WhKmdfRoutePublish). */
BOOLEAN WhKmdfOwnLoaderRegionReady(void)
{
    return kmdfLoaderRegion();
}

#include "../include/wkvercap.h"
#include "../include/wk_boot.h"

NTKERNELAPI BOOLEAN NTAPI MmIsAddressValid(PVOID address);
#ifndef IMAGE_REL_BASED_ABSOLUTE
#define IMAGE_REL_BASED_ABSOLUTE 0
#define IMAGE_REL_BASED_HIGH 1
#define IMAGE_REL_BASED_LOW 2
#define IMAGE_REL_BASED_HIGHLOW 3
#define IMAGE_REL_BASED_HIGHADJ 4
#endif

/* x86 SystemModuleInformation layout from the NT 3.51 DDK GDISRVL.LIB
 * type information. The legacy kernel exposes no module query to drivers
 * here, so the snapshot contains only the host's mapped images. */
typedef struct {
    PVOID Section, MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    CHAR FullPathName[256];
} WH_SYSTEM_MODULE;

WK_STATIC_ASSERT(sizeof(WH_SYSTEM_MODULE) == 0x11c);

NTSTATUS NTAPI WhQueryHostedSystemInformation(ULONG type, PVOID buffer, ULONG bytes, PULONG returned)
{
    WH_MODULE *module;
    WH_SYSTEM_MODULE *entry;
    ULONG count = 0, needed;
    PULONG snapshot;
    KIRQL old;
    if (type != 11) return STATUS_NOT_IMPLEMENTED;

    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (module = WhModules; module; module = module->Next)
        if (module->Hosted && !module->Retiring && !module->Loading) ++count;
    KeReleaseSpinLock(&WhGlobalLock, old);
    needed = sizeof(ULONG) + count * sizeof(WH_SYSTEM_MODULE);
    if (returned) *returned = needed;
    if (bytes < needed) return STATUS_INFO_LENGTH_MISMATCH;
    if (!buffer) return STATUS_INVALID_PARAMETER;

    snapshot = WhAlloc(NonPagedPool, needed);
    if (!snapshot) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(snapshot, needed);        /* the count below starts at 0 and unfilled fields read as 0 */
    entry = (WH_SYSTEM_MODULE *)(snapshot + 1);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (module = WhModules; module; module = module->Next) {
        if (!module->Hosted || module->Retiring || module->Loading) continue;
        if (*snapshot < count) {
            entry->ImageBase = module->Base;
            entry->ImageSize = module->Size;
            entry->LoadOrderIndex = (USHORT)*snapshot;
            WhCopy(entry->FullPathName, module->Name, WhStrLen(module->Name) + 1);
            ++entry;
        }
        ++*snapshot;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    needed = sizeof(ULONG) + *snapshot * sizeof(WH_SYSTEM_MODULE);
    if (returned) *returned = needed;
    if (*snapshot <= count) {
        WhCopy(buffer, snapshot, needed);
        WhFree(snapshot);
        return STATUS_SUCCESS;
    }
    WhFree(snapshot);
    return STATUS_INFO_LENGTH_MISMATCH;
}

typedef struct {
    LIST_ENTRY InLoadOrderLinks;
    LIST_ENTRY InMemoryOrderLinks;
    LIST_ENTRY InInitializationOrderLinks;
    PVOID DllBase;
    PVOID EntryPoint;
    ULONG SizeOfImage;
    UNICODE_STRING FullDllName;
    UNICODE_STRING BaseDllName;
} WH_LDR_ENTRY;

BOOLEAN WhReadable(const VOID *p, ULONG bytes)
{
    ULONG_PTR a = (ULONG_PTR)p, end = a + bytes;
    if ((ULONG_PTR)p < 0x80000000UL || end < a) return FALSE;
    for (a &= ~(ULONG_PTR)(PAGE_SIZE - 1); a < end; a += PAGE_SIZE)
        if (!MmIsAddressValid((PVOID)a)) return FALSE;
    return TRUE;
}

static PIMAGE_NT_HEADERS headers(PUCHAR base)
{
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)base;
    PIMAGE_NT_HEADERS nt;
    if (!WhReadable(base, sizeof(*dos)) || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew > 0x1000) return NULL;
    nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
    if (!WhReadable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    return nt;
}

#endif

static void baseName(char *out, PCWSTR name, ULONG chars)
{
    ULONG i, n = 0;
    for (i = 0; i < chars && n + 1 < WH_MAX_NAME; ++i) {
        WCHAR c = name[i];
        if (c == L'\\' || c == L'/' || c == L':') { n = 0; continue; }
        out[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    out[n] = 0;
}

static unsigned linkLevel = WH_LEVEL_HOST, linkWhy, linkNotes;

static WH_MODULE *addModule(const char *name, PUCHAR base, ULONG size, BOOLEAN hosted,
    BOOLEAN loading)
{
    WH_MODULE *m = WhAlloc(NonPagedPool, sizeof(*m)), **tail = &WhModules;
    KIRQL old;
    if (!m) return NULL;
    WhCopy(m->Name, name, WhStrLen(name) + 1);
    m->Base = base;
    m->Size = size;
    m->Hosted = hosted;
    m->Loading = loading;
    if (hosted) {
        m->Allocation = base;
        m->Level = (USHORT)linkLevel;
        m->Why = (UCHAR)linkWhy;
        m->Notes = (UCHAR)linkNotes;
    }
    KeAcquireSpinLock(&WhGlobalLock, &old);
    while (*tail) tail = &(*tail)->Next;
    *tail = m;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return m;
}

static WH_MODULE *findModule(const char *name)
{
    WH_MODULE *m;
    for (m = WhModules; m; m = m->Next) if (!WhStrICmp(m->Name, name)) return m;
    return NULL;
}

/* The base of the host-mapped image holding an address, NULL for an
 * address in no hosted image (MmPageEntireDriver's answer, hkernel.c). */
WH_MODULE *WhHostedModuleLocked(PVOID address)
{
    WH_MODULE *module;
    for (module = WhModules; module; module = module->Next)
        if (module->Hosted && (ULONG_PTR)address - (ULONG_PTR)module->Base < module->Size)
            return module;
    return NULL;
}

PVOID WhHostedImageBase(PVOID address)
{
    KIRQL old;
    WH_MODULE *module;
    PVOID base;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    module = WhHostedModuleLocked(address);
    base = module ? module->Base : NULL;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return base;
}

/* A consumer can retain an export or a forwarded address indefinitely.
 * Looking up a hosted provider pins it before handing out its descriptor. */
WH_MODULE *WhFindModule(const char *name)
{
    KIRQL old;
    WH_MODULE *m;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    m = findModule(name);
    if (m && (m->Retiring || m->Loading)) m = NULL;
    if (m && m->Hosted) m->Pinned = TRUE;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return m;
}

/* The resident provider of an import of dll: its rdc-prefixed stand-in
 * from the shared alias table (kernel/wkalias.h; RDCCNG.SYS for cng.sys,
 * design record 0116), else a module of the import name itself. The links
 * and the forwarders take it, so a provider resident by either name
 * answers both; as WhFindModule, a module loading or retiring is none. */
WH_MODULE *WhFindDependency(const char *dll)
{
    const char *file = WhDependencyFile(dll), *partner = WkAliasPartner(dll);
    WH_MODULE *m = WhFindModule(file);
    if (!m && file != dll) m = WhFindModule(dll);
    if (!m && partner && partner != file) m = WhFindModule(partner);
    return m;
}

/* For an import of dll in an aliased pair (kernel/wkalias.h): the name of
 * the pair's module already held, ready, loading or retiring, the
 * rdc-prefixed file's first, so that both names have one provider, even
 * while its initialization runs, and a later import keeps the file chosen;
 * NULL when neither name is held or dll is in no pair. */
static const char *heldDependency(const char *dll)
{
    const char *partner = WkAliasPartner(dll), *names[2], *held = NULL;
    unsigned i;
    KIRQL old;
    if (!partner) return NULL;
    names[0] = WkAliasFile(dll) ? partner : dll;        /* the rdc-prefixed file */
    names[1] = WkAliasFile(dll) ? dll : partner;        /* the import name */
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (i = 0; i < 2 && !held; ++i) if (findModule(names[i])) held = names[i];
    KeReleaseSpinLock(&WhGlobalLock, old);
    return held;
}

static void unlinkModule(WH_MODULE *module)
{
    WH_MODULE **p;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    module->Retiring = TRUE;
    for (p = &WhModules; *p; p = &(*p)->Next)
        if (*p == module) { *p = module->Next; break; }
    KeReleaseSpinLock(&WhGlobalLock, old);
}

void WhRetireModule(WH_MODULE *module)
{
    unlinkModule(module);
#ifndef WH_LINK_HOST_TEST
    WhCov2ForgetDebugPrint(module);
#endif
    WhFree(module->Allocation);
    WhFree(module);
}

#ifndef WH_LINK_HOST_TEST
BOOLEAN WhHasHostedLibrary(const WCHAR *service)
{
    CHAR name[WH_MAX_NAME];
    WH_MODULE *module;
    ULONG i = 0;
    KIRQL old;
    BOOLEAN hosted;
    while (service[i] && i < WH_MAX_NAME - sizeof(".sys")) {
        if (service[i] > 0x7f) return FALSE;
        name[i] = (CHAR)service[i];
        ++i;
    }
    if (service[i]) return FALSE;
    WhCopy(name + i, ".sys", sizeof(".sys"));
    KeAcquireSpinLock(&WhGlobalLock, &old);
    module = findModule(name);
    hosted = (BOOLEAN)(module && module->Hosted);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return hosted;
}

/* What the loader put in the import slots of a kernel and a HAL routine: an
 * address inside each image. MSVC reads the slot for the address of a routine
 * the DDK declares dllimport, as these two are. */
#if defined(_MSC_VER)
#define importedKernel ((PVOID)IoCreateDevice)
#define importedHal ((PVOID)HalGetBusData)
#else
extern PVOID importedKernel __asm__("__imp__IoCreateDevice@28");
extern PVOID importedHal __asm__("__imp__HalGetBusData@20");
#endif

/* The pages between a resident routine and the header of the same
 * non-paged image are present, so they are read directly; MmIsAddressValid
 * on the HAL's pages crashed NT 3.1 (STOP 0x0A) while the system started. */
static int readResident(void *context, unsigned long address, void *out, unsigned long bytes)
{
    (void)context;
    WhCopy(out, (PVOID)(ULONG_PTR)address, bytes);
    return 1;
}

/* NT 3.1, and any start with no record of its own: walks down from a
 * routine of the module to its image header (WhScanImage). */
static void scanModule(const char *name, PVOID routine)
{
    ULONG size = 0;
    unsigned long base = WhScanImage((unsigned long)(ULONG_PTR)routine, readResident, NULL, &size);
    if (!base) { WhLog("host: %s not found by address scan from %p\n", name, routine); return; }
    addModule(name, (PUCHAR)(ULONG_PTR)base, size, FALSE, FALSE);
    WhLog("host: %s found at %p by address scan\n", name, (PVOID)(ULONG_PTR)base);
}

/* The loaded module list of NT 3.5 - 4.0 starts with the kernel and the HAL. */
static void walkLoaderList(void *context, void *record)
{
    WH_LDR_ENTRY *own = record, *e;
    LIST_ENTRY *link;
    ULONG guard = 0;
    (void)context;
    for (link = own->InLoadOrderLinks.Flink; link && link != &own->InLoadOrderLinks && guard < 512; link = link->Flink, ++guard) {
        char name[WH_MAX_NAME];
        if (!WhReadable(link, sizeof(*link))) break;
        e = CONTAINING_RECORD(link, WH_LDR_ENTRY, InLoadOrderLinks);
        if (!WhReadable(e, sizeof(*e)) || !e->DllBase || !e->BaseDllName.Buffer ||
            !WhReadable(e->BaseDllName.Buffer, e->BaseDllName.Length) || !headers(e->DllBase)) continue;
        baseName(name, e->BaseDllName.Buffer, e->BaseDllName.Length / 2u);
        if (!WhStrICmp(name, "ntkrnlmp.exe") || !WhStrICmp(name, "ntkrnlpa.exe") || !WhStrICmp(name, "ntkrpamp.exe"))
            WhCopy(name, "ntoskrnl.exe", 13);
        if (!WhStrICmp(name, "halmps.dll") || !WhStrICmp(name, "halapic.dll") || !WhStrICmp(name, "halaacpi.dll"))
            WhCopy(name, "hal.dll", 8);
        if (!WhFindModule(name)) addModule(name, e->DllBase, e->SizeOfImage, FALSE, FALSE);
    }
}

static int recordReadable(void *context, void *record)
{
    (void)context;
    return WhReadable(record, sizeof(WH_LDR_ENTRY));
}

static int systemModuleFound(void *context, int hal)
{
    (void)context;
    return WhFindModule(hal ? "hal.dll" : "ntoskrnl.exe") != NULL;
}

/* NT 3.1 keeps a different record behind DriverSection, and a boot start
 * has none yet: the kernel and the HAL from routines this image imports
 * from them. */
static void scanSystemModule(void *context, int hal)
{
    (void)context;
    if (hal) scanModule("hal.dll", (PVOID)importedHal);
    else scanModule("ntoskrnl.exe", (PVOID)importedKernel);
}

NTSTATUS WhFindSystemModules(PDRIVER_OBJECT self)
{
    static const WH_SYSTEM_MODULES_OPS ops = { NULL, recordReadable, walkLoaderList, systemModuleFound, scanSystemModule };
    unsigned how = WhSystemModules(&ops, self->DriverSection);
    if (how & WH_MODS_NO_RECORD)
        WhLog("host: system modules: no loader record of its own (DriverSection %p, DriverStart %p)%s%s\n",
              self->DriverSection, self->DriverStart, how & WH_MODS_SCAN_KERNEL ? ", the kernel by address scan" : "",
              how & WH_MODS_SCAN_HAL ? ", the HAL by address scan" : "");
    else
        WhLog("host: system modules: the loader's list%s%s\n", how & WH_MODS_SCAN_KERNEL ? ", the kernel by address scan" : "",
              how & WH_MODS_SCAN_HAL ? ", the HAL by address scan" : "");
    if (how & WH_MODS_INCOMPLETE) {
        WhLog("host: kernel module list incomplete\n");
        return STATUS_NOT_FOUND;
    }
    {
        WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
        PIMAGE_NT_HEADERS nt = headers(kernel->Base);
        unsigned version = (nt->OptionalHeader.MajorOperatingSystemVersion << 8) |
            nt->OptionalHeader.MinorOperatingSystemVersion;
        PULONG build = WhModuleExport(kernel, "NtBuildNumber", 0, FALSE);
        if (!build) WhLog("host: the kernel's NtBuildNumber not found\n");
        WhNtVersion = WhNtVersionClassify(version, build != NULL, build ? *build : 0,
            (!build || !(*build & 0x3fff)) && WhModuleExport(kernel, "KeTickCount", 0, FALSE) != NULL);
        WhLog("host: kernel %x.%02x at %p, HAL at %p\n", WhNtVersion >> 8, WhNtVersion & 0xff,
              WhFindModule("ntoskrnl.exe")->Base, WhFindModule("hal.dll")->Base);
    }
    return STATUS_SUCCESS;
}

/* A system module's bytes that MmIsAddressValid calls not valid but that a
 * read at PASSIVE_LEVEL brings in: inside the image and in a section that is
 * not discardable. At a boot start NT 3.51's kernel export directory read
 * as not valid, so that NtBuildNumber and KeTickCount were not found and the
 * host took the system for 3.1; it starts on a page it shares with the
 * pageable PAGEKD and PAGEPO sections (the likely cause, inferred). */
static BOOLEAN residentOnTouch(WH_MODULE *module, ULONG rva, ULONG bytes)
{
    PIMAGE_NT_HEADERS nt;
    PIMAGE_SECTION_HEADER section;
    WH_SECTION_SPAN spans[32];
    char name[9];
    ULONG i, count;
    int found;
    if (module->Hosted || KeGetCurrentIrql() != PASSIVE_LEVEL) return FALSE;
    nt = headers(module->Base);
    if (!nt) return FALSE;
    section = IMAGE_FIRST_SECTION(nt);
    count = nt->FileHeader.NumberOfSections < 32 ? nt->FileHeader.NumberOfSections : 32;
    if (!WhReadable(section, count * sizeof(*section))) return FALSE;
    for (i = 0; i < count; ++i) {
        spans[i].Address = section[i].VirtualAddress;
        spans[i].Size = section[i].Misc.VirtualSize ? section[i].Misc.VirtualSize : section[i].SizeOfRawData;
        spans[i].Characteristics = section[i].Characteristics;
    }
    found = WhTouchSection(module->Hosted, KeGetCurrentIrql() == PASSIVE_LEVEL, rva, bytes, module->Size, spans, count);
    if (found < 0) return FALSE;
    WhCopy(name, section[found].Name, 8);
    name[8] = 0;
    WhLog("host: %s: %x not valid, read in its section %s\n", module->Name, rva, name);
    return TRUE;
}

#endif

static PVOID usbdImport(const char *name, BOOLEAN tableAllowed, BOOLEAN follow);

/* follow: whether an export that is a forwarder is followed. A lookup that
 * a forwarder into a usbd.sys file makes does not follow a second one, so
 * that no chain of forwarders through that file recurses (design record
 * 0024, section 3.1). */
/* The forwarders followed for one lookup: each export passed through, so
 * that a chain coming back to one (a module forwarding to itself, two
 * forwarding to each other) answers nothing, and at most WH_FORWARD_HOPS
 * forwarders, so that no chain runs the stack out. */
#define WH_FORWARD_HOPS 8
typedef struct {
    unsigned Count;
    WH_MODULE *Module[WH_FORWARD_HOPS];
    const char *Name[WH_FORWARD_HOPS];
    USHORT Ordinal[WH_FORWARD_HOPS];
} WH_FORWARD_CHAIN;

/* Whether a forwarder's module is a loaded library, looked up as an import
 * of it is at the end of resolveImport (hexport.c): not the kernel, the HAL,
 * the host's PortCls, KS or USBD tables, nor a hooked module. */
static BOOLEAN forwardsToLibrary(const char *dll)
{
    return WhStrICmp(dll, "ntoskrnl.exe") && WhStrICmp(dll, "hal.dll") && WhStrICmp(dll, "portcls.sys") &&
        WhStrICmp(dll, "ks.sys") && WhStrICmp(dll, "usbd.sys") && !WhHookedModule(dll);
}

/* Export names compare by case, as the export table's search does. */
static BOOLEAN sameExportName(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

static PVOID moduleExportChain(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal, BOOLEAN follow,
    BOOLEAN usbdTable, WH_FORWARD_CHAIN *chain);

/* A forwarder to the kernel or the HAL is resolved by resolveImport
 * (hexport.c), which can come back here through real() for a forwarder of
 * the system image. The chain goes with it: while a thread resolves such a
 * forwarder its chain is held in a slot, and a lookup that thread starts
 * meanwhile continues that chain, so that a loop through the resolver is
 * caught as any other. A slot is taken and given back under WhGlobalLock;
 * it is read without it, since only its own thread writes a slot naming
 * that thread. */
#define WH_FORWARD_THREADS 8
static struct {
    PVOID volatile Thread;
    WH_FORWARD_CHAIN *Chain;
} forwardSlots[WH_FORWARD_THREADS];
#ifdef WH_LINK_HOST_TEST
#define forwardThread() ((PVOID)1)
#define forwardRaised() FALSE
#else
#define forwardThread() ((PVOID)KeGetCurrentThread())
#define forwardRaised() (KeGetCurrentIrql() > PASSIVE_LEVEL)
#endif

/* Slots are used at PASSIVE_LEVEL alone: a DPC runs on the thread it
 * interrupted and must not continue that thread's chain. */
static WH_FORWARD_CHAIN *activeChain(void)
{
    PVOID self = forwardThread();
    unsigned i;
    if (forwardRaised()) return NULL;
    for (i = 0; i < WH_FORWARD_THREADS; ++i)
        if (forwardSlots[i].Thread == self) return forwardSlots[i].Chain;
    return NULL;
}

/* The slot taken for chain (its index and one), 0 when this thread's chain
 * is held already, -1 when no slot is free or the IRQL is raised. */
static int enterChain(WH_FORWARD_CHAIN *chain)
{
    PVOID self = forwardThread();
    int taken = -1;
    unsigned i;
    KIRQL old;
    if (forwardRaised()) return -1;
    if (activeChain()) return 0;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (i = 0; i < WH_FORWARD_THREADS && taken < 0; ++i)
        if (!forwardSlots[i].Thread) {
            forwardSlots[i].Chain = chain;
            forwardSlots[i].Thread = self;
            taken = (int)i + 1;
        }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return taken;
}

static void leaveChain(int taken)
{
    KIRQL old;
    if (taken <= 0) return;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    forwardSlots[taken - 1].Thread = NULL;
    forwardSlots[taken - 1].Chain = NULL;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

static PVOID moduleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal, BOOLEAN follow, BOOLEAN usbdTable)
{
    WH_FORWARD_CHAIN chain, *active = activeChain();
    if (active) return moduleExportChain(module, name, ordinal, byOrdinal, follow, usbdTable, active);
    chain.Count = 0;
    return moduleExportChain(module, name, ordinal, byOrdinal, follow, usbdTable, &chain);
}

static PVOID moduleExportChain(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal, BOOLEAN follow,
    BOOLEAN usbdTable, WH_FORWARD_CHAIN *chain)
{
    PIMAGE_NT_HEADERS nt = headers(module->Base);
    PIMAGE_DATA_DIRECTORY dir;
    PIMAGE_EXPORT_DIRECTORY exp;
    PULONG functions, names;
    PUSHORT ordinals;
    ULONG index = (ULONG)-1, rva;
    LONG low, high;
    if (!nt) return NULL;
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir->VirtualAddress || !dir->Size) return NULL;
    exp = (PIMAGE_EXPORT_DIRECTORY)(module->Base + dir->VirtualAddress);
    if (!WhReadable(exp, sizeof(*exp)) && !residentOnTouch(module, dir->VirtualAddress, sizeof(*exp))) return NULL;
    functions = (PULONG)(module->Base + exp->AddressOfFunctions);
    names = (PULONG)(module->Base + exp->AddressOfNames);
    ordinals = (PUSHORT)(module->Base + exp->AddressOfNameOrdinals);
    if (byOrdinal) {
        index = ordinal - exp->Base;
    } else {
        low = 0;
        high = (LONG)exp->NumberOfNames - 1;
        while (low <= high) {
            LONG mid = (low + high) / 2;
            const char *candidate = (const char *)(module->Base + names[mid]);
            const char *a = name, *b = candidate;
            int cmp;
            while (*a && *a == *b) ++a, ++b;
            cmp = (UCHAR)*a - (UCHAR)*b;
            if (!cmp) { index = ordinals[mid]; break; }
            if (cmp < 0) high = mid - 1; else low = mid + 1;
        }
        if (index == (ULONG)-1) {             /* unsorted tables of hand-made images */
            ULONG i;
            for (i = 0; i < exp->NumberOfNames; ++i) {
                const char *candidate = (const char *)(module->Base + names[i]);
                const char *a = name, *b = candidate;
                while (*a && *a == *b) ++a, ++b;
                if (!*a && !*b) { index = ordinals[i]; break; }
            }
        }
    }
    if (index >= exp->NumberOfFunctions) return NULL;
    rva = functions[index];
    if (!rva) return NULL;
    if (rva >= dir->VirtualAddress && rva < dir->VirtualAddress + dir->Size) {
        char dll[WH_MAX_NAME];
        const char *forward = (const char *)(module->Base + rva), *dot = forward;
        ULONG n, i;
        unsigned depth = chain->Count;
        PVOID address = NULL;
        if (!follow) return NULL;
        for (i = 0; i < chain->Count; ++i)
            if (chain->Module[i] == module && (byOrdinal ? !chain->Name[i] && chain->Ordinal[i] == ordinal :
                chain->Name[i] && sameExportName(chain->Name[i], name))) return NULL;   /* a cycle */
        if (chain->Count >= WH_FORWARD_HOPS) return NULL;
        chain->Module[chain->Count] = module;
        chain->Name[chain->Count] = byOrdinal ? NULL : name;
        chain->Ordinal[chain->Count] = ordinal;
        ++chain->Count;
        while (*dot && *dot != '.') ++dot;
        n = (ULONG)(dot - forward);
        if (*dot && n + 5 <= sizeof(dll)) {
            WhCopy(dll, forward, n);
            WhCopy(dll + n, ".sys", 5);
            if (!WhStrICmp(dll, "ntoskrnl.sys")) WhCopy(dll, "ntoskrnl.exe", 13);
            if (!WhStrICmp(dll, "hal.sys")) WhCopy(dll, "hal.dll", 8);
            /* A forwarder may use a ready file or the importing link's
             * established table decision. Do not follow another forwarder
             * through the USBD file. */
            if (WhDepFileFirst(dll) && !WhHookedModule(dll)) {
                address = usbdImport(dot + 1, usbdTable, FALSE);
            } else if (forwardsToLibrary(dll)) {
                /* A forwarder to a library is followed here, on this
                 * lookup's chain, through the lookup an import uses: a ready
                 * module, either name of an aliased pair (cng.BCryptEncrypt
                 * or rdccng.X reach the one provider, design record 0116). */
                WH_MODULE *target = WhFindDependency(dll);
                if (target) address = moduleExportChain(target, dot + 1, 0, FALSE, TRUE, usbdTable, chain);
            } else {
                /* The kernel's and the HAL's resolver, the chain held for
                 * it; with no slot to hold it the forwarder is not followed. */
                int taken = enterChain(chain);
                if (taken >= 0) {
                    __try {
                        address = hostedImport(dll, dot + 1, usbdTable);
                    } __finally {
                        leaveChain(taken);
                    }
                }
            }
        }
        /* The chain is the path to this export: what a branch tried and
         * gave up is taken off, so that the resolver's next candidate has
         * the hops this path left it. */
        chain->Count = depth;
        return address;
    }
    return module->Base + rva;
}

static PVOID usbdImport(const char *name, BOOLEAN tableAllowed, BOOLEAN follow)
{
    WH_MODULE *m;
    BOOLEAN ready, useTable;
    KIRQL old;

    KeAcquireSpinLock(&WhGlobalLock, &old);
    m = findModule("usbd.sys");
    ready = m && !m->Loading && !m->Retiring;
    if (ready && m->Hosted) m->Pinned = TRUE;
    useTable = !m && tableAllowed;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (ready) return moduleExport(m, name, 0, FALSE, follow, FALSE);
    return useTable ? WhLookupUsbdTable(name) : NULL;
}

#ifndef WH_LINK_HOST_TEST
PVOID WhModuleExportForLink(WH_MODULE *module, const char *name, USHORT ordinal,
                           BOOLEAN byOrdinal, BOOLEAN usbdTable)
{
    return moduleExport(module, name, ordinal, byOrdinal, TRUE, usbdTable);
}

PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    return WhModuleExportForLink(module, name, ordinal, byOrdinal, FALSE);
}

/* NT 3.1 does not export its service descriptor. Use two exported Zw
 * stubs to identify the table by its Nt entries (design record 0105). */
#define WH_ZW_STUB_BYTES 14
#define WH_BAD_SERVICE ((ULONG)-1)

static const UCHAR zwTrap[] = { 0x8d, 0x54, 0x24, 0x04, 0xcd, 0x2e, 0xc2 };
static PVOID nt31WaitStub;
static const char *nt31WaitFailure;

static ULONG nt31ZwIndex(const UCHAR *stub, UCHAR arguments)
{
    ULONG i, index = 0;
    if (!stub || stub[0] != 0xb8 || stub[12] != arguments || stub[13] != 0)
        return WH_BAD_SERVICE;
    for (i = 0; i < sizeof(zwTrap); ++i)
        if (stub[5 + i] != zwTrap[i]) return WH_BAD_SERVICE;
    for (i = 0; i < 4; ++i)
        index |= (ULONG)stub[1 + i] << (8 * i);
    return index < 0x1000 ? index : WH_BAD_SERVICE;
}

static VOID nt31WriteZwStub(UCHAR *stub, ULONG index, UCHAR arguments)
{
    ULONG i;
    stub[0] = 0xb8;
    for (i = 0; i < 4; ++i)
        stub[1 + i] = (UCHAR)(index >> (8 * i));
    WhCopy(stub + 5, zwTrap, sizeof(zwTrap));
    stub[12] = arguments;
    stub[13] = 0;
}

static BOOLEAN nt31FindServiceTable(PVOID const *data, ULONG entries,
                                   ULONG first, PVOID firstNt, ULONG last, PVOID lastNt,
                                   PVOID const **found)
{
    ULONG i;
    for (i = 0; last < entries && i < entries - last; ++i) {
        if (data[i + first] != firstNt || data[i + last] != lastNt) continue;
        if (*found) return FALSE;
        *found = data + i;
    }
    return TRUE;
}

static ULONG nt31FindService(PVOID const *table, ULONG count, PVOID service)
{
    ULONG i, index = WH_BAD_SERVICE;
    if (!table || !service) return WH_BAD_SERVICE;
    for (i = 0; i < count; ++i) {
        if (table[i] != service) continue;
        if (index != WH_BAD_SERVICE) return WH_BAD_SERVICE;
        index = i;
    }
    return index;
}

static const UCHAR *nt31NativeStub(WH_MODULE *kernel, const char *name)
{
    const UCHAR *stub = WhModuleExport(kernel, name, 0, FALSE);
    ULONG rva = (ULONG_PTR)stub - (ULONG_PTR)kernel->Base;
    if (rva >= kernel->Size || WH_ZW_STUB_BYTES > kernel->Size - rva ||
        !WhReadable(stub, WH_ZW_STUB_BYTES)) return NULL;
    return stub;
}

static ULONG nt31WaitIndex(WH_MODULE *kernel, ULONG first, PVOID firstNt,
                           ULONG last, PVOID lastNt, PVOID waitNt)
{
    PIMAGE_NT_HEADERS nt = headers(kernel->Base);
    PIMAGE_SECTION_HEADER section;
    PVOID const *table = NULL;
    ULONG i, count;
    const ULONG dataFlags = IMAGE_SCN_CNT_INITIALIZED_DATA |
                            IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;
    if (!nt) return WH_BAD_SERVICE;
    section = IMAGE_FIRST_SECTION(nt);
    count = nt->FileHeader.NumberOfSections;
    if (!WhReadable(section, count * sizeof(*section))) return WH_BAD_SERVICE;
    for (i = 0; i < count; ++i, ++section) {
        ULONG rva = section->VirtualAddress;
        ULONG size = section->Misc.VirtualSize ? section->Misc.VirtualSize : section->SizeOfRawData;
        PVOID const *data;
        if ((section->Characteristics & dataFlags) != dataFlags ||
            (section->Characteristics & (IMAGE_SCN_MEM_DISCARDABLE | IMAGE_SCN_MEM_EXECUTE)))
            continue;
        if (rva >= kernel->Size || size > kernel->Size - rva || (rva & (sizeof(PVOID) - 1)))
            return WH_BAD_SERVICE;
        data = (PVOID const *)(kernel->Base + rva);
        if (size < (last + 1) * sizeof(*data)) continue;
        if (!WhReadable(data, size) ||
            !nt31FindServiceTable(data, size / sizeof(*data), first, firstNt, last, lastNt, &table))
            return WH_BAD_SERVICE;
    }
    return nt31FindService(table, last + 1, waitNt);
}

/* The same two for the object types' check, on every release (hobjtype.c). */
ULONG WhKernelServiceIndex(const char *stub, UCHAR arguments)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    return kernel ? nt31ZwIndex(nt31NativeStub(kernel, stub), arguments) : WH_BAD_SERVICE;
}

VOID WhWriteServiceStub(UCHAR *stub, ULONG index, UCHAR arguments)
{
    nt31WriteZwStub(stub, index, arguments);
}

VOID WhNt31ZwInit(VOID)
{
    WH_MODULE *kernel;
    PVOID closeNt, writeNt, waitNt;
    ULONG closeIndex, writeIndex, waitIndex;
    PUCHAR stub;
    if (WhNtVersion != 0x0310) return;
    kernel = WhFindModule("ntoskrnl.exe");
    if (!kernel || WhDirectKernelRoutine("ZwWaitForSingleObject")) return;
    nt31WaitFailure = "required Nt export missing";
    closeNt = WhModuleExport(kernel, "NtClose", 0, FALSE);
    writeNt = WhModuleExport(kernel, "NtWriteFile", 0, FALSE);
    waitNt = WhModuleExport(kernel, "NtWaitForSingleObject", 0, FALSE);
    if (!closeNt || !writeNt || !waitNt) return;
    nt31WaitFailure = "native Zw stub missing or has an unrecognized form";
    closeIndex = nt31ZwIndex(nt31NativeStub(kernel, "ZwClose"), 4);
    writeIndex = nt31ZwIndex(nt31NativeStub(kernel, "ZwWriteFile"), 36);
    if (closeIndex >= writeIndex || writeIndex == WH_BAD_SERVICE) return;
    nt31WaitFailure = "service table or wait index missing or ambiguous";
    waitIndex = nt31WaitIndex(kernel, closeIndex, closeNt, writeIndex, writeNt, waitNt);
    if (waitIndex == WH_BAD_SERVICE) return;
    nt31WaitFailure = "unable to allocate the trap stub";
    /* NT 3.1 nonpaged pool is executable. The host stays resident, and
     * this new buffer is filled before it can be called by a hosted image. */
    stub = WhAlloc(NonPagedPool, WH_ZW_STUB_BYTES);
    if (!stub) return;
    nt31WriteZwStub(stub, waitIndex, 12);
    nt31WaitStub = stub;
    WhLog("host: ZwWaitForSingleObject: NT 3.1 trap service %x\n", waitIndex);
}

PVOID WhNt31ZwWait(VOID)
{
    if (!nt31WaitStub)
        WhLog("host: ZwWaitForSingleObject: %s\n",
              nt31WaitFailure ? nt31WaitFailure : "NT 3.1 trap unavailable");
    return nt31WaitStub;
}

/* Find the native cell in readable, non-executable image data. Verify
 * its full extent and never accept an export forwarder or a code address. */
static PVOID moduleDataAt(WH_MODULE *module, ULONG rva, ULONG bytes, BOOLEAN privateData)
{
    PIMAGE_NT_HEADERS nt;
    PIMAGE_SECTION_HEADER section;
    PVOID address;
    ULONG i;
    if (!module) return NULL;
    nt = headers(module->Base);
    if (!nt) return NULL;
    if ((rva & (bytes - 1)) || rva >= module->Size || bytes > module->Size - rva)
        return NULL;
    address = module->Base + rva;
    section = IMAGE_FIRST_SECTION(nt);
    if (!WhReadable(section, nt->FileHeader.NumberOfSections * sizeof(*section))) return NULL;
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG size = section->Misc.VirtualSize ? section->Misc.VirtualSize : section->SizeOfRawData;
        ULONG offset = rva - section->VirtualAddress;
        ULONG flags = section->Characteristics;
        if (offset < size && bytes <= size - offset && (flags & IMAGE_SCN_MEM_READ) &&
            !(flags & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_DISCARDABLE)) &&
            (!privateData || RtlCompareMemory(section->Name, ".data\0\0", sizeof(section->Name)) == sizeof(section->Name)) &&
            (WhReadable(address, bytes) || residentOnTouch(module, rva, bytes)))
            return address;
    }
    return NULL;
}

static PVOID moduleData(WH_MODULE *module, const char *name, ULONG bytes)
{
    PVOID address = module ? moduleExport(module, name, 0, FALSE, FALSE, FALSE) : NULL;
    return address ? moduleDataAt(module, (ULONG)((PUCHAR)address - module->Base), bytes, FALSE) : NULL;
}

PVOID WhKernelDataAt(ULONG rva, ULONG bytes)
{
    return rva ? moduleDataAt(WhFindModule("ntoskrnl.exe"), rva, bytes, TRUE) : NULL;
}

PVOID WhSystemData(const char *name, ULONG bytes)
{
    PVOID address = moduleData(WhFindModule("ntoskrnl.exe"), name, bytes);
    return address ? address : moduleData(WhFindModule("hal.dll"), name, bytes);
}

BOOLEAN WhHostedImageAddress(PVOID address)
{
    WH_MODULE *module;
    KIRQL old;
    BOOLEAN hosted = FALSE;
    ULONG_PTR pointer = (ULONG_PTR)address;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (module = WhModules; module; module = module->Next) {
        ULONG_PTR base = (ULONG_PTR)module->Base;
        if (module->Hosted && pointer >= base && pointer - base < module->Size) {
            hosted = TRUE;
            break;
        }
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return hosted;
}

/* A native Zw call must never follow a forwarder into a hosted shim. */
PVOID WhDirectKernelRoutine(const char *name)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    return kernel && !kernel->Hosted ? moduleExport(kernel, name, 0, FALSE, FALSE, FALSE) : NULL;
}

PVOID WhSystemRoutine(const char *name)
{
    WH_MODULE *m = WhFindModule("ntoskrnl.exe");
    PVOID p = m ? WhModuleExport(m, name, 0, FALSE) : NULL;
    if (!p && (m = WhFindModule("hal.dll"))) p = WhModuleExport(m, name, 0, FALSE);
    return p;
}

static void reportBootProviderOpen(NTSTATUS fileStatus, NTSTATUS providerStatus)
{
    static BOOLEAN warned;
    KIRQL old;
    BOOLEAN say;
    switch (WhBootProviderOpenFailure((ULONG)fileStatus, (ULONG)providerStatus)) {
    case WH_BOOT_PROVIDER_ERROR:
        WhLog("host: boot image provider open failed (%x)\n", providerStatus);
        break;
    case WH_BOOT_PROVIDER_NEEDED:
        KeAcquireSpinLock(&WhGlobalLock, &old);
        say = !warned;
        warned = TRUE;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (say)
            WhLog("host: WDMHOST boot start needs a boot image provider when the hosted image path is unavailable. "
                  "Use Start=1 or supply a provider. Later load requests are honoured.\n");
        break;
    }
}

/* A file that does not open, asked of a boot provider by its base name
 * (design record 0035, section 2): a driver that holds whole image files in
 * memory for a start at which no file opens. PASSIVE_LEVEL.
 * STATUS_SUCCESS with a pool copy of the bytes, as a file's are read; else
 * a failure that distinguishes absence from refusal. */
static NTSTATUS bootImage(PCUNICODE_STRING path, PVOID *data, ULONG *size,
    NTSTATUS openStatus)
{
    UNICODE_STRING name;
    PFILE_OBJECT fileObject;
    PDEVICE_OBJECT provider;
    WK_BOOT_IMAGE request;
    KEVENT done;
    IO_STATUS_BLOCK io;
    PIRP irp;
    NTSTATUS status;
    PVOID buffer;
    if (!path || !path->Buffer || !WhBootName((const unsigned short *)path->Buffer, path->Length / 2u, request.Name, WK_BOOT_NAME_CHARS))
        return STATUS_OBJECT_NAME_INVALID;
    request.Base = NULL;
    request.Size = 0;
    RtlInitUnicodeString(&name, WK_BOOT_PROVIDER_NAME);
    status = IoGetDeviceObjectPointer(&name, FILE_READ_ATTRIBUTES, &fileObject, &provider);
    if (!NT_SUCCESS(status)) {
        reportBootProviderOpen(openStatus, status);
        return status;
    }
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(WK_BOOT_IOCTL_IMAGE, provider, &request, sizeof(request), NULL, 0, TRUE, &done, &io);
    if (!irp) status = STATUS_INSUFFICIENT_RESOURCES;
    else {
        status = IoCallDriver(provider, irp);
        if (status == STATUS_PENDING) {
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
            status = io.Status;
        }
    }
    ObDereferenceObject(fileObject);
    if (!NT_SUCCESS(status)) return status;
    if (!request.Base || !request.Size || request.Size > 64 * 1024 * 1024) return STATUS_INVALID_IMAGE_FORMAT;
    buffer = WhAlloc(PagedPool, request.Size);
    if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(buffer, request.Base, request.Size);
    *data = buffer;
    *size = request.Size;
    WhLog("host: %s from the boot provider (%u bytes)\n", request.Name, request.Size);
    return STATUS_SUCCESS;
}

static NTSTATUS readDiskFile(PCUNICODE_STRING path, PVOID *data, ULONG *size, BOOLEAN *opened)
{
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    FILE_STANDARD_INFORMATION info;
    HANDLE file;
    NTSTATUS status;
    PVOID buffer;
    InitializeObjectAttributes(&attributes, (PUNICODE_STRING)path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) return status;
    *opened = TRUE;
    status = ZwQueryInformationFile(file, &io, &info, sizeof(info), FileStandardInformation);
    if (NT_SUCCESS(status) && (info.EndOfFile.HighPart || info.EndOfFile.LowPart > 64 * 1024 * 1024))
        status = STATUS_FILE_TOO_LARGE;
    if (NT_SUCCESS(status)) {
        buffer = WhAlloc(PagedPool, info.EndOfFile.LowPart);
        if (!buffer) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            LARGE_INTEGER offset;
            offset.QuadPart = 0;
            status = ZwReadFile(file, NULL, NULL, NULL, &io, buffer, info.EndOfFile.LowPart, &offset, NULL);
            if (NT_SUCCESS(status) && io.Information != info.EndOfFile.LowPart) status = STATUS_END_OF_FILE;
            if (NT_SUCCESS(status)) { *data = buffer; *size = info.EndOfFile.LowPart; }
            else WhFree(buffer);
        }
    }
    ZwClose(file);
    return status;
}

#endif

static NTSTATUS readImageFileHere(PCUNICODE_STRING path, PVOID *data, ULONG *size, BOOLEAN *absent)
{
    BOOLEAN opened = FALSE;
    NTSTATUS status;

    *data = NULL;
    if (absent) *absent = FALSE;
    status = readDiskFile(path, data, size, &opened);
    if (!NT_SUCCESS(status) && !opened) {
        NTSTATUS bootStatus = bootImage(path, data, size, status);
        if (NT_SUCCESS(bootStatus)) return STATUS_SUCCESS;
        status = (NTSTATUS)WhDepReadFailure((ULONG)status, (ULONG)bootStatus);
        if (absent) *absent = (BOOLEAN)WhDepAbsent((ULONG)status);
    }
    return status;
}

/* A thread's kernel stack is 8 KB on NT 3.1 to 3.51 (12 KB from NT 4.0;
 * KERNEL_STACK_SIZE of each DDK's ntddk.h for i386). A hosted load nested
 * in another's - a KMDF driver's loader and framework, loaded from its
 * import list and its DriverEntry, at system start under the I/O
 * manager's own frames - reaches the file system with too little left,
 * and the overflow there resets the machine (NT 3.51). Below this
 * margin the image is read on a new System thread, which has the whole
 * stack, the boot provider's fallback with it (design record 0035, section 5.1). */
#define WH_READ_STACK_MARGIN 0x1800

#ifndef WH_LINK_HOST_TEST
static ULONG stackLeft(void)
{
    ULONG_PTR limit, here;
    __asm {
        mov eax, fs:[8]
        mov limit, eax
        mov here, esp
    }
    return here > limit ? (ULONG)(here - limit) : 0;
}
#endif

typedef struct {
    PCUNICODE_STRING Path;
    PVOID Data;
    ULONG Size;
    BOOLEAN Absent;
    BOOLEAN Ran;
} WH_READ_REQUEST;

static NTSTATUS readOnThread(PVOID context)
{
    WH_READ_REQUEST *request = context;
    request->Ran = TRUE;
    return readImageFileHere(request->Path, &request->Data, &request->Size, &request->Absent);
}

/* The read here when the stack allows it, else on a new thread; if no
 * thread can be made the image is not read. */
static NTSTATUS readImageFile(PCUNICODE_STRING path, PVOID *data, ULONG *size, BOOLEAN *absent)
{
    WH_READ_REQUEST request;
    NTSTATUS status;
    ULONG left = stackLeft();
    if (WhReadOnNewThread(left, WH_READ_STACK_MARGIN)) {
        request.Path = path;
        request.Data = NULL;
        request.Size = 0;
        request.Absent = FALSE;
        request.Ran = FALSE;
        status = WhRunOnNewThread(readOnThread, &request);
        if (request.Ran) {
            WhLog("host: %wZ read on a new thread (%u bytes of stack left here)\n", path, left);
            *data = NT_SUCCESS(status) ? request.Data : NULL;
            if (NT_SUCCESS(status)) *size = request.Size;
            if (absent) *absent = request.Absent;
            return status;
        }
        /* Read here, the stack would be the one that overflowed: the load
         * is refused instead, as one whose file could not be read. */
        if (NT_SUCCESS(status)) status = STATUS_INSUFFICIENT_RESOURCES;
        WhLog("host: no thread to read %wZ on (%x) and %u bytes of stack here: not read\n", path, status, left);
        *data = NULL;
        if (absent) *absent = FALSE;
        return status;
    }
    return readImageFileHere(path, data, size, absent);
}

NTSTATUS WhReadFile(PCUNICODE_STRING path, PVOID *data, ULONG *size, BOOLEAN *absent)
{
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = readImageFile(path, data, size, absent);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

static BOOLEAN imageSpan(ULONG size, ULONG rva, ULONG bytes)
{
    return bytes <= size && rva <= size - bytes;
}

static NTSTATUS relocate(PUCHAR base, PIMAGE_NT_HEADERS nt, ULONG imageSize)
{
    PIMAGE_DATA_DIRECTORY dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    ULONG delta = (ULONG)((ULONG_PTR)base - nt->OptionalHeader.ImageBase);
    ULONG remaining = dir->Size;
    PUCHAR p;

    if (!dir->VirtualAddress && !remaining) {
        if (delta && (nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED))
            return STATUS_ILLEGAL_DLL_RELOCATION;
        return STATUS_SUCCESS;
    }
    if (!dir->VirtualAddress || !remaining || !imageSpan(imageSize, dir->VirtualAddress, remaining))
        return STATUS_INVALID_IMAGE_FORMAT;
    p = base + dir->VirtualAddress;
    while (remaining) {
        PIMAGE_BASE_RELOCATION block;
        ULONG bytes, page, count, i;
        PUSHORT entry;

        if (remaining < sizeof(*block)) return STATUS_INVALID_IMAGE_FORMAT;
        block = (PIMAGE_BASE_RELOCATION)p;
        bytes = block->SizeOfBlock;
        page = block->VirtualAddress;
        if (bytes < sizeof(*block) || bytes > remaining || (bytes - sizeof(*block)) % sizeof(*entry))
            return STATUS_INVALID_IMAGE_FORMAT;
        entry = (PUSHORT)(block + 1);
        count = (bytes - sizeof(*block)) / sizeof(*entry);
        for (i = 0; i < count; ++i) {
            ULONG type = entry[i] >> 12, inPage = entry[i] & 0xfff;
            ULONG width = type == IMAGE_REL_BASED_HIGHLOW ? sizeof(ULONG) : sizeof(USHORT);
            PUCHAR at;
            if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
            if (!imageSpan(imageSize, page, inPage) || !imageSpan(imageSize, page + inPage, width))
                return STATUS_INVALID_IMAGE_FORMAT;
            at = base + page + inPage;
            switch (type) {
            case IMAGE_REL_BASED_HIGHLOW:
                if (delta) *(PULONG)at += delta;
                break;
            case IMAGE_REL_BASED_HIGH:
                if (delta) *(PUSHORT)at = (USHORT)(*(PUSHORT)at + (delta >> 16));
                break;
            case IMAGE_REL_BASED_LOW:
                if (delta) *(PUSHORT)at = (USHORT)(*(PUSHORT)at + delta);
                break;
            case IMAGE_REL_BASED_HIGHADJ:
                if (++i == count) return STATUS_INVALID_IMAGE_FORMAT;
                if (delta) {
                    ULONG v = ((ULONG)*(PUSHORT)at << 16) + (SHORT)entry[i];
                    *(PUSHORT)at = (USHORT)((v + delta + 0x8000) >> 16);
                }
                break;
            default:
                WhLog("host: relocation type %u not supported\n", type);
                return STATUS_INVALID_IMAGE_FORMAT;
            }
        }
        p += bytes;
        remaining -= bytes;
    }
    return STATUS_SUCCESS;
}

#ifndef WH_LINK_HOST_TEST
/* ------------------------------------------------- the level an image is told */

/* Design record 0006, sections 3 and 9 (wording approval: roadmap question 566): WdmLevel in
 * a driver's entry under Drivers, and in the host's key for the system; the
 * mark LevelsPending and IgnoreLevels in the host's key. Set by
 * WhLevelForImage, read when the image is linked, as WhPortQuirks is. */
/* WdmMaxLevel, the maximum reported level (record 0006, section 13): its value,
 * and the level the host reports with it in force (WH_LEVEL_HOST without one).
 * It is a level setting like the others: ignored when they are. */
static WH_LEVEL_VALUE capValue;
static unsigned capLevel = WH_LEVEL_HOST;
static unsigned implementedLevel = WH_LEVEL_HOST;
BOOLEAN WhApproximate, WhApproximate600;
static unsigned approximateRequested;
static const char *levelName(unsigned level);
static WH_LEVEL_VALUE systemValue;
static BOOLEAN levelsIgnored, levelsMarkFound, levelsMarked, levelsMarkTried;
/* A mark found at the host's start: the levels stay ignored for every later
 * load of that system start too (a boot provider's request, design record
 * 0035, section 3), whose WhLevelBegin no longer finds the mark. */
static BOOLEAN levelsFoundAtStart;
/* A mark that could not be written and flushed: no later load of that
 * system start is told a level of its own either. */
static BOOLEAN levelsNoMark;
/* WdmApproximate as the first loading cycle read it. */
static BOOLEAN approximateTaken;
static HANDLE levelsKey;               /* the host's key, between Begin and End */

static WH_LEVEL_VALUE readNamed(HANDLE key, PCWSTR name)
{
    WH_LEVEL_VALUE v;
    ULONG type, value = 0, bytes = 4;
    v.Have = key && NT_SUCCESS(WhQueryValue(key, name, &type, &value, &bytes)) && type == REG_DWORD;
    v.Value = value;
    return v;
}

static WH_LEVEL_VALUE readLevel(HANDLE key) { return readNamed(key, L"WdmLevel"); }

/* WdmMaxLevel: missing is none; one that is not a REG_DWORD of four bytes is there and is
 * no level, so that it is ignored and logged, not read as absent or as a short number. */
static WH_LEVEL_VALUE readCap(HANDLE key)
{
    ULONG type = 0, value = 0, bytes = 4;
    NTSTATUS s;
    WH_LEVEL_VALUE none = { 0, 0 };
    if (!key) return none;
    s = WhQueryValue(key, L"WdmMaxLevel", &type, &value, &bytes);
    if (s == STATUS_OBJECT_NAME_NOT_FOUND) return none;
    return WhLevelValueOf(1, NT_SUCCESS(s) ? type : 0, NT_SUCCESS(s) ? bytes : 0, value);
}

static int writeOptInMark(void *context)
{
    ULONG one = 1;
    return NT_SUCCESS(WhSetValue((HANDLE)context, L"LevelsPending", REG_DWORD, &one, 4));
}
static int flushOptInMark(void *context) { return NT_SUCCESS(ZwFlushKey((HANDLE)context)); }

/* Check the audit-sensitive imports after the native bindings and the
 * NT 3.x compatibility entry points are available (record 0097). */
static const char *const whLevelFloorImports[] = {
    "DbgBreakPoint", "KeInitializeTimerEx", NULL
};
static const char *const whLevel110Imports[] = {
    "KeEnterCriticalRegion", "KeLeaveCriticalRegion", NULL
};
static const char *const whLevel120Imports[] = {
    "ExVerifySuite", NULL
};

static BOOLEAN levelImportsPresent(const char *const *name)
{
    for (; *name; ++name)
        if (!WhResolveImport("ntoskrnl.exe", *name)) return FALSE;
    return TRUE;
}

void WhLevelBegin(HANDLE hostKey)
{
    WH_LEVEL_VALUE none = { 0, 0 };
    ULONG type, value = 0, bytes = 4;
    unsigned why, notes, capNotes, optionNotes;
    NTSTATUS optionStatus;
    int requested;
    WH_LEVEL_MARK_OPS markOps;
    levelsKey = hostKey;
    systemValue = readLevel(hostKey);
    levelsIgnored = NT_SUCCESS(WhQueryValue(hostKey, L"IgnoreLevels", &type, &value, &bytes)) && value == 1;
    bytes = 4;
    levelsMarkFound = NT_SUCCESS(WhQueryValue(hostKey, L"LevelsPending", &type, &value, &bytes)) || levelsFoundAtStart;
    levelsFoundAtStart = levelsMarkFound;
    if (levelsMarkFound) WhLog("host: Level settings were ignored: the last start did not finish.\n");
    else if (levelsIgnored) WhLog("host: level settings ignored (IgnoreLevels)\n");
    levelsIgnored = levelsIgnored || levelsMarkFound || levelsNoMark;
    levelsMarked = levelsMarkTried = FALSE;
    /* The setting is read once, at the host's first loading cycle: a later
     * cycle of the same system start (a boot provider's request, record
     * 0035) keeps that answer, so that a change takes effect at the next
     * start, as the user documents say. */
    if (!approximateTaken) {
        bytes = 4; type = 0; value = 0;
        optionStatus = WhQueryValue(hostKey, L"WdmApproximate", &type, &value, &bytes);
        requested = WkVerCapOptInLevel(optionStatus != STATUS_OBJECT_NAME_NOT_FOUND,
            NT_SUCCESS(optionStatus) ? type : 0, NT_SUCCESS(optionStatus) ? bytes : 0, value, &optionNotes);
        approximateRequested = (unsigned)requested;
        approximateTaken = TRUE;
        if (optionNotes) WhLog("host: WdmApproximate not understood, ignored\n");
    }
    requested = approximateRequested;
    /* Every opt-in start needs a mark, including uncapped and capped starts.
     * Nothing is published to the resolver until both operations succeed. */
    if (requested && !levelsIgnored && WhLevelNeedsMark(requested, WH_LEVEL_HOST, WH_LEVEL_HOST)) {
        levelsMarkTried = TRUE;
        markOps.Context = hostKey;
        markOps.Write = writeOptInMark;
        markOps.Flush = flushOptInMark;
        levelsMarked = (BOOLEAN)WhLevelStartOptIn(requested, levelsIgnored, &markOps);
        if (!levelsMarked) {
            levelsIgnored = TRUE;
            WhLog("host: LevelsPending write or flush failed; WdmApproximate ignored for this start\n");
        }
    }
    WhApproximate = (BOOLEAN)WhLevelOptIn(requested, levelsIgnored, levelsMarked, levelsMarked);
    implementedLevel = WhLevelImplemented(WhApproximate ? requested : 0);
    if (!levelImportsPresent(whLevelFloorImports)) implementedLevel = WH_LEVEL_NONE;
    else if (!levelImportsPresent(whLevel110Imports)) implementedLevel = WH_LEVEL_10;
    else if (implementedLevel >= WH_LEVEL_120 && !levelImportsPresent(whLevel120Imports))
        implementedLevel = WH_LEVEL_110;
    if (!WhApproximate && WhNt3RegionIsApproximate() && implementedLevel >= WH_LEVEL_110) {
        implementedLevel = WH_LEVEL_10;
        WhLog("host: WDM level limited to 1.0: critical regions require WdmApproximate on this kernel\n");
    } else if (implementedLevel != WhLevelImplemented(WhApproximate ? requested : 0)) {
        WhLog("host: WDM level limited to %x by kernel imports\n", implementedLevel);
    }
    WhApproximate600 = implementedLevel == WH_LEVEL_600;
    if (WhApproximate600 && WhNt3RegionIsApproximate())
        WhLog("host: WDM level 6.00 uses approximate critical regions (WdmApproximate 2)\n");
    capValue = readCap(hostKey);
    WhSystemLevel = WhLevelChooseCapped(none, systemValue, implementedLevel, capValue, levelsIgnored, &why, &notes, &capNotes);
    capLevel = (capNotes & WKVC_NOTE_LOWERED) ? (unsigned)capValue.Value : implementedLevel;
    if (capValue.Have && levelsIgnored) WhLog("host: WdmMaxLevel ignored for this start\n");
    if (capNotes & WKVC_NOTE_NOT_UNDERSTOOD) WhLog("host: WdmMaxLevel %x not understood, ignored\n", capValue.Value);
    if (capNotes & WKVC_NOTE_ABOVE)
        WhLog("host: WdmMaxLevel %s is above the level this host implements (%s), ignored\n",
              WkVerCapName(WKVC_WDM, capValue.Value), levelName(implementedLevel));
    if (capNotes & WKVC_NOTE_LOWERED) WhLog("host: maximum reported WDM level %s (WdmMaxLevel)\n", WkVerCapName(WKVC_WDM, capLevel));
    if (notes & WH_NOTE_SYSTEM_NOT_UNDERSTOOD) WhLog("host: system-wide WdmLevel %x not understood, automatic\n", systemValue.Value);
    if (notes & WH_NOTE_SYSTEM_10) WhLog("host: system-wide WdmLevel 1.0 not honoured on NT, automatic\n");
    if (notes & WH_NOTE_NOT_RAISED)
        WhLog("host: system-wide WdmLevel %x above %s, not raised\n", systemValue.Value,
              capLevel < implementedLevel ? "the maximum reported level" : "the host's level");
    if (why == WH_WHY_SYSTEM) WhLog("host: system-wide WDM level %x\n", WhSystemLevel);
}

/* entry: the image's own key, or NULL to open Drivers\<name>. */
void WhLevelForImage(HANDLE entry, PCWSTR name)
{
    HANDLE own = entry;
    WH_LEVEL_VALUE value;
    if (!own && levelsKey) {
        HANDLE drivers;
        if (NT_SUCCESS(WhOpenKey(&drivers, levelsKey, L"Drivers", FALSE))) {
            if (!NT_SUCCESS(WhOpenKey(&own, drivers, name, FALSE))) own = NULL;
            ZwClose(drivers);
        }
    }
    value = readLevel(own);
    if (own && own != entry) ZwClose(own);
    {
        unsigned capNotes;
        linkLevel = WhLevelChooseCapped(value, systemValue, implementedLevel, capValue, levelsIgnored, &linkWhy, &linkNotes, &capNotes);
    }
    /* Before the first image that is told a level of its own is loaded, the
     * mark, written and flushed: found at the next start, it says this one
     * did not finish. Without it on the disk no image is told a level of its
     * own in this start, so that a start that stops is not repeated. */
    if (linkLevel != implementedLevel && !levelsMarked && levelsKey) {
        ULONG one = 1;
        int written, flushed;
        levelsMarkTried = TRUE;
        written = NT_SUCCESS(WhSetValue(levelsKey, L"LevelsPending", REG_DWORD, &one, 4));
        flushed = written && NT_SUCCESS(ZwFlushKey(levelsKey));
        levelsMarked = written && flushed;
        linkLevel = WhLevelAfterMark(linkLevel, implementedLevel, written, flushed, &linkWhy, &linkNotes);
        if (!levelsMarked) {
            WhLog("host: the mark LevelsPending could not be %s: level settings ignored for this start\n",
                  written ? "flushed" : "written");
            levelsIgnored = TRUE;
            /* The answer MmGetSystemRoutineAddress gives goes back to the host's level too: no
             * lowered level is kept without a mark on the disk. */
            WhSystemLevel = implementedLevel;
        }
    }
    if (linkWhy == WH_WHY_AUTOMATIC && !linkNotes) return;
    WhLog("host: %S told WDM level %x (%s)%s%s%s%s%s\n", name, linkLevel,
          linkWhy == WH_WHY_OWN ? "its own setting" : linkWhy == WH_WHY_SYSTEM ? "the system-wide setting" :
          linkWhy == WH_WHY_CAP ? "the maximum reported level" : "automatic",
          linkNotes & WH_NOTE_OWN_NOT_UNDERSTOOD ? "; its value not understood" : "",
          linkNotes & WH_NOTE_NOT_RAISED ? (capLevel < implementedLevel && !levelsIgnored ? "; above the maximum reported level, lowered to it" : "; above the host's level, not raised") : "",
          linkNotes & WH_NOTE_SYSTEM_10 ? "; a system-wide 1.0 is not honoured on NT" : "",
          linkNotes & WH_NOTE_IGNORED ? "; ignored for this start" : "",
          linkNotes & WH_NOTE_NO_MARK ? "; the mark could not be kept" : "");
}

void WhLevelEnd(void)
{
    UNICODE_STRING name;
    /* Also a mark written whose flush failed, so that none is left. */
    if (WhLevelRemoveMark(levelsMarked, levelsMarkTried, levelsMarkFound) && levelsKey) {
        RtlInitUnicodeString(&name, L"LevelsPending");
        ZwDeleteValueKey(levelsKey, &name);
        ZwFlushKey(levelsKey);
    }
    levelsKey = NULL;
    /* Each loading cycle writes and flushes its own mark (record 0035). */
    if (levelsMarkTried && !levelsMarked) levelsNoMark = TRUE;
    levelsMarked = levelsMarkTried = FALSE;
    linkLevel = implementedLevel;
    linkWhy = linkNotes = 0;
}

static void put(PCHAR out, ULONG capacity, ULONG *used, const char *text)
{
    while (*text && *used < capacity) out[(*used)++] = *text++;
}

typedef struct {
    char Name[WH_MAX_NAME];
    ULONG Next;                       /* next module, past this one's imports */
    USHORT Level;
    UCHAR Why;
} WH_LEVEL_ROW;

/* A module row is followed by the names in its import descriptors. Copy
 * both while retirement is excluded so formatting needs no image pointers. */
static ULONG levelRows(WH_LEVEL_ROW *rows, ULONG count)
{
    WH_MODULE *m;
    ULONG used = 0;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (m = WhModules; m; m = m->Next) {
        PIMAGE_NT_HEADERS nt;
        PIMAGE_DATA_DIRECTORY dir;
        ULONG module;
        if (!m->Hosted || m->Retiring || m->Loading) continue;
        module = used++;
        nt = (PIMAGE_NT_HEADERS)(m->Base + ((PIMAGE_DOS_HEADER)m->Base)->e_lfanew);
        dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (dir->VirtualAddress && dir->Size) {
            PIMAGE_IMPORT_DESCRIPTOR d;
            for (d = (PIMAGE_IMPORT_DESCRIPTOR)(m->Base + dir->VirtualAddress); d->Name; ++d) {
                const char *name = (const char *)(m->Base + d->Name);
                SIZE_T length = WhStrLen(name);
                if (length >= WH_MAX_NAME) continue;  /* cannot match a module name */
                if (used < count) WhCopy(rows[used].Name, name, length + 1);
                ++used;
            }
        }
        if (module < count) {
            WhCopy(rows[module].Name, m->Name, sizeof(m->Name));
            rows[module].Level = m->Level;
            rows[module].Why = m->Why;
            rows[module].Next = used;
        }
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return used;
}

static const char *levelName(unsigned level)
{
    return level == WH_LEVEL_600 ? "6.00" : WkVerCapName(WKVC_WDM, level);
}

/* HOSTCTL level: every hosted image, its answer and why; a library's users.
 * Wording: record 0006, section 9. Approval: roadmap question 566. */
ULONG WhLevelText(PCHAR out, ULONG capacity)
{
    WH_LEVEL_ROW *rows;
    ULONG used = 0, count, copied, i, j;
    unsigned reported = (capLevel < implementedLevel && !levelsIgnored) ? capLevel : implementedLevel;
    if (levelsMarkFound) put(out, capacity, &used, "Level settings were ignored: the last start did not finish.\r\n");
    else if (capLevel < implementedLevel && !levelsIgnored) {
        put(out, capacity, &used, "Maximum reported WDM level: ");
        put(out, capacity, &used, WkVerCapName(WKVC_WDM, capLevel));
        put(out, capacity, &used, " (WdmMaxLevel)\r\n");
    }
    put(out, capacity, &used, "Implemented WDM level for this start: ");
    put(out, capacity, &used, levelName(implementedLevel));
    put(out, capacity, &used, WhApproximate600 ? " (WdmApproximate 2 in force)\r\n" :
        WhApproximate ? " (WdmApproximate in force)\r\n" :
        approximateRequested ? " (WdmApproximate ignored)\r\n" : " (WdmApproximate off)\r\n");
    if (used == capacity) return used;
    count = levelRows(NULL, 0);
    if (!count) return used;
    for (;;) {
        if (count > MAXULONG / sizeof(*rows)) return used;
        rows = WhAlloc(NonPagedPool, count * sizeof(*rows));
        if (!rows) return used;
        copied = levelRows(rows, count);
        if (copied <= count) break;
        WhFree(rows);
        count = copied;
    }
    for (i = 0; i < copied && used < capacity; i = rows[i].Next) {
        const WH_LEVEL_ROW *m = &rows[i];
        put(out, capacity, &used, m->Name);
        put(out, capacity, &used, "   ");
        put(out, capacity, &used, levelName(m->Level));
        put(out, capacity, &used, m->Why == WH_WHY_OWN ? " (its own setting" : m->Why == WH_WHY_SYSTEM ? " (the system-wide setting" : m->Why == WH_WHY_CAP ? " (the maximum reported level" : " (automatic");
        if (m->Level != reported) {
            put(out, capacity, &used, "; the host reports ");
            put(out, capacity, &used, levelName(reported));
        }
        put(out, capacity, &used, ")\r\n");
        for (j = 0; j < copied && used < capacity; j = rows[j].Next) {
            ULONG k;
            if (j == i) continue;
            for (k = j + 1; k < rows[j].Next; ++k) {
                if (!WhStrICmp(rows[k].Name, m->Name)) {
                    put(out, capacity, &used, "    a library, used by ");
                    put(out, capacity, &used, rows[j].Name);
                    put(out, capacity, &used, "\r\n");
                    break;
                }
            }
        }
    }
    WhFree(rows);
    return used;
}

#endif

typedef struct {
    ULONG EntryRva;
    ULONG Size;
    UCHAR Hash[32];
} WH_KMDF_IMAGE;

#define WH_MAX_IMAGE_SIZE (32UL * 1024 * 1024)

static NTSTATUS loadImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out,
    BOOLEAN fresh, BOOLEAN kmdfLibrary, BOOLEAN ownLoader, BOOLEAN *absent,
    BOOLEAN requireKmdfRecord);

static BOOLEAN readKmdfPath(HANDLE key, PWCHAR path, ULONG capacity)
{
    ULONG bytes = capacity * sizeof(WCHAR), type, chars, i;

    if (!NT_SUCCESS(WhQueryValue(key, L"ImagePath", &type, path, &bytes)) ||
        (type != REG_SZ && type != REG_EXPAND_SZ) ||
        bytes > capacity * sizeof(WCHAR) || bytes % sizeof(WCHAR)) return FALSE;
    chars = bytes / sizeof(WCHAR);
    if (chars && !path[chars - 1]) --chars;
    if (!chars || chars >= capacity) return FALSE;
    for (i = 0; i < chars; ++i)
        if (!path[i]) return FALSE;
    path[chars] = 0;
    return TRUE;
}

/* Only a missing value means that the transaction or record is absent. */
static NTSTATUS probeKmdfValue(HANDLE key, PCWSTR name)
{
    ULONG type, value, bytes = sizeof(value);
    NTSTATUS status = WhQueryValue(key, name, &type, &value, &bytes);
    if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL)
        return STATUS_SUCCESS;  /* The value exists. Its contents are irrelevant here. */
    return status;
}

static NTSTATUS readMicrosoftKmdfImage(const char *name, BOOLEAN library, BOOLEAN required,
    WH_KMDF_IMAGE *image, BOOLEAN *verify)
{
    static const PCWSTR fields[2][3] = {
        { WKWDFX_WIDE_NAME(WKWDFX_NT_ENTRY_NAME), WKWDFX_WIDE_NAME(WKWDFX_NT_SIZE_NAME),
          WKWDFX_WIDE_NAME(WKWDFX_NT_HASH_NAME) },
        { WKWDFX_WIDE_NAME(WKWDFX_NT_LIB_ENTRY_NAME), WKWDFX_WIDE_NAME(WKWDFX_NT_LIB_SIZE_NAME),
          WKWDFX_WIDE_NAME(WKWDFX_NT_LIB_HASH_NAME) }
    };
    ULONG type, bytes, i;
    UNICODE_STRING path;
    HANDLE key;
    NTSTATUS status, detail, results[3];
    BOOLEAN valid = TRUE;

    *verify = FALSE;
    RtlInitUnicodeString(&path, WKWDFX_NT_KEY_W);
    status = WhOpenServiceKey(&key, &path);
    detail = status;
    if (NT_SUCCESS(status)) {
        status = probeKmdfValue(key, WKWDFX_WIDE_NAME(WKWDFX_PENDING_NAME));
        if (status != STATUS_OBJECT_NAME_NOT_FOUND) {
            ZwClose(key);
            WhLog("host: %s: System KMDF transaction present or unreadable (status %08x)\n", name, status);
            return STATUS_DEVICE_NOT_READY;
        }
        detail = STATUS_INVALID_IMAGE_FORMAT;
        for (i = 0; i < 3; ++i) {
            PVOID data = i == 0 ? (PVOID)&image->EntryRva :
                i == 1 ? (PVOID)&image->Size : (PVOID)image->Hash;
            ULONG expected = i == 2 ? sizeof(image->Hash) : sizeof(ULONG);
            bytes = expected;
            results[i] = WhQueryValue(key, fields[library][i], &type, data, &bytes);
            if (!NT_SUCCESS(results[i]) && results[i] != STATUS_OBJECT_NAME_NOT_FOUND &&
                detail == STATUS_INVALID_IMAGE_FORMAT) detail = results[i];
            if (!NT_SUCCESS(results[i]) || bytes != expected ||
                type != (ULONG)(i == 2 ? REG_BINARY : REG_DWORD)) valid = FALSE;
        }
        if (valid && image->Size > WH_MAX_IMAGE_SIZE) {
            ZwClose(key);
            WhLog("host: %s: System KMDF image size %u exceeds loader limit %u (status %08x)\n",
                name, image->Size, (ULONG)WH_MAX_IMAGE_SIZE, STATUS_INVALID_IMAGE_FORMAT);
            return STATUS_INVALID_IMAGE_FORMAT;
        }
        if (valid && WkWdfImageMetadataValid(image->EntryRva, image->Size)) {
            ZwClose(key);
            *verify = TRUE;
            return STATUS_SUCCESS;
        }
        /* Each load validates its own triplet. Other rows matter here only
         * to distinguish a partial protected record from a legacy pair. */
        if (!required && results[0] == STATUS_OBJECT_NAME_NOT_FOUND &&
            results[1] == STATUS_OBJECT_NAME_NOT_FOUND && results[2] == STATUS_OBJECT_NAME_NOT_FOUND) {
            status = probeKmdfValue(key, WKWDFX_WIDE_NAME(WKWDFX_FILES_NAME));
            for (i = 0; i < 3 && status == STATUS_OBJECT_NAME_NOT_FOUND; ++i)
                status = probeKmdfValue(key, fields[!library][i]);
            if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
                ZwClose(key);
                return STATUS_SUCCESS;
            }
            if (!NT_SUCCESS(status)) detail = status;
        }
        ZwClose(key);
    } else if (!required && (status == STATUS_OBJECT_NAME_NOT_FOUND ||
                            status == STATUS_OBJECT_PATH_NOT_FOUND)) {
        return STATUS_SUCCESS;
    }
    WhLog("host: %s: invalid, incomplete or missing System KMDF image metadata (status %08x)\n", name, detail);
    return STATUS_INVALID_IMAGE_FORMAT;
}

/* The service path may be NT absolute, DOS absolute or relative to SystemRoot. */
static NTSTATUS kmdfLoaderPath(PCWSTR source, PWCHAR path, ULONG capacity)
{
    static const WCHAR leaf[] = L"wdfldr.sys";
    PCWSTR prefix = L"", literal = WhKmdfLiteralPath(source);
    ULONG length, base;

    if (!literal) return STATUS_NOT_SUPPORTED;
    length = (ULONG)WhWcsLen(literal);
    if (literal != source) prefix = L"\\SystemRoot\\";
    else if (length >= 3 && literal[1] == L':' && literal[2] == L'\\') prefix = L"\\DosDevices\\";
    else if (literal[0] != L'\\') prefix = L"\\SystemRoot\\";
    source = literal;
    if (!length || source[length - 1] == L'\\') return STATUS_INVALID_IMAGE_FORMAT;
    while (length && source[length - 1] != L'\\') --length;
    base = (ULONG)WhWcsLen(prefix);
    if (base + length + sizeof(leaf) / sizeof(WCHAR) > capacity)
        return STATUS_INVALID_IMAGE_FORMAT;
    WhWcsCopy(path, prefix, capacity);
    WhCopy(path + base, source, length * sizeof(WCHAR));
    base += length;
    WhWcsCopy(path + base, leaf, capacity - base);
    return STATUS_SUCCESS;
}

static NTSTATUS loadMicrosoftKmdfLoader(const char *dll, PWCHAR path, ULONG capacity,
    WH_MODULE **module, NTSTATUS previous, BOOLEAN *absent)
{
    WCHAR source[260];
    HANDLE key;
    BOOLEAN recorded, missing;
    UNICODE_STRING u;
    NTSTATUS status;

    RtlInitUnicodeString(&u, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wdf01000");
    if (!NT_SUCCESS(WhOpenServiceKey(&key, &u))) return previous;
    recorded = readKmdfPath(key, source, sizeof(source) / sizeof(source[0]));
    ZwClose(key);
    *absent = FALSE;
    status = recorded ? kmdfLoaderPath(source, path, capacity) : STATUS_INVALID_IMAGE_FORMAT;
    if (status == STATUS_NOT_SUPPORTED) {
        WhLog("host: %s: unsupported variable or invalid SystemRoot suffix in System Wdf01000 ImagePath\n", dll);
        return STATUS_INVALID_IMAGE_FORMAT;
    }
    if (!NT_SUCCESS(status)) {
        WhLog("host: %s: invalid or missing System Wdf01000 ImagePath\n", dll);
        return status;
    }
    RtlInitUnicodeString(&u, path);
    status = loadImage(&u, dll, module, TRUE, FALSE, FALSE, &missing, TRUE);
    *absent = missing;
    return missing ? previous : status;
}

/* The second folder is tried after any failure for ordinary libraries, but
 * only after absence for usbd.sys (record 0024). Preserve the first refusal
 * if neither attempt loads the library. */
typedef NTSTATUS (NTAPI *DLLINIT)(PUNICODE_STRING);

static NTSTATUS callDllInitOnPath(DLLINIT init, PUNICODE_STRING service)
{
    NTSTATUS status;
    BOOLEAN marked = WhHostOutsideBegin();
    __try {
        status = init(service);
    } __finally {
        WhHostOutsideEnd(marked);
    }
    return status;
}

static NTSTATUS callDllInit(DLLINIT init)
{
    return callDllInitOnPath(init, &WhHostRegistryPath);
}

#ifndef WH_LINK_HOST_TEST
/* The own route's host table (record 0101, section 9; wkwdfldr.h), given to
 * the mapped WDFLDR.SYS after its DllInitialize and before any client can
 * bind: the private library is then loaded by the host at every WDM level,
 * independent of how the loader's ZwLoadDriver import is bound.
 * PASSIVE_LEVEL: WdfLdrQueryInterface refuses the host type above it
 * (wdfldr.c:1461). */
typedef NTSTATUS (NTAPI *WDFLDR_QUERY)(PWK_WDFLDR_HOST_INTERFACE);

static NTSTATUS giveOwnHostTable(WH_MODULE *m)
{
    static const GUID type = WK_WDFLDR_HOST_GUID_INIT;
    WK_WDFLDR_HOST_INTERFACE table;
    WDFLDR_QUERY query = (WDFLDR_QUERY)WhModuleExport(m, "WdfLdrQueryInterface", 0, FALSE);
    NTSTATUS status = STATUS_PROCEDURE_NOT_FOUND;
    BOOLEAN marked;
    if (query) {
        table.InterfaceType = &type;
        table.InterfaceSize = sizeof(table);
        table.Host.LoadImage = WhKmdfOwnLoadImage;
        table.Host.UnloadImage = NULL;
        marked = WhHostOutsideBegin();
        __try {
            status = query(&table);
        } __finally {
            WhHostOutsideEnd(marked);
        }
    }
    WhLog("host: WDFLDR.SYS: own library table returned %x\n", status);
    return status;
}
#endif

static NTSTATUS loadDependency(const char *dll, PCUNICODE_STRING from, BOOLEAN driversFirst, BOOLEAN *absent)
{
    unsigned level = linkLevel, why = linkWhy, notes = linkNotes;
    WCHAR entry[WH_MAX_NAME];
    WCHAR beside[WH_KMDF_PATH_CAPACITY], drivers[280];
    UNICODE_STRING u;
    WH_MODULE *m;
    ULONG i, cut = 0, n;
    BOOLEAN firstAbsent = FALSE, ownLoaderPath = FALSE;
    NTSTATUS status, besideStatus = STATUS_SUCCESS;
    ULONG length;
    n = from->Length / 2u;
    /* The importing image's folder: up to its last backslash, over the whole
     * path; a folder and name that do not fit are refused (not absent), never
     * cut short into another folder (record 0024, section 3.1). */
    length = 0;
    while (dll[length]) ++length;
    {
        int fits;
        cut = WhDepFolderEnd((const unsigned short *)from->Buffer, n, length, 250, &fits);
        if (!fits) { besideStatus = STATUS_NAME_TOO_LONG; cut = 0; }
    }
    for (i = 0; i < cut; ++i) beside[i] = from->Buffer[i];
    /* A library answers for itself, from its own entry (its name without
     * the extension), the system-wide value or automatic: it inherits from
     * none of its users (design record 0006, section 3, point 5). */
    n = WhLibraryEntryLength(dll);
    for (i = 0; i < n && i < WH_MAX_NAME - 1; ++i) entry[i] = (WCHAR)dll[i];
    entry[i] = 0;
    WhLevelForImage(NULL, entry);
    for (i = 0; dll[i] && cut + i < 250; ++i) beside[cut + i] = (WCHAR)dll[i];
    beside[cut + i] = 0;
    WhWcsCopy(drivers, L"\\SystemRoot\\System32\\Drivers\\", 260);
    n = (ULONG)WhWcsLen(drivers);
    for (i = 0; dll[i] && n + i < 250; ++i) drivers[n + i] = (WCHAR)dll[i];
    drivers[n + i] = 0;
    RtlInitUnicodeString(&u, driversFirst ? drivers : beside);
    /* Keep exports private until initialization has succeeded. */
    *absent = FALSE;
    if (!WhStrICmp(dll, "wdfldr.sys") && WhKmdfBootRoute != WK_WDF_MICROSOFT) {
        ownLoaderPath = TRUE;
        status = WhKmdfOwnPath(FALSE, beside, sizeof(beside) / sizeof(beside[0]));
        if (NT_SUCCESS(status)) {
            RtlInitUnicodeString(&u, beside);
            status = loadImage(&u, dll, &m, TRUE, FALSE, TRUE, NULL, FALSE);
        }
        goto initialize;
    }
    if (!WhStrICmp(dll, "wdf01000.sys") && WhKmdfBootRoute != WK_WDF_MICROSOFT) {
        /* Only the private service may initialize and publish the library. */
        status = STATUS_DEVICE_NOT_READY;
        goto initialize;
    }
    if (!driversFirst && !NT_SUCCESS(besideStatus)) status = besideStatus;
    else status = loadImage(&u, dll, &m, TRUE, FALSE, FALSE, &firstAbsent, FALSE);
    if (!NT_SUCCESS(status) && (!driversFirst || firstAbsent)) {
        NTSTATUS first = status;
        RtlInitUnicodeString(&u, driversFirst ? beside : drivers);
        if (driversFirst && !NT_SUCCESS(besideStatus)) status = besideStatus;
        else status = loadImage(&u, dll, &m, TRUE, FALSE, FALSE, absent, FALSE);
        if (!NT_SUCCESS(status) && !firstAbsent) {
            status = first;
            *absent = FALSE;
        }
    }
    /* DEVICE_BUSY is a warning status and fails NT_SUCCESS. The name is
     * reserved while another mapping loads or retires, regardless of path. */
    if (!NT_SUCCESS(status) && status != STATUS_DEVICE_BUSY &&
        WhKmdfBootRoute == WK_WDF_MICROSOFT &&
        !WhStrICmp(dll, "wdfldr.sys"))
        status = loadMicrosoftKmdfLoader(dll, drivers, sizeof(drivers) / sizeof(drivers[0]),
            &m, status, absent);
initialize:
    if (NT_SUCCESS(status)) {
        PUNICODE_STRING service = &WhHostRegistryPath;
        NTSTATUS initStatus = STATUS_SUCCESS;
        DLLINIT init = (DLLINIT)WhModuleExport(m, "DllInitialize", 0, FALSE);
#ifndef WH_LINK_HOST_TEST
        UNICODE_STRING privatePath;
        if (WhKmdfBootRoute == WK_WDF_OWN && !WhStrICmp(dll, "wdfldr.sys")) {
            RtlInitUnicodeString(&privatePath, WK_WDFLDR_SERVICES L"WkWdfLdr");
            service = &privatePath;
            if (!init) status = STATUS_PROCEDURE_NOT_FOUND;
        }
#endif
        if (init) {
            initStatus = service == &WhHostRegistryPath ? callDllInit(init) :
                callDllInitOnPath(init, service);
            WhLog("host: %s: DllInitialize returned %x\n", dll, initStatus);
        }
        status = WhDepInitStatus(status, init != NULL, initStatus);
#ifndef WH_LINK_HOST_TEST
        if (NT_SUCCESS(status) && service == &privatePath && loaderMutexOverflow)
            status = STATUS_INSUFFICIENT_RESOURCES;
        if (NT_SUCCESS(status) && service == &privatePath) status = giveOwnHostTable(m);
#endif
        /* A failed initializer can have published callbacks into the
         * image. Leave its mapping resident and name reserved as busy. */
        if (NT_SUCCESS(status)) {
            KIRQL old;
            KeAcquireSpinLock(&WhGlobalLock, &old);
            /* Keep libraries for the host's lifetime: their imports and
             * callbacks have no rundown contract. */
            m->Pinned = TRUE;
            m->Loading = FALSE;
            KeReleaseSpinLock(&WhGlobalLock, old);
        }
    }
#ifndef WH_LINK_HOST_TEST
    /* The host's published state follows a failed own loader. A name
     * another load holds is not this load's failure. */
    if (ownLoaderPath && !NT_SUCCESS(status) && status != STATUS_DEVICE_BUSY &&
        WhKmdfBootRoute == WK_WDF_OWN)
        WhKmdfRouteRefused(status);
#else
    (void)ownLoaderPath;
#endif
    linkLevel = level;
    linkWhy = why;
    linkNotes = notes;
    return status;
}

/* Return the string only after finding its terminator in the mapped image.
 * Import-by-name RVAs include a two-byte hint before the name. */
static const char *importString(PUCHAR base, ULONG size, ULONG rva, ULONG hint)
{
    ULONG i;
    if (!imageSpan(size, rva, hint) || rva + hint == size) return NULL;
    rva += hint;
    for (i = rva; i < size; ++i)
        if (!base[i]) return (const char *)(base + rva);
    return NULL;
}

static BOOLEAN importThunks(PUCHAR base, ULONG size, PIMAGE_IMPORT_DESCRIPTOR d, ULONG *count)
{
    ULONG first = d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk;
    ULONG lookup = first, iat = d->FirstThunk;

    if (!lookup || !iat) return FALSE;
    *count = 0;
    while (imageSpan(size, lookup, sizeof(ULONG)) && imageSpan(size, iat, sizeof(ULONG))) {
        ULONG value = WhPeU32(base + lookup);
        if (!value) return TRUE;
        if (!(value & IMAGE_ORDINAL_FLAG32) && !importString(base, size, value, sizeof(USHORT)))
            return FALSE;
        ++*count;
        lookup += sizeof(ULONG);
        iat += sizeof(ULONG);
    }
    return FALSE;
}

static BOOLEAN importEnd(PIMAGE_IMPORT_DESCRIPTOR d)
{
    return !d->Name && !d->OriginalFirstThunk && !d->FirstThunk &&
           !d->TimeDateStamp && !d->ForwarderChain;
}

/* The SEH lookahead traverses all kernel imports. Validate the complete
 * directory before consulting it or loading any dependency. */
static BOOLEAN validImports(PUCHAR base, ULONG size, ULONG rva, ULONG bytes)
{
    if (!rva || !imageSpan(size, rva, bytes)) return FALSE;
    while (bytes >= sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        PIMAGE_IMPORT_DESCRIPTOR d = (PIMAGE_IMPORT_DESCRIPTOR)(base + rva);
        ULONG count;
        if (importEnd(d)) return TRUE;
        if (!d->Name || !importString(base, size, d->Name, 0) || !importThunks(base, size, d, &count))
            return FALSE;
        bytes -= sizeof(*d);
        rva += sizeof(*d);
    }
    return FALSE;
}

/* Each name of an import descriptor whose module gives none, logged as the
 * linker logs a name not found, so that a missing dependency's names are
 * listed as a missing kernel name is. The count logged. */
static ULONG unlinkedNames(WH_MODULE *module, const char *dll, PULONG lookup)
{
    ULONG count = 0;
    for (; *lookup; ++lookup, ++count) {
        if (*lookup & IMAGE_ORDINAL_FLAG32) WhLog("host: %s: unresolved %s!#%u\n", module->Name, dll, (unsigned)(*lookup & 0xffff));
        else WhLog("host: %s: unresolved %s!%s\n", module->Name, dll, (const char *)(module->Base + *lookup + 2));
    }
    return count ? count : 1;
}

/* An unreviewed interface can publish work, timers, DPCs, threads, or
 * callbacks. Only the work-item wrappers have a matching rundown here. */
static BOOLEAN trackedWorkImport(const char *dll, const char *name)
{
    return (BOOLEAN)(!WhStrICmp(dll, "ntoskrnl.exe") &&
        (!WhStrICmp(name, "IoAllocateWorkItem") || !WhStrICmp(name, "IoQueueWorkItem") ||
         !WhStrICmp(name, "IoFreeWorkItem") || !WhStrICmp(name, "IoSizeofWorkItem") ||
         !WhStrICmp(name, "IoInitializeWorkItem") || !WhStrICmp(name, "IoUninitializeWorkItem") ||
         !WhStrICmp(name, "IoQueueWorkItemEx") || !WhStrICmp(name, "IoTryQueueWorkItem")));
}

/* Record 0090, section 3.24 and the IEEE 1394 ruling. Some minidrivers,
 * including avcaudio, send transport requests through the device stack
 * without importing anything from the bus driver. */
static BOOLEAN refuse1394(const char *image, const char *name)
{
    static const char *const drivers[] = {
        "1394bus.sys", "1394ohci.sys", "61883.sys", "avcaudio.sys",
        "avcstrm.sys", "avc.sys", "msdv.sys", "ohci1394.sys", "sonydcam.sys"
    };
    unsigned i;
    for (i = 0; i < sizeof(drivers) / sizeof(drivers[0]); ++i) {
        if (!WhStrICmp(name, drivers[i])) {
            WhLog("host: %s: refused %s (IEEE 1394/AV/C transport unavailable)\n", image, name);
            return TRUE;
        }
    }
    return FALSE;
}

static NTSTATUS link(WH_MODULE *module, PIMAGE_NT_HEADERS nt, PCUNICODE_STRING path,
    BOOLEAN kmdfLibrary, BOOLEAN ownLoader)
{
    PIMAGE_DATA_DIRECTORY dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    /* This project's STREAM.SYS, known by its mark and not by its name alone,
     * gets the host's MmProbeAndLockPages, which returns with the MDL not
     * locked where the kernel's raised; every other image keeps the
     * kernel's (design record 0033, section 3.10; hpure.h). */
    PIMAGE_DATA_DIRECTORY exports = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    BOOLEAN streamLock = WhStreamLockImage(module->Name, module->Base, exports->Size ? exports->VirtualAddress : 0) != 0;
    BOOLEAN versionScope = WhNtVersion < 0x0500 && WhVersionScope(module->Name) != 0;
    BOOLEAN nativeZwDriverServices = WhUseNativeZwDriverServices(WhNtVersion,
        WhApproximate600 && WhSystemLevel == WH_LEVEL_600, versionScope) != 0;
    PUCHAR base = module->Base;
    ULONG size = module->Size, rva = dir->VirtualAddress, bytes = dir->Size;
    ULONG missing = 0;
    NTSTATUS refusal = STATUS_SUCCESS;
    /* An image built for _except_handler3, in any descriptor of the
     * kernel's, is given the host's whole set of the compiler's handlers in
     * every one; any other keeps the kernel's own (design record 0007,
     * section 4a; hpure.h). */
    BOOLEAN imageSeh3, usbdTable = FALSE;
#ifndef WH_LINK_HOST_TEST
    BOOLEAN loaderEvent = WhKmdfOwnLoaderNeedsEvent(WhNtVersion, ownLoader) != 0;
#else
    (void)ownLoader;
#endif
    if (!rva && !bytes) return STATUS_SUCCESS;
#ifndef WH_LINK_HOST_TEST
    /* The event alone would not give the mutex's APC exclusion. */
    if (loaderEvent && !kmdfLoaderRegion()) {
        WhLog("host: %s: own KMDF route refused: no verified critical-region routine on kernel %x for the loader's mutex\n",
              module->Name, WhNtVersion);
        return STATUS_NOT_SUPPORTED;
    }
#endif
    if (!validImports(base, size, rva, bytes)) return STATUS_INVALID_IMAGE_FORMAT;
    {
        ULONG offset;
        for (offset = 0; offset < bytes; offset += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
            PIMAGE_IMPORT_DESCRIPTOR d = (PIMAGE_IMPORT_DESCRIPTOR)(base + rva + offset);
            if (importEnd(d)) break;
            if (refuse1394(module->Name, (const char *)(base + d->Name))) return STATUS_NOT_SUPPORTED;
        }
    }
    imageSeh3 = WhSehImageImports(base, rva) != 0;
    for (; bytes >= sizeof(IMAGE_IMPORT_DESCRIPTOR);
         rva += sizeof(IMAGE_IMPORT_DESCRIPTOR), bytes -= sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        PIMAGE_IMPORT_DESCRIPTOR d = (PIMAGE_IMPORT_DESCRIPTOR)(base + rva);
        const char *dll;
        PULONG lookup, iat;
        ULONG count, dllEnd;
        WH_MODULE *target = NULL;
        BOOLEAN fileFirst, ksModule, virtualModule;
        BOOLEAN seh3, absent = FALSE;
        NTSTATUS status = STATUS_SUCCESS;

        if (importEnd(d)) {
            if (!NT_SUCCESS(refusal)) return refusal;
            return missing ? STATUS_PROCEDURE_NOT_FOUND : STATUS_SUCCESS;
        }
        /* An earlier IAT may overlap this descriptor or its thunks. Recheck
         * the metadata before using it and keep this DLL name intact. */
        if (!d->Name || !(dll = importString(base, size, d->Name, 0)) ||
            !importThunks(base, size, d, &count))
            return STATUS_INVALID_IMAGE_FORMAT;
        dllEnd = d->Name + (ULONG)WhStrLen(dll) + 1;
        if (count && d->FirstThunk < dllEnd && d->Name < d->FirstThunk + count * sizeof(ULONG))
            return STATUS_INVALID_IMAGE_FORMAT;
        lookup = (PULONG)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        iat = (PULONG)(base + d->FirstThunk);
        fileFirst = WhDepFileFirst(dll) && WhHookedModule(dll) == NULL;
        /* Hosted NT takes KS from WDMHOST alone (records 0024 and 0050).
         * A loaded KS image cannot supply a deferred AVStream routine. */
        ksModule = !WhStrICmp(dll, "ks.sys");
        virtualModule = !WhStrICmp(dll, "portcls.sys") || ksModule ||
                        !WhStrICmp(dll, "ntoskrnl.exe") || !WhStrICmp(dll, "hal.dll") ||
                        WhHookedModule(dll) != NULL;
        if (!virtualModule) {
            /* An aliased import opens its rdc-prefixed stand-in first, then
             * the import name (kernel/wkalias.h; RDCCNG.SYS for cng.sys). */
            const char *file = WhDependencyFile(dll), *held = heldDependency(dll);
            target = held ? WhFindModule(held) : WhFindDependency(dll);
            if (!target && held) {
                /* The pair's module is loading or retiring: refused, as
                 * one of the same name is, never a second provider. */
                status = STATUS_DEVICE_BUSY;
                absent = FALSE;
            } else if (!target) {
                status = loadDependency(file, path, fileFirst, &absent);
                if (NT_SUCCESS(status)) target = WhFindModule(file);
                else if (file != dll && absent) {
                    status = loadDependency(dll, path, fileFirst, &absent);
                    if (NT_SUCCESS(status)) target = WhFindModule(dll);
                }
            }
        }
        if (!virtualModule && !target) {
            if (fileFirst && absent) {
                usbdTable = TRUE;
                WhLog("host: %s: no %s file; the host's own routines answer\n", module->Name, dll);
            } else {
                if (absent) {
                    WhLog("host: %s: dependency %s not found\n", module->Name, dll);
                } else {
                    WhLog("host: %s: dependency %s refused (%x)\n", module->Name, dll, status);
                    if (NT_SUCCESS(refusal)) refusal = status;
                }
                missing += unlinkedNames(module, dll, lookup);
                continue;
            }
        }
        if (!fileFirst && target && target->Hosted &&
            module->Why != WH_WHY_AUTOMATIC && module->Why != WH_WHY_CAP)
            WhLog("host: %s has a level of its own and imports %s, which answers for itself\n", module->Name, target->Name);
        seh3 = imageSeh3 && !target && !WhStrICmp(dll, "ntoskrnl.exe");
        for (; count; --count, ++lookup, ++iat) {
            ULONG value = *lookup;
            BOOLEAN byOrdinal = (value & IMAGE_ORDINAL_FLAG32) != 0;
            const char *name = NULL;
            PVOID address;

            if (!byOrdinal && (!value || !(name = importString(base, size, value, sizeof(USHORT)))))
                return STATUS_INVALID_IMAGE_FORMAT;
            if (byOrdinal || !trackedWorkImport(dll, name))
                module->WorkUnknown = TRUE;
            if (seh3 && !byOrdinal && (address = WhSehRoutine(name)) != NULL) {
                *iat = (ULONG)(ULONG_PTR)address;
                continue;
            }
            if (byOrdinal) {
                USHORT ordinal = (USHORT)(value & 0xffff);
                address = target ? WhModuleExportForLink(target, NULL, ordinal, TRUE, usbdTable) : NULL;
                if (!address) { WhLog("host: %s: unresolved %s!#%u\n", module->Name, dll, ordinal); ++missing; continue; }
            } else {
#ifndef WH_LINK_HOST_TEST
                if (loaderEvent && !target && !WhStrICmp(dll, "ntoskrnl.exe")) {
                    if (!WhStrICmp(name, "KeInitializeMutex")) {
                        *iat = (ULONG)(ULONG_PTR)kmdfLoaderInitializeMutex;
                        continue;
                    }
                    if (!WhStrICmp(name, "KeReleaseMutex")) {
                        *iat = (ULONG)(ULONG_PTR)kmdfLoaderReleaseMutex;
                        continue;
                    }
                    if (!WhStrICmp(name, "KeWaitForSingleObject")) {
                        *iat = (ULONG)(ULONG_PTR)kmdfLoaderWaitForSingleObject;
                        continue;
                    }
                }
#endif
                if (target)
                    address = WhModuleExportForLink(target, name, 0, FALSE, usbdTable);
                else if (fileFirst)
                    address = usbdImport(name, absent, TRUE);
                else
                    address = hostedImport(dll, name, usbdTable);
                if (!address && !target) address = WhKmdfImportFallback(dll, name, kmdfLibrary);
                if (!address) {
                    WhLog("host: %s: unresolved %s!%s\n", module->Name, dll, name);
#ifndef WH_LINK_HOST_TEST
                    if (kmdfLibrary && !target && !WhStrICmp(dll, "ntoskrnl.exe") &&
                        (!WhStrICmp(name, "KeFlushQueuedDpcs") ||
                         !WhStrICmp(name, "KeSetTargetProcessorDpc")) && !WhKmdfDpcCapable()) {
                        ULONG processor;
                        int smp = WhSmpFlushState(&processor);
                        WhLog("host: %s: KMDF library refused: KeFlushQueuedDpcs needs a read processor mask, and on a multiprocessor NT 3.1 or 3.50 the verified per-processor flush: %s (active processors %x, processor %u)\n",
                              module->Name, Wh600KmdfDpcCause(WhActiveProcessorMask(NULL), smp),
                              WhActiveProcessorMask(NULL), processor);
                    }
#endif
                    ++missing;
                    continue;
                }
                if (!target && !WkXpDataSize(name, sameDataImport) &&
                    !(sameDataImport(dll, "ntoskrnl.exe") && sameDataImport(name, "SeExports")))
                    address = WhPortWrap(name, address);
                /* Bound to the routine of the image's level (record 0006). */
                if (!target && !WhStrICmp(dll, "ntoskrnl.exe") && !WhStrICmp(name, "IoIsWdmVersionAvailable"))
                    address = WhLevelRoutine(module->Level);
                /* Some function drivers use the Zw address to find the kernel image. */
                if (nativeZwDriverServices && !target && !WhStrICmp(dll, "ntoskrnl.exe") &&
                    (!WhStrICmp(name, "ZwLoadDriver") || !WhStrICmp(name, "ZwUnloadDriver"))) {
                    PVOID native = WhDirectKernelRoutine(name);
                    if (native) address = native;
                }
                if (versionScope && !target && !WhStrICmp(dll, "ntoskrnl.exe")) {
                    if (!WhStrICmp(name, "PsGetVersion"))
                        address = WhBindWdfLdrPsGetVersion(address);
                    /* Keep the selected host provider's status and other output fields.
                     * Only a successful answer from a host provider reports 5.0 here. */
                    else if (!WhStrICmp(name, "RtlGetVersion")) {
                        if (address == (PVOID)WhRtlGetVersion600)
                            address = (PVOID)WhWdfLdrRtlGetVersion;
                        else if (address == WhWdfXpVersionFallback())
                            address = (PVOID)WhWdfLdrBasicRtlGetVersion;
                        else if (address == WhXpVersionFallback())
                            address = (PVOID)WhWdfLdrXpRtlGetVersion;
                    }
                }
#ifndef WH_LINK_HOST_TEST
                if (kmdfLibrary && !target && !WhStrICmp(dll, "ntoskrnl.exe") &&
                    !WhStrICmp(name, "MmGetSystemRoutineAddress"))
                    address = (PVOID)kmdfLibrarySystemRoutine;
#endif
                if (streamLock && !target && !WhStrICmp(dll, "ntoskrnl.exe") && !WhStrICmp(name, "MmProbeAndLockPages")) {
                    address = (PVOID)WhStreamProbeAndLock;
                    WhLog("host: %s: MmProbeAndLockPages linked to the host's, under an exception frame\n", module->Name);
                }
            }
            *iat = (ULONG)(ULONG_PTR)address;
        }
    }
    return STATUS_INVALID_IMAGE_FORMAT;
}

static BOOLEAN kmdfImageName(const char *name)
{
    return !WhStrICmp(name, "wdfldr.sys") || !WhStrICmp(name, "wdf01000.sys");
}

static NTSTATUS checkKmdfImagePath(PCUNICODE_STRING path, const char *name,
    BOOLEAN kmdfLibrary, BOOLEAN ownLoader)
{
    WCHAR expected[280];
    char leaf[WH_MAX_NAME];
    UNICODE_STRING privatePath;
    NTSTATUS status;

    if (WhKmdfBootRoute == WK_WDF_MICROSOFT) return STATUS_SUCCESS;
    if (!kmdfLibrary && !ownLoader) {
        baseName(leaf, path->Buffer, path->Length / sizeof(WCHAR));
        return kmdfImageName(leaf) || kmdfImageName(name) ?
            STATUS_DEVICE_NOT_READY : STATUS_SUCCESS;
    }
    status = WhKmdfOwnPath(kmdfLibrary, expected, sizeof(expected) / sizeof(expected[0]));
    if (!NT_SUCCESS(status)) return status;
    RtlInitUnicodeString(&privatePath, expected);
    return RtlEqualUnicodeString(path, &privatePath, TRUE) ?
        STATUS_SUCCESS : STATUS_INVALID_IMAGE_FORMAT;
}

static NTSTATUS loadImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out,
    BOOLEAN fresh, BOOLEAN kmdfLibrary, BOOLEAN ownLoader, BOOLEAN *absent,
    BOOLEAN requireKmdfRecord)
{
    PVOID file;
    ULONG size, imageSize, i, ntOffset, sectionOffset, headersSize;
    PIMAGE_DOS_HEADER dos;
    PIMAGE_NT_HEADERS nt, mapped;
    PIMAGE_SECTION_HEADER section;
    PUCHAR image;
    WH_MODULE *module;
    NTSTATUS status;
    KIRQL old;
    WH_KMDF_IMAGE kmdfImage;
    BOOLEAN verify = FALSE;
    *out = NULL;
    if (absent) *absent = FALSE;
    if (refuse1394(name, name)) return STATUS_NOT_SUPPORTED;
    status = checkKmdfImagePath(path, name, kmdfLibrary, ownLoader);
    if (!NT_SUCCESS(status)) return status;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    module = findModule(name);
    if (module && !fresh && !module->Retiring && !module->Loading) {
        if (module->Hosted) module->Pinned = TRUE;
        *out = module;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (module) {
        if (*out) return STATUS_SUCCESS;
        return kmdfLibrary ? STATUS_IMAGE_ALREADY_LOADED : STATUS_DEVICE_BUSY;
    }
    status = WhReadFile(path, &file, &size, absent);
    if (!NT_SUCCESS(status)) { WhLog("host: cannot read %wZ (%x)\n", path, status); return status; }
    if (WhKmdfBootRoute == WK_WDF_OWN && (kmdfLibrary || ownLoader)) {
        status = WhKmdfOwnVerify(kmdfLibrary, file, size);
        if (!NT_SUCCESS(status)) goto done;
    }
    if (WhKmdfBootRoute == WK_WDF_MICROSOFT && (kmdfLibrary || kmdfImageName(name))) {
        BOOLEAN library = (BOOLEAN)(kmdfLibrary || !WhStrICmp(name, "wdf01000.sys"));
        status = readMicrosoftKmdfImage(name, library, requireKmdfRecord, &kmdfImage, &verify);
        if (!NT_SUCCESS(status)) goto done;
        if (verify) {
            UCHAR hash[32];
            WkSha256(file, size, hash);
            if (RtlCompareMemory(hash, kmdfImage.Hash, sizeof(hash)) != sizeof(hash)) {
                WhLog("host: %s: System KMDF image hash mismatched (%wZ)\n", name, path);
                status = (NTSTATUS)0xc0000428L;    /* STATUS_INVALID_IMAGE_HASH */
                goto done;
            }
        }
    }
    status = STATUS_INVALID_IMAGE_FORMAT;
    dos = file;
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE) goto done;
    ntOffset = (ULONG)dos->e_lfanew;
    if (ntOffset > size || sizeof(*nt) > size - ntOffset) goto done;
    nt = (PIMAGE_NT_HEADERS)((PUCHAR)file + ntOffset);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->FileHeader.SizeOfOptionalHeader < sizeof(nt->OptionalHeader)) goto done;
    headersSize = nt->OptionalHeader.SizeOfHeaders;
    sectionOffset = ntOffset + FIELD_OFFSET(IMAGE_NT_HEADERS, OptionalHeader);
    if (headersSize > size || sectionOffset > headersSize ||
        nt->FileHeader.SizeOfOptionalHeader > headersSize - sectionOffset) goto done;
    sectionOffset += nt->FileHeader.SizeOfOptionalHeader;
    if (nt->FileHeader.NumberOfSections > (headersSize - sectionOffset) / sizeof(*section)) goto done;
    imageSize = nt->OptionalHeader.SizeOfImage;
    if (verify &&
        (kmdfImage.EntryRva != nt->OptionalHeader.AddressOfEntryPoint ||
         kmdfImage.Size != imageSize)) {
        WhLog("host: %s: System KMDF PE metadata mismatched (%wZ)\n", name, path);
        goto done;
    }
    if (!imageSize || imageSize > WH_MAX_IMAGE_SIZE || headersSize > imageSize) goto done;
    imageSize = (imageSize + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    image = WhAlloc(NonPagedPool, imageSize);
    if (!image) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    WhCopy(image, file, headersSize);
    section = (PIMAGE_SECTION_HEADER)((PUCHAR)file + sectionOffset);
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG raw = section->SizeOfRawData, virt = section->Misc.VirtualSize ? section->Misc.VirtualSize : raw;
        if (section->VirtualAddress > imageSize || virt > imageSize - section->VirtualAddress) goto bad;
        if (raw && (section->PointerToRawData > size || raw > size - section->PointerToRawData)) goto bad;
        if (raw > virt) raw = virt;
        if (raw) WhCopy(image + section->VirtualAddress, (PUCHAR)file + section->PointerToRawData, raw);
    }
    mapped = (PIMAGE_NT_HEADERS)(image + dos->e_lfanew);
    status = relocate(image, mapped, imageSize);
    if (!NT_SUCCESS(status)) goto bad;
    /* A circular import must not retain an export from a partial link. */
    module = addModule(name, image, imageSize, TRUE, TRUE);
    if (!module) { status = STATUS_INSUFFICIENT_RESOURCES; goto bad; }
    status = link(module, mapped, path, kmdfLibrary, ownLoader);
    if (!NT_SUCCESS(status)) {
        unlinkModule(module);
        WhFree(module);
        goto bad;
    }
    if (!fresh) {
        KeAcquireSpinLock(&WhGlobalLock, &old);
        module->Loading = FALSE;
        KeReleaseSpinLock(&WhGlobalLock, old);
    }
    WhLog("host: mapped %s at %p (%u bytes, alignment %x/%x)\n", name, image, imageSize,
          nt->OptionalHeader.SectionAlignment, nt->OptionalHeader.FileAlignment);
    WhLog("host: loaded %s from %wZ (%u file bytes)\n", name, path, size);
    *out = module;
    goto done;
bad:
    WhFree(image);
done:
    WhFree(file);
    return status;
}

/* An export driver of an aliased pair (RDCCNG.SYS, and the cng.sys it
 * answers for; kernel/wkalias.h, design record 0116) is linked to imports
 * alone, so that both names keep one provider: it is never loaded as a
 * configured driver. */
static BOOLEAN aliasedExportDriver(const char *name)
{
    if (!WkAliasPartner(name)) return FALSE;
    WhLog("host: %s is an export driver, linked to imports alone: not loaded as a driver\n", name);
    return TRUE;
}

NTSTATUS WhLoadImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out)
{
    if (aliasedExportDriver(name)) { *out = NULL; return STATUS_NOT_SUPPORTED; }
    return loadImage(path, name, out, FALSE, FALSE, FALSE, NULL, FALSE);
}

/* Reserve the name and keep exports private until DriverEntry succeeds.
 * A failed entry can leave the reservation and mapping resident. */
NTSTATUS WhLoadFreshImage(PCUNICODE_STRING path, const char *name, WH_MODULE **out,
    BOOLEAN kmdfLibrary)
{
    if (aliasedExportDriver(name)) { *out = NULL; return STATUS_NOT_SUPPORTED; }
    return loadImage(path, name, out, TRUE, kmdfLibrary, FALSE, NULL, FALSE);
}

#ifndef WH_LINK_HOST_TEST
PIMAGE_NT_HEADERS WhImageHeaders(PVOID base) { return headers(base); }
#endif
