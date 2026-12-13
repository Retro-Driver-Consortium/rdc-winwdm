/* CONFIGMG tree snapshots for XP legacy bus queries.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPCMBUS_H
#define WINWDM_WDXPCMBUS_H

#include "wkcc.h"

#define WK_CM_NODE_LIMIT 4096
#define WK_CM_ID_LENGTH 200

typedef struct {
    unsigned long (WK_CDECL *Locate)(unsigned long *, const char *, unsigned long);
    unsigned long (WK_CDECL *Id)(unsigned long, char *, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Child)(unsigned long *, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Sibling)(unsigned long *, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Parent)(unsigned long *, unsigned long, unsigned long);
} WK_XP_CM_TREE;
typedef void (*WK_XP_CM_VISIT)(unsigned long, const char *, void *);
typedef int (WK_CDECL *WK_XP_CM_SOURCE)(WK_XP_CM_VISIT, void *);

/* Follow the CONFIGMG tree without retaining devnodes across a callback
 * into the driver. A malformed or changing tree invalidates the snapshot. */
static __inline int WkXpCmWalk(const WK_XP_CM_TREE *tree, WK_XP_CM_VISIT visit, void *context)
{
    unsigned long root, node, next;
    unsigned long remaining = WK_CM_NODE_LIMIT, depth = 0;
    char id[WK_CM_ID_LENGTH];
    unsigned long result;

    result = tree->Locate(&root, 0, 0);
    if (result != 0 || !root) return 0;
    node = root;
    while (remaining--) {
        if (tree->Id(node, id, sizeof(id), 0) == 0) {
            id[sizeof(id) - 1] = 0;
            visit(node, id, context);
        }
        result = tree->Child(&next, node, 0);
        if (result == 0) {
            if (!next || next == root || next == node) break;
            node = next;
            ++depth;
            continue;
        }
        if (result != 0x0d) break;
        while (depth) {
            result = tree->Sibling(&next, node, 0);
            if (result == 0) break;
            if (result != 0x0d ||
                tree->Parent(&next, node, 0) != 0 || !next || next == node)
                return 0;
            node = next;
            --depth;
        }
        if (!depth) return node == root ? 1 : 0;
        if (!next || next == node || next == root) break;
        node = next;
    }
    return 0;
}

#endif
