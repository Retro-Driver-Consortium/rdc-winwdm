/* Exercise the real Win16 message dispatch with a fake PM transport.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define WK_WINMM16_HOST_TEST
#include "../mmdrv/wdmwav16.c"

static struct {
    UINT Message;
    DWORD Value, Time;
} events[256];
static unsigned eventCount, allocations, enumCalls;
static UINT pollResult, cancelResult, closeResult, stateResult;
static UINT pipeCount[WK_AUDIO_DIRECTIONS], pipeFirst[WK_AUDIO_DIRECTIONS];
static WK_AUDIO_U32 pipes[STREAMS][PACKETS];
static WK_AUDIO_U32 generation = 1;
static const BYTE *captureData;
static UINT captureBytes;
static WK_AUDIO_U32 captureTime;
static UINT callbackAfterClose;
static STREAM *waitingStream;
static BOOL freeYield;
/* The model of winmm95_mix.h in use; the caller is a program's task, not the
 * pump's; and what another program does when a call yields. */
static BOOL mixerModel, appTask;
static void (*yieldHook)(void);
static void (*callbackHook)(void);       /* run inside a driver callback */
static unsigned tasksMade;
static BOOL noTask;
static UINT mixPm(UINT code, WK_AUDIO_REQUEST *r);
/* Wave output as queued, and how many packets a poll may still retire (-1:
 * any number). */
static BYTE played[16384];
static unsigned playedBytes;
static int pollBudget = -1;
static WAVEFMT format = { 1, 1, 11025, 22050, 2, 16, 0 };

/* KERNEL frees a task's own blocks, those without GMEM_SHARE, when the task
 * ends; what still uses one then finds 0xdd, and nobody may free it again. */
static int program;                     /* the application that calls */
static struct { void *Data; UINT Bytes; int Owner; } blocks[1024];
static HGLOBAL GlobalAlloc(UINT options, UINT bytes)
{
    unsigned i;
    assert((options & ~GMEM_SHARE) == (GMEM_FIXED | GMEM_ZEROINIT));
    ++allocations;
    for (i = 0; blocks[i].Data; ++i) assert(i + 1 < sizeof(blocks) / sizeof(blocks[0]));
    blocks[i].Data = calloc(1, bytes);
    blocks[i].Bytes = bytes;
    blocks[i].Owner = options & GMEM_SHARE ? -1 : program;
    return blocks[i].Data;
}
static void programEnds(int which)
{
    unsigned i;
    for (i = 0; i < sizeof(blocks) / sizeof(blocks[0]); ++i)
        if (blocks[i].Data && blocks[i].Owner == which) {
            memset(blocks[i].Data, 0xdd, blocks[i].Bytes);
            blocks[i].Data = NULL;
            --allocations;
        }
}
static void *GlobalLock(HGLOBAL handle) { return handle; }
static void GlobalFree(HGLOBAL handle)
{
    unsigned i;
    for (i = 0; blocks[i].Data != handle; ++i) assert(i + 1 < sizeof(blocks) / sizeof(blocks[0]));
    blocks[i].Data = NULL;
    --allocations;
    free(handle);
}
static void KillTimer(HWND hwnd, UINT id) { (void)hwnd; (void)id; }
static void PostQuitMessage(int result) { (void)result; }
static LRESULT DefWindowProc(HWND h, UINT m, WPARAM w, LPARAM l)
{ (void)h; (void)m; (void)w; (void)l; return 0; }
static HWND CreateWindow(const char *c, const char *t, DWORD f, int x, int y, int w, int h,
                         HWND parent, HANDLE menu, HINSTANCE ins, LPVOID param)
{
    (void)c; (void)t; (void)f; (void)x; (void)y; (void)w; (void)h;
    (void)parent; (void)menu; (void)ins; (void)param;
    return &window;
}
static UINT SetTimer(HWND h, UINT i, UINT t, LPVOID p) { (void)h; (void)t; (void)p; return i; }
static int GetMessage(MSG *m, HWND h, UINT a, UINT b) { (void)m; (void)h; (void)a; (void)b; return 0; }
static void DispatchMessage(const MSG *m) { (void)m; }
static void DestroyWindow(HWND h) { (void)h; }
static BOOL taskGone;            /* The pump's task ended without clearing its handle. */
/* A pump that runs only when it is yielded to, one step at a time; not even
 * then; and one that is the caller itself. */
