/* WDMWAVE.DLL over the host's mixer, its shared levels and its mixer driver
 * (design record 0181, sections 6.4, 7 and 12): the driver's own messages,
 * with a registry, a host, its wave filters and pins, and a second program
 * modelled in the process. Win32 only; elsewhere it says so and passes.
 *
 * The driver passes pointers in DWORDs: on x64 the test is linked without
 * large addresses, so that every pointer has 32 bits (src/mk/gui.mk).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
int main(void)
{
    puts("wavemix_nt_test: not run, it needs Win32");
    return 0;
}
#else
#include <windows.h>
#include <mmsystem.h>
#include <winioctl.h>

#define CLOSE_WAIT_MS 100
static unsigned checks, failures;
#define NAMED(name, x) do { \
    ++checks; \
    if (!(x)) { ++failures; printf("FAIL %s (line %d)\n", name, __LINE__); fflush(stdout); } \
} while (0)

static HANDLE WINAPI fakeFile(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static BOOL WINAPI fakeClose(HANDLE);
static BOOL WINAPI fakeIo(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static BOOL WINAPI fakeResult(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
static LONG WINAPI fakeOpen(HKEY, LPCSTR, PHKEY);
static LONG WINAPI fakeEnum(HKEY, DWORD, LPSTR, DWORD);
static LONG WINAPI fakeCloseKey(HKEY);
static LONG WINAPI fakeQuery(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
#define CreateFileA fakeFile
#define CloseHandle fakeClose
#define DeviceIoControl fakeIo
#define GetOverlappedResult fakeResult
#define RegOpenKeyA fakeOpen
#define RegEnumKeyA fakeEnum
#define RegCloseKey fakeCloseKey
#define RegQueryValueExA fakeQuery
static unsigned noMemory;              /* allocations that fail */
static HGLOBAL WINAPI fakeAlloc(UINT flags, SIZE_T bytes)
{
    if (noMemory) { --noMemory; return NULL; }
    return GlobalAlloc(flags, bytes);
}
#define GlobalAlloc fakeAlloc
/* The host's service stopped, and the program that is asked to start it. */
static BOOL stopped;
static unsigned starts;
static BOOL WINAPI fakeProcess(LPCSTR app, LPSTR command, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inherit,
    DWORD flags, LPVOID environment, LPCSTR folder, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi);
#define CreateProcessA fakeProcess
/* The DLL's references to itself: taken before each thread, given back at
 * its end. This program stands for the DLL. */
static volatile LONG taken, given, threads;
static unsigned noThread;              /* threads that cannot be made */
static BOOL another;                   /* a DLL of the same name is loaded first */
static BOOL unlocked(void);            /* this thread has none of the DLL's locks */
static HMODULE WINAPI countedLoad(LPCSTR name)
{
    char path[MAX_PATH];
    GetModuleFileNameA(NULL, path, sizeof(path));
    NAMED("locks", unlocked());
    if (another && !strchr(name, '\\')) { InterlockedIncrement(&taken); return (HMODULE)&another; }
    NAMED("references", !strcmp(strrchr(path, '\\') + 1, name) || !strcmp(path, name));
    InterlockedIncrement(&taken);
    return GetModuleHandleA(NULL);
}
static BOOL WINAPI countedFree(HMODULE module) { (void)module; NAMED("locks", unlocked()); InterlockedIncrement(&given); return TRUE; }
static VOID WINAPI countedLeave(HMODULE module, DWORD code)
{
    NAMED("references", module == GetModuleHandleA(NULL));
    InterlockedIncrement(&given);
    ExitThread(code);
}
static FARPROC WINAPI countedProc(HMODULE module, LPCSTR name)
{
    union { HMODULE (WINAPI *load)(LPCSTR); BOOL (WINAPI *release)(HMODULE); VOID (WINAPI *leave)(HMODULE, DWORD); FARPROC proc; } e;
    if (!strcmp(name, "LoadLibraryA")) { e.load = countedLoad; return e.proc; }
    if (!strcmp(name, "FreeLibrary")) { e.release = countedFree; return e.proc; }
    if (!strcmp(name, "FreeLibraryAndExitThread")) { e.leave = countedLeave; return e.proc; }
    return GetProcAddress(module, name);
}
static HANDLE WINAPI countedThread(LPSECURITY_ATTRIBUTES security, DWORD stack, LPTHREAD_START_ROUTINE run, LPVOID context, DWORD flags, LPDWORD id)
{
    NAMED("references", taken - given > 0);
    if (noThread) { --noThread; return NULL; }
    InterlockedIncrement(&threads);
    return CreateThread(security, stack, run, context, flags, id);
}
#define GetProcAddress countedProc
#define CreateThread countedThread
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#endif
#include "../mmdrv/wdmwave.c"
#undef CreateFileA
#undef CloseHandle
#undef DeviceIoControl
#undef GetOverlappedResult
#undef RegOpenKeyA
#undef RegEnumKeyA
#undef RegCloseKey
#undef RegQueryValueExA
#undef GlobalAlloc
#undef CreateProcessA
#undef GetProcAddress
#undef CreateThread

/* --------------------------------------------------------------- the model */
#define OUTPUTS 3
#define FILES 64
#define QUEUED 32
enum { FREE, CONTROL, FILTER, PIN };
typedef struct { OVERLAPPED *Io; const KSSTREAM_HEADER *Header; } REQUEST;
typedef struct {
    int Kind;
    HANDLE Handle;
    unsigned Output;
    BOOL Client;                       /* PIN: of the mixer; CONTROL: a stream registered */
    ULONG State;
    WAVEFMT Format;
    ULONGLONG Played;
    REQUEST Queue[QUEUED];
    unsigned Count;
    OVERLAPPED *Wait;                  /* CONTROL */
    WH_MIXER_WAIT *WaitData;
} FILEMODEL;
static CRITICAL_SECTION lock;
static FILEMODEL files[FILES];
static struct { const char *Name; ULONG Channels, Bits, MinRate, MaxRate; BOOL PortCls, Refuse, Absent; WH_MIXER_STATE Levels; BOOL Broken; } out[OUTPUTS];
static WK_AUDIO_POLICY settings;
static BOOL noHost, refuseWaits;
static ULONG now = 1, waitsTaken;
static BYTE heard[1 << 20];
static unsigned heardBytes;
static ULONG lastMark;
static struct { DWORD Message, Param; DWORD_PTR Instance; DWORD Thread; } told[64];
static unsigned tolds;
static void (*inCallback)(void), (*onDone)(void);

