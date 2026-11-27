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

typedef struct NODE {
    struct NODE *Parent, *Child, *Sibling, *Next;
    unsigned char Protected;
    int Storage, Unanswered;
} NODE;

typedef struct {
    NODE *Sent[8];
    unsigned Count;
} DISPATCH;

static void *parent(void *node) { return ((NODE *)node)->Parent; }
static void *child(void *node) { return ((NODE *)node)->Child; }
static void *sibling(void *node) { return ((NODE *)node)->Sibling; }
static void *next(void *node) { return ((NODE *)node)->Next; }
static int storage(void *node) { return ((NODE *)node)->Storage; }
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
    disk.Storage = 1;

    WhShutdownOrder(&tree, &shutdownOps, &disk, &sent);
    CHECK(sent.Count == 3);
    CHECK(sent.Sent[0] == &otherNic && sent.Sent[1] == &otherController);
    CHECK(sent.Sent[2] == &nic);
    CHECK(controller.Protected && hub.Protected && innerHub.Protected);
    CHECK(disk.Protected && volume.Protected && !nic.Protected);

    /* Remove the storage role and simulate a leaf whose wait expires.
     * Its ancestors stay live and its sibling gets the notice. */
    disk.Storage = 0;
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

int main(void)
{
    checkClaim();
    checkWalk();
    printf("hshutdown: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
