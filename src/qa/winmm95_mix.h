/* The software mixer, the volume messages and the mixer driver of
 * WDMWAV16.DRV (design record 0181, sections 5.2 to 5.4 and 7), over a model
 * of WINWDM.386's audio calls in which each pin takes a set number of
 * streams. Included by winmm95_win16.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define VXD_STREAMS 6
typedef struct {
    unsigned Id, Pin, Devnode, Rate, Channels, Bits, State, Count, First;
    BOOL Transport;
    struct { unsigned Packet, Bytes; BYTE Data[4096]; } Queue[8];
} VXD_STREAM;
static VXD_STREAM vxd[VXD_STREAMS];
static struct {
    unsigned Volume, Mixer, Quality;    /* the settings */
    unsigned Possible;                  /* streams a pin takes */
    unsigned MaxChannels, Bits, RefusedRate, OnlyRate;
    unsigned OddRate;                   /* the rate a transport is made at */
    unsigned Generation;                /* added to the pins' */
    /* Answers forced on a call, 0 for none; OpenAnswer on a transport's open. */
    unsigned OpenAnswer, FormatAnswer, QueueAnswer, PollAnswer, CloseAnswer, SaveAnswer;
    unsigned Opens, Closes, Cancels, Queued, Saves;
    const char *Name[3];                /* devnode 17's two pins and 18's one */
    WK_AUDIO_LEVEL Saved[3];
    BOOL Valid[3];
    int Budget;                         /* packets the polls may still retire, below 0 any */
    BYTE Heard[65536];                  /* what retired, in order */
    unsigned HeardBytes;
} model;
static unsigned vxdNext = 100;
static void (*duringOpen)(void);        /* run inside a transport's open */

static unsigned pinIndex(const WK_AUDIO_REQUEST *r) { return r->Devnode == 18 ? 2 : r->Pin.Pin == 3; }

static VXD_STREAM *vxdStream(DWORD id)
{
    unsigned i;
    for (i = 0; i < VXD_STREAMS && !(vxd[i].Id && vxd[i].Id == id); ++i) ;
    assert(i < VXD_STREAMS);
    return &vxd[i];
}

static VXD_STREAM *onlyStream(void)
{
    VXD_STREAM *found = NULL;
    unsigned i;
    for (i = 0; i < VXD_STREAMS; ++i)
        if (vxd[i].Id) { assert(!found); found = &vxd[i]; }
    assert(found);
    return found;
}

static unsigned vxdCount(void)
{
    unsigned i, n = 0;
    for (i = 0; i < VXD_STREAMS; ++i) if (vxd[i].Id) ++n;
    return n;
}

static void (*duringSave)(void);
static void (*duringInfo)(void);        /* run once a pin's information is made */
static void (*duringQueue)(void);       /* run inside a packet's queueing */
static UINT mixPm(UINT code, WK_AUDIO_REQUEST *r)
{
    BYTE *data = (BYTE *)r + r->Offset;
    VXD_STREAM *v;
    unsigned i, n, rate;
    assert(r->Header.Version == WK_AUDIO_VERSION && r->Header.Size == sizeof(*r) + r->Length);
    if (code == WK_VXD_AUDIO_INIT || code == WK_VXD_AUDIO_EXIT) return WK_AUDIO_OK;
    if (code == WK_VXD_AUDIO_CAPS) {
        WK_AUDIO_PIN pins[2] = { { 1, 1, 0, "" }, { 2, 1, 3, "" } };
        assert(r->Direction == WK_AUDIO_WAVE_OUT || r->Direction == WK_AUDIO_MIXER_CLASS);
        strcpy(pins[0].Name, model.Name[r->Devnode == 18 ? 2 : 0]);
        strcpy(pins[1].Name, model.Name[1]);
        pins[0].Generation += model.Generation;
        r->Length = r->Devnode == 17 ? sizeof(pins) : sizeof(pins[0]);
        memcpy(data, pins, r->Length);
        return WK_AUDIO_OK;
    }
    assert(r->Direction == WK_AUDIO_WAVE_OUT);
    if (code == WK_VXD_AUDIO_PIN_INFO) {
        WK_AUDIO_PIN_INFO info;
        i = pinIndex(r);
        assert(r->Length == sizeof(info));
        memset(&info, 0, sizeof(info));
        info.PossibleCount = model.Possible;
        info.VolumeControl = model.Volume;
        info.SoftwareMixer = model.Mixer;
        info.Quality = model.Quality;
        sprintf(info.Key, "0000000%u", i);
        info.LevelsValid = model.Valid[i] ? model.SaveAnswer ? WK_AUDIO_LEVELS_UNWRITTEN : TRUE : FALSE;
        info.Levels = model.Saved[i];
        memcpy(data, &info, sizeof(info));
        if (duringInfo) { void (*hook)(void) = duringInfo; duringInfo = NULL; hook(); }
        return WK_AUDIO_OK;
    }
    if (code == WK_VXD_AUDIO_SAVE_LEVELS) {
        i = pinIndex(r);
        assert(r->Length == sizeof(WK_AUDIO_LEVEL));
        if (model.SaveAnswer && model.SaveAnswer != WK_AUDIO_IO_ERROR) return model.SaveAnswer;
        memcpy(&model.Saved[i], data, sizeof(WK_AUDIO_LEVEL));
        model.Valid[i] = TRUE;
        if (model.SaveAnswer) return model.SaveAnswer;      /* kept, not written */
        ++model.Saves;
        if (duringSave) { void (*hook)(void) = duringSave; duringSave = NULL; hook(); }
        return WK_AUDIO_OK;
    }
    if (code == WK_VXD_AUDIO_FORMAT || code == WK_VXD_AUDIO_OPEN) {
        BOOL transport = r->State == WK_AUDIO_TRANSPORT;
        assert(r->State <= WK_AUDIO_TRANSPORT);
        rate = model.OnlyRate ? model.OnlyRate : r->Client.Rate;
        if (transport && rate > 48000) return WK_AUDIO_BAD_FORMAT;
        if (transport && model.FormatAnswer) return model.FormatAnswer;
        r->Device.Rate = rate;
        r->Device.Channels = (unsigned short)(r->Client.Channels < model.MaxChannels ? r->Client.Channels : model.MaxChannels);
        r->Device.Bits = (unsigned short)model.Bits;
        if (code == WK_VXD_AUDIO_FORMAT) return WK_AUDIO_OK;
        if (transport && duringOpen) duringOpen();
        if (transport && model.OpenAnswer) return model.OpenAnswer;
        for (i = n = 0; i < VXD_STREAMS; ++i)
            if (vxd[i].Id && vxd[i].Pin == r->Pin.Pin && vxd[i].Devnode == r->Devnode) ++n;
        if (n >= model.Possible) return transport ? WK_AUDIO_BUSY : WK_AUDIO_IO_ERROR;
        if (model.RefusedRate == rate) r->Device.Rate = rate = 48000;
        for (i = 0; vxd[i].Id; ++i) assert(i + 1 < VXD_STREAMS);
        memset(&vxd[i], 0, sizeof(vxd[i]));
        vxd[i].Id = ++vxdNext;
        vxd[i].Pin = r->Pin.Pin;
        vxd[i].Devnode = r->Devnode;
        vxd[i].Rate = rate;
        vxd[i].Channels = r->Device.Channels;
        vxd[i].Bits = r->Device.Bits;
        vxd[i].State = WK_AUDIO_RUN;
        vxd[i].Transport = transport;
        r->Stream = vxd[i].Id;
        if (transport && model.OddRate) r->Device.Rate = model.OddRate;
        ++model.Opens;
        return WK_AUDIO_OK;
    }
    if (code == WK_VXD_AUDIO_CLOSE && model.CloseAnswer) return model.CloseAnswer;
    if (code == WK_VXD_AUDIO_POLL && model.PollAnswer) return model.PollAnswer;
    v = vxdStream(r->Stream);
    assert(v->Devnode == r->Devnode);
    switch (code) {
    case WK_VXD_AUDIO_QUEUE:
        if (model.QueueAnswer) return model.QueueAnswer;
        if (duringQueue) { void (*hook)(void) = duringQueue; duringQueue = NULL; hook(); }
        if (v->State != WK_AUDIO_RUN || v->Count == 8) return WK_AUDIO_BUSY;
        assert(r->Length && r->Length <= sizeof(v->Queue[0].Data) && !(r->Length % (v->Channels * v->Bits / 8)));
        i = (v->First + v->Count++) % 8;
        v->Queue[i].Packet = r->Packet;
        v->Queue[i].Bytes = r->Length;
        memcpy(v->Queue[i].Data, data, r->Length);
        ++model.Queued;
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_POLL:
        if (!v->Count || !model.Budget || v->State != WK_AUDIO_RUN) return WK_AUDIO_EMPTY;
        if (model.Budget > 0) --model.Budget;
        n = v->Queue[v->First].Bytes;
        r->Packet = v->Queue[v->First].Packet;
        assert(model.HeardBytes + n <= sizeof(model.Heard));
        memcpy(model.Heard + model.HeardBytes, v->Queue[v->First].Data, n);
        model.HeardBytes += n;
        v->First = (v->First + 1) % 8;
        --v->Count;
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_CANCEL:
        v->Count = 0;
        v->State = WK_AUDIO_STOP;
        ++model.Cancels;
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_CLOSE:
        v->Id = 0;
        ++model.Closes;
        return WK_AUDIO_OK;
    default:
        assert(code == WK_VXD_AUDIO_STATE);
        v->State = r->State;
        return WK_AUDIO_OK;
    }
}

