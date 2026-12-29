/* NT WinMM MIDI over hosted KS (design record 0049). This file is included
 * by wdmwave.c to share its NT KS helpers and WinMM module lifetime.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wavemidi_bytes.h"

/* Windows 2000 DDK mmddk.h, x86 MIDI message and open-descriptor ABI. */
#define MODM_GETNUMDEVS 1
#define MODM_GETDEVCAPS 2
#define MODM_OPEN 3
#define MODM_CLOSE 4
#define MODM_DATA 7
#define MODM_LONGDATA 8
#define MODM_RESET 9
#define MIDM_GETNUMDEVS 53
#define MIDM_GETDEVCAPS 54
#define MIDM_OPEN 55
#define MIDM_CLOSE 56
#define MIDM_ADDBUFFER 59
#define MIDM_START 60
#define MIDM_STOP 61
#define MIDM_RESET 62
#define MIDI_IO_COOKED 2
/* Windows 2000 DDK mmsystem.h. Older user headers omit this constant. */
#ifndef MOD_MIDIPORT
#define MOD_MIDIPORT 1
#endif

typedef struct {
    HANDLE Handle;
    DWORD_PTR Callback, Instance;
} MIDI_OPEN;

typedef struct {
    GUID Major, Sub, Specifier;
} MIDI_SIGNATURE;

static const MIDI_SIGNATURE midiSignature = {
    {0xE725D360, 0x62CC, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0, 0}},
    {0x1D262760, 0xE957, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0, 0}},
    {0x0F6417D6, 0xC318, 0x11D0, {0xA4, 0x3F, 0, 0xA0, 0xC9, 0x22, 0x31, 0x96}}
};

typedef struct MIDI_ENDPOINT {
    struct MIDI_ENDPOINT *Next;
    char Key[12], Path[40];
    WCHAR Target[160], Name[MAXPNAMELEN];
    ULONG Pin;
    unsigned NameRank;
    BOOL Stale;
} MIDI_ENDPOINT;

static MIDI_ENDPOINT *midiEndpoints[2];
static UINT midiCount[2];
static BOOL midiEnumerated;
static unsigned driverLoads;

static void midiForget(void)
{
    unsigned i;
    for (i = 0; i < 2; ++i) {
        while (midiEndpoints[i]) {
            MIDI_ENDPOINT *ep = midiEndpoints[i];
            midiEndpoints[i] = ep->Next;
            GlobalFree(ep);
        }
        midiCount[i] = 0;
    }
    midiEnumerated = FALSE;
}

/* Only an audio-category interface is a KS filter; a COM port's driver need
 * never complete an open's KS request.  The host writes the GUID's text. */
static BOOL midiCategory(HKEY key)
{
    static const char *const audio[] = {
        "{6994AD04-93EF-11D0-A3CC-00A0C9223196}",   /* KSCATEGORY_AUDIO */
        "{65E8773E-8F56-11D0-A3B9-00A0C9223196}",   /* _RENDER */
        "{65E8773D-8F56-11D0-A3B9-00A0C9223196}",   /* _CAPTURE */
        "{DFF220F3-F70F-11D0-B917-00A0C9223196}" }; /* _SYNTHESIZER */
    char text[40];
    DWORD type, bytes = sizeof(text);
    unsigned i;
    if (RegQueryValueEx(key, "Category", NULL, &type, (BYTE *)text, &bytes) ||
        type != REG_SZ || bytes != 39) return FALSE;
    text[38] = 0;
    for (i = 0; i < 4; ++i)
        if (!lstrcmpi(text, audio[i])) return TRUE;
    return FALSE;
}

static BOOL midiEntry(HKEY key, MIDI_ENDPOINT *ep)
{
    DWORD enabled, type, bytes = sizeof(enabled);
    if (RegQueryValueEx(key, "Enabled", NULL, &type, (BYTE *)&enabled, &bytes) ||
        type != REG_DWORD || bytes != sizeof(enabled) || !enabled) return FALSE;
    bytes = sizeof(ep->Path);
    if (RegQueryValueEx(key, "Path", NULL, &type, (BYTE *)ep->Path, &bytes) ||
        type != REG_SZ || !bytes || !ep->Path[0] || ep->Path[bytes - 1]) return FALSE;
    bytes = sizeof(ep->Target);
    return !RegQueryValueExW(key, L"Target", NULL, &type, (BYTE *)ep->Target, &bytes) &&
           type == REG_SZ && bytes >= sizeof(WCHAR) && !(bytes % sizeof(WCHAR)) &&
           ep->Target[0] && !ep->Target[bytes / sizeof(WCHAR) - 1];
}

