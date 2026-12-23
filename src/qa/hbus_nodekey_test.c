/* WDMHOST's answer to WK_IOCTL_HOST_NODE_KEY (design record 0188, section
 * 5.2): WhNodeCreate, inventoryWait and WhNodeKeyQuery of hbus.c, extracted
 * by hbus_nodekey_test.py, over a tree, a PnP lock, a spin lock, an IRQL and
 * a pool of the test's own. The request's input and output share one buffer,
 * as METHOD_BUFFERED has them.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRUE 1
#define FALSE 0
#define NonPagedPool 0
#define PASSIVE_LEVEL 0
#define DISPATCH_LEVEL 2
#define PowerDeviceD0 1
#define STATUS_SUCCESS 0
#define STATUS_TIMEOUT 0x102
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011)
/* Nothing here raises: the bodies run in order. */
#define __try if (1)
#define __finally if (1)

typedef unsigned char BOOLEAN, KIRQL;
typedef unsigned short WCHAR, *PWSTR;
typedef const unsigned short *PCWSTR;
typedef unsigned int ULONG;
typedef size_t ULONG_PTR;
typedef int NTSTATUS, KSPIN_LOCK;
typedef void *PVOID, *PDEVICE_OBJECT;
typedef struct { long long QuadPart; } LARGE_INTEGER;
typedef struct { WCHAR Service[64]; } WH_DRIVER;
typedef struct { ULONG UsbId; void *UsbFunction; WCHAR Name[48]; } WH_PDO;
typedef struct WH_NODE {
    struct WH_NODE *Parent, *Child, *Sibling, *NextAll;
    int Refs, Power;
    BOOLEAN Gone, AttachmentKey;
    ULONG Number, State;
    PDEVICE_OBJECT Pdo;
    WH_PDO *HostPdo;
    WH_DRIVER *Function;
    WCHAR Name[48], KeyPath[160], DeviceId[128], InstanceId[64];
} WH_NODE;
enum { WH_NODE_ADDED, WH_NODE_STARTED, WH_NODE_STOPPED, WH_NODE_SURPRISE, WH_NODE_REMOVED, WH_NODE_FAILED, WH_NODE_NODRIVER };

#include HNODEKEY

static int checks, failures;
static void check(int ok, const char *name, int line)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s (line %d)\n", name, line);
}
#define CHECK(ok, name) check((ok) != 0, name, __LINE__)

static WH_NODE *allNodes, *lastNode;
static ULONG nextNumber;
static KSPIN_LOCK treeLock;
static int treeHeld, treeTaken, pnpHeld, pnpTaken, pnpBusy, pnpMine, outside, blocks, failPool, order;
static int treeOrder, pnpOrder;
static KIRQL irql;

static KIRQL KeGetCurrentIrql(void) { return irql; }
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    CHECK(lock == &treeLock && !treeHeld, "treeLock taken once");
    ++treeHeld;
    ++treeTaken;
    treeOrder = ++order;
    *old = irql;
    irql = DISPATCH_LEVEL;
}
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    CHECK(lock == &treeLock && treeHeld, "treeLock released by its holder");
    --treeHeld;
    irql = old;
}
static BOOLEAN WhPnpHeldByMe(void) { return (BOOLEAN)pnpMine; }
static BOOLEAN WhHostOutside(void) { return (BOOLEAN)outside; }
static NTSTATUS pnpLockWait(LARGE_INTEGER *timeout)
{
    CHECK(timeout && timeout->QuadPart == -10000000 && !treeHeld && irql == PASSIVE_LEVEL, "the PnP lock is waited for a second");
    if (pnpBusy) return STATUS_TIMEOUT;
    ++pnpHeld;
    ++pnpTaken;
    pnpOrder = ++order;
    return STATUS_SUCCESS;
}
static void WhPnpUnlock(void)
{
    CHECK(pnpHeld && !treeHeld, "treeLock released before the PnP lock");
    --pnpHeld;
}
static void *WhAlloc(int pool, size_t bytes)
{
    CHECK(pool == NonPagedPool && !treeHeld, "the pool");
    if (failPool) return NULL;
    ++blocks;
    return memset(malloc(bytes), 0x5a, bytes);
}
static void WhFree(void *p) { --blocks; free(p); }
static void WhZero(void *p, size_t bytes) { memset(p, 0, bytes); }
static void WhWcsCopy(PWSTR out, PCWSTR in, size_t capacity)
{
    size_t i;
    for (i = 0; i + 1 < capacity && in[i]; ++i) out[i] = in[i];
    out[i] = 0;
}
static void WhDeviceName(PDEVICE_OBJECT pdo, PWSTR out, size_t capacity) { (void)pdo; (void)capacity; out[0] = 0; }

#include "hbus_nodekey_under_test.h"

/* ------------------------------------------------------------ the cases */
static union { WK_HOST_KEY_QUERY Query; WK_HOST_KEY_REPLY Reply; unsigned char Bytes[1024]; } buffer;
static ULONG_PTR written;