/* The classes of both devnodes started over; every handle is closed. */
static void lifecycleAll(UINT message)
{
    UINT devnode;
    for (devnode = 17; devnode <= 18; ++devnode) {
        assert(wodMessage(0, message, 0, 0, devnode) == MMSYSERR_NOERROR);
        assert(mxdMessage(0, message, 0, 0, devnode) == MMSYSERR_NOERROR);
    }
}

static void begin(unsigned volume, unsigned mixing, unsigned possible)
{
    memset(&model, 0, sizeof(model));
    model.Volume = volume;
    model.Mixer = mixing;
    model.Possible = possible;
    model.MaxChannels = 2;
    model.Bits = 16;
    model.Budget = -1;
    model.Name[0] = "Speakers";
    model.Name[1] = "Headphones";
    model.Name[2] = "Speakers";
    eventCount = 0;
    lifecycleAll(DRVM_INIT);
    lifecycleAll(DRVM_ENABLE);
}

static void end(void)
{
    unsigned i;
    assert(!vxdCount());
    for (i = 0; i < MIXERS; ++i) assert(!mixers[i].Out && !mixers[i].Busy);
    lifecycleAll(DRVM_DISABLE);
    lifecycleAll(DRVM_EXIT);
    assert(!outputSets && !directions && !handles);
}

static DWORD tryFormat(unsigned dev, unsigned devnode, unsigned rate, unsigned channels, unsigned bits, DWORD *handle,
                       DWORD options)
{
    WAVEFMT f = { 1, (unsigned short)channels, rate, rate * channels * bits / 8, (unsigned short)(channels * bits / 8),
                  (unsigned short)bits, 0 };
    WK_WAVE_OPEN16 wave = { 0, &f, 0, 0, 0, devnode };
    return wodMessage((UINT)dev, 5, (DWORD)handle, (DWORD)&wave, options);
}

static DWORD openAt(unsigned rate, unsigned channels)
{
    DWORD handle = 0;
    assert(tryFormat(0, 17, rate, channels, 16, &handle, 0) == MMSYSERR_NOERROR && handle);
    return handle;
}

static void play(DWORD handle, WAVEHDR *h, const void *data, unsigned bytes)
{
    memset(h, 0, sizeof(*h));
    h->lpData = (char *)data;
    h->dwBufferLength = bytes;
    h->dwFlags = WHDR_PREPARED;
    assert(wodMessage(0, 9, handle, (DWORD)h, 0) == MMSYSERR_NOERROR);
}

static UINT send(DWORD handle, UINT message) { return (UINT)wodMessage(0, message, handle, 0, 0); }
#define PAUSE 10
#define RESTART 11
#define RESET 12
static void closeWave(DWORD handle) { assert(send(handle, RESET) == 0 && send(handle, 6) == 0); }
static BOOL done(const WAVEHDR *h) { return (h->dwFlags & WHDR_DONE) != 0; }
static STREAM *slot(DWORD handle) { return &streams[handle & 255]; }

/* The pump's tick, in its own task, with budget packets played. */
static void tick(int budget)
{
    appTask = FALSE;
    model.Budget = budget;
    windowProc(NULL, WM_TIMER, 0, 0);
    model.Budget = 0;
    appTask = TRUE;
}

