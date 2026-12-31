/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/h600pure.h"
#include "../host/hunload.h"
#include "stream_kern_host/ntddk.h"

static KSPIN_LOCK compatLock;
static LIST_ENTRY bugChecks;
static KIRQL currentIrql;

KIRQL KeGetCurrentIrql(void) { return currentIrql; }

void KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    *old = currentIrql;
    currentIrql = DISPATCH_LEVEL;
    lock->Held = 1;
}

void KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    lock->Held = 0;
    currentIrql = old;
}

#include <h600bugreason_under_test.h>

static int bugCheckReasons(void)
{
    WH_BUGCHECK_RECORD first = { 0 }, second = { 0 }, unknown = { 0 };
    UCHAR component[] = "probe";
    ULONG routine;

    InitializeListHead(&bugChecks);
    if (!keRegisterBugCheckReasonCallback(&first, &routine, 2, component) ||
        first.State != 1 || first.Routine != &routine || first.Component != component ||
        first.Reason != 2 || first.Checksum || bugChecks.Flink != &first.Entry)
        return 0;
    if (keRegisterBugCheckReasonCallback(&first, &routine, 3, component) || first.Reason != 2 ||
        !keRegisterBugCheckReasonCallback(&second, &routine, 3, component) ||
        bugChecks.Blink != &second.Entry || keDeregisterBugCheckReasonCallback(&unknown))
        return 0;
    currentIrql = DISPATCH_LEVEL + 1;
    if (keDeregisterBugCheckReasonCallback(&first) ||
        keRegisterBugCheckReasonCallback(&unknown, &routine, 2, component))
        return 0;
    currentIrql = 0;
    return keDeregisterBugCheckReasonCallback(&first) && !first.State &&
        bugChecks.Flink == &second.Entry && !keDeregisterBugCheckReasonCallback(&first) &&
        keDeregisterBugCheckReasonCallback(&second) && !second.State &&
        IsListEmpty(&bugChecks) && !compatLock.Held && !currentIrql;
}

static const char *const kmdfNames[] = {
    "IoConnectInterruptEx", "IoDisconnectInterruptEx", "IoSetCompletionRoutineEx",
    "KeGetCurrentProcessorNumberEx", "KeQueryActiveGroupCount", "RtlGetVersion",
    "PoGetSystemWake", "IoCreateDeviceSecure", "KeSetCoalescableTimer"
};

static void *findExport(const char *name, int level600)
{
#define NAME(name, fn) #name,
    static const char *const modernNames[] = { WH600_KMDF_EXPORTS(NAME) };
#undef NAME
    static int legacy, modern;
    unsigned i;
    if (!strcmp(name, "MmAllocateMappingAddress")) return level600 ? &modern : &legacy;
    if (level600)
        for (i = 0; i < sizeof(modernNames) / sizeof(modernNames[0]); ++i)
            if (!strcmp(name, modernNames[i])) return &modern;
    return NULL;
}

static int runtimeLookups(void)
{
    unsigned i;
    for (i = 0; i < sizeof(kmdfNames) / sizeof(kmdfNames[0]); ++i) {
        const char *name = kmdfNames[i];
        if (Wh600LookupRoutine(name, 0, 0, findExport) ||
            Wh600LookupRoutine(name, 1, 0, findExport) ||
            (!!Wh600LookupRoutine(name, 1, 1, findExport) != (i < 7))) return 0;
    }
    return !Wh600LookupRoutine("KeInitializeDpc", 1, 1, findExport) &&
        !Wh600LookupRoutine("MmAllocateMappingAddress", 0, 0, findExport) &&
        Wh600LookupRoutine("MmAllocateMappingAddress", 1, 0, findExport) ==
            findExport("MmAllocateMappingAddress", 0) &&
        Wh600LookupRoutine("MmAllocateMappingAddress", 1, 1, findExport) ==
            findExport("MmAllocateMappingAddress", 0);
}

static int apcLocks(void)
{
    unsigned count = 0;
    if (Wh600LockApcMode(1, 0, 1, 0) != WH600_APC_UNAVAILABLE ||
        Wh600LockApcMode(1, 1, 0, 0x194) != WH600_APC_UNAVAILABLE ||
        Wh600LockApcMode(1, 1, 1, 0) != WH600_APC_CRITICAL ||
        Wh600LockApcMode(1, 0, 1, 0x194) != WH600_APC_NT31 ||
        Wh600LockApcMode(0, 0, 0, 0) != WH600_APC_RAISE)
        return 0;
    count = Wh600EnterApcCount(count);
    if (count != (unsigned)-1) return 0;
    count = Wh600EnterApcCount(count);
    if (count != (unsigned)-2) return 0;
    /* Native NT 3.1 leave increments the same count. */
    return ++count == (unsigned)-1 && ++count == 0;
}

static int interfaceApcLock(void)
{
    int owner, other, i;
    static const int modes[] = { WH600_APC_CRITICAL, WH600_APC_NT31, WH600_APC_UNAVAILABLE };
    for (i = 0; i < 3; ++i) {
        int mode = modes[i];
        int beforeWait = WhInterfaceAcquireMode(mode, NULL, &owner);
        /* A raw event wait neither disables APCs nor detects its owner. */
        unsigned rawCount = 0, count = 0;
        int rawReentryWaits = rawCount == 0;
        if (!rawReentryWaits || beforeWait != mode) return 0;
        if (mode != WH600_APC_UNAVAILABLE) {
            count = Wh600EnterApcCount(count);   /* property lock already held */
            count = Wh600EnterApcCount(count);   /* interface enter before wait */
            if (count != (unsigned)-2) return 0;
        }
        if (WhInterfaceAcquireMode(mode, &owner, &owner) != WH_INTERFACE_REENTER ||
            WhInterfaceAcquireMode(mode, &owner, &other) != mode) return 0;
        /* Signal the event before leaving either critical region. */
        if (mode != WH600_APC_UNAVAILABLE && (++count != (unsigned)-1 || ++count != 0))
            return 0;
    }
    return 1;
}

