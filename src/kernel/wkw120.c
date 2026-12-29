/* WKW120.SYS: the WDM 1.20 export library that sits beside the system's own
 * WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000 (design
 * record 0039, sections 3.3 and 3.4; design record 0041, sections 3, 4.1,
 * 4.2, 4.6 and 4.7; design record 0042, section 4.9).
 *
 * One image for the four systems, its boot import set from record
 * 0041, section 3.1. Its exports are jump thunks generated from native.csv
 * (build/W120/wkw120x.asm) over _W120Target, which WkW120Initialize fills
 * from the generated table (build/W120/wkw120tab.c): each name either a
 * form of this file (WkW120Forms) or a name looked up in the portable files'
 * export tables. The private exports WkW120Initialize,
 * WkW120SetSystemLookup, WkW120SetOptions, WkW120SetRegisteredLevel and
 * WkW120SetPortClsFactory configure the library. The private export
 * W120_PcNewInterruptSync is registered as a PortCls name by the opt-in
 * VxD (0042, section 4.12). The VxD also registers names
 * detected absent and option-gated overrides; on 2000 a stub binds an
 * adopted driver's imports (record 0039, sections 3.5 and 3.6). With the
 * option (record 0042,
 * sections 4.2 to 4.4) the names recorded none are served by the
 * approximations of kernel/wkw120opt.c. The 98 family keeps its native
 * WDM level (record 0042, section 4.2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKW120_TEST_HOOKS
/* Hide the DDK declarations so MSVC 6 uses the DATA IAT slots directly. */
#define ExEventObjectType WkDdkExEventObjectType
#define KeTickCount WkDdkKeTickCount
#include "nt_legacy.h"
#undef KeTickCount
#undef ExEventObjectType
extern __declspec(dllimport) volatile KSYSTEM_TIME KeTickCount;
extern __declspec(dllimport) POBJECT_TYPE *ExEventObjectType;
NTSYSAPI NTSTATUS NTAPI RtlUnicodeToMultiByteN(PCHAR out, ULONG capacity, PULONG written,
    PCWSTR in, ULONG bytes);
#define PC_NO_IMPORTS
#include <portcls.h>
#else
#include <ntddk.h>
#endif
#include <stddef.h>
#include "wdmrtl.h"
#include "wdm600.h"
#include "wdmfmt.h"
#include "wdmdpnt.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wdmrange.h"
#include "wdxpzone.h"
#include "wkddk.h"
#include "wdmsd.h"
#include "wdmpages.h"
#include "wdmcpu.h"
#include "wdxpntversion.h"
#include "wdxpstandalone.h"
#include "wkcc.h"
#include "wkw120opt.h"
#include "wkw120mdl2k.h"
#include "wkw120ask.h"
#include "wkw120_private.h"
#include "wkw120vxd.h"
#include "wkw120thread_if.h"
#ifdef WK_W120_THREAD_CANDIDATE
#include "wkw120thprint.h"
#endif
#include "wdmkmdf.h"

static PVOID WkW120KmdfRegistered(PCUNICODE_STRING name);
static void WkW120KmdfConnect(WKW120_KMDF_BRIDGE *bridge);
#ifdef WK_AVS_QEMU_MAP98
#include "ks_avstream_trace.h"
#endif

#include "wdxp9x.h"
#include "wdxp9xapi.h"
#include "wdxp9xpages.h"
#include "wdxpbus.h"
#include "wdxppciread.h"
#include "wdxpeisabus.h"
#include "wdxpbusquery.h"
#include "wdxp9xversion.h"
#include "wdxp9xframe.h"

/* The private-arena ceiling until the VxD selects the shared application's,
 * on the three released 98-family builds, before it registers the name. */
PVOID WkW120HighestUserAddress = (PVOID)0x7fffffffUL;
PVOID const WkW120SystemRangeStart = (PVOID)WK_9X_SYSTEM_START;
ULONG const WkW120UserProbeAddress = WK_9X_USER_PROBE;
BOOLEAN WkW120DebuggerEnabled;

static ULONG W120VersionMinor, W120VersionBuild;
static BOOLEAN W120SeLater;
static unsigned short W120Csd[WK_9X_CSD_CAPACITY];

VOID NTAPI WkW120Set9xCsd(const unsigned short *csd)
{
    unsigned int i;
    for (i = 0; i + 1 < WK_9X_CSD_CAPACITY && csd[i]; ++i) W120Csd[i] = csd[i];
    W120Csd[i] = 0;
}

VOID NTAPI WkW120Set9xFacts(ULONG minor, ULONG build, ULONG debugger)
{
    W120VersionMinor = minor;
    W120VersionBuild = build;
    /* The VxD samples Test_Debug_Installed before publishing the cell. */
    WkW120DebuggerEnabled = (BOOLEAN)(debugger != 0);
}

/* The first edition, 4.10.1998, which lacks the native remove-lock names
 * that tell the later editions apart (record 0109, section 12). */
ULONG NTAPI zWkW120IsFirstEdition(VOID)
{
    return W120VersionMinor == 10 && W120VersionBuild == 1998;
}

VOID NTAPI WkW120SetSeLater(VOID)
{
    WkW120HighestUserAddress = (PVOID)WK_9X_HIGHEST_USER;
    W120SeLater = TRUE;
}

#ifdef WKW120_TEST_HOOKS
VOID WkW120TestResetSeLater(VOID)
{
    WkW120HighestUserAddress = (PVOID)0x7fffffffUL;
    W120SeLater = FALSE;
}
#endif

static NTSTATUS NTAPI W120_ObGetObjectSecurity(PVOID object, PVOID *descriptor, PBOOLEAN allocated)
{
    (void)object;
    return Wk9xGetNoObjectSecurity(descriptor, allocated);
}

static VOID NTAPI W120_ObReleaseObjectSecurity(PVOID descriptor, BOOLEAN allocated)
{
    (void)descriptor;
    (void)allocated;
}

BOOLEAN NTAPI W120_MmIsAddressValid(PVOID address);
PVOID NTAPI W120_MmMapVideoDisplay(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE type);
PVOID NTAPI W120_MmAllocateNonCachedMemory(SIZE_T bytes);
VOID NTAPI W120_MmFreeNonCachedMemory(PVOID base, SIZE_T bytes);
PVOID NTAPI W120_MmAllocateContiguousMemorySpecifyCache(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                                                       PHYSICAL_ADDRESS, MEMORY_CACHING_TYPE);
VOID NTAPI W120_MmFreeContiguousMemorySpecifyCache(PVOID, SIZE_T, MEMORY_CACHING_TYPE);
BOOLEAN NTAPI W120_MmIsNonPagedSystemAddressValid(PVOID address);
VOID NTAPI W120_MmUnmapVideoDisplay(PVOID address, SIZE_T bytes);

/* The tag of the pool this image takes. */
#define WK_W120_TAG 0x6b4b7731UL

#include "wdxplog.c"
#include "wdxpshutdown.c"
#include "wdxppower.c"

/* The generated table and the array the thunks jump through: Form 1 a form
 * of this file, 0 a portable table's name, 2 no form but the approximation;
 * In2000 a name answered on 2000 by default; Approx bit 1 the approximation
 * serving the 98 family, bit 2 an option name on 2000 (record 0042, section
 * 4.3); Override a name of the 2000 stub's override set (record 0041,
 * section 4.4); and whether the 2000 opted-in set is complete (section 4.6). */
typedef struct { const char *Name; ULONG Form; ULONG In2000; ULONG Approx; ULONG Override; } WK_W120_TABENT;
#define WK_W120_2000_DEFAULT_FORM 1
#define WK_W120_2000_OPTION_FORM 2
typedef WCHAR (NTAPI *WK_W120_UPCASE)(WCHAR);
#define WK_W120_FORM_APPROX_ONLY 2
#define WK_W120_FORM_600 3
#define WK_W120_APPROX_98 1
#define WK_W120_APPROX_2000 2
extern const WK_W120_TABENT WkW120Table[];
extern const ULONG WkW120Count;
extern ULONG WkW120Complete2000;        /* not const: the host test sets it */
/* The 98-family refusals of design record 0109, NULL-terminated. */
extern const char *const WkW120Refused98[];
extern PVOID W120Target[];

#if !defined(WKW120_TEST_HOOKS) || defined(WKW120_ELF_TEST)
typedef struct { ULONG Mask; PVOID Address; } WK_W120_PE_REFUSAL;
extern const WK_W120_PE_REFUSAL WkW120PeRefusal[];
extern const ULONG WkW120PeRefusalCount;

VOID WK_CDECL WkW120LogRefusal(const char *name)
{
    DbgPrint("WKW120: refusing %s on the 98 family\n", name);
}
#endif

/* The import table over the common set (build/W120/wkw120imp.asm). */
typedef struct { const char *Name; ULONG Module; PVOID *Slot; } WK_W120_IMPORT;
#ifdef WKW120_TEST_HOOKS
extern WK_W120_IMPORT WkW120Imports[];
#else
extern const WK_W120_IMPORT WkW120Imports[];
#endif

/* The names the VxD registered (record 0042, section 4.9); the host test's
 * ntddk.h declares the type for its callers, so it is defined once. */
#ifndef WK_W120_REGISTERED_DECLARED
typedef struct { const char *Module; const char *Name; PVOID Address; } WK_W120_REGISTERED;
#endif

/* The remove-lock names of kernel/remove_lock.c, its forms as they stand. */
VOID NTAPI WkIoInitializeRemoveLockEx(PIO_REMOVE_LOCK lock, ULONG poolTag,
    ULONG maxMinutes, ULONG highWatermark, ULONG size);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag,
    PCSTR file, ULONG line, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);

/* The build's freestanding memory routines (kernel/memory.c). */
void *WK_CDECL memcpy(void *destination, const void *source, size_t count);
void *WK_CDECL memset(void *destination, int value, size_t count);

/* ZwCreateEvent, which the 2000 DDK's ntddk.h does not declare (it is
 * ntifs.h's), for W120_IoCreate*Event (design record 0041, section 4.2). */
NTSTATUS NTAPI ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state);

/* ------------------------------------------------------------------ */
/* The private state                                                  */
/* ------------------------------------------------------------------ */

#define WK_W120_NOT_BEGUN 0
#define WK_W120_RUNNING   1
#define WK_W120_DONE      2

/* The state and the kept status are not static: the host test drives them to
 * exercise the three initialization states. */
volatile LONG WkW120State;
volatile NTSTATUS WkW120InitStatus;

/* Every read of the state and of the published snapshot is an interlocked
 * operation that changes nothing (record 0042, section 4.9). */
static LONG WkW120ReadState(void)
{
    return WK_CMPXCHG(&WkW120State, 0, 0);
}
static PVOID WkW120SystemLookup;        /* the 2000 stub's MmGetSystemRoutineAddress */
#define WK_THREAD_PREPARING 1
#define WK_THREAD_PREPARED 2
static volatile LONG WkW120ThreadPrepared;
static ULONG WkW120Options;             /* WkW120SetOptions's value */
/* The option as the initialization froze it, set
 * before the state reads DONE and never after (record 0042, section 4.1). */
static ULONG WkW120Opted;
/* The registered names and count, published to the lookup as one snapshot
 * record by one interlocked exchange (record 0042, section 4.9). */
typedef struct {
    const WK_W120_REGISTERED *Names;
    ULONG Count, Level, ReservationNames;
} WK_W120_REGISTERED_SNAPSHOT;
static LONG WkW120RegisteredReservationGeneration, WkW120RegisteredReservationLevel;
static WK_W120_REGISTERED_SNAPSHOT WkW120Registered;
static void *volatile WkW120RegisteredPtr;
static void *WkW120ReadPtr(void *volatile *p)
{
    return (void *)WK_CMPXCHG(p, 0, 0);
}
static ULONG WkW120Suites;              /* the 2000 ProductSuite bits */
static KSPIN_LOCK WkW120SvcLock;        /* wdmsvc.c's spin lock */
static FAST_MUTEX WkW120SdMutex;        /* wdmsd.c's fast mutex */
static KSPIN_LOCK WkW120SlistLock;      /* the lock the system's S-list names take */

#ifdef WKW120_TEST_HOOKS
extern ULONG WkW120TestSaveDisable(void);
extern void WkW120TestRestore(ULONG flags);
#endif

/* Interrupts masked where the build gives a way; no-op on a host without it. */
static ULONG WkW120Disable(void)
{
#if defined(WKW120_TEST_HOOKS)
    return WkW120TestSaveDisable();
#elif defined(_MSC_VER) || (defined(__GNUC__) && defined(__i386__))
    return WkCcSaveDisable();
#else
    return 0;
#endif
}

static void WkW120Restore(ULONG flags)
{
#if defined(WKW120_TEST_HOOKS)
    WkW120TestRestore(flags);
#elif defined(_MSC_VER) || (defined(__GNUC__) && defined(__i386__))
    WkCcRestore(flags);
#else
    (void)flags;
#endif
}

/* The CPUID leaves and CR4 ExIsProcessorFeaturePresent answers from, read
 * once per call (design record 0040, section 3.3; record 0042, section 3.4),
 * the form of src/host/hkernel2.c's cpuInfo: CPUID only when the EFLAGS ID
 * bit toggles, and CR4 only where leaf 1 reports a feature it controls. */
static void WkW120CpuInfo(WK_CPU_INFO *info)
{
    ULONG before = 0, after = 0, max = 0, features = 0, featuresEcx = 0, extended = 0, cr4val = 0;
    info->Features = 0;
    info->FeaturesEcx = 0;
    info->Extended = 0;
    info->Cr4 = 0;
#if defined(_MSC_VER)
    __asm { pushfd }
    __asm { pop eax }
    __asm { mov ecx, eax }
    __asm { xor eax, 0x200000 }
    __asm { push eax }
    __asm { popfd }
    __asm { pushfd }
    __asm { pop eax }
    __asm { push ecx }
    __asm { popfd }
    __asm { mov before, ecx }
    __asm { mov after, eax }
    if (!((before ^ after) & 0x200000)) return;
    /* CPUID as its two bytes, EBX kept by hand: the compiler does not see
     * what an _emit changes, so each one is preceded by a parsed write to
     * EDX, which keeps the compiler from caching a value there. */
    __asm { push ebx }
    __asm { xor eax, eax }
    __asm { xor ecx, ecx }
    __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max < 1) return;
    __asm { push ebx }
    __asm { mov eax, 1 }
    __asm { xor ecx, ecx }
    __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { mov features, edx }
    __asm { mov featuresEcx, ecx }
    __asm { pop ebx }
    info->Features = features;
    info->FeaturesEcx = featuresEcx;
    __asm { push ebx }
    __asm { mov eax, 0x80000000 }
    __asm { xor ecx, ecx }
    __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max >= 0x80000001UL) {
        __asm { push ebx }
        __asm { mov eax, 0x80000001 }
        __asm { xor ecx, ecx }
        __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
        __asm { mov extended, edx }
        __asm { pop ebx }
        info->Extended = extended;
    }
    /* MOV EAX, CR4 as its bytes: MSVC 6.0's inline assembler has no CR4.
     * Re-read the leaf 1 bits from memory: the compiler does not see the
     * emitted CPUIDs above change EDX, so a register copy is stale. */
    if (*(volatile ULONG *)&info->Features & 0x4EUL) {
        __asm { _emit 0x0f } __asm { _emit 0x20 } __asm { _emit 0xe0 }
        __asm { mov cr4val, eax }
        info->Cr4 = cr4val;
    }
#elif defined(__GNUC__) && defined(__i386__)
    {
        unsigned long ecx = 0;
        (void)features; (void)featuresEcx; (void)extended; (void)cr4val;
        __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %1; pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
                          : "=&r"(before), "=&r"(after));
        if (!((before ^ after) & 0x200000)) return;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0) : "ebx", "ecx", "edx");
        if (max < 1) return;
        __asm__ volatile ("cpuid" : "=d"(info->Features), "+c"(ecx) : "a"(1) : "ebx");
        info->FeaturesEcx = ecx;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0x80000000) : "ebx", "ecx", "edx");
        if (max >= 0x80000001U)
            __asm__ volatile ("cpuid" : "=d"(info->Extended) : "a"(0x80000001), "c"(0) : "ebx");
#ifndef WKW120_TEST_HOOKS
        if (info->Features & 0x4EUL) __asm__ volatile ("movl %%cr4, %0" : "=r"(info->Cr4));
#endif
    }
#else
    (void)before; (void)after; (void)max; (void)features; (void)featuresEcx; (void)extended; (void)cr4val;
#endif
}

/* ------------------------------------------------------------------ */
/* The forms of design record 0041, section 4 (each W120_<Name>)      */
/* ------------------------------------------------------------------ */

/* 4.1: the shared processor-feature core over the CPUID and CR4 read once
 * per call, CR0 and the division test cached at the first (record 0040,
 * section 3.3; record 0042, section 3.4). */
static BOOLEAN NTAPI W120_ExIsProcessorFeaturePresent(ULONG feature)
{
    WK_CPU_INFO info;
    WkW120CpuInfo(&info);
    info.IntelSignature = 0;
    WkCpuSystemState(&info);
    return (BOOLEAN)WkCpuFeature(feature, &info);
}

/* Windows 2000 DDK inc/wdm.h:6243-6249: the x86 FAST_MUTEX, whose Count
 * and OldIrql the HAL's ExReleaseFastMutex reads after this acquire. */
#if defined(_M_IX86) || defined(__i386__)
typedef char wkFastMutexLayout[
    offsetof(FAST_MUTEX, Count) == 0 && sizeof(((PFAST_MUTEX)0)->Count) == 4 &&
    offsetof(FAST_MUTEX, Owner) == 4 && sizeof(((PFAST_MUTEX)0)->Owner) == 4 &&
    offsetof(FAST_MUTEX, Contention) == 8 && sizeof(((PFAST_MUTEX)0)->Contention) == 4 &&
    offsetof(FAST_MUTEX, Event) == 12 && sizeof(((PFAST_MUTEX)0)->Event) == 16 &&
    offsetof(FAST_MUTEX, OldIrql) == 28 && sizeof(((PFAST_MUTEX)0)->OldIrql) == 4 &&
    sizeof(FAST_MUTEX) == 32 ? 1 : -1];
#endif

/* ExTryToAcquireFastMutex on the 98 family (record 0090, section 3.2):
 * the XP SP3 x86 HALs raise to APC_LEVEL, take the count from 1 to 0 in
 * one exchange and save the prior IRQL in the low byte of OldIrql, where
 * their release reads it, leaving Owner as it was; a failed try lowers
 * again and changes nothing. The detector registers it only where the
 * system's HAL has no such export. */
static BOOLEAN FASTCALL W120_ExTryToAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old = KfRaiseIrql(APC_LEVEL);
    if (WK_CMPXCHG(&mutex->Count, 0, 1) != 1) {
        KfLowerIrql(old);
        return FALSE;
    }
    *(KIRQL *)&mutex->OldIrql = old;
    return TRUE;
}

/* RtlLargeIntegerDivide (Windows 2000 DDK inc/wdm.h; record 0090, section
 * 3.19): the callable x86 export divides the two unsigned bit patterns and
 * raises STATUS_INTEGER_DIVIDE_BY_ZERO through ExRaiseStatus, which is
 * noncontinuable, before any remainder is written (record 0094, Integer
 * division). ExRaiseStatus is the VMM's export on the 98 family, and a
 * raise caught in a hosted driver is delivered there since WKW120.VXD's
 * thread selector and interrupt flag changes (record 0090, section 3.20). */
static ULONGLONG NTAPI W120_RtlLargeIntegerDivide(ULONGLONG dividend, ULONGLONG divisor,
    ULONGLONG *remainder)
{
    WK_U64 rest, quotient;
    if (!divisor) {
        ExRaiseStatus(STATUS_INTEGER_DIVIDE_BY_ZERO);
        return 0;
    }
    quotient = WhUnsignedDivRem(dividend, divisor, &rest);
    if (remainder) *remainder = rest;
    return quotient;
}

/* ExUuidCreate on the 98 family (record 0090, section 3.21): the portable
 * core (wdmrtl.c) over the system time, the clock sequence kept as the NT
 * host keeps it, HKEY_LOCAL_MACHINE\Software\WINWDM's REG_DWORD
 * UuidSequenceNumber, and the time, tick and stack as the start's entropy.
 * The VMM writes the registry back at its own flush: NTKERN gives a key
 * opened here no flush (record 0090, section 3.6, ZwFlushKey). */
