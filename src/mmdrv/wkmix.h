/* The mixer core of design record 0181, section 4.4: the gain taper, the
 * gain of a stream from its levels, and the scaling, summing and output of
 * PCM packets. Built into WDMWAV16.DRV (16-bit, far data), WDMWAVE.DLL and
 * WDMHOST.SYS: integers of 16 and 32 bits only, no allocation, no state,
 * no floating point and no call out, so it may run at DISPATCH_LEVEL.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef WK_WKMIX_H
#define WK_WKMIX_H

/* Widths spelled out: the Win16 build has a 16-bit int, so no value of
 * the core is held in an int. WK_MIX_LONG_TYPES gives the host test the
 * Win16 build's types (with a 32-bit long) and no system header. */
#if defined(_WIN32) || defined(__WINDOWS__) || defined(WK_MIX_LONG_TYPES)
typedef unsigned long WK_MIX_U32;
typedef long WK_MIX_S32;
#else
#include <stdint.h>
typedef uint32_t WK_MIX_U32;
typedef int32_t WK_MIX_S32;
#endif

/* Far data in the 16-bit build, whatever its memory model. */
#if defined(__WATCOMC__) && !defined(__386__)
#define WK_FAR __far
#else
#define WK_FAR
#endif

/* A gain in Q16: 0 silence, 65536 unity, never more. */
#define WK_MIX_UNITY 65536UL

typedef struct {
    WK_MIX_U32 Left, Right;
} WK_MIX_GAIN;

/* The taper's 257 points, T[k] = round(65536 * 10^(-3 * (256 - k) / 256)):
 * 60 dB over the range of a level (record 0181, section 4.3). */
extern const WK_MIX_U32 WkMixTaperTable[257];

/* A 16-bit level to its Q16 gain: 0 gives 0, 0xFFFF exactly 65536. */
WK_MIX_U32 WkMixTaper(unsigned short level);

/* The product of two Q16 gains of at most 65536, rounded; unity exact. */
WK_MIX_U32 WkMixMul(WK_MIX_U32 a, WK_MIX_U32 b);

/* The gain of a stream from its master, wave and stream levels (the
 * DWORD of WODM_SETVOLUME: left in the low word, right in the high word).
 * mutes is the master and wave mute bits; any bit set gives silence. */
void WkMixGain(WK_MIX_U32 master, WK_MIX_U32 wave, WK_MIX_U32 stream, WK_MIX_U32 mutes,
               WK_MIX_GAIN WK_FAR *gain);

/* Scales a packet in place: 8 or 16 bits, 1 or 2 channels (mono takes the
 * left gain); a partial frame at the end is left as it is. Returns at
 * once when both gains are unity. */
void WkMixScale(unsigned char WK_FAR *data, WK_MIX_U32 bytes, unsigned short bits,
                unsigned short channels, const WK_MIX_GAIN WK_FAR *gain);

/* Adds count 16-bit stereo frames, scaled by gain, into acc (two longs a
 * frame). The caller bounds the clients so the sum cannot overflow. */
void WkMixAdd(WK_MIX_S32 WK_FAR *acc, const short WK_FAR *frames, WK_MIX_U32 count,
              const WK_MIX_GAIN WK_FAR *gain);

/* Saturates count frames of acc to -32768..32767 and writes them in the
 * transport's format: 16-bit stereo, 16-bit mono as (L + R) / 2, or 8 bits
 * as wavepcm.c writes them. Returns the bytes written; 0 for a format the
 * core does not write. */
WK_MIX_U32 WkMixOut(unsigned char WK_FAR *out, const WK_MIX_S32 WK_FAR *acc, WK_MIX_U32 count,
                    unsigned short bits, unsigned short channels);

#endif
