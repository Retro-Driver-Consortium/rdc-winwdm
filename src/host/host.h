/* WINWDM driver host (WDMHOST.SYS) for native x86 NT 3.1 - 4.0.
 *
 * The host maps unmodified WDM .SYS images itself, resolves their imports
 * against the running NTOSKRNL/HAL and its own NTOSKRNL, HAL, PORTCLS, KS and
 * USBD emulation, and drives them through a small Plug and Play manager that
 * enumerates the PCI bus. */
#ifndef WINWDM_HOST_H
#define WINWDM_HOST_H

#define _KSDDK_
#include "../kernel/nt_legacy.h"
#include <stdarg.h>
#include <limits.h>
#include "../kernel/wkpe.h"
#include "htree.h"
#include "hdefer.h"
#include "hhold.h"
#include "wkaudpol.h"

#if defined(_MSC_VER)
/* Two kernel exports the 2000 DDK does not declare, as WDK 7.1 declares
 * them (inc/ddk/wdm.h, inc/ddk/ntddk.h). */
NTSYSAPI NTSTATUS NTAPI ZwDeleteValueKey(HANDLE KeyHandle, PUNICODE_STRING ValueName);
extern DECLSPEC_IMPORT PEPROCESS PsInitialSystemProcess;
#endif

/* The stdcall entry points of NT 3.1 - 4.0 instead of the DDK's macros. */
#undef KeRaiseIrql
#undef KeLowerIrql
#undef KeAcquireSpinLockAtDpcLevel
#undef KeReleaseSpinLockFromDpcLevel
NTHALAPI VOID NTAPI KeRaiseIrql(KIRQL level, PKIRQL previous);
NTHALAPI VOID NTAPI KeLowerIrql(KIRQL level);
NTKERNELAPI VOID NTAPI KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock);
NTKERNELAPI VOID NTAPI KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock);

#define WH_TAG_PDO 0x4f44504bUL        /* 'KPDO' */
#define WH_TAG_CONTROL 0x4c43484bUL    /* 'KHCL' */
#define WH_MAX_NAME 64

/* Cm callbacks observe only hosted images calling the bound Zw/Rtl
 * registry names, not system-wide registry activity (0040, 4.6). */
typedef struct {
    const char *Name;
    PVOID Address;
} WH_EXPORT;

#include "hunload.h"

typedef struct WH_MODULE {
    struct WH_MODULE *Next;
    char Name[WH_MAX_NAME];            /* lower-case base name */
    PUCHAR Base;
    ULONG Size;
    PVOID Allocation;                  /* host-mapped images only */
    BOOLEAN Hosted, Pinned, Retiring, Loading, WorkUnknown;
    /* The level its IoIsWdmVersionAvailable import is bound to, and why
     * (design record 0006, section 3; htree.h's WH_WHY_ and WH_NOTE_). */
    USHORT Level;
    UCHAR Why, Notes;
} WH_MODULE;

typedef struct WH_DRIVER {
    struct WH_DRIVER *Next;
    WCHAR Service[WH_MAX_NAME];        /* name of the configuration subkey */
    UNICODE_STRING RegistryPath;       /* passed to DriverEntry */
    UNICODE_STRING DriverName;         /* \Driver\<name> */
    WH_MODULE *Image;
    PDRIVER_OBJECT Object;             /* host-made driver object */
    PVOID ObjectBlock;
    PWCHAR HardwareIds;                /* REG_MULTI_SZ, upper case */
    ULONG Devices;
    NTSTATUS Status;                   /* written to HostStatus once every stack is started */
    WH_UNLOAD Unload;
    WH_UNLOAD_RUNDOWN Rundown;         /* under WhGlobalLock */
    ULONG Registrations;               /* under WhGlobalLock */
    BOOLEAN InboundAttachment;         /* no ownership contract for the consumer */
    BOOLEAN CanAdd;                    /* retained when the mapping is gone */
    BOOLEAN ReloadRequested;          /* under WhGlobalLock */
    BOOLEAN Ready;                     /* its entry point returned success: it may be matched (record 0035) */
    BOOLEAN KmdfLibrary;               /* loaded on demand through the Services key */
    struct WH_EXTENSION *Extensions;
    volatile long BootScsiPort;        /* created a numbered SCSI port */
    volatile long ShutdownStorageRole; /* this driver made a SCSI port or boot provider */
} WH_DRIVER;

typedef struct WH_EXTENSION {
    struct WH_EXTENSION *Next;
    PVOID Id;
    ULONG Size;
    /* driver data follows */
} WH_EXTENSION;

/* Device extension of the PCI physical device objects the host creates. */
typedef struct WH_PDO {
    ULONG Tag;
    ULONG Index;
    ULONG Bus, Slot, Function;
    BOOLEAN Legacy;                    /* config mechanism 1 without a PCI HAL handler */
    INTERFACE_TYPE Interface;          /* for HAL translation and DMA adapters */
    UCHAR Config[256];
    PCM_RESOURCE_LIST Raw, Translated;
    ULONG ResourceBytes;
    WCHAR HardwareIds[256];
    WCHAR CompatibleIds[128];
    WCHAR InstanceId[16];
    WCHAR Location[64];
    WCHAR Name[32];                    /* \Device\WdmPdoN */
    WCHAR AddRegId[96];                /* Drivers\<svc>\AddReg subkey used for this device */
    WCHAR Link[32];                    /* \DosDevices\WDMPDON */
    WH_DRIVER *Driver;
    PDEVICE_OBJECT Self;
    BOOLEAN Started;
    BOOLEAN DeletePending;             /* a held deletion the table had no room for (hbus.c) */
    DEVICE_POWER_STATE Power;
    ULONG UsbId;                       /* a USB device of WINUSB (husb.c), 0: a PCI function */
    PVOID Usb;                         /* husb.c's state of that device */
    struct WH_USB_COMPOSITE_FUNCTION *UsbFunction; /* hosted controller function PDO */
    struct WH_NODE *Node;              /* its node in the host's device tree (hbus.c) */
    /* A function a bridge's filter published (design record 0037): its
     * publication and its bridge, under hpnp.c's publication lock. */
    WH_PUB_ENTRY Pub;
    struct WH_PDO *Bridge;
    ULONG TunnelGrant;                 /* private grant on the walked bridge */
    ULONG TunnelIdentity;
    ULONG PublishedGrant;              /* grant used to publish this PDO */
} WH_PDO;