static FILEMODEL *find(HANDLE h)
{
    unsigned i;
    for (i = 0; i < FILES; ++i) if (files[i].Kind != FREE && files[i].Handle == h) return &files[i];
    return NULL;
}
static HANDLE make(int kind, unsigned output)
{
    unsigned i;
    HANDLE h = CreateEvent(NULL, FALSE, FALSE, NULL);
    EnterCriticalSection(&lock);
    for (i = 0; i < FILES && files[i].Kind != FREE; ++i) ;
    memset(&files[i], 0, sizeof(files[i]));
    files[i].Kind = kind;
    files[i].Handle = h;
    files[i].Output = output;
    LeaveCriticalSection(&lock);
    return h;
}
static void end(OVERLAPPED *io, ULONG status, ULONG bytes)
{
    io->InternalHigh = bytes;
    io->Internal = status;
    SetEvent(io->hEvent);
}
/* With lock held: a new generation ends every wait. */
static void bump(void)
{
    unsigned i;
    ++now;
    for (i = 0; i < FILES; ++i)
        if (files[i].Kind == CONTROL && files[i].Wait) {
            files[i].WaitData->Generation = now;
            end(files[i].Wait, 0, sizeof(WH_MIXER_WAIT));
            files[i].Wait = NULL;
        }
}
static HANDLE WINAPI fakeFile(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES attrs, DWORD create, DWORD flags, HANDLE t)
{
    (void)access; (void)share; (void)attrs; (void)create; (void)flags; (void)t;
    if (!strcmp(path, "\\\\.\\WDMHOST") && !noHost && !stopped) return make(CONTROL, 0);
    if (!strncmp(path, "\\\\.\\WDMIF", 9)) return make(FILTER, (unsigned)(path[9] - '5'));
    SetLastError(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
}
static BOOL WINAPI fakeClose(HANDLE h)
{
    FILEMODEL *f;
    EnterCriticalSection(&lock);
    f = find(h);
    if (f) {
        if (f->Kind == CONTROL) {
            if (f->Wait) { end(f->Wait, 0xc0000120UL, 0); f->Wait = NULL; }
            if (f->Client && !--out[f->Output].Levels.Active) { ++out[f->Output].Levels.Changes; bump(); }
        }
        while (f->Kind == PIN && f->Count) end(f->Queue[--f->Count].Io, 0xc0000120UL, 0);
        f->Kind = FREE;
    }
    LeaveCriticalSection(&lock);
    return CloseHandle(h);
}
static BOOL refuse(DWORD error) { LeaveCriticalSection(&lock); SetLastError(error); return FALSE; }
static BOOL answer(LPDWORD used, DWORD bytes) { *used = bytes; LeaveCriticalSection(&lock); return TRUE; }

/* As WDMHOST.SYS answers the audio requests (host/haudio.c). */
static BOOL control_(FILEMODEL *f, DWORD code, void *in, DWORD inSize, void *data, DWORD outSize, LPDWORD used, OVERLAPPED *io)
{
    if (code == WH_IOCTL_AUDIO_POLICY) {
        if (outSize < sizeof(settings)) return refuse(ERROR_INVALID_PARAMETER);
        memcpy(data, &settings, sizeof(settings));
        return answer(used, sizeof(settings));
    }
    if (code == WH_IOCTL_MIXER_WAIT) {
        if (((WH_MIXER_WAIT *)in)->Generation != now) {
            ((WH_MIXER_WAIT *)data)->Generation = now;
            end(io, 0, sizeof(WH_MIXER_WAIT));
            return answer(used, sizeof(WH_MIXER_WAIT));
        }
        if (refuseWaits) return refuse(ERROR_NO_SYSTEM_RESOURCES);
        ++waitsTaken;
        f->Wait = io;
        f->WaitData = data;
        io->Internal = ERROR_IO_PENDING;
        return refuse(ERROR_IO_PENDING);
    }
    {
        const WH_MIXER_SET *set = in;
        unsigned i = set->Interface - 5;
        WH_MIXER_STATE *l;
        if ((code != WH_IOCTL_MIXER_GET && code != WH_IOCTL_MIXER_SET) || i >= OUTPUTS || set->Pin || out[i].Broken || outSize < sizeof(*l))
            return refuse(ERROR_INVALID_PARAMETER);
        l = &out[i].Levels;
        if (code == WH_IOCTL_MIXER_SET) {
            WH_MIXER_STATE old = *l;
            if (inSize != sizeof(*set)) return refuse(ERROR_INVALID_PARAMETER);
            if (set->Line == WH_MIXER_LINE_STREAM) {
                f->Client = TRUE;
                f->Output = i;
                if (!l->Active++) ++l->Changes;
            } else {
                ULONG bit = set->Line == 1 ? 1 : 2, *level = set->Line == 1 ? (ULONG *)&l->Master : (ULONG *)&l->Wave;
                if (set->Mask & 1) *level = set->Volume;
                if (set->Mask & 2) l->Mute = set->Mute ? l->Mute | bit : l->Mute & ~bit;
            }
            if (memcmp(&old, l, sizeof(old))) bump();
        }
        l->Version = 1;
        l->Generation = now;
        memcpy(data, l, sizeof(*l));
        return answer(used, sizeof(*l));
    }
}

static BOOL WINAPI fakeIo(HANDLE h, DWORD code, LPVOID in, DWORD inSize, LPVOID data, DWORD outSize, LPDWORD used, LPOVERLAPPED io)
{
    FILEMODEL *f;
    KSPROPERTY *p = in;
    EnterCriticalSection(&lock);
    f = find(h);
    if (!f) return refuse(ERROR_INVALID_HANDLE);
    if (f->Kind == CONTROL) return control_(f, code, in, inSize, data, outSize, used, io);
    if (code == IOCTL_KS_PROPERTY && !memcmp(&p->Set, &mixClientSet, sizeof(GUID))) {
        if (f->Kind == FILTER ? p->Id != 1 || !out[f->Output].PortCls : p->Id || !f->Client) return refuse(ERROR_NOT_FOUND);
        *(ULONG *)data = f->Kind == FILTER ? settings.SoftwareMixer != 0 : 1;
        return answer(used, 4);
    }
    if (code == IOCTL_KS_PROPERTY && f->Kind == FILTER) {
        switch (p->Id) {
        case 1: case 2: case 7: *(ULONG *)data = 1; return answer(used, 4);
        case 3: {
            KSMULTIPLE_ITEM *items = data;
            KSDATARANGE_AUDIO *r = (KSDATARANGE_AUDIO *)(items + 1);
            memset(data, 0, sizeof(*items) + sizeof(*r));
            items->Size = sizeof(*items) + sizeof(*r);
            items->Count = 1;
            r->DataRange.FormatSize = sizeof(*r);
            r->DataRange.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
            r->MaximumChannels = out[f->Output].Channels;
            r->MinimumBitsPerSample = out[f->Output].Bits;
            r->MaximumBitsPerSample = 16;
            r->MinimumSampleFrequency = out[f->Output].MinRate;
            r->MaximumSampleFrequency = out[f->Output].MaxRate;
            return answer(used, items->Size);
        }
        }
        return refuse(ERROR_NOT_FOUND);
    }
    if (code == IOCTL_KS_PROPERTY) {
        if (!memcmp(&p->Set, &KSPROPSETID_Connection, sizeof(GUID)) && p->Flags == 2) {
            f->State = *(ULONG *)data;
            if (f->State == KSSTATE_STOP) {
                while (f->Count) end(f->Queue[--f->Count].Io, ERROR_OPERATION_ABORTED, 0);
                f->Played = 0;
            }
            return answer(used, 0);
        }
        if (!memcmp(&p->Set, &KSPROPSETID_Audio, sizeof(GUID))) {
            ((KSAUDIO_POSITION *)data)->PlayOffset = f->Played;
            return answer(used, sizeof(KSAUDIO_POSITION));
        }
        return refuse(ERROR_NOT_FOUND);
    }
    if (code != IOCTL_KS_WRITE_STREAM || f->Count == QUEUED) return refuse(ERROR_INVALID_FUNCTION);
    f->Queue[f->Count].Io = io;
    f->Queue[f->Count++].Header = data;
    io->Internal = ERROR_IO_PENDING;
    return refuse(ERROR_IO_PENDING);
}
static BOOL WINAPI fakeResult(HANDLE h, LPOVERLAPPED io, LPDWORD bytes, BOOL wait)
{
    (void)h;
    if (wait) WaitForSingleObject(io->hEvent, INFINITE);
    *bytes = (DWORD)io->InternalHigh;
    if (io->Internal) SetLastError((DWORD)io->Internal);
    return !io->Internal;
}

static LONG WINAPI pinFile(PHANDLE pin, ACCESS_MASK access, OBJATTR *object, IOSB *io, PLARGE_INTEGER alloc, ULONG attrs,
                           ULONG share, ULONG disp, ULONG opts, PVOID ea, ULONG bytes)
{
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    FILEMODEL *f, *p;
    BOOL client;
    unsigned i;
    (void)access; (void)alloc; (void)attrs; (void)share; (void)disp; (void)opts; (void)ea; (void)bytes;
    memcpy(&connect, (const BYTE *)object->ObjectName->Buffer + sizeof(pinName) - sizeof(WCHAR), sizeof(connect));
    f = find(object->RootDirectory);
    lastMark = connect.c.Priority.PrioritySubClass;
    client = lastMark == WK_MIX_MARK && settings.SoftwareMixer && out[f->Output].PortCls && !out[f->Output].Refuse;
    io->Status = 0;
    if (!client && (connect.f.WaveFormatEx.nSamplesPerSec < out[f->Output].MinRate || connect.f.WaveFormatEx.nSamplesPerSec > out[f->Output].MaxRate))
        return (LONG)0xc0000001UL;
    for (i = 0; i < FILES; ++i)        /* one stream a pin, unless the mixer has it */
        if (files[i].Kind == PIN && files[i].Output == f->Output && !(client && files[i].Client)) return (LONG)0xc0000001UL;
    *pin = make(PIN, f->Output);
    p = find(*pin);
    p->Client = client;
    p->Format = connect.f.WaveFormatEx;
    return 0;
}

/* The device plays the oldest request of every running pin. */
static unsigned playOne(void)
{
    unsigned i, played = 0;
    EnterCriticalSection(&lock);
    for (i = 0; i < FILES; ++i) {
        FILEMODEL *f = &files[i];
        if (f->Kind != PIN || f->State != KSSTATE_RUN || !f->Count) continue;
        if (heardBytes + f->Queue[0].Header->DataUsed <= sizeof(heard)) {
            memcpy(heard + heardBytes, f->Queue[0].Header->Data, f->Queue[0].Header->DataUsed);
            heardBytes += f->Queue[0].Header->DataUsed;
        }
        f->Played += f->Queue[0].Header->DataUsed;
        end(f->Queue[0].Io, 0, sizeof(KSSTREAM_HEADER));
        memmove(&f->Queue[0], &f->Queue[1], --f->Count * sizeof(f->Queue[0]));
        ++played;
    }
    LeaveCriticalSection(&lock);
    return played;
}

static LONG WINAPI fakeOpen(HKEY key, LPCSTR name, PHKEY result)
{
    size_t n = strlen(HOST_KEY);
    if (key == HKEY_LOCAL_MACHINE && !strcmp(name, HOST_KEY)) { *result = (HKEY)(UINT_PTR)1; return 0; }
    if (key == HKEY_LOCAL_MACHINE && !strncmp(name, HOST_KEY "\\", n + 1)) name += n + 1;
    if (name[0] < '5' || name[0] >= '5' + OUTPUTS || name[1]) return ERROR_FILE_NOT_FOUND;
    *result = (HKEY)(UINT_PTR)(10 + name[0] - '5');
    return 0;
}
static LONG WINAPI fakeEnum(HKEY key, DWORD i, LPSTR name, DWORD size)
{
    unsigned n;
    (void)key; (void)size;
    for (n = 0; n < OUTPUTS; ++n)      /* the i-th that is there */
        if (!out[n].Absent && !i--) break;
    if (n == OUTPUTS) return ERROR_NO_MORE_ITEMS;
    i = n;
    name[0] = (char)('5' + i);         /* interfaces 5, 6 and 7 */
    name[1] = 0;
    return 0;
}
static LONG WINAPI fakeCloseKey(HKEY key) { (void)key; return 0; }
static LONG WINAPI fakeQuery(HKEY key, LPCSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD bytes)
{
    unsigned i = (unsigned)((UINT_PTR)key - 10);
    char text[200];
    (void)reserved;
    if (!strcmp(name, "Enabled")) { *type = REG_DWORD; *(DWORD *)data = 1; *bytes = 4; return 0; }
    if (!strcmp(name, "Reference")) strcpy(text, "Wave");
    else if (!strcmp(name, "Path")) sprintf(text, "\\\\.\\WDMIF%u", i + 5);
    else if (!strcmp(name, "FriendlyName") && out[i].Name) strcpy(text, out[i].Name);
    else return ERROR_FILE_NOT_FOUND;
    *type = REG_SZ;
    if (strlen(text) >= *bytes) { *bytes = (DWORD)strlen(text) + 1; return ERROR_MORE_DATA; }
    strcpy((char *)data, text);
    *bytes = (DWORD)strlen(text) + 1;
    return 0;
}

static unsigned closed;
static BOOL WINAPI tell(DWORD_PTR f, DWORD flags, HANDLE handle, DWORD message, DWORD_PTR instance, DWORD_PTR p1, DWORD_PTR p2)
{
    void (*hook)(void);
    (void)f; (void)flags; (void)handle; (void)p2;
    EnterCriticalSection(&lock);
    if (message == WKMX_CONTROL_CHANGE || message == WKMX_LINE_CHANGE) {
        if (tolds < 64) {
            told[tolds].Message = message;
            told[tolds].Param = (DWORD)p1;
            told[tolds].Thread = GetCurrentThreadId();
            told[tolds++].Instance = instance;
        }
        hook = inCallback;
        inCallback = NULL;
    } else if (message == WOM_DONE) {
        hook = onDone;
        onDone = NULL;
    } else {
        if (message == WOM_CLOSE) ++closed;
        hook = NULL;
    }
    LeaveCriticalSection(&lock);
    if (hook) hook();
    return TRUE;
}

/* ------------------------------------------------------------- the program */
static void begin(ULONG volume, ULONG mixer)
{
    unsigned i;
    memset(out, 0, sizeof(out));
    settings.Version = 1;
    settings.VolumeControl = volume;
    settings.SoftwareMixer = mixer;
    settings.QualitySetting = settings.Quality = 1;
    settings.BestAllowed = 1;
    for (i = 0; i < OUTPUTS; ++i) {
        out[i].Channels = 2;
        out[i].Bits = out[i].MaxRate = 16;
        out[i].MinRate = 8000;
        out[i].MaxRate = 48000;
        out[i].PortCls = TRUE;
        out[i].Levels.Master = out[i].Levels.Wave = 0xffffffffUL;
    }
    out[0].Name = "Speakers";
    out[1].Name = "Speakers 2";
    out[2].Name = "Speakers";
    tolds = heardBytes = waitsTaken = 0;
    noHost = refuseWaits = FALSE;
    forgetVolumes();
    DriverProc(0, NULL, DRV_LOAD_, 0, 0);
}
static BOOL eventually(BOOL (*test)(void));
static BOOL allEnded(void)
{
    NOTIFIER *n;
    for (n = ending; n; n = n->Next) if (WaitForSingleObject(n->Thread, 0) != WAIT_OBJECT_0) return FALSE;
    return TRUE;
}
static void finish(void)
{
    unsigned i, open = 0;
    NAMED("handles", eventually(allEnded));
    DriverProc(0, NULL, DRV_FREE_, 0, 0);
    if (control != INVALID_HANDLE_VALUE) { fakeClose(control); control = INVALID_HANDLE_VALUE; }
    for (i = 0; i < FILES; ++i) open += files[i].Kind != FREE;
    NAMED("handles", !open && !notifier && !ending && !mixHandles);
}
static DWORD openWave(UINT id, ULONG rate, ULONG channels, ULONG bits, DWORD *result)
{
    WAVEFMT f;
    OPENDESC desc;
    DWORD user = 0;
    makeFormat(&f, rate, channels, bits);
    memset(&desc, 0, sizeof(desc));
    desc.lpFormat = (LPWAVEFORMAT)&f;
    *result = wodMessage(id, WODM_OPEN, (DWORD)&user, (DWORD)&desc, 0);
    return user;
}
static void writeWave(DWORD user, WAVEHDR *h, void *data, DWORD bytes)
{
    memset(h, 0, sizeof(*h));
    h->lpData = data;
    h->dwBufferLength = bytes;
    h->dwFlags = WHDR_PREPARED;
    NAMED("write", wodMessage(0, WODM_WRITE, user, (DWORD)h, sizeof(*h)) == MMSYSERR_NOERROR);
}
static BOOL returnedIn(const WAVEHDR *h, DWORD ms)
{
    DWORD start = GetTickCount();
    while (!(*(volatile DWORD *)&h->dwFlags & WHDR_DONE)) {
        playOne();
        if (GetTickCount() - start > ms) return FALSE;
        Sleep(1);
    }
    return TRUE;
}
static BOOL eventually(BOOL (*test)(void))
{
    DWORD start = GetTickCount();
    while (!test()) { if (GetTickCount() - start > 3000) return FALSE; Sleep(2); }
    return TRUE;
}
static DWORD where(DWORD user)
{
    MMTIME t;
    t.wType = TIME_BYTES;
    wodMessage(0, WODM_GETPOS, user, (DWORD)&t, sizeof(t));
    return t.u.cb;
}
static FILEMODEL *pinOf(unsigned output)
{
    unsigned i;
    for (i = 0; i < FILES; ++i) if (files[i].Kind == PIN && files[i].Output == output) return &files[i];
    return NULL;
}
/* Another program sets a level. */
static void elsewhere(unsigned output, ULONG line, ULONG mask, ULONG volume, ULONG mute)
{
    WH_MIXER_SET set;
    WH_MIXER_STATE state;
    DWORD used;
    FILEMODEL other;
    memset(&other, 0, sizeof(other));
    set.Interface = output + 5; set.Pin = 0; set.Line = line; set.Mask = mask; set.Volume = volume; set.Mute = mute;
    EnterCriticalSection(&lock);
    control_(&other, WH_IOCTL_MIXER_SET, &set, sizeof(set), &state, sizeof(state), &used, NULL);
}
static short sound[2 * 9600];
static const short *heardAt(unsigned byte) { return (const short *)(heard + byte); }
static long scaled(short v, ULONG master, ULONG wave, ULONG stream, BOOL right)
{
    WK_MIX_GAIN g;
    long long t;
    WkMixGain(master, wave, stream, 0, &g);
    t = (long long)v * (right ? g.Right : g.Left) + 32768;
    return (long)(t >= 0 ? t / 65536 : -((65535 - t) / 65536));
}

/* ---------------------------------------------------------------- the tests */

/* Section 4.2's four rows: which pin a stream has, and one gain. */
static void rows(void)
{
    unsigned row, i;
    for (row = 0; row < 4; ++row) {
        ULONG volume = row & 1, mixer = row >> 1;
        DWORD a, b, r, level = 0, set = 0xf000f800UL;
        WAVEHDR h;
        begin(volume, mixer);
        NAMED("rows", wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0) == 3);
        NAMED("rows", mxdMessage(0, WKMX_GETNUMDEVS, 0, 0, 0) == (volume ? 3u : 0));
        a = openWave(0, 22050, 2, 16, &r);
        NAMED("rows", r == MMSYSERR_NOERROR && pinOf(0)->Client == (mixer != 0));
        /* The mixer gets the program's rate; a pin of its own the pin's. */
        NAMED("rows", pinOf(0)->Format.nSamplesPerSec == 22050 && lastMark == (mixer ? WK_MIX_MARK : 1UL));
        b = openWave(0, 48000, 1, 8, &r);
        NAMED("rows", (r == MMSYSERR_NOERROR) == (mixer != 0));
        if (mixer) wodMessage(0, WODM_CLOSE, b, 0, 0);
        NAMED("rows", ((STREAM *)a)->Quality == 1);
        NAMED("rows", wodMessage(0, WODM_SETVOLUME, 0, 0xfff0e000UL, 0) == 0 && wodMessage(0, WODM_GETVOLUME, 0, (DWORD)&level, 0) == 0 &&
              level == 0xfff0e000UL);
        NAMED("rows", wodMessage(0, WODM_SETVOLUME, a, set, 0) == 0 && wodMessage(0, WODM_GETVOLUME, a, (DWORD)&level, 0) == 0 && level == set);
        wodMessage(0, WODM_GETVOLUME, 0, (DWORD)&level, 0);
        /* By handle it no longer changes the device's, but for the old way. */
        NAMED("forms", level == (volume ? 0xfff0e000UL : set));
        NAMED("forms", out[0].Levels.Wave == (volume ? 0xfff0e000UL : 0xffffffffUL));
        heardBytes = 0;
        if (volume) elsewhere(0, 1, 1, 0xf800f000UL, 0);
        Sleep(60);
        writeWave(a, &h, sound, 4 * 441);
        NAMED("rows", returnedIn(&h, 2000));
        for (i = 0; i < 100; ++i) {
            long left = volume ? scaled(sound[2 * i], 0xf800f000UL, 0xfff0e000UL, set, FALSE) : (long)sound[2 * i] * 0xf800 / 65535;
            if (heardAt(0)[2 * i] - left > 1 || left - heardAt(0)[2 * i] > 1) break;
        }
        NAMED("gain", i == 100);
        wodMessage(0, WODM_CLOSE, a, 0, 0);
        finish();
    }
}

