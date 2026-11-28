/* AVSTEST.EXE, the raw KS capture client for design record 0050.
 * The x86 wire layouts and identifiers follow XP DDK 5.1.2600.1106
 * inc/crt/ks.h and inc/wxp/ksmedia.h. The relative NtCreateFile convention
 * is the one used by STRMTEST and WDMWAVE.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <stddef.h>
#include "wkrt.h"
#include "avstream_pattern.h"
#include "avstream_format.h"
#include "gate_video_client.h"

#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST\\Interfaces"
#define IOCTL_KS_PROPERTY CTL_CODE(0x2f, 0, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_READ_STREAM CTL_CODE(0x2f, 5, METHOD_NEITHER, FILE_READ_ACCESS)
#define STATUS_CANCELLED ((LONG)0xc0000120UL)
#define PROPERTY_GET 1
#define PROPERTY_SET 2
#define PIN_CINSTANCES 0
#define PIN_CTYPES 1
#define PIN_DATAFLOW 2
#define PIN_DATARANGES 3
#define PIN_DATAINTERSECTION 4
#define PIN_COMMUNICATION 7
#define DATAFLOW_OUT 2
#define COMMUNICATION_SINK 1
#define COMMUNICATION_SOURCE 2
#define COMMUNICATION_BOTH 3
#define CONNECTION_STATE 0
#define CONNECTION_FRAMING 3
#define CONNECTION_FRAMING_EX 6
#define TIME_VALID 0x10
#define DURATION_VALID 0x100
#define DATA_ATTRIBUTES 2
#define FRAMING_MUST_ALLOCATE 8
#define FRAMING_DEVICE_SPECIFIC 0x20
#define WAIT_MS 10000
#define UNPLUG_WAIT_MS 60000
#define CONTROL_BYTES 16384
#define MAX_RANGE_BYTES (1024UL * 1024)
#define MAX_FRAME (16UL * 1024 * 1024)
#define GUARD_BYTES 16
#define QUEUE_DEPTH 2

enum { KS_STOP, KS_ACQUIRE, KS_PAUSE, KS_RUN };

typedef struct { GUID Set; ULONG Id, Flags; } PROPERTY;
typedef struct { PROPERTY Property; ULONG PinId, Reserved; } PIN_PROPERTY;
typedef struct { ULONG Size, Count; } ITEM_LIST;
typedef struct {
    PROPERTY Interface, Medium;
    ULONG PinId;
    HANDLE PinToHandle;
    ULONG PriorityClass, PrioritySubClass;
} PIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID Major, Sub, Specifier; } DATA_FORMAT;
typedef struct { LONGLONG Time; ULONG Numerator, Denominator; } KS_TIME;
typedef struct {
    ULONG Size, TypeSpecificFlags;
    KS_TIME PresentationTime;
    LONGLONG Duration;
    ULONG FrameExtent, DataUsed;
    void *Data;
    ULONG OptionsFlags;
} STREAM_HEADER;
/* KS_FRAME_INFO in XP DDK inc/wxp/ksmedia.h. */
typedef struct {
    ULONG ExtendedHeaderSize, FrameFlags;
    LONGLONG PictureNumber, DropCount;
    HANDLE DirectDraw, Surface;
    RECT DrawRect;
    ULONG Reserved[4];
} FRAME_INFO;
typedef struct { STREAM_HEADER Header; FRAME_INFO Info; } FRAME_HEADER;
typedef struct { ULONG Min, Max, Step; } FRAME_RANGE;
typedef struct {
    GUID MemoryType, BusType;
    ULONG MemoryFlags, BusFlags, Flags, Frames, Alignment, Weight;
    FRAME_RANGE Physical, Logical;
    ULONG InPlaceWeight, NotInPlaceWeight;
} FRAMING_ITEM;
typedef struct { ULONG Count, Flags, Compression[3], Weight; FRAMING_ITEM Item[1]; } FRAMING;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } NT_STRING;
typedef struct { ULONG Length; HANDLE Root; NT_STRING *Name; ULONG Attributes; void *Security, *Qos; } NT_ATTRIBUTES;
typedef struct { LONG Status; ULONG Information; } NT_IO_STATUS;
typedef LONG (WINAPI *NT_CREATE_FILE)(PHANDLE, ACCESS_MASK, NT_ATTRIBUTES *, NT_IO_STATUS *,
                                      PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, void *, ULONG);

#define LAYOUT(name, condition) typedef char name[(condition) ? 1 : -1]
LAYOUT(pin_connect_x86, sizeof(PIN_CONNECT) == 64 && offsetof(PIN_CONNECT, PinToHandle) == 52);
LAYOUT(data_format_x86, sizeof(DATA_FORMAT) == 64);
LAYOUT(stream_header_x86, sizeof(STREAM_HEADER) == 48 && offsetof(STREAM_HEADER, Data) == 40);
LAYOUT(frame_header_x86, sizeof(FRAME_HEADER) == 112 && offsetof(FRAME_HEADER, Info) == 48);
LAYOUT(framing_x86, sizeof(FRAMING_ITEM) == 88 && offsetof(FRAMING, Item) == 24);
LAYOUT(nt_attributes_x86, sizeof(NT_ATTRIBUTES) == 24 && sizeof(NT_STRING) == 8 && sizeof(NT_IO_STATUS) == 8);
LAYOUT(bitmap_header_x86, sizeof(BITMAPINFOHEADER) == 40);

static const GUID pinSet = {0x8c134960,0x51ad,0x11cf,{0x87,0x8a,0x94,0xf8,1,0xc1,0,0}};
static const GUID connectionSet = {0x1d58c920,0xac9b,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}};
static const GUID standardInterface = {0x1a8766a0,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}};
static const GUID standardMedium = {0x4747b320,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}};
static const GUID captureCategory = {0x65e8773d,0x8f56,0x11d0,{0xa3,0xb9,0,0xa0,0xc9,0x22,0x31,0x96}};
static const GUID video = {AVS_VIDEO_GUID};
static const GUID videoInfo = {AVS_VIDEOINFO_GUID};
static const GUID videoInfo2 = {0xf72a76a0,0xeb0a,0x11d0,{0xac,0xe4,0,0,0xc0,0xcc,0x16,0xba}};
static const GUID zeroGuid = {0};
static const GUID systemMemory = {0x091bb638,0x603f,0x11d1,{0xb0,0x67,0,0xa0,0xc9,6,0x28,2}};
static const GUID nonpagedMemory = {0x4a6d5fc4,0x7895,0x11d1,{0xb0,0x69,0,0xa0,0xc9,6,0x28,2}};
static const WCHAR pinName[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";

typedef union { LONGLONG Align; BYTE Bytes[CONTROL_BYTES]; } CONTROL_BUFFER;
typedef struct {
    const char *Driver, *Path, *Output, *UnplugReady;
    ULONG Frames, Pin, Range, Yuy2Width, Yuy2Height;
    BOOL Synthetic, Lifecycle, ExitActive, Camera, CameraMjpeg;
} OPTIONS;
typedef struct {
    HANDLE Filter, Pin;
    NT_CREATE_FILE CreateFile;
    DWORD NextInterface;
    char VideoPath[WK_GATE_NAME_CHARS];
} CAPTURE;
typedef struct {
    OVERLAPPED Ov;
    WK_VIDEO_READ_HANDLE Video;
    FRAME_HEADER Frame;
    BYTE *Data;
    ULONG HeaderBytes;
    BOOL Issued;
} READ;
typedef struct {
    BOOL (*Open)(CAPTURE *, const OPTIONS *);
    BOOL (*Connect)(CAPTURE *, ULONG, const DATA_FORMAT *);
    DWORD (*Control)(HANDLE, const void *, ULONG, void *, ULONG, DWORD *);
    BOOL (*Submit)(HANDLE, READ *);
    LONG (*Wait)(READ *, DWORD *);
    BOOL (*Close)(HANDLE);
    BOOL Gateway;
} TRANSPORT;

static CONTROL_BUFFER intersection, candidateFormat, format, framing;

static BOOL guidEqual(const GUID *a, const GUID *b)
{
    return !memcmp(a, b, sizeof(*a));
}

static BOOL regValue(HKEY key, const char *name, DWORD type, void *data, DWORD size)
{
    DWORD gotType, got = size;
    return !RegQueryValueExA(key, name, NULL, &gotType, data, &got) &&
        gotType == type && (type == REG_SZ ? got > 0 && ((char *)data)[got - 1] == 0 : got == size);
}

/* The guest reads its capture log off the floppy after a timeout. */
static void flushProgress(void)
{
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetFileType(output) == FILE_TYPE_DISK) FlushFileBuffers(output);
}