/* A node of the host's device tree (hbus.c, design record 0003): one for
 * every physical device object the host knows, whether the host made it
 * (a PCI function, a WINUSB device) or a hosted bus driver reported it in
 * its bus relations. The PnP manager's services on a PDO (properties,
 * registry keys, device interfaces, power state) read the node, so they work
 * on a hosted driver's own children as on the host's PCI PDOs. */
#define WH_NODE_ADDED 0                /* known, no stack started */
#define WH_NODE_STARTED 1
#define WH_NODE_STOPPED 2
#define WH_NODE_SURPRISE 3             /* surprise-removed, REMOVE not yet sent */
#define WH_NODE_REMOVED 4              /* removed on request; kept so it is not enumerated again */
#define WH_NODE_FAILED 5               /* AddDevice or START failed */
#define WH_NODE_NODRIVER 6             /* no hosted driver for its IDs */
#define WH_MAX_FILTERS 4
#define WH_WAIT_SUBTREE 1              /* gone: the whole subtree, the node too, then forgotten */
#define WH_WAIT_BELOW 2                /* its children, then its own REMOVE; the node is kept */

typedef struct WH_NODE {
    struct WH_NODE *Parent, *Child, *Sibling, *NextAll;
    LONG Refs;                         /* the tree's, and each lookup's until released */
    BOOLEAN Gone;                      /* out of the tree, freed at the last release */
    UCHAR Wait;                        /* a removal held for open handles: WH_WAIT_* */
    UCHAR ShutdownProtected;           /* scratch for the shutdown walk under the PnP lock */
    UCHAR AfterState;                  /* WH_WAIT_BELOW: the node's state once removed */
    ULONG Number;                      /* as HOSTCTL tree shows it */
    ULONG State;
    PDEVICE_OBJECT Pdo;
    WH_PDO *HostPdo;                   /* the host's own PDO, NULL for a hosted driver's child */
    WH_DRIVER *Function;               /* NULL: no function driver (raw) */
    PDEVICE_OBJECT FunctionDevice;     /* the function AddDevice attachment, under treeLock */
    WH_DRIVER *Lower[WH_MAX_FILTERS], *Upper[WH_MAX_FILTERS];
    ULONG LowerCount, UpperCount;
    WH_UNLOAD_DEVICE Membership[2 * WH_MAX_FILTERS + 1];
    BOOLEAN ReloadWait;
    BOOLEAN RemoveComplete;            /* this stack's final REMOVE is done, written under treeLock */
    WH_DRIVER *AddRegDriver;           /* whose INF settings the device keys got */
    BOOLEAN Reported;                  /* in the parent's last bus relations */
    BOOLEAN UsbComposite;              /* its unclaimed USB PDO supplies function children */
    ULONG PnpState;                    /* last successful device-state query, PnP owner only */
    BOOLEAN StatePending;              /* PnP state to be queried, under treeLock */
    BOOLEAN EnumPending;               /* bus relations to be asked */
    BOOLEAN HaveCaps;
    BOOLEAN HaveBusInfo;
    DEVICE_POWER_STATE Power;
    DEVICE_CAPABILITIES Caps;
    GUID BusType;
    ULONG LegacyBus, BusNumber;
    WCHAR DeviceId[128];
    WCHAR HardwareIds[512];            /* REG_MULTI_SZ */
    WCHAR CompatibleIds[256];          /* REG_MULTI_SZ */
    WCHAR InstanceId[64];
    WCHAR Description[64];
    WCHAR Location[64];
    WCHAR Name[48];                    /* the PDO's object name, empty when it has none */
    WCHAR KeyPath[160];                /* its key under the host's Devices key; WhNodePublishKey alone writes it, once */
    BOOLEAN AttachmentKey;            /* the USB key lasts for this attachment */
    WCHAR AddRegId[96];                /* the ID whose INF settings were applied */
    BOOLEAN InterfacesReady;           /* started: their arrivals are told at once */
    BOOLEAN TargetLive;                /* started since its target registrations were last told of a removal */
} WH_NODE;

extern PDRIVER_OBJECT WhHostDriver;
extern volatile BOOLEAN WhShutdownBegun;
WH_DRIVER *WhHeldDrivers(void);         /* those loaded later, while they wait */
BOOLEAN WhHeldFor(PCWSTR ids);         /* a driver loaded later is the function driver for one of these IDs */
extern UNICODE_STRING WhHostRegistryPath;
extern WH_DRIVER *WhDrivers;
PIMAGE_NT_HEADERS WhImageHeaders(PVOID base);
void WhInitInterfaces(HANDLE root);
void WhRetireTransientInterfaces(WH_NODE *node);
void WhInterfaceLockInit(void);
NTSTATUS WhInterfaceLockAcquire(void);
void WhInterfaceLockRelease(void);
void WhDeleteInterfaceChildren(HANDLE entry);
void WhNoticesPending(void);
BOOLEAN WhNodeStarted(PCWSTR target, PVOID *owner);
extern ULONG WhNtVersion;              /* 0x0310, 0x0350, 0x0351, 0x0400 */

