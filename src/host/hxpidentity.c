/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "host.h"
#include "hxpidentity.h"

typedef PVOID (NTAPI *WH_CURRENT_THREAD)(VOID);
static WH_CURRENT_THREAD hostThread;
static ULONG cidOffset;

VOID WhXpIdentityInit(VOID)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    if (WhNtVersion > 0x0351 || !kernel) return;
    hostThread = (WH_CURRENT_THREAD)WhSystemRoutine("KeGetCurrentThread");
    if (!hostThread) return;
    /* The fingerprinted creation path is pageable; this qualification runs
     * at startup, while the ID reads only the current resident thread. */
    __try {
        cidOffset = WhXpThreadLayout(kernel->Base, kernel->Size, WhXpThreadProfile(WhNtVersion));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        cidOffset = 0;
    }
}

static HANDLE NTAPI currentProcessId(VOID)
{
    const CLIENT_ID *cid = (const CLIENT_ID *)((const UCHAR *)hostThread() + cidOffset);
    return cid->UniqueProcess;
}

static HANDLE NTAPI currentThreadId(VOID)
{
    const CLIENT_ID *cid = (const CLIENT_ID *)((const UCHAR *)hostThread() + cidOffset);
    return cid->UniqueThread;
}

PVOID WhXpIdentityLookup(BOOLEAN process)
{
    if (!cidOffset) return NULL;
    return process ? (PVOID)currentProcessId : (PVOID)currentThreadId;
}