static BOOL slowPump, stuckPump, inPump;
static BOOL postFails, loadFails, timerFails;
static void (*betweenPumps)(void);      /* The other task that waited for the old pump. */
static UINT pumpsMade, posted, classes, pinned;
static DWORD ticks;
static UINT mmTaskCreate(WK_TASKPROC proc, HTASK *out, DWORD data)
{
    (void)proc; (void)data;
    assert(!*out && !window && held);   /* No live pump is lost, nor one without the module. */
    if (noTask) return 1;
    ++tasksMade;
    *out = &task;
    ++pumpsMade;
    if (slowPump) return 0;
    taskStarted = timerReady = TRUE;
    window = &window;
    return 0;
}
static DWORD GetTickCount(void) { return ticks; }
static HINSTANCE LoadLibrary(const char *name)
{
    assert(!strcmp(name, "WDMWAV16.DRV"));
    if (loadFails) return (HINSTANCE)8;
    ++pinned;
    return &pinned;
}
static void FreeLibrary(HINSTANCE module) { assert(module == &pinned && pinned && !task); --pinned; }
/* The pump's next step, as pumpTask takes it. */
static void pumpStep(void)
{
    if (!taskStarted) {
        taskStarted = TRUE;
        if (timerFails) { task = NULL; return; }
        timerReady = TRUE;
        window = &window;
    } else if (ending) {
        if (betweenPumps) {             /* It comes to its own wait meanwhile. */
            void (*other)(void) = betweenPumps;
            betweenPumps = NULL;
            other();
            return;
        }
        window = task = NULL;
        timerReady = ending = FALSE;
        posted = 0;                     /* What is queued goes with its window. */
    } else if (posted) {
        BOOL asked = stopping;
        --posted;
        windowProc(window, WM_CLOSE, 0, 0);
        assert(ending == asked);
    }
}
static void mmTaskYield(void) { if (yieldHook) yieldHook(); }
static BOOL IsTask(HTASK h) { return h && !taskGone; }
static void DirectedYield(HTASK h)
{
    assert(h && h == task);     /* To the pump, not to whichever task is ready. */
    ticks += 100;
    if (stuckPump) return;
    if (slowPump) { pumpStep(); return; }
    if (yieldHook) { yieldHook(); return; }
    if (freeYield) {
        assert(wodMessage(0, 3, 0, 17, 0) == 0);
        freeYield = FALSE;
        window = task = NULL;
        return;
    }
    assert(waitingStream && waitingStream->PumpWaiting);
    waitingStream->PumpWaiting = waitingStream->Busy = FALSE;
    waitingStream = NULL;
}
static BOOL PostMessage(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w; (void)l;
    assert(m == WM_CLOSE && h);
    if (postFails) return FALSE;
    if (slowPump) { ++posted; return TRUE; }
    if (freeYield || taskGone) return TRUE;
    window = task = NULL;
    return FALSE;
}
static HTASK GetCurrentTask(void) { return inPump ? task : waitingStream || freeYield || taskGone || slowPump || appTask ? NULL : task; }
static BOOL RegisterClass(const WNDCLASS *wc) { assert(wc->lpfnWndProc == windowProc && !classes); ++classes; return TRUE; }
static void UnregisterClass(const char *c, HINSTANCE i) { (void)c; (void)i; assert(classes); --classes; }

static BOOL freeOnClose;
static BOOL DriverCallback(DWORD id, UINT flags, HANDLE d, UINT m, DWORD instance, DWORD p1, DWORD p2)
{
    (void)id; (void)flags; (void)d; (void)instance;
    if (freeOnClose && m == WOM_CLOSE) {
        freeOnClose = FALSE;
        assert(!handles && !DriverProc(0, NULL, DRV_FREE, 0, 0));
    }
    assert(eventCount < sizeof(events) / sizeof(*events));
    if (callbackAfterClose && m == MOM_DONE) assert(!pipeCount[WK_AUDIO_MIDI_OUT]);
    events[eventCount].Message = m;
    events[eventCount].Value = p1;
    events[eventCount++].Time = p2;
    if (callbackHook) callbackHook();
    return TRUE;
}

static void (*duringOpen)(void);        /* Another task runs while the pin is made. */
static UINT closeFails, pinsClosed;     /* The closes that want for memory. */
static UINT pm(UINT code, WK_AUDIO_REQUEST *r)
{
    unsigned i;
    BYTE *data;
    if (code == WK_VXD_AUDIO_VERSION) return WK_AUDIO_VERSION;
    if (mixerModel) return mixPm(code, r);
    assert(r->Header.Version == WK_AUDIO_VERSION && r->Header.Size == sizeof(*r) + r->Length);
    data = (BYTE *)r + r->Offset;
    assert(r->Devnode == 17 || r->Devnode == 18);
    if (code == WK_VXD_AUDIO_INIT || code == WK_VXD_AUDIO_EXIT) return WK_AUDIO_OK;
    if (code == WK_VXD_AUDIO_CAPS) {
        WK_AUDIO_PIN pins[2] = { { 1, generation, 0, "First" }, { 2, 1, 3, "Second" } };
        ++enumCalls;
        r->Length = r->Direction == WK_AUDIO_WAVE_OUT && r->Devnode == 17 ? sizeof(pins) : sizeof(pins[0]);
        memcpy(data, pins, r->Length);
        return WK_AUDIO_OK;
    }
    if (code == WK_VXD_AUDIO_PIN_INFO) {
        /* Both settings off, and the levels full: the front end as before. */
        memset(data, 0, sizeof(WK_AUDIO_PIN_INFO));
        return WK_AUDIO_OK;
    }
    if (code == WK_VXD_AUDIO_FORMAT || code == WK_VXD_AUDIO_OPEN) {
        if (r->Pin.Instance == 1 && r->Pin.Generation != generation) return WK_AUDIO_STALE;
        r->Device = r->Client;
        if (!isMidi(r->Direction)) {
            if (r->Client.Rate == 48000 || r->Client.Rate == 192000) r->Device.Rate = 44100;
            else if (r->Client.Rate != 11025 ||
                     !(r->Direction == WK_AUDIO_WAVE_OUT ?
                       r->Client.Channels == 1 && r->Client.Bits == 16 :
                       r->Client.Channels == 2 && r->Client.Bits == 8))
                return WK_AUDIO_BAD_FORMAT;
        }
        if (code == WK_VXD_AUDIO_OPEN) {
            void (*other)(void) = duringOpen;
            duringOpen = NULL;
            r->Stream = r->Direction + 1;
            if (other) other();
        }
        return WK_AUDIO_OK;
    }
    assert(r->Stream == r->Direction + 1);
    if (code == WK_VXD_AUDIO_CLOSE) {
        if (closeFails) { --closeFails; return WK_AUDIO_NO_MEMORY; }
        ++pinsClosed;
    }
    i = r->Direction;
    switch (code) {
    case WK_VXD_AUDIO_QUEUE:
        assert(pipeCount[i] < PACKETS);
        pipes[i][(pipeFirst[i] + pipeCount[i]++) % PACKETS] = r->Packet;
        if (i == WK_AUDIO_WAVE_OUT) {
            if (playedBytes + r->Length <= sizeof(played)) memcpy(played + playedBytes, data, r->Length);
            playedBytes += r->Length;
        }
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_POLL:
        if (pollResult) return pollResult;
        if (!pipeCount[i] || (isInput(i) && !captureBytes) || !pollBudget) return WK_AUDIO_EMPTY;
        if (pollBudget > 0) --pollBudget;
        r->Packet = pipes[i][pipeFirst[i]++ % PACKETS];
        --pipeCount[i];
        if (isInput(i)) {
            assert(captureBytes <= r->Length);
            memcpy(data, captureData, captureBytes);
            r->Length = captureBytes;
            r->TimeMs = captureTime;
            captureBytes = 0;
        }
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_CANCEL:
        if (cancelResult) return cancelResult;
        pipeCount[i] = 0;
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_CLOSE:
        if (closeResult) return closeResult;
        pipeCount[i] = 0;
        return WK_AUDIO_OK;
    case WK_VXD_AUDIO_STATE:
        return stateResult;
    default:
        assert(0);
        return WK_AUDIO_INVALID;
    }
}