/* hlog.c */
void WhLog(const char *format, ...);
void WhLogV(const char *format, va_list args);
void WhLogKernelDebugger(const volatile BOOLEAN *enabled);
void WhLogInternalV(const char *format, va_list args);
ULONG WhLogExV(const char *prefix, ULONG component, ULONG level, const char *format, va_list args);
void WhLogInit(void);
NTSTATUS NTAPI WhDbgQueryDebugFilterState(ULONG component, ULONG level);
NTSTATUS NTAPI WhDbgSetDebugFilterState(ULONG component, ULONG level, BOOLEAN enabled);
void WhLogWide(const char *prefix, PCWSTR text, ULONG chars);

/* hload.c */
NTSTATUS WhFindSystemModules(PDRIVER_OBJECT self);
WH_MODULE *WhFindModule(const char *name);
PVOID WhHostedImageBase(PVOID address);
WH_MODULE *WhFindDependency(const char *dll);
PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal);
PVOID WhSystemData(const char *name, ULONG bytes);
PVOID WhKernelDataAt(ULONG rva, ULONG bytes);
extern const WH_EXPORT WhXpDataFallback[];
PVOID WhSystemRoutine(const char *name);
PVOID WhDirectKernelRoutine(const char *name);
/* The hosted S-list family's binding (hkernel2.c; record 0090, 3.2). */
VOID WhSListInitialize(VOID);
BOOLEAN WhXpSListLookup(const char *name, BOOLEAN beforeNative, PVOID *address);
/* KePulseEvent on NT 3.1 and 3.50 and KeFlushQueuedDpcs where the
 * kernel lacks them, at every reported level (record 0090, 3.3, 3.4). */
PVOID WhXpPulseEvent(void);
PVOID WhFlushQueuedDpcsRoutine(void);
BOOLEAN WhKmdfDpcCapable(void);
/* The per-processor flush of a multiprocessor NT 3.1 or 3.50 (hwdm600.c):
 * started once after the last step that can fail the host's load, its
 * state (WH600_SMP_*) with the processor that failed, and the processor
 * map KeGetCurrentProcessorNumber answers from once verified. */
void WhSmpFlushStart(void);
int WhSmpFlushState(ULONG *processor);
BOOLEAN WhSmpProcessorNumber(ULONG *number);
BOOLEAN WhKmdfOwnLoaderRegionReady(void);
BOOLEAN WhReadable(const VOID *address, ULONG bytes);
BOOLEAN WhHostedImageAddress(PVOID address);
NTSTATUS WhPostInSystem(void (*routine)(PVOID), PVOID argument);
NTSTATUS WhCallOnSystemCaller(NTSTATUS (*routine)(PVOID), PVOID context);
BOOLEAN WhHostOutsideBegin(void);
void WhHostOutsideEnd(BOOLEAN marked);
BOOLEAN WhHostOutside(void);
typedef NTSTATUS (NTAPI *WH_WAIT_HANDLE)(HANDLE, BOOLEAN, PLARGE_INTEGER);
NTSTATUS WhWaitForHandle(WH_WAIT_HANDLE wait, HANDLE handle);
NTSTATUS WhWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout);
NTSTATUS WhWaitHostLock(PKEVENT event, BOOLEAN allowFree, BOOLEAN tryOnly);
NTSTATUS WhCallDriver(PDEVICE_OBJECT device, PIRP irp);
void WhCompleteIrp(PIRP irp, CCHAR boost);
NTSTATUS WhRunInSystem(NTSTATUS (*action)(PVOID), PVOID context);
NTSTATUS WhRunInSystemWithCaller(NTSTATUS (*action)(PVOID), PVOID context);
NTSTATUS WhRunOnNewThread(NTSTATUS (*action)(PVOID), PVOID context);
/* What a call into the file system or a write to the registry must find
 * free of the kernel stack (design record 0204); an interface's
 * registration, a dozen such writes, asks for more and so moves once. */
#define WH_STACK_MARGIN 0x1800
#define WH_INTERFACE_STACK 0x2000
ULONG WhStackLeft(void);
NTSTATUS WhRunWithStack(NTSTATUS (*action)(PVOID), PVOID context, ULONG margin);
NTSTATUS WhRunOnNewThreadBounded(NTSTATUS (*action)(PVOID), PVOID context, ULONG seconds);
/* hnpxtimer.c (design record 0183) */
VOID WhNpxInit(PIMAGE_NT_HEADERS nt);
BOOLEAN WhNpxAvailable(VOID);
VOID WhTimerResInit(BOOLEAN systemReady);
VOID WhTimerResShutdown(VOID);
PVOID WhNpxTimerLookup(const char *name);
PVOID WhNt3RegionOverride(BOOLEAN enter);
BOOLEAN WhNt3RegionIsApproximate(void);
PVOID WhMutexRoutine(const char *name);
VOID WhMutexInitialize(PRKMUTEX mutex);
VOID WhMutexAcquire(PRKMUTEX mutex);
VOID WhMutexRelease(PRKMUTEX mutex);
VOID WhNtVersionInit(void);
KAFFINITY WhActiveProcessorMask(BOOLEAN *verified);
VOID WhSecurityInit(VOID);
VOID WhLegacyTimerInit(VOID);
PVOID WhLegacyTimerInitializer(void);
PVOID WhLegacyTimerOverride(const char *name);
PVOID WhLegacySecurityRoutine(const char *name);
BOOLEAN WhNtVersionSuite(PULONG mask);
NTSTATUS WhLoadImage(PCUNICODE_STRING path, const char *baseName, WH_MODULE **out);
NTSTATUS WhLoadFreshImage(PCUNICODE_STRING path, const char *baseName, WH_MODULE **out,
                          BOOLEAN kmdfLibrary);
