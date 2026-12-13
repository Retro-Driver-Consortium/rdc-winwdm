/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#if defined(WK_HOST) && !defined(WK_HOST_TEST)
#include "../host/host.h"
#elif defined(WK_VMM) || defined(WK_VMM_REMOVE_TEST)
#include "vxd_host.h"
#else
#include <ntddk.h>
#endif
#include "wdmsvc.h"

#if defined(WK_VMM) || defined(WK_VMM_REMOVE_TEST)
typedef VOID (NTAPI *POWER_BUG_CHECK)(ULONG, ULONG_PTR, ULONG_PTR, ULONG_PTR, ULONG_PTR);
#elif defined(WK_HOST_TEST) && !defined(WKW120_TEST_HOOKS)
VOID NTAPI KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d);
#endif

/* XP SP3 x86 accepts the low four execution-state bits and ES_CONTINUOUS.
 * One-shot requests leave a registration's continuous flags intact.
 * Only systems without a native execution-state provider reach this list. */
#define WK_ES_STATE 0x0fUL
#define WK_ES_CONTINUOUS 0x80000000UL
typedef struct WK_POWER_REGISTRATION {
    struct WK_POWER_REGISTRATION *Next;
    ULONG State;
} WK_POWER_REGISTRATION;

static WK_POWER_REGISTRATION *registrations;

PVOID NTAPI WkPoRegisterSystemState(PVOID handle, ULONG flags)
{
    WK_POWER_REGISTRATION *entry;
    KIRQL old;
    if (flags & ~(WK_ES_STATE | WK_ES_CONTINUOUS)) {
        /* XP SP3 PoRegisterSystemState, RVA 0x2a52b: 0x7ffffff0
         * branches to the power bug check at RVAs 0x4ea4d and 0x66bfd. */
#if defined(WK_VMM) || defined(WK_VMM_REMOVE_TEST)
        const char *name = "KeBugCheckEx";
        POWER_BUG_CHECK bugCheck = (POWER_BUG_CHECK)WkLoaderLookup("ntoskrnl.exe", name);
        if (!bugCheck) {
            /* Reach the VMM stop path even if the driver resolver omits it. */
            const WK_EXPORT *entry;
            for (entry = WkObjectExports; entry->Name; ++entry) {
                const char *a = entry->Name, *b = name;
                while (*a && *a == *b) ++a, ++b;
                if (!*a && !*b) {
                    bugCheck = (POWER_BUG_CHECK)entry->Address;
                    break;
                }
            }
        }
        if (bugCheck)
            bugCheck(0xa0, 2, 0x20078, 0, 0);
        else
            WkPlatDebug("WINWDM: PoRegisterSystemState invalid flags, no stop routine\r\n");
#else
        KeBugCheckEx(0xa0, 2, 0x20078, 0, 0);
#endif
        return NULL;
    }
    if (!handle) {
        entry = WkSvcAllocate(sizeof(*entry));
        if (!entry)
            return NULL;
        entry->State = (flags & WK_ES_CONTINUOUS) ? flags & WK_ES_STATE : 0;
        old = WkSvcLock();
        entry->Next = registrations;
        registrations = entry;
        WkSvcUnlock(old);
        return entry;
    }
    old = WkSvcLock();
    for (entry = registrations; entry && entry != handle; entry = entry->Next) ;
    if (entry && (flags & WK_ES_CONTINUOUS))
        entry->State = flags & WK_ES_STATE;
    WkSvcUnlock(old);
    return entry;
}

VOID NTAPI WkPoUnregisterSystemState(PVOID handle)
{
    WK_POWER_REGISTRATION **link, *entry;
    KIRQL old = WkSvcLock();
    for (link = &registrations; *link && *link != handle; link = &(*link)->Next) ;
    entry = *link;
    if (entry)
        *link = entry->Next;
    WkSvcUnlock(old);
    if (entry)
        WkSvcFree(entry);
}

#ifdef WK_POWER_TEST
ULONG WkPoRegisteredState(void)
{
    WK_POWER_REGISTRATION *entry;
    ULONG flags = 0;
    KIRQL old = WkSvcLock();
    for (entry = registrations; entry; entry = entry->Next)
        flags |= entry->State;
    WkSvcUnlock(old);
    return flags;
}
#endif
