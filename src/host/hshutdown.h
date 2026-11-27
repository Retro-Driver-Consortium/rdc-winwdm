/* Ordering for the host's shutdown power pass (design record 0048).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HSHUTDOWN_H
#define WINWDM_HSHUTDOWN_H

#include "htree.h"

typedef void *(*WH_SHUTDOWN_NEXT)(void *node);
typedef int (*WH_SHUTDOWN_POWER)(void *context, void *node);

static int WhShutdownPowerAllowed(int postFlush)
{
    return postFlush != 0;
}

/* The flat list includes every root. A false answer leaves the rest of
 * that tree available. Defer all roots until every child pass is safe. */
static int WhShutdownOrder(const WH_TREE_OPS *ops, void *first,
                           WH_SHUTDOWN_NEXT next, WH_SHUTDOWN_POWER power, void *context)
{
    void *root, *node;
    int rootsReady = 1;
    for (root = first; root; root = next(root)) {
        if (ops->Parent(root)) continue;
        for (node = WhPostOrderFirst(ops, root); node != root;
             node = WhPostOrderNext(ops, root, node)) {
            if (!power(context, node)) {
                rootsReady = 0;
                break;
            }
        }
    }
    if (rootsReady) {
        for (root = first; root; root = next(root))
            if (!ops->Parent(root)) power(context, root);
    }
    return rootsReady;
}

#endif
