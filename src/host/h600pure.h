/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_600_PURE_H
#define WH_600_PURE_H

#include "../kernel/wdxpversion.h"
#include "../include/wkwdfroute.h"

#define WH_KMDF_PATH_CAPACITY 260

static __inline unsigned short Wh600FoldServiceChar(unsigned short c)
{
    return c >= 'a' && c <= 'z' ? (unsigned short)(c - ('a' - 'A')) : c;
}

static __inline int Wh600ServiceMatches(const unsigned short *service, unsigned length,
    const unsigned short *value, unsigned chars, unsigned short (*fold)(unsigned short))
{
    unsigned i;
    if (!length || !value) return 0;
    if (chars != length) return 0;
    for (i = 0; i < length; ++i)
        if (fold(service[i]) != fold(value[i])) return 0;
    return 1;
}

static __inline int WhKmdfCapturedRoute(unsigned version, int succeeded, int route)
{
    if (!succeeded) return WK_WDF_INVALID;
    if (version < 0x0400 && route != WK_WDF_OWN) return WK_WDF_MICROSOFT;
    return route;
}

static __inline int WhKmdfOwnLoaderNeedsEvent(unsigned version, int ownLoader)
{
    return version == 0x0310 && ownLoader;
}

static __inline unsigned short WhKmdfEmptyStackCapture(unsigned long *hash)
{
    if (hash) *hash = 0;
    return 0;
}

/* A DPC destination can be implicit only when there is exactly one. */
static __inline int Wh600KmdfImportAllowed(int verified, int targetsDpc,
    unsigned long active, int processorCount)
{
    return verified && (!targetsDpc || (active ? !(active & (active - 1)) : processorCount == 1));
}

/* The host owns the metadata and state at the root of each interface entry. */
static __inline int WhInterfaceReservedValue(const unsigned short *name, unsigned chars,
    unsigned depth, unsigned short (*fold)(unsigned short))
{
    static const char *const reserved[] = {
        "CATEGORY", "CATEGORYGUID", "PATH", "TARGET", "DRIVER", "ENABLED",
        "REFERENCE", "PROPERTYINSTANCE"
    };
    unsigned i, j;
    if (depth) return 0;
    for (i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        const char *value = reserved[i];
        for (j = 0; j < chars && value[j] && fold(name[j]) == (unsigned short)value[j]; ++j) ;
        if (j == chars && !value[j]) return 1;
    }
    return 0;
}

/* AddReg names an interface by a literal registry key component. */
#define WH600_REFERENCE_MAX 255u

/* REG_SZ includes its terminator. The 6.00 buffer also has space for
 * a defensive terminator after the returned bytes. */
static __inline unsigned Wh600InterfaceReadBytes(int level600, unsigned maxTarget,
    unsigned legacyBytes)
{
    return level600 ? maxTarget * 2u : legacyBytes;
}
#define WH600_REFERENCE_PART 63u
#define WH600_REFERENCE_KEY_CHARS (1 + 4 * WH600_REFERENCE_PART + 1)

static __inline int Wh600ReferenceValid(const unsigned short *reference, unsigned chars)
{
    unsigned i;
    if (chars > WH600_REFERENCE_MAX || (chars && !reference)) return 0;
    for (i = 0; i < chars; ++i)
        if (!reference[i] || reference[i] == '\\' || reference[i] == '/') return 0;
    return 1;
}

/* Registry key names fold case. Encode every code unit and mark intermediate
 * keys so a long reference cannot reuse a shorter reference's leaf. */
static __inline unsigned Wh600ReferenceKeyPart(const unsigned short *reference, unsigned chars,
    unsigned short *key)
{
    static const char digits[] = "0123456789ABCDEF";
    unsigned i, j, out = 0, part = chars;
    if (part > WH600_REFERENCE_PART) {
        key[out++] = '+';
        part = WH600_REFERENCE_PART;
    } else if (!part) key[out++] = '-';
    for (i = 0; i < part; ++i)
        for (j = 0; j < 4; ++j)
            key[out++] = digits[(reference[i] >> (12 - j * 4)) & 15];
    key[out] = 0;
    return part;
}

enum {
    WH600_AFFINITY_NO_SETTER, WH600_AFFINITY_SET_THREAD
};

/* NT 4.0's KeSetAffinityThread can bugcheck for a mask outside the
 * process affinity. Only System is trusted to cover the active mask. */