static BOOL midiNameValue(HKEY key, const WCHAR *value, WCHAR *name)
{
    DWORD type, bytes, i;
    WCHAR *text;
    BOOL ok;
    if (RegQueryValueExW(key, value, NULL, &type, NULL, &bytes) ||
        type != REG_SZ || bytes < sizeof(WCHAR) || bytes % sizeof(WCHAR)) return FALSE;
    text = GlobalAlloc(GMEM_FIXED, bytes);
    if (!text) return FALSE;
    ok = !RegQueryValueExW(key, value, NULL, &type, (BYTE *)text, &bytes) &&
         type == REG_SZ && bytes >= sizeof(WCHAR) && bytes % sizeof(WCHAR) == 0 && text[0];
    if (ok) {
        for (i = 0; i < MAXPNAMELEN - 1 && i < bytes / sizeof(WCHAR) && text[i]; ++i) name[i] = text[i];
        name[i] = 0;
    }
    GlobalFree(text);
    return ok;
}

static unsigned midiName(HKEY key, WCHAR *name)
{
    HKEY params;
    if (!RegOpenKey(key, "Device Parameters", &params)) {
        BOOL found = midiNameValue(params, L"FriendlyName", name);
        RegCloseKey(params);
        if (found) return 3;
    }
    if (midiNameValue(key, L"FriendlyName", name)) return 2;
    return midiNameValue(key, L"Reference", name) ? 1 : 0;
}

static BOOL midiProperty(HANDLE h, ULONG pin, ULONG id, void *out, ULONG bytes, ULONG *got)
{
    KSP_PIN p;
    memset(&p, 0, sizeof(p));
    p.PinId = pin;
    return property(h, &KSPROPSETID_Pin, id, 1, &p, sizeof(p), out, bytes, got);
}

static BOOL midiPinValue(HANDLE h, ULONG pin, ULONG id, ULONG *value)
{
    ULONG bytes;
    return midiProperty(h, pin, id, value, sizeof(*value), &bytes) && bytes == sizeof(*value);
}

static unsigned midiPinFlow(HANDLE filter, ULONG pin)
{
    ULONG flow, comm, bytes, capacity;
    if (!midiPinValue(filter, pin, 2, &flow) || (flow != 1 && flow != 2) ||
        !midiPinValue(filter, pin, 7, &comm) || (comm != 1 && comm != 3)) return 0;
    for (capacity = 512; capacity <= 0x40000000UL; capacity *= 2) {
        BYTE *ranges = GlobalAlloc(GMEM_FIXED, capacity);
        DWORD error;
        BOOL ok;
        if (!ranges) return 0;
        ok = midiProperty(filter, pin, 3, ranges, capacity, &bytes);
        error = ok ? ERROR_SUCCESS : GetLastError();
        if (ok && (bytes > capacity || !midiRanges(ranges, bytes, &midiSignature))) flow = 0;
        GlobalFree(ranges);
        if (ok) return flow;
        if (error != ERROR_MORE_DATA && error != ERROR_INSUFFICIENT_BUFFER) break;
    }
    return 0;
}

static HANDLE midiFilter(const MIDI_ENDPOINT *ep)
{
    return CreateFile(ep->Path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
}

static void midiRemember(unsigned direction, const MIDI_ENDPOINT *candidate)
{
    MIDI_ENDPOINT **next = &midiEndpoints[direction], *ep;
    while ((ep = *next) != NULL) {
        if (ep->Pin == candidate->Pin && !lstrcmpiW(ep->Target, candidate->Target)) {
            if (candidate->NameRank > ep->NameRank) {
                memcpy(ep->Name, candidate->Name, sizeof(ep->Name));
                ep->NameRank = candidate->NameRank;
            }
            return;
        }
        next = &ep->Next;
    }
    ep = GlobalAlloc(GMEM_FIXED, sizeof(*ep));
    if (!ep) return;
    *ep = *candidate;
    *next = ep;
    ++midiCount[direction];
}

/* enumLock covers the complete frozen snapshot, including stale marks. */
static void midiEnumerate(void)
{
    HKEY list, key;
    DWORD i;
    MIDI_ENDPOINT ep;
    if (midiEnumerated) return;
    midiEnumerated = TRUE;
    startHost();
    if (RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &list)) return;
    for (i = 0; ; ++i) {
        LONG result;
        HANDLE filter;
        ULONG pins, pin;
        memset(&ep, 0, sizeof(ep));
        result = RegEnumKey(list, i, ep.Key, sizeof(ep.Key));
        if (result == ERROR_MORE_DATA) continue;
        if (result) break;
        if (RegOpenKey(list, ep.Key, &key)) continue;
        if (!midiCategory(key) || !midiEntry(key, &ep)) { RegCloseKey(key); continue; }
        ep.NameRank = midiName(key, ep.Name);
        RegCloseKey(key);
        filter = midiFilter(&ep);
        if (filter == INVALID_HANDLE_VALUE) continue;
        if (midiPinValue(filter, 0, 1, &pins)) {
            for (pin = 0; pin < pins; ++pin) {
                unsigned flow = midiPinFlow(filter, pin);
                if (flow) {
                    ep.Pin = pin;
                    midiRemember(flow - 1, &ep);
                }
            }
        }
        CloseHandle(filter);
    }
    RegCloseKey(list);
}

