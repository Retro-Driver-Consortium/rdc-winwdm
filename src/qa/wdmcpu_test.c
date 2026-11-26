/* Host test of the shared processor-feature core (src/kernel/wdmcpu.c,
 * design record 0040, section 3.3; record 0042, section 3.4): each PF_
 * feature over a fake CPUID/CR4 info, the SSE forms and PAE by CR4, 3DNow
 * by the extended leaf, the errata always FALSE, and a NULL info.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "wdmcpu.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    WK_CPU_INFO info;
    info.Features = 0;
    info.FeaturesEcx = 0;
    info.Extended = 0;
    info.Cr4 = 0;

    /* No CPUID and no CR4: the FPU reads as emulated, everything else off. */
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_PRECISION_ERRATA, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_EMULATED, &info) == 1);
    CHECK(WkCpuFeature(WK_PF_COMPARE_EXCHANGE_DOUBLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_MMX_INSTRUCTIONS_AVAILABLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_PPC_MOVEMEM_64BIT_OK, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_ALPHA_BYTE_INSTRUCTIONS, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_XMMI_INSTRUCTIONS_AVAILABLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_RDTSC_INSTRUCTION_AVAILABLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_PAE_ENABLED, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE, &info) == 0);

    /* The base features from leaf 1 EDX: bits 0, 4, 8, 23. */
    info.Features = 1u | (1u << 4) | (1u << 8) | (1u << 23);
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_EMULATED, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_COMPARE_EXCHANGE_DOUBLE, &info) == 1);
    CHECK(WkCpuFeature(WK_PF_MMX_INSTRUCTIONS_AVAILABLE, &info) == 1);
    CHECK(WkCpuFeature(WK_PF_RDTSC_INSTRUCTION_AVAILABLE, &info) == 1);

    /* The SSE forms need CR4's OSFXSR, not only the CPUID bit (detect, not
     * assume); a cleared OSFXSR answers FALSE whatever CPUID says. */
    info.Features = 1u << 25;
    info.Cr4 = 0;
    CHECK(WkCpuFeature(WK_PF_XMMI_INSTRUCTIONS_AVAILABLE, &info) == 0);
    info.Cr4 = 0x200u;
    CHECK(WkCpuFeature(WK_PF_XMMI_INSTRUCTIONS_AVAILABLE, &info) == 1);
    info.Features = 1u << 26;
    info.Cr4 = 0;
    CHECK(WkCpuFeature(WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE, &info) == 0);
    info.Cr4 = 0x200u;
    CHECK(WkCpuFeature(WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE, &info) == 1);

    /* PAE by CR4's bit alone; 3DNow by the extended leaf's top bit. */
    info.Features = 0;
    info.Cr4 = 0x20u;
    CHECK(WkCpuFeature(WK_PF_PAE_ENABLED, &info) == 1);
    info.Cr4 = 0;
    CHECK(WkCpuFeature(WK_PF_PAE_ENABLED, &info) == 0);
    info.Extended = 1u << 31;
    CHECK(WkCpuFeature(WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE, &info) == 1);
    info.Extended = 0;
    CHECK(WkCpuFeature(WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE, &info) == 0);

    /* The errata stays FALSE even with a full FPU, and a NULL info is 0. */
    info.Features = 0xffffffffUL;
    info.Cr4 = 0xffffffffUL;
    info.Extended = 0xffffffffUL;
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_PRECISION_ERRATA, &info) == 0);
    CHECK(WkCpuFeature(11u, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_XMMI_INSTRUCTIONS_AVAILABLE, NULL) == 0);

    if (failures) { printf("wdmcpu: %d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the shared processor-feature core: each PF_ feature over a fake CPUID and CR4,\n"
           "the SSE forms and PAE by CR4, 3DNow by the extended leaf, the errata always FALSE.\n", checks);
    return 0;
}