static __inline int Wh600AffinitySetter(int haveSetter, int systemProcess)
{
    if (haveSetter && systemProcess) return WH600_AFFINITY_SET_THREAD;
    return WH600_AFFINITY_NO_SETTER;
}

/* WDK 7.1 wdm.h defines 32 affinity bits on x86. */
static __inline unsigned long Wh600GroupMask(unsigned group, unsigned long active)
{
    return group == 0 ? active : 0;
}

static __inline unsigned long Wh600ProcessorBit(unsigned index)
{
    return index < 32 ? 1UL << index : 0;
}

static __inline int Wh600ValidProcessor(unsigned group, unsigned index, unsigned long active)
{
    return (Wh600GroupMask(group, active) & Wh600ProcessorBit(index)) != 0;
}

/* NT 3.1's verified field supplies only the missing normal APC enter.
 * Without a matching leave, neither form can be used. */
enum {
    WH600_APC_UNAVAILABLE, WH600_APC_CRITICAL, WH600_APC_NT31, WH600_APC_RAISE
};

static __inline int Wh600LockApcMode(int passive, int enter, int leave, unsigned offset)
{
    if (!passive) return WH600_APC_RAISE;
    if (!leave) return WH600_APC_UNAVAILABLE;
    if (enter) return WH600_APC_CRITICAL;
    return offset ? WH600_APC_NT31 : WH600_APC_UNAVAILABLE;
}

#define WH_INTERFACE_REENTER (-1)

static __inline int WhInterfaceAcquireMode(int mode, const void *owner, const void *thread)
{
    return owner == thread ? WH_INTERFACE_REENTER : mode;
}

static __inline unsigned Wh600EnterApcCount(unsigned count)
{
    return count - 1U;
}

static __inline unsigned long Wh600FlushMask(unsigned long active, int canTarget)
{
    return canTarget || !(active & (active - 1)) ? active : 0;
}

static __inline int Wh600CanTryQueue(int workerReserved)
{
    return workerReserved != 0;
}

typedef struct WH600_NOTIFY_CALL {
    struct WH600_NOTIFY_CALL *Next;
    const void *Thread;
} WH600_NOTIFY_CALL;

static __inline int Wh600NotifyMayEnter(int removed)
{
    return !removed;
}

enum {
    WH600_NOTIFY_SETTLE, WH600_NOTIFY_DEFER, WH600_NOTIFY_WAIT
};

static __inline int Wh600NotifyOthersRemain(const WH600_NOTIFY_CALL *active, const void *thread)
{
    for (; active; active = active->Next)
        if (active->Thread != thread) return 1;
    return 0;
}

/* A self-removing thread waits only for other threads. Its own calls
 * still have to leave before the record can be reclaimed. */
static __inline int Wh600NotifyRemoval(const WH600_NOTIFY_CALL *active, const void *thread)
{
    if (Wh600NotifyOthersRemain(active, thread)) return WH600_NOTIFY_WAIT;
    return active ? WH600_NOTIFY_DEFER : WH600_NOTIFY_SETTLE;
}

static __inline int Wh600NotifyCanReclaim(int removed, unsigned long holds,
    const WH600_NOTIFY_CALL *active)
{
    return removed && !holds && !active;
}

enum {
    WH600_UNRESTRICTED, WH600_NATIVE_ONLY, WH600_DPC_FLUSH, WH600_PROPERTY_LOCK,
    WH600_PNP_UNREGISTER, WH600_NODE_AFFINITY, WH600_NATIVE_FIRST,
    WH600_RESOURCE_REGION, WH600_RESOURCE_OWNER, WH600_IO_SPACE, WH600_LEGACY_NT
};

