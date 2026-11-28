/* Original synthetic AVStream video minidriver processing callback.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "../kernel/nt_legacy.h"
#include <ks.h>
#include "../kernel/ks_avstream.h"
#include "avstream_video.h"

NTSTATUS NTAPI WkAvsVideoProcess(PKSPIN pin)
{
    AVS_VIDEO *video = pin->Context;
    PKSSTREAM_POINTER stream;
    ULONG i;
    if (video->Active) {
        video->Reentered = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    video->Active = TRUE;
    ++video->Calls;
    video->AtDispatch = KeGetCurrentIrql() == DISPATCH_LEVEL;
    stream = KsPinGetLeadingEdgeStreamPointer(pin, KSSTREAM_POINTER_STATE_LOCKED);
    if (stream && stream->OffsetOut.Remaining >= AVS_VIDEO_BYTES) {
        /* A 2-by-2, 24-bit sample with a frame number in each pixel. */
        ++video->Frames;
        for (i = 0; i < AVS_VIDEO_BYTES; ++i)
            stream->OffsetOut.Data[i] = (UCHAR)(video->Frames + i);
        stream->StreamHeader->PresentationTime.Time = video->Frames * 333333UL;
        stream->StreamHeader->PresentationTime.Numerator = 1;
        stream->StreamHeader->PresentationTime.Denominator = 1;
        stream->StreamHeader->Duration = 333333;
        stream->StreamHeader->OptionsFlags |= KSSTREAM_HEADER_OPTIONSF_TIMEVALID |
            KSSTREAM_HEADER_OPTIONSF_DURATIONVALID | KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM;
        KsPinAttemptProcessing(pin, FALSE);
        KsStreamPointerAdvanceOffsetsAndUnlock(stream, 0, AVS_VIDEO_BYTES, TRUE);
    } else if (stream) {
        KsStreamPointerSetStatusCode(stream, STATUS_BUFFER_TOO_SMALL);
        KsStreamPointerUnlock(stream, TRUE);
    }
    video->Active = FALSE;
    return STATUS_SUCCESS;
}
