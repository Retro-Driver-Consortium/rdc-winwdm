/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_VXD_IDENTITY_H
#define WK_VXD_IDENTITY_H

/* Included by the scheduler that owns these VMM entry stacks. Mapping
 * users are the native process lifetime, the creator thread and each
 * active invocation. Object handles can also outlive the mapping. */
static WK_GATE_PROCESS *findGatewayProcess(ULONG_PTR native)
{
    WK_GATE_PROCESS *process;
    for (process = gatewayProcesses; process; process = process->Next)
        if (process->Native == native) return process;
    return NULL;
}

static WK_GATE_PROCESS *gatewayProcess(ULONG_PTR native)
{
    WK_GATE_PROCESS *process, *candidate;
    ULONG token = WkPlatDisable();
    process = findGatewayProcess(native);
    if (process) ++process->Users;
    WkPlatRestore(token);
    if (process) return process;

    candidate = WkObjectCreate(sizeof(*candidate), WK_OBJECT_PROCESS, NULL);
    if (!candidate) return NULL;
    initHeader(&candidate->Header, WK_TYPE_PROCESS, sizeof(*candidate) / sizeof(LONG), 0);
    token = WkPlatDisable();
    process = findGatewayProcess(native);
    if (!process && nextProcessId < (ULONG_PTR)-4) {
        process = candidate;
        candidate = NULL;
        process->Next = gatewayProcesses;
        process->Native = native;
        process->Users = 1;
        process->Id = (HANDLE)nextProcessId;
        nextProcessId += 4;
        gatewayProcesses = process;
    }
    if (process) ++process->Users;
    WkPlatRestore(token);
    if (candidate) WkObjectDereference(candidate);
    return process;
}

static VOID dropGatewayProcess(WK_GATE_PROCESS *process)
{
    ULONG token, users;
    if (!process) return;
    token = WkPlatDisable();
    users = --process->Users;
    WkPlatRestore(token);
    if (!users) WkObjectDereference(process);
}

VOID WkSchedRetireProcess(ULONG_PTR native)
{
    ULONG token = WkPlatDisable();
    WK_GATE_PROCESS **link, *process = NULL;
    for (link = &gatewayProcesses; *link; link = &(*link)->Next) {
        if ((*link)->Native == native) {
            process = *link;
            *link = process->Next;
            process->Header.SignalState = 1;
            signalObject(&process->Header, 0);
            break;
        }
    }
    WkPlatRestore(token);
    dropGatewayProcess(process);
}

static BOOLEAN identifyGatewayThread(WK_ENTRY_STACK *entry, WK_GATE_PROCESS *process)
{
    WK_THREAD *thread;
    ULONG token;
    if (entry->Identity) return TRUE;
    if (nextThreadId == (ULONG_PTR)-1) return FALSE;
    thread = WkObjectCreate(sizeof(*thread), WK_OBJECT_THREAD, NULL);
    if (!thread) return FALSE;
    token = WkPlatDisable();
    entry->Creator = process;
    ++process->Users;
    initHeader(&thread->Header, WK_TYPE_THREAD, sizeof(WK_THREAD) / sizeof(LONG), 0);
    thread->Priority = 8;
    thread->Id = (HANDLE)nextThreadId;
    nextThreadId += 2;
    entry->Identity = thread;
    WkPlatRestore(token);
    return TRUE;
}

#endif
