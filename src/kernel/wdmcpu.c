/* The pure test behind ExIsProcessorFeaturePresent (design record 0040,
 * section 3.3; record 0042, section 3.4); see wdmcpu.h. The answer is the
 * processor's own: CPUID leaf 1 EDX for the base features, CR4's OSFXSR for
 * the SSE forms and its PAE bit, the extended leaf for 3DNow, CR0's EM for
 * the emulated x87 (MMX, 3DNow and the SSE forms fault while it is set),
 * and the cached division test for the errata. The bit positions are the
 * processors' manuals' (Intel SDM volume 3, CR0 and CR4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdmcpu.h"

#define WK_CR4_PAE     0x20u   /* CR4 bit 5 */
#define WK_CR4_OSFXSR  0x200u  /* CR4 bit 9 */

int WkCpuFeature(unsigned long feature, const WK_CPU_INFO *info)
{
    if (!info) return 0;
    switch (feature) {
    case WK_PF_FLOATING_POINT_PRECISION_ERRATA:
        return info->DivideErrata != 0;
    case WK_PF_FLOATING_POINT_EMULATED:
        return (info->Cr0 & WK_CR0_EM) != 0;
    case WK_PF_COMPARE_EXCHANGE_DOUBLE:
        return (info->Features >> 8) & 1u;
    case WK_PF_MMX_INSTRUCTIONS_AVAILABLE:
        return ((info->Features >> 23) & 1u) && !(info->Cr0 & WK_CR0_EM);
    case WK_PF_PPC_MOVEMEM_64BIT_OK:
    case WK_PF_ALPHA_BYTE_INSTRUCTIONS:
        return 0;   /* not x86 features */
    case WK_PF_XMMI_INSTRUCTIONS_AVAILABLE:
        return ((info->Features >> 25) & 1u) && (info->Cr4 & WK_CR4_OSFXSR) != 0 &&
               !(info->Cr0 & WK_CR0_EM);
    case WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE:
        return ((info->Extended >> 31) & 1u) && !(info->Cr0 & WK_CR0_EM);
    case WK_PF_RDTSC_INSTRUCTION_AVAILABLE:
        return (info->Features >> 4) & 1u;
    case WK_PF_PAE_ENABLED:
        return (info->Cr4 & WK_CR4_PAE) != 0;
    case WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE:
        return ((info->Features >> 26) & 1u) && (info->Cr4 & WK_CR4_OSFXSR) != 0 &&
               !(info->Cr0 & WK_CR0_EM);
    default:
        return 0;
    }
}

void WkCpuSystemState(WK_CPU_INFO *info)
{
#if (defined(_MSC_VER) && defined(_M_IX86)) || defined(WK_CPU_STATE_TEST)   /* x64 images: no x87 emulation, no FDIV part */
    static volatile long tested;
    static int errata;
    info->Cr0 = WkCpuReadCr0();
    /* Run once; two first callers both running it answer the same. */
    if (!tested) {
        if ((info->Features & 1u) && !(info->Cr0 & WK_CR0_EM)) errata = WkCpuDivideErrata();
        tested = 1;
    }
    info->DivideErrata = (unsigned long)errata;
#else
    info->Cr0 = (info->Features & 1u) ? 0 : WK_CR0_EM;
    info->DivideErrata = 0;
#endif
}

#if defined(_MSC_VER) && defined(_M_IX86)
unsigned long WkCpuReadCr0(void)
{
    unsigned long value;
    __asm {
        mov eax, cr0
        mov value, eax
    }
    return value;
}

/* The Pentium FDIV test, the form of vxd_plat.asm's WkPlatTestFdiv: with
 * interrupts off, TS cleared and NE set for the test only (native error
 * reporting, no IRQ13 window), the owner's x87 image saved and restored
 * whole, 4195835 - (4195835 / 3145727) * 3145727 nonzero on an affected
 * part. Nothing is touched while CR0.EM says the x87 is emulated. */
int WkCpuDivideErrata(void)
{
    unsigned char image[108];
    long dividend = 4195835, divisor = 3145727, residual = 0;
    unsigned long emulated = 0;
    __asm {
        pushfd
        cli
        mov ecx, cr0
        test ecx, 4
        jz test_fdiv
        mov emulated, 1
        jmp restore_flags
    test_fdiv:
        mov edx, ecx
        and edx, 0xfffffff7
        or edx, 0x20
        mov cr0, edx
        lea edx, image
        fnsave [edx]
        fwait
        fild dword ptr [dividend]
        fidiv dword ptr [divisor]
        fimul dword ptr [divisor]
        fisubr dword ptr [dividend]
        fistp dword ptr [residual]
        fwait
        lea edx, image
        frstor [edx]
        mov cr0, ecx
    restore_flags:
        popfd
    }
    return !emulated && residual != 0;
}
#endif
