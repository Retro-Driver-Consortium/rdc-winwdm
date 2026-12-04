/* Native cases for the host's shutdown notice (design record 0048).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "../host/hshutdown.h"

static unsigned checks, failures;
#define CHECK(expr) do { \
    ++checks; \
    if (!(expr)) { ++failures; printf("line %u: %s\n", (unsigned)__LINE__, #expr); } \
} while (0)

static void checkClaim(void)
{
    volatile long claimed = 0;

    CHECK(WhClaimShutdownNotice(&claimed));
    CHECK(claimed == 1);
    CHECK(!WhClaimShutdownNotice(&claimed));
    CHECK(claimed == 1);
}

static const WH_WCHAR interfaceIds[] = {
    'U','S','B','\\','V','I','D','_','1','2','3','4','&','M','I','_','0','1',0,
    'u','S','b','\\','C','l','a','s','s','_','0','8','&','S','u','b','C','l','a','s','s','_','0','6',
    '&','P','r','o','t','_','5','0',0,0
};
static const WH_WCHAR storageIds[] = {'U','S','B','\\','C','L','A','S','S','_','0','8',0,0};
static const WH_WCHAR compositeIds[] = {'U','S','B','\\','C','O','M','P','O','S','I','T','E',0,0};
static const WH_WCHAR ecmIds[] = {
    'U','S','B','\\','C','l','a','s','s','_','0','2','&','S','u','b','C','l','a','s','s','_','0','6',0,0
};

static void checkStorage(void)
{
    static const WH_WCHAR longerClass[] = {'U','S','B','\\','C','L','A','S','S','_','0','8','0',0,0};
    static const WH_WCHAR wrongBus[] = {'P','C','I','\\','C','L','A','S','S','_','0','8',0,0};
    static const WH_WCHAR shortId[] = {'U','S','B','\\',0,0};

    CHECK(WhShutdownIsStorage(0, interfaceIds, 0, 0));
    CHECK(WhShutdownIsStorage(storageIds, 0, 0, 0));
    CHECK(WhShutdownIsStorage(0, 0, 1, 0));
    CHECK(WhShutdownIsStorage(0, 0, 0, 1));
    CHECK(!WhShutdownIsStorage(compositeIds, ecmIds, 0, 0));
    CHECK(!WhShutdownIsStorage(longerClass, wrongBus, 0, 0));
    CHECK(!WhShutdownIsStorage(shortId, 0, 0, 0));
    CHECK(!WhShutdownIsStorage(0, 0, 0, 0));
}

typedef struct NODE {
    struct NODE *Parent, *Child, *Sibling, *Next;
    unsigned char Protected;
    const WH_WCHAR *Ids;
    int StorageRole, Unanswered;
} NODE;

typedef struct {
    NODE *Sent[8];
    unsigned Count;
} DISPATCH;

static void *parent(void *node) { return ((NODE *)node)->Parent; }
static void *child(void *node) { return ((NODE *)node)->Child; }
static void *sibling(void *node) { return ((NODE *)node)->Sibling; }
static void *next(void *node) { return ((NODE *)node)->Next; }
static int storage(void *node)
{
    NODE *n = node;
    return WhShutdownIsStorage(0, n->Ids, 0, n->StorageRole);
}
static unsigned char *protectedFlag(void *node) { return &((NODE *)node)->Protected; }
static int power(void *context, void *node)
{
    DISPATCH *dispatch = context;
    CHECK(dispatch->Count < sizeof(dispatch->Sent) / sizeof(dispatch->Sent[0]));
    if (dispatch->Count < sizeof(dispatch->Sent) / sizeof(dispatch->Sent[0]))
        dispatch->Sent[dispatch->Count++] = node;
    return !((NODE *)node)->Unanswered;
}

static const WH_TREE_OPS tree = { child, sibling, parent };
static const WH_SHUTDOWN_OPS shutdownOps = { next, storage, protectedFlag, power };

static void checkComposite(void)
{
    NODE controller = {0}, composite = {0}, disk = {0}, nic = {0};
    DISPATCH sent = {{0}, 0};

    controller.Child = controller.Next = &composite;
    composite.Parent = &controller;
    composite.Ids = compositeIds;
    composite.Child = composite.Next = &disk;
    disk.Parent = nic.Parent = &composite;
    disk.Sibling = disk.Next = &nic;
    disk.Ids = interfaceIds;
    nic.Ids = ecmIds;
    WhShutdownOrder(&tree, &shutdownOps, &controller, &sent);
    CHECK(sent.Count == 1 && sent.Sent[0] == &nic);
    CHECK(controller.Protected && composite.Protected && disk.Protected && !nic.Protected);

    /* The boot provider's role also protects its path without class IDs. */
    disk.Ids = 0;
    disk.StorageRole = 1;
    sent.Count = 0;
    WhShutdownOrder(&tree, &shutdownOps, &controller, &sent);
    CHECK(sent.Count == 1 && sent.Sent[0] == &nic);
    CHECK(controller.Protected && composite.Protected && disk.Protected && !nic.Protected);
}