static int interfaceReservedValues(void)
{
    static const unsigned short enabled[] = { 'e', 'N', 'a', 'B', 'l', 'E', 'd' };
    static const unsigned short reference[] = { 'R', 'e', 'f', 'e', 'r', 'e', 'n', 'c', 'e' };
    static const unsigned short linked[] = { 'L', 'i', 'n', 'k', 'e', 'd' };
    return WhInterfaceReservedValue(enabled, 7, 0, Wh600FoldServiceChar) &&
        !WhInterfaceReservedValue(enabled, 7, 1, Wh600FoldServiceChar) &&
        !WhInterfaceReservedValue(enabled, 6, 0, Wh600FoldServiceChar) &&
        WhInterfaceReservedValue(reference, 9, 0, Wh600FoldServiceChar) &&
        !WhInterfaceReservedValue(linked, 6, 0, Wh600FoldServiceChar);
}

static int restrictedExports(void)
{
    static const char *const nativeOnly[] = {
        "KeEnterGuardedRegion", "KeLeaveGuardedRegion"
    };
    static const char *const guarded[] = {
        "KeInitializeGuardedMutex", "KeAcquireGuardedMutex", "KeReleaseGuardedMutex",
        "KeTryToAcquireGuardedMutex"
    };
    static const char *const properties[] = {
        "IoGetDevicePropertyData", "IoSetDevicePropertyData",
        "IoGetDeviceInterfacePropertyData", "IoSetDeviceInterfacePropertyData"
    };
    unsigned i;
    int flush = Wh600ExportRequirement("KeFlushQueuedDpcs");
    if (flush != WH600_DPC_FLUSH || Wh600FlushMask(0, 1) ||
        Wh600FlushMask(5, 0) || Wh600FlushMask(0x80000000UL, 0) != 0x80000000UL ||
        Wh600FlushMask(0x80000005UL, 1) != 0x80000005UL ||
        Wh600MaySupplyExport(flush, Wh600FlushMask(5, 0), WH600_APC_CRITICAL) ||
        !Wh600MaySupplyExport(flush, Wh600FlushMask(5, 1), WH600_APC_UNAVAILABLE))
        return 0;
    for (i = 0; i < sizeof(nativeOnly) / sizeof(nativeOnly[0]); ++i) {
        int requirement = Wh600ExportRequirement(nativeOnly[i]);
        if (requirement != WH600_NATIVE_ONLY ||
            Wh600MaySupplyExport(requirement, 1, WH600_APC_CRITICAL)) return 0;
    }
    for (i = 0; i < sizeof(guarded) / sizeof(guarded[0]); ++i) {
        int requirement = Wh600ExportRequirement(guarded[i]);
        if (requirement != WH600_NATIVE_FIRST || !Wh600PrefersNative(requirement) ||
            !Wh600MaySupplyExport(requirement, 0, WH600_APC_UNAVAILABLE)) return 0;
    }
    for (i = 0; i < sizeof(properties) / sizeof(properties[0]); ++i) {
        int requirement = Wh600ExportRequirement(properties[i]);
        if (requirement != WH600_PROPERTY_LOCK ||
            Wh600MaySupplyExport(requirement, 1, WH600_APC_UNAVAILABLE) ||
            !Wh600MaySupplyExport(requirement, 0, WH600_APC_NT31)) return 0;
    }
    /* A multiprocessor without the kernel's targeting is refused. */
    if (Wh600TargetEx(1, 1) != WH600_TARGET_NATIVE || Wh600TargetEx(1, 4) != WH600_TARGET_NATIVE ||
        Wh600TargetEx(0, 1) != WH600_TARGET_HOST || Wh600TargetEx(0, 2) != WH600_TARGET_NONE ||
        Wh600TargetEx(0, 0) != WH600_TARGET_NONE) return 0;
    return Wh600ExportRequirement("IoTryQueueWorkItem") == WH600_UNRESTRICTED &&
        Wh600ExportRequirement("KeQueryNodeActiveAffinity") == WH600_NODE_AFFINITY;
}