static BOOL ntOpen(CAPTURE *capture, const OPTIONS *options)
{
    HKEY list, entry;
    HMODULE ntdll = GetModuleHandleA("NTDLL.DLL");
    DWORD i, enabled;
    GUID category;
    char key[64], path[MAX_PATH], driver[64];
    const char *selected = options->Path;

    if (ntdll) capture->CreateFile = (NT_CREATE_FILE)GetProcAddress(ntdll, "NtCreateFile");
    if (!capture->CreateFile) {
        printf("FAIL NtCreateFile unavailable\n");
        return FALSE;
    }
    if (!selected) {
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, HOST_KEY, 0, KEY_READ, &list)) {
            printf("FAIL open WDMHOST Interfaces key\n");
            return FALSE;
        }
        for (i = capture->NextInterface; !RegEnumKeyA(list, i, key, sizeof(key)); ++i) {
            if (RegOpenKeyExA(list, key, 0, KEY_READ, &entry)) continue;
            if (regValue(entry, "Enabled", REG_DWORD, &enabled, sizeof(enabled)) && enabled &&
                regValue(entry, "CategoryGuid", REG_BINARY, &category, sizeof(category)) &&
                guidEqual(&category, &captureCategory) &&
                regValue(entry, "Path", REG_SZ, path, sizeof(path)) && path[0] &&
                regValue(entry, "Driver", REG_SZ, driver, sizeof(driver)) &&
                (!options->Driver || !stricmp(driver, options->Driver))) {
                printf("interface %s driver %s path %s\n", key, driver, path);
                selected = path;
            }
            RegCloseKey(entry);
            if (selected) {
                capture->NextInterface = i + 1;
                break;
            }
        }
        RegCloseKey(list);
    }
    if (!selected) {
        printf("no more matching enabled capture interfaces\n");
        return FALSE;
    }
    flushProgress();
    capture->Filter = CreateFileA(selected, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (capture->Filter == INVALID_HANDLE_VALUE) {
        printf("FAIL open %s error %lu\n", selected, GetLastError());
        capture->Filter = NULL;
    }
    return capture->Filter != NULL;
}

static BOOL ntConnect(CAPTURE *capture, ULONG id, const DATA_FORMAT *selected)
{
    /* Connection setup is serial and the runtime builds without stack probes. */
    static WCHAR name[(sizeof(pinName) + sizeof(PIN_CONNECT) + CONTROL_BYTES) / sizeof(WCHAR)];
    PIN_CONNECT connect;
    NT_STRING u;
    NT_ATTRIBUTES attributes;
    NT_IO_STATUS statusBlock;
    const ULONG prefix = sizeof(pinName) - sizeof(WCHAR);
    LONG status;

    memset(&connect, 0, sizeof(connect));
    connect.Interface.Set = standardInterface;
    connect.Medium.Set = standardMedium;
    connect.PinId = id;
    connect.PriorityClass = 0x40000000;
    connect.PrioritySubClass = 1;
    memcpy(name, pinName, prefix);
    memcpy((BYTE *)name + prefix, &connect, sizeof(connect));
    memcpy((BYTE *)name + prefix + sizeof(connect), selected, selected->FormatSize);
    u.Length = u.MaximumLength = (USHORT)(prefix + sizeof(connect) + ((selected->FormatSize + 1) & ~1UL));
    if (selected->FormatSize & 1) ((BYTE *)name)[u.Length - 1] = 0;
    u.Buffer = name;
    memset(&attributes, 0, sizeof(attributes));
    attributes.Length = sizeof(attributes);
    attributes.Root = capture->Filter;
    attributes.Name = &u;
    attributes.Attributes = 0x40; /* OBJ_CASE_INSENSITIVE */
    status = capture->CreateFile(&capture->Pin, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE,
                                 &attributes, &statusBlock, NULL, 0, 0, 1, 0, NULL, 0);
    if (status >= 0) return TRUE;
    printf("FAIL open pin %lu status %08lx\n", id, (ULONG)status);
    capture->Pin = NULL;
    return FALSE;
}

static void timedOut(const char *what)
{
    /* The kernel still owns the buffers. Let process teardown cancel I/O. */
    printf("AVSTEST: FAIL waiting for %s\n", what);
    flushProgress();
    ExitProcess(1);
}

static DWORD ntControl(HANDLE handle, const void *input, ULONG inBytes, void *output, ULONG outBytes, DWORD *got)
{
    OVERLAPPED ov;
    DWORD error;
    BOOL ok;

    *got = 0;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!ov.hEvent) return GetLastError();
    ok = DeviceIoControl(handle, IOCTL_KS_PROPERTY, (void *)input, inBytes, output, outBytes, got, &ov);
    error = ok ? 0 : GetLastError();
    if (error == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, WAIT_MS) != WAIT_OBJECT_0) timedOut("KS property");
        ok = GetOverlappedResult(handle, &ov, got, FALSE);
        error = ok ? 0 : GetLastError();
    }
    /* NT stores a KS size warning's Information in the I/O status block. */
    if (error == ERROR_MORE_DATA && ov.InternalHigh) *got = ov.InternalHigh;
    CloseHandle(ov.hEvent);
    return error;
}

static BOOL ntSubmit(HANDLE pin, READ *read)
{
    DWORD got, error;

    memset(&read->Ov, 0, sizeof(read->Ov));
    read->Ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!read->Ov.hEvent) {
        printf("FAIL create read event error %lu\n", GetLastError());
        return FALSE;
    }
    if (DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, &read->Frame, read->HeaderBytes, &got, &read->Ov) ||
        (error = GetLastError()) == ERROR_IO_PENDING) {
        read->Issued = TRUE;
        return TRUE;
    }
    printf("FAIL submit read error %lu header bytes %lu\n", error, read->HeaderBytes);
    CloseHandle(read->Ov.hEvent);
    return FALSE;
}

