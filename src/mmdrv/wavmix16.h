/* The software mixer of WDMWAV16.DRV (design record 0181, sections 5.2 and
 * 5.3), included by wdmwav16.c: the streams of a mixed wave output share
 * one pin, the transport. Each packet sums what every running client gives,
 * converted to 16-bit stereo at the transport's rate and scaled by its
 * levels, and remembers how many of its client bytes each one gave, so that
 * positions and buffers follow what has played.
 *
 * The data segment is shared by every program and a PM call lets others
 * run, so each PM call for a transport is made with the record's Busy set,
 * and whoever changes the clients or their buffers waits for it to clear
 * first. No callback is made while it is set. Records are never freed; one
 * is told from its reuse by Generation.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WAVMIX16_H
#define WK_WAVMIX16_H

#define MIXER_FRAMES (UINT)(WK_AUDIO_TRANSPORT_RATE * WAVE_PACKET_MS / 1000)

static UINT openStatus(UINT answer) { return answer == WK_AUDIO_OK ? MMSYSERR_NOERROR : MMSYSERR_NOTENABLED; }

static UINT mixerPm(MIXER *m, UINT operation, WK_AUDIO_REQUEST *r)
{
    r->Devnode = m->Devnode;
    if (operation != WK_VXD_AUDIO_OPEN) r->Stream = m->Id;
    return pm(operation, r);
}

static UINT mixerControl(MIXER *m, UINT operation, UINT state)
{
    WK_AUDIO_REQUEST r;
    request(&r, WK_AUDIO_WAVE_OUT, 0);
    r.State = state;
    return mixerPm(m, operation, &r);
}

static BOOL gone(UINT answer)
{
    return answer == WK_AUDIO_OK || answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE;
}

/* The transport's rate for a highest client rate (section 4.6): 44,100 Hz
 * for its own family, otherwise 48,000 Hz. */
static DWORD transportRate(DWORD highest)
{
    return highest == 44100UL || highest == 22050 || highest == 11025 ? 44100UL : 48000UL;
}

/* A pin that is made and not taken, and whose close fails, keeps its Id. */
static UINT openTransport(MIXER *m, DWORD rate)
{
    WK_AUDIO_REQUEST r;
    UINT answer;
    request(&r, WK_AUDIO_WAVE_OUT, 0);
    r.Pin = m->Out->Pin;
    r.Client.Rate = rate;
    r.Client.Channels = 2;
    r.Client.Bits = 16;
    r.State = WK_AUDIO_TRANSPORT;
    answer = mixerPm(m, WK_VXD_AUDIO_OPEN, &r);
    if (answer != WK_AUDIO_OK) return answer;
    m->Id = r.Stream;
    m->Asked = rate;
    m->First = m->Count = 0;
    m->Running = TRUE;                 /* the VxD opens a render pin running */
    if (!fillFormat(&m->Pin, &r.Device) || m->Pin.nSamplesPerSec > WK_AUDIO_TRANSPORT_RATE) {
        if (gone(mixerControl(m, WK_VXD_AUDIO_CLOSE, 0))) m->Id = 0;
        return WK_AUDIO_IO_ERROR;
    }
    r.Device.Channels = 2;
    r.Device.Bits = 16;
    fillFormat(&m->Mix, &r.Device);
    m->Frames = (UINT)(m->Pin.nSamplesPerSec * WAVE_PACKET_MS / 1000);
    if (m->Frames > WK_AUDIO_MAX_DATA / m->Pin.nBlockAlign) m->Frames = WK_AUDIO_MAX_DATA / m->Pin.nBlockAlign;
    return WK_AUDIO_OK;
}

static MIXER *mixerOf(const OUTPUT *out)
{
    UINT i;
    for (i = 0; i < MIXERS; ++i)
        if (mixers[i].Out == out) return &mixers[i];
    return NULL;
}

static void freeMixer(MIXER *m)
{
    OUTPUTS *set = m->Outputs;
    release(m->Packets);
    release(m->Fills);
    release(m->Scratch);
    release(m->Acc);
    release(m->Io);
    m->Packets = NULL;
    m->Fills = NULL;
    m->Scratch = NULL;
    m->Acc = NULL;
    m->Io = NULL;
    m->Out = NULL;
    m->Outputs = NULL;
    m->Presentation = NULL;
    m->Id = 0;
    m->State = MIXER_CLOSED;
    m->Clients = 0;
    m->Busy = FALSE;
    ++m->Generation;
    releaseOutputs(set);
}

