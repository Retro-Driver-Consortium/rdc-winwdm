/* Host seams of the Win16 multimedia path (record 0049).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../kernel/vxd_audio_pm.h"
#include "../mmdrv/midibytes.h"
#include "../mmdrv/wavepos.h"

static void pm(void)
{
    WK_AUDIO_REQUEST r;
    memset(&r, 0, sizeof(r));
    assert(!WkAudioRequestSizeValid(&r.Header));
    r.Header.Version = WK_AUDIO_VERSION;
    r.Header.Size = sizeof(r);
    assert(WkAudioRequestSizeValid(&r.Header) && WkAudioRequestExtent(&r));
    --r.Header.Size;
    assert(!WkAudioRequestSizeValid(&r.Header));
    r.Header.Size = sizeof(r) + 24;
    r.Offset = sizeof(r);
    r.Length = 24;
    assert(WkAudioRequestSizeValid(&r.Header) && WkAudioRequestExtent(&r));
    ++r.Length;
    assert(!WkAudioRequestExtent(&r));
    r.Offset = 0xffffffffu;
    r.Length = 4;
    assert(!WkAudioRequestExtent(&r));
    r.Offset = sizeof(r) - 1;
    assert(!WkAudioRequestExtent(&r));
    ++r.Header.Version;
    assert(!WkAudioRequestSizeValid(&r.Header));

    /* Descriptor for a 64K ring-3 data segment at 00800000h. */
    assert(WkAudioClientRange(0xffff, 0xf280, 0x00800000, 0xfffc, 4, 1));
    assert(!WkAudioClientRange(0xffff, 0xf280, 0x00800000, 0xfffc, 5, 1));
    assert(!WkAudioClientRange(0x00ff, 0xf280, 0x00800000, 0xfc, 5, 1));
    assert(WkAudioClientRange(0, 0x80f280, 0x00800000, 0xffc, 4, 1));
    assert(!WkAudioClientRange(0, 0x80f280, 0x00800000, 0xffc, 5, 1));
    assert(WkAudioClientRange(0xffff, 0xf080, 0x00800000, 0, 4, 0));
    assert(!WkAudioClientRange(0xffff, 0xf080, 0x00800000, 0, 4, 1));
    assert(!WkAudioClientRange(0xffff, 0xf680, 0x00800000, 0, 4, 0));
    assert(!WkAudioClientRange(0xffff, 0xfa80, 0x00800000, 0, 4, 0));
    assert(!WkAudioClientRange(0xffff, 0x7280, 0x00800000, 0, 4, 0));
    assert(!WkAudioClientRange(0xffff, 0x9280, 0x00800000, 0, 4, 0));
    assert(!WkAudioClientRange(0xffff, 0xf280, 0x00900000, 0, 4, 0));
    assert(!WkAudioClientRange(0xfffeffffu, 0xff00f2ffu, 0xfffffffeu, 0, 3, 1));
}

static void pcm(void)
{
    static const WK_PCM_U32 rates[] = { 1000, 8000, 11025, 22050, 44100, 48000, 96000, 192000 };
    static const WAVEFMT mono8 = { 1, 1, 22050, 22050, 1, 8, 0 };
    static const WAVEFMT stereo16 = { 1, 2, 44100, 176400, 4, 16, 0 };
    const unsigned char input[] = { 0, 255, 0, 255, 128 };
    unsigned char whole[48], split[48], back[8];
    RESAMPLER r;
    WK_PCM_U32 used, made, pos, i, j;
    for (i = 0; i < sizeof(rates) / sizeof(rates[0]); ++i)
        for (j = 0; j < sizeof(rates) / sizeof(rates[0]); ++j) {
            WkPcmReset(&r, rates[i], rates[j]);
            assert(r.Step == ((uint64_t)rates[i] << 16) / rates[j]);
        }
    WkPcmReset(&r, 0x7fffffffu, 0x80000001u);
    assert(r.Step == 65535);
    WkPcmReset(&r, 22050, 44100);
    used = sizeof(input);
    made = WkPcmConvert(&r, input, &used, &mono8, whole, sizeof(whole), &stereo16, 0xffffffffu);
    assert(used == sizeof(input) && made == 32);
    assert(whole[0] == 0 && whole[1] == 0x80 && whole[8] == 0 && whole[9] == 0x7f);
    WkPcmReset(&r, 22050, 44100);
    used = 2;
    pos = WkPcmConvert(&r, input, &used, &mono8, split, 4, &stereo16, 0xffffffffu);
    assert(used == 2 && pos == 4);
    used = sizeof(input) - 2;
    pos += WkPcmConvert(&r, input + 2, &used, &mono8, split + pos, sizeof(split) - pos, &stereo16, 0xffffffffu);
    assert(used == 3 && pos == made && !memcmp(whole, split, made));
    WkPcmReset(&r, 44100, 22050);
    used = made;
    pos = WkPcmConvert(&r, whole, &used, &stereo16, back, sizeof(back), &mono8, 0xffffffffu);
    assert(pos == 4 && !memcmp(input, back, pos));
}

