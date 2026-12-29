/* Host tests for the NT MIDI path of design record 0049.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

static unsigned checks, failures;
#define CHECK(x) do { \
    ++checks; \
    if (!(x)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #x); } \
} while (0)
/* A check qa/wavepcm_alter.py names: "FAIL <name> (line N)", flushed, as a
 * later crash must not lose it. */
#define NAMED(name, x) do { \
    ++checks; \
    if (!(x)) { ++failures; printf("FAIL %s (line %d)\n", name, __LINE__); fflush(stdout); } \
} while (0)

static void word(unsigned char *p, unsigned long v)
{
    unsigned i;
    for (i = 0; i < 4; ++i) p[i] = (unsigned char)(v >> (8 * i));
}

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <winioctl.h>

/* Real host threads and events with an in-process registry and KS transport. */
static HANDLE WINAPI fakeFile(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static BOOL WINAPI fakeClose(HANDLE);
static BOOL WINAPI fakeIo(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static BOOL WINAPI fakeResult(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
static DWORD WINAPI fakeWaitOne(HANDLE, DWORD);
static DWORD WINAPI fakeWaitMany(DWORD, const HANDLE *, BOOL, DWORD);
static FARPROC WINAPI fakeProc(HMODULE, LPCSTR);
static LONG WINAPI fakeOpen(HKEY, LPCSTR, PHKEY);
static LONG WINAPI fakeEnum(HKEY, DWORD, LPSTR, DWORD);
static LONG WINAPI fakeCloseKey(HKEY);
static LONG WINAPI fakeQuery(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
static LONG WINAPI fakeQueryWide(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);

#define CreateFileA fakeFile
#define CloseHandle fakeClose
#define DeviceIoControl fakeIo
#define GetOverlappedResult fakeResult
#define WaitForSingleObject fakeWaitOne
#define WaitForMultipleObjects fakeWaitMany
#define GetProcAddress fakeProc
#define RegOpenKeyA fakeOpen
#define RegEnumKeyA fakeEnum
#define RegCloseKey fakeCloseKey
#define RegQueryValueExA fakeQuery
#define RegQueryValueExW fakeQueryWide
/* The embedded driver uses dynamic Win32 API casts and the wave ABI's
 * explicit x86 pointer casts. */
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
#if defined(__GNUC__) && defined(_WIN64)
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#endif
#include "../mmdrv/wdmwave.c"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#undef CreateFileA
#undef CloseHandle
#undef DeviceIoControl
#undef GetOverlappedResult
#undef WaitForSingleObject
#undef WaitForMultipleObjects
#undef GetProcAddress
#undef RegOpenKeyA
#undef RegEnumKeyA
#undef RegCloseKey
#undef RegQueryValueExA
#undef RegQueryValueExW

enum { LIST_KEY = 1, FIRST_KEY, PARAM_KEY = 10, ENTRIES = 5 };
typedef struct {
    const WCHAR *target, *reference, *infName, *name;
    DWORD enabled, flow;
    const char *category;              /* NULL: KSCATEGORY_AUDIO */
} FakeInterface;
static FakeInterface interfaces[ENTRIES] = {
    {L"\\Device\\A", L"OddReference", L"INF A", L"Port A", 1, 1, NULL},
    {L"\\Device\\A", L"OddReference", NULL, NULL, 1, 1, NULL},
    {L"\\Device\\B", L"InputReference", NULL, NULL, 1, 2, NULL},
    {L"\\Device\\C", L"OutputReference", L"ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890", NULL, 1, 1, NULL},
    {L"\\Device\\D", L"Disabled", NULL, NULL, 0, 1, NULL}
};

typedef struct {
    HANDLE filter[ENTRIES], pin, submitted, callbacks;
    OVERLAPPED *pending;
    KSSTREAM_HEADER *readHeader;
    CRITICAL_SECTION lock;
    DWORD issuer, state, failState, starts, reads, writes, cancels, packetBytes[16];
    BYTE sent[2048];
    unsigned sentBytes, callbackCount;
    LONG pinStatus, pinIoStatus;
    unsigned holdAtWrite;
    BOOL stallDrain, refuseWrites, ran;
    BOOL holdWrites, removed, wrongIssuer, badFormat, stallStop, blockStop, blockingResult;
    HANDLE releaseStop, waitingRead;
    unsigned cancelAttempts;
    BYTE readyRead[32];
    DWORD readyBytes;
    struct {
        DWORD msg, time, flags;
        DWORD_PTR data, callback, instance;
        HANDLE handle;
    } call[32];
} FakeHost;
static FakeHost host;

static LONG WINAPI fakeOpen(HKEY key, LPCSTR name, PHKEY out)
{
    if (key == HKEY_LOCAL_MACHINE) {
        if (!strcmp(name, HOST_KEY)) { *out = (HKEY)(UINT_PTR)LIST_KEY; return ERROR_SUCCESS; }
        if (!strncmp(name, HOST_KEY "\\", sizeof(HOST_KEY)) && name[sizeof(HOST_KEY)] >= '0' &&
            name[sizeof(HOST_KEY)] < '0' + ENTRIES) {
            *out = (HKEY)(UINT_PTR)(FIRST_KEY + name[sizeof(HOST_KEY)] - '0');
            return ERROR_SUCCESS;
        }
    }
    if ((UINT_PTR)key == LIST_KEY && name[0] >= '0' && name[0] < '0' + ENTRIES && !name[1]) {
        *out = (HKEY)(UINT_PTR)(FIRST_KEY + name[0] - '0');
        return ERROR_SUCCESS;
    }
    if ((UINT_PTR)key >= FIRST_KEY && (UINT_PTR)key < FIRST_KEY + ENTRIES && !strcmp(name, "Device Parameters")) {
        *out = (HKEY)((UINT_PTR)key - FIRST_KEY + PARAM_KEY);
        return ERROR_SUCCESS;
    }
    return ERROR_FILE_NOT_FOUND;
}

static LONG WINAPI fakeEnum(HKEY key, DWORD index, LPSTR name, DWORD size)
{
    if ((UINT_PTR)key != LIST_KEY || index >= ENTRIES) return ERROR_NO_MORE_ITEMS;
    if (size < 2) return ERROR_MORE_DATA;
    name[0] = (char)('0' + index);
    name[1] = 0;
    return ERROR_SUCCESS;
}

static LONG WINAPI fakeCloseKey(HKEY key)
{
    (void)key;
    return ERROR_SUCCESS;
}

static LONG queryValue(const void *source, DWORD len, DWORD kind, LPDWORD type, LPBYTE out, LPDWORD bytes)
{
    *type = kind;
    if (out && *bytes < len) { *bytes = len; return ERROR_MORE_DATA; }
    if (out) memcpy(out, source, len);
    *bytes = len;
    return ERROR_SUCCESS;
}

static LONG WINAPI fakeQuery(HKEY key, LPCSTR name, LPDWORD reserved, LPDWORD type, LPBYTE out, LPDWORD bytes)
{
    unsigned k = (unsigned)(UINT_PTR)key - FIRST_KEY;
    char path[] = "\\\\.\\WDMIF0";
    (void)reserved;
    if (k >= ENTRIES) return ERROR_FILE_NOT_FOUND;
    path[sizeof(path) - 2] += (char)k;
    if (!strcmp(name, "Enabled")) return queryValue(&interfaces[k].enabled, 4, REG_DWORD, type, out, bytes);
    if (!strcmp(name, "Path")) return queryValue(path, sizeof(path), REG_SZ, type, out, bytes);
    if (!strcmp(name, "Category")) {
        const char *category = interfaces[k].category ? interfaces[k].category
                                                      : "{6994AD04-93EF-11D0-A3CC-00A0C9223196}";
        return queryValue(category, (DWORD)strlen(category) + 1, REG_SZ, type, out, bytes);
    }
    return ERROR_FILE_NOT_FOUND;
}

static LONG WINAPI fakeQueryWide(HKEY key, LPCWSTR name, LPDWORD reserved, LPDWORD type, LPBYTE out, LPDWORD bytes)
{
    unsigned k = (unsigned)(UINT_PTR)key;
    const WCHAR *value = NULL;
    (void)reserved;
    if (k >= PARAM_KEY && k < PARAM_KEY + ENTRIES && !lstrcmpW(name, L"FriendlyName"))
        value = interfaces[k - PARAM_KEY].name;
    if (k >= FIRST_KEY && k < FIRST_KEY + ENTRIES) {
        const FakeInterface *entry = &interfaces[k - FIRST_KEY];
        if (!lstrcmpW(name, L"FriendlyName")) value = entry->infName;
        if (!lstrcmpW(name, L"Reference")) value = entry->reference;
        if (!lstrcmpW(name, L"Target")) value = entry->target;
    }
    return value ? queryValue(value, (lstrlenW(value) + 1) * sizeof(WCHAR), REG_SZ, type, out, bytes)
                 : ERROR_FILE_NOT_FOUND;
}

static unsigned filterOpens;
static DWORD filterError;

static HANDLE WINAPI fakeFile(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES attrs,
                              DWORD create, DWORD flags, HANDLE model)
{
    unsigned i;
    if (!strncmp(path, "\\\\.\\WDMIF", 9)) {
        ++filterOpens;
        if (filterError) {
            SetLastError(filterError);
            return INVALID_HANDLE_VALUE;
        }
    }
    (void)access; (void)share; (void)attrs; (void)create; (void)flags; (void)model;
    if (!strcmp(path, "\\\\.\\WDMHOST")) {
        ++host.starts;
        return CreateEvent(NULL, FALSE, FALSE, NULL);
    }
    if (strlen(path) == 10 && !strncmp(path, "\\\\.\\WDMIF", 9) &&
        (i = (unsigned)(path[9] - '0')) < ENTRIES && interfaces[i].enabled) {
        host.filter[i] = CreateEvent(NULL, FALSE, FALSE, NULL);
        return host.filter[i];
    }
    SetLastError(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
}

static BOOL WINAPI fakeClose(HANDLE handle)
{
    unsigned i;
    for (i = 0; i < ENTRIES; ++i)
        if (host.filter[i] == handle) host.filter[i] = NULL;
    if (host.pin == handle) host.pin = NULL;
    return CloseHandle(handle);
}

static LONG WINAPI fakePin(PHANDLE pin, ACCESS_MASK access, OBJATTR *object, IOSB *io,
                           PLARGE_INTEGER alloc, ULONG attrs, ULONG share, ULONG disp, ULONG opts,
                           PVOID ea, ULONG bytes)
{
    KSDATAFORMAT format;
    const BYTE *p = (const BYTE *)object->ObjectName->Buffer;
    (void)access; (void)alloc; (void)attrs; (void)share; (void)disp; (void)opts; (void)ea; (void)bytes;
    memcpy(&format, p + sizeof(pinName) - sizeof(WCHAR) + sizeof(KSPIN_CONNECT), sizeof(format));
    if (format.FormatSize != sizeof(format) || format.SampleSize ||
        memcmp(&format.MajorFormat, &midiSignature, sizeof(midiSignature))) host.badFormat = TRUE;
    io->Status = host.pinIoStatus;
    if (host.pinStatus || host.pinIoStatus) return host.pinStatus;
    *pin = host.pin = CreateEvent(NULL, FALSE, FALSE, NULL);
    return 0;
}

static void fakeComplete(DWORD result)
{
    OVERLAPPED *io = host.pending;
    host.pending = NULL;
    host.readHeader = NULL;
    io->Internal = result;
    SetEvent(io->hEvent);
}

/* Wake can win even when the read is already complete. */
static DWORD WINAPI fakeWaitMany(DWORD count, const HANDLE *events, BOOL all, DWORD timeout)
{
    DWORD result;
    if (count == 2) {
        EnterCriticalSection(&host.lock);
        if (host.readHeader) SetEvent(host.waitingRead);
        LeaveCriticalSection(&host.lock);
    }
    result = WaitForMultipleObjects(count, events, all, timeout);
    if (count == 2) {
        EnterCriticalSection(&host.lock);
        ResetEvent(host.waitingRead);
        if (result == WAIT_OBJECT_0 && host.readHeader && host.readyBytes) {
            memcpy(host.readHeader->Data, host.readyRead, host.readyBytes);
            host.readHeader->DataUsed = host.readyBytes;
            host.readyBytes = 0;
            fakeComplete(ERROR_SUCCESS);
        }
        LeaveCriticalSection(&host.lock);
    }
    return result;
}

static DWORD WINAPI fakeWaitOne(HANDLE event, DWORD timeout)
{
    if (timeout == MIDI_DRAIN_MS && host.stallStop) timeout = 30;
    if (timeout == MIDI_COMMAND_MS && host.blockStop) timeout = 100;
    if (timeout == 5000 && host.stallDrain) timeout = 30;
    return WaitForSingleObject(event, timeout);
}

static BOOL WINAPI fakeCancel(HANDLE pin)
{
    (void)pin;
    ++host.cancelAttempts;
    return FALSE;
}

static FARPROC WINAPI fakeProc(HMODULE module, LPCSTR name)
{
    if (!strcmp(name, "CancelIo")) {
        union { BOOL (WINAPI *cancel)(HANDLE); FARPROC proc; } entry;
        entry.cancel = fakeCancel;
        return entry.proc;
    }
    if (!strcmp(name, "NtCancelIoFile")) return NULL;
    return GetProcAddress(module, name);
}

static BOOL WINAPI fakeIo(HANDLE h, DWORD code, LPVOID in, DWORD inSize, LPVOID out,
                          DWORD outSize, LPDWORD used, LPOVERLAPPED io)
{
    unsigned i;
    (void)inSize;
    if (code == IOCTL_KS_PROPERTY) {
        KSPROPERTY *p = in;
        if (h == host.pin) {
            if (*(DWORD *)out == KSSTATE_STOP && host.blockStop)
                WaitForSingleObject(host.releaseStop, INFINITE);
            EnterCriticalSection(&host.lock);
            if (host.failState && *(DWORD *)out == host.failState) {
                LeaveCriticalSection(&host.lock);
                SetLastError(ERROR_GEN_FAILURE);
                return FALSE;
            }
            host.state = *(DWORD *)out;
            if (host.state == KSSTATE_RUN) host.ran = TRUE;
            if (host.state == KSSTATE_STOP && host.pending && !host.stallStop) {
                ++host.cancels;
                if (host.issuer != GetCurrentThreadId()) host.wrongIssuer = TRUE;
                fakeComplete(ERROR_OPERATION_ABORTED);
            }
            LeaveCriticalSection(&host.lock);
            return TRUE;
        }
        for (i = 0; i < ENTRIES && host.filter[i] != h; ++i) {}
        if (i == ENTRIES) return FALSE;
        switch (p->Id) {
        case 1: *(DWORD *)out = 2; break;
        case 2: *(DWORD *)out = interfaces[i].flow; break;
        case 7: *(DWORD *)out = ((KSP_PIN *)in)->PinId ? 4 : 1; break;
        case 3:
            if (outSize < 640) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
            memset(out, 0, 640);
            word(out, 640);
            word((BYTE *)out + 4, 2);
            word((BYTE *)out + 8, 561);
            word((BYTE *)out + 576, 64);
            memcpy((BYTE *)out + 592, &midiSignature, sizeof(midiSignature));
            *used = 640;
            return TRUE;
        default: return FALSE;
        }
        *used = 4;
        return TRUE;
    }
    EnterCriticalSection(&host.lock);
    if (host.removed) {
        LeaveCriticalSection(&host.lock);
        SetLastError(ERROR_DEVICE_NOT_CONNECTED);
        return FALSE;
    }
    if (code == IOCTL_KS_WRITE_STREAM && host.refuseWrites) {
        LeaveCriticalSection(&host.lock);
        SetLastError(ERROR_NO_SYSTEM_RESOURCES);
        return FALSE;
    }
    if (code == IOCTL_KS_WRITE_STREAM) {
        KSSTREAM_HEADER *header = out;
        BYTE *p = header->Data;
        DWORD count = midiWord(p + 4);
        if (header->OptionsFlags || midiWord(p) || header->FrameExtent != header->DataUsed ||
            count > sizeof(host.sent) - host.sentBytes || !midiEventSize(p, header->DataUsed)) host.badFormat = TRUE;
        else {
            memcpy(host.sent + host.sentBytes, p + MIDI_EVENT_HEADER, count);
            host.sentBytes += count;
        }
        if (host.writes < 16) host.packetBytes[host.writes] = count;
        ++host.writes;
        if (!host.holdWrites && host.writes != host.holdAtWrite) {
            LeaveCriticalSection(&host.lock);
            return TRUE;
        }
    } else {
        ++host.reads;
        host.readHeader = out;
    }
    host.pending = io;
    host.issuer = GetCurrentThreadId();
    io->Internal = ERROR_IO_PENDING;
    SetEvent(host.submitted);
    LeaveCriticalSection(&host.lock);
    SetLastError(ERROR_IO_PENDING);
    return FALSE;
}

static BOOL WINAPI fakeResult(HANDLE h, LPOVERLAPPED io, LPDWORD bytes, BOOL wait)
{
    (void)h;
    if (wait) host.blockingResult = TRUE;
    *bytes = sizeof(KSSTREAM_HEADER);
    if (io->Internal) SetLastError((DWORD)io->Internal);
    return !io->Internal;
}

static BOOL WINAPI fakeCallback(DWORD_PTR f, DWORD flags, HANDLE handle, DWORD msg,
                                DWORD_PTR instance, DWORD_PTR data, DWORD_PTR time)
{
    unsigned i;
    EnterCriticalSection(&host.lock);
    i = host.callbackCount++;
    if (i < sizeof(host.call) / sizeof(host.call[0])) {
        host.call[i].callback = f;
        host.call[i].flags = flags;
        host.call[i].handle = handle;
        host.call[i].instance = instance;
        host.call[i].msg = msg;
        host.call[i].data = data;
        host.call[i].time = (DWORD)time;
    }
    SetEvent(host.callbacks);
    LeaveCriticalSection(&host.lock);
    return TRUE;
}

static BOOL waitForCallbacks(unsigned count)
{
    for (;;) {
        unsigned n;
        EnterCriticalSection(&host.lock);
        n = host.callbackCount;
        LeaveCriticalSection(&host.lock);
        if (n >= count) return TRUE;
        if (WaitForSingleObject(host.callbacks, 3000) != WAIT_OBJECT_0) return FALSE;
    }
}

static DWORD testRecord(BYTE *p, DWORD delta, const BYTE *data, DWORD count)
{
    DWORD padded = (count + 3) & ~3UL;
    word(p, delta);
    word(p + 4, count);
    memset(p + 8, 0, padded);
    memcpy(p + 8, data, count);
    return padded + 8;
}

static void feed(const BYTE *data, unsigned count)
{
    CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
    EnterCriticalSection(&host.lock);
    CHECK(host.readHeader && host.pending);
    if (host.readHeader && host.pending) {
        KSSTREAM_HEADER *header = host.readHeader;
        memcpy(header->Data, data, count);
        header->DataUsed = count;
        fakeComplete(ERROR_SUCCESS);
    }
    LeaveCriticalSection(&host.lock);
}

static void initHeader(MIDIHDR *h, void *data, DWORD len)
{
    memset(h, 0, sizeof(*h));
    h->lpData = data;
    h->dwBufferLength = len;
    h->dwFlags = MHDR_PREPARED | MHDR_DONE;
}

/* Windows 2000 DDK mmddk.h defines GETPOS, PAUSE and RESTART as 17, 18 and 19. */
enum {
    TEST_MODM_PREPARE = 5, TEST_MODM_UNPREPARE = 6, TEST_MODM_GETPOS = 17,
    TEST_MIDM_PREPARE = 57, TEST_MIDM_UNPREPARE = 58
};

static void checkRouting(const MIDI_OPEN *client, DWORD flags)
{
    unsigned i;
    for (i = 0; i < host.callbackCount; ++i) {
        CHECK(host.call[i].callback == client->Callback && host.call[i].flags == HIWORD(flags) &&
              host.call[i].handle == client->Handle && host.call[i].instance == client->Instance);
    }
}

static void outputTests(void)
{
    const MIDI_OPEN client = {(HANDLE)(UINT_PTR)0x1234, 0x2345, 0x3456};
    const DWORD flags = CALLBACK_FUNCTION | 1;
    DWORD_PTR slot = 0;
    MIDIHDR a, b, c;
    MMTIME position;
    BYTE longMessage[700], pending[3] = {0xf0, 1, 0xf7};
    unsigned cutoff, n, i;

    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&client, flags) == MMSYSERR_NOERROR);
    if (!slot) return;
    CHECK(!host.badFormat && host.state == KSSTATE_RUN && host.call[0].msg == MOM_OPEN);
    memset(longMessage, 1, sizeof(longMessage));
    longMessage[0] = 0xf0;
    longMessage[sizeof(longMessage) - 1] = 0xf7;
    initHeader(&a, longMessage, sizeof(longMessage));
    CHECK(modMessage(1, MODM_DATA, slot, 0xff0042c2, 0) == MMSYSERR_NOERROR);
    CHECK(modMessage(1, MODM_LONGDATA, slot, (DWORD_PTR)&a, sizeof(a)) == MMSYSERR_NOERROR);
    CHECK(waitForCallbacks(2));
    CHECK(host.call[1].msg == MOM_DONE && host.call[1].data == (DWORD_PTR)&a);
    CHECK((a.dwFlags & (MHDR_INQUEUE | MHDR_DONE)) == MHDR_DONE);
    CHECK(host.writes == 3 && host.packetBytes[0] == 2 && host.packetBytes[1] == 504 && host.packetBytes[2] == 196);
    CHECK(host.sentBytes == sizeof(longMessage) + 2 && host.sent[0] == 0xc2 && host.sent[1] == 0x42);
    CHECK(!memcmp(host.sent + 2, longMessage, sizeof(longMessage)));

    EnterCriticalSection(&host.lock);
    host.holdWrites = TRUE;
    LeaveCriticalSection(&host.lock);
    CHECK(modMessage(1, MODM_DATA, slot, 0x007f4193, 0) == MMSYSERR_NOERROR);
    CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
    initHeader(&b, pending, sizeof(pending));
    initHeader(&c, pending, sizeof(pending));
    CHECK(modMessage(1, MODM_LONGDATA, slot, (DWORD_PTR)&b, sizeof(b)) == MMSYSERR_NOERROR);
    CHECK(modMessage(1, MODM_LONGDATA, slot, (DWORD_PTR)&c, sizeof(c)) == MMSYSERR_NOERROR);
    CHECK(modMessage(1, MODM_CLOSE, slot, 0, 0) == MIDIERR_STILLPLAYING);
    memset(&position, 0xab, sizeof(position));
    for (i = TEST_MODM_GETPOS; i <= 21; ++i) {
        CHECK(modMessage(1, i, slot, (DWORD_PTR)&position, sizeof(position)) == MMSYSERR_NOTSUPPORTED);
        CHECK(host.state == KSSTATE_RUN && (b.dwFlags & MHDR_INQUEUE) && host.pending);
    }
    CHECK(modMessage(1, 14, slot, 0, 0) == MMSYSERR_NOTSUPPORTED);
    CHECK(modMessage(1, TEST_MODM_PREPARE, slot, (DWORD_PTR)&b, sizeof(b)) == MMSYSERR_NOTSUPPORTED);
    CHECK(modMessage(1, TEST_MODM_UNPREPARE, slot, (DWORD_PTR)&b, sizeof(b)) == MMSYSERR_NOTSUPPORTED);
    CHECK((b.dwFlags & (MHDR_PREPARED | MHDR_INQUEUE | MHDR_DONE)) == (MHDR_PREPARED | MHDR_INQUEUE));
    for (i = 0; i < sizeof(position); ++i) CHECK(((BYTE *)&position)[i] == 0xab);
    EnterCriticalSection(&host.lock);
    host.holdWrites = FALSE;
    cutoff = host.sentBytes;
    LeaveCriticalSection(&host.lock);
    CHECK(modMessage(1, MODM_RESET, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.cancels == 1 && !host.wrongIssuer && host.state == KSSTATE_RUN);
    CHECK(host.callbackCount == 4 && host.call[2].msg == MOM_DONE && host.call[2].data == (DWORD_PTR)&b &&
          host.call[3].msg == MOM_DONE && host.call[3].data == (DWORD_PTR)&c);
    CHECK(host.sentBytes == cutoff + 51);
    n = cutoff;
    for (i = 0; i < 16; ++i) {
        if (i == 3) {
            CHECK(host.sent[n] == 0x83 && host.sent[n + 1] == 0x41 && !host.sent[n + 2]);
            n += 3;
        }
        CHECK(host.sent[n] == (0xb0 | i) && host.sent[n + 1] == 0x40 && !host.sent[n + 2]);
        n += 3;
    }

    EnterCriticalSection(&host.lock);
    host.holdWrites = TRUE;
    LeaveCriticalSection(&host.lock);
    CHECK(modMessage(1, MODM_LONGDATA, slot, (DWORD_PTR)&b, sizeof(b)) == MMSYSERR_NOERROR);
    CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
    CHECK(modMessage(1, MODM_LONGDATA, slot, (DWORD_PTR)&c, sizeof(c)) == MMSYSERR_NOERROR);
    EnterCriticalSection(&host.lock);
    host.removed = TRUE;
    if (host.pending) fakeComplete(0xc00002b6UL); /* STATUS_DEVICE_REMOVED */
    LeaveCriticalSection(&host.lock);
    CHECK(waitForCallbacks(6));
    CHECK(host.call[4].msg == MOM_DONE && host.call[4].data == (DWORD_PTR)&b &&
          host.call[5].msg == MOM_DONE && host.call[5].data == (DWORD_PTR)&c);
    CHECK(modMessage(1, MODM_DATA, slot, 0xf8, 0) == MMSYSERR_NOTENABLED);
    CHECK(modMessage(1, MODM_RESET, slot, 0, 0) == MMSYSERR_NOTENABLED);
    CHECK(modMessage(1, MODM_CLOSE, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.callbackCount == 7 && host.call[6].msg == MOM_CLOSE && !host.pin);
    checkRouting(&client, flags);
    host.removed = host.holdWrites = FALSE;
    host.callbackCount = 0;

    slot = 0;
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&client, flags) == MMSYSERR_NOERROR);
    if (!slot) return;
    host.holdAtWrite = host.writes + 2;
    cutoff = host.sentBytes;
    CHECK(modMessage(1, MODM_LONGDATA, slot, (DWORD_PTR)&a, sizeof(a)) == MMSYSERR_NOERROR);
    CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
    CHECK(((MIDI_STREAM *)slot)->Head->Offset == 504 && (a.dwFlags & MHDR_INQUEUE));
    CHECK(modMessage(1, MODM_RESET, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.callbackCount == 2 && host.call[1].msg == MOM_DONE && host.call[1].data == (DWORD_PTR)&a);
    CHECK(host.sentBytes == cutoff + sizeof(longMessage) + 48 && !host.pending);
    CHECK(modMessage(1, MODM_CLOSE, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.callbackCount == 3 && host.call[2].msg == MOM_CLOSE);
    checkRouting(&client, flags);
    host.callbackCount = 0;
}

static void inputTests(void)
{
    static const BYTE first[] = {0x90, 0x3c};
    static const BYTE second[] = {0x70, 0x41, 0x7f, 0xf0, 1, 0xf8, 2, 3};
    static const BYTE third[] = {0xf7, 0xf0, 6, 0xf6};
    static const BYTE partial[] = {0xf0, 9};
    const MIDI_OPEN client = {(HANDLE)(UINT_PTR)0x4567, 0x5678, 0x6789};
    const DWORD flags = CALLBACK_EVENT | 1;
    DWORD_PTR slot = 0;
    MIDIHDR a, b, c, d;
    BYTE bytes[16], packet[64];
    DWORD count;

    CHECK(midMessage(0, MIDM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&client, flags) == MMSYSERR_NOERROR);
    if (!slot) return;
    CHECK(host.state == KSSTATE_STOP && host.call[0].msg == MIM_OPEN);
    initHeader(&a, bytes, 3);
    initHeader(&b, bytes + 3, 4);
    initHeader(&c, bytes + 7, 4);
    initHeader(&d, bytes + 11, 5);
    CHECK(midMessage(0, TEST_MIDM_PREPARE, slot, (DWORD_PTR)&a, sizeof(a)) == MMSYSERR_NOTSUPPORTED);
    CHECK(midMessage(0, TEST_MIDM_UNPREPARE, slot, (DWORD_PTR)&a, sizeof(a)) == MMSYSERR_NOTSUPPORTED);
    CHECK(a.dwFlags == (MHDR_PREPARED | MHDR_DONE));
    CHECK(midMessage(0, MIDM_ADDBUFFER, slot, (DWORD_PTR)&a, sizeof(a)) == MMSYSERR_NOERROR);
    CHECK(midMessage(0, MIDM_ADDBUFFER, slot, (DWORD_PTR)&b, sizeof(b)) == MMSYSERR_NOERROR);
    CHECK(midMessage(0, MIDM_ADDBUFFER, slot, (DWORD_PTR)&c, sizeof(c)) == MMSYSERR_NOERROR);
    CHECK(midMessage(0, MIDM_ADDBUFFER, slot, (DWORD_PTR)&d, sizeof(d)) == MMSYSERR_NOERROR);
    CHECK(midMessage(0, MIDM_CLOSE, slot, 0, 0) == MIDIERR_STILLPLAYING);
    CHECK(midMessage(0, MIDM_START, slot, 0, 0) == MMSYSERR_NOERROR);
    feed(packet, testRecord(packet, 0xfffffffcUL, first, sizeof(first)));
    count = testRecord(packet, 10, second, sizeof(second));
    count += testRecord(packet + count, 2, third, sizeof(third));
    feed(packet, count);
    CHECK(waitForCallbacks(8));
    CHECK(host.call[1].msg == MIM_DATA && host.call[1].data == 0x703c90 && host.call[1].time == 0xfffffffcUL);
    CHECK(host.call[2].msg == MIM_DATA && host.call[2].data == 0x7f4190 && host.call[2].time == 6);
    CHECK(host.call[3].msg == MIM_DATA && host.call[3].data == 0xf8 && host.call[3].time == 6);
    CHECK(host.call[4].msg == MIM_LONGDATA && host.call[4].data == (DWORD_PTR)&a && host.call[4].time == 6);
    CHECK(host.call[5].msg == MIM_LONGDATA && host.call[5].data == (DWORD_PTR)&b && host.call[5].time == 6);
    CHECK(host.call[6].msg == MIM_LONGERROR && host.call[6].data == (DWORD_PTR)&c && host.call[6].time == 8);
    CHECK(host.call[7].msg == MIM_DATA && host.call[7].data == 0xf6 && host.call[7].time == 8);
    CHECK(a.dwBytesRecorded == 3 && b.dwBytesRecorded == 2 && c.dwBytesRecorded == 2 &&
          bytes[0] == 0xf0 && bytes[1] == 1 && bytes[2] == 2 && bytes[3] == 3 &&
          bytes[4] == 0xf7 && bytes[7] == 0xf0 && bytes[8] == 6);

    CHECK(midMessage(0, MIDM_ADDBUFFER, slot, (DWORD_PTR)&a, sizeof(a)) == MMSYSERR_NOERROR);
    CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(host.waitingRead, 3000) == WAIT_OBJECT_0);
    EnterCriticalSection(&host.lock);
    host.readyBytes = testRecord(host.readyRead, 3, partial, sizeof(partial));
    LeaveCriticalSection(&host.lock);
    CHECK(midMessage(0, MIDM_STOP, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.state == KSSTATE_STOP && !host.pending && !host.wrongIssuer);
    CHECK(host.callbackCount == 9 && host.call[8].msg == MIM_LONGDATA && host.call[8].data == (DWORD_PTR)&d &&
          host.call[8].time == 11 && d.dwBytesRecorded == 2 && (a.dwFlags & MHDR_INQUEUE));
    CHECK(midMessage(0, MIDM_START, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
    count = host.cancels;
    CHECK(midMessage(0, MIDM_RESET, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.cancels == count + 1 && !host.pending && !host.wrongIssuer);
    CHECK(host.callbackCount == 10 && host.call[9].msg == MIM_LONGDATA &&
          host.call[9].data == (DWORD_PTR)&a && !a.dwBytesRecorded && (a.dwFlags & MHDR_DONE));
    CHECK(midMessage(0, MIDM_CLOSE, slot, 0, 0) == MMSYSERR_NOERROR);
    CHECK(host.callbackCount == 11 && host.call[10].msg == MIM_CLOSE && !host.pin);
    checkRouting(&client, flags);
    host.callbackCount = 0;
}

static void inputErrorTests(void)
{
    static const BYTE noBuffer[] = {0xf0, 1, 0xf8};
    static const BYTE withBuffer[] = {2, 0xf7, 0xf0, 3, 0xf7};
    static const BYTE clock[] = {0xf8};
    const MIDI_OPEN client = {(HANDLE)(UINT_PTR)0x789a, 0x89ab, 0x9abc};
    const DWORD flags = CALLBACK_FUNCTION | 1;
    DWORD_PTR slot = 0;
    MIDIHDR header;
    BYTE packet[64], data[8];
    DWORD length;

    CHECK(midMessage(0, MIDM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&client, flags) == MMSYSERR_NOERROR);
    if (!slot) return;
    CHECK(midMessage(0, MIDM_START, slot, 0, 0) == MMSYSERR_NOERROR);
    word(packet, 7);
    word(packet + 4, 4);
    feed(packet, 8);
    CHECK(waitForCallbacks(2));
    CHECK(host.call[1].msg == MIM_ERROR && host.call[1].time == 7);

    length = testRecord(packet, 2, clock, sizeof(clock));
    word(packet + length, 3);
    feed(packet, length + 4);
    CHECK(waitForCallbacks(3));
    CHECK(host.call[2].msg == MIM_ERROR && host.call[2].time == 12);

    feed(packet, testRecord(packet, 4, noBuffer, sizeof(noBuffer)));
    CHECK(waitForCallbacks(4));
    CHECK(host.call[3].msg == MIM_DATA && host.call[3].data == 0xf8 && host.call[3].time == 16);
    initHeader(&header, data, sizeof(data));
    CHECK(midMessage(0, MIDM_ADDBUFFER, slot, (DWORD_PTR)&header, sizeof(header)) == MMSYSERR_NOERROR);
    feed(packet, testRecord(packet, 5, withBuffer, sizeof(withBuffer)));
    CHECK(waitForCallbacks(5));
    CHECK(host.call[4].msg == MIM_LONGDATA && host.call[4].data == (DWORD_PTR)&header && host.call[4].time == 21);
    CHECK(header.dwBytesRecorded == 3 && data[0] == 0xf0 && data[1] == 3 && data[2] == 0xf7);
    CHECK(midMessage(0, MIDM_CLOSE, slot, 0, 0) == MMSYSERR_NOERROR);
    checkRouting(&client, flags);
    host.callbackCount = 0;
}

static void timeoutTests(void)
{
    const MIDI_OPEN client = {(HANDLE)(UINT_PTR)0xaaaa, 0xbbbb, 0xcccc};
    const DWORD flags = CALLBACK_FUNCTION | 1;
    const UINT commands[] = {MIDM_STOP, MIDM_RESET, MIDM_CLOSE};
    unsigned i;
    for (i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        DWORD_PTR slot = 0;
        unsigned attempts = host.cancelAttempts;
        CHECK(midMessage(0, MIDM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&client, flags) == MMSYSERR_NOERROR);
        if (!slot) return;
        CHECK(midMessage(0, MIDM_START, slot, 0, 0) == MMSYSERR_NOERROR);
        CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
        host.stallStop = TRUE;
        CHECK(midMessage(0, commands[i], slot, 0, 0) == MIDIERR_NOTREADY);
        CHECK(host.pending == &((MIDI_STREAM *)slot)->Io && host.pin && host.cancelAttempts == attempts + 1);
        CHECK(!host.blockingResult && host.callbackCount == 1);
        CHECK(midMessage(0, MIDM_START, slot, 0, 0) == MIDIERR_NOTREADY);
        EnterCriticalSection(&host.lock);
        host.stallStop = FALSE;
        fakeComplete(ERROR_OPERATION_ABORTED);
        LeaveCriticalSection(&host.lock);
        CHECK(midMessage(0, commands[i], slot, 0, 0) == MMSYSERR_NOERROR);
        if (commands[i] != MIDM_CLOSE)
            CHECK(midMessage(0, MIDM_CLOSE, slot, 0, 0) == MMSYSERR_NOERROR);
        CHECK(!host.pin && host.callbackCount == 2 && host.call[1].msg == MIM_CLOSE);
        checkRouting(&client, flags);
        host.callbackCount = 0;
    }

    {
        DWORD_PTR slot = 0;
        CHECK(midMessage(0, MIDM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&client, flags) == MMSYSERR_NOERROR);
        if (!slot) return;
        CHECK(midMessage(0, MIDM_START, slot, 0, 0) == MMSYSERR_NOERROR);
        CHECK(WaitForSingleObject(host.submitted, 3000) == WAIT_OBJECT_0);
        host.blockStop = TRUE;
        CHECK(midMessage(0, MIDM_CLOSE, slot, 0, 0) == MIDIERR_NOTREADY);
        CHECK(host.pin && host.callbackCount == 1);
        CHECK(midMessage(0, MIDM_RESET, slot, 0, 0) == MIDIERR_NOTREADY);
        SetEvent(host.releaseStop);
        CHECK(midMessage(0, MIDM_CLOSE, slot, 0, 0) == MMSYSERR_NOERROR);
        host.blockStop = FALSE;
        CHECK(!host.pin && host.callbackCount == 2 && host.call[1].msg == MIM_CLOSE);
        checkRouting(&client, flags);
        host.callbackCount = 0;
    }
}

static void waveRemovalTest(BOOL immediate)
{
    STREAM s = {0};
    WAVEHDR headers[2] = {{0}, {0}};
    WAVEHDR late = {0};
    char samples[2][4] = {{0}, {0}};
    BYTE packet[4];
    unsigned i, callbacks = host.callbackCount;

    InitializeCriticalSection(&s.Lock);
    s.Wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s.Packet[0].Ov.hEvent = CreateEvent(NULL, TRUE, !immediate, NULL);
    if (immediate) {
        s.Client.nSamplesPerSec = 48000;
        s.Client.nChannels = 1;
        s.Client.wBitsPerSample = 16;
        s.Client.nBlockAlign = 2;
        s.Device = s.Client;
        WkPcmReset(&s.Rs, s.Client.nSamplesPerSec, s.Device.nSamplesPerSec);
        s.PacketBytes = sizeof(packet);
        s.Packet[0].Data = packet;
        host.removed = TRUE;
    } else {
        s.Packet[0].Ov.Internal = 0xc00002b6UL; /* STATUS_DEVICE_REMOVED */
        s.Count = 1;
    }
    for (i = 0; i < 2; ++i) {
        headers[i].lpData = samples[i];
        headers[i].dwBufferLength = sizeof(samples[i]);
        CHECK(enqueue(&s, &headers[i]) == MMSYSERR_NOERROR);
    }

    s.Left = FALSE;                    /* the stream is this test's: the worker does not free it */
    s.Thread = CreateThread(NULL, 0, worker, &s, 0, NULL);
    CHECK(s.Thread != NULL);
    if (s.Thread) {
        CHECK(waitForCallbacks(callbacks + 2));
        CHECK(enqueue(&s, &late) == MMSYSERR_NOTENABLED && !(late.dwFlags & WHDR_INQUEUE));
        s.Exit = TRUE;
        SetEvent(s.Wake);
        CHECK(WaitForSingleObject(s.Thread, 3000) == WAIT_OBJECT_0);
        CloseHandle(s.Thread);
        CHECK(s.Removed && !s.Head && !s.Count);
        if (immediate)
            CHECK(s.Packet[0].Header.DataUsed == sizeof(packet) &&
                  WaitForSingleObject(s.Packet[0].Ov.hEvent, 0) == WAIT_OBJECT_0);
        CHECK(host.callbackCount == callbacks + 2 && host.call[callbacks].msg == WOM_DONE &&
              host.call[callbacks + 1].msg == WOM_DONE);
        for (i = 0; i < 2; ++i) CHECK(headers[i].dwFlags == WHDR_DONE);
    }
    CloseHandle(s.Wake);
    CloseHandle(s.Packet[0].Ov.hEvent);
    DeleteCriticalSection(&s.Lock);
    host.removed = FALSE;
}

static void waveRemovalTests(void)
{
    DWORD user = 0;

    waveRemovalTest(FALSE);
    waveRemovalTest(TRUE);

    nOut = 1;
    lstrcpy(outs[0].Key, "0");
    interfaces[0].enabled = 0;
    CHECK(openStream(FALSE, 0, &user, NULL, 0) == MMSYSERR_NOTENABLED && !user);
    interfaces[0].enabled = 1;
}

/* Record 0181, section 4.5: fillRender's copy, held frames and drain. */
static void fillStream(STREAM *s, ULONG from, ULONG to, ULONG channels, ULONG frames)
{
    memset(s, 0, sizeof(*s));
    InitializeCriticalSection(&s->Lock);
    makeFormat(&s->Client, from, channels, 16);
    makeFormat(&s->Device, to, channels, 16);
    s->PacketBytes = frames * s->Device.nBlockAlign;
    s->Volume = 0xffffffffUL;
    WkPcmReset(&s->Rs, from, to);
}

/* Ordered retirement: a request completed before an older one waits for its
 * turn, and the headers return in order once the older one completes. The
 * worker runs over a stream with two requests in flight and nothing queued
 * to fill. */
static void orderTest(void)
{
    static short samples[2][32];
    WAVEHDR headers[2] = {{0}, {0}};
    unsigned callbacks = host.callbackCount, i;
    STREAM s;
    fillStream(&s, 48000, 48000, 1, 32);
    s.Running = TRUE;
    s.Wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s.Done = CreateEvent(NULL, TRUE, FALSE, NULL);
    for (i = 0; i < PACKETS; ++i) s.Packet[i].Ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    for (i = 0; i < 2; ++i) {
        headers[i].lpData = (LPSTR)samples[i];
        headers[i].dwBufferLength = sizeof(samples[i]);
        CHECK(enqueue(&s, &headers[i]) == MMSYSERR_NOERROR);
        headers[i].reserved = (i + 1) * sizeof(samples[i]);
        s.Packet[(PACKETS - 1 + i) % PACKETS].ClientBytes = sizeof(samples[i]);
        s.Packet[(PACKETS - 1 + i) % PACKETS].Bytes = 100;
    }
    s.Fill = NULL;
    s.Consumed = 2 * sizeof(samples[0]);
    s.First = PACKETS - 1;                      /* the ring's end: slot 7, then slot 0 */
    s.Count = 2;
    s.Left = FALSE;                    /* the stream is this test's: the worker does not free it */
    s.Thread = CreateThread(NULL, 0, worker, &s, 0, NULL);
    SetEvent(s.Packet[0].Ov.hEvent);
    SetEvent(s.Wake);
    Sleep(200);
    NAMED("order", host.callbackCount == callbacks && s.Count == 2 && !s.ClientDone);
    SetEvent(s.Packet[PACKETS - 1].Ov.hEvent);
    CHECK(waitForCallbacks(callbacks + 2));
    /* The driver hands a header to its callback as a DWORD. */
    NAMED("order", host.call[callbacks].data == (DWORD)(DWORD_PTR)&headers[0] &&
                   host.call[callbacks + 1].data == (DWORD)(DWORD_PTR)&headers[1] && s.ClientDone == 128);
    NAMED("position", s.DeviceDone == 200);
    s.Exit = TRUE;
    SetEvent(s.Wake);
    CHECK(WaitForSingleObject(s.Thread, 3000) == WAIT_OBJECT_0);
    CloseHandle(s.Thread);
    for (i = 0; i < PACKETS; ++i) CloseHandle(s.Packet[i].Ov.hEvent);
    CloseHandle(s.Wake);
    CloseHandle(s.Done);
    DeleteCriticalSection(&s.Lock);
}

/* The callback model for the tests that run before transportTests. */
static void callbackModel(BOOL on)
{
    if (on) {
        memset(&host, 0, sizeof(host));
        InitializeCriticalSection(&host.lock);
        host.callbacks = CreateEvent(NULL, FALSE, FALSE, NULL);
        driverCallback = fakeCallback;
    } else {
        driverCallback = NULL;
        CloseHandle(host.callbacks);
        DeleteCriticalSection(&host.lock);
        memset(&host, 0, sizeof(host));
    }
}

static void fillTests(void)
{
    static short samples[7681], pair[2][961], copied[100 * 2];
    static BYTE data[8192];
    WAVEHDR one = {0}, two[2] = {{0}, {0}};
    STREAM s;
    PACKET k = {0};
    ULONG made, credit = 0;
    unsigned i, packets = 0;
    BOOL ok = TRUE;
    k.Data = data;

    /* Same format, full volume: copied unchanged, in whole frames. */
    for (i = 0; i < 200; ++i) copied[i] = (short)(i * 300 - 30000);
    fillStream(&s, 44100, 44100, 2, 64);
    one.lpData = (LPSTR)copied;
    one.dwBufferLength = sizeof(copied);
    CHECK(enqueue(&s, &one) == MMSYSERR_NOERROR);
    made = fillRender(&s, &k);
    NAMED("copy", made == 256 && !memcmp(data, copied, 256) && s.Fill == &one && k.ClientBytes == 256);
    made = fillRender(&s, &k);
    NAMED("copy", made == 144 && !memcmp(data, (BYTE *)copied + 256, 144) && one.reserved == 400 && k.ClientBytes == 144);
    NAMED("copy", !s.Fill && !s.Rs.Read);
    /* Below full volume the direct converter scales it, holding nothing. */
    s.Head = s.Tail = NULL;
    s.Volume = 0x80008000UL;
    CHECK(enqueue(&s, &one) == MMSYSERR_NOERROR);
    made = fillRender(&s, &k);
    NAMED("copy", made == 256 && ((short *)data)[0] == copied[0] / 2 && ((short *)data)[1] == copied[1] / 2 &&
                  k.ClientBytes == 256 && s.Rs.Read == 64);
    DeleteCriticalSection(&s.Lock);

    /* 48,000 to 44,100 Hz: 7,681 frames fill eight packets of 882 and hold
     * the last frame, which the drain plays in a ninth with the header. */
    for (i = 0; i < 7681; ++i) samples[i] = (short)(i * 5 - 18000);
    fillStream(&s, 48000, 44100, 1, 882);
    one.lpData = (LPSTR)samples;
    one.dwBufferLength = sizeof(samples);
    one.dwFlags = 0;
    CHECK(enqueue(&s, &one) == MMSYSERR_NOERROR);
    for (packets = 0; packets < 8; ++packets) {
        made = fillRender(&s, &k);
        if (made != 1764) ok = FALSE;
        credit += k.ClientBytes;
    }
    NAMED("held", ok && credit == 15360 && !s.Fill && one.reserved == 15362 && s.Rs.Drain);
    NAMED("drain", renderPending(&s));
    made = fillRender(&s, &k);
    NAMED("drain", made == 2 && ((short *)data)[0] == samples[7680] && k.ClientBytes == 2);
    NAMED("drain", !s.Rs.Drain && !s.Rs.Have && !s.Rs.Read && !renderPending(&s));
    DeleteCriticalSection(&s.Lock);

    /* Two headers: the first's last frame is played by the second's first
     * packet, which returns it; the second's held frames are drained. */
    for (i = 0; i < 961; ++i) {
        pair[0][i] = (short)(i * 30 - 15000);
        pair[1][i] = (short)(14000 - i * 30);
    }
    fillStream(&s, 48000, 44100, 1, 882);
    for (i = 0; i < 2; ++i) {
        two[i].lpData = (LPSTR)pair[i];
        two[i].dwBufferLength = sizeof(pair[i]);
        CHECK(enqueue(&s, &two[i]) == MMSYSERR_NOERROR);
    }
    made = fillRender(&s, &k);
    NAMED("held", made == 1764 && k.ClientBytes == 1920 && two[0].reserved == 1922);
    made = fillRender(&s, &k);
    NAMED("held", made == 1764 && k.ClientBytes == 1920 && two[1].reserved == 3844);
    NAMED("held", ((short *)data)[0] == pair[0][960]);
    made = fillRender(&s, &k);
    NAMED("drain", made == 4 && k.ClientBytes == 4 && ((short *)data)[1] == pair[1][960]);
    NAMED("drain", !s.Fill && !s.Rs.Drain);
    /* A header written while the drain is pending follows the drain. */
    fillStream(&s, 48000, 44100, 1, 882);
    one.lpData = (LPSTR)samples;
    one.dwBufferLength = sizeof(samples);
    CHECK(enqueue(&s, &one) == MMSYSERR_NOERROR);
    for (packets = 0; packets < 8; ++packets) fillRender(&s, &k);
    CHECK(enqueue(&s, &two[0]) == MMSYSERR_NOERROR);
    made = fillRender(&s, &k);
    NAMED("drain", made == 1764 && ((short *)data)[0] == samples[7680] && ((short *)data)[1] == pair[0][0] &&
                   k.ClientBytes == 2 + 1916 && one.reserved == 15362 && s.Fill == &two[0]);
    DeleteCriticalSection(&s.Lock);

    /* A header before a loop returns once its bytes have played; the loop's
     * headers stay queued until the last pass is consumed and played. */
    fillStream(&s, 44100, 44100, 1, 100);
    one.lpData = (LPSTR)samples;
    one.dwBufferLength = 100;
    two[0].dwBufferLength = two[1].dwBufferLength = 200;
    two[0].dwFlags = WHDR_BEGINLOOP;
    two[0].dwLoops = 2;
    two[1].dwFlags = WHDR_ENDLOOP;
    CHECK(enqueue(&s, &one) == MMSYSERR_NOERROR);
    CHECK(enqueue(&s, &two[0]) == MMSYSERR_NOERROR);
    CHECK(enqueue(&s, &two[1]) == MMSYSERR_NOERROR);
    i = host.callbackCount;
    for (packets = 0; packets < 4; ++packets) {
        made = fillRender(&s, &k);
        s.ClientDone += k.ClientBytes;
        retireRender(&s, FALSE);
        NAMED("loop", made == 200 && host.callbackCount == i + 1 && s.Head == &two[0]);
    }
    NAMED("loop", s.LoopStart == &two[0] && !s.LoopsLeft);
    made = fillRender(&s, &k);
    retireRender(&s, FALSE);
    NAMED("loop", made == 100 && !s.LoopStart && !s.Fill && host.callbackCount == i + 2 && s.Head == &two[1]);
    s.ClientDone += k.ClientBytes;
    retireRender(&s, FALSE);
    NAMED("loop", host.callbackCount == i + 3 && !s.Head && s.ClientDone == 900);
    two[0].dwFlags = two[1].dwFlags = 0;
    two[0].dwLoops = 0;
    two[0].dwBufferLength = sizeof(pair[0]);
    two[1].dwBufferLength = sizeof(pair[1]);
    DeleteCriticalSection(&s.Lock);

    /* 48,000 to 16,000 Hz: 959 frames fill a packet of 320 and hold none;
     * a one-frame header after them gives no output, so its bytes go with
     * that packet while it is in flight, and its header with them. */
    fillStream(&s, 48000, 16000, 1, 320);
    two[0].dwBufferLength = 959 * 2;
    two[1].dwBufferLength = 2;
    for (i = 0; i < 2; ++i) CHECK(enqueue(&s, &two[i]) == MMSYSERR_NOERROR);
    made = fillRender(&s, &k);
    NAMED("empty", made == 640 && k.ClientBytes == 959 * 2 && two[0].reserved == 959 * 2);
    s.First = PACKETS - 1;
    s.Count = 1;
    s.Packet[PACKETS - 1].ClientBytes = k.ClientBytes;
    made = fillRender(&s, &k);
    NAMED("empty", !made && k.ClientBytes == 2 && two[1].reserved == 1920 && !renderPending(&s));
    i = host.callbackCount;
    settleEmpty(&s, &k);
    retireRender(&s, FALSE);
    NAMED("empty", s.Packet[PACKETS - 1].ClientBytes == 1920 && !s.ClientDone && host.callbackCount == i &&
                   !k.ClientBytes);
    /* With none in flight they are done at once. */
    s.Count = 0;
    s.ClientDone = 959 * 2;
    k.ClientBytes = 2;
    settleEmpty(&s, &k);
    retireRender(&s, FALSE);
    NAMED("empty", s.ClientDone == 1920 && !s.Head && host.callbackCount == i + 2 && (two[1].dwFlags & WHDR_DONE));
    two[0].dwBufferLength = sizeof(pair[0]);
    two[1].dwBufferLength = sizeof(pair[1]);
    DeleteCriticalSection(&s.Lock);

    /* The position: retired requests, then the requests in flight up to
     * the pin's offset. The first in flight carries 100 client bytes and
     * padding, which plays none; the second starts after it. */
    fillStream(&s, 22050, 44100, 2, 882);
    s.ClientDone = 1000;
    s.DeviceDone = 5000;
    s.First = PACKETS - 1;
    s.Count = 2;
    s.Packet[PACKETS - 1].Bytes = s.Packet[0].Bytes = 3528;
    s.Packet[PACKETS - 1].ClientBytes = 100;
    s.Packet[0].ClientBytes = 1764;
    NAMED("position", renderPosition(&s, 0) == 1000 && renderPosition(&s, 5000) == 1000);
    NAMED("position", renderPosition(&s, 5100) == 1050 && renderPosition(&s, 5000 + 3000) == 1100);
    NAMED("position", renderPosition(&s, 5000 + 3528) == 1100 && renderPosition(&s, 5000 + 3528 + 200) == 1200);
    NAMED("position", renderPosition(&s, 100000) == 2864);
    DeleteCriticalSection(&s.Lock);

    /* At each quality, 60 headers of one frame at 48,000 to 44,100 Hz, so
     * that a filter holds many at once: each returns, in order, once its
     * frame has played, and a drain keeps the quality. */
    {
        static WAVEHDR shorts[60];
        WORD quality;
        unsigned pass;
        for (quality = 0; quality <= WK_PCM_BEST; ++quality) {
            fillStream(&s, 48000, 44100, 1, 16);
            s.Quality = quality;
            resetRender(&s);
            for (pass = 0; pass < 2; ++pass) {
                ULONG frames = 0;
                unsigned base = host.callbackCount;
                s.ClientDone = s.Consumed = 0;
                for (i = 0; i < 60; ++i) {
                    memset(&shorts[i], 0, sizeof(shorts[i]));
                    shorts[i].lpData = (LPSTR)&samples[i];
                    shorts[i].dwBufferLength = 2;
                    CHECK(enqueue(&s, &shorts[i]) == MMSYSERR_NOERROR);
                }
                for (i = 0; i < 1000 && renderPending(&s); ++i) {
                    made = fillRender(&s, &k);
                    frames += made / 2;
                    s.ClientDone += k.ClientBytes;
                    retireRender(&s, FALSE);
                    /* Output frame n lies at source frame n * 160 / 147. */
                    if (host.callbackCount - base > (frames * 160 + 146) / 147) ok = FALSE;
                }
                if (s.Head || s.ClientDone != 120 || host.callbackCount != base + 60 || frames != 56) ok = FALSE;
                if (s.Rs.Quality != quality) ok = FALSE;
            }
            DeleteCriticalSection(&s.Lock);
        }
        NAMED("short", ok);
    }
    host.callbackCount = 0;
}

/* A request the driver does not give back after a stop: the ring and its
 * packets are not used again, and the stream ends with its headers returned.
 * A pin whose writes are all refused is not set to run. */
static void ringTest(void)
{
    static short samples[64];
    WAVEHDR header = {0};
    STREAM s;
    unsigned i, before;
    fillStream(&s, 48000, 48000, 1, 32);
    for (i = 0; i < PACKETS; ++i) {
        s.Packet[i].Ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        s.Packet[i].Data = GlobalAlloc(GPTR, s.PacketBytes);
    }
    s.Wake = CreateEvent(NULL, FALSE, FALSE, NULL);
    s.Done = CreateEvent(NULL, TRUE, FALSE, NULL);
    header.lpData = (LPSTR)samples;
    header.dwBufferLength = sizeof(samples);
    s.Count = 2;
    host.stallDrain = TRUE;
    SetEvent(s.Packet[0].Ov.hEvent);
    NAMED("stuck", !drain(&s) && s.Count == 1 && s.First == 1 && s.Stuck);
    host.stallDrain = FALSE;
    SetEvent(s.Packet[1].Ov.hEvent);
    s.Stuck = FALSE;
    NAMED("stuck", drain(&s) && !s.Count);
    /* A refused request between two accepted ones: the same position at the
     * same offset before and after the first two retire. */
    s.First = 0;
    s.Count = 3;
    for (i = 0; i < 3; ++i) { s.Packet[i].Bytes = s.Packet[i].ClientBytes = 64; s.Packet[i].Failed = i == 1; }
    NAMED("refused", renderPosition(&s, 32) == 32 && renderPosition(&s, 96) == 160);
    s.ClientDone = 128;
    s.DeviceDone = 64;
    s.First = 2;
    s.Count = 1;
    NAMED("refused", renderPosition(&s, 96) == 160);
    s.ClientDone = s.DeviceDone = 0;
    s.First = s.Count = 0;
    s.Packet[1].Failed = FALSE;

    host.pin = s.Pin = CreateEvent(NULL, FALSE, FALSE, NULL);
    host.refuseWrites = TRUE;
    host.ran = FALSE;
    s.Running = TRUE;
    CHECK(enqueue(&s, &header) == MMSYSERR_NOERROR);
    before = host.callbackCount;
    s.Left = FALSE;                    /* the stream is this test's: the worker does not free it */
    s.Thread = CreateThread(NULL, 0, worker, &s, 0, NULL);
    CHECK(waitForCallbacks(before + 1));
    s.Exit = TRUE;
    SetEvent(s.Wake);
    CHECK(WaitForSingleObject(s.Thread, 3000) == WAIT_OBJECT_0);
    CloseHandle(s.Thread);
    NAMED("refused", (header.dwFlags & WHDR_DONE) && !host.ran && !s.Head);
    /* Nor at a restart. */
    memset(&header, 0, sizeof(header));
    header.lpData = (LPSTR)samples;
    header.dwBufferLength = sizeof(samples);
    s.Running = s.Exit = FALSE;
    CHECK(enqueue(&s, &header) == MMSYSERR_NOERROR);
    before = host.callbackCount;
    s.Left = FALSE;                    /* the stream is this test's: the worker does not free it */
    s.Thread = CreateThread(NULL, 0, worker, &s, 0, NULL);
    s.Running = TRUE;
    command(&s, CMD_RESTART);
    CHECK(waitForCallbacks(before + 1));
    s.Exit = TRUE;
    SetEvent(s.Wake);
    CHECK(WaitForSingleObject(s.Thread, 3000) == WAIT_OBJECT_0);
    CloseHandle(s.Thread);
    NAMED("restart", (header.dwFlags & WHDR_DONE) && !host.ran && !s.Head);
    host.refuseWrites = FALSE;
    CloseHandle(s.Pin);
    host.pin = NULL;
    for (i = 0; i < PACKETS; ++i) { CloseHandle(s.Packet[i].Ov.hEvent); GlobalFree(s.Packet[i].Data); }
    CloseHandle(s.Wake);
    CloseHandle(s.Done);
    DeleteCriticalSection(&s.Lock);
}

/* Record 0178, section 4.4: a pin that refuses chosen rates. */
static ULONG refusedRates[4], triedRates[8];
static unsigned triedCount;
static BOOL refuseAll, monoOnly;
static ULONG pinStatus;

static LONG WINAPI fakeWavePin(PHANDLE pin, ACCESS_MASK access, OBJATTR *object, IOSB *io,
                               PLARGE_INTEGER alloc, ULONG attrs, ULONG share, ULONG disp, ULONG opts,
                               PVOID ea, ULONG bytes)
{
    struct { KSPIN_CONNECT c; KSDATAFORMAT_WAVE f; } connect;
    const BYTE *p = (const BYTE *)object->ObjectName->Buffer;
    unsigned i;
    (void)access; (void)alloc; (void)attrs; (void)share; (void)disp; (void)opts; (void)ea; (void)bytes;
    memcpy(&connect, p + sizeof(pinName) - sizeof(WCHAR), sizeof(connect));
    if (triedCount < 8) triedRates[triedCount++] = connect.f.WaveFormatEx.nSamplesPerSec;
    io->Status = 0;
    if (pinStatus) return (LONG)pinStatus;
    if (monoOnly && (connect.f.WaveFormatEx.nChannels != 1 || connect.f.WaveFormatEx.wBitsPerSample != 16))
        return (LONG)0xc0000001UL;
    for (i = 0; i < 4; ++i)
        if (refuseAll || (refusedRates[i] && refusedRates[i] == connect.f.WaveFormatEx.nSamplesPerSec))
            return (LONG)0xc0000001UL;               /* STATUS_UNSUCCESSFUL, as WDMHDA's NewStream */
    *pin = host.pin = CreateEvent(NULL, FALSE, FALSE, NULL);
    return 0;
}

static void rateFallbackTests(void)
{
    ENDPOINT ep;
    WAVEFMT client, device;
    HANDLE filter = NULL, pin;
    DWORD result;
    BOOL onMixer;
    memset(&ep, 0, sizeof(ep));
    lstrcpy(ep.Path, "\\\\.\\WDMIF0");
    ep.MinRate = 8000;
    ep.MaxRate = 48000;
    ep.MaxChannels = 2;
    ep.MinBits = ep.MaxBits = 16;
    ep.Fallbacks = ratesIn(ep.MinRate, ep.MaxRate);
    ntCreateFile = fakeWavePin;

    makeFormat(&client, 11025, 1, 16);
    refusedRates[0] = 11025;
    triedCount = 0;
    result = MMSYSERR_ALLOCATED;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(pin && filter && device.nSamplesPerSec == 48000 && device.nChannels == 2 &&
          device.wBitsPerSample == 16 && device.nAvgBytesPerSec == 192000);
    CHECK(triedCount == 2 && triedRates[0] == 11025 && triedRates[1] == 48000);
    fakeClose(pin);
    fakeClose(filter);

    refusedRates[1] = 48000;
    triedCount = 0;
    filter = NULL;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(pin && device.nSamplesPerSec == 44100 && triedCount == 3 && triedRates[2] == 44100);
    fakeClose(pin);
    fakeClose(filter);

    /* A rate the range leaves out is not tried. */
    ep.MaxRate = 44100;
    ep.Fallbacks = ratesIn(ep.MinRate, ep.MaxRate);
    refusedRates[1] = 0;
    refusedRates[2] = 44100;
    triedCount = 0;
    filter = NULL;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(pin && device.nSamplesPerSec == 22050 && triedCount == 3 && triedRates[1] == 44100);
    fakeClose(pin);
    fakeClose(filter);
    ep.MaxRate = 48000;
    ep.Fallbacks = ratesIn(ep.MinRate, ep.MaxRate);

    /* One that only another range of the pin has is. */
    {
        struct { KSMULTIPLE_ITEM Items; struct { KSDATARANGE_AUDIO R; ULONG Pad; } Range[3]; } list;
        memset(&list, 0, sizeof(list));
        list.Items.Size = sizeof(list);
        list.Items.Count = 3;
        list.Range[0].R.DataRange.FormatSize = list.Range[1].R.DataRange.FormatSize =
            list.Range[2].R.DataRange.FormatSize = sizeof(KSDATARANGE_AUDIO);
        list.Range[0].R.DataRange.MajorFormat = list.Range[1].R.DataRange.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
        list.Range[0].R.MinimumSampleFrequency = 8000;
        list.Range[0].R.MaximumSampleFrequency = 11025;
        list.Range[1].R.MinimumSampleFrequency = list.Range[1].R.MaximumSampleFrequency = 48000;
        list.Range[2].R.MaximumSampleFrequency = 96000;      /* no audio range */
        ep.Fallbacks = ratesInRanges((const BYTE *)&list, sizeof(list));
        CHECK(ep.Fallbacks == 1);
        ep.MaxRate = 11025;
        refusedRates[2] = 0;
        triedCount = 0;
        filter = NULL;
        pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
        CHECK(pin && device.nSamplesPerSec == 48000 && triedCount == 2);
        fakeClose(pin);
        fakeClose(filter);
        /* A rate between two ranges is in neither. */
        list.Range[0].R.MaximumSampleFrequency = 22050;
        list.Range[1].R.MinimumSampleFrequency = list.Range[1].R.MaximumSampleFrequency = 96000;
        CHECK(ratesInRanges((const BYTE *)&list, sizeof(list)) == 4);
        /* A list cut short gives the ranges it holds whole. */
        list.Range[1].R.MinimumSampleFrequency = 8000;
        CHECK(ratesInRanges((const BYTE *)&list, sizeof(list)) == 7);
        list.Items.Size -= 2 * sizeof(list.Range[0]) - 8;
        CHECK(ratesInRanges((const BYTE *)&list, sizeof(list)) == 4);
        ep.MaxRate = 48000;
        ep.Fallbacks = ratesIn(ep.MinRate, ep.MaxRate);
    }

    /* Nor one below the range. */
    ep.MinRate = 24000;
    ep.Fallbacks = ratesIn(ep.MinRate, ep.MaxRate);
    memset(refusedRates, 0, sizeof(refusedRates));
    refusedRates[0] = 24000;
    refusedRates[1] = 48000;
    refusedRates[2] = 44100;
    triedCount = 0;
    filter = NULL;
    result = MMSYSERR_ALLOCATED;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(!pin && triedCount == 3 && triedRates[0] == 24000 && device.nSamplesPerSec == 24000);
    ep.MinRate = 8000;
    ep.Fallbacks = ratesIn(ep.MinRate, ep.MaxRate);
    memset(refusedRates, 0, sizeof(refusedRates));
    refusedRates[0] = 11025;

    refuseAll = TRUE;
    triedCount = 0;
    filter = NULL;
    result = MMSYSERR_ALLOCATED;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(!pin && !filter && result == MMSYSERR_ALLOCATED && device.nSamplesPerSec == 11025 && triedCount == 4);
    refuseAll = FALSE;

    /* A mono-only pin at a rate the driver takes, after stereo. */
    monoOnly = TRUE;
    ep.MaxChannels = 1;
    triedCount = 0;
    filter = NULL;
    result = MMSYSERR_ALLOCATED;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(pin && device.nSamplesPerSec == 48000 && device.nChannels == 1 && device.wBitsPerSample == 16 &&
          triedCount == 4 && triedRates[1] == 11025 && triedRates[2] == 48000 && triedRates[3] == 48000);
    fakeClose(pin);
    fakeClose(filter);
    /* Every creation refused: the first format stands. */
    refuseAll = TRUE;
    triedCount = 0;
    filter = NULL;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(!pin && triedCount == 8 && device.nSamplesPerSec == 11025 && device.nChannels == 1);
    refuseAll = monoOnly = FALSE;
    ep.MaxChannels = 2;

    /* A pin creation that finds the device gone is not repeated. */
    {
        static const ULONG gone[] = { 0xc000009dUL, 0xc00002b6UL, 0xc000000eUL, 0xc0000056UL };
        unsigned k;
        for (k = 0; k < sizeof(gone) / sizeof(gone[0]); ++k) {
            pinStatus = gone[k];
            triedCount = 0;
            filter = NULL;
            result = MMSYSERR_ALLOCATED;
            pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
            CHECK(!pin && !filter && result == MMSYSERR_NOTENABLED && triedCount == 1);
        }
        pinStatus = 0;
    }

    /* A removed filter is not tried again at other rates. */
    lstrcpy(ep.Path, "\\\\.\\WDMIF4");
    filterOpens = triedCount = 0;
    filter = NULL;
    result = MMSYSERR_ALLOCATED;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(!pin && result == MMSYSERR_NOTENABLED && filterOpens == 1 && !triedCount);
    lstrcpy(ep.Path, "\\\\.\\WDMIF0");
    /* Nor one that does not open, as while its deletion is pending. */
    filterError = ERROR_ACCESS_DENIED;
    filterOpens = triedCount = 0;
    result = MMSYSERR_ALLOCATED;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(!pin && !filter && result == MMSYSERR_ALLOCATED && filterOpens == 1 && !triedCount);
    filterError = 0;

    /* A rate the driver takes is opened as asked, and the converter steps
     * from the client's rate to the one created. */
    memset(refusedRates, 0, sizeof(refusedRates));
    makeFormat(&client, 22050, 2, 16);
    triedCount = 0;
    filter = NULL;
    pin = createDevicePin(&ep, &client, &device, &filter, &result, &onMixer);
    CHECK(pin && device.nSamplesPerSec == 22050 && triedCount == 1);
    fakeClose(pin);
    fakeClose(filter);
    {
        RESAMPLER rs;
        BYTE in[4 * 100], out[4 * 1000];
        WK_PCM_U32 used = sizeof(in), made;
        WAVEFMT from, to;
        makeFormat(&from, 11025, 2, 16);
        makeFormat(&to, 48000, 2, 16);
        memset(in, 0x11, sizeof(in));
        WkPcmReset(&rs, 11025, 48000);
        made = WkPcmConvert(&rs, in, &used, &from, out, sizeof(out), &to, 0xffffffffUL);
        CHECK(used == sizeof(in) && made >= 4 * 430 && made <= 4 * 437);
    }
}

static void transportTests(void)
{
    MIDI_OPEN open = {0};
    DWORD_PTR slot = 0;
    MIDIOUTCAPSW out;
    MIDIINCAPSW in;
    unsigned i;

    InitializeCriticalSection(&host.lock);
    host.submitted = CreateEvent(NULL, FALSE, FALSE, NULL);
    host.callbacks = CreateEvent(NULL, FALSE, FALSE, NULL);
    host.releaseStop = CreateEvent(NULL, FALSE, FALSE, NULL);
    host.waitingRead = CreateEvent(NULL, TRUE, FALSE, NULL);
    LibMain(GetModuleHandle(NULL), DLL_PROCESS_ATTACH, NULL);
    driverCallback = fakeCallback;
    ntCreateFile = fakePin;
    CHECK(DriverProc(0, NULL, DRV_LOAD_, 0, 0) == 1);
    CHECK(DriverProc(0, NULL, DRV_LOAD_, 0, 0) == 1);
    CHECK(modMessage(0, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, MIDI_IO_COOKED) == MMSYSERR_NOTSUPPORTED);
    CHECK(!host.starts && !slot && !host.callbackCount);
    CHECK(modMessage(0, MODM_GETNUMDEVS, 0, 0, 0) == 2 && host.starts == 1);
    CHECK(midMessage(0, MIDM_GETNUMDEVS, 0, 0, 0) == 1 && host.starts == 1);
    CHECK(modMessage(2, MODM_GETDEVCAPS, 0, (DWORD_PTR)&out, sizeof(out)) == MMSYSERR_BADDEVICEID);
    CHECK(modMessage(0, MODM_GETDEVCAPS, 0, 0, sizeof(out)) == MMSYSERR_INVALPARAM);
    CHECK(modMessage(0, MODM_GETDEVCAPS, 0, (DWORD_PTR)&out, sizeof(out)) == MMSYSERR_NOERROR);
    CHECK(!lstrcmpW(out.szPname, L"Port A") && out.wTechnology == MOD_MIDIPORT && out.wChannelMask == 0xffff);
    CHECK(midMessage(0, MIDM_GETDEVCAPS, 0, (DWORD_PTR)&in, sizeof(in)) == MMSYSERR_NOERROR &&
          !lstrcmpW(in.szPname, L"InputReference"));
    CHECK(modMessage(1, MODM_GETDEVCAPS, 0, (DWORD_PTR)&out, sizeof(out)) == MMSYSERR_NOERROR &&
          !lstrcmpW(out.szPname, L"ABCDEFGHIJKLMNOPQRSTUVWXYZ12345"));
    memset(&out, 0xcc, sizeof(out));
    CHECK(modMessage(0, MODM_GETDEVCAPS, 0, (DWORD_PTR)&out, 4) == MMSYSERR_NOERROR);
    for (i = 4; i < sizeof(out); ++i) CHECK(((BYTE *)&out)[i] == 0xcc);

    interfaces[0].target = L"\\Device\\Replacement";
    CHECK(modMessage(0, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_NOTENABLED);
    interfaces[0].target = L"\\Device\\A";
    CHECK(modMessage(0, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_NOTENABLED);
    CHECK(modMessage(2, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_BADDEVICEID);
    CHECK(DriverProc(0, NULL, DRV_FREE_, 0, 0) == 1);
    CHECK(modMessage(0, MODM_GETNUMDEVS, 0, 0, 0) == 2 && host.starts == 1);
    host.pinStatus = (LONG)0x80000011UL; /* STATUS_DEVICE_BUSY */
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_ALLOCATED);
    host.pinStatus = 0;
    host.pinIoStatus = (LONG)0xc0000043UL; /* STATUS_SHARING_VIOLATION */
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_ALLOCATED);
    host.pinIoStatus = 0;
    host.pinStatus = (LONG)0xc000009aUL; /* STATUS_INSUFFICIENT_RESOURCES */
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_NOMEM);
    host.pinStatus = (LONG)0xc000009dUL; /* STATUS_DEVICE_NOT_CONNECTED */
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_NOTENABLED);
    host.pinStatus = (LONG)0xc0000022UL; /* STATUS_ACCESS_DENIED */
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_ERROR);
    host.pinStatus = 0;
    host.failState = KSSTATE_PAUSE;
    CHECK(modMessage(1, MODM_OPEN, (DWORD_PTR)&slot, (DWORD_PTR)&open, 0) == MMSYSERR_ERROR);
    CHECK(!slot && !host.callbackCount && !host.pin && !host.filter[3] && host.state == KSSTATE_STOP);
    host.failState = 0;
    outputTests();
    inputTests();
    inputErrorTests();
    timeoutTests();
    CHECK(DriverProc(0, NULL, DRV_FREE_, 0, 0) == 1);
    CHECK(!midiEnumerated);
    CHECK(modMessage(0, MODM_GETNUMDEVS, 0, 0, 0) == 2 && host.starts == 2 && !midiEndpoint(0, 0)->Stale);
    waveRemovalTests();
    /* A COM port's interface is not opened: its driver need never answer. */
    midiForget();
    filterOpens = 0;
    CHECK(modMessage(0, MODM_GETNUMDEVS, 0, 0, 0) == 2);
    i = filterOpens;
    interfaces[3].category = "{4D36E978-E325-11CE-BFC1-08002BE10318}";
    midiForget();
    filterOpens = 0;
    CHECK(modMessage(0, MODM_GETNUMDEVS, 0, 0, 0) == 1 && filterOpens == i - 1);
    interfaces[3].category = NULL;
    LibMain(NULL, DLL_PROCESS_DETACH, NULL);
    CloseHandle(host.submitted);
    CloseHandle(host.callbacks);
    CloseHandle(host.releaseStop);
    CloseHandle(host.waitingRead);
    DeleteCriticalSection(&host.lock);
}
#else
#include "../mmdrv/wavemidi_bytes.h"
#endif

typedef struct { unsigned kind, count; unsigned long value, time; } Message;

static void saveMessage(void *context, unsigned kind, unsigned long value, unsigned long time)
{
    Message *message = context;
    ++message->count;
    message->kind = kind;
    message->value = value;
    message->time = time;
}

static void byteTests(void)
{
    unsigned char ranges[144] = {0}, signature[48], event[16] = {0};
    MidiParser parser = {0};
    MidiNotes notes = {{{0}}, 0};
    Message msg = {0};

    memset(signature, 0x23, sizeof(signature));
    word(ranges, sizeof(ranges));
    word(ranges + 4, 2);
    word(ranges + 8, 65);
    word(ranges + 80, 64);
    memcpy(ranges + 96, signature, sizeof(signature));
    CHECK(midiRanges(ranges, sizeof(ranges), signature));
    CHECK(!midiRanges(ranges, sizeof(ranges) - 1, signature));
    word(ranges + 80, 63);
    CHECK(!midiRanges(ranges, sizeof(ranges), signature));
    word(ranges + 80, 0xffffffffUL);
    CHECK(!midiRanges(ranges, sizeof(ranges), signature));
    word(ranges + 4, 3);
    CHECK(!midiRanges(ranges, sizeof(ranges), signature));

    word(event + 4, 3);
    CHECK(midiEventSize(event, 12) == 12 && !midiEventSize(event, 11));
    word(event + 4, 0xffffffffUL);
    CHECK(!midiEventSize(event, sizeof(event)));
    word(event + 4, 0);
    CHECK(!midiEventSize(event, sizeof(event)));
    CHECK(midiShortSize(0x82) == 3 && midiShortSize(0xc7) == 2 && midiShortSize(0xd0) == 2);
    CHECK(midiShortSize(0xf2) == 3 && midiShortSize(0xf3) == 2 && midiShortSize(0xf8) == 1);
    CHECK(!midiShortSize(0xf0) && !midiShortSize(0xf4) && !midiShortSize(0x70));

    midiByte(&parser, 0x90, 20, saveMessage, &msg);
    midiByte(&parser, 60, 21, saveMessage, &msg);
    midiByte(&parser, 0xf8, 22, saveMessage, &msg);
    CHECK(msg.count == 1 && msg.kind == MIDI_SHORT && msg.value == 0xf8 && msg.time == 22);
    midiByte(&parser, 100, 23, saveMessage, &msg);
    CHECK(msg.count == 2 && msg.value == 0x643c90 && msg.time == 20);
    midiByte(&parser, 61, 24, saveMessage, &msg);
    midiByte(&parser, 80, 25, saveMessage, &msg);
    CHECK(msg.count == 3 && msg.value == 0x503d90 && msg.time == 24);
    midiByte(&parser, 0xf0, 26, saveMessage, &msg);
    midiByte(&parser, 1, 27, saveMessage, &msg);
    midiByte(&parser, 0xfa, 28, saveMessage, &msg);
    CHECK(msg.count == 6 && msg.kind == MIDI_SHORT && msg.value == 0xfa);
    midiByte(&parser, 0xf7, 29, saveMessage, &msg);
    CHECK(msg.count == 7 && msg.kind == MIDI_SYSEX_END && msg.time == 29);
    midiByte(&parser, 8, 30, saveMessage, &msg);
    CHECK(msg.count == 8 && msg.kind == MIDI_BAD);
    midiTrack(&notes, MIDI_SHORT, 0x7f4193, 0);
    CHECK(notes.On[3][8] == 2);
    midiTrack(&notes, MIDI_SHORT, 0x004183, 0);
    CHECK(notes.On[3][8] == 2);
    notes.Confirmed = 1;
    midiTrack(&notes, MIDI_SHORT, 0x004183, 0);
    CHECK(notes.On[3][8] == 0);
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    if (argc == 2 && !strcmp(argv[1], "fill")) {
        callbackModel(TRUE);
        fillTests();
        orderTest();
        ringTest();
        printf("%s: %u checks, %u failed\n", failures ? "FAIL" : "PASS", checks, failures);
        return failures != 0;
    }
#endif
    (void)argc;
    (void)argv;
    byteTests();
#ifdef _WIN32
    callbackModel(TRUE);
    fillTests();
    orderTest();
    ringTest();
    callbackModel(FALSE);
    transportTests();
    rateFallbackTests();
#endif
    printf("%s: %u checks, %u failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