/* Mono on a stereo output of the mixer: each side has its own level. */
static void widened(void)
{
    DWORD a, r;
    WAVEHDR h;
    unsigned i;
    OUTCAPSW c;
    BOOL ok = TRUE;
    begin(1, 1);
    out[2].Channels = 1;
    elsewhere(0, 2, 1, 0xffff0000UL, 0);
    a = openWave(0, 32000, 1, 16, &r);
    NAMED("mono", r == 0 && pinOf(0)->Format.nChannels == 2 && pinOf(0)->Format.nSamplesPerSec == 32000);
    writeWave(a, &h, sound, 2 * 320);
    NAMED("mono", returnedIn(&h, 2000) && where(a) == 2 * 320 && heardBytes == 4 * 320);
    for (i = 0; i < 320; ++i) if (heardAt(0)[2 * i] || heardAt(0)[2 * i + 1] != sound[i]) ok = FALSE;
    NAMED("mono", ok);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    wodMessage(0, WODM_GETDEVCAPS, 0, (DWORD)&c, sizeof(c));
    NAMED("caps", c.dwSupport == (WAVECAPS_VOLUME | WAVECAPS_LRVOLUME | WAVECAPS_SAMPLEACCURATE));
    wodMessage(2, WODM_GETDEVCAPS, 0, (DWORD)&c, sizeof(c));
    NAMED("caps", c.dwSupport == (WAVECAPS_VOLUME | WAVECAPS_SAMPLEACCURATE));
    a = openWave(2, 32000, 1, 16, &r);
    NAMED("mono", r == 0 && pinOf(2)->Format.nChannels == 1);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    /* A stereo program there: the low word is both sides' level. */
    elsewhere(2, 2, 1, 0xffff0000UL, 0);
    a = openWave(2, 32000, 2, 16, &r);
    NAMED("mono", r == 0 && pinOf(2)->Format.nChannels == 2);
    heardBytes = 0;
    writeWave(a, &h, sound, 4 * 320);
    NAMED("mono", returnedIn(&h, 2000) && heardBytes == 4 * 320);
    for (i = 0; i < 640; ++i) if (heardAt(0)[i]) ok = FALSE;
    NAMED("mono", ok);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    finish();
}