/* Each row gives expected results for actual <, ==, and > wanted. */
static int versionConditions(void)
{
    static const int expected[5][3] = {
        { 0, 1, 0 }, { 0, 0, 1 }, { 0, 1, 1 }, { 1, 0, 0 }, { 1, 1, 0 }
    };
    WK_XP_VERSION_EX current = { { sizeof(WK_XP_VERSION_EX), 6, 1, 7600, 2, { 0 } }, 2, 1, 5, 1, 0 };
    WK_XP_VERSION_EX wanted = current;
    unsigned op, i;
    const unsigned suite = 1U << WH600_SUITE, build = 1U << WH600_BUILD;
    const unsigned hierarchy = (1U << WH600_MAJOR) | (1U << WH600_MINOR) |
                               (1U << WH600_SP_MAJOR) | (1U << WH600_SP_MINOR);
    const unsigned inclusive = (3U << (WH600_MAJOR * 3)) | (3U << (WH600_MINOR * 3)) |
                               (3U << (WH600_SP_MAJOR * 3)) | (3U << (WH600_SP_MINOR * 3));
    const unsigned exact = (1U << (WH600_MAJOR * 3)) | (1U << (WH600_MINOR * 3)) |
                           (1U << (WH600_SP_MAJOR * 3)) | (1U << (WH600_SP_MINOR * 3));
    for (op = 1; op <= 5; ++op) {
        for (i = 0; i < 3; ++i) {
            wanted.Basic.Build = 7601 - i;
            if ((Wh600VerifyVersion(&current, &wanted, build, op << (3 * WH600_BUILD)) == 0) !=
                 expected[op - 1][i]) return 0;
        }
    }
    wanted = current;
    wanted.SuiteMask = 3;
    if (!Wh600VerifyVersion(&current, &wanted, suite, 6U << (3 * WH600_SUITE)) ||
        Wh600VerifyVersion(&current, &wanted, suite, 7U << (3 * WH600_SUITE))) return 0;
    wanted.SuiteMask = 8;
    if (!Wh600VerifyVersion(&current, &wanted, suite, 7U << (3 * WH600_SUITE))) return 0;
    wanted.SuiteMask = 0;
    if (Wh600VerifyVersion(&current, &wanted, suite, 7U << (3 * WH600_SUITE))) return 0;

    wanted = current;
    wanted.ServicePackMinor++;
    if (!Wh600VerifyVersion(&current, &wanted, hierarchy, inclusive)) return 0;
    wanted.ServicePackMajor--;
    if (Wh600VerifyVersion(&current, &wanted, hierarchy, inclusive)) return 0;
    wanted.Basic.Minor++;
    if (!Wh600VerifyVersion(&current, &wanted, hierarchy, inclusive)) return 0;
    wanted.Basic.Major--;
    if (Wh600VerifyVersion(&current, &wanted, hierarchy, inclusive) ||
        !Wh600VerifyVersion(&current, &wanted, hierarchy, exact)) return 0;
    wanted.Basic.Build++;
    if (!Wh600VerifyVersion(&current, &wanted, hierarchy | build, inclusive | (1U << (3 * WH600_BUILD))))
        return 0;
    wanted = current;
    wanted.ProductType++;
    wanted.Basic.Platform++;
    if (!Wh600VerifyVersion(&current, &wanted, 1U << WH600_PRODUCT, 1U << (3 * WH600_PRODUCT)) ||
        !Wh600VerifyVersion(&current, &wanted, 1U << WH600_PLATFORM, 1U << (3 * WH600_PLATFORM)) ||
        Wh600VerifyVersion(&current, &wanted, build, 0) != (int)0xc000000dU ||
        Wh600VerifyVersion(&current, &wanted, suite, 1U << (3 * WH600_SUITE)) != (int)0xc000000dU)
        return 0;
    return 1;
}

static int propertyOptions(void)
{
    return Wh600PropertyOptions(0, 0, 0) && Wh600PropertyOptions(0x409, 0, 0) &&
        Wh600PropertyOptions(0x411, WH600_PROPERTY_PERSISTENT, 1) &&
        Wh600PropertyOptions(0, 0, 1) &&
        !Wh600PropertyOptions(0, WH600_PROPERTY_PERSISTENT, 0) &&
        !Wh600PropertyOptions(0, 2, 1) && !Wh600PropertyOptions(0x1000409, 0, 1) &&
        !Wh600PropertyOptions(0x400, 0, 0) && !Wh600PropertyOptions(0x800, 0, 1);
}

static int versionMetadata(void)
{
    static const unsigned short servicePack[] = { 'S','e','r','v','i','c','e',' ','P','a','c','k',' ','6','a',0 };
    static const unsigned short minorPack[] = { 'S','e','r','v','i','c','e',' ','P','a','c','k',' ','1','2','.','3',0 };
    static const unsigned short badPack[] = { 'S','e','r','v','i','c','e',' ','P','a','c','k',' ','6','5','5','3','6',0 };
    static const unsigned short workstation[] = { 'w','i','n','n','t',0 };
    static const unsigned short domainController[] = { 'L','a','n','m','a','n','N','T',0 };
    static const unsigned short server[] = { 'S','e','r','v','e','r','N','T',0 };
    static const unsigned short shortName[] = { 'S','e','r','v','e','r',0 };
    static const unsigned short empty[] = { 0 };
    unsigned short major, minor;
    Wh600ServicePack(servicePack, &major, &minor);
    if (major != 6 || minor) return 0;
    Wh600ServicePack(minorPack, &major, &minor);
    if (major != 12 || minor != 3) return 0;
    Wh600ServicePack(badPack, &major, &minor);
    if (major || minor) return 0;
    Wh600ServicePack(empty, &major, &minor);
    return !major && !minor && Wh600ProductType(workstation) == 1 &&
        Wh600ProductType(domainController) == 2 && Wh600ProductType(server) == 3 &&
        !Wh600ProductType(shortName);
}

static unsigned serviceText(unsigned short *out, const char *text)
{
    unsigned length = 0;
    while (text[length]) {
        out[length] = (unsigned char)text[length];
        ++length;
    }
    out[length] = 0;
    return length;
}

