/* Hosted Kernel Streaming client for the Win16 PM API (record 0049).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "vxd_host.h"
#ifdef WK_AUDIO_HOST_TEST
#include "../qa/winmm95_ks.h"
#else
#include <ks.h>
#include <windef.h>
#include <tchar.h>
#define NOBITMAP
#include <mmreg.h>
#include <ksmedia.h>
#endif
#include "vxd_audio_pm.h"

#define AUDIO_STREAMS 32
#define AUDIO_PACKETS 8
#define AUDIO_RANGE_BYTES 8192

typedef struct {
    KSSTREAM_HEADER Header;
    KEVENT Done;
    PIRP Irp;
    ULONG Packet, Offset, Limit;
    UCHAR Data[WK_AUDIO_MAX_DATA];
} PACKET;

typedef struct {
    ULONG Id, Devnode, Direction, FrameBytes, Rate, TimeMs;
    PDEVICE_OBJECT Pdo;
    PFILE_OBJECT Filter, Pin;
    KSSTATE State;
    unsigned First, Count;
    PACKET *Packets[AUDIO_PACKETS];
} STREAM;

typedef struct {
    KSDATAFORMAT Format;
    WAVEFORMATEX Wave;
    UCHAR Padding[6];
} PCM_FORMAT;

static const GUID pinSet = { STATIC_KSPROPSETID_Pin };
static const GUID connectionSet = { STATIC_KSPROPSETID_Connection };
static const GUID streamSet = { STATIC_KSINTERFACESETID_Standard };
static const GUID mediumSet = { STATIC_KSMEDIUMSETID_Standard };
static const GUID audio = { STATIC_KSDATAFORMAT_TYPE_AUDIO };
static const GUID pcm = { STATIC_KSDATAFORMAT_SUBTYPE_PCM };
static const GUID wave = { STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX };
static const GUID music = { STATIC_KSDATAFORMAT_TYPE_MUSIC };
static const GUID midi = { STATIC_KSDATAFORMAT_SUBTYPE_MIDI };
static const GUID none = { STATIC_KSDATAFORMAT_SPECIFIER_NONE };
static const WCHAR pinPrefix[] = KSSTRING_Pin L"\\";
static STREAM streams[AUDIO_STREAMS];
static ULONG nextGeneration;
static BOOLEAN closing, working;
static KEVENT released;

PDEVICE_OBJECT WkPnpAudioFilter(PDEVICE_OBJECT owner, ULONG after, WK_AUDIO_PIN *pin, UNICODE_STRING *reference);
PDEVICE_OBJECT WkPnpMediaPin(const WK_AUDIO_REQUEST *request);
ULONG WkPnpMediaCall(ULONG op, WK_AUDIO_REQUEST *request);
ULONGLONG WK_CDECL WkVmmGetDescriptor(ULONG selector, ULONG vm, ULONG flags);
ULONG WK_CDECL WkVmmSelectorMapFlat(ULONG vm, ULONG selector, ULONG flags);

static VOID copy(PVOID out, const VOID *in, ULONG n)
{
    PUCHAR d = out;
    const UCHAR *s = in;
    while (n--) *d++ = *s++;
}

static VOID zero(PVOID out, ULONG n)
{
    PUCHAR d = out;
    while (n--) *d++ = 0;
}

static BOOLEAN eq(const GUID *a, const GUID *b)
{
    const ULONG *x = (const ULONG *)a, *y = (const ULONG *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

static BOOLEAN midiDirection(ULONG direction) { return direction >= WK_AUDIO_MIDI_OUT; }
static BOOLEAN capture(ULONG direction) { return (direction & 1) != 0; }

static PIRP controlIrp(PFILE_OBJECT file, ULONG code, PVOID in, ULONG inBytes, PVOID out, ULONG outBytes)
{
    PIRP irp = WvIoAllocateIrp(WvIoGetAttachedDevice(file->DeviceObject)->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    if (!irp) return NULL;
    irp->RequestorMode = KernelMode;
    irp->UserBuffer = out;
    irp->Tail.Overlay.OriginalFileObject = file;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    next->FileObject = file;
    next->Parameters.DeviceIoControl.Type3InputBuffer = in;
    next->Parameters.DeviceIoControl.InputBufferLength = inBytes;
    next->Parameters.DeviceIoControl.OutputBufferLength = outBytes;
    next->Parameters.DeviceIoControl.IoControlCode = code;
    return irp;
}

static NTSTATUS property(PFILE_OBJECT file, PVOID in, ULONG inBytes, PVOID out, ULONG outBytes, ULONG *used)
{
    PIRP irp = controlIrp(file, IOCTL_KS_PROPERTY, in, inBytes, out, outBytes);
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    status = WkIoSendAndWait(file->DeviceObject, irp);
    if (used) *used = irp->IoStatus.Information;
    WvIoFreeIrp(irp);
    return status;
}

static NTSTATUS getPin(PFILE_OBJECT file, ULONG pin, ULONG id, PVOID data, ULONG bytes, ULONG *used)
{
    KSP_PIN p;
    p.Property.Set = pinSet;
    p.Property.Id = id;
    p.Property.Flags = KSPROPERTY_TYPE_GET;
    p.PinId = pin;
    p.Reserved = 0;
    return property(file, &p, sizeof(p), data, bytes, used);
}

static BOOLEAN pinId(PFILE_OBJECT file, ULONG pin, ULONG propertyId, const GUID *set)
{
    struct { KSMULTIPLE_ITEM List; KSIDENTIFIER Ids[16]; } ids;
    ULONG i, used;
    if (!NT_SUCCESS(getPin(file, pin, propertyId, &ids, sizeof(ids), &used)) ||
        used < sizeof(ids.List) || used > sizeof(ids) ||
        ids.List.Size > used || ids.List.Size < sizeof(ids.List) ||
        ids.List.Count > (ids.List.Size - sizeof(ids.List)) / sizeof(ids.Ids[0])) return FALSE;
    if (!ids.List.Count) return TRUE;  /* KsValidateConnectRequest uses standard defaults. */
    for (i = 0; i < ids.List.Count; ++i)
        if (ids.Ids[i].Id == 0 && eq(&ids.Ids[i].Set, set)) return TRUE;
    return FALSE;
}