static MIDI_ENDPOINT *midiEndpoint(unsigned capture, UINT id)
{
    MIDI_ENDPOINT *ep = midiEndpoints[capture];
    while (ep && id) { ep = ep->Next; --id; }
    return ep;
}

static BOOL midiSameEntry(const MIDI_ENDPOINT *ep)
{
    MIDI_ENDPOINT now;
    char key[sizeof(HOST_KEY) + sizeof(ep->Key) + 1];
    HKEY h;
    BOOL same;
    lstrcpy(key, HOST_KEY "\\");
    lstrcpy(key + sizeof(HOST_KEY), ep->Key);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, key, &h)) return FALSE;
    same = midiEntry(h, &now) && !lstrcmpi(ep->Path, now.Path) && !lstrcmpiW(ep->Target, now.Target);
    RegCloseKey(h);
    return same;
}

/* The frozen snapshot, made when there is none, with enumLock held. */
static void midiEnter(void)
{
    EnterCriticalSection(&enumLock);
    midiEnumerate();
}

static void midiLeave(void)
{
    LeaveCriticalSection(&enumLock);
}

static DWORD midiCaps(unsigned capture, UINT id, void *out, DWORD bytes)
{
    MIDI_ENDPOINT *ep;
    union { MIDIOUTCAPSW Out; MIDIINCAPSW In; } caps;
    DWORD size = capture ? sizeof(caps.In) : sizeof(caps.Out);
    midiEnter();
    ep = midiEndpoint(capture, id);
    if (ep && out) {
        memset(&caps, 0, sizeof(caps));
        if (capture) {
            caps.In.vDriverVersion = 0x100;
            memcpy(caps.In.szPname, ep->Name, sizeof(ep->Name));
        } else {
            caps.Out.vDriverVersion = 0x100;
            caps.Out.wTechnology = MOD_MIDIPORT;
            caps.Out.wChannelMask = 0xffff;
            memcpy(caps.Out.szPname, ep->Name, sizeof(ep->Name));
        }
        memcpy(out, &caps, bytes < size ? bytes : size);
    }
    midiLeave();
    return !ep ? MMSYSERR_BADDEVICEID : !out ? MMSYSERR_INVALPARAM : MMSYSERR_NOERROR;
}

