/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_AUDIO_PM_H
#define WK_VXD_AUDIO_PM_H

#include "wk_audio.h"

/* Intel segment descriptors, VMM _GetDescriptor, record 0049 section 3. */
static int WkAudioClientRange(WK_AUDIO_U32 low, WK_AUDIO_U32 high, WK_AUDIO_U32 base,
                              unsigned offset, unsigned bytes, int write)
{
    WK_AUDIO_U32 limit = (low & 0xffffUL) | (high & 0x000f0000UL);
    WK_AUDIO_U32 descriptorBase = (low >> 16) | ((high & 0xffUL) << 16) | (high & 0xff000000UL);
    /* P, DPL=3 and S are required. Code and expand-down segments are excluded. */
    if ((high & 0x00fc00UL) != 0x00f000UL || (write && !(high & 0x0200UL)))
        return 0;
    if (high & 0x00800000UL) limit = (limit << 12) | 0xfff;
    return bytes && offset <= 0xffffUL && bytes - 1 <= 0xffffUL - offset &&
           offset <= limit && bytes - 1 <= limit - offset && base == descriptorBase &&
           base != 0xffffffffUL && base <= 0xffffffffUL - offset - (bytes - 1);
}

static int WkAudioRequestSizeValid(const WK_AUDIO_HEADER *h)
{
    return h->Version == WK_AUDIO_VERSION &&
           h->Size >= sizeof(WK_AUDIO_REQUEST) &&
           h->Size <= sizeof(WK_AUDIO_REQUEST) + WK_AUDIO_MAX_DATA;
}

static int WkAudioRequestExtent(const WK_AUDIO_REQUEST *r)
{
    if (!r->Length) return r->Offset == 0;
    return r->Offset >= sizeof(*r) && r->Offset <= r->Header.Size &&
           r->Length <= r->Header.Size - r->Offset;
}

/* KSMUSICFORMAT (Windows 2000 DDK ksmedia.h) plus DWORD padding. */
static unsigned WkAudioMidiEvent(const unsigned char *p, unsigned bytes,
                                  WK_AUDIO_U32 *delta, WK_AUDIO_U32 *length)
{
    unsigned padded;
    if (bytes < 8 || bytes > WK_AUDIO_MAX_DATA) return 0;
    *delta = p[0] | ((WK_AUDIO_U32)p[1] << 8) | ((WK_AUDIO_U32)p[2] << 16) | ((WK_AUDIO_U32)p[3] << 24);
    *length = p[4] | ((WK_AUDIO_U32)p[5] << 8) | ((WK_AUDIO_U32)p[6] << 16) | ((WK_AUDIO_U32)p[7] << 24);
    if (!*length || *length > bytes - 8) return 0;
    padded = ((unsigned)*length + 11) & ~3U;
    return padded <= bytes ? padded : 0;
}

#endif
