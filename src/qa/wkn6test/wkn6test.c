/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ndis.h>
#include <usb.h>
#include <usbdlib.h>
#include <usbioctl.h>
#include "wkn6tpure.h"

#define FX_TAG 't6KW'
#define FX_RX 4
#define FX_RX_SIZE 2048
#define FX_PIPE_MAX 4096
#define FX_SYNC_MS 2000
#define FX_MULTICAST 32
#define FX_SPEED 100000000
#define FX_FILTERS (NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_BROADCAST | \
                    NDIS_PACKET_TYPE_MULTICAST | NDIS_PACKET_TYPE_ALL_MULTICAST | \
                    NDIS_PACKET_TYPE_PROMISCUOUS)

enum counter {
    INIT, RESTART, PAUSE, SENDS, RECVS, RETURNS, RESETS, OIDS, HALTS,
    LAST_HALT, LAST_PNP, COUNTERS
};

enum operation { OP_PAUSE, OP_RESTART, OP_OID, OP_RESET };

typedef struct fixture FIXTURE;

typedef struct {
    FIXTURE *Adapter;
    PIRP Irp;
    struct _URB_BULK_OR_INTERRUPT_TRANSFER Urb;
    BOOLEAN Busy, Done, CancelIssued, Loaned;
    NTSTATUS Status;
    ULONG Length;
    UCHAR Buffer[FX_RX_SIZE];
} USB_IO;

typedef struct {
    FIXTURE *Adapter;
    enum operation Op;
    PNDIS_OID_REQUEST Request;
    BOOLEAN Cancelled;
} WORK;

struct fixture {
    NDIS_HANDLE Handle, Pool, Timer;
    PDEVICE_OBJECT Usb;
    CCHAR StackSize;
    USBD_CONFIGURATION_HANDLE Configuration;
    USBD_PIPE_HANDLE In, Out;
    KSPIN_LOCK Lock;
    BOOLEAN Running, Gone, Halting, Pump;
    volatile BOOLEAN Shutdown;
    BOOLEAN PendPause, PendRestart, PendOid, PendReset, HangReported;
    BOOLEAN CopyReceive, ResourcesReceive;
    ULONG HangAfterSends, Workers, Loans;
    WORK *OidWork;
    ULONG Counts[COUNTERS];
    ULONG Filter, Lookahead, MulticastLength;
    UCHAR Multicast[FX_MULTICAST * 6], Mac[6], Config[512];
    NDIS_STATISTICS_INFO Stats;
    USB_IO Rx[FX_RX], Tx;
    PNET_BUFFER_LIST SendHead, SendTail, Sending;
    PNET_BUFFER SendBuffer;
    BOOLEAN CancelSending;
    PMDL TxPartial;
    ULONG TxKind, TxLength;
};

static NDIS_HANDLE driverHandle;
static KSPIN_LOCK totalsLock;
static ULONG totals[COUNTERS];

static void zero(PVOID dst, ULONG n)
{
    NdisZeroMemory(dst, n);
}

static void copy(PVOID dst, const VOID *src, ULONG n)
{
    if (n) NdisMoveMemory(dst, src, n);
}

static void say(const char *what, ULONG value)
{
    DbgPrint("WKN6TEST: %s %lu\n", what, value);
}

static void countLocked(FIXTURE *a, enum counter which)
{
    KIRQL irql;
    ++a->Counts[which];
    KeAcquireSpinLock(&totalsLock, &irql);
    ++totals[which];
    KeReleaseSpinLock(&totalsLock, irql);
}

static void summary(const ULONG *c)
{
    DbgPrint("WKN6TEST: summary init=%lu restart=%lu pause=%lu sends=%lu recv=%lu "
             "returns=%lu resets=%lu oids=%lu halts=%lu\n",
             c[INIT], c[RESTART], c[PAUSE], c[SENDS], c[RECVS],
             c[RETURNS], c[RESETS], c[OIDS], c[HALTS]);
}

static NDIS_HANDLE openConfig(NDIS_HANDLE handle)
{
    NDIS_CONFIGURATION_OBJECT config;
    NDIS_HANDLE opened = NULL;
    zero(&config, sizeof(config));
    config.Header.Type = NDIS_OBJECT_TYPE_CONFIGURATION_OBJECT;
    config.Header.Revision = NDIS_CONFIGURATION_OBJECT_REVISION_1;
    config.Header.Size = NDIS_SIZEOF_CONFIGURATION_OBJECT_REVISION_1;
    config.NdisHandle = handle;
    if (NdisOpenConfigurationEx(&config, &opened) != NDIS_STATUS_SUCCESS) return NULL;
    return opened;
}

static ULONG readKnob(NDIS_HANDLE config, PCWSTR keyword)
{
    NDIS_STRING name;
    NDIS_STATUS status;
    PNDIS_CONFIGURATION_PARAMETER param = NULL;
    RtlInitUnicodeString(&name, keyword);
    NdisReadConfiguration(&status, &param, config, &name, NdisParameterInteger);
    if (status != NDIS_STATUS_SUCCESS || !param) return 0;
    return param->ParameterData.IntegerData;
}

static void readKnobs(FIXTURE *a)
{
    NDIS_HANDLE config = openConfig(a->Handle);
    if (!config) return;
    a->PendPause = readKnob(config, L"PendPause") != 0;
    a->PendRestart = readKnob(config, L"PendRestart") != 0;
    a->PendOid = readKnob(config, L"PendOid") != 0;
    a->PendReset = readKnob(config, L"PendReset") != 0;
    a->CopyReceive = readKnob(config, L"CopyReceive") != 0;
    a->ResourcesReceive = readKnob(config, L"ResourcesReceive") != 0;
    a->HangAfterSends = readKnob(config, L"HangAfterSends");
    NdisCloseConfiguration(config);
}

static void record(FIXTURE *a)
{
    static const PCWSTR keys[COUNTERS] = {
        L"Init", L"Restart", L"Pause", L"Sends", L"Recvs", L"Returns",
        L"Resets", L"Oids", L"Halts", L"LastHaltReason", L"LastPnPEvent"
    };
    ULONG values[COUNTERS], i;
    KIRQL irql;
    NDIS_HANDLE config;
    NDIS_CONFIGURATION_PARAMETER param;
    NDIS_STRING name;
    NDIS_STATUS status;

    KeAcquireSpinLock(&a->Lock, &irql);
    copy(values, a->Counts, sizeof(values));
    KeReleaseSpinLock(&a->Lock, irql);
    summary(values);
    config = openConfig(a->Handle);
    if (!config) {
        say("configuration open failed", 0);
        return;
    }
    zero(&param, sizeof(param));
    param.ParameterType = NdisParameterInteger;
    for (i = 0; i < COUNTERS; ++i) {
        RtlInitUnicodeString(&name, keys[i]);
        param.ParameterData.IntegerData = values[i];
        NdisWriteConfiguration(&status, config, &name, &param);
        if (status != NDIS_STATUS_SUCCESS)
            DbgPrint("WKN6TEST: configuration index %lu status 0x%08lx\n", i, (ULONG)status);
    }
    NdisCloseConfiguration(config);
}

static NTSTATUS syncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    NdisSetEvent((PNDIS_EVENT)context);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static void prepareIrp(FIXTURE *a, PIRP irp, PVOID urb)
{
    PIO_STACK_LOCATION sp;
    IoInitializeIrp(irp, IoSizeOfIrp(a->StackSize), a->StackSize);
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    sp->Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
    sp->Parameters.Others.Argument1 = urb;
}

/* A URB given to the device below and waited for, at PASSIVE_LEVEL (in
 * MiniportInitialize only). */
