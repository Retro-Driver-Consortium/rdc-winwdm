/* XP debug filtering and formatting over the image's debug sink.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXPDEBUG_H
#define WK_WDXPDEBUG_H

#include "wdmfmt.h"
#include "wdmdpfilter.h"

static BOOLEAN WkXpDebugReady(void);
static ULONG WkXpDebugLine(char *line, size_t count);

static volatile ULONG WkW120ComponentMasks[WK_DP_END];
static volatile ULONG WkW120Win2000Mask = 1;

static unsigned WkXpFormatAnsiChar(unsigned short c, unsigned char bytes[2])
{
    ULONG written;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        !NT_SUCCESS(RtlUnicodeToMultiByteN((PCHAR)bytes, 2, &written, &c, sizeof(c))))
        return 0;
    return (unsigned)written;
}

static NTSTATUS NTAPI W120_DbgQueryDebugFilterState(ULONG component, ULONG level)
{
    return wkDpQuery(WkW120ComponentMasks, WkW120Win2000Mask, component, level);
}

static NTSTATUS NTAPI W120_DbgSetDebugFilterState(ULONG component, ULONG level, BOOLEAN enabled)
{
    volatile ULONG *target;
    ULONG old, value, bits = levelMask(level);
    if (component < WK_DP_END) target = &WkW120ComponentMasks[component];
    else if (component == WK_DP_WIN2000) target = &WkW120Win2000Mask;
    else return STATUS_INVALID_PARAMETER_1;
    do {
        old = *target;
        value = enabled ? old | bits : old & ~bits;
    } while ((ULONG)WK_CMPXCHG(target, value, old) != old);
    return STATUS_SUCCESS;
}

static ULONG NTAPI W120_vDbgPrintExWithPrefix(PCSTR prefix, ULONG component, ULONG level,
                                             PCSTR format, va_list args)
{
    char line[WK_DEBUG_BYTES + 1];
    size_t count;
    /* Record 0090: XP SP3 prints on any nonzero filter answer, so an ID past the table prints; a printed
     * message returns 1 and a filtered one 0, as the native readings give. */
    if (component != WK_DP_WIN2000 &&
        !wkDpPrintEnabled(WkW120ComponentMasks, WkW120Win2000Mask, component, level))
        return STATUS_SUCCESS;
    if (!WkXpDebugReady()) return 1;
    count = WkDebugFormat(line, WK_DEBUG_BYTES, WK_FMT_DEBUG | WK_FMT_XP,
                          prefix, format, args, WkXpFormatAnsiChar);
    line[count] = 0;
    (void)WkXpDebugLine(line, count);
    return 1;
}

static ULONG NTAPI W120_vDbgPrintEx(ULONG component, ULONG level, PCSTR format, va_list args)
{
    return W120_vDbgPrintExWithPrefix(NULL, component, level, format, args);
}

static ULONG WK_CDECL W120_DbgPrintEx(ULONG component, ULONG level, PCSTR format, ...)
{
    va_list args;
    ULONG status;
    va_start(args, format);
    status = W120_vDbgPrintEx(component, level, format, args);
    va_end(args);
    return status;
}

#endif
