/* STRMTEST.EXE - the NT client of STREAM.SYS's guest readings (design record
 * 0033, section 8, step 6; question 329): it reads WKSTRM.SYS or WKSTRMU.SYS
 * (qa/stream_mini.c) through the class on NT 3.51 and 4.0 under the driver
 * host, as a program would.
 *
 *   STRMTEST [/driver NAME] [TEST ...]
 *   STRMTEST /installed STREAM.SYS STREAM.REF
 *   STRMTEST /seed STREAM.SYS STREAM.REF
 *   STRMTEST /different STREAM.SYS STREAM.REF
 *
 * /installed compares the installed library with the package image on
 * Windows 95, where the NT filter and pin tests cannot run. /seed copies
 * the reference to a new file and verifies the copy for the preservation
 * reading. /different verifies that two nonempty files differ.
 *
 * The filter is the first enabled interface of KSCATEGORY_CAPTURE that the
 * host lists under its Interfaces key (as WDMWAVE.DLL finds its filters)
 * whose Driver is NAME, or begins with "wkstrm" when no NAME is given; it is
 * opened by its \\.\WDMIF<n> link. The tests, all of them in this order when
 * none is named:
 *   info         the filter's pin properties: the pin count, data flow,
 *                communication, instances, category, data ranges and their
 *                size alone, and data intersections (a list with one range
 *                that does not match first, a list with none that matches,
 *                the size alone); a pin made with a format of no range, and
 *                a second pin while one is open, refused
 *   run          a pin made relative to the filter by NtCreateFile, as
 *                WDMWAVE.DLL makes one, taken through ACQUIRE and PAUSE to
 *                RUN; reads of one and of two headers, four at a time, each
 *                header array and frame at an address that is not aligned
 *                and that crosses a page, with sentinel bytes before and
 *                after each; every frame's counted pattern
 *                (qa/stream_pattern.h) checked, the frames numbered one
 *                after another, DataUsed and each header's Data as given,
 *                the sentinels whole; a frame shorter than the format's
 *   cancel       a read held while the pin is paused, cancelled by its
 *                thread's end (and by CancelIo where the system has it), each
 *                answered STATUS_CANCELLED; a read after it filled
 *   filterfirst  the filter's handle closed before the pin's, the pin
 *                running and read after
 *   pending      reads given back by a stop; reads made in the stop state;
 *                the pin's handle closed with reads held while paused, and
 *                again while running, every read answered
 *   bad          from two threads at once, reads with a frame in memory
 *                decommitted, reserved only, read-only and in the system's
 *                half, and a header array in memory decommitted, each
 *                refused
 *                STATUS_INVALID_USER_BUFFER, and a read filled after
 * Named modes outside that default suite:
 *   remove      withdraw WKBUS child 2 with four reads outstanding on a
 *               paused pin and check that they end with STATUS_DEVICE_REMOVED
 *   camera      negotiate YUY2 160x120 and read three changing full frames
 * Each check prints PASS or FAIL and a line of detail; the last line counts
 * them. Exit 0 when every check passed. A read's storage is never used again
 * while the read is pending: one not answered 10 seconds after it is needed
 * again ends the program with exit 1, running no further test.
 *
 * The KS structures are declared here from the Windows 2000 DDK's inc/ks.h,
 * as WDMWAVE.DLL declares them (src/mmdrv/wdmwave.c): each has the same
 * size and offsets under any packing, having no member that a packing would
 * move.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "camera_sample.h"
#include "stream_pattern.h"
#include "gate_video_client.h"
#include "stream_section11.h"

#define IOCTL_KS_PROPERTY CTL_CODE(0x2f, 0x000, METHOD_NEITHER, FILE_ANY_ACCESS)
#define IOCTL_KS_READ_STREAM CTL_CODE(0x2f, 0x005, METHOD_NEITHER, FILE_READ_ACCESS)

typedef struct { GUID Set; ULONG Id; ULONG Flags; } KSPROPERTY;
typedef struct { KSPROPERTY Property; ULONG PinId; ULONG Reserved; } KSP_PIN;
typedef struct { ULONG Size; ULONG Count; } KSMULTIPLE_ITEM;
typedef struct { ULONG PossibleCount; ULONG CurrentCount; } KSPIN_CINSTANCES;
typedef struct { ULONG PriorityClass; ULONG PrioritySubClass; } KSPRIORITY;
typedef struct { KSPROPERTY Interface; KSPROPERTY Medium; ULONG PinId; HANDLE PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; } KSDATAFORMAT;
typedef struct { LONGLONG Time; ULONG Numerator, Denominator; } KSTIME;
typedef struct { ULONG Size, TypeSpecificFlags; KSTIME PresentationTime; LONGLONG Duration;
                 ULONG FrameExtent, DataUsed; PVOID Data; ULONG OptionsFlags; } KSSTREAM_HEADER;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } USTRING;
typedef struct { ULONG Length; HANDLE RootDirectory; USTRING *ObjectName; ULONG Attributes; PVOID Sd, Qos; } OBJATTR;
typedef struct { LONG Status; ULONG Information; } IOSB;
typedef LONG (WINAPI *NTCREATEFILE)(PHANDLE, ACCESS_MASK, OBJATTR *, IOSB *, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef LONG (WINAPI *NTDEVICECONTROL)(HANDLE, HANDLE, PVOID, PVOID, IOSB *, ULONG, PVOID, ULONG, PVOID, ULONG);
typedef BOOL (WINAPI *CANCELIO)(HANDLE);

static const GUID KSPROPSETID_Connection = {0x1D58C920, 0xAC9B, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSINTERFACESETID_Standard = {0x1A8766A0, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSMEDIUMSETID_Standard = {0x4747B320, 0x62CE, 0x11CF, {0xA5, 0xD6, 0x28, 0xDB, 0x04, 0xC1, 0x00, 0x00}};
static const GUID KSCATEGORY_CAPTURE = {0x65E8773D, 0x8F56, 0x11D0, {0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
static const GUID PINNAME_VIDEO_CAPTURE = {0xFB6C4281, 0x0353, 0x11D1, {0x90, 0x5F, 0x00, 0x00, 0xC0, 0xCC, 0x16, 0xBA}};
static const GUID KSDATAFORMAT_SPECIFIER_NONE = {0x0F6417D6, 0xC318, 0x11D0, {0xA4, 0x3F, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
static const GUID GUID_ZERO = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};
static const GUID FORMAT_MAJOR = { WKSP_MAJOR_GUID };
static const GUID FORMAT_SUB = { WKSP_SUB_GUID };
static const GUID FORMAT_OTHER = {0x7A1C5EFF, 0x3B2D, 0x4A6E, {0x91, 0x0F, 0x57, 0x4B, 0x53, 0x54, 0x52, 0x4D}};
static const WCHAR pinName[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";

#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST\\Interfaces"
#define KSPROPERTY_TYPE_GET 1
#define KSPROPERTY_TYPE_SET 2
#define PIN_CINSTANCES 0
#define KSPROPERTY_PIN_CTYPES 1
#define PIN_DATAFLOW 2
#define PIN_DATARANGES 3
#define PIN_DATAINTERSECTION 4
#define PIN_COMMUNICATION 7
#define PIN_CATEGORY 11
#define KSSTATE_STOP 0
#define KSSTATE_ACQUIRE 1
#define KSSTATE_PAUSE 2
#define KSSTATE_RUN 3
#define ST_SUCCESS 0L
#define ST_PENDING 0x00000103L
#define ST_DEVICE_REMOVED ((LONG)0xC00002B6UL)
#define ST_CANCELLED ((LONG)0xC0000120L)
#define ST_INVALID_USER_BUFFER ((LONG)0xC00000E8L)
#define ERR_INVALID_USER_BUFFER 1784UL
#define ERR_MORE_DATA 234UL

#include "stream_pin_property.h"

#define HEADER_BYTES ((ULONG)sizeof(KSSTREAM_HEADER))
#define SLOTS 16
#define SLOT_BYTES 0x10000UL
#define MAX_PER_READ 2

static NTCREATEFILE ntCreateFile;
static CANCELIO cancelIo;
static char driverName[32];
static char filterPath[WK_GATE_NAME_CHARS + 1];
static BOOL gateway;
static const char *gatewayPath;
static unsigned long checks, failures;
static CRITICAL_SECTION printLock;

static void result(int ok, const char *what, const char *detail)
{
    EnterCriticalSection(&printLock);
    ++checks;
    if (!ok) ++failures;
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail && detail[0] ? ": " : "", detail ? detail : "");
    LeaveCriticalSection(&printLock);
}

static int sameGuid(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

/* ------------------------------------------------------------- the filter */

static int findFilter(void)
{
    HKEY list, entry;
    char name[32], path[64], driver[32];
    GUID category;
    DWORD i, bytes, type, enabled;
    int found = 0;
    if (gateway) {
        ULONG next = 0;
        if (!WkVideoFind(&next, gatewayPath, filterPath)) return 0;
        printf("filter %s (WDMKIT)\n", filterPath);
        return 1;
    }
    if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, HOST_KEY, 0, KEY_READ, &list)) return 0;
    for (i = 0; !found && !RegEnumKey(list, i, name, sizeof(name)); ++i) {
        if (RegOpenKeyEx(list, name, 0, KEY_READ, &entry)) continue;
        path[0] = driver[0] = 0;
        enabled = 0;
        memset(&category, 0, sizeof(category));
        bytes = sizeof(path); RegQueryValueEx(entry, "Path", NULL, &type, (BYTE *)path, &bytes);
        bytes = sizeof(driver); RegQueryValueEx(entry, "Driver", NULL, &type, (BYTE *)driver, &bytes);
        bytes = sizeof(enabled); RegQueryValueEx(entry, "Enabled", NULL, &type, (BYTE *)&enabled, &bytes);
        bytes = sizeof(category); RegQueryValueEx(entry, "CategoryGuid", NULL, &type, (BYTE *)&category, &bytes);
        RegCloseKey(entry);
        path[sizeof(path) - 1] = driver[sizeof(driver) - 1] = 0;
        if (!enabled || !path[0] || !sameGuid(&category, &KSCATEGORY_CAPTURE)) continue;
        if (driverName[0] ? stricmp(driver, driverName) : strnicmp(driver, "wkstrm", 6)) continue;
        strcpy(filterPath, path);
        printf("filter %s (interface %s, driver %s)\n", path, name, driver);
        found = 1;
    }
    RegCloseKey(list);
    return found;
}

static HANDLE openFilter(void)
{
    HANDLE h = gateway ? WkVideoOpenFilter(filterPath) :
        CreateFile(filterPath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        char d[48];
        sprintf(d, "error %lu", GetLastError());
        result(0, "open the filter", d);
    }
    return h;
}

