/* The private KS resolver of the WDM supplement (design record 0050, section 4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "pebind.h"

static const WKPB_ENTRY provider[] = {
#define WK_AVS_EXPORT(owner, step, name, bytes, result, args, failure) { #name, (PVOID)name },
#include "ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
    { "KsCompletePendingRequest", (PVOID)KsCompletePendingRequest },
    { "KsPinGetTrailingEdgeStreamPointer", (PVOID)KsPinGetTrailingEdgeStreamPointer },
    { "KsStreamPointerLock", (PVOID)KsStreamPointerLock }
};

PVOID NTAPI WkW120AvsAddress(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(provider) / sizeof(provider[0]); ++i) {
        const char *p = provider[i].Name, *q = name;
        while (*p && *p == *q) { ++p; ++q; }
        if (*p == *q) return provider[i].Address;
    }
    return NULL;
}
