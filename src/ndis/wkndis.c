/* WKNDIS.SYS, the NDIS 5 miniport host (design record 0030, sections 3.2 to
 * 3.5 and 3.9): the NDIS names an NDIS 5.0 miniport imports, the WDM driver
 * object NDIS 5 owns for it (AddDevice, start, surprise removal, removal),
 * and the host interface its translators claim adapters through. A library
 * of the WDM surface both backends give, loaded by each as the module
 * "ndis.sys"; the pure rules are ndispure.c's.
 *
 * Each adapter has one work loop (section 3.4): every call into the
 * miniport but initialize, halt, transfer, PnP event and shutdown is made
 * by it, one at a time (records 0030 and 0043); completions, indications,
 * timers and translator calls are queued to it.
 * Handles are admitted through registries: the miniport's by the adapter's
 * address among those live, a translator's by its instance and claim
 * generation. Each operation keeps its owner and the reset generation it
 * was given under; a withdrawal settles every one before the halt.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndis.h"
#include "wkndishw.h"
#include "wkndisnode.h"
#include "wkndwpa.h"
#include "wkn6routea.h"
#include "wknwpa.h"
#include "ndis51.h"
#include <stdarg.h>
#include "wknpacketsafe.h"
#include "../kernel/wkcc.h"
#include "../kernel/wkx86interlock.h"

/* Record 0043, section 3.1: WINWDM supplies this on both backends;
 * the Windows 2000 DDK does not declare it. */
NTKERNELAPI ULONG NTAPI KeGetRecommendedSharedDataAlignment(VOID);
#include "../include/wkvercap.h"

/* The Windows 2000 headers map the call to ExfInterlockedInsertHeadList, a name
 * NT 3.x does not export; the original, in every NT, is the one imported (the
 * same as portcls_x86.h does for ExInterlockedAddUlong). */
#ifdef ExInterlockedInsertHeadList
#undef ExInterlockedInsertHeadList
NTKERNELAPI PLIST_ENTRY NTAPI ExInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock);
#endif

#define TAG 0x53444E57UL                 /* "WNDS" */
#ifndef NDISAPI
#define NDISAPI __stdcall
#endif
#define OID_GEN_CURRENT_PACKET_FILTER 0x0001010EUL
#define OID_GEN_CURRENT_LOOKAHEAD     0x0001010FUL
#define OID_802_3_PERMANENT_ADDRESS   0x01010101UL
#define OID_802_3_MULTICAST_LIST      0x01010103UL
#define NDIS_ATTRIBUTE_IGNORE_PACKET_TIMEOUT  0x01UL
#define NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT 0x02UL
#define NDIS_ATTRIBUTE_DESERIALIZE    0x20UL
#define NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK 0x80UL   /* the Windows XP DDK's ndis.h */

typedef WKN_STATUS (NDISAPI *INITIALIZE)(WKN_STATUS *openError, PUINT selected, int *media, UINT count,
    PVOID handle, PVOID configuration);
typedef VOID (NDISAPI *HALT)(PVOID context);
typedef WKN_STATUS (NDISAPI *SEND)(PVOID context, WKN_PACKET *packet, UINT flags);
/* The XP DDK's ndis.h adds this handler to the 5.1 characteristics. */
typedef VOID (NDISAPI *CANCELSEND)(PVOID context, PVOID id);
typedef VOID (NDISAPI *SENDPACKETS)(PVOID context, WKN_PACKET **packets, UINT count);
typedef WKN_STATUS (NDISAPI *INFORMATION)(PVOID context, ULONG oid, PVOID buffer, ULONG length,
    PULONG done, PULONG needed);
typedef BOOLEAN (NDISAPI *CHECKFORHANG)(PVOID context);
typedef WKN_STATUS (NDISAPI *RESET)(PBOOLEAN addressing, PVOID context);
typedef VOID (NDISAPI *RETURNPACKET)(PVOID context, WKN_PACKET *packet);
typedef WKN_STATUS (NDISAPI *TRANSFERDATA)(WKN_PACKET *packet, PUINT transferred, PVOID context, PVOID receiveContext,
    UINT offset, UINT bytes);
typedef VOID (NDISAPI *TIMERFUNCTION)(PVOID s1, PVOID context, PVOID s2, PVOID s3);

/* The translator instances, kept apart from the adapters so that an
 * instance outlives the adapter it held (question 208). */
enum { IN_FREE, IN_UNBOUND, IN_BOUND, IN_WITHDRAWING, IN_ORPHAN, IN_RELEASING, IN_RETURNING };
typedef struct {
    int Id;
    UCHAR State;
    ULONG Generation;                    /* of the handle it holds; a new claim, withdrawal or release moves it */
    WKN_CLIENT Client;
    WKN_ADAPTER *Adapter;                /* bound, or being withdrawn */
    WKN_ADAPTER *PendingReturn;          /* given back by address while its withdrawal finishes */
    LONG Calls;                          /* callbacks to it running */
} INSTANCE;

static KSPIN_LOCK hostLock;              /* drivers, claims, instances, the registry of live adapters */
static WKN_DRIVER *drivers;
static WKN_CLAIMS claims;
static WKN_ADAPTER *slotAdapter[WKN_MAX_ADAPTERS];
static WKN_ADAPTER *live[WKN_LIVE_MAX];
static INSTANCE instances[WKN_MAX_INSTANCES];
static PDEVICE_OBJECT anchorDevice;
static BOOLEAN started;
static WK_X86_INTERLOCK interlockMode;

static const WKN_HOST_INTERFACE hostInterface;
static WKN_ADAPTER *enterMiniport(PVOID handle);
static void exitMiniport(WKN_ADAPTER *a);
PVOID NDISAPI NdisGetPacketCancelId(WKN_PACKET *packet);
VOID NDISAPI NdisSetPacketCancelId(WKN_PACKET *packet, PVOID id);

static void zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }
static void copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }

static void startOnce(void)
{
    if (started) return;
    started = TRUE;
    KeInitializeSpinLock(&hostLock);
    WkNdisClaimsInit(&claims);
}

/* The host's devices (record 0030, section 3.4f): every device the host makes
 * on a miniport's driver object (an adapter's FDO, a control, the anchor, a
 * Windows 95 node) is recorded from its making until its backend reports its
 * deletion done (WkNdisDeviceDeleted), and once the host has asked for its
 * deletion it is retiring. A device can outlive that request: WDMHOST.SYS
 * holds the deletion of one with a filter still attached above it
 * (src/host/hbus.c), and a file open on a device keeps its object. A request
 * that reaches such a device through its driver object's dispatch, the
 * host's or the route A layer's, is the host's to answer, never a vendor's.
 * A record is kept past the report while files opened through the host's
 * dispatch are open on the device, so that their closes are still the
 * host's. Records are kept apart from the devices, so that the report can
 * come after the device's memory has gone. A backend that has not said it
 * reports (an older one) gets no record made: the route A layer then does
 * not bind (wkn6routea.c). */
typedef struct HOST_DEVICE {
    struct HOST_DEVICE *Next;
    PDEVICE_OBJECT Device;
    LONG Opens;                          /* files open on it through the host */
    BOOLEAN Retiring;                    /* its deletion asked */
    BOOLEAN Ending;                      /* the kernel's deletion under way */
    BOOLEAN Deleted;                     /* its deletion reported, files still open */
} HOST_DEVICE;

static HOST_DEVICE *hostDevices;         /* newest first, under hostLock */
static BOOLEAN deletionReported;

/* The first word of the extension of a control or an adapter's FDO whose
 * deletion the host has asked, written just before it: the device's record
 * stops answering at the backend's token, before the kernel's deletion, and
 * a request the kernel admitted before that deletion can still be
 * dispatched after the token. Its object, and so the word, lasts while the
 * request holds it, and a device made later at the address starts with its
 * extension zeroed. The route A layer asks for it (WkNdisHostRetired) before
 * it gives a device to a vendor's entry (section 3.4f). Neither 0 (an
 * adapter's NullValue), a control's mark nor the anchor's signature. */
#define WKN_RETIRED_STAMP 0x44525452UL   /* "RTRD" */

static void stampRetired(PDEVICE_OBJECT device)
{
    if (device->DeviceExtension) *(WKN_U32 *)device->DeviceExtension = WKN_RETIRED_STAMP;
}

/* The newest record of a device, a deleted one included while files are
 * open on it. A record whose deletion the backend has begun (ending) with
 * no file open answers for nothing: the kernel's deletion follows at once,
 * and another driver's device may be made at the address before the report
 * comes (section 3.4f). */
static HOST_DEVICE *findHostLocked(PDEVICE_OBJECT device)
{
    HOST_DEVICE *h;
    for (h = hostDevices; h && (h->Device != device || (h->Ending && !h->Opens)); h = h->Next) ;
    return h;
}

BOOLEAN WkNdisTrackDevice(PDEVICE_OBJECT device)
{
    HOST_DEVICE *h;
    KIRQL old;
    if (!deletionReported) return TRUE;
    h = ExAllocatePoolWithTag(NonPagedPool, sizeof(*h), TAG);
    if (!h) return FALSE;
    zero(h, sizeof(*h));
    h->Device = device;
    KeAcquireSpinLock(&hostLock, &old);
    h->Next = hostDevices;
    hostDevices = h;
    KeReleaseSpinLock(&hostLock, old);
    return TRUE;
}

/* Called with the host's lock held. */
static void retireHostLocked(PDEVICE_OBJECT device)
{
    HOST_DEVICE *h = findHostLocked(device);
    if (h) h->Retiring = TRUE;
}

static void retireHostDevice(PDEVICE_OBJECT device)
{
    KIRQL old;
    if (!started) return;
    KeAcquireSpinLock(&hostLock, &old);
    retireHostLocked(device);
    KeReleaseSpinLock(&hostLock, old);
}

VOID WkNdisDeleteHostDevice(PDEVICE_OBJECT device)
{
    retireHostDevice(device);
    IoDeleteDevice(device);
}

/* Called with the host's lock held; frees nothing. */
static HOST_DEVICE *unlinkHostLocked(HOST_DEVICE *gone)
{
    HOST_DEVICE **link;
    for (link = &hostDevices; *link && *link != gone; link = &(*link)->Next) ;
    if (*link) *link = gone->Next;
    return gone;
}

/* The backend's question, asked just before the kernel deletes a device,
 * while its address is still that device's (WDMHOST.SYS, before the
 * kernel's IoDeleteDevice; WINWDM.386, at a device object's last
 * reference): the record of the device, if the host owns it and has asked
 * for its deletion, now ending, as the token of its report; NULL for any
 * other device. Taken once: a device made at the address later, the host's
 * or another driver's, never gets this record, so that a report delayed
 * past a reuse of the address ends only the device it was taken for. */
PVOID NTAPI WkNdisDeviceDeleting(PDEVICE_OBJECT device)
{
    HOST_DEVICE *h, *found = NULL;
    KIRQL old;
    if (!device || !started) return NULL;
    KeAcquireSpinLock(&hostLock, &old);
    for (h = hostDevices; h; h = h->Next)
        if (h->Device == device && h->Retiring && !h->Ending) {
            found = h;
            break;
        }
    if (found) found->Ending = TRUE;
    KeReleaseSpinLock(&hostLock, old);
    return found;
}

/* The backend's report that the deletion of the device whose token
 * WkNdisDeviceDeleting gave is done: its record goes, kept while files
 * opened through the host are open on it. NULL, once, after the backend
 * has loaded the host: it reports. A token that is no record of the host's
 * ends nothing. Never called with the host's lock held, since the host
 * deletes and detaches devices outside it. */
VOID NTAPI WkNdisDeviceDeleted(PVOID token)
{
    HOST_DEVICE *h;
    KIRQL old;
    if (!token) {
        startOnce();
        deletionReported = TRUE;
        return;
    }
    if (!started) return;
    KeAcquireSpinLock(&hostLock, &old);
    for (h = hostDevices; h && h != token; h = h->Next) ;
    if (h && h->Ending && !h->Deleted) {
        h->Deleted = TRUE;
        if (!h->Opens) unlinkHostLocked(h);
        else h = NULL;
    } else {
        h = NULL;
    }
    KeReleaseSpinLock(&hostLock, old);
    if (h) ExFreePool(h);
}

/* A file's open and close through the host's dispatch on one of its devices:
 * admitted and counted in one hold of the host's lock before the open is
 * passed on, so that a deletion meanwhile keeps the record for its close,
 * and given back when the open fails at once. FALSE, nothing counted, when
 * the host records its devices and this one is retiring or its record has
 * gone: the open is then refused, so that no file is opened on a host
 * device without its count. An open that pends and fails later leaves its
 * count, and the record stays: a leak, never a request given to a vendor. */
static BOOLEAN hostFileOpening(PDEVICE_OBJECT device, PIRP irp)
{
    HOST_DEVICE *h;
    KIRQL old;
    BOOLEAN admitted = TRUE;
    if (!started || !deletionReported) return TRUE;
    KeAcquireSpinLock(&hostLock, &old);
    h = findHostLocked(device);
    if (!h || h->Retiring) admitted = FALSE;
    else if (IoGetCurrentIrpStackLocation(irp)->FileObject) ++h->Opens;
    KeReleaseSpinLock(&hostLock, old);
    return admitted;
}

static void fileOpenFailed(PDEVICE_OBJECT device);

static void hostFileGone(PDEVICE_OBJECT device, PIRP irp)
{
    HOST_DEVICE *h;
    KIRQL old;
    if (!started || !IoGetCurrentIrpStackLocation(irp)->FileObject) return;
    KeAcquireSpinLock(&hostLock, &old);
    h = findHostLocked(device);
    if (h && h->Opens && !--h->Opens && h->Deleted) unlinkHostLocked(h);
    else h = NULL;
    KeReleaseSpinLock(&hostLock, old);
    if (h) ExFreePool(h);
}

/* An open counted by hostFileOpening that failed at once: no file. */
static void fileOpenFailed(PDEVICE_OBJECT device)
{
    HOST_DEVICE *h;
    KIRQL old;
    KeAcquireSpinLock(&hostLock, &old);
    h = findHostLocked(device);
    if (h && h->Opens && !--h->Opens && h->Deleted) unlinkHostLocked(h);
    else h = NULL;
    KeReleaseSpinLock(&hostLock, old);
    if (h) ExFreePool(h);
}

/* The maximum reported level (record 0006, section 13): NdisMaxLevel, a
 * REG_DWORD in the key the host gives a library as its
 * registry path: the driver host's service key on NT, WINWDM.386's key on
 * Windows 95 and 3.x, which it fills from SYSTEM.INI. An NDIS 6 setting
 * is the level the NDIS 6 layer reports (its route A version and the
 * NdisVersion keyword of the layer's configuration handles); the NDIS 5
 * miniports this host serves are told 5.1 then, the most it serves, so
 * that none takes an NDIS 6 branch it cannot be given (design record 0117,
 * section 4). All settings are ignored
 * with the host's other level settings when IgnoreLevels is 1 there. A
 * value that is no NDIS level, or above the level implemented, is ignored
 * and logged. */
static unsigned reportedLevel = WKN_NDIS_IMPLEMENTED;
static unsigned acceptedLevel = WKN_NDIS_ACCEPTED;
static unsigned routeVersion;

unsigned WkNdisReported(void) { return reportedLevel; }
/* The highest version NdisMRegisterMiniport takes: WKN_NDIS_ACCEPTED lowered by the setting. */
unsigned WkNdisAccepted(void) { return acceptedLevel; }

/* 1 and *value for a REG_DWORD, 0 when the value is not there, -1 when it is of another type. */
static int readDword(HANDLE key, PCWSTR text, ULONG *value)
{
    UNICODE_STRING name;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    ULONG got = 0;
    NTSTATUS s;
    RtlInitUnicodeString(&name, text);
    s = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &got);
    if (s == STATUS_OBJECT_NAME_NOT_FOUND) return 0;
    if (s != STATUS_SUCCESS && s != STATUS_BUFFER_OVERFLOW) return -1;
    if (s != STATUS_SUCCESS || info->Type != REG_DWORD || info->DataLength != sizeof(ULONG)) return -1;
    *value = *(PULONG)info->Data;
    return 1;
}

static BOOLEAN bootLevelsSet;
static ULONG bootCap, bootIgnore;

/* Private to the Win95 loader. Even a snapshot with no cap bypasses the
 * hosted registry, which may still hold a value from the previous boot. */
VOID NTAPI WkNdisSetBootLevels(ULONG cap, ULONG ignore)
{
    bootLevelsSet = TRUE;
    bootCap = cap;
    bootIgnore = ignore;
}

static void applyCap(int found, ULONG value, ULONG ignore)
{
    unsigned notes, unused;
    int have = found == 1;
    if (found && ignore == 1) {
        DbgPrint("wkndis: NdisMaxLevel ignored (IgnoreLevels)\n");
        have = FALSE;
    }
    routeVersion = have ? WkVerCapNdis6Level(value) : 0;
    if (routeVersion) {
        reportedLevel = WKN_NDIS_IMPLEMENTED;
        acceptedLevel = WKN_NDIS_ACCEPTED;
        return;
    }
    reportedLevel = WkVerCapApply(WKVC_NDIS, WKN_NDIS_IMPLEMENTED, have, value, &unused);
    acceptedLevel = WkVerCapApply(WKVC_NDIS, WKN_NDIS_ACCEPTED, have, value, &notes);
    if (notes & WKVC_NOTE_NOT_UNDERSTOOD) DbgPrint("wkndis: NdisMaxLevel %lx is not a supported NDIS level, ignored\n", value);
    if (notes & WKVC_NOTE_ABOVE)
        DbgPrint("wkndis: NdisMaxLevel %s is above the NDIS level implemented (%s), ignored\n",
                 WkVerCapName(WKVC_NDIS, value), WkVerCapName(WKVC_NDIS, WKN_NDIS_ACCEPTED));
    if (notes & WKVC_NOTE_LOWERED)
        DbgPrint("wkndis: maximum reported NDIS level %s (NdisMaxLevel)\n", WkVerCapName(WKVC_NDIS, acceptedLevel));
}

static void readCap(PUNICODE_STRING path)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE key;
    ULONG value = 0, ignore = 0;
    int found;
    NTSTATUS status;
    reportedLevel = WKN_NDIS_IMPLEMENTED;
    acceptedLevel = WKN_NDIS_ACCEPTED;
    routeVersion = 0;
    if (!path || !path->Buffer) return;
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_ALL_ACCESS, &oa);
    if (!NT_SUCCESS(status)) {
        DbgPrint("wkndis: cannot open NdisMaxLevel key (%08lx)\n", (unsigned long)(unsigned int)status);
        return;
    }
    found = readDword(key, L"NdisMaxLevel", &value);
    if (found == -1) DbgPrint("wkndis: NdisMaxLevel is not a REG_DWORD, ignored\n");
    if (found && readDword(key, L"IgnoreLevels", &ignore) != 1) ignore = 0;
    ZwClose(key);
    applyCap(found, value, ignore);
}

typedef PVOID (NTAPI *LOG_ALLOCATE)(PVOID, UCHAR);
typedef VOID (NTAPI *LOG_WRITE)(PVOID);
static LOG_ALLOCATE logAllocate;
static LOG_WRITE logWrite;

typedef BOOLEAN (NTAPI *SET_TIMER_EX)(PKTIMER, LARGE_INTEGER, LONG, PKDPC);
static SET_TIMER_EX setTimerEx;

static void initPeriodicTimer(void)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, L"KeSetTimerEx");
    setTimerEx = (SET_TIMER_EX)MmGetSystemRoutineAddress(&name);
}

static void initErrorLog(void)
{
    UNICODE_STRING name;
    logAllocate = NULL;
    logWrite = NULL;
    /* The NT host provides PsGetVersion even on NT 3.x. The VMM does not
     * provide it, and its error-log exports only write to the debug port. */
    RtlInitUnicodeString(&name, L"PsGetVersion");
    if (!MmGetSystemRoutineAddress(&name)) return;
    RtlInitUnicodeString(&name, L"IoAllocateErrorLogEntry");
    logAllocate = (LOG_ALLOCATE)MmGetSystemRoutineAddress(&name);
    RtlInitUnicodeString(&name, L"IoWriteErrorLogEntry");
    logWrite = (LOG_WRITE)MmGetSystemRoutineAddress(&name);
}

UINT NDISAPI NdisSystemProcessorCount(void);

static NTSTATUS initializeInterlock(void)
{
    static BOOLEAN checked;

    if (!checked) {
        interlockMode = WkX86InterlockMode(WkCcHasXadd(), NdisSystemProcessorCount());
        checked = TRUE;
        if (interlockMode == WK_X86_INTERLOCK_REFUSE)
            DbgPrint("host: interlocked operation on a multiprocessor 386 not supported\n");
    }
    return interlockMode == WK_X86_INTERLOCK_REFUSE ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
}

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
    NTSTATUS status = initializeInterlock();
    if (!NT_SUCCESS(status)) return status;
    startOnce();
    initErrorLog();
    initPeriodicTimer();
    if (bootLevelsSet) {
        bootLevelsSet = FALSE;
        applyCap(bootCap != 0, bootCap, bootIgnore);
    } else {
        readCap(path);
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NTSTATUS status = initializeInterlock();
    (void)driver; (void)path;
    if (!NT_SUCCESS(status)) return status;
    startOnce();
    initPeriodicTimer();
    return STATUS_SUCCESS;
}

static void sleepMs(ULONG ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &d);
}

/* ------------------------------------------------------------ memory, locks */

/* Contiguous and noncached memory (NDIS_MEMORY_CONTIGUOUS 1, NDIS_MEMORY_NONCACHED
 * 2) are not given: a USB adapter's miniport asks for neither, and nothing is
 * handed out that is not what was asked. */
WKN_STATUS NDISAPI NdisAllocateMemory(PVOID *address, UINT length, UINT flags, PHYSICAL_ADDRESS highest)
{
    (void)highest;
    *address = NULL;
    if (flags & 3) return WKN_FAILURE;
    *address = ExAllocatePoolWithTag(NonPagedPool, length, TAG);
    return *address ? WKN_SUCCESS : WKN_RESOURCES;
}

WKN_STATUS NDISAPI NdisAllocateMemoryWithTag(PVOID *address, UINT length, ULONG tag)
{
    *address = ExAllocatePoolWithTag(NonPagedPool, length, tag);
    return *address ? WKN_SUCCESS : WKN_FAILURE;        /* the DDK: NDIS_STATUS_FAILURE */
}

VOID NDISAPI NdisFreeMemory(PVOID address, UINT length, UINT flags)
{
    (void)length; (void)flags;
    if (address) ExFreePool(address);
}

VOID NDISAPI NdisAllocateSpinLock(WKN_SPIN_LOCK *l) { KeInitializeSpinLock((PKSPIN_LOCK)&l->SpinLock); }
VOID NDISAPI NdisFreeSpinLock(WKN_SPIN_LOCK *l) { (void)l; }
VOID NDISAPI NdisAcquireSpinLock(WKN_SPIN_LOCK *l)
{
    KIRQL old;
    KeAcquireSpinLock((PKSPIN_LOCK)&l->SpinLock, &old);
    l->OldIrql = old;
}
VOID NDISAPI NdisReleaseSpinLock(WKN_SPIN_LOCK *l) { KeReleaseSpinLock((PKSPIN_LOCK)&l->SpinLock, l->OldIrql); }
VOID NDISAPI NdisDprAcquireSpinLock(WKN_SPIN_LOCK *l)
{
    KeAcquireSpinLockAtDpcLevel((PKSPIN_LOCK)&l->SpinLock);
    l->OldIrql = DISPATCH_LEVEL;
}
VOID NDISAPI NdisDprReleaseSpinLock(WKN_SPIN_LOCK *l) { KeReleaseSpinLockFromDpcLevel((PKSPIN_LOCK)&l->SpinLock); }

/* The system's processors: KeNumberProcessors, a CCHAR exported by NT 3.1
 * to 4.0 and by WINWDM, read through its import slot as the other images
 * do (kernel/pci_bus.c): the Windows 2000 DDK declares it as that slot,
 * other compilers name the slot itself. */
#ifdef _MSC_VER
#define processorCount KeNumberProcessors
#else
extern const CCHAR * const processorCount __asm__("__imp__KeNumberProcessors");
#endif
UINT NDISAPI NdisSystemProcessorCount(void) { return (UINT)(UCHAR)*processorCount; }

/* Record 0043, sections 3.1 and 3.3: report the complete connectionless
 * interface, lowered to 5.0 by the maximum reported level when set. */
UINT NDISAPI NdisGetVersion(void) { return (UINT)WkVerCapNdisApi(WkNdisReported()); }

/* ------------------------------------------------------------ time, events, work items, strings
 *
 * The services an NDIS 4.0 or 5.0 miniport of the Windows 98 and 2000 era
 * imports besides the ones the first measures held (record 0030, section
 * 3.4, "The services"): each over the kernel names every host provides. */

/* The system time in 100 nanosecond units since 1601, as NDIS 4.0 and later
 * give it; the Windows 2000 DDK declares KeQuerySystemTime as the kernel's
 * exported function, which NT 3.1 to 4.0 and WINWDM's VMM image all provide. */
VOID NDISAPI NdisGetCurrentSystemTime(PLARGE_INTEGER time)
{
    KeQuerySystemTime(time);
}

/* Milliseconds since the system started, as the tick count and the tick's
 * length give them (KeTickCount is exported by NT 3.1 to 4.0 and supplied
 * by WINWDM on every host). */
VOID NDISAPI NdisGetSystemUpTime(PULONG milliseconds)
{
    LARGE_INTEGER ticks;
    KeQueryTickCount(&ticks);
    *milliseconds = (ULONG)WkDiagMilliseconds((ULONGLONG)ticks.QuadPart * KeQueryTimeIncrement());
}

/* The interlocked pair: the Windows 98 binary-compatible NDIS exports them,
 * and they return the new value, as InterlockedIncrement does. A locked add
 * on the variable itself, so that it stays atomic beside a miniport's own
 * interlocked operations on it. */
static LONG atomicAdd(PLONG p, LONG v)
{
    return WkX86Add(interlockMode, p, v);
}

ULONG NDISAPI NdisInterlockedIncrement(PLONG addend) { return (ULONG)atomicAdd(addend, 1); }
ULONG NDISAPI NdisInterlockedDecrement(PLONG addend) { return (ULONG)atomicAdd(addend, -1); }

/* The executive's own interlocked insert, as the DDK macro is: it may be
 * called at any IRQL, an interrupt service routine included, which
 * NdisAcquireSpinLock (DISPATCH_LEVEL or below) could not allow. It gives
 * back the entry that was first (NULL when the list was empty). */
PLIST_ENTRY NDISAPI NdisInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, WKN_SPIN_LOCK *lock)
{
    return ExInterlockedInsertHeadList(head, entry, (PKSPIN_LOCK)&lock->SpinLock);
}

/* Record 0043, section 3.2: retained for the orderly system power IRP;
 * admission keeps the adapter alive through registration. */
VOID NDISAPI NdisMRegisterAdapterShutdownHandler(PVOID handle, PVOID context, PVOID handler)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    a->ShutdownHandler = handler;
    a->ShutdownContext = context;
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

/* Record 0043, section 3.2: a deregistration removes the fallback. */
VOID NDISAPI NdisMDeregisterAdapterShutdownHandler(PVOID handle)
{
    NdisMRegisterAdapterShutdownHandler(handle, NULL, NULL);
}

/* NDIS_EVENT is a notification event: set stays set until reset. A wait of
 * zero milliseconds is a wait without end, as NDIS has it. */
typedef struct { KEVENT Event; } WKN_NDIS_EVENT;

VOID NDISAPI NdisInitializeEvent(WKN_NDIS_EVENT *e) { KeInitializeEvent(&e->Event, NotificationEvent, FALSE); }
VOID NDISAPI NdisSetEvent(WKN_NDIS_EVENT *e) { KeSetEvent(&e->Event, 0, FALSE); }
VOID NDISAPI NdisResetEvent(WKN_NDIS_EVENT *e) { KeClearEvent(&e->Event); }

BOOLEAN NDISAPI NdisWaitEvent(WKN_NDIS_EVENT *e, UINT milliseconds)
{
    LARGE_INTEGER due;
    NTSTATUS status;
    if (milliseconds) {
        due.QuadPart = -(LONGLONG)milliseconds * 10000;
        status = KeWaitForSingleObject(&e->Event, Executive, KernelMode, FALSE, &due);
    } else {
        status = KeWaitForSingleObject(&e->Event, Executive, KernelMode, FALSE, NULL);
    }
    return status == STATUS_SUCCESS;
}

/* NDIS_WORK_ITEM: the miniport's routine, run once at PASSIVE_LEVEL on a
 * system worker thread, the kernel's work item kept in the item's reserved
 * bytes. Nothing of the item is touched after the routine is called, so the
 * routine may free it. */
typedef struct _WKN_NDIS_WORK_ITEM {
    PVOID Context;
    VOID (NDISAPI *Routine)(struct _WKN_NDIS_WORK_ITEM *item, PVOID context);
    UCHAR Reserved[8 * sizeof(PVOID)];
} WKN_NDIS_WORK_ITEM;

static VOID NTAPI workItemThunk(PVOID parameter)
{
    WKN_NDIS_WORK_ITEM *item = parameter;
    VOID (NDISAPI *routine)(struct _WKN_NDIS_WORK_ITEM *, PVOID) = item->Routine;
    PVOID context = item->Context;
    routine(item, context);
}

WKN_STATUS NDISAPI NdisScheduleWorkItem(WKN_NDIS_WORK_ITEM *item)
{
    PWORK_QUEUE_ITEM queued = (PWORK_QUEUE_ITEM)item->Reserved;
    ExInitializeWorkItem(queued, workItemThunk, item);
    ExQueueWorkItem(queued, DelayedWorkQueue);
    return WKN_SUCCESS;
}

VOID NDISAPI NdisInitUnicodeString(PUNICODE_STRING destination, PCWSTR source)
{
    RtlInitUnicodeString(destination, source);
}

/* A string of the caller's 8-bit text made wide by the system's own
 * conversion (its ANSI character set on NT; the 7-bit range on WINWDM's VMM
 * image, which has no other), in non-paged memory that NdisFreeString
 * (NdisFreeMemory) frees; empty when the memory is not given or the text is
 * too long for a string. */
VOID NDISAPI NdisInitializeString(PUNICODE_STRING destination, PUCHAR source)
{
    ANSI_STRING ansi;
    ULONG bytes;
    destination->Length = destination->MaximumLength = 0;
    destination->Buffer = NULL;
    RtlInitAnsiString(&ansi, (PCSZ)source);
    bytes = (ULONG)ansi.Length * sizeof(WCHAR) + sizeof(WCHAR);
    if (bytes > 0xFFFE) return;
    destination->Buffer = ExAllocatePoolWithTag(NonPagedPool, bytes, TAG);
    if (!destination->Buffer) return;
    destination->MaximumLength = (USHORT)bytes;
    if (!NT_SUCCESS(RtlAnsiStringToUnicodeString(destination, &ansi, FALSE))) {
        ExFreePool(destination->Buffer);
        destination->Buffer = NULL;
        destination->Length = destination->MaximumLength = 0;
    }
}

VOID NDISAPI NdisMSleep(ULONG microseconds)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)microseconds * 10;
    KeDelayExecutionThread(KernelMode, FALSE, &d);
}

/* ------------------------------------------------------------ the registry of adapters, the loop */

/* A miniport's handle (the block's address, which is the adapter's), taken
 * only if it is one of the live adapters, compared as an address before
 * anything is read through it; the entry counted until exitMiniport. */
static WKN_ADAPTER *enterMiniport(PVOID handle)
{
    KIRQL old;
    WKN_ADAPTER *a = NULL;
    unsigned i;
    if (!handle || !started) return NULL;
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_LIVE_MAX; ++i) if (live[i] && (PVOID)live[i] == handle) { a = live[i]; break; }
    if (a) {
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
        ++a->Entries;
        KeReleaseSpinLockFromDpcLevel(&a->Lock);
    }
    KeReleaseSpinLock(&hostLock, old);
    return a;
}

static void exitMiniport(WKN_ADAPTER *a)
{
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    --a->Entries;
    KeReleaseSpinLock(&a->Lock, old);
}

/* Hardware calls use the start IRP's resources through the miniport's halt.
 * Pin admission across provider calls without holding either spin lock. */
WKN_ADAPTER *WkNdisEnterDma(PVOID handle)
{
    WKN_ADAPTER *a;
    KIRQL old;
    BOOLEAN open;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return NULL;
    a = enterMiniport(handle);
    if (!a) return NULL;
    KeAcquireSpinLock(&a->Lock, &old);
    open = a->Phase != WKN_PHASE_NEW && a->Phase != WKN_PHASE_HALTED;
    KeReleaseSpinLock(&a->Lock, old);
    if (open) return a;
    exitMiniport(a);
    return NULL;
}

WKN_ADAPTER *WkNdisEnterHardware(PVOID handle)
{
    return KeGetCurrentIrql() == PASSIVE_LEVEL ? WkNdisEnterDma(handle) : NULL;
}

struct _WKN_DMA_CHANNEL *WkNdisFindDmaChannel(PVOID handle)
{
    struct _WKN_DMA_CHANNEL *channel = NULL;
    KIRQL old;
    unsigned i;
    if (!handle || !started || KeGetCurrentIrql() > DISPATCH_LEVEL) return NULL;
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_LIVE_MAX && !channel; ++i) {
        WKN_ADAPTER *a = live[i];
        if (!a) continue;
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
        if (a->Phase != WKN_PHASE_HALTED) channel = WkNdisTakeDmaChannelLocked(a, handle);
        KeReleaseSpinLockFromDpcLevel(&a->Lock);
    }
    KeReleaseSpinLock(&hostLock, old);
    return channel;
}

void WkNdisHardwareAbsent(const char *name, BOOLEAN *logged)
{
    KIRQL old;
    BOOLEAN first;
    KeAcquireSpinLock(&hostLock, &old);
    first = !*logged;
    *logged = TRUE;
    KeReleaseSpinLock(&hostLock, old);
    if (first) DbgPrint("wkndis: %s not supported\n", name);
}

void WkNdisLeaveHardware(WKN_ADAPTER *a)
{
    exitMiniport(a);
}

static PVOID ctxOf(WKN_ADAPTER *a) { return a->Block.MiniportAdapterContext; }
static BOOLEAN serialized(WKN_ADAPTER *a) { return !(a->Attributes & NDIS_ATTRIBUTE_DESERIALIZE); }

/* Queues work for the loop and wakes it; the adapter's lock held. */
static void postLocked(WKN_ADAPTER *a, WKN_WORK *w, UCHAR kind)
{
    if (w->Queued) return;
    w->Kind = kind;
    w->Queued = TRUE;
    w->Next = NULL;
    if (a->WorkTail) a->WorkTail->Next = w; else a->WorkHead = w;
    a->WorkTail = w;
    if (!a->Running && !a->DpcQueued) {
        a->DpcQueued = TRUE;
        KeInsertQueueDpc(&a->LoopDpc, NULL, NULL);
    }
}

void WkNdisPostDmaWorkLocked(WKN_ADAPTER *a, WKN_WORK *work)
{
    postLocked(a, work, WKN_W_DMA_COMPLETE);
}

void WkNdisPostInterruptLocked(WKN_ADAPTER *a)
{
    postLocked(a, &a->Interrupt.Item, WKN_W_INTERRUPT);
}