static LONG ntWait(READ *read, DWORD *got)
{
    LONG status;
    if (WaitForSingleObject(read->Ov.hEvent, WAIT_MS) != WAIT_OBJECT_0) timedOut("capture read");
    status = (LONG)read->Ov.Internal;
    *got = read->Ov.InternalHigh;
    CloseHandle(read->Ov.hEvent);
    read->Issued = FALSE;
    return status;
}

static BOOL ntClose(HANDLE handle)
{
    if (CloseHandle(handle)) return TRUE;
    printf("FAIL close handle error %lu\n", GetLastError());
    return FALSE;
}

static const TRANSPORT ntTransport = { ntOpen, ntConnect, ntControl, ntSubmit, ntWait, ntClose, FALSE };

static BOOL videoOpen(CAPTURE *capture, const OPTIONS *options)
{
    char path[WK_GATE_NAME_CHARS];
    while (WkVideoFind(&capture->NextInterface, options->Path, path)) {
        capture->Filter = WkVideoOpenFilter(path);
        if (capture->Filter != INVALID_HANDLE_VALUE) {
            strcpy(capture->VideoPath, path);
            printf("interface %s\n", path);
            return TRUE;
        }
        printf("FAIL open %s error %lu\n", path, GetLastError());
    }
    capture->Filter = NULL;
    printf("no more matching enabled WDMKIT capture interfaces\n");
    return FALSE;
}

static BOOL videoConnect(CAPTURE *capture, ULONG id, const DATA_FORMAT *selected)
{
    PIN_CONNECT connect;
    memset(&connect, 0, sizeof(connect));
    connect.Interface.Set = standardInterface;
    connect.Medium.Set = standardMedium;
    connect.PinId = id;
    connect.PriorityClass = 0x40000000;
    connect.PrioritySubClass = 1;
    capture->Pin = WkVideoOpenPin(capture->Filter, &connect, sizeof(connect), selected, selected->FormatSize);
    if (capture->Pin != INVALID_HANDLE_VALUE) return TRUE;
    printf("FAIL open pin %lu error %lu\n", id, GetLastError());
    capture->Pin = NULL;
    return FALSE;
}

static BOOL videoSubmit(HANDLE pin, READ *read)
{
    DWORD error = WkVideoSubmit(pin, &read->Video, 0, 1, &read->Frame.Header.FrameExtent);
    if (error) printf("FAIL submit read error %lu\n", error);
    return read->Issued = !error;
}

static LONG videoWait(READ *read, DWORD *got)
{
    DWORD error = WkVideoFinish(&read->Video, WAIT_MS, 0, 1, &read->Frame.Header, got);
    if (error == ERROR_TIMEOUT) {
        WkVideoCancel(&read->Video);
        WkVideoRelease(&read->Video, FALSE);
        printf("FAIL WDMKIT capture read timed out\n");
    }
    read->Issued = FALSE;
    return WkVideoStatus(error);
}

static const TRANSPORT win95Transport = {
    videoOpen, videoConnect, WkVideoProperty, videoSubmit, videoWait, WkVideoClose, TRUE
};

static DWORD pinQuery(const TRANSPORT *transport, HANDLE filter, ULONG id, ULONG pin,
                      void *output, ULONG bytes, DWORD *got)
{
    PIN_PROPERTY p;
    memset(&p, 0, sizeof(p));
    p.Property.Set = pinSet;
    p.Property.Id = id;
    p.Property.Flags = PROPERTY_GET;
    p.PinId = pin;
    return transport->Control(filter, &p, id == PIN_CTYPES ? sizeof(PROPERTY) : sizeof(p), output, bytes, got);
}

static BOOL pinValue(const TRANSPORT *transport, HANDLE filter, ULONG id, ULONG pin, ULONG *value)
{
    DWORD got;
    DWORD error = pinQuery(transport, filter, id, pin, value, sizeof(*value), &got);
    if (!error && got == sizeof(*value)) return TRUE;
    printf("FAIL pin property %lu on pin %lu error %lu bytes %lu\n", id, pin, error, got);
    return FALSE;
}

static BOOL setState(const TRANSPORT *transport, HANDLE pin, ULONG state)
{
    PROPERTY p;
    DWORD got, error;
    p.Set = connectionSet;
    p.Id = CONNECTION_STATE;
    p.Flags = PROPERTY_SET;
    printf("setting state %lu\n", state);
    flushProgress();
    error = transport->Control(pin, &p, sizeof(p), &state, sizeof(state), &got);
    if (!error) return TRUE;
    printf("FAIL set state %lu error %lu\n", state, error);
    return FALSE;
}

static BOOL tryFormat(const TRANSPORT *transport, HANDLE filter, ULONG pin, const DATA_FORMAT *range)
{
    PIN_PROPERTY *p = (PIN_PROPERTY *)intersection.Bytes;
    ITEM_LIST *list = (ITEM_LIST *)(p + 1);
    DATA_FORMAT *selected = (DATA_FORMAT *)candidateFormat.Bytes;
    DWORD got, error;
    if (range->FormatSize > sizeof(intersection.Bytes) - sizeof(*p) - sizeof(*list)) return FALSE;

    memset(p, 0, sizeof(*p));
    p->Property.Set = pinSet;
    p->Property.Id = PIN_DATAINTERSECTION;
    p->Property.Flags = PROPERTY_GET;
    p->PinId = pin;
    list->Count = 1;
    list->Size = sizeof(*list) + range->FormatSize;
    memcpy(list + 1, range, range->FormatSize);
    memset(selected, 0, sizeof(*selected));
    error = transport->Control(filter, p, sizeof(*p) + list->Size, selected, sizeof(format.Bytes), &got);
    if (!error && got >= sizeof(*selected) && got <= sizeof(format.Bytes) &&
        got == selected->FormatSize && !(selected->Flags & DATA_ATTRIBUTES) &&
        guidEqual(&selected->Major, &range->Major) && guidEqual(&selected->Specifier, &range->Specifier) &&
        (guidEqual(&range->Sub, &zeroGuid) || guidEqual(&range->Sub, &selected->Sub))) return TRUE;
    printf("intersection pin %lu error %lu bytes %lu\n", pin, error, got);
    return FALSE;
}

static const BITMAPINFOHEADER *videoBitmap(const DATA_FORMAT *selected)
{
    ULONG offset;
    const BITMAPINFOHEADER *bitmap;
    /* Format + VIDEOINFO or VIDEOINFO2 up to the embedded bitmap header. */
    offset = sizeof(*selected) + (guidEqual(&selected->Specifier, &videoInfo) ? 48 : 72);
    if (selected->FormatSize < offset + sizeof(*bitmap)) return 0;
    bitmap = (const BITMAPINFOHEADER *)((const BYTE *)selected + offset);
    if (bitmap->biSize < sizeof(*bitmap) || bitmap->biSize > selected->FormatSize - offset ||
        bitmap->biWidth <= 0 || !bitmap->biHeight || bitmap->biPlanes != 1) return 0;
    return bitmap;
}