/* As controlDispatch calls it, for one buffer. */
static NTSTATUS ask(ULONG node, ULONG version, ULONG inputLength, ULONG capacity)
{
    NTSTATUS status;
    int taken = treeTaken, pnp = pnpTaken;
    memset(&buffer, 0xa5, sizeof(buffer));
    buffer.Query.Size = 12;
    buffer.Query.Version = version;
    buffer.Query.Node = node;
    written = 99;
    order = 0;
    status = WhNodeKeyQuery(&buffer, inputLength, capacity, &written);
    CHECK(!treeHeld && !pnpHeld, "both locks are free after the query");
    CHECK(!blocks, "pool count back to zero");
    if (status == STATUS_SUCCESS) {
        CHECK(treeTaken == taken + 1 && pnpTaken == pnp + 1, "treeLock taken once");
        CHECK(pnpOrder < treeOrder, "the PnP lock is taken first");
    } else {
        CHECK(!written && buffer.Query.Size == 12 && buffer.Query.Version == version && buffer.Query.Node == node &&
              buffer.Bytes[12] == 0xa5, "a refusal writes nothing");
        CHECK(treeTaken == taken, "a refusal does not read the tree");
    }
    return status;
}
static NTSTATUS askNode(ULONG node) { return ask(node, 1, 12, sizeof(WK_HOST_KEY_REPLY)); }
#define R (buffer.Reply)

static int is(const WCHAR *text, const char *expected)
{
    while (*text && *text == (unsigned char)*expected) { ++text; ++expected; }
    return !*text && !*expected;
}
static void set(WCHAR *out, const char *text)
{
    do *out++ = (unsigned char)*text; while (*text++);
}

static WH_NODE *made[8];
static WH_PDO pdos[8];
static WH_DRIVER service;

static WH_NODE *node(WH_NODE *parent, WH_PDO *pdo, const char *key)
{
    WH_NODE *n = WhNodeCreate(parent, &pdos[7], pdo);
    if (!n) return NULL;
    --blocks;                               /* the tree's own; the query's are counted */
    set(n->KeyPath, key);
    set(n->DeviceId, "PCI\\VEN_8086");
    set(n->InstanceId, "3");
    n->State = WH_NODE_STARTED;
    n->Function = &service;
    return n;
}

static void unlink(WH_NODE *n)
{
    WH_NODE **link;
    for (link = &allNodes; *link != n; link = &(*link)->NextAll) ;
    *link = n->NextAll;
    if (lastNode == n) for (lastNode = allNodes; lastNode && lastNode->NextAll; lastNode = lastNode->NextAll) ;
    n->Gone = TRUE;
    n->NextAll = NULL;
}

