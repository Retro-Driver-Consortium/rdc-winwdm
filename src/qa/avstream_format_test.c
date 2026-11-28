/* Host checks for AVSTEST video selectors.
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
    assert(!AvsPreferCameraFormat(0, 1, 0, 0, 0));
    assert(AvsPreferCameraFormat(AVS_FOURCC_MJPG, 320 * 240, 0, 0, 0));
    assert(AvsPreferCameraFormat(AVS_FOURCC_MJPG, 160 * 120, AVS_FOURCC_MJPG, 320 * 240, 0));
    assert(AvsPreferCameraFormat(AVS_FOURCC_YUY2, 640 * 480, AVS_FOURCC_MJPG, 160 * 120, 0));
    assert(!AvsPreferCameraFormat(AVS_FOURCC_MJPG, 160 * 120, AVS_FOURCC_YUY2, 640 * 480, 0));
    assert(AvsPreferCameraFormat(AVS_FOURCC_YUY2, 320 * 240, AVS_FOURCC_YUY2, 640 * 480, 0));
    assert(!AvsPreferCameraFormat(AVS_FOURCC_YUY2, 320 * 240, AVS_FOURCC_YUY2, 320 * 240, 0));
    assert(!AvsPreferCameraFormat(AVS_FOURCC_YUY2, 160 * 120, 0, 0, 1));
    assert(!AvsPreferCameraFormat(AVS_FOURCC_YUY2, 160 * 120, AVS_FOURCC_MJPG, 320 * 240, 1));
    assert(AvsPreferCameraFormat(AVS_FOURCC_MJPG, 320 * 240, 0, 0, 1));
    assert(AvsPreferCameraFormat(AVS_FOURCC_MJPG, 160 * 120, AVS_FOURCC_MJPG, 320 * 240, 1));
    assert(!AvsPreferCameraFormat(AVS_FOURCC_MJPG, 320 * 240, AVS_FOURCC_MJPG, 160 * 120, 1));
    puts("AVSTEST: exact YUY2 and camera format selection passed");
    return 0;
}