/* Interrupt-only entry points receive the address of vendor storage.
 * Match it in the live registry without reading through that address. The
 * registration's generation, read under the adapter's lock with the match,
 * names which registration of that storage was found (deregistration). */
WKN_ADAPTER *WkNdisFindInterrupt(PVOID interrupt, ULONG *generation)
{
    WKN_ADAPTER *a = NULL;
    KIRQL old;
    unsigned i;
    if (!interrupt || !started || KeGetCurrentIrql() > DISPATCH_LEVEL) return NULL;
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_LIVE_MAX; ++i) {
        WKN_ADAPTER *candidate = live[i];
        if (!candidate) continue;
        KeAcquireSpinLockAtDpcLevel(&candidate->Lock);
        if (candidate->Interrupt.Public == interrupt) {
            ++candidate->Entries;
            a = candidate;
            if (generation) *generation = candidate->Interrupt.Generation;
        }
        KeReleaseSpinLockFromDpcLevel(&candidate->Lock);
        if (a) break;
    }
    KeReleaseSpinLock(&hostLock, old);
    return a;
}

/* Wakes the loop for what the queues now allow; the adapter's lock held. */
static void wakeLocked(WKN_ADAPTER *a)
{
    if (!a->Running && !a->DpcQueued) {
        a->DpcQueued = TRUE;
        KeInsertQueueDpc(&a->LoopDpc, NULL, NULL);
    }
}

static void post(WKN_ADAPTER *a, WKN_WORK *w, UCHAR kind)
{
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    postLocked(a, w, kind);
    KeReleaseSpinLock(&a->Lock, old);
}

static BOOLEAN unpostLocked(WKN_ADAPTER *a, WKN_WORK *w)
{
    WKN_WORK **p, *prev = NULL;
    if (!w->Queued) return FALSE;
    for (p = &a->WorkHead; *p; prev = *p, p = &(*p)->Next) {
        if (*p == w) {
            *p = w->Next;
            if (a->WorkTail == w) a->WorkTail = prev;
            w->Queued = FALSE;
            w->Next = NULL;
            return TRUE;
        }
    }
    return FALSE;
}

/* ------------------------------------------------------------ the translators' instances */

static void *handleOf(int index, ULONG generation) { return (void *)(ULONG_PTR)(((generation & 0xFFFFFFUL) << 8) | (ULONG)(index + 1)); }

/* A translator's call on a handle: the adapter, its call counted, when the
 * handle is its instance's current claim and the adapter takes calls; the
 * owner of what it gives in *owner when requested. */
static WKN_ADAPTER *admit(void *handle, WKN_OWNER *owner)
{
    ULONG_PTR h = (ULONG_PTR)handle;
    int index = (int)(h & 0xFF) - 1;
    ULONG generation = (ULONG)(h >> 8);
    INSTANCE *in;
    WKN_ADAPTER *a = NULL;
    KIRQL old;
    if (index < 0 || index >= WKN_MAX_INSTANCES || !started) return NULL;
    KeAcquireSpinLock(&hostLock, &old);
    in = &instances[index];
    if (in->Id && in->State == IN_BOUND && (in->Generation & 0xFFFFFFUL) == generation && in->Adapter && in->Adapter->Admit) {
        a = in->Adapter;
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
        ++a->Calls;
        KeReleaseSpinLockFromDpcLevel(&a->Lock);
        if (owner) {
            owner->Instance = index + 1;
            owner->Generation = in->Generation;
        }
    }
    KeReleaseSpinLock(&hostLock, old);
    return a;
}

static void leaveCall(WKN_ADAPTER *a)
{
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    --a->Calls;
    KeReleaseSpinLock(&a->Lock, old);
}

/* A callback to an operation's owner: its client copied and its call
 * counted when the claim that gave the operation is still the instance's
 * (or, for a completion, is being withdrawn). */
static BOOLEAN beginCallback(WKN_OWNER owner, BOOLEAN completion, WKN_CLIENT *client)
{
    INSTANCE *in;
    BOOLEAN ok;
    KIRQL old;
    if (owner.Instance <= 0 || owner.Instance > WKN_MAX_INSTANCES) return FALSE;
    KeAcquireSpinLock(&hostLock, &old);
    in = &instances[owner.Instance - 1];
    ok = in->Id && in->Generation == owner.Generation &&
        (in->State == IN_BOUND || (completion && in->State == IN_WITHDRAWING));
    if (ok) { *client = in->Client; ++in->Calls; }
    KeReleaseSpinLock(&hostLock, old);
    return ok;
}

static void endCallback(WKN_OWNER owner)
{
    KIRQL old;
    KeAcquireSpinLock(&hostLock, &old);
    --instances[owner.Instance - 1].Calls;
    KeReleaseSpinLock(&hostLock, old);
}

/* The owner of what the adapter indicates: the instance bound to it now. */
static BOOLEAN boundOwner(WKN_ADAPTER *a, WKN_OWNER *owner)
{
    KIRQL old;
    BOOLEAN ok = FALSE;
    KeAcquireSpinLock(&hostLock, &old);
    if (a->Bound && instances[a->Bound - 1].State == IN_BOUND) {
        owner->Instance = a->Bound;
        owner->Generation = instances[a->Bound - 1].Generation;
        ok = TRUE;
    }
    KeReleaseSpinLock(&hostLock, old);
    return ok;
}

/* Binds an instance to an adapter with a new handle; the host's lock held. */
static void bindLocked(int index, WKN_ADAPTER *a)
{
    INSTANCE *in = &instances[index];
    ++in->Generation;
    in->State = IN_BOUND;
    in->Adapter = a;
    in->PendingReturn = NULL;
    a->Bound = index + 1;
}

/* An instance given an adapter back by its address: bound with a new
 * handle, but Returning, so that nothing reaches it until its Returned has
 * been delivered, and that by the adapter's loop, between two of the loop's
 * other callbacks (question 262); the host's lock held. */
static void queueReturnedLocked(int index, WKN_ADAPTER *a)
{
    bindLocked(index, a);
    instances[index].State = IN_RETURNING;
    a->ReturnIndex = index;
    a->ReturnGeneration = instances[index].Generation;
    KeAcquireSpinLockAtDpcLevel(&a->Lock);
    a->ReturnPending = TRUE;
    postLocked(a, &a->ReturnedItem, WKN_W_RETURNED);
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
}

/* The loop's delivery of Returned: the instance bound from now on, if it
 * is still the one the adapter was given back to. The return's identity is
 * read once, under the host's lock, for the check, the handle and the call's
 * count: the adapter may be given back again meanwhile (a holder released,
 * then another's withdrawal, WkNdisAdapterWithdrawnReturn), and that newer
 * return keeps ReturnPending for its own delivery. */
static void deliverReturned(WKN_ADAPTER *a)
{
    WKN_OWNER o;
    WKN_CLIENT c;
    INSTANCE *in;
    BOOLEAN ok;
    KIRQL old;
    int index;
    ULONG generation;
    KeAcquireSpinLock(&hostLock, &old);
    index = a->ReturnIndex;
    generation = a->ReturnGeneration;
    in = &instances[index];
    ok = in->Id && in->Generation == generation && in->State == IN_RETURNING && in->Adapter == a;
    if (ok) {
        in->State = IN_BOUND;
        c = in->Client;
        ++in->Calls;
    }
    KeReleaseSpinLock(&hostLock, old);
    o.Instance = index + 1;
    o.Generation = generation;
    if (ok) {
        if (c.Returned) c.Returned(c.Context, handleOf(index, generation));
        endCallback(o);
    }
    KeAcquireSpinLock(&hostLock, &old);
    KeAcquireSpinLockAtDpcLevel(&a->Lock);
    if (a->ReturnIndex == index && a->ReturnGeneration == generation) a->ReturnPending = FALSE;
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
    KeReleaseSpinLock(&hostLock, old);
}

/* ------------------------------------------------------------ timers */

static VOID NTAPI miniportTimerDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2);

static WKN_TIMER *timerOfLocked(WKN_ADAPTER *a, WKN_MINIPORT_TIMER *t)
{
    WKN_TIMER *r;
    unsigned i;
    for (i = 0; i < WKN_TIMER_INLINE; ++i) if (a->TimerInline[i].Timer == t) return &a->TimerInline[i];
    for (r = a->TimerPool; r; r = r->Next) if (r->Timer == t) return r;
    return NULL;
}

/* A miniport timer: the miniport's own storage holds the kernel timer and
 * DPC, as NDIS's does, so that NdisSetTimer (which the DDK's NdisMSetTimer
 * is) and NdisMSetTimer both set it; the DPC queues the function to the
 * adapter's loop, which runs it as one of the miniport's handlers. The
 * host's record of it lives in the adapter, never in the miniport's
 * storage, and is found by the timer's address. */
VOID NDISAPI NdisMInitializeTimer(WKN_MINIPORT_TIMER *t, PVOID handle, PVOID function, PVOID context)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    KIRQL old;
    WKN_TIMER *r;
    unsigned i;
    KeInitializeTimer((PKTIMER)&t->Timer);
    KeInitializeDpc((PKDPC)&t->Dpc, miniportTimerDpc, t);
    t->MiniportTimerFunction = function;
    t->MiniportTimerContext = context;
    t->Miniport = handle;
    t->NextTimer = NULL;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    r = timerOfLocked(a, t);
    for (i = 0; !r && i < WKN_TIMER_INLINE; ++i) if (!a->TimerInline[i].Timer) r = &a->TimerInline[i];
    if (r) {
        unpostLocked(a, &r->Item);
        r->Timer = t;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (!r) {
        r = ExAllocatePoolWithTag(NonPagedPool, sizeof(*r), TAG);
        if (r) {
            zero(r, sizeof(*r));
            r->Timer = t;
            r->Pool = TRUE;
            KeAcquireSpinLock(&a->Lock, &old);
            r->Next = a->TimerPool;
            a->TimerPool = r;
            KeReleaseSpinLock(&a->Lock, old);
        } else {
            DbgPrint("wkndis: no record for a miniport timer; its DPC runs it as the loop\n");
        }
    }
    exitMiniport(a);
}

/* A miniport timer's state (question 340), kept in the timer's NextTimer
 * field: NDIS's own chain of a miniport's timers, which the host does not
 * keep, and which NdisMInitializeTimer sets to 0. Bit 0: armed, a firing
 * owed since the last set and not yet given or cancelled; above it the
 * period, 0 for a timer that fires once. Read and written under the
 * adapter's lock. */
#define TIMER_ARMED 1u
static ULONG_PTR timerState(WKN_MINIPORT_TIMER *t) { return (ULONG_PTR)t->NextTimer; }
static void setTimerState(WKN_MINIPORT_TIMER *t, ULONG_PTR v) { t->NextTimer = (WKN_MINIPORT_TIMER *)v; }
#define TIMER_PERIOD_OF(t) ((ULONG)(timerState(t) >> 1))

static void armTimer(WKN_MINIPORT_TIMER *t, ULONG ms)
{
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)ms * 10000;
    KeSetTimer((PKTIMER)&t->Timer, due, (PKDPC)&t->Dpc);
}

static VOID NTAPI miniportTimerDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    WKN_MINIPORT_TIMER *t = context;
    WKN_ADAPTER *a = enterMiniport(t->Miniport);
    WKN_TIMER *r = NULL;
    PVOID firingContext = NULL;
    BOOLEAN run = FALSE;
    (void)dpc;
    if (!a) return;
    for (;;) {
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
        if (a->Phase == WKN_PHASE_HALTED) break;
        /* A firing is given only for an arm still owed (not given by
         * another run of this DPC, not cancelled) whose kernel timer has
         * expired since its last set: a DPC of an expiry that a later set
         * overtook gives nothing and leaves that set's deadline. */
        if (!(timerState(t) & TIMER_ARMED) || !KeReadStateTimer((PKTIMER)&t->Timer)) break;
        r = timerOfLocked(a, t);
        /* No record (no pool when it was initialized): this DPC runs the
         * function as the loop, taking the loop's mark, after the processor
         * that runs the loop now has let it go, so that the miniport is
         * still entered by one caller (question 249); the arm is checked
         * again each time it finds the mark taken, so that a cancel or a
         * set meanwhile is kept. */
        if (!r && a->Running) { KeReleaseSpinLockFromDpcLevel(&a->Lock); continue; }
        /* The arm consumed, and a periodic timer armed again. */
        setTimerState(t, timerState(t) & ~(ULONG_PTR)TIMER_ARMED);
        if (TIMER_PERIOD_OF(t)) {
            armTimer(t, TIMER_PERIOD_OF(t));
            setTimerState(t, timerState(t) | TIMER_ARMED);
        }
        firingContext = t->MiniportTimerContext;
        if (r) {
            if (!r->Item.Queued) r->FiringContext = firingContext;
            postLocked(a, &r->Item, WKN_W_TIMER);
            break;
        }
        a->Running = TRUE;
        run = TRUE;
        break;
    }
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
    if (run) {
        ((TIMERFUNCTION)t->MiniportTimerFunction)(a1, firingContext, a2, NULL);
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
        a->Running = FALSE;
        wakeLocked(a);                   /* what was queued while it ran */
        KeReleaseSpinLockFromDpcLevel(&a->Lock);
    }
    exitMiniport(a);
}

/* NDIS_TIMER: the timer function has the form of a deferred routine (its
 * first argument the DPC, then the context and two system arguments), so the
 * DPC calls it directly, as NDIS does. */
VOID NDISAPI NdisInitializeTimer(WKN_NDIS_TIMER *t, PVOID function, PVOID context)
{
    KeInitializeTimer((PKTIMER)&t->Timer);
    KeInitializeDpc((PKDPC)&t->Dpc, (PKDEFERRED_ROUTINE)function, context);
}

/* A miniport timer set to fire after ms, then every period ms (0: once),
 * the period and the kernel timer set in one hold of the adapter's lock,
 * so that the DPC's re-arm and a set or cancel are ordered (question 340). */
static void setMiniportTimer(WKN_MINIPORT_TIMER *t, UINT ms, UINT period)
{
    WKN_ADAPTER *a = enterMiniport(t->Miniport);
    KIRQL old;
    /* The period shares its field with the arm: up to 7FFFFFFFh ms, about
     * 24 days, a longer one taken as that, its first deadline as well. */
    if (period > 0x7FFFFFFFu) period = ms = 0x7FFFFFFFu;
    if (!a) {                            /* no live adapter: its DPC gives nothing */
        setTimerState(t, ((ULONG_PTR)period << 1) | TIMER_ARMED);
        armTimer(t, ms);
        return;
    }
    KeAcquireSpinLock(&a->Lock, &old);
    setTimerState(t, ((ULONG_PTR)period << 1) | TIMER_ARMED);
    armTimer(t, ms);
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

VOID NDISAPI NdisSetTimer(WKN_NDIS_TIMER *t, UINT ms)
{
    LARGE_INTEGER due;
    if (((PKDPC)&t->Dpc)->DeferredRoutine == miniportTimerDpc) {   /* the DDK's NdisMSetTimer */
        setMiniportTimer((WKN_MINIPORT_TIMER *)t, ms, 0);
        return;
    }
    due.QuadPart = -(LONGLONG)ms * 10000;
    KeSetTimer((PKTIMER)&t->Timer, due, (PKDPC)&t->Dpc);
}

VOID NDISAPI NdisSetPeriodicTimer(WKN_NDIS_TIMER *t, UINT ms)
{
    LARGE_INTEGER due;
    if (((PKDPC)&t->Dpc)->DeferredRoutine == miniportTimerDpc) {
        setMiniportTimer((WKN_MINIPORT_TIMER *)t, ms, ms);
        return;
    }
    due.QuadPart = -(LONGLONG)ms * 10000;
    if (setTimerEx)
        setTimerEx((PKTIMER)&t->Timer, due, (LONG)ms, (PKDPC)&t->Dpc);
    else
        KeSetTimer((PKTIMER)&t->Timer, due, (PKDPC)&t->Dpc);
}

VOID NDISAPI NdisMSetTimer(WKN_MINIPORT_TIMER *t, UINT ms) { setMiniportTimer(t, ms, 0); }

VOID NDISAPI NdisMSetPeriodicTimer(WKN_MINIPORT_TIMER *t, UINT ms) { setMiniportTimer(t, ms, ms); }

/* Report KeCancelTimer's result. A successful cancel withdraws any
 * firing still waiting for the adapter loop. If the one-shot kernel timer
 * has already expired, preserve the owed firing but stop periodic rearm.
 * A firing already taken by the loop can run in either case. */
VOID NDISAPI NdisCancelTimer(WKN_NDIS_TIMER *t, PBOOLEAN cancelled)
{
    BOOLEAN c;
    if (((PKDPC)&t->Dpc)->DeferredRoutine == miniportTimerDpc) {
        WKN_MINIPORT_TIMER *m = (WKN_MINIPORT_TIMER *)t;
        WKN_ADAPTER *a = enterMiniport(m->Miniport);
        if (a) {
            KIRQL old;
            WKN_TIMER *r;
            KeAcquireSpinLock(&a->Lock, &old);
            c = KeCancelTimer((PKTIMER)&t->Timer);
            setTimerState(m, c ? 0 : timerState(m) & TIMER_ARMED);
            if (c) {
                r = timerOfLocked(a, m);
                if (r) unpostLocked(a, &r->Item);
            }
            KeReleaseSpinLock(&a->Lock, old);
            exitMiniport(a);
            *cancelled = c;
            return;
        }
        c = KeCancelTimer((PKTIMER)&t->Timer);
        setTimerState(m, c ? 0 : timerState(m) & TIMER_ARMED);
        *cancelled = c;
        return;
    }
    *cancelled = KeCancelTimer((PKTIMER)&t->Timer);
}

VOID NDISAPI NdisMCancelTimer(WKN_MINIPORT_TIMER *t, PBOOLEAN cancelled) { NdisCancelTimer((WKN_NDIS_TIMER *)t, cancelled); }

/* ------------------------------------------------------------ buffers, packets */

typedef struct {
    UINT Count, Used, ProtocolReserved, ProtocolId;
} PACKET_POOL;

#define PACKET_HEAD (FIELD_OFFSET(WKN_PACKET, ProtocolReserved))
#define EXTENSION_SIZE (10 * sizeof(PVOID))   /* NDIS_PACKET_EXTENSION: MaxPerPacketInfo pointers */

static ULONG packetBytes(UINT reserved, USHORT *oob)
{
    ULONG at = (PACKET_HEAD + reserved + 7) & ~7UL;
    *oob = (USHORT)at;
    return at + sizeof(WKN_PACKET_OOB) + EXTENSION_SIZE;
}

VOID NDISAPI NdisAllocatePacketPoolEx(WKN_STATUS *status, PVOID *pool, UINT count, UINT overflow, UINT reserved)
{
    PACKET_POOL *p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), TAG);
    if (!p) { *status = WKN_RESOURCES; *pool = NULL; return; }
    p->Count = count + overflow;
    p->Used = 0;
    p->ProtocolReserved = reserved;
    p->ProtocolId = 0;
    *pool = p;
    *status = WKN_SUCCESS;
}

VOID NDISAPI NdisAllocatePacketPool(WKN_STATUS *status, PVOID *pool, UINT count, UINT reserved)
{
    NdisAllocatePacketPoolEx(status, pool, count, 0, reserved);
}

VOID NDISAPI NdisFreePacketPool(PVOID pool) { if (pool) ExFreePool(pool); }

static WKN_PACKET *newPacket(PVOID pool, UINT reserved)
{
    USHORT oob;
    ULONG bytes = packetBytes(reserved, &oob);
    WKN_PACKET *p = ExAllocatePoolWithTag(NonPagedPool, bytes, TAG);
    if (!p) return NULL;
    zero(p, bytes);
    p->Private.Pool = pool;
    p->Private.NdisPacketOobOffset = oob;
    p->Private.ValidCounts = TRUE;
    p->Private.Flags = pool ? (UCHAR)((PACKET_POOL *)pool)->ProtocolId : 0;
    p->Private.NdisPacketFlags = 0x80;   /* fPACKET_ALLOCATED_BY_NDIS */
    return p;
}

VOID NDISAPI NdisAllocatePacket(WKN_STATUS *status, WKN_PACKET **packet, PVOID pool)
{
    PACKET_POOL *p = pool;
    KIRQL old;
    KeAcquireSpinLock(&hostLock, &old);
    if (p->Used >= p->Count) { KeReleaseSpinLock(&hostLock, old); *packet = NULL; *status = WKN_RESOURCES; return; }
    ++p->Used;
    KeReleaseSpinLock(&hostLock, old);
    *packet = newPacket(pool, p->ProtocolReserved);
    if (!*packet) {
        KeAcquireSpinLock(&hostLock, &old);
        --p->Used;
        KeReleaseSpinLock(&hostLock, old);
    }
    *status = *packet ? WKN_SUCCESS : WKN_RESOURCES;
}

VOID NDISAPI NdisFreePacket(WKN_PACKET *packet)
{
    PACKET_POOL *p = packet->Private.Pool;
    KIRQL old;
    if (p) {
        KeAcquireSpinLock(&hostLock, &old);
        if (p->Used) --p->Used;
        KeReleaseSpinLock(&hostLock, old);
    }
    ExFreePool(packet);
}

VOID NDISAPI NdisAllocateBufferPool(WKN_STATUS *status, PVOID *pool, UINT count)
{
    (void)count;
    *pool = (PVOID)(ULONG_PTR)1;         /* buffers are MDLs from pool; the handle is not read */
    *status = WKN_SUCCESS;
}

VOID NDISAPI NdisFreeBufferPool(PVOID pool) { (void)pool; }

VOID NDISAPI NdisAllocateBuffer(WKN_STATUS *status, PMDL *buffer, PVOID pool, PVOID address, UINT length)
{
    (void)pool;
    *buffer = IoAllocateMdl(address, length, FALSE, FALSE, NULL);
    if (*buffer) MmBuildMdlForNonPagedPool(*buffer);
    *status = *buffer ? WKN_SUCCESS : WKN_FAILURE;      /* the DDK: NDIS_STATUS_FAILURE */
}

VOID NDISAPI NdisFreeBuffer(PMDL buffer) { IoFreeMdl(buffer); }

static PVOID mdlAddress(PMDL m)
{
    if (m->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) return m->MappedSystemVa;
    return MmMapLockedPages(m, KernelMode);
}

VOID NDISAPI NdisQueryBuffer(PMDL buffer, PVOID *address, PUINT length)
{
    if (address) *address = mdlAddress(buffer);
    *length = MmGetMdlByteCount(buffer);
}

/* XP DDK wdm.h: MmGetSystemAddressForMdlSafe. Both WINWDM loaders
 * supply a nonfatal kernel mapping for this import. */
VOID NDISAPI NdisQueryBufferSafe(PMDL buffer, PVOID *address, PUINT length, UINT priority)
{
    if (address) {
        if (buffer->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL))
            *address = buffer->MappedSystemVa;
        else
            *address = MmMapLockedPagesSpecifyCache(buffer, KernelMode, MmCached, NULL, FALSE, priority);
    }
    *length = MmGetMdlByteCount(buffer);
}

VOID NDISAPI NdisQueryBufferOffset(PMDL buffer, PUINT offset, PUINT length)
{
    *offset = MmGetMdlByteOffset(buffer);
    *length = MmGetMdlByteCount(buffer);
}

ULONG NDISAPI NDIS_BUFFER_TO_SPAN_PAGES(PMDL buffer)
{
    ULONG n = MmGetMdlByteCount(buffer);
    return n ? ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(buffer), n) : 1;
}

VOID NDISAPI NdisAdjustBufferLength(PMDL buffer, UINT length) { buffer->ByteCount = length; }

/* The last buffer off the chain (question 344): found from the head, so
 * that the one before it becomes the tail with its link ended. */
VOID NDISAPI NdisUnchainBufferAtBack(WKN_PACKET *packet, PMDL *buffer)
{
    PMDL m = packet->Private.Head, prev = NULL;
    *buffer = NULL;
    if (!m) return;
    while (m->Next) { prev = m; m = m->Next; }
    if (prev) prev->Next = NULL; else packet->Private.Head = NULL;
    packet->Private.Tail = prev;
    m->Next = NULL;
    packet->Private.ValidCounts = FALSE;
    *buffer = m;
}

VOID NDISAPI NdisUnchainBufferAtFront(WKN_PACKET *packet, PMDL *buffer)
{
    PMDL m = packet->Private.Head;
    *buffer = m;
    if (!m) return;
    packet->Private.Head = m->Next;
    if (!m->Next) packet->Private.Tail = NULL;
    m->Next = NULL;
    packet->Private.ValidCounts = FALSE;
}

/* ------------------------------------------------------------ configuration */

/* NDIS_CONFIGURATION_PARAMETER: the type, then the data. Each parameter
 * read keeps its own storage, as long as the value, until the handle is
 * closed. */
typedef struct PARAM {
    struct PARAM *Next;
    ULONG Type;
    union {
        ULONG Integer;
        UNICODE_STRING String;
        /* NDIS 5.1 ndis.h BINARY_DATA. */
        struct CONFIG_BINARY { USHORT Length; PVOID Buffer; } Binary;
    } Data;
    WCHAR Text[1];
} PARAM;

typedef struct {
    HANDLE Key;
    PARAM *Params;
    BOOLEAN Layer;                       /* opened for the NDIS 6 layer (route A) */
} CONFIG;

static WKN_STATUS routeOpenDriverKey(PUNICODE_STRING path, PVOID *handle)
{
    OBJECT_ATTRIBUTES attributes;
    CONFIG *c;
    *handle = NULL;
    if (!path || !path->Buffer) return WKN_FAILURE;
    c = ExAllocatePoolWithTag(NonPagedPool, sizeof(*c), TAG);
    if (!c) return WKN_RESOURCES;
    zero(c, sizeof(*c));
    InitializeObjectAttributes(&attributes, path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&c->Key, KEY_ALL_ACCESS, &attributes))) {
        ExFreePool(c);
        return WKN_FAILURE;
    }
    c->Layer = TRUE;
    *handle = c;
    return WKN_SUCCESS;
}

VOID NDISAPI NdisOpenConfiguration(WKN_STATUS *status, PVOID *handle, PVOID wrapperContext)
{
    WKN_ADAPTER *a = enterMiniport(wrapperContext);
    CONFIG *c;
    *handle = NULL;
    *status = WKN_FAILURE;
    if (!a) return;
    c = ExAllocatePoolWithTag(NonPagedPool, sizeof(*c), TAG);
    if (!c) { *status = WKN_RESOURCES; exitMiniport(a); return; }
    zero(c, sizeof(*c));
    if (!NT_SUCCESS(IoOpenDeviceRegistryKey(a->Pdo, PLUGPLAY_REGKEY_DRIVER, KEY_ALL_ACCESS, &c->Key))) {
        ExFreePool(c);
        exitMiniport(a);
        return;
    }
    c->Layer = a->Driver->RouteA != NULL;
    exitMiniport(a);
    *handle = c;
    *status = WKN_SUCCESS;
}

VOID NDISAPI NdisCloseConfiguration(PVOID handle)
{
    CONFIG *c = handle;
    if (!c) return;
    while (c->Params) { PARAM *n = c->Params->Next; ExFreePool(c->Params); c->Params = n; }
    ZwClose(c->Key);
    ExFreePool(c);
}

/* A value read whole, in pool of its own size, or NULL. */
static PKEY_VALUE_PARTIAL_INFORMATION readValue(CONFIG *c, PUNICODE_STRING name, WKN_STATUS *status)
{
    ULONG need = 0, head = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    UCHAR probe[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION info;
    NTSTATUS s = ZwQueryValueKey(c->Key, name, KeyValuePartialInformation, probe, sizeof(probe), &need);
    if (s != STATUS_SUCCESS && s != STATUS_BUFFER_OVERFLOW && s != STATUS_BUFFER_TOO_SMALL) return NULL;
    if (need < head || need > (ULONG)0xFFFFFFFFu - 4) return NULL;
    info = ExAllocatePoolWithTag(NonPagedPool, need + 4, TAG);
    if (!info) {
        if (status) *status = WKN_RESOURCES;
        return NULL;
    }
    if (ZwQueryValueKey(c->Key, name, KeyValuePartialInformation, info, need + 4, &need) != STATUS_SUCCESS ||
        need < head || info->DataLength > need - head) {
        ExFreePool(info);
        return NULL;
    }
    return info;
}

static BOOLEAN parseNumber(const WCHAR *s, ULONG chars, ULONG base, ULONG *out)
{
    ULONG v = 0, i;
    if (!chars || !s[0]) return FALSE;
    for (i = 0; i < chars && s[i]; ++i) {
        WCHAR ch = s[i];
        ULONG d;
        if (ch >= L'0' && ch <= L'9') d = ch - L'0';
        else if (base == 16 && ch >= L'a' && ch <= L'f') d = ch - L'a' + 10;
        else if (base == 16 && ch >= L'A' && ch <= L'F') d = ch - L'A' + 10;
        else return FALSE;
        if (v > ((ULONG)0xFFFFFFFFu - d) / base) return FALSE;
        v = v * base + d;
    }
    *out = v;
    return TRUE;
}

VOID NDISAPI NdisReadConfiguration(WKN_STATUS *status, PVOID *parameter, PVOID handle, PUNICODE_STRING keyword, ULONG type)
{
    CONFIG *c = handle;
    PKEY_VALUE_PARTIAL_INFORMATION info;
    PARAM *p = NULL;
    /* *parameter is written only on success: Windows leaves it as it was on
     * a failure, and the Windows 7 MT7612U driver clears the parameter it
     * read before through that pointer ahead of each read (netr28u.sys
     * 5.01.29.0), so a pointer set to NULL by a failed read faulted it. */
    *status = WKN_FAILURE;
    if (!c) return;
    /* The NDIS 6 level for the layer's handles only (record 0117). */
    if (routeVersion && c->Layer && type <= 1) {
        UNICODE_STRING version;
        RtlInitUnicodeString(&version, L"NdisVersion");
        if (RtlEqualUnicodeString(keyword, &version, TRUE)) {
            p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), TAG);
            if (!p) { *status = WKN_RESOURCES; return; }
            zero(p, sizeof(*p));
            p->Data.Integer = WkVerCapNdisApi(routeVersion);
            goto publish;
        }
        /* The Realtek image's RSSI roam scan is off (record 0143). */
        RtlInitUnicodeString(&version, L"RegROAMSensitiveLevel");
        if (RtlEqualUnicodeString(keyword, &version, TRUE)) {
            p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), TAG);
            if (!p) { *status = WKN_RESOURCES; return; }
            zero(p, sizeof(*p));
            p->Data.Integer = 127;
            goto publish;
        }
    }
    info = readValue(c, keyword, type == 4 ? status : NULL);
    if (!info) return;
    if (type <= 1) {                     /* NdisParameterInteger, NdisParameterHexInteger */
        ULONG v = 0;
        if ((info->Type == REG_DWORD && info->DataLength >= 4) ||
            ((info->Type == REG_SZ) && parseNumber((WCHAR *)info->Data, info->DataLength / 2, type ? 16 : 10, &v))) {
            p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), TAG);
            if (p) {
                zero(p, sizeof(*p));
                p->Data.Integer = info->Type == REG_DWORD ? *(ULONG *)info->Data : v;
            }
        }
    } else if ((type == 2 && (info->Type == REG_SZ || info->Type == REG_EXPAND_SZ)) ||
               (type == 3 && info->Type == REG_MULTI_SZ)) {
        /* NdisParameterString, NdisParameterMultiString: the whole value, its
         * length without the final terminator (a multistring keeps each
         * string's), the copy ending in two; longer than a UNICODE_STRING
         * holds is refused, never cut short. */
        ULONG n = info->DataLength & ~1UL;
        if (n + 4 <= 0xFFFE) p = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(PARAM, Text) + n + 4, TAG);
        if (p) {
            zero(p, FIELD_OFFSET(PARAM, Text) + n + 4);
            copy(p->Text, info->Data, n);
            while (n >= 2 && !p->Text[n / 2 - 1]) n -= 2;
            if (type == 3 && n) n += 2;
            p->Data.String.Buffer = p->Text;
            p->Data.String.Length = (USHORT)n;
            p->Data.String.MaximumLength = (USHORT)((info->DataLength & ~1UL) + 4);
        }
    } else if (type == 4 && info->Type == REG_BINARY && info->DataLength <= 0xFFFF) {
        ULONG n = info->DataLength;
        p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p) + n, TAG);
        if (p) {
            p->Data.Binary.Length = (USHORT)n;
            p->Data.Binary.Buffer = p->Text;
            copy(p->Text, info->Data, n);
        } else {
            *status = WKN_RESOURCES;
        }
    }
    ExFreePool(info);
    if (!p) return;
publish:
    p->Type = type;
    p->Next = c->Params;
    c->Params = p;
    *parameter = &p->Type;
    *status = WKN_SUCCESS;
}

VOID NDISAPI NdisWriteConfiguration(WKN_STATUS *status, PVOID handle, PUNICODE_STRING keyword, ULONG *parameter)
{
    CONFIG *c = handle;
    PVOID data;
    NTSTATUS s;
    *status = WKN_FAILURE;
    if (!c || !parameter) return;
    data = (PUCHAR)parameter + FIELD_OFFSET(PARAM, Data) - FIELD_OFFSET(PARAM, Type);
    if (parameter[0] <= 1) {
        s = ZwSetValueKey(c->Key, keyword, 0, REG_DWORD, data, 4);
    } else if (parameter[0] == 2 || parameter[0] == 3) {
        /* The whole string with its terminators, in pool of its own size. */
        PUNICODE_STRING u = (PUNICODE_STRING)data;
        ULONG n = u->Length / 2, size = (n + (parameter[0] == 2 ? 1 : 2)) * 2;
        WCHAR *text = ExAllocatePoolWithTag(NonPagedPool, size + 2, TAG);
        if (!text) { *status = WKN_RESOURCES; return; }
        copy(text, u->Buffer, n * 2);
        text[n] = 0;
        text[n + 1] = 0;
        s = ZwSetValueKey(c->Key, keyword, 0, parameter[0] == 2 ? REG_SZ : REG_MULTI_SZ, text, size);
        ExFreePool(text);
    } else if (parameter[0] == 4) {
        const struct CONFIG_BINARY *b = data;
        if (b->Length && !b->Buffer) return;
        s = ZwSetValueKey(c->Key, keyword, 0, REG_BINARY, b->Length ? b->Buffer : data, b->Length);
        if (s == STATUS_INSUFFICIENT_RESOURCES) { *status = WKN_RESOURCES; return; }
    } else {
        *status = WKN_NOT_SUPPORTED;
        return;
    }
    *status = NT_SUCCESS(s) ? WKN_SUCCESS : WKN_FAILURE;
}

/* A subkey of an open configuration handle (question 342): opened, never
 * made; a handle of its own, closed by NdisCloseConfiguration apart from the
 * handle it was opened from. */
VOID NDISAPI NdisOpenConfigurationKeyByName(WKN_STATUS *status, PVOID handle, PUNICODE_STRING name, PVOID *subkey)
{
    CONFIG *c = handle, *n;
    OBJECT_ATTRIBUTES oa;
    HANDLE key;
    *subkey = NULL;
    *status = WKN_FAILURE;
    if (!c || !name) return;
    InitializeObjectAttributes(&oa, name, OBJ_CASE_INSENSITIVE, c->Key, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_ALL_ACCESS, &oa))) return;
    n = ExAllocatePoolWithTag(NonPagedPool, sizeof(*n), TAG);
    if (!n) { ZwClose(key); *status = WKN_RESOURCES; return; }
    zero(n, sizeof(*n));
    n->Key = key;
    n->Layer = c->Layer;
    *subkey = n;
    *status = WKN_SUCCESS;
}