#if defined(_MSC_VER)
static int uuidSequence(unsigned long *sequence, int write)
{
    static const WCHAR path[] = L"\\Registry\\Machine\\Software\\WINWDM";
    UNICODE_STRING keyName, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    NTSTATUS status;
    union { KEY_VALUE_PARTIAL_INFORMATION Info; ULONG Storage[4]; } result;
    ULONG bytes;

    RtlInitUnicodeString(&keyName, path);
    RtlInitUnicodeString(&valueName, L"UuidSequenceNumber");
    InitializeObjectAttributes(&attributes, &keyName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = write ? ZwCreateKey(&key, KEY_SET_VALUE, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, NULL)
                   : ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (!NT_SUCCESS(status)) return 0;
    if (write) {
        status = ZwSetValueKey(key, &valueName, 0, REG_DWORD, sequence, sizeof(*sequence));
    } else {
        status = ZwQueryValueKey(key, &valueName, KeyValuePartialInformation, &result, sizeof(result), &bytes);
        /* The 98 registry may keep a DWORD as four binary bytes. */
        if (NT_SUCCESS(status) && ((result.Info.Type != REG_DWORD && result.Info.Type != REG_BINARY) ||
                                   result.Info.DataLength != sizeof(*sequence)))
            status = STATUS_OBJECT_TYPE_MISMATCH;
        if (NT_SUCCESS(status)) *sequence = *(const ULONG *)result.Info.Data;
    }
    ZwClose(key);
    return NT_SUCCESS(status);
}
#else
/* The host test keeps the sequence in memory. */
unsigned long WkW120TestUuidSequence;
int WkW120TestUuidStored;
static int uuidSequence(unsigned long *sequence, int write)
{
    if (write) {
        WkW120TestUuidSequence = *sequence;
        WkW120TestUuidStored = 1;
    } else if (WkW120TestUuidStored) {
        *sequence = WkW120TestUuidSequence;
    }
    return write || WkW120TestUuidStored;
}
#endif

static int uuidRead(unsigned long *sequence) { return uuidSequence(sequence, 0); }
static int uuidWrite(unsigned long sequence) { return uuidSequence(&sequence, 1); }

static void uuidClock(unsigned long *low, unsigned long *high)
{
    LARGE_INTEGER now;
    KeQuerySystemTime(&now);
    *low = now.LowPart;
    *high = (unsigned long)now.HighPart;
}

static void uuidSample(WK_UUID_ENTROPY *entropy)
{
    ULONGLONG interrupt = KeQueryInterruptTime();
    LARGE_INTEGER now;
    KeQuerySystemTime(&now);
    entropy->Low[0] = (unsigned long)interrupt;
    entropy->High[0] = (unsigned long)(interrupt >> 32);
    entropy->Low[1] = now.LowPart;
    entropy->High[1] = (unsigned long)now.HighPart;
    entropy->Low[2] = (unsigned long)(ULONG_PTR)KeGetCurrentThread();
    entropy->High[2] = (unsigned long)(ULONG_PTR)&now;
}

static KMUTEX uuidMutex;

#ifndef STATUS_KERNEL_APC
#define STATUS_KERNEL_APC ((NTSTATUS)0x100L)
#endif
#ifndef STATUS_ABANDONED_WAIT_0
#define STATUS_ABANDONED_WAIT_0 ((NTSTATUS)0x80L)
#endif

static NTSTATUS NTAPI W120_ExUuidCreate(GUID *uuid)
{
    static WK_UUID_STATE state;
    NTSTATUS status;
    /* XP DDK ntddk.h: PASSIVE_LEVEL, the registry write included. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return (NTSTATUS)0xc000022dL; /* STATUS_RETRY */
    do {
        status = KeWaitForSingleObject(&uuidMutex, Executive, KernelMode, FALSE, NULL);
    } while (status == STATUS_KERNEL_APC);
    if (status != STATUS_SUCCESS && status != STATUS_ABANDONED_WAIT_0)
        return NT_SUCCESS(status) ? (NTSTATUS)0xc000022dL : status;
    status = (NTSTATUS)WkUuidCreate(&state, uuid, uuidClock, uuidRead, uuidWrite, uuidSample);
    KeReleaseMutex(&uuidMutex, FALSE);
    return status;
}

/* Ordinary XP SP3 free-pool releases do not compare the supplied tag.
 * NTKERN owns native allocation metadata, including any diagnostic tags. */
static VOID NTAPI W120_ExFreePoolWithTag(PVOID block, ULONG tag)
{
    (void)tag;
    ExFreePool(block);
}

/* 4.7: on the 98 family no product suite, FALSE; on 2000 the ProductSuite
 * bits read at initialization, each suite's ordinal its bit (XP wdm.h). */
static BOOLEAN NTAPI W120_ExVerifySuite(ULONG suite)
{
    if (suite >= 16)                     /* SmallBusiness 0 .. WHServer 15 */
        return FALSE;
    return (WkW120Suites & (1UL << suite)) != 0;
}

/* 4.1: the system's own lock-free forms, which these names agree with on one
 * header (design record 0041, section 4.1): a lookaside list the system made
 * is popped by the driver's names and pushed by the system's, so the
 * supplement delegates instead of writing a second form over the same
 * header. */
static PSLIST_ENTRY FASTCALL W120_InterlockedPopEntrySList(PSLIST_HEADER head)
{
    return ExInterlockedPopEntrySList(head, &WkW120SlistLock);
}

static PSLIST_ENTRY FASTCALL W120_InterlockedPushEntrySList(PSLIST_HEADER head, PSLIST_ENTRY entry)
{
    return ExInterlockedPushEntrySList(head, entry, &WkW120SlistLock);
}

/* Driver image lifetime (record 0083, section 3.3). A binding identifies
 * a VxD slot and generation without holding it. Queued work and requests
 * hold the image until their callback returns and the object references
 * are dropped. The VxD counts those holds against a loader reference.
 * Without the VxD routines, items and requests run unheld. */
typedef LONG (NTAPI *WK_W120_IMAGE_BIND)(PVOID init, int passive, PVOID *token);
typedef int (NTAPI *WK_W120_IMAGE_HOLD)(PVOID token);
typedef int (NTAPI *WK_W120_IMAGE_RELEASE)(PVOID token);
typedef VOID (NTAPI *WK_W120_IMAGE_FREE_OWED)(VOID);
static WK_W120_IMAGE_BIND WkW120ImageBind;
static WK_W120_IMAGE_HOLD WkW120ImageHold;
static WK_W120_IMAGE_RELEASE WkW120ImageRelease;
static WK_W120_IMAGE_FREE_OWED WkW120ImageFreeOwed;

/* The guard of the 98-family IoDeleteDevice form (W120_IoDeleteDevice98). */
typedef VOID (NTAPI *WK_W120_DELETE_GUARD)(PDRIVER_OBJECT driver);
static WK_W120_DELETE_GUARD WkW120DeleteGuard;

VOID NTAPI WkW120SetDeleteGuard(PVOID guard)
{
    WkW120DeleteGuard = (WK_W120_DELETE_GUARD)guard;
}

/* Completion and raised-IRQL releases defer owed loader frees to this
 * static item. Clear Queued before draining so a new release can queue
 * another pass, including while a free is in progress. */
static BOOLEAN WkW120ImageFreeQueued;
static VOID WkW120ImageFreeWorker(PVOID parameter)
{
    ULONG flags = WkW120Disable();
    (void)parameter;
    WkW120ImageFreeQueued = FALSE;
    WkW120Restore(flags);
    if (WkW120ImageFreeOwed) WkW120ImageFreeOwed();
}

static WORK_QUEUE_ITEM WkW120ImageFreeWork = {{NULL, NULL}, WkW120ImageFreeWorker, NULL};

VOID NTAPI WkW120SetImageHold(PVOID bind, PVOID hold, PVOID release, PVOID freeOwed)
{
    WkW120ImageBind = (WK_W120_IMAGE_BIND)bind;
    WkW120ImageHold = (WK_W120_IMAGE_HOLD)hold;
    WkW120ImageRelease = (WK_W120_IMAGE_RELEASE)release;
    WkW120ImageFreeOwed = (WK_W120_IMAGE_FREE_OWED)freeOwed;
}

#define WK_W120_IMAGE_UNAVAILABLE (-1)
#define WK_W120_IMAGE_FREEING (-2)
static LONG WkW120BindImage(PVOID object, PVOID *slot)
{
    const DEVICE_OBJECT *device = object;
    const DRIVER_OBJECT *driver = NULL;
    *slot = NULL;
    if (!WkW120ImageBind || !object) return 0;
    if (device->Type == IO_TYPE_DEVICE) driver = device->DriverObject;
    else if (device->Type == IO_TYPE_DRIVER) driver = object;
    if (!driver || !driver->DriverInit) return 0;   /* no image to hold, as before */
    return WkW120ImageBind((PVOID)driver->DriverInit, KeGetCurrentIrql() == PASSIVE_LEVEL, slot);
}

static BOOLEAN WkW120HoldImage(PVOID slot)
{
    return !slot || WkW120ImageHold(slot);
}

static VOID WkW120ReleaseImage(PVOID slot, BOOLEAN defer)
{
    ULONG flags;
    BOOLEAN queue;
    if (!slot || !WkW120ImageRelease(slot) || !WkW120ImageFreeOwed) return;
    if (!defer && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        WkW120ImageFreeOwed();
        return;
    }
    flags = WkW120Disable();
    queue = !WkW120ImageFreeQueued;
    WkW120ImageFreeQueued = TRUE;
    if (queue) WkW120ImageFreeWork.List.Flink = NULL;
    WkW120Restore(flags);
    if (queue) ExQueueWorkItem(&WkW120ImageFreeWork, DelayedWorkQueue);
}

/* 4.1: the work items over ExQueueWorkItem, the device object referenced
 * while an item is queued. With the 6.00 option on the 98 family the
 * W600_ forms below replace these three (record 0083, section 4.3). */
typedef struct {
    WORK_QUEUE_ITEM Item;
    PIO_WORKITEM_ROUTINE Routine;
    PVOID Context;
    PDEVICE_OBJECT Device;
    PVOID Slot;                 /* binding, also the token for a queued hold */
    BOOLEAN Inactive;
} WK_W120_WORK;

static void WkW120Work(PVOID parameter)
{
    WK_W120_WORK *work = parameter;
    PDEVICE_OBJECT device = work->Device;
    PIO_WORKITEM_ROUTINE routine = work->Routine;
    PVOID context = work->Context;
    PVOID image = work->Slot;
    /* The routine may free its own work item, so nothing of it is read after. */
    routine(device, context);
    ObfDereferenceObject(device);            /* the reference taken by the queue */
    WkW120ReleaseImage(image, FALSE);
}

static PIO_WORKITEM NTAPI W120_IoAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_W120_WORK *work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*work), WK_W120_TAG);
    if (!work)
        return NULL;
    /* ExInitializeWorkItem's three stores (it is a macro of the kit). */
    work->Item.WorkerRoutine = WkW120Work;
    work->Item.Parameter = work;
    work->Item.List.Flink = NULL;
    work->Routine = NULL;
    work->Context = NULL;
    work->Device = device;
    work->Inactive = FALSE;
    if (WkW120BindImage(device, &work->Slot) != 0) {
        ExFreePool(work);
        return NULL;
    }
    return (PIO_WORKITEM)work;
}

/* Freed from its own callback too: the worker keeps the hold it took. */
static VOID NTAPI W120_IoFreeWorkItem(PIO_WORKITEM item)
{
    WK_W120_WORK *work = (WK_W120_WORK *)item;
    ExFreePool(work);
}

static VOID NTAPI W120_IoQueueWorkItem(PIO_WORKITEM item, PIO_WORKITEM_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    WK_W120_WORK *work = (WK_W120_WORK *)item;
    ULONG flags = WkW120Disable();
    if (work->Inactive || !WkW120HoldImage(work->Slot)) {
        work->Inactive = TRUE;
        WkW120Restore(flags);
        return;
    }
    WkW120Restore(flags);
    work->Routine = routine;
    work->Context = context;
    ObfReferenceObject(work->Device);
    ExQueueWorkItem(&work->Item, type);
}

typedef VOID (NTAPI *WK_W120_QUEUE)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
typedef VOID (NTAPI *WK_W120_FREE)(PIO_WORKITEM);
static WK_W120_QUEUE WkW120NativeWorkQueue;
static WK_W120_FREE WkW120NativeWorkFree;

VOID NTAPI WkW120SetNativeWorkFamily(PVOID queue, PVOID release)
{
    WkW120NativeWorkQueue = (WK_W120_QUEUE)queue;
    WkW120NativeWorkFree = (WK_W120_FREE)release;
}

ULONG Wk600WorkLock(VOID) { return WkW120Disable(); }
VOID Wk600WorkUnlock(ULONG token) { WkW120Restore(token); }

static const char WkW600ActiveItem = 1, WkW600InactiveItem = 2;

/* Me NTKERN allocates 0x1c bytes: WORK_QUEUE_ITEM at zero, routine at
 * 0x10, device at 0x14, context at 0x18. FE and SE lack these exports.
 * Keep its worker routine so a pre-bound native IoQueueWorkItem can use
 * the item again after the extended callback. */
typedef struct {
    WORK_QUEUE_ITEM Work;
    union {
        PIO_WORKITEM_ROUTINE Legacy;
        WK_600_WORK_ROUTINE Extended;
    } Call;
    PDEVICE_OBJECT Device;
    PVOID Context;
} WK_W600_NATIVE_WORK;
static VOID (*WkW600NativeWorker)(PVOID);

/* 0, or the VxD's refusal of the binding. */
static LONG WkW600InitItem(WK_600_WORK_ITEM *item, PVOID object)
{
    item->Work.List.Flink = item->Work.List.Blink = NULL;
    item->Work.WorkerRoutine = NULL;
    item->Work.Parameter = item;
    item->Object = object;
    item->Image = NULL;
    item->Allocated = item->Pending = FALSE;
    item->Cookie = &WkW600ActiveItem;
    return WkW120BindImage(object, &item->Slot);
}

/* IoInitializeWorkItem cannot fail (record 0083, section 3.3). When the
 * image cannot be bound the item queues unheld. When the image is being
 * freed the item stays inactive and neither queue form dispatches it. */
VOID Wk600InitWorkItem(WK_600_WORK_ITEM *item, PVOID object)
{
    static BOOLEAN logged;
    LONG result = WkW600InitItem(item, object);
    if (result == WK_W120_IMAGE_FREEING) item->Cookie = &WkW600InactiveItem;
    else if (result == WK_W120_IMAGE_UNAVAILABLE) {
        ULONG flags = WkW120Disable();
        BOOLEAN log = !logged;
        logged = TRUE;
        WkW120Restore(flags);
        if (log) DbgPrint("WKW120: IoInitializeWorkItem image unavailable; item queued unheld\n");
    }
}

/* A queued callback keeps its own hold until the worker retires it. */
VOID WkW600UninitializeWorkItem(WK_600_WORK_ITEM *item)
{
    ULONG token = Wk600WorkLock();
    if (item->Cookie == &WkW600ActiveItem && !item->Allocated)
        item->Cookie = &WkW600InactiveItem;
    Wk600WorkUnlock(token);
}

static VOID WkW600RunWork(PVOID parameter)
{
    WK_600_WORK_ITEM *item = parameter;
    ULONG token = Wk600WorkLock();
    PVOID object = item->Object, context = item->Context;
    PIO_WORKITEM_ROUTINE legacy = item->Legacy;
    WK_600_WORK_ROUTINE extended = item->Extended;
    PVOID image = item->Image;
    BOOLEAN active = item->Cookie == &WkW600ActiveItem;
    BOOLEAN retire = !active && item->Allocated;
    item->Pending = FALSE;
    item->Image = NULL;
    item->Work.List.Flink = NULL;
    Wk600WorkUnlock(token);

    if (retire) ExFreePool(item);
    if (active) {
        if (legacy) legacy(object, context);
        else extended(object, context, item);
    }
    ObfDereferenceObject(object);
    WkW120ReleaseImage(image, FALSE);
}

static VOID WkW600RunNativeWork(PVOID parameter)
{
    WK_W600_NATIVE_WORK *item = parameter;
    ULONG token = Wk600WorkLock();
    PDEVICE_OBJECT device = item->Device;
    PVOID context = item->Context;
    WK_600_WORK_ROUTINE routine = item->Call.Extended;
    item->Work.WorkerRoutine = WkW600NativeWorker;
    item->Work.List.Flink = NULL;
    Wk600WorkUnlock(token);
    if (routine) routine(device, context, item);
    else WkW120NativeWorkFree((PIO_WORKITEM)item);
    ObfDereferenceObject(device);
}

static BOOLEAN WkW600QueueWork(WK_600_WORK_ITEM *item, PIO_WORKITEM_ROUTINE legacy,
    WK_600_WORK_ROUTINE extended, WORK_QUEUE_TYPE type, PVOID context)
{
    ULONG token = Wk600WorkLock();
    if (item->Cookie == &WkW600ActiveItem && item->Object && !item->Pending) {
        if (!WkW120HoldImage(item->Slot)) {
            item->Cookie = &WkW600InactiveItem;
            Wk600WorkUnlock(token);
            return FALSE;
        }
        item->Image = item->Slot;
        item->Work.WorkerRoutine = WkW600RunWork;
        item->Legacy = legacy;
        item->Extended = extended;
        item->Context = context;
        item->Pending = TRUE;
        ObfReferenceObject(item->Object);
        Wk600WorkUnlock(token);
        ExQueueWorkItem(&item->Work, type);
        return TRUE;
    }
    Wk600WorkUnlock(token);
    return FALSE;
}

/* The native executive clears List.Flink before dispatch, including when
 * the device work item was submitted through native IoQueueWorkItem. */
BOOLEAN WkW600WorkPending(WK_600_WORK_ITEM *item)
{
    const WK_W600_NATIVE_WORK *native = (const WK_W600_NATIVE_WORK *)item;
    ULONG token = Wk600WorkLock();
    BOOLEAN pending = FALSE;
    if (item->Cookie == &WkW600ActiveItem) pending = item->Pending;
    else if (item->Cookie != &WkW600InactiveItem && WkW120NativeWorkQueue)
        pending = (BOOLEAN)(native->Work.List.Flink != NULL || native->Work.WorkerRoutine == WkW600RunNativeWork);
    Wk600WorkUnlock(token);
    return pending;
}

BOOLEAN WkW600QueueExtendedWork(WK_600_WORK_ITEM *item, WK_600_WORK_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    WK_W600_NATIVE_WORK *native = (WK_W600_NATIVE_WORK *)item;
    ULONG token;
    if (!routine) return FALSE;
    if (item->Cookie == &WkW600ActiveItem)
        return WkW600QueueWork(item, NULL, routine, type, context);
    if (item->Cookie == &WkW600InactiveItem || !WkW120NativeWorkQueue) return FALSE;

    token = Wk600WorkLock();
    if (native->Work.List.Flink || native->Work.WorkerRoutine == WkW600RunNativeWork) {
        Wk600WorkUnlock(token);
        return FALSE;
    }
    WkW600NativeWorker = native->Work.WorkerRoutine;
    native->Work.WorkerRoutine = WkW600RunNativeWork;
    native->Call.Extended = routine;
    native->Context = context;
    ObfReferenceObject(native->Device);
    Wk600WorkUnlock(token);
    ExQueueWorkItem(&native->Work, type);
    return TRUE;
}

static PIO_WORKITEM NTAPI W600_IoAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_600_WORK_ITEM *item = ExAllocatePoolWithTag(NonPagedPool, sizeof(*item), WK_W120_TAG);
    if (!item) return NULL;
    if (WkW600InitItem(item, device) != 0) {
        ExFreePool(item);
        return NULL;
    }
    item->Allocated = TRUE;
    return (PIO_WORKITEM)item;
}

/* The first word of a native item is a queue link, never a private cookie. */
static VOID NTAPI W600_IoFreeWorkItem(PIO_WORKITEM opaque)
{
    WK_600_WORK_ITEM *item = (WK_600_WORK_ITEM *)opaque;
    ULONG token = Wk600WorkLock();
    BOOLEAN queued;
    if (item->Cookie != &WkW600ActiveItem && item->Cookie != &WkW600InactiveItem) {
        if (WkW120NativeWorkFree) {
            WK_W600_NATIVE_WORK *native = (WK_W600_NATIVE_WORK *)item;
            if (native->Work.WorkerRoutine == WkW600RunNativeWork) {
                native->Call.Extended = NULL;
                Wk600WorkUnlock(token);
                return;
            }
            Wk600WorkUnlock(token);
            WkW120NativeWorkFree(opaque);
        } else Wk600WorkUnlock(token);
        return;
    }
    if (!item->Allocated || (item->Cookie == &WkW600InactiveItem && item->Pending)) {
        Wk600WorkUnlock(token);
        return;
    }
    queued = item->Pending;
    item->Cookie = &WkW600InactiveItem;
    Wk600WorkUnlock(token);
    if (!queued) ExFreePool(item);
}

static VOID NTAPI W600_IoQueueWorkItem(PIO_WORKITEM opaque, PIO_WORKITEM_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    WK_600_WORK_ITEM *item = (WK_600_WORK_ITEM *)opaque;
    if (item->Cookie == &WkW600ActiveItem) {
        if (routine) (void)WkW600QueueWork(item, routine, NULL, type, context);
    } else if (item->Cookie != &WkW600InactiveItem && WkW120NativeWorkQueue) {
        WK_W600_NATIVE_WORK *native = (WK_W600_NATIVE_WORK *)item;
        if (native->Work.WorkerRoutine != WkW600RunNativeWork)
            WkW120NativeWorkQueue(opaque, routine, type, context);
    }
}

/* CONFIGMG.H for Me: synchronous ejection returns CONFIGRET; the
 * asynchronous form provides no completion status. */
static WK_W120_EJECT_SERVICE WkW120EjectService;

VOID NTAPI WkW120SetDeviceEject(WK_W120_EJECT_SERVICE service)
{
    WkW120EjectService = service;
}

typedef struct {
    WORK_QUEUE_ITEM Work;
    PDEVICE_OBJECT Pdo;
    PDRIVER_OBJECT Driver;
    WK_W120_EJECT_CALLBACK Callback;
    PVOID Context;
    PVOID Image;
} WK_W120_EJECT;

static VOID WkW120RunEject(PVOID parameter)
{
    WK_W120_EJECT *request = parameter;
    /* The native IoRequestDeviceEject on 98 SE and Me reads the devnode
     * at byte 8 of the PDO's DeviceObjectExtension. There is no public
     * WDM accessor for the CONFIGMG devnode. */
    const ULONG *extension = (const ULONG *)request->Pdo->DeviceObjectExtension;
    ULONG node = extension ? extension[2] : 0;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    if (node) {
        switch (WkW120EjectService(node, 1)) {
        case 0x00: status = STATUS_SUCCESS; break;                /* CR_SUCCESS */
        case 0x02: status = STATUS_INSUFFICIENT_RESOURCES; break;  /* CR_OUT_OF_MEMORY */
        case 0x05: break;                                         /* CR_INVALID_DEVNODE */
        case 0x17: status = STATUS_PLUGPLAY_QUERY_VETOED; break;    /* CR_REMOVE_VETOED */
        default:   status = STATUS_UNSUCCESSFUL; break;
        }
    }
    if (request->Callback) request->Callback(status, request->Context);
    if (request->Driver) ObfDereferenceObject(request->Driver);
    ObfDereferenceObject(request->Pdo);
    WkW120ReleaseImage(request->Image, FALSE);
    ExFreePool(request);
}

/* wdm.h: queueable through DISPATCH_LEVEL, with optional callback,
 * context, and driver object. The executive worker runs at PASSIVE_LEVEL. */