static NTSTATUS callUsb(FIXTURE *a, PURB urb)
{
    NDIS_EVENT done;
    PIRP irp = NULL;
    NTSTATUS st;
    if (NdisAllocateMemoryWithTag((PVOID *)&irp, IoSizeOfIrp(a->StackSize), FX_TAG) != NDIS_STATUS_SUCCESS)
        return STATUS_INSUFFICIENT_RESOURCES;
    NdisInitializeEvent(&done);
    prepareIrp(a, irp, urb);
    IoSetCompletionRoutine(irp, syncDone, &done, TRUE, TRUE, TRUE);
    IoCallDriver(a->Usb, irp);
    if (!NdisWaitEvent(&done, FX_SYNC_MS)) {
        IoCancelIrp(irp);
        NdisWaitEvent(&done, 0);
    }
    st = irp->IoStatus.Status;
    NdisFreeMemory(irp, IoSizeOfIrp(a->StackSize), 0);
    if (!NT_SUCCESS(st) || !USBD_SUCCESS(urb->UrbHeader.Status)) {
        say("urb failed, function", urb->UrbHeader.Function);
        say("  irp status", (ULONG)st);
        say("  urb status", (ULONG)urb->UrbHeader.Status);
    }
    if (NT_SUCCESS(st) && !USBD_SUCCESS(urb->UrbHeader.Status)) st = STATUS_UNSUCCESSFUL;
    return st;
}

static NTSTATUS getDescriptor(FIXTURE *a, UCHAR type, UCHAR index, USHORT language, PVOID buf, ULONG length,
                              ULONG *got)
{
    struct _URB_CONTROL_DESCRIPTOR_REQUEST u;
    NTSTATUS st;
    zero(&u, sizeof(u));
    UsbBuildGetDescriptorRequest((PURB)&u, (USHORT)sizeof(u), type, index, language, buf, NULL, length, NULL);
    st = callUsb(a, (PURB)&u);
    *got = NT_SUCCESS(st) ? u.TransferBufferLength : 0;
    return st;
}

static int hexDigit(USHORT ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

/* The device's MAC address string, twelve hexadecimal digits in UTF-16. */
static int readMac(FIXTURE *a, UCHAR index, UCHAR mac[6])
{
    UCHAR s[64];
    ULONG got = 0, i;
    if (!index || !NT_SUCCESS(getDescriptor(a, USB_STRING_DESCRIPTOR_TYPE, index, 0x0409, s, sizeof(s), &got)) ||
        got < 2 + 24 || s[0] < 2 + 24)
        return 0;
    for (i = 0; i < 12; ++i) {
        int v = hexDigit((USHORT)(s[2 + 2 * i] | (s[3 + 2 * i] << 8)));
        if (v < 0) return 0;
        if (i & 1) mac[i / 2] = (UCHAR)(mac[i / 2] | v);
        else mac[i / 2] = (UCHAR)(v << 4);
    }
    return 1;
}

/* The configuration with the control interface and the data interface's
 * idle alternate setting, then the data interface's alternate setting with
 * the bulk pipes, as the rdcutnet shape selects them (record 0039, section
 * 7.2): a SELECT_INTERFACE, not the configuration request alone, is what
 * reliably gives the bulk pipes of a composite device. */
static NTSTATUS selectCdc(FIXTURE *a, PUSB_CONFIGURATION_DESCRIPTOR cd, const WKN6T_CDC *f)
{
    ULONG controlSize = GET_USBD_INTERFACE_SIZE(f->ControlEndpoints);
    ULONG idleSize = GET_USBD_INTERFACE_SIZE(f->DataIdleEndpoints);
    ULONG size;
    USBD_CONFIGURATION_HANDLE config;
    PURB urb = NULL;
    PUSBD_INTERFACE_INFORMATION in;
    NTSTATUS st;
    ULONG i;
    if (f->ControlEndpoints > 2) return STATUS_NOT_SUPPORTED;
    size = sizeof(struct _URB_SELECT_CONFIGURATION) - sizeof(USBD_INTERFACE_INFORMATION) + controlSize + idleSize;
    if (NdisAllocateMemoryWithTag((PVOID *)&urb, size, FX_TAG) != NDIS_STATUS_SUCCESS)
        return STATUS_INSUFFICIENT_RESOURCES;
    zero(urb, size);
    UsbBuildSelectConfigurationRequest(urb, (USHORT)size, cd);
    in = &urb->UrbSelectConfiguration.Interface;
    in->Length = (USHORT)controlSize;
    in->InterfaceNumber = f->Control;
    in->AlternateSetting = 0;
    in->NumberOfPipes = f->ControlEndpoints;
    for (i = 0; i < in->NumberOfPipes; ++i) in->Pipes[i].MaximumTransferSize = FX_PIPE_MAX;
    in = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)in + controlSize);
    in->Length = (USHORT)idleSize;
    in->InterfaceNumber = f->Data;
    in->AlternateSetting = 0;
    in->NumberOfPipes = f->DataIdleEndpoints;
    for (i = 0; i < in->NumberOfPipes; ++i) in->Pipes[i].MaximumTransferSize = FX_PIPE_MAX;
    st = callUsb(a, urb);
    config = urb->UrbSelectConfiguration.ConfigurationHandle;
    NdisFreeMemory(urb, size, 0);
    say("select configuration", (ULONG)st);
    if (!NT_SUCCESS(st)) return st;
    a->Configuration = config;
    size = sizeof(struct _URB_SELECT_INTERFACE) - sizeof(USBD_INTERFACE_INFORMATION) + GET_USBD_INTERFACE_SIZE(2);
    urb = NULL;
    if (NdisAllocateMemoryWithTag((PVOID *)&urb, size, FX_TAG) != NDIS_STATUS_SUCCESS)
        return STATUS_INSUFFICIENT_RESOURCES;
    zero(urb, size);
    UsbBuildSelectInterfaceRequest(urb, (USHORT)size, config, f->Data, f->DataSetting);
    in = &urb->UrbSelectInterface.Interface;
    /* The macro leaves the interface's length at zero, which Windows 2000's
     * USBD refuses with STATUS_BUFFER_TOO_SMALL (the 2000 DDK's usbdlib.h;
     * read on the rig, docs/testing/wpa-test-miniport.md). */
    in->Length = (USHORT)GET_USBD_INTERFACE_SIZE(2);
    in->NumberOfPipes = 2;
    for (i = 0; i < 2; ++i) in->Pipes[i].MaximumTransferSize = FX_PIPE_MAX;
    st = callUsb(a, urb);
    say("select interface, data interface and setting", ((ULONG)f->Data << 8) | f->DataSetting);
    say("  status", (ULONG)st);
    if (NT_SUCCESS(st)) {
        say("  pipes", in->NumberOfPipes);
        for (i = 0; i < in->NumberOfPipes && i < 2; ++i) {
            if (in->Pipes[i].PipeType != UsbdPipeTypeBulk) continue;
            if (in->Pipes[i].EndpointAddress & 0x80) a->In = in->Pipes[i].PipeHandle;
            else a->Out = in->Pipes[i].PipeHandle;
        }
        if (!a->In || !a->Out) st = STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    NdisFreeMemory(urb, size, 0);
    return st;
}