static short waveA[2 * 8820], waveB[2 * 8820];
static short heard(unsigned sample) { return ((const short *)model.Heard)[sample]; }
static short clip(long v) { return (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

/* A sample at a gain, as the mixer core rounds it. */
static long scaled(short v, WK_MIX_U32 gain)
{
    WK_MIX_GAIN g = { gain, gain };
    short frame[2] = { v, v };
    WkMixScale((unsigned char *)frame, 4, 16, 2, &g);
    return frame[0];
}

/* Section 4.2's rows: each option alone, both and neither. */
static void combinations(void)
{
    unsigned volume, mixing, i;
    for (volume = 0; volume < 2; ++volume)
        for (mixing = 0; mixing < 2; ++mixing) {
            DWORD a, b = 0;
            uint32_t level = 0;
            WAVEHDR one, two;
            WAVEOUTCAPS caps;
            WK_CAPS16 query = { sizeof(caps), &caps };
            WK_MIX_U32 ga = WK_MIX_UNITY, gb = WK_MIX_UNITY;
            begin(volume, mixing, 1);
            if (!volume) {
                /* Levels saved earlier do nothing with Volume Control off. */
                model.Valid[0] = TRUE;
                model.Saved[0].Master = model.Saved[0].Wave = 0x40004000u;
            }
            assert(wodMessage(0, 4, 0, (DWORD)&query, 17) == MMSYSERR_NOERROR);
            assert(caps.dwSupport == (volume ? WAVECAPS_VOLUME | WAVECAPS_LRVOLUME : 0u));
            assert(caps.dwFormats == 0xfff && caps.wChannels == 2);
            assert(mxdMessage(0, WKMX_GETNUMDEVS, 0, 17, 0) == (volume ? 2u : 0u));
            assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == (volume ? MMSYSERR_NOERROR : MMSYSERR_NOTSUPPORTED));
            assert(level == (volume ? 0xffffffffu : 0));
            if (volume) assert(wodMessage(0, 17, 0, 0xc000c000u, 17) == MMSYSERR_NOERROR);
            a = openAt(44100, 2);
            assert(wodMessage(0, 17, a, 0xa000a000u, 0) == (volume ? MMSYSERR_NOERROR : MMSYSERR_NOTSUPPORTED));
            assert(onlyStream()->Transport == (BOOL)mixing && onlyStream()->Rate == 44100);
            assert(tryFormat(0, 17, 44100, 2, 16, &b, 0) == (mixing ? MMSYSERR_NOERROR : MMSYSERR_ERROR));
            if (volume) {
                gb = WkMixTaper(0xc000);
                ga = WkMixMul(gb, WkMixTaper(0xa000));
            }
            /* Both begin in one packet: written while paused. */
            assert(send(a, PAUSE) == 0 && (!b || send(b, PAUSE) == 0));
            play(a, &one, waveA, 3528);
            if (b) play(b, &two, waveB, 3528);
            assert(send(a, RESTART) == 0);
            if (b) {
                /* The first packet holds A alone, the next B's. */
                assert(send(b, RESTART) == 0);
            }
            tick(-1);
            tick(-1);
            assert(done(&one) && (!b || done(&two)));
            for (i = 0; i < 1764; ++i) assert(heard(i) == clip(scaled(waveA[i], ga)));
            if (b) for (i = 0; i < 1764; ++i) assert(heard(1764 + i) == clip(scaled(waveB[i], gb)));
            closeWave(a);
            if (b) closeWave(b);
            end();
        }
}

/* Two clients of different formats and rates in one sum, saturated; each
 * position its own bytes, each buffer returned once its audio played. */
static void summed(void)
{
    static short loud[2 * 882], quiet[441];
    DWORD a, b, c;
    WAVEHDR one, two, three, four;
    unsigned i;
    begin(0, 1, 1);
    for (i = 0; i < 2 * 882; ++i) loud[i] = 30000;
    for (i = 0; i < 441; ++i) quiet[i] = 10000;
    a = openAt(44100, 2);
    b = openAt(22050, 1);
    c = openAt(44100, 2);
    assert(vxdCount() == 1 && model.Opens == 1);
    /* C, running and silent, keeps the queue moving; A and B are paused. */
    assert(send(a, PAUSE) == 0 && send(b, PAUSE) == 0);
    play(a, &one, loud, 3528);
    play(b, &two, quiet, 882);
    assert(!model.Queued);
    slot(a)->Running = slot(b)->Running = TRUE;     /* both at once, for one sum */
    slot(a)->Holding = slot(b)->Holding = FALSE;
    tick(0);
    assert(model.Queued == 1 && onlyStream()->Queue[0].Bytes == 3528);
    assert(!done(&one) && !done(&two));
    assert(bytePosition(a) == 0 && bytePosition(b) == 0);
    tick(1);
    assert(done(&one) && done(&two) && bytePosition(a) == 3528 && bytePosition(b) == 882 && bytePosition(c) == 0);
    for (i = 0; i < 1764; ++i) assert(heard(i) == 32767);
    assert(eventCount == 5 && events[3].Message == WOM_DONE && events[4].Message == WOM_DONE);
    /* Several buffers of one client in one packet, returned in order. */
    assert(send(a, PAUSE) == 0);
    play(a, &one, waveA, 400);
    play(a, &three, waveA + 200, 400);
    play(a, &four, waveA + 400, 400);
    i = model.Queued;
    assert(send(a, RESTART) == 0 && model.Queued == i + 1);
    tick(-1);
    assert(done(&one) && done(&three) && done(&four) && bytePosition(a) == 3528 + 1200);
    assert(events[5].Value == (DWORD)&one && events[6].Value == (DWORD)&three && events[7].Value == (DWORD)&four);
    closeWave(a);
    assert(vxdCount() == 1);
    closeWave(b);
    closeWave(c);
    end();
}

/* Pause of one client: its position stays while its tail drains; resumed,
 * it moves on. Pause of all: the transport pauses. */
static void paused(void)
{
    DWORD a, b;
    WAVEHDR ha, hb;
    begin(1, 1, 1);
    a = openAt(44100, 2);
    b = openAt(44100, 2);
    play(a, &ha, waveA, 4 * 3528);
    play(b, &hb, waveB, 8 * 3528);
    assert(onlyStream()->Count == 8);
    tick(2);
    assert(bytePosition(a) == 2 * 3528);
    assert(send(a, PAUSE) == 0);
    assert(onlyStream()->State == WK_AUDIO_RUN);
    tick(1);
    tick(1);
    assert(bytePosition(a) == 2 * 3528 && done(&ha));     /* its audio played: the buffer is back */
    assert(send(a, RESTART) == 0 && bytePosition(a) == 2 * 3528);
    play(a, &ha, waveA, 3528);
    tick(-1);
    tick(-1);
    assert(done(&ha) && done(&hb) && bytePosition(a) == 3 * 3528 && bytePosition(b) == 8 * 3528);
    /* A lone client keeps its queue through the pause. */
    closeWave(b);
    play(a, &ha, waveA, 4 * 3528);
    tick(1);
    assert(bytePosition(a) == 4 * 3528);
    assert(send(a, PAUSE) == 0 && onlyStream()->State == WK_AUDIO_PAUSE);
    tick(-1);
    assert(bytePosition(a) == 4 * 3528 && !done(&ha));
    /* B starts while A stays paused: A's queued tail plays with it, its
     * position does not move, and goes on from there at the restart. */
    b = openAt(44100, 2);
    play(b, &hb, waveB, 3528);
    tick(-1);
    tick(-1);
    assert(bytePosition(a) == 4 * 3528 && done(&hb));
    assert(send(a, RESTART) == 0 && bytePosition(a) == 4 * 3528);
    closeWave(a);
    closeWave(b);
    end();
}

/* Reset: the buffers return, the position is 0 and later packets of the old
 * audio do not count; the queue is cut only without another's audio. */
static void resets(void)
{
    DWORD a, b;
    WAVEHDR ha, hb;
    unsigned i;
    begin(0, 1, 1);
    a = openAt(44100, 2);
    play(a, &ha, waveA, 4 * 3528);
    tick(1);
    assert(send(a, RESET) == 0 && done(&ha) && bytePosition(a) == 0);
    assert(model.Cancels == 1 && onlyStream()->State == WK_AUDIO_RUN && !onlyStream()->Count);
    /* What is written after it plays without a restart, also after a pause. */
    assert(send(a, PAUSE) == 0 && send(a, RESET) == 0);
    model.HeardBytes = 0;
    play(a, &ha, waveB, 3528);
    tick(-1);
    assert(done(&ha) && bytePosition(a) == 3528 && model.HeardBytes == 3528 && heard(0) == waveB[0]);
    /* With B's audio queued, B paused or not, nothing is cancelled. */
    b = openAt(44100, 2);
    for (i = 0; i < 2; ++i) {
        unsigned cancels = model.Cancels;
        play(b, &hb, waveB, 2 * 3528);
        play(a, &ha, waveA, 2 * 3528);
        if (i) assert(send(b, PAUSE) == 0);
        assert(send(a, RESET) == 0 && done(&ha) && bytePosition(a) == 0 && model.Cancels == cancels);
        if (i) assert(send(b, RESTART) == 0);
        tick(-1);
        tick(-1);
        assert(bytePosition(a) == 0 && done(&hb) && bytePosition(b) == (i + 1) * 2 * 3528);
    }
    /* The slot of a closed client, used again, gets none of the old bytes. */
    play(b, &hb, waveB, 2 * 3528);
    play(a, &ha, waveA, 3528);
    assert(send(a, RESET) == 0 && send(a, 6) == 0);
    i = (unsigned)(a & 255);
    a = openAt(44100, 2);
    assert((a & 255) == i);
    tick(-1);
    assert(bytePosition(a) == 0);
    closeWave(a);
    closeWave(b);
    end();
}

/* A callback of a reset yields to the pump, which takes nothing of the
 * buffers still to be returned. */
static UINT callbacks;
static void pumpInCallback(void)
{
    ++callbacks;
    tick(-1);
}

static void resetYields(void)
{
    WAVEHDR h[3];
    DWORD a;
    unsigned i, queued;
    begin(0, 1, 1);
    a = openAt(44100, 2);
    for (i = 0; i < 3; ++i) play(a, &h[i], waveA, 8 * 3528);
    queued = model.Queued;
    callbacks = 0;
    callbackHook = pumpInCallback;
    assert(send(a, RESET) == 0);
    callbackHook = NULL;
    assert(callbacks == 3 && model.Queued == queued && bytePosition(a) == 0);
    for (i = 0; i < 3; ++i) assert(done(&h[i]));
    play(a, &h[0], waveB, 3528);
    tick(-1);
    assert(done(&h[0]) && bytePosition(a) == 3528);
    closeWave(a);
    end();
}

/* Section 4.6: the rate for a set of streams, and its change at rest only. */
static void rateChange(void)
{
    static const unsigned long rule[][2] = { { 8000, 48000 }, { 11025, 44100 }, { 22050, 44100 }, { 32000, 48000 },
                                             { 44100, 44100 }, { 48000, 48000 }, { 96000, 48000 }, { 192000, 48000 } };
    DWORD a, b, c;
    WAVEHDR ha, hb, hc;
    unsigned i;
    for (i = 0; i < sizeof(rule) / sizeof(rule[0]); ++i) assert(transportRate(rule[i][0]) == rule[i][1]);
    begin(0, 1, 1);
    /* A lone 44,100 or 48,000 Hz client is heard bit for bit. */
    for (i = 0; i < 2; ++i) {
        a = openAt(i ? 48000 : 44100, 2);
        assert(onlyStream()->Rate == (i ? 48000u : 44100u));
        model.HeardBytes = 0;
        play(a, &ha, waveA, 7056);
        tick(-1);
        tick(-1);
        assert(done(&ha) && model.HeardBytes == 7056 && !memcmp(model.Heard, waveA, 7056));
        closeWave(a);
    }
    /* A 48,000 Hz client joins a playing 44,100 Hz one: converted, with no
     * new pin and no packet of the first changed. */
    a = openAt(44100, 2);
    b = openAt(48000, 2);
    model.Opens = 0;
    model.HeardBytes = 0;
    play(a, &ha, waveA, 3528 * 4);
    play(b, &hb, waveB, 3840);
    tick(-1);
    tick(-1);
    assert(done(&ha) && done(&hb) && !model.Opens && onlyStream()->Rate == 44100);
    assert(!memcmp(model.Heard, waveA, 3528 * 4));
    /* At rest, the 48,000 Hz client alone takes the transport to its rate. */
    model.HeardBytes = 0;
    play(b, &hb, waveB, 3840);
    assert(model.Opens == 1 && onlyStream()->Rate == 48000 && slot(a)->Pin.nSamplesPerSec == 48000);
    tick(-1);
    assert(done(&hb) && model.HeardBytes == 3840 && !memcmp(model.Heard, waveB, 3840));
    /* Not while a paused client's converter holds audio. */
    model.Opens = 0;
    play(a, &ha, waveA, 3528);                          /* back to 44,100 Hz */
    assert(model.Opens == 1 && onlyStream()->Rate == 44100);
    play(b, &hb, waveB, 3840 * 9);
    assert(send(b, PAUSE) == 0);
    for (i = 0; i < 3; ++i) tick(-1);
    assert(done(&ha) && !onlyStream()->Count && WkPcmHeld(&slot(b)->Convert));
    c = openAt(48000, 2);
    play(c, &hc, waveB, 3840);
    tick(-1);
    tick(-1);
    assert(done(&hc) && model.Opens == 1 && onlyStream()->Rate == 44100);
    closeWave(a);
    closeWave(b);
    closeWave(c);
    /* The new rate refused: the driver's own choice, then none tried again. */
    model.RefusedRate = 44100;
    a = openAt(44100, 2);
    assert(onlyStream()->Rate == 48000);
    model.Opens = 0;
    play(a, &ha, waveA, 3528);
    tick(-1);
    assert(!model.Opens);
    model.RefusedRate = 0;
    /* A change that fails, and whose way back fails: as a removal. */
    closeWave(a);
    a = openAt(44100, 2);
    b = openAt(48000, 2);
    model.OpenAnswer = WK_AUDIO_IO_ERROR;
    play(b, &hb, waveB, 3840);
    tick(-1);
    assert(done(&hb) && !vxdCount() && !slot(a)->Live && !slot(b)->Live);
    assert(wodMessage(0, 9, a, (DWORD)&ha, 0) == MMSYSERR_NOTENABLED);
    model.OpenAnswer = 0;
    assert(send(a, 6) == 0 && send(b, 6) == 0);
    end();
}

/* The transport refused: for its format, withdrawn; in use or failed, tried
 * again at the next open. */
static void refusals(void)
{
    DWORD a, b;
    WAVEOUTCAPS caps;
    WK_CAPS16 query = { sizeof(caps), &caps };
    begin(1, 1, 1);
    model.OpenAnswer = WK_AUDIO_IO_ERROR;
    a = openAt(44100, 2);
    assert(!onlyStream()->Transport && !slot(a)->Mixer);
    model.OpenAnswer = 0;
    /* The direct stream holds the pin: BUSY, and the direct open fails too. */
    assert(tryFormat(0, 17, 44100, 2, 16, &b, 0) == MMSYSERR_ERROR);
    closeWave(a);
    a = openAt(44100, 2);
    assert(onlyStream()->Transport);
    assert(tryFormat(0, 17, 192000, 1, 8, NULL, WAVE_FORMAT_QUERY) == MMSYSERR_NOERROR);
    closeWave(a);
    model.OpenAnswer = WK_AUDIO_BAD_FORMAT;
    a = openAt(44100, 2);
    assert(!onlyStream()->Transport);
    model.OpenAnswer = 0;
    closeWave(a);
    a = openAt(44100, 2);
    assert(!onlyStream()->Transport);
    closeWave(a);
    end();
    /* A range above the transport's ceiling is never offered; its streams
     * play directly. */
    begin(1, 1, 1);
    model.OnlyRate = 96000;
    a = openAt(96000, 2);
    assert(!onlyStream()->Transport && onlyStream()->Rate == 96000);
    closeWave(a);
    end();
    /* A pin of several streams is mixed only for SoftwareMixer 2. */
    begin(0, 1, 4);
    a = openAt(44100, 2);
    b = openAt(44100, 2);
    assert(vxdCount() == 2);
    closeWave(a);
    closeWave(b);
    end();
    begin(0, 2, 4);
    a = openAt(44100, 2);
    b = openAt(44100, 2);
    assert(onlyStream()->Transport);
    closeWave(a);
    closeWave(b);
    end();
    /* A mono pin of 8 bits: an unmixed output is mono, a mixed one is not. */
    begin(1, 0, 1);
    model.MaxChannels = 1;
    assert(wodMessage(0, 4, 0, (DWORD)&query, 17) == MMSYSERR_NOERROR);
    assert(caps.dwSupport == WAVECAPS_VOLUME);
    end();
    begin(1, 1, 1);
    model.MaxChannels = 1;
    model.Bits = 8;
    assert(wodMessage(0, 4, 0, (DWORD)&query, 17) == MMSYSERR_NOERROR);
    assert(caps.dwSupport == (WAVECAPS_VOLUME | WAVECAPS_LRVOLUME) && caps.wChannels == 2);
    a = openAt(44100, 2);
    {
        static const short pair[4] = { 0x4000, 0x2000, -0x4000, 0 };
        WAVEHDR h;
        play(a, &h, pair, 8);
        tick(-1);
        assert(done(&h) && model.HeardBytes == 2 && model.Heard[0] == 0x30 + 128 && model.Heard[1] == 128 - 0x20);
    }
    closeWave(a);
    end();
}

/* A queue refused with BUSY takes nothing; a failed one ends the clients. */
static void queueAnswers(void)
{
    DWORD a, b;
    WAVEHDR ha, hb, hc;
    RESAMPLER before;
    begin(0, 1, 1);
    model.Quality = 2;
    a = openAt(48000, 2);
    b = openAt(22050, 1);
    assert(slot(b)->Convert.Quality == 2);
    model.QueueAnswer = WK_AUDIO_BUSY;
    before = slot(b)->Convert;
    play(a, &ha, waveA, 7680);
    play(b, &hb, waveB, 882);
    play(b, &hc, waveB + 441, 882);
    tick(-1);
    assert(!memcmp(&before, &slot(b)->Convert, sizeof(before)));
    assert(!slot(a)->Head->Used && !slot(b)->Head->Used && !bytePosition(a) && !mixers[0].Count);
    model.QueueAnswer = 0;
    tick(-1);
    tick(-1);
    tick(-1);
    assert(done(&ha) && done(&hb) && done(&hc) && bytePosition(a) == 7680 && bytePosition(b) == 1764);
    play(a, &ha, waveA, 7680);
    play(b, &hb, waveB, 882);
    model.PollAnswer = WK_AUDIO_STALE;
    model.CloseAnswer = WK_AUDIO_BUSY;
    tick(-1);
    assert(!done(&ha) && vxdCount() == 1);          /* the close is tried again */
    model.CloseAnswer = WK_AUDIO_STALE;
    onlyStream()->Id = 0;
    tick(-1);
    assert(done(&ha) && done(&hb) && !slot(a)->Live && !mixers[0].Out);
    model.PollAnswer = model.CloseAnswer = 0;
    assert(send(a, 6) == 0 && send(b, 6) == 0);
    end();
}

/* At each quality, buffers of one frame, which a filter holds many of at
 * once: every one returns, in order, and none before its frame played. */
static void shortBuffers(void)
{
    static WAVEHDR h[40];
    unsigned q, i, mixing;
    for (mixing = 0; mixing < 2; ++mixing)
        for (q = 0; q <= 2; ++q) {
            DWORD a;
            begin(0, mixing, 1);
            model.Quality = q;
            model.OnlyRate = 44100;
            a = openAt(48000, 1);
            assert(slot(a)->Convert.Quality == q);
            assert(send(a, PAUSE) == 0);
            for (i = 0; i < 40; ++i) play(a, &h[i], waveA + i, 2);
            assert(send(a, RESTART) == 0);
            for (i = 0; i < 60; ++i) {
                unsigned n, back = 0;
                tick(1);
                for (n = 0; n < 40; ++n) if (done(&h[n])) { assert(back == n); ++back; }
                assert(bytePosition(a) == back * 2);
                /* Output frame k lies at source frame k * 160 / 147. */
                assert(back <= (model.HeardBytes / (mixing ? 4 : 2) * 160 + 146) / 147);
            }
            assert(done(&h[39]) && model.HeardBytes == 37u * (mixing ? 4 : 2));
            closeWave(a);
            end();
        }
}

/* Another program runs whenever a call yields. */
static MIXER *busyMixer;
static UINT yields;
static void clearBusy(void)
{
    ++yields;
    busyMixer->Busy = FALSE;
}
static void dropBusy(void)
{
    ++yields;
    model.CloseAnswer = WK_AUDIO_STALE;
    onlyStream()->Id = 0;
    dropMixer(busyMixer);
    model.CloseAnswer = 0;
}
static DWORD racer;
static UINT racerResult;
static void settleOpen(void)
{
    /* The first open completes while the second waits for it. */
    ++yields;
    mixers[0].State = MIXER_OPEN;
    mixers[0].Clients = 1;
    mixers[0].Busy = FALSE;
}
static void disableOpen(void)
{
    duringOpen = NULL;
    assert(wodMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
}

static void contention(void)
{
    static const UINT waits[] = { RESET, PAUSE, 9 };
    DWORD a, b;
    WAVEHDR ha;
    unsigned i;
    begin(0, 1, 1);
    a = openAt(44100, 2);
    busyMixer = slot(a)->Mixer;
    yieldHook = clearBusy;
    for (i = 0; i < 3; ++i) {
        yields = 0;
        busyMixer->Busy = TRUE;
        if (waits[i] == 9) play(a, &ha, waveA, 3528);
        else assert(send(a, waits[i]) == 0);
        assert(yields == 1 && !busyMixer->Busy);
    }
    /* The pump's own task does not wait for itself. */
    busyMixer->Busy = TRUE;
    appTask = FALSE;
    assert(send(a, RESET) == MMSYSERR_ALLOCATED);
    appTask = TRUE;
    busyMixer->Busy = FALSE;
    /* An open waits for the call too, and joins the open transport. */
    yields = 0;
    busyMixer->Busy = TRUE;
    b = openAt(44100, 2);
    assert(yields == 1 && slot(b)->Mixer == busyMixer && busyMixer->Clients == 2 && model.Opens == 1);
    closeWave(b);
    /* The transport ends while a reset waits: the stream ends with it. */
    yieldHook = dropBusy;
    yields = 0;
    busyMixer->Busy = TRUE;
    assert(send(a, RESET) == MMSYSERR_NOTENABLED && yields == 1 && !slot(a)->Mixer && !slot(a)->Live && done(&ha));
    assert(send(a, 6) == 0);
    /* A second open while the first is opening waits, then joins it. */
    a = openAt(44100, 2);
    assert(slot(a)->Mixer == &mixers[0]);
    mixers[0].State = MIXER_OPENING;
    mixers[0].Busy = TRUE;
    yieldHook = settleOpen;
    yields = 0;
    racerResult = (UINT)tryFormat(0, 17, 44100, 2, 16, &racer, 0);
    assert(racerResult == MMSYSERR_NOERROR && yields == 1 && mixers[0].Clients == 2 && model.Opens == 2);
    yieldHook = NULL;
    closeWave(a);
    closeWave(racer);
    /* The devnode is disabled during a transport's open. */
    duringOpen = disableOpen;
    assert(tryFormat(0, 17, 44100, 2, 16, &a, 0) == MMSYSERR_NOTENABLED);
    assert(!vxdCount() && !mixers[0].Out);
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    end();
}

static UINT getLine(DWORD handle, WKMX_LINE *line, unsigned flags)
{
    line->cbStruct = sizeof(*line);
    return (UINT)mxdMessage(0, WKMX_GETLINEINFO, handle, (DWORD)line, flags);
}
static UINT details(DWORD handle, UINT message, unsigned control, unsigned channels, uint32_t *values)
{
    WKMX_DETAILS d = { sizeof(d), control, channels, 0, 4, values };
    return (UINT)mxdMessage(0, message, handle, (DWORD)&d, 0);
}
static DWORD openMixer(unsigned dev, unsigned devnode, DWORD instance_)
{
    WK_MIXER_OPEN16 o = { &model, NULL, 5, instance_, devnode };
    DWORD handle = 0;
    assert(mxdMessage((UINT)dev, WKMX_OPEN, (DWORD)&handle, (DWORD)&o, 0x30000) == MMSYSERR_NOERROR && handle);
    return handle;
}
#define GETVALUE WKMX_GETCONTROLDETAILS
#define SETVALUE WKMX_SETCONTROLDETAILS

/* The mixer devices, lines, controls and callbacks of section 7, and the
 * levels they share with waveOutSetVolume by device ID. */
static void mixerDriver(void)
{
    WKMX_CAPS mc;
    WK_CAPS16 query = { sizeof(mc), &mc };
    WAVEOUTCAPS wc;
    WK_CAPS16 waveQuery = { sizeof(wc), &wc };
    WKMX_LINE line, target;
    WKMX_CONTROL c[2];
    WKMX_LINECONTROLS lc = { sizeof(lc), WKMX_SOURCE, 0, 2, sizeof(c[0]), c };
    uint32_t v[2] = { 7, 7 }, level;
    DWORD m, n, w, w2;
    WAVEHDR h;
    unsigned before;
    assert(sizeof(WKMX_CAPS) == 46 && sizeof(WKMX_LINE) == 40 + 80 + 46 && sizeof(WKMX_CONTROL) == 20 + 80 + 48);
    begin(1, 1, 1);
    model.Valid[0] = TRUE;
    model.Saved[0].Master = 0x80008000u;
    model.Saved[0].Wave = 0x40002000u;
    model.Saved[0].Mute = WK_AUDIO_MUTE_MASTER;
    assert(mxdMessage(0, WKMX_GETNUMDEVS, 0, 17, 0) == 2 && mxdMessage(0, WKMX_GETNUMDEVS, 0, 18, 0) == 1);
    assert(mxdMessage(0, WKMX_GETNUMDEVS, 0, 99, 0) == 0);
    assert(mxdMessage(2, WKMX_GETDEVCAPS, 0, (DWORD)&query, 17) == MMSYSERR_BADDEVICEID);
    /* The second output named Speakers is made unique, in both caps. */
    assert(mxdMessage(0, WKMX_GETDEVCAPS, 0, (DWORD)&query, 18) == MMSYSERR_NOERROR);
    assert(!strcmp(mc.szPname, "Speakers 2") && mc.cDestinations == 1 && mc.wMid == 0xffff && mc.wPid == 1);
    assert(wodMessage(0, 4, 0, (DWORD)&waveQuery, 18) == MMSYSERR_NOERROR && !strcmp(wc.szPname, mc.szPname));
    assert(wodMessage(0, 4, 0, (DWORD)&waveQuery, 17) == MMSYSERR_NOERROR && !strcmp(wc.szPname, "Speakers"));
    m = openMixer(0, 17, 0x111);
    n = openMixer(0, 18, 0x222);
    memset(&line, 0, sizeof(line));
    line.cbStruct = sizeof(line) + 8;
    assert(mxdMessage(0, WKMX_GETLINEINFO, m, (DWORD)&line, 0) == 0 && line.cbStruct == sizeof(line));
    assert(getLine(m, &line, 0) == 0 && line.dwLineID == 0 && line.cConnections == 1 && line.cControls == 2 &&
           line.cChannels == 2 && line.dwComponentType == 4 && line.fdwLine == 1 && !strcmp(line.szName, "Volume Control"));
    memset(&line, 0, sizeof(line));
    assert(getLine(m, &line, 1) == 0 && line.dwLineID == WKMX_SOURCE && line.fdwLine == 0x80000000u &&
           line.Target.dwType == 1 && line.Target.dwDeviceID == 0 && !strcmp(line.Target.szPname, "Speakers"));
    target = line;
    target.Target.dwDeviceID = 77;
    assert(getLine(m, &target, 4) == 0 && target.dwLineID == WKMX_SOURCE && getLine(n, &target, 4) == WKMX_INVALLINE);
    line.dwSource = 1;
    assert(getLine(m, &line, 1) == WKMX_INVALLINE);
    line.dwLineID = 5;
    assert(getLine(m, &line, 2) == WKMX_INVALLINE);
    line.dwLineID = WKMX_SOURCE;
    assert(getLine(m, &line, 2) == 0);
    line.dwComponentType = 0x1001;
    assert(getLine(m, &line, 3) == WKMX_INVALLINE && getLine(m, &line, 9) == WKMX_NOTSUPPORTED);
    line.cbStruct = sizeof(line) - 1;
    assert(mxdMessage(0, WKMX_GETLINEINFO, m, (DWORD)&line, 0) == WKMX_INVALPARAM);
    assert(mxdMessage(0, WKMX_GETLINEINFO, m + 0x100, (DWORD)&line, 0) == MMSYSERR_INVALHANDLE);
    /* Controls: all, by ID, by type. */
    assert(mxdMessage(0, WKMX_GETLINECONTROLS, m, (DWORD)&lc, 0) == 0 && lc.cControls == 2);
    assert(c[0].dwControlID == 3 && c[0].dwControlType == WKMX_TYPE_VOLUME && c[0].Bounds[1] == 65535 && !c[0].fdwControl);
    assert(c[1].dwControlID == 4 && c[1].dwControlType == WKMX_TYPE_MUTE && c[1].fdwControl == 1 &&
           !strcmp(c[1].szName, "Wave Mute"));
    lc.dwControl = 1;
    assert(mxdMessage(0, WKMX_GETLINECONTROLS, m, (DWORD)&lc, 1) == 0 && lc.cControls == 1 && lc.dwLineID == 0 &&
           !strcmp(c[0].szName, "Volume"));
    lc.dwControl = WKMX_TYPE_MUTE;
    assert(mxdMessage(0, WKMX_GETLINECONTROLS, m, (DWORD)&lc, 2) == 0 && c[0].dwControlID == 2);
    lc.dwControl = 5;
    assert(mxdMessage(0, WKMX_GETLINECONTROLS, m, (DWORD)&lc, 1) == WKMX_INVALCONTROL);
    --lc.cbmxctrl;
    assert(mxdMessage(0, WKMX_GETLINECONTROLS, m, (DWORD)&lc, 0) == WKMX_INVALPARAM);
    /* Values: the saved ones, then set; the same object as the wave volume. */
    assert(details(m, GETVALUE, 1, 2, v) == 0 && v[0] == 0x8000 && v[1] == 0x8000);
    assert(details(m, GETVALUE, 2, 1, v) == 0 && v[0] == 1 && details(m, GETVALUE, 4, 1, v) == 0 && v[0] == 0);
    assert(details(m, GETVALUE, 3, 2, v) == 0 && v[0] == 0x2000 && v[1] == 0x4000);
    assert(details(m, GETVALUE, 3, 1, v) == 0 && v[0] == 0x4000);
    assert(details(n, GETVALUE, 3, 2, v) == 0 && v[0] == 0xffff && v[1] == 0xffff);
    eventCount = 0;
    v[0] = 0x1234; v[1] = 0x5678;
    assert(details(m, SETVALUE, 3, 2, v) == 0 && !eventCount && model.Saves == 1 && model.Saved[0].Wave == 0x56781234u);
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x56781234u);
    assert(wodMessage(0, 16, 0, (DWORD)&level, 18) == 0 && level == 0xffffffffu);
    tick(0);
    assert(eventCount == 1 && events[0].Message == WKMX_CONTROL_CHANGE && events[0].Value == 3);
    /* Unchanged: nothing saved or told. */
    assert(details(m, SETVALUE, 3, 2, v) == 0 && model.Saves == 1);
    tick(0);
    assert(eventCount == 1);
    v[0] = 0x10000;
    assert(details(m, SETVALUE, 1, 1, v) == WKMX_INVALVALUE && details(m, SETVALUE, 9, 1, v) == WKMX_INVALCONTROL);
    assert(details(m, SETVALUE, 1, 3, v) == WKMX_INVALPARAM && details(m, SETVALUE, 2, 2, v) == WKMX_INVALPARAM);
    v[0] = 0;
    assert(details(m, SETVALUE, 2, 1, v) == 0 && !model.Saved[0].Mute && model.Saved[0].Wave == 0x56781234u);
    assert(wodMessage(0, 17, 0, 0x00010002u, 17) == 0 && model.Saved[0].Wave == 0x00010002u);
    tick(0);
    assert(eventCount == 3 && events[1].Value == 2 && events[2].Value == 3);
    /* By handle, the stream's own level; the device's is left alone. */
    w = openAt(44100, 2);
    w2 = openAt(44100, 2);
    assert(wodMessage(0, 16, w, (DWORD)&level, 0) == 0 && level == 0xffffffffu);
    assert(wodMessage(0, 17, w, 0x7000u, 0) == 0 && wodMessage(0, 17, 0, 0x00030004u, 17) == 0);
    assert(wodMessage(0, 16, w, (DWORD)&level, 0) == 0 && level == 0x7000u);
    assert(wodMessage(0, 16, w2, (DWORD)&level, 0) == 0 && level == 0xffffffffu);
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x00030004u);
    /* The wave line is active from the first open to the last close. */
    memset(&line, 0, sizeof(line));
    assert(getLine(m, &line, 1) == 0 && line.fdwLine == 0x80000001u);
    tick(0);
    before = eventCount;
    closeWave(w);
    tick(0);
    assert(eventCount == before + 1);                   /* WOM_CLOSE alone */
    closeWave(w2);
    tick(0);
    assert(events[eventCount - 1].Message == WKMX_LINE_CHANGE && events[eventCount - 1].Value == WKMX_SOURCE);
    /* A mute silences the sum; the master's too, by the taper of the core. */
    v[0] = 1;
    assert(details(m, SETVALUE, 4, 1, v) == 0);
    w = openAt(44100, 2);
    model.HeardBytes = 0;
    play(w, &h, waveA, 3528);
    tick(-1);
    for (before = 0; before < 1764; ++before) assert(!heard(before));
    closeWave(w);
    /* The class disabled: its handles are stale, and still close. */
    assert(mxdMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(details(m, GETVALUE, 3, 1, v) == MMSYSERR_NOTENABLED && mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    assert(mxdMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    /* The levels come back from what was saved. */
    m = openMixer(0, 17, 1);
    assert(details(m, GETVALUE, 3, 2, v) == 0 && v[0] == 4 && v[1] == 3);
    assert(mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0 && mxdMessage(0, WKMX_CLOSE, n, 0, 0) == 0);
    assert(mxdMessage(0, WKMX_CLOSE, n, 0, 0) == MMSYSERR_INVALHANDLE);
    end();
    /* A mono output that no wave call has asked about yet. */
    begin(1, 0, 1);
    model.MaxChannels = 1;
    m = openMixer(0, 17, 1);
    assert(getLine(m, &line, 0) == 0 && line.cChannels == 1);
    assert(mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    end();
}

/* Names: a suffix that would repeat an existing name goes on to the next
 * number, and a long name is cut to hold it. */
static void names(void)
{
    static const char longName[] = "0123456789012345678901234567890";
    WAVEOUTCAPS wc;
    WK_CAPS16 query = { sizeof(wc), &wc };
    begin(0, 0, 1);
    model.Name[1] = "Speakers 2";
    assert(wodMessage(1, 4, 0, (DWORD)&query, 17) == 0 && !strcmp(wc.szPname, "Speakers 2"));
    assert(wodMessage(0, 4, 0, (DWORD)&query, 18) == 0 && !strcmp(wc.szPname, "Speakers 3"));
    end();
    begin(0, 0, 1);
    model.Name[0] = model.Name[2] = longName;
    assert(wodMessage(0, 4, 0, (DWORD)&query, 17) == 0 && !strcmp(wc.szPname, longName));
    assert(wodMessage(0, 4, 0, (DWORD)&query, 18) == 0 && !strcmp(wc.szPname, "01234567890123456789012345678 2"));
    end();
}

/* The devnode removed with mixed clients, direct ones and mixer handles open. */
static void pumpOnce(void)
{
    assert(++yields < 10);
    tick(0);
}

static void removal(void)
{
    DWORD a, b, m;
    unsigned i;
    WAVEHDR ha, hb;
    begin(1, 1, 1);
    a = openAt(44100, 2);
    b = openAt(48000, 1);
    m = openMixer(0, 17, 0);
    play(a, &ha, waveA, 7056);
    play(b, &hb, waveB, 7056);
    assert(wodMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(mxdMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(done(&ha) && done(&hb) && !vxdCount() && !mixers[0].Out);
    assert(send(a, 6) == 0 && send(b, 6) == 0 && mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    lifecycleAll(DRVM_ENABLE);
    /* Disabled while the pump is in a call: the pump's next pass ends it. */
    a = openAt(44100, 2);
    play(a, &ha, waveA, 7056);
    slot(a)->Mixer->Busy = TRUE;
    assert(wodMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR && !done(&ha));
    slot(a)->Mixer->Busy = FALSE;
    tick(0);
    assert(done(&ha) && !vxdCount());
    assert(send(a, 6) == 0);
    /* And enabled again before that pass, mixed and direct: the streams of
     * before the disable end all the same, and an open waits for that. */
    for (i = 0; i < 2; ++i) {
        end();
        begin(1, i ? 0 : 1, 1);
        a = openAt(44100, 2);
        play(a, &ha, waveA, 7056);
        assert(!slot(a)->Mixer == (i == 1));
        if (i) slot(a)->Busy = TRUE;
        else slot(a)->Mixer->Busy = TRUE;
        assert(wodMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
        assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR && !done(&ha));
        if (i) slot(a)->Busy = FALSE;
        else {
            slot(a)->Mixer->Busy = FALSE;
            yields = 0;
            yieldHook = pumpOnce;
            b = openAt(44100, 2);
            yieldHook = NULL;
            assert(yields == 1 && slot(b)->Mixer && !slot(a)->Mixer);
            assert(send(b, 6) == 0);
        }
        if (i) {
            /* Refused from the enable on, and the pin given back. */
            hb.dwFlags = WHDR_PREPARED;
            hb.lpData = (char *)waveB;
            hb.dwBufferLength = 400;
            assert(wodMessage(0, 9, a, (DWORD)&hb, 0) == MMSYSERR_NOTENABLED && !done(&hb));
            assert(send(a, PAUSE) == MMSYSERR_NOTENABLED && vxdCount() == 1);
        }
        tick(0);
        assert(done(&ha) && !slot(a)->Running && !vxdCount());
        if (i) {
            b = openAt(44100, 2);
            assert(send(a, RESET) == MMSYSERR_NOTENABLED && wodMessage(0, 9, a, (DWORD)&hb, 0) == MMSYSERR_NOTENABLED);
            assert(send(b, 6) == 0);
        }
        assert(send(a, 6) == 0 && !vxdCount());
    }
    end();
}

/* The first program to open a mixed output ends; what the others use is not
 * its own. */
static void firstEnds(void)
{
    DWORD a, b;
    WAVEHDR ha, hb;
    program = 1;
    begin(1, 1, 1);
    a = openAt(44100, 2);
    play(a, &ha, waveA, 1764);
    program = 2;
    b = openAt(44100, 2);
    tick(-1);
    assert(done(&ha));
    program = 1;
    assert(send(a, 6) == 0);
    programEnds(1);
    program = 2;
    model.HeardBytes = 0;
    play(b, &hb, waveB, 7056);
    tick(-1);
    tick(-1);
    assert(done(&hb) && model.HeardBytes >= 7056 && heard(0) == waveB[0] && heard(3527) == waveB[3527]);
    assert(send(b, 6) == 0);
    end();
    program = 0;
}

/* A level changed by another program while one is on its way: it waits, and
 * goes after it. */
static void saveEnds(void)
{
    yieldHook = NULL;
    outputSets->Out[0].Saving = FALSE;
}
static void saveOrder(void)
{
    uint32_t level;
    begin(1, 1, 1);
    assert(wodMessage(0, 17, 0, 0x11111111UL, 17) == MMSYSERR_NOERROR && model.Saves == 1);
    outputSets->Out[0].Saving = TRUE;
    yieldHook = saveEnds;
    assert(wodMessage(0, 17, 0, 0x22222222UL, 17) == MMSYSERR_NOERROR && !yieldHook);
    assert(model.Saves == 2 && model.Saved[0].Wave == 0x22222222UL);
    /* One that never ends: refused, and nothing changed. */
    outputSets->Out[0].Saving = TRUE;
    task = &task;
    stuckPump = TRUE;
    assert(wodMessage(0, 17, 0, 0x33333333UL, 17) == MMSYSERR_ALLOCATED && model.Saves == 2);
    stuckPump = outputSets->Out[0].Saving = FALSE;
    task = NULL;
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x22222222u);
    end();
}

/* The pump does not start and the pin is not given back: the next open
 * drops the transport, once that goes, and plays. */
static void stuckOpen(void)
{
    DWORD a = 0, b;
    begin(1, 1, 1);
    noTask = TRUE;
    model.CloseAnswer = WK_AUDIO_NO_MEMORY;
    assert(tryFormat(0, 17, 44100, 2, 16, &a, 0) == MMSYSERR_NOMEM && vxdCount() == 1 && mixers[0].State == MIXER_FAILED);
    noTask = FALSE;
    assert(tryFormat(0, 17, 44100, 2, 16, &a, 0) == MMSYSERR_ALLOCATED);
    model.CloseAnswer = 0;
    a = openAt(44100, 2);
    assert(vxdCount() == 1 && model.Opens == 2 && mixers[0].State == MIXER_OPEN);
    /* One that failed under a client, with the pump gone. */
    mixers[0].State = MIXER_FAILED;
    task = NULL;
    window = NULL;
    b = openAt(44100, 2);
    assert(vxdCount() == 1 && model.Opens == 3 && !slot(a)->Mixer && slot(b)->Mixer);
    assert(send(a, 6) == 0 && send(b, 6) == 0);
    end();
}

/* A transport whose devnode is disabled while it opens and whose close
 * fails keeps its pin's ID: the pump closes it, with no handle open. */
static void owedClose(void)
{
    DWORD a = 0;
    begin(1, 1, 1);
    duringOpen = disableOpen;
    model.CloseAnswer = WK_AUDIO_NO_MEMORY;
    assert(tryFormat(0, 17, 44100, 2, 16, &a, 0) == MMSYSERR_NOTENABLED && !duringOpen);
    assert(vxdCount() == 1 && mixers[0].Out && !mixers[0].Busy && !handles && task && window);
    tick(0);
    assert(vxdCount() == 1 && mixers[0].Out && task && window);
    /* The class ends too; its record is not needed for the close. */
    assert(wodMessage(0, DRVM_EXIT, 0, 0, 17) == MMSYSERR_NOERROR && vxdCount() == 1);
    model.CloseAnswer = 0;
    tick(0);
    assert(!vxdCount() && !mixers[0].Out && !task);
    assert(wodMessage(0, DRVM_INIT, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    /* A pin made in a format the mixer cannot use, whose close fails. */
    model.OddRate = 500;
    model.CloseAnswer = WK_AUDIO_NO_MEMORY;
    assert(tryFormat(0, 17, 44100, 2, 16, &a, 0) == MMSYSERR_ALLOCATED && vxdCount() == 1);
    model.CloseAnswer = model.OddRate = 0;
    tick(0);
    assert(!vxdCount() && !mixers[0].Out);
    end();
}

/* A buffer written to a direct stream while the packet that takes the one
 * before it is queued: it is played, and returned after that. */
static WAVEHDR lateHeader;
static DWORD lateHandle;
static void writeLate(void) { play(lateHandle, &lateHeader, waveB, 3528); }
static void lateWrite(void)
{
    unsigned i;
    WAVEHDR h;
    begin(0, 0, 1);
    lateHandle = openAt(44100, 2);
    assert(send(lateHandle, PAUSE) == 0);
    play(lateHandle, &h, waveA, 3528);
    duringQueue = writeLate;
    assert(send(lateHandle, RESTART) == 0 && !duringQueue);
    for (i = 0; i < 3; ++i) tick(-1);
    assert(done(&h) && done(&lateHeader) && model.HeardBytes == 2 * 3528);
    assert(!memcmp(model.Heard, waveA, 3528) && !memcmp(model.Heard + 3528, waveB, 3528));
    assert(bytePosition(lateHandle) == 2 * 3528);
    closeWave(lateHandle);
    end();
}

/* A program ends while its stream's reset and close are refused, its
 * transport's call not back: nothing of it is read, written or called any
 * more, and its stream closes once the call returns. One that lives goes on. */
static void ownerEnds(void)
{
    static short gone[2 * 882 * 8];
    unsigned mixing, i, alive;
    for (mixing = 0; mixing < 2; ++mixing)
        for (alive = 0; alive < 2; ++alive) {
            DWORD a, b = 0;
            WAVEHDR ha, hb, was;
            STREAM *s;
            unsigned told;
            begin(1, mixing, 1);
            program = 1;
            a = openAt(44100, 2);
            program = 2;
            if (mixing) b = openAt(44100, 2);
            program = 0;
            s = slot(a);
            for (i = 0; i < sizeof(gone) / sizeof(gone[0]); ++i) gone[i] = 1000;
            assert(send(a, PAUSE) == 0);
            play(a, &ha, gone, sizeof(gone));
            assert(send(a, RESTART) == 0);
            stuckPump = TRUE;
            ticks = 0;
            if (mixing) s->Mixer->Busy = TRUE;
            else s->Busy = s->PumpWaiting = TRUE;
            assert(send(a, RESET) == MMSYSERR_ALLOCATED && send(a, 6) != 0 && s->Id);
            stuckPump = FALSE;
            if (!alive) {
                programEnds(1);
                memset(&ha, 0xdd, sizeof(ha));
            }
            was = ha;
            told = eventCount;
            /* While the call is still out, nobody touches the stream. */
            tick(0);
            assert(s->Id && eventCount == told && !memcmp(&was, &ha, sizeof(ha)));
            if (mixing) s->Mixer->Busy = FALSE;
            else s->Busy = s->PumpWaiting = FALSE;
            if (!alive) {
                /* A close that fails is tried again. */
                if (!mixing) {
                    model.CloseAnswer = WK_AUDIO_NO_MEMORY;
                    tick(0);
                    assert(s->Id && !s->Busy && handles == 1);
                    model.CloseAnswer = 0;
                }
                tick(1);
                assert(!s->Id && eventCount == told && !memcmp(&was, &ha, sizeof(ha)));
                assert(vxdCount() == (mixing ? 1u : 0u) && handles == mixing);
                if (mixing) {
                    assert(mixers[0].Clients == 1);
                    for (i = 0; i < 3; ++i) tick(-1);
                    play(b, &hb, waveB, 3528);
                    tick(-1);
                    tick(-1);
                    assert(done(&hb));
                }
            } else {
                for (i = 0; i < 3; ++i) tick(-1);
                assert(done(&ha) && bytePosition(a) == sizeof(gone) && eventCount == told + 1);
                program = 1;
                closeWave(a);
                program = 0;
            }
            if (b) closeWave(b);
            end();
        }
}

/* A level that could not be written is in force, and told; one that did not
 * reach the VxD is not in force. None is ever full by itself. */
static void otherLevel(void)
{
    /* Another set of the same output gives the VxD a level. */
    model.Saved[0].Wave = 0x06000600u;
    model.Valid[0] = TRUE;
    ++levelChanges;
}
static void saveFails(void)
{
    uint32_t level = 0, v[1] = { 0x5000 };
    DWORD m;
    begin(1, 1, 1);
    model.SaveAnswer = WK_AUDIO_IO_ERROR;
    assert(wodMessage(0, 17, 0, 0x40004000UL, 17) == MMSYSERR_ERROR);
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x40004000u && !model.Saves);
    m = openMixer(0, 17, 0);
    assert(details(m, SETVALUE, 1, 1, v) == MMSYSERR_ERROR);
    /* The same value again is written when it can be. */
    assert(details(m, SETVALUE, 1, 1, v) == MMSYSERR_ERROR);
    model.SaveAnswer = 0;
    assert(details(m, SETVALUE, 1, 1, v) == 0 && model.Saves == 1);
    assert(model.Saved[0].Wave == 0x40004000u && model.Saved[0].Master == 0x50005000u);
    /* Or by the pump. */
    model.SaveAnswer = WK_AUDIO_IO_ERROR;
    assert(wodMessage(0, 17, 0, 0x30003000UL, 17) == MMSYSERR_ERROR);
    model.SaveAnswer = 0;
    ticks += SAVE_RETRY_MS;
    tick(0);
    assert(model.Saves == 2 && model.Saved[0].Wave == 0x30003000u);
    /* The VxD has not got it: the earlier level holds, here and there. */
    model.SaveAnswer = WK_AUDIO_NO_MEMORY;
    assert(wodMessage(0, 17, 0, 0x80008000UL, 17) == MMSYSERR_NOMEM);
    model.SaveAnswer = 0;
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x30003000u);
    /* The other device's output of the same pin and name is its own. */
    assert(wodMessage(0, 16, 0, (DWORD)&level, 18) == 0 && level == 0xffffffffu);
    assert(mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    /* The driver ends with a level not written: the VxD gives it back. */
    model.SaveAnswer = WK_AUDIO_IO_ERROR;
    assert(wodMessage(0, 17, 0, 0x20002000UL, 17) == MMSYSERR_ERROR);
    lifecycleAll(DRVM_DISABLE);
    lifecycleAll(DRVM_EXIT);
    assert(!outputSets);
    ++model.Generation;
    lifecycleAll(DRVM_INIT);
    lifecycleAll(DRVM_ENABLE);
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x20002000u);
    /* The set loaded again knows that, and the pump writes it. */
    m = openMixer(0, 17, 0);
    model.SaveAnswer = 0;
    ticks += SAVE_RETRY_MS;
    tick(0);
    assert(model.Saves == 3 && !outputSets->Out[0].Unsaved);
    assert(mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    /* Two sets of one output: a level set by one is the other's too. */
    assert(mxdMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    ++model.Generation;
    assert(mxdMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    m = openMixer(0, 17, 0);
    assert(outputSets->Next);
    assert(wodMessage(0, 17, 0, 0x09000900UL, 17) == MMSYSERR_NOERROR);
    assert(details(m, GETVALUE, 3, 1, v) == 0 && v[0] == 0x900);
    assert(mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    end();
    /* A level set while a set is loaded is not lost to it. */
    begin(1, 1, 1);
    duringInfo = otherLevel;
    assert(wodMessage(0, 16, 0, (DWORD)&level, 17) == 0 && level == 0x06000600u);
    end();
}

/* A stream opened from a callback the pump makes, of a stream or a mixer
 * handle, belongs to that callback's program. */
static DWORD calledHandle;
static void openInCallback(void)
{
    callbackHook = NULL;
    calledHandle = openAt(44100, 2);
}
static void ownerCalls(void)
{
    static short data[2 * 882];
    unsigned from;
    WAVEHDR h, h2, was;
    for (from = 0; from < 2; ++from) {
        DWORD a = 0, m = 0;
        unsigned told;
        STREAM *s;
        begin(1, 1, 1);
        program = 1;
        if (from) m = openMixer(0, 17, 0);
        else a = openAt(44100, 2);
        program = 3;                    /* the pump's own */
        if (from) assert(wodMessage(0, 17, 0, 0x40004000UL, 17) == 0);
        else play(a, &h, data, 3528);
        appTask = FALSE;
        callbackHook = openInCallback;
        model.Budget = -1;
        windowProc(NULL, WM_TIMER, 0, 0);
        appTask = TRUE;
        assert(!callbackHook);
        s = slot(calledHandle);
        /* The first handle closes: the program is still known. */
        if (from) assert(mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
        else assert(send(a, 6) == 0);
        play(calledHandle, &h2, data, 3528);
        stuckPump = TRUE;
        ticks = 0;
        s->Mixer->Busy = TRUE;
        assert(send(calledHandle, RESET) == MMSYSERR_ALLOCATED && !ownerLeft(s));
        stuckPump = s->Mixer->Busy = FALSE;
        programEnds(1);
        memset(&h2, 0xdd, sizeof(h2));
        was = h2;
        told = eventCount;
        tick(-1);
        tick(-1);
        assert(!s->Id && eventCount == told && !memcmp(&was, &h2, sizeof(h2)) && !vxdCount());
        program = 0;
        end();
    }
}

/* What such a callback opened, WinMM's cleanup does not close when the program
 * ends: nothing is refused, and the pump closes it all the same. */
static DWORD calledMixer;
static void openBoth(void)
{
    callbackHook = NULL;
    calledHandle = openAt(44100, 2);
    calledMixer = openMixer(0, 17, 0);
}
static void ownerUncalled(void)
{
    static short data[2 * 882];
    unsigned alive;
    for (alive = 0; alive < 2; ++alive) {
        DWORD a;
        WAVEHDR h, h2, was;
        unsigned told;
        begin(1, 1, 1);
        program = 1;
        a = openAt(44100, 2);
        play(a, &h, data, 3528);
        program = 3;
        appTask = FALSE;
        callbackHook = openBoth;
        model.Budget = -1;
        windowProc(NULL, WM_TIMER, 0, 0);
        appTask = TRUE;
        program = 0;
        assert(!callbackHook && calledMixer);
        /* WinMM closes the program's own. */
        assert(send(a, RESET) == 0 && send(a, 6) == 0);
        play(calledHandle, &h2, data, 3528);
        assert(wodMessage(0, 17, 0, 0x40004000UL + alive, 17) == 0 && !slot(calledHandle)->Refused);
        told = eventCount;
        if (!alive) {
            programEnds(1);
            memset(&h2, 0xdd, sizeof(h2));
        }
        was = h2;
        tick(-1);
        tick(-1);
        if (alive) {
            assert(done(&h2) && eventCount > told + 1);
            closeWave(calledHandle);
            assert(mxdMessage(0, WKMX_CLOSE, calledMixer, 0, 0) == 0);
        } else {
            assert(eventCount == told && !memcmp(&was, &h2, sizeof(h2)));
            assert(!slot(calledHandle)->Id && !mixerHandles[calledMixer & 255].Id && !vxdCount() && !handles);
        }
        end();
    }
}

/* The driver's end with a close owed: refused, with the pump, which holds the
 * module, going on, also when none could be started before. */
static void freeOwed(void)
{
    DWORD a = 0;
    UINT before;
    begin(1, 1, 1);
    before = loads;
    loads = 1;
    noTask = TRUE;
    duringOpen = disableOpen;
    model.CloseAnswer = WK_AUDIO_NO_MEMORY;
    assert(tryFormat(0, 17, 44100, 2, 16, &a, 0) == MMSYSERR_NOTENABLED && !task && vxdCount() == 1);
    noTask = FALSE;
    assert(!DriverProc(0, NULL, DRV_FREE, 0, 0) && loads == 1 && task && held && vxdCount() == 1);
    model.CloseAnswer = 0;
    tick(0);
    assert(!vxdCount() && !mixers[0].Out && !task);
    loads = before;
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    end();
}

/* A mixer handle is told of nothing before its open has succeeded, nor once
 * its class has been disabled. */
static void changeWhileOpening(void)
{
    assert(wodMessage(0, 17, 0, 0x10001000UL, 17) == MMSYSERR_NOERROR);
    appTask = FALSE;
    windowProc(window, WM_TIMER, 0, 0);
    appTask = TRUE;
}
static void disableMixer(void)
{
    changeWhileOpening();
    assert(mxdMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(mxdMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
}
static void mixerOpening(void)
{
    WK_MIXER_OPEN16 o = { &model, NULL, 5, 0, 17 };
    DWORD m = 0;
    begin(1, 1, 1);
    /* An ended pump is waited for, and another program runs meanwhile. */
    task = &task;
    window = &window;
    taskStarted = timerReady = ending = slowPump = TRUE;
    betweenPumps = disableMixer;
    assert(mxdMessage(0, WKMX_OPEN, (DWORD)&m, (DWORD)&o, 0x30000) == MMSYSERR_NOTENABLED && !m && !betweenPumps);
    assert(!eventCount && !handles);
    taskStarted = timerReady = ending = TRUE;
    stopping = FALSE;
    task = &task;
    window = &window;
    betweenPumps = changeWhileOpening;
    assert(mxdMessage(0, WKMX_OPEN, (DWORD)&m, (DWORD)&o, 0x30000) == MMSYSERR_NOERROR && m && !betweenPumps && !eventCount);
    tick(0);
    assert(!eventCount);
    /* Pending, and the class disabled before the pump's pass. */
    assert(wodMessage(0, 17, 0, 0x11001100UL, 17) == MMSYSERR_NOERROR);
    lineChanged(&outputSets->Out[0]);
    assert(mixerHandles[m & 255].Line && mixerHandles[m & 255].Controls);
    assert(mxdMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    tick(0);
    assert(mxdMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    tick(0);
    assert(!eventCount && mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    slowPump = FALSE;
    pumpStep();
    pumpStep();
    assert(!task);
    end();
}

static void mixing(void)
{
    unsigned i;
    for (i = 0; i < 2 * 8820; ++i) {
        waveA[i] = (short)((i * 37) % 20000 - 10000);
        waveB[i] = (short)((i * 53) % 24000 - 12000);
    }
    mixerModel = appTask = TRUE;
    combinations();
    summed();
    paused();
    resets();
    resetYields();
    rateChange();
    refusals();
    queueAnswers();
    shortBuffers();
    contention();
    mixerDriver();
    names();
    removal();
    firstEnds();
    saveOrder();
    stuckOpen();
    owedClose();
    lateWrite();
    ownerEnds();
    ownerCalls();
    ownerUncalled();
    saveFails();
    freeOwed();
    mixerOpening();
    mixerModel = appTask = FALSE;
}