static ULONG videoExtent(const DATA_FORMAT *selected, const BITMAPINFOHEADER *bitmap,
                         const OPTIONS *options, ULONG *fixed, ULONG *pixels)
{
    ULONG extent, stride, width = bitmap->biWidth;
    ULONG height = bitmap->biHeight > 0 ? (ULONG)bitmap->biHeight : 0UL - (ULONG)bitmap->biHeight;
    if (options->Yuy2Width &&
        !AvsMatchesYuy2(bitmap->biCompression, bitmap->biWidth, bitmap->biHeight,
                       (LONG)options->Yuy2Width, (LONG)options->Yuy2Height)) return 0;
    *fixed = selected->SampleSize;
    extent = bitmap->biSizeImage > *fixed ? bitmap->biSizeImage : *fixed;
    if (options->Camera) {
        GUID subtype = video;
        subtype.Data1 = bitmap->biCompression;
        if (!guidEqual(&selected->Sub, &subtype) || height > MAX_FRAME / width) return 0;
        *pixels = width * height;
        switch (bitmap->biCompression) {
        case AVS_FOURCC_YUY2:
            if (bitmap->biBitCount != 16 || (width & 1) || *pixels > MAX_FRAME / 2) return 0;
            *fixed = *pixels * 2;
            if (extent < *fixed) extent = *fixed;
            break;
        case AVS_FOURCC_MJPG:
            *fixed = 0; /* Compressed frames can differ in length. */
            break;
        default:
            return 0;
        }
    }
    if (!extent && bitmap->biCompression == BI_RGB && bitmap->biBitCount &&
        (ULONG)bitmap->biWidth <= (~0UL - 31) / bitmap->biBitCount) {
        stride = (((ULONG)bitmap->biWidth * bitmap->biBitCount + 31) / 32) * 4;
        if (height <= MAX_FRAME / stride) *fixed = extent = stride * height;
    }
    return extent <= MAX_FRAME ? extent : 0;
}

static ITEM_LIST *readRanges(const TRANSPORT *transport, HANDLE filter, ULONG pin)
{
    ITEM_LIST *list = NULL;
    DWORD got, error, bytes = 0;
    for (;;) {
        error = pinQuery(transport, filter, PIN_DATARANGES, pin, list, bytes, &got);
        if (!error && list && got >= sizeof(*list) && got <= bytes) {
            if (list->Size == got) return list;
            if (got == sizeof(*list) && list->Size > bytes) {
                got = list->Size;
                error = ERROR_MORE_DATA;
            }
        }
        if (list) VirtualFree(list, 0, MEM_RELEASE);
        if ((error != ERROR_MORE_DATA && error != ERROR_INSUFFICIENT_BUFFER) ||
            bytes == MAX_RANGE_BYTES) break;
        /* Older handlers can report a short buffer without giving its size. */
        if (got > bytes && got >= sizeof(*list)) bytes = got;
        else if (!bytes) bytes = sizeof(*list);
        else if (bytes < CONTROL_BYTES) bytes = CONTROL_BYTES;
        else bytes = bytes > MAX_RANGE_BYTES / 2 ? MAX_RANGE_BYTES : bytes * 2;
        if (bytes > MAX_RANGE_BYTES) break;
        list = VirtualAlloc(NULL, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!list) {
            error = GetLastError();
            break;
        }
    }
    printf("FAIL ranges on pin %lu error %lu bytes %lu\n", pin, error, got);
    return NULL;
}

static BOOL rangeStride(const DATA_FORMAT *range, ULONG remaining, BOOL last, ULONG *stride)
{
    if (remaining < sizeof(*range) || range->FormatSize < sizeof(*range) || range->FormatSize > remaining)
        return FALSE;
    *stride = (range->FormatSize + 7) & ~7UL;
    if (last && range->FormatSize == remaining) *stride = remaining;
    return *stride <= remaining;
}

static BOOL negotiate(const TRANSPORT *transport, HANDLE filter, const OPTIONS *options,
                      ULONG *pin, ULONG *extent, ULONG *fixed)
{
    ULONG count, i, j, flow, communication, remaining, stride, bestPixels = 0, bestCompression = 0, bestRange = 0;
    const DATA_FORMAT *candidate = (const DATA_FORMAT *)candidateFormat.Bytes;
    const DATA_FORMAT *selected = (const DATA_FORMAT *)format.Bytes;
    const BITMAPINFOHEADER *bitmap;

    if (!pinValue(transport, filter, PIN_CTYPES, 0, &count) || count > 256) return FALSE;
    *extent = 0;
    for (i = 0; i < count; ++i) {
        ITEM_LIST *list;
        const DATA_FORMAT *range;
        ULONG rangeCount;
        if (!pinValue(transport, filter, PIN_DATAFLOW, i, &flow) ||
            !pinValue(transport, filter, PIN_COMMUNICATION, i, &communication)) continue;
        if (flow != DATAFLOW_OUT || (communication != COMMUNICATION_SINK &&
            communication != COMMUNICATION_SOURCE && communication != COMMUNICATION_BOTH))
            continue;
        printf("capture pin %lu\n", i);
        list = readRanges(transport, filter, i);
        if (!list) return FALSE;
        rangeCount = list->Count;
        printf("  ranges %lu bytes %lu\n", rangeCount, list->Size);
        remaining = list->Size - sizeof(*list);
        range = (const DATA_FORMAT *)(list + 1);
        for (j = 0; j < rangeCount; ++j) {
            if (!rangeStride(range, remaining, j + 1 == rangeCount, &stride)) break;
            printf("  format %lu major %08lx subtype %08lx specifier %08lx bytes %lu\n",
                   j, range->Major.Data1, range->Sub.Data1, range->Specifier.Data1, range->FormatSize);
            if ((!*extent || options->Camera) && (options->Pin == ~0UL || options->Pin == i) &&
                (options->Range == ~0UL || options->Range == j) && !(range->Flags & DATA_ATTRIBUTES) &&
                guidEqual(&range->Major, &video) &&
                (guidEqual(&range->Specifier, &videoInfo) ||
                 (!transport->Gateway && guidEqual(&range->Specifier, &videoInfo2))) &&
                tryFormat(transport, filter, i, range) && (bitmap = videoBitmap(candidate)) != NULL) {
                ULONG oneFixed, pixels = 0, oneExtent = videoExtent(candidate, bitmap, options, &oneFixed, &pixels);
                if (oneExtent && (!options->Camera ||
                    AvsPreferCameraFormat(bitmap->biCompression, pixels, bestCompression, bestPixels,
                                          options->CameraMjpeg))) {
                    *pin = i;
                    *extent = oneExtent;
                    *fixed = oneFixed;
                    bestPixels = pixels;
                    bestCompression = bitmap->biCompression;
                    bestRange = j;
                    memcpy(format.Bytes, candidate, candidate->FormatSize);
                }
            }
            remaining -= stride;
            range = (const DATA_FORMAT *)((const BYTE *)range + stride);
        }
        VirtualFree(list, 0, MEM_RELEASE);
        if (remaining || j != rangeCount) return FALSE;
    }
    if (!*extent) return FALSE;
    bitmap = videoBitmap(selected);
    printf("video %ld x %ld bits %u compression %08lx sample %lu image %lu\n",
           bitmap->biWidth, bitmap->biHeight, (unsigned)bitmap->biBitCount,
           bitmap->biCompression, options->Camera ? selected->SampleSize : *fixed, bitmap->biSizeImage);
    printf("selected pin %lu format %lu\n", *pin, bestRange);
    return TRUE;
}