static __inline int Wh600ExportRequirement(const char *name)
{
    static const struct { const char *Name; int Requirement; } restricted[] = {
        { "KeEnterGuardedRegion", WH600_NATIVE_ONLY },
        { "KeLeaveGuardedRegion", WH600_NATIVE_ONLY },
        { "KeAreAllApcsDisabled", WH600_NATIVE_ONLY },
        { "KeInitializeGuardedMutex", WH600_NATIVE_FIRST },
        { "KeAcquireGuardedMutex", WH600_NATIVE_FIRST },
        { "KeReleaseGuardedMutex", WH600_NATIVE_FIRST },
        { "KeTryToAcquireGuardedMutex", WH600_NATIVE_FIRST },
        { "KeAcquireGuardedMutexUnsafe", WH600_NATIVE_ONLY },
        { "KeReleaseGuardedMutexUnsafe", WH600_NATIVE_ONLY },
        { "ObDereferenceObjectDeferDelete", WH600_NATIVE_ONLY },
        /* Native completion can recycle an IRP without passing through
         * the host, so a side table cannot track its lifetime. */
        { "IoGetIoPriorityHint", WH600_NATIVE_ONLY },
        { "IoSetIoPriorityHint", WH600_NATIVE_ONLY },
        { "IoUnregisterPlugPlayNotificationEx", WH600_PNP_UNREGISTER },
        { "KeFlushQueuedDpcs", WH600_DPC_FLUSH },
        { "IoGetDevicePropertyData", WH600_PROPERTY_LOCK },
        { "IoSetDevicePropertyData", WH600_PROPERTY_LOCK },
        { "IoGetDeviceInterfacePropertyData", WH600_PROPERTY_LOCK },
        { "IoSetDeviceInterfacePropertyData", WH600_PROPERTY_LOCK },
        { "KeQueryNodeActiveAffinity", WH600_NODE_AFFINITY },
        { "RtlUTF8ToUnicodeN", WH600_NATIVE_FIRST },
        { "RtlUnicodeToUTF8N", WH600_NATIVE_FIRST },
        { "RtlCmEncodeMemIoResource", WH600_NATIVE_FIRST },
        { "RtlCmDecodeMemIoResource", WH600_NATIVE_FIRST },
        { "RtlIoEncodeMemIoResource", WH600_NATIVE_FIRST },
        { "RtlIoDecodeMemIoResource", WH600_NATIVE_FIRST },
        { "RtlFindClosestEncodableLength", WH600_NATIVE_FIRST },
        { "FirstEntrySList", WH600_NATIVE_FIRST },
        { "ExEnterCriticalRegionAndAcquireResourceExclusive", WH600_RESOURCE_REGION },
        { "ExEnterCriticalRegionAndAcquireResourceShared", WH600_RESOURCE_REGION },
        { "ExSetResourceOwnerPointerEx", WH600_RESOURCE_OWNER },
        { "ExInitializeRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "ExSizeOfRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "MmAllocateContiguousMemorySpecifyCacheNode", WH600_LEGACY_NT },
        { "MmIsIoSpaceActive", WH600_IO_SPACE },
        { "IoCheckShareAccessEx", WH600_LEGACY_NT },
        { "IoSetShareAccessEx", WH600_LEGACY_NT },
        { "DbgSetDebugPrintCallback", WH600_LEGACY_NT },
        { "ExReleaseResourceAndLeaveCriticalRegion", WH600_RESOURCE_REGION },
    };
    unsigned i;
    for (i = 0; i < sizeof(restricted) / sizeof(restricted[0]); ++i) {
        const char *a = restricted[i].Name, *b = name;
        while (*a && *a == *b) ++a, ++b;
        if (!*a && !*b) return restricted[i].Requirement;
    }
    return WH600_UNRESTRICTED;
}

static __inline int Wh600PrefersNative(int requirement)
{
    return requirement == WH600_NATIVE_FIRST || requirement == WH600_NATIVE_ONLY ||
        requirement == WH600_DPC_FLUSH || requirement == WH600_PNP_UNREGISTER ||
        requirement == WH600_RESOURCE_REGION || requirement == WH600_RESOURCE_OWNER ||
        requirement == WH600_IO_SPACE || requirement == WH600_LEGACY_NT;
}

static __inline int Wh600MaySupplyExport(int capability, unsigned long flushMask, int propertyMode)
{
    switch (capability) {
    case WH600_UNRESTRICTED:
    case WH600_NATIVE_FIRST:
    case WH600_PNP_UNREGISTER: return 1;
    case WH600_DPC_FLUSH: return flushMask != 0;
    case WH600_PROPERTY_LOCK: return propertyMode != WH600_APC_UNAVAILABLE;
    default: return 0;
    }
}

typedef void *(*WH600_FIND_EXPORT)(const char *name, int level600);

/* KMDF's other two probes, IoCreateDeviceSecure and KeSetCoalescableTimer,
 * are absent so the framework selects its Windows 2000 paths. */