static DWORD midiCreatePin(HANDLE filter, ULONG id, HANDLE *pin)
{
    struct { KSPIN_CONNECT Connect; KSDATAFORMAT Format; } request;
    BYTE name[sizeof(pinName) + sizeof(request)];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    if (!ntCreateFile) return MMSYSERR_ERROR;
    memset(&request, 0, sizeof(request));
    request.Connect.Interface.Set = KSINTERFACESETID_Standard;
    request.Connect.Medium.Set = KSMEDIUMSETID_Standard;
    request.Connect.PinId = id;
    request.Connect.Priority.PriorityClass = 0x40000000;
    request.Connect.Priority.PrioritySubClass = 1;
    request.Format.FormatSize = sizeof(request.Format);
    request.Format.MajorFormat = midiSignature.Major;
    request.Format.SubFormat = midiSignature.Sub;
    request.Format.Specifier = midiSignature.Specifier;
    memcpy(name, pinName, sizeof(pinName) - sizeof(WCHAR));
    memcpy(name + sizeof(pinName) - sizeof(WCHAR), &request, sizeof(request));
    u.Length = u.MaximumLength = sizeof(name) - sizeof(WCHAR);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;
    io.Status = 0;
    status = ntCreateFile(pin, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE,
                          &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    if (status >= 0 && io.Status < 0) status = io.Status;
    if (status >= 0 && *pin) return MMSYSERR_NOERROR;
    *pin = NULL;
    /* Windows 2000 DDK ntstatus.h. */
    switch ((ULONG)status) {
    case 0x80000011UL: /* STATUS_DEVICE_BUSY */
    case 0xc0000043UL: /* STATUS_SHARING_VIOLATION */
        return MMSYSERR_ALLOCATED;
    case 0xc0000017UL: /* STATUS_NO_MEMORY */
    case 0xc0000044UL: /* STATUS_QUOTA_EXCEEDED */
    case 0xc000009aUL: /* STATUS_INSUFFICIENT_RESOURCES */
    case 0xc000012dUL: /* STATUS_COMMITMENT_LIMIT */
        return MMSYSERR_NOMEM;
    case 0xc000000eUL: /* STATUS_NO_SUCH_DEVICE */
    case 0xc0000034UL: /* STATUS_OBJECT_NAME_NOT_FOUND */
    case 0xc000003aUL: /* STATUS_OBJECT_PATH_NOT_FOUND */
    case 0xc000009dUL: /* STATUS_DEVICE_NOT_CONNECTED */
    case 0xc00002b6UL: /* STATUS_DEVICE_REMOVED */
        return MMSYSERR_NOTENABLED;
    }
    return MMSYSERR_ERROR;
}
#define MIDI_PACKET 512
#define MIDI_DRAIN_MS 5000
#define MIDI_COMMAND_MS 16000
enum { MIDI_IDLE, MIDI_START, MIDI_STOP, MIDI_RESET, MIDI_CLOSE };

typedef struct MIDI_QUEUE {
    struct MIDI_QUEUE *Next;
    MIDIHDR *Header;                  /* NULL for a packed short message */
    DWORD Offset, Packed;
} MIDI_QUEUE;

typedef struct {
    MIDI_OPEN Client;
    DWORD Flags;
    HANDLE Filter, Pin, Thread, Wake, Changed;
    DWORD ThreadId;
    CRITICAL_SECTION Lock;
    MIDI_QUEUE *Head, *Tail;
    unsigned Capture, Command, Changing;
    DWORD Result;
    BOOL Failed, Running, Pending, DropSysEx, CommandWaiter, StopIncomplete;
    KSSTREAM_HEADER Header;
    OVERLAPPED Io;
    BYTE Packet[MIDI_PACKET];
    MidiParser Parser;
    MidiNotes Notes;
    DWORD Elapsed, BufferTime;
    DWORD Submitted;
} MIDI_STREAM;

static void midiCallback(MIDI_STREAM *s, DWORD message, DWORD_PTR data, DWORD time)
{
    if (driverCallback)
        driverCallback(s->Client.Callback, HIWORD(s->Flags), s->Client.Handle,
                       message, s->Client.Instance, data, time);
}

static MIDI_QUEUE *midiHead(MIDI_STREAM *s)
{
    MIDI_QUEUE *q;
    EnterCriticalSection(&s->Lock);
    q = s->Head;
    LeaveCriticalSection(&s->Lock);
    return q;
}

static void midiReturn(MIDI_STREAM *s, DWORD message, DWORD time)
{
    MIDI_QUEUE *q;
    MIDIHDR *h;
    EnterCriticalSection(&s->Lock);
    q = s->Head;
    s->Head = q->Next;
    if (!s->Head) s->Tail = NULL;
    h = q->Header;
    if (h) h->dwFlags = (h->dwFlags & ~MHDR_INQUEUE) | MHDR_DONE;
    LeaveCriticalSection(&s->Lock);
    GlobalFree(q);
    if (h) midiCallback(s, message, (DWORD_PTR)h, time);
}

static void midiInput(void *context, unsigned kind, unsigned long data, unsigned long time)
{
    MIDI_STREAM *s = context;
    MIDI_QUEUE *q;
    MIDIHDR *h;
    if (kind == MIDI_SHORT || kind == MIDI_BAD) {
        midiCallback(s, kind == MIDI_SHORT ? MIM_DATA : MIM_ERROR, data, time);
        return;
    }
    if (kind == MIDI_SYSEX_BEGIN) s->DropSysEx = FALSE;
    if (s->DropSysEx) return;
    q = midiHead(s);
    if (!q) { s->DropSysEx = TRUE; return; }
    h = q->Header;
    if (kind == MIDI_SYSEX_ABORT) {
        if (h->dwBytesRecorded) midiReturn(s, MIM_LONGERROR, s->BufferTime);
        return;
    }
    if (!h->dwBytesRecorded) s->BufferTime = time;
    h->lpData[h->dwBytesRecorded++] = (char)data;
    if (kind == MIDI_SYSEX_END || h->dwBytesRecorded == h->dwBufferLength)
        midiReturn(s, MIM_LONGDATA, s->BufferTime);
}

static void midiCapturePacket(MIDI_STREAM *s)
{
    ULONG offset, used = s->Header.DataUsed;
    DWORD time = s->Elapsed;
    if (s->Header.Size != sizeof(s->Header) || s->Header.Data != s->Packet ||
        s->Header.FrameExtent != sizeof(s->Packet) || used > sizeof(s->Packet)) goto malformed;
    for (offset = 0; offset < used;) {
        ULONG size = midiEventSize(s->Packet + offset, used - offset);
        if (used - offset >= sizeof(DWORD)) time += midiWord(s->Packet + offset);
        if (!size) goto malformed;
        offset += size;
    }
    for (offset = 0; offset < used;) {
        BYTE *event = s->Packet + offset;
        ULONG count = midiWord(event + 4), i;
        s->Elapsed += midiWord(event);
        for (i = 0; i < count; ++i)
            midiByte(&s->Parser, event[MIDI_EVENT_HEADER + i], s->Elapsed, midiInput, s);
        offset += midiEventSize(event, used - offset);
    }
    return;

malformed:
    s->Elapsed = time;
    if (s->Parser.SysEx) midiInput(s, MIDI_SYSEX_ABORT, 0, s->Elapsed);
    memset(&s->Parser, 0, sizeof(s->Parser));
    midiCallback(s, MIM_ERROR, 0, s->Elapsed);
}

/* The worker alone submits, cancels and retires its OVERLAPPED. */
static BOOL midiIssue(MIDI_STREAM *s, DWORD length)
{
    DWORD bytes = 0;
    BOOL ok;
    HANDLE event = s->Io.hEvent;
    memset(&s->Io, 0, sizeof(s->Io));
    s->Io.hEvent = event;
    ResetEvent(event);
    memset(&s->Header, 0, sizeof(s->Header));
    s->Header.Size = sizeof(s->Header);
    s->Header.Data = s->Packet;
    s->Header.FrameExtent = s->Capture ? sizeof(s->Packet) : length;
    s->Header.DataUsed = s->Capture ? 0 : length;
    ok = DeviceIoControl(s->Pin, s->Capture ? IOCTL_KS_READ_STREAM : IOCTL_KS_WRITE_STREAM,
                         NULL, 0, &s->Header, sizeof(s->Header), &bytes, &s->Io);
    s->Pending = !ok && GetLastError() == ERROR_IO_PENDING;
    return ok || s->Pending;
}

static BOOL midiRetireIo(MIDI_STREAM *s)
{
    DWORD bytes;
    s->Pending = FALSE;
    return GetOverlappedResult(s->Pin, &s->Io, &bytes, FALSE);
}

static BOOL midiStopIo(MIDI_STREAM *s, BOOL capture)
{
    BOOL stopped;

    if (s->Pending && WaitForSingleObject(s->Io.hEvent, 0) == WAIT_OBJECT_0) {
        if (midiRetireIo(s) && capture) midiCapturePacket(s);
    }
    stopped = setState(s->Pin, KSSTATE_STOP);
    s->Running = FALSE;
    if (!s->Pending) return stopped;

    if (WaitForSingleObject(s->Io.hEvent, 0) != WAIT_OBJECT_0) {
        typedef BOOL (WINAPI *CANCELIO)(HANDLE);
        typedef LONG (WINAPI *NTCANCELIO)(HANDLE, IOSB *);
        CANCELIO cancel = (CANCELIO)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "CancelIo");
        if (!cancel || !cancel(s->Pin)) {
            NTCANCELIO ntCancel = (NTCANCELIO)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCancelIoFile");
            IOSB io;
            if (ntCancel) ntCancel(s->Pin, &io);
        }
    }
    /* Keep the request storage and pin owned until the kernel retires it. */
    if (WaitForSingleObject(s->Io.hEvent, MIDI_DRAIN_MS) != WAIT_OBJECT_0) return FALSE;
    if (midiRetireIo(s) && capture) midiCapturePacket(s);
    return stopped;
}

