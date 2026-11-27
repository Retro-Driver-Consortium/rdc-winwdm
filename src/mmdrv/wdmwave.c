/* WDMWAVE.DLL - WinMM wave and MIDI driver for native NT 3.1 - 4.0. It plays and
 * records through the Kernel Streaming filters of the WINWDM driver host
 * (WDMHOST.SYS), so ordinary waveOut/waveIn programs use hosted, unchanged
 * PortCls drivers.
 *
 * WinMM loads the DLL from the [Drivers32] waveN entries and calls
 * DriverProc, wodMessage and widMessage. Each waveOut/waveIn device is the
 * render or capture pin of a "Wave" filter the host registered under
 * HKLM\System\CurrentControlSet\Services\WDMHOST\Interfaces. An open device
 * owns a KS pin and a worker thread that converts between the application's
 * PCM format and the pin's (channels, 8/16 bit, sample rate by linear
 * interpolation), keeps up to PACKETS stream requests in flight and returns
 * the wave headers in order with WOM_DONE / WIM_DATA. The Drivers32 midiN
 * entries use modMessage and midMessage over the hosted KS MIDI pins.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <mmsystem.h>
#include <winioctl.h>
#include <string.h>

/* ------------------------------------------------ driver interface (mmddk) */
#define DRV_LOAD_ 1
#define DRV_ENABLE_ 2
#define DRV_OPEN_ 3
#define DRV_CLOSE_ 4
#define DRV_DISABLE_ 5
#define DRV_FREE_ 6
#define DRV_CONFIGURE_ 7
#define DRV_QUERYCONFIGURE_ 8
#define DRV_INSTALL_ 9
#define DRV_REMOVE_ 10
#define WODM_GETNUMDEVS 3
#define WODM_GETDEVCAPS 4
#define WODM_OPEN 5
#define WODM_CLOSE 6
#define WODM_PREPARE 7
#define WODM_UNPREPARE 8
#define WODM_WRITE 9
#define WODM_PAUSE 10
#define WODM_RESTART 11
#define WODM_RESET 12
#define WODM_GETPOS 13
#define WODM_GETPITCH 14
#define WODM_SETPITCH 15
#define WODM_GETVOLUME 16
#define WODM_SETVOLUME 17
#define WODM_GETPLAYBACKRATE 18
#define WODM_SETPLAYBACKRATE 19
#define WODM_BREAKLOOP 20
#define WIDM_GETNUMDEVS 50
#define WIDM_GETDEVCAPS 51
#define WIDM_OPEN 52
#define WIDM_CLOSE 53
#define WIDM_PREPARE 54
#define WIDM_UNPREPARE 55
#define WIDM_ADDBUFFER 56
#define WIDM_START 57
#define WIDM_STOP 58
#define WIDM_RESET 59
#define WIDM_GETPOS 60

typedef struct {
    HWAVE hWave;
    LPWAVEFORMAT lpFormat;
    DWORD dwCallback;
    DWORD dwInstance;
} OPENDESC;

typedef BOOL (WINAPI *DRIVERCALLBACK)(DWORD_PTR, DWORD, HANDLE, DWORD, DWORD_PTR, DWORD_PTR, DWORD_PTR);
typedef LRESULT (WINAPI *DEFDRIVERPROC)(DWORD, HANDLE, UINT, LPARAM, LPARAM);

/* ----------------------------------------------------- Kernel Streaming */
#define IOCTL_KS_PROPERTY CTL_CODE(0x2f, 0x000, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_WRITE_STREAM CTL_CODE(0x2f, 0x004, METHOD_NEITHER, FILE_WRITE_ACCESS)
#define IOCTL_KS_READ_STREAM CTL_CODE(0x2f, 0x005, METHOD_NEITHER, FILE_READ_ACCESS)

typedef struct { GUID Set; ULONG Id; ULONG Flags; } KSPROPERTY;
typedef struct { KSPROPERTY Property; ULONG PinId; ULONG Reserved; } KSP_PIN;
typedef struct { ULONG Size; ULONG Count; } KSMULTIPLE_ITEM;
typedef struct { ULONG PriorityClass; ULONG PrioritySubClass; } KSPRIORITY;
typedef struct { KSPROPERTY Interface; KSPROPERTY Medium; ULONG PinId; HANDLE PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; } KSDATAFORMAT;
typedef struct { KSDATAFORMAT DataRange; ULONG MaximumChannels, MinimumBitsPerSample, MaximumBitsPerSample,
                 MinimumSampleFrequency, MaximumSampleFrequency; } KSDATARANGE_AUDIO;
#pragma pack(push, 1)
typedef struct { WORD wFormatTag, nChannels; DWORD nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; } WAVEFMT;
#pragma pack(pop)
typedef struct { KSDATAFORMAT DataFormat; WAVEFMT WaveFormatEx; UCHAR Pad[6]; } KSDATAFORMAT_WAVE;
typedef struct { LONGLONG Time; ULONG Numerator, Denominator; } KSTIME;
typedef struct { ULONG Size, TypeSpecificFlags; KSTIME PresentationTime; LONGLONG Duration;
                 ULONG FrameExtent, DataUsed; PVOID Data; ULONG OptionsFlags; ULONG Pad; } KSSTREAM_HEADER;
typedef struct { ULONGLONG PlayOffset, WriteOffset; } KSAUDIO_POSITION;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } USTRING;
typedef struct { ULONG Length; HANDLE RootDirectory; USTRING *ObjectName; ULONG Attributes; PVOID Sd, Qos; } OBJATTR;
typedef struct { LONG Status; ULONG Information; } IOSB;
typedef LONG (WINAPI *NTCREATEFILE)(PHANDLE, ACCESS_MASK, OBJATTR *, IOSB *, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);