static NTSTATUS NTAPI W600_IoRequestDeviceEjectEx(PDEVICE_OBJECT pdo,
    WK_W120_EJECT_CALLBACK callback, PVOID context, PDRIVER_OBJECT driver)
{
    WK_W120_EJECT *request;
    if (WkW120Opted != 2 || !WkW120EjectService) return STATUS_NOT_SUPPORTED;
    if (!pdo) return STATUS_INVALID_PARAMETER;

    request = ExAllocatePoolWithTag(NonPagedPool, sizeof(*request), WK_W120_TAG);
    if (!request) return STATUS_INSUFFICIENT_RESOURCES;
    /* Bind and hold before taking either object reference (record 0083,
     * section 3.3). */
    if (WkW120BindImage(driver, &request->Image) != 0 || !WkW120HoldImage(request->Image)) {
        ExFreePool(request);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    request->Work.List.Flink = NULL;
    request->Work.WorkerRoutine = WkW120RunEject;
    request->Work.Parameter = request;
    request->Pdo = pdo;
    request->Driver = driver;
    request->Callback = callback;
    request->Context = context;
    ObfReferenceObject(pdo);
    if (driver) ObfReferenceObject(driver);
    ExQueueWorkItem(&request->Work, CriticalWorkQueue);
    return STATUS_SUCCESS;
}

static const WK_RTL_EXPORT WkW120Conditional600Exports[] = {
    { "IoRequestDeviceEjectEx", (PVOID)W600_IoRequestDeviceEjectEx },
    { NULL, NULL }
};

/* Windows 98 DDK VXDWRAPS.H: _Call_On_My_Stack takes a cdecl
 * callback, a DWORD argument, the top of the stack and its byte count. */
typedef ULONG_PTR (WK_CDECL *WK_W600_CURRENT_THREAD)(VOID);
typedef VOID (WK_CDECL *WK_W600_STACK_ENTRY)(PVOID);
typedef VOID (WK_CDECL *WK_W600_STACK_SWITCH)(WK_W600_STACK_ENTRY, PVOID, PVOID, ULONG);
typedef VOID (NTAPI *WK_W600_NOTIFY)(ULONG, ULONG_PTR);

static WK_W600_CURRENT_THREAD WkW600CurrentThread;
static WK_W600_STACK_SWITCH WkW600SwitchStack;

typedef struct WK_W600_ACTIVITY {
    struct WK_W600_ACTIVITY *Next;
    ULONG_PTR Thread;
    GUID Id;
} WK_W600_ACTIVITY;

static WK_W600_ACTIVITY *WkW600Activities;
static BOOLEAN WkW600Sleeping;
static ULONGLONG WkW600SleepStart, WkW600Slept;

typedef struct WK_W600_STACK {
    struct WK_W600_STACK *Next;
    ULONG_PTR Low, High;
    WK_600_CALLOUT Callout;
    PVOID Argument;
} WK_W600_STACK;
static WK_W600_STACK *WkW600Stacks;

static WK_W600_ACTIVITY **WkW600ActivityLink(ULONG_PTR thread)
{
    WK_W600_ACTIVITY **link = &WkW600Activities;
    while (*link && (*link)->Thread != thread) link = &(*link)->Next;
    return link;
}

static VOID NTAPI WkW600Notify(ULONG event, ULONG_PTR thread)
{
    ULONG token = Wk600WorkLock();
    WK_W600_ACTIVITY *retired = NULL;
    if (event == 0) {
        WK_W600_ACTIVITY **link = WkW600ActivityLink(thread);
        retired = *link;
        if (retired) *link = retired->Next;
    } else if (event == 1 && !WkW600Sleeping) {
        WkW600SleepStart = KeQueryInterruptTime();
        WkW600Sleeping = TRUE;
    } else if (event == 2 && WkW600Sleeping) {
        WkW600Slept += KeQueryInterruptTime() - WkW600SleepStart;
        WkW600Sleeping = FALSE;
    }
    Wk600WorkUnlock(token);
    if (retired) ExFreePool(retired);
}

WK_W600_NOTIFY NTAPI WkW600SetPlatform(WK_W600_CURRENT_THREAD current, WK_W600_STACK_SWITCH stack)
{
    WkW600CurrentThread = current;
    WkW600SwitchStack = stack;
    return &WkW600Notify;
}

NTSTATUS Wk600ThreadActivity(PVOID previous, const VOID *next)
{
    static const GUID zero = { 0 };
    WK_W600_ACTIVITY *entry, **link, *retired = NULL;
    ULONG token;
    ULONG_PTR thread;
    const GUID *id = next;
    BOOLEAN clear = id != NULL;
    ULONG i;
    for (i = 0; clear && i < sizeof(*id); ++i)
        if (((const UCHAR *)id)[i]) clear = FALSE;
    if (!WkW600CurrentThread) {
        if (!next && previous) { *(GUID *)previous = zero; return STATUS_SUCCESS; }
        return STATUS_NOT_SUPPORTED;
    }
    thread = WkW600CurrentThread();
    token = Wk600WorkLock();
    link = WkW600ActivityLink(thread);
    entry = *link;
    if (id && !clear && !entry) {
        Wk600WorkUnlock(token);
        entry = ExAllocatePoolWithTag(NonPagedPool, sizeof(*entry), WK_W120_TAG);
        if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
        entry->Thread = thread;
        entry->Id = zero;
        token = Wk600WorkLock();
        link = WkW600ActivityLink(thread);
        entry->Next = *link;
        *link = entry;
    }
    if (previous) *(GUID *)previous = entry ? entry->Id : zero;
    if (id && entry) {
        if (clear) {
            *link = entry->Next;
            retired = entry;
        } else entry->Id = *id;
    }
    Wk600WorkUnlock(token);
    if (retired) ExFreePool(retired);
    return STATUS_SUCCESS;
}

ULONGLONG Wk600InterruptTime(VOID)
{
    ULONG token = Wk600WorkLock();
    ULONGLONG now = WkW600Sleeping ? WkW600SleepStart : KeQueryInterruptTime();
    now -= WkW600Slept;
    Wk600WorkUnlock(token);
    return now;
}

BOOLEAN WkW600StackLimits(ULONG_PTR sp, PULONG_PTR low, PULONG_PTR high)
{
    ULONG token;
    WK_W600_STACK *entry;
    if (!WkW600Stacks) return FALSE;
    token = Wk600WorkLock();
    for (entry = WkW600Stacks; entry; entry = entry->Next) {
        if (entry->Low <= sp && sp < entry->High) {
            *low = entry->Low;
            *high = entry->High;
            break;
        }
    }
    Wk600WorkUnlock(token);
    return (BOOLEAN)(entry != NULL);
}

static VOID WK_CDECL WkW600CallOnStack(PVOID argument)
{
    WK_W600_STACK *entry = argument;
#ifdef _MSC_VER
    ULONG_PTR previous;
    /* A callout may handle an exception on its new stack. An unhandled
     * exception must not unwind across the stack boundary into its caller. */
    __asm {
        mov eax, fs:[0]
        mov previous, eax
        mov dword ptr fs:[0], -1
    }
#endif
    entry->Callout(entry->Argument);
#ifdef _MSC_VER
    __asm {
        mov eax, previous
        mov fs:[0], eax
    }
#endif
}

NTSTATUS Wk600ExpandStack(WK_600_CALLOUT routine, PVOID argument, SIZE_T bytes)
{
    WK_W600_STACK stack, **link;
    ULONG_PTR here = (ULONG_PTR)&stack, low, high;
    ULONG token, allocation = (ULONG)bytes + 4096;
    PVOID memory;
    if (!WkW600StackLimits(here, &low, &high)) WkW120OptStackPage(here, &low, &high);
    if (here - low >= bytes + 128) {
        routine(argument);
        return STATUS_SUCCESS;
    }
    if (!WkW600SwitchStack) return (NTSTATUS)0xc0000017L; /* STATUS_NO_MEMORY */
    memory = ExAllocatePoolWithTag(NonPagedPool, allocation, WK_W120_TAG);
    if (!memory) return (NTSTATUS)0xc0000017L;
    stack.Low = (ULONG_PTR)memory;
    stack.High = (stack.Low + allocation) & ~(ULONG_PTR)15;
    stack.Callout = routine;
    stack.Argument = argument;
    token = Wk600WorkLock();
    stack.Next = WkW600Stacks;
    WkW600Stacks = &stack;
    Wk600WorkUnlock(token);
    WkW600SwitchStack(WkW600CallOnStack, &stack, (PVOID)stack.High, (ULONG)(stack.High - stack.Low));
    token = Wk600WorkLock();
    for (link = &WkW600Stacks; *link != &stack; link = &(*link)->Next) ;
    *link = stack.Next;
    Wk600WorkUnlock(token);
    ExFreePool(memory);
    return STATUS_SUCCESS;
}

static BOOLEAN WkXpHoldCompletionImage(PDEVICE_OBJECT device, PVOID *image)
{
    return WkW120BindImage(device, image) == 0 && WkW120HoldImage(*image);
}

static VOID WkXpReleaseCompletionImage(PVOID image)
{
    WkW120ReleaseImage(image, TRUE);
}

#include "wdxpirp.h"

/* XP DDK ntddk.h: the caller owns the master's IrpCount. NTKERN's
 * IofCompleteRequest already handles associated IRPs after unwinding the
 * child stack, including MDL cleanup and last-child master completion. */
static PIRP NTAPI W120_IoMakeAssociatedIrp(PIRP master, CCHAR stackSize)
{
    PIRP irp = IoAllocateIrp(stackSize, FALSE);
    if (!irp)
        return NULL;
    irp->Flags |= IRP_ASSOCIATED_IRP;
    irp->Tail.Overlay.Thread = master->Tail.Overlay.Thread;
    irp->AssociatedIrp.MasterIrp = master;
    return irp;
}

/* 4.1: the stdcall forms of the system's fastcall routines. */
static VOID NTAPI W120_KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock)
{
    KefAcquireSpinLockAtDpcLevel(lock);
}

static VOID NTAPI W120_KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock)
{
    KefReleaseSpinLockFromDpcLevel(lock);
}

/* 4.1, under hal.dll: a serializing instruction (the system's own is under
 * ntoskrnl.exe only). */
static VOID NTAPI W120_KeFlushWriteBuffer(void)
{
#if defined(_MSC_VER)
    __asm {
        lock or dword ptr [esp], 0
    }
#elif defined(__GNUC__) && defined(__i386__)
    __asm__ volatile ("lock; orl $0, (%%esp)" : : : "memory");
#endif
}

/* Record 0041, section 4.2: the zero timeout permits DISPATCH_LEVEL. */
static LONG NTAPI W120_KeReadStateEvent(PRKEVENT event)
{
    LARGE_INTEGER zero;

    zero.QuadPart = 0;
    if (KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &zero) != STATUS_SUCCESS)
        return 0;
    /* Restore a consumed synchronization signal. An already signaled
     * notification event stays signaled. */
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    return 1;
}

/* 4.1: the build's freestanding memset. */
static VOID NTAPI W120_RtlFillMemory(PVOID destination, SIZE_T length, UCHAR fill)
{
    (void)memset(destination, fill, (size_t)length);
}

/* 4.2: IoInitializeIrp keeping AllocationFlags, as kernel/irp.c does. */
static VOID NTAPI W120_IoReuseIrp(PIRP irp, NTSTATUS status)
{
    UCHAR allocationFlags = irp->AllocationFlags;
    IoInitializeIrp(irp, irp->Size, irp->StackCount);
    irp->AllocationFlags = allocationFlags;
    irp->IoStatus.Status = status;
}

BOOLEAN WkW120UsesNtTypeImports(void)
{
    return WkW120SystemLookup != NULL;
}

static PVOID WkW120BootImport(ULONG module, const char *name);

typedef NTSTATUS (NTAPI *WK_W120_REPORT)(PDEVICE_OBJECT, PVOID);

typedef struct {
    WORK_QUEUE_ITEM Work;
    PDEVICE_OBJECT Pdo;
    WK_W120_REPORT Report;
    PVOID Image;
    TARGET_DEVICE_CUSTOM_NOTIFICATION Message;
} WK_W120_TARGET_CHANGE;

/* The VxD supplies the option before asking about platform bindings. */
static WK_W120_REPORT WkW120TargetChangeReport(void)
{
    if ((WkW120Options != 1 && WkW120Options != 2) || WkW120SystemLookup ||
        !WkW120ImageBind || !WkW120ImageHold || !WkW120ImageRelease || !WkW120ImageFreeOwed)
        return NULL;
    return (WK_W120_REPORT)WkW120BootImport(0, "IoReportTargetDeviceChange");
}

static VOID WkW120ReportTargetChange(PVOID parameter)
{
    WK_W120_TARGET_CHANGE *work = parameter;
    work->Report(work->Pdo, &work->Message);
    ObfDereferenceObject(work->Pdo);
    WkW120ReleaseImage(work->Image, FALSE);
    ExFreePool(work);
}

static NTSTATUS NTAPI W120_IoReportTargetDeviceChangeAsynchronous(
    PDEVICE_OBJECT pdo, PVOID structure, PDEVICE_CHANGE_COMPLETE_CALLBACK callback, PVOID context)
{
    static const UCHAR removalTail[] = { 0xb0, 0x8f, 0, 0x60, 0x97, 0x13, 5, 0x3f };
    const TARGET_DEVICE_CUSTOM_NOTIFICATION *message = structure;
    const ULONG fixed = (ULONG)offsetof(TARGET_DEVICE_CUSTOM_NOTIFICATION, CustomDataBuffer);
    const ULONG *extension;
    WK_W120_TARGET_CHANGE *work;
    WK_W120_REPORT report;
    USHORT size;

    (void)context;
    report = WkW120TargetChangeReport();
    if (!report) return STATUS_NOT_SUPPORTED;
    /* CONFIGMG's devnode is the available PDO identity (record 0109, 6.1). */
    if (!pdo || pdo->Type != IO_TYPE_DEVICE || !pdo->DeviceObjectExtension)
        return STATUS_INVALID_DEVICE_REQUEST;
    extension = (const ULONG *)pdo->DeviceObjectExtension;
    if (!extension[2]) {
        KeBugCheckEx(0xCA, 2, (ULONG_PTR)pdo, 0, 0);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    if (!message) return STATUS_INVALID_DEVICE_REQUEST;
    size = message->Size;
    if (size < fixed || message->NameBufferOffset > (LONG)(size - fixed))
        return STATUS_INVALID_DEVICE_REQUEST;
    if (message->Event.Data1 >= 0xcb3a4006UL && message->Event.Data1 <= 0xcb3a4008UL &&
        message->Event.Data2 == 0x46f0 && message->Event.Data3 == 0x11d0 &&
        RtlCompareMemory(message->Event.Data4, removalTail, sizeof(removalTail)) == sizeof(removalTail))
        return STATUS_INVALID_DEVICE_REQUEST;
    /* A PDO hold cannot pin a caller's callback. The loader has no
     * address-to-image hold for an arbitrary callback at DISPATCH_LEVEL. */
    if (callback) return STATUS_NOT_SUPPORTED;

    work = ExAllocatePoolWithTag(NonPagedPool, offsetof(WK_W120_TARGET_CHANGE, Message) + size, WK_W120_TAG);
    if (!work) return STATUS_INSUFFICIENT_RESOURCES;
    if (WkW120BindImage(pdo, &work->Image) != 0 || !WkW120HoldImage(work->Image)) {
        ExFreePool(work);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    ObfReferenceObject(pdo);
    work->Work.List.Flink = NULL;
    work->Work.WorkerRoutine = WkW120ReportTargetChange;
    work->Work.Parameter = work;
    work->Pdo = pdo;
    work->Report = report;
    memcpy(&work->Message, message, size);
    ExQueueWorkItem(&work->Work, DelayedWorkQueue);
    return STATUS_PENDING;
}

static void WkW120RefusalOnce(volatile LONG *reported, const char *reason)
{
    if (!WK_XCHG(reported, 1))
        DbgPrint("%s", reason);
}

static BOOLEAN WkW120LocalEventName(PCUNICODE_STRING name)
{
    static const char namespaceRoot[] = "\\basenamedobjects";
    USHORT i, chars;
    if (!name || !name->Buffer || name->Length < 2 * sizeof(WCHAR) ||
        name->Length % sizeof(WCHAR) || name->Buffer[0] != '\\')
        return FALSE;
    chars = (USHORT)(name->Length / sizeof(WCHAR));
    /* Only the flat NTKERN root is known to have local event semantics. */
    for (i = 1; i < chars; ++i)
        if (name->Buffer[i] == '\\' || !name->Buffer[i])
            return FALSE;
    if (chars == sizeof(namespaceRoot) - 1) {
        for (i = 1; i < chars; ++i) {
            WCHAR c = name->Buffer[i];
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c != (WCHAR)namespaceRoot[i])
                return TRUE;
        }
        return FALSE; /* XP opens a directory here, which is not an event. */
    }
    return TRUE;
}

/* OBJ_OPENIF can return a handle that still needs its type checked.
 * The open handle keeps the event alive after we give back the reference. */
static PKEVENT NTAPI WkW120CreateEvent(PUNICODE_STRING name, PHANDLE handle, BOOLEAN notification)
{
    OBJECT_ATTRIBUTES attributes;
    HANDLE opened;
    PKEVENT event;
    NTSTATUS status;
    static volatile LONG reported;
    /* NTKERN ZwCreateEvent consumes the current previous mode. The local
     * event path is limited to kernel context and the flat NTKERN root. */
    if (!WkW120SystemLookup) {
        KPROCESSOR_MODE (NTAPI *previousMode)(VOID) =
            (KPROCESSOR_MODE (NTAPI *)(VOID))WkW120BootImport(0, "ExGetPreviousMode");
        if (!previousMode || previousMode() != KernelMode || !WkW120LocalEventName(name)) {
            WkW120RefusalOnce(&reported, "WKW120: named event refused: no Win32 named-object "
                "namespace shared with user mode or NT kernel-handle scope\n");
            return NULL;
        }
    }
    InitializeObjectAttributes(&attributes, name, OBJ_OPENIF | OBJ_CASE_INSENSITIVE,
        NULL, NULL);
    status = ZwCreateEvent(&opened, EVENT_ALL_ACCESS, &attributes,
        notification ? NotificationEvent : SynchronizationEvent, TRUE);
    if (!NT_SUCCESS(status))
        return NULL;
    status = ObReferenceObjectByHandle(opened, 0, W120_TYPE_IMPORT(ExEventObjectType),
        KernelMode, (PVOID *)&event, NULL);
    if (!NT_SUCCESS(status)) {
        ZwClose(opened);
        return NULL;
    }
    ObfDereferenceObject(event);
    *handle = opened;
    return event;
}

static PKEVENT NTAPI W120_IoCreateNotificationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    return WkW120CreateEvent(name, handle, TRUE);
}

static PKEVENT NTAPI W120_IoCreateSynchronizationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    return WkW120CreateEvent(name, handle, FALSE);
}

#include "wdxpmdlcache.h"

BOOLEAN WkW120QueryPageEntry(ULONG page, PULONG entry);
PVOID WkW120OwnedMdlPage(PMDL mdl, ULONG index);

static BOOLEAN w120MdlHasWbBacking(PMDL mdl)
{
    ULONG count = WkXpMdlFrameCount(mdl), i, entry;
    ULONG_PTR start = (ULONG_PTR)mdl->StartVa;
    BOOLEAN owned;
    const PFN_NUMBER *frames = (const PFN_NUMBER *)(mdl + 1);

    if (!count || !(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL |
                                    MDL_SOURCE_IS_NONPAGED_POOL)) ||
        (mdl->MdlFlags & MDL_IO_SPACE))
        return FALSE;
    owned = (BOOLEAN)(WkW120OwnedMdlPage(mdl, 0) != NULL);
    if (!owned && (start & (PAGE_SIZE - 1) || start > 0xffffffffUL ||
                   mdl->ByteCount - 1 + mdl->ByteOffset > 0xffffffffUL - start))
        return FALSE;
    for (i = 0; i < count; ++i) {
        ULONG_PTR address = owned ? (ULONG_PTR)WkW120OwnedMdlPage(mdl, i) : start + i * PAGE_SIZE;
        if (!address || !WkW120QueryPageEntry((ULONG)(address / PAGE_SIZE), &entry) ||
            !WkXpMdlWbEntry(entry, frames[i]))
            return FALSE;
    }
    return TRUE;
}

/* Design record 0041, section 4.7: NTKERN owns the returned mapping
 * and its unmap. XP SP3 RVAs 17877, 178f4 and 47a26 distinguish a
 * PFN's established cache type from a request for I/O space. */
static PVOID NTAPI W120_MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    if (WkW120Mdl2kActive()) {
        ULONG count = mdl ? WkXpMdlSpanFrameCount(mdl) : 0;
        ULONG size = sizeof(*mdl) + count * sizeof(PFN_NUMBER);
        /* Windows 2000's allocator reserves one extra PFN slot (RVA
         * 38430). Use its legacy mapper when the size may have wrapped.
         * A partial MDL may have room for more PFNs than its span needs. */
        if (size + sizeof(PFN_NUMBER) <= 0xffffUL ||
            (size <= 0xffffUL && (USHORT)mdl->Size != (USHORT)(size + sizeof(PFN_NUMBER))))
            return WkW120Mdl2kMap(mdl, mode);
    }
    return MmMapLockedPages(mdl, mode);
}

static PVOID NTAPI W120_MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugcheck, MM_PAGE_PRIORITY priority)
{
    BOOLEAN setBit;
    PVOID mapped;
    if (WkW120Mdl2kActive())
        return WkW120Mdl2kMapCache(mdl, mode, cache, base, bugcheck, priority);
    (void)base;
    (void)priority;
    if (cache != MmCached && (ULONG)cache != 3 &&
        (mode != KernelMode || (ULONG)cache > 5 ||
        !mdl || !w120MdlHasWbBacking(mdl))) {
        if (mode == KernelMode && bugcheck && (!mdl || !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL)))
            KeBugCheckEx(0x3F, 0, 0, 0, 0);     /* NO_MORE_SYSTEM_PTES */
        return NULL;
    }
    /* A user mapping is the system's own, its failure raised as the
     * system raises it; MDL_MAPPING_CAN_FAIL is a kernel mapping's. */
    if (mode != KernelMode)
        return MmMapLockedPages(mdl, mode);
    if (bugcheck) {
        /* XP SP3 RVA 479d9: the caller's MDL_MAPPING_CAN_FAIL wins. */
        mapped = MmMapLockedPages(mdl, mode);
        if (!mapped && !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL))
            KeBugCheckEx(0x3F, 0, 0, 0, 0);     /* NO_MORE_SYSTEM_PTES */
        return mapped;
    }
    setBit = (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL) == 0;
    if (setBit)
        mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    mapped = MmMapLockedPages(mdl, mode);
    if (setBit)
        mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    return mapped;
}

static WKW120_PLATFORM98 WkW120Platform98;
static PVOID WkW120NativeEject;

VOID NTAPI WkW120SetNativeEject(PVOID eject)
{
    WkW120NativeEject = eject;
}

static int WkW120HasCritical98(void)
{
    return WkW120Platform98.EnterCritical && WkW120Platform98.LeaveCritical;
}

static int WkW120HasPower98(void)
{
    return WkW120Platform98.UpdatePower && WkW120Platform98.LockPower &&
        WkW120Platform98.UnlockPower;
}

static void WkW120CriticalUnavailable(void)
{
    static volatile LONG reported;
    WkW120RefusalOnce(&reported, "WKW120: critical region refused: "
        "no verified NTKERN critical-region pair\n");
}

VOID NTAPI W120_KeEnterCriticalRegion(VOID)
{
    if (WkW120HasCritical98())
        WkW120Platform98.EnterCritical();
    else
        WkW120CriticalUnavailable();
}

VOID NTAPI W120_KeLeaveCriticalRegion(VOID)
{
    if (WkW120HasCritical98())
        WkW120Platform98.LeaveCritical();
    else
        WkW120CriticalUnavailable();
}

static BOOLEAN NTAPI W120_SeSinglePrivilegeCheck(LUID privilege, KPROCESSOR_MODE previousMode)
{
    static volatile LONG reported;
    (void)privilege;
    /* XP SP3 x86 NTOSKRNL, RVA 0x8DA9E, grants KernelMode before
     * checking privileges in the effective token. */
    if (previousMode == KernelMode)
        return TRUE;
    WkW120RefusalOnce(&reported, "WKW120: SeSinglePrivilegeCheck denied: "
        "no effective process or impersonation token\n");
    return FALSE;
}

#define W120_ES_CONTINUOUS 0x80000000UL
#define W120_ES_VALID (W120_ES_CONTINUOUS | 0x0fUL)

typedef struct W120_POWER_REGISTRATION {
    ULONG State;
    struct W120_POWER_REGISTRATION *Next;
} W120_POWER_REGISTRATION;

static W120_POWER_REGISTRATION *WkW120PowerRegistrations;

/* Called under the native idle-policy resource used by NtSetThreadExecutionState. */
static void W120UpdatePowerState(PULONG state, ULONG flags)
{
    ULONG previous = *state;
    if (flags & W120_ES_CONTINUOUS)
        previous = (ULONG)WK_XCHG((PLONG)state, flags);
    /* A pulse reaches native idle policy without changing the saved flags. */
    WkW120Platform98.UpdatePower(flags, previous | W120_ES_CONTINUOUS);
}

PVOID NTAPI W120_PoRegisterSystemState(PVOID handle, ULONG flags)
{
    PULONG state = handle;
    W120_POWER_REGISTRATION *registration = NULL;
    /* XP SP3 x86 NTOSKRNL, RVAs 0x2A52B, 0x4EA4D and 0x66BFD. */
    if (flags & ~W120_ES_VALID) {
        KeBugCheckEx(0xa0, 2, 0x20078, 0, 0);
        return NULL;
    }
    if (!WkW120HasPower98())
        return NULL;
    if (!state) {
        registration = ExAllocatePoolWithTag(NonPagedPool, sizeof(*registration), 0x61747350UL);
        if (!registration)
            return NULL;
        registration->State = 0;
        state = &registration->State;
    }
    WkW120Platform98.LockPower();
    if (registration) {
        registration->Next = WkW120PowerRegistrations;
        WkW120PowerRegistrations = registration;
    }
    W120UpdatePowerState(state, flags);
    WkW120Platform98.UnlockPower(1);
    return state;
}

VOID NTAPI W120_PoUnregisterSystemState(PVOID handle)
{
    W120_POWER_REGISTRATION **link, *registration = NULL;
    static volatile LONG reported;
    if (!WkW120HasPower98()) {
        WkW120RefusalOnce(&reported, "WKW120: PoUnregisterSystemState refused: "
            "no verified NTKERN execution-state routines\n");
        return;
    }
    if (!handle)
        return;
    WkW120Platform98.LockPower();
    for (link = &WkW120PowerRegistrations; *link; link = &(*link)->Next) {
        if (&(*link)->State == handle) {
            registration = *link;
            *link = registration->Next;
            break;
        }
    }
    W120UpdatePowerState(handle, W120_ES_CONTINUOUS);
    WkW120Platform98.UnlockPower(1);
    /* A caller-supplied state word can be reset but belongs to its caller. */
    if (registration)
        ExFreePool(registration);
}