/* Waits until no transport call runs. FALSE when the record was released
 * meanwhile, or the wait ended (waitTurn). */
static BOOL settleMixer(MIXER *m, DWORD generation)
{
    DWORD start = GetTickCount();
    while (m->Generation == generation && m->Busy)
        if (!waitTurn(start)) return FALSE;
    return m->Generation == generation;
}

static void dropMixer(MIXER *m);

/* A transport that no stream has and that is still to be closed. */
static BOOL owed(const MIXER *m)
{
    UINT i;
    if (!m->Out || !(m->State == MIXER_FAILED || (m->State == MIXER_OPEN && !m->Clients))) return FALSE;
    for (i = 0; i < STREAMS; ++i)
        if (streams[i].Id && streams[i].Mixer == m) return FALSE;
    return TRUE;
}

static BOOL mixersOwed(void)
{
    UINT i;
    for (i = 0; i < MIXERS && !owed(&mixers[i]); ++i) ;
    return i < MIXERS;
}

static void dropOwed(void)
{
    UINT i;
    for (i = 0; i < MIXERS; ++i)
        if (owed(&mixers[i]) && !mixers[i].Busy) {
            mixers[i].Busy = TRUE;
            dropMixer(&mixers[i]);
        }
}

/* The transport of a mixed output, its count of clients raised for the
 * caller: the open one, or a new one at the rate for the client. *joined is
 * NULL where the stream takes a pin of its own instead (section 5.2). */
static UINT joinMixer(DIRECTION *c, OUTPUTS *set, OUTPUT *out, DWORD rate, MIXER **joined)
{
    DWORD epoch = c->Epoch, start = GetTickCount();
    MIXER *m;
    UINT answer;
    *joined = NULL;
    for (;;) {
        if (!c->Enabled || c->Epoch != epoch) return MMSYSERR_NOTENABLED;
        m = mixerOf(out);
        if (!m) break;
        if (!m->Busy && m->State == MIXER_OPEN && m->Shown == epoch) {
            ++m->Clients;
            *joined = m;
            return MMSYSERR_NOERROR;
        }
        if ((!task || ending || !IsTask(task)) && !m->Busy) {
            /* No pump will drop this one. */
            m->Busy = TRUE;
            dropMixer(m);
            if (mixerOf(out)) return MMSYSERR_ALLOCATED;
            continue;
        }
        if (!waitTurn(start)) return MMSYSERR_ALLOCATED;
    }
    m = mixerOf(NULL);
    if (!m) return MMSYSERR_NOERROR;
    ++m->Generation;
    ++set->Refs;
    m->Outputs = set;
    m->Out = out;
    m->Presentation = c;
    m->Devnode = c->Devnode;
    m->Shown = epoch;
    m->State = MIXER_OPENING;
    m->Busy = TRUE;
    m->Packets = allocate(MIX_PACKETS * sizeof(*m->Packets));
    m->Fills = allocate(STREAMS * sizeof(*m->Fills));
    m->Scratch = allocate(MIXER_FRAMES * 2 * sizeof(*m->Scratch));
    m->Acc = allocate(MIXER_FRAMES * 2 * sizeof(*m->Acc));
    m->Io = allocate(sizeof(*m->Io));
    if (!m->Packets || !m->Fills || !m->Scratch || !m->Acc || !m->Io) {
        freeMixer(m);
        return MMSYSERR_NOERROR;
    }
    answer = openTransport(m, transportRate(rate));
    if (answer == WK_AUDIO_OK && c->Enabled && c->Epoch == epoch) {
        m->State = MIXER_OPEN;
        m->Clients = 1;
        m->Busy = FALSE;
        *joined = m;
        return MMSYSERR_NOERROR;
    }
    if (answer == WK_AUDIO_OK) {
        /* The record stays until the pin is given back (owed). */
        dropMixer(m);
        return MMSYSERR_NOTENABLED;
    }
    /* Only a refusal of every format withdraws what the mixer offers. */
    if (answer == WK_AUDIO_BAD_FORMAT) out->Offered = FALSE;
    dropMixer(m);
    if (mixerOf(out)) return MMSYSERR_ALLOCATED;
    return openStatus(answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE ? answer : WK_AUDIO_OK);
}