/* The mixer refused, or a filter that is none of PortCls's: a pin of the
 * stream's own, and its own rule for the position. */
static void direct(void)
{
    DWORD a, b, r;
    WAVEHDR h[2];
    begin(1, 1);
    out[0].Refuse = TRUE;
    out[1].PortCls = FALSE;
    a = openWave(0, 11025, 2, 16, &r);
    NAMED("direct", r == 0 && !pinOf(0)->Client && !((STREAM *)a)->OnMixer && pinOf(0)->Format.nSamplesPerSec == 11025);
    b = openWave(1, 11025, 2, 16, &r);
    NAMED("direct", r == 0 && !pinOf(1)->Client && lastMark == 1);
    writeWave(a, &h[0], sound, 4 * 100);
    writeWave(b, &h[1], sound, 4 * 100);
    /* A short last request is padded on such a pin; not in the position. */
    NAMED("direct", returnedIn(&h[0], 2000) && returnedIn(&h[1], 2000) && where(a) == 400 && where(b) == 400);
    NAMED("direct", pinOf(0)->Played > 400);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    wodMessage(0, WODM_CLOSE, b, 0, 0);
    /* The pin's own format is 16-bit stereo wherever it has that. */
    a = openWave(0, 11025, 1, 8, &r);
    NAMED("direct", r == 0 && !((STREAM *)a)->OnMixer && pinOf(0)->Format.nChannels == 2 && pinOf(0)->Format.wBitsPerSample == 16);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    finish();
}