static BOOL fitsRange(const FRAME_RANGE *range, ULONG size)
{
    return size >= range->Min && size <= range->Max && (!range->Step || !((size - range->Min) % range->Step));
}

static ULONG requestFraming(const TRANSPORT *transport, HANDLE pin, ULONG *extent)
{
    PROPERTY p;
    FRAMING *fr = (FRAMING *)framing.Bytes;
    DWORD got, error;
    ULONG i, size, depth = 0, best = 0;
    p.Set = connectionSet;
    p.Id = transport->Gateway ? CONNECTION_FRAMING : CONNECTION_FRAMING_EX;
    p.Flags = PROPERTY_GET;
    if (transport->Gateway) {
        /* Windows 2000 DDK ks.h, KSALLOCATOR_FRAMING. */
        ULONG basic[6];
        error = transport->Control(pin, &p, sizeof(p), basic, sizeof(basic), &got);
        if (error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION || error == ERROR_GEN_FAILURE)
            return QUEUE_DEPTH;
        if (error || got != sizeof(basic) || !basic[2] || !basic[3] || basic[3] > WK_GATE_VIDEO_MAX_FRAME ||
            basic[1] != 0 || (basic[0] & (FRAMING_MUST_ALLOCATE | FRAMING_DEVICE_SPECIFIC))) {
            printf("FAIL basic allocator framing error %lu bytes %lu\n", error, got);
            return 0;
        }
        if (*extent < basic[3]) *extent = basic[3];
        return basic[2] < QUEUE_DEPTH ? basic[2] : QUEUE_DEPTH;
    }
    error = transport->Control(pin, &p, sizeof(p), fr, sizeof(framing.Bytes), &got);
    if (error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_FOUND) {
        printf("allocator framing unavailable (error %lu), using negotiated extent\n", error);
        return QUEUE_DEPTH;
    }
    if (error || got < offsetof(FRAMING, Item) || got > sizeof(framing.Bytes) || !fr->Count ||
        fr->Count > (got - offsetof(FRAMING, Item)) / sizeof(FRAMING_ITEM) ||
        got != offsetof(FRAMING, Item) + fr->Count * sizeof(FRAMING_ITEM)) {
        printf("FAIL allocator framing error %lu bytes %lu\n", error, got);
        return 0;
    }
    for (i = 0; i < fr->Count; ++i) {
        const FRAMING_ITEM *item = &fr->Item[i];
        if ((!guidEqual(&item->MemoryType, &zeroGuid) && !guidEqual(&item->MemoryType, &systemMemory) &&
             !guidEqual(&item->MemoryType, &nonpagedMemory)) || !guidEqual(&item->BusType, &zeroGuid) ||
            !item->Frames || item->Alignment >= 4096 || (item->Alignment & (item->Alignment + 1)) ||
            (item->Flags & (FRAMING_MUST_ALLOCATE | FRAMING_DEVICE_SPECIFIC))) continue;
        size = *extent;
        if (size < item->Physical.Min) size = item->Physical.Min;
        if (size < item->Logical.Min) size = item->Logical.Min;
        if (item->Physical.Step && (size - item->Physical.Min) % item->Physical.Step) {
            ULONG step = item->Physical.Step - (size - item->Physical.Min) % item->Physical.Step;
            if (size > MAX_FRAME || step > MAX_FRAME - size) continue;
            size += step;
        }
        if (size > MAX_FRAME || !fitsRange(&item->Physical, size) ||
            ((item->Logical.Min || item->Logical.Max) && !fitsRange(&item->Logical, size))) continue;
        if (!best || size < best) {
            best = size;
            depth = item->Frames < QUEUE_DEPTH ? item->Frames : QUEUE_DEPTH;
        }
    }
    if (depth) {
        *extent = best;
        printf("allocator framing items %lu extent %lu queue %lu\n", fr->Count, best, depth);
    } else printf("FAIL no usable system-memory framing for extent %lu\n", *extent);
    return depth;
}

static BOOL submit(const TRANSPORT *transport, HANDLE pin, READ *read, ULONG extent)
{
    STREAM_HEADER *h = &read->Frame.Header;
    memset(&read->Frame, 0, sizeof(read->Frame));
    memset(read->Data + extent, 0xa5, GUARD_BYTES);
    h->Size = read->HeaderBytes;
    h->FrameExtent = extent;
    h->Data = read->Data;
    if (read->HeaderBytes == sizeof(read->Frame)) {
        h->PresentationTime.Numerator = h->PresentationTime.Denominator = 1;
        read->Frame.Info.ExtendedHeaderSize = sizeof(read->Frame.Info);
    }
    return transport->Submit(pin, read);
}

static BOOL checkFrame(const TRANSPORT *transport, READ *read, ULONG extent, ULONG fixed,
                       ULONG frame, LONGLONG expectedTime, ULONG *checksum)
{
    DWORD got;
    LONG status = transport->Wait(read, &got);
    const STREAM_HEADER *h = &read->Frame.Header;
    ULARGE_INTEGER time;
    ULONG i;

    if (status != 0 || got != read->HeaderBytes || h->Size != read->HeaderBytes || h->Data != read->Data ||
        h->FrameExtent != extent || !h->DataUsed || h->DataUsed > extent ||
        (fixed && h->DataUsed != fixed) ||
        ((h->OptionsFlags & TIME_VALID) && (!h->PresentationTime.Numerator || !h->PresentationTime.Denominator))) {
        printf("FAIL frame %lu status %08lx header bytes %lu size %lu extent %lu used %lu\n",
               frame, (ULONG)status, got, h->Size, h->FrameExtent, h->DataUsed);
        return FALSE;
    }
    for (i = 0; i < GUARD_BYTES; ++i)
        if (read->Data[extent + i] != 0xa5) {
            printf("FAIL frame %lu wrote beyond extent\n", frame);
            return FALSE;
        }
    if (expectedTime) {
        if (h->DataUsed != AVS_VIDEO_BYTES ||
            (h->OptionsFlags & (TIME_VALID | DURATION_VALID)) != (TIME_VALID | DURATION_VALID) ||
            h->PresentationTime.Time != expectedTime ||
            h->PresentationTime.Numerator != 1 || h->PresentationTime.Denominator != 1 ||
            h->Duration != AVS_VIDEO_INTERVAL) {
            printf("FAIL synthetic frame %lu size or counter\n", frame);
            return FALSE;
        }
        for (i = 0; i < h->DataUsed; ++i)
            if (read->Data[i] != AVS_VIDEO_BYTE(frame, i)) {
                printf("FAIL synthetic frame %lu offset %lu\n", frame, i);
                return FALSE;
            }
    }
    *checksum = 2166136261UL;
    for (i = 0; i < h->DataUsed; ++i) *checksum = (*checksum ^ read->Data[i]) * 16777619UL;
    printf("frame %lu bytes %lu checksum %08lx", frame, h->DataUsed, *checksum);
    if (h->OptionsFlags & TIME_VALID) {
        time.QuadPart = h->PresentationTime.Time;
        printf(" time %08lx%08lx (100 ns, scale %lu/%lu)", time.HighPart, time.LowPart,
               h->PresentationTime.Numerator, h->PresentationTime.Denominator);
    }
    printf("\n");
    flushProgress();
    return TRUE;
}

