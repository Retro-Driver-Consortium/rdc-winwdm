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
#include "wkaudpol.h"

#define AUDIO_STREAMS 32
#define AUDIO_PACKETS 8
#define AUDIO_RANGE_BYTES 8192
#define AUDIO_LEVELS "Software\\WdmKit\\Winmm95\\Levels\\"
#define WK_REG_SZ 1
#define WK_REG_BINARY 3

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
PDEVICE_OBJECT WkPnpMediaLevelPin(const WK_AUDIO_REQUEST *request);
BOOLEAN WkPnpAudioDeviceId(PDEVICE_OBJECT pdo, char *id, ULONG bytes);
const WK_AUDIO_POLICY *WkPnpAudioPolicy(VOID);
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

/* How the candidates of one request went. A transport's candidates stay at
 * WK_AUDIO_TRANSPORT_RATE or below; Other is set once a candidate failed for
 * a reason that is not its format (record 0181, section 5.2). Request, when
 * given, is the request whose MEDIA child must still list the pin; Level says
 * that the mixer class alone may be the one that lists it. */
typedef struct {
    NTSTATUS Status;                   /* the last request's own */
    BOOLEAN Transport, Other, Level;
    const WK_AUDIO_REQUEST *Request;
} ATTEMPT;

static VOID tried(ATTEMPT *a, NTSTATUS status)
{
    a->Status = status;
    if (!NT_SUCCESS(status) && status != (NTSTATUS)0xc0000272L /* STATUS_NO_MATCH */ &&
        status != STATUS_NOT_SUPPORTED && status != STATUS_INVALID_PARAMETER) a->Other = TRUE;
}

static BOOLEAN rateTaken(const ATTEMPT *a, const WK_AUDIO_PCM *f)
{
    return !a->Transport || f->Rate <= WK_AUDIO_TRANSPORT_RATE;
}

/* A pin its MEDIA child has dropped. */
static BOOLEAN dropped(const ATTEMPT *a)
{
    if (!a->Request) return FALSE;
    return !(a->Level ? WkPnpMediaLevelPin(a->Request) : WkPnpMediaPin(a->Request));
}

/* A pin R's MEDIA child has dropped is not asked. */
static BOOLEAN intersect(PFILE_OBJECT file, ULONG pin, const WK_AUDIO_PCM *want, WK_AUDIO_PCM *agreed,
                         ATTEMPT *a)
{
    struct { KSP_PIN Pin; KSMULTIPLE_ITEM Items; KSDATARANGE_AUDIO Range; ULONG Pad; } query;
    PCM_FORMAT format;
    ULONG used;
    NTSTATUS rc;
    if (dropped(a)) {
        a->Status = (NTSTATUS)0xc0000056L;   /* STATUS_DELETE_PENDING */
        return FALSE;
    }
    if (!rateTaken(a, want)) return FALSE;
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
    rc = property(file, &query, sizeof(query), &format, sizeof(format), &used);
    /* An intersection has no STATUS_INVALID_PARAMETER for a format. */
    tried(a, rc == STATUS_INVALID_PARAMETER ? STATUS_UNSUCCESSFUL : rc);
    a->Status = rc;
    if (!NT_SUCCESS(rc)) return FALSE;
    agreed->Rate = format.Wave.nSamplesPerSec;
    agreed->Channels = format.Wave.nChannels;
    agreed->Bits = format.Wave.wBitsPerSample;
    if (used < FIELD_OFFSET(PCM_FORMAT, Padding) || used > sizeof(format) ||
        format.Format.FormatSize > used || format.Format.FormatSize < FIELD_OFFSET(PCM_FORMAT, Padding) ||
        !eq(&format.Format.MajorFormat, &audio) || !eq(&format.Format.SubFormat, &pcm) ||
        !eq(&format.Format.Specifier, &wave) || format.Wave.wFormatTag != 1 || format.Wave.cbSize ||
        !validPcm(agreed) || format.Wave.nBlockAlign != agreed->Channels * agreed->Bits / 8 ||
        format.Wave.nAvgBytesPerSec != agreed->Rate * format.Wave.nBlockAlign) {
        a->Other = TRUE;                   /* an answer that is no refusal */
        return FALSE;
    }
    return rateTaken(a, agreed);
}

