/* Real gateway and I/O manager over the VMM and capture-driver stand-ins.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "stream_pattern.h"
#include "stream_pin_property.h"

#define VIDEO_FILTER_HANDLE 0x401U
#define VIDEO_PIN_HANDLE 0x402U
#define VIDEO_SIZE 614400U
#define VIDEO_MULTI_SIZE 64U
#define VIDEO_REMOVED ((NTSTATUS)0xc00002b6UL)

typedef struct { KSSTREAM_HEADER Header; KS_FRAME_INFO Info; } MODEL_EXTENDED;
static WK_GATE_TOKEN filterToken, pinToken, readToken, otherToken;
static WK_GATE_WAIT_OUT waitResult, nestedWait;
static ULONG nestedError, wantedTime, videoNestedChecks;
static UCHAR videoOutput[VIDEO_SIZE + 2];
static union {
    ULONGLONG Align;
    UCHAR Bytes[sizeof(WK_GATE_FILTER_IN) + WK_GATE_NAME_CHARS + 2];
} videoInput[2];
static WK_GATE_U32 videoCount[2];

VOID WkGateVideoForceReadGeneration(ULONG slot, ULONG low, ULONG high);

static void videoModelComplete(PIRP irp, NTSTATUS status, ULONG invalid)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG bytes = stack->Parameters.DeviceIoControl.OutputBufferLength;
    KSSTREAM_HEADER *first = irp->UserBuffer;
    ULONG stride = first->Size, offset;
    for (offset = 0; offset < bytes; offset += stride) {
        KSSTREAM_HEADER *h = (KSSTREAM_HEADER *)((PUCHAR)first + offset);
        ULONG i, n = h->FrameExtent < videoSampleSize ? h->FrameExtent : videoSampleSize;
        PUCHAR frame = h->Data;
        CHECK((ULONG_PTR)frame < (ULONG_PTR)videoOutput ||
              (ULONG_PTR)frame >= (ULONG_PTR)videoOutput + sizeof(videoOutput));
        CHECK(frame[0] == 0 && frame[n - 1] == 0 && !h->DataUsed);
        for (i = 0; i < n; ++i) frame[i] = (UCHAR)(i + (i >> 8) + offset);
        h->DataUsed = n;
        h->TypeSpecificFlags = 123 + offset / stride;
        h->OptionsFlags = 0x110;
        h->PresentationTime.Time = -37;
        h->Duration = 12345;
        if (stride == sizeof(MODEL_EXTENDED)) {
            KS_FRAME_INFO *extra = &((MODEL_EXTENDED *)h)->Info;
            CHECK(extra->ExtendedHeaderSize == sizeof(*extra) && !extra->OverlayAndReserved[0]);
            extra->dwFrameFlags = 17;
            extra->PictureNumber = 0x100000023LL + offset / stride;
            extra->DropCount = -2;
            extra->OverlayAndReserved[0] = 0xfedcba98;
        }
    }
    if (invalid == 2) first->DataUsed = 0;
    if (invalid == 3) first->Data = videoOutput;
    if (invalid == 4) first->DataUsed = first->FrameExtent + 1;
    finish(irp, status, invalid == 1 ? bytes - 1 : bytes);
}

static ULONG videoCall(ULONG code, ULONG process, ULONG device, const void *input, ULONG bytes, PVOID out, ULONG capacity)
{
    static ULONG depth;
    ULONG index = depth++, result;
    WK_DIOC p;
    CHECK(index < 2 && bytes <= sizeof(videoInput[0].Bytes));
    memset(&p, 0, sizeof(p));
    p.Code = code;
    p.Process = process;
    p.Device = device;
    if (bytes) {
        memcpy(videoInput[index].Bytes, input, bytes);
        p.In = (ULONG_PTR)videoInput[index].Bytes;
    }
    p.InBytes = bytes;
    p.Out = (ULONG_PTR)out;
    p.OutBytes = capacity;
    p.Returned = (ULONG_PTR)&videoCount[index];
    videoCount[index] = 0xfeedface;
    result = WkGateControl(&p);
    --depth;
    return result;
}

static WK_GATE_VIDEO_HEADER testVideoHeader(ULONG bytes)
{
    WK_GATE_VIDEO_HEADER h = {WK_GATE_VIDEO_LEVEL, bytes};
    return h;
}

static ULONG videoFilter(ULONG device, ULONG access, WK_GATE_TOKEN *reply)
{
    struct { WK_GATE_FILTER_IN Q; char Name[WK_GATE_NAME_CHARS + 1]; } q;
    ULONG bytes = sizeof(q.Q) + strlen(ifaceName) + 1;
    q.Q.Header = testVideoHeader(bytes);
    q.Q.Access = access;
    q.Q.NameBytes = bytes - sizeof(q.Q);
    strcpy(q.Name, ifaceName);
    return videoCall(WK_GATE_VIDEO_OPEN_FILTER, PROCESS, device, &q, bytes, reply, sizeof(*reply));
}

static ULONG videoPin(ULONG process, ULONG device, ULONG access, ULONG relative, ULONG reserved,
                      WK_GATE_TOKEN *reply)
{
    static const GUID iface = {STATIC_KSINTERFACESETID_Standard}, medium = {STATIC_KSMEDIUMSETID_Standard};
    static const GUID specifier = {STATIC_KSDATAFORMAT_SPECIFIER_NONE};
    static const GUID major = {WKSP_MAJOR_GUID}, sub = {WKSP_SUB_GUID};
    struct { WK_GATE_PIN_IN Q; KSPIN_CONNECT Connect; KSDATAFORMAT Format; } q;
    memset(&q, 0, sizeof(q));
    q.Q.Header = testVideoHeader(sizeof(q));
    q.Q.Filter = filterToken;
    q.Q.Access = access;
    q.Q.ConnectBytes = sizeof(q.Connect) + sizeof(q.Format);
    q.Connect.Interface.Set = iface;
    q.Connect.Medium.Set = medium;
    q.Connect.PinToHandle = relative;
    q.Connect.Priority.PriorityClass = KSPRIORITY_NORMAL;
    q.Connect.Priority.PrioritySubClass = 1;
    q.Format.FormatSize = sizeof(q.Format);
    q.Format.SampleSize = videoSampleSize;
    q.Format.Reserved = reserved;
    q.Format.MajorFormat = major;
    q.Format.SubFormat = sub;
    q.Format.Specifier = specifier;
    return videoCall(WK_GATE_VIDEO_OPEN_PIN, process, device, &q, sizeof(q), reply, sizeof(*reply));
}

static ULONG videoSubmitTest(ULONG size, ULONG count, ULONG kind, WK_GATE_TOKEN *reply)
{
    struct { WK_GATE_SUBMIT_IN Q; WK_GATE_U32 Extents[4]; } q;
    ULONG i, bytes = sizeof(q.Q) + count * sizeof(q.Extents[0]);
    q.Q.Header = testVideoHeader(bytes);
    q.Q.Pin = pinToken;
    q.Q.Count = count;
    q.Q.HeaderKind = kind;
    for (i = 0; i < count; ++i) q.Extents[i] = size;
    return videoCall(WK_GATE_VIDEO_SUBMIT, PROCESS, VIDEO_PIN_HANDLE, &q, bytes, reply, sizeof(*reply));
}

static WK_GATE_READ_IN videoIdentity(WK_GATE_TOKEN read, ULONG bytes)
{
    WK_GATE_READ_IN q;
    q.Header = testVideoHeader(bytes);
    q.Pin = pinToken;
    q.Read = read;
    return q;
}

static ULONG videoWaitAs(ULONG process, ULONG device, WK_GATE_TOKEN read, ULONG ms, WK_GATE_WAIT_OUT *reply)
{
    WK_GATE_WAIT_IN q;
    q.Request = videoIdentity(read, sizeof(q));
    q.WaitMs = ms;
    return videoCall(WK_GATE_VIDEO_WAIT, process, device, &q, sizeof(q), reply, sizeof(*reply));
}

static ULONG videoWaitTest(WK_GATE_TOKEN read, ULONG ms)
{
    return videoWaitAs(PROCESS, VIDEO_PIN_HANDLE, read, ms, &waitResult);
}

static ULONG videoDrainTest(WK_GATE_TOKEN read, ULONG index, ULONG offset, ULONG n, PVOID output)
{
    WK_GATE_DRAIN_IN q;
    q.Request = videoIdentity(read, sizeof(q));
    q.HeaderIndex = index;
    q.Offset = offset;
    q.Length = n;
    return videoCall(WK_GATE_VIDEO_DRAIN, PROCESS, VIDEO_PIN_HANDLE, &q, sizeof(q), output, n);
}

static ULONG videoEndTest(WK_GATE_TOKEN read, ULONG disposition)
{
    WK_GATE_RELEASE_IN q;
    ULONG code = disposition == 2 ? WK_GATE_VIDEO_CANCEL : WK_GATE_VIDEO_RELEASE;
    ULONG bytes = disposition == 2 ? sizeof(q.Request) : sizeof(q);
    q.Request = videoIdentity(read, bytes);
    q.Disposition = disposition;
    return videoCall(code, PROCESS, VIDEO_PIN_HANDLE, &q, bytes, NULL, 0);
}

static void videoFinishHeld(ULONG index, NTSTATUS status, ULONG invalid)
{
    PIRP irp = held[index];
    unhold(irp);
    videoModelComplete(irp, status, invalid);
}

static void videoDispatchClose(void)
{
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, VIDEO_PIN_HANDLE) == WK_GATE_PASS);
    CHECK(heldCount == 1);   /* the cancel has to wait for dispatch ownership */
}