static BOOL closeCapture(HANDLE h) { return gateway ? WkVideoClose(h) : CloseHandle(h); }

/* One IOCTL_KS_PROPERTY: TRUE when it succeeded; *error the Win32 error
 * when it did not, *got the bytes it gave. */
static BOOL sendProperty(HANDLE h, void *in, ULONG inBytes, void *out, ULONG outBytes, DWORD *got, DWORD *error)
{
    OVERLAPPED ov;
    DWORD n = 0;
    BOOL ok;
    if (gateway) {
        *error = WkVideoProperty(h, in, inBytes, out, outBytes, got);
        return !*error;
    }
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    ok = DeviceIoControl(h, IOCTL_KS_PROPERTY, in, inBytes, out, outBytes, &n, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) ok = GetOverlappedResult(h, &ov, &n, TRUE);
    *error = ok ? 0 : GetLastError();
    /* A warning (STATUS_BUFFER_OVERFLOW, the size alone) still carries its
     * Information, which the request has written by now. */
    if (*error == ERR_MORE_DATA) n = ov.InternalHigh;
    CloseHandle(ov.hEvent);
    *got = n;
    return ok;
}

static BOOL property(HANDLE h, const GUID *set, ULONG id, ULONG flags, void *in, ULONG inBytes, void *out,
                     ULONG outBytes, DWORD *got, DWORD *error)
{
    KSPROPERTY *p = in;
    p->Set = *set;
    p->Id = id;
    p->Flags = flags;
    return sendProperty(h, in, inBytes, out, outBytes, got, error);
}

static BOOL pinProperty(HANDLE h, ULONG pin, ULONG id, void *out, ULONG bytes, DWORD *got, DWORD *error)
{
    KSP_PIN p;
    ULONG inBytes = buildPinProperty(&p, pin, id);
    return sendProperty(h, &p, inBytes, out, bytes, got, error);
}

static ULONG pinUlong(HANDLE h, ULONG id, const char *what, ULONG want)
{
    ULONG value = 0xffffffffUL;
    DWORD got, error;
    char d[80];
    BOOL ok = pinProperty(h, 0, id, &value, sizeof(value), &got, &error);
    sprintf(d, "%lu (want %lu), %lu bytes, error %lu", value, want, got, error);
    result(ok && got == sizeof(value) && value == want, what, d);
    return value;
}

static ULONG openInstances(HANDLE filter)
{
    KSPIN_CINSTANCES c;
    DWORD got, error;
    memset(&c, 0xff, sizeof(c));
    if (!pinProperty(filter, 0, PIN_CINSTANCES, &c, sizeof(c), &got, &error)) return 0xffffffffUL;
    return c.CurrentCount;
}

static void ourRange(KSDATAFORMAT *r)
{
    memset(r, 0, sizeof(*r));
    r->FormatSize = sizeof(*r);
    r->SampleSize = WKSP_FRAME_BYTES;
    r->MajorFormat = FORMAT_MAJOR;
    r->SubFormat = FORMAT_SUB;
    r->Specifier = KSDATAFORMAT_SPECIFIER_NONE;
}

/* ------------------------------------------------------------- the pin */

/* A pin of pin 0 made relative to the filter, with the format given. */
#define MAX_CONNECT_FORMAT 512
static LONG createPin(HANDLE filter, const KSDATAFORMAT *format, HANDLE *pin)
{
    KSPIN_CONNECT connect;
    BYTE name[sizeof(pinName) + sizeof(connect) + MAX_CONNECT_FORMAT + 2];
    ULONG prefix = sizeof(pinName) - sizeof(WCHAR);
    USTRING u;
    OBJATTR oa;
    IOSB io;
    LONG status;
    *pin = NULL;
    if (!gateway && !ntCreateFile) return -1;
    if (format->FormatSize < sizeof(*format) || format->FormatSize > MAX_CONNECT_FORMAT) return -1;
    memset(&connect, 0, sizeof(connect));
    connect.Interface.Set = KSINTERFACESETID_Standard;
    connect.Medium.Set = KSMEDIUMSETID_Standard;
    connect.PinId = 0;
    connect.Priority.PriorityClass = 0x40000000;
    connect.Priority.PrioritySubClass = 1;
    if (gateway) {
        *pin = WkVideoOpenPin(filter, &connect, sizeof(connect), format, format->FormatSize);
        if (*pin != INVALID_HANDLE_VALUE) return 0;
        *pin = NULL;
        return WkVideoStatus(GetLastError());
    }
    memset(name, 0, sizeof(name));
    memcpy(name, pinName, prefix);
    memcpy(name + prefix, &connect, sizeof(connect));
    memcpy(name + prefix + sizeof(connect), format, format->FormatSize);
    u.Length = u.MaximumLength = (USHORT)((prefix + sizeof(connect) + format->FormatSize + 1) & ~1u);
    u.Buffer = (PWSTR)name;
    memset(&oa, 0, sizeof(oa));
    oa.Length = sizeof(oa);
    oa.RootDirectory = filter;
    oa.ObjectName = &u;
    oa.Attributes = 0x40;                      /* OBJ_CASE_INSENSITIVE */
    /* No FILE_SYNCHRONOUS_IO_* option: the pin is used with overlapped I/O. */
    status = ntCreateFile(pin, GENERIC_WRITE | GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, 0, 0, 1, 0, NULL, 0);
    if (status < 0) *pin = NULL;
    return status;
}

static BOOL setState(HANDLE pin, ULONG state)
{
    KSPROPERTY p;
    DWORD got, error;
    char d[48];
    BOOL ok;
    memset(&p, 0, sizeof(p));
    ok = property(pin, &KSPROPSETID_Connection, 0, KSPROPERTY_TYPE_SET, &p, sizeof(p), &state, sizeof(state), &got, &error);
    if (!ok) {
        sprintf(d, "state %lu: error %lu", state, error);
        result(0, "set the pin's state", d);
    }
    return ok;
}

static ULONG getState(HANDLE pin)
{
    KSPROPERTY p;
    ULONG state = 0xffffffffUL;
    DWORD got, error;
    memset(&p, 0, sizeof(p));
    property(pin, &KSPROPSETID_Connection, 0, KSPROPERTY_TYPE_GET, &p, sizeof(p), &state, sizeof(state), &got, &error);
    return state;
}

static ULONG waitForNoInstances(HANDLE filter)
{
    ULONG attempts = gateway ? 100 : 1, instances;
    do {
        instances = openInstances(filter);
        if (!instances || !gateway) break;
        Sleep(20);
    } while (--attempts);
    return instances;
}

/* The filter and a running pin; FALSE (each closed) when either fails. */
static BOOL runningPin(HANDLE *filter, HANDLE *pin, ULONG state)
{
    KSDATAFORMAT f;
    LONG status;
    char d[48];
    *filter = openFilter();
    if (*filter == INVALID_HANDLE_VALUE) return FALSE;
    /* An earlier gateway close may still be in the close worker. */
    if (gateway) waitForNoInstances(*filter);
    ourRange(&f);
    status = createPin(*filter, &f, pin);
    if (status < 0) {
        sprintf(d, "status %08lx", (ULONG)status);
        result(0, "create the pin", d);
        closeCapture(*filter);
        return FALSE;
    }
    if (state >= KSSTATE_ACQUIRE && !setState(*pin, KSSTATE_ACQUIRE)) goto fail;
    if (state >= KSSTATE_PAUSE && !setState(*pin, KSSTATE_PAUSE)) goto fail;
    if (state >= KSSTATE_RUN && !setState(*pin, KSSTATE_RUN)) goto fail;
    return TRUE;
fail:
    closeCapture(*pin);
    closeCapture(*filter);
    return FALSE;
}

static void stopPin(HANDLE pin)
{
    ULONG state = getState(pin);
    while (state > KSSTATE_STOP && state <= KSSTATE_RUN) setState(pin, --state);
}

/* ------------------------------------------------------------- reads */

/* A read in a slot of the buffer: its header array and its frames, each at
 * an odd offset, the header array across a page bound, each with sentinel
 * bytes before and after. */
typedef struct {
    OVERLAPPED Ov;
    WK_VIDEO_READ_HANDLE Video;
    BYTE *Headers;
    ULONG Count;
    ULONG Extent[MAX_PER_READ];
    BYTE *Frame[MAX_PER_READ];
    ULONG Seed;
    BOOL Busy;
} READ;

static BYTE *buffer;
static READ reads[SLOTS];

static KSSTREAM_HEADER *header(READ *r, ULONG i) { return (KSSTREAM_HEADER *)(r->Headers + i * HEADER_BYTES); }

static LONG await(ULONG slot, DWORD ms);

static void prepare(ULONG slot, ULONG count, ULONG extent, ULONG seed)
{
    READ *r = &reads[slot];
    BYTE *base = buffer + slot * SLOT_BYTES;
    ULONG i;
    /* A pending read still owns its OVERLAPPED, headers and frames. */
    if (r->Busy && await(slot, 10000) == ST_PENDING) {
        printf("FAIL read slot %lu still pending 10 s after it was needed again; stopping\n", slot);
        printf("STRMTEST: %lu checks, %lu failed, stopped\n", checks, failures + 1);
        ExitProcess(1);
    }
    memset(r, 0, sizeof(*r));
    r->Count = count;
    r->Seed = seed;
    r->Headers = base + 0x0fe5;
    wkspGuardSet(r->Headers - WKSP_GUARD_BYTES, seed);
    wkspGuardSet(r->Headers + count * HEADER_BYTES, seed + 1);
    for (i = 0; i < count; ++i) {
        KSSTREAM_HEADER *h = header(r, i);
        r->Extent[i] = extent;
        r->Frame[i] = base + 0x2003 + i * 0x3002;
        wkspGuardSet(r->Frame[i] - WKSP_GUARD_BYTES, seed + 2 + 2 * i);
        wkspGuardSet(r->Frame[i] + extent, seed + 3 + 2 * i);
        memset(r->Frame[i], 0x5a, extent);
        memset(h, 0, HEADER_BYTES);
        h->Size = HEADER_BYTES;
        h->FrameExtent = extent;
        h->Data = r->Frame[i];
    }
}

/* The read sent: TRUE when pending or done; its status in Ov.Internal. */
static BOOL submit(HANDLE pin, ULONG slot)
{
    READ *r = &reads[slot];
    DWORD n = 0;
    if (gateway) {
        DWORD error = WkVideoSubmit(pin, &r->Video, 0, r->Count, r->Extent);
        r->Ov.Internal = WkVideoStatus(error);
        r->Busy = !error;
        return !error;
    }
    r->Ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    r->Busy = TRUE;
    if (DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, r->Headers, r->Count * HEADER_BYTES, &n, &r->Ov)) return TRUE;
    if (GetLastError() == ERROR_IO_PENDING) return TRUE;
    r->Ov.Internal = (DWORD)GetLastError() | 0x80000000UL;
    SetEvent(r->Ov.hEvent);
    return FALSE;
}