#define WH600_KMDF_EXPORTS(E) \
    E(IoConnectInterruptEx, ioConnectInterruptEx) \
    E(IoDisconnectInterruptEx, ioDisconnectInterruptEx) \
    E(IoSetCompletionRoutineEx, ioSetCompletionRoutineEx) \
    E(KeGetCurrentProcessorNumberEx, keGetCurrentProcessorNumberEx) \
    E(KeQueryActiveGroupCount, keQueryActiveGroupCount) \
    E(RtlGetVersion, WhRtlGetVersion600) \
    E(PoGetSystemWake, poGetSystemWake)

/* The opt-in tables have the same precedence for imports and lookups. */
static __inline void *Wh600LookupRoutine(const char *name, int approximate, int level600,
                                         WH600_FIND_EXPORT find)
{
    void *address;
    if (approximate && (address = find(name, 0)) != 0) return address;
    return level600 ? find(name, 1) : 0;
}

enum {
    WH600_VERSION_NONE, WH600_VERSION_XP, WH600_VERSION_EXTENDED
};

static __inline int Wh600VersionFallback(int level600, int approximate)
{
    if (level600) return WH600_VERSION_EXTENDED;
    return approximate ? WH600_VERSION_XP : WH600_VERSION_NONE;
}

typedef void *(*WH600_FIND_ROUTINE)(const char *name);

static __inline void *Wh600RuntimeLookup(const char *name, int level600,
    WH600_FIND_ROUTINE base, WH600_FIND_ROUTINE opted)
{
    void *address = base(name);
    return address || !level600 ? address : opted(name);
}

/* An extended work item can carry a hosted DRIVER_OBJECT while its
 * callback belongs to a different image, such as the framework. */
static __inline void *Wh600WorkOwnerObject(int extended, void *object)
{
    return extended ? object : 0;
}

static __inline void *Wh600WorkDriverObject(int device, void *object, void *deviceDriver)
{
    return device ? deviceDriver : object;
}

/* Image detachment under the owner lock closes admission. DriverUnload
 * can queue work before then, and freeDriverImage sees the new hold. */
static __inline int Wh600CanHoldObjectOwner(int mapped, int retiring, int unloadWork)
{
    return mapped && (!retiring || unloadWork);
}

static __inline int Wh600InvokeCompletion(int succeeded, int cancelled,
    int onSuccess, int onError, int onCancel)
{
    return (succeeded ? onSuccess : onError) || (cancelled && onCancel);
}

/* VER_* selectors and three-bit condition codes, WDK 7.1 wdm.h. */
enum {
    WH600_MINOR = 0, WH600_MAJOR, WH600_BUILD, WH600_PLATFORM,
    WH600_SP_MINOR, WH600_SP_MAJOR, WH600_SUITE, WH600_PRODUCT,
    WH600_VERSION_FIELDS
};

static __inline void Wh600VersionFields(const WK_XP_VERSION_EX *version, unsigned *field)
{
    field[WH600_MINOR] = version->Basic.Minor;
    field[WH600_MAJOR] = version->Basic.Major;
    field[WH600_BUILD] = version->Basic.Build;
    field[WH600_PLATFORM] = version->Basic.Platform;
    field[WH600_SP_MINOR] = version->ServicePackMinor;
    field[WH600_SP_MAJOR] = version->ServicePackMajor;
    field[WH600_SUITE] = version->SuiteMask;
    field[WH600_PRODUCT] = version->ProductType;
}

static __inline int Wh600VersionMatches(unsigned actual, unsigned wanted, unsigned op)
{
    switch (op) {
    case 1: return actual == wanted;
    case 2: return actual > wanted;
    case 3: return actual >= wanted;
    case 4: return actual < wanted;
    case 5: return actual <= wanted;
    case 6: return (actual & wanted) == wanted;      /* VER_AND */
    case 7: return !wanted || (actual & wanted);     /* VER_OR, empty suite succeeds */
    }
    return 0;
}

