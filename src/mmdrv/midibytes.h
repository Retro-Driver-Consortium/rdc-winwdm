/* MIDI 1.0 wire messages used by the Win16 driver (design record 0049).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_MIDIBYTES_H
#define WK_MIDIBYTES_H

#include "wavepcm.h"

typedef struct {
    WK_PCM_U32 Message, Time;
    unsigned char Running, Have, Need, SysEx, Discard;
} WK_MIDI_BYTES;

enum { WK_MIDI_NONE, WK_MIDI_SHORT, WK_MIDI_ERROR };

static unsigned WkMidiLength(unsigned byte)
{
    if (byte < 0x80) return 0;
    if (byte < 0xf0) return byte >= 0xc0 && byte < 0xe0 ? 2 : 3;
    switch (byte) {
    case 0xf1: case 0xf3: return 2;
    case 0xf2: return 3;
    case 0xf6: case 0xf7: case 0xf8: case 0xfa: case 0xfb:
    case 0xfc: case 0xfe: case 0xff: return 1;
    default: return 0;
    }
}

/* SysEx framing and realtime are handled by the caller. */
static unsigned WkMidiByte(WK_MIDI_BYTES *m, unsigned byte, WK_PCM_U32 time)
{
    if (byte & 0x80) {
        m->Running = byte < 0xf0 ? (unsigned char)byte : 0;
        m->Need = (unsigned char)WkMidiLength(byte);
        m->Have = 1;
        m->Message = byte;
        m->Time = time;
        if (!m->Need) { m->Have = 0; return WK_MIDI_ERROR; }
    } else {
        if (!m->Have) {
            m->Message = m->Running;
            m->Time = time;
            if (!m->Running) {
                m->Message = byte;
                return WK_MIDI_ERROR;
            }
            m->Have = 1;
            m->Need = (unsigned char)WkMidiLength(m->Running);
        }
        m->Message |= (WK_PCM_U32)byte << (8 * m->Have++);
    }
    if (m->Have < m->Need) return WK_MIDI_NONE;
    m->Have = 0;
    return WK_MIDI_SHORT;
}

#endif