static void videoAtQuota(void)
{
    waitHook = NULL;
    CHECK(WkGateRequestsInFlight() == 8);
    CHECK(videoEndTest(readToken, 2) == 0);
    CHECK(videoEndTest(readToken, 0) == 0);
    CHECK(videoSubmitTest(1, 1, 0, &otherToken) == 170);
}

static ULONG videoIntersection(WK_GATE_TOKEN binding, ULONG items, ULONG trailing, BOOLEAN malformed,
                               ULONG reserved)
{
    static const GUID pinSet = {STATIC_KSPROPSETID_Pin};
    static const GUID info = {STATIC_KSDATAFORMAT_SPECIFIER_VIDEOINFO};
    struct {
        WK_GATE_PROPERTY_IN Q;
        KSP_PIN Pin;
        KSMULTIPLE_ITEM List;
        KS_DATARANGE_VIDEO Range;
        ULONG Extra;
    } q;
    ULONG bytes = sizeof(q.Q) + sizeof(q.Pin) + sizeof(q.List) + sizeof(q.Range) + trailing;
    /* KSDATARANGE_VIDEO aligns its counters in the private input copy, so
     * build the wire tail without any alignment at its start. */
    UCHAR wire[sizeof(q)];
    memset(&q, 0, sizeof(q));
    q.Q.Header = testVideoHeader(bytes);
    q.Q.Binding = binding;
    q.Q.PropertyBytes = bytes - sizeof(q.Q);
    q.Q.DataBytes = 4;
    q.Pin.Property.Set = pinSet;
    q.Pin.Property.Id = KSPROPERTY_PIN_DATAINTERSECTION;
    q.Pin.Property.Flags = KSPROPERTY_TYPE_GET;
    q.List.Count = items;
    q.List.Size = sizeof(q.List) + sizeof(q.Range);
    q.Range.DataRange.FormatSize = sizeof(q.Range);
    q.Range.DataRange.Reserved = reserved;
    q.Range.DataRange.Specifier = info;
    q.Range.VideoInfoHeader.bmiHeader.biSize = malformed ? 44 : 40;
    memcpy(wire, &q.Q, sizeof(q.Q));
    memcpy(wire + sizeof(q.Q), &q.Pin, sizeof(q.Pin));
    memcpy(wire + sizeof(q.Q) + sizeof(q.Pin), &q.List, sizeof(q.List));
    memcpy(wire + sizeof(q.Q) + sizeof(q.Pin) + sizeof(q.List), &q.Range, sizeof(q.Range));
    if (trailing) memset(wire + bytes - trailing, 0x99, trailing);
    return videoCall(WK_GATE_VIDEO_PROPERTY, PROCESS, VIDEO_FILTER_HANDLE, wire, bytes, videoOutput + 1, 4);
}

