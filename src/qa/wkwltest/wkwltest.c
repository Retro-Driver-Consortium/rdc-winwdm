/* WKWLTEST.SYS - a test NDIS 5 miniport that plays an 802.11 adapter over
 * QEMU's usb-net, for the supplicant's emulator readings (design record
 * 0036, section 5, "Emulator readings", section 7, step 11;
 * docs/testing/wpa-test-miniport.md). A test build only, never part of a
 * release.
 *
 * QEMU models no Wi-Fi adapter. This miniport drives usb-net (0525:A4A2) in
 * its CDC Ethernet configuration, bulk IN 82h and bulk OUT 02h of the data
 * interface's alternate setting 1, and answers the 802.11 OIDs of record
 * 0036, section 3.5, from wkwlpure.c: it offers a few networks, associates by
 * indicating media connect, passes EAPOL frames to the wire and sends the
 * keys it is given to the build host's authenticator in frames of
 * wkwlwire.h, which compares them with its own.
 *
 * Its form, the shape rdc-usb-function-drivers' CDC-ECM test miniport gave the
 * host's tests (docs/testing/ndis-host.md, "rdcutnet-shape"), nothing of it
 * copied: an NDIS 5.0 miniport, serialized, its time-outs ignored, its
 * indications and its sends' resources given from its own timer, which the
 * USB completions set at 0 ms; NDIS_WDM, so that it reaches the bus through
 * the device below its adapter (NdisMGetDeviceProperty) with
 * IOCTL_INTERNAL_USB_SUBMIT_URB. The same image is meant to load under
 * WKNDIS.SYS on Windows 95 and NT 3.1 to 4.0 and under the system's own NDIS
 * 5 on Windows 98 Second Edition, ME and 2000; its imports are of NDIS.SYS
 * and NTOSKRNL.EXE alone (scripts/imports/wkwltest.sys.allow). Its IRPs are
 * its own memory, made ready by IoInitializeIrp before each use, so that none
 * is freed by IoFreeIrp after a reuse.
 *
 * It says what it did, a line at a time, on QEMU's debug console (port E9h,
 * the isa-debugcon the rigs give every guest), written directly so that it
 * needs no import: its start, each URB that fails and how, the configuration
 * it found and chose, and its initialization's result, so that a reading
 * that does not start says where.
 *
 * What usb-net needs (QEMU's hw/usb/dev-network.c, read for facts): a bulk
 * OUT transfer whose length is a multiple of 64 is taken as unfinished, so a
 * frame of such a length is sent one byte longer (the receiver reads the
 * lengths inside the frame); a bulk IN transfer of 2048 bytes takes any
 * frame whole. A read that fails is given again as it is, with no
 * IOCTL_INTERNAL_USB_RESET_PIPE: after three in a row the device is taken as
 * gone, enough for a test build.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define NDIS_MINIPORT_DRIVER 1
#define NDIS_WDM 1
#define NDIS50_MINIPORT 1
#include <ndis.h>
#include <usbdi.h>
#include <usbdlib.h>
#include <usbioctl.h>
#include "wkwlpure.h"
#include "../../kernel/wkcc.h"

#ifdef WKWLTEST_51
/* The Windows XP DDK's ndis.h extends the 2000 DDK's NDIS 5.0
 * characteristics with these seven slots. MSVC's -Gz supplies stdcall. */
typedef struct {
    NDIS_MINIPORT_CHARACTERISTICS V50;
    VOID (*CancelSendPacketsHandler)(NDIS_HANDLE, PVOID);
    VOID (*PnPEventNotifyHandler)(NDIS_HANDLE, int, PVOID, ULONG);
    VOID (*AdapterShutdownHandler)(NDIS_HANDLE);
    PVOID Reserved[4];
} WKWL_CHARS51;

typedef char WkwlChars50Size[sizeof(NDIS_MINIPORT_CHARACTERISTICS) == 0x60 ? 1 : -1];
typedef char WkwlChars51Size[sizeof(WKWL_CHARS51) == 0x7c ? 1 : -1];

__declspec(dllimport) UINT NdisGetVersion(VOID);
__declspec(dllimport) PVOID NdisGetRoutineAddress(PNDIS_STRING);
typedef VOID (*WKWL_SET_TIMER_EX)(PNDIS_TIMER, UINT, PVOID);
typedef UINT (*WKWL_PACKET_SIZE)(UINT);
typedef ULONG (*WKWL_DMA_ALIGNMENT)(NDIS_HANDLE);
typedef VOID (*WKWL_FIRST_BUFFER)(PNDIS_PACKET, PNDIS_BUFFER *, PVOID *, PUINT, PUINT, UINT);
typedef VOID (*WKWL_COPY_PACKET)(PNDIS_PACKET, UINT, UINT, PNDIS_PACKET, UINT, PUINT, UINT);
static WKWL_SET_TIMER_EX setTimerEx;
#define WKWL_SURPRISE_REMOVED 2     /* NdisDevicePnPEventSurpriseRemoved */
#define WKWL_POWER_PROFILE 5        /* NdisDevicePnPEventPowerProfileChanged */
#endif

#ifdef WKWLTEST_FE
__declspec(dllimport) UINT NdisGetVersion(VOID);
/* Exercise the loader's function export instead of the DDK macro. */
#undef NdisBufferLength
__declspec(dllimport) ULONG NdisBufferLength(PNDIS_BUFFER);
static NDIS_HANDLE feWrapper;
#endif

#define WKWL_TAG        'LWKW'
#define WKWL_RX         4
#define WKWL_TX         8
#define WKWL_IO_SIZE    2048
#define WKWL_PIPE_MAX   4096
#define WKWL_RX_ERRORS  3           /* failed reads in a row before the device is taken as gone */
#define WKWL_SYNC_MS    5000

#define IO_IDLE  0
#define IO_BUSY  1                  /* with the bus */
#define IO_READY 2                  /* completed, for the timer */

struct _WKWL_ADAPTER;

typedef struct {
    struct _WKWL_ADAPTER *Adapter;
    PIRP Irp;                       /* IoSizeOfIrp(the device's stack) bytes of this driver's */
    struct _URB_BULK_OR_INTERRUPT_TRANSFER Urb;
    LONG State;
    NTSTATUS Status;
    ULONG Length;
    UCHAR Buffer[WKWL_IO_SIZE];
} WKWL_IO;