/* getPin for a pin the request's MEDIA child must still list. */
static NTSTATUS askPin(const ATTEMPT *a, PFILE_OBJECT file, ULONG pin, ULONG id, PVOID out, ULONG bytes,
                       PULONG used)
{
    if (dropped(a)) return (NTSTATUS)0xc0000056L;   /* STATUS_DELETE_PENDING */
    return getPin(file, pin, id, out, bytes, used);
}

static BOOLEAN pinId(const ATTEMPT *a, PFILE_OBJECT file, ULONG pin, ULONG propertyId, const GUID *set)
{
    struct { KSMULTIPLE_ITEM List; KSIDENTIFIER Ids[16]; } ids;
    ULONG i, used;
    if (!NT_SUCCESS(askPin(a, file, pin, propertyId, &ids, sizeof(ids), &used)) ||
        used < sizeof(ids.List) || used > sizeof(ids) ||
        ids.List.Size > used || ids.List.Size < sizeof(ids.List) ||
        ids.List.Count > (ids.List.Size - sizeof(ids.List)) / sizeof(ids.Ids[0])) return FALSE;
    if (!ids.List.Count) return TRUE;  /* KsValidateConnectRequest uses standard defaults. */
    for (i = 0; i < ids.List.Count; ++i)
        if (ids.Ids[i].Id == 0 && eq(&ids.Ids[i].Set, set)) return TRUE;
    return FALSE;
}

/* A removed device is not asked again: STATUS_DEVICE_NOT_CONNECTED,
 * STATUS_DEVICE_REMOVED, STATUS_NO_SUCH_DEVICE and STATUS_DELETE_PENDING
 * (ntstatus.h). */
static BOOLEAN removedStatus(NTSTATUS status)
{
    return status == (NTSTATUS)0xc000009dL || status == (NTSTATUS)0xc00002b6L ||
           status == (NTSTATUS)0xc000000eL || status == (NTSTATUS)0xc0000056L;
}