static void checkWalk(void)
{
    NODE controller = {0}, hub = {0}, innerHub = {0}, disk = {0};
    NODE volume = {0}, nic = {0}, otherController = {0}, otherNic = {0};
    DISPATCH sent = {{0}, 0};

    /* The flat list is deliberately not in tree order. */
    disk.Next = &otherController;
    otherController.Next = &nic;
    nic.Next = &controller;
    controller.Next = &otherNic;
    otherNic.Next = &innerHub;
    innerHub.Next = &volume;
    volume.Next = &hub;
    controller.Child = &hub;
    hub.Parent = &controller;
    hub.Child = &innerHub;
    innerHub.Parent = &hub;
    innerHub.Sibling = &nic;
    nic.Parent = &hub;
    innerHub.Child = &disk;
    disk.Parent = &innerHub;
    disk.Child = &volume;
    volume.Parent = &disk;
    otherController.Child = &otherNic;
    otherNic.Parent = &otherController;
    disk.Ids = storageIds;
    nic.Ids = otherNic.Ids = ecmIds;

    WhShutdownOrder(&tree, &shutdownOps, &disk, &sent);
    CHECK(sent.Count == 3);
    CHECK(sent.Sent[0] == &otherNic && sent.Sent[1] == &otherController);
    CHECK(sent.Sent[2] == &nic);
    CHECK(controller.Protected && hub.Protected && innerHub.Protected);
    CHECK(disk.Protected && volume.Protected && !nic.Protected);

    /* Remove the storage role and simulate a leaf whose wait expires.
     * Its ancestors stay live and its sibling gets the notice. */
    disk.Ids = 0;
    volume.Unanswered = 1;
    sent.Count = 0;
    WhShutdownOrder(&tree, &shutdownOps, &disk, &sent);
    CHECK(sent.Count == 4);
    CHECK(sent.Sent[0] == &otherNic && sent.Sent[1] == &otherController);
    CHECK(sent.Sent[2] == &volume && sent.Sent[3] == &nic);
    CHECK(controller.Protected && hub.Protected && innerHub.Protected && disk.Protected);
    CHECK(!nic.Protected && !otherController.Protected);

    volume.Unanswered = 0;
    sent.Count = 0;
    WhShutdownOrder(&tree, &shutdownOps, &disk, &sent);
    CHECK(sent.Count == 8);
    CHECK(sent.Sent[0] == &otherNic && sent.Sent[1] == &otherController);
    CHECK(sent.Sent[2] == &volume && sent.Sent[3] == &disk && sent.Sent[4] == &innerHub);
    CHECK(sent.Sent[5] == &nic && sent.Sent[6] == &hub && sent.Sent[7] == &controller);
}

static void checkXhciTopology(void)
{
    NODE controller = {0}, rootHub = {0}, hsHub = {0}, ssHub = {0};
    NODE hsDisk = {0}, ssDisk = {0}, rootDisk = {0};
    DISPATCH sent = {{0}, 0};

    /* The two external hubs and the direct disk share one root hub. */
    controller.Child = controller.Next = &rootHub;
    rootHub.Parent = &controller;
    rootHub.Child = rootHub.Next = &hsHub;
    hsHub.Parent = ssHub.Parent = rootDisk.Parent = &rootHub;
    hsHub.Sibling = hsHub.Next = &ssHub;
    ssHub.Sibling = ssHub.Next = &rootDisk;
    hsHub.Child = rootDisk.Next = &hsDisk;
    ssHub.Child = hsDisk.Next = &ssDisk;
    hsDisk.Parent = &hsHub;
    ssDisk.Parent = &ssHub;

    /* A hosted SCSI port can identify a disk bound only by VID/PID. */
    hsDisk.StorageRole = ssDisk.StorageRole = rootDisk.StorageRole = 1;
    WhShutdownOrder(&tree, &shutdownOps, &controller, &sent);
    CHECK(sent.Count == 0);
    CHECK(controller.Protected && rootHub.Protected);
    CHECK(hsHub.Protected && ssHub.Protected);
    CHECK(hsDisk.Protected && ssDisk.Protected && rootDisk.Protected);
}

int main(void)
{
    checkClaim();
    checkStorage();
    checkComposite();
    checkWalk();
    checkXhciTopology();
    printf("hshutdown: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