static void position(void)
{
    WK_WAVE_POSITION p = { 0xfffffffeu, 4 };
    WK_PCM_U32 rest;
    uint64_t reference;
    WkWaveAdd(&p, 14);
    assert(p.High == 5 && p.Low == 12);
    reference = ((uint64_t)p.High << 32) | p.Low;
    assert(WkWaveDivide(&p, 4, &rest) == (uint32_t)(reference / 4) && !rest);
    assert(WkWaveMs(&p, 176400) == (uint32_t)(reference * 1000 / 176400));
    p.Low = p.High = 0xffffffffu;
    WkWaveAdd(&p, 1);
    assert(!p.Low && !p.High);
    p.High = 5;
    p.Low = 2;
    {
        WK_WAVE_POSITION less = { 5, 1 };
        WkWaveSubtract(&p, &less);
        assert(p.High == 3 && p.Low == 0xfffffffdu);
    }
}

static void midi(void)
{
    WK_MIDI_BYTES state = {0};
    const unsigned char packet[] = {
        0xfe, 0xff, 0xff, 0xff, 3, 0, 0, 0, 0x90, 60, 127, 0,
        5, 0, 0, 0, 1, 0, 0, 0, 0xf8, 0, 0, 0
    };
    WK_AUDIO_U32 delta, bytes, first;
    assert(WkAudioMidiEvent(packet, sizeof(packet), &delta, &bytes) == 12 && bytes == 3);
    first = delta;
    assert(!WkAudioMidiEvent(packet, 11, &delta, &bytes));
    assert(!WkAudioMidiEvent(packet, 7, &delta, &bytes));
    assert(WkAudioMidiEvent(packet + 12, 12, &delta, &bytes) == 12 && bytes == 1);
    assert(first + delta == 3);
    assert(WkMidiLength(0xc0) == 2 && WkMidiLength(0xf2) == 3 && WkMidiLength(0xf8) == 1);
    assert(!WkMidiLength(0xf0) && !WkMidiLength(0xf9));
    assert(WkMidiByte(&state, 0x90, 17) == WK_MIDI_NONE);
    assert(WkMidiByte(&state, 60, 18) == WK_MIDI_NONE);
    assert(WkMidiByte(&state, 127, 37) == WK_MIDI_SHORT);
    assert(state.Time == 17 && state.Message == 0x7f3c90);
    assert(WkMidiByte(&state, 62, 41) == WK_MIDI_NONE);
    assert(WkMidiByte(&state, 0, 53) == WK_MIDI_SHORT);
    assert(state.Time == 41 && state.Message == 0x003e90);
    assert(WkMidiByte(&state, 0xf4, 71) == WK_MIDI_ERROR);
    assert(WkMidiByte(&state, 5, 72) == WK_MIDI_ERROR);
}

void WkWinmm95Win16Test(void);

int main(void)
{
    pm();
    pcm();
    position();
    midi();
    WkWinmm95Win16Test();
    puts("winmm95_test: PM extents, PCM, MIDI and Win16 dispatch passed");
    return 0;
}