static __inline int Wh600VerifyVersion(const WK_XP_VERSION_EX *current, const WK_XP_VERSION_EX *wanted,
                                       unsigned types, WK_XP_CONDITIONS mask)
{
    static const unsigned hierarchy[] = { WH600_MAJOR, WH600_MINOR, WH600_SP_MAJOR, WH600_SP_MINOR };
    unsigned have[WH600_VERSION_FIELDS], want[WH600_VERSION_FIELDS], op[WH600_VERSION_FIELDS];
    unsigned i, field, bound = 1;
    const int invalid = (int)0xc000000dU, mismatch = (int)0xc0000059U;
    const unsigned hierarchical = (1U << WH600_MAJOR) | (1U << WH600_MINOR) |
                                  (1U << WH600_SP_MAJOR) | (1U << WH600_SP_MINOR);

    if (!wanted || wanted->Basic.Size != sizeof(*wanted) || !types || (types & ~0xffU))
        return invalid;
    Wh600VersionFields(current, have);
    Wh600VersionFields(wanted, want);
    for (i = 0; i < WH600_VERSION_FIELDS; ++i) {
        op[i] = ((unsigned)mask >> (3 * i)) & 7;
        if (!(types & (1U << i))) continue;
        if (i == WH600_SUITE ? op[i] < 6 : !op[i] || op[i] > 5) return invalid;
    }
    /* A higher bound governs lower fields once a directional test starts. */
    for (i = 0; i < sizeof(hierarchy) / sizeof(hierarchy[0]); ++i) {
        field = hierarchy[i];
        if (!(types & (1U << field))) continue;
        if (bound == 1) bound = op[field];
        if (have[field] != want[field]) {
            if (!Wh600VersionMatches(have[field], want[field], bound)) return mismatch;
            bound = 1;
            break;
        }
    }
    if (bound == 2 || bound == 4) return mismatch;
    for (i = 0; i < WH600_VERSION_FIELDS; ++i)
        if ((types & ~hierarchical & (1U << i)) && !Wh600VersionMatches(have[i], want[i], op[i]))
            return mismatch;
    return 0;
}

static __inline unsigned Wh600ProcessorCount(unsigned long mask)
{
    unsigned count = 0;
    while (mask) {
        mask &= mask - 1;
        ++count;
    }
    return count;
}

enum {
    WH600_CONNECT_FULL = 1, WH600_CONNECT_LINE = 2,
    WH600_CONNECT_MESSAGE = 3, WH600_CONNECT_GROUP = 4
};

static __inline unsigned Wh600ConnectMode(unsigned version, int haveFallback)
{
    switch (version) {
    case WH600_CONNECT_FULL:
    case WH600_CONNECT_GROUP: return WH600_CONNECT_FULL;
    case WH600_CONNECT_LINE: return WH600_CONNECT_LINE;
    case WH600_CONNECT_MESSAGE: return haveFallback ? WH600_CONNECT_MESSAGE : 0;
    default: return 0;
    }
}

/* WDK 7.1 wdm.h, winnt.h and devpropdef.h. */
#define WH600_PROPERTY_PERSISTENT 1U
#define WH600_PROPERTY_UINT32 7U
#define WH600_PROPERTY_GUID 13U
#define WH600_PROPERTY_STRING 18U
#define WH600_PROPERTY_STRING_LIST (WH600_PROPERTY_STRING | 0x2000U)

static __inline int Wh600PropertyOptions(unsigned lcid, unsigned flags, int writing)
{
    return !(lcid & 0xfff00000U) && lcid != 0x400 && lcid != 0x800 &&
        lcid != 0xc00 && lcid != 0x1000 && lcid != 0x1400 &&
        !(flags & ~(writing ? WH600_PROPERTY_PERSISTENT : 0U));
}

static __inline int Wh600WideEqualsAscii(const unsigned short *left, const char *right)
{
    for (;;) {
        unsigned a = *left++, b = (unsigned char)*right++;
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return 0;
        if (!a) return 1;
    }
}

static __inline unsigned Wh600ProductType(const unsigned short *text)
{
    if (Wh600WideEqualsAscii(text, "WinNT")) return 1;
    if (Wh600WideEqualsAscii(text, "LanmanNT")) return 2;
    if (Wh600WideEqualsAscii(text, "ServerNT")) return 3;
    return 0;
}

static __inline void Wh600ServicePack(const unsigned short *text, unsigned short *major,
                                      unsigned short *minor)
{
    static const char prefix[] = "Service Pack ";
    unsigned i, number = 0;
    *major = *minor = 0;
    for (i = 0; prefix[i]; ++i)
        if (*text++ != (unsigned char)prefix[i]) return;
    while (*text >= '0' && *text <= '9') {
        number = 10 * number + *text++ - '0';
        if (number > 0xffff) return;
    }
    *major = (unsigned short)number;
    number = 0;
    if (*text == '.') {
        ++text;
        while (*text >= '0' && *text <= '9') {
            number = 10 * number + *text++ - '0';
            if (number > 0xffff) return;
        }
        *minor = (unsigned short)number;
    }
}

#endif