static unsigned kmdfServiceSelection(void)
{
    unsigned short service[16], value[16];
    unsigned length = serviceText(service, "WDF01000");
    unsigned chars = serviceText(value, "OtherDriver");
    unsigned failures = 0;
    if (Wh600ServiceMatches(service, length, value, chars, Wh600FoldServiceChar)) ++failures;
    if (Wh600ServiceMatches(service, length, 0, 0, Wh600FoldServiceChar)) ++failures;
    chars = serviceText(value, "wDf01000");
    if (!Wh600ServiceMatches(service, length, value, chars, Wh600FoldServiceChar)) ++failures;
    if (Wh600ServiceMatches(service, length, value, chars + 1, Wh600FoldServiceChar)) ++failures;
    if (Wh600ServiceMatches(service, length, value, chars - 1, Wh600FoldServiceChar)) ++failures;
    return failures;
}

static int interfaceReferenceKeys(void)
{
    unsigned short first[WH600_REFERENCE_MAX + 1], second[64];
    unsigned short a[WH600_REFERENCE_KEY_CHARS], b[WH600_REFERENCE_KEY_CHARS];
    unsigned i, offset, next;

    for (i = 0; i < sizeof(first) / sizeof(first[0]); ++i) first[i] = 'x';
    memcpy(second, first, sizeof(second));
    first[63] = 0x1234;
    second[63] = 0x1235;
    if (!Wh600ReferenceValid(first, 64) || !Wh600ReferenceValid(second, 64)) return 0;
    offset = Wh600ReferenceKeyPart(first, 64, a);
    if (offset != 63 || a[0] != '+' || a[253] ||
        Wh600ReferenceKeyPart(second, 64, b) != offset || memcmp(a, b, 254 * sizeof(a[0])))
        return 0;
    if (Wh600ReferenceKeyPart(first + offset, 1, a) != 1 ||
        Wh600ReferenceKeyPart(second + offset, 1, b) != 1 ||
        a[0] != '1' || a[1] != '2' || a[2] != '3' || a[3] != '4' || a[4] ||
        b[0] != '1' || b[1] != '2' || b[2] != '3' || b[3] != '5' || b[4])
        return 0;

    if (Wh600ReferenceKeyPart(first, 63, a) != 63 || a[0] == '+' || a[252] ||
        Wh600ReferenceKeyPart(NULL, 0, a) || a[0] != '-' || a[1])
        return 0;
    if (!Wh600ReferenceValid(first, 255) || Wh600ReferenceValid(first, 256)) return 0;
    /* A maximum-length PDO name, separator, reference, and REG_SZ NUL. */
    if (Wh600InterfaceReadBytes(1, 48 + 1 + 255, 316) != 608 ||
        Wh600InterfaceReadBytes(1, 48 + 1 + 255, 318) != 608 ||
        Wh600InterfaceReadBytes(0, 48 + 1 + 255, 316) != 316 ||
        Wh600InterfaceReadBytes(0, 48 + 1 + 255, 318) != 318)
        return 0;
    for (offset = 0; offset < 255; offset += next) {
        next = Wh600ReferenceKeyPart(first + offset, 255 - offset, a);
        if (next != (offset < 252 ? 63u : 3u)) return 0;
    }
    first[63] = 0;
    if (Wh600ReferenceValid(first, 64)) return 0;
    first[63] = '/';
    return !Wh600ReferenceValid(first, 64);
}

static int canClaimWithWork(const WH_UNLOAD_RUNDOWN *rundown)
{
    WH_UNLOAD driver = { 0 };
    WH_UNLOAD_BLOCKERS blockers = { 0 };
    driver.Removed = 1;
    blockers.DependenciesKnown = 1;
    WhUnloadSnapshot(rundown, &blockers);
    return WhUnloadClaim(&driver, 1, 1, &blockers);
}

static int extendedWorkLifetime(void)
{
    int clientObject, device, framework;
    WH_UNLOAD_RUNDOWN client = { 0 }, callback = { 0 };
    if (Wh600WorkOwnerObject(0, &clientObject) ||
        Wh600CanHoldObjectOwner(1, 1, 0) || Wh600CanHoldObjectOwner(0, 0, 1) ||
        !Wh600CanHoldObjectOwner(1, 1, 1) || Wh600CanHoldObjectOwner(0, 1, 1))
        return 0;
    WhUnloadHold(&callback.Work, &callback.WorkUnknown);
    if (Wh600WorkDriverObject(0, Wh600WorkOwnerObject(1, &clientObject), NULL) != &clientObject ||
        Wh600WorkDriverObject(1, &device, NULL) != NULL)
        return 0;
    if (Wh600WorkDriverObject(1, Wh600WorkOwnerObject(1, &device), &clientObject) == &clientObject &&
        Wh600CanHoldObjectOwner(1, 0, 1))
        WhUnloadHold(&client.Work, &client.WorkUnknown);
    if (canClaimWithWork(&client) || canClaimWithWork(&callback) ||
        Wh600WorkOwnerObject(1, &clientObject) == &framework)
        return 0;
    /* The client's object reference is returned before either image pin. */
    WhUnloadDrop(&client.Work, &client.WorkUnknown);
    WhUnloadDrop(&callback.Work, &callback.WorkUnknown);
    return canClaimWithWork(&client) && canClaimWithWork(&callback);
}

