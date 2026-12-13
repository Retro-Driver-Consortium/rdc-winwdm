/* Host test of the shared processor-feature core (src/kernel/wdmcpu.c,
 * design record 0040, section 3.3; record 0042, section 3.4): each PF_
 * feature over a fake CPUID/CR4 info, the SSE forms and PAE by CR4, 3DNow
 * by the extended leaf, CR0.EM, the cached division test, and a NULL info.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "wdmcpu.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static unsigned long cr0;
static int divisionAnswer, divisionCalls;

unsigned long WkCpuReadCr0(void) { return cr0; }
int WkCpuDivideErrata(void) { ++divisionCalls; return divisionAnswer; }

int main(void)
{
    WK_CPU_INFO info;
    info.Features = 0;
    info.FeaturesEcx = 0;
    info.Extended = 0;
    info.Cr4 = 0;
    info.IntelSignature = 0;
    info.Cr0 = WK_CR0_EM;
    info.DivideErrata = 0;

    /* No CPUID, no CR4, CR0.EM set: the FPU reads as emulated, everything
     * else off. */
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
    info.Cr0 = 0;
    info.Features = 1u | (1u << 4) | (1u << 8) | (1u << 23);
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_EMULATED, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_COMPARE_EXCHANGE_DOUBLE, &info) == 1);
    CHECK(WkCpuFeature(WK_PF_MMX_INSTRUCTIONS_AVAILABLE, &info) == 1);
    CHECK(WkCpuFeature(WK_PF_RDTSC_INSTRUCTION_AVAILABLE, &info) == 1);

    /* CR0.EM set by the system: the x87 is emulated whatever CPUID reports,
     * and MMX, which the processor faults with EM set, is not available; a
     * processor without an x87 the system does not emulate reads as not
     * emulated (XP's answer follows the system, not the CPUID bit). */
    info.Cr0 = WK_CR0_EM;
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_EMULATED, &info) == 1);
    CHECK(WkCpuFeature(WK_PF_MMX_INSTRUCTIONS_AVAILABLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_COMPARE_EXCHANGE_DOUBLE, &info) == 1);
    info.Cr0 = 0x11u;   /* PE and ET, EM clear */
    info.Features = 0;
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_EMULATED, &info) == 0);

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

    /* Hardware and OS support are both present, but EM still faults SSE. */
    info.Features = (1u << 25) | (1u << 26);
    info.Cr0 = WK_CR0_EM;
    CHECK(WkCpuFeature(WK_PF_XMMI_INSTRUCTIONS_AVAILABLE, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE, &info) == 0);
    info.Cr0 = 0;

    /* PAE by CR4's bit alone; 3DNow by the extended leaf's top bit. */
    info.Features = 0;
    info.Cr4 = 0x20u;
    CHECK(WkCpuFeature(WK_PF_PAE_ENABLED, &info) == 1);
    info.Cr4 = 0;
    CHECK(WkCpuFeature(WK_PF_PAE_ENABLED, &info) == 0);
    info.Extended = 1u << 31;
    CHECK(WkCpuFeature(WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE, &info) == 1);
    info.Cr0 = WK_CR0_EM;
    CHECK(WkCpuFeature(WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE, &info) == 0);
    info.Cr0 = 0;
    info.Extended = 0;
    CHECK(WkCpuFeature(WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE, &info) == 0);

    /* The errata is the cached division test's answer, not a CPUID bit; a
     * NULL info is 0. */
    info.Features = 0xffffffffUL;
    info.Cr4 = 0xffffffffUL;
    info.Extended = 0xffffffffUL;
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_PRECISION_ERRATA, &info) == 0);
    info.DivideErrata = 1;
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_PRECISION_ERRATA, &info) == 1);
    info.DivideErrata = 0;

    /* The NT and supplement helper reads CR0 on each call but runs the
     * division probe only once. Change both inputs after the first call. */
    info.Features = 1;
    divisionAnswer = 1;
    WkCpuSystemState(&info);
    CHECK(info.Cr0 == 0 && info.DivideErrata == 1 && divisionCalls == 1);
    cr0 = WK_CR0_EM;
    divisionAnswer = 0;
    WkCpuSystemState(&info);
    CHECK(info.Cr0 == WK_CR0_EM && info.DivideErrata == 1 && divisionCalls == 1);
    CHECK(WkCpuFeature(WK_PF_FLOATING_POINT_EMULATED, &info) == 1);
    CHECK(WkCpuFeature(11u, &info) == 0);
    CHECK(WkCpuFeature(WK_PF_XMMI_INSTRUCTIONS_AVAILABLE, NULL) == 0);

    if (failures) { printf("wdmcpu: %d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the shared processor-feature core: each PF_ feature over a fake CPUID and CR4,\n"
           "the SSE forms and PAE by CR4, 3DNow by the extended leaf, CR0.EM for the emulated x87, MMX, 3DNow and SSE forms,\n"
           "the cached division test for the errata.\n", checks);
    return 0;
}