/* Waited for up to ms, the status it ended with, or ST_PENDING. */
static LONG await(ULONG slot, DWORD ms)
{
    READ *r = &reads[slot];
    LONG status;
    if (gateway) {
        DWORD got, error;
        if (!r->Busy) return (LONG)r->Ov.Internal;
        error = WkVideoFinish(&r->Video, ms, 0, r->Count, r->Headers, &got);
        if (error == ERROR_TIMEOUT) return ST_PENDING;
        r->Busy = FALSE;
        r->Ov.InternalHigh = got;
        r->Ov.Internal = WkVideoStatus(error);
        return (LONG)r->Ov.Internal;
    }
    if (WaitForSingleObject(r->Ov.hEvent, ms) != WAIT_OBJECT_0) return ST_PENDING;
    status = (LONG)r->Ov.Internal;
    CloseHandle(r->Ov.hEvent);
    r->Busy = FALSE;
    return status;
}

/* The read as done: its status, the header array's length, each header's
 * DataUsed and Data, every sentinel, and with frames the frames' pattern,
 * numbered from *next on where next is given; without, no data. */
static void checkRead(ULONG slot, LONG status, int frames, ULONG *next, const char *what)
{
    READ *r = &reads[slot];
    char d[160];
    ULONG i;
    int ok = status == ST_SUCCESS;
    sprintf(d, "status %08lx, %lu bytes", (ULONG)status, r->Ov.InternalHigh);
    if (ok && r->Ov.InternalHigh != r->Count * HEADER_BYTES) ok = 0;
    if (ok && (wkspGuardCheck(r->Headers - WKSP_GUARD_BYTES, r->Seed) != WKSP_GOOD ||
               wkspGuardCheck(r->Headers + r->Count * HEADER_BYTES, r->Seed + 1) != WKSP_GOOD)) {
        ok = 0;
        strcat(d, ", a header array's sentinel changed");
    }
    for (i = 0; ok && i < r->Count; ++i) {
        KSSTREAM_HEADER *h = header(r, i);
        ULONG want = frames ? (r->Extent[i] < WKSP_FRAME_BYTES ? r->Extent[i] : WKSP_FRAME_BYTES) : 0, frame = 0;
        long bad;
        if (h->Data != r->Frame[i] || h->FrameExtent != r->Extent[i] || h->Size != HEADER_BYTES) {
            ok = 0;
            sprintf(d + strlen(d), ", header %lu changed (Data %08lx)", i, (DWORD)h->Data);
        } else if (h->DataUsed != want) {
            ok = 0;
            sprintf(d + strlen(d), ", header %lu DataUsed %lu, want %lu", i, h->DataUsed, want);
        } else if (wkspGuardCheck(r->Frame[i] - WKSP_GUARD_BYTES, r->Seed + 2 + 2 * i) != WKSP_GOOD ||
                   wkspGuardCheck(r->Frame[i] + r->Extent[i], r->Seed + 3 + 2 * i) != WKSP_GOOD) {
            ok = 0;
            sprintf(d + strlen(d), ", frame %lu's sentinel changed", i);
        } else if (frames && (bad = wkspCheck(r->Frame[i], want, &frame)) != WKSP_GOOD) {
            ok = 0;
            sprintf(d + strlen(d), ", frame %lu's pattern wrong at byte %ld", i, bad);
        } else if (frames && next && *next != 0xffffffffUL && frame != *next) {
            ok = 0;
            sprintf(d + strlen(d), ", frame number %lu, want %lu", frame, *next);
        } else if (frames) {
            if (next) *next = frame + 1;
            sprintf(d + strlen(d), ", frame %lu", frame);
        }
    }
    result(ok, what, d);
}

/* ------------------------------------------------------------- the tests */

static void testInfo(void)
{
    HANDLE filter = openFilter(), pin, pin2;
    BYTE out[512];
    struct { KSP_PIN p; KSMULTIPLE_ITEM m; KSDATAFORMAT r[2]; } q;
    KSMULTIPLE_ITEM *items = (KSMULTIPLE_ITEM *)out;
    KSDATAFORMAT *f = (KSDATAFORMAT *)out, mine;
    KSPIN_CINSTANCES c;
    DWORD got, error;
    LONG status;
    char d[120];
    BOOL ok;
    if (filter == INVALID_HANDLE_VALUE) return;
    pinUlong(filter, KSPROPERTY_PIN_CTYPES, "pin count", 1);
    pinUlong(filter, PIN_DATAFLOW, "pin 0's data flow (KSPIN_DATAFLOW_OUT)", 2);
    pinUlong(filter, PIN_COMMUNICATION, "pin 0's communication (KSPIN_COMMUNICATION_SINK)", 1);
    memset(&c, 0xff, sizeof(c));
    ok = pinProperty(filter, 0, PIN_CINSTANCES, &c, sizeof(c), &got, &error);
    sprintf(d, "possible %lu, current %lu, error %lu", c.PossibleCount, c.CurrentCount, error);
    result(ok && c.PossibleCount == 1 && c.CurrentCount == 0, "pin 0's instances", d);
    memset(out, 0, sizeof(out));
    ok = pinProperty(filter, 0, PIN_CATEGORY, out, sizeof(GUID), &got, &error);
    sprintf(d, "%lu bytes, error %lu", got, error);
    result(ok && got == sizeof(GUID) && sameGuid((GUID *)out, &PINNAME_VIDEO_CAPTURE), "pin 0's category", d);
    ok = pinProperty(filter, 0, PIN_DATARANGES, NULL, 0, &got, &error);
    sprintf(d, "%lu bytes, error %lu", got, error);
    result(!ok && error == ERR_MORE_DATA && got == sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATAFORMAT),
           "pin 0's data ranges, the size alone", d);
    memset(out, 0, sizeof(out));
    ok = pinProperty(filter, 0, PIN_DATARANGES, out, sizeof(out), &got, &error);
    ourRange(&mine);
    sprintf(d, "%lu bytes, %lu ranges, error %lu", got, items->Count, error);
    result(ok && items->Count == 1 && items->Size == sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATAFORMAT) &&
           !memcmp(items + 1, &mine, sizeof(mine)), "pin 0's data ranges", d);

    /* Intersections: the first range of the list matches nothing. */
    memset(&q, 0, sizeof(q));
    q.p.PinId = 0;
    q.m.Size = sizeof(q.m) + sizeof(q.r);
    q.m.Count = 2;
    ourRange(&q.r[0]);
    q.r[0].MajorFormat = FORMAT_OTHER;
    ourRange(&q.r[1]);
    q.r[1].SubFormat = GUID_ZERO;               /* the wildcard */
    memset(out, 0, sizeof(out));
    ok = property(filter, &KSPROPSETID_Pin, PIN_DATAINTERSECTION, KSPROPERTY_TYPE_GET, &q, sizeof(q), out, sizeof(out),
                  &got, &error);
    sprintf(d, "%lu bytes, error %lu", got, error);
    if (gateway) {
        result(!ok && error == ERROR_INVALID_PARAMETER, "gateway refuses two intersection ranges", d);
        q.r[0] = q.r[1];
        q.m.Size -= sizeof(q.r[1]);
        q.m.Count = 1;
        ok = property(filter, &KSPROPSETID_Pin, PIN_DATAINTERSECTION, KSPROPERTY_TYPE_GET, &q,
                      sizeof(q) - sizeof(q.r[1]), out, sizeof(out), &got, &error);
        result(ok && got == sizeof(KSDATAFORMAT) && !memcmp(f, &mine, sizeof(mine)),
               "intersection with one range", "");
    } else {
        result(ok && got == sizeof(KSDATAFORMAT) && !memcmp(f, &mine, sizeof(mine)),
               "intersection, the second of two ranges matching", d);
    }
    ok = property(filter, &KSPROPSETID_Pin, PIN_DATAINTERSECTION, KSPROPERTY_TYPE_GET, &q,
                  sizeof(q) - (gateway ? sizeof(q.r[1]) : 0), NULL, 0, &got, &error);
    sprintf(d, "%lu bytes, error %lu", got, error);
    result(!ok && error == ERR_MORE_DATA && got == sizeof(KSDATAFORMAT), "intersection, the size alone", d);
    q.m.Size = sizeof(q.m) + sizeof(q.r[0]);
    q.m.Count = 1;
    q.r[0].MajorFormat = FORMAT_OTHER;
    ok = property(filter, &KSPROPSETID_Pin, PIN_DATAINTERSECTION, KSPROPERTY_TYPE_GET, &q,
                  sizeof(q) - sizeof(q.r[1]), out, sizeof(out), &got, &error);
    sprintf(d, "%lu bytes, error %lu", got, error);
    result(!ok, "intersection, no range matching, refused", d);

    /* Pins refused: a format of no range; a second pin. */
    ourRange(&mine);
    mine.SubFormat = FORMAT_OTHER;
    status = createPin(filter, &mine, &pin);
    sprintf(d, "status %08lx", (ULONG)status);
    result(status < 0, "a pin of a format of no range, refused", d);
    if (pin) closeCapture(pin);
    ourRange(&mine);
    status = createPin(filter, &mine, &pin);
    sprintf(d, "status %08lx", (ULONG)status);
    result(status >= 0, "a pin", d);
    if (status >= 0) {
        sprintf(d, "%lu", openInstances(filter));
        result(openInstances(filter) == 1, "pin 0's instances, one open", d);
        status = createPin(filter, &mine, &pin2);
        sprintf(d, "status %08lx", (ULONG)status);
        result(status < 0, "a second pin while one is open, refused", d);
        if (pin2) closeCapture(pin2);
        sprintf(d, "state %lu", getState(pin));
        result(getState(pin) == KSSTATE_STOP, "a new pin's state (KSSTATE_STOP)", d);
        closeCapture(pin);
    }
    closeCapture(filter);
}

