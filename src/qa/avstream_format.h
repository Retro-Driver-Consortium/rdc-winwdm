/* Exact format selection for AVSTEST.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_FORMAT_H
#define AVSTREAM_FORMAT_H

/* YUY2 subtype and compression in XP DDK 5.1.2600.1106 inc/wxp/ksmedia.h. */
#define AVS_FOURCC_YUY2 0x32595559UL

static int AvsMatchesYuy2(unsigned long compression, long width, long height,
                          long wantedWidth, long wantedHeight)
{
    return compression == AVS_FOURCC_YUY2 && width == wantedWidth &&
           (height == wantedHeight || height == -wantedHeight);
}

#endif
