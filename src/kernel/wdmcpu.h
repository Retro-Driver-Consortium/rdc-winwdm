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
    unsigned long IntelSignature; /* CPUID leaf 1 EAX on GenuineIntel */
    unsigned long Cr0;           /* CR0: EM set while the system emulates the x87 */
    unsigned long DivideErrata;  /* nonzero once the x87 division test failed */
    unsigned long Signature;     /* CPUID leaf 1 EAX, whatever the maker (WINWDM.386 and WDMHOST.SYS) */
} WK_CPU_INFO;

#define WK_CR0_EM 0x4u           /* CR0 bit 2 */

/* Whether the feature is present; 1 or 0. No kernel call and no C library. */
int WkCpuFeature(unsigned long feature, const WK_CPU_INFO *info);

/* CR0 and the cached division test into info, after the backend's own
 * CPUID read (WDMHOST.SYS and WKW120.SYS; WINWDM.386 reads both in
 * vxd_plat.asm). A host test has no CR0: the x87 is taken as emulated there
 * where CPUID reports none, and the test is not run. */
void WkCpuSystemState(WK_CPU_INFO *info);

#if defined(_MSC_VER) || defined(WK_CPU_STATE_TEST)
/* Ring 0 only (the kernel images compile this file): CR0 as it stands, and
 * the Pentium division test, 1 when the x87 answers it wrongly. The test
 * keeps the current owner's whole x87 state; it is run once and cached by
 * its caller. */
unsigned long WkCpuReadCr0(void);
int WkCpuDivideErrata(void);
#endif

#endif