static int completionLifetime(void)
{
    unsigned flags, outcome;
    /* Outcome bits represent success and cancellation independently. */
    static const unsigned invoke[] = { 2, 1, 6, 5 };
    for (flags = 0; flags < 8; ++flags) {
        for (outcome = 0; outcome < 4; ++outcome) {
            WH_UNLOAD_RUNDOWN registering = { 0 };
            if (Wh600CanHoldObjectOwner(1, 0, 0))
                WhUnloadHold(&registering.Work, &registering.WorkUnknown);
            if (canClaimWithWork(&registering) ||
                Wh600InvokeCompletion(outcome & 1, outcome & 2, flags & 1, flags & 2, flags & 4) !=
                    ((invoke[outcome] & flags) != 0))
                return 0;
            /* Even a filtered completion lets unload proceed afterward. */
            WhUnloadDrop(&registering.Work, &registering.WorkUnknown);
            if (!canClaimWithWork(&registering)) return 0;
        }
    }
    return 1;
}

static int priorityHintRequiresNativeIrp(void)
{
    static const char *const names[] = { "IoGetIoPriorityHint", "IoSetIoPriorityHint" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        int requirement = Wh600ExportRequirement(names[i]);
        if (requirement != WH600_NATIVE_ONLY ||
            Wh600MaySupplyExport(requirement, 1, WH600_APC_CRITICAL))
            return 0;
    }
    return 1;
}

static int notificationRundown(void)
{
    int firstThread, secondThread, unregisterThread;
    WH600_NOTIFY_CALL first = { NULL, &firstThread };
    WH600_NOTIFY_CALL second = { &first, &secondThread };

    /* Closing must exclude even a walker that already selected the entry.
     * An external caller waits until both calls leave. */
    if (!Wh600NotifyMayEnter(0) || Wh600NotifyMayEnter(1) ||
        Wh600NotifyRemoval(&second, &unregisterThread) != WH600_NOTIFY_WAIT ||
        Wh600NotifyRemoval(&first, &unregisterThread) != WH600_NOTIFY_WAIT ||
        Wh600NotifyRemoval(NULL, &unregisterThread) != WH600_NOTIFY_SETTLE)
        return 0;

    /* A self-removing frame can be anywhere in the active list. */
    return Wh600NotifyRemoval(&second, &firstThread) == WH600_NOTIFY_WAIT &&
        Wh600NotifyRemoval(&second, &secondThread) == WH600_NOTIFY_WAIT &&
        Wh600NotifyRemoval(&first, &firstThread) == WH600_NOTIFY_DEFER &&
        Wh600NotifyOthersRemain(&second, &firstThread) &&
        Wh600NotifyOthersRemain(&second, &secondThread) &&
        Wh600NotifyOthersRemain(&first, &unregisterThread) &&
        !Wh600NotifyOthersRemain(&first, &firstThread) &&
        !Wh600NotifyOthersRemain(NULL, &firstThread) &&
        !Wh600NotifyCanReclaim(1, 2, &second) &&
        !Wh600NotifyCanReclaim(1, 1, &first) &&
        !Wh600NotifyCanReclaim(1, 0, &first) &&
        !Wh600NotifyCanReclaim(1, 1, NULL) &&
        !Wh600NotifyCanReclaim(0, 0, NULL) &&
        Wh600NotifyCanReclaim(1, 0, NULL);
}

static int baseExport, optedExport, optedCalls;

static void *baseRoutine(const char *name)
{
    return !strcmp(name, "IoAllocateWorkItem") ? &baseExport : NULL;
}

static void *optedRoutine(const char *name)
{
    ++optedCalls;
    return !strcmp(name, "IoQueueWorkItemEx") ? &optedExport : NULL;
}

static int legacyRuntimeLookups(void)
{
    return Wh600RuntimeLookup("IoAllocateWorkItem", 0, baseRoutine, optedRoutine) == &baseExport &&
        Wh600RuntimeLookup("IoAllocateWorkItem", 1, baseRoutine, optedRoutine) == &baseExport &&
        !Wh600RuntimeLookup("IoQueueWorkItemEx", 0, baseRoutine, optedRoutine) &&
        optedCalls == 0 &&
        Wh600RuntimeLookup("IoQueueWorkItemEx", 1, baseRoutine, optedRoutine) == &optedExport &&
        optedCalls == 1;
}

static int below600VersionLookups(void)
{
    return Wh600VersionFallback(0, 0) == WH600_VERSION_NONE &&
        Wh600VersionFallback(0, 1) == WH600_VERSION_XP &&
        Wh600VersionFallback(1, 1) == WH600_VERSION_EXTENDED;
}

static int affinitySetterSelection(void)
{
    return Wh600AffinitySetter(1, 0) == WH600_AFFINITY_NO_SETTER &&
        Wh600AffinitySetter(1, 1) == WH600_AFFINITY_SET_THREAD &&
        Wh600AffinitySetter(0, 1) == WH600_AFFINITY_NO_SETTER &&
        Wh600AffinitySetter(0, 0) == WH600_AFFINITY_NO_SETTER;
}