static void videoRemapOutput(void)
{
    layOut(videoOutput, sizeof(videoOutput), R_PRESENT);
}

static void videoDropCount(void)
{
    layOut(&videoCount[0], sizeof(videoCount[0]), R_PRESENT);
}

static void videoCloseBeforeOpenCopy(void)
{
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, VIDEO_FILTER_HANDLE) == WK_GATE_PASS);
}

static void videoCloseDuringCopy(void)
{
    dioc(WK_DIOC_CLOSE, PROCESS, VIDEO_PIN_HANDLE);
    passes(5);
    CHECK(closes == 0);
}

static void videoTimeoutHook(void)
{
    if (clockMs < wantedTime) return;
    waitHook = NULL;
    nestedError = videoWaitAs(PROCESS, VIDEO_PIN_HANDLE, readToken, 0, &nestedWait);
    CHECK(nestedError == 170);
    CHECK(videoWaitAs(PROCESS, VIDEO_PIN_HANDLE, otherToken, 0, &nestedWait) == 1460);
    ++videoNestedChecks;
    videoFinishHeld(0, STATUS_SUCCESS, 0);
}

static void videoExitHook(void)
{
    waitHook = NULL;
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, VIDEO_FILTER_HANDLE) == WK_GATE_PASS);
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, VIDEO_PIN_HANDLE) == WK_GATE_PASS);
}

static void videoNestedDrain(void)
{
    CHECK(videoDrainTest(readToken, 0, 0, 4, videoOutput + 1) == 170);
    CHECK(videoDrainTest(otherToken, 0, 0, 4, videoOutput + 9) == 0);
    ++videoNestedChecks;
}

static ULONG videoPropertyTest(ULONG device, WK_GATE_TOKEN target, GUID set, ULONG id,
                              ULONG flags, ULONG dataBytes, ULONG tail)
{
    struct { WK_GATE_PROPERTY_IN Q; KSPROPERTY Prop; ULONG Value; } q;
    ULONG bytes = sizeof(q.Q) + sizeof(q.Prop) + tail;
    q.Q.Header = testVideoHeader(bytes);
    q.Q.Binding = target;
    q.Q.PropertyBytes = sizeof(q.Prop);
    q.Q.DataBytes = dataBytes;
    q.Prop.Set = set;
    q.Prop.Id = id;
    q.Prop.Flags = flags;
    q.Value = KSSTATE_RUN;
    return videoCall(WK_GATE_VIDEO_PROPERTY, PROCESS, device, &q, bytes,
                     flags == KSPROPERTY_TYPE_SET ? NULL : videoOutput + 1,
                     flags == KSPROPERTY_TYPE_SET ? 0 : dataBytes);
}