/* The device's CDC Ethernet configuration selected; its MAC address read. */
static NTSTATUS startUsb(FIXTURE *a, UCHAR mac[6])
{
    USB_DEVICE_DESCRIPTOR dd;
    WKN6T_CDC f;
    ULONG got, i, total;
    NTSTATUS st = getDescriptor(a, USB_DEVICE_DESCRIPTOR_TYPE, 0, 0, &dd, sizeof(dd), &got);
    if (!NT_SUCCESS(st)) return st;
    if (got < sizeof(dd)) return STATUS_DEVICE_DATA_ERROR;
    say("configurations", dd.bNumConfigurations);
    for (i = 0; i < dd.bNumConfigurations; ++i) {
        st = getDescriptor(a, USB_CONFIGURATION_DESCRIPTOR_TYPE, (UCHAR)i, 0, a->Config, 9, &got);
        if (!NT_SUCCESS(st) || got < 9) continue;
        total = a->Config[2] | (a->Config[3] << 8);
        if (total < 9 || total > sizeof(a->Config)) continue;
        st = getDescriptor(a, USB_CONFIGURATION_DESCRIPTOR_TYPE, (UCHAR)i, 0, a->Config, total, &got);
        say("configuration index and length", (i << 16) | total);
        if (!NT_SUCCESS(st) || got < total || !Wkn6tFindCdc(a->Config, total, &f)) continue;
        say("  CDC Ethernet, control and data interfaces", ((ULONG)f.Control << 8) | f.Data);
        if (!readMac(a, f.MacString, mac)) {
            /* A locally administered address: 02, then "WKN6", then 00. */
            static const UCHAR fallback[6] = { 0x02, 0x57, 0x4B, 0x4E, 0x36, 0x00 };
            copy(mac, fallback, 6);
        }
        return selectCdc(a, (PUSB_CONFIGURATION_DESCRIPTOR)a->Config, &f);
    }
    return STATUS_DEVICE_CONFIGURATION_ERROR;
}

static NTSTATUS ioDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    USB_IO *io = context;
    FIXTURE *a = io->Adapter;
    KIRQL irql;
    (void)device;
    KeAcquireSpinLock(&a->Lock, &irql);
    io->Status = irp->IoStatus.Status;
    if (NT_SUCCESS(io->Status) && !USBD_SUCCESS(io->Urb.Hdr.Status))
        io->Status = STATUS_UNSUCCESSFUL;
    io->Length = io->Urb.TransferBufferLength;
    io->Done = TRUE;
    KeReleaseSpinLock(&a->Lock, irql);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* The pump owns submission, cancel and reuse. Completion only marks Done,
 * so a synchronous completion cannot resubmit or free the IRP inline. */
static void submit(USB_IO *io, BOOLEAN receive, ULONG length, PVOID data, PMDL mdl)
{
    FIXTURE *a = io->Adapter;
    zero(&io->Urb, sizeof(io->Urb));
    UsbBuildInterruptOrBulkTransferRequest((PURB)&io->Urb, sizeof(io->Urb),
        receive ? a->In : a->Out, data, mdl, length,
        receive ? USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK : USBD_TRANSFER_DIRECTION_OUT,
        NULL);
    prepareIrp(a, io->Irp, &io->Urb);
    IoSetCompletionRoutine(io->Irp, ioDone, io, TRUE, TRUE, TRUE);
    io->Busy = TRUE;
    io->CancelIssued = FALSE;
    IoCallDriver(a->Usb, io->Irp);
}

static BOOLEAN reap(USB_IO *io, BOOLEAN cancel)
{
    KIRQL irql;
    BOOLEAN done;
    KeAcquireSpinLock(&io->Adapter->Lock, &irql);
    done = io->Done;
    if (done) {
        io->Done = FALSE;
        io->Busy = FALSE;
    }
    KeReleaseSpinLock(&io->Adapter->Lock, irql);
    if (!done && io->Busy && cancel && !io->CancelIssued) {
        io->CancelIssued = TRUE;
        IoCancelIrp(io->Irp);
    }
    return done;
}

enum frame_kind { DIRECTED, MULTICAST, BROADCAST };

static enum frame_kind frameKind(const UCHAR *data)
{
    ULONG i;
    if (!(data[0] & 1)) return DIRECTED;
    for (i = 0; i < 6; ++i)
        if (data[i] != 0xff) return MULTICAST;
    return BROADCAST;
}

static BOOLEAN accepts(FIXTURE *a, const UCHAR *data, enum frame_kind kind)
{
    ULONG i;
    if (a->Filter & NDIS_PACKET_TYPE_PROMISCUOUS) return TRUE;
    if (kind == DIRECTED)
        return (a->Filter & NDIS_PACKET_TYPE_DIRECTED) && RtlEqualMemory(a->Mac, data, 6);
    if (kind == BROADCAST) return (a->Filter & NDIS_PACKET_TYPE_BROADCAST) != 0;
    if (a->Filter & NDIS_PACKET_TYPE_ALL_MULTICAST) return TRUE;
    if (a->Filter & NDIS_PACKET_TYPE_MULTICAST)
        for (i = 0; i < a->MulticastLength; i += 6)
            if (RtlEqualMemory(a->Multicast + i, data, 6)) return TRUE;
    return FALSE;
}

#define FX_STATS (NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV | \
                  NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_RCV | \
                  NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_RCV | \
                  NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV | \
                  NDIS_STATISTICS_FLAGS_VALID_RCV_ERROR | \
                  NDIS_STATISTICS_FLAGS_VALID_RCV_DISCARDS | \
                  NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT | \
                  NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_XMIT | \
                  NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_XMIT | \
                  NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT | \
                  NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR)

static void rxRelease(FIXTURE *a, PNET_BUFFER_LIST list)
{
    USB_IO *slot = NET_BUFFER_LIST_MINIPORT_RESERVED(list)[0];
    PVOID allocation = NET_BUFFER_LIST_MINIPORT_RESERVED(list)[1];
    PMDL mdl = NET_BUFFER_FIRST_MDL(NET_BUFFER_LIST_FIRST_NB(list));
    KIRQL irql;

    NdisFreeNetBufferList(list);
    NdisFreeMdl(mdl);
    if (allocation) NdisFreeMemory(allocation, 0, 0);
    KeAcquireSpinLock(&a->Lock, &irql);
    if (slot) slot->Loaned = FALSE;
    --a->Loans;
    KeReleaseSpinLock(&a->Lock, irql);
}

static void rxFrame(FIXTURE *a, USB_IO *io)
{
    PVOID allocation = NULL;
    PUCHAR data = io->Buffer;
    PNET_BUFFER_LIST list = NULL;
    PMDL mdl = NULL;
    ULONG length = io->Length;
    ULONG flags = 0;
    enum frame_kind kind;
    KIRQL irql;
    BOOLEAN accept;

    if (!NT_SUCCESS(io->Status) || length < WKN6T_FRAME_MIN || length > WKN6T_FRAME_MAX) {
        KeAcquireSpinLock(&a->Lock, &irql);
        ++a->Stats.ifInErrors;
        KeReleaseSpinLock(&a->Lock, irql);
        return;
    }
    kind = frameKind(data);
    KeAcquireSpinLock(&a->Lock, &irql);
    accept = accepts(a, data, kind);
    KeReleaseSpinLock(&a->Lock, irql);
    if (!accept) return;
    if (a->CopyReceive) {
        allocation = NdisAllocateMemoryWithTagPriority(a->Handle, length, FX_TAG, NormalPoolPriority);
        if (allocation) {
            copy(allocation, data, length);
            data = allocation;
        }
    }
    if (!a->CopyReceive || allocation) {
        mdl = NdisAllocateMdl(a->Handle, data, length);
        if (mdl) list = NdisAllocateNetBufferAndNetBufferList(a->Pool, 0, 0, mdl, 0, length);
    }
    if (!list) {
        if (mdl) NdisFreeMdl(mdl);
        if (allocation) NdisFreeMemory(allocation, 0, 0);
        KeAcquireSpinLock(&a->Lock, &irql);
        ++a->Stats.ifInDiscards;
        KeReleaseSpinLock(&a->Lock, irql);
        return;
    }
    NET_BUFFER_LIST_MINIPORT_RESERVED(list)[0] = allocation ? NULL : io;
    NET_BUFFER_LIST_MINIPORT_RESERVED(list)[1] = allocation;
    list->SourceHandle = a->Handle;
    KeAcquireSpinLock(&a->Lock, &irql);
    io->Loaned = allocation == NULL;
    ++a->Loans;
    a->Stats.ifHCInOctets += length;
    if (kind == DIRECTED) ++a->Stats.ifHCInUcastPkts;
    else if (kind == MULTICAST) ++a->Stats.ifHCInMulticastPkts;
    else ++a->Stats.ifHCInBroadcastPkts;
    countLocked(a, RECVS);
    KeReleaseSpinLock(&a->Lock, irql);

    if (KeGetCurrentIrql() == DISPATCH_LEVEL) flags |= NDIS_RECEIVE_FLAGS_DISPATCH_LEVEL;
    if (a->ResourcesReceive) flags |= NDIS_RECEIVE_FLAGS_RESOURCES;
    DbgPrint("WKN6TEST: receive nbls 1 mode=%s\n",
             (flags & NDIS_RECEIVE_FLAGS_RESOURCES) ? "resources" : allocation ? "copy" : "normal");
    NdisMIndicateReceiveNetBufferLists(a->Handle, list, 0, 1, flags);
    if (a->ResourcesReceive) rxRelease(a, list);
}

