/* WDMWAV16.DRV, the Windows 95 WinMM client of WDMKIT (record 0049).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wk_audio.h"
#ifdef WK_WINMM16_HOST_TEST
#include "../qa/winmm95_win16.h"
#else
#include "winmm16.h"
#include <i86.h>
#endif
#include "midibytes.h"
#include "wavepos.h"
#include <string.h>

#define STREAMS 24
#define PACKETS 8
#define WAVE_PACKET_MS 20
#define MIDI_BYTES 512
#define CAPS_MANUFACTURER 0xffff  /* Same unregistered ID as WDMWAVE. */
#define CAPS_PRODUCT 1

typedef struct {
    WK_AUDIO_REQUEST R;
    BYTE Data[WK_AUDIO_MAX_DATA];
} IO;

typedef struct buffer {
    struct buffer *Next;
    LPVOID Header;
    LPBYTE Data;
    DWORD Length, Used;
    unsigned Pending;
    BYTE Short[3];
} BUFFER;

typedef struct {
    BUFFER *Buffer;
    DWORD Number, Bytes;
} PACKET;

typedef struct direction {
    struct direction *Next;
    WK_AUDIO_PIN *Pins;
    DWORD Devnode, Epoch;
    UINT Number, Count, Handles, Readers;
    BOOL Frozen, Enabled, Exiting;
} DIRECTION;

typedef struct {
    DWORD Id, Direction, Callback, Instance, Serial, HandleId;
    DIRECTION *Presentation;
    HANDLE Device;
    UINT Flags;
    BOOL Live, Running, Busy, Draining, Failed, PumpWaiting;
    WAVEFMT Client, Pin;
    RESAMPLER Convert;
    WK_WAVE_POSITION Position;
    IO *Io;
    BUFFER *Head, *Tail;
    PACKET Packets[PACKETS];
    UINT First, Count;
    WK_MIDI_BYTES Midi;
    BYTE Notes[16][16];
    DWORD SysExTime;
} STREAM;

enum { MSG_OTHER, MSG_COUNT, MSG_CAPS, MSG_OPEN, MSG_CLOSE, MSG_ADD,
       MSG_DATA, MSG_START, MSG_STOP, MSG_PAUSE, MSG_RESET, MSG_POSITION };

static const BYTE waveOutMessages[] = {
    MSG_COUNT, MSG_CAPS, MSG_OPEN, MSG_CLOSE, MSG_OTHER, MSG_OTHER, MSG_ADD,
    MSG_PAUSE, MSG_START, MSG_RESET, MSG_POSITION
};
static const BYTE waveInMessages[] = {
    MSG_COUNT, MSG_CAPS, MSG_OPEN, MSG_CLOSE, MSG_OTHER, MSG_OTHER, MSG_ADD,
    MSG_START, MSG_STOP, MSG_RESET, MSG_POSITION
};
static const BYTE midiOutMessages[] = {
    MSG_COUNT, MSG_CAPS, MSG_OPEN, MSG_CLOSE, MSG_OTHER, MSG_OTHER, MSG_DATA, MSG_ADD, MSG_RESET
};
static const BYTE midiInMessages[] = {
    MSG_COUNT, MSG_CAPS, MSG_OPEN, MSG_CLOSE, MSG_OTHER, MSG_OTHER, MSG_ADD,
    MSG_START, MSG_STOP, MSG_RESET
};
static const UINT opened[] = { WOM_OPEN, WIM_OPEN, MOM_OPEN, MIM_OPEN };
static const UINT closed[] = { WOM_CLOSE, WIM_CLOSE, MOM_CLOSE, MIM_CLOSE };
static const UINT finished[] = { WOM_DONE, WIM_DATA, MOM_DONE, MIM_LONGDATA };

static char windowClass[] = "WkHostedAudioPump";
static STREAM streams[STREAMS];
static DIRECTION *directions;
static HINSTANCE instance;
static HTASK task;
static HWND window;
static UINT loads, handles;
static BOOL freeing;
static BOOL taskStarted, timerReady, pumping;
#ifndef WK_WINMM16_HOST_TEST
static BOOL mediaRemoving;
#endif
static DWORD nextSerial;

static BOOL isMidi(UINT d) { return d >= WK_AUDIO_MIDI_OUT; }
static BOOL isInput(UINT d) { return (d & 1) != 0; }

static void *allocate(UINT bytes)
{
    return GlobalLock(GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, bytes));
}

static void release(void *p)
{
    if (p) GlobalFree((HGLOBAL)FP_SEG(p));
}

#ifndef WK_WINMM16_HOST_TEST
typedef void (FAR *PM_ENTRY)(void);

static UINT pm(UINT code, WK_AUDIO_REQUEST *r)
{
    volatile PM_ENTRY entry = NULL;
    volatile UINT result = 0;
    _asm {
        push bx
        push di
        push es
        mov ax, 1684h
        mov bx, WK_VXD_ID
        xor di, di
        mov es, di
        int 2fh
        mov word ptr entry, di
        mov word ptr entry+2, es
        pop es
        pop di
        pop bx
    }
    if (!entry) return code == WK_VXD_AUDIO_VERSION ? 0 : WK_AUDIO_UNAVAILABLE;
    _asm {
        push si
        push ds
        mov ax, code
        lds si, r
        ; Address the entry pointer through SS.
        call dword ptr entry
        pop ds
        pop si
        mov result, ax
    }
    return result;
}

/* Windows 95 DDK INC16/SETUPX.H: DEVICE_INFO through szRegSubkey,
 * DiGetClassDevs, DiDestroyDeviceInfoList and DiCallClassInstaller. */
#pragma pack(push, 1)
typedef struct setupDevice {
    UINT Size;
    struct setupDevice FAR *Next;
    char Description[256];
    DWORD Devnode, Registry;
    char Key[256];
} SETUP_DEVICE;
#pragma pack(pop)

