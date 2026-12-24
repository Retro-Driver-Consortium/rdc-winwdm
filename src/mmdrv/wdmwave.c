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
#include "wavepcm.h"
#include "wkmix.h"
#include "wkmxd.h"
#include "wkmixio.h"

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
    char Path[64], Key[32];
    char Name[32];                     /* the INF's FriendlyName of the filter, if any */
    char Shown[32];                    /* render: the name in the caps, unlike any other output's */
    char Kind[144];                    /* the filter's driver and FriendlyName, the same at each attachment */
    struct KEPT *Kept;                 /* render: the process's own level, once asked for (keptVolume) */
    ULONG Interface;                   /* Key as a number, which names the output to the host */
    BOOL Mixed;                        /* render: the host's mixer takes its streams */
    ULONG Pin;
    ULONG MinRate, MaxRate, MaxChannels, MinBits, MaxBits;
    ULONG Fallbacks;                   /* bit n: an audio range of the pin has fallbackRates[n] */
} ENDPOINT;

typedef struct {
    KSSTREAM_HEADER Header;
    OVERLAPPED Ov;
    BYTE *Data;
    ULONG Bytes;                       /* device bytes in the request */
    ULONG ClientBytes;                 /* render: client bytes played with it */
    BOOL Failed;                       /* refused at its submission */
} PACKET;

/* A wait for a change of any output's levels (wavemix_nt.h). */
typedef struct {
    HANDLE Control;
    OVERLAPPED Ov;
    WH_MIXER_WAIT Wait;
    BOOL Pending;
    DWORD Polled;
} WATCH;

typedef struct STREAM {
    BOOL Capture;
    BOOL OnMixer;                      /* render: Pin is a client of the host's mixer */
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
    DWORD Consumed;                    /* render: client bytes taken from headers since the last reset, modulo 2^32 */
    HANDLE Thread, Wake, Done;
    volatile LONG Command;             /* CMD_* handled by the worker */
    volatile LONG Exit;
    BOOL Removed;
    BOOL Running;                      /* render: not paused / capture: started */
    RESAMPLER Rs;
    PACKET Packet[PACKETS];            /* a ring, retired in the order submitted */
    int First, Count;                  /* the oldest request in flight, and how many */
    ULONG PacketBytes;
    DWORD Volume;
    ULONGLONG ClientDone;              /* client bytes played or recorded */
    ULONGLONG DeviceDone;              /* render: device bytes of retired requests, padding included */
    WORD Quality;                      /* render: the conversion's, WK_PCM_* */
    WATCH Watch;                       /* render, with VolumeControl: the levels below, kept by the worker */
    ULONG Master, Wave, Mute, Generation;
    DWORD Level;                       /* the stream's own (WODM_SETVOLUME by handle) */
    BOOL Stuck;                        /* a request did not complete after a stop: the driver may still own it */
    DWORD ThreadId;
    LONG Left;                         /* the close or the worker has left it; the other frees it */
} STREAM;

enum { CMD_NONE, CMD_RESET, CMD_STOP, CMD_START, CMD_PAUSE, CMD_RESTART };

static ENDPOINT outs[MAXDEV], ins[MAXDEV];
static int nOut = -1, nIn = 0;
static DRIVERCALLBACK driverCallback;
static NTCREATEFILE ntCreateFile;
static CRITICAL_SECTION enumLock;
static WK_AUDIO_POLICY policy;         /* the settings in force, from the host */
static HANDLE control = INVALID_HANDLE_VALUE;   /* the host's control device, for this process's requests */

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

/* Every thread of this DLL holds a reference of its own to the DLL, from
 * before it is made until its last instruction: WinMM can free the DLL while
 * one runs, or before it has begun. On NT 3.5 and later WinMM loads its
 * drivers within the loader's lock, where no new thread begins, and frees
 * those without a device at once. The names are looked up: NT 3.1 has no
 * FreeLibraryAndExitThread, and there the DLL stays until the program ends. */
typedef struct {
    LPTHREAD_START_ROUTINE Run;
    LPVOID Context;
} OWN_THREAD;

static HMODULE self;

static FARPROC kernelProc(const char *name)
{
    return GetProcAddress(GetModuleHandle("KERNEL32.DLL"), name);
}

static void releaseSelf(HMODULE module)
{
    typedef BOOL (WINAPI *FREELIBRARY)(HMODULE);
    FREELIBRARY release = (FREELIBRARY)kernelProc("FreeLibrary");
    if (module && release) release(module);
}

static DWORD WINAPI ownThreadMain(LPVOID context)
{
    typedef VOID (WINAPI *LEAVE)(HMODULE, DWORD);
    OWN_THREAD t = *(OWN_THREAD *)context;
    LEAVE leave = (LEAVE)kernelProc("FreeLibraryAndExitThread");
    DWORD code;
    GlobalFree((HGLOBAL)context);
    code = t.Run(t.Context);
    if (leave) leave(self, code);
    return code;
}

/* A reference for a thread to be made. The loader has a lock of its own, and
 * WinMM calls this DLL within it: never under a lock of this DLL. */
static HMODULE holdSelf(void)
{
    typedef HMODULE (WINAPI *LOADLIBRARY)(LPCSTR);
    LOADLIBRARY load = (LOADLIBRARY)kernelProc("LoadLibraryA");
    char path[MAX_PATH];
    HMODULE held;
    int n = (int)GetModuleFileName(self, path, sizeof(path)), name = n;
    if (!load || n <= 0 || n >= (int)sizeof(path)) return NULL;
    while (name > 0 && path[name - 1] != '\\') --name;
    /* By its name alone: the one that is loaded, whatever its file is now.
     * By its path where another of the name is loaded too. */
    held = load(path + name);
    if (held != self) { releaseSelf(held); held = load(path); }
    if (held != self) { releaseSelf(held); held = NULL; }
    return held;
}