VOID NDISAPI NdisReadNetworkAddress(WKN_STATUS *status, PVOID *address, PUINT length, PVOID handle)
{
    CONFIG *c = handle;
    UNICODE_STRING name;
    PKEY_VALUE_PARTIAL_INFORMATION info;
    const WCHAR *text;
    ULONG i, chars, count = 0;
    UCHAR high = 0;
    BOOLEAN half = FALSE;
    PARAM *p;
    *status = WKN_FAILURE;
    *address = NULL;
    *length = 0;
    RtlInitUnicodeString(&name, L"NetworkAddress");
    if (!c || !(info = readValue(c, &name, NULL))) return;
    if (info->Type != REG_SZ || (info->DataLength & 1)) goto done;
    text = (const WCHAR *)info->Data;
    chars = info->DataLength / sizeof(WCHAR);
    if (chars && !text[chars - 1]) --chars;
    /* Decode into the query's private buffer. Each output byte trails
     * the UTF-16 code units already read. The DDK specifies hex pairs,
     * optionally separated by hyphens, with no fixed address length. */
    for (i = 0; i < chars; ++i) {
        ULONG nibble;
        if (text[i] == L'-' && !half && count && text[i - 1] != L'-' && i + 1 < chars)
            continue;
        if (!parseNumber(text + i, 1, 16, &nibble)) goto done;
        if (half) info->Data[count++] = (UCHAR)(high | nibble);
        else high = (UCHAR)(nibble << 4);
        half = !half;
    }
    if (!count || half) goto done;
    p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p) + count, TAG);
    if (!p) goto done;
    copy(p->Text, info->Data, count);
    p->Next = c->Params;
    c->Params = p;
    *address = p->Text;
    *length = count;
    *status = WKN_SUCCESS;
done:
    ExFreePool(info);
}

/* ------------------------------------------------------------ the log */

VOID __cdecl NdisWriteErrorLogEntry(PVOID handle, ULONG code, ULONG count, ...)
{
    WKN_ADAPTER *a;
    PIO_ERROR_LOG_PACKET packet;
    ULONG header = FIELD_OFFSET(IO_ERROR_LOG_PACKET, DumpData), bytes, i;
    va_list args;
    if (!logAllocate || !logWrite) {
        DbgPrint("wkndis: miniport error log entry %08lx\n", code);
        return;
    }
    /* IO_ERROR_LOG_PACKET and ERROR_LOG_MAXIMUM_SIZE are from ntddk.h.
     * Bound the dump data before forming the allocator's UCHAR size. */
    if (count > (ERROR_LOG_MAXIMUM_SIZE - header) / sizeof(ULONG)) return;
    a = enterMiniport(handle);
    if (!a) return;
    bytes = header + count * sizeof(ULONG);
    if (bytes < sizeof(*packet)) bytes = sizeof(*packet);
    packet = logAllocate(a->Fdo, (UCHAR)bytes);
    if (packet) {
        zero(packet, bytes);
        packet->ErrorCode = (NTSTATUS)code;
        packet->DumpDataSize = (USHORT)(count * sizeof(ULONG));
        va_start(args, count);
        for (i = 0; i < count; ++i)
            ((ULONG *)((PUCHAR)packet + header))[i] = va_arg(args, ULONG);
        va_end(args);
        logWrite(packet);
    }
    exitMiniport(a);
}

/* ------------------------------------------------------------ files (question 341) */

/* The copy of a file the miniport opened: its length, whether it is
 * mapped, and its bytes. */
typedef struct {
    ULONG Length;
    BOOLEAN Mapped;
    UCHAR Data[1];
} FILE_COPY;

static const WCHAR fileFolder[] = L"\\SystemRoot\\System32\\Drivers\\";

/* Every page of the copy at or below the highest physical address the
 * miniport accepts. */
static BOOLEAN copyBelow(FILE_COPY *f, PHYSICAL_ADDRESS highest)
{
    PUCHAR p = f->Data, end = f->Data + f->Length;
    while (p < end) {
        ULONG left = (ULONG)(PAGE_SIZE - ((ULONG_PTR)p & (PAGE_SIZE - 1)));
        ULONGLONG last;
        if ((ULONG)(end - p) < left) left = (ULONG)(end - p);
        last = (ULONGLONG)MmGetPhysicalAddress(p).QuadPart + left - 1;
        if (last > (ULONGLONG)highest.QuadPart) return FALSE;
        p += left;
    }
    return TRUE;
}

/* The whole file, by a name relative to the system's driver folder, read
 * at once into non-paged pool at PASSIVE_LEVEL (record 0030, section 3.4d):
 * map, unmap and close then touch no file. */
VOID NDISAPI NdisOpenFile(WKN_STATUS *status, PVOID *handle, PUINT length, PUNICODE_STRING name, PHYSICAL_ADDRESS highest)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    FILE_STANDARD_INFORMATION info;
    HANDLE file;
    FILE_COPY *f = NULL;
    ULONG folder = sizeof(fileFolder) - sizeof(WCHAR), size, done = 0;
    NTSTATUS s;
    *handle = NULL;
    *length = 0;
    *status = WKN_FILE_NOT_FOUND;
    if (!name || !name->Buffer || folder + name->Length + sizeof(WCHAR) > 0xFFFE) return;
    path.Buffer = ExAllocatePoolWithTag(NonPagedPool, folder + name->Length + sizeof(WCHAR), TAG);
    if (!path.Buffer) { *status = WKN_RESOURCES; return; }
    copy(path.Buffer, fileFolder, folder);
    copy((PUCHAR)path.Buffer + folder, name->Buffer, name->Length);
    path.Length = (USHORT)(folder + name->Length);
    path.MaximumLength = (USHORT)(path.Length + sizeof(WCHAR));
    path.Buffer[path.Length / sizeof(WCHAR)] = 0;
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    s = ZwCreateFile(&file, FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    ExFreePool(path.Buffer);
    if (!NT_SUCCESS(s)) {
        DbgPrint("wkndis: a miniport's file not opened (%08lx): %wZ\n", (ULONG)s, name);
        return;
    }
    *status = WKN_ERROR_READING_FILE;
    s = ZwQueryInformationFile(file, &iosb, &info, sizeof(info), FileStandardInformation);
    if (NT_SUCCESS(s) && info.EndOfFile.QuadPart >= 0 && info.EndOfFile.QuadPart <= 0x7FFFFF00) {
        size = (ULONG)info.EndOfFile.QuadPart;
        f = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(FILE_COPY, Data) + size + 1, TAG);
        if (!f) {
            *status = WKN_RESOURCES;
        } else {
            f->Length = size;
            f->Mapped = FALSE;
            while (done < size) {
                LARGE_INTEGER at;
                at.QuadPart = done;
                s = ZwReadFile(file, NULL, NULL, NULL, &iosb, f->Data + done, size - done, &at, NULL);
                if (!NT_SUCCESS(s) || !iosb.Information || iosb.Information > size - done) break;
                done += (ULONG)iosb.Information;
            }
            if (done < size) {
                ExFreePool(f);
                f = NULL;
            } else if (!copyBelow(f, highest)) {
                ExFreePool(f);
                f = NULL;
                *status = WKN_RESOURCES;
            } else {
                *status = WKN_SUCCESS;
            }
        }
    }
    ZwClose(file);
    if (*status != WKN_SUCCESS) {
        DbgPrint("wkndis: a miniport's file not read (%08lx)\n", *status);
        return;
    }
    *handle = f;
    *length = f->Length;
}

VOID NDISAPI NdisMapFile(WKN_STATUS *status, PVOID *buffer, PVOID handle)
{
    FILE_COPY *f = handle;
    KIRQL old;
    *buffer = NULL;
    if (!f) { *status = WKN_FAILURE; return; }
    KeAcquireSpinLock(&hostLock, &old);
    if (f->Mapped) {
        *status = WKN_ALREADY_MAPPED;
    } else {
        f->Mapped = TRUE;
        *buffer = f->Data;
        *status = WKN_SUCCESS;
    }
    KeReleaseSpinLock(&hostLock, old);
}

VOID NDISAPI NdisUnmapFile(PVOID handle)
{
    FILE_COPY *f = handle;
    KIRQL old;
    if (!f) return;
    KeAcquireSpinLock(&hostLock, &old);
    f->Mapped = FALSE;
    KeReleaseSpinLock(&hostLock, old);
}

VOID NDISAPI NdisCloseFile(PVOID handle)
{
    if (handle) ExFreePool(handle);
}

/* ------------------------------------------------------------ the services of a PCI adapter (question 214) */


/* ------------------------------------------------------------ settling operations (the loop) */

/* A translator's operation finished, its callback (if any) delivered. */
static void opDone(WKN_ADAPTER *a)
{
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    --a->OpsOpen;
    KeReleaseSpinLock(&a->Lock, old);
}

static void freeSend(WKN_SEND *s)
{
    WkNdisUnmapSend(s);
    if (s->Mdl) IoFreeMdl(s->Mdl);
    if (s->Packet) ExFreePool(s->Packet);
    ExFreePool(s);
}

static void unlinkInMiniportLocked(WKN_ADAPTER *a, WKN_SEND *s)
{
    WKN_SEND **p;
    for (p = &a->InMiniport; *p; p = &(*p)->Next) if (*p == s) { *p = s->Next; s->Next = NULL; return; }
}

/* A send's SendDone, to the instance and claim that gave it, and its record
 * freed; nothing of the adapter's lock held. */
static void finishSend(WKN_ADAPTER *a, WKN_SEND *s, WKN_STATUS status)
{
    WKN_CLIENT c;
    WKN_PCI_LOG(a, ("wkndis pci %p: send done %p status=%08lx\n", a, s->Packet, status));
    if (s->Owner.Instance == WKN_OWNER_DOOR) {
        WkNdisDoorSendDone(s->Cookie, s->Owner.Generation, status);   /* the supplicant's door (wkndwpa.c) */
    } else if (beginCallback(s->Owner, TRUE, &c)) {
        if (c.SendDone) c.SendDone(c.Context, s->Cookie, status);
        endCallback(s->Owner);
    }
    freeSend(s);
    opDone(a);
}

static CANCELSEND cancelHandler(WKN_ADAPTER *a)
{
    WKN_CHARS *c = &a->Driver->Chars;
    return c->MajorNdisVersion == 5 && c->MinorNdisVersion == 1 ? (CANCELSEND)c->CancelSendPacketsHandler : NULL;
}

static BOOLEAN matchesCancel(WKN_SEND *s, const WKN_OWNER *owner, PVOID binding, PVOID id)
{
    return s->Owner.Instance != WKN_OWNER_DOOR &&
        (!owner || (s->Owner.Instance == owner->Instance && s->Owner.Generation == owner->Generation)) &&
        (!binding || s->Binding == binding) && (!id || NdisGetPacketCancelId(s->Packet) == id);
}

typedef struct {
    WKN_WORK Item;
    KEVENT Done;
    WKN_OWNER Owner;
    BOOLEAN Notified;
} WKN_CANCEL_DRAIN;

/* Called with the adapter lock held. Only close or an explicit cancel
 * removes unsent copies. A reset leaves the queue for normal dispatch. */
static BOOLEAN markCancelsLocked(WKN_ADAPTER *a, const WKN_OWNER *owner, PVOID binding, PVOID id,
    BOOLEAN abortQueued)
{
    WKN_SEND *s;
    BOOLEAN marked = FALSE;
    BOOLEAN canNotify = cancelHandler(a) && !a->ShutdownTaken && a->Phase == WKN_PHASE_READY;
    for (s = a->InMiniport; s; s = s->Next) {
        /* A refused send may go back to the queue after close has swept it. */
        if ((canNotify || (abortQueued && s->State == WKN_OP_IN_HANDLER)) &&
            !s->Completed && matchesCancel(s, owner, binding, id)) {
            s->CancelRequested = TRUE;
            marked = TRUE;
        }
    }
    if (canNotify && marked && abortQueued) postLocked(a, &a->CancelSendItem, WKN_W_CANCEL_SEND);
    if (abortQueued) {
        WKN_NODE **link = &a->Sends.Head, *previous = NULL;
        while (*link) {
            WKN_NODE *node = *link;
            s = CONTAINING_RECORD(node, WKN_SEND, Node);
            if (matchesCancel(s, owner, binding, id)) {
                *link = node->Next;
                if (a->Sends.Tail == node) a->Sends.Tail = previous;
                --a->Sends.Queued;
                marked = TRUE;
                postLocked(a, &s->Item, WKN_W_ABORT_SEND);
            } else {
                previous = node;
                link = &node->Next;
            }
        }
    }
    return canNotify && marked;
}

/* The work loop owns the send records while calling the miniport. An
 * inline NdisMSendComplete can post a completion but cannot free one. */
static void cancelPendingSends(WKN_ADAPTER *a)
{
    CANCELSEND handler = cancelHandler(a);
    WKN_SEND *s;
    KIRQL old;
    if (!handler) return;
    for (;;) {
        PVOID id = NULL;
        KeAcquireSpinLock(&a->Lock, &old);
        if (a->ShutdownTaken || a->Phase != WKN_PHASE_READY) {
            KeReleaseSpinLock(&a->Lock, old);
            return;
        }
        for (s = a->InMiniport; s; s = s->Next) {
            if (s->State == WKN_OP_IN_MINIPORT && !s->Completed && s->CancelRequested && !s->CancelIssued) {
                s->CancelIssued = TRUE;
                id = NdisGetPacketCancelId(s->Packet);
                break;
            }
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (!s) return;
        if (id) handler(ctxOf(a), id);
    }
}

static WK_DIAG_PUBLISH diagPublish;

/* Bound by the loader before it makes the NDIS image available. */
VOID NTAPI WkNdisBindDiag(WK_DIAG_PUBLISH publish)
{
    diagPublish = publish;
}

/* Resident, <= DISPATCH_LEVEL (Windows 2000 DDK spin-lock contract).
 * WKNDIS6 holds its core/face lock. The bound backend takes only its
 * table lock and does not call back into WKNDIS6. */
VOID NTAPI WkNdisPublishRouteDiag(ULONG operation, WK_DIAG_TICKET *ticket,
    const WK_DIAG_ROW *row, ULONG refreshTick)
{
    if (diagPublish) diagPublish(operation, ticket, row, refreshTick);
}

/* Adapter lock held, or exclusive ownership during AddDevice. The query
 * never takes this lock. Query/set and completion may run at DISPATCH_LEVEL
 * (Windows 2000 DDK ndis.h, MiniportQueryInformation and NdisMQueryInformationComplete). */
static void diagAdapter(WKN_ADAPTER *a, ULONG operation)
{
    if (!a->Driver->RouteA)
        WkNdisPublishRouteDiag(operation, &a->DiagTicket, &a->DiagRow, a->DiagRefresh);
}

static void diagLifecycle(WKN_ADAPTER *a, ULONG lifecycle)
{
    a->DiagRow.Lifecycle = lifecycle;
    diagAdapter(a, WK_DIAG_UPDATE);
}

static void diagRequestDone(WKN_ADAPTER *a, WKN_REQUEST *r)
{
    ULONG count = 0;
    BOOLEAN bss;
    KIRQL old;
    if (!r->DiagCounted) return;
    /* finishRequest owns this completed request. newRequest allocated its
     * inline data in NonPagedPool so the walk can run at DISPATCH_LEVEL,
     * without holding the adapter lock. */
    bss = r->Status == WKN_SUCCESS && !r->Set && r->Oid == WKN_OID_802_11_BSSID_LIST &&
        r->Done <= r->Length && WkDiagLegacyBss(r->Data, r->Done, &count);
    KeAcquireSpinLock(&a->Lock, &old);
    if (r->Status != WKN_SUCCESS) {
        ++a->DiagRow.OidFailed;
    } else if (bss) {
        a->DiagWireless = TRUE;
        a->DiagRow.BssCount = count;
        a->DiagRow.Valid |= WK_DIAG_BSS_COUNT | WK_DIAG_BSS_AGE;
        if (a->DiagRow.Association) a->DiagRow.Valid |= WK_DIAG_ASSOCIATION;
        NdisGetSystemUpTime(&a->DiagRefresh);
    } else if (!r->Set && r->Done <= r->Length &&
               WkWpaWireless(r->Oid, r->Status, r->Done) == WKN_WPA_YES) {
        a->DiagWireless = TRUE;
        if (a->DiagRow.Association) a->DiagRow.Valid |= WK_DIAG_ASSOCIATION;
    }
    diagAdapter(a, WK_DIAG_UPDATE);
    KeReleaseSpinLock(&a->Lock, old);
}

static void freeRequest(WKN_REQUEST *r) { ExFreePool(r); }

/* A request's end: a translator's buffer written and its RequestDone given
 * only while its claim is current; the address read's event set. */
static void finishRequest(WKN_ADAPTER *a, WKN_REQUEST *r)
{
    WKN_CLIENT c;
    diagRequestDone(a, r);
    if (r->Kind == WKN_RQ_ADDRESS) {
        if (r->Status == WKN_SUCCESS && r->Done >= 6) copy(a->Address, r->Data, 6);
        KeSetEvent(r->Event, 0, FALSE);
        return;                          /* the waiter frees it */
    }
    if (r->Kind == WKN_RQ_TRANSLATOR && r->Owner.Instance == WKN_OWNER_DOOR) {
        WkNdisDoorRequestDone(r->Cookie, r->Owner.Generation, r->Status, r->Data, r->Done, r->Needed);
    } else if (r->Kind == WKN_RQ_TRANSLATOR && beginCallback(r->Owner, TRUE, &c)) {
        if (!r->Set && r->UserBuffer) copy(r->UserBuffer, r->Data, r->Done < r->Length ? r->Done : r->Length);
        if (c.RequestDone) c.RequestDone(c.Context, r->Cookie, r->Status, r->Done, r->Needed);
        endCallback(r->Owner);
    }
    if (r->Kind == WKN_RQ_TRANSLATOR) opDone(a);
    freeRequest(r);
}

/* What a successful set of an addressing OID leaves to replay after an
 * addressing reset, and a failed replay's status made the reset's, so that
 * its ResetDone does not report settings it could not give back (question
 * 250); the adapter's lock held. */
static void keepAddressingLocked(WKN_ADAPTER *a, WKN_REQUEST *r)
{
    if (r->Set && r->Oid == OID_GEN_CURRENT_PACKET_FILTER)
        WKN_PCI_LOGR(a, ("wkndis pci %p: packet filter done replay=%u status=%08lx\n",
            a, (UINT)(r->Kind == WKN_RQ_REPLAY), r->Status));
    if (r->Kind == WKN_RQ_REPLAY && r->Status != WKN_SUCCESS && a->ResetStatus == WKN_SUCCESS) {
        a->ResetStatus = r->Status;
        DbgPrint("wkndis: replay of OID %08lx after a reset failed (%08lx)\n", r->Oid, r->Status);
    }
    if (!r->Set || r->Status != WKN_SUCCESS || r->Kind != WKN_RQ_TRANSLATOR) return;
    if (r->Oid == OID_GEN_CURRENT_PACKET_FILTER && r->Length >= 4) { copy(&a->Filter, r->Data, 4); a->FilterSaved = TRUE; }
    else if (r->Oid == OID_GEN_CURRENT_LOOKAHEAD && r->Length >= 4) { copy(&a->Lookahead, r->Data, 4); a->LookaheadSaved = TRUE; }
    else if (r->Oid == OID_802_3_MULTICAST_LIST) {
        if (r->Length <= sizeof(a->Multicast)) {
            copy(a->Multicast, r->Data, r->Length);
            a->MulticastLength = r->Length;
            a->MulticastSaved = TRUE;
        } else {
            a->MulticastSaved = FALSE;
            DbgPrint("wkndis: multicast list of %lu bytes not kept for a replay\n", r->Length);
        }
    }
}

static WKN_REQUEST *newRequest(ULONG length)
{
    ULONG overhead = FIELD_OFFSET(WKN_REQUEST, Data) + 4;
    WKN_REQUEST *r;
    if (length > 0xffffffffUL - overhead) return NULL;
    r = ExAllocatePoolWithTag(NonPagedPool, overhead + length, TAG);
    if (r) zero(r, overhead + length);
    if (r) r->Length = length;
    return r;
}

/* The replays an addressing reset asks for, queued ahead of every other
 * request: the multicast list, the look-ahead, then the packet filter; the
 * adapter's lock held. */
static void queueReplaysLocked(WKN_ADAPTER *a)
{
    ULONG oids[3], i;
    PVOID data[3];
    ULONG lengths[3], n = 0;
    if (a->MulticastSaved) { oids[n] = OID_802_3_MULTICAST_LIST; data[n] = a->Multicast; lengths[n++] = a->MulticastLength; }
    if (a->LookaheadSaved) { oids[n] = OID_GEN_CURRENT_LOOKAHEAD; data[n] = &a->Lookahead; lengths[n++] = 4; }
    if (a->FilterSaved) { oids[n] = OID_GEN_CURRENT_PACKET_FILTER; data[n] = &a->Filter; lengths[n++] = 4; }
    for (i = 0; i < n; ++i) {
        /* Pool under the adapter's lock: at DISPATCH_LEVEL from nonpaged
         * pool, which a spin lock allows. */
        WKN_REQUEST *r = newRequest(lengths[i]);
        if (!r) {
            DbgPrint("wkndis: no pool to replay OID %08lx after a reset\n", oids[i]);
            a->ResetStatus = WKN_RESOURCES;  /* the reset reported failed (question 250) */
            continue;
        }
        r->Kind = WKN_RQ_REPLAY;
        r->Set = TRUE;
        r->Oid = oids[i];
        copy(r->Data, data[i], lengths[i]);
        if (a->ReplayTail) a->ReplayTail->Next = r; else a->ReplayHead = r;
        a->ReplayTail = r;
    }
}

/* A reset finished, replays included: its waiters given ResetDone. */
static void finishReset(WKN_ADAPTER *a, WKN_RESET_WAITER *w, WKN_STATUS status)
{
    while (w) {
        WKN_RESET_WAITER *n = w->Next;
        WKN_CLIENT c;
        if (beginCallback(w->Owner, TRUE, &c)) {
            if (c.ResetDone) c.ResetDone(c.Context, status);
            endCallback(w->Owner);
        }
        ExFreePool(w);
        opDone(a);
        w = n;
    }
}

/* The reset's completion (from its handler's answer or NdisMResetComplete),
 * the adapter's lock held: every send and request given to the miniport
 * before it and not completed is settled as aborted, as a reset leaves
 * them, and a later completion of one is ignored; an addressing reset
 * queues its replays; the waiters to tell when done are returned in *done
 * with the sends and request to settle. */
static void resetCompletedLocked(WKN_ADAPTER *a, WKN_STATUS status, BOOLEAN addressing,
    WKN_RESET_WAITER **done, WKN_SEND **sends, WKN_REQUEST **request)
{
    WKN_SEND **p = &a->InMiniport;
    *done = NULL;
    *sends = NULL;
    *request = NULL;
    WKN_PCI_LOGR(a, ("wkndis pci %p: MiniportReset complete #%lu status=%08lx addressing=%u\n",
        a, a->ResetGeneration, status, (UINT)addressing));
    while (*p) {
        WKN_SEND *s = *p;
        if (s->ResetGeneration < a->ResetGeneration && !s->Completed) {
            *p = s->Next;
            s->State = WKN_OP_ABANDONED;
            WkNdisSendCompleted(&a->Sends);
            s->Next = *sends;
            *sends = s;
        } else {
            p = &s->Next;
        }
    }
    if (a->RequestInMiniport && a->RequestInMiniport->ResetGeneration < a->ResetGeneration && !a->RequestInMiniport->Completed) {
        *request = a->RequestInMiniport;
        a->RequestInMiniport = NULL;
        (*request)->Status = WKN_REQUEST_ABORTED;
        (*request)->State = WKN_OP_DONE;
    }
    a->ResetStatus = status;
    if (addressing && status == WKN_SUCCESS && a->Phase == WKN_PHASE_READY) queueReplaysLocked(a);
    if (a->ReplayHead) {
        a->ResetState = WKN_RESET_REPLAYING;
    } else {
        a->ResetState = WKN_RESET_IDLE;
        WKN_PCI_LOGR(a, ("wkndis pci %p: reset end #%lu cause=%s status=%08lx\n",
            a, a->ResetGeneration, a->PciResetCause, a->ResetStatus));
        *done = a->ResetServing;
        a->ResetServing = NULL;
    }
}

static void abandonSends(WKN_ADAPTER *a, WKN_SEND *sends)
{
    while (sends) {
        WKN_SEND *n = sends->Next;
        KIRQL old;
        /* An abandoned send's record stays (Abandoned) until a completion
         * naming its packet or the halt, so that the miniport's late
         * completion of it is recognised. */
        WKN_CLIENT c;
        WKN_PCI_LOG(a, ("wkndis pci %p: send done %p status=%08lx (reset)\n",
            a, sends->Packet, WKN_REQUEST_ABORTED));
        if (sends->Owner.Instance == WKN_OWNER_DOOR) {
            WkNdisDoorSendDone(sends->Cookie, sends->Owner.Generation, WKN_REQUEST_ABORTED);
        } else if (beginCallback(sends->Owner, TRUE, &c)) {
            if (c.SendDone) c.SendDone(c.Context, sends->Cookie, WKN_REQUEST_ABORTED);
            endCallback(sends->Owner);
        }
        KeAcquireSpinLock(&a->Lock, &old);
        sends->Next = a->Abandoned;
        a->Abandoned = sends;
        --a->OpsOpen;
        KeReleaseSpinLock(&a->Lock, old);
        sends = n;
    }
}

/* drainRemoved's retirement, in the loop. Interrupt work that arrived after
 * the drain posted it wins: nothing is retired and the drain's grace period
 * starts again. Each retired send moves from InMiniport to Abandoned under
 * one hold of the lock, so the miniport's completion always finds it in one
 * of the two; Retiring keeps the record alive while its instance is told,
 * and a completion meanwhile only marks it (LateDone) for freeing after. */
/* The synchronized step's part (WkNdisRetireLocked, possibly at DIRQL inside
 * the interrupt lock): the miniport's list detached whole, in constant time. */
static void detachRetiredLocked(WKN_ADAPTER *a)
{
    a->RetireDetached = a->InMiniport;
    a->InMiniport = NULL;
}

/* After the synchronized step, the adapter's lock still held: completed
 * sends go back to the miniport's list (their completion item settles them),
 * the others to Abandoned, retired. A completion meanwhile waits for the lock. */
static void publishRetiredLocked(WKN_ADAPTER *a)
{
    WKN_SEND *s = a->RetireDetached, *n, **keep = &a->InMiniport;
    a->RetireDetached = NULL;
    while (*keep) keep = &(*keep)->Next;     /* their order kept, after any there */
    for (; s; s = n) {
        n = s->Next;
        if (s->Completed) {
            s->Next = NULL;
            *keep = s;
            keep = &s->Next;
            continue;
        }
        s->State = WKN_OP_ABANDONED;
        s->Retiring = TRUE;
        s->LateDone = FALSE;
        WkNdisSendCompleted(&a->Sends);
        s->Next = a->Abandoned;
        a->Abandoned = s;
    }
}

static void doRetire(WKN_ADAPTER *a)
{
    WKN_SEND **p, *s, *late;
    WKN_CLIENT c;
    WKN_OWNER owner;
    PVOID cookie;
    KIRQL old;
    BOOLEAN retired;
    KeAcquireSpinLock(&a->Lock, &old);
    retired = WkNdisRetireLocked(a, detachRetiredLocked);
    if (retired) publishRetiredLocked(a);
    KeReleaseSpinLock(&a->Lock, old);
    if (!retired) {
        DbgPrint("wkndis: surprise removal: interrupt work came first; nothing retired\n");
        return;
    }
    for (;;) {
        KeAcquireSpinLock(&a->Lock, &old);
        for (s = a->Abandoned; s && !s->Retiring; s = s->Next) ;
        if (s) { owner = s->Owner; cookie = s->Cookie; }
        KeReleaseSpinLock(&a->Lock, old);
        if (!s) break;
        WKN_PCI_LOG(a, ("wkndis pci %p: send done %p status=%08lx (retired)\n", a, s->Packet, WKN_REQUEST_ABORTED));
        if (owner.Instance == WKN_OWNER_DOOR) {
            WkNdisDoorSendDone(cookie, owner.Generation, WKN_REQUEST_ABORTED);
        } else if (beginCallback(owner, TRUE, &c)) {
            if (c.SendDone) c.SendDone(c.Context, cookie, WKN_REQUEST_ABORTED);
            endCallback(owner);
        }
        late = NULL;
        KeAcquireSpinLock(&a->Lock, &old);
        s->Retiring = FALSE;
        --a->OpsOpen;
        if (s->LateDone) {
            for (p = &a->Abandoned; *p; p = &(*p)->Next) if (*p == s) { *p = s->Next; late = s; break; }
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (late) freeSend(late);
    }
}

static void settleReset(WKN_ADAPTER *a, WKN_RESET_WAITER *done, WKN_SEND *sends, WKN_REQUEST *request, WKN_STATUS status)
{
    abandonSends(a, sends);
    if (request) finishRequest(a, request);
    if (done) finishReset(a, done, status);
    /* The reset's end, to the door's session, with no status: the host goes
     * on taking calls after a failed reset, so the session's admission
     * reopens either way. */
    WkNdisDoorStatus(a, WKN_RESET_END, NULL, 0);
}

/* ------------------------------------------------------------ the loop's work */

static void doReceive(WKN_ADAPTER *a, WKN_RX *rx)
{
    WKN_OWNER o;
    WKN_CLIENT c;
    KIRQL old;
    if (a->Phase == WKN_PHASE_READY && boundOwner(a, &o) && beginCallback(o, FALSE, &c)) {
        if (c.Receive) c.Receive(c.Context, rx->Frame, rx->Length);
        endCallback(o);
    }
    if (a->Phase == WKN_PHASE_READY) WkNdisDoorReceive(a, rx->Frame, rx->Length);   /* its EAPOL frames */
    if (rx->Mdl) IoFreeMdl(rx->Mdl);
    if (rx->Packet) ExFreePool(rx->Packet);
    ExFreePool(rx);
    KeAcquireSpinLock(&a->Lock, &old);
    --a->RxPending;
    KeReleaseSpinLock(&a->Lock, old);
}

static void doStatus(WKN_ADAPTER *a, WKN_STATUS_ITEM *st)
{
    WKN_OWNER o;
    WKN_CLIENT c;
    if (a->Phase == WKN_PHASE_READY && boundOwner(a, &o) && beginCallback(o, FALSE, &c)) {
        if (st->Item.Kind == WKN_W_STATUS) { if (c.Status) c.Status(c.Context, st->Status, st->Data, st->Length); }
        else if (c.StatusComplete) c.StatusComplete(c.Context);
        endCallback(o);
    }
    ExFreePool(st);
}

static void doReturns(WKN_ADAPTER *a)
{
    WKN_PACKET *list;
    ULONG n = 0;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    list = a->ReturnReady;
    a->ReturnReady = NULL;
    KeReleaseSpinLock(&a->Lock, old);
    while (list) {
        WKN_PACKET *next = *(WKN_PACKET **)list->WrapperReserved;
        ((RETURNPACKET)a->Driver->Chars.ReturnPacketHandler)(ctxOf(a), list);
        list = next;
        ++n;
    }
    KeAcquireSpinLock(&a->Lock, &old);
    a->ReturnsOut -= n;
    KeReleaseSpinLock(&a->Lock, old);
}

/* Whether the miniport, having no hang check, holds a send (a serialized
 * miniport's) or a request it was given at least two hang periods ago,
 * unless its attributes say to ignore such time-outs (question 248); the
 * adapter's lock held. */
static BOOLEAN timedOutLocked(WKN_ADAPTER *a)
{
    WKN_SEND *s;
    if (!(a->Attributes & NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT) && a->RequestInMiniport &&
        a->HangTick - a->RequestInMiniport->GivenTick >= 3)
        return TRUE;
    if (!serialized(a) || (a->Attributes & NDIS_ATTRIBUTE_IGNORE_PACKET_TIMEOUT)) return FALSE;
    for (s = a->InMiniport; s; s = s->Next)
        if (!s->Completed && a->HangTick - s->GivenTick >= 3) return TRUE;
    return FALSE;
}

/* The hang check, one of the miniport's handlers; a TRUE answer asks for a
 * reset unless one is already asked or running. A miniport without one is
 * reset when it holds a send or request past the time-out instead. Set
 * again while the adapter is ready. */
static void doHang(WKN_ADAPTER *a)
{
    KIRQL old;
    BOOLEAN check;
    BOOLEAN hung = FALSE;
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->ShutdownTaken) { KeReleaseSpinLock(&a->Lock, old); return; }
    ++a->HangTick;
    check = a->Phase == WKN_PHASE_READY && a->ResetState == WKN_RESET_IDLE && a->Driver->Chars.CheckForHangHandler;
    if (a->Phase == WKN_PHASE_READY && a->ResetState == WKN_RESET_IDLE && !a->Driver->Chars.CheckForHangHandler &&
        a->Driver->Chars.ResetHandler && timedOutLocked(a)) {
        a->ResetState = WKN_RESET_WANTED;
        WKN_PCI_RESET_CAUSE(a, "host timeout");
        hung = TRUE;
    }
    /* While initializing: the permanent-address read, held as long, unless
     * the attributes waive request time-outs (question 261). */
    if (a->Phase == WKN_PHASE_INITIALIZING && a->ResetState == WKN_RESET_IDLE && a->Driver->Chars.ResetHandler &&
        !(a->Attributes & NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT) && a->RequestInMiniport &&
        a->RequestInMiniport->Kind == WKN_RQ_ADDRESS && a->HangTick - a->RequestInMiniport->GivenTick >= 3) {
        a->ResetState = WKN_RESET_WANTED;
        WKN_PCI_RESET_CAUSE(a, "address query timeout");
        hung = TRUE;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (hung) DbgPrint("wkndis: a send or request held past the time-out; the miniport is reset\n");
    if (check) {
        BOOLEAN result = ((CHECKFORHANG)a->Driver->Chars.CheckForHangHandler)(ctxOf(a));
        if (result) { WKN_PCI_DUMP(a); WKN_PCI_LOGR(a, ("wkndis pci %p: CheckForHang tick=%lu result=%u\n", a, a->HangTick, (UINT)result)); }
        else WKN_PCI_LOG(a, ("wkndis pci %p: CheckForHang tick=%lu result=%u\n", a, a->HangTick, (UINT)result));
        if (result && a->Driver->Chars.ResetHandler) {
            KeAcquireSpinLock(&a->Lock, &old);
            if (a->Phase == WKN_PHASE_READY && a->ResetState == WKN_RESET_IDLE) {
                a->ResetState = WKN_RESET_WANTED;
                WKN_PCI_RESET_CAUSE(a, "CheckForHang");
            }
            KeReleaseSpinLock(&a->Lock, old);
        }
    }
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->Phase == WKN_PHASE_READY || a->Phase == WKN_PHASE_INITIALIZING) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)a->HangSeconds * 10000000;
        a->HangSet = TRUE;
        KeSetTimer(&a->HangTimer, due, &a->HangDpc);
    }
    KeReleaseSpinLock(&a->Lock, old);
}

