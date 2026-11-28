/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include "../kernel/ks_avstream_bind.h"

int main(void)
{
    assert(WkAvsDeferredStep("KsInitializeDriver") == 0);
    assert(WkAvsDeferredStep("KsGetObjectFromFileObject") == 0);
    assert(WkAvsDeferredStep("_KsEdit") == 0);
    assert(WkAvsDeferredStep("KsStreamPointerAdvanceOffsetsAndUnlock") == 3);
    assert(WkAvsDeferredStep("KsPinGetReferenceClockInterface") == 3);
    assert(WkAvsDeferredStep("KsCreatePin") == 0);
    assert(WkAvsDeferredStep("KsInitialize") == 0);
    assert(WkAvsDeferredStep("KsInitializeDriverEx") == 0);
    assert(WkAvsDeferredStep("ksInitializeDriver") == 0);
    assert(WkAvsDeferredStep("KsEdit") == 0);
    assert(WkAvsDeferredStep("") == 0);
#define WK_AVS_AVAILABLE_2 0
#define WK_AVS_AVAILABLE_3 3
#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) \
    assert(WkAvsDeferredStep(#name) == WK_AVS_AVAILABLE_##step);
#include "../kernel/ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
    puts("avstream_bind_test: deferred names, step diagnostics and exact spelling passed");
    return 0;
}