static VOID returnLists(NDIS_HANDLE context, PNET_BUFFER_LIST list, ULONG flags)
{
    FIXTURE *a = context;
    ULONG n = 0, i;
    KIRQL irql;
    PNET_BUFFER_LIST tail = list;
    (void)flags;
    /* Keep the final loan outstanding until the trace and counts are done. */
    while (tail) {
        ++n;
        tail = NET_BUFFER_LIST_NEXT_NBL(tail);
    }
    KeAcquireSpinLock(&a->Lock, &irql);
    for (i = 0; i < n; ++i) countLocked(a, RETURNS);
    KeReleaseSpinLock(&a->Lock, irql);
    say("return", n);
    while (list) {
        PNET_BUFFER_LIST next = NET_BUFFER_LIST_NEXT_NBL(list);
        rxRelease(a, list);
        list = next;
    }
}

static BOOLEAN active(FIXTURE *a)
{
    KIRQL irql;
    BOOLEAN running;
    KeAcquireSpinLock(&a->Lock, &irql);
    running = a->Running && !a->Gone && !a->Halting && !a->Shutdown;
    KeReleaseSpinLock(&a->Lock, irql);
    return running;
}

static void completeSend(FIXTURE *a, PNET_BUFFER_LIST list, NDIS_STATUS status)
{
    KIRQL irql;
    NET_BUFFER_LIST_NEXT_NBL(list) = NULL;
    NET_BUFFER_LIST_STATUS(list) = status;
    KeAcquireSpinLock(&a->Lock, &irql);
    countLocked(a, SENDS);
    KeReleaseSpinLock(&a->Lock, irql);
    NdisMSendNetBufferListsComplete(a->Handle, list,
        KeGetCurrentIrql() == DISPATCH_LEVEL ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0);
}

/* Borrow a full MDL as is, or describe a window with a partial MDL.
 * Chained frames and Ethernet/USB padding need contiguous scratch bytes.
 */
static NDIS_STATUS txFrame(FIXTURE *a, PNET_BUFFER nb)
{
    PMDL mdl = NET_BUFFER_CURRENT_MDL(nb);
    ULONG length = NET_BUFFER_DATA_LENGTH(nb);
    ULONG offset = NET_BUFFER_CURRENT_MDL_OFFSET(nb);
    ULONG wire = Wkn6tWireLength(length);
    PUCHAR data;

    if (!wire || !mdl || offset > MmGetMdlByteCount(mdl)) return NDIS_STATUS_INVALID_PACKET;
    a->TxLength = length;
    if (wire == length && length <= MmGetMdlByteCount(mdl) - offset) {
        data = MmGetSystemAddressForMdlSafe(mdl, NormalPagePriority);
        if (!data) return NDIS_STATUS_RESOURCES;
        a->TxKind = frameKind(data + offset);
        if (offset || length != MmGetMdlByteCount(mdl) || mdl->Next) {
            PVOID start = (PUCHAR)MmGetMdlVirtualAddress(mdl) + offset;
            a->TxPartial = IoAllocateMdl(start, length, FALSE, FALSE, NULL);
            if (!a->TxPartial) return NDIS_STATUS_RESOURCES;
            IoBuildPartialMdl(mdl, a->TxPartial, start, length);
            mdl = a->TxPartial;
        }
        submit(&a->Tx, FALSE, wire, NULL, mdl);
    } else {
        ULONG done = 0;
        for (; mdl && done < length; mdl = mdl->Next, offset = 0) {
            ULONG span = MmGetMdlByteCount(mdl) - offset;
            if (span > length - done) span = length - done;
            if (span) {
                data = MmGetSystemAddressForMdlSafe(mdl, NormalPagePriority);
                if (!data) return NDIS_STATUS_RESOURCES;
                copy(a->Tx.Buffer + done, data + offset, span);
                done += span;
            }
        }
        if (done != length) return NDIS_STATUS_INVALID_PACKET;
        zero(a->Tx.Buffer + length, wire - length);
        a->TxKind = frameKind(a->Tx.Buffer);
        submit(&a->Tx, FALSE, wire, a->Tx.Buffer, NULL);
    }
    return NDIS_STATUS_PENDING;
}

static void pumpSend(FIXTURE *a, BOOLEAN running)
{
    PNET_BUFFER_LIST finished = NULL;
    NDIS_STATUS status = NDIS_STATUS_SUCCESS;
    KIRQL irql;
    BOOLEAN cancel;

    KeAcquireSpinLock(&a->Lock, &irql);
    if (!a->Sending && a->SendHead) {
        a->Sending = a->SendHead;
        a->SendHead = NET_BUFFER_LIST_NEXT_NBL(a->Sending);
        if (!a->SendHead) a->SendTail = NULL;
        a->SendBuffer = NET_BUFFER_LIST_FIRST_NB(a->Sending);
        a->CancelSending = NET_BUFFER_LIST_STATUS(a->Sending) == NDIS_STATUS_REQUEST_ABORTED;
    }
    cancel = a->CancelSending;
    KeReleaseSpinLock(&a->Lock, irql);

    if (!a->Sending) return;
    if (reap(&a->Tx, cancel || !running)) {
        if (a->TxPartial) {
            IoFreeMdl(a->TxPartial);
            a->TxPartial = NULL;
        }
        KeAcquireSpinLock(&a->Lock, &irql);
        if (NT_SUCCESS(a->Tx.Status) && a->Tx.Length == Wkn6tWireLength(a->TxLength)) {
            a->Stats.ifHCOutOctets += a->TxLength;
            if (a->TxKind == DIRECTED) ++a->Stats.ifHCOutUcastPkts;
            else if (a->TxKind == MULTICAST) ++a->Stats.ifHCOutMulticastPkts;
            else ++a->Stats.ifHCOutBroadcastPkts;
        } else {
            ++a->Stats.ifOutErrors;
            status = NDIS_STATUS_FAILURE;
        }
        KeReleaseSpinLock(&a->Lock, irql);
        a->SendBuffer = NET_BUFFER_NEXT_NB(a->SendBuffer);
    }
    if (a->Tx.Busy) return;
    if (cancel) status = NDIS_STATUS_REQUEST_ABORTED;
    else if (!running) status = NDIS_STATUS_PAUSED;
    else if (status == NDIS_STATUS_SUCCESS && a->SendBuffer)
        status = txFrame(a, a->SendBuffer);
    if (status == NDIS_STATUS_PENDING) return;

    KeAcquireSpinLock(&a->Lock, &irql);
    if (a->CancelSending) status = NDIS_STATUS_REQUEST_ABORTED;
    finished = a->Sending;
    a->Sending = NULL;
    a->CancelSending = FALSE;
    KeReleaseSpinLock(&a->Lock, irql);
    completeSend(a, finished, status);
}

