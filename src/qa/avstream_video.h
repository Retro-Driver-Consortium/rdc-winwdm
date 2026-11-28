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
NTSTATUS NTAPI WkAvsVideoProcess(PKSPIN pin);

#endif