/* A client's position is the host's word: held through a pause in which its
 * requests still come back, unpadded at the end. */
static void held(void)
{
    DWORD a, r;
    WAVEHDR h;
    begin(1, 1);
    a = openWave(0, 44100, 2, 16, &r);
    writeWave(a, &h, sound, 4 * 1000);
    NAMED("held", returnedIn(&h, 2000) && pinOf(0)->Played == 4000);
    EnterCriticalSection(&lock);
    pinOf(0)->Played = 1200;           /* what the host holds */
    LeaveCriticalSection(&lock);
    NAMED("held", where(a) == 1200);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    finish();
}

/* A stream follows what other programs set, with no mixer handle open,
 * also while the host takes no WAIT. */
static DWORD follower;
static ULONG wanted;
static BOOL followed(void) { return ((STREAM *)follower)->Wave == wanted; }
static void follows(void)
{
    DWORD r;
    unsigned round;
    for (round = 0; round < 2; ++round) {
        begin(1, 1);
        refuseWaits = round == 1;
        follower = openWave(0, 44100, 2, 16, &r);
        NAMED("follows", r == 0 && out[0].Levels.Active == 1);
        elsewhere(0, 2, 1, wanted = 0x11112222UL, 0);
        NAMED("follows", eventually(followed));
        elsewhere(0, 2, 1, wanted = 0x33334444UL, 0);
        NAMED("follows", eventually(followed));
        elsewhere(1, 2, 1, 7, 0);
        elsewhere(0, 1, 2, 0, 1);
        elsewhere(0, 2, 1, wanted = 5, 0);
        NAMED("follows", eventually(followed) && ((STREAM *)follower)->Mute == 1);
        /* A wait refused goes on by reading; taken again, by waiting. */
        refuseWaits = FALSE;
        elsewhere(0, 2, 1, wanted = 6, 0);
        NAMED("follows", eventually(followed));
        Sleep(100);
        NAMED("follows", waitsTaken > 0);
        wodMessage(0, WODM_CLOSE, follower, 0, 0);
        NAMED("follows", !out[0].Levels.Active && out[0].Levels.Changes == 2);
        finish();
    }
}