static VOID sendLists(NDIS_HANDLE context, PNET_BUFFER_LIST lists, NDIS_PORT_NUMBER port, ULONG flags)
{
    FIXTURE *a = context;
    PNET_BUFFER_LIST list, tail = NULL;
    ULONG n = 0, frames = 0;
    KIRQL irql;
    (void)port;
    (void)flags;

    for (list = lists; list; list = NET_BUFFER_LIST_NEXT_NBL(list)) {
        PNET_BUFFER nb;
        ++n;
        tail = list;
        for (nb = NET_BUFFER_LIST_FIRST_NB(list); nb; nb = NET_BUFFER_NEXT_NB(nb)) ++frames;
    }
    DbgPrint("WKN6TEST: send nbls %lu frames %lu\n", n, frames);
    if (!tail) return;
    KeAcquireSpinLock(&a->Lock, &irql);
    if (a->Running && !a->Gone && !a->Halting && !a->Shutdown) {
        for (list = lists; list; list = NET_BUFFER_LIST_NEXT_NBL(list))
            NET_BUFFER_LIST_STATUS(list) = NDIS_STATUS_PENDING;
        if (a->SendTail) NET_BUFFER_LIST_NEXT_NBL(a->SendTail) = lists;
        else a->SendHead = lists;
        a->SendTail = tail;
        lists = NULL;
    }
    KeReleaseSpinLock(&a->Lock, irql);
    while (lists) {
        list = NET_BUFFER_LIST_NEXT_NBL(lists);
        completeSend(a, lists, NDIS_STATUS_PAUSED);
        lists = list;
    }
}

static VOID cancelSend(NDIS_HANDLE context, PVOID id)
{
    FIXTURE *a = context;
    PNET_BUFFER_LIST list;
    KIRQL irql;

    /* The pump keeps ownership until completion even for cancelled lists,
     * so a concurrent pause can drain every accepted send. */
    KeAcquireSpinLock(&a->Lock, &irql);
    if (a->Sending && NDIS_GET_NET_BUFFER_LIST_CANCEL_ID(a->Sending) == id)
        a->CancelSending = TRUE;
    for (list = a->SendHead; list; list = NET_BUFFER_LIST_NEXT_NBL(list))
        if (NDIS_GET_NET_BUFFER_LIST_CANCEL_ID(list) == id)
            NET_BUFFER_LIST_STATUS(list) = NDIS_STATUS_REQUEST_ABORTED;
    KeReleaseSpinLock(&a->Lock, irql);
}

static BOOLEAN takePump(FIXTURE *a, BOOLEAN drain)
{
    KIRQL irql;
    BOOLEAN take;
    KeAcquireSpinLock(&a->Lock, &irql);
    take = !a->Pump && (drain || (a->Running && !a->Gone && !a->Halting && !a->Shutdown));
    if (take) a->Pump = TRUE;
    KeReleaseSpinLock(&a->Lock, irql);
    return take;
}

static void dropPump(FIXTURE *a)
{
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    a->Pump = FALSE;
    KeReleaseSpinLock(&a->Lock, irql);
}

static VOID tick(PVOID reserved1, PVOID context, PVOID reserved2, PVOID reserved3)
{
    FIXTURE *a = context;
    ULONG i;
    KIRQL irql;
    BOOLEAN loaned;
    (void)reserved1;
    (void)reserved2;
    (void)reserved3;
    if (!takePump(a, FALSE)) return;
    for (i = 0; i < FX_RX; ++i) {
        USB_IO *io = a->Rx + i;
        if (reap(io, FALSE) && active(a)) rxFrame(a, io);
        KeAcquireSpinLock(&a->Lock, &irql);
        loaned = io->Loaned;
        KeReleaseSpinLock(&a->Lock, irql);
        if (!io->Busy && !loaned && active(a))
            submit(io, TRUE, FX_RX_SIZE, io->Buffer, NULL);
    }
    pumpSend(a, active(a));
    dropPump(a);
}

static void drain(FIXTURE *a)
{
    ULONG i, busy;
    KIRQL irql;
    while (!takePump(a, TRUE)) NdisMSleep(1000);
    do {
        for (i = 0, busy = 0; i < FX_RX; ++i) {
            reap(a->Rx + i, TRUE);
            if (a->Rx[i].Busy) ++busy;
        }
        pumpSend(a, FALSE);
        KeAcquireSpinLock(&a->Lock, &irql);
        busy += a->Loans + (a->Sending != NULL) + (a->SendHead != NULL);
        KeReleaseSpinLock(&a->Lock, irql);
        if (busy) NdisMSleep(1000);
    } while (busy);
    dropPump(a);
}

static const NDIS_OID supportedOids[] = {
    OID_GEN_STATISTICS, OID_GEN_CURRENT_PACKET_FILTER, OID_GEN_CURRENT_LOOKAHEAD,
    OID_802_3_MULTICAST_LIST
};

static NDIS_STATUS oidData(FIXTURE *a, PNDIS_OID_REQUEST req)
{
    NDIS_OID oid;
    PVOID data;
    const VOID *result = NULL;
    ULONG size = 0, length, value = 0;
    NDIS_STATUS status = NDIS_STATUS_NOT_SUPPORTED;
    KIRQL irql;

    if (req->RequestType == NdisRequestSetInformation) {
        oid = req->DATA.SET_INFORMATION.Oid;
        data = req->DATA.SET_INFORMATION.InformationBuffer;
        length = req->DATA.SET_INFORMATION.InformationBufferLength;
        req->DATA.SET_INFORMATION.BytesRead = req->DATA.SET_INFORMATION.BytesNeeded = 0;
        if (oid == OID_GEN_CURRENT_PACKET_FILTER || oid == OID_GEN_CURRENT_LOOKAHEAD) {
            size = sizeof(value);
            if (length < size) {
                req->DATA.SET_INFORMATION.BytesNeeded = size;
                return NDIS_STATUS_INVALID_LENGTH;
            }
            copy(&value, data, size);
            if (oid == OID_GEN_CURRENT_PACKET_FILTER && (value & ~FX_FILTERS))
                return NDIS_STATUS_NOT_SUPPORTED;
            if (oid == OID_GEN_CURRENT_LOOKAHEAD && value > 1500)
                return NDIS_STATUS_INVALID_DATA;
            KeAcquireSpinLock(&a->Lock, &irql);
            if (oid == OID_GEN_CURRENT_PACKET_FILTER) a->Filter = value;
            else a->Lookahead = value;
            KeReleaseSpinLock(&a->Lock, irql);
        } else if (oid == OID_802_3_MULTICAST_LIST) {
            if (length % 6) return NDIS_STATUS_INVALID_LENGTH;
            if (length > sizeof(a->Multicast)) return NDIS_STATUS_MULTICAST_FULL;
            size = length;
            KeAcquireSpinLock(&a->Lock, &irql);
            copy(a->Multicast, data, size);
            a->MulticastLength = size;
            KeReleaseSpinLock(&a->Lock, irql);
        } else return status;
        req->DATA.SET_INFORMATION.BytesRead = size;
        return NDIS_STATUS_SUCCESS;
    }
    if (req->RequestType != NdisRequestQueryInformation &&
        req->RequestType != NdisRequestQueryStatistics) return status;

    oid = req->DATA.QUERY_INFORMATION.Oid;
    data = req->DATA.QUERY_INFORMATION.InformationBuffer;
    length = req->DATA.QUERY_INFORMATION.InformationBufferLength;
    req->DATA.QUERY_INFORMATION.BytesWritten = req->DATA.QUERY_INFORMATION.BytesNeeded = 0;
    KeAcquireSpinLock(&a->Lock, &irql);
    switch (oid) {
    case OID_GEN_STATISTICS:
        result = &a->Stats;
        size = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
        break;
    case OID_GEN_CURRENT_PACKET_FILTER:
        result = &a->Filter;
        size = sizeof(a->Filter);
        break;
    case OID_GEN_CURRENT_LOOKAHEAD:
        result = &a->Lookahead;
        size = sizeof(a->Lookahead);
        break;
    case OID_802_3_MULTICAST_LIST:
        result = a->Multicast;
        size = a->MulticastLength;
        break;
    }
    if (result) {
        if (length < size) {
            req->DATA.QUERY_INFORMATION.BytesNeeded = size;
            status = NDIS_STATUS_BUFFER_TOO_SHORT;
        } else {
            copy(data, result, size);
            req->DATA.QUERY_INFORMATION.BytesWritten = size;
            status = NDIS_STATUS_SUCCESS;
        }
    }
    KeReleaseSpinLock(&a->Lock, irql);
    return status;
}

