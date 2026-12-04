/* Exercise the hosted bus's final REMOVE over a simulated PDO and stack.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/htree.h"
#include "../host/hunload.h"

#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_DEVICE_BUSY (-1)
#define STATUS_INVALID_DEVICE_STATE (-2)
#define STATUS_DEVICE_NOT_READY (-3)
#define NT_SUCCESS(s) ((s) >= 0)
#define WK_HOST_INV_UNKNOWN 0xffffffffu
#define WK_TARGET_COMPLETE 1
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
typedef unsigned short WCHAR;
typedef struct WH_DRIVER {
    struct WH_DRIVER *Object;
    WH_UNLOAD Unload;
    WH_UNLOAD_RUNDOWN Rundown;
    int Ready, ReloadRequested, FailAdd;
} WH_DRIVER;
typedef struct DEVICE {
    struct DEVICE *AttachedDevice;
    WH_DRIVER *DriverObject;
    ULONG Flags, ReferenceCount;
    int Deleted, FailRemove, Dropped;
} DEVICE, *PDEVICE_OBJECT;
typedef struct WH_NODE {
    struct WH_NODE *Parent, *Child, *Sibling, *NextAll;
    PDEVICE_OBJECT Pdo, FunctionDevice;
    void *HostPdo;
    WH_DRIVER *Function, *Lower[WH_MAX_FILTERS], *Upper[WH_MAX_FILTERS];
    WH_UNLOAD_DEVICE Membership[2 * WH_MAX_FILTERS + 1];
    ULONG Number, State, LowerCount, UpperCount;
    LONG Refs;
    UCHAR Wait, AfterState;
    BOOLEAN TargetLive, ReloadWait, RemoveComplete, Forgotten;
    WCHAR DeviceId[1], Name[1];
} WH_NODE;
typedef struct WH_NAME {
    struct WH_NAME *Next;
    ULONG StorageNode;
} WH_NAME;

static WH_NAME *names;
static WH_NODE *allNodes;
static int treeLock, WhGlobalLock, storageUnits, storageChanges, surpriseWaiting;
static int notices, requests;
static DEVICE attachment, *order[16];

static void KeAcquireSpinLock(int *lock, KIRQL *old) { (void)lock; *old = 0; }
static void KeReleaseSpinLock(int *lock, KIRQL old) { (void)lock; (void)old; }
static void WhLog(const char *fmt, ...) { (void)fmt; }
static void WkNotifyTarget(PVOID target, int event) { CHECK(target && event == WK_TARGET_COMPLETE); ++notices; }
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
    CHECK(!pdo->Deleted && minor == IRP_MN_SURPRISE_REMOVAL);
    (void)a; (void)b; (void)info;
    return STATUS_SUCCESS;
}

static PVOID WhFindPortCls(PDEVICE_OBJECT device) { (void)device; return NULL; }
static void WhPortClsSurprise(PVOID adapter, const WCHAR *name) { (void)adapter; (void)name; }

static void nodeDelete(WH_NODE *n)
{
    CHECK(!n->Child && !n->Forgotten);
    if (n->Parent) {
        CHECK(n->Parent->Child == n);
        n->Parent->Child = n->Sibling;
    }
    n->Forgotten = TRUE;
}
static void ObDereferenceObject(PDEVICE_OBJECT pdo) { CHECK(!pdo->Dropped); ++pdo->Dropped; }

#include "hbus_remove_under_test.h"

static void init(WH_NODE *n, DEVICE *pdo, ULONG state)
{
    memset(n, 0, sizeof(*n));
    memset(pdo, 0, sizeof(*pdo));
    n->Pdo = pdo;
    n->State = state;
    requests = notices = 0;
}

int main(void)
{
    WH_NODE n, child;
    DEVICE pdo, childPdo, stale = {0};
    WH_DRIVER lower = {0}, function = {0};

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
    childPdo.ReferenceCount = 0;
    finishBelow(&n);
    CHECK(requests == 2 && order[0] == &childPdo && order[1] == &pdo);
    CHECK(!surpriseWaiting && n.State == WH_NODE_FAILED && !n.Forgotten && child.Forgotten);
    depart(&n);
    CHECK(requests == 2 && n.Forgotten && pdo.Dropped == 1 && childPdo.Dropped == 1);

    puts("hbus_remove_test: five scenarios passed");
    return 0;
}