typedef DWORD (*MESSAGE)(UINT, UINT, DWORD, DWORD, DWORD);
typedef struct {
    MESSAGE Message;
    UINT Count, Caps, Open, Close, Add, Reset;
} MESSAGES;
static const MESSAGES messages[] = {
    { wodMessage, 3, 4, 5, 6, 9, 12 },
    { widMessage, 50, 51, 52, 53, 56, 59 },
    { modMessage, 1, 2, 3, 4, 8, 9 },
    { midMessage, 53, 54, 55, 56, 59, 62 }
};

static void capsAndOpen(void)
{
    WK_WAVE_OPEN16 wave = { 0, &format, 0, 0, 0, 17 };
    WAVEOUTCAPS out;
    WAVEINCAPS in;
    MIDIOUTCAPS midiOut;
    MIDIINCAPS midiIn;
    WK_CAPS16 pnp = { sizeof(in), &in };
    WK_CAPS16 waveCaps = { sizeof(out), &out };
    WK_CAPS16 moCaps = { sizeof(midiOut), &midiOut };
    WK_CAPS16 miCaps = { sizeof(midiIn), &midiIn };
    WK_MIDI_OPEN16 midi = { 0, 0, 0, 0, 17 };
    DWORD handle = 0;
    WAVEFMT fallback = { 1, 1, 48000, 96000, 2, 16, 0 };
    unsigned before;

    assert(wodMessage(0, 3, 0, 17, 0) == 2);
    before = enumCalls;
    assert(wodMessage(0, 3, 0, 17, 0) == 2 && enumCalls == before);
    assert(wodMessage(2, 4, 0, (DWORD)&waveCaps, 17) == MMSYSERR_BADDEVICEID);
    assert(wodMessage(0, 4, 0, 0, 17) == MMSYSERR_INVALPARAM);
    memset(&out, 0xff, sizeof(out));
    --waveCaps.Size;
    assert(wodMessage(0, 4, 0, (DWORD)&waveCaps, 17) == MMSYSERR_NOERROR);
    assert(((BYTE *)&out)[sizeof(out) - 1] == 0xff);
    assert(out.dwFormats == 0x0004 && out.wChannels == 1);
    assert(out.wMid == 0xffff && out.wPid == 1 && out.vDriverVersion == 0x0100);
    assert(!strcmp(out.szPname, "First"));
    ++generation;
    assert(wodMessage(0, 5, 0, (DWORD)&wave, WAVE_FORMAT_QUERY) == MMSYSERR_NOTENABLED);
    assert(wodMessage(1, 5, 0, (DWORD)&wave, WAVE_FORMAT_QUERY) == MMSYSERR_NOERROR);
    wave.Format = &fallback;
    assert(wodMessage(1, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    assert(streams[handle & 255].Pin.nSamplesPerSec == 44100);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    --fallback.nBlockAlign;
    assert(wodMessage(1, 5, 0, (DWORD)&wave, WAVE_FORMAT_QUERY) == WAVERR_BADFORMAT);
    --generation;

    assert(widMessage(0, 50, 0, 17, 0) == 0);
    /* INC16/MMDDK.H and MMSYSTEM's native notification use 67h. */
    assert(widMessage(0, 0x67, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(widMessage(0, 50, 0, 18, 0) == 0);
    assert(widMessage(0, 50, 0, 17, 0) == 1);
    assert(widMessage(0, 51, 0, (DWORD)&pnp, 18) == MMSYSERR_NOTENABLED);
    assert(widMessage(0, 51, 0, (DWORD)&pnp, 17) == MMSYSERR_NOERROR);
    assert(in.dwFormats == 0x0002 && in.wChannels == 2 && in.wMid == out.wMid && in.wPid == out.wPid);
    assert(widMessage(0, 0x66, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(widMessage(0, 50, 0, 17, 0) == 0);
    before = enumCalls;
    assert(widMessage(0, 0x67, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(widMessage(0, 50, 0, 17, 0) == 1 && enumCalls == before + 1);
    assert(widMessage(0, DRVM_EXIT, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(widMessage(0, DRVM_INIT, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(widMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);

    assert(modMessage(0, 2, 0, (DWORD)&moCaps, 17) == MMSYSERR_NOERROR);
    assert(midMessage(0, 54, 0, (DWORD)&miCaps, 17) == MMSYSERR_NOERROR);
    assert(midiOut.wMid == out.wMid && midiOut.wPid == out.wPid && midiOut.wTechnology == MOD_MIDIPORT);
    assert(midiIn.wMid == out.wMid && midiIn.wPid == out.wPid && midiIn.vDriverVersion == 0x0100);
    before = eventCount;
    assert(modMessage(0, 3, (DWORD)&handle, (DWORD)&midi, MIDI_IO_COOKED) == MMSYSERR_NOTSUPPORTED);
    assert(modMessage(0, 0xffff, 0, 0, 0) == MMSYSERR_NOTSUPPORTED && eventCount == before);
}

static void headers(void)
{
    unsigned d;
    WAVEFMT stereo = { 1, 2, 11025, 22050, 2, 8, 0 };
    char data[] = { (char)0xf0, 1, 2, (char)0xf7 };
    for (d = 0; d < WK_AUDIO_DIRECTIONS; ++d) {
        const MESSAGES *m = &messages[d];
        WK_WAVE_OPEN16 wave = { 0, d == WK_AUDIO_WAVE_IN ? &stereo : &format, 0, 0, 0, 17 };
        WK_MIDI_OPEN16 midi = { 0, 0, 0, 0, 17 };
        WAVEHDR header = { data, sizeof(data), 99, 0 };
        DWORD handle, param = isMidi(d) ? (DWORD)&midi : (DWORD)&wave;
        UINT prepared = isMidi(d) ? MHDR_PREPARED : WHDR_PREPARED;
        UINT queued = isMidi(d) ? MHDR_INQUEUE : WHDR_INQUEUE;
        UINT playing = isMidi(d) ? WK_MIDIERR_STILLPLAYING : WAVERR_STILLPLAYING;
        unsigned before;
        assert(m->Message(0, m->Count, 0, 17, 0) == (d == 0 ? 2 : 1));
        param = isMidi(d) ? (DWORD)&midi : (DWORD)&wave;
        assert(m->Message(0, m->Open, (DWORD)&handle, param, 0) == MMSYSERR_NOERROR);
        assert(m->Message(0, m->Add, handle ^ 0x100, (DWORD)&header, 0) == MMSYSERR_INVALHANDLE);
        assert(m->Message(0, m->Add, handle, 0, 0) == MMSYSERR_INVALPARAM);
        assert(m->Message(0, m->Add, handle, (DWORD)&header, 0) ==
               (isMidi(d) ? WK_MIDIERR_UNPREPARED : WAVERR_UNPREPARED));
        header.dwFlags = prepared;
        assert(m->Message(0, m->Add, handle, (DWORD)&header, 0) == MMSYSERR_NOERROR);
        assert(header.dwFlags == (prepared | queued));
        assert(m->Message(0, m->Add, handle, (DWORD)&header, 0) == playing);
        assert(m->Message(0, m->Close, handle, 0, 0) == playing);
        if (isInput(d)) assert(!header.dwBytesRecorded);

        before = eventCount;
        if (d == WK_AUDIO_MIDI_OUT) {
            pollResult = WK_AUDIO_IO_ERROR;
            closeResult = WK_AUDIO_BUSY;
            pumpStream(&streams[handle & 255]);
            assert(eventCount == before && header.dwFlags == (prepared | queued));
            assert(m->Message(0, m->Close, handle, 0, 0) == playing);
            closeResult = WK_AUDIO_OK;
            callbackAfterClose = TRUE;
            pumpStream(&streams[handle & 255]);
            callbackAfterClose = FALSE;
            pollResult = WK_AUDIO_OK;
        } else if (d == WK_AUDIO_WAVE_OUT) {
            pumpStream(&streams[handle & 255]);
        } else {
            cancelResult = WK_AUDIO_BUSY;
            assert(m->Message(0, m->Reset, handle, 0, 0) == MMSYSERR_ALLOCATED);
            assert(eventCount == before && header.dwFlags == (prepared | queued));
            cancelResult = WK_AUDIO_OK;
            if (d == WK_AUDIO_MIDI_IN) {
                cancelResult = WK_AUDIO_IO_ERROR;
                closeResult = WK_AUDIO_BUSY;
                assert(m->Message(0, m->Reset, handle, 0, 0) == MMSYSERR_ALLOCATED);
                assert(eventCount == before && header.dwFlags == (prepared | queued));
                cancelResult = closeResult = WK_AUDIO_OK;
                pumpStream(&streams[handle & 255]);
            } else assert(m->Message(0, m->Reset, handle, 0, 0) == MMSYSERR_NOERROR);
        }
        assert(eventCount == before + 1 && events[before].Message == finished[d]);
        assert(events[before].Value == (DWORD)&header && header.dwFlags == (prepared | 1));
        pumpStream(&streams[handle & 255]);
        assert(eventCount == before + 1);
        assert(m->Message(0, m->Close, handle, 0, 0) == MMSYSERR_NOERROR);
        assert(m->Message(0, m->Close, handle, 0, 0) == MMSYSERR_INVALHANDLE);
    }
}

static void waveConversion(void)
{
    WAVEFMT client = { 1, 1, 48000, 96000, 2, 16, 0 };
    WK_WAVE_OPEN16 wave = { 0, &client, 0, 0, 0, 17 };
    char samples[4096] = { 0 };
    WAVEHDR header = { samples, sizeof(samples), 0, WHDR_PREPARED };
    MMTIME time = { TIME_BYTES, { 0 } };
    DWORD handle;
    STREAM *s;
    unsigned before;

    assert(wodMessage(0, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    assert(wodMessage(0, 9, handle, (DWORD)&header, 0) == MMSYSERR_NOERROR);
    assert(s->Count > 1 && s->Head->Used == sizeof(samples));
    /* The drain ended in the buffer's own packet: nothing is held. */
    assert(!s->Convert.Drain && !s->Convert.Have);
    assert(wodMessage(0, 13, handle, (DWORD)&time, sizeof(time)) == MMSYSERR_NOERROR);
    assert(!time.u.cb);
    before = eventCount;
    pumpStream(s);
    assert(eventCount == before + 1 && events[before].Message == WOM_DONE);
    assert(wodMessage(0, 13, handle, (DWORD)&time, sizeof(time)) == MMSYSERR_NOERROR);
    assert(time.u.cb == sizeof(samples));
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);

    assert(widMessage(0, 52, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    header.dwFlags = WHDR_PREPARED;
    assert(widMessage(0, 56, handle, (DWORD)&header, 0) == MMSYSERR_NOERROR);
    assert(widMessage(0, 57, handle, 0, 0) == MMSYSERR_NOERROR);
    captureData = (const BYTE *)samples + 2048;
    captureBytes = 1024;
    pumpStream(s);
    assert(widMessage(0, 60, handle, (DWORD)&time, sizeof(time)) == MMSYSERR_NOERROR);
    assert(time.u.cb > 1024);
    captureBytes = 1024;
    pumpStream(s);
    before = eventCount;
    assert(widMessage(0, 58, handle, 0, 0) == MMSYSERR_NOERROR);
    assert(eventCount == before + 1 && events[before].Message == WIM_DATA);
    assert(header.dwBytesRecorded > 2048 && header.dwBytesRecorded < sizeof(samples));
    assert(widMessage(0, 53, handle, 0, 0) == MMSYSERR_NOERROR);
}

static WK_WAVE_OPEN16 pumpWave = { 0, &format, 0, 0, 0, 17 };
static DWORD otherHandle;
static LRESULT pumpOpen(DWORD *handle) { return wodMessage(0, 5, (DWORD)handle, (DWORD)&pumpWave, 0); }
static void otherOpens(void) { assert(pumpOpen(&otherHandle) == MMSYSERR_NOERROR); }

/* No free while an open waits in the driver. */
static void otherFrees(void) { assert(opening == 1 && !DriverProc(0, NULL, DRV_FREE, 0, 0) && loads == 1); }

/* The device goes while an open waits. */
static void otherDisables(void)
{
    assert(wodMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
}

static void pumpLoads(void)
{
    assert(DriverProc(0, NULL, DRV_LOAD, 0, 0));
    assert(wodMessage(0, DRVM_INIT, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
}

/* Closing the last stream does not wait for the pump, the next stream may
 * keep it, and a pump that never runs again holds the module, not Windows. */
static void pumpEnding(void)
{
    UINT made = pumpsMade;
    DWORD handle;
    assert(!task && !classes && !pinned && !handles);
    slowPump = TRUE;
    pumpLoads();
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && pumpsMade == made + 1 && taskStarted);
    ticks = 0;
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    assert(task && window && stopping && posted == 1 && !ticks);
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && pumpsMade == made + 1);
    pumpStep();
    assert(task && window && timerReady && !posted);        /* The stream that opened keeps it. */
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    /* Two opens wait for the pump that is ending: one new pump serves both. */
    pumpStep();
    assert(ending && task);
    betweenPumps = otherOpens;
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && !betweenPumps);
    assert(pumpsMade == made + 2 && handles == 2 && task && window && !opening);
    assert(wodMessage(0, 6, otherHandle, 0, 0) == MMSYSERR_NOERROR && !stopping && !posted);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR && stopping);
    /* An open from the pump itself does not wait for its own return. */
    pumpStep();
    assert(ending);
    inPump = TRUE;
    ticks = 0;
    assert(pumpOpen(&handle) == MMSYSERR_NOMEM && !ticks && !handles && !opening);
    inPump = FALSE;
    pumpStep();
    assert(!task);
    /* A pump without its timer ends: the open fails, once. */
    timerFails = TRUE;
    made = pumpsMade;
    assert(pumpOpen(&handle) == MMSYSERR_NOMEM && pumpsMade == made + 1 && !task && !handles);
    timerFails = FALSE;
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    pumpStep();
    betweenPumps = otherFrees;
    assert(ending && pumpOpen(&handle) == MMSYSERR_NOERROR && !betweenPumps);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    pumpStep();
    betweenPumps = otherDisables;
    assert(ending && pumpOpen(&handle) == MMSYSERR_NOTENABLED && !betweenPumps && !handles && task);
    duringOpen = otherDisables;             /* Or while its pin is made. */
    assert(pumpOpen(&handle) == MMSYSERR_NOTENABLED && !duringOpen && !handles);
    pumpStep();
    pumpStep();
    assert(!task && !posted);
    /* The close of a failed open wants for memory: its slot waits, no message
     * reaches it, and the next open closes the pin. */
    timerFails = TRUE;
    closeFails = 2;
    pinsClosed = 0;
    assert(pumpOpen(&handle) == MMSYSERR_NOMEM && !pinsClosed && streams[0].Orphan == 17 && streams[0].Busy);
    assert(wodMessage(0, 6, 0, 0, 0) == MMSYSERR_INVALHANDLE);
    timerFails = FALSE;
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && !pinsClosed && streams[0].Orphan && (handle & 255) == 1);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR && pinsClosed == 1);
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && pinsClosed == 2 && !(handle & 255) && !streams[0].Orphan);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    pumpStep();
    pumpStep();
    assert(!task);
    /* A pump that does not start: the open fails in time, and the pump goes
     * by itself once it runs. */
    stuckPump = TRUE;
    ticks = 0;
    assert(pumpOpen(&handle) == MMSYSERR_NOMEM && ticks <= PUMP_WAIT_MS + 100 && task && !handles && !opening);
    stuckPump = FALSE;
    pumpStep();
    assert(window && !stopping);
    /* A message that cannot be posted is asked for again by the timer. */
    postFails = TRUE;
    windowProc(window, WM_TIMER, 0, 0);
    assert(!stopping && !posted);
    postFails = FALSE;
    windowProc(window, WM_TIMER, 0, 0);
    windowProc(window, WM_TIMER, 0, 0);
    assert(stopping && posted == 1);
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0) && !task && !posted && !classes && !pinned);
    /* No pump without a reference to the module it runs in. */
    pumpLoads();
    loadFails = TRUE;
    made = pumpsMade;
    assert(pumpOpen(&handle) == MMSYSERR_NOMEM && pumpsMade == made && !task && !held && !handles);
    loadFails = FALSE;
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0) && !classes);
    /* A pump that never runs again: the module is held once, and given back
     * when the pump has gone. */
    pumpLoads();
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR && wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
    stuckPump = TRUE;
    ticks = 0;
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0) && ticks <= PUMP_WAIT_MS + 100);
    assert(task && classes == 1 && pinned == 1);
    pumpLoads();
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0) && task && classes == 1 && pinned == 1);
    pumpLoads();
    stuckPump = FALSE;
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0) && !task && !classes && !pinned && !held);
    /* A stream the pump never leaves is not waited for without end, and the
     * driver is not freed in the callback of the last close. */
    pumpLoads();
    assert(pumpOpen(&handle) == MMSYSERR_NOERROR);
    stuckPump = TRUE;
    streams[handle & 255].Busy = streams[handle & 255].PumpWaiting = TRUE;
    ticks = 0;
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_ALLOCATED && ticks <= PUMP_WAIT_MS + 100);
    streams[handle & 255].Busy = streams[handle & 255].PumpWaiting = stuckPump = FALSE;
    freeOnClose = TRUE;
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR && !freeOnClose);
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0) && !task && !classes && !pinned);
    slowPump = FALSE;
}