/* The withdrawal, in the loop so that it falls between two of the
 * miniport's handlers: nothing more is taken; what was queued and not given
 * is failed as removed; a reset asked and not started is answered so; the
 * hang check stops. What the miniport holds is settled by its completions,
 * which the loop goes on taking. */
static void doWithdraw(WKN_ADAPTER *a)
{
    WKN_NODE *sends;
    WKN_REQUEST *requests, *replays;
    WKN_RESET_WAITER *waiters = NULL, *served = NULL;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    markCancelsLocked(a, NULL, NULL, NULL, FALSE);
    KeReleaseSpinLock(&a->Lock, old);
    cancelPendingSends(a);
    KeAcquireSpinLock(&a->Lock, &old);
    /* Publish withdrawal after cancel handlers return so that the
     * surprise-removal notification cannot run alongside them. */
    a->Phase = WKN_PHASE_WITHDRAWN;
    sends = WkNdisSendWithdraw(&a->Sends);
    requests = a->RequestHead;
    a->RequestHead = a->RequestTail = NULL;
    /* Replays not yet given are dropped; a reset replaying ends with the
     * one in the miniport, or now. */
    replays = a->ReplayHead;
    a->ReplayHead = a->ReplayTail = NULL;
    if (a->ResetState == WKN_RESET_REPLAYING && !(a->RequestInMiniport && a->RequestInMiniport->Kind == WKN_RQ_REPLAY)) {
        a->ResetState = WKN_RESET_IDLE;
        WKN_PCI_LOGR(a, ("wkndis pci %p: reset end #%lu cause=%s status=%08lx (withdrawal)\n",
            a, a->ResetGeneration, a->PciResetCause, a->ResetStatus));
        served = a->ResetServing;
        a->ResetServing = NULL;
    }
    if (a->ResetState == WKN_RESET_WANTED) {
        waiters = a->ResetWaiters;
        a->ResetWaiters = NULL;
        a->ResetState = WKN_RESET_IDLE;
    }
    if (a->HangSet && KeCancelTimer(&a->HangTimer)) a->HangSet = FALSE;
    unpostLocked(a, &a->HangItem);
    KeReleaseSpinLock(&a->Lock, old);
    while (replays) { WKN_REQUEST *n = replays->Next; freeRequest(replays); replays = n; }
    finishReset(a, served, a->ResetStatus);
    while (sends) {
        WKN_NODE *n = sends->Next;
        finishSend(a, CONTAINING_RECORD(sends, WKN_SEND, Node), WKN_ADAPTER_REMOVED);
        sends = n;
    }
    while (requests) {
        WKN_REQUEST *n = requests->Next;
        requests->Status = WKN_ADAPTER_REMOVED;
        finishRequest(a, requests);
        requests = n;
    }
    finishReset(a, waiters, WKN_ADAPTER_REMOVED);
}

static void doItem(WKN_ADAPTER *a, WKN_WORK *w, PVOID firingContext)
{
    KIRQL old;
    switch (w->Kind) {
    case WKN_W_SEND_DONE: {
        WKN_SEND *s = CONTAINING_RECORD(w, WKN_SEND, Item);
        BOOLEAN finish = FALSE;
        KeAcquireSpinLock(&a->Lock, &old);
        s->Completed = FALSE;
        if (s->State == WKN_OP_IN_MINIPORT) {
            unlinkInMiniportLocked(a, s);
            WkNdisSendCompleted(&a->Sends);
            s->State = WKN_OP_DONE;
            finish = TRUE;
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (finish) finishSend(a, s, s->CompleteStatus);
        break;
    }
    case WKN_W_REQUEST_DONE: {
        WKN_REQUEST *r = CONTAINING_RECORD(w, WKN_REQUEST, Item);
        BOOLEAN finish = FALSE;
        WKN_RESET_WAITER *done = NULL;
        KeAcquireSpinLock(&a->Lock, &old);
        r->Completed = FALSE;
        if (r->State == WKN_OP_IN_MINIPORT && a->RequestInMiniport == r) {
            a->RequestInMiniport = NULL;
            r->State = WKN_OP_DONE;
            keepAddressingLocked(a, r);
            if (r->Kind == WKN_RQ_REPLAY && a->ResetState == WKN_RESET_REPLAYING && !a->ReplayHead) {
                a->ResetState = WKN_RESET_IDLE;
                WKN_PCI_LOGR(a, ("wkndis pci %p: reset end #%lu cause=%s status=%08lx\n",
                    a, a->ResetGeneration, a->PciResetCause, a->ResetStatus));
                done = a->ResetServing;
                a->ResetServing = NULL;
            }
            finish = TRUE;
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (finish) finishRequest(a, r);
        if (done) finishReset(a, done, a->ResetStatus);
        break;
    }
    case WKN_W_RESET_DONE: {
        WKN_RESET_WAITER *done;
        WKN_SEND *sends;
        WKN_REQUEST *request;
        WKN_STATUS status;
        BOOLEAN mine;
        KeAcquireSpinLock(&a->Lock, &old);
        mine = a->ResetState == WKN_RESET_RUNNING && a->ResetCompleted;
        a->ResetCompleted = FALSE;
        status = a->ResetStatus;
        if (mine) {
            resetCompletedLocked(a, status, a->ResetAddressing, &done, &sends, &request);
            status = a->ResetStatus;     /* a replay with no pool makes it a failure (question 250) */
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (mine) settleReset(a, done, sends, request, status);
        break;
    }
    case WKN_W_CANCEL_SEND:
        cancelPendingSends(a);
        break;
    case WKN_W_CANCEL_DRAIN: {
        WKN_CANCEL_DRAIN *drain = CONTAINING_RECORD(w, WKN_CANCEL_DRAIN, Item);
        WKN_SEND *s;
        KeAcquireSpinLock(&a->Lock, &old);
        /* The loop has run the sweep, but shutdown may have fenced it.
         * A send already completed needs no notification. */
        for (s = a->InMiniport; s; s = s->Next)
            if (!s->Completed && !s->CancelIssued && matchesCancel(s, &drain->Owner, NULL, NULL)) break;
        drain->Notified = s == NULL;
        KeReleaseSpinLock(&a->Lock, old);
        KeSetEvent(&drain->Done, 0, FALSE);
        break;
    }
    case WKN_W_ABORT_SEND:
        finishSend(a, CONTAINING_RECORD(w, WKN_SEND, Item), WKN_REQUEST_ABORTED);
        break;
    case WKN_W_RETIRE:
        doRetire(a);
        break;
    case WKN_W_RESOURCES:
        KeAcquireSpinLock(&a->Lock, &old);
        WkNdisSendResources(&a->Sends);
        KeReleaseSpinLock(&a->Lock, old);
        break;
    case WKN_W_RECEIVE:
        doReceive(a, CONTAINING_RECORD(w, WKN_RX, Item));
        break;
    case WKN_W_TRANSFER_DONE: {
        WKN_RX *rx = CONTAINING_RECORD(w, WKN_RX, Item);
        WKN_RX **p;
        KeAcquireSpinLock(&a->Lock, &old);
        for (p = &a->Transfers; *p; p = &(*p)->Next) if (*p == rx) { *p = rx->Next; break; }
        KeReleaseSpinLock(&a->Lock, old);
        if (rx->TransferStatus != WKN_SUCCESS || rx->Transferred != rx->Expect) rx->Length = 0;
        if (rx->Length) doReceive(a, rx);
        else {
            IoFreeMdl(rx->Mdl);
            ExFreePool(rx->Packet);
            ExFreePool(rx);
            KeAcquireSpinLock(&a->Lock, &old);
            --a->RxPending;
            KeReleaseSpinLock(&a->Lock, old);
        }
        break;
    }
    case WKN_W_STATUS:
    case WKN_W_STATUS_DONE:
        doStatus(a, CONTAINING_RECORD(w, WKN_STATUS_ITEM, Item));
        break;
    case WKN_W_RETURNS:
        doReturns(a);
        break;
    case WKN_W_TIMER: {
        WKN_TIMER *r = CONTAINING_RECORD(w, WKN_TIMER, Item);
        WKN_MINIPORT_TIMER *t = r->Timer;
        WKN_PCI_LOG(a, ("wkndis pci %p: timer %08lx\n", a, t ? (ULONG)t->MiniportTimerFunction : 0));
        if (t && a->Phase != WKN_PHASE_HALTED)
            ((TIMERFUNCTION)t->MiniportTimerFunction)(NULL, firingContext, NULL, NULL);
        break;
    }
    case WKN_W_DMA_COMPLETE:
        WkNdisCompleteDmaWork(a, w);
        break;
    case WKN_W_INTERRUPT:
        WkNdisRunInterrupt(a);
        break;
    case WKN_W_HANG:
        doHang(a);
        break;
    case WKN_W_SHUTDOWN:
        /* Record 0043, section 3.2: later traffic stays queued. */
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
        a->ShutdownTaken = TRUE;
        KeReleaseSpinLockFromDpcLevel(&a->Lock);
        break;
    case WKN_W_WITHDRAW:
        doWithdraw(a);
        break;
    case WKN_W_RETURNED:
        deliverReturned(a);
        break;
    default:
        break;
    }
}

/* What the loop gives the miniport next, chosen under the adapter's lock:
 * a reset asked for; else a replay, else (no reset in the miniport) a
 * request when none is in it; else a send the queue allows. */
enum { GIVE_NONE, GIVE_RESET, GIVE_REQUEST, GIVE_SEND };

static int chooseLocked(WKN_ADAPTER *a, WKN_REQUEST **r, WKN_SEND **s)
{
    WKN_NODE *n;
    if (a->ShutdownTaken) return GIVE_NONE;
    if (a->Phase != WKN_PHASE_READY) {
        /* The address read runs before the adapter is ready to translators,
         * and the reset that a held address read asks for. */
        if (a->Phase == WKN_PHASE_INITIALIZING && a->ResetState == WKN_RESET_WANTED) return GIVE_RESET;
        if (a->Phase == WKN_PHASE_INITIALIZING && !a->RequestInMiniport && a->RequestHead && a->RequestHead->Kind == WKN_RQ_ADDRESS) {
            *r = a->RequestHead;
            a->RequestHead = (*r)->Next;
            if (!a->RequestHead) a->RequestTail = NULL;
            return GIVE_REQUEST;
        }
        return GIVE_NONE;
    }
    if (a->ResetState == WKN_RESET_WANTED) return GIVE_RESET;
    if (!a->RequestInMiniport) {
        if (a->ResetState == WKN_RESET_REPLAYING && a->ReplayHead) {
            *r = a->ReplayHead;
            a->ReplayHead = (*r)->Next;
            if (!a->ReplayHead) a->ReplayTail = NULL;
            return GIVE_REQUEST;
        }
        if (a->ResetState == WKN_RESET_IDLE && a->RequestHead) {
            *r = a->RequestHead;
            a->RequestHead = (*r)->Next;
            if (!a->RequestHead) a->RequestTail = NULL;
            return GIVE_REQUEST;
        }
    }
    if (a->ResetState == WKN_RESET_IDLE && (n = WkNdisSendTake(&a->Sends)) != NULL) {
        *s = CONTAINING_RECORD(n, WKN_SEND, Node);
        /* Keep the send visible to a close even before its handler starts. */
        (*s)->State = WKN_OP_IN_HANDLER;
        (*s)->ResetGeneration = a->ResetGeneration;
        (*s)->GivenTick = a->HangTick;
        (*s)->Next = a->InMiniport;
        a->InMiniport = *s;
        return GIVE_SEND;
    }
    return GIVE_NONE;
}

static void giveReset(WKN_ADAPTER *a)
{
    BOOLEAN addressing = FALSE;
    WKN_STATUS st;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    /* Chosen under the lock and taken under it again: a failed start may
     * have dropped the reset in between, and halts once it sees none. */
    if (a->ResetState != WKN_RESET_WANTED || (a->Phase != WKN_PHASE_READY && a->Phase != WKN_PHASE_INITIALIZING)) {
        KeReleaseSpinLock(&a->Lock, old);
        return;
    }
    a->ResetState = WKN_RESET_RUNNING;
    ++a->ResetGeneration;
    a->ResetServing = a->ResetWaiters;
    a->ResetWaiters = NULL;
    a->ResetCompleted = FALSE;
    markCancelsLocked(a, NULL, NULL, NULL, FALSE);
    KeReleaseSpinLock(&a->Lock, old);
    cancelPendingSends(a);
    WKN_PCI_LOGR(a, ("wkndis pci %p: reset begin #%lu cause=%s\n", a, a->ResetGeneration, a->PciResetCause));
    WkNdisDoorStatus(a, WKN_RESET_START, NULL, 0);   /* the reset's start, to the door's session */
    st = ((RESET)a->Driver->Chars.ResetHandler)(&addressing, ctxOf(a));
    WKN_PCI_LOGR(a, ("wkndis pci %p: MiniportReset returned #%lu status=%08lx\n", a, a->ResetGeneration, st));
    if (st != WKN_PENDING) {
        WKN_RESET_WAITER *done;
        WKN_SEND *sends;
        WKN_REQUEST *request;
        KeAcquireSpinLock(&a->Lock, &old);
        /* A completion that came inside the handler is the same reset's. */
        unpostLocked(a, &a->ResetItem);
        a->ResetCompleted = FALSE;
        resetCompletedLocked(a, st, addressing, &done, &sends, &request);
        st = a->ResetStatus;             /* a replay with no pool makes it a failure (question 250) */
        KeReleaseSpinLock(&a->Lock, old);
        settleReset(a, done, sends, request, st);
    }
}

static void giveRequest(WKN_ADAPTER *a, WKN_REQUEST *r)
{
    INFORMATION h = (INFORMATION)(r->Set ? a->Driver->Chars.SetInformationHandler : a->Driver->Chars.QueryInformationHandler);
    WKN_STATUS st;
    BOOLEAN finish = FALSE;
    WKN_RESET_WAITER *done = NULL;
    KIRQL old;
    if (r->Owner.Instance == WKN_OWNER_DOOR && !WkNdisDoorCurrent(r->Cookie, r->Owner.Generation)) {
        /* A door's request of an ended epoch, not given (record 0036, section 3.3). */
        r->Status = WKN_REQUEST_ABORTED;
        r->State = WKN_OP_DONE;
        finishRequest(a, r);
        return;
    }
    KeAcquireSpinLock(&a->Lock, &old);
    r->State = WKN_OP_IN_MINIPORT;
    r->ResetGeneration = a->ResetGeneration;
    r->GivenTick = a->HangTick;
    a->RequestInMiniport = r;
    if (!a->Driver->RouteA && diagPublish) {
        r->DiagCounted = TRUE;
        ++a->DiagRow.OidSubmitted;
        diagAdapter(a, WK_DIAG_UPDATE);
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (r->Owner.Instance == WKN_OWNER_DOOR && !r->Owner.Generation)
        DbgPrint("wkndis: probe %08lx dispatch\n", r->Oid);
#ifdef WKN_PCI_TRACE
    if (r->Set && r->Oid == OID_GEN_CURRENT_PACKET_FILTER && r->Length >= sizeof(ULONG)) {
        ULONG filter;
        copy(&filter, r->Data, sizeof(filter));
        WKN_PCI_LOG(a, ("wkndis pci %p: set packet filter %08lx replay=%u\n",
            a, filter, (UINT)(r->Kind == WKN_RQ_REPLAY)));
    }
    if (r->Set) {
        ULONG first = 0;
        if (r->Length >= sizeof(ULONG)) copy(&first, r->Data, sizeof(first));
        WKN_PCI_LOGR(a, ("wkndis pci %p: set OID %08lx length=%lu first=%08lx\n", a, r->Oid, r->Length, first));
    }
#endif
    st = h(ctxOf(a), r->Oid, r->Data, r->Length, &r->Done, &r->Needed);
    if (r->Owner.Instance == WKN_OWNER_DOOR && !r->Owner.Generation)
        DbgPrint("wkndis: probe %08lx miniport returned %08lx\n", r->Oid, st);
    KeAcquireSpinLock(&a->Lock, &old);
    if (st != WKN_PENDING && !r->Completed && a->RequestInMiniport == r) {
        a->RequestInMiniport = NULL;
        r->Status = st;
        r->State = WKN_OP_DONE;
        keepAddressingLocked(a, r);
        if (r->Kind == WKN_RQ_REPLAY && a->ResetState == WKN_RESET_REPLAYING && !a->ReplayHead) {
            a->ResetState = WKN_RESET_IDLE;
            WKN_PCI_LOGR(a, ("wkndis pci %p: reset end #%lu cause=%s status=%08lx\n",
                a, a->ResetGeneration, a->PciResetCause, a->ResetStatus));
            done = a->ResetServing;
            a->ResetServing = NULL;
        }
        finish = TRUE;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (finish) finishRequest(a, r);
    if (done) finishReset(a, done, a->ResetStatus);
}

static void giveSend(WKN_ADAPTER *a, WKN_SEND *s)
{
    WKN_PACKET_OOB *oob = (WKN_PACKET_OOB *)((PUCHAR)s->Packet + s->Packet->Private.NdisPacketOobOffset);
    WKN_STATUS st;
    BOOLEAN finish = FALSE, mapped;
    KIRQL old;
    if (s->Owner.Instance == WKN_OWNER_DOOR && !WkNdisDoorCurrent(s->Cookie, s->Owner.Generation)) {
        /* A door's frame of an ended epoch, discarded before the miniport sees it. */
        KeAcquireSpinLock(&a->Lock, &old);
        s->CancelRequested = TRUE;
        KeReleaseSpinLock(&a->Lock, old);
    }
    KeAcquireSpinLock(&a->Lock, &old);
    if (s->CancelRequested) {
        unlinkInMiniportLocked(a, s);
        WkNdisSendResult(&a->Sends, &s->Node, WKN_FAILURE);
        s->State = WKN_OP_DONE;
        KeReleaseSpinLock(&a->Lock, old);
        finishSend(a, s, WKN_REQUEST_ABORTED);
        return;
    }
    KeReleaseSpinLock(&a->Lock, old);
    mapped = WkNdisMapSend(a, s);
    if (mapped)
        WKN_PCI_LOG(a, ("wkndis pci %p: send given %p bytes=%lu\n", a, s->Packet, s->Packet->Private.TotalLength));
    if (!mapped) st = WKN_RESOURCES;
    else if (a->Driver->Chars.SendPacketsHandler) {
        WKN_PACKET *one = s->Packet;
        oob->Status = (long)WKN_PENDING;
        ((SENDPACKETS)a->Driver->Chars.SendPacketsHandler)(ctxOf(a), &one, 1);
        st = serialized(a) ? (WKN_STATUS)oob->Status : WKN_PENDING;
    } else {
        st = ((SEND)a->Driver->Chars.SendHandler)(ctxOf(a), s->Packet, 0);
    }
    WKN_PCI_LOG(a, ("wkndis pci %p: send returned %p status=%08lx mapped=%u\n", a, s->Packet, st, (UINT)mapped));
    KeAcquireSpinLock(&a->Lock, &old);
    if (s->Completed || st == WKN_PENDING) {
        /* In the miniport; a completion already queued settles it. */
        WkNdisSendResult(&a->Sends, &s->Node, WKN_PENDING);
        s->State = WKN_OP_IN_MINIPORT;
    } else if (mapped && st == WKN_RESOURCES && serialized(a) && !s->CancelRequested) {
        /* Back to the head, the queue stopped until a completion or
         * resources: one that came while the handler ran is queued to the
         * loop after this, so it is not lost. A withdrawal that came while
         * it ran is queued after it too, and fails the send from the queue. */
        unlinkInMiniportLocked(a, s);
        WkNdisSendResult(&a->Sends, &s->Node, WKN_RESOURCES);
        s->State = WKN_OP_QUEUED;
    } else {
        unlinkInMiniportLocked(a, s);
        WkNdisSendResult(&a->Sends, &s->Node, WKN_FAILURE);
        s->State = WKN_OP_DONE;
        if (st == WKN_RESOURCES && s->CancelRequested) {
            /* Only a miniport refusal can promise a resource notification. */
            if (mapped && serialized(a)) a->Sends.Stopped = TRUE;
            st = WKN_REQUEST_ABORTED;
        }
        finish = TRUE;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (finish) finishSend(a, s, st);
}

/* The loop: one processor at a time (Running), at DISPATCH_LEVEL, taking
 * the work queued, then giving the miniport what the queues allow, until
 * there is neither; Running is cleared under the lock in the same hold that
 * finds nothing, so that work queued after is never left without a loop. */
static VOID NTAPI loopDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    WKN_ADAPTER *a = context;
    (void)dpc; (void)a1; (void)a2;
    KeAcquireSpinLockAtDpcLevel(&a->Lock);
    a->DpcQueued = FALSE;
    if (a->Running) { KeReleaseSpinLockFromDpcLevel(&a->Lock); return; }
    a->Running = TRUE;
    for (;;) {
        WKN_WORK *w = a->WorkHead;
        PVOID firingContext = NULL;
        WKN_REQUEST *r = NULL;
        WKN_SEND *s = NULL;
        int give = GIVE_NONE;
        if (w) {
            if (w->Kind == WKN_W_TIMER)
                firingContext = CONTAINING_RECORD(w, WKN_TIMER, Item)->FiringContext;
            a->WorkHead = w->Next;
            if (!a->WorkHead) a->WorkTail = NULL;
            w->Next = NULL;
            w->Queued = FALSE;
            if (w == &a->Interrupt.Item) a->Interrupt.Running = TRUE;
        } else {
            give = chooseLocked(a, &r, &s);
            if (give == GIVE_NONE) break;
        }
        KeReleaseSpinLockFromDpcLevel(&a->Lock);
        if (w) doItem(a, w, firingContext);
        else if (give == GIVE_RESET) giveReset(a);
        else if (give == GIVE_REQUEST) giveRequest(a, r);
        else giveSend(a, s);
        KeAcquireSpinLockAtDpcLevel(&a->Lock);
    }
    a->Running = FALSE;
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
}

/* ------------------------------------------------------------ what the miniport calls back (the block's handlers) */

static VOID NDISAPI sendComplete(PVOID handle, WKN_PACKET *packet, WKN_STATUS status)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    WKN_SEND *s, *late = NULL, **p;
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    /* Found by the packet's address among the host's own sends, never read
     * through the packet first. */
    for (s = a->InMiniport; s && s->Packet != packet; s = s->Next) ;
    WKN_PCI_LOG(a, ("wkndis pci %p: NdisMSendComplete %p status=%08lx matched=%u\n",
        a, packet, status, (UINT)(s != NULL)));
    if (s && !s->Completed) {
        s->Completed = TRUE;
        s->CompleteStatus = status;
        postLocked(a, &s->Item, WKN_W_SEND_DONE);
    } else if (!s) {
        for (p = &a->Abandoned; *p; p = &(*p)->Next) if ((*p)->Packet == packet) { late = *p; break; }
        if (late && late->Retiring) {
            late->LateDone = TRUE;       /* doRetire frees it once its instance is told */
            s = late;
            late = NULL;
        } else if (late) {
            *p = late->Next;
        }
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (late) freeSend(late);            /* completed after its reset or retirement: already settled */
    else if (!s) DbgPrint("wkndis: completion of a packet that is not in the miniport\n");
    exitMiniport(a);
}

VOID NDISAPI NdisMSendComplete(PVOID handle, WKN_PACKET *packet, WKN_STATUS status) { sendComplete(handle, packet, status); }

static VOID NDISAPI sendResources(PVOID handle)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    if (!a) return;
    post(a, &a->ResourcesItem, WKN_W_RESOURCES);
    exitMiniport(a);
}

VOID NDISAPI NdisMSendResourcesAvailable(PVOID handle) { sendResources(handle); }

static VOID NDISAPI requestComplete(PVOID handle, WKN_STATUS status)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    WKN_REQUEST *r;
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    r = a->RequestInMiniport;
    if (r && !r->Completed) {
        r->Completed = TRUE;
        r->Status = status;
        postLocked(a, &r->Item, WKN_W_REQUEST_DONE);
    }
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

static VOID NDISAPI resetComplete(PVOID handle, WKN_STATUS status, BOOLEAN addressing)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->ResetState == WKN_RESET_RUNNING && !a->ResetCompleted) {
        a->ResetCompleted = TRUE;
        a->ResetStatus = status;
        a->ResetAddressing = addressing;
        postLocked(a, &a->ResetItem, WKN_W_RESET_DONE);
    }
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

VOID NDISAPI NdisMResetComplete(PVOID handle, WKN_STATUS status, BOOLEAN addressing) { resetComplete(handle, status, addressing); }

static void postStatus(PVOID handle, UCHAR kind, WKN_STATUS status, PVOID buffer, UINT length)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    WKN_STATUS_ITEM *st;
    if (!a) return;
    /* XP DDK ndis.h NDIS_STATUS_MEDIA_CONNECT/DISCONNECT. This can
     * arrive at DISPATCH_LEVEL. A wired link indication is kept private. */
    if (diagPublish && !a->Driver->RouteA && kind == WKN_W_STATUS &&
        (status == 0x4001000bUL || status == 0x4001000cUL)) {
        KIRQL old;
        KeAcquireSpinLock(&a->Lock, &old);
        a->DiagRow.Association = status == 0x4001000bUL ? WK_DIAG_CONNECTED : WK_DIAG_DISCONNECTED;
        if (a->DiagWireless) {
            a->DiagRow.Valid |= WK_DIAG_ASSOCIATION;
            diagAdapter(a, WK_DIAG_UPDATE);
        }
        KeReleaseSpinLock(&a->Lock, old);
    }
    /* Every status to the door's session, before any system's filter, from
     * the indication itself, so that the door sees them in the order they
     * were indicated whatever the pool (record 0036, section 3.3, question
     * 488); the door keeps its own copy. */
    if (kind == WKN_W_STATUS && a->Phase == WKN_PHASE_READY) WkNdisDoorStatus(a, status, buffer, length);
    st = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(WKN_STATUS_ITEM, Data) + length + 1, TAG);
    if (st) {
        zero(st, FIELD_OFFSET(WKN_STATUS_ITEM, Data));
        st->Status = status;
        st->Length = length;
        if (length) copy(st->Data, buffer, length);
        post(a, &st->Item, kind);
    } else {
        DbgPrint("wkndis: status %08lx dropped, no pool\n", status);
    }
    exitMiniport(a);
}

static VOID NDISAPI statusIndicate(PVOID handle, WKN_STATUS status, PVOID buffer, UINT length) { postStatus(handle, WKN_W_STATUS, status, buffer, length); }
static VOID NDISAPI statusComplete(PVOID handle) { postStatus(handle, WKN_W_STATUS_DONE, 0, NULL, 0); }
VOID NDISAPI NdisMIndicateStatus(PVOID handle, WKN_STATUS status, PVOID buffer, UINT length) { statusIndicate(handle, status, buffer, length); }
VOID NDISAPI NdisMIndicateStatusComplete(PVOID handle) { statusComplete(handle); }

/* ------------------------------------------------------------ receives (record 0030, section 3.5) */

static WKN_RX *newRx(void)
{
    WKN_RX *rx = ExAllocatePoolWithTag(NonPagedPool, sizeof(*rx), TAG);
    if (rx) zero(rx, FIELD_OFFSET(WKN_RX, Frame));
    return rx;
}

/* Packet indications: each packet copied into a record of its own during
 * the call; then given back exactly once: a packet marked resources is the
 * miniport's on return; a serialized miniport's other packets by the
 * success status it reads on return; a deserialized one's by its return
 * handler, called by the loop, which takes them only once this indication
 * has copied every packet and handed them over in one batch at its end. */
static VOID NDISAPI packetIndicate(PVOID handle, WKN_PACKET **packets, UINT count)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    WKN_RX *frames = NULL, **last = &frames;
    WKN_PACKET *batch = NULL, **tail = &batch;
    ULONG returns = 0, received = 0;
    KIRQL old;
    UINT i;
    if (!a) return;
    WKN_PCI_LOG(a, ("wkndis pci %p: receive packet indication count=%u\n", a, count));
    for (i = 0; i < count; ++i) {
        WKN_PACKET *p = packets[i];
        WKN_PACKET_OOB *oob = (WKN_PACKET_OOB *)((PUCHAR)p + p->Private.NdisPacketOobOffset);
        WKN_RX *rx = newRx();
        PMDL m;
        ULONG at = 0;
        BOOLEAN fits = rx != NULL;
        for (m = p->Private.Head; m && fits; m = m->Next) {
            ULONG n = MmGetMdlByteCount(m);
            if (n > WKN_FRAME_MAX - at) { fits = FALSE; break; }
            copy(rx->Frame + at, mdlAddress(m), n);
            at += n;
        }
        if (fits && at) {
            rx->Length = at;
            *last = rx;
            last = &rx->Next;
            ++received;
        } else if (rx) {
            ExFreePool(rx);
        } else if (p->Private.Head && MmGetMdlByteCount((PMDL)p->Private.Head) >= 14) {
            /* No pool for the frame: an EAPOL one is told to the door as lost. */
            const UCHAR *f = mdlAddress((PMDL)p->Private.Head);
            if (f[12] == 0x88 && f[13] == 0x8E) WkNdisDoorLost(a, TRUE);
        }
        if ((WKN_STATUS)oob->Status == WKN_RESOURCES) continue;
        if (serialized(a) || !a->Driver->Chars.ReturnPacketHandler) {
            oob->Status = (long)WKN_SUCCESS;
        } else {
            *(WKN_PACKET **)p->WrapperReserved = NULL;
            *tail = p;
            tail = (WKN_PACKET **)p->WrapperReserved;
            ++returns;
        }
    }
    KeAcquireSpinLock(&a->Lock, &old);
    a->RxPending += received;
    while (frames) {
        WKN_RX *n = frames->Next;
        frames->Next = NULL;
        postLocked(a, &frames->Item, WKN_W_RECEIVE);
        frames = n;
    }
    if (batch) {
        WKN_PACKET **end = &a->ReturnReady;
        while (*end) end = (WKN_PACKET **)(*end)->WrapperReserved;
        *end = batch;
        a->ReturnsOut += returns;
        postLocked(a, &a->ReturnsItem, WKN_W_RETURNS);
    }
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

/* Look-ahead indications: the frame made whole through the miniport's
 * transfer handler where the look-ahead is short, during the indication
 * (its receive context is valid only then), each into a record of its own. */
static VOID NDISAPI ethIndicate(PVOID filter, PVOID receiveContext, PCHAR address, PVOID header, UINT headerSize,
    PVOID lookahead, UINT lookaheadSize, UINT packetSize)
{
    WKN_ADAPTER *a = enterMiniport(filter);
    UINT transferred = 0;
    WKN_RX *rx;
    WKN_STATUS s;
    KIRQL old;
    (void)address;
    if (!a) return;
    WKN_PCI_LOG(a, ("wkndis pci %p: receive Ethernet indication header=%u lookahead=%u payload=%u\n",
        a, headerSize, lookaheadSize, packetSize));
    if (headerSize > WKN_FRAME_MAX || packetSize > WKN_FRAME_MAX - headerSize || lookaheadSize > packetSize) {
        exitMiniport(a);
        return;
    }
    if (!(rx = newRx())) {
        /* No pool for the frame: an EAPOL one is told to the door as lost. */
        if (headerSize >= 14 && ((const UCHAR *)header)[12] == 0x88 && ((const UCHAR *)header)[13] == 0x8E)
            WkNdisDoorLost(a, TRUE);
        exitMiniport(a);
        return;
    }
    copy(rx->Frame, header, headerSize);
    copy(rx->Frame + headerSize, lookahead, lookaheadSize);
    rx->Length = headerSize + packetSize;
    if (lookaheadSize == packetSize) {
        KeAcquireSpinLock(&a->Lock, &old);
        ++a->RxPending;
        postLocked(a, &rx->Item, WKN_W_RECEIVE);
        KeReleaseSpinLock(&a->Lock, old);
        exitMiniport(a);
        return;
    }
    rx->Expect = packetSize - lookaheadSize;
    rx->Packet = a->Driver->Chars.TransferDataHandler ? newPacket(NULL, 0) : NULL;
    rx->Mdl = rx->Packet ? IoAllocateMdl(rx->Frame + headerSize + lookaheadSize, rx->Expect, FALSE, FALSE, NULL) : NULL;
    if (!rx->Mdl) {
        if (rx->Packet) ExFreePool(rx->Packet);
        ExFreePool(rx);
        exitMiniport(a);
        return;
    }
    MmBuildMdlForNonPagedPool(rx->Mdl);
    rx->Packet->Private.Head = rx->Packet->Private.Tail = rx->Mdl;
    rx->Packet->Private.Count = 1;
    rx->Packet->Private.TotalLength = rx->Expect;
    rx->State = WKN_RX_TRANSFER;
    rx->InHandler = TRUE;
    KeAcquireSpinLock(&a->Lock, &old);
    ++a->RxPending;
    rx->Next = a->Transfers;
    a->Transfers = rx;
    KeReleaseSpinLock(&a->Lock, old);
    /* Called here, inside the miniport's own indication, as NDIS calls it
     * for a protocol's NdisTransferData, not by the loop. A completion that
     * comes before the handler returns settles the record but leaves it to
     * be queued here, so that the loop never frees it while the handler
     * runs; the first of the answer and the completion counts. */
    s = ((TRANSFERDATA)a->Driver->Chars.TransferDataHandler)(rx->Packet, &transferred, ctxOf(a), receiveContext,
        lookaheadSize, rx->Expect);
    KeAcquireSpinLock(&a->Lock, &old);
    rx->InHandler = FALSE;
    if (s != WKN_PENDING && rx->State == WKN_RX_TRANSFER) {
        rx->State = WKN_RX_WHOLE;
        rx->TransferStatus = s;
        rx->Transferred = transferred;
    }
    if (rx->State == WKN_RX_WHOLE) postLocked(a, &rx->Item, WKN_W_TRANSFER_DONE);
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

VOID NDISAPI EthFilterDprIndicateReceive(PVOID filter, PVOID receiveContext, PCHAR address, PVOID header, UINT headerSize,
    PVOID lookahead, UINT lookaheadSize, UINT packetSize)
{
    ethIndicate(filter, receiveContext, address, header, headerSize, lookahead, lookaheadSize, packetSize);
}

static VOID NDISAPI ethComplete(PVOID filter) { (void)filter; }
VOID NDISAPI EthFilterDprIndicateReceiveComplete(PVOID filter) { ethComplete(filter); }

/* A transfer's completion: its record found by the packet's address among
 * the transfers pending, settled once, by the loop. */
static VOID NDISAPI tdComplete(PVOID handle, WKN_PACKET *packet, WKN_STATUS status, UINT transferred)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    WKN_RX *rx;
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    for (rx = a->Transfers; rx && rx->Packet != packet; rx = rx->Next) ;
    if (rx && rx->State == WKN_RX_TRANSFER) {
        rx->State = WKN_RX_WHOLE;
        rx->TransferStatus = status;
        rx->Transferred = transferred;
        if (!rx->InHandler) postLocked(a, &rx->Item, WKN_W_TRANSFER_DONE);
    }
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

/* ------------------------------------------------------------ the wrapper and registration */

VOID NDISAPI NdisInitializeWrapper(PVOID *wrapper, PVOID system1, PVOID system2, PVOID system3)
{
    WKN_DRIVER *d;
    KIRQL old;
    (void)system2; (void)system3;
    startOnce();
    *wrapper = NULL;
    d = ExAllocatePoolWithTag(NonPagedPool, sizeof(*d), TAG);
    if (!d) return;
    zero(d, sizeof(*d));
    d->DriverObject = system1;
    KeAcquireSpinLock(&hostLock, &old);
    d->Next = drivers;
    drivers = d;
    KeReleaseSpinLock(&hostLock, old);
    *wrapper = d;
}

VOID NDISAPI NdisTerminateWrapper(PVOID wrapper, PVOID system)
{
    WKN_DRIVER **p, *d = wrapper;
    KIRQL old;
    (void)system;
    if (!d || d->Registered) return;     /* a registered driver's record stays with its devices */
    KeAcquireSpinLock(&hostLock, &old);
    for (p = &drivers; *p; p = &(*p)->Next) if (*p == d) { *p = d->Next; break; }
    KeReleaseSpinLock(&hostLock, old);
    ExFreePool(d);
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT device, PIRP irp);
static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT device, PIRP irp);
static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT device, PIRP irp);
static NTSTATUS NTAPI dispatchOther(PDEVICE_OBJECT device, PIRP irp);
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo);