NTSTATUS WhReadFile(PCUNICODE_STRING path, PVOID *data, ULONG *size, BOOLEAN *absent);
/* The override of the level an image is told (design record 0006): read the
 * host key's values once at the start, choose for each image before it is
 * linked, take the mark away once the drivers are loaded and their devices
 * started; the text HOSTCTL level shows. */
void WhLevelBegin(HANDLE hostKey);
extern BOOLEAN WhApproximate, WhApproximate600;
void WhLevelForImage(HANDLE entry, PCWSTR name);
void WhLevelEnd(void);
ULONG WhLevelText(PCHAR buffer, ULONG capacity);
/* hkernel.c: IoIsWdmVersionAvailable at a level; the system-wide answer. */
PVOID WhLevelRoutine(unsigned level);
typedef VOID (NTAPI *WH_WORKITEM_EX_ROUTINE)(PVOID, PVOID, PVOID);
void WhWdm600Settings(HANDLE hostKey);
ULONG WhWorkItemSize(void);
VOID WhInitializeWorkItem(PVOID item, PVOID ioObject);
BOOLEAN WhQueueWorkItemEx(PVOID item, WH_WORKITEM_EX_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context);
/* The compiler's handlers for __try (hkernel.c; design record 0007, section
 * 4a): the host's routine of that set by name; which images get it, hpure.h. */
PVOID WhSehRoutine(const char *name);
extern unsigned WhSystemLevel;
/* hkernel.c: the host's own fast mutex, the one hosted drivers get where the
 * HAL has none, for the portable code that needs a lock that blocks
 * (kernel/wdmsd.c), on every release alike. */
VOID WhExAcquireFastMutex(PFAST_MUTEX mutex);
VOID WhExReleaseFastMutex(PFAST_MUTEX mutex);

/* haudio.c: the hosted audio settings and shared levels (record 0181) */
extern WK_AUDIO_POLICY WhAudioPolicy;
VOID WhAudioInit(PUNICODE_STRING registryPath);
BOOLEAN WhAudioControl(PIRP irp, PIO_STACK_LOCATION s, NTSTATUS *status);
VOID WhAudioCleanup(PFILE_OBJECT file);
VOID WhAudioRetire(ULONG number);
ULONG WhProcessorSignature(VOID);      /* hkernel2.c */
/* hpnp.c: the name that the levels of an enabled wave filter are saved under. */
NTSTATUS WhInterfaceLevelName(ULONG number, PWCHAR name, SIZE_T capacity);

/* hport.c */
extern ULONG WhPortQuirks;
PVOID WhPortWrap(const char *name, PVOID address);

/* hexport.c */
PVOID WhModuleExportForLink(WH_MODULE *module, const char *name, USHORT ordinal,
                           BOOLEAN byOrdinal, BOOLEAN usbdTable);
PVOID WhResolveImportForLink(const char *module, const char *name, BOOLEAN usbdTable);
PVOID WhLookupUsbdTable(const char *name);
VOID WhNt31ZwInit(VOID);
PVOID WhNt31ZwWait(VOID);
PVOID WhResolveImport(const char *module, const char *name);
PVOID WhSingleTargetDpc(void);
PVOID WhKmdfImportFallback(const char *module, const char *name, BOOLEAN verified);
VOID NTAPI WhSetHostedSystemAffinityThread(KAFFINITY mask);
KAFFINITY WhAffinityChange(KAFFINITY mask);
void WhAffinityRestore(KAFFINITY mask);
BOOLEAN NTAPI poGetSystemWake(PIRP irp);
NTSTATUS NTAPI WhQueryHostedSystemInformation(ULONG type, PVOID buffer, ULONG bytes, PULONG returned);
NTSTATUS NTAPI WhLoadKmdfDriver(PUNICODE_STRING path);
NTSTATUS NTAPI WhUnloadKmdfDriver(PUNICODE_STRING path);
NTSTATUS NTAPI WhKmdfOwnLoadImage(PUNICODE_STRING service, PVOID *handle);
NTSTATUS WhUnloadHostedService(const WCHAR *service);
BOOLEAN WhHasHostedLibrary(const WCHAR *service);
PVOID WhResolveHostedRoutine(const char *name);
NTSTATUS NTAPI ioSetCompletionRoutineEx(PDEVICE_OBJECT device, PIRP irp,
    PIO_COMPLETION_ROUTINE routine, PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancel);
extern const WH_EXPORT WhPortClsExports[], WhKsExports[], WhUsbdExports[];

/* hxptimernt.c */
typedef NTSTATUS (NTAPI *WH_CLOSE_HANDLE)(HANDLE);
typedef NTSTATUS (NTAPI *WH_WAIT_HANDLE)(HANDLE, BOOLEAN, PLARGE_INTEGER);
VOID WhTimerInit(ULONG version, WH_CLOSE_HANDLE olderClose, WH_WAIT_HANDLE olderWait);
BOOLEAN WhTimerAvailable(VOID);
extern const WH_EXPORT WhTimerExports[];