static BOOLEAN validPcm(const WK_AUDIO_PCM *f)
{
    return f->Rate >= 1000 && f->Rate <= 192000 &&
           (f->Channels == 1 || f->Channels == 2) && (f->Bits == 8 || f->Bits == 16);
}

static VOID makePcm(PCM_FORMAT *f, const WK_AUDIO_PCM *pcmInfo)
{
    zero(f, sizeof(*f));
    f->Format.FormatSize = sizeof(*f);
    f->Format.MajorFormat = audio;
    f->Format.SubFormat = pcm;
    f->Format.Specifier = wave;
    f->Wave.wFormatTag = 1;
    f->Wave.nSamplesPerSec = pcmInfo->Rate;
    f->Wave.nChannels = pcmInfo->Channels;
    f->Wave.wBitsPerSample = pcmInfo->Bits;
    f->Wave.nBlockAlign = (USHORT)(pcmInfo->Channels * pcmInfo->Bits / 8);
    f->Wave.nAvgBytesPerSec = pcmInfo->Rate * f->Wave.nBlockAlign;
    f->Format.SampleSize = f->Wave.nBlockAlign;
}

static BOOLEAN intersect(PFILE_OBJECT file, ULONG pin, const WK_AUDIO_PCM *want, WK_AUDIO_PCM *agreed)
{
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM Items; KSDATARANGE_AUDIO Range; ULONG Pad; } query;
    PCM_FORMAT format;
    ULONG used;
    zero(&query, sizeof(query));
    query.Pin.Property.Set = pinSet;
    query.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    query.Pin.Property.Flags = KSPROPERTY_TYPE_GET;
    query.Pin.PinId = pin;
    query.Items.Size = sizeof(query) - sizeof(query.Pin);
    query.Items.Count = 1;
    query.Range.DataRange.FormatSize = sizeof(query.Range);
    query.Range.DataRange.MajorFormat = audio;
    query.Range.DataRange.SubFormat = pcm;
    query.Range.DataRange.Specifier = wave;
    query.Range.MaximumChannels = want->Channels;
    query.Range.MinimumBitsPerSample = query.Range.MaximumBitsPerSample = want->Bits;
    query.Range.MinimumSampleFrequency = query.Range.MaximumSampleFrequency = want->Rate;
    if (!NT_SUCCESS(property(file, &query, sizeof(query), &format, sizeof(format), &used)) ||
        used < FIELD_OFFSET(PCM_FORMAT, Padding) || used > sizeof(format) ||
        format.Format.FormatSize > used || format.Format.FormatSize < FIELD_OFFSET(PCM_FORMAT, Padding) ||
        !eq(&format.Format.MajorFormat, &audio) || !eq(&format.Format.SubFormat, &pcm) ||
        !eq(&format.Format.Specifier, &wave) || format.Wave.wFormatTag != 1 || format.Wave.cbSize) return FALSE;
    agreed->Rate = format.Wave.nSamplesPerSec;
    agreed->Channels = format.Wave.nChannels;
    agreed->Bits = format.Wave.wBitsPerSample;
    return validPcm(agreed) && format.Wave.nBlockAlign == agreed->Channels * agreed->Bits / 8 &&
           format.Wave.nAvgBytesPerSec == agreed->Rate * format.Wave.nBlockAlign;
}

