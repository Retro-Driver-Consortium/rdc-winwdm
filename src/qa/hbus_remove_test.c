/* Exercise the hosted bus's final REMOVE over a simulated PDO and stack.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/htree.h"
#include "../host/hunload.h"
#include "../host/hrundown.h"
#include "../kernel/wkcc.h"

#define TRUE 1
#define VOID void
#define NTAPI
#define KernelMode 0
#define DO_BUFFERED_IO 4
#define DO_DIRECT_IO 16
#define WH_DEFERRED_MAX 4
#define IRP_MN_QUERY_PNP_DEVICE_STATE 0x14
#define IRP_MN_QUERY_REMOVE_DEVICE 1
#define IRP_MN_CANCEL_REMOVE_DEVICE 3
#define PNP_DEVICE_DISABLED 1
#define PNP_DEVICE_DONT_DISPLAY_IN_UI 2
#define PNP_DEVICE_FAILED 4
#define PNP_DEVICE_REMOVED 8
#define PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED 16
#define PNP_DEVICE_NOT_DISABLEABLE 32
#define FALSE 0
/* This fixture injects return statuses and runs both cleanup blocks. */
#define __try if (1)
#define __finally if (1)
#define STATUS_SUCCESS 0
#define STATUS_DEVICE_BUSY (-1)
#define STATUS_INVALID_DEVICE_STATE (-2)
#define STATUS_DEVICE_NOT_READY (-3)
#define STATUS_NO_SUCH_DEVICE (-4)
#define NT_SUCCESS(s) ((s) >= 0)
#define WK_HOST_INV_UNKNOWN 0xffffffffu
#define WK_TARGET_COMPLETE 1
#define WK_TARGET_QUERY_REMOVE 2
#define WK_TARGET_CANCELLED 3
#define IRP_MN_SURPRISE_REMOVAL 0x17
#define DO_DEVICE_INITIALIZING 0x80
#define WH_MAX_FILTERS 4
#define WH_NODE_STARTED 1
#define WH_NODE_STOPPED 2
#define WH_NODE_SURPRISE 3
#define WH_NODE_REMOVED 4
#define WH_NODE_FAILED 5
#define WH_WAIT_SUBTREE 1
#define WH_WAIT_BELOW 2
#define CONTAINING_RECORD(p, type, member) ((type *)((char *)(p) - offsetof(type, member)))
#define CHECK(expr) do { if (!(expr)) { printf("line %d: %s\n", __LINE__, #expr); fflush(stdout); exit(1); } } while (0)

typedef unsigned char BOOLEAN, UCHAR;
typedef unsigned int ULONG, KIRQL;
typedef int NTSTATUS, LONG;
typedef size_t ULONG_PTR;
typedef void *PVOID;
typedef unsigned short USHORT, WCHAR;
typedef uint64_t ULONGLONG;
#include "../include/wk_diag_table.h"
typedef struct WH_DRIVER {
    struct WH_DRIVER *Object;
    WH_UNLOAD Unload;
    WH_UNLOAD_RUNDOWN Rundown;
    int Ready, ReloadRequested, FailAdd, InboundAttachment;
} WH_DRIVER;
typedef struct { BOOLEAN DeletePending; } DQ_START;
typedef struct DEVICE {
    struct DEVICE *AttachedDevice;
    WH_DRIVER *DriverObject;
    ULONG Flags, ReferenceCount, AlignmentRequirement;
    long Refs;
    int Deleted, FailRemove, Dropped, NoRecord;
    DQ_START Start;
    PVOID DeviceExtension;
    unsigned DetectionClaimsReleased;
} DEVICE, *PDEVICE_OBJECT;
typedef struct { struct { int Published; } Pub; int Usb, Tag; BOOLEAN DeletePending; } WH_PDO;
#define WH_TAG_PDO 1
static WH_DRIVER *WhBusDriver;
typedef struct WH_NODE {
    struct WH_NODE *Parent, *Child, *Sibling, *NextAll;
    PDEVICE_OBJECT Pdo, FunctionDevice;
    WH_PDO *HostPdo;
    WH_DRIVER *Function, *Lower[WH_MAX_FILTERS], *Upper[WH_MAX_FILTERS];
    WH_UNLOAD_DEVICE Membership[2 * WH_MAX_FILTERS + 1];
    ULONG Number, State, LowerCount, UpperCount;
    LONG Refs;
    UCHAR Wait, AfterState;
    BOOLEAN TargetLive, ReloadWait, RemoveComplete, Forgotten, StatePending;
    ULONG PnpState;
    WCHAR DeviceId[1], Name[1];
} WH_NODE;
typedef struct WH_NAME {
    struct WH_NAME *Next;
    ULONG StorageNode;
    PDEVICE_OBJECT Device;
} WH_NAME;