/* \Device\WkNdis, made with the first registering miniport's driver object
 * (record 0030, section 3.5). */
static void makeAnchor(PDRIVER_OBJECT driver)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    WKN_ANCHOR *anchor;
    KIRQL old;
    BOOLEAN exists;
    KeAcquireSpinLock(&hostLock, &old);
    exists = anchorDevice != NULL;
    KeReleaseSpinLock(&hostLock, old);
    if (exists) return;
    RtlInitUnicodeString(&name, L"\\Device\\WkNdis");
    if (!NT_SUCCESS(IoCreateDevice(driver, sizeof(WKN_ANCHOR), &name, FILE_DEVICE_NETWORK, 0, FALSE, &device))) return;
    if (!WkNdisTrackDevice(device)) {
        IoDeleteDevice(device);
        return;
    }
    anchor = device->DeviceExtension;
    anchor->Signature = WKN_SIGNATURE;
    anchor->Version = WKN_VERSION;
    anchor->Table = &hostInterface;
    /* Publish the anchor before a create can mistake it for a retired one. */
    KeAcquireSpinLock(&hostLock, &old);
    anchorDevice = device;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    KeReleaseSpinLock(&hostLock, old);
}

/* On x86 the host's copy is 5.1's structure (ndispure.h), its 5.0 part the
 * 22 pointers after the version and reserved words; the host test's build
 * is not x86. */
typedef char wknChars51Size[sizeof(void *) != 4 || sizeof(WKN_CHARS) == WKN_CHARS51_SIZE ? 1 : -1];

WKN_STATUS NDISAPI NdisMRegisterMiniport(PVOID wrapper, WKN_CHARS *chars, UINT length)
{
    WKN_DRIVER *d = wrapper;
    PDRIVER_OBJECT o;
    WKN_STATUS s;
    ULONG i;
    if (!d) return WKN_FAILURE;
    if (length < FIELD_OFFSET(WKN_CHARS, MinorNdisVersion) + sizeof(chars->MinorNdisVersion))
        return WKN_BAD_CHARACTERISTICS;
    if (!chars) return WKN_FAILURE;
    s = WkNdisCheckCharacteristicsCapped(chars->MajorNdisVersion, chars->MinorNdisVersion, length, acceptedLevel);
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis: NDIS %u.%u characteristics (%u bytes) refused (%08lx)\n",
            chars->MajorNdisVersion, chars->MinorNdisVersion, length, s);
        return s;
    }
    if (!chars->InitializeHandler || !chars->HaltHandler || !chars->QueryInformationHandler ||
        !chars->SetInformationHandler || !chars->ResetHandler || (!chars->SendHandler && !chars->SendPacketsHandler))
        return WKN_BAD_CHARACTERISTICS;
    /* Only the version's own part is read: a 5.0 miniport's longer
     * structure holds nothing of 5.1's handlers (question 360). */
    zero(&d->Chars, sizeof(d->Chars));
    copy(&d->Chars, chars, chars->MinorNdisVersion ? sizeof(d->Chars) :
        (ULONG)((PUCHAR)&d->Chars.CancelSendPacketsHandler - (PUCHAR)&d->Chars));
    if (chars->MinorNdisVersion)
        DbgPrint("wkndis: NDIS 5.1 characteristics taken; NdisGetVersion answers the reported level\n");
    o = d->DriverObject;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) o->MajorFunction[i] = dispatchOther;
    o->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    o->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    o->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = dispatchPass;
    o->DriverExtension->AddDevice = addDevice;
    {
        KIRQL old;
        KeAcquireSpinLock(&hostLock, &old);
        d->Registered = TRUE;
        KeReleaseSpinLock(&hostLock, old);
    }
    if (!d->RouteA) {
        makeAnchor(o);
        WkNdisDoorMake(d);               /* \Device\WkNdisWpa, once (record 0036, section 3.3) */
    }
    return WKN_SUCCESS;
}

/* The unload handler (question 345): kept and never called, since the
 * host never sets the driver object's unload routine and so no hosted
 * miniport is unloaded. */
VOID NDISAPI NdisMRegisterUnloadHandler(PVOID wrapper, PVOID handler)
{
    WKN_DRIVER *d = wrapper;
    if (d) d->Unload = handler;
}

/* A removal on the miniport's word (question 345) is refused: the adapter
 * stays until its device is removed. */
WKN_STATUS NDISAPI NdisMRemoveMiniport(PVOID handle)
{
    (void)handle;
    DbgPrint("wkndis: NdisMRemoveMiniport refused; the adapter stays until its device is removed\n");
    return WKN_FAILURE;
}

VOID NDISAPI NdisMSetAttributesEx(PVOID handle, PVOID context, UINT hangSeconds, ULONG attributes, ULONG adapterType)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    if (!a) return;
    a->Block.MiniportAdapterContext = context;
    if (a->Phase == WKN_PHASE_INITIALIZING) {
        a->Attributes = attributes;
        a->HangSeconds = WkNdisHangSeconds(hangSeconds);
    }
    a->Block.AdapterType = (int)adapterType;
    exitMiniport(a);
}

VOID NDISAPI NdisMSetAttributes(PVOID handle, PVOID context, BOOLEAN busMaster, ULONG adapterType)
{
    NdisMSetAttributesEx(handle, context, 0, busMaster ? 8 : 0, adapterType);
}

VOID NDISAPI NdisMGetDeviceProperty(PVOID handle, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo, PDEVICE_OBJECT *next,
    PVOID *resources, PVOID *translated)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    KIRQL old;
    if (!a) return;
    if (pdo) *pdo = a->Pdo;
    if (fdo) *fdo = a->Fdo;
    if (next) *next = a->Lower;
    if (resources || translated) {
        BOOLEAN open;
        KeAcquireSpinLock(&a->Lock, &old);
        open = a->Phase != WKN_PHASE_NEW && a->Phase != WKN_PHASE_HALTED;
        if (resources) *resources = open ? a->RawResources : NULL;
        if (translated) *translated = open ? a->TranslatedResources : NULL;
        KeReleaseSpinLock(&a->Lock, old);
    }
    exitMiniport(a);
}

/* ------------------------------------------------------------ the WDM side (record 0030, section 3.3) */

/* The adapter record as a new device has it: nothing of a miniport's
 * initialization in it, phase NEW, not yet among the live adapters. */
static void initAdapter(WKN_ADAPTER *a, WKN_DRIVER *d, PDEVICE_OBJECT fdo, PDEVICE_OBJECT pdo)
{
    zero(a, sizeof(*a));
    a->Driver = d;
    a->Fdo = fdo;
    a->Pdo = pdo;
    a->Slot = WKN_NONE;
    a->HangSeconds = 2;
    a->Phase = WKN_PHASE_NEW;
    KeInitializeSpinLock(&a->Lock);
#ifdef WKN_PCI_TRACE
    KeInitializeSpinLock(&a->PciTraceLock);
#endif
    KeInitializeDpc(&a->LoopDpc, loopDpc, a);
    KeInitializeTimer(&a->HangTimer);
    WkNdisSendInit(&a->Sends, 0);
    a->Block.DriverHandle = d;
    a->Block.EthDB = a;
    a->Block.PacketIndicateHandler = (PVOID)packetIndicate;
    a->Block.SendCompleteHandler = (PVOID)sendComplete;
    a->Block.SendResourcesHandler = (PVOID)sendResources;
    a->Block.ResetCompleteHandler = (PVOID)resetComplete;
    a->Block.EthRxIndicateHandler = (PVOID)ethIndicate;
    a->Block.EthRxCompleteHandler = (PVOID)ethComplete;
    a->Block.StatusHandler = (PVOID)statusIndicate;
    a->Block.StatusCompleteHandler = (PVOID)statusComplete;
    a->Block.TDCompleteHandler = (PVOID)tdComplete;
    a->Block.QueryCompleteHandler = (PVOID)requestComplete;
    a->Block.SetCompleteHandler = (PVOID)requestComplete;
    a->Block.DeviceObject = fdo;
    a->Block.PhysicalDeviceObject = pdo;
    a->Block.MaximumLookahead = WKN_FRAME_MAX;
}

/* The adapter among the live ones, whose handles the miniport's calls are
 * admitted by; FALSE when the registry is full. */
static BOOLEAN makeLive(WKN_ADAPTER *a)
{
    KIRQL old;
    unsigned i;
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_LIVE_MAX && live[i]; ++i) ;
    if (i < WKN_LIVE_MAX) { live[i] = a; a->Live = TRUE; }
    KeReleaseSpinLock(&hostLock, old);
    return a->Live;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    WKN_DRIVER *d;
    PDEVICE_OBJECT fdo;
    WKN_ADAPTER *a;
    NTSTATUS s;
    KIRQL old;
    unsigned i;
    KeAcquireSpinLock(&hostLock, &old);
    for (d = drivers; d && d->DriverObject != driver; d = d->Next) ;
    for (i = 0; i < WKN_LIVE_MAX && live[i]; ++i) ;
    KeReleaseSpinLock(&hostLock, old);
    if (!d || (d->RouteA && !d->Registered)) return STATUS_NO_SUCH_DEVICE;
    if (i == WKN_LIVE_MAX) return STATUS_INSUFFICIENT_RESOURCES;
    s = IoCreateDevice(driver, sizeof(WKN_ADAPTER), NULL, FILE_DEVICE_NETWORK, 0, FALSE, &fdo);
    if (!NT_SUCCESS(s)) return s;
    if (!WkNdisTrackDevice(fdo)) {
        IoDeleteDevice(fdo);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    a = fdo->DeviceExtension;
    initAdapter(a, d, fdo, pdo);
    a->Lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    a->Block.NextDeviceObject = a->Lower;
    if (!a->Lower) {
        stampRetired(fdo);               /* never an adapter: nothing reads its block */
        WkNdisDeleteHostDevice(fdo);
        return STATUS_UNSUCCESSFUL;
    }
    if (!makeLive(a)) {
        IoDetachDevice(a->Lower);
        stampRetired(fdo);
        WkNdisDeleteHostDevice(fdo);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (d->RouteA) {
        KeAcquireSpinLock(&hostLock, &old);
        a->RouteNext = d->RouteAdapters;
        d->RouteAdapters = a;
        KeReleaseSpinLock(&hostLock, old);
        makeAnchor(driver);
        WkNdisDoorMake(d);               /* the door, when no miniport has made it (question 976) */
    }
    a->DiagRow.Route = WK_DIAG_ROUTE_A;
    a->DiagRow.Provider = d->RouteA ? WK_DIAG_WKN6 : WK_DIAG_HOSTED;
    a->DiagRow.Lifecycle = WK_DIAG_STOPPED;
    if (!d->RouteA) a->DiagRow.Valid = WK_DIAG_OIDS;
    diagAdapter(a, WK_DIAG_REGISTER);
    fdo->Flags |= DO_DIRECT_IO;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI startedBelow(PDEVICE_OBJECT device, PIRP irp, PVOID event)
{
    (void)device; (void)irp;
    KeSetEvent(event, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS passDownAndWait(WKN_ADAPTER *a, PIRP irp)
{
    KEVENT e;
    KeInitializeEvent(&e, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, startedBelow, &e, TRUE, TRUE, TRUE);
    if (IoCallDriver(a->Lower, irp) == STATUS_PENDING) KeWaitForSingleObject(&e, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

/* The hang timer's DPC: the check queued to the loop. HangSet is cleared
 * under the lock, the DPC's last touch of the adapter. */
static VOID NTAPI hangDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    WKN_ADAPTER *a = context;
    (void)dpc; (void)a1; (void)a2;
    KeAcquireSpinLockAtDpcLevel(&a->Lock);
    a->HangSet = FALSE;
    if (a->Phase == WKN_PHASE_READY || a->Phase == WKN_PHASE_INITIALIZING) postLocked(a, &a->HangItem, WKN_W_HANG);
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
}

/* The loop and every DPC of the adapter at rest: nothing queued, nothing
 * running, no hang timer set; the adapter's lock held. */
static BOOLEAN quietLocked(WKN_ADAPTER *a)
{
    return !a->Running && !a->DpcQueued && !a->WorkHead && !a->HangSet;
}

/* The permanent address, asked once the miniport is initialized, by the
 * loop, before translators can reach the adapter. A miniport that holds the
 * query is reset by the hang timer as a request time-out resets it later
 * (doHang), and the reset settles the query as aborted. TRUE only for a
 * whole address, which is what the adapter is claimed and given back by
 * (question 261). */
static BOOLEAN readAddress(WKN_ADAPTER *a)
{
    KEVENT e;
    WKN_REQUEST *r = newRequest(6);
    BOOLEAN ok;
    WKN_STATUS status;
    KIRQL old;
    if (!r) {
        DbgPrint("wkndis: no pool to read the adapter's address; it is not started\n");
        return FALSE;
    }
    KeInitializeEvent(&e, NotificationEvent, FALSE);
    r->Kind = WKN_RQ_ADDRESS;
    r->Oid = OID_802_3_PERMANENT_ADDRESS;
    r->Event = &e;
    KeAcquireSpinLock(&a->Lock, &old);
    r->Next = NULL;
    if (a->RequestTail) a->RequestTail->Next = r; else a->RequestHead = r;
    a->RequestTail = r;
    wakeLocked(a);
    KeReleaseSpinLock(&a->Lock, old);
    KeWaitForSingleObject(&e, Executive, KernelMode, FALSE, NULL);
    status = r->Status;
    ok = status == WKN_SUCCESS && r->Done >= 6;
    freeRequest(r);
    if (!ok) DbgPrint("wkndis: the adapter's address could not be read (%08lx); it is not started\n", status);
    return ok;
}

static void waitFor(WKN_ADAPTER *a, BOOLEAN (*test)(WKN_ADAPTER *a));
static BOOLEAN noHandleInterrupt(WKN_ADAPTER *a);
static BOOLEAN startDrained(WKN_ADAPTER *a);

/* A 5.1 miniport's MiniportPnPEventNotify (record 0030, section 3.4e;
 * question 362), called at PASSIVE_LEVEL in the thread of the Plug and Play
 * IRP, as NDIS 5.1 calls it "synchronously at IRQL = PASSIVE_LEVEL and in
 * the context of a system thread" (ff550487), so not by the adapter's
 * loop, which runs at DISPATCH_LEVEL; each caller makes sure that no send,
 * request, reset or hang check of the loop's runs beside it, only the
 * miniport's timer functions, packet returns, the transfer handler its
 * own receive indication calls and, at a surprise removal, its ISR and
 * HandleInterrupt (record 0110, section 3.1). The
 * power profile is AC, a fallback the host assumes: it reads no power
 * source on any of these systems. The surprise removal's buffer is NULL.
 * Nothing for a 5.0 miniport, whose copy has no handler. */
#define WKN_PNP_SURPRISE_REMOVED 2       /* NdisDevicePnPEventSurpriseRemoved */
#define WKN_PNP_POWER_PROFILE_CHANGED 5  /* NdisDevicePnPEventPowerProfileChanged */
typedef VOID (NDISAPI *PNPEVENTNOTIFY)(PVOID context, int event, PVOID buffer, ULONG length);
static void pnpEvent(WKN_ADAPTER *a, int event)
{
    unsigned int profile = 1;            /* NdisPowerProfileAcOnLine, an x86 ULONG on every build */
    WKN_CHARS *c = &a->Driver->Chars;
    if (!c->PnPEventNotifyHandler) return;   /* a 5.0 miniport's copy has none */
    if (event == WKN_PNP_POWER_PROFILE_CHANGED)
        ((PNPEVENTNOTIFY)c->PnPEventNotifyHandler)(ctxOf(a), event, &profile, sizeof(profile));
    else
        ((PNPEVENTNOTIFY)c->PnPEventNotifyHandler)(ctxOf(a), event, NULL, 0);
}

static BOOLEAN noEntries(WKN_ADAPTER *a);

/* Record 0069, section 10, where no host's INF handling writes it (record
 * 0123, section 3.6; question 987, the maintainers' exception): on
 * Windows 95 WINWDM.386 loads the miniport on a node the converted INF gives
 * the System class, and nothing plays NetCfg's part. A miniport may read the
 * NetCfgInstanceId NetCfg writes on 2000 and later and fail its
 * initialization without it (rtux86xp.sys; rtump62x86.sys, record 0123).
 * When the adapter's configuration key has no such value, the host writes a
 * GUID made from the device's driver key name, stable across starts, in the
 * namespace and form of WDMHOST's (record 0069); any value there, or a key
 * whose value cannot be read, is left alone. */
static void supplyNetCfgInstanceId(WKN_ADAPTER *a)
{
    static const WCHAR digits[] = L"0123456789ABCDEF";
    static const WCHAR prefix[] = L"{574B4E44-4953-8000-";
    UNICODE_STRING name;
    HANDLE key;
    UCHAR probe[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8], bytes[8];
    WCHAR driver[129], text[39];
    ULONG need = 0, length = 0, first = 0x811C9DC5UL, second = 0x57444D4BUL, i, at;
    NTSTATUS s;
    /* Windows 95 only, where WINWDM.386 asks for the adapters' nodes: on NT
     * the host's own rule (record 0069) stands, which leaves a device it
     * gives no stable key without a value. */
    if (!WkNdisNodesWanted()) return;
    if (!a->Pdo || !NT_SUCCESS(IoOpenDeviceRegistryKey(a->Pdo, PLUGPLAY_REGKEY_DRIVER, KEY_ALL_ACCESS, &key)))
        return;
    RtlInitUnicodeString(&name, L"NetCfgInstanceId");
    s = ZwQueryValueKey(key, &name, KeyValuePartialInformation, probe, sizeof(probe), &need);
    if (s != STATUS_OBJECT_NAME_NOT_FOUND) {
        ZwClose(key);
        return;
    }
    zero(driver, sizeof(driver));
    if (!NT_SUCCESS(IoGetDeviceProperty(a->Pdo, DevicePropertyDriverKeyName, sizeof(driver) - sizeof(WCHAR),
            driver, &length)) || !driver[0]) {
        DbgPrint("wkndis: no NetCfgInstanceId and no driver key name to make one from\n");
        ZwClose(key);
        return;
    }
    for (i = 0; driver[i]; ++i) {
        WCHAR ch = driver[i];
        if (ch >= L'a' && ch <= L'z') ch = (WCHAR)(ch - L'a' + L'A');
        first = (first ^ ch) * 16777619UL;
        second = (second ^ ch) * 16777619UL;
    }
    for (i = 0; i < 4; ++i) {
        bytes[i] = (UCHAR)(first >> (24 - 8 * i));
        bytes[4 + i] = (UCHAR)(second >> (24 - 8 * i));
    }
    bytes[0] = (UCHAR)((bytes[0] & 0x3f) | 0x80);   /* the variant bits, as WDMHOST's */
    copy(text, prefix, sizeof(prefix) - sizeof(WCHAR));
    at = sizeof(prefix) / sizeof(WCHAR) - 1;
    for (i = 0; i < 8; ++i) {
        if (i == 2) text[at++] = L'-';
        text[at++] = digits[bytes[i] >> 4];
        text[at++] = digits[bytes[i] & 15];
    }
    text[at++] = L'}';
    text[at] = 0;
    s = ZwSetValueKey(key, &name, 0, REG_SZ, text, sizeof(text));
    ZwClose(key);
    DbgPrint("wkndis: NetCfgInstanceId supplied (%08lx)\n", s);
}

static NTSTATUS startAdapter(WKN_ADAPTER *a, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    int medium[1] = { 0 };               /* NdisMedium802_3 */
    UINT selected = 0;
    WKN_STATUS open = 0, s;
    int returned, slot;
    KIRQL old;
    NTSTATUS status;
    if (a->Phase != WKN_PHASE_NEW) return STATUS_INVALID_DEVICE_REQUEST;
    supplyNetCfgInstanceId(a);
    status = WkNdisCaptureHardware(a, raw, translated);
    if (!NT_SUCCESS(status)) {
        KeAcquireSpinLock(&a->Lock, &old);
        diagLifecycle(a, WK_DIAG_FAILED);
        KeReleaseSpinLock(&a->Lock, old);
        return status;
    }
    KeAcquireSpinLock(&a->Lock, &old);
    a->Shutdown = a->ShutdownTaken = FALSE;
    a->ShutdownHandler = a->ShutdownContext = NULL;
    a->Interrupt.Registered = a->Interrupt.HandedOff = FALSE;
    a->Phase = WKN_PHASE_INITIALIZING;
    diagLifecycle(a, WK_DIAG_STARTING);
    KeReleaseSpinLock(&a->Lock, old);
    s = ((INITIALIZE)a->Driver->Chars.InitializeHandler)(&open, &selected, medium, 1, a, a);
    if (s != WKN_SUCCESS) {
        WkNdisInterruptHalted(a);
        WkNdisCloseInterrupt(a, NULL, NULL);
        DbgPrint("wkndis: InitializeHandler failed (%08lx)\n", s);
        KeAcquireSpinLock(&a->Lock, &old);
        a->Phase = WKN_PHASE_HALTED;     /* nothing of it runs again; its removal deletes it */
        diagLifecycle(a, WK_DIAG_FAILED);
        KeReleaseSpinLock(&a->Lock, old);
        WkNdisStartDmaWork(a, FALSE);
        waitFor(a, noEntries);
        WkNdisReleaseHardware(a);
        return STATUS_UNSUCCESSFUL;
    }
    a->Block.MediaType = 0;
    pnpEvent(a, WKN_PNP_POWER_PROFILE_CHANGED);
    WkNdisStartDmaWork(a, TRUE);
    WkNdisSendInit(&a->Sends, !serialized(a));
    KeInitializeDpc(&a->HangDpc, hangDpc, a);
    KeAcquireSpinLock(&a->Lock, &old);
    {                                    /* the address read's time-out (doHang) */
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)a->HangSeconds * 10000000;
        a->HangSet = TRUE;
        KeSetTimer(&a->HangTimer, due, &a->HangDpc);
    }
    KeReleaseSpinLock(&a->Lock, old);
    WkNdisInterruptInitialized(a);
    if (!readAddress(a)) {
        /* Not published to translators: the miniport halted, as a failed
         * start leaves it; its removal deletes it. */
        unsigned i;
        WKN_TIMER *t;
        KeAcquireSpinLock(&a->Lock, &old);
        a->Phase = WKN_PHASE_HALTING;    /* no more hang checks, nothing more given */
        if (a->HangSet && KeCancelTimer(&a->HangTimer)) a->HangSet = FALSE;
        unpostLocked(a, &a->HangItem);
        if (a->ResetState == WKN_RESET_WANTED) a->ResetState = WKN_RESET_IDLE;   /* asked, not given: no waiters */
        KeReleaseSpinLock(&a->Lock, old);
        /* A reset the time-out gave the miniport, which may have completed
         * the query before its own completion, finishes before the halt. */
        waitFor(a, startDrained);
        waitFor(a, noHandleInterrupt);
        /* Connected through the halt, which may synchronize with it and
         * deregister it; disconnected after, if the miniport did not. */
        ((HALT)a->Driver->Chars.HaltHandler)(ctxOf(a));
        WkNdisInterruptHalted(a);
        WkNdisCloseInterrupt(a, NULL, NULL);
        KeAcquireSpinLock(&a->Lock, &old);
        a->Phase = WKN_PHASE_HALTED;
        diagLifecycle(a, WK_DIAG_FAILED);
        for (i = 0; i < WKN_TIMER_INLINE; ++i) unpostLocked(a, &a->TimerInline[i].Item);
        for (t = a->TimerPool; t; t = t->Next) unpostLocked(a, &t->Item);
        KeReleaseSpinLock(&a->Lock, old);
        waitFor(a, noEntries);
        WkNdisReleaseHardware(a);
        return STATUS_UNSUCCESSFUL;
    }
    KeAcquireSpinLock(&a->Lock, &old);
    a->Phase = WKN_PHASE_READY;
    diagLifecycle(a, WK_DIAG_RUNNING);
    /* The hang check, or the time-outs without one: the timer the address
     * read armed goes on (a firing queued or in the loop sets it again),
     * else it is set now. */
    if (!a->HangSet && !a->HangItem.Queued) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)a->HangSeconds * 10000000;
        a->HangSet = TRUE;
        KeSetTimer(&a->HangTimer, due, &a->HangDpc);
    }
    wakeLocked(a);
    KeReleaseSpinLock(&a->Lock, old);
    /* Now the translators: a claim, or the adapter given back by address
     * to the instance that held one of the same address (question 208),
     * at once when that instance's withdrawal is over, else by the end of
     * that withdrawal, so that its Withdrawn always comes first. */
    KeAcquireSpinLock(&hostLock, &old);
    slot = WkNdisAdapterReady(&claims, a->Address, &returned);
    if (slot != WKN_NONE) slotAdapter[slot] = a;
    a->Slot = slot;
    a->Admit = TRUE;
    if (returned) {
        int i;
        for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (instances[i].Id == returned) break;
        if (i < WKN_MAX_INSTANCES) {
            if (instances[i].State == IN_ORPHAN) queueReturnedLocked(i, a);
            else if (instances[i].State == IN_WITHDRAWING) instances[i].PendingReturn = a;
        }
    }
    KeReleaseSpinLock(&hostLock, old);
    DbgPrint("wkndis: adapter ready, number %d\n", slot == WKN_NONE ? -1 : (int)claims.Adapter[slot].Number);
    if (slot != WKN_NONE) WkNdisDoorReady(a, claims.Adapter[slot].Number, a->Address);
    return STATUS_SUCCESS;
}

/* Waits, at PASSIVE_LEVEL, until test holds under the adapter's lock. */
static void waitFor(WKN_ADAPTER *a, BOOLEAN (*test)(WKN_ADAPTER *a))
{
    for (;;) {
        KIRQL old;
        BOOLEAN ok;
        KeAcquireSpinLock(&a->Lock, &old);
        ok = test(a);
        KeReleaseSpinLock(&a->Lock, old);
        if (ok) return;
        sleepMs(1);
    }
}

static BOOLEAN noEntries(WKN_ADAPTER *a) { return a->Entries == 0 && !a->DmaPending; }
/* Once HALTING is published no deferred work starts (WkNdisRunInterrupt); a
 * HandleInterrupt already running finishes before the halt is called. */
static BOOLEAN noHandleInterrupt(WKN_ADAPTER *a) { return !a->Interrupt.Running; }
static BOOLEAN noCalls(WKN_ADAPTER *a) { return a->Calls == 0; }
static BOOLEAN returnDelivered(WKN_ADAPTER *a) { return !a->ReturnPending; }

/* A failed start's adapter with nothing in its miniport: no reset, no
 * request, no hang check pending. */
static BOOLEAN startDrained(WKN_ADAPTER *a)
{
    return a->ResetState == WKN_RESET_IDLE && !a->ResetItem.Queued && !a->RequestInMiniport && !a->HangSet &&
        !a->HangItem.Queued && !a->DmaPending;
}

/* Everything given to the miniport settled: the withdrawal taken by the
 * loop, every translator's operation finished and told, nothing in the
 * miniport (sends, request, reset, replays, transfers), no frame or return
 * waiting. The loop itself may still run the miniport's timers. */
static BOOLEAN settled(WKN_ADAPTER *a)
{
    return a->Phase == WKN_PHASE_WITHDRAWN && !a->WithdrawItem.Queued && !a->OpsOpen && WkNdisSendIdle(&a->Sends) &&
        !a->InMiniport && !a->RequestInMiniport && !a->RequestHead && a->ResetState == WKN_RESET_IDLE && !a->ReplayHead &&
        !a->RxPending && !a->ReturnsOut && !a->ReturnPending && !a->DmaPending;
}

static BOOLEAN finished(WKN_ADAPTER *a) { return quietLocked(a) && noEntries(a); }

/* The withdrawal and halt (record 0030, section 3.3), at most once per
 * initialization: translators' calls refused and those in progress waited
 * for; the withdrawal queued to the loop and every operation the miniport
 * holds settled; then the instance told (Withdrawn, the last callback for
 * its handle; Returned at once after it if an adapter of the same address
 * is already back); then the halt; then the adapter out of the registry,
 * its loop and DPCs at rest and the miniport's calls into it over. At a
 * surprise removal a 5.1 miniport is told of it once the withdrawal is
 * queued and before the wait for its operations, so that it can cancel the
 * IRPs those wait on (question 362), if its attributes say it handles a
 * surprise removal, and once the loop has taken the withdrawal, after which
 * the loop gives it no send, request, reset or hang check. */
static BOOLEAN withdrawalTaken(WKN_ADAPTER *a) { return a->Phase == WKN_PHASE_WITHDRAWN; }

/* A surprise removal's drain. The device is gone: a send the miniport holds
 * may never be completed. Once the withdrawal is taken, no interrupt work is
 * queued or running and nothing but such sends is outstanding, and that has
 * held for one hang period with no send completing, the loop retires them as
 * a reset abandons sends (doRetire): each is told aborted, and its record and
 * packet stay (Abandoned) until the halt, so the miniport's late completion
 * is still recognised and nothing it may touch is freed before it is halted. */
static BOOLEAN onlySendsHeldLocked(WKN_ADAPTER *a)
{
    return a->Phase == WKN_PHASE_WITHDRAWN && !a->WithdrawItem.Queued && !a->RetireItem.Queued && a->InMiniport &&
        !a->RequestInMiniport && !a->RequestHead && a->ResetState == WKN_RESET_IDLE && !a->ReplayHead &&
        !a->Interrupt.DpcRefs && !a->Interrupt.Item.Queued && !a->Interrupt.Running && !a->Interrupt.Deferred;
}

static void drainRemoved(WKN_ADAPTER *a)
{
    ULONG since = 0, now, limit = (a->HangSeconds ? a->HangSeconds : 1) * 1000;
    LONG ops = -1;
    BOOLEAN timing = FALSE;
    for (;;) {
        KIRQL old;
        BOOLEAN done, held, retire = FALSE;
        NdisGetSystemUpTime(&now);       /* milliseconds, whatever the timer's resolution */
        KeAcquireSpinLock(&a->Lock, &old);
        done = settled(a);
        held = !done && onlySendsHeldLocked(a);
        if (!held || a->OpsOpen != ops) timing = FALSE;
        ops = a->OpsOpen;
        if (held && !timing) {
            timing = TRUE;
            since = now;
        } else if (held && now - since >= limit) {
            postLocked(a, &a->RetireItem, WKN_W_RETIRE);
            timing = FALSE;
            retire = TRUE;
        }
        KeReleaseSpinLock(&a->Lock, old);
        if (done) return;
        if (retire) DbgPrint("wkndis: surprise removal: sends the miniport still holds are retired\n");
        sleepMs(1);
    }
}

static void stopAdapter(WKN_ADAPTER *a, BOOLEAN surprise, BOOLEAN stopped)
{
    KIRQL old;
    int index = -1, holder = 0;
    WKN_ADAPTER *given = NULL;
    ULONG generation = 0;
    WKN_OWNER owner;
    WKN_CLIENT c;
    unsigned i;
    BOOLEAN run;
    WKN_TIMER *r;
    WKN_SEND *s;
    KeAcquireSpinLock(&a->Lock, &old);
    run = a->Phase == WKN_PHASE_READY;
    if (run) diagLifecycle(a, WK_DIAG_STOPPING);
    KeReleaseSpinLock(&a->Lock, old);
    if (run) {
        /* An instance this adapter was given back to has its Returned
         * before anything of the withdrawal (question 262). */
        for (;;) {
            KeAcquireSpinLock(&hostLock, &old);
            if (!a->Bound || instances[a->Bound - 1].State != IN_RETURNING) break;
            KeReleaseSpinLock(&hostLock, old);
            waitFor(a, returnDelivered);
        }
        a->Admit = FALSE;
        if (a->Slot != WKN_NONE) {
            /* An adapter of the same address already ready and free goes
             * back to the holder now, as at its own readiness had this one
             * been withdrawn first: Returned after this Withdrawn. */
            int back = WKN_NONE;
            holder = WkNdisAdapterWithdrawnReturn(&claims, a->Slot, &back);
            if (back != WKN_NONE) given = slotAdapter[back];
            slotAdapter[a->Slot] = NULL;
            a->Slot = WKN_NONE;
        }
        if (a->Bound) {
            index = a->Bound - 1;
            instances[index].State = IN_WITHDRAWING;
            generation = instances[index].Generation;
        }
        for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (instances[i].PendingReturn == a) instances[i].PendingReturn = NULL;
        if (given) {
            for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (instances[i].Id == holder) break;
            if (i < WKN_MAX_INSTANCES) {
                if (instances[i].State == IN_ORPHAN) queueReturnedLocked((int)i, given);
                else if (instances[i].State == IN_WITHDRAWING) instances[i].PendingReturn = given;
            }
        }
        KeReleaseSpinLock(&hostLock, old);
        WkNdisDoorWithdrawn(a);          /* the door gives it nothing more (wkndwpa.c) */
        waitFor(a, noCalls);
        post(a, &a->WithdrawItem, WKN_W_WITHDRAW);
        if (a->Driver->RouteA) {
            waitFor(a, withdrawalTaken);
            a->Driver->RouteA->BeforeDrain(ctxOf(a), surprise);
        } else if (surprise && (a->Attributes & NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK) && a->Driver->Chars.PnPEventNotifyHandler) {
            waitFor(a, withdrawalTaken);
            /* The surprise notification runs outside the adapter loop. The
             * interrupt stays connected through it and the drain: a completion
             * already latched by the ISR or queued for HandleInterrupt is
             * still delivered. It is disconnected after the halt. */
            pnpEvent(a, WKN_PNP_SURPRISE_REMOVED);
        }
        if (surprise) drainRemoved(a);
        else waitFor(a, settled);
        /* The instance: Withdrawn, then its handle dead. */
        if (index >= 0) {
            owner.Instance = index + 1;
            owner.Generation = generation;
            if (beginCallback(owner, TRUE, &c)) {
                if (c.Withdrawn) c.Withdrawn(c.Context);
                endCallback(owner);
            }
            KeAcquireSpinLock(&hostLock, &old);
            if (instances[index].Generation == generation && instances[index].State == IN_WITHDRAWING) {
                WKN_ADAPTER *back = instances[index].PendingReturn;
                ++instances[index].Generation;
                instances[index].Adapter = NULL;
                instances[index].State = IN_ORPHAN;
                if (back) queueReturnedLocked(index, back);
            }
            a->Bound = 0;
            KeReleaseSpinLock(&hostLock, old);
        }
    } else {
        goto out;                        /* never started, its start failed, or already halted */
    }
    /* The halt: the loop goes on running the miniport's timers and giving
     * back its packets while it runs, as its halt may wait for them. */
    KeAcquireSpinLock(&a->Lock, &old);
    a->Phase = WKN_PHASE_HALTING;
    KeReleaseSpinLock(&a->Lock, old);
    /* NDIS 5.1 MiniportHalt (ff549451): the miniport masks its device through
     * NdisMSynchronizeWithInterrupt and deregisters its interrupt from inside
     * the halt, so the interrupt stays connected until the halt returns; the
     * host disconnects it then if the miniport did not. Deferred work is not
     * given beside the halt (WkNdisRunInterrupt), and any running finishes first. */
    waitFor(a, noHandleInterrupt);
    if (stopped && a->Driver->RouteA) a->Driver->RouteA->Stop(ctxOf(a));
    else ((HALT)a->Driver->Chars.HaltHandler)(ctxOf(a));
    WkNdisInterruptHalted(a);
    WkNdisCloseInterrupt(a, NULL, NULL);
    KeAcquireSpinLock(&a->Lock, &old);
    a->Phase = WKN_PHASE_HALTED;
    diagLifecycle(a, WK_DIAG_STOPPED);
    for (i = 0; i < WKN_TIMER_INLINE; ++i) unpostLocked(a, &a->TimerInline[i].Item);
    for (r = a->TimerPool; r; r = r->Next) unpostLocked(a, &r->Item);
    KeReleaseSpinLock(&a->Lock, old);
out:
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_LIVE_MAX; ++i) if (live[i] == a) live[i] = NULL;
    a->Live = FALSE;
    KeReleaseSpinLock(&hostLock, old);
    waitFor(a, finished);
    while ((s = a->Abandoned) != NULL) { a->Abandoned = s->Next; freeSend(s); }
    WkNdisReleaseHardware(a);
    while ((r = a->TimerPool) != NULL) { a->TimerPool = r->Next; ExFreePool(r); }
}

static NTSTATUS complete(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* ------------------------------------------------------------ control devices (question 343) */

/* A control device's extension: the mark (neither 0, the NullValue an
 * adapter's extension starts with, nor the anchor's signature), the
 * miniport's dispatch table and its link's name, copied. */
#define WKN_CONTROL_MARK 0x4C52434BUL    /* "KCRL" */
typedef struct WKN_CONTROL {
    WKN_U32 Mark;
    WKN_DRIVER *RouteOwner;
    struct WKN_CONTROL *RouteNext;
    PDEVICE_OBJECT Device;
    PDRIVER_DISPATCH Major[IRP_MJ_MAXIMUM_FUNCTION + 1];
    UNICODE_STRING Link;
    WCHAR Text[1];
} CONTROL;

static CONTROL *controlOf(PDEVICE_OBJECT device)
{
    if (!device || device == anchorDevice || !device->DeviceExtension) return NULL;
    if (*(WKN_U32 *)device->DeviceExtension != WKN_CONTROL_MARK) return NULL;
    return device->DeviceExtension;
}

/* The supplicant's door's device (wkndwpa.c), the host's own: made once, on
 * no route's list of controls, never deregistered (question 976). */
static PDEVICE_OBJECT hostDoorDevice;

static WKN_STATUS registerControl(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link,
    PDRIVER_DISPATCH *major, PDEVICE_OBJECT *device, PVOID *handle, BOOLEAN host)
{
    WKN_DRIVER *d;
    PDRIVER_OBJECT driver = NULL;
    PDEVICE_OBJECT o;
    CONTROL *c;
    KIRQL old;
    NTSTATUS s;
    ULONG i, n;
    *device = NULL;
    *handle = NULL;
    startOnce();
    KeAcquireSpinLock(&hostLock, &old);
    for (d = drivers; d; d = d->Next) {
        if (d == wrapper && d->Registered) { driver = d->DriverObject; break; }
    }
    KeReleaseSpinLock(&hostLock, old);
    if (!driver) return WKN_NOT_SUPPORTED;
    n = link && link->Buffer ? link->Length & ~1UL : 0;
    if (!major || !name || n > 0xFFF0) return WKN_FAILURE;
    s = IoCreateDevice(driver, FIELD_OFFSET(CONTROL, Text) + n + sizeof(WCHAR), name, FILE_DEVICE_NETWORK, 0, FALSE, &o);
    if (!NT_SUCCESS(s)) {
        DbgPrint("wkndis: a control device not made (%08lx)\n", (ULONG)s);
        return (WKN_STATUS)(s & 0xFFFFFFFFUL);
    }
    if (!WkNdisTrackDevice(o)) {
        IoDeleteDevice(o);
        return WKN_RESOURCES;
    }
    c = o->DeviceExtension;
    zero(c, FIELD_OFFSET(CONTROL, Text) + n + sizeof(WCHAR));
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) c->Major[i] = major[i];
    copy(c->Text, n ? link->Buffer : c->Text, n);
    c->Link.Buffer = c->Text;
    c->Link.Length = (USHORT)n;
    c->Link.MaximumLength = (USHORT)(n + sizeof(WCHAR));
    c->Mark = WKN_CONTROL_MARK;
    if (host) {                          /* the route's dispatch knows it before its link is seen */
        KeAcquireSpinLock(&hostLock, &old);
        hostDoorDevice = o;
        KeReleaseSpinLock(&hostLock, old);
    }
    if (n) {
        s = IoCreateSymbolicLink(&c->Link, name);
        if (!NT_SUCCESS(s)) {            /* a link of that name the host did not make stays */
            DbgPrint("wkndis: a control device's link not made (%08lx)\n", (ULONG)s);
            if (host) {
                KeAcquireSpinLock(&hostLock, &old);
                hostDoorDevice = NULL;
                KeReleaseSpinLock(&hostLock, old);
            }
            retireHostDevice(o);
            c->Mark = WKN_RETIRED_STAMP;
            WkNdisDeleteHostDevice(o);
            return (WKN_STATUS)(s & 0xFFFFFFFFUL);
        }
    }
    c->Device = o;
    if (!host && d->RouteA) {
        c->RouteOwner = d;
        KeAcquireSpinLock(&hostLock, &old);
        c->RouteNext = d->RouteControls;
        d->RouteControls = c;
        KeReleaseSpinLock(&hostLock, old);
    }
    o->Flags &= ~DO_DEVICE_INITIALIZING;
    *device = o;
    *handle = o;
    return WKN_SUCCESS;
}

WKN_STATUS NDISAPI NdisMRegisterDevice(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link,
    PDRIVER_DISPATCH *major, PDEVICE_OBJECT *device, PVOID *handle)
{
    return registerControl(wrapper, name, link, major, device, handle, FALSE);
}

/* The door's device, on the driver object of the registered wrapper given:
 * an ordinary miniport's, at its registration, or a route A wrapper's, at
 * its first adapter, once its DriverEntry has succeeded (question 976).
 * Either object outlives the host's use of it: no hosted NDIS 5 miniport is
 * unloaded (NdisMRegisterUnloadHandler), WDMHOST.SYS unloads no hosted
 * driver that still has a device object (src/host/hbus.c, claimUnload), and
 * the Windows 95 backend keeps every image it hosts resident. A route A
 * wrapper's dispatch reaches it through routeOwnsDevice. */
WKN_STATUS WkNdisHostDevice(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link,
    PDRIVER_DISPATCH *major, PDEVICE_OBJECT *device, PVOID *handle)
{
    return registerControl(wrapper, name, link, major, device, handle, TRUE);
}

WKN_STATUS NDISAPI NdisMDeregisterDevice(PVOID handle)
{
    PDEVICE_OBJECT o = handle;
    CONTROL *c = controlOf(o);
    if (!c || o == hostDoorDevice) return WKN_FAILURE;  /* the door is the host's */
    if (c->Link.Length) {
        NTSTATUS s = IoDeleteSymbolicLink(&c->Link);
        if (!NT_SUCCESS(s)) {            /* success means both objects gone: the registration stays for a retry */
            DbgPrint("wkndis: a control device's link not deleted (%08lx)\n", (ULONG)s);
            return WKN_FAILURE;
        }
    }
    if (c->RouteOwner) {
        CONTROL **link;
        KIRQL old;
        KeAcquireSpinLock(&hostLock, &old);
        for (link = &c->RouteOwner->RouteControls; *link && *link != c; link = &(*link)->RouteNext) ;
        if (*link) *link = c->RouteNext;
        else {
            KeReleaseSpinLock(&hostLock, old);
            return WKN_FAILURE;
        }
        /* Retiring before its mark goes, in one hold of the lock, so that
         * no request (a close above all) finds it neither a control nor
         * retiring (record 0030, section 3.4f). */
        retireHostLocked(o);
        c->Mark = WKN_RETIRED_STAMP;
        KeReleaseSpinLock(&hostLock, old);
    }
    retireHostDevice(o);
    c->Mark = WKN_RETIRED_STAMP;
    WkNdisDeleteHostDevice(o);
    return WKN_SUCCESS;
}

/* An IRP for a control device: to the miniport's routine for its major
 * function, refused where it has none; Plug and Play and power, which NDIS
 * keeps for itself, completed as for a device in no stack. */
static BOOLEAN controlDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    CONTROL *c = controlOf(device);
    UCHAR major;
    if (!c) return FALSE;
    major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    /* A close ends a file whether the miniport has a routine for it or not. */
    if (major == IRP_MJ_CLOSE) hostFileGone(device, irp);
    if (major == IRP_MJ_PNP) {
        *result = irp->IoStatus.Status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
    } else if (major == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        *result = complete(irp, STATUS_SUCCESS);
    } else if (major <= IRP_MJ_MAXIMUM_FUNCTION && c->Major[major]) {
        PFILE_OBJECT file = IoGetCurrentIrpStackLocation(irp)->FileObject;
        /* A deregistration that came after the mark was read: refused as
         * for a device being deleted (section 3.4f). */
        if (major == IRP_MJ_CREATE && !hostFileOpening(device, irp)) {
            irp->IoStatus.Information = 0;
            *result = complete(irp, STATUS_DELETE_PENDING);
            return TRUE;
        }
        *result = c->Major[major](device, irp);
        /* The stack location may be gone once the IRP is completed. */
        if (major == IRP_MJ_CREATE && file && !NT_SUCCESS(*result) && *result != STATUS_PENDING)
            fileOpenFailed(device);
    } else {
        irp->IoStatus.Information = 0;
        *result = complete(irp, STATUS_INVALID_DEVICE_REQUEST);
    }
    return TRUE;
}