static void testVideoVersions(void)
{
    static const struct { ULONG Code, Bytes; } cases[] = {
        {WK_GATE_VIDEO_OPEN_FILTER, sizeof(WK_GATE_FILTER_IN) + 2},
        {WK_GATE_VIDEO_OPEN_PIN, sizeof(WK_GATE_PIN_IN) + sizeof(KSPIN_CONNECT) + sizeof(KSDATAFORMAT)},
        {WK_GATE_VIDEO_PROPERTY, sizeof(WK_GATE_PROPERTY_IN) + sizeof(KSPROPERTY)},
        {WK_GATE_VIDEO_SUBMIT, sizeof(WK_GATE_SUBMIT_IN) + sizeof(WK_GATE_U32)},
        {WK_GATE_VIDEO_WAIT, sizeof(WK_GATE_WAIT_IN)},
        {WK_GATE_VIDEO_DRAIN, sizeof(WK_GATE_DRAIN_IN)},
        {WK_GATE_VIDEO_CANCEL, sizeof(WK_GATE_READ_IN)},
        {WK_GATE_VIDEO_RELEASE, sizeof(WK_GATE_RELEASE_IN)}
    };
    struct {
        WK_GATE_VIDEO_HEADER Header;
        UCHAR Tail[sizeof(WK_GATE_PIN_IN) + sizeof(KSPIN_CONNECT) + sizeof(KSDATAFORMAT) -
                   sizeof(WK_GATE_VIDEO_HEADER)];
    } q = {{9, 0}, {0}};
    ULONG i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        q.Header.Bytes = cases[i].Bytes;
        CHECK(videoCall(cases[i].Code, PROCESS, VIDEO_FILTER_HANDLE, &q, q.Header.Bytes, NULL, 0) == 1306 &&
              !videoCount[0]);
    }
    CHECK(!WkGateRequestsInFlight());
}

static ULONG videoClientProperty(ULONG id, ULONG reserved, BOOLEAN appendPin)
{
    struct { WK_GATE_PROPERTY_IN Q; KSP_PIN Pin; } q;
    ULONG bytes;
    memset(&q.Pin, 0xa5, sizeof(q.Pin));
    bytes = buildPinProperty(&q.Pin, 0, id);
    if (reserved) q.Pin.Reserved = reserved;
    q.Q.PropertyBytes = appendPin ? sizeof(q.Pin) : bytes;
    q.Q.Header = testVideoHeader(sizeof(q.Q) + q.Q.PropertyBytes);
    q.Q.Binding = filterToken;
    q.Q.DataBytes = 4;
    return videoCall(WK_GATE_VIDEO_PROPERTY, PROCESS, VIDEO_FILTER_HANDLE, &q, q.Q.Header.Bytes, videoOutput + 1, 4);
}

static void testVideoMulti(ULONG count, ULONG kind)
{
    ULONG i, j, stride = kind ? sizeof(MODEL_EXTENDED) : sizeof(KSSTREAM_HEADER);
    CHECK(videoSubmitTest(VIDEO_MULTI_SIZE, count, kind, &readToken) == 0 &&
          videoCount[0] == sizeof(readToken));
    passes(4);
    CHECK(videoWaitTest(readToken, 0) == 0 && waitResult.Count == count &&
          videoCount[0] == sizeof(waitResult.Count) + count * sizeof(waitResult.Samples[0]));
    for (i = 0; i < count; ++i) {
        const WK_GATE_SAMPLE *m = &waitResult.Samples[i];
        ULONG bad = 0;
        CHECK(m->DataUsed == VIDEO_MULTI_SIZE && m->TypeSpecificFlags == 123 + i &&
              m->OptionsFlags == 0x110 && m->Numerator == 1 && m->Denominator == 1);
        CHECK(m->FrameFlags == (kind ? 17U : 0) && m->PictureNumber[0] == (kind ? 0x23U + i : 0) &&
              m->PictureNumber[1] == kind && m->DropCount[0] == (kind ? (ULONG)-2 : 0) &&
              m->DropCount[1] == (kind ? 0xffffffffU : 0));
        memset(videoOutput, 0x5a, VIDEO_MULTI_SIZE + 2);
        CHECK(videoDrainTest(readToken, i, 0, VIDEO_MULTI_SIZE, videoOutput + 1) == 0 &&
              videoCount[0] == VIDEO_MULTI_SIZE);
        for (j = 0; j < VIDEO_MULTI_SIZE; ++j)
            if (videoOutput[j + 1] != (UCHAR)(j + i * stride)) ++bad;
        CHECK(!bad && videoOutput[0] == 0x5a && videoOutput[VIDEO_MULTI_SIZE + 1] == 0x5a);
    }
    CHECK(videoEndTest(readToken, 1) == 0);
    passes(4);
    CHECK(!WkGateRequestsInFlight());
}

static void videoRemoveDuringWait(void)
{
    waitHook = NULL;
    CHECK(heldCount == 2);
    if (heldCount != 2) return;
    videoFinishHeld(1, VIDEO_REMOVED, 0);
    CHECK(videoWaitAs(PROCESS, VIDEO_PIN_HANDLE, otherToken, 0, &nestedWait) == 1167);
    videoFinishHeld(0, VIDEO_REMOVED, 0);
}

