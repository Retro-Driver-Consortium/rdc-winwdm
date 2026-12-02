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
#include "vxd_host.h"
#include "wdmcpu.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int gathers, cx8;
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info)
{
    ++gathers;
    info->Features = (1u << 4) | (1u << 25) | 1u | (cx8 ? 1u << 8 : 0);   /* RDTSC, SSE, an FPU */
    info->FeaturesEcx = 0;
    info->Extended = 0;
    info->Cr4 = 0x200u;                             /* OSFXSR */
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

    CHECK(WkVxdXpMemoryLookup(0x0400, FALSE, TRUE, owned) == (PVOID)stage2Name);
    CHECK(WkVxdXpMemoryLookup(0x0400, FALSE, FALSE, owned) == NULL);
    CHECK(WkVxdXpMemoryLookup(0x0400, TRUE, TRUE, owned) == NULL);
    CHECK(WkVxdXpMemoryLookup(0x030a, FALSE, TRUE, owned) == NULL);
    for (i = 0; i < sizeof(laterVmm) / sizeof(laterVmm[0]); ++i) {
        CHECK(WkVxdXpMemoryLookup(laterVmm[i], FALSE, FALSE, owned) == NULL);
        CHECK(WkVxdXpMemoryLookup(laterVmm[i], FALSE, TRUE, owned) == NULL);
        CHECK(WkVxdXpMemoryLookup(laterVmm[i], FALSE, FALSE, valid) == NULL);
        CHECK(WkVxdXpMemoryLookup(laterVmm[i], FALSE, TRUE, valid) == NULL);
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
    CHECK(WkVxdXpCompareExchange64() == NULL);
    testXpMemoryLookup();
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
    if (failures) { printf("FAIL: %d of %d checks of the VMM approximations\n", failures, checks); return 1; }
    printf("PASS: %d checks of the VMM approximations: none without the option, the three with it, the time\n"
        "conversions the identity, the processor features from CPUID and CR4 gathered once.\n", checks);
    return 0;
}