static NDIS_STATUS finishOid(FIXTURE *a, PNDIS_OID_REQUEST req, BOOLEAN cancelled)
{
    BOOLEAN set = req->RequestType == NdisRequestSetInformation;
    NDIS_OID oid = set ? req->DATA.SET_INFORMATION.Oid : req->DATA.QUERY_INFORMATION.Oid;
    NDIS_STATUS status = cancelled ? NDIS_STATUS_REQUEST_ABORTED : oidData(a, req);
    const char *kind = set ? "set" : "query";
    if (req->RequestType == NdisRequestMethod) {
        kind = "method";
        oid = req->DATA.METHOD_INFORMATION.Oid;
    }
    DbgPrint("WKN6TEST: oid %s 0x%08lx status 0x%08lx\n", kind, oid, (ULONG)status);
    return status;
}

static void indicateLink(FIXTURE *a)
{
    NDIS_LINK_STATE link;
    NDIS_STATUS_INDICATION status;
    zero(&link, sizeof(link));
    link.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    link.Header.Revision = NDIS_LINK_STATE_REVISION_1;
    link.Header.Size = NDIS_SIZEOF_LINK_STATE_REVISION_1;
    link.MediaConnectState = MediaConnectStateConnected;
    link.MediaDuplexState = MediaDuplexStateFull;
    link.XmitLinkSpeed = link.RcvLinkSpeed = FX_SPEED;
    zero(&status, sizeof(status));
    status.Header.Type = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    status.Header.Revision = NDIS_STATUS_INDICATION_REVISION_1;
    status.Header.Size = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    status.SourceHandle = a->Handle;
    status.StatusCode = NDIS_STATUS_LINK_STATE;
    status.StatusBuffer = &link;
    status.StatusBufferSize = link.Header.Size;
    DbgPrint("WKN6TEST: link connected\n");
    NdisMIndicateStatusEx(a->Handle, &status);
}

static NDIS_STATUS startRunning(FIXTURE *a)
{
    BOOLEAN running;
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    running = !a->Gone && !a->Halting && !a->Shutdown;
    a->Running = running;
    KeReleaseSpinLock(&a->Lock, irql);
    if (!running) return NDIS_STATUS_FAILURE;
    indicateLink(a);
    return NDIS_STATUS_SUCCESS;
}

static VOID workCallback(PVOID context, NDIS_HANDLE item)
{
    WORK *work = context;
    FIXTURE *a = work->Adapter;
    BOOLEAN cancelled;
    NDIS_STATUS status;
    KIRQL irql;

    NdisMSleep(100000);
    switch (work->Op) {
    case OP_PAUSE:
        drain(a);
        record(a);
        NdisMPauseComplete(a->Handle);
        break;
    case OP_RESTART:
        NdisMRestartComplete(a->Handle, startRunning(a));
        break;
    case OP_OID:
        KeAcquireSpinLock(&a->Lock, &irql);
        cancelled = work->Cancelled || a->Gone || a->Halting;
        a->OidWork = NULL;
        KeReleaseSpinLock(&a->Lock, irql);
        status = finishOid(a, work->Request, cancelled);
        NdisMOidRequestComplete(a->Handle, work->Request, status);
        break;
    case OP_RESET:
        KeAcquireSpinLock(&a->Lock, &irql);
        cancelled = a->Gone || a->Halting;
        KeReleaseSpinLock(&a->Lock, irql);
        status = cancelled ? NDIS_STATUS_REQUEST_ABORTED : NDIS_STATUS_SUCCESS;
        DbgPrint("WKN6TEST: reset complete status 0x%08lx\n", (ULONG)status);
        NdisMResetComplete(a->Handle, status, FALSE);
        DbgPrint("WKN6TEST: reset done addressing=0\n");
        break;
    }
    NdisFreeIoWorkItem(item);
    NdisFreeMemory(work, 0, 0);
    KeAcquireSpinLock(&a->Lock, &irql);
    --a->Workers;
    KeReleaseSpinLock(&a->Lock, irql);
}

static BOOLEAN queueWork(FIXTURE *a, enum operation op, PNDIS_OID_REQUEST req)
{
    WORK *work = NdisAllocateMemoryWithTagPriority(a->Handle, sizeof(*work), FX_TAG, NormalPoolPriority);
    NDIS_HANDLE item;
    KIRQL irql;

    if (!work) return FALSE;
    item = NdisAllocateIoWorkItem(a->Handle);
    if (!item) {
        NdisFreeMemory(work, 0, 0);
        return FALSE;
    }
    work->Adapter = a;
    work->Op = op;
    work->Request = req;
    work->Cancelled = FALSE;
    KeAcquireSpinLock(&a->Lock, &irql);
    ++a->Workers;
    if (op == OP_OID) a->OidWork = work;
    KeReleaseSpinLock(&a->Lock, irql);
    NdisQueueIoWorkItem(item, workCallback, work);
    return TRUE;
}

static NDIS_STATUS oidRequest(NDIS_HANDLE context, PNDIS_OID_REQUEST req)
{
    FIXTURE *a = context;
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    countLocked(a, OIDS);
    KeReleaseSpinLock(&a->Lock, irql);
    if (a->PendOid && queueWork(a, OP_OID, req)) {
        DbgPrint("WKN6TEST: oid pending\n");
        return NDIS_STATUS_PENDING;
    }
    return finishOid(a, req, FALSE);
}

static NDIS_STATUS directOid(NDIS_HANDLE context, PNDIS_OID_REQUEST req)
{
    (void)context;
    (void)req;
    return NDIS_STATUS_NOT_SUPPORTED;
}

static VOID cancelDirectOid(NDIS_HANDLE context, PVOID id)
{
    (void)context;
    (void)id;
}

static VOID cancelOid(NDIS_HANDLE context, PVOID id)
{
    FIXTURE *a = context;
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    if (a->OidWork && a->OidWork->Request->RequestId == id)
        a->OidWork->Cancelled = TRUE;
    KeReleaseSpinLock(&a->Lock, irql);
}

