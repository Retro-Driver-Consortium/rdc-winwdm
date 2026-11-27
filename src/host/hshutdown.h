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

/* Prefixes are lowercase ASCII. Return the first character after a match. */
static __inline const WH_WCHAR *WhShutdownIdSuffix(const WH_WCHAR *id, const char *prefix)
{
    for (; *prefix; ++prefix, ++id) {
        WH_WCHAR c = *id;
        if (c >= 'A' && c <= 'Z') c = (WH_WCHAR)(c + ('a' - 'A'));
        if (c != (unsigned char)*prefix) return 0;
    }
    return id;
}

static __inline int WhShutdownUsbStorage(const WH_WCHAR *ids)
{
    const WH_WCHAR *suffix;
    if (!ids) return 0;
    while (*ids) {
        suffix = WhShutdownIdSuffix(ids, "usb\\class_08");
        if (suffix && (!*suffix || *suffix == '&')) return 1;
        while (*ids++) ;
    }
    return 0;
}

static __inline int WhShutdownIsStorage(const WH_WCHAR *hardwareIds,
                                        const WH_WCHAR *compatibleIds,
                                        int storageType, int storageRole)
{
    return storageType || storageRole ||
           WhShutdownUsbStorage(hardwareIds) || WhShutdownUsbStorage(compatibleIds);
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