/* ------------------------------------------------------- the mixer driver */
static unsigned expected;
static BOOL toldAll(void) { return tolds >= expected; }
static DWORD openMix(UINT id, DWORD instance, DWORD *result)
{
    MIXERDESC desc;
    DWORD user = 0;
    memset(&desc, 0, sizeof(desc));
    desc.dwCallback = 1;
    desc.dwInstance = instance;
    *result = mxdMessage(id, WKMX_OPEN, (DWORD)&user, (DWORD)&desc, 0);
    return user;
}
static DWORD value(DWORD user, UINT message, ULONG id, ULONG channels, ULONG *v)
{
    WKMX_DETAILS d;
    memset(&d, 0, sizeof(d));
    d.cbStruct = sizeof(d);
    d.dwControlID = id;
    d.cChannels = channels;
    d.cbDetails = 4;
    d.paDetails = v;
    return mxdMessage(0, message, user, (DWORD)&d, 0);
}
static DWORD closing[2];
static void closeBoth(void)
{
    mxdMessage(0, WKMX_CLOSE, closing[0], 0, 0);
    mxdMessage(0, WKMX_CLOSE, closing[1], 0, 0);
}

/* The first notifier closes its last handle in a callback, and there opens
 * another, whose notifier does the same before the first has ended. */
static DWORD second;
static HANDLE holdFirst;
static BOOL secondEnds(void) { return !notifier; }
static void closeSecond(void) { mxdMessage(0, WKMX_CLOSE, second, 0, 0); }
static void closeAndReopen(void)
{
    DWORD r;
    mxdMessage(0, WKMX_CLOSE, closing[0], 0, 0);
    second = openMix(0, 2, &r);
    inCallback = closeSecond;
    elsewhere(0, 2, 1, 88, 0);
    WaitForSingleObject(holdFirst, 5000);
}
static DWORD WINAPI freeDriver(LPVOID done)
{
    reapNotifiers();
    *(volatile LONG *)done = 1;
    return 0;
}

static BOOL wideIs(const WCHAR *w, const char *t) { while (*t && *w == (BYTE)*t) { ++w; ++t; } return *w == (BYTE)*t; }