static WH_NAME *names;
static WH_NODE *allNodes;
static int treeLock, WhGlobalLock, storageUnits, storageChanges, surpriseWaiting;
static int notices, requests, queries, queued, queryFails, stateFlags;
static int removeQueries, removeCancels, vetoRemove;
static int nativeAttachCalls, nativeDetachCalls, deleteDuringDetach, treeSections, attachDuringDelete;
static int nativeDetachActive;
static pthread_mutex_t walkGate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t walkChange = PTHREAD_COND_INITIALIZER;
static pthread_t walker;
static PDEVICE_OBJECT walkTarget;
static int walkCaptured, walkResume;
static void *deferred[WH_DEFERRED_MAX];
static DEVICE attachment, *order[16];
static PDEVICE_OBJECT failReference;
static void WhIoInvalidateDeviceState(PDEVICE_OBJECT device);
static int invalidateInQuery;

static void KeAcquireSpinLock(int *lock, KIRQL *old)
{
    if (lock == &treeLock && walkCaptured && !walkResume) {
        pthread_mutex_lock(&walkGate);
        walkResume = TRUE;
        pthread_cond_signal(&walkChange);
        pthread_mutex_unlock(&walkGate);
        CHECK(!pthread_join(walker, NULL));
    }
    CHECK(!*lock);
    *lock = TRUE;
    *old = 0;
    if (lock == &treeLock) ++treeSections;
}
static void KeReleaseSpinLock(int *lock, KIRQL old)
{
    CHECK(*lock && !old);
    *lock = FALSE;
}
static void WhLog(const char *fmt, ...) { (void)fmt; }
static NTSTATUS WkNotifyTarget(PVOID target, int event)
{
    CHECK(target);
    if (event == WK_TARGET_COMPLETE) ++notices;
    else CHECK(event == WK_TARGET_QUERY_REMOVE || event == WK_TARGET_CANCELLED);
    return STATUS_SUCCESS;
}
/* The caller of WhNodeRemove holds the PnP lock. */
static WH_NODE *nodeByNumber(ULONG number)
{ return allNodes && number == allNodes->Number ? allNodes : NULL; }
static void WhRequestUnload(void) {}
static void WhQueueReload(void) {}
static void armSurprise(void) {}
static void WhZero(void *p, size_t bytes) { memset(p, 0, bytes); }
static WH_DRIVER *WhDriverFromObject(WH_DRIVER *driver) { return driver; }
static int WhInventoryRemoveNodeUnits(int units, ULONG node) { (void)units; (void)node; return 0; }
static void countStack(WH_NODE *n, LONG delta) { (void)n; (void)delta; }

static NTSTATUS addOne(WH_NODE *n, WH_DRIVER *d, ULONG slot, const char *role)
{
    (void)role;
    CHECK(WhUnloadAddBegin(&d->Unload, &n->Membership[slot]));
    CHECK(WhUnloadAddEnd(&d->Unload, &n->Membership[slot], !d->FailAdd));
    if (d->FailAdd) return STATUS_INVALID_DEVICE_STATE;
    CHECK(!n->Pdo->AttachedDevice);
    attachment.DriverObject = d;
    n->Pdo->AttachedDevice = &attachment;
    return STATUS_SUCCESS;
}

