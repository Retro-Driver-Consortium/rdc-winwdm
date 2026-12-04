/*
 * CONFIGMG as the device tree of the Plug and Play manager on Windows 95
 * (design record 0009, section 3.3). The optional problem setter is
 * guarded for the systems that lack it (design record 0057).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_tree.h"

/* CONFIGMG 4.0 and 4.0 OPK2 lack this service. An int 20h to a
 * missing index is an invalid dynamic link (record 0057). */
static WK_CONFIGRET WK_CDECL setDevNodeProblem(WK_DEVNODE devnode, unsigned long problem, unsigned long flags)
{
    if (!WkVxdHasService("CONFIGMG", 0x7A)) return WK_CR_INVALID_API;
    return WkCmSetDevNodeProblem(devnode, problem, flags);
}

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
    setDevNodeProblem,
};

const WK_TREE *WkTree = &WkTreeCm95;