/* hxpmemory.c */
VOID WhXpMemoryInit(VOID);

/* hstrlock.asm: the kernel's MmProbeAndLockPages under an exception frame,
 * returning with the MDL not locked where the kernel raised, for this
 * project's STREAM.SYS (design record 0033, section 3.10; which image,
 * hpure.h's WhStreamLockImage); hstrlockc.c: what it says of a buffer that
 * did not lock. */
VOID NTAPI WhStreamProbeAndLock(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation);
VOID NTAPI WhStreamLockFailed(PMDL mdl, NTSTATUS code);

/* hdriver.c */
NTSTATUS WhCreateDriver(WH_DRIVER *driver);
VOID WhXpFlushReinit(VOID);
VOID WhXpBeginStartup(VOID);
VOID WhXpBeforeStart(VOID);
VOID WhXpEndStartup(VOID);
VOID WhXpDropReinit(PDRIVER_OBJECT driver);
NTSTATUS WhXpRunDriverEntry(NTSTATUS (NTAPI *entry)(PDRIVER_OBJECT, PUNICODE_STRING),
    PDRIVER_OBJECT driver, PUNICODE_STRING path);
void WhDestroyDriver(WH_DRIVER *driver);
void WhRetireModule(WH_MODULE *module);
void WhQueueReload(void);
void WhRequestUnload(void);
WH_DRIVER *WhHoldDriverIrp(PDEVICE_OBJECT device);
void WhDropDriverIrp(WH_DRIVER *driver, BOOLEAN pending);
void WhReloadDrivers(void);
/* A deadline (records 0035 and 0098): Start, a tick count, and Interval,
 * in 100 ns units; each wait's bound recomputed just before it. TryPnp:
 * the deferred start retry's, with no expiry, every lock only tried and
 * the WINUSB presence taken from the last probe. */
typedef struct WH_DEADLINE {
    ULONG Start;
    LONGLONG Interval;
    BOOLEAN TryPnp;
    ULONG Phase;                       /* with TryPnp: the phase trying */
} WH_DEADLINE;
/* The wait left now: NULL for no deadline; zero, and *expired, once it has
 * passed; zero for a try. */
PLARGE_INTEGER WhDeadlineWait(const WH_DEADLINE *deadline, PLARGE_INTEGER relative, BOOLEAN *expired);
/* The deferred start phases (record 0035; hdefer.h). Want: before a try,
 * the phase will wait for resource if the try finds it busy; Got: the try
 * succeeded, and only that phase stops waiting. Release: resource is free
 * again (called after it is), which makes runnable only the phases parked
 * on it and is kept for one that is still running. */
void WhDeferredWant(ULONG phase, ULONG resource);
void WhDeferredGot(ULONG phase, ULONG resource);
void WhDeferredRelease(ULONG resource);
/* The same with WhGlobalLock held by the caller, which queues the worker
 * (WhQueueReload) after dropping it when this returns TRUE. */
BOOLEAN WhDeferredReleaseHeld(ULONG resource);
void WhQueueReloadRetry(void);
BOOLEAN WhHoldDriverCallback(PDRIVER_OBJECT object);
void WhReleaseDriverCallback(PDRIVER_OBJECT object);
WH_DRIVER *WhHoldDriverWork(PVOID routine);
BOOLEAN WhHoldDriverObjectWork(PDRIVER_OBJECT object, WH_DRIVER **owner);
BOOLEAN WhHoldIoObjectWork(PVOID object, WH_DRIVER **owner);
BOOLEAN WhTryHoldDriverWork(PVOID routine, WH_DRIVER **owner);
BOOLEAN WhTryHoldDriverWorkLocked(PVOID routine, WH_DRIVER **owner);
void WhDropDriverWork(WH_DRIVER *driver);
BOOLEAN WhHoldDriverRegistration(PDRIVER_OBJECT object);
void WhDropDriverRegistration(PDRIVER_OBJECT object);
NTSTATUS WhSendRemove(PDEVICE_OBJECT device, BOOLEAN *completed, BOOLEAN *pending);
WH_DRIVER *WhDriverFromObject(PDRIVER_OBJECT object);
PDRIVER_OBJECT WhRealDriver(PDRIVER_OBJECT object);
NTSTATUS NTAPI WhIoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device);     /* hbus.c: forgets what WhIoCreateDevice recorded */
VOID WhReleaseDetectionClaims(PDRIVER_OBJECT driver, PDEVICE_OBJECT device);
NTSTATUS WhReportHostedUsage(PUNICODE_STRING className, PDRIVER_OBJECT driver, PDRIVER_OBJECT real,
    PCM_RESOURCE_LIST driverList, ULONG driverSize, PDEVICE_OBJECT device,
    PCM_RESOURCE_LIST deviceList, ULONG deviceSize, BOOLEAN override, PBOOLEAN conflict);
NTSTATUS NTAPI WhInvalidRequest(PDEVICE_OBJECT device, PIRP irp);
ULONG WhMajorFunctions(PDRIVER_OBJECT object);
extern PDRIVER_OBJECT WhBusDriver;
NTSTATUS WhCreateBusDriver(PDRIVER_DISPATCH dispatch);
void WhAdoptDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT device);
PVOID WhObjectBody(ULONG size);        /* pool memory that ObDereferenceObject leaves alone */