static DWORD bytePosition(DWORD handle)
{
    MMTIME time = { TIME_BYTES, { 0 } };
    assert(wodMessage(0, 13, handle, (DWORD)&time, sizeof(time)) == MMSYSERR_NOERROR);
    return time.u.cb;
}

static short playedSample(unsigned frame)
{
    return (short)(played[2 * frame] | (played[2 * frame + 1] << 8));
}

/* Record 0181, section 4.5: a buffer whose conversion (48,000 to 44,100 Hz)
 * fills the eight packets exactly holds its last frame; the drain plays it
 * in a ninth packet, which alone carries that frame's bytes and returns the
 * header. 7,681 frames give 7,056 output frames before the last frame's
 * interval, eight packets of 882, and one in it. */
static void finalFrame(void)
{
    static short samples[7681];
    WAVEFMT client = { 1, 1, 48000, 96000, 2, 16, 0 };
    WK_WAVE_OPEN16 wave = { 0, &client, 0, 0, 0, 17 };
    WAVEHDR header = { (char *)samples, sizeof(samples), 0, WHDR_PREPARED };
    DWORD handle;
    STREAM *s;
    unsigned before, i;
    for (i = 0; i < 7681; ++i) samples[i] = (short)(i * 5 - 18000);
    playedBytes = 0;
    assert(wodMessage(0, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    assert(wodMessage(0, 9, handle, (DWORD)&header, 0) == MMSYSERR_NOERROR);
    assert(s->Count == PACKETS && playedBytes == PACKETS * 1764u);
    assert(s->Head->Used == s->Head->Length && s->Convert.Drain && WkPcmHeld(&s->Convert) == 1);
    before = eventCount;
    pumpStream(s);
    /* The eight packets carry all but the held frame; the header waits. */
    assert(eventCount == before && bytePosition(handle) == 15360);
    assert(s->Count == 1 && playedBytes == PACKETS * 1764u + 2 && playedSample(7056) == samples[7680]);
    assert(!s->Convert.Drain && !s->Convert.Have);
    pumpStream(s);
    assert(eventCount == before + 1 && events[before].Message == WOM_DONE);
    assert(bytePosition(handle) == sizeof(samples));
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
}

/* Two buffers queued while paused: the first's last frame is held, so its
 * header returns with the second's first packet, which plays that frame;
 * the second's held frames are drained into a third packet. 961 frames
 * give 882 output frames before the first's last frame. */
static void heldHeader(void)
{
    static short samples[2][961];
    WAVEFMT client = { 1, 1, 48000, 96000, 2, 16, 0 };
    WK_WAVE_OPEN16 wave = { 0, &client, 0, 0, 0, 17 };
    WAVEHDR headers[2] = { { (char *)samples[0], sizeof(samples[0]), 0, WHDR_PREPARED },
                           { (char *)samples[1], sizeof(samples[1]), 0, WHDR_PREPARED } };
    DWORD handle;
    STREAM *s;
    unsigned before, i;
    for (i = 0; i < 961; ++i) {
        samples[0][i] = (short)(i * 30 - 15000);
        samples[1][i] = (short)(14000 - i * 30);
    }
    playedBytes = 0;
    assert(wodMessage(0, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    assert(wodMessage(0, 10, handle, 0, 0) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 9, handle, (DWORD)&headers[0], 0) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 9, handle, (DWORD)&headers[1], 0) == MMSYSERR_NOERROR);
    assert(!s->Count);
    assert(wodMessage(0, 11, handle, 0, 0) == MMSYSERR_NOERROR);
    /* ceil(1922 * 44100 / 48000) frames in all. */
    assert(s->Count == 3 && playedBytes == 1766u * 2);
    assert(playedSample(882) == samples[0][960] && playedSample(1765) == samples[1][960]);
    before = eventCount;
    pollBudget = 1;
    pumpStream(s);
    assert(eventCount == before && bytePosition(handle) == 1920);
    pollBudget = 1;
    pumpStream(s);
    assert(eventCount == before + 1 && events[before].Value == (DWORD)&headers[0]);
    assert(bytePosition(handle) == 3840);
    pollBudget = 1;
    pumpStream(s);
    assert(eventCount == before + 2 && events[before + 1].Value == (DWORD)&headers[1]);
    assert(bytePosition(handle) == 3844);
    pollBudget = -1;
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
}

/* 192,000 to 44,100 Hz: a two-frame buffer gives one output frame, and a
 * one-frame buffer after it none (its frame holds no output position, and
 * the drain has nothing to write): its bytes count, and its header returns,
 * only when the packet before it has played. */
static void emptyPacket(void)
{
    static short samples[2][2] = { { 1000, 2000 }, { 3000, 0 } };
    WAVEFMT client = { 1, 1, 192000, 384000, 2, 16, 0 };
    WK_WAVE_OPEN16 wave = { 0, &client, 0, 0, 0, 17 };
    WAVEHDR headers[2] = { { (char *)samples[0], 4, 0, WHDR_PREPARED },
                           { (char *)samples[1], 2, 0, WHDR_PREPARED } };
    DWORD handle;
    STREAM *s;
    unsigned before;
    playedBytes = 0;
    assert(wodMessage(0, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    assert(wodMessage(0, 10, handle, 0, 0) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 9, handle, (DWORD)&headers[0], 0) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 9, handle, (DWORD)&headers[1], 0) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 11, handle, 0, 0) == MMSYSERR_NOERROR);
    assert(s->Count == 1 && playedBytes == 2 && playedSample(0) == 1000);
    assert(bytePosition(handle) == 0 && s->Packets[s->First].Bytes == 6);
    before = eventCount;
    pumpStream(s);
    assert(eventCount == before + 2 && events[before].Value == (DWORD)&headers[0] &&
           events[before + 1].Value == (DWORD)&headers[1]);
    assert(bytePosition(handle) == 6 && !s->Convert.Drain && !s->Convert.Have);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
}

/* A reset returns the buffers and restarts the byte counts, so a buffer
 * written after it returns when its own bytes have played. */
static void resetCounts(void)
{
    WK_WAVE_OPEN16 wave = { 0, &format, 0, 0, 0, 17 };
    static short samples[256];
    WAVEHDR header = { (char *)samples, sizeof(samples), 0, WHDR_PREPARED };
    DWORD handle;
    unsigned before, pass;
    assert(wodMessage(0, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    for (pass = 0; pass < 2; ++pass) {
        header.dwFlags = WHDR_PREPARED;
        before = eventCount;
        assert(wodMessage(0, 9, handle, (DWORD)&header, 0) == MMSYSERR_NOERROR);
        assert(streams[handle & 255].Count);
        if (!pass) assert(wodMessage(0, 12, handle, 0, 0) == MMSYSERR_NOERROR);
        else pumpStream(&streams[handle & 255]);
        assert(eventCount == before + 1 && events[before].Value == (DWORD)&header);
        assert(bytePosition(handle) == (pass ? sizeof(samples) : 0));
    }
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
}

static void pumpContention(void)
{
    WK_WAVE_OPEN16 wave = { 0, &format, 0, 0, 0, 17 };
    DWORD handle;
    STREAM *s;
    assert(wodMessage(0, 5, (DWORD)&handle, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    s->Busy = s->PumpWaiting = TRUE;
    assert(wodMessage(0, 12, handle, 0, 0) == MMSYSERR_ALLOCATED);
    waitingStream = s;
    assert(wodMessage(0, 12, handle, 0, 0) == MMSYSERR_NOERROR && !waitingStream);
    assert(wodMessage(0, 6, handle, 0, 0) == MMSYSERR_NOERROR);
}

static void interruptedSysEx(void)
{
    static const BYTE partial[] = { 0xf0, 1, 2 };
    WK_MIDI_OPEN16 midi = { 0, 0, 0, 0, 17 };
    char data[8], spare[8];
    WAVEHDR first = { data, sizeof(data), 0, MHDR_PREPARED };
    WAVEHDR second = { spare, sizeof(spare), 0, MHDR_PREPARED };
    DWORD handle;
    unsigned action, before;
    for (action = 61; action <= 62; ++action) {
        assert(midMessage(0, 55, (DWORD)&handle, (DWORD)&midi, 0) == MMSYSERR_NOERROR);
        assert(midMessage(0, 59, handle, (DWORD)&first, 0) == MMSYSERR_NOERROR);
        assert(midMessage(0, 59, handle, (DWORD)&second, 0) == MMSYSERR_NOERROR);
        assert(midMessage(0, 60, handle, 0, 0) == MMSYSERR_NOERROR);
        captureData = partial;
        captureBytes = sizeof(partial);
        captureTime = 31;
        pumpStream(&streams[handle & 255]);
        before = eventCount;
        assert(midMessage(0, action, handle, 0, 0) == MMSYSERR_NOERROR);
        assert(first.dwBytesRecorded == sizeof(partial) && !memcmp(data, partial, sizeof(partial)));
        assert(events[before].Message == MIM_LONGERROR && events[before].Time == 31);
        assert(events[before].Value == (DWORD)&first);
        if (action == 61) {
            assert(eventCount == before + 1 && (second.dwFlags & MHDR_INQUEUE));
            assert(midMessage(0, 62, handle, 0, 0) == MMSYSERR_NOERROR);
        }
        assert(eventCount == before + 2 && events[before + 1].Message == MIM_LONGDATA);
        assert(events[before + 1].Value == (DWORD)&second && !second.dwBytesRecorded);
        assert(midMessage(0, 56, handle, 0, 0) == MMSYSERR_NOERROR);
    }
}

static void timestamps(void)
{
    static const BYTE first[] = { 0x90, 60 }, second[] = { 0xf8, 127, 61 }, third[] = { 0 };
    WK_MIDI_OPEN16 midi = { 0, 0, 0, 0, 17 };
    DWORD handle;
    STREAM *s;
    unsigned before;
    assert(midMessage(0, 55, (DWORD)&handle, (DWORD)&midi, 0) == MMSYSERR_NOERROR);
    s = &streams[handle & 255];
    stateResult = WK_AUDIO_BUSY;
    assert(midMessage(0, 60, handle, 0, 0) == MMSYSERR_ALLOCATED && !s->Running);
    stateResult = WK_AUDIO_OK;
    assert(midMessage(0, 60, handle, 0, 0) == MMSYSERR_NOERROR);
    before = eventCount;
    captureData = first; captureBytes = sizeof(first); captureTime = 10;
    pumpStream(s);
    assert(eventCount == before);
    captureData = second; captureBytes = sizeof(second); captureTime = 19;
    pumpStream(s);
    assert(eventCount == before + 2);
    assert(events[before].Message == MIM_DATA && events[before].Value == 0xf8 && events[before].Time == 19);
    assert(events[before + 1].Value == 0x7f3c90 && events[before + 1].Time == 10);
    captureData = third; captureBytes = sizeof(third); captureTime = 23;
    pumpStream(s);
    assert(eventCount == before + 3);
    assert(events[before + 2].Value == 0x003d90 && events[before + 2].Time == 19);
    closeResult = WK_AUDIO_BUSY;
    assert(midMessage(0, 56, handle, 0, 0) == MMSYSERR_ALLOCATED && s->Id);
    closeResult = WK_AUDIO_OK;
    assert(midMessage(0, 56, handle, 0, 0) == MMSYSERR_NOERROR);
}

static void simultaneous(void)
{
    WK_WAVE_OPEN16 wave = { 0, &format, 0, 0, 0, 17 };
    DWORD older;
    assert(wodMessage(0, 5, (DWORD)&older, (DWORD)&wave, 0) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_INIT, 0, 0, 18) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 18) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 3, 0, 17, 0) == 2 && wodMessage(0, 3, 0, 18, 0) == 1);
    assert(wodMessage(0, DRVM_DISABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_EXIT, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(direction(WK_AUDIO_WAVE_OUT, 17)->Handles == 1);
    assert(wodMessage(0, 3, 0, 17, 0) == 0 && wodMessage(0, 3, 0, 18, 0) == 1);
    assert(wodMessage(0, 6, older, 0, 0) == MMSYSERR_NOERROR);
    assert(!direction(WK_AUDIO_WAVE_OUT, 17) && wodMessage(0, 3, 0, 18, 0) == 1);
    assert(wodMessage(0, DRVM_INIT, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(wodMessage(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    assert(wodMessage(0, 3, 0, 17, 0) == 2);
}

#include "winmm95_mix.h"

void WkWinmm95Win16Test(void)
{
    unsigned d;
    assert(DriverProc(0, NULL, DRV_LOAD, 0, 0));
    assert(DriverProc(0, NULL, DRV_LOAD, 0, 0));
    for (d = 0; d < WK_AUDIO_DIRECTIONS; ++d) {
        assert(messages[d].Message(0, DRVM_INIT, 0, 0, 17) == MMSYSERR_NOERROR);
        if (d != WK_AUDIO_WAVE_IN)
            assert(messages[d].Message(0, DRVM_ENABLE, 0, 0, 17) == MMSYSERR_NOERROR);
    }
    capsAndOpen();
    headers();
    waveConversion();
    finalFrame();
    heldHeader();
    emptyPacket();
    resetCounts();
    timestamps();
    interruptedSysEx();
    pumpContention();
    simultaneous();
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0));
    assert(direction(WK_AUDIO_WAVE_OUT, 17)->Frozen);
    task = &task;
    window = &window;
    freeYield = TRUE;
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0));
    assert(!allocations && !handles && !task && !freeYield);
    /* A pump that ended with its session is not waited for. */
    assert(DriverProc(0, NULL, DRV_LOAD, 0, 0));
    task = &task;
    window = &window;
    taskGone = TRUE;
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0));
    assert(!task && !window);
    taskGone = FALSE;
    pumpEnding();
    assert(DriverProc(0, NULL, DRV_LOAD, 0, 0));
    eventCount = 0;
    mixing();
    appTask = TRUE;
    assert(DriverProc(0, NULL, DRV_FREE, 0, 0));
    appTask = FALSE;
    assert(!allocations && !handles);
}
