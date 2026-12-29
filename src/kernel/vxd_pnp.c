/* Stage 2 of the VMM backend: the Plug and Play manager on CONFIGMG
 * (design record 0004, sections 3.9 to 3.12).
 *
 * CONFIGMG gives WINWDM.386 the devnodes whose DevLoader is *WDMKIT
 * (PNP_NEW_DEVNODE); WINWDM.386 registers itself as their driver, so that
 * Windows 95 hands the device to nothing else, and starts the WDM driver
 * stack on its PDO (records 0004 and 0051). Everything that sends IRPs runs
 * in the PnP thread. CONFIGMG callbacks queue deferred work or wait for
 * requests that need a synchronous answer. START and the enumeration
 * pull can wait up to 30 and 10 seconds respectively (record 0059).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_pnp.h"
#include "wdm600.h"
#include "wdxppic.h"
#include "vxd_tree.h"
#include "wdmnotify.h"
#include "wdmsvc.h"
#include "vxd_seh.h"
#include "wk_gate.h"
#include "wk_audio.h"
#include "wkaudpol.h"
#include "wdmcpu.h"
#include "../include/wkdevcap.h"
#include "vxd_plat31.h"
#include "wkalias.h"

#define WK_REG_SZ 1
#define WK_REG_BINARY 3
#define WK_REG_MULTI_SZ 7
#define WK_NAME_CHARS 64

extern PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG registers);
NTSTATUS WkLoaderMap(const char *path, const UCHAR *file, ULONG size, PUCHAR *base, PULONG handle, PULONG imageSize,
    PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context);
VOID WkLoaderUnmap(ULONG pageHandle);

enum { NODE_NEW, NODE_OWNED, NODE_STARTED, NODE_STOPPED, NODE_REMOVED, NODE_FAILED };
enum { REQUEST_START = 1, REQUEST_RELATIONS, REQUEST_STOP, REQUEST_REMOVE, REQUEST_APM,
    REQUEST_QUERY, REQUEST_CANCEL, REQUEST_REPLAY_START, REQUEST_START_PULL, REQUEST_STATE, REQUEST_CHILD_PROPERTIES };
enum { START_UNDEFERRED, START_WAITING_FOR_WORKER, START_REPLAY_QUEUED };
/* REQUEST_QUERY's and REQUEST_CANCEL's argument. */
enum { QUERY_STOP = 0, QUERY_REMOVE = 1 };
enum { REQUEST_PREREMOVE = 20, REQUEST_PROFILE };

typedef struct _WK_IMAGE {
    struct _WK_IMAGE *Next;
    char File[WK_NAME_CHARS];
    PUCHAR Base;
    ULONG Pages;
    ULONG Size;
    PDRIVER_OBJECT Driver;
    UNICODE_STRING RegistryPath;
    NTSTATUS EntryStatus;
    ULONG Level;                        /* record 0123: the WDM level its import was bound to, 0 for the host's */
} WK_IMAGE;

struct _WK_MEDIA_PINS;
typedef struct _WK_SYNC WK_SYNC;

typedef struct {
    LIST_ENTRY Entry;
    UCHAR Kind;
    BOOLEAN BlocksNativePump;
    struct _WK_NODE *Node;
    ULONG Argument;
    WK_SYNC *Sync;                     /* NULL for work nobody waits for */
} WK_REQUEST;

typedef struct _WK_NODE {
    struct _WK_NODE *Next;
    struct _WK_NODE *Parent;
    WK_DEVNODE Devnode;
    WK_DEVNODE StartProblemDevnode;    /* the handle for which we set code 10 */
    PDEVICE_OBJECT Pdo;
    BOOLEAN OwnPdo;
    BOOLEAN Present;
    BOOLEAN StartPending;
    BOOLEAN Starting;
    UCHAR DeferredStart;
    ULONG StartGeneration;
    WK_CONFIGRET StartConfigResult;
    BOOLEAN Enumerator;
    BOOLEAN Added;                     /* AddDevice done: the stack exists */
    BOOLEAN Filtered;                  /* at least one filter was called */
    BOOLEAN QueryStop, QueryRemove;    /* a query the stack agreed to is outstanding */
    UCHAR State;
    PNP_DEVICE_STATE PnpState;
    WK_REQUEST StateRequest;           /* queued at DISPATCH_LEVEL without allocating */
    char Driver[WK_NAME_CHARS];
    char DeviceId[200];
    WK_CMCONFIG Config;
    ULONG Bus, Device, Function;
    BOOLEAN PciKnown, PciPath;
    PWSTR IdDevice, IdInstance, IdHardware, IdCompatible, Description;
    DEVICE_CAPABILITIES Capabilities;
    BOOLEAN HaveCaps;                  /* Capabilities holds a successful answer */
    volatile ULONG PublicationGeneration;
    WK_DEVNODE ChildWorkDevnode;
    ULONG ChildWorkGeneration;
    BOOLEAN ChildRefreshPending;
    UCHAR ChildRefreshRetries;
    ULONG ChildWorkAt;
    WK_DEVNODE ChildStatusDevnode;
    ULONG ChildStatusAt;
    BOOLEAN ChildDevloaderLogged;
    BOOLEAN ChildSetupTried;
    UCHAR ChildSetupRearms;
    BOOLEAN AudioRemoving;
    struct _WK_MEDIA_PINS *MediaPins;
    ULONG AudioStartGeneration;
    volatile BOOLEAN RemoveOwed;       /* its devnode removed, its own removal not yet served */
    BOOLEAN NativeRemoveOwed;          /* WDM stack gone, CONFIGMG still owns the handle */
    volatile ULONG PublishingChildren; /* native enumeration still publishing this bus */
    BOOLEAN NativeEnumPublicationOnly; /* no native removal to refresh */
    UCHAR NativeEnumAttempts;
    ULONG NativeRetryAt;
    volatile ULONG NativeDiscoveryAt;
    PIRP HeldRemove;                   /* the owed removal's REMOVE_DEVICE, taken before it is served */
    PIRP HeldSurprise;                 /* a state-driven removal's SURPRISE_REMOVAL, taken with it */
    BOOLEAN StateRemoveOwed;           /* a removal waits for the memory of its IRPs */
    BOOLEAN OwedSurprise;              /* ... and is a surprise removal */
    ULONG Number;
    /* Power (design record 0038). */
    BOOLEAN PowerAgreed;               /* agreed to the APM query outstanding */
    BOOLEAN Asleep;                    /* put to sleep at the APM sleep */
    volatile BOOLEAN PowerOut;         /* a power IRP given up on and not yet completed */
    volatile UCHAR Late;               /* what that IRP was: LATE_* */
    volatile UCHAR Owed;               /* a late IRP of that kind came back: reconciliation owed */
    volatile BOOLEAN LateAgreed;       /* it came back with success */
    volatile BOOLEAN ShutdownOpen;     /* its shutdown not completed with success: contained at the exit */
    volatile BOOLEAN DeviceOff;        /* its own PDO sent D1 to D3 by its stack since the shutdown began */
    BOOLEAN LeftOut;                   /* left out of the shutdown with what the PnP thread was doing */
    LONG Busy;                         /* a root: requests running on its subtree */
    USHORT StartCommand;               /* a root's PCI command register and first BAR */
    ULONG StartBar0;                   /* after its start, for the resume's log */
} WK_NODE;

/* A request CONFIGMG's call waits for. Two owners, the waiting caller and
 * the request; the last to let go frees it. A caller that stops waiting
 * marks it withdrawn: the PnP thread then skips it if it has not begun,
 * or finishes it and reports late in the log. */
struct _WK_SYNC {
    NTSTATUS Status;
    volatile LONG Done;
    volatile LONG Withdrawn;
    volatile LONG Committed;           /* past the point of no return: no longer withdrawable */
    LONG Owners;
};

/* An interface is its device, class and reference string: registered again
 * it is the same entry, with the same link, when its device has come back
 * too (a device with no id of its own is not known again). */
typedef struct _WK_INTERFACE {
    struct _WK_INTERFACE *Next;
    GUID Class;
    char DeviceId[200];
    char *Reference;                   /* "" for none */
    char *RegistryPath;                /* ends with the parameters subkey */
    UNICODE_STRING Link;               /* \??\instance#{class}[\reference] */
    UNICODE_STRING Device;             /* \Device\WinWdmIf<n>, the PDO's name for it */
    PDEVICE_OBJECT Pdo;                /* NULL while its device is gone */
    BOOLEAN Enabled;
    ULONG AudioInstance, AudioGeneration;
} WK_INTERFACE;

static WK_NODE *nodes;
static WK_IMAGE *images;
static WK_INTERFACE *interfaces;
static LIST_ENTRY requests;
static ULONG nativePumpBlockers;       /* queued or in service, under the request lock */
static KEVENT requestEvent, interfaceLock;
static KDPC fileWorkerChanged;
static PDRIVER_OBJECT pnpDriver;
static BOOLEAN initialized, filesReady;
static volatile LONG shutdownBegun;     /* record 0038, section 3.3 */
BOOLEAN WkPnpShutdownBegun(VOID) { return (BOOLEAN)(shutdownBegun != 0); }
static ULONG nodeCount, interfaceCount;

/* One appy slot shared by native work and the gateway (record 0004,
 * 3.9.1). An accepted callback can stay queued until System_Exit. */
enum { NATIVE_IDLE, NATIVE_SUBMIT, NATIVE_QUEUED, NATIVE_RUNNING, NATIVE_DONE };
enum { NATIVE_REMOVE, NATIVE_REENUMERATE, NATIVE_MEDIA, NATIVE_CHILD_SETUP };
static struct {
    WK_NODE *Node;
    WK_DEVNODE Devnode;
    ULONG PublicationGeneration;
    UCHAR Operation;
    volatile UCHAR State;
    WK_CONFIGRET Result;
} nativePnp;
enum { NATIVE_APPY_REF, GATE_APPY_REF };
static volatile BOOLEAN gateRemoving;
static volatile BOOLEAN servingAny;     /* the PnP thread is serving a request */
static volatile BOOLEAN nativeWorkDue;  /* native removal or enumeration is owed */
#define NATIVE_ATTEMPTS 3
static volatile BOOLEAN nativeDiscoveryDue;
static BOOLEAN childWorkDue;
/* Registration-depth heuristic for the nesting observed in record 0059. */
static volatile ULONG driverRegistrationDepth;
#define NATIVE_ENUM_RETRY_MS 1000
#define NATIVE_DISCOVERY_MS 250
#define CHILD_SETUP_DELAY_MS 250
#define CHILD_STATUS_FOLLOWUP_MS 3000
#define CHILD_SETUP_REARMS 3
#define CHILD_REFRESH_ATTEMPTS 3
#define DEFERRED_START_REGISTRATION_DEPTH 2
#define CONFIG_START_WAIT_MS 30000

static BOOLEAN pdoDeleted(const WK_NODE *node);
static WK_CONFIGRET readDevloaderKey(WK_DEVNODE devnode, unsigned long which, char *loader,
    ULONG capacity, BOOLEAN allowOther);
static BOOLEAN within(const WK_NODE *node, const WK_NODE *top);
static WK_NODE *rootOf(WK_NODE *node);
static WK_CONFIGRET reenumerateNode(WK_NODE *node);
static VOID oweNativeEnum(WK_NODE *node);
/* What removeNode did: the stack retired, or its removal kept owed (it
 * waits for the memory of its IRPs and the worker serves it again). */
enum { REMOVAL_DONE, REMOVAL_DEFERRED };
static int removeNode(WK_NODE *node, BOOLEAN surprise);
static VOID dropUnowedReservations(WK_NODE *node);

VOID __cdecl WkPnpAppyRemove(unsigned long refData);
#ifdef WK_HOST_TEST
#define appyRemove WkPnpAppyRemove
#else
VOID __cdecl WkSehAppyThunk(unsigned long refData);
#define appyRemove WkSehAppyThunk
#endif

static const GUID busInterfaceStandard = { 0x496b8280, 0x6f25, 0x11d0, { 0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f } };
static const GUID busTypePci = { 0xc8ebdfb0, 0xb510, 0x11d0, { 0x80, 0xe5, 0x00, 0xa0, 0xc9, 0x25, 0x42, 0xe3 } };

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

enum { PNP_LOG_RING = 1, PNP_LOG_PORT = 2, PNP_LOG_BOTH = 3 };

static unsigned pnpTraceSinks(VOID)
{
    unsigned sinks = 0;
#ifdef WK_CM_TRACE
    sinks |= PNP_LOG_PORT;
#endif
    if (WK_VMM_TRACE_MASK & WK_TRACE_SETUP) sinks |= PNP_LOG_RING;
    return sinks;
}

static const char pnpPrefix[] = "WINWDM PnP: ";

static ULONG pnpFormat(char *line, ULONG size, PCSTR format, ...)
{
    ULONG used;
    va_list arguments;

    va_start(arguments, format);
    used = WkFormat(line, size, format, arguments);
    va_end(arguments);
    return used;
}

static VOID pnpWriteV(unsigned sink, PCSTR key, ULONG stack, PCSTR format, va_list arguments)
{
    /* v1.3 formatted the port body separately from its prefix and CRLF. */
    char line[256];
    ULONG at = 0, limit = sizeof(line);

    if (sink == PNP_LOG_RING) {
        for (; at < sizeof(pnpPrefix) - 1; ++at) line[at] = pnpPrefix[at];
        limit = WK_LOG_MAX_LINE - 2;
    }
    if (key && *key)
        at += pnpFormat(line + at, limit - at, "%s", key);
    else if (!key)
        at += pnpFormat(line + at, limit - at, "stack %lu", stack);
    if (at >= limit) at = limit - 1;
    WkFormat(line + at, limit - at, format, arguments);
    line[limit - 1] = 0;
    if (sink == PNP_LOG_RING) {
        /* Append a complete bounded line so a nested writer cannot split it. */
        while (line[at]) ++at;
        line[at++] = '\r';
        line[at++] = '\n';
        line[at] = 0;
#if defined(WK_HOST_TEST) && !defined(WK_QA_LOG_PORT)
        /* The partial host models have one capture sink. */
        WkPlatDebug(line);
#else
        WkPlatDebugPair(NULL, line);
#endif
    }
    else {
        WkPlatDebugPort(pnpPrefix);
        WkPlatDebugPort(line);
        WkPlatDebugPort("\r\n");
    }
}

/* Both formats take the same arguments when only the ID or path differs. */
static VOID pnpLogV(unsigned sinks, PCSTR portKey, PCSTR ringKey, ULONG stack, PCSTR format, va_list arguments)
{
    if (sinks & PNP_LOG_RING) {
        va_list ringArguments;
#ifdef _MSC_VER
        ringArguments = arguments;      /* MSVC x86 va_list is a pointer. */
#else
        va_copy(ringArguments, arguments);
#endif
        pnpWriteV(PNP_LOG_RING, ringKey, stack, format, ringArguments);
        va_end(ringArguments);
    }
    if (sinks & PNP_LOG_PORT)
        pnpWriteV(PNP_LOG_PORT, portKey, stack, format, arguments);
}

static VOID pnpLogKey(unsigned sinks, PCSTR portKey, PCSTR ringKey, ULONG stack, PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpLogV(sinks, portKey, ringKey, stack, format, arguments);
    va_end(arguments);
}

static VOID pnpLogNode(unsigned sinks, const WK_NODE *node, PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpLogV(sinks, node ? node->DeviceId : "-", NULL, node ? node->Number : 0, format, arguments);
    va_end(arguments);
}

static VOID pnpRing(PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpWriteV(PNP_LOG_RING, "", 0, format, arguments);
    va_end(arguments);
}

static VOID pnpPort(PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpWriteV(PNP_LOG_PORT, "", 0, format, arguments);
    va_end(arguments);
}

#define plogPair(port, ring) do { pnpRing ring; pnpPort port; } while (0)
#define plogTracePair(port, ring) do { \
    unsigned sinks = pnpTraceSinks(); \
    if (sinks & PNP_LOG_RING) pnpRing ring; \
    if (sinks & PNP_LOG_PORT) pnpPort port; \
} while (0)

#define plog WkCmTraceLog
VOID WkCmTraceLog(PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpLogV(PNP_LOG_BOTH, "", "", 0, format, arguments);
    va_end(arguments);
}

#if !defined(WK_HOST_TEST) || defined(WK_CM_TRACE) || defined(WK_QA_LOG_PORT)
VOID WkCmTracePort(PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpWriteV(PNP_LOG_PORT, "", 0, format, arguments);
    va_end(arguments);
}

VOID WkCmTraceRing(PCSTR format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    pnpWriteV(PNP_LOG_RING, "", 0, format, arguments);
    va_end(arguments);
}

VOID WkCmTracePair(BOOLEAN port, BOOLEAN ring, PCSTR format, ...)
{
    unsigned sinks = (port ? PNP_LOG_PORT : 0) | (ring ? PNP_LOG_RING : 0);
    va_list arguments;

    va_start(arguments, format);
    pnpLogV(sinks, "", "", 0, format, arguments);
    va_end(arguments);
}
#endif

BOOLEAN WkCmTraceShutdownActive(VOID) { return shutdownBegun != 0; }

unsigned int WkCmTracePhysicalIf(VOID)
{
    ULONG flags = WkPlatDisable();
    WkPlatRestore(flags);
    return (flags & WK_PLAT_INTERRUPT_FLAG) != 0;
}

static WK_CONFIGRET cmStartResult(PCSTR id, ULONG stack, PCSTR call, WK_CONFIGRET result)
{
    pnpLogKey(pnpTraceSinks(), id, NULL, stack, ": %s %08lx", call, (ULONG)result);
    return result;
}

static VOID zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }
static VOID copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static ULONG length(const char *s) { ULONG n = 0; while (s[n]) ++n; return n; }
static ULONG wideLength(PCWSTR s) { ULONG n = 0; while (s[n]) ++n; return n; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static BOOLEAN sameGuid(const GUID *a, const GUID *b)
{
    const UCHAR *x = (const UCHAR *)a, *y = (const UCHAR *)b;
    ULONG i;
    for (i = 0; i < sizeof(GUID); ++i) if (x[i] != y[i]) return FALSE;
    return TRUE;
}
static BOOLEAN same(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) ++a, ++b;
    return lower(*a) == lower(*b);
}

static VOID append(char *target, ULONG bytes, const char *text)
{
    ULONG n = length(target);
    while (*text && n + 1 < bytes) target[n++] = *text++;
    target[n] = 0;
}

/* A NUL-terminated ANSI string as a pool-allocated wide one. */
/* NULL for a character above 7Fh: registry text is converted as ASCII only
 * (record 0004, section 3.8, D11). */
static PWSTR widen(const char *text)
{
    ULONG n = length(text), i;
    PWSTR w;
    for (i = 0; i < n; ++i) if ((UCHAR)text[i] > 0x7f) return NULL;
    w = WkPoolAllocate((n + 1) * sizeof(WCHAR));
    if (!w) return NULL;
    for (i = 0; i < n; ++i) w[i] = (UCHAR)text[i];
    return w;
}

static BOOLEAN wideEqual(PCUNICODE_STRING a, PCUNICODE_STRING b)
{
    USHORT i;
    if (a->Length != b->Length) return FALSE;
    for (i = 0; i < a->Length / 2; ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (x >= 'a' && x <= 'z') x = (WCHAR)(x - 32);
        if (y >= 'a' && y <= 'z') y = (WCHAR)(y - 32);
        if (x != y) return FALSE;
    }
    return TRUE;
}

static WK_NODE *nodeOfPdo(PDEVICE_OBJECT pdo)
{
    WK_NODE *node;
    PDEVICE_OBJECT bottom = pdo ? WkIoBottom(pdo) : NULL;
    for (node = nodes; node; node = node->Next)
        if (node->State != NODE_REMOVED && (node->Pdo == pdo || node->Pdo == bottom)) return node;
    return NULL;
}

/* Use the same current allocation and translation as the start IRP. */
NTSTATUS Wk600InterruptLine(PDEVICE_OBJECT pdo, WK_600_IRQ *line)
{
    WK_NODE *node;
    CM_PARTIAL_RESOURCE_DESCRIPTOR descriptor;

    const NTSTATUS notFound = (NTSTATUS)0xc0000225UL;

    if (!pdo) return notFound;
    node = nodeOfPdo(pdo);
    if (!node || !node->Config.wNumIRQs) return notFound;
    if (node->Config.wNumIRQs != 1) return STATUS_NOT_SUPPORTED;
    WkPnpTranslateInterrupt(&node->Config, 0, TRUE, &descriptor);
    line->Vector = descriptor.u.Interrupt.Vector;
    line->Irql = (KIRQL)descriptor.u.Interrupt.Level;
    line->Latched = (descriptor.Flags & CM_RESOURCE_INTERRUPT_LATCHED) != 0;
    line->Shared = descriptor.ShareDisposition == CmResourceShareShared;
    return STATUS_SUCCESS;
}

static VOID (*dmaRetire)(PDEVICE_OBJECT, BOOLEAN);

VOID WkPnpSetDmaRetire(VOID (*retire)(PDEVICE_OBJECT, BOOLEAN))
{
    dmaRetire = retire;
}

static BOOLEAN pciLocation(const WK_NODE *node, ULONG *bus, ULONG *device, ULONG *function)
{
    ULONG token = WkPlatDisable();
    BOOLEAN known = node->PciKnown;
    *bus = node->Bus;
    *device = node->Device;
    *function = node->Function;
    WkPlatRestore(token);
    return known;
}

ULONG WkPnpDmaBusType(PDEVICE_OBJECT pdo)
{
    const WK_NODE *node = nodeOfPdo(pdo);
    const char *id;
    ULONG bus, device, function;
    if (!node || !node->Devnode) return Internal;
    if (pciLocation(node, &bus, &device, &function)) return PCIBus;
    id = node->DeviceId;
    if (lower(id[0]) == 'i' && lower(id[1]) == 's' && lower(id[2]) == 'a' &&
        (id[3] == '\\' || (lower(id[3]) == 'p' && lower(id[4]) == 'n' &&
          lower(id[5]) == 'p' && id[6] == '\\')))
        return Isa;
    return Internal;
}

BOOLEAN WkPnpOwnsDmaChannel(PDEVICE_OBJECT pdo, ULONG channel)
{
    WK_NODE *node = nodeOfPdo(pdo);
    ULONG i;
    if (!node || !node->Devnode || node->RemoveOwed ||
        (node->State == NODE_STOPPED && !node->Starting))
        return FALSE;
    for (i = 0; i < node->Config.wNumDMAs && i < WK_MAX_DMA_CHANNELS; ++i)
        if (node->Config.bDMALst[i] == channel) return TRUE;
    return FALSE;
}

static WK_NODE *nodeOfDevnode(WK_DEVNODE devnode)
{
    WK_NODE *node;
    for (node = nodes; node; node = node->Next)
        if (node->State != NODE_REMOVED && node->Devnode == devnode) return node;
    return NULL;
}

BOOLEAN WkPnpDevnodeHostedBy(WK_DEVNODE devnode, PDRIVER_OBJECT driver)
{
    ULONG token = WkPlatDisable();
    const WK_NODE *node = nodeOfDevnode(devnode);
    PDEVICE_OBJECT device = node ? node->Pdo : NULL;
    BOOLEAN hosted = FALSE;
    for (; device; device = device->AttachedDevice) {
        if (device->DriverObject == driver) {
            hosted = TRUE;
            break;
        }
    }
    WkPlatRestore(token);
    return hosted;
}

static BOOLEAN isStartRequest(UCHAR kind)
{
    return kind == REQUEST_START || kind == REQUEST_START_PULL;
}

/* Called with interrupts disabled. */
static VOID linkRequest(WK_REQUEST *request)
{
    request->Entry.Flink = &requests;
    request->Entry.Blink = requests.Blink;
    requests.Blink->Flink = &request->Entry;
    requests.Blink = &request->Entry;
}

static BOOLEAN isWindows95(VOID)
{
    return WkPlat31IsWindows95();
}

static NTSTATUS queueRequest(UCHAR kind, WK_NODE *node, ULONG argument, WK_SYNC *sync)
{
    WK_REQUEST *request = WkPoolAllocate(sizeof(*request));
    ULONG token;
    if (!request) {
        plog("no memory to queue request %u", kind);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    request->Kind = kind;
    request->Node = node;
    request->Argument = argument;
    request->Sync = sync;
    request->BlocksNativePump = !sync && WkTree->CallAtAppyTime && isWindows95() &&
        (kind == REQUEST_CHILD_PROPERTIES ||
         ((isStartRequest(kind) || kind == REQUEST_REPLAY_START) && node && node->Parent));
    token = WkPlatDisable();
    /* A native pump cannot service everything a pending child IRP may need.
     * Check and append together so such work cannot get ahead of it. */
    if (sync && nativePumpBlockers) {
        WkPlatRestore(token);
        WkPoolFree(request);
        return STATUS_DEVICE_BUSY;
    }
    if (request->BlocksNativePump) ++nativePumpBlockers;
    linkRequest(request);
    WkPlatRestore(token);
    if (pnpTraceSinks()) {
        if (isStartRequest(kind))
            pnpLogNode(pnpTraceSinks(), node, ": start request wake enter");
    }
    WvKeSetEvent(&requestEvent, 0, FALSE);
    if (pnpTraceSinks()) {
        if (isStartRequest(kind))
            pnpLogNode(pnpTraceSinks(), node, ": start request wake leave");
    }
    return STATUS_SUCCESS;
}

static VOID releaseRequest(WK_REQUEST *request)
{
    if (request->Kind == REQUEST_STATE) return;  /* embedded in the node */
    if (request->Kind == REQUEST_PROFILE) return;     /* static, and by now perhaps linked again */
    if (request->BlocksNativePump) {
        ULONG token = WkPlatDisable();
        --nativePumpBlockers;
        WkPlatRestore(token);
    }
    WkPoolFree(request);
}

/* ------------------------------------------------------------------ */
/* Hardware profile changes, on Windows 95 (record 0185, section 4.3).
 * CONFIGMG announces them by system broadcasts, which SHELL gives the hook
 * below. The hook only queues: its context is not documented as one that may
 * wait, so nothing is told from inside it and no query can be vetoed. The PnP
 * thread tells the events in the order they came, which may be while an outer
 * broadcast is still going to other recipients. */
#define WK_WM_DEVICECHANGE 0x0219
#define WK_DBT_QUERYCHANGECONFIG 0x17
#define WK_DBT_CONFIGCHANGED 0x18
#define WK_DBT_CONFIGCHANGECANCELED 0x19
#define PROFILE_EVENTS 16

static UCHAR profileRing[PROFILE_EVENTS];
static ULONG profileFirst, profileCount, profileDropped;
/* profileRequest is linked, or being served: set by the hook as it links the
 * request, cleared only by the end of a drain that finds the ring empty. */
static BOOLEAN profileOwned;
static WK_REQUEST profileRequest;
static ULONG_PTR profileHook;
static volatile BOOLEAN telling;       /* defined below */
static PVOID pnpThreadObject;          /* defined below; the PnP thread */

ULONG WK_CDECL WkPnpBroadcast(ULONG message, ULONG change, ULONG data, ULONG reference)
{
    ULONG token;
    UCHAR event;
    (void)data; (void)reference;
    if ((message & 0xFFFF) != WK_WM_DEVICECHANGE || shutdownBegun) return 1;
    switch (change & 0xFFFF) {
    case WK_DBT_QUERYCHANGECONFIG: event = WK_PROFILE_QUERY; break;
    case WK_DBT_CONFIGCHANGED: event = WK_PROFILE_CHANGED; break;
    case WK_DBT_CONFIGCHANGECANCELED: event = WK_PROFILE_CANCELLED; break;
    default: return 1;
    }
    token = WkPlatDisable();
    if (profileCount >= PROFILE_EVENTS - 1) {
        event = WK_PROFILE_LOST;       /* the last slot says that events are missing here */
        ++profileDropped;
    }
    if (profileCount < PROFILE_EVENTS) {
        profileRing[(profileFirst + profileCount) % PROFILE_EVENTS] = event;
        ++profileCount;
    }
    if (!profileOwned) {
        profileOwned = TRUE;
        profileRequest.Kind = REQUEST_PROFILE;
        linkRequest(&profileRequest);
    }
    WkPlatRestore(token);
    WvKeSetEvent(&requestEvent, 0, FALSE);
    return 1;
}

static VOID profileRefused(PDRIVER_OBJECT driver, NTSTATUS status)
{
    plog("hardware profile query refused by driver %08lx, %08lx: not passed on", (ULONG)(ULONG_PTR)driver, status);
}

/* On the PnP thread: the events there are now, no more, so that a routine
 * that causes a broadcast each time leaves the other requests their turn. */
static VOID serveProfiles(VOID)
{
    ULONG token = WkPlatDisable(), left = profileCount, dropped = profileDropped;
    profileDropped = 0;
    WkPlatRestore(token);
    if (dropped) plog("hardware profile: %lu event(s) lost, more came than are kept", dropped);
    telling = TRUE;                    /* the shutdown waits for a routine as for a notice's */
    for (; left && !shutdownBegun; --left) {
        UCHAR event;
        token = WkPlatDisable();
        event = profileRing[profileFirst];
        profileFirst = (profileFirst + 1) % PROFILE_EVENTS;
        --profileCount;
        WkPlatRestore(token);
        WkNotifyProfile(event, profileRefused);
    }
    telling = FALSE;
    token = WkPlatDisable();
    if (!shutdownBegun) {
        if (profileCount) linkRequest(&profileRequest);
        else profileOwned = FALSE;
    }
    left = profileCount;
    WkPlatRestore(token);
    if (shutdownBegun && left) plog("hardware profile: %lu event(s) dropped by the shutdown", left);
}

/* At Init_Complete, when the platform has been chosen: Windows 3.x's SHELL
 * has neither service. */
static VOID hookProfiles(VOID)
{
    ULONG version;
    if (profileHook || shutdownBegun || !pnpThreadObject || !isWindows95()) return;
    if (!WkVxdLoaded("SHELL")) {
        plog("hardware profile changes not told: no SHELL VxD");
        return;
    }
    version = WkShellGetVersion() & 0xFFFF;
    if (version < 0x0400) {
        plog("hardware profile changes not told: SHELL is version %lx", version);
        return;
    }
    profileHook = WkShellHookBroadcast(WkSehBroadcastThunk, 0, 0);
    if (!profileHook) plog("hardware profile changes not told: SHELL refused the hook");
}

static VOID unhookProfiles(VOID)
{
    ULONG_PTR hook = profileHook;
    profileHook = 0;
    if (hook) WkShellUnhookBroadcast(hook);
}

static VOID NTAPI wakePnpForFileWorker(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    WvKeSetEvent(&requestEvent, 0, FALSE);
}

VOID WkPnpFileWorkerChanged(VOID)
{
    /* Readiness is published by a native thread. Wake the hosted thread
     * in a dispatch pass, as for a completed native file request. */
    if (initialized && isWindows95()) {
        if (pnpTraceSinks()) {
            if (WkFileWorkerStatus() == WK_FILE_WORKER_READY)
                pnpLogKey(pnpTraceSinks(), "", "", 0, "native file worker ready, VMM clock %08lx",
                    WkPlatMilliseconds());
        }
        WvKeInsertQueueDpc(&fileWorkerChanged, NULL, NULL);
    }
}

static VOID retireDeferredStart(WK_NODE *node)
{
    if (node->DeferredStart == START_UNDEFERRED) return;
    node->DeferredStart = START_UNDEFERRED;
    ++node->StartGeneration;
}

static BOOLEAN ownsStartDevnode(WK_NODE *node);

static VOID finishStart(WK_NODE *node, BOOLEAN started, BOOLEAN deferred)
{
    WK_DEVNODE devnode = node->Devnode;
    WK_CONFIGRET result = WK_CR_INVALID_API;
    unsigned long status, problem;

    if (node->State == NODE_REMOVED || node->RemoveOwed) return;
    if (!started) {
        node->StartPending = FALSE;
        node->State = NODE_FAILED;
        if (!deferred) return;
        if (devnode && WkTree->SetDevNodeProblem) {
            BOOLEAN problemFree = WkTree->GetDevNodeStatus(&status, &problem, devnode, 0)
                == WK_CR_SUCCESS && !(status & WK_DN_HAS_PROBLEM);
            result = WkTree->SetDevNodeProblem(devnode, WK_CM_PROB_FAILED_START,
                WK_CM_SET_DEVNODE_PROBLEM_NORMAL);
            if (result == WK_CR_SUCCESS && problemFree) node->StartProblemDevnode = devnode;
        }
        if (result == WK_CR_INVALID_API)
            pnpLogNode(PNP_LOG_BOTH, node, ": deferred start failed, CONFIGMG problem reporting unavailable");
        else if (result != WK_CR_SUCCESS)
            pnpLogNode(PNP_LOG_BOTH, node, ": deferred start failed, Set_DevNode_Problem returned %08lx", result);
        return;
    }

    if (!devnode || node->StartProblemDevnode != devnode || !WkTree->SetDevNodeProblem) return;
    result = WkTree->GetDevNodeStatus(&status, &problem, devnode, 0);
    if (result != WK_CR_SUCCESS) {
        pnpLogNode(PNP_LOG_BOTH, node, ": restarted, Get_DevNode_Status returned %08lx", result);
        return;
    }
    /* CONFIGMG may already have cleared or replaced the problem. */
    if ((status & WK_DN_HAS_PROBLEM) && problem == WK_CM_PROB_FAILED_START) {
        result = WkTree->SetDevNodeProblem(devnode, WK_CM_PROB_NONE,
            WK_CM_SET_DEVNODE_PROBLEM_OVERRIDE);
        if (result != WK_CR_SUCCESS) {
            pnpLogNode(PNP_LOG_BOTH, node, ": restarted, clearing start problem returned %08lx", result);
            return;
        }
    }
    node->StartProblemDevnode = 0;
}

static VOID failDeferredStart(WK_NODE *node, PCSTR reason, BOOLEAN checkOwner)
{
    ULONG generation = node->StartGeneration;
    BOOLEAN owned = checkOwner && ownsStartDevnode(node);
    if (node->StartGeneration != generation) return;
    retireDeferredStart(node);
    finishStart(node, FALSE, owned);
    pnpLogNode(PNP_LOG_BOTH, node, ": deferred start failed: %s", reason);
}

static VOID queueDeferredStarts(VOID)
{
    WK_FILE_WORKER_STATUS worker = WkFileWorkerStatus();
    WK_NODE *node;
    if (worker == WK_FILE_WORKER_PENDING) return;
    for (node = nodes; node; node = node->Next) {
        ULONG generation;
        if (node->DeferredStart != START_WAITING_FOR_WORKER) continue;
        if (node->RemoveOwed) {
            retireDeferredStart(node);
        } else if (worker == WK_FILE_WORKER_READY) {
            generation = node->StartGeneration;
            node->DeferredStart = START_REPLAY_QUEUED;
            if (!NT_SUCCESS(queueRequest(REQUEST_REPLAY_START, node, generation, NULL)) &&
                node->StartGeneration == generation)
                failDeferredStart(node, "could not queue replay", TRUE);
        } else
            failDeferredStart(node, "native worker unavailable", TRUE);
    }
}

/* Interfaces' notices wait to be told in the PnP thread. A flag, which takes
 * no memory. */
static volatile BOOLEAN noticesDue;
static VOID noticesPending(VOID)
{
    noticesDue = TRUE;
    WvKeSetEvent(&requestEvent, 0, FALSE);
}

static VOID queue(UCHAR kind, WK_NODE *node) { queueRequest(kind, node, 0, NULL); }

/* Nodes whose removal is owed (RemoveOwed): the PnP thread serves them.
 * A flag, which takes no memory. */
static volatile BOOLEAN removalsOwed;

static VOID releaseSync(WK_SYNC *sync)
{
    ULONG token = WkPlatDisable();
    LONG left = --sync->Owners;
    WkPlatRestore(token);
    if (!left) WkPoolFree(sync);
}

/* ------------------------------------------------------------------ */
/* IRPs to a stack                                                     */
/* ------------------------------------------------------------------ */

/* A Plug and Play or power IRP for the top of node's stack; the caller
 * fills the stack location, sends it with send() and frees it. NULL when
 * the node has no stack any more (a request queued before its removal). */
static PIRP pnpIrp(WK_NODE *node, UCHAR major, UCHAR minor)
{
    PDEVICE_OBJECT top;
    PIRP irp;
    PIO_STACK_LOCATION stack;
    if (!node || !node->Pdo || node->State == NODE_REMOVED) return NULL;
    top = WvIoGetAttachedDevice(node->Pdo);
    irp = WvIoAllocateIrp(top->StackSize, FALSE);
    if (!irp) return NULL;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;   /* NT's rule for PnP IRPs */
    irp->IoStatus.Information = 0;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = major;
    stack->MinorFunction = minor;
    return irp;
}

static NTSTATUS send(WK_NODE *node, PIRP irp, ULONG_PTR *information)
{
    NTSTATUS status;
    BOOLEAN trace = FALSE;
    UCHAR minor = 0;
    unsigned sinks = pnpTraceSinks();
    if (sinks) {
        PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
        trace = stack->MajorFunction == IRP_MJ_PNP;
        minor = stack->MinorFunction;
        if (trace)
            pnpLogNode(sinks, node, ": PnP IRP %u dispatch/wait enter", minor);
    }
    WkIoHoldDeletes();                 /* a device the driver deletes meanwhile keeps its memory */
    status = WkIoSendAndWait(node->Pdo, irp);
    WkIoReleaseDeletes();
    if (trace)
        pnpLogNode(sinks & pnpTraceSinks(), node, ": PnP IRP %u dispatch/wait leave %08lx", minor, status);
    if (information) *information = irp->IoStatus.Information;
    WvIoFreeIrp(irp);
    return status;
}

/* The points round a stop or removal request's names (record 0198). */
static PCSTR requestName(UCHAR minor)
{
    switch (minor) {
    case IRP_MN_QUERY_REMOVE_DEVICE: return "QUERY_REMOVE_DEVICE";
    case IRP_MN_REMOVE_DEVICE: return "REMOVE_DEVICE";
    case IRP_MN_CANCEL_REMOVE_DEVICE: return "CANCEL_REMOVE_DEVICE";
    case IRP_MN_STOP_DEVICE: return "STOP_DEVICE";
    case IRP_MN_QUERY_STOP_DEVICE: return "QUERY_STOP_DEVICE";
    case IRP_MN_CANCEL_STOP_DEVICE: return "CANCEL_STOP_DEVICE";
    case IRP_MN_SURPRISE_REMOVAL: return "SURPRISE_REMOVAL";
    }
    return "a PnP request";
}

static PCSTR powerName(UCHAR minor) { return minor == IRP_MN_QUERY_POWER ? "QUERY_POWER" : "SET_POWER"; }

static NTSTATUS simplePnp(WK_NODE *node, UCHAR minor)
{
    PIRP irp = NULL;
    NTSTATUS status;
    /* Before the IRP is made for the stack as it is: the point can wait. */
    WkHangCallBegin(requestName(minor), node->Number, NULL);
    if (minor == IRP_MN_REMOVE_DEVICE && node->HeldRemove) {
        irp = node->HeldRemove;          /* an owed removal's, taken when there was memory */
        node->HeldRemove = NULL;
    } else if (minor == IRP_MN_SURPRISE_REMOVAL && node->HeldSurprise) {
        irp = node->HeldSurprise;
        node->HeldSurprise = NULL;
    } else irp = pnpIrp(node, IRP_MJ_PNP, minor);
    status = irp ? send(node, irp, NULL) : STATUS_INSUFFICIENT_RESOURCES;
    WkHangCallEnd(requestName(minor), node->Number, NULL, status);
    return status;
}

static NTSTATUS systemPower(WK_NODE *node, SYSTEM_POWER_STATE state, POWER_ACTION action)
{
    PIRP irp;
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    WkHangCallBegin("SET_POWER", node->Number, NULL);
    irp = pnpIrp(node, IRP_MJ_POWER, IRP_MN_SET_POWER);
    if (!irp) {
        WkHangCallEnd("SET_POWER", node->Number, NULL, STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    stack = IoGetNextIrpStackLocation(irp);
    stack->Parameters.Power.Type = SystemPowerState;
    stack->Parameters.Power.State.SystemState = state;
    stack->Parameters.Power.ShutdownType = action;
    status = send(node, irp, NULL);
    WkHangCallEnd("SET_POWER", node->Number, NULL, status);
    return status;
}

static PWSTR queryId(WK_NODE *node, BUS_QUERY_ID_TYPE type)
{
    PIRP irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_ID);
    ULONG_PTR information = 0;
    if (!irp) return NULL;
    IoGetNextIrpStackLocation(irp)->Parameters.QueryId.IdType = type;
    if (!NT_SUCCESS(send(node, irp, &information))) return NULL;
    return (PWSTR)information;
}

static PWSTR queryText(WK_NODE *node)
{
    PIRP irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_TEXT);
    ULONG_PTR information = 0;
    if (!irp) return NULL;
    IoGetNextIrpStackLocation(irp)->Parameters.QueryDeviceText.DeviceTextType = DeviceTextDescription;
    IoGetNextIrpStackLocation(irp)->Parameters.QueryDeviceText.LocaleId = 0x409;
    if (!NT_SUCCESS(send(node, irp, &information))) return NULL;
    return (PWSTR)information;
}

static VOID invalidatePublication(WK_NODE *node)
{
    ++node->PublicationGeneration;
    node->ChildWorkDevnode = 0;
    node->ChildStatusDevnode = 0;
    node->ChildDevloaderLogged = FALSE;
    node->ChildRefreshRetries = 0;
    node->ChildSetupTried = FALSE;
    node->ChildSetupRearms = 0;
}

static BOOLEAN publishedChild(const WK_NODE *node, WK_DEVNODE devnode, ULONG generation)
{
    return WkTree->CallAtAppyTime && isWindows95() && !shutdownBegun && devnode &&
        node->PublicationGeneration == generation && node->Devnode == devnode && node->Pdo &&
        !pdoDeleted(node) && node->State == NODE_NEW && !node->RemoveOwed &&
        !node->StateRemoveOwed && !node->Starting && !node->StartPending &&
        node->DeferredStart == START_UNDEFERRED && !node->Driver[0] &&
        node->Parent && node->Parent->State == NODE_STARTED &&
        !node->Parent->RemoveOwed && !node->Parent->StateRemoveOwed && node->DeviceId[0];
}

typedef enum { CHILD_BINDING_ELIGIBLE, CHILD_BINDING_INSTALLED, CHILD_BINDING_UNREADABLE } WK_CHILD_BINDING;

static WK_CHILD_BINDING readChildBinding(WK_NODE *node, WK_DEVNODE devnode, char *loader, ULONG capacity)
{
    char driver[WK_NAME_CHARS];
    unsigned long bytes = sizeof(driver);
    WK_CONFIGRET result, driverResult;
    driverResult = WkTree->ReadRegistryValue(devnode, NULL, "NTMPDriver", WK_REG_SZ, driver, &bytes,
        WK_CM_REGISTRY_SOFTWARE);
    if (driverResult == WK_CR_SUCCESS || driverResult == WK_CR_BUFFER_SMALL)
        return CHILD_BINDING_INSTALLED;
    if (driverResult != WK_CR_NO_SUCH_VALUE && driverResult != WK_CR_NO_REGISTRY_HANDLE)
        return CHILD_BINDING_UNREADABLE;
    result = readDevloaderKey(devnode, WK_CM_REGISTRY_SOFTWARE, loader, capacity, TRUE);
    if (!node->ChildDevloaderLogged) {
        WK_CONFIGRET observed;
        node->ChildDevloaderLogged = TRUE;
        bytes = sizeof(driver);
        observed = WkTree->ReadRegistryValue(devnode, NULL, "DevLoader", WK_REG_SZ, driver, &bytes,
            WK_CM_REGISTRY_SOFTWARE);
        pnpLogNode(PNP_LOG_BOTH, node, ": child software DevLoader ReadRegistryValue %lx", observed);
    }
    if (result == WK_CR_SUCCESS || (result == WK_CR_DEFAULT && same(loader, "*IOS")))
        return CHILD_BINDING_INSTALLED;
    if (result == WK_CR_NO_REGISTRY_HANDLE || result == WK_CR_NO_SUCH_VALUE) {
        loader[0] = 0;
        if (result == WK_CR_NO_REGISTRY_HANDLE || driverResult == WK_CR_NO_SUCH_VALUE)
            return CHILD_BINDING_ELIGIBLE;
    }
    if (result == WK_CR_DEFAULT && driverResult == WK_CR_NO_SUCH_VALUE)
        return CHILD_BINDING_ELIGIBLE;
    return CHILD_BINDING_UNREADABLE;
}

static NTSTATUS readCapabilities(WK_NODE *node, DEVICE_CAPABILITIES *caps)
{
    PIRP irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_CAPABILITIES);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    zero(caps, sizeof(*caps));
    caps->Size = sizeof(*caps);
    caps->Version = 1;
    caps->Address = 0xffffffffUL;
    caps->UINumber = 0xffffffffUL;
    IoGetNextIrpStackLocation(irp)->Parameters.DeviceCapabilities.Capabilities = caps;
    return send(node, irp, NULL);
}

static NTSTATUS queryCapabilities(WK_NODE *node)
{
    NTSTATUS status;
    node->HaveCaps = FALSE;
    status = readCapabilities(node, &node->Capabilities);
    if (NT_SUCCESS(status)) node->HaveCaps = TRUE;
    return status;
}

static WK_CONFIGRET writeChildDescription(WK_DEVNODE devnode, PWSTR text)
{
    UNICODE_STRING description;
    char ansi[400];
    description.Buffer = text;
    description.Length = (USHORT)(wideLength(text) * sizeof(WCHAR));
    description.MaximumLength = (USHORT)(description.Length + sizeof(WCHAR));
    if (!WkUnicodeToAnsi(&description, ansi, sizeof(ansi))) return WK_CR_BUFFER_SMALL;
    return WkTree->WriteRegistryValue(devnode, NULL, "DeviceDesc", WK_REG_SZ, ansi,
        length(ansi) + 1, WK_CM_REGISTRY_HARDWARE);
}

static BOOLEAN locatesPublishedChild(const WK_NODE *node, WK_DEVNODE devnode)
{
    WK_DEVNODE found;
    return WkTree->LocateDevNode(&found, node->DeviceId, 0) == WK_CR_SUCCESS && found == devnode;
}

static BOOLEAN matchesChildId(const WK_NODE *node, WK_DEVNODE devnode)
{
    char id[sizeof(node->DeviceId)] = { 0 };
    return WkTree->GetDeviceID(devnode, id, sizeof(id), 0) == WK_CR_SUCCESS &&
        !id[sizeof(id) - 1] && same(id, node->DeviceId);
}

static PCSTR childRefreshSkip(WK_NODE *node, WK_DEVNODE devnode, ULONG generation,
    char *loader, ULONG capacity)
{
    if (node->State != NODE_NEW) return "not NODE_NEW";
    if (!publishedChild(node, devnode, generation)) return "publication inactive";
    if (!locatesPublishedChild(node, devnode)) return "devnode no longer locates";
    if (readChildBinding(node, devnode, loader, capacity) != CHILD_BINDING_ELIGIBLE) return "binding";
    if (!matchesChildId(node, devnode)) return "devnode ID changed";
    return publishedChild(node, devnode, generation) ? NULL : "publication inactive";
}

static BOOLEAN canRefreshChild(WK_NODE *node, WK_DEVNODE devnode, ULONG generation,
    char *loader, ULONG capacity)
{
    return childRefreshSkip(node, devnode, generation, loader, capacity) == NULL;
}

/* A native devloader belongs here only if its load needs the named PDO. */
static const char *const namedPdoDevloaders[] = {
    "*vcomm"
};

static BOOLEAN needsNamedPdo(const char *loader)
{
    unsigned i;
    for (i = 0; i < sizeof(namedPdoDevloaders) / sizeof(namedPdoDevloaders[0]); ++i)
        if (same(loader, namedPdoDevloaders[i])) return TRUE;
    return FALSE;
}

static PCSTR childSetupSkip(WK_NODE *node, WK_DEVNODE devnode, ULONG generation)
{
    char loader[256];
    PCSTR skip;
    if (node->ChildSetupTried) return "already tried";
    skip = childRefreshSkip(node, devnode, generation, loader, sizeof(loader));
    if (skip) return skip;
    return needsNamedPdo(loader) ? NULL : "devloader not allowlisted";
}

static BOOLEAN canSetUpChild(WK_NODE *node, WK_DEVNODE devnode, ULONG generation)
{
    return childSetupSkip(node, devnode, generation) == NULL;
}

static VOID logChildStatus(WK_NODE *node, PCSTR check, WK_CONFIGRET result,
    unsigned long status, unsigned long problem, PCSTR decision)
{
    pnpLogNode(PNP_LOG_BOTH, node, ": child %s GetDevNodeStatus %lx status %lx problem %lx%s%s",
        check, result, status, problem, decision ? ", " : "", decision ? decision : "");
}

static VOID observeChildStatus(WK_NODE *node, WK_DEVNODE devnode, ULONG generation,
    PCSTR check, PCSTR decision)
{
    unsigned long status = 0, problem = 0;
    WK_CONFIGRET result = WK_CR_INVALID_DEVNODE;
    if (node->PublicationGeneration == generation && node->Devnode == devnode &&
        locatesPublishedChild(node, devnode) && matchesChildId(node, devnode) &&
        node->PublicationGeneration == generation && node->Devnode == devnode)
        result = WkTree->GetDevNodeStatus(&status, &problem, devnode, 0);
    logChildStatus(node, check, result, status, problem, decision);
}

static VOID armChildWork(WK_NODE *node, WK_DEVNODE devnode, ULONG generation, BOOLEAN refresh)
{
    node->ChildWorkDevnode = devnode;
    node->ChildWorkGeneration = generation;
    node->ChildRefreshPending = refresh;
    node->ChildWorkAt = WkPlatMilliseconds() + CHILD_SETUP_DELAY_MS;
    childWorkDue = TRUE;
}

static BOOLEAN retryChildRefresh(WK_NODE *node, WK_DEVNODE devnode, ULONG generation)
{
    if (node->ChildRefreshRetries >= CHILD_REFRESH_ATTEMPTS - 1) return FALSE;
    ++node->ChildRefreshRetries;
    armChildWork(node, devnode, generation, TRUE);
    return TRUE;
}

static NTSTATUS refreshChildProperties(WK_NODE *node, ULONG generation)
{
    WK_DEVNODE devnode = node->Devnode;
    char loader[256];
    PWSTR text;
    DEVICE_CAPABILITIES caps;
    NTSTATUS status;
    if (!canRefreshChild(node, devnode, generation, loader, sizeof(loader))) return STATUS_NO_SUCH_DEVICE;
    text = queryText(node);
    if (!canRefreshChild(node, devnode, generation, loader, sizeof(loader))) {
        WkPoolFree(text);
        return STATUS_NO_SUCH_DEVICE;
    }
    if (!text && node->ChildRefreshRetries && retryChildRefresh(node, devnode, generation))
        return STATUS_UNSUCCESSFUL;
    status = readCapabilities(node, &caps);
    pnpLogNode(PNP_LOG_BOTH, node, ": published child QUERY_CAPABILITIES %08lx", status);
    if (!canRefreshChild(node, devnode, generation, loader, sizeof(loader))) {
        WkPoolFree(text);
        return STATUS_NO_SUCH_DEVICE;
    }
    if (text) {
        PCWSTR old = node->Description, current = text;
        while (old && *old && *old == *current) {
            ++old;
            ++current;
        }
        if (!old || *old != *current) {
            WK_CONFIGRET result = writeChildDescription(devnode, text);
            pnpLogNode(PNP_LOG_BOTH, node, ": published child DeviceDesc write %lx", result);
            if (!publishedChild(node, devnode, generation)) {
                WkPoolFree(text);
                return STATUS_NO_SUCH_DEVICE;
            }
            if (result == WK_CR_SUCCESS) {
                WkPoolFree(node->Description);
                node->Description = text;
                text = NULL;
            } else if (retryChildRefresh(node, devnode, generation)) {
                WkPoolFree(text);
                return STATUS_UNSUCCESSFUL;
            }
            /* The text IRP already gave the PDO a chance to name itself. */
        }
    }
    WkPoolFree(text);
    if (NT_SUCCESS(status)) {
        node->Capabilities = caps;
        node->HaveCaps = TRUE;
    }
    if (!node->ChildSetupTried && needsNamedPdo(loader))
        armChildWork(node, devnode, generation, FALSE);
    else
        observeChildStatus(node, devnode, generation, "property refresh",
            node->ChildSetupTried ? "skipped: already tried" : "skipped: devloader not allowlisted");
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Images                                                              */
/* ------------------------------------------------------------------ */

static const char *fileBasename(const char *path)
{
    const char *name = path;
    for (; *path; ++path)
        if (*path == '\\' || *path == '/' || *path == ':') name = path + 1;
    return name;
}

static VOID noteMissing(PVOID context, const char *module, const char *name)
{
    (void)context;
    plogPair(("missing import %s!%s", module, name),
        ("missing import %s!%s", fileBasename(module), name));
}

/* An image mapped and not to be run: kept in the list with its status, so
 * that it is not read again, and its range and pages given back. */
static WK_IMAGE *refuse(WK_IMAGE *image, NTSTATUS status)
{
    if (image->Driver) WkXpDropReinit(image->Driver);
    WkLoaderUnmap(image->Pages);
    image->Base = NULL;
    image->Pages = 0;
    image->Size = 0;
    image->EntryStatus = status;
    return image;
}

static BOOLEAN validDriverBinding(const char *driver)
{
    ULONG i, separators = 0;
    /* <class>\<instance>: one separator, neither part empty. */
    for (i = 0; driver[i]; ++i) {
        if ((unsigned char)driver[i] < ' ' || driver[i] == '/' || driver[i] == ':' ||
                (driver[i] == '.' && driver[i + 1] == '.'))
            return FALSE;
        if (driver[i] == '\\') {
            if (!i || separators++ || !driver[i + 1]) return FALSE;
        }
    }
    return separators != 0;
}

/* The Windows 95 DDK names Enum\<device ID> as the instance key. At
 * Init_Complete retail CONFIGMG can report Driver missing even though
 * that value is in this key (record 0051). Open only the existing key.
 * Strict (the WdmLevel's lookup, record 0123, section 3.5): a device ID
 * that cannot be read or a Driver value that names no key is a failure
 * (WK_ERROR_GEN_FAILURE), not an absence. */
static LONG readEnumDriverAs(WK_NODE *node, char *driver, ULONG size, BOOLEAN strict)
{
    char path[sizeof(node->DeviceId) + sizeof("Enum\\") - 1] = "Enum\\";
    WK_HKEY key;
    ULONG type = 0, bytes = size;
    LONG error;
    char *id = path + sizeof("Enum\\") - 1;

    if (cmStartResult(node->DeviceId, node->Number, "Enum recovery: CM_Get_Device_ID",
            WkTree->GetDeviceID(node->Devnode, id, sizeof(node->DeviceId), 0)) != WK_CR_SUCCESS || !id[0])
        return strict ? WK_ERROR_GEN_FAILURE : WK_ERROR_FILE_NOT_FOUND;
    path[sizeof(path) - 1] = 0;
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    plogTracePair(("%s: Enum recovery: RegOpenKey %s %08lx", node->DeviceId, path, (ULONG)error),
        ("stack %lu: Enum recovery: RegOpenKey %08lx", node->Number, (ULONG)error));
    if (error != WK_ERROR_SUCCESS) return error;
    error = WkPlatRegQueryValue(key, "Driver", &type, driver, &bytes);
    if (pnpTraceSinks()) {
        pnpLogNode(pnpTraceSinks(), node, ": Enum recovery: RegQueryValue Driver %08lx type %lu bytes %lu",
            (ULONG)error, type, bytes);
    }
    WkPlatRegCloseKey(key);
    if (error != WK_ERROR_SUCCESS) return error;
    return type == WK_REG_SZ && bytes > 1 && bytes <= size && driver[bytes - 1] == 0 &&
        length(driver) == bytes - 1 && validDriverBinding(driver) ? WK_ERROR_SUCCESS :
        strict ? WK_ERROR_GEN_FAILURE : WK_ERROR_FILE_NOT_FOUND;
}

static LONG readEnumDriver(WK_NODE *node, char *driver, ULONG size)
{
    return readEnumDriverAs(node, driver, size, FALSE);
}

/* The property lookup has no earlier software-key result to reuse. */
static LONG readDriverBinding(WK_NODE *node, char *driver, ULONG size, const WK_CONFIGRET *keyResult)
{
    unsigned long bytes = size;
    WK_CONFIGRET result;
    driver[0] = 0;
    result = cmStartResult(node->DeviceId, node->Number, "CM_Read_Registry_Value Driver",
        WkTree->ReadRegistryValue(node->Devnode, NULL, "Driver", WK_REG_SZ, driver, &bytes, WK_CM_REGISTRY_HARDWARE));
    if (result == WK_CR_SUCCESS) {
        driver[size - 1] = 0;
        return WK_ERROR_SUCCESS;
    }
    pnpLogNode(PNP_LOG_BOTH, node, ": software key: CM_Read_Registry_Value Driver %08lx", (ULONG)result);
    if (!WkTree->DeviceFilters || result != WK_CR_NO_SUCH_VALUE) return WK_ERROR_FILE_NOT_FOUND;
    if (!keyResult) {
        char key[200];
        if (cmStartResult(node->DeviceId, node->Number, "Driver property: CM_Get_DevNode_Key software",
                WkTree->GetDevNodeKey(node->Devnode, NULL, key, sizeof(key), WK_CM_REGISTRY_SOFTWARE))
                != WK_CR_NO_REGISTRY_HANDLE)
            return WK_ERROR_FILE_NOT_FOUND;
    } else if (*keyResult != WK_CR_NO_REGISTRY_HANDLE) {
        return WK_ERROR_FILE_NOT_FOUND;
    }
    return readEnumDriver(node, driver, size);
}

/* The devnode's software key, relative to HKEY_LOCAL_MACHINE. The
 * fallback looks up the existing Driver link on the Windows 95 tree. */
static LONG softwareKey(WK_NODE *node, char *key, ULONG size)
{
    char driver[100];
    WK_CONFIGRET keyResult;
    LONG error;
    if (!node->Devnode) {
        pnpLogNode(PNP_LOG_BOTH, node, ": software key: no devnode");
        return WK_ERROR_FILE_NOT_FOUND;
    }
    keyResult = cmStartResult(node->DeviceId, node->Number, "CM_Get_DevNode_Key software",
        WkTree->GetDevNodeKey(node->Devnode, NULL, key, size, WK_CM_REGISTRY_SOFTWARE));
    if (keyResult == WK_CR_SUCCESS) {
        key[size - 1] = 0;
        return WK_ERROR_SUCCESS;
    }
    pnpLogNode(PNP_LOG_BOTH, node, ": software key: CM_Get_DevNode_Key %08lx", (ULONG)keyResult);
    if (!WkTree->DeviceFilters) return WK_ERROR_FILE_NOT_FOUND;
    error = readDriverBinding(node, driver, sizeof(driver), &keyResult);
    if (error != WK_ERROR_SUCCESS) return error;
    if (!validDriverBinding(driver)) {
        plogPair(("%s: software key: Driver value \"%s\" is not <class>\\<instance>", node->DeviceId, driver),
            ("stack %lu: software key: Driver value is not <class>\\<instance>", node->Number));
        return WK_ERROR_FILE_NOT_FOUND;
    }
    key[0] = 0;
    append(key, size, "System\\CurrentControlSet\\Services\\Class\\");
    append(key, size, driver);
    return WK_ERROR_SUCCESS;
}

/* The software key for a WdmLevel read (record 0123, section 3.5): as
 * softwareKey, but only a confirmed absence reads as no key: no devnode, no
 * Driver binding (CONFIGMG's CR_NO_SUCH_VALUE, or no Driver in Enum on the
 * retail fallback). A binding CONFIGMG cannot read, or one that names no
 * key, is the registry's failure, not an absence. */
static LONG levelKey(WK_NODE *node, char *key, ULONG size)
{
    char driver[100];
    unsigned long bytes = sizeof(driver);
    WK_CONFIGRET keyResult, result;
    LONG error;
    if (!node->Devnode) return WK_ERROR_FILE_NOT_FOUND;
    keyResult = WkTree->GetDevNodeKey(node->Devnode, NULL, key, size, WK_CM_REGISTRY_SOFTWARE);
    if (keyResult == WK_CR_SUCCESS) {
        key[size - 1] = 0;
        return WK_ERROR_SUCCESS;
    }
    driver[0] = 0;
    result = WkTree->ReadRegistryValue(node->Devnode, NULL, "Driver", WK_REG_SZ, driver, &bytes, WK_CM_REGISTRY_HARDWARE);
    if (result == WK_CR_SUCCESS) {
        driver[sizeof(driver) - 1] = 0;
    } else if (result != WK_CR_NO_SUCH_VALUE) {
        pnpLogNode(PNP_LOG_BOTH, node, ": WdmLevel key: CM_Read_Registry_Value Driver %08lx", (ULONG)result);
        return WK_ERROR_GEN_FAILURE;
    } else if (keyResult != WK_CR_NO_REGISTRY_HANDLE || !WkTree->DeviceFilters) {
        return WK_ERROR_FILE_NOT_FOUND;
    } else {
        error = readEnumDriverAs(node, driver, sizeof(driver), TRUE);
        if (error == WK_ERROR_PATH_NOT_FOUND) error = WK_ERROR_FILE_NOT_FOUND;
        /* A binding too long for any key: a failure, never the WdmLevel's
         * own length error, which imageLevelOf ignores. */
        if (error == WK_ERROR_MORE_DATA) error = WK_ERROR_GEN_FAILURE;
        if (error != WK_ERROR_SUCCESS) return error;
        driver[sizeof(driver) - 1] = 0;
    }
    if (!validDriverBinding(driver)) return WK_ERROR_GEN_FAILURE;
    key[0] = 0;
    append(key, size, "System\\CurrentControlSet\\Services\\Class\\");
    append(key, size, driver);
    return WK_ERROR_SUCCESS;
}

static WK_IMAGE *findImage(const char *fileName)
{
    WK_IMAGE *image;
    for (image = images; image; image = image->Next)
        if (same(image->File, fileName)) return image;
    return NULL;
}

/* The REG_DWORD WdmLevel of a software key: WK_ERROR_FILE_NOT_FOUND when
 * the key or the value is absent, the registry's own answer when it cannot
 * be read, WK_ERROR_SUCCESS with the value's type and length otherwise. */
static LONG readWdmLevel(const char *key, PULONG type, PULONG value, PULONG bytes)
{
    WK_HKEY handle;
    LONG error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, key, &handle);
    if (error == WK_ERROR_PATH_NOT_FOUND) return WK_ERROR_FILE_NOT_FOUND;
    if (error != WK_ERROR_SUCCESS) return error;
    *type = 0;
    *bytes = sizeof(*value);
    error = WkPlatRegQueryValue(handle, "WdmLevel", type, value, bytes);
    WkPlatRegCloseKey(handle);
    return error;
}

/* Record 0123, section 3.5 (record 0006, section 3, on the VMM backend): the
 * lower level a driver is told, from the REG_DWORD WdmLevel of the software
 * key of the devnode that loads its image, read once at that load; 0 when
 * there is none or it is not honoured, logged either way when present. A
 * value the registry cannot give is not taken as absent: the image is not
 * loaded, so that a driver is never told the host's level by a failed read
 * (rdcuxhci.sys, told 6.00, reads a page Windows 95 does not have). */
static LONG imageLevelOf(WK_NODE *node, const char *fileName, PULONG level)
{
    char key[200];
    ULONG value = 0, type = 0, bytes = sizeof(value);
    LONG error;
    *level = 0;
    if (!WkPlat31IsWindows95() || WkIoReportedLevel() <= 0x100) return WK_ERROR_SUCCESS;
    error = levelKey(node, key, sizeof(key));
    if (error == WK_ERROR_SUCCESS) error = readWdmLevel(key, &type, &value, &bytes);
    if (error == WK_ERROR_FILE_NOT_FOUND) return WK_ERROR_SUCCESS;
    /* REG_DWORD, or the four-byte REG_BINARY a Windows 95 INF writes for
     * one (its AddReg has no DWORD type; record 0111, rule W10). */
    if (error == WK_ERROR_MORE_DATA || (error == WK_ERROR_SUCCESS && ((type != 4 && type != 3) || bytes != sizeof(value)))) {
        pnpLogKey(PNP_LOG_BOTH, fileName, fileBasename(fileName), 0, ": WdmLevel is not a four-byte REG_DWORD or REG_BINARY: ignored");
        return WK_ERROR_SUCCESS;
    }
    if (error != WK_ERROR_SUCCESS) {
        pnpLogKey(PNP_LOG_BOTH, fileName, fileBasename(fileName), 0, ": WdmLevel cannot be read (error %ld): not loaded",
            error);
        return error;
    }
    *level = WkIoImageLevel(value, WkIoReportedLevel());
    if (*level) pnpLogKey(PNP_LOG_BOTH, fileName, fileBasename(fileName), 0, ": told WDM %lx by its WdmLevel (the host reports %lx)",
        *level, WkIoReportedLevel());
    else pnpLogKey(PNP_LOG_BOTH, fileName, fileBasename(fileName), 0, ": WdmLevel %lx is not a level below %lx: ignored",
        value, WkIoReportedLevel());
    return WK_ERROR_SUCCESS;
}

/* Bound the temporary file buffer separately from the mapped image.
 * The Route A Realtek image is 9,730,040 bytes on disk (record 0122). */
#define WK_PNP_MAX_FILE_BYTES (16UL * 1024 * 1024)

static WK_IMAGE *loadImage(WK_NODE *node, const char *fileName, BOOLEAN function)
{
    static const char *folders[] = { "SYSTEM32\\DRIVERS\\", "SYSTEM\\" };
    WK_IMAGE *image;
    char path[260];
    ULONG file = 0, size = 0, imports = 0, missing = 0, f, done;
    unsigned long where = 0;
    int exceptions;
    PUCHAR bytes;
    PVOID entry = NULL;
    NTSTATUS status;
    const char *logName = fileBasename(fileName);
    ULONG level = 0;
    /* An export driver of an aliased pair (RDCCNG.SYS, and the cng.sys it
     * answers for; wkalias.h, design record 0116) is linked to imports
     * alone, by the library loader, so that both names keep one provider:
     * it is never started as a device's driver. */
    {
        /* The file name itself, after any folder the value names. */
        const char *base = fileName, *p;
        for (p = fileName; *p; ++p) if (*p == '\\' || *p == '/' || *p == ':') base = p + 1;
        if (WkAliasPartner(base)) {
            pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, " is an export driver, linked to imports alone: not loaded as a driver");
            return NULL;
        }
    }
    /* The devnode's value is its function driver's; a filter, which other
     * devnodes may share, keeps the host's answer. */
    if (function && imageLevelOf(node, fileName, &level) != WK_ERROR_SUCCESS) return NULL;
    image = findImage(fileName);
    if (image) {
        /* One image, one binding: a second use that asks for another level
         * is refused rather than given the first use's answer. */
        if (image->Level != level) {
            pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": bound to WDM level %lx at its first load, asked for %lx here: not shared",
                image->Level ? image->Level : WkIoReportedLevel(), level ? level : WkIoReportedLevel());
            return NULL;
        }
        return image;
    }
    for (f = 0; f < 2 && !file; ++f) {
        path[0] = 0;
        append(path, sizeof(path), WkWindowsDirectory());
        append(path, sizeof(path), folders[f]);
        append(path, sizeof(path), fileName);
        file = WkImageFileOpen(path);
    }
    if (!file) {
        pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, " not found under SYSTEM32\\DRIVERS or SYSTEM");
        return NULL;
    }
    plogPair(("loading %s", path),
        ("loading %s", logName));
    size = WkImageFileSize(file);
    bytes = size && size <= WK_PNP_MAX_FILE_BYTES ? WkPoolAllocate(size) : NULL;
    for (done = 0; bytes && done < size; ) {
        ULONG n = WkImageFileRead(file, done, bytes + done, size - done > 32768 ? 32768 : size - done);
        if (!n) break;
        done += n;
    }
    WkImageFileClose(file);
    if (!bytes || done != size) {
        pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": read %lu of %lu bytes", done, size);
        WkPoolFree(bytes);
        return NULL;
    }
    image = WkPoolAllocate(sizeof(*image));
    if (!image) {
        WkPoolFree(bytes);
        return NULL;
    }
    copy(image->File, fileName, length(fileName) + 1);
    image->Level = level;
    WkLoaderSetImageLevel(level);
    status = WkLoaderMap(path, bytes, size, &image->Base, &image->Pages, &image->Size, &entry,
        &imports, &missing, noteMissing, NULL);
    WkLoaderSetImageLevel(0);
    exceptions = WkSehScan(bytes, size, &where);
    WkPoolFree(bytes);
    plogPair(("%s: map status %08lx, %lu bytes at %p, %lu imports, %lu missing",
        fileName, status, image->Size, image->Base, imports, missing),
        ("%s: map status %08lx, %lu bytes, %lu imports, %lu missing", logName, status, image->Size, imports, missing));
    image->Next = images;
    images = image;
    /* With the check narrowed (record 0007, section 4, step 8): an image is
     * run only once its own range is installed, since a routine of another
     * image's may call it inside its __try; one with structured exceptions
     * is served by the chain; one the check cannot look through is still
     * refused. */
    if (NT_SUCCESS(status) && !missing && WkSehNarrowed()) {
        if (!WkSehIsCovered(image->Pages)) {
            pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": not run: its range of structured exceptions is not installed");
            return refuse(image, STATUS_NOT_SUPPORTED);
        }
        if (exceptions == WK_SEH_STORES || exceptions == WK_SEH_TABLE) {
            pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": %s at %08lx; run, the chain of structured exceptions serves it",
                exceptions == WK_SEH_STORES ? "uses structured exceptions, a store at FS:[0]"
                : "uses structured exceptions, a table of handlers", where);
            exceptions = WK_SEH_NONE;
        }
    }
    /* Not run: its first __try would write the interrupt vectors. Allowed by
     * name for a driver whose handlers are known not to be reached (record
     * 0007, section 3). With the check narrowed only an image the check
     * cannot look through reaches here, and is refused whatever its key says. */
    if (NT_SUCCESS(status) && !missing && exceptions != WK_SEH_NONE && WkSehNarrowed()) {
        pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": cannot be looked through for structured exceptions at %08lx; not loaded",
            where);
        return refuse(image, STATUS_NOT_SUPPORTED);
    }
    if (NT_SUCCESS(status) && !missing && exceptions != WK_SEH_NONE) {
        char allow[8] = "";
        unsigned long bytesRead = sizeof(allow);
        BOOLEAN allowed = cmStartResult(node->DeviceId, node->Number, "CM_Read_Registry_Value AllowExceptions",
            WkTree->ReadRegistryValue(node->Devnode, NULL, "AllowExceptions", WK_REG_SZ, allow, &bytesRead,
                WK_CM_REGISTRY_SOFTWARE)) == WK_CR_SUCCESS && bytesRead <= 2 && allow[0] == '1' && !allow[1];   /* exactly "1" */
        pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": %s at %08lx; %s",
            exceptions == WK_SEH_STORES ? "uses structured exceptions, a store at FS:[0]"
            : exceptions == WK_SEH_TABLE ? "uses structured exceptions, a table of handlers"
            : "cannot be looked through for structured exceptions", where, allowed ? "allowed by AllowExceptions" : "not loaded, AllowExceptions is not set");
        if (!allowed) return refuse(image, STATUS_NOT_SUPPORTED);
    }
    if (!NT_SUCCESS(status)) {
        image->EntryStatus = status;
        return image;
    }
    if (missing) return refuse(image, STATUS_PROCEDURE_NOT_FOUND);
    {
        WCHAR name[WK_NAME_CHARS + 8];
        static const char prefix[] = "\\Driver\\";
        ULONG i, n = 0;
        for (i = 0; prefix[i]; ++i) name[n++] = (WCHAR)prefix[i];
        for (i = 0; fileName[i] && fileName[i] != '.' && n < WK_NAME_CHARS + 6; ++i)
            name[n++] = (WCHAR)fileName[i];
        name[n] = 0;
        image->Driver = WkIoCreateDriver(name);
    }
    if (!image->Driver) return refuse(image, STATUS_INSUFFICIENT_RESOURCES);
    image->Driver->DriverStart = image->Base;
    image->Driver->DriverSize = image->Size;
    image->Driver->DriverInit = (PDRIVER_INITIALIZE)entry;
    /* The devnode's software key in the form Windows 98's NTKERN gives it,
     * relative to HKEY_LOCAL_MACHINE with no \Registry prefix: drivers that
     * tell Windows 9x from NT read it so (record 0004, sections 3.8, 3.15). */
    {
        char key[200];
        char full[240];
        full[0] = 0;
        key[0] = 0;
        if (softwareKey(node, key, sizeof(key)) == WK_ERROR_SUCCESS)
            append(full, sizeof(full), key);
        else
            append(full, sizeof(full), "System\\CurrentControlSet\\Services\\WinWdm");
        image->RegistryPath.Buffer = widen(full);
        image->RegistryPath.Length = (USHORT)(length(full) * sizeof(WCHAR));
        image->RegistryPath.MaximumLength = (USHORT)(image->RegistryPath.Length + sizeof(WCHAR));
        plogPair(("%s: DriverEntry with %s", fileName, full),
            ("%s: DriverEntry with registry path of %u bytes", logName, (unsigned)image->RegistryPath.Length));
    }
    WkHangCallBegin("DriverEntry", 0, logName);
    image->EntryStatus = WkXpRunDriverEntry((PDRIVER_INITIALIZE)entry, image->Driver, &image->RegistryPath);
    WkHangCallEnd("DriverEntry", 0, logName, image->EntryStatus);
    if (!NT_SUCCESS(image->EntryStatus)) WkXpDropReinit(image->Driver);
    pnpLogKey(PNP_LOG_BOTH, fileName, logName, 0, ": DriverEntry returned %08lx", image->EntryStatus);
    return image;
}

/* ------------------------------------------------------------------ */
/* The PDO stage 2 gives a devnode CONFIGMG owns                        */
/* ------------------------------------------------------------------ */

static VOID resolvePciPath(WK_NODE *node)
{
    ULONG path[WK_PNP_PCI_PATH_MAX], count, i, bus, device, function, vendor, product;
    ULONG token;
    UCHAR id[4], header, buses[3], lastBus = 0xff;
    PCSTR failure;

    if (!WkPnpParsePciPath(node->DeviceId, path, WK_PNP_PCI_PATH_MAX, &count)) return;
    node->PciPath = TRUE;

    bus = path[count - 1];
    for (i = count - 2; i > 0; --i) {
        device = path[i] >> 3;
        function = path[i] & 7;
        failure = "bridge not present";
        if (WkPciRead(bus, device, function, 0, id, 2) != 2 ||
            (id[0] == 0xff && id[1] == 0xff) || (id[0] == 0 && id[1] == 0)) goto done;

        /* Type 1 header, PCI-to-PCI Bridge Architecture Specification (record 0174). */
        failure = "not a PCI-to-PCI bridge";
        if (WkPciRead(bus, device, function, 0x0e, &header, 1) != 1 ||
            (header & 0x7f) != 1) goto done;
        failure = "bridge bus numbers unreadable";
        if (WkPciRead(bus, device, function, 0x18, buses, sizeof(buses)) != sizeof(buses)) goto done;
        failure = "invalid primary bus";
        if ((ULONG)buses[0] != bus) goto done;
        failure = "invalid secondary bus";
        if ((ULONG)buses[1] <= bus) goto done;
        failure = "invalid subordinate bus";
        if (buses[2] < buses[1]) goto done;
        /* Each hop increases the bus number, so only the ancestor upper
         * bounds can rule out a secondary bus here. */
        failure = "secondary bus outside ancestor bridge range";
        if (buses[1] > lastBus) goto done;
        if (buses[2] < lastBus) lastBus = buses[2];
        bus = buses[1];
    }

    device = path[0] >> 3;
    function = path[0] & 7;
    failure = "invalid leaf device id";
    if (!WkPnpParsePciHardwareId(node->DeviceId, &vendor, &product)) goto done;
    failure = "leaf configuration unreadable";
    if (WkPciRead(bus, device, function, 0, id, sizeof(id)) != sizeof(id)) goto done;
    failure = "leaf id mismatch";
    if (((ULONG)id[0] | ((ULONG)id[1] << 8)) != vendor ||
        ((ULONG)id[2] | ((ULONG)id[3] << 8)) != product) goto done;

    failure = NULL;

done:
    token = WkPlatDisable();
    if (failure) node->PciKnown = FALSE;
    node->Bus = failure ? 0 : bus;
    node->Device = failure ? 0 : device;
    node->Function = failure ? 0 : function;
    if (!failure) node->PciKnown = TRUE;
    WkPlatRestore(token);
    if (failure)
        pnpLogNode(PNP_LOG_BOTH, node, ": PCI path at %02lx:%02lx.%lx: %s", bus, device, function, failure);
    else
        pnpLogNode(PNP_LOG_BOTH, node, ": PCI path resolved to %02lx:%02lx.%lx", bus, device, function);
}

static ULONG NTAPI busGetData(PVOID context, ULONG type, PVOID buffer, ULONG offset, ULONG bytes)
{
    WK_NODE *node = context;
    ULONG bus, device, function;
    if (type != PCI_WHICHSPACE_CONFIG || !pciLocation(node, &bus, &device, &function)) return 0;
    return WkPciRead(bus, device, function, offset, buffer, bytes);
}

static ULONG NTAPI busSetData(PVOID context, ULONG type, PVOID buffer, ULONG offset, ULONG bytes)
{
    WK_NODE *node = context;
    ULONG bus, device, function;
    if (type != PCI_WHICHSPACE_CONFIG || !pciLocation(node, &bus, &device, &function)) return 0;
    return WkPciWrite(bus, device, function, offset, buffer, bytes);
}

static BOOLEAN NTAPI busTranslate(PVOID context, PHYSICAL_ADDRESS address, ULONG bytes, PULONG space, PPHYSICAL_ADDRESS translated)
{
    (void)context; (void)bytes; (void)space;
    *translated = address;             /* the PC's buses map one to one */
    return TRUE;
}

static PDMA_ADAPTER NTAPI busDmaAdapter(PVOID context, PDEVICE_DESCRIPTION description, PULONG registers)
{
    WK_NODE *node = context;
    return WvIoGetDmaAdapter(node->Pdo, description, registers);
}

static VOID NTAPI busReference(PVOID context) { (void)context; }

static PWSTR pciIds(WK_NODE *node, BOOLEAN hardware)
{
    UCHAR config[64];
    ULONG chars, bus, device, function;
    PWSTR ids;
    if (!pciLocation(node, &bus, &device, &function) ||
        WkPciRead(bus, device, function, 0, config, sizeof(config)) != sizeof(config))
        return NULL;
    chars = WkPnpPciIds(config, hardware, NULL, 0);
    ids = WkPoolAllocate(chars * sizeof(WCHAR));
    if (ids) WkPnpPciIds(config, hardware, ids, chars);
    return ids;
}

static PWSTR copyWide(PCWSTR source, ULONG chars)
{
    PWSTR w = WkPoolAllocate(chars * sizeof(WCHAR));
    if (w) copy(w, source, chars * sizeof(WCHAR));
    return w;
}

static NTSTATUS completePdo(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI pdoPnp(PDEVICE_OBJECT pdo, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    WK_NODE *node = WkIoExtra(pdo)->PnpNode;
    NTSTATUS status = irp->IoStatus.Status;
    ULONG_PTR information = irp->IoStatus.Information;
    ULONG pciBus, device, function;
    switch (stack->MinorFunction) {
    case IRP_MN_START_DEVICE:
        /* Memory, I/O and bus mastering on, as NT's PCI driver leaves a
         * started function. */
        if (pciLocation(node, &pciBus, &device, &function)) {
            USHORT command = 0;
            WkPciRead(pciBus, device, function, 4, &command, 2);
            command |= 7;
            WkPciWrite(pciBus, device, function, 4, &command, 2);
        }
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_STOP_DEVICE: case IRP_MN_STOP_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE: case IRP_MN_CANCEL_REMOVE_DEVICE: case IRP_MN_REMOVE_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_CAPABILITIES: {
        PDEVICE_CAPABILITIES c = stack->Parameters.DeviceCapabilities.Capabilities;
        ULONG i;
        c->DeviceD1 = c->DeviceD2 = FALSE;
        c->LockSupported = c->EjectSupported = c->Removable = c->DockDevice = FALSE;
        c->UniqueID = FALSE;
        c->SilentInstall = TRUE;
        c->SurpriseRemovalOK = FALSE;
        c->Address = pciLocation(node, &pciBus, &device, &function) ? (device << 16) | function : 0xffffffffUL;
        c->UINumber = 0xffffffffUL;
        for (i = 0; i < PowerSystemMaximum; ++i) c->DeviceState[i] = PowerDeviceD3;
        c->DeviceState[PowerSystemWorking] = PowerDeviceD0;
        c->SystemWake = PowerSystemUnspecified;
        c->DeviceWake = PowerDeviceUnspecified;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_ID: {
        PWSTR id = NULL;
        switch (stack->Parameters.QueryId.IdType) {
        case BusQueryDeviceID: {
            PWSTR hardware = pciIds(node, TRUE);
            if (hardware) { id = copyWide(hardware, wideLength(hardware) + 1); WkPoolFree(hardware); }
            break;
        }
        case BusQueryInstanceID: {
            char text[8];
            text[0] = '0';
            text[1] = 0;
            if (pciLocation(node, &pciBus, &device, &function)) {
                text[0] = "0123456789ABCDEF"[(pciBus >> 4) & 15];
                text[1] = "0123456789ABCDEF"[pciBus & 15];
                text[2] = "0123456789ABCDEF"[(device >> 4) & 15];
                text[3] = "0123456789ABCDEF"[device & 15];
                text[4] = "0123456789ABCDEF"[function & 15];
                text[5] = 0;
            }
            id = widen(text);
            break;
        }
        case BusQueryHardwareIDs: id = pciIds(node, TRUE); break;
        case BusQueryCompatibleIDs: id = pciIds(node, FALSE); break;
        default: break;
        }
        if (id) { status = STATUS_SUCCESS; information = (ULONG_PTR)id; }
        break;
    }
    case IRP_MN_QUERY_DEVICE_TEXT:
        if (stack->Parameters.QueryDeviceText.DeviceTextType == DeviceTextDescription && node->Description) {
            information = (ULONG_PTR)copyWide(node->Description, wideLength(node->Description) + 1);
            status = information ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
        }
        break;
    case IRP_MN_QUERY_RESOURCES: {
        ULONG bytes = WkPnpBuildResources(&node->Config, node->Bus, FALSE, NULL, 0);
        PCM_RESOURCE_LIST list = bytes ? WkPoolAllocate(bytes) : NULL;
        if (list) {
            WkPnpBuildResources(&node->Config, node->Bus, FALSE, list, bytes);
            status = STATUS_SUCCESS;
            information = (ULONG_PTR)list;
        } else if (!bytes) status = STATUS_SUCCESS, information = 0;
        break;
    }
    case IRP_MN_QUERY_RESOURCE_REQUIREMENTS: {
        ULONG slot = (node->Device & 31) | ((node->Function & 7) << 5);
        ULONG bytes = WkPnpBuildRequirements(&node->Config, node->Bus, slot, NULL, 0);
        PIO_RESOURCE_REQUIREMENTS_LIST list = WkPoolAllocate(bytes);
        if (list) {
            WkPnpBuildRequirements(&node->Config, node->Bus, slot, list, bytes);
            status = STATUS_SUCCESS;
            information = (ULONG_PTR)list;
        }
        break;
    }
    case IRP_MN_FILTER_RESOURCE_REQUIREMENTS:
        break;                         /* the bus driver passes the list as it is */
    case IRP_MN_QUERY_BUS_INFORMATION: {
        PPNP_BUS_INFORMATION info = WkPoolAllocate(sizeof(*info));
        if (info) {
            info->BusTypeGuid = busTypePci;
            info->LegacyBusType = PCIBus;
            info->BusNumber = node->Bus;
            status = STATUS_SUCCESS;
            information = (ULONG_PTR)info;
        }
        break;
    }
    case IRP_MN_READ_CONFIG: case IRP_MN_WRITE_CONFIG:
        if (stack->Parameters.ReadWriteConfig.WhichSpace == PCI_WHICHSPACE_CONFIG &&
            pciLocation(node, &pciBus, &device, &function)) {
            information = stack->MinorFunction == IRP_MN_READ_CONFIG
                ? WkPciRead(pciBus, device, function, stack->Parameters.ReadWriteConfig.Offset,
                    stack->Parameters.ReadWriteConfig.Buffer, stack->Parameters.ReadWriteConfig.Length)
                : WkPciWrite(pciBus, device, function, stack->Parameters.ReadWriteConfig.Offset,
                    stack->Parameters.ReadWriteConfig.Buffer, stack->Parameters.ReadWriteConfig.Length);
            status = information == stack->Parameters.ReadWriteConfig.Length ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
        } else status = STATUS_INVALID_PARAMETER;
        break;
    case IRP_MN_QUERY_INTERFACE: {
        const GUID *type = stack->Parameters.QueryInterface.InterfaceType;
        if (type && sameGuid(type, &busInterfaceStandard) &&
            stack->Parameters.QueryInterface.Size >= sizeof(BUS_INTERFACE_STANDARD)) {
            PBUS_INTERFACE_STANDARD bus = (PBUS_INTERFACE_STANDARD)stack->Parameters.QueryInterface.Interface;
            bus->Size = sizeof(*bus);
            bus->Version = 1;
            bus->Context = node;
            bus->InterfaceReference = busReference;
            bus->InterfaceDereference = busReference;
            bus->TranslateBusAddress = busTranslate;
            bus->GetDmaAdapter = busDmaAdapter;
            bus->SetBusData = busSetData;
            bus->GetBusData = busGetData;
            status = STATUS_SUCCESS;
        }
        break;
    }
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (stack->Parameters.QueryDeviceRelations.Type == TargetDeviceRelation) {
            PDEVICE_RELATIONS relations = WkPoolAllocate(sizeof(DEVICE_RELATIONS));
            if (relations) {
                relations->Count = 1;
                relations->Objects[0] = pdo;
                WkObjectReference(pdo);
                status = STATUS_SUCCESS;
                information = (ULONG_PTR)relations;
            }
        }
        break;
    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        status = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    return completePdo(irp, status, information);
}

static NTSTATUS NTAPI pdoPower(PDEVICE_OBJECT pdo, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = irp->IoStatus.Status;
    /* A stack that sends its own PDO D1 to D3 after the shutdown began has
     * stopped its controller: recorded on receipt, before anything else,
     * so the containment leaves it alone (record 0038, section 3.4). */
    if (shutdownBegun && stack->MinorFunction == IRP_MN_SET_POWER && stack->Parameters.Power.Type == DevicePowerState &&
        stack->Parameters.Power.State.DeviceState >= PowerDeviceD1 && stack->Parameters.Power.State.DeviceState <= PowerDeviceD3) {
        WK_NODE *node = WkIoExtra(pdo)->PnpNode;
        if (node) node->DeviceOff = TRUE;
    }
    if (stack->MinorFunction == IRP_MN_SET_POWER || stack->MinorFunction == IRP_MN_QUERY_POWER)
        status = STATUS_SUCCESS;
    else if (stack->MinorFunction == IRP_MN_WAIT_WAKE)
        status = STATUS_NOT_SUPPORTED;
    return completePdo(irp, status, irp->IoStatus.Information);
}

static NTSTATUS NTAPI pdoOther(PDEVICE_OBJECT pdo, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    (void)pdo;
    if (stack->MajorFunction == IRP_MJ_SYSTEM_CONTROL)
        return completePdo(irp, irp->IoStatus.Status, irp->IoStatus.Information);
    return completePdo(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static BOOLEAN createOwnPdo(WK_NODE *node)
{
    PDEVICE_OBJECT pdo;
    WCHAR name[32];
    UNICODE_STRING string;
    static const char prefix[] = "\\Device\\WinWdmPdo";
    ULONG i, n = 0, number = node->Number;
    for (i = 0; prefix[i]; ++i) name[n++] = (WCHAR)prefix[i];
    name[n++] = (WCHAR)('0' + number / 100 % 10);
    name[n++] = (WCHAR)('0' + number / 10 % 10);
    name[n++] = (WCHAR)('0' + number % 10);
    name[n] = 0;
    string.Buffer = name;
    string.Length = (USHORT)(n * sizeof(WCHAR));
    string.MaximumLength = (USHORT)(string.Length + sizeof(WCHAR));
    /* Named through IoCreateDevice, so that IoDeleteDevice takes the name
     * out of the name space with the device. */
    if (!NT_SUCCESS(WvIoCreateDevice(pnpDriver, 0, &string, FILE_DEVICE_UNKNOWN, 0, FALSE, &pdo)))
        return FALSE;
    pdo->Flags |= DO_BUS_ENUMERATED_DEVICE;
    pdo->Flags &= ~DO_DEVICE_INITIALIZING;
    WkIoExtra(pdo)->PnpNode = node;
    node->Pdo = pdo;
    node->OwnPdo = TRUE;
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Starting, relations, removal                                        */
/* ------------------------------------------------------------------ */

static VOID readDescription(WK_NODE *node)
{
    char text[128];
    unsigned long bytes = sizeof(text);
    if (node->Description) return;
    if (cmStartResult(node->DeviceId, node->Number, "CM_Read_Registry_Value DeviceDesc",
            WkTree->ReadRegistryValue(node->Devnode, NULL, "DeviceDesc", WK_REG_SZ, text, &bytes,
                WK_CM_REGISTRY_HARDWARE)) == WK_CR_SUCCESS) {
        text[sizeof(text) - 1] = 0;
        node->Description = widen(text);
    }
}

static BOOLEAN addImage(WK_NODE *node, WK_IMAGE *image, const char *kind)
{
    const char *file = image->File;
    PDRIVER_ADD_DEVICE addDevice;
    NTSTATUS status;
    addDevice = image->Driver->DriverExtension->AddDevice;
    if (!addDevice) {
        plogPair(("%s: %s %s has no AddDevice", node->DeviceId, kind ? kind : "function driver", file),
            ("stack %lu: %s %s has no AddDevice", node->Number, kind ? kind : "function driver", fileBasename(file)));
        return FALSE;
    }
    WkHangCallBegin("AddDevice", node->Number, fileBasename(file));
    status = addDevice(image->Driver, node->Pdo);
    WkHangCallEnd("AddDevice", node->Number, fileBasename(file), status);
    if (kind) plogPair(("%s: %s %s AddDevice %08lx", node->DeviceId, kind, file, status),
        ("stack %lu: %s %s AddDevice %08lx", node->Number, kind, fileBasename(file), status));
    else pnpLogNode(PNP_LOG_BOTH, node, ": AddDevice %08lx", status);
    return NT_SUCCESS(status);
}

/* The setup class key, the parent of the devnode's software key. A devnode
 * whose software key cannot be found has no class key (as one whose class
 * key is absent), so no class filters; any failure to open it is the same.
 * Returns whether one was opened. */
static BOOLEAN openClassKey(char *path, WK_HKEY *key)
{
    char *last = NULL, *p;
    for (p = path; *p; ++p) if (*p == '\\') last = p;
    if (!last || !last[1]) return FALSE;
    *last = 0;
    return WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, key) == WK_ERROR_SUCCESS;
}

#define WK_STACK_MAX 32
typedef struct WK_STACK_IMAGES {
    WK_IMAGE *Images[WK_STACK_MAX];
    unsigned Count, Function;
} WK_STACK_IMAGES;

static BOOLEAN loadStackImage(WK_NODE *node, WK_STACK_IMAGES *stack, const char *file, const char *kind)
{
    WK_IMAGE *image;
    if (stack->Count == WK_STACK_MAX) return FALSE;
    image = loadImage(node, file, (BOOLEAN)!kind);
    if (!image || !image->Driver || !NT_SUCCESS(image->EntryStatus)) {
        plogPair(("%s: %s %s could not load", node->DeviceId, kind ? kind : "function driver", file),
            ("stack %lu: %s %s could not load", node->Number, kind ? kind : "function driver", fileBasename(file)));
        return FALSE;
    }
    stack->Images[stack->Count++] = image;
    return TRUE;
}

static BOOLEAN seenBefore(WK_NODE *node, WK_STACK_IMAGES *stack, const char *name)
{
    unsigned i;
    if (same(node->Driver, name)) return TRUE;
    for (i = 0; i < stack->Count; ++i) if (same(stack->Images[i]->File, name)) return TRUE;
    return FALSE;
}

/* Windows 95 DDK CONFIGMG.H and winreg.h. The filter lists are image names
 * separated by NULs, kept as REG_MULTI_SZ by an INF's 0x00010000 AddReg and
 * also found as REG_SZ and REG_BINARY (design record 0051). The device value
 * is asked for as each type in turn, because CONFIGMG reads the type it is
 * given. An empty value, or one of NULs only, is an empty list. */
static const ULONG filterTypes[] = { WK_REG_MULTI_SZ, WK_REG_SZ, WK_REG_BINARY };

static BOOLEAN loadFilters(WK_NODE *node, const char *kind, const char *value, BOOLEAN useClass,
    WK_HKEY classKey, WK_STACK_IMAGES *stack)
{
    char local[128], *list = local;
    unsigned long capacity = sizeof(local), bytes = 0, i, name, end;
    BOOLEAN ok = FALSE, grow;
    unsigned attempt = 0, absent = 0, count = 0;
    for (;;) {
        bytes = capacity;
        if (useClass) {
            ULONG type = 0, size = capacity;
            LONG error = WkPlatRegQueryValue(classKey, value, &type, list, &size);
            bytes = size;
            if (error == WK_ERROR_FILE_NOT_FOUND) { ok = TRUE; goto done; }
            grow = error == WK_ERROR_MORE_DATA;
            if (!grow && (error != WK_ERROR_SUCCESS || (type != WK_REG_SZ && type != WK_REG_BINARY
                && type != WK_REG_MULTI_SZ))) goto invalid;
        } else {
            WK_CONFIGRET result = WkTree->ReadRegistryValue(node->Devnode, NULL, value,
                filterTypes[attempt], list, &bytes, WK_CM_REGISTRY_HARDWARE);
            if (pnpTraceSinks()) {
                pnpLogNode(pnpTraceSinks(), node, ": CM_Read_Registry_Value %s type %lu %08lx",
                    value, filterTypes[attempt], (ULONG)result);
            }
            grow = result == WK_CR_BUFFER_SMALL;
            if (!grow && result != WK_CR_SUCCESS) {
                if (result == WK_CR_NO_SUCH_VALUE) ++absent;
                if (++attempt < sizeof(filterTypes) / sizeof(filterTypes[0])) continue;
                if (absent == attempt) { ok = TRUE; goto done; }
                goto invalid;
            }
        }
        if (!grow) break;
        if (capacity > 0x7fffffffUL) goto invalid;
        capacity = bytes > capacity ? bytes : capacity * 2;
        if (list != local) WkPoolFree(list);
        list = WkPoolAllocate(capacity);
        if (!list) goto done;
    }
    if (bytes > capacity) goto invalid;
    if (bytes && list[bytes - 1]) goto invalid;
    for (end = bytes; end && !list[end - 1]; --end) ;
    if (!end) { ok = TRUE; goto done; }
    /* Validate the whole list before loading any driver it names. */
    for (i = 0; i < end; ++i) {
        if (++count > WK_STACK_MAX - 1) goto invalid;
        name = i;
        for (; list[i]; ++i) {
            unsigned char ch = (unsigned char)list[i];
            if (ch < ' ' || ch > '~' || ch == '\\' || ch == '/' || ch == ':') goto invalid;
        }
        if (i == name || i - name >= WK_NAME_CHARS || same(list + name, ".") || same(list + name, "..")) goto invalid;
    }
    for (name = 0; name < end; name += length(list + name) + 1) {
        if (seenBefore(node, stack, list + name)) continue;
        if (!loadStackImage(node, stack, list + name, kind)) goto done;
    }
    ok = TRUE;
    goto done;
invalid:
    pnpLogNode(PNP_LOG_BOTH, node, ": cannot read %s %s", useClass ? "class" : "device", value);
done:
    if (list && list != local) WkPoolFree(list);
    return ok;
}

static BOOLEAN loadingStack;

static BOOLEAN assembleStack(WK_NODE *node, char *path, PDRIVER_OBJECT *drivers, unsigned *driverCount)
{
    WK_HKEY classKey = 0;
    BOOLEAN filters = WkTree->DeviceFilters, opened, ok;
    WK_STACK_IMAGES stack;
    unsigned i;

    loadingStack = TRUE;
    stack.Count = 0;
    node->Filtered = FALSE;
    opened = filters && path && openClassKey(path, &classKey);
    ok = (!filters || loadFilters(node, "lower filter", "LowerFilters", FALSE, 0, &stack))
        && (!opened || loadFilters(node, "lower filter", "LowerFilters", TRUE, classKey, &stack));
    stack.Function = stack.Count;
    ok = ok && loadStackImage(node, &stack, node->Driver, NULL)
        && (!filters || loadFilters(node, "upper filter", "UpperFilters", FALSE, 0, &stack))
        && (!opened || loadFilters(node, "upper filter", "UpperFilters", TRUE, classKey, &stack));
    if (opened) WkPlatRegCloseKey(classKey);

    if (ok) {
        for (i = 0; i < stack.Count; ++i) drivers[i] = stack.Images[i]->Driver;
        *driverCount = stack.Count;
        WkXpBeforeStartFor(drivers, stack.Count);
    }
    loadingStack = FALSE;
    if (!ok) return FALSE;
    for (i = 0; i < stack.Count; ++i) {
        const char *kind = i < stack.Function ? "lower filter" : i > stack.Function ? "upper filter" : NULL;
        if (!addImage(node, stack.Images[i], kind)) return FALSE;
        if (kind) node->Filtered = TRUE;
    }
    return TRUE;
}

static BOOLEAN pdoDeleted(const WK_NODE *node)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(node->Pdo);
    return extra && extra->Deleted;
}

static BOOLEAN undoAssembly(WK_NODE *node)
{
    if (WvIoGetAttachedDevice(node->Pdo) != node->Pdo)
        pnpLogNode(PNP_LOG_BOTH, node, ": incomplete stack REMOVE_DEVICE %08lx", simplePnp(node, IRP_MN_REMOVE_DEVICE));
    return WvIoGetAttachedDevice(node->Pdo) == node->Pdo && !pdoDeleted(node);
}

static BOOLEAN hasResources(const WK_CMCONFIG *config)
{
    return config->wNumMemWindows || config->wNumIOPorts || config->wNumIRQs || config->wNumDMAs;
}

static BOOLEAN ownsStartDevnode(WK_NODE *node)
{
    char id[sizeof(node->DeviceId)] = { 0 };
    unsigned long refData = 0;
    WK_CONFIGRET result;
    WK_DEVNODE devnode = node->Devnode;
    if (!devnode || !node->DeviceId[0] || node->RemoveOwed ||
        cmStartResult(node->DeviceId, node->Number, "replay: CM_Get_Device_ID",
            WkTree->GetDeviceID(devnode, id, sizeof(id), 0)) != WK_CR_SUCCESS)
        return FALSE;
    id[sizeof(id) - 1] = 0;
    if (!same(id, node->DeviceId)) return FALSE;
    if (WkTree->GetDriverRef) {
        result = cmStartResult(node->DeviceId, node->Number, "replay: CM_Get_Device_Driver_Private_DWord",
            WkTree->GetDriverRef(devnode, &refData, 0));
        plogTracePair(("%s: replay: driver reference %08lx expected %08lx",
            node->DeviceId, refData, (unsigned long)(ULONG_PTR)node),
            ("stack %lu: replay: driver reference %s", node->Number, !refData ? "empty" : refData == (unsigned long)(ULONG_PTR)node ? "matches" : "differs"));
        if (result == WK_CR_INVALID_DEVNODE ||
            (result == WK_CR_SUCCESS && refData && refData != (unsigned long)(ULONG_PTR)node))
            return FALSE;
    }
    return node->Devnode == devnode && nodeOfDevnode(devnode) == node;
}

static WK_CONFIGRET readStartConfig(WK_NODE *node, WK_DEVNODE devnode, WK_CMCONFIG *config)
{
    zero(config, sizeof(*config));
    if (node->Parent) return WK_CR_NO_MORE_LOG_CONF;
    return WkTree->GetAllocLogConf(config, devnode, WK_CM_GET_ALLOC_LOG_CONF_ALLOC);
}

static BOOLEAN refreshStartConfig(WK_NODE *node, WK_CMCONFIG *config)
{
    WK_CONFIGRET result = cmStartResult(node->DeviceId, node->Number, "replay: CM_Get_Alloc_Log_Conf",
        readStartConfig(node, node->Devnode, config));
    if (result == WK_CR_NO_MORE_LOG_CONF) zero(config, sizeof(*config));
    if (result != WK_CR_SUCCESS && result != WK_CR_NO_MORE_LOG_CONF) return FALSE;
    return config->wNumMemWindows <= WK_MAX_MEM_REGISTERS && config->wNumIOPorts <= WK_MAX_IO_PORTS &&
        config->wNumIRQs <= WK_MAX_IRQS && config->wNumDMAs <= WK_MAX_DMA_CHANNELS;
}

/* A removal waits at the node or above it: one that waits for the memory
 * of its IRPs, or one CONFIGMG has already carried out on the devnodes. */
static BOOLEAN removalOwedAt(const WK_NODE *node)
{
    for (; node; node = node->Parent)
        if (node->StateRemoveOwed || node->RemoveOwed) return TRUE;
    return FALSE;
}

/* A stack whose removal is owed is not started again: a start that failed
 * would leave it failed, and its drivers would never be told the surprise
 * removal they are owed. */
static BOOLEAN startIsCurrent(WK_NODE *node, ULONG generation, BOOLEAN replay)
{
    if (node->StartGeneration != generation) return FALSE;
    if (shutdownBegun || node->State == NODE_REMOVED || node->State == NODE_STARTED || node->RemoveOwed ||
            removalOwedAt(node)) {
        if (replay) retireDeferredStart(node);
        return FALSE;
    }
    return replay ? node->DeferredStart == START_REPLAY_QUEUED : node->DeferredStart == START_UNDEFERRED;
}

/* This runs on the PnP worker, alongside stack removal. Nodes stay in
 * its list after removal, but their PDOs do not. */
static BOOLEAN canQueryState(WK_NODE *node)
{
    return !shutdownBegun && (node->State == NODE_STARTED || node->State == NODE_STOPPED) &&
        node->Pdo && !node->RemoveOwed && !pdoDeleted(node);
}

/* Windows 2000 DDK, IRP_MN_QUERY_PNP_DEVICE_STATE. Windows 95 has no
 * hosted-stack equivalent of NT's NoDisplayInUI update or its dynamic
 * disableability/dependency accounting. Keep those bits in PnpState.
 * CONFIGMG reenumeration can refresh a bus, but there is no hosted
 * CONFIG_FILTER bridge to submit a WDM requirements list for rebalance.
 * A devnode without an owning enumerator can only requery its stack.
 * DISABLED uses surprise removal. The appy removal path has no native
 * profile-disable transaction to keep a still-present device disabled.
 * The guarded problem setter is unavailable on early Windows 95. */
static volatile BOOLEAN stateRemovalsOwed;

/* A stack that reports itself removed is retired only with the IRPs that
 * tell its drivers so: they are taken for the node and every live
 * descendant first, and the removal waits (kept, retried) while memory is
 * short. IRPs the removal did not use are given back. */
static BOOLEAN holdRemovalIrps(WK_NODE *node)
{
    WK_NODE *child;
    BOOLEAN all = TRUE;
    for (child = nodes; child; child = child->Next)
        if (child->Parent == node && child->State != NODE_REMOVED && !holdRemovalIrps(child)) all = FALSE;
    if (node->Pdo && node->State != NODE_REMOVED) {
        if (!node->HeldRemove) node->HeldRemove = pnpIrp(node, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        if (!node->HeldRemove) all = FALSE;
        if ((node->State == NODE_STARTED || node->State == NODE_STOPPED ||
                (node->OwedSurprise && node->State == NODE_FAILED)) && !node->HeldSurprise) {
            node->HeldSurprise = pnpIrp(node, IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL);
            if (!node->HeldSurprise) all = FALSE;
        }
    }
    return all;
}

static VOID dropRemovalIrps(WK_NODE *node)
{
    WK_NODE *child;
    for (child = nodes; child; child = child->Next)
        if (child->Parent == node) dropRemovalIrps(child);
    if (node->HeldRemove) { WvIoFreeIrp(node->HeldRemove); node->HeldRemove = NULL; }
    if (node->HeldSurprise) { WvIoFreeIrp(node->HeldSurprise); node->HeldSurprise = NULL; }
}

static BOOLEAN subtreePending(WK_NODE *node)
{
    WK_NODE *child;
    if (node->StateRemoveOwed) return TRUE;
    for (child = nodes; child; child = child->Next)
        if (child->Parent == node && child->State != NODE_REMOVED && subtreePending(child)) return TRUE;
    return FALSE;
}

/* TRUE when the removal was carried out. */
static BOOLEAN stateRemoval(WK_NODE *node, BOOLEAN surprise)
{
    if (!holdRemovalIrps(node)) {
        node->StateRemoveOwed = TRUE;
        node->OwedSurprise = (BOOLEAN)(node->OwedSurprise || surprise);
        stateRemovalsOwed = TRUE;
        pnpLogNode(PNP_LOG_BOTH, node, ": removal waits for memory");
        return FALSE;
    }
    node->StateRemoveOwed = FALSE;
    removeNode(node, surprise);
    dropRemovalIrps(node);
    return TRUE;
}

static NTSTATUS queryPnpState(WK_NODE *node, BOOLEAN invalidated)
{
    PIRP irp;
    ULONG_PTR information;
    NTSTATUS status;
    if (!canQueryState(node)) return STATUS_INVALID_DEVICE_REQUEST;
    irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_PNP_DEVICE_STATE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    status = send(node, irp, &information);
    if (!NT_SUCCESS(status) || !canQueryState(node)) return status;
    node->PnpState = (PNP_DEVICE_STATE)information;

    if (invalidated && isWindows95()) {
        if ((node->PnpState & PNP_DEVICE_FAILED) && node->Devnode && WkTree->SetDevNodeProblem) {
            WK_CONFIGRET result = WkTree->SetDevNodeProblem(node->Devnode, WK_CM_PROB_FAILED_START,
                WK_CM_SET_DEVNODE_PROBLEM_NORMAL);
            pnpLogNode(PNP_LOG_BOTH, node, ": state Set_DevNode_Problem %lx", result);
        }
        if (!canQueryState(node)) return status;
        if (node->PnpState & (PNP_DEVICE_DISABLED | PNP_DEVICE_REMOVED)) {
            stateRemoval(node, TRUE);
            return status;
        }
    }

    if ((node->PnpState & PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED) &&
        !(node->PnpState & (PNP_DEVICE_DISABLED | PNP_DEVICE_REMOVED))) {
        ULONG_PTR requirements = 0;
        irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_RESOURCE_REQUIREMENTS);
        /* The PnP manager owns the pool buffer returned on success
         * (Windows 2000 DDK, IRP_MN_QUERY_RESOURCE_REQUIREMENTS). */
        if (irp && NT_SUCCESS(send(node, irp, &requirements)) && requirements)
            WkPoolFree((PVOID)requirements);
        if (invalidated && isWindows95() && canQueryState(node))
            oweNativeEnum(node->Enumerator ? node : node->Parent);
    }
    return status;
}

#ifdef WK_HOST_TEST
LONG WkPnpTestBusy(PDEVICE_OBJECT pdo)
{
    WK_NODE *node = nodeOfPdo(pdo);
    return node ? rootOf(node)->Busy : -1;
}

ULONG WkPnpTestHeldIrps(VOID)
{
    WK_NODE *node;
    ULONG held = 0;
    for (node = nodes; node; node = node->Next)
        if (node->HeldRemove || node->HeldSurprise) ++held;
    return held;
}

ULONG WkPnpTestDeviceState(PDEVICE_OBJECT pdo)
{
    WK_NODE *node = nodeOfPdo(pdo);
    return node ? node->PnpState : 0;
}
#endif

static VOID startNode(WK_NODE *node, ULONG generation, BOOLEAN replay, BOOLEAN deferred, BOOLEAN nativePull,
                      PDRIVER_OBJECT *drivers, unsigned *driverCount)
{
    NTSTATUS status;
    ULONG raw, translated, bus, device, function;
    PCM_RESOURCE_LIST rawList = NULL, translatedList = NULL;
    if (!startIsCurrent(node, generation, replay)) return;
    if (!filesReady) {
        node->StartPending = TRUE;
        return;
    }
    node->StartPending = FALSE;
    if (replay) {
        BOOLEAN owned = ownsStartDevnode(node);
        if (!startIsCurrent(node, generation, replay)) return;
        if (!owned) {
            failDeferredStart(node, "invalid devnode", FALSE);
            return;
        }
    }
    if (!node->Pdo && !createOwnPdo(node)) {
        if (replay) retireDeferredStart(node);
        finishStart(node, FALSE, deferred);
        return;
    }
    readDescription(node);
    /* A restart reuses the stack, including its filters. */
    if (pdoDeleted(node)) {
        if (replay) retireDeferredStart(node);
        finishStart(node, FALSE, deferred);
        return;
    }
    if (!node->Added) {
        char path[260];
        BOOLEAN assembled;
        LONG keyResult = WK_ERROR_FILE_NOT_FOUND;
        if (!undoAssembly(node)) {
            if (replay) retireDeferredStart(node);
            finishStart(node, FALSE, deferred);
            return;
        }
        if (WkTree->DeviceFilters) {
            BOOLEAN pending = WkFileWorkerStatus() == WK_FILE_WORKER_PENDING;
            keyResult = softwareKey(node, path, sizeof(path));
            if (!startIsCurrent(node, generation, replay)) return;
            if (!replay && pending && keyResult == WK_ERROR_LOCK_FAILED && isWindows95()) {
                node->DeferredStart = START_WAITING_FOR_WORKER;
                pnpLogNode(PNP_LOG_BOTH, node, ": start deferred for software key (ERROR_LOCK_FAILED)");
                return;
            }
            /* The function driver's WdmLevel is read from the same key when
             * its image loads (record 0123, section 3.5); a value locked
             * before the native worker runs waits for it the same way. */
            if (!replay && pending && keyResult == WK_ERROR_SUCCESS && isWindows95() &&
                WkIoReportedLevel() > 0x100) {
                ULONG type, value, bytes;
                LONG levelResult = readWdmLevel(path, &type, &value, &bytes);
                if (!startIsCurrent(node, generation, replay)) return;
                if (levelResult == WK_ERROR_LOCK_FAILED) {
                    node->DeferredStart = START_WAITING_FOR_WORKER;
                    pnpLogNode(PNP_LOG_BOTH, node, ": start deferred for WdmLevel (ERROR_LOCK_FAILED)");
                    return;
                }
            }
        }
        if (replay) {
            WK_CMCONFIG config;
            ULONG token;
            BOOLEAN valid = keyResult == WK_ERROR_SUCCESS && ownsStartDevnode(node) &&
                refreshStartConfig(node, &config);
            token = WkPlatDisable();
            if (!startIsCurrent(node, generation, replay)) {
                WkPlatRestore(token);
                return;
            }
            if (valid && !hasResources(&config))
                valid = !hasResources(&node->Config) &&
                    (node->StartConfigResult == WK_CR_SUCCESS || node->StartConfigResult == WK_CR_NO_MORE_LOG_CONF);
            if (valid) {
                node->Config = config;
                retireDeferredStart(node);
            }
            WkPlatRestore(token);
            if (!valid) {
                failDeferredStart(node, keyResult != WK_ERROR_SUCCESS ?
                    "software key retry failed" : "invalid devnode or allocated resources", TRUE);
                return;
            }
            pnpLogNode(PNP_LOG_BOTH, node, ": resuming deferred start");
        }
        /* A bridge may have come up or been renumbered since registration.
         * AddDevice can query the PDO's PCI properties before START_DEVICE. */
        if (node->PciPath) resolvePciPath(node);
        assembled = assembleStack(node, keyResult == WK_ERROR_SUCCESS ? path : NULL, drivers, driverCount);
        if (!assembled) {
            undoAssembly(node);
            finishStart(node, FALSE, deferred);
            return;
        }
        node->Added = TRUE;
    } else
        pnpLogNode(PNP_LOG_BOTH, node, ": restart on the existing stack");
    if (node->PciPath) resolvePciPath(node);
    raw = WkPnpBuildResources(&node->Config, node->Bus, FALSE, NULL, 0);
    translated = WkPnpBuildResources(&node->Config, node->Bus, TRUE, NULL, 0);
    if (raw) {
        ULONG slot = (node->Device & 31) | ((node->Function & 7) << 5);
        ULONG need = WkPnpBuildRequirements(&node->Config, node->Bus, slot, NULL, 0);
        PIO_RESOURCE_REQUIREMENTS_LIST requirements = WkPoolAllocate(need);
        PIRP irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS);
        ULONG_PTR information = 0;
        if (requirements && irp) {
            WkPnpBuildRequirements(&node->Config, node->Bus, slot, requirements, need);
            irp->IoStatus.Information = (ULONG_PTR)requirements;
            IoGetNextIrpStackLocation(irp)->Parameters.FilterResourceRequirements.IoResourceRequirementList = requirements;
            status = send(node, irp, &information);
            pnpLogNode(PNP_LOG_BOTH, node, ": FILTER_RESOURCE_REQUIREMENTS %08lx", status);
            /* A driver that replaced the list freed ours; free what is left. */
            if (information && information != (ULONG_PTR)requirements) WkPoolFree((PVOID)information);
            else WkPoolFree(requirements);
        } else {
            WkPoolFree(requirements);
            if (irp) WvIoFreeIrp(irp);
        }
        rawList = WkPoolAllocate(raw);
        translatedList = WkPoolAllocate(translated);
        if (!rawList || !translatedList) {
            WkPoolFree(rawList);
            WkPoolFree(translatedList);
            finishStart(node, FALSE, deferred);
            return;
        }
        WkPnpBuildResources(&node->Config, node->Bus, FALSE, rawList, raw);
        WkPnpBuildResources(&node->Config, node->Bus, TRUE, translatedList, translated);
        if (isWindows95()) {
            CM_PARTIAL_RESOURCE_LIST *partial = &translatedList->List[0].PartialResourceList;
            ULONG i;
            for (i = 0; i < partial->Count; ++i) {
                PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor = &partial->PartialDescriptors[i];
                if (descriptor->Type == CmResourceTypeInterrupt)
                    descriptor->u.Interrupt.Vector += WK_XP_PIC_BASE;
            }
        }
        {
            ULONG i;
            for (i = 0; i < node->Config.wNumMemWindows && i < WK_MAX_MEM_REGISTERS; ++i)
                plogPair(("%s: memory %08lx length %08lx", node->DeviceId,
                    node->Config.dMemBase[i], node->Config.dMemLength[i]),
                    ("stack %lu: memory length %08lx", node->Number, node->Config.dMemLength[i]));
            for (i = 0; i < node->Config.wNumIOPorts && i < WK_MAX_IO_PORTS; ++i)
                plogPair(("%s: ports %04x length %04x", node->DeviceId,
                    node->Config.wIOPortBase[i], node->Config.wIOPortLength[i]),
                    ("stack %lu: ports length %04x", node->Number, node->Config.wIOPortLength[i]));
            for (i = 0; i < node->Config.wNumIRQs && i < WK_MAX_IRQS; ++i)
                pnpLogNode(PNP_LOG_BOTH, node, ": IRQ %u attributes %02x",
                    node->Config.bIRQRegisters[i], node->Config.bIRQAttrib[i]);
        }
    }
    {
        PIRP irp;
        WkHangCallBegin("START_DEVICE", node->Number, NULL);
        irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_START_DEVICE);
        if (!irp) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            IoGetNextIrpStackLocation(irp)->Parameters.StartDevice.AllocatedResources = rawList;
            IoGetNextIrpStackLocation(irp)->Parameters.StartDevice.AllocatedResourcesTranslated = translatedList;
            node->Starting = TRUE;
            status = send(node, irp, NULL);
            node->Starting = FALSE;
            WkHangCallEnd("START_DEVICE", node->Number, NULL, status);
            if (!NT_SUCCESS(status)) {
                if (node->Filtered)
                    pnpLogNode(PNP_LOG_BOTH, node, ": STOP_DEVICE after failed start %08lx",
                        simplePnp(node, IRP_MN_STOP_DEVICE));
                if (dmaRetire && node->Pdo) dmaRetire(node->Pdo, FALSE);
            }
        }
    }
    WkPoolFree(rawList);
    WkPoolFree(translatedList);
    pnpLogNode(PNP_LOG_BOTH, node, ": START_DEVICE %08lx", status);
    if (pnpTraceSinks()) {
        if (NT_SUCCESS(status)) pnpLogNode(pnpTraceSinks(), node, ": started stack number %lu", node->Number);
    }
    if (!NT_SUCCESS(status)) {
        finishStart(node, FALSE, deferred);
        return;
    }
    node->State = NODE_STARTED;
    node->AudioRemoving = FALSE;
    ++node->AudioStartGeneration;
    WkPnpAudioChanged();
    finishStart(node, TRUE, deferred);
    if (node->NativeEnumAttempts) nativeWorkDue = TRUE;
    if (!node->Parent && node->OwnPdo && pciLocation(node, &bus, &device, &function)) {
        WkPciRead(bus, device, function, 4, &node->StartCommand, 2);
        WkPciRead(bus, device, function, 0x10, &node->StartBar0, 4);
    }
    if (WkNoticeStarted(node)) noticesPending();
    pnpLogNode(PNP_LOG_BOTH, node, ": QUERY_CAPABILITIES %08lx", queryCapabilities(node));
    pnpLogNode(PNP_LOG_BOTH, node, ": QUERY_PNP_DEVICE_STATE %08lx", queryPnpState(node, FALSE));
    pnpLogNode(PNP_LOG_BOTH, node, ": system power S0 %08lx", systemPower(node, PowerSystemWorking, PowerActionNone));
    if (!nativePull) queue(REQUEST_RELATIONS, node);
}

/* CONFIGMG supplies one start request at a time. Run reinitializers for
 * this stack outside AddDevice and START_DEVICE, after the start attempt. */
static VOID startHostedStack(WK_NODE *node, ULONG generation, BOOLEAN replay,
                             BOOLEAN deferred, BOOLEAN nativePull)
{
    PDRIVER_OBJECT drivers[WK_STACK_MAX];
    unsigned driverCount = 0;
    WkXpBeginStartup();
    startNode(node, generation, replay, deferred, nativePull, drivers, &driverCount);
    WkXpEndStartupFor(drivers, driverCount);
}

/* Hide the filter before waiting for its established streams to drain. */
static VOID retireNodeAudio(WK_NODE *node)
{
    node->AudioRemoving = TRUE;
    WkPnpAudioChanged();
    if (node->Pdo) WkAudioRemove(node->Pdo);
}

static VOID freeNodeIds(WK_NODE *node)
{
    WkPoolFree(node->IdDevice);
    WkPoolFree(node->IdInstance);
    WkPoolFree(node->IdHardware);
    WkPoolFree(node->IdCompatible);
    WkPoolFree(node->Description);
    node->IdDevice = node->IdInstance = node->IdHardware = node->IdCompatible = node->Description = NULL;
}

static VOID nodeInterfacesGone(WK_NODE *node);

/* Record 0049. Native operations use the shared CONFIGMG appy slot. The
 * hosted worker owns inventory scans. PM count and lifecycle requests read
 * the frozen presentation even when MMDEVLDR calls Win16 inside START. */
#define MEDIA_SETTINGS "Software\\WdmKit\\Winmm95"
#define MEDIA_JOURNAL MEDIA_SETTINGS "\\Presentations"
#define MEDIA_CLASS "System\\CurrentControlSet\\Services\\Class\\"
#define MEDIA_HARDWARE_ID "WDMKIT\\WINMM"
#define MEDIA_ID MEDIA_HARDWARE_ID "\\"
#define MEDIA_ENUM "Enum\\"
#define MEDIA_DESCRIPTION "RDC WinWDM audio"
#define MEDIA_DRIVER "WDMWAV16.DRV"
#define MEDIA_OWNER "WkWinmm95Owner"
#define MEDIA_ENUM_RESERVED "WkWinmm95EnumReserved"
#define MEDIA_RETRY_MS 1000
#define WK_CM_REMOVE_UI_NOT_OK 1UL  /* CM_QUERY_REMOVE_UI_NOT_OK and CM_REMOVE_UI_NOT_OK, CONFIGMG.H */

typedef struct _WK_MEDIA_PINS {
    ULONG Count[WK_AUDIO_DIRECTIONS];
    WK_AUDIO_PIN Pins[WK_AUDIO_DIRECTIONS][WK_AUDIO_MAX_PINS];
} WK_MEDIA_PINS;

typedef struct _WK_MEDIA {
    struct _WK_MEDIA *Next;
    WK_NODE *Node;                   /* Hosted nodes stay allocated. */
    WK_DEVNODE Child, Parent;
    ULONG ParentGeneration, Classes;
    ULONG Reference;
    BOOLEAN Bound, Started, Retiring, Removed, Quiesced;
    unsigned StartChecks;
    BOOLEAN KeyCreated, KeyMarked, Created, Journaled;
    BOOLEAN EnumCreated, EnumMarked, EnumReserved;
    char Id[sizeof(MEDIA_ID) + 8];
    char Key[11];                    /* MEDIA\nnnn */
    WK_MEDIA_PINS Pins;
} WK_MEDIA;

/* The native slot serializes appy writers with the PnP worker. The
 * interrupt lock also protects list and inventory access by callbacks.
 * Never hold it across CONFIGMG, registry, or KS operations. */
static WK_MEDIA *mediaList;
static volatile ULONG mediaEpoch;
static ULONG mediaScanned, mediaRetryAt, mediaReference;
static volatile BOOLEAN mediaScanning;
static BOOLEAN mediaEnabled, mediaRecovered;

VOID WkPnpAudioChanged(VOID)
{
    ULONG token;
    if (!initialized || !WkTree->CallAtAppyTime || shutdownBegun) return;
    token = WkPlatDisable();
    ++mediaEpoch;
    mediaRetryAt = 0;
    WkPlatRestore(token);
    WvKeSetEvent(&requestEvent, 0, FALSE);
}

static BOOLEAN mediaSetting(BOOLEAN *enabled, BOOLEAN *installed)
{
    WK_HKEY key;
    ULONG value = 0, bytes = sizeof(value), type = 0;
    LONG error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, MEDIA_SETTINGS, &key);
    *enabled = FALSE;
    if (installed) *installed = error != WK_ERROR_FILE_NOT_FOUND && error != WK_ERROR_PATH_NOT_FOUND;
    if (error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_PATH_NOT_FOUND) return TRUE;
    if (error != WK_ERROR_SUCCESS) return FALSE;
    error = WkPlatRegQueryValue(key, "Enabled", &type, &value, &bytes);
    WkPlatRegCloseKey(key);
    if (error == WK_ERROR_FILE_NOT_FOUND) return TRUE;
    if (error != WK_ERROR_SUCCESS && error != WK_ERROR_MORE_DATA) return FALSE;
    *enabled = error == WK_ERROR_SUCCESS && value == 1 && bytes == sizeof(value) && type == 4;
    return TRUE;
}

/* The hosted audio settings (record 0181, section 4.1), read once, when the
 * PnP worker first looks at the presentations after the start of Windows; a
 * change applies at the next start. An absent or invalid value is its
 * default (record 0181). */
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info);   /* vxd_plat.asm */
static WK_AUDIO_POLICY audioPolicy;
static volatile BOOLEAN audioPolicyRead;

const WK_AUDIO_POLICY *WkPnpAudioPolicy(VOID)
{
    return audioPolicyRead ? &audioPolicy : NULL;
}

#ifdef WK_HOST_TEST
VOID WkPnpAudioForgetPolicy(VOID) { audioPolicyRead = FALSE; }   /* as at a new start of Windows */
#endif

static VOID readAudioPolicy(VOID)
{
    WK_POLICY_U32 settings[WK_AUDIO_SETTINGS];
    WK_CPU_INFO cpu;
    WK_HKEY key;
    unsigned i;
    LONG opened = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, MEDIA_SETTINGS, &key);
    for (i = 0; i < WK_AUDIO_SETTINGS; ++i) {
        ULONG value = 0, bytes = sizeof(value), type = 0;
        LONG error = opened == WK_ERROR_SUCCESS ?
            WkPlatRegQueryValue(key, WkAudioSettingName(i), &type, &value, &bytes) : WK_ERROR_FILE_NOT_FOUND;
        int invalid;
        settings[i] = WkAudioSettingValue(i, error == WK_ERROR_SUCCESS || error == WK_ERROR_MORE_DATA,
                                          type, error == WK_ERROR_SUCCESS ? bytes : 0, value, &invalid);
        if (invalid)
            plogPair(("hosted audio: %s is not a DWORD of 0 to %lu, %lu used", WkAudioSettingName(i),
                      WkAudioSettingLast(i), settings[i]),
                     ("AUDIO: SETTING DEFAULT"));
    }
    if (opened == WK_ERROR_SUCCESS) WkPlatRegCloseKey(key);
    WkPlatCpuInfo(&cpu);
    WkAudioPolicyDecide(&audioPolicy, settings, cpu.Signature);
    audioPolicyRead = TRUE;
}

/* WK_IOCTL_AUDIO_POLICY: the settings as read, for Info; changes nothing. */
int WK_CDECL WkAudioPolicyControl(WK_DIOC *p)
{
    ULONG bytes = sizeof(audioPolicy);
    if (!audioPolicyRead || !p->Out || p->OutBytes < bytes || !WkPlatCallerLock(p->Out, bytes, TRUE)) return 0;
    copy((PVOID)p->Out, &audioPolicy, bytes);
    WkPlatCallerUnlock(p->Out, bytes);
    if (p->Returned) {
        if (!WkPlatCallerLock(p->Returned, sizeof(bytes), TRUE)) return 0;
        *(ULONG *)p->Returned = bytes;
        WkPlatCallerUnlock(p->Returned, sizeof(bytes));
    }
    return 1;
}

static BOOLEAN mediaParent(const WK_MEDIA *m)
{
    WK_NODE *n = m->Node;
    return n && n->State == NODE_STARTED && !n->AudioRemoving && !n->RemoveOwed &&
        n->Devnode == m->Parent && n->AudioStartGeneration == m->ParentGeneration;
}

static BOOLEAN mediaEligible(const WK_MEDIA_PINS *pins)
{
    unsigned d;
    if (pins)
        for (d = 0; d < WK_AUDIO_DIRECTIONS; ++d)
            if (pins->Count[d]) return TRUE;
    return FALSE;
}

static BOOLEAN mediaSame(const WK_MEDIA_PINS *a, const WK_MEDIA_PINS *b)
{
    unsigned d;
    ULONG i;
    if (!a || !b) return a == b;
    for (d = 0; d < WK_AUDIO_DIRECTIONS; ++d) {
        if (a->Count[d] != b->Count[d]) return FALSE;
        for (i = 0; i < a->Count[d]; ++i) {
            const WK_AUDIO_PIN *p = &a->Pins[d][i], *q = &b->Pins[d][i];
            if (p->Instance != q->Instance || p->Generation != q->Generation || p->Pin != q->Pin ||
                !same(p->Name, q->Name)) return FALSE;
        }
    }
    return TRUE;
}

static WK_MEDIA *mediaChild(WK_DEVNODE child)
{
    WK_MEDIA *m;
    if (child)
        for (m = mediaList; m; m = m->Next)
            if (m->Child == child) return m;
    return NULL;
}

static BOOLEAN mediaAdmits(const WK_MEDIA *m)
{
    return m && m->Started && !m->Retiring && !m->Removed && !m->Quiesced && mediaEnabled &&
        !shutdownBegun && mediaParent(m);
}

/* The pin's device while its presentation is admitted and one of classes
 * (bits by class index) is initialised. */
static PDEVICE_OBJECT mediaPin(const WK_AUDIO_REQUEST *r, ULONG classes)
{
    ULONG i, d = r->Direction, token = WkPlatDisable();
    WK_MEDIA *m = mediaChild(r->Devnode);
    PDEVICE_OBJECT pdo = NULL;
    if (mediaAdmits(m) && d < WK_AUDIO_DIRECTIONS && (m->Classes & classes)) {
        for (i = 0; i < m->Pins.Count[d]; ++i) {
            const WK_AUDIO_PIN *p = &m->Pins.Pins[d][i];
            if (p->Instance == r->Pin.Instance && p->Generation == r->Pin.Generation && p->Pin == r->Pin.Pin) {
                pdo = m->Node->Pdo;
                break;
            }
        }
    }
    WkPlatRestore(token);
    return pdo;
}

PDEVICE_OBJECT WkPnpMediaPin(const WK_AUDIO_REQUEST *r)
{
    return r->Direction < WK_AUDIO_DIRECTIONS ? mediaPin(r, 1UL << r->Direction) : NULL;
}

/* A wave output pin for its information and levels, which the mixer class
 * alone may ask for too (record 0181, section 5.1). */
PDEVICE_OBJECT WkPnpMediaLevelPin(const WK_AUDIO_REQUEST *r)
{
    return r->Direction == WK_AUDIO_WAVE_OUT ?
        mediaPin(r, (1UL << WK_AUDIO_WAVE_OUT) | (1UL << WK_AUDIO_MIXER_CLASS)) : NULL;
}

/* The device ID of a hosted node, for the key of its saved levels. */
BOOLEAN WkPnpAudioDeviceId(PDEVICE_OBJECT pdo, char *id, ULONG bytes)
{
    WK_NODE *node = nodeOfPdo(pdo);
    ULONG n = node ? length(node->DeviceId) + 1 : 0;
    if (n < 2 || n > bytes) return FALSE;
    copy(id, node->DeviceId, n);
    return TRUE;
}

ULONG WkPnpMediaCall(ULONG op, WK_AUDIO_REQUEST *r)
{
    WK_MEDIA *m;
    ULONG d = r->Direction, bit, bytes, result = WK_AUDIO_STALE;
    ULONG token;
    if (op == WK_VXD_AUDIO_RETIRE) {
        WkPnpAudioChanged();
        return WK_AUDIO_OK;
    }
    if (d > WK_AUDIO_MIXER_CLASS) return WK_AUDIO_INVALID;
    bit = 1UL << d;
    /* The mixer driver's devices are the wave output pins. */
    if (d == WK_AUDIO_MIXER_CLASS) d = WK_AUDIO_WAVE_OUT;
    token = WkPlatDisable();
    m = mediaChild(r->Devnode);
    if (op == WK_VXD_AUDIO_EXIT && m && (m->Classes & bit)) {
        m->Classes &= ~bit;
        result = WK_AUDIO_OK;
    } else if (mediaAdmits(m)) {
        if (op == WK_VXD_AUDIO_INIT) {
            m->Classes |= bit;
            result = WK_AUDIO_OK;
        } else if (op == WK_VXD_AUDIO_CAPS && (m->Classes & bit)) {
            bytes = m->Pins.Count[d] * sizeof(WK_AUDIO_PIN);
            if (r->Offset < sizeof(*r) || (r->Offset & 3) ||
                r->Length % sizeof(WK_AUDIO_PIN) || bytes > r->Length ||
                r->Offset > r->Header.Size || r->Length > r->Header.Size - r->Offset)
                result = WK_AUDIO_INVALID;
            else {
                copy((PUCHAR)r + r->Offset, m->Pins.Pins[d], bytes);
                r->Length = bytes;
                result = WK_AUDIO_OK;
            }
        }
    }
    WkPlatRestore(token);
    if (op == WK_VXD_AUDIO_EXIT && result == WK_AUDIO_OK) WkPnpAudioChanged();
    return result;
}

static BOOLEAN mediaConfigParent(const WK_MEDIA *m)
{
    char id[200];
    unsigned long status, problem;
    return mediaParent(m) && WkTree->GetDeviceID(m->Parent, id, sizeof(id), 0) == WK_CR_SUCCESS &&
        same(id, m->Node->DeviceId) &&
        WkTree->GetDevNodeStatus(&status, &problem, m->Parent, 0) == WK_CR_SUCCESS &&
        (status & WK_DN_STARTED) && !(status & WK_DN_HAS_PROBLEM);
}

static WK_CONFIGRET mediaConfig(unsigned long function, unsigned long sub,
    WK_DEVNODE child, unsigned long refData, BOOLEAN *changed)
{
    WK_MEDIA *m = mediaChild(child);
    if (!m || m->Reference != refData || !m->Bound) return WK_CR_FAILURE;
    switch (function) {
    case WK_CONFIG_START:
        if (sub > WK_CONFIG_START_FIRST) return WK_CR_DEFAULT;
        if (m->Retiring || m->Removed || m->Quiesced || !mediaEnabled || shutdownBegun ||
            !mediaParent(m) || !mediaSame(&m->Pins, m->Node->MediaPins)) return WK_CR_FAILURE;
        m->Started = TRUE;
        m->StartChecks = 1;
        *changed = TRUE;
        return WK_CR_SUCCESS;
    case WK_CONFIG_TEST:
        return sub == WK_CONFIG_TEST_CAN_STOP || sub == WK_CONFIG_TEST_CAN_REMOVE ? WK_CR_SUCCESS : WK_CR_DEFAULT;
    case WK_CONFIG_TEST_FAILED:
    case WK_CONFIG_TEST_SUCCEEDED:
        return sub <= WK_CONFIG_TEST_CAN_REMOVE ? WK_CR_SUCCESS : WK_CR_DEFAULT;
    case WK_CONFIG_FILTER:
        return WK_CR_SUCCESS;
    case WK_CONFIG_PREREMOVE:
    case WK_CONFIG_PREREMOVE2:
        if (sub > WK_CONFIG_REMOVE_REBOOT) return WK_CR_DEFAULT;
        m->Retiring = TRUE;
        break;
    case WK_CONFIG_REMOVE:
        if (sub > WK_CONFIG_REMOVE_REBOOT) return WK_CR_DEFAULT;
        m->Retiring = m->Removed = TRUE;
        break;
    case WK_CONFIG_PRESHUTDOWN:
    case WK_CONFIG_SHUTDOWN:
        m->Quiesced = TRUE;
        m->Started = FALSE;
        return WK_CR_SUCCESS;
    case WK_CONFIG_STOP:
        if (sub > WK_CONFIG_STOP_PROBLEM) return WK_CR_DEFAULT;
        break;
    default:
        return WK_CR_DEFAULT;
    }
    m->Started = FALSE;
    *changed = TRUE;
    return WK_CR_SUCCESS;
}

WK_CONFIGRET __cdecl WkMediaConfig(unsigned long function, unsigned long sub,
    WK_DEVNODE child, unsigned long refData, unsigned long flags)
{
    char id[sizeof(((WK_MEDIA *)0)->Id)];
    BOOLEAN changed = FALSE;
    WK_CONFIGRET result;
    ULONG token = WkPlatDisable();
    (void)flags;
    result = mediaConfig(function, sub, child, refData, &changed);
    if (changed && function == WK_CONFIG_START)
        copy(id, mediaChild(child)->Id, sizeof(id));
    WkPlatRestore(token);
    if (changed && function == WK_CONFIG_START) plogPair(("MEDIA %s: START child %lx", id, child),
        ("MEDIA: START"));
    if (changed) WkPnpAudioChanged();
    return result;
}

static BOOLEAN mediaString(WK_HKEY key, PCSTR name, PCSTR value)
{
    return WkPlatRegSetValue(key, name, WK_REG_SZ, value, length(value) + 1) == WK_ERROR_SUCCESS;
}

static BOOLEAN mediaAbsent(LONG error);

/* 1 when the value names id; 0 when it definitely does not (absent,
 * longer than any ID, another type or another ID); -1 when the
 * registry could not be read, so nothing is known about the owner. */
static int mediaRegistryIdState(WK_HKEY key, PCSTR name, const char *id)
{
    char owner[sizeof(((WK_MEDIA *)0)->Id)];
    ULONG type, bytes = sizeof(owner);
    LONG error = WkPlatRegQueryValue(key, name, &type, owner, &bytes);
    if (error == WK_ERROR_MORE_DATA || mediaAbsent(error)) return 0;
    if (error != WK_ERROR_SUCCESS) return -1;
    return type == WK_REG_SZ && bytes == length(id) + 1 && !owner[bytes - 1] && same(owner, id);
}

static BOOLEAN mediaRegistryId(WK_HKEY key, PCSTR name, const char *id)
{
    return mediaRegistryIdState(key, name, id) > 0;
}

static BOOLEAN mediaOwned(WK_HKEY key, const char *id)
{
    return mediaRegistryId(key, MEDIA_OWNER, id);
}

static VOID mediaPath(char *path, const char *prefix, const char *suffix);

static BOOLEAN mediaLiveOwner(const WK_MEDIA *m)
{
    char path[sizeof(MEDIA_CLASS) + sizeof(m->Key)];
    WK_HKEY key;
    BOOLEAN owned;
    mediaPath(path, MEDIA_CLASS, m->Key);
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS) return FALSE;
    owned = mediaOwned(key, m->Id);
    WkPlatRegCloseKey(key);
    return owned;
}

/* Only the appy publisher validates the CONFIGMG parent and software
 * key. The directed callback uses the binding that publisher committed
 * and passes a scalar reference to MMDEVLDR, which may call back inline. */
static BOOLEAN mediaNewDevnode(WK_DEVNODE child, unsigned long role, const char *id,
    WK_CONFIGRET *result)
{
    char name[sizeof(((WK_MEDIA *)0)->Id)];
    ULONG token = WkPlatDisable(), reference = 0;
    WK_MEDIA *m = mediaChild(child);
    if (!id && (!m || m->Removed)) {
        WkPlatRestore(token);
        return FALSE;
    }
    if (role != WK_DLVXD_LOAD_DRIVER) {
        WkPlatRestore(token);
        *result = WK_CR_DEFAULT;
        return TRUE;
    }
    copy(name, id ? id : m->Id, sizeof(name));
    if (m && m->Bound && !m->Retiring && !m->Removed && !m->Quiesced &&
        same(m->Id, name) && mediaEnabled && !shutdownBegun &&
        mediaParent(m) && mediaSame(&m->Pins, m->Node->MediaPins))
        reference = m->Reference;
    WkPlatRestore(token);
    *result = WK_CR_FAILURE;
    if (reference && WkVxdHasService("mmdevldr", 0))
        *result = WkMediaRegisterDriver(child, reference);
    plogPair(("MEDIA %s: NEW_DEVNODE child %lx role %lu result %lx", name, child, role, *result),
        ("MEDIA: NEW_DEVNODE role %lu result %lx", role, *result));
    *result |= WK_CM_EXPLICIT_RESULT;
    return TRUE;
}

static BOOLEAN mediaAbsent(LONG error)
{
    return error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_PATH_NOT_FOUND;
}

static BOOLEAN mediaClassKey(const char *name)
{
    unsigned i;
    if (length(name) != 4) return FALSE;
    for (i = 0; i < 4; ++i)
        if (name[i] < '0' || name[i] > '9') return FALSE;
    return TRUE;
}

static BOOLEAN mediaId(const char *id)
{
    const char *p = MEDIA_ID;
    unsigned i;
    while (*p)
        if (lower(*p++) != lower(*id++)) return FALSE;
    for (i = 0; i < 8; ++i, ++id)
        if (!((*id >= '0' && *id <= '9') || (lower(*id) >= 'a' && lower(*id) <= 'f'))) return FALSE;
    return !*id;
}

static VOID mediaPath(char *path, const char *prefix, const char *suffix)
{
    ULONG bytes = length(prefix);
    copy(path, prefix, bytes);
    copy(path + bytes, suffix, length(suffix) + 1);
}

static BOOLEAN mediaWriteSubkey(WK_HKEY key, const char *path)
{
    WK_HKEY sub;
    BOOLEAN ok;
    if (WkPlatRegCreateKey(key, path, &sub) != WK_ERROR_SUCCESS) return FALSE;
    ok = mediaString(sub, "Driver", MEDIA_DRIVER) &&
         mediaString(sub, "Description", MEDIA_DESCRIPTION);
    WkPlatRegCloseKey(sub);
    return ok;
}

static BOOLEAN mediaAllocateKey(WK_MEDIA *m)
{
    char path[sizeof(MEDIA_CLASS) + sizeof(m->Key)];
    WK_HKEY key, drivers, journal;
    unsigned number, i;
    BOOLEAN ok = FALSE;
    LONG error;
    if (WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, MEDIA_JOURNAL, &journal) != WK_ERROR_SUCCESS) return FALSE;
    for (number = 0; number < 10000; ++number) {
        unsigned n = number;
        ULONG type, bytes = 0;
        for (i = 10; i > 6; n /= 10) m->Key[--i] = (char)('0' + n % 10);
        error = WkPlatRegQueryValue(journal, m->Key + 6, &type, NULL, &bytes);
        if (error == WK_ERROR_SUCCESS || error == WK_ERROR_MORE_DATA) continue;
        if (!mediaAbsent(error)) break;
        mediaPath(path, MEDIA_CLASS, m->Key);
        error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
        if (error == WK_ERROR_SUCCESS) {
            WkPlatRegCloseKey(key);
            continue;
        }
        if (!mediaAbsent(error) ||
            WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS) break;
        m->KeyCreated = TRUE;
        m->Journaled = mediaString(journal, m->Key + 6, m->Id);
        if (m->Journaled) m->KeyMarked = mediaString(key, MEDIA_OWNER, m->Id);
        ok = m->KeyMarked &&
             WkPlatRegFlushKey(journal) == WK_ERROR_SUCCESS &&
             mediaString(key, "DevLoader", "mmdevldr.vxd") && mediaString(key, "Driver", "*WDMKIT");
        if (ok) {
            ok = WkPlatRegCreateKey(key, "Drivers", &drivers) == WK_ERROR_SUCCESS;
            if (ok) {
                ok = mediaString(drivers, "SubClasses", "wave,midi,mixer") &&
                    mediaWriteSubkey(drivers, "wave\\" MEDIA_DRIVER) &&
                    mediaWriteSubkey(drivers, "midi\\" MEDIA_DRIVER) &&
                    mediaWriteSubkey(drivers, "mixer\\" MEDIA_DRIVER);
                WkPlatRegCloseKey(drivers);
            }
        }
        if (ok) ok = WkPlatRegFlushKey(key) == WK_ERROR_SUCCESS;
        WkPlatRegCloseKey(key);
        break;
    }
    WkPlatRegCloseKey(journal);
    return ok;
}

/* Record the previously absent hardware ID in the owned software key
 * before creating its leaf. Recovery can then reclaim an empty leaf
 * if creation reached disk before the hardware owner value did. */
static BOOLEAN mediaReserveEnum(const WK_MEDIA *m)
{
    char path[sizeof(MEDIA_CLASS) + sizeof(m->Key)];
    WK_HKEY key;
    BOOLEAN reserved;
    mediaPath(path, MEDIA_CLASS, m->Key);
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS) return FALSE;
    reserved = mediaOwned(key, m->Id) && mediaString(key, MEDIA_ENUM_RESERVED, m->Id) &&
        WkPlatRegFlushKey(key) == WK_ERROR_SUCCESS;
    WkPlatRegCloseKey(key);
    return reserved;
}

/* CONFIGMG can read ConfigFlags at Create and kick the loader before
 * READY. Give both paths an installed binding from the outset. */
static BOOLEAN mediaWriteEnum(WK_MEDIA *m)
{
    static const char mediaGuid[] = "{4D36E96C-E325-11CE-BFC1-08002BE10318}";
    char path[sizeof(MEDIA_ENUM) + sizeof(m->Id)];
    ULONG config = 0;
    WK_HKEY key;
    LONG error;
    BOOLEAN ok;

    mediaPath(path, MEDIA_ENUM, m->Id);
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    if (error == WK_ERROR_SUCCESS) WkPlatRegCloseKey(key);
    if (!mediaAbsent(error) || !mediaReserveEnum(m) ||
        WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS) return FALSE;
    m->EnumCreated = TRUE;
    m->EnumMarked = mediaString(key, MEDIA_OWNER, m->Id);
    ok = m->EnumMarked &&
         mediaString(key, "HardwareID", MEDIA_HARDWARE_ID) &&
         mediaString(key, "DeviceDesc", MEDIA_DESCRIPTION) &&
         mediaString(key, "Class", "MEDIA") &&
         mediaString(key, "ClassGUID", mediaGuid) &&
         WkPlatRegSetValue(key, "ConfigFlags", WK_REG_BINARY, &config, sizeof(config)) == WK_ERROR_SUCCESS &&
         mediaString(key, "Driver", m->Key) &&
         WkPlatRegFlushKey(key) == WK_ERROR_SUCCESS;
    WkPlatRegCloseKey(key);
    return ok;
}

static LONG mediaEnumEmpty(WK_HKEY key, BOOLEAN *empty)
{
    char name[2];
    ULONG chars = sizeof(name), type, bytes = 0;
    LONG error = WkPlatRegEnumValue(key, 0, name, &chars, &type, NULL, &bytes);
    if (error == WK_ERROR_NO_MORE_ITEMS)
        error = WkPlatRegEnumKey(key, 0, name, sizeof(name));
    *empty = error == WK_ERROR_NO_MORE_ITEMS;
    return *empty || error == WK_ERROR_MORE_DATA ? WK_ERROR_SUCCESS : error;
}

static BOOLEAN mediaDeleteEnum(WK_MEDIA *m)
{
    char path[sizeof(MEDIA_ENUM) + sizeof(m->Id)];
    WK_HKEY key;
    LONG error;
    BOOLEAN owned;
    int owner;

    mediaPath(path, MEDIA_ENUM, m->Id);
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    if (error != WK_ERROR_SUCCESS) return mediaAbsent(error);
    /* An unreadable owner value proves nothing either way: keep the leaf
     * and the state that names it, and retry. */
    owner = mediaRegistryIdState(key, MEDIA_OWNER, m->Id);
    if (owner < 0) {
        WkPlatRegCloseKey(key);
        return FALSE;
    }
    owned = owner > 0;
    if (!owned && m->EnumReserved) error = mediaEnumEmpty(key, &owned);
    WkPlatRegCloseKey(key);
    if (error != WK_ERROR_SUCCESS) return FALSE;
    if (!owned && (!m->EnumCreated || m->EnumMarked)) return !m->EnumCreated;
    error = WkPlatRegDeleteKey(WK_HKEY_LOCAL_MACHINE, path);
    return error == WK_ERROR_SUCCESS || mediaAbsent(error);
}

static BOOLEAN mediaDeleteKey(WK_MEDIA *m)
{
    char path[sizeof(MEDIA_CLASS) + sizeof(m->Key)];
    WK_HKEY key, journal;
    LONG error;
    BOOLEAN owned;
    if (!m->KeyCreated) return TRUE;
    /* A failed deletion must keep the class slot reserved by its journal. */
    if (!mediaDeleteEnum(m)) return FALSE;
    mediaPath(path, MEDIA_CLASS, m->Key);
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    if (error == WK_ERROR_SUCCESS) {
        owned = mediaOwned(key, m->Id);
        WkPlatRegCloseKey(key);
        if (!owned && (m->Bound || m->KeyMarked)) return FALSE;
        /* Windows 95's registry delete removes the private subtree. */
        error = WkPlatRegDeleteKey(WK_HKEY_LOCAL_MACHINE, path);
        if (!mediaAbsent(error) && error != WK_ERROR_SUCCESS) return FALSE;
    } else if (!mediaAbsent(error)) return FALSE;
    error = m->Journaled ? WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, MEDIA_JOURNAL, &journal) : WK_ERROR_FILE_NOT_FOUND;
    if (error == WK_ERROR_SUCCESS) {
        error = WkPlatRegDeleteValue(journal, m->Key + 6);
        WkPlatRegCloseKey(journal);
        if (error != WK_ERROR_SUCCESS && !mediaAbsent(error)) return FALSE;
    } else if (!mediaAbsent(error)) return FALSE;
    plogPair(("MEDIA %s: key delete %s", m->Id, m->Key), ("MEDIA: key delete"));
    m->KeyCreated = FALSE;
    return TRUE;
}

static VOID mediaRemoved(WK_MEDIA *m)
{
    ULONG token = WkPlatDisable();
    m->Started = FALSE;
    m->Retiring = m->Removed = TRUE;
    WkPlatRestore(token);
}

static BOOLEAN mediaRemove(WK_MEDIA *m)
{
    WK_DEVNODE live;
    WK_CONFIGRET status;
    if (!m->Created) return mediaDeleteKey(m);
    status = WkTree->LocateDevNode(&live, m->Id, 0);
    if (status == WK_CR_SUCCESS) {
        status = WkTree->QueryRemoveSubTree(live, WK_CM_REMOVE_UI_NOT_OK);
        if (status == WK_CR_SUCCESS) {
            status = WkTree->RemoveSubTree(live, WK_CM_REMOVE_UI_NOT_OK);
            if (status == WK_CR_SUCCESS) {
                mediaRemoved(m);
                plogPair(("MEDIA %s: remove child %lx", m->Id, live),
                    ("MEDIA: remove child"));
                status = WkTree->LocateDevNode(&live, m->Id, 0);
            }
        }
    }
    if (status != WK_CR_NO_SUCH_DEVNODE) return FALSE;
    mediaRemoved(m);
    return mediaDeleteKey(m);
}

static BOOLEAN mediaRecover(VOID)
{
    WK_HKEY journal;
    LONG error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, MEDIA_JOURNAL, &journal);
    BOOLEAN complete = TRUE;
    ULONG index = 0;
    char *name;
    const ULONG nameCapacity = 16384;
    if (error != WK_ERROR_SUCCESS) return mediaAbsent(error);
    name = WkPoolAllocate(nameCapacity);
    if (!name) {
        WkPlatRegCloseKey(journal);
        return FALSE;
    }
    for (;;) {
        WK_MEDIA *m;
        char id[sizeof(((WK_MEDIA *)0)->Id)];
        ULONG type, chars = nameCapacity, bytes = 0;
        error = WkPlatRegEnumValue(journal, index, name, &chars, &type, NULL, &bytes);
        if (error == WK_ERROR_NO_MORE_ITEMS) break;
        if (error == WK_ERROR_MORE_DATA) { ++index; continue; }
        if (error != WK_ERROR_SUCCESS) {
            complete = FALSE;
            break;
        }
        if (chars >= nameCapacity) { ++index; continue; }
        name[chars] = 0;
        bytes = sizeof(id);
        error = WkPlatRegQueryValue(journal, name, &type, id, &bytes);
        if (mediaAbsent(error)) { ++index; continue; }
        if (!mediaClassKey(name) || error == WK_ERROR_MORE_DATA ||
            (error == WK_ERROR_SUCCESS && (type != WK_REG_SZ || bytes != sizeof(id) ||
             id[bytes - 1] || !mediaId(id)))) {
            /* A malformed private journal value authorizes no tree or
             * class-key operation. Discard only the value. */
            error = WkPlatRegDeleteValue(journal, name);
            if (error == WK_ERROR_SUCCESS || mediaAbsent(error)) continue;
        }
        if (error != WK_ERROR_SUCCESS) {
            ++index;
            complete = FALSE;
            continue;
        }
        m = WkPoolAllocate(sizeof(*m));
        if (!m) { complete = FALSE; break; }
        zero(m, sizeof(*m));
        mediaPath(m->Key, "MEDIA\\", name);
        copy(m->Id, id, bytes);
        m->Bound = m->KeyCreated = m->Created = m->Journaled = TRUE;
        /* Verify ownership before acting on the recorded device ID. */
        {
            char path[sizeof(MEDIA_CLASS) + sizeof(m->Key)];
            WK_HKEY key;
            int owner, reserved = 0;
            mediaPath(path, MEDIA_CLASS, m->Key);
            error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
            owner = mediaAbsent(error) ? 1 : -1;
            if (error == WK_ERROR_SUCCESS) {
                owner = mediaRegistryIdState(key, MEDIA_OWNER, m->Id);
                /* The reservation is read before any removal; an
                 * unreadable one keeps the record for a retry, as an
                 * unreadable owner does. */
                if (owner > 0) reserved = mediaRegistryIdState(key, MEDIA_ENUM_RESERVED, m->Id);
                if (reserved < 0) owner = -1;
                m->EnumReserved = reserved > 0;
                WkPlatRegCloseKey(key);
            }
            if (!owner) {
                /* The journal is written before the class owner marker,
                 * so an interrupted publication can leave a journaled
                 * slot whose key carries no marker, or another one. The
                 * value then proves no ownership: keep the key and any
                 * devnode, discard only the value and go on. */
                WkPoolFree(m);
                error = WkPlatRegDeleteValue(journal, name);
                if (error == WK_ERROR_SUCCESS || mediaAbsent(error)) continue;
                ++index;
                complete = FALSE;
                continue;
            }
            if (owner < 0) {
                ++index;
                complete = FALSE;
                WkPoolFree(m);
                continue;
            }
        }
        if (!mediaRemove(m)) {
            ++index;
            complete = FALSE;
        }
        WkPoolFree(m);
    }
    WkPoolFree(name);
    WkPlatRegCloseKey(journal);
    return complete;
}

static BOOLEAN mediaNextId(char *id)
{
    static const char digits[] = "0123456789ABCDEF";
    WK_HKEY key;
    ULONG serial = 0, bytes = sizeof(serial), type;
    LONG error;
    BOOLEAN ok = FALSE;
    unsigned i;
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, MEDIA_SETTINGS, &key) != WK_ERROR_SUCCESS) return FALSE;
    error = WkPlatRegQueryValue(key, "Serial", &type, &serial, &bytes);
    if (mediaAbsent(error) || (error == WK_ERROR_SUCCESS && type == 4 && bytes == sizeof(serial))) {
        if (++serial && WkPlatRegSetValue(key, "Serial", 4, &serial, sizeof(serial)) == WK_ERROR_SUCCESS &&
            WkPlatRegFlushKey(key) == WK_ERROR_SUCCESS) {
            copy(id, MEDIA_ID, sizeof(MEDIA_ID));
            for (i = 0; i < 8; ++i) id[sizeof(MEDIA_ID) - 1 + i] = digits[(serial >> (28 - 4*i)) & 15];
            ok = TRUE;
        }
    }
    WkPlatRegCloseKey(key);
    return ok;
}

static WK_CONFIGRET mediaPublish(WK_NODE *node)
{
    WK_MEDIA *m = WkPoolAllocate(sizeof(*m));
    WK_DEVNODE child = 0;
    WK_CONFIGRET status = WK_CR_FAILURE, observed;
    unsigned long flags, problem;
    ULONG token;
    BOOLEAN enabled, current, started;
    PCSTR stage;
    if (!m) {
        plogPair(("MEDIA %s: stage before create failed, out of memory", node->DeviceId),
            ("MEDIA stack %lu: stage before create failed, out of memory", node->Number));
        return WK_CR_OUT_OF_MEMORY;
    }
    zero(m, sizeof(*m));
    m->Node = node;
    if (!++mediaReference) ++mediaReference;
    m->Reference = mediaReference;
    m->Parent = node->Devnode;
    m->ParentGeneration = node->AudioStartGeneration;
    /* CONFIGMG may load MMDEVLDR for this child. The service is needed
     * only when the loader calls us back to register the driver. */
    stage = "parent is not ready";
    if (!mediaConfigParent(m)) goto unused;
    token = WkPlatDisable();
    current = mediaEligible(node->MediaPins) && mediaScanned == mediaEpoch && !shutdownBegun;
    if (current) copy(&m->Pins, node->MediaPins, sizeof(m->Pins));
    WkPlatRestore(token);
    stage = "inventory changed";
    if (!current) goto unused;
    stage = "device identity unavailable";
    if (!mediaNextId(m->Id) || WkTree->LocateDevNode(&child, m->Id, 0) != WK_CR_NO_SUCH_DEVNODE) goto unused;
    copy(m->Key, "MEDIA\\", 7);
    token = WkPlatDisable();
    m->Next = mediaList;
    mediaList = m;
    WkPlatRestore(token);
    stage = NULL;
    if (!mediaAllocateKey(m)) stage = "software key";
    else if (!mediaSetting(&enabled, NULL) || !enabled) stage = "enablement";
    else if (!mediaConfigParent(m)) stage = "parent";
    else if (!mediaLiveOwner(m)) stage = "ownership";
    else if (!mediaWriteEnum(m)) stage = "hardware key";
    if (stage) {
        plogPair(("MEDIA %s: stage before create failed, %s", m->Id, stage),
            ("MEDIA stack %lu: stage before create failed, %s", node->Number, stage));
        goto rollback;
    }
    plogPair(("MEDIA %s: stage before create ready, key %s", m->Id, m->Key),
        ("MEDIA stack %lu: stage before create ready", node->Number));
    status = WkTree->CreateDevNode(&child, m->Id, m->Parent, WK_CM_CREATE_DEVNODE_NORMAL);
    plogPair(("MEDIA %s: create child %lx result %lx", m->Id, child, status),
        ("MEDIA stack %lu: create child result %lx", node->Number, status));
    if (status != WK_CR_SUCCESS) goto rollback;
    m->Created = TRUE;
    token = WkPlatDisable();
    current = !mediaChild(child);
    if (current) m->Child = child;
    WkPlatRestore(token);
    if (!current) { status = WK_CR_FAILURE; goto rollback; }
    if (!mediaSetting(&enabled, NULL) || !enabled ||
        !mediaConfigParent(m) || !mediaLiveOwner(m)) {
        status = WK_CR_FAILURE;
        goto rollback;
    }
    token = WkPlatDisable();
    current = mediaParent(m) && mediaScanned == mediaEpoch &&
        mediaSame(&m->Pins, node->MediaPins) && !shutdownBegun;
    if (current) m->Bound = TRUE;
    WkPlatRestore(token);
    if (!current) { status = WK_CR_FAILURE; goto rollback; }
    plogPair(("MEDIA %s: publish child %lx parent %lx key %s", m->Id, child, m->Parent, m->Key),
        ("MEDIA stack %lu: publish child", node->Number));
    token = WkPlatDisable();
    started = m->Started;
    WkPlatRestore(token);
    if (!(started && WkTree->GetDevNodeStatus(&flags, &problem, child, 0) == WK_CR_SUCCESS &&
        (flags & WK_DN_STARTED) && !(flags & WK_DN_HAS_PROBLEM))) {
        status = WkCmSetupDevNode(child, WK_CM_SETUP_DEVNODE_READY);
        observed = WkTree->GetDevNodeStatus(&flags, &problem, child, 0);
        if (observed != WK_CR_SUCCESS) flags = problem = ~0UL;
        plogPair(("MEDIA %s: setup child %lx result %lx status %lx problem %lx", m->Id, child, status, flags, problem),
            ("MEDIA stack %lu: setup child result %lx status %lx problem %lx", node->Number, status, flags, problem));
    } else observed = WK_CR_SUCCESS;
    if (status == WK_CR_SUCCESS) {
        if (observed == WK_CR_SUCCESS && (flags & WK_DN_HAS_PROBLEM)) status = WK_CR_FAILURE;
        else {
            token = WkPlatDisable();
            m->StartChecks = 3;
            WkPlatRestore(token);
            return WK_CR_SUCCESS;
        }
    }
rollback:
    token = WkPlatDisable();
    m->Started = FALSE;
    m->Retiring = TRUE;
    WkPlatRestore(token);
    plogPair(("MEDIA %s: publish rollback result %lx", m->Id, status),
        ("MEDIA stack %lu: publish rollback result %lx", node->Number, status));
    if (mediaRemove(m)) mediaRemoved(m);
    return WK_CR_FAILURE;
unused:
    plogPair(("MEDIA %s: stage before create failed, %s", node->DeviceId, stage),
        ("MEDIA stack %lu: stage before create failed, %s", node->Number, stage));
    WkPoolFree(m);
    return status;
}

static WK_MEDIA *mediaForNode(WK_NODE *node)
{
    WK_MEDIA *m;
    for (m = mediaList; m; m = m->Next)
        if (m->Node == node && (!m->Removed || m->KeyCreated)) return m;
    return NULL;
}

static VOID mediaSetEnabled(BOOLEAN enabled)
{
    if (enabled != mediaEnabled) {
        mediaEnabled = enabled;
        ++mediaEpoch;
    }
}

static BOOLEAN mediaNeedsRemove(const WK_MEDIA *m, BOOLEAN scanned)
{
    return m->Retiring || m->Removed || !mediaEnabled || !mediaParent(m) ||
        (scanned && !mediaEligible(m->Node->MediaPins));
}

static BOOLEAN mediaNeedsReplace(const WK_MEDIA *m, BOOLEAN scanned)
{
    return scanned && !m->Quiesced && !mediaNeedsRemove(m, scanned) &&
        !mediaSame(&m->Pins, m->Node->MediaPins) && !WkAudioHasStreams(m->Child);
}

static WK_CONFIGRET mediaAppy(VOID)
{
    WK_MEDIA *m, **link;
    WK_NODE *node;
    ULONG token;
    BOOLEAN retry = FALSE, enabled;
    if (!mediaSetting(&enabled, NULL)) return WK_CR_FAILURE;
    token = WkPlatDisable();
    mediaSetEnabled(enabled);
    WkPlatRestore(token);
    if (!mediaRecovered) {
        mediaRecovered = mediaRecover();
        plog("MEDIA: recovery journal %s", mediaRecovered ? "complete" : "incomplete");
        if (!mediaRecovered) return WK_CR_FAILURE;
    }
    /* Only this appy slot inserts and unlinks records. Callbacks may
     * change flags and class references while CONFIGMG is running. */
    for (link = &mediaList; (m = *link) != NULL;) {
        BOOLEAN check, remove, replace, retirement, scanned;
        token = WkPlatDisable();
        check = m->StartChecks && !m->Retiring && !m->Removed;
        if (check) --m->StartChecks;
        WkPlatRestore(token);
        if (check) {
            unsigned long status, problem;
            if (WkTree->GetDevNodeStatus(&status, &problem, m->Child, 0) == WK_CR_SUCCESS) {
                token = WkPlatDisable();
                if (status & WK_DN_HAS_PROBLEM) m->Retiring = TRUE;
                if (m->Started && (status & WK_DN_STARTED)) m->StartChecks = 0;
                WkPlatRestore(token);
            }
        }
        token = WkPlatDisable();
        scanned = mediaScanned == mediaEpoch;
        retirement = m->KeyCreated && mediaNeedsRemove(m, scanned);
        replace = m->KeyCreated && !retirement && mediaNeedsReplace(m, scanned);
        remove = replace || (retirement && (!mediaParent(m) || m->Removed || !WkAudioHasStreams(m->Child)));
        /* Block an OPEN from committing after the stream-count check. */
        if (remove) m->Retiring = TRUE;
        else if (!m->KeyCreated && m->Retiring) m->Removed = TRUE;
        WkPlatRestore(token);
        if (replace) plogPair(("MEDIA %s: replace child %lx", m->Id, m->Child),
            ("MEDIA: replace child"));
        if (remove && !mediaRemove(m)) {
            if (replace) {
                token = WkPlatDisable();
                if (!m->Removed && m->Started) m->Retiring = FALSE;
                WkPlatRestore(token);
            }
            retry = TRUE;
        }
        token = WkPlatDisable();
        if (m->Removed && !m->KeyCreated) {
            /* An outstanding EXIT must still target the old child handle. */
            m->Node = NULL;
            if (!m->Classes && !WkAudioHasStreams(m->Child)) {
                *link = m->Next;
                WkPlatRestore(token);
                WkPoolFree(m);
                continue;
            }
        }
        link = &m->Next;
        WkPlatRestore(token);
    }
    for (node = nodes; node; node = node->Next) {
        BOOLEAN publish;
        token = WkPlatDisable();
        publish = mediaEnabled && mediaScanned == mediaEpoch && node->State == NODE_STARTED &&
            node->Devnode && mediaEligible(node->MediaPins) && !mediaForNode(node);
        WkPlatRestore(token);
        if (publish && mediaPublish(node) != WK_CR_SUCCESS) retry = TRUE;
    }
    return retry ? WK_CR_FAILURE : WK_CR_SUCCESS;
}

static BOOLEAN mediaScan(VOID)
{
    WK_NODE *n;
    ULONG epoch = mediaEpoch;
    for (n = nodes; n; n = n->Next) {
        WK_MEDIA_PINS *old, *pins = NULL;
        ULONG token;
        if (mediaEnabled && n->State == NODE_STARTED && n->Devnode && !n->AudioRemoving && !n->RemoveOwed) {
            WK_INTERFACE *entry;
            ULONG count = 0;
            unsigned d;
            for (entry = interfaces; entry; entry = entry->Next)
                if (entry->Enabled && entry->Pdo == n->Pdo) break;
            if (entry) plogPair(("MEDIA %s: reconcile entered", n->DeviceId),
                ("MEDIA stack %lu: reconcile entered", n->Number));
            pins = WkPoolAllocate(sizeof(*pins));
            if (!pins) return FALSE;
            zero(pins, sizeof(*pins));
            for (d = 0; d < WK_AUDIO_DIRECTIONS; ++d) {
                if (WkAudioInventory(n->Pdo, d, pins->Pins[d], WK_AUDIO_MAX_PINS,
                    &pins->Count[d]) != WK_AUDIO_OK) {
                    WkPoolFree(pins);
                    return FALSE;
                }
                count += pins->Count[d];
            }
            if (entry || count) plogPair(("MEDIA %s: reconcile eligible pins %lu", n->DeviceId, count),
                ("MEDIA stack %lu: reconcile eligible pins %lu", n->Number, count));
            if (!count) {
                WkPoolFree(pins);
                pins = NULL;
                if (n->MediaPins && n->Pdo) WkAudioRemove(n->Pdo);
            }
        }
        token = WkPlatDisable();
        old = n->MediaPins;
        n->MediaPins = pins;
        WkPlatRestore(token);
        WkPoolFree(old);
    }
    mediaScanned = epoch;
    return TRUE;
}

static BOOLEAN queueMedia(VOID)
{
    WK_MEDIA *m;
    WK_NODE *n;
    BOOLEAN installed, enabled, scanned;
    PCSTR reason = NULL, id = NULL;
    ULONG stack = 0, now, token;
    /* Until the worker runs, this read would be made in the event's pass
     * itself (record 0021, section 3.5). WkPnpFileWorkerChanged wakes this
     * thread when the worker runs and when it is refused. */
    if (WkFileWorkerStatus() == WK_FILE_WORKER_PENDING) {
        mediaRetryAt = 0;                      /* no timed poll meanwhile */
        return FALSE;
    }
    if (!audioPolicyRead) readAudioPolicy();
    now = WkPlatMilliseconds();
    token = WkPlatDisable();
    if (mediaRetryAt && (LONG)(now - mediaRetryAt) < 0) {
        WkPlatRestore(token);
        return FALSE;
    }
    mediaRetryAt = now + MEDIA_RETRY_MS;
    if (!mediaRetryAt) mediaRetryAt = 1;
    WkPlatRestore(token);
    /* Poll enablement even if the Win16 retirement request cannot run. */
    if (!mediaSetting(&enabled, &installed)) return FALSE;
    if (shutdownBegun) return FALSE;       /* begun while the worker read it */
    token = WkPlatDisable();
    if (!installed && !mediaList && !enabled && !mediaEnabled) {
        mediaRetryAt = 0;
        WkPlatRestore(token);
        return FALSE;
    }
    mediaSetEnabled(enabled);
    scanned = mediaEpoch == mediaScanned;
    WkPlatRestore(token);
    if (!scanned) {
        mediaScanning = TRUE;
        scanned = mediaScan();
        mediaScanning = FALSE;
        if (!scanned) return FALSE;
    }
    token = WkPlatDisable();
    if (!mediaRecovered) reason = "journal recovery";
    for (m = mediaList; m && !reason; m = m->Next) {
        BOOLEAN streams = WkAudioHasStreams(m->Child);
        if (m->Removed) {
            if (m->KeyCreated || (!m->Classes && !streams)) reason = "retired presentation cleanup";
        } else if (m->StartChecks) reason = "start confirmation";
        else if (mediaNeedsReplace(m, TRUE)) reason = "inventory changed";
        else if (mediaNeedsRemove(m, TRUE) && (!streams || !mediaParent(m)))
            reason = "presentation retirement";
    }
    if (mediaEnabled)
        for (n = nodes; n && !reason; n = n->Next)
            if (mediaEligible(n->MediaPins) && !mediaForNode(n)) {
                reason = "eligible pins without a presentation";
                id = n->DeviceId;
                stack = n->Number;
            }
    if (reason) {
        nativePnp.Operation = NATIVE_MEDIA;
        nativePnp.Node = NULL;
        nativePnp.State = NATIVE_SUBMIT;
    }
    WkPlatRestore(token);
    if (reason) {
        if (stack) plogPair(("MEDIA %s: presentation owed, queued for %s", id ? id : "-", reason),
            ("MEDIA stack %lu: presentation owed, queued for %s", stack, reason));
        else plogPair(("MEDIA %s: presentation owed, queued for %s", id ? id : "-", reason),
            ("MEDIA: presentation owed, queued for %s", reason));
        WkPlatRequestPass();
    }
    return reason != NULL;
}

static VOID finishNativePnp(WK_CONFIGRET result)
{
    nativePnp.Result = result;
    nativePnp.State = NATIVE_DONE;
    WvKeSetEvent(&requestEvent, 0, FALSE);
}

/* Submission must also be outside the pass because CONFIGMG can call
 * back inline. Reserve the slot before entering CONFIGMG. */
VOID WkPnpSubmitNative(VOID)
{
    WK_CONFIGRET result;
    BOOLEAN media;
    ULONG token = WkPlatDisable();
    if (nativePnp.State != NATIVE_SUBMIT || shutdownBegun || gateRemoving ||
        WkSchedInPass() || WkFileCallerWaiting() || !WkTree->CallAtAppyTime) {
        WkPlatRestore(token);
        return;
    }
    if (nativePnp.Operation == NATIVE_REENUMERATE && (nativePnp.Node->State != NODE_STARTED ||
        !nativePnp.Node->Enumerator || nativePnp.Node->Devnode != nativePnp.Devnode)) {
        nativePnp.State = NATIVE_IDLE;
        WkPlatRestore(token);
        return;
    }
    nativePnp.State = NATIVE_QUEUED;
    media = nativePnp.Operation == NATIVE_MEDIA;
    WkPlatRestore(token);
    if (pnpTraceSinks()) {
        if (!media) pnpLogNode(pnpTraceSinks(), nativePnp.Node, ": native appy submission enter");
    }
    if (media) plog("MEDIA: requesting appy call");
    result = WkTree->CallAtAppyTime(appyRemove, NATIVE_APPY_REF, 0);
    if (media) plog("MEDIA: appy call requested, CONFIGRET %lx", result);
    if (pnpTraceSinks()) {
        pnpLogKey(pnpTraceSinks(), "", "", 0, "native appy submission leave %lx", result);
    }
    if (result != WK_CR_SUCCESS && nativePnp.State == NATIVE_QUEUED)
        finishNativePnp(result);
}

static VOID oweNativeEnum(WK_NODE *node)
{
    if (!node || node->State == NODE_REMOVED || !node->Devnode) return;
    node->NativeEnumAttempts = NATIVE_ATTEMPTS;
    node->NativeEnumPublicationOnly = FALSE;
    node->NativeRetryAt = 0;
    nativeWorkDue = TRUE;
}

static BOOLEAN nativeDescendantOwed(const WK_NODE *node)
{
    const WK_NODE *child;
    /* Newest first, so all descendants precede their parent. */
    for (child = nodes; child != node; child = child->Next)
        if (child->NativeRemoveOwed && within(child, node)) return TRUE;
    return FALSE;
}

static BOOLEAN canPublishChild(const WK_NODE *child, const WK_NODE *parent)
{
    return child->Parent == parent && child->State != NODE_REMOVED &&
        !child->Devnode && child->DeviceId[0];
}

static BOOLEAN childPublicationPending(const WK_NODE *parent)
{
    const WK_NODE *child;
    for (child = nodes; child != parent; child = child->Next)
        if (canPublishChild(child, parent)) return TRUE;
    return FALSE;
}

/* Poll after enumeration has had time to finish setting native status. */
static PCSTR childStatusSkip(WK_CONFIGRET result, unsigned long status, unsigned long problem)
{
    if (result != WK_CR_SUCCESS) return "skipped: status query failed";
    if (!(status & WK_DN_HAS_PROBLEM)) return "skipped: no problem";
    if (problem == WK_CM_PROB_NOT_CONFIGURED) return "skipped: not-configured";
    if (problem == WK_CM_PROB_FAILED_START || problem == WK_CM_PROB_DEVLOADER_NOT_READY ||
        problem == WK_CM_PROB_VXDLDR || problem == WK_CM_PROB_TOO_EARLY) return NULL;
    return "skipped: problem not in allowlist";
}

static BOOLEAN childNeedsSetup(WK_DEVNODE devnode, unsigned long *status, unsigned long *problem)
{
    WK_CONFIGRET result = WkTree->GetDevNodeStatus(status, problem, devnode, 0);
    return childStatusSkip(result, *status, *problem) == NULL;
}

static VOID queueChildWork(VOID)
{
    WK_NODE *node;
    ULONG now = WkPlatMilliseconds();
    childWorkDue = FALSE;
    for (node = nodes; node; node = node->Next) {
        WK_DEVNODE devnode = node->ChildWorkDevnode;
        ULONG generation = node->ChildWorkGeneration;
        ULONG token;
        unsigned long status = 0, problem = 0;
        WK_CONFIGRET result;
        PCSTR skip;
        if (node->ChildStatusDevnode) {
            if ((!node->Parent || !node->Parent->PublishingChildren) &&
                (LONG)(now - node->ChildStatusAt) >= 0) {
                WK_DEVNODE followup = node->ChildStatusDevnode;
                node->ChildStatusDevnode = 0;
                observeChildStatus(node, followup, node->PublicationGeneration, "publication follow-up", NULL);
            } else childWorkDue = TRUE;
        }
        if (!devnode) continue;
        if (!publishedChild(node, devnode, generation)) {
            node->ChildWorkDevnode = 0;
            if (!node->ChildRefreshPending)
                observeChildStatus(node, devnode, generation, "delayed setup",
                    node->State != NODE_NEW ? "skipped: not NODE_NEW" : "skipped: publication inactive");
            continue;
        }
        if (node->Parent->PublishingChildren || (LONG)(now - node->ChildWorkAt) < 0) {
            childWorkDue = TRUE;
            continue;
        }
        node->ChildWorkDevnode = 0;
        if (node->ChildRefreshPending) {
            char loader[256];
            skip = childRefreshSkip(node, devnode, generation, loader, sizeof(loader));
            if (skip) {
                observeChildStatus(node, devnode, generation, "delayed refresh skipped", skip);
                continue;
            }
            if (!NT_SUCCESS(queueRequest(REQUEST_CHILD_PROPERTIES, node, generation, NULL)) &&
                publishedChild(node, devnode, generation))
                armChildWork(node, devnode, generation, TRUE);
            continue;
        }
        skip = childSetupSkip(node, devnode, generation);
        if (skip) {
            observeChildStatus(node, devnode, generation, "delayed setup skipped", skip);
            continue;
        }
        result = WkTree->GetDevNodeStatus(&status, &problem, devnode, 0);
        skip = childStatusSkip(result, status, problem);
        logChildStatus(node, "delayed setup", result, status, problem, skip ? skip : "READY eligible");
        if (skip) continue;
        token = WkPlatDisable();
        nativePnp.Node = node;
        nativePnp.Devnode = devnode;
        nativePnp.PublicationGeneration = generation;
        nativePnp.Operation = NATIVE_CHILD_SETUP;
        nativePnp.State = NATIVE_SUBMIT;
        WkPlatRestore(token);
        WkPlatRequestPass();
        childWorkDue = TRUE;
        return;
    }
}

/* Ordinary PnP work. Only undelivered submissions and timed retries need
 * a timed wake. CONFIGMG or the gateway wakes the worker on completion. */
static BOOLEAN serveNativePnp(VOID)
{
    WK_NODE *node;
    ULONG now;
    BOOLEAN scanNativeWork;
    if (nativePnp.State == NATIVE_DONE) {
        WK_CONFIGRET result = nativePnp.Result;
        BOOLEAN retired = result == WK_CR_SUCCESS || result == WK_CR_INVALID_DEVNODE ||
            result == WK_CR_NO_SUCH_DEVNODE;
        node = nativePnp.Node;
        if (nativePnp.Operation == NATIVE_MEDIA) {
            if (result != WK_CR_SUCCESS) {
                ULONG token = WkPlatDisable();
                mediaRetryAt = WkPlatMilliseconds() + MEDIA_RETRY_MS;
                if (!mediaRetryAt) mediaRetryAt = 1;
                WkPlatRestore(token);
            }
        } else if (nativePnp.Operation == NATIVE_CHILD_SETUP) {
            /* ChildSetupTried is set at the call, even when CONFIGMG refuses READY. */
            if (node->ChildSetupRearms < CHILD_SETUP_REARMS &&
                canSetUpChild(node, nativePnp.Devnode, nativePnp.PublicationGeneration)) {
                ++node->ChildSetupRearms;
                armChildWork(node, nativePnp.Devnode, nativePnp.PublicationGeneration, FALSE);
            }
        } else if (nativePnp.Operation == NATIVE_REENUMERATE) {
            /* This completion is served before a queued restart. A stop
             * that prevented delivery must preserve the attempts. */
            if (node->State == NODE_STARTED && node->Enumerator &&
                node->Devnode == nativePnp.Devnode && node->NativeEnumAttempts && !nativeDescendantOwed(node)) {
                if (retired && (result != WK_CR_SUCCESS || !childPublicationPending(node))) {
                    node->NativeEnumAttempts = 0;
                    node->NativeEnumPublicationOnly = FALSE;
                }
                else if (--node->NativeEnumAttempts)
                    node->NativeRetryAt = WkPlatMilliseconds() + NATIVE_ENUM_RETRY_MS;
                else pnpLogNode(PNP_LOG_BOTH, node, ": reenumeration abandoned, CONFIGRET %lx", result);
            }
        } else if (nativePnp.Operation == NATIVE_REMOVE && (retired || !node->Devnode)) {
            invalidatePublication(node);
            node->Devnode = 0;
            node->NativeRemoveOwed = FALSE;
            oweNativeEnum(node->Parent);
        } else if (nativePnp.Operation == NATIVE_REMOVE) {
            if (!node->NativeRetryAt)
                pnpLogNode(PNP_LOG_BOTH, node, ": native removal still owed, CONFIGRET %lx", result);
            node->NativeRetryAt = WkPlatMilliseconds() + 1000;
        }
        nativePnp.State = NATIVE_IDLE;
    }
    if (gateRemoving || nativePnp.State == NATIVE_QUEUED || nativePnp.State == NATIVE_RUNNING) return FALSE;
    if (nativePnp.State == NATIVE_SUBMIT) {
        WkPlatRequestPass();
        return TRUE;
    }
    node = NULL;
    now = 0;
    scanNativeWork = nativeWorkDue;
    if (scanNativeWork) {
        nativeWorkDue = FALSE;
        now = WkPlatMilliseconds();
        node = nodes;
    }
    for (; node; node = node->Next) {
        if (!node->NativeRemoveOwed &&
            (!node->NativeEnumAttempts || node->State != NODE_STARTED || !node->Devnode ||
              (WkTree->CallAtAppyTime && !node->Enumerator))) continue;
        if (!node->NativeRemoveOwed && node->NativeEnumPublicationOnly && !childPublicationPending(node)) {
            node->NativeEnumAttempts = 0;
            node->NativeEnumPublicationOnly = FALSE;
            continue;
        }
        nativeWorkDue = TRUE;
        if (node->NativeRetryAt && (LONG)(now - node->NativeRetryAt) < 0) continue;
        if (nativeDescendantOwed(node)) continue;
        if (!WkTree->CallAtAppyTime) {
            WK_NODE *root = rootOf(node);
            /* Native removal needs an appy service. The local tree calls
             * its enumerator and gives new devnodes back synchronously
             * (vxd_tree31.c), so keep this inside the PnP worker's busy
             * section. As in relations(), the native calls log refusals. */
            node->NativeEnumAttempts = 0;
            node->NativeEnumPublicationOnly = FALSE;
            servingAny = TRUE;
            ++root->Busy;
            reenumerateNode(node);
            --root->Busy;
            servingAny = FALSE;
            break;
        }
        nativePnp.Node = node;
        nativePnp.Devnode = node->Devnode;
        nativePnp.Operation = node->NativeRemoveOwed ? NATIVE_REMOVE : NATIVE_REENUMERATE;
        nativePnp.State = NATIVE_SUBMIT;
        WkPlatRequestPass();
        break;
    }
    if (nativePnp.State == NATIVE_IDLE && WkTree->CallAtAppyTime) {
        /* A scan that ends in media still returns the scan's wake state. */
        if (isWindows95() && queueMedia() && !scanNativeWork) return TRUE;
        if (nativePnp.State == NATIVE_IDLE && childWorkDue) queueChildWork();
    }
    return nativeWorkDue || childWorkDue;
}

#ifdef WK_HOST_TEST
VOID WkPnpTestSetPublishingChildren(WK_DEVNODE parent, ULONG count)
{
    WK_NODE *node = nodeOfDevnode(parent);
    if (node) node->PublishingChildren = count;
}

BOOLEAN WkPnpTestServeNativeScan(VOID)
{
    nativeWorkDue = TRUE;
    return serveNativePnp();
}
#endif

/* told: the stacks are sent SURPRISE_REMOVAL (asked for, or owed by a
 * removal that waited); native: the devnode is retired as after a surprise
 * removal, by an appy removal, not by CONFIGMG's own CONFIG_REMOVE. */
static int removeStack(WK_NODE *node, BOOLEAN told, BOOLEAN native)
{
    WK_NODE *child;
    BOOLEAN deleted, reserved = FALSE;
    /* A removal that waits for the memory of its IRPs is not overtaken by
     * another that would retire the stack without them (the waiting one
     * is served again by the worker). */
    if (!shutdownBegun && node->State != NODE_REMOVED && subtreePending(node) && !holdRemovalIrps(node)) {
        node->StateRemoveOwed = TRUE;
        node->OwedSurprise = (BOOLEAN)(node->OwedSurprise || told);
        stateRemovalsOwed = TRUE;
        return REMOVAL_DEFERRED;
    }
    reserved = (BOOLEAN)(!shutdownBegun && node->State != NODE_REMOVED && subtreePending(node));
    /* An owed surprise is told whichever removal retires the stack, and
     * to the stacks below it, as when the waiting removal is served. */
    told = (BOOLEAN)(told || node->OwedSurprise);
    retireDeferredStart(node);
    for (child = nodes; child; child = child->Next) {
        if (child->Parent == node && child->State != NODE_REMOVED) removeStack(child, told, native);
        if (native && shutdownBegun) {
            /* The shutdown takes the rest: what was reserved for this
             * removal (this stack and the ones below it not reached) is
             * given back here, since no owed flag may be left to find it;
             * a stack whose own removal is owed is left to the worker's
             * sweep, which gives its reservations back at the shutdown. */
            if (reserved) dropUnowedReservations(node);
            return REMOVAL_DONE;
        }
    }
    if (dmaRetire && node->Pdo) dmaRetire(node->Pdo, TRUE);
    retireNodeAudio(node);
    /* A PDO deleted by another while the node was stopped still has the
     * filters attached above it: they are sent REMOVE_DEVICE, which may free
     * a node's own PDO, whose base reference the delete consumed. A bus
     * driver's child PDO stays allocated by the node's relations reference,
     * dropped below. */
    deleted = node->Pdo && pdoDeleted(node);
    if (node->Pdo && (deleted ? WvIoGetAttachedDevice(node->Pdo) != node->Pdo :
            (node->Added || !node->OwnPdo || WvIoGetAttachedDevice(node->Pdo) != node->Pdo))) {
        if (told && (node->State == NODE_STARTED || node->State == NODE_STOPPED ||
                (node->OwedSurprise && node->State == NODE_FAILED)))
            pnpLogNode(PNP_LOG_BOTH, node, ": SURPRISE_REMOVAL %08lx", simplePnp(node, IRP_MN_SURPRISE_REMOVAL));
        pnpLogNode(PNP_LOG_BOTH, node, ": REMOVE_DEVICE %08lx", simplePnp(node, IRP_MN_REMOVE_DEVICE));
    }
    nodeInterfacesGone(node);
    WkNoticeDrop(node);
    invalidatePublication(node);
    node->State = NODE_REMOVED;
    node->StateRemoveOwed = FALSE;
    node->OwedSurprise = FALSE;
    if (reserved) dropRemovalIrps(node);   /* what the guard took and the stacks did not use */
    node->Enumerator = FALSE;
    WkNotifyTarget(node, WK_TARGET_COMPLETE);
    node->NativeEnumAttempts = 0;
    node->NativeRetryAt = 0;
    node->NativeDiscoveryAt = 0;
    if (node->Devnode && node->Parent) {
        if (native && WkTree->CallAtAppyTime) {
            node->NativeRemoveOwed = TRUE;
            nativeWorkDue = TRUE;
        } else {
            if (!WkTree->CallAtAppyTime) WkTree->RemoveSubTree(node->Devnode, 0);
            /* For CONFIG_REMOVE, CONFIGMG itself is removing the subtree. */
            node->Devnode = 0;
        }
    }
    if (node->Pdo) {
        if (node->OwnPdo) { if (!deleted) WvIoDeleteDevice(node->Pdo); }
        else WkObjectDereference(node->Pdo);   /* the relations' reference */
        node->Pdo = NULL;
    }
    freeNodeIds(node);
    return REMOVAL_DONE;
}

static int removeNode(WK_NODE *node, BOOLEAN surprise)
{
    return removeStack(node, surprise, surprise);
}

static VOID newChild(WK_NODE *parent, PDEVICE_OBJECT pdo)
{
    WK_NODE *node = WkPoolAllocate(sizeof(*node));
    if (!node) {
        WkObjectDereference(pdo);
        return;
    }
    node->Parent = parent;
    node->Pdo = pdo;
    node->Present = TRUE;
    node->State = NODE_NEW;
    node->Number = ++nodeCount;
    node->Next = nodes;
    nodes = node;
    node->IdDevice = queryId(node, BusQueryDeviceID);
    node->IdInstance = queryId(node, BusQueryInstanceID);
    node->IdHardware = queryId(node, BusQueryHardwareIDs);
    node->IdCompatible = queryId(node, BusQueryCompatibleIDs);
    node->Description = queryText(node);
    queryCapabilities(node);
    if (!node->IdInstance) node->IdInstance = widen("0");
    /* An instance id unique only among its siblings is qualified with the
     * parent, as NT's PnP manager and WDMHOST.SYS do: CONFIGMG keeps one
     * devnode per id, and two controllers' root hubs both answer 0. */
    if (!node->IdDevice || !WkPnpChildDevnodeId(node->IdDevice, node->IdInstance,
            (node->HaveCaps && node->Capabilities.UniqueID) ? NULL : parent->DeviceId,
            node->DeviceId, sizeof(node->DeviceId))) {
        plogPair(("child of %s gave no device id", parent->DeviceId),
            ("child of stack %lu gave no device id", parent->Number));
        node->DeviceId[0] = 0;
        return;
    }
    {
        char ids[200];

        pnpRing("child stack %lu of stack %lu", node->Number, parent->Number);
        if (node->IdHardware && WkPnpMultiToComma(node->IdHardware, ids, sizeof(ids)))
            pnpPort("child %s of %s: hardware ids %s", node->DeviceId, parent->DeviceId, ids);
        else
            pnpPort("child %s of %s", node->DeviceId, parent->DeviceId);
    }
}


/* CONFIGMG calls the two handlers of "CONFIGMG's side" below: each call is an entry of the
 * VMM's, which takes WINWDM's FS and a chain of its own for what it runs and
 * puts the caller's back (design record 0007, section 4, step 3), through
 * an assembly entry of vxd_plat.asm, which takes the ESP CONFIGMG called
 * with before any C runs. The host tests call the C handlers. */
WK_CONFIGRET __cdecl WkPnpConfigHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags);
WK_CONFIGRET __cdecl WkPnpEnumHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE child, WK_DEVNODE parent, unsigned long flags);
#ifdef WK_HOST_TEST
#define configHandler WkPnpConfigHandler
#define enumHandler WkPnpEnumHandler
#else
WK_CONFIGRET __cdecl WkSehConfigThunk(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags);
WK_CONFIGRET __cdecl WkSehEnumThunk(unsigned long function, unsigned long subFunction,
    WK_DEVNODE child, WK_DEVNODE parent, unsigned long flags);
#define configHandler WkSehConfigThunk
#define enumHandler WkSehEnumThunk
#endif

static WK_CONFIGRET reenumerateNode(WK_NODE *node)
{
    WK_CONFIGRET result;
    unsigned long flags = WK_CM_REENUMERATE_NORMAL;
    if (!node->Enumerator) {
        if (WkTree->CallAtAppyTime) return WK_CR_FAILURE;
        result = WkTree->RegisterEnumerator(node->Devnode, enumHandler, WK_CM_REGISTER_ENUMERATOR_SOFTWARE);
        node->Enumerator = result == WK_CR_SUCCESS;
        pnpLogNode(PNP_LOG_BOTH, node, ": Register_Enumerator %lx", result);
        if (result != WK_CR_SUCCESS) return result;
    }
    plogTracePair(("%s: Reenumerate_DevNode enter parent %lx flags %lx pass %u thread %u irql %u",
        node->DeviceId, node->Devnode, flags, WkSchedInPass(), WkSchedInThread(), WkIrql),
        ("stack %lu: Reenumerate_DevNode enter flags %lx pass %u thread %u irql %u", node->Number, flags, WkSchedInPass(), WkSchedInThread(), WkIrql));
    result = WkTree->ReenumerateDevNode(node->Devnode, flags);
    pnpLogNode(PNP_LOG_BOTH, node, ": Reenumerate_DevNode %lx", result);
    return result;
}

static WK_NODE *childOfPdo(WK_NODE *parent, PDEVICE_OBJECT pdo)
{
    WK_NODE *child;
    for (child = nodes; child; child = child->Next)
        if (child->Parent == parent && child->Pdo == pdo && child->State != NODE_REMOVED) return child;
    return NULL;
}

static NTSTATUS relations(WK_NODE *node, BOOLEAN nativePull)
{
    PIRP irp;
    ULONG_PTR information = 0;
    PDEVICE_RELATIONS list;
    NTSTATUS status;
    WK_NODE *child;
    BOOLEAN changed = FALSE, removed = FALSE;
    ULONG i;
    /* A request queued before the node stopped or went is stale now. */
    if (node->State != NODE_STARTED || !node->Pdo) return STATUS_UNSUCCESSFUL;
    irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_RELATIONS);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    IoGetNextIrpStackLocation(irp)->Parameters.QueryDeviceRelations.Type = BusRelations;
    status = send(node, irp, &information);
    list = (PDEVICE_RELATIONS)information;
    pnpLogNode(PNP_LOG_BOTH, node, ": BusRelations %08lx, %lu device(s)",
        status, NT_SUCCESS(status) && list ? list->Count : 0);
    /* Only an answer changes the set of children: a failed query (or no
     * bus driver at all) leaves them as they are. */
    if (!NT_SUCCESS(status)) return status;
    for (child = nodes; child; child = child->Next)
        if (child->Parent == node) child->Present = FALSE;
    if (list) {
        for (i = 0; i < list->Count; ++i) {
            child = childOfPdo(node, list->Objects[i]);
            if (child) {
                child->Present = TRUE;
                WkObjectDereference(list->Objects[i]);
                list->Objects[i] = NULL;
            }
        }
    }
    for (child = nodes; child && !shutdownBegun; child = child->Next)
        if (child->Parent == node && !child->Present && child->State != NODE_REMOVED) {
            pnpLogNode(PNP_LOG_BOTH, child, ": gone");
            if (child->Devnode) changed = removed = TRUE;
            removeNode(child, TRUE);
        }
    if (list) {
        for (i = 0; i < list->Count; ++i)
            if (list->Objects[i]) {
                if (shutdownBegun || childOfPdo(node, list->Objects[i]))
                    WkObjectDereference(list->Objects[i]);
                else {
                    newChild(node, list->Objects[i]);
                    changed = TRUE;
                }
            }
        WkPoolFree(list);
    }
    if (!shutdownBegun && node->Devnode) {
        if (!WkTree->CallAtAppyTime) {
            if (changed) reenumerateNode(node);
        } else if (removed || (changed && nativeDescendantOwed(node))) {
            oweNativeEnum(node);
        } else if (!nativePull && !node->NativeEnumAttempts && childPublicationPending(node)) {
            oweNativeEnum(node);
            node->NativeEnumPublicationOnly = TRUE;
        }
    }
    return status;
}

static VOID cancelNode(WK_NODE *node);

/* QUERY_STOP_DEVICE or QUERY_REMOVE_DEVICE, children first for a removal;
 * a refusal anywhere is cancelled where it was agreed and returned, so that
 * CONFIGMG's answer is the stack's (record 0004, section 3.9). */
static NTSTATUS queryNode(WK_NODE *node, ULONG what)
{
    NTSTATUS status;
    WK_NODE *child;
    if (node->State != NODE_STARTED) return STATUS_SUCCESS;
    if (what == QUERY_REMOVE)
        for (child = nodes; child; child = child->Next)
            if (child->Parent == node && child->State == NODE_STARTED) {
                status = queryNode(child, QUERY_REMOVE);
                if (!NT_SUCCESS(status)) {
                    WK_NODE *other;
                    for (other = nodes; other; other = other->Next)
                        if (other->Parent == node && other->QueryRemove) cancelNode(other);
                    return status;
                }
            }
    /* Those that asked to be told of the device are asked before its stack. */
    status = what == QUERY_REMOVE ? WkNotifyTarget(node, WK_TARGET_QUERY_REMOVE) : STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) pnpLogNode(PNP_LOG_BOTH, node, ": removal refused by a notification, %08lx", status);
    else {
        status = simplePnp(node, (UCHAR)(what == QUERY_STOP ? IRP_MN_QUERY_STOP_DEVICE : IRP_MN_QUERY_REMOVE_DEVICE));
        pnpLogNode(PNP_LOG_BOTH, node, ": %s %08lx",
            what == QUERY_STOP ? "QUERY_STOP_DEVICE" : "QUERY_REMOVE_DEVICE", status);
        if (!NT_SUCCESS(status)) {
            simplePnp(node, (UCHAR)(what == QUERY_STOP ? IRP_MN_CANCEL_STOP_DEVICE : IRP_MN_CANCEL_REMOVE_DEVICE));
            if (what == QUERY_REMOVE) WkNotifyTarget(node, WK_TARGET_CANCELLED);
        }
    }
    if (!NT_SUCCESS(status)) {
        /* The children already agreed to the removal: they are told too. */
        if (what == QUERY_REMOVE)
            for (child = nodes; child; child = child->Next)
                if (child->Parent == node && child->QueryRemove) cancelNode(child);
        return status;
    }
    if (what == QUERY_STOP) node->QueryStop = TRUE;
    else node->QueryRemove = TRUE;
    return STATUS_SUCCESS;
}

static VOID cancelNode(WK_NODE *node)
{
    WK_NODE *child;
    if (node->QueryStop) {
        pnpLogNode(PNP_LOG_BOTH, node, ": CANCEL_STOP_DEVICE %08lx", simplePnp(node, IRP_MN_CANCEL_STOP_DEVICE));
        node->QueryStop = FALSE;
    }
    if (node->QueryRemove) {
        pnpLogNode(PNP_LOG_BOTH, node, ": CANCEL_REMOVE_DEVICE %08lx", simplePnp(node, IRP_MN_CANCEL_REMOVE_DEVICE));
        node->QueryRemove = FALSE;
        WkNotifyTarget(node, WK_TARGET_CANCELLED);
        for (child = nodes; child; child = child->Next)
            if (child->Parent == node) cancelNode(child);
    }
}

static WK_SYNC *serving;                /* the waiting record of the request being served */

/* Before the first STOP_DEVICE of a request that CONFIGMG waits for: from
 * here its caller waits for the stops however long they take, so CONFIGMG is
 * never told of a failure for a stack that ends up stopped. FALSE: CONFIGMG
 * stopped waiting while the query was out and was told so. */
static BOOLEAN commitStop(BOOLEAN commit)
{
    ULONG token;
    BOOLEAN withdrawn;
    if (!serving) return TRUE;
    token = WkPlatDisable();
    withdrawn = serving->Withdrawn != 0;
    if (!withdrawn && commit) serving->Committed = 1;
    WkPlatRestore(token);
    return !withdrawn;
}

static NTSTATUS stopNode(WK_NODE *node)
{
    NTSTATUS status;
    retireDeferredStart(node);
    if (node->State != NODE_STARTED) return STATUS_SUCCESS;
    if (!node->QueryStop) {
        status = queryNode(node, QUERY_STOP);
        if (!NT_SUCCESS(status)) return status;   /* the stack keeps running */
    }
    /* A caller that cannot let the file worker run keeps its deadline: the
     * stop could wait for the worker without end. */
    if (!commitStop(WkFileCallerYields())) {
        cancelNode(node);
        return STATUS_CANCELLED;
    }
    retireNodeAudio(node);
    status = simplePnp(node, IRP_MN_STOP_DEVICE);
    pnpLogNode(PNP_LOG_BOTH, node, ": STOP_DEVICE %08lx", status);
    node->QueryStop = FALSE;
    WkPnpAudioChanged();
    node->State = NODE_STOPPED;                /* the FDO stays attached */
    if (dmaRetire && node->Pdo) dmaRetire(node->Pdo, FALSE);
    node->NativeDiscoveryAt = 0;
    return STATUS_SUCCESS;
}

/* CONFIG_PREREMOVE and CONFIG_PREREMOVE2: the devnode must stop using its
 * configuration now (98 SE DDK). The removal is queried, children first,
 * and on agreement every started stack of the subtree is stopped, children
 * first; CONFIG_REMOVE then removes them. */
static VOID stopSubtree(WK_NODE *node)
{
    WK_NODE *child;
    retireDeferredStart(node);
    for (child = nodes; child; child = child->Next)
        if (child->Parent == node) stopSubtree(child);
    if (node->State == NODE_STARTED) {
        retireNodeAudio(node);
        pnpLogNode(PNP_LOG_BOTH, node, ": STOP_DEVICE %08lx", simplePnp(node, IRP_MN_STOP_DEVICE));
        node->QueryStop = FALSE;
        WkPnpAudioChanged();
        node->State = NODE_STOPPED;
        if (dmaRetire && node->Pdo) dmaRetire(node->Pdo, FALSE);
        node->NativeDiscoveryAt = 0;
    }
}

static NTSTATUS preremove(WK_NODE *node)
{
    NTSTATUS status;
    if (node->State == NODE_STARTED && !node->QueryRemove) {
        status = queryNode(node, QUERY_REMOVE);
        if (!NT_SUCCESS(status)) return status;
    }
    if (!commitStop(TRUE)) {           /* nothing is stopped, the agreement is cancelled */
        cancelNode(node);
        return STATUS_CANCELLED;
    }
    stopSubtree(node);
    return STATUS_SUCCESS;
}

/* Reservations of a removal not carried out, except those of stacks whose
 * own removal is still owed (its retry uses and gives back its own). */
static VOID dropUnowedReservations(WK_NODE *node)
{
    WK_NODE *child;
    if (node->StateRemoveOwed) return;
    for (child = nodes; child; child = child->Next)
        if (child->Parent == node) dropUnowedReservations(child);
    if (node->HeldRemove) { WvIoFreeIrp(node->HeldRemove); node->HeldRemove = NULL; }
    if (node->HeldSurprise) { WvIoFreeIrp(node->HeldSurprise); node->HeldSurprise = NULL; }
}

/* deferred: the request is the owed one of a devnode CONFIGMG has already
 * removed; otherwise CONFIGMG waits for the answer of its CONFIG_REMOVE.
 * Then the IRPs that tell the subtree's stacks are taken before the stack
 * is asked: without them CONFIGMG is told of a veto, so that it neither
 * retires a devnode whose stack is still live nor one whose drivers were
 * not told. A removal owed independently (a state change at or below the
 * node) stays owed, and keeps what it reserved; this request's own claim
 * and reservations are withdrawn. */
static NTSTATUS removeRequested(WK_NODE *node, BOOLEAN deferred)
{
    BOOLEAN owed = node->StateRemoveOwed;
    int result;
    if (node->State == NODE_REMOVED) return STATUS_SUCCESS;   /* removed with its parent already */
    if (!deferred && !holdRemovalIrps(node)) result = REMOVAL_DEFERRED;
    else {
        if (node->State == NODE_STARTED && !node->QueryRemove) {
            NTSTATUS status = queryNode(node, QUERY_REMOVE);
            if (!NT_SUCCESS(status)) {
                if (!deferred) dropUnowedReservations(node);
                return status;
            }
        }
        result = removeNode(node, FALSE);
        if (result == REMOVAL_DONE) {
            dropRemovalIrps(node);                  /* what the stacks did not use */
            return STATUS_SUCCESS;
        }
        if (deferred) return STATUS_SUCCESS;        /* kept owed: the worker serves it again */
    }
    if (!owed) {
        node->StateRemoveOwed = FALSE;
        node->OwedSurprise = FALSE;
    }
    dropUnowedReservations(node);
    pnpLogNode(PNP_LOG_BOTH, node, ": removal vetoed, no memory for the IRPs of its stacks");
    return STATUS_INSUFFICIENT_RESOURCES;
}

/* ------------------------------------------------------------------ */
/* Power: the APM transitions and the shutdown (design record 0038)    */
/* ------------------------------------------------------------------ */

/* The shutdown: begun once, by CONFIG_SHUTDOWN or System_Exit; from then
 * the PnP thread takes no request, and the pass runs in a thread of its
 * own (section 3.3). Settled: the pass has ended and no shutdown IRP given
 * up on is still out. */
static volatile LONG shutdownEnded, shutdownSettled;
static volatile LONG shutdownsOut;      /* shutdown IRPs given up on, not yet completed */
static KEVENT shutdownEvent;
static PVOID shutdownThreadObject;
static volatile BOOLEAN telling;        /* the PnP thread is telling interfaces' notices */
static BOOLEAN shutdownRan;             /* the pass has been started, in its thread or a caller */
static ULONG shutdownDeadline;          /* the whole bound, from the beginning, in WkPlatMilliseconds */
static BOOLEAN containedDone;

enum { LATE_NONE, LATE_QUERY, LATE_SLEEP, LATE_WORKING, LATE_SHUTDOWN };
static volatile BOOLEAN reconcileDue;   /* a node owes reconciliation: the PnP thread looks, no memory taken */

static VOID settle(VOID)
{
    if (shutdownEnded && !shutdownsOut) shutdownSettled = 1;
}

/* A power IRP given up on has completed (section 3.6), where its completion
 * ran: the node may be sent power IRPs again. A late shutdown records its
 * outcome for the containment; a late APM IRP is reconciled by the PnP
 * thread, with no APM call needed (section 3.1). */
static VOID powerLate(PVOID context, NTSTATUS status)
{
    WK_NODE *node = context;
    ULONG token = WkPlatDisable();
    UCHAR kind = node->Late;
    node->Late = LATE_NONE;
    node->PowerOut = FALSE;
    if (kind == LATE_SHUTDOWN) {
        node->ShutdownOpen = !NT_SUCCESS(status);
        --shutdownsOut;
        WkPlatRestore(token);
        settle();
        return;
    }
    node->Owed = kind;
    node->LateAgreed = NT_SUCCESS(status);
    WkPlatRestore(token);
    if (!shutdownBegun) {
        reconcileDue = TRUE;
        WvKeSetEvent(&requestEvent, 0, FALSE);
    }
}

/* A registered IRP_MJ_SHUTDOWN given up on has come back. */
static VOID shutdownMajorLate(PVOID context, NTSTATUS status)
{
    ULONG token = WkPlatDisable();
    (void)context; (void)status;
    --shutdownsOut;
    WkPlatRestore(token);
    settle();
}

/* A power IRP for node's stack with the bound of section 3.6. *givenUp:
 * the IRP was given up on; it is the stack's, the node is marked with
 * what it was (late), and no further power IRP goes to it until it has
 * completed. */
static NTSTATUS powerTimed(WK_NODE *node, UCHAR minor, SYSTEM_POWER_STATE state, POWER_ACTION action,
    UCHAR late, BOOLEAN *givenUp)
{
    PIRP irp;
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    *givenUp = FALSE;
    WkHangCallBegin(powerName(minor), node->Number, NULL);
    irp = pnpIrp(node, IRP_MJ_POWER, minor);
    if (!irp) {
        WkHangCallEnd(powerName(minor), node->Number, NULL, STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    stack = IoGetNextIrpStackLocation(irp);
    stack->Parameters.Power.Type = SystemPowerState;
    stack->Parameters.Power.State.SystemState = state;
    stack->Parameters.Power.ShutdownType = action;
    status = WkIoSendAndWaitTimed(node->Pdo, irp, WK_SHUTDOWN_WAIT_MS, powerLate, node, givenUp);
    if (*givenUp) {
        node->PowerOut = TRUE;
        node->Late = late;
        if (late == LATE_SHUTDOWN) ++shutdownsOut;
    } else
        WvIoFreeIrp(irp);
    WkHangCallEnd(powerName(minor), node->Number, NULL, *givenUp ? STATUS_IO_TIMEOUT : status);
    return status;
}

static WK_NODE *rootOf(WK_NODE *node)
{
    while (node->Parent) node = node->Parent;
    return node;
}

/* "Parents first": the node numbered n, or NULL. */
static WK_NODE *nodeNumbered(ULONG n)
{
    WK_NODE *node;
    for (node = nodes; node; node = node->Next)
        if (node->Number == n) return node;
    return NULL;
}

/* -------------------------------------------------- CONFIG_APM (3.1) */

enum { APM_AWAKE, APM_QUERIED, APM_ASLEEP };
static UCHAR apmPhase;
static SYSTEM_POWER_STATE apmQueried;
static BOOLEAN apmResync;               /* a notification was withdrawn: made good at the next request */

static SYSTEM_POWER_STATE sleepState(ULONG subFunction)
{
    return (subFunction & 1) ? PowerSystemSleeping3 : PowerSystemSleeping1;   /* question 411 */
}

/* An APM request's checkpoint (section 3.3): nothing more once the
 * shutdown has begun. */
static BOOLEAN apmStopped(VOID) { return shutdownBegun != 0; }

static NTSTATUS apmPower(WK_NODE *node, UCHAR minor, SYSTEM_POWER_STATE state, POWER_ACTION action,
    UCHAR late, BOOLEAN *givenUp)
{
    NTSTATUS status;
    WK_NODE *root = rootOf(node);
    ++root->Busy;                      /* the root it has an IRP out to (section 3.3) */
    status = powerTimed(node, minor, state, action, late, givenUp);
    --root->Busy;
    return status;
}

/* The working state, parents first, to every started stack that agreed to
 * the query or was put to sleep and has no power IRP still out. */
static VOID toWorking(VOID)
{
    ULONG n;
    for (n = 1; n <= nodeCount && !apmStopped(); ++n) {
        WK_NODE *node = nodeNumbered(n);
        BOOLEAN late;
        NTSTATUS status;
        if (!node || !(node->PowerAgreed || node->Asleep)) continue;
        node->PowerAgreed = node->Asleep = FALSE;
        if (node->State != NODE_STARTED || node->PowerOut) continue;
        status = apmPower(node, IRP_MN_SET_POWER, PowerSystemWorking, PowerActionNone, LATE_WORKING, &late);
        if (status == STATUS_INSUFFICIENT_RESOURCES && !late) {
            /* Nothing was sent: the working state is owed, as after a
             * late sleep, and the PnP thread tries again (section 3.1). */
            node->Owed = LATE_SLEEP;
            node->LateAgreed = TRUE;
            reconcileDue = TRUE;
        }
        pnpLogNode(PNP_LOG_BOTH, node, ": system power S0 %08lx%s", status, late ? ", not answered in 10 s" : "");
    }
}

/* A late query or sleep has come back (section 3.1), seen by the PnP
 * thread from reconcileDue or before an APM request. Awake, the stack is
 * sent the working state; with a query or a sleep outstanding it is counted
 * with those, so the next working state reaches it. A node with another
 * power IRP out keeps what it owes until that one comes back too. */
static VOID reconcile(WK_NODE *node)
{
    UCHAR late = node->Owed;
    BOOLEAN givenUp;
    NTSTATUS status;
    if (node->PowerOut) return;
    node->Owed = LATE_NONE;
    if (node->State != NODE_STARTED) return;
    if (late != LATE_QUERY && late != LATE_SLEEP) return;
    if (late == LATE_QUERY && !node->LateAgreed) return;   /* refused late: nothing to undo */
    if (apmPhase != APM_AWAKE) {
        if (late == LATE_QUERY) node->PowerAgreed = TRUE;
        else node->Asleep = TRUE;
        return;
    }
    status = apmPower(node, IRP_MN_SET_POWER, PowerSystemWorking, PowerActionNone, LATE_WORKING, &givenUp);
    if (status == STATUS_INSUFFICIENT_RESOURCES && !givenUp) {
        /* Nothing was sent: still owed, tried again in 20 ms, for as long
         * as there is no memory (section 3.1). */
        node->Owed = late;
        reconcileDue = TRUE;
        return;
    }
    pnpLogNode(PNP_LOG_BOTH, node, ": late power IRP completed, system power S0 %08lx", status);
}

/* The query, children first, stopping at the first refusal; a refusal
 * sends the working state to those that agreed. */
static NTSTATUS apmQuery(SYSTEM_POWER_STATE state)
{
    WK_NODE *node;
    for (node = nodes; node; node = node->Next) {
        BOOLEAN late;
        NTSTATUS status;
        if (apmStopped()) return STATUS_CANCELLED;
        if (node->State != NODE_STARTED) continue;
        if (node->PowerOut) status = STATUS_DEVICE_BUSY;   /* an IRP still out: no second one */
        else {
            status = apmPower(node, IRP_MN_QUERY_POWER, state, PowerActionSleep, LATE_QUERY, &late);
            if (late) status = STATUS_IO_TIMEOUT;   /* question 412: a refusal */
        }
        pnpLogNode(PNP_LOG_BOTH, node, ": APM query S%lu %08lx", (ULONG)(state - PowerSystemWorking), status);
        if (!NT_SUCCESS(status)) {
            toWorking();
            return status;
        }
        node->PowerAgreed = TRUE;
    }
    return STATUS_SUCCESS;
}

static VOID apmSleep(SYSTEM_POWER_STATE state)
{
    WK_NODE *node;
    for (node = nodes; node && !apmStopped(); node = node->Next) {
        BOOLEAN late;
        NTSTATUS status;
        node->PowerAgreed = FALSE;
        if (node->State != NODE_STARTED || node->PowerOut) continue;
        status = apmPower(node, IRP_MN_SET_POWER, state, PowerActionSleep, LATE_SLEEP, &late);
        pnpLogNode(PNP_LOG_BOTH, node, ": APM sleep S%lu %08lx%s",
            (ULONG)(state - PowerSystemWorking), status, late ? ", not answered in 10 s" : "");
        if (!late) node->Asleep = TRUE;
    }
}

/* At a resume: a root's command register and first BAR read and logged
 * where they differ from the start's; nothing written (question 411). */
static VOID resumeCheck(VOID)
{
    WK_NODE *node;
    for (node = nodes; node; node = node->Next) {
        USHORT command = 0;
        ULONG bar = 0, bus, device, function;
        if (node->Parent || !node->OwnPdo || node->State != NODE_STARTED ||
            !pciLocation(node, &bus, &device, &function)) continue;
        WkPciRead(bus, device, function, 4, &command, 2);
        WkPciRead(bus, device, function, 0x10, &bar, 4);
        if (command != node->StartCommand || bar != node->StartBar0)
            plogPair(("%s: after the resume command %04x BAR0 %08lx, at the start %04x %08lx",
                node->DeviceId, command, bar, node->StartCommand, node->StartBar0),
                ("stack %lu: after the resume command %04x, at the start %04x, BAR0 %s",
                    node->Number, command, node->StartCommand, bar == node->StartBar0 ? "unchanged" : "changed"));
    }
}

static VOID reconcileAll(VOID)
{
    WK_NODE *node;
    reconcileDue = FALSE;              /* set again by a reconciliation that could not be sent */
    for (node = nodes; node && !apmStopped(); node = node->Next)
        if (node->Owed) reconcile(node);
}

static NTSTATUS apmServe(ULONG subFunction)
{
    NTSTATUS status = STATUS_SUCCESS;
    /* Committed: from here the caller waits for the end (section 3.1). */
    if (serving) {
        ULONG token = WkPlatDisable();
        BOOLEAN withdrawn = serving->Withdrawn != 0;
        if (!withdrawn) serving->Committed = 1;
        WkPlatRestore(token);
        if (withdrawn) return STATUS_CANCELLED;
    }
    reconcileAll();
    if (apmResync) {
        /* A notification was withdrawn: every stack that agreed or slept
         * gets the working state, and the phase is awake. */
        apmResync = FALSE;
        plog("APM: a notification was not served, the stacks made awake");
        toWorking();
        apmPhase = APM_AWAKE;
        if (WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600) WkSchedSuspendClock(FALSE);
    }
    switch (subFunction) {
    case WK_CONFIG_APM_TEST_STANDBY: case WK_CONFIG_APM_TEST_SUSPEND:
        if (apmPhase == APM_ASLEEP) break;
        if (apmPhase == APM_QUERIED) {
            if (apmQueried == sleepState(subFunction)) break;
            toWorking();                       /* the other kind: queried again from awake */
            apmPhase = APM_AWAKE;
        }
        status = apmQuery(sleepState(subFunction));
        if (NT_SUCCESS(status)) {
            apmPhase = APM_QUERIED;
            apmQueried = sleepState(subFunction);
        }
        break;
    case WK_CONFIG_APM_TEST_STANDBY_FAILED: case WK_CONFIG_APM_TEST_SUSPEND_FAILED:
        if (apmPhase == APM_QUERIED) {
            toWorking();
            apmPhase = APM_AWAKE;
        }
        break;
    case WK_CONFIG_APM_TEST_STANDBY_SUCCEEDED: case WK_CONFIG_APM_TEST_SUSPEND_SUCCEEDED:
        if (apmPhase == APM_ASLEEP) break;
        apmSleep(sleepState(subFunction));
        apmPhase = APM_ASLEEP;
        if (WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600) WkSchedSuspendClock(TRUE);
        break;
    case WK_CONFIG_APM_RESUME_STANDBY: case WK_CONFIG_APM_RESUME_SUSPEND: case WK_CONFIG_APM_RESUME_CRITICAL:
        if (apmPhase == APM_AWAKE) {
            if (subFunction == WK_CONFIG_APM_RESUME_CRITICAL) plog("APM: critical resume with nothing asleep, nothing sent");
            break;
        }
        if (apmPhase == APM_ASLEEP) {
            if (WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_600) WkSchedSuspendClock(FALSE);
            resumeCheck();
        }
        toWorking();
        apmPhase = APM_AWAKE;
        break;
    default:
        break;
    }
    return status;
}

/* ------------------------------------------------- the shutdown (3.3) */

/* IRP_MJ_SHUTDOWN to a device whose stack's PDO is a node left out. */
static BOOLEAN leftOutDevice(PDEVICE_OBJECT device)
{
    WK_NODE *node = nodeOfPdo(WkIoBottom(device));
    return node && node->LeftOut;
}

static PVOID pnpThreadObject;          /* defined below; the PnP thread */

static VOID shutdownAll(VOID)
{
    WK_NODE *node, *nativeRoot;
    ULONG told = 0, passed = 0, waited;
    KEVENT never;
    /* What the PnP thread is doing, waited for up to 10 s; if it does not
     * end, every root it marked busy is left out with its subtree, and
     * every root while a notification callback runs (section 3.3). Behind a
     * registry call the worker is blocked in, it cannot end while the
     * shutdown's caller spins: not waited for (record 0021, section 3.5). */
    WvKeInitializeEvent(&never, NotificationEvent, FALSE);
    for (waited = 0; (servingAny || telling || nativePnp.State == NATIVE_RUNNING) &&
        !WkFileNativeBusy() && waited < WK_SHUTDOWN_WAIT_MS; waited += 20) {
        LARGE_INTEGER step;
        step.QuadPart = -200000;               /* 20 ms */
        WvKeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &step);
    }
    if (servingAny || telling) plog("shutdown: the PnP thread still %s", telling ? "telling notices" : "serving a request");
    nativeRoot = nativePnp.State == NATIVE_RUNNING && nativePnp.Node ? rootOf(nativePnp.Node) : NULL;
    if (nativeRoot) plogPair(("shutdown: native PnP work still running on %s", nativeRoot->DeviceId),
        ("shutdown: native PnP work still running on stack %lu", nativeRoot->Number));
    /* The drivers waiting on PoRequestShutdownEvent told, once, before the
     * stacks are (record 0040, section 3.7); the PnP thread, where their
     * DriverEntry may have asked, is told and never waited for. */
    WkSchedShutdown(pnpThreadObject);
    for (node = nodes; node; node = node->Next)
        if (telling || rootOf(node)->Busy || rootOf(node) == nativeRoot) {
            if (!node->Parent) pnpLogNode(PNP_LOG_BOTH, node, ": left out of the shutdown with its subtree");
            node->LeftOut = TRUE;
            node->ShutdownOpen = TRUE;
        }
    {
        ULONG out = WkIoShutdown(leftOutDevice, shutdownMajorLate, NULL);
        ULONG token = WkPlatDisable();
        shutdownsOut += (LONG)out;     /* the late ones that already came back took theirs off */
        WkPlatRestore(token);
    }
    /* Newest first: a child is always made after its parent. */
    for (node = nodes; node; node = node->Next) {
        BOOLEAN late;
        NTSTATUS status;
        if (node->State != NODE_STARTED || node->LeftOut) continue;
        if (node->PowerOut) {
            pnpLogNode(PNP_LOG_BOTH, node, ": a power IRP still out, shutdown passed over");
            ++passed;
            continue;
        }
        status = powerTimed(node, IRP_MN_SET_POWER, PowerSystemShutdown, PowerActionShutdownOff, LATE_SHUTDOWN, &late);
        if (late) {
            pnpLogNode(PNP_LOG_BOTH, node, ": system power shutdown not answered in 10 s, passed over");
            ++passed;
        } else {
            pnpLogNode(PNP_LOG_BOTH, node, ": system power shutdown %08lx", status);
            if (NT_SUCCESS(status)) node->ShutdownOpen = FALSE;
            ++told;
        }
    }
#ifndef WK_HOST_TEST
    /* Last-chance registrations run after ordinary shutdown and system power
     * requests, while the worker can still wait for the shutdown IRPs. */
    {
        ULONG out = WkIoLastChanceShutdown(leftOutDevice, shutdownMajorLate, NULL);
        ULONG token = WkPlatDisable();
        shutdownsOut += (LONG)out;
        WkPlatRestore(token);
    }
#endif
    plog("shutdown pass ended: %lu stack(s) told, %lu passed over", told, passed);
    if (pnpTraceSinks()) {
        pnpLogKey(pnpTraceSinks(), "", "", 0, "shutdown pass end clock %lu", WkPlatMilliseconds());
    }
}

static VOID NTAPI shutdownThread(PVOID context)
{
    (void)context;
    while (!shutdownBegun)
        WvKeWaitForSingleObject(&shutdownEvent, Executive, KernelMode, FALSE, NULL);
    shutdownRan = TRUE;
    shutdownAll();
    shutdownEnded = 1;
    settle();
}

/* CONFIG_SHUTDOWN or System_Exit, the first: no request is taken from
 * here, the stacks to contain are marked open, and the pass is let go. */
static VOID beginShutdown(VOID)
{
    WK_NODE *node;
    ULONG started = 0, bound;
    if (shutdownBegun) return;
    /* Every node is open until its own shutdown completes with success: a
     * start that finishes during the drain is held to it too (section 3.4). */
    for (node = nodes; node; node = node->Next) {
        node->ShutdownOpen = node->State != NODE_REMOVED;
        if (node->State == NODE_STARTED) ++started;
    }
    bound = (started + WkIoShutdownCount() + 2) * WK_SHUTDOWN_WAIT_MS + 5000;
    shutdownDeadline = WkPlatMilliseconds() + bound;
    shutdownBegun = 1;
    unhookProfiles();
#ifdef WK_PO_IDLE
    WkPoIdleClose();
#endif
    for (node = nodes; node; node = node->Next) retireDeferredStart(node);
    if (pnpTraceSinks()) {
        pnpLogKey(pnpTraceSinks(), "", "", 0, "shutdown clock start %lu deadline %lu",
            shutdownDeadline - bound, shutdownDeadline);
        pnpLogKey(pnpTraceSinks(), "", "", 0, "beginShutdown %s, clock %lu",
            shutdownThreadObject ? "signals worker" : "uses inline worker",
            WkPlatMilliseconds());
    }
    plog("shutdown begun: %lu started stack(s), waited for up to %lu s", started, bound / 1000);
    if (shutdownThreadObject) WvKeSetEvent(&shutdownEvent, 0, FALSE);
}

/* The pass's end and every shutdown IRP given up on, waited for where a
 * wait is possible, up to the whole bound from the beginning (section 3.3). */
static VOID waitShutdown(VOID)
{
    LONG left;
    BOOLEAN settled;
    ULONG now;
    unsigned int physicalIf = 0;
    WK_SCHED_PUMP pump;                 /* this caller writes the hang log (record 0198) */
    if (pnpTraceSinks()) {
        pnpLogKey(pnpTraceSinks(), "", "", 0, "waitShutdown enter clock %lu ms deadline %lu ms IF %u settled %ld pass %u thread %u",
            WkPlatMilliseconds(), shutdownDeadline, WkCmTracePhysicalIf(), shutdownSettled,
            WkSchedInPass(), WkSchedInThread());
    }
    if (shutdownSettled || WkSchedInPass() || WkSchedInThread()) return;
    WkSchedPumpEnter(&pump);
    if (!shutdownThreadObject && !shutdownRan) {
        /* No thread of its own: the pass in this caller, every IRP of it
         * dispatched from a thread of its own, so the caller only waits. */
        shutdownRan = TRUE;
        shutdownAll();
        shutdownEnded = 1;
        settle();
    }
    if (pnpTraceSinks()) physicalIf = WkCmTracePhysicalIf();
    now = WkPlatMilliseconds();
    left = (LONG)(shutdownDeadline - now);
    settled = left > 0 && WkSchedRunUntilIdle(&shutdownSettled, (ULONG)left);
    WkSchedPumpLeave(&pump);
    if (pnpTraceSinks()) {
        pnpLogKey(pnpTraceSinks(), "", "", 0, "waitShutdown sample clock %lu ms deadline %lu ms left %ld ms IF %u",
            now, shutdownDeadline, left, physicalIf);
    }
    if (!settled) {
        plog("shutdown: %s at the whole bound", shutdownEnded ? "a shutdown IRP still out" : "the pass not ended");
        if (pnpTraceSinks()) {
            pnpLogKey(pnpTraceSinks(), "", "", 0, "shutdown clock at whole bound %lu", WkPlatMilliseconds());
        }
    }
}

/* WkStage2Exit, interrupts masked and the interrupt gate closed (section
 * 3.4): each root whose own stack has not completed its shutdown with
 * success has bus mastering cleared and interrupts disabled, read back. */
VOID WkPnpContain(VOID)
{
    WK_NODE *node;
    if (!initialized || !shutdownBegun || containedDone) return;
    containedDone = TRUE;
    for (node = nodes; node; node = node->Next) {
        USHORT command = 0, check = 0;
        ULONG bus, device, function;
        if (node->Parent || !node->ShutdownOpen || node->State == NODE_REMOVED) continue;
        if (node->DeviceOff) {
            pnpLogNode(PNP_LOG_BOTH, node, ": shutdown not completed, but its device sent to a low power state: not contained");
            continue;
        }
        if (!node->OwnPdo || !pciLocation(node, &bus, &device, &function)) {
            pnpLogNode(PNP_LOG_BOTH, node, ": shutdown not completed, not a PCI function of the host's: not contained");
            continue;
        }
        if (WkPciRead(bus, device, function, 4, &command, 2) != 2) {
            pnpLogNode(PNP_LOG_BOTH, node, ": not contained: the command register not read");
            continue;
        }
        command = (USHORT)((command & ~WK_PCI_ENABLE_BUS_MASTER) | WK_PCI_DISABLE_LEVEL_INTERRUPT);
        if (WkPciWrite(bus, device, function, 4, &command, 2) != 2 ||
            WkPciRead(bus, device, function, 4, &check, 2) != 2 ||
            (check & WK_PCI_ENABLE_BUS_MASTER))
            pnpLogNode(PNP_LOG_BOTH, node, ": not contained: command %04x", check);
        else
            pnpLogNode(PNP_LOG_BOTH, node, ": contained: bus mastering off, command %04x", check);
    }
}

static PVOID pnpThreadObject;          /* the PnP thread, for runSync's identity check */

static NTSTATUS serveKind(UCHAR kind, WK_NODE *node, ULONG argument, BOOLEAN deferred)
{
    switch (kind) {
    case REQUEST_START:
    case REQUEST_START_PULL:
        startHostedStack(node, argument, FALSE, deferred, (BOOLEAN)(kind == REQUEST_START_PULL));
        return node->State == NODE_STARTED || node->DeferredStart != START_UNDEFERRED ?
            STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    case REQUEST_REPLAY_START:
        startHostedStack(node, argument, TRUE, deferred, FALSE);
        return STATUS_SUCCESS;
    case REQUEST_RELATIONS: return relations(node, (BOOLEAN)(argument != 0));
    case REQUEST_STATE: return queryPnpState(node, TRUE);
    case REQUEST_CHILD_PROPERTIES: return refreshChildProperties(node, argument);
    case REQUEST_STOP: return stopNode(node);
    case REQUEST_REMOVE: return removeRequested(node, deferred);
    case REQUEST_QUERY: return queryNode(node, argument);
    case REQUEST_CANCEL: cancelNode(node); return STATUS_SUCCESS;
    case REQUEST_PREREMOVE: return preremove(node);
    case REQUEST_APM: return apmServe(argument);
    case REQUEST_PROFILE: serveProfiles(); return STATUS_SUCCESS;
    default: return STATUS_INVALID_PARAMETER;
    }
}

/* Each request marks the root of its node busy while it runs, an inline one
 * within another included, so that a shutdown leaves out what it may still
 * touch (record 0038, section 3.3). */
static NTSTATUS serve(UCHAR kind, WK_NODE *node, ULONG argument, BOOLEAN deferred)
{
    WK_NODE *root = node ? rootOf(node) : NULL;
    NTSTATUS status;
    if (root) ++root->Busy;
    status = serveKind(kind, node, argument, deferred);
    if (root) --root->Busy;
    return status;
}

static VOID armNativeDiscovery(WK_NODE *node)
{
    if (node->NativeDiscoveryAt) return;
    node->NativeDiscoveryAt = WkPlatMilliseconds() + NATIVE_DISCOVERY_MS;
    if (!node->NativeDiscoveryAt) node->NativeDiscoveryAt = 1;
    nativeDiscoveryDue = TRUE;
    WvKeSetEvent(&requestEvent, 0, FALSE);
}

/* Give the native pull a chance before the worker discovers children for
 * an ordinary appy request. Discovery can run while that slot is queued. */
static BOOLEAN scheduleNativeDiscovery(VOID)
{
    WK_NODE *node;
    ULONG now;
    if (!nativeDiscoveryDue) return FALSE;
    nativeDiscoveryDue = FALSE;
    now = WkPlatMilliseconds();
    for (node = nodes; node; node = node->Next) {
        if (!node->NativeDiscoveryAt) continue;
        if ((LONG)(now - node->NativeDiscoveryAt) >= 0 &&
            NT_SUCCESS(queueRequest(REQUEST_RELATIONS, node, FALSE, NULL))) {
            node->NativeDiscoveryAt = 0;
            pnpLogNode(PNP_LOG_BOTH, node, ": post-start BusRelations fallback");
        } else nativeDiscoveryDue = TRUE;
    }
    return nativeDiscoveryDue;
}

static VOID NTAPI pnpThread(PVOID context)
{
    (void)context;
    for (;;) {
        ULONG token;
        PLIST_ENTRY entry;
        WK_REQUEST *request;
        NTSTATUS status;
        LARGE_INTEGER again;
        BOOLEAN untold = FALSE;
        if (nativePnp.State == NATIVE_RUNNING) {
            WvKeWaitForSingleObject(&requestEvent, Executive, KernelMode, FALSE, NULL);
            continue;
        }
        if (!shutdownBegun) untold = serveNativePnp();
        if (noticesDue && !shutdownBegun) {
            noticesDue = FALSE;
            telling = TRUE;
            if (!WkNoticeTell()) {
                noticesDue = TRUE;            /* no memory: the requests first, then again */
                untold = TRUE;
            }
            telling = FALSE;
        }
        if (removalsOwed && !shutdownBegun) {
            WK_NODE *owed;
            removalsOwed = FALSE;
            servingAny = TRUE;
            for (owed = nodes; owed; owed = owed->Next)
                if (owed->RemoveOwed) {
                    /* Kept owed while there is no memory for its
                     * REMOVE_DEVICE: the IRP is taken here and given to
                     * removeNode, so that the removal cannot lose it. */
                    PIRP irp = owed->State != NODE_REMOVED && owed->Pdo ? pnpIrp(owed, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE) : NULL;
                    if (!irp && owed->State != NODE_REMOVED && owed->Pdo) {
                        removalsOwed = TRUE;
                        untold = TRUE;           /* again in 20 ms */
                        continue;
                    }
                    owed->RemoveOwed = FALSE;
                    /* A reservation of a waiting removal stays the one kept. */
                    if (owed->HeldRemove) { if (irp) WvIoFreeIrp(irp); }
                    else owed->HeldRemove = irp;
                    pnpLogNode(PNP_LOG_BOTH, owed, ": owed removal served, %08lx",
                        serve(REQUEST_REMOVE, owed, 0, TRUE));
                    if (owed->HeldRemove && !owed->StateRemoveOwed) {          /* not used: the node had gone otherwise */
                        WvIoFreeIrp(owed->HeldRemove);
                        owed->HeldRemove = NULL;
                    }
                }
            servingAny = FALSE;
        }
        if (stateRemovalsOwed) {
            WK_NODE *owed;
            stateRemovalsOwed = FALSE;
            servingAny = TRUE;
            for (owed = nodes; owed; owed = owed->Next)
                if (owed->StateRemoveOwed) {
                    if (shutdownBegun || owed->State == NODE_REMOVED || !owed->Pdo) {
                        /* Shutdown dispatches no new removal: what was
                         * reserved for one is given back. */
                        owed->StateRemoveOwed = FALSE;
                        owed->OwedSurprise = FALSE;
                        dropRemovalIrps(owed);
                    } else {
                        WK_NODE *root = rootOf(owed);
                        ++root->Busy;        /* as a served request holds it (section 3.3) */
                        stateRemoval(owed, owed->OwedSurprise);
                        --root->Busy;
                        untold = TRUE;       /* again in 20 ms: the retry, or the native removal it owes */
                    }
                }
            servingAny = FALSE;
        }
        if (reconcileDue && !shutdownBegun) {
            servingAny = TRUE;
            reconcileAll();
            servingAny = FALSE;
            if (reconcileDue) untold = TRUE;     /* no memory for a reconciliation: again in 20 ms */
        }
        if (!shutdownBegun && isWindows95()) queueDeferredStarts();
        if (!shutdownBegun && scheduleNativeDiscovery()) untold = TRUE;
        token = WkPlatDisable();
        entry = requests.Flink;
        if (entry == &requests) {
            ULONG delay = untold ? 20 : 0;
            if (!shutdownBegun && mediaRetryAt && nativePnp.State == NATIVE_IDLE && !gateRemoving) {
                LONG left = (LONG)(mediaRetryAt - WkPlatMilliseconds());
                if (left <= 0) left = 1;
                if (!delay || (ULONG)left < delay) delay = left;
            }
            WkPlatRestore(token);
            again.QuadPart = -(LONGLONG)delay * 10000;
            WvKeWaitForSingleObject(&requestEvent, Executive, KernelMode, FALSE, delay ? &again : NULL);
            continue;
        }
        entry->Blink->Flink = entry->Flink;
        entry->Flink->Blink = entry->Blink;
        request = (WK_REQUEST *)entry;
        if (request->Kind == REQUEST_STATE) entry->Flink = NULL;
        WkPlatRestore(token);
        if (shutdownBegun) {
            /* No request after the shutdown's beginning (record 0038, section 3.3). */
            pnpLogNode(PNP_LOG_BOTH, request->Node, ": request %u cancelled by the shutdown", request->Kind);
            if (request->Sync) {
                request->Sync->Status = STATUS_CANCELLED;
                request->Sync->Done = 1;
                releaseSync(request->Sync);
            }
            releaseRequest(request);
            continue;
        }
        if (request->Sync && request->Sync->Withdrawn) {
            pnpLogNode(PNP_LOG_BOTH, request->Node, ": request %u withdrawn before it was served", request->Kind);
            releaseSync(request->Sync);
            WkPoolFree(request);
            continue;
        }
        serving = request->Sync;
        servingAny = TRUE;
        status = serve(request->Kind, request->Node, request->Argument, (BOOLEAN)(request->Sync == NULL));
        servingAny = FALSE;
        serving = NULL;
        if (request->Sync) {
            if (request->Sync->Withdrawn) {
                pnpLogNode(PNP_LOG_BOTH, request->Node, ": request %u served late, %08lx, after its caller gave up",
                    request->Kind, status);
                /* CONFIGMG was told the query failed: an agreement that came
                 * after it stopped waiting is cancelled down the stack, so no
                 * stack is left waiting for a stop or removal that will not come. */
                if (request->Kind == REQUEST_QUERY && NT_SUCCESS(status) && request->Node)
                    cancelNode(request->Node);
                if (isStartRequest(request->Kind) && NT_SUCCESS(status))
                    stopSubtree(request->Node);
            }
            request->Sync->Status = status;
            request->Sync->Done = 1;
            releaseSync(request->Sync);
        }
        releaseRequest(request);
    }
}

/* A request CONFIGMG must have the answer to before it returns. Called
 * back by CONFIGMG on the PnP thread itself (from one of its own CONFIGMG
 * calls, the thread's identity checked, not a flag that a wait would
 * outlive), it is served at once; outside a dispatch pass the caller
 * drives passes until the PnP thread has served it; inside a pass nothing
 * can wait, and the request is refused (STATUS_DEVICE_BUSY), so that
 * CONFIGMG tries again later. During a native appy call there can be no
 * synchronous wait for the worker. Startup gets a longer wait. */
/* CONFIG_TEST_FAILED has no use for a synchronous answer, but the stack
 * still needs its cancellation: one refused here is queued with no wait. */
static VOID cancelLater(UCHAR kind, WK_NODE *node)
{
    if (kind == REQUEST_CANCEL) queue(kind, node);
}

static NTSTATUS waitSync(UCHAR kind, WK_NODE *node, WK_SYNC *sync, ULONG waitMs);

static NTSTATUS runSync(UCHAR kind, WK_NODE *node, ULONG argument)
{
    WK_SYNC *sync;
    NTSTATUS status;
    BOOLEAN able;
    WK_SCHED_PUMP pump;                 /* this caller writes the hang log (record 0198) */
    if (shutdownBegun) return STATUS_CANCELLED;   /* record 0038, section 3.3 */
    if (nativePnp.State == NATIVE_RUNNING) return STATUS_DEVICE_BUSY;
    if (pnpThreadObject && WkSchedCallerThread() == pnpThreadObject) {
        WK_SYNC *outer = serving;      /* not this request's: a stop commits its own caller only */
        serving = NULL;
        status = serve(kind, node, argument, FALSE);
        serving = outer;
        return status;
    }
    if (WkSchedInPass()) {
        pnpLogNode(PNP_LOG_BOTH, node, ": request %u refused inside a pass", kind);
        cancelLater(kind, node);
        return STATUS_DEVICE_BUSY;
    }
    /* The worker is blocked in a hosted thread's registry call and does not
     * run while this caller spins: as inside a pass (record 0021, 3.5). */
    if (WkFileNativeBusy()) {
        pnpLogNode(PNP_LOG_BOTH, node, ": request %u refused behind a registry call", kind);
        cancelLater(kind, node);
        return STATUS_DEVICE_BUSY;
    }
    sync = WkPoolAllocate(sizeof(*sync));
    if (!sync) return STATUS_INSUFFICIENT_RESOURCES;
    sync->Status = STATUS_UNSUCCESSFUL;
    sync->Owners = 2;
    status = queueRequest(kind, node, argument, sync);
    if (!NT_SUCCESS(status)) {
        if (status == STATUS_DEVICE_BUSY) {
            pnpLogNode(PNP_LOG_BOTH, node, ": request %u refused behind async child START or property refresh", kind);
            cancelLater(kind, node);
        }
        WkPoolFree(sync);
        return status;
    }
    WkSchedPumpEnter(&pump);           /* round every way out of the wait */
    able = WkFileCallerBegins();
    status = waitSync(kind, node, sync, isStartRequest(kind) ? CONFIG_START_WAIT_MS : 10000);
    WkFileCallerEnds(able);
    WkSchedPumpLeave(&pump);
    WkPlatRequestPass();               /* for a submission that an event put off */
    return status;
}

static NTSTATUS waitSync(UCHAR kind, WK_NODE *node, WK_SYNC *sync, ULONG waitMs)
{
    NTSTATUS status;
    ULONGLONG deadline;
    ULONG token;
    BOOLEAN behindNative = FALSE, blocked;
    deadline = WkSchedInterruptTime() + (ULONGLONG)waitMs * 10000;
    if (pnpTraceSinks()) {
        pnpLogNode(pnpTraceSinks(), node, ": sync request %u wait enter", kind);
    }
    while (!sync->Done && WkSchedInterruptTime() < deadline) {
        if (sync->Committed && WkFileLeaveCaller()) break;
        /* No pass while the worker is in a registry call: a call that this
         * thread makes in one could wait for it, and it for this thread. */
        blocked = WkFileNativeBusy() && WkFileBlockCaller(&sync->Done);
        if (!blocked) {
            WkSchedPass();
            blocked = WkFileBlockCaller(&sync->Done);
        }
        /* The driver's start, stop or query may need the file worker, which
         * runs while this caller blocks (record 0021, section 3.5). A
         * registry call that the worker began ends then too, unless this
         * caller's thread holds the lock it waits for. */
        if (!sync->Done && !sync->Committed && (blocked ? WkFileNativeHeld() : WkFileNativeBusy())) {
            behindNative = TRUE;
            break;
        }
    }
    if (pnpTraceSinks()) {
        pnpLogNode(pnpTraceSinks(), node, ": sync request %u wait leave done %ld", kind, sync->Done);
    }
    if (!sync->Done) {
        BOOLEAN committed;
        token = WkPlatDisable();
        committed = sync->Committed != 0;
        if (!committed) sync->Withdrawn = 1;
        WkPlatRestore(token);
        if (!committed && behindNative) {
            /* A START is queued again by its caller, with no wait. */
            pnpLogNode(PNP_LOG_BOTH, node, ": request %u withdrawn behind a registry call", kind);
            releaseSync(sync);
            cancelLater(kind, node);
            return STATUS_DEVICE_BUSY;
        }
        if (!committed) {
            pnpLogNode(PNP_LOG_BOTH, node, ": request %u not served within %lu s, withdrawn", kind, waitMs / 1000);
            releaseSync(sync);
            return STATUS_IO_TIMEOUT;
        }
        /* Committed (a PREREMOVE or CONFIG_STOP that has begun stopping): its answer is
         * waited for, late or not. The caller gives its processor away
         * while the stops need the file worker, which does not run while it
         * spins, or a pass that another VMM thread holds (record 0021,
         * section 3.5). */
        pnpLogNode(PNP_LOG_BOTH, node, ": request %u committed, waiting past %lu s for it to finish",
            kind, waitMs / 1000);
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": committed request %u wait enter", kind);
        }
        while (!sync->Done) {
            WK_FILE_LEAVE leave = WkFileLeaveCaller();
            if (leave) {                       /* before a pass: none is run after it */
                /* Windows ends and the worker may not run again: as the
                 * shutdown itself, the caller goes on. The stacks of a stop
                 * have begun to stop, so no veto; an APM query was not agreed.
                 * Or the worker waits for this very caller: refused, so that
                 * CONFIGMG gives nobody the resources of a driver that has
                 * not stopped yet. */
                pnpLogNode(PNP_LOG_BOTH, node, ": committed request %u not finished, left", kind);
                releaseSync(sync);
                return leave == WK_FILE_LEAVE_CLOSED && (kind == REQUEST_PREREMOVE || kind == REQUEST_STOP) ?
                    STATUS_SUCCESS : STATUS_CANCELLED;
            }
            if (!WkFileNativeBusy() || !WkFileBlockCaller(&sync->Done)) {
                WkSchedPass();
                (void)WkFileBlockCaller(&sync->Done);
            }
        }
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": committed request %u wait leave", kind);
        }
    }
    status = sync->Status;
    releaseSync(sync);
    return status;
}

/* ------------------------------------------------------------------ */
/* CONFIGMG's side                                                     */
/* ------------------------------------------------------------------ */

static BOOLEAN startWaitContextAvailable(VOID)
{
    return WkTree->CallAtAppyTime && filesReady && !WkSchedInPass() && !WkFileNativeBusy() &&
        nativePnp.State != NATIVE_RUNNING &&
        driverRegistrationDepth < DEFERRED_START_REGISTRATION_DEPTH;
}

#ifdef WK_HOST_TEST
BOOLEAN WkPnpTestStartWaitContextAvailable(VOID)
{
    return startWaitContextAvailable();
}
#endif

static BOOLEAN canWaitForStart(const WK_NODE *node)
{
    if (!startWaitContextAvailable()) return FALSE;
    if (!node->Parent || !isWindows95()) return TRUE;
    /* START_DEVICE can need the native file worker even for a mapped image. */
    return !driverRegistrationDepth && !node->Parent->PublishingChildren;
}

static WK_CONFIGRET configBody(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags)
{
    WK_NODE *node = (WK_NODE *)refData;
    NTSTATUS status;
    (void)flags;
    /* Native removal can re-enter after the WDM stack is gone. */
    if (node->State == NODE_REMOVED) {
        switch (function) {
        case WK_CONFIG_REMOVE:
            /* Another native removal may retire the handle while our appy
             * request is queued. Our own callback still owns its handle. */
            if (!subFunction && node->Devnode == devnode) {
                invalidatePublication(node);
                if (!(nativePnp.State == NATIVE_RUNNING && nativePnp.Node == node)) {
                    node->Devnode = 0;
                    node->NativeRemoveOwed = FALSE;
                    node->NativeRetryAt = 0;
                }
            }
            return WK_CR_SUCCESS;
        case WK_CONFIG_START:
            return WK_CR_FAILURE;
        case WK_CONFIG_TEST: case WK_CONFIG_PREREMOVE:
        case WK_CONFIG_PREREMOVE2: case WK_CONFIG_TEST_FAILED: case WK_CONFIG_STOP:
            return WK_CR_SUCCESS;
        }
    }
    switch (function) {
    case WK_CONFIG_START: {
        WK_CMCONFIG config;
        WK_CONFIGRET result;
        ULONG token;
        if (node->Devnode != devnode) return WK_CR_INVALID_DEVNODE;
        if (pnpTraceSinks()) {
            if (!node->Parent) pnpLogNode(pnpTraceSinks(), node, ": Get_Alloc_Log_Conf enter");
        }
        result = cmStartResult(node->DeviceId, node->Number, "CM_Get_Alloc_Log_Conf",
            readStartConfig(node, devnode, &config));
        token = WkPlatDisable();
        node->Config = config;
        node->StartConfigResult = result;
        WkPlatRestore(token);
        if (node->DeferredStart != START_UNDEFERRED) return WK_CR_SUCCESS;
        /* A synchronous CONFIGMG callback on the PnP thread can reenter
         * here while a driver is loading. Start it after this stack's pass. */
        if (!loadingStack && canWaitForStart(node)) {
            status = runSync((UCHAR)(node->Enumerator ? REQUEST_START_PULL : REQUEST_START),
                node, node->StartGeneration);
            if (status != STATUS_DEVICE_BUSY) {
                if (!NT_SUCCESS(status)) return WK_CR_FAILURE;
                if (node->Enumerator && node->Devnode == devnode && node->State == NODE_STARTED)
                    armNativeDiscovery(node);
                return WK_CR_SUCCESS;
            }
            /* The native pump cannot wait behind asynchronous child work.
             * Queue this START as on the asynchronous path (record 0132). */
        }
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": start request queue enter");
        }
        if (!NT_SUCCESS(queueRequest(REQUEST_START, node, node->StartGeneration, NULL)))
            return WK_CR_OUT_OF_MEMORY;
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": start request queue leave");
        }
        return WK_CR_SUCCESS;
    }
    case WK_CONFIG_TEST:
        /* The stack decides: a refused query vetoes CONFIGMG's stop or removal. */
        status = runSync(REQUEST_QUERY, node, subFunction == WK_CONFIG_TEST_CAN_REMOVE ? QUERY_REMOVE : QUERY_STOP);
        return NT_SUCCESS(status) ? WK_CR_SUCCESS : WK_CR_REMOVE_VETOED;
    case WK_CONFIG_PREREMOVE: case WK_CONFIG_PREREMOVE2:
        pnpLogNode(PNP_LOG_BOTH, node, ": CONFIGMG preremove %lu subfunction %lu", function, subFunction);
        /* Keep hosted stacks started so the shutdown pass can reach them. */
        if (subFunction == WK_CONFIG_REMOVE_SHUTDOWN || subFunction == WK_CONFIG_REMOVE_REBOOT) {
            WK_NODE *child;
            ULONG token = WkPlatDisable();
            for (child = nodes; child; child = child->Next)
                if (child->DeferredStart != START_UNDEFERRED && within(child, node))
                    retireDeferredStart(child);
            WkPlatRestore(token);
            return WK_CR_SUCCESS;
        }
        status = runSync(REQUEST_PREREMOVE, node, 0);
        return NT_SUCCESS(status) ? WK_CR_SUCCESS : WK_CR_REMOVE_VETOED;
    case WK_CONFIG_TEST_FAILED:
        runSync(REQUEST_CANCEL, node, 0);
        return WK_CR_SUCCESS;
    case WK_CONFIG_STOP:
        status = runSync(REQUEST_STOP, node, 0);
        return NT_SUCCESS(status) ? WK_CR_SUCCESS : WK_CR_FAILURE;
    case WK_CONFIG_REMOVE:
        /* At shutdown or reboot the power IRPs of CONFIG_SHUTDOWN and
         * System_Exit stop the stacks; nothing is removed then. */
        if (subFunction != 0) return WK_CR_SUCCESS;
        if (node->Devnode != devnode) return WK_CR_INVALID_DEVNODE;
        status = runSync(REQUEST_REMOVE, node, 0);
        if (!NT_SUCCESS(status)) return WK_CR_REMOVE_VETOED;
        if (node->Devnode == devnode) invalidatePublication(node);
        return WK_CR_SUCCESS;
    case WK_CONFIG_SHUTDOWN:
        beginShutdown();
        if (nativePnp.State != NATIVE_RUNNING) {
            if (pnpTraceSinks()) {
                pnpLogKey(pnpTraceSinks(), "", "", 0, "CONFIG_SHUTDOWN calls waitShutdown inline, clock %lu ms",
                    WkPlatMilliseconds());
            }
            waitShutdown();
        }
        else if (pnpTraceSinks())
            pnpLogKey(pnpTraceSinks(), "", "", 0, "CONFIG_SHUTDOWN defers wait to System_Exit, clock %lu ms",
                WkPlatMilliseconds());
        return WK_CR_SUCCESS;
    case WK_CONFIG_APM: {
        /* Record 0038, section 3.1. */
        ULONG apm = subFunction & ~WK_CONFIG_APM_UI_ALLOWED;
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": CONFIG_APM %lu raw %08lx flags %08lx pass %u thread %u irql %u",
                apm, subFunction, flags, WkSchedInPass(), WkSchedInThread(), WkIrql);
        }
        /* Windows 98's CONFIGMG reuses these APM message numbers
         * for other subfunctions (question 414). */
        if (!isWindows95()) return WK_CR_DEFAULT;
        if (shutdownBegun || apm > WK_CONFIG_APM_RESUME_CRITICAL) return WK_CR_SUCCESS;
        status = runSync(REQUEST_APM, NULL, apm);
        if (pnpTraceSinks()) {
            pnpLogKey(pnpTraceSinks(), "", "", 0, "CONFIG_APM %lu returned %02x (status %08lx)", apm,
                apm <= WK_CONFIG_APM_TEST_SUSPEND && !NT_SUCCESS(status) ? WK_CR_APM_VETOED : WK_CR_SUCCESS,
                status);
        }
        if (apm <= WK_CONFIG_APM_TEST_SUSPEND) return NT_SUCCESS(status) ? WK_CR_SUCCESS : WK_CR_APM_VETOED;
        if (!NT_SUCCESS(status)) {
            /* Not served: its stacks untold, the phase made good at the next request. */
            plog("APM notification %lu not served, %08lx", apm, status);
            apmResync = TRUE;
        }
        return WK_CR_SUCCESS;
    }
    case WK_CONFIG_FILTER: case WK_CONFIG_READY: case WK_CONFIG_TEST_SUCCEEDED:
        return WK_CR_SUCCESS;
    default:
        return WK_CR_DEFAULT;
    }
}

WK_CONFIGRET __cdecl WkPnpConfigHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags)
{
    WK_CONFIGRET result;
    ULONG stack = 0;
    unsigned sinks = pnpTraceSinks();

    if (sinks & PNP_LOG_RING) {
        WK_NODE *node = nodeOfDevnode(devnode);
        if (node) stack = node->Number;
        pnpRing("config callback enter stack %lu function %lx subfunction %lx flags %lx pass %u thread %u",
            stack, function, subFunction, flags, WkSchedInPass(), WkSchedInThread());
    }
    if (sinks & PNP_LOG_PORT)
        pnpPort("config callback enter devnode %lx function %lx subfunction %lx flags %lx pass %u thread %u",
            devnode, function, subFunction, flags, WkSchedInPass(), WkSchedInThread());
    result = configBody(function, subFunction, devnode, refData, flags);
    if ((sinks & PNP_LOG_RING) && (WK_VMM_TRACE_MASK & WK_TRACE_SETUP))
        pnpRing("config callback leave stack %lu function %lx result %lx", stack, function, result);
    if (sinks & PNP_LOG_PORT)
        pnpPort("config callback leave devnode %lx function %lx result %lx", devnode, function, result);
    return result;
}

/* CONFIG_ENUMERATE on a hosted parent: a devnode for each child PDO the
 * driver reported, with the ids it gave written where the device installer
 * reads them; CONFIGMG then installs and starts each the usual way. */
WK_CONFIGRET __cdecl WkPnpEnumHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE child, WK_DEVNODE parent, unsigned long flags)
{
    WK_NODE *owner, *node;
    BOOLEAN pulled = FALSE, createFailed = FALSE;
    (void)subFunction; (void)child; (void)flags;
    plogTracePair(("enum callback enter arg3 %lx arg4 %lx function %lx subfunction %lx flags %lx",
        child, parent, function, subFunction, flags),
        ("enum callback enter function %lx subfunction %lx flags %lx", function, subFunction, flags));
    if (function != WK_CONFIG_ENUMERATE) {
        plogTracePair(("enum callback leave arg3 %lx arg4 %lx function %lx result %lx",
            child, parent, function, (unsigned long)WK_CR_DEFAULT),
            ("enum callback leave function %lx result %lx", function, (unsigned long)WK_CR_DEFAULT));
        return WK_CR_DEFAULT;
    }
    owner = nodeOfDevnode(parent);
    plogTracePair(("enum callback parent %lx: owner %s", parent, owner ? owner->DeviceId : "(none)"),
        ("enum callback parent stack %lu", owner ? owner->Number : 0));
    if (!parent || shutdownBegun || !owner || owner->State != NODE_STARTED) {
        plogTracePair(("enum callback leave arg3 %lx arg4 %lx function %lx result 0 (no started owner)",
            child, parent, function),
            ("enum callback leave function %lx result 0 (no started owner)", function));
        return WK_CR_SUCCESS;
    }
    /* The local tree calls us from its relations worker. Native CONFIGMG
     * can pull a fresh answer outside the pass, including during registration. */
    if (WkTree->CallAtAppyTime && !WkSchedInPass() &&
        nativePnp.State != NATIVE_RUNNING && driverRegistrationDepth < DEFERRED_START_REGISTRATION_DEPTH) {
        NTSTATUS status = runSync(REQUEST_RELATIONS, owner, TRUE);
        pulled = NT_SUCCESS(status);
        if (status == STATUS_DEVICE_BUSY) armNativeDiscovery(owner);
    }
    ++owner->PublishingChildren;
    for (node = nodes; node != owner && !shutdownBegun &&
            owner->Devnode == parent && owner->State == NODE_STARTED; node = node->Next) {
        WK_DEVNODE devnode = 0;
        WK_CONFIGRET r;
        char ids[400];
        WK_NODE *old;
        ULONG generation;
        BOOLEAN removalOwed = FALSE;
        if (!canPublishChild(node, owner)) continue;
        plogTracePair(("%s: Create_DevNode enter parent %lx", node->DeviceId, parent),
            ("stack %lu: Create_DevNode enter parent stack %lu", node->Number, owner->Number));
        r = WkTree->CreateDevNode(&devnode, node->DeviceId, parent, WK_CM_CREATE_DEVNODE_NORMAL);
        plogTracePair(("%s: Create_DevNode returned %lx, devnode %lx", node->DeviceId, r, devnode),
            ("stack %lu: Create_DevNode returned %lx", node->Number, r));
        if (r == WK_CR_ALREADY_SUCH_DEVNODE && !devnode)
            WkTree->LocateDevNode(&devnode, node->DeviceId, 0);
        plogPair(("%s: Create_DevNode %lx, devnode %lx", node->DeviceId, r, devnode),
            ("stack %lu: Create_DevNode %lx", node->Number, r));
        if (!devnode || (r != WK_CR_SUCCESS && r != WK_CR_ALREADY_SUCH_DEVNODE)) {
            createFailed = TRUE;
            continue;
        }
        for (old = nodes; old; old = old->Next) {
            if (old->Devnode != devnode) continue;
            invalidatePublication(old);
            /* Adopting this handle would keep the old CONFIG_START handler
             * and make it look live to the native removal callback. */
            if (r == WK_CR_ALREADY_SUCH_DEVNODE && old->NativeRemoveOwed && same(old->DeviceId, node->DeviceId))
                removalOwed = TRUE;
        }
        if (removalOwed) continue;
        invalidatePublication(node);
        generation = node->PublicationGeneration;
        node->Devnode = devnode;
        if (node->IdHardware && WkPnpMultiToComma(node->IdHardware, ids, sizeof(ids)))
            WkTree->WriteRegistryValue(devnode, NULL, "HardwareID", WK_REG_SZ, ids, length(ids) + 1, WK_CM_REGISTRY_HARDWARE);
        if (node->IdCompatible && WkPnpMultiToComma(node->IdCompatible, ids, sizeof(ids)))
            WkTree->WriteRegistryValue(devnode, NULL, "CompatibleIDs", WK_REG_SZ, ids, length(ids) + 1, WK_CM_REGISTRY_HARDWARE);
        if (node->Description) writeChildDescription(devnode, node->Description);
        if (WkTree->CallAtAppyTime && isWindows95()) {
            char loader[256];
            if (readChildBinding(node, devnode, loader, sizeof(loader)) != CHILD_BINDING_INSTALLED) {
                if (node->PublicationGeneration == generation && node->Devnode == devnode) {
                    node->ChildStatusDevnode = devnode;
                    node->ChildStatusAt = WkPlatMilliseconds() + CHILD_STATUS_FOLLOWUP_MS;
                    childWorkDue = TRUE;
                }
                queueRequest(REQUEST_CHILD_PROPERTIES, node, generation, NULL);
            }
        }
    }
    --owner->PublishingChildren;
    if (pulled && !shutdownBegun && owner->Devnode == parent && owner->State == NODE_STARTED) {
        if (!childPublicationPending(owner))
            owner->NativeDiscoveryAt = 0;
        else if (createFailed && !owner->NativeEnumAttempts)
            armNativeDiscovery(owner);
    }
    plogTracePair(("enum callback leave arg3 %lx arg4 %lx function %lx result 0", child, parent, function),
        ("enum callback leave stack %lu function %lx result 0", owner->Number, function));
    return WK_CR_SUCCESS;
}

/* Query by name independently of type: a malformed DeviceVxDs is still a
 * binding, and a malformed hardware DevLoader must mask the software one.
 * For a child binding check, report an absent key separately when CONFIGMG
 * returns NO_REGISTRY_HANDLE. SUCCESS excludes the child and DEFAULT
 * identifies a well-formed DevLoader other than *WDMKIT. */
static WK_CONFIGRET readDevloaderKey(WK_DEVNODE devnode, unsigned long which, char *loader,
    ULONG capacity, BOOLEAN allowOther)
{
    char path[256], probe;
    WK_HKEY key;
    ULONG type, bytes = sizeof(probe);
    LONG error;
    WK_CONFIGRET r;

    path[0] = path[sizeof(path) - 1] = 0;
    r = WkTree->GetDevNodeKey(devnode, NULL, path, sizeof(path), which);
    if (allowOther && (r == WK_CR_NO_REGISTRY_HANDLE || r == WK_CR_NO_SUCH_VALUE)) return r;
    if (r != WK_CR_SUCCESS || path[sizeof(path) - 1] || !path[0]) return WK_CR_FAILURE;
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    if (allowOther && error == WK_ERROR_FILE_NOT_FOUND) return WK_CR_NO_SUCH_VALUE;
    if (error != WK_ERROR_SUCCESS) return WK_CR_FAILURE;
    r = WK_CR_FAILURE;
    error = WkPlatRegQueryValue(key, "DeviceVxDs", &type, &probe, &bytes);
    if (error == WK_ERROR_FILE_NOT_FOUND) {
        if (!loader) r = WK_CR_SUCCESS;
        else {
            bytes = capacity;
            error = WkPlatRegQueryValue(key, "DevLoader", &type, loader, &bytes);
            if (error == WK_ERROR_FILE_NOT_FOUND) r = WK_CR_NO_SUCH_VALUE;
            else if (error == WK_ERROR_SUCCESS && type == WK_REG_SZ && bytes > 1 &&
                    bytes <= capacity && !loader[bytes - 1] && length(loader) == bytes - 1) {
                if (same(loader, "*WDMKIT")) r = WK_CR_SUCCESS;
                else if (allowOther) r = WK_CR_DEFAULT;
            } else if (allowOther && (error == WK_ERROR_SUCCESS || error == WK_ERROR_MORE_DATA))
                r = WK_CR_SUCCESS;
        }
    } else if (allowOther && (error == WK_ERROR_SUCCESS || error == WK_ERROR_MORE_DATA))
        r = WK_CR_SUCCESS;
    return WkPlatRegCloseKey(key) == WK_ERROR_SUCCESS ? r : WK_CR_FAILURE;
}

static BOOLEAN selfDevloaderPremark(WK_DEVNODE devnode, unsigned long status)
{
    WK_NODE *node;
    char loader[sizeof("*WDMKIT")];
    WK_CONFIGRET r;

    if (status & (WK_DN_STARTED | WK_DN_DISABLEABLE | WK_DN_REMOVABLE)) return FALSE;
    for (node = nodes; node; node = node->Next)
        if (node->Devnode == devnode && node->NativeRemoveOwed) return FALSE;

    r = readDevloaderKey(devnode, WK_CM_REGISTRY_HARDWARE, loader, sizeof(loader), FALSE);
    if (r == WK_CR_NO_SUCH_VALUE)
        return readDevloaderKey(devnode, WK_CM_REGISTRY_SOFTWARE, loader, sizeof(loader), FALSE) == WK_CR_SUCCESS;
    return r == WK_CR_SUCCESS &&
        readDevloaderKey(devnode, WK_CM_REGISTRY_SOFTWARE, NULL, 0, FALSE) == WK_CR_SUCCESS;
}

WK_CONFIGRET WkPnpNewDevnode(WK_DEVNODE devnode, unsigned long loadType)
{
    WK_NODE *node = NULL;
    char driver[WK_NAME_CHARS], id[200];
    unsigned long bytes = sizeof(driver), status = 0, problem = 0;
    WK_CONFIGRET r;
    BOOLEAN premarkDispatch;
    ULONG stack = 0;
    if (loadType != WK_DLVXD_LOAD_DEVLOADER && loadType != WK_DLVXD_LOAD_DRIVER) return WK_CR_DEFAULT;
    if (mediaNewDevnode(devnode, loadType, NULL, &r)) return r;
    id[0] = 0;
    r = WkTree->GetDeviceID(devnode, id, sizeof(id), 0);
    id[sizeof(id) - 1] = 0;
    if (WK_VMM_TRACE_MASK & WK_TRACE_SETUP) {
        WK_NODE *known = nodeOfDevnode(devnode);
        if (known) stack = known->Number;
    }
    if (r == WK_CR_SUCCESS && mediaId(id) && mediaNewDevnode(devnode, loadType, id, &r)) return r;
    (void)cmStartResult(id, stack, "CM_Get_Device_ID", r);
    if (cmStartResult(id, stack, "CM_Read_Registry_Value NTMPDriver",
            WkTree->ReadRegistryValue(devnode, NULL, "NTMPDriver", WK_REG_SZ, driver, &bytes,
                WK_CM_REGISTRY_SOFTWARE)) != WK_CR_SUCCESS) {
        pnpLogKey(PNP_LOG_BOTH, id, NULL, stack, ": no NTMPDriver");
        return WK_CR_FAILURE;
    }
    driver[sizeof(driver) - 1] = 0;
    premarkDispatch = loadType == WK_DLVXD_LOAD_DEVLOADER && WkTree->GetVersion &&
        WkTree->GetVersion() >= 0x040a;  /* CONFIGMG 4.10, CONFIGMG.H */
    r = cmStartResult(id, stack, "CM_Get_DevNode_Status",
        WkTree->GetDevNodeStatus(&status, &problem, devnode, 0));
    if (premarkDispatch) {
        if (r != WK_CR_SUCCESS) return WK_CR_FAILURE;
        node = nodeOfDevnode(devnode);
    }
    if (r == WK_CR_SUCCESS && (status & WK_DN_DRIVER_LOADED)) {
        if (premarkDispatch && WkTree->GetDriverRef) {
            unsigned long refData = ~0UL;
            /* Accept a premark only if the public service succeeds and
             * writes zero before registration (record 0004, section 3.11). */
            r = WkTree->GetDriverRef(devnode, &refData, 0);
            plogPair(("%s: CONFIGMG loaded-node reference query %lx, ref %lx", id, r, refData),
                ("stack %lu: CONFIGMG loaded-node reference query %lx, reference %s", node ? node->Number : 0, r, r != WK_CR_SUCCESS ? "unavailable" : !refData ? "empty" :
                node && refData == (unsigned long)(ULONG_PTR)node ? "matches" : "differs"));
            if (r == WK_CR_SUCCESS) {
                if (node && node->State != NODE_NEW && refData == (unsigned long)(ULONG_PTR)node)
                    return WK_CR_SUCCESS;
                if (!refData && (!node || node->State == NODE_NEW) && selfDevloaderPremark(devnode, status))
                    goto registerDriver;
            }
        }
        pnpLogKey(PNP_LOG_BOTH, id, NULL, node ? node->Number : 0, ": already has a driver, left alone");
        return WK_CR_FAILURE;
    }
    if (premarkDispatch && node && node->State != NODE_NEW) return WK_CR_SUCCESS;

registerDriver:
    if (!premarkDispatch) node = nodeOfDevnode(devnode);
    if (!node)
        for (node = nodes; node; node = node->Next)
            if (node->State != NODE_REMOVED && node->Parent && !node->Devnode && same(node->DeviceId, id)) break;
    if (!node) {
        node = WkPoolAllocate(sizeof(*node));
        if (!node) return WK_CR_OUT_OF_MEMORY;
        node->Number = ++nodeCount;
        node->Next = nodes;
        nodes = node;
        copy(node->DeviceId, id, length(id) + 1);
        node->PciKnown = WkPnpParsePciInstance(id, &node->Bus, &node->Device, &node->Function);
        if (!node->PciKnown && isWindows95()) resolvePciPath(node);
    }
    if (node->Devnode != devnode) {
        invalidatePublication(node);
        node->Enumerator = FALSE;
        node->NativeDiscoveryAt = 0;
    }
    node->Devnode = devnode;
    copy(node->Driver, driver, length(driver) + 1);
    node->State = NODE_OWNED;
    if (WkTree->CallAtAppyTime && !node->Enumerator) {
        r = WkTree->RegisterEnumerator(devnode, enumHandler, WK_CM_REGISTER_ENUMERATOR_SOFTWARE);
        pnpLogKey(PNP_LOG_BOTH, id, NULL, node->Number, ": Register_Enumerator %lx", r);
        node->Enumerator = r == WK_CR_SUCCESS;
    }
    plogTracePair(("%s: Register_Device_Driver enter devnode %lx", id, devnode),
        ("stack %lu: Register_Device_Driver enter", node->Number));
    ++driverRegistrationDepth;
    r = WkTree->RegisterDeviceDriver(devnode, configHandler, (unsigned long)(ULONG_PTR)node,
        WK_CM_REGISTER_DEVICE_DRIVER_REMOVABLE | WK_CM_REGISTER_DEVICE_DRIVER_DISABLEABLE);
    --driverRegistrationDepth;
    plogTracePair(("%s: Register_Device_Driver leave devnode %lx result %lx", id, devnode, r),
        ("stack %lu: Register_Device_Driver leave result %lx", node->Number, r));
    {
        PCSTR deviceKind = node->Parent ? "child" : (node->PciKnown ? "PCI" : "not PCI");
        PCSTR ntkern = WkVxdLoaded("NTKERN  ") ? ", NTKERN present" : "";
        plogPair(("%s: %s, %s%s, Register_Device_Driver %lx", id, driver, deviceKind, ntkern, r),
            ("stack %lu: %s, %s%s, Register_Device_Driver %lx", node->Number, fileBasename(driver), deviceKind, ntkern, r));
    }
    if (r != WK_CR_SUCCESS && node->State == NODE_OWNED) {
        if (premarkDispatch) node->State = NODE_NEW;
        /* Windows 95 can queue START without a CONFIGMG premark. */
        if (premarkDispatch || isWindows95()) {
            if (node->DeferredStart != START_UNDEFERRED) retireDeferredStart(node);
            else ++node->StartGeneration;
        }
    }
    return r;
}

VOID WkPnpInitialize(VOID)
{
    if (initialized) return;
    initialized = TRUE;
    requests.Flink = requests.Blink = &requests;
    WvKeInitializeEvent(&requestEvent, SynchronizationEvent, FALSE);
    WvKeInitializeEvent(&interfaceLock, SynchronizationEvent, TRUE);
    WvKeInitializeDpc(&fileWorkerChanged, wakePnpForFileWorker, NULL);
    {
        static const WCHAR name[] = { '\\','D','r','i','v','e','r','\\','W','i','n','W','d','m','P','n','p',0 };
        ULONG i;
        pnpDriver = WkIoCreateDriver(name);
        if (pnpDriver)
            for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) pnpDriver->MajorFunction[i] = pdoOther;
    }
    if (pnpDriver) {
        pnpDriver->MajorFunction[IRP_MJ_PNP] = pdoPnp;
        pnpDriver->MajorFunction[IRP_MJ_POWER] = pdoPower;
    }
    WkSchedCreateThread(pnpThread, NULL, &pnpThreadObject);
    WvKeInitializeEvent(&shutdownEvent, SynchronizationEvent, FALSE);
    if (!NT_SUCCESS(WkSchedCreateThread(shutdownThread, NULL, &shutdownThreadObject)))
        shutdownThreadObject = NULL;
#ifdef WK_PO_IDLE
    WkSvcIdleStart();
#endif
}

/* The file system is up: images can be read. */
VOID WkPnpInitComplete(VOID)
{
    WK_NODE *node;
    filesReady = TRUE;
    plog("Init_Complete: %lu devnode(s) owned", nodeCount);
    for (node = nodes; node; node = node->Next)
        if (node->StartPending && node->State != NODE_REMOVED &&
            !NT_SUCCESS(queueRequest(REQUEST_START, node, node->StartGeneration, NULL)))
            finishStart(node, FALSE, TRUE);
    hookProfiles();
}

#ifdef WK_HOST_TEST
/* The gateway's outcome when CONFIGMG removed a subtree and the stack
 * could not yet be told: its removal owed; served by the worker if asked. */
VOID WkPnpTestOweRemoval(PDEVICE_OBJECT pdo, BOOLEAN serve)
{
    WK_NODE *node = nodeOfPdo(pdo);
    if (!node) return;
    node->RemoveOwed = TRUE;
    if (serve) {
        removalsOwed = TRUE;
        WvKeSetEvent(&requestEvent, 0, FALSE);
    }
}

VOID WkPnpTestBeginShutdown(VOID)
{
    beginShutdown();
}

/* How often the profile request is in the list, which must be whole both
 * ways: -1 when it is not. */
int WkPnpTestProfileLinks(BOOLEAN *owned, ULONG *events)
{
    PLIST_ENTRY entry;
    int links = 0;
    for (entry = requests.Flink; entry != &requests; entry = entry->Flink) {
        if (entry->Flink->Blink != entry || entry->Blink->Flink != entry || links > 1) return -1;
        if (entry == &profileRequest.Entry) ++links;
    }
    if (requests.Flink->Blink != &requests || requests.Blink->Flink != &requests) return -1;
    *owned = profileOwned;
    *events = profileCount;
    return links;
}
#endif

/* System_Exit: the shutdown begun if CONFIG_SHUTDOWN did not, and waited
 * for (record 0038, section 3.3); WkStage2Exit then contains. */
VOID WkPnpShutdown(VOID)
{
    if (!initialized) return;
    beginShutdown();
    waitShutdown();
}

VOID WkPnpInvalidateRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type)
{
    WK_NODE *node = nodeOfPdo(pdo);
    if (!node || type != BusRelations || shutdownBegun) return;
    queue(REQUEST_RELATIONS, node);
}

/* ------------------------------------------------------------------ */
/* The services drivers import                                         */
/* ------------------------------------------------------------------ */

static NTSTATUS putWide(PCWSTR text, ULONG chars, PVOID buffer, ULONG bytes, PULONG result)
{
    *result = chars * sizeof(WCHAR);
    if (bytes < *result) return STATUS_BUFFER_TOO_SMALL;
    copy(buffer, text, *result);
    return STATUS_SUCCESS;
}

static NTSTATUS putAnsi(const char *text, PVOID buffer, ULONG bytes, PULONG result)
{
    ULONG n = length(text), i;
    *result = (n + 1) * sizeof(WCHAR);
    if (bytes < *result) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i <= n; ++i) ((PWSTR)buffer)[i] = (UCHAR)text[i];
    return STATUS_SUCCESS;
}

static NTSTATUS putUlong(ULONG value, PVOID buffer, ULONG bytes, PULONG result)
{
    *result = sizeof(ULONG);
    if (bytes < sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
    *(PULONG)buffer = value;
    return STATUS_SUCCESS;
}

static NTSTATUS putRegistry(WK_NODE *node, const char *name, BOOLEAN multi, PVOID buffer, ULONG bytes, PULONG result)
{
    char text[256];
    unsigned long n = sizeof(text);
    ULONG i, chars;
    if (!node->Devnode) return STATUS_INVALID_DEVICE_REQUEST;
    if (same(name, "Driver")) {
        if (readDriverBinding(node, text, sizeof(text), NULL) != WK_ERROR_SUCCESS) return STATUS_INVALID_DEVICE_REQUEST;
    } else {
        WK_CONFIGRET status = WkTree->ReadRegistryValue(node->Devnode, NULL, name, WK_REG_SZ, text, &n,
            WK_CM_REGISTRY_HARDWARE);
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": CM_Read_Registry_Value %s %08lx", name, (ULONG)status);
        }
        if (status != WK_CR_SUCCESS) return STATUS_INVALID_DEVICE_REQUEST;
    }
    text[sizeof(text) - 1] = 0;
    for (i = 0; text[i]; ++i)
        if ((UCHAR)text[i] > 0x7f) return STATUS_INVALID_DEVICE_REQUEST;   /* ASCII only (D11) */
    chars = length(text) + 1 + (multi ? 1 : 0);
    *result = chars * sizeof(WCHAR);
    if (bytes < *result) return STATUS_BUFFER_TOO_SMALL;
    /* Windows 95 keeps id lists comma-separated; NT gives a REG_MULTI_SZ. */
    for (i = 0; text[i]; ++i) ((PWSTR)buffer)[i] = multi && text[i] == ',' ? 0 : (UCHAR)text[i];
    ((PWSTR)buffer)[i] = 0;
    if (multi) ((PWSTR)buffer)[i + 1] = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ioGetDeviceProperty(PDEVICE_OBJECT pdo, DEVICE_REGISTRY_PROPERTY property,
    ULONG bytes, PVOID buffer, PULONG result)
{
    WK_NODE *node = nodeOfPdo(pdo);
    ULONG bus, device, function;
    *result = 0;
    if (!node) return STATUS_INVALID_DEVICE_REQUEST;
    switch (property) {
    case DevicePropertyDeviceDescription:
        if (node->Description) return putWide(node->Description, wideLength(node->Description) + 1, buffer, bytes, result);
        return putRegistry(node, "DeviceDesc", FALSE, buffer, bytes, result);
    case DevicePropertyHardwareID:
        if (node->IdHardware) return putWide(node->IdHardware, WkPnpMultiLength(node->IdHardware), buffer, bytes, result);
        if (node->OwnPdo) {
            PWSTR ids = pciIds(node, TRUE);
            NTSTATUS s = ids ? putWide(ids, WkPnpMultiLength(ids), buffer, bytes, result) : STATUS_INVALID_DEVICE_REQUEST;
            WkPoolFree(ids);
            return s;
        }
        return putRegistry(node, "HardwareID", TRUE, buffer, bytes, result);
    case DevicePropertyCompatibleIDs:
        if (node->IdCompatible) return putWide(node->IdCompatible, WkPnpMultiLength(node->IdCompatible), buffer, bytes, result);
        if (node->OwnPdo) {
            PWSTR ids = pciIds(node, FALSE);
            NTSTATUS s = ids ? putWide(ids, WkPnpMultiLength(ids), buffer, bytes, result) : STATUS_INVALID_DEVICE_REQUEST;
            WkPoolFree(ids);
            return s;
        }
        return putRegistry(node, "CompatibleIDs", TRUE, buffer, bytes, result);
    case DevicePropertyClassName: return putRegistry(node, "Class", FALSE, buffer, bytes, result);
    case DevicePropertyClassGuid:
        if (WkPlat31WdmLevel() != WK_WDM_IMPLEMENTED_600) return STATUS_INVALID_DEVICE_REQUEST;
        return putRegistry(node, "ClassGUID", FALSE, buffer, bytes, result);
    case DevicePropertyDriverKeyName: return putRegistry(node, "Driver", FALSE, buffer, bytes, result);
    case DevicePropertyManufacturer: return putRegistry(node, "Mfg", FALSE, buffer, bytes, result);
    case DevicePropertyFriendlyName: return putRegistry(node, "FriendlyName", FALSE, buffer, bytes, result);
    case DevicePropertyLocationInformation: return putRegistry(node, "LocationInformation", FALSE, buffer, bytes, result);
    case DevicePropertyPhysicalDeviceObjectName: {
        char name[24];
        name[0] = 0;
        append(name, sizeof(name), "\\Device\\WinWdmPdo000");
        name[17] = (char)('0' + node->Number / 100 % 10);
        name[18] = (char)('0' + node->Number / 10 % 10);
        name[19] = (char)('0' + node->Number % 10);
        return putAnsi(name, buffer, bytes, result);
    }
    case DevicePropertyBusTypeGuid:
        *result = sizeof(GUID);
        if (bytes < sizeof(GUID)) return STATUS_BUFFER_TOO_SMALL;
        copy(buffer, &busTypePci, sizeof(GUID));
        return pciLocation(node, &bus, &device, &function) ? STATUS_SUCCESS : STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyLegacyBusType:
        return pciLocation(node, &bus, &device, &function) ?
            putUlong(PCIBus, buffer, bytes, result) : STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyBusNumber:
        return pciLocation(node, &bus, &device, &function) ?
            putUlong(bus, buffer, bytes, result) : STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyEnumeratorName: {
        char name[16];
        ULONG i;
        for (i = 0; i < sizeof(name) - 1 && node->DeviceId[i] && node->DeviceId[i] != '\\'; ++i) name[i] = node->DeviceId[i];
        name[i] = 0;
        return putAnsi(name, buffer, bytes, result);
    }
    case DevicePropertyAddress:
        if (pciLocation(node, &bus, &device, &function))
            return putUlong((device << 16) | function, buffer, bytes, result);
        if (node->Capabilities.Size && node->Capabilities.Address != 0xffffffffUL)
            return putUlong(node->Capabilities.Address, buffer, bytes, result);
        return STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyUINumber:
        if (node->Capabilities.Size && node->Capabilities.UINumber != 0xffffffffUL)
            return putUlong(node->Capabilities.UINumber, buffer, bytes, result);
        return STATUS_INVALID_DEVICE_REQUEST;
    default:
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

/* Record 0119: use the PDO's hardware key and never create it. */
static NTSTATUS NTAPI queryDeviceInstanceNameProperty(PDEVICE_OBJECT pdo,
    DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID data, PULONG result)
{
    WK_NODE *node = pdo ? nodeOfPdo(pdo) : NULL;
    char path[200];
    WK_HKEY key;
    NTSTATUS status;
    *result = 0;
    if (!node || node->Pdo != pdo || pdoDeleted(node) || !node->Devnode ||
        (property != DevicePropertyFriendlyName && property != DevicePropertyDeviceDescription))
        return STATUS_INVALID_DEVICE_REQUEST;
    if (WkTree->GetDevNodeKey(node->Devnode, NULL, path, sizeof(path), WK_CM_REGISTRY_HARDWARE) != WK_CR_SUCCESS)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    path[sizeof(path) - 1] = 0;
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    status = WkRegReadInstanceString(key, property == DevicePropertyFriendlyName ? "FriendlyName" : "DeviceDesc",
        length, data, result);
    WkPlatRegCloseKey(key);
    return status;
}

/* Windows 98's form: the device key is the devnode's own Enum key, the
 * driver key its software key (record 0004, section 3.8). */
static NTSTATUS NTAPI ioOpenDeviceRegistryKey(PDEVICE_OBJECT pdo, ULONG type, ACCESS_MASK access, PHANDLE handle)
{
    WK_NODE *node;
    char key[200];
    ULONG selector = type & ~PLUGPLAY_REGKEY_CURRENT_HWPROFILE;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    if (!pdo || (selector != PLUGPLAY_REGKEY_DEVICE && selector != PLUGPLAY_REGKEY_DRIVER))
        return STATUS_INVALID_PARAMETER;
    node = nodeOfPdo(pdo);
    if (!node || node->Pdo != pdo || pdoDeleted(node)) return STATUS_INVALID_PARAMETER;
    if (!node->Devnode) return STATUS_INVALID_DEVICE_REQUEST;
    if (selector == PLUGPLAY_REGKEY_DRIVER) {
        if (softwareKey(node, key, sizeof(key)) != WK_ERROR_SUCCESS) {
            pnpLogNode(PNP_LOG_BOTH, node, ": IoOpenDeviceRegistryKey(driver) has no software key");
            return STATUS_INVALID_DEVICE_REQUEST;
        }
    } else {
        WK_CONFIGRET result;
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": Get_DevNode_Key hardware enter");
        }
        result = WkTree->GetDevNodeKey(node->Devnode, NULL, key, sizeof(key), WK_CM_REGISTRY_HARDWARE);
        if (pnpTraceSinks()) {
            pnpLogNode(pnpTraceSinks(), node, ": Get_DevNode_Key hardware leave %lx", result);
        }
        if (result != WK_CR_SUCCESS) return STATUS_INVALID_DEVICE_REQUEST;
    }
    key[sizeof(key) - 1] = 0;
    return WkRegOpenAnsi((type & PLUGPLAY_REGKEY_CURRENT_HWPROFILE) ? WK_HKEY_CURRENT_CONFIG : WK_HKEY_LOCAL_MACHINE,
        key, TRUE, access, handle);
}

static VOID hexGuid(char *out, const GUID *guid)
{
    static const char digits[] = "0123456789ABCDEF";
    const UCHAR *b = (const UCHAR *)guid;
    /* Data1, Data2 and Data3 are little-endian in memory. */
    static const int order[16] = { 3, 2, 1, 0, -1, 5, 4, -1, 7, 6, -1, 8, 9, -1, 10, 11 };
    int i, n = 0;
    out[n++] = '{';
    for (i = 0; i < 16; ++i) {
        if (order[i] < 0) { out[n++] = '-'; continue; }
        out[n++] = digits[b[order[i]] >> 4];
        out[n++] = digits[b[order[i]] & 15];
    }
    for (i = 12; i < 16; ++i) {
        out[n++] = digits[b[i] >> 4];
        out[n++] = digits[b[i] & 15];
    }
    out[n++] = '}';
    out[n] = 0;
}

#define WK_IFACE_REGISTRY WK_PLAT31_HOST_KEY "\\Interfaces\\"
#define WK_IFACE_PARAMETERS "\\Device Parameters"

static char *interfaceRegistryPath(const WK_NODE *node, const char *guid, const char *reference)
{
    ULONG bytes = sizeof(WK_IFACE_REGISTRY) + length(guid) + length(node->DeviceId) +
        length(reference) + sizeof("\\\\r\\r") + sizeof(WK_IFACE_PARAMETERS);
    char *path = WkPoolAllocate(bytes);
    ULONG n, i;
    if (!path) return NULL;
    append(path, bytes, WK_IFACE_REGISTRY);
    append(path, bytes, guid);
    append(path, bytes, "\\");
    append(path, bytes, node->DeviceId);
    /* Keep each component below the registry's 255-character limit.
     * Two prefixed components also distinguish the empty reference. */
    append(path, bytes, "\\r");
    n = length(path);
    for (i = 0; i < 130 && reference[i]; ++i) path[n + i] = reference[i];
    path[n + i] = 0;
    append(path, bytes, "\\r");
    append(path, bytes, reference + i);
    append(path, bytes, WK_IFACE_PARAMETERS);
    return path;
}

/* Only the registration itself is written here. Parameters have their own
 * subkey so a driver's writes cannot overwrite the link identity. */
static NTSTATUS persistInterfaceLink(WK_INTERFACE *entry, PCSTR generated, PWSTR output)
{
    ULONG n = length(entry->RegistryPath) - (sizeof(WK_IFACE_PARAMETERS) - 1);
    WK_HKEY key;
    LONG error;
    ULONG bytes, type, i;
    char saved[4 + WK_GATE_NAME_CHARS + 1];
    NTSTATUS status = STATUS_UNSUCCESSFUL;

    entry->RegistryPath[n] = 0;
    error = WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, entry->RegistryPath, &key);
    entry->RegistryPath[n] = '\\';
    if (error != WK_ERROR_SUCCESS) return status;
    bytes = sizeof(saved);
    error = WkPlatRegQueryValue(key, "SymbolicLink", &type, saved, &bytes);
    if (error == WK_ERROR_FILE_NOT_FOUND) {
        error = WkPlatRegSetValue(key, "SymbolicLink", WK_REG_SZ, generated, length(generated) + 1);
        if (error == WK_ERROR_SUCCESS) status = STATUS_SUCCESS;
    } else if (error == WK_ERROR_SUCCESS && type == WK_REG_SZ &&
        bytes == length(generated) + 1 && !saved[bytes - 1] && same(generated, saved)) {
        ULONG referenceBytes = length(entry->Reference) + 1;
        /* The link and the reference delivered on open keep their spelling. */
        copy(entry->Reference, saved + bytes - referenceBytes, referenceBytes);
        for (i = 0; i < bytes; ++i) output[i] = entry->Link.Buffer[i] = (UCHAR)saved[i];
        status = STATUS_OBJECT_NAME_EXISTS;
    }
    WkPlatRegCloseKey(key);
    return status;
}

static NTSTATUS registerDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *guid, PUNICODE_STRING reference,
    PUNICODE_STRING link)
{
    WK_INTERFACE *entry, **tail;
    WK_NODE *node = nodeOfPdo(pdo);
    char text[96], number[11], guidText[40], *referenceText, *full;
    ULONG n, i, digits;
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    if (!guid || !link) return STATUS_INVALID_PARAMETER;
    if (!node || node->Pdo != pdo || pdoDeleted(node)) return STATUS_INVALID_DEVICE_REQUEST;
    link->Buffer = NULL;
    link->Length = link->MaximumLength = 0;
    if (reference && ((reference->Length % sizeof(WCHAR)) || reference->Length > reference->MaximumLength ||
        (reference->Length && !reference->Buffer))) return STATUS_INVALID_PARAMETER;
    n = reference ? reference->Length / sizeof(WCHAR) : 0;
    /* MAX_PATH characters, the 98 SE DDK's limit; in ASCII (D11). */
    if (n > 260) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < n; ++i) {
        WCHAR c = reference->Buffer[i];
        if (c == '/' || c == '\\') return STATUS_INVALID_DEVICE_REQUEST;
        if (!c) return STATUS_INVALID_PARAMETER;
    }
    referenceText = WkPoolAllocate(n + 1);
    if (!referenceText) return STATUS_INSUFFICIENT_RESOURCES;
    if (n && !WkUnicodeToAnsi(reference, referenceText, n + 1)) {
        WkPoolFree(referenceText);
        return STATUS_INVALID_PARAMETER;
    }
    for (entry = interfaces; entry; entry = entry->Next)
        if (sameGuid(&entry->Class, guid) && same(entry->Reference, referenceText) &&
            (entry->Pdo ? entry->Pdo == node->Pdo : node->DeviceId[0] && same(entry->DeviceId, node->DeviceId))) break;
    if (entry) {
        WkPoolFree(referenceText);
        link->Buffer = copyWide(entry->Link.Buffer, entry->Link.Length / 2 + 1);
        if (!link->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
        link->Length = entry->Link.Length;
        link->MaximumLength = entry->Link.MaximumLength;
        entry->Pdo = node->Pdo;
        return STATUS_OBJECT_NAME_EXISTS;
    }
    entry = WkPoolAllocate(sizeof(*entry));
    if (!entry) {
        WkPoolFree(referenceText);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    entry->Reference = referenceText;
    n = ++interfaceCount;
    entry->AudioInstance = n;
    digits = 3;
    for (i = n / 1000; i; i /= 10) ++digits;
    number[digits] = 0;
    for (i = digits; i; n /= 10) number[--i] = (char)('0' + n % 10);
    hexGuid(guidText, guid);
    n = 4 + length(node->DeviceId) + 1 + length(guidText) + 1 + length(referenceText) + 1;
    if (!node->DeviceId[0]) n += 6 + digits;
    full = WkPoolAllocate(n);
    if (full) {
        append(full, n, "\\??\\");
        if (node->DeviceId[0]) {
            append(full, n, node->DeviceId);
            for (i = 4; full[i]; ++i) if (full[i] == '\\') full[i] = '#';
        } else {
            /* Some hosted children have no instance path to put in the link. */
            append(full, n, "WDMIF#");
            append(full, n, number);
        }
        append(full, n, "#");
        append(full, n, guidText);
        if (referenceText[0]) {
            append(full, n, "\\");
            append(full, n, referenceText);
        }
        entry->Link.Buffer = widen(full);
        entry->Link.Length = (USHORT)(length(full) * sizeof(WCHAR));
        entry->Link.MaximumLength = (USHORT)(entry->Link.Length + sizeof(WCHAR));
    }
    text[0] = 0;
    append(text, sizeof(text), "\\Device\\WinWdmIf");
    append(text, sizeof(text), number);
    entry->Device.Buffer = widen(text);
    entry->Device.Length = (USHORT)(length(text) * sizeof(WCHAR));
    entry->Device.MaximumLength = (USHORT)(entry->Device.Length + sizeof(WCHAR));
    link->Buffer = entry->Link.Buffer ? copyWide(entry->Link.Buffer, entry->Link.Length / 2 + 1) : NULL;
    if (entry->Link.Buffer && entry->Device.Buffer && link->Buffer) {
        if (node->DeviceId[0] && WkTree->CallAtAppyTime) {
            entry->RegistryPath = interfaceRegistryPath(node, guidText, referenceText);
            if (entry->RegistryPath) status = persistInterfaceLink(entry, full, link->Buffer);
        } else status = STATUS_SUCCESS;
    }
    WkPoolFree(full);
    if (NT_SUCCESS(status) && (node->Pdo != pdo || pdoDeleted(node)))
        status = STATUS_INVALID_DEVICE_REQUEST;
    if (!NT_SUCCESS(status)) {
        WkPoolFree(entry->RegistryPath);
        WkPoolFree(entry->Link.Buffer);
        WkPoolFree(entry->Device.Buffer);
        WkPoolFree(link->Buffer);
        WkPoolFree(referenceText);
        WkPoolFree(entry);
        link->Buffer = NULL;
        return status;
    }
    link->Length = entry->Link.Length;
    link->MaximumLength = entry->Link.MaximumLength;
    entry->Pdo = node->Pdo;
    entry->Class = *guid;
    copy(entry->DeviceId, node->DeviceId, sizeof(entry->DeviceId));
    for (tail = &interfaces; *tail; tail = &(*tail)->Next) ;
    *tail = entry;                     /* in the order of their registration */
    plogPair(("%s: interface %s registered", node->DeviceId, guidText),
        ("stack %lu: interface registered", node->Number));
    return status;
}

static NTSTATUS NTAPI ioRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *guid, PUNICODE_STRING reference,
    PUNICODE_STRING link)
{
    NTSTATUS status;
    if (!initialized || WkIrql != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    /* A native registry retry can yield before the registration is published. */
    status = WvKeWaitForSingleObject(&interfaceLock, Executive, KernelMode, FALSE, NULL);
    if (status != STATUS_SUCCESS) return status;
    status = registerDeviceInterface(pdo, guid, reference, link);
    WvKeSetEvent(&interfaceLock, 0, FALSE);
    return status;
}

/* A change is told in the PnP thread: the routines a driver registered must not run
 * inside another driver's IoSetDeviceInterfaceState. An arrival waits for the
 * device's start. */
static VOID disable(WK_INTERFACE *entry)
{
    WkNameRemove(&entry->Link, WK_NAME_LINK);
    WkNameRemove(&entry->Device, WK_NAME_DEVICE);
    entry->Enabled = FALSE;
    if (WkNoticeRemoval(&entry->Link)) noticesPending();
}

/* The names of a removed device's interfaces go before its PDO does,
 * whatever its drivers left enabled. */
static VOID nodeInterfacesGone(WK_NODE *node)
{
    WK_INTERFACE *entry;
    for (entry = interfaces; entry; entry = entry->Next)
        if (node->Pdo && entry->Pdo == node->Pdo) {
            if (entry->Enabled) disable(entry);
            entry->Pdo = NULL;
        }
}

static WK_INTERFACE *interfaceOf(PUNICODE_STRING link)
{
    WK_INTERFACE *entry = interfaces;
    if (!link || !link->Buffer) return NULL;
    while (entry && !wideEqual(&entry->Link, link)) entry = entry->Next;
    return entry;
}

static NTSTATUS listInterfaces(CONST GUID *guid, PDEVICE_OBJECT pdo, ULONG flags, BOOLEAN started, PWSTR *list)
{
    WK_NODE *node = pdo ? nodeOfPdo(pdo) : NULL;
    WK_INTERFACE *entry;
    ULONG chars = 1, pass;
    PWSTR result = NULL;
    if (!guid || !list) return STATUS_INVALID_PARAMETER;
    *list = NULL;
    if (pdo && !node) return STATUS_INVALID_DEVICE_REQUEST;
    for (pass = 0; pass < 2; ++pass) {
        if (pass) {
            result = WkPoolAllocate(chars * sizeof(WCHAR));
            if (!result) return STATUS_INSUFFICIENT_RESOURCES;
            chars = 0;
        }
        for (entry = interfaces; entry; entry = entry->Next) {
            ULONG n = entry->Link.Length / 2 + 1;
            if (!sameGuid(&entry->Class, guid) || (node && entry->Pdo != node->Pdo) ||
                (!entry->Enabled && !(flags & 1 /* DEVICE_INTERFACE_INCLUDE_NONACTIVE */)) ||
                (started && WkNoticeHeld(&entry->Link))) continue;
            if (pass) copy(result + chars, entry->Link.Buffer, n * sizeof(WCHAR));
            chars += n;
        }
    }
    *list = result;                    /* zeroed: its last terminator is there */
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ioGetDeviceInterfaces(CONST GUID *guid, PDEVICE_OBJECT pdo, ULONG flags, PWSTR *list)
{
    return listInterfaces(guid, pdo, flags, FALSE, list);
}

static NTSTATUS NTAPI ioGetDeviceInterfaceAlias(PUNICODE_STRING link, CONST GUID *guid, PUNICODE_STRING alias)
{
    WK_INTERFACE *mine = interfaceOf(link), *entry;
    if (!guid || !alias) return STATUS_INVALID_PARAMETER;
    if (!mine) return STATUS_OBJECT_NAME_NOT_FOUND;
    for (entry = interfaces; entry; entry = entry->Next)
        if (sameGuid(&entry->Class, guid) && same(entry->Reference, mine->Reference) &&
            (mine->Pdo ? entry->Pdo == mine->Pdo
                       : !entry->Pdo && mine->DeviceId[0] && same(entry->DeviceId, mine->DeviceId))) break;
    if (!entry) return STATUS_OBJECT_NAME_NOT_FOUND;
    alias->Buffer = copyWide(entry->Link.Buffer, entry->Link.Length / 2 + 1);
    if (!alias->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    alias->Length = entry->Link.Length;
    alias->MaximumLength = entry->Link.MaximumLength;
    return STATUS_SUCCESS;
}

/* Older WINWDM builds kept short interface parameter paths in DeviceClasses. */
static NTSTATUS openLegacyInterfaceKey(WK_INTERFACE *entry, BOOLEAN create, ACCESS_MASK access, PHANDLE key)
{
    char guidText[40], *path;
    ULONG bytes, start, i;
    NTSTATUS status;
    /* A registry name is at most 255 characters. */
    if (8 + length(entry->DeviceId) + 1 + length(entry->Reference) > 255) return STATUS_NAME_TOO_LONG;
    bytes = 512;
    path = WkPoolAllocate(bytes);
    if (!path) return STATUS_INSUFFICIENT_RESOURCES;
    hexGuid(guidText, &entry->Class);
    append(path, bytes, "System\\CurrentControlSet\\Control\\DeviceClasses\\");
    append(path, bytes, guidText);
    append(path, bytes, "\\");
    start = length(path);
    append(path, bytes, "##WDMIF#");
    append(path, bytes, entry->DeviceId);
    if (entry->Reference[0]) {
        append(path, bytes, "#");
        append(path, bytes, entry->Reference);
    }
    for (i = start; path[i]; ++i) if (path[i] == '\\') path[i] = '#';
    append(path, bytes, "\\Device Parameters");
    status = WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, path, create, access, key);
    WkPoolFree(path);
    return status;
}

static NTSTATUS openInterfaceKey(WK_INTERFACE *entry, BOOLEAN create, ACCESS_MASK access, PHANDLE key)
{
    NTSTATUS status;
    if (!key) return STATUS_INVALID_PARAMETER;
    *key = NULL;
    if (!entry || !entry->DeviceId[0]) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (!entry->RegistryPath) return openLegacyInterfaceKey(entry, create, access, key);
    status = WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, entry->RegistryPath, FALSE, access, key);
    if (status != STATUS_OBJECT_NAME_NOT_FOUND) return status;
    status = openLegacyInterfaceKey(entry, FALSE, access, key);
    if (status == STATUS_NAME_TOO_LONG) status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (create && status == STATUS_OBJECT_NAME_NOT_FOUND)
        status = WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, entry->RegistryPath, TRUE, access, key);
    return status;
}

NTSTATUS Wk600InterfaceProperty(PUNICODE_STRING link, ULONG id, ULONG bytes,
    PVOID data, PULONG required)
{
    WK_INTERFACE *entry = interfaceOf(link);
    if (!entry) return STATUS_OBJECT_NAME_NOT_FOUND;
    *required = id == 3 ? sizeof(UCHAR) : sizeof(GUID);
    if (bytes < *required) return STATUS_BUFFER_TOO_SMALL;
    if (id == 3) *(PUCHAR)data = entry->Enabled ? 0xff : 0;
    else copy(data, &entry->Class, sizeof(GUID));
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Notification                                                        */
/* ------------------------------------------------------------------ */

static NTSTATUS NTAPI ioOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key)
{
    return openInterfaceKey(interfaceOf(link), TRUE, access, key);
}

static NTSTATUS NTAPI ioRegisterPlugPlayNotification(ULONG category, ULONG flags, PVOID data,
    PDRIVER_OBJECT driver, PVOID routine, PVOID context, PVOID *result)
{
    WK_NOTIFY_CALL call = (WK_NOTIFY_CALL)routine;
    NTSTATUS status;
    switch (category) {
    case WK_NOTIFY_PROFILE:
        /* Told on Windows 95 (hookProfiles); Windows 3.x has no profiles. */
        return WkNotifyAdd(category, NULL, NULL, NULL, driver, call, context, FALSE, result);
    case WK_NOTIFY_TARGET: {
        PFILE_OBJECT file = data;
        WK_NODE *node = file && file->DeviceObject ? nodeOfPdo(file->DeviceObject) : NULL;
        if (!file) return STATUS_INVALID_PARAMETER;
        if (!node) return STATUS_NO_SUCH_DEVICE;
        return WkNotifyAdd(category, NULL, node, file, driver, call, context, FALSE, result);
    }
    case WK_NOTIFY_INTERFACE: {
        PWSTR list = NULL, p;
        PVOID entry;
        GUID class;
        if (!data) return STATUS_INVALID_PARAMETER;
        status = WkNotifyAdd(category, data, NULL, NULL, driver, call, context, (BOOLEAN)((flags & 1) != 0), result);
        if (!NT_SUCCESS(status) || !(flags & 1 /* PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES */)) return status;
        /* The interfaces enabled now; their own notices are older than the
         * registration and pass it by. Those whose device has not started
         * are told when it has. */
        entry = *result;
        class = *(const GUID *)data;
        status = listInterfaces(&class, NULL, 0, TRUE, &list);
        if (!NT_SUCCESS(status)) {
            WkNotifyRemove(*result);
            WkNotifyPrimed(*result);
            *result = NULL;
            return status;
        }
        for (p = list; *p; p += wideLength(p) + 1) {
            UNICODE_STRING link;
            link.Buffer = p;
            link.Length = (USHORT)(wideLength(p) * sizeof(WCHAR));
            link.MaximumLength = (USHORT)(link.Length + sizeof(WCHAR));
            WkNotifyExisting(entry, &class, &link);
        }
        WkNotifyPrimed(entry);
        WkPoolFree(list);
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

static NTSTATUS NTAPI ioUnregisterPlugPlayNotification(PVOID entry) { return WkNotifyRemove(entry); }

NTSTATUS NTAPI WkVxdUnregisterPlugPlayNotificationEx(PVOID entry) { return WkNotifyRemoveEx(entry); }

static NTSTATUS NTAPI ioSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    WK_INTERFACE *entry = interfaceOf(link);
    if (!entry || !entry->Pdo) return STATUS_OBJECT_NAME_NOT_FOUND;
    /* WDK IoSetDeviceInterfaceState: a redundant request leaves the link and
     * the notifications alone.  NAME_EXISTS is a success code. */
    if (!enable == !entry->Enabled) return enable ? STATUS_OBJECT_NAME_EXISTS : STATUS_OBJECT_NAME_NOT_FOUND;
    if (enable) {
        WK_NODE *node = nodeOfPdo(entry->Pdo);
        struct _WK_NOTICE *notice = WkNoticePrepare(&entry->Class, &entry->Link);
        NTSTATUS status;
        if (!notice) return STATUS_INSUFFICIENT_RESOURCES;
        status = WkNameInsert(&entry->Device, WK_NAME_DEVICE, entry->Pdo);
        if (NT_SUCCESS(status)) {
            status = WkNameInsert(&entry->Link, WK_NAME_LINK, &entry->Device);
            if (!NT_SUCCESS(status)) WkNameRemove(&entry->Device, WK_NAME_DEVICE);
        }
        if (!NT_SUCCESS(status)) {
            WkNoticeDiscard(notice);
            return status;
        }
        ++entry->AudioGeneration;
        entry->Enabled = TRUE;
        if (WkNoticeArrival(notice, node, (BOOLEAN)(!node || node->State == NODE_STARTED))) noticesPending();
        WkPnpAudioChanged();
    } else {
        disable(entry);
        WkPnpAudioChanged();
    }
    return STATUS_SUCCESS;
}

static VOID NTAPI ioInvalidateDeviceState(PDEVICE_OBJECT pdo)
{
    WK_NODE *node;
    ULONG token;
    BOOLEAN queued = FALSE;
    if (!pdo) return;
    token = WkPlatDisable();
    if (!shutdownBegun) {
        /* Nodes stay linked for the lifetime of the module. Only the PDO
         * itself can invalidate its state (Windows 2000 DDK). */
        for (node = nodes; node; node = node->Next)
            if (node->Pdo == pdo && node->State != NODE_REMOVED) break;
        if (node && !node->RemoveOwed && !pdoDeleted(node) && !node->StateRequest.Entry.Flink) {
            node->StateRequest.Kind = REQUEST_STATE;
            node->StateRequest.Node = node;
            linkRequest(&node->StateRequest);
            queued = TRUE;
        }
    }
    WkPlatRestore(token);
    if (queued) WvKeSetEvent(&requestEvent, 0, FALSE);
}

static NTSTATUS NTAPI ioReportTargetDeviceChange(PDEVICE_OBJECT pdo, PVOID notification)
{
    WK_NODE *node = nodeOfPdo(pdo);
    if (!node) return STATUS_INVALID_DEVICE_REQUEST;
    return WkNotifyCustom(node, notification);
}

/* WDM 1.20's asynchronous form: checked at once (WkNotifyCustomCheck, as the
 * NT host's form is), the structure copied so that the caller's may go, and
 * told from a work item at PASSIVE_LEVEL, the PDO referenced until then;
 * the caller's routine is called once the notification has been given. A
 * PDO whose node has gone by then is told to no one, and the routine is
 * still called. Up to DISPATCH_LEVEL, as on NT. */
typedef VOID (NTAPI *WK_CHANGE_DONE)(PVOID context);
typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Pdo;                /* referenced */
    WK_CHANGE_DONE Callback;
    PVOID Context;
    ULONG_PTR Structure[1];            /* the copy, Size bytes; aligned for its GUID and pointer */
} WK_ASYNC_CHANGE;

static VOID NTAPI asyncChange(PVOID parameter)
{
    WK_ASYNC_CHANGE *change = parameter;
    WK_NODE *node = nodeOfPdo(change->Pdo);
    if (node) WkNotifyCustom(node, change->Structure);
    if (change->Callback) change->Callback(change->Context);
    WkObjectDereference(change->Pdo);
    WkPoolFree(change);
}

static NTSTATUS NTAPI ioReportTargetDeviceChangeAsynchronous(PDEVICE_OBJECT pdo, PVOID notification,
    PVOID callback, PVOID context)
{
    WK_NODE *node = nodeOfPdo(pdo);
    WK_ASYNC_CHANGE *change;
    NTSTATUS status;
    USHORT size;
    if (!node) return STATUS_INVALID_DEVICE_REQUEST;
    status = WkNotifyCustomCheck(notification);
    if (!NT_SUCCESS(status)) return status;
    size = ((PUSHORT)notification)[1];
    change = WkPoolAllocate(sizeof(WK_ASYNC_CHANGE) + size);
    if (!change) return STATUS_INSUFFICIENT_RESOURCES;
    {
        PUCHAR to = (PUCHAR)change->Structure;
        const UCHAR *from = notification;
        USHORT i;
        for (i = 0; i < size; ++i) to[i] = from[i];
    }
    change->Pdo = pdo;
    change->Callback = (WK_CHANGE_DONE)callback;
    change->Context = context;
    WkObjectReference(pdo);
    change->Item.WorkerRoutine = asyncChange;
    change->Item.Parameter = change;
    change->Item.List.Flink = NULL;
    WvExQueueWorkItem(&change->Item, DelayedWorkQueue);
    return STATUS_SUCCESS;
}

/* The VMM can remove a devnode subtree but has no device-eject operation
 * or eject completion notification for the extended WDM service. */
static VOID NTAPI ioRequestDeviceEject(PDEVICE_OBJECT pdo) { (void)pdo; }

/* ------------------------------------------------------------------ */
/* For the gateway (design record 0029)                                */
/* ------------------------------------------------------------------ */

/* An enabled interface whose link without its \??\ is name: found by its
 * own entry, so that its PDO and reference string come from what the
 * driver registered, not from the name's spelling (section 3.2). */
NTSTATUS WkPnpGateResolve(PCSTR name, const VOID *category, PDEVICE_OBJECT *pdo, PCSTR *reference)
{
    WK_INTERFACE *entry;
    for (entry = interfaces; entry; entry = entry->Next) {
        ULONG chars = entry->Link.Length / sizeof(WCHAR), i;
        if (!entry->Enabled || !entry->Pdo || chars < 4 || (category && !sameGuid(&entry->Class, category))) continue;
        for (i = 0; i + 4 < chars; ++i) {
            WCHAR w = entry->Link.Buffer[i + 4];
            if (!name[i] || w >= 0x80 || lower(name[i]) != lower((char)w)) break;
        }
        if (i + 4 == chars && !name[i]) {
            WkObjectReference(entry->Pdo);
            *pdo = entry->Pdo;
            *reference = entry->Reference;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* KSCATEGORY_AUDIO, _RENDER, _CAPTURE and _SYNTHESIZER.  An interface of another class
 * (a COM port's) is no KS filter: opening it opens the device, and its
 * driver need never complete a KS request. */
static BOOLEAN audioCategory(const GUID *guid)
{
    static const GUID categories[] = {
        { 0x6994ad04, 0x93ef, 0x11d0, { 0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } },
        { 0x65e8773e, 0x8f56, 0x11d0, { 0xa3, 0xb9, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } },
        { 0x65e8773d, 0x8f56, 0x11d0, { 0xa3, 0xb9, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } },
        { 0xdff220f3, 0xf70f, 0x11d0, { 0xb9, 0x17, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } } };
    ULONG i;
    for (i = 0; i < sizeof(categories) / sizeof(categories[0]); ++i)
        if (sameGuid(guid, &categories[i])) return TRUE;
    return FALSE;
}

/* The list is append-only. Category aliases of a live filter have the same
 * PDO and reference. Keep the first enabled entry's identity and generation. */
PDEVICE_OBJECT WkPnpAudioFilter(PDEVICE_OBJECT owner, ULONG after, WK_AUDIO_PIN *pin, UNICODE_STRING *reference)
{
    WK_INTERFACE *entry, *alias;
    WK_NODE *node;
    PDEVICE_OBJECT pdo;
    ULONG i, n;
    WK_INTERFACE *best = NULL;
    if (!owner) return NULL;
    node = nodeOfPdo(owner);
    if (!node || node->State != NODE_STARTED || node->RemoveOwed || node->AudioRemoving) return NULL;
    for (entry = interfaces; entry; entry = entry->Next) {
        if (entry->AudioInstance <= after || !entry->Enabled || entry->Pdo != owner ||
            (best && entry->AudioInstance >= best->AudioInstance) || !audioCategory(&entry->Class)) continue;
        for (alias = interfaces; alias; alias = alias->Next)
            if (alias->Enabled && alias->Pdo == owner && alias->AudioInstance < entry->AudioInstance &&
                audioCategory(&alias->Class) && same(alias->Reference, entry->Reference)) break;
        if (!alias) best = entry;
    }
    if ((entry = best) != NULL) {
        HANDLE key;
        BOOLEAN friendly = FALSE;
        pin->Instance = entry->AudioInstance;
        pin->Generation = entry->AudioGeneration;
        n = length(entry->Reference);
        zero(pin->Name, sizeof(pin->Name));
        for (i = 0; i < sizeof(pin->Name) - 1 && i < n; ++i) pin->Name[i] = entry->Reference[i];
        pin->Name[i] = 0;
        reference->Buffer = n ? entry->Link.Buffer + entry->Link.Length / sizeof(WCHAR) - n - 1 : NULL;
        reference->Length = reference->MaximumLength = n ? (USHORT)((n + 1) * sizeof(WCHAR)) : 0;
        pdo = entry->Pdo;
        WkObjectReference(pdo);
        if (NT_SUCCESS(openInterfaceKey(entry, FALSE, KEY_ALL_ACCESS, &key))) {
            ULONG_PTR value;
            UCHAR kind;
            friendly = WkRegReadString(key, "FriendlyName", pin->Name, sizeof(pin->Name));
            if (WkHandleRemove(key, &kind, &value) && kind == WK_HANDLE_KEY) WkRegCloseKey(value);
        }
        if (!friendly && node->Devnode) {
            char fallback[sizeof(pin->Name)];
            unsigned long bytes = sizeof(fallback);
            zero(fallback, sizeof(fallback));
            if (WkTree->ReadRegistryValue(node->Devnode, NULL, "FriendlyName", WK_REG_SZ,
                    fallback, &bytes, WK_CM_REGISTRY_HARDWARE) == WK_CR_SUCCESS && fallback[0]) {
                copy(pin->Name, fallback, sizeof(pin->Name) - 1);
                pin->Name[sizeof(pin->Name) - 1] = 0;
            }
        }
        return pdo;
    }
    return NULL;
}

/* As IoGetDeviceInterfaces lists them, in ANSI, without \??\ (section 3.5). */
NTSTATUS WkPnpGateInterfaces(const VOID *class, ULONG flags, PCHAR list, ULONG bytes, PULONG needed)
{
    const GUID *guid = class;
    WK_INTERFACE *entry;
    ULONG total = 1, at = 0, i;
    for (entry = interfaces; entry; entry = entry->Next)
        if (sameGuid(&entry->Class, guid) && (entry->Enabled || (flags & WK_GATE_INCLUDE_NONACTIVE)) &&
            entry->Link.Length / sizeof(WCHAR) > 4)
            total += entry->Link.Length / sizeof(WCHAR) - 4 + 1;
    *needed = total;
    if (total > bytes) return STATUS_SUCCESS;
    for (entry = interfaces; entry; entry = entry->Next) {
        ULONG chars = entry->Link.Length / sizeof(WCHAR);
        if (!sameGuid(&entry->Class, guid) || !(entry->Enabled || (flags & WK_GATE_INCLUDE_NONACTIVE)) || chars <= 4)
            continue;
        for (i = 4; i < chars; ++i) list[at++] = entry->Link.Buffer[i] < 0x80 ? (char)entry->Link.Buffer[i] : '?';
        list[at++] = 0;
    }
    list[at] = 0;
    return STATUS_SUCCESS;
}

/* A node stage 2 hosts: not removed, and a child its bus still reports. */
static BOOLEAN gateHosted(const WK_NODE *node)
{
    return node->State != NODE_REMOVED && !node->RemoveOwed && (!node->Parent || node->Present);
}

static ULONG gateState(UCHAR state)
{
    switch (state) {
    case NODE_STARTED: return WK_GATE_NODE_STARTED;
    case NODE_STOPPED: return WK_GATE_NODE_STOPPED;
    case NODE_FAILED: return WK_GATE_NODE_FAILED;
    default: return WK_GATE_NODE_NOT_STARTED;
    }
}

static VOID copyId(char *target, const char *id)
{
    ULONG i;
    for (i = 0; id[i] && i + 1 < WK_GATE_ID_CHARS; ++i) target[i] = id[i];
    target[i] = 0;
}

/* The nodes stage 2 hosts and has not removed (section 3.6). Called in the
 * caller's thread without blocking: the list changes only in WINWDM threads
 * and CONFIGMG's callbacks, neither of which runs meanwhile. */
ULONG WkPnpGateNodes(PVOID list, ULONG count)
{
    WK_GATE_NODE *out = list;
    WK_NODE *node;
    ULONG n = 0;
    for (node = nodes; node; node = node->Next) {
        if (!gateHosted(node)) continue;
        if (out && n < count) {
            WK_GATE_NODE *record = &out[n];
            ULONG i;
            for (i = 0; i < sizeof(*record); ++i) ((PUCHAR)record)[i] = 0;
            record->State = gateState(node->State);
            record->Flags = node->Capabilities.Removable ? WK_GATE_NODE_REMOVABLE : 0;
            /* The capability word only where the stack answered (design
             * record 0034, section 3.3); REMOVABLE as it always was. */
            if (node->HaveCaps)
                record->Flags |= WK_GATE_NODE_CAPS | (WK_DEVCAP_WORD(&node->Capabilities) << WK_GATE_NODE_DEVCAP_SHIFT);
            copyId(record->DeviceId, node->DeviceId);
            if (node->Parent && node->Parent->State != NODE_REMOVED) copyId(record->ParentId, node->Parent->DeviceId);
        }
        ++n;
    }
    return n;
}

/* CONFIGMG's query, then its removal, of a node stage 2 hosts that has a
 * devnode, one removal at a time; no other devnode of the system's
 * (section 3.6, question 188). CONFIGMG calls the configuration handler,
 * which drives the passes in the thread of the two calls until each step
 * is answered. */

/* The two calls broadcast the removal to programs (WM_DEVICECHANGE), which
 * the Windows 95 DDK allows only at appy time (PNP.DOC, "Processing System
 * Broadcasts from a VxD"); made in a Win32 program's thread, Windows 95
 * retail's broadcast ran MSGSRV32's code in that thread, which faulted.
 * So they are made at appy time, CONFIGMG's own (Call_At_Appy_Time), the
 * gateway's caller blocked until they are done. On its stack. */
typedef struct {
    WK_NODE *Node;
    WK_DEVNODE Devnode;
    ULONG Result;
    ULONG Semaphore;
    volatile LONG Done;
} WK_GATE_REMOVAL;

static WK_GATE_REMOVAL *gateAppy;

static ULONG removeSubtree(WK_NODE *node, WK_DEVNODE devnode)
{
    ULONG result;
    /* The node may have gone while the call waited for appy time. */
    if (node->State == NODE_REMOVED || node->Devnode != devnode) return WK_CR_INVALID_DEVNODE;
    result = WkTree->QueryRemoveSubTree(devnode, WK_CM_REMOVE_UI_NOT_OK);
    if (result == WK_CR_SUCCESS) result = WkTree->RemoveSubTree(devnode, WK_CM_REMOVE_UI_NOT_OK);
    return result;
}

static WK_CONFIGRET setupPublishedChild(WK_NODE *node, WK_DEVNODE devnode, ULONG generation)
{
    unsigned long status = 0, problem = 0;
    WK_CONFIGRET result, observed;
    if (!canSetUpChild(node, devnode, generation) || !childNeedsSetup(devnode, &status, &problem) ||
        !locatesPublishedChild(node, devnode) || !publishedChild(node, devnode, generation))
        return WK_CR_SUCCESS;
    pnpLogNode(PNP_LOG_BOTH, node, ": child Setup_DevNode READY with status %lx problem %lx", status, problem);
    node->ChildSetupTried = TRUE;
    result = WkCmSetupDevNode(devnode, WK_CM_SETUP_DEVNODE_READY);
    status = problem = 0;
    observed = node->PublicationGeneration == generation ?
        WkTree->GetDevNodeStatus(&status, &problem, devnode, 0) : WK_CR_INVALID_DEVNODE;
    pnpLogNode(PNP_LOG_BOTH, node, ": child Setup_DevNode returned %lx, status query %lx status %lx problem %lx",
        result, observed, status, problem);
    return result;
}

static WK_CONFIGRET runNativePnp(VOID)
{
    WK_NODE *node = nativePnp.Node;
    WK_DEVNODE devnode = nativePnp.Devnode;
    char id[sizeof(node->DeviceId)];
    WK_CONFIGRET result;
    if (!devnode || node->Devnode != devnode) return WK_CR_INVALID_DEVNODE;
    if (nativePnp.Operation == NATIVE_CHILD_SETUP)
        return setupPublishedChild(node, devnode, nativePnp.PublicationGeneration);
    if (nativePnp.Operation == NATIVE_REENUMERATE) {
        if (node->State != NODE_STARTED) return WK_CR_INVALID_DEVNODE;
    } else if (node->State != NODE_REMOVED || nodeOfDevnode(devnode)) return WK_CR_INVALID_DEVNODE;
    result = WkTree->GetDeviceID(devnode, id, sizeof(id), 0);
    if (result != WK_CR_SUCCESS) return result;
    id[sizeof(id) - 1] = 0;
    if (!same(id, node->DeviceId)) return WK_CR_INVALID_DEVNODE;
    if (nativePnp.Operation == NATIVE_REENUMERATE) {
        if (!node->Enumerator || nativeDescendantOwed(node)) return WK_CR_FAILURE;
        if (node->NativeEnumPublicationOnly && !childPublicationPending(node)) return WK_CR_SUCCESS;
        return reenumerateNode(node);
    }
    return WkTree->RemoveSubTree(devnode, WK_CM_REMOVE_UI_NOT_OK);
}

VOID __cdecl WkPnpAppyRemove(unsigned long refData)
{
    plogTracePair(("appy callback enter ref %lx", refData),
        ("appy callback enter"));
    if (refData == GATE_APPY_REF) {
        WK_GATE_REMOVAL *r = gateAppy;
        r->Result = WkSchedInPass() || WkFileCallerWaiting() ? WK_CR_REMOVE_VETOED : removeSubtree(r->Node, r->Devnode);
        r->Done = 1;
        WkPlatSemaphoreSignal(r->Semaphore);
    } else if (refData == NATIVE_APPY_REF && nativePnp.State == NATIVE_QUEUED && WkFileCallerWaiting()) {
        /* Inside CONFIGMG's own call: submitted again after the wait, no
         * attempt used up. */
        nativePnp.State = NATIVE_SUBMIT;
    } else if (refData == NATIVE_APPY_REF && nativePnp.State == NATIVE_QUEUED) {
        WK_CONFIGRET result = WK_CR_FAILURE;
        BOOLEAN ready = !shutdownBegun && !WkSchedInPass() && !servingAny && !telling && !mediaScanning;
        if (nativePnp.Operation == NATIVE_MEDIA) plog("MEDIA: appy callback entered, %s", ready ? "ready" : "deferred");
        if (ready) {
            nativePnp.State = NATIVE_RUNNING;
            result = nativePnp.Operation == NATIVE_MEDIA ? mediaAppy() : runNativePnp();
        }
        finishNativePnp(result);
    }
    plogTracePair(("appy callback leave ref %lx", refData),
        ("appy callback leave"));
}

/* The removal at appy time where the tree has it, else in this thread; a
 * CONFIGRET, or WK_CR_OUT_OF_MEMORY with no semaphore. */
static ULONG removeAtAppyTime(WK_NODE *node, WK_DEVNODE devnode)
{
    WK_GATE_REMOVAL r;
    ULONG result;
    if (!WkTree->CallAtAppyTime) return removeSubtree(node, devnode);
    zero(&r, sizeof(r));
    r.Node = node;
    r.Devnode = devnode;
    r.Semaphore = WkPlatSemaphoreCreate();
    if (!r.Semaphore) return WK_CR_OUT_OF_MEMORY;
    gateAppy = &r;
    result = WkTree->CallAtAppyTime(appyRemove, GATE_APPY_REF, 0);
    if (result == WK_CR_SUCCESS) {
        while (!r.Done) WkPlatSemaphoreWait(r.Semaphore);
        result = r.Result;
    }
    gateAppy = NULL;
    WkPlatSemaphoreDestroy(r.Semaphore);
    return result;
}

/* node is top or below it in stage 2's tree. */
static BOOLEAN within(const WK_NODE *node, const WK_NODE *top)
{
    for (; node; node = node->Parent) if (node == top) return TRUE;
    return FALSE;
}

NTSTATUS WkPnpGateRemove(PCSTR deviceId, PULONG configRet)
{
    WK_NODE *node, *other;
    WK_DEVNODE devnode;
    ULONG result, token;
    *configRet = 0;
    if (!deviceId[0]) return STATUS_OBJECT_NAME_NOT_FOUND;
    for (node = nodes; node; node = node->Next)
        if (gateHosted(node) && node->Devnode && same(node->DeviceId, deviceId)) break;
    if (!node) return STATUS_OBJECT_NAME_NOT_FOUND;
    token = WkPlatDisable();
    if (gateRemoving || WkFileCallerWaiting() || nativePnp.State == NATIVE_QUEUED || nativePnp.State == NATIVE_RUNNING) {
        WkPlatRestore(token);
        return STATUS_DEVICE_BUSY;
    }
    gateRemoving = TRUE;
    WkPlatRestore(token);
    devnode = node->Devnode;
    result = removeAtAppyTime(node, devnode);
    if (result == WK_CR_SUCCESS) {
        /* Every devnode of the subtree is gone. A child no driver was
         * installed for has no handler of stage 2's on its devnode, so
         * CONFIGMG removed it without CONFIG_REMOVE: its node is removed
         * here as CONFIG_REMOVE removes one (the PDO sent REMOVE_DEVICE),
         * the devnodes CONFIGMG let go forgotten first. */
        for (other = nodes; other; other = other->Next)
            if ((other->State != NODE_REMOVED || other->NativeRemoveOwed) && within(other, node)) {
                invalidatePublication(other);
                other->Devnode = 0;
                other->NativeRemoveOwed = FALSE;
            }
        if (node->State != NODE_REMOVED && !shutdownBegun) {
            /* Owed, for the PnP thread to serve: a flag, which takes no
             * memory, since no later removal could name the node now; it
             * takes the REMOVE_DEVICE before the removal, or stays owed.
             * The node is not listed from here; the passes are driven
             * for up to 10 s so that the removal is mostly done on return. */
            ULONGLONG deadline = WkSchedInterruptTime() + (ULONGLONG)10000 * 10000;
            node->RemoveOwed = TRUE;
            removalsOwed = TRUE;
            WvKeSetEvent(&requestEvent, 0, FALSE);
            while (node->RemoveOwed && WkSchedInterruptTime() < deadline) WkSchedPass();
            pnpLogKey(PNP_LOG_BOTH, deviceId, NULL, node->Number, ": removed with no handler of its own%s",
                node->RemoveOwed ? ", still owed" : "");
        }
    }
    gateRemoving = FALSE;
    WvKeSetEvent(&requestEvent, 0, FALSE);
    pnpLogKey(PNP_LOG_BOTH, deviceId, NULL, node->Number, ": removal asked through the gateway, CONFIGRET %lu", result);
    *configRet = result;
    return STATUS_SUCCESS;
}

const WK_EXPORT WkPnpExports[] = {
    { "IoGetDeviceProperty", (PVOID)ioGetDeviceProperty },
    { "WkQueryDeviceInstanceNameProperty", (PVOID)queryDeviceInstanceNameProperty },
    { "IoOpenDeviceRegistryKey", (PVOID)ioOpenDeviceRegistryKey },
    { "IoRegisterDeviceInterface", (PVOID)ioRegisterDeviceInterface },
    { "IoSetDeviceInterfaceState", (PVOID)ioSetDeviceInterfaceState },
    { "IoGetDeviceInterfaces", (PVOID)ioGetDeviceInterfaces },
    { "IoGetDeviceInterfaceAlias", (PVOID)ioGetDeviceInterfaceAlias },
    { "IoOpenDeviceInterfaceRegistryKey", (PVOID)ioOpenDeviceInterfaceRegistryKey },
    { "IoRegisterPlugPlayNotification", (PVOID)ioRegisterPlugPlayNotification },
    { "IoUnregisterPlugPlayNotification", (PVOID)ioUnregisterPlugPlayNotification },
    { "IoInvalidateDeviceState", (PVOID)ioInvalidateDeviceState },
    { "IoReportTargetDeviceChange", (PVOID)ioReportTargetDeviceChange },
    { "IoReportTargetDeviceChangeAsynchronous", (PVOID)ioReportTargetDeviceChangeAsynchronous },
    { "IoRequestDeviceEject", (PVOID)ioRequestDeviceEject },
    { NULL, NULL }
};