static NTSTATUS WhSendRemove(PDEVICE_OBJECT pdo, BOOLEAN *completed, BOOLEAN *pending)
{
    CHECK(!pdo->Deleted);
    CHECK(requests < (int)(sizeof(order) / sizeof(order[0])));
    order[requests++] = pdo;
    *pending = FALSE;
    *completed = !pdo->FailRemove;
    if (pdo->FailRemove) return STATUS_DEVICE_NOT_READY;
    pdo->AttachedDevice = NULL;
    pdo->Deleted = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS WhSendPnp(PDEVICE_OBJECT pdo, UCHAR minor, PVOID a, PVOID b, ULONG_PTR *info)
{
    CHECK(!pdo->Deleted);
    (void)a; (void)b;
    if (minor == IRP_MN_QUERY_PNP_DEVICE_STATE) {
        CHECK(info);
        ++queries;
        if (invalidateInQuery) {
            invalidateInQuery = FALSE;
            WhIoInvalidateDeviceState(pdo);
        }
        if (queryFails) return STATUS_DEVICE_NOT_READY;
        *info = stateFlags;
    } else if (minor == IRP_MN_QUERY_REMOVE_DEVICE) {
        ++removeQueries;
        if (vetoRemove) return STATUS_DEVICE_BUSY;
    } else if (minor == IRP_MN_CANCEL_REMOVE_DEVICE) {
        ++removeCancels;
    } else CHECK(minor == IRP_MN_SURPRISE_REMOVAL);
    return STATUS_SUCCESS;
}

static PVOID WhFindPortCls(PDEVICE_OBJECT device) { (void)device; return NULL; }
static void WhPortClsSurprise(PVOID adapter, const WCHAR *name) { (void)adapter; (void)name; }

static const WCHAR *disabled[8];
static int disables;
static void WhDisableDeviceInterfaces(const WCHAR *name)
{
    CHECK(disables < 8);
    disabled[disables++] = name;
}
static int wasDisabled(const WH_NODE *n)
{
    int i;
    for (i = 0; i < disables; ++i) if (disabled[i] == n->Name) return 1;
    return 0;
}
static void nodeDelete(WH_NODE *n)
{
    CHECK(!n->Child && !n->Forgotten);
    if (n->Parent) {
        CHECK(n->Parent->Child == n);
        n->Parent->Child = n->Sibling;
    }
    n->Forgotten = TRUE;
}
static void ObDereferenceObject(PDEVICE_OBJECT pdo)
{
    if (pdo->Refs) --pdo->Refs;
    else { CHECK(!pdo->Dropped); ++pdo->Dropped; }
}
static NTSTATUS ObReferenceObjectByPointer(PDEVICE_OBJECT device, int access, void *type, int mode)
{
    (void)access; (void)type; (void)mode;
    if (device == failReference) return STATUS_DEVICE_NOT_READY;
    ++device->Refs;
    return STATUS_SUCCESS;
}
PDEVICE_OBJECT NTAPI WhIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);

/* hbus.c's deleteHostedObject and hload.c's WhNdisLookup run as they are
 * (record 0030, section 3.4f): the kernel's deletion (D), the NDIS host's
 * question before it (A) and report after it (R), its loading (L), its
 * DllInitialize (I) and its handshake (H), logged in order. */
typedef PVOID (NTAPI *WH_DEVICE_DELETING)(PDEVICE_OBJECT device);
typedef VOID (NTAPI *WH_DEVICE_DELETED)(PVOID token);
static WH_DEVICE_DELETING WhNdisDeviceDeleting;
static WH_DEVICE_DELETED WhNdisDeviceDeleted;
static char deletionLog[16];
static unsigned deletionSteps;
static PDEVICE_OBJECT askedFor;