static STREAM *partOf(const PART *p)
{
    STREAM *s = &streams[p->Slot];
    return s->Id && s->HandleId == p->Handle && s->Epoch == p->Epoch ? s : NULL;
}

/* Whether a queued packet holds audio of a client other than s. */
static BOOL othersQueued(const MIXER *m, const STREAM *s)
{
    UINT i, j;
    for (i = 0; i < m->Count; ++i) {
        const MIXPACKET *p = &m->Packets[(m->First + i) % MIX_PACKETS];
        for (j = 0; j < p->Parts; ++j) {
            const STREAM *other = partOf(&p->Part[j]);
            if (other && other != s) return TRUE;
        }
    }
    return FALSE;
}

/* Client bytes done with that no packet played: they count with the
 * client's last queued packet, or at once with none queued. */
static void creditTail(MIXER *m, STREAM *s, DWORD bytes)
{
    UINT i, j;
    if (!bytes) return;
    for (i = m->Count; i; --i) {
        MIXPACKET *p = &m->Packets[(m->First + i - 1) % MIX_PACKETS];
        for (j = 0; j < p->Parts; ++j)
            if (partOf(&p->Part[j]) == s) { p->Part[j].Bytes += bytes; return; }
    }
    creditPlayed(s, bytes);
}

static UINT retireMixed(MIXER *m)
{
    MIXPACKET *p = &m->Packets[m->First];
    UINT answer, i;
    request(&m->Io->R, WK_AUDIO_WAVE_OUT, 0);
    answer = mixerPm(m, WK_VXD_AUDIO_POLL, &m->Io->R);
    if (answer != WK_AUDIO_OK) return answer;
    if (m->Io->R.Packet != p->Number) return WK_AUDIO_IO_ERROR;
    for (i = 0; i < p->Parts; ++i) {
        STREAM *s = partOf(&p->Part[i]);
        if (s) creditPlayed(s, p->Part[i].Bytes);
    }
    m->First = (m->First + 1) % MIX_PACKETS;
    --m->Count;
    return WK_AUDIO_OK;
}

static BOOL gives(const MIXER *m, STREAM *s)
{
    /* A client in a reset gives none of the buffers it is returning. */
    return s->Id && s->Mixer == m && s->Running && !s->Draining && (s->Convert.Drain || current(s));
}

/* The transport at rest takes the rate of the clients that now play
 * (section 4.6), unless one holds audio its converter has begun. The pin is
 * closed and created again; refused, the earlier rate returns. */
static UINT changeRate(MIXER *m)
{
    DWORD highest = 0, rate, before = m->Asked;
    UINT i, answer;
    for (i = 0; i < STREAMS; ++i) {
        STREAM *s = &streams[i];
        if (!s->Id || s->Mixer != m) continue;
        if (s->Convert.Drain || WkPcmHeld(&s->Convert)) return WK_AUDIO_OK;
        if (gives(m, s) && s->Client.nSamplesPerSec > highest) highest = s->Client.nSamplesPerSec;
    }
    rate = transportRate(highest);
    if (!highest || rate == before || rate == m->Pin.nSamplesPerSec) return WK_AUDIO_OK;
    m->State = MIXER_OPENING;
    answer = mixerControl(m, WK_VXD_AUDIO_CLOSE, 0);
    if (answer == WK_AUDIO_OK) {
        m->Id = 0;
        answer = openTransport(m, rate);
        if (answer != WK_AUDIO_OK && !m->Id) answer = openTransport(m, before);
        if (answer != WK_AUDIO_OK) answer = WK_AUDIO_IO_ERROR;
    }
    m->State = MIXER_OPEN;
    if (answer == WK_AUDIO_OK)
        for (i = 0; i < STREAMS; ++i)
            if (streams[i].Id && streams[i].Mixer == m) {
                streams[i].Pin = m->Mix;
                resetConverter(&streams[i]);
            }
    return answer;
}

/* One packet: every client that gives audio, summed; nothing is taken from
 * a client until the packet is queued. EMPTY when no client gives any. */
