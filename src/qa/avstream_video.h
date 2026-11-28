/* Counted synthetic AVStream video test source.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_VIDEO_H
#define AVSTREAM_VIDEO_H

#define AVS_VIDEO_BYTES 12
typedef struct {
    ULONG Calls, Frames;
    BOOLEAN Active, Reentered, AtDispatch;
} AVS_VIDEO;
NTSTATUS NTAPI WkAvsVideoProcess(PKSPIN pin);

#endif
