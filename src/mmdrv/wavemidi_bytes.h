/* NT WinMM MIDI byte and KS record handling (design record 0049).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WAVEMIDI_BYTES_H
#define WK_WAVEMIDI_BYTES_H

#include <string.h>

#define MIDI_EVENT_HEADER 8
#define MIDI_RANGE_HEADER 8
#define MIDI_RANGE_MIN 64

static unsigned long midiWord(const unsigned char *p)
{
    return (unsigned long)p[0] | (unsigned long)p[1] << 8 |
           (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

/* KS data ranges are eight-byte aligned. Validate the whole list, even
 * after a match, before using its signature to select a streaming pin. */
static int midiRanges(const unsigned char *p, unsigned long bytes, const void *signature)
{
    unsigned long count, size;
    int found = 0;
    if (bytes < MIDI_RANGE_HEADER || midiWord(p) != bytes) return 0;
    count = midiWord(p + 4);
    p += MIDI_RANGE_HEADER;
    bytes -= MIDI_RANGE_HEADER;
    while (count--) {
        if (bytes < MIDI_RANGE_MIN) return 0;
        size = midiWord(p);
        if (size < MIDI_RANGE_MIN || size > bytes || (size + 7) < size) return 0;
        size = (size + 7) & ~7UL;
        if (size > bytes) return 0;
        if (!memcmp(p + 16, signature, 48)) found = 1;
        p += size;
        bytes -= size;
    }
    return found && !bytes;
}

static unsigned long midiEventSize(const unsigned char *p, unsigned long bytes)
{
    unsigned long count, padded;
    if (bytes < MIDI_EVENT_HEADER) return 0;
    count = midiWord(p + 4);
    if (!count || count > bytes - MIDI_EVENT_HEADER || count + 3 < count) return 0;
    padded = (count + 3) & ~3UL;
    return padded <= bytes - MIDI_EVENT_HEADER ? padded + MIDI_EVENT_HEADER : 0;
}

static unsigned midiShortSize(unsigned status)
{
    if (status < 0x80) return 0;
    if (status < 0xf0) return (status & 0xe0) == 0xc0 ? 2 : 3;
    switch (status) {
    case 0xf1: case 0xf3: return 2;
    case 0xf2: return 3;
    case 0xf6: case 0xf7: case 0xf8: case 0xfa: case 0xfb:
    case 0xfc: case 0xfe: case 0xff: return 1;
    }
    return 0;
}

enum { MIDI_SHORT, MIDI_BAD, MIDI_SYSEX_BEGIN, MIDI_SYSEX_BYTE, MIDI_SYSEX_END, MIDI_SYSEX_ABORT };
typedef void (*MidiEmit)(void *, unsigned, unsigned long, unsigned long);

typedef struct {
    unsigned Running, Have, Need, SysEx;
    unsigned long Packed, Time;
} MidiParser;

static void midiByte(MidiParser *m, unsigned b, unsigned long time, MidiEmit emit, void *context)
{
    if (b >= 0xf8) {
        emit(context, midiShortSize(b) ? MIDI_SHORT : MIDI_BAD, b, time);
        return;
    }
    if (m->SysEx) {
        if (b < 0x80 || b == 0xf7) {
            if (b == 0xf7) m->SysEx = 0;
            emit(context, m->SysEx ? MIDI_SYSEX_BYTE : MIDI_SYSEX_END, b, time);
            return;
        }
        m->SysEx = 0;
        emit(context, MIDI_SYSEX_ABORT, 0, time);
    }
    if (b >= 0x80) {
        if (m->Have) emit(context, MIDI_BAD, m->Packed, m->Time);
        m->Have = 0;
        m->Running = b < 0xf0 ? b : 0;
        if (b == 0xf0) {
            m->SysEx = 1;
            emit(context, MIDI_SYSEX_BEGIN, b, time);
            return;
        }
        m->Need = midiShortSize(b);
        if (m->Need <= 1) {
            emit(context, m->Need && b != 0xf7 ? MIDI_SHORT : MIDI_BAD, b, time);
            return;
        }
        m->Packed = b;
        m->Time = time;
        m->Have = 1;
        return;
    }
    if (!m->Have) {
        if (!m->Running) {
            emit(context, MIDI_BAD, b, time);
            return;
        }
        m->Have = 1;
        m->Need = midiShortSize(m->Running);
        m->Packed = m->Running;
        m->Time = time;
    }
    m->Packed |= (unsigned long)b << (m->Have++ * 8);
    if (m->Have == m->Need) {
        m->Have = 0;
        emit(context, MIDI_SHORT, m->Packed, m->Time);
    }
}

typedef struct {
    unsigned char On[16][16];
    int Confirmed;
} MidiNotes;

static void midiTrack(void *context, unsigned kind, unsigned long packed, unsigned long time)
{
    MidiNotes *notes = context;
    unsigned status = (unsigned)packed & 0xff;
    unsigned note = (unsigned)(packed >> 8) & 0x7f;
    unsigned char *cell = &notes->On[status & 15][note / 8];
    unsigned char mask = (unsigned char)(1u << (note % 8));
    (void)time;
    if (kind != MIDI_SHORT) return;
    if ((status & 0xf0) == 0x90 && (packed >> 16)) *cell |= mask;
    else if (notes->Confirmed && ((status & 0xf0) == 0x80 || (status & 0xf0) == 0x90)) *cell &= (unsigned char)~mask;
}

#endif