static void logStep(char step)
{
    CHECK(deletionSteps + 1 < sizeof(deletionLog));
    deletionLog[deletionSteps++] = step;
    deletionLog[deletionSteps] = 0;
}
static void logReset(void)
{
    deletionSteps = 0;
    deletionLog[0] = 0;
    askedFor = NULL;
}
static void WhReleaseDetectionClaims(WH_DRIVER *driver, PDEVICE_OBJECT device)
{
    CHECK(driver && driver == device->DriverObject && !device->Deleted);
    ++device->DetectionClaimsReleased;
}
static void IoDeleteDevice(PDEVICE_OBJECT device)
{
    CHECK(!nativeDetachActive);
    CHECK(!device->Deleted && device->Refs == 1 && !treeLock);
    if (attachDuringDelete) CHECK(!WhIoAttachDeviceToDeviceStack(&attachment, device));
    ++device->Deleted;
    logStep('D');
}
static PVOID NTAPI askDeleting(PDEVICE_OBJECT device)
{
    CHECK(!device->Deleted && !treeLock);
    logStep('A');
    askedFor = device;
    return device;
}
static VOID NTAPI ndisDeleted(PVOID token)
{
    CHECK(!treeLock);
    if (!token) {
        logStep('H');
        return;
    }
    CHECK(token == askedFor && askedFor->Deleted);
    logStep('R');
}

typedef struct { int Unused; } WH_MODULE;
typedef struct { const wchar_t *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef NTSTATUS (NTAPI *DLLINIT)(PUNICODE_STRING);
static WH_MODULE ndisModule;
static unsigned diagBinds;
static int WhInterlockedSupported(void) { return 1; }
static void RtlInitUnicodeString(UNICODE_STRING *u, const wchar_t *s) { u->Buffer = s; }
static NTSTATUS WhLoadImage(UNICODE_STRING *u, const char *name, WH_MODULE **out)
{
    CHECK(u->Buffer && !strcmp(name, "wkndis.sys"));
    logStep('L');
    *out = &ndisModule;
    return STATUS_SUCCESS;
}
static WH_MODULE *WhFindModule(const char *name) { CHECK(!strcmp(name, "wkndis.sys")); return &ndisModule; }
static NTSTATUS NTAPI ndisInitialize(PUNICODE_STRING path) { (void)path; logStep('I'); return STATUS_SUCCESS; }
static NTSTATUS callDllInit(DLLINIT init) { return init(NULL); }
static VOID NTAPI WhNdisDiagPublish(ULONG operation, WK_DIAG_TICKET *ticket,
                                  const WK_DIAG_ROW *row, ULONG refreshTick)
{
    (void)operation;
    (void)ticket;
    (void)row;
    (void)refreshTick;
}
static void NTAPI ndisBindDiag(WK_DIAG_PUBLISH publish)
{
    CHECK(publish == WhNdisDiagPublish);
    ++diagBinds;
}
static void NTAPI ndisTestExport(void) {}
static PVOID WhModuleExport(WH_MODULE *module, const char *name, unsigned ordinal, BOOLEAN byOrdinal)
{
    CHECK(module == &ndisModule && !ordinal && !byOrdinal);
    if (!strcmp(name, "DllInitialize")) return (PVOID)ndisInitialize;
    if (!strcmp(name, "WkNdisBindDiag")) return (PVOID)ndisBindDiag;
    if (!strcmp(name, "WkNdisDeviceDeleted")) return (PVOID)ndisDeleted;
    if (!strcmp(name, "WkNdisDeviceDeleting")) return (PVOID)askDeleting;
    if (!strcmp(name, "NdisMRegisterMiniport") || !strcmp(name, "NdisMSendComplete"))
        return (PVOID)ndisTestExport;
    CHECK(0 && "unexpected NDIS export");
    return NULL;
}
static void forgetName(PDEVICE_OBJECT device) { (void)device; }
static DQ_START *dqExtra(PDEVICE_OBJECT device)
{
    CHECK(treeLock);
    return device->NoRecord ? NULL : &device->Start;
}
static void retirePort(WH_NAME *name) { (void)name; }
static void queueWorker(void) { ++queued; }
static int WhPdoIsUsb(WH_PDO *pdo) { return pdo->Usb; }

VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device);
static NTSTATUS nativeAttach(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    ++nativeAttachCalls;
    CHECK(!target->AttachedDevice);
    target->AttachedDevice = source;
    return STATUS_SUCCESS;
}
static void *walkAttachment(void *context)
{
    PDEVICE_OBJECT lower = context, walkedUpper;
    KIRQL old;
    pthread_mutex_lock(&walkGate);
    KeAcquireSpinLock(&treeLock, &old);
    walkedUpper = lower->AttachedDevice;
    CHECK(walkedUpper && walkedUpper->Refs == 1 && lower->Refs == 1);
    walkCaptured = TRUE;
    pthread_cond_signal(&walkChange);
    while (!walkResume) pthread_cond_wait(&walkChange, &walkGate);
    CHECK(!lower->AttachedDevice && walkedUpper && walkedUpper->Refs == 1 && lower->Refs == 1);
    KeReleaseSpinLock(&treeLock, old);
    pthread_mutex_unlock(&walkGate);
    return NULL;
}

