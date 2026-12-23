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

/* The three services that only read or write the registry take its mutex as
 * the VMM's own registry services do, so in an event's pass they are called
 * in the file worker (record 0021, section 3.5). */
typedef struct {
    WK_DEVNODE Devnode;
    const char *Subkey, *Name;
    unsigned long Type, Length, Flags;
    void *Buffer;
    const void *Data;
    unsigned long *Bytes;
} WK_CM_REGISTRY_CALL;

static LONG readNative(PVOID context)
{
    WK_CM_REGISTRY_CALL *c = context;
    return (LONG)WkCmReadRegistryValue(c->Devnode, c->Subkey, c->Name, c->Type, c->Buffer, c->Bytes, c->Flags);
}

static WK_CONFIGRET WK_CDECL readRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, void *buffer, unsigned long *length, unsigned long flags)
{
    WK_CM_REGISTRY_CALL c = {0};
    LONG result;
    c.Devnode = devnode;
    c.Subkey = subkey;
    c.Name = name;
    c.Type = type;
    c.Buffer = buffer;
    c.Bytes = length;
    c.Flags = flags;
    if (!WkFileCallFromEvent(readNative, &c, &result)) result = readNative(&c);
    return (WK_CONFIGRET)result;
}

static LONG writeNative(PVOID context)
{
    WK_CM_REGISTRY_CALL *c = context;
    return (LONG)WkCmWriteRegistryValue(c->Devnode, c->Subkey, c->Name, c->Type, c->Data, c->Length, c->Flags);
}

static WK_CONFIGRET WK_CDECL writeRegistryValue(WK_DEVNODE devnode, const char *subkey, const char *name,
    unsigned long type, const void *buffer, unsigned long length, unsigned long flags)
{
    WK_CM_REGISTRY_CALL c = {0};
    LONG result;
    c.Devnode = devnode;
    c.Subkey = subkey;
    c.Name = name;
    c.Type = type;
    c.Data = buffer;
    c.Length = length;
    c.Flags = flags;
    if (!WkFileCallFromEvent(writeNative, &c, &result)) result = writeNative(&c);
    return (WK_CONFIGRET)result;
}

static LONG keyNative(PVOID context)
{
    WK_CM_REGISTRY_CALL *c = context;
    return (LONG)WkCmGetDevNodeKey(c->Devnode, c->Subkey, c->Buffer, c->Length, c->Flags);
}

static WK_CONFIGRET WK_CDECL getDevNodeKey(WK_DEVNODE devnode, const char *subkey, char *buffer,
    unsigned long length, unsigned long flags)
{
    WK_CM_REGISTRY_CALL c = {0};
    LONG result;
    c.Devnode = devnode;
    c.Subkey = subkey;
    c.Buffer = buffer;
    c.Length = length;
    c.Flags = flags;
    if (!WkFileCallFromEvent(keyNative, &c, &result)) result = keyNative(&c);
    return (WK_CONFIGRET)result;
}

const WK_TREE WkTreeCm95 = {
    WkCmLocateDevNode,
    WkCmGetDeviceID,
    WkCmCreateDevNode,
    WkCmRemoveSubTree,
    WkCmRegisterDeviceDriver,
    WkCmRegisterEnumerator,
    WkCmGetAllocLogConf,
    readRegistryValue,
    writeRegistryValue,
    getDevNodeKey,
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
