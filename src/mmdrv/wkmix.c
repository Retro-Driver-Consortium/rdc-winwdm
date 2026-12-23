/* The mixer core of design record 0181, sections 4.3 and 4.4.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "wkmix.h"

/* The SDK reads a wave volume logarithmically and a mixer fader as linear
 * in its value; one taper serves both: the value is linear in decibels,
 * 0xFFFF 0 dB and a value of 1 about -60 dB (record 0181, section 4.3).
 * The host test recomputes every point in floating point. */
const WK_MIX_U32 WkMixTaperTable[257] = {
    66UL, 67UL, 69UL, 71UL, 73UL, 75UL, 77UL, 79UL,
    81UL, 84UL, 86UL, 88UL, 91UL, 93UL, 96UL, 98UL,
    101UL, 104UL, 107UL, 109UL, 112UL, 115UL, 119UL, 122UL,
    125UL, 129UL, 132UL, 136UL, 140UL, 143UL, 147UL, 151UL,
    155UL, 160UL, 164UL, 169UL, 173UL, 178UL, 183UL, 188UL,
    193UL, 198UL, 204UL, 209UL, 215UL, 221UL, 227UL, 233UL,
    239UL, 246UL, 253UL, 259UL, 267UL, 274UL, 281UL, 289UL,
    297UL, 305UL, 313UL, 322UL, 331UL, 340UL, 349UL, 359UL,
    369UL, 379UL, 389UL, 400UL, 411UL, 422UL, 433UL, 445UL,
    457UL, 470UL, 483UL, 496UL, 509UL, 523UL, 538UL, 552UL,
    568UL, 583UL, 599UL, 615UL, 632UL, 649UL, 667UL, 686UL,
    704UL, 724UL, 743UL, 764UL, 785UL, 806UL, 828UL, 851UL,
    874UL, 898UL, 922UL, 948UL, 974UL, 1000UL, 1028UL, 1056UL,
    1085UL, 1114UL, 1145UL, 1176UL, 1208UL, 1241UL, 1275UL, 1310UL,
    1346UL, 1383UL, 1420UL, 1459UL, 1499UL, 1540UL, 1582UL, 1626UL,
    1670UL, 1716UL, 1763UL, 1811UL, 1860UL, 1911UL, 1964UL, 2017UL,
    2072UL, 2129UL, 2187UL, 2247UL, 2309UL, 2372UL, 2437UL, 2503UL,
    2572UL, 2642UL, 2714UL, 2789UL, 2865UL, 2943UL, 3024UL, 3106UL,
    3191UL, 3279UL, 3368UL, 3460UL, 3555UL, 3652UL, 3752UL, 3855UL,
    3960UL, 4069UL, 4180UL, 4294UL, 4412UL, 4532UL, 4656UL, 4784UL,
    4915UL, 5049UL, 5187UL, 5329UL, 5475UL, 5624UL, 5778UL, 5936UL,
    6099UL, 6265UL, 6437UL, 6613UL, 6794UL, 6979UL, 7170UL, 7366UL,
    7568UL, 7775UL, 7988UL, 8206UL, 8431UL, 8661UL, 8898UL, 9141UL,
    9391UL, 9648UL, 9912UL, 10183UL, 10462UL, 10748UL, 11042UL, 11344UL,
    11654UL, 11973UL, 12300UL, 12637UL, 12982UL, 13337UL, 13702UL, 14077UL,
    14462UL, 14858UL, 15264UL, 15681UL, 16110UL, 16551UL, 17004UL, 17469UL,
    17947UL, 18437UL, 18942UL, 19460UL, 19992UL, 20539UL, 21100UL, 21678UL,
    22270UL, 22880UL, 23505UL, 24148UL, 24809UL, 25487UL, 26184UL, 26901UL,
    27636UL, 28392UL, 29169UL, 29967UL, 30786UL, 31628UL, 32493UL, 33382UL,
    34295UL, 35233UL, 36197UL, 37187UL, 38204UL, 39249UL, 40322UL, 41425UL,
    42558UL, 43722UL, 44918UL, 46146UL, 47408UL, 48705UL, 50037UL, 51406UL,
    52812UL, 54256UL, 55740UL, 57265UL, 58831UL, 60440UL, 62093UL, 63791UL,
    65536UL
};

WK_MIX_U32 WkMixTaper(unsigned short level)
{
    WK_MIX_U32 i, f, low;
    if (level == 0) return 0;
    if (level == 0xffffU) return WK_MIX_UNITY;
    i = (WK_MIX_U32)level >> 8;
    f = (WK_MIX_U32)level & 0xffUL;
    low = WkMixTaperTable[i];
    /* The table rises, so the step is positive; at most 1,745 x 255. */
    return low + (((WkMixTaperTable[i + 1] - low) * f + 128UL) >> 8);
}

WK_MIX_U32 WkMixMul(WK_MIX_U32 a, WK_MIX_U32 b)
{
    if (a == WK_MIX_UNITY) return b;
    if (b == WK_MIX_UNITY) return a;
    /* Both below 65536: the product and its rounding fit in 32 bits. */
    return (a * b + 32768UL) >> 16;
}

static WK_MIX_U32 channelGain(WK_MIX_U32 master, WK_MIX_U32 wave, WK_MIX_U32 stream)
{
    return WkMixMul(WkMixMul(WkMixTaper((unsigned short)master), WkMixTaper((unsigned short)wave)),
                    WkMixTaper((unsigned short)stream));
}