/* VMM owns each fixed page until this supplement releases its allocation
 * handle. NTKERN maps the MDL from ByteCount, ByteOffset and the PFN array. */
typedef struct _WKW120_PAGES {
    struct _WKW120_PAGES *Next;
    PMDL Mdl;
    ULONG Count;
    struct { unsigned Handle, Linear; } Page[1];
} WKW120_PAGES;

static WKW120_PAGES *WkW120Pages;
static KSPIN_LOCK WkW120PagesLock;

/* These MDLs start at zero: StartVa advances by one page for each PFN
 * removed from the visible span. The allocation still owns every page. */
PVOID WkW120OwnedMdlPage(PMDL mdl, ULONG index)
{
    WKW120_PAGES *record;
    PVOID address = NULL;
    KIRQL token = KfAcquireSpinLock(&WkW120PagesLock);
    for (record = WkW120Pages; record && record->Mdl != mdl; record = record->Next)
        ;
    if (record) {
        ULONG skipped = (ULONG)((ULONG_PTR)mdl->StartVa / PAGE_SIZE);
        if (skipped < record->Count && index < record->Count - skipped)
            address = (PVOID)(ULONG_PTR)record->Page[skipped + index].Linear;
    }
    KfReleaseSpinLock(&WkW120PagesLock, token);
    return address;
}

PMDL NTAPI W120_MmAllocatePagesForMdl(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS skip, SIZE_T total)
{
    WK_PAGE_RANGES ranges;
    WKW120_PAGES *record;
    PMDL mdl;
    WK_U64 first = (WK_U64)low.QuadPart & ~(WK_U64)(PAGE_SIZE - 1);
    WK_U64 last = (WK_U64)high.QuadPart | (PAGE_SIZE - 1);
    /* The mapper rounds ByteCount up in a DWORD even for large MDLs. */
    const ULONG maxFrames = 0xffffffffUL / PAGE_SIZE;
    ULONG want, taken = 0;
    KIRQL token;
    if (!WkW120Platform98.AllocatePage || !WkW120Platform98.FreePage ||
        KeGetCurrentIrql() > APC_LEVEL || !total || first > last ||
        !WkPageRangesStart(&ranges, first, last, (WK_U64)skip.QuadPart) ||
        !WkPageRangesNext(&ranges))
        return NULL;
    want = total > maxFrames * PAGE_SIZE ? maxFrames : (ULONG)((total - 1) / PAGE_SIZE + 1);
    mdl = ExAllocatePoolWithTag(NonPagedPool, sizeof(MDL) + want * sizeof(PFN_NUMBER), WK_W120_TAG);
    record = ExAllocatePoolWithTag(NonPagedPool, sizeof(WKW120_PAGES) + (want - 1) * sizeof(record->Page[0]),
                                   WK_W120_TAG);
    if (!mdl || !record) {
        if (mdl) ExFreePool(mdl);
        if (record) ExFreePool(record);
        return NULL;
    }
    /* The whole MDL header and its frame array: Next, StartVa, MappedSystemVa
     * and ByteOffset must read as no address, not as pool contents. */
    (void)memset(mdl, 0, sizeof(MDL) + want * sizeof(PFN_NUMBER));
    do {
        while (taken < want) {
            unsigned frame, handle, linear;
            handle = WkW120Platform98.AllocatePage(ranges.First, ranges.Last, &frame, &linear);
            if (!handle)
                break;
            if (frame < ranges.First || frame > ranges.Last) {
                WkW120Platform98.FreePage(handle);
                break;
            }
            record->Page[taken].Handle = handle;
            record->Page[taken].Linear = linear;
            ((PFN_NUMBER *)(mdl + 1))[taken++] = frame;
        }
        /* Once the upper bound is clipped, every later range is a subset. */
    } while (taken < want && ranges.Last < (WK_PAGES_TOP - 1) / PAGE_SIZE &&
             WkPageRangesNext(&ranges));
    if (!taken) {
        ExFreePool(mdl);
        ExFreePool(record);
        return NULL;
    }
    mdl->Size = (CSHORT)(sizeof(MDL) + taken * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->ByteCount = taken * PAGE_SIZE;
    record->Mdl = mdl;
    record->Count = taken;
    token = KfAcquireSpinLock(&WkW120PagesLock);
    record->Next = WkW120Pages;
    WkW120Pages = record;
    KfReleaseSpinLock(&WkW120PagesLock, token);
    return mdl;
}

/* Zero every page of an MDL this supplement allocated. The record is used
 * only under the lock, so a concurrent MmFreePagesFromMdl cannot free it
 * meanwhile. The pages are fixed and locked, so they can be written at the
 * lock's IRQL. Every page is checked before any is written: on failure
 * nothing has changed. */
BOOLEAN WkW120ZeroOwnedMdl(PMDL mdl)
{
    WKW120_PAGES *record;
    ULONG i;
    BOOLEAN complete = FALSE;
    KIRQL old = KfAcquireSpinLock(&WkW120PagesLock);
    for (record = WkW120Pages; record && record->Mdl != mdl; record = record->Next) ;
    if (record) {
        for (i = 0; i < record->Count && record->Page[i].Linear; ++i) ;
        complete = (BOOLEAN)(i == record->Count);
        for (i = 0; complete && i < record->Count; ++i)
            (void)memset((PVOID)(ULONG_PTR)record->Page[i].Linear, 0, PAGE_SIZE);
    }
    KfReleaseSpinLock(&WkW120PagesLock, old);
    return complete;
}

VOID NTAPI W120_MmFreePagesFromMdl(PMDL mdl)
{
    WKW120_PAGES **link, *record = NULL;
    ULONG i;
    KIRQL token;
    static volatile LONG reported;
    if (!WkW120Platform98.FreePage) {
        WkW120RefusalOnce(&reported, "WKW120: MmFreePagesFromMdl refused: "
            "no native VMM fixed page provider\n");
        return;
    }
    if (!mdl || (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)) return;
    token = KfAcquireSpinLock(&WkW120PagesLock);
    for (link = &WkW120Pages; *link; link = &(*link)->Next)
        if ((*link)->Mdl == mdl) {
            record = *link;
            *link = record->Next;
            break;
        }
    KfReleaseSpinLock(&WkW120PagesLock, token);
    if (!record)
        return;
    for (i = 0; i < record->Count; ++i) {
        WkW120Platform98.FreePage(record->Page[i].Handle);
        /* XP SP3 invalidates each released PFN before clearing PAGES_LOCKED. */
        ((PFN_NUMBER *)(mdl + 1))[i] = (PFN_NUMBER)-1;
    }
    ExFreePool(record);
    mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
}

/* 4.1 and 3.4: the lookup, decision D. The name is the caller's
 * UNICODE_STRING against ASCII names, exact case. */
typedef void *(WK_CDECL *WK_W120_NATIVE_EXPORT)(const char *);
static WK_W120_NATIVE_EXPORT WkW120NativeExport;

UCHAR WkW120OemTag;

static WK_XP_POWER W120Power;
static WORK_QUEUE_ITEM W120PowerWork;
static KSPIN_LOCK W120PowerLock;
static ULONG powerLock(VOID) { return KfAcquireSpinLock(&W120PowerLock); }
static VOID powerUnlock(ULONG old) { KfReleaseSpinLock(&W120PowerLock, (KIRQL)old); }
static VOID powerSchedule(VOID)
{
    W120PowerWork.List.Flink = NULL;
    ExQueueWorkItem(&W120PowerWork, DelayedWorkQueue);
}
static WK_XP_POWER_OPS W120PowerOps = { powerLock, powerUnlock, powerSchedule, NULL, 0 };
static VOID powerWorker(PVOID context)
{
    (void)context;
    WkXpPowerDrain(&W120Power, &W120PowerOps);
}
VOID NTAPI W120_PoSetSystemState(ULONG flags)
{
    WkXpPowerRequest(&W120Power, &W120PowerOps, KeGetCurrentIrql(), flags);
}

ULONG NTAPI WkW120Set9xLookup(WK_W120_NATIVE_EXPORT native)
{
    if (!native) return 0;
    WkW120NativeExport = native;
    WkRtlSetXpByteCase((WK_XP_DECODE)native("RtlMultiByteToUnicodeN"),
                      (WK_XP_ENCODE)native("RtlUnicodeToMultiByteN"));
    return WkXpOemTag((WK_XP_DECODE)native("RtlOemToUnicodeN"), &WkW120OemTag);
}

static BOOLEAN WkW120NameIs(PCUNICODE_STRING name, const char *ascii)
{
    USHORT i, chars = name->Length / sizeof(WCHAR);
    if (name->Length & 1)
        return FALSE;
    for (i = 0; i < chars; ++i) {
        if (!ascii[i] || name->Buffer[i] != (WCHAR)(unsigned char)ascii[i])
            return FALSE;
    }
    return ascii[chars] == 0;
}

static int WkW120StrEq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

/* The 2000 stub records the native lookup before initialization.
 * These names sort above the unsafe binary-search range (0039, 3.4). */
static PVOID WkW120AvsMapAddress;
static PVOID WkW120AvsAccessCheckAddress;
static WK_XP_PS_VERSION WkW120PsGetVersion;
static WK_XP_GET_VERSION WkW120NativeVersion;
static ULONG WkW120ServicePack;
static BOOLEAN WkW120HaveServicePack;

/* The thunks are initialized before the VxD can commit its tier. Use
 * the published level at call time, including after reservation withdrawal. */
static const WK_XP_VERSION_FACTS *W120_ReportedXpFacts(VOID)
{
    return WkW120Opted == 1 && Wk600ReportedLevel() == 0x120 ? WkXpFactsForWdm(0x120) : NULL;
}

static BOOLEAN NTAPI W120_PsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    const WK_XP_VERSION_FACTS *facts = W120_ReportedXpFacts();
    if (!facts) return Wk9xGetVersion(W120VersionMinor, W120VersionBuild, major, minor, build, csd);
    if (major) *major = facts->Major;
    if (minor) *minor = facts->Minor;
    if (build) *build = facts->Build;
    if (csd) {
        csd->Length = 0;
        csd->MaximumLength = 0;
        csd->Buffer = NULL;
    }
    return FALSE;
}

static NTSTATUS NTAPI W120_RtlGetVersion(WK_XP_VERSION *version)
{
    /* Windows 2000 DDK 5.00.2195, inc/ddk/ntddk.h:7975-7980,8024-8027.
     * The kernel shared page holds SKU facts regardless of process attach. */
    ULONG product;
    if (!WkW120SystemLookup) {
        WK_XP_VERSION_FACTS facts;
        const WK_XP_VERSION_FACTS *xp = W120_ReportedXpFacts();
        if (xp) return WkXpGetVersion(xp, version);
        WkXp9xVersionFacts(&facts, W120VersionMinor, W120VersionBuild, W120Csd);
        return WkXpGetVersion(W120VersionBuild ? &facts : NULL, version);
    }
    if (WkW120NativeVersion) return WkW120NativeVersion(version);
    product = SharedUserData->ProductTypeIsValid ? SharedUserData->NtProductType : 0;
    return WkXpNtGetVersion(WkW120PsGetVersion, version, product, SharedUserData->SuiteMask,
                            WkW120HaveServicePack, WkW120ServicePack);
}

static BOOLEAN NTAPI W120_MmIsThisAnNtAsSystem(VOID) { return FALSE; }

static NTSTATUS NTAPI W120_RtlVerifyVersionInfo(const WK_XP_VERSION_EX *wanted, ULONG types,
                                               WK_XP_CONDITIONS mask)
{
    WK_XP_VERSION_EX current;
    current.Basic.Size = sizeof(current);
    if (NT_SUCCESS(W120_RtlGetVersion(&current.Basic)))
        return WkXpVerifyVersion(&current, wanted, types, mask);
    if (!(types & 0xf0)) {
        current.Basic.Size = sizeof(current.Basic);
        if (NT_SUCCESS(W120_RtlGetVersion(&current.Basic))) {
            current.ServicePackMajor = current.ServicePackMinor = current.SuiteMask = 0;
            current.ProductType = 0;
            return WkXpVerifyVersion(&current, wanted, types, mask);
        }
    }
    return WkXpVerifyVersion(NULL, wanted, types, mask);
}

PVOID WkW120AvsSafeMapRoutine(VOID)
{
    return WkW120AvsMapAddress;
}

const WK_XP_9X_PAGES *WkW120ReservedPageServices(void);

BOOLEAN WkW120AvsUses9xMapper(VOID)
{
    return WkW120AvsMapAddress == (PVOID)W120_MmMapLockedPagesSpecifyCache ||
           (!WkW120AvsMapAddress && WkW120ReservedPageServices() != NULL);
}

PVOID WkW120AvsAccessCheckRoutine(VOID)
{
    return WkW120AvsAccessCheckAddress;
}

static VOID WkW120InitAvsRoutines(PVOID lookup)
{
    static const WCHAR mapName[] = {
        'M','m','M','a','p','L','o','c','k','e','d','P','a','g','e','s','S','p','e','c','i','f','y','C','a','c','h','e',0
    };
    static const WCHAR accessName[] = { 'S','e','A','c','c','e','s','s','C','h','e','c','k',0 };
    UNICODE_STRING name;
    PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))lookup;
    RtlInitUnicodeString(&name, mapName);
    WkW120AvsMapAddress = system(&name);
    RtlInitUnicodeString(&name, accessName);
    WkW120AvsAccessCheckAddress = system(&name);
}

static PVOID WkW120LookupCommon(PCUNICODE_STRING name)
{
    const WK_W120_IMPORT *e;
    PVOID hal = NULL;
    for (e = WkW120Imports; e->Name; ++e) {
        if (!WkW120NameIs(name, e->Name)) continue;
        if (!e->Module && *e->Slot) return *e->Slot;
        if (e->Module) hal = *e->Slot;
    }
    return hal;
}

static ULONG WkW120ReservationName(const char *name)
{
    if (WkW120StrEq(name, "MmAllocateMappingAddress")) return 1;
    if (WkW120StrEq(name, "MmFreeMappingAddress")) return 2;
    if (WkW120StrEq(name, "MmMapLockedPagesWithReservedMapping")) return 4;
    if (WkW120StrEq(name, "MmUnmapReservedMapping")) return 8;
    return 0;
}

static BOOLEAN WkW120ReservationsPublished(void)
{
    ULONG generation = WkW120MdlReservationGeneration();
    return generation && generation == (ULONG)WK_LOAD(&WkW120RegisteredReservationGeneration);
}

/* The kernel's entries answer first; with kernelOnly clear the other
 * modules' entries (hal.dll) answer after them. A reserved-mapping name the
 * VxD has not published for the running generation is withdrawn: NULL with
 * *withdrawn set, and the caller answers NULL. */
static PVOID WkW120LookupRegistered(PCUNICODE_STRING name, BOOLEAN kernelOnly, PBOOLEAN withdrawn)
{
    const WK_W120_REGISTERED_SNAPSHOT *snapshot =
        (const WK_W120_REGISTERED_SNAPSHOT *)WkW120ReadPtr(&WkW120RegisteredPtr);
    ULONG i;
    if (!snapshot)
        return NULL;
    for (i = 0; i < snapshot->Count; ++i)
        if (WkW120StrEq(snapshot->Names[i].Module, "ntoskrnl.exe") &&
            WkW120NameIs(name, snapshot->Names[i].Name)) {
            if (WkW120ReservationName(snapshot->Names[i].Name) && !WkW120ReservationsPublished()) {
                *withdrawn = TRUE;
                return NULL;
            }
            return snapshot->Names[i].Address;
        }
    if (kernelOnly)
        return NULL;
    for (i = 0; i < snapshot->Count; ++i)
        if (!WkW120StrEq(snapshot->Names[i].Module, "ntoskrnl.exe") &&
            WkW120NameIs(name, snapshot->Names[i].Name))
            return snapshot->Names[i].Address;
    return NULL;
}

/* The option as frozen, read only once the state reads DONE, by the
 * interlocked read every use of an initialized datum takes (record 0042,
 * section 4.9). */
static BOOLEAN WkW120OptedIn(void)
{
    return WkW120ReadState() == WK_W120_DONE && WkW120Opted != 0;
}

/* PortCls on the 98 family (design record 0042, section 4.12). */
typedef NTSTATUS (NTAPI *W120_NEW_INTERRUPT_SYNC)(PINTERRUPTSYNC *, PUNKNOWN,
    PRESOURCELIST, ULONG, INTERRUPTSYNCMODE);
typedef NTSTATUS (NTAPI *W120_INTERRUPT_SYNC_CALL)(PINTERRUPTSYNC,
    PINTERRUPTSYNCROUTINE, PVOID);

typedef struct W120_INTERRUPT_SYNC_TABLE {
    IInterruptSyncVtbl Table;
    PVOID Init;
    const IInterruptSyncVtbl *NativeTable;
    W120_INTERRUPT_SYNC_CALL NativeCall;
    struct W120_INTERRUPT_SYNC_TABLE *Next;
} W120_INTERRUPT_SYNC_TABLE;

static W120_NEW_INTERRUPT_SYNC W120NativeNewInterruptSync;
static W120_INTERRUPT_SYNC_TABLE *W120InterruptSyncTables;
static KSPIN_LOCK W120InterruptSyncTableLock;
static KSPIN_LOCK W120InterruptSyncCallLock;

/* The VxD sets this at Device_Init before publishing its PortCls table.
 * It clears the pointer if registration fails, before releasing PortCls. */
NTSTATUS NTAPI WkW120SetPortClsFactory(PVOID factory)
{
    if (!WkW120OptedIn() || WkW120SystemLookup) return STATUS_UNSUCCESSFUL;
    W120NativeNewInterruptSync = (W120_NEW_INTERRUPT_SYNC)factory;
    return STATUS_SUCCESS;
}

/* Prefixes end before the first relocated operand, so a loader rebase
 * does not affect identification. FE and SE have the same prefix. */
static const UCHAR W120InterruptSync98Prefix[] = {
    0x83, 0xec, 0x10, 0x8b, 0x44, 0x24, 0x18, 0x8b,
    0x4c, 0x24, 0x1c, 0x89, 0x44, 0x24, 0x00, 0x8b,
    0x44, 0x24, 0x14, 0x8d, 0x54, 0x24, 0x00, 0x89,
    0x44, 0x24, 0x08, 0x8b, 0x40, 0x24, 0x52, 0x68
};
static const UCHAR W120InterruptSyncMePrefix[] = {
    0x55, 0x8b, 0xec, 0x83, 0xec, 0x10, 0x53, 0x56,
    0x8b, 0x75, 0x08, 0x8b, 0x46, 0x24, 0x85, 0xc0,
    0x74, 0x2a, 0x8b, 0x4d, 0x0c, 0x89, 0x75, 0xf8,
    0x89, 0x4d, 0xf0, 0x8b, 0x4d, 0x10, 0x89, 0x4d,
    0xf4, 0x8d, 0x4d, 0xf0, 0x51, 0x68
};

#ifdef WKW120_TEST_HOOKS
extern const UCHAR *WkW120TestInterruptSyncCode(PVOID method);
#endif

static BOOLEAN W120InterruptSyncHasPrefix(const UCHAR *code, const UCHAR *prefix, ULONG bytes)
{
    ULONG i;
    for (i = 0; i < bytes; ++i)
        if (code[i] != prefix[i]) return FALSE;
    return TRUE;
}

static BOOLEAN W120InterruptSyncMatches(W120_INTERRUPT_SYNC_CALL method)
{
    const UCHAR *code;
    if (!method) return FALSE;
#ifdef WKW120_TEST_HOOKS
    code = WkW120TestInterruptSyncCode((PVOID)method);
#else
    code = (const UCHAR *)method;
#endif
    return W120InterruptSyncHasPrefix(code, W120InterruptSync98Prefix, sizeof(W120InterruptSync98Prefix)) ||
           W120InterruptSyncHasPrefix(code, W120InterruptSyncMePrefix, sizeof(W120InterruptSyncMePrefix));
}

static NTSTATUS NTAPI W120_InterruptSyncCall(PINTERRUPTSYNC self,
    PINTERRUPTSYNCROUTINE routine, PVOID context)
{
    const W120_INTERRUPT_SYNC_TABLE *entry =
        CONTAINING_RECORD(self->lpVtbl, W120_INTERRUPT_SYNC_TABLE, Table);
    KIRQL old;
    NTSTATUS status;

    if (entry->NativeTable->GetKInterrupt(self))
        return entry->NativeCall(self, routine, context);
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return STATUS_UNSUCCESSFUL;
    old = KfAcquireSpinLock(&W120InterruptSyncCallLock);
    status = routine(self, context);
    KfReleaseSpinLock(&W120InterruptSyncCallLock, old);
    return status;
}

/* Called with the cache lock held. Published tables are never reclaimed. */
static W120_INTERRUPT_SYNC_TABLE *W120FindInterruptSyncTable(const IInterruptSyncVtbl *native)
{
    W120_INTERRUPT_SYNC_TABLE *entry;
    for (entry = W120InterruptSyncTables; entry; entry = entry->Next)
        if (entry->NativeTable == native) break;
    return entry;
}