static UINT buildMixed(MIXER *m)
{
    UINT i, most = 0, takers = 0, answer = WK_AUDIO_OK, bytes;
    MIXPACKET *p;
    memset(m->Acc, 0, m->Frames * 2 * sizeof(*m->Acc));
    for (i = 0; i < STREAMS; ++i) {
        STREAM *s = &streams[i];
        FILL *f = &m->Fills[i];
        WK_MIX_GAIN gain;
        f->Taken = gives(m, s);
        if (!f->Taken) continue;
        ++takers;
        f->Before = s->Convert;
        f->Made = fill(s, (LPBYTE)m->Scratch, m->Frames * m->Mix.nBlockAlign, &m->Mix, f, TRUE) / m->Mix.nBlockAlign;
        streamGain(s, &gain);
        WkMixAdd(m->Acc, m->Scratch, f->Made, &gain);
        if (f->Made > most) most = f->Made;
    }
    if (!takers) return WK_AUDIO_EMPTY;
    if (most) {
        bytes = (UINT)WkMixOut(m->Io->Data, m->Acc, most, m->Pin.wBitsPerSample, m->Pin.nChannels);
        request(&m->Io->R, WK_AUDIO_WAVE_OUT, bytes);
        if (++m->Serial == 0) ++m->Serial;
        m->Io->R.Packet = m->Serial;
        answer = mixerPm(m, WK_VXD_AUDIO_QUEUE, &m->Io->R);
        if (answer != WK_AUDIO_OK) {
            for (i = 0; i < STREAMS; ++i)
                if (m->Fills[i].Taken) streams[i].Convert = m->Fills[i].Before;
            return answer;
        }
        p = &m->Packets[(m->First + m->Count++) % MIX_PACKETS];
        p->Number = m->Serial;
        p->Parts = 0;
        for (i = 0; i < STREAMS; ++i)
            if (m->Fills[i].Taken && m->Fills[i].Made) {
                PART *part = &p->Part[p->Parts++];
                part->Slot = i;
                part->Handle = streams[i].HandleId;
                part->Epoch = streams[i].Epoch;
                part->Bytes = m->Fills[i].Credit;
            }
    }
    for (i = 0; i < STREAMS; ++i) {
        if (!m->Fills[i].Taken) continue;
        commitFill(&streams[i], &m->Fills[i]);
        if (!m->Fills[i].Made) creditTail(m, &streams[i], m->Fills[i].Credit);
    }
    return answer;
}

/* Queues what the clients give, with Busy held by the caller. A failed
 * transport is closed by the pump's next pass. */
static UINT fillMixer(MIXER *m)
{
    UINT answer = m->Count ? WK_AUDIO_OK : changeRate(m);
    while (answer == WK_AUDIO_OK && m->Running && m->Count < MIX_PACKETS) answer = buildMixed(m);
    if (answer == WK_AUDIO_EMPTY || answer == WK_AUDIO_BUSY) answer = WK_AUDIO_OK;
    if (answer != WK_AUDIO_OK) m->State = MIXER_FAILED;
    return answer;
}

/* The transport is gone: its clients end as a removed pin's stream does. */
static void dropMixer(MIXER *m)
{
    UINT i;
    BOOL ended[STREAMS];
    if (m->Id && !gone(mixerControl(m, WK_VXD_AUDIO_CLOSE, 0))) {
        /* BUSY leaves the transport as it was. Retry on the next tick. */
        m->State = MIXER_FAILED;
        m->Busy = FALSE;
        return;
    }
    for (i = 0; i < STREAMS; ++i) {
        STREAM *s = &streams[i];
        ended[i] = s->Id && s->Mixer == m;
        if (!ended[i]) continue;
        s->Mixer = NULL;
        s->Live = FALSE;
        ++s->Epoch;
    }
    freeMixer(m);
    for (i = 0; i < STREAMS; ++i) {
        STREAM *s = &streams[i];
        if (!ended[i] || !s->Id || s->Live || s->Busy) continue;
        s->Busy = TRUE;
        cancel(s, TRUE, FALSE);
        s->Busy = FALSE;
    }
}

/* PAUSE once no client runs, RUN once one does; a client that has joined
 * and is not complete yet counts as running. */
