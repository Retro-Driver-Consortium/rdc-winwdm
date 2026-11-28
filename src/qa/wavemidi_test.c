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
} FakeInterface;
static FakeInterface interfaces[ENTRIES] = {
    {L"\\Device\\A", L"OddReference", L"INF A", L"Port A", 1, 1},
    {L"\\Device\\A", L"OddReference", NULL, NULL, 1, 1},
    {L"\\Device\\B", L"InputReference", NULL, NULL, 1, 2},
    {L"\\Device\\C", L"OutputReference", L"ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890", NULL, 1, 1},
    {L"\\Device\\D", L"Disabled", NULL, NULL, 0, 1}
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

static HANDLE WINAPI fakeFile(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES attrs,
                              DWORD create, DWORD flags, HANDLE model)
{
    unsigned i;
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
        s.Packet[0].Busy = TRUE;
    }
    for (i = 0; i < 2; ++i) {
        headers[i].lpData = samples[i];
        headers[i].dwBufferLength = sizeof(samples[i]);
        CHECK(enqueue(&s, &headers[i]) == MMSYSERR_NOERROR);
    }

    s.Thread = CreateThread(NULL, 0, worker, &s, 0, NULL);
    CHECK(s.Thread != NULL);
    if (s.Thread) {
        CHECK(waitForCallbacks(callbacks + 2));
        CHECK(enqueue(&s, &late) == MMSYSERR_NOTENABLED && !(late.dwFlags & WHDR_INQUEUE));
        s.Exit = TRUE;
        SetEvent(s.Wake);
        CHECK(WaitForSingleObject(s.Thread, 3000) == WAIT_OBJECT_0);
        CloseHandle(s.Thread);
        CHECK(s.Removed && !s.Head && !s.Packet[0].Busy);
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
    LibMain(NULL, DLL_PROCESS_ATTACH, NULL);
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

int main(void)
{
    byteTests();
#ifdef _WIN32
    transportTests();
#endif
    printf("%s: %u checks, %u failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
