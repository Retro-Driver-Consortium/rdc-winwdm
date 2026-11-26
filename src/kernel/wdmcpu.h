/* What ExIsProcessorFeaturePresent answers from (design record 0040, section
 * 3.3; record 0042, section 3.4): the CPUID leaves and CR4 gathered once by
 * each backend's own hook, and the pure test over them, shared by both
 * backends (WDMHOST.SYS and WINWDM.386) and host-tested once (wdmcpu_test).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMCPU_H
#define WINWDM_WDMCPU_H

/* The PF_ feature numbers of XP wdm.h (5977 to 5987). */
#define WK_PF_FLOATING_POINT_PRECISION_ERRATA 0u
#define WK_PF_FLOATING_POINT_EMULATED          1u
#define WK_PF_COMPARE_EXCHANGE_DOUBLE          2u
#define WK_PF_MMX_INSTRUCTIONS_AVAILABLE       3u
#define WK_PF_PPC_MOVEMEM_64BIT_OK             4u
#define WK_PF_ALPHA_BYTE_INSTRUCTIONS          5u
#define WK_PF_XMMI_INSTRUCTIONS_AVAILABLE      6u
#define WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE     7u
#define WK_PF_RDTSC_INSTRUCTION_AVAILABLE      8u
#define WK_PF_PAE_ENABLED                      9u
#define WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE    10u

/* The leaves the hook gathers, each 0 where it cannot be read. */
typedef struct {
    unsigned long Features;      /* CPUID leaf 1 EDX */
    unsigned long FeaturesEcx;   /* CPUID leaf 1 ECX */
    unsigned long Extended;      /* CPUID leaf 80000001h EDX */
    unsigned long Cr4;           /* CR4 */
} WK_CPU_INFO;

/* Whether the feature is present; 1 or 0. No kernel call and no C library. */
int WkCpuFeature(unsigned long feature, const WK_CPU_INFO *info);

#endif