typedef struct _WKWL_ADAPTER {
    NDIS_HANDLE Handle;
#ifdef WKWLTEST_51
    NDIS_HANDLE CopyPackets, CopyBuffers;
    PNDIS_PACKET CopyPacket;
    PNDIS_BUFFER CopyBuffer;
    unsigned CopyProbes;
    UCHAR CopyData[2048];
#endif
#ifdef WKWLTEST_FE
    NDIS_HANDLE FeControl;
#endif
    PDEVICE_OBJECT Pdo, Fdo, Next;
    CCHAR StackSize;
    NDIS_SPIN_LOCK Lock;
    NDIS_MINIPORT_TIMER Timer;
    NDIS_EVENT Idle;
    BOOLEAN LockMade, TimerMade;
    /* Under Lock: */
    BOOLEAN TimerSet, TimerRunning, Halting, Draining, Gone;
    LONG InFlight;                  /* IRPs with the bus */
    ULONG ReadyHead, ReadyCount;
    ULONG Ready[WKWL_RX];           /* the reads completed, in their order */
    /* The miniport's context (its handlers and its timer, one at a time): */
    BOOLEAN NeedResources;
    ULONG RxErrors;
    PUCHAR Frame;                   /* the frame being indicated, for MiniportTransferData */
    ULONG FrameLength;
    USBD_PIPE_HANDLE In, Out;
    WKWL_STATE Radio;
    UCHAR StatusBuffer[WKWL_STATUS_MAX];
    UCHAR Control[WKWL_FRAME_MAX];
    UCHAR Config[512];
    WKWL_IO Rx[WKWL_RX];
    WKWL_IO Tx[WKWL_TX];
} WKWL_ADAPTER;

static void zero(PVOID p, ULONG n) { PUCHAR d = (PUCHAR)p; while (n--) *d++ = 0; }
static void copy(PVOID dst, const VOID *src, ULONG n)
{
    PUCHAR d = (PUCHAR)dst;
    const UCHAR *s = (const UCHAR *)src;
    while (n--) *d++ = *s++;
}

/* A line on the debug console: "WKWLTEST: <what> <value in hexadecimal>". */
static void say(const char *what, ULONG_PTR value)
{
    static const char digits[] = "0123456789ABCDEF";
    static const char prefix[] = "WKWLTEST: ";
    const char *p = prefix;
    int bit;
    while (*p) WkCcOutByte(0xE9, (UCHAR)*p++);
    while (*what) WkCcOutByte(0xE9, (UCHAR)*what++);
    WkCcOutByte(0xE9, (UCHAR)' ');
    for (bit = (int)(sizeof(value) * 8) - 4; bit >= 0; bit -= 4) WkCcOutByte(0xE9, (UCHAR)digits[(value >> bit) & 15]);
    WkCcOutByte(0xE9, (UCHAR)10);
}

#ifdef WKWLTEST_51
#include "wkwlreg51.h"
/* The native cancellation probe needs protocol services outside WKNDIS. */
#ifndef WKWLTEST_NOPROBE
#define WKWLTEST_CANCEL_PROBE
#include "wkwlcancel.h"
#endif

static void traceFrame(const char *step, ULONG length, unsigned *remaining)
{
    if (*remaining) {
        --*remaining;
        say(step, length);
    }
}
#else
#define registrationAttributes 0
#ifdef WKWLTEST_FE
static void traceFrame(const char *step, ULONG length, unsigned *remaining)
{
    if (*remaining) {
        --*remaining;
        say(step, length);
    }
}
#endif
#endif

/* ----- USB ----- */