static void testRun(void)
{
    HANDLE filter, pin;
    ULONG next = 0xffffffffUL, done = 0, sent = 0, slot;
    char what[48];
    if (!runningPin(&filter, &pin, KSSTATE_RUN)) return;
    result(getState(pin) == KSSTATE_RUN, "the pin's state (KSSTATE_RUN)", "");
    /* Four reads at a time, of one and of two headers, 24 in all. */
    for (slot = 0; slot < 4; ++slot) {
        prepare(slot, 1 + (sent & 1), WKSP_FRAME_BYTES, 100 + sent);
        submit(pin, slot);
        ++sent;
    }
    while (done < sent) {
        LONG status;
        slot = done % 4;
        status = await(slot, 10000);
        sprintf(what, "read %lu (%lu header%s)", done, reads[slot].Count, reads[slot].Count > 1 ? "s" : "");
        if (status == ST_PENDING) { result(0, what, "not answered in 10 s"); break; }
        checkRead(slot, status, 1, &next, what);
        ++done;
        if (sent < 24) {
            prepare(slot, 1 + (sent & 1), WKSP_FRAME_BYTES, 100 + sent);
            submit(pin, slot);
            ++sent;
        }
    }
    /* A short native sample is legal for STREAM.SYS. The gateway requires a full frame. */
    prepare(5, 1, 100, 7);
    submit(pin, 5);
    if (await(5, 10000) == ST_PENDING) result(0, "a short frame", "not answered in 10 s");
    else if (gateway)
        result(reads[5].Ov.Internal == (0x80000000UL | ERROR_INVALID_DATA) &&
               !header(&reads[5], 0)->DataUsed, "gateway discarded the incomplete sample", "");
    else checkRead(5, (LONG)reads[5].Ov.Internal, 1, &next, "a short frame (100 bytes)");
    stopPin(pin);
    closeCapture(pin);
    closeCapture(filter);
}

static DWORD WINAPI readAndEnd(LPVOID context)
{
    HANDLE pin = context;
    prepare(1, 1, WKSP_FRAME_BYTES, 31);
    submit(pin, 1);
    /* The thread's end cancels its pending I/O. */
    return 0;
}

static void testCancel(void)
{
    HANDLE filter, pin, thread;
    DWORD id;
    LONG status;
    char d[64];
    if (!runningPin(&filter, &pin, KSSTATE_PAUSE)) return;
    if (gateway) {
        prepare(1, 1, WKSP_FRAME_BYTES, 31);
        prepare(2, 1, WKSP_FRAME_BYTES, 41);
        result(submit(pin, 1) && submit(pin, 2), "submit two held reads", "");
        Sleep(200);
        result(await(1, 0) == ST_PENDING && await(2, 0) == ST_PENDING, "two reads held while paused", "");
        result(!WkVideoCancel(&reads[1].Video) && await(1, 10000) == ST_CANCELLED,
               "targeted gateway cancellation", "");
        result(await(2, 0) == ST_PENDING, "the other read remains held", "");
        if (setState(pin, KSSTATE_RUN)) checkRead(2, await(2, 10000), 1, NULL, "read after targeted cancellation");
        stopPin(pin);
        closeCapture(pin);
        closeCapture(filter);
        return;
    }
    thread = CreateThread(NULL, 0, readAndEnd, pin, 0, &id);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    status = await(1, 10000);
    sprintf(d, "status %08lx", (ULONG)status);
    result(status == ST_CANCELLED, "a held read cancelled by its thread's end", d);
    if (cancelIo) {
        prepare(2, 1, WKSP_FRAME_BYTES, 41);
        submit(pin, 2);
        Sleep(200);
        status = await(2, 0);
        sprintf(d, "status %08lx", (ULONG)status);
        result(status == ST_PENDING, "a read held while paused", d);
        cancelIo(pin);
        status = await(2, 10000);
        sprintf(d, "status %08lx", (ULONG)status);
        result(status == ST_CANCELLED, "a held read cancelled by CancelIo", d);
    } else {
        printf("CancelIo: not on this system\n");
    }
    if (setState(pin, KSSTATE_RUN)) {
        prepare(3, 1, WKSP_FRAME_BYTES, 51);
        submit(pin, 3);
        status = await(3, 10000);
        if (status == ST_PENDING) result(0, "a read after the cancels", "not answered in 10 s");
        else checkRead(3, status, 1, NULL, "a read after the cancels");
    }
    stopPin(pin);
    closeCapture(pin);
    closeCapture(filter);
}

static void testFilterFirst(void)
{
    HANDLE filter, pin;
    LONG status;
    char d[48];
    if (!runningPin(&filter, &pin, KSSTATE_STOP)) return;
    result(closeCapture(filter), "the filter's handle closed before the pin's", "");
    if (setState(pin, KSSTATE_ACQUIRE) && setState(pin, KSSTATE_PAUSE) && setState(pin, KSSTATE_RUN)) {
        prepare(0, 2, WKSP_FRAME_BYTES, 61);
        submit(pin, 0);
        status = await(0, 10000);
        if (status == ST_PENDING) result(0, "a read with the filter's handle closed", "not answered in 10 s");
        else checkRead(0, status, 1, NULL, "a read with the filter's handle closed");
    }
    stopPin(pin);
    closeCapture(pin);
    filter = openFilter();
    if (filter == INVALID_HANDLE_VALUE) return;
    {
        ULONG instances = waitForNoInstances(filter);
        sprintf(d, "%lu", instances);
        result(instances == 0, "pin 0's instances after both closed", d);
    }
    closeCapture(filter);
}

/* Reads in slots [0, n) answered within 10 s, each by one of the two statuses. */
static void awaitAll(ULONG n, LONG a, LONG b, const char *what)
{
    ULONG i, late = 0, other = 0, first = 0;
    char d[96];
    for (i = 0; i < n; ++i) {
        LONG status = await(i, 10000);
        if (status == ST_PENDING) ++late;
        else if (status != a && status != b) { if (!other++) first = (ULONG)status; }
    }
    sprintf(d, "%lu reads, %lu not answered, %lu otherwise (first %08lx)", n, late, other, first);
    result(!late && !other, what, d);
}

static void testPending(void)
{
    HANDLE filter, pin;
    ULONG i;
    char d[48];
    /* Given back by a stop, with no data. */
    if (!runningPin(&filter, &pin, KSSTATE_PAUSE)) return;
    for (i = 0; i < 4; ++i) { prepare(i, 1, WKSP_FRAME_BYTES, 200 + i); submit(pin, i); }
    Sleep(200);
    setState(pin, KSSTATE_ACQUIRE);
    setState(pin, KSSTATE_STOP);
    for (i = 0; i < 4; ++i) {
        LONG status = await(i, 10000);
        if (status == ST_PENDING) result(0, "a held read given back by a stop", "not answered in 10 s");
        else if (gateway) result((status == (LONG)(0x80000000UL | ERROR_INVALID_DATA) || status == ST_CANCELLED) &&
            !reads[i].Ov.InternalHigh && !header(&reads[i], 0)->DataUsed,
            "the gateway discarded the sample returned by STOP", "");
        else checkRead(i, status, 0, NULL, "a held read given back by a stop");
    }
    /* Made in the stop state: answered at once, with no data. */
    prepare(4, 1, WKSP_FRAME_BYTES, 210);
    submit(pin, 4);
    if (await(4, 10000) == ST_PENDING) result(0, "a read in the stop state", "not answered in 10 s");
    else if (gateway) result(!header(&reads[4], 0)->DataUsed &&
        (LONG)reads[4].Ov.Internal < 0, "the gateway discarded the stopped sample", "");
    else checkRead(4, (LONG)reads[4].Ov.Internal, 0, NULL, "a read in the stop state");
    setState(pin, KSSTATE_ACQUIRE);
    setState(pin, KSSTATE_PAUSE);
    if (gateway && setState(pin, KSSTATE_RUN)) {
        prepare(5, 1, WKSP_FRAME_BYTES, 211);
        submit(pin, 5);
        checkRead(5, await(5, 10000), 1, NULL, "patterned sample after STOP and restart");
        setState(pin, KSSTATE_PAUSE);
    }
    /* The pin's handle closed with reads held while paused. */
    for (i = 0; i < 4; ++i) { prepare(i, 1, WKSP_FRAME_BYTES, 220 + i); submit(pin, i); }
    Sleep(200);
    closeCapture(pin);
    awaitAll(4, ST_CANCELLED, ST_CANCELLED, "the pin closed with reads held while paused");
    closeCapture(filter);
    /* And while running: each read filled or cancelled. */
    if (!runningPin(&filter, &pin, KSSTATE_RUN)) return;
    for (i = 0; i < (gateway ? WK_GATE_VIDEO_MAX_READS : 8); ++i) {
        prepare(i, 1, WKSP_FRAME_BYTES, 230 + i);
        submit(pin, i);
    }
    closeCapture(pin);
    awaitAll(gateway ? WK_GATE_VIDEO_MAX_READS : 8, ST_SUCCESS, ST_CANCELLED, "the pin closed with reads held while running");
    i = waitForNoInstances(filter);
    sprintf(d, "%lu", i);
    result(i == 0, "pin 0's instances after the closes", d);
    closeCapture(filter);
}

/* WKBUS's test-only control withdraws a child through BusRelations. An
 * orderly eject would be vetoed while this filter is open. */
static BOOL waitOwned(const WK_VIDEO_WAIT_CALL *call)
{
    WK_GATE_WAIT_OUT reply;
    ULONG attempt;
    if (WaitForSingleObject(call->Entered, 10000) != WAIT_OBJECT_0) return FALSE;
    /* WAIT rejects a second waiter while the first owns the request. */
    for (attempt = 0; attempt < 100; ++attempt) {
        DWORD error = WkVideoPoll(&call->Read, 0, call->Count, &reply);
        if (error == ERROR_BUSY) return TRUE;
        if (error != ERROR_TIMEOUT) return FALSE;
        Sleep(20);
    }
    return FALSE;
}

