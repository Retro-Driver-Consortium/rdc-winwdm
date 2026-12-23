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
#include "wkmix.h"
#define WKMX_ANSI
#include "wkmxd.h"
#include <string.h>

#define STREAMS 24
#define PACKETS 8
#define WAVE_PACKET_MS 20
#define MIDI_BYTES 512
#define CAPS_MANUFACTURER 0xffff  /* Same unregistered ID as WDMWAVE. */
#define CAPS_PRODUCT 1
#define MIXERS 8
#define MIX_PACKETS 8                  /* the transport's queue, and so a pause's or reset's tail */

typedef struct {
    WK_AUDIO_REQUEST R;
    BYTE Data[WK_AUDIO_MAX_DATA];
} IO;

typedef struct buffer {
    struct buffer *Next;
    LPVOID Header;
    LPBYTE Data;
    DWORD Length, Used;
    DWORD End;                         /* output: the stream's bytes added up to its end */
    BYTE Short[3];
} BUFFER;

typedef struct {
    DWORD Number, Bytes;               /* output: Bytes, the client's bytes played with it */
} PACKET;

/* A wave output: what the mixer does with it and its levels, shared by the
 * wave class and the mixer class of its devnode. */
typedef struct {
    WK_AUDIO_PIN Pin;
    char Name[MAXPNAMELEN];            /* unique among every output's (record 0181, section 7) */
    char Key[12];                      /* its levels' key, which outlives the pin; empty without one */
    WK_AUDIO_LEVEL Level;
    BOOL Mixed;                        /* the settings mix it */
    BOOL Offered;                      /* and a transport takes a format */
    BOOL Saving, Unsaved;              /* new levels are on their way to the VxD; Level is not on the disk */
    UINT Channels;                     /* 2 when the pin takes a stereo format */
    UINT Active;                       /* its open streams */
} OUTPUT;

typedef struct outputs {
    struct outputs *Next;
    DWORD Devnode;
    UINT Refs, Count;
    BOOL Probed;                       /* Offered and Channels are known */
    OUTPUT Out[1];
} OUTPUTS;

typedef struct direction {
    struct direction *Next;
    WK_AUDIO_PIN *Pins;
    OUTPUTS *Outputs;                  /* wave output and mixer class, while frozen */
    DWORD Devnode, Epoch;
    UINT Number, Count, Handles, Readers;
    BOOL Frozen, Enabled, Exiting;
} DIRECTION;

/* What one fill takes from a stream, kept until its packet is queued. */
typedef struct {
    BUFFER *Last;                      /* the last buffer read to its end, or NULL */
    BUFFER *Cursor;                    /* the next buffer to read, NULL past the last */
    DWORD Used;                        /* and the bytes taken from it */
    DWORD Credit;                      /* client bytes the audio made plays */
    UINT Made;                         /* the mixer: frames made */
    BOOL Taken;
    RESAMPLER Before;
} FILL;

/* The client bytes one stream gave to a transport packet. */
typedef struct {
    UINT Slot;
    DWORD Handle, Epoch, Bytes;
} PART;

typedef struct {
    DWORD Number;
    UINT Parts;
    PART Part[STREAMS];
} MIXPACKET;

enum { MIXER_CLOSED, MIXER_OPENING, MIXER_OPEN, MIXER_FAILED };

/* A mixed output's transport: wavmix16.h. */
typedef struct {
    OUTPUTS *Outputs;
    OUTPUT *Out;                       /* NULL: the record is free */
    DIRECTION *Presentation;
    DWORD Generation, Id, Serial, Asked;
    DWORD Devnode;                     /* the presentation's, which a close may outlive */
    DWORD Shown;                       /* the presentation's Epoch it was opened under */
    UINT State, Clients, Frames, First, Count;
    BOOL Busy, Running;
    WAVEFMT Pin, Mix;                  /* the pin's format, and 16-bit stereo at its rate */
    MIXPACKET *Packets;
    FILL *Fills;
    short *Scratch;
    WK_MIX_S32 *Acc;
    IO *Io;
} MIXER;

/* A program that opened streams and mixer handles. Its task handle may be
 * another task's later, so a block that KERNEL frees with the program is
 * asked too. */
typedef struct {
    UINT Refs;
    HTASK Task;                        /* NULL: not known */
    DWORD FAR *Token;                  /* that block: Serial and its complement */
    DWORD Serial;
    BOOL Left;                         /* the program has ended */
} OWNER;

#define MIXED_STREAM 0xffffffffUL      /* the Id of a stream with no VxD stream of its own */

typedef struct {
    DWORD Id, Direction, Callback, Instance, Serial, HandleId;
    OWNER *Owner;
    BOOL Refused;               /* a reset or a close has yet to succeed */
    BOOL FromPump;              /* opened in a callback the pump made */
    DWORD Orphan;               /* The devnode of a pin whose close is still owed. */
    BOOL Closing;               /* and one task is asking for it now */
    DIRECTION *Presentation;
    OUTPUTS *Outputs;                  /* a wave output stream's */
    OUTPUT *Out;
    MIXER *Mixer;                      /* the transport it shares, or NULL */
    DWORD Epoch;                       /* raised at a reset, so earlier packets no longer count */
    DWORD Shown;                       /* the presentation's Epoch it was opened under */
    DWORD Level;                       /* its own volume (WODM_SETVOLUME by handle) */
    BOOL Holding;                      /* a paused mixed stream: its position is Hold */
    WK_WAVE_POSITION Hold, Skipped;
    UINT Quality;
    HANDLE Device;
    UINT Flags;
    BOOL Live, Running, Busy, Draining, Failed, PumpWaiting;
    WAVEFMT Client, Pin;
    RESAMPLER Convert;
    DWORD Added, Retired;              /* output: client bytes added and played since the last reset, modulo 2^32 */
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
       MSG_DATA, MSG_START, MSG_STOP, MSG_PAUSE, MSG_RESET, MSG_POSITION,
       MSG_GETVOLUME, MSG_SETVOLUME };