static BOOL saveFrame(const char *path, const READ *read)
{
    const DATA_FORMAT *selected = (const DATA_FORMAT *)format.Bytes;
    DWORD got;
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    BOOL ok;
    if (file == INVALID_HANDLE_VALUE) {
        printf("FAIL create %s error %lu\n", path, GetLastError());
        return FALSE;
    }
    ok = WriteFile(file, selected, selected->FormatSize, &got, NULL) && got == selected->FormatSize &&
        WriteFile(file, read->Data, read->Frame.Header.DataUsed, &got, NULL) && got == read->Frame.Header.DataUsed;
    if (!CloseHandle(file)) ok = FALSE;
    if (!ok) printf("FAIL save frame to %s\n", path);
    return ok;
}

typedef struct {
    const TRANSPORT *Transport;
    HANDLE Pin, Ready, Release;
    READ *Read;
    ULONG Extent;
} READ_THREAD;

static DWORD WINAPI issueRead(void *context)
{
    READ_THREAD *worker = context;
    submit(worker->Transport, worker->Pin, worker->Read, worker->Extent);
    SetEvent(worker->Ready);
    WaitForSingleObject(worker->Release, INFINITE);
    /* NT cancels asynchronous I/O issued by the exiting thread. */
    return 0;
}

static BOOL drainCancelled(const TRANSPORT *transport, READ *read)
{
    DWORD got;
    LONG status = transport->Wait(read, &got);
    if (status == STATUS_CANCELLED && got == 0) return TRUE;
    printf("FAIL expected cancellation, status %08lx bytes %lu\n", (ULONG)status, got);
    return FALSE;
}

static BOOL unplugWithRead(const TRANSPORT *transport, HANDLE pin, READ *read,
                           ULONG extent, const char *readyPath)
{
    static const char ready[] = "AVSTEST read pending in ACQUIRE\r\n";
    HANDLE marker;
    DWORD got;
    BOOL written;
    if (!submit(transport, pin, read, extent) ||
        WaitForSingleObject(read->Ov.hEvent, 0) != WAIT_TIMEOUT) {
        printf("FAIL unplug test requires a held read in ACQUIRE\n");
        return FALSE;
    }
    marker = CreateFileA(readyPath, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, NULL);
    if (marker == INVALID_HANDLE_VALUE) {
        printf("FAIL create unplug marker error %lu\n", GetLastError());
        return FALSE;
    }
    written = WriteFile(marker, ready, sizeof(ready) - 1, &got, NULL) && got == sizeof(ready) - 1;
    if (!CloseHandle(marker) || !written) {
        printf("FAIL write unplug marker\n");
        return FALSE;
    }
    if (WaitForSingleObject(read->Ov.hEvent, UNPLUG_WAIT_MS) != WAIT_OBJECT_0) timedOut("USB removal");
    if (!drainCancelled(transport, read)) return FALSE;
    printf("PASS pending read cancelled on removal: status c0000120 bytes 0\n");
    return TRUE;
}

static BOOL videoLifecycle(const TRANSPORT *transport, CAPTURE *capture, READ *read, ULONG pin, ULONG extent)
{
    READ other;
    WK_GATE_WAIT_OUT metadata;
    ULONG checksum, counts[2], attempt;
    DWORD got;
    BOOL ok;
    memset(&other, 0, sizeof(other));
    /* Neither held read publishes a frame, so it can use the same destination. */
    other.Data = read->Data;
    other.HeaderBytes = read->HeaderBytes;
    if (!setState(transport, capture->Pin, KS_PAUSE) || !setState(transport, capture->Pin, KS_ACQUIRE) ||
        !submit(transport, capture->Pin, read, extent) || !submit(transport, capture->Pin, &other, extent))
        return FALSE;
    Sleep(200);
    ok = WkVideoPoll(&read->Video, 0, 1, &metadata) == ERROR_TIMEOUT &&
         WkVideoPoll(&other.Video, 0, 1, &metadata) == ERROR_TIMEOUT &&
         !WkVideoCancel(&read->Video) && drainCancelled(transport, read) &&
         WkVideoPoll(&other.Video, 0, 1, &metadata) == ERROR_TIMEOUT;
    if (ok) printf("PASS targeted cancellation with two WDMKIT reads held\n");
    if (!setState(transport, capture->Pin, KS_STOP) || !drainCancelled(transport, &other)) ok = FALSE;
    if (!ok) {
        if (other.Video.Handle) WkVideoRelease(&other.Video, FALSE);
        return FALSE;
    }
    if (!setState(transport, capture->Pin, KS_ACQUIRE) || !setState(transport, capture->Pin, KS_PAUSE) ||
        !setState(transport, capture->Pin, KS_RUN) || !submit(transport, capture->Pin, read, extent) ||
        !checkFrame(transport, read, extent, 0, 1, 0, &checksum)) return FALSE;
    printf("PASS read after STOP and restart\n");
    if (!transport->Close(capture->Pin)) return FALSE;
    capture->Pin = NULL;
    capture->Filter = WkVideoOpenFilter(capture->VideoPath);
    if (capture->Filter == INVALID_HANDLE_VALUE) {
        capture->Filter = NULL;
        return FALSE;
    }
    for (attempt = 0; attempt < 100; ++attempt) {
        if (!pinQuery(transport, capture->Filter, PIN_CINSTANCES, pin, counts, sizeof(counts), &got) &&
            got == sizeof(counts) && counts[0] && !counts[1] &&
            transport->Connect(capture, pin, (const DATA_FORMAT *)format.Bytes)) {
            printf("PASS pin instance count recovered after filter-before-pin close\n");
            return TRUE;
        }
        Sleep(20);
    }
    return FALSE;
}

static BOOL videoExitWithWait(const READ *read)
{
    WK_VIDEO_WAIT_CALL call;
    HANDLE waiter;
    DWORD id;
    call.Read = read->Video;
    call.Count = 1;
    call.Entered = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!call.Entered) return FALSE;
    waiter = CreateThread(NULL, 0, WkVideoWaitThread, &call, 0, &id);
    if (waiter && WaitForSingleObject(call.Entered, WAIT_MS) == WAIT_OBJECT_0 &&
        WaitForSingleObject(waiter, 200) == WAIT_TIMEOUT) {
        printf("AVSTEST: exiting with WAIT blocked and pin and filter open\n");
        ExitProcess(0);
    }
    if (waiter) {
        WkVideoCancel(&call.Read);
        WaitForSingleObject(waiter, INFINITE);
        CloseHandle(waiter);
    }
    CloseHandle(call.Entered);
    return FALSE;
}

