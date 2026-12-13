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

/* Four pixels make one RGB24 DIB row. */
const CAPTURE_FORMAT WkAvsVideoFormat = {
    {sizeof(CAPTURE_FORMAT), 0, AVS_VIDEO_BYTES, 0,
     {AVS_VIDEO_GUID}, {AVS_RGB24_GUID}, {AVS_VIDEOINFO_GUID}},
    {0}, {0}, 0, 0, AVS_VIDEO_INTERVAL, 40, 4, 1, 1, 24, 0, AVS_VIDEO_BYTES, 0, 0, 0, 0
};

NTSTATUS NTAPI WkAvsVideoProcess(PKSPIN pin)
{
    AVS_VIDEO *video = pin->Context;
    PKSSTREAM_POINTER stream;
    ULONG i, offset, chunk;
    if (video->Active) {
        video->Reentered = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    video->Active = TRUE;
    ++video->Calls;
#ifndef WK_KS_K3
    /* The rebind probe never streams, and hal.dll!KeGetCurrentIrql is
     * not a name the 98 family's private group serves behind the stub. */
    video->AtDispatch = KeGetCurrentIrql() == DISPATCH_LEVEL;
#endif
    stream = KsPinGetLeadingEdgeStreamPointer(pin, KSSTREAM_POINTER_STATE_LOCKED);
    if (stream && stream->StreamHeader->FrameExtent >= AVS_VIDEO_BYTES &&
        stream->StreamHeader->DataUsed < AVS_VIDEO_BYTES &&
        stream->OffsetOut.Remaining >= AVS_VIDEO_BYTES - stream->StreamHeader->DataUsed) {
        offset = stream->StreamHeader->DataUsed;
        chunk = AVS_VIDEO_BYTES - offset;
        if (video->ChunkBytes && chunk > video->ChunkBytes) chunk = video->ChunkBytes;
        for (i = 0; i < chunk; ++i)
            stream->OffsetOut.Data[i] = AVS_VIDEO_BYTE(video->Frames + 1, offset + i);
        if (offset + chunk == AVS_VIDEO_BYTES) {
            ++video->Frames;
            stream->StreamHeader->PresentationTime.Time = (LONGLONG)video->Frames * AVS_VIDEO_INTERVAL;
            stream->StreamHeader->PresentationTime.Numerator = 1;
            stream->StreamHeader->PresentationTime.Denominator = 1;
            stream->StreamHeader->Duration = AVS_VIDEO_INTERVAL;
            stream->StreamHeader->OptionsFlags |= KSSTREAM_HEADER_OPTIONSF_TIMEVALID |
                KSSTREAM_HEADER_OPTIONSF_DURATIONVALID | KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM;
            KsPinAttemptProcessing(pin, FALSE);
        }
        KsStreamPointerAdvanceOffsetsAndUnlock(stream, 0, chunk,
                                              (BOOLEAN)(offset + chunk == AVS_VIDEO_BYTES));
    } else if (stream) {
        KsStreamPointerSetStatusCode(stream, STATUS_BUFFER_TOO_SMALL);
        KsStreamPointerUnlock(stream, TRUE);
    }
    video->Active = FALSE;
    return STATUS_SUCCESS;
}