/* CreateThread with a reference of holdSelf's, which is the thread's when it
 * is made and else still the caller's to give back, outside the locks. */
static HANDLE ownThread(HMODULE *held, LPTHREAD_START_ROUTINE run, LPVOID context, DWORD *id)
{
    OWN_THREAD *t;
    HANDLE thread;
    if (!*held) return NULL;
    t = (OWN_THREAD *)GlobalAlloc(GPTR, sizeof(*t));
    if (!t) return NULL;
    t->Run = run;
    t->Context = context;
    thread = CreateThread(NULL, 0, ownThreadMain, t, 0, id);
    if (thread) *held = NULL;
    else GlobalFree((HGLOBAL)t);
    return thread;
}

/* Starts the host service when it is not running yet (the host left on
 * demand start: see HOSTCTL boot and HOSTCTL early). Needs the right to start
 * services; otherwise the devices simply do not appear. WinMM calls this DLL
 * within the loader's lock, where no new thread of the process begins and
 * where NT 3.1's transport to the Service Control Manager could not be loaded
 * by one: so NET.EXE, a program of its own, asks for the start, and the wait
 * for it can end with the host running. A wait that ran out is not repeated:
 * the other list of the same initialization would double it. */
static void startHost(void)
{
    static BOOL late;
    char exe[MAX_PATH], folder[MAX_PATH], net[MAX_PATH + 8], command[] = "net start WDMHOST";
    STARTUPINFO si;
    PROCESS_INFORMATION pi;
    int n;
    HANDLE h = CreateFile("\\\\.\\WDMHOST", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return; }
    /* Winlogon and CSRSS load WinMM before the Service Control Manager
     * runs; asking it from there stopped NT 3.1 at its start screen. */
    n = (int)GetModuleFileName(NULL, exe, sizeof(exe));
    if (late || n <= 0 || n >= (int)sizeof(exe)) return;
    while (n > 0 && exe[n - 1] != '\\') --n;
    if (!lstrcmpi(exe + n, "winlogon.exe") || !lstrcmpi(exe + n, "csrss.exe") || !lstrcmpi(exe + n, "services.exe") ||
        !lstrcmpi(exe + n, "screg.exe")) return;
    n = (int)GetSystemDirectory(folder, MAX_PATH);
    if (n <= 0 || n >= MAX_PATH) return;
    lstrcpy(net, folder);
    lstrcpy(net + n, "\\net.exe");
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    /* A console of its own, hidden: NET.EXE's helper shares it. It runs in
     * the system folder, so that nothing is looked up in the caller's. */
    if (!CreateProcess(net, command, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, folder, &si, &pi)) return;
    CloseHandle(pi.hThread);
    late = WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0;
    CloseHandle(pi.hProcess);
}

/* The rates tried after a refusal (createDevicePin), best first. */
static const ULONG fallbackRates[] = { 48000, 44100, 22050 };

/* The fallback rates (bit n for fallbackRates[n]) one range holds. */
static ULONG ratesIn(ULONG low, ULONG high)
{
    ULONG held = 0;
    unsigned i;
    for (i = 0; i < sizeof(fallbackRates) / sizeof(fallbackRates[0]); ++i)
        if (fallbackRates[i] >= low && fallbackRates[i] <= high) held |= 1UL << i;
    return held;
}

/* Those some audio range in LIST holds, a KSPROPERTY_PIN_DATARANGES answer in
 * a buffer of BYTES: the first range alone gives the first format, but a
 * fallback may be in another. */
static ULONG ratesInRanges(const BYTE *list, ULONG bytes)
{
    const KSMULTIPLE_ITEM *items = (const KSMULTIPLE_ITEM *)list;
    ULONG at = sizeof(*items), n, held = 0;
    if (bytes > items->Size) bytes = items->Size;
    for (n = 0; n < items->Count && at <= bytes && bytes - at >= sizeof(KSDATAFORMAT); ++n) {
        const KSDATARANGE_AUDIO *r = (const KSDATARANGE_AUDIO *)(list + at);
        ULONG size = r->DataRange.FormatSize;
        if (size < sizeof(KSDATAFORMAT) || size > bytes - at) break;
        if (size >= sizeof(*r) && !memcmp(&r->DataRange.MajorFormat, &KSDATAFORMAT_TYPE_AUDIO, sizeof(GUID)))
            held |= ratesIn(r->MinimumSampleFrequency, r->MaximumSampleFrequency);
        at += (size + 7) & ~7UL;
    }
    return held;
}

#include "wavemix_nt.h"

/* A PortCls filter tells whether the mixer serves a pin; no other answers. */
static BOOL pinMixed(HANDLE filter, ULONG pin)
{
    KSP_PIN p;
    ULONG mixed = 0, got = 0;
    if (!policy.SoftwareMixer) return FALSE;
    memset(&p, 0, sizeof(p));
    p.PinId = pin;
    return property(filter, &mixClientSet, 1, 1, &p, sizeof(p), &mixed, sizeof(mixed), &got) && got == sizeof(mixed) && mixed;
}

/* The outputs' names, each made unlike the others by the smallest number
 * from 2 on that does: a mixer line names its wave device by them. */