/* For the route A layer (record 0122, section 3.1, item 5): whether the
 * supplicant's door is on a driver object, and its requests served before
 * anything of a wrapper is asked, so that a wrapper withdrawn explicitly
 * after its first adapter leaves the door its host's dispatch. */
BOOLEAN NTAPI WkNdisDoorOn(PDRIVER_OBJECT driver)
{
    KIRQL old;
    BOOLEAN on;
    if (!driver || !started) return FALSE;
    /* Read under the lock that registerControl clears the pointer under
     * before it deletes a door whose link failed, so the device is live
     * while its owner is compared. */
    KeAcquireSpinLock(&hostLock, &old);
    on = (BOOLEAN)(hostDoorDevice && hostDoorDevice->DriverObject == driver);
    KeReleaseSpinLock(&hostLock, old);
    return on;
}

BOOLEAN NTAPI WkNdisDoorDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *status)
{
    /* hostDoorDevice is compared only, never dereferenced. */
    if (!device || device != hostDoorDevice) return FALSE;
    return controlDispatch(device, irp, status);
}

/* A retiring device of the host's, or one whose driver object's dispatch the
 * route A layer found no registration owning (record 0030, section 3.4f):
 * answered as for a device being deleted. Plug and Play completed with the
 * IRP's status and information as they came (a filter's removal finds
 * nothing below to fail it), power accepted as a control's is, a create
 * refused with STATUS_DELETE_PENDING as Windows refuses an open of a device
 * being deleted, cleanup and close done (a close counted), the rest refused
 * likewise. FALSE, the IRP untouched, for a device that is not the host's;
 * with retiring, only for one whose deletion the host has asked. Exported,
 * without retiring, for the route A layer. */
static void deletePendingAnswer(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result);

static BOOLEAN hostDeviceDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result, BOOLEAN retiring)
{
    HOST_DEVICE *h;
    BOOLEAN ours, live;
    KIRQL old;
    if (!device || !started) return FALSE;
    KeAcquireSpinLock(&hostLock, &old);
    h = findHostLocked(device);
    ours = h && (!retiring || h->Retiring);
    live = h && !h->Retiring;
    KeReleaseSpinLock(&hostLock, old);
    if (!ours) return FALSE;
    /* A live Windows 95 node, which no route A wrapper lists as its own: the
     * host's own answer, as on its own entries (wkndisnode.c). */
    if (live && WkNdisNodeDispatch(device, irp, result)) return TRUE;
    deletePendingAnswer(device, irp, result);
    return TRUE;
}

/* The answer for a device being deleted, as hostDeviceDispatch gives it. */
static void deletePendingAnswer(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    if (major == IRP_MJ_PNP) {
        *result = irp->IoStatus.Status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return;
    }
    irp->IoStatus.Information = 0;
    if (major == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        *result = complete(irp, STATUS_SUCCESS);
    } else if (major == IRP_MJ_CLEANUP) {
        *result = complete(irp, STATUS_SUCCESS);
    } else if (major == IRP_MJ_CLOSE) {
        hostFileGone(device, irp);
        *result = complete(irp, STATUS_SUCCESS);
    } else {
        *result = complete(irp, STATUS_DELETE_PENDING);
    }
}

static BOOLEAN retiringDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    return hostDeviceDispatch(device, irp, result, TRUE);
}

BOOLEAN NTAPI WkNdisHostDispatch(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    return hostDeviceDispatch(device, irp, result, FALSE);
}

/* For the route A layer, about a device that is neither the host's by its
 * record nor owned by any registration, before it gives the device to a
 * vendor's entry (record 0030, section 3.4f): a control or an adapter's FDO
 * of the host's past its backend's token (its extension stamped), or an
 * anchor that is no longer the anchor (its signature), is answered as a
 * device being deleted, and TRUE returned; FALSE, the IRP untouched, for
 * any other. The IRP holds the device, so its extension can be read. */
BOOLEAN NTAPI WkNdisHostRetired(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    WKN_U32 word;
    BOOLEAN retired;
    KIRQL old;
    if (!device || !started || !device->DeviceExtension) return FALSE;
    word = *(volatile WKN_U32 *)device->DeviceExtension;
    retired = word == WKN_RETIRED_STAMP;
    if (!retired && word == WKN_SIGNATURE) {
        KeAcquireSpinLock(&hostLock, &old);
        retired = device != anchorDevice;
        KeReleaseSpinLock(&hostLock, old);
    }
    if (!retired) return FALSE;
    deletePendingAnswer(device, irp, result);
    return TRUE;
}

/* Whether a device is one of the host's (record 0030, section 3.4f), for the
 * route A layer; NULL asks whether the host records its devices, which it
 * does once its backend has said it reports their deletions. */
BOOLEAN NTAPI WkNdisHostOwns(PDEVICE_OBJECT device)
{
    BOOLEAN ours;
    KIRQL old;
    if (!device) return deletionReported;
    if (!started) return FALSE;
    KeAcquireSpinLock(&hostLock, &old);
    ours = findHostLocked(device) != NULL;
    KeReleaseSpinLock(&hostLock, old);
    return ours;
}

static BOOLEAN held(WKN_ADAPTER *a)
{
    KIRQL old;
    BOOLEAN h;
    unsigned i;
    KeAcquireSpinLock(&hostLock, &old);
    h = a->Bound != 0;
    for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (instances[i].PendingReturn == a) h = TRUE;
    KeReleaseSpinLock(&hostLock, old);
    return h;
}

/* Taken off its route A wrapper's adapters and made retiring in one hold of
 * the host's lock, so that no request finds it neither the wrapper's nor
 * retiring (section 3.4f). Called with the lock held. */
static void retireAdapterLocked(WKN_ADAPTER *a)
{
    WKN_ADAPTER **link;
    HOST_DEVICE *h;
    for (link = &a->Driver->RouteAdapters; *link && *link != a; link = &(*link)->RouteNext) ;
    if (*link) *link = a->RouteNext;
    h = findHostLocked(a->Fdo);
    if (h) h->Retiring = TRUE;
}

static void unlinkRouteAdapter(WKN_ADAPTER *a)
{
    KIRQL old;
    KeAcquireSpinLock(&hostLock, &old);
    retireAdapterLocked(a);
    KeReleaseSpinLock(&hostLock, old);
}

/* The host's own answers, before an adapter's: a retiring device of the
 * host's, a Windows 95 node's device, a miniport's control. A control's
 * deregistration marks it retiring and only then replaces its mark with
 * the retired stamp, so a request that finds it no longer a control asks
 * again whether it is retiring: read in this order, it finds one or the
 * other (section 3.4f), and a close is never lost to the race. A device
 * whose record has ended since (the backend's token taken) carries the
 * stamp: answered as being deleted. Then a device that is not the host's
 * at all, which reaches these entries only while a route A registration is
 * made again on its driver object, before the layer binds: refused, never
 * taken for an adapter. */
static BOOLEAN hostFirst(PDEVICE_OBJECT device, PIRP irp, NTSTATUS *result)
{
    UCHAR major;
    if (retiringDispatch(device, irp, result)) return TRUE;
    if (WkNdisNodeDispatch(device, irp, result)) return TRUE;
    if (controlDispatch(device, irp, result)) return TRUE;
    if (retiringDispatch(device, irp, result)) return TRUE;
    if (device != anchorDevice && WkNdisHostRetired(device, irp, result)) return TRUE;
    if (!deletionReported || device == anchorDevice || WkNdisHostOwns(device)) return FALSE;
    major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    if (major == IRP_MJ_PNP) {
        *result = irp->IoStatus.Status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return TRUE;
    }
    if (major == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        *result = irp->IoStatus.Status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return TRUE;
    }
    irp->IoStatus.Information = 0;
    *result = complete(irp, STATUS_INVALID_DEVICE_REQUEST);
    return TRUE;
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT device, PIRP irp)
{
    WKN_ADAPTER *a = device->DeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS s;
    if (hostFirst(device, irp, &s)) return s;            /* retiring, a node or a control (section 3.4f) */
    if (device == anchorDevice) return complete(irp, STATUS_INVALID_DEVICE_REQUEST);
    switch (sp->MinorFunction) {
    case IRP_MN_START_DEVICE:
        s = passDownAndWait(a, irp);
        if (NT_SUCCESS(s)) s = startAdapter(a, sp->Parameters.StartDevice.AllocatedResources,
            sp->Parameters.StartDevice.AllocatedResourcesTranslated);
        if (NT_SUCCESS(s)) WkNdisNodeReady(a);
        return complete(irp, s);
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        WkNdisNodeRelations(a, irp);
        break;
    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_QUERY_STOP_DEVICE:
        if (held(a)) return complete(irp, STATUS_UNSUCCESSFUL);
        break;
    case IRP_MN_STOP_DEVICE:
        /* The miniport withdrawn and halted as for a removal, and the
         * record made new, so that the start that follows (a restart, as
         * WINWDM's backends send after a stop) initializes it again
         * (question 265). */
        stopAdapter(a, FALSE, TRUE);
        {
            WKN_DRIVER *d = a->Driver;
            PDEVICE_OBJECT pdo = a->Pdo, lower = a->Lower;
            KIRQL old;
            WKN_ADAPTER *routeNext;
            WK_DIAG_TICKET ticket = a->DiagTicket;
            WK_DIAG_ROW row = a->DiagRow;
            if (d->RouteA) KeAcquireSpinLock(&hostLock, &old);
            routeNext = a->RouteNext;
            initAdapter(a, d, device, pdo);
            a->DiagTicket = ticket;
            a->DiagRow = row;
            a->DiagRow.Valid &= WK_DIAG_OIDS;
            a->DiagRow.Association = 0;
            diagLifecycle(a, WK_DIAG_STOPPED);
            a->RouteNext = routeNext;
            if (d->RouteA) KeReleaseSpinLock(&hostLock, old);
            a->Lower = lower;
            a->Block.NextDeviceObject = lower;
            if (!makeLive(a)) {
                a->Phase = WKN_PHASE_HALTED;     /* a later start fails; its removal deletes it */
                DbgPrint("wkndis: no room among the live adapters after a stop\n");
            }
        }
        break;
    case IRP_MN_SURPRISE_REMOVAL:
        WkNdisNodeGone(a);
        stopAdapter(a, TRUE, FALSE);
        break;
    case IRP_MN_REMOVE_DEVICE:
        WkNdisNodeGone(a);
        stopAdapter(a, FALSE, FALSE);
        if (a->Driver->RouteA) a->Driver->RouteA->Remove(a->Driver->DriverObject, a->Pdo);
        unlinkRouteAdapter(a);
        {
            KIRQL old;
            /* diagAdapter's contract: the adapter lock held. */
            KeAcquireSpinLock(&a->Lock, &old);
            diagAdapter(a, WK_DIAG_WITHDRAW);
            KeReleaseSpinLock(&a->Lock, old);
        }
        IoSkipCurrentIrpStackLocation(irp);
        s = IoCallDriver(a->Lower, irp);
        IoDetachDevice(a->Lower);
        WkNdisNodeParentRemoved(a);
        stampRetired(device);            /* halted: nothing reads its block now */
        WkNdisDeleteHostDevice(device);
        return s;
    default:
        break;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(a->Lower, irp);
}

/* Record 0043, section 3.2: the shutdown item fences the loop's traffic.
 * Count admission as a call so withdrawal waits for the PASSIVE callback,
 * while the miniport's timer and return work may still run. */
static BOOLEAN shutdownTaken(WKN_ADAPTER *a) { return a->ShutdownTaken; }
static void shutdownAdapter(PVOID handle)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    PVOID handler = NULL, context = NULL;
    BOOLEAN run = FALSE;
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&hostLock, &old);
    KeAcquireSpinLockAtDpcLevel(&a->Lock);
    if (a->Admit && a->Phase == WKN_PHASE_READY && !a->Shutdown) {
        a->Shutdown = TRUE;
        ++a->Calls;
        run = TRUE;
        handler = a->Driver->Chars.AdapterShutdownHandler;
        context = ctxOf(a);
        if (!handler) { handler = a->ShutdownHandler; context = a->ShutdownContext; }
        postLocked(a, &a->ShutdownItem, WKN_W_SHUTDOWN);
    }
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
    KeReleaseSpinLock(&hostLock, old);
    if (run) {
        waitFor(a, shutdownTaken);
        /* VOID (*)(PVOID) as stdcall: ndis.h names no convention for the
         * shutdown handler, and the DDK's x86 build gives drivers /Gz
         * (bin/i386mk.inc, MSC_CALL_TYPE), as for the halt handler. */
        if (handler) ((HALT)handler)(context);
        KeAcquireSpinLock(&a->Lock, &old);
        --a->Calls;
        KeReleaseSpinLock(&a->Lock, old);
    }
    exitMiniport(a);
}

/* Route A owns this wrapper even though ordinary registered wrappers are
 * resident. Entry failure reaches here before any device can have started. */
static void routePrepare(PVOID wrapper, const WK_ROUTE_A_CALLBACKS *callbacks)
{
    WKN_DRIVER *d = wrapper;
    d->RouteA = callbacks;
}

static void routeWithdraw(PVOID wrapper, VOID (*finish)(PVOID), PVOID context)
{
    WKN_DRIVER *d = wrapper, **link, *other = NULL;
    WKN_ADAPTER *a;
    PDEVICE_OBJECT oldAnchor = NULL;
    KIRQL old;
    KeAcquireSpinLock(&hostLock, &old);
    d->Registered = FALSE;
    for (link = &drivers; *link != d; link = &(*link)->Next) ;
    *link = d->Next;
    if (anchorDevice && anchorDevice->DriverObject == d->DriverObject) {
        oldAnchor = anchorDevice;
        anchorDevice = NULL;
        for (other = drivers; other; other = other->Next)
            if (other->Registered && (!other->RouteA || other->RouteAdapters)) break;
    }
    /* The door made on this wrapper's driver object (at its first adapter)
     * keeps that object from being unloaded, so no host withdraws it after
     * then; a withdrawal here could only come from a driver that unloads
     * with device objects left, and the door is not moved (question 976). */
    if (hostDoorDevice && hostDoorDevice->DriverObject == d->DriverObject)
        DbgPrint("wkndis: a route A wrapper withdrawn under the supplicant's door\n");
    KeReleaseSpinLock(&hostLock, old);

    /* The layer has closed dispatch and waited for in-flight PnP and
     * AddDevice before calling Withdraw. */
    for (;;) {
        KeAcquireSpinLock(&hostLock, &old);
        a = d->RouteAdapters;
        if (a) retireAdapterLocked(a);
        KeReleaseSpinLock(&hostLock, old);
        if (!a) break;
        WkNdisNodeGone(a);
        stopAdapter(a, FALSE, FALSE);
        d->RouteA->Remove(d->DriverObject, a->Pdo);
        IoDetachDevice(a->Lower);
        WkNdisNodeParentRemoved(a);
        stampRetired(a->Fdo);
        WkNdisDeleteHostDevice(a->Fdo);
    }
    finish(context);
    if (oldAnchor) {
        WkNdisDeleteHostDevice(oldAnchor);
        if (other) makeAnchor(other->DriverObject);
    }
}

static void routeRelease(PVOID wrapper)
{
    WKN_DRIVER *d = wrapper;
    /* Upper deregistration has drained, including any close already taken
     * off its handle list. Clean up a control left by a failed open. */
    while (d->RouteControls) NdisMDeregisterDevice(d->RouteControls->Device);
    ExFreePool(d);
}

static BOOLEAN routeOwnsDevice(PVOID wrapper, PDEVICE_OBJECT device)
{
    WKN_DRIVER *d = wrapper;
    WKN_ADAPTER *a;
    CONTROL *c;
    BOOLEAN found;
    KIRQL old;
    KeAcquireSpinLock(&hostLock, &old);
    for (a = d->RouteAdapters; a && a->Fdo != device; a = a->RouteNext) ;
    for (c = d->RouteControls; c && c->Device != device; c = c->RouteNext) ;
    found = a || c || device == anchorDevice ||
        (device == hostDoorDevice && device->DriverObject == d->DriverObject);
    KeReleaseSpinLock(&hostLock, old);
    return found;
}

static WKN_PACKET *routeReceivePacket(PVOID mdl, ULONG length, WKN_STATUS status)
{
    WKN_PACKET *packet = newPacket(NULL, 0);
    WKN_PACKET_OOB *oob;
    if (!packet) return NULL;
    packet->Private.Head = packet->Private.Tail = mdl;
    packet->Private.Count = 1;
    packet->Private.TotalLength = length;
    packet->Private.PhysicalCount = NDIS_BUFFER_TO_SPAN_PAGES((PMDL)mdl);
    oob = (WKN_PACKET_OOB *)((PUCHAR)packet + packet->Private.NdisPacketOobOffset);
    oob->Status = (long)status;
    return packet;
}

static void routeFreePacket(WKN_PACKET *packet) { NdisFreePacket(packet); }
static unsigned routeReadVersion(void) { return routeVersion; }

VOID NTAPI WkNdisRouteARequestReset(PVOID handle)
{
    WKN_ADAPTER *a = enterMiniport(handle);
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->Phase == WKN_PHASE_READY && !a->ShutdownTaken &&
        a->ResetState == WKN_RESET_IDLE && a->Driver->Chars.ResetHandler) {
        a->ResetState = WKN_RESET_WANTED;
        wakeLocked(a);
    }
    KeReleaseSpinLock(&a->Lock, old);
    exitMiniport(a);
}

const WK_ROUTE_A_HOST *NTAPI WkNdisRouteA2(void)
{
    static const WK_ROUTE_A_HOST ops = {
        routePrepare, routeWithdraw, routeRelease, routeOwnsDevice,
        WkNdisNodeDispatch, routeOpenDriverKey,
        packetIndicate, routeReceivePacket, routeFreePacket, routeReadVersion
    };
    return &ops;
}

/* Power is still passed down after the orderly shutdown callback. */
static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT device, PIRP irp)
{
    WKN_ADAPTER *a = device->DeviceExtension;
    NTSTATUS s;
    if (hostFirst(device, irp, &s)) return s;
    PoStartNextPowerIrp(irp);
    if (device == anchorDevice) return complete(irp, STATUS_SUCCESS);
    {
        PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
        if (stack->MinorFunction == IRP_MN_SET_POWER && stack->Parameters.Power.Type == SystemPowerState &&
            stack->Parameters.Power.State.SystemState == PowerSystemShutdown) shutdownAdapter(a);
    }
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(a->Lower, irp);
}

static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT device, PIRP irp)
{
    WKN_ADAPTER *a = device->DeviceExtension;
    NTSTATUS s;
    if (hostFirst(device, irp, &s)) return s;
    if (device == anchorDevice) return complete(irp, STATUS_INVALID_DEVICE_REQUEST);
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(a->Lower, irp);
}

static NTSTATUS NTAPI dispatchOther(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    NTSTATUS s;
    if (hostFirst(device, irp, &s)) return s;
    if (device == anchorDevice && (major == IRP_MJ_CREATE || major == IRP_MJ_CLEANUP || major == IRP_MJ_CLOSE)) {
        /* A translator keeps its file open on the anchor (wkntrnt.c). */
        if (major == IRP_MJ_CREATE && !hostFileOpening(device, irp)) return complete(irp, STATUS_DELETE_PENDING);
        if (major == IRP_MJ_CLOSE) hostFileGone(device, irp);
        return complete(irp, STATUS_SUCCESS);
    }
    return complete(irp, STATUS_INVALID_DEVICE_REQUEST);
}

/* ------------------------------------------------------------ the host interface (record 0030, section 3.5) */

static unsigned long hostClaim(int instance, int hasNumber, unsigned number, int exact, const WKN_CLIENT *client, void **adapter)
{
    KIRQL old;
    int slot, i, index = -1;
    WKN_ADAPTER *a = NULL;
    INSTANCE *in;
    startOnce();
    *adapter = NULL;
    if (!instance || !client) return WKN_FAILURE;
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (instances[i].Id == instance) { index = i; break; }
    if (index < 0) for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (!instances[i].Id) { index = i; break; }
    if (index < 0) { KeReleaseSpinLock(&hostLock, old); return WKN_RESOURCES; }
    in = &instances[index];
    if (in->State == IN_RELEASING) { KeReleaseSpinLock(&hostLock, old); return WKN_FAILURE; }
    if (!in->Id) {
        ULONG g = in->Generation;        /* kept, so that an old handle of the slot never matches again */
        zero(in, sizeof(*in));
        in->Generation = g;
        in->Id = instance;
        in->State = IN_UNBOUND;
    }
    in->Client = *client;
    if (in->State == IN_BOUND) {
        /* Its adapter again, if it is the number asked for (WkNdisClaim). */
        a = WkNdisClaim(&claims, instance, hasNumber, number, exact) != WKN_NONE ? in->Adapter : NULL;
    } else if (in->State == IN_UNBOUND) {
        slot = WkNdisClaim(&claims, instance, hasNumber, number, exact);
        if (slot != WKN_NONE && (a = slotAdapter[slot]) != NULL && a->Admit) bindLocked(index, a);
        else a = NULL;
    }
    if (a) *adapter = handleOf(index, in->Generation);
    KeReleaseSpinLock(&hostLock, old);
    return a ? WKN_SUCCESS : WKN_ADAPTER_NOT_FOUND;
}

static unsigned long hostReleaseWithSendStatus(int instance)
{
    KIRQL old;
    int i, index = -1;
    INSTANCE *in;
    WKN_CANCEL_DRAIN drain;
    BOOLEAN waitCancel = FALSE;
    BOOLEAN canWait = KeGetCurrentIrql() == PASSIVE_LEVEL;
    drain.Notified = FALSE;
    zero(&drain.Item, sizeof(drain.Item));
    KeInitializeEvent(&drain.Done, NotificationEvent, FALSE);
    KeAcquireSpinLock(&hostLock, &old);
    for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (instances[i].Id == instance) { index = i; break; }
    if (index < 0) { KeReleaseSpinLock(&hostLock, old); return WKN_FAILURE; }
    in = &instances[index];
    if (in->Adapter) {
        WKN_OWNER owner;
        owner.Instance = index + 1;
        owner.Generation = in->Generation;
        KeAcquireSpinLockAtDpcLevel(&in->Adapter->Lock);
        waitCancel = markCancelsLocked(in->Adapter, &owner, NULL, NULL, TRUE) && canWait;
        if (waitCancel) {
            drain.Owner = owner;
            postLocked(in->Adapter, &drain.Item, WKN_W_CANCEL_DRAIN);
        }
        KeReleaseSpinLockFromDpcLevel(&in->Adapter->Lock);
    }
    ++in->Generation;                    /* no callback for what it gave comes now */
    if (in->Adapter && in->Adapter->Bound == index + 1) in->Adapter->Bound = 0;
    in->Adapter = NULL;
    in->PendingReturn = NULL;
    in->State = IN_RELEASING;
    WkNdisRelease(&claims, instance);
    KeReleaseSpinLock(&hostLock, old);
    /* The translator can retire its original packets as soon as Release
     * returns. Order that after the cancel calls, without waiting for the
     * miniport to return the host's copies. */
    if (waitCancel) KeWaitForSingleObject(&drain.Done, Executive, KernelMode, FALSE, NULL);
    for (;;) {
        LONG calls;
        KeAcquireSpinLock(&hostLock, &old);
        calls = in->Calls;
        if (!calls) {
            ULONG g = in->Generation;
            zero(in, sizeof(*in));
            in->Generation = g;          /* kept, so that an old handle of the slot never matches again */
        }
        KeReleaseSpinLock(&hostLock, old);
        if (!calls) return waitCancel && drain.Notified ? WKN_REQUEST_ABORTED : WKN_FAILURE;
        sleepMs(1);
    }
}

static void hostRelease(int instance)
{
    hostReleaseWithSendStatus(instance);
}

static unsigned long hostRequest(void *adapter, int set, unsigned long oid, void *buffer, unsigned long length,
    unsigned long *done, unsigned long *needed, void *cookie)
{
    WKN_OWNER owner;
    WKN_ADAPTER *a = admit(adapter, &owner);
    WKN_REQUEST *r;
    KIRQL old;
    BOOLEAN taken = FALSE;
    *done = *needed = 0;
    if (!a) return WKN_ADAPTER_REMOVED;
    /* A multicast list longer than an addressing reset can give back is
     * refused before the miniport sees it (question 250). */
    if (set && oid == OID_802_3_MULTICAST_LIST && length > WKN_MULTICAST_MAX * 6) {
        leaveCall(a);
        return WKN_MULTICAST_FULL;
    }
    r = newRequest(length);
    if (!r) { leaveCall(a); return WKN_RESOURCES; }
    r->Kind = WKN_RQ_TRANSLATOR;
    r->Set = set ? TRUE : FALSE;
    r->Oid = oid;
    r->Owner = owner;
    r->Cookie = cookie;
    r->UserBuffer = buffer;
    if (set && length) copy(r->Data, buffer, length);
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->Phase == WKN_PHASE_READY) {
        if (a->RequestTail) a->RequestTail->Next = r; else a->RequestHead = r;
        a->RequestTail = r;
        ++a->OpsOpen;
        wakeLocked(a);
        taken = TRUE;
    }
    KeReleaseSpinLock(&a->Lock, old);
    leaveCall(a);
    if (!taken) { freeRequest(r); return WKN_ADAPTER_REMOVED; }
    return WKN_PENDING;                  /* RequestDone always follows */
}

