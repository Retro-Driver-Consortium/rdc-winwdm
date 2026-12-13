/* Win32 video marshalling for record 0053.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "gate_video_client.h"

typedef struct { HANDLE Handle; WK_GATE_TOKEN Token; } BINDING;
static BINDING bindings[WK_GATE_MAX_HANDLES];
static CRITICAL_SECTION bindingLock;
static const DWORD readWrite = WK_GATE_READ_DATA | WK_GATE_WRITE_DATA;

typedef char wkVideoClientHeader[sizeof(WK_VIDEO_HEADER_VIEW) == 48 &&
    sizeof(WK_VIDEO_HEADER_EX_VIEW) == 112 ? 1 : -1];

static DWORD dioc(HANDLE h, DWORD code, const void *in, DWORD bytes, void *out, DWORD capacity, DWORD *got)
{
    *got = 0;
    return DeviceIoControl(h, code, (void *)in, bytes, out, capacity, got, NULL) ? 0 : GetLastError();
}

static void header(WK_GATE_VIDEO_HEADER *h, ULONG bytes)
{
    h->Version = WK_GATE_VIDEO_LEVEL;
    h->Bytes = bytes;
}

HANDLE WkVideoGateway(void)
{
    return CreateFileA("\\\\.\\WDMKIT", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
}

BOOL WkVideoProbe(void)
{
    HANDLE h = WkVideoGateway();
    WK_GATE_INFO base;
    WK_GATE_VIDEO_INFO info;
    DWORD got, error;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    error = dioc(h, WK_GATE_VERSION, NULL, 0, &base, sizeof(base), &got);
    if (!error && got == sizeof(base) && base.Version == WK_GATE_LEVEL) {
        error = dioc(h, WK_GATE_VIDEO_VERSION, NULL, 0, &info, sizeof(info), &got);
        if (!error && WK_GATE_VIDEO_CAPABLE(info, got)) {
            CloseHandle(h);
            InitializeCriticalSection(&bindingLock);
            return TRUE;
        }
    }
    CloseHandle(h);
    return FALSE;
}

BOOL WkVideoFind(ULONG *next, const char *selected, char *name)
{
    static const WK_GATE_INTERFACES_REQUEST capture = {
        0x65e8773d,0x8f56,0x11d0,{0xa3,0xb9,0,0xa0,0xc9,0x22,0x31,0x96}, 0
    };
    HANDLE h = WkVideoGateway();
    char *list, *entry, *end;
    DWORD error, got, capacity, i;
    BOOL found = FALSE;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    error = dioc(h, WK_GATE_INTERFACES, &capture, sizeof(capture), NULL, 0, &capacity);
    if (error != ERROR_MORE_DATA || capacity < 2 || capacity > WK_GATE_MAX_BUFFER) {
        CloseHandle(h);
        return FALSE;
    }
    list = VirtualAlloc(NULL, capacity, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (list) {
        error = dioc(h, WK_GATE_INTERFACES, &capture, sizeof(capture), list, capacity, &got);
        if (!error && got && got <= capacity && !list[got - 1]) {
            if (selected && !strncmp(selected, "\\\\.\\", 4)) selected += 4;
            for (i = 0, entry = list; entry < list + got && *entry; ++i, entry = end + 1) {
                end = entry;
                while (*end) ++end;
                if (i < *next || end - entry > WK_GATE_NAME_CHARS ||
                    (selected && stricmp(selected, entry))) continue;
                memcpy(name, entry, end - entry + 1);
                *next = i + 1;
                found = TRUE;
                break;
            }
        }
        VirtualFree(list, 0, MEM_RELEASE);
    }
    CloseHandle(h);
    return found;
}

static BOOL binding(HANDLE h, WK_GATE_TOKEN *token, BOOL remove)
{
    ULONG i;
    BOOL found = FALSE;
    EnterCriticalSection(&bindingLock);
    for (i = 0; i < WK_GATE_MAX_HANDLES; ++i) {
        if (!bindings[i].Handle || bindings[i].Handle != h) continue;
        *token = bindings[i].Token;
        if (remove) bindings[i].Handle = NULL;
        found = TRUE;
        break;
    }
    LeaveCriticalSection(&bindingLock);
    return found;
}

BOOL WkVideoBindingToken(HANDLE h, WK_GATE_TOKEN *token)
{
    return binding(h, token, FALSE);
}

DWORD WkVideoCheckFilterBinding(HANDLE caller, const WK_GATE_TOKEN *token)
{
    struct { WK_GATE_PROPERTY_IN Request; GUID Set; ULONG Id, Flags; } q;
    static const GUID pinSet = {0x8c134960,0x51ad,0x11cf,{0x87,0x8a,0x94,0xf8,1,0xc1,0,0}};
    DWORD pins, got, error;
    header(&q.Request.Header, sizeof(q));
    q.Request.Binding = *token;
    q.Request.PropertyBytes = sizeof(q.Set) + sizeof(q.Id) + sizeof(q.Flags);
    q.Request.DataBytes = sizeof(pins);
    q.Set = pinSet;
    q.Id = 1;       /* KSPROPERTY_PIN_CTYPES */
    q.Flags = 1;    /* KSPROPERTY_TYPE_GET */
    error = dioc(caller, WK_GATE_VIDEO_PROPERTY, &q, sizeof(q), &pins, sizeof(pins), &got);
    return !error && got != sizeof(pins) ? ERROR_INVALID_DATA : error;
}