typedef UINT (FAR PASCAL *GET_CLASS_DEVICES)(SETUP_DEVICE FAR * FAR *, LPCSTR, HWND, int);
typedef UINT (FAR PASCAL *DESTROY_DEVICE_LIST)(SETUP_DEVICE FAR *);
typedef UINT (FAR PASCAL *CALL_CLASS_INSTALLER)(UINT, SETUP_DEVICE FAR *);

void CALLBACK __loadds RemoveMedia(HWND owner, HINSTANCE module, LPSTR arg, int show)
{
    static const char prefix[] = "Enum\\ROOT\\WDMWINMM\\";
    char key[sizeof(prefix) + 4];
    SETUP_DEVICE FAR *list = NULL, FAR *device;
    HINSTANCE setup;
    GET_CLASS_DEVICES getDevices;
    DESTROY_DEVICE_LIST destroyList;
    CALL_CLASS_INSTALLER install;
    UINT i;
    (void)module;
    (void)show;
    if (arg && !lstrcmpi(arg, "RETIRE")) {
        WK_AUDIO_REQUEST r;
        memset(&r, 0, sizeof(r));
        r.Header.Version = WK_AUDIO_VERSION;
        r.Header.Size = sizeof(r);
        pm(WK_VXD_AUDIO_RETIRE, &r);
        return;
    }
    if (!arg || handles || mediaRemoving) return;
    memcpy(key, prefix, sizeof(prefix) - 1);
    for (i = 0; i < 4; ++i) {
        if (arg[i] < '0' || arg[i] > '9') return;
        key[sizeof(prefix) - 1 + i] = arg[i];
    }
    if (arg[i]) return;
    key[sizeof(key) - 1] = 0;
    setup = LoadLibrary("SETUPX.DLL");
    if ((UINT)setup < 32) return;
    getDevices = (GET_CLASS_DEVICES)GetProcAddress(setup, "DIGETCLASSDEVS");
    destroyList = (DESTROY_DEVICE_LIST)GetProcAddress(setup, "DIDESTROYDEVICEINFOLIST");
    install = (CALL_CLASS_INSTALLER)GetProcAddress(setup, "DICALLCLASSINSTALLER");
    mediaRemoving = TRUE;
    if (getDevices && destroyList && install && !getDevices(&list, "MEDIA", owner, 0)) {
        for (device = list; device; device = device->Next) {
            if (device->Size >= sizeof(*device) && !lstrcmpi(device->Key, key)) {
                if (!handles) install(5, device); /* DIF_REMOVE */
                break;
            }
        }
    }
    if (list && destroyList) destroyList(list);
    FreeLibrary(setup);
    mediaRemoving = FALSE;
}
#endif

static void request(WK_AUDIO_REQUEST *r, UINT direction, UINT bytes)
{
    memset(r, 0, sizeof(*r));
    r->Header.Version = WK_AUDIO_VERSION;
    r->Header.Size = sizeof(*r) + bytes;
    r->Direction = direction;
    r->Offset = bytes ? sizeof(*r) : 0;
    r->Length = bytes;
}

static UINT status(UINT answer)
{
    switch (answer) {
    case WK_AUDIO_OK: return MMSYSERR_NOERROR;
    case WK_AUDIO_STALE: case WK_AUDIO_UNAVAILABLE: return MMSYSERR_NOTENABLED;
    case WK_AUDIO_INVALID: return MMSYSERR_INVALPARAM;
    case WK_AUDIO_BAD_FORMAT: return WAVERR_BADFORMAT;
    case WK_AUDIO_NO_MEMORY: return MMSYSERR_NOMEM;
    case WK_AUDIO_BUSY: return MMSYSERR_ALLOCATED;
    default: return MMSYSERR_ERROR;
    }
}

static UINT streamPm(STREAM *s, UINT operation, WK_AUDIO_REQUEST *r)
{
    UINT answer;
    r->Devnode = s->Presentation->Devnode;
    s->PumpWaiting = task && GetCurrentTask() == task;
    answer = pm(operation, r);
    s->PumpWaiting = FALSE;
    return answer;
}

static UINT control(STREAM *s, UINT operation, UINT state)
{
    WK_AUDIO_REQUEST r;
    request(&r, (UINT)s->Direction, 0);
    r.Stream = s->Id;
    r.State = state;
    return streamPm(s, operation, &r);
}

static void notify(const STREAM *s, UINT message, DWORD p1, DWORD p2)
{
    DriverCallback(s->Callback, s->Flags, s->Device, message, s->Instance, p1, p2);
}

static DWORD *flags(UINT d, LPVOID header)
{
    return isMidi(d) ? &((LPMIDIHDR)header)->dwFlags : &((LPWAVEHDR)header)->dwFlags;
}

static void finish(STREAM *s, UINT message, DWORD time)
{
    BUFFER *b = s->Head;
    LPVOID h = b->Header;
    UINT d = (UINT)s->Direction;
    s->Head = b->Next;
    if (!s->Head) s->Tail = NULL;
    if (h) {
        DWORD *f = flags(d, h);
        *f &= ~(DWORD)(isMidi(d) ? MHDR_INQUEUE : WHDR_INQUEUE);
        *f |= isMidi(d) ? MHDR_DONE : WHDR_DONE;
        if (isInput(d)) {
            if (isMidi(d)) ((LPMIDIHDR)h)->dwBytesRecorded = b->Used;
            else ((LPWAVEHDR)h)->dwBytesRecorded = b->Used;
        }
    }
    release(b);
    if (h) notify(s, message, (DWORD)h, time);
}

static void resetConverter(STREAM *s)
{
    if (isInput((UINT)s->Direction)) WkPcmReset(&s->Convert, s->Pin.nSamplesPerSec, s->Client.nSamplesPerSec);
    else WkPcmReset(&s->Convert, s->Client.nSamplesPerSec, s->Pin.nSamplesPerSec);
}

