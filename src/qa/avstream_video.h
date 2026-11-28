/* Counted synthetic AVStream video test source.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_VIDEO_H
#define AVSTREAM_VIDEO_H

#include "avstream_pattern.h"

typedef struct {
    ULONG Calls, Frames;
    BOOLEAN Active, Reentered, AtDispatch;
    ULONG ChunkBytes;
} AVS_VIDEO;

/* KSDATAFORMAT_VIDEOINFOHEADER, XP DDK 5.1.2600.1106 inc/wxp/ksmedia.h. */
typedef struct {
    KSDATAFORMAT Format;
    LONG Source[4], Target[4];
    ULONG BitRate, BitErrorRate;
    LONGLONG AvgTimePerFrame;
    ULONG BitmapSize;
    LONG Width, Height;
    USHORT Planes, BitCount;
    ULONG Compression, ImageSize;
    LONG XPelsPerMeter, YPelsPerMeter;
    ULONG ClrUsed, ClrImportant;
} CAPTURE_FORMAT;

/* XP DDK 5.1.2600.1106 inc/crt/uuids.h. */
#define AVS_RGB24_GUID 0xe436eb7d,0x524f,0x11ce,{0x9f,0x53,0,0x20,0xaf,0x0b,0xa7,0x70}
extern const CAPTURE_FORMAT WkAvsVideoFormat;
NTSTATUS NTAPI WkAvsVideoProcess(PKSPIN pin);

#endif