static void testRemove(void)
{
    HANDLE filter, pin, bus;
    DWORD got, i, pending = 0, removed = 0;
    ULONG child = 2;
    BOOL withdrew;
    char detail[80];
    ULONG count = gateway ? 2 : 4;
    WK_VIDEO_WAIT_CALL blocked;
    HANDLE waiter = NULL;
    DWORD waiterId;
    if (!runningPin(&filter, &pin, KSSTATE_PAUSE)) return;
    if (gateway) {
        WK_GATE_OPEN_REQUEST *request;
        BYTE input[sizeof(DWORD) + sizeof("WKBUSCTL")];
        request = (WK_GATE_OPEN_REQUEST *)input;
        request->Access = WK_GATE_GENERIC_READ;
        memcpy(request->Name, "WKBUSCTL", sizeof("WKBUSCTL"));
        bus = WkVideoGateway();
        if (bus != INVALID_HANDLE_VALUE &&
            !DeviceIoControl(bus, WK_GATE_OPEN, request, sizeof(input), NULL, 0, &got, NULL)) {
            CloseHandle(bus);
            bus = INVALID_HANDLE_VALUE;
        }
    } else bus = CreateFile("\\\\.\\WKBUSCTL", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (bus == INVALID_HANDLE_VALUE) {
        result(0, "open the test bus control", "");
        closeCapture(pin);
        closeCapture(filter);
        return;
    }
    for (i = 0; i < (gateway ? 1 : count); ++i) {
        prepare(i, 1, WKSP_FRAME_BYTES, 300 + i);
        submit(pin, i);
    }
    if (gateway) {
        blocked.Read = reads[0].Video;
        blocked.Count = 1;
        blocked.Entered = CreateEvent(NULL, TRUE, FALSE, NULL);
        blocked.Error = ERROR_TIMEOUT;
        if (blocked.Entered) waiter = CreateThread(NULL, 0, WkVideoWaitThread, &blocked, 0, &waiterId);
        if (waiter && waitOwned(&blocked)) ++pending;
        prepare(1, 1, WKSP_FRAME_BYTES, 301);
        if (submit(pin, 1) && await(1, 0) == ST_PENDING) ++pending;
        result(pending == 2, "one WAIT blocked and a second read queued", "");
        Sleep(200);
    } else {
        Sleep(200);
        for (i = 0; i < count; ++i)
            if (WaitForSingleObject(reads[i].Ov.hEvent, 0) == WAIT_TIMEOUT) ++pending;
    }
    sprintf(detail, "%lu of %lu", pending, count);
    result(pending == count, "reads pending before bus withdrawal", detail);
    withdrew = DeviceIoControl(bus, 0x222008, &child, sizeof(child), NULL, 0, &got, NULL);
    result(withdrew, "test bus withdrew child 2", "");
    if (gateway) DeviceIoControl(bus, WK_GATE_CLOSE, NULL, 0, NULL, 0, &got, NULL);
    CloseHandle(bus);
    if (waiter) {
        if (WaitForSingleObject(waiter, 10000) != WAIT_OBJECT_0) {
            result(0, "blocked WAIT did not return", "");
            ExitProcess(1);
        }
        result(blocked.Error == ERROR_DEVICE_NOT_CONNECTED, "blocked WAIT returned device removal", "");
        CloseHandle(waiter);
    }
    if (gateway && blocked.Entered) CloseHandle(blocked.Entered);
    if (withdrew) {
        for (i = 0; i < count; ++i)
            if (await(i, 10000) == ST_DEVICE_REMOVED && !header(&reads[i], 0)->DataUsed) ++removed;
        sprintf(detail, "%lu of %lu, pin and filter still open", removed, count);
        result(removed == count, "reads completed STATUS_DEVICE_REMOVED with no sample", detail);
    }
    if (gateway) {
        result(closeCapture(pin), "removed pin closed", "");
        result(closeCapture(filter), "removed filter closed", "");
    } else {
        closeCapture(pin);
        closeCapture(filter);
    }
}

/* Use the hosted filter's intersection to build the pin's connect format. */
#define CAMERA_BYTES (160UL * 120 * 2)
static BOOL cameraFormat(HANDLE filter, KSDATAFORMAT *format, const CAMERA_OPTIONS *options)
{
    static BYTE ranges[16384];
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM List; BYTE Range[MAX_CONNECT_FORMAT]; } query;
    static const GUID yuy2 = {0x32595559, 0, 0x10, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
    static const GUID videoInfo = {0x05589f80, 0xc356, 0x11ce, {0xbf, 1, 0, 0xaa, 0, 0x55, 0x59, 0x5a}};
    KSMULTIPLE_ITEM *list = (KSMULTIPLE_ITEM *)ranges;
    ULONG offset = sizeof(*list), i;
    DWORD got, error;
    if (!pinProperty(filter, 0, PIN_DATARANGES, ranges, sizeof(ranges), &got, &error) ||
        got < sizeof(*list) || got > sizeof(ranges) || list->Size < sizeof(*list) || list->Size > got) return FALSE;
    for (i = 0; i < list->Count && offset <= list->Size; ++i) {
        KSDATAFORMAT *range = (KSDATAFORMAT *)(ranges + offset);
        ULONG size;
        if (list->Size - offset < sizeof(*range)) break;
        size = range->FormatSize;
        if (size < sizeof(*range) || size > list->Size - offset) break;
        if (size <= sizeof(query.Range) && (options || range->SampleSize == CAMERA_BYTES) &&
            sameGuid(&range->SubFormat, &yuy2)) {
            memset(&query, 0, sizeof(query));
            query.List.Size = sizeof(query.List) + size;
            query.List.Count = 1;
            memcpy(query.Range, range, size);
            if (property(filter, &KSPROPSETID_Pin, PIN_DATAINTERSECTION, KSPROPERTY_TYPE_GET,
                         &query, sizeof(query.Pin) + query.List.Size, format, MAX_CONNECT_FORMAT, &got, &error) &&
                got >= sizeof(*format) && got <= MAX_CONNECT_FORMAT && format->FormatSize >= sizeof(*format) &&
                format->FormatSize <= got && sameGuid(&format->SubFormat, &yuy2) &&
                (options ? sameGuid(&format->Specifier, &videoInfo) &&
                 CameraSelectFormat(format + 1, format->FormatSize - sizeof(*format), 0,
                                    range + 1, size - sizeof(*range), options) :
                 format->SampleSize == CAMERA_BYTES))
                return TRUE;
            if (!options) return FALSE;
        }
        offset += (size + 7) & ~7UL;
    }
    return FALSE;
}

/* Windows 2000 DDK inc/ksmedia.h: KS_FRAME_INFO follows KSSTREAM_HEADER. */
typedef struct {
    KSSTREAM_HEADER Header;
    ULONG ExtendedHeaderSize, Flags;
    LONGLONG Picture, Drops;
    HANDLE DirectDraw, Surface;
    RECT DrawRect;
    ULONG Reserved[4];
} CAMERA_HEADER;

static void testCamera(void)
{
    CAMERA_HEADER rx;
    static BYTE frame[CAMERA_BYTES], previous[CAMERA_BYTES];
    union { KSDATAFORMAT Format; BYTE Bytes[MAX_CONNECT_FORMAT]; } format;
    HANDLE filter = openFilter(), pin = NULL;
    ULONG i;
    if (filter == INVALID_HANDLE_VALUE) return;
    if (!cameraFormat(filter, &format.Format, NULL) || createPin(filter, &format.Format, &pin) < 0) {
        result(0, "camera YUY2 160x120 intersection and pin open", "");
        goto done;
    }
    result(1, "camera YUY2 160x120 intersection and pin open", "");
    if (!setState(pin, KSSTATE_ACQUIRE) || !setState(pin, KSSTATE_PAUSE) || !setState(pin, KSSTATE_RUN)) goto done;
    for (i = 0; i < 3; ++i) {
        OVERLAPPED ov;
        DWORD got = 0;
        BOOL ok;
        char detail[96];
        memset(&ov, 0, sizeof(ov));
        memset(&rx, 0, sizeof(rx));
        ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        if (!ov.hEvent) {
            result(0, "allocate the camera read event", "");
            break;
        }
        rx.Header.Size = sizeof(rx);
        rx.Header.FrameExtent = sizeof(frame);
        rx.Header.Data = frame;
        rx.Header.PresentationTime.Numerator = rx.Header.PresentationTime.Denominator = 1;
        rx.ExtendedHeaderSize = sizeof(rx) - sizeof(rx.Header);
        if (gateway) {
            WK_VIDEO_READ_HANDLE read;
            DWORD error = WkVideoSubmit(pin, &read, 1, 1, &rx.Header.FrameExtent);
            if (!error) {
                error = WkVideoFinish(&read, 15000, 1, 1, &rx, &got);
                if (error == ERROR_TIMEOUT) WkVideoRelease(&read, FALSE);
            }
            ok = !error;
            if (error) SetLastError(error);
        } else ok = DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, &rx, sizeof(rx), &got, &ov);
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ov.hEvent, 15000) != WAIT_OBJECT_0) {
                result(0, "camera frame read", "still pending after 15 s");
                ExitProcess(1);
            }
            ok = GetOverlappedResult(pin, &ov, &got, FALSE);
        }
        CloseHandle(ov.hEvent);
        ok = ok && got == sizeof(rx) && rx.Header.DataUsed == sizeof(frame) &&
             (!i || memcmp(frame, previous, sizeof(frame)));
        sprintf(detail, "%lu of 3, %lu payload bytes, %lu header bytes", i+1, rx.Header.DataUsed, got);
        result(ok, "camera frame read", detail);
        if (!ok) break;
        memcpy(previous, frame, sizeof(frame));
    }
    stopPin(pin);
done:
    if (pin) closeCapture(pin);
    closeCapture(filter);
}

#define CAMERA_QUEUE 4
#define CAMERA_WAIT_MS 5000

typedef struct {
    CAMERA_HEADER Rx;
    OVERLAPPED Ov;
    WK_VIDEO_READ_HANDLE Read;
    BYTE *Data;
    DWORD Got;
    BOOL Pending;
} CAMERA_READ;

static BOOL cameraSubmit(HANDLE pin, CAMERA_READ *slot, DWORD bytes)
{
    CAMERA_HEADER *rx = &slot->Rx;
    memset(rx, 0, sizeof(*rx));
    rx->Header.Size = sizeof(*rx);
    rx->Header.FrameExtent = bytes;
    rx->Header.Data = slot->Data;
    rx->Header.PresentationTime.Numerator = rx->Header.PresentationTime.Denominator = 1;
    rx->ExtendedHeaderSize = sizeof(*rx) - sizeof(rx->Header);
    if (gateway)
        return !WkVideoSubmit(pin, &slot->Read, 1, 1, &rx->Header.FrameExtent);
    ResetEvent(slot->Ov.hEvent);
    if (DeviceIoControl(pin, IOCTL_KS_READ_STREAM, NULL, 0, rx, sizeof(*rx), &slot->Got, &slot->Ov))
        return TRUE;
    slot->Pending = GetLastError() == ERROR_IO_PENDING;
    return slot->Pending;
}

static BOOL cameraReceive(HANDLE pin, CAMERA_READ *slot)
{
    if (gateway) {
        DWORD error = WkVideoFinish(&slot->Read, CAMERA_WAIT_MS, 1, 1, &slot->Rx, &slot->Got);
        if (error == ERROR_TIMEOUT) {
            WkVideoCancel(&slot->Read);
            WkVideoRelease(&slot->Read, FALSE);
        }
        return !error;
    }
    if (slot->Pending) {
        if (WaitForSingleObject(slot->Ov.hEvent, CAMERA_WAIT_MS) != WAIT_OBJECT_0) return FALSE;
        slot->Pending = FALSE;
        return GetOverlappedResult(pin, &slot->Ov, &slot->Got, FALSE);
    }
    return TRUE;
}