static int kmdfCapturedRoutes(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    unsigned i;

    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        unsigned version = versions[i];
        if (WhKmdfOwnLoaderNeedsRegion(version, 0) ||
            WhKmdfOwnLoaderNeedsRegion(version, 1) != (version == 0x0310))
            return 0;
        if (WhKmdfCapturedRoute(version, 1, WK_WDF_OWN) != WK_WDF_OWN ||
            WhKmdfCapturedRoute(version, 1, WK_WDF_MICROSOFT) != WK_WDF_MICROSOFT ||
            WhKmdfCapturedRoute(version, 1, WK_WDF_OFF) !=
                (version < 0x0400 ? WK_WDF_MICROSOFT : WK_WDF_OFF) ||
            WhKmdfCapturedRoute(version, 0, WK_WDF_OWN) != WK_WDF_INVALID)
            return 0;
        /* The published decision of each outcome (record 0101, NT 3.x amendment). */
        if (WhKmdfHostDecision(WhKmdfCapturedRoute(version, 1, WK_WDF_OWN)) != WH_KMDF_HOST_OWN ||
            WhKmdfHostDecision(WhKmdfCapturedRoute(version, 1, WK_WDF_MICROSOFT)) !=
                WH_KMDF_HOST_MICROSOFT ||
            WhKmdfHostDecision(WhKmdfCapturedRoute(version, 1, WK_WDF_OFF)) !=
                (version < 0x0400 ? WH_KMDF_HOST_MICROSOFT : WH_KMDF_HOST_OFF) ||
            WhKmdfHostDecision(WhKmdfCapturedRoute(version, 0, WK_WDF_OWN)) != WH_KMDF_HOST_REFUSED)
            return 0;
        /* The own loader's mutex is the host's only on NT 3.1 with both region routines. */
        if (WhKmdfLoaderMutexMode(version, 0, 0, 0) != WH_KMDF_MUTEX_NATIVE ||
            WhKmdfLoaderMutexMode(version, 1, 1, 1) !=
                (version == 0x0310 ? WH_KMDF_MUTEX_HOSTED : WH_KMDF_MUTEX_NATIVE) ||
            WhKmdfLoaderMutexMode(version, 1, 0, 1) !=
                (version == 0x0310 ? WH_KMDF_MUTEX_REFUSED : WH_KMDF_MUTEX_NATIVE) ||
            WhKmdfLoaderMutexMode(version, 1, 1, 0) !=
                (version == 0x0310 ? WH_KMDF_MUTEX_REFUSED : WH_KMDF_MUTEX_NATIVE))
            return 0;
    }
    return WhKmdfHostDecision(WK_WDF_INVALID) == WH_KMDF_HOST_REFUSED &&
        WhKmdfHostDecision(WK_WDF_OFF) == WH_KMDF_HOST_OFF &&
        WhKmdfOwnCapability(1, 0, 0) == WH_KMDF_CAPABLE && WhKmdfOwnCapability(1, 1, 1) == WH_KMDF_CAPABLE &&
        WhKmdfOwnCapability(1, 1, 0) == WH_KMDF_NO_REGION && WhKmdfOwnCapability(0, 1, 1) == WH_KMDF_NO_DPC;
}

/* The per-processor flush's pure decisions (record 0101, NT 3.x
 * amendment, "Processors"): when it is wanted, the bind routine's name,
 * the self check, the verdict over the reports, the retry bound, the map
 * lookup and the refusal's cause. */
static int smpDecisions(void)
{
    WH600_SMP_REPORT r[32];
    unsigned failed = 99, i;
    unsigned long pcrs[32];
    memset(r, 0, sizeof(r));
    if (Wh600SmpWanted(0x0310, 0, 1) || !Wh600SmpWanted(0x0310, 0, 3) ||
        !Wh600SmpWanted(0x0350, 0, 0x80000001UL) || Wh600SmpWanted(0x0350, 1, 3) ||
        Wh600SmpWanted(0x0351, 0, 3) || Wh600SmpWanted(0x0400, 0, 3) || Wh600SmpWanted(0x0350, 0, 0))
        return 0;
    if (strcmp(Wh600SmpBindName(1), "ZwSetInformationThread") ||
        strcmp(Wh600SmpBindName(0), "NtSetInformationThread"))
        return 0;
    if (!Wh600SmpSelfValid(0xffdff000UL, 1, 0xffdff000UL) || Wh600SmpSelfValid(0xffdff000UL, 0, 0xffdff000UL) ||
        Wh600SmpSelfValid(0xffdff000UL, 1, 0xffdfe000UL) || Wh600SmpSelfValid(0, 1, 0))
        return 0;
    for (i = 0; i < 32; ++i) {
        r[i].Reported = 1;
        r[i].SelfValid = r[i].PriorityHeld = 1;
        r[i].Pcr = 0xff000000UL + i * 0x1000UL;
    }
    if (Wh600SmpVerdict(r, 0x8000000fUL, &failed) != WH600_SMP_VERIFIED ||
        Wh600SmpVerdict(r, 0, &failed) != WH600_SMP_UNWANTED)
        return 0;
    r[2].Reported = 0;
    if (Wh600SmpVerdict(r, 0xf, &failed) != WH600_SMP_TIMEOUT || failed != 2 ||
        Wh600SmpVerdict(r, 0xb, &failed) != WH600_SMP_VERIFIED)
        return 0;
    r[2].Reported = 1;
    r[1].BindStatus = -0x3fffffdeL;   /* STATUS_ACCESS_DENIED as a 32-bit NTSTATUS */
    if (Wh600SmpVerdict(r, 0xf, &failed) != WH600_SMP_BIND || failed != 1) return 0;
    r[1].BindStatus = 0;
    r[3].SelfValid = 0;
    if (Wh600SmpVerdict(r, 0xf, &failed) != WH600_SMP_SELF || failed != 3) return 0;
    r[3].SelfValid = 1;
    r[2].PriorityHeld = 0;
    if (Wh600SmpVerdict(r, 0xf, &failed) != WH600_SMP_PRIORITY || failed != 2) return 0;
    r[2].PriorityHeld = 1;
    r[31].Pcr = r[1].Pcr;
    if (Wh600SmpVerdict(r, 0x80000003UL, &failed) != WH600_SMP_DUPLICATE || failed != 31 ||
        Wh600SmpVerdict(r, 0x80000001UL, &failed) != WH600_SMP_VERIFIED)
        return 0;
    if (!Wh600SmpRetry(0) || !Wh600SmpRetry(WH600_SMP_RETRIES - 1) || Wh600SmpRetry(WH600_SMP_RETRIES))
        return 0;
    for (i = 0; i < 32; ++i) pcrs[i] = 0xff000000UL + i * 0x1000UL;
    if (Wh600SmpIndex(pcrs, 0x5, pcrs[2]) != 2 || Wh600SmpIndex(pcrs, 0x5, pcrs[1]) != -1 ||
        Wh600SmpIndex(pcrs, 0x80000000UL, pcrs[31]) != 31 || Wh600SmpIndex(pcrs, 0, pcrs[0]) != -1)
        return 0;
    if (!strstr(Wh600KmdfDpcCause(0, WH600_SMP_VERIFIED), "mask") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_BIND), "bind status") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_SELF), "self pointer") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_DUPLICATE), "duplicate processor") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_TIMEOUT), "timeout") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_CREATE), "not created") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_PRIORITY), "priority") ||
        !strstr(Wh600KmdfDpcCause(3, WH600_SMP_NO_ROUTINE), "routine"))
        return 0;
    return 1;
}

