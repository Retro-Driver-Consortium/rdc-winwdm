/* QEMU debug-port traces for the native AVStream reading.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KS_AVSTREAM_TRACE_H
#define KS_AVSTREAM_TRACE_H

#if !defined(WK_AVS_QUALIFICATION) && (defined(WK_AVS_QEMU_TRACE) || \
    defined(WK_AVS_QEMU_UHCI) || defined(WK_AVS_QEMU_WPP) || \
    defined(WK_AVS_QEMU_MAP98) || defined(WK_AVS_QEMU_KS_START))
#error AVStream QEMU fixtures require a qualification build
#endif

#ifdef WK_AVS_QEMU_TRACE
#include "wkcc.h"

static __inline void WkAvsTrace(const char *message)
{
    while (*message) WkCcOutByte(0xe9, (unsigned char)*message++);
}

static __inline void WkAvsTraceValue(const char *message, unsigned long value)
{
    static const char digits[] = "0123456789abcdef";
    int shift;
    WkAvsTrace(message);
    for (shift = 28; shift >= 0; shift -= 4)
        WkCcOutByte(0xe9, (unsigned char)digits[(value >> shift) & 15]);
    WkAvsTrace("\r\n");
}
#else
#define WkAvsTrace(message) ((void)0)
#define WkAvsTraceValue(message, value) ((void)0)
#endif

#endif