/* hpnp.c */
#define WH_MAX_PDOS 64
void WhPnpInitPciPdo(WH_PDO *pdo, PUCHAR config);
void WhPnpSetStarted(WH_PDO *pdo, BOOLEAN started);
NTSTATUS WhPnpStartDriver(WH_DRIVER *driver);
/* hpnp_pdo.c */
ULONG multiBytes(PCWSTR multi);
NTSTATUS WhPnpCreatePdoObject(WH_DRIVER *driver, ULONG bus, ULONG slot, ULONG function, PUCHAR config,
                              ULONG index, ULONG extra, PDEVICE_OBJECT *out);
void WhNodePublishKey(WH_NODE *n, PCWSTR key);
void WhNodeFromPdo(WH_PDO *pdo, PCWSTR usbKey);
NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev, UCHAR cls, UCHAR sub,
                       UCHAR proto, UCHAR speed, ULONG generation);
/* husb.c */
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp);
NTSTATUS WhUsbHcDispatch(PIRP irp);
NTSTATUS WhUsbHcReference(PDEVICE_OBJECT *top);
void WhUsbHcRelease(PDEVICE_OBJECT top);
VOID NTAPI WhUsbRegisterHcFilter(PDEVICE_OBJECT device, PDEVICE_OBJECT filter);
PDEVICE_OBJECT NTAPI WhUsbHcAttach(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
VOID NTAPI WhUsbHcDetach(PDEVICE_OBJECT target);
VOID NTAPI WhUsbHcDelete(PDEVICE_OBJECT device);
NTSTATUS WhUsbQueryInterface(WH_PDO *pdo, PIO_STACK_LOCATION stack, NTSTATUS unhandled);
NTSTATUS NTAPI WhPdoDispatch(PDEVICE_OBJECT device, PIRP irp);
WH_PDO *WhPdoFromDevice(PDEVICE_OBJECT device);
NTSTATUS WhSendPnp(PDEVICE_OBJECT top, UCHAR minor, PVOID arg1, PVOID arg2, ULONG_PTR *information);
NTSTATUS WhSendPower(PDEVICE_OBJECT top, UCHAR minor, POWER_STATE_TYPE type, POWER_STATE state);
PDEVICE_OBJECT NTAPI WhIoGetAttachedDeviceReference(PDEVICE_OBJECT device);
PDEVICE_OBJECT WhReferencePowerTarget(PDEVICE_OBJECT device);
void WhReleasePowerTarget(PDEVICE_OBJECT device);
NTSTATUS WhSendPowerTimed(PDEVICE_OBJECT top, POWER_STATE_TYPE type, POWER_STATE state, POWER_ACTION action, ULONG seconds);
NTSTATUS WhSendPnpTimed(PDEVICE_OBJECT top, UCHAR minor, PVOID arg1, PVOID arg2, ULONG_PTR *information, ULONG seconds);
/* A caller-owned IRP forwarded and waited for (STATUS_INSUFFICIENT_RESOURCES,
 * the IRP not sent, without memory for the wait block); *sent says whether
 * the lower driver was called. */
NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp);
NTSTATUS WhCallSyncSent(PDEVICE_OBJECT device, PIRP irp, BOOLEAN *sent);
/* A host-made IRP sent and waited for, with extra bytes of request storage
 * in the wait block that fill sets up before the call (given the IRP's next
 * stack location) and claim copies back from if the request completed
 * before the sender left. The IRP is the block's from the call on: the
 * block, the IRP and the storage last until both the sender and the
 * completion are done with them, and without memory for the block the IRP
 * is freed unsent with STATUS_INSUFFICIENT_RESOURCES. PASSIVE_LEVEL. */
typedef void (*WH_SYNC_FILL)(PVOID storage, PIO_STACK_LOCATION next, PVOID context);
typedef void (*WH_SYNC_CLAIM)(PVOID storage, PVOID context);
NTSTATUS WhCallOwned(PDEVICE_OBJECT device, PIRP irp, ULONG extra, WH_SYNC_FILL fill,
    WH_SYNC_CLAIM claim, PVOID context);
BOOLEAN WhPciInventoryAt(ULONG index, ULONG *location, const UCHAR **config);
BOOLEAN WhPciInventoryOverflow(void);
NTSTATUS WhControllerInventory(PVOID buffer, ULONG capacity, ULONG_PTR *written, BOOLEAN disks);
NTSTATUS WhNodeKeyQuery(PVOID buffer, ULONG inputLength, ULONG capacity, ULONG_PTR *written);
ULONG WhPciRead(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length);
ULONG WhPciWrite(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length);
NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
    ULONG length, PVOID buffer, PULONG result);
NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *category,
    PUNICODE_STRING reference, PUNICODE_STRING link);
void WhDisableDeviceInterfaces(PCWSTR nodeName);
void WhPortClsSurprise(PVOID adapter, PCWSTR nodeName);
NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable);
NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
                                      ULONG length, PVOID buffer, PULONG result);
NTSTATUS WhDeviceInstanceProperty(PDEVICE_OBJECT device, ULONG size, PVOID data, PULONG bytes);
NTSTATUS WhOpenInterfaceKey(PUNICODE_STRING link, PHANDLE key);
void WhGuidText(PWCHAR out, const GUID *guid, SIZE_T capacity);
NTSTATUS NTAPI WhQueryDeviceInstanceNameProperty(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY,
    ULONG, PVOID, PULONG);
NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key);
NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key);
PDEVICE_OBJECT WhBottomDevice(PDEVICE_OBJECT device);
NTSTATUS WhPnpStartAll(void);
/* With a deadline: the WINUSB presence probe and the PnP lock end by it;
 * STATUS_TIMEOUT when the starts were not made. */