static BOOL lifecycle(const TRANSPORT *transport, CAPTURE *capture, READ *read, ULONG extent, ULONG fixed)
{
    READ_THREAD worker;
    HANDLE thread;
    DWORD id;
    BOOL ok = FALSE, pending;
    unsigned test;

    worker.Transport = transport;
    worker.Pin = capture->Pin;
    worker.Read = read;
    worker.Extent = extent;
    for (test = 0; test < 3; ++test) {
        if (!setState(transport, capture->Pin, KS_PAUSE) ||
            !setState(transport, capture->Pin, KS_ACQUIRE)) return FALSE;
        worker.Ready = CreateEventA(NULL, TRUE, FALSE, NULL);
        worker.Release = CreateEventA(NULL, TRUE, FALSE, NULL);
        thread = worker.Ready && worker.Release ? CreateThread(NULL, 0, issueRead, &worker, 0, &id) : NULL;
        if (thread) {
            if (WaitForSingleObject(worker.Ready, WAIT_MS) != WAIT_OBJECT_0) timedOut("read submission");
            pending = read->Issued && WaitForSingleObject(read->Ov.hEvent, 0) == WAIT_TIMEOUT;
            if (pending && test == 1) {
                ok = setState(transport, capture->Pin, KS_STOP);
                if (ok) ok = drainCancelled(transport, read);
            } else if (pending && test == 2) {
                ok = transport->Close(capture->Pin);
                if (ok) {
                    capture->Pin = NULL;
                    ok = drainCancelled(transport, read);
                }
            } else ok = pending;
            SetEvent(worker.Release);
            if (WaitForSingleObject(thread, WAIT_MS) != WAIT_OBJECT_0) timedOut("read thread exit");
            CloseHandle(thread);
            if (read->Issued && !drainCancelled(transport, read)) ok = FALSE;
            if (!pending) printf("FAIL lifecycle read was not held in ACQUIRE\n");
        } else {
            printf("FAIL start read thread error %lu\n", GetLastError());
            ok = FALSE;
        }
        if (worker.Release) CloseHandle(worker.Release);
        if (worker.Ready) CloseHandle(worker.Ready);
        if (!ok) return FALSE;
        printf("PASS %s\n", test == 0 ? "cancel on issuing thread exit" :
               test == 1 ? "STOP with another thread's read pending" : "close from another thread");
        if (test == 1) {
            ULONG checksum;
            if (!setState(transport, capture->Pin, KS_ACQUIRE) ||
                !submit(transport, capture->Pin, read, extent) ||
                !setState(transport, capture->Pin, KS_PAUSE) || !setState(transport, capture->Pin, KS_RUN) ||
                !checkFrame(transport, read, extent, fixed, 1, 0, &checksum)) return FALSE;
            printf("PASS read after restart\n");
        }
    }
    return TRUE;
}

typedef struct {
    const TRANSPORT *Transport;
    HANDLE Filter, Entered;
    BOOL Closed;
} FILTER_CLOSE;

static DWORD WINAPI closeFilter(void *context)
{
    FILTER_CLOSE *close = context;
    SetEvent(close->Entered);
    close->Closed = close->Transport->Close(close->Filter);
    return 0;
}

static BOOL captureFrames(const TRANSPORT *transport, const OPTIONS *options, ULONG *done)
{
    CAPTURE capture;
    FILTER_CLOSE filterClose;
    HANDLE closer = NULL;
    READ reads[QUEUE_DEPTH];
    ULONG pin, extent, fixed, depth, headerBytes, i, queued, checksum, previous = 0, changes = 0;
    LONGLONG expectedTime = 0;
    BOOL ok = FALSE;
    DWORD got, closerId;

    memset(&capture, 0, sizeof(capture));
    memset(&filterClose, 0, sizeof(filterClose));
    memset(reads, 0, sizeof(reads));
    for (;;) {
        if (!transport->Open(&capture, options)) return FALSE;
        if (negotiate(transport, capture.Filter, options, &pin, &extent, &fixed)) break;
        printf("no usable video format or invalid pin ranges on this interface\n");
        if (options->Path) goto finish;
        if (!transport->Close(capture.Filter)) return FALSE;
        capture.Filter = NULL;
    }
    flushProgress();
    if (!transport->Connect(&capture, pin, (const DATA_FORMAT *)format.Bytes)) goto finish;
    depth = requestFraming(transport, capture.Pin, &extent);
    if (!depth) goto finish;
    headerBytes = options->Synthetic || transport->Gateway ? sizeof(STREAM_HEADER) : sizeof(FRAME_HEADER);
    /* The host charges four pages and the header in addition to each frame. */
    if (transport->Gateway && extent > WK_GATE_VIDEO_MAX_FRAME) goto finish;
    if (extent > MAX_FRAME - 4 * 4096 - headerBytes) depth = 1;
    if (depth > options->Frames) depth = options->Frames;
    for (i = 0; i < depth; ++i) {
        reads[i].HeaderBytes = headerBytes;
        reads[i].Data = VirtualAlloc(NULL, extent + GUARD_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!reads[i].Data) {
            printf("FAIL allocate frame error %lu\n", GetLastError());
            goto finish;
        }
    }
    if (options->Lifecycle) {
        /* A filter's final dispatch can wait for the child pin to close. */
        filterClose.Transport = transport;
        filterClose.Filter = capture.Filter;
        filterClose.Entered = CreateEventA(NULL, TRUE, FALSE, NULL);
        if (filterClose.Entered) closer = CreateThread(NULL, 0, closeFilter, &filterClose, 0, &closerId);
        if (!closer) {
            printf("FAIL start filter close thread error %lu\n", GetLastError());
            goto finish;
        }
        capture.Filter = NULL;
        if (WaitForSingleObject(filterClose.Entered, WAIT_MS) != WAIT_OBJECT_0) timedOut("filter close start");
        if (transport->Gateway) {
            if (WaitForSingleObject(closer, WAIT_MS) != WAIT_OBJECT_0) timedOut("WDMKIT filter close");
            if (!filterClose.Closed) goto finish;
        }
        printf("filter close started before capture on its pin\n");
    }
    if (!setState(transport, capture.Pin, KS_ACQUIRE)) goto finish;
    if (options->UnplugReady) {
        ok = unplugWithRead(transport, capture.Pin, &reads[0], extent, options->UnplugReady);
        goto finish;
    }
    if (options->ExitActive) {
        if (!submit(transport, capture.Pin, &reads[0], extent)) goto finish;
        if (transport->Gateway) {
            videoExitWithWait(&reads[0]);
            printf("FAIL WDMKIT exit test requires a blocked WAIT\n");
            goto finish;
        }
        if (WaitForSingleObject(reads[0].Ov.hEvent, 0) != WAIT_TIMEOUT) {
            printf("FAIL exit test requires a held read in ACQUIRE\n");
            goto finish;
        }
        printf("AVSTEST: PASS read pending at process exit\n");
        ExitProcess(0);
    }
    /* Make buffers available to a minidriver that starts processing on a state transition. */
    printf("queueing %lu capture reads in ACQUIRE\n", depth);
    flushProgress();
    for (queued = 0; queued < depth; ++queued)
        if (!submit(transport, capture.Pin, &reads[queued], extent)) goto finish;
    if (!setState(transport, capture.Pin, KS_PAUSE) || !setState(transport, capture.Pin, KS_RUN)) goto finish;
    printf("waiting for first capture read\n");
    flushProgress();
    while (*done < options->Frames) {
        READ *read = &reads[*done % depth];
        if (options->Synthetic) expectedTime += AVS_VIDEO_INTERVAL;
        if (!checkFrame(transport, read, extent, fixed, *done + 1, expectedTime, &checksum)) goto finish;
        if (*done && checksum != previous) ++changes;
        previous = checksum;
        ++*done;
        if (*done == 1 && options->Output && !saveFrame(options->Output, read)) goto finish;
        if (queued < options->Frames) {
            if (!submit(transport, capture.Pin, read, extent)) goto finish;
            ++queued;
        }
    }
    printf("payload changed between %lu consecutive frame pairs\n", changes);
    if (options->Camera && !changes) {
        printf("FAIL unchanged camera payload\n");
        goto finish;
    }
    ok = !options->Lifecycle || (transport->Gateway ?
        videoLifecycle(transport, &capture, &reads[0], pin, extent) :
        lifecycle(transport, &capture, &reads[0], extent, fixed));

finish:
    if (capture.Pin) {
        if (ok && !options->UnplugReady && (!setState(transport, capture.Pin, KS_PAUSE) ||
                   !setState(transport, capture.Pin, KS_ACQUIRE) ||
                   !setState(transport, capture.Pin, KS_STOP))) ok = FALSE;
        printf("closing capture pin\n");
        flushProgress();
        if (!transport->Close(capture.Pin)) ok = FALSE;
    }
    if (capture.Filter && !transport->Close(capture.Filter)) ok = FALSE;
    for (i = 0; i < QUEUE_DEPTH; ++i) {
        if (reads[i].Issued) transport->Wait(&reads[i], &got);
        if (reads[i].Data) VirtualFree(reads[i].Data, 0, MEM_RELEASE);
    }
    if (closer) {
        if (WaitForSingleObject(closer, WAIT_MS) != WAIT_OBJECT_0) timedOut("filter close completion");
        CloseHandle(closer);
        if (!filterClose.Closed) ok = FALSE;
    }
    if (filterClose.Entered) CloseHandle(filterClose.Entered);
    return ok;
}

