/* Vista downlevel registration, design record 0089, section 5.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6_VISTA_H
#define WKN6_VISTA_H

#include "ndis6pure.h"

/* Major and minor come from native NdisGetVersion. Zero means that the
 * version cannot be represented as an NDIS 6 level. */
unsigned WkN6VistaNativeLevel(unsigned major, unsigned minor);

int WkN6VistaAdopt(const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *chars,
    unsigned nativeLevel);

/* The output is a full ABI struct with the revision-1 wire size in Header.
 * Both conversions allow in-place use and leave output alone on failure. */
WKN6_STATUS WkN6VistaDowngrade(
    const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *in,
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS *out, unsigned nativeLevel);
WKN6_STATUS WkN6VistaConvertGeneralAttributes(
    const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *in,
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *out);

/* Returns the introducing level of a downlevel export, or zero for all
 * other names. The caller compares the result with the native level. */
unsigned WkN6VistaNeedsName(const char *name);

#endif
