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

#ifdef WK_PO_IDLE
/* Idle detection (design record 0185, section 1). One entry a device, kept
 * until the device is deleted. The list and the entries belong to WkSvcLock,
 * all but the counter cell, which the driver stores 0 to at any IRQL. The
 * tick makes the power request under the same lock, so a cancel, another
 * registration or a deletion meets an entry before a request or after it. */
typedef struct WK_IDLE {
    struct WK_IDLE *Next;
    PDEVICE_OBJECT Device;          /* deleted only after the entry is gone */
    volatile ULONG Count;           /* the cell a driver is given */
    volatile LONG Busy;             /* at Count[WK_IDLE_BUSY]: busy periods under way */
    ULONG Seen;                     /* Count as the last tick left it */
    ULONG Timeout;                  /* seconds; 0: never expires */
    DEVICE_POWER_STATE State;
    BOOLEAN Enabled, Fresh, Requested;
} WK_IDLE;

#define WK_IDLE_POLICY 0xffffffffUL     /* -1: the class time-outs of the policy */

static WK_IDLE *idleDevices;
static volatile BOOLEAN idleOpen, idleStop;

static WK_IDLE *idleOf(PDEVICE_OBJECT device)
{
    WK_IDLE *entry;
    for (entry = idleDevices; entry && entry->Device != device; entry = entry->Next) ;
    return entry;
}

PULONG NTAPI WkPoRegisterDeviceForIdleDetection(PDEVICE_OBJECT device, ULONG conservation,
    ULONG performance, DEVICE_POWER_STATE state)
{
    WK_IDLE *entry, *fresh = NULL;
    BOOLEAN enable = (BOOLEAN)(conservation || performance);
    KIRQL old;
    if (!device)
        return NULL;
    if (enable) {
        if (state < PowerDeviceD0 || state > PowerDeviceD3)
            return NULL;
        /* No policy here sets class time-outs, and only these two types may
         * ask for them (PoRegisterDeviceForIdleDetection's page). */
        if ((conservation == WK_IDLE_POLICY || performance == WK_IDLE_POLICY) &&
            device->DeviceType != FILE_DEVICE_DISK && device->DeviceType != FILE_DEVICE_MASS_STORAGE)
            return NULL;
        fresh = WkSvcAllocate(sizeof(*fresh));
    }
    old = WkSvcLock();
    entry = NULL;
    if (idleOpen && !WkSvcDeviceRefused(device)) {
        entry = idleOf(device);
        if (!entry && fresh) {
            entry = fresh;
            fresh = NULL;
            entry->Device = device;
            entry->Busy = 0;            /* kept over a later registration */
            entry->Next = idleDevices;
            idleDevices = entry;
        }
    }
    if (entry) {
        entry->Enabled = entry->Fresh = enable;
        entry->Requested = FALSE;
        entry->Timeout = performance == WK_IDLE_POLICY ? 0 : performance;
        entry->State = state;
        entry->Count = entry->Seen = 0;
    }
    WkSvcUnlock(old);
    if (fresh)
        WkSvcFree(fresh);
    if (!entry || !enable)
        return NULL;
    WkSvcIdleWake();
    return (PULONG)&entry->Count;
}

/* The backend calls it once the device's deletion is on record, so that no
 * registration comes after it, and before the device can go. */
VOID WkPoIdleForget(PDEVICE_OBJECT device)
{
    WK_IDLE **link, *entry;
    KIRQL old = WkSvcLock();
    for (link = &idleDevices; (entry = *link) != NULL && entry->Device != device; link = &entry->Next) ;
    if (entry)
        *link = entry->Next;
    WkSvcUnlock(old);
    if (entry)
        WkSvcFree(entry);
}

/* One second for each device that counts. */
VOID WkPoIdleTick(VOID)
{
    WK_IDLE *entry;
    KIRQL old = WkSvcLock();
    for (entry = idleDevices; entry; entry = entry->Next) {
        ULONG value;
        DEVICE_POWER_STATE recorded;
        if (!entry->Enabled || !entry->Timeout || entry->Busy > 0)
            continue;
        if (entry->Fresh) {
            entry->Fresh = FALSE;
            continue;
        }
        if (entry->Seen < entry->Timeout) {
            /* The value the increment returns is the one look at the cell: a
             * store of 0 since the last tick shows in it. */
            entry->Seen = WkSvcIncrement(&entry->Count);
        } else {
            /* It stands at the time-out and is not counted further. */
            value = entry->Count;
            if (value != entry->Seen) {
                entry->Seen = value;
                entry->Requested = FALSE;
            }
        }
        /* A busy period can have begun since the look at the top, or even
         * ended, or the driver have stored 0: the next tick sees to it. */
        if (entry->Seen < entry->Timeout || entry->Requested || entry->Busy > 0 || entry->Count != entry->Seen)
            continue;
        recorded = WkSvcDevicePowerState(entry->Device);
        if (recorded != PowerDeviceUnspecified && recorded >= entry->State)
            continue;
        entry->Requested = (BOOLEAN)NT_SUCCESS(WkSvcRequestPower(entry->Device, entry->State));
    }
    WkSvcUnlock(old);
}

static BOOLEAN idleCounting(VOID)
{
    WK_IDLE *entry;
    KIRQL old = WkSvcLock();
    for (entry = idleDevices; entry && (!entry->Enabled || !entry->Timeout); entry = entry->Next) ;
    WkSvcUnlock(old);
    return (BOOLEAN)(entry != NULL);
}

/* The backend's idle thread. A wake that is not the deadline (another
 * registration) neither ticks nor moves it. */
VOID WkPoIdleRun(VOID)
{
    BOOLEAN ticking = FALSE;
    ULONG deadline = 0;
    while (!idleStop) {
        LONG left;
        if (!idleCounting()) {
            ticking = FALSE;
            WkSvcIdleWait(WK_IDLE_FOREVER);
            continue;
        }
        if (!ticking) {
            ticking = TRUE;
            deadline = WkSvcIdleClock() + 1000;
        }
        left = (LONG)(deadline - WkSvcIdleClock());
        if (left > 0) {
            WkSvcIdleWait((ULONG)left);
            continue;
        }
        WkPoIdleTick();
        deadline = WkSvcIdleClock() + 1000;
    }
}

VOID WkPoIdleOpen(VOID)
{
    idleStop = FALSE;
    idleOpen = TRUE;
}

/* After it no registration is taken and the thread ends, a tick under way
 * done first. */
VOID WkPoIdleClose(VOID)
{
    KIRQL old = WkSvcLock();
    idleOpen = FALSE;
    idleStop = TRUE;
    WkSvcUnlock(old);
    WkSvcIdleWake();
}
#endif
