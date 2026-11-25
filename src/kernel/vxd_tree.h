/*
 * The device tree under the VMM backend's Plug and Play manager (design
 * record 0009, section 3.3): the services vxd_pnp.c takes from the tree,
 * in CONFIGMG's form, so that the manager runs over CONFIGMG on Windows 95
 * (vxd_cm95.c) and over a tree of its own on Windows 3.x.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_TREE_H
#define WINWDM_VXD_TREE_H

#include "vxd_host.h"
#include "vxd_vmm.h"

/* Each member has the arguments and result of the CONFIGMG service of its
 * name (vxd_vmm.h, WkCm*). */
typedef struct WK_TREE {
    WK_CONFIGRET (*LocateDevNode)(WK_DEVNODE *devnode, const char *id, unsigned long flags);
    WK_CONFIGRET (*GetDeviceID)(WK_DEVNODE devnode, char *buffer, unsigned long length, unsigned long flags);
    WK_CONFIGRET (*CreateDevNode)(WK_DEVNODE *devnode, const char *id, WK_DEVNODE parent, unsigned long flags);
    WK_CONFIGRET (*RemoveSubTree)(WK_DEVNODE devnode, unsigned long flags);
    WK_CONFIGRET (*RegisterDeviceDriver)(WK_DEVNODE devnode, WK_CMCONFIGHANDLER handler,
        unsigned long refData, unsigned long flags);
    WK_CONFIGRET (*RegisterEnumerator)(WK_DEVNODE devnode, WK_CMENUMHANDLER handler, unsigned long flags);
    WK_CONFIGRET (*GetAllocLogConf)(WK_CMCONFIG *config, WK_DEVNODE devnode, unsigned long flags);
    WK_CONFIGRET (*ReadRegistryValue)(WK_DEVNODE devnode, const char *subkey, const char *name,
        unsigned long type, void *buffer, unsigned long *length, unsigned long flags);
    WK_CONFIGRET (*WriteRegistryValue)(WK_DEVNODE devnode, const char *subkey, const char *name,
        unsigned long type, const void *buffer, unsigned long length, unsigned long flags);
    WK_CONFIGRET (*GetDevNodeKey)(WK_DEVNODE devnode, const char *subkey, char *buffer,
        unsigned long length, unsigned long flags);
    WK_CONFIGRET (*GetDevNodeStatus)(unsigned long *status, unsigned long *problem,
        WK_DEVNODE devnode, unsigned long flags);
    WK_CONFIGRET (*ReenumerateDevNode)(WK_DEVNODE devnode, unsigned long flags);
    /* The gateway's safe removal (design record 0029, section 3.6). */
    WK_CONFIGRET (*QueryRemoveSubTree)(WK_DEVNODE devnode, unsigned long flags);
} WK_TREE;

/* CONFIGMG's, the tree of Windows 95 (vxd_cm95.c). */
extern const WK_TREE WkTreeCm95;

/* The tree the manager uses; CONFIGMG's unless the platform sets another
 * before stage 2's start. */
extern const WK_TREE *WkTree;

#endif
