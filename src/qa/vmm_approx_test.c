/* Host test of the VMM opt-in's approximations and their lookup
 * (src/kernel/vxd_approx.c; design record 0042, section 3.4): nothing
 * without the option; with it, the three names, each answering through the
 * address the loader would bind: the time conversions the identity, the
 * processor features from the gathered CPUID leaves and CR4.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "vxd_plat31.h"
#include "wdmcpu.h"

static ULONG vmmVersion = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
BOOLEAN WkPlat31IsWindows95(VOID)
{
    return vmmVersion >= 0x0400 && vmmVersion < 0x040A;
}

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int gathers, cx8, noCpuid, fdivProbes, fdivAnswer;
static ULONG masked, masks, registryReads, registryCloses, registryType = 4;
static LONG biasMinutes = 300;
static BOOLEAN registryAvailable;
static ULONG actualIncrement = 549000;
static LONGLONG uuidClock;
static ULONG entropy;
ULONG WkPlatDisable(VOID) { ULONG old = masked; ++masks; masked = 1; return old; }
VOID WkPlatRestore(ULONG old) { masked = old; }
ULONG WkPlatTimerIncrement95(VOID) { return actualIncrement; }
static pthread_mutex_t uuidGate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t uuidChanged = PTHREAD_COND_INITIALIZER;
static int pauseClock, firstInCore, letFirstFinish, secondWaiting, secondReturned;

VOID NTAPI WvKeQuerySystemTime(PLARGE_INTEGER time)
{
    pthread_mutex_lock(&uuidGate);
    if (pauseClock && !firstInCore) {
        firstInCore = 1;
        pthread_cond_broadcast(&uuidChanged);
        while (!letFirstFinish) pthread_cond_wait(&uuidChanged, &uuidGate);
    }
    pthread_mutex_unlock(&uuidGate);
    time->QuadPart = uuidClock;
}

VOID NTAPI WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    CHECK(type == SynchronizationEvent && state == TRUE);
    event->Header.SignalState = state;
}

NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PRKEVENT event = object;
    pthread_mutex_lock(&uuidGate);
    CHECK(reason == Executive && mode == KernelMode && !alertable && !timeout);
    while (!event->Header.SignalState) {
        secondWaiting = 1;
        pthread_cond_broadcast(&uuidChanged);
        pthread_cond_wait(&uuidChanged, &uuidGate);
    }
    event->Header.SignalState = 0;
    pthread_mutex_unlock(&uuidGate);
    return STATUS_SUCCESS;
}

LONG NTAPI WvKeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    pthread_mutex_lock(&uuidGate);
    CHECK(increment == 0 && !wait && !event->Header.SignalState);
    event->Header.SignalState = 1;
    pthread_cond_broadcast(&uuidChanged);
    pthread_mutex_unlock(&uuidGate);
    return 0;
}

typedef struct { GUID Value; NTSTATUS Status; int Second; } UUID_CALL;

static void *callUuid(void *context)
{
    UUID_CALL *call = context;
    call->Status = WkVxd95UuidCreate(&call->Value);
    if (call->Second) {
        pthread_mutex_lock(&uuidGate);
        secondReturned = 1;
        pthread_cond_broadcast(&uuidChanged);
        pthread_mutex_unlock(&uuidGate);
    }
    return NULL;
}

static void testUuidContention(void)
{
    pthread_t first, second;
    UUID_CALL calls[2] = {0};
    int error, firstJoin, secondJoin = 0;

    calls[1].Second = 1;
    pauseClock = 1;
    error = pthread_create(&first, NULL, callUuid, &calls[0]);
    CHECK(error == 0);
    if (error) return;
    pthread_mutex_lock(&uuidGate);
    while (!firstInCore) pthread_cond_wait(&uuidChanged, &uuidGate);
    error = pthread_create(&second, NULL, callUuid, &calls[1]);
    CHECK(error == 0);
    if (!error) {
        while (!secondWaiting && !secondReturned) pthread_cond_wait(&uuidChanged, &uuidGate);
        CHECK(secondWaiting && !secondReturned);
    }
    letFirstFinish = 1;
    pthread_cond_broadcast(&uuidChanged);
    pthread_mutex_unlock(&uuidGate);
    firstJoin = pthread_join(first, NULL);
    if (!error) secondJoin = pthread_join(second, NULL);
    CHECK(firstJoin == 0 && secondJoin == 0);
    if (!error) {
        CHECK(calls[1].Status == (NTSTATUS)0x40020056L);
        CHECK(calls[1].Value.Data1 == calls[0].Value.Data1 + 1);
    }
    CHECK(calls[0].Status == (NTSTATUS)0x40020056L && secondReturned == !error);
    pauseClock = 0;
}
ULONG WK_CDECL WkPlatTestFdiv(VOID) { CHECK(masked); ++fdivProbes; return fdivAnswer; }
ULONG WK_CDECL WkPlatReadTscLow(VOID) { CHECK(masked); return ++entropy * 4129; }
ULONG WkPlatPortRead(USHORT port, ULONG width) { CHECK(masked && port == 0x40 && width == 1); return ++entropy & 255; }
VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value) { CHECK(masked && port == 0x43 && width == 1 && !value); }
/* The UUID clock sequence's key (key 8), beside the time zone's (key 7). */
static ULONG uuidStored, uuidWrites, uuidFlushes, uuidOpens, uuidCloses;
static BOOLEAN uuidKeyExists, uuidHaveStored, uuidWriteFails;
volatile KIRQL WkIrql;
ULONG WkPlatMilliseconds(VOID) { return 1234; }
void *WkRtlAllocate(unsigned long bytes) { (void)bytes; return NULL; }
void WkRtlPureCall(void) { }
void *WkSdAllocate(unsigned long bytes) { (void)bytes; return NULL; }
void WkSdFree(void *block) { (void)block; }
void WkSdLock(void) { }
void WkSdUnlock(void) { }
LONG WkPlatRegOpenKey(WK_HKEY root, PCSTR path, WK_HKEY *key)
{
    CHECK(!masked && root == WK_HKEY_LOCAL_MACHINE);
    if (!strcmp(path, "Software\\WINWDM")) {
        CHECK(WkIrql == PASSIVE_LEVEL);
        if (!uuidKeyExists) return WK_ERROR_FILE_NOT_FOUND;
        *key = 8;
        ++uuidOpens;
        return WK_ERROR_SUCCESS;
    }
    CHECK(!strcmp(path, "System\\CurrentControlSet\\Control\\TimeZoneInformation"));
    *key = 7;
    return registryAvailable ? WK_ERROR_SUCCESS : 2;
}
LONG WkPlatRegCreateKey(WK_HKEY root, PCSTR path, WK_HKEY *key)
{
    CHECK(!masked && root == WK_HKEY_LOCAL_MACHINE && !strcmp(path, "Software\\WINWDM"));
    CHECK(WkIrql == PASSIVE_LEVEL);
    uuidKeyExists = TRUE;
    *key = 8;
    ++uuidOpens;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    CHECK(!masked && key == 8 && !strcmp(name, "UuidSequenceNumber") && type == 4 && bytes == 4);
    CHECK(WkIrql == PASSIVE_LEVEL);
    if (uuidWriteFails) return 5;
    uuidStored = *(const ULONG *)data;
    uuidHaveStored = TRUE;
    ++uuidWrites;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegFlushKey(WK_HKEY key)
{
    CHECK(key == 8 && !masked);
    CHECK(WkIrql == PASSIVE_LEVEL);
    ++uuidFlushes;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID value, PULONG bytes)
{
    if (key == 8) {
        CHECK(!masked && !strcmp(name, "UuidSequenceNumber") && *bytes == sizeof(ULONG));
        CHECK(WkIrql == PASSIVE_LEVEL);
        if (!uuidHaveStored) return WK_ERROR_FILE_NOT_FOUND;
        *type = 4;
        *(PULONG)value = uuidStored;
        return WK_ERROR_SUCCESS;
    }
    CHECK(!masked && key == 7 && !strcmp(name, "ActiveTimeBias") && *bytes == sizeof(LONG));
    *type = registryType;
    *(PLONG)value = biasMinutes;
    ++registryReads;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegCloseKey(WK_HKEY key)
{
    CHECK((key == 7 || key == 8) && !masked);
    if (key == 7) ++registryCloses;
    if (key == 8) {
        CHECK(WkIrql == PASSIVE_LEVEL);
        ++uuidCloses;
    }
    return WK_ERROR_SUCCESS;
}
static ULONG emulated, signature;
ULONG WK_CDECL WkPlatFpuEmulated(VOID) { return emulated; }
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info)
{
    ++gathers;
    if (noCpuid) {
        memset(info, 0, sizeof(*info));
        return;
    }
    info->Features = (1u << 4) | (1u << 25) | 1u | (cx8 ? 1u << 8 : 0)    /* RDTSC, SSE, an FPU */
        | (signature == 0x0543 ? 1u << 23 : 0);                                /* MMX on the P55C */
    info->FeaturesEcx = 0;
    info->Extended = 0;
    info->IntelSignature = signature;
    info->Cr4 = 0x200u;                             /* OSFXSR */
}

static ULONG prefetchMode, prefetchCount;
static ULONG_PTR prefetchAddresses[4];
VOID WkPlatPrefetchLeaf(ULONG leaf, PULONG registers)
{
    memset(registers, 0, 4 * sizeof(*registers));
    if (!leaf) {
        registers[0] = 2;
        if (prefetchMode == 2) {
            registers[1] = 0x68747541;
            registers[3] = 0x69746e65;
            registers[2] = 0x444d4163;
        } else if (prefetchMode == 3) {
            registers[1] = 0x756e6547;
            registers[3] = 0x49656e69;
            registers[2] = 0x6c65746e;
        }
    } else if (leaf == 2) {
        registers[0] = 1 | (prefetchMode == 1 ? 0xf1u << 8 : 0);
        if (prefetchMode == 3) registers[0] |= 0x79u << 8;
    } else if (leaf == 0x80000000UL) {
        registers[0] = 0x80000005UL;
    } else {
        CHECK(leaf == 0x80000005UL);
        registers[2] = 64;
    }
}

VOID WkPlatPrefetchHint(ULONG_PTR address)
{
    CHECK(prefetchCount < 4);
    if (prefetchCount < 4) prefetchAddresses[prefetchCount++] = address;
}

static VOID NTAPI stage2Name(VOID) { }
static const WK_EXPORT stage2[] = { { "KeStageTwo", (PVOID)stage2Name }, { NULL, NULL } };
static const WK_EXPORT *const tables[] = { stage2, NULL };
const WK_EXPORT WkMemoryApproximateExports[] = {
    { "MmIsNonPagedSystemAddressValid", (PVOID)stage2Name },
    { NULL, NULL }
};

static void testXpMemoryLookup(void)
{
    static const ULONG laterVmm[] = { 0x040a, 0x045a };  /* 98 and Me */
    const char *owned = WkMemoryApproximateExports[0].Name;
    const char *valid = "MmIsAddressValid";
    ULONG i;

    CHECK(WkVxdXpMemoryLookup(FALSE, TRUE, owned) == (PVOID)stage2Name);
    vmmVersion = 0x0403;
    CHECK(WkVxdXpMemoryLookup(FALSE, TRUE, owned) == (PVOID)stage2Name);
    CHECK(WkVxdXpMemoryLookup(FALSE, FALSE, owned) == NULL);
    CHECK(WkVxdXpMemoryLookup(TRUE, TRUE, owned) == NULL);
    vmmVersion = 0x030a;
    CHECK(WkVxdXpMemoryLookup(FALSE, TRUE, owned) == NULL);
    for (i = 0; i < sizeof(laterVmm) / sizeof(laterVmm[0]); ++i) {
        vmmVersion = laterVmm[i];
        CHECK(WkVxdXpMemoryLookup(FALSE, FALSE, owned) == NULL);
        CHECK(WkVxdXpMemoryLookup(FALSE, TRUE, owned) == NULL);
        CHECK(WkVxdXpMemoryLookup(FALSE, FALSE, valid) == NULL);
        CHECK(WkVxdXpMemoryLookup(FALSE, TRUE, valid) == NULL);
    }
}

typedef VOID (NTAPI *CONVERT)(PLARGE_INTEGER, PLARGE_INTEGER);
typedef BOOLEAN (NTAPI *FEATURE)(ULONG);

typedef LONGLONG (FASTCALL *COMPARE)(volatile LONGLONG *, LONGLONG *, LONGLONG *);
static COMPARE compare64;
static _Alignas(8) volatile LONGLONG count64;

static void *countExchanges(void *unused)
{
    LONGLONG sentinel = -1;
    int i;
    (void)unused;
    for (i = 0; i < 2000; ++i) {
        LONGLONG old = compare64(&count64, &sentinel, &sentinel);
        for (;;) {
            LONGLONG replacement = old + 1;
            LONGLONG observed = compare64(&count64, &replacement, &old);
            if (observed == old) break;
            old = observed;
        }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    LARGE_INTEGER a, b;
    CONVERT toLocal, toSystem;
    FEATURE feature;
    if (argc == 2 && !strcmp(argv[1], "cx8")) {
        _Alignas(8) LONGLONG value = 0x1234567811223344LL;
        LONGLONG exchange = 0x4433221187654321LL, expected = value;
        COMPARE compare;
        cx8 = 1;
        compare = (COMPARE)WkVxdXpCompareExchange64();
        CHECK(compare != NULL);
        if (compare) {
            CHECK(compare(&value, &exchange, &expected) == expected && value == exchange);
            CHECK(compare(&value, &expected, &expected) == exchange && value == exchange);
        }
        if (!failures) {
            pthread_t worker;
            compare64 = compare;
            if (pthread_create(&worker, NULL, countExchanges, NULL) != 0) return 1;
            countExchanges(NULL);
            CHECK(pthread_join(worker, NULL) == 0);
            CHECK(count64 == 4000);
        }
        if (!failures) puts("PASS: CX8 old value on hit and miss, and 4000 concurrent updates");
        return failures != 0;
    }
    if (argc == 2 && !strcmp(argv[1], "486")) {
        PVOID address = NULL;
        noCpuid = 1;
        WkVxd95InitExecutive();
        CHECK(!fdivProbes);
        ((VOID (FASTCALL *)(PVOID, ULONG))WkVxd95Prefetch())((PVOID)(ULONG_PTR)1, 100);
        CHECK(prefetchCount == 0);
        CHECK(WkVxd95ExecutiveOverride("ExIsProcessorFeaturePresent", &address) && address);
        feature = (FEATURE)address;
        if (feature) {
            CHECK(!feature(WK_PF_FLOATING_POINT_EMULATED));
            emulated = 1;
            CHECK(feature(WK_PF_FLOATING_POINT_EMULATED));
            CHECK(!feature(WK_PF_COMPARE_EXCHANGE_DOUBLE));
            CHECK(!feature(WK_PF_RDTSC_INSTRUCTION_AVAILABLE));
        }
        return failures != 0;
    }
    if (argc == 2 && (!strcmp(argv[1], "p5") || !strcmp(argv[1], "mmx") ||
                      !strcmp(argv[1], "overdrive") || !strcmp(argv[1], "myb2"))) {
        PVOID address = NULL;
        COMPARE compare;
        LONGLONG value = 42, exchange = 7, expected = 42;
        ULONG before;
        signature = !strcmp(argv[1], "p5") ? 0x0524 : !strcmp(argv[1], "mmx") ? 0x0543 :
            !strcmp(argv[1], "overdrive") ? 0x1532 : 0x0582;
        fdivAnswer = !strcmp(argv[1], "p5");
        cx8 = 1;
        prefetchMode = 3;
        WkVxd95InitExecutive();
        CHECK(WkVxd95SharedAlignment() == 128);
        prefetchMode = 0;
        CHECK(WkVxd95ExecutiveOverride("ExIsProcessorFeaturePresent", &address) && address);
        if (address) {
            CHECK(((FEATURE)address)(WK_PF_FLOATING_POINT_PRECISION_ERRATA) == fdivAnswer);
            CHECK(((FEATURE)address)(WK_PF_COMPARE_EXCHANGE_DOUBLE));
            /* MMX only while CR0.EM is clear: with the x87 emulated the
             * processor faults MMX instructions as it faults x87 ones. */
            CHECK(((FEATURE)address)(WK_PF_MMX_INSTRUCTIONS_AVAILABLE) == (signature == 0x0543));
            emulated = 1;
            CHECK(!((FEATURE)address)(WK_PF_MMX_INSTRUCTIONS_AVAILABLE));
            CHECK(((FEATURE)address)(WK_PF_FLOATING_POINT_EMULATED));
            emulated = 0;
            /* Bound without the option, as the UUID allocator is; the time
             * conversions stay with it. */
            CHECK(WkVxd95ExecutiveDefault("ExIsProcessorFeaturePresent") && WkVxd95ExecutiveDefault("exisprocessorfeaturepresent"));
            CHECK(!WkVxd95ExecutiveDefault("ExSystemTimeToLocalTime") && !WkVxd95ExecutiveDefault("ExSetTimerResolution"));
            fdivAnswer ^= 1;
            CHECK(((FEATURE)address)(WK_PF_FLOATING_POINT_PRECISION_ERRATA) != fdivAnswer);
        }
        WkVxd95InitExecutive();
        CHECK(fdivProbes == 1);
        compare = (COMPARE)WkVxdXpCompareExchange64();
        before = masks;
        CHECK(compare && compare(&value, &exchange, &expected) == 42 && value == 7);
        CHECK(compare && compare(&value, &exchange, &expected) == 7 && value == 7);
        CHECK(masks - before == (signature == 0x0582 ? 0 : 2) && !masked);
        return failures != 0;
    }
    signature = 0x052C;
    CHECK(WkVxdXpCompareExchange64() == NULL);
    testXpMemoryLookup();
    {
        typedef VOID (FASTCALL *PREFETCH)(PVOID, ULONG);
        static const ULONG stride[] = { 32, 128, 64 };
        const ULONG_PTR address = 0x1003;
        for (prefetchMode = 0; prefetchMode < 3; ++prefetchMode) {
            PREFETCH prefetch = (PREFETCH)WkVxd95Prefetch();
            ULONG step = stride[prefetchMode];
            prefetchCount = 0;
            prefetch((PVOID)address, 0);
            CHECK(prefetchCount == 1 && prefetchAddresses[0] == address);
            prefetchCount = 0;
            prefetch((PVOID)address, 2 * step + 1);
            CHECK(prefetchCount == 3 && prefetchAddresses[0] == address &&
                  prefetchAddresses[1] == address + step && prefetchAddresses[2] == address + 2 * step);
        }
    }
    CHECK(WkApproximateLookup(FALSE, "ExSystemTimeToLocalTime") == NULL);
    CHECK(WkApproximateLookup(FALSE, "ExIsProcessorFeaturePresent") == NULL);
    CHECK(WkApproximateLookup(TRUE, "ExSystemTimeToLocalTimeX") == NULL);
    CHECK(WkApproximateLookup(TRUE, "ExSystemTime") == NULL);
    /* The loader's lookup (vxd_lookup.c): the stage-2 names either way, the
     * three approximations only with the option. */
    CHECK(WkLoaderLookupTables(tables, FALSE, "KeStageTwo") == (PVOID)stage2Name);
    CHECK(WkLoaderLookupTables(tables, TRUE, "KeStageTwo") == (PVOID)stage2Name);
    CHECK(WkLoaderLookupTables(tables, FALSE, "kestagetwo") == (PVOID)stage2Name);
    CHECK(WkLoaderLookupTables(tables, TRUE, "exsystemtimetolocaltime") != NULL);
    CHECK(WkLoaderLookupTables(tables, TRUE, "KeStageTwoX") == NULL);
    CHECK(WkLoaderLookupTables(tables, FALSE, "ExSystemTimeToLocalTime") == NULL);
    CHECK(WkLoaderLookupTables(tables, FALSE, "ExIsProcessorFeaturePresent") == NULL);
    CHECK(WkLoaderLookupTables(tables, TRUE, "KeNone") == NULL);
    toLocal = (CONVERT)WkLoaderLookupTables(tables, TRUE, "ExSystemTimeToLocalTime");
    toSystem = (CONVERT)WkLoaderLookupTables(tables, TRUE, "ExLocalTimeToSystemTime");
    feature = (FEATURE)WkLoaderLookupTables(tables, TRUE, "ExIsProcessorFeaturePresent");
    CHECK(toLocal && toSystem && feature);
    if (toLocal && toSystem && feature) {
        a.QuadPart = 0x01D2345678ABCDEFLL; b.QuadPart = 0;
        toLocal(&a, &b);
        CHECK(b.QuadPart == a.QuadPart);
        b.QuadPart = 0;
        toSystem(&a, &b);
        CHECK(b.QuadPart == a.QuadPart);
        CHECK(feature(8) && feature(6) && !feature(1) && !feature(0) && !feature(9));
        CHECK(gathers == 1);
    }
    {
        PVOID address = NULL;
        CHECK(WkVxd95ExecutiveOverride("EXISPROCESSORFEATUREPRESENT", &address) && address);
        feature = (FEATURE)address;
        if (feature) {
            CHECK(!feature(WK_PF_FLOATING_POINT_EMULATED));
            emulated = 1;
            CHECK(feature(WK_PF_FLOATING_POINT_EMULATED));
            CHECK(feature(WK_PF_RDTSC_INSTRUCTION_AVAILABLE));
            CHECK(!feature(WK_PF_COMPARE_EXCHANGE_DOUBLE) && !feature(64));
        }
        CHECK(WkVxd95ExecutiveOverride("ExSetTimerResolution", &address) && address);
        if (address) {
            ULONG (*timer)(ULONG, BOOLEAN) = (ULONG (*)(ULONG, BOOLEAN))address;
            CHECK(timer(10000, TRUE) == 549000 && timer(1, TRUE) == 549000);
            CHECK(timer(99, FALSE) == 549000);
            actualIncrement = 10000;
            CHECK(timer(0, FALSE) == 10000 && timer(0, FALSE) == 10000);
        }
        WkVxd95RefreshTimeBias();
        CHECK(WkVxd95ExecutiveOverride("ExSystemTimeToLocalTime", &address) && !address);
        CHECK(WkVxd95ExecutiveOverride("ExLocalTimeToSystemTime", &address) && !address);
        registryAvailable = TRUE;
        WkVxd95RefreshTimeBias();
        CHECK(WkVxd95ExecutiveOverride("ExSystemTimeToLocalTime", &address) && address);
        toLocal = (CONVERT)address;
        CHECK(WkVxd95ExecutiveOverride("ExLocalTimeToSystemTime", &address) && address);
        toSystem = (CONVERT)address;
        if (toLocal && toSystem) {
            masked = 1;
            toLocal(&a, &b);
            CHECK(b.QuadPart == a.QuadPart - 180000000000LL && masked);
            toSystem(&b, &b);
            CHECK(b.QuadPart == a.QuadPart && masked);
            masked = 0;
            registryType = 3;
            biasMinutes = -60;
            WkVxd95RefreshTimeBias();
            toLocal(&a, &b);
            CHECK(b.QuadPart == a.QuadPart + 36000000000LL);
            registryType = 1;
            biasMinutes = 20;
            WkVxd95RefreshTimeBias();
            toLocal(&a, &b);
            CHECK(b.QuadPart == a.QuadPart + 36000000000LL && WkVxd95BootBias() == 180000000000LL);
            CHECK(registryReads == 3 && registryCloses == 3);
        }
        /* ExUuidCreate is the loader's own entry (vxd_uuid.c), not an override. */
        CHECK(!WkVxd95ExecutiveOverride("ExUuidCreate", &address));
        address = (PVOID)WkVxd95UuidCreate;
        if (address) {
            NTSTATUS (*uuid)(GUID *) = (NTSTATUS (*)(GUID *))address;
            struct { ULONG before; GUID value; ULONG after; } guarded = {0};
            static const GUID zero;
            GUID first, second;
            ULONG firstSequence;
            WkVxd95UuidInitialize();
            uuidClock = 0x01d2345678abcdefLL;
            guarded.before = 0xcafebabe;
            guarded.after = 0xfeedface;
            /* Above PASSIVE_LEVEL, and with the sequence not written, no UUID:
             * STATUS_RETRY, the output untouched. */
            WkIrql = 2;
            CHECK(uuid(&guarded.value) == (NTSTATUS)0xc000022dL);
            CHECK(!memcmp(&guarded.value, &zero, sizeof(zero)));
            WkIrql = PASSIVE_LEVEL;
            uuidWriteFails = TRUE;
            CHECK(uuid(&guarded.value) == (NTSTATUS)0xc000022dL);
            CHECK(!memcmp(&guarded.value, &zero, sizeof(zero)));
            CHECK(uuidKeyExists && !uuidHaveStored && uuidOpens == 1 && uuidCloses == uuidOpens);
            uuidWriteFails = FALSE;
            CHECK(uuid(&guarded.value) == 0x40020056);
            /* The start's sequence is kept in the registry and flushed. */
            CHECK(uuidWrites == 1 && uuidFlushes == 1 && uuidHaveStored);
            CHECK(uuidOpens == 3 && uuidCloses == uuidOpens);
            firstSequence = uuidStored;
            CHECK((((guarded.value.Data4[0] << 8) | guarded.value.Data4[1]) & 0x3fff) == (uuidStored & 0x3fff));
            first = guarded.value;
            CHECK(guarded.before == 0xcafebabe && guarded.after == 0xfeedface);
            CHECK((first.Data3 >> 12) == 1 && (first.Data4[0] & 0xc0) == 0x80 && (first.Data4[2] & 1));
            CHECK((((ULONGLONG)(first.Data3 & 0xfff) << 48) | ((ULONGLONG)first.Data2 << 32) |
                first.Data1) == (ULONGLONG)uuidClock + 0x146bf33e42c000ULL);
            /* The same clock: the timestamp moves on, the sequence does not. */
            CHECK(uuid(&second) == 0x40020056 && second.Data1 == first.Data1 + 1);
            CHECK(!memcmp(first.Data4, second.Data4, 8) && uuidWrites == 1);
            /* The clock back: the sequence moves on and is written, the node kept. */
            --uuidClock;
            CHECK(uuid(&guarded.value) == 0x40020056 && guarded.value.Data1 == second.Data1 + 1);
            CHECK((((guarded.value.Data4[0] << 8) | guarded.value.Data4[1]) & 0x3fff) ==
                (((first.Data4[0] << 8) | first.Data4[1]) + 1) % 0x4000 && uuidWrites == 2);
            CHECK(uuidStored == firstSequence + 1 && uuidCloses == uuidOpens);
            CHECK(!memcmp(first.Data4 + 2, guarded.value.Data4 + 2, 6));
            uuidClock += 10000;
            CHECK(uuid(&first) == 0x40020056 && first.Data1 == (ULONG)(uuidClock + 0x146bf33e42c000ULL));
            CHECK(first.Data4[0] == guarded.value.Data4[0] && first.Data4[1] == guarded.value.Data4[1]);
            testUuidContention();
        }
        CHECK(!WkVxd95ExecutiveOverride("ExAllocatePoolWithTag", &address));
    }
    /* Record 0123: RtlRandomEx keeps the caller's sequence in its seed and
     * answers 0 to MAXLONG - 1; RtlCaptureStackBackTrace captures nothing. */
    {
        ULONG seed = 1, again = 1, value, i, folded = 0x7fffffffUL;
        PVOID frames[4] = { (PVOID)1, (PVOID)2, (PVOID)3, (PVOID)4 };
        ULONG hash = 0x55;
        value = WkVxd95RandomEx(&seed);
        CHECK(value == ((1UL * 214013UL + 2531011UL) & 0x7fffffffUL) && seed == value && seed != 1);
        CHECK(WkVxd95RandomEx(&again) == value && again == seed);
        for (i = 0; i < 1000; ++i) {
            value = WkVxd95RandomEx(&seed);
            CHECK(value < 0x7fffffffUL && seed == value);
        }
        /* The seed whose next value would be MAXLONG, by the multiplier's
         * inverse modulo 2^32 (Newton's iteration): stepped once more. */
        {
            unsigned int inverse = 214013U, k;
            for (k = 0; k < 5; ++k) inverse *= 2U - 214013U * inverse;
            CHECK(214013U * inverse == 1U);
            seed = (ULONG)(((unsigned int)folded - 2531011U) * inverse) & 0x7fffffffUL;
            CHECK(((seed * 214013UL + 2531011UL) & 0x7fffffffUL) == folded);
            value = (folded * 214013UL + 2531011UL) & 0x7fffffffUL;
            CHECK(value != folded && WkVxd95RandomEx(&seed) == value && seed == value);
        }
        CHECK(WkVxd95CaptureStackBackTrace(0, 4, frames, &hash) == 0 && hash == 0 && frames[0] == (PVOID)1);
        CHECK(WkVxd95CaptureStackBackTrace(1, 0, NULL, NULL) == 0);
    }
    if (failures) { printf("FAIL: %d of %d checks of the VMM approximations\n", failures, checks); return 1; }
    printf("PASS: %d checks of the VMM approximations: none without the option, the three with it, the time\n"
        "conversions the identity, the processor features from CPUID and CR4 gathered once.\n", checks);
    return 0;
}