static NDIS_STATUS pauseAdapter(NDIS_HANDLE context, PNDIS_MINIPORT_PAUSE_PARAMETERS params)
{
    FIXTURE *a = context;
    KIRQL irql;
    (void)params;
    KeAcquireSpinLock(&a->Lock, &irql);
    countLocked(a, PAUSE);
    a->Running = FALSE;
    KeReleaseSpinLock(&a->Lock, irql);
    if (a->PendPause && queueWork(a, OP_PAUSE, NULL)) {
        DbgPrint("WKN6TEST: pause pending\n");
        return NDIS_STATUS_PENDING;
    }
    DbgPrint("WKN6TEST: pause sync\n");
    drain(a);
    record(a);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS restartAdapter(NDIS_HANDLE context, PNDIS_MINIPORT_RESTART_PARAMETERS params)
{
    FIXTURE *a = context;
    KIRQL irql;
    (void)params;
    KeAcquireSpinLock(&a->Lock, &irql);
    countLocked(a, RESTART);
    KeReleaseSpinLock(&a->Lock, irql);
    if (a->PendRestart && queueWork(a, OP_RESTART, NULL)) {
        DbgPrint("WKN6TEST: restart pending\n");
        return NDIS_STATUS_PENDING;
    }
    DbgPrint("WKN6TEST: restart sync\n");
    return startRunning(a);
}

static BOOLEAN checkHang(NDIS_HANDLE context)
{
    FIXTURE *a = context;
    BOOLEAN hang;
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    hang = a->HangAfterSends && !a->HangReported && a->Counts[SENDS] >= a->HangAfterSends;
    if (hang) a->HangReported = TRUE;
    KeReleaseSpinLock(&a->Lock, irql);
    return hang;
}

static NDIS_STATUS resetAdapter(NDIS_HANDLE context, PBOOLEAN addressing)
{
    FIXTURE *a = context;
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    countLocked(a, RESETS);
    KeReleaseSpinLock(&a->Lock, irql);
    *addressing = FALSE;
    /* The injected hang changes neither the USB state nor the filter. */
    DbgPrint("WKN6TEST: reset begin addressing=0\n");
    if (a->PendReset && queueWork(a, OP_RESET, NULL)) {
        DbgPrint("WKN6TEST: reset pending\n");
        return NDIS_STATUS_PENDING;
    }
    DbgPrint("WKN6TEST: reset sync\n");
    DbgPrint("WKN6TEST: reset done addressing=0\n");
    return NDIS_STATUS_SUCCESS;
}

static VOID pnpEvent(NDIS_HANDLE context, PNET_DEVICE_PNP_EVENT event)
{
    FIXTURE *a = context;
    KIRQL irql;
    KeAcquireSpinLock(&a->Lock, &irql);
    a->Counts[LAST_PNP] = event->DevicePnPEvent;
    if (event->DevicePnPEvent == NdisDevicePnPEventSurpriseRemoved) {
        a->Gone = TRUE;
        a->Running = FALSE;
    }
    KeReleaseSpinLock(&a->Lock, irql);
    say("pnp event", event->DevicePnPEvent);
}

static VOID shutdownAdapter(NDIS_HANDLE context, NDIS_SHUTDOWN_ACTION action)
{
    FIXTURE *a = context;
    (void)action;
    a->Shutdown = TRUE;
    DbgPrint("WKN6TEST: shutdown\n");
}

static void releaseAdapter(FIXTURE *a)
{
    ULONG i;
    struct _URB_SELECT_CONFIGURATION urb;
    if (a->Timer) {
        NdisCancelTimerObject(a->Timer);
        NdisFreeTimerObject(a->Timer);
    }
    if (a->Configuration && !a->Gone) {
        zero(&urb, sizeof(urb));
        UsbBuildSelectConfigurationRequest((PURB)&urb, sizeof(urb), NULL);
        callUsb(a, (PURB)&urb);
    }
    for (i = 0; i < FX_RX; ++i)
        if (a->Rx[i].Irp) NdisFreeMemory(a->Rx[i].Irp, IoSizeOfIrp(a->StackSize), 0);
    if (a->Tx.Irp) NdisFreeMemory(a->Tx.Irp, IoSizeOfIrp(a->StackSize), 0);
    if (a->Pool) NdisFreeNetBufferListPool(a->Pool);
    NdisFreeMemory(a, sizeof(*a), 0);
}

static VOID haltAdapter(NDIS_HANDLE context, NDIS_HALT_ACTION reason)
{
    FIXTURE *a = context;
    KIRQL irql;
    ULONG workers;

    say("halt reason", reason);
    KeAcquireSpinLock(&a->Lock, &irql);
    a->Halting = TRUE;
    a->Running = FALSE;
    if (reason == NdisHaltDeviceSurpriseRemoved) a->Gone = TRUE;
    countLocked(a, HALTS);
    a->Counts[LAST_HALT] = reason;
    KeReleaseSpinLock(&a->Lock, irql);
    NdisCancelTimerObject(a->Timer);
    drain(a);
    do {
        KeAcquireSpinLock(&a->Lock, &irql);
        workers = a->Workers;
        KeReleaseSpinLock(&a->Lock, irql);
        if (workers) NdisMSleep(1000);
    } while (workers);
    record(a);
    releaseAdapter(a);
    DbgPrint("WKN6TEST: halt done\n");
}

static NDIS_STATUS setAttributes(FIXTURE *a)
{
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES reg;
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES gen;
    NDIS_STATUS status;

    zero(&reg, sizeof(reg));
    reg.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;
    reg.Header.Revision = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    reg.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_1;
    reg.MiniportAdapterContext = a;
    reg.AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_NDIS_WDM |
        NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK;
    reg.CheckForHangTimeInSeconds = 2;
    reg.InterfaceType = NdisInterfaceInternal;
    status = NdisMSetMiniportAttributes(a->Handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&reg);
    if (status != NDIS_STATUS_SUCCESS) return status;

    zero(&gen, sizeof(gen));
    gen.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES;
    gen.Header.Revision = NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2;
    gen.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2;
    gen.MediaType = NdisMedium802_3;
    gen.PhysicalMediumType = NdisPhysicalMedium802_3;
    gen.MtuSize = 1500;
    gen.MaxXmitLinkSpeed = gen.MaxRcvLinkSpeed = FX_SPEED;
    gen.XmitLinkSpeed = gen.RcvLinkSpeed = FX_SPEED;
    gen.MediaConnectState = MediaConnectStateDisconnected;
    gen.MediaDuplexState = MediaDuplexStateFull;
    gen.LookaheadSize = a->Lookahead;
    gen.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND;
    gen.SupportedPacketFilters = FX_FILTERS;
    gen.MaxMulticastListSize = FX_MULTICAST;
    gen.MacAddressLength = sizeof(a->Mac);
    copy(gen.PermanentMacAddress, a->Mac, sizeof(a->Mac));
    copy(gen.CurrentMacAddress, a->Mac, sizeof(a->Mac));
    gen.AccessType = NET_IF_ACCESS_BROADCAST;
    gen.DirectionType = NET_IF_DIRECTION_SENDRECEIVE;
    gen.ConnectionType = NET_IF_CONNECTION_DEDICATED;
    gen.IfType = IF_TYPE_ETHERNET_CSMACD;
    gen.SupportedStatistics = FX_STATS;
    gen.SupportedOidList = (PNDIS_OID)supportedOids;
    gen.SupportedOidListLength = sizeof(supportedOids);
    return NdisMSetMiniportAttributes(a->Handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&gen);
}

static NDIS_STATUS initialize(NDIS_HANDLE handle, NDIS_HANDLE driverContext,
                              PNDIS_MINIPORT_INIT_PARAMETERS params)
{
    FIXTURE *a;
    PDEVICE_OBJECT pdo = NULL, lower = NULL;
    NET_BUFFER_LIST_POOL_PARAMETERS pool;
    NDIS_TIMER_CHARACTERISTICS timer;
    LARGE_INTEGER due;
    NDIS_STATUS status;
    ULONG i;
    (void)driverContext;
    (void)params;

    DbgPrint("WKN6TEST: init\n");
    /* The PDO identifies the USB device. Send URBs to the next lower
     * attachment so any USB filters between the miniport and PDO are used. */
    NdisMGetDeviceProperty(handle, &pdo, NULL, &lower, NULL, NULL);
    if (!pdo) return NDIS_STATUS_ADAPTER_NOT_FOUND;
    if (!lower) lower = pdo;
    a = NdisAllocateMemoryWithTagPriority(handle, sizeof(*a), FX_TAG, NormalPoolPriority);
    if (!a) return NDIS_STATUS_RESOURCES;
    zero(a, sizeof(*a));
    KeInitializeSpinLock(&a->Lock);
    a->Handle = handle;
    a->Usb = lower;
    a->StackSize = lower->StackSize;
    a->Lookahead = 1500;
    a->Stats.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    a->Stats.Header.Revision = NDIS_STATISTICS_INFO_REVISION_1;
    a->Stats.Header.Size = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
    a->Stats.SupportedStatistics = FX_STATS;

    readKnobs(a);
    DbgPrint("WKN6TEST: knobs pendpause=%lu pendrestart=%lu pendoid=%lu pendreset=%lu "
             "hang=%lu copyrx=%lu resrx=%lu\n", (ULONG)a->PendPause, (ULONG)a->PendRestart,
             (ULONG)a->PendOid, (ULONG)a->PendReset, a->HangAfterSends,
             (ULONG)a->CopyReceive, (ULONG)a->ResourcesReceive);
    if (!NT_SUCCESS(startUsb(a, a->Mac))) {
        status = NDIS_STATUS_ADAPTER_NOT_FOUND;
        goto fail;
    }
    status = NDIS_STATUS_RESOURCES;
    for (i = 0; i <= FX_RX; ++i) {
        USB_IO *io = i == FX_RX ? &a->Tx : &a->Rx[i];
        io->Adapter = a;
        if (NdisAllocateMemoryWithTag((PVOID *)&io->Irp, IoSizeOfIrp(a->StackSize), FX_TAG) !=
            NDIS_STATUS_SUCCESS) goto fail;
    }
    zero(&pool, sizeof(pool));
    pool.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    pool.Header.Revision = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    pool.Header.Size = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    pool.fAllocateNetBuffer = TRUE;
    pool.PoolTag = FX_TAG;
    a->Pool = NdisAllocateNetBufferListPool(handle, &pool);
    if (!a->Pool) goto fail;
    zero(&timer, sizeof(timer));
    timer.Header.Type = NDIS_OBJECT_TYPE_TIMER_CHARACTERISTICS;
    timer.Header.Revision = NDIS_TIMER_CHARACTERISTICS_REVISION_1;
    timer.Header.Size = NDIS_SIZEOF_TIMER_CHARACTERISTICS_REVISION_1;
    timer.AllocationTag = FX_TAG;
    timer.TimerFunction = tick;
    timer.FunctionContext = a;
    status = NdisAllocateTimerObject(handle, &timer, &a->Timer);
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    status = setAttributes(a);
    if (status != NDIS_STATUS_SUCCESS) goto fail;

    /* The timer can run while paused. Only restart enables its USB pump. */
    due.QuadPart = -50000;
    NdisSetTimerObject(a->Timer, due, 5, NULL);
    {
        KIRQL irql;
        KeAcquireSpinLock(&a->Lock, &irql);
        countLocked(a, INIT);
        KeReleaseSpinLock(&a->Lock, irql);
    }
    return NDIS_STATUS_SUCCESS;
fail:
    DbgPrint("WKN6TEST: init failed 0x%08lx\n", (ULONG)status);
    releaseAdapter(a);
    return status;
}

static NDIS_STATUS addDevice(NDIS_HANDLE handle, NDIS_HANDLE context)
{
    NDIS_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES attrs;
    (void)context;
    zero(&attrs, sizeof(attrs));
    attrs.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES;
    attrs.Header.Revision = NDIS_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES_REVISION_1;
    attrs.Header.Size = NDIS_SIZEOF_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES_REVISION_1;
    attrs.MiniportAddDeviceContext = handle;
    DbgPrint("WKN6TEST: add device\n");
    return NdisMSetMiniportAttributes(handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&attrs);
}

static VOID removeDevice(NDIS_HANDLE context)
{
    (void)context;
    DbgPrint("WKN6TEST: remove device\n");
}

static NDIS_STATUS startDevice(NDIS_HANDLE context, PIRP irp)
{
    (void)context;
    (void)irp;
    /* USB pipes are acquired when the lower stack has started. */
    DbgPrint("WKN6TEST: start device\n");
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS filterResources(NDIS_HANDLE context, PIRP irp)
{
    (void)context;
    (void)irp;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS setOptions(NDIS_HANDLE handle, NDIS_HANDLE context)
{
    NDIS_MINIPORT_PNP_CHARACTERISTICS pnp;
    (void)context;
    zero(&pnp, sizeof(pnp));
    pnp.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_PNP_CHARACTERISTICS;
    pnp.Header.Revision = NDIS_MINIPORT_PNP_CHARACTERISTICS_REVISION_1;
    pnp.Header.Size = NDIS_SIZEOF_MINIPORT_PNP_CHARACTERISTICS_REVISION_1;
    pnp.MiniportAddDeviceHandler = addDevice;
    pnp.MiniportRemoveDeviceHandler = removeDevice;
    pnp.MiniportStartDeviceHandler = startDevice;
    pnp.MiniportFilterResourceRequirementsHandler = filterResources;
    return NdisSetOptionalHandlers(handle, (PNDIS_DRIVER_OPTIONAL_HANDLERS)&pnp);
}

static VOID unload(PDRIVER_OBJECT driver)
{
    KIRQL irql;
    ULONG values[COUNTERS];
    (void)driver;
    DbgPrint("WKN6TEST: unload\n");
    KeAcquireSpinLock(&totalsLock, &irql);
    copy(values, totals, sizeof(values));
    KeReleaseSpinLock(&totalsLock, irql);
    summary(values);
    NdisMDeregisterMiniportDriver(driverHandle);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS chars;
    KeInitializeSpinLock(&totalsLock);
    DbgPrint("WKN6TEST: ndis version 0x%08lx\n", (ULONG)NdisGetVersion());
    zero(&chars, sizeof(chars));
    chars.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS;
    chars.Header.Revision = NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2;
    chars.Header.Size = NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2;
    chars.MajorNdisVersion = NDIS_MINIPORT_MAJOR_VERSION;
    chars.MinorNdisVersion = NDIS_MINIPORT_MINOR_VERSION;
    chars.MajorDriverVersion = 1;
    chars.Flags = NDIS_WDM_DRIVER;
    chars.SetOptionsHandler = setOptions;
    chars.InitializeHandlerEx = initialize;
    chars.HaltHandlerEx = haltAdapter;
    chars.UnloadHandler = unload;
    chars.PauseHandler = pauseAdapter;
    chars.RestartHandler = restartAdapter;
    chars.OidRequestHandler = oidRequest;
    chars.SendNetBufferListsHandler = sendLists;
    chars.ReturnNetBufferListsHandler = returnLists;
    chars.CancelSendHandler = cancelSend;
    chars.CheckForHangHandlerEx = checkHang;
    chars.ResetHandlerEx = resetAdapter;
    chars.DevicePnPEventNotifyHandler = pnpEvent;
    chars.ShutdownHandlerEx = shutdownAdapter;
    chars.CancelOidRequestHandler = cancelOid;
    chars.DirectOidRequestHandler = directOid;
    chars.CancelDirectOidRequestHandler = cancelDirectOid;
    return NdisMRegisterMiniportDriver(driver, path, NULL, &chars, &driverHandle);
}