/* KSMULTIPLE_ITEM plus 8-byte-aligned KSDATARANGEs (DDK ks.h). */
static ULONG signature(PFILE_OBJECT file, ULONG pin, ULONG direction, const WK_AUDIO_PCM *want,
                       WK_AUDIO_PCM *agreed)
{
    ULONG value, used, at, i, result = WK_AUDIO_STALE;
    KSMULTIPLE_ITEM *list;
    BOOLEAN isMidi = midiDirection(direction), exactTried = FALSE;
    if (!NT_SUCCESS(getPin(file, pin, KSPROPERTY_PIN_DATAFLOW, &value, sizeof(value), &used)) ||
        used != sizeof(value) || value != (ULONG)(capture(direction) ? KSPIN_DATAFLOW_OUT : KSPIN_DATAFLOW_IN))
        return result;
    if (!NT_SUCCESS(getPin(file, pin, KSPROPERTY_PIN_COMMUNICATION, &value, sizeof(value), &used)) ||
        used != sizeof(value) || (value != KSPIN_COMMUNICATION_SINK && value != KSPIN_COMMUNICATION_BOTH) ||
        !pinId(file, pin, KSPROPERTY_PIN_INTERFACES, &streamSet) ||
        !pinId(file, pin, KSPROPERTY_PIN_MEDIUMS, &mediumSet)) return result;
    list = WkPoolAllocate(AUDIO_RANGE_BYTES);
    if (!list) return WK_AUDIO_NO_MEMORY;
    if (!NT_SUCCESS(getPin(file, pin, KSPROPERTY_PIN_DATARANGES, list, AUDIO_RANGE_BYTES, &used)) ||
        used < sizeof(*list) || used > AUDIO_RANGE_BYTES || list->Size > used || list->Size < sizeof(*list))
        goto done;
    at = sizeof(*list);
    for (i = 0; i < list->Count; ++i) {
        const KSDATARANGE *r;
        if (at > list->Size || list->Size - at < sizeof(*r)) goto done;
        r = (const KSDATARANGE *)((const UCHAR *)list + at);
        if (r->FormatSize < sizeof(*r) || r->FormatSize > list->Size - at) goto done;
        at += (r->FormatSize + 7) & ~7UL;
    }
    if (at != list->Size) goto done;
    at = sizeof(*list);
    for (i = 0; i < list->Count; ++i) {
        const KSDATARANGE *r = (const KSDATARANGE *)((const UCHAR *)list + at);
        const KSDATARANGE_AUDIO *a = (const KSDATARANGE_AUDIO *)r;
        WK_AUDIO_PCM fallback;
        ULONG channels, bits;
        at += (r->FormatSize + 7) & ~7UL;
        if (r->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) continue;
        if (isMidi) {
            if (eq(&r->MajorFormat, &music) && eq(&r->SubFormat, &midi) && eq(&r->Specifier, &none)) {
                result = WK_AUDIO_OK;
                break;
            }
            continue;
        }
        if (r->FormatSize < sizeof(*a) || !eq(&r->MajorFormat, &audio) ||
            !eq(&r->SubFormat, &pcm) || !eq(&r->Specifier, &wave)) continue;
        if (!exactTried && intersect(file, pin, want, agreed)) {
            result = WK_AUDIO_OK;
            break;
        }
        exactTried = TRUE;
        result = WK_AUDIO_BAD_FORMAT;
        fallback.Rate = want->Rate;
        if (fallback.Rate < a->MinimumSampleFrequency) fallback.Rate = a->MinimumSampleFrequency;
        if (fallback.Rate > a->MaximumSampleFrequency) fallback.Rate = a->MaximumSampleFrequency;
        for (channels = 2; channels; --channels) {
            if (channels > a->MaximumChannels) continue;
            fallback.Channels = (USHORT)channels;
            for (bits = 16; bits >= 8; bits -= 8) {
                if (bits < a->MinimumBitsPerSample || bits > a->MaximumBitsPerSample) continue;
                fallback.Bits = (USHORT)bits;
                if (validPcm(&fallback) && intersect(file, pin, &fallback, agreed)) {
                    result = WK_AUDIO_OK;
                    goto done;
                }
            }
        }
    }
done:
    WkPoolFree(list);
    return result;
}

