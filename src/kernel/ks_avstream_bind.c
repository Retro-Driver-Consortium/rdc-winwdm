/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_bind.h"

static const struct {
    const char *Name;
    unsigned Step;
} deferred[] = {
#define WK_AVS_DEFERRED_2(name)
#define WK_AVS_DEFERRED_3(name) { #name, 3 },
#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) WK_AVS_DEFERRED_##step(name)
#include "ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
};

unsigned WkAvsDeferredStep(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(deferred) / sizeof(deferred[0]); ++i) {
        const char *a = name;
        const char *b = deferred[i].Name;
        while (*a && *a == *b) {
            ++a;
            ++b;
        }
        if (!*a && !*b) return deferred[i].Step;
    }
    return 0;
}
