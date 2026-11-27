/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>
#include "wavepcm.h"

static int readFrame(const unsigned char *p, const WAVEFMT *f, WK_PCM_S32 out[2])
{
    if (f->wBitsPerSample == 16) {
        out[0] = ((const short *)p)[0];
        out[1] = f->nChannels == 2 ? ((const short *)p)[1] : out[0];
    } else {
        out[0] = ((WK_PCM_S32)p[0] - 128) * 256;
        out[1] = f->nChannels == 2 ? ((WK_PCM_S32)p[1] - 128) * 256 : out[0];
    }
    return f->nBlockAlign;
}

static void writeFrame(unsigned char *p, const WAVEFMT *f, const WK_PCM_S32 in[2])
{
    if (f->wBitsPerSample == 16) {
        if (f->nChannels == 2) { ((short *)p)[0] = (short)in[0]; ((short *)p)[1] = (short)in[1]; }
        else ((short *)p)[0] = (short)((in[0] + in[1]) / 2);
    } else {
        if (f->nChannels == 2) { p[0] = (unsigned char)((in[0] >> 8) + 128); p[1] = (unsigned char)((in[1] >> 8) + 128); }
        else p[0] = (unsigned char)((((in[0] + in[1]) / 2) >> 8) + 128);
    }
}

void WkPcmReset(RESAMPLER *r, WK_PCM_U32 from, WK_PCM_U32 to)
{
    WK_PCM_U32 remainder = from % to, fraction = 0;
    unsigned int bit;
    memset(r, 0, sizeof(*r));
    /* Compare before doubling so even a large divisor needs no wide helper. */
    for (bit = 0; bit < 16; ++bit) {
        fraction <<= 1;
        if (remainder >= to - remainder) {
            remainder -= to - remainder;
            fraction |= 1;
        } else {
            remainder += remainder;
        }
    }
    r->Step = ((from / to) << 16) | fraction;
}

/* Converts from *srcBytes of source PCM into at most dstBytes of target
 * PCM. Returns the target bytes written; *srcBytes returns the source
 * bytes consumed. The volume (left in the low word) scales the output. */
WK_PCM_U32 WkPcmConvert(RESAMPLER *r, const unsigned char *src, WK_PCM_U32 *srcBytes,
                           const WAVEFMT *sf, unsigned char *dst, WK_PCM_U32 dstBytes,
                           const WAVEFMT *df, WK_PCM_U32 volume)
{
    WK_PCM_U32 used = 0, made = 0, have = *srcBytes;
    WK_PCM_U32 lv = volume & 0xffffUL, rv = (volume >> 16) & 0xffffUL;
    for (;;) {
        WK_PCM_S32 o[2];
        /* Advance the source until the output position lies between A and B. */
        while (r->Have < 2 || r->Phase >= 65536) {
            WK_PCM_S32 f[2];
            if (used + sf->nBlockAlign > have) goto out;
            used += readFrame(src + used, sf, f);
            if (r->Have == 0) { r->A[0] = f[0]; r->A[1] = f[1]; r->Have = 1; }
            else if (r->Have == 1) { r->B[0] = f[0]; r->B[1] = f[1]; r->Have = 2; }
            else {
                r->A[0] = r->B[0]; r->A[1] = r->B[1];
                r->B[0] = f[0]; r->B[1] = f[1];
                r->Phase -= 65536;
            }
        }
        if (made + df->nBlockAlign > dstBytes) break;
        /* |B - A| < 65536 and Phase / 2 < 32768: the products fit in 32 bits. */
        o[0] = r->A[0] + (((r->B[0] - r->A[0]) * (WK_PCM_S32)(r->Phase >> 1)) >> 15);
        o[1] = r->A[1] + (((r->B[1] - r->A[1]) * (WK_PCM_S32)(r->Phase >> 1)) >> 15);
        if (lv != 0xffff) o[0] = (WK_PCM_S32)(o[0] * (WK_PCM_S32)(lv >> 1) >> 15);
        if (rv != 0xffff) o[1] = (WK_PCM_S32)(o[1] * (WK_PCM_S32)(rv >> 1) >> 15);
        writeFrame(dst + made, df, o);
        made += df->nBlockAlign;
        r->Phase += r->Step;
    }
out:
    *srcBytes = used;
    return made;
}

/* ------------------------------------------------------------ render */

/* Fills one request from the queued headers. Caller holds the lock. */