/* The own route's processor limit (record 0101, NT 3.x amendment,
 * "Processors"): a read mask, and the kernel's targeting (NT 3.51), one
 * processor, or on NT 3.1 and 3.50 the verified per-processor flush; the
 * library's lookup of the target routine. */
static int ownDpcLimit(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351 };
    unsigned i;
    unsigned short text[WH_KMDF_STATE_CHARS];
    static const unsigned short refused[] = { 'r','e','f','u','s','e','d',' ','0','x',
        'c','0','0','0','0','0','b','b',0 };
    if (!smpDecisions()) return 0;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        int native = versions[i] == 0x0351;
        if (!Wh600KmdfOwnEligible(versions[i], native, 1, 0) ||
            Wh600KmdfOwnEligible(versions[i], native, 3, 0) != native ||
            !Wh600KmdfOwnEligible(versions[i], native, 3, 1) ||
            Wh600KmdfOwnEligible(versions[i], native, 0, 0) ||
            Wh600KmdfOwnEligible(versions[i], native, 0, 1))
            return 0;
    }
    if (!Wh600KmdfOwnEligible(0x0400, 0, 0, 0) || !Wh600KmdfOwnEligible(0x0400, 1, 3, 0))
        return 0;
    if (Wh600KmdfTargetAnswer(1, 3) != WH600_TARGET_NATIVE ||
        Wh600KmdfTargetAnswer(1, 0) != WH600_TARGET_NATIVE ||
        Wh600KmdfTargetAnswer(0, 1) != WH600_TARGET_HOST ||
        Wh600KmdfTargetAnswer(0, 0x80000000UL) != WH600_TARGET_HOST ||
        Wh600KmdfTargetAnswer(0, 3) != WH600_TARGET_NONE ||
        Wh600KmdfTargetAnswer(0, 0) != WH600_TARGET_NONE)
        return 0;
    if (WhKmdfStateText(WhKmdfHostDecision(WK_WDF_INVALID), 0xc00000bbUL, text) != WH_KMDF_STATE_CHARS ||
        memcmp(text, refused, sizeof(refused)) ||
        WhKmdfStateText(WH_KMDF_HOST_FAILED, 0xc0000428UL, text) != WH_KMDF_STATE_CHARS - 1 ||
        text[0] != 'f' || text[9] != 'c' || text[15] != '2' || text[16] != '8' || text[17] ||
        WhKmdfStateText(WH_KMDF_HOST_NO_PROCESSORS, 0xc00000bbUL, text) != WH_KMDF_STATE_CHARS ||
        text[8] != 'p' || text[17] != 's' || text[18] ||
        WhKmdfStateText(WH_KMDF_HOST_NO_REGION, 0, text) != 15 || text[8] != 'r' || text[14] ||
        WhKmdfStateText(WhKmdfHostDecision(WK_WDF_OWN), 0, text) != 4 || text[0] != 'o' || text[3] ||
        WhKmdfStateText(WhKmdfHostDecision(WK_WDF_OFF), 0, text) != 4 || text[1] != 'f')
        return 0;
    return 1;
}

