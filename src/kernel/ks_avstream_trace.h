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

/* Every line the trace routines print starts with this tag. The routines
 * exist only in qualification builds, so the tag marks qualification-only
 * output: a release reading refuses any line that carries it (the judge,
 * src/qa/ks_file_read.py, reads the tag from here). Print qualification-only
 * text through these routines only, never through a release logging routine. */
#define WK_AVS_QTAG "[QTRACE] "

#if defined(WK_AVS_QEMU_TRACE) && !defined(WK_AVS_TRACE_TEST)
#include "wkcc.h"

/* One complete record per call: the tag before every line, the parts, the
 * value in hexadecimal when there is one, and a line end when the text has
 * none, all written with interrupts masked, so that no other writer on the
 * debug port (a DPC or an interrupt tracing in turn on the uniprocessor
 * guests) can split a record or its tag. */
static __inline void WkAvsTraceRecord(const char *a, const char *b, const char *c,
                                      int hasValue, unsigned long value)
{
    static const char digits[] = "0123456789abcdef";
    const char *parts[3], *s, *tag;
    int i, shift, lineStart = 1;
    unsigned long flags = WkCcSaveDisable();
    parts[0] = a;
    parts[1] = b;
    parts[2] = c;
    for (i = 0; i < 3; ++i) {
        for (s = parts[i]; s && *s; ++s) {
            if (lineStart)
                for (tag = WK_AVS_QTAG; *tag; ++tag) WkCcOutByte(0xe9, (unsigned char)*tag);
            lineStart = *s == '\n';
            WkCcOutByte(0xe9, (unsigned char)*s);
        }
    }
    if (hasValue) {
        if (lineStart)
            for (tag = WK_AVS_QTAG; *tag; ++tag) WkCcOutByte(0xe9, (unsigned char)*tag);
        for (shift = 28; shift >= 0; shift -= 4)
            WkCcOutByte(0xe9, (unsigned char)digits[(value >> shift) & 15]);
        lineStart = 0;
    }
    if (!lineStart) {
        WkCcOutByte(0xe9, '\r');
        WkCcOutByte(0xe9, '\n');
    }
    WkCcRestore(flags);
}

/* A whole line (its line end may be left off). */
static __inline void WkAvsTrace(const char *message)
{
    WkAvsTraceRecord(message, 0, 0, 0, 0);
}

/* A whole line of up to three parts, the run-time text among them. */
static __inline void WkAvsTraceParts(const char *a, const char *b, const char *c)
{
    WkAvsTraceRecord(a, b, c, 0, 0);
}

/* A whole line: the message, then the value in eight hexadecimal digits. */
static __inline void WkAvsTraceValue(const char *message, unsigned long value)
{
    WkAvsTraceRecord(message, 0, 0, 1, value);
}
#else
#define WkAvsTrace(message) ((void)0)
#define WkAvsTraceParts(a, b, c) ((void)0)
#define WkAvsTraceValue(message, value) ((void)0)
#endif

#endif