static int captureCamera(const CAMERA_OPTIONS *options)
{
    union { KSDATAFORMAT Format; BYTE Bytes[MAX_CONNECT_FORMAT]; } format;
    CAMERA_READ slots[CAMERA_QUEUE];
    CAMERA_STATS stats = {0};
    HANDLE filter = openFilter(), pin = NULL;
    DWORD bytes = options->width * options->height * 2;
    DWORD start, limit = options->seconds * 1000;
    unsigned i, depth = bytes > 153600 ? 1 : CAMERA_QUEUE;
    BOOL ok = FALSE;

    memset(slots, 0, sizeof(slots));
    if (filter == INVALID_HANDLE_VALUE) goto done;
    if (!cameraFormat(filter, &format.Format, options) || createPin(filter, &format.Format, &pin) < 0) {
        printf("CAMERA ERROR format-or-pin width=%lu height=%lu fps=%lu\n",
               options->width, options->height, options->fps);
        goto done;
    }
    if (!setState(pin, KSSTATE_ACQUIRE)) goto done;
    for (i = 0; i < depth; ++i) {
        slots[i].Data = VirtualAlloc(NULL, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!gateway) slots[i].Ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        if (!slots[i].Data || (!gateway && !slots[i].Ov.hEvent) || !cameraSubmit(pin, &slots[i], bytes))
            goto done;
    }
    if (!setState(pin, KSSTATE_PAUSE)) goto done;
    start = GetTickCount();
    if (!setState(pin, KSSTATE_RUN)) goto done;
    for (i = 0; ; i = (i + 1) % depth) {
        CAMERA_READ *slot = &slots[i];
        BOOL received = cameraReceive(pin, slot);
        stats.elapsed = GetTickCount() - start;
        if (!received || slot->Got != sizeof(slot->Rx) || slot->Rx.Header.DataUsed != bytes ||
            slot->Rx.Header.FrameExtent != bytes || slot->Rx.Header.Data != slot->Data) {
            printf("CAMERA ERROR read guest_ms=%lu bytes=%lu\n", stats.elapsed, slot->Rx.Header.DataUsed);
            break;
        }
        if (stats.elapsed <= limit && !CameraFrame(&stats, options, slot->Data, bytes, stats.elapsed)) break;
        if (stats.elapsed >= limit) {
            ok = TRUE;
            break;
        }
        if (!cameraSubmit(pin, slot, bytes)) break;
    }
done:
    if (pin) {
        ULONG failed = failures;
        stopPin(pin);
        if (!closeCapture(pin) || failures != failed) ok = FALSE;
    }
    if (filter != INVALID_HANDLE_VALUE && !closeCapture(filter)) ok = FALSE;
    for (i = 0; i < depth; ++i) {
        if (slots[i].Pending && WaitForSingleObject(slots[i].Ov.hEvent, CAMERA_WAIT_MS) != WAIT_OBJECT_0) {
            printf("CAMERA ERROR read-still-pending\n");
            CameraVerdict(&stats, options, FALSE);
            ExitProcess(1);
        }
        if (slots[i].Ov.hEvent) CloseHandle(slots[i].Ov.hEvent);
        if (slots[i].Data) VirtualFree(slots[i].Data, 0, MEM_RELEASE);
    }
    return CameraVerdict(&stats, options, ok) ? 0 : 1;
}

/* ------------------------------------------------------------- bad buffers */

/* decommitted: committed and then decommitted, its range kept reserved so
 * that no later allocation of the program takes it again. */
static BYTE *decommitted, *reserved, *readOnly;
static HANDLE badPin;

/* One read with a bad frame (kind 0 to 3) or a bad header array (kind 4):
 * the Win32 error it ended with, 0 when it succeeded. */
static DWORD badRead(ULONG kind, KSSTREAM_HEADER *h)
{
    OVERLAPPED ov;
    DWORD n = 0, error = 0;
    void *headers = h;
    memset(h, 0, HEADER_BYTES);
    h->Size = HEADER_BYTES;
    h->FrameExtent = WKSP_FRAME_BYTES;
    switch (kind) {
    case 0: h->Data = decommitted + 3; break;
    case 1: h->Data = reserved + 3; break;
    case 2: h->Data = readOnly + 3; break;
    case 3: h->Data = (PVOID)(gateway ? 0xC0001003UL : 0x80001003UL); break;
    default: h->Data = readOnly; headers = decommitted + 0x100; break;
    }
    if (gateway) {
        WK_VIDEO_READ_HANDLE read;
        if (kind == 4)
            return DeviceIoControl(badPin, IOCTL_KS_READ_STREAM, NULL, 0, headers, HEADER_BYTES, &n, NULL) ?
                   0 : GetLastError();
        error = WkVideoSubmit(badPin, &read, 0, 1, &h->FrameExtent);
        if (!error) {
            error = WkVideoFinish(&read, 5000, 0, 1, h, &n);
            if (error == ERROR_TIMEOUT) WkVideoRelease(&read, FALSE);
        }
        return error;
    }
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!DeviceIoControl(badPin, IOCTL_KS_READ_STREAM, NULL, 0, headers, HEADER_BYTES, &n, &ov)) {
        error = GetLastError();
        if (error == ERROR_IO_PENDING) error = GetOverlappedResult(badPin, &ov, &n, TRUE) ? 0 : GetLastError();
    }
    CloseHandle(ov.hEvent);
    return error;
}

static DWORD WINAPI badThread(LPVOID context)
{
    ULONG which = (ULONG)context, i, wrong = 0, kind = 0;
    DWORD first = 0;
    KSSTREAM_HEADER *h = VirtualAlloc(NULL, 4096, MEM_COMMIT, PAGE_READWRITE);
    char what[48], d[96];
    if (!h) return 1;
    for (i = 0; i < 100; ++i) {
        DWORD error = badRead(i % 5, h);
        DWORD expected = gateway ? (i % 5 == 4 ? ERROR_NOT_SUPPORTED : ERROR_INVALID_PARAMETER) :
                         ERR_INVALID_USER_BUFFER;
        if (error != expected && !wrong++) { first = error; kind = i % 5; }
    }
    VirtualFree(h, 0, MEM_RELEASE);
    sprintf(what, "thread %lu: 100 reads with bad buffers", which);
    sprintf(d, "%lu unexpected results (first: kind %lu, error %lu)", wrong, kind, first);
    result(!wrong, what, d);
    return 0;
}

static void testBad(void)
{
    HANDLE filter, thread[2];
    DWORD id, old;
    LONG status;
    ULONG i;
    if (!runningPin(&filter, &badPin, KSSTATE_RUN)) return;
    decommitted = VirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_NOACCESS);
    reserved = VirtualAlloc(NULL, 0x10000, MEM_RESERVE, PAGE_NOACCESS);
    readOnly = VirtualAlloc(NULL, 0x10000, MEM_COMMIT, PAGE_READWRITE);
    if (!decommitted || !reserved || !readOnly || !VirtualAlloc(decommitted, 0x10000, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualFree(decommitted, 0x10000, MEM_DECOMMIT) || !VirtualProtect(readOnly, 0x10000, PAGE_READONLY, &old)) {
        result(0, "bad buffers", "the memory could not be set up");
        stopPin(badPin);
        closeCapture(badPin);
        closeCapture(filter);
        return;
    }
    for (i = 0; i < 2; ++i) {
        thread[i] = CreateThread(NULL, 0, badThread, (LPVOID)i, 0, &id);
        if (!thread[i]) result(0, "bad buffers", "no thread");
    }
    for (i = 0; i < 2; ++i)
        if (thread[i]) { WaitForSingleObject(thread[i], INFINITE); CloseHandle(thread[i]); }
    prepare(0, 1, WKSP_FRAME_BYTES, 301);
    submit(badPin, 0);
    status = await(0, 10000);
    if (status == ST_PENDING) result(0, "a read after the bad buffers", "not answered in 10 s");
    else checkRead(0, status, 1, NULL, "a read after the bad buffers");
    stopPin(badPin);
    closeCapture(badPin);
    closeCapture(filter);
    VirtualFree(decommitted, 0, MEM_RELEASE);
    VirtualFree(reserved, 0, MEM_RELEASE);
    VirtualFree(readOnly, 0, MEM_RELEASE);
}