NTSTATUS WhPnpStartAllBy(const struct WH_DEADLINE *deadline);
void WhApplyAddReg(WH_DRIVER *driver, WH_NODE *node, PCWSTR id);
void WhSetUsbDeviceName(WH_NODE *node);
BOOLEAN WhDeviceKeyExists(PCWSTR name);
NTSTATUS WhOpenAddReg(WH_DRIVER *driver, PCWSTR id, PCWSTR part, PHANDLE key);
/* A node's class name and class GUID, as IoGetDeviceProperty answers them;
 * each buffer WH_CLASS_CHARS characters, empty where there is none; the
 * answer says which there are. PASSIVE_LEVEL. */
#define WH_CLASS_CHARS 64
#define WH_CLASS_HAVE_NAME 1UL
#define WH_CLASS_HAVE_GUID 2UL
ULONG WhNodeClass(WH_NODE *n, PWCHAR name, PWCHAR guid);
ULONG NTAPI WhHalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length);
ULONG NTAPI WhHalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length);
ULONG NTAPI WhHalSetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length);
ULONG NTAPI WhHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length);
/* Published PCI functions (design record 0037): a bridge PDO's requests
 * (from WhPdoDispatch, PASSIVE_LEVEL; completes nothing, returns the status);
 * whether any is queued for the PnP work (any IRQL, no lock); the queued
 * ones run by the PnP work (the PnP lock held); a node's last release
 * (up to DISPATCH_LEVEL). */
NTSTATUS WhPubRequest(WH_PDO *bridge, PIO_STACK_LOCATION s);
BOOLEAN WhPubPending(void);
void WhPubRun(void);
void WhPubNodeFreed(WH_PDO *pdo, struct WH_NODE *node);

/* hbus.c: the device tree, bus relations, removal and restart */
NTSTATUS WhBusInit(void);
WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device);   /* any device of a stack; referenced */
DEVICE_POWER_STATE WhNodePower(PDEVICE_OBJECT device);  /* a copy, no reference; up to DISPATCH_LEVEL */
BOOLEAN WhDeletionBegun(PDEVICE_OBJECT device);     /* IoDeleteDevice has been called for it */
void WhNodeRelease(WH_NODE *node);
WH_NODE *WhNodeCreate(WH_NODE *parent, PDEVICE_OBJECT pdo, WH_PDO *hostPdo);
/* How many nodes the tree has made so far, and whether PnP work is pending
 * (design record 0035, section 4). Any IRQL up to DISPATCH_LEVEL. */
ULONG WhNodesMade(BOOLEAN *pending);
/* Nodes with no hosted driver matched again and started; PnP lock held. */
ULONG WhNodeRetryNoDriver(void);
/* Whether the calling thread holds the PnP lock. */
BOOLEAN WhPnpHeldByMe(void);
BOOLEAN WhPnpTryLock(void);
NTSTATUS WhNodeStart(WH_NODE *node, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated);
void WhNodeChooseDrivers(WH_NODE *node);
WH_DRIVER *WhDriverByService(PCWSTR service);
BOOLEAN WhDriverIsFunction(WH_DRIVER *driver, PCWSTR id);
void WhPnpLock(void);
/* The PnP lock by a deadline (NULL: none): not taken once it has passed,
 * even if free, and given back if it passed during the wait;
 * STATUS_TIMEOUT then. */
NTSTATUS WhPnpLockBy(const struct WH_DEADLINE *deadline);
NTSTATUS WhPnpRequestLock(BOOLEAN kernel);
void WhPnpUnlock(void);
void WhPnpRun(void);                   /* asks every pending bus relations; caller holds the PnP lock */
void WhQueueEnumeration(WH_NODE *node);
void WhPnpKick(void);                  /* asks for the PnP work, up to DISPATCH_LEVEL */
void WhNodeDepart(WH_NODE *node);      /* as a child no longer reported; caller holds the PnP lock */
VOID NTAPI WhIoInvalidateDeviceState(PDEVICE_OBJECT device);
VOID NTAPI WhIoInvalidateDeviceRelations(PDEVICE_OBJECT device, DEVICE_RELATION_TYPE type);
NTSTATUS WhNodeRemove(ULONG number);
NTSTATUS WhNodeRestart(ULONG number);
NTSTATUS WhNodeRescan(ULONG number);
BOOLEAN WhBootStorageArrived(void);
void WhShutdownNonStorage(void);
NTSTATUS NTAPI WhPoCallDriver(PDEVICE_OBJECT device, PIRP irp);
/* Target device notification (design record 0005, section 3.8): the target a
 * registration on a device of a node's stack keeps, NULL for a device outside
 * the tree; and a custom event told later by the PnP work. */
PVOID WhNodeTarget(PDEVICE_OBJECT device);
BOOLEAN WhCustomAvailable(void);
NTSTATUS WhQueueCustom(PDEVICE_OBJECT device, PVOID structure, PVOID callback, PVOID context, BOOLEAN wait);
ULONG WhTreeText(PCHAR buffer, ULONG capacity);
void WhRecordDeviceName(PDEVICE_OBJECT device, PCWSTR name);
BOOLEAN WhStorageSharedPort(PDEVICE_OBJECT port);
NTSTATUS NTAPI WhStorageUnitUpdate(PDEVICE_OBJECT function, PDEVICE_OBJECT port,
    UCHAR path, UCHAR target, UCHAR lun, BOOLEAN publish);
PDEVICE_OBJECT NTAPI WhIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
VOID NTAPI WhIoDetachDevice(PDEVICE_OBJECT target);
BOOLEAN WhDeviceName(PDEVICE_OBJECT device, PWCHAR out, ULONG capacity);

