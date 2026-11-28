/* Host checks for the AVSTEST exact YUY2 selector.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "avstream_format.h"

int main(void)
{
    assert(AvsMatchesYuy2(AVS_FOURCC_YUY2, 160, 120, 160, 120));
    assert(AvsMatchesYuy2(AVS_FOURCC_YUY2, 160, -120, 160, 120));
    assert(!AvsMatchesYuy2(0x47504a4dUL, 160, 120, 160, 120));
    assert(!AvsMatchesYuy2(AVS_FOURCC_YUY2, 320, 120, 160, 120));
    assert(!AvsMatchesYuy2(AVS_FOURCC_YUY2, 160, 240, 160, 120));
    assert(!AvsMatchesYuy2(AVS_FOURCC_YUY2, 160, LONG_MIN, 160, 120));
    puts("AVSTEST: exact YUY2 format selection passed");
    return 0;
}