static PFILE_OBJECT openFilter(PDEVICE_OBJECT pdo, const UNICODE_STRING *reference)
{
    PVOID file = NULL;
    ULONG granted;
    WkFileOpenDevice(pdo, reference, GENERIC_READ | GENERIC_WRITE, NULL, NULL, &file, &granted);
    return file;
}

static VOID releaseFile(PFILE_OBJECT file)
{
    if (!file) return;
    WkFileCleanupDevice(file);
    WkObjectDereference(file);
}

ULONG WkAudioInventory(PDEVICE_OBJECT owner, ULONG direction, PVOID pins, ULONG capacity, PULONG found)
{
    static const WK_AUDIO_PCM probe = { 44100, 2, 16 };
    WK_AUDIO_PIN *out = pins;
    WK_AUDIO_PIN info;
    WK_AUDIO_PCM format;
    ULONG after = 0, n = 0, pin, count, used;
    UNICODE_STRING reference;
    PDEVICE_OBJECT pdo;
    PFILE_OBJECT file;
    if (!owner) return WK_AUDIO_INVALID;
    while ((pdo = WkPnpAudioFilter(owner, after, &info, &reference)) != NULL) {
        after = info.Instance;
        file = openFilter(pdo, &reference);
        WkObjectDereference(pdo);
        if (!file) continue;
        if (NT_SUCCESS(getPin(file, 0, KSPROPERTY_PIN_CTYPES, &count, sizeof(count), &used)) &&
            used == sizeof(count) && count <= 65536) {
            for (pin = 0; pin < count; ++pin) {
                if (signature(file, pin, direction, &probe, &format) != WK_AUDIO_OK) continue;
                if (n == capacity) {
                    releaseFile(file);
                    return WK_AUDIO_NO_MEMORY;
                }
                info.Pin = pin;
                out[n++] = info;
            }
        }
        releaseFile(file);
    }
    *found = n;
    return WK_AUDIO_OK;
}

static PFILE_OBJECT createPin(PFILE_OBJECT filter, const WK_AUDIO_REQUEST *r)
{
    struct { KSPIN_CONNECT Connect; PCM_FORMAT Format; } request;
    WCHAR name[(sizeof(pinPrefix) + sizeof(request) + 1) / sizeof(WCHAR)];
    UNICODE_STRING path;
    PFILE_OBJECT pin = NULL;
    zero(&request, sizeof(request));
    request.Connect.Interface.Set = streamSet;
    request.Connect.Medium.Set = mediumSet;
    request.Connect.PinId = r->Pin.Pin;
    request.Connect.Priority.PriorityClass = KSPRIORITY_NORMAL;
    request.Connect.Priority.PrioritySubClass = 1;
    if (midiDirection(r->Direction)) {
        request.Format.Format.FormatSize = sizeof(KSDATAFORMAT);
        request.Format.Format.MajorFormat = music;
        request.Format.Format.SubFormat = midi;
        request.Format.Format.Specifier = none;
    } else makePcm(&request.Format, &r->Device);
    copy(name, pinPrefix, sizeof(pinPrefix) - sizeof(WCHAR));
    copy((PUCHAR)name + sizeof(pinPrefix) - sizeof(WCHAR), &request,
         sizeof(request.Connect) + request.Format.Format.FormatSize);
    path.Buffer = name;
    path.Length = path.MaximumLength = (USHORT)(sizeof(pinPrefix) - sizeof(WCHAR) +
        sizeof(request.Connect) + request.Format.Format.FormatSize);
    WkFileOpenPin(filter, &path, &pin);
    return pin;
}

static BOOLEAN setState(STREAM *s, KSSTATE target)
{
    KSPROPERTY p;
    KSSTATE next;
    p.Set = connectionSet;
    p.Id = KSPROPERTY_CONNECTION_STATE;
    p.Flags = KSPROPERTY_TYPE_SET;
    while (s->State != target) {
        next = (KSSTATE)(s->State + (s->State < target ? 1 : -1));
        if (!NT_SUCCESS(property(s->Pin, &p, sizeof(p), &next, sizeof(next), NULL))) return FALSE;
        s->State = next;
    }
    return TRUE;
}