static BOOL midiRun(MIDI_STREAM *s)
{
    ULONG state;
    for (state = KSSTATE_ACQUIRE; state <= KSSTATE_RUN; ++state)
        if (!setState(s->Pin, state)) return FALSE;
    s->Running = TRUE;
    return TRUE;
}

static DWORD midiWriteEvent(MIDI_STREAM *s, DWORD bytes)
{
    DWORD extent = MIDI_EVENT_HEADER + ((bytes + 3) & ~3UL);
    /* KS uses little-endian DWORDs and DWORD-aligned event boundaries. */
    memset(s->Packet, 0, MIDI_EVENT_HEADER);
    s->Packet[4] = (BYTE)bytes;
    s->Packet[5] = (BYTE)(bytes >> 8);
    memset(s->Packet + MIDI_EVENT_HEADER + bytes, 0, extent - MIDI_EVENT_HEADER - bytes);
    return extent;
}

static BOOL midiOutputPacket(MIDI_STREAM *s, const MIDI_QUEUE *q)
{
    DWORD i, count;
    MidiParser speculative = s->Parser;
    BYTE *data = s->Packet + MIDI_EVENT_HEADER;
    if (q->Header) {
        count = q->Header->dwBufferLength - q->Offset;
        if (count > MIDI_PACKET - MIDI_EVENT_HEADER) count = MIDI_PACKET - MIDI_EVENT_HEADER;
        memcpy(data, q->Header->lpData + q->Offset, count);
    } else {
        count = midiShortSize(q->Packed & 255);
        for (i = 0; i < count; ++i) data[i] = (BYTE)(q->Packed >> (8 * i));
    }
    /* A canceled write might have delivered some Note Ons. Only a
     * confirmed packet can retire notes with Note Offs. */
    s->Notes.Confirmed = FALSE;
    for (i = 0; i < count; ++i) midiByte(&speculative, data[i], 0, midiTrack, &s->Notes);
    s->Submitted = count;
    return midiIssue(s, midiWriteEvent(s, count));
}

static void midiOutputDone(MIDI_STREAM *s)
{
    MIDI_QUEUE *q = midiHead(s);
    DWORD i;
    s->Notes.Confirmed = TRUE;
    for (i = 0; i < s->Submitted; ++i)
        midiByte(&s->Parser, s->Packet[MIDI_EVENT_HEADER + i], 0, midiTrack, &s->Notes);
    q->Offset += s->Submitted;
    if (!q->Header || q->Offset == q->Header->dwBufferLength) midiReturn(s, MOM_DONE, 0);
}