static void IoDetachDevice(PDEVICE_OBJECT target)
{
    ++nativeDetachCalls;
    CHECK(!treeLock && target->Refs == 1 && target->AttachedDevice && target->AttachedDevice->Refs == 1);
    if (target == walkTarget) {
        pthread_mutex_lock(&walkGate);
        CHECK(!pthread_create(&walker, NULL, walkAttachment, target));
        while (!walkCaptured) pthread_cond_wait(&walkChange, &walkGate);
        pthread_mutex_unlock(&walkGate);
    }
    target->AttachedDevice = NULL;
    if (deleteDuringDetach) {
        nativeDetachActive = TRUE;
        WhIoDeleteDevice(target);
        nativeDetachActive = FALSE;
        CHECK(!target->Deleted && target->Refs == 1);
    }
}
typedef void (*SYSTEM_ROUTINE)(void);
static SYSTEM_ROUTINE WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "IoAttachDeviceByPointer")) return (SYSTEM_ROUTINE)nativeAttach;
    return NULL;
}

#include "hbus_remove_under_test.h"

static void init(WH_NODE *n, DEVICE *pdo, ULONG state)
{
    memset(n, 0, sizeof(*n));
    memset(pdo, 0, sizeof(*pdo));
    n->Pdo = pdo;
    n->State = state;
    requests = notices = 0;
    disables = 0;
}