static void testVideo(void)
{
    static const GUID pinSet = {STATIC_KSPROPSETID_Pin}, connection = {STATIC_KSPROPSETID_Connection};
    WK_GATE_VIDEO_INFO info = {0};
    WK_GATE_TOKEN eight[8] = {{0}}, stale;
    ULONG i, before, cancelBefore, offset, bad = 0;
    BOOLEAN started;
    layOut(&info, sizeof(info), R_PRESENT | R_WRITE);
    layOut(&filterToken, sizeof(filterToken), R_PRESENT | R_WRITE);
    layOut(&pinToken, sizeof(pinToken), R_PRESENT | R_WRITE);
    layOut(&readToken, sizeof(readToken), R_PRESENT | R_WRITE);
    layOut(&otherToken, sizeof(otherToken), R_PRESENT | R_WRITE);
    layOut(eight, sizeof(eight), R_PRESENT | R_WRITE);
    layOut(&waitResult, sizeof(waitResult), R_PRESENT | R_WRITE);
    layOut(&nestedWait, sizeof(nestedWait), R_PRESENT | R_WRITE);
    layOut(videoOutput, sizeof(videoOutput), R_PRESENT | R_WRITE);
    layOut(videoInput, sizeof(videoInput), R_PRESENT);
    layOut(videoCount, sizeof(videoCount), R_PRESENT | R_WRITE);
    CHECK(videoCall(WK_GATE_VIDEO_VERSION, PROCESS, 1, NULL, 0, &info, 35) == 122 && !videoCount[0]);
    CHECK(videoCall(WK_GATE_VIDEO_VERSION, PROCESS, 1, NULL, 0, &info, sizeof(info)) == 0 &&
          videoCount[0] == 36 && info.Version == 2 && info.Capabilities == 1 &&
          info.MaxControlBytes == 262144 && info.MaxHeaders == 4 && info.MaxFrameBytes == 1048576 &&
          info.MaxRequestFrameBytes == 2097152 && info.MaxLiveFrameBytes == 4194304 &&
          info.MaxReadRequests == 7 && info.MaxWaitMs == 60000);
    CHECK(WK_GATE_VIDEO_CAPABLE(info, videoCount[0]) && !WK_GATE_VIDEO_CAPABLE(info, 16));
    info.Version = 1;
    CHECK(!WK_GATE_VIDEO_CAPABLE(info, sizeof(info)));
    info.Version = 2;
    info.Capabilities = 0;
    CHECK(!WK_GATE_VIDEO_CAPABLE(info, sizeof(info)));
    testVideoVersions();
    {
        struct { WK_GATE_FILTER_IN Q; char Name[WK_GATE_NAME_CHARS + 2]; } q;
        ULONG n = sizeof(q.Name) - 1;
        memset(q.Name, 'x', n);
        q.Name[n] = 0;
        q.Q.Access = 1;
        q.Q.NameBytes = n + 1;
        q.Q.Header = testVideoHeader(sizeof(q.Q) + q.Q.NameBytes);
        CHECK(videoCall(WK_GATE_VIDEO_OPEN_FILTER, PROCESS, VIDEO_FILTER_HANDLE, &q,
            q.Q.Header.Bytes, &filterToken, sizeof(filterToken)) == 87);
        q.Name[--n] = 0;
        q.Q.NameBytes = n + 1;
        q.Q.Header = testVideoHeader(sizeof(q.Q) + q.Q.NameBytes);
        CHECK(videoCall(WK_GATE_VIDEO_OPEN_FILTER, PROCESS, VIDEO_FILTER_HANDLE, &q,
            q.Q.Header.Bytes, &filterToken, sizeof(filterToken)) == 2);
    }
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, WK_GATE_GENERIC_READ, &filterToken) == 87);
    ifaceEnabled = 0;
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 3, &filterToken) == 2);
    ifaceEnabled = 1;
    before = creates;
    lockHook = videoCloseBeforeOpenCopy;
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 1, &filterToken) == 6 && (ULONG)creates == before);
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 1, &filterToken) == 0 &&
          seenCreateMode == UserMode && seenOptions == (FILE_OPEN << 24) &&
          seenShare == (FILE_SHARE_READ | FILE_SHARE_WRITE) && seenAccess == (1 | SYNCHRONIZE) &&
          !strcmp(seenName, "\\pinref"));
    CHECK(videoPin(PROCESS + 1, VIDEO_PIN_HANDLE, 1, 0, 0, &pinToken) == 6);
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 3, 0, 0, &pinToken) == 5);
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 1, 0x1234, 0, &pinToken) == 87);
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 1, 0, 1, &pinToken) == 87);
    videoSampleSize = VIDEO_MULTI_SIZE;
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 1, 0, 0, &pinToken) == 0 && seenCreateMode == UserMode &&
          seenOptions == (FILE_OPEN << 24) && seenName[0] == '{');
    before = videoProperties;
    CHECK(videoPropertyTest(VIDEO_PIN_HANDLE, pinToken, connection, 0, 2, 4, 4) == 5);
    CHECK(videoPropertyTest(VIDEO_PIN_HANDLE, pinToken, connection, 17, 1, 4, 0) == 87);
    CHECK(videoPropertyTest(VIDEO_PIN_HANDLE, pinToken, connection, 0, 1, 4, 4) == 87);
    CHECK(videoPropertyTest(VIDEO_PIN_HANDLE, filterToken, pinSet, 1, 1, 4, 0) == 6);
    CHECK(gate(WK_GATE_VIDEO_RELEASE + 4, VIDEO_FILTER_HANDLE, NULL, 0, NULL, 0) == 50);
    CHECK(videoProperties == before && gate(C_NEITH, VIDEO_PIN_HANDLE, NULL, 0, NULL, 0) == 50);
    videoOutput[1] = 0xaa;
    CHECK(videoPropertyTest(VIDEO_FILTER_HANDLE, filterToken, pinSet, 1, 1, 0, 0) == 234 &&
          videoCount[0] == 4 && videoOutput[1] == 0xaa);
    before = videoProperties;
    layOut(videoInput, sizeof(videoInput), 0);
    CHECK(videoClientProperty(KSPROPERTY_PIN_CTYPES, 0, FALSE) == 87 && !videoCount[0] &&
          videoOutput[1] == 0xaa && videoProperties == before);
    layOut(videoInput, sizeof(videoInput), R_PRESENT);
    CHECK(videoClientProperty(KSPROPERTY_PIN_CTYPES, 0, FALSE) == 0 &&
          seenIn == sizeof(KSPROPERTY) && videoCount[0] == 4 && videoOutput[1] == 0x68);
    CHECK(videoClientProperty(KSPROPERTY_PIN_CINSTANCES, 0, FALSE) == 0 &&
          seenIn == sizeof(KSP_PIN) && videoCount[0] == 4);
    CHECK(videoClientProperty(KSPROPERTY_PIN_CTYPES, 0, TRUE) == 87 && !videoCount[0]);
    CHECK(videoClientProperty(KSPROPERTY_PIN_CINSTANCES, 1, FALSE) == 87 && !videoCount[0] &&
          videoProperties == before + 2);
    CHECK(videoIntersection(filterToken, 1, 0, FALSE, 0) == 0);
    CHECK(videoIntersection(filterToken, 2, 0, FALSE, 0) == 87);
    CHECK(videoIntersection(filterToken, 1, 4, FALSE, 0) == 87);
    CHECK(videoIntersection(filterToken, 1, 0, TRUE, 0) == 87);
    CHECK(videoIntersection(filterToken, 1, 0, FALSE, 1) == 87);
    testVideoMulti(3, 0);
    testVideoMulti(4, 1);
    videoSampleSize = VIDEO_SIZE;
    CHECK(dioc(WK_GATE_CLOSE, PROCESS, VIDEO_PIN_HANDLE) == 0);
    CHECK(dioc(WK_GATE_CLOSE, PROCESS, VIDEO_FILTER_HANDLE) == 0);
    passes(4);
    stale = filterToken;
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 3, &filterToken) == 0 && memcmp(&filterToken, &stale, sizeof(stale)));
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 3, 0, 0, &pinToken) == 0);
    CHECK(videoPropertyTest(VIDEO_PIN_HANDLE, pinToken, connection, 0, 2, 4, 4) == 0 && !videoCount[0]);
    CHECK(videoPropertyTest(VIDEO_FILTER_HANDLE, stale, pinSet, 1, 1, 4, 0) == 6);

    CHECK(videoSubmitTest(0, 1, 0, &readToken) == 87);
    CHECK(videoSubmitTest(1048577, 1, 0, &readToken) == 87);
    CHECK(videoSubmitTest(1048576, 3, 0, &readToken) == 87);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 1, &readToken) == 0 && videoCount[0] == sizeof(readToken));
    CHECK(videoWaitAs(PROCESS + 1, VIDEO_PIN_HANDLE, readToken, 0, &waitResult) == 6);
    CHECK(videoWaitAs(PROCESS, VIDEO_FILTER_HANDLE, readToken, 0, &waitResult) == 6);
    CHECK(videoWaitTest(readToken, 60001) == 87);
    CHECK(videoWaitTest(readToken, 0) == 1460);
    passes(4);
    CHECK(videoWaitTest(readToken, 0) == 0 && waitResult.Count == 1 &&
          videoCount[0] == 60 && waitResult.Samples[0].DataUsed == VIDEO_SIZE &&
          waitResult.Samples[0].TypeSpecificFlags == 123 && waitResult.Samples[0].OptionsFlags == 0x110 &&
          waitResult.Samples[0].PresentationTime[0] == (ULONG)-37 &&
          waitResult.Samples[0].PresentationTime[1] == 0xffffffffU &&
          waitResult.Samples[0].Duration[0] == 12345 && waitResult.Samples[0].FrameFlags == 17 &&
          waitResult.Samples[0].PictureNumber[0] == 0x23 && waitResult.Samples[0].PictureNumber[1] == 1 &&
          waitResult.Samples[0].DropCount[0] == (ULONG)-2 && waitResult.Samples[0].DropCount[1] == 0xffffffffU);
    CHECK(videoEndTest(readToken, 2) == 1168 && videoEndTest(readToken, 1) == 87);
    CHECK(videoDrainTest(readToken, 1, 0, 4, videoOutput + 1) == 87);
    CHECK(videoDrainTest(readToken, 0, 1, 4, videoOutput + 1) == 87);
    memset(videoOutput, 0x5a, sizeof(videoOutput));
    layOut(videoOutput, sizeof(videoOutput), R_PRESENT);
    CHECK(videoDrainTest(readToken, 0, 0, 4, videoOutput + 1) == 87 && videoOutput[1] == 0x5a);
    layOut(videoOutput, sizeof(videoOutput), R_PRESENT | R_WRITE);
    lockHookAfter = 4;   /* count zero, output check, input copy, then output copy */
    lockHook = videoRemapOutput;
    CHECK(videoDrainTest(readToken, 0, 0, 4, videoOutput + 1) == 87 && !videoCount[0] &&
          videoOutput[1] == 0x5a && !lockHook);
    layOut(videoOutput, sizeof(videoOutput), R_PRESENT | R_WRITE);
    lockHookAfter = 5;
    lockHook = videoDropCount;
    CHECK(videoDrainTest(readToken, 0, 0, 4, videoOutput + 1) == 87 && !videoCount[0] && videoOutput[1] == 0);
    /* Restore the count range; its failed write left the cursor uncommitted. */
    layOut(videoCount, sizeof(videoCount), R_PRESENT | R_WRITE);
    for (offset = 0; offset < VIDEO_SIZE;) {
        ULONG bytes = VIDEO_SIZE - offset > WK_GATE_MAX_BUFFER ? WK_GATE_MAX_BUFFER : VIDEO_SIZE - offset;
        CHECK(videoDrainTest(readToken, 0, offset, bytes, videoOutput + 1 + offset) == 0 && videoCount[0] == bytes);
        offset += bytes;
    }
    for (i = 0; i < VIDEO_SIZE; ++i)
        if (videoOutput[i + 1] != (UCHAR)(i + (i >> 8))) ++bad;
    CHECK(!bad && videoOutput[0] == 0x5a && videoOutput[VIDEO_SIZE + 1] == 0x5a);
    CHECK(videoEndTest(readToken, 1) == 0 && videoEndTest(readToken, 1) == 6);
    passes(4);
    CHECK(!WkGateRequestsInFlight());

    videoMode = 2;
    before = videoDispatches;
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    CHECK(videoEndTest(readToken, 2) == 0);
    passes(4);
    CHECK(videoDispatches == before && videoWaitTest(readToken, 0) == 995 && !videoCount[0]);
    CHECK(videoEndTest(readToken, 0) == 0);
    passes(4);

    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &otherToken) == 0);
    passes(4);
    CHECK(heldCount == 2 && videoWaitTest(readToken, 20) == 1460 && videoCount[0] == 0);