NTSTATUS NTAPI W120_PcNewInterruptSync(PINTERRUPTSYNC *out, PUNKNOWN outer,
    PRESOURCELIST resources, ULONG index, INTERRUPTSYNCMODE mode)
{
    const IInterruptSyncVtbl *native;
    W120_INTERRUPT_SYNC_TABLE *entry, *fresh;
    NTSTATUS status;
    KIRQL old;

    if (!W120NativeNewInterruptSync) return STATUS_UNSUCCESSFUL;
    status = W120NativeNewInterruptSync(out, outer, resources, index, mode);
    if (!NT_SUCCESS(status) || !out || !*out) return status;
    native = (*out)->lpVtbl;
    if (!W120InterruptSyncMatches(native->CallSynchronizedRoutine)) return status;

    old = KfAcquireSpinLock(&W120InterruptSyncTableLock);
    entry = W120FindInterruptSyncTable(native);
    KfReleaseSpinLock(&W120InterruptSyncTableLock, old);
    if (!entry) {
        fresh = ExAllocatePoolWithTag(NonPagedPool, sizeof(*fresh), WK_W120_TAG);
        old = KfAcquireSpinLock(&W120InterruptSyncTableLock);
        entry = W120FindInterruptSyncTable(native);
        if (!entry && fresh) {
            fresh->Table = *native;
            fresh->Init = ((const PVOID *)native)[8];
            fresh->NativeTable = native;
            fresh->NativeCall = native->CallSynchronizedRoutine;
            fresh->Table.CallSynchronizedRoutine = W120_InterruptSyncCall;
            fresh->Next = W120InterruptSyncTables;
            W120InterruptSyncTables = entry = fresh;
            fresh = NULL;
        }
        KfReleaseSpinLock(&W120InterruptSyncTableLock, old);
        if (fresh) ExFreePool(fresh);
        if (!entry) {
            native->Release(*out);
            *out = NULL;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    (*out)->lpVtbl = &entry->Table;
    return status;
}

/* XP DDK ntddk.h:6864-6871. The resolver and the 98-family
 * registration pass both require CX8 before publishing the address. */
ULONG NTAPI WkW120HasCx8(VOID)
{
    return W120_ExIsProcessorFeaturePresent(WK_PF_COMPARE_EXCHANGE_DOUBLE);
}

static WK_W120_UPCASE WkW120UpcaseUnicodeChar;

static NTSTATUS NTAPI W120_RtlHashUnicodeString(PCUNICODE_STRING text, BOOLEAN insensitive,
                                               ULONG algorithm, PULONG hash)
{
    ULONG h = 0, i;
    if (!text || !hash) return STATUS_INVALID_PARAMETER;
    *hash = 0;
    if (algorithm > 1) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < text->Length / sizeof(WCHAR); ++i) {
        WCHAR c = text->Buffer[i];
        if (insensitive) c = WkW120UpcaseUnicodeChar(c);
        h = h * 65599u + c;
    }
    *hash = h;
    return STATUS_SUCCESS;
}

/* A name the supplement answers on 2000: by default its In2000 names, and
 * with the option in force for this load its option names (record 0042,
 * section 4.3). */
static PVOID WkW120LookupOwn2000(PCUNICODE_STRING name)
{
    ULONG i;
    BOOLEAN opted = WkW120OptedIn();
    if (opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlGetVersion")) {
        WK_XP_GET_VERSION version = WkW120NativeVersion ? WkW120NativeVersion : W120_RtlGetVersion;
        return (PVOID)version;
    }
    if (opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlVerifyVersionInfo"))
        return (PVOID)W120_RtlVerifyVersionInfo;
    for (i = 0; i < WkW120Count; ++i)
        if ((WkW120Table[i].In2000 == WK_W120_2000_DEFAULT_FORM ||
             (opted && (WkW120Table[i].In2000 == WK_W120_2000_OPTION_FORM ||
                        (WkW120Table[i].Approx & WK_W120_APPROX_2000)))) &&
            WkW120NameIs(name, WkW120Table[i].Name))
            return W120Target[i];
    return NULL;
}

static BOOLEAN NTAPI W120_IoIsWdmVersionAvailable(UCHAR major, UCHAR minor);

/* A refusal of record 0109: on the 98 family the lookup answers it from the
 * system alone, never with a form of the supplement's, so that a driver told
 * the level that looks such a name up gets NULL where the system has none
 * (record 0083, section 4.3). */
static BOOLEAN WkW120Refused98Name(PCUNICODE_STRING name)
{
    const char *const *n;
    for (n = WkW120Refused98; *n; ++n)
        if (WkW120NameIs(name, *n))
            return TRUE;
    return FALSE;
}

static PVOID NTAPI W120_MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    if (!name || !name->Buffer || !name->Length ||
        (name->Length & 1) ||
        KeGetCurrentIrql() != PASSIVE_LEVEL)
        return NULL;
    if (!WkW120SystemLookup) {
        PVOID found;
        char ascii[256];
        BOOLEAN withdrawn = FALSE;
        ULONG i, length;
        /* Keep the native level even if a snapshot contains an override. */
        if (WkW120NameIs(name, "IoIsWdmVersionAvailable"))
            return WkW120LookupCommon(name);
        /* IoDeleteDevice answers the form WKW120.VXD registered over the
         * system's, as a static import binds it (record 0083, section 3.3). */
        if (WkW120DeleteGuard && WkW120NameIs(name, "IoDeleteDevice"))
            return (PVOID)W120_IoDeleteDevice98;
        if (WkW120NameIs(name, "IoRequestDeviceEject"))
            return WkW120NativeEject;
        if (WkW120NameIs(name, "IoReportTargetDeviceChangeAsynchronous")) {
            if (!WkW120TargetChangeReport()) return NULL;
            found = WkW120LookupRegistered(name, FALSE, &withdrawn);
            return withdrawn ? NULL : found;
        }
        found = WkW120KmdfRegistered(name);
        /* Match static imports once the VxD publishes an override. */
        if (!found && !WkW120Refused98Name(name)) {
            found = WkW120LookupRegistered(name, TRUE, &withdrawn);
            if (withdrawn) return NULL;
        }
        if (!found) found = WkW120LookupCommon(name);
        if (!found && !WkW120Refused98Name(name))
            found = WkW120LookupRegistered(name, FALSE, &withdrawn);
        /* A failed PELDR removal can leave the old thunk in that lookup. */
        if (found || withdrawn || !WkW120NativeExport) return found;
        length = name->Length / sizeof(WCHAR);
        if (length >= sizeof(ascii) || name->Buffer[0] == '#') return NULL;
        for (i = 0; i < length; ++i) {
            if (!name->Buffer[i] || name->Buffer[i] > 0x7f) return NULL;
            ascii[i] = (char)name->Buffer[i];
        }
        ascii[length] = 0;
        found = WkW120NativeExport(ascii);
        if (found)
            for (i = 0; i < WkW120Count; ++i)
                if (found == W120Target[i]) return NULL;
        return found;
    } else {
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))WkW120SystemLookup;
        PVOID found;
        ULONG i;
        /* The 2000 override set first (record 0039, section 3.4; record 0041,
         * section 4.4): a name the stub binds to the supplement for the
         * adopted driver answers the supplement's form here too, so that a
         * static import and a run-time lookup agree; the level name is one,
         * its answer following the option (record 0042, section 4.2). The
         * lookup's own name is the supplement's as well, before the system's
         * names, so that a driver that keeps the answer keeps the
         * supplement's names. */
        for (i = 0; i < WkW120Count; ++i)
            if (WkW120Table[i].Override && WkW120NameIs(name, WkW120Table[i].Name))
                return WkW120Table[i].In2000 == WK_W120_2000_OPTION_FORM && !WkW120OptedIn() ? NULL : W120Target[i];
        if (WkW120NameIs(name, "MmGetSystemRoutineAddress"))
            return (PVOID)W120_MmGetSystemRoutineAddress;
        if (WkW120NameIs(name, "ExfInterlockedCompareExchange64"))
            return WkW120HasCx8() ?
                (PVOID)W120_ExfInterlockedCompareExchange64 : NULL;
        /* A name the system's lookup could fault on is not asked
         * (wkw120ask.h). */
        found = WkW120MayAsk(name->Buffer, (name->Length & 1) ? 0 : name->Length / sizeof(WCHAR), 2) ?
            system(name) : NULL;
        if (!found) {
            static const WCHAR process[] = { 'I','o','G','e','t','C','u','r','r','e','n','t','P','r','o','c','e','s','s',0 };
            static const WCHAR thread[] = { 'K','e','G','e','t','C','u','r','r','e','n','t','T','h','r','e','a','d',0 };
            UNICODE_STRING alias;
            /* The older spellings return the same borrowed native objects. */
            if (WkW120NameIs(name, "PsGetCurrentProcess")) {
                RtlInitUnicodeString(&alias, process);
                return system(&alias);
            }
            if (WkW120NameIs(name, "PsGetCurrentThread")) {
                RtlInitUnicodeString(&alias, thread);
                return system(&alias);
            }
            if (WkW120NameIs(name, "IoVolumeDeviceToDosName")) {
                static const WCHAR volume[] = {
                    'R','t','l','V','o','l','u','m','e','D','e','v','i','c','e',
                    'T','o','D','o','s','N','a','m','e',0
                };
                /* The two DDIs have the same status and caller-owned pool buffer. */
                RtlInitUnicodeString(&alias, volume);
                return system(&alias);
            }
            found = WkW120LookupOwn2000(name);
        }
        return found;
    }
}

/* NTKERN consumes the handle on success and on NAME_NOT_FOUND (0041,
 * section 4.2). Only pass it a handle this call opened. */
static NTSTATUS NTAPI W120_ZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    PWSTR buffer;
    HANDLE privateKey = NULL;
    ULONG valueInfo[(sizeof(KEY_VALUE_BASIC_INFORMATION) + 32 * sizeof(WCHAR)) / sizeof(ULONG)];
    ULONG resultLength;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, valueName;
    WCHAR empty = 0;
    ULONG bytes, i;
    NTSTATUS status;
    if (!key || !name || !name->Buffer)
        return STATUS_INVALID_PARAMETER;
    bytes = name->Length + sizeof(WCHAR);
    buffer = ExAllocatePoolWithTag(PagedPool, bytes, WK_W120_TAG);
    if (!buffer)
        return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < name->Length / sizeof(WCHAR); ++i)
        buffer[i] = name->Buffer[i];
    buffer[i] = 0;
    RtlInitUnicodeString(&valueName, buffer);
    if (valueName.Length != name->Length) {
        ExFreePool(buffer);
        return STATUS_INVALID_PARAMETER;
    }
    RtlInitUnicodeString(&path, &empty);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, key, NULL);
    status = ZwOpenKey(&privateKey, KEY_SET_VALUE | KEY_QUERY_VALUE, &attributes);
    if (NT_SUCCESS(status) && (!privateKey || privateKey == key))
        status = STATUS_INVALID_HANDLE;
    if (NT_SUCCESS(status)) {
        /* Only the name can affect the size of the basic information. */
        status = ZwQueryValueKey(privateKey, &valueName, KeyValueBasicInformation,
            valueInfo, sizeof(valueInfo), &resultLength);
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW ||
            status == STATUS_BUFFER_TOO_SMALL) {
            /* The value can disappear after the query. Other delete failures
             * are unread, and closing could close a reused handle. */
            status = RtlDeleteRegistryValue(RTL_REGISTRY_HANDLE, (PCWSTR)privateKey, buffer);
        } else {
            ZwClose(privateKey);
        }
    }
    ExFreePool(buffer);
    return status;
}

/* Record 0042, section 4.2: TRUE for major 1 and a minor up to 0x20 with the
 * option on a system whose opted-in binding set is complete, otherwise the
 * system's own answer. Only Windows 2000 may raise the answer. The 98
 * family keeps the native level because it cannot wait on native
 * system-thread objects. */
static BOOLEAN NTAPI W120_IoIsWdmVersionAvailable(UCHAR major, UCHAR minor)
{
    if (major == 1 && minor <= 0x20 && WkW120SystemLookup && WkW120OptedIn() && WkW120Complete2000)
        return TRUE;
    return IoIsWdmVersionAvailable(major, minor);
}

/* ------------------------------------------------------------------ */
/* The export tables the names looked up at initialization live in    */
/* ------------------------------------------------------------------ */

static const WK_RTL_EXPORT *WkW120ExportTables[] = {
    WkRtlExports, WkSvcExports, WkExtExports, WkSdExports, WkRangeExports, NULL
};

static PVOID WkW120LookupTable(const char *name)
{
    const WK_RTL_EXPORT **table;
    const WK_RTL_EXPORT *e;
    for (table = WkW120ExportTables; *table; ++table)
        for (e = *table; e->Name; ++e)
            if (WkW120StrEq(e->Name, name))
                return e->Address;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* The 2000 override groups (design record 0041, section 4.4)        */
/* ------------------------------------------------------------------ */

/* 4.4: the interrupt group. The supplement passes its own spin lock to
 * IoConnectInterrupt unless the driver gave one, and records the synchronize
 * level per interrupt object, so that KeAcquireInterruptSpinLock and
 * KeReleaseInterruptSpinLock raise to the recorded level and take that lock.
 *
 * The table's lifetime (record 0041, section 4.4): one spin lock guards the
 * writers, and a reader count guards the readers, which run above
 * DISPATCH_LEVEL and so must not take a DISPATCH_LEVEL spin lock. A record
 * is never unlinked while any record is published or held. A connect or a
 * disconnect takes its record under the lock (Busy) for the whole of the
 * system's call: until the system's IoConnectInterrupt fails or its
 * IoDisconnectInterrupt returns, the system's interrupt object may hold the
 * record's lock and its service routine run on it. A disconnect then marks
 * the record free (the interrupt pointer stored NULL, interlocked) and gives
 * it up; a free record that no call holds is taken again by the next
 * connect, so that the table is no longer than the most interrupts held at
 * once. A record is published by its interrupt pointer, stored last, so
 * that a record a connect is filling, its pointer still NULL, is never
 * answered, and its fields are rewritten only after its interrupt object
 * is gone. Records are freed only when no record is published or held, in a
 * writer path under the lock at PASSIVE_LEVEL, after the reader count has
 * reached zero. Readers traverse by interlocked reads of the next pointers,
 * which a reuse does not change. */
/* The interrupt objects of one connection: on a multiprocessor system the
 * system's IoConnectInterrupt makes one per processor of the affinity and
 * returns the first (2000 wdm.h, 9626: InterruptObject "points to a set of
 * interrupt objects"), and the service routine is called with the object of
 * the processor it runs on. MAXIMUM_PROCESSORS is 32 on x86. */
#define WK_W120_IRQ_SEEN 32
#define WK_W120_CONNECTING 1
#define WK_W120_DISCONNECTING 2

typedef struct WK_W120_IRQ {
    struct WK_W120_IRQ *Next;
    void *Interrupt;                   /* the object connect returned, NULL while free */
    void *Seen[WK_W120_IRQ_SEEN];      /* the objects the service routine was called with */
    PKSPIN_LOCK Lock;
    KSPIN_LOCK OwnLock;
    volatile LONG Busy;                /* 0, or held: WK_W120_CONNECTING or WK_W120_DISCONNECTING */
    volatile LONG Generation;          /* counted up before each change of Busy */
    KIRQL SynchronizeIrql;
    PKSERVICE_ROUTINE Routine;         /* the driver's, called by WkW120Isr */
    PVOID Context;
} WK_W120_IRQ;
WK_W120_IRQ *WkW120Irqs;               /* the head, read interlocked */
static KSPIN_LOCK WkW120IrqLock;
volatile LONG WkW120IrqReaders;        /* the readers traversing now */
volatile LONG WkW120IrqCount;          /* the records held, for the host test */

static void WkW120IrqEnter(void) { (void)WK_ADD_FETCH(&WkW120IrqReaders, 1); }
static void WkW120IrqLeave(void) { (void)WK_ADD_FETCH(&WkW120IrqReaders, -1); }

/* Whether the record answers object: the object connect returned, or one
 * of the set the service routine was called with. */
static int WkW120IrqHas(WK_W120_IRQ *e, PKINTERRUPT object)
{
    ULONG i;
    if ((PKINTERRUPT)WK_LOAD_PTR(&e->Interrupt) == object)
        return 1;
    for (i = 0; i < WK_W120_IRQ_SEEN; ++i) {
        PKINTERRUPT seen = (PKINTERRUPT)WK_LOAD_PTR(&e->Seen[i]);
        if (!seen) break;
        if (seen == object) return 1;
    }
    return 0;
}

/* The objects of a record no longer connected, cleared before the record
 * is given up. */
static void WkW120IrqForget(WK_W120_IRQ *e)
{
    ULONG i;
    for (i = 0; i < WK_W120_IRQ_SEEN; ++i)
        (void)WK_XCHG_PTR(&e->Seen[i], NULL);
    (void)WK_XCHG_PTR(&e->Interrupt, NULL);
}

/* A change of a record's state, under WkW120IrqLock: the generation is
 * counted first, so that a reader that sees the same generation and the
 * same state on both sides of its reading of the objects read them in one
 * state (WkW120IrqFind). */
static void WkW120IrqSetBusy(WK_W120_IRQ *e, LONG busy)
{
    (void)WK_ADD_FETCH(&e->Generation, 1);
    WK_STORE(&e->Busy, busy);
}

#ifdef WKW120_TEST_HOOKS
/* The host test's hook, called between a reader's reading of a record's
 * objects and its second reading of the state. */
void (*WkW120IrqFindHook)(void);
#endif

/* A record no call holds first, then one a connect holds, then one a
 * disconnect holds, wherever each stands in the table: once the system's
 * disconnect has freed an interrupt object, a new connect may be given its
 * address, and its service routine may enter it, before the disconnect
 * marks the old record free; the new connection's record must answer. */
static WK_W120_IRQ *WkW120IrqFind(PKINTERRUPT object)
{
    WK_W120_IRQ *e, *connecting = NULL, *disconnecting = NULL;
    WkW120IrqEnter();
    for (e = (WK_W120_IRQ *)WK_LOAD_PTR(&WkW120Irqs); e;
         e = (WK_W120_IRQ *)WK_LOAD_PTR(&e->Next)) {
        LONG generation, busy;
        int has;
        /* The state and the objects read as one: the generation and the
         * state the same before and after the objects, else read again. A
         * disconnect ending between the readings would otherwise pass off
         * its record, its objects read before it cleared them and its state
         * after, as one no call holds. */
        for (;;) {
            generation = WK_LOAD(&e->Generation);
            busy = WK_LOAD(&e->Busy);
            has = WkW120IrqHas(e, object);
#ifdef WKW120_TEST_HOOKS
            if (WkW120IrqFindHook) WkW120IrqFindHook();
#endif
            if (WK_LOAD(&e->Busy) == busy && WK_LOAD(&e->Generation) == generation)
                break;
        }
        if (has) {
            if (!busy) {
                WkW120IrqLeave();
                return e;
            }
            if (busy == WK_W120_CONNECTING) {
                if (!connecting) connecting = e;
            } else if (!disconnecting) {
                disconnecting = e;
            }
        }
    }
    WkW120IrqLeave();
    return connecting ? connecting : disconnecting;
}

static void WkW120IrqFreeDead(void)
{
    WK_W120_IRQ *list, *e;
    KIRQL old;
    LARGE_INTEGER delay;
    old = KfAcquireSpinLock(&WkW120IrqLock);
    for (e = WkW120Irqs; e; e = e->Next)
        if (WK_LOAD(&e->Busy) || (PKINTERRUPT)WK_LOAD_PTR(&e->Interrupt)) {
            KfReleaseSpinLock(&WkW120IrqLock, old);
            return;
        }
    list = WkW120Irqs;
    (void)WK_XCHG_PTR(&WkW120Irqs, NULL);
    KfReleaseSpinLock(&WkW120IrqLock, old);
    /* No reader may run while the records are freed: wait for zero. */
    while (WK_LOAD(&WkW120IrqReaders) != 0) {
        delay.QuadPart = -10000;                /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    while (list) { e = list; list = e->Next; ExFreePool(e); (void)WK_ADD_FETCH(&WkW120IrqCount, -1); }
}

/* The service routine given to the system: the object it is called with
 * entered in the record before the driver's routine first runs with it. The
 * system may run the routine before its IoConnectInterrupt returns the
 * object (ReactOS 0.4.16, ntoskrnl/io/iomgr/irq.c, stores the object after
 * KeConnectInterrupt), and on a multiprocessor system with another
 * processor's object of the set; the routine may queue a DPC that takes the
 * interrupt's spin lock by the object it was called with, so the record must
 * answer that object by then. The object connect returns is kept apart, the
 * connection's identity for the disconnect. Each slot is taken by one
 * interlocked compare-exchange, so that two processors at the interrupt's
 * level may enter their objects at once. */
static BOOLEAN NTAPI WkW120Isr(PKINTERRUPT interrupt, PVOID context)
{
    WK_W120_IRQ *entry = (WK_W120_IRQ *)context;
    ULONG i;
    for (i = 0; i < WK_W120_IRQ_SEEN; ++i) {
        PKINTERRUPT seen = (PKINTERRUPT)WK_LOAD_PTR(&entry->Seen[i]);
        if (seen == interrupt)
            break;
        if (!seen) {
            seen = (PKINTERRUPT)WK_CMPXCHG(&entry->Seen[i], interrupt, NULL);
            if (!seen || seen == interrupt)
                break;
        }
    }
    return entry->Routine(interrupt, entry->Context);
}

static NTSTATUS NTAPI W120_IoConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine,
    PVOID context, PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize,
    KINTERRUPT_MODE mode, BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    WK_W120_IRQ *entry, *fresh;
    KIRQL old;
    NTSTATUS status;
    /* A free record no call holds, else a new one, held and linked before
     * the system's call so that no free can take it meanwhile. */
    fresh = ExAllocatePoolWithTag(NonPagedPool, sizeof(*fresh), WK_W120_TAG);
    old = KfAcquireSpinLock(&WkW120IrqLock);
    for (entry = WkW120Irqs; entry; entry = entry->Next)
        if (!WK_LOAD(&entry->Busy) && !WK_LOAD_PTR(&entry->Interrupt))
            break;
    if (entry)
        WkW120IrqSetBusy(entry, WK_W120_CONNECTING);
    else if (fresh) {
        entry = fresh;
        fresh = NULL;
        (void)memset(entry, 0, sizeof(*entry));
        WkW120IrqSetBusy(entry, WK_W120_CONNECTING);
        entry->Next = WkW120Irqs;
        (void)WK_XCHG_PTR(&WkW120Irqs, entry);
        (void)WK_ADD_FETCH(&WkW120IrqCount, 1);
    }
    KfReleaseSpinLock(&WkW120IrqLock, old);
    if (fresh) ExFreePool(fresh);
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    entry->OwnLock = 0;
    entry->SynchronizeIrql = synchronize;
    entry->Lock = lock ? lock : &entry->OwnLock;
    entry->Routine = routine;
    entry->Context = context;
    status = IoConnectInterrupt(object, (PKSERVICE_ROUTINE)WkW120Isr, entry, entry->Lock, vector, irql,
                                synchronize, mode, share, mask, floating);
    old = KfAcquireSpinLock(&WkW120IrqLock);
    /* On a failure the system has disconnected what it connected: the
     * record is free, whatever the service routine published meanwhile. */
    if (NT_SUCCESS(status))
        (void)WK_XCHG_PTR(&entry->Interrupt, *object);
    else
        WkW120IrqForget(entry);
    WkW120IrqSetBusy(entry, 0);
    KfReleaseSpinLock(&WkW120IrqLock, old);
    if (!NT_SUCCESS(status))
        WkW120IrqFreeDead();
    return status;
}

static VOID NTAPI W120_IoDisconnectInterrupt(PKINTERRUPT object)
{
    WK_W120_IRQ *e, *mine = NULL;
    KIRQL old;
    /* The record is held, not freed: it stays the system's interrupt
     * object's lock until the system's disconnect has returned. A record
     * another call holds is passed over. */
    old = KfAcquireSpinLock(&WkW120IrqLock);
    for (e = WkW120Irqs; e; e = e->Next)
        if (!WK_LOAD(&e->Busy) && (PKINTERRUPT)WK_LOAD_PTR(&e->Interrupt) == object) {
            WkW120IrqSetBusy(e, WK_W120_DISCONNECTING);
            mine = e;
            break;
        }
    KfReleaseSpinLock(&WkW120IrqLock, old);
    IoDisconnectInterrupt(object);
    if (mine) {
        /* The system's interrupt object is gone: the record is free. The
         * record itself is marked, not one found again by the object's
         * address, which a new connect may already have been given. */
        old = KfAcquireSpinLock(&WkW120IrqLock);
        WkW120IrqForget(mine);
        WkW120IrqSetBusy(mine, 0);
        KfReleaseSpinLock(&WkW120IrqLock, old);
    }
    WkW120IrqFreeDead();
}

static KIRQL NTAPI W120_KeAcquireInterruptSpinLock(PKINTERRUPT object)
{
    WK_W120_IRQ *entry = WkW120IrqFind(object);
    return entry ? WkXpAcquireInterruptLock(entry->SynchronizeIrql, entry->Lock) : KeGetCurrentIrql();
}

static VOID NTAPI W120_KeReleaseInterruptSpinLock(PKINTERRUPT object, KIRQL old)
{
    WK_W120_IRQ *entry = WkW120IrqFind(object);
    if (entry) WkXpReleaseInterruptLock(entry->Lock, old);
}

/* 4.4: the packet start and device queue group, kernel/devqueue.c's forms,
 * with the start record in a table of the supplement's by device object,
 * entered at the bound IoCreateDevice and taken out at the bound
 * IoDeleteDevice. The bound IoCreateDevice fails, creating nothing, when
 * nonpaged pool gives no record, so that IoSetStartIoAttributes always has
 * the record to keep its attributes in: a record lost there would lose them
 * to a later start's fresh record, and StartIo would be entered again from
 * within IoStartNextPacket, the recursion the deferred attribute is asked
 * to stop. A device of the driver's not made by the bound IoCreateDevice
 * gets its record at its first use, as before. */
typedef struct DQ_START {
    struct DQ_START *Next;
    PDEVICE_OBJECT Device;
    KSPIN_LOCK StartIoLock;
    ULONG StartIoCount, StartIoKey;
    UCHAR StartIoFlags;
} DQ_START;
static DQ_START *WkW120Starts;
static KSPIN_LOCK WkW120StartsLock;

static void WkW120StartInsert(DQ_START **list, PDEVICE_OBJECT device, DQ_START *record)
{ record->Device = device; record->Next = *list; *list = record; }
static DQ_START *WkW120StartFind(DQ_START *list, PDEVICE_OBJECT device)
{ for (; list && list->Device != device; list = list->Next) ; return list; }

static DQ_START *dqExtra(PDEVICE_OBJECT device)
{
    DQ_START *p;
    KIRQL old;
    old = KfAcquireSpinLock(&WkW120StartsLock);
    p = WkW120StartFind(WkW120Starts, device);
    if (!p && WkW120UsesNtTypeImports()) {
        p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), WK_W120_TAG);
        if (p) { (void)memset(p, 0, sizeof(*p)); WkW120StartInsert(&WkW120Starts, device, p); }
    }
    KfReleaseSpinLock(&WkW120StartsLock, old);
    return p;
}
static KIRQL dqRaise(VOID) { return KfRaiseIrql(DISPATCH_LEVEL); }
static VOID dqLower(KIRQL old) { KfLowerIrql(old); }
static ULONG dqQueueLock(PKDEVICE_QUEUE q, BOOLEAN raise)
{
    KIRQL old = DISPATCH_LEVEL;
    if (raise) old = KfAcquireSpinLock(&q->Lock);
    else KefAcquireSpinLockAtDpcLevel(&q->Lock);
    return old;
}
static VOID dqQueueUnlock(PKDEVICE_QUEUE q, ULONG old, BOOLEAN raise)
{
    if (raise) KfReleaseSpinLock(&q->Lock, (KIRQL)old);
    else KefReleaseSpinLockFromDpcLevel(&q->Lock);
}
static ULONG dqStateLock(DQ_START *s) { return KfAcquireSpinLock(&s->StartIoLock); }
static VOID dqStateUnlock(DQ_START *s, ULONG old) { KfReleaseSpinLock(&s->StartIoLock, (KIRQL)old); }
static KIRQL dqCancelLock(VOID) { KIRQL old; IoAcquireCancelSpinLock(&old); return old; }
static VOID dqCancelUnlock(KIRQL old) { IoReleaseCancelSpinLock(old); }
static VOID dqNoRecord(VOID) { DbgPrint("WKW120: IoSetStartIoAttributes on a device without a start record\n"); }
#include "devqueue.c"

