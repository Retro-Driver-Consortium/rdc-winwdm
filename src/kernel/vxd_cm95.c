/*
 * CONFIGMG as the device tree of the Plug and Play manager on Windows 95
 * (design record 0009, section 3.3): the CONFIGMG services vxd_pnp.c called
 * before the split, each unchanged.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_tree.h"

const WK_TREE WkTreeCm95 = {
    WkCmLocateDevNode,
    WkCmGetDeviceID,
    WkCmCreateDevNode,
    WkCmRemoveSubTree,
    WkCmRegisterDeviceDriver,
    WkCmRegisterEnumerator,
    WkCmGetAllocLogConf,
    WkCmReadRegistryValue,
    WkCmWriteRegistryValue,
    WkCmGetDevNodeKey,
    WkCmGetDevNodeStatus,
    WkCmReenumerateDevNode,
    WkCmQueryRemoveSubTree,
    WkCmCallAtAppyTime,
    1,
    WkCmGetVersion,
    WkCmGetDriverRef,
};

const WK_TREE *WkTree = &WkTreeCm95;