static void track(STREAM *s, const BYTE *data, UINT bytes)
{
    WK_MIDI_BYTES *m = &s->Midi;
    while (bytes--) {
        BYTE byte = *data++;
        if (byte >= 0xf8) continue;
        if (byte == 0xf0) { memset(m, 0, sizeof(*m)); m->SysEx = TRUE; continue; }
        if (m->SysEx && byte < 0x80) continue;
        m->SysEx = FALSE;
        if (WkMidiByte(m, byte, 0) == WK_MIDI_SHORT) {
            UINT channel = (UINT)m->Message & 15;
            UINT type = (UINT)m->Message & 0xf0;
            UINT note = (UINT)(m->Message >> 8) & 127;
            BYTE mask = (BYTE)(1 << (note & 7));
            BYTE *bits = &s->Notes[channel][note >> 3];
            if (type == 0x80 || (type == 0x90 && !(m->Message >> 16))) *bits &= (BYTE)~mask;
            else if (type == 0x90) *bits |= mask;
        }
    }
}

static UINT queue(STREAM *s, IO *io, UINT bytes, BUFFER *b, DWORD consumed)
{
    UINT result;
    PACKET *p;
    request(&io->R, (UINT)s->Direction, bytes);
    io->R.Stream = s->Id;
    if (++s->Serial == 0) ++s->Serial;
    io->R.Packet = s->Serial;
    result = streamPm(s, WK_VXD_AUDIO_QUEUE, &io->R);
    if (result != WK_AUDIO_OK) return result;
    p = &s->Packets[(s->First + s->Count++) % PACKETS];
    p->Number = io->R.Packet;
    p->Buffer = b;
    p->Bytes = consumed;
    if (b) ++b->Pending;
    return result;
}

static void captureMidi(STREAM *s, const BYTE *bytes, UINT count, DWORD time)
{
    WK_MIDI_BYTES *m = &s->Midi;
    while (count--) {
        BYTE b = *bytes++;
        unsigned result;
        if (b >= 0xf8) {
            notify(s, WkMidiLength(b) ? MIM_DATA : MIM_ERROR, b, time);
            continue;
        }
        if (m->SysEx && b >= 0x80 && b != 0xf7) {
            if (s->Head && s->Head->Used) finish(s, MIM_LONGERROR, s->SysExTime);
            m->SysEx = FALSE;
        }
        if (b == 0xf0) {
            if (m->Have) notify(s, MIM_ERROR, m->Message, m->Time);
            memset(m, 0, sizeof(*m));
            m->SysEx = TRUE;
            s->SysExTime = time;
        }
        if (m->SysEx) {
            BUFFER *head = s->Head;
            if (!head) m->Discard = TRUE;
            if (!m->Discard) {
                head->Data[head->Used++] = b;
                if (b == 0xf7 || head->Used == head->Length) finish(s, MIM_LONGDATA, s->SysExTime);
            }
            if (b == 0xf7) m->SysEx = m->Discard = FALSE;
            continue;
        }
        if (m->Have && (b & 0x80)) notify(s, MIM_ERROR, m->Message, m->Time);
        result = WkMidiByte(m, b, time);
        if (result != WK_MIDI_NONE)
            notify(s, result == WK_MIDI_SHORT ? MIM_DATA : MIM_ERROR, m->Message, m->Time);
    }
}

static void captureWave(STREAM *s, const BYTE *data, DWORD bytes)
{
    while (s->Head) {
        BUFFER *head = s->Head;
        WK_PCM_U32 used = bytes, made;
        DWORD room = head->Length - head->Used;
        if (s->Pin.nSamplesPerSec == s->Client.nSamplesPerSec &&
            s->Pin.nChannels == s->Client.nChannels && s->Pin.wBitsPerSample == s->Client.wBitsPerSample) {
            made = used = bytes < room ? bytes : room;
            memcpy(head->Data + head->Used, data, (UINT)made);
        } else {
            made = WkPcmConvert(&s->Convert, data, &used, &s->Pin, head->Data + head->Used,
                                room, &s->Client, 0xffffffffUL);
        }
        WkWaveAdd(&s->Position, made);
        head->Used += made;
        data += used;
        bytes -= used;
        if (head->Used == head->Length) finish(s, WIM_DATA, 0);
        if (!used && !made) break;
    }
}

static UINT retire(STREAM *s)
{
    IO *io = s->Io;
    UINT d = (UINT)s->Direction, answer;
    PACKET *p = &s->Packets[s->First];
    request(&io->R, d, isInput(d) ? WK_AUDIO_MAX_DATA : 0);
    io->R.Stream = s->Id;
    answer = streamPm(s, WK_VXD_AUDIO_POLL, &io->R);
    if (answer != WK_AUDIO_OK) return answer;
    if (io->R.Packet) {
        if (io->R.Packet != p->Number) return WK_AUDIO_IO_ERROR;
        if (p->Buffer) --p->Buffer->Pending;
        if (!isInput(d) && !isMidi(d)) WkWaveAdd(&s->Position, p->Bytes);
        s->First = (s->First + 1) % PACKETS;
        --s->Count;
    }
    if (d == WK_AUDIO_MIDI_IN) captureMidi(s, io->Data, (UINT)io->R.Length, io->R.TimeMs);
    else if (d == WK_AUDIO_WAVE_IN) captureWave(s, io->Data, io->R.Length);
    return WK_AUDIO_OK;
}

static UINT wavePacketBytes(const STREAM *s)
{
    DWORD frames = (s->Pin.nSamplesPerSec * WAVE_PACKET_MS) / 1000;
    DWORD limit = WK_AUDIO_MAX_DATA / s->Pin.nBlockAlign;
    if (frames > limit) frames = limit;
    return (UINT)(frames * s->Pin.nBlockAlign);
}

