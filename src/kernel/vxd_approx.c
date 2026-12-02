/* The WDM 1.20 opt-in's approximations on the VMM backend (design record
 * 0042, section 3.4): the three names that are missing without the option,
 * read by the loader's resolver only with it. Each is approximate where it
 * is declared.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdmcpu.h"

VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info);   /* vxd_plat.asm */

/* The identity. The VMM backend's system time is the CMOS clock's, which
 * Windows 95 keeps in local time (record 0042, section 3.4), so a time the
 * backend gave converts to itself; a UTC time from elsewhere is off by the
 * bias. Approximate, the exact form (record 0040, section 3.1) is release 2. */
static VOID NTAPI exSystemTimeToLocalTime(PLARGE_INTEGER system, PLARGE_INTEGER local)
{
    *local = *system;
}
static VOID NTAPI exLocalTimeToSystemTime(PLARGE_INTEGER local, PLARGE_INTEGER system)
{
    *system = *local;
}

/* The shared core (wdmcpu.c) over the CPUID leaves and CR4 gathered once. */
static WK_CPU_INFO cpuInfo;
static BOOLEAN cpuRead;
static BOOLEAN NTAPI exIsProcessorFeaturePresent(ULONG feature)
{
    if (!cpuRead) {
        WkPlatCpuInfo(&cpuInfo);
        cpuRead = TRUE;
    }
    return (BOOLEAN)WkCpuFeature(feature, &cpuInfo);
}

/* XP DDK ntddk.h:6864-6871. The two register arguments are pointers,
 * and EDX:EAX returns the value that was in destination. */
static LONGLONG FASTCALL compareExchange64(volatile LONGLONG *destination,
    LONGLONG *exchange, LONGLONG *comparand)
{
    return WkCcCompareExchange64(destination, *exchange, *comparand);
}

PVOID WkVxdXpCompareExchange64(VOID)
{
    return exIsProcessorFeaturePresent(WK_PF_COMPARE_EXCHANGE_DOUBLE) ?
        (PVOID)compareExchange64 : NULL;
}

const WK_EXPORT WkApproximateExports[] = {
    { "ExSystemTimeToLocalTime", (PVOID)exSystemTimeToLocalTime },
    { "ExLocalTimeToSystemTime", (PVOID)exLocalTimeToSystemTime },
    { "ExIsProcessorFeaturePresent", (PVOID)exIsProcessorFeaturePresent },
    { NULL, NULL }
};

/* The loader's lookup in the table above, only with the option (record
 * 0042, section 3.4): NULL without it, and NULL for a name not there. */
static char approxLower(char c) { return (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
PVOID WkApproximateLookup(BOOLEAN optedIn, const char *name)
{
    const WK_EXPORT *x;
    for (x = optedIn ? WkApproximateExports : NULL; x && x->Name; ++x) {
        const char *a = x->Name, *b = name;
        /* ASCII case folded, as the loader matches every kernel name. */
        while (*a && approxLower(*a) == approxLower(*b)) { ++a; ++b; }
        if (approxLower(*a) == approxLower(*b)) return x->Address;
    }
    return NULL;
}