static UINT runMixer(MIXER *m)
{
    UINT i, answer, attached = 0;
    BOOL run = FALSE;
    for (i = 0; i < STREAMS; ++i)
        if (streams[i].Id && streams[i].Mixer == m) {
            ++attached;
            if (streams[i].Running) run = TRUE;
        }
    if (attached < m->Clients) run = TRUE;
    if (run == m->Running) return WK_AUDIO_OK;
    answer = mixerControl(m, WK_VXD_AUDIO_STATE, run ? WK_AUDIO_RUN : WK_AUDIO_PAUSE);
    if (answer == WK_AUDIO_OK) m->Running = run;
    else if (answer != WK_AUDIO_BUSY) m->State = MIXER_FAILED;
    return answer;
}

static void pumpMixer(MIXER *m)
{
    UINT answer = WK_AUDIO_OK, n;
    if (!m->Out || m->Busy || m->State == MIXER_OPENING) return;
    m->Busy = TRUE;
    /* A transport of before a disable has ended, also when an enable came first. */
    if (m->State == MIXER_OPEN && m->Clients && m->Presentation->Enabled && m->Shown == m->Presentation->Epoch) {
        for (n = 0; m->Count && n < 64; ++n) {
            answer = retireMixed(m);
            if (answer != WK_AUDIO_OK) break;
        }
        if (answer == WK_AUDIO_OK || answer == WK_AUDIO_EMPTY || answer == WK_AUDIO_BUSY) {
            runMixer(m);
            answer = fillMixer(m);
        }
        if (answer == WK_AUDIO_OK && m->State == MIXER_OPEN) { m->Busy = FALSE; return; }
    }
    dropMixer(m);
}

/* waveOutPause, waveOutRestart: what is already summed plays out while
 * another client runs, so the position holds where the pause was made and
 * moves on from there (Hold, Skipped). */
static UINT runClient(STREAM *s, BOOL run)
{
    MIXER *m = s->Mixer;
    UINT answer;
    if (s->Running == run) return MMSYSERR_NOERROR;
    m->Busy = TRUE;
    s->Running = run;
    if (!run) {
        clientPosition(s, &s->Hold);
        s->Holding = TRUE;
    } else {
        s->Skipped = s->Position;
        WkWaveSubtract(&s->Skipped, &s->Hold);
        s->Holding = FALSE;
    }
    answer = runMixer(m);
    if (answer == WK_AUDIO_OK && run) fillMixer(m);
    m->Busy = FALSE;
    return status(answer);
}

/* waveOutReset: the client's buffers return and its position is 0. The
 * transport's queue is cancelled only when no other client has audio in it;
 * otherwise what is summed plays out under theirs. */
static UINT resetClient(STREAM *s)
{
    MIXER *m = s->Mixer;
    UINT answer = WK_AUDIO_OK;
    m->Busy = TRUE;
    s->Draining = TRUE;
    if (m->Count && !othersQueued(m, s)) {
        answer = mixerControl(m, WK_VXD_AUDIO_CANCEL, 0);
        if (answer == WK_AUDIO_BUSY) {
            s->Draining = FALSE;
            m->Busy = FALSE;
            return status(answer);
        }
        m->First = m->Count = 0;
        m->Running = FALSE;            /* a cancel stops the pin */
    }
    ++s->Epoch;
    s->Running = TRUE;
    s->Holding = FALSE;
    memset(&s->Position, 0, sizeof(s->Position));
    memset(&s->Skipped, 0, sizeof(s->Skipped));
    s->Added = s->Retired = 0;
    resetConverter(s);
    if (answer == WK_AUDIO_OK) answer = runMixer(m);
    else m->State = MIXER_FAILED;
    m->Busy = FALSE;
    while (s->Head) finish(s, WOM_DONE, 0);
    s->Draining = FALSE;
    return status(answer);
}

/* A client leaves; the last one closes the transport. BUSY leaves it. */
static UINT leaveMixer(STREAM *s)
{
    MIXER *m = s->Mixer;
    m->Busy = TRUE;
    if (m->Clients == 1) {
        UINT answer = mixerControl(m, WK_VXD_AUDIO_CLOSE, 0);
        if (!gone(answer) && answer != WK_AUDIO_IO_ERROR) {
            m->Busy = FALSE;
            return answer;
        }
        s->Mixer = NULL;
        freeMixer(m);
        return WK_AUDIO_OK;
    }
    s->Mixer = NULL;
    --m->Clients;
    runMixer(m);
    m->Busy = FALSE;
    return WK_AUDIO_OK;
}

#endif