static unsigned long hostSendBound(void *adapter, const WKN_PIECE *pieces, unsigned count, void *cookie, void *binding)
{
    WKN_OWNER owner;
    WKN_ADAPTER *a = admit(adapter, &owner);
    WKN_SEND *s;
    ULONG length;
    KIRQL old;
    int taken;
    INSTANCE *in;
    if (!a) return WKN_ADAPTER_REMOVED;
    s = ExAllocatePoolWithTag(NonPagedPool, sizeof(*s), TAG);
    if (!s) { leaveCall(a); return WKN_RESOURCES; }
    zero(s, FIELD_OFFSET(WKN_SEND, Frame));
    length = WkNdisCopyFrame(s->Frame, WKN_FRAME_MAX, pieces, count);
    s->Cookie = cookie;
    s->Binding = binding;
    s->Owner = owner;
    s->Packet = newPacket(NULL, 0);
    s->Mdl = length ? IoAllocateMdl(s->Frame, length, FALSE, FALSE, NULL) : NULL;
    if (!s->Packet || !s->Mdl) { freeSend(s); leaveCall(a); return length ? WKN_RESOURCES : WKN_FAILURE; }
    MmBuildMdlForNonPagedPool(s->Mdl);
    s->Packet->Private.Head = s->Packet->Private.Tail = s->Mdl;
    s->Packet->Private.Count = 1;
    s->Packet->Private.PhysicalCount = NDIS_BUFFER_TO_SPAN_PAGES(s->Mdl);
    s->Packet->Private.TotalLength = length;
    /* The old protocols supply no cancel ID. A live host send record is
     * unique, including across two NT 3.1 opens on the same adapter. */
    if (cancelHandler(a)) NdisSetPacketCancelId(s->Packet, s);
    KeAcquireSpinLock(&hostLock, &old);
    in = &instances[owner.Instance - 1];
    KeAcquireSpinLockAtDpcLevel(&a->Lock);
    taken = in->State == IN_BOUND && in->Generation == owner.Generation &&
        in->Adapter == a && a->Phase == WKN_PHASE_READY && WkNdisSendPut(&a->Sends, &s->Node);
    if (taken) { ++a->OpsOpen; wakeLocked(a); }
    KeReleaseSpinLockFromDpcLevel(&a->Lock);
    KeReleaseSpinLock(&hostLock, old);
    leaveCall(a);
    if (!taken) { freeSend(s); return WKN_ADAPTER_REMOVED; }
    return WKN_PENDING;                  /* SendDone always follows */
}

static unsigned long hostSend(void *adapter, const WKN_PIECE *pieces, unsigned count, void *cookie)
{
    return hostSendBound(adapter, pieces, count, cookie, NULL);
}

static void cancelBindingSends(void *adapter, PVOID binding, PVOID id)
{
    WKN_OWNER owner;
    WKN_ADAPTER *a = admit(adapter, &owner);
    KIRQL old;
    if (!a) return;
    KeAcquireSpinLock(&a->Lock, &old);
    markCancelsLocked(a, &owner, binding, id, TRUE);
    KeReleaseSpinLock(&a->Lock, old);
    leaveCall(a);
}

static void hostCancelBinding(void *adapter, void *binding)
{
    if (binding) cancelBindingSends(adapter, binding, NULL);
}

/* A reset: one asked and not yet started takes every caller until it starts
 * (each told by ResetDone); one in the miniport answers
 * WKN_RESET_IN_PROGRESS, as NDIS does. */
static unsigned long hostReset(void *adapter)
{
    WKN_OWNER owner;
    WKN_ADAPTER *a = admit(adapter, &owner);
    WKN_RESET_WAITER *w;
    KIRQL old;
    unsigned long s = WKN_PENDING;
    if (!a) return WKN_ADAPTER_REMOVED;
    if (!a->Driver->Chars.ResetHandler) { leaveCall(a); return WKN_NOT_SUPPORTED; }
    w = ExAllocatePoolWithTag(NonPagedPool, sizeof(*w), TAG);
    if (!w) { leaveCall(a); return WKN_RESOURCES; }
    w->Owner = owner;
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->Phase != WKN_PHASE_READY) s = WKN_ADAPTER_REMOVED;
    else if (a->ResetState == WKN_RESET_RUNNING || a->ResetState == WKN_RESET_REPLAYING) s = WKN_RESET_IN_PROGRESS;
    else {
        w->Next = a->ResetWaiters;
        a->ResetWaiters = w;
        if (a->ResetState == WKN_RESET_IDLE) WKN_PCI_RESET_CAUSE(a, "translator");
        a->ResetState = WKN_RESET_WANTED;
        ++a->OpsOpen;
        wakeLocked(a);
        w = NULL;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (w) ExFreePool(w);
    leaveCall(a);
    return s;
}

static unsigned long hostFind(const unsigned char address[6], unsigned *number)
{
    KIRQL old;
    int slot;
    startOnce();
    KeAcquireSpinLock(&hostLock, &old);
    slot = WkNdisFindAddress(&claims, address, number);
    KeReleaseSpinLock(&hostLock, old);
    return slot != WKN_NONE ? WKN_SUCCESS : WKN_ADAPTER_NOT_FOUND;
}

static WKN_QUERY_CONTROLLER_IRQS queryControllerIrqs;

VOID NTAPI WkNdisSetIrqQuery(WKN_QUERY_CONTROLLER_IRQS query)
{
    queryControllerIrqs = query;
}

static void hostQueryIrqs(void *adapter, unsigned *connected)
{
    WKN_ADAPTER *a;
    *connected = 0;
    if (!queryControllerIrqs) return;
    a = admit(adapter, NULL);
    if (!a) return;
    queryControllerIrqs(a->Pdo, connected);
    leaveCall(a);
}

static const WKN_HOST_INTERFACE hostInterface = {
    sizeof(WKN_HOST_INTERFACE), hostClaim, hostRelease, hostRequest, hostSend, hostReset, hostFind,
    hostSendBound, hostCancelBinding, hostReleaseWithSendStatus, hostQueryIrqs
};

/* What the Windows 95 loader publishes in WINWDM's descriptor (record 0030,
 * section 3.5; vxd_loader.c, ndisLookup), exported by name. */
const WKN_ANCHOR WkNdisAnchor = { WKN_SIGNATURE, WKN_VERSION, &hostInterface };

/* ------------------------------------------------------------ the supplicant's door (record 0036, section 3.3) */

/* A request of the door's (wkndwpa.h): as a translator's, but owned by the
 * door, WKN_OWNER_DOOR and the session's generation, so that its completion
 * goes to WkNdisDoorRequestDone; queued behind the translators' in the
 * adapter's one request queue. The door's lock is held and the adapter is
 * one the door was told is ready and not withdrawn, so it is live. */
ULONG WkNdisDoorRequest(struct _WKN_ADAPTER *a, ULONG generation, BOOLEAN set, ULONG oid, const VOID *data,
    ULONG length, PVOID cookie)
{
    WKN_REQUEST *r = newRequest(length);
    KIRQL old;
    BOOLEAN taken = FALSE;
    if (!r) return WKN_RESOURCES;
    r->Kind = WKN_RQ_TRANSLATOR;
    r->Set = set;
    r->Oid = oid;
    r->Owner.Instance = WKN_OWNER_DOOR;
    r->Owner.Generation = generation;
    r->Cookie = cookie;
    if (set && length) copy(r->Data, data, length);
    KeAcquireSpinLock(&a->Lock, &old);
    if (a->Phase == WKN_PHASE_READY && a->Admit) {
        if (a->RequestTail) a->RequestTail->Next = r; else a->RequestHead = r;
        a->RequestTail = r;
        ++a->OpsOpen;
        if (!generation) DbgPrint("wkndis: probe %08lx queued\n", oid);
        wakeLocked(a);
        taken = TRUE;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (!taken) { freeRequest(r); return WKN_ADAPTER_REMOVED; }
    return WKN_PENDING;
}

/* A frame of the door's: as a translator's send, owned by the door. */
ULONG WkNdisDoorSend(struct _WKN_ADAPTER *a, ULONG generation, const UCHAR *frame, ULONG length, PVOID cookie)
{
    WKN_PIECE piece;
    WKN_SEND *s;
    KIRQL old;
    int taken;
    if (!length || length > WKN_FRAME_MAX) return WKN_FAILURE;
    s = ExAllocatePoolWithTag(NonPagedPool, sizeof(*s), TAG);
    if (!s) return WKN_RESOURCES;
    zero(s, FIELD_OFFSET(WKN_SEND, Frame));
    piece.Data = frame;
    piece.Length = length;
    WkNdisCopyFrame(s->Frame, WKN_FRAME_MAX, &piece, 1);
    s->Cookie = cookie;
    s->Owner.Instance = WKN_OWNER_DOOR;
    s->Owner.Generation = generation;
    s->Packet = newPacket(NULL, 0);
    s->Mdl = IoAllocateMdl(s->Frame, length, FALSE, FALSE, NULL);
    if (!s->Packet || !s->Mdl) { freeSend(s); return WKN_RESOURCES; }
    MmBuildMdlForNonPagedPool(s->Mdl);
    s->Packet->Private.Head = s->Packet->Private.Tail = s->Mdl;
    s->Packet->Private.Count = 1;
    s->Packet->Private.PhysicalCount = NDIS_BUFFER_TO_SPAN_PAGES(s->Mdl);
    s->Packet->Private.TotalLength = length;
    KeAcquireSpinLock(&a->Lock, &old);
    taken = a->Phase == WKN_PHASE_READY && a->Admit && WkNdisSendPut(&a->Sends, &s->Node);
    if (taken) { ++a->OpsOpen; wakeLocked(a); }
    KeReleaseSpinLock(&a->Lock, old);
    if (!taken) { freeSend(s); return WKN_ADAPTER_REMOVED; }
    return WKN_PENDING;
}

/* The door's queued requests of a session, taken out of the adapter's queue
 * before the miniport sees them: at a new epoch, so that its old sets fail at
 * once (question 491), and at the session's end. Their cookies, up to max, in
 * cookies; the host's records freed. The door's lock is held, as for
 * WkNdisDoorRequest. */
ULONG WkNdisDoorPurge(struct _WKN_ADAPTER *a, ULONG generation, PVOID *cookies, ULONG max)
{
    WKN_REQUEST **p, *r, *taken = NULL;
    ULONG n = 0;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    a->RequestTail = NULL;
    for (p = &a->RequestHead; *p; ) {
        r = *p;
        if (n < max && r->Kind == WKN_RQ_TRANSLATOR && r->Owner.Instance == WKN_OWNER_DOOR &&
            r->Owner.Generation == generation) {
            *p = r->Next;
            r->Next = taken;
            taken = r;
            cookies[n++] = r->Cookie;
            --a->OpsOpen;
        } else {
            a->RequestTail = r;
            p = &r->Next;
        }
    }
    KeReleaseSpinLock(&a->Lock, old);
    while (taken) {
        r = taken->Next;
        freeRequest(taken);
        taken = r;
    }
    return n;
}

/* The host's adapter is always admitted for a new session: the host takes
 * calls through its own resets (wkndwpa.h). */
ULONG WkNdisDoorAdmission(struct _WKN_ADAPTER *a)
{
    (void)a;
    return WKN_WPA_LIVE;
}

/* Record 0043, section 3.1: conversions use the caller's storage and the
 * same backend character set as NdisInitializeString. */
WKN_STATUS NDISAPI NdisAnsiStringToUnicodeString(PUNICODE_STRING d, PANSI_STRING s)
{ return (WKN_STATUS)RtlAnsiStringToUnicodeString(d, s, FALSE); }
/* Record 0043, section 3.1: no allocation is requested of the backend. */
WKN_STATUS NDISAPI NdisUnicodeStringToAnsiString(PANSI_STRING d, PUNICODE_STRING s)
{ return (WKN_STATUS)RtlUnicodeStringToAnsiString(d, s, FALSE); }
/* Record 0043, section 3.1: uppercase by the backend's character set. */
WKN_STATUS NDISAPI NdisUpcaseUnicodeString(PUNICODE_STRING d, PUNICODE_STRING s)
{ return (WKN_STATUS)RtlUpcaseUnicodeString(d, s, FALSE); }
/* Record 0043, section 3.1: the input remains owned by the caller. */
VOID NDISAPI NdisInitAnsiString(PANSI_STRING d, PCSZ s) { RtlInitAnsiString(d, s); }
static UCHAR upperAnsi(UCHAR c) { return c >= 'a' && c <= 'z' ? (UCHAR)(c - 'a' + 'A') : c; }
/* Record 0043, section 3.1: counted byte comparison, with ASCII folding. */
LONG NDISAPI NdisCompareAnsiString(PANSI_STRING a, PANSI_STRING b, BOOLEAN insensitive)
{
    UINT i, n = a->Length < b->Length ? a->Length : b->Length;
    LONG result = (LONG)a->Length - b->Length;
    /* No lock: the strings are the caller's, and may be paged. */
    for (i = 0; i < n; ++i) {
        UCHAR x = (UCHAR)a->Buffer[i], y = (UCHAR)b->Buffer[i];
        if (insensitive) { x = upperAnsi(x); y = upperAnsi(y); }
        if (x != y) { result = (LONG)x - y; break; }
    }
    return result;
}
/* Record 0043, section 3.1: preserve the backend's Unicode comparison. */
LONG NDISAPI NdisCompareUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{ return RtlCompareUnicodeString(a, b, insensitive); }
/* Record 0043, section 3.1: NDIS_STRING is Unicode in the driver image. */
BOOLEAN NDISAPI NdisEqualString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{ return RtlEqualUnicodeString(a, b, insensitive); }

/* Record 0043, section 3.1: the executive list forms are safe at interrupt
 * level too; avoid the DDK's Exf aliases, absent on early NT. */
#ifdef ExInterlockedInsertTailList
#undef ExInterlockedInsertTailList
NTKERNELAPI PLIST_ENTRY NTAPI ExInterlockedInsertTailList(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK);
#endif
#ifdef ExInterlockedRemoveHeadList
#undef ExInterlockedRemoveHeadList
NTKERNELAPI PLIST_ENTRY NTAPI ExInterlockedRemoveHeadList(PLIST_ENTRY, PKSPIN_LOCK);
#endif
PLIST_ENTRY NDISAPI NdisInterlockedInsertTailList(PLIST_ENTRY h, PLIST_ENTRY e, WKN_SPIN_LOCK *l)
{ return ExInterlockedInsertTailList(h, e, (PKSPIN_LOCK)&l->SpinLock); }
/* Record 0043, section 3.1: the former head, or NULL for an empty list. */
PLIST_ENTRY NDISAPI NdisInterlockedRemoveHeadList(PLIST_ENTRY h, WKN_SPIN_LOCK *l)
{ return ExInterlockedRemoveHeadList(h, (PKSPIN_LOCK)&l->SpinLock); }
typedef struct WKN_SINGLE { struct WKN_SINGLE *Next; } WKN_SINGLE;
/* Record 0043, section 3.1: the single list belongs to the caller's lock. */
/* Executive-style locking: mask local interrupts before acquiring the
 * shared lock so an ISR cannot interrupt its own holder and spin on it.
 * Restore the caller's flags, including an already cleared interrupt flag. */
static ULONG saveInterrupts(VOID)
{
#ifdef _MSC_VER
    ULONG flags;
    __asm { pushfd }
    __asm { pop eax }
    __asm { mov flags, eax }
    __asm { cli }
    return flags;
#else
    return WknTestSaveFlags();
#endif
}
static VOID restoreInterrupts(ULONG flags)
{
#ifdef _MSC_VER
    __asm { push flags }
    __asm { popfd }
#else
    WknTestRestoreFlags(flags);
#endif
}

/* The DDK's KeAcquireSpinLockAtDpcLevel requires at least DISPATCH_LEVEL
 * even with interrupts masked. Raise before saving flags; a caller above
 * DISPATCH_LEVEL must keep its level. */
WKN_SINGLE *NDISAPI NdisInterlockedPopEntryList(WKN_SINGLE *h, WKN_SPIN_LOCK *l)
{
    WKN_SINGLE *e;
    KIRQL old = KeGetCurrentIrql();
    ULONG flags;
    if (old < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &old);
    flags = saveInterrupts();
    KeAcquireSpinLockAtDpcLevel((PKSPIN_LOCK)&l->SpinLock);
    e = h->Next; if (e) h->Next = e->Next;
    KeReleaseSpinLockFromDpcLevel((PKSPIN_LOCK)&l->SpinLock);
    restoreInterrupts(flags);
    if (old < DISPATCH_LEVEL) KeLowerIrql(old);
    return e;
}
/* Record 0043, section 3.1: return the former first entry. */
WKN_SINGLE *NDISAPI NdisInterlockedPushEntryList(WKN_SINGLE *h, WKN_SINGLE *e, WKN_SPIN_LOCK *l)
{
    WKN_SINGLE *prev;
    KIRQL old = KeGetCurrentIrql();
    ULONG flags;
    if (old < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &old);
    flags = saveInterrupts();
    KeAcquireSpinLockAtDpcLevel((PKSPIN_LOCK)&l->SpinLock);
    prev = h->Next; e->Next = prev; h->Next = e;
    KeReleaseSpinLockFromDpcLevel((PKSPIN_LOCK)&l->SpinLock);
    restoreInterrupts(flags);
    if (old < DISPATCH_LEVEL) KeLowerIrql(old);
    return prev;
}
/* The executive additions preserve the caller's IRQL and mask interrupts. */
VOID NDISAPI NdisInterlockedAddUlong(PULONG a, ULONG v, WKN_SPIN_LOCK *l)
{ (void)ExInterlockedAddUlong(a, v, (PKSPIN_LOCK)&l->SpinLock); }
/* The library spells this export Interger; the DDK prototype spells it
 * Integer. Record 0043, section 3.0 preserves the library's name and @16. */
LARGE_INTEGER NDISAPI NdisInterlockedAddLargeInterger(PLARGE_INTEGER a, LARGE_INTEGER v, PKSPIN_LOCK l)
{
    return ExInterlockedAddLargeInteger(a, v, l);
}
/* Record 0043, section 3.1: the DDK reserves a 16-byte prefix followed by
 * per-processor counters. Keep shared ownership in that prefix so this
 * implementation needs no backend-specific processor-number service. */
typedef struct { KSPIN_LOCK Lock; UINT Readers; BOOLEAN Writer; } WKN_RW_LOCK;
typedef struct { USHORT State; KIRQL OldIrql; } WKN_LOCK_STATE;
VOID NDISAPI NdisInitializeReadWriteLock(WKN_RW_LOCK *l)
{ KeInitializeSpinLock(&l->Lock); l->Readers = 0; l->Writer = FALSE; }
/* Record 0043, section 3.1: readers may nest and overlap; a writer waits
 * for all readers. Never spin with the lock held against their release. */
VOID NDISAPI NdisAcquireReadWriteLock(WKN_RW_LOCK *l, BOOLEAN write, WKN_LOCK_STATE *s)
{
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&l->Lock, &old);
        if (!l->Writer && (!write || !l->Readers)) break;
        KeReleaseSpinLock(&l->Lock, old);
    }
    s->OldIrql = old; s->State = write ? 1 : 0;
    if (write) l->Writer = TRUE; else ++l->Readers;
    KeReleaseSpinLockFromDpcLevel(&l->Lock);
}
/* Record 0043, section 3.1: each acquisition restores its own saved IRQL. */
VOID NDISAPI NdisReleaseReadWriteLock(WKN_RW_LOCK *l, WKN_LOCK_STATE *s)
{
    KeAcquireSpinLockAtDpcLevel(&l->Lock);
    if (s->State) l->Writer = FALSE; else --l->Readers;
    KeReleaseSpinLock(&l->Lock, s->OldIrql);
}

/* Record 0119: use the same caller-owned NDIS 5 lock at DISPATCH_LEVEL. */
VOID NDISAPI NdisDprAcquireReadWriteLock(WKN_RW_LOCK *lock, BOOLEAN write, WKN_LOCK_STATE *state)
{
    NdisAcquireReadWriteLock(lock, write, state);
}

VOID NDISAPI NdisDprReleaseReadWriteLock(WKN_RW_LOCK *lock, WKN_LOCK_STATE *state)
{
    NdisReleaseReadWriteLock(lock, state);
}

typedef struct BLOCK_POOL { WK51_BLOCK_POOL Pure; KSPIN_LOCK Lock; struct BLOCK_POOL *Next; } BLOCK_POOL;
static BLOCK_POOL *blockPools;
static ULONG blockPoolSerial;
/* Record 0043, section 3.1: only valid in-block links are accepted. */
PVOID NDISAPI NdisCreateBlockPool(USHORT size, USHORT offset, ULONG tag, PVOID init)
{
    BLOCK_POOL *p;
    KIRQL old;
    if (!Wk51PoolValid(size, offset)) return NULL;
    p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), tag);
    if (!p) return NULL;
    KeInitializeSpinLock(&p->Lock);
    /* The serial tells a late block of a destroyed pool from a block of a new
     * pool made at the same address (record 0043, section 3.1). */
    KeAcquireSpinLock(&hostLock, &old);
    Wk51PoolInit(&p->Pure, size, offset, tag, init, ++blockPoolSerial);
    p->Next = blockPools; blockPools = p;
    KeReleaseSpinLock(&hostLock, old);
    return p;
}
/* Record 0043, section 3.1: initialize new blocks only, outside the lock. */
PUCHAR NDISAPI NdisAllocateFromBlockPool(PVOID handle)
{
    BLOCK_POOL *p = handle;
    PUCHAR b;
    PVOID allocation;
    KIRQL old;
    if (!p) return NULL;
    KeAcquireSpinLock(&p->Lock, &old); b = Wk51PoolTake(&p->Pure); KeReleaseSpinLock(&p->Lock, old);
    if (b) return b;
    allocation = ExAllocatePoolWithTag(NonPagedPool, Wk51BlockBytes(&p->Pure), p->Pure.Tag);
    if (!allocation) return NULL;
    KeAcquireSpinLock(&p->Lock, &old); b = Wk51PoolAdopt(&p->Pure, allocation); KeReleaseSpinLock(&p->Lock, old);
    if (p->Pure.Init) ((VOID (NDISAPI *)(PUCHAR, SIZE_T))p->Pure.Init)(b, p->Pure.BlockSize);
    return b;
}
/* Record 0043, section 3.1: the allocation's header supplies its owner. */
VOID NDISAPI NdisFreeToBlockPool(PUCHAR b)
{
    BLOCK_POOL *p = (BLOCK_POOL *)Wk51BlockPool(b), *livePool;
    KIRQL old;
    /* A late block is the miniport's fault. Compare its owner by address
     * before dereferencing it, so no freed pool is read (record 0043). */
    KeAcquireSpinLock(&hostLock, &old);
    for (livePool = blockPools; livePool && livePool != p; livePool = livePool->Next) ;
    if (livePool && livePool->Pure.Serial == Wk51BlockSerial(b)) {
        KeAcquireSpinLockAtDpcLevel(&p->Lock); Wk51PoolPut(&p->Pure, b); KeReleaseSpinLockFromDpcLevel(&p->Lock);
    }
    KeReleaseSpinLock(&hostLock, old);
}
/* Record 0043, section 3.1: destroy only the blocks accounted on the list;
 * callers must have returned all blocks before destroying their pool. */
VOID NDISAPI NdisDestroyBlockPool(PVOID handle)
{
    BLOCK_POOL *p = handle, **at;
    PUCHAR b;
    KIRQL old;
    if (!p) return;
    KeAcquireSpinLock(&hostLock, &old);
    for (at = &blockPools; *at && *at != p; at = &(*at)->Next) ;
    if (!*at) { KeReleaseSpinLock(&hostLock, old); return; }
    *at = p->Next;
    KeReleaseSpinLock(&hostLock, old);
    while ((b = Wk51PoolDrain(&p->Pure)) != NULL) ExFreePool(Wk51BlockAllocation(b));
    ExFreePool(p);
}
static LONG cancelCounter;
/* Record 0043, section 3.1: one byte, never zero, from an interlocked add. */
UCHAR NDISAPI NdisGeneratePartialCancelId(void)
{ return Wk51PartialCancelId((ULONG)atomicAdd(&cancelCounter, 1) - 1); }
static PVOID *packetExtension(WKN_PACKET *p)
{ return (PVOID *)((PUCHAR)p + p->Private.NdisPacketOobOffset + sizeof(WKN_PACKET_OOB)); }
/* Record 0043, section 3.1: slot 8 belongs to PacketCancelId. */
VOID NDISAPI NdisSetPacketCancelId(WKN_PACKET *p, PVOID id) { packetExtension(p)[WK51_PACKET_CANCEL_ID_SLOT] = id; }
/* Record 0043, section 3.1: leave the other nine extension slots alone. */
PVOID NDISAPI NdisGetPacketCancelId(WKN_PACKET *p) { return packetExtension(p)[WK51_PACKET_CANCEL_ID_SLOT]; }
/* Record 0043, section 3.1: XP's copy of a packet's send metadata to the
 * packet that carries it on (XP DDK ndis.h, NDIS_PER_PACKET_INFO): the
 * checksum (0), IPsec (1), large send (2), classification handle (3) and
 * 802.1p priority (6) slots. The scatter-gather list, the original packet
 * and the cancel id stay with their packet, as on XP and Me. Every packet
 * here is the host's (newPacket), so each carries the extension. */
VOID NDISAPI NdisIMCopySendPerPacketInfo(WKN_PACKET *d, WKN_PACKET *s)
{
    static const UCHAR slots[] = { 0, 1, 2, 3, 6 };
    PVOID *to, *from;
    UINT i;
    if (!d || !s || d == s) return;
    to = packetExtension(d);
    from = packetExtension(s);
    for (i = 0; i < sizeof(slots); ++i) to[slots[i]] = from[slots[i]];
}
/* Only the live translator claim identifies a binding in this host.
 * Native protocol handles belong to their system's NDIS. The export
 * selects an assigned ID. The internal close path uses the wildcard. */
VOID NDISAPI NdisCancelSendPackets(PVOID binding, PVOID id)
{
    if (id) cancelBindingSends(binding, NULL, id);
}
/* Record 0043, section 3.1: exactly the size allocated by the pools. */
UINT NDISAPI NdisPacketSize(UINT reserved) { USHORT at; return (UINT)packetBytes(reserved, &at); }
/* Record 0043, section 3.1: pool ownership is already in the private part. */
PVOID NDISAPI NdisGetPoolFromPacket(WKN_PACKET *p) { return p->Private.Pool; }
/* Record 0043, section 3.1: XP's logging arguments are unused. */
VOID NDISAPI NdisSetPacketStatus(WKN_PACKET *p, WKN_STATUS s, PVOID h, ULONG code)
{ (void)h; (void)code; ((WKN_PACKET_OOB *)((PUCHAR)p + p->Private.NdisPacketOobOffset))->Status = s; }
/* Record 0043, section 3.1: all allocation forms share pool accounting. */
VOID NDISAPI NdisDprAllocatePacket(WKN_STATUS *s, WKN_PACKET **p, PVOID pool) { NdisAllocatePacket(s, p, pool); }
/* Record 0043, section 3.1: stronger locking is harmless to this form. */
VOID NDISAPI NdisDprAllocatePacketNonInterlocked(WKN_STATUS *s, WKN_PACKET **p, PVOID pool) { NdisAllocatePacket(s, p, pool); }
/* Record 0043, section 3.1: the same pool owns every allocation form. */
VOID NDISAPI NdisDprFreePacket(WKN_PACKET *p) { NdisFreePacket(p); }
/* Record 0043, section 3.1: free through the owning pool. */
VOID NDISAPI NdisDprFreePacketNonInterlocked(WKN_PACKET *p) { NdisFreePacket(p); }
/* Record 0043, section 3.1: usage is the number currently out. */
UINT NDISAPI NdisPacketPoolUsage(PVOID pool)
{ UINT n; KIRQL old; KeAcquireSpinLock(&hostLock, &old); n = ((PACKET_POOL *)pool)->Used; KeReleaseSpinLock(&hostLock, old); return n; }
/* Record 0043, section 3.1: protocol id is the low nibble of packet flags
 * (Windows 2000 DDK ndis.h, NDIS_GET_PACKET_PROTOCOL_TYPE). */
VOID NDISAPI NdisSetPacketPoolProtocolId(PVOID pool, UINT id)
{ KIRQL old; KeAcquireSpinLock(&hostLock, &old); ((PACKET_POOL *)pool)->ProtocolId = id & 15; KeReleaseSpinLock(&hostLock, old); }
/* Record 0043, section 3.1: the buffer is the host's MDL. */
ULONG NDISAPI NdisBufferLength(PMDL b) { return MmGetMdlByteCount(b); }
/* Record 0043, section 3.1: the DDK form maps to a system address,
 * as NdisQueryBuffer does, rather than returning the original address. */
PVOID NDISAPI NdisBufferVirtualAddress(PMDL b) { return mdlAddress(b); }
/* Record 0043, section 3.1: a subrange has an independent descriptor. */
VOID NDISAPI NdisCopyBuffer(WKN_STATUS *s, PMDL *out, PVOID pool, PVOID descriptor, UINT offset, UINT length)
{
    PMDL b = descriptor;
    PVOID address;
    if (offset > MmGetMdlByteCount(b) || length > MmGetMdlByteCount(b) - offset) { *out = NULL; *s = WKN_FAILURE; return; }
    address = mdlAddress(b);
    if (!address) { *out = NULL; *s = WKN_RESOURCES; return; }
    NdisAllocateBuffer(s, out, pool, (PUCHAR)address + offset, length);
}
/* Record 0043, section 3.1: failed mapping changes no chain lengths. */
VOID NDISAPI NdisGetFirstBufferFromPacketSafe(WKN_PACKET *p, PMDL *first, PVOID *va, PUINT length, PUINT total, UINT priority)
{
    PMDL b = p->Private.Head, m;
    *first = b; *va = NULL; *length = *total = 0;
    if (!b) return;
    NdisQueryBufferSafe(b, va, length, priority);
    for (m = b; m; m = m->Next) *total += (UINT)MmGetMdlByteCount(m);
}
/* Record 0043, section 3.1: the 5.0 form uses its original mapping. */
VOID NDISAPI NdisGetFirstBufferFromPacket(WKN_PACKET *p, PMDL *first, PVOID *va, PUINT length, PUINT total)
{
    PMDL m;
    *first = p->Private.Head; *va = NULL; *length = *total = 0;
    if (!*first) return;
    NdisQueryBuffer(*first, va, length);
    for (m = *first; m; m = m->Next) *total += (UINT)MmGetMdlByteCount(m);
}
static void copyPackets(WKN_PACKET *d, UINT doff, UINT bytes, WKN_PACKET *s, UINT soff, PUINT done)
{
    PMDL dm = d->Private.Head, sm = s->Private.Head;
    *done = 0;
    while (dm && doff >= MmGetMdlByteCount(dm)) { doff -= (UINT)MmGetMdlByteCount(dm); dm = dm->Next; }
    while (sm && soff >= MmGetMdlByteCount(sm)) { soff -= (UINT)MmGetMdlByteCount(sm); sm = sm->Next; }
    while (dm && sm && bytes) {
        PVOID dv, sv;
        UINT dl, sl, n;
        NdisQueryBuffer(dm, &dv, &dl);
        NdisQueryBuffer(sm, &sv, &sl);
        if (!dv || !sv) break;
        dl -= doff; sl -= soff; n = dl < sl ? dl : sl; if (n > bytes) n = bytes;
        copy((PUCHAR)dv + doff, (PUCHAR)sv + soff, n);
        *done += n; bytes -= n; doff += n; soff += n;
        if (doff == MmGetMdlByteCount(dm)) { dm = dm->Next; doff = 0; }
        if (soff == MmGetMdlByteCount(sm)) { sm = sm->Next; soff = 0; }
    }
}
static void *nextMdl(void *buffer) { return ((PMDL)buffer)->Next; }

/* Record 0043, section 3.1: stop at the first failed mapping. */
VOID NDISAPI NdisCopyFromPacketToPacketSafe(WKN_PACKET *d, UINT doff, UINT n, WKN_PACKET *s, UINT soff, PUINT done, UINT priority)
{
    WkNdisCopyPacketSafe(d->Private.Head, doff, n, s->Private.Head, soff, done, priority,
                        NdisQueryBufferSafe, nextMdl);
}
/* Record 0043, section 3.1: the 5.0 form uses ordinary mapping. */
VOID NDISAPI NdisCopyFromPacketToPacket(WKN_PACKET *d, UINT doff, UINT n, WKN_PACKET *s, UINT soff, PUINT done)
{ copyPackets(d, doff, n, s, soff, done); }
/* Ordinary timers use the DPC's deferred context. The miniport DPC
 * captures its context when it admits a firing to the adapter loop. */
VOID NDISAPI NdisSetTimerEx(WKN_NDIS_TIMER *t, UINT ms, PVOID context)
{
    if (((PKDPC)&t->Dpc)->DeferredRoutine == miniportTimerDpc) {
        WKN_MINIPORT_TIMER *m = (WKN_MINIPORT_TIMER *)t;
        WKN_ADAPTER *a = enterMiniport(m->Miniport);
        KIRQL old;
        if (!a) { m->MiniportTimerContext = context; setTimerState(m, TIMER_ARMED); armTimer(m, ms); return; }
        KeAcquireSpinLock(&a->Lock, &old);
        m->MiniportTimerContext = context; setTimerState(m, TIMER_ARMED); armTimer(m, ms);
        KeReleaseSpinLock(&a->Lock, old); exitMiniport(a);
    } else {
        ((PKDPC)&t->Dpc)->DeferredContext = context; NdisSetTimer(t, ms);
    }
}
/* Record 0043, section 3.1: backend fallback alignment, not a CPU reading. */
ULONG NDISAPI NdisGetSharedDataAlignment(void) { return KeGetRecommendedSharedDataAlignment(); }
/* Record 0043, section 3.1: the same span rule as the exported macro. */
VOID NDISAPI NdisGetBufferPhysicalArraySize(PMDL b, PUINT n) { *n = (UINT)NDIS_BUFFER_TO_SPAN_PAGES(b); }
/* Record 0043, section 3.1: no backend measures per-CPU idle time. */
VOID NDISAPI NdisGetCurrentProcessorCounts(PULONG idle, PULONG kernel, PULONG index)
{ LARGE_INTEGER t; KeQueryTickCount(&t); *idle = *kernel = t.u.LowPart; *index = 0; }
/* Record 0043, section 3.1: a fallback, not measured utilization. */
VOID NDISAPI NdisGetCurrentProcessorCpuUsage(PULONG usage) { *usage = 0; }
/* Record 0043, section 3.1: there is no packet stack or upper protocol. */
PVOID NDISAPI NdisIMGetCurrentPacketStack(WKN_PACKET *p, PBOOLEAN remaining)
{ (void)p; *remaining = FALSE; return NULL; }
/* Record 0043, section 3.1: no upper protocol needs notification. */
WKN_STATUS NDISAPI NdisIMNotifyPnPEvent(PVOID h, PVOID event) { (void)h; (void)event; return WKN_SUCCESS; }
/* Record 0043, section 3.1: no binding handle can be queried. */
WKN_STATUS NDISAPI NdisQueryPendingIOCount(PVOID h, PULONG n) { (void)h; *n = 0; return WKN_FAILURE; }
static PVOID tdiRegister, tdiPnp;
/* Record 0043, section 3.1: retain callbacks; this host loads no transport. */
VOID NDISAPI NdisRegisterTdiCallBack(PVOID r, PVOID p)
{ KIRQL old; KeAcquireSpinLock(&hostLock, &old); tdiRegister = r; tdiPnp = p; KeReleaseSpinLock(&hostLock, old); }
/* Record 0043, section 3.1: clear both callbacks. */
VOID NDISAPI NdisDeregisterTdiCallBack(void) { NdisRegisterTdiCallBack(NULL, NULL); }
/* Record 0043, section 3.1: no load-balancing sets exist. */
WKN_STATUS NDISAPI NdisMPromoteMiniport(PVOID h) { (void)h; return WKN_NOT_SUPPORTED; }
/* Record 0043, section 3.1: no primary/secondary relationship exists. */
WKN_STATUS NDISAPI NdisMSetMiniportSecondary(PVOID h, PVOID primary) { (void)h; (void)primary; return WKN_NOT_SUPPORTED; }
/* Record 0043, section 3.1: function and macro completions use the same
 * block fields; admission validates the handle before reading them. */
