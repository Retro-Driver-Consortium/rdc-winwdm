/* Route C, native NDIS 5.1, design record 0085.
 * Lower ABI and packet macros are from the NDIS 5.1 DDK ndis.h.
 * Kernel services and callback types are from the XP/Server 2003 DDK.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* WKN6_ROUTE_9X: WKN6R.SYS, route B on the 98 family over NDIS.VXD's NDIS
 * 5.0 (design record 0119), the 2000 build's lower registration. */
#if defined(WKN6_ROUTE_9X) && !defined(WKN6_NDIS50)
#define WKN6_NDIS50
#endif
#ifndef WK6SYS_TEST
#define NDIS_MINIPORT_DRIVER 1
#ifdef WKN6_NDIS50
#define NDIS50_MINIPORT 1
#define NDIS50 1
/* The Windows 2000 DDK defaults to the Windows 9x-compatible header path. */
#define BINARY_COMPATIBLE 0
#else
#define NDIS51_MINIPORT 1
#define NDIS51 1
#endif
#include <ntddk.h>
#include <ndis.h>
#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.9: the 98 family's NDIS_BUFFER need not be an MDL
 * (it shares only the leading link), so these two buffer calls are
 * NDIS.VXD's exports, which the DDK's NT header path makes macros over an
 * MDL. */
#undef NdisQueryBuffer
#undef NdisFreeBuffer
EXPORT VOID NdisQueryBuffer(PNDIS_BUFFER, PVOID *, PUINT);
EXPORT VOID NdisFreeBuffer(PNDIS_BUFFER);
#endif
#else
#include <ntddk.h>
#include "../qa/wkn6sys_host.h"
#endif
#include <stdarg.h>
#include "../include/wkvercap.h"
#include "wkn6sys.h"
#ifdef WKN6_ROUTE_9X
#include "../kernel/wkw120vxd.h"
#include "../kernel/wkcc.h"
#include "../kernel/wdxpupcase.h"
#endif
#include "wkn6trace.h"
#if defined(WKN6_ROUTE_9X) && (!defined(WK6SYS_TEST) || defined(WK6SYS_DIAG_9X_TEST))
#define WK6_9X_DIAG
PVOID NTAPI WkN51NativeProbe(unsigned operation, PVOID arg, const char *name);
#endif
#if !defined(WKN6_ROUTE_9X) && (!defined(WK6SYS_TEST) || defined(WK6SYS_NATIVE_DIAG_TEST))
#define WK6_NATIVE_DIAG
#include "../include/wk_diag_nt.h"
#include "../kernel/wkdevicesec.h"
#endif

static VOID __stdcall sysResetComplete(PVOID handle, ULONG status, BOOLEAN addressing)
{
    NdisMResetComplete(handle, (NDIS_STATUS)status, addressing);
}

#ifndef WKN6_NDIS50
static ULONG sysNativeVersion(void)
{
    return NdisGetVersion();
}
#endif

#ifdef WKN6_TRACE
/* One trace line with two values (pointers as their low 32 bits) for the
 * shared core's send, OID, status and pause/restart sites. The lines come
 * from any processor up to DISPATCH_LEVEL; the flag keeps each line whole
 * on the debug console. It is a leaf: no lock is taken while it is held. */
static volatile LONG sysTraceBusy;
/* Running counts for the hang-check summary line: timer callbacks, work
 * item callbacks, NDIS 5.1 send calls and send list completions. */
static volatile LONG sysTraceCounts[4];

static int sysTraceBegin(KIRQL *old, int wait)
{
    *old = KeGetCurrentIrql();
    if (*old > DISPATCH_LEVEL) return 0;
    if (*old < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, old);
    while (InterlockedExchange((PLONG)&sysTraceBusy, 1)) {
        if (wait) continue;
        if (*old < DISPATCH_LEVEL) KeLowerIrql(*old);
        return 0;
    }
    return 1;
}

static VOID sysTraceEnd(KIRQL old)
{
    WkN6SysTrace("\n");
    InterlockedExchange((PLONG)&sysTraceBusy, 0);
    if (old < DISPATCH_LEVEL) KeLowerIrql(old);
}

static VOID sysTracePair(const char *label, ULONG first, const char *label2, ULONG second)
{
    KIRQL old;
    if (!sysTraceBegin(&old, 1)) return;
    WkN6SysTraceValue(label, first);
    WkN6SysTraceValue(label2, second);
    sysTraceEnd(old);
}
#define WK6_TRACE_PAIR(label, first, label2, second) \
    sysTracePair("WKN6T: " label, (ULONG)(first), " " label2, (ULONG)(second))
#define WK6_TRACE_OIDS 1
/* Nested request context: how deep the stub is inside its own native
 * request completion, and the thread, processor and IRQL of a site. */
static volatile LONG sysTraceCompletionDepth;
#define WK6_TRACE_DEPTH_ENTER() InterlockedIncrement((PLONG)&sysTraceCompletionDepth)
#define WK6_TRACE_DEPTH_LEAVE() InterlockedDecrement((PLONG)&sysTraceCompletionDepth)
#define WK6_TRACE_DEPTH() ((ULONG)sysTraceCompletionDepth)
#ifdef WK6SYS_TEST
#define WK6_TRACE_THREAD() 0
#define WK6_TRACE_CPU() 0
#else
#define WK6_TRACE_THREAD() ((ULONG_PTR)KeGetCurrentThread())
#define WK6_TRACE_CPU() ((ULONG)KeGetCurrentProcessorNumber())
#endif
#define WK6_TRACE_COUNT(index) InterlockedIncrement((PLONG)&sysTraceCounts[index])
#define WK6_TRACE_COUNTS(index) ((ULONG)sysTraceCounts[index] & 0xffffU)
static VOID sysTapTraceHalt(PVOID pdo);
#define WK6_TRACE_USB_HALT(pdo) sysTapTraceHalt(pdo)
/* Frequent sites (timers, work items) show their first calls only; the
 * hang-check summary line carries their running counts. */
#define WK6_TRACE_PAIR_FIRST(limit, label, first, label2, second) do { \
    static volatile LONG traceSite; \
    if (traceSite < (limit) && InterlockedIncrement((PLONG)&traceSite) <= (limit)) \
        WK6_TRACE_PAIR(label, first, label2, second); \
} while (0)
#endif

#undef NdisMResetComplete
#define NdisMResetComplete Wk6SysResetComplete
#define NdisGetVersion Wk6SysGetVersion
/* The layer's port, mapping and shared-memory names (records 0112, 0118)
 * share NDIS 5 names the DDK's ndis.h already declares; route C hands them
 * out under their NDIS names from its own table. */
#define NdisMRegisterIoPortRange Wk6SysRegisterIoPortRange
#define NdisMDeregisterIoPortRange Wk6SysDeregisterIoPortRange
#define NdisMMapIoSpace Wk6SysMapIoSpace
#define NdisMAllocateSharedMemory Wk6SysAllocateSharedMemory
#define NdisMFreeSharedMemory Wk6SysFreeSharedMemory
#define NdisMAllocateSharedMemoryAsync Wk6SysAllocateSharedMemoryAsync
#if defined(WKN6_ROUTE_9X) && (!defined(WK6SYS_TEST) || defined(WK6SYS_PCI_TEST))
/* Record 0119, section 4.10: route B on the 98 family serves PCI adapters
 * with record 0112's hardware code in its 98-family form (wkn6hw9x.c). */
#define WK6_PCI_HW
#define WK6_HW_ROUTE_9X
/* The lower initialize's handle and wrapper configuration context while it
 * runs (NDIS.VXD initializes one adapter at a time), for the hardware
 * code's NdisMQueryAdapterResources (record 0119, section 4.10). */
static PVOID sys9xInitLower, sys9xInitConfiguration;
#endif
#define WK6_EMBEDDED
/* Record 0118: route C uses native NDIS 5.x resource lists and the
 * kernel. Host suites without PCI keep the stand-ins. */
#if (!defined(WK6SYS_TEST) || defined(WK6SYS_PCI_TEST)) && !defined(WKN6_ROUTE_9X)
#define WK6_PCI_HW
#define WK6_HW_ROUTE_C
#endif
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4505)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "wkn6core.c"
/* The shared library also carries route A's PCI names (record 0112),
 * which route C's resolver does not hand out. */
#include "wkn6nbl.c"
#ifdef WK6_HW_ROUTE_9X
#include "../kernel/wkcc.h"
/* An ntoskrnl export on all three 98 systems that the DDK headers used
 * here do not declare for drivers. */
int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

/* Record 0119, section 4.5: NTKERN's DbgPrint does not reach the guest's
 * debug console, so the hardware code's lines go to port E9h, at
 * DISPATCH_LEVEL or below only (the hardware code prints nothing above). */
static ULONG __cdecl sys9xHwPrint(PCSTR format, ...)
{
    char line[192];
    const char *c;
    va_list args;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return 0;
    va_start(args, format);
    _vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    line[sizeof(line) - 1] = 0;
    for (c = line; *c; ++c) WkCcOutByte(0xe9, (unsigned char)*c);
    return 0;
}
#define DbgPrint sys9xHwPrint
#elif defined(WK6_HW_ROUTE_C) && !defined(WK6SYS_TEST)
/* An ntoskrnl export on 2000, XP and Server 2003 that the DDK headers used
 * here do not declare for drivers. */
int __cdecl _vsnprintf(char *, size_t, const char *, va_list);

/* Record 0118: the hardware code's lines go to the debugger and to the
 * debug console the rig captures (XP prints DbgPrint only to a debugger). */
static ULONG __cdecl sysHwPrint(PCSTR format, ...)
{
    char line[192];
    va_list args;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return 0;   /* DbgPrint is not safe above it */
    va_start(args, format);
    _vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    line[sizeof(line) - 1] = 0;
    WkN6SysDebugLine(line);
    return DbgPrint("%s", line);
}
#define DbgPrint sysHwPrint
#endif

#ifdef WK6_PCI_HW
#include "wkn6hw.c"
#if !defined(WK6SYS_TEST) || defined(WK6_HW_ROUTE_9X)
#undef DbgPrint
#endif
#endif
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#undef NdisMRegisterIoPortRange
#undef NdisMDeregisterIoPortRange
#undef NdisMMapIoSpace
#undef NdisMAllocateSharedMemory
#undef NdisMFreeSharedMemory
#undef NdisMAllocateSharedMemoryAsync

#define SYS_TAG 0x53366b57UL
#define SYS_PACKETS 128
#define SYS_NDIS_FAILURE ((NDIS_STATUS)WKN6_STATUS_FAILURE)
#ifdef WKN6_NDIS50
/* The Windows 2000 DDK interlocked prototypes take PLONG. */
#define SYS_INTERLOCKED_TARGET(value) ((PLONG)&(value))
#else
#define SYS_INTERLOCKED_TARGET(value) (&(value))
#endif

#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.6: IoAllocateWorkItem exists on Me only. The
 * route's work items are its own records on the executive queue, all three
 * systems; the image stays because the stub stays resident (NDIS.VXD halts
 * adapters and keeps the driver image), and the routine gets no device. */
typedef VOID (NTAPI *SYS_ITEM_ROUTINE)(PDEVICE_OBJECT, PVOID);
typedef struct SYS_ITEM {
    WORK_QUEUE_ITEM Item;
    SYS_ITEM_ROUTINE Routine;
    PVOID Context;
} SYS_ITEM, *PSYS_ITEM;

static VOID NTAPI sysItemRun(PVOID context)
{
    SYS_ITEM *item = context;
    item->Routine(NULL, item->Context);  /* the routine may free the item */
}

static PVOID sysAllocate(size_t size, WKN6_U32 tag);
static VOID sysFree(PVOID memory);

/* Through the layer's allocator, so that an item asked for at
 * DISPATCH_LEVEL (a timer object's finalizer: the Archer T2UB image
 * allocates its timer objects under a spin lock) comes from the reserve
 * when the pool refuses, as the rest of the object does (record 0134). */
static PSYS_ITEM sysItemAllocate(PDEVICE_OBJECT device)
{
    SYS_ITEM *item = sysAllocate(sizeof(*item), SYS_TAG);
    (void)device;
    if (item) ExInitializeWorkItem(&item->Item, sysItemRun, item);
    return item;
}

static VOID sysItemQueue(PSYS_ITEM item, SYS_ITEM_ROUTINE routine, WORK_QUEUE_TYPE queue, PVOID context)
{
    item->Routine = routine;
    item->Context = context;
    ExQueueWorkItem(&item->Item, queue);
}

static VOID sysItemFree(PSYS_ITEM item)
{
    sysFree(item);
}
#else
typedef PIO_WORKITEM PSYS_ITEM;
#define sysItemAllocate IoAllocateWorkItem
#define sysItemQueue IoQueueWorkItem
#define sysItemFree IoFreeWorkItem
#endif

/* A parameter (or network address) read through a configuration, owned
 * by that configuration until its last reference goes, as NDIS owns what
 * it reads until NdisCloseConfiguration. Its data follows it. */
typedef struct SYS_PARAMETER {
    struct SYS_PARAMETER *Next;
    NDIS_CONFIGURATION_PARAMETER Value;
} SYS_PARAMETER;

#ifdef WKN6_ROUTE_9X
typedef struct SYS_NATIVE_STRING {
    struct SYS_NATIVE_STRING *Next;
    WCHAR *Keyword, *Text;
    unsigned KeywordChars;
    ULONG Chars;
    int Failed;
} SYS_NATIVE_STRING;
#endif

/* Native: NDIS 5's handle. The one NdisOpenConfiguration gives for an
 * adapter is built over the WrapperConfigurationContext, which is valid
 * only during MiniportInitialize (Windows 2000 and XP DDKs, MiniportInitialize
 * and NdisOpenConfiguration). So the adapter's configuration (Adapter) holds
 * it only while Initialize runs, with the adapter's driver key beside it
 * (PLUGPLAY_REGKEY_DRIVER, where NDIS 5 keeps a PnP miniport's keywords; a
 * kernel handle, so any thread can use it; NULL when it could not be
 * opened). Each upper open of the adapter is a configuration of its own
 * over that one (Root), holding what its reads give; when Initialize
 * returns NDIS's handle is closed and the adapter's configuration is late:
 * the route reads and writes the driver key itself. A late subkey owns its
 * key. */
typedef struct SYS_CONFIGURATION {
    struct SYS_CONFIGURATION *Root;
    PVOID Native;
    HANDLE Key;
    int Late;
    int Adapter;
#ifdef WKN6_ROUTE_9X
    SYS_NATIVE_STRING *NativeStrings;
#endif
    SYS_PARAMETER *Parameters;
    PWSTR Name;                          /* a late subkey opened by index: its name */
    KMUTEX Mutex;
    volatile LONG References;
} SYS_CONFIGURATION;

typedef struct SYS_ADAPTER {
    struct SYS_ADAPTER *Next;
    PDEVICE_OBJECT Pdo, Fdo, Below;      /* Below: the device the native FDO attached to */
    SYS_CONFIGURATION *Configuration;
    int Watched;                         /* the route's start watch sits above the native FDO */
    int Initializing, Initialized, StopRequested, VendorAdding;
    int Surprised;                       /* 2000: a surprise removal reached the FDO (record 0118) */
    struct SYS_FILTER *Watch;            /* its extension, while active */
#ifdef WKN6_ROUTE_9X
    /* Record 0119, section 4.7: the lower initialize made this record (no
     * AddDevice ran); Orderly: a query-remove or stop came before a removal;
     * DevNode: the PDO's devnode, by which WKN51.VXD names a configuration
     * call; Removing: a removal's configuration call has been acted on. */
    int RouteMade, Orderly;
    ULONG DevNode, RoutedDevNode;
    int Removing;
    int NativeAttached, ConfigRemoved, PnpRemoveSeen, PnpRemoved;
    unsigned ConfigRemovals;
#endif
} SYS_ADAPTER;

struct SYS_DRIVER;

/* Extension of the filter device the route attaches above the native FDO
 * when the image gave MiniportStartDevice. The filter's whole state lives
 * here, so it follows the device object's lifetime: its identity (signature,
 * the device itself and its complement) is tested on the device a request
 * names, and its state moves under the core lock:
 *   ATTACHING: created, not yet confirmed above the native FDO; requests are
 *              refused (STATUS_DEVICE_NOT_READY) and none goes down;
 *   ACTIVE:    attached directly above the native FDO; requests pass down
 *              under the remove lock, each counted as a route call;
 *   REMOVED:   its removal ran or the attach was undone; requests are refused
 *              (STATUS_DELETE_PENDING) without touching the route.
 * A power query or set that is refused still starts the next power IRP. */
#define SYS_FILTER_SIGNATURE 0x46364b57UL
#define SYS_FILTER_ATTACHING 1
#define SYS_FILTER_ACTIVE 2
#define SYS_FILTER_REMOVED 3
typedef struct SYS_FILTER {
    ULONG Signature;
    ULONG State;
    PDEVICE_OBJECT Self;
    ULONG_PTR Check;                     /* ~(ULONG_PTR)Self */
    PDEVICE_OBJECT Lower, Pdo;           /* Lower: set when it becomes active */
    struct SYS_DRIVER *Route;
    struct SYS_ADAPTER *Adapter;         /* cleared when the adapter record goes */
    IO_REMOVE_LOCK RemoveLock;
    WK6_DRIVER *StartDriver;             /* the reserved watch: referenced while a start is below */
} SYS_FILTER;

typedef struct SYS_DISPATCH_CALL {
    struct SYS_DISPATCH_CALL *Next;
    PDEVICE_OBJECT Device;
    PIRP Irp;
    int Chained;
} SYS_DISPATCH_CALL;

typedef struct SYS_DRIVER {
    struct SYS_DRIVER *Next;
    PDRIVER_OBJECT Object;
    PVOID Wrapper;
    UNICODE_STRING RegistryPath;
    WK6_DRIVER_ENTRIES Vendor, Native;
    SYS_ADAPTER *Adapters;
    SYS_DISPATCH_CALL *DispatchCalls;
    PDEVICE_OBJECT *PublishingDevice;
    KEVENT Changed;
    KMUTEX ControlMutex;
#ifdef WK6_NATIVE_DIAG
    KMUTEX DiagMutex;
    struct SYS_DIAG *Diag;
    unsigned DiagUsers;
#endif
#ifdef WKN6_ROUTE_9X
    KMUTEX NativeMutex;
    WKN_CHARS LowerChars;
    int SeRegistration, NativeAdding;
    int NativeEmpty;                     /* confirmed last remove, subject to the boot reference */
    unsigned NativeRemovals;
#endif
    unsigned Calls;
    unsigned Filters;                    /* filter devices attaching or active */
    int Registered, Closing, NativeStopped, SystemUnloading, DeferredWithdraw;
    /* A system unload that finds an adapter or a filter still present defers
     * its whole tail (both vendor unload entries and the deregistration) to
     * a finalizer: claimed once, under the core lock, when no adapter, filter
     * or route call remains; it runs at PASSIVE_LEVEL from the route's work
     * item, allocated when the route binds (no bind without it). */
    int UnloadPending, Finalizing;
    int EntryDone;                       /* the vendor's DriverEntry succeeded: the loader owns the unload entry */
    int *FinalizerSurvived;              /* set by a withdrawal the finalizer's deregistration defers */
    PDRIVER_UNLOAD UnloadVendor;
    PSYS_ITEM Finalizer;
    ULONG StopPass;
} SYS_DRIVER;

typedef struct SYS_CONTROL {
    struct SYS_CONTROL *Next;
    PVOID Handle;
    SYS_DRIVER *Driver;
    PDEVICE_OBJECT Object;
    PDRIVER_DISPATCH Dispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
    KEVENT Changed;
    unsigned Calls;
    int Removing;
} SYS_CONTROL;

static SYS_DRIVER *sysDrivers;
static PDRIVER_DISPATCH sysRetiredDispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
static PDRIVER_ADD_DEVICE sysRetiredAdd;
static int sysRetiredSet;
/* The vendor's own unload entry, kept when the vendor deregistered its miniport while loaded (the route is gone,
 * the loader still owns the driver's unload entry), for the system's unload to call through sysUnload. */
static PDRIVER_OBJECT sysOrphanObject;
static PDRIVER_UNLOAD sysOrphanUnload;
/* The vendor deregistered while loaded (an orphan kept), or the system's unload arrived while that deregistration
 * was in flight: its caller may still be returning into the vendor image, so the stop never reports completion
 * again and the loader keeps both images (and its driver reference) until the system restarts. */
static int sysKeepImages;
static KEVENT sysListChanged;            /* a route left the list, deferred or reopened, or its core rundown ended */
/* The vendor's unload entry staged at the withdrawal, published as the orphan only once the core has run its
 * driver down (sysReleaseDriver: no callback of the vendor's left running). */
static PDRIVER_OBJECT sysStagedObject;
static PDRIVER_UNLOAD sysStagedUnload;
static VOID sysReleaseDriver(WK6_DRIVER *d);
static VOID sysOutsideLocked(SYS_DRIVER *s, PDRIVER_UNLOAD orphan);
static SYS_CONTROL *sysControls;
static ULONG sysStopPass;
static PDRIVER_OBJECT sysFinishUnload(struct SYS_DRIVER *);
static VOID NTAPI sysFinalize(PDEVICE_OBJECT, PVOID);
static PDEVICE_OBJECT sysWorkDevice;
static NDIS_HANDLE sysPacketPool;
/* Every packet of the pool may be indicated with NdisMIndicateReceivePacket,
 * whose protocol may keep it and use its ProtocolReserved: the Windows 2000
 * DDK ndis.h gives PROTOCOL_RESERVED_SIZE_IN_PACKET as the least a miniport
 * that indicates packets must allocate. With none, a protocol that keeps a
 * packet (MSTCP.VXD on 98 SE) writes past the descriptor into the pool. */
#ifndef PROTOCOL_RESERVED_SIZE_IN_PACKET
#define PROTOCOL_RESERVED_SIZE_IN_PACKET (4 * sizeof(PVOID))
#endif
#ifdef WKN6_ROUTE_9X
static NDIS_HANDLE sysBufferPool;        /* the receive copies' NDIS_BUFFERs (record 0119, section 4.9) */
#endif
static volatile LONG sysLevel;
/* Timer callbacks running in an image; a halt returns to the native NDIS
 * only when none runs, so the image is not left inside one (record 0118). */
static volatile LONG sysTimerCallbacks;
static const WK6_BENEATH sysBeneath;
static NTSTATUS NTAPI sysDispatch(PDEVICE_OBJECT, PIRP);
static NTSTATUS NTAPI sysAddDevice(PDRIVER_OBJECT, PDEVICE_OBJECT);
static VOID NTAPI sysUnload(PDRIVER_OBJECT);
static int sysDeleteControl(SYS_CONTROL *, WK6_DEVICE *);
static int sysDeleteControls(SYS_DRIVER *);

static SYS_CONFIGURATION *sysNewConfiguration(void)
{
    SYS_CONFIGURATION *config = ExAllocatePoolWithTag(NonPagedPool, sizeof(*config), SYS_TAG);
    if (config) {
        clearBytes(config, sizeof(*config));
        config->References = 1;
        KeInitializeMutex(&config->Mutex, 0);
    }
    return config;
}

/* A configuration over NDIS's handle, which it owns; NULL (and the handle
 * closed) with no memory. */
static SYS_CONFIGURATION *sysAdoptConfiguration(PVOID handle)
{
    SYS_CONFIGURATION *config = sysNewConfiguration();
    if (config) config->Native = handle;
    else NdisCloseConfiguration(handle);
    return config;
}

/* A late configuration over an open key, which it owns; NULL (and the key
 * closed) with no memory. */
static SYS_CONFIGURATION *sysLateConfiguration(HANDLE key)
{
    SYS_CONFIGURATION *config = sysNewConfiguration();
    if (config) {
        config->Key = key;
        config->Late = 1;
    } else if (key) ZwClose(key);
    return config;
}

#define SYS_KEY_ACCESS (KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS)

#if !defined(WK6SYS_TEST) && !defined(WKN6_ROUTE_9X)
/* Windows 2000 and XP DDKs, ntifs.h; exported by both kernels. */
NTKERNELAPI NTSTATUS ObOpenObjectByPointer(PVOID object, ULONG attributes, PACCESS_STATE access,
    ACCESS_MASK desired, POBJECT_TYPE type, KPROCESSOR_MODE mode, PHANDLE handle);
#endif

/* The adapter's driver key as a kernel handle (OBJ_KERNEL_HANDLE): the
 * image's later configuration calls may come in any process's thread, and
 * IoOpenDeviceRegistryKey's handle is not documented as one. Opened while
 * Initialize runs, in the system thread NDIS initializes from. */
static HANDLE sysOpenDriverKey(PDEVICE_OBJECT pdo)
{
    HANDLE opened = NULL, key = NULL;
    PVOID object;
    if (!pdo || !NT_SUCCESS(IoOpenDeviceRegistryKey(pdo, PLUGPLAY_REGKEY_DRIVER, SYS_KEY_ACCESS, &opened)))
        return NULL;
#ifdef WKN6_ROUTE_9X
    /* Record 0119: NTKERN's registry handles are the VMM's keys, one table
     * for every thread, and the 98 family's kernel has no object behind
     * them (no ObOpenObjectByPointer): the handle is kept as it is. */
    (void)object;
    (void)key;
    return opened;
#else
    if (NT_SUCCESS(ObReferenceObjectByHandle(opened, SYS_KEY_ACCESS, NULL, KernelMode, &object, NULL))) {
        if (!NT_SUCCESS(ObOpenObjectByPointer(object, OBJ_KERNEL_HANDLE, NULL, SYS_KEY_ACCESS, NULL,
                KernelMode, &key)))
            key = NULL;
        ObDereferenceObject(object);
    }
    ZwClose(opened);
    return key;
#endif
}

#ifdef WKN6_ROUTE_9X
static VOID sysFreeNativeString(SYS_NATIVE_STRING *entry)
{
    if (entry->Text) ExFreePool(entry->Text);
    ExFreePool(entry);
}

static VOID sysFreeNativeStrings(SYS_CONFIGURATION *config)
{
    SYS_NATIVE_STRING *entry;
    while ((entry = config->NativeStrings) != NULL) {
        config->NativeStrings = entry->Next;
        sysFreeNativeString(entry);
    }
}
#endif

/* At the end of Initialize, successful or not, while NDIS's handle is
 * still valid: close it; the adapter's configuration, and every upper open
 * over it, is late from here on. What earlier reads gave was copied into
 * the upper opens, so nothing they hold goes with NDIS's handle. */
static VOID sysConfigurationLate(SYS_CONFIGURATION *config, PDEVICE_OBJECT pdo)
{
    HANDLE key = NULL;
    if (!config) return;
    /* still in Initialize's system thread: one more try at the driver key */
    if (!config->Key) key = sysOpenDriverKey(pdo);
    KeWaitForSingleObject(&config->Mutex, Executive, KernelMode, FALSE, NULL);
    if (config->Native) NdisCloseConfiguration(config->Native);
    config->Native = NULL;
#ifdef WKN6_ROUTE_9X
    sysFreeNativeStrings(config);
#endif
    if (!config->Key) config->Key = key;
    else if (key) ZwClose(key);
    config->Late = 1;
    KeReleaseMutex(&config->Mutex, FALSE);
}

static VOID sysReleaseConfiguration(SYS_CONFIGURATION *config)
{
    SYS_PARAMETER *p;
    if (config && InterlockedDecrement(SYS_INTERLOCKED_TARGET(config->References)) == 0) {
        if (config->Native) NdisCloseConfiguration(config->Native);
#ifdef WKN6_ROUTE_9X
        sysFreeNativeStrings(config);
#endif
        if (config->Key) ZwClose(config->Key);
        while ((p = config->Parameters) != NULL) {
            config->Parameters = p->Next;
            ExFreePool(p);
        }
        if (config->Name) ExFreePool(config->Name);
        if (config->Root) sysReleaseConfiguration(config->Root);
        ExFreePool(config);
    }
}

/* The core lock also covers the route's dispatch tables and device map.
 * DriverEntry and the PnP manager serialize publication of driver entries. */
static SYS_DRIVER *sysFindDriver(PDRIVER_OBJECT object, PVOID wrapper)
{
    SYS_DRIVER *s;
    for (s = sysDrivers; s; s = s->Next)
        if (object ? s->Object == object : s->Wrapper == wrapper) break;
#ifdef WKN6_TRACE
    if (!s) {
        if (object)
            WK6_TRACE_FAIL("sysFindDriver", "object-lookup", WKN6_STATUS_FAILURE);
        else
            WK6_TRACE_FAIL("sysFindDriver", "wrapper-lookup", WKN6_STATUS_FAILURE);
    }
#endif
    return s;
}

static SYS_ADAPTER *sysFindAdapter(SYS_DRIVER *s, PDEVICE_OBJECT pdo, PDEVICE_OBJECT fdo)
{
    SYS_ADAPTER *a;
    for (a = s->Adapters; a; a = a->Next)
        if (pdo ? a->Pdo == pdo : a->Fdo == fdo) break;
    return a;
}

/* The finalizer of a deferred unload, claimed under the core lock by the
 * one caller that finds nothing left: no adapter, no filter, no route call. */
static PSYS_ITEM sysClaimFinalizerLocked(SYS_DRIVER *s)
{
    if (!s->UnloadPending || s->Finalizing || !s->Finalizer || s->Calls || s->Filters || s->Adapters)
        return NULL;
    s->Finalizing = 1;                   /* the item stays parked in the route for the routine */
    return s->Finalizer;
}

static VOID sysDropCall(SYS_DRIVER *s)
{
    PSYS_ITEM item;
    KIRQL irql;
    Wk6Lock(&irql);
    if (!--s->Calls) KeSetEvent(&s->Changed, IO_NO_INCREMENT, FALSE);
    item = sysClaimFinalizerLocked(s);
    Wk6Unlock(irql);
    /* The claimant owns the route from here; the work item runs it at
     * PASSIVE_LEVEL, off this dispatch stack. */
    if (item) sysItemQueue(item, sysFinalize, DelayedWorkQueue, s);
}

/* The route's filter devices: the extension directly follows the device
 * object and the device object extension follows the extension (checked
 * when each filter is created), so the test reads only bytes inside the
 * device's own allocation, whatever device of the driver it is given. */
static int sysFilterLayout(PDEVICE_OBJECT device)
{
    PUCHAR extension = device->DeviceExtension;
    return extension == (PUCHAR)(device + 1) && device->DeviceObjectExtension &&
        (PUCHAR)device->DeviceObjectExtension >= extension + sizeof(SYS_FILTER);
}

static SYS_FILTER *sysFilterOf(PDEVICE_OBJECT device)
{
    SYS_FILTER *f = device->DeviceExtension;
    if (!sysFilterLayout(device)) return NULL;
    if (f->Signature != SYS_FILTER_SIGNATURE || f->Self != device || f->Check != ~(ULONG_PTR)device)
        return NULL;
    return f;
}

/* A filter device the I/O manager still lists for the driver: it lists a
 * deleted device until its last open goes (its last close is still to be
 * sent), and it unloads no driver with a device listed, so the route keeps
 * its dispatch for as long as Windows can still send such a device a
 * request through its own bookkeeping. Windows XP and later enumerate the
 * list with references (IoEnumerateDeviceObjectList). Windows 2000 has no
 * such call and its list cannot be read safely (the I/O manager's lock is
 * not exported), so there the route's own count of filters attaching or
 * active answers: a filter device is unnamed and never the device an open
 * parses (opens count on the PDO), so no open keeps a removed, detached
 * filter listed. When it cannot tell (no memory), it answers that one
 * remains. */
typedef NTSTATUS (NTAPI *SYS_ENUMERATE_DEVICES)(PDRIVER_OBJECT, PDEVICE_OBJECT *, ULONG, PULONG);

#ifdef WKN6_ROUTE_9X
/* The 98 family's route attaches no filter device (record 0119, section
 * 4.7), and MmGetSystemRoutineAddress is not exported there. */
static int sysFilterDevicesRemain(SYS_DRIVER *s)
{
    KIRQL irql;
    int found;
    Wk6Lock(&irql);
    found = s->Filters != 0;
    Wk6Unlock(irql);
    return found;
}
#else
static int sysFilterDevicesRemain(SYS_DRIVER *s)
{
    static SYS_ENUMERATE_DEVICES enumerate;
    static int resolved;
    PDRIVER_OBJECT object = s->Object;
    PDEVICE_OBJECT *list;
    ULONG count = 0, i;
    NTSTATUS status;
    KIRQL irql;
    int found = 0;
    if (!resolved) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, L"IoEnumerateDeviceObjectList");
        enumerate = (SYS_ENUMERATE_DEVICES)MmGetSystemRoutineAddress(&name);
        resolved = 1;
    }
    if (!enumerate) {
        Wk6Lock(&irql);
        found = s->Filters != 0;
        Wk6Unlock(irql);
        return found;
    }
    for (;;) {
        status = enumerate(object, NULL, 0, &count);
        if (status != STATUS_BUFFER_TOO_SMALL || !count) return 0;
        list = ExAllocatePoolWithTag(NonPagedPool, count * sizeof(*list), SYS_TAG);
        if (!list) return 1;
        status = enumerate(object, list, count * sizeof(*list), &count);
        if (NT_SUCCESS(status)) break;
        ExFreePool(list);
        if (status != STATUS_BUFFER_TOO_SMALL) return 1;
    }
    for (i = 0; i < count; ++i) {
        if (sysFilterOf(list[i])) found = 1;
        ObDereferenceObject(list[i]);
    }
    ExFreePool(list);
    return found;
}
#endif

#ifdef WK6_NATIVE_DIAG
/* The existing route dispatch hook owns these exact device objects.
 * A retired extension stays on the list through close of its last handle. */
typedef struct SYS_DIAG {
    struct SYS_DIAG *Next;
    PDEVICE_OBJECT Device;
    ULONG Number;
    unsigned Active, Opens;
    BOOLEAN Closing, Deleted;
    KEVENT Drained;
    KSPIN_LOCK TableLock;
    WK_DIAG_TABLE *Table;
} SYS_DIAG;

static SYS_DIAG *sysDiagDevices;
static KSPIN_LOCK sysDiagLock;
static const GUID sysDiagClass = {
    0xa7d641da, 0x5483, 0x47bc, {0x9b, 0x6d, 0xe8, 0xfd, 0x42, 0x13, 0x64, 0x97}
};

typedef char Wk6DiagCodeHolds[(IOCTL_WKN_NDIS_SNAPSHOT ==
    CTL_CODE(FILE_DEVICE_NETWORK, 0x900, METHOD_BUFFERED, FILE_READ_ACCESS)) ? 1 : -1];

static void sysDiagUnlinkLocked(SYS_DIAG *diag)
{
    SYS_DIAG **link;
    for (link = &sysDiagDevices; *link && *link != diag; link = &(*link)->Next) {}
    ASSERT(*link == diag);
    if (*link) *link = diag->Next;
}

/* A delete-pending diagnostic object with an idle open still needs
 * sysDispatch for close. Called at PASSIVE_LEVEL during route withdrawal. */
static int sysDiagDevicesRemain(PDRIVER_OBJECT object)
{
    SYS_DIAG *diag;
    KIRQL irql;
    KeAcquireSpinLock(&sysDiagLock, &irql);
    for (diag = sysDiagDevices; diag && diag->Device->DriverObject != object; diag = diag->Next) {}
    KeReleaseSpinLock(&sysDiagLock, irql);
    return diag != NULL;
}

/* Core/face lock held through this callback. That lock serializes the
 * driver lookup and s->Diag with open/retire, which detaches the table
 * before draining readers. Take only this device's resident table lock
 * (Windows 2000 DDK ntddk.h, <= DISPATCH_LEVEL). */
static void sysDiagPublish(WK6_ADAPTER *a, ULONG operation)
{
    SYS_DRIVER *s = sysFindDriver(a->Driver->Object, NULL);
    SYS_DIAG *diag = s ? s->Diag : NULL;
    KIRQL old;
    if (!diag) return;
    KeAcquireSpinLock(&diag->TableLock, &old);
    WkDiagPublish(diag->Table, operation, &a->DiagTicket, &a->DiagRow, a->DiagRefresh);
    KeReleaseSpinLock(&diag->TableLock, old);
}

static void sysDiagOpen(SYS_DRIVER *s)
{
    WCHAR deviceText[WK_DIAG_NAME_CHARS], linkText[WK_DIAG_NAME_CHARS];
    UNICODE_STRING name, link, security;
    PDEVICE_OBJECT device;
    WK_DIAG_TABLE *table;
    SYS_DIAG *diag;
    WK6_ADAPTER *a;
    ULONG i;
    KIRQL irql, diagIrql;
    NTSTATUS status;

    table = ExAllocatePoolWithTag(NonPagedPool, sizeof(*table), SYS_TAG);
    if (!table) return;
    clearBytes(table, sizeof(*table));
    RtlInitUnicodeString(&security, WK_DEVICESEC_DIAG_SDDL);
    for (i = 0; i < WK_DIAG_ROWS; ++i) {
        WkDiagNtName(&name, deviceText, L"\\Device\\", L"WKN6DIAG", i);
        status = WdmlibIoCreateDeviceSecure(s->Object, sizeof(*diag), &name,
            FILE_DEVICE_NETWORK, FILE_DEVICE_SECURE_OPEN, FALSE, &security,
            &sysDiagClass, &device);
        if (status == STATUS_OBJECT_NAME_COLLISION) continue;
        if (!NT_SUCCESS(status)) break;
        WkDiagNtName(&link, linkText, L"\\DosDevices\\", L"WKN6DIAG", i);
        status = IoCreateSymbolicLink(&link, &name);
        if (!NT_SUCCESS(status)) {
            IoDeleteDevice(device);
            if (status == STATUS_OBJECT_NAME_COLLISION) continue;
            break;
        }

        diag = device->DeviceExtension;
        clearBytes(diag, sizeof(*diag));
        diag->Device = device;
        diag->Number = i;
        diag->Table = table;
        KeInitializeEvent(&diag->Drained, NotificationEvent, TRUE);
        KeInitializeSpinLock(&diag->TableLock);
        Wk6Lock(&irql);
        for (a = adapters; a; a = a->Next)
            if (a->Driver->Object == s->Object && !a->Removing)
                WkDiagPublish(table, WK_DIAG_REGISTER, &a->DiagTicket, &a->DiagRow, a->DiagRefresh);
        KeAcquireSpinLock(&sysDiagLock, &diagIrql);
        diag->Next = sysDiagDevices;
        sysDiagDevices = s->Diag = diag;
        device->Flags &= ~DO_DEVICE_INITIALIZING;
        KeReleaseSpinLock(&sysDiagLock, diagIrql);
        Wk6Unlock(irql);
        return;
    }
    ExFreePool(table);
}

static void sysDiagRetire(SYS_DRIVER *s)
{
    SYS_DIAG *diag;
    WK6_ADAPTER *a;
    KIRQL irql, diagIrql;
    WCHAR linkText[WK_DIAG_NAME_CHARS];
    UNICODE_STRING link;

    Wk6Lock(&irql);
    diag = s->Diag;
    if (!diag) {
        Wk6Unlock(irql);
        return;
    }
    KeAcquireSpinLock(&sysDiagLock, &diagIrql);
    diag->Closing = TRUE;
    s->Diag = NULL;
    KeReleaseSpinLock(&sysDiagLock, diagIrql);
    for (a = adapters; a; a = a->Next)
        if (a->Driver->Object == s->Object) a->DiagTicket.Generation = 0;
    Wk6Unlock(irql);

    WkDiagNtName(&link, linkText, L"\\DosDevices\\", L"WKN6DIAG", diag->Number);
    IoDeleteSymbolicLink(&link);
    KeWaitForSingleObject(&diag->Drained, Executive, KernelMode, FALSE, NULL);
    ExFreePool(diag->Table);
    diag->Table = NULL;
    /* Hold a reference while marking the exact object delete-pending.
     * The I/O manager owns the remaining references of any idle opens. */
    ObReferenceObject(diag->Device);
    IoDeleteDevice(diag->Device);
    KeAcquireSpinLock(&sysDiagLock, &irql);
    diag->Deleted = TRUE;
    if (!diag->Opens) sysDiagUnlinkLocked(diag);
    KeReleaseSpinLock(&sysDiagLock, irql);
    ObDereferenceObject(diag->Device);
}

/* PASSIVE_LEVEL, Windows 2000 DDK MiniportInitialize and MiniportHalt.
 * Count both initializes in progress and initialized adapters. A failed
 * first initialize releases the same reservation as the last halt. */
static void sysDiagTake(SYS_DRIVER *s)
{
    KeWaitForSingleObject(&s->DiagMutex, Executive, KernelMode, FALSE, NULL);
    ++s->DiagUsers;
    if (!s->Diag) sysDiagOpen(s);
    KeReleaseMutex(&s->DiagMutex, FALSE);
}

static void sysDiagDrop(SYS_DRIVER *s)
{
    KeWaitForSingleObject(&s->DiagMutex, Executive, KernelMode, FALSE, NULL);
    ASSERT(s->DiagUsers);
    if (s->DiagUsers && !--s->DiagUsers) sysDiagRetire(s);
    KeReleaseMutex(&s->DiagMutex, FALSE);
}

/* Create and user DeviceControl require PASSIVE_LEVEL. Cleanup and close
 * do not use the table. Windows 2000 DDK ntddk.h/wdm.h IRP, FILE_OBJECT,
 * IO_SECURITY_CONTEXT and DEVICE_OBJECT, and DDK DispatchCreate,
 * DispatchDeviceControl, Buffer Descriptions for I/O Control Codes and
 * IoCompleteRequest. The secure namespace uses WDK 7.1 IoCreateDeviceSecure. */
static BOOLEAN sysDiagDispatch(PDEVICE_OBJECT device, PIRP irp, PIO_STACK_LOCATION sp,
    NTSTATUS *result)
{
    SYS_DIAG *diag;
    KIRQL irql;
    ULONG bytes = 0;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    BOOLEAN read = FALSE, admitted = FALSE, directRead = FALSE;
    PFILE_OBJECT file = sp->FileObject;

    if (sp->MajorFunction == IRP_MJ_CREATE && irp->RequestorMode == UserMode &&
        KeGetCurrentIrql() == PASSIVE_LEVEL)
        directRead = WkDiagDirectRead(sp);
    KeAcquireSpinLock(&sysDiagLock, &irql);
    for (diag = sysDiagDevices; diag && diag->Device != device; diag = diag->Next) {}
    if (!diag) {
        KeReleaseSpinLock(&sysDiagLock, irql);
        return FALSE;
    }
    switch (sp->MajorFunction) {
    case IRP_MJ_CLEANUP:
        status = STATUS_SUCCESS;
        break;
    case IRP_MJ_CLOSE:
        if (file && file->FsContext == diag) {
            file->FsContext = NULL;
            if (!--diag->Opens && diag->Deleted) sysDiagUnlinkLocked(diag);
        }
        status = STATUS_SUCCESS;
        break;
    case IRP_MJ_CREATE:
    case IRP_MJ_DEVICE_CONTROL:
        if (diag->Closing) {
            status = STATUS_DELETE_PENDING;
        } else if (irql != PASSIVE_LEVEL) {
            status = STATUS_INVALID_DEVICE_STATE;
        } else if (irp->RequestorMode != UserMode || !file) {
            status = STATUS_ACCESS_DENIED;
        } else if (sp->MajorFunction == IRP_MJ_CREATE) {
            if (directRead) {
                bytes = FILE_OPENED;
                file->FsContext = diag;
                ++diag->Opens;
                admitted = TRUE;
                status = STATUS_SUCCESS;
            } else status = STATUS_ACCESS_DENIED;
        } else if (sp->Parameters.DeviceIoControl.IoControlCode == IOCTL_WKN_NDIS_SNAPSHOT) {
            if (file->FsContext == diag) admitted = read = TRUE;
            else status = STATUS_ACCESS_DENIED;
        }
        break;
    }
    if (admitted && !diag->Active++) KeClearEvent(&diag->Drained);
    KeReleaseSpinLock(&sysDiagLock, irql);

    if (read) {
        PVOID b = irp->AssociatedIrp.SystemBuffer;
        LARGE_INTEGER time;
        int fill;
        KeAcquireSpinLock(&diag->TableLock, &irql);
        NdisGetSystemUpTimeEx(&time);
        fill = WkDiagFill(diag->Table, 0, (ULONG)time.QuadPart,
            b, sp->Parameters.DeviceIoControl.InputBufferLength,
            b, sp->Parameters.DeviceIoControl.OutputBufferLength);
        KeReleaseSpinLock(&diag->TableLock, irql);
        status = WkDiagNtStatus(fill);
        if (fill == WK_DIAG_OK) bytes = sizeof(WK_DIAG_REPLY);
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    if (admitted) {
        KeAcquireSpinLock(&sysDiagLock, &irql);
        if (!--diag->Active) KeSetEvent(&diag->Drained, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&sysDiagLock, irql);
    }
    *result = status;
    return TRUE;
}
#endif

static VOID __stdcall sysInitializeWrapper(PVOID *wrapper, PVOID object, PVOID path, PVOID reserved)
{
    PUNICODE_STRING name = path;
    unsigned bytes = name && name->Buffer ? name->Length : 0;
    SYS_DRIVER *s = ExAllocatePoolWithTag(NonPagedPool, sizeof(*s) + bytes, SYS_TAG);
    KIRQL irql;
    *wrapper = NULL;
    if (!s) {
        WK6_TRACE_FAIL("sysInitializeWrapper", "driver-allocation", WKN6_STATUS_RESOURCES);
        return;
    }
    clearBytes(s, sizeof(*s));
    s->Object = object;
    if (bytes) {
        s->RegistryPath.Buffer = (PWSTR)(s + 1);
        s->RegistryPath.Length = s->RegistryPath.MaximumLength = (USHORT)bytes;
        copyBytes(s->RegistryPath.Buffer, name->Buffer, bytes);
    }
    KeInitializeEvent(&s->Changed, NotificationEvent, FALSE);
    KeInitializeMutex(&s->ControlMutex, 0);
#ifdef WK6_NATIVE_DIAG
    KeInitializeMutex(&s->DiagMutex, 0);
#endif
#ifdef WKN6_ROUTE_9X
    KeInitializeMutex(&s->NativeMutex, 0);
#endif
    NdisMInitializeWrapper(wrapper, object, path, reserved);
    if (!*wrapper) {
        ExFreePool(s);
        WK6_TRACE_FAIL("sysInitializeWrapper", "native-refused", WKN6_STATUS_RESOURCES);
        return;
    }
    s->Wrapper = *wrapper;
    Wk6Lock(&irql);
    s->Next = sysDrivers;
    sysDrivers = s;
    Wk6Unlock(irql);
}

#if defined(WKN6_NDIS50) && !defined(WKN6_ROUTE_9X)
#define SYS_TAP_USB_QUALIFY 1
#endif
#ifndef WKN6_ROUTE_9X
#define SYS_TAP_USB_GONE 1
#endif
#if defined(WKN6_TRACE) || defined(SYS_TAP_USB_GONE)
/* Forward the vendor's requests to the native lower device. The trace
 * images log USB requests and completions. On every NT route the tap
 * fails a removed device's URBs itself, at once (record 0122, section
 * 5.3.2). Windows 2000 also needs per-device pipe limits set before
 * native selection (records 0122 and 0142). */
#define SYS_URB_SUBMIT 0x00220003UL      /* IOCTL_INTERNAL_USB_SUBMIT_URB */
#define SYS_URB_BULK 0x0009              /* URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER */
#define SYS_URB_IN 0x00000001UL          /* USBD_TRANSFER_DIRECTION_IN */
#include "wkn6sys_usb.h"

#ifdef WKN6_TRACE
#define SYS_TAP_BULK(u) ((u)->Hdr.Function == SYS_URB_BULK && \
    (u)->Hdr.Length >= offsetof(SYS_URB_TRANSFER, TransferBuffer))
static volatile LONG sysTapInDone, sysTapInLogged, sysTapBigIn;
#endif

#define SYS_URB_SELECT_CONFIG 0
#define SYS_URB_SELECT_INTERFACE 1
#define SYS_URB_CONTROL_TRANSFER 0x0008
#define SYS_URB_GET_DESCRIPTOR 0x000b
#define SYS_USB_CONFIG_DESCRIPTOR 2
#define SYS_USB_BULK_OUT 0x08
#define SYS_USB_PIPE_BULK 2
#define SYS_USB_FIRMWARE_CAP 12288
/* The Windows 2000 DDK's usbdi.h sets USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE
 * to PAGE_SIZE, and 2000's USBD refuses a transfer longer than the cap
 * a pipe was selected with. XP and later ignore the field. */
#define SYS_USB_DEFAULT_CAP 4096UL
#define SYS_USB_BULK_CAP 65536UL
#define SYS_USBD_DEVICE_GONE 0xC0007000UL   /* USBD_STATUS_DEVICE_GONE, 2000 DDK usbdi.h */

/* The MT7612U keeps its firmware pipe path; every other USB device has
 * its bulk pipes raised from the default cap. No device list is kept. */
enum { SYS_USB_UNQUALIFIED, SYS_USB_MT7612U, SYS_USB_BULK_RAISE };

typedef struct {
    LONG References;
    const UCHAR *Buffer;
    unsigned Length;
    UCHAR Descriptor[1];
} SYS_TAP_CONFIG;

#ifdef WKN6_TRACE
/* IN endpoint numbers are the low four bits of bEndpointAddress
 * (Windows 2000 DDK usb100.h). Slot zero counts unmatched IN URBs. */
typedef struct {
    PVOID Pipe;
    ULONG Submits, Completes, Status, UsbdStatus, Bytes;
    UCHAR Interface;
    int Bulk;
} SYS_TAP_IN;
#endif

#ifdef WKN6_TRACE
typedef struct SYS_TAP_PIPE_TRACE {
    struct SYS_TAP_PIPE_TRACE *Next;
    PVOID Handle;
    ULONG MaximumRequested;
} SYS_TAP_PIPE_TRACE;
#endif

#define SYS_TAP_SIGNATURE 0x70543657UL

typedef struct SYS_TAP_EXTENSION {
    ULONG Signature;
    struct SYS_TAP_EXTENSION *Link;
    PDEVICE_OBJECT Tap, Pdo, Next;
    /* The dispatch finds a tap by its signature, with no lock and no list
     * walk, since every URB of the device passes here. Live is 1 while the
     * tap is published, plus one for each dispatch between its check of
     * Retired and the references it takes; the removal sets Retired, drops
     * the 1 and waits on Drained for those (sysTapReference, sysTapRemove). */
    volatile LONG Live, Retired;
    KEVENT Drained;
    int Qualify;
#ifdef SYS_TAP_USB_QUALIFY
    int Removed;
    ULONG ConfigSequence;
    SYS_TAP_CONFIG *Config;
#endif
#ifdef SYS_TAP_USB_GONE
    /* Gone: the latest native URB completion was USBD_STATUS_DEVICE_GONE
     * or STATUS_DEVICE_NOT_CONNECTED. Surprised: the route saw the PDO's
     * IRP_MN_SURPRISE_REMOVAL since its last start. With both, later URBs
     * fail at once with those statuses, as Windows' hub fails a port's
     * requests once its device has left; 2000's and Server 2003's stacks
     * hold each one until the client's own timeout (record 0122, section 5.3.2). */
    volatile int Gone, Surprised;
#endif
#ifdef WKN6_TRACE
#ifndef SYS_TAP_USB_QUALIFY
    int Removed;
#endif
    SYS_TAP_PIPE_TRACE *PipeTrace;
    SYS_TAP_IN In[16];
#endif
} SYS_TAP_EXTENSION;

static SYS_TAP_EXTENSION *sysTaps;

#ifdef SYS_TAP_USB_QUALIFY
/* USB descriptor offsets and types are from the Windows 2000 DDK's
 * usb100.h. A partial configuration cannot rule out a duplicate match. */
static unsigned sysUsbConfigLength(const UCHAR *desc, ULONG bytes)
{
    unsigned total;

    if (bytes < 9 || desc[0] < 9 || desc[1] != SYS_USB_CONFIG_DESCRIPTOR) return 0;
    total = desc[2] | ((unsigned)desc[3] << 8);
    return total >= desc[0] && total <= bytes ? total : 0;
}

/* With index, find the single bulk OUT 0x08 pipe. With pipes, raise every
 * bulk pipe still at the default cap; interrupt and isochronous pipes keep
 * theirs. Either way the interface must be found in the descriptor. */
static int sysUsbPipeIndex(const UCHAR *desc, unsigned total,
    const SYS_USB_INTERFACE *iface, ULONG *index, SYS_USB_PIPE *pipes)
{
    unsigned offset, length, type;
    ULONG count = 0;
    int found = 0, match = 0;

    for (offset = desc[0]; offset < total; offset += length) {
        if (total - offset < 2) return 0;
        length = desc[offset];
        type = desc[offset + 1];
        if (length < 2 || length > total - offset) return 0;
        if (type == 4) {
            if (length < 9 || (match && count != iface->NumberOfPipes)) return 0;
            match = desc[offset + 2] == iface->InterfaceNumber &&
                desc[offset + 3] == iface->AlternateSetting;
            if (match) {
                if (found || desc[offset + 4] != iface->NumberOfPipes) return 0;
                found = 1;
                count = 0;
            }
        } else if (type == 5) {
            if (length < 7) return 0;
            if (match) {
                if (count >= iface->NumberOfPipes) return 0;
                if (index && desc[offset + 2] == SYS_USB_BULK_OUT &&
                        (desc[offset + 3] & 3) == SYS_USB_PIPE_BULK) {
                    if (*index != (ULONG)-1) return 0;
                    *index = count;
                }
                if (pipes && (desc[offset + 3] & 3) == SYS_USB_PIPE_BULK &&
                        pipes[count].MaximumTransferSize == SYS_USB_DEFAULT_CAP)
                    pipes[count].MaximumTransferSize = SYS_USB_BULK_CAP;
                ++count;
            }
        }
    }
    return (index || found) && (!match || count == iface->NumberOfPipes);
}

static int sysUsbValidInterface(const SYS_USB_INTERFACE *iface, size_t left)
{
    const size_t header = offsetof(SYS_USB_INTERFACE, Pipes);

    return left >= header && iface->Length >= header && iface->Length <= left &&
        !(iface->Length % sizeof(PVOID)) &&
        iface->NumberOfPipes <= (iface->Length - header) / sizeof(SYS_USB_PIPE) &&
        !((iface->Length - header) % sizeof(SYS_USB_PIPE));
}

/* The pipe types in a select URB are outputs, so the configuration
 * descriptor read before it names the bulk pipes. Every interface must
 * match the descriptor before any pipe changes. Returns 1 if the pass
 * that writes ran. */
static int sysRaiseUsbBulkCaps(SYS_URB_CONFIG *urb, const SYS_TAP_CONFIG *config)
{
    size_t start = offsetof(SYS_URB_CONFIG, Interface), offset;
    int write;

    for (write = 0; write <= 1; ++write) {
        for (offset = start; offset < urb->Hdr.Length; ) {
            SYS_USB_INTERFACE *iface = (SYS_USB_INTERFACE *)((UCHAR *)urb + offset);
            if (!sysUsbValidInterface(iface, urb->Hdr.Length - offset)) return 0;
            offset += iface->Length;
            if (iface->InterfaceNumber == 0xff || iface->AlternateSetting == 0xff) continue;
            if (!sysUsbPipeIndex(config->Descriptor, config->Length, iface,
                    NULL, write ? iface->Pipes : NULL)) return 0;
        }
    }
    return 1;
}

static SYS_USB_PIPE *sysQualifyUsbConfig(SYS_URB_CONFIG *urb, const UCHAR *desc, unsigned bytes)
{
    size_t offset = offsetof(SYS_URB_CONFIG, Interface);
    SYS_USB_PIPE *target = NULL;

    while (offset < urb->Hdr.Length) {
        size_t left = urb->Hdr.Length - offset;
        SYS_USB_INTERFACE *iface = (SYS_USB_INTERFACE *)((UCHAR *)urb + offset);
        ULONG index = (ULONG)-1;
        if (!sysUsbValidInterface(iface, left)) return NULL;
        offset += iface->Length;
        if (iface->InterfaceNumber == 0xff || iface->AlternateSetting == 0xff) continue;
        if (!sysUsbPipeIndex(desc, bytes, iface, &index, NULL)) return NULL;
        if (index != (ULONG)-1) {
            if (target) return NULL;
            target = &iface->Pipes[index];
            if (target->EndpointAddress && target->EndpointAddress != SYS_USB_BULK_OUT)
                return NULL;
        }
    }
    return target;
}

#endif /* SYS_TAP_USB_QUALIFY */

#ifdef SYS_TAP_USB_GONE
/* DevicePropertyHardwareID is a MULTI_SZ. Match the MT7612U's VID/PID form
 * or its revision-qualified form; any other ID on the USB bus selects the
 * bulk cap raise. Other buses stay unqualified. PASSIVE_LEVEL only
 * (IoGetDeviceProperty, PagedPool); sysTapFor calls it only at
 * PASSIVE_LEVEL. */
static int sysUsbQualification(PDEVICE_OBJECT pdo)
{
    static const char id[] = "USB\\VID_0E8D&PID_7612";
    WCHAR local[256], *ids = local;
    ULONG bytes, size = sizeof(local), count, start, end, i;
    NTSTATUS status;
    int match = SYS_USB_UNQUALIFIED, usb = 0;

    if (!pdo) return match;
    status = IoGetDeviceProperty(pdo, DevicePropertyHardwareID, size, ids, &bytes);
    if (status == STATUS_BUFFER_TOO_SMALL && bytes > size) {
        size = bytes;
        ids = ExAllocatePoolWithTag(PagedPool, size, SYS_TAG);
        if (!ids) return 0;
        status = IoGetDeviceProperty(pdo, DevicePropertyHardwareID, size, ids, &bytes);
    }
    if (NT_SUCCESS(status) && bytes <= size && bytes % sizeof(WCHAR) == 0) {
        count = bytes / sizeof(WCHAR);
        for (start = 0; start < count && ids[start]; start = end + 1) {
            for (end = start; end < count && ids[end]; ++end) ;
            if (end == count) break;
            for (i = 0; i < sizeof(id) - 1 && start + i < end; ++i) {
                WCHAR ch = ids[start + i];
                if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
                if (ch != id[i]) break;
            }
            /* "USB\" is the bus prefix of every USB hardware ID. */
            if (i >= 4) usb = 1;
            if (i == sizeof(id) - 1 && (start + i == end || ids[start + i] == '&')) {
                match = SYS_USB_MT7612U;
                break;
            }
        }
    }
    if (ids != local) ExFreePool(ids);
    return match == SYS_USB_UNQUALIFIED && usb ? SYS_USB_BULK_RAISE : match;
}

#endif /* SYS_TAP_USB_GONE */

#ifdef WKN6_TRACE
static VOID sysTapMapPipes(const SYS_URB_HEADER *urb, size_t start, int config,
    SYS_TAP_EXTENSION *ext)
{
    const UCHAR *bytes = (const UCHAR *)urb;
    unsigned interfaceNumber = config ? 0 : ((const SYS_USB_INTERFACE *)(bytes + start))->InterfaceNumber;
    size_t offset;
    unsigned i;
    KIRQL irql;

    Wk6Lock(&irql);
    for (i = 1; i < 16; ++i) {
        if (config || ext->In[i].Interface == interfaceNumber) {
            ext->In[i].Pipe = NULL;
            ext->In[i].Bulk = 0;
        }
    }
    for (offset = start; offset < urb->Length; ) {
        const SYS_USB_INTERFACE *iface = (const SYS_USB_INTERFACE *)(bytes + offset);
        for (i = 0; i < iface->NumberOfPipes; ++i) {
            const SYS_USB_PIPE *pipe = &iface->Pipes[i];
            unsigned ep = pipe->EndpointAddress & 15;
            if ((pipe->EndpointAddress & 0x80) && ep) {
                ext->In[ep].Pipe = pipe->PipeHandle;
                ext->In[ep].Interface = iface->InterfaceNumber;
                ext->In[ep].Bulk = pipe->PipeType == SYS_USB_PIPE_BULK;
            }
        }
        offset += iface->Length;
    }
    Wk6Unlock(irql);
}

static VOID sysTapPipes(const SYS_URB_HEADER *urb, SYS_TAP_EXTENSION *ext)
{
    const size_t pipeOffset = offsetof(SYS_USB_INTERFACE, Pipes);
    const UCHAR *bytes = (const UCHAR *)urb;
    int config = urb->Function == SYS_URB_SELECT_CONFIG;
    size_t start = config ? offsetof(SYS_URB_CONFIG, Interface) :
        offsetof(SYS_URB_INTERFACE, Interface);
    size_t offset;

    /* Validate the whole selection before replacing any mapping. A NULL
     * configuration descriptor with no interface records unconfigures USB. */
    if (urb->Length < start) return;
    if (urb->Length == start &&
            (!config || ((const SYS_URB_CONFIG *)urb)->ConfigurationDescriptor)) return;
    for (offset = start; offset < urb->Length; ) {
        const SYS_USB_INTERFACE *iface = (const SYS_USB_INTERFACE *)(bytes + offset);
        if (urb->Length - offset < pipeOffset ||
                iface->Length < pipeOffset || iface->Length > urb->Length - offset ||
                iface->Length % sizeof(PVOID) ||
                iface->NumberOfPipes > (iface->Length - pipeOffset) / sizeof(SYS_USB_PIPE))
            return;
        offset += iface->Length;
        if (!config && offset != urb->Length) return;
    }
    if (ext) sysTapMapPipes(urb, start, config, ext);

    for (offset = start; offset < urb->Length; ) {
        const SYS_USB_INTERFACE *iface = (const SYS_USB_INTERFACE *)(bytes + offset);
        unsigned i;
        for (i = 0; i < iface->NumberOfPipes; ++i) {
            const SYS_USB_PIPE *pipe = &iface->Pipes[i];
            if (ext) {
                WK6_TRACE_PAIR("urb selected pipe=", (ULONG_PTR)pipe->PipeHandle,
                    "endpoint.packet=", ((ULONG)pipe->EndpointAddress << 16) | pipe->MaximumPacketSize);
                WK6_TRACE_PAIR("urb selected pipe=", (ULONG_PTR)pipe->PipeHandle,
                    "endpoint.type=", ((ULONG)pipe->EndpointAddress << 16) | pipe->PipeType);
                WK6_TRACE_PAIR("urb selected pipe=", (ULONG_PTR)pipe->PipeHandle,
                    "limit=", pipe->MaximumTransferSize);
            } else {
                WK6_TRACE_PAIR("urb select interface.pipe=", ((ULONG)iface->InterfaceNumber << 16) | i,
                    "limit=", pipe->MaximumTransferSize);
            }
        }
        offset += iface->Length;
    }
}

#ifdef SYS_TAP_USB_QUALIFY
static VOID sysTapBulkFields(const SYS_URB_TRANSFER *urb)
{
    if (urb->Hdr.Length < offsetof(SYS_URB_TRANSFER, TransferBufferMdl) + sizeof(PMDL)) return;
    WK6_TRACE_PAIR("urb bulk pipe=", (ULONG_PTR)urb->PipeHandle, "length=", urb->TransferBufferLength);
    WK6_TRACE_PAIR("urb bulk flags=", urb->TransferFlags, "buffer.mdl=",
        (urb->TransferBuffer != NULL ? 2 : 0) | (urb->TransferBufferMdl != NULL ? 1 : 0));
}
#endif

ULONG WkN6SysTraceTickMs(void)
{
    /* KeQueryInterruptTime (ntddk.h) is callable at any IRQL and counts 100 ns units of up time: convert before taking the low 32 bits. */
    return (ULONG)(KeQueryInterruptTime() / 10000);
}

static VOID sysTapInSummary(PVOID tap, const SYS_TAP_IN *in, unsigned ep, int halt)
{
    KIRQL old;
    if (!sysTraceBegin(&old, 1)) return;
    WkN6SysTraceValue(halt ? "WKN6T: urb rx halt tap=" : "WKN6T: urb rx tap=", (ULONG)(ULONG_PTR)tap);
    WkN6SysTraceValue(" ep=", ep ? (0x80 | ep) : 0);
    WkN6SysTraceValue(" submit=", in->Submits);
    WkN6SysTraceValue(" complete=", in->Completes);
    WkN6SysTraceValue(" ntstatus=", in->Status);
    WkN6SysTraceValue(" usbdstatus=", in->UsbdStatus);
    WkN6SysTraceValue(" bytes=", in->Bytes);
    sysTraceEnd(old);
}

static VOID sysTapTraceIn(SYS_TAP_EXTENSION *ext, const SYS_URB_TRANSFER *urb, PIRP irp)
{
    SYS_TAP_IN *in, snapshot;
    PVOID tap = NULL;
    unsigned ep;
    int report = 0;
    KIRQL irql;

    if (!SYS_TAP_BULK(urb)) return;
    Wk6Lock(&irql);
    for (ep = 1; ep < 16; ++ep)
        if (ext->In[ep].Pipe && ext->In[ep].Pipe == urb->PipeHandle) break;
    if (ep == 16) ep = 0;
    in = &ext->In[ep];
    if (!ep || in->Bulk) {
        if (irp) {
            ++in->Completes;
            in->Status = irp->IoStatus.Status;
            in->UsbdStatus = urb->Hdr.Status;
            in->Bytes = urb->TransferBufferLength;
        } else ++in->Submits;
        report = !((in->Submits + in->Completes) & 15);
        if (report) {
            snapshot = *in;
            tap = ext->Tap;
        }
    }
    Wk6Unlock(irql);
    if (report) sysTapInSummary(tap, &snapshot, ep, 0);
}

static VOID sysTapTraceHalt(PVOID pdo)
{
    SYS_TAP_EXTENSION *ext;
    SYS_TAP_IN snapshot[16];
    PVOID tap;
    unsigned ep;
    KIRQL irql;

    Wk6Lock(&irql);
    for (ext = sysTaps; ext && ext->Pdo != pdo; ext = ext->Link) ;
    if (!ext) {
        Wk6Unlock(irql);
        return;
    }
    tap = ext->Tap;
    for (ep = 0; ep < 16; ++ep) snapshot[ep] = ext->In[ep];
    Wk6Unlock(irql);
    for (ep = 0; ep < 16; ++ep)
        if (snapshot[ep].Bulk || snapshot[ep].Submits || snapshot[ep].Completes)
            sysTapInSummary(tap, &snapshot[ep], ep, 1);
}

static NTSTATUS sysTapCompleted(SYS_TAP_EXTENSION *ext, PIRP irp, SYS_URB_TRANSFER *urb)
{
    if (irp->PendingReturned) IoMarkIrpPending(irp);
#ifdef WK6_INIT_TRACE
    if (irp->IoStatus.Status || urb->Hdr.Status) {
        WK6_TRACE_PAIR("non-success USB URB function=", urb->Hdr.Function, "NTSTATUS=", irp->IoStatus.Status);
        WK6_TRACE_PAIR("non-success USB URB function=", urb->Hdr.Function, "USBD status=", urb->Hdr.Status);
    } else
        WK6_TRACE_PAIR("ret USB URB function=", urb->Hdr.Function, "status=", 0);
#endif
    if (NT_SUCCESS(irp->IoStatus.Status) && urb->Hdr.Status >= 0 &&
            (urb->Hdr.Function == SYS_URB_SELECT_CONFIG || urb->Hdr.Function == SYS_URB_SELECT_INTERFACE))
        sysTapPipes(&urb->Hdr, ext);
    if (SYS_TAP_BULK(urb) && (urb->TransferFlags & SYS_URB_IN) &&
        (urb->TransferBufferLength > 64 || irp->IoStatus.Status != STATUS_SUCCESS) && sysTapBigIn < 48 &&
        InterlockedIncrement((PLONG)&sysTapBigIn) <= 48)
        WK6_TRACE_PAIR("urb big in done status=", (ULONG)irp->IoStatus.Status, "usbd.length=",
            ((ULONG)urb->Hdr.Status & 0xffff0000U) | (urb->TransferBufferLength & 0xffffU));
    if (SYS_TAP_BULK(urb) && (urb->TransferFlags & SYS_URB_IN)) {
        sysTapTraceIn(ext, urb, irp);
        InterlockedIncrement((PLONG)&sysTapInDone);
        if (sysTapInLogged < 32 && InterlockedIncrement((PLONG)&sysTapInLogged) <= 32)
            WK6_TRACE_PAIR("urb in done status=", (ULONG)irp->IoStatus.Status, "pipe.length=",
                ((ULONG)(ULONG_PTR)urb->PipeHandle << 16) | (urb->TransferBufferLength & 0xffffU));
    } else {
        if (SYS_TAP_BULK(urb))
            WK6_TRACE_PAIR("urb out done pipe=", (ULONG_PTR)urb->PipeHandle,
                "length=", urb->TransferBufferLength);
        WK6_TRACE_PAIR("urb done ms=", WkN6SysTraceTickMs(), "function.status=",
            ((ULONG)urb->Hdr.Function << 16) | ((ULONG)irp->IoStatus.Status & 0xffffU));
        if (!NT_SUCCESS(irp->IoStatus.Status) || urb->Hdr.Status < 0)
            WK6_TRACE_PAIR("urb failure ntstatus=", irp->IoStatus.Status, "usbdstatus=", urb->Hdr.Status);
        WK6_TRACE_PAIR("urb done usbd=", (ULONG)urb->Hdr.Status, "pipe=",
            urb->Hdr.Length >= offsetof(SYS_URB_TRANSFER, TransferFlags) ?
                (ULONG)(ULONG_PTR)urb->PipeHandle : 0);
    }
    return STATUS_SUCCESS;
}

#endif /* WKN6_TRACE */

/* An outstanding device reference can keep a retired tap reachable after
 * it leaves sysTaps. Use the same extension bounds as the filter check. */
static int sysTapIsDevice(PDEVICE_OBJECT device)
{
    const SYS_TAP_EXTENSION *ext = device->DeviceExtension;
    return (const UCHAR *)ext == (const UCHAR *)(device + 1) &&
        device->DeviceObjectExtension &&
        (const UCHAR *)device->DeviceObjectExtension >= (const UCHAR *)ext + sizeof(*ext) &&
        ext->Signature == SYS_TAP_SIGNATURE && ext->Tap == device;
}

static VOID sysTapRelease(SYS_TAP_EXTENSION *ext)
{
    if (!InterlockedDecrement(SYS_INTERLOCKED_TARGET(ext->Live))) KeSetEvent(&ext->Drained, IO_NO_INCREMENT, FALSE);
}

/* At or below DISPATCH_LEVEL. The interlocked count orders the check of
 * Retired against the removal's: a dispatch counted before the removal
 * drops its 1 is waited for; one counted after sees Retired. Each IRP
 * forwarded keeps the tap and its lower device by its own references,
 * which its completion releases, so the removal never waits for an IRP. */
static SYS_TAP_EXTENSION *sysTapReference(PDEVICE_OBJECT device)
{
    SYS_TAP_EXTENSION *ext;
    if (!sysTapIsDevice(device)) return NULL;
    ext = device->DeviceExtension;
    InterlockedIncrement(SYS_INTERLOCKED_TARGET(ext->Live));
    if (ext->Retired) {
        sysTapRelease(ext);
        return NULL;
    }
    ObReferenceObject(device);
    ObReferenceObject(ext->Next);
    sysTapRelease(ext);
    return ext;
}

static SYS_URB_TRANSFER *sysTapUrb(PIO_STACK_LOCATION stack)
{
    SYS_URB_TRANSFER *urb;
    if (stack->MajorFunction != IRP_MJ_INTERNAL_DEVICE_CONTROL ||
            stack->Parameters.DeviceIoControl.IoControlCode != SYS_URB_SUBMIT) return NULL;
    urb = stack->Parameters.Others.Argument1;
    return urb && urb->Hdr.Length >= sizeof(urb->Hdr) ? urb : NULL;
}

static NTSTATUS NTAPI sysTapForwardDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    PDEVICE_OBJECT tap = context;
    SYS_TAP_EXTENSION *ext = tap->DeviceExtension;
#ifdef WKN6_TRACE
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    SYS_URB_TRANSFER *urb = sysTapUrb(stack);
    (void)device;
    if (urb) sysTapCompleted(ext, irp, urb);
    else {
        if (irp->PendingReturned) IoMarkIrpPending(irp);
        if (stack->MajorFunction == IRP_MJ_PNP && stack->MinorFunction == IRP_MN_QUERY_INTERFACE) {
#ifdef WK6_INIT_TRACE
            WK6_INIT_RESULT("USB IRP_MN_QUERY_INTERFACE", irp->IoStatus.Status);
#else
            WK6_TRACE_PAIR("query interface status=", (ULONG)irp->IoStatus.Status, "version.size=",
                ((ULONG)stack->Parameters.QueryInterface.Version << 16) | stack->Parameters.QueryInterface.Size);
#endif
        }
    }
#else
    (void)device;
    if (irp->PendingReturned) IoMarkIrpPending(irp);
#endif
#ifdef SYS_TAP_USB_GONE
    {
        /* A success shows the device still answers, as after a port reset. */
        SYS_URB_TRANSFER *done = sysTapUrb(IoGetCurrentIrpStackLocation(irp));
        if (done && (irp->IoStatus.Status == STATUS_DEVICE_NOT_CONNECTED ||
                (ULONG)done->Hdr.Status == SYS_USBD_DEVICE_GONE))
            ext->Gone = 1;
        else if (done && NT_SUCCESS(irp->IoStatus.Status) && done->Hdr.Status >= 0)
            ext->Gone = 0;
    }
#endif
    SYS9X_PAGE_WATCH("usb done", irp);
    ObDereferenceObject(ext->Next);
    ObDereferenceObject(tap);
    return STATUS_SUCCESS;
}

#ifdef SYS_TAP_USB_QUALIFY
typedef struct {
    PDEVICE_OBJECT Tap;
    const UCHAR *Buffer;
    ULONG Length, Sequence;
#ifdef WKN6_TRACE
    unsigned PipeOffset;
#endif
} SYS_TAP_REQUEST;

static VOID sysTapDropConfig(SYS_TAP_CONFIG *config)
{
    if (config && !InterlockedDecrement(&config->References)) ExFreePool(config);
}

static NTSTATUS NTAPI sysTapUsbDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    SYS_TAP_REQUEST *request = context;
    PDEVICE_OBJECT tap = request->Tap;
    SYS_TAP_EXTENSION *ext = tap->DeviceExtension;
    SYS_URB_TRANSFER *urb = sysTapUrb(IoGetCurrentIrpStackLocation(irp));

    /* Windows 2000 USBD can return a descriptor request as a control
     * transfer. The DDK's usbdi.h gives both the same transfer prefix. */
    if (request->Buffer && urb &&
            ((urb->Hdr.Function == SYS_URB_GET_DESCRIPTOR &&
              urb->Hdr.Length >= sizeof(SYS_URB_DESCRIPTOR)) ||
             (urb->Hdr.Function == SYS_URB_CONTROL_TRANSFER &&
              urb->Hdr.Length >= sizeof(SYS_URB_TRANSFER))) &&
            NT_SUCCESS(irp->IoStatus.Status) && urb->Hdr.Status >= 0 &&
            urb->TransferBuffer == request->Buffer) {
        ULONG bytes = urb->TransferBufferLength;
        unsigned length = sysUsbConfigLength(request->Buffer,
            bytes < request->Length ? bytes : request->Length);
        SYS_TAP_CONFIG *config = NULL;
        KIRQL irql;

        if (length)
            config = ExAllocatePoolWithTag(NonPagedPool, offsetof(SYS_TAP_CONFIG, Descriptor) + length, SYS_TAG);
        if (config) {
            config->References = 1;
            config->Buffer = request->Buffer;
            config->Length = length;
            copyBytes(config->Descriptor, request->Buffer, length);
            Wk6Lock(&irql);
            if (!ext->Removed && request->Sequence == ext->ConfigSequence) {
                ext->Config = config;
                config = NULL;
            }
            Wk6Unlock(irql);
            sysTapDropConfig(config);
        }
    }
#ifdef WKN6_TRACE
    if (request->PipeOffset && urb && urb->Hdr.Function == SYS_URB_SELECT_CONFIG &&
            NT_SUCCESS(irp->IoStatus.Status) && urb->Hdr.Status >= 0 &&
            request->PipeOffset + sizeof(SYS_USB_PIPE) <= urb->Hdr.Length) {
        const SYS_USB_PIPE *pipe = (const SYS_USB_PIPE *)((const UCHAR *)urb + request->PipeOffset);
        if (pipe->EndpointAddress != SYS_USB_BULK_OUT || pipe->PipeType != SYS_USB_PIPE_BULK)
            WK6_TRACE_PAIR("urb selected unexpected endpoint=", pipe->EndpointAddress, "type=", pipe->PipeType);
    }
#endif
    ExFreePool(request);
    return sysTapForwardDone(device, irp, tap);
}

static SYS_TAP_REQUEST *sysTapPrepareUsb(SYS_TAP_EXTENSION *ext, SYS_URB_TRANSFER *urb)
{
    SYS_TAP_REQUEST *request = NULL;
    SYS_TAP_CONFIG *config;
    KIRQL irql;

    if (!ext->Qualify) return NULL;
    if (urb->Hdr.Function == SYS_URB_GET_DESCRIPTOR &&
            urb->Hdr.Length >= sizeof(SYS_URB_DESCRIPTOR) &&
            ((SYS_URB_DESCRIPTOR *)urb)->DescriptorType == SYS_USB_CONFIG_DESCRIPTOR) {
        ULONG sequence;
        Wk6Lock(&irql);
        config = ext->Config;
        ext->Config = NULL;
        sequence = ++ext->ConfigSequence;
        Wk6Unlock(irql);
        sysTapDropConfig(config);
        /* KMDF submits a direct nonpaged buffer. A header-only read
         * cannot qualify any pipe, and an MDL-only read has no pointer
         * to associate with a subsequent select. */
        if (urb->TransferBuffer && !urb->TransferBufferMdl && urb->TransferBufferLength > 9) {
            request = ExAllocatePoolWithTag(NonPagedPool, sizeof(*request), SYS_TAG);
            if (request) {
                clearBytes(request, sizeof(*request));
                request->Tap = ext->Tap;
                request->Buffer = urb->TransferBuffer;
                request->Length = urb->TransferBufferLength;
                request->Sequence = sequence;
            }
        }
    } else if (urb->Hdr.Function == SYS_URB_SELECT_CONFIG &&
            urb->Hdr.Length >= offsetof(SYS_URB_CONFIG, Interface)) {
        SYS_URB_CONFIG *select = (SYS_URB_CONFIG *)urb;
        SYS_USB_PIPE *target = NULL;

        Wk6Lock(&irql);
        config = ext->Config;
        if (config && config->Buffer == select->ConfigurationDescriptor)
            InterlockedIncrement(&config->References);
        else config = NULL;
        Wk6Unlock(irql);
        if (ext->Qualify == SYS_USB_BULK_RAISE) {
            int raised = config && sysRaiseUsbBulkCaps(select, config);
            sysTapDropConfig(config);
            if (!raised) {
                WK6_TRACE_CALL("urb select skipped bulk cap raise");
            }
            return NULL;
        }
        if (config) {
            target = sysQualifyUsbConfig(select, config->Descriptor, config->Length);
            sysTapDropConfig(config);
        }
        if (target && target->MaximumTransferSize < SYS_USB_FIRMWARE_CAP) {
#ifdef WKN6_TRACE
            unsigned offset = (unsigned)((UCHAR *)target - (UCHAR *)select);
            WK6_TRACE_PAIR("urb qualify pipe offset=", offset, "old.limit=", target->MaximumTransferSize);
            request = ExAllocatePoolWithTag(NonPagedPool, sizeof(*request), SYS_TAG);
            if (request) {
                clearBytes(request, sizeof(*request));
                request->Tap = ext->Tap;
                request->PipeOffset = offset;
            }
#endif
            target->MaximumTransferSize = SYS_USB_FIRMWARE_CAP;
        } else if (!target) {
            WK6_TRACE_CALL("urb select skipped pipe qualification");
        }
    } else if (ext->Qualify == SYS_USB_BULK_RAISE && urb->Hdr.Function == SYS_URB_SELECT_INTERFACE &&
            urb->Hdr.Length >= offsetof(SYS_URB_INTERFACE, Interface)) {
        /* A select-interface URB names no descriptor: use the device's
         * latest snapshot, which must hold this interface and alternate
         * setting with the same pipe count. */
        SYS_URB_INTERFACE *select = (SYS_URB_INTERFACE *)urb;
        SYS_USB_INTERFACE *iface = &select->Interface;
        int raised = 0;

        Wk6Lock(&irql);
        config = ext->Config;
        if (config) InterlockedIncrement(&config->References);
        Wk6Unlock(irql);
        if (config && sysUsbValidInterface(iface, urb->Hdr.Length - offsetof(SYS_URB_INTERFACE, Interface)) &&
                iface->InterfaceNumber != 0xff && iface->AlternateSetting != 0xff &&
                sysUsbPipeIndex(config->Descriptor, config->Length, iface, NULL, NULL))
            raised = sysUsbPipeIndex(config->Descriptor, config->Length, iface, NULL, iface->Pipes);
        sysTapDropConfig(config);
        if (!raised) {
            WK6_TRACE_CALL("urb select interface skipped bulk cap raise");
        }
    }
    return request;
}
#endif

#ifdef WKN6_TRACE
/* The route lock protects the pipe maxima against concurrent dispatch and
 * removal. Only the first request on a pipe needs a nonpaged allocation. */
static int sysTapTraceMaximum(SYS_TAP_EXTENSION *ext, const SYS_URB_TRANSFER *urb)
{
    SYS_TAP_PIPE_TRACE *pipe;
    KIRQL old;
    int log = 0;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return 0;
    Wk6Lock(&old);
    if (!ext->Removed) {
        for (pipe = ext->PipeTrace; pipe && pipe->Handle != urb->PipeHandle; pipe = pipe->Next) ;
        if (pipe) {
            if (urb->TransferBufferLength > pipe->MaximumRequested) {
                pipe->MaximumRequested = urb->TransferBufferLength;
                log = 1;
            }
        } else {
            pipe = ExAllocatePoolWithTag(NonPagedPool, sizeof(*pipe), SYS_TAG);
            if (pipe) {
                pipe->Handle = urb->PipeHandle;
                pipe->MaximumRequested = urb->TransferBufferLength;
                pipe->Next = ext->PipeTrace;
                ext->PipeTrace = pipe;
                log = 1;
            }
        }
    }
    Wk6Unlock(old);
    return log;
}

/* The lower stack can shorten TransferBufferLength. Correlate the
 * original length with both completion statuses by IRP. */
static int sysTapTraceTransfer(SYS_TAP_EXTENSION *ext, PIRP irp,
                               const SYS_URB_TRANSFER *urb, int completed)
{
    KIRQL old;
    if (!completed && !sysTapTraceMaximum(ext, urb)) return 0;
    if (!sysTraceBegin(&old, 1)) return 0;
    WkN6SysTraceValue(completed ? "WKN6T: usb transfer done irp=" : "WKN6T: usb transfer issue irp=",
        (ULONG)(ULONG_PTR)irp);
    WkN6SysTraceValue(" pipe=", (ULONG)(ULONG_PTR)urb->PipeHandle);
    WkN6SysTrace(completed ? " actual=" : " requested=");
    WkN6SysTraceValue("", urb->TransferBufferLength);
    if (completed) {
        WkN6SysTraceValue(" ntstatus=", (ULONG)irp->IoStatus.Status);
        WkN6SysTraceValue(" usbdstatus=", (ULONG)urb->Hdr.Status);
    } else {
        WkN6SysTraceValue(" in=", !!(urb->TransferFlags & SYS_URB_IN));
    }
    sysTraceEnd(old);
    return 1;
}

/* A dedicated completion carries the issue-time decision across a short
 * transfer or a concurrent request that raises the maximum again. */
static NTSTATUS NTAPI sysTapTraceBulkDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    SYS_URB_TRANSFER *urb = sysTapUrb(IoGetCurrentIrpStackLocation(irp));
    if (urb && SYS_TAP_BULK(urb)) sysTapTraceTransfer(NULL, irp, urb, 1);
    return sysTapForwardDone(device, irp, context);
}
#endif

static NTSTATUS sysTapDispatch(PDEVICE_OBJECT tap, SYS_TAP_EXTENSION *ext, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    SYS_URB_TRANSFER *urb = sysTapUrb(stack);
    PDEVICE_OBJECT next = ext->Next;
#ifdef SYS_TAP_USB_GONE
    if (urb && ext->Gone && ext->Surprised) {
        WK6_TRACE_LIMITED_CALL("urb refused, device gone");
        urb->Hdr.Status = (LONG)SYS_USBD_DEVICE_GONE;
        ObDereferenceObject(next);
        ObDereferenceObject(tap);
        irp->IoStatus.Status = STATUS_DEVICE_NOT_CONNECTED;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_DEVICE_NOT_CONNECTED;
    }
#endif
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, sysTapForwardDone, tap, TRUE, TRUE, TRUE);
    SYS9X_PAGE_WATCH("usb issue", urb);
    if (urb) {
#ifdef SYS_TAP_USB_QUALIFY
        SYS_TAP_REQUEST *request = sysTapPrepareUsb(ext, urb);
        if (request) IoSetCompletionRoutine(irp, sysTapUsbDone, request, TRUE, TRUE, TRUE);
#endif
#ifdef WK6_INIT_TRACE
        WK6_TRACE_PAIR("call USB URB function=", urb->Hdr.Function, "status=", 0);
#endif
#ifdef WKN6_TRACE
        if (SYS_TAP_BULK(urb) && sysTapTraceTransfer(ext, irp, urb, 0))
            IoSetCompletionRoutine(irp, sysTapTraceBulkDone, tap, TRUE, TRUE, TRUE);
        if (SYS_TAP_BULK(urb) && (urb->TransferFlags & SYS_URB_IN))
            sysTapTraceIn(ext, urb, NULL);
        if (SYS_TAP_BULK(urb) &&
                !(urb->TransferFlags & SYS_URB_IN)) {
            WK6_TRACE_PAIR("urb out ms=", WkN6SysTraceTickMs(), "length.indone=",
                (urb->TransferBufferLength << 16) | ((ULONG)sysTapInDone & 0xffffU));
#ifdef SYS_TAP_USB_QUALIFY
            sysTapBulkFields(urb);
#endif
        } else if (!SYS_TAP_BULK(urb)) {
            WK6_TRACE_PAIR("urb issue ms=", WkN6SysTraceTickMs(), "function=", urb->Hdr.Function);
            if (urb->Hdr.Length >= offsetof(SYS_URB_TRANSFER, TransferBufferLength))
                WK6_TRACE_PAIR("urb issue pipe=", (ULONG)(ULONG_PTR)urb->PipeHandle, "flags=", urb->TransferFlags);
            if (urb->Hdr.Function == SYS_URB_SELECT_CONFIG || urb->Hdr.Function == SYS_URB_SELECT_INTERFACE)
                sysTapPipes(&urb->Hdr, NULL);
        } else if (urb->TransferBufferLength > 64 && sysTapBigIn < 48) {
            WK6_TRACE_PAIR("urb big in issue pipe=", (ULONG)(ULONG_PTR)urb->PipeHandle, "length.flags=",
                (urb->TransferBufferLength << 8) | (urb->TransferFlags & 0xffU));
        }
#endif
    }
#ifdef WK6_INIT_TRACE
    if (stack->MajorFunction == IRP_MJ_PNP && stack->MinorFunction == IRP_MN_QUERY_INTERFACE)
        WK6_INIT_ENTER("USB IRP_MN_QUERY_INTERFACE");
#endif
    if (stack->MajorFunction == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        return PoCallDriver(next, irp);
    }
    return IoCallDriver(next, irp);
}

/* The route lock protects publication against adapter removal. The list
 * holds one lower reference; each dispatch takes its own before unlocking. */
static int sysTapCanPublish(PDEVICE_OBJECT pdo, PDRIVER_OBJECT driver, PDEVICE_OBJECT *existing)
{
    SYS_DRIVER *s = sysFindDriver(driver, NULL);
    SYS_TAP_EXTENSION *ext;
    if (!s || s->Closing || s->SystemUnloading || !sysFindAdapter(s, pdo, NULL)) return 0;
    for (ext = sysTaps; ext; ext = ext->Link) {
        if (ext->Pdo == pdo) {
            *existing = ext->Tap;
            return 0;
        }
    }
    return 1;
}

static PDEVICE_OBJECT sysTapFor(PDEVICE_OBJECT pdo, PDEVICE_OBJECT fdo, PDEVICE_OBJECT next)
{
    PDEVICE_OBJECT tap, existing = NULL;
    PDRIVER_OBJECT driver;
    SYS_TAP_EXTENSION *ext;
    KIRQL irql;
    int publish, qualify = 0;
    int passive = KeGetCurrentIrql() == PASSIVE_LEVEL;
    if (!pdo || !fdo || !next) return next;
    driver = fdo->DriverObject;
    Wk6Lock(&irql);
    publish = sysTapCanPublish(pdo, driver, &existing) && passive;
    if (publish) {
        ObReferenceObject(pdo);
        ObReferenceObject(next);
    }
    Wk6Unlock(irql);
    if (!publish) {
        if (!existing) {
            WK6_TRACE_FAIL("sysTapFor", "publication-refused", STATUS_INVALID_DEVICE_REQUEST);
        }
        return existing ? existing : next;
    }
#ifdef SYS_TAP_USB_GONE
    qualify = sysUsbQualification(pdo);
    if (!qualify) {
        WK6_TRACE_CALL("sysTapFor device outside USB qualification");
    }
#ifdef WKN6_TRACE
    else WK6_TRACE_VALUE("sysTapFor USB qualification=", qualify);
#endif
#ifndef WKN6_TRACE
    if (!qualify) goto release;
#endif
#endif
    {
        NTSTATUS status;
        WK6_INIT_ENTER("USB tap IoCreateDevice");
        status = IoCreateDevice(driver, sizeof(*ext), NULL, next->DeviceType, 0, FALSE, &tap);
        WK6_INIT_RESULT("USB tap IoCreateDevice", status);
        if (!NT_SUCCESS(status)) goto release;
    }
    ext = tap->DeviceExtension;
    clearBytes(ext, sizeof(*ext));
    ext->Signature = SYS_TAP_SIGNATURE;
    ext->Tap = tap;
    ext->Pdo = pdo;
    ext->Next = next;
    ext->Live = 1;
    KeInitializeEvent(&ext->Drained, NotificationEvent, FALSE);
    ext->Qualify = qualify;
    tap->StackSize = (CCHAR)(next->StackSize + 1);
    tap->AlignmentRequirement = next->AlignmentRequirement;
    tap->Flags |= next->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE | DO_POWER_INRUSH);
    tap->Flags &= ~DO_DEVICE_INITIALIZING;

    Wk6Lock(&irql);
    publish = sysTapCanPublish(pdo, driver, &existing);
    if (publish) {
        ext->Link = sysTaps;
        sysTaps = ext;
    }
    Wk6Unlock(irql);
    if (!publish) {
        IoDeleteDevice(tap);
        goto release;
    }
    ObDereferenceObject(pdo);
#ifdef WKN6_TRACE
    WK6_TRACE_PAIR("urb tap device=", (ULONG_PTR)tap, "next=", (ULONG_PTR)next);
#endif
    return tap;

release:
    ObDereferenceObject(next);
    ObDereferenceObject(pdo);
    return existing ? existing : next;
}

#ifdef SYS_TAP_USB_GONE
/* Under the route lock: the PDO's surprise removal marks its tap, and a
 * new start clears both marks. */
static VOID sysTapSetSurprisedLocked(PDEVICE_OBJECT pdo, int surprised)
{
    SYS_TAP_EXTENSION *ext;
    for (ext = sysTaps; ext; ext = ext->Link) {
        if (ext->Pdo == pdo) {
            ext->Surprised = surprised;
            if (!surprised) ext->Gone = 0;
        }
    }
}
#endif

static VOID sysTapRemove(PDEVICE_OBJECT pdo)
{
    SYS_TAP_EXTENSION **link, *ext;
    KIRQL irql;
#ifdef WKN6_TRACE
    SYS_TAP_PIPE_TRACE *pipe = NULL, *next;
#endif
#ifdef SYS_TAP_USB_QUALIFY
    SYS_TAP_CONFIG *config = NULL;
#endif
    Wk6Lock(&irql);
    for (link = &sysTaps; *link && (*link)->Pdo != pdo; link = &(*link)->Link) ;
    ext = *link;
    if (ext) {
        *link = ext->Link;
#ifdef WKN6_TRACE
#ifndef SYS_TAP_USB_QUALIFY
        ext->Removed = 1;
#endif
        pipe = ext->PipeTrace;
        ext->PipeTrace = NULL;
#endif
#ifdef SYS_TAP_USB_QUALIFY
        ext->Removed = 1;
        config = ext->Config;
        ext->Config = NULL;
#endif
    }
    Wk6Unlock(irql);
#ifdef SYS_TAP_USB_QUALIFY
    sysTapDropConfig(config);
#endif
#ifdef WKN6_TRACE
    while (pipe) {
        next = pipe->Next;
        ExFreePool(pipe);
        pipe = next;
    }
#endif
    if (ext) {
        /* PASSIVE_LEVEL: the caller's removal runs the vendor's RemoveDevice
         * and IoDeleteDevice follows. The wait covers only dispatches inside
         * sysTapReference. */
        InterlockedExchange(SYS_INTERLOCKED_TARGET(ext->Retired), 1);
        if (InterlockedDecrement(SYS_INTERLOCKED_TARGET(ext->Live)))
            KeWaitForSingleObject(&ext->Drained, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(ext->Next);
        IoDeleteDevice(ext->Tap);
    }
}
#define SYS_TAP_PROBE 1
#endif

static VOID sysRemoveAdapter(SYS_DRIVER *s, SYS_ADAPTER *a)
{
    SYS_ADAPTER **link;
    KIRQL irql;
    /* NDIS 5.1 can halt for power management without removing the PDO; the
     * core keeps the vendor's AddDevice context until this removal. */
    Wk6RemoveDevice(s->Object, a->Pdo);
    Wk6Lock(&irql);
    for (link = &s->Adapters; *link != a; link = &(*link)->Next) ;
    *link = a->Next;
#ifdef WKN6_ROUTE_9X
    if (s->SeRegistration && a->NativeAttached && a->ConfigRemoved && a->PnpRemoved) {
        SYS_ADAPTER *other;
        for (other = s->Adapters; other && !other->NativeAttached; other = other->Next) ;
        if (!other && !s->NativeAdding) s->NativeEmpty = 1;
    }
#endif
    /* A filter stays attached and dispatchable until its own removal. */
    if (a->Watch) a->Watch->Adapter = NULL;
    Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
    if (a->RoutedDevNode) WkN6Sys9xDropDevNode(a->RoutedDevNode);
#endif
    sysReleaseConfiguration(a->Configuration);
#ifdef SYS_TAP_PROBE
    sysTapRemove(a->Pdo);
#endif
    ExFreePool(a);
}

#ifdef WKN6_ROUTE_9X
/* The adapter's driver on the 98 family: the FDO's, else the route's only
 * driver (one vendor image per stub copy, record 0119, section 4.2). Under
 * the core lock. */
static SYS_DRIVER *sys9xDriverLocked(PDEVICE_OBJECT fdo)
{
    SYS_DRIVER *s;
    for (s = sysDrivers; s && s->Object != fdo->DriverObject; s = s->Next) ;
    if (!s && sysDrivers && !sysDrivers->Next) s = sysDrivers;
    return s;
}

/* The adapter's device key: the PDO, or the FDO where NDIS.VXD answers no
 * PDO (traced; which it answers is read in the first reading). */
static PDEVICE_OBJECT sys9xDeviceKey(PDEVICE_OBJECT pdo, PDEVICE_OBJECT fdo)
{
    return pdo ? pdo : fdo;
}

/* Record 0119, section 4.7: NDIS.VXD creates the adapter itself and is not
 * known to call AddDevice, so the lower initialize makes the device record
 * where none was made: the vendor's MiniportAddDevice runs here, at
 * PASSIVE_LEVEL, before MiniportInitializeEx. Answers the record made,
 * with a route call held on *owner that keeps it until the caller drops it,
 * or NULL with *found set when one already stands. */
static SYS_ADAPTER *sys9xMakeRecord(PDEVICE_OBJECT fdo, PDEVICE_OBJECT key, int *found, SYS_DRIVER **owner)
{
    SYS_DRIVER *s;
    SYS_ADAPTER *a = ExAllocatePoolWithTag(NonPagedPool, sizeof(SYS_ADAPTER), SYS_TAG);
    PDRIVER_OBJECT object = NULL;
    WKN6_STATUS status;
    KIRQL irql;
    *found = 0;
    if (!a) return NULL;
    clearBytes(a, sizeof(*a));
    a->Pdo = key;
    a->RouteMade = 1;
    a->Initializing = 1;                 /* no other initialize claims it while MiniportAddDevice runs */
    Wk6Lock(&irql);
    s = sys9xDriverLocked(fdo);
    if (s && sysFindAdapter(s, key, NULL)) {
        *found = 1;
        s = NULL;
    } else if (s && !s->Closing && !s->SystemUnloading) {
        ++s->Calls;
        a->Next = s->Adapters;
        s->Adapters = a;
        object = s->Object;
    } else s = NULL;
    Wk6Unlock(irql);
    if (!s) {
        ExFreePool(a);
        return NULL;
    }
    status = Wk6AddDevice(object, key);
    WkN6Sys9xTrace("WKN6R: device record made by initialize, add=", (ULONG)status);
    if (status != WKN6_STATUS_SUCCESS) {
        sysRemoveAdapter(s, a);
        sysDropCall(s);
        return NULL;
    }
    *owner = s;
    return a;
}

/* The start callback of a record the lower initialize made: the start IRP
 * has already gone by, so MiniportStartDevice gets an IRP of the route's
 * own carrying the adapter's resource lists, with nothing to refuse; its
 * failure fails the lower initialize. */
static WKN6_STATUS sys9xStartDevice(SYS_DRIVER *s, SYS_ADAPTER *a, PVOID lower)
{
    PCM_RESOURCE_LIST raw = NULL, translated = NULL;
    PIO_STACK_LOCATION stack;
    WK6_DRIVER *d;
    WKN6_STATUS status;
    PIRP irp;
    KIRQL irql;
    Wk6Lock(&irql);
    d = findDriver(s->Object, 1);
    if (d && d->Registered && !d->Closing && d->Pnp.StartDevice) ++d->Refs;
    else d = NULL;
    Wk6Unlock(irql);
    if (!d) return WKN6_STATUS_SUCCESS;
    irp = IoAllocateIrp(1, FALSE);
    if (!irp) {
        Wk6ReleaseDriver(d);
        return WKN6_STATUS_RESOURCES;
    }
    NdisMGetDeviceProperty(lower, NULL, NULL, NULL, &raw, &translated);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetCurrentIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = IRP_MN_START_DEVICE;
    stack->DeviceObject = a->Fdo;
    stack->Parameters.StartDevice.AllocatedResources = raw;
    stack->Parameters.StartDevice.AllocatedResourcesTranslated = translated;
    irp->IoStatus.Status = STATUS_SUCCESS;
    status = Wk6PnpIrp(d, a->Pdo, irp, TRUE);
    IoFreeIrp(irp);
    Wk6ReleaseDriver(d);
    WkN6Sys9xTrace("WKN6R: start callback at initialize=", (ULONG)status);
    return status;
}
#endif

#ifdef WKN6_ROUTE_9X
static VOID NTAPI sys9xConfigRemoval(ULONG node, ULONG function, ULONG sub);
static void sys9xHoldBegin(void);
static void sys9xHoldEnd(void);
static void sys9xHoldStop(void);
#endif

static ULONG __stdcall sysInitialize(PULONG error, unsigned *selected, unsigned *media,
    unsigned count, PVOID lower, PVOID configuration)
{
    PDEVICE_OBJECT pdo = NULL, fdo = NULL, key;
    SYS_DRIVER *s;
    SYS_ADAPTER *a = NULL;
    KIRQL irql;
    ULONG status;
    NDIS_STATUS opened;
    PVOID handle = NULL;
    SYS_CONFIGURATION *config = NULL;
#ifdef WKN6_ROUTE_9X
    SYS_ADAPTER *made;
    SYS_DRIVER *maker = NULL;
    int found;
    ULONG node;
#endif
    *error = WKN6_STATUS_SUCCESS;
    NdisMGetDeviceProperty(lower, &pdo, &fdo, NULL, NULL, NULL);
#ifdef WKN6_ROUTE_9X
    WkN6Sys9xTrace("WKN6R: initialize pdo=", (ULONG)(ULONG_PTR)pdo);
    WkN6Sys9xTrace("WKN6R: initialize fdo=", (ULONG)(ULONG_PTR)fdo);
    if (!fdo) return WKN6_STATUS_FAILURE;
    key = sys9xDeviceKey(pdo, fdo);
    made = sys9xMakeRecord(fdo, key, &found, &maker);
    if (!made && !found) return WKN6_STATUS_FAILURE;
#else
    if (!pdo || !fdo) return WKN6_STATUS_FAILURE;
    key = pdo;
#endif

    Wk6Lock(&irql);
#ifdef WKN6_ROUTE_9X
    s = sys9xDriverLocked(fdo);
#else
    s = sysFindDriver(fdo->DriverObject, NULL);
#endif
    if (s && !s->Closing && !s->SystemUnloading) a = sysFindAdapter(s, key, NULL);
#ifdef WKN6_ROUTE_9X
    if (a && a == made && !a->Initialized) {
        ++s->Calls;
        a->Fdo = fdo;
        a->Orderly = 0;
    } else
#endif
    if (a && !a->Initializing && !a->Initialized) {
        ++s->Calls;
        a->Initializing = 1;
        a->Fdo = fdo;
#ifdef WKN6_ROUTE_9X
        a->Orderly = 0;
#endif
    } else a = NULL;
    Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
    if (made) {
        /* The maker's call kept the record; one the route could not claim
         * (it closed meanwhile) goes now rather than at the withdrawal. */
        if (!a) sysRemoveAdapter(maker, made);
        sysDropCall(maker);
    }
#endif
    if (!a) return WKN6_STATUS_FAILURE;
#ifdef WK6_NATIVE_DIAG
    sysDiagTake(s);
#endif
    /* The native wrapper configuration context is borrowed for Initialize:
     * the adapter's configuration holds a native open and the driver key
     * while Initialize runs, and turns late at its end (sysConfigurationLate). */
    NdisOpenConfiguration(&opened, &handle, configuration);
    if (opened == NDIS_STATUS_SUCCESS) config = sysAdoptConfiguration(handle);
    if (config) {
        config->Adapter = 1;
        config->Key = sysOpenDriverKey(pdo);
    }
    Wk6Lock(&irql);
    a->Configuration = config;
    Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
    WK6_TRACE_STATUS("initialize configuration open", opened);
    /* The miniport's own allocations above PASSIVE_LEVEL need the reserve
     * ready before MiniportInitializeEx runs (record 0134). */
    WkN6Sys9xReservePrepare();
    WkN6Sys9xLivePrepare();
#ifdef WK6_HW_ROUTE_9X
    sys9xInitLower = lower;
    sys9xInitConfiguration = configuration;
#endif
    status = made == a ? (ULONG)sys9xStartDevice(s, a, lower) : WKN6_STATUS_SUCCESS;
    if (status == WKN6_STATUS_SUCCESS) {
        sys9xHoldBegin();
        status = initialize(error, selected, media, count, lower, configuration);
        sys9xHoldEnd();
    }
#else
    status = initialize(error, selected, media, count, lower, configuration);
#endif
#ifdef WK6_HW_ROUTE_9X
    sys9xInitLower = sys9xInitConfiguration = NULL;
#endif
    sysConfigurationLate(config, pdo);
#ifdef WKN6_ROUTE_9X
    node = 0;
    if (status == WKN6_STATUS_SUCCESS) {
        node = a->RoutedDevNode ? a->RoutedDevNode : WkN6Sys9xDevNode(pdo);
        if (node) {
            int listening = a->RoutedDevNode &&
                (s->SeRegistration || WkN6Sys9xListenRemoval(sys9xConfigRemoval, node));
            WkN6Sys9xTrace("WKN6R: removal listener=", listening ? 1 : (ULONG)-1);
        }
    }
    WkN6Sys9xTrace("WKN6R: devnode=", node);
#endif
    Wk6Lock(&irql);
#ifdef WKN6_ROUTE_9X
    a->DevNode = node;
    a->Removing = 0;
#endif
    a->Initializing = 0;
    a->Initialized = status == WKN6_STATUS_SUCCESS;
    if (!a->Initialized) a->Configuration = NULL;
    Wk6Unlock(irql);
    if (status != WKN6_STATUS_SUCCESS) {
        sysReleaseConfiguration(config);
#ifdef WK6_NATIVE_DIAG
        sysDiagDrop(s);
#endif
    }
#ifdef WKN6_ROUTE_9X
    WkN6Sys9xTrace("WKN6R: lower initialize=", status);
    if (status != WKN6_STATUS_SUCCESS) WkN6Sys9xZeroReport();
    if (status != WKN6_STATUS_SUCCESS) {
        /* The start cycle ends with the lower initialize: a failed one clears
         * the admission, and a record the route made goes with it. */
        WK6_DRIVER *d;
        Wk6Lock(&irql);
        d = findDriver(s->Object, 1);
        if (d) ++d->Refs;
        Wk6Unlock(irql);
        if (d) {
            Wk6PnpStartResult(d, key, FALSE);
            Wk6ReleaseDriver(d);
        }
        if (a->RouteMade) sysRemoveAdapter(s, a);
    }
#endif
    sysDropCall(s);
    return status;
}

static int sysResolveInitialize(PVOID lower, PVOID configuration, WK6_INIT_INFO *info)
{
    PDEVICE_OBJECT pdo = NULL, fdo = NULL;
    (void)configuration;
    NdisMGetDeviceProperty(lower, &pdo, &fdo, NULL, NULL, NULL);
#ifdef WKN6_ROUTE_9X
    {
        SYS_DRIVER *s;
        KIRQL irql;
        if (!fdo) return 0;
        Wk6Lock(&irql);
        s = sys9xDriverLocked(fdo);
        info->DriverObject = s ? s->Object : NULL;
        Wk6Unlock(irql);
        info->DeviceKey = sys9xDeviceKey(pdo, fdo);
        if (info->DriverObject && (!info->Description || !info->Description[0]))
            info->Description = WkN6Sys9xDriverDescription();
        return info->DriverObject != NULL;
    }
#else
    if (!pdo || !fdo) return 0;
    info->DeviceKey = pdo;
    info->DriverObject = fdo->DriverObject;
    return 1;
#endif
}

/* Look up the native context by identity before using the upper adapter. */
static WK6_ADAPTER *sysNativeAdapter(PVOID context)
{
    WK6_ADAPTER *a;
    for (a = adapters; a && a != context; a = a->Next) ;
    return a;
}

#ifdef WKN6_NDIS50
/* Record 0118: the live core adapter of a route adapter (same device key),
 * told of a surprise removal once, outside the route lock. */
static VOID sysNotifySurprise(SYS_ADAPTER *entry)
{
    WK6_ADAPTER *a;
    KIRQL irql;
    Wk6Lock(&irql);
    for (a = adapters; a; a = a->Next)
        if (a->DeviceKey == entry->Pdo && a->Initialized && !a->Halting && !a->Surprise) break;
    if (a) ++a->Refs;
    Wk6Unlock(irql);
    if (!a) return;
    Wk6PnPEvent(a, WK6_PNP_SURPRISE, NULL, 0);
    Wk6ReleaseAdapter(a);
}
#endif

static VOID __stdcall sysHalt(PVOID context)
{
    WK6_ADAPTER *a;
    SYS_DRIVER *s;
    SYS_ADAPTER *entry;
    int stopped, surprised;
    SYS_CONFIGURATION *config;
    KIRQL irql;
    Wk6Lock(&irql);
    a = sysNativeAdapter(context);
    /* Record 0119, amendment "Requests at the lower halt": the native NDIS
     * waits for no request once its halt is called, so nothing from here on
     * (the surprise notification below included) completes one to it. */
    if (a) {
        a->LowerHalted = TRUE;
        Wk6ChangedLocked(a);
    }
    s = a ? sysFindDriver(a->Driver->Object, NULL) : NULL;
    entry = s && !s->NativeStopped ? sysFindAdapter(s, a->DeviceKey, NULL) : NULL;
    if (!entry) {
        /* The native stop has already run or the adapter is being torn down.
         * The mark cannot carry into a new start: endInitialize clears it
         * with clearBytes from Lower. */
        Wk6Unlock(irql);
        return;
    }
    ++s->Calls;
    stopped = entry->StopRequested;
    entry->StopRequested = 0;
    surprised = entry->Surprised;
    entry->Surprised = 0;
    Wk6Unlock(irql);
    /* Record 0118: on 2000 a surprise removal outranks a pending stop: the
     * device is gone, so the image hears of it and halts surprise-removed. */
    if (surprised) {
        Wk6Lock(&irql);
        surprised = a && !a->Surprise;   /* not yet heard at the dispatch */
        Wk6Unlock(irql);
        if (surprised) Wk6PnPEvent(context, WK6_PNP_SURPRISE, NULL, 0);
        halt(context);
    } else if (stopped) Wk6Stop(context);
    else halt(context);
    while (sysTimerCallbacks) {
        LARGE_INTEGER delay;
        delay.QuadPart = -10000;         /* 1 ms; the native halt runs at PASSIVE_LEVEL */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    Wk6Lock(&irql);
    config = entry->Configuration;
    entry->Configuration = NULL;
    entry->Initialized = 0;
    Wk6Unlock(irql);
    sysReleaseConfiguration(config);
#ifdef WK6_NATIVE_DIAG
    sysDiagDrop(s);
#endif
#ifdef WKN6_ROUTE_9X
    WkN6Sys9xZeroReport();
#endif
    sysDropCall(s);
}

#ifndef WKN6_NDIS50
static VOID __stdcall sysPnpEvent(PVOID context, NDIS_DEVICE_PNP_EVENT event, PVOID data, ULONG bytes)
{
    WK6_ADAPTER *a;
    SYS_DRIVER *s;
    KIRQL irql;
    Wk6Lock(&irql);
    a = sysNativeAdapter(context);
    s = a ? sysFindDriver(a->Driver->Object, NULL) : NULL;
    if (s && !s->Closing && !s->SystemUnloading) ++s->Calls;
    /* The native teardown stays admitted while the route closes or a system
     * unload waits for its adapters (sysDispatchDevice): a surprise removal
     * of a live adapter must still reach the core, so its halt is the
     * surprise-removed one, not an ordinary halt on missing hardware. The
     * route call is held until the notification is delivered. */
    else if (s && (s->Closing || s->SystemUnloading) && !s->NativeStopped &&
             event == NdisDevicePnPEventSurpriseRemoved && a->Initialized && !a->Halting)
        ++s->Calls;
    else s = NULL;
    Wk6Unlock(irql);
    if (!s) return;
    if (event == NdisDevicePnPEventSurpriseRemoved)
        Wk6PnPEvent(context, WK6_PNP_SURPRISE, data, bytes);
    else if (event == NdisDevicePnPEventPowerProfileChanged)
        Wk6PnPEvent(context, WK6_PNP_POWER_PROFILE, data, bytes);
    sysDropCall(s);
}
#endif

/* The 5.0 registration takes an explicit context. WDK 7.1 ndis.h:
 * the 5.1 slot receives the context from SetAttributes.
 * The NDIS_SHUTDOWN_ACTION values are PowerOff (0) and BugCheck (1).
 * Fatal shutdown can interrupt code holding the core lock at any IRQL.
 * Native NDIS owns the callback lifetime. The bugcheck action permits
 * only the vendor's high-IRQL hardware shutdown path. */
static VOID __stdcall sysShutdown(PVOID context)
{
    WK6_ADAPTER *a = context;
#ifdef WKN6_ROUTE_9X
    /* Record 0119, section 4.7: NDIS.VXD calls the shutdown handler at the
     * system's exit only; the 98 family has no bug-check path to it, so the
     * action is always NdisShutdownPowerOff. */
    if (a && a->Initialized && !a->Halting) {
        /* Record 0119, amendment "Stall polls at PASSIVE_LEVEL": no wait in
         * the stall form while the system exits. */
        WkN6Sys9xStallQuiet(1);
        WK6_CB(ACTION_CB, a->Driver->Chars.ShutdownHandlerEx)(a->Context, 0);
        WkN6Sys9xStallQuiet(0);
    }
#else
    if (a && a->Initialized && !a->Halting)
        WK6_CB(ACTION_CB, a->Driver->Chars.ShutdownHandlerEx)(a->Context,
            KeGetCurrentIrql() == PASSIVE_LEVEL ? 0 : 1);
#endif
}

#if defined(WKN6_NDIS50) && !defined(WK6SYS_TEST)
/* The core's lower record ends where the 5.1 slots begin: that must be the 2000 DDK's whole 5.0 record. */
C_ASSERT(sizeof(NDIS50_MINIPORT_CHARACTERISTICS) == offsetof(WKN_CHARS, CancelSendPacketsHandler));
#endif

#ifdef WKN6_NDIS50
typedef NDIS50_MINIPORT_CHARACTERISTICS SYS_NATIVE_CHARS;
#else
typedef NDIS_MINIPORT_CHARACTERISTICS SYS_NATIVE_CHARS;
#endif

static VOID sysBuildCharacteristics(SYS_NATIVE_CHARS *native, const WKN_CHARS *c)
{
    clearBytes(native, sizeof(*native));
    native->MajorNdisVersion = 5;
#ifdef WKN6_NDIS50
    native->MinorNdisVersion = 0;
    /* NDIS 5.0 has no surprise-removal event for the core. Native PnP
     * still halts the miniport on removal. */
#else
    native->MinorNdisVersion = 1;
#endif
    native->CheckForHangHandler = (W_CHECK_FOR_HANG_HANDLER)c->CheckForHangHandler;
    native->InitializeHandler = (W_INITIALIZE_HANDLER)sysInitialize;
    native->HaltHandler = sysHalt;
    native->QueryInformationHandler = (W_QUERY_INFORMATION_HANDLER)c->QueryInformationHandler;
    native->SetInformationHandler = (W_SET_INFORMATION_HANDLER)c->SetInformationHandler;
    native->ResetHandler = (W_RESET_HANDLER)c->ResetHandler;
    native->ReturnPacketHandler = (W_RETURN_PACKET_HANDLER)c->ReturnPacketHandler;
    native->SendPacketsHandler = (W_SEND_PACKETS_HANDLER)c->SendPacketsHandler;
#ifndef WKN6_NDIS50
    native->CancelSendPacketsHandler = Wk6CancelSendPackets;
    native->PnPEventNotifyHandler = sysPnpEvent;
    native->AdapterShutdownHandler = sysShutdown;
#endif
}

static ULONG __stdcall sysRegisterMiniport(PVOID wrapper, WKN_CHARS *c, unsigned length)
{
    SYS_NATIVE_CHARS native;
    NDIS_STATUS status;
    SYS_DRIVER *s;
    KIRQL irql;
#ifdef WKN6_NDIS50
    if (length != sizeof(native))
#else
    if (length != WK6_LOWER_50_SIZE)
#endif
        WK6_TRACE_FAIL_RET("sysRegisterMiniport", "chars-size", WKN6_STATUS_BAD_CHARACTERISTICS);
    Wk6Lock(&irql);
    s = sysFindDriver(NULL, wrapper);
    Wk6Unlock(irql);
    if (!s) WK6_TRACE_FAIL_RET("sysRegisterMiniport", "no-driver", WKN6_STATUS_FAILURE);
    sysBuildCharacteristics(&native, c);
    status = NdisMRegisterMiniport(wrapper, &native, sizeof(native));
    Wk6Lock(&irql);
    s->Registered = status == NDIS_STATUS_SUCCESS;
    s->Native.Unload = s->Object->DriverUnload;
#ifdef WKN6_ROUTE_9X
    copyBytes(&s->LowerChars, c, length);
#endif
    Wk6Unlock(irql);
    if (status != NDIS_STATUS_SUCCESS)
        WK6_TRACE_FAIL("sysRegisterMiniport", "native-refused", status);
    return (ULONG)status;
}

static VOID __stdcall sysSetAttributes(PVOID lower, PVOID context, unsigned seconds, ULONG flags, int type)
{
#ifdef WKN6_NDIS50
    /* The Windows 2000 DDK ends at NDIS_ATTRIBUTE_NO_HALT_ON_SUSPEND. */
    flags &= ~WK6_LOWER_SURPRISE_OK;
#endif
    /* Record 0118: the layer does the image's DMA over its own adapters;
     * the native NDIS does none for this miniport, so it is not told that
     * the miniport is a bus master. */
    flags &= ~WK6_LOWER_BUS_MASTER;
    NdisMSetAttributesEx(lower, context, seconds, flags | NDIS_ATTRIBUTE_DESERIALIZE,
        (NDIS_INTERFACE_TYPE)type);
}

/* The 98 family's route has no filter device and calls no resource filter
 * (record 0119, section 4.7). */
#ifndef WKN6_ROUTE_9X
static NTSTATUS NTAPI sysFilterCompleted(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* NDIS 6 gives MiniportFilterResourceRequirements the list after the
 * device below has answered (route A does the same through WKNDIS). The
 * native NDIS 5.1 only passes this request down, so the route sends it
 * down itself and completes it after the image has seen the result. */
static NTSTATUS sysFilterResources(WK6_DRIVER *d, SYS_ADAPTER *a, PIRP irp)
{
    IO_STATUS_BLOCK result;
    KEVENT done;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, sysFilterCompleted, &done, TRUE, TRUE, TRUE);
    if (IoCallDriver(a->Below, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    result = irp->IoStatus;
    /* A bus driver can leave the initial STATUS_NOT_SUPPORTED; the PnP
     * manager supplies the input list in that case too. */
    if ((NT_SUCCESS(result.Status) || result.Status == STATUS_NOT_SUPPORTED) &&
            Wk6PnpIrp(d, a->Pdo, irp, FALSE) == WKN6_STATUS_SUCCESS) {
        result.Status = STATUS_SUCCESS;
        result.Information = irp->IoStatus.Information;
    }
    irp->IoStatus = result;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return result.Status;
}

/* The device below finished the start: record its final status for the
 * image's start cycle (success only with STATUS_SUCCESS). Any IRQL up to
 * DISPATCH_LEVEL; the reservation is released under the core lock. */
static NTSTATUS NTAPI sysStartCompleted(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    SYS_FILTER *f = context;
    WK6_DRIVER *d;
    KIRQL irql;
    (void)device;
    if (irp->PendingReturned) IoMarkIrpPending(irp);
#ifdef WKN6_TRACE
    WK6_TRACE_STATUS("filter start done", (ULONG)irp->IoStatus.Status);
#endif
    Wk6PnpStartResult(f->StartDriver, f->Pdo, irp->IoStatus.Status == STATUS_SUCCESS);
    Wk6Lock(&irql);
    d = f->StartDriver;
    f->StartDriver = NULL;
    Wk6Unlock(irql);
    Wk6ReleaseDriver(d);
    IoReleaseRemoveLock(&f->RemoveLock, irp);
    return STATUS_SUCCESS;
}

/* A device query or set power IRP done below: a filter on Windows 2000, XP
 * and Server 2003 starts the next power IRP from its completion routine. */
static NTSTATUS NTAPI sysPowerCompleted(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    SYS_FILTER *f = context;
    (void)device;
    if (irp->PendingReturned) IoMarkIrpPending(irp);
#ifdef WKN6_TRACE
    WK6_TRACE_STATUS("filter device power done", (ULONG)irp->IoStatus.Status);
#endif
    PoStartNextPowerIrp(irp);
    IoReleaseRemoveLock(&f->RemoveLock, irp);
    return STATUS_SUCCESS;
}

#endif
static NTSTATUS sysCompleteIrp(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

#ifndef WKN6_ROUTE_9X
/* The route's filter device above the native FDO. Everything passes down
 * unchanged under the filter's remove lock; a start first reaches the
 * image's MiniportStartDevice, then goes down with a completion routine
 * that reports how it ended. The watch is reserved under the core lock
 * before the image is called: a start while a watch is held, or for a
 * driver that is closing, fails here. */
static NTSTATUS sysFilterForward(SYS_FILTER *f, PIRP irp, unsigned major, unsigned minor)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PDEVICE_OBJECT device = f->Self, lower;
    SYS_DRIVER *route;
    WK6_DRIVER *d;
    NTSTATUS status;
    KIRQL irql;
#ifdef WKN6_TRACE
    if (major == IRP_MJ_PNP || major == IRP_MJ_POWER)
        WK6_TRACE_VALUE("filter irp major.minor=", ((ULONG)major << 8) | minor);
#endif
    status = IoAcquireRemoveLock(&f->RemoveLock, irp);
    if (!NT_SUCCESS(status)) {
        if (major == IRP_MJ_POWER && (minor == IRP_MN_SET_POWER || minor == IRP_MN_QUERY_POWER))
            PoStartNextPowerIrp(irp);
        return sysCompleteIrp(irp, status);
    }
    lower = f->Lower;                    /* valid while the remove lock is held */
    if (major == IRP_MJ_POWER) {
        if ((minor == IRP_MN_SET_POWER || minor == IRP_MN_QUERY_POWER) &&
                stack->Parameters.Power.Type == DevicePowerState) {
            IoCopyCurrentIrpStackLocationToNext(irp);
            IoSetCompletionRoutine(irp, sysPowerCompleted, f, TRUE, TRUE, TRUE);
            return PoCallDriver(lower, irp);
        }
        /* Only a query or set starts the next power IRP (not wait-wake or power sequence). */
        if (minor == IRP_MN_SET_POWER || minor == IRP_MN_QUERY_POWER) PoStartNextPowerIrp(irp);
        IoSkipCurrentIrpStackLocation(irp);
        status = PoCallDriver(lower, irp);
        IoReleaseRemoveLock(&f->RemoveLock, irp);
        return status;
    }
    if (major == IRP_MJ_PNP && minor == IRP_MN_START_DEVICE) {
        Wk6Lock(&irql);
        d = findDriver(device->DriverObject, 1);
        route = sysFindDriver(device->DriverObject, NULL);
        if (d && route && d->Registered && !d->Closing && !route->Closing && !route->SystemUnloading &&
            d->Pnp.StartDevice && !f->StartDriver) {
            ++d->Refs;
            f->StartDriver = d;
        } else d = NULL;
        Wk6Unlock(irql);
        if (!d) {
            status = sysCompleteIrp(irp, STATUS_UNSUCCESSFUL);
            IoReleaseRemoveLock(&f->RemoveLock, irp);
            return status;
        }
        status = (NTSTATUS)Wk6PnpIrp(d, f->Pdo, irp, TRUE);
        if (!NT_SUCCESS(status)) {
            Wk6Lock(&irql);
            f->StartDriver = NULL;
            Wk6Unlock(irql);
            Wk6ReleaseDriver(d);
            status = sysCompleteIrp(irp, status);
            IoReleaseRemoveLock(&f->RemoveLock, irp);
            return status;
        }
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, sysStartCompleted, f, TRUE, TRUE, TRUE);
        return IoCallDriver(lower, irp);
    }
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(lower, irp);
    if (major == IRP_MJ_PNP && minor == IRP_MN_REMOVE_DEVICE) {
        /* The native FDO has handled the removal below. Close the filter to
         * new requests and wait for those using Lower, then detach. Its
         * extension says REMOVED for as long as the device object lives. */
        IoReleaseRemoveLockAndWait(&f->RemoveLock, irp);
        Wk6Lock(&irql);
        f->State = SYS_FILTER_REMOVED;
        --f->Route->Filters;
        if (f->Adapter) {
            f->Adapter->Watched = 0;
            f->Adapter->Watch = NULL;
            f->Adapter = NULL;
        }
        Wk6Unlock(irql);
        IoDetachDevice(lower);
        IoDeleteDevice(device);
        return status;
    }
    IoReleaseRemoveLock(&f->RemoveLock, irp);
    return status;
}

/* The filter's own dispatch path, chosen by the device's identity before
 * any route or vendor lookup. An active filter passes requests down even
 * while the driver closes (the native stack below decides), each counted as
 * a route call; the route cannot finish while it is active. */
static NTSTATUS sysFilterDispatch(SYS_FILTER *f, PIRP irp, unsigned major, unsigned minor)
{
    SYS_DRIVER *s;
    NTSTATUS status;
    KIRQL irql;
    Wk6Lock(&irql);
    if (f->State != SYS_FILTER_ACTIVE) {
        status = f->State == SYS_FILTER_ATTACHING ? STATUS_DEVICE_NOT_READY : STATUS_DELETE_PENDING;
        Wk6Unlock(irql);
        if (major == IRP_MJ_POWER && (minor == IRP_MN_SET_POWER || minor == IRP_MN_QUERY_POWER))
            PoStartNextPowerIrp(irp);
        return sysCompleteIrp(irp, status);
    }
    s = f->Route;
    ++s->Calls;
    Wk6Unlock(irql);
    status = sysFilterForward(f, irp, major, minor);
    sysDropCall(s);
    return status;
}

#endif
#ifdef WKN6_ROUTE_9X
/* The layer's live adapter on a route record, under the core lock. */
static WK6_ADAPTER *sys9xCoreAdapterLocked(SYS_ADAPTER *entry)
{
    WK6_ADAPTER *a;
    for (a = adapters; a; a = a->Next)
        if (a->DeviceKey == entry->Pdo && a->Lower && a->Initialized && !a->Halting) break;
    return a;
}

/* CONFIGMG.H: the CONFIG_ functions WKN51.VXD passes on, and the
 * subfunctions read here. */
#define SYS9X_CONFIG_TEST 0x03UL
#define SYS9X_CONFIG_REMOVE 0x04UL
#define SYS9X_CONFIG_TEST_FAILED 0x09UL
#define SYS9X_CONFIG_PREREMOVE 0x0CUL
#define SYS9X_CONFIG_PREREMOVE2 0x0EUL
#define SYS9X_CONFIG_TEST_CAN_REMOVE 1UL
#define SYS9X_CONFIG_REMOVE_DYNAMIC 0UL

/* The paired VxD calls keep AddDevice out and hold one route call across
 * the delegate. Its synchronous PnP removal leaves the record for the result. */
static VOID sys9xRemovalResult(SYS_DRIVER *s, SYS_ADAPTER *a, ULONG result, KIRQL irql)
{
    int remove;
    if (result == 0 && a->PnpRemoved) a->ConfigRemoved = 1;   /* CONFIGMG.H: CR_SUCCESS */
    remove = !--a->ConfigRemovals && a->PnpRemoveSeen;
    Wk6Unlock(irql);
    if (remove) sysRemoveAdapter(s, a);
    Wk6Lock(&irql);
    --s->NativeRemovals;
    Wk6Unlock(irql);
    sysDropCall(s);
}

/* Record 0119, section 4.7: on the 98 family an unplug reaches NDIS.VXD as
 * configuration calls (CONFIG_PREREMOVE, CONFIG_REMOVE) with no PnP IRP at
 * the route first, and NDIS.VXD closes the protocols' bindings inside them,
 * a close waiting for the open's sends. WKN51.VXD calls this before
 * NDIS.VXD's handler, so the image is told as an NDIS 6 miniport is: a
 * removal with no query-remove before it is a surprise removal
 * (MiniportDevicePnPEventNotify, NdisDevicePnPEventSurpriseRemoved), and
 * the image is paused before the bindings close. A removal at shutdown or
 * restart is left to NDIS.VXD's own order. */
static int sys9xConfigEvent(ULONG node, ULONG function, ULONG sub, int se)
{
    SYS_DRIVER *s, *held = NULL;
    SYS_ADAPTER *a = NULL;
    WK6_ADAPTER *surprise = NULL, *removing = NULL;
    KIRQL irql;

    int paired = 0;

    if (!node) return 0;
    /* The pause may wait; CONFIGMG calls handlers in a thread at
     * PASSIVE_LEVEL, as NDIS.VXD's own waits there show. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        WkN6Sys9xTrace("WKN6R: configuration call above PASSIVE_LEVEL, not acted on=", function);
        return 0;
    }
    Wk6Lock(&irql);
    for (s = sysDrivers; s; s = s->Next) {
        /* Only the paired listener covers a PDO before lower initialize. */
        for (a = s->Adapters; a && a->DevNode != node &&
            (!se || a->RoutedDevNode != node); a = a->Next) ;
        if (a) break;
    }
    if (se && a && s->SeRegistration) {
        if (function == WK51_CONFIG_REMOVE_RESULT) {
            if (a->ConfigRemovals) sys9xRemovalResult(s, a, sub, irql);
            else Wk6Unlock(irql);
            return 0;
        }
        if (function == SYS9X_CONFIG_REMOVE && sub == SYS9X_CONFIG_REMOVE_DYNAMIC &&
            a->NativeAttached && !s->NativeStopped && !s->Closing && !s->SystemUnloading) {
            ++s->Calls;
            ++a->ConfigRemovals;
            ++s->NativeRemovals;
            paired = 1;
        }
    }
    if (a) {
        if (function == SYS9X_CONFIG_TEST) {
            if (sub == SYS9X_CONFIG_TEST_CAN_REMOVE) a->Orderly = 1;
        } else if (function == SYS9X_CONFIG_TEST_FAILED) {
            a->Orderly = 0;
        } else if ((function == SYS9X_CONFIG_PREREMOVE || function == SYS9X_CONFIG_PREREMOVE2 ||
                    function == SYS9X_CONFIG_REMOVE) && sub == SYS9X_CONFIG_REMOVE_DYNAMIC &&
                   a->Initialized && !a->Removing &&
                   !s->NativeStopped && !s->Closing && !s->SystemUnloading) {
            a->Removing = 1;
            if (!a->Orderly) surprise = sys9xCoreAdapterLocked(a);
            removing = sys9xCoreAdapterLocked(a);
            if (removing) {
                ++s->Calls;                  /* the route stays open while the image is told */
                held = s;
            }
        }
    }
    Wk6Unlock(irql);
    WkN6Sys9xTrace("WKN6R: configuration call=", function);
    if (surprise) {
        WkN6Sys9xTrace("WKN6R: removal taken as surprise, devnode=", node);
        Wk6PnPEvent(surprise, WK6_PNP_SURPRISE, NULL, 0);
    }
    if (removing) {
        WkN6Sys9xTrace("WKN6R: pause (none after a surprise notice) before NDIS.VXD's removal, devnode=", node);
        Wk6Pause(removing);
    }
    if (held) sysDropCall(held);
    if (paired) {
        /* Wait for an earlier native AddDevice. NativeRemovals keeps later
         * adds out while the delegate runs and can call the image's halt. */
        KeWaitForSingleObject(&s->NativeMutex, Executive, KernelMode, FALSE, NULL);
        KeReleaseMutex(&s->NativeMutex, FALSE);
    }
    return paired;
}

static VOID NTAPI sys9xConfigRemoval(ULONG node, ULONG function, ULONG sub)
{
    sys9xConfigEvent(node, function, sub, 0);
}

static int NTAPI sys9xSeConfigRemoval(ULONG node, ULONG function, ULONG sub)
{
    return sys9xConfigEvent(node, function, sub, 1);
}

#endif
static NTSTATUS sysDispatchDevice(PDEVICE_OBJECT device, PIRP irp, int fromControl)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PDRIVER_OBJECT object = device->DriverObject;
    unsigned major = stack->MajorFunction, minor = stack->MinorFunction;
    SYS_DRIVER *s;
    SYS_ADAPTER *a = NULL;
    SYS_CONTROL *control = NULL;
    PDRIVER_DISPATCH dispatch = NULL;
    KIRQL irql;
    NTSTATUS status;
    SYS_DISPATCH_CALL call, *active, **link;
    WK6_DRIVER *pnp = NULL;
    int enteredVendor = 0, handled = 0, startRefused = 0;
    int stopping = major == IRP_MJ_PNP && minor == IRP_MN_STOP_DEVICE;
    SYS_FILTER *f = fromControl ? NULL : sysFilterOf(device);
#ifdef WKN6_ROUTE_9X
    WK6_ADAPTER *surprise = NULL, *removing = NULL;
    int startInline = 0;
#endif
#ifdef SYS_TAP_PROBE
    SYS_TAP_EXTENSION *tap = fromControl ? NULL : sysTapReference(device);
    if (tap) {
        /* An IRP sized for the native lower device can reach the tap
         * with no location left for forwarding. */
        if (irp->CurrentLocation <= 1) {
            ObDereferenceObject(tap->Next);
            ObDereferenceObject(device);
            if (major == IRP_MJ_POWER) PoStartNextPowerIrp(irp);
            return sysCompleteIrp(irp, STATUS_INVALID_DEVICE_REQUEST);
        }
        return sysTapDispatch(device, tap, irp);
    }
    if (!fromControl && sysTapIsDevice(device)) {
        if (major == IRP_MJ_POWER) PoStartNextPowerIrp(irp);
        return sysCompleteIrp(irp, STATUS_DELETE_PENDING);
    }
#endif

#ifdef WKN6_ROUTE_9X
    (void)f;                             /* the 98 family's route has no filter device */
#else
    if (f) return sysFilterDispatch(f, irp, major, minor);
#endif
    Wk6Lock(&irql);
    s = sysFindDriver(object, NULL);
    if (s && (s->Closing || s->SystemUnloading) && !s->NativeStopped &&
            ((major == IRP_MJ_PNP && (minor == IRP_MN_REMOVE_DEVICE || minor == IRP_MN_SURPRISE_REMOVAL)) ||
             (major == IRP_MJ_POWER && (minor == IRP_MN_SET_POWER || minor == IRP_MN_QUERY_POWER))) &&
            (a = sysFindAdapter(s, NULL, device)) != NULL) {
        /* The native NDIS keeps its teardown while the route closes: removal
         * retires the adapter (and the driver reference it holds), and power
         * queries and sets are answered (and started) by the native FDO. */
        ++s->Calls;
        dispatch = s->Native.Dispatch[major];
#ifdef WKN6_NDIS50
        if (major == IRP_MJ_PNP && minor == IRP_MN_SURPRISE_REMOVAL) a->Surprised = 1;   /* record 0118 */
#endif
#ifdef SYS_TAP_USB_GONE
        if (major == IRP_MJ_PNP && minor == IRP_MN_SURPRISE_REMOVAL) sysTapSetSurprisedLocked(a->Pdo, 1);
#endif
    } else if (s && !s->Closing && !s->SystemUnloading) {
        ++s->Calls;
        a = sysFindAdapter(s, NULL, device);
        for (control = sysControls; control; control = control->Next)
            if (control->Object == device) break;
        if (control) {
            WK6_DEVICE *upper;
            /* The native name is visible before the upper extension is. */
            for (upper = devices; upper && upper->Lower != control; upper = upper->Next) ;
            if (!control->Removing && upper) dispatch = control->Dispatch[major];
            if (dispatch) ++control->Calls;
            else control = NULL;
        } else if (a) dispatch = s->Native.Dispatch[major];
#ifdef WKN6_ROUTE_9X
        /* NDIS.VXD makes the adapter's device without AddDevice, so a device
         * the route does not know yet (before the lower initialize names its
         * FDO) is the native NDIS's; the vendor's own devices are its control
         * devices, dispatched above (record 0119, section 4.7). */
        else if (!fromControl && s->Native.Dispatch[major] &&
                 (!s->PublishingDevice || *s->PublishingDevice != device))
            dispatch = s->Native.Dispatch[major];
#endif
        else if (!fromControl && (!s->PublishingDevice || *s->PublishingDevice != device)) {
            dispatch = s->Vendor.Dispatch[major];
            for (active = s->DispatchCalls; active; active = active->Next)
                if (active->Device == device && active->Irp == irp) break;
            if (active) {
                WK6_DRIVER *d = findDriver(object, 1);
                dispatch = d ? d->Original.Dispatch[major] : NULL;
                if (active->Chained || dispatch == s->Vendor.Dispatch[major] ||
                    dispatch == sysDispatch) dispatch = NULL;
                active->Chained = 1;
            } else if (dispatch) {
                call.Device = device;
                call.Irp = irp;
                call.Chained = 0;
                call.Next = s->DispatchCalls;
                s->DispatchCalls = &call;
                enteredVendor = 1;
            }
        }
        if (a && major == IRP_MJ_PNP) {
            if (stopping) a->StopRequested = 1;
            else if (minor == IRP_MN_START_DEVICE) a->StopRequested = 0;
#ifdef WKN6_NDIS50
            /* Record 0118: 2000's NDIS 5.0 has no surprise notification; the
             * route marks the adapter before the native NDIS sees the request,
             * so the halt that follows is the surprise-removed one. */
            if (minor == IRP_MN_SURPRISE_REMOVAL) a->Surprised = 1;
            else if (minor == IRP_MN_START_DEVICE) a->Surprised = 0;
#endif
#ifdef SYS_TAP_USB_GONE
            if (minor == IRP_MN_SURPRISE_REMOVAL || minor == IRP_MN_START_DEVICE)
                sysTapSetSurprisedLocked(a->Pdo, minor == IRP_MN_SURPRISE_REMOVAL);
#endif
            /* The image's PnP options (NdisSetOptionalHandlers) see their IRPs. */
            pnp = findDriver(object, 1);
#ifdef WKN6_ROUTE_9X
            /* Record 0119, section 4.7: MiniportStartDevice from the PnP
             * hook, before NDIS.VXD's entry; no resource filter callback.
             * The removal rule of the routed stub: a removal with no
             * query-remove or stop before it is a surprise removal. */
            if (minor == IRP_MN_QUERY_REMOVE_DEVICE || stopping) a->Orderly = 1;
            else if (minor == IRP_MN_CANCEL_REMOVE_DEVICE) a->Orderly = 0;
            if ((minor == IRP_MN_SURPRISE_REMOVAL || (minor == IRP_MN_REMOVE_DEVICE && !a->Orderly)) &&
                a->Initialized && !a->Removing && !s->NativeStopped)
                surprise = sys9xCoreAdapterLocked(a);
            /* NDIS.VXD closes the protocols' bindings inside the removal,
             * before it halts the miniport, and a close waits for the open's
             * sends; NDIS 6 pauses the miniport first, and the pause is where
             * an image completes what it holds (record 0119, section 4.7). */
            if ((minor == IRP_MN_SURPRISE_REMOVAL || minor == IRP_MN_REMOVE_DEVICE) &&
                a->Initialized && !a->Removing && !s->NativeStopped) {
                removing = sys9xCoreAdapterLocked(a);
                a->Removing = 1;      /* told once, by a configuration call or this IRP */
            }
            WkN6Sys9xTrace("WKN6R: PnP IRP minor=", minor);
            if (pnp && pnp->Registered && !pnp->Closing &&
                (minor == IRP_MN_START_DEVICE || stopping) && pnp->Pnp.StartDevice) ++pnp->Refs;
            else pnp = NULL;
            if (pnp && minor == IRP_MN_START_DEVICE) startInline = 1;
#else
            if (pnp && pnp->Registered && !pnp->Closing &&
                ((minor == IRP_MN_FILTER_RESOURCE_REQUIREMENTS && pnp->Pnp.FilterResourceRequirements && a->Below) ||
                 ((minor == IRP_MN_START_DEVICE || stopping) && pnp->Pnp.StartDevice))) ++pnp->Refs;
            else pnp = NULL;
            /* With MiniportStartDevice the start comes through the route's filter;
             * one that reaches the FDO without it cannot be watched and fails. */
            if (pnp && minor == IRP_MN_START_DEVICE && !a->Watched) startRefused = 1;
#endif
        }
    } else s = NULL;
    Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
    if (surprise) {
        WkN6Sys9xTrace("WKN6R: removal taken as surprise, minor=", minor);
        Wk6PnPEvent(surprise, WK6_PNP_SURPRISE, NULL, 0);
    }
    if (removing) {
        WkN6Sys9xTrace("WKN6R: pause (none after a surprise notice) before the native removal, minor=", minor);
        Wk6Pause(removing);
    }
    if (startInline) {
        /* The image's refusal completes the IRP; the start cycle ends with
         * the lower initialize, whose completion the route cannot see. */
        status = (NTSTATUS)Wk6PnpIrp(pnp, a->Pdo, irp, TRUE);
        WkN6Sys9xTrace("WKN6R: start callback at the start IRP=", (ULONG)status);
        if (!NT_SUCCESS(status)) {
            status = sysCompleteIrp(irp, status);
            handled = 1;
        }
    }
    (void)startRefused;
#else
#ifdef WKN6_NDIS50
    /* Record 0118: the image hears of a surprise removal before the native
     * NDIS 5.0 sees the request, as NDIS 6 tells a miniport first, so the
     * core stops admitting work for the missing device (the route call this
     * dispatch holds keeps the route open). */
    if (s && a && major == IRP_MJ_PNP && minor == IRP_MN_SURPRISE_REMOVAL) sysNotifySurprise(a);
#endif
    if (pnp && minor == IRP_MN_FILTER_RESOURCE_REQUIREMENTS) {
        status = sysFilterResources(pnp, a, irp);
        handled = 1;
    } else if (startRefused) {
        status = sysCompleteIrp(irp, STATUS_UNSUCCESSFUL);
        handled = 1;
    }
#endif
    if (!handled && dispatch) status = dispatch(device, irp);
    else if (!handled) {
        status = STATUS_INVALID_DEVICE_REQUEST;
        irp->IoStatus.Status = status;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
    }
    if ((a && stopping) || enteredVendor) {
        Wk6Lock(&irql);
        if (a && stopping && status != STATUS_PENDING) a->StopRequested = 0;
        if (enteredVendor) {
            for (link = &s->DispatchCalls; *link != &call; link = &(*link)->Next) ;
            *link = call.Next;
        }
        Wk6Unlock(irql);
    }
    if (pnp) {
        /* A stop opens a new start cycle; the filter's completion routine records each start. */
        if (stopping) Wk6PnpStartResult(pnp, a->Pdo, FALSE);
        Wk6ReleaseDriver(pnp);
    }
    if (a && major == IRP_MJ_PNP && minor == IRP_MN_REMOVE_DEVICE) {
#ifdef WKN6_ROUTE_9X
        int defer;
        Wk6Lock(&irql);
        defer = a->ConfigRemovals != 0;
        if (defer) {
            a->PnpRemoveSeen = 1;
            if (dispatch && status == STATUS_SUCCESS) a->PnpRemoved = 1;
        }
        Wk6Unlock(irql);
        if (!defer)
#endif
            sysRemoveAdapter(s, a);
    }
    if (control) {
        Wk6Lock(&irql);
        if (!--control->Calls) KeSetEvent(&control->Changed, IO_NO_INCREMENT, FALSE);
        Wk6Unlock(irql);
    }
    if (s) sysDropCall(s);
    return status;
}

static NTSTATUS NTAPI sysDispatch(PDEVICE_OBJECT device, PIRP irp)
{
#ifdef WK6_NATIVE_DIAG
    NTSTATUS status;
    if (sysDiagDispatch(device, irp, IoGetCurrentIrpStackLocation(irp), &status))
        return status;
#endif
    return sysDispatchDevice(device, irp, 0);
}

static NTSTATUS NTAPI sysControlDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    return sysDispatchDevice(device, irp, 1);
}

#ifndef WKN6_ROUTE_9X
/* The start watch for an image with MiniportStartDevice: a filter device
 * attached directly above the native FDO inside the function driver's
 * AddDevice, so upper filters attach above it and IRPs are sized for it
 * (IoAttachDeviceToDeviceStack). Without it a start cannot be watched and
 * the FDO refuses it. */
static VOID sysAttachFilter(SYS_DRIVER *s, SYS_ADAPTER *a, PDRIVER_OBJECT object, PDEVICE_OBJECT fdo)
{
    PDEVICE_OBJECT filter = NULL, lower;
    SYS_FILTER *f;
    KIRQL irql;
    if (!NT_SUCCESS(IoCreateDevice(object, sizeof(SYS_FILTER), NULL, fdo->DeviceType,
            fdo->Characteristics, FALSE, &filter))) return;
    if (!sysFilterLayout(filter)) {
        /* Not the device object layout the identity test relies on. */
        IoDeleteDevice(filter);
        return;
    }
    f = filter->DeviceExtension;
    clearBytes(f, sizeof(*f));
    f->Pdo = a->Pdo;
    f->Route = s;
    IoInitializeRemoveLock(&f->RemoveLock, SYS_TAG, 0, 0);
    f->State = SYS_FILTER_ATTACHING;
    f->Self = filter;
    f->Check = ~(ULONG_PTR)filter;
    Wk6Lock(&irql);
    f->Signature = SYS_FILTER_SIGNATURE;  /* identity complete: requests are refused while attaching */
    ++s->Filters;
    Wk6Unlock(irql);
    lower = IoAttachDeviceToDeviceStack(filter, fdo);
    if (lower != fdo) {
        /* Not attached, or not directly above the native FDO: nothing was
         * admitted while attaching, so it is undone at once. */
        Wk6Lock(&irql);
        f->State = SYS_FILTER_REMOVED;
        --s->Filters;
        Wk6Unlock(irql);
        if (lower) IoDetachDevice(lower);
        IoDeleteDevice(filter);
        return;
    }
    filter->DeviceType = lower->DeviceType;
    filter->Characteristics = lower->Characteristics;
    filter->Flags = (filter->Flags & ~(DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE | DO_POWER_INRUSH)) |
        (lower->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE | DO_POWER_INRUSH));
    Wk6Lock(&irql);
    f->Lower = lower;
    f->Adapter = a;
    a->Watch = f;
    a->Watched = 1;
    f->State = SYS_FILTER_ACTIVE;        /* forwarding from here */
    Wk6Unlock(irql);
    filter->Flags &= ~DO_DEVICE_INITIALIZING;
}

#endif
#ifdef WKN6_ROUTE_9X
static NTSTATUS sys9xRegisterAgain(SYS_DRIVER *s)
{
    PDRIVER_OBJECT object = s->Object;
    WK6_DRIVER_ENTRIES live;
    SYS_NATIVE_CHARS native;
    NDIS_STATUS status;
    KIRQL irql;
    unsigned i;

    live.AddDevice = object->DriverExtension->AddDevice;
    live.Unload = object->DriverUnload;
    copyBytes(live.Dispatch, object->MajorFunction, sizeof(live.Dispatch));
    sysBuildCharacteristics(&native, &s->LowerChars);
    status = NdisMRegisterMiniport(s->Wrapper, &native, sizeof(native));

    Wk6Lock(&irql);
    if (status == NDIS_STATUS_SUCCESS) {
        if (object->DriverExtension->AddDevice != live.AddDevice)
            s->Native.AddDevice = object->DriverExtension->AddDevice;
        if (object->DriverUnload != live.Unload) s->Native.Unload = object->DriverUnload;
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
            if (object->MajorFunction[i] != live.Dispatch[i])
                s->Native.Dispatch[i] = object->MajorFunction[i];
        /* The new record exists even if native AddDevice subsequently fails. */
        s->NativeEmpty = 0;
    }
    object->DriverExtension->AddDevice = live.AddDevice;
    object->DriverUnload = live.Unload;
    copyBytes(object->MajorFunction, live.Dispatch, sizeof(live.Dispatch));
    Wk6Unlock(irql);
    WkN6Sys9xTrace("WKN6R: SE re-registration status=", (ULONG)status);
    return status == NDIS_STATUS_SUCCESS ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

/* Withdrawal drains the AddDevice call before it can release the wrapper.
 * Keep the native mutex until the new FDO and PDO record are published. */
static NTSTATUS sys9xBeginNativeAdd(SYS_DRIVER *s, SYS_ADAPTER *a)
{
    NTSTATUS status = STATUS_SUCCESS;
    int empty;
    KIRQL irql;

    if (!s->SeRegistration) {
        a->RoutedDevNode = WkN6Sys9xRouteDevNode(a->Pdo);
        return STATUS_SUCCESS;
    }
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_REQUEST;
    KeWaitForSingleObject(&s->NativeMutex, Executive, KernelMode, FALSE, NULL);
    Wk6Lock(&irql);
    empty = s->NativeEmpty;
    if (s->NativeAdding || s->NativeRemovals || s->Closing || s->SystemUnloading)
        status = STATUS_DEVICE_NOT_READY;
    else s->NativeAdding = 1;
    Wk6Unlock(irql);
    if (!NT_SUCCESS(status)) {
        KeReleaseMutex(&s->NativeMutex, FALSE);
        return status;
    }

    a->RoutedDevNode = WkN6Sys9xRouteSeDevNode(a->Pdo, sys9xSeConfigRemoval);
    a->DevNode = a->RoutedDevNode;
    /* Each SE add needs a paired removal to account for the native reference. */
    if (!a->RoutedDevNode) status = STATUS_DEVICE_NOT_READY;
    else if (empty && WkN6Sys9xSeRegistration() == 2) status = sys9xRegisterAgain(s);
    if (!NT_SUCCESS(status)) {
        Wk6Lock(&irql);
        s->NativeAdding = 0;
        Wk6Unlock(irql);
        KeReleaseMutex(&s->NativeMutex, FALSE);
    }
    return status;
}
#endif

static NTSTATUS NTAPI sysAddDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT pdo)
{
    SYS_DRIVER *s;
    SYS_ADAPTER *a, *existing;
    PDRIVER_ADD_DEVICE predecessor = NULL;
    PDEVICE_OBJECT before, top;
    KIRQL irql;
    NTSTATUS status;
    int watch = 0;
#ifdef WKN6_ROUTE_9X
    int nativeAdd = 0;
#endif

    Wk6Lock(&irql);
    s = sysFindDriver(object, NULL);
    existing = s ? sysFindAdapter(s, pdo, NULL) : NULL;
    if (existing && existing->VendorAdding) {
        WK6_DRIVER *d = findDriver(object, 1);
        if (d) predecessor = d->Original.AddDevice;
        if (predecessor == sysAddDevice || predecessor == s->Vendor.AddDevice ||
            predecessor == s->Native.AddDevice) predecessor = NULL;
        existing->VendorAdding = 0;
        Wk6Unlock(irql);
        return predecessor ? predecessor(object, pdo) : STATUS_SUCCESS;
    }
    Wk6Unlock(irql);
    if (existing) return STATUS_INVALID_DEVICE_REQUEST;
    a = ExAllocatePoolWithTag(NonPagedPool, sizeof(*a), SYS_TAG);
    if (!a) return STATUS_INSUFFICIENT_RESOURCES;
    clearBytes(a, sizeof(*a));
    a->Pdo = pdo;
    Wk6Lock(&irql);
    s = sysFindDriver(object, NULL);
    if (s && !s->Closing && !s->SystemUnloading && !sysFindAdapter(s, pdo, NULL)) {
        ++s->Calls;
        a->Next = s->Adapters;
        s->Adapters = a;
    } else s = NULL;
    Wk6Unlock(irql);
    if (!s) {
        ExFreePool(a);
        return STATUS_NO_SUCH_DEVICE;
    }
    status = (NTSTATUS)Wk6AddDevice(object, pdo);
    if (status == STATUS_SUCCESS && s->Vendor.AddDevice &&
        s->Vendor.AddDevice != s->Native.AddDevice) {
        Wk6Lock(&irql);
        a->VendorAdding = 1;
        Wk6Unlock(irql);
        status = s->Vendor.AddDevice(object, pdo);
        Wk6Lock(&irql);
        a->VendorAdding = 0;
        Wk6Unlock(irql);
    }
#ifdef WKN6_ROUTE_9X
    if (NT_SUCCESS(status)) {
        status = sys9xBeginNativeAdd(s, a);
        nativeAdd = NT_SUCCESS(status) && s->SeRegistration;
    }
#endif
    if (NT_SUCCESS(status)) {
        before = IoGetAttachedDeviceReference(pdo);
        status = s->Native.AddDevice(object, pdo);
        if (NT_SUCCESS(status)) {
            /* Upper filters attach after AddDevice. A vendor FDO already
             * in the stack keeps its own dispatch entries. */
            top = IoGetAttachedDeviceReference(pdo);
            Wk6Lock(&irql);
            if (top != before && top->DriverObject == object) {
                WK6_DRIVER *d = findDriver(object, 1);
                a->Fdo = top;
                a->Below = before;
                watch = d && d->Pnp.StartDevice;
            }
            Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
            /* No filter device on the 98 family: the PnP hook sees the start. */
            (void)watch;
            WkN6Sys9xTrace("WKN6R: device record made by AddDevice, fdo=", (ULONG)(ULONG_PTR)a->Fdo);
#else
            if (watch) sysAttachFilter(s, a, object, top);
#endif
            ObDereferenceObject(top);
        }
        ObDereferenceObject(before);
    }
#ifdef WKN6_ROUTE_9X
    if (nativeAdd) {
        Wk6Lock(&irql);
        if (NT_SUCCESS(status)) {
            a->NativeAttached = 1;
            s->NativeEmpty = 0;
        }
        s->NativeAdding = 0;
        Wk6Unlock(irql);
        KeReleaseMutex(&s->NativeMutex, FALSE);
    }
#endif
    if (!NT_SUCCESS(status)) sysRemoveAdapter(s, a);
    sysDropCall(s);
    return status;
}

static VOID __stdcall sysDeregisterMiniportDriver(PVOID handle)
{
    WK6_DRIVER *d;
    SYS_DRIVER *s;
    KIRQL irql;
    WK6_TRACE_CALL("NdisMDeregisterMiniportDriver");
    Wk6Lock(&irql);
    d = findDriver(handle, 0);
    s = d ? sysFindDriver(d->Object, NULL) : NULL;
    /* A start watch still attached (no removal has reached it) refuses the
     * deregistration before the route closes: the device is still in a PnP
     * stack and its removal must still reach the native FDO. */
    if (!s || d->Closing || s->Closing || s->SystemUnloading || s->Filters) {
        Wk6Unlock(irql);
        return;
    }
    s->Closing = 1;
    while (s->Calls) waitChanged(&s->Changed, &irql);
    if (s->Filters) {
        /* An AddDevice admitted before the close attached one. */
        s->Closing = 0;
        KeSetEvent(&sysListChanged, IO_NO_INCREMENT, FALSE);
        Wk6Unlock(irql);
        return;
    }
    Wk6Unlock(irql);
    /* If deletion cannot be completed, leave the core driver registered.
     * Its adapters can still halt and the vendor can retry deregistration. */
    if (sysDeleteControls(s)) NdisMDeregisterMiniportDriver(handle);
    else {
        Wk6Lock(&irql);
        s->Closing = 0;
        KeSetEvent(&sysListChanged, IO_NO_INCREMENT, FALSE);
        Wk6Unlock(irql);
    }
}

/* Under the core lock, after the vendor's unload has run. */
static VOID sysRestoreRetiredEntries(PDRIVER_OBJECT object)
{
    unsigned i;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = sysRetiredDispatch[i];
    if (object->DriverExtension) object->DriverExtension->AddDevice = sysRetiredAdd;
}

static VOID NTAPI sysUnload(PDRIVER_OBJECT object)
{
    SYS_DRIVER *s;
    PDRIVER_UNLOAD vendor = NULL;
    WK6_DRIVER *d;
    KIRQL irql;
    Wk6Lock(&irql);
    /* The vendor's own deregistration in flight (outside the WDK's contract): its caller may return into the
     * image whatever follows, so the images stay; the unload waits for it to finish, refuse or defer, and for the
     * core to run the driver down, and then runs the vendor's kept unload entry itself, once, as nothing else
     * would. */
    for (;;) {
        s = sysFindDriver(object, NULL);
        if (!(s && s->Closing && !s->SystemUnloading && !s->DeferredWithdraw) && object != sysStagedObject) break;
        sysKeepImages = 1;
        KeClearEvent(&sysListChanged);
        Wk6Unlock(irql);
        KeWaitForSingleObject(&sysListChanged, Executive, KernelMode, FALSE, NULL);
        Wk6Lock(&irql);
    }
    d = findDriver(object, 1);
    if (object == sysOrphanObject && (!s || s->DeferredWithdraw)) {
        vendor = sysOrphanUnload;
        sysOrphanObject = NULL;
        sysOrphanUnload = NULL;
        Wk6Unlock(irql);
        if (vendor) vendor(object);
        Wk6Lock(&irql);
        s = sysFindDriver(object, NULL);
        if (s) s->SystemUnloading = 1;
        else if (sysRetiredSet) sysRestoreRetiredEntries(object);
        Wk6Unlock(irql);
        return;
    }
    if (!s || !d || s->Closing || s->SystemUnloading) {
        Wk6Unlock(irql);
        return;
    }
    s->SystemUnloading = 1;
    while (s->Calls) waitChanged(&s->Changed, &irql);
    if (s->Vendor.Unload != s->Native.Unload &&
        s->Vendor.Unload != (PDRIVER_UNLOAD)d->Chars.UnloadHandler)
        vendor = s->Vendor.Unload;
    if (s->Adapters || s->Filters) {
        /* PnP normally removes the function devices first. One still present
         * (its halt and removal still to come) defers the whole tail; decided,
         * published and (if nothing is left) claimed in this one lock hold. */
        ObReferenceObject(object);       /* held until the finalizer ends */
        s->UnloadPending = 1;
        s->UnloadVendor = vendor;
        Wk6Unlock(irql);
        return;
    }
    Wk6Unlock(irql);

    /* Keep the wrapper and control handles live until both vendor unload
     * entries have had their turn. */
    Wk6UnloadDriver(object);
    if (vendor) vendor(object);
    NdisMDeregisterMiniportDriver(d);
}

/* The deferred tail of a system unload, by its one claimant at PASSIVE_LEVEL
 * once the native teardown retired the adapters, the filters detached and
 * the route calls drained: both vendor unload entries, then the core
 * deregistration (which may finish or defer the route's withdrawal). */
static PDRIVER_OBJECT sysFinishUnload(SYS_DRIVER *s)
{
    PDRIVER_OBJECT object = s->Object;
    PDRIVER_UNLOAD vendor;
    WK6_DRIVER *d;
    KIRQL irql;
    int survived = 0;
    Wk6Lock(&irql);
    vendor = s->UnloadVendor;
    d = findDriver(object, 1);
    s->FinalizerSurvived = &survived;
    Wk6Unlock(irql);
    Wk6UnloadDriver(object);
    if (vendor) vendor(object);
    if (d) NdisMDeregisterMiniportDriver(d);
    else survived = 1;
    if (survived) {
        /* The withdrawal was deferred (a control device still open): the
         * route, its native registration and the withdrawal's reference stay
         * until the system restarts, since the loader keeps the image when
         * its stop finds a route; the finalizer has no further use of it. */
        Wk6Lock(&irql);
        s->FinalizerSurvived = NULL;
        s->UnloadPending = 0;
        s->Finalizing = 0;
        Wk6Unlock(irql);
    }
    return object;                       /* the caller drops the unload's reference last */
}

static VOID NTAPI sysFinalize(PDEVICE_OBJECT device, PVOID context)
{
    SYS_DRIVER *s = context;
    PSYS_ITEM item;
    PDRIVER_OBJECT object;
    KIRQL irql;
    (void)device;
    Wk6Lock(&irql);
    item = s->Finalizer;                 /* the routine owns its item from here */
    s->Finalizer = NULL;
    Wk6Unlock(irql);
    object = sysFinishUnload(s);         /* the route may be gone after this */
    sysItemFree(item);
    ObDereferenceObject(object);
}

static WKN6_STATUS sysBindDriver(WK6_DRIVER *d, const WK6_DRIVER_ENTRIES *original)
{
    SYS_DRIVER *s;
    PDRIVER_OBJECT object = d->Object;
    PSYS_ITEM item = sysWorkDevice ? sysItemAllocate(sysWorkDevice) : NULL;
    unsigned i;
    KIRQL irql;
    if (!item) {
        WK6_TRACE_FAIL("sysBindDriver", "no-finalizer", WKN6_STATUS_RESOURCES);
        return WKN6_STATUS_RESOURCES;
    }
#ifdef WKN6_ROUTE_9X
    {
        /* Record 0119, section 4.7: NDIS.VXD is not known to set AddDevice
         * or an unload entry at its registration. The route takes the
         * entries it did set, and traces which. */
        ULONG set = 0;
        int se = WkN6Sys9xSeRegistration();
        Wk6Lock(&irql);
        s = sysFindDriver(d->Object, NULL);
        if (!s || !object->DriverExtension) {
            Wk6Unlock(irql);
            sysItemFree(item);
            WkN6Sys9xTrace("WKN6R: bind refused, no driver record=", 1);
            return WKN6_STATUS_FAILURE;
        }
        if (object->DriverExtension->AddDevice && object->DriverExtension->AddDevice != original->AddDevice)
            set |= 1;
        if (s->Native.Unload == original->Unload) s->Native.Unload = NULL;
        if (s->Native.Unload) set |= 2;
        if (object->MajorFunction[IRP_MJ_PNP] != original->Dispatch[IRP_MJ_PNP]) set |= 4;
        s->Finalizer = item;
        s->Vendor = *original;
        copyBytes(s->Native.Dispatch, object->MajorFunction, sizeof(s->Native.Dispatch));
        s->Native.AddDevice = (set & 1) ? object->DriverExtension->AddDevice : NULL;
        s->SeRegistration = set == 5 && se;
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = sysDispatch;
        if (set & 1) object->DriverExtension->AddDevice = sysAddDevice;
        object->DriverUnload = sysUnload;
        Wk6Unlock(irql);
        WkN6Sys9xTrace("WKN6R: native registration set add.unload.pnp=", set);
        return WKN6_STATUS_SUCCESS;
    }
#else
    Wk6Lock(&irql);
    s = sysFindDriver(d->Object, NULL);
    if (!s || !object->DriverExtension || !object->DriverExtension->AddDevice ||
        object->DriverExtension->AddDevice == original->AddDevice ||
        !s->Native.Unload || s->Native.Unload == original->Unload) {
#ifdef WKN6_TRACE
        if (!s)
            WK6_TRACE_FAIL("sysBindDriver", "no-driver", WKN6_STATUS_FAILURE);
        else if (!object->DriverExtension)
            WK6_TRACE_FAIL("sysBindDriver", "no-driver-extension", WKN6_STATUS_FAILURE);
        else if (!object->DriverExtension->AddDevice)
            WK6_TRACE_FAIL("sysBindDriver", "no-add-device", WKN6_STATUS_FAILURE);
        else if (object->DriverExtension->AddDevice == original->AddDevice)
            WK6_TRACE_FAIL("sysBindDriver", "add-device-unchanged", WKN6_STATUS_FAILURE);
        else if (!s->Native.Unload)
            WK6_TRACE_FAIL("sysBindDriver", "no-native-unload", WKN6_STATUS_FAILURE);
        else
            WK6_TRACE_FAIL("sysBindDriver", "unload-unchanged", WKN6_STATUS_FAILURE);
#endif
        Wk6Unlock(irql);
        sysItemFree(item);
        return WKN6_STATUS_FAILURE;
    }
    s->Finalizer = item;                 /* the deferred unload's finalizer, if it is ever needed */
    s->Vendor = *original;
    copyBytes(s->Native.Dispatch, object->MajorFunction, sizeof(s->Native.Dispatch));
    s->Native.AddDevice = object->DriverExtension->AddDevice;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = sysDispatch;
    object->DriverExtension->AddDevice = sysAddDevice;
    object->DriverUnload = sysUnload;
    Wk6Unlock(irql);
    return WKN6_STATUS_SUCCESS;
#endif
}

static int sysDeleteControls(SYS_DRIVER *s)
{
    for (;;) {
        SYS_CONTROL *control;
        WK6_DEVICE *device;
        KIRQL irql;
        Wk6Lock(&irql);
        for (control = sysControls; control && control->Driver != s; control = control->Next) ;
        device = NULL;
        if (control) {
            control->Removing = 1;
            for (device = devices; device && device->Lower != control; device = device->Next) ;
        }
        Wk6Unlock(irql);
        if (!control) return 1;
        if (!sysDeleteControl(control, device)) return 0;
    }
}

static VOID sysFinishWithdraw(SYS_DRIVER *s)
{
    PSYS_ITEM item;
    PDRIVER_UNLOAD nativeUnload;
    KIRQL irql;

    /* Native unload can deliver Halt and can reenter the route. Consume
     * the registration before calling it. A failed registration owns
     * only an initialized wrapper. */
    Wk6Lock(&irql);
    nativeUnload = s->Registered ? s->Native.Unload : NULL;
    s->Registered = 0;
    Wk6Unlock(irql);
    if (nativeUnload) nativeUnload(s->Object);
    else NdisTerminateWrapper(s->Wrapper, NULL);

    Wk6Lock(&irql);
    s->NativeStopped = 1;
    while (s->Calls) waitChanged(&s->Changed, &irql);
    Wk6Unlock(irql);
    while (s->Adapters) sysRemoveAdapter(s, s->Adapters);

    Wk6Lock(&irql);
    /* Unused: a claimed finalizer took its item out of the route first. */
    item = s->Finalizing ? NULL : s->Finalizer;
    s->Finalizer = NULL;
    Wk6Unlock(irql);
    if (item) sysItemFree(item);
}

/* The last step of a withdrawal: the entries go back and the route leaves
 * the list in one hold of the core lock. WkN6SysStop reports a withdrawal
 * complete only after the route and core driver leave their lists. The
 * loader then frees the vendor image and writes its own entries, so the route may not write
 * into the driver object after the route has left the list: a finalizer
 * finishing a deferred unload races the loader's stop otherwise. An unload
 * entry no longer the route's own is the loader's and is kept. Until the
 * route leaves, its closing state refuses every request and device. */
static VOID sysCompleteWithdraw(SYS_DRIVER *s, const WK6_DRIVER_ENTRIES *restore, PDRIVER_UNLOAD orphan)
{
    PDRIVER_OBJECT object = s->Object;
    SYS_DRIVER **link;
    KIRQL irql;
    unsigned i;
    Wk6Lock(&irql);
    /* After the system's unload the vendor's state is gone (its unload ran): the loader's own entries
     * go in, not the vendor's (WkN6SysSetRetiredEntries). */
    if (s->SystemUnloading && sysRetiredSet) {
        sysRestoreRetiredEntries(object);
    } else {
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = restore->Dispatch[i];
        if (object->DriverExtension) object->DriverExtension->AddDevice = restore->AddDevice;
    }
    if (object->DriverUnload == sysUnload) object->DriverUnload = restore->Unload;
    sysOutsideLocked(s, orphan);
    for (link = &sysDrivers; *link != s; link = &(*link)->Next) ;
    *link = s->Next;
    KeSetEvent(&sysListChanged, IO_NO_INCREMENT, FALSE);
    Wk6Unlock(irql);
}

/* Under the core lock, as a withdrawal completes or defers. A vendor that deregistered its miniport after a
 * successful DriverEntry and outside the system's unload (the WDK has it deregister only from its unload or a
 * failed DriverEntry) may still be returning into its image from that call, which no lock covers: the images
 * stay until the system restarts (the stop refuses from now on), and its own unload entry, if it has one, is
 * kept for the system's unload to run once through sysUnload, the loader owning the driver's unload entry. */
static VOID sysOutsideLocked(SYS_DRIVER *s, PDRIVER_UNLOAD orphan)
{
    if (!s->EntryDone || s->SystemUnloading) return;
    sysKeepImages = 1;
    if (orphan) {
        sysStagedObject = s->Object;
        sysStagedUnload = orphan;
    }
}

/* The core's last call for a driver, after its rundown (no reference, timer or work item left) and with the
 * driver off its list: a staged vendor unload entry becomes the orphan sysUnload may run. */
static VOID sysReleaseDriver(WK6_DRIVER *d)
{
    KIRQL irql;
    Wk6Lock(&irql);
    if (sysStagedObject && sysStagedObject == d->Object) {
        sysOrphanObject = sysStagedObject;
        sysOrphanUnload = sysStagedUnload;
        sysStagedObject = NULL;
        sysStagedUnload = NULL;
        KeSetEvent(&sysListChanged, IO_NO_INCREMENT, FALSE);
    }
    Wk6Unlock(irql);
}

/* The vendor's own unload entry, neither the native one nor the miniport's unload handler. */
static PDRIVER_UNLOAD sysVendorUnload(SYS_DRIVER *s, WK6_DRIVER *d)
{
    PDRIVER_UNLOAD vendor = s->Vendor.Unload;
    if (vendor == sysUnload || vendor == s->Native.Unload || vendor == (PDRIVER_UNLOAD)d->Chars.UnloadHandler)
        return NULL;
    return vendor;
}

static VOID sysWithdraw(WK6_DRIVER *d)
{
    SYS_DRIVER *s;
    KIRQL irql;
    int ready;

    /* The core calls this for a driver with no wrapper too, since the route has a ReleaseDriver; as before it
     * had one, such a driver has nothing of the route's to withdraw. */
    if (!d->Wrapper) return;

    Wk6Lock(&irql);
    s = sysFindDriver(d->Object, NULL);
    if (!s) {
        Wk6Unlock(irql);
        return;
    }
    s->Closing = 1;
    while (s->Calls) waitChanged(&s->Changed, &irql);
    if (s->Native.Unload == d->Original.Unload) s->Native.Unload = NULL;
    Wk6Unlock(irql);

    /* Keep the wrapper and dispatch gates if native deletion still fails
     * on final withdrawal. The loader must retain the image until Stop
     * can retry. PnP has already removed the function devices on unload. */
    /* A filter device the I/O manager still holds keeps the route's
     * dispatch, so its requests keep reaching the filter's own path. */
    ready = (sysDeleteControls(s) || sysDeleteControls(s)) && !sysFilterDevicesRemain(s);
    if (ready) {
        Wk6DrainDriverObjects(d);
        sysFinishWithdraw(s);
#ifdef WK6_NATIVE_DIAG
        ready = !sysDiagDevicesRemain(s->Object);
#endif
    }
    if (!ready) {
        ObReferenceObject(s->Object);         /* the core drains timers and work items next */
        Wk6Lock(&irql);
        s->DeferredWithdraw = 1;
        if (s->FinalizerSurvived) *s->FinalizerSurvived = 1;
        if (d->Registered) sysOutsideLocked(s, sysVendorUnload(s, d));
        else s->Vendor = d->Original;
        KeSetEvent(&sysListChanged, IO_NO_INCREMENT, FALSE);
        Wk6Unlock(irql);
        return;
    }
    sysCompleteWithdraw(s, d->Registered ? &s->Vendor : &d->Original, d->Registered ? sysVendorUnload(s, d) : NULL);
    ExFreePool(s);
}

static VOID __stdcall sysRegisterShutdown(PVOID lower, PVOID context, PVOID routine)
{
#ifdef WKN6_NDIS50
    /* Keep shutdown callable at bugcheck IRQL without taking the core lock. */
    (void)routine;
    NdisMRegisterAdapterShutdownHandler(lower, context, sysShutdown);
#else
    /* The shared 5.0 core requests per-adapter registration. On 5.1
     * native NDIS already has its shutdown entry in the characteristics. */
    (void)lower; (void)context; (void)routine;
#endif
}

static VOID __stdcall sysDeregisterShutdown(PVOID lower)
{
#ifdef WKN6_NDIS50
    NdisMDeregisterAdapterShutdownHandler(lower);
#else
    (void)lower;
#endif
}

static VOID __stdcall sysIndicateStatus(PVOID lower, ULONG status, PVOID data, unsigned bytes)
{
#ifdef WKN6_TRACE
    if (status == WKN6_STATUS_MEDIA_CONNECT || status == WKN6_STATUS_MEDIA_DISCONNECT)
        WK6_TRACE_PAIR("status native code=", status, "irql=", KeGetCurrentIrql());
#endif
    NdisMIndicateStatus(lower, (NDIS_STATUS)status, data, bytes);
}

static VOID __stdcall sysStatusComplete(PVOID lower)
{
    NdisMIndicateStatusComplete(lower);
}

static VOID __stdcall sysQueryComplete(PVOID lower, ULONG status)
{
    NdisMQueryInformationComplete(lower, (NDIS_STATUS)status);
}

static VOID __stdcall sysSetComplete(PVOID lower, ULONG status)
{
    NdisMSetInformationComplete(lower, (NDIS_STATUS)status);
}

static VOID __stdcall sysIndicateReceive(PVOID lower, WKN_PACKET **packets, unsigned count)
{
    NdisMIndicateReceivePacket(lower, (PNDIS_PACKET *)packets, count);
}

static VOID __stdcall sysSendComplete(PVOID lower, WKN_PACKET *packet, ULONG status)
{
    NdisMSendComplete(lower, (PNDIS_PACKET)packet, (NDIS_STATUS)status);
}

/* The core reads only Private.Head on a native send packet. */
#define SYS_PACKET_HEAD_MATCH (offsetof(NDIS_PACKET, Private.Head) == offsetof(WKN_PACKET, Private.Head))
#if !defined(WKN6_NDIS50) || !defined(_MSC_VER)
typedef char SYS_PACKET_HEAD_ABI[SYS_PACKET_HEAD_MATCH ? 1 : -1];
#endif

static PVOID sysCancelId(WKN_PACKET *packet)
{
#ifdef WKN6_NDIS50
    (void)packet;
    return NULL;
#else
    return NdisGetPacketCancelId((PNDIS_PACKET)packet);
#endif
}

#ifdef WKN6_ROUTE_9X
static int sysDescribeMdl(PVOID, PVOID *, const WKN6_U8 **, WKN6_U32 *);

/* Record 0119, section 4.9: NDIS.VXD cannot take the layer's MDL. Every
 * receive is already copied into the layer's own non-paged buffer
 * (CopyReceivePackets), which a native NDIS_BUFFER from the route's buffer
 * pool describes; the copy stays until the packet returns. */
static WKN_PACKET *sysAllocateReceive(PVOID lower, PVOID mdl, WKN6_U32 length, WKN6_STATUS result)
{
    NDIS_STATUS status;
    PNDIS_PACKET packet = NULL;
    PNDIS_BUFFER buffer = NULL;
    const WKN6_U8 *data = NULL;
    PVOID next;
    WKN6_U32 size = 0;
    (void)lower;
    if (length < WKN6_ETHERNET_HEADER) return NULL;
    if (!sysDescribeMdl(mdl, &next, &data, &size) || !data || size < length) return NULL;
    NdisAllocatePacket(&status, &packet, sysPacketPool);
    if (status != NDIS_STATUS_SUCCESS) return NULL;
    NdisAllocateBuffer(&status, &buffer, sysBufferPool, (PVOID)data, length);
    if (status != NDIS_STATUS_SUCCESS) {
        NdisFreePacket(packet);
        return NULL;
    }
    NdisChainBufferAtBack(packet, buffer);
    NDIS_SET_PACKET_STATUS(packet, (NDIS_STATUS)result);
    NDIS_SET_PACKET_HEADER_SIZE(packet, WKN6_ETHERNET_HEADER);
    return (WKN_PACKET *)packet;
}

static VOID sysFreeReceive(WKN_PACKET *packet)
{
    PNDIS_BUFFER buffer = NULL;
    /* The core frees the copy after the packet is freed. */
    NdisUnchainBufferAtFront((PNDIS_PACKET)packet, &buffer);
    if (buffer) NdisFreeBuffer(buffer);
    NdisFreePacket((PNDIS_PACKET)packet);
}

/* A send packet's buffers (CopyPackets): NDIS.VXD's NdisQueryBuffer reads
 * the buffer's own virtual address and maps nothing; the chain's link leads
 * the 98 family's NDIS_BUFFER as it leads an MDL (ndis51.c). */
static int sys9xDescribeBuffer(PVOID buffer, PVOID *next, const WKN6_U8 **data, WKN6_U32 *size)
{
    PVOID address = NULL;
    UINT length = 0;
    PNDIS_BUFFER following;
    NdisQueryBuffer((PNDIS_BUFFER)buffer, &address, &length);
    NdisGetNextBuffer((PNDIS_BUFFER)buffer, &following);
    *next = following;
    *size = length;
    if (!data) return 1;
    *data = address;
    return 1;
}
#define SYS_DESCRIBE_PACKET sys9xDescribeBuffer
#define SYS_COPY_PACKETS 1
#define SYS_COPY_RECEIVES 1
#else
static WKN_PACKET *sysAllocateReceive(PVOID lower, PVOID mdl, WKN6_U32 length, WKN6_STATUS result)
{
    NDIS_STATUS status;
    PNDIS_PACKET packet = NULL;
    (void)lower;
    if (length < WKN6_ETHERNET_HEADER) return NULL;
    NdisAllocatePacket(&status, &packet, sysPacketPool);
    if (status != NDIS_STATUS_SUCCESS) return NULL;
    NdisChainBufferAtBack(packet, (PNDIS_BUFFER)mdl);
    NDIS_SET_PACKET_STATUS(packet, (NDIS_STATUS)result);
    NDIS_SET_PACKET_HEADER_SIZE(packet, WKN6_ETHERNET_HEADER);
    return (WKN_PACKET *)packet;
}

static VOID sysFreeReceive(WKN_PACKET *packet)
{
    PNDIS_BUFFER mdl;
    /* The core owns the MDL and releases it after the packet is freed. */
    NdisUnchainBufferAtFront((PNDIS_PACKET)packet, &mdl);
    NdisFreePacket((PNDIS_PACKET)packet);
}
#define SYS_DESCRIBE_PACKET sysDescribeMdl
#define SYS_COPY_PACKETS 0
#define SYS_COPY_RECEIVES 0
#endif

static WKN6_STATUS sysOpenConfiguration(WK6_DRIVER *d, WK6_ADAPTER *a, PVOID *result)
{
    SYS_DRIVER *s;
    SYS_ADAPTER *entry;
    SYS_CONFIGURATION *config = NULL;
    PUNICODE_STRING path;
    SYS_DRIVER *pathOwner = NULL;
    PVOID native = NULL;
    SYS_CONFIGURATION *root = NULL;
    NDIS_STATUS status;
    KIRQL irql;
    Wk6Lock(&irql);
    s = sysFindDriver(d->Object, NULL);
    path = d->RegistryPath;
    if (a) {
        entry = s ? sysFindAdapter(s, a->DeviceKey, NULL) : NULL;
        /* each upper open is a configuration of its own over the adapter's,
         * so what it reads stays until it is closed */
        if (entry && entry->Configuration && (entry->Initializing || entry->Initialized)) {
            root = entry->Configuration;
            InterlockedIncrement(SYS_INTERLOCKED_TARGET(root->References));
        }
    } else if (!path && s && !s->Closing && s->RegistryPath.Buffer) {
        ++s->Calls;
        pathOwner = s;
        path = &s->RegistryPath;
    }
    Wk6Unlock(irql);

    if (root) {
        config = sysNewConfiguration();
        if (!config) {
            sysReleaseConfiguration(root);
            return WKN6_STATUS_RESOURCES;
        }
        config->Root = root;
    } else if (!a && path) {
        NdisOpenProtocolConfiguration(&status, &native, path);
        if (pathOwner) sysDropCall(pathOwner);
        if (status != NDIS_STATUS_SUCCESS) return (WKN6_STATUS)status;
        config = sysAdoptConfiguration(native);
        if (!config) return WKN6_STATUS_RESOURCES;
    }
    if (!config) return WKN6_STATUS_NOT_SUPPORTED;
    *result = config;
    return WKN6_STATUS_SUCCESS;
}

static VOID __stdcall sysCloseConfiguration(PVOID handle)
{
    sysReleaseConfiguration(handle);
}

/* NdisMRegisterDevice takes a per-device dispatch table (Windows 2000 DDK).
 * Supply our dispatch there as well as on the driver object, and preserve
 * the caller's current driver-object entries around each native call. */
static WKN6_STATUS __stdcall sysRegisterDevice(PVOID wrapper, PUNICODE_STRING name,
    PUNICODE_STRING symbolic, PDRIVER_DISPATCH *functions, PDEVICE_OBJECT *object, PVOID *handle)
{
    SYS_CONTROL *control;
    SYS_DRIVER *s;
    PDRIVER_DISPATCH saved[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDRIVER_DISPATCH callbacks[IRP_MJ_MAXIMUM_FUNCTION + 1];
    NDIS_STATUS status;
    KIRQL irql;
    unsigned i;

    Wk6Lock(&irql);
    s = sysFindDriver(NULL, wrapper);
    Wk6Unlock(irql);
    if (!s) return WKN6_STATUS_FAILURE;

    control = ExAllocatePoolWithTag(NonPagedPool, sizeof(*control), SYS_TAG);
    if (!control) return WKN6_STATUS_RESOURCES;
    clearBytes(control, sizeof(*control));
    control->Driver = s;
    KeInitializeEvent(&control->Changed, NotificationEvent, FALSE);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
        control->Dispatch[i] = i == IRP_MJ_PNP || i == IRP_MJ_POWER ? NULL : functions[i];
        callbacks[i] = control->Dispatch[i] ? sysControlDispatch : NULL;
    }

    KeWaitForSingleObject(&s->ControlMutex, Executive, KernelMode, FALSE, NULL);
    Wk6Lock(&irql);
    s->PublishingDevice = object;
    copyBytes(saved, s->Object->MajorFunction, sizeof(saved));
    Wk6Unlock(irql);
    status = NdisMRegisterDevice(wrapper, name, symbolic, callbacks, object, &control->Handle);
    Wk6Lock(&irql);
    copyBytes(s->Object->MajorFunction, saved, sizeof(saved));
    if (status == NDIS_STATUS_SUCCESS) {
        control->Object = *object;
        control->Next = sysControls;
        sysControls = control;
        *handle = control;
    }
    s->PublishingDevice = NULL;
    Wk6Unlock(irql);
    KeReleaseMutex(&s->ControlMutex, FALSE);
    if (status != NDIS_STATUS_SUCCESS) ExFreePool(control);
    return (WKN6_STATUS)status;
}

static VOID __stdcall sysDeregisterDevice(PVOID handle)
{
    SYS_CONTROL *control = handle, **link;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = &sysControls; *link != control; link = &(*link)->Next) ;
    *link = control->Next;
    Wk6Unlock(irql);
    ExFreePool(control);
}

static int sysDeleteControl(SYS_CONTROL *control, WK6_DEVICE *upper)
{
    SYS_DRIVER *s = control->Driver;
    PDRIVER_DISPATCH saved[IRP_MJ_MAXIMUM_FUNCTION + 1];
    NDIS_STATUS status;
    KIRQL irql;

    /* Drain admitted dispatches before native deletion. Keep both handles
     * until deletion succeeds so the same upper handle can retry. */
    Wk6Lock(&irql);
    while (control->Calls) waitChanged(&control->Changed, &irql);
    Wk6Unlock(irql);
    KeWaitForSingleObject(&s->ControlMutex, Executive, KernelMode, FALSE, NULL);
    Wk6Lock(&irql);
    copyBytes(saved, s->Object->MajorFunction, sizeof(saved));
    Wk6Unlock(irql);
    status = NdisMDeregisterDevice(control->Handle);
    Wk6Lock(&irql);
    copyBytes(s->Object->MajorFunction, saved, sizeof(saved));
    if (status != NDIS_STATUS_SUCCESS) control->Removing = 0;
    Wk6Unlock(irql);
    if (status == NDIS_STATUS_SUCCESS) NdisDeregisterDeviceEx(upper);
    KeReleaseMutex(&s->ControlMutex, FALSE);
    return status == NDIS_STATUS_SUCCESS;
}

#ifdef WK6_INIT_TRACE
#define SYS_REGISTER_DEVICE_RETURN(value) WK6_INIT_RETURN("NdisRegisterDeviceEx", value)
#else
#define SYS_REGISTER_DEVICE_RETURN(value) WK6_TRACE_RET("NdisRegisterDeviceEx", value)
#endif

/* Keep the wrapper alive until the core publishes the reserved extension. */
static WKN6_STATUS __stdcall sysRegisterDeviceEx(PVOID handle,
    const WK6_DEVICE_ATTRIBUTES *attrs, PDEVICE_OBJECT *object, PVOID *result)
{
    WK6_DRIVER *d;
    WK6_ADAPTER *a;
    SYS_DRIVER *s;
    WKN6_STATUS status;
    KIRQL irql;
#ifdef WK6_INIT_TRACE
    WK6_INIT_ENTER("NdisRegisterDeviceEx");
#else
    WK6_TRACE_CALL("NdisRegisterDeviceEx");
#endif
    WK6_TRACE_PAIR("device attributes type.revision.size=", attrs ?
        ((ULONG)attrs->Header.Type << 24) | ((ULONG)attrs->Header.Revision << 16) | attrs->Header.Size : 0,
        "major=", attrs ? (ULONG_PTR)attrs->MajorFunctions : 0);
    if (!object || !result) SYS_REGISTER_DEVICE_RETURN(WKN6_STATUS_INVALID_DATA);
    *object = NULL;
    *result = NULL;
    Wk6Lock(&irql);
    d = findDriver(handle, 0);
    a = d ? NULL : sysNativeAdapter(handle);
    if (a) d = a->Driver;
    s = d && !d->Closing ? sysFindDriver(d->Object, NULL) : NULL;
    if (s && !s->Closing && !s->SystemUnloading) ++s->Calls;
    else s = NULL;
    Wk6Unlock(irql);
    if (!s) SYS_REGISTER_DEVICE_RETURN(WKN6_STATUS_NOT_SUPPORTED);
    status = NdisRegisterDeviceEx(handle, attrs, object, result);
    sysDropCall(s);
    SYS_REGISTER_DEVICE_RETURN(status);
}

static VOID __stdcall sysDeregisterDeviceEx(PVOID handle)
{
    WK6_DEVICE *upper;
    SYS_CONTROL *control;
    SYS_DRIVER *s;
    KIRQL irql;

    WK6_TRACE_CALL("NdisDeregisterDeviceEx");
    Wk6Lock(&irql);
    for (upper = devices; upper && upper != handle; upper = upper->Next) ;
    if (!upper || upper->Provider != &sysBeneath) {
        Wk6Unlock(irql);
        return;
    }
    control = upper->Lower;
    s = control->Driver;
    if (control->Removing || s->Closing) {
        Wk6Unlock(irql);
        return;
    }
    control->Removing = 1;
    ++s->Calls;
    Wk6Unlock(irql);
    sysDeleteControl(control, upper);
    sysDropCall(s);
}

static WKN6_STATUS sysRegisterSecureDevice(PVOID wrapper, const WK6_DEVICE_ATTRIBUTES *attrs,
    PDEVICE_OBJECT *object, PVOID *handle)
{
    (void)wrapper; (void)attrs; (void)object; (void)handle;
    return WKN6_STATUS_NOT_SUPPORTED;
}

static PDEVICE_OBJECT sysGetWorkDevice(WK6_DRIVER *driver, WK6_ADAPTER *a)
{
    PDEVICE_OBJECT fdo = NULL;
    SYS_DRIVER *s;
    SYS_ADAPTER *entry;
    KIRQL irql;
    if (a) {
        Wk6Lock(&irql);
        s = sysFindDriver(driver->Object, NULL);
        entry = s ? sysFindAdapter(s, a->DeviceKey, NULL) : NULL;
        if (entry) fdo = entry->Fdo;
        Wk6Unlock(irql);
    }
    return fdo ? fdo : sysWorkDevice;
}

static unsigned sysReadVersion(void)
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) WkN6SysReadSetup();
    return (unsigned)sysLevel;
}

#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.8: Setup writes the level as NdisMaxLevel in the
 * [WINWDM] section of SYSTEM.INI, which WKN51.VXD read at Device_Init and
 * the loader took once through the probe; no setting reads as the default. */
VOID WkN6SysReadSetup(void)
{
    unsigned notes;
    InterlockedExchange(SYS_INTERLOCKED_TARGET(sysLevel),
        (LONG)WkN6ReportedLevelIni(WkN6Sys9xLevelText(), &notes));
}
#else
/* Match Setup's WDMHOST service key. Refresh at PASSIVE_LEVEL before the
 * loader enters a vendor image; NdisGetVersion also runs at DISPATCH_LEVEL.
 * Missing or invalid settings use the shared policy default. */
VOID WkN6SysReadSetup(void)
{
    UNICODE_STRING keyName, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG returned;
    struct { KEY_VALUE_PARTIAL_INFORMATION Info; ULONG Tail; } buffer;
    PKEY_VALUE_PARTIAL_INFORMATION entry = &buffer.Info;
    WKN6_U32 value = 0;
    unsigned notes;
    int found = 0;
    ULONG type = 0, length = 0;
    RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST");
    RtlInitUnicodeString(&valueName, L"NdisMaxLevel");
    InitializeObjectAttributes(&attributes, &keyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        if (ZwQueryValueKey(key, &valueName, KeyValuePartialInformation, entry,
            sizeof(buffer), &returned) == STATUS_SUCCESS) {
            found = 1;
            type = entry->Type;
            length = entry->DataLength;
            if (length == sizeof(value)) {
                if (returned >= offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(value))
                    copyBytes(&value, entry->Data, sizeof(value));
                else found = 0;
            }
        }
        ZwClose(key);
    }
    InterlockedExchange(SYS_INTERLOCKED_TARGET(sysLevel),
        (LONG)WkN6ReportedLevel(found, type, length, value, &notes));
}
#endif

#ifdef WKN6_ROUTE_9X
#include "wkn6rpages.h"
#include "wkn6rlive.h"
#endif

/* The 98-family trace build logs each layer allocation and free, so the
 * last lines before a fault in VMM's heap name the block involved. */
#if defined(WKN6_ROUTE_9X) && defined(WKN6_TRACE)
#define SYS9X_POOL_TRACE(label, value) WkN6Sys9xTrace(label, (ULONG)(ULONG_PTR)(value))
#else
#define SYS9X_POOL_TRACE(label, value) ((void)0)
#endif

static PVOID sysAllocate(size_t size, WKN6_U32 tag)
{
    PVOID result;
#ifdef WKN6_ROUTE_9X
    int zero = WkN6Sys9xLiveKind(size);
#endif
    SYS9X_POOL_TRACE("WKN6R: layer alloc size=", size);
#ifdef WKN6_ROUTE_9X
    size = WkN6Sys9xPoolBytes(size);
    if (!WkN6Sys9xTryPool(NonPagedPool, size, &result))
#endif
        result = ExAllocatePoolWithTag(NonPagedPool, size, tag);
#ifdef WKN6_ROUTE_9X
    /* NdisAllocateMemoryWithTagPriority comes here too: what the pool
     * refuses at DISPATCH_LEVEL comes from the reserve (record 0134). */
    if (!result) result = WkN6Sys9xReserveFallback(size);
    WkN6Sys9xLiveAdd(result, zero);
    SYS9X_WATCH_NOTE("layer alloc", result, SYS9X_WATCH_CALLER(size), 'A');
    SYS9X_PAGE_WATCH("layer alloc", SYS9X_WATCH_CALLER(size));
#endif
    SYS9X_POOL_TRACE("WKN6R: layer alloc va=", result);
    return result;
}

#ifdef WKN6_ROUTE_9X
/* The free after the record's decision (live: passed on). */
static VOID sysFreeTail(PVOID memory, int live)
{
    if (WkN6Sys9xReserveFree(memory, live)) {
        SYS9X_WATCH_NOTE("layer free", memory, NULL, 'R');
        return;
    }
    if (!live && WkN6Sys9xHeld(memory)) {        /* its first free is held */
        SYS9X_WATCH_NOTE("layer free", memory, NULL, 'H');
        return;
    }
    if (WkN6Sys9xTryFree(memory)) {
        SYS9X_WATCH_NOTE("layer free", memory, NULL, 'P');
        return;
    }
    if (!live) {                         /* a second free (wkn6rlive.h) */
        SYS9X_WATCH_NOTE("layer free", memory, NULL, 'X');
        return;
    }
    SYS9X_WATCH_NOTE("layer free", memory, NULL, 'N');
    ExFreePool(memory);
    SYS9X_POOL_TRACE("WKN6R: layer freed va=", memory);
}

static VOID sysFreeHeld(PVOID memory, ULONG_PTR one, ULONG_PTR two)
{
    (void)one;
    (void)two;
    sysFreeTail(memory, 1);
}
#endif

static VOID sysFree(PVOID memory)
{
#ifdef WKN6_ROUTE_9X
    int live;
#endif
    SYS9X_POOL_TRACE("WKN6R: layer free va=", memory);
#ifdef WKN6_ROUTE_9X
    SYS9X_WATCH_NOTE("layer free", memory, SYS9X_WATCH_CALLER(memory), 'E');
    SYS9X_PAGE_WATCH("layer free", SYS9X_WATCH_CALLER(memory));
    live = WkN6Sys9xLiveTake(memory);
    if (live && WkN6Sys9xHoldFree(sysFreeHeld, memory, 0, 0)) return;
    sysFreeTail(memory, live);
#else
    ExFreePool(memory);
    SYS9X_POOL_TRACE("WKN6R: layer freed va=", memory);
#endif
}

static PVOID sysAllocateMdl(PVOID address, WKN6_U32 size)
{
    return IoAllocateMdl(address, size, FALSE, FALSE, NULL);
}

static VOID sysBuildMdl(PVOID mdl)
{
    MmBuildMdlForNonPagedPool(mdl);
}

static VOID sysFreeMdl(PVOID mdl)
{
    IoFreeMdl(mdl);
}

static int sysDescribeMdl(PVOID mdl, PVOID *next, const WKN6_U8 **data, WKN6_U32 *size)
{
    PMDL m = mdl;
    *next = m->Next;
    *size = MmGetMdlByteCount(m);
    if (!data) return 1;
    /* NdisAllocateNetBufferAndNetBufferList takes MDLs a miniport has only allocated (a guest reading: the
     * RTL8157 driver passes an IoAllocateMdl chain whose pages are built later), so the window code may ask
     * for the byte count of an MDL that has no mapping and no pages. Such an MDL describes a null mapping;
     * the copy paths refuse it when they need bytes. An MDL with locked pages is mapped on demand, as NDIS does. */
    if (m->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) {
        *data = m->MappedSystemVa;
        return 1;
    }
    if (m->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL)) {
#ifdef WKN6_ROUTE_9X
        /* Record 0119, section 4.1: the 98 family has no
         * MmMapLockedPagesSpecifyCache; NTKERN's MmMapLockedPages answers
         * NULL when it cannot map, a null mapping the copy paths refuse. */
        *data = MmMapLockedPages(m, KernelMode);
        return 1;
#else
        *data = MmGetSystemAddressForMdlSafe(m, NormalPagePriority);
        return *data != NULL;
#endif
    }
    *data = NULL;
    return 1;
}

static PVOID sysPartialMdl(PVOID mdl, WKN6_U32 offset, WKN6_U32 size)
{
    PMDL m = mdl, partial;
    WKN6_U32 length = MmGetMdlByteCount(m);
    PUCHAR address;
    if (!size || offset > length || size > length - offset) return NULL;
    address = (PUCHAR)MmGetMdlVirtualAddress(m) + offset;
    partial = sysAllocateMdl(address, size);
    if (partial) IoBuildPartialMdl(m, partial, address, size);
    return partial;
}

static VOID sysLinkMdl(PVOID mdl, PVOID next)
{
    ((PMDL)mdl)->Next = next;
}

static KIRQL sysIrql(void)
{
    return KeGetCurrentIrql();
}

static WKN6_U64 sysInterruptTime(void)
{
    return KeQueryInterruptTime();
}

static WKN6_U64 sysSystemTime(void)
{
    LARGE_INTEGER time;
    KeQuerySystemTime(&time);
    return (WKN6_U64)time.QuadPart;
}

#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.12: event time on the 98 family. The kernel there
 * runs a DPC when the interrupt that queued it returns, above the ring 0
 * code it interrupted, and a timer's DPC likewise. The native protocols
 * rely on NDIS.VXD's rule that a miniport's interrupt DPC and timer
 * functions run at event time and never above their own interrupted code
 * (the TCP module's send queue is half updated at such a point). So the
 * image's callbacks that the kernel would run from a DPC wait on this queue
 * for a native NDIS.VXD timer of no delay, whose function runs them at
 * DISPATCH_LEVEL in the order they were queued. The queue is changed at
 * DISPATCH_LEVEL, which keeps the kernel's DPCs out (it runs none there)
 * and is all a lock would do: the 98 family has one processor. */
static WK6_LATER sys9xLaterEnd;                  /* the list's end mark, so a waiting entry's Next is never NULL */
static WK6_LATER *sys9xLaterHead = &sys9xLaterEnd, **sys9xLaterTail = &sys9xLaterHead;
static NDIS_TIMER sys9xLaterTimer;
static volatile LONG sys9xLaterArmed;

static WK6_LATER *sys9xLaterUnlink(WK6_LATER **link)
{
    WK6_LATER *later = *link;
    *link = later->Next;
    if (sys9xLaterTail == &later->Next) sys9xLaterTail = link;
    later->Next = NULL;
    return later;
}

static VOID sys9xLaterFire(PVOID first, PVOID context, PVOID second, PVOID third)
{
    WK6_LATER *later;
    KIRQL old;
    (void)first; (void)context; (void)second; (void)third;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    while ((later = sys9xLaterHead) != &sys9xLaterEnd) {
        sys9xLaterUnlink(&sys9xLaterHead);
        later->Run(later);
    }
    InterlockedExchange(SYS_INTERLOCKED_TARGET(sys9xLaterArmed), 0);
    /* Lowering lets the kernel run DPCs queued meanwhile; what they queue
     * here arms the timer again. */
    KeLowerIrql(old);
}

BOOLEAN WK6_API sys9xLater(WK6_LATER *later, VOID (WK6_API *run)(WK6_LATER *))
{
    BOOLEAN queued = FALSE;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (!later->Next) {
        later->Run = run;
        later->Next = &sys9xLaterEnd;
        *sys9xLaterTail = later;
        sys9xLaterTail = &later->Next;
        queued = TRUE;
    }
    KeLowerIrql(old);
    /* No delay, and nothing else: NDIS.VXD's NdisSetTimer of no delay is a
     * Schedule_Global_Event, which the VMM allows from the kernel's DPC;
     * with a delay it is a time-out service the VMM does not allow there
     * (record 0119, section 4.12, read from NDIS.VXD's code). */
    if (queued && !InterlockedExchange(SYS_INTERLOCKED_TARGET(sys9xLaterArmed), 1))
        NdisSetTimer(&sys9xLaterTimer, 0);
    return queued;
}

/* By address, so storage of unknown content (an image's timer about to be
 * initialized) can be asked about too. */
BOOLEAN WK6_API sys9xLaterCancel(WK6_LATER *later)
{
    WK6_LATER **link;
    BOOLEAN removed = FALSE;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    for (link = &sys9xLaterHead; *link != &sys9xLaterEnd; link = &(*link)->Next) {
        if (*link == later) {
            sys9xLaterUnlink(link);
            removed = TRUE;
            break;
        }
    }
    KeLowerIrql(old);
    return removed;
}

/* Once, at PASSIVE_LEVEL, before anything can queue. */
static VOID sys9xLaterStart(void)
{
    NdisInitializeTimer(&sys9xLaterTimer, (PNDIS_TIMER_FUNCTION)sys9xLaterFire, NULL);
}

/* Close after the image's timer and interrupt owners have withdrawn.
 * Cancel a wake that remains after its last entry was removed. */
static int sys9xLaterStop(void)
{
    BOOLEAN cancelled;
    if (sys9xLaterHead != &sys9xLaterEnd) return 0;
    if (!sys9xLaterArmed) return 1;
    NdisCancelTimer(&sys9xLaterTimer, &cancelled);
    if (cancelled) InterlockedExchange(SYS_INTERLOCKED_TARGET(sys9xLaterArmed), 0);
    return !sys9xLaterArmed;
}

#endif

typedef struct {
    KTIMER Timer;
    KDPC Dpc;
    volatile LONG References;
    VOID (*Function)(PVOID), (*Done)(PVOID);
    PVOID Context;
#ifdef WKN6_ROUTE_9X
    WK6_LATER Later;                     /* section 4.12: the function's run waits for event time */
#endif
} SYS_TIMER;

static VOID sysFreeTimer(PVOID handle)
{
    SYS_TIMER *timer = handle;
    if (InterlockedDecrement(SYS_INTERLOCKED_TARGET(timer->References)) == 0) sysFree(timer);
}

#ifdef WKN6_ROUTE_9X
static VOID WK6_API sysTimerRunLater(WK6_LATER *later)
{
    SYS_TIMER *timer = CONTAINING_RECORD(later, SYS_TIMER, Later);
    VOID (*done)(PVOID) = timer->Done;
    PVOID context = timer->Context;
    timer->Function(context);
    sysFreeTimer(timer);
    done(context);
}

/* A native halt can hold up the VMM event while the image polls for its
 * own timers. At the image's sleep, deliver only NDIS 6 timers for
 * adapters inside HaltHandlerEx, with packet callbacks already closed. */
static VOID sys9xDrainHaltTimers(void)
{
    WK6_LATER **link, *later;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    link = &sys9xLaterHead;
    while ((later = *link) != &sys9xLaterEnd) {
        if (later->Run == sysTimerRunLater) {
            SYS_TIMER *timer = CONTAINING_RECORD(later, SYS_TIMER, Later);
            WK6_ADAPTER *a = timer->Function == timerFired ?
                ((WK6_TIMER *)timer->Context)->Async.Owner.Adapter : NULL;
            if (a && a->Halting && a->HaltCallbacksClosed && !a->HaltImageClosed) {
                sys9xLaterUnlink(link);
                later->Run(later);
                /* The callback can cancel another queued timer. */
                link = &sys9xLaterHead;
                continue;
            }
        }
        link = &later->Next;
    }
    KeLowerIrql(old);
}

static VOID (__stdcall *sys9xNativeSleep)(ULONG);

static VOID __stdcall sys9xSleep(ULONG microseconds)
{
    BOOLEAN passive = KeGetCurrentIrql() == PASSIVE_LEVEL;
    if (passive) sys9xDrainHaltTimers();
    sys9xNativeSleep(microseconds);
    if (passive) sys9xDrainHaltTimers();
}
#endif

static VOID NTAPI sysTimerDpc(PKDPC dpc, PVOID context, PVOID one, PVOID two)
{
    SYS_TIMER *timer = context;
#ifndef WKN6_ROUTE_9X
    VOID (*done)(PVOID) = timer->Done;
    PVOID argument = timer->Context;
#endif
    (void)dpc; (void)one; (void)two;
#ifdef WKN6_ROUTE_9X
    SYS9X_PAGE_WATCH("timer", context);
    /* Section 4.12: the run keeps the arm's reference until event time; an
     * arm that fires while a run still waits is taken in by it. */
    if (!sys9xLater(&timer->Later, sysTimerRunLater)) sysFreeTimer(timer);
#else
    timer->Function(argument);
    sysFreeTimer(timer);
    done(argument);
#endif
}

static PVOID sysAllocateTimer(VOID (*function)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    SYS_TIMER *timer = sysAllocate(sizeof(*timer), SYS_TAG);
    if (timer) {
        timer->References = 1;
        timer->Function = function;
        timer->Done = done;
        timer->Context = context;
#ifdef WKN6_ROUTE_9X
        timer->Later.Next = NULL;
#endif
        KeInitializeTimer(&timer->Timer);
        KeInitializeDpc(&timer->Dpc, sysTimerDpc, timer);
    }
    return timer;
}

static VOID sysSetTimer(PVOID handle, WKN6_U32 delay)
{
    SYS_TIMER *timer = handle;
    LARGE_INTEGER due;
    due.QuadPart = delay ? -(LONGLONG)millisecondsToTicks(delay) : -1;
    /* Give back the arm before notifying the core that delivery is done. */
    InterlockedIncrement(SYS_INTERLOCKED_TARGET(timer->References));
    KeSetTimer(&timer->Timer, due, &timer->Dpc);
}

static int sysCancelTimer(PVOID handle)
{
    SYS_TIMER *timer = handle;
#ifdef WKN6_ROUTE_9X
    /* Section 4.12: a run that waits for event time has not started; taken
     * off the queue it is cancelled like an arm still in the kernel. Both
     * are looked at (the core arms again only after a run or a cancel, so
     * one at most is outstanding), each giving back its arm's reference;
     * the owner's own reference keeps the record. */
    int removed = 0;
    if (KeCancelTimer(&timer->Timer)) {
        sysFreeTimer(timer);
        removed = 1;
    }
    if (sys9xLaterCancel(&timer->Later)) {
        sysFreeTimer(timer);
        removed = 1;
    }
    return removed;
#else
    if (!KeCancelTimer(&timer->Timer)) return 0;
    sysFreeTimer(timer);
    return 1;
#endif
}

typedef struct {
    PSYS_ITEM Item;
#ifndef WKN6_ROUTE_9X
    PDEVICE_OBJECT Device;
#endif
    VOID (*Function)(PVOID), (*Done)(PVOID);
    PVOID Context;
#ifdef WKN6_TRACE
    ULONG QueuedMs;                      /* when it was queued, for the wait below */
#endif
} SYS_WORK;

#ifdef WKN6_TRACE
/* A work item that waited or ran this long is traced, with its function
 * and whether it is the image's: on route B the image's items go on the
 * delayed queue and the core's (OID drain, hang check) on the critical one
 * (sysQueueCoreWork), so a slow line names what held either queue. */
#define SYS_WORK_SLOW_MS 200UL
#endif

static VOID NTAPI sysWorkRoutine(PDEVICE_OBJECT device, PVOID context)
{
    SYS_WORK *work = context;
    VOID (*done)(PVOID) = work->Done;
    VOID (*function)(PVOID) = work->Function;
    PVOID argument = work->Context;
#ifdef WKN6_TRACE
    ULONG start = WkN6SysTraceTickMs(), wait = start - work->QueuedMs, ran;
    /* done is set only for the image's own items (sysQueueWork) */
    if (wait >= SYS_WORK_SLOW_MS) {
        WK6_TRACE_PAIR("work slow wait ms=", wait, "function=", (ULONG_PTR)function);
        WK6_TRACE_PAIR("work slow image=", done != NULL, "run=", 0);
    }
#endif
    (void)device;
    SYS9X_PAGE_WATCH("work", context);
    function(argument);
#ifdef WKN6_TRACE
    /* the item may be freed by now: only the locals are read */
    ran = WkN6SysTraceTickMs() - start;
    if (ran >= SYS_WORK_SLOW_MS) {
        WK6_TRACE_PAIR("work slow run ms=", ran, "function=", (ULONG_PTR)function);
        WK6_TRACE_PAIR("work slow image=", done != NULL, "run=", 1);
    }
#endif
    if (done) done(argument);
}

static PVOID sysAllocateWork(PDEVICE_OBJECT device)
{
    SYS_WORK *work = sysAllocate(sizeof(*work), SYS_TAG);
    if (!work) return NULL;
    work->Item = sysItemAllocate(device);
    if (work->Item) {
        work->Done = NULL;
#ifndef WKN6_ROUTE_9X
        /* A detached work item can outlive the adapter's device ownership. */
        work->Device = device;
        ObReferenceObject(device);
#endif
        return work;
    }
    sysFree(work);
    return NULL;
}

static VOID sysQueueWork(PVOID handle, VOID (*function)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    SYS_WORK *work = handle;
    work->Function = function;
    work->Done = done;
    work->Context = context;
#ifdef WKN6_TRACE
    work->QueuedMs = WkN6SysTraceTickMs();
#endif
    sysItemQueue(work->Item, sysWorkRoutine, DelayedWorkQueue, work);
}

static VOID sysFreeWork(PVOID handle)
{
    SYS_WORK *work = handle;
    sysItemFree(work->Item);
#ifndef WKN6_ROUTE_9X
    ObDereferenceObject(work->Device);
#endif
    sysFree(work);
}

/* The core's OID drain on the loader's work device: the I/O manager holds
 * the device (and so this image) while the item is queued or running. The
 * routine touches nothing after the callback, which may free the item. */
static PVOID sysAllocateCoreWork(VOID (*function)(PVOID), PVOID context)
{
    SYS_WORK *work = sysWorkDevice ? sysAllocateWork(sysWorkDevice) : NULL;
    if (work) {
        work->Function = function;
        work->Context = context;
    }
    return work;
}

/* On 98 and ME the core's items (the OID drain, which carries the Native
 * 802.11 face's indications and a held SSID set's completion up, and the
 * image's hang check) go on NTKERN's critical work queue, as WKW120's eject
 * work does: the delayed queue is the image's own items' queue, and on the
 * real T2UB under 98 SE (reading t2ub98bsod-98se-97) the face's media
 * connect waited 4.1 s there after the association, the supplicant held in
 * its SSID set meanwhile, so it never answered the AP's message 1 (record
 * 0115, section 3.7). NT keeps the delayed queue, which has several
 * workers there. */
#ifdef WKN6_ROUTE_9X
#define SYS_CORE_WORK_QUEUE CriticalWorkQueue
#else
#define SYS_CORE_WORK_QUEUE DelayedWorkQueue
#endif

static VOID sysQueueCoreWork(PVOID handle)
{
    SYS_WORK *work = handle;
#ifdef WKN6_TRACE
    work->QueuedMs = WkN6SysTraceTickMs();
#endif
    sysItemQueue(work->Item, sysWorkRoutine, SYS_CORE_WORK_QUEUE, work);
}

static const WK6_KERNEL sysKernel = {
    sysAllocate, sysFree, sysAllocateMdl, sysBuildMdl, sysFreeMdl, sysDescribeMdl,
    sysPartialMdl, sysLinkMdl, sysIrql, sysInterruptTime, sysSystemTime,
    sysAllocateTimer, sysSetTimer, sysCancelTimer, sysFreeTimer,
    sysAllocateWork, sysQueueWork, sysFreeWork, NULL, NULL
};

static int sysNameEqual(const char *a, const char *b);

#ifdef WK6_HW_ROUTE_9X
/* The wrapper configuration context of the lower initialize in progress
 * for this lower handle, else NULL. */
static PVOID sys9xConfiguration(PVOID lower)
{
    return lower && lower == sys9xInitLower ? sys9xInitConfiguration : NULL;
}

/* Record 0119, section 4.10: what the hardware code forwards goes to the
 * native NDIS 5.0 with the lower handle; every name is a static import
 * that all three 98 systems export (scripts/imports/wkn6r.sys.allow). */
static PVOID sys9xHwLookup(const char *name)
{
    static const struct { const char *Name; PVOID Address; } natives[] = {
        { "NdisMGetDeviceProperty", (PVOID)NdisMGetDeviceProperty },
        { "NdisMSetAttributesEx", (PVOID)NdisMSetAttributesEx },
        { "NdisMRegisterIoPortRange", (PVOID)NdisMRegisterIoPortRange },
        { "NdisMDeregisterIoPortRange", (PVOID)NdisMDeregisterIoPortRange },
        { "NdisMMapIoSpace", (PVOID)NdisMMapIoSpace },
        { "NdisMUnmapIoSpace", (PVOID)NdisMUnmapIoSpace },
        { "NdisMAllocateSharedMemory", (PVOID)NdisMAllocateSharedMemory },
        { "NdisMFreeSharedMemory", (PVOID)NdisMFreeSharedMemory },
        { "NdisMQueryAdapterResources", (PVOID)NdisMQueryAdapterResources },
        { "NdisMAllocateMapRegisters", (PVOID)NdisMAllocateMapRegisters },
        { "NdisMFreeMapRegisters", (PVOID)NdisMFreeMapRegisters },
        { "NdisReadPciSlotInformation", (PVOID)NdisReadPciSlotInformation },
        { "NdisWritePciSlotInformation", (PVOID)NdisWritePciSlotInformation },
        { "WkN6Sys9xConfiguration", (PVOID)sys9xConfiguration },
        { "WkN6Sys9xLater", (PVOID)sys9xLater },
        { "WkN6Sys9xLaterCancel", (PVOID)sys9xLaterCancel }
    };
    unsigned i;
    for (i = 0; i < sizeof(natives) / sizeof(natives[0]); ++i)
        if (sysNameEqual(name, natives[i].Name)) return natives[i].Address;
    return NULL;
}

static VOID sys9xHwTrace(const char *what, WKN6_STATUS status)
{
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return;
    sys9xHwPrint("wkndis6: %s (%08lx)\n", what, (ULONG)status);
}
#elif defined(WK6_HW_ROUTE_C)
/* Record 0118: a PCI image's registration attributes reach the layer first
 * in its MiniportInitializeEx, before it claims ports or maps registers; the
 * native attributes are set then (deserialized, the interface type, not a
 * bus master), as an NDIS 5 miniport sets them before its claims. The
 * layer's own call at the end of the initialize sets them again in full. */
static VOID __stdcall sysEarlyAttributes(PVOID lower, PVOID context, UINT seconds, ULONG flags, ULONG type)
{
    sysSetAttributes(lower, context, seconds, flags, (int)type);
}

/* Record 0118: what the layer's hardware code forwards goes to the native
 * NDIS 5.x with the lower handle. Shared memory is the layer's own and the
 * bus-master attribute stays with the layer (section 3.3 of the record);
 * the lists, devices, ports and mappings are the native NDIS's. */
static PVOID sysHwLookup(const char *name)
{
    if (sysNameEqual(name, "NdisMGetDeviceProperty")) return (PVOID)NdisMGetDeviceProperty;
    if (sysNameEqual(name, "NdisMRegisterIoPortRange")) return (PVOID)NdisMRegisterIoPortRange;
    if (sysNameEqual(name, "NdisMDeregisterIoPortRange")) return (PVOID)NdisMDeregisterIoPortRange;
    if (sysNameEqual(name, "NdisMMapIoSpace")) return (PVOID)NdisMMapIoSpace;
    if (sysNameEqual(name, "NdisMSetAttributesEx")) return (PVOID)sysEarlyAttributes;
    return NULL;
}

static VOID sysHwTrace(const char *what, WKN6_STATUS status)
{
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return;
#ifndef WK6SYS_TEST
    sysHwPrint("wkndis6: %s (%08lx)\n", what, (ULONG)status);
#else
    DbgPrint("wkndis6: %s (%08lx)\n", what, (ULONG)status);
#endif
}
#endif

static const WK6_BENEATH sysBeneath = {
    sysInitializeWrapper, sysRegisterMiniport, sysBindDriver, sysWithdraw, sysReleaseDriver, sysResolveInitialize,
    sysSetAttributes, sysRegisterShutdown, sysDeregisterShutdown, sysIndicateStatus,
    sysStatusComplete, sysQueryComplete, sysSetComplete, sysResetComplete,
    sysReadVersion, NULL, SYS_PACKETS, SYS_PACKETS,
    /* Route C and 2000: native MDLs; the 98 family copies both ways (record 0119,
     * section 4.9). Sends are copied so reset and withdrawal can retire lower packets. */
    SYS_COPY_PACKETS, SYS_COPY_RECEIVES, 1, 0,
    SYS_DESCRIBE_PACKET, sysCancelId, sysAllocateReceive, sysFreeReceive, sysIndicateReceive,
    sysSendComplete, sysOpenConfiguration, sysCloseConfiguration, sysRegisterDevice,
    sysDeregisterDevice, sysRegisterSecureDevice, sysGetWorkDevice,
    0, NULL, /* work items use the adapter FDO or the loader's device; native NDIS resets */
    sysAllocateCoreWork, sysQueueCoreWork, sysFreeWork,
#ifdef WK6_HW_ROUTE_9X
    prepareHardware, busMaster, releaseHardware, /* record 0119, section 4.10 */
    sys9xHwTrace,
#elif defined(WK6_HW_ROUTE_C)
    prepareHardware, busMaster, releaseHardware, /* record 0118 */
    sysHwTrace,
#else
    NULL, NULL, NULL, /* no PCI hardware hooks (record 0112) */
    NULL,             /* failure lines come from the route's own trace */
#endif
#ifdef WKN6_ROUTE_9X
    1,  /* NDIS.VXD calls Query/Set inside its miniport gate: answer from the worker */
#else
    0,
#endif
#ifdef WK6_HW_ROUTE_9X
    hw9xLowClose,   /* record 0129: the hold on shared memory below 1 MB ends */
#else
    NULL,
#endif
#ifdef WK6_PCI_HW
    haltSharedAsync, /* record 0149: queued shared-memory requests at the halt */
    stopInterruptRegistration
#else
    NULL, NULL
#endif
};

static VOID sysFreePools(void)
{
#ifdef WKN6_ROUTE_9X
    if (sysBufferPool) NdisFreeBufferPool(sysBufferPool);
    sysBufferPool = NULL;
#endif
    if (sysPacketPool) NdisFreePacketPool(sysPacketPool);
    sysPacketPool = NULL;
}

#ifdef WK6_9X_DIAG
/* WDK 7.1 ndis.h OID and completion paths can publish at <= DISPATCH_LEVEL.
 * The embedded core holds its lock; the native probe only copies scalars. */
static void sysDiagPublish9x(WK6_ADAPTER *a, ULONG operation)
{
    WK_DIAG_PUBLICATION publication;
    clearBytes(&publication, sizeof(publication));
    publication.Ticket = &a->DiagTicket;
    publication.Row = &a->DiagRow;
    publication.RefreshTick = a->DiagRefresh;
    WkN51NativeProbe(WK51_DIAG_REGISTER + operation, &publication, NULL);
}
#endif

/* The loader supplies a device it keeps alive until all vendor images and
 * their queued work have been withdrawn. Start/stop are loader operations. */
WKN6_STATUS WkN6SysStart(PDEVICE_OBJECT workDevice)
{
    NDIS_STATUS status;
#ifndef WKN6_NDIS50
    ULONG nativeLevel;
#endif
    const WK6_KERNEL *previousKernel = kernel;
    if (sysPacketPool) return WKN6_STATUS_SUCCESS;
#ifdef WKN6_NDIS50
    /* MSVC 6 does not accept nested offsetof comparisons as array bounds. */
    if (!SYS_PACKET_HEAD_MATCH)
        WK6_TRACE_FAIL_RET("WkN6SysStart", "packet-layout", WKN6_STATUS_NOT_SUPPORTED);
    /* The Windows 2000 DDK has no NdisGetVersion. Native registration
     * validates the 5.0 characteristics when a driver registers. */
    NdisAllocatePacketPool(&status, &sysPacketPool, SYS_PACKETS, PROTOCOL_RESERVED_SIZE_IN_PACKET);
#ifdef WKN6_ROUTE_9X
    if (status == NDIS_STATUS_SUCCESS) {
        NdisAllocateBufferPool(&status, &sysBufferPool, SYS_PACKETS);
        if (status != NDIS_STATUS_SUCCESS) sysFreePools();
    }
#endif
#else
    nativeLevel = sysNativeVersion();
    if (nativeLevel < 0x00050001UL || nativeLevel >= 0x00060000UL)
        WK6_TRACE_FAIL_RET("WkN6SysStart", "native-version", WKN6_STATUS_NOT_SUPPORTED);
    NdisAllocatePacketPoolEx(&status, &sysPacketPool, SYS_PACKETS, 0, PROTOCOL_RESERVED_SIZE_IN_PACKET);
#endif
    if (status != NDIS_STATUS_SUCCESS)
        WK6_TRACE_FAIL_RET("WkN6SysStart", "packet-pool", (WKN6_STATUS)status);
#ifdef WKN6_ROUTE_9X
    sys9xPagesStart();
    sys9xLaterStart();
#endif
#ifdef WK6_HW_ROUTE_9X
    /* Record 0119, section 4.10: the native names, once at PASSIVE_LEVEL. */
    if (!Wk6HwBind(sys9xHwLookup))
        sys9xHwPrint("wkndis6: the PCI hardware names did not all bind; PCI adapters are served without hardware\n");
#elif defined(WK6_HW_ROUTE_C)
    /* Record 0118: the native names and the kernel routines a system may
     * lack, and the processor topology, once at PASSIVE_LEVEL. */
    Wk6HwBind(sysHwLookup);
#endif
    if (!Wk6BindNbl(&sysKernel) || !Wk6Bind(&sysBeneath)) {
        /* Both bindings are private to this embedded core. */
        kernel = previousKernel;
        sysFreePools();
        WK6_TRACE_FAIL_RET("WkN6SysStart", "core-bind", WKN6_STATUS_FAILURE);
    }
#ifdef WK6_NATIVE_DIAG
    KeInitializeSpinLock(&sysDiagLock);
#ifdef WKN6_NDIS50
    Wk6DiagBind(WK_DIAG_ROUTE_2000, sysDiagPublish);
#else
    Wk6DiagBind(WK_DIAG_ROUTE_C, sysDiagPublish);
#endif
#elif defined(WK6_9X_DIAG)
    Wk6DiagBind(WK_DIAG_ROUTE_B, sysDiagPublish9x);
#endif
    sysWorkDevice = workDevice;
    KeInitializeEvent(&sysListChanged, NotificationEvent, FALSE);
    WkN6SysReadSetup();
    return WKN6_STATUS_SUCCESS;
}

#ifdef WKN6_ROUTE_9X
static int sys9xReserveRelease(void);
#endif

int WkN6SysStop(void)
{
    SYS_DRIVER *s;
    ULONG pass;
    KIRQL irql;
    int action;
    Wk6Lock(&irql);
    pass = ++sysStopPass;
    Wk6Unlock(irql);
    for (;;) {
        /* Each deferred withdrawal at most once per stop, picked under the
         * lock, never one a finalizer owns. */
        action = 0;
        Wk6Lock(&irql);
        for (s = sysDrivers; s; s = s->Next) {
            if (s->StopPass == pass || s->Finalizing || !s->DeferredWithdraw) continue;
            s->StopPass = pass;
            action = 1;
            break;
        }
        Wk6Unlock(irql);
        if (!action) break;
        if (sysDeleteControls(s) && !sysFilterDevicesRemain(s)) {
            if (!s->NativeStopped) sysFinishWithdraw(s);
#ifdef WK6_NATIVE_DIAG
            if (sysDiagDevicesRemain(s->Object)) continue;
#endif
            sysCompleteWithdraw(s, &s->Vendor, NULL);
            ObDereferenceObject(s->Object);
            ExFreePool(s);
        }
    }
    /* The core may still be draining references after the route
     * restores its entries and unlinks. */
    Wk6Lock(&irql);
    action = sysDrivers == NULL && drivers == NULL && !sysKeepImages;
    Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
    if (action) action = sys9xLaterStop();
    /* A listener still in flight can need the reserve and the native pools. */
    if (action) action = WkN6Sys9xListenRemoval(NULL, 0);
    if (action) action = sys9xReserveRelease();
    /* Both pools are native NDIS imports. Their frees release no routed pages. */
    if (action) action = sys9xPagesStop();
    else if (sys9xSePages) sys9xDrainPages();
    if (action) {
        WkN6Sys9xZeroReport();
        sys9xLiveStop();
        sys9xHoldStop();
    }
#endif
    if (action) {
        Wk6FreeInterfaces();
        sysFreePools();
        sysWorkDevice = NULL;
    }
    return action;
}

VOID WkN6SysSetRetiredEntries(PDRIVER_DISPATCH const *dispatch, PDRIVER_ADD_DEVICE addDevice)
{
    KIRQL irql;
    unsigned i;
    Wk6Lock(&irql);
    sysRetiredSet = dispatch != NULL;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) sysRetiredDispatch[i] = dispatch ? dispatch[i] : NULL;
    sysRetiredAdd = addDevice;
    if (!dispatch) {
        sysOrphanObject = sysStagedObject = NULL;
        sysOrphanUnload = sysStagedUnload = NULL;
    }
    Wk6Unlock(irql);
}

VOID WkN6SysDriverEntryComplete(PDRIVER_OBJECT object, NTSTATUS status)
{
    SYS_DRIVER *s;
    unsigned i;
    KIRQL irql;
    if (!NT_SUCCESS(status)) {
        Wk6DriverEntryFailed(object);
        Wk6Lock(&irql);
        s = sysFindDriver(object, NULL);
        if (s && s->DeferredWithdraw)
            for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = sysDispatch;
        Wk6Unlock(irql);
        return;
    }
    Wk6Lock(&irql);
    s = sysFindDriver(object, NULL);
    if (!s || !s->Registered || s->Closing) {
        Wk6Unlock(irql);
        return;
    }
    s->EntryDone = 1;
    /* KMDF may install its entries after the NDIS registration call. */
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
#ifdef WKN6_ROUTE_9X
        /* A slot NDIS.VXD left unset at its registration and set by the end
         * of the entry is NDIS.VXD's: a KMDF miniport sets none (record 0119,
         * section 4.4). */
        if (object->MajorFunction[i] != sysDispatch && s->Native.Dispatch[i] == s->Vendor.Dispatch[i] &&
            object->MajorFunction[i] != s->Vendor.Dispatch[i]) {
            s->Native.Dispatch[i] = object->MajorFunction[i];
            WkN6Sys9xTrace("WKN6R: native entry set after the registration, major=", i);
        } else
#endif
        if (object->MajorFunction[i] != sysDispatch) s->Vendor.Dispatch[i] = object->MajorFunction[i];
        object->MajorFunction[i] = sysDispatch;
    }
#ifdef WKN6_ROUTE_9X
    if (s->Native.AddDevice) {
        if (object->DriverExtension->AddDevice != sysAddDevice)
            s->Vendor.AddDevice = object->DriverExtension->AddDevice;
        object->DriverExtension->AddDevice = sysAddDevice;
    }
#else
    if (object->DriverExtension->AddDevice != sysAddDevice)
        s->Vendor.AddDevice = object->DriverExtension->AddDevice;
    object->DriverExtension->AddDevice = sysAddDevice;
#endif
    if (object->DriverUnload != sysUnload) s->Vendor.Unload = object->DriverUnload;
    object->DriverUnload = sysUnload;
    Wk6Unlock(irql);
}

static int sysSameKeyword(PUNICODE_STRING name, const WCHAR *keyword, unsigned chars)
{
    unsigned i;
    WCHAR ch, expected;
    if (!name || !name->Buffer || name->Length != chars * sizeof(WCHAR)) return 0;
    for (i = 0; i < chars; ++i) {
        ch = name->Buffer[i];
        expected = keyword[i];
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (expected >= 'A' && expected <= 'Z') expected += 'a' - 'A';
        if (ch != expected) return 0;
    }
    return 1;
}

/* NDIS's predefined keywords (NdisReadConfiguration): NdisVersion in the
 * same major/minor encoding as the API, at the level the layer reports;
 * ProcessorType and Environment as NDIS 5 answers them (ndis.h's
 * NDIS_PROCESSOR_TYPE and NDIS_ENVIRONMENT_TYPE), so that a late
 * configuration answers them as NDIS's handle did.
 * RegROAMSensitiveLevel: 127 (the INF's maximum, the image's default) turns
 * off the Realtek image's RSSI roam scan (record 0143). Only Realtek Wi-Fi
 * INFs carry it. */
static PNDIS_CONFIGURATION_PARAMETER sysPredefinedParameter(PUNICODE_STRING name, NDIS_PARAMETER_TYPE type)
{
    static const WCHAR version[] = L"NdisVersion", processor[] = L"ProcessorType", environment[] = L"Environment";
    static const WCHAR roam[] = L"RegROAMSensitiveLevel";
    static const NDIS_CONFIGURATION_PARAMETER parameters[][2] = {
        { { NdisParameterInteger, { 0x00060000UL } }, { NdisParameterHexInteger, { 0x00060000UL } } },
        { { NdisParameterInteger, { 0x00060001UL } }, { NdisParameterHexInteger, { 0x00060001UL } } },
        { { NdisParameterInteger, { 0x00060014UL } }, { NdisParameterHexInteger, { 0x00060014UL } } },
#if defined(_WIN64)
        { { NdisParameterInteger, { 4 } }, { NdisParameterHexInteger, { 4 } } },     /* NdisProcessorAmd64 */
#else
        { { NdisParameterInteger, { 0 } }, { NdisParameterHexInteger, { 0 } } },     /* NdisProcessorX86 */
#endif
        { { NdisParameterInteger, { 1 } }, { NdisParameterHexInteger, { 1 } } },     /* NdisEnvironmentWindowsNt */
        { { NdisParameterInteger, { 127 } }, { NdisParameterHexInteger, { 127 } } }, /* Disable RSSI roaming */
    };
    unsigned i, level;
    if (type != NdisParameterInteger && type != NdisParameterHexInteger) return NULL;
    if (sysSameKeyword(name, version, sizeof(version) / sizeof(WCHAR) - 1)) {
        level = sysReadVersion();
        i = level == WKN6_LEVEL_620 ? 2 : level == WKN6_LEVEL_61;
    } else if (sysSameKeyword(name, processor, sizeof(processor) / sizeof(WCHAR) - 1)) i = 3;
    else if (sysSameKeyword(name, environment, sizeof(environment) / sizeof(WCHAR) - 1)) i = 4;
    else if (sysSameKeyword(name, roam, sizeof(roam) / sizeof(WCHAR) - 1)) i = 5;
    else return NULL;
    return (PNDIS_CONFIGURATION_PARAMETER)&parameters[i][type == NdisParameterHexInteger];
}

#ifdef WKN6_TRACE
/* The trace build names the keyword or subkey (printable ASCII, 63 at most). */
static VOID sysTraceName(const char *label, const UNICODE_STRING *name)
{
    char text[64];
    unsigned i, count = name && name->Buffer ? name->Length / sizeof(WCHAR) : 0;
    if (count > sizeof(text) - 1) count = sizeof(text) - 1;
    for (i = 0; i < count; ++i)
        text[i] = name->Buffer[i] >= 32 && name->Buffer[i] <= 126 ? (char)name->Buffer[i] : '?';
    text[count] = 0;
    WkN6SysTrace(label);
    WkN6SysTrace(text);
    WkN6SysTrace("\n");
}
#endif
#if defined(WKN6_TRACE) && !defined(WK6_INIT_TRACE)
#define SYS_TRACE_NAME(label, name) sysTraceName(label, name)
#else
#define SYS_TRACE_NAME(label, name) ((void)0)
#endif

#ifdef WK6_INIT_TRACE
/* The init trace names each keyword the image reads once per outcome
 * (names only, never values): a case-blind hash of the name and the
 * outcome, kept in a fixed table; past it one line says names were left
 * out. */
#define SYS_CONFIG_SEEN 512
static ULONG sysConfigSeen[SYS_CONFIG_SEEN];
static unsigned sysConfigSeenCount;
static int sysConfigDropped;

static VOID sysTraceConfigRead(const UNICODE_STRING *keyword, int ok)
{
    ULONG hash = 2166136261UL;
    unsigned i, count = keyword && keyword->Buffer ? keyword->Length / sizeof(WCHAR) : 0;
    int fresh = 1, dropped = 0;
    KIRQL irql;

    for (i = 0; i < count; ++i) {
        WCHAR ch = keyword->Buffer[i];
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
        hash = (hash ^ ch) * 16777619UL;
    }
    hash = (hash << 1) | (ok ? 1 : 0);
    Wk6Lock(&irql);
    for (i = 0; i < sysConfigSeenCount && fresh; ++i)
        if (sysConfigSeen[i] == hash) fresh = 0;
    if (fresh) {
        if (sysConfigSeenCount < SYS_CONFIG_SEEN) sysConfigSeen[sysConfigSeenCount++] = hash;
        else {
            fresh = 0;
            dropped = !sysConfigDropped;
            sysConfigDropped = 1;
        }
    }
    Wk6Unlock(irql);
    if (fresh) sysTraceName(ok ? "WKN6T: config read ok keyword=" : "WKN6T: config read failed keyword=", keyword);
    else if (dropped) WkN6SysTrace("WKN6T: config read names left out\n");
}
#endif
/* The registry side of a late configuration. A value is read and written
 * as NDIS 5 keeps a keyword: an integer as REG_SZ text (decimal, or hex for
 * NdisParameterHexInteger) or REG_DWORD on reading (an integer whatever
 * type was asked, as NDIS 5 gives it), a string as REG_SZ, a multi-string
 * as REG_MULTI_SZ, binary data as REG_BINARY. The callers hold the
 * configuration's mutex and run at PASSIVE_LEVEL. */
#define SYS_VALUE_LIMIT 0x10000UL

static int sysParseInteger(const WCHAR *text, ULONG chars, int hex, ULONG *value)
{
    ULONG i = 0, v = 0, digit;
    int any = 0, negative = 0;
    while (i < chars && (text[i] == ' ' || text[i] == '\t')) ++i;
    if (!hex && i < chars && (text[i] == '-' || text[i] == '+')) negative = text[i++] == '-';
    if (hex && i + 1 < chars && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X')) i += 2;
    for (; i < chars; ++i) {
        WCHAR ch = text[i];
        if (ch >= '0' && ch <= '9') digit = (ULONG)(ch - '0');
        else if (hex && ch >= 'a' && ch <= 'f') digit = (ULONG)(ch - 'a' + 10);
        else if (hex && ch >= 'A' && ch <= 'F') digit = (ULONG)(ch - 'A' + 10);
        else break;
        v = v * (hex ? 16UL : 10UL) + digit;
        any = 1;
    }
    if (!any) return 0;
    *value = negative ? 0UL - v : v;
    return 1;
}

/* text holds at least 11 characters; returns the digits written, the
 * terminating NUL after them */
static ULONG sysFormatInteger(ULONG value, int hex, WCHAR *text)
{
    WCHAR digits[10];
    ULONG n = 0, i, base = hex ? 16UL : 10UL, d;
    do {
        d = value % base;
        digits[n++] = (WCHAR)(d < 10 ? '0' + d : 'A' + d - 10);
        value /= base;
    } while (value);
    for (i = 0; i < n; ++i) text[i] = digits[n - 1 - i];
    text[n] = 0;
    return n;
}

/* A parameter of the given type with room for bytes of data after it,
 * linked into list; NULL with no memory. */
static SYS_PARAMETER *sysNewParameter(SYS_PARAMETER **list, NDIS_PARAMETER_TYPE type, ULONG bytes)
{
    SYS_PARAMETER *p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p) + bytes, SYS_TAG);
    if (p) {
        clearBytes(p, sizeof(*p) + bytes);
        p->Value.ParameterType = type;
        p->Next = *list;
        *list = p;
    }
    return p;
}

/* A string parameter over chars characters of text, ending in terminators
 * NULs (one for a string, two for a multi-string). */
static SYS_PARAMETER *sysStringParameter(SYS_PARAMETER **list, NDIS_PARAMETER_TYPE type, const WCHAR *text,
    ULONG chars, ULONG terminators)
{
    SYS_PARAMETER *p;
    if ((chars + terminators) * sizeof(WCHAR) > 0xfffeUL) return NULL;
    p = sysNewParameter(list, type, (chars + terminators) * sizeof(WCHAR));
    if (!p) return NULL;
    p->Value.ParameterData.StringData.Buffer = (PWSTR)(p + 1);
    p->Value.ParameterData.StringData.Length = (USHORT)(chars * sizeof(WCHAR));
    p->Value.ParameterData.StringData.MaximumLength = (USHORT)((chars + terminators) * sizeof(WCHAR));
    if (chars) copyBytes(p + 1, text, chars * sizeof(WCHAR));
    return p;
}

/* A multi-string parameter over chars characters as stored: without its
 * trailing NULs, then the empty string that ends the list, so it always
 * ends in two NULs, which Length counts. */
static SYS_PARAMETER *sysMultiParameter(SYS_PARAMETER **list, const WCHAR *text, ULONG chars)
{
    SYS_PARAMETER *p;
    while (chars && !text[chars - 1]) --chars;
    p = sysStringParameter(list, NdisParameterMultiString, text, chars, 2);
    if (p) p->Value.ParameterData.StringData.Length = (USHORT)((chars + 2) * sizeof(WCHAR));
    return p;
}

/* What NDIS's handle gave, copied into list, so that it outlives NDIS's
 * handle as long as the upper open that read it. */
static NDIS_STATUS sysCopyParameter(SYS_PARAMETER **list, PNDIS_CONFIGURATION_PARAMETER *out)
{
    const NDIS_CONFIGURATION_PARAMETER *from = *out;
    SYS_PARAMETER *p;
    ULONG bytes;
    *out = NULL;
    if (!from) return SYS_NDIS_FAILURE;
    switch (from->ParameterType) {
    case NdisParameterString:
        bytes = from->ParameterData.StringData.Length & ~1UL;
        if (bytes && !from->ParameterData.StringData.Buffer) return SYS_NDIS_FAILURE;
        p = sysStringParameter(list, NdisParameterString, from->ParameterData.StringData.Buffer,
            bytes / sizeof(WCHAR), 1);
        break;
    case NdisParameterMultiString:
        bytes = from->ParameterData.StringData.Length & ~1UL;
        if (bytes && !from->ParameterData.StringData.Buffer) return SYS_NDIS_FAILURE;
        p = sysMultiParameter(list, from->ParameterData.StringData.Buffer, bytes / sizeof(WCHAR));
        break;
    case NdisParameterBinary:
        bytes = from->ParameterData.BinaryData.Length;
        if (bytes && !from->ParameterData.BinaryData.Buffer) return SYS_NDIS_FAILURE;
        p = sysNewParameter(list, NdisParameterBinary, bytes);
        if (p) {
            p->Value.ParameterData.BinaryData.Length = (USHORT)bytes;
            p->Value.ParameterData.BinaryData.Buffer = p + 1;
            if (bytes) copyBytes(p + 1, from->ParameterData.BinaryData.Buffer, bytes);
        }
        break;
    default:
        p = sysNewParameter(list, from->ParameterType, 0);
        if (p) p->Value.ParameterData.IntegerData = from->ParameterData.IntegerData;
        break;
    }
    if (!p) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
    *out = &p->Value;
    return NDIS_STATUS_SUCCESS;
}

#ifdef WKN6_ROUTE_9X
static ULONG sysDecodeDword(const UCHAR *bytes)
{
    return (ULONG)bytes[0] | ((ULONG)bytes[1] << 8) | ((ULONG)bytes[2] << 16) | ((ULONG)bytes[3] << 24);
}

static int sysReadKeyDword(HANDLE key, PUNICODE_STRING keyword, ULONG *value)
{
    union {
        KEY_VALUE_PARTIAL_INFORMATION Info;
        UCHAR Bytes[offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + 4];
    } result;
    ULONG returned = 0;

    if (!key || !keyword ||
        !NT_SUCCESS(ZwQueryValueKey(key, keyword, KeyValuePartialInformation,
            &result, sizeof(result.Bytes), &returned)) ||
        returned != sizeof(result.Bytes) || result.Info.Type != REG_BINARY || result.Info.DataLength != 4)
        return 0;
    *value = sysDecodeDword(result.Bytes + offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data));
    return 1;
}

/* Called under the adapter configuration's mutex. */
static SYS_NATIVE_STRING **sysNativeStringSlot(SYS_CONFIGURATION *target, PUNICODE_STRING keyword)
{
    SYS_NATIVE_STRING **slot;
    if (!target->Adapter || !keyword || !keyword->Buffer || keyword->Length % sizeof(WCHAR)) return NULL;
    slot = &target->NativeStrings;
    while (*slot && !sysSameKeyword(keyword, (*slot)->Keyword, (*slot)->KeywordChars))
        slot = &(*slot)->Next;
    return slot;
}

static SYS_NATIVE_STRING *sysNewNativeString(PUNICODE_STRING keyword)
{
    SYS_NATIVE_STRING *entry = ExAllocatePoolWithTag(NonPagedPool,
        sizeof(*entry) + keyword->Length, SYS_TAG);
    if (!entry) return NULL;
    clearBytes(entry, sizeof(*entry));
    entry->KeywordChars = keyword->Length / sizeof(WCHAR);
    entry->Keyword = (WCHAR *)(entry + 1);
    copyBytes(entry->Keyword, keyword->Buffer, keyword->Length);
    return entry;
}

static VOID sysCacheNativeString(SYS_NATIVE_STRING *entry, const UNICODE_STRING *text)
{
    ULONG bytes = text->Length & ~1UL;
    entry->Chars = bytes / sizeof(WCHAR);
    if (!bytes) return;
    if (text->Buffer) entry->Text = ExAllocatePoolWithTag(NonPagedPool, bytes, SYS_TAG);
    if (entry->Text) {
        copyBytes(entry->Text, text->Buffer, bytes);
    } else {
        /* The native buffer has already been converted. Keep the keyword. */
        entry->Failed = 1;
        WkN6Sys9xTrace("WKN6R: native string cache refused chars=", entry->Chars);
    }
}

static ULONG sysNativeStringInteger(const SYS_NATIVE_STRING *entry, int hex)
{
    ULONG i, value = 0, base = hex ? 16UL : 10UL;

    for (i = 0; i < entry->Chars; ++i) {
        WCHAR ch = entry->Text[i];
        ULONG digit;
        if (ch >= '0' && ch <= '9') digit = (ULONG)(ch - '0');
        else if (hex && ch >= 'a' && ch <= 'f') digit = (ULONG)(ch - 'a' + 10);
        else if (hex && ch >= 'A' && ch <= 'F') digit = (ULONG)(ch - 'A' + 10);
        else break;
        value = value * base + digit;
    }
    return value;
}
#endif

static NDIS_STATUS sysReadNativeConfiguration(SYS_CONFIGURATION *target, SYS_PARAMETER **list,
    PNDIS_CONFIGURATION_PARAMETER *out, PUNICODE_STRING keyword, NDIS_PARAMETER_TYPE type)
{
    NDIS_STATUS status;
#ifdef WKN6_ROUTE_9X
    if (type == NdisParameterString) {
        SYS_NATIVE_STRING **slot = sysNativeStringSlot(target, keyword);
        if (slot) {
            SYS_NATIVE_STRING *entry = *slot;
            PNDIS_CONFIGURATION_PARAMETER native;
            if (entry) {
                SYS_PARAMETER *p;
                if (entry->Failed) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
                p = sysStringParameter(list, type, entry->Text, entry->Chars, 1);
                if (!p) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
                *out = &p->Value;
                WkN6Sys9xTrace("WKN6R: native string reread served chars=", entry->Chars);
                return NDIS_STATUS_SUCCESS;
            }

            /* NDIS.VXD converts its cached text in place. Reserve the
             * keyword before the read so we can always prevent a reread. */
            entry = sysNewNativeString(keyword);
            if (!entry) {
                WkN6Sys9xTrace("WKN6R: native string cache refused chars=", keyword->Length / sizeof(WCHAR));
                return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
            }
            NdisReadConfiguration(&status, out, target->Native, keyword, type);
            native = *out;
            if (status == NDIS_STATUS_SUCCESS && native && native->ParameterType == NdisParameterString) {
                sysCacheNativeString(entry, &native->ParameterData.StringData);
                *slot = entry;
            } else {
                sysFreeNativeString(entry);
            }
            if (status == NDIS_STATUS_SUCCESS) status = sysCopyParameter(list, out);
            return status;
        }
    }
    if (type == NdisParameterInteger || type == NdisParameterHexInteger) {
        ULONG value;
        int found = sysReadKeyDword(target->Key, keyword, &value);
        if (!found) {
            SYS_NATIVE_STRING **slot = sysNativeStringSlot(target, keyword);
            if (slot && *slot) {
                if ((*slot)->Failed) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
                value = sysNativeStringInteger(*slot, type == NdisParameterHexInteger);
                found = 1;
            }
        }
        if (!found) {
            PNDIS_CONFIGURATION_PARAMETER binary = NULL;
            /* NDIS.VXD retags a binary answer for an integer request, exposing
             * its length in the union. If the key gave no match, ask NDIS for
             * the bytes first (record 0119). The native handle owns
             * the reply until NdisCloseConfiguration. */
            NdisReadConfiguration(&status, &binary, target->Native, keyword, NdisParameterBinary);
            if (status == NDIS_STATUS_SUCCESS && binary && binary->ParameterType == NdisParameterBinary &&
                binary->ParameterData.BinaryData.Length == 4 && binary->ParameterData.BinaryData.Buffer) {
                value = sysDecodeDword(binary->ParameterData.BinaryData.Buffer);
                found = 1;
            }
        }
        if (found) {
            SYS_PARAMETER *p = sysNewParameter(list, type, 0);
            if (!p) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
            p->Value.ParameterData.IntegerData = value;
            *out = &p->Value;
            return NDIS_STATUS_SUCCESS;
        }
    }
#endif
    NdisReadConfiguration(&status, out, target->Native, keyword, type);
    if (status == NDIS_STATUS_SUCCESS) status = sysCopyParameter(list, out);
    return status;
}

static NDIS_STATUS sysLateRead(HANDLE key, SYS_PARAMETER **list, PNDIS_CONFIGURATION_PARAMETER *out,
    PUNICODE_STRING keyword, NDIS_PARAMETER_TYPE type)
{
    KEY_VALUE_PARTIAL_INFORMATION head, *info;
    ULONG returned = 0, data, chars, value;
    NTSTATUS st;
    SYS_PARAMETER *p = NULL;
    WCHAR *text;
    if (!key || !keyword) return SYS_NDIS_FAILURE;
    st = ZwQueryValueKey(key, keyword, KeyValuePartialInformation, &head, sizeof(head), &returned);
    if (!NT_SUCCESS(st) && st != STATUS_BUFFER_OVERFLOW && st != STATUS_BUFFER_TOO_SMALL) return SYS_NDIS_FAILURE;
    if (returned < offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) || returned > SYS_VALUE_LIMIT)
        return SYS_NDIS_FAILURE;
    info = ExAllocatePoolWithTag(NonPagedPool, returned, SYS_TAG);
    if (!info) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
    data = returned;
    st = ZwQueryValueKey(key, keyword, KeyValuePartialInformation, info, data, &returned);
    /* a value that grew between the two queries fails here */
    if (!NT_SUCCESS(st) || returned < offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) || returned > data ||
        info->DataLength > returned - offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data)) {
        ExFreePool(info);
        return SYS_NDIS_FAILURE;
    }
    data = info->DataLength;
    text = (WCHAR *)info->Data;
    chars = data / sizeof(WCHAR);
    switch (info->Type) {
    case REG_DWORD:
        if (data != sizeof(ULONG)) break;
        p = sysNewParameter(list, type == NdisParameterHexInteger ? NdisParameterHexInteger : NdisParameterInteger, 0);
        if (p) copyBytes(&p->Value.ParameterData.IntegerData, info->Data, sizeof(ULONG));
        break;
    case REG_SZ:
    case REG_EXPAND_SZ:
        while (chars && !text[chars - 1]) --chars;
        if (type == NdisParameterInteger || type == NdisParameterHexInteger) {
            if (!sysParseInteger(text, chars, type == NdisParameterHexInteger, &value)) break;
            p = sysNewParameter(list, type, 0);
            if (p) p->Value.ParameterData.IntegerData = value;
            break;
        }
        p = sysStringParameter(list, NdisParameterString, text, chars, 1);
        break;
    case REG_MULTI_SZ:
        p = sysMultiParameter(list, text, chars);
        break;
    case REG_BINARY:
#ifdef WKN6_ROUTE_9X
        if (data == 4 && (type == NdisParameterInteger || type == NdisParameterHexInteger)) {
            p = sysNewParameter(list, type, 0);
            if (!p) {
                ExFreePool(info);
                return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
            }
            p->Value.ParameterData.IntegerData = sysDecodeDword(info->Data);
            break;
        }
#endif
        if (data > 0xffffUL) break;
        p = sysNewParameter(list, NdisParameterBinary, data);
        if (!p) break;
        p->Value.ParameterData.BinaryData.Length = (USHORT)data;
        p->Value.ParameterData.BinaryData.Buffer = p + 1;
        copyBytes(p + 1, info->Data, data);
        break;
    default:
        break;
    }
    ExFreePool(info);
    if (!p) return SYS_NDIS_FAILURE;
    *out = &p->Value;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS sysLateWrite(HANDLE key, PUNICODE_STRING keyword, PNDIS_CONFIGURATION_PARAMETER v)
{
    WCHAR number[12];
    PVOID data;
    PWSTR copy = NULL;
    ULONG bytes, kind;
    NTSTATUS st;
    if (!key || !keyword || !v) return SYS_NDIS_FAILURE;
    switch (v->ParameterType) {
    case NdisParameterInteger:
    case NdisParameterHexInteger:
        bytes = (sysFormatInteger(v->ParameterData.IntegerData, v->ParameterType == NdisParameterHexInteger,
            number) + 1) * sizeof(WCHAR);
        data = number;
        kind = REG_SZ;
        break;
    case NdisParameterString:
        bytes = v->ParameterData.StringData.Length & ~1UL;
        if (bytes && !v->ParameterData.StringData.Buffer) return SYS_NDIS_FAILURE;
        copy = ExAllocatePoolWithTag(NonPagedPool, bytes + sizeof(WCHAR), SYS_TAG);
        if (!copy) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
        if (bytes) copyBytes(copy, v->ParameterData.StringData.Buffer, bytes);
        copy[bytes / sizeof(WCHAR)] = 0;
        data = copy;
        bytes += sizeof(WCHAR);
        kind = REG_SZ;
        break;
    case NdisParameterMultiString:
        bytes = v->ParameterData.StringData.Length & ~1UL;
        data = v->ParameterData.StringData.Buffer;
        kind = REG_MULTI_SZ;
        break;
    case NdisParameterBinary:
        bytes = v->ParameterData.BinaryData.Length;
        data = v->ParameterData.BinaryData.Buffer;
        kind = REG_BINARY;
        break;
    default:
        return SYS_NDIS_FAILURE;
    }
    if (bytes && !data) return SYS_NDIS_FAILURE;
    st = ZwSetValueKey(key, keyword, 0, kind, data, bytes);
    if (copy) ExFreePool(copy);
    return NT_SUCCESS(st) ? NDIS_STATUS_SUCCESS : SYS_NDIS_FAILURE;
}

/* A late subkey of key, by name or (name NULL) by index. By index the
 * name goes into the caller's string when it gives a buffer (failing when
 * the buffer is too short, its Length then the bytes needed), otherwise
 * into a buffer the subkey keeps until it is closed. */
static NDIS_STATUS sysLateOpenKey(HANDLE parent, PUNICODE_STRING name, ULONG index,
    PUNICODE_STRING found, SYS_CONFIGURATION **child)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING keyName;
    HANDLE key;
    PKEY_BASIC_INFORMATION info = NULL;
    PWSTR owned = NULL;
    ULONG returned = 0, size;
    NTSTATUS st;
    *child = NULL;
    if (!parent) return SYS_NDIS_FAILURE;
    if (!name) {
        if (!found) return SYS_NDIS_FAILURE;
        st = ZwEnumerateKey(parent, index, KeyBasicInformation, NULL, 0, &returned);
        if (st != STATUS_BUFFER_OVERFLOW && st != STATUS_BUFFER_TOO_SMALL) return SYS_NDIS_FAILURE;
        if (returned < offsetof(KEY_BASIC_INFORMATION, Name) || returned > SYS_VALUE_LIMIT) return SYS_NDIS_FAILURE;
        info = ExAllocatePoolWithTag(NonPagedPool, returned, SYS_TAG);
        if (!info) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
        size = returned;
        st = ZwEnumerateKey(parent, index, KeyBasicInformation, info, size, &returned);
        if (!NT_SUCCESS(st) || returned < offsetof(KEY_BASIC_INFORMATION, Name) || returned > size ||
            info->NameLength > returned - offsetof(KEY_BASIC_INFORMATION, Name) || info->NameLength > 0xfffcUL) {
            ExFreePool(info);
            return SYS_NDIS_FAILURE;
        }
        if (found->Buffer && found->MaximumLength) {
            if (found->MaximumLength < info->NameLength + sizeof(WCHAR)) {
                found->Length = (USHORT)(info->NameLength + sizeof(WCHAR));   /* the bytes needed */
                ExFreePool(info);
                return (NDIS_STATUS)WKN6_STATUS_BUFFER_TOO_SHORT;
            }
            keyName.Buffer = found->Buffer;
        } else {
            owned = ExAllocatePoolWithTag(NonPagedPool, info->NameLength + sizeof(WCHAR), SYS_TAG);
            if (!owned) {
                ExFreePool(info);
                return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
            }
            keyName.Buffer = owned;
        }
        copyBytes(keyName.Buffer, info->Name, info->NameLength);
        keyName.Buffer[info->NameLength / sizeof(WCHAR)] = 0;
        keyName.Length = (USHORT)info->NameLength;
        keyName.MaximumLength = (USHORT)(owned ? info->NameLength + sizeof(WCHAR) : found->MaximumLength);
        ExFreePool(info);
        name = &keyName;
    }
    InitializeObjectAttributes(&attributes, name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, parent, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, SYS_KEY_ACCESS, &attributes))) {
        if (owned) ExFreePool(owned);
        return SYS_NDIS_FAILURE;
    }
    *child = sysLateConfiguration(key);
    if (!*child) {
        if (owned) ExFreePool(owned);
        return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
    }
    if (name == &keyName) {
        (*child)->Name = owned;
        *found = keyName;
    }
    return NDIS_STATUS_SUCCESS;
}

/* NDIS 5's configuration calls and the registry's run at PASSIVE_LEVEL, and
 * the configuration's mutex is waited on: above it a read, write or subkey
 * open fails. */
static WK6_CONFIGURATION *sysReferenceConfiguration(PVOID handle)
{
    return KeGetCurrentIrql() == PASSIVE_LEVEL ? Wk6ReferenceConfiguration(handle) : NULL;
}

/* The configuration that holds NDIS's handle or the key: an upper open of
 * an adapter works on the adapter's, under its mutex; what it reads is its
 * own. */
#define SYS_TARGET(c) ((c)->Root ? (c)->Root : (c))

#ifdef WK6_INIT_TRACE
#define SYS_SERVICE_ENTER(name) WK6_INIT_ENTER(name)
#define SYS_SERVICE_RESULT(name, status) WK6_INIT_RESULT(name, status)
#else
#define SYS_SERVICE_ENTER(name) WK6_TRACE_CALL(name)
#define SYS_SERVICE_RESULT(name, status) WK6_TRACE_STATUS("ret " name, status)
#endif

static VOID __stdcall sysReadConfiguration(PNDIS_STATUS status, PNDIS_CONFIGURATION_PARAMETER *parameter,
    PVOID handle, PUNICODE_STRING keyword, NDIS_PARAMETER_TYPE type)
{
    WK6_CONFIGURATION *config;
    PNDIS_CONFIGURATION_PARAMETER value = NULL;
#ifndef WK6_INIT_TRACE
    SYS_SERVICE_ENTER("NdisReadConfiguration");
#endif
    SYS_TRACE_NAME("WKN6T: keyword ", keyword);
    config = sysReferenceConfiguration(handle);
    /* *parameter only on success: Windows leaves it as it was on a failure
     * (wkndis.c's NdisReadConfiguration says why it matters). */
    *status = SYS_NDIS_FAILURE;
    if (config) {
        SYS_CONFIGURATION *lower = config->Lower, *target = SYS_TARGET(lower);
        value = sysPredefinedParameter(keyword, type);
        if (value) {
            /* A copy the configuration owns, as NDIS gives each read its own:
             * a caller that writes through the parameter it was given changes
             * no shared or read-only answer. */
            KeWaitForSingleObject(&target->Mutex, Executive, KernelMode, FALSE, NULL);
            *status = sysCopyParameter(&lower->Parameters, &value);
            KeReleaseMutex(&target->Mutex, FALSE);
        } else {
            KeWaitForSingleObject(&target->Mutex, Executive, KernelMode, FALSE, NULL);
            if (target->Native)
                *status = sysReadNativeConfiguration(target, &lower->Parameters, &value, keyword, type);
            else if (target->Late)
                *status = sysLateRead(target->Key, &lower->Parameters, &value, keyword, type);
            KeReleaseMutex(&target->Mutex, FALSE);
        }
        if (*status == NDIS_STATUS_SUCCESS && value) *parameter = value;
        else if (*status == NDIS_STATUS_SUCCESS) *status = SYS_NDIS_FAILURE;
        Wk6ReleaseConfiguration(config);
    }
#ifdef WK6_INIT_TRACE
    sysTraceConfigRead(keyword, *status == NDIS_STATUS_SUCCESS);
#else
    SYS_SERVICE_RESULT("NdisReadConfiguration", *status);
#endif
}

static VOID __stdcall sysWriteConfiguration(PNDIS_STATUS status, PVOID handle,
    PUNICODE_STRING keyword, PNDIS_CONFIGURATION_PARAMETER parameter)
{
    WK6_CONFIGURATION *config;
    SYS_SERVICE_ENTER("NdisWriteConfiguration");
    config = sysReferenceConfiguration(handle);
    *status = SYS_NDIS_FAILURE;
    if (config) {
        SYS_CONFIGURATION *target = SYS_TARGET((SYS_CONFIGURATION *)config->Lower);
        KeWaitForSingleObject(&target->Mutex, Executive, KernelMode, FALSE, NULL);
        if (target->Native) {
            NdisWriteConfiguration(status, target->Native, keyword, parameter);
#ifdef WKN6_ROUTE_9X
            if (*status == NDIS_STATUS_SUCCESS) {
                SYS_NATIVE_STRING **slot = sysNativeStringSlot(target, keyword);
                if (slot && *slot) {
                    SYS_NATIVE_STRING *entry = *slot;
                    *slot = entry->Next;
                    sysFreeNativeString(entry);
                }
            }
#endif
        } else if (target->Late) *status = sysLateWrite(target->Key, keyword, parameter);
        KeReleaseMutex(&target->Mutex, FALSE);
        Wk6ReleaseConfiguration(config);
    }
    SYS_SERVICE_RESULT("NdisWriteConfiguration", *status);
}

/* NDIS 5 reads the network address only through NDIS's handle, while
 * Initialize runs; what it gives is copied as a read parameter is. A late
 * configuration has none to give. */
static VOID __stdcall sysReadNetworkAddress(PNDIS_STATUS status, PVOID *address,
    unsigned *bytes, PVOID handle)
{
    WK6_CONFIGURATION *config;
    SYS_SERVICE_ENTER("NdisReadNetworkAddress");
    config = sysReferenceConfiguration(handle);
    *address = NULL;
    *bytes = 0;
    *status = SYS_NDIS_FAILURE;
    if (config) {
        SYS_CONFIGURATION *lower = config->Lower, *target = SYS_TARGET(lower);
        PVOID native = NULL;
        unsigned length = 0;
        SYS_PARAMETER *p;
        KeWaitForSingleObject(&target->Mutex, Executive, KernelMode, FALSE, NULL);
        if (target->Native) {
            NdisReadNetworkAddress(status, &native, &length, target->Native);
            if (*status == NDIS_STATUS_SUCCESS) {
                p = native && length <= 0xffffU ? sysNewParameter(&lower->Parameters, NdisParameterBinary, length) : NULL;
                if (p) {
                    copyBytes(p + 1, native, length);
                    *address = p + 1;
                    *bytes = length;
                } else *status = native && length <= 0xffffU ? (NDIS_STATUS)WKN6_STATUS_RESOURCES : SYS_NDIS_FAILURE;
            }
        }
        KeReleaseMutex(&target->Mutex, FALSE);
        Wk6ReleaseConfiguration(config);
    }
    SYS_SERVICE_RESULT("NdisReadNetworkAddress", *status);
}

static VOID __stdcall sysOpenKeyByName(PNDIS_STATUS status, PVOID handle,
    PUNICODE_STRING name, PVOID *result)
{
    WK6_CONFIGURATION *config;
    PVOID lower = NULL;
    SYS_SERVICE_ENTER("NdisOpenConfigurationKeyByName");
    SYS_TRACE_NAME("WKN6T: subkey ", name);
    config = sysReferenceConfiguration(handle);
    *result = NULL;
    *status = SYS_NDIS_FAILURE;
    if (config) {
        SYS_CONFIGURATION *parent = SYS_TARGET((SYS_CONFIGURATION *)config->Lower), *child = NULL;
        int late;
        KeWaitForSingleObject(&parent->Mutex, Executive, KernelMode, FALSE, NULL);
        /* an adapter's subkeys open on its driver key from the start, so
         * none rests on NDIS's handle past Initialize */
        late = parent->Late || parent->Adapter;
        if (late) *status = name ? sysLateOpenKey(parent->Key, name, 0, NULL, &child) : SYS_NDIS_FAILURE;
        else NdisOpenConfigurationKeyByName(status, parent->Native, name, &lower);
        KeReleaseMutex(&parent->Mutex, FALSE);
        if (*status == NDIS_STATUS_SUCCESS) {
            if (!late) child = sysAdoptConfiguration(lower);
            *status = child ? (NDIS_STATUS)Wk6AdoptConfiguration(config->Provider, child, result) :
                (NDIS_STATUS)WKN6_STATUS_RESOURCES;
        }
        Wk6ReleaseConfiguration(config);
    }
    SYS_SERVICE_RESULT("NdisOpenConfigurationKeyByName", *status);
}

static VOID __stdcall sysOpenKeyByIndex(PNDIS_STATUS status, PVOID handle,
    ULONG index, PUNICODE_STRING name, PVOID *result)
{
    WK6_CONFIGURATION *config;
    PVOID lower = NULL;
    SYS_SERVICE_ENTER("NdisOpenConfigurationKeyByIndex");
    config = sysReferenceConfiguration(handle);
    *result = NULL;
    *status = SYS_NDIS_FAILURE;
    if (config) {
        SYS_CONFIGURATION *parent = SYS_TARGET((SYS_CONFIGURATION *)config->Lower), *child = NULL;
        int late, owned = 0;
        KeWaitForSingleObject(&parent->Mutex, Executive, KernelMode, FALSE, NULL);
        late = parent->Late || parent->Adapter;
        if (late) {
            owned = name && !(name->Buffer && name->MaximumLength);
            *status = sysLateOpenKey(parent->Key, NULL, index, name, &child);
        } else NdisOpenConfigurationKeyByIndex(status, parent->Native, index, name, &lower);
        KeReleaseMutex(&parent->Mutex, FALSE);
        if (*status == NDIS_STATUS_SUCCESS) {
            if (!late) child = sysAdoptConfiguration(lower);
            *status = child ? (NDIS_STATUS)Wk6AdoptConfiguration(config->Provider, child, result) :
                (NDIS_STATUS)WKN6_STATUS_RESOURCES;
            /* a name the subkey kept went with it */
            if (*status != NDIS_STATUS_SUCCESS && owned) {
                name->Buffer = NULL;
                name->Length = name->MaximumLength = 0;
            }
        }
        Wk6ReleaseConfiguration(config);
    }
    SYS_SERVICE_RESULT("NdisOpenConfigurationKeyByIndex", *status);
}

static VOID __stdcall sysGetDeviceProperty(PVOID handle, PDEVICE_OBJECT *pdo,
    PDEVICE_OBJECT *fdo, PDEVICE_OBJECT *next, PVOID *resources, PVOID *translated)
{
    WK6_ADAPTER *a;
    SYS_SERVICE_ENTER("NdisMGetDeviceProperty");
    a = Wk6ReferenceAdapter(handle);
    if (pdo) *pdo = NULL;
    if (fdo) *fdo = NULL;
    if (next) *next = NULL;
    if (resources) *resources = NULL;
    if (translated) *translated = NULL;
    if (a) {
        if (a->Lower) {
#ifdef SYS_TAP_PROBE
            PDEVICE_OBJECT physical, functional;
            NdisMGetDeviceProperty(a->Lower, &physical, &functional, next,
                (PCM_RESOURCE_LIST *)resources, (PCM_RESOURCE_LIST *)translated);
            if (pdo) *pdo = physical;
            if (fdo) *fdo = functional;
            if (next && *next) *next = sysTapFor(physical, functional, *next);
#else
            NdisMGetDeviceProperty(a->Lower, pdo, fdo, next,
                (PCM_RESOURCE_LIST *)resources, (PCM_RESOURCE_LIST *)translated);
#endif
        }
        else if (pdo) *pdo = a->DeviceKey;
        Wk6ReleaseAdapter(a);
    }
#ifdef WK6_INIT_TRACE
    WK6_TRACE_VALUE("NdisMGetDeviceProperty pdo.fdo.next present=",
        (pdo && *pdo ? 4 : 0) | (fdo && *fdo ? 2 : 0) | (next && *next ? 1 : 0));
    WK6_INIT_RESULT("NdisMGetDeviceProperty", a ? WKN6_STATUS_SUCCESS : WKN6_STATUS_INVALID_DATA);
#endif
}

static NDIS_STATUS __stdcall sysRemoveMiniport(PVOID handle)
{
    WK6_ADAPTER *a;
    NDIS_STATUS status = SYS_NDIS_FAILURE;
    SYS_SERVICE_ENTER("NdisMRemoveMiniport");
    a = Wk6ReferenceAdapter(handle);
    if (a) {
        /* In the Windows 2000 NDIS.SYS exports (RTM to SP4) and the 2000 DDK as well as XP's. */
        if (a->Lower) status = NdisMRemoveMiniport(a->Lower);
        Wk6ReleaseAdapter(a);
    }
    SYS_SERVICE_RESULT("NdisMRemoveMiniport", status);
    return status;
}

static VOID __cdecl sysWriteErrorLogEntry(PVOID handle, ULONG code, ULONG count, ...)
{
    WK6_ADAPTER *a;
    PIO_ERROR_LOG_PACKET entry;
    size_t bytes = offsetof(IO_ERROR_LOG_PACKET, DumpData);
    va_list args;
    unsigned i;
    WK6_TRACE_CALL("NdisWriteErrorLogEntry");
    a = Wk6ReferenceAdapter(handle);
    if (!a) return;
    if (count <= (ERROR_LOG_MAXIMUM_SIZE - bytes) / sizeof(ULONG)) {
        entry = IoAllocateErrorLogEntry(a->Driver->Object, (UCHAR)(bytes + count * sizeof(ULONG)));
        if (entry) {
            clearBytes(entry, bytes);
            entry->ErrorCode = (NTSTATUS)code;
            entry->DumpDataSize = (USHORT)(count * sizeof(ULONG));
            va_start(args, count);
            for (i = 0; i < count; ++i) entry->DumpData[i] = va_arg(args, ULONG);
            va_end(args);
            IoWriteErrorLogEntry(entry);
        }
    }
    Wk6ReleaseAdapter(a);
}

/* Record 0118: NDIS 5 miniport timers for an NDIS 6 image. The native
 * NdisMInitializeTimer would take the lower handle and pick its DPC by the
 * lower miniport's serialization, which the layer sets only after
 * MiniportInitializeEx; a serialized timer DPC defers to a miniport work
 * queue a deserialized miniport never drains. The layer runs the timer on
 * the kernel as a deserialized miniport's runs: the function at
 * DISPATCH_LEVEL with the context (NDIS 5.0 and 5.1 DDK ndis.h,
 * NDIS_MINIPORT_TIMER). */
static VOID sysRunMiniportTimer(PNDIS_MINIPORT_TIMER timer)
{
    InterlockedIncrement(SYS_INTERLOCKED_TARGET(sysTimerCallbacks));
    timer->MiniportTimerFunction(NULL, timer->MiniportTimerContext, NULL, NULL);
    InterlockedDecrement(SYS_INTERLOCKED_TARGET(sysTimerCallbacks));
}

#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.12: the two trailing words of NDIS_MINIPORT_TIMER
 * hold its event-time queue entry. An NDIS_TIMER has no such words. */
#define SYS9X_TIMER_LATER(timer) ((WK6_LATER *)&(timer)->Miniport)
typedef char SYS9X_TIMER_LATER_FITS[
    sizeof(NDIS_MINIPORT_TIMER) == offsetof(NDIS_MINIPORT_TIMER, Miniport) + 2 * sizeof(PVOID) &&
    sizeof(WK6_LATER) == 2 * sizeof(PVOID) ? 1 : -1];

static VOID WK6_API sys9xTimerRunLater(WK6_LATER *later)
{
    sysRunMiniportTimer(CONTAINING_RECORD(later, NDIS_MINIPORT_TIMER, Miniport));
}
#endif

static VOID NTAPI sysMiniportTimerDpc(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    PNDIS_MINIPORT_TIMER timer = context;
    (void)dpc;
    SYS9X_PAGE_WATCH("miniport timer", context);
    (void)first;
    (void)second;
#ifdef WKN6_ROUTE_9X
    sys9xLater(SYS9X_TIMER_LATER(timer), sys9xTimerRunLater);
#else
    sysRunMiniportTimer(timer);
#endif
}

static VOID __stdcall sysInitializeTimer(PNDIS_MINIPORT_TIMER timer, PVOID handle,
    PNDIS_TIMER_FUNCTION function, PVOID context)
{
    WK6_TRACE_CALL("NdisMInitializeTimer");
    if (!timer) return;
#ifdef WKN6_ROUTE_9X
    (void)handle;
    /* Reinitializing storage cancels a waiting run by address before the
     * entry is cleared, even if the storage has never been initialized. */
    sys9xLaterCancel(SYS9X_TIMER_LATER(timer));
    clearBytes(SYS9X_TIMER_LATER(timer), sizeof(WK6_LATER));
#endif
    KeInitializeTimer(&timer->Timer);
    KeInitializeDpc(&timer->Dpc, sysMiniportTimerDpc, timer);
    timer->MiniportTimerFunction = function;
    timer->MiniportTimerContext = context;
#ifndef WKN6_ROUTE_9X
    timer->Miniport = (PNDIS_MINIPORT_BLOCK)handle;   /* the layer's handle, never read */
#endif
}

#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.10: the DDKs make NdisMSetTimer a macro over
 * NdisSetTimer. Both names must arm the kernel timer initialized by the
 * layer so NdisMCancelTimer can cancel it before the image frees it.
 * For a plain NDIS_TIMER, the function is the DPC routine itself. */
static VOID __stdcall sysInitializeNdisTimer(PNDIS_TIMER timer, PNDIS_TIMER_FUNCTION function,
    PVOID context)
{
    WK6_TRACE_CALL("NdisInitializeTimer");
    if (!timer) return;
    KeInitializeTimer(&timer->Timer);
    KeInitializeDpc(&timer->Dpc, (PKDEFERRED_ROUTINE)function, context);
}
#endif

/* NDIS_MINIPORT_TIMER and NDIS_TIMER lead with the same KTIMER and KDPC. */
static VOID __stdcall sysSetNdis5Timer(PNDIS_TIMER timer, UINT milliseconds)
{
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)milliseconds * 10000;
    KeSetTimer(&timer->Timer, due, &timer->Dpc);
}

static VOID __stdcall sysSetPeriodicTimer(PNDIS_MINIPORT_TIMER timer, UINT milliseconds)
{
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)milliseconds * 10000;
    KeSetTimerEx(&timer->Timer, due, (LONG)milliseconds, &timer->Dpc);
}

/* Record 0118: KeCancelTimer's answer, as the native NdisMCancelTimer gives
 * it, and nothing more. KeRemoveQueueDpc is not asked: on 2000, XP and 2003
 * its TRUE reports a DPC seen queued before its lock was taken, which
 * another processor may have dequeued and be running. A callback already
 * dequeued or running finishes; the miniport owns that rundown, and the halt
 * waits for a callback inside the image (sysHalt). */
static VOID __stdcall sysCancelNdis5Timer(PNDIS_TIMER timer, PBOOLEAN cancelled)
{
    BOOLEAN removed = KeCancelTimer(&timer->Timer);
#ifdef WKN6_ROUTE_9X
    /* A miniport timer waiting for event time can still be cancelled.
     * A plain NDIS_TIMER has no queue entry. */
    if (timer->Dpc.DeferredRoutine == sysMiniportTimerDpc &&
        sys9xLaterCancel(SYS9X_TIMER_LATER((PNDIS_MINIPORT_TIMER)timer))) removed = TRUE;
#endif
    if (cancelled) *cancelled = removed;
}

#ifdef WK6_PCI_HW
/* Record 0118: a mapping made through the native NDIS (NdisMMapIoSpace with
 * the lower handle) is undone the same way. */
static VOID __stdcall sysUnmapIoSpace(PVOID handle, PVOID address, UINT bytes)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_TRACE_CALL("NdisMUnmapIoSpace");
    if (a) {
        if (a->Lower && address) NdisMUnmapIoSpace(a->Lower, address, bytes);
        Wk6ReleaseAdapter(a);
    }
}
#endif

#ifdef WKN6_TRACE
/* SetBusData uses the same implementation, so trace GetBusData at its export. */
static WKN6_U32 WK6_API sysTraceGetBusData(PVOID handle, WKN6_U32 space,
    WKN6_U32 offset, PVOID data, WKN6_U32 length)
{
    WK6_TRACE_CALL("NdisMGetBusData");
    return NdisMGetBusData(handle, space, offset, data, length);
}
#endif

#ifdef WKN6_ROUTE_9X
/* Record 0119, section 4.3: three names on the native-forward list that the
 * 98 family's NDIS.VXD does not export (NdisInitializeString: first edition
 * and SE; NdisFreeString and NdisStallExecution: all three, the DDKs making
 * them macros) are the route's own. The string's buffer comes from NDIS.VXD's
 * NdisAllocateMemoryWithTag, so an image that frees it as the DDK's
 * NdisFreeString macro does, through NdisFreeMemory, frees it where it came
 * from. NdisInitializeString's form follows Windows': the ANSI characters
 * widened one for one, Length without and MaximumLength with the
 * terminator; with no buffer the string is left empty. */
#define SYS9X_STRING_TAG 0x53396b57UL    /* 'Wk9S' */

static VOID __stdcall sys9xFreeMemory(PVOID address, UINT length, UINT flags);

static VOID __stdcall sys9xInitializeString(PNDIS_STRING destination, PUCHAR source)
{
    PVOID buffer = NULL;
    ULONG count = 0, i;
    if (!destination) return;
    destination->Length = destination->MaximumLength = 0;
    destination->Buffer = NULL;
    if (!source) return;
    while (source[count] && count < 0x7ffe) ++count;
    if (NdisAllocateMemoryWithTag(&buffer, (count + 1) * sizeof(WCHAR), SYS9X_STRING_TAG) != NDIS_STATUS_SUCCESS ||
        !buffer)
        return;
    /* Recorded, so that the image's NdisFreeMemory of it is passed on (wkn6rlive.h). */
    WkN6Sys9xLiveAdd(buffer, 0);
    for (i = 0; i < count; ++i) ((PWSTR)buffer)[i] = (WCHAR)source[i];
    ((PWSTR)buffer)[count] = 0;
    destination->Buffer = buffer;
    destination->Length = (USHORT)(count * sizeof(WCHAR));
    destination->MaximumLength = (USHORT)((count + 1) * sizeof(WCHAR));
}

static VOID __stdcall sys9xFreeString(NDIS_STRING string)
{
    if (string.Buffer) sys9xFreeMemory(string.Buffer, string.MaximumLength, 0);
}

/* The loader's stall form (record 0119, amendment "Stall polls at
 * PASSIVE_LEVEL"): a poll through NDIS lets a blocked thread run as one
 * through hal.dll does. */
static VOID __stdcall sys9xStallExecution(UINT microseconds)
{
    WkN6Sys9xStall(microseconds);
}

/* The reserve behind NdisAllocateMemoryWithTag (record 0134) and, since its
 * amendment "Frees passed on only for blocks the route gave out", behind the
 * layer's allocator and the vendor's nonpaged ExAllocatePool* at
 * DISPATCH_LEVEL (WkN6Sys9xReserveFallback); it is made at each 9x lower
 * initialize as well. Every free entry (sysFree, sys9xFreeMemory, the
 * vendor's ExFreePool*) gives a reserve address back here. An NDIS 6 image allocates
 * at DISPATCH_LEVEL (under its locks, in its timers) as Windows' non-paged
 * pool lets it. NDIS.VXD's call is VMM's locked heap (HeapAllocateEx), which
 * at DISPATCH_LEVEL gives only what its free blocks hold and refuses a block
 * that needs new pages; NTKERN's pool refuses the same there (the 98 SE
 * reading with Intel's 4965 image: 0E00h and 2000h bytes refused at
 * DISPATCH_LEVEL, the same sizes given at PASSIVE_LEVEL). So the route keeps
 * one block of pool, taken at PASSIVE_LEVEL, and serves from it what the
 * system refuses; a free of an address inside it comes back here and never
 * reaches the system. First fit
 * over blocks that tile the reserve, free neighbours joined as the search
 * passes them. The 98 family runs one processor (section 4.10): raising to
 * DISPATCH_LEVEL holds the reserve, and both calls are DISPATCH_LEVEL or
 * below. A stop with blocks still out remains pending so their paired
 * frees can still find the reserve. */
#define SYS9X_RESERVE_MAX 0x400000UL
#define SYS9X_RESERVE_MIN 0x100000UL
#define SYS9X_RESERVE_TAG 0x52396b57UL   /* 'Wk9R' */
#define SYS9X_RESERVE_HEAD 8UL
#define SYS9X_RESERVE_ALIGN_MASK 7UL

typedef struct SYS9X_BLOCK {
    ULONG Bytes;                         /* the block, this head included */
    ULONG Used;
} SYS9X_BLOCK;

static PVOID sys9xReservePool;
static BOOLEAN sys9xReserveVmm;
static PUCHAR sys9xReserve;
static ULONG sys9xReserveBytes;
static ULONG sys9xReserveOut;
static BOOLEAN sys9xReserveBadFree;
static enum { SYS9X_RESERVE_UNTRIED, SYS9X_RESERVE_CREATING, SYS9X_RESERVE_TRIED }
    sys9xReserveState;

static VOID sys9xReserveMake(void)
{
    PVOID pool;
    PUCHAR made = NULL;
    ULONG bytes = SYS9X_RESERVE_MAX;
    BOOLEAN fromVmm;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xReserveState != SYS9X_RESERVE_UNTRIED) {
        KeLowerIrql(old);
        return;
    }
    sys9xReserveState = SYS9X_RESERVE_CREATING;
    KeLowerIrql(old);

    /* Keep the backing address and its allocator for release. Align the
     * usable region without depending on NTKERN's pool alignment. */
    fromVmm = WkN6Sys9xSePages() != 0;
    if (fromVmm) sys9xDrainPages();
    do {
        if (fromVmm) pool = sys9xAllocatePages(bytes, 1);
        else
            pool = ExAllocatePoolWithTag(NonPagedPool, bytes + SYS9X_RESERVE_ALIGN_MASK, SYS9X_RESERVE_TAG);
        if (fromVmm && ((ULONG_PTR)pool & SYS9X_PAGE_MASK)) {
            if (!WkN6Sys9xTryFree(pool)) sys9xMissingReserveRecord(pool);
            pool = NULL;
        }
        if (pool) {
            if (fromVmm) {
                made = (PUCHAR)pool;
            } else {
                made = (PUCHAR)(((ULONG_PTR)pool + SYS9X_RESERVE_ALIGN_MASK) &
                                ~(ULONG_PTR)SYS9X_RESERVE_ALIGN_MASK);
            }
            ((SYS9X_BLOCK *)made)->Bytes = bytes;
            ((SYS9X_BLOCK *)made)->Used = 0;
            break;
        }
        bytes /= 2;
    } while (bytes >= SYS9X_RESERVE_MIN);

    KeRaiseIrql(DISPATCH_LEVEL, &old);
    sys9xReservePool = pool;
    sys9xReserveVmm = pool && fromVmm;
    sys9xReserve = made;
    sys9xReserveBytes = made ? bytes : 0;
    sys9xReserveBadFree = FALSE;
    sys9xReserveState = SYS9X_RESERVE_TRIED;
    KeLowerIrql(old);
}

/* DISPATCH_LEVEL, with need already rounded and including the header. */
static PVOID sys9xReserveTake(ULONG need)
{
    ULONG at = 0;
    while (at < sys9xReserveBytes) {
        SYS9X_BLOCK *block = (SYS9X_BLOCK *)(sys9xReserve + at);
        if (!block->Used) {
            while (at + block->Bytes < sys9xReserveBytes &&
                   !((SYS9X_BLOCK *)(sys9xReserve + at + block->Bytes))->Used)
                block->Bytes += ((SYS9X_BLOCK *)(sys9xReserve + at + block->Bytes))->Bytes;
            if (block->Bytes >= need) {
                if (block->Bytes - need >= SYS9X_RESERVE_HEAD + 8) {
                    SYS9X_BLOCK *rest = (SYS9X_BLOCK *)(sys9xReserve + at + need);
                    rest->Bytes = block->Bytes - need;
                    rest->Used = 0;
                    block->Bytes = need;
                }
                block->Used = 1;
                ++sys9xReserveOut;
                return (PUCHAR)block + SYS9X_RESERVE_HEAD;
            }
        }
        at += block->Bytes;
    }
    return NULL;
}

/* TRUE for an address inside the reserve (freed here when it is a block
 * that is out; anything else inside is not passed to NDIS.VXD either). */
static BOOLEAN sys9xReserveGive(PVOID address)
{
    BOOLEAN inside = FALSE;
    ULONG at = 0;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xReserve && (ULONG_PTR)address >= (ULONG_PTR)sys9xReserve &&
            (ULONG_PTR)address - (ULONG_PTR)sys9xReserve < sys9xReserveBytes) {
        inside = TRUE;
        while (at < sys9xReserveBytes) {
            SYS9X_BLOCK *block = (SYS9X_BLOCK *)(sys9xReserve + at);
            if ((PUCHAR)block + SYS9X_RESERVE_HEAD == (PUCHAR)address) {
                if (block->Used) {
                    block->Used = 0;
                    --sys9xReserveOut;
                    KeLowerIrql(old);
                    return TRUE;
                }
                break;
            }
            at += block->Bytes;
        }
        if (sys9xSePages) sys9xReportBadFree(&sys9xReserveBadFree, (ULONG_PTR)address);
    }
    KeLowerIrql(old);
    return inside;
}

static int sys9xReserveRelease(void)
{
    PVOID gone;
    BOOLEAN fromVmm;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return 0;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xReserveOut || sys9xReserveState == SYS9X_RESERVE_CREATING) {
        KeLowerIrql(old);
        return 0;
    }
    gone = sys9xReservePool;
    fromVmm = sys9xReserveVmm;
    sys9xReservePool = NULL;
    sys9xReserveVmm = FALSE;
    sys9xReserve = NULL;
    sys9xReserveBytes = 0;
    sys9xReserveState = SYS9X_RESERVE_UNTRIED;
    KeLowerIrql(old);
    if (gone) {
        if (!fromVmm) ExFreePool(gone);
        /* Detaching the reserve above makes this report once per backing. */
        else if (!sys9xQueuePageFree(gone)) sys9xMissingReserveRecord(gone);
    }
    return 1;
}

/* Record 0134, amendment on DISPATCH_LEVEL allocations: the reserve also
 * stands behind the layer's allocator (NdisAllocateMemoryWithTagPriority
 * among its callers) and the vendor's ExAllocatePool and
 * ExAllocatePoolWithTag, for what the pool refuses above PASSIVE_LEVEL. It
 * is made at the start of each lower initialize, at PASSIVE_LEVEL, if no
 * earlier NdisAllocateMemoryWithTag made it. */
/* Record 0134, amendment: the frees of blocks the vendor gave back while
 * its MiniportInitializeEx runs are made when it returns. A failed start
 * unwinds, and the Archer T2UB's image runs its teardown twice: the second
 * pass reads and writes blocks the first freed (on 98 SE released VMM
 * pages, a page fault; on Me VMM's heap, whose free links it overwrites).
 * Held, those blocks stay allocated until the vendor is done with them, as
 * Windows' pool would leave such memory readable. The record still takes
 * each free at once, so a second free is refused as before. At most
 * SYS9X_HOLD_MAX frees are held; further ones are made at once. */
#define SYS9X_HOLD_MAX 8192UL
#define SYS9X_HOLD_TAG 0x48396b57UL      /* 'Wk9H' */

typedef struct SYS9X_HELD {
    WKN6_SYS9X_HELD_FREE Free;
    PVOID Address;
    ULONG_PTR One, Two;
} SYS9X_HELD;

static SYS9X_HELD *sys9xHeld;
/* sys9xHeldNext: while the held frees are being made, the first not made yet. */
static ULONG sys9xHeldCount, sys9xHeldOver, sys9xHeldNext;
/* The next slot to scan for early give-back. */
static ULONG sys9xHeldGiveNext;
/* Held reserve blocks given back during initialize or while making its frees. */
static ULONG sys9xHeldEarly;
static int sys9xHolding, sys9xHeldMaking;

int WkN6Sys9xHoldFree(WKN6_SYS9X_HELD_FREE free, PVOID address, ULONG_PTR one, ULONG_PTR two)
{
    SYS9X_HELD *slot = NULL;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xHolding) {
        if (sys9xHeldCount < SYS9X_HOLD_MAX) slot = &sys9xHeld[sys9xHeldCount++];
        else ++sys9xHeldOver;
    }
    if (slot) {
        slot->Free = free;
        slot->Address = address;
        slot->One = one;
        slot->Two = two;
    }
    KeLowerIrql(old);
    return slot != NULL;
}

int WkN6Sys9xHeld(PVOID address)
{
    ULONG i;
    int held = 0;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (sys9xHolding || sys9xHeldMaking)
        for (i = sys9xHeldMaking ? sys9xHeldNext : 0; i < sys9xHeldCount && !held; ++i)
            held = sys9xHeld[i].Free && sys9xHeld[i].Address == address;
    KeLowerIrql(old);
    return held;
}

/* The held free has already taken the live record. Its reserve address
 * still names the start of an outstanding block. */
static SYS9X_BLOCK *sys9xHeldReserveBlock(const SYS9X_HELD *slot)
{
    ULONG_PTR offset = (ULONG_PTR)slot->Address - (ULONG_PTR)sys9xReserve;
    if (slot->Free && offset >= SYS9X_RESERVE_HEAD && offset < sys9xReserveBytes)
        return (SYS9X_BLOCK *)(sys9xReserve + offset - SYS9X_RESERVE_HEAD);
    return NULL;
}

/* Mark held reserve blocks under the same lock as reserve take and give
 * so that a single walk can check whether they would join into a fit. */
static int sys9xHeldReserveFits(ULONG first, ULONG need)
{
    ULONG i, at = 0, run = 0;
    int fits = 0;
    for (i = first; i < sys9xHeldCount; ++i) {
        SYS9X_BLOCK *block = sys9xHeldReserveBlock(&sys9xHeld[i]);
        if (block) block->Used = 2;
    }
    while (at < sys9xReserveBytes) {
        SYS9X_BLOCK *block = (SYS9X_BLOCK *)(sys9xReserve + at);
        if (block->Used == 1) run = 0;
        else run += block->Bytes;
        if (run >= need) {
            fits = 1;
            break;
        }
        at += block->Bytes;
    }
    for (i = first; i < sys9xHeldCount; ++i) {
        SYS9X_BLOCK *block = sys9xHeldReserveBlock(&sys9xHeld[i]);
        if (block) block->Used = 1;
    }
    return fits;
}

/* Give back the oldest held reserve blocks before retrying a failed take.
 * This can run during initialize or while making its held frees. A stale
 * second free is refused until the address is given out again. After that
 * it frees the new owner's block, as it could before frees were held.
 * This is the accepted trade for serving the allocation. */
static int sys9xHoldGiveReserve(ULONG need)
{
    ULONG given = 0;
    while (sys9xHeldGiveNext < sys9xHeldCount && given < need) {
        SYS9X_HELD *slot = &sys9xHeld[sys9xHeldGiveNext++];
        SYS9X_BLOCK *block = sys9xHeldReserveBlock(slot);
        if (block) {
            given += block->Bytes;
            block->Used = 0;
            --sys9xReserveOut;
            slot->Free = NULL;
            slot->Address = NULL;
            ++sys9xHeldEarly;
        }
    }
    return given != 0;
}

static PVOID sys9xReserveTakeHeld(ULONG bytes)
{
    ULONG need, first;
    PVOID found = NULL;
    KIRQL old;
    if (!bytes || bytes > 0xffffffffUL - SYS9X_RESERVE_ALIGN_MASK - SYS9X_RESERVE_HEAD)
        return NULL;
    need = ((bytes + SYS9X_RESERVE_ALIGN_MASK) & ~SYS9X_RESERVE_ALIGN_MASK) + SYS9X_RESERVE_HEAD;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (need <= sys9xReserveBytes) {
        found = sys9xReserveTake(need);
        if (!found && (sys9xHolding || sys9xHeldMaking)) {
            first = sys9xHeldGiveNext;
            if (sys9xHeldMaking && first < sys9xHeldNext) first = sys9xHeldNext;
            if (first < sys9xHeldCount && sys9xHeldReserveFits(first, need)) {
                sys9xHeldGiveNext = first;
                while (!found && sys9xHoldGiveReserve(need))
                    found = sys9xReserveTake(need);
            }
        }
    }
    KeLowerIrql(old);
    return found;
}

/* PASSIVE_LEVEL, before MiniportInitializeEx. */
static void sys9xHoldBegin(void)
{
    KIRQL old;
    if (!sys9xHeld)
        sys9xHeld = ExAllocatePoolWithTag(NonPagedPool, SYS9X_HOLD_MAX * sizeof(SYS9X_HELD), SYS9X_HOLD_TAG);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    ASSERT(!sys9xHolding && !sys9xHeldMaking);
    sys9xHeldCount = sys9xHeldOver = sys9xHeldEarly = sys9xHeldGiveNext = 0;
    sys9xHolding = sys9xHeld != NULL;
    KeLowerIrql(old);
}

/* PASSIVE_LEVEL, when MiniportInitializeEx has returned: the held frees
 * in their order, then the count of them on the debug port. */
static void sys9xHoldEnd(void)
{
    ULONG i, count, over, early;
    KIRQL old;
    /* A held address counts as held until its own free is made, so that a
     * second free arriving meanwhile still reaches nothing. */
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    sys9xHolding = 0;
    sys9xHeldMaking = 1;
    sys9xHeldNext = 0;
    count = sys9xHeldCount;
    over = sys9xHeldOver;
    KeLowerIrql(old);
    for (i = 0; i < count; ++i) {
        WKN6_SYS9X_HELD_FREE make;
        PVOID address;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        sys9xHeldNext = i + 1;
        make = sys9xHeld[i].Free;        /* NULL: given back early */
        address = sys9xHeld[i].Address;
        KeLowerIrql(old);
        if (make) make(address, sys9xHeld[i].One, sys9xHeld[i].Two);
    }
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    sys9xHeldMaking = 0;
    early = sys9xHeldEarly;
    sys9xHeldCount = sys9xHeldOver = sys9xHeldNext = sys9xHeldEarly = 0;
    KeLowerIrql(old);
    if (count || over) WkN6Sys9xTracePair("WKN6R: frees held during initialize=", count, " made at once=", over);
    if (early) WkN6Sys9xTracePair("WKN6R: held reserve frees given back early=", early, " of=", count);
}

/* At a completed stop. */
static void sys9xHoldStop(void)
{
    if (sys9xHeld && !sys9xHolding && !sys9xHeldMaking) {
        ExFreePool(sys9xHeld);
        sys9xHeld = NULL;
    }
}

void WkN6Sys9xReservePrepare(void)
{
    sys9xReserveMake();
}

PVOID WkN6Sys9xReserveFallback(SIZE_T bytes)
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL || bytes > 0xffffffffUL) return NULL;
    return sys9xReserveTakeHeld((ULONG)bytes);
}

/* 1: a reserve address, kept from the system's free. live: the live record
 * took the free (wkn6rlive.h); only then is the block given back. A second
 * free of a reserve address given out again unrecorded (no spare record at
 * DISPATCH_LEVEL) would otherwise free the new owner's block. */
int WkN6Sys9xReserveFree(PVOID address, int live)
{
    BOOLEAN inside;
    KIRQL old;
    if (!address) return 0;
    if (!live) {
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        inside = sys9xReserve && (ULONG_PTR)address >= (ULONG_PTR)sys9xReserve &&
            (ULONG_PTR)address - (ULONG_PTR)sys9xReserve < sys9xReserveBytes;
        KeLowerIrql(old);
        return inside;
    }
    if (!sys9xReserveGive(address)) return 0;
    if (sys9xSePages) sys9xDrainPages();
    return 1;
}

static NDIS_STATUS __stdcall sys9xAllocateMemoryWithTag(PVOID *buffer, UINT bytes, ULONG tag)
{
    NDIS_STATUS status;
    int zero = WkN6Sys9xLiveKind(bytes);
    SYS9X_POOL_TRACE("WKN6R: tagged alloc size=", bytes);
    bytes = (UINT)WkN6Sys9xPoolBytes(bytes);
    sys9xReserveMake();
    status = NdisAllocateMemoryWithTag(buffer, bytes, tag);
    if (status != NDIS_STATUS_SUCCESS && buffer) {
        *buffer = sys9xReserveTakeHeld(bytes);
        if (*buffer) status = NDIS_STATUS_SUCCESS;
    }
    if (status == NDIS_STATUS_SUCCESS && buffer) WkN6Sys9xLiveAdd(*buffer, zero);
    SYS9X_WATCH_NOTE("ndis tagged alloc", status == NDIS_STATUS_SUCCESS && buffer ? *buffer : NULL,
        SYS9X_WATCH_CALLER(buffer), 'A');
    SYS9X_PAGE_WATCH("ndis tagged alloc", SYS9X_WATCH_CALLER(buffer));
    SYS9X_POOL_TRACE("WKN6R: tagged alloc va=", status == NDIS_STATUS_SUCCESS && buffer ? *buffer : NULL);
    return status;
}

/* NdisAllocateMemory goes to NDIS.VXD as before, through the native entry
 * the import resolver found; the block is recorded so that its
 * NdisFreeMemory is passed on (wkn6rlive.h). */
typedef NDIS_STATUS (__stdcall *SYS9X_ALLOCATE_MEMORY)(PVOID *, UINT, UINT, PHYSICAL_ADDRESS);
static SYS9X_ALLOCATE_MEMORY sys9xNativeAllocate;

static NDIS_STATUS __stdcall sys9xAllocateMemory(PVOID *buffer, UINT bytes, UINT flags,
    PHYSICAL_ADDRESS highest)
{
    NDIS_STATUS status = sys9xNativeAllocate(buffer, (UINT)WkN6Sys9xPoolBytes(bytes), flags, highest);
    if (status == NDIS_STATUS_SUCCESS && buffer) WkN6Sys9xLiveAdd(*buffer, WkN6Sys9xLiveKind(bytes));
    return status;
}

static VOID sys9xFreeMemoryTail(PVOID address, UINT length, UINT flags, int live);

static VOID sys9xFreeMemoryHeld(PVOID address, ULONG_PTR length, ULONG_PTR flags)
{
    sys9xFreeMemoryTail(address, (UINT)length, (UINT)flags, 1);
}

static VOID __stdcall sys9xFreeMemory(PVOID address, UINT length, UINT flags)
{
    int live;
    SYS9X_POOL_TRACE("WKN6R: NdisFreeMemory va=", address);
    SYS9X_POOL_TRACE("WKN6R: NdisFreeMemory length=", length);
    SYS9X_POOL_TRACE("WKN6R: NdisFreeMemory flags=", flags);
    SYS9X_WATCH_NOTE("ndis free", address, SYS9X_WATCH_CALLER(address), 'E');
    SYS9X_PAGE_WATCH("ndis free", SYS9X_WATCH_CALLER(address));
    live = WkN6Sys9xLiveTake(address);
    if (live && WkN6Sys9xHoldFree(sys9xFreeMemoryHeld, address, length, flags)) return;
    sys9xFreeMemoryTail(address, length, flags, live);
}

static VOID sys9xFreeMemoryTail(PVOID address, UINT length, UINT flags, int live)
{
    if (WkN6Sys9xReserveFree(address, live)) {
        SYS9X_WATCH_NOTE("ndis free", address, NULL, 'R');
        return;
    }
    if (!live && WkN6Sys9xHeld(address)) {        /* its first free is held */
        SYS9X_WATCH_NOTE("ndis free", address, NULL, 'H');
        return;
    }
    if (WkN6Sys9xTryFree(address)) {
        SYS9X_WATCH_NOTE("ndis free", address, NULL, 'P');
        return;
    }
    /* A second free (the Windows 7 Archer T2UB miniport frees a
     * 0x143000-byte block twice after a failed initialize): VMM's heap
     * would fault on it (wkn6rlive.h). */
    if (!live) {
        SYS9X_WATCH_NOTE("ndis free", address, NULL, 'X');
        return;
    }
    SYS9X_WATCH_NOTE("ndis free", address, NULL, 'N');
    NdisFreeMemory(address, (UINT)WkN6Sys9xPoolBytes(length), flags);
    SYS9X_POOL_TRACE("WKN6R: NdisFreeMemory native done va=", address);
}
#endif

/* Record 0119, question 1047: each free gives a block back to the allocator
 * that made it, whichever of NdisFreeMemory, NdisFreeMemoryWithTag and
 * NdisFreeMemoryWithTagPriority the image calls. The image's
 * NdisAllocateMemoryWithTagPriority blocks are the layer's (sysAllocate) and
 * have separately allocated records, so a write just past the end of a block
 * does not hide it from the layer's free. A recorded block goes back through
 * the core's free. Blocks of the system's NdisAllocateMemoryWithTag and
 * NdisAllocateMemory go to the system's NdisFreeMemory: on the 98 family
 * the route's form above (its reserve, its page records, else NDIS.VXD),
 * on 2000, XP and 2003 the system's, found when the image's free is bound.
 * The tag is not checked, as Windows does not check it. */
typedef struct SYS_BLOCK {
    struct SYS_BLOCK *Next;
    PVOID Address;
} SYS_BLOCK;

#define SYS_BLOCK_BUCKETS 64
#define SYS_BLOCK_TAG 0x6b423657UL    /* 'kB6W' */
static SYS_BLOCK *sysBlocks[SYS_BLOCK_BUCKETS];

static SYS_BLOCK **sysBlockBucket(PVOID address)
{
    return &sysBlocks[((ULONG_PTR)address >> 4) % SYS_BLOCK_BUCKETS];
}

static PVOID WK6_API sysAllocateMemoryWithTagPriority(PVOID handle, WKN6_U32 length,
    WKN6_U32 tag, int priority)
{
    SYS_BLOCK *record, **bucket;
    PVOID address;
    KIRQL irql;
    record = sysAllocate(sizeof(SYS_BLOCK), SYS_BLOCK_TAG);
    address = NdisAllocateMemoryWithTagPriority(handle, length, tag, priority);
    if (!record || !address) {
        if (address) NdisFreeMemoryWithTagPriority(NULL, address, 0);
        if (record) sysFree(record);
        return NULL;
    }
    record->Address = address;
    bucket = sysBlockBucket(address);
    Wk6Lock(&irql);
    record->Next = *bucket;
    *bucket = record;
    Wk6Unlock(irql);
    return address;
}

static int sysBlockRelease(PVOID address)
{
    SYS_BLOCK **link, *record;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = sysBlockBucket(address); (record = *link) != NULL; link = &record->Next) {
        if (record->Address == address) {
            *link = record->Next;
            break;
        }
    }
    Wk6Unlock(irql);
    if (!record) return 0;
    sysFree(record);
    NdisFreeMemoryWithTagPriority(NULL, address, 0);
    return 1;
}

#ifndef WKN6_ROUTE_9X
typedef VOID (__stdcall *SYS_NATIVE_FREE)(PVOID, UINT, UINT);
static SYS_NATIVE_FREE sysNativeFreeMemory;
#endif

static VOID __stdcall sysFreeMemory(PVOID address, UINT length, UINT flags)
{
    if (!address || sysBlockRelease(address)) return;
#ifdef WKN6_ROUTE_9X
    sys9xFreeMemory(address, length, flags);
#else
    /* Unbound only where no image could get a system block. */
    if (sysNativeFreeMemory) sysNativeFreeMemory(address, length, flags);
#endif
}

/* The names carry no length: NdisFreeMemory ignores it for a block allocated
 * without flags, which is what the tagged allocators give. */
static VOID __stdcall sysFreeMemoryWithTag(PVOID address, ULONG tag)
{
    (void)tag;
    sysFreeMemory(address, 0, 0);
}

static VOID WK6_API sysFreeMemoryWithTagPriority(PVOID handle, PVOID address, WKN6_U32 tag)
{
    (void)handle;
    (void)tag;
    sysFreeMemory(address, 0, 0);
}

#ifdef WK6_INIT_TRACE
/* Trace the vendor import boundary. Internal calls keep their original entry
 * points. NULL results have no NDIS status, so report presence only. */
#define SYS_INIT_STATUS(name, type, params, args) \
    static type WK6_API sysInit##name params { \
        WK6_INIT_ENTER(#name); \
        WK6_INIT_RETURN(#name, name args); \
    }
#define SYS_INIT_POINTER(name, type, params, args) \
    static type WK6_API sysInit##name params { \
        type result; \
        WK6_INIT_ENTER(#name); \
        result = name args; \
        if (result) WK6_TRACE_VALUE("ret " #name " present=", 1); \
        else WK6_TRACE_VALUE("non-success " #name " present=", 0); \
        return result; \
    }
#define SYS_INIT_VALUE(name, type, params, args) \
    static type WK6_API sysInit##name params { \
        type result; \
        WK6_INIT_ENTER(#name); \
        result = name args; \
        WK6_TRACE_VALUE("ret " #name " value=", result); \
        return result; \
    }

SYS_INIT_STATUS(NdisMRegisterMiniportDriver, WKN6_STATUS,
    (PDRIVER_OBJECT object, PUNICODE_STRING path,
     PVOID context, const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *chars, PVOID *handle), (object, path, context, chars, handle))
SYS_INIT_STATUS(NdisSetOptionalHandlers, WKN6_STATUS,
    (PVOID handle, const WKN6_OBJECT_HEADER *header), (handle, header))
SYS_INIT_STATUS(NdisMSetMiniportAttributes, WKN6_STATUS,
    (PVOID handle, const WKN6_OBJECT_HEADER *header), (handle, header))
SYS_INIT_STATUS(NdisMNetPnPEvent, WKN6_STATUS,
    (PVOID handle, const WKN6_NET_PNP_EVENT_NOTIFICATION *event), (handle, event))
SYS_INIT_POINTER(NdisAllocateNetBufferListPool, PVOID,
    (PVOID handle, const WKN6_NET_BUFFER_LIST_POOL_PARAMETERS *params), (handle, params))
SYS_INIT_POINTER(NdisAllocateNetBufferPool, PVOID,
    (PVOID handle, const WK6_NB_POOL_PARAMETERS *params), (handle, params))
SYS_INIT_POINTER(NdisAllocateNetBufferAndNetBufferList, WKN6_NET_BUFFER_LIST *,
    (PVOID pool, WKN6_U16 context, WKN6_U16 backfill, PVOID mdl,
     WKN6_U32 offset, size_t length), (pool, context, backfill, mdl, offset, length))
SYS_INIT_POINTER(NdisAllocateNetBufferList, WKN6_NET_BUFFER_LIST *,
    (PVOID pool, WKN6_U16 context, WKN6_U16 backfill), (pool, context, backfill))
SYS_INIT_POINTER(NdisAllocateNetBuffer, WKN6_NET_BUFFER *,
    (PVOID pool, PVOID mdl, WKN6_U32 offset, size_t length), (pool, mdl, offset, length))
SYS_INIT_POINTER(NdisAllocateMdl, PVOID,
    (PVOID handle, PVOID buffer, WKN6_U32 length), (handle, buffer, length))
SYS_INIT_STATUS(NdisRetreatNetBufferDataStart, WKN6_STATUS,
    (WKN6_NET_BUFFER *buffer, WKN6_U32 delta, WKN6_U32 backfill, WK6_ALLOCATE_MDL allocate), (buffer, delta, backfill, allocate))
SYS_INIT_STATUS(NdisCopyFromNetBufferToNetBuffer, WKN6_STATUS,
    (WKN6_NET_BUFFER *dest, WKN6_U32 destOffset, WKN6_U32 length,
     WKN6_NET_BUFFER *src, WKN6_U32 srcOffset, WKN6_U32 *copied), (dest, destOffset, length, src, srcOffset, copied))
SYS_INIT_STATUS(NdisOpenConfigurationEx, WKN6_STATUS,
    (const WK6_CONFIGURATION_OBJECT *config, PVOID *handle), (config, handle))
/* Each allocation's length and tag, and on a refusal its priority and the
 * bytes granted so far (frees not subtracted; an unlocked trace-only sum). */
static volatile ULONG sysInitAllocated;
static PVOID WK6_API sysInitNdisAllocateMemoryWithTagPriority(PVOID handle, WKN6_U32 length,
    WKN6_U32 tag, int priority)
{
    PVOID result;
    WK6_TRACE_PAIR("call NdisAllocateMemoryWithTagPriority length=", length, "tag=", tag);
    result = sysAllocateMemoryWithTagPriority(handle, length, tag, priority);
    if (result) {
        sysInitAllocated += length;
        WK6_TRACE_VALUE("ret NdisAllocateMemoryWithTagPriority present=", 1);
    } else {
        WK6_TRACE_PAIR("non-success NdisAllocateMemoryWithTagPriority length=", length,
            "priority=", (ULONG)priority);
        WK6_TRACE_PAIR("non-success NdisAllocateMemoryWithTagPriority tag=", tag,
            "granted=", (ULONG)sysInitAllocated);
    }
    return result;
}
SYS_INIT_POINTER(NdisGetDeviceReservedExtension, PVOID,
    (PDEVICE_OBJECT object), (object))
SYS_INIT_STATUS(NdisAllocateTimerObject, WKN6_STATUS,
    (PVOID handle, const WK6_TIMER_CHARACTERISTICS *chars, PVOID *timer), (handle, chars, timer))
SYS_INIT_POINTER(NdisAllocateIoWorkItem, PVOID,
    (PVOID handle), (handle))
SYS_INIT_STATUS(NdisMAllocatePort, WKN6_STATUS,
    (PVOID handle, PVOID port), (handle, port))
SYS_INIT_STATUS(NdisMFreePort, WKN6_STATUS,
    (PVOID handle, WKN6_U32 port), (handle, port))
SYS_INIT_STATUS(NdisMRegisterScatterGatherDma, WKN6_STATUS,
    (PVOID handle, PVOID chars, PVOID *dma), (handle, chars, dma))
SYS_INIT_STATUS(NdisMAllocateNetBufferSGList, WKN6_STATUS,
    (PVOID dma, WKN6_NET_BUFFER *buffer, PVOID context, WKN6_U32 flags,
     PVOID list, WKN6_U32 length), (dma, buffer, context, flags, list, length))
SYS_INIT_STATUS(NdisBuildScatterGatherList, WKN6_STATUS,
    (PVOID handle, WK6_RAW_SG_PARAMETERS *parameters), (handle, parameters))
SYS_INIT_STATUS(NdisMConfigMSIXTableEntry, WKN6_STATUS,
    (PVOID handle, const WK6_MSIX_PARAMETERS *parameters), (handle, parameters))
SYS_INIT_STATUS(NdisMRegisterInterruptEx, WKN6_STATUS,
    (PVOID handle, PVOID context, PVOID chars, PVOID *interrupt), (handle, context, chars, interrupt))
SYS_INIT_VALUE(NdisSetTimerObject, BOOLEAN,
    (PVOID timer, LARGE_INTEGER due, LONG period, PVOID context), (timer, due, period, context))
SYS_INIT_VALUE(NdisCancelTimerObject, BOOLEAN,
    (PVOID timer), (timer))
SYS_INIT_VALUE(NdisGetVersion, ULONG,
    (void), ())

#undef SYS_INIT_STATUS
#undef SYS_INIT_POINTER
#undef SYS_INIT_VALUE
#define INIT_CORE(name) { #name, (PVOID)sysInit##name }
#else
#define INIT_CORE(name) { #name, (PVOID)name }
#endif

/* Record 0119, processor-counts amendment */
static WK6_PROCESSOR_COUNTS sysCounts;
static ULONG sysCountsIncrement;

static VOID WK6_API sysGetCurrentProcessorCounts(PULONG idle, PULONG total, PULONG index)
{
    Wk6ReadProcessorCounts(sysCounts, sysCountsIncrement, idle, total, index);
}

/* Record 0119, section 4.3: NDIS 5.1 names Windows 7 images import (Realtek's
 * rt86win7.sys and rt630x86.sys; Intel's e1q6032.sys) that take no state of
 * the native NDIS's adapter, so the layer answers them on every route.
 * NdisGetSharedDataAlignment: on 2000, XP and Server 2003 the system's own
 * answer where its NDIS exports the name (XP and 2003; the processor's cache
 * line), else the answer of records 0043 and 0044, 64, which 2000 (its kernel
 * has no KeGetRecommendedSharedDataAlignment) and the 98 family get. */
static ULONG __stdcall sysGetSharedDataAlignment(VOID)
{
    return 64;
}

#ifndef WKN6_ROUTE_9X
/* Route C. The retail NDIS.SYS of 2000, XP and Server 2003 (x86 and x64)
 * exports the six names of sysForwards as forwarders to the kernel, which
 * the binder's mapped export lookup does not follow, and lacks
 * NdisFreeString and NdisStallExecution, which ndis.h makes macros on NT.
 * Answer with each forwarder's kernel target, the routine the system's
 * own import would reach, and with each macro's body. Every target is a
 * kernel export of 2000 RTM onward, so MmGetSystemRoutineAddress finds it
 * there (wkw120ask.h). */
static const struct {
    const char *Name;
    const WCHAR *Target;
} sysForwards[] = {
    { "NdisCompareAnsiString", L"RtlCompareString" },
    { "NdisCompareUnicodeString", L"RtlCompareUnicodeString" },
    { "NdisEqualString", L"RtlEqualUnicodeString" },
    { "NdisInitAnsiString", L"RtlInitAnsiString" },
    { "NdisInitUnicodeString", L"RtlInitUnicodeString" },
    { "NdisInterlockedAddLargeInterger", L"ExInterlockedAddLargeInteger" }
};

/* NdisFreeString: NdisFreeMemory(Buffer, MaximumLength, 0) on NT. */
static VOID __stdcall sysFreeString(UNICODE_STRING string)
{
    sysFreeMemory(string.Buffer, string.MaximumLength, 0);
}

/* NdisStallExecution: KeStallExecutionProcessor on NT. */
static VOID __stdcall sysStallExecution(UINT microseconds)
{
    KeStallExecutionProcessor(microseconds);
}

static PVOID sysNativeAbsent(const char *name)
{
    UNICODE_STRING target;
    unsigned i;
    if (sysNameEqual(name, "NdisFreeString")) return (PVOID)sysFreeString;
    if (sysNameEqual(name, "NdisStallExecution")) return (PVOID)sysStallExecution;
    for (i = 0; i < sizeof(sysForwards) / sizeof(sysForwards[0]); ++i)
        if (sysNameEqual(name, sysForwards[i].Name)) {
            RtlInitUnicodeString(&target, sysForwards[i].Target);
            return MmGetSystemRoutineAddress(&target);
        }
    return NULL;
}
#endif

/* NdisMGetDmaAlignment: the x86 and x64 HALs' DMA alignment requirement for a
 * bus-master adapter, 1 (records 0043 and 0044; the Me and Windows 2000 DDKs
 * define the predecessor NdisGetCacheFillSize as
 * HalGetDmaAlignmentRequirement). The route's scatter-gather elements on the
 * 98 family are whole bounce pages (section 4.10), which meet it. */
static ULONG __stdcall sysGetDmaAlignment(PVOID adapter)
{
    (void)adapter;
    return 1;
}

/* Record 0119, section 4.3; WDK 7.1 ndis.h. Only the NT builds
 * can use the native name, and only with the lower adapter handle. */
static NDIS_STATUS __stdcall sysQueryAdapterInstanceName(PUNICODE_STRING name, PVOID handle)
{
    WK6_ADAPTER *a;
    NDIS_STATUS status = SYS_NDIS_FAILURE;

    if (!name) return status;
    name->Buffer = NULL;
    name->Length = name->MaximumLength = 0;
    a = Wk6ReferenceAdapter(handle);
    if (a) {
#ifdef WKN6_ROUTE_9X
        PCWSTR description = WkN6Sys9xDriverInstanceName();
        if (description && *description) {
            UNICODE_STRING source;
            PVOID buffer = NULL;
            USHORT i;

            RtlInitUnicodeString(&source, description);
            if (NdisAllocateMemoryWithTag(&buffer, source.MaximumLength, SYS9X_STRING_TAG) ==
                NDIS_STATUS_SUCCESS && buffer) {
                /* Recorded, so that the image's NdisFreeMemory of it is passed on (wkn6rlive.h). */
                WkN6Sys9xLiveAdd(buffer, 0);
                for (i = 0; i <= source.Length / sizeof(WCHAR); ++i)
                    ((WCHAR *)buffer)[i] = description[i];
                name->Buffer = buffer;
                name->Length = source.Length;
                name->MaximumLength = source.MaximumLength;
                status = NDIS_STATUS_SUCCESS;
            } else {
                status = (NDIS_STATUS)WKN6_STATUS_RESOURCES;
            }
        }
#else
        if (a->Lower) status = NdisMQueryAdapterInstanceName(name, a->Lower);
#endif
        Wk6ReleaseAdapter(a);
    }
    return status;
}

/* NdisGetRoutineAddress: the layer's own names, as a static import of the
 * name from an image the layer serves binds it; NULL for any other name, the
 * answer for a name the system does not have. The native NDIS's lookup would
 * hand out native names that take the native adapter's handles. */
static PVOID __stdcall sysGetRoutineAddress(PUNICODE_STRING name)
{
    unsigned long i;
    unsigned count, k;
    if (!name || !name->Buffer) return NULL;
    count = name->Length / sizeof(WCHAR);
    for (i = 0; i < WkN6ExportsCount; ++i) {
        const char *entry = WkN6Exports[i].Name;
        for (k = 0; k < count && entry[k] && (WCHAR)(unsigned char)entry[k] == name->Buffer[k]; ++k) ;
        if (k == count && !entry[k]) return WkN6Exports[i].Address;
    }
    return NULL;
}

#ifndef WKN6_ROUTE_9X
static VOID WK6_API sysGetCurrentProcessorCpuUsage(PULONG usage)
{
    *usage = 0;
}
#endif

#ifdef WKN6_ROUTE_9X
/* The 98-family NDIS catalogs lack these exports as a set. Use the
 * kernel's Unicode comparison and the supplement's simple uppercase map. */
static LONG __stdcall sys9xCompareAnsiString(PANSI_STRING a, PANSI_STRING b, BOOLEAN insensitive)
{
    USHORT i, common = a->Length < b->Length ? a->Length : b->Length;
    for (i = 0; i < common; ++i) {
        UCHAR left = (UCHAR)a->Buffer[i], right = (UCHAR)b->Buffer[i];
        if (insensitive && left != right) {
            if (left >= 'a' && left <= 'z') left -= 'a' - 'A';
            if (right >= 'a' && right <= 'z') right -= 'a' - 'A';
        }
        if (left != right) return (LONG)left - right;
    }
    return (LONG)a->Length - b->Length;
}

static LONG __stdcall sys9xCompareUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b,
    BOOLEAN insensitive)
{
    return RtlCompareUnicodeString(a, b, insensitive);
}

static NDIS_STATUS __stdcall sys9xUpcaseUnicodeString(PUNICODE_STRING destination,
    PUNICODE_STRING source)
{
    USHORT i, bytes = source->Length;

    if (bytes > destination->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < bytes / sizeof(WCHAR); ++i)
        destination->Buffer[i] = WkXpUpcase(source->Buffer[i]);
    destination->Length = bytes;
    return STATUS_SUCCESS;
}
#endif

#define CORE(name) { #name, (PVOID)name }
typedef VOID (WK6_API *SYS_RW_ACQUIRE)(PVOID, BOOLEAN, PVOID);
typedef VOID (WK6_API *SYS_RW_RELEASE)(PVOID, PVOID);
static SYS_RW_ACQUIRE sysRwAcquire;
static SYS_RW_RELEASE sysRwRelease;

#ifdef WKN6_ROUTE_9X
/* Record 0119, route B reader-writer lock amendment. 98 SE's and Me's
 * NDIS.VXD acquire only writes the write flag into the state and its
 * release returns: neither raises the IRQL, so an NDIS 6 holder below
 * DISPATCH_LEVEL could be entered by a DPC taking the same lock. The 98
 * family runs one processor, so DISPATCH_LEVEL is the exclusion: the
 * acquire raises to it and saves the entry level in the caller's
 * LOCK_STATE (the DDK layout), the release restores that level. At
 * DISPATCH_LEVEL (the Dpr entries' contract) neither changes the IRQL.
 * The caller's NDIS_RW_LOCK storage, initialized by the system's
 * NdisInitializeReadWriteLock, is not touched. */
typedef struct { USHORT LockState; KIRQL OldIrql; } SYS9X_LOCK_STATE;
typedef char sys9x_lock_state[(sizeof(KIRQL) == 1 && sizeof(SYS9X_LOCK_STATE) == 4 &&
    FIELD_OFFSET(SYS9X_LOCK_STATE, OldIrql) == 2) ? 1 : -1];

static VOID WK6_API sys9xAcquireReadWriteLock(PVOID lock, BOOLEAN write, PVOID token)
{
    SYS9X_LOCK_STATE *state = token;
    KIRQL old = KeGetCurrentIrql();
    (void)lock;
    if (old < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &old);
    /* As 98 SE's own acquire writes it: the write flag. */
    state->LockState = write ? 1 : 0;
    state->OldIrql = old;
}

static VOID WK6_API sys9xReleaseReadWriteLock(PVOID lock, PVOID token)
{
    SYS9X_LOCK_STATE *state = token;
    KIRQL old = state->OldIrql;
    (void)lock;
    state->LockState = 0;
    if (old < DISPATCH_LEVEL) KeLowerIrql(old);
}

/* Record 0119, amendment "Route B reader-writer and spin locks on the 98 family". The six NDIS spin-lock exports
 * of the 98 family's NDIS.VXD (first edition, SE and Me) are each `ret 4`:
 * the ordinary acquire raises nothing. The ordinary pair is the route's
 * own on one processor: the acquire raises to DISPATCH_LEVEL and keeps the
 * entry level in the caller's NDIS_SPIN_LOCK (the DDK layout), the release
 * restores it. The allocate, free and Dpr names stay the system's: the Dpr
 * pair changes no IRQL by its contract, which the system's no-op meets. */
typedef struct { KSPIN_LOCK SpinLock; KIRQL OldIrql; } SYS9X_SPIN_LOCK;
typedef char sys9x_spin_lock[(sizeof(KSPIN_LOCK) == sizeof(PVOID) && sizeof(KIRQL) == 1 &&
    FIELD_OFFSET(SYS9X_SPIN_LOCK, OldIrql) == sizeof(PVOID)) ? 1 : -1];

static VOID WK6_API sys9xAcquireSpinLock(PVOID token)
{
    SYS9X_SPIN_LOCK *lock = token;
    KIRQL old = KeGetCurrentIrql();
    if (old < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &old);
    lock->OldIrql = old;
}

static VOID WK6_API sys9xReleaseSpinLock(PVOID token)
{
    SYS9X_SPIN_LOCK *lock = token;
    KIRQL old = lock->OldIrql;
    if (old < DISPATCH_LEVEL) KeLowerIrql(old);
}
#endif

static VOID WK6_API sysDprAcquireReadWriteLock(PVOID lock, BOOLEAN write, PVOID state)
{
    sysRwAcquire(lock, write, state);
}

static VOID WK6_API sysDprReleaseReadWriteLock(PVOID lock, PVOID state)
{
    sysRwRelease(lock, state);
}

const WKPB_ENTRY WkN6Exports[] = {
    INIT_CORE(NdisMRegisterMiniportDriver),
    { "NdisMDeregisterMiniportDriver", (PVOID)sysDeregisterMiniportDriver },
    INIT_CORE(NdisSetOptionalHandlers),
    INIT_CORE(NdisMSetMiniportAttributes),
    INIT_CORE(NdisGetVersion),
    CORE(NdisMPauseComplete),
    CORE(NdisMRestartComplete),
    CORE(NdisMResetComplete),
    CORE(NdisMOidRequestComplete),
    CORE(NdisMIndicateStatusEx),
    INIT_CORE(NdisMNetPnPEvent),
    INIT_CORE(NdisAllocateNetBufferListPool),
    CORE(NdisFreeNetBufferListPool),
    INIT_CORE(NdisAllocateNetBufferPool),
    CORE(NdisFreeNetBufferPool),
    INIT_CORE(NdisAllocateNetBufferAndNetBufferList),
    INIT_CORE(NdisAllocateNetBufferList),
    INIT_CORE(NdisAllocateNetBuffer),
    CORE(NdisFreeNetBufferList),
    CORE(NdisFreeNetBuffer),
    INIT_CORE(NdisAllocateMdl),
    CORE(NdisFreeMdl),
    CORE(NdisAdvanceNetBufferDataStart),
    INIT_CORE(NdisCopyFromNetBufferToNetBuffer),
    INIT_CORE(NdisRetreatNetBufferDataStart),
    CORE(NdisMIndicateReceiveNetBufferLists),
    CORE(NdisMSendNetBufferListsComplete),
    INIT_CORE(NdisOpenConfigurationEx),
#ifdef WK6_INIT_TRACE
    { "NdisAllocateMemoryWithTagPriority", (PVOID)sysInitNdisAllocateMemoryWithTagPriority },
#else
    { "NdisAllocateMemoryWithTagPriority", (PVOID)sysAllocateMemoryWithTagPriority },
#endif
    INIT_CORE(NdisGetDeviceReservedExtension),
    CORE(NdisGetSystemUpTimeEx),
    INIT_CORE(NdisAllocateTimerObject),
    INIT_CORE(NdisSetTimerObject),
    INIT_CORE(NdisCancelTimerObject),
    CORE(NdisFreeTimerObject),
    INIT_CORE(NdisAllocateIoWorkItem),
    CORE(NdisQueueIoWorkItem),
    CORE(NdisFreeIoWorkItem),
    { "NdisRegisterDeviceEx", (PVOID)sysRegisterDeviceEx },
    { "NdisDeregisterDeviceEx", (PVOID)sysDeregisterDeviceEx },
    INIT_CORE(NdisMAllocatePort),
    INIT_CORE(NdisMFreePort),
#ifdef WKN6_TRACE
    { "NdisMGetBusData", (PVOID)sysTraceGetBusData },
#else
    CORE(NdisMGetBusData),
#endif
    CORE(NdisMSetBusData),
    INIT_CORE(NdisMRegisterScatterGatherDma),
    CORE(NdisMDeregisterScatterGatherDma),
    INIT_CORE(NdisMAllocateNetBufferSGList),
    CORE(NdisMFreeNetBufferSGList),
    INIT_CORE(NdisMRegisterInterruptEx),
    CORE(NdisMDeregisterInterruptEx),
    CORE(NdisMSynchronizeWithInterruptEx),
    CORE(NdisMIdleNotificationComplete),
    CORE(NdisMIdleNotificationConfirm),
    CORE(NdisGetDataBuffer),
    { "NdisMGetDmaAlignment", (PVOID)sysGetDmaAlignment },
    { "NdisMQueryAdapterInstanceName", (PVOID)sysQueryAdapterInstanceName },
    { "NdisGetRoutineAddress", (PVOID)sysGetRoutineAddress },
#ifdef WK6_PCI_HW
    /* Record 0118: PCI adapters (record 0112's names on route C). */
    CORE(NdisMQueueDpcEx),
    { "NdisMRegisterIoPortRange", (PVOID)Wk6SysRegisterIoPortRange },
    { "NdisMDeregisterIoPortRange", (PVOID)Wk6SysDeregisterIoPortRange },
    { "NdisMMapIoSpace", (PVOID)Wk6SysMapIoSpace },
    { "NdisMUnmapIoSpace", (PVOID)sysUnmapIoSpace },
    { "NdisMAllocateSharedMemory", (PVOID)Wk6SysAllocateSharedMemory },
    { "NdisMFreeSharedMemory", (PVOID)Wk6SysFreeSharedMemory },
    /* Record 0149: asynchronous shared memory, its own block. */
    { "NdisMAllocateSharedMemoryAsync", (PVOID)Wk6SysAllocateSharedMemoryAsync },
    { "NdisMAllocateSharedMemoryAsyncEx", (PVOID)Wk6SysAllocateSharedMemoryAsync },
    CORE(NdisAllocateRWLock),
    CORE(NdisFreeRWLock),
    CORE(NdisAcquireRWLockRead),
    CORE(NdisAcquireRWLockWrite),
    CORE(NdisReleaseRWLock),
    CORE(NdisGetProcessorInformationEx),
#endif
    { "NdisMInitializeTimer", (PVOID)sysInitializeTimer },
    { "NdisMSetTimer", (PVOID)sysSetNdis5Timer },
    { "NdisMSetPeriodicTimer", (PVOID)sysSetPeriodicTimer },
    { "NdisMCancelTimer", (PVOID)sysCancelNdis5Timer },
#ifdef WKN6_ROUTE_9X
    { "NdisInitializeTimer", (PVOID)sysInitializeNdisTimer },
    { "NdisSetTimer", (PVOID)sysSetNdis5Timer },
    { "NdisCancelTimer", (PVOID)sysCancelNdis5Timer },
#endif
    { "NdisCloseConfiguration", (PVOID)Wk6CloseConfiguration },
    { "NdisReadConfiguration", (PVOID)sysReadConfiguration },
    { "NdisWriteConfiguration", (PVOID)sysWriteConfiguration },
    { "NdisReadNetworkAddress", (PVOID)sysReadNetworkAddress },
    { "NdisOpenConfigurationKeyByName", (PVOID)sysOpenKeyByName },
    { "NdisOpenConfigurationKeyByIndex", (PVOID)sysOpenKeyByIndex },
    { "NdisMGetDeviceProperty", (PVOID)sysGetDeviceProperty },
    { "NdisMRemoveMiniport", (PVOID)sysRemoveMiniport },
    { "NdisWriteErrorLogEntry", (PVOID)sysWriteErrorLogEntry },
#ifdef WKN6_ROUTE_9X
    { "NdisInitializeString", (PVOID)sys9xInitializeString },
    { "NdisFreeString", (PVOID)sys9xFreeString },
    { "NdisStallExecution", (PVOID)sys9xStallExecution },
    { "NdisGetSharedDataAlignment", (PVOID)sysGetSharedDataAlignment },
#endif

    /* Record 0119, processor-counts amendment */
    { "NdisGetCurrentProcessorCounts", (PVOID)sysGetCurrentProcessorCounts },
    /* Record 0119, easy-names amendment: miniport-callable NDIS 6 names (wkn6nbl.c). */
    CORE(NdisActiveGroupCount),
    CORE(NdisMaxGroupCount),
    CORE(NdisGroupMaxProcessorCount),
    CORE(NdisGroupActiveProcessorCount),
    CORE(NdisGroupActiveProcessorMask),
    CORE(NdisSystemActiveProcessorCount),
    CORE(NdisCurrentGroupAndProcessor),
    CORE(NdisCurrentProcessorIndex),
    CORE(NdisProcessorNumberToIndex),
    CORE(NdisProcessorIndexToNumber),
    CORE(NdisGetProcessorInformation),
    CORE(NdisGetRssProcessorInformation),
    CORE(NdisGetHypervisorInfo),
    { "NdisFreeMemoryWithTag", (PVOID)sysFreeMemoryWithTag },
    { "NdisFreeMemoryWithTagPriority", (PVOID)sysFreeMemoryWithTagPriority },
    { "NdisSetPeriodicTimer", (PVOID)sysSetPeriodicTimer },
    CORE(NdisSetCoalescableTimerObject),
    CORE(NdisGetPoolFromNetBufferList),
    CORE(NdisGetPoolFromNetBuffer),
    CORE(NdisGetNetBufferListProtocolId),
    CORE(NdisQueryNetBufferPhysicalCount),
    CORE(NdisAdjustNetBufferCurrentMdl),
    CORE(NdisAdvanceNetBufferListDataStart),
    CORE(NdisRetreatNetBufferListDataStart),
#ifdef WKN6_ROUTE_9X
    { "NdisCompareAnsiString", (PVOID)sys9xCompareAnsiString },
    { "NdisCompareUnicodeString", (PVOID)sys9xCompareUnicodeString },
    { "NdisUpcaseUnicodeString", (PVOID)sys9xUpcaseUnicodeString },
#endif
    CORE(NdisAllocateNetBufferListContext),
    CORE(NdisFreeNetBufferListContext),
    CORE(NdisAllocateNetBufferMdlAndData),
    CORE(NdisCopySendNetBufferListInfo),
    CORE(NdisCopyReceiveNetBufferListInfo),
    CORE(NdisAllocateCloneOidRequest),
    CORE(NdisFreeCloneOidRequest),
    CORE(NdisAllocateGenericObject),
    CORE(NdisFreeGenericObject),
    CORE(NdisGetPacketFromNetBufferList),
    { "NdisDprAcquireReadWriteLock", (PVOID)sysDprAcquireReadWriteLock },
    { "NdisDprReleaseReadWriteLock", (PVOID)sysDprReleaseReadWriteLock },
    CORE(NdisMQueueDpc),
    CORE(NdisMRequestDpc),
    CORE(NdisMDirectOidRequestComplete),
    /* Record 0085, section 13: layer-owned interface registry. */
    CORE(NdisIfRegisterProvider),
    CORE(NdisIfDeregisterProvider),
    CORE(NdisIfRegisterInterface),
    CORE(NdisIfDeregisterInterface),
    CORE(NdisIfAllocateNetLuidIndex),
    CORE(NdisIfFreeNetLuidIndex),
    CORE(NdisIfGetInterfaceIndexFromNetLuid),
    CORE(NdisIfGetNetLuidFromInterfaceIndex),
    CORE(NdisIfAddIfStackEntry),
    CORE(NdisIfDeleteIfStackEntry),

    /* Record 0119, hard-names amendment. */
    CORE(NdisAllocateCloneNetBufferList),
    CORE(NdisFreeCloneNetBufferList),
    CORE(NdisAllocateFragmentNetBufferList),
    CORE(NdisFreeFragmentNetBufferList),
    CORE(NdisAllocateReassembledNetBufferList),
    CORE(NdisFreeReassembledNetBufferList),
    INIT_CORE(NdisBuildScatterGatherList),
    CORE(NdisFreeScatterGatherList),
    INIT_CORE(NdisMConfigMSIXTableEntry),
};
#undef CORE
#undef INIT_CORE

const unsigned long WkN6ExportsCount = sizeof(WkN6Exports) / sizeof(WkN6Exports[0]);

static int sysNameEqual(const char *a, const char *b)
{
    if (!a) return 0;
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int sysNdisModule(const char *name)
{
    const char *expected = "ndis.sys";
    unsigned char ch;
    if (!name) return 0;
    while ((ch = (unsigned char)*name++) != 0) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != *expected++) return 0;
    }
    return *expected == 0;
}

/* Only functions without layer-owned handles may reach native NDIS. */
static const char *const sysNativeNames[] = {
    "NdisAllocateMemory", "NdisAllocateMemoryWithTag", "NdisFreeMemory",
    "NdisAllocateSpinLock", "NdisFreeSpinLock", "NdisAcquireSpinLock",
    "NdisReleaseSpinLock", "NdisDprAcquireSpinLock", "NdisDprReleaseSpinLock",
#ifdef WKN6_ROUTE_9X
    "NdisGetCurrentProcessorCpuUsage",
#endif
    "NdisInitializeEvent", "NdisSetEvent", "NdisResetEvent", "NdisWaitEvent",
#ifndef WKN6_ROUTE_9X
    /* The 98 family's are the layer's own (record 0119, section 4.3). */
    "NdisInitializeString", "NdisFreeString", "NdisStallExecution",
#endif
    "NdisInitAnsiString", "NdisInitUnicodeString",
    "NdisAnsiStringToUnicodeString", "NdisUnicodeStringToAnsiString",
    "NdisEqualString", "NdisGetCurrentSystemTime",
    "NdisGetSystemUpTime", "NdisMSleep",
    "NdisOpenFile", "NdisCloseFile", "NdisMapFile", "NdisUnmapFile",
#ifndef WKN6_ROUTE_9X
    "NdisInitializeTimer", "NdisSetTimer", "NdisCancelTimer",
#endif
    /* NDIS 5 reader-writer locks on caller storage (record 0118). */
    "NdisInitializeReadWriteLock", "NdisAcquireReadWriteLock", "NdisReleaseReadWriteLock",
    /* Record 0119, section 4.3: exported by every system's NDIS, no handle. */
    "NdisSystemProcessorCount",
#ifndef WKN6_ROUTE_9X
    /* XP's and Server 2003's own answer; the layer's where 2000 lacks it. */
    "NdisGetSharedDataAlignment",
#endif
    /* Record 0085, section 13: caller-owned storage on both native routes. */
    "NdisInterlockedAddUlong",
    "NdisInterlockedDecrement",
    "NdisInterlockedIncrement",
    "NdisInterlockedInsertHeadList",
    "NdisInterlockedInsertTailList",
    "NdisInterlockedPopEntryList",
    "NdisInterlockedPushEntryList",
    "NdisInterlockedRemoveHeadList",
    "NdisScheduleWorkItem",
#ifndef WKN6_ROUTE_9X
    "NdisCompareAnsiString", "NdisCompareUnicodeString", "NdisUpcaseUnicodeString",
    /* Native NT uses the image's packet and MDL ABI. */
    "NDIS_BUFFER_TO_SPAN_PAGES",
    "NdisAdjustBufferLength",
    "NdisBufferLength",
    "NdisBufferVirtualAddress",
    "NdisGetBufferPhysicalArraySize",
    "NdisGetFirstBufferFromPacket",
    "NdisGetFirstBufferFromPacketSafe",
    "NdisGetPacketCancelId",
    "NdisPacketSize",
    "NdisQueryBuffer",
    "NdisQueryBufferOffset",
    "NdisQueryBufferSafe",
    "NdisSetPacketCancelId",
    "NdisUnchainBufferAtBack",
    "NdisUnchainBufferAtFront",
    "NdisAllocateBuffer",
    "NdisAllocateBufferPool",
    "NdisAllocatePacket",
    "NdisAllocatePacketPool",
    "NdisAllocatePacketPoolEx",
    "NdisDprAllocatePacket",
    "NdisDprAllocatePacketNonInterlocked",
    "NdisDprFreePacket",
    "NdisDprFreePacketNonInterlocked",
    "NdisFreeBuffer",
    "NdisFreeBufferPool",
    "NdisFreePacket",
    "NdisFreePacketPool",
    "NdisGetPoolFromPacket",
    "NdisPacketPoolUsage",
    "NdisSetPacketPoolProtocolId",
    "NdisInterlockedAddLargeInterger",
    "NdisCopyBuffer",
    "NdisCopyFromPacketToPacket",
    "NdisCopyFromPacketToPacketSafe",
    "NdisIMCopySendPerPacketInfo",
    "NdisIMCopySendCompletePerPacketInfo",
    "NdisIMGetCurrentPacketStack",
    "NdisGeneratePartialCancelId",
#endif
};

#ifdef WK6_INIT_TRACE
/* These entries still call the address supplied by the native NDIS resolver.
 * Signatures follow the Windows 2000 DDK's ndis.h. */
static VOID (__stdcall *sysNativeOpenFile)(PNDIS_STATUS, PVOID *, PUINT, PUNICODE_STRING, PHYSICAL_ADDRESS);
static VOID (__stdcall *sysNativeMapFile)(PNDIS_STATUS, PVOID *, PVOID);
static BOOLEAN (__stdcall *sysNativeWaitEvent)(PVOID, UINT);
static VOID (__stdcall *sysNativeInitializeString)(PUNICODE_STRING, PUCHAR);

static VOID __stdcall sysInitNdisOpenFile(PNDIS_STATUS status, PVOID *file, PUINT length,
    PUNICODE_STRING name, PHYSICAL_ADDRESS highest)
{
    WK6_INIT_ENTER("NdisOpenFile");
    sysNativeOpenFile(status, file, length, name, highest);
    WK6_INIT_RESULT("NdisOpenFile", *status);
}

static VOID __stdcall sysInitNdisMapFile(PNDIS_STATUS status, PVOID *buffer, PVOID file)
{
    WK6_INIT_ENTER("NdisMapFile");
    sysNativeMapFile(status, buffer, file);
    WK6_INIT_RESULT("NdisMapFile", *status);
}

static BOOLEAN __stdcall sysInitNdisWaitEvent(PVOID event, UINT ms)
{
    BOOLEAN ready;
    WK6_INIT_ENTER("NdisWaitEvent");
    ready = sysNativeWaitEvent(event, ms);
    WK6_INIT_RESULT("NdisWaitEvent", ready ? STATUS_SUCCESS : STATUS_TIMEOUT);
    return ready;
}

static VOID __stdcall sysInitNdisInitializeString(PUNICODE_STRING destination, PUCHAR source)
{
    WK6_INIT_ENTER("NdisInitializeString");
    sysNativeInitializeString(destination, source);
    if (destination->Buffer) WK6_TRACE_VALUE("ret NdisInitializeString present=", 1);
    else WK6_TRACE_VALUE("non-success NdisInitializeString present=", 0);
}
#endif

static PVOID sysResolveNative(const WKPB_RESOLVER *native, const char *module,
    const char *name, unsigned ordinal)
{
    unsigned long i;
    if (!native) return NULL;
    for (i = 0; i < native->Count; ++i)
        if (sysNameEqual(name, native->Table[i].Name)) return native->Table[i].Address;
    return native->Callback ? native->Callback(native->Context, module, name, ordinal) : NULL;
}

/* Record 0119, processor-counts amendment */
#ifndef WKN6_ROUTE_9X
static VOID sysBindProcessorCounts(const WKPB_RESOLVER *native, const char *module, const char *name)
{
    typedef ULONG (NTAPI *QUERY_INCREMENT)(VOID);
    UNICODE_STRING key;
    QUERY_INCREMENT queryIncrement;

    sysCounts = (WK6_PROCESSOR_COUNTS)sysResolveNative(native, module, name, 0);
    if (sysCounts) return;

    /* These names sort after the lookup's unsafe range (wkw120ask.h),
     * including on the 2000 kernels that lack the Ex routine. */
    RtlInitUnicodeString(&key, L"ExGetCurrentProcessorCounts");
    sysCounts = (WK6_PROCESSOR_COUNTS)MmGetSystemRoutineAddress(&key);
    if (sysCounts) return;
    RtlInitUnicodeString(&key, L"KeQueryTimeIncrement");
    queryIncrement = (QUERY_INCREMENT)MmGetSystemRoutineAddress(&key);
    sysCountsIncrement = queryIncrement ? queryIncrement() : 0;
}
#endif

/* Both functions must come from one provider. The loader pins the system
 * exports for this layer's lifetime. A later resolution cannot rebind them. */
static BOOLEAN sysBindDprLock(const WKPB_RESOLVER *native, const char *module)
{
    SYS_RW_ACQUIRE acquire;
    SYS_RW_RELEASE releaseLock;
    KIRQL old;
    BOOLEAN match;
#ifdef WKN6_ROUTE_9X
    if (!WkN6Sys9xNativeRwLock()) return FALSE;
#endif
    acquire = (SYS_RW_ACQUIRE)sysResolveNative(native, module, "NdisAcquireReadWriteLock", 0);
    releaseLock = (SYS_RW_RELEASE)sysResolveNative(native, module, "NdisReleaseReadWriteLock", 0);
    if (!acquire || !releaseLock) return FALSE;
#ifdef WKN6_ROUTE_9X
    /* The system's pair must be there (its initialize owns the storage),
     * but the route's own forms serve it (record 0119, amendment "Route B reader-writer and spin locks on the 98 family"). */
    acquire = sys9xAcquireReadWriteLock;
    releaseLock = sys9xReleaseReadWriteLock;
#endif
    Wk6Lock(&old);
    if (!sysRwAcquire) {
        sysRwAcquire = acquire;
        sysRwRelease = releaseLock;
    }
    match = sysRwAcquire == acquire && sysRwRelease == releaseLock;
    Wk6Unlock(old);
    return match;
}

static PVOID sysResolveImport(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    const WKPB_RESOLVER *native = context;
    unsigned long i;
    (void)ordinal;
    if (!name || !sysNdisModule(module)) return NULL;
    if ((sysNameEqual(name, "NdisDprAcquireReadWriteLock") || sysNameEqual(name, "NdisDprReleaseReadWriteLock")) &&
        !sysBindDprLock(native, module)) return NULL;
    /* Record 0119, processor-counts amendment */
#ifndef WKN6_ROUTE_9X
    if (sysNameEqual(name, "NdisGetCurrentProcessorCounts"))
        sysBindProcessorCounts(native, module, name);
    /* Question 1047: the system's free behind all three frees (sysFreeMemory). */
    if (native && !sysNativeFreeMemory && (sysNameEqual(name, "NdisFreeMemory") ||
        sysNameEqual(name, "NdisFreeMemoryWithTag") || sysNameEqual(name, "NdisFreeMemoryWithTagPriority") ||
        sysNameEqual(name, "NdisFreeString")))
        sysNativeFreeMemory = (SYS_NATIVE_FREE)sysResolveNative(native, module, "NdisFreeMemory", 0);
    if (sysNameEqual(name, "NdisGetCurrentProcessorCpuUsage")) {
        PVOID address = sysResolveNative(native, module, name, 0);
        return address ? address : (PVOID)sysGetCurrentProcessorCpuUsage;
    }
#endif
    for (i = 0; i < WkN6ExportsCount; ++i)
        if (sysNameEqual(name, WkN6Exports[i].Name)) return WkN6Exports[i].Address;
    if (!native) return NULL;
    for (i = 0; i < sizeof(sysNativeNames) / sizeof(sysNativeNames[0]); ++i)
        if (sysNameEqual(name, sysNativeNames[i])) break;
    if (i == sizeof(sysNativeNames) / sizeof(sysNativeNames[0])) return NULL;
#ifdef WKN6_ROUTE_9X
    if (sysNameEqual(name, "NdisAllocateMemoryWithTag")) return (PVOID)sys9xAllocateMemoryWithTag;
    if (sysNameEqual(name, "NdisFreeMemory")) return (PVOID)sysFreeMemory;
#else
    if (sysNameEqual(name, "NdisFreeMemory")) return sysNativeFreeMemory ? (PVOID)sysFreeMemory : NULL;
#endif
    {
        PVOID address = sysResolveNative(native, module, name, ordinal);
#ifndef WKN6_ROUTE_9X
        if (!address && sysNameEqual(name, "NdisGetSharedDataAlignment"))
            return (PVOID)sysGetSharedDataAlignment;
        if (!address) address = sysNativeAbsent(name);
#endif
#ifdef WKN6_ROUTE_9X
        if (address && sysNameEqual(name, "NdisAllocateMemory")) {
            sys9xNativeAllocate = (SYS9X_ALLOCATE_MEMORY)address;
            return (PVOID)sys9xAllocateMemory;
        }
        if (address && sysNameEqual(name, "NdisMSleep")) {
            sys9xNativeSleep = (VOID (__stdcall *)(ULONG))address;
            return (PVOID)sys9xSleep;
        }
        /* 98 SE's and Me's native pair does not raise (route B lock
         * amendment). The first edition's supplement pair already does. */
        /* Every 98 edition's native pair is a no-op (record 0119, amendment "Route B reader-writer and spin locks on the 98 family"). */
        if (address && sysNameEqual(name, "NdisAcquireSpinLock")) return (PVOID)sys9xAcquireSpinLock;
        if (address && sysNameEqual(name, "NdisReleaseSpinLock")) return (PVOID)sys9xReleaseSpinLock;
        if (address && WkN6Sys9xNativeRwLock()) {
            if (sysNameEqual(name, "NdisAcquireReadWriteLock")) return (PVOID)sys9xAcquireReadWriteLock;
            if (sysNameEqual(name, "NdisReleaseReadWriteLock")) return (PVOID)sys9xReleaseReadWriteLock;
        }
#endif
#ifdef WK6_INIT_TRACE
        if (address && sysNameEqual(name, "NdisOpenFile")) {
            sysNativeOpenFile = address;
            return (PVOID)sysInitNdisOpenFile;
        }
        if (address && sysNameEqual(name, "NdisMapFile")) {
            sysNativeMapFile = address;
            return (PVOID)sysInitNdisMapFile;
        }
        if (address && sysNameEqual(name, "NdisWaitEvent")) {
            sysNativeWaitEvent = address;
            return (PVOID)sysInitNdisWaitEvent;
        }
        if (address && sysNameEqual(name, "NdisInitializeString")) {
            sysNativeInitializeString = address;
            return (PVOID)sysInitNdisInitializeString;
        }
#endif
        return address;
    }
}

/* The loader makes a preflight pass over this image's named NDIS.SYS
 * imports (on either PE width). Install just one NDIS resolver for it:
 * this resolver on success, or the loader's ordinary resolver otherwise. */
int WkN6SysSelectResolver(const char *const *names, unsigned count,
    const WKPB_RESOLVER *native, WKPB_RESOLVER *resolver)
{
    unsigned i;
    for (i = 0; i < count; ++i)
        if (sysNameEqual(names[i], "NdisMRegisterMiniportDriver")) {
            resolver->Module = NULL;
            resolver->Table = NULL;
            resolver->Count = 0;
            resolver->Callback = sysResolveImport;
            resolver->Context = (PVOID)native;
            return 1;
        }
    return 0;
}