static PVOID controllerAllocate(ULONG bytes)
{
    PVOID body = ExAllocatePoolWithTag(NonPagedPool, bytes, WK_W120_TAG);
    if (body) (void)memset(body, 0, bytes);
    return body;
}
#define controllerFree ExFreePool
#include "controller.c"

#ifdef WKW120_TEST_HOOKS
extern ULONG WkTestBeepDisable(VOID);
extern VOID WkTestBeepRestore(ULONG flags);
extern UCHAR WkTestBeepRead(USHORT port);
extern VOID WkTestBeepWrite(USHORT port, UCHAR value);
#define beepDisable WkTestBeepDisable
#define beepRestore WkTestBeepRestore
#define beepRead WkTestBeepRead
#define beepWrite WkTestBeepWrite
#else
#define beepDisable WkCcSaveDisable
#define beepRead WkCcInByte
#define beepWrite WkCcOutByte
static VOID beepRestore(ULONG flags)
{
    if (flags & 0x200UL) WkCcEnable();    /* x86 EFLAGS.IF */
}
#endif
#include "halbeep.c"

static NTSTATUS NTAPI W120_IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    DQ_START *p, **link, *stale = NULL;
    NTSTATUS status;
    KIRQL old;
    p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), WK_W120_TAG);
    if (!p) return STATUS_INSUFFICIENT_RESOURCES;
    status = IoCreateDevice(driver, extension, name, type, characteristics, exclusive, device);
    if (!NT_SUCCESS(status)) {
        ExFreePool(p);
        return status;
    }
    (void)memset(p, 0, sizeof(*p));
    old = KfAcquireSpinLock(&WkW120StartsLock);
    /* A record left at this address by a device deleted without the bound
     * IoDeleteDevice is another device's: dropped. */
    for (link = &WkW120Starts; *link; link = &(*link)->Next)
        if ((*link)->Device == *device) { stale = *link; *link = stale->Next; break; }
    WkW120StartInsert(&WkW120Starts, *device, p);
    KfReleaseSpinLock(&WkW120StartsLock, old);
    if (stale) ExFreePool(stale);
    return status;
}

static VOID NTAPI W120_IoDeleteDevice(PDEVICE_OBJECT device)
{
    DQ_START **link, *p = NULL;
    KIRQL old;
    old = KfAcquireSpinLock(&WkW120StartsLock);
    for (link = &WkW120Starts; *link; link = &(*link)->Next)
        if ((*link)->Device == device) { p = *link; *link = p->Next; break; }
    KfReleaseSpinLock(&WkW120StartsLock, old);
    if (p) ExFreePool(p);
    IoDeleteDevice(device);
}

#include "wdxpqueue.c"


/* XP DDK ntddk.h:19843-19864. The running HAL owns the transaction
 * and its byte count, including a short or refused write. */
static ULONG NTAPI W120_HalSetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG length)
{
    return HalSetBusDataByOffset(type, bus, slot, buffer, 0, length);
}
/* The 98-family IoDeleteDevice form (record 0083, section 3.3). NTKERN.VXD
 * runs a driver unload when a driver's last device is deleted and its
 * unload-invoked flag (DRVO_UNLOAD_INVOKED, Flags bit 0) is clear; Windows
 * unloads a driver only after an unload request, never inside its
 * DriverEntry. WKW120.VXD gives the guard, which sets the flag for a driver
 * whose DriverEntry is running, before the native delete; without the guard
 * (2000, the default level) the form is W120_IoDeleteDevice. */
VOID NTAPI W120_IoDeleteDevice98(PDEVICE_OBJECT device)
{
    WK_W120_DELETE_GUARD guard = WkW120DeleteGuard;
    if (guard && device && device->DriverObject) guard(device->DriverObject);
    W120_IoDeleteDevice(device);
}


static PVOID allocateEisaPrefix(ULONG size)
{
    return ExAllocatePoolWithTag(PagedPool, size, WK_W120_TAG);
}

static VOID freeEisaPrefix(PVOID buffer)
{
    ExFreePool(buffer);
}

static WK_XP_PCI_READ W120PciRead;

VOID NTAPI WkW120SetPciReader(WK_XP_PCI_READ read)
{
    W120PciRead = read;
}

/* hal.dll!HalGetBusData is one of the supplement's boot imports
 * (wkw120.common): NTKERN registers it on 98 first edition, Second Edition
 * and Millennium Edition, 2000's HAL exports it, and PELDR refuses the image
 * when it is missing. The resident module lookup cannot stand in for it:
 * _PELDR_GetModuleHandle answers 0 for hal.dll and ntoskrnl.exe on all three
 * 98-family systems (record 0039, section 2). */
static ULONG NTAPI W120_HalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    WK_XP_BUS_READ read = HalGetBusData;
    WK_XP_PCI_READ pciRead = W120PciRead;
    /* Offset zero also needs the hardware path before PCI enumeration. */
    if (type == PCIConfiguration && pciRead)
        return pciRead(bus, slot, buffer, offset, length);
    if (type == EisaConfiguration && offset) {
        if (KeGetCurrentIrql() != PASSIVE_LEVEL) return 0;
        return WkXpReadEisaOffset(read, allocateEisaPrefix, freeEisaPrefix,
            bus, slot, buffer, offset, length);
    }
    return WkXpReadBusPrefix(read, type, bus, slot, buffer, offset, length);
}

static WK_XP_CM_SOURCE W120CmBusSource;

VOID NTAPI WkW120SetCmBusSource(WK_XP_CM_SOURCE source)
{
    W120CmBusSource = source;
}

/* Bus zero answers a vendor ID at some device's function zero whenever a
 * PCI configuration mechanism exists. NTKERN's HalGetBusData (the boot
 * import above) returns no data or the all-ones ID for an empty slot. */
static BOOLEAN W120PciRoot(VOID)
{
    UCHAR id[2];
    ULONG slot;
    for (slot = 0; slot < 32; ++slot) {
        id[0] = id[1] = 0xff;
        if (W120_HalGetBusDataByOffset(PCIConfiguration, 0, slot, id, 0, sizeof(id)) >= sizeof(id) &&
            !(id[0] == 0xff && id[1] == 0xff) && (id[0] || id[1]))
            return TRUE;
    }
    return FALSE;
}

static NTSTATUS NTAPI W120_IoQueryDeviceDescription(INTERFACE_TYPE *type, PULONG number,
    PCONFIGURATION_TYPE controller, PULONG controllerNumber, PCONFIGURATION_TYPE peripheral,
    PULONG peripheralNumber, PIO_QUERY_DEVICE_ROUTINE callout, PVOID context)
{
    WK_XP_CM_SOURCE source = KeGetCurrentIrql() == PASSIVE_LEVEL ? W120CmBusSource : NULL;
    return WkXpQueryBuses(source, W120PciRoot, type, number, controller, controllerNumber, peripheral,
        peripheralNumber, callout, context);
}

static KIRQL NTAPI W120_KeRaiseIrqlToDpcLevel(VOID)
{
    return KfRaiseIrql(DISPATCH_LEVEL);
}

static VOID NTAPI W120_KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    *old = KfAcquireSpinLock(lock);
}

static VOID NTAPI W120_KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    KfReleaseSpinLock(lock, old);
}

static LONG FASTCALL W120_Exfi386InterlockedDecrementLong(PLONG value)
{
    return WkCcDecrementResult(value);
}

/* XP DDK ntddk.h:6844-6847. Addition wraps in 32 bits, and a retry
 * starts from the value that the failed compare-exchange observed. */
static LONG FASTCALL W120_InterlockedExchangeAdd(volatile LONG *value, LONG increment)
{
    LONG before = *value, observed;
    for (;;) {
        LONG updated = (LONG)((ULONG)before + (ULONG)increment);
        observed = WK_CMPXCHG(value, updated, before);
        if (observed == before) return observed;
        before = observed;
    }
}

/* XP DDK ZwOpenFile is the FILE_OPEN form of ZwCreateFile. NTKERN
 * owns the handles, object namespace, I/O status and allocation. */
static NTSTATUS NTAPI W120_ZwOpenFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, ULONG share, ULONG options)
{
    return ZwCreateFile(handle, access, attributes, iosb, NULL, 0, share, FILE_OPEN, options, NULL, 0);
}

/* The VxD supplies NTKERN's VMM debug sink before registering the forms. */
static void (WK_CDECL *WkW120DebugSink)(const char *);
#include "wdxpdebug.h"

static BOOLEAN WkXpDebugReady(void) { return WkW120DebugSink != NULL; }

static ULONG WkXpDebugLine(char *line, size_t count)
{
    size_t start, end;
    /* Out_Debug_String takes a C string. Send each span so an
     * embedded NUL in a counted argument cannot hide later text. */
    for (start = 0, end = 0; end <= count; ++end) {
        if (line[end] != 0) continue;
        if (end != start) WkW120DebugSink(line + start);
        start = end + 1;
    }
    return STATUS_SUCCESS;
}

VOID NTAPI WkW120SetDebugSink(void (WK_CDECL *sink)(const char *))
{
    WkW120DebugSink = sink;
}

#ifdef WKW120_TEST_HOOKS
VOID WkW120TestDebugMask(ULONG component, ULONG mask)
{
    if (component < WK_DP_END)
        WkW120ComponentMasks[component] = mask;
    else if (component == WK_DP_WIN2000)
        WkW120Win2000Mask = mask;
}
#endif

unsigned WkFormatAnsiChar(unsigned short c, unsigned char bytes[2])
{
    return WkXpFormatAnsiChar(c, bytes);
}

unsigned short WkFormatWideChar(unsigned char c)
{
    ANSI_STRING from;
    UNICODE_STRING to;
    WCHAR wide[2];

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return '?';
    from.Length = from.MaximumLength = 1;
    from.Buffer = (PCHAR)&c;
    to.Length = 0;
    to.MaximumLength = sizeof(wide);
    to.Buffer = wide;
    if (NT_SUCCESS(RtlAnsiStringToUnicodeString(&to, &from, FALSE)) &&
        to.Length == sizeof(WCHAR))
        return wide[0];
    return '?';
}

static ULONG WK_CDECL W120_DbgPrint(PCSTR format, ...)
{
    va_list args;
    va_start(args, format);
    (void)W120_vDbgPrintEx(WK_DP_WIN2000, 0, format, args);
    va_end(args);
    return STATUS_SUCCESS;
}

static int WK_CDECL W120_snprintf(char *buffer, size_t capacity, const char *format, ...)
{
    WK_FMT_OUTPUT output = { (unsigned char *)buffer, 0, capacity, 0, WK_FMT_XP, WkFormatAnsiChar, 0 };
    WK_FMT_FORMAT spec = { (const unsigned char *)format, 0 };
    va_list args;
    if (!buffer)
        return -1;
    va_start(args, format);
    wkFmtFormat(&output, spec, args);
    va_end(args);
    return wkFmtFinish(&output);
}

/* The native terminal path owns crash dispatch and receives the four
 * zero parameters implied by the XP DDK's one-argument entry. */
static VOID NTAPI W120_KeBugCheck(ULONG code)
{
    KeBugCheckEx(code, 0, 0, 0, 0);
}

/* XP DDK 5.1 x86, ntddk.h:11595-11630. The retail UP HAL saves
 * OldIrql alone. There is no other processor to queue or hand off to,
 * and the matching XP UP kernel's DPC-level entries are no-ops. */
static VOID FASTCALL W120_KeAcquireInStackQueuedSpinLock(PKSPIN_LOCK lock,
    PKLOCK_QUEUE_HANDLE handle)
{
    (void)lock;
    handle->OldIrql = KfRaiseIrql(DISPATCH_LEVEL);
}

static VOID FASTCALL W120_KeReleaseInStackQueuedSpinLock(PKLOCK_QUEUE_HANDLE handle)
{
    KfLowerIrql(handle->OldIrql);
}

static VOID FASTCALL W120_KeAcquireInStackQueuedSpinLockAtDpcLevel(PKSPIN_LOCK lock,
    PKLOCK_QUEUE_HANDLE handle)
{
    (void)lock;
    (void)handle;
}

static VOID FASTCALL W120_KeReleaseInStackQueuedSpinLockFromDpcLevel(PKLOCK_QUEUE_HANDLE handle)
{
    (void)handle;
}

static NTSTATUS NTAPI W120_KeDelayExecutionThread(KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER interval)
{
    /* This boot import binds before the VxD publishes our export thunk.
     * NTKERN reports an elapsed interval as STATUS_TIMEOUT. */
    NTSTATUS status = KeDelayExecutionThread(mode, alertable, interval);
    return status == STATUS_TIMEOUT ? STATUS_SUCCESS : status;
}

static KIRQL FASTCALL W120_KeAcquireSpinLockRaiseToSynch(PKSPIN_LOCK lock)
{
    (void)lock;
    return KfRaiseIrql(DISPATCH_LEVEL);
}

static KIRQL NTAPI W120_KeRaiseIrqlToSynchLevel(VOID)
{
    return KfRaiseIrql(DISPATCH_LEVEL);
}

static VOID NTAPI W120_KeLowerIrql(KIRQL irql)
{
    KfLowerIrql(irql);
}

/* XP DDK ntddk.h:6569-6579 and Me DDK wdm.h:3381-3389 both use
 * the high-low-high counter protocol. The IAT already binds this data. */
static VOID NTAPI W120_KeQueryTickCount(PLARGE_INTEGER count)
{
    LONG high;
    ULONG low;
    do {
        high = KeTickCount.High1Time;
        low = KeTickCount.LowPart;
    } while (high != KeTickCount.High2Time);
    count->HighPart = high;
    count->LowPart = low;
}

static NTSTATUS NTAPI W120_KeWaitForMutexObject(PRKMUTEX mutex, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    return KeWaitForSingleObject(mutex, reason, mode, alertable, timeout);
}

static NTSTATUS NTAPI W120_IoCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    return IofCallDriver(device, irp);
}

static PDEVICE_OBJECT NTAPI W120_IoGetAttachedDevice(PDEVICE_OBJECT device)
{
    PDEVICE_OBJECT upper;
    /* XP follows AttachedDevice without taking a reference. The caller
     * stabilizes the chain and the lifetime of the returned device. */
    while ((upper = device->AttachedDevice) != NULL)
        device = upper;
    return device;
}

/* 98-family UP only. NTKERN on FE and SE executes STI before returning
 * from IoAttachDeviceToDeviceStack, even if entered with interrupts off.
 * Use its public DEVICE_OBJECT updates (Win98 DDK WDM.H) under one saved
 * interrupt mask so dispatch cannot see the filter ahead of its lower link. */
static NTSTATUS NTAPI W120_IoAttachDeviceToDeviceStackSafe(PDEVICE_OBJECT source,
    PDEVICE_OBJECT target, PDEVICE_OBJECT *attached)
{
    ULONG flags = WkW120Disable();
    PDEVICE_OBJECT lower = W120_IoGetAttachedDevice(target);
    /* NTKERN IoDeleteDevice sets bit 1 of the DWORD at extension +0x0c
     * on FE (LCOD 0x977b), SE (0x9a93) and Me (0xa0da). The other XP
     * teardown states have no verified equivalent across these hosts. */
    const UCHAR *extension = (const UCHAR *)lower->DeviceObjectExtension;
    const ULONG teardown = 0x02u; /* DOE_DELETE_PENDING */
    if ((lower->Flags & DO_DEVICE_INITIALIZING) || !extension ||
        (*(const ULONG *)(extension + 0x0c) & teardown)) {
        *attached = NULL;
        WkW120Restore(flags);
        return STATUS_NO_SUCH_DEVICE;
    }
    source->StackSize = (CCHAR)(lower->StackSize + 1);
    source->AlignmentRequirement = lower->AlignmentRequirement;
    source->SectorSize = lower->SectorSize;
    *attached = lower;
    lower->AttachedDevice = source;
    WkW120Restore(flags);
    return STATUS_SUCCESS;
}

/* XP DDK ntddk.h:12135-12184. The legacy stdcall spellings use the
 * same UP interrupt exclusion and return conventions as the Exf forms. */
static ULONG NTAPI W120_ExInterlockedAddUlong(PULONG addend, ULONG value, PKSPIN_LOCK lock)
{
    return ExInterlockedAddUlong(addend, value, lock);
}

static PLIST_ENTRY NTAPI W120_ExInterlockedInsertHeadList(PLIST_ENTRY head,
    PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    return ExInterlockedInsertHeadList(head, entry, lock);
}

static PLIST_ENTRY NTAPI W120_ExInterlockedInsertTailList(PLIST_ENTRY head,
    PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    return ExInterlockedInsertTailList(head, entry, lock);
}

static PLIST_ENTRY NTAPI W120_ExInterlockedRemoveHeadList(PLIST_ENTRY head, PKSPIN_LOCK lock)
{
    return ExInterlockedRemoveHeadList(head, lock);
}

/* XP SP3's interlocked extension holds the ordinary spin lock across
 * alignment checks and carving. It links a header even if no block
 * fits after it, and adds the usable length with ULONG arithmetic. */
static NTSTATUS NTAPI W120_ExInterlockedExtendZone(WK_ZONE *zone, PVOID segment,
    ULONG bytes, PKSPIN_LOCK lock)
{
    KIRQL old = KfAcquireSpinLock(lock);
    NTSTATUS status = STATUS_UNSUCCESSFUL;
    if (!((ULONG_PTR)segment & 7) && !(bytes & 7) && zone->BlockSize <= bytes) {
        ULONG used = zoneUsed(bytes, zone->BlockSize);
        carveZone(zone, segment, used);
        zone->TotalSegmentSize += used;
        status = STATUS_SUCCESS;
    }
    KfReleaseSpinLock(lock, old);
    return status;
}