static NTSTATUS syncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    NdisSetEvent((PNDIS_EVENT)context);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static void prepareIrp(WKWL_ADAPTER *a, PIRP irp, PVOID urb)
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
static NTSTATUS callUsb(WKWL_ADAPTER *a, PURB urb)
{
    NDIS_EVENT done;
    PIRP irp = NULL;
    NTSTATUS st;
    if (NdisAllocateMemoryWithTag((PVOID *)&irp, IoSizeOfIrp(a->StackSize), WKWL_TAG) != NDIS_STATUS_SUCCESS)
        return STATUS_INSUFFICIENT_RESOURCES;
    NdisInitializeEvent(&done);
    prepareIrp(a, irp, urb);
    IoSetCompletionRoutine(irp, syncDone, &done, TRUE, TRUE, TRUE);
    IoCallDriver(a->Next, irp);
    if (!NdisWaitEvent(&done, WKWL_SYNC_MS)) {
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

static NTSTATUS getDescriptor(WKWL_ADAPTER *a, UCHAR type, UCHAR index, USHORT language, PVOID buf, ULONG length,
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

/* The CDC Ethernet configuration of the device's: its control interface
 * (class 02h, subclass 06h) and the alternate setting of its data interface
 * (class 0Ah) that has a bulk IN and a bulk OUT endpoint; the string index of
 * its MAC address (the Ethernet networking functional descriptor, 24h 0Fh). */
typedef struct {
    UCHAR Control, ControlEndpoints, Data, DataIdleEndpoints, DataSetting, MacString;
} WKWL_CDC;

static int findCdc(const UCHAR *c, ULONG length, WKWL_CDC *f)
{
    ULONG i = 0;
    int haveControl = 0, haveData = 0, inData = 0, bulkIn = 0, bulkOut = 0;
    UCHAR number = 0, setting = 0;
    zero(f, sizeof(*f));
    while (i + 2 <= length && c[i] >= 2 && i + c[i] <= length) {
        const UCHAR *d = c + i;
        if (d[1] == 4 && d[0] >= 9) {
            if (inData && bulkIn && bulkOut && !haveData) {
                haveData = 1;
                f->Data = number;
                f->DataSetting = setting;
            }
            inData = 0;
            number = d[2];
            setting = d[3];
            if (d[5] == 0x02 && d[6] == 0x06 && !haveControl) {
                haveControl = 1;
                f->Control = number;
                f->ControlEndpoints = d[4];
            } else if (d[5] == 0x0A && d[3] == 0) {
                /* The data interface's idle alternate setting (no bulk
                 * pipes), selected with the configuration first. */
                f->DataIdleEndpoints = d[4];
            } else if (d[5] == 0x0A && d[4] == 2) {
                inData = 1;
                bulkIn = bulkOut = 0;
            }
        } else if (d[1] == 5 && d[0] >= 7 && inData && (d[3] & 3) == 2) {
            if (d[2] & 0x80) bulkIn = 1;
            else bulkOut = 1;
        } else if (d[1] == 0x24 && d[0] >= 4 && d[2] == 0x0F) {
            f->MacString = d[3];
        }
        i += c[i];
    }
    if (inData && bulkIn && bulkOut && !haveData) {
        haveData = 1;
        f->Data = number;
        f->DataSetting = setting;
    }
    return haveControl && haveData;
}

static int hexDigit(USHORT ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

/* The device's MAC address string, twelve hexadecimal digits in UTF-16. */
static int readMac(WKWL_ADAPTER *a, UCHAR index, UCHAR mac[6])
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
static NTSTATUS selectCdc(WKWL_ADAPTER *a, PUSB_CONFIGURATION_DESCRIPTOR cd, const WKWL_CDC *f)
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
    if (NdisAllocateMemoryWithTag((PVOID *)&urb, size, WKWL_TAG) != NDIS_STATUS_SUCCESS)
        return STATUS_INSUFFICIENT_RESOURCES;
    zero(urb, size);
    UsbBuildSelectConfigurationRequest(urb, (USHORT)size, cd);
    in = &urb->UrbSelectConfiguration.Interface;
    in->Length = (USHORT)controlSize;
    in->InterfaceNumber = f->Control;
    in->AlternateSetting = 0;
    in->NumberOfPipes = f->ControlEndpoints;
    for (i = 0; i < in->NumberOfPipes; ++i) in->Pipes[i].MaximumTransferSize = WKWL_PIPE_MAX;
    in = (PUSBD_INTERFACE_INFORMATION)((PUCHAR)in + controlSize);
    in->Length = (USHORT)idleSize;
    in->InterfaceNumber = f->Data;
    in->AlternateSetting = 0;
    in->NumberOfPipes = f->DataIdleEndpoints;
    for (i = 0; i < in->NumberOfPipes; ++i) in->Pipes[i].MaximumTransferSize = WKWL_PIPE_MAX;
    st = callUsb(a, urb);
    config = urb->UrbSelectConfiguration.ConfigurationHandle;
    NdisFreeMemory(urb, size, 0);
    say("select configuration", (ULONG)st);
    if (!NT_SUCCESS(st) || f->DataSetting == 0) {
        return NT_SUCCESS(st) ? STATUS_DEVICE_CONFIGURATION_ERROR : st;
    }
    size = sizeof(struct _URB_SELECT_INTERFACE) - sizeof(USBD_INTERFACE_INFORMATION) + GET_USBD_INTERFACE_SIZE(2);
    urb = NULL;
    if (NdisAllocateMemoryWithTag((PVOID *)&urb, size, WKWL_TAG) != NDIS_STATUS_SUCCESS)
        return STATUS_INSUFFICIENT_RESOURCES;
    zero(urb, size);
    UsbBuildSelectInterfaceRequest(urb, (USHORT)size, config, f->Data, f->DataSetting);
    in = &urb->UrbSelectInterface.Interface;
    /* The macro leaves the interface's length at zero, which Windows 2000's
     * USBD refuses with STATUS_BUFFER_TOO_SMALL (the 2000 DDK's usbdlib.h;
     * read on the rig, docs/testing/wpa-test-miniport.md). */
    in->Length = (USHORT)GET_USBD_INTERFACE_SIZE(2);
    in->NumberOfPipes = 2;
    for (i = 0; i < 2; ++i) in->Pipes[i].MaximumTransferSize = WKWL_PIPE_MAX;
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
static NTSTATUS startUsb(WKWL_ADAPTER *a, UCHAR mac[6])
{
    USB_DEVICE_DESCRIPTOR dd;
    WKWL_CDC f;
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
        if (!NT_SUCCESS(st) || got < total || !findCdc(a->Config, total, &f)) continue;
        say("  CDC Ethernet, control and data interfaces", ((ULONG)f.Control << 8) | f.Data);
        if (!readMac(a, f.MacString, mac)) {
            /* A locally administered address: 02, then "WKWL", then 00. */
            static const UCHAR fallback[6] = { 0x02, 0x57, 0x4B, 0x57, 0x4C, 0x00 };
            copy(mac, fallback, 6);
        }
        return selectCdc(a, (PUSB_CONFIGURATION_DESCRIPTOR)a->Config, &f);
    }
    return STATUS_DEVICE_CONFIGURATION_ERROR;
}

/* ----- The timer, the completions ----- */

/* At any IRQL up to DISPATCH_LEVEL: the timer set, once, unless the
 * miniport halts. */
static void kick(WKWL_ADAPTER *a)
{
    BOOLEAN set = FALSE;
    NdisAcquireSpinLock(&a->Lock);
    if (!a->Halting && !a->TimerSet) {
        a->TimerSet = TRUE;
        set = TRUE;
    }
    NdisReleaseSpinLock(&a->Lock);
    if (set) NdisMSetTimer(&a->Timer, 0);
}

/* Under Lock: an IRP is back from the bus. Answers whether the caller is to
 * set the timer, which it does after the lock and touches nothing else: once
 * the lock is let go, the halt may free the adapter, but not while the timer
 * is marked set (halt). */
static BOOLEAN backLocked(WKWL_ADAPTER *a)
{
    BOOLEAN set = FALSE;
    if (!a->Halting && !a->TimerSet) {
        a->TimerSet = TRUE;
        set = TRUE;
    }
    if (--a->InFlight == 0 && a->Draining) NdisSetEvent(&a->Idle);
    return set;
}

static NTSTATUS rxDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WKWL_IO *io = (WKWL_IO *)context;
    WKWL_ADAPTER *a = io->Adapter;
    BOOLEAN set;
    (void)device;
    io->Status = irp->IoStatus.Status;
    if (NT_SUCCESS(io->Status) && !USBD_SUCCESS(io->Urb.Hdr.Status)) io->Status = STATUS_UNSUCCESSFUL;
    io->Length = NT_SUCCESS(io->Status) ? io->Urb.TransferBufferLength : 0;
    NdisAcquireSpinLock(&a->Lock);
    io->State = IO_READY;
    a->Ready[(a->ReadyHead + a->ReadyCount++) % WKWL_RX] = (ULONG)(io - a->Rx);
    set = backLocked(a);
    NdisReleaseSpinLock(&a->Lock);
    if (set) NdisMSetTimer(&a->Timer, 0);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS txDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WKWL_IO *io = (WKWL_IO *)context;
    WKWL_ADAPTER *a = io->Adapter;
    BOOLEAN set;
    (void)device;
    (void)irp;
    NdisAcquireSpinLock(&a->Lock);
    io->State = IO_IDLE;
    /* A send held for want of a buffer, or a frame of the radio's, may go. */
    set = backLocked(a);
    NdisReleaseSpinLock(&a->Lock);
    if (set) NdisMSetTimer(&a->Timer, 0);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static void start(WKWL_ADAPTER *a, WKWL_IO *io, USBD_PIPE_HANDLE pipe, ULONG flags, ULONG length,
                  PIO_COMPLETION_ROUTINE routine)
{
    zero(&io->Urb, sizeof(io->Urb));
    UsbBuildInterruptOrBulkTransferRequest((PURB)&io->Urb, (USHORT)sizeof(io->Urb), pipe, io->Buffer, NULL, length, flags,
                                           NULL);
    prepareIrp(a, io->Irp, &io->Urb);
    IoSetCompletionRoutine(io->Irp, routine, io, TRUE, TRUE, TRUE);
    IoCallDriver(a->Next, io->Irp);
}

static void submitRx(WKWL_ADAPTER *a, WKWL_IO *io)
{
    NdisAcquireSpinLock(&a->Lock);
    if (a->Halting || a->Gone) {
        io->State = IO_IDLE;
        NdisReleaseSpinLock(&a->Lock);
        return;
    }
    io->State = IO_BUSY;
    ++a->InFlight;
    NdisReleaseSpinLock(&a->Lock);
    start(a, io, a->In, USBD_TRANSFER_DIRECTION_IN | USBD_SHORT_TRANSFER_OK, WKWL_IO_SIZE, rxDone);
}

/* A free transmit buffer, taken; NULL when none is free or the miniport halts. */
static WKWL_IO *takeTx(WKWL_ADAPTER *a)
{
    WKWL_IO *io = NULL;
    ULONG i;
    NdisAcquireSpinLock(&a->Lock);
    if (!a->Halting && !a->Gone) {
        for (i = 0; i < WKWL_TX && !io; ++i) {
            if (a->Tx[i].State == IO_IDLE) {
                io = &a->Tx[i];
                io->State = IO_BUSY;
            }
        }
    }
    NdisReleaseSpinLock(&a->Lock);
    return io;
}

static void dropTx(WKWL_ADAPTER *a, WKWL_IO *io)
{
    NdisAcquireSpinLock(&a->Lock);
    io->State = IO_IDLE;
    NdisReleaseSpinLock(&a->Lock);
}

/* A frame in io->Buffer sent: padded to the Ethernet minimum, and one byte
 * longer where usb-net would wait for more (the file's head). */
static void submitTx(WKWL_ADAPTER *a, WKWL_IO *io, ULONG length)
{
    while (length < 60) io->Buffer[length++] = 0;
    if (length % 64 == 0) io->Buffer[length++] = 0;
    NdisAcquireSpinLock(&a->Lock);
    ++a->InFlight;
    NdisReleaseSpinLock(&a->Lock);
    start(a, io, a->Out, USBD_TRANSFER_DIRECTION_OUT, length, txDone);
}

static BOOLEAN anyTxFree(WKWL_ADAPTER *a)
{
    BOOLEAN free = FALSE;
    ULONG i;
    NdisAcquireSpinLock(&a->Lock);
    for (i = 0; i < WKWL_TX; ++i) if (a->Tx[i].State == IO_IDLE) free = TRUE;
    NdisReleaseSpinLock(&a->Lock);
    return free;
}

/* The miniport's timer, in its context (NDIS serializes it with the
 * handlers): the frames read, the radio's events, its frames for the wire,
 * and the sends held for want of a buffer. */
static VOID timer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;
    BOOLEAN indicated = FALSE, status = FALSE;
    WKWL_IO *io;
    ULONG ev, n;
#ifdef WKWLTEST_51
    static unsigned receiveTraces = 24, completeTraces = 12, dropTraces = 12;
#endif
    (void)s1;
    (void)s2;
    (void)s3;
    NdisAcquireSpinLock(&a->Lock);
    a->TimerSet = FALSE;
    if (a->Halting) {
        NdisReleaseSpinLock(&a->Lock);
        return;
    }
    a->TimerRunning = TRUE;
    NdisReleaseSpinLock(&a->Lock);
    for (;;) {
        io = NULL;
        NdisAcquireSpinLock(&a->Lock);
        if (a->ReadyCount) {
            io = &a->Rx[a->Ready[a->ReadyHead]];
            a->ReadyHead = (a->ReadyHead + 1) % WKWL_RX;
            --a->ReadyCount;
        }
        NdisReleaseSpinLock(&a->Lock);
        if (!io) break;
        if (NT_SUCCESS(io->Status) && io->Length > 1514) {
            /* Longer than a frame: dropped, not taken as the device failing. */
            ++a->Radio.RcvError;
        } else if (NT_SUCCESS(io->Status)) {
            a->RxErrors = 0;
            if (WkwlFrameIn(&a->Radio, io->Buffer, io->Length) == WKWL_IN_INDICATE) {
#ifdef WKWLTEST_51
                traceFrame("receive indicate", io->Length, &receiveTraces);
#endif
                a->Frame = io->Buffer;
                a->FrameLength = io->Length;
                NdisMEthIndicateReceive(a->Handle, a, (PCHAR)io->Buffer, 14, io->Buffer + 14, io->Length - 14, io->Length - 14);
                a->Frame = NULL;
                indicated = TRUE;
            }
#ifdef WKWLTEST_51
            else traceFrame("receive filtered", io->Length, &dropTraces);
#endif
        } else {
            ++a->Radio.RcvError;
            if (++a->RxErrors >= WKWL_RX_ERRORS) {
                /* The device is gone or broken: nothing more is read. */
                NdisAcquireSpinLock(&a->Lock);
                a->Gone = TRUE;
                NdisReleaseSpinLock(&a->Lock);
            }
        }
        submitRx(a, io);
    }
    if (indicated) {
        NdisMEthIndicateReceiveComplete(a->Handle);
#ifdef WKWLTEST_51
        traceFrame("receive complete", 0, &completeTraces);
#endif
    }
    ev = WkwlTakeEvents(&a->Radio);
    if (ev & WKWL_EV_DISCONNECT) {
        NdisMIndicateStatus(a->Handle, NDIS_STATUS_MEDIA_DISCONNECT, NULL, 0);
        status = TRUE;
    }
    if (ev & WKWL_EV_CONNECT) {
        NdisMIndicateStatus(a->Handle, NDIS_STATUS_MEDIA_CONNECT, NULL, 0);
        status = TRUE;
    }
    if (status) NdisMIndicateStatusComplete(a->Handle);
    for (n = WKWL_EV_MIC_PAIRWISE; n <= WKWL_EV_MIC_GROUP; n <<= 1) {
        ULONG size;
        if (!(ev & n)) continue;
        size = WkwlMicStatus(&a->Radio, n, a->StatusBuffer, sizeof(a->StatusBuffer));
        if (!size) continue;
        /* One buffer for both: each indication completed before it is reused. */
        NdisMIndicateStatus(a->Handle, NDIS_STATUS_MEDIA_SPECIFIC_INDICATION, a->StatusBuffer, size);
        NdisMIndicateStatusComplete(a->Handle);
    }
    while (a->Radio.CtrlCount && (io = takeTx(a)) != NULL) {
        n = WkwlTakeControl(&a->Radio, io->Buffer, WKWL_IO_SIZE - 2);
        if (!n) {
            dropTx(a, io);
            break;
        }
        submitTx(a, io, n);
    }
    if (a->NeedResources && anyTxFree(a)) {
        a->NeedResources = FALSE;
        NdisMSendResourcesAvailable(a->Handle);
    }
    NdisAcquireSpinLock(&a->Lock);
    a->TimerRunning = FALSE;
    NdisReleaseSpinLock(&a->Lock);
}

/* ----- The miniport's handlers ----- */

/* The adapter's IRPs, its lock and its record freed; with keep, the record
 * and its lock are left allocated, for a timer given up at the halt that may
 * still fire and read them (a test build's leak, not a fault). */
static void release(WKWL_ADAPTER *a, BOOLEAN keep)
{
    ULONG i;
    for (i = 0; i < WKWL_RX; ++i) if (a->Rx[i].Irp) NdisFreeMemory(a->Rx[i].Irp, IoSizeOfIrp(a->StackSize), 0);
    for (i = 0; i < WKWL_TX; ++i) if (a->Tx[i].Irp) NdisFreeMemory(a->Tx[i].Irp, IoSizeOfIrp(a->StackSize), 0);
#ifdef WKWLTEST_51
    if (a->CopyPacket) NdisFreePacket(a->CopyPacket);
    if (a->CopyBuffer) NdisFreeBuffer(a->CopyBuffer);
    if (a->CopyPackets) NdisFreePacketPool(a->CopyPackets);
    if (a->CopyBuffers) NdisFreeBufferPool(a->CopyBuffers);
#endif
    if (keep) return;
    if (a->LockMade) NdisFreeSpinLock(&a->Lock);
    NdisFreeMemory(a, sizeof(*a), 0);
}

#ifdef WKWLTEST_51
static NDIS_STATUS allocateCopyPacket(WKWL_ADAPTER *a)
{
    NDIS_STATUS status;
    NDIS_HANDLE pool;
    PNDIS_PACKET packet;
    PNDIS_BUFFER buffer;

    NdisAllocatePacketPoolEx(&status, &pool, 1, 0, 0);
    if (status != NDIS_STATUS_SUCCESS) return status;
    a->CopyPackets = pool;
    NdisAllocatePacket(&status, &packet, a->CopyPackets);
    if (status != NDIS_STATUS_SUCCESS) return status;
    a->CopyPacket = packet;
    NdisAllocateBufferPool(&status, &pool, 1);
    if (status != NDIS_STATUS_SUCCESS) return status;
    a->CopyBuffers = pool;
    NdisAllocateBuffer(&status, &buffer, a->CopyBuffers, a->CopyData, sizeof(a->CopyData));
    if (status != NDIS_STATUS_SUCCESS) return status;
    a->CopyBuffer = buffer;
    NdisChainBufferAtFront(a->CopyPacket, a->CopyBuffer);
    return NDIS_STATUS_SUCCESS;
}

static ULONG autoJoin(NDIS_HANDLE wrapperContext)
{
    (void)wrapperContext;
    return 5;                  /* the configured open network, without a supplicant or a registry setting */
}

static VOID shutdown(NDIS_HANDLE context)
{
    (void)context;
    say("AdapterShutdownHandler", 0);
}

static VOID pnpEvent(NDIS_HANDLE context, int event, PVOID information, ULONG length)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;

    if (event == WKWL_SURPRISE_REMOVED) {
        NdisAcquireSpinLock(&a->Lock);
        a->Gone = TRUE;
        NdisReleaseSpinLock(&a->Lock);
        say("surprise removal", 0);
#ifdef WKWLTEST_CANCEL_PROBE
        finishProbePackets(a->Handle, NULL, NDIS_STATUS_REQUEST_ABORTED, TRUE);
#endif
    } else if (event == WKWL_POWER_PROFILE && information && length == sizeof(ULONG)) {
        say("power profile", *(ULONG *)information);
    }
}
#else
static ULONG autoJoin(NDIS_HANDLE wrapperContext)
{
    static NDIS_STRING name = NDIS_STRING_CONST("AutoJoin");
    NDIS_STATUS st;
    NDIS_HANDLE config;
    PNDIS_CONFIGURATION_PARAMETER p;
    ULONG v = 0;
    NdisOpenConfiguration(&st, &config, wrapperContext);
    if (st != NDIS_STATUS_SUCCESS) return 0;
    NdisReadConfiguration(&st, &p, config, &name, NdisParameterInteger);
    if (st == NDIS_STATUS_SUCCESS && p->ParameterType == NdisParameterInteger) v = p->ParameterData.IntegerData;
    NdisCloseConfiguration(config);
    return v;
}
#endif

#ifdef WKWLTEST_FE
static NTSTATUS NTAPI feControl(PDEVICE_OBJECT device, PIRP irp)
{
    UCHAR major = IoGetCurrentIrpStackLocation(irp)->MajorFunction;
    (void)device;
    say("FE control major", major);
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NDIS_STATUS registerFeControl(WKWL_ADAPTER *adapter)
{
    NDIS_STRING name = NDIS_STRING_CONST("\\Device\\WKN50TEST");
    NDIS_STRING link = NDIS_STRING_CONST("\\DosDevices\\WKN50TEST");
    PDRIVER_DISPATCH table[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDEVICE_OBJECT device;
    zero(table, sizeof(table));
    table[IRP_MJ_CREATE] = feControl;
    table[IRP_MJ_CLOSE] = feControl;
    table[IRP_MJ_CLEANUP] = feControl;
    table[IRP_MJ_READ] = feControl;
    return NdisMRegisterDevice(feWrapper, &name, &link, table, &device, &adapter->FeControl);
}
#endif

static int readSsids(NDIS_HANDLE wrapperContext, char ssids[WKWL_NETS][33])
{
    WCHAR key[] = L"WKWL_SSID_0";
    NDIS_STRING name;
    NDIS_STATUS status;
    NDIS_HANDLE config;
    PNDIS_CONFIGURATION_PARAMETER param;
    ULONG i, j, count;
    int valid = 0;
    name.Length = sizeof(key) - sizeof(key[0]);
    name.MaximumLength = sizeof(key);
    name.Buffer = key;
    NdisOpenConfiguration(&status, &config, wrapperContext);
    if (status != NDIS_STATUS_SUCCESS) return 0;
    for (i = 0; i < WKWL_NETS; ++i) {
        key[(sizeof(key) / sizeof(key[0])) - 2] = (WCHAR)(L'0' + i);
        NdisReadConfiguration(&status, &param, config, &name, NdisParameterString);
        if (status != NDIS_STATUS_SUCCESS || param->ParameterType != NdisParameterString) goto done;
        count = param->ParameterData.StringData.Length / sizeof(WCHAR);
        if (!count || count > 32) goto done;
        for (j = 0; j < count; ++j) {
            WCHAR c = param->ParameterData.StringData.Buffer[j];
            if (!((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                  (c >= L'0' && c <= L'9') || c == L'-' || c == L'_')) goto done;
            ssids[i][j] = (char)c;
        }
        ssids[i][count] = 0;
    }
    valid = 1;
done:
    NdisCloseConfiguration(config);
    return valid;
}

static NDIS_STATUS initialize(PNDIS_STATUS openError, PUINT selected, PNDIS_MEDIUM media, UINT mediaCount,
                              NDIS_HANDLE handle, NDIS_HANDLE wrapperContext)
{
    WKWL_ADAPTER *a = NULL;
    UCHAR mac[6];
    char ssids[WKWL_NETS][33];
    ULONG join, i;
    NTSTATUS st;
    *openError = NDIS_STATUS_SUCCESS;
    say("initialize, media offered", mediaCount);
    for (i = 0; i < mediaCount && media[i] != NdisMedium802_3; ++i) {
    }
    if (i == mediaCount) return NDIS_STATUS_UNSUPPORTED_MEDIA;
    *selected = i;
    zero(ssids, sizeof(ssids));
    if (!readSsids(wrapperContext, ssids)) return NDIS_STATUS_FAILURE;
    if (NdisAllocateMemoryWithTag((PVOID *)&a, sizeof(*a), WKWL_TAG) != NDIS_STATUS_SUCCESS) return NDIS_STATUS_RESOURCES;
    zero(a, sizeof(*a));
    a->Handle = handle;
    NdisMSetAttributesEx(handle, a, 0, NDIS_ATTRIBUTE_IGNORE_PACKET_TIMEOUT |
                         NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT | registrationAttributes, NdisInterfaceInternal);
    NdisMGetDeviceProperty(handle, &a->Pdo, &a->Fdo, &a->Next, NULL, NULL);
#ifdef WKWLTEST_51
    {
        NDIS_STRING name = NDIS_STRING_CONST("NdisMGetDmaAlignment");
        WKWL_DMA_ALIGNMENT dma = (WKWL_DMA_ALIGNMENT)NdisGetRoutineAddress(&name);
        if (dma) say("DMA alignment", dma(handle));
    }
#endif
    say("initialize, the device below", (ULONG_PTR)a->Next);
    if (!a->Next) {
        release(a, FALSE);
        return NDIS_STATUS_FAILURE;
    }
    a->StackSize = a->Next->StackSize;
    join = autoJoin(wrapperContext);
    st = startUsb(a, mac);
    say("usb started", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        release(a, FALSE);
        return NDIS_STATUS_ADAPTER_NOT_FOUND;
    }
    for (i = 0; i < WKWL_RX + WKWL_TX; ++i) {
        WKWL_IO *io = i < WKWL_RX ? &a->Rx[i] : &a->Tx[i - WKWL_RX];
        io->Adapter = a;
        if (NdisAllocateMemoryWithTag((PVOID *)&io->Irp, IoSizeOfIrp(a->StackSize), WKWL_TAG) != NDIS_STATUS_SUCCESS) {
            io->Irp = NULL;
            release(a, FALSE);
            return NDIS_STATUS_RESOURCES;
        }
    }
    NdisAllocateSpinLock(&a->Lock);
    a->LockMade = TRUE;
    NdisInitializeEvent(&a->Idle);
    NdisMInitializeTimer(&a->Timer, handle, timer, a);
    a->TimerMade = TRUE;
    WkwlInit(&a->Radio, mac, ssids);
    /* A test knob (the INF's AutoJoin, 0 by default): network AutoJoin - 1
     * of wkwlpure.c's table joined at once, for a reading with no supplicant. */
    if (join) WkwlAutoJoin(&a->Radio, join - 1);
#ifdef WKWLTEST_FE
    st = registerFeControl(a);
    say("FE control registration", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        release(a, FALSE);
        return NDIS_STATUS_FAILURE;
    }
#endif
#ifdef WKWLTEST_51
    st = allocateCopyPacket(a);
    if (st != NDIS_STATUS_SUCCESS) {
        say("copy packet allocation", (ULONG)st);
        release(a, FALSE);
        return st;
    }
    registerFallbackShutdown(handle, a, shutdown);
#endif
    for (i = 0; i < WKWL_RX; ++i) submitRx(a, &a->Rx[i]);
    /* The first run of the timer (the HELLO frame, an AutoJoin's connection)
     * comes after MiniportInitialize has returned, not during it. */
    NdisAcquireSpinLock(&a->Lock);
    a->TimerSet = TRUE;
    NdisReleaseSpinLock(&a->Lock);
#ifdef WKWLTEST_51
    if (setTimerEx) {
        setTimerEx((PNDIS_TIMER)&a->Timer, 500, a);
        say("armed TimerEx", 500);
    } else
#endif
        NdisMSetTimer(&a->Timer, 500);
#ifdef WKWLTEST_CANCEL_PROBE
    probeAdapter(a->Handle);
#endif
    say("initialized, AutoJoin", join);
    return NDIS_STATUS_SUCCESS;
}

/* The station leaves its network as the miniport halts: the radio's last
 * frame, sent through any idle transmit buffer once nothing else submits. */
static void sayGoodbye(WKWL_ADAPTER *a)
{
    WKWL_IO *io = NULL;
    ULONG i, n;
    WkwlHalt(&a->Radio);
    NdisAcquireSpinLock(&a->Lock);
    for (i = 0; i < WKWL_TX && !io && !a->Gone; ++i) {
        if (a->Tx[i].State == IO_IDLE) {
            io = &a->Tx[i];
            io->State = IO_BUSY;
        }
    }
    NdisReleaseSpinLock(&a->Lock);
    if (!io) return;
    while ((n = WkwlTakeControl(&a->Radio, io->Buffer, WKWL_IO_SIZE - 2)) != 0 && a->Radio.CtrlCount) {
        /* Only the last frame queued, the leaving, matters now. */
    }
    if (n) submitTx(a, io, n);
    else dropTx(a, io);
}

static VOID halt(NDIS_HANDLE context)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;
    BOOLEAN wait, cancelled, set, running, abandoned = FALSE;
    ULONG i, ms, busy, missed = 0;
#if defined(WKWLTEST_51) || defined(WKWLTEST_FE)
    say("Halt entered", 0);
#endif
#ifdef WKWLTEST_51
    deregisterFallbackShutdown(a->Handle);
#endif

    NdisAcquireSpinLock(&a->Lock);
    a->Halting = TRUE;
    NdisReleaseSpinLock(&a->Lock);
#ifdef WKWLTEST_CANCEL_PROBE
    finishProbePackets(a->Handle, NULL, NDIS_STATUS_REQUEST_ABORTED, TRUE);
    if (probe.Control) {
        NdisAcquireSpinLock(&probe.Lock);
        if (probe.Adapter == a->Handle) probe.Adapter = NULL;
        NdisReleaseSpinLock(&probe.Lock);
    }
#endif
    /* First the timer, which alone submits reads after the start. Once
     * Halting is set nothing marks it set again, and a firing finds Halting
     * and returns; a completion that marked it before may not have armed it
     * yet, so the cancel is tried again until it is neither set nor running.
     * A firing whose function a host never calls (set, not running, every
     * cancel refused) is given up after two seconds; a running one is waited
     * for without a limit. A timer given up may still fire later: it reads
     * the adapter's lock and Halting, so the adapter's record and its lock
     * are then left allocated (released below without them). */
    for (;;) {
        NdisAcquireSpinLock(&a->Lock);
        set = a->TimerSet;
        running = a->TimerRunning;
        NdisReleaseSpinLock(&a->Lock);
        if (!set && !running) break;
        if (set) {
            NdisMCancelTimer(&a->Timer, &cancelled);
            if (cancelled) {
                NdisAcquireSpinLock(&a->Lock);
                a->TimerSet = FALSE;
                NdisReleaseSpinLock(&a->Lock);
                continue;
            }
            if (!running && ++missed >= 200) {
                NdisAcquireSpinLock(&a->Lock);
                a->TimerSet = FALSE;
                NdisReleaseSpinLock(&a->Lock);
                abandoned = TRUE;
                break;
            }
        }
        NdisMSleep(10000);
    }
    sayGoodbye(a);
    /* Then every IRP with the bus is cancelled (none is being submitted
     * now, so no cancel is lost to an IoInitializeIrp), and all are waited
     * for before their memory is freed. */
    for (i = 0; i < WKWL_RX; ++i) if (a->Rx[i].State == IO_BUSY) IoCancelIrp(a->Rx[i].Irp);
    /* The sends, the leaving among them, are given a second to end by
     * themselves; a device that holds one longer has it cancelled. */
    for (ms = 0; ms < 1000; ms += 10) {
        for (i = 0, busy = 0; i < WKWL_TX; ++i) if (a->Tx[i].State == IO_BUSY) busy = 1;
        if (!busy) break;
        NdisMSleep(10000);
    }
    for (i = 0; i < WKWL_TX; ++i) if (a->Tx[i].State == IO_BUSY) IoCancelIrp(a->Tx[i].Irp);
    NdisAcquireSpinLock(&a->Lock);
    a->Draining = TRUE;
    wait = a->InFlight != 0;
    NdisReleaseSpinLock(&a->Lock);
    if (wait) NdisWaitEvent(&a->Idle, 0);
    /* The last completion set the event under the lock: it has let it go. */
    NdisAcquireSpinLock(&a->Lock);
    NdisReleaseSpinLock(&a->Lock);
#ifdef WKWLTEST_FE
    say("FE control deregistration", NdisMDeregisterDevice(a->FeControl));
#endif
    release(a, abandoned);
}

static NDIS_STATUS query(NDIS_HANDLE context, NDIS_OID oid, PVOID buf, ULONG length, PULONG written, PULONG needed)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;
    WKWL_U32 done, need;
    NDIS_STATUS st = (NDIS_STATUS)WkwlQuery(&a->Radio, oid, (WKWL_U8 *)buf, length, &done, &need);
#ifdef WKWLTEST_FE
    { static unsigned queryTraces = 40; if (queryTraces) { --queryTraces; say("query oid", (ULONG)oid); say("  status", (ULONG)st); } }
#endif
#ifdef WKWLTEST_51
    if (oid == OID_GEN_DRIVER_VERSION && st == NDIS_STATUS_SUCCESS)
        ((PUCHAR)buf)[0] = 1;   /* The low byte of the major/minor USHORT. */
#endif
    *written = done;
    *needed = need;
    return st;
}

static NDIS_STATUS set(NDIS_HANDLE context, NDIS_OID oid, PVOID buf, ULONG length, PULONG read, PULONG needed)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;
    WKWL_U32 done, need;
    NDIS_STATUS st = (NDIS_STATUS)WkwlSet(&a->Radio, oid, (const WKWL_U8 *)buf, length, &done, &need);
#ifdef WKWLTEST_FE
    { static unsigned setTraces = 40; if (setTraces) { --setTraces; say("set oid", (ULONG)oid); say("  status", (ULONG)st); } }
#endif
    *read = done;
    *needed = need;
    if (WkwlHasWork(&a->Radio)) kick(a);
    return st;
}

static NDIS_STATUS reset(PBOOLEAN addressingReset, NDIS_HANDLE context)
{
    (void)context;
    /* The radio keeps its association and keys; the host or the system
     * gives the addressing settings again only when asked. */
    *addressingReset = FALSE;
    return NDIS_STATUS_SUCCESS;
}

#ifdef WKWLTEST_51
static void probePacketBuffer(WKWL_ADAPTER *a, PNDIS_PACKET packet, PNDIS_BUFFER head, UINT total)
{
    NDIS_STRING firstName = NDIS_STRING_CONST("NdisGetFirstBufferFromPacketSafe");
    NDIS_STRING copyName = NDIS_STRING_CONST("NdisCopyFromPacketToPacketSafe");
    WKWL_FIRST_BUFFER firstBuffer = (WKWL_FIRST_BUFFER)NdisGetRoutineAddress(&firstName);
    WKWL_COPY_PACKET copyPacket = (WKWL_COPY_PACKET)NdisGetRoutineAddress(&copyName);
    PNDIS_BUFFER first = NULL;
    PVOID data = NULL;
    UINT length = 0, firstTotal = 0, copied = 0, checked = 0;
    BOOLEAN ok;

    say("query packet total", total);
    if (firstBuffer) {
        firstBuffer(packet, &first, &data, &length, &firstTotal, NormalPagePriority);
        say("firstbuffer length", length);
        say("firstbuffer total", firstTotal);
    } else {
        say("firstbuffer unavailable", 0);
    }
    if (!copyPacket) {
        say("copy unavailable", 0);
        return;
    }
    if (total > sizeof(a->CopyData)) {
        say("copy BAD", total);
        return;
    }
    copyPacket(a->CopyPacket, 0, total, packet, 0, &copied, NormalPagePriority);
    ok = firstBuffer && first == head && firstTotal == total && copied == total;
    while (ok && head && checked < total) {
        PVOID address;
        UINT span, i;
        NdisQueryBuffer(head, &address, &span);
        if ((!address && span) || (head == first && (address != data || span != length))) {
            ok = FALSE;
            break;
        }
        if (span > total - checked) span = total - checked;
        for (i = 0; i < span; ++i)
            if (a->CopyData[checked + i] != ((PUCHAR)address)[i]) {
                ok = FALSE;
                break;
            }
        checked += i;
        NdisGetNextBuffer(head, &head);
    }
    say(ok && checked == total ? "copy ok" : "copy BAD", copied);
}
#endif

static NDIS_STATUS send(NDIS_HANDLE context, PNDIS_PACKET packet, UINT flags)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;
    PNDIS_BUFFER b;
    UINT total, count, length;
    PVOID va;
    ULONG n = 0;
    WKWL_IO *io;
#if defined(WKWLTEST_51) || defined(WKWLTEST_FE)
    static unsigned sendTraces = 64;
#endif
#ifdef WKWLTEST_CANCEL_PROBE
    NDIS_STATUS probeResult;
    if (holdProbePacket(a->Handle, packet, &probeResult)) return probeResult;
    probeAdapter(a->Handle);
#endif
    (void)flags;
    NdisQueryPacket(packet, NULL, &count, &b, &total);
#if defined(WKWLTEST_51) || defined(WKWLTEST_FE)
    traceFrame("miniport send", total, &sendTraces);
#endif
#ifdef WKWLTEST_51
    if (a->CopyProbes < 4) {
        ++a->CopyProbes;
        probePacketBuffer(a, packet, b, total);
    }
#endif
    if (total < 14 || total > 1514) {
        ++a->Radio.XmitError;
        return NDIS_STATUS_INVALID_PACKET;
    }
    if (a->Gone) {
        /* The device is gone: nothing goes out again. */
        ++a->Radio.XmitError;
        return NDIS_STATUS_FAILURE;
    }
    io = takeTx(a);
    if (!io) {
        a->NeedResources = TRUE;
        return NDIS_STATUS_RESOURCES;
    }
    while (b && n < total) {
        NdisQueryBuffer(b, &va, &length);
#ifdef WKWLTEST_FE
        if (length != NdisBufferLength(b)) {
            say("buffer length mismatch, query", length);
            say("  NdisBufferLength", NdisBufferLength(b));
            dropTx(a, io);
            return NDIS_STATUS_FAILURE;
        }
#endif
        if (length > total - n) length = total - n;
        copy(io->Buffer + n, va, length);
        n += length;
        NdisGetNextBuffer(b, &b);
    }
    /* A frame the radio would not send (no association, no key yet) is
     * done with: the air takes it as lost. */
    if (n < 14 || !WkwlFrameOut(&a->Radio, io->Buffer, n)) {
#if defined(WKWLTEST_51) || defined(WKWLTEST_FE)
        { static unsigned dropTraces = 24; if (dropTraces) { --dropTraces; say("radio dropped frame", n); } }
#endif
        dropTx(a, io);
        return NDIS_STATUS_SUCCESS;
    }
    submitTx(a, io, n);
    return NDIS_STATUS_SUCCESS;
}