int main(void)
{
    unsigned long stackHash = 0x12345678UL;
    unsigned serviceFailures = kmdfServiceSelection();

    printf("hwdm600: KMDF counted service selection: %u failures\n", serviceFailures);
    if (serviceFailures) return 1;
    if (!bugCheckReasons()) {
        puts("hwdm600: reason callback bookkeeping failed");
        return 1;
    }
    puts("hwdm600: reason callback bookkeeping passed");
    if (!affinitySetterSelection()) {
        puts("hwdm600: affinity setter selection failed");
        return 1;
    }
    if (!below600VersionLookups()) {
        puts("hwdm600: runtime and static RtlGetVersion providers failed");
        return 1;
    }
    if (!legacyRuntimeLookups()) {
        puts("hwdm600: legacy run-time import lookup failed");
        return 1;
    }
    if (!priorityHintRequiresNativeIrp()) {
        puts("hwdm600: unsafe legacy IRP priority hint export");
        return 1;
    }
    if (!notificationRundown()) {
        puts("hwdm600: PnP notification admission or rundown failed");
        return 1;
    }
    puts("hwdm600: IRP priority hint exports and PnP notification rundown passed");
    if (!extendedWorkLifetime()) {
        puts("hwdm600: driver-object work item lifetime failed");
        return 1;
    }
    if (!completionLifetime()) {
        puts("hwdm600: completion lifetime or invocation flags failed");
        return 1;
    }
    if (Wh600ProcessorCount(0) || Wh600ProcessorCount(1) != 1 ||
        Wh600ProcessorCount(0x80000005UL) != 3 || Wh600ProcessorCount(0xffffffffUL) != 32) {
        puts("hwdm600: processor mask count failed");
        return 1;
    }
    if (Wh600ConnectMode(WH600_CONNECT_FULL, 0) != WH600_CONNECT_FULL ||
        Wh600ConnectMode(WH600_CONNECT_GROUP, 0) != WH600_CONNECT_FULL ||
        Wh600ConnectMode(WH600_CONNECT_LINE, 0) != WH600_CONNECT_LINE ||
        Wh600ConnectMode(WH600_CONNECT_MESSAGE, 0) != 0 ||
        Wh600ConnectMode(WH600_CONNECT_MESSAGE, 1) != WH600_CONNECT_MESSAGE ||
        Wh600ConnectMode(0, 1) != 0 || Wh600ConnectMode(5, 1) != 0) {
        puts("hwdm600: interrupt connection mode failed");
        return 1;
    }
    if (Wh600GroupMask(0, 0x80000005UL) != 0x80000005UL || Wh600GroupMask(1, 1) ||
        Wh600GroupMask(0xffff, 1) || Wh600ProcessorBit(31) != 0x80000000UL ||
        Wh600ProcessorBit(32) || Wh600ProcessorBit((unsigned)-1) ||
        !Wh600ValidProcessor(0, 31, 0x80000005UL) || Wh600ValidProcessor(0, 1, 0x80000005UL) ||
        Wh600ValidProcessor(1, 0, 1)) {
        puts("hwdm600: group mask or processor index failed");
        return 1;
    }
    if (!versionConditions()) {
        puts("hwdm600: version conditions failed");
        return 1;
    }
    if (!runtimeLookups()) {
        puts("hwdm600: run-time lookups failed");
        return 1;
    }
    if (!propertyOptions()) {
        puts("hwdm600: property locale or flags failed");
        return 1;
    }
    if (!versionMetadata()) {
        puts("hwdm600: service pack or product type failed");
        return 1;
    }
    if (Wh600KmdfImportAllowed(0, 1, 1, 0) || Wh600KmdfImportAllowed(0, 1, 0, 1) ||
        Wh600KmdfImportAllowed(1, 1, 0, 0) || Wh600KmdfImportAllowed(1, 1, 0, 2) ||
        Wh600KmdfImportAllowed(1, 1, 3, 0) || Wh600KmdfImportAllowed(1, 1, 0x80000001UL, 0) ||
        !Wh600KmdfImportAllowed(1, 1, 0, 1) || !Wh600KmdfImportAllowed(1, 1, 1, 0) ||
        !Wh600KmdfImportAllowed(1, 1, 0x80000000UL, 0)) {
        puts("hwdm600: KMDF DPC fallback needs a verified library and one active processor");
        return 1;
    }
    if (Wh600KmdfImportAllowed(0, 0, 0, 0) || Wh600KmdfImportAllowed(0, 0, 1, 0) ||
        !Wh600KmdfImportAllowed(1, 0, 0, 0) || !Wh600KmdfImportAllowed(1, 0, 3, 0)) {
        puts("hwdm600: KMDF shutdown fallback needs a verified library");
        return 1;
    }
    if (WhKmdfEmptyStackCapture(&stackHash) != 0 || stackHash != 0 ||
        WhKmdfEmptyStackCapture(NULL) != 0) {
        puts("hwdm600: KMDF tag tracker stack fallback failed");
        return 1;
    }
    if (!kmdfCapturedRoutes()) {
        puts("hwdm600: KMDF boot route capture failed");
        return 1;
    }
    if (!ownDpcLimit()) {
        puts("hwdm600: own KMDF route processor limit failed");
        return 1;
    }
    puts("hwdm600: KMDF boot routes and private DPC, shutdown and stack fallbacks passed");
    if (!interfaceReferenceKeys()) {
        puts("hwdm600: counted interface reference keys failed");
        return 1;
    }
    if (!apcLocks()) {
        puts("hwdm600: APC lock selection or NT 3.1 nesting failed");
        return 1;
    }
    if (!interfaceApcLock() || !interfaceReservedValues()) {
        puts("hwdm600: interface lock admission or reserved values failed");
        return 1;
    }
    if (!restrictedExports()) {
        puts("hwdm600: conditional exports failed");
        return 1;
    }
    if (Wh600CanTryQueue(0) || !Wh600CanTryQueue(1)) {
        puts("hwdm600: work admitted without a reserved worker");
        return 1;
    }
    puts("hwdm600: APC locks, conditional exports, and worker admission passed");
    puts("hwdm600: processor masks, interrupt modes, version conditions and metadata, property options, run-time lookups, and KMDF service selection passed");
    return 0;
}