static NTSTATUS NTAPI packetDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    PACKET *packet = context;
    (void)device;
    (void)irp;
    WvKeSetEvent(&packet->Done, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static VOID pop(STREAM *s)
{
    PACKET *p = s->Packets[s->First];
    WvIoFreeIrp(p->Irp);
    WkPoolFree(p);
    s->Packets[s->First] = NULL;
    s->First = (s->First + 1) % AUDIO_PACKETS;
    --s->Count;
}

static BOOLEAN drain(STREAM *s)
{
    unsigned i;
    BOOLEAN stopped;
    if (!s->Pin) return TRUE;
    stopped = setState(s, KSSTATE_STOP);
    for (i = 0; i < s->Count; ++i) {
        PACKET *p = s->Packets[(s->First + i) % AUDIO_PACKETS];
        if (!p->Done.Header.SignalState) WvIoCancelIrp(p->Irp);
    }
    while (s->Count) {
        PACKET *p = s->Packets[s->First];
        while (!p->Done.Header.SignalState)
            WvKeWaitForSingleObject(&p->Done, Executive, KernelMode, FALSE, NULL);
        pop(s);
    }
    s->TimeMs = 0;
    return stopped;
}

static VOID closeStream(STREAM *s)
{
    ULONG token;
    s->Id = 0;
    drain(s);
    releaseFile(s->Pin);
    releaseFile(s->Filter);
    if (s->Pdo) WkObjectDereference(s->Pdo);
    token = WkPlatDisable();
    zero(s, sizeof(*s));
    WkPlatRestore(token);
}

static ULONG formatOrOpen(ULONG operation, WK_AUDIO_REQUEST *r)
{
    WK_AUDIO_PIN info;
    UNICODE_STRING reference;
    ULONG result;
    PDEVICE_OBJECT pdo, owner;
    PFILE_OBJECT filter;
    unsigned i;
    if (!r->Pin.Instance || (!midiDirection(r->Direction) && !validPcm(&r->Client))) return WK_AUDIO_BAD_FORMAT;
    owner = WkPnpMediaPin(r);
    if (!owner) return WK_AUDIO_STALE;
    pdo = WkPnpAudioFilter(owner, r->Pin.Instance - 1, &info, &reference);
    if (!pdo) return WK_AUDIO_STALE;
    result = WK_AUDIO_STALE;
    if (info.Instance != r->Pin.Instance || info.Generation != r->Pin.Generation) goto releasePdo;
    filter = openFilter(pdo, &reference);
    if (!filter) goto releasePdo;
    result = signature(filter, r->Pin.Pin, r->Direction, &r->Client, &r->Device);
    copy(r->Pin.Name, info.Name, sizeof(info.Name));
    if (result == WK_AUDIO_OK && operation == WK_VXD_AUDIO_OPEN) {
        result = WK_AUDIO_BUSY;
        for (i = 0; i < AUDIO_STREAMS; ++i) {
            STREAM *s = &streams[i];
            ULONG token;
            if (s->Pdo) continue;
            s->Pin = createPin(filter, r);
            if (!s->Pin) { result = WK_AUDIO_IO_ERROR; break; }
            token = WkPlatDisable();
            if (WkPnpMediaPin(r) != owner) {
                WkPlatRestore(token);
                releaseFile(s->Pin);
                s->Pin = NULL;
                result = WK_AUDIO_STALE;
                break;
            }
            s->Pdo = pdo;
            s->Filter = filter;
            s->Direction = r->Direction;
            s->Devnode = r->Devnode;
            WkPlatRestore(token);
            s->Rate = r->Device.Rate;
            s->FrameBytes = r->Device.Channels * r->Device.Bits / 8;
            if (!capture(s->Direction) && !setState(s, KSSTATE_RUN)) {
                closeStream(s);
                return WK_AUDIO_IO_ERROR;
            }
            if (++nextGeneration == 0x01000000UL) nextGeneration = 1;
            r->Stream = s->Id = (nextGeneration << 8) | i;
            return WK_AUDIO_OK;
        }
    }
    releaseFile(filter);
releasePdo:
    WkObjectDereference(pdo);
    return result;
}

static ULONG queuePacket(STREAM *s, WK_AUDIO_REQUEST *r)
{
    PACKET *p;
    PIO_STACK_LOCATION next;
    NTSTATUS status;
    ULONG bytes = r->Length;
    BOOLEAN input = capture(s->Direction), isMidi = midiDirection(s->Direction);
    if (s->State != KSSTATE_RUN || s->Count == AUDIO_PACKETS) return WK_AUDIO_BUSY;
    if (!bytes || bytes > WK_AUDIO_MAX_DATA ||
        (!isMidi && (!s->FrameBytes || bytes % s->FrameBytes)) ||
        (isMidi && !input && bytes > WK_AUDIO_MAX_DATA - 12)) return WK_AUDIO_INVALID;
    p = WkPoolAllocate(sizeof(*p));
    if (!p) return WK_AUDIO_NO_MEMORY;
    p->Packet = r->Packet;
    p->Header.Size = sizeof(p->Header);
    p->Header.Data = p->Data;
    if (!isMidi) {
        ULONG frames = bytes / s->FrameBytes;
        /* 100 ns units. Split before multiplying so the product stays 32-bit. */
        p->Header.Duration = (frames * 10000UL / s->Rate) * 1000 +
            ((frames * 10000UL % s->Rate) * 1000 / s->Rate);
        p->Header.OptionsFlags = KSSTREAM_HEADER_OPTIONSF_DURATIONVALID;
    }
    if (!input) {
        if (isMidi) {
            ((PULONG)p->Data)[1] = bytes;
            copy(p->Data + 8, (PUCHAR)r + r->Offset, bytes);
            bytes = (bytes + 11) & ~3UL;
        } else copy(p->Data, (PUCHAR)r + r->Offset, bytes);
        p->Header.DataUsed = bytes;
    }
    p->Header.FrameExtent = p->Limit = bytes;
    p->Irp = controlIrp(s->Pin, input ? IOCTL_KS_READ_STREAM : IOCTL_KS_WRITE_STREAM,
                         NULL, 0, &p->Header, sizeof(p->Header));
    if (!p->Irp) { WkPoolFree(p); return WK_AUDIO_NO_MEMORY; }
    WvKeInitializeEvent(&p->Done, NotificationEvent, FALSE);
    next = IoGetNextIrpStackLocation(p->Irp);
    next->CompletionRoutine = packetDone;
    next->Context = p;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    s->Packets[(s->First + s->Count++) % AUDIO_PACKETS] = p;
    status = WvIofCallDriver(WvIoGetAttachedDevice(s->Pin->DeviceObject), p->Irp);
    if (status != STATUS_PENDING && !p->Done.Header.SignalState) {
        p->Irp->IoStatus.Status = status;
        WvKeSetEvent(&p->Done, 0, FALSE);
    }
    return WK_AUDIO_OK;
}

static ULONG pollPacket(STREAM *s, WK_AUDIO_REQUEST *r)
{
    PACKET *p = s->Packets[s->First];
    WK_AUDIO_U32 n, delta = 0, padded = 0;
    ULONG result = WK_AUDIO_OK;
    PUCHAR source;
    r->TimeMs = 0;
    if (!s->Count || !p->Done.Header.SignalState) return WK_AUDIO_EMPTY;
    r->Packet = p->Packet;
    if (!NT_SUCCESS(p->Irp->IoStatus.Status) || p->Header.Size != sizeof(p->Header) ||
        p->Header.FrameExtent > p->Limit || p->Header.DataUsed > p->Header.FrameExtent) {
        pop(s);
        return WK_AUDIO_IO_ERROR;
    }
    n = p->Header.DataUsed;
    source = p->Data;
    if (!capture(s->Direction)) r->Length = 0;
    else if (midiDirection(s->Direction)) {
        if (!n) { r->Length = 0; pop(s); return WK_AUDIO_OK; }
        if (!p->Offset) {
            ULONG at = 0, extent;
            while (at < n) {
                extent = WkAudioMidiEvent(source + at, n - at, &delta, &padded);
                if (!extent) break;
                at += extent;
            }
            if (at != n) result = WK_AUDIO_IO_ERROR;
        }
        source += p->Offset;
        padded = WkAudioMidiEvent(source, n - p->Offset, &delta, &n);
        if (!padded) result = WK_AUDIO_IO_ERROR;
        source += 8;
    } else if (n % s->FrameBytes) result = WK_AUDIO_IO_ERROR;
    if (result == WK_AUDIO_OK && capture(s->Direction)) {
        if (n > r->Length) return WK_AUDIO_INVALID;
        copy((PUCHAR)r + r->Offset, source, n);
        r->Length = n;
        if (midiDirection(s->Direction)) {
            r->TimeMs = s->TimeMs += delta;
            p->Offset += padded;
            if (p->Offset < p->Header.DataUsed) {
                /* The packet number becomes visible only on final retirement. */
                r->Packet = 0;
                return WK_AUDIO_OK;
            }
        }
    }
    pop(s);
    return result;
}

typedef struct {
    ULONG Operation, Result, Semaphore;
    WK_AUDIO_REQUEST *Request;
    volatile BOOLEAN Done;
} CALL;

static ULONG execute(ULONG op, WK_AUDIO_REQUEST *r)
{
    STREAM *s;
    unsigned i;
    if (r->Direction >= WK_AUDIO_DIRECTIONS) return WK_AUDIO_INVALID;

    if (op == WK_VXD_AUDIO_OPEN || op == WK_VXD_AUDIO_FORMAT) return formatOrOpen(op, r);
    i = (unsigned)(r->Stream & 0xff);
    if (!r->Stream || i >= AUDIO_STREAMS || streams[i].Id != r->Stream ||
        streams[i].Direction != r->Direction || streams[i].Devnode != r->Devnode) return WK_AUDIO_STALE;
    s = &streams[i];
    switch (op) {
    case WK_VXD_AUDIO_CLOSE: closeStream(s); WkPnpAudioChanged(); return WK_AUDIO_OK;
    case WK_VXD_AUDIO_CANCEL: return drain(s) ? WK_AUDIO_OK : WK_AUDIO_IO_ERROR;
    case WK_VXD_AUDIO_QUEUE: return queuePacket(s, r);
    case WK_VXD_AUDIO_POLL: return pollPacket(s, r);
    case WK_VXD_AUDIO_STATE:
        if (r->State != WK_AUDIO_STOP && r->State != WK_AUDIO_PAUSE && r->State != WK_AUDIO_RUN)
            return WK_AUDIO_INVALID;
        if (r->State == WK_AUDIO_STOP) return drain(s) ? WK_AUDIO_OK : WK_AUDIO_IO_ERROR;
        if (!setState(s, (KSSTATE)r->State)) return WK_AUDIO_IO_ERROR;
        return WK_AUDIO_OK;
    default: return WK_AUDIO_INVALID;
    }
}

/* Only scheduler threads take admission. A PM caller waits on its VMM
 * semaphore while its worker sleeps here behind a call or PnP removal. */
static BOOLEAN takeCall(BOOLEAN fromPm)
{
    for (;;) {
        ULONG token = WkPlatDisable();
        if (fromPm && closing) {
            WkPlatRestore(token);
            return FALSE;
        }
        if (!working) {
            working = TRUE;
            WvKeInitializeEvent(&released, NotificationEvent, FALSE);
            WkPlatRestore(token);
            return TRUE;
        }
        WkPlatRestore(token);
        WvKeWaitForSingleObject(&released, Executive, KernelMode, FALSE, NULL);
    }
}

static VOID endCall(VOID)
{
    ULONG token = WkPlatDisable();
    working = FALSE;
    WvKeSetEvent(&released, 0, FALSE);
    WkPlatRestore(token);
}

static VOID NTAPI callThread(PVOID argument)
{
    CALL *call = argument;
    call->Result = WK_AUDIO_UNAVAILABLE;
    if (takeCall(TRUE)) {
        call->Result = execute(call->Operation, call->Request);
        endCall();
    }
    call->Done = TRUE;
    WkPlatSemaphoreSignal(call->Semaphore);
}

static ULONG runCall(PVOID argument)
{
    CALL *call = argument;
    call->Semaphore = WkPlatSemaphoreCreate();
    if (call->Semaphore) {
        if (NT_SUCCESS(WkSchedCreateThread(callThread, call, NULL))) {
            while (!call->Done) WkPlatSemaphoreWait(call->Semaphore);
        }
        WkPlatSemaphoreDestroy(call->Semaphore);
    }
    return call->Result;
}

static BOOLEAN clientCopy(ULONG vm, ULONG selector, ULONG offset, PVOID privateData, ULONG bytes, BOOLEAN write, BOOLEAN transfer)
{
    ULARGE_INTEGER d;
    ULONG base = WkVmmSelectorMapFlat(vm, selector, 0);
    ULONG address;
    ULONGLONG current;
    d.QuadPart = WkVmmGetDescriptor(selector, vm, 0);
    if ((selector & 3) != 3 || !WkAudioClientRange(d.LowPart, d.HighPart, base, offset, bytes, write)) return FALSE;
    address = base + offset;
    if (!WkPlatAudioCallerLock(address, bytes, write)) return FALSE;
    /* Locking may page memory in. Verify that DS still denotes the same
     * segment before touching the locked linear pages. */
    current = WkVmmGetDescriptor(selector, vm, 0);
    if ((current ^ d.QuadPart) & ~((ULONGLONG)0x100 << 32)) {
        WkPlatCallerUnlock(address, bytes);
        return FALSE;
    }
    if (transfer) {
        if (write) copy((PVOID)(ULONG_PTR)address, privateData, bytes);
        else copy(privateData, (const VOID *)(ULONG_PTR)address, bytes);
    }
    WkPlatCallerUnlock(address, bytes);
    return TRUE;
}

ULONG WK_CDECL WkAudioPm(ULONG operation, ULONG selector, ULONG offset, ULONG vm)
{
    WK_AUDIO_HEADER header;
    WK_AUDIO_REQUEST *request;
    CALL call;
    ULONG result;
    BOOLEAN reply = operation == WK_VXD_AUDIO_CAPS || operation == WK_VXD_AUDIO_FORMAT ||
                    operation == WK_VXD_AUDIO_OPEN || operation == WK_VXD_AUDIO_POLL;
    if (operation == WK_VXD_AUDIO_VERSION) return WkAudioAvailable() && !closing ? WK_AUDIO_VERSION : 0;
    if (!WkAudioAvailable() || closing) return WK_AUDIO_UNAVAILABLE;
    if (!clientCopy(vm, selector, offset, &header, sizeof(header), FALSE, TRUE) || !WkAudioRequestSizeValid(&header))
        return WK_AUDIO_INVALID;
    request = WkPoolAllocate(header.Size);
    if (!request) return WK_AUDIO_NO_MEMORY;
    result = WK_AUDIO_INVALID;
    if (clientCopy(vm, selector, offset, request, header.Size, FALSE, TRUE) &&
        request->Header.Version == header.Version && request->Header.Size == header.Size &&
        WkAudioRequestExtent(request) &&
        (!reply || clientCopy(vm, selector, offset, request, header.Size, TRUE, FALSE))) {
        call.Operation = operation;
        call.Result = WK_AUDIO_NO_MEMORY;
        call.Request = request;
        call.Done = FALSE;
        if (operation == WK_VXD_AUDIO_CAPS || operation >= WK_VXD_AUDIO_INIT)
            result = WkPnpMediaCall(operation, request);
        else
            result = WkSchedEntry(runCall, &call);
        if (result == (ULONG)STATUS_INSUFFICIENT_RESOURCES) result = WK_AUDIO_NO_MEMORY;
        if (result == WK_AUDIO_OK && reply && !clientCopy(vm, selector, offset, request, header.Size, TRUE, TRUE)) {
            if (operation == WK_VXD_AUDIO_OPEN) {
                call.Operation = WK_VXD_AUDIO_CLOSE;
                call.Result = WK_AUDIO_NO_MEMORY;
                call.Done = FALSE;
                WkSchedEntry(runCall, &call);
            }
            result = WK_AUDIO_INVALID;
        }
    }
    WkPoolFree(request);
    return result;
}

/* Called with the interrupt lock held. The presentation handle is
 * independent of the PDO that owns the KS interface. */
BOOLEAN WkAudioHasStreams(ULONG devnode)
{
    unsigned i;
    if (!devnode) return FALSE;
    for (i = 0; i < AUDIO_STREAMS; ++i)
        if (streams[i].Devnode == devnode) return TRUE;
    return FALSE;
}

/* PnP runs on a scheduler thread. Wait for any dispatched PM operation
 * before freeing its files or IRPs. Hold admission closed during teardown. */
VOID WkAudioRemove(PDEVICE_OBJECT pdo)
{
    unsigned i;
    if (!WkAudioAvailable()) return;
    takeCall(FALSE);
    for (i = 0; i < AUDIO_STREAMS; ++i)
        if (streams[i].Pdo == pdo) closeStream(&streams[i]);
    endCall();
}

static VOID NTAPI shutdownThread(PVOID argument)
{
    CALL *call = argument;
    unsigned i;
    takeCall(FALSE);
    for (i = 0; i < AUDIO_STREAMS; ++i)
        if (streams[i].Pdo) closeStream(&streams[i]);
    endCall();
    call->Done = TRUE;
    WkPlatSemaphoreSignal(call->Semaphore);
}

static ULONG shutdown(PVOID argument)
{
    CALL *call = argument;
    call->Semaphore = WkPlatSemaphoreCreate();
    if (!call->Semaphore) return WK_AUDIO_NO_MEMORY;
    if (NT_SUCCESS(WkSchedCreateThread(shutdownThread, call, NULL)))
        while (!call->Done) WkPlatSemaphoreWait(call->Semaphore);
    WkPlatSemaphoreDestroy(call->Semaphore);
    return 0;
}

VOID WkAudioShutdown(VOID)
{
    CALL call;
    if (!WkAudioAvailable()) return;
    closing = TRUE;
    call.Done = FALSE;
    WkSchedEntry(shutdown, &call);
}