/* hdma.c */
void WhDmaReserveInit(ULONG version);
void WhDmaReserveExit(void);
PVOID NTAPI WhMmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest);
VOID NTAPI WhMmFreeContiguousMemory(PVOID base);
PVOID NTAPI WhDmaGetLegacyAdapter(PDMA_ADAPTER adapter);
PDMA_ADAPTER NTAPI WhIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG mapRegisters);
PDMA_ADAPTER WhGetDmaAdapter(PDEVICE_OBJECT device, PDEVICE_DESCRIPTION description, PULONG mapRegisters);

/* hkernel.c */
NTSTATUS WhKernelInit(void);
ULONG WhProcessorCount(BOOLEAN *known);
PVOID NTAPI WhMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
volatile ULONG *WhX86Directory(void);
volatile ULONG *WhX86Table(ULONG dir);
void WhX86Invalidate(ULONG address);
void WhX86Init(void);
BOOLEAN WhX86PageCache(void);
BOOLEAN WhInterlockedInit(void);
BOOLEAN WhInterlockedSupported(void);
LONG WhInterlockedFetchAdd(volatile LONG *v, LONG x);           /* CPU-selected: a 386 too */
LONG WhInterlockedCompareExchange(volatile LONG *v, LONG x, LONG c);
void WhX86ReloadDirectory(void);
BOOLEAN WhEditReservedPages(PVOID base, ULONG pages, PMDL mdl, ULONG bits, BOOLEAN initial);
void WhReleaseLockedReservation(PVOID base, ULONG bytes);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
void WhFree(PVOID block);
void WhZero(PVOID block, SIZE_T bytes);
void WhCopy(PVOID to, const VOID *from, SIZE_T bytes);
int WhStrICmp(const char *a, const char *b);
SIZE_T WhStrLen(const char *text);
SIZE_T WhWcsLen(PCWSTR text);
void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppend(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppendHex(PWCHAR to, ULONG value, int digits, SIZE_T capacity);
void WhWcsAppendDec(PWCHAR to, ULONG value, SIZE_T capacity);
LONG WhInterlockedAdd(volatile LONG *value, LONG add);
NTSTATUS WhOpenKey(PHANDLE key, HANDLE root, PCWSTR path, BOOLEAN create);
NTSTATUS WhOpenKeyAccess(PHANDLE key, HANDLE root, PCWSTR path, BOOLEAN create, ACCESS_MASK access);
NTSTATUS WhOpenServiceKey(PHANDLE key, PUNICODE_STRING name);
NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const VOID *data, ULONG bytes);
BOOLEAN WhKeyWriteNeedsThread(void);
NTSTATUS NTAPI WhSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG bytes);
NTSTATUS NTAPI WhCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, ULONG title,
                           PUNICODE_STRING className, ULONG options, PULONG disposition);
NTSTATUS WhFlushKey(HANDLE key);
NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes);
void WhConvertedKeysInit(void);
void WhConvertedKeysClose(void);
void WhConvertedKeysRemove(void);
NTSTATUS NTAPI WhRegistryCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition, PBOOLEAN systemHandle);
NTSTATUS WhRegistryQueryValues(HANDLE key, PRTL_QUERY_REGISTRY_TABLE table, PVOID context);

typedef enum {
    WhKeyClose, WhKeyQuery, WhKeyEnumerate, WhKeyQueryValue, WhKeyEnumerateValue,
    WhKeySetValue, WhKeyDelete, WhKeyOpen, WhKeyDeleteValue
} WH_KEY_OPERATION;
NTSTATUS WhRegistryKeyCall(WH_KEY_OPERATION operation, HANDLE key,
    ULONG index, PUNICODE_STRING name, ULONG information, PVOID buffer, ULONG length, PULONG result);
void WhInvokeDpcWait(void);
void WhTickInit(void);

/* hmain.c */
extern KSPIN_LOCK WhGlobalLock;

/* husb_comp.c: hosted controller USB function PDOs */
typedef struct WH_USB_COMPOSITE_FUNCTION WH_USB_COMPOSITE_FUNCTION;
#define WhPdoIsUsb(pdo) ((pdo)->UsbId || (pdo)->UsbFunction)
NTSTATUS WhPnpCreateUsbPdo(WH_DRIVER *driver, ULONG extra, PDEVICE_OBJECT *out);
BOOLEAN WhUsbCompositeStart(WH_NODE *parent);
void WhUsbCompositeOnline(WH_PDO *pdo, BOOLEAN online);
void WhUsbCompositeRetire(WH_PDO *pdo);
NTSTATUS WhUsbCompositeDispatch(WH_PDO *pdo, PIRP irp);

/* husb.c: WINUSB client bridge */
void WhUsbBridgeInit(void);
NTSTATUS WhUsbBridgeStart(void);
void WhUsbBridgeStop(BOOLEAN functionsOnly);
void WhUsbRefreshMatches(void);
/* The same with a bound on the wait for registration (NULL: none);
 * STATUS_TIMEOUT if it was not free in time. */
NTSTATUS WhUsbRefreshMatchesFor(PLARGE_INTEGER timeout);
/* WINUSB's presence and the settings of its own that say which controllers
 * it leaves out (design record 0026), read before the PCI walk. */
struct WH_WINUSB;
void WhWinUsbRead(struct WH_WINUSB *winusb);
ULONG WhUsbList(PVOID buffer, ULONG capacity);

/* PortCls / KS (pc*.c) */
NTSTATUS WhPortClsInit(void);

#endif
