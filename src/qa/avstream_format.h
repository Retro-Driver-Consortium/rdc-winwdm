/* Format selection for AVSTEST.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_FORMAT_H
#define AVSTREAM_FORMAT_H

/* FOURCC subtypes and compression in XP DDK 5.1.2600.1106 inc/wxp/ksmedia.h. */
#define AVS_FOURCC_YUY2 0x32595559UL
#define AVS_FOURCC_MJPG 0x47504a4dUL

static int AvsMatchesYuy2(unsigned long compression, long width, long height,
                          long wantedWidth, long wantedHeight)
{
    return compression == AVS_FOURCC_YUY2 && width == wantedWidth &&
           (height == wantedHeight || height == -wantedHeight);
}

static int AvsPreferCameraFormat(unsigned long compression, unsigned long pixels,
                                 unsigned long bestCompression, unsigned long bestPixels,
                                 int mjpegOnly)
{
    if (compression != AVS_FOURCC_MJPG &&
        (mjpegOnly || compression != AVS_FOURCC_YUY2)) return 0;
    if (!bestPixels) return 1;
    if (compression != bestCompression) return compression == AVS_FOURCC_YUY2;
    return pixels < bestPixels;
}

#endif
