/* The pure test behind ExIsProcessorFeaturePresent (design record 0040,
 * section 3.3; record 0042, section 3.4); see wdmcpu.h. The answer is the
 * processor's own: CPUID leaf 1 EDX for the base features, CR4's OSFXSR for
 * the SSE forms and its PAE bit, and the extended leaf for 3DNow. The bit
 * positions are the processors' manuals'.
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
        /* The division test needs a usable coprocessor context, release 2
         * (record 0042, section 3.4). */
        return 0;
    case WK_PF_FLOATING_POINT_EMULATED:
        return !(info->Features & 1u);
    case WK_PF_COMPARE_EXCHANGE_DOUBLE:
        return (info->Features >> 8) & 1u;
    case WK_PF_MMX_INSTRUCTIONS_AVAILABLE:
        return (info->Features >> 23) & 1u;
    case WK_PF_PPC_MOVEMEM_64BIT_OK:
    case WK_PF_ALPHA_BYTE_INSTRUCTIONS:
        return 0;   /* not x86 features */
    case WK_PF_XMMI_INSTRUCTIONS_AVAILABLE:
        return ((info->Features >> 25) & 1u) && (info->Cr4 & WK_CR4_OSFXSR) != 0;
    case WK_PF_3DNOW_INSTRUCTIONS_AVAILABLE:
        return (info->Extended >> 31) & 1u;
    case WK_PF_RDTSC_INSTRUCTION_AVAILABLE:
        return (info->Features >> 4) & 1u;
    case WK_PF_PAE_ENABLED:
        return (info->Cr4 & WK_CR4_PAE) != 0;
    case WK_PF_XMMI64_INSTRUCTIONS_AVAILABLE:
        return ((info->Features >> 26) & 1u) && (info->Cr4 & WK_CR4_OSFXSR) != 0;
    default:
        return 0;
    }
}