int main(void)
{
    WH_NODE n, child;
    DEVICE pdo, childPdo, stale = {0};
    WH_DRIVER lower = {0}, function = {0}, bus = {0};

    /* A walker retains the old link through native detach and the barrier. */
    init(&n, &pdo, WH_NODE_STARTED);
    init(&child, &childPdo, WH_NODE_STARTED);
    CHECK(WhIoAttachDeviceToDeviceStack(&childPdo, &pdo) == &pdo);
    if (pdo.AttachedDevice) {
        walkTarget = &pdo;
        WhIoDetachDevice(&pdo);
        walkTarget = NULL;
    }
    CHECK(walkCaptured && walkResume && !pdo.Refs && !childPdo.Refs && !pdo.AttachedDevice);

    nativeAttachCalls = nativeDetachCalls = 0;

    init(&n, &pdo, WH_NODE_FAILED);
    n.TargetLive = TRUE;
    removeOne(&n);                     /* failed START cleanup */
    depart(&n);
    CHECK(requests == 1 && notices == 1 && n.Forgotten && pdo.Dropped == 1);

    init(&n, &pdo, WH_NODE_FAILED);
    lower.Object = &lower;
    function.Object = &function;
    lower.Ready = function.Ready = TRUE;
    function.FailAdd = TRUE;
    n.Lower[0] = &lower;
    n.LowerCount = 1;
    n.Function = &function;
    CHECK(!NT_SUCCESS(buildStack(&n)));
    CHECK(requests == 1 && !lower.Unload.Devices && pdo.Deleted);
    pdo.AttachedDevice = &stale;
    allNodes = &n;
    CHECK(!hasStack(&n) && !WhNodeFromDevice(&stale));
    allNodes = NULL;
    pdo.AttachedDevice = NULL;
    n.LowerCount = 0;
    CHECK(!NT_SUCCESS(buildStack(&n))); /* retry leaves no new attachments */
    depart(&n);
    CHECK(requests == 1 && n.Forgotten && pdo.Dropped == 1);

    init(&n, &pdo, WH_NODE_FAILED);
    removeOne(&n);
    pdo.Deleted = FALSE;               /* retained PDO, available for restart */
    n.Function = &function;
    CHECK(!NT_SUCCESS(buildStack(&n))); /* restart AddDevice leaves no stack */
    function.FailAdd = FALSE;
    CHECK(NT_SUCCESS(buildStack(&n)));
    pdo.FailRemove = TRUE;
    n.State = WH_NODE_REMOVED;
    CHECK(!NT_SUCCESS(removeOne(&n)));
    CHECK(requests == 2 && function.Unload.Devices == 1 && !pdo.Deleted);
    pdo.FailRemove = FALSE;
    depart(&n);
    CHECK(requests == 3 && !function.Unload.Devices && n.Forgotten && pdo.Dropped == 1);

    init(&n, &pdo, WH_NODE_FAILED);
    pdo.FailRemove = TRUE;
    CHECK(!NT_SUCCESS(removeOne(&n)) && requests == 1 && !pdo.Deleted);
    pdo.FailRemove = FALSE;
    depart(&n);
    CHECK(requests == 2 && n.Forgotten && pdo.Dropped == 1);

    init(&n, &pdo, WH_NODE_STOPPED);
    init(&child, &childPdo, WH_NODE_STARTED);
    n.Child = &child;
    child.Parent = &n;
    childPdo.ReferenceCount = 1;
    removeBelow(&n);
    CHECK(n.State == WH_NODE_FAILED && n.Wait == WH_WAIT_BELOW && requests == 0);
    /* The surprise-removed child's interfaces go before its handles close. */
    CHECK(disables == 1 && wasDisabled(&child) && !wasDisabled(&n));
    childPdo.ReferenceCount = 0;
    finishBelow(&n);
    CHECK(requests == 2 && order[0] == &childPdo && order[1] == &pdo);
    CHECK(!surpriseWaiting && n.State == WH_NODE_FAILED && !n.Forgotten && child.Forgotten);
    /* The node stays in the tree, its interfaces disabled all the same. */
    CHECK(wasDisabled(&n));
    depart(&n);
    CHECK(requests == 2 && n.Forgotten && pdo.Dropped == 1 && childPdo.Dropped == 1);

    init(&n, &pdo, WH_NODE_STOPPED);
    allNodes = &n;
    WhIoInvalidateDeviceState(&pdo);
    WhIoInvalidateDeviceState(&pdo);
    CHECK(n.StatePending && queries == 0 && queued == 2);
    CHECK(!stateQueryReady(&n));
    runDeviceStateQueries();
    CHECK(n.StatePending && !queries);
    n.State = WH_NODE_STARTED;
    n.Wait = WH_WAIT_BELOW;
    runDeviceStateQueries();
    CHECK(n.StatePending && !queries);
    n.Wait = 0;
    CHECK(stateQueryReady(&n));
    stateFlags = PNP_DEVICE_DONT_DISPLAY_IN_UI;
    invalidateInQuery = TRUE;
    runDeviceStateQueries();
    CHECK(n.StatePending && queries == 1 && queued == 3);
    runDeviceStateQueries();
    CHECK(!n.StatePending && queries == 2 && n.PnpState == PNP_DEVICE_DONT_DISPLAY_IN_UI);
    queryFails = TRUE;
    WhIoInvalidateDeviceState(&pdo);
    runDeviceStateQueries();
    CHECK(queries == 3 && n.PnpState == PNP_DEVICE_DONT_DISPLAY_IN_UI);
    queryFails = FALSE;
    stateFlags = PNP_DEVICE_FAILED;
    pdo.ReferenceCount = 1;
    WhIoInvalidateDeviceState(&pdo);
    runDeviceStateQueries();
    CHECK(queries == 4 && n.State == WH_NODE_SURPRISE && n.Wait == WH_WAIT_BELOW && !pdo.Deleted);
    pdo.ReferenceCount = 0;
    finishBelow(&n);
    CHECK(pdo.Deleted && n.State == WH_NODE_FAILED && !surpriseWaiting);
    WhIoInvalidateDeviceState(&pdo);
    CHECK(!n.StatePending);
    init(&n, &pdo, WH_NODE_STARTED);
    n.PnpState = PNP_DEVICE_NOT_DISABLEABLE;
    vetoRemove = TRUE;
    CHECK(WhNodeRemove(n.Number) == STATUS_DEVICE_BUSY);
    CHECK(removeQueries == 1 && removeCancels == 1 && !pdo.Deleted);
    vetoRemove = FALSE;
    CHECK(WhNodeRemove(n.Number) == STATUS_SUCCESS);
    CHECK(pdo.Deleted && removeQueries == 2 && removeCancels == 1);
    allNodes = NULL;

    init(&n, &pdo, WH_NODE_STARTED);
    init(&child, &childPdo, WH_NODE_STARTED);
    CHECK(WhIoAttachDeviceToDeviceStack(&childPdo, &pdo) == &pdo);
    CHECK(nativeAttachCalls == 1 && pdo.AttachedDevice == &childPdo);
    failReference = &childPdo;
    WhIoDetachDevice(&pdo);
    CHECK(!nativeDetachCalls && pdo.AttachedDevice == &childPdo && !pdo.Refs && !childPdo.Refs);
    failReference = &pdo;
    WhIoDetachDevice(&pdo);
    CHECK(!nativeDetachCalls && pdo.AttachedDevice == &childPdo && !pdo.Refs && !childPdo.Refs);
    failReference = NULL;
    deleteDuringDetach = TRUE;
    treeSections = 0;
    attachDuringDelete = TRUE;
    WhIoDetachDevice(&pdo);
    CHECK(treeSections >= 3 && nativeDetachCalls == 1 && pdo.Deleted && !pdo.Refs && !childPdo.Refs);
    init(&n, &pdo, WH_NODE_STARTED);
    WhIoAttachDeviceToDeviceStack(&childPdo, &pdo);
    WhIoDeleteDevice(&pdo);
    WhIoDeleteDevice(&pdo);
    CHECK(!pdo.Deleted);
    deleteDuringDetach = FALSE;
    WhIoDetachDevice(&pdo);
    CHECK(nativeDetachCalls == 2 && pdo.Deleted && !pdo.Refs && !childPdo.Refs && !deferred[0]);

    init(&n, &pdo, WH_NODE_STARTED);
    failReference = &pdo;
    WhIoDeleteDevice(&pdo);
    CHECK(!pdo.Deleted && !pdo.Refs && !detaching);
    failReference = NULL;
    WhIoDeleteDevice(&pdo);
    CHECK(pdo.Deleted && !pdo.Refs && !detaching && nativeAttachCalls == 2);

    {
        /* A full table: the held deletion is kept in the device's own
         * record and carried out at the last detach, not lost. */
        unsigned slot;
        WH_PDO hostPdo = {{0}, 0, WH_TAG_PDO, FALSE};
        for (slot = 0; slot < WH_DEFERRED_MAX; ++slot) deferred[slot] = &stale;
        init(&n, &pdo, WH_NODE_STARTED);
        init(&child, &childPdo, WH_NODE_STARTED);
        CHECK(WhIoAttachDeviceToDeviceStack(&childPdo, &pdo) == &pdo);
        WhIoDeleteDevice(&pdo);
        CHECK(!pdo.Deleted && pdo.Start.DeletePending && !pdo.Refs);
        WhIoDetachDevice(&pdo);
        CHECK(pdo.Deleted && !pdo.Start.DeletePending && !pdo.Refs && !childPdo.Refs && !detaching);
        init(&n, &pdo, WH_NODE_STARTED);
        init(&child, &childPdo, WH_NODE_STARTED);
        pdo.NoRecord = TRUE;
        pdo.DeviceExtension = &hostPdo;
        WhBusDriver = pdo.DriverObject = &bus;
        CHECK(WhIoAttachDeviceToDeviceStack(&childPdo, &pdo) == &pdo);
        WhIoDeleteDevice(&pdo);
        CHECK(!pdo.Deleted && hostPdo.DeletePending && !pdo.Start.DeletePending);
        WhIoDetachDevice(&pdo);
        CHECK(pdo.Deleted && !hostPdo.DeletePending && !pdo.Refs && !childPdo.Refs);
        /* No other device's slot was taken for it. */
        for (slot = 0; slot < WH_DEFERRED_MAX; ++slot) CHECK(deferred[slot] == &stale);
        for (slot = 0; slot < WH_DEFERRED_MAX; ++slot) deferred[slot] = NULL;
    }

    /* Until the NDIS host is loaded, a deletion is neither asked about nor
     * reported. */
    init(&n, &pdo, WH_NODE_STARTED);
    logReset();
    WhIoDeleteDevice(&pdo);
    CHECK(!strcmp(deletionLog, "D"));
    /* Loaded: DllInitialize, then the handshake, then the question and the
     * report taken; once only. */
    logReset();
    CHECK(WhNdisLookup("NdisMRegisterMiniport") == (PVOID)ndisTestExport);
    CHECK(!strcmp(deletionLog, "LIH"));
    CHECK(WhNdisDeviceDeleting == askDeleting && WhNdisDeviceDeleted == ndisDeleted);
    CHECK(WhNdisLookup("NdisMSendComplete") == (PVOID)ndisTestExport);
    CHECK(diagBinds == 1 && !strcmp(deletionLog, "LIH"));
    /* A direct deletion: asked before the kernel's deletion, reported after. */
    init(&n, &pdo, WH_NODE_STARTED);
    pdo.DriverObject = &function;
    logReset();
    WhIoDeleteDevice(&pdo);
    CHECK(!strcmp(deletionLog, "ADR") && askedFor == &pdo);
    CHECK(pdo.DetectionClaimsReleased == 1);
    /* A deletion held for a device above: nothing until the last detach,
     * then asked, deleted and reported, from the table or the device's own
     * record alike. */
    {
        unsigned slot, full;
        for (full = 0; full < 2; ++full) {
            for (slot = 0; slot < WH_DEFERRED_MAX; ++slot) deferred[slot] = full ? &stale : NULL;
            init(&n, &pdo, WH_NODE_STARTED);
            init(&child, &childPdo, WH_NODE_STARTED);
            CHECK(WhIoAttachDeviceToDeviceStack(&childPdo, &pdo) == &pdo);
            logReset();
            WhIoDeleteDevice(&pdo);
            CHECK(!deletionSteps && !pdo.Deleted);
            WhIoDetachDevice(&pdo);
            CHECK(!strcmp(deletionLog, "ADR") && askedFor == &pdo && pdo.Deleted);
            for (slot = 0; slot < WH_DEFERRED_MAX; ++slot) deferred[slot] = NULL;
        }
    }

    puts("hbus_remove_test: removal, device-state, native detach and deletion report scenarios passed");
    return 0;
}