/* Full paths identify the specific files selected for the reading. */
static int testLibrary(const char *path, const char *reference, BOOL expectDifferent)
{
    BYTE actual[1024], expected[1024];
    DWORD got, want;
    BOOL readBoth = FALSE, ok = FALSE;
    HANDLE installed = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    HANDLE source = CreateFile(reference, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (installed != INVALID_HANDLE_VALUE && source != INVALID_HANDLE_VALUE) {
        while (ReadFile(installed, actual, sizeof(actual), &got, NULL) &&
               ReadFile(source, expected, sizeof(expected), &want, NULL)) {
            if (got && want) readBoth = TRUE;
            if (got != want || memcmp(actual, expected, got)) {
                ok = readBoth && expectDifferent;
                break;
            }
            if (!got) { ok = readBoth && !expectDifferent; break; }
        }
    }
    if (source != INVALID_HANDLE_VALUE) CloseHandle(source);
    if (installed != INVALID_HANDLE_VALUE) CloseHandle(installed);
    if (expectDifferent)
        printf("STRMTEST: %s %s differs from %s\n", ok ? "PASS" : "FAIL", path, reference);
    else
        printf("STRMTEST: %s %s %s the package image\n", ok ? "PASS" : "FAIL", path,
               ok ? "matches" : "could not be matched to");
    return ok ? 0 : 1;
}

/* ------------------------------------------------------------- main */

static void testLarge(void)
{
    HANDLE filter, pin = NULL;
    KSDATAFORMAT format;
    KSSTREAM_HEADER h;
    WK_VIDEO_READ_HANDLE read;
    BYTE *buffer;
    ULONG number, extent = WKSP_LARGE_FRAME_BYTES;
    DWORD got, error = ERROR_INVALID_DATA;
    if (!gateway) {
        result(0, "large capture requires the WDMKIT transport", "");
        return;
    }
    filter = openFilter();
    if (filter == INVALID_HANDLE_VALUE) return;
    buffer = VirtualAlloc(NULL, extent + 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    ourRange(&format);
    format.SampleSize = extent;
    if (buffer && createPin(filter, &format, &pin) == ST_SUCCESS &&
        setState(pin, KSSTATE_ACQUIRE) && setState(pin, KSSTATE_PAUSE) && setState(pin, KSSTATE_RUN)) {
        memset(&h, 0, sizeof(h));
        h.Size = sizeof(h);
        h.FrameExtent = extent;
        h.Data = buffer + 1;
        buffer[0] = buffer[extent + 1] = 0x5a;
        error = WkVideoSubmit(pin, &read, 0, 1, &extent);
        if (!error) {
            error = WkVideoFinish(&read, 15000, 0, 1, &h, &got);
            if (error == ERROR_TIMEOUT) WkVideoRelease(&read, FALSE);
        }
        result(!error && got == sizeof(h) && h.Data == buffer + 1 && h.DataUsed == extent &&
               wkspCheck(h.Data, h.DataUsed, &number) == WKSP_GOOD &&
               buffer[0] == 0x5a && buffer[extent + 1] == 0x5a,
               "614400-byte patterned sample and sentinels", "");
    } else result(0, "open and run the large-frame test pin", "");
    if (pin) {
        stopPin(pin);
        closeCapture(pin);
    }
    closeCapture(filter);
    if (buffer) VirtualFree(buffer, 0, MEM_RELEASE);
}

static BOOL aliasChild(const WK_GATE_TOKEN *first)
{
    STARTUPINFO startup;
    PROCESS_INFORMATION child;
    char exe[MAX_PATH], command[MAX_PATH + WK_GATE_NAME_CHARS + 64];
    DWORD code;
    BOOL ok;
    if (!GetModuleFileName(NULL, exe, sizeof(exe))) return FALSE;
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    sprintf(command, "\"%s\" /path \"%s\" alias-child %lu %lu %lu", exe, filterPath,
            first->Slot, first->GenerationLow, first->GenerationHigh);
    if (!CreateProcess(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &child)) return FALSE;
    ok = WaitForSingleObject(child.hProcess, 15000) == WAIT_OBJECT_0 &&
         GetExitCodeProcess(child.hProcess, &code) && !code;
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return ok;
}

static int checkParentBinding(const char *slot, const char *low, const char *high)
{
    WK_GATE_TOKEN own, foreign;
    HANDLE filter;
    BOOL ok;
    if (!gateway) return 2;
    foreign.Slot = strtoul(slot, NULL, 10);
    foreign.GenerationLow = strtoul(low, NULL, 10);
    foreign.GenerationHigh = strtoul(high, NULL, 10);
    if (!foreign.Slot || foreign.Slot > WK_GATE_MAX_HANDLES) return 2;
    filter = openFilter();
    if (filter == INVALID_HANDLE_VALUE) return 1;
    ok = WkVideoBindingToken(filter, &own) && !WkVideoCheckFilterBinding(filter, &own) &&
         WkVideoCheckFilterBinding(filter, &foreign) == ERROR_INVALID_HANDLE;
    closeCapture(filter);
    return ok ? 0 : 1;
}

static void testAlias(void)
{
    HANDLE a, b, duplicate, old;
    WK_GATE_TOKEN first, second;
    DWORD error, attempt;
    char detail[80];
    if (!gateway) {
        result(0, "aliasing test requires the WDMKIT transport", "");
        return;
    }
    a = openFilter();
    if (a == INVALID_HANDLE_VALUE) return;
    b = openFilter();
    if (b == INVALID_HANDLE_VALUE) {
        closeCapture(a);
        return;
    }
    if (!WkVideoBindingToken(a, &first) || !WkVideoBindingToken(b, &second)) {
        result(0, "both live filter tokens available", "");
        goto closeBoth;
    }
    result(!WkVideoCheckFilterBinding(a, &first) && !WkVideoCheckFilterBinding(b, &second) &&
           WkVideoCheckFilterBinding(a, &second) == ERROR_INVALID_HANDLE &&
           WkVideoCheckFilterBinding(b, &first) == ERROR_INVALID_HANDLE,
           "two live WDMKIT handles use distinct bindings", "");
    result(aliasChild(&first) && !WkVideoCheckFilterBinding(a, &first),
           "two live processes keep their own WDMKIT bindings", "");
    if (DuplicateHandle(GetCurrentProcess(), a, GetCurrentProcess(), &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        error = WkVideoCheckFilterBinding(duplicate, &first);
        sprintf(detail, "original %08lx duplicate %08lx property error %lu", (ULONG)a, (ULONG)duplicate, error);
        result(error == ERROR_INVALID_HANDLE, "duplicate does not address the original binding", detail);
        CloseHandle(duplicate);
        result(!WkVideoCheckFilterBinding(a, &first), "closing duplicate leaves original usable", "");
    } else {
        sprintf(detail, "DuplicateHandle error %lu", GetLastError());
        result(0, "duplicate handle unavailable", detail);
    }
    old = b;
    closeCapture(b);
    for (attempt = 0; attempt < 16; ++attempt) {
        b = openFilter();
        if (b == old || b == INVALID_HANDLE_VALUE) break;
        closeCapture(b);
        b = INVALID_HANDLE_VALUE;
        Sleep(20);
    }
    sprintf(detail, "original %08lx reopened %08lx", (ULONG)old, (ULONG)b);
    result(b == old && WkVideoCheckFilterBinding(b, &second) == ERROR_INVALID_HANDLE,
           "old token refused on the reused handle number", detail);
closeBoth:
    if (b != INVALID_HANDLE_VALUE) closeCapture(b);
    closeCapture(a);
}

static void testRecovery(void)
{
    HANDLE filter, pin;
    WK_GATE_TOKEN filterToken, pinToken;
    ULONG i, held = 0, next = 0xffffffffUL;
    if (!gateway || !runningPin(&filter, &pin, KSSTATE_PAUSE)) return;
    if (WkVideoBindingToken(filter, &filterToken) && WkVideoBindingToken(pin, &pinToken))
        printf("STRMTEST: recovery filter slot %lu pin slot %lu\n", filterToken.Slot, pinToken.Slot);
    for (i = 0; i < WK_GATE_VIDEO_MAX_READS; ++i) {
        prepare(i, 1, WKSP_FRAME_BYTES, 400 + i);
        if (submit(pin, i) && await(i, 0) == ST_PENDING) ++held;
    }
    result(held == WK_GATE_VIDEO_MAX_READS, "all seven gateway read places available to a new client", "");
    if (setState(pin, KSSTATE_RUN)) {
        for (i = 0; i < WK_GATE_VIDEO_MAX_READS; ++i)
            checkRead(i, await(i, 10000), 1, &next, "patterned sample on a recovered read place");
    }
    stopPin(pin);
    closeCapture(pin);
    closeCapture(filter);
}

static void testBlockedExit(void)
{
    HANDLE filter, pin, waiter;
    WK_VIDEO_WAIT_CALL call;
    WK_GATE_TOKEN filterToken, pinToken;
    DWORD id;
    if (!gateway) {
        result(0, "blocked exit requires the WDMKIT transport", "");
        return;
    }
    if (!runningPin(&filter, &pin, KSSTATE_PAUSE)) return;
    prepare(0, 1, WKSP_FRAME_BYTES, 99);
    if (submit(pin, 0) && await(0, 0) == ST_PENDING) {
        call.Read = reads[0].Video;
        call.Count = 1;
        call.Entered = CreateEvent(NULL, TRUE, FALSE, NULL);
        waiter = call.Entered ? CreateThread(NULL, 0, WkVideoWaitThread, &call, 0, &id) : NULL;
        if (waiter && waitOwned(&call) && WkVideoBindingToken(filter, &filterToken) &&
            WkVideoBindingToken(pin, &pinToken)) {
            printf("STRMTEST: exit filter slot %lu pin slot %lu\n", filterToken.Slot, pinToken.Slot);
            printf("STRMTEST: exiting with WAIT blocked and pin and filter open\n");
            ExitProcess(0);
        }
        /* The call context is on this stack until the waiter returns. */
        if (waiter) {
            WkVideoCancel(&call.Read);
            WaitForSingleObject(waiter, INFINITE);
            CloseHandle(waiter);
        }
        if (call.Entered) CloseHandle(call.Entered);
    }
    result(0, "a WAIT blocked at process exit", "");
    closeCapture(pin);
    closeCapture(filter);
}

/* Raw status and Information matter for the DDK's fallback and sizing
 * cases. Both handles are asynchronous. Keep the buffers until completion. */
static LONG section11Io(NTDEVICECONTROL send, HANDLE h, ULONG code, void *in, ULONG inBytes,
                        void *out, ULONG bytes, ULONG *got)
{
    HANDLE event = CreateEvent(NULL, TRUE, FALSE, NULL);
    IOSB io = {0, 0};
    LONG status;
    *got = 0;
    if (!event) return (LONG)0xc000009aUL;
    status = send(h, event, NULL, NULL, &io, code, in, inBytes, out, bytes);
    if (status == 0x103) {
        WaitForSingleObject(event, INFINITE);
        status = io.Status;
    }
    CloseHandle(event);
    *got = io.Information;
    return status;
}

static void section11Result(const char *name, const char *check, int ok, LONG status, ULONG value)
{
    if (!ok) ++failures;
    printf("%s %s status=%08lx value=%lu %s\n", name, check, (ULONG)status, value, ok ? "PASS" : "FAIL");
    fflush(stdout);
}

static void section11Unknown(NTDEVICECONTROL send, HANDLE h, const char *name, ULONG reply)
{
    ULONG token = WKST_TOKEN, out = 0, got;
    LONG status;
    status = section11Io(send, h, WKST_ECHO, &token, sizeof(token), &out, sizeof(out), &got);
    section11Result(name, "original IOCTL and buffered payload", status == 0 && got == sizeof(out) && out == reply,
                    status, out);
    status = section11Io(send, h, WKST_REFUSE, &token, sizeof(token), &out, sizeof(out), &got);
    section11Result(name, "minidriver refusal", status == (LONG)0xc0000022UL, status, got);
    status = section11Io(send, h, WKST_UNHANDLED, &token, sizeof(token), &out, sizeof(out), &got);
    section11Result(name, "NOT_IMPLEMENTED maps to INVALID_DEVICE_REQUEST", status == (LONG)0xc0000010UL,
                    status, got);
}

static void section11Formats(NTDEVICECONTROL send, HANDLE pin, const KSDATAFORMAT *opened)
{
    const char *name = "SRB_GET_DATA_FORMAT";
    KSPROPERTY query = {{0}, 2, 1};  /* DDk KS connection DATAFORMAT, GET */
    union {
        KSDATAFORMAT Format;
        BYTE Bytes[sizeof(KSDATAFORMAT) + WKST_FORMAT_EXTRA];
    } out;
    ULONG got;
    LONG status;
    query.Set = KSPROPSETID_Connection;
    memset(&out, 0, sizeof(out));
    status = section11Io(send, pin, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, sizeof(out.Format), &got);
    section11Result(name, "minidriver format overrides cache", status == 0 && got == sizeof(out.Format) &&
                    out.Format.FormatSize == sizeof(out.Format) && out.Format.SampleSize == WKST_FORMAT_SAMPLE &&
                    sameGuid(&out.Format.MajorFormat, &opened->MajorFormat) &&
                    sameGuid(&out.Format.SubFormat, &opened->SubFormat) &&
                    sameGuid(&out.Format.Specifier, &opened->Specifier), status, got);
    status = section11Io(send, pin, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, sizeof(out.Format) + 1, &got);
    section11Result(name, "NOT_IMPLEMENTED cache bytes", status == 0 && got == sizeof(out.Format) &&
                    !memcmp(&out.Format, opened, sizeof(*opened)), status, got);
    status = section11Io(send, pin, IOCTL_KS_PROPERTY, &query, sizeof(query), NULL, 0, &got);
    section11Result(name, "zero output reports minidriver-required size",
                    status == (LONG)0x80000005UL && got == sizeof(out.Bytes), status, got);
    status = section11Io(send, pin, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, sizeof(out.Format) - 1, &got);
    /* NT may leave the caller's IOSB untouched for an error completion. */
    section11Result(name, "short output refuses with BUFFER_TOO_SMALL", status == (LONG)0xc0000023UL &&
                    (got == 0 || got == sizeof(out.Bytes)), status, got);
    status = section11Io(send, pin, IOCTL_KS_PROPERTY, &query, sizeof(query), &out, sizeof(out.Format) + 2, &got);
    section11Result(name, "minidriver error propagates", status == (LONG)0xc0000185UL, status, got);
}

static void section11Report(const WKST_REPORT *report)
{
    static const char *const names[WKST_CALLBACKS] = {"Low", "LowToHigh", "High", "Dispatch", "last Low"};
    static const char *const power[WKST_POWER_CASES] = {"SUCCESS", "NOT_IMPLEMENTED", "IO_DEVICE_ERROR", "other failure"};
    static const ULONG down[WKST_POWER_CASES] = {0, 0, 0xc0000185UL, 0};
    ULONG i;
    int fifo = report->PriorityCount == WKST_CALLBACKS;
    for (i = 0; i < WKST_CALLBACKS; ++i) fifo = fifo && (report->Priority[i] >> 8) == i + 1;
    section11Result("StreamClassCallAtNewPriority", "five callbacks FIFO", fifo, 0, report->PriorityCount);
    section11Result("StrMiniPriorityRoutine", "connected adapter DIRQL", report->Connected && report->Dirql > 2,
                    0, report->Dirql);
    for (i = 0; i < WKST_CALLBACKS; ++i) {
        ULONG n, observed = 0;
        ULONG want = (i == 1 || i == 2) ? report->Dirql : i == 3 ? 2 : 0;
        for (n = 0; n < WKST_CALLBACKS; ++n)
            if ((report->Priority[n] >> 8) == i + 1) observed = report->Priority[n];
        section11Result("StrMiniPriorityRoutine", names[i],
                        observed && (observed & 0xff) == want && ((i != 1 && i != 2) ||
                        (report->Connected && report->Dirql > 2)), 0, observed);
    }
    section11Result("SRB_UNKNOWN_STREAM_COMMAND", "fallback callback reached", report->PinUnhandled == 1,
                    0, report->PinUnhandled);
    section11Result("SRB_UNKNOWN_DEVICE_COMMAND", "fallback callback reached", report->DeviceUnhandled == 1,
                    0, report->DeviceUnhandled);
    section11Result("SRB_GET_DATA_FORMAT", "fallback callback reached", report->FormatFallback == 1,
                    0, report->FormatFallback);
    section11Result("SRB_GET_DATA_FORMAT", "short buffer callback reached", report->FormatSmall == 1,
                    0, report->FormatSmall);
    for (i = 0; i < WKST_POWER_CASES; ++i)
        section11Result("SRB_CHANGE_POWER_STATE", power[i], report->PowerDone &&
                        report->Power[i].DownStatus == down[i] && report->Power[i].UpStatus == 0 &&
                        report->Power[i].DownSeen == 1 && report->Power[i].UpSeen == 1,
                        (LONG)report->Power[i].DownStatus, report->Power[i].UpStatus);
}

static int testSection11(void)
{
    NTDEVICECONTROL send = (NTDEVICECONTROL)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtDeviceIoControlFile");
    HANDLE filter = INVALID_HANDLE_VALUE, pin = NULL;
    KSPROPERTY query = {WKST_SET, 0, 1};
    KSDATAFORMAT format;
    WKST_REPORT report;
    ULONG got = 0, attempt;
    LONG status = (LONG)0xc0000001UL;
    if (!gateway && ntCreateFile && send && driverName[0]) {
        for (attempt = 0; attempt < 30 && !findFilter(); ++attempt) Sleep(1000);
        if (attempt < 30) filter = openFilter();
        if (filter != INVALID_HANDLE_VALUE) {
            ourRange(&format);
            status = createPin(filter, &format, &pin);
        }
    }
    section11Result("WKSTRM", "hosted filter and pin", status == 0 && pin != NULL, status, 0);
    if (pin) {
        section11Unknown(send, filter, "SRB_UNKNOWN_DEVICE_COMMAND", WKST_DEVICE_REPLY);
        section11Unknown(send, pin, "SRB_UNKNOWN_STREAM_COMMAND", WKST_PIN_REPLY);
        section11Formats(send, pin, &format);
        for (attempt = 0; attempt < 100; ++attempt) {
            memset(&report, 0, sizeof(report));
            status = section11Io(send, pin, IOCTL_KS_PROPERTY, &query, sizeof(query), &report, sizeof(report), &got);
            if (status != 0 || got != sizeof(report) ||
                (report.PowerDone && report.PriorityCount >= WKST_CALLBACKS && report.Priority[WKST_CALLBACKS - 1]))
                break;
            Sleep(100);
        }
        section11Result("WKSTRM", "fixture report returned", status == 0 && got == sizeof(report), status, got);
        section11Report(&report);
        closeCapture(pin);
    }
    if (filter != INVALID_HANDLE_VALUE) closeCapture(filter);
    printf("RESULT %s (%lu failure(s))\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}

static const struct { const char *Name; void (*Run)(void); } tests[] = {
    { "info", testInfo }, { "run", testRun }, { "cancel", testCancel }, { "filterfirst", testFilterFirst },
    { "pending", testPending }, { "bad", testBad },
};
#define TESTS (sizeof(tests) / sizeof(tests[0]))

int main(int argc, char **argv)
{
    int i, named = 0, first = 1;
    unsigned t;
    CAMERA_OPTIONS camera = {0};
    if (argc > 1 && !stricmp(argv[1], "/seed")) {
        if (argc != 4) {
            printf("STRMTEST: /seed needs the destination and reference paths\n");
            return 2;
        }
        if (!CopyFile(argv[3], argv[2], TRUE)) {
            printf("STRMTEST: FAIL seed %s, error %lu\n", argv[2], GetLastError());
            return 1;
        }
        return testLibrary(argv[2], argv[3], FALSE);
    }
    if (argc > 1 && (!stricmp(argv[1], "/installed") || !stricmp(argv[1], "/different"))) {
        if (argc == 4) return testLibrary(argv[2], argv[3], !stricmp(argv[1], "/different"));
        printf("STRMTEST: %s needs the installed file and reference paths\n", argv[1]);
        return 2;
    }
    InitializeCriticalSection(&printLock);
    if (argc > 2 && !stricmp(argv[1], "/driver")) {
        size_t n = strlen(argv[2]);
        if (n >= sizeof(driverName)) n = sizeof(driverName) - 1;
        memcpy(driverName, argv[2], n);
        first = 3;
    }
    ntCreateFile = (NTCREATEFILE)GetProcAddress(GetModuleHandle("NTDLL.DLL"), "NtCreateFile");
    cancelIo = (CANCELIO)GetProcAddress(GetModuleHandle("KERNEL32.DLL"), "CancelIo");
    buffer = VirtualAlloc(NULL, SLOTS * SLOT_BYTES, MEM_COMMIT, PAGE_READWRITE);
    gateway = (GetVersion() & 0x8000ffffUL) == 0x80000004UL;
    if (argc - first == 1 && !stricmp(argv[first], "section11")) return testSection11();
    if (gateway && argc > 2 && !stricmp(argv[1], "/path")) {
        gatewayPath = argv[2];
        first = 3;
    }
    if (first < argc && !stricmp(argv[first], "/camera")) {
        for (i = first + 1; i + 1 < argc; i += 2)
            if (!CameraArgument(&camera, argv[i], argv[i + 1])) break;
        if (i != argc || !CameraOptions(&camera)) {
            printf("STRMTEST [/driver NAME | /path LINK] /camera /seconds N [/width W /height H /fps F]\n");
            return 2;
        }
        if (!gateway && !driverName[0]) strcpy(driverName, "rdcuvdu");
    }
    if (gateway && driverName[0]) {
        printf("STRMTEST: use /path to select a WDMKIT capture interface\n");
        return 2;
    }
    if (gateway && !WkVideoProbe()) {
        printf("STRMTEST: WDMKIT video transport unavailable\n");
        return 1;
    }
    if ((!gateway && !ntCreateFile) || !buffer) { printf("STRMTEST: no capture transport or no memory\n"); return 1; }
    if (!findFilter()) {
        if (gateway) printf("STRMTEST: no matching WDMKIT capture interface\n");
        else printf("STRMTEST: no enabled capture interface of %s under HKLM\\%s\n",
                    driverName[0] ? driverName : "wkstrm*", HOST_KEY);
        return 1;
    }
    if (camera.seconds) return captureCamera(&camera);
    if (argc - first == 4 && !stricmp(argv[first], "alias-child"))
        return checkParentBinding(argv[first + 1], argv[first + 2], argv[first + 3]);
    for (i = first; i < argc; ++i) {
        if (!stricmp(argv[i], "recover")) {
            testRecovery();
            named = 1;
            continue;
        }
        if (!stricmp(argv[i], "large")) {
            testLarge();
            named = 1;
            continue;
        }
        if (!stricmp(argv[i], "alias")) {
            testAlias();
            named = 1;
            continue;
        }
        if (!stricmp(argv[i], "exit-blocked")) {
            testBlockedExit();
            named = 1;
            continue;
        }
        if (!stricmp(argv[i], "camera")) {
            testCamera();
            named = 1;
            continue;
        }
        if (!stricmp(argv[i], "remove")) {
            testRemove();
            named = 1;
            continue;
        }
        for (t = 0; t < TESTS; ++t)
            if (!stricmp(argv[i], tests[t].Name)) break;
        if (t == TESTS) { printf("STRMTEST: no test %s\n", argv[i]); return 2; }
        printf("-- %s\n", tests[t].Name);
        tests[t].Run();
        named = 1;
    }
    if (!named)
        for (t = 0; t < TESTS; ++t) {
            printf("-- %s\n", tests[t].Name);
            tests[t].Run();
        }
    printf("STRMTEST: %lu checks, %lu failed\n", checks, failures);
    return failures ? 1 : 0;
}