VOID NDISAPI NdisMQueryInformationComplete(PVOID h, WKN_STATUS s)
{ WKN_ADAPTER *a = enterMiniport(h); if (!a) return; ((VOID (NDISAPI *)(PVOID, WKN_STATUS))a->Block.QueryCompleteHandler)(h, s); exitMiniport(a); }
/* Record 0043, section 3.1: the set handler is independently replaceable. */
VOID NDISAPI NdisMSetInformationComplete(PVOID h, WKN_STATUS s)
{ WKN_ADAPTER *a = enterMiniport(h); if (!a) return; ((VOID (NDISAPI *)(PVOID, WKN_STATUS))a->Block.SetCompleteHandler)(h, s); exitMiniport(a); }
/* Record 0043, section 3.1: transfer completions keep the indication rules. */
VOID NDISAPI NdisMTransferDataComplete(PVOID h, WKN_PACKET *p, WKN_STATUS s, UINT n)
{ WKN_ADAPTER *a = enterMiniport(h); if (!a) return; ((VOID (NDISAPI *)(PVOID, WKN_PACKET *, WKN_STATUS, UINT))a->Block.TDCompleteHandler)(h, p, s, n); exitMiniport(a); }

/* Record 0043, section 3.1: the returned storage follows NdisFreeMemory
 * ownership. */
WKN_STATUS NDISAPI NdisMQueryAdapterInstanceName(PUNICODE_STRING name, PVOID h)
{
    WKN_ADAPTER *a = enterMiniport(h);
    WCHAR text[40], digits[10];
    const char prefix[] = "WKNDIS adapter ";
    UINT i, n = 0, count = 0, number;
    KIRQL old;
    name->Buffer = NULL; name->Length = name->MaximumLength = 0;
    if (!a) return WKN_FAILURE;
    KeAcquireSpinLock(&hostLock, &old);
    /* The adapter's index among the live adapters, which it holds from its
     * AddDevice, so that a miniport asking from its initialize is answered
     * (record 0043, section 3.1). */
    for (number = 0; number < WKN_LIVE_MAX && live[number] != a; ++number) ;
    KeReleaseSpinLock(&hostLock, old);
    if (number == WKN_LIVE_MAX) { exitMiniport(a); return WKN_FAILURE; }
    exitMiniport(a);
    for (i = 0; prefix[i]; ++i) text[n++] = (WCHAR)prefix[i];
    do { digits[count++] = (WCHAR)('0' + number % 10); number /= 10; } while (number);
    while (count) text[n++] = digits[--count];
    text[n] = 0;
    name->Buffer = ExAllocatePoolWithTag(NonPagedPool, (n + 1) * sizeof(WCHAR), TAG);
    if (!name->Buffer) return WKN_RESOURCES;
    name->Length = (USHORT)(n * sizeof(WCHAR)); name->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
    copy(name->Buffer, text, name->MaximumLength);
    return WKN_SUCCESS;
}
/* Record 0043, section 3.1: the configuration owns the enumerated name
 * until NdisCloseConfiguration, just as it owns a read string parameter. */
VOID NDISAPI NdisOpenConfigurationKeyByIndex(WKN_STATUS *status, PVOID handle, ULONG index, PUNICODE_STRING name, PVOID *out)
{
    CONFIG *c = handle;
    PKEY_BASIC_INFORMATION info;
    ULONG bytes = 0;
    NTSTATUS s;
    PARAM *p;
    *out = NULL; *status = WKN_FAILURE;
    name->Buffer = NULL; name->Length = name->MaximumLength = 0;
    s = ZwEnumerateKey(c->Key, index, KeyBasicInformation, NULL, 0, &bytes);
    if (s != STATUS_BUFFER_TOO_SMALL && s != STATUS_BUFFER_OVERFLOW) return;
    info = ExAllocatePoolWithTag(NonPagedPool, bytes, TAG);
    if (!info) { *status = WKN_RESOURCES; return; }
    s = ZwEnumerateKey(c->Key, index, KeyBasicInformation, info, bytes, &bytes);
    if (!NT_SUCCESS(s) || info->NameLength > 0xFFFC) { ExFreePool(info); return; }
    p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p) + info->NameLength + sizeof(WCHAR), TAG);
    if (!p) { ExFreePool(info); *status = WKN_RESOURCES; return; }
    zero(p, sizeof(*p));
    p->Data.String.Buffer = p->Text; p->Data.String.Length = (USHORT)info->NameLength;
    p->Data.String.MaximumLength = (USHORT)(info->NameLength + sizeof(WCHAR));
    copy(p->Text, info->Name, info->NameLength); p->Text[info->NameLength / sizeof(WCHAR)] = 0;
    ExFreePool(info);
    NdisOpenConfigurationKeyByName(status, handle, &p->Data.String, out);
    if (*status != WKN_SUCCESS) { ExFreePool(p); return; }
    p->Next = c->Params; c->Params = p; *name = p->Data.String;
}

typedef struct { KSPIN_LOCK Lock; UINT Size, Used, First; UCHAR Data[1]; } MINI_LOG;
/* Record 0043, section 3.1: a bounded nonpaged log owned by the miniport. */
WKN_STATUS NDISAPI NdisMCreateLog(PVOID h, UINT size, PVOID *out)
{
    MINI_LOG *l;
    (void)h; *out = NULL;
    if (size > 0x7FFFFFFFu - sizeof(*l)) return WKN_RESOURCES;
    l = ExAllocatePoolWithTag(NonPagedPool, sizeof(*l) + size, TAG);
    if (!l) return WKN_RESOURCES;
    KeInitializeSpinLock(&l->Lock); l->Size = size; l->Used = l->First = 0; *out = l;
    return WKN_SUCCESS;
}
/* Record 0043, section 3.1: a bounded byte stream; only a write larger
 * than the entire log overflows (Microsoft Learn, NdisMWriteLogData,
 * nf-ndis-ndismwritelogdata). New bytes displace the oldest retained ones. */
WKN_STATUS NDISAPI NdisMWriteLogData(PVOID handle, PVOID data, UINT size)
{
    MINI_LOG *l = handle;
    KIRQL old;
    UINT i;
    KeAcquireSpinLock(&l->Lock, &old);
    if (size > l->Size) { KeReleaseSpinLock(&l->Lock, old); return 0x80000005UL; }
    for (i = 0; i < size; ++i) {
        if (l->Used == l->Size) { l->First = (l->First + 1) % l->Size; --l->Used; }
        l->Data[(l->First + l->Used) % l->Size] = ((PUCHAR)data)[i]; ++l->Used;
    }
    KeReleaseSpinLock(&l->Lock, old); return WKN_SUCCESS;
}
/* Record 0043, section 3.1: flush to the host log, as error entries do;
 * hexadecimal bytes preserve binary data rather than treating it as text. */
VOID NDISAPI NdisMFlushLog(PVOID handle)
{
    MINI_LOG *l = handle;
    KIRQL old;
    /* Taken out 16 bytes at a time under the lock and printed after it, so
     * that no DbgPrint runs with the log's lock held. */
    for (;;) {
        UCHAR line[16];
        UINT i, n;
        KeAcquireSpinLock(&l->Lock, &old);
        n = l->Used < 16 ? l->Used : 16;
        for (i = 0; i < n; ++i) line[i] = l->Data[(l->First + i) % l->Size];
        l->First = n ? (l->First + n) % l->Size : 0;
        l->Used -= n;
        if (!l->Used) l->First = 0;
        KeReleaseSpinLock(&l->Lock, old);
        if (!n) break;
        DbgPrint("wkndis: miniport log");
        for (i = 0; i < n; ++i) DbgPrint(" %02x", (UINT)line[i]);
        DbgPrint("\n");
    }
}

/* Record 0043, section 3.1: closing releases the log's allocation. */
VOID NDISAPI NdisMCloseLog(PVOID handle) { if (handle) { NdisMFlushLog(handle); ExFreePool(handle); } }
/* Record 0043, section 3.1: the host's log is the available event sink. */
WKN_STATUS NDISAPI NdisWriteEventLogEntry(PVOID h, WKN_STATUS code, ULONG unique, USHORT strings, PVOID list, ULONG size, PVOID data)
{
    (void)h; (void)unique; (void)strings; (void)list; (void)size; (void)data;
    DbgPrint("wkndis: miniport event log entry %08lx\n", code); return WKN_SUCCESS;
}
/* Record 0043, section 3.1: ATM_ADDRESS's type, length and 20 address bytes
 * follow WDK 7.1 atm.h (ATM_NSAP 0, ATM_E164 1); its textual separators
 * are space and period, and '+' introduces the decimal E.164 form. */
typedef struct { ULONG Type, Digits; UCHAR Address[20]; } WKN_ATM_ADDRESS;
VOID NDISAPI NdisConvertStringToAtmAddress(WKN_STATUS *status, PUNICODE_STRING s, WKN_ATM_ADDRESS *a)
{
    UINT i, n = s->Length / sizeof(WCHAR), count = 0;
    WCHAR digits[40];
    BOOLEAN decimal = FALSE;
    ULONG v;
    zero(a, sizeof(*a)); *status = WKN_FAILURE;
    if (s->Length % sizeof(WCHAR)) return;
    for (i = 0; i < n && s->Buffer[i] == ' '; ++i) ;
    if (i < n && s->Buffer[i] == '+') { decimal = TRUE; ++i; }
    for (; i < n; ++i) {
        WCHAR c = s->Buffer[i];
        if (c == ' ' || c == '.') continue;
        if (count == 40) return;
        digits[count++] = c;
    }
    if (decimal) {
        if (!count || count > 15) return;
        for (i = 0; i < count; ++i) {
            if (digits[i] < '0' || digits[i] > '9') return;
            a->Address[i] = (UCHAR)digits[i];
        }
        a->Type = 1; a->Digits = count;
    } else {
        if (count != 40) return;
        for (i = 0; i < 20; ++i) {
            if (!parseNumber(digits + i * 2, 2, 16, &v)) return;
            a->Address[i] = (UCHAR)v;
        }
        a->Type = 0; a->Digits = 20;
    }
    *status = WKN_SUCCESS;
}

/* Record 0043, section 3.0: no hardware resource is supplied. */
VOID NDISAPI NdisImmediateReadSharedMemory(PVOID h, ULONG a, PUCHAR b, ULONG n)
{ (void)h; (void)a; (void)b; (void)n;  }
/* Record 0043, section 3.0: no hardware resource is supplied. */
VOID NDISAPI NdisImmediateWriteSharedMemory(PVOID h, ULONG a, PUCHAR b, ULONG n)
{ (void)h; (void)a; (void)b; (void)n;  }
/* Record 0069: the hosted buses have no EISA, MCA or PCMCIA provider. */
VOID NDISAPI NdisReadEisaSlotInformation(WKN_STATUS *s, PVOID h, PUINT slot, PVOID data)
{
    static BOOLEAN logged;
    (void)h; (void)data;
    *slot = 0;
    *s = WKN_NOT_SUPPORTED;
    WkNdisHardwareAbsent("NdisReadEisaSlotInformation", &logged);
}

VOID NDISAPI NdisReadEisaSlotInformationEx(WKN_STATUS *s, PVOID h, PUINT slot, PVOID *data, PUINT count)
{
    static BOOLEAN logged;
    (void)h;
    *slot = *count = 0;
    *data = NULL;
    *s = WKN_NOT_SUPPORTED;
    WkNdisHardwareAbsent("NdisReadEisaSlotInformationEx", &logged);
}

VOID NDISAPI NdisReadMcaPosInformation(WKN_STATUS *s, PVOID h, PUINT channel, PVOID data)
{
    static BOOLEAN logged;
    (void)h; (void)data;
    *channel = 0;
    *s = WKN_NOT_SUPPORTED;
    WkNdisHardwareAbsent("NdisReadMcaPosInformation", &logged);
}

ULONG NDISAPI NdisReadPcmciaAttributeMemory(PVOID h, ULONG o, PVOID b, ULONG n)
{
    static BOOLEAN logged;
    (void)h; (void)o; (void)b; (void)n;
    WkNdisHardwareAbsent("NdisReadPcmciaAttributeMemory", &logged);
    return 0;
}

ULONG NDISAPI NdisWritePcmciaAttributeMemory(PVOID h, ULONG o, PVOID b, ULONG n)
{
    static BOOLEAN logged;
    (void)h; (void)o; (void)b; (void)n;
    WkNdisHardwareAbsent("NdisWritePcmciaAttributeMemory", &logged);
    return 0;
}

/* NDIS 5 ndis.h makes this a no-op on cache-coherent x86. */
VOID NDISAPI NdisUpdateSharedMemory(PVOID h, ULONG n, PVOID v, PHYSICAL_ADDRESS p)
{ (void)h; (void)n; (void)v; (void)p;  }

/* Record 0043, section 8: XP DDK ndis.h labels extension slot 2
 * TcpLargeSendPacketInfo. XP SP3 x86 NDIS.SYS (export RVA 0x1d3ca)
 * copies only that slot, which carries the completed large-send result. */
VOID NDISAPI NdisIMCopySendCompletePerPacketInfo(WKN_PACKET *destination, WKN_PACKET *source)
{
    packetExtension(destination)[2] = packetExtension(source)[2];
}

/* Record 0043, section 8: Ethernet is the only medium hosted here, so
 * none of these filters can have a binding to indicate to. ABI from
 * XP DDK ndis.h (FDDI/TR receive handlers), afilter.h and ndis.lib. */
struct _ARC_FILTER;
struct _X_FILTER;

VOID NDISAPI ArcFilterDprIndicateReceive(struct _ARC_FILTER *filter,
    PUCHAR rawHeader, PUCHAR data, UINT length)
{
    (void)filter;
    (void)rawHeader;
    (void)data;
    (void)length;
}

VOID NDISAPI ArcFilterDprIndicateReceiveComplete(struct _ARC_FILTER *filter)
{
    (void)filter;
}

VOID NDISAPI FddiFilterDprIndicateReceive(struct _X_FILTER *filter,
    PVOID receiveContext, PCHAR address, UINT addressLength, PVOID header,
    UINT headerSize, PVOID lookahead, UINT lookaheadSize, UINT packetSize)
{
    (void)filter;
    (void)receiveContext;
    (void)address;
    (void)addressLength;
    (void)header;
    (void)headerSize;
    (void)lookahead;
    (void)lookaheadSize;
    (void)packetSize;
}

VOID NDISAPI FddiFilterDprIndicateReceiveComplete(struct _X_FILTER *filter)
{
    (void)filter;
}

VOID NDISAPI TrFilterDprIndicateReceive(struct _X_FILTER *filter,
    PVOID receiveContext, PVOID header, UINT headerSize, PVOID lookahead,
    UINT lookaheadSize, UINT packetSize)
{
    (void)filter;
    (void)receiveContext;
    (void)header;
    (void)headerSize;
    (void)lookahead;
    (void)lookaheadSize;
    (void)packetSize;
}

VOID NDISAPI TrFilterDprIndicateReceiveComplete(struct _X_FILTER *filter)
{
    (void)filter;
}

/* Record 0043, section 3.1: exact names from the host export surface,
 * including the host interface exports, with no search of another module. */
PVOID NDISAPI NdisGetRoutineAddress(PUNICODE_STRING name);
static const struct { const char *Name; PVOID Address; } ndisExports[] = {
    { "NdisAllocateMemory", (PVOID)NdisAllocateMemory },
    { "NdisAllocateMemoryWithTag", (PVOID)NdisAllocateMemoryWithTag },
    { "NdisFreeMemory", (PVOID)NdisFreeMemory },
    { "NdisAllocateSpinLock", (PVOID)NdisAllocateSpinLock },
    { "NdisFreeSpinLock", (PVOID)NdisFreeSpinLock },
    { "NdisAcquireSpinLock", (PVOID)NdisAcquireSpinLock },
    { "NdisReleaseSpinLock", (PVOID)NdisReleaseSpinLock },
    { "NdisDprAcquireSpinLock", (PVOID)NdisDprAcquireSpinLock },
    { "NdisDprReleaseSpinLock", (PVOID)NdisDprReleaseSpinLock },
    { "NdisSystemProcessorCount", (PVOID)NdisSystemProcessorCount },
    { "NdisGetVersion", (PVOID)NdisGetVersion },
    { "NdisMInitializeTimer", (PVOID)NdisMInitializeTimer },
    { "NdisInitializeTimer", (PVOID)NdisInitializeTimer },
    { "NdisSetTimer", (PVOID)NdisSetTimer },
    { "NdisSetPeriodicTimer", (PVOID)NdisSetPeriodicTimer },
    { "NdisMSetTimer", (PVOID)NdisMSetTimer },
    { "NdisMCancelTimer", (PVOID)NdisMCancelTimer },
    { "NdisCancelTimer", (PVOID)NdisCancelTimer },
    { "NdisMSleep", (PVOID)NdisMSleep },
    { "NdisGetCurrentSystemTime", (PVOID)NdisGetCurrentSystemTime },
    { "NdisGetSystemUpTime", (PVOID)NdisGetSystemUpTime },
    { "NdisInterlockedIncrement", (PVOID)NdisInterlockedIncrement },
    { "NdisInterlockedDecrement", (PVOID)NdisInterlockedDecrement },
    { "NdisInterlockedInsertHeadList", (PVOID)NdisInterlockedInsertHeadList },
    { "NdisMRegisterAdapterShutdownHandler", (PVOID)NdisMRegisterAdapterShutdownHandler },
    { "NdisMDeregisterAdapterShutdownHandler", (PVOID)NdisMDeregisterAdapterShutdownHandler },
    { "NdisInitializeEvent", (PVOID)NdisInitializeEvent },
    { "NdisSetEvent", (PVOID)NdisSetEvent },
    { "NdisResetEvent", (PVOID)NdisResetEvent },
    { "NdisWaitEvent", (PVOID)NdisWaitEvent },
    { "NdisScheduleWorkItem", (PVOID)NdisScheduleWorkItem },
    { "NdisInitUnicodeString", (PVOID)NdisInitUnicodeString },
    { "NdisInitializeString", (PVOID)NdisInitializeString },
    { "NdisQueryBufferSafe", (PVOID)NdisQueryBufferSafe },
    { "NdisAllocatePacketPoolEx", (PVOID)NdisAllocatePacketPoolEx },
    { "NdisAllocatePacketPool", (PVOID)NdisAllocatePacketPool },
    { "NdisFreePacketPool", (PVOID)NdisFreePacketPool },
    { "NdisAllocatePacket", (PVOID)NdisAllocatePacket },
    { "NdisFreePacket", (PVOID)NdisFreePacket },
    { "NdisAllocateBufferPool", (PVOID)NdisAllocateBufferPool },
    { "NdisFreeBufferPool", (PVOID)NdisFreeBufferPool },
    { "NdisAllocateBuffer", (PVOID)NdisAllocateBuffer },
    { "NdisFreeBuffer", (PVOID)NdisFreeBuffer },
    { "NdisQueryBuffer", (PVOID)NdisQueryBuffer },
    { "NdisQueryBufferOffset", (PVOID)NdisQueryBufferOffset },
    { "NDIS_BUFFER_TO_SPAN_PAGES", (PVOID)NDIS_BUFFER_TO_SPAN_PAGES },
    { "NdisAdjustBufferLength", (PVOID)NdisAdjustBufferLength },
    { "NdisUnchainBufferAtFront", (PVOID)NdisUnchainBufferAtFront },
    { "NdisOpenConfiguration", (PVOID)NdisOpenConfiguration },
    { "NdisCloseConfiguration", (PVOID)NdisCloseConfiguration },
    { "NdisReadConfiguration", (PVOID)NdisReadConfiguration },
    { "NdisWriteConfiguration", (PVOID)NdisWriteConfiguration },
    { "NdisReadNetworkAddress", (PVOID)NdisReadNetworkAddress },
    { "NdisWriteErrorLogEntry", (PVOID)NdisWriteErrorLogEntry },
    { "NdisMRegisterInterrupt", (PVOID)NdisMRegisterInterrupt },
    { "NdisMDeregisterInterrupt", (PVOID)NdisMDeregisterInterrupt },
    { "NdisMRegisterIoPortRange", (PVOID)NdisMRegisterIoPortRange },
    { "NdisMDeregisterIoPortRange", (PVOID)NdisMDeregisterIoPortRange },
    { "NdisMMapIoSpace", (PVOID)NdisMMapIoSpace },
    { "NdisMUnmapIoSpace", (PVOID)NdisMUnmapIoSpace },
    { "NdisMAllocateSharedMemory", (PVOID)NdisMAllocateSharedMemory },
    { "NdisMFreeSharedMemory", (PVOID)NdisMFreeSharedMemory },
    { "NdisMAllocateMapRegisters", (PVOID)NdisMAllocateMapRegisters },
    { "NdisMFreeMapRegisters", (PVOID)NdisMFreeMapRegisters },
    { "NdisMQueryAdapterResources", (PVOID)NdisMQueryAdapterResources },
    { "NdisMSendComplete", (PVOID)NdisMSendComplete },
    { "NdisMSendResourcesAvailable", (PVOID)NdisMSendResourcesAvailable },
    { "NdisMResetComplete", (PVOID)NdisMResetComplete },
    { "NdisMIndicateStatus", (PVOID)NdisMIndicateStatus },
    { "NdisMIndicateStatusComplete", (PVOID)NdisMIndicateStatusComplete },
    { "EthFilterDprIndicateReceive", (PVOID)EthFilterDprIndicateReceive },
    { "EthFilterDprIndicateReceiveComplete", (PVOID)EthFilterDprIndicateReceiveComplete },
    { "NdisInitializeWrapper", (PVOID)NdisInitializeWrapper },
    { "NdisTerminateWrapper", (PVOID)NdisTerminateWrapper },
    { "NdisMRegisterMiniport", (PVOID)NdisMRegisterMiniport },
    { "NdisMSetAttributesEx", (PVOID)NdisMSetAttributesEx },
    { "NdisMSetAttributes", (PVOID)NdisMSetAttributes },
    { "NdisMGetDeviceProperty", (PVOID)NdisMGetDeviceProperty },
    { "NdisMSetPeriodicTimer", (PVOID)NdisMSetPeriodicTimer },
    { "NdisOpenFile", (PVOID)NdisOpenFile },
    { "NdisMapFile", (PVOID)NdisMapFile },
    { "NdisUnmapFile", (PVOID)NdisUnmapFile },
    { "NdisCloseFile", (PVOID)NdisCloseFile },
    { "NdisOpenConfigurationKeyByName", (PVOID)NdisOpenConfigurationKeyByName },
    { "NdisMRegisterDevice", (PVOID)NdisMRegisterDevice },
    { "NdisMDeregisterDevice", (PVOID)NdisMDeregisterDevice },
    { "NdisReadPciSlotInformation", (PVOID)NdisReadPciSlotInformation },
    { "NdisWritePciSlotInformation", (PVOID)NdisWritePciSlotInformation },
    { "NdisMSynchronizeWithInterrupt", (PVOID)NdisMSynchronizeWithInterrupt },
    { "NdisMCompleteBufferPhysicalMapping", (PVOID)NdisMCompleteBufferPhysicalMapping },
    { "NdisUnchainBufferAtBack", (PVOID)NdisUnchainBufferAtBack },
    { "NdisMRegisterUnloadHandler", (PVOID)NdisMRegisterUnloadHandler },
    { "NdisMRemoveMiniport", (PVOID)NdisMRemoveMiniport },
    { "NdisAcquireReadWriteLock", (PVOID)NdisAcquireReadWriteLock },
    { "NdisAllocateFromBlockPool", (PVOID)NdisAllocateFromBlockPool },
    { "NdisAnsiStringToUnicodeString", (PVOID)NdisAnsiStringToUnicodeString },
    { "NdisBufferLength", (PVOID)NdisBufferLength },
    { "NdisBufferVirtualAddress", (PVOID)NdisBufferVirtualAddress },
    { "NdisCancelSendPackets", (PVOID)NdisCancelSendPackets },
    { "NdisCompareAnsiString", (PVOID)NdisCompareAnsiString },
    { "NdisCompareUnicodeString", (PVOID)NdisCompareUnicodeString },
    { "NdisCompleteDmaTransfer", (PVOID)NdisCompleteDmaTransfer },
    { "NdisConvertStringToAtmAddress", (PVOID)NdisConvertStringToAtmAddress },
    { "NdisCopyBuffer", (PVOID)NdisCopyBuffer },
    { "NdisCopyFromPacketToPacket", (PVOID)NdisCopyFromPacketToPacket },
    { "NdisCopyFromPacketToPacketSafe", (PVOID)NdisCopyFromPacketToPacketSafe },
    { "NdisCreateBlockPool", (PVOID)NdisCreateBlockPool },
    { "NdisDeregisterTdiCallBack", (PVOID)NdisDeregisterTdiCallBack },
    { "NdisDestroyBlockPool", (PVOID)NdisDestroyBlockPool },
    { "NdisDprAllocatePacket", (PVOID)NdisDprAllocatePacket },
    { "NdisDprAllocatePacketNonInterlocked", (PVOID)NdisDprAllocatePacketNonInterlocked },
    { "NdisDprFreePacket", (PVOID)NdisDprFreePacket },
    { "NdisDprFreePacketNonInterlocked", (PVOID)NdisDprFreePacketNonInterlocked },
    { "NdisEqualString", (PVOID)NdisEqualString },
    { "NdisFreeToBlockPool", (PVOID)NdisFreeToBlockPool },
    { "NdisGeneratePartialCancelId", (PVOID)NdisGeneratePartialCancelId },
    { "NdisGetBufferPhysicalArraySize", (PVOID)NdisGetBufferPhysicalArraySize },
    { "NdisGetCurrentProcessorCounts", (PVOID)NdisGetCurrentProcessorCounts },
    { "NdisGetCurrentProcessorCpuUsage", (PVOID)NdisGetCurrentProcessorCpuUsage },
    { "NdisGetFirstBufferFromPacket", (PVOID)NdisGetFirstBufferFromPacket },
    { "NdisGetFirstBufferFromPacketSafe", (PVOID)NdisGetFirstBufferFromPacketSafe },
    { "NdisGetPacketCancelId", (PVOID)NdisGetPacketCancelId },
    { "NdisGetPoolFromPacket", (PVOID)NdisGetPoolFromPacket },
    { "NdisGetRoutineAddress", (PVOID)NdisGetRoutineAddress },
    { "NdisGetSharedDataAlignment", (PVOID)NdisGetSharedDataAlignment },
    { "NdisIMGetCurrentPacketStack", (PVOID)NdisIMGetCurrentPacketStack },
    { "NdisIMNotifyPnPEvent", (PVOID)NdisIMNotifyPnPEvent },
    { "NdisIMCopySendPerPacketInfo", (PVOID)NdisIMCopySendPerPacketInfo },
    { "NdisImmediateReadPciSlotInformation", (PVOID)NdisImmediateReadPciSlotInformation },
    { "NdisImmediateReadPortUchar", (PVOID)NdisImmediateReadPortUchar },
    { "NdisImmediateReadPortUlong", (PVOID)NdisImmediateReadPortUlong },
    { "NdisImmediateReadPortUshort", (PVOID)NdisImmediateReadPortUshort },
    { "NdisImmediateReadSharedMemory", (PVOID)NdisImmediateReadSharedMemory },
    { "NdisImmediateWritePciSlotInformation", (PVOID)NdisImmediateWritePciSlotInformation },
    { "NdisImmediateWritePortUchar", (PVOID)NdisImmediateWritePortUchar },
    { "NdisImmediateWritePortUlong", (PVOID)NdisImmediateWritePortUlong },
    { "NdisImmediateWritePortUshort", (PVOID)NdisImmediateWritePortUshort },
    { "NdisImmediateWriteSharedMemory", (PVOID)NdisImmediateWriteSharedMemory },
    { "NdisInitAnsiString", (PVOID)NdisInitAnsiString },
    { "NdisInitializeReadWriteLock", (PVOID)NdisInitializeReadWriteLock },
    { "NdisInterlockedAddLargeInterger", (PVOID)NdisInterlockedAddLargeInterger },
    { "NdisInterlockedAddUlong", (PVOID)NdisInterlockedAddUlong },
    { "NdisInterlockedInsertTailList", (PVOID)NdisInterlockedInsertTailList },
    { "NdisInterlockedPopEntryList", (PVOID)NdisInterlockedPopEntryList },
    { "NdisInterlockedPushEntryList", (PVOID)NdisInterlockedPushEntryList },
    { "NdisInterlockedRemoveHeadList", (PVOID)NdisInterlockedRemoveHeadList },
    { "NdisMAllocateSharedMemoryAsync", (PVOID)NdisMAllocateSharedMemoryAsync },
    { "NdisMCloseLog", (PVOID)NdisMCloseLog },
    { "NdisMCreateLog", (PVOID)NdisMCreateLog },
    { "NdisMDeregisterDmaChannel", (PVOID)NdisMDeregisterDmaChannel },
    { "NdisMFlushLog", (PVOID)NdisMFlushLog },
    { "NdisMGetDmaAlignment", (PVOID)NdisMGetDmaAlignment },
    { "NdisMInitializeScatterGatherDma", (PVOID)NdisMInitializeScatterGatherDma },
    { "NdisMPciAssignResources", (PVOID)NdisMPciAssignResources },
    { "NdisMPromoteMiniport", (PVOID)NdisMPromoteMiniport },
    { "NdisMQueryAdapterInstanceName", (PVOID)NdisMQueryAdapterInstanceName },
    { "NdisMQueryInformationComplete", (PVOID)NdisMQueryInformationComplete },
    { "NdisMReadDmaCounter", (PVOID)NdisMReadDmaCounter },
    { "NdisMRegisterDmaChannel", (PVOID)NdisMRegisterDmaChannel },
    { "NdisMSetInformationComplete", (PVOID)NdisMSetInformationComplete },
    { "NdisMSetMiniportSecondary", (PVOID)NdisMSetMiniportSecondary },
    { "NdisMStartBufferPhysicalMapping", (PVOID)NdisMStartBufferPhysicalMapping },
    { "NdisMTransferDataComplete", (PVOID)NdisMTransferDataComplete },
    { "NdisMWriteLogData", (PVOID)NdisMWriteLogData },
    { "NdisOpenConfigurationKeyByIndex", (PVOID)NdisOpenConfigurationKeyByIndex },
    { "NdisOverrideBusNumber", (PVOID)NdisOverrideBusNumber },
    { "NdisPacketPoolUsage", (PVOID)NdisPacketPoolUsage },
    { "NdisPacketSize", (PVOID)NdisPacketSize },
    { "NdisQueryMapRegisterCount", (PVOID)NdisQueryMapRegisterCount },
    { "NdisQueryPendingIOCount", (PVOID)NdisQueryPendingIOCount },
    { "NdisReadEisaSlotInformation", (PVOID)NdisReadEisaSlotInformation },
    { "NdisReadEisaSlotInformationEx", (PVOID)NdisReadEisaSlotInformationEx },
    { "NdisReadMcaPosInformation", (PVOID)NdisReadMcaPosInformation },
    { "NdisReadPcmciaAttributeMemory", (PVOID)NdisReadPcmciaAttributeMemory },
    { "NdisRegisterTdiCallBack", (PVOID)NdisRegisterTdiCallBack },
    { "NdisReleaseReadWriteLock", (PVOID)NdisReleaseReadWriteLock },
    { "NdisSetPacketCancelId", (PVOID)NdisSetPacketCancelId },
    { "NdisSetPacketPoolProtocolId", (PVOID)NdisSetPacketPoolProtocolId },
    { "NdisSetPacketStatus", (PVOID)NdisSetPacketStatus },
    { "NdisSetTimerEx", (PVOID)NdisSetTimerEx },
    { "NdisSetupDmaTransfer", (PVOID)NdisSetupDmaTransfer },
    { "NdisUnicodeStringToAnsiString", (PVOID)NdisUnicodeStringToAnsiString },
    { "NdisUpcaseUnicodeString", (PVOID)NdisUpcaseUnicodeString },
    { "NdisUpdateSharedMemory", (PVOID)NdisUpdateSharedMemory },
    { "NdisWriteEventLogEntry", (PVOID)NdisWriteEventLogEntry },
    { "NdisWritePcmciaAttributeMemory", (PVOID)NdisWritePcmciaAttributeMemory },
    { "NdisDprAcquireReadWriteLock", (PVOID)NdisDprAcquireReadWriteLock },
    { "NdisDprReleaseReadWriteLock", (PVOID)NdisDprReleaseReadWriteLock },
    { "NdisIMCopySendCompletePerPacketInfo", (PVOID)NdisIMCopySendCompletePerPacketInfo },
    { "ArcFilterDprIndicateReceive", (PVOID)ArcFilterDprIndicateReceive },
    { "ArcFilterDprIndicateReceiveComplete", (PVOID)ArcFilterDprIndicateReceiveComplete },
    { "FddiFilterDprIndicateReceive", (PVOID)FddiFilterDprIndicateReceive },
    { "FddiFilterDprIndicateReceiveComplete", (PVOID)FddiFilterDprIndicateReceiveComplete },
    { "TrFilterDprIndicateReceive", (PVOID)TrFilterDprIndicateReceive },
    { "TrFilterDprIndicateReceiveComplete", (PVOID)TrFilterDprIndicateReceiveComplete },
};
PVOID NDISAPI NdisGetRoutineAddress(PUNICODE_STRING name)
{
    UINT i, j, n = name->Length / sizeof(WCHAR);
    if (name->Length % sizeof(WCHAR)) return NULL;
    for (i = 0; i < sizeof(ndisExports) / sizeof(ndisExports[0]); ++i) {
        const char *s = ndisExports[i].Name;
        for (j = 0; j < n && s[j] && name->Buffer[j] == (WCHAR)(UCHAR)s[j]; ++j) ;
        if (j == n && !s[j]) return ndisExports[i].Address;
    }
    return NULL;
}