static BOOL midiResetWrite(MIDI_STREAM *s, DWORD length)
{
    if (!midiIssue(s, midiWriteEvent(s, length))) return FALSE;
    if (!s->Pending) return TRUE;
    if (WaitForSingleObject(s->Io.hEvent, MIDI_DRAIN_MS) != WAIT_OBJECT_0) {
        midiStopIo(s, FALSE);
        return FALSE;
    }
    return midiRetireIo(s);
}

static BOOL midiSilence(MIDI_STREAM *s)
{
    unsigned channel, note, count = 0;
    BYTE *p = s->Packet + MIDI_EVENT_HEADER;
    for (channel = 0; channel < 16; ++channel) {
        for (note = 0; note < 128; ++note) {
            if (s->Notes.On[channel][note / 8] & (1u << (note % 8))) {
                p[count++] = (BYTE)(0x80 | channel);
                p[count++] = (BYTE)note;
                p[count++] = 0;
                if (count + 3 > MIDI_PACKET - MIDI_EVENT_HEADER) {
                    if (!midiResetWrite(s, count)) return FALSE;
                    count = 0;
                }
            }
        }
        p[count++] = (BYTE)(0xb0 | channel);
        p[count++] = 0x40;
        p[count++] = 0;
        if (count + 3 > MIDI_PACKET - MIDI_EVENT_HEADER) {
            if (!midiResetWrite(s, count)) return FALSE;
            count = 0;
        }
    }
    return !count || midiResetWrite(s, count);
}

static void midiReturnAll(MIDI_STREAM *s, BOOL failed, BOOL retainUnused)
{
    MIDI_QUEUE *q;
    while ((q = midiHead(s)) != NULL) {
        DWORD time = 0, message = MOM_DONE;
        if (s->Capture) {
            BOOL partial = q->Header->dwBytesRecorded != 0;
            if (retainUnused && !partial) break;
            message = partial && failed ? MIM_LONGERROR : MIM_LONGDATA;
            time = partial ? s->BufferTime : s->Elapsed;
        }
        midiReturn(s, message, time);
    }
}

static void midiFail(MIDI_STREAM *s)
{
    EnterCriticalSection(&s->Lock);
    s->Failed = TRUE;
    LeaveCriticalSection(&s->Lock);
    midiStopIo(s, FALSE);
    if (!s->Pending) midiReturnAll(s, TRUE, FALSE);
}

static DWORD midiTransition(MIDI_STREAM *s, unsigned command)
{
    BOOL ok = !s->Failed;
    if (command == MIDI_START) {
        if (s->StopIncomplete) return MIDIERR_NOTREADY;
        if (ok && !s->Running) {
            s->Elapsed = 0;
            ok = midiRun(s);
        }
    } else {
        ok = midiStopIo(s, s->Capture && !s->Failed) && ok;
        s->StopIncomplete = s->Pending;
        if (s->StopIncomplete) return MIDIERR_NOTREADY;
        midiReturnAll(s, !ok, ok && command == MIDI_STOP);
        if (command != MIDI_CLOSE) {
            memset(&s->Parser, 0, sizeof(s->Parser));
            s->DropSysEx = FALSE;
            if (!s->Capture && ok) ok = midiRun(s) && midiSilence(s);
            memset(&s->Notes, 0, sizeof(s->Notes));
        }
    }
    if (!ok && command != MIDI_CLOSE && !s->Failed) midiFail(s);
    return ok || command == MIDI_CLOSE ? MMSYSERR_NOERROR : MMSYSERR_NOTENABLED;
}

static DWORD WINAPI midiWorker(LPVOID context)
{
    MIDI_STREAM *s = context;
    HANDLE events[2];
    BOOL complete = FALSE;
    events[0] = s->Wake;
    events[1] = s->Io.hEvent;
    for (;;) {
        unsigned command;
        MIDI_QUEUE *q;
        EnterCriticalSection(&s->Lock);
        command = s->Command;
        s->Command = MIDI_IDLE;
        LeaveCriticalSection(&s->Lock);
        if (command != MIDI_IDLE) {
            if (command != MIDI_START) {
                if (complete && s->Capture) midiCapturePacket(s);
                complete = FALSE;
            }
            s->Result = midiTransition(s, command);
            SetEvent(s->Changed);
            if (command == MIDI_CLOSE && s->Result == MMSYSERR_NOERROR) return 0;
            continue;
        }
        if (s->Pending && WaitForSingleObject(events[1], 0) == WAIT_OBJECT_0) {
            BOOL ok = midiRetireIo(s);
            if (s->Running) {
                complete = ok;
                if (!ok) midiFail(s);
            } else if (s->Failed) midiReturnAll(s, TRUE, FALSE);
            else if (ok && s->Capture) midiCapturePacket(s);
        }
        if (complete) {
            complete = FALSE;
            if (s->Capture) midiCapturePacket(s);
            else midiOutputDone(s);
            continue;
        }
        q = midiHead(s);
        if (s->Running && !s->Pending && (s->Capture || q)) {
            BOOL ok = TRUE;
            if (!s->Capture && q->Header && !q->Header->dwBufferLength) midiReturn(s, MOM_DONE, 0);
            else {
                ok = s->Capture ? midiIssue(s, 0) : midiOutputPacket(s, q);
                if (ok) complete = !s->Pending;
            }
            if (!ok) midiFail(s);
            continue;
        }
        WaitForMultipleObjects(s->Pending ? 2 : 1, events, FALSE, INFINITE);
    }
}