int main(void)
{
    set(service.Service, "rdcuehci");
    /* The empty tree. */
    CHECK(askNode(WK_HOST_KEY_FIRST) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_ABSENT && R.NextNode == WK_HOST_KEY_NONE &&
          written == 872, "the first node of an empty tree");

    pdos[1].UsbId = 5;
    pdos[2].UsbFunction = &service;
    pdos[3].UsbFunction = &service;
    pdos[3].UsbId = 6;                      /* a function PDO with a USB device behind it */
    made[0] = node(NULL, &pdos[0], "Pci.0.29.7");
    made[1] = node(NULL, &pdos[1], "USB.1");
    made[2] = node(made[0], &pdos[2], "F.2");
    made[3] = node(made[0], &pdos[3], "F.3");
    made[4] = node(made[0], NULL, "USB#ROOT_HUB#0");
    made[5] = node(NULL, &pdos[0], "Pci.0.30.0");
    made[5]->AttachmentKey = TRUE;
    CHECK(made[5]->Number == 5 && nextNumber == 6, "numbers are given in order");

    CHECK(askNode(0) == STATUS_SUCCESS && R.Node == 0 && R.NextNode == 1 && R.ParentNode == WK_HOST_KEY_NONE &&
          R.Result == WK_HOST_KEY_LIVE && R.State == WK_HOST_USB_STARTED && R.Flags == WK_HOST_KEY_NOCLOBBER, "aliased input survives");
    CHECK(is(R.KeyPath, "Pci.0.29.7") && is(R.DeviceId, "PCI\\VEN_8086") && is(R.InstanceId, "3") && is(R.Service, "rdcuehci"),
          "the node's strings");
    CHECK(R.Kind == WK_HOST_KEY_PCI, "a PCI function");
    CHECK(askNode(1) == STATUS_SUCCESS && R.Kind == WK_HOST_KEY_USB, "a USB device");
    CHECK(askNode(2) == STATUS_SUCCESS && R.Kind == WK_HOST_KEY_FUNCTION, "function PDO is FUNCTION");
    CHECK(askNode(3) == STATUS_SUCCESS && R.Kind == WK_HOST_KEY_FUNCTION && R.ParentNode == 0, "function PDO is FUNCTION");
    CHECK(askNode(4) == STATUS_SUCCESS && R.Kind == WK_HOST_KEY_CHILD && is(R.KeyPath, "USB#ROOT_HUB#0"), "a hosted child");
    CHECK(askNode(5) == STATUS_SUCCESS && R.NextNode == WK_HOST_KEY_NONE &&
          R.Flags == (WK_HOST_KEY_NOCLOBBER | WK_HOST_KEY_ATTACHMENT), "the last node and an attachment's key");
    CHECK(askNode(WK_HOST_KEY_FIRST) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_ABSENT && R.NextNode == 0 &&
          R.Node == WK_HOST_KEY_FIRST, "the first node of a tree");

    /* A gap, a kept removed node and one unlinked. */
    unlink(made[2]);
    unlink(made[3]);
    made[4]->State = WH_NODE_REMOVED;
    CHECK(askNode(1) == STATUS_SUCCESS && R.NextNode == 4, "walk skips gaps");
    CHECK(askNode(2) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_ABSENT && R.NextNode == 4 && !R.DeviceId[0] && !R.Kind,
          "an unlinked node is absent");
    CHECK(askNode(4) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_GONE && !R.KeyPath[0] && R.DeviceId[0], "gone node has no key");
    CHECK(askNode(77) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_ABSENT && R.NextNode == WK_HOST_KEY_NONE, "a number never given");
    /* No key yet: the first character is written last (record 0189), so
     * what follows it is not a key. */
    made[1]->KeyPath[0] = 0;
    CHECK(askNode(1) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_NOKEY && !R.KeyPath[0] && !R.KeyPath[1] && !R.KeyPath[2],
          "no key until its first character");
    made[1]->Function = NULL;
    CHECK(askNode(1) == STATUS_SUCCESS && R.State == WK_HOST_USB_NODRIVER && !R.Service[0], "started without a function driver");

    /* Sizes and refusals. */
    CHECK(ask(0, 1, 12, 40) == STATUS_SUCCESS && written == 40 && buffer.Bytes[40] == 0xa5, "a short buffer gets the header");
    CHECK(ask(0, 1, 12, 871) == STATUS_SUCCESS && written == 40, "a short buffer gets the header");
    CHECK(ask(0, 1, 12, 1000) == STATUS_SUCCESS && written == 872 && buffer.Bytes[872] == 0xa5, "a long buffer gets the reply");
    CHECK(ask(0, 1, 12, 39) == STATUS_BUFFER_TOO_SMALL, "39 bytes get nothing");
    CHECK(ask(0, 2, 12, 872) == STATUS_INVALID_PARAMETER && ask(0, 0, 12, 872) == STATUS_INVALID_PARAMETER, "unknown version refused");
    CHECK(ask(0, 1, 11, 872) == STATUS_INVALID_PARAMETER && ask(0, 1, 0, 872) == STATUS_INVALID_PARAMETER, "short input refused");
    failPool = 1;
    CHECK(askNode(0) == STATUS_INSUFFICIENT_RESOURCES, "no pool");
    failPool = 0;
    irql = 1;
    CHECK(askNode(0) == STATUS_INVALID_DEVICE_STATE, "above PASSIVE_LEVEL");
    irql = PASSIVE_LEVEL;
    pnpMine = 1;
    CHECK(askNode(0) == STATUS_INVALID_DEVICE_STATE, "the PnP lock's owner");
    pnpMine = 0;
    outside = 1;
    CHECK(askNode(0) == STATUS_INVALID_DEVICE_STATE, "a host lock's owner outside");
    outside = 0;
    pnpBusy = 1;
    CHECK(askNode(0) == STATUS_DEVICE_BUSY, "a second's wait answers busy");
    pnpBusy = 0;

    /* The numbers near their end: 0xffffffff is given to no node. */
    nextNumber = 0xfffffffeu;
    made[6] = node(NULL, &pdos[0], "Pci.1.0.0");
    CHECK(made[6] && made[6]->Number == 0xfffffffeu, "the last number is given");
    made[7] = node(NULL, &pdos[0], "Pci.1.1.0");
    CHECK(!made[7] && !blocks && !treeHeld && lastNode == made[6] && nextNumber == 0xffffffffu, "the walk's number is never given");
    CHECK(!node(NULL, &pdos[0], "Pci.1.1.0"), "the walk's number is never given");
    CHECK(askNode(5) == STATUS_SUCCESS && R.NextNode == 0xfffffffeu, "the last number is walked to");
    CHECK(askNode(0xfffffffeu) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_LIVE && R.NextNode == WK_HOST_KEY_NONE,
          "the last number answers");
    CHECK(askNode(WK_HOST_KEY_FIRST) == STATUS_SUCCESS && R.Result == WK_HOST_KEY_ABSENT && R.NextNode == 0,
          "the first node of a tree");
    printf("%s: hbus_nodekey_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