/* The forms of this file, by name, for the generated table's Form 1. */
static const WK_RTL_EXPORT WkW120Forms[] = {
    { "SeSinglePrivilegeCheck", (PVOID)W120_SeSinglePrivilegeCheck },
    { "KeEnterCriticalRegion", (PVOID)W120_KeEnterCriticalRegion },
    { "KeLeaveCriticalRegion", (PVOID)W120_KeLeaveCriticalRegion },
    { "IoReportTargetDeviceChangeAsynchronous", (PVOID)W120_IoReportTargetDeviceChangeAsynchronous },
    { "PoRegisterSystemState", (PVOID)W120_PoRegisterSystemState },
    { "PoUnregisterSystemState", (PVOID)W120_PoUnregisterSystemState },
    { "ExInterlockedExtendZone", (PVOID)W120_ExInterlockedExtendZone },
    { "IoCallDriver", (PVOID)W120_IoCallDriver },
    { "KeAcquireSpinLockRaiseToSynch", (PVOID)W120_KeAcquireSpinLockRaiseToSynch },
    { "KeDelayExecutionThread", (PVOID)W120_KeDelayExecutionThread },
    { "KeAcquireInStackQueuedSpinLock", (PVOID)W120_KeAcquireInStackQueuedSpinLock },
    { "KeReleaseInStackQueuedSpinLock", (PVOID)W120_KeReleaseInStackQueuedSpinLock },
    { "KeAcquireInStackQueuedSpinLockAtDpcLevel", (PVOID)W120_KeAcquireInStackQueuedSpinLockAtDpcLevel },
    { "KeReleaseInStackQueuedSpinLockFromDpcLevel", (PVOID)W120_KeReleaseInStackQueuedSpinLockFromDpcLevel },
    { "ExInterlockedAddUlong", (PVOID)W120_ExInterlockedAddUlong },
    { "ExInterlockedInsertHeadList", (PVOID)W120_ExInterlockedInsertHeadList },
    { "ExInterlockedInsertTailList", (PVOID)W120_ExInterlockedInsertTailList },
    { "ExInterlockedRemoveHeadList", (PVOID)W120_ExInterlockedRemoveHeadList },
    { "IoAttachDeviceToDeviceStackSafe", (PVOID)W120_IoAttachDeviceToDeviceStackSafe },
    { "IoMakeAssociatedIrp", (PVOID)W120_IoMakeAssociatedIrp },
    { "IoGetAttachedDevice", (PVOID)W120_IoGetAttachedDevice },
    { "KeLowerIrql", (PVOID)W120_KeLowerIrql },
    { "KeQueryTickCount", (PVOID)W120_KeQueryTickCount },
    { "KeRaiseIrqlToSynchLevel", (PVOID)W120_KeRaiseIrqlToSynchLevel },
    { "KeWaitForMutexObject", (PVOID)W120_KeWaitForMutexObject },
    { "HalMakeBeep", (PVOID)wkHalMakeBeep },
    { "IoAllocateController", (PVOID)wkAllocateController },
    { "IoCreateController", (PVOID)wkCreateController },
    { "IoDeleteController", (PVOID)wkDeleteController },
    { "IoFreeController", (PVOID)wkFreeController },
    { "DbgPrint", (PVOID)W120_DbgPrint },
    { "DbgPrintEx", (PVOID)W120_DbgPrintEx },
    { "vDbgPrintEx", (PVOID)W120_vDbgPrintEx },
    { "vDbgPrintExWithPrefix", (PVOID)W120_vDbgPrintExWithPrefix },
    { "DbgQueryDebugFilterState", (PVOID)W120_DbgQueryDebugFilterState },
    { "DbgSetDebugFilterState", (PVOID)W120_DbgSetDebugFilterState },
    { "_snprintf", (PVOID)W120_snprintf },
    { "KeBugCheck", (PVOID)W120_KeBugCheck },
    { "ZwOpenFile", (PVOID)W120_ZwOpenFile },
    { "ExInitializeZone", (PVOID)wkExInitializeZone },
    { "ExExtendZone", (PVOID)wkExExtendZone },
    { "ExFreePoolWithTag", (PVOID)W120_ExFreePoolWithTag },
    { "ExIsProcessorFeaturePresent", (PVOID)W120_ExIsProcessorFeaturePresent },
    { "ExTryToAcquireFastMutex", (PVOID)W120_ExTryToAcquireFastMutex },
    { "RtlLargeIntegerDivide", (PVOID)W120_RtlLargeIntegerDivide },
    { "ExUuidCreate", (PVOID)W120_ExUuidCreate },
    { "ExVerifySuite", (PVOID)W120_ExVerifySuite },
    { "HalSetBusData", (PVOID)W120_HalSetBusData },
    { "HalGetBusDataByOffset", (PVOID)W120_HalGetBusDataByOffset },
    { "IoQueryDeviceDescription", (PVOID)W120_IoQueryDeviceDescription },
    { "ExfInterlockedCompareExchange64", (PVOID)W120_ExfInterlockedCompareExchange64 },
    { "MmIsThisAnNtAsSystem", (PVOID)W120_MmIsThisAnNtAsSystem },
    { "PsGetVersion", (PVOID)W120_PsGetVersion },
    { "RtlGetVersion", (PVOID)W120_RtlGetVersion },
    { "RtlVerifyVersionInfo", (PVOID)W120_RtlVerifyVersionInfo },
    { "RtlGetCallersAddress", (PVOID)WkXp9xGetCallersAddress },
    { "ObGetObjectSecurity", (PVOID)W120_ObGetObjectSecurity },
    { "ObReleaseObjectSecurity", (PVOID)W120_ObReleaseObjectSecurity },
    { "VerSetConditionMask", (PVOID)W120_VerSetConditionMask },
    { "Exfi386InterlockedDecrementLong", (PVOID)W120_Exfi386InterlockedDecrementLong },
    { "InterlockedExchangeAdd", (PVOID)W120_InterlockedExchangeAdd },
    { "KeAcquireSpinLock", (PVOID)W120_KeAcquireSpinLock },
    { "KeRaiseIrqlToDpcLevel", (PVOID)W120_KeRaiseIrqlToDpcLevel },
    { "KeReleaseSpinLock", (PVOID)W120_KeReleaseSpinLock },
    { "InterlockedPopEntrySList", (PVOID)W120_InterlockedPopEntrySList },
    { "InterlockedPushEntrySList", (PVOID)W120_InterlockedPushEntrySList },
    { "IoAcquireRemoveLockEx", (PVOID)WkIoAcquireRemoveLockEx },
    { "IoAllocateWorkItem", (PVOID)W120_IoAllocateWorkItem },
    { "IoCreateNotificationEvent", (PVOID)W120_IoCreateNotificationEvent },
    { "IoCreateSynchronizationEvent", (PVOID)W120_IoCreateSynchronizationEvent },
    { "IoForwardIrpSynchronously", (PVOID)W120_IoForwardIrpSynchronously },
    { "IoFreeWorkItem", (PVOID)W120_IoFreeWorkItem },
    { "IoInitializeRemoveLockEx", (PVOID)WkIoInitializeRemoveLockEx },
    { "IoIsWdmVersionAvailable", (PVOID)W120_IoIsWdmVersionAvailable },
    { "IoQueueWorkItem", (PVOID)W120_IoQueueWorkItem },
    { "IoReleaseRemoveLockAndWaitEx", (PVOID)WkIoReleaseRemoveLockAndWaitEx },
    { "IoReleaseRemoveLockEx", (PVOID)WkIoReleaseRemoveLockEx },
    { "IoReuseIrp", (PVOID)W120_IoReuseIrp },
    { "IoSetCompletionRoutineEx", (PVOID)W120_IoSetCompletionRoutineEx },
    { "KeAcquireSpinLockAtDpcLevel", (PVOID)W120_KeAcquireSpinLockAtDpcLevel },
    { "KeFlushWriteBuffer", (PVOID)W120_KeFlushWriteBuffer },
    { "IoAllocateErrorLogEntry", (PVOID)W120_IoAllocateErrorLogEntry },
    { "IoConnectInterrupt", (PVOID)W120_IoConnectInterrupt },
    { "IoCreateDevice", (PVOID)W120_IoCreateDevice },
    { "IoDeleteDevice", (PVOID)W120_IoDeleteDevice },
    { "IoDisconnectInterrupt", (PVOID)W120_IoDisconnectInterrupt },
    { "IoFreeErrorLogEntry", (PVOID)W120_IoFreeErrorLogEntry },
    { "IoSetStartIoAttributes", (PVOID)ioSetStartIoAttributes },
    { "IoStartNextPacket", (PVOID)ioStartNextPacket },
    { "IoStartNextPacketByKey", (PVOID)ioStartNextPacketByKey },
    { "IoStartPacket", (PVOID)ioStartPacket },
    { "IoWriteErrorLogEntry", (PVOID)W120_IoWriteErrorLogEntry },
    { "KeAcquireInterruptSpinLock", (PVOID)W120_KeAcquireInterruptSpinLock },
    { "KeInitializeDeviceQueue", (PVOID)keInitializeDeviceQueue },
    { "KeInsertByKeyDeviceQueue", (PVOID)keInsertByKeyDeviceQueue },
    { "KeInsertDeviceQueue", (PVOID)keInsertDeviceQueue },
    { "KeReadStateEvent", (PVOID)W120_KeReadStateEvent },
    { "KeReleaseInterruptSpinLock", (PVOID)W120_KeReleaseInterruptSpinLock },
    { "KeReleaseSpinLockFromDpcLevel", (PVOID)W120_KeReleaseSpinLockFromDpcLevel },
    { "KeRemoveByKeyDeviceQueue", (PVOID)keRemoveByKeyDeviceQueue },
    { "KeRemoveByKeyDeviceQueueIfBusy", (PVOID)keRemoveByKeyDeviceQueueIfBusy },
    { "KeRemoveDeviceQueue", (PVOID)keRemoveDeviceQueue },
    { "KeRemoveEntryDeviceQueue", (PVOID)keRemoveEntryDeviceQueue },
    { "MmAdvanceMdl", (PVOID)WkW120AdvanceMdl },
    { "MmAllocatePagesForMdl", (PVOID)W120_MmAllocatePagesForMdl },
    { "MmAllocateNonCachedMemory", (PVOID)W120_MmAllocateNonCachedMemory },
    { "MmFreeNonCachedMemory", (PVOID)W120_MmFreeNonCachedMemory },
    { "MmAllocateContiguousMemorySpecifyCache", (PVOID)W120_MmAllocateContiguousMemorySpecifyCache },
    { "MmFreeContiguousMemorySpecifyCache", (PVOID)W120_MmFreeContiguousMemorySpecifyCache },
    { "MmFreePagesFromMdl", (PVOID)W120_MmFreePagesFromMdl },
    { "MmGetSystemRoutineAddress", (PVOID)W120_MmGetSystemRoutineAddress },
    { "MmIsAddressValid", (PVOID)W120_MmIsAddressValid },
    { "MmIsNonPagedSystemAddressValid", (PVOID)W120_MmIsNonPagedSystemAddressValid },
    { "MmMapVideoDisplay", (PVOID)W120_MmMapVideoDisplay },
    { "MmUnmapVideoDisplay", (PVOID)W120_MmUnmapVideoDisplay },
    { "MmMapLockedPages", (PVOID)W120_MmMapLockedPages },
    { "MmMapLockedPagesSpecifyCache", (PVOID)W120_MmMapLockedPagesSpecifyCache },
    { "RtlFillMemory", (PVOID)W120_RtlFillMemory },
    { "ZwDeleteValueKey", (PVOID)W120_ZwDeleteValueKey },
    { 0, 0 }
};

static PVOID WkW120LookupForm(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkW120Forms; e->Name; ++e)
        if (WkW120StrEq(e->Name, name))
            return e->Address;
    return NULL;
}

/* NTKERN owns the key and its handle. This bridge covers absolute machine
 * paths. A different root or borrowed handle must never reach ZwClose. */
static NTSTATUS W120RegistryKey(ULONG relative, PCWSTR path, BOOLEAN create)
{
    static const char machine[] = "\\registry\\machine\\";
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG chars;
    NTSTATUS status;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (relative != RTL_REGISTRY_ABSOLUTE) return STATUS_NOT_SUPPORTED;
    if (!path) return STATUS_INVALID_PARAMETER;
    for (chars = 0; machine[chars]; ++chars) {
        WCHAR c = path[chars];
        if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + ('a' - 'A'));
        if (c != (WCHAR)machine[chars]) return STATUS_NOT_SUPPORTED;
    }
    if (!path[chars]) return STATUS_INVALID_PARAMETER;
    while (chars < 0x7fff && path[chars]) ++chars;
    if (chars == 0x7fff && path[chars]) return STATUS_NAME_TOO_LONG;
    name.Buffer = (PWSTR)path;
    name.Length = name.MaximumLength = (USHORT)(chars * sizeof(WCHAR));
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (create)
        status = ZwCreateKey(&key, KEY_WRITE, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    else
        status = ZwOpenKey(&key, KEY_READ, &attributes);
    if (!NT_SUCCESS(status)) return status;
    ZwClose(key);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI W120_RtlCheckRegistryKey(ULONG relative, PCWSTR path)
{
    return W120RegistryKey(relative, path, FALSE);
}

NTSTATUS NTAPI W120_RtlCreateRegistryKey(ULONG relative, PCWSTR path)
{
    return W120RegistryKey(relative, path, TRUE);
}

static PVOID WkW120LookupApprox(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkW120ApproxForms; e->Name; ++e)
        if (WkW120StrEq(e->Name, name))
            return e->Address;
    if (WkW120StrEq(name, "RtlCheckRegistryKey")) return (PVOID)W120_RtlCheckRegistryKey;
    if (WkW120StrEq(name, "RtlCreateRegistryKey")) return (PVOID)W120_RtlCreateRegistryKey;
    if (WkW120StrEq(name, "IoFreeErrorLogEntry")) return (PVOID)W120_IoFreeErrorLogEntry;
    return WkRtlXpApproximateLookup(name, TRUE);
}

/* A table entry's default form: a form of this file, a portable table's
 * name, or none for a name served only by its approximation. */
static PVOID WkW120Default(const WK_W120_TABENT *e)
{
    if (e->Form == WK_W120_FORM_APPROX_ONLY)
        return NULL;
    return e->Form ? WkW120LookupForm(e->Name) : WkW120LookupTable(e->Name);
}

ULONG Wk600ReportedLevel(VOID)
{
    const WK_W120_REGISTERED_SNAPSHOT *snapshot =
        (const WK_W120_REGISTERED_SNAPSHOT *)WkW120ReadPtr(&WkW120RegisteredPtr);
    if (!snapshot) return 0;
    if (!snapshot->ReservationNames) return snapshot->Level;
    return WkW120ReservationsPublished() ? WK_LOAD(&WkW120RegisteredReservationLevel) : 0;
}

static WK_XP_VERSION_FACTS WkW600VersionFacts;

VOID NTAPI WkW120SetNativeVersion(ULONG major, ULONG minor, ULONG build)
{
    WkW600VersionFacts.Major = major;
    WkW600VersionFacts.Minor = minor;
    WkW600VersionFacts.Build = build;
    WkW600VersionFacts.Platform = 1; /* VER_PLATFORM_WIN32_WINDOWS */
    WkW600VersionFacts.ExtendedAvailable = 1;
}

const WK_XP_VERSION_FACTS *WkW600NativeVersion(VOID)
{
    return WkW600VersionFacts.Major ? &WkW600VersionFacts : NULL;
}

PVOID NTAPI WkW600AllocateContiguous(SIZE_T bytes, PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache);

PVOID Wk600LookupBase(const char *name)
{
    const WK_W120_IMPORT *e;
    for (e = WkW120Imports; e->Name; ++e)
        if (WkW120StrEq(e->Name, name))
            return *e->Slot;
    if (WkW120StrEq(name, "MmAllocateContiguousMemorySpecifyCache"))
        return (PVOID)WkW600AllocateContiguous;
    if (WkW120StrEq(name, "ExAllocatePoolWithTag"))
        return WkW120BootImport(0, name);
    if (WkW120StrEq(name, "MmAllocatePagesForMdl") || WkW120StrEq(name, "MmFreePagesFromMdl"))
        return WkW120LookupForm(name);
    if (WkW120StrEq(name, "ZwDeleteValueKey"))
        return (PVOID)W120_ZwDeleteValueKey;
    /* The verified system pair (record 0109, section 4), or none. */
    if (WkW120StrEq(name, "KeEnterCriticalRegion"))
        return WkW120HasCritical98() ? (PVOID)W120_KeEnterCriticalRegion : NULL;
    if (WkW120StrEq(name, "KeLeaveCriticalRegion"))
        return WkW120HasCritical98() ? (PVOID)W120_KeLeaveCriticalRegion : NULL;
    return WkW120LookupApprox(name);
}

/* What a thunk jumps to on this family (record 0042, section 4.3): on the 98
 * family the approximation where it serves the family (the VxD registers it
 * only with the option), else the default; on 2000 the default where the
 * name is answered by default, the approximation for an option name, else
 * whichever exists (a name 2000 has of its own, never bound there). NULL
 * when an implementation the table names is missing, which fails the
 * initialization. */
static PVOID WkW120Choose(const WK_W120_TABENT *e, BOOLEAN family98, ULONG options)
{
    PVOID form, approx;
    if (family98 && options == 2) {
        if (WkW120StrEq(e->Name, "IoAllocateWorkItem")) return (PVOID)W600_IoAllocateWorkItem;
        if (WkW120StrEq(e->Name, "IoFreeWorkItem")) return (PVOID)W600_IoFreeWorkItem;
        if (WkW120StrEq(e->Name, "IoQueueWorkItem")) return (PVOID)W600_IoQueueWorkItem;
    }
    if (family98 && (!W120VersionBuild || options == 2) &&
        (WkW120StrEq(e->Name, "PsGetVersion") || WkW120StrEq(e->Name, "RtlGetVersion") ||
         WkW120StrEq(e->Name, "RtlVerifyVersionInfo"))) {
        const WK_RTL_EXPORT *p;
        for (p = Wk600VersionExports; p->Name; ++p)
            if (WkW120StrEq(p->Name, e->Name)) return p->Address;
    }
    if (e->Form == WK_W120_FORM_600 || (family98 && options == 2 &&
        WkW120StrEq(e->Name, "KeAreApcsDisabled"))) {
        const WK_RTL_EXPORT *p;
        for (p = WkW120Conditional600Exports; p->Name; ++p)
            if (WkW120StrEq(p->Name, e->Name))
                return p->Address;
        for (p = Wk600Exports; p->Name; ++p)
            if (WkW120StrEq(p->Name, e->Name))
                return p->Address;
        for (p = Wk600VersionExports; p->Name; ++p)
            if (WkW120StrEq(p->Name, e->Name))
                return p->Address;
        return NULL;
    }
    form = WkW120Default(e);
    approx = e->Approx ? WkW120LookupApprox(e->Name) : NULL;
    if (e->Form != WK_W120_FORM_APPROX_ONLY && !form)
        return NULL;
    if (e->Approx && !approx)
        return NULL;
    if (family98 && WkW120StrEq(e->Name, "IoFreeErrorLogEntry")) return form;
    if (family98)
        return (e->Approx & WK_W120_APPROX_98) ? approx : form;
    if (WkW120StrEq(e->Name, "RtlHashUnicodeString"))
        return (PVOID)W120_RtlHashUnicodeString;
    if (e->In2000)
        return form;
    if (e->Approx & WK_W120_APPROX_2000)
        return approx;
    return form ? form : approx;
}

/* ------------------------------------------------------------------ */
/* The 2000 ProductSuite strings mapped to SUITE_TYPE bits             */
/* ------------------------------------------------------------------ */

/* The suite names are pure ASCII, kept as char so that the host test needs
 * no wide literal; the registry's WCHAR text is compared to each. */
typedef struct { const char *Text; ULONG Bit; } WK_W120_SUITE;

static const WK_W120_SUITE WkW120SuiteMap[] = {
    { "Small Business", 0x0001 },
    { "Enterprise", 0x0002 },
    { "BackOffice", 0x0004 },
    { "Communication Server", 0x0008 },
    { "Terminal Server", 0x0010 },
    { "Small Business(Restricted)", 0x0020 },
    { "EmbeddedNT", 0x0040 },
    { "DataCenter", 0x0080 },
    { "Personal", 0x0200 },
    { "Blade", 0x0400 },
    { "Storage Server", 0x2000 },
    { "Compute Server", 0x4000 },
    { "WH Server", 0x8000 },
    { 0, 0 }
};

static ULONG WkW120SuiteBit(PWSTR text, PWSTR end)
{
    const WK_W120_SUITE *s;
    ULONG chars = (ULONG)(end - text);
    for (s = WkW120SuiteMap; s->Text; ++s) {
        ULONG i;
        for (i = 0; i < chars && text[i] && s->Text[i] &&
                    text[i] == (WCHAR)(unsigned char)s->Text[i]; ++i)
            ;
        if (!s->Text[i] && i < chars && !text[i])
            return s->Bit;
    }
    return 0;
}

/* The registry paths, as WCHAR arrays so that no host needs a wide literal. */
static const WCHAR WkW120ProductOptionsPath[] = {
    '\\', 'R', 'e', 'g', 'i', 's', 't', 'r', 'y', '\\', 'M', 'a', 'c', 'h', 'i', 'n', 'e',
    '\\', 'S', 'y', 's', 't', 'e', 'm', '\\', 'C', 'u', 'r', 'r', 'e', 'n', 't', 'C', 'o',
    'n', 't', 'r', 'o', 'l', 'S', 'e', 't', '\\', 'C', 'o', 'n', 't', 'r', 'o', 'l', '\\',
    'P', 'r', 'o', 'd', 'u', 'c', 't', 'O', 'p', 't', 'i', 'o', 'n', 's', 0
};
static const WCHAR WkW120ProductSuiteValue[] = { 'P', 'r', 'o', 'd', 'u', 'c', 't', 'S', 'u', 'i', 't', 'e', 0 };

static void WkW120ReadServicePack(void)
{
    static const WCHAR windows[] = {
        '\\', 'R', 'e', 'g', 'i', 's', 't', 'r', 'y', '\\', 'M', 'a', 'c', 'h', 'i', 'n', 'e', '\\',
        'S', 'y', 's', 't', 'e', 'm', '\\', 'C', 'u', 'r', 'r', 'e', 'n', 't', 'C', 'o', 'n', 't', 'r', 'o', 'l', 'S',
        'e', 't', '\\', 'C', 'o', 'n', 't', 'r', 'o', 'l', '\\', 'W', 'i', 'n', 'd', 'o', 'w', 's', 0
    };
    static const WCHAR csd[] = { 'C', 'S', 'D', 'V', 'e', 'r', 's', 'i', 'o', 'n', 0 };
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, name;
    HANDLE key;
    ULONG bytes, value;
    ULONG buffer[8];
    KEY_VALUE_PARTIAL_INFORMATION *info = (KEY_VALUE_PARTIAL_INFORMATION *)buffer;
    NTSTATUS status;
    RtlInitUnicodeString(&path, windows);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_READ, &attributes))) return;
    RtlInitUnicodeString(&name, csd);
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, info, sizeof(buffer), &bytes);
    ZwClose(key);
    if (!NT_SUCCESS(status) || bytes > sizeof(buffer) ||
        bytes < (ULONG)(info->Data - (PUCHAR)buffer) + sizeof(value) ||
        info->Type != 4 /* REG_DWORD, Windows 2000 DDK */ || info->DataLength != sizeof(value))
        return;
    value = *(ULONG *)info->Data;
    if (value > 0xffff) return;
    WkW120ServicePack = value;
    WkW120HaveServicePack = TRUE;
}

static void WkW120ReadProductSuite(void)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, value;
    HANDLE key;
    NTSTATUS status;
    UCHAR buffer[16 + 512];
    KEY_VALUE_PARTIAL_INFORMATION *info = (KEY_VALUE_PARTIAL_INFORMATION *)buffer;
    ULONG bytes = sizeof(buffer);
    ULONG available;
    PWSTR p, end;
    WkW120Suites = 0;
    RtlInitUnicodeString(&path, WkW120ProductOptionsPath);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &attributes);
    if (!NT_SUCCESS(status))
        return;
    RtlInitUnicodeString(&value, WkW120ProductSuiteValue);
    status = ZwQueryValueKey(key, &value, KeyValuePartialInformation, info, bytes, &bytes);
    ZwClose(key);
    if (!NT_SUCCESS(status))
        return;
    /* The registry's answer is trusted only within the buffer it was read
     * into: a multi-string of whole WCHARs, none of its strings overrunning. */
    if (info->Type != REG_MULTI_SZ)
        return;
    if (info->DataLength & 1)
        return;
    available = sizeof(buffer) - (ULONG)(info->Data - buffer);
    if (info->DataLength > available)
        return;
    p = (PWSTR)info->Data;
    end = p + info->DataLength / sizeof(WCHAR);
    while (p < end && *p) {
        WkW120Suites |= WkW120SuiteBit(p, end);
        while (p < end && *p) ++p;
        ++p;
    }
}

/* ------------------------------------------------------------------ */
/* The private interfaces (design record 0042, section 4.9)            */
/* ------------------------------------------------------------------ */

/* One guard word over the two settings and the state's 0-to-1 move, taken by
 * an interlocked compare-exchange and spun on by a 1 ms delay (record 0042,
 * section 4.9): a setter either stores before the move, taken whole into the
 * initialization's copy, or sees the state moved and changes nothing. */
static volatile LONG WkW120Guard;