static void midiDestroy(MIDI_STREAM *s, BOOL notify)
{
    if (s->Thread) CloseHandle(s->Thread);
    if (s->Changed) CloseHandle(s->Changed);
    if (s->Wake) CloseHandle(s->Wake);
    if (s->Io.hEvent) CloseHandle(s->Io.hEvent);
    if (s->Pin) CloseHandle(s->Pin);
    if (s->Filter) CloseHandle(s->Filter);
    if (notify) midiCallback(s, s->Capture ? MIM_CLOSE : MOM_CLOSE, 0, 0);
    DeleteCriticalSection(&s->Lock);
    GlobalFree(s);
}

static DWORD midiOpen(unsigned capture, UINT id, DWORD_PTR *user, const MIDI_OPEN *client, DWORD flags)
{
    MIDI_ENDPOINT *ep;
    MIDI_STREAM *s;
    HANDLE filter = INVALID_HANDLE_VALUE, pin = NULL;
    DWORD status = MMSYSERR_NOTENABLED;
    HMODULE held;
    if (!capture && (flags & MIDI_IO_COOKED)) return MMSYSERR_NOTSUPPORTED;
    if (!user || !client) return MMSYSERR_INVALPARAM;
    midiEnter();
    ep = midiEndpoint(capture, id);
    if (!ep) status = MMSYSERR_BADDEVICEID;
    else if (!ep->Stale) {
        if (!midiSameEntry(ep)) ep->Stale = TRUE;
        else {
            filter = midiFilter(ep);
            if (filter == INVALID_HANDLE_VALUE) {
                DWORD error = GetLastError();
                if (removedError(error) || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) ep->Stale = TRUE;
                else if (error == ERROR_SHARING_VIOLATION || error == ERROR_BUSY) status = MMSYSERR_ALLOCATED;
                else if (error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_OUTOFMEMORY) status = MMSYSERR_NOMEM;
                else status = MMSYSERR_ERROR;
            } else if (midiPinFlow(filter, ep->Pin) != capture + 1 || !midiSameEntry(ep)) ep->Stale = TRUE;
            else status = midiCreatePin(filter, ep->Pin, &pin);
        }
    }
    midiLeave();
    if (!pin) {
        if (filter != INVALID_HANDLE_VALUE) CloseHandle(filter);
        return status;
    }

    s = GlobalAlloc(GPTR, sizeof(*s));
    if (!s) { CloseHandle(pin); CloseHandle(filter); return MMSYSERR_NOMEM; }
    s->Pin = pin;
    s->Filter = filter;
    s->Client = *client;
    s->Flags = flags;
    s->Capture = capture;
    InitializeCriticalSection(&s->Lock);
    s->Io.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    s->Wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s->Changed = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!s->Io.hEvent || !s->Wake || !s->Changed) status = MMSYSERR_NOMEM;
    else if (capture || midiRun(s)) {
        held = holdSelf();
        s->Thread = ownThread(&held, midiWorker, s, &s->ThreadId);
        releaseSelf(held);
        if (s->Thread) {
            *user = (DWORD_PTR)s;
            midiCallback(s, capture ? MIM_OPEN : MOM_OPEN, 0, 0);
            return MMSYSERR_NOERROR;
        }
        status = MMSYSERR_NOMEM;
    }
    else status = MMSYSERR_ERROR;
    if (!capture) setState(pin, KSSTATE_STOP);
    midiDestroy(s, FALSE);
    return status;
}

static DWORD midiQueue(MIDI_STREAM *s, MIDIHDR *header, DWORD value, DWORD size)
{
    MIDI_QUEUE *q;
    DWORD status = MMSYSERR_NOERROR;
    if (!s) return MMSYSERR_INVALHANDLE;
    if (header && (size < FIELD_OFFSET(MIDIHDR, lpNext) || (header->dwBufferLength && !header->lpData) ||
                   (s->Capture && !header->dwBufferLength))) return MMSYSERR_INVALPARAM;
    q = GlobalAlloc(GPTR, sizeof(*q));
    if (!q) return MMSYSERR_NOMEM;
    q->Header = header;
    q->Packed = value;
    EnterCriticalSection(&s->Lock);
    if (header && !(header->dwFlags & MHDR_PREPARED)) status = MIDIERR_UNPREPARED;
    else if (header && (header->dwFlags & MHDR_INQUEUE)) status = MIDIERR_STILLPLAYING;
    else if (s->Failed) status = MMSYSERR_NOTENABLED;
    else if (s->Changing && s->Changing != MIDI_START) status = MIDIERR_NOTREADY;
    else {
        if (header) {
            if (s->Capture) header->dwBytesRecorded = 0;
            header->dwFlags = (header->dwFlags & ~MHDR_DONE) | MHDR_INQUEUE;
        }
        if (s->Tail) s->Tail->Next = q;
        else s->Head = q;
        s->Tail = q;
        SetEvent(s->Wake);
    }
    LeaveCriticalSection(&s->Lock);
    if (status) GlobalFree(q);
    return status;
}

