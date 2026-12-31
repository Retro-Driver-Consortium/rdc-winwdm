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

static __inline int WhKmdfOwnLoaderNeedsRegion(unsigned version, int ownLoader)
{
    return version == 0x0310 && ownLoader;
}

/* The decision WDMHOST writes as Host\State under the route root (record
 * 0101, amendment for NT 3.1 to 3.51, "Capture and the host's decision"):
 * the route it binds, off (NT 4.0's capture alone gives it), refused with
 * the capability missing (processors, region) or the capture's status, or
 * failed (the verified own loader or framework library failed later). */
enum { WH_KMDF_HOST_OWN, WH_KMDF_HOST_MICROSOFT, WH_KMDF_HOST_OFF, WH_KMDF_HOST_REFUSED,
       WH_KMDF_HOST_FAILED, WH_KMDF_HOST_NO_PROCESSORS, WH_KMDF_HOST_NO_REGION };

static __inline int WhKmdfHostDecision(int route)
{
    return route == WK_WDF_OWN ? WH_KMDF_HOST_OWN :
        route == WK_WDF_MICROSOFT ? WH_KMDF_HOST_MICROSOFT :
        route == WK_WDF_OFF ? WH_KMDF_HOST_OFF : WH_KMDF_HOST_REFUSED;
}

/* The host's own volatile key beside the route key, where an NT 3.x start
 * without the route key writes State "unconfigured" (hkmdfroute.c). */
#define WH_KMDF_MARKER_ROOT L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkWdfHost"

/* "refused processors", or "refused 0x" and eight lower-case hexadecimal
 * digits, terminated. */
#define WH_KMDF_STATE_CHARS 19u

/* The State text of a decision (WH_KMDF_HOST_*) into
 * text[WH_KMDF_STATE_CHARS]; returns its characters with the terminator. */
static __inline unsigned WhKmdfStateText(int decision, unsigned long status, unsigned short *text)
{
    static const char *const names[] = { "own", "microsoft", "off", "refused 0x", "failed 0x",
                                         "refused processors", "refused region" };
    static const char digits[] = "0123456789abcdef";
    const char *name = names[decision];
    unsigned n = 0, i;
    while (name[n]) {
        text[n] = (unsigned short)(unsigned char)name[n];
        ++n;
    }
    if (decision == WH_KMDF_HOST_REFUSED || decision == WH_KMDF_HOST_FAILED)
        for (i = 0; i < 8; ++i)
            text[n++] = (unsigned short)digits[(status >> (28 - 4 * i)) & 0xf];
    text[n++] = 0;
    return n;
}

/* What the own route needs of the host once its start is done: the
 * eligibility of its DPC names (Wh600KmdfOwnEligible) and, on NT 3.1, the
 * verified critical region for the loader's mutex. */
enum { WH_KMDF_CAPABLE, WH_KMDF_NO_DPC, WH_KMDF_NO_REGION };

static __inline int WhKmdfOwnCapability(int dpcEligible, int needsRegion, int regionReady)
{
    if (!dpcEligible) return WH_KMDF_NO_DPC;
    return needsRegion && !regionReady ? WH_KMDF_NO_REGION : WH_KMDF_CAPABLE;
}

/* NT 3.1's own loader: the host's mutex (record 0200) serves it only with a
 * verified region pair, since the mutex alone gives no APC exclusion (same
 * amendment, "NT 3.1's mutex"). */
enum { WH_KMDF_MUTEX_NATIVE, WH_KMDF_MUTEX_HOSTED, WH_KMDF_MUTEX_REFUSED };