static const BYTE waveOutMessages[] = {
    MSG_COUNT, MSG_CAPS, MSG_OPEN, MSG_CLOSE, MSG_OTHER, MSG_OTHER, MSG_ADD,
    MSG_PAUSE, MSG_START, MSG_RESET, MSG_POSITION, MSG_OTHER, MSG_OTHER, MSG_GETVOLUME, MSG_SETVOLUME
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
static MIXER mixers[MIXERS];
static DIRECTION *directions;
static OUTPUTS *outputSets;
static UINT volumeControl, softwareMixer, quality;    /* the settings WINWDM.386 read at its start */
static HINSTANCE instance;
static HTASK task;
static HWND window;
static UINT loads, handles;
static BOOL freeing;
static BOOL taskStarted, timerReady, pumping;
/* The pump is asked to end when the last stream closes and may still be there
 * for the next one: STOPPING until it takes WM_CLOSE, ENDING from then on. */
static BOOL stopping, ending, registered;
static BOOL creating;           /* mmTaskCreate has yet to return the pump's task. */
static UINT opening;            /* Opens that wait for the pump: not in HANDLES yet. */
static HINSTANCE held;          /* The module's own reference, for the pump's code. */
#ifndef WK_WINMM16_HOST_TEST
static BOOL mediaRemoving;
#endif
static DWORD nextSerial, ownerSerial;
static DWORD levelChanges;      /* Raised at each change of an output's levels. */
static OWNER *calledBack;       /* The program whose callback the pump makes. */

static BOOL isMidi(UINT d) { return d >= WK_AUDIO_MIDI_OUT; }
static BOOL isInput(UINT d) { return (d & 1) != 0; }

/* GMEM_SHARE makes the driver the owner. Without it a block goes with the
 * task that made the call, and a transport, an output and a class outlive
 * the program that was the first to need them. */
static void *allocate(UINT bytes)
{
    return GlobalLock(GlobalAlloc(GMEM_FIXED | GMEM_SHARE | GMEM_ZEROINIT, bytes));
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
        /* In an upgrade the VxD still running is the earlier kit's: the
         * request, whose layout no version has changed, goes in its version. */
        r.Header.Version = (WK_AUDIO_U32)pm(WK_VXD_AUDIO_VERSION, NULL);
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

#ifdef WK_WINMM16_HOST_TEST
#define readable(p, bytes) TRUE
#else
/* Whether the selector of P is one to read, up to BYTES bytes. */
static BOOL readable(const void FAR *p, UINT bytes)
{
    UINT selector = FP_SEG(p), limit = 0;
    _asm {
        mov ax, selector
        verr ax
        jnz none
        lsl dx, ax
        jnz none
        mov limit, dx
    none:
    }
    return limit >= bytes - 1;
}
#endif

static BOOL tokenHolds(const OWNER *o)
{
    return readable(o->Token, 2 * sizeof(DWORD)) && o->Token[0] == o->Serial && o->Token[1] == ~o->Serial;
}

/* The calling program, for the caller to disown; NULL without memory. What
 * the pump calls for belongs to the program whose callback it is making. */
static OWNER *own(void)
{
    OWNER *o;
    HTASK caller = GetCurrentTask();
    if (task && caller == task && calledBack) {
        ++calledBack->Refs;
        return calledBack;
    }
    o = allocate(sizeof(*o));
    if (!o) return NULL;
    o->Refs = 1;
    o->Task = caller;
    o->Token = (DWORD FAR *)GlobalLock(GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 2 * sizeof(DWORD)));
    if (!o->Token) {
        release(o);
        return NULL;
    }
    o->Serial = ++ownerSerial;
    o->Token[0] = o->Serial;
    o->Token[1] = ~o->Serial;
    return o;
}

static void disown(OWNER *o)
{
    if (!o || --o->Refs) return;
    /* The token of a program that has ended went with it. */
    if (tokenHolds(o)) release(o->Token);
    release(o);
}

/* A callback to a program. */
static void callBack(OWNER *o, DWORD callback, UINT flags, HANDLE device, UINT message, DWORD user, DWORD p1, DWORD p2)
{
    OWNER *before = calledBack;
    BOOL pump = task && GetCurrentTask() == task;
    ++o->Refs;                         /* it may close what O opened */
    if (pump) calledBack = o;
    DriverCallback(callback, flags, device, message, user, p1, p2);
    if (pump) calledBack = before;
    disown(o);
}

static BOOL onPump(void) { return task && GetCurrentTask() == task; }

/* Whether the program has ended. */
static BOOL hasLeft(OWNER *o)
{
    if (!o->Left && ((o->Task && !IsTask(o->Task)) || !tokenHolds(o))) o->Left = TRUE;
    return o->Left;
}

/* Whether the program of the stream has ended and WinMM has not closed it:
 * its headers and samples are gone, and nobody is there for a callback. WinMM
 * closes what a program's own task opened, so such a stream is asked only
 * once that cleanup was refused; one the pump's task opened it leaves open. */
static BOOL ownerLeft(STREAM *s)
{
    return (s->Refused || s->FromPump) && hasLeft(s->Owner);
}

static void notify(STREAM *s, UINT message, DWORD p1, DWORD p2)
{
    if (!ownerLeft(s)) callBack(s->Owner, s->Callback, s->Flags, s->Device, message, s->Instance, p1, p2);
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
    if (h && !ownerLeft(s)) {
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
    else WkPcmResetQuality(&s->Convert, s->Client.nSamplesPerSec, s->Pin.nSamplesPerSec, s->Quality);
}

static void releaseOutputs(OUTPUTS *set)
{
    OUTPUTS **link;
    if (!set || --set->Refs) return;
    for (link = &outputSets; *link && *link != set; link = &(*link)->Next) ;
    if (*link) *link = set->Next;
    release(set);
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

static UINT queue(STREAM *s, IO *io, UINT bytes, DWORD credit)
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
    p->Bytes = credit;
    return result;
}

static void captureMidi(STREAM *s, const BYTE *bytes, UINT count, DWORD time)
{
    WK_MIDI_BYTES *m = &s->Midi;
    while (count--) {
        BYTE b = *bytes++;
        unsigned result;
        if (ownerLeft(s)) return;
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
    while (s->Head && !ownerLeft(s)) {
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

/* Client bytes of an output stream played: its buffers up to them finish. */
static void creditPlayed(STREAM *s, DWORD bytes)
{
    s->Retired += bytes;
    if (!isMidi((UINT)s->Direction)) WkWaveAdd(&s->Position, bytes);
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
        if (!isInput(d)) creditPlayed(s, p->Bytes);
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

/* The next buffer to read; none of a program that has ended. */
static BUFFER *current(STREAM *s)
{
    BUFFER *b;
    if (ownerLeft(s)) return NULL;
    for (b = s->Head; b && b->Used == b->Length; b = b->Next) ;
    return b;
}

/* The gain of a stream's audio: its output's levels and its own, unity
 * without Volume Control (record 0181, section 4.3). */
static void streamGain(const STREAM *s, WK_MIX_GAIN *gain)
{
    const WK_AUDIO_LEVEL *l = &s->Out->Level;
    if (volumeControl) WkMixGain(l->Master, l->Wave, s->Level, l->Mute, gain);
    else gain->Left = gain->Right = WK_MIX_UNITY;
}

/* Fills out with at most bytes of a wave stream's audio in the format
 * target, the rate resetConverter gave: the frames a drain still holds, then
 * the buffers, all that fit (all) or the rest of one. Nothing is taken from
 * the stream but the converter's state until commitFill. */
static UINT fill(STREAM *s, LPBYTE out, UINT bytes, const WAVEFMT *target, FILL *f, BOOL all)
{
    RESAMPLER *r = &s->Convert;
    WK_PCM_U32 done = WkPcmDone(r);
    BOOL same = s->Client.nSamplesPerSec == target->nSamplesPerSec && s->Client.nChannels == target->nChannels &&
                s->Client.wBitsPerSample == target->wBitsPerSample;
    UINT made = 0;
    f->Last = NULL;
    f->Cursor = current(s);
    f->Used = f->Cursor ? f->Cursor->Used : 0;
    f->Credit = 0;
    if (r->Drain) made = (UINT)WkPcmDrain(r, out, bytes, target, 0xffffffffUL);
    for (;;) {
        BUFFER *b = f->Cursor;
        WK_PCM_U32 used;
        if (r->Drain) {
            if (WkPcmHeld(r)) break;
            f->Credit += (WkPcmDone(r) - done) * s->Client.nBlockAlign;
            resetConverter(s);
            done = 0;
        }
        if (!b || made + target->nBlockAlign > bytes) break;
        used = b->Length - f->Used;
        if (same) {
            if (used > (WK_PCM_U32)(bytes - made)) used = (WK_PCM_U32)(bytes - made);
            memcpy(out + made, b->Data + f->Used, (UINT)used);
            made += (UINT)used;
            f->Credit += used;
        } else {
            made += (UINT)WkPcmConvert(r, b->Data + f->Used, &used, &s->Client, out + made, bytes - made, target,
                                       0xffffffffUL);
        }
        f->Used += used;
        if (f->Used == b->Length) {
            f->Last = b;
            f->Cursor = b->Next;
            f->Used = 0;
            if (!b->Next) made += (UINT)WkPcmDrain(r, out + made, bytes - made, target, 0xffffffffUL);
        } else if (!used) break;
        if (!all) break;
    }
    f->Credit += (WkPcmDone(r) - done) * s->Client.nBlockAlign;
    return made;
}

/* What the fill read, and no buffer written since: an append is not held up
 * while the packet is queued. */
static void commitFill(STREAM *s, const FILL *f)
{
    BUFFER *b;
    if (f->Last) {
        for (b = s->Head; b != f->Last; b = b->Next) b->Used = b->Length;
        b->Used = b->Length;
    }
    if (f->Cursor) f->Cursor->Used = f->Used;
}

/* A packet carries the client bytes it plays, and a buffer finishes when
 * the bytes up to its end have been played (End, Retired). Converted output
 * plays only the frames the converter has done with (WkPcmDone), so those
 * it holds count with the packet that plays them. Once the last queued
 * buffer is consumed the frames held are drained (WkPcmDrain) into the rest
 * of its packet and, resumed, the next ones; when nothing is held any more
 * the next pass resets the converter, and a buffer written meanwhile
 * follows in the same packet (design record 0181, section 4.5). */
static UINT render(STREAM *s)
{
    BOOL midi = isMidi((UINT)s->Direction);
    IO *io = s->Io;
    while (s->Count < PACKETS) {
        BUFFER *b = current(s);
        UINT made, answer;
        FILL f;
        if (!b && !s->Convert.Drain) break;
        f.Before = s->Convert;
        if (midi) {
            made = b->Length - b->Used < MIDI_BYTES ? (UINT)(b->Length - b->Used) : MIDI_BYTES;
            memcpy(io->Data, b->Data + b->Used, made);
            f.Last = NULL;
            f.Cursor = b;
            f.Used = b->Used + made;
            f.Credit = made;
        } else {
            WK_MIX_GAIN gain;
            made = fill(s, io->Data, wavePacketBytes(s), &s->Pin, &f, FALSE);
            streamGain(s, &gain);
            WkMixScale(io->Data, made, s->Pin.wBitsPerSample, s->Pin.nChannels, &gain);
        }
        if (made) {
            answer = queue(s, io, made, f.Credit);
            if (answer != WK_AUDIO_OK) { s->Convert = f.Before; return answer; }
            if (midi) track(s, io->Data, made);
        } else if (s->Count) {
            /* Frames done with, none played here: they count once the audio
             * queued before them has played. */
            s->Packets[(s->First + s->Count - 1) % PACKETS].Bytes += f.Credit;
        } else {
            creditPlayed(s, f.Credit);
        }
        commitFill(s, &f);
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
    queue(s, s->Io, used, 0);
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
    if (all) s->Added = s->Retired = 0;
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

static void clientPosition(const STREAM *s, WK_WAVE_POSITION *at)
{
    if (s->Holding) { *at = s->Hold; return; }
    *at = s->Position;
    WkWaveSubtract(at, &s->Skipped);
}

/* The buffers whose audio has played, in order. */
static void finishPlayed(STREAM *s)
{
    while (s->Head && s->Head->Used == s->Head->Length &&
           (WK_PCM_S32)(s->Retired - s->Head->End) >= 0)
        finish(s, finished[(UINT)s->Direction], 0);
}

/* The longest any call waits for another task. */
#define PUMP_WAIT_MS 5000

/* One turn of a wait that began at start: to the pump where there is one, so
 * that two waiting tasks cannot starve it. FALSE when the pump would wait for
 * itself, or the wait has been long enough. */
static BOOL waitTurn(DWORD start)
{
    if ((task && GetCurrentTask() == task) || GetTickCount() - start >= PUMP_WAIT_MS) return FALSE;
    if (task && IsTask(task)) DirectedYield(task);
    else mmTaskYield();
    return TRUE;
}

static BOOL fillFormat(WAVEFMT *out, const WK_AUDIO_PCM *p);
static void lineChanged(const OUTPUT *out);
static void endPump(void);
static void releaseDirection(DIRECTION *c);
#include "wavmix16.h"

/* Closes a stream whose Busy the caller holds, and frees its record. A pin
 * that is not given back leaves it as it was, for another try. */
static UINT closeStream(STREAM *s)
{
    DIRECTION *c = s->Presentation;
    UINT d = (UINT)s->Direction, answer = WK_AUDIO_OK;
    if (s->Mixer) answer = leaveMixer(s);
    else if (s->Live) answer = control(s, WK_VXD_AUDIO_CLOSE, 0);
    if (!gone(answer)) return status(answer);
    s->Id = 0;
    while (s->Head) finish(s, finished[d], 0);
    release(s->Io);
    if (s->Out && --s->Out->Active == 0) lineChanged(s->Out);
    releaseOutputs(s->Outputs);
    --handles;
    endPump();
    notify(s, closed[d], 0, 0);
    disown(s->Owner);
    memset(s, 0, sizeof(*s));
    --c->Handles;
    releaseDirection(c);
    return MMSYSERR_NOERROR;
}

static void pumpStream(STREAM *s)
{
    UINT answer = WK_AUDIO_OK, d = (UINT)s->Direction, n;
    if (!s->Id || s->Busy) return;
    if (ownerLeft(s)) {
        /* WinMM's close was refused, and nobody will ask again. */
        if (s->Mixer && s->Mixer->Busy) return;
        s->Busy = TRUE;
        if (closeStream(s) != MMSYSERR_NOERROR) s->Busy = FALSE;
        return;
    }
    if (!s->Live && !s->Head) return;
    s->Busy = TRUE;
    if (!s->Live) {
        /* Its transport ended while a callback of it ran. */
        cancel(s, TRUE, FALSE);
        s->Busy = FALSE;
        return;
    }
    if (s->Mixer) {
        finishPlayed(s);
        s->Busy = FALSE;
        return;
    }
    /* A pin of before a disable is closed, also when an enable came first. */
    if (s->Presentation->Enabled && s->Shown != s->Presentation->Epoch) s->Failed = TRUE;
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
        if (!isInput(d)) finishPlayed(s);
        if (answer == WK_AUDIO_OK || answer == WK_AUDIO_EMPTY || answer == WK_AUDIO_BUSY) {
            if (s->Running) {
                if (isInput(d)) {
                    while (s->Count < PACKETS) {
                        answer = queue(s, s->Io, isMidi(d) ? MIDI_BYTES : wavePacketBytes(s), 0);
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

/* Asks the pump to end, and does not wait: Windows 95 closes a Win16 program's
 * stream while it ends the session, and a task that spins there keeps the pump
 * and the shutdown from going on. The pump's timer asks again should this fail. */
static void stopPump(void)
{
    if (window && !stopping && !ending) stopping = PostMessage(window, WM_CLOSE, 0, 0) != 0;
}

/* A pin's close is owed: of an open that failed, or a transport. */
static BOOL closesOwed(void)
{
    UINT i;
    for (i = 0; i < STREAMS && !streams[i].Orphan; ++i) ;
    return i < STREAMS || mixersOwed();
}

/* The pump goes with the last handle, once no close is owed. */
static void endPump(void)
{
    if (!handles && !opening && !closesOwed()) stopPump();
}
static void tellMixers(void);
static void retrySaves(void);
static void closeOrphans(void);

static LRESULT CALLBACK __loadds windowProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    UINT i;
    if (message == WM_TIMER && !pumping) {
        pumping = TRUE;
        for (i = 0; i < MIXERS; ++i) pumpMixer(&mixers[i]);
        for (i = 0; i < STREAMS; ++i) pumpStream(&streams[i]);
        closeOrphans();
        tellMixers();
        retrySaves();
        pumping = FALSE;
        endPump();
        return 0;
    }
    if (message == WM_CLOSE) {
        if (!stopping) return 0;            /* A stream has opened since. */
        stopping = FALSE;
        ending = TRUE;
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
    timerReady = ending = FALSE;
    task = NULL;
}

/* Another task may wait here at the same time, or start the next pump while
 * this one yields, so everything is looked at again after each yield. */

static void pumpGone(void)
{
    task = NULL;
    window = NULL;
    taskStarted = timerReady = stopping = ending = FALSE;
}

static BOOL startPump(void)
{
    DWORD start = GetTickCount();
    BOOL made = FALSE;
    for (;;) {
        if (task && !IsTask(task)) pumpGone();
        if (task && taskStarted && !ending) {
            stopping = FALSE;               /* A close that has yet to come is void. */
            return timerReady;
        }
        if (!task) {
            if (made || creating) return FALSE;
            /* The pump runs in this module: no pump without a reference. */
            if (!held) held = LoadLibrary("WDMWAV16.DRV");
            if ((UINT)(DWORD)held < 32) {
                held = NULL;
                return FALSE;
            }
            made = creating = TRUE;
            pumpGone();
            if (mmTaskCreate(pumpTask, &task, 0)) task = NULL;
            creating = FALSE;
            continue;
        }
        if (GetCurrentTask() == task || GetTickCount() - start >= PUMP_WAIT_MS) return FALSE;
        DirectedYield(task);
    }
}

/* A pump for a close that is owed. Without one the next open, or the end of
 * the driver's class, tries that close. */
static void runPump(void)
{
    ++opening;
    startPump();
    --opening;
}

/* Before the driver's module may go: FALSE when the pump, which runs in it, is
 * still there after PUMP_WAIT_MS. */
static BOOL pumpEnded(void)
{
    DWORD start = GetTickCount();
    for (;;) {
        if (!task || !IsTask(task)) {
            pumpGone();
            return TRUE;
        }
        if (GetCurrentTask() == task || GetTickCount() - start >= PUMP_WAIT_MS) return FALSE;
        stopPump();
        DirectedYield(task);
    }
}

static DIRECTION *direction(UINT d, DWORD devnode)
{
    DIRECTION *c;
    for (c = directions; c; c = c->Next)
        if (c->Number == d && c->Devnode == devnode) return c;
    return NULL;
}

static BOOL sameName(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static BOOL nameTaken(const OUTPUTS *set, UINT count, const char *name)
{
    const OUTPUTS *other;
    UINT i;
    for (i = 0; i < count; ++i)
        if (sameName(set->Out[i].Name, name)) return TRUE;
    for (other = outputSets; other; other = other->Next)
        for (i = 0; other != set && i < other->Count; ++i)
            if (sameName(other->Out[i].Name, name)) return TRUE;
    return FALSE;
}

/* Gives an output its pin's name, with the smallest number from 2 on that
 * makes it unique, so that a program can tell its mixer line's target. */
static void nameOutput(OUTPUTS *set, UINT index)
{
    char *name = set->Out[index].Name;
    const char *pin = set->Out[index].Pin.Name;
    UINT number, length = 0;
    while (length < MAXPNAMELEN - 1 && pin[length]) ++length;
    memcpy(name, pin, length);
    name[length] = 0;
    for (number = 2; nameTaken(set, index, name); ++number) {
        char digits[6];
        UINT n = number, count = 0, at = length;
        do digits[count++] = (char)('0' + n % 10); while ((n /= 10) != 0);
        if (at + count + 1 > MAXPNAMELEN - 1) at = MAXPNAMELEN - 2 - count;
        name[at++] = ' ';
        while (count) name[at++] = digits[--count];
        name[at] = 0;
    }
}

static OUTPUTS *findOutputs(DWORD devnode, const WK_AUDIO_PIN *pins, UINT count)
{
    OUTPUTS *set;
    UINT i;
    for (set = outputSets; set; set = set->Next) {
        if (set->Devnode != devnode || set->Count != count) continue;
        for (i = 0; i < count && !memcmp(&set->Out[i].Pin, &pins[i], sizeof(pins[i])); ++i) ;
        if (i == count) return set;
    }
    return NULL;
}

/* The outputs of a devnode as its pins and the VxD's settings give them
 * (section 5.2), one reference for the caller. The levels start full where
 * none are saved. */
static OUTPUTS *loadOutputs(DWORD devnode, const WK_AUDIO_PIN *pins, UINT count)
{
    struct { WK_AUDIO_REQUEST R; WK_AUDIO_PIN_INFO Info; } io;
    OUTPUTS *set = findOutputs(devnode, pins, count), *other;
    DWORD changes;
    UINT i;
    if (set) { ++set->Refs; return set; }
    set = allocate(sizeof(*set) + (count ? count - 1 : 0) * sizeof(set->Out[0]));
    if (!set) return NULL;
    set->Devnode = devnode;
    set->Refs = 1;
    set->Count = count;
again:
    changes = levelChanges;
    for (i = 0; i < count; ++i) {
        OUTPUT *out = &set->Out[i];
        out->Pin = pins[i];
        request(&io.R, WK_AUDIO_WAVE_OUT, sizeof(io.Info));
        io.R.Devnode = devnode;
        io.R.Pin = pins[i];
        if (pm(WK_VXD_AUDIO_PIN_INFO, &io.R) != WK_AUDIO_OK) { release(set); return NULL; }
        volumeControl = (UINT)io.Info.VolumeControl;
        softwareMixer = (UINT)io.Info.SoftwareMixer;
        quality = (UINT)io.Info.Quality;
        out->Mixed = softwareMixer == 2 || (softwareMixer == 1 && io.Info.PossibleCount == 1);
        out->Channels = 2;
        memcpy(out->Key, io.Info.Key, sizeof(out->Key));
        out->Key[sizeof(out->Key) - 1] = 0;
        out->Unsaved = io.Info.LevelsValid == WK_AUDIO_LEVELS_UNWRITTEN;
        if (io.Info.LevelsValid) out->Level = io.Info.Levels;
        else out->Level.Master = out->Level.Wave = 0xffffffffUL;
    }
    /* Levels changed meanwhile, which this set is not told of yet. */
    if (changes != levelChanges) goto again;
    /* The other class of the devnode may have loaded them meanwhile. */
    other = findOutputs(devnode, pins, count);
    if (other) {
        release(set);
        ++other->Refs;
        return other;
    }
    for (i = 0; i < count; ++i) nameOutput(set, i);
    set->Next = outputSets;
    outputSets = set;
    return set;
}

/* For the wave and the mixer class: whether a mixed output's transport has a
 * format, so that every format may be offered, and whether another output
 * takes stereo. */
static BOOL probeOutputs(DIRECTION *c, OUTPUTS *set)
{
    static const DWORD rates[] = { 44100, 48000, 22050, 11025 };
    WK_AUDIO_REQUEST r;
    UINT i, n, answer = WK_AUDIO_OK;
    if (set->Probed) return TRUE;
    ++set->Refs;
    for (i = 0; i < set->Count; ++i) {
        OUTPUT *out = &set->Out[i];
        BOOL offered = FALSE, stereo = FALSE;
        request(&r, WK_AUDIO_WAVE_OUT, 0);
        r.Devnode = c->Devnode;
        r.Pin = out->Pin;
        r.Client.Channels = 2;
        if (out->Mixed) {
            r.Client.Rate = WK_AUDIO_TRANSPORT_RATE;
            r.Client.Bits = 16;
            r.State = WK_AUDIO_TRANSPORT;
            answer = pm(WK_VXD_AUDIO_FORMAT, &r);
            if (answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE) break;
            offered = answer == WK_AUDIO_OK;
            r.State = 0;
        }
        for (n = 0; !offered && !stereo && n < 8; ++n) {
            r.Client.Rate = rates[n / 2];
            r.Client.Bits = n & 1 ? 8 : 16;
            answer = pm(WK_VXD_AUDIO_FORMAT, &r);
            if (answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE) break;
            stereo = answer == WK_AUDIO_OK && r.Device.Channels == 2;
        }
        if (answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE) break;
        out->Offered = offered;
        out->Channels = stereo ? 2 : 1;
    }
    if (i == set->Count) set->Probed = TRUE;
    n = i == set->Count;
    releaseOutputs(set);
    return n;
}

/* A mixed output applies both gains to the stereo sum before a mono pin. */
static UINT outputChannels(const OUTPUT *out) { return out->Mixed && out->Offered ? 2 : out->Channels; }

static BOOL freeze(DIRECTION *c)
{
    IO *io;
    WK_AUDIO_PIN *pins;
    OUTPUTS *set = NULL;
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
    if (c->Number == WK_AUDIO_WAVE_OUT || c->Number == WK_AUDIO_MIXER_CLASS) {
        set = loadOutputs(c->Devnode, pins, bytes / sizeof(*pins));
        if (!set || !probeOutputs(c, set)) {
            releaseOutputs(set);
            release(pins);
            return FALSE;
        }
    }
    /* Another caller may have frozen the IDs while our request was asleep. */
    if (!c->Enabled || c->Frozen || c->Epoch != epoch) {
        release(pins);
        releaseOutputs(set);
        return c->Enabled && c->Frozen;
    }
    c->Outputs = set;
    c->Pins = pins;
    c->Count = bytes / sizeof(*pins);
    c->Frozen = TRUE;
    return TRUE;
}

static void clearCaps(DIRECTION *c)
{
    release(c->Pins);
    releaseOutputs(c->Outputs);
    c->Outputs = NULL;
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
        const OUTPUT *output = isInput(d) ? NULL : &c->Outputs->Out[dev];
        char name[MAXPNAMELEN];
        UINT support = 0;
        /* Copied now: the outputs may change while a request runs. */
        memcpy(name, output ? output->Name : r.Pin.Name, sizeof(name));
        if (output && volumeControl) support = WAVECAPS_VOLUME | (outputChannels(output) == 2 ? WAVECAPS_LRVOLUME : 0);
        if (output && output->Mixed && output->Offered) {
            formats = 0xfff;           /* the mixer converts every one */
            bestChannels = 2;
        } else for (i = 0; i < 3; ++i) {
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
            memcpy(data.Wi.szPname, name, MAXPNAMELEN);
            n = sizeof(data.Wi);
        } else {
            data.Wo.wMid = CAPS_MANUFACTURER;
            data.Wo.wPid = CAPS_PRODUCT;
            data.Wo.vDriverVersion = 0x0100;
            data.Wo.dwFormats = formats;
            data.Wo.wChannels = bestChannels;
            data.Wo.dwSupport = support;
            memcpy(data.Wo.szPname, name, MAXPNAMELEN);
            n = sizeof(data.Wo);
        }
    }
    memcpy(out, &data, size < n ? (UINT)size : n);
    return MMSYSERR_NOERROR;
}

/* Closes the pin of an open that failed. A close can want for memory in the
 * VxD: the slot then keeps the pin's ID, and the next open asks again. */
static void closeOrphan(STREAM *s)
{
    WK_AUDIO_REQUEST r;
    UINT answer;
    if (s->Closing) return;
    s->Closing = TRUE;
    request(&r, (UINT)s->Direction, 0);
    r.Stream = s->Id;
    r.Devnode = s->Orphan;
    answer = pm(WK_VXD_AUDIO_CLOSE, &r);
    s->Closing = FALSE;
    if (answer == WK_AUDIO_OK || answer == WK_AUDIO_STALE || answer == WK_AUDIO_UNAVAILABLE)
        memset(s, 0, sizeof(*s));
}

/* A transport that no stream has any more, at the driver's end. */
static void closeMixers(void)
{
    UINT i;
    for (i = 0; i < MIXERS; ++i)
        if (mixers[i].Out && !mixers[i].Busy) {
            mixers[i].Busy = TRUE;
            dropMixer(&mixers[i]);
        }
}

static void closeOrphans(void)
{
    UINT i;
    for (i = 0; i < STREAMS; ++i) if (streams[i].Orphan) closeOrphan(&streams[i]);
}

static UINT open(UINT d, UINT dev, DWORD user, DWORD param, DWORD options, OWNER *owner)
{
    const WK_MIDI_OPEN16 FAR *m = (const void FAR *)param;
    const WK_WAVE_OPEN16 FAR *w = (const void FAR *)param;
    DIRECTION *c;
    WK_AUDIO_REQUEST r;
    STREAM *s;
    WAVEFMT client;
    OUTPUTS *set = NULL;
    OUTPUT *out = NULL;
    MIXER *mixer = NULL;
    DWORD joined = 0, shown;
    UINT i, answer;
    BOOL midi = isMidi(d), query = !midi && (options & WAVE_FORMAT_QUERY), ready;
    if (d == WK_AUDIO_MIDI_OUT && (options & MIDI_IO_COOKED)) return MMSYSERR_NOTSUPPORTED;
    if (!param || (!user && !query)) return MMSYSERR_INVALPARAM;
    /* First: it yields, and what is chosen below must not change under it. */
    if (!query) {
        closeOrphans();
        dropOwed();
    }
    c = direction(d, midi ? m->Devnode : w->Devnode);
    if (!freeze(c)) return MMSYSERR_NOTENABLED;
    if (dev >= c->Count) return MMSYSERR_BADDEVICEID;
    shown = c->Epoch;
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
    if (d == WK_AUDIO_WAVE_OUT) out = &c->Outputs->Out[dev];
    if (query && out && out->Mixed && out->Offered) return MMSYSERR_NOERROR;
    if (query) return status(pm(WK_VXD_AUDIO_FORMAT, &r));
    for (i = 0; i < STREAMS && (streams[i].Id || streams[i].Busy); ++i) ;
    if (i == STREAMS) return MMSYSERR_ALLOCATED;
    s = &streams[i];
    s->Busy = TRUE;
    if (out) {
        set = c->Outputs;
        ++set->Refs;
        if (out->Mixed && out->Offered) {
            answer = joinMixer(c, set, out, client.nSamplesPerSec, &mixer);
            if (answer != MMSYSERR_NOERROR) {
                /* A pin not given back is the pump's to close. */
                if (closesOwed()) runPump();
                releaseOutputs(set);
                s->Busy = FALSE;
                return answer;
            }
        }
    }
    if (!mixer) {
        s->Io = allocate(sizeof(*s->Io));
        if (!s->Io) { releaseOutputs(set); s->Busy = FALSE; return MMSYSERR_NOMEM; }
        answer = pm(WK_VXD_AUDIO_OPEN, &r);
        if (answer != WK_AUDIO_OK) {
            release(s->Io);
            releaseOutputs(set);
            memset(s, 0, sizeof(*s));
            return status(answer);
        }
    }
    s->Id = mixer ? MIXED_STREAM : r.Stream;
    s->Presentation = c;
    s->Shown = shown;
    s->Direction = d;
    s->Outputs = set;
    s->Out = out;
    s->Level = 0xffffffffUL;
    s->Quality = quality;
    s->Live = TRUE;
    /* Known to the transport only once it is complete, below. */
    if (mixer) {
        joined = mixer->Generation;
        s->Pin = mixer->Mix;
    }
    ready = midi || mixer || fillFormat(&s->Pin, &r.Device);
    if (ready) {
        ++opening;
        ready = startPump();
        --opening;
        answer = MMSYSERR_NOMEM;
        if (shown != c->Epoch) {            /* Disabled while the open waited. */
            ready = FALSE;
            answer = MMSYSERR_NOTENABLED;
        }
    } else answer = MMSYSERR_NOMEM;
    if (!ready) {
        if (mixer) {
            s->Mixer = mixer;
            /* A pin that is not given back now is dropped by the next pass
             * of a pump, or by the next open. */
            if (settleMixer(mixer, joined)) {
                if (leaveMixer(s) != WK_AUDIO_OK) mixer->State = MIXER_FAILED;
            } else if (mixer->Generation == joined) {
                --mixer->Clients;       /* the pump drops one left without any */
            }
            endPump();
            releaseOutputs(set);
            memset(s, 0, sizeof(*s));
            return answer;
        }
        endPump();
        release(s->Io);
        releaseOutputs(set);
        memset(s, 0, sizeof(*s));
        s->Id = r.Stream;
        s->Direction = d;
        s->Orphan = c->Devnode;
        s->Busy = TRUE;
        closeOrphan(s);
        return answer;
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
    ++owner->Refs;
    s->Owner = owner;
    s->FromPump = onPump();
    s->Running = !isInput(d);
    if (out && ++out->Active == 1) lineChanged(out);
    if (++nextSerial == 0x01000000UL) nextSerial = 1;
    *(DWORD FAR *)user = (nextSerial << 8) | i;
    s->HandleId = *(DWORD FAR *)user;
    ++handles;
    ++c->Handles;
    if (mixer) {
        /* The transport may have ended or changed its rate since the join. */
        if (mixer->Generation == joined) {
            s->Mixer = mixer;
            s->Pin = mixer->Mix;
            resetConverter(s);
        } else s->Live = FALSE;
    }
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
    if (!s->Live || s->Failed || s->Shown != s->Presentation->Epoch) return MMSYSERR_NOTENABLED;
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
    s->Added += b->Length;
    b->End = s->Added;
    if (s->Tail) s->Tail->Next = b;
    else s->Head = b;
    s->Tail = b;
    if (s->Mixer) {
        MIXER *m = s->Mixer;
        if (s->Running && !m->Busy && m->State == MIXER_OPEN) {
            m->Busy = TRUE;
            fillMixer(m);
            m->Busy = FALSE;
        }
    } else if (!isInput(d) && s->Running && !s->Busy) {
        s->Busy = TRUE;
        render(s);
        s->Busy = FALSE;
    }
    return MMSYSERR_NOERROR;
}

static UINT position(STREAM *s, LPMMTIME time, DWORD bytes)
{
    WK_PCM_U32 remainder;
    WK_WAVE_POSITION at;
    if (!time || bytes < sizeof(*time)) return MMSYSERR_INVALPARAM;
    clientPosition(s, &at);
    switch (time->wType) {
    case TIME_SAMPLES:
        time->u.sample = WkWaveDivide(&at, s->Client.nBlockAlign, &remainder);
        break;
    case TIME_MS:
        time->u.ms = WkWaveMs(&at, s->Client.nAvgBytesPerSec);
        break;
    default:
        time->wType = TIME_BYTES;
        time->u.cb = at.Low;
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
    /* One in a transport call ends in the pump's next pass. */
    for (i = 0; i < MIXERS; ++i)
        if (mixers[i].Out && mixers[i].Presentation == c && !mixers[i].Busy) {
            mixers[i].Busy = TRUE;
            dropMixer(&mixers[i]);
        }
    for (i = 0; i < STREAMS; ++i) {
        STREAM *s = &streams[i];
        if (!s->Id || s->Presentation != c || s->Busy || s->Mixer) continue;
        s->Busy = TRUE;
        cancel(s, TRUE, FALSE);
        s->Busy = FALSE;
    }
    dropOwed();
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

#include "wavmxd16.h"

/* A message that changes a mixed client or its buffers waits until no
 * transport call runs, and then finds the stream as it left it. */
static UINT settleClient(STREAM *s, DWORD user)
{
    MIXER *m = s->Mixer;
    if (!m) return MMSYSERR_NOERROR;
    settleMixer(m, m->Generation);
    if (!s->Id || s->HandleId != user) return MMSYSERR_INVALHANDLE;
    /* A transport call still runs: the record's buffers are its own. */
    return s->Mixer && s->Mixer->Busy ? MMSYSERR_ALLOCATED : MMSYSERR_NOERROR;
}

static DWORD dispatch(UINT d, UINT dev, UINT message, UINT action, DWORD user, DWORD p1, DWORD p2)
{
    DIRECTION *c;
    UINT i = (UINT)user & 0xff, result;
    DWORD resultValue, start;
    STREAM *s;
    if (freeing) return action == MSG_COUNT ? 0 : MMSYSERR_NOTENABLED;
    if (message >= DRVM_INIT && message <= DRVM_ENABLE) return lifecycle(d, message, p2);
    if (action == MSG_OTHER) return MMSYSERR_NOTSUPPORTED;
    if ((action == MSG_GETVOLUME || action == MSG_SETVOLUME) && !user) {
        c = direction(d, p2);
        if (!c) return MMSYSERR_NOTENABLED;
        ++c->Readers;
        resultValue = deviceVolume(c, dev, action == MSG_SETVOLUME, p1);
        --c->Readers;
        releaseDirection(c);
        return resultValue;
    }
    if (action == MSG_COUNT || action == MSG_CAPS || action == MSG_OPEN) {
        DWORD devnode = p1;
        if (action == MSG_CAPS) devnode = p2;
        if (action == MSG_OPEN) {
#ifndef WK_WINMM16_HOST_TEST
            if (mediaRemoving) return MMSYSERR_NOTENABLED;
#endif
            if (!p1 || (d == WK_AUDIO_MIDI_OUT && (p2 & MIDI_IO_COOKED))) return open(d, dev, user, p1, p2, NULL);
            devnode = isMidi(d) ? ((const WK_MIDI_OPEN16 FAR *)p1)->Devnode :
                ((const WK_WAVE_OPEN16 FAR *)p1)->Devnode;
        }
        c = direction(d, devnode);
        if (!c) return action == MSG_COUNT ? 0 : MMSYSERR_NOTENABLED;
        ++c->Readers;
        if (action == MSG_COUNT) resultValue = freeze(c) ? c->Count : 0;
        else if (action == MSG_CAPS) resultValue = caps(d, dev, p1, p2);
        else {
            OWNER *owner = own();
            resultValue = owner ? open(d, dev, user, p1, p2, owner) : MMSYSERR_NOMEM;
            disown(owner);
        }
        --c->Readers;
        releaseDirection(c);
        return resultValue;
    }
    if (i >= STREAMS) return MMSYSERR_INVALHANDLE;
    s = &streams[i];
    if (!user || !s->Id || s->Direction != d || s->HandleId != user) return MMSYSERR_INVALHANDLE;
    c = s->Presentation;
    if (action == MSG_POSITION) return position(s, (LPMMTIME)p1, p2);
    if (action == MSG_GETVOLUME || action == MSG_SETVOLUME) return streamVolume(s, action == MSG_SETVOLUME, p1);
    /* Until one of these succeeds: ownerLeft. */
    if (action == MSG_RESET || action == MSG_CLOSE) s->Refused = TRUE;
    result = settleClient(s, user);
    if (result != MMSYSERR_NOERROR) return result;
    if (action == MSG_ADD || action == MSG_DATA) {
        if (!c->Enabled) return MMSYSERR_NOTENABLED;
        return add(s, p1, action == MSG_DATA);
    }
    /* Wait only while the pump is in the transport. A callback reentering
     * this stream still sees Busy and cannot wait for its own return. */
    start = GetTickCount();
    while (s->PumpWaiting && task && GetCurrentTask() != task && IsTask(task) &&
           GetTickCount() - start < PUMP_WAIT_MS) DirectedYield(task);
    if (!s->Id || s->HandleId != user) return MMSYSERR_INVALHANDLE;
    if (action == MSG_CLOSE && queuedHeaders(s))
        return isMidi(d) ? WK_MIDIERR_STILLPLAYING : WAVERR_STILLPLAYING;
    if (s->Busy) return MMSYSERR_ALLOCATED;
    s->Busy = TRUE;
    switch (action) {
    case MSG_CLOSE:
        result = closeStream(s);
        if (result == MMSYSERR_NOERROR) return result;
        break;
    case MSG_RESET:
        result = s->Mixer ? resetClient(s) : cancel(s, TRUE, !isInput(d) && c->Enabled);
        if (result == MMSYSERR_NOERROR) s->Refused = FALSE;
        break;
    case MSG_STOP: result = cancel(s, FALSE, FALSE); break;
    case MSG_START: case MSG_PAUSE:
        if (!c->Enabled || !s->Live || s->Failed || s->Shown != c->Epoch) { result = MMSYSERR_NOTENABLED; break; }
        if (s->Mixer) { result = runClient(s, action == MSG_START); break; }
        result = status(control(s, WK_VXD_AUDIO_STATE, action == MSG_START ? WK_AUDIO_RUN : WK_AUDIO_PAUSE));
        if (!result) {
            s->Running = action == MSG_START;
            if (s->Running) {
                if (isInput(d)) {
                    while (s->Count < PACKETS &&
                           queue(s, s->Io, isMidi(d) ? MIDI_BYTES : wavePacketBytes(s), 0) == WK_AUDIO_OK) ;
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

DWORD FAR PASCAL __loadds mxdMessage(UINT dev, UINT msg, DWORD user, DWORD p1, DWORD p2)
{
    return mixerMessage16(dev, msg, user, p1, p2);
}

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
    BOOL ended;
    (void)id;
    (void)driver;
    (void)p1;
    (void)p2;
    if (freeing) return 0;
    switch (message) {
    case DRV_LOAD:
        if (!loads && !registered) {
            WNDCLASS wc;
            memset(&wc, 0, sizeof(wc));
            wc.lpfnWndProc = windowProc;
            wc.hInstance = instance;
            wc.lpszClassName = windowClass;
            if (!RegisterClass(&wc)) return 0;
            registered = TRUE;
        }
        ++loads;
        return 1;
    case DRV_FREE:
        if (loads == 1) {
            DIRECTION *c;
            if (handles || opening) return 0;
            for (c = directions; c; c = c->Next)
                if (c->Readers || c->Handles) return 0;
            /* A pin that cannot be given back yet: the driver stays, and
             * its pump, which holds the module, goes on trying. */
            closeOrphans();
            dropOwed();
            if (closesOwed()) {
                runPump();
                return 0;
            }
        }
        if (loads && !--loads) {
            freeing = TRUE;
            closeOrphans();
            ended = pumpEnded();
            closeMixers();
            while (directions) {
                directions->Exiting = TRUE;
                releaseDirection(directions);
            }
            /* A pump that is still there keeps the module and its class. */
            if (ended) {
                UnregisterClass(windowClass, instance);
                registered = FALSE;
                /* The caller's own reference still keeps the module. */
                if (held) FreeLibrary(held);
                held = NULL;
            }
            freeing = FALSE;
        }
        return 1;
    case DRV_OPEN: case DRV_CLOSE: case DRV_ENABLE: case DRV_DISABLE:
    case DRV_INSTALL: case DRV_REMOVE:
        return 1;
    default: return 0;
    }
}
