/* AVStream exports whose implementations are deferred by design record 0050.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "nt_legacy.h"
#include <ks.h>
#include "ks_avstream.h"

/* A direct caller of the standalone image gets a diagnostic and a failure
 * result. These routines own no objects and leave all caller storage alone. */
#define WK_AVS_STUB_2(name, type, args, failure)
#define WK_AVS_STUB_3(name, type, args, failure) \
    type NTAPI name args \
    { \
        DbgPrint("KS: %s unavailable (AVStream step %u)\n", #name, 3U); \
        failure; \
    }
#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) WK_AVS_STUB_##step(name, type, args, failure)
#include "ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