/* KSMULTIPLE_ITEM plus 8-byte-aligned KSDATARANGEs (DDK ks.h). */
static ULONG signature(PFILE_OBJECT file, ULONG pin, ULONG direction, const WK_AUDIO_PCM *want,
                       WK_AUDIO_PCM *agreed, ATTEMPT *a)
{
    ULONG value, used, at, i, result = WK_AUDIO_STALE;
    KSMULTIPLE_ITEM *list;
    BOOLEAN isMidi = midiDirection(direction), exactTried = FALSE;
    a->Status = STATUS_SUCCESS;
    if (!NT_SUCCESS(askPin(a, file, pin, KSPROPERTY_PIN_DATAFLOW, &value, sizeof(value), &used)) ||
        used != sizeof(value) || value != (ULONG)(capture(direction) ? KSPIN_DATAFLOW_OUT : KSPIN_DATAFLOW_IN))
        return result;
    if (!NT_SUCCESS(askPin(a, file, pin, KSPROPERTY_PIN_COMMUNICATION, &value, sizeof(value), &used)) ||
        used != sizeof(value) || (value != KSPIN_COMMUNICATION_SINK && value != KSPIN_COMMUNICATION_BOTH) ||
        !pinId(a, file, pin, KSPROPERTY_PIN_INTERFACES, &streamSet) ||
        !pinId(a, file, pin, KSPROPERTY_PIN_MEDIUMS, &mediumSet)) return result;
    list = WkPoolAllocate(AUDIO_RANGE_BYTES);
    if (!list) return WK_AUDIO_NO_MEMORY;
    if (!NT_SUCCESS(askPin(a, file, pin, KSPROPERTY_PIN_DATARANGES, list, AUDIO_RANGE_BYTES, &used)) ||
        used < sizeof(*list) || used > AUDIO_RANGE_BYTES || list->Size > used || list->Size < sizeof(*list))
        goto done;
    at = sizeof(*list);
    for (i = 0; i < list->Count; ++i) {
        const KSDATARANGE *range;
        if (at > list->Size || list->Size - at < sizeof(*range)) goto done;
        range = (const KSDATARANGE *)((const UCHAR *)list + at);
        if (range->FormatSize < sizeof(*range) || range->FormatSize > list->Size - at) goto done;
        at += (range->FormatSize + 7) & ~7UL;
    }
    if (at != list->Size) goto done;
    at = sizeof(*list);
    for (i = 0; i < list->Count; ++i) {
        const KSDATARANGE *range = (const KSDATARANGE *)((const UCHAR *)list + at);
        const KSDATARANGE_AUDIO *audioRange = (const KSDATARANGE_AUDIO *)range;
        WK_AUDIO_PCM fallback;
        ULONG channels, bits;
        at += (range->FormatSize + 7) & ~7UL;
        if (range->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) continue;
        if (isMidi) {
            if (eq(&range->MajorFormat, &music) && eq(&range->SubFormat, &midi) && eq(&range->Specifier, &none)) {
                result = WK_AUDIO_OK;
                break;
            }
            continue;
        }
        if (range->FormatSize < sizeof(*audioRange) || !eq(&range->MajorFormat, &audio) ||
            !eq(&range->SubFormat, &pcm) || !eq(&range->Specifier, &wave)) continue;
        if (!exactTried && intersect(file, pin, want, agreed, a)) {
            result = WK_AUDIO_OK;
            break;
        }
        if (removedStatus(a->Status)) {
            result = WK_AUDIO_STALE;
            break;
        }
        exactTried = TRUE;
        result = WK_AUDIO_BAD_FORMAT;
        fallback.Rate = want->Rate;
        if (fallback.Rate < audioRange->MinimumSampleFrequency) fallback.Rate = audioRange->MinimumSampleFrequency;
        if (fallback.Rate > audioRange->MaximumSampleFrequency) fallback.Rate = audioRange->MaximumSampleFrequency;
        for (channels = 2; channels; --channels) {
            if (channels > audioRange->MaximumChannels) continue;
            fallback.Channels = (USHORT)channels;
            for (bits = 16; bits >= 8; bits -= 8) {
                if (bits < audioRange->MinimumBitsPerSample || bits > audioRange->MaximumBitsPerSample) continue;
                fallback.Bits = (USHORT)bits;
                if (validPcm(&fallback) && intersect(file, pin, &fallback, agreed, a)) {
                    result = WK_AUDIO_OK;
                    goto done;
                }
                if (removedStatus(a->Status)) {
                    result = WK_AUDIO_STALE;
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
    ATTEMPT attempt;
    if (!owner) return WK_AUDIO_INVALID;
    zero(&attempt, sizeof(attempt));
    while ((pdo = WkPnpAudioFilter(owner, after, &info, &reference)) != NULL) {
        after = info.Instance;
        file = openFilter(pdo, &reference);
        WkObjectDereference(pdo);
        if (!file) continue;
        if (NT_SUCCESS(getPin(file, 0, KSPROPERTY_PIN_CTYPES, &count, sizeof(count), &used)) &&
            used == sizeof(count) && count <= 65536) {
            for (pin = 0; pin < count; ++pin) {
                if (signature(file, pin, direction, &probe, &format, &attempt) != WK_AUDIO_OK) continue;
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

static PFILE_OBJECT createPin(PFILE_OBJECT filter, const WK_AUDIO_REQUEST *r, ATTEMPT *a)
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
    tried(a, WkFileOpenPin(filter, &path, &pin));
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

/* A driver may refuse to create a pin in a format its range and its
 * intersection accept (WDMHDA 0.27 refuses 11,025 Hz, and 8-bit or mono
 * pins); Windows 98's kernel mixer then opens it in 16-bit stereo at a rate
 * it takes. Try the agreed rate, then 48, 44.1 and 22.05 kHz, each in 16-bit
 * stereo, then 16 bits in the agreed channels (a mono-only pin), then the
 * agreed channels and sample size, each through the intersection, and give the created format back to the Win16 driver,
 * whose converter converts to it (record 0178, section 4.4). */
static const ULONG fallbackRates[] = { 48000, 44100, 22050 };

/* A pin its MEDIA child no longer lists is not asked for: the same answer
 * as a removed device's. */
static PFILE_OBJECT createListedPin(PFILE_OBJECT filter, const WK_AUDIO_REQUEST *r, ATTEMPT *a)
{
    a->Status = (NTSTATUS)0xc0000056L;   /* STATUS_DELETE_PENDING */
    return WkPnpMediaPin(r) ? createPin(filter, r, a) : NULL;
}

static PFILE_OBJECT createPinFallback(PFILE_OBJECT filter, WK_AUDIO_REQUEST *r, ATTEMPT *a)
{
    WK_AUDIO_PCM first = r->Device, want, agreed;
    PFILE_OBJECT pin = NULL;
    unsigned i = 0;
    a->Status = STATUS_SUCCESS;
    if (midiDirection(r->Direction)) return createListedPin(filter, r, a);
    /* 16-bit stereo at the agreed rate comes first, the one pin format per
     * rate a kernel mixer gives a driver and the one WDMWAVE chooses
     * (record 0178, section 4.4): WDMHDA agrees to 8-bit mono at 22.05 kHz
     * and then cannot run it. WDMWAV16 converts the client's samples. */
    if (first.Channels != 2 || first.Bits != 16) {
        want = first;
        want.Channels = 2;
        want.Bits = 16;
        if (validPcm(&want) && intersect(filter, r->Pin.Pin, &want, &agreed, a)) {
            r->Device = agreed;
            pin = createListedPin(filter, r, a);
            if (pin) return pin;
            r->Device = first;
        }
        i = 1;
    }
    if (!removedStatus(a->Status)) pin = createListedPin(filter, r, a);
    if (pin) return pin;
    /* The answer for a pin its MEDIA child has dropped ends it as well. */
    for (; !pin && !removedStatus(a->Status) && i < 3 * (1 + sizeof(fallbackRates) / sizeof(fallbackRates[0])); ++i) {
        /* Per rate: 16-bit stereo, 16 bits in the agreed channels, then
         * the agreed channels and sample size. */
        want = first;
        if (i >= 3) want.Rate = fallbackRates[i / 3 - 1];
        if (i % 3 != 2) want.Bits = 16;
        if (i % 3 == 0) want.Channels = 2;
        if ((i % 3 == 1 && want.Channels == 2) || (i % 3 == 2 && first.Bits == 16) ||
            (i >= 3 && want.Rate == first.Rate) ||
            (want.Rate == first.Rate && want.Channels == first.Channels && want.Bits == first.Bits)) continue;
        if (!validPcm(&want) || !intersect(filter, r->Pin.Pin, &want, &agreed, a)) continue;
        r->Device = agreed;
        pin = createListedPin(filter, r, a);
    }
    if (!pin) r->Device = first;
    return pin;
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

/* FALSE, with nothing asked, for a pin its MEDIA child has dropped. */
static BOOLEAN instances(const ATTEMPT *a, PFILE_OBJECT filter, ULONG pin, WK_AUDIO_U32 *possible, WK_AUDIO_U32 *current)
{
    KSPIN_CINSTANCES c;
    ULONG used;
    *possible = *current = WK_AUDIO_COUNT_UNKNOWN;
    if (dropped(a)) return FALSE;
    if (!NT_SUCCESS(getPin(filter, pin, KSPROPERTY_PIN_CINSTANCES, &c, sizeof(c), &used)) || used != sizeof(c)) return TRUE;
    *possible = c.PossibleCount;
    *current = c.CurrentCount;
    return TRUE;
}

/* Why a transport's pin was not created: its formats, while an instance was
 * free; the pin in use; dropped; or anything else. */
static ULONG transportRefusal(PFILE_OBJECT filter, ULONG pin, const ATTEMPT *a)
{
    WK_AUDIO_U32 possible, current;
    if (!instances(a, filter, pin, &possible, &current)) return WK_AUDIO_STALE;
    if (possible != WK_AUDIO_COUNT_UNKNOWN && current >= possible) return WK_AUDIO_BUSY;
    return a->Other || possible == WK_AUDIO_COUNT_UNKNOWN ? WK_AUDIO_IO_ERROR : WK_AUDIO_BAD_FORMAT;
}

/* The filter of the request's pin and its device, both referenced. */
static ULONG requestFilter(PDEVICE_OBJECT owner, WK_AUDIO_REQUEST *r, PDEVICE_OBJECT *pdo,
                           UNICODE_STRING *reference, PFILE_OBJECT *filter)
{
    WK_AUDIO_PIN info;
    if (!owner) return WK_AUDIO_STALE;
    zero(&info, sizeof(info));
    *pdo = WkPnpAudioFilter(owner, r->Pin.Instance - 1, &info, reference);
    if (!*pdo) return WK_AUDIO_STALE;
    if (info.Instance == r->Pin.Instance && info.Generation == r->Pin.Generation) {
        copy(r->Pin.Name, info.Name, sizeof(info.Name));
        *filter = openFilter(*pdo, reference);
        if (*filter) return WK_AUDIO_OK;
    }
    WkObjectDereference(*pdo);
    return WK_AUDIO_STALE;
}

/* The text that names a wave output for its saved levels (section 4.3):
 * the device ID, the filter's reference and the pin number, of any length.
 * Pool memory of *bytes with the final 0; NULL without memory or an ID. */
static char *levelIdentity(PDEVICE_OBJECT pdo, const UNICODE_STRING *reference, ULONG pin, ULONG *bytes,
                           ULONG *result)
{
    ULONG n = 0, i, chars = reference->Length / sizeof(WCHAR), divisor = 1000000000UL;
    char *text = WkPoolAllocate(200 + chars + 13);
    if (!text) {
        *result = WK_AUDIO_NO_MEMORY;
        return NULL;
    }
    if (!WkPnpAudioDeviceId(pdo, text, 200)) {
        WkPoolFree(text);
        return NULL;
    }
    while (text[n]) ++n;
    text[n++] = '|';
    /* The reference as the interface has it, without the backslash. */
    for (i = 0; i < chars && reference->Buffer[i]; ++i)
        if (i || reference->Buffer[i] != '\\') text[n++] = (char)reference->Buffer[i];
    text[n++] = '|';
    while (divisor > 1 && pin < divisor) divisor /= 10;
    for (; divisor; divisor /= 10) text[n++] = (char)('0' + pin / divisor % 10);
    text[n++] = 0;
    *bytes = n;
    return text;
}

/* CRC-32 (ISO 3309, reflected 04C11DB7h) of the text without its 0. */
static VOID levelKey(const char *text, ULONG bytes, char key[9])
{
    static const char digits[] = "0123456789ABCDEF";
    ULONG crc = 0xffffffffUL, i, bit;
    for (i = 0; i + 1 < bytes; ++i) {
        crc ^= (UCHAR)text[i];
        for (bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320UL : 0);
    }
    crc = ~crc;
    for (i = 0; i < 8; ++i) key[i] = digits[(crc >> (28 - 4 * i)) & 15];
    key[8] = 0;
}

static VOID levelPath(char *path, const char *key)
{
    copy(path, AUDIO_LEVELS, sizeof(AUDIO_LEVELS) - 1);
    copy(path + sizeof(AUDIO_LEVELS) - 1, key, 9);
}

static BOOLEAN levelsValid(const WK_AUDIO_LEVEL *level)
{
    return !(level->Mute & ~(WK_AUDIO_MUTE_MASTER | WK_AUDIO_MUTE_WAVE));
}

/* The levels in force of each wave output that was asked for, by its whole
 * text, from its first look until Windows ends: a front end that is loaded
 * again gets them whether or not their record could be written. */
typedef struct levels {
    struct levels *Next;
    WK_AUDIO_LEVEL Level;
    BOOLEAN Known, Dirty;              /* Level was loaded or set; and is not written yet */
    ULONG Bytes;
    char Text[1];
} LEVELS;
static LEVELS *levelList;

/* The entry of an output, made when there is none; NULL without memory. */
static LEVELS *levelEntry(const char *text, ULONG bytes)
{
    LEVELS *l;
    ULONG i;
    for (l = levelList; l; l = l->Next) {
        if (l->Bytes != bytes) continue;
        for (i = 0; i < bytes && l->Text[i] == text[i]; ++i) ;
        if (i == bytes) return l;
    }
    l = WkPoolAllocate(sizeof(*l) + bytes);
    if (!l) return NULL;
    zero(l, sizeof(*l));
    l->Bytes = bytes;
    copy(l->Text, text, bytes);
    l->Next = levelList;
    levelList = l;
    return l;
}

static VOID forgetLevels(VOID)
{
    while (levelList) {
        LEVELS *l = levelList;
        levelList = l->Next;
        WkPoolFree(l);
    }
}

/* Whether a record's Id is whole and another output's: the key is the CRC
 * of the text. Any other Id is a damaged one. */
static BOOLEAN othersText(const char *id, ULONG bytes, const char *key)
{
    char own[9];
    ULONG i;
    for (i = 0; i < bytes && id[i]; ++i) ;
    if (i + 1 != bytes) return FALSE;
    levelKey(id, bytes, own);
    for (i = 0; i < 8 && own[i] == key[i]; ++i) ;
    return i == 8;
}

/* The saved levels of this wave output: WK_AUDIO_OK, with valid saying
 * whether there are any: a record whose Id is another output's text is none.
 * One that cannot be read is an error, never taken for none, which would
 * play at full. One that is damaged, or was cut before its Level or its Id,
 * gives silence, for the user to raise. */
static ULONG loadLevels(const char *key, const char *text, ULONG bytes, WK_AUDIO_LEVEL *level, WK_AUDIO_U32 *valid)
{
    char path[sizeof(AUDIO_LEVELS) + 8], *id;
    WK_HKEY handle;
    ULONG type = 0, n = bytes, size = bytes, i;
    BOOLEAN damaged = FALSE;
    LONG error;
    *valid = FALSE;
    levelPath(path, key);
    error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &handle);
    if (error != WK_ERROR_SUCCESS) return error == WK_ERROR_FILE_NOT_FOUND ? WK_AUDIO_OK : WK_AUDIO_IO_ERROR;
    for (;;) {
        id = WkPoolAllocate(size);
        if (!id) {
            WkPlatRegCloseKey(handle);
            return WK_AUDIO_NO_MEMORY;
        }
        n = size;
        error = WkPlatRegQueryValue(handle, "Id", &type, id, &n);
        /* A longer one is read whole. */
        if (error != WK_ERROR_MORE_DATA || n <= size) break;
        WkPoolFree(id);
        size = n;
    }
    if (error == WK_ERROR_SUCCESS && type == WK_REG_SZ && n == bytes) {
        for (i = 0; i < bytes && id[i] == text[i]; ++i) ;
    } else i = 0;
    if (error == WK_ERROR_SUCCESS && i == bytes) {
        n = sizeof(*level);
        error = WkPlatRegQueryValue(handle, "Level", &type, level, &n);
        damaged = error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_MORE_DATA ||
            (error == WK_ERROR_SUCCESS && !(type == WK_REG_BINARY && n == sizeof(*level) && levelsValid(level)));
        *valid = error == WK_ERROR_SUCCESS && !damaged;
    } else damaged = error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_MORE_DATA ||
        (error == WK_ERROR_SUCCESS && !(type == WK_REG_SZ && othersText(id, n, key)));
    if (damaged) {
        level->Master = level->Mute = 0;
        level->Wave = 0xffffffffUL;
        *valid = TRUE;
    }
    WkPoolFree(id);
    WkPlatRegCloseKey(handle);
    return error == WK_ERROR_SUCCESS || error == WK_ERROR_FILE_NOT_FOUND || error == WK_ERROR_MORE_DATA ?
        WK_AUDIO_OK : WK_AUDIO_IO_ERROR;
}

static BOOLEAN saveLevels(const char *key, const char *text, ULONG bytes, const WK_AUDIO_LEVEL *level)
{
    char path[sizeof(AUDIO_LEVELS) + 8];
    WK_HKEY handle;
    BOOLEAN ok;
    levelPath(path, key);
    if (WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, path, &handle) != WK_ERROR_SUCCESS) return FALSE;
    ok = WkPlatRegSetValue(handle, "Id", WK_REG_SZ, text, bytes) == WK_ERROR_SUCCESS &&
         WkPlatRegSetValue(handle, "Level", WK_REG_BINARY, level, sizeof(*level)) == WK_ERROR_SUCCESS;
    WkPlatRegCloseKey(handle);
    return ok;
}

/* WK_VXD_AUDIO_PIN_INFO and WK_VXD_AUDIO_SAVE_LEVELS (section 5.1). A save
 * answers OK, or IO_ERROR when the levels are in force and kept here but not
 * written; after any other answer the earlier ones hold. */
static ULONG pinInfoOrSave(ULONG operation, WK_AUDIO_REQUEST *r)
{
    const WK_AUDIO_POLICY *policy = WkPnpAudioPolicy();
    ULONG need = operation == WK_VXD_AUDIO_PIN_INFO ? sizeof(WK_AUDIO_PIN_INFO) : sizeof(WK_AUDIO_LEVEL);
    ULONG result, bytes;
    PVOID data = (PUCHAR)r + r->Offset;
    UNICODE_STRING reference;
    PDEVICE_OBJECT pdo;
    PFILE_OBJECT filter;
    ATTEMPT attempt;
    LEVELS *entry = NULL;
    char *text, key[9];
    if (!r->Pin.Instance || !policy || r->Length != need || (r->Offset & 3)) return WK_AUDIO_INVALID;
    if (operation == WK_VXD_AUDIO_SAVE_LEVELS && !levelsValid(data)) return WK_AUDIO_INVALID;
    result = requestFilter(WkPnpMediaLevelPin(r), r, &pdo, &reference, &filter);
    if (result != WK_AUDIO_OK) return result;
    text = levelIdentity(pdo, &reference, r->Pin.Pin, &bytes, &result);
    if (text) {
        levelKey(text, bytes, key);
        entry = levelEntry(text, bytes);
        if (!entry) result = WK_AUDIO_NO_MEMORY;
    } else if (result == WK_AUDIO_OK) result = WK_AUDIO_STALE;   /* every hosted node has an ID: this one has gone */
    if (operation == WK_VXD_AUDIO_PIN_INFO) {
        WK_AUDIO_PIN_INFO *info = data;
        zero(info, sizeof(*info));
        zero(&attempt, sizeof(attempt));
        attempt.Request = r;
        attempt.Level = TRUE;
        if (result == WK_AUDIO_OK && !instances(&attempt, filter, r->Pin.Pin, &info->PossibleCount, &info->CurrentCount)) result = WK_AUDIO_STALE;
        info->VolumeControl = policy->VolumeControl;
        info->SoftwareMixer = policy->SoftwareMixer;
        info->Quality = policy->Quality;
        info->BestAllowed = policy->BestAllowed;
        if (result == WK_AUDIO_OK) {
            copy(info->Key, key, sizeof(key));
            if (!entry->Known) {
                result = loadLevels(key, text, bytes, &entry->Level, &info->LevelsValid);
                entry->Known = result == WK_AUDIO_OK && info->LevelsValid;
            }
            if (entry->Known) {
                info->Levels = entry->Level;
                if (entry->Dirty) entry->Dirty = !saveLevels(key, text, bytes, &entry->Level);
                info->LevelsValid = entry->Dirty ? WK_AUDIO_LEVELS_UNWRITTEN : TRUE;
            }
        }
    } else if (result == WK_AUDIO_OK) {
        entry->Level = *(const WK_AUDIO_LEVEL *)data;
        entry->Known = TRUE;
        entry->Dirty = !saveLevels(key, text, bytes, &entry->Level);
        if (entry->Dirty) result = WK_AUDIO_IO_ERROR;
    }
    if (text) WkPoolFree(text);
    releaseFile(filter);
    WkObjectDereference(pdo);
    return result;
}

static ULONG formatOrOpen(ULONG operation, WK_AUDIO_REQUEST *r)
{
    UNICODE_STRING reference;
    ULONG result;
    PDEVICE_OBJECT pdo, owner;
    PFILE_OBJECT filter;
    ATTEMPT attempt;
    unsigned i;
    if (!r->Pin.Instance || (!midiDirection(r->Direction) && !validPcm(&r->Client))) return WK_AUDIO_BAD_FORMAT;
    if (r->State > WK_AUDIO_TRANSPORT || (r->State && r->Direction != WK_AUDIO_WAVE_OUT)) return WK_AUDIO_INVALID;
    /* A mixer device's own class alone may ask what its output plays. */
    owner = operation == WK_VXD_AUDIO_FORMAT && r->Direction == WK_AUDIO_WAVE_OUT ? WkPnpMediaLevelPin(r) : WkPnpMediaPin(r);
    result = requestFilter(owner, r, &pdo, &reference, &filter);
    if (result != WK_AUDIO_OK) return result;
    zero(&attempt, sizeof(attempt));
    attempt.Transport = r->State == WK_AUDIO_TRANSPORT;
    attempt.Request = r;
    attempt.Level = operation == WK_VXD_AUDIO_FORMAT && r->Direction == WK_AUDIO_WAVE_OUT;
    result = signature(filter, r->Pin.Pin, r->Direction, &r->Client, &r->Device, &attempt);
    if (result == WK_AUDIO_BAD_FORMAT && attempt.Transport) result = transportRefusal(filter, r->Pin.Pin, &attempt);
    if (result == WK_AUDIO_OK && operation == WK_VXD_AUDIO_OPEN) {
        result = WK_AUDIO_BUSY;
        for (i = 0; i < AUDIO_STREAMS; ++i) {
            STREAM *s = &streams[i];
            ULONG token;
            if (s->Pdo) continue;
            s->Pin = createPinFallback(filter, r, &attempt);
            if (!s->Pin) {
                result = !attempt.Transport ? WK_AUDIO_IO_ERROR :
                    removedStatus(attempt.Status) || dropped(&attempt) ? WK_AUDIO_STALE :
                    transportRefusal(filter, r->Pin.Pin, &attempt);
                break;
            }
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
    if (op == WK_VXD_AUDIO_PIN_INFO || op == WK_VXD_AUDIO_SAVE_LEVELS) return pinInfoOrSave(op, r);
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

/* Shutdown's admission is bounded. The call that holds it can be waiting for
 * a registry call the file worker has begun, and the worker may not run again
 * once KERNEL32 has gone (record 0021, section 3.5). */
#define SHUTDOWN_ADMISSION_MS 5000
static BOOLEAN takeCallForShutdown(VOID)
{
    ULONGLONG deadline = WkSchedInterruptTime() + (ULONGLONG)SHUTDOWN_ADMISSION_MS * 10000;
    for (;;) {
        LARGE_INTEGER left;
        ULONGLONG now;
        ULONG token = WkPlatDisable();
        if (!working) {
            working = TRUE;
            WvKeInitializeEvent(&released, NotificationEvent, FALSE);
            WkPlatRestore(token);
            return TRUE;
        }
        WkPlatRestore(token);
        now = WkSchedInterruptTime();
        if (now >= deadline) return FALSE;
        left.QuadPart = -(LONGLONG)(deadline - now);
        WvKeWaitForSingleObject(&released, Executive, KernelMode, FALSE, &left);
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
                    operation == WK_VXD_AUDIO_OPEN || operation == WK_VXD_AUDIO_POLL ||
                    operation == WK_VXD_AUDIO_PIN_INFO;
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
        if (operation == WK_VXD_AUDIO_CAPS || operation == WK_VXD_AUDIO_INIT ||
            operation == WK_VXD_AUDIO_EXIT || operation == WK_VXD_AUDIO_RETIRE)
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
    if (takeCallForShutdown()) {
        for (i = 0; i < AUDIO_STREAMS; ++i)
            if (streams[i].Pdo) closeStream(&streams[i]);
        endCall();
        call->Result = WK_AUDIO_OK;
    }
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
    call.Result = WK_AUDIO_UNAVAILABLE;
    WkSchedEntry(shutdown, &call);
    if (call.Result == WK_AUDIO_OK) forgetLevels();
    /* The call still out has the streams and the levels: nothing is freed. */
    else WkPlatDebug("WINWDM: hosted audio: a call still out at the shutdown, its levels not saved\r\n");
}
