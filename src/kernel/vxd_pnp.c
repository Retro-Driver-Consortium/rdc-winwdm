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
#include "vxd_tree.h"
#include "wdmnotify.h"
#include "vxd_seh.h"
#include "wk_gate.h"
#include "wk_audio.h"
#include "../include/wkdevcap.h"
#include "vxd_plat31.h"

#define WK_REG_SZ 1
#define WK_REG_BINARY 3
#define WK_REG_MULTI_SZ 7
#define WK_NAME_CHARS 64

extern PDMA_ADAPTER NTAPI WvIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG registers);
NTSTATUS WkLoaderMap(const UCHAR *file, ULONG size, PUCHAR *base, PULONG handle, PULONG imageSize,
    PVOID *entry, PULONG imports, PULONG missing,
    VOID (*note)(PVOID context, const char *module, const char *name), PVOID context);
VOID WkLoaderUnmap(ULONG pageHandle);

enum { NODE_NEW, NODE_OWNED, NODE_STARTED, NODE_STOPPED, NODE_REMOVED, NODE_FAILED };
enum { REQUEST_START = 1, REQUEST_RELATIONS, REQUEST_STOP, REQUEST_REMOVE, REQUEST_APM,
    REQUEST_QUERY, REQUEST_CANCEL, REQUEST_REPLAY_START, REQUEST_START_PULL };
enum { START_UNDEFERRED, START_WAITING_FOR_WORKER, START_REPLAY_QUEUED };
/* REQUEST_QUERY's and REQUEST_CANCEL's argument. */
enum { QUERY_STOP = 0, QUERY_REMOVE = 1 };
enum { REQUEST_PREREMOVE = 20 };

typedef struct _WK_IMAGE {
    struct _WK_IMAGE *Next;
    char File[WK_NAME_CHARS];
    PUCHAR Base;
    ULONG Pages;
    ULONG Size;
    PDRIVER_OBJECT Driver;
    UNICODE_STRING RegistryPath;
    NTSTATUS EntryStatus;
} WK_IMAGE;