static UINT render(STREAM *s)
{
    UINT d = (UINT)s->Direction;
    BUFFER *b;
    IO *io = s->Io;
    BOOL midi = isMidi(d);
    UINT packetBytes = midi ? MIDI_BYTES : wavePacketBytes(s);
    for (b = s->Head; b && b->Used == b->Length; b = b->Next) ;
    while (b && s->Count < PACKETS) {
        WK_PCM_U32 used = b->Length - b->Used;
        UINT made, answer;
        RESAMPLER before = s->Convert;
        if (midi) {
            if (used > MIDI_BYTES) used = MIDI_BYTES;
            made = (UINT)used;
            memcpy(io->Data, b->Data + b->Used, made);
        } else if (s->Client.nSamplesPerSec == s->Pin.nSamplesPerSec &&
                   s->Client.nChannels == s->Pin.nChannels && s->Client.wBitsPerSample == s->Pin.wBitsPerSample) {
            if (used > packetBytes) used = packetBytes;
            made = (UINT)used;
            memcpy(io->Data, b->Data + b->Used, made);
        } else {
            made = (UINT)WkPcmConvert(&s->Convert, b->Data + b->Used, &used, &s->Client,
                                      io->Data, packetBytes, &s->Pin, 0xffffffffUL);
            if (!made && used && !b->Next) {
                WK_PCM_U32 end = s->Client.nBlockAlign;
                /* Supply the endpoint of the last interpolation interval. */
                made = (UINT)WkPcmConvert(&s->Convert, b->Data + b->Length - end, &end, &s->Client,
                                          io->Data, s->Pin.nBlockAlign, &s->Pin, 0xffffffffUL);
            }
        }
        if (made) {
            answer = queue(s, io, made, b, used);
            if (answer != WK_AUDIO_OK) { s->Convert = before; return answer; }
            if (midi) track(s, io->Data, made);
        } else WkWaveAdd(&s->Position, used);
        b->Used += used;
        if (b->Used == b->Length) b = b->Next;
        else if (!used && !made) break;
    }
    return WK_AUDIO_OK;
}

static VOID resetNotes(STREAM *s)
{
    UINT channel, note, used = 0;
    BYTE *data = s->Io->Data;
    for (channel = 0; channel < 16; ++channel) {
        for (note = 0; note < 128; ++note) {
            if (!(s->Notes[channel][note >> 3] & (1 << (note & 7)))) continue;
            data[used++] = (BYTE)(0x80 | channel);
            data[used++] = (BYTE)note;
            data[used++] = 0;
        }
        data[used++] = (BYTE)(0xb0 | channel);
        data[used++] = 0x40;
        data[used++] = 0;
    }
    memset(s->Notes, 0, sizeof(s->Notes));
    queue(s, s->Io, used, NULL, 0);
}

static UINT cancel(STREAM *s, BOOL all, BOOL resume)
{
    UINT d = (UINT)s->Direction, answer;
    answer = s->Live ? control(s, WK_VXD_AUDIO_CANCEL, 0) : WK_AUDIO_STALE;
    if (answer == WK_AUDIO_BUSY) return status(answer);
    if (answer != WK_AUDIO_OK && answer != WK_AUDIO_STALE && answer != WK_AUDIO_UNAVAILABLE) {
        UINT closeResult = control(s, WK_VXD_AUDIO_CLOSE, 0);
        if (closeResult != WK_AUDIO_OK && closeResult != WK_AUDIO_STALE &&
            closeResult != WK_AUDIO_UNAVAILABLE) {
            s->Failed = TRUE;
            return status(closeResult);
        }
    }
    s->Running = FALSE;
    s->Draining = TRUE;
    if (answer != WK_AUDIO_OK) {
        s->Live = FALSE;
        all = TRUE;
        resume = FALSE;
    }
    s->First = s->Count = 0;
    if (!isMidi(d)) resetConverter(s);
    if (all) memset(&s->Position, 0, sizeof(s->Position));
    if (isInput(d) && s->Head && s->Head->Used)
        finish(s, d == WK_AUDIO_MIDI_IN ? MIM_LONGERROR : finished[d], s->SysExTime);
    while (all && s->Head) finish(s, finished[d], 0);
    memset(&s->Midi, 0, sizeof(s->Midi));
    if (resume && !s->Failed) {
        UINT run = control(s, WK_VXD_AUDIO_STATE, WK_AUDIO_RUN);
        if (run == WK_AUDIO_OK) {
            s->Running = TRUE;
            if (d == WK_AUDIO_MIDI_OUT) resetNotes(s);
        } else answer = run;
    }
    s->Draining = FALSE;
    return status(answer);
}

static void pumpStream(STREAM *s)
{
    UINT answer = WK_AUDIO_OK, d = (UINT)s->Direction, n;
    if (!s->Id || !s->Live || s->Busy) return;
    s->Busy = TRUE;
    if (!s->Presentation->Enabled) {
        if (s->Running || s->Head || s->Count) cancel(s, TRUE, FALSE);
        s->Busy = FALSE;
        return;
    }
    if (!s->Failed) {
        for (n = 0; s->Count && n < 64; ++n) {
            answer = retire(s);
            if (answer != WK_AUDIO_OK) break;
        }
        if (!isInput(d))
            while (s->Head && s->Head->Used == s->Head->Length && !s->Head->Pending)
                finish(s, finished[d], 0);
        if (answer == WK_AUDIO_OK || answer == WK_AUDIO_EMPTY || answer == WK_AUDIO_BUSY) {
            if (s->Running) {
                if (isInput(d)) {
                    while (s->Count < PACKETS) {
                        answer = queue(s, s->Io, isMidi(d) ? MIDI_BYTES : wavePacketBytes(s), NULL, 0);
                        if (answer != WK_AUDIO_OK) break;
                    }
                } else answer = render(s);
            }
        }
        s->Failed = answer == WK_AUDIO_IO_ERROR || answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE;
    }
    if (s->Failed) {
        /* BUSY leaves transport ownership intact. Retry on the next tick. */
        answer = control(s, WK_VXD_AUDIO_CLOSE, 0);
        if (answer == WK_AUDIO_OK || answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE) {
            s->Live = FALSE;
            cancel(s, TRUE, FALSE);
        }
    }
    s->Busy = FALSE;
}

static LRESULT CALLBACK __loadds windowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    UINT i;
    if (message == WM_TIMER && !pumping) {
        pumping = TRUE;
        for (i = 0; i < STREAMS; ++i) pumpStream(&streams[i]);
        pumping = FALSE;
        return 0;
    }
    if (message == WM_CLOSE) {
        KillTimer(hwnd, 1);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd, message, wp, lp);
}