static BOOL number(const char *arg, ULONG min, ULONG max, ULONG *value)
{
    ULONG n = 0, digit;
    if (!*arg) return FALSE;
    for (; *arg; ++arg) {
        if (*arg < '0' || *arg > '9') return FALSE;
        digit = *arg - '0';
        if (n > max / 10 || (n == max / 10 && digit > max % 10)) return FALSE;
        n = n * 10 + digit;
    }
    if (n < min) return FALSE;
    *value = n;
    return TRUE;
}

static BOOL arguments(OPTIONS *options, int argc, char **argv)
{
    const char *arg;
    int i;
    for (i = 1; i < argc; ++i) {
        arg = argv[i];
        if (!stricmp(arg, "/synthetic")) options->Synthetic = TRUE;
        else if (!stricmp(arg, "/camera")) options->Camera = TRUE;
        else if (!stricmp(arg, "/camera-mjpeg")) options->Camera = options->CameraMjpeg = TRUE;
        else if (!stricmp(arg, "/lifecycle")) options->Lifecycle = TRUE;
        else if (!stricmp(arg, "/exit-active")) options->ExitActive = TRUE;
        else {
            if (++i == argc) return FALSE;
            if (!stricmp(arg, "/driver")) options->Driver = argv[i];
            else if (!stricmp(arg, "/path")) options->Path = argv[i];
            else if (!stricmp(arg, "/out")) options->Output = argv[i];
            else if (!stricmp(arg, "/unplug-ready")) options->UnplugReady = argv[i];
            else if (!stricmp(arg, "/frames")) {
                if (!number(argv[i], 1, 100000, &options->Frames)) return FALSE;
            } else if (!stricmp(arg, "/pin")) {
                if (!number(argv[i], 0, 255, &options->Pin)) return FALSE;
            } else if (!stricmp(arg, "/yuy2")) {
                if (!number(argv[i], 1, 0x7fffffffUL, &options->Yuy2Width) ||
                    ++i == argc || !number(argv[i], 1, 0x7fffffffUL, &options->Yuy2Height)) return FALSE;
            } else if (!stricmp(arg, "/format")) {
                if (!number(argv[i], 0, 255, &options->Range)) return FALSE;
            } else return FALSE;
        }
    }
    return !(options->Driver && options->Path) &&
        !(options->Camera && (options->Synthetic || options->Yuy2Width || options->Frames < 2)) &&
        !((options->ExitActive || options->UnplugReady) && (options->Lifecycle || options->Output)) &&
        !(options->ExitActive && options->UnplugReady);
}

int main(int argc, char **argv)
{
    OPTIONS options;
    const TRANSPORT *transport;
    ULONG frames = 0;
    BOOL ok;
    memset(&options, 0, sizeof(options));
    options.Frames = 8;
    options.Pin = options.Range = ~0UL;
    if (!arguments(&options, argc, argv)) {
        printf("Usage: AVSTEST [/driver NAME | /path LINK] [/pin N] [/format N] [/frames N]\n"
               "               [/camera | /camera-mjpeg | /yuy2 WIDTH HEIGHT]\n"
               "               [/out FILE] [/synthetic] [/lifecycle | /exit-active | /unplug-ready FILE]\n");
        return 2;
    }
    {
        DWORD version = GetVersion();
        transport = (version & 0x8000ffffUL) == 0x80000004UL ? &win95Transport : &ntTransport;
        if ((version & 0x80000000UL) && !transport->Gateway) {
            printf("AVSTEST: FAIL native Win9x capture transport unavailable\n");
            return 1;
        }
    }
    if (transport->Gateway && !WkVideoProbe()) {
        printf("AVSTEST: FAIL WDMKIT video transport unavailable\n");
        return 1;
    }
    if (transport->Gateway && options.UnplugReady) {
        printf("AVSTEST: /unplug-ready requires the native KS transport\n");
        return 2;
    }
    if (transport->Gateway && options.Driver) {
        printf("AVSTEST: use /path to select a WDMKIT capture interface\n");
        return 2;
    }
    ok = captureFrames(transport, &options, &frames);
    if (options.UnplugReady) printf("AVSTEST: %s unplug\n", ok ? "PASS" : "FAIL");
    else printf("AVSTEST: %s %lu of %lu frames\n", ok ? "PASS" : "FAIL", frames, options.Frames);
    flushProgress();
    return ok ? 0 : 1;
}