#ifdef WK_KIT_LOAD
    CHECK(videoWaitTest(readToken, WK_GATE_VIDEO_MAX_WAIT) == 1460 && videoCount[0] == 0);
    CHECK(!strcmp(lastLog, "WINWDM video gateway: long WAIT returned 1460 and released its reference\r\n"));
#endif
    wantedTime = clockMs + 31000;
    waitHook = videoTimeoutHook;
    CHECK(videoWaitTest(readToken, 60000) == 0 && videoNestedChecks == 1 && clockMs >= wantedTime);
    CHECK(waitResult.Samples[0].FrameFlags == 0 && waitResult.Samples[0].PictureNumber[0] == 0);
    CHECK(videoEndTest(otherToken, 2) == 0 && videoEndTest(otherToken, 2) == 0);
    passes(4);
    CHECK(heldCount == 1 && videoWaitTest(otherToken, 0) == 995);
    CHECK(videoEndTest(otherToken, 0) == 0);
    passes(4);
    CHECK(WkGateRequestsInFlight() == 2);
    completeHeld(0, STATUS_SUCCESS, 0);
    passes(4);
    CHECK(WkGateRequestsInFlight() == 1 && videoEndTest(readToken, 0) == 0);
    passes(4);

    videoMode = 1;
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &otherToken) == 0);
    passes(4);
    cancelBefore = cancels;
    CHECK(videoEndTest(readToken, 2) == 0 && videoEndTest(readToken, 2) == 0);
    passes(4);
    CHECK(heldCount == 1 && (ULONG)cancels == cancelBefore + 1);
    CHECK(videoWaitTest(readToken, 0) == 995 && videoWaitTest(otherToken, 0) == 1460);
    CHECK(videoEndTest(readToken, 0) == 0);
    completeHeld(0, VIDEO_REMOVED, 0);
    CHECK(videoWaitTest(otherToken, 0) == 1167 && !videoCount[0]);
    CHECK(videoEndTest(otherToken, 0) == 0);
    passes(4);

    videoMode = 2;
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &otherToken) == 0);
    passes(4);
    waitHook = videoRemoveDuringWait;
    CHECK(videoWaitTest(readToken, 60000) == 1167 && !videoCount[0]);
    CHECK(videoEndTest(readToken, 0) == 0 && videoEndTest(otherToken, 0) == 0);
    passes(4);
    CHECK(!heldCount && !WkGateRequestsInFlight());
    videoMode = 1;

    for (i = 1; i <= 4; ++i) {
        CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
        passes(4);
        videoFinishHeld(0, STATUS_SUCCESS, i);
        CHECK(videoWaitTest(readToken, 0) == 13 && !videoCount[0]);
        CHECK(videoDrainTest(readToken, 0, 0, 4, videoOutput + 1) == 13);
        CHECK(videoEndTest(readToken, 0) == 0);
        passes(4);
    }
    CHECK(videoSubmitTest(1048576, 2, 0, &readToken) == 0);
    CHECK(videoSubmitTest(1048576, 2, 0, &otherToken) == 0);
    CHECK(videoSubmitTest(1, 1, 0, &eight[0]) == 170);
    CHECK(videoEndTest(readToken, 0) == 0 && videoEndTest(otherToken, 0) == 0);
    passes(4);

    for (i = 0; i < 7; ++i) CHECK(videoSubmitTest(1, 1, 0, &eight[i]) == 0);
    CHECK(WkGateRequestsInFlight() == 7 && videoSubmitTest(1, 1, 0, &eight[7]) == 170);
    CHECK(openAs(0x403, "GATE0", 0) == 0);
    readToken = eight[0];
    waitHook = videoAtQuota;
    CHECK(gate(C_ECHO, 0x403, NULL, 0, NULL, 0) == 0);
    for (i = 1; i < 7; ++i) CHECK(videoEndTest(eight[i], 0) == 0);
    dioc(WK_DIOC_CLOSE, PROCESS, 0x403);
    passes(8);
    CHECK(!heldCount && !WkGateRequestsInFlight());

    WkGateVideoForceReadGeneration(1, 0xffffffffU, 0xfffffffeU);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0 &&
          readToken.Slot == 1 && !readToken.GenerationLow && readToken.GenerationHigh == 0xffffffffU);
    CHECK(videoEndTest(readToken, 0) == 0);
    passes(4);
    WkGateVideoForceReadGeneration(1, 0xfffffffeU, 0xffffffffU);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0 && readToken.Slot == 1 &&
          readToken.GenerationLow == 0xffffffffU && readToken.GenerationHigh == 0xffffffffU);
    CHECK(videoEndTest(readToken, 0) == 0);
    passes(4);
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &otherToken) == 0 && otherToken.Slot != 1);
    CHECK(videoWaitTest(readToken, 0) == 6);

    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, VIDEO_FILTER_HANDLE) == WK_GATE_PASS);
    CHECK(videoPin(PROCESS, 0x404, 3, 0, 0, &pinToken) == 6);
    CHECK(videoWaitTest(otherToken, 0) == 1460);
    passes(4);
    videoFinishHeld(0, STATUS_SUCCESS, 0);
    videoMode = 0;
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    passes(4);
    lockHookAfter = 4;
    lockHook = videoNestedDrain;
    CHECK(videoDrainTest(readToken, 0, 0, 4, videoOutput + 1) == 0 && videoNestedChecks == 2);
    CHECK(videoEndTest(readToken, 0) == 0);
    passes(4);
    closes = 0;
    lockHookAfter = 4;
    lockHook = videoCloseDuringCopy;
    CHECK(videoDrainTest(otherToken, 0, 4, 4, videoOutput + 1) == 995 && !videoCount[0]);
    passes(4);
    CHECK(closes == 2 && !WkGateRequestsInFlight());

    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 3, &filterToken) == 0);
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 3, 0, 0, &pinToken) == 0);
    videoMode = 2;
    videoCleanupHolds = TRUE;
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    passes(4);
    started = heldCount == 1;
    before = cleanups;
    closes = 0;
    waitHook = videoExitHook;   /* VWIN32 delivers per-handle exit notices */
    CHECK(videoWaitTest(readToken, 60000) == 995 && !videoCount[0]);
