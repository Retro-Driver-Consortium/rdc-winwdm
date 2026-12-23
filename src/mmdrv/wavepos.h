/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WAVEPOS_H
#define WK_WAVEPOS_H

#include "wavepcm.h"

typedef struct { WK_PCM_U32 Low, High; } WK_WAVE_POSITION;

static void WkWaveAdd(WK_WAVE_POSITION *pos, WK_PCM_U32 bytes)
{
    WK_PCM_U32 before = pos->Low;
    pos->Low += bytes;
    if (pos->Low < before) ++pos->High;
}

static void WkWaveSubtract(WK_WAVE_POSITION *pos, const WK_WAVE_POSITION *less)
{
    pos->High -= less->High + (pos->Low < less->Low);
    pos->Low -= less->Low;
}

/* Long division one bit at a time. Return the low quotient limb and the
 * remainder. The divisor is at most the maximum PCM byte rate. */
static WK_PCM_U32 WkWaveDivide(const WK_WAVE_POSITION *pos, WK_PCM_U32 divisor, WK_PCM_U32 *rest)
{
    unsigned bit;
    WK_PCM_U32 rem = pos->High % divisor, quotient = 0;
    for (bit = 32; bit; --bit) {
        rem = (rem << 1) | ((pos->Low >> (bit - 1)) & 1);
        quotient <<= 1;
        if (rem >= divisor) {
            rem -= divisor;
            quotient |= 1;
        }
    }
    *rest = rem;
    return quotient;
}

static WK_PCM_U32 WkWaveMs(const WK_WAVE_POSITION *pos, WK_PCM_U32 byteRate)
{
    WK_PCM_U32 remainder, seconds = WkWaveDivide(pos, byteRate, &remainder);
    return seconds * 1000 + remainder * 1000 / byteRate;
}

#endif