static void WkW120TakeGuard(void)
{
    LARGE_INTEGER delay;
    for (;;) {
        if (WK_CMPXCHG(&WkW120Guard, 1, 0) == 0)
            return;
        delay.QuadPart = -10000;                    /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
}

static PVOID WkW120BootImport(ULONG module, const char *name)
{
    const WK_W120_IMPORT *e;
    for (e = WkW120Imports; e->Name; ++e)
        if (e->Module == module && WkW120StrEq(e->Name, name))
            return e->Slot ? *e->Slot : NULL;
    return NULL;
}

/* Windows 2000 DDK ntddk.h: ExAllocatePoolWithTag and ExFreePool.
 * M1 must qualify final release at every reachable IRQL before activation. */
typedef PVOID (NTAPI *WK_THREAD_POOL_ALLOCATE)(POOL_TYPE, SIZE_T, ULONG);
typedef VOID (NTAPI *WK_THREAD_POOL_FREE)(PVOID);
static WK_THREAD_POOL_ALLOCATE threadPoolAllocate;
static WK_THREAD_POOL_FREE threadPoolFree;

PVOID NTAPI WkW120ThreadAllocate(PVOID context, SIZE_T bytes)
{
    PVOID address;

    (void)context;
    if (WK_LOAD(&WkW120ThreadPrepared) != WK_THREAD_PREPARED || !bytes)
        return NULL;
#ifdef MUTATE_THREAD_POOL_PAGED
    address = threadPoolAllocate(PagedPool, bytes, 0x74546B57UL);
#else
    address = threadPoolAllocate(NonPagedPool, bytes, 0x74546B57UL); /* WkTt */
#endif
    if ((ULONG_PTR)address & 3) {
        threadPoolFree(address);
        return NULL;
    }
    return address;
}

VOID NTAPI WkW120ThreadFree(PVOID context, PVOID address)
{
    (void)context;
    if (WK_LOAD(&WkW120ThreadPrepared) == WK_THREAD_PREPARED && address)
        threadPoolFree(address);
}

#ifdef WK_W120_THREAD_CANDIDATE
static WK_W120_THREAD_PRINT_LOG threadPrintLog;

VOID NTAPI WkW120SetThreadPrintLog(WK_W120_THREAD_PRINT_LOG log)
{
    threadPrintLog = log;
}

#ifdef WKW120_TEST_HOOKS
int WkW120TestCheckThreadPrint(unsigned profile,
    const WK_W120_THREAD_WORD addresses[WK_THREAD_PRINT_COUNT], WK_W120_THREAD_PRINT_LOG log);
#endif
#endif

unsigned NTAPI WkW120PrepareThreadGroup(const WKW120_THREAD_PLATFORM *platform)
{
    WKW120_THREAD_BOOT boot;
    WK_THREAD_POOL_ALLOCATE allocate;
    WK_THREAD_POOL_FREE freePool;
#ifdef WK_W120_THREAD_CANDIDATE
    WK_W120_THREAD_WORD addresses[WK_THREAD_PRINT_COUNT];
#endif

    if (WkW120SystemLookup || !WkW120OptedIn() || WK_LOAD(&WkW120ThreadPrepared) || !platform ||
#ifdef WK_W120_THREAD_CANDIDATE
        platform->Abi != WK_W120_THREAD_CANDIDATE_ABI ||
#else
        platform->Abi != WK_W120_THREAD_QUALIFIED_ABI ||
#endif
        !platform->CurrentVmmThread) return 0;
    if (!((platform->Profile == WKW120_THREAD_SE && W120VersionMinor == 10 && W120VersionBuild == 2222) ||
          (platform->Profile == WKW120_THREAD_ME && W120VersionMinor == 90 && W120VersionBuild == 3000)))
        return 0;

    boot.Create = (NTSTATUS (NTAPI *)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE,
        PCLIENT_ID, PKSTART_ROUTINE, PVOID))WkW120BootImport(0, "PsCreateSystemThread");
    boot.Terminate = (NTSTATUS (NTAPI *)(NTSTATUS))WkW120BootImport(0, "PsTerminateSystemThread");
    boot.ReferenceHandle = (NTSTATUS (NTAPI *)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION))WkW120BootImport(0, "ObReferenceObjectByHandle");
    boot.ReferencePointer = (NTSTATUS (NTAPI *)(PVOID, ACCESS_MASK, POBJECT_TYPE,
        KPROCESSOR_MODE))WkW120BootImport(0, "ObReferenceObjectByPointer");
    boot.Reference = (VOID (FASTCALL *)(PVOID))WkW120BootImport(0, "ObfReferenceObject");
    boot.Dereference = (VOID (FASTCALL *)(PVOID))WkW120BootImport(0, "ObfDereferenceObject");
    boot.Close = (NTSTATUS (NTAPI *)(HANDLE))WkW120BootImport(0, "ZwClose");
    boot.Wait = (NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN,
        PLARGE_INTEGER))WkW120BootImport(0, "KeWaitForSingleObject");
    boot.WaitMultiple = (NTSTATUS (NTAPI *)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON,
        KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK))WkW120BootImport(0, "KeWaitForMultipleObjects");
    boot.RawZwWait = WkW120BootImport(0, "ZwWaitForSingleObject");
    boot.CurrentThread = (PKTHREAD (NTAPI *)(VOID))WkW120BootImport(0, "KeGetCurrentThread");
    boot.InitializeEvent = (VOID (NTAPI *)(PRKEVENT, EVENT_TYPE, BOOLEAN))
        WkW120BootImport(0, "KeInitializeEvent");
    boot.SetEvent = (LONG (NTAPI *)(PRKEVENT, KPRIORITY, BOOLEAN))WkW120BootImport(0, "KeSetEvent");

#ifdef WK_W120_THREAD_CANDIDATE
    boot.CurrentProcess = (PVOID (NTAPI *)(VOID))WkW120BootImport(0, "IoGetCurrentProcess");
    boot.CurrentIrql = (KIRQL (NTAPI *)(VOID))WkW120BootImport(1, "KeGetCurrentIrql");
#endif
    allocate = (WK_THREAD_POOL_ALLOCATE)WkW120BootImport(0, "ExAllocatePoolWithTag");
    freePool = (WK_THREAD_POOL_FREE)WkW120BootImport(0, "ExFreePool");

#ifdef WK_W120_THREAD_CANDIDATE
    /* Check the captured vector before any native is installed or called. */
    addresses[WK_THREAD_PRINT_PsCreateSystemThread] = (WK_W120_THREAD_WORD)boot.Create;
    addresses[WK_THREAD_PRINT_PsTerminateSystemThread] = (WK_W120_THREAD_WORD)boot.Terminate;
    addresses[WK_THREAD_PRINT_ObReferenceObjectByHandle] = (WK_W120_THREAD_WORD)boot.ReferenceHandle;
    addresses[WK_THREAD_PRINT_ObReferenceObjectByPointer] = (WK_W120_THREAD_WORD)boot.ReferencePointer;
    addresses[WK_THREAD_PRINT_ObfReferenceObject] = (WK_W120_THREAD_WORD)boot.Reference;
    addresses[WK_THREAD_PRINT_ObfDereferenceObject] = (WK_W120_THREAD_WORD)boot.Dereference;
    addresses[WK_THREAD_PRINT_ZwClose] = (WK_W120_THREAD_WORD)boot.Close;
    addresses[WK_THREAD_PRINT_KeWaitForSingleObject] = (WK_W120_THREAD_WORD)boot.Wait;
    addresses[WK_THREAD_PRINT_KeWaitForMultipleObjects] = (WK_W120_THREAD_WORD)boot.WaitMultiple;
    addresses[WK_THREAD_PRINT_ZwWaitForSingleObject] = (WK_W120_THREAD_WORD)boot.RawZwWait;
    addresses[WK_THREAD_PRINT_KeGetCurrentThread] = (WK_W120_THREAD_WORD)boot.CurrentThread;
    addresses[WK_THREAD_PRINT_KeInitializeEvent] = (WK_W120_THREAD_WORD)boot.InitializeEvent;
    addresses[WK_THREAD_PRINT_KeSetEvent] = (WK_W120_THREAD_WORD)boot.SetEvent;
    addresses[WK_THREAD_PRINT_IoGetCurrentProcess] = (WK_W120_THREAD_WORD)boot.CurrentProcess;
    addresses[WK_THREAD_PRINT_KeGetCurrentIrql] = (WK_W120_THREAD_WORD)boot.CurrentIrql;
    addresses[WK_THREAD_PRINT_ExAllocatePoolWithTag] = (WK_W120_THREAD_WORD)allocate;
    addresses[WK_THREAD_PRINT_ExFreePool] = (WK_W120_THREAD_WORD)freePool;
#ifdef WKW120_TEST_HOOKS
    if (!WkW120TestCheckThreadPrint(platform->Profile, addresses, threadPrintLog)) return 0;
#else
    if (!WkW120CheckThreadPrint(platform->Profile, addresses, WkW120ReadThreadPrint, threadPrintLog))
        return 0;
#endif
#endif

    if (!allocate || !freePool || !boot.Create || !boot.Terminate || !boot.ReferenceHandle || !boot.ReferencePointer ||
        !boot.Reference || !boot.Dereference || !boot.Close || !boot.Wait || !boot.WaitMultiple ||
        !boot.RawZwWait || !boot.CurrentThread || !boot.InitializeEvent || !boot.SetEvent) return 0;
    if (WK_CMPXCHG(&WkW120ThreadPrepared, WK_THREAD_PREPARING, 0) != 0) return 0;
    if (!WkW120ThreadPrepare(&boot, platform)) {
        WK_STORE(&WkW120ThreadPrepared, 0);
        return 0;
    }
    threadPoolFree = freePool;
    threadPoolAllocate = allocate;
    WK_STORE(&WkW120ThreadPrepared, WK_THREAD_PREPARED);
    return 1;
}

#ifdef WK_W120_THREAD_ROUTE_0150
unsigned NTAPI WkW120RouteThreadQueryV1(const WKW120_ROUTE_THREAD_TABLE_V1 **table)
{
    if (!table)
        return WKW120_ROUTE_THREAD_UNAVAILABLE;
    *table = NULL;
    if (WkW120SystemLookup ||
        !((W120VersionMinor == 10 && W120VersionBuild == 2222) ||
          (W120VersionMinor == 90 && W120VersionBuild == 3000)))
        return WKW120_ROUTE_THREAD_OUT_OF_SCOPE;
    if (WkW120ReadState() != WK_W120_DONE)
        return WKW120_ROUTE_THREAD_NOT_READY;
    if (!WkW120OptedIn())
        return WKW120_ROUTE_THREAD_OPTION_OFF;
    if (WK_LOAD(&WkW120ThreadPrepared) != WK_THREAD_PREPARED || !WkW120ThreadReady())
        return WKW120_ROUTE_THREAD_NOT_READY;
    *table = &WkW120RouteThreadTableV1;
    return WKW120_ROUTE_THREAD_READY;
}
#endif

const unsigned char *NTAPI WkW120Get98Anchor(VOID)
{
    return WkW120BootImport(0, "KeWaitForSingleObject");
}

const unsigned char *NTAPI WkW120Get98IrqlTarget(unsigned selector)
{
    /* FE VMM publishes the WDM jump services 0x10F and 0x10E in its
     * HAL.DLL export table. The boot IAT contains the PE loader's result. */
    if (selector == 0x8000010fu)
        return WkW120BootImport(1, "KfRaiseIrql");
    if (selector == 0x8000010eu)
        return WkW120BootImport(1, "KfLowerIrql");
    return NULL;
}

VOID NTAPI WkW120Set98Platform(const WKW120_PLATFORM98 *platform)
{
    WkW120TakeGuard();
    if (WkW120ReadState() == WK_W120_NOT_BEGUN)
        WkW120Platform98 = *platform;
    WK_STORE(&WkW120Guard, 0);
}

unsigned NTAPI WkW120CanSupply98(const char *name)
{
    if (WkW120StrEq(name, "MmBadPointer")) return Wk600BadPointer != NULL;
    if (WkW120StrEq(name, "IoReportTargetDeviceChangeAsynchronous"))
        return WkW120TargetChangeReport() != NULL;
    if (WkW120StrEq(name, "MmAllocatePagesForMdl") || WkW120StrEq(name, "MmFreePagesFromMdl"))
        return WkW120Platform98.AllocatePage && WkW120Platform98.FreePage;
    if (WkW120StrEq(name, "KeEnterCriticalRegion") || WkW120StrEq(name, "KeLeaveCriticalRegion"))
        return WkW120HasCritical98();
    if (WkW120StrEq(name, "ExEnterCriticalRegionAndAcquireResourceExclusive") ||
        WkW120StrEq(name, "ExEnterCriticalRegionAndAcquireResourceShared") ||
        WkW120StrEq(name, "ExReleaseResourceAndLeaveCriticalRegion"))
        return WkW120HasCritical98();
    if (WkW120StrEq(name, "PoRegisterSystemState") || WkW120StrEq(name, "PoUnregisterSystemState"))
        return WkW120HasPower98();
    if (WkW120ReservationName(name))
        return WkW120MdlReservationServices() != NULL;
    return 0;
}

VOID NTAPI WkW120SetSystemLookup(PVOID routine)
{
    WkW120TakeGuard();
    if (WkW120ReadState() == WK_W120_NOT_BEGUN)
        WkW120SystemLookup = routine;
    WK_STORE(&WkW120Guard, 0);
}

VOID NTAPI WkW120SetOptions(ULONG options)
{
    WkW120TakeGuard();
    if (WkW120ReadState() == WK_W120_NOT_BEGUN)
        WkW120Options = options;
    WK_STORE(&WkW120Guard, 0);
}

/* The VxD calls this after installing its tables (record 0042, section
 * 4.9). Keep the first snapshot immutable. The reservation entries and a
 * level that depended on them are visible only for their published VMM
 * qualification. A fresh qualification alone does not publish them. */
static LONG WkW120RegisteredTaken;
VOID NTAPI WkW120SetRegisteredLevel(const WK_W120_REGISTERED *names, ULONG count, ULONG level)
{
    ULONG i, reservations = 0;
    if (count == WKW120_KMDF_REGISTERED) {
        WkW120KmdfConnect((WKW120_KMDF_BRIDGE *)(PVOID)names);
        return;
    }
    for (i = 0; i < count; ++i)
        if (WkW120StrEq(names[i].Module, "ntoskrnl.exe"))
            reservations |= WkW120ReservationName(names[i].Name);
    if (WK_CMPXCHG(&WkW120RegisteredTaken, 1, 0) != 0) {
        const WK_W120_REGISTERED_SNAPSHOT *snapshot =
            (const WK_W120_REGISTERED_SNAPSHOT *)WkW120ReadPtr(&WkW120RegisteredPtr);
        if (snapshot && snapshot->ReservationNames &&
            (reservations & snapshot->ReservationNames) == snapshot->ReservationNames) {
            WK_STORE(&WkW120RegisteredReservationLevel, level);
            WK_STORE(&WkW120RegisteredReservationGeneration, WkW120MdlReservationGeneration());
        }
        return;
    }
    WkW120Registered.ReservationNames = reservations;
    if (reservations) {
        WK_STORE(&WkW120RegisteredReservationLevel, level);
        WK_STORE(&WkW120RegisteredReservationGeneration, WkW120MdlReservationGeneration());
    }
    WkW120Registered.Names = names;
    WkW120Registered.Count = count;
    WkW120Registered.Level = level;
    (void)WK_XCHG_PTR(&WkW120RegisteredPtr, &WkW120Registered);
}

/* Both components are private to the supplement image. */
#include "wkw120kmdf.c"

/* Serialized and idempotent: the first caller runs, a caller seeing RUNNING
 * waits for the first's status, a later call returns the kept status, a
 * failure is never retried (record 0039, section 3.5). The two settings are
 * copied under the guard before the state is moved, and DONE is published by
 * an interlocked exchange (record 0042, section 4.9). */
NTSTATUS NTAPI WkW120Initialize(void)
{
    NTSTATUS status;
    PVOID systemLookup = NULL;
    ULONG options = 0;
    LARGE_INTEGER delay;
    for (;;) {
        LONG state = WkW120ReadState();
        if (state == WK_W120_DONE)
            return WkW120InitStatus;
        if (state == WK_W120_NOT_BEGUN) {
            WkW120TakeGuard();
            state = WkW120ReadState();
            if (state == WK_W120_DONE) {
                WK_STORE(&WkW120Guard, 0);
                return WkW120InitStatus;
            }
            if (state == WK_W120_NOT_BEGUN) {
                systemLookup = WkW120SystemLookup;
                options = WkW120Options;
                WK_STORE(&WkW120State, WK_W120_RUNNING);
                WK_STORE(&WkW120Guard, 0);
                break;
            }
            WK_STORE(&WkW120Guard, 0);
        }
        if (state != WK_W120_RUNNING) {
            DbgPrint("WKW120: invalid initialization state %lx\n",
                     (unsigned long)(ULONG)state);
            return STATUS_UNSUCCESSFUL;
        }
        /* RUNNING: wait on one processor by yielding. */
        delay.QuadPart = -10000;                    /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }

    WkW120UpcaseUnicodeChar = NULL;
    if (systemLookup) {
        static const WCHAR upcase[] = { 'R','t','l','U','p','c','a','s','e','U','n','i','c','o','d','e','C','h','a','r',0 };
        UNICODE_STRING name;
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))systemLookup;
        RtlInitUnicodeString(&name, upcase);
        WkW120UpcaseUnicodeChar = (WK_W120_UPCASE)system(&name);
        if (!WkW120UpcaseUnicodeChar) {
            WkW120InitStatus = STATUS_UNSUCCESSFUL;
            (void)WK_XCHG(&WkW120State, WK_W120_DONE);
            return WkW120InitStatus;
        }
    }

    status = STATUS_UNSUCCESSFUL;
    {
        ULONG i;
        BOOLEAN family98 = (BOOLEAN)(systemLookup == NULL);
#if !defined(WKW120_TEST_HOOKS) || defined(WKW120_ELF_TEST)
        /* Direct PE imports bypass the VxD's publication policy. */
        ULONG refusalMask = 4 | (options ? 0 : W120SeLater && !zWkW120IsFirstEdition() ? 2 : 1);
        if (family98 && WkW120PeRefusalCount != WkW120Count) {
            WkW120InitStatus = status;
            (void)WK_XCHG(&WkW120State, WK_W120_DONE);
            return status;
        }
#endif
        for (i = 0; i < WkW120Count; ++i) {
            if (!WkW120Choose(&WkW120Table[i], family98, options)) {
                WkW120InitStatus = status;
                (void)WK_XCHG(&WkW120State, WK_W120_DONE);
                return status;
            }
        }
        for (i = 0; i < WkW120Count; ++i) {
#if !defined(WKW120_TEST_HOOKS) || defined(WKW120_ELF_TEST)
            if (family98 && (WkW120PeRefusal[i].Mask & refusalMask)) {
                W120Target[i] = WkW120PeRefusal[i].Address;
                continue;
            }
#endif
            W120Target[i] = WkW120Choose(&WkW120Table[i], family98, options);
        }
    }
    WkW120AvsMapAddress = NULL;
    WkW120AvsAccessCheckAddress = NULL;
    WkW120PsGetVersion = NULL;
    WkW120NativeVersion = NULL;
    WkW120HaveServicePack = FALSE;
    WkW120ServicePack = 0;
    WkW120SetVerifierQuery(NULL);
    /* Capture the policy owner before PELDR can resolve the supplement's
     * own option thunk. A second bridge load must not replace this result. */
    W120PowerOps.Activity = NULL;
    if (!systemLookup && WkW120NativeExport)
        W120PowerOps.Activity = (VOID (NTAPI *)(ULONG))WkW120NativeExport("PoSetSystemState");
    W120PowerOps.Supported = W120PowerOps.Activity ? 0xf : 0;
    KeInitializeSpinLock(&W120PowerLock);
    W120PowerWork.WorkerRoutine = powerWorker;
    W120PowerWork.Parameter = NULL;
    if (systemLookup) {
        static const WCHAR verifier[] = {
            'M','m','I','s','V','e','r','i','f','i','e','r','E','n','a','b','l','e','d',0
        };
        static const WCHAR psVersion[] = { 'P','s','G','e','t','V','e','r','s','i','o','n',0 };
        static const WCHAR rtlVersion[] = { 'R', 't', 'l', 'G', 'e', 't', 'V', 'e', 'r', 's', 'i', 'o', 'n', 0 };
        UNICODE_STRING name;
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))systemLookup;
        RtlInitUnicodeString(&name, rtlVersion);
        WkW120NativeVersion = (WK_XP_GET_VERSION)system(&name);
        RtlInitUnicodeString(&name, psVersion);
        WkW120PsGetVersion = (WK_XP_PS_VERSION)system(&name);
        RtlInitUnicodeString(&name, verifier);
        WkW120SetVerifierQuery((WK_XP_VERIFIER_QUERY)system(&name));
        WkW120InitAvsRoutines(systemLookup);
        WkW120ReadProductSuite();
        WkW120ReadServicePack();
    }
#ifdef WK_AVS_QEMU_MAP98
    /* Qualification only: record 0050 keeps private 98-family user
     * capture off until the failure behavior of this mapper is read. */
    else WkW120AvsMapAddress = (PVOID)W120_MmMapLockedPagesSpecifyCache;
#endif
    {
        WK_CPU_INFO cpu;
        cpu.Cr4 = cpu.Features = 0;
        if (systemLookup)
            WkW120CpuInfo(&cpu);
        WkW120Mdl2kInitialize((WK_W120_SYSTEM_LOOKUP)systemLookup, cpu.Cr4, cpu.Features);
    }
    if (!systemLookup) wkDpNtInitialize(WkW120ComponentMasks, &WkW120Win2000Mask);
    KeInitializeMutex(&uuidMutex, 0);
    WkW120OptInitialize((BOOLEAN)(systemLookup == NULL), options);
    WkW120Opted = systemLookup ? (options & 1) : (options == 1 || options == 2 ? options : 0);
    KeInitializeSpinLock(&WkW120PagesLock);
    KeInitializeSpinLock(&WkW120SlistLock);
    KeInitializeSpinLock(&W120LogLock);
    KeInitializeSpinLock(&W120InterruptSyncTableLock);
    KeInitializeSpinLock(&W120InterruptSyncCallLock);
    /* wdmsd.c's cache lock, made ready before any name that uses it can run. */
    WkW120SdMutex.Count = 1;
    WkW120SdMutex.Owner = NULL;
    WkW120SdMutex.Contention = 0;
    KeInitializeEvent(&WkW120SdMutex.Event, SynchronizationEvent, FALSE);
    status = STATUS_SUCCESS;
    WkW120InitStatus = status;
    (void)WK_XCHG(&WkW120State, WK_W120_DONE);
    return status;
}

/* ------------------------------------------------------------------ */
/* The adapters the portable files' backend hooks take                 */
/* ------------------------------------------------------------------ */

void *WkRtlAllocate(unsigned long bytes)
{
    return ExAllocatePoolWithTag(PagedPool, bytes, WK_W120_TAG);
}

void WkRtlPureCall(void)
{
    /* Keep the terminal path until a hosted exception can safely
     * unwind and leave NTKERN usable. A caught raise wedges 98 SE. */
    KeBugCheckEx(0xC0000005, 0, 0, 0, 0);
}

PVOID WkSvcAllocate(ULONG bytes)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK_W120_TAG);
}

VOID WkSvcFree(PVOID block)
{
    ExFreePool(block);
}

ULONG WkSvcTimeIncrement(VOID)
{
    return KeQueryTimeIncrement();
}

KIRQL WkSvcLock(VOID)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    KefAcquireSpinLockAtDpcLevel(&WkW120SvcLock);
    return old;
}

VOID WkSvcUnlock(KIRQL old)
{
    KefReleaseSpinLockFromDpcLevel(&WkW120SvcLock);
    KfLowerIrql(old);
}

NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    (void)pdo;
    (void)bytes;
    (void)buffer;
    (void)needed;
    return STATUS_NOT_IMPLEMENTED;
}

BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver)
{
    (void)driver;
    return TRUE;
}

VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver)
{
    (void)driver;
}

void *WkSdAllocate(unsigned long bytes)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK_W120_TAG);
}

void WkSdFree(void *block)
{
    ExFreePool(block);
}

void WkSdLock(void)
{
    ExAcquireFastMutex(&WkW120SdMutex);
}

void WkSdUnlock(void)
{
    ExReleaseFastMutex(&WkW120SdMutex);
}

/* ------------------------------------------------------------------ */
/* The entry point                                                     */
/* ------------------------------------------------------------------ */

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    /* The early shutdown-notification contract starts with native WDM
     * 1.10. An NTKERN export alone does not qualify its shutdown phase. */
    if (!IoIsWdmVersionAvailable(1, 0x10)) return STATUS_SUCCESS;
    if (!NT_SUCCESS(W120RegisterShutdown(driver)))
        DbgPrint("WKW120: early shutdown notification unavailable\n");
    return STATUS_SUCCESS;
}