typedef struct _WK_NODE {
    struct _WK_NODE *Next;
    struct _WK_NODE *Parent;
    WK_DEVNODE Devnode;
    WK_DEVNODE StartProblemDevnode;    /* the handle for which we set code 10 */
    PDEVICE_OBJECT Pdo;
    BOOLEAN OwnPdo;
    BOOLEAN Present;
    BOOLEAN StartPending;
    UCHAR DeferredStart;
    ULONG StartGeneration;
    WK_CONFIGRET StartConfigResult;
    BOOLEAN Enumerator;
    BOOLEAN Added;                     /* AddDevice done: the stack exists */
    BOOLEAN Filtered;                  /* at least one filter was called */
    BOOLEAN QueryStop, QueryRemove;    /* a query the stack agreed to is outstanding */
    UCHAR State;
    char Driver[WK_NAME_CHARS];
    char DeviceId[200];
    WK_CMCONFIG Config;
    ULONG Bus, Device, Function;
    BOOLEAN PciKnown;
    PWSTR IdDevice, IdInstance, IdHardware, IdCompatible, Description;
    DEVICE_CAPABILITIES Capabilities;
    BOOLEAN HaveCaps;                  /* the stack answered the last IRP_MN_QUERY_CAPABILITIES */
    BOOLEAN AudioRemoving;
    volatile BOOLEAN RemoveOwed;       /* its devnode removed, its own removal not yet served */
    BOOLEAN NativeRemoveOwed;          /* WDM stack gone, CONFIGMG still owns the handle */
    volatile ULONG PublishingChildren; /* native enumeration still publishing this bus */
    BOOLEAN NativeEnumPublicationOnly; /* no native removal to refresh */
    UCHAR NativeEnumAttempts;
    ULONG NativeRetryAt;
    volatile ULONG NativeDiscoveryAt;
    PIRP HeldRemove;                   /* the owed removal's REMOVE_DEVICE, taken before it is served */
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
typedef struct {
    NTSTATUS Status;
    volatile LONG Done;
    volatile LONG Withdrawn;
    volatile LONG Committed;           /* past the point of no return: no longer withdrawable */
    LONG Owners;
} WK_SYNC;

typedef struct {
    LIST_ENTRY Entry;
    UCHAR Kind;
    WK_NODE *Node;
    ULONG Argument;
    WK_SYNC *Sync;                     /* NULL for work nobody waits for */
} WK_REQUEST;

/* An interface is its device, class and reference string: registered again
 * it is the same entry, with the same link, when its device has come back
 * too (a device with no id of its own is not known again). */
typedef struct _WK_INTERFACE {
    struct _WK_INTERFACE *Next;
    GUID Class;
    char DeviceId[200];
    char *Reference;                   /* "" for none */
    UNICODE_STRING Link;               /* \??\WDMIF#... */
    UNICODE_STRING Device;             /* \Device\WinWdmIf<n>, the PDO's name for it */
    PDEVICE_OBJECT Pdo;                /* NULL while its device is gone */
    BOOLEAN Enabled;
    ULONG AudioInstance, AudioGeneration;
} WK_INTERFACE;

static WK_NODE *nodes;
static WK_IMAGE *images;
static WK_INTERFACE *interfaces;
static LIST_ENTRY requests;
static KEVENT requestEvent;
static KDPC fileWorkerChanged;
static PDRIVER_OBJECT pnpDriver;
static BOOLEAN initialized, filesReady;
static volatile LONG shutdownBegun;     /* record 0038, section 3.3 */
static ULONG nodeCount, interfaceCount;

/* One appy slot shared by native work and the gateway (record 0004,
 * 3.9.1). An accepted callback can stay queued until System_Exit. */
enum { NATIVE_IDLE, NATIVE_SUBMIT, NATIVE_QUEUED, NATIVE_RUNNING, NATIVE_DONE };
static struct {
    WK_NODE *Node;
    WK_DEVNODE Devnode;
    BOOLEAN Reenumerate;
    volatile UCHAR State;
    WK_CONFIGRET Result;
} nativePnp;
enum { NATIVE_APPY_REF, GATE_APPY_REF };
static volatile BOOLEAN gateRemoving;
static volatile BOOLEAN servingAny;     /* the PnP thread is serving a request */
static volatile BOOLEAN nativeWorkDue;  /* native removal or enumeration is owed */
#define NATIVE_ATTEMPTS 3
static volatile BOOLEAN nativeDiscoveryDue;
/* Registration-depth heuristic for the nesting observed in record 0059. */
static volatile ULONG driverRegistrationDepth;
#define NATIVE_ENUM_RETRY_MS 1000
#define NATIVE_DISCOVERY_MS 250
#define DEFERRED_START_REGISTRATION_DEPTH 2
#define CONFIG_START_WAIT_MS 30000

static BOOLEAN within(const WK_NODE *node, const WK_NODE *top);
static WK_NODE *rootOf(WK_NODE *node);
static WK_CONFIGRET reenumerateNode(WK_NODE *node);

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

#ifdef WK_CM_TRACE
#define plog WkCmTraceLog
VOID WkCmTraceLog(PCSTR format, ...)
#else
static VOID plog(PCSTR format, ...)
#endif
{
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    WkFormat(line, sizeof(line), format, arguments);
    va_end(arguments);
    WkPlatDebug("WINWDM PnP: ");
    WkPlatDebug(line);
    WkPlatDebug("\r\n");
}

#ifdef WK_CM_TRACE
BOOLEAN WkCmTraceShutdownActive(VOID) { return shutdownBegun != 0; }

unsigned int WkCmTracePhysicalIf(VOID)
{
    ULONG flags = WkPlatDisable();
    WkPlatRestore(flags);
    return (flags & 0x200) != 0; /* EFLAGS.IF in the saved mask token. */
}
#endif

#ifdef WK_CM_TRACE
static WK_CONFIGRET cmStartResult(const char *id, const char *call, WK_CONFIGRET result)
{
    plog("%s: %s %08lx", id, call, (ULONG)result);
    return result;
}
#else
#define cmStartResult(id, call, result) (result)
#endif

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

static BOOLEAN queueWithResult(UCHAR kind, WK_NODE *node, ULONG argument, WK_SYNC *sync)
{
    WK_REQUEST *request = WkPoolAllocate(sizeof(*request));
    ULONG token;
    if (!request) {
        plog("no memory to queue request %u", kind);
        return FALSE;
    }
    request->Kind = kind;
    request->Node = node;
    request->Argument = argument;
    request->Sync = sync;
    token = WkPlatDisable();
    request->Entry.Flink = &requests;
    request->Entry.Blink = requests.Blink;
    requests.Blink->Flink = &request->Entry;
    requests.Blink = &request->Entry;
    WkPlatRestore(token);
#ifdef WK_CM_TRACE
    if (isStartRequest(kind))
        plog("%s: start request wake enter", node->DeviceId);
#endif
    WvKeSetEvent(&requestEvent, 0, FALSE);
#ifdef WK_CM_TRACE
    if (isStartRequest(kind))
        plog("%s: start request wake leave", node->DeviceId);
#endif
    return TRUE;
}

static BOOLEAN isWindows95(VOID)
{
    ULONG version = WkPlat31VmmVersion();
    return version >= 0x0400 && version < 0x040A;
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
#ifdef WK_CM_TRACE
        if (WkFileWorkerStatus() == WK_FILE_WORKER_READY)
            plog("native file worker ready, VMM clock %08lx", WkPlatMilliseconds());
#endif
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
            plog("%s: deferred start failed, CONFIGMG problem reporting unavailable", node->DeviceId);
        else if (result != WK_CR_SUCCESS)
            plog("%s: deferred start failed, Set_DevNode_Problem returned %08lx", node->DeviceId, result);
        return;
    }

    if (!devnode || node->StartProblemDevnode != devnode || !WkTree->SetDevNodeProblem) return;
    result = WkTree->GetDevNodeStatus(&status, &problem, devnode, 0);
    if (result != WK_CR_SUCCESS) {
        plog("%s: restarted, Get_DevNode_Status returned %08lx", node->DeviceId, result);
        return;
    }
    /* CONFIGMG may already have cleared or replaced the problem. */
    if ((status & WK_DN_HAS_PROBLEM) && problem == WK_CM_PROB_FAILED_START) {
        result = WkTree->SetDevNodeProblem(devnode, WK_CM_PROB_NONE,
            WK_CM_SET_DEVNODE_PROBLEM_OVERRIDE);
        if (result != WK_CR_SUCCESS) {
            plog("%s: restarted, clearing start problem returned %08lx", node->DeviceId, result);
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
    plog("%s: deferred start failed: %s", node->DeviceId, reason);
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
            if (!queueWithResult(REQUEST_REPLAY_START, node, generation, NULL) &&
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

static VOID queue(UCHAR kind, WK_NODE *node) { queueWithResult(kind, node, 0, NULL); }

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
#ifdef WK_CM_TRACE
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    UCHAR major = stack->MajorFunction, minor = stack->MinorFunction;
    if (major == IRP_MJ_PNP)
        plog("%s: PnP IRP %u dispatch/wait enter", node->DeviceId, minor);
#endif
    status = WkIoSendAndWait(node->Pdo, irp);
#ifdef WK_CM_TRACE
    if (major == IRP_MJ_PNP)
        plog("%s: PnP IRP %u dispatch/wait leave %08lx", node->DeviceId, minor, status);
#endif
    if (information) *information = irp->IoStatus.Information;
    WvIoFreeIrp(irp);
    return status;
}

static NTSTATUS simplePnp(WK_NODE *node, UCHAR minor)
{
    PIRP irp = NULL;
    if (minor == IRP_MN_REMOVE_DEVICE && node->HeldRemove) {
        irp = node->HeldRemove;          /* an owed removal's, taken when there was memory */
        node->HeldRemove = NULL;
    } else irp = pnpIrp(node, IRP_MJ_PNP, minor);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    return send(node, irp, NULL);
}

static NTSTATUS systemPower(WK_NODE *node, SYSTEM_POWER_STATE state, POWER_ACTION action)
{
    PIRP irp = pnpIrp(node, IRP_MJ_POWER, IRP_MN_SET_POWER);
    PIO_STACK_LOCATION stack;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_SUCCESS;
    stack = IoGetNextIrpStackLocation(irp);
    stack->Parameters.Power.Type = SystemPowerState;
    stack->Parameters.Power.State.SystemState = state;
    stack->Parameters.Power.ShutdownType = action;
    return send(node, irp, NULL);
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

static NTSTATUS queryCapabilities(WK_NODE *node)
{
    PIRP irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_QUERY_CAPABILITIES);
    NTSTATUS status;
    node->HaveCaps = FALSE;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    zero(&node->Capabilities, sizeof(node->Capabilities));
    node->Capabilities.Size = sizeof(DEVICE_CAPABILITIES);
    node->Capabilities.Version = 1;
    node->Capabilities.Address = 0xffffffffUL;
    node->Capabilities.UINumber = 0xffffffffUL;
    IoGetNextIrpStackLocation(irp)->Parameters.DeviceCapabilities.Capabilities = &node->Capabilities;
    status = send(node, irp, NULL);
    node->HaveCaps = NT_SUCCESS(status);
    return status;
}

/* ------------------------------------------------------------------ */
/* Images                                                              */
/* ------------------------------------------------------------------ */

static VOID noteMissing(PVOID context, const char *module, const char *name)
{
    (void)context;
    plog("missing import %s!%s", module, name);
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
 * that value is in this key (record 0051). Open only the existing key. */
static LONG readEnumDriver(WK_NODE *node, char *driver, ULONG size)
{
    char path[sizeof(node->DeviceId) + sizeof("Enum\\") - 1] = "Enum\\";
    WK_HKEY key;
    ULONG type = 0, bytes = size;
    LONG error;
    char *id = path + sizeof("Enum\\") - 1;

    if (cmStartResult(node->DeviceId, "Enum recovery: CM_Get_Device_ID",
            WkTree->GetDeviceID(node->Devnode, id, sizeof(node->DeviceId), 0)) != WK_CR_SUCCESS || !id[0])
        return WK_ERROR_FILE_NOT_FOUND;
    path[sizeof(path) - 1] = 0;
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
#ifdef WK_CM_TRACE
    plog("%s: Enum recovery: RegOpenKey %s %08lx", node->DeviceId, path, (ULONG)error);
#endif
    if (error != WK_ERROR_SUCCESS) return error;
    error = WkPlatRegQueryValue(key, "Driver", &type, driver, &bytes);
#ifdef WK_CM_TRACE
    plog("%s: Enum recovery: RegQueryValue Driver %08lx type %lu bytes %lu",
        node->DeviceId, (ULONG)error, type, bytes);
#endif
    WkPlatRegCloseKey(key);
    if (error != WK_ERROR_SUCCESS) return error;
    return type == WK_REG_SZ && bytes > 1 && bytes <= size && driver[bytes - 1] == 0 &&
        length(driver) == bytes - 1 && validDriverBinding(driver) ? WK_ERROR_SUCCESS : WK_ERROR_FILE_NOT_FOUND;
}

/* The property lookup has no earlier software-key result to reuse. */
static LONG readDriverBinding(WK_NODE *node, char *driver, ULONG size, const WK_CONFIGRET *keyResult)
{
    unsigned long bytes = size;
    WK_CONFIGRET result;
    driver[0] = 0;
    result = cmStartResult(node->DeviceId, "CM_Read_Registry_Value Driver",
        WkTree->ReadRegistryValue(node->Devnode, NULL, "Driver", WK_REG_SZ, driver, &bytes, WK_CM_REGISTRY_HARDWARE));
    if (result == WK_CR_SUCCESS) {
        driver[size - 1] = 0;
        return WK_ERROR_SUCCESS;
    }
    plog("%s: software key: CM_Read_Registry_Value Driver %08lx", node->DeviceId, (ULONG)result);
    if (!WkTree->DeviceFilters || result != WK_CR_NO_SUCH_VALUE) return WK_ERROR_FILE_NOT_FOUND;
    if (!keyResult) {
        char key[200];
        if (cmStartResult(node->DeviceId, "Driver property: CM_Get_DevNode_Key software",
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
        plog("%s: software key: no devnode", node->DeviceId);
        return WK_ERROR_FILE_NOT_FOUND;
    }
    keyResult = cmStartResult(node->DeviceId, "CM_Get_DevNode_Key software",
        WkTree->GetDevNodeKey(node->Devnode, NULL, key, size, WK_CM_REGISTRY_SOFTWARE));
    if (keyResult == WK_CR_SUCCESS) {
        key[size - 1] = 0;
        return WK_ERROR_SUCCESS;
    }
    plog("%s: software key: CM_Get_DevNode_Key %08lx", node->DeviceId, (ULONG)keyResult);
    if (!WkTree->DeviceFilters) return WK_ERROR_FILE_NOT_FOUND;
    error = readDriverBinding(node, driver, sizeof(driver), &keyResult);
    if (error != WK_ERROR_SUCCESS) return error;
    if (!validDriverBinding(driver)) {
        plog("%s: software key: Driver value \"%s\" is not <class>\\<instance>", node->DeviceId, driver);
        return WK_ERROR_FILE_NOT_FOUND;
    }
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

static WK_IMAGE *loadImage(WK_NODE *node, const char *fileName)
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
    image = findImage(fileName);
    if (image) return image;
    for (f = 0; f < 2 && !file; ++f) {
        path[0] = 0;
        append(path, sizeof(path), WkWindowsDirectory());
        append(path, sizeof(path), folders[f]);
        append(path, sizeof(path), fileName);
        file = WkImageFileOpen(path);
    }
    if (!file) {
        plog("%s not found under SYSTEM32\\DRIVERS or SYSTEM", fileName);
        return NULL;
    }
    plog("loading %s", path);
    size = WkImageFileSize(file);
    bytes = size && size < 8 * 1024 * 1024 ? WkPoolAllocate(size) : NULL;
    for (done = 0; bytes && done < size; ) {
        ULONG n = WkImageFileRead(file, done, bytes + done, size - done > 32768 ? 32768 : size - done);
        if (!n) break;
        done += n;
    }
    WkImageFileClose(file);
    if (!bytes || done != size) {
        plog("%s: read %lu of %lu bytes", fileName, done, size);
        WkPoolFree(bytes);
        return NULL;
    }
    image = WkPoolAllocate(sizeof(*image));
    if (!image) {
        WkPoolFree(bytes);
        return NULL;
    }
    copy(image->File, fileName, length(fileName) + 1);
    status = WkLoaderMap(bytes, size, &image->Base, &image->Pages, &image->Size, &entry,
        &imports, &missing, noteMissing, NULL);
    exceptions = WkSehScan(bytes, size, &where);
    WkPoolFree(bytes);
    plog("%s: map status %08lx, %lu bytes at %p, %lu imports, %lu missing",
        fileName, status, image->Size, image->Base, imports, missing);
    image->Next = images;
    images = image;
    /* With the check narrowed (record 0007, section 4, step 8): an image is
     * run only once its own range is installed, since a routine of another
     * image's may call it inside its __try; one with structured exceptions
     * is served by the chain; one the check cannot look through is still
     * refused. */
    if (NT_SUCCESS(status) && !missing && WkSehNarrowed()) {
        if (!WkSehIsCovered(image->Pages)) {
            plog("%s: not run: its range of structured exceptions is not installed", fileName);
            return refuse(image, STATUS_NOT_SUPPORTED);
        }
        if (exceptions == WK_SEH_STORES || exceptions == WK_SEH_TABLE) {
            plog("%s: %s at %08lx; run, the chain of structured exceptions serves it", fileName,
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
        plog("%s: cannot be looked through for structured exceptions at %08lx; not loaded", fileName, where);
        return refuse(image, STATUS_NOT_SUPPORTED);
    }
    if (NT_SUCCESS(status) && !missing && exceptions != WK_SEH_NONE) {
        char allow[8] = "";
        unsigned long bytesRead = sizeof(allow);
        BOOLEAN allowed = cmStartResult(node->DeviceId, "CM_Read_Registry_Value AllowExceptions",
            WkTree->ReadRegistryValue(node->Devnode, NULL, "AllowExceptions", WK_REG_SZ, allow, &bytesRead,
                WK_CM_REGISTRY_SOFTWARE)) == WK_CR_SUCCESS && bytesRead <= 2 && allow[0] == '1' && !allow[1];   /* exactly "1" */
        plog("%s: %s at %08lx; %s", fileName, exceptions == WK_SEH_STORES ? "uses structured exceptions, a store at FS:[0]"
            : exceptions == WK_SEH_TABLE ? "uses structured exceptions, a table of handlers"
            : "cannot be looked through for structured exceptions", where,
            allowed ? "allowed by AllowExceptions" : "not loaded, AllowExceptions is not set");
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
        plog("%s: DriverEntry with %s", fileName, full);
    }
    image->EntryStatus = WkXpRunDriverEntry((PDRIVER_INITIALIZE)entry, image->Driver, &image->RegistryPath);
    if (!NT_SUCCESS(image->EntryStatus)) WkXpDropReinit(image->Driver);
    plog("%s: DriverEntry returned %08lx", fileName, image->EntryStatus);
    return image;
}

/* ------------------------------------------------------------------ */
/* The PDO stage 2 gives a devnode CONFIGMG owns                        */
/* ------------------------------------------------------------------ */

static ULONG NTAPI busGetData(PVOID context, ULONG type, PVOID buffer, ULONG offset, ULONG bytes)
{
    WK_NODE *node = context;
    if (type != PCI_WHICHSPACE_CONFIG || !node->PciKnown) return 0;
    return WkPciRead(node->Bus, node->Device, node->Function, offset, buffer, bytes);
}

static ULONG NTAPI busSetData(PVOID context, ULONG type, PVOID buffer, ULONG offset, ULONG bytes)
{
    WK_NODE *node = context;
    if (type != PCI_WHICHSPACE_CONFIG || !node->PciKnown) return 0;
    return WkPciWrite(node->Bus, node->Device, node->Function, offset, buffer, bytes);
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
    ULONG chars;
    PWSTR ids;
    if (!node->PciKnown || WkPciRead(node->Bus, node->Device, node->Function, 0, config, sizeof(config)) != sizeof(config))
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
    switch (stack->MinorFunction) {
    case IRP_MN_START_DEVICE:
        /* Memory, I/O and bus mastering on, as NT's PCI driver leaves a
         * started function. */
        if (node->PciKnown) {
            USHORT command = 0;
            WkPciRead(node->Bus, node->Device, node->Function, 4, &command, 2);
            command |= 7;
            WkPciWrite(node->Bus, node->Device, node->Function, 4, &command, 2);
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
        c->Address = node->PciKnown ? (node->Device << 16) | node->Function : 0xffffffffUL;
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
            if (node->PciKnown) {
                text[0] = "0123456789ABCDEF"[(node->Bus >> 4) & 15];
                text[1] = "0123456789ABCDEF"[node->Bus & 15];
                text[2] = "0123456789ABCDEF"[(node->Device >> 4) & 15];
                text[3] = "0123456789ABCDEF"[node->Device & 15];
                text[4] = "0123456789ABCDEF"[node->Function & 15];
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
        if (stack->Parameters.ReadWriteConfig.WhichSpace == PCI_WHICHSPACE_CONFIG && node->PciKnown) {
            information = stack->MinorFunction == IRP_MN_READ_CONFIG
                ? WkPciRead(node->Bus, node->Device, node->Function, stack->Parameters.ReadWriteConfig.Offset,
                    stack->Parameters.ReadWriteConfig.Buffer, stack->Parameters.ReadWriteConfig.Length)
                : WkPciWrite(node->Bus, node->Device, node->Function, stack->Parameters.ReadWriteConfig.Offset,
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
    if (cmStartResult(node->DeviceId, "CM_Read_Registry_Value DeviceDesc",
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
        plog("%s: %s %s has no AddDevice", node->DeviceId, kind ? kind : "function driver", file);
        return FALSE;
    }
    status = addDevice(image->Driver, node->Pdo);
    if (kind) plog("%s: %s %s AddDevice %08lx", node->DeviceId, kind, file, status);
    else plog("%s: AddDevice %08lx", node->DeviceId, status);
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
    image = loadImage(node, file);
    if (!image || !image->Driver || !NT_SUCCESS(image->EntryStatus)) {
        plog("%s: %s %s could not load", node->DeviceId, kind ? kind : "function driver", file);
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
#ifdef WK_CM_TRACE
            plog("%s: CM_Read_Registry_Value %s type %lu %08lx",
                node->DeviceId, value, filterTypes[attempt], (ULONG)result);
#endif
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
    plog("%s: cannot read %s %s", node->DeviceId, useClass ? "class" : "device", value);
done:
    if (list && list != local) WkPoolFree(list);
    return ok;
}

static BOOLEAN loadingStack;

static BOOLEAN assembleStack(WK_NODE *node, char *path)
{
    WK_HKEY classKey = 0;
    BOOLEAN filters = WkTree->DeviceFilters, opened, ok;
    WK_STACK_IMAGES stack;
    PDRIVER_OBJECT drivers[WK_STACK_MAX];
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

    /* A callback may need a later image before AddDevice. A retry from
     * an aborted load can wait for a stack that uses its resident image. */
    if (ok) {
        for (i = 0; i < stack.Count; ++i) drivers[i] = stack.Images[i]->Driver;
        WkXpFlushReinitFor(drivers, stack.Count);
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

static BOOLEAN pdoDeleted(WK_NODE *node)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(node->Pdo);
    return extra && extra->Deleted;
}

static BOOLEAN undoAssembly(WK_NODE *node)
{
    if (WvIoGetAttachedDevice(node->Pdo) != node->Pdo)
        plog("%s: incomplete stack REMOVE_DEVICE %08lx", node->DeviceId, simplePnp(node, IRP_MN_REMOVE_DEVICE));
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
        cmStartResult(node->DeviceId, "replay: CM_Get_Device_ID",
            WkTree->GetDeviceID(devnode, id, sizeof(id), 0)) != WK_CR_SUCCESS)
        return FALSE;
    id[sizeof(id) - 1] = 0;
    if (!same(id, node->DeviceId)) return FALSE;
    if (WkTree->GetDriverRef) {
        result = cmStartResult(node->DeviceId, "replay: CM_Get_Device_Driver_Private_DWord",
            WkTree->GetDriverRef(devnode, &refData, 0));
#ifdef WK_CM_TRACE
        plog("%s: replay: driver reference %08lx expected %08lx", node->DeviceId,
            refData, (unsigned long)(ULONG_PTR)node);
#endif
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
    WK_CONFIGRET result = cmStartResult(node->DeviceId, "replay: CM_Get_Alloc_Log_Conf",
        readStartConfig(node, node->Devnode, config));
    if (result == WK_CR_NO_MORE_LOG_CONF) zero(config, sizeof(*config));
    if (result != WK_CR_SUCCESS && result != WK_CR_NO_MORE_LOG_CONF) return FALSE;
    return config->wNumMemWindows <= WK_MAX_MEM_REGISTERS && config->wNumIOPorts <= WK_MAX_IO_PORTS &&
        config->wNumIRQs <= WK_MAX_IRQS && config->wNumDMAs <= WK_MAX_DMA_CHANNELS;
}

static BOOLEAN startIsCurrent(WK_NODE *node, ULONG generation, BOOLEAN replay)
{
    if (node->StartGeneration != generation) return FALSE;
    if (shutdownBegun || node->State == NODE_REMOVED || node->State == NODE_STARTED || node->RemoveOwed) {
        if (replay) retireDeferredStart(node);
        return FALSE;
    }
    return replay ? node->DeferredStart == START_REPLAY_QUEUED : node->DeferredStart == START_UNDEFERRED;
}

static VOID startNode(WK_NODE *node, ULONG generation, BOOLEAN replay, BOOLEAN deferred, BOOLEAN nativePull)
{
    NTSTATUS status;
    ULONG raw, translated;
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
                plog("%s: start deferred for software key (ERROR_LOCK_FAILED)", node->DeviceId);
                return;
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
            plog("%s: resuming deferred start", node->DeviceId);
        }
        assembled = assembleStack(node, keyResult == WK_ERROR_SUCCESS ? path : NULL);
        if (!assembled) {
            undoAssembly(node);
            finishStart(node, FALSE, deferred);
            return;
        }
        node->Added = TRUE;
    } else
        plog("%s: restart on the existing stack", node->DeviceId);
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
            plog("%s: FILTER_RESOURCE_REQUIREMENTS %08lx", node->DeviceId, status);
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
        {
            ULONG i;
            for (i = 0; i < node->Config.wNumMemWindows && i < WK_MAX_MEM_REGISTERS; ++i)
                plog("%s: memory %08lx length %08lx", node->DeviceId, node->Config.dMemBase[i], node->Config.dMemLength[i]);
            for (i = 0; i < node->Config.wNumIOPorts && i < WK_MAX_IO_PORTS; ++i)
                plog("%s: ports %04x length %04x", node->DeviceId, node->Config.wIOPortBase[i], node->Config.wIOPortLength[i]);
            for (i = 0; i < node->Config.wNumIRQs && i < WK_MAX_IRQS; ++i)
                plog("%s: IRQ %u attributes %02x", node->DeviceId, node->Config.bIRQRegisters[i], node->Config.bIRQAttrib[i]);
        }
    }
    {
        PIRP irp = pnpIrp(node, IRP_MJ_PNP, IRP_MN_START_DEVICE);
        if (!irp) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            IoGetNextIrpStackLocation(irp)->Parameters.StartDevice.AllocatedResources = rawList;
            IoGetNextIrpStackLocation(irp)->Parameters.StartDevice.AllocatedResourcesTranslated = translatedList;
            status = send(node, irp, NULL);
            if (!NT_SUCCESS(status) && node->Filtered)
                plog("%s: STOP_DEVICE after failed start %08lx", node->DeviceId, simplePnp(node, IRP_MN_STOP_DEVICE));
        }
    }
    WkPoolFree(rawList);
    WkPoolFree(translatedList);
    plog("%s: START_DEVICE %08lx", node->DeviceId, status);
#ifdef WK_CM_TRACE
    if (NT_SUCCESS(status)) plog("%s: started stack number %lu", node->DeviceId, node->Number);
#endif
    if (!NT_SUCCESS(status)) {
        finishStart(node, FALSE, deferred);
        return;
    }
    node->State = NODE_STARTED;
    finishStart(node, TRUE, deferred);
    if (node->NativeEnumAttempts) nativeWorkDue = TRUE;
    if (!node->Parent && node->PciKnown && node->OwnPdo) {
        WkPciRead(node->Bus, node->Device, node->Function, 4, &node->StartCommand, 2);
        WkPciRead(node->Bus, node->Device, node->Function, 0x10, &node->StartBar0, 4);
    }
    if (WkNoticeStarted(node)) noticesPending();
    plog("%s: QUERY_CAPABILITIES %08lx", node->DeviceId, queryCapabilities(node));
    plog("%s: QUERY_PNP_DEVICE_STATE %08lx", node->DeviceId, simplePnp(node, IRP_MN_QUERY_PNP_DEVICE_STATE));
    plog("%s: system power S0 %08lx", node->DeviceId, systemPower(node, PowerSystemWorking, PowerActionNone));
    if (!nativePull) queue(REQUEST_RELATIONS, node);
}

/* Hide the filter before waiting for its established streams to drain. */
static VOID retireNodeAudio(WK_NODE *node)
{
    node->AudioRemoving = TRUE;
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
    ULONG token = WkPlatDisable();
    if (nativePnp.State != NATIVE_SUBMIT || shutdownBegun || gateRemoving ||
        WkSchedInPass() || !WkTree->CallAtAppyTime) {
        WkPlatRestore(token);
        return;
    }
    if (nativePnp.Reenumerate && (nativePnp.Node->State != NODE_STARTED ||
        !nativePnp.Node->Enumerator || nativePnp.Node->Devnode != nativePnp.Devnode)) {
        nativePnp.State = NATIVE_IDLE;
        WkPlatRestore(token);
        return;
    }
    nativePnp.State = NATIVE_QUEUED;
    WkPlatRestore(token);
#ifdef WK_CM_TRACE
    plog("%s: native appy submission enter", nativePnp.Node->DeviceId);
#endif
    result = WkTree->CallAtAppyTime(appyRemove, NATIVE_APPY_REF, 0);
#ifdef WK_CM_TRACE
    plog("native appy submission leave %lx", result);
#endif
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

/* Ordinary PnP work. Only undelivered submissions and timed retries need
 * a timed wake. CONFIGMG or the gateway wakes the worker on completion. */
static BOOLEAN serveNativePnp(VOID)
{
    WK_NODE *node;
    ULONG now;
    if (nativePnp.State == NATIVE_DONE) {
        WK_CONFIGRET result = nativePnp.Result;
        BOOLEAN retired = result == WK_CR_SUCCESS || result == WK_CR_INVALID_DEVNODE ||
            result == WK_CR_NO_SUCH_DEVNODE;
        node = nativePnp.Node;
        if (nativePnp.Reenumerate) {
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
                else plog("%s: reenumeration abandoned, CONFIGRET %lx", node->DeviceId, result);
            }
        } else if (retired || !node->Devnode) {
            node->Devnode = 0;
            node->NativeRemoveOwed = FALSE;
            oweNativeEnum(node->Parent);
        } else {
            if (!node->NativeRetryAt)
                plog("%s: native removal still owed, CONFIGRET %lx", node->DeviceId, result);
            node->NativeRetryAt = WkPlatMilliseconds() + 1000;
        }
        nativePnp.State = NATIVE_IDLE;
    }
    if (gateRemoving || nativePnp.State == NATIVE_QUEUED) return FALSE;
    if (nativePnp.State == NATIVE_SUBMIT) {
        WkPlatRequestPass();
        return TRUE;
    }
    if (!nativeWorkDue) return FALSE;
    nativeWorkDue = FALSE;
    now = WkPlatMilliseconds();
    for (node = nodes; node; node = node->Next) {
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
        nativePnp.Reenumerate = !node->NativeRemoveOwed;
        nativePnp.State = NATIVE_SUBMIT;
        WkPlatRequestPass();
        break;
    }
    return nativeWorkDue;
}

static VOID removeNode(WK_NODE *node, BOOLEAN surprise)
{
    WK_NODE *child;
    BOOLEAN deleted;
    retireDeferredStart(node);
    for (child = nodes; child; child = child->Next) {
        if (child->Parent == node && child->State != NODE_REMOVED) removeNode(child, surprise);
        if (surprise && shutdownBegun) return;
    }
    retireNodeAudio(node);
    /* A PDO deleted by another while the node was stopped still has the
     * filters attached above it: they are sent REMOVE_DEVICE, which may free
     * a node's own PDO, whose base reference the delete consumed. A bus
     * driver's child PDO stays allocated by the node's relations reference,
     * dropped below. */
    deleted = node->Pdo && pdoDeleted(node);
    if (node->Pdo && (deleted ? WvIoGetAttachedDevice(node->Pdo) != node->Pdo :
            (node->Added || !node->OwnPdo || WvIoGetAttachedDevice(node->Pdo) != node->Pdo))) {
        if (surprise && (node->State == NODE_STARTED || node->State == NODE_STOPPED))
            plog("%s: SURPRISE_REMOVAL %08lx", node->DeviceId, simplePnp(node, IRP_MN_SURPRISE_REMOVAL));
        plog("%s: REMOVE_DEVICE %08lx", node->DeviceId, simplePnp(node, IRP_MN_REMOVE_DEVICE));
    }
    nodeInterfacesGone(node);
    WkNoticeDrop(node);
    node->State = NODE_REMOVED;
    node->Enumerator = FALSE;
    WkNotifyTarget(node, WK_TARGET_COMPLETE);
    node->NativeEnumAttempts = 0;
    node->NativeRetryAt = 0;
    node->NativeDiscoveryAt = 0;
    if (node->Devnode && node->Parent) {
        if (surprise && WkTree->CallAtAppyTime) {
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
        plog("child of %s gave no device id", parent->DeviceId);
        node->DeviceId[0] = 0;
        return;
    }
    {
        char ids[200];
        if (node->IdHardware && WkPnpMultiToComma(node->IdHardware, ids, sizeof(ids)))
            plog("child %s of %s: hardware ids %s", node->DeviceId, parent->DeviceId, ids);
        else
            plog("child %s of %s", node->DeviceId, parent->DeviceId);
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
        plog("%s: Register_Enumerator %lx", node->DeviceId, result);
        if (result != WK_CR_SUCCESS) return result;
    }
#ifdef WK_CM_TRACE
    plog("%s: Reenumerate_DevNode enter parent %lx flags %lx pass %u thread %u irql %u",
        node->DeviceId, node->Devnode, flags, WkSchedInPass(), WkSchedInThread(), WkIrql);
#endif
    result = WkTree->ReenumerateDevNode(node->Devnode, flags);
    plog("%s: Reenumerate_DevNode %lx", node->DeviceId, result);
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
    plog("%s: BusRelations %08lx, %lu device(s)", node->DeviceId, status, NT_SUCCESS(status) && list ? list->Count : 0);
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
            plog("%s: gone", child->DeviceId);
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
    if (!NT_SUCCESS(status)) plog("%s: removal refused by a notification, %08lx", node->DeviceId, status);
    else {
        status = simplePnp(node, (UCHAR)(what == QUERY_STOP ? IRP_MN_QUERY_STOP_DEVICE : IRP_MN_QUERY_REMOVE_DEVICE));
        plog("%s: %s %08lx", node->DeviceId, what == QUERY_STOP ? "QUERY_STOP_DEVICE" : "QUERY_REMOVE_DEVICE", status);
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
        plog("%s: CANCEL_STOP_DEVICE %08lx", node->DeviceId, simplePnp(node, IRP_MN_CANCEL_STOP_DEVICE));
        node->QueryStop = FALSE;
    }
    if (node->QueryRemove) {
        plog("%s: CANCEL_REMOVE_DEVICE %08lx", node->DeviceId, simplePnp(node, IRP_MN_CANCEL_REMOVE_DEVICE));
        node->QueryRemove = FALSE;
        WkNotifyTarget(node, WK_TARGET_CANCELLED);
        for (child = nodes; child; child = child->Next)
            if (child->Parent == node) cancelNode(child);
    }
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
    status = simplePnp(node, IRP_MN_STOP_DEVICE);
    plog("%s: STOP_DEVICE %08lx", node->DeviceId, status);
    node->QueryStop = FALSE;
    node->State = NODE_STOPPED;                /* the FDO stays attached */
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
        plog("%s: STOP_DEVICE %08lx", node->DeviceId, simplePnp(node, IRP_MN_STOP_DEVICE));
        node->QueryStop = FALSE;
        node->State = NODE_STOPPED;
        node->NativeDiscoveryAt = 0;
    }
}

static WK_SYNC *serving;                /* the waiting record of the request being served */

static NTSTATUS preremove(WK_NODE *node)
{
    NTSTATUS status;
    if (node->State == NODE_STARTED && !node->QueryRemove) {
        status = queryNode(node, QUERY_REMOVE);
        if (!NT_SUCCESS(status)) return status;
    }
    /* CONFIGMG stopped waiting while the query was out and was told of a
     * veto: nothing is stopped, and the agreement is cancelled instead. */
    /* CONFIGMG stopped waiting while the query was out and was told of a
     * veto: nothing is stopped, and the agreement is cancelled instead.
     * Otherwise the request is committed before the first STOP_DEVICE:
     * from here its caller waits for the stops however long they take, so
     * CONFIGMG is never told of a veto for a subtree that ends up stopped. */
    if (serving) {
        ULONG token = WkPlatDisable();
        BOOLEAN withdrawn = serving->Withdrawn != 0;
        if (!withdrawn) serving->Committed = 1;
        WkPlatRestore(token);
        if (withdrawn) {
            cancelNode(node);
            return STATUS_CANCELLED;
        }
    }
    stopSubtree(node);
    return STATUS_SUCCESS;
}

static NTSTATUS removeRequested(WK_NODE *node)
{
    if (node->State == NODE_REMOVED) return STATUS_SUCCESS;   /* removed with its parent already */
    if (node->State == NODE_STARTED && !node->QueryRemove) {
        NTSTATUS status = queryNode(node, QUERY_REMOVE);
        if (!NT_SUCCESS(status)) return status;
    }
    removeNode(node, FALSE);
    return STATUS_SUCCESS;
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
    PIRP irp = pnpIrp(node, IRP_MJ_POWER, minor);
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    *givenUp = FALSE;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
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
        plog("%s: system power S0 %08lx%s", node->DeviceId, status, late ? ", not answered in 10 s" : "");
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
    plog("%s: late power IRP completed, system power S0 %08lx", node->DeviceId, status);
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
        plog("%s: APM query S%lu %08lx", node->DeviceId, (ULONG)(state - PowerSystemWorking), status);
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
        plog("%s: APM sleep S%lu %08lx%s", node->DeviceId, (ULONG)(state - PowerSystemWorking), status,
            late ? ", not answered in 10 s" : "");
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
        ULONG bar = 0;
        if (node->Parent || !node->PciKnown || !node->OwnPdo || node->State != NODE_STARTED) continue;
        WkPciRead(node->Bus, node->Device, node->Function, 4, &command, 2);
        WkPciRead(node->Bus, node->Device, node->Function, 0x10, &bar, 4);
        if (command != node->StartCommand || bar != node->StartBar0)
            plog("%s: after the resume command %04x BAR0 %08lx, at the start %04x %08lx", node->DeviceId,
                command, bar, node->StartCommand, node->StartBar0);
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
        break;
    case WK_CONFIG_APM_RESUME_STANDBY: case WK_CONFIG_APM_RESUME_SUSPEND: case WK_CONFIG_APM_RESUME_CRITICAL:
        if (apmPhase == APM_AWAKE) {
            if (subFunction == WK_CONFIG_APM_RESUME_CRITICAL) plog("APM: critical resume with nothing asleep, nothing sent");
            break;
        }
        if (apmPhase == APM_ASLEEP) resumeCheck();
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
     * every root while a notification callback runs (section 3.3). */
    WvKeInitializeEvent(&never, NotificationEvent, FALSE);
    for (waited = 0; (servingAny || telling || nativePnp.State == NATIVE_RUNNING) &&
        waited < WK_SHUTDOWN_WAIT_MS; waited += 20) {
        LARGE_INTEGER step;
        step.QuadPart = -200000;               /* 20 ms */
        WvKeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &step);
    }
    if (servingAny || telling) plog("shutdown: the PnP thread still %s", telling ? "telling notices" : "serving a request");
    nativeRoot = nativePnp.State == NATIVE_RUNNING ? rootOf(nativePnp.Node) : NULL;
    if (nativeRoot) plog("shutdown: native PnP work still running on %s", nativeRoot->DeviceId);
    /* The drivers waiting on PoRequestShutdownEvent told, once, before the
     * stacks are (record 0040, section 3.7); the PnP thread, where their
     * DriverEntry may have asked, is told and never waited for. */
    WkSchedShutdown(pnpThreadObject);
    for (node = nodes; node; node = node->Next)
        if (telling || rootOf(node)->Busy || rootOf(node) == nativeRoot) {
            if (!node->Parent) plog("%s: left out of the shutdown with its subtree", node->DeviceId);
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
            plog("%s: a power IRP still out, shutdown passed over", node->DeviceId);
            ++passed;
            continue;
        }
        status = powerTimed(node, IRP_MN_SET_POWER, PowerSystemShutdown, PowerActionShutdownOff, LATE_SHUTDOWN, &late);
        if (late) {
            plog("%s: system power shutdown not answered in 10 s, passed over", node->DeviceId);
            ++passed;
        } else {
            plog("%s: system power shutdown %08lx", node->DeviceId, status);
            if (NT_SUCCESS(status)) node->ShutdownOpen = FALSE;
            ++told;
        }
    }
    plog("shutdown pass ended: %lu stack(s) told, %lu passed over", told, passed);
#ifdef WK_CM_TRACE
    plog("shutdown pass end clock %lu", WkPlatMilliseconds());
#endif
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
    for (node = nodes; node; node = node->Next) retireDeferredStart(node);
#ifdef WK_CM_TRACE
    plog("shutdown clock start %lu deadline %lu", shutdownDeadline - bound, shutdownDeadline);
    plog("beginShutdown %s, clock %lu", shutdownThreadObject ? "signals worker" : "uses inline worker",
        WkPlatMilliseconds());
#endif
    plog("shutdown begun: %lu started stack(s), waited for up to %lu s", started, bound / 1000);
    if (shutdownThreadObject) WvKeSetEvent(&shutdownEvent, 0, FALSE);
}

/* The pass's end and every shutdown IRP given up on, waited for where a
 * wait is possible, up to the whole bound from the beginning (section 3.3). */
static VOID waitShutdown(VOID)
{
    LONG left;
#ifdef WK_CM_TRACE
    ULONG now;
    unsigned int physicalIf;
    BOOLEAN settled;
    plog("waitShutdown enter clock %lu ms deadline %lu ms IF %u settled %ld pass %u thread %u",
        WkPlatMilliseconds(), shutdownDeadline, WkCmTracePhysicalIf(), shutdownSettled,
        WkSchedInPass(), WkSchedInThread());
#endif
    if (shutdownSettled || WkSchedInPass() || WkSchedInThread()) return;
    if (!shutdownThreadObject && !shutdownRan) {
        /* No thread of its own: the pass in this caller, every IRP of it
         * dispatched from a thread of its own, so the caller only waits. */
        shutdownRan = TRUE;
        shutdownAll();
        shutdownEnded = 1;
        settle();
    }
#ifdef WK_CM_TRACE
    physicalIf = WkCmTracePhysicalIf();
    now = WkPlatMilliseconds();
    left = (LONG)(shutdownDeadline - now);
    settled = left > 0 && WkSchedRunUntil(&shutdownSettled, (ULONG)left);
    plog("waitShutdown sample clock %lu ms deadline %lu ms left %ld ms IF %u",
        now, shutdownDeadline, left, physicalIf);
    if (!settled) {
#else
    left = (LONG)(shutdownDeadline - WkPlatMilliseconds());
    if (left <= 0 || !WkSchedRunUntil(&shutdownSettled, (ULONG)left)) {
#endif
        plog("shutdown: %s at the whole bound", shutdownEnded ? "a shutdown IRP still out" : "the pass not ended");
#ifdef WK_CM_TRACE
        plog("shutdown clock at whole bound %lu", WkPlatMilliseconds());
#endif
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
        if (node->Parent || !node->ShutdownOpen || node->State == NODE_REMOVED) continue;
        if (node->DeviceOff) {
            plog("%s: shutdown not completed, but its device sent to a low power state: not contained", node->DeviceId);
            continue;
        }
        if (!node->PciKnown || !node->OwnPdo) {
            plog("%s: shutdown not completed, not a PCI function of the host's: not contained", node->DeviceId);
            continue;
        }
        if (WkPciRead(node->Bus, node->Device, node->Function, 4, &command, 2) != 2) {
            plog("%s: not contained: the command register not read", node->DeviceId);
            continue;
        }
        command = (USHORT)((command & ~WK_PCI_ENABLE_BUS_MASTER) | WK_PCI_DISABLE_LEVEL_INTERRUPT);
        if (WkPciWrite(node->Bus, node->Device, node->Function, 4, &command, 2) != 2 ||
            WkPciRead(node->Bus, node->Device, node->Function, 4, &check, 2) != 2 ||
            (check & WK_PCI_ENABLE_BUS_MASTER))
            plog("%s: not contained: command %04x", node->DeviceId, check);
        else
            plog("%s: contained: bus mastering off, command %04x", node->DeviceId, check);
    }
}

static PVOID pnpThreadObject;          /* the PnP thread, for runSync's identity check */

static NTSTATUS serveKind(UCHAR kind, WK_NODE *node, ULONG argument, BOOLEAN deferred)
{
    switch (kind) {
    case REQUEST_START:
    case REQUEST_START_PULL:
        startNode(node, argument, FALSE, deferred, (BOOLEAN)(kind == REQUEST_START_PULL));
        return node->State == NODE_STARTED || node->DeferredStart != START_UNDEFERRED ?
            STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    case REQUEST_REPLAY_START:
        startNode(node, argument, TRUE, deferred, FALSE);
        return STATUS_SUCCESS;
    case REQUEST_RELATIONS: return relations(node, (BOOLEAN)(argument != 0));
    case REQUEST_STOP: return stopNode(node);
    case REQUEST_REMOVE: return removeRequested(node);
    case REQUEST_QUERY: return queryNode(node, argument);
    case REQUEST_CANCEL: cancelNode(node); return STATUS_SUCCESS;
    case REQUEST_PREREMOVE: return preremove(node);
    case REQUEST_APM: return apmServe(argument);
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
            queueWithResult(REQUEST_RELATIONS, node, FALSE, NULL)) {
            node->NativeDiscoveryAt = 0;
            plog("%s: post-start BusRelations fallback", node->DeviceId);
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
                    owed->HeldRemove = irp;
                    plog("%s: owed removal served, %08lx", owed->DeviceId, serve(REQUEST_REMOVE, owed, 0, TRUE));
                    if (owed->HeldRemove) {          /* not used: the node had gone otherwise */
                        WvIoFreeIrp(owed->HeldRemove);
                        owed->HeldRemove = NULL;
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
            WkPlatRestore(token);
            again.QuadPart = -200000;            /* 20 ms */
            WvKeWaitForSingleObject(&requestEvent, Executive, KernelMode, FALSE, untold ? &again : NULL);
            continue;
        }
        entry->Blink->Flink = entry->Flink;
        entry->Flink->Blink = entry->Blink;
        WkPlatRestore(token);
        request = (WK_REQUEST *)entry;
        if (shutdownBegun) {
            /* No request after the shutdown's beginning (record 0038, section 3.3). */
            plog("%s: request %u cancelled by the shutdown", request->Node ? request->Node->DeviceId : "-", request->Kind);
            if (request->Sync) {
                request->Sync->Status = STATUS_CANCELLED;
                request->Sync->Done = 1;
                releaseSync(request->Sync);
            }
            WkPoolFree(request);
            continue;
        }
        if (request->Sync && request->Sync->Withdrawn) {
            plog("%s: request %u withdrawn before it was served", request->Node ? request->Node->DeviceId : "-", request->Kind);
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
                plog("%s: request %u served late, %08lx, after its caller gave up",
                    request->Node ? request->Node->DeviceId : "-", request->Kind, status);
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
        WkPoolFree(request);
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
static NTSTATUS runSync(UCHAR kind, WK_NODE *node, ULONG argument)
{
    WK_SYNC *sync;
    NTSTATUS status;
    ULONGLONG deadline;
    ULONG token, waitMs = isStartRequest(kind) ? CONFIG_START_WAIT_MS : 10000;
    if (shutdownBegun) return STATUS_CANCELLED;   /* record 0038, section 3.3 */
    if (nativePnp.State == NATIVE_RUNNING) return STATUS_DEVICE_BUSY;
    if (pnpThreadObject && WkSchedCurrentThread() == pnpThreadObject) return serve(kind, node, argument, FALSE);
    if (WkSchedInPass()) {
        plog("%s: request %u refused inside a pass", node ? node->DeviceId : "-", kind);
        return STATUS_DEVICE_BUSY;
    }
    sync = WkPoolAllocate(sizeof(*sync));
    if (!sync) return STATUS_INSUFFICIENT_RESOURCES;
    sync->Status = STATUS_UNSUCCESSFUL;
    sync->Owners = 2;
    if (!queueWithResult(kind, node, argument, sync)) {
        WkPoolFree(sync);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    deadline = WkSchedInterruptTime() + (ULONGLONG)waitMs * 10000;
#ifdef WK_CM_TRACE
    plog("%s: sync request %u wait enter", node ? node->DeviceId : "-", kind);
#endif
    while (!sync->Done && WkSchedInterruptTime() < deadline) WkSchedPass();
#ifdef WK_CM_TRACE
    plog("%s: sync request %u wait leave done %ld", node ? node->DeviceId : "-", kind, sync->Done);
#endif
    if (!sync->Done) {
        BOOLEAN committed;
        token = WkPlatDisable();
        committed = sync->Committed != 0;
        if (!committed) sync->Withdrawn = 1;
        WkPlatRestore(token);
        if (!committed) {
            plog("%s: request %u not served within %lu s, withdrawn", node ? node->DeviceId : "-", kind, waitMs / 1000);
            releaseSync(sync);
            return STATUS_IO_TIMEOUT;
        }
        /* Committed (a PREREMOVE that has begun stopping): its answer is
         * waited for, late or not. */
        plog("%s: request %u committed, waiting past %lu s for it to finish",
            node ? node->DeviceId : "-", kind, waitMs / 1000);
#ifdef WK_CM_TRACE
        plog("%s: committed request %u wait enter", node ? node->DeviceId : "-", kind);
#endif
        while (!WkSchedRunUntil(&sync->Done, 10000)) ;
#ifdef WK_CM_TRACE
        plog("%s: committed request %u wait leave", node ? node->DeviceId : "-", kind);
#endif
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
    return WkTree->CallAtAppyTime && filesReady && !WkSchedInPass() &&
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
    if (node->Parent->PublishingChildren) return FALSE;
    /* Windows 95 can call START before Register_Device_Driver returns.
     * A fresh child image may need the native file worker in that context. */
    return !driverRegistrationDepth || node->Added || findImage(node->Driver) != NULL;
}

#ifdef WK_CM_TRACE
static WK_CONFIGRET __cdecl traceConfigBody(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags)
#else
WK_CONFIGRET __cdecl WkPnpConfigHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags)
#endif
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
            if (!subFunction && node->Devnode == devnode &&
                !(nativePnp.State == NATIVE_RUNNING && nativePnp.Node == node)) {
                node->Devnode = 0;
                node->NativeRemoveOwed = FALSE;
                node->NativeRetryAt = 0;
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
#ifdef WK_CM_TRACE
        if (!node->Parent) plog("%s: Get_Alloc_Log_Conf enter", node->DeviceId);
#endif
        result = cmStartResult(node->DeviceId, "CM_Get_Alloc_Log_Conf",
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
            if (!NT_SUCCESS(status)) return WK_CR_FAILURE;
            if (node->Enumerator && node->Devnode == devnode && node->State == NODE_STARTED)
                armNativeDiscovery(node);
            return WK_CR_SUCCESS;
        }
#ifdef WK_CM_TRACE
        plog("%s: start request queue enter", node->DeviceId);
#endif
        if (!queueWithResult(REQUEST_START, node, node->StartGeneration, NULL))
            return WK_CR_OUT_OF_MEMORY;
#ifdef WK_CM_TRACE
        plog("%s: start request queue leave", node->DeviceId);
#endif
        return WK_CR_SUCCESS;
    }
    case WK_CONFIG_TEST:
        /* The stack decides: a refused query vetoes CONFIGMG's stop or removal. */
        status = runSync(REQUEST_QUERY, node, subFunction == WK_CONFIG_TEST_CAN_REMOVE ? QUERY_REMOVE : QUERY_STOP);
        return NT_SUCCESS(status) ? WK_CR_SUCCESS : WK_CR_REMOVE_VETOED;
    case WK_CONFIG_PREREMOVE: case WK_CONFIG_PREREMOVE2:
        plog("%s: CONFIGMG preremove %lu subfunction %lu", node->DeviceId, function, subFunction);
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
        status = runSync(REQUEST_REMOVE, node, 0);
        return NT_SUCCESS(status) ? WK_CR_SUCCESS : WK_CR_REMOVE_VETOED;
    case WK_CONFIG_SHUTDOWN:
        beginShutdown();
        if (nativePnp.State != NATIVE_RUNNING) {
#ifdef WK_CM_TRACE
            plog("CONFIG_SHUTDOWN calls waitShutdown inline, clock %lu ms", WkPlatMilliseconds());
#endif
            waitShutdown();
        }
#ifdef WK_CM_TRACE
        else plog("CONFIG_SHUTDOWN defers wait to System_Exit, clock %lu ms", WkPlatMilliseconds());
#endif
        return WK_CR_SUCCESS;
    case WK_CONFIG_APM: {
        /* Record 0038, section 3.1. */
        ULONG apm = subFunction & ~WK_CONFIG_APM_UI_ALLOWED;
#ifdef WK_CM_TRACE
        plog("%s: CONFIG_APM %lu raw %08lx flags %08lx pass %u thread %u irql %u",
            node->DeviceId, apm, subFunction, flags, WkSchedInPass(), WkSchedInThread(), WkIrql);
#endif
        /* Windows 98's CONFIGMG reuses these APM message numbers
         * for other subfunctions (question 414). */
        if (!isWindows95()) return WK_CR_DEFAULT;
        if (shutdownBegun || apm > WK_CONFIG_APM_RESUME_CRITICAL) return WK_CR_SUCCESS;
        status = runSync(REQUEST_APM, NULL, apm);
#ifdef WK_CM_TRACE
        plog("CONFIG_APM %lu returned %02x (status %08lx)", apm,
            apm <= WK_CONFIG_APM_TEST_SUSPEND && !NT_SUCCESS(status) ? WK_CR_APM_VETOED : WK_CR_SUCCESS,
            status);
#endif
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

#ifdef WK_CM_TRACE
WK_CONFIGRET __cdecl WkPnpConfigHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE devnode, unsigned long refData, unsigned long flags)
{
    WK_CONFIGRET result;
    plog("config callback enter devnode %lx function %lx subfunction %lx flags %lx pass %u thread %u",
        devnode, function, subFunction, flags, WkSchedInPass(), WkSchedInThread());
    result = traceConfigBody(function, subFunction, devnode, refData, flags);
    plog("config callback leave devnode %lx function %lx result %lx", devnode, function, result);
    return result;
}
#endif

/* CONFIG_ENUMERATE on a hosted parent: a devnode for each child PDO the
 * driver reported, with the ids it gave written where the device installer
 * reads them; CONFIGMG then installs and starts each the usual way. */
WK_CONFIGRET __cdecl WkPnpEnumHandler(unsigned long function, unsigned long subFunction,
    WK_DEVNODE child, WK_DEVNODE parent, unsigned long flags)
{
    WK_NODE *owner, *node;
    BOOLEAN pulled = FALSE, createFailed = FALSE;
    (void)subFunction; (void)child; (void)flags;
#ifdef WK_CM_TRACE
    plog("enum callback enter arg3 %lx arg4 %lx function %lx subfunction %lx flags %lx",
        child, parent, function, subFunction, flags);
#endif
    if (function != WK_CONFIG_ENUMERATE) {
#ifdef WK_CM_TRACE
        plog("enum callback leave arg3 %lx arg4 %lx function %lx result %lx",
            child, parent, function, (unsigned long)WK_CR_DEFAULT);
#endif
        return WK_CR_DEFAULT;
    }
    owner = nodeOfDevnode(parent);
#ifdef WK_CM_TRACE
    plog("enum callback parent %lx: owner %s", parent, owner ? owner->DeviceId : "(none)");
#endif
    if (!parent || shutdownBegun || !owner || owner->State != NODE_STARTED) {
#ifdef WK_CM_TRACE
        plog("enum callback leave arg3 %lx arg4 %lx function %lx result 0 (no started owner)",
            child, parent, function);
#endif
        return WK_CR_SUCCESS;
    }
    /* The local tree calls us from its relations worker. Native CONFIGMG
     * can pull a fresh answer outside the pass, including during registration. */
    if (WkTree->CallAtAppyTime && !WkSchedInPass() &&
        nativePnp.State != NATIVE_RUNNING && driverRegistrationDepth < DEFERRED_START_REGISTRATION_DEPTH)
        pulled = NT_SUCCESS(runSync(REQUEST_RELATIONS, owner, TRUE));
    ++owner->PublishingChildren;
    for (node = nodes; node != owner && !shutdownBegun &&
            owner->Devnode == parent && owner->State == NODE_STARTED; node = node->Next) {
        WK_DEVNODE devnode = 0;
        WK_CONFIGRET r;
        char ids[400];
        if (!canPublishChild(node, owner)) continue;
#ifdef WK_CM_TRACE
        plog("%s: Create_DevNode enter parent %lx", node->DeviceId, parent);
#endif
        r = WkTree->CreateDevNode(&devnode, node->DeviceId, parent, WK_CM_CREATE_DEVNODE_NORMAL);
#ifdef WK_CM_TRACE
        plog("%s: Create_DevNode returned %lx, devnode %lx", node->DeviceId, r, devnode);
#endif
        if (r == WK_CR_ALREADY_SUCH_DEVNODE) {
            WK_NODE *old;
            if (!devnode) WkTree->LocateDevNode(&devnode, node->DeviceId, 0);
            /* Adopting this handle would keep the old CONFIG_START handler
             * and make it look live to the native removal callback. */
            for (old = nodes; old; old = old->Next)
                if (old->NativeRemoveOwed && old->Devnode == devnode && same(old->DeviceId, node->DeviceId)) break;
            if (old) continue;
        }
        plog("%s: Create_DevNode %lx, devnode %lx", node->DeviceId, r, devnode);
        if (!devnode || (r != WK_CR_SUCCESS && r != WK_CR_ALREADY_SUCH_DEVNODE)) {
            createFailed = TRUE;
            continue;
        }
        node->Devnode = devnode;
        if (node->IdHardware && WkPnpMultiToComma(node->IdHardware, ids, sizeof(ids)))
            WkTree->WriteRegistryValue(devnode, NULL, "HardwareID", WK_REG_SZ, ids, length(ids) + 1, WK_CM_REGISTRY_HARDWARE);
        if (node->IdCompatible && WkPnpMultiToComma(node->IdCompatible, ids, sizeof(ids)))
            WkTree->WriteRegistryValue(devnode, NULL, "CompatibleIDs", WK_REG_SZ, ids, length(ids) + 1, WK_CM_REGISTRY_HARDWARE);
        if (node->Description) {
            UNICODE_STRING d;
            d.Buffer = node->Description;
            d.Length = (USHORT)(wideLength(node->Description) * sizeof(WCHAR));
            d.MaximumLength = (USHORT)(d.Length + sizeof(WCHAR));
            if (WkUnicodeToAnsi(&d, ids, sizeof(ids)))
                WkTree->WriteRegistryValue(devnode, NULL, "DeviceDesc", WK_REG_SZ, ids, length(ids) + 1, WK_CM_REGISTRY_HARDWARE);
        }
        /* A WKNDIS\ADAPTER node tells WKNDIS95.SYS which adapter it stands
         * for: Windows 95 OSR2's NDIS.VXD reads a miniport's configuration
         * from the node's software key and refuses NdisWriteConfiguration,
         * so the translator reads this value there (design record 0030,
         * section 3.8; question 520). Written before CONFIGMG starts the new
         * node, and only into an installed node's key (a Driver value in its
         * hardware key), so that no software key is made here. */
        {
            char address[13];
            unsigned long bytes = sizeof(ids);
            if (WkPnpNdisNodeAddress(node->IdDevice, node->IdInstance, address, sizeof(address))
                    && WkTree->ReadRegistryValue(devnode, NULL, "Driver", WK_REG_SZ, ids, &bytes, WK_CM_REGISTRY_HARDWARE) == WK_CR_SUCCESS)
                plog("%s: WkNdisAddress %s, %lx", node->DeviceId, address, WkTree->WriteRegistryValue(devnode, NULL, "WkNdisAddress",
                    WK_REG_SZ, address, length(address) + 1, WK_CM_REGISTRY_SOFTWARE));
        }
    }
    --owner->PublishingChildren;
    if (pulled && !shutdownBegun && owner->Devnode == parent && owner->State == NODE_STARTED) {
        if (!childPublicationPending(owner))
            owner->NativeDiscoveryAt = 0;
        else if (createFailed && !owner->NativeEnumAttempts)
            armNativeDiscovery(owner);
    }
#ifdef WK_CM_TRACE
    plog("enum callback leave arg3 %lx arg4 %lx function %lx result 0", child, parent, function);
#endif
    return WK_CR_SUCCESS;
}

/* Query by name independently of type: a malformed DeviceVxDs is still a
 * binding, and a malformed hardware DevLoader must mask the software one. */
static WK_CONFIGRET readDevloaderKey(WK_DEVNODE devnode, unsigned long which, char *loader, ULONG capacity)
{
    char path[256], probe;
    WK_HKEY key;
    ULONG type, bytes = sizeof(probe);
    LONG error;
    WK_CONFIGRET r = WK_CR_FAILURE;

    path[0] = path[sizeof(path) - 1] = 0;
    if (WkTree->GetDevNodeKey(devnode, NULL, path, sizeof(path), which) != WK_CR_SUCCESS ||
            path[sizeof(path) - 1] || !path[0] ||
            WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key) != WK_ERROR_SUCCESS)
        return WK_CR_FAILURE;
    error = WkPlatRegQueryValue(key, "DeviceVxDs", &type, &probe, &bytes);
    if (error == WK_ERROR_FILE_NOT_FOUND) {
        if (!loader) r = WK_CR_SUCCESS;
        else {
            bytes = capacity;
            error = WkPlatRegQueryValue(key, "DevLoader", &type, loader, &bytes);
            if (error == WK_ERROR_FILE_NOT_FOUND) r = WK_CR_NO_SUCH_VALUE;
            else if (error == WK_ERROR_SUCCESS && type == WK_REG_SZ && bytes == capacity &&
                    !loader[capacity - 1] && same(loader, "*WDMKIT"))
                r = WK_CR_SUCCESS;
        }
    }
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

    r = readDevloaderKey(devnode, WK_CM_REGISTRY_HARDWARE, loader, sizeof(loader));
    if (r == WK_CR_NO_SUCH_VALUE)
        return readDevloaderKey(devnode, WK_CM_REGISTRY_SOFTWARE, loader, sizeof(loader)) == WK_CR_SUCCESS;
    return r == WK_CR_SUCCESS &&
        readDevloaderKey(devnode, WK_CM_REGISTRY_SOFTWARE, NULL, 0) == WK_CR_SUCCESS;
}

WK_CONFIGRET WkPnpNewDevnode(WK_DEVNODE devnode, unsigned long loadType)
{
    WK_NODE *node = NULL;
    char driver[WK_NAME_CHARS], id[200];
    unsigned long bytes = sizeof(driver), status = 0, problem = 0;
    WK_CONFIGRET r;
    BOOLEAN premarkDispatch;
    if (loadType != WK_DLVXD_LOAD_DEVLOADER && loadType != WK_DLVXD_LOAD_DRIVER) return WK_CR_DEFAULT;
    id[0] = 0;
    r = WkTree->GetDeviceID(devnode, id, sizeof(id), 0);
    id[sizeof(id) - 1] = 0;
    (void)cmStartResult(id, "CM_Get_Device_ID", r);
    if (cmStartResult(id, "CM_Read_Registry_Value NTMPDriver",
            WkTree->ReadRegistryValue(devnode, NULL, "NTMPDriver", WK_REG_SZ, driver, &bytes,
                WK_CM_REGISTRY_SOFTWARE)) != WK_CR_SUCCESS) {
        plog("%s: no NTMPDriver", id);
        return WK_CR_FAILURE;
    }
    driver[sizeof(driver) - 1] = 0;
    premarkDispatch = loadType == WK_DLVXD_LOAD_DEVLOADER && WkTree->GetVersion &&
        WkTree->GetVersion() >= 0x040a;  /* CONFIGMG 4.10, CONFIGMG.H */
    r = cmStartResult(id, "CM_Get_DevNode_Status",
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
            plog("%s: CONFIGMG loaded-node reference query %lx, ref %lx", id, r, refData);
            if (r == WK_CR_SUCCESS) {
                if (node && node->State != NODE_NEW && refData == (unsigned long)(ULONG_PTR)node)
                    return WK_CR_SUCCESS;
                if (!refData && (!node || node->State == NODE_NEW) && selfDevloaderPremark(devnode, status))
                    goto registerDriver;
            }
        }
        plog("%s: already has a driver, left alone", id);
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
    }
    if (node->Devnode != devnode) {
        node->Enumerator = FALSE;
        node->NativeDiscoveryAt = 0;
    }
    node->Devnode = devnode;
    copy(node->Driver, driver, length(driver) + 1);
    node->State = NODE_OWNED;
    if (WkTree->CallAtAppyTime && !node->Enumerator) {
        r = WkTree->RegisterEnumerator(devnode, enumHandler, WK_CM_REGISTER_ENUMERATOR_SOFTWARE);
        plog("%s: Register_Enumerator %lx", id, r);
        node->Enumerator = r == WK_CR_SUCCESS;
    }
#ifdef WK_CM_TRACE
    plog("%s: Register_Device_Driver enter devnode %lx", id, devnode);
#endif
    ++driverRegistrationDepth;
    r = WkTree->RegisterDeviceDriver(devnode, configHandler, (unsigned long)(ULONG_PTR)node,
        WK_CM_REGISTER_DEVICE_DRIVER_REMOVABLE | WK_CM_REGISTER_DEVICE_DRIVER_DISABLEABLE);
    --driverRegistrationDepth;
#ifdef WK_CM_TRACE
    plog("%s: Register_Device_Driver leave devnode %lx result %lx", id, devnode, r);
#endif
    plog("%s: %s, %s%s, Register_Device_Driver %lx", id, driver,
        node->Parent ? "child" : (node->PciKnown ? "PCI" : "not PCI"),
        WkVxdLoaded("NTKERN  ") ? ", NTKERN present" : "", r);
    if (premarkDispatch && r != WK_CR_SUCCESS && node->State == NODE_OWNED) node->State = NODE_NEW;
    return r;
}

VOID WkPnpInitialize(VOID)
{
    if (initialized) return;
    initialized = TRUE;
    requests.Flink = requests.Blink = &requests;
    WvKeInitializeEvent(&requestEvent, SynchronizationEvent, FALSE);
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
}

/* The file system is up: images can be read. */
VOID WkPnpInitComplete(VOID)
{
    WK_NODE *node;
    filesReady = TRUE;
    plog("Init_Complete: %lu devnode(s) owned", nodeCount);
    for (node = nodes; node; node = node->Next)
        if (node->StartPending && node->State != NODE_REMOVED &&
            !queueWithResult(REQUEST_START, node, node->StartGeneration, NULL))
            finishStart(node, FALSE, TRUE);
}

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
#ifdef WK_CM_TRACE
        plog("%s: CM_Read_Registry_Value %s %08lx", node->DeviceId, name, (ULONG)status);
#endif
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
        return node->PciKnown ? STATUS_SUCCESS : STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyLegacyBusType:
        return node->PciKnown ? putUlong(PCIBus, buffer, bytes, result) : STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyBusNumber:
        return node->PciKnown ? putUlong(node->Bus, buffer, bytes, result) : STATUS_INVALID_DEVICE_REQUEST;
    case DevicePropertyEnumeratorName: {
        char name[16];
        ULONG i;
        for (i = 0; i < sizeof(name) - 1 && node->DeviceId[i] && node->DeviceId[i] != '\\'; ++i) name[i] = node->DeviceId[i];
        name[i] = 0;
        return putAnsi(name, buffer, bytes, result);
    }
    case DevicePropertyAddress:
        if (node->PciKnown) return putUlong((node->Device << 16) | node->Function, buffer, bytes, result);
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

/* Windows 98's form: the device key is the devnode's own Enum key, the
 * driver key its software key (record 0004, section 3.8). */
static NTSTATUS NTAPI ioOpenDeviceRegistryKey(PDEVICE_OBJECT pdo, ULONG type, ACCESS_MASK access, PHANDLE handle)
{
    WK_NODE *node = nodeOfPdo(pdo);
    char key[200];
    (void)access;
    *handle = NULL;
    if (!node || !node->Devnode) return STATUS_INVALID_DEVICE_REQUEST;
    if (type & PLUGPLAY_REGKEY_DRIVER) {
        if (softwareKey(node, key, sizeof(key)) != WK_ERROR_SUCCESS) {
            plog("%s: IoOpenDeviceRegistryKey(driver) has no software key", node->DeviceId);
            return STATUS_INVALID_DEVICE_REQUEST;
        }
    } else {
        WK_CONFIGRET result;
#ifdef WK_CM_TRACE
        plog("%s: Get_DevNode_Key hardware enter", node->DeviceId);
#endif
        result = WkTree->GetDevNodeKey(node->Devnode, NULL, key, sizeof(key), WK_CM_REGISTRY_HARDWARE);
#ifdef WK_CM_TRACE
        plog("%s: Get_DevNode_Key hardware leave %lx", node->DeviceId, result);
#endif
        if (result != WK_CR_SUCCESS) return STATUS_INVALID_DEVICE_REQUEST;
    }
    key[sizeof(key) - 1] = 0;
    return WkRegOpenAnsi((type & PLUGPLAY_REGKEY_CURRENT_HWPROFILE) ? WK_HKEY_CURRENT_CONFIG : WK_HKEY_LOCAL_MACHINE,
        key, TRUE, handle);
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

static NTSTATUS NTAPI ioRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *guid, PUNICODE_STRING reference,
    PUNICODE_STRING link)
{
    WK_INTERFACE *entry, **tail;
    WK_NODE *node = nodeOfPdo(pdo);
    char text[96], number[8], guidText[40], *referenceText, *full;
    ULONG n;
    if (!guid || !link) return STATUS_INVALID_PARAMETER;
    if (!node) return STATUS_INVALID_DEVICE_REQUEST;
    link->Buffer = NULL;
    link->Length = link->MaximumLength = 0;
    n = reference && reference->Buffer ? reference->Length / sizeof(WCHAR) : 0;
    /* MAX_PATH characters, the 98 SE DDK's limit; in ASCII (D11). */
    if (n > 260) return STATUS_INVALID_PARAMETER;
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
        return STATUS_SUCCESS;
    }
    entry = WkPoolAllocate(sizeof(*entry));
    if (!entry) {
        WkPoolFree(referenceText);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    n = ++interfaceCount;
    entry->AudioInstance = n;
    number[0] = (char)('0' + n / 100 % 10);
    number[1] = (char)('0' + n / 10 % 10);
    number[2] = (char)('0' + n % 10);
    number[3] = 0;
    hexGuid(guidText, guid);
    text[0] = 0;
    append(text, sizeof(text), "\\??\\WDMIF#");
    append(text, sizeof(text), guidText);
    append(text, sizeof(text), "#");
    append(text, sizeof(text), number);
    /* The reference string is a path component of the link's. */
    n = length(text) + 1 + length(referenceText) + 1;
    full = WkPoolAllocate(n);
    if (full) {
        append(full, n, text);
        if (referenceText[0]) {
            append(full, n, "\\");
            append(full, n, referenceText);
        }
        entry->Link.Buffer = widen(full);
        entry->Link.Length = (USHORT)(length(full) * sizeof(WCHAR));
        entry->Link.MaximumLength = (USHORT)(entry->Link.Length + sizeof(WCHAR));
        WkPoolFree(full);
    }
    text[0] = 0;
    append(text, sizeof(text), "\\Device\\WinWdmIf");
    append(text, sizeof(text), number);
    entry->Device.Buffer = widen(text);
    entry->Device.Length = (USHORT)(length(text) * sizeof(WCHAR));
    entry->Device.MaximumLength = (USHORT)(entry->Device.Length + sizeof(WCHAR));
    link->Buffer = entry->Link.Buffer ? copyWide(entry->Link.Buffer, entry->Link.Length / 2 + 1) : NULL;
    if (!entry->Link.Buffer || !entry->Device.Buffer || !link->Buffer) {
        WkPoolFree(entry->Link.Buffer);
        WkPoolFree(entry->Device.Buffer);
        WkPoolFree(link->Buffer);
        WkPoolFree(referenceText);
        WkPoolFree(entry);
        link->Buffer = NULL;
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    link->Length = entry->Link.Length;
    link->MaximumLength = entry->Link.MaximumLength;
    entry->Pdo = node->Pdo;
    entry->Class = *guid;
    entry->Reference = referenceText;
    copy(entry->DeviceId, node->DeviceId, sizeof(entry->DeviceId));
    for (tail = &interfaces; *tail; tail = &(*tail)->Next) ;
    *tail = entry;                     /* in the order of their registration */
    plog("%s: interface %s registered", node->DeviceId, guidText);
    return STATUS_SUCCESS;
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

/* The key is named by what the interface is, not by its link, whose number
 * changes between boots, under Control\DeviceClasses\{class}, where Windows
 * 98 keeps its own: ##WDMIF#device#id#reference\Device Parameters. */
static NTSTATUS openInterfaceKey(WK_INTERFACE *entry, BOOLEAN create, PHANDLE key)
{
    char guidText[40], *path;
    ULONG bytes, start, i;
    NTSTATUS status;
    if (!key) return STATUS_INVALID_PARAMETER;
    *key = NULL;
    if (!entry || !entry->DeviceId[0]) return STATUS_OBJECT_NAME_NOT_FOUND;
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
    status = WkRegOpenAnsi(WK_HKEY_LOCAL_MACHINE, path, create, key);
    WkPoolFree(path);
    return status;
}

/* ------------------------------------------------------------------ */
/* Notification                                                        */
/* ------------------------------------------------------------------ */

static NTSTATUS NTAPI ioOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key)
{
    (void)access;
    return openInterfaceKey(interfaceOf(link), TRUE, key);
}

static NTSTATUS NTAPI ioRegisterPlugPlayNotification(ULONG category, ULONG flags, PVOID data,
    PDRIVER_OBJECT driver, PVOID routine, PVOID context, PVOID *result)
{
    WK_NOTIFY_CALL call = (WK_NOTIFY_CALL)routine;
    NTSTATUS status;
    switch (category) {
    case WK_NOTIFY_PROFILE:
        /* Windows 95's profile changes do not reach stage 2. */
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

static NTSTATUS NTAPI ioSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    WK_INTERFACE *entry = interfaceOf(link);
    if (!entry || !entry->Pdo) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (enable && !entry->Enabled) {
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
    } else if (!enable && entry->Enabled)
        disable(entry);
    return STATUS_SUCCESS;
}

static VOID NTAPI ioInvalidateDeviceState(PDEVICE_OBJECT pdo) { (void)pdo; }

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

/* The list is append-only. Category aliases of a live filter have the same
 * PDO and reference. Keep the first enabled entry's identity and generation. */
PDEVICE_OBJECT WkPnpAudioFilter(ULONG after, WK_AUDIO_PIN *pin, UNICODE_STRING *reference)
{
    WK_INTERFACE *entry, *alias;
    WK_NODE *node;
    PDEVICE_OBJECT pdo;
    ULONG i, n;
    for (entry = interfaces; entry; entry = entry->Next) {
        HANDLE key;
        BOOLEAN friendly = FALSE;
        if (entry->AudioInstance <= after || !entry->Enabled || !entry->Pdo) continue;
        node = nodeOfPdo(entry->Pdo);
        if (!node || node->State != NODE_STARTED || node->RemoveOwed || node->AudioRemoving) continue;
        for (alias = interfaces; alias != entry; alias = alias->Next)
            if (alias->Enabled && alias->Pdo == entry->Pdo && same(alias->Reference, entry->Reference)) break;
        if (alias != entry) continue;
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
        if (NT_SUCCESS(openInterfaceKey(entry, FALSE, &key))) {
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
#define WK_CM_REMOVE_UI_NOT_OK 1UL     /* CM_QUERY_REMOVE_UI_NOT_OK, CM_REMOVE_UI_NOT_OK (CONFIGMG.H) */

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

static WK_CONFIGRET runNativePnp(VOID)
{
    WK_NODE *node = nativePnp.Node;
    WK_DEVNODE devnode = nativePnp.Devnode;
    char id[sizeof(node->DeviceId)];
    WK_CONFIGRET result;
    if (!devnode || node->Devnode != devnode ||
        node->State != (nativePnp.Reenumerate ? NODE_STARTED : NODE_REMOVED))
        return WK_CR_INVALID_DEVNODE;
    if (!nativePnp.Reenumerate && nodeOfDevnode(devnode)) return WK_CR_INVALID_DEVNODE;
    result = WkTree->GetDeviceID(devnode, id, sizeof(id), 0);
    if (result != WK_CR_SUCCESS) return result;
    id[sizeof(id) - 1] = 0;
    if (!same(id, node->DeviceId)) return WK_CR_INVALID_DEVNODE;
    if (nativePnp.Reenumerate) {
        if (!node->Enumerator || nativeDescendantOwed(node)) return WK_CR_FAILURE;
        if (node->NativeEnumPublicationOnly && !childPublicationPending(node)) return WK_CR_SUCCESS;
        return reenumerateNode(node);
    }
    return WkTree->RemoveSubTree(devnode, WK_CM_REMOVE_UI_NOT_OK);
}

VOID __cdecl WkPnpAppyRemove(unsigned long refData)
{
#ifdef WK_CM_TRACE
    plog("appy callback enter ref %lx", refData);
#endif
    if (refData == GATE_APPY_REF) {
        WK_GATE_REMOVAL *r = gateAppy;
        r->Result = WkSchedInPass() ? WK_CR_REMOVE_VETOED : removeSubtree(r->Node, r->Devnode);
        r->Done = 1;
        WkPlatSemaphoreSignal(r->Semaphore);
    } else if (refData == NATIVE_APPY_REF && nativePnp.State == NATIVE_QUEUED) {
        WK_CONFIGRET result = WK_CR_FAILURE;
        if (!shutdownBegun && !WkSchedInPass() && !servingAny && !telling) {
            nativePnp.State = NATIVE_RUNNING;
            result = runNativePnp();
        }
        finishNativePnp(result);
    }
#ifdef WK_CM_TRACE
    plog("appy callback leave ref %lx", refData);
#endif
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
    if (gateRemoving || nativePnp.State == NATIVE_QUEUED || nativePnp.State == NATIVE_RUNNING) {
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
            plog("%s: removed with no handler of its own%s", deviceId, node->RemoveOwed ? ", still owed" : "");
        }
    }
    gateRemoving = FALSE;
    WvKeSetEvent(&requestEvent, 0, FALSE);
    plog("%s: removal asked through the gateway, CONFIGRET %lu", deviceId, result);
    *configRet = result;
    return STATUS_SUCCESS;
}

const WK_EXPORT WkPnpExports[] = {
    { "IoGetDeviceProperty", (PVOID)ioGetDeviceProperty },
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