static void mixerDriver(void)
{
    WKMX_CAPS c;
    OUTCAPSW wave;
    WKMX_LINE line;
    DWORD m, n, w, r;
    ULONG v[2];
    unsigned i;
    begin(1, 1);
    /* Names: unlike each other, and unlike one already numbered. */
    for (i = 0; i < 3; ++i) {
        static const char *const names[] = { "Speakers", "Speakers 2", "Speakers 3" };
        NAMED("names", mxdMessage(i, WKMX_GETDEVCAPS, 0, (DWORD)&c, sizeof(c)) == 0 && wideIs((WCHAR *)c.szPname, names[i]) &&
              c.wMid == 0xffff && c.wPid == 1 && c.cDestinations == 1);
        wodMessage(i, WODM_GETDEVCAPS, 0, (DWORD)&wave, sizeof(wave));
        NAMED("names", wideIs(wave.szPname, names[i]));
    }
    NAMED("mixer", mxdMessage(3, WKMX_GETDEVCAPS, 0, (DWORD)&c, sizeof(c)) == MMSYSERR_BADDEVICEID);
    m = openMix(0, 11, &r);
    NAMED("mixer", r == 0 && m);
    n = openMix(2, 22, &r);
    memset(&line, 0, sizeof(line));
    line.cbStruct = sizeof(line);
    line.dwSource = 0;
    NAMED("mixer", mxdMessage(0, WKMX_GETLINEINFO, m, (DWORD)&line, 1) == 0 && line.fdwLine == WKMX_LINEF_SOURCE && line.cChannels == 2);
    /* The levels another program set, with no wave open. */
    elsewhere(0, 2, 1, 0x20001000UL, 0);
    NAMED("mixer", value(m, WKMX_GETCONTROLDETAILS, 3, 2, v) == 0 && v[0] == 0x1000 && v[1] == 0x2000);
    expected = 1;
    NAMED("told", eventually(toldAll) && tolds == 1 && told[0].Message == WKMX_CONTROL_CHANGE && told[0].Param == 3 && told[0].Instance == 11);
    /* Its own change, told to its own handle too; the other output's not. */
    v[0] = 1;
    NAMED("mixer", value(m, WKMX_SETCONTROLDETAILS, 2, 1, v) == 0 && out[0].Levels.Mute == 1);
    expected = 2;
    NAMED("told", eventually(toldAll) && told[1].Param == 2 && told[1].Instance == 11);
    elsewhere(2, 1, 3, 9, 1);
    expected = 4;
    NAMED("told", eventually(toldAll) && told[2].Param == 1 && told[3].Param == 2 && told[2].Instance == 22);
    /* The wave line, open and closed; both, however quick. */
    w = openWave(0, 44100, 2, 16, &r);
    expected = 5;
    NAMED("told", eventually(toldAll) && told[4].Message == WKMX_LINE_CHANGE && told[4].Param == WKMX_SOURCE);
    line.cbStruct = sizeof(line);
    line.dwSource = line.dwDestination = 0;
    NAMED("mixer", mxdMessage(0, WKMX_GETLINEINFO, m, (DWORD)&line, 1) == 0 && (line.fdwLine & WKMX_LINEF_ACTIVE));
    wodMessage(0, WODM_CLOSE, w, 0, 0);
    expected = 6;
    NAMED("told", eventually(toldAll) && told[5].Message == WKMX_LINE_CHANGE);
    Sleep(30);
    NAMED("told", tolds == 6);
    NAMED("mixer", mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0 && notifier && mxdMessage(0, WKMX_CLOSE, n, 0, 0) == 0 && !notifier);
    /* The last handles closed from inside a callback, then DRV_FREE. */
    closing[0] = openMix(0, 1, &r);
    closing[1] = openMix(1, 2, &r);
    inCallback = closeBoth;
    expected = tolds + 1;
    elsewhere(0, 2, 1, 77, 0);
    NAMED("told", eventually(toldAll));
    Sleep(30);
    NAMED("closing", !mixHandles && !notifier && ending && tolds == expected);
    finish();
    begin(1, 1);
    {
        volatile LONG freed = 0;
        HANDLE t;
        holdFirst = CreateEvent(NULL, TRUE, FALSE, NULL);
        closing[0] = openMix(0, 1, &r);
        inCallback = closeAndReopen;
        elsewhere(0, 2, 1, 78, 0);
        Sleep(30);
        NAMED("chained", eventually(secondEnds));
        Sleep(60);
        t = CreateThread(NULL, 0, freeDriver, (LPVOID)&freed, 0, &w);
        /* The first still runs in this DLL: it is kept, and not waited for. */
        NAMED("chained", WaitForSingleObject(t, 1000) == WAIT_OBJECT_0 && freed && ending && !ending->Next);
        SetEvent(holdFirst);
        NAMED("chained", eventually(allEnded));
        CloseHandle(t);
        CloseHandle(holdFirst);
    }
    finish();
    /* A program that opens no mixer names it by its number. */
    begin(1, 1);
    v[0] = v[1] = 0;
    NAMED("number", mxdMessage(1, WKMX_GETLINEINFO, 0, (DWORD)&line, 1) == 0);
    elsewhere(0, 1, 1, 0x00050004UL, 0);
    NAMED("number", value(0, WKMX_GETCONTROLDETAILS, 1, 2, v) == 0 && v[0] == 4 && v[1] == 5);
    v[0] = 1;
    NAMED("number", value(0, WKMX_SETCONTROLDETAILS, 2, 1, v) == 0 && out[0].Levels.Mute == 1);
    NAMED("number", mxdMessage(3, WKMX_GETLINEINFO, 0, (DWORD)&line, 1) == MMSYSERR_BADDEVICEID &&
          mxdMessage(0, WKMX_CLOSE, 0, 0, 0) == MMSYSERR_INVALHANDLE);
    finish();
    /* A mono output has one value, in the low word; the high one is kept. */
    begin(1, 0);
    out[0].Channels = 1;
    m = openMix(0, 1, &r);
    elsewhere(0, 2, 1, 0x12340000UL, 0);
    v[0] = 5;
    NAMED("mixer", value(m, WKMX_SETCONTROLDETAILS, 3, 2, v) == WKMX_INVALPARAM && value(m, WKMX_SETCONTROLDETAILS, 3, 1, v) == 0 &&
          out[0].Levels.Wave == 0x12340005UL);
    /* An output the host does not answer for refuses, alone. */
    out[1].Broken = TRUE;
    openMix(1, 1, &r);
    NAMED("mixer", r == MMSYSERR_NOTENABLED);
    n = openMix(2, 1, &r);
    NAMED("mixer", r == 0 && mxdMessage(0, WKMX_CLOSE, n, 0, 0) == 0 && mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    finish();
    /* A name that the number itself would give twice. */
    begin(1, 1);
    out[0].Name = "Speakers 2";
    out[1].Name = "Speakers";
    mxdMessage(2, WKMX_GETDEVCAPS, 0, (DWORD)&c, sizeof(c));
    NAMED("names", wideIs((WCHAR *)c.szPname, "Speakers 3"));
    finish();
    /* No host: no mixer, and the volume of each process as before. */
    begin(1, 1);
    noHost = TRUE;
    NAMED("absent", mxdMessage(0, WKMX_GETNUMDEVS, 0, 0, 0) == 0 && !policy.VolumeControl && !outs[0].Mixed);
    NAMED("absent", wodMessage(0, WODM_SETVOLUME, 0, 0x1234, 0) == 0 && keptVolume(&outs[0])->Volume == 0x1234);
    finish();
}

/* With VolumeControl 0, a new enumeration that finds the outputs in other
 * places: each kind keeps its level, also under another interface number. */
static void again(void)
{
    DriverProc(0, NULL, DRV_FREE_, 0, 0);
    DriverProc(0, NULL, DRV_LOAD_, 0, 0);
}
static DWORD volumeOf(UINT id)
{
    DWORD level = 1;
    NAMED("kept", wodMessage(id, WODM_GETVOLUME, 0, (DWORD)&level, 0) == 0);
    return level;
}
static void keptVolumes(void)
{
    DWORD a, r;
    begin(0, 0);
    out[1].Name = "Phones";
    out[2].Name = "Line";
    NAMED("kept", volumeOf(0) == 0xffffffffUL && volumeOf(1) == 0xffffffffUL);
    wodMessage(0, WODM_SETVOLUME, 0, 0x90009000UL, 0);
    wodMessage(1, WODM_SETVOLUME, 0, 0, 0);
    /* Interface 5 goes: 6 and 7 move up a place, each with its level. */
    out[0].Absent = TRUE;
    again();
    NAMED("kept", wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0) == 2 && volumeOf(0) == 0 && volumeOf(1) == 0xffffffffUL);
    a = openWave(0, 22050, 2, 16, &r);
    NAMED("kept", r == 0 && ((STREAM *)a)->Volume == 0);
    wodMessage(0, WODM_CLOSE, a, 0, 0);
    out[0].Absent = FALSE;
    again();
    NAMED("kept", volumeOf(0) == 0x90009000UL && volumeOf(1) == 0 && volumeOf(2) == 0xffffffffUL);
    finish();
    /* Two of a kind, at 5 and 6: one level. Both go, and one is there again
     * at 7, after more others than any table would hold. */
    begin(0, 0);
    out[1].Name = "Speakers";
    out[2].Absent = TRUE;
    NAMED("kept", wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0) == 2);
    wodMessage(0, WODM_SETVOLUME, 0, 0x2000f000UL, 0);
    NAMED("kept", volumeOf(1) == 0x2000f000UL);
    out[1].Absent = TRUE;
    for (r = 0; r < 100; ++r) {
        char name[20];
        sprintf(name, "Other %u", (unsigned)r);
        out[0].Name = name;
        again();
        NAMED("kept", volumeOf(0) == 0xffffffffUL);
    }
    out[0].Absent = TRUE;
    out[2].Absent = FALSE;
    again();
    NAMED("kept", volumeOf(0) == 0x2000f000UL);
    finish();
    /* Names that differ after more than any caps hold. */
    begin(0, 0);
    out[0].Name = "A sound device whose name in its INF is much longer than sixty-four letters, front";
    out[1].Name = "A sound device whose name in its INF is much longer than sixty-four letters, rear";
    wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0);
    wodMessage(0, WODM_SETVOLUME, 0, 0x01000100UL, 0);
    NAMED("kept", volumeOf(1) == 0xffffffffUL && volumeOf(0) == 0x01000100UL);
    finish();
    /* No memory for a level: no stream, and nothing set for another. */
    begin(0, 0);
    out[1].Name = "Phones";
    wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0);
    noMemory = 1;
    NAMED("memory", wodMessage(0, WODM_SETVOLUME, 0, 0xffffffffUL, 0) == MMSYSERR_NOMEM);
    wodMessage(0, WODM_SETVOLUME, 0, 0x01000100UL, 0);
    noMemory = 1;
    a = openWave(1, 22050, 2, 16, &r);
    NAMED("memory", r == MMSYSERR_NOMEM && !a && !noMemory);
    if (a) wodMessage(1, WODM_CLOSE, a, 0, 0);
    a = openWave(1, 22050, 2, 16, &r);
    NAMED("memory", r == 0 && ((STREAM *)a)->Volume == 0xffffffffUL && volumeOf(0) == 0x01000100UL);
    wodMessage(1, WODM_CLOSE, a, 0, 0);
    finish();
}