static const GUID KSPROPSETID_Pin = {0x8C134960, 0x51AD, 0x11CF, {0x87, 0x8A, 0x94, 0xF8, 0x01, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Connection = {0x1D58C920, 0xAC9B, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSPROPSETID_Audio = {0x45FFAAA0, 0x6E1B, 0x11D0, {0xBC, 0xF2, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID KSINTERFACESETID_Standard = {0x1A8766A0, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSMEDIUMSETID_Standard = {0x4747B320, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSDATAFORMAT_TYPE_AUDIO = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID KSDATAFORMAT_SUBTYPE_PCM = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID KSDATAFORMAT_SPECIFIER_WAVEFORMATEX = {0x05589f81, 0xc356, 0x11ce, {0xbf, 0x01, 0x00, 0xaa, 0x00, 0x55, 0x59, 0x5a}};
static const WCHAR pinName[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";

#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST\\Interfaces"
#define MAXDEV 4
#define PACKETS 8
#define PACKET_MS 20
#define KSSTATE_STOP 0
#define KSSTATE_ACQUIRE 1
#define KSSTATE_PAUSE 2
#define KSSTATE_RUN 3

typedef struct {
    char Path[64];
    char Name[32];                     /* the INF's FriendlyName of the filter, if any */
    ULONG Pin;
    ULONG MinRate, MaxRate, MaxChannels, MinBits, MaxBits;
} ENDPOINT;

/* Linear-interpolation sample-rate converter over 16-bit stereo frames. */
typedef struct {
    ULONG Step;                        /* source frames per output frame, 16.16 */
    ULONG Phase;                       /* position between A and B, 16.16; >= 65536: advance */
    int A[2], B[2];
    int Have;                          /* source frames read so far (0, 1, 2+) */
} RESAMPLER;

typedef struct {
    KSSTREAM_HEADER Header;
    OVERLAPPED Ov;
    BYTE *Data;
    ULONG Bytes;                       /* device bytes in the request */
    LPWAVEHDR Last;                    /* render: headers up to this one finish with the request */
    ULONG ClientBytes;                 /* render: client bytes carried */
    BOOL Busy;
} PACKET;

typedef struct STREAM {
    BOOL Capture;
    ENDPOINT Ep;
    HANDLE Filter, Pin;
    WAVEFMT Client, Device;
    DWORD Callback, Instance, Flags;
    HWAVE Handle;
    CRITICAL_SECTION Lock;
    LPWAVEHDR Head, Tail;              /* queued headers in order */
    LPWAVEHDR Fill;                    /* render: next header to convert from */
    DWORD FillOffset;
    LPWAVEHDR LoopStart;
    DWORD LoopsLeft;
    HANDLE Thread, Wake, Done;
    volatile LONG Command;             /* CMD_* handled by the worker */
    volatile LONG Exit;
    BOOL Running;                      /* render: not paused / capture: started */
    RESAMPLER Rs;
    PACKET Packet[PACKETS];
    ULONG PacketBytes;
    DWORD Volume;
    ULONGLONG ClientDone;              /* client bytes played or recorded */
    ULONGLONG ClientQueued;
} STREAM;

enum { CMD_NONE, CMD_RESET, CMD_STOP, CMD_START, CMD_PAUSE, CMD_RESTART };

static ENDPOINT outs[MAXDEV], ins[MAXDEV];
static int nOut = -1, nIn = 0;
static DRIVERCALLBACK driverCallback;
static NTCREATEFILE ntCreateFile;
static CRITICAL_SECTION enumLock;

/* Diagnostics: with the environment variable WDMWAVE_TRACE set to a file
 * name, the driver appends one line per stream event to that file. */
static HANDLE traceFile = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION traceLock;
static void trace(const char *format, ...)
{
    char line[160];
    va_list a;
    DWORD n;
    int len;
    if (traceFile == INVALID_HANDLE_VALUE) return;
    len = wsprintf(line, "%lu ", GetTickCount());
    va_start(a, format);
    len += wvsprintf(line + len, format, a);
    va_end(a);
    line[len++] = '\r'; line[len++] = '\n';
    EnterCriticalSection(&traceLock);
    SetFilePointer(traceFile, 0, NULL, FILE_END);
    WriteFile(traceFile, line, (DWORD)len, &n, NULL);
    LeaveCriticalSection(&traceLock);
}
static DWORD outVolume[MAXDEV];

/* ------------------------------------------------------------ helpers */

static BOOL property(HANDLE h, const GUID *set, ULONG id, ULONG flags, void *in, ULONG inBytes, void *out, ULONG outBytes, ULONG *got)
{
    KSPROPERTY *p = in;
    DWORD n = 0;
    OVERLAPPED ov;
    BOOL ok;
    p->Set = *set;
    p->Id = id;
    p->Flags = flags;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    ok = DeviceIoControl(h, IOCTL_KS_PROPERTY, in, inBytes, out, outBytes, &n, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(h, &ov, &n, TRUE);
    CloseHandle(ov.hEvent);
    if (got) *got = n;
    return ok;
}

static BOOL pinProperty(HANDLE h, ULONG pin, ULONG id, void *out, ULONG bytes)
{
    KSP_PIN p;
    ULONG got;
    memset(&p, 0, sizeof(p));
    p.PinId = pin;
    return property(h, &KSPROPSETID_Pin, id, 1, &p, sizeof(p), out, bytes, &got);
}

static BOOL setState(HANDLE pin, ULONG state)
{
    KSPROPERTY p;
    ULONG got;
    memset(&p, 0, sizeof(p));
    return property(pin, &KSPROPSETID_Connection, 0, 2, &p, sizeof(p), &state, 4, &got);
}

/* Moves a pin to the target state one step at a time. */
static void moveState(HANDLE pin, ULONG from, ULONG to)
{
    while (from != to) {
        from = from < to ? from + 1 : from - 1;
        setState(pin, from);
    }
}

/* Starts the host service when it is not running yet (NT 3.1, where the
 * host is left on demand start: see HOSTCTL boot). Needs the right to start
 * services; otherwise the devices simply do not appear. */
static DWORD WINAPI startThread(LPVOID unused)
{
    SC_HANDLE scm, svc;
    (void)unused;
    scm = OpenSCManager(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return 0;
    svc = OpenService(scm, "WDMHOST", SERVICE_START);
    if (svc) { StartService(svc, 0, NULL); CloseServiceHandle(svc); }
    CloseServiceHandle(scm);
    return 0;
}

static void startHost(void)
{
    char exe[MAX_PATH];
    int n;
    HANDLE h = CreateFile("\\\\.\\WDMHOST", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    DWORD tid;
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return; }
    /* Winlogon and CSRSS load WinMM before the Service Control Manager
     * runs; asking it from there stopped NT 3.1 at its start screen. */
    n = (int)GetModuleFileName(NULL, exe, sizeof(exe));
    while (n > 0 && exe[n - 1] != '\\') --n;
    if (!lstrcmpi(exe + n, "winlogon.exe") || !lstrcmpi(exe + n, "csrss.exe") || !lstrcmpi(exe + n, "services.exe") ||
        !lstrcmpi(exe + n, "screg.exe")) return;
    h = CreateThread(NULL, 0, startThread, NULL, 0, &tid);
    if (h) { WaitForSingleObject(h, 5000); CloseHandle(h); }
}

/* Lists the render and capture pins of the host's Wave filters. */
static void enumerate(void)
{
    HKEY list, entry;
    char name[32], ref[64], path[64], friendly[64];
    DWORD i, bytes, type, enabled;
    static BYTE ranges[2048];
    EnterCriticalSection(&enumLock);
    if (nOut >= 0) { LeaveCriticalSection(&enumLock); return; }
    nOut = nIn = 0;
    startHost();
    if (!RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &list)) {
        for (i = 0; !RegEnumKey(list, i, name, sizeof(name)); ++i) {
            HANDLE filter;
            ULONG pins = 0, p;
            if (RegOpenKey(list, name, &entry)) continue;
            ref[0] = path[0] = friendly[0] = 0;
            bytes = sizeof(friendly); RegQueryValueEx(entry, "FriendlyName", NULL, &type, (BYTE *)friendly, &bytes);
            enabled = 0;
            bytes = sizeof(ref); RegQueryValueEx(entry, "Reference", NULL, &type, (BYTE *)ref, &bytes);
            bytes = sizeof(path); RegQueryValueEx(entry, "Path", NULL, &type, (BYTE *)path, &bytes);
            bytes = 4; RegQueryValueEx(entry, "Enabled", NULL, &type, (BYTE *)&enabled, &bytes);
            RegCloseKey(entry);
            if (!enabled || lstrcmpi(ref, "Wave")) continue;
            filter = CreateFile(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
            if (filter == INVALID_HANDLE_VALUE) continue;
            pinProperty(filter, 0, 1, &pins, 4);
            for (p = 0; p < pins; ++p) {
                ULONG flow = 0, comm = 0;
                KSMULTIPLE_ITEM *items = (KSMULTIPLE_ITEM *)ranges;
                KSDATARANGE_AUDIO *r = (KSDATARANGE_AUDIO *)(items + 1);
                ENDPOINT *ep;
                pinProperty(filter, p, 2, &flow, 4);
                pinProperty(filter, p, 7, &comm, 4);
                if ((comm != 1 && comm != 3) || (flow != 1 && flow != 2)) continue;
                if (!pinProperty(filter, p, 3, ranges, sizeof(ranges)) || !items->Count) continue;
                if (memcmp(&r->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO, sizeof(GUID)) ||
                    r->DataRange.FormatSize < sizeof(KSDATARANGE_AUDIO)) continue;
                if (flow == 1 && nOut < MAXDEV) ep = &outs[nOut++];
                else if (flow == 2 && nIn < MAXDEV) ep = &ins[nIn++];
                else continue;
                for (bytes = 0; path[bytes] && bytes + 1 < sizeof(ep->Path); ++bytes) ep->Path[bytes] = path[bytes];
                ep->Path[bytes] = 0;                  /* NT 3.1 has no lstrcpynA */
                for (bytes = 0; friendly[bytes] && bytes + 1 < sizeof(ep->Name); ++bytes) ep->Name[bytes] = friendly[bytes];
                ep->Name[bytes] = 0;
                ep->Pin = p;
                ep->MinRate = r->MinimumSampleFrequency;
                ep->MaxRate = r->MaximumSampleFrequency;
                ep->MaxChannels = r->MaximumChannels;
                ep->MinBits = r->MinimumBitsPerSample;
                ep->MaxBits = r->MaximumBitsPerSample;
            }
            CloseHandle(filter);
        }
        RegCloseKey(list);
    }
    for (i = 0; i < MAXDEV; ++i) if (!outVolume[i]) outVolume[i] = 0xffffffffUL;
    LeaveCriticalSection(&enumLock);
}

static BOOL pcmFormat(const WAVEFMT *f)
{
    return f->wFormatTag == WAVE_FORMAT_PCM && (f->nChannels == 1 || f->nChannels == 2) &&
           (f->wBitsPerSample == 8 || f->wBitsPerSample == 16) && f->nSamplesPerSec >= 1000 &&
           f->nSamplesPerSec <= 192000 && f->nBlockAlign == f->nChannels * f->wBitsPerSample / 8;
}

static void makeFormat(WAVEFMT *f, ULONG rate, ULONG channels, ULONG bits)
{
    memset(f, 0, sizeof(*f));
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)channels;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = (WORD)bits;
    f->nBlockAlign = (WORD)(channels * bits / 8);
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
}

/* Chooses the pin format: the client's rate when the pin's range covers it
 * (otherwise the nearest supported rate), and 16-bit stereo whenever the
 * pin offers it; the worker converts the client's channels and sample size.
 * ES1370MP.SYS reported erratic positions for its mono and 8-bit formats
 * under QEMU, while its 16-bit stereo streams kept time, and one pin format
 * per rate is also what the system's kernel mixer gives a driver. */
static void deviceFormat(const ENDPOINT *ep, const WAVEFMT *client, WAVEFMT *device)
{
    ULONG rate = client->nSamplesPerSec, channels = client->nChannels, bits = client->wBitsPerSample;
    if (rate < ep->MinRate) rate = ep->MinRate;
    if (rate > ep->MaxRate) rate = ep->MaxRate;
    if (ep->MaxChannels >= 2) channels = 2;
    else if (channels > ep->MaxChannels) channels = ep->MaxChannels;
    if (ep->MinBits <= 16 && ep->MaxBits >= 16) bits = 16;
    else if (bits < ep->MinBits || bits > ep->MaxBits) bits = ep->MaxBits;
    makeFormat(device, rate, channels, bits);
}

static HANDLE createPin(const ENDPOINT *ep, const WAVEFMT *format, HANDLE *filterOut)
{
    HANDLE filter, pin = NULL;
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    if (!ntCreateFile) return NULL;
    filter = CreateFile(ep->Path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (filter == INVALID_HANDLE_VALUE) return NULL;
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = ep->Pin;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = 1;
    connect.f.DataFormat.FormatSize = sizeof(connect.f);
    connect.f.DataFormat.SampleSize = format->nBlockAlign;
    connect.f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    connect.f.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    connect.f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    connect.f.WaveFormatEx = *format;
    memcpy(name, pinName, sizeof(pinName) - 2);
    memcpy(name + sizeof(pinName) - 2, &connect, sizeof(connect));
    u.Length = u.MaximumLength = (USHORT)((sizeof(pinName) - 2 + sizeof(connect) + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;                      /* OBJ_CASE_INSENSITIVE */
    /* No FILE_SYNCHRONOUS_IO_* option: the pin is used with overlapped I/O. */
    if (ntCreateFile(&pin, GENERIC_WRITE | GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0) < 0) {
        CloseHandle(filter);
        return NULL;
    }
    *filterOut = filter;
    return pin;
}

static void callback(STREAM *s, DWORD message, DWORD param)
{
    if (driverCallback)
        driverCallback(s->Callback, HIWORD(s->Flags), (HANDLE)s->Handle, message, s->Instance, param, 0);
}

/* ------------------------------------------------------- conversion */

static int readFrame(const BYTE *p, const WAVEFMT *f, int out[2])
{
    if (f->wBitsPerSample == 16) {
        out[0] = ((const short *)p)[0];
        out[1] = f->nChannels == 2 ? ((const short *)p)[1] : out[0];
    } else {
        out[0] = ((int)p[0] - 128) << 8;
        out[1] = f->nChannels == 2 ? ((int)p[1] - 128) << 8 : out[0];
    }
    return f->nBlockAlign;
}

static void writeFrame(BYTE *p, const WAVEFMT *f, const int in[2])
{
    if (f->wBitsPerSample == 16) {
        if (f->nChannels == 2) { ((short *)p)[0] = (short)in[0]; ((short *)p)[1] = (short)in[1]; }
        else ((short *)p)[0] = (short)((in[0] + in[1]) / 2);
    } else {
        if (f->nChannels == 2) { p[0] = (BYTE)((in[0] >> 8) + 128); p[1] = (BYTE)((in[1] >> 8) + 128); }
        else p[0] = (BYTE)((((in[0] + in[1]) / 2) >> 8) + 128);
    }
}

static void resetResampler(RESAMPLER *r, ULONG from, ULONG to)
{
    memset(r, 0, sizeof(*r));
    r->Step = (ULONG)(((ULONGLONG)from << 16) / to);
    r->Phase = 0;
}

/* Converts from *srcBytes of source PCM into at most dstBytes of target
 * PCM. Returns the target bytes written; *srcBytes returns the source
 * bytes consumed. The volume (left in the low word) scales the output. */
static ULONG convert(RESAMPLER *r, const BYTE *src, ULONG *srcBytes, const WAVEFMT *sf,
                     BYTE *dst, ULONG dstBytes, const WAVEFMT *df, DWORD volume)
{
    ULONG used = 0, made = 0, have = *srcBytes;
    ULONG lv = LOWORD(volume), rv = HIWORD(volume);
    for (;;) {
        int o[2];
        /* Advance the source until the output position lies between A and B. */
        while (r->Have < 2 || r->Phase >= 65536) {
            int f[2];
            if (used + sf->nBlockAlign > have) goto out;
            used += readFrame(src + used, sf, f);
            if (r->Have == 0) { r->A[0] = f[0]; r->A[1] = f[1]; r->Have = 1; }
            else if (r->Have == 1) { r->B[0] = f[0]; r->B[1] = f[1]; r->Have = 2; }
            else {
                r->A[0] = r->B[0]; r->A[1] = r->B[1];
                r->B[0] = f[0]; r->B[1] = f[1];
                r->Phase -= 65536;
            }
        }
        if (made + df->nBlockAlign > dstBytes) break;
        /* |B - A| < 65536 and Phase / 2 < 32768: the products fit in 32 bits. */
        o[0] = r->A[0] + (((r->B[0] - r->A[0]) * (int)(r->Phase >> 1)) >> 15);
        o[1] = r->A[1] + (((r->B[1] - r->A[1]) * (int)(r->Phase >> 1)) >> 15);
        if (lv != 0xffff) o[0] = (int)(o[0] * (int)(lv >> 1) >> 15);
        if (rv != 0xffff) o[1] = (int)(o[1] * (int)(rv >> 1) >> 15);
        writeFrame(dst + made, df, o);
        made += df->nBlockAlign;
        r->Phase += r->Step;
    }
out:
    *srcBytes = used;
    return made;
}

/* ------------------------------------------------------------ render */

/* Fills one request from the queued headers. Caller holds the lock. */
static ULONG fillRender(STREAM *s, PACKET *k)
{
    ULONG made = 0, client = 0;
    k->Last = NULL;
    while (made + s->Device.nBlockAlign <= s->PacketBytes && s->Fill) {
        LPWAVEHDR h = s->Fill;
        ULONG used = h->dwBufferLength - s->FillOffset;
        if (!s->FillOffset && (h->dwFlags & WHDR_BEGINLOOP) && s->LoopStart != h) {
            s->LoopStart = h;
            s->LoopsLeft = h->dwLoops ? h->dwLoops - 1 : 0;
        }
        made += convert(&s->Rs, (const BYTE *)h->lpData + s->FillOffset, &used, &s->Client,
                        k->Data + made, s->PacketBytes - made, &s->Device, s->Volume);
        s->FillOffset += used;
        client += used;
        if (s->FillOffset + s->Client.nBlockAlign > h->dwBufferLength) {
            /* Header consumed: repeat the loop or move on. Headers inside a
             * loop are returned when its last pass ends. */
            s->FillOffset = 0;
            if ((h->dwFlags & WHDR_ENDLOOP) && s->LoopStart) {
                if (s->LoopsLeft) { s->LoopsLeft--; s->Fill = s->LoopStart; k->Last = NULL; continue; }
                s->LoopStart = NULL;
            }
            if (!s->LoopStart) k->Last = h;
            s->Fill = h->lpNext;
        } else if (!used) break;
    }
    k->ClientBytes = client;
    return made;
}

/* Returns finished headers up to and including last. */
static void retireRender(STREAM *s, LPWAVEHDR last)
{
    for (;;) {
        LPWAVEHDR h;
        EnterCriticalSection(&s->Lock);
        h = s->Head;
        if (!h) { LeaveCriticalSection(&s->Lock); return; }
        s->Head = h->lpNext;
        if (!s->Head) s->Tail = NULL;
        if (s->Fill == h) { s->Fill = s->Head; s->FillOffset = 0; }
        LeaveCriticalSection(&s->Lock);
        h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        trace("WOM_DONE %lx", (DWORD)h);
        callback(s, WOM_DONE, (DWORD)h);
        if (h == last) return;
    }
}

static BOOL submit(STREAM *s, PACKET *k, ULONG bytes)
{
    DWORD n;
    memset(&k->Header, 0, sizeof(k->Header));
    k->Header.Size = sizeof(KSSTREAM_HEADER);
    k->Header.PresentationTime.Numerator = k->Header.PresentationTime.Denominator = 1;
    k->Header.FrameExtent = s->PacketBytes;
    k->Header.DataUsed = s->Capture ? 0 : bytes;
    k->Header.Data = k->Data;
    k->Bytes = bytes;
    ResetEvent(k->Ov.hEvent);
    k->Busy = TRUE;
    if (DeviceIoControl(s->Pin, s->Capture ? IOCTL_KS_READ_STREAM : IOCTL_KS_WRITE_STREAM, NULL, 0,
                        &k->Header, sizeof(k->Header), &n, &k->Ov) || GetLastError() == ERROR_IO_PENDING) return TRUE;
    k->Busy = FALSE;
    SetEvent(k->Ov.hEvent);
    return FALSE;
}

/* Waits for every request in flight (after the pin was stopped). */
static void drain(STREAM *s)
{
    int i;
    for (i = 0; i < PACKETS; ++i)
        if (s->Packet[i].Busy) {
            DWORD n;
            WaitForSingleObject(s->Packet[i].Ov.hEvent, 5000);
            GetOverlappedResult(s->Pin, &s->Packet[i].Ov, &n, FALSE);
            s->Packet[i].Busy = FALSE;
        }
}

/* ----------------------------------------------------------- capture */

/* Moves converted capture data into the queued headers. */
static void deliverCapture(STREAM *s, const BYTE *data, ULONG bytes)
{
    while (bytes) {
        LPWAVEHDR h;
        ULONG used = bytes, made;
        EnterCriticalSection(&s->Lock);
        h = s->Head;
        LeaveCriticalSection(&s->Lock);
        if (!h) return;                                    /* no buffer: data is dropped */
        made = convert(&s->Rs, data, &used, &s->Device, (BYTE *)h->lpData + h->dwBytesRecorded,
                       h->dwBufferLength - h->dwBytesRecorded, &s->Client, 0xffffffffUL);
        h->dwBytesRecorded += made;
        s->ClientDone += made;
        data += used;
        bytes -= used;
        if (h->dwBytesRecorded + s->Client.nBlockAlign <= h->dwBufferLength) {
            if (!used) return;
            continue;
        }
        {
            EnterCriticalSection(&s->Lock);
            s->Head = h->lpNext;
            if (!s->Head) s->Tail = NULL;
            LeaveCriticalSection(&s->Lock);
            h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
            callback(s, WIM_DATA, (DWORD)h);
        }
    }
}

/* Returns the queued capture headers: the first (partially filled) one
 * only when all is FALSE (waveInStop), every one when all is TRUE. */
static void returnCapture(STREAM *s, BOOL all)
{
    for (;;) {
        LPWAVEHDR h;
        EnterCriticalSection(&s->Lock);
        h = s->Head;
        if (h && (all || h->dwBytesRecorded)) { s->Head = h->lpNext; if (!s->Head) s->Tail = NULL; }
        else h = NULL;
        LeaveCriticalSection(&s->Lock);
        if (!h) return;
        h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        callback(s, WIM_DATA, (DWORD)h);
        if (!all) return;
    }
}

/* ------------------------------------------------------------ worker */

static DWORD WINAPI worker(LPVOID context)
{
    STREAM *s = context;
    HANDLE waits[PACKETS + 1];
    ULONG state = KSSTATE_PAUSE;
    int i, n;
    /* A render pin runs once the first requests are queued (below): a
     * WaveCyclic port would otherwise start the DMA buffer on silence. */
    if (!s->Capture) setState(s->Pin, KSSTATE_PAUSE);
    for (;;) {
        LONG command = InterlockedExchange((LPLONG)&s->Command, CMD_NONE);
        if (command != CMD_NONE) {
            switch (command) {
            case CMD_PAUSE:
                moveState(s->Pin, state, KSSTATE_PAUSE); state = KSSTATE_PAUSE;
                break;
            case CMD_RESTART: case CMD_START:
                if (s->Capture) resetResampler(&s->Rs, s->Device.nSamplesPerSec, s->Client.nSamplesPerSec);
                moveState(s->Pin, state, KSSTATE_RUN); state = KSSTATE_RUN;
                break;
            case CMD_STOP:                                 /* waveInStop */
                moveState(s->Pin, state, KSSTATE_PAUSE); state = KSSTATE_PAUSE;
                returnCapture(s, FALSE);
                break;
            case CMD_RESET:
                moveState(s->Pin, state, KSSTATE_STOP);
                drain(s);
                if (s->Capture) returnCapture(s, TRUE);
                else {
                    EnterCriticalSection(&s->Lock);
                    s->Fill = NULL; s->FillOffset = 0; s->LoopStart = NULL;
                    LeaveCriticalSection(&s->Lock);
                    retireRender(s, NULL);
                    resetResampler(&s->Rs, s->Client.nSamplesPerSec, s->Device.nSamplesPerSec);
                }
                s->ClientDone = s->ClientQueued = 0;
                state = KSSTATE_PAUSE;
                moveState(s->Pin, KSSTATE_STOP, state);
                break;
            }
            SetEvent(s->Done);
        }
        if (s->Exit) break;
        /* Completed requests. */
        for (i = 0; i < PACKETS; ++i) {
            PACKET *k = &s->Packet[i];
            DWORD n;
            if (!k->Busy || WaitForSingleObject(k->Ov.hEvent, 0) != WAIT_OBJECT_0) continue;
            GetOverlappedResult(s->Pin, &k->Ov, &n, FALSE);
            k->Busy = FALSE;
            trace("done %d bytes %lu last %lx", i, k->Bytes, (DWORD)k->Last);
            if (s->Capture) deliverCapture(s, k->Data, k->Header.DataUsed);
            else {
                s->ClientDone += k->ClientBytes;
                if (k->Last) retireRender(s, k->Last);
                k->Last = NULL;
            }
        }
        /* New requests. */
        for (i = 0; i < PACKETS; ++i) {
            PACKET *k = &s->Packet[i];
            if (k->Busy) continue;
            if (s->Capture) {
                if (state != KSSTATE_RUN) break;
                submit(s, k, 0);
            } else {
                ULONG bytes;
                EnterCriticalSection(&s->Lock);
                bytes = s->Fill ? fillRender(s, k) : 0;
                LeaveCriticalSection(&s->Lock);
                if (!bytes && !k->Last) break;
                if (!bytes) {                      /* header without whole frames */
                    trace("retire short header %lx", (DWORD)k->Last);
                    retireRender(s, k->Last);
                    k->Last = NULL;
                    continue;
                }
                if (bytes < s->PacketBytes && !s->Fill) {
                    /* End of the queued data: complete the request with
                     * silence (ICHAUD.SYS returned short last mappings
                     * about 0.4 s late). */
                    memset(k->Data + bytes, s->Device.wBitsPerSample == 8 ? 0x80 : 0, s->PacketBytes - bytes);
                    bytes = s->PacketBytes;
                }
                trace("submit %d bytes %lu last %lx", i, bytes, (DWORD)k->Last);
                submit(s, k, bytes);
            }
        }
        if (!s->Capture && s->Running && state == KSSTATE_PAUSE) {
            for (i = 0; i < PACKETS && !s->Packet[i].Busy; ++i) ;
            if (i < PACKETS) { setState(s->Pin, KSSTATE_RUN); state = KSSTATE_RUN; trace("run"); }
        }
        /* Sleep until a request in flight completes or the client calls. */
        waits[0] = s->Wake;
        for (n = 1, i = 0; i < PACKETS; ++i) if (s->Packet[i].Busy) waits[n++] = s->Packet[i].Ov.hEvent;
        WaitForMultipleObjects(n, waits, FALSE, 50);
    }
    moveState(s->Pin, state, KSSTATE_STOP);
    drain(s);
    return 0;
}

static void command(STREAM *s, LONG cmd)
{
    ResetEvent(s->Done);
    InterlockedExchange((LPLONG)&s->Command, cmd);
    SetEvent(s->Wake);
    WaitForSingleObject(s->Done, 10000);
}

/* -------------------------------------------------------- open / close */

static DWORD openStream(BOOL capture, UINT id, DWORD *user, OPENDESC *desc, DWORD flags)
{
    ENDPOINT *ep;
    STREAM *s;
    WAVEFMT client;
    DWORD tid;
    int i;
    enumerate();
    if ((int)id >= (capture ? nIn : nOut)) return MMSYSERR_BADDEVICEID;
    ep = capture ? &ins[id] : &outs[id];
    if (!desc || !desc->lpFormat) return MMSYSERR_INVALPARAM;
    memset(&client, 0, sizeof(client));
    memcpy(&client, desc->lpFormat, desc->lpFormat->wFormatTag == WAVE_FORMAT_PCM ? 16 : 14);
    if (!pcmFormat(&client)) return WAVERR_BADFORMAT;
    if (flags & WAVE_FORMAT_QUERY) return MMSYSERR_NOERROR;
    s = (STREAM *)GlobalAlloc(GPTR, sizeof(*s));
    if (!s) return MMSYSERR_NOMEM;
    s->Capture = capture;
    s->Ep = *ep;
    s->Client = client;
    s->Callback = desc->dwCallback;
    s->Instance = desc->dwInstance;
    s->Flags = flags;
    s->Handle = desc->hWave;
    s->Volume = capture ? 0xffffffffUL : outVolume[id];
    deviceFormat(ep, &client, &s->Device);
    s->Pin = createPin(ep, &s->Device, &s->Filter);
    if (!s->Pin && (s->Device.nChannels != 2 || s->Device.wBitsPerSample != 16)) {
        makeFormat(&s->Device, s->Device.nSamplesPerSec, 2, 16);
        s->Pin = createPin(ep, &s->Device, &s->Filter);
    }
    if (!s->Pin) { GlobalFree((HGLOBAL)s); return MMSYSERR_ALLOCATED; }
    s->PacketBytes = s->Device.nAvgBytesPerSec * PACKET_MS / 1000 / s->Device.nBlockAlign * s->Device.nBlockAlign;
    if (s->PacketBytes < s->Device.nBlockAlign) s->PacketBytes = s->Device.nBlockAlign;
    for (i = 0; i < PACKETS; ++i) {
        s->Packet[i].Data = (BYTE *)GlobalAlloc(GPTR, s->PacketBytes);
        s->Packet[i].Ov.hEvent = CreateEvent(NULL, TRUE, TRUE, NULL);
    }
    if (capture) resetResampler(&s->Rs, s->Device.nSamplesPerSec, s->Client.nSamplesPerSec);
    else resetResampler(&s->Rs, s->Client.nSamplesPerSec, s->Device.nSamplesPerSec);
    InitializeCriticalSection(&s->Lock);
    s->Wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s->Done = CreateEvent(NULL, TRUE, FALSE, NULL);
    s->Running = !capture;
    setState(s->Pin, KSSTATE_ACQUIRE);
    setState(s->Pin, KSSTATE_PAUSE);
    s->Thread = CreateThread(NULL, 0, worker, s, 0, &tid);
    if (s->Thread) SetThreadPriority(s->Thread, THREAD_PRIORITY_HIGHEST);
    *user = (DWORD)s;
    trace("open %s %lu Hz %u ch %u bit -> pin %lu Hz %u ch %u bit, packet %lu", capture ? "in" : "out",
          client.nSamplesPerSec, client.nChannels, client.wBitsPerSample, s->Device.nSamplesPerSec,
          s->Device.nChannels, s->Device.wBitsPerSample, s->PacketBytes);
    callback(s, capture ? WIM_OPEN : WOM_OPEN, 0);
    return MMSYSERR_NOERROR;
}

static DWORD closeStream(STREAM *s)
{
    int i;
    if (s->Head) return WAVERR_STILLPLAYING;
    s->Exit = 1;
    SetEvent(s->Wake);
    WaitForSingleObject(s->Thread, 10000);
    CloseHandle(s->Thread);
    CloseHandle(s->Pin);
    CloseHandle(s->Filter);
    for (i = 0; i < PACKETS; ++i) { CloseHandle(s->Packet[i].Ov.hEvent); GlobalFree((HGLOBAL)s->Packet[i].Data); }
    CloseHandle(s->Wake);
    CloseHandle(s->Done);
    DeleteCriticalSection(&s->Lock);
    callback(s, s->Capture ? WIM_CLOSE : WOM_CLOSE, 0);
    GlobalFree((HGLOBAL)s);
    return MMSYSERR_NOERROR;
}

static void enqueue(STREAM *s, LPWAVEHDR h)
{
    h->lpNext = NULL;
    h->dwFlags = (h->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    if (s->Capture) h->dwBytesRecorded = 0;
    EnterCriticalSection(&s->Lock);
    if (s->Tail) s->Tail->lpNext = h; else s->Head = h;
    s->Tail = h;
    if (!s->Capture && !s->Fill) { s->Fill = h; s->FillOffset = 0; }
    s->ClientQueued += h->dwBufferLength;
    LeaveCriticalSection(&s->Lock);
    SetEvent(s->Wake);
}

static DWORD position(STREAM *s, MMTIME *t, DWORD size)
{
    ULONGLONG bytes = s->ClientDone;
    if (!s->Capture) {
        /* Interpolate inside the requests in flight from the pin position. */
        KSPROPERTY p;
        KSAUDIO_POSITION pos;
        ULONG got;
        memset(&p, 0, sizeof(p));
        if (property(s->Pin, &KSPROPSETID_Audio, 5, 1, &p, sizeof(p), &pos, sizeof(pos), &got) && s->Device.nAvgBytesPerSec) {
            ULONGLONG played = pos.PlayOffset * s->Client.nAvgBytesPerSec / s->Device.nAvgBytesPerSec;
            if (played > bytes) bytes = played;
        }
    }
    if (!t || size < sizeof(MMTIME)) return MMSYSERR_INVALPARAM;
    switch (t->wType) {
    case TIME_SAMPLES: t->u.sample = (DWORD)(bytes / s->Client.nBlockAlign); break;
    case TIME_MS: t->u.ms = (DWORD)(bytes * 1000 / s->Client.nAvgBytesPerSec); break;
    default: t->wType = TIME_BYTES; t->u.cb = (DWORD)bytes; break;
    }
    return MMSYSERR_NOERROR;
}

/* NT's WinMM passes the Unicode capability structures to its drivers. */
typedef struct { WORD wMid, wPid; UINT vDriverVersion; WCHAR szPname[32]; DWORD dwFormats; WORD wChannels, wReserved1; DWORD dwSupport; } OUTCAPSW;
typedef struct { WORD wMid, wPid; UINT vDriverVersion; WCHAR szPname[32]; DWORD dwFormats; WORD wChannels, wReserved1; } INCAPSW;

static DWORD caps(BOOL capture, UINT id, void *out, DWORD size)
{
    OUTCAPSW c;
    char name[32];
    int i;
    enumerate();
    if ((int)id >= (capture ? nIn : nOut)) return MMSYSERR_BADDEVICEID;
    if (!out) return MMSYSERR_INVALPARAM;
    memset(&c, 0, sizeof(c));
    c.wMid = 0xffff;                                    /* no registered manufacturer */
    c.wPid = 1;
    c.vDriverVersion = 0x0100;
    if ((capture ? ins : outs)[id].Name[0]) lstrcpy(name, (capture ? ins : outs)[id].Name);
    else wsprintf(name, capture ? "WINWDM Wave In %u" : "WINWDM Wave Out %u", id + 1);
    for (i = 0; name[i] && i < 31; ++i) c.szPname[i] = (WCHAR)name[i];
    c.dwFormats = 0xfff;                                /* every 11/22/44 kHz format through conversion */
    c.wChannels = 2;
    c.dwSupport = capture ? 0 : WAVECAPS_VOLUME | WAVECAPS_LRVOLUME | WAVECAPS_SAMPLEACCURATE;
    memcpy(out, &c, size < (capture ? sizeof(INCAPSW) : sizeof(OUTCAPSW)) ? size : (capture ? sizeof(INCAPSW) : sizeof(OUTCAPSW)));
    return MMSYSERR_NOERROR;
}

/* ------------------------------------------------------------- exports */

DWORD APIENTRY wodMessage(UINT id, UINT message, DWORD user, DWORD p1, DWORD p2)
{
    STREAM *s = (STREAM *)user;
    switch (message) {
    case WODM_GETNUMDEVS: enumerate(); return (DWORD)nOut;
    case WODM_GETDEVCAPS: return caps(FALSE, id, (void *)p1, p2);
    case WODM_OPEN: return openStream(FALSE, id, (DWORD *)user, (OPENDESC *)p1, p2);
    case WODM_CLOSE: return closeStream(s);
    case WODM_WRITE:
        if (!p1 || !(((LPWAVEHDR)p1)->dwFlags & WHDR_PREPARED)) return WAVERR_UNPREPARED;
        if (((LPWAVEHDR)p1)->dwFlags & WHDR_INQUEUE) return WAVERR_STILLPLAYING;
        enqueue(s, (LPWAVEHDR)p1);
        return MMSYSERR_NOERROR;
    case WODM_PAUSE: s->Running = FALSE; command(s, CMD_PAUSE); return MMSYSERR_NOERROR;
    case WODM_RESTART: s->Running = TRUE; command(s, CMD_RESTART); return MMSYSERR_NOERROR;
    case WODM_RESET: command(s, CMD_RESET); return MMSYSERR_NOERROR;
    case WODM_BREAKLOOP:
        EnterCriticalSection(&s->Lock);
        s->LoopsLeft = 0;
        LeaveCriticalSection(&s->Lock);
        return MMSYSERR_NOERROR;
    case WODM_GETPOS: return position(s, (MMTIME *)p1, p2);
    case WODM_GETVOLUME:
        enumerate();
        if ((int)id >= nOut || !p1) return MMSYSERR_INVALPARAM;
        *(DWORD *)p1 = outVolume[id];
        return MMSYSERR_NOERROR;
    case WODM_SETVOLUME:
        enumerate();
        if ((int)id >= nOut) return MMSYSERR_BADDEVICEID;
        outVolume[id] = p1;
        if (s && user) s->Volume = p1;
        return MMSYSERR_NOERROR;
    case WODM_PREPARE: case WODM_UNPREPARE: case WODM_GETPITCH: case WODM_SETPITCH:
    case WODM_GETPLAYBACKRATE: case WODM_SETPLAYBACKRATE:
        return MMSYSERR_NOTSUPPORTED;
    }
    return MMSYSERR_NOTSUPPORTED;
}

DWORD APIENTRY widMessage(UINT id, UINT message, DWORD user, DWORD p1, DWORD p2)
{
    STREAM *s = (STREAM *)user;
    switch (message) {
    case WIDM_GETNUMDEVS: enumerate(); return (DWORD)nIn;
    case WIDM_GETDEVCAPS: return caps(TRUE, id, (void *)p1, p2);
    case WIDM_OPEN: return openStream(TRUE, id, (DWORD *)user, (OPENDESC *)p1, p2);
    case WIDM_CLOSE: return closeStream(s);
    case WIDM_ADDBUFFER:
        if (!p1 || !(((LPWAVEHDR)p1)->dwFlags & WHDR_PREPARED)) return WAVERR_UNPREPARED;
        if (((LPWAVEHDR)p1)->dwFlags & WHDR_INQUEUE) return WAVERR_STILLPLAYING;
        enqueue(s, (LPWAVEHDR)p1);
        return MMSYSERR_NOERROR;
    case WIDM_START: s->Running = TRUE; command(s, CMD_START); return MMSYSERR_NOERROR;
    case WIDM_STOP: s->Running = FALSE; command(s, CMD_STOP); return MMSYSERR_NOERROR;
    case WIDM_RESET: s->Running = FALSE; command(s, CMD_RESET); return MMSYSERR_NOERROR;
    case WIDM_GETPOS: return position(s, (MMTIME *)p1, p2);
    case WIDM_PREPARE: case WIDM_UNPREPARE: return MMSYSERR_NOTSUPPORTED;
    }
    return MMSYSERR_NOTSUPPORTED;
}

#include "wavemidi_nt.h"

LRESULT APIENTRY DriverProc(DWORD id, HANDLE driver, UINT message, LPARAM p1, LPARAM p2)
{
    switch (message) {
    case DRV_LOAD_:
        EnterCriticalSection(&enumLock);
        ++driverLoads;
        LeaveCriticalSection(&enumLock);
        return 1;
    case DRV_FREE_:
        EnterCriticalSection(&enumLock);
        if (driverLoads && !--driverLoads) {
            midiForget();
            nOut = -1;
            nIn = 0;
        }
        LeaveCriticalSection(&enumLock);
        return 1;
    case DRV_OPEN_: case DRV_CLOSE_: case DRV_ENABLE_: case DRV_DISABLE_:
    case DRV_INSTALL_: case DRV_REMOVE_:
        return 1;
    case DRV_QUERYCONFIGURE_: return 0;
    case DRV_CONFIGURE_: return 0;
    }
    {
        DEFDRIVERPROC def = (DEFDRIVERPROC)GetProcAddress(GetModuleHandle("WINMM.DLL"), "DefDriverProc");
        return def ? def(id, driver, message, p1, p2) : 0;
    }
}

BOOL APIENTRY LibMain(HANDLE module, DWORD reason, LPVOID reserved)
{
    (void)module; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        char path[MAX_PATH];
        InitializeCriticalSection(&enumLock);
        InitializeCriticalSection(&traceLock);
        if (GetEnvironmentVariable("WDMWAVE_TRACE", path, sizeof(path)))
            traceFile = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        driverCallback = (DRIVERCALLBACK)GetProcAddress(GetModuleHandle("WINMM.DLL"), "DriverCallback");
        ntCreateFile = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        midiForget();
        if (traceFile != INVALID_HANDLE_VALUE) CloseHandle(traceFile);
        DeleteCriticalSection(&traceLock);
        DeleteCriticalSection(&enumLock);
    }
    return TRUE;
}