static void CALLBACK __loadds pumpTask(DWORD unused)
{
    MSG m;
    (void)unused;
    window = CreateWindow(windowClass, "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, instance, NULL);
    timerReady = window && SetTimer(window, 1, 10, NULL);
    taskStarted = TRUE;
    if (timerReady)
        while (GetMessage(&m, NULL, 0, 0) > 0) DispatchMessage(&m);
    if (window) DestroyWindow(window);
    window = NULL;
    timerReady = FALSE;
    task = NULL;
}

static BOOL startPump(void)
{
    if (task && timerReady) return TRUE;
    taskStarted = FALSE;
    if (mmTaskCreate(pumpTask, &task, 0)) return FALSE;
    while (!taskStarted) mmTaskYield();
    return timerReady;
}

static void stopPump(void)
{
    if (!window) return;
    KillTimer(window, 1);
    timerReady = FALSE;
    PostMessage(window, WM_CLOSE, 0, 0);
    if (GetCurrentTask() != task)
        while (task) mmTaskYield();
}

static DIRECTION *direction(UINT d, DWORD devnode)
{
    DIRECTION *c;
    for (c = directions; c; c = c->Next)
        if (c->Number == d && c->Devnode == devnode) return c;
    return NULL;
}

static BOOL freeze(DIRECTION *c)
{
    IO *io;
    WK_AUDIO_PIN *pins;
    UINT bytes;
    DWORD epoch;
    if (!c || !c->Enabled) return FALSE;
    if (c->Frozen) return TRUE;
    if (pm(WK_VXD_AUDIO_VERSION, NULL) != WK_AUDIO_VERSION) return FALSE;
    io = allocate(sizeof(*io));
    if (!io) return FALSE;
    bytes = WK_AUDIO_MAX_PINS * sizeof(*pins);
    epoch = c->Epoch;
    request(&io->R, c->Number, bytes);
    io->R.Devnode = c->Devnode;
    if (pm(WK_VXD_AUDIO_CAPS, &io->R) != WK_AUDIO_OK ||
        io->R.Length > bytes || io->R.Length % sizeof(*pins)) { release(io); return FALSE; }
    bytes = (UINT)io->R.Length;
    pins = bytes ? allocate(bytes) : NULL;
    if (bytes && !pins) { release(io); return FALSE; }
    if (bytes) memcpy(pins, io->Data, bytes);
    release(io);
    /* Another caller may have frozen the IDs while our request was asleep. */
    if (!c->Enabled || c->Frozen || c->Epoch != epoch) {
        release(pins);
        return c->Enabled && c->Frozen;
    }
    c->Pins = pins;
    c->Count = bytes / sizeof(*pins);
    c->Frozen = TRUE;
    return TRUE;
}

static void clearCaps(DIRECTION *c)
{
    release(c->Pins);
    c->Pins = NULL;
    c->Count = 0;
    c->Frozen = FALSE;
}

static BOOL fillFormat(WAVEFMT *out, const WK_AUDIO_PCM *p)
{
    if (p->Rate < 1000 || p->Rate > 192000 || (p->Channels != 1 && p->Channels != 2) ||
        (p->Bits != 8 && p->Bits != 16)) return FALSE;
    out->wFormatTag = WAVE_FORMAT_PCM;
    out->nSamplesPerSec = p->Rate;
    out->nChannels = p->Channels;
    out->wBitsPerSample = p->Bits;
    out->nBlockAlign = p->Channels * p->Bits / 8;
    out->nAvgBytesPerSec = p->Rate * out->nBlockAlign;
    out->cbSize = 0;
    return TRUE;
}

static UINT caps(UINT d, UINT dev, DWORD param, DWORD size)
{
    static const DWORD rates[] = { 11025, 22050, 44100 };
    static const DWORD masks[][2][2] = {
        { { WAVE_FORMAT_1M08, WAVE_FORMAT_1M16 }, { WAVE_FORMAT_1S08, WAVE_FORMAT_1S16 } },
        { { WAVE_FORMAT_2M08, WAVE_FORMAT_2M16 }, { WAVE_FORMAT_2S08, WAVE_FORMAT_2S16 } },
        { { WAVE_FORMAT_4M08, WAVE_FORMAT_4M16 }, { WAVE_FORMAT_4S08, WAVE_FORMAT_4S16 } }
    };
    union { WAVEOUTCAPS Wo; WAVEINCAPS Wi; MIDIOUTCAPS Mo; MIDIINCAPS Mi; } data;
    DIRECTION *c = direction(d, size);
    WK_AUDIO_REQUEST r;
    LPVOID out = (LPVOID)param;
    DWORD formats = 0;
    UINT i, channels, bits, n, answer, bestChannels = 0;
    if (!out) return MMSYSERR_INVALPARAM;
    if (!c) return MMSYSERR_NOTENABLED;
    size = ((const WK_CAPS16 FAR *)out)->Size;
    out = ((const WK_CAPS16 FAR *)out)->Caps;
    if (!out) return MMSYSERR_INVALPARAM;
    if (!freeze(c)) return MMSYSERR_NOTENABLED;
    if (dev >= c->Count) return MMSYSERR_BADDEVICEID;
    request(&r, d, 0);
    r.Devnode = c->Devnode;
    r.Pin = c->Pins[dev];
    memset(&data, 0, sizeof(data));
    if (isMidi(d)) {
        answer = pm(WK_VXD_AUDIO_FORMAT, &r);
        if (answer != WK_AUDIO_OK) return status(answer);
        if (isInput(d)) {
            data.Mi.wMid = CAPS_MANUFACTURER;
            data.Mi.wPid = CAPS_PRODUCT;
            data.Mi.vDriverVersion = 0x0100;
            memcpy(data.Mi.szPname, r.Pin.Name, MAXPNAMELEN);
            n = sizeof(data.Mi);
        } else {
            data.Mo.wMid = CAPS_MANUFACTURER;
            data.Mo.wPid = CAPS_PRODUCT;
            data.Mo.vDriverVersion = 0x0100;
            data.Mo.wTechnology = MOD_MIDIPORT;
            data.Mo.wChannelMask = 0xffff;
            memcpy(data.Mo.szPname, r.Pin.Name, MAXPNAMELEN);
            n = sizeof(data.Mo);
        }
    } else {
        for (i = 0; i < 3; ++i) {
            for (channels = 1; channels <= 2; ++channels) {
                for (bits = 8; bits <= 16; bits += 8) {
                    r.Client.Rate = rates[i];
                    r.Client.Channels = channels;
                    r.Client.Bits = bits;
                    answer = pm(WK_VXD_AUDIO_FORMAT, &r);
                    if (answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE) return status(answer);
                    if (answer == WK_AUDIO_OK) {
                        formats |= masks[i][channels - 1][bits == 16];
                        if (channels > bestChannels) bestChannels = channels;
                    }
                }
            }
        }
        if (isInput(d)) {
            data.Wi.wMid = CAPS_MANUFACTURER;
            data.Wi.wPid = CAPS_PRODUCT;
            data.Wi.vDriverVersion = 0x0100;
            data.Wi.dwFormats = formats;
            data.Wi.wChannels = bestChannels;
            memcpy(data.Wi.szPname, r.Pin.Name, MAXPNAMELEN);
            n = sizeof(data.Wi);
        } else {
            data.Wo.wMid = CAPS_MANUFACTURER;
            data.Wo.wPid = CAPS_PRODUCT;
            data.Wo.vDriverVersion = 0x0100;
            data.Wo.dwFormats = formats;
            data.Wo.wChannels = bestChannels;
            memcpy(data.Wo.szPname, r.Pin.Name, MAXPNAMELEN);
            n = sizeof(data.Wo);
        }
    }
    memcpy(out, &data, size < n ? (UINT)size : n);
    return MMSYSERR_NOERROR;
}

static UINT open(UINT d, UINT dev, DWORD user, DWORD param, DWORD options)
{
    const WK_MIDI_OPEN16 FAR *m = (const void FAR *)param;
    const WK_WAVE_OPEN16 FAR *w = (const void FAR *)param;
    DIRECTION *c;
    WK_AUDIO_REQUEST r;
    STREAM *s;
    WAVEFMT client;
    UINT i, answer;
    BOOL midi = isMidi(d), query = !midi && (options & WAVE_FORMAT_QUERY);
    if (d == WK_AUDIO_MIDI_OUT && (options & MIDI_IO_COOKED)) return MMSYSERR_NOTSUPPORTED;
    if (!param || (!user && !query)) return MMSYSERR_INVALPARAM;
    c = direction(d, midi ? m->Devnode : w->Devnode);
    if (!freeze(c)) return MMSYSERR_NOTENABLED;
    if (dev >= c->Count) return MMSYSERR_BADDEVICEID;
    request(&r, d, 0);
    r.Devnode = c->Devnode;
    r.Pin = c->Pins[dev];
    if (!midi) {
        const WAVEFMT FAR *f = w->Format;
        if (!f || f->wFormatTag != WAVE_FORMAT_PCM) return WAVERR_BADFORMAT;
        r.Client.Rate = f->nSamplesPerSec;
        r.Client.Channels = f->nChannels;
        r.Client.Bits = f->wBitsPerSample;
        if (!fillFormat(&client, &r.Client) || f->nAvgBytesPerSec != client.nAvgBytesPerSec ||
            f->nBlockAlign != client.nBlockAlign) return WAVERR_BADFORMAT;
    }
    if (query) return status(pm(WK_VXD_AUDIO_FORMAT, &r));
    for (i = 0; i < STREAMS && (streams[i].Id || streams[i].Busy); ++i) ;
    if (i == STREAMS) return MMSYSERR_ALLOCATED;
    s = &streams[i];
    s->Busy = TRUE;
    s->Io = allocate(sizeof(*s->Io));
    if (!s->Io) { s->Busy = FALSE; return MMSYSERR_NOMEM; }
    answer = pm(WK_VXD_AUDIO_OPEN, &r);
    if (answer != WK_AUDIO_OK) { release(s->Io); s->Busy = FALSE; return status(answer); }
    s->Id = r.Stream;
    s->Presentation = c;
    s->Direction = d;
    s->Live = TRUE;
    if ((!midi && !fillFormat(&s->Pin, &r.Device)) || !startPump()) {
        control(s, WK_VXD_AUDIO_CLOSE, 0);
        release(s->Io);
        memset(s, 0, sizeof(*s));
        return MMSYSERR_NOMEM;
    }
    if (midi) {
        s->Device = m->Handle;
        s->Callback = m->Callback;
        s->Instance = m->Instance;
    } else {
        s->Device = w->Handle;
        s->Callback = w->Callback;
        s->Instance = w->Instance;
        s->Client = client;
        resetConverter(s);
    }
    s->Flags = HIWORD(options);
    s->Running = !isInput(d);
    if (++nextSerial == 0x01000000UL) nextSerial = 1;
    *(DWORD FAR *)user = (nextSerial << 8) | i;
    s->HandleId = *(DWORD FAR *)user;
    ++handles;
    ++c->Handles;
    notify(s, opened[d], 0, 0);
    s->Busy = FALSE;
    return MMSYSERR_NOERROR;
}

static UINT add(STREAM *s, DWORD param, BOOL shortMessage)
{
    LPVOID h = (LPVOID)param;
    UINT d = (UINT)s->Direction, length = shortMessage ? WkMidiLength((BYTE)param) : 0;
    BOOL midi = isMidi(d);
    DWORD *f = NULL;
    LPBYTE data = NULL;
    DWORD n = 0;
    BUFFER *b;
    if (!s->Live || s->Failed) return MMSYSERR_NOTENABLED;
    if (s->Draining) return MMSYSERR_ALLOCATED;
    if (shortMessage) {
        if (!length) return MMSYSERR_INVALPARAM;
    } else {
        /* The Win16 DDK wave sample takes the header and length from p1. */
        if (!h) return MMSYSERR_INVALPARAM;
        f = flags(d, h);
        if (!(*f & (midi ? MHDR_PREPARED : WHDR_PREPARED)))
            return midi ? WK_MIDIERR_UNPREPARED : WAVERR_UNPREPARED;
        if (*f & (midi ? MHDR_INQUEUE : WHDR_INQUEUE))
            return midi ? WK_MIDIERR_STILLPLAYING : WAVERR_STILLPLAYING;
        if (midi) {
            data = (LPBYTE)((LPMIDIHDR)h)->lpData;
            n = ((LPMIDIHDR)h)->dwBufferLength;
        } else {
            if (*f & (WHDR_BEGINLOOP | WHDR_ENDLOOP)) return MMSYSERR_NOTSUPPORTED;
            data = (LPBYTE)((LPWAVEHDR)h)->lpData;
            n = ((LPWAVEHDR)h)->dwBufferLength;
            if (n % s->Client.nBlockAlign) return MMSYSERR_INVALPARAM;
        }
        if (!data || !n || n > 0x10000UL - FP_OFF(data)) return MMSYSERR_INVALPARAM;
    }
    b = allocate(sizeof(*b));
    if (!b) return MMSYSERR_NOMEM;
    if (shortMessage) {
        UINT i;
        for (i = 0; i < length; ++i) b->Short[i] = (BYTE)(param >> (i * 8));
        b->Data = b->Short;
        b->Length = length;
    } else {
        b->Header = h;
        b->Data = data;
        b->Length = n;
        *f &= ~(DWORD)(midi ? MHDR_DONE : WHDR_DONE);
        *f |= midi ? MHDR_INQUEUE : WHDR_INQUEUE;
        if (isInput(d)) {
            if (midi) ((LPMIDIHDR)h)->dwBytesRecorded = 0;
            else ((LPWAVEHDR)h)->dwBytesRecorded = 0;
        }
    }
    if (s->Tail) s->Tail->Next = b;
    else s->Head = b;
    s->Tail = b;
    if (!isInput(d) && s->Running && !s->Busy) {
        s->Busy = TRUE;
        render(s);
        s->Busy = FALSE;
    }
    return MMSYSERR_NOERROR;
}

static UINT position(STREAM *s, LPMMTIME time, DWORD bytes)
{
    WK_PCM_U32 remainder;
    if (!time || bytes < sizeof(*time)) return MMSYSERR_INVALPARAM;
    switch (time->wType) {
    case TIME_SAMPLES:
        time->u.sample = WkWaveDivide(&s->Position, s->Client.nBlockAlign, &remainder);
        break;
    case TIME_MS:
        time->u.ms = WkWaveMs(&s->Position, s->Client.nAvgBytesPerSec);
        break;
    default:
        time->wType = TIME_BYTES;
        time->u.cb = s->Position.Low;
    }
    return MMSYSERR_NOERROR;
}

static void releaseDirection(DIRECTION *c)
{
    DIRECTION **link;
    WK_AUDIO_REQUEST r;
    if (!c->Exiting || c->Handles || c->Readers) return;
    for (link = &directions; *link != c; link = &(*link)->Next) ;
    *link = c->Next;
    request(&r, c->Number, 0);
    r.Devnode = c->Devnode;
    pm(WK_VXD_AUDIO_EXIT, &r);
    clearCaps(c);
    release(c);
}

static UINT lifecycle(UINT d, UINT message, DWORD devnode)
{
    DIRECTION *c = direction(d, devnode);
    WK_AUDIO_REQUEST r;
    UINT i;
    if (!devnode) return MMSYSERR_INVALPARAM;
    if (message == DRVM_INIT) {
        UINT result;
        if (c) return c->Exiting ? MMSYSERR_ALLOCATED : MMSYSERR_NOERROR;
        c = allocate(sizeof(*c));
        if (!c) return MMSYSERR_NOMEM;
        request(&r, d, 0);
        r.Devnode = devnode;
        result = status(pm(WK_VXD_AUDIO_INIT, &r));
        if (result) { release(c); return result; }
        c->Devnode = devnode;
        c->Number = d;
        c->Next = directions;
        directions = c;
        return MMSYSERR_NOERROR;
    }
    if (!c) return MMSYSERR_INVALPARAM;
    if (message == DRVM_ENABLE) {
        if (c->Exiting) return MMSYSERR_NOTENABLED;
        c->Enabled = TRUE;
        return MMSYSERR_NOERROR;
    }
    c->Enabled = FALSE;
    ++c->Epoch;
    clearCaps(c);
    if (message == DRVM_EXIT) c->Exiting = TRUE;
    ++c->Readers;
    for (i = 0; i < STREAMS; ++i) {
        STREAM *s = &streams[i];
        if (!s->Id || s->Presentation != c || s->Busy) continue;
        s->Busy = TRUE;
        cancel(s, TRUE, FALSE);
        s->Busy = FALSE;
    }
    --c->Readers;
    releaseDirection(c);
    return MMSYSERR_NOERROR;
}

static BOOL queuedHeaders(const STREAM *s)
{
    const BUFFER *b;
    for (b = s->Head; b; b = b->Next)
        if (b->Header) return TRUE;
    return FALSE;
}

static DWORD dispatch(UINT d, UINT dev, UINT message, UINT action, DWORD user, DWORD p1, DWORD p2)
{
    DIRECTION *c;
    UINT i = (UINT)user & 0xff, result;
    DWORD resultValue;
    STREAM *s;
    if (freeing) return action == MSG_COUNT ? 0 : MMSYSERR_NOTENABLED;
    if (message >= DRVM_INIT && message <= DRVM_ENABLE) return lifecycle(d, message, p2);
    if (action == MSG_OTHER) return MMSYSERR_NOTSUPPORTED;
    if (action == MSG_COUNT || action == MSG_CAPS || action == MSG_OPEN) {
        DWORD devnode = p1;
        if (action == MSG_CAPS) devnode = p2;
        if (action == MSG_OPEN) {
#ifndef WK_WINMM16_HOST_TEST
            if (mediaRemoving) return MMSYSERR_NOTENABLED;
#endif
            if (!p1 || (d == WK_AUDIO_MIDI_OUT && (p2 & MIDI_IO_COOKED))) return open(d, dev, user, p1, p2);
            devnode = isMidi(d) ? ((const WK_MIDI_OPEN16 FAR *)p1)->Devnode :
                ((const WK_WAVE_OPEN16 FAR *)p1)->Devnode;
        }
        c = direction(d, devnode);
        if (!c) return action == MSG_COUNT ? 0 : MMSYSERR_NOTENABLED;
        ++c->Readers;
        if (action == MSG_COUNT) resultValue = freeze(c) ? c->Count : 0;
        else if (action == MSG_CAPS) resultValue = caps(d, dev, p1, p2);
        else resultValue = open(d, dev, user, p1, p2);
        --c->Readers;
        releaseDirection(c);
        return resultValue;
    }
    if (i >= STREAMS) return MMSYSERR_INVALHANDLE;
    s = &streams[i];
    if (!s->Id || s->Direction != d || s->HandleId != user) return MMSYSERR_INVALHANDLE;
    c = s->Presentation;
    if (action == MSG_ADD || action == MSG_DATA) {
        if (!c->Enabled) return MMSYSERR_NOTENABLED;
        return add(s, p1, action == MSG_DATA);
    }
    if (action == MSG_POSITION) return position(s, (LPMMTIME)p1, p2);
    /* Wait only while the pump is in the transport. A callback reentering
     * this stream still sees Busy and cannot wait for its own return. */
    while (s->PumpWaiting && GetCurrentTask() != task) mmTaskYield();
    if (!s->Id || s->HandleId != user) return MMSYSERR_INVALHANDLE;
    if (action == MSG_CLOSE && queuedHeaders(s))
        return isMidi(d) ? WK_MIDIERR_STILLPLAYING : WAVERR_STILLPLAYING;
    if (s->Busy) return MMSYSERR_ALLOCATED;
    s->Busy = TRUE;
    switch (action) {
    case MSG_CLOSE:
        result = s->Live ? control(s, WK_VXD_AUDIO_CLOSE, 0) : WK_AUDIO_OK;
        if (result != WK_AUDIO_OK && result != WK_AUDIO_STALE) { result = status(result); break; }
        s->Id = 0;
        while (s->Head) finish(s, finished[d], 0);
        release(s->Io);
        if (--handles == 0) stopPump();
        notify(s, closed[d], 0, 0);
        memset(s, 0, sizeof(*s));
        --c->Handles;
        releaseDirection(c);
        return MMSYSERR_NOERROR;
    case MSG_RESET: result = cancel(s, TRUE, !isInput(d) && c->Enabled); break;
    case MSG_STOP: result = cancel(s, FALSE, FALSE); break;
    case MSG_START: case MSG_PAUSE:
        if (!c->Enabled || !s->Live || s->Failed) { result = MMSYSERR_NOTENABLED; break; }
        result = status(control(s, WK_VXD_AUDIO_STATE, action == MSG_START ? WK_AUDIO_RUN : WK_AUDIO_PAUSE));
        if (!result) {
            s->Running = action == MSG_START;
            if (s->Running) {
                if (isInput(d)) {
                    while (s->Count < PACKETS &&
                           queue(s, s->Io, isMidi(d) ? MIDI_BYTES : wavePacketBytes(s),
                                 NULL, 0) == WK_AUDIO_OK) ;
                } else render(s);
            }
        }
        break;
    default:
        result = MMSYSERR_NOTSUPPORTED;
    }
    s->Busy = FALSE;
    return result;
}

#define MESSAGE_ENTRY(name, direction, first, table) \
    DWORD FAR PASCAL __loadds name(UINT dev, UINT msg, DWORD user, DWORD p1, DWORD p2) \
    { \
        UINT action = msg >= first && (UINT)(msg - first) < sizeof(table) ? table[msg - first] : MSG_OTHER; \
        return dispatch(direction, dev, msg, action, user, p1, p2); \
    }

MESSAGE_ENTRY(wodMessage, WK_AUDIO_WAVE_OUT, 3, waveOutMessages)
MESSAGE_ENTRY(widMessage, WK_AUDIO_WAVE_IN, 50, waveInMessages)
MESSAGE_ENTRY(modMessage, WK_AUDIO_MIDI_OUT, 1, midiOutMessages)
MESSAGE_ENTRY(midMessage, WK_AUDIO_MIDI_IN, 53, midiInMessages)

BOOL FAR PASCAL WkDllMain(HINSTANCE module)
{
    instance = module;
    return TRUE;
}

UINT FAR PASCAL WEP(UINT ending)
{
    (void)ending;
    return 1;
}

LRESULT FAR PASCAL __loadds DriverProc(DWORD id, HANDLE driver, UINT message, LPARAM p1, LPARAM p2)
{
    (void)id;
    (void)driver;
    (void)p1;
    (void)p2;
    if (freeing) return 0;
    switch (message) {
    case DRV_LOAD:
        if (!loads) {
            WNDCLASS wc;
            memset(&wc, 0, sizeof(wc));
            wc.lpfnWndProc = windowProc;
            wc.hInstance = instance;
            wc.lpszClassName = windowClass;
            if (!RegisterClass(&wc)) return 0;
        }
        ++loads;
        return 1;
    case DRV_FREE:
        if (loads == 1) {
            DIRECTION *c;
            if (handles) return 0;
            for (c = directions; c; c = c->Next)
                if (c->Readers) return 0;
        }
        if (loads && !--loads) {
            freeing = TRUE;
            stopPump();
            while (directions) {
                directions->Exiting = TRUE;
                releaseDirection(directions);
            }
            UnregisterClass(windowClass, instance);
            freeing = FALSE;
        }
        return 1;
    case DRV_OPEN: case DRV_CLOSE: case DRV_ENABLE: case DRV_DISABLE:
    case DRV_INSTALL: case DRV_REMOVE:
        return 1;
    default: return 0;
    }
}
