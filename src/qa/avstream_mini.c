/* Guest binding for the synthetic AVStream video source (record 0053).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "../kernel/nt_legacy.h"
#include <ks.h>
#include "../kernel/ks_avstream.h"
#include "avstream_video.h"
#ifdef WK_KS_K1
#include "avstream_k1.h"
#define K1_INSTANCES 2
#else
#define K1_INSTANCES 1
#endif
#ifdef WK_KS_K3
#include "avstream_k3.h"
#endif

/* KSCATEGORY_CAPTURE from Windows 2000 DDK inc/ks.h. */
static const GUID capture[] = {{0x65e8773d,0x8f56,0x11d0,{0xa3,0xb9,0,0xa0,0xc9,0x22,0x31,0x96}}};
static KSDATARANGE videoRange = {
    sizeof(KSDATARANGE), 0, AVS_VIDEO_BYTES, 0,
    {AVS_VIDEO_GUID}, {AVS_RGB24_GUID}, {AVS_VIDEOINFO_GUID}
};
static PKSDATARANGE ranges[] = {&videoRange};

static NTSTATUS NTAPI createPin(PKSPIN pin, PIRP irp)
{
    AVS_VIDEO *video = ExAllocatePoolWithTag(NonPagedPool, sizeof(*video), 0x74537641UL);
    NTSTATUS status;
    (void)irp;
    if (!video) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(video, sizeof(*video));
    status = KsAddItemToObjectBag(pin->Bag, video, NULL);
    if (NT_SUCCESS(status)) pin->Context = video;
    else ExFreePool(video);
#ifdef WK_KS_K1
    if (NT_SUCCESS(status)) WkK1PinCreate(pin);
#endif
    return status;
}

#ifdef WK_KS_K1
static NTSTATUS NTAPI closePin(PKSPIN pin, PIRP irp)
{
    (void)irp;
    WkK1PinClose(pin);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI processPin(PKSPIN pin)
{
    NTSTATUS status;
    if (WkK1Process(pin, &status)) return status;
    return WkAvsVideoProcess(pin);
}
#else
#define closePin NULL
#define processPin WkAvsVideoProcess
#endif

static NTSTATUS NTAPI intersect(PVOID context, PIRP irp, PKSP_PIN pin, PKSDATARANGE input,
                               PKSDATARANGE matching, ULONG available, PVOID out, PULONG size)
{
    (void)context;
    (void)irp;
    (void)pin;
    (void)input;
    (void)matching;
    *size = sizeof(WkAvsVideoFormat);
    if (available < *size) return available ? STATUS_BUFFER_TOO_SMALL : STATUS_BUFFER_OVERFLOW;
    RtlCopyMemory(out, &WkAvsVideoFormat, *size);
    return STATUS_SUCCESS;
}

static const KSPIN_DISPATCH pinDispatch = {
    createPin, closePin, processPin, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};
static const KSPIN_DESCRIPTOR_EX pins[] = {{
    &pinDispatch, NULL,
    {0, NULL, 0, NULL, 1, ranges, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_SINK, capture, NULL,
#ifdef WK_AVS_TEST
     0, NULL
#else
     {0}
#endif
    },
    KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY, K1_INSTANCES, 0, NULL, intersect
}};
static const KSFILTER_DESCRIPTOR filter = {
    NULL, NULL, KSFILTER_DESCRIPTOR_VERSION, 0, NULL,
    1, sizeof(pins[0]), pins, 1, capture, 0, 0, NULL, 0, NULL, NULL
};
static const KSFILTER_DESCRIPTOR *const filters[] = {&filter};
#ifdef WK_KS_K1
static const KSDEVICE_DISPATCH deviceDispatch = {
    NULL, WkK1Start, WkK1PostStart, WkK1QueryStop, NULL, NULL, WkK1QueryRemove, NULL, WkK1Remove
};
#define DEVICE_DISPATCH &deviceDispatch
#else
#define DEVICE_DISPATCH NULL
#endif
static const KSDEVICE_DESCRIPTOR device = {DEVICE_DISPATCH, 1, filters, KSDEVICE_DESCRIPTOR_VERSION};

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
#ifdef WK_KS_K3
    WkK3Entry();
#endif
#ifdef WK_KS_K1
    WkK1FilterDescriptor = &filter;
#endif
    return KsInitializeDriver(driver, path, &device);
}
