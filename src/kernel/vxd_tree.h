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
    WK_CONFIGRET (WK_CDECL *LocateDevNode)(WK_DEVNODE *devnode, const char *id, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *GetDeviceID)(WK_DEVNODE devnode, char *buffer, unsigned long length, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *CreateDevNode)(WK_DEVNODE *devnode, const char *id, WK_DEVNODE parent, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *RemoveSubTree)(WK_DEVNODE devnode, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *RegisterDeviceDriver)(WK_DEVNODE devnode, WK_CMCONFIGHANDLER handler,
        unsigned long refData, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *RegisterEnumerator)(WK_DEVNODE devnode, WK_CMENUMHANDLER handler, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *GetAllocLogConf)(WK_CMCONFIG *config, WK_DEVNODE devnode, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *ReadRegistryValue)(WK_DEVNODE devnode, const char *subkey, const char *name,
        unsigned long type, void *buffer, unsigned long *length, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *WriteRegistryValue)(WK_DEVNODE devnode, const char *subkey, const char *name,
        unsigned long type, const void *buffer, unsigned long length, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *GetDevNodeKey)(WK_DEVNODE devnode, const char *subkey, char *buffer,
        unsigned long length, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *GetDevNodeStatus)(unsigned long *status, unsigned long *problem,
        WK_DEVNODE devnode, unsigned long flags);
    WK_CONFIGRET (WK_CDECL *ReenumerateDevNode)(WK_DEVNODE devnode, unsigned long flags);
    /* The gateway's safe removal (design record 0029, section 3.6). */
    WK_CONFIGRET (WK_CDECL *QueryRemoveSubTree)(WK_DEVNODE devnode, unsigned long flags);
    /* Where the removal is made (section 3.6): NULL, in the caller's thread. */
    WK_CONFIGRET (WK_CDECL *CallAtAppyTime)(WK_CMAPPYHANDLER handler, unsigned long refData, unsigned long flags);
    /* Nonzero where the tree's registry holds device and class filter lists
     * (design record 0051): Windows 95's CONFIGMG. */
    unsigned char DeviceFilters;
    /* Native CONFIGMG devloader dispatch (record 0004, section 3.11). */
    unsigned long (WK_CDECL *GetVersion)(VOID);
    WK_CONFIGRET (WK_CDECL *GetDriverRef)(WK_DEVNODE devnode, unsigned long *refData, unsigned long flags);
    /* Report a deferred start failure (record 0057). */
    WK_CONFIGRET (WK_CDECL *SetDevNodeProblem)(WK_DEVNODE devnode, unsigned long problem, unsigned long flags);
} WK_TREE;

/* CONFIGMG's, the tree of Windows 95 (vxd_cm95.c). */
extern const WK_TREE WkTreeCm95;

/* The tree the manager uses; CONFIGMG's unless the platform sets another
 * before stage 2's start. */
extern const WK_TREE *WkTree;

#endif