static __inline int WhKmdfLoaderMutexMode(unsigned version, int ownLoader, int enterVerified,
    int leave)
{
    if (!WhKmdfOwnLoaderNeedsRegion(version, ownLoader)) return WH_KMDF_MUTEX_NATIVE;
    return enterVerified && leave ? WH_KMDF_MUTEX_HOSTED : WH_KMDF_MUTEX_REFUSED;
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

/* The per-processor flush of NT 3.1 and 3.50 (record 0101, NT 3.x
 * amendment, "Processors"). Neither multiprocessor kernel exports
 * KeSetTargetProcessorDpc, and their KDPC has no processor number, so a
 * marker DPC can only go to the queue of the processor that inserts it. With
 * more than one active processor of a read mask, the host starts one system
 * thread per active processor, each bound by itself to its processor's bit;
 * a thread inserts its processor's marker. */
static __inline int Wh600SmpWanted(unsigned version, int nativeTarget, unsigned long active)
{
    return version < 0x0351 && !nativeTarget && active && (active & (active - 1)) != 0;
}

/* The thread-binding service: ZwSetInformationThread where the kernel
 * exports it (NT 3.50), else NtSetInformationThread, NT 3.1's only form,
 * called from the host's system thread, whose previous mode is kernel mode. */
static __inline const char *Wh600SmpBindName(int haveZw)
{
    return haveZw ? "ZwSetInformationThread" : "NtSetInformationThread";
}

/* The x86 PCR's self pointer (NT 4.0 DDK, KPCR.SelfPcr, offset 1Ch), as
 * read through fs at DISPATCH_LEVEL: p, and the dword at p + 1Ch. */
#define WH600_PCR_SELF 0x1cu

static __inline int Wh600SmpSelfValid(unsigned long p, int readable, unsigned long atSelf)
{
    return p != 0 && readable && atSelf == p;
}

/* What one bound thread reported at the host's start. */
typedef struct {
    int Reported;
    long BindStatus;
    int SelfValid;
    unsigned long Pcr;
    int PriorityHeld;
} WH600_SMP_REPORT;

/* The per-processor flush's state: not wanted, verified, or the check
 * that failed (each logged by name). */
enum {
    WH600_SMP_UNWANTED, WH600_SMP_VERIFIED, WH600_SMP_NO_ROUTINE, WH600_SMP_CREATE,
    WH600_SMP_BIND, WH600_SMP_SELF, WH600_SMP_DUPLICATE, WH600_SMP_TIMEOUT,
    WH600_SMP_PRIORITY
};

/* The flush threads' priority, the highest there is (HIGH_PRIORITY): a
 * driver's own realtime thread that waits for the flush without blocking,
 * or merely runs, must not keep a flush thread off its processor. */
#define WH600_SMP_THREAD_PRIORITY 31

/* The verdict over every active processor's report, in processor order:
 * a report missing (timeout), a failed bind, a failed self check, a
 * priority not taken, then a
 * PCR another processor also reported (duplicate). *failed is the first
 * processor that failed. Verified only with every report present, every
 * bind, self check and priority true and N distinct PCRs for N active processors. */
static __inline int Wh600SmpVerdict(const WH600_SMP_REPORT *reports, unsigned long active,
    unsigned *failed)
{
    unsigned i, j;
    *failed = 0;
    if (!active) return WH600_SMP_UNWANTED;
    for (i = 0; i < 32; ++i) {
        if (!(active & (1UL << i))) continue;
        *failed = i;
        if (!reports[i].Reported) return WH600_SMP_TIMEOUT;
        if (reports[i].BindStatus < 0) return WH600_SMP_BIND;
        if (!reports[i].SelfValid) return WH600_SMP_SELF;
        if (!reports[i].PriorityHeld) return WH600_SMP_PRIORITY;
    }
    for (i = 0; i < 32; ++i) {
        if (!(active & (1UL << i))) continue;
        for (j = 0; j < i; ++j)
            if ((active & (1UL << j)) && reports[j].Pcr == reports[i].Pcr) {
                *failed = i;
                return WH600_SMP_DUPLICATE;
            }
    }
    return WH600_SMP_VERIFIED;
}

/* A flush thread's re-check before it inserts its marker: one look, then
 * WH600_SMP_RETRIES quiet retries, each after the shortest delay; after
 * them it logs and binds itself again before each of WH600_SMP_REBINDS
 * further looks. Then the system stops: the caller cannot be let go without
 * the marker (KeFlushQueuedDpcs has no failure to return, and the caller
 * would free what a queued DPC still uses), and waiting on would hang it
 * with the flush lock held, for no reason anybody could see. */
#define WH600_SMP_RETRIES 16u
#define WH600_SMP_REBINDS 4096u

static __inline int Wh600SmpRetry(unsigned tries)
{
    return tries < WH600_SMP_RETRIES;
}

static __inline int Wh600SmpStop(unsigned tries)
{
    return tries >= WH600_SMP_RETRIES + WH600_SMP_REBINDS;
}

/* The bounded wait of the host's start for every thread's report. */
#define WH600_SMP_START_MS 5000u

/* The current processor's number from the verified map: the index whose
 * recorded PCR is the one fs addresses now, or -1. */
static __inline int Wh600SmpIndex(const unsigned long *pcrs, unsigned long verified,
    unsigned long current)
{
    unsigned i;
    for (i = 0; i < 32; ++i)
        if ((verified & (1UL << i)) && pcrs[i] == current) return (int)i;
    return -1;
}

/* The own route's DPC refusal, by its cause: an unreadable mask, or the
 * failed check of the per-processor flush. */
static __inline const char *Wh600KmdfDpcCause(unsigned long active, int smp)
{
    if (!active) return "the active processor mask is not readable";
    switch (smp) {
    case WH600_SMP_NO_ROUTINE: return "per-processor flush: no thread-binding or thread routine";
    case WH600_SMP_CREATE: return "per-processor flush: thread not created";
    case WH600_SMP_BIND: return "per-processor flush: bind status failed";
    case WH600_SMP_SELF: return "per-processor flush: PCR self pointer not verified";
    case WH600_SMP_DUPLICATE: return "per-processor flush: duplicate processor";
    case WH600_SMP_TIMEOUT: return "per-processor flush: timeout";
    case WH600_SMP_PRIORITY: return "per-processor flush: thread priority not set";
    default: return "per-processor flush not verified";
    }
}

/* The verified library's run-time lookup of KeSetTargetProcessorDpc
 * (record 0101, NT 3.x amendment, "Processors"): the kernel's export
 * first, else the host's no-op only with a read mask of one processor;
 * none on a multiprocessor NT 3.1 or 3.50, its per-processor flush
 * verified or not, as no routine there would target. */
enum { WH600_TARGET_NONE, WH600_TARGET_NATIVE, WH600_TARGET_HOST };

static __inline int Wh600KmdfTargetAnswer(int native, unsigned long active)
{
    if (native) return WH600_TARGET_NATIVE;
    return active && !(active & (active - 1)) ? WH600_TARGET_HOST : WH600_TARGET_NONE;
}

/* The own route's eligibility on NT 3.x: a mask the host read, and the
 * kernel's targeting (NT 3.51), one processor, or on a multiprocessor NT
 * 3.1 or 3.50 the verified per-processor flush. The flush follows:
 * targeted markers, the single-processor barrier, or the bound threads'
 * markers. */
static __inline int Wh600KmdfOwnEligible(unsigned version, int nativeTarget, unsigned long active,
    int smpVerified)
{
    if (version >= 0x0400) return 1;
    if (!active) return 0;
    if (nativeTarget || !(active & (active - 1))) return 1;
    return smpVerified;
}

/* What KeSetTargetProcessorDpcEx has to do for a processor that is there:
 * tell the kernel, nothing on one processor, or refuse on a multiprocessor
 * NT 3.1 or 3.50, which cannot send a DPC to a chosen one. */
static __inline int Wh600TargetEx(int native, int processorCount)
{
    if (native) return WH600_TARGET_NATIVE;
    return processorCount == 1 ? WH600_TARGET_HOST : WH600_TARGET_NONE;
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
    WH600_RESOURCE_REGION, WH600_RESOURCE_OWNER, WH600_IO_SPACE, WH600_LEGACY_NT,
    WH600_DEFER_DELETE, WH600_RESOURCE_WAIT, WH600_KEY_TYPE,
    WH600_FLOAT_STATE,  /* a WH600_FORWARD that NT 4.0 does not have */
    WH600_FORWARD       /* h600more.c finds the routine it hands on to */
};

static __inline int Wh600ExportRequirement(const char *name)
{
    static const struct { const char *Name; int Requirement; } restricted[] = {
        { "KeEnterGuardedRegion", WH600_NATIVE_ONLY },
        { "KeLeaveGuardedRegion", WH600_NATIVE_ONLY },
        { "KeAreAllApcsDisabled", WH600_LEGACY_NT },
        { "KeInitializeGuardedMutex", WH600_NATIVE_FIRST },
        { "KeAcquireGuardedMutex", WH600_NATIVE_FIRST },
        { "KeReleaseGuardedMutex", WH600_NATIVE_FIRST },
        { "KeTryToAcquireGuardedMutex", WH600_NATIVE_FIRST },
        { "KeAcquireGuardedMutexUnsafe", WH600_FORWARD },
        { "KeReleaseGuardedMutexUnsafe", WH600_FORWARD },
        { "ObReferenceObjectByHandleWithTag", WH600_FORWARD },
        { "ObReferenceObjectByPointerWithTag", WH600_FORWARD },
        { "ObfReferenceObjectWithTag", WH600_FORWARD },
        { "ObfDereferenceObjectWithTag", WH600_FORWARD },
        { "KeAcquireInStackQueuedSpinLockForDpc", WH600_FORWARD },
        { "KeReleaseInStackQueuedSpinLockForDpc", WH600_FORWARD },
        { "KeAcquireSpinLockForDpc", WH600_LEGACY_NT },
        { "KeReleaseSpinLockForDpc", WH600_LEGACY_NT },
        { "ObDereferenceObjectDeferDelete", WH600_DEFER_DELETE },
        { "ObDereferenceObjectDeferDeleteWithTag", WH600_DEFER_DELETE },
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
        { "ExEnterCriticalRegionAndAcquireSharedWaitForExclusive", WH600_RESOURCE_WAIT },
        { "ExInitializeLookasideListEx", WH600_FORWARD },
        { "ExDeleteLookasideListEx", WH600_FORWARD },
        { "ExFlushLookasideListEx", WH600_FORWARD },
        { "KeSetCoalescableTimer", WH600_FORWARD },
        { "KeSaveExtendedProcessorState", WH600_FLOAT_STATE },
        { "KeRestoreExtendedProcessorState", WH600_FLOAT_STATE },
        { "IoRegisterContainerNotification", WH600_LEGACY_NT },
        { "IoUnregisterContainerNotification", WH600_LEGACY_NT },
        { "IoGetContainerInformation", WH600_LEGACY_NT },
        { "CmKeyObjectType", WH600_KEY_TYPE },
        { "ExSetResourceOwnerPointerEx", WH600_RESOURCE_OWNER },
        { "ExInitializeRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "ExSizeOfRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "ExInitializeRundownProtection", WH600_LEGACY_NT },
        { "ExReInitializeRundownProtection", WH600_LEGACY_NT },
        { "ExAcquireRundownProtection", WH600_LEGACY_NT },
        { "ExAcquireRundownProtectionEx", WH600_LEGACY_NT },
        { "ExReleaseRundownProtection", WH600_LEGACY_NT },
        { "ExReleaseRundownProtectionEx", WH600_LEGACY_NT },
        { "ExRundownCompleted", WH600_LEGACY_NT },
        { "ExWaitForRundownProtectionRelease", WH600_LEGACY_NT },
        { "ExReInitializeRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "ExAcquireRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "ExAcquireRundownProtectionCacheAwareEx", WH600_LEGACY_NT },
        { "ExReleaseRundownProtectionCacheAware", WH600_LEGACY_NT },
        { "ExReleaseRundownProtectionCacheAwareEx", WH600_LEGACY_NT },
        { "ExRundownCompletedCacheAware", WH600_LEGACY_NT },
        { "ExWaitForRundownProtectionReleaseCacheAware", WH600_LEGACY_NT },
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
        requirement == WH600_IO_SPACE || requirement == WH600_LEGACY_NT ||
        requirement == WH600_DEFER_DELETE || requirement == WH600_FORWARD ||
        requirement == WH600_RESOURCE_WAIT || requirement == WH600_KEY_TYPE ||
        requirement == WH600_FLOAT_STATE;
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

/* The IoConnectInterruptEx page: a device without message interrupts has
 * nothing to find when the driver gave no fallback. For a Version it does
 * not know Windows 7 returns STATUS_NOT_SUPPORTED and leaves the message
 * version, the newest of the three that take a device, in its place (record
 * 0192, section 3.5). Values from the WDK's ntstatus.h. */
static __inline unsigned long Wh600ConnectRefusal(unsigned long *version)
{
    if (*version == WH600_CONNECT_MESSAGE) return 0xc0000225UL;
    *version = WH600_CONNECT_MESSAGE;
    return 0xc00000bbUL;
}

/* A version with a service pack or a sub-version is not one a driver can ask
 * for here: Windows 7 answers FALSE even when it is older. */
static __inline int Wh600NtDdiAvailable(unsigned long version, unsigned long installed)
{
    return !(version & 0xffffUL) && version <= installed;
}

/* An NTDDI value is the version's high word, the service pack and a
 * sub-version (sdkddkver.h). Another version is never installed; an earlier
 * service pack of this one is. */
static __inline int Wh600ServicePackInstalled(unsigned long version, unsigned long installed)
{
    return (version & 0xffff0000UL) == (installed & 0xffff0000UL) &&
        (version & 0xff00UL) <= (installed & 0xff00UL);
}

/* The fallback generator of a kernel without RtlRandom: a full-cycle
 * sequence over 31 bits, stepped past MAXLONG, which is out of range. */
static __inline unsigned long Wh600NextRandom(unsigned long *seed)
{
    do *seed = (*seed * 214013UL + 2531011UL) & 0x7fffffffUL;
    while (*seed == 0x7fffffffUL);
    return *seed;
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