static DWORD midiCommand(MIDI_STREAM *s, unsigned command)
{
    MIDI_QUEUE *q;
    DWORD result;
    if (!s) return MMSYSERR_INVALHANDLE;
    EnterCriticalSection(&s->Lock);
    if (command == MIDI_CLOSE) {
        for (q = s->Head; q && !q->Header; q = q->Next) {}
        if (q) { LeaveCriticalSection(&s->Lock); return MIDIERR_STILLPLAYING; }
    }
    /* A synchronous command issued on the callback thread cannot wait
     * for itself. WinMM callbacks may add buffers and signal the client. */
    if (s->CommandWaiter || (s->Changing && s->Changing != command) ||
        GetCurrentThreadId() == s->ThreadId) {
        LeaveCriticalSection(&s->Lock);
        return MIDIERR_NOTREADY;
    }
    /* A timed-out caller can collect the same command's result on retry. */
    s->CommandWaiter = TRUE;
    if (!s->Changing) {
        s->Changing = s->Command = command;
        SetEvent(s->Wake);
    }
    LeaveCriticalSection(&s->Lock);
    if (WaitForSingleObject(s->Changed, MIDI_COMMAND_MS) != WAIT_OBJECT_0) {
        EnterCriticalSection(&s->Lock);
        s->CommandWaiter = FALSE;
        LeaveCriticalSection(&s->Lock);
        return MIDIERR_NOTREADY;
    }
    if (command == MIDI_CLOSE && s->Result == MMSYSERR_NOERROR) {
        WaitForSingleObject(s->Thread, INFINITE);
        midiDestroy(s, TRUE);
        return MMSYSERR_NOERROR;
    }
    EnterCriticalSection(&s->Lock);
    result = s->Result;
    s->Changing = MIDI_IDLE;
    s->CommandWaiter = FALSE;
    LeaveCriticalSection(&s->Lock);
    return result;
}

static DWORD midiNumDevices(unsigned capture)
{
    DWORD n;
    midiEnter();
    n = midiCount[capture];
    midiLeave();
    return n;
}

DWORD APIENTRY modMessage(UINT id, UINT message, DWORD_PTR user, DWORD_PTR p1, DWORD_PTR p2)
{
    MIDI_STREAM *s = (MIDI_STREAM *)user;
    switch (message) {
    case MODM_GETNUMDEVS: return midiNumDevices(0);
    case MODM_GETDEVCAPS: return midiCaps(0, id, (void *)p1, p2);
    case MODM_OPEN: return midiOpen(0, id, (DWORD_PTR *)user, (const MIDI_OPEN *)p1, p2);
    case MODM_CLOSE: return midiCommand(s, MIDI_CLOSE);
    case MODM_DATA:
        if (!midiShortSize(p1 & 255)) return MMSYSERR_INVALPARAM;
        return midiQueue(s, NULL, p1, 0);
    case MODM_LONGDATA:
        return p1 ? midiQueue(s, (MIDIHDR *)p1, 0, p2) : MMSYSERR_INVALPARAM;
    case MODM_RESET: return midiCommand(s, MIDI_RESET);
    }
    return MMSYSERR_NOTSUPPORTED;
}

DWORD APIENTRY midMessage(UINT id, UINT message, DWORD_PTR user, DWORD_PTR p1, DWORD_PTR p2)
{
    MIDI_STREAM *s = (MIDI_STREAM *)user;
    switch (message) {
    case MIDM_GETNUMDEVS: return midiNumDevices(1);
    case MIDM_GETDEVCAPS: return midiCaps(1, id, (void *)p1, p2);
    case MIDM_OPEN: return midiOpen(1, id, (DWORD_PTR *)user, (const MIDI_OPEN *)p1, p2);
    case MIDM_CLOSE: return midiCommand(s, MIDI_CLOSE);
    case MIDM_ADDBUFFER:
        return p1 ? midiQueue(s, (MIDIHDR *)p1, 0, p2) : MMSYSERR_INVALPARAM;
    case MIDM_START: return midiCommand(s, MIDI_START);
    case MIDM_STOP: return midiCommand(s, MIDI_STOP);
    case MIDM_RESET: return midiCommand(s, MIDI_RESET);
    }
    return MMSYSERR_NOTSUPPORTED;
}