#ifdef WK_KIT_LOAD
    CHECK(!strcmp(lastLog, "WINWDM video gateway: long WAIT returned 995 and released its reference\r\n"));
#endif
    passes(4);
    CHECK(started && (ULONG)cleanups == before + 2 && closes == 0 && WkGateRequestsInFlight() == 1);
    completeHeld(0, STATUS_CANCELLED, 0);
    passes(4);
    CHECK(closes == 2 && !WkGateRequestsInFlight());
    videoCleanupHolds = FALSE;
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 3, &filterToken) == 0);
    CHECK(videoPin(PROCESS, VIDEO_PIN_HANDLE, 3, 0, 0, &pinToken) == 0);
    CHECK(videoWaitTest(readToken, 0) == 6);
    videoMode = 3;
    cancelBefore = cancels;
    CHECK(videoSubmitTest(VIDEO_SIZE, 1, 0, &readToken) == 0);
    passes(4);
    CHECK((ULONG)cancels == cancelBefore + 1 && videoWaitTest(readToken, 0) == 6);
    CHECK(dioc(WK_DIOC_OPEN, PROCESS, VIDEO_FILTER_HANDLE) == WK_GATE_PASS);
    CHECK(videoFilter(VIDEO_FILTER_HANDLE, 3, &filterToken) == 50);
    passes(4);
    CHECK(!heldCount && !WkGateRequestsInFlight() && !locks);
    printf("vmm_gate_video_test: record 0053 transport and rundown exercised\n");
}