static HANDLE bindVideo(DWORD code, void *in, ULONG bytes)
{
    WK_GATE_TOKEN token;
    HANDLE h = WkVideoGateway();
    DWORD error, got;
    ULONG i;
    if (h == INVALID_HANDLE_VALUE) return h;
    header(in, bytes);
    error = dioc(h, code, in, bytes, &token, sizeof(token), &got);
    if (!error && got == sizeof(token) && token.Slot) {
        EnterCriticalSection(&bindingLock);
        for (i = 0; i < WK_GATE_MAX_HANDLES; ++i) if (!bindings[i].Handle) break;
        if (i < WK_GATE_MAX_HANDLES) {
            bindings[i].Handle = h;
            bindings[i].Token = token;
        }
        LeaveCriticalSection(&bindingLock);
        if (i < WK_GATE_MAX_HANDLES) return h;
        dioc(h, WK_GATE_CLOSE, NULL, 0, NULL, 0, &got);
        error = ERROR_TOO_MANY_OPEN_FILES;
    }
    CloseHandle(h);
    SetLastError(error ? error : ERROR_INVALID_DATA);
    return INVALID_HANDLE_VALUE;
}

HANDLE WkVideoOpenFilter(const char *name)
{
    struct { WK_GATE_FILTER_IN Request; CHAR Name[WK_GATE_NAME_CHARS + 1]; } q;
    size_t n = strlen(name) + 1;
    if (n > sizeof(q.Name)) {
        SetLastError(ERROR_INVALID_NAME);
        return INVALID_HANDLE_VALUE;
    }
    q.Request.Access = readWrite;
    q.Request.NameBytes = n;
    memcpy(q.Name, name, n);
    return bindVideo(WK_GATE_VIDEO_OPEN_FILTER, &q, sizeof(q.Request) + n);
}

HANDLE WkVideoOpenPin(HANDLE filter, const void *connect, ULONG connectBytes, const void *format, ULONG formatBytes)
{
    struct { WK_GATE_PIN_IN Request; BYTE Bytes[WK_GATE_VIDEO_MAX_CONNECT]; } q;
    if (!binding(filter, &q.Request.Filter, FALSE)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return INVALID_HANDLE_VALUE;
    }
    if (connectBytes > sizeof(q.Bytes) || formatBytes > sizeof(q.Bytes) - connectBytes) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    q.Request.Access = readWrite;
    q.Request.ConnectBytes = connectBytes + formatBytes;
    memcpy(q.Bytes, connect, connectBytes);
    memcpy(q.Bytes + connectBytes, format, formatBytes);
    return bindVideo(WK_GATE_VIDEO_OPEN_PIN, &q, sizeof(q.Request) + q.Request.ConnectBytes);
}

