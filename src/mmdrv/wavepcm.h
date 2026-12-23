/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef WK_WAVEPCM_H
#define WK_WAVEPCM_H

/* WK_PCM_LONG_TYPES gives the Win16 build's types to a host test. */
#if defined(_WIN32) || defined(__WINDOWS__) || defined(WK_PCM_LONG_TYPES)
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
/* The sample rate conversion quality (record 0181, section 4.7). */
#define WK_PCM_GOOD 0                  /* linear interpolation */
#define WK_PCM_BETTER 1                /* a filter of 8 taps */
#define WK_PCM_BEST 2                  /* a filter of 16 taps */

#define WK_PCM_HISTORY 32              /* frames a filter can reach: a power of two */

/* Sample-rate converter over 16-bit stereo frames (design record 0181,
 * section 4.5). */
typedef struct {
    WK_PCM_U32 Step;                   /* source frames per output frame, 16.16, truncated */
    WK_PCM_U32 Phase;                  /* position past A, 16.16; >= 65536: advance */
    WK_PCM_U32 To, Rem, Acc;           /* Step's remainder, from * 65536 mod to, carried in 1/to units */
    WK_PCM_U32 Read;                   /* source frames read since the reset, modulo 2^32 */
    WK_PCM_S32 A[2], B[2];             /* Good: the frames the position lies between */
    unsigned short Have;               /* source frames read from the one the position lies in (Good: at most 2) */
    unsigned short Direct;             /* equal rates: each frame written as it is read */
    unsigned short Drain;              /* WkPcmDrain began: no input until the next reset */
    unsigned short Quality;            /* WK_PCM_* */
    unsigned short Side;               /* a filter: source frames it reads past the position */
    WK_PCM_U32 Scale;                  /* a filter: its distance for one source frame, 16.16 (1, or to / from down to 1/2) */
    short Past[WK_PCM_HISTORY][2];     /* a filter: source frame n at n modulo WK_PCM_HISTORY */
} RESAMPLER;

void WkPcmReset(RESAMPLER *r, WK_PCM_U32 from, WK_PCM_U32 to);
void WkPcmResetQuality(RESAMPLER *r, WK_PCM_U32 from, WK_PCM_U32 to, unsigned short quality);
WK_PCM_U32 WkPcmConvert(RESAMPLER *r, const unsigned char *src, WK_PCM_U32 *srcBytes,
                           const WAVEFMT *sf, unsigned char *dst, WK_PCM_U32 dstBytes,
                           const WAVEFMT *df, WK_PCM_U32 volume);
WK_PCM_U32 WkPcmDrain(RESAMPLER *r, unsigned char *dst, WK_PCM_U32 dstBytes,
                         const WAVEFMT *df, WK_PCM_U32 volume);
WK_PCM_U32 WkPcmHeld(const RESAMPLER *r);
WK_PCM_U32 WkPcmDone(const RESAMPLER *r);

#endif
