/* Policy for the host's early shutdown notification (design record 0048).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HSHUTDOWN_H
#define WINWDM_HSHUTDOWN_H

#include "../kernel/wkcc.h"
#include "htree.h"

static __inline int WhClaimShutdownNotice(volatile long *claimed)
{
    return WK_XCHG(claimed, 1) == 0;
}

typedef struct {
    void *(*Next)(void *node);
    int (*IsStorage)(void *node);
    unsigned char *(*Protected)(void *node);
    int (*Power)(void *context, void *node);
} WH_SHUTDOWN_OPS;

static void WhProtectShutdownAncestors(const WH_TREE_OPS *tree,
                                       const WH_SHUTDOWN_OPS *ops, void *node)
{
    for (; node && !*ops->Protected(node); node = tree->Parent(node))
        *ops->Protected(node) = 1;
}

/* Compute storage protection before sending any power IRPs. Marking an
 * ancestor does not protect the sibling branches that share it. */
static __inline void WhShutdownOrder(const WH_TREE_OPS *tree, const WH_SHUTDOWN_OPS *ops,
                                     void *first, void *context)
{
    void *root, *node, *child;
    for (node = first; node; node = ops->Next(node)) *ops->Protected(node) = 0;
    for (node = first; node; node = ops->Next(node)) {
        if (!ops->IsStorage(node)) continue;
        WhProtectShutdownAncestors(tree, ops, node);
        for (child = WhPostOrderFirst(tree, node); child != node;
             child = WhPostOrderNext(tree, node, child))
            *ops->Protected(child) = 1;
    }
    for (root = first; root; root = ops->Next(root)) {
        if (tree->Parent(root)) continue;
        for (node = WhPostOrderFirst(tree, root); node;
             node = WhPostOrderNext(tree, root, node)) {
            if (!*ops->Protected(node) && !ops->Power(context, node))
                WhProtectShutdownAncestors(tree, ops, node);
        }
    }
}

#endif