static void nameOutputs(void)
{
    int i, k;
    for (i = 0; i < nOut; ++i) {
        char *name = outs[i].Shown, base[32];
        unsigned number = 1;
        if (outs[i].Name[0]) lstrcpy(base, outs[i].Name);
        else wsprintf(base, "WINWDM Wave Out %u", i + 1);
        lstrcpy(name, base);
        for (k = 0; k < i; ++k) {
            char text[12];
            int length, digits;
            if (lstrcmpi(outs[k].Shown, name)) continue;
            digits = wsprintf(text, " %u", ++number);
            for (length = 0; base[length]; ++length) ;
            if (length > 31 - digits) length = 31 - digits;
            memcpy(name, base, length);
            lstrcpy(name + length, text);
            k = -1;                    /* the new name against every other again */
        }
    }
}

/* Lists the render and capture pins of the host's Wave filters. */
static void enumerate(void)
{
    HKEY list, entry;
    char name[32], ref[64], path[64], driver[64];
    static char friendly[1024];        /* whole: names can differ in their ends only */
    ULONG whole;
    DWORD i, bytes, type, enabled;
    static BYTE ranges[2048];
    EnterCriticalSection(&enumLock);
    if (nOut >= 0) { LeaveCriticalSection(&enumLock); return; }
    nOut = nIn = 0;
    startHost();
    readPolicy();
    if (!RegOpenKey(HKEY_LOCAL_MACHINE, HOST_KEY, &list)) {
        for (i = 0; !RegEnumKey(list, i, name, sizeof(name)); ++i) {
            HANDLE filter;
            ULONG pins = 0, p;
            if (RegOpenKey(list, name, &entry)) continue;
            ref[0] = path[0] = friendly[0] = driver[0] = 0;
            bytes = sizeof(driver); if (RegQueryValueEx(entry, "Driver", NULL, &type, (BYTE *)driver, &bytes)) driver[0] = 0;
            bytes = sizeof(friendly) - 1;
            if (RegQueryValueEx(entry, "FriendlyName", NULL, &type, (BYTE *)friendly, &bytes) || type != REG_SZ) bytes = 0;
            friendly[bytes] = 0;
            for (bytes = 0, whole = 2166136261UL; friendly[bytes]; ++bytes) whole = (whole ^ (BYTE)friendly[bytes]) * 16777619UL;
            friendly[62] = 0;                         /* the rest is told apart by whole */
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
                wsprintf(ep->Kind, "%s\n%s\n%08lX", driver, friendly, whole);
                lstrcpy(ep->Key, name);
                ep->Interface = 0;
                for (bytes = 0; name[bytes] >= '0' && name[bytes] <= '9'; ++bytes)
                    ep->Interface = ep->Interface * 10 + (name[bytes] - '0');
                ep->Pin = p;
                ep->Kept = NULL;
                ep->Mixed = flow == 1 && pinMixed(filter, p);
                ep->MinRate = r->MinimumSampleFrequency;
                ep->MaxRate = r->MaximumSampleFrequency;
                ep->MaxChannels = r->MaximumChannels;
                ep->MinBits = r->MinimumBitsPerSample;
                ep->MaxBits = r->MaximumBitsPerSample;
                ep->Fallbacks = ratesIn(ep->MinRate, ep->MaxRate) | ratesInRanges(ranges, sizeof(ranges));
            }
            CloseHandle(filter);
        }
        RegCloseKey(list);
    }
    nameOutputs();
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

static BOOL waveAvailable(const ENDPOINT *ep)
{
    char key[sizeof(HOST_KEY) + sizeof(ep->Key)];
    HKEY entry;
    DWORD enabled, type, bytes = sizeof(enabled);
    BOOL available;
    lstrcpy(key, HOST_KEY "\\");
    lstrcpy(key + sizeof(HOST_KEY), ep->Key);
    if (RegOpenKey(HKEY_LOCAL_MACHINE, key, &entry)) return FALSE;
    available = !RegQueryValueEx(entry, "Enabled", NULL, &type, (BYTE *)&enabled, &bytes) &&
                type == REG_DWORD && bytes == sizeof(enabled) && enabled;
    RegCloseKey(entry);
    return available;
}

/* STATUS_DEVICE_NOT_CONNECTED and STATUS_DEVICE_REMOVED in the Windows 2000 DDK. */
static BOOL removedStatus(ULONG status)
{
    return status == 0xc000009dUL || status == 0xc00002b6UL;
}

/* A pin creation that finds the device gone answers with those, or with
 * STATUS_NO_SUCH_DEVICE or STATUS_DELETE_PENDING. */
static BOOL removedCreate(ULONG status)
{
    return removedStatus(status) || status == 0xc000000eUL || status == 0xc0000056UL;
}

static BOOL removedError(DWORD error)
{
    return error == ERROR_DEV_NOT_EXIST || error == ERROR_DEVICE_NOT_CONNECTED;
}

/* *FILTEROUT is the open filter with a pin, NULL when the driver refused
 * the pin, and INVALID_HANDLE_VALUE when the filter itself did not open. */
