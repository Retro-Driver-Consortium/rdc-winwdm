/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef WK_WAVEPCM_H
#define WK_WAVEPCM_H

#if defined(_WIN32) || defined(__WINDOWS__)
typedef unsigned long WK_PCM_U32;
typedef long WK_PCM_S32;
#else
#include <stdint.h>
typedef uint32_t WK_PCM_U32;
typedef int32_t WK_PCM_S32;
#endif

#pragma pack(push, 1)
typedef struct { unsigned short wFormatTag, nChannels; WK_PCM_U32 nSamplesPerSec, nAvgBytesPerSec; unsigned short nBlockAlign, wBitsPerSample, cbSize; } WAVEFMT;
#pragma pack(pop)
/* Linear-interpolation sample-rate converter over 16-bit stereo frames. */
typedef struct {
    WK_PCM_U32 Step;                        /* source frames per output frame, 16.16 */
    WK_PCM_U32 Phase;                       /* position between A and B, 16.16; >= 65536: advance */
    WK_PCM_S32 A[2], B[2];
    int Have;                          /* source frames read so far (0, 1, 2+) */
} RESAMPLER;

void WkPcmReset(RESAMPLER *r, WK_PCM_U32 from, WK_PCM_U32 to);
WK_PCM_U32 WkPcmConvert(RESAMPLER *r, const unsigned char *src, WK_PCM_U32 *srcBytes,
                           const WAVEFMT *sf, unsigned char *dst, WK_PCM_U32 dstBytes,
                           const WAVEFMT *df, WK_PCM_U32 volume);

#endif