/* Only inside the indication of a frame, which is given whole. */
static NDIS_STATUS transfer(PNDIS_PACKET packet, PUINT transferred, NDIS_HANDLE context, NDIS_HANDLE receiveContext,
                            UINT offset, UINT count)
{
    WKWL_ADAPTER *a = (WKWL_ADAPTER *)context;
    PNDIS_BUFFER b;
    PVOID va;
    UINT length, done = 0;
    ULONG avail;
    PUCHAR from;
    (void)receiveContext;
    *transferred = 0;
    if (!a->Frame || a->FrameLength < 14 || offset > a->FrameLength - 14) return NDIS_STATUS_FAILURE;
    avail = a->FrameLength - 14 - offset;
    if (count > avail) count = (UINT)avail;
    from = a->Frame + 14 + offset;
    NdisQueryPacket(packet, NULL, NULL, &b, NULL);
    while (b && done < count) {
        NdisQueryBuffer(b, &va, &length);
        if (length > count - done) length = count - done;
        copy(va, from + done, length);
        done += length;
        NdisGetNextBuffer(b, &b);
    }
    *transferred = done;
    return NDIS_STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NDIS_HANDLE wrapper;
#ifdef WKWLTEST_51
    WKWL_CHARS51 chars;
    PNDIS_MINIPORT_CHARACTERISTICS c = &chars.V50;
#else
    NDIS_MINIPORT_CHARACTERISTICS chars;
    PNDIS_MINIPORT_CHARACTERISTICS c = &chars;
#endif
    NDIS_STATUS st;
#ifdef WKWLTEST_51
    UINT version = NdisGetVersion();
    NDIS_STRING versionName = NDIS_STRING_CONST("NdisGetVersion");
    NDIS_STRING timerName = NDIS_STRING_CONST("NdisSetTimerEx");
    NDIS_STRING packetSizeName = NDIS_STRING_CONST("NdisPacketSize");
    WKWL_PACKET_SIZE packetSize = (WKWL_PACKET_SIZE)NdisGetRoutineAddress(&packetSizeName);
    UINT (*queryVersion)(VOID) = (UINT (*)(VOID))NdisGetRoutineAddress(&versionName);
    say("NdisGetVersion", version);
    if (queryVersion) say("NdisGetRoutineAddress version", queryVersion());
    setTimerEx = (WKWL_SET_TIMER_EX)NdisGetRoutineAddress(&timerName);
#endif
    NdisMInitializeWrapper(&wrapper, driver, path, NULL);
    if (!wrapper) return STATUS_UNSUCCESSFUL;
#ifdef WKWLTEST_FE
    feWrapper = wrapper;
    say("FE supplement version", NdisGetVersion());
#endif
#ifdef WKWLTEST_51
    if (packetSize) {
        say("packet size (0)", packetSize(0));
        say("packet size (13)", packetSize(13));
    }
#endif
    zero(&chars, sizeof(chars));
    c->MajorNdisVersion = 5;
#ifdef WKWLTEST_CANCEL_PROBE
    chars.CancelSendPacketsHandler = cancelProbePackets;
#endif
#ifdef WKWLTEST_51
    chars.PnPEventNotifyHandler = pnpEvent;
    chars.AdapterShutdownHandler = shutdown;
#endif
    c->HaltHandler = halt;
    c->InitializeHandler = initialize;
    c->QueryInformationHandler = query;
    c->ResetHandler = reset;
    c->SendHandler = send;
    c->SetInformationHandler = set;
    c->TransferDataHandler = transfer;
#ifdef WKWLTEST_51
    st = registerMiniport51(wrapper, &chars, version);
#else
    st = NdisMRegisterMiniport(wrapper, c, sizeof(chars));
    say("registered", (ULONG)st);
#endif
    if (st != NDIS_STATUS_SUCCESS) {
        NdisTerminateWrapper(wrapper, NULL);
        return STATUS_UNSUCCESSFUL;
    }
#ifdef WKWLTEST_CANCEL_PROBE
    registerProbe(driver, wrapper);
#endif
    return STATUS_SUCCESS;
}