void WkMixGain(WK_MIX_U32 master, WK_MIX_U32 wave, WK_MIX_U32 stream, WK_MIX_U32 mutes,
               WK_MIX_GAIN WK_FAR *gain)
{
    if (mutes) {
        gain->Left = gain->Right = 0;
        return;
    }
    gain->Left = channelGain(master & 0xffffUL, wave & 0xffffUL, stream & 0xffffUL);
    gain->Right = channelGain(master >> 16, wave >> 16, stream >> 16);
}

/* floor((s * g + 32768) / 65536) for g below unity: |s * g| < 2^31, and
 * the floor of a negative sum is taken on its magnitude, so nothing rests
 * on how the compiler shifts a negative number. */
static WK_MIX_S32 scale(WK_MIX_S32 s, WK_MIX_U32 g)
{
    WK_MIX_S32 t;
    if (g >= WK_MIX_UNITY) return s;
    t = s * (WK_MIX_S32)g + 32768L;
    if (t >= 0) return (WK_MIX_S32)((WK_MIX_U32)t >> 16);
    return -(WK_MIX_S32)(((WK_MIX_U32)-t + 65535UL) >> 16);
}

/* Samples are read and written a byte at a time, little-endian, so the
 * core makes no assumption of the buffer's alignment or type. */
static WK_MIX_S32 get16(const unsigned char WK_FAR *p)
{
    WK_MIX_S32 v = (WK_MIX_S32)((WK_MIX_U32)p[0] | ((WK_MIX_U32)p[1] << 8));
    return v >= 32768L ? v - 65536L : v;
}

static void put16(unsigned char WK_FAR *p, WK_MIX_S32 v)
{
    WK_MIX_U32 u = (WK_MIX_U32)v;
    p[0] = (unsigned char)(u & 0xffUL);
    p[1] = (unsigned char)((u >> 8) & 0xffUL);
}

/* An 8-bit sample as wavepcm.c's readFrame widens it and its writeFrame
 * narrows it ((v >> 8) + 128), the shift taken on the offset value. */
static WK_MIX_S32 get8(const unsigned char WK_FAR *p)
{
    return ((WK_MIX_S32)*p - 128L) * 256L;
}

static unsigned char put8(WK_MIX_S32 v)
{
    return (unsigned char)(((WK_MIX_U32)(v + 32768L) >> 8) & 0xffUL);
}

static WK_MIX_U32 frameBytes(unsigned short bits, unsigned short channels)
{
    if ((bits != 8 && bits != 16) || (channels != 1 && channels != 2)) return 0;
    return (WK_MIX_U32)(bits / 8U) * (WK_MIX_U32)channels;
}

void WkMixScale(unsigned char WK_FAR *data, WK_MIX_U32 bytes, unsigned short bits,
                unsigned short channels, const WK_MIX_GAIN WK_FAR *gain)
{
    WK_MIX_U32 frame = frameBytes(bits, channels), frames, g[2];
    if (!frame) return;
    g[0] = gain->Left;
    /* A device without separate left and right volume takes the left. */
    g[1] = channels == 2 ? gain->Right : g[0];
    if (g[0] >= WK_MIX_UNITY && g[1] >= WK_MIX_UNITY) return;
    for (frames = bytes / frame; frames; --frames) {
        WK_MIX_U32 c;
        for (c = 0; c < (WK_MIX_U32)channels; ++c) {
            if (bits == 16) {
                put16(data, scale(get16(data), g[c]));
                data += 2;
            } else {
                *data = put8(scale(get8(data), g[c]));
                ++data;
            }
        }
    }
}

void WkMixAdd(WK_MIX_S32 WK_FAR *acc, const short WK_FAR *frames, WK_MIX_U32 count,
              const WK_MIX_GAIN WK_FAR *gain)
{
    WK_MIX_U32 l = gain->Left, r = gain->Right;
    if (!l && !r) return;
    for (; count; --count) {
        acc[0] += scale((WK_MIX_S32)frames[0], l);
        acc[1] += scale((WK_MIX_S32)frames[1], r);
        acc += 2;
        frames += 2;
    }
}

static WK_MIX_S32 saturate(WK_MIX_S32 v)
{
    if (v > 32767L) return 32767L;
    if (v < -32768L) return -32768L;
    return v;
}

WK_MIX_U32 WkMixOut(unsigned char WK_FAR *out, const WK_MIX_S32 WK_FAR *acc, WK_MIX_U32 count,
                    unsigned short bits, unsigned short channels)
{
    WK_MIX_U32 frame = frameBytes(bits, channels), n;
    if (!frame) return 0;
    for (n = count; n; --n) {
        WK_MIX_S32 l = saturate(acc[0]), r = saturate(acc[1]);
        acc += 2;
        if (channels == 1) {
            /* As wavepcm.c's writeFrame folds a stereo frame. */
            l = (l + r) / 2L;
            if (bits == 16) put16(out, l);
            else *out = put8(l);
        } else if (bits == 16) {
            put16(out, l);
            put16(out + 2, r);
        } else {
            out[0] = put8(l);
            out[1] = put8(r);
        }
        out += frame;
    }
    return count * frame;
}