static HANDLE createPin(const ENDPOINT *ep, const WAVEFMT *format, HANDLE *filterOut, DWORD *result, ULONG mark)
{
    HANDLE filter, pin = NULL;
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + 2];
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    *filterOut = INVALID_HANDLE_VALUE;
    if (!ntCreateFile) return NULL;
    filter = CreateFile(ep->Path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (filter == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (removedError(error) || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            *result = MMSYSERR_NOTENABLED;
        return NULL;
    }
    memset(&connect, 0, sizeof(connect));
    connect.c.Interface.Set = KSINTERFACESETID_Standard;
    connect.c.Medium.Set = KSMEDIUMSETID_Standard;
    connect.c.PinId = ep->Pin;
    connect.c.Priority.PriorityClass = 0x40000000;
    connect.c.Priority.PrioritySubClass = mark;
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
    io.Status = 0;
    status = ntCreateFile(&pin, GENERIC_WRITE | GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    if (status >= 0 && io.Status < 0) status = io.Status;
    if (status < 0 || !pin) {
        if (removedCreate((ULONG)status)) *result = MMSYSERR_NOTENABLED;
        CloseHandle(filter);
        *filterOut = NULL;
        return NULL;
    }
    *filterOut = filter;
    return pin;
}

/* Creates the pin in the format deviceFormat chooses, then in 16-bit stereo,
 * then at 48, 44.1 and 22.05 kHz within the pin's ranges, each in 16-bit
 * stereo and then in the channels and sample size first chosen: a driver may refuse
 * a rate its range covers (WDMHDA 0.27 refuses 11,025 Hz), and Windows 98's
 * kernel mixer then opens it at a rate it takes and resamples. The worker's
 * converter resamples to whichever format is created (record 0178, 4.4). */
static HANDLE createDevicePin(const ENDPOINT *ep, const WAVEFMT *client, WAVEFMT *device,
                              HANDLE *filter, DWORD *result, BOOL *onMixer)
{
    HANDLE pin;
    WAVEFMT first;
    BOOL stereo;
    ULONG rate;
    unsigned i;
    ULONG mark = ep->Mixed ? WK_MIX_MARK : 1;
    *onMixer = FALSE;
    if (ep->Mixed) {
        /* The host's mixer takes the program's own rate and sample size and
         * converts once. Mono is widened here, where the levels apply, so
         * that left and right are apart on a stereo output. */
        KSPROPERTY p;
        ULONG version = 0, got = 0;
        makeFormat(device, client->nSamplesPerSec, ep->MaxChannels >= 2 ? 2 : client->nChannels, client->wBitsPerSample);
        pin = createPin(ep, device, filter, result, mark);
        if (pin) {
            memset(&p, 0, sizeof(p));
            *onMixer = property(pin, &mixClientSet, 0, 1, &p, sizeof(p), &version, sizeof(version), &got) &&
                       got == sizeof(version) && version == 1;
            /* The host had no transport and gave the pin itself: that is
             * opened in the format chosen for one. */
            deviceFormat(ep, client, &first);
            if (*onMixer || !memcmp(&first, device, sizeof(first))) return pin;
            CloseHandle(pin);
            CloseHandle(*filter);
            pin = NULL;
        }
        if (*result == MMSYSERR_NOTENABLED) return NULL;
        mark = 1;                      /* the mixer refused: a pin of its own, if the driver has one */
    }
    deviceFormat(ep, client, device);
    first = *device;
    stereo = first.nChannels == 2 && first.wBitsPerSample == 16;
    pin = createPin(ep, device, filter, result, mark);
    /* Even steps ask for 16-bit stereo, odd ones for the first choice's
     * channels and sample size; steps 0 and 1 at the first choice's rate. */
    /* A filter that does not open answers no other format. */
    for (i = 0; !pin && *result != MMSYSERR_NOTENABLED && *filter != INVALID_HANDLE_VALUE &&
                i < 2 * (1 + sizeof(fallbackRates) / sizeof(fallbackRates[0])); ++i) {
        rate = i < 2 ? first.nSamplesPerSec : fallbackRates[i / 2 - 1];
        if (i == 1 || ((i & 1 || !i) && stereo) ||
            (i > 1 && (!(ep->Fallbacks >> (i / 2 - 1) & 1) || rate == first.nSamplesPerSec))) continue;
        if (i & 1) makeFormat(device, rate, first.nChannels, first.wBitsPerSample);
        else makeFormat(device, rate, 2, 16);
        pin = createPin(ep, device, filter, result, mark);
    }
    if (!pin) {
        *device = first;
        *filter = NULL;
    }
    return pin;
}

static void callback(STREAM *s, DWORD message, DWORD param)
{
    if (driverCallback)
        driverCallback(s->Callback, HIWORD(s->Flags), (HANDLE)s->Handle, message, s->Instance, param, 0);
}

static void resetRender(STREAM *s)
{
    WkPcmResetQuality(&s->Rs, s->Client.nSamplesPerSec, s->Device.nSamplesPerSec, s->Quality);
}

/* Fills a packet from the queued headers: copied unchanged when the formats
 * match and the volume is full, as WDMWAV16.DRV's render copies, converted
 * otherwise. The packet carries the client bytes it plays (ClientBytes): of
 * converted output only the frames the converter has done with (WkPcmDone),
 * so that those it holds count with the packet that plays them. A consumed
 * header keeps the count of client bytes up to its end in reserved, and
 * finishes when they have played (retireRender). Once the last queued
 * header is consumed the frames held are drained (WkPcmDrain) into this
 * packet and, resumed, the next ones; when nothing is held any more the
 * converter is reset, and a header written meanwhile follows in the same
 * packet (design record 0181, section 4.5). */
static ULONG fillRender(STREAM *s, PACKET *k)
{
    ULONG made = 0, credit = 0;
    WK_PCM_U32 done = WkPcmDone(&s->Rs);
    BOOL copy = s->Volume == 0xffffffffUL && s->Client.nSamplesPerSec == s->Device.nSamplesPerSec &&
                s->Client.nChannels == s->Device.nChannels && s->Client.wBitsPerSample == s->Device.wBitsPerSample;
    if (s->Rs.Drain) made = WkPcmDrain(&s->Rs, k->Data, s->PacketBytes, &s->Device, s->Volume);
    for (;;) {
        LPWAVEHDR h;
        ULONG used;
        if (s->Rs.Drain) {
            if (WkPcmHeld(&s->Rs)) break;
            credit += (WkPcmDone(&s->Rs) - done) * s->Client.nBlockAlign;
            resetRender(s);
            done = 0;
        }
        h = s->Fill;
        if (!h || made + s->Device.nBlockAlign > s->PacketBytes) break;
        used = h->dwBufferLength - s->FillOffset;
        if (!s->FillOffset && (h->dwFlags & WHDR_BEGINLOOP) && s->LoopStart != h) {
            s->LoopStart = h;
            s->LoopsLeft = h->dwLoops ? h->dwLoops - 1 : 0;
        }
        if (copy) {
            ULONG room = s->PacketBytes - made;
            room -= room % s->Client.nBlockAlign;
            used -= used % s->Client.nBlockAlign;
            if (used > room) used = room;
            memcpy(k->Data + made, (const BYTE *)h->lpData + s->FillOffset, used);
            made += used;
            credit += used;
        } else {
            made += WkPcmConvert(&s->Rs, (const BYTE *)h->lpData + s->FillOffset, &used, &s->Client,
                                 k->Data + made, s->PacketBytes - made, &s->Device, s->Volume);
        }
        s->FillOffset += used;
        s->Consumed += used;
        if (s->FillOffset + s->Client.nBlockAlign > h->dwBufferLength) {
            /* Header consumed: repeat the loop or move on. */
            h->reserved = s->Consumed;
            s->FillOffset = 0;
            if ((h->dwFlags & WHDR_ENDLOOP) && s->LoopStart) {
                if (s->LoopsLeft) { s->LoopsLeft--; s->Fill = s->LoopStart; continue; }
                s->LoopStart = NULL;
            }
            s->Fill = h->lpNext;
            if (!s->Fill)
                made += WkPcmDrain(&s->Rs, k->Data + made, s->PacketBytes - made, &s->Device, s->Volume);
        } else if (!used) break;
    }
    k->ClientBytes = credit + (WkPcmDone(&s->Rs) - done) * s->Client.nBlockAlign;
    return made;
}

/* The client bytes played: those of retired requests, and of the requests in
 * flight the part the pin's offset has reached, whose padding plays no
 * client byte. */
static ULONGLONG renderPosition(const STREAM *s, ULONGLONG playOffset)
{
    ULONGLONG bytes = s->ClientDone, left, share;
    int i;
    if (!s->Device.nAvgBytesPerSec || playOffset <= s->DeviceDone) return bytes;
    left = playOffset - s->DeviceDone;
    for (i = 0; i < s->Count; ++i) {
        const PACKET *k = &s->Packet[(s->First + i) % PACKETS];
        /* One the pin refused takes no time there, as at its retirement. */
        if (k->Failed) { bytes += k->ClientBytes; continue; }
        if (left < k->Bytes) {
            share = left * s->Client.nAvgBytesPerSec / s->Device.nAvgBytesPerSec;
            return bytes + (share < k->ClientBytes ? share : k->ClientBytes);
        }
        bytes += k->ClientBytes;
        left -= k->Bytes;
    }
    return bytes;
}

/* A render stream has a header to fill from or a drain to finish. */
static BOOL renderPending(const STREAM *s)
{
    return s->Fill || s->Rs.Drain;
}

/* Returns the headers whose audio has played, in order: those consumed,
 * none from the start of a loop that will still repeat, whose bytes are all
 * among the client bytes done; every one with all set. */
static void retireRender(STREAM *s, BOOL all)
{
    for (;;) {
        LPWAVEHDR h;
        EnterCriticalSection(&s->Lock);
        h = s->Head;
        if (!h || (!all && (h == s->Fill || h == s->LoopStart || (LONG)((DWORD)s->ClientDone - (DWORD)h->reserved) < 0))) {
            LeaveCriticalSection(&s->Lock);
            return;
        }
        s->Head = h->lpNext;
        if (!s->Head) s->Tail = NULL;
        if (s->Fill == h) { s->Fill = s->Head; s->FillOffset = 0; }
        LeaveCriticalSection(&s->Lock);
        h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        trace("WOM_DONE %lx", (DWORD)h);
        callback(s, WOM_DONE, (DWORD)h);
    }
}

/* A packet that came out empty, its client frames read but none played in
 * it (converting down, a last header whose frames hold no output position):
 * its client bytes go with the request submitted last while one is in
 * flight, so that its headers finish when the audio before them has played,
 * and are done at once with none in flight. */
static void settleEmpty(STREAM *s, PACKET *k)
{
    if (s->Count) s->Packet[(s->First + s->Count - 1) % PACKETS].ClientBytes += k->ClientBytes;
    else s->ClientDone += k->ClientBytes;
    k->ClientBytes = 0;
}

/* Submits a packet as the ring's newest request; one that fails at once is
 * retired in its turn. TRUE when the device was removed. */
static BOOL submitRemoved(STREAM *s, PACKET *k, ULONG bytes)
{
    DWORD n, error;
    memset(&k->Header, 0, sizeof(k->Header));
    k->Header.Size = sizeof(KSSTREAM_HEADER);
    k->Header.PresentationTime.Numerator = k->Header.PresentationTime.Denominator = 1;
    k->Header.FrameExtent = s->PacketBytes;
    k->Header.DataUsed = s->Capture ? 0 : bytes;
    k->Header.Data = k->Data;
    k->Bytes = bytes;
    ResetEvent(k->Ov.hEvent);
    ++s->Count;
    k->Failed = FALSE;
    k->Ov.Internal = 0;
    if (DeviceIoControl(s->Pin, s->Capture ? IOCTL_KS_READ_STREAM : IOCTL_KS_WRITE_STREAM, NULL, 0,
                        &k->Header, sizeof(k->Header), &n, &k->Ov)) return FALSE;
    error = GetLastError();
    if (error == ERROR_IO_PENDING) return FALSE;
    k->Failed = TRUE;
    SetEvent(k->Ov.hEvent);
    return removedStatus((ULONG)k->Ov.Internal) || removedError(error);
}

/* Waits for every request in flight (after the pin was stopped). One that
 * the driver does not give back in 5 seconds still owns its packet, so the
 * ring is not used again: FALSE, and the stream ends as if removed. */
static BOOL drain(STREAM *s)
{
    for (; s->Count; --s->Count, s->First = (s->First + 1) % PACKETS) {
        PACKET *k = &s->Packet[s->First];
        DWORD n;
        if (WaitForSingleObject(k->Ov.hEvent, s->Stuck ? 0 : 5000) != WAIT_OBJECT_0) {
            s->Stuck = TRUE;
            trace("request %d not returned", s->First);
            return FALSE;
        }
        GetOverlappedResult(s->Pin, &k->Ov, &n, FALSE);
    }
    return TRUE;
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
        made = WkPcmConvert(&s->Rs, data, &used, &s->Device, (BYTE *)h->lpData + h->dwBytesRecorded,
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

static void removeStream(STREAM *s)
{
    EnterCriticalSection(&s->Lock);
    s->Removed = TRUE;
    s->Fill = s->LoopStart = NULL;
    s->FillOffset = 0;
    LeaveCriticalSection(&s->Lock);
    drain(s);
    if (s->Capture) returnCapture(s, TRUE);
    else retireRender(s, TRUE);
}

/* ------------------------------------------------------------ worker */

#ifndef CLOSE_WAIT_MS
#define CLOSE_WAIT_MS 10000
#endif
static void freeStream(STREAM *s);

static DWORD WINAPI worker(LPVOID context)
{
    STREAM *s = context;
    HANDLE waits[3];
    ULONG state = KSSTATE_PAUSE;
    /* A render pin runs once the first requests are queued (below): a
     * WaveCyclic port would otherwise start the DMA buffer on silence. */
    if (!s->Capture) setState(s->Pin, KSSTATE_PAUSE);
    for (;;) {
        int count = 1;
        LONG command = InterlockedExchange((LPLONG)&s->Command, CMD_NONE);
        if (watchDue(&s->Watch)) streamLevels(s);
        if (command != CMD_NONE) {
            if (!s->Removed) switch (command) {
            case CMD_PAUSE:
                moveState(s->Pin, state, KSSTATE_PAUSE); state = KSSTATE_PAUSE;
                break;
            case CMD_START:
                WkPcmReset(&s->Rs, s->Device.nSamplesPerSec, s->Client.nSamplesPerSec);
                moveState(s->Pin, state, KSSTATE_RUN); state = KSSTATE_RUN;
                break;
            case CMD_RESTART:                              /* below, once a request is queued */
                break;
            case CMD_STOP:                                 /* waveInStop */
                moveState(s->Pin, state, KSSTATE_PAUSE); state = KSSTATE_PAUSE;
                returnCapture(s, FALSE);
                break;
            case CMD_RESET:
                moveState(s->Pin, state, KSSTATE_STOP);
                if (!drain(s)) { removeStream(s); break; }
                if (s->Capture) returnCapture(s, TRUE);
                else {
                    EnterCriticalSection(&s->Lock);
                    s->Fill = NULL; s->FillOffset = 0; s->LoopStart = NULL;
                    LeaveCriticalSection(&s->Lock);
                    retireRender(s, TRUE);
                    resetRender(s);
                }
                s->ClientDone = s->DeviceDone = 0;
                s->Consumed = 0;
                state = KSSTATE_PAUSE;
                moveState(s->Pin, KSSTATE_STOP, state);
                break;
            }
            SetEvent(s->Done);
        }
        if (s->Exit) break;
        if (s->Removed) { WaitForSingleObject(s->Wake, INFINITE); continue; }
        /* Completed requests, in the order submitted: one that completes
         * before an older one waits for its turn. */
        while (s->Count) {
            PACKET *k = &s->Packet[s->First];
            DWORD n;
            if (WaitForSingleObject(k->Ov.hEvent, 0) != WAIT_OBJECT_0) break;
            if (!GetOverlappedResult(s->Pin, &k->Ov, &n, FALSE) &&
                (removedStatus((ULONG)k->Ov.Internal) || removedError(GetLastError()))) {
                removeStream(s);
                break;
            }
            trace("done %d bytes %lu client %lu", s->First, k->Bytes, k->ClientBytes);
            s->First = (s->First + 1) % PACKETS;
            --s->Count;
            if (s->Capture) deliverCapture(s, k->Data, k->Header.DataUsed);
            else {
                s->ClientDone += k->ClientBytes;
                if (!k->Failed) s->DeviceDone += k->Bytes;
                retireRender(s, FALSE);
            }
        }
        if (s->Removed) continue;
        /* New requests. */
        while (s->Count < PACKETS) {
            PACKET *k = &s->Packet[(s->First + s->Count) % PACKETS];
            if (s->Capture) {
                if (state != KSSTATE_RUN) break;
                if (submitRemoved(s, k, 0)) { removeStream(s); break; }
            } else {
                ULONG bytes;
                BOOL pending;
                EnterCriticalSection(&s->Lock);
                pending = renderPending(s);
                bytes = pending ? fillRender(s, k) : 0;
                LeaveCriticalSection(&s->Lock);
                if (!pending) break;
                if (!bytes) {                      /* nothing to play: a header without whole frames among others */
                    settleEmpty(s, k);
                    retireRender(s, FALSE);
                    continue;
                }
                scalePacket(s, k->Data, bytes);
                if (bytes < s->PacketBytes && !s->Fill && !s->OnMixer) {
                    /* End of the queued data: complete the request with
                     * silence (ICHAUD.SYS returned short last mappings
                     * about 0.4 s late). */
                    memset(k->Data + bytes, s->Device.wBitsPerSample == 8 ? 0x80 : 0, s->PacketBytes - bytes);
                    bytes = s->PacketBytes;
                }
                trace("submit %d bytes %lu client %lu", (int)(k - s->Packet), bytes, k->ClientBytes);
                if (submitRemoved(s, k, bytes)) { removeStream(s); break; }
            }
        }
        if (s->Removed) continue;
        if (!s->Capture && s->Running && state == KSSTATE_PAUSE) {
            int i;
            for (i = 0; i < s->Count && s->Packet[(s->First + i) % PACKETS].Failed; ++i) ;
            if (i < s->Count) { setState(s->Pin, KSSTATE_RUN); state = KSSTATE_RUN; trace("run"); }
        }
        /* Sleep until the oldest request completes or the client calls; a
         * driver that refuses requests at once is asked again after 50 ms. */
        waits[0] = s->Wake;
        if (s->Watch.Pending) waits[count++] = s->Watch.Ov.hEvent;
        if (s->Count && !s->Packet[s->First].Failed) waits[count++] = s->Packet[s->First].Ov.hEvent;
        WaitForMultipleObjects(count, waits, FALSE, 50);
    }
    if (!s->Removed) moveState(s->Pin, state, KSSTATE_STOP);
    drain(s);
    if (InterlockedExchange(&s->Left, 1)) freeStream(s);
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

static void freeStream(STREAM *s);

static DWORD openStream(BOOL capture, UINT id, DWORD *user, OPENDESC *desc, DWORD flags)
{
    ENDPOINT *ep;
    STREAM *s;
    WAVEFMT client;
    DWORD result = MMSYSERR_ALLOCATED;
    HMODULE held;
    int i;
    enumerate();
    if ((int)id >= (capture ? nIn : nOut)) return MMSYSERR_BADDEVICEID;
    ep = capture ? &ins[id] : &outs[id];
    if (!waveAvailable(ep)) return MMSYSERR_NOTENABLED;
    if (!desc || !desc->lpFormat) return MMSYSERR_INVALPARAM;
    memset(&client, 0, sizeof(client));
    memcpy(&client, desc->lpFormat, desc->lpFormat->wFormatTag == WAVE_FORMAT_PCM ? 16 : 14);
    if (!pcmFormat(&client)) return WAVERR_BADFORMAT;
    if (flags & WAVE_FORMAT_QUERY) return MMSYSERR_NOERROR;
    if (!capture && !policy.VolumeControl && !keptVolume(ep)) return MMSYSERR_NOMEM;
    s = (STREAM *)GlobalAlloc(GPTR, sizeof(*s));
    if (!s) return MMSYSERR_NOMEM;
    s->Capture = capture;
    s->Ep = *ep;
    s->Client = client;
    s->Callback = desc->dwCallback;
    s->Instance = desc->dwInstance;
    s->Flags = flags;
    s->Handle = desc->hWave;
    s->Volume = capture || policy.VolumeControl ? 0xffffffffUL : ep->Kept->Volume;
    s->Level = 0xffffffffUL;
    s->Quality = (WORD)policy.Quality;
    s->Pin = createDevicePin(ep, &client, &s->Device, &s->Filter, &result, &s->OnMixer);
    if (!s->Pin) { GlobalFree((HGLOBAL)s); return result; }
    s->PacketBytes = s->Device.nAvgBytesPerSec * PACKET_MS / 1000 / s->Device.nBlockAlign * s->Device.nBlockAlign;
    if (s->PacketBytes < s->Device.nBlockAlign) s->PacketBytes = s->Device.nBlockAlign;
    for (i = 0; i < PACKETS; ++i) {
        s->Packet[i].Data = (BYTE *)GlobalAlloc(GPTR, s->PacketBytes);
        s->Packet[i].Ov.hEvent = CreateEvent(NULL, TRUE, TRUE, NULL);
    }
    if (capture) WkPcmReset(&s->Rs, s->Device.nSamplesPerSec, s->Client.nSamplesPerSec);
    else resetRender(s);
    InitializeCriticalSection(&s->Lock);
    s->Wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s->Done = CreateEvent(NULL, TRUE, FALSE, NULL);
    s->Running = !capture;
    streamLevelsOpen(s);
    setState(s->Pin, KSSTATE_ACQUIRE);
    setState(s->Pin, KSSTATE_PAUSE);
    held = holdSelf();
    s->Thread = ownThread(&held, worker, s, &s->ThreadId);
    if (!s->Thread) {
        releaseSelf(held);
        moveState(s->Pin, KSSTATE_PAUSE, KSSTATE_STOP);
        freeStream(s);
        return MMSYSERR_NOMEM;
    }
    SetThreadPriority(s->Thread, THREAD_PRIORITY_HIGHEST);
    *user = (DWORD)s;
    trace("open %s %lu Hz %u ch %u bit -> pin %lu Hz %u ch %u bit, packet %lu", capture ? "in" : "out",
          client.nSamplesPerSec, client.nChannels, client.wBitsPerSample, s->Device.nSamplesPerSec,
          s->Device.nChannels, s->Device.wBitsPerSample, s->PacketBytes);
    callback(s, capture ? WIM_OPEN : WOM_OPEN, 0);
    return MMSYSERR_NOERROR;
}

/* What the stream holds, once its worker is through with it. */
static void freeStream(STREAM *s)
{
    int i;
    if (s->Thread) CloseHandle(s->Thread);
    watchClose(&s->Watch);
    CloseHandle(s->Pin);
    CloseHandle(s->Filter);
    /* A request the driver still owns after the pin's close keeps its
     * packet, and the stream that holds it, for the process's life. */
    if (s->Count) { s->Stuck = FALSE; drain(s); }
    if (!s->Stuck)
        for (i = 0; i < PACKETS; ++i) { CloseHandle(s->Packet[i].Ov.hEvent); GlobalFree((HGLOBAL)s->Packet[i].Data); }
    CloseHandle(s->Wake);
    CloseHandle(s->Done);
    DeleteCriticalSection(&s->Lock);
    if (!s->Stuck) GlobalFree((HGLOBAL)s);
}

/* A worker that is still in a request or a callback after ten seconds, or
 * is the thread that closes, frees the stream itself when it ends; it holds
 * the DLL until then (ownThread). */
static DWORD closeStream(STREAM *s)
{
    DWORD message = s->Capture ? WIM_CLOSE : WOM_CLOSE;
    if (s->Head) return WAVERR_STILLPLAYING;
    s->Exit = 1;
    SetEvent(s->Wake);
    if (!s->Thread || (s->ThreadId != GetCurrentThreadId() && WaitForSingleObject(s->Thread, CLOSE_WAIT_MS) == WAIT_OBJECT_0)) {
        STREAM told = *s;
        freeStream(s);
        callback(&told, message, 0);
        return MMSYSERR_NOERROR;
    }
    trace("close left to the worker");
    callback(s, message, 0);
    if (InterlockedExchange(&s->Left, 1)) {
        WaitForSingleObject(s->Thread, INFINITE);      /* past its last use of the stream */
        freeStream(s);
    }
    return MMSYSERR_NOERROR;
}

static DWORD enqueue(STREAM *s, LPWAVEHDR h)
{
    EnterCriticalSection(&s->Lock);
    if (s->Removed) {
        LeaveCriticalSection(&s->Lock);
        return MMSYSERR_NOTENABLED;
    }
    h->lpNext = NULL;
    h->dwFlags = (h->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    if (s->Capture) h->dwBytesRecorded = 0;
    if (s->Tail) s->Tail->lpNext = h; else s->Head = h;
    s->Tail = h;
    if (!s->Capture && !s->Fill) { s->Fill = h; s->FillOffset = 0; }
    LeaveCriticalSection(&s->Lock);
    SetEvent(s->Wake);
    return MMSYSERR_NOERROR;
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
        if (property(s->Pin, &KSPROPSETID_Audio, 5, 1, &p, sizeof(p), &pos, sizeof(pos), &got))
            /* The host's mixer holds a paused client's position while its
             * requests still return, and is given no padding. */
            bytes = s->OnMixer ? pos.PlayOffset / s->Device.nBlockAlign * s->Client.nBlockAlign :
                                 renderPosition(s, pos.PlayOffset);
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
    if (!capture) lstrcpy(name, outs[id].Shown);
    else if (ins[id].Name[0]) lstrcpy(name, ins[id].Name);
    else wsprintf(name, "WINWDM Wave In %u", id + 1);
    for (i = 0; name[i] && i < 31; ++i) c.szPname[i] = (WCHAR)name[i];
    c.dwFormats = 0xfff;                                /* every 11/22/44 kHz format through conversion */
    c.wChannels = 2;
    c.dwSupport = capture ? 0 : WAVECAPS_VOLUME | WAVECAPS_SAMPLEACCURATE |
                  (outs[id].MaxChannels >= 2 ? WAVECAPS_LRVOLUME : 0);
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
        return enqueue(s, (LPWAVEHDR)p1);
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
        return outputVolume(id, s, NULL, (DWORD *)p1);
    case WODM_SETVOLUME:
        enumerate();
        return outputVolume(id, s, &p1, NULL);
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
        return enqueue(s, (LPWAVEHDR)p1);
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
        reapNotifiers();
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
    if (reason == DLL_PROCESS_ATTACH) {
        char path[MAX_PATH];
        self = (HMODULE)module;
        InitializeCriticalSection(&enumLock);
        InitializeCriticalSection(&mixLock);
        InitializeCriticalSection(&traceLock);
        if (GetEnvironmentVariable("WDMWAVE_TRACE", path, sizeof(path)))
            traceFile = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        driverCallback = (DRIVERCALLBACK)GetProcAddress(GetModuleHandle("WINMM.DLL"), "DriverCallback");
        ntCreateFile = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        midiForget();
        forgetVolumes();
        forgetNotifiers();
        if (traceFile != INVALID_HANDLE_VALUE) CloseHandle(traceFile);
        if (control != INVALID_HANDLE_VALUE) CloseHandle(control);
        DeleteCriticalSection(&traceLock);
        DeleteCriticalSection(&mixLock);
        DeleteCriticalSection(&enumLock);
    }
    return TRUE;
}