BOOL WkVideoClose(HANDLE h)
{
    WK_GATE_TOKEN ignored;
    DWORD got, error;
    if (!binding(h, &ignored, TRUE)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    error = dioc(h, WK_GATE_CLOSE, NULL, 0, NULL, 0, &got);
    if (!CloseHandle(h)) return FALSE;
    if (error) SetLastError(error);
    return !error;
}

DWORD WkVideoProperty(HANDLE h, const void *prop, ULONG propBytes, void *data, ULONG bytes, DWORD *got)
{
    /* The largest accepted property is a pin descriptor and one VIDEOINFO range. */
    struct { WK_GATE_PROPERTY_IN Request; BYTE Tail[512]; } q;
    ULONG flags, tail;
    BOOL set;
    *got = 0;
    if (!binding(h, &q.Request.Binding, FALSE)) return ERROR_INVALID_HANDLE;
    if (propBytes < 24 || propBytes > sizeof(q.Tail)) return ERROR_INVALID_PARAMETER;
    memcpy(&flags, (const BYTE *)prop + 20, sizeof(flags));
    set = flags == 2;
    tail = set ? bytes : 0;
    if (tail > sizeof(q.Tail) - propBytes) return ERROR_INVALID_PARAMETER;
    q.Request.PropertyBytes = propBytes;
    q.Request.DataBytes = bytes;
    header(&q.Request.Header, sizeof(q.Request) + propBytes + tail);
    memcpy(q.Tail, prop, propBytes);
    if (tail) memcpy(q.Tail + propBytes, data, tail);
    return dioc(h, WK_GATE_VIDEO_PROPERTY, &q, q.Request.Header.Bytes,
        set ? NULL : data, set ? 0 : bytes, got);
}

DWORD WkVideoSubmit(HANDLE pin, WK_VIDEO_READ_HANDLE *read, ULONG kind, ULONG count, const ULONG *extents)
{
    struct { WK_GATE_SUBMIT_IN Request; WK_GATE_U32 Extents[WK_GATE_VIDEO_MAX_HEADERS]; } q;
    DWORD got, error;
    if (!binding(pin, &q.Request.Pin, FALSE)) return ERROR_INVALID_HANDLE;
    if (!count || count > WK_GATE_VIDEO_MAX_HEADERS) return ERROR_INVALID_PARAMETER;
    q.Request.HeaderKind = kind;
    q.Request.Count = count;
    header(&q.Request.Header, sizeof(q.Request) + count * sizeof(q.Extents[0]));
    memcpy(q.Extents, extents, count * sizeof(q.Extents[0]));
    error = dioc(pin, WK_GATE_VIDEO_SUBMIT, &q, q.Request.Header.Bytes, &read->Read, sizeof(read->Read), &got);
    if (error || got != sizeof(read->Read) || !read->Read.Slot) return error ? error : ERROR_INVALID_DATA;
    read->Pin = q.Request.Pin;
    read->Handle = pin;
    return 0;
}

static void readRequest(WK_GATE_READ_IN *q, const WK_VIDEO_READ_HANDLE *read, ULONG bytes)
{
    header(&q->Header, bytes);
    q->Pin = read->Pin;
    q->Read = read->Read;
}

DWORD WkVideoPoll(const WK_VIDEO_READ_HANDLE *read, ULONG ms, ULONG count, WK_GATE_WAIT_OUT *result)
{
    WK_GATE_WAIT_IN q;
    DWORD got, error;
    readRequest(&q.Request, read, sizeof(q));
    q.WaitMs = ms;
    error = dioc(read->Handle, WK_GATE_VIDEO_WAIT, &q, sizeof(q), result, sizeof(*result), &got);
    if (!error && (result->Count != count || got != sizeof(result->Count) + count * sizeof(result->Samples[0])))
        return ERROR_INVALID_DATA;
    return error;
}

DWORD WkVideoCancel(const WK_VIDEO_READ_HANDLE *read)
{
    WK_GATE_READ_IN q;
    DWORD got;
    readRequest(&q, read, sizeof(q));
    return dioc(read->Handle, WK_GATE_VIDEO_CANCEL, &q, sizeof(q), NULL, 0, &got);
}

DWORD WkVideoRelease(WK_VIDEO_READ_HANDLE *read, BOOL accept)
{
    WK_GATE_RELEASE_IN q;
    DWORD got, error;
    readRequest(&q.Request, read, sizeof(q));
    q.Disposition = accept ? 1 : 0;
    error = dioc(read->Handle, WK_GATE_VIDEO_RELEASE, &q, sizeof(q), NULL, 0, &got);
    if (!error || error == ERROR_INVALID_HANDLE) read->Handle = NULL;
    return error;
}

/* The destination frames belong to this request until acceptance. Publish
 * only the final headers after the gateway has consumed the read token. */
DWORD WkVideoFinish(WK_VIDEO_READ_HANDLE *read, ULONG ms, ULONG kind, ULONG count, void *headers, DWORD *got)
{
    WK_GATE_WAIT_OUT result;
    WK_GATE_DRAIN_IN q;
    ULONG i, offset, bytes;
    ULONG stride = kind ? sizeof(WK_VIDEO_HEADER_EX_VIEW) : sizeof(WK_VIDEO_HEADER_VIEW);
    DWORD error, moved;
    *got = 0;
    error = WkVideoPoll(read, ms, count, &result);
    if (error == ERROR_TIMEOUT) return error;
    if (!error) {
        readRequest(&q.Request, read, sizeof(q));
        for (i = 0; i < count && !error; ++i) {
            WK_VIDEO_HEADER_VIEW h;
            memcpy(&h, (BYTE *)headers + i * stride, sizeof(h));
            bytes = result.Samples[i].DataUsed;
            if (!bytes || bytes > h.FrameExtent) {
                error = ERROR_INVALID_DATA;
                break;
            }
            q.HeaderIndex = i;
            for (offset = 0; offset < bytes; offset += q.Length) {
                q.Offset = offset;
                q.Length = bytes - offset < WK_GATE_MAX_BUFFER ? bytes - offset : WK_GATE_MAX_BUFFER;
                error = dioc(read->Handle, WK_GATE_VIDEO_DRAIN, &q, sizeof(q), (BYTE *)h.Data + offset, q.Length, &moved);
                if (error || moved != q.Length) {
                    if (!error) error = ERROR_INVALID_DATA;
                    break;
                }
            }
        }
        if (!error) error = WkVideoRelease(read, TRUE);
    }
    if (error) {
        if (read->Handle) WkVideoRelease(read, FALSE);
        return error;
    }
    for (i = 0; i < count; ++i) {
        WK_VIDEO_HEADER_EX_VIEW h;
        const WK_GATE_SAMPLE *m = &result.Samples[i];
        memcpy(&h, (BYTE *)headers + i * stride, stride);
        h.Header.TypeSpecificFlags = m->TypeSpecificFlags;
        h.Header.OptionsFlags = m->OptionsFlags;
        h.Header.DataUsed = m->DataUsed;
        memcpy(&h.Header.PresentationTime.Time, m->PresentationTime, sizeof(m->PresentationTime));
        h.Header.PresentationTime.Numerator = m->Numerator;
        h.Header.PresentationTime.Denominator = m->Denominator;
        memcpy(&h.Header.Duration, m->Duration, sizeof(m->Duration));
        if (kind) {
            h.FrameFlags = m->FrameFlags;
            memcpy(&h.PictureNumber, m->PictureNumber, sizeof(m->PictureNumber));
            memcpy(&h.DropCount, m->DropCount, sizeof(m->DropCount));
        }
        memcpy((BYTE *)headers + i * stride, &h, stride);
    }
    *got = count * stride;
    return 0;
}

DWORD WINAPI WkVideoWaitThread(void *context)
{
    WK_VIDEO_WAIT_CALL *call = context;
    WK_GATE_WAIT_OUT result;
    SetEvent(call->Entered);
    call->Error = WkVideoPoll(&call->Read, WK_GATE_VIDEO_MAX_WAIT, call->Count, &result);
    return call->Error;
}

LONG WkVideoStatus(DWORD error)
{
    switch (error) {
    case 0: return 0;
    case ERROR_TIMEOUT: return 0x00000103L;             /* pending */
    case ERROR_OPERATION_ABORTED:
    case ERROR_INVALID_HANDLE: return (LONG)0xC0000120UL; /* cancelled or closed */
    case ERROR_DEVICE_NOT_CONNECTED: return (LONG)0xC00002B6UL;
    default: return (LONG)(0x80000000UL | error);
    }
}