/* A stream closed while changes end its WAIT. */
static volatile LONG stopChanges;
static DWORD WINAPI changer(LPVOID unused)
{
    ULONG i = 0;
    (void)unused;
    while (!stopChanges) { elsewhere(0, 2, 1, ++i, 0); if (!(i % 16)) Sleep(1); }
    return 0;
}
static void races(void)
{
    HANDLE t;
    DWORD id, r;
    unsigned i;
    begin(1, 1);
    stopChanges = 0;
    t = CreateThread(NULL, 0, changer, NULL, 0, &id);
    for (i = 0; i < 40; ++i) {
        DWORD a = openWave(0, 44100, 2, 16, &r), m = openMix(0, 1, &r);
        Sleep(i % 4);
        NAMED("races", wodMessage(0, WODM_CLOSE, a, 0, 0) == 0 && mxdMessage(0, WKMX_CLOSE, m, 0, 0) == 0);
    }
    stopChanges = 1;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    finish();
}

/* A close that cannot wait for the worker, which is in a callback, or is
 * the one that closes: the worker frees the stream when it ends. */
static DWORD closer;
static void slowDone(void) { Sleep(4 * CLOSE_WAIT_MS); }
static void closeInDone(void) { NAMED("left", wodMessage(0, WODM_CLOSE, closer, 0, 0) == 0); }
static BOOL allClosed(void) { return !pinOf(0); }
static void leftToWorker(void)
{
    WAVEHDR h;
    DWORD r, start;
    int i;
    for (i = 0; i < 2; ++i) {
        begin(1, 1);
        closed = 0;
        closer = openWave(0, 44100, 2, 16, &r);
        onDone = i ? closeInDone : slowDone;
        writeWave(closer, &h, sound, 4 * 441);
        NAMED("left", returnedIn(&h, 2000));
        if (!i) {
            start = GetTickCount();
            NAMED("left", wodMessage(0, WODM_CLOSE, closer, 0, 0) == 0 && GetTickCount() - start < 3 * CLOSE_WAIT_MS && closed == 1);
            NAMED("left", pinOf(0) != NULL);   /* the worker still has it */
        }
        NAMED("left", eventually(allClosed) && closed == 1);
        Sleep(20);
        finish();
    }
}

static BOOL WINAPI fakeProcess(LPCSTR app, LPSTR command, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inherit,
    DWORD flags, LPVOID environment, LPCSTR folder, LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    size_t n = strlen(app);
    char system[MAX_PATH];
    (void)pa; (void)ta; (void)inherit; (void)environment;
    GetSystemDirectoryA(system, sizeof(system));
    NAMED("host", folder && !strcmp(folder, system) && !strncmp(app, system, strlen(system)));
    NAMED("host", n > 8 && !strcmp(app + n - 8, "\\net.exe") && !strcmp(command, "net start WDMHOST"));
    NAMED("host", (flags & CREATE_NEW_CONSOLE) && (si->dwFlags & STARTF_USESHOWWINDOW) && si->wShowWindow == SW_HIDE);
    ++starts;
    stopped = FALSE;
    pi->hProcess = CreateEventA(NULL, TRUE, TRUE, NULL);
    pi->hThread = CreateEventA(NULL, TRUE, TRUE, NULL);
    return TRUE;
}

/* A host that is not running is started by a program of its own, with no
 * thread of the caller's process, and is running when the devices are
 * counted: a caller within the loader's lock gets them. */
static void hostStart(void)
{
    LONG before;
    DWORD present, found;
    begin(1, 1);
    starts = 0;
    present = wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0);
    NAMED("host", present && !starts);
    DriverProc(0, NULL, DRV_FREE_, 0, 0);
    nOut = -1;
    stopped = TRUE;
    before = threads;
    found = wodMessage(0, WODM_GETNUMDEVS, 0, 0, 0);
    NAMED("host", starts == 1 && !stopped && found == present && threads == before);
    finish();
}

static BOOL unlocked(void)
{
    HANDLE me = (HANDLE)(UINT_PTR)GetCurrentThreadId();
    return enumLock.OwningThread != me && mixLock.OwningThread != me;
}
static BOOL allGiven(void) { return taken == given; }
/* A reference for every thread, and none kept: also when no thread can be made. */
static void references(void)
{
    DWORD r = 0;
    LONG before;
    DWORD wave;
    NAMED("references", taken && threads && eventually(allGiven));
    begin(1, 1);
    before = taken;
    noThread = 1;
    NAMED("references", !openMix(0, 1, &r) && r == MMSYSERR_NOMEM && !noThread);
    NAMED("references", taken > before && taken == given);
    noThread = 1;
    wave = openWave(0, 44100, 2, 16, &r);
    NAMED("references", !wave && r == MMSYSERR_NOMEM && !noThread && taken == given && !pinOf(0));
    another = TRUE;
    wave = openWave(0, 44100, 2, 16, &r);
    NAMED("references", wave && !r);
    another = FALSE;
    if (wave) NAMED("references", wodMessage(0, WODM_CLOSE, wave, 0, 0) == 0 && eventually(allGiven));
    finish();
}

int main(void)
{
    unsigned i;
    InitializeCriticalSection(&lock);
    LibMain(GetModuleHandle(NULL), DLL_PROCESS_ATTACH, NULL);
    driverCallback = (DRIVERCALLBACK)tell;
    ntCreateFile = pinFile;
    for (i = 0; i < 2 * 9600; ++i) sound[i] = (short)((int)(i * 977 % 60000) - 30000);
    rows();
    widened();
    direct();
    held();
    follows();
    mixerDriver();
    keptVolumes();
    races();
    leftToWorker();
    references();
    hostStart();
    printf("wavemix_nt_test: %s, %u checks, %u failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#endif
