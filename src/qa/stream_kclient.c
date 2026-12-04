/* WKSTRMC.SYS - the kernel client of STREAM.SYS's guest readings on Windows
 * 95 (design record 0033, section 8, step 6; question 329): a WDM function
 * driver started on QEMU's pci-testdev (1B36:0005), touching no register of
 * it, which finds WKSTRM.SYS's filter (qa/stream_mini.c) through the
 * interfaces stage 2 lists and reads it as a kernel caller.
 *
 * Once its device has started, from a work item at PASSIVE_LEVEL: the
 * interfaces of KSCATEGORY_CAPTURE (IoGetDeviceInterfaces), asked again each
 * second for up to 60 seconds until one is there, since the minidriver may
 * start after it. The bus rig queries child 2's PDO and enumerates only its
 * interfaces. Open the selected interface by IoGetDeviceObjectPointer, so that
 * its file object is the filter's; then, each by an IOCTL_KS_PROPERTY of
 * IoBuildDeviceIoControlRequest with the file object set in the next stack
 * location, as a kernel caller of METHOD_NEITHER gives its buffers: the pin
 * count, pin 0's data flow, communication, instances and category, its data
 * ranges and their size alone, an intersection over two ranges of which the
 * second matches, its size alone and one with no range matching, and the
 * filter's topology categories. Each check is a line on the debug port, PASS
 * or FAIL, and the last line counts them. The file object is dereferenced
 * after, which closes the filter.
 *
 * When WKBUSCTL is present, also open a relative pin through the hosted
 * ZwCreateFile, wait for four held reads, and withdraw child 2.
 * This path runs in a kernel work item. The WKSTRDC variant also opens a
 * DMA pin, checks six patterned samples and closes it before PCI removal.
 *
 * Declarations from the Windows 2000 DDK's ntddk.h and inc/ks.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
/* ks.h's CDECL, which strmini.h takes from windef.h the same way. */
#include <windef.h>
#include <ks.h>
#include "stream_pattern.h"

#define LOG(text) DbgPrint("WKSTRMC: " text "\n")
#define TRIES 60
#define IOCTL_WKBUS_REMOVE 0x222008UL
#define IOCTL_WKBUS_CHILD_PDO 0x222018UL

typedef struct {
    PDEVICE_OBJECT Self;
    PDEVICE_OBJECT Lower;
    PIO_WORKITEM Work;
    KTIMER Timer;
    KDPC Dpc;
    KEVENT Idle;                        /* set while no work item, timer or DPC of the reading is pending */
    ULONG Tries;
    BOOLEAN Removing;
    BOOLEAN Polling;                    /* the one reading's chain begun; never begun twice */
    BOOLEAN Read;
} EXT;

static const GUID heldSet = { WKSP_HELD_GUID };
static const GUID capture = { STATIC_KSCATEGORY_CAPTURE };
/* PINNAME_VIDEO_CAPTURE, the 2000 DDK's inc/ksmedia.h. */
static const GUID pinCategory = { 0xfb6c4281, 0x353, 0x11d1, { 0x90, 0x5f, 0x0, 0x0, 0xc0, 0xcc, 0x16, 0xba } };
static const GUID setPin = { STATIC_KSPROPSETID_Pin };
static const GUID setTopology = { STATIC_KSPROPSETID_Topology };
static const GUID major = { WKSP_MAJOR_GUID };
static const GUID sub = { WKSP_SUB_GUID };
static const GUID other = { 0x7a1c5effUL, 0x3b2d, 0x4a6e, { 0x91, 0x0f, 0x57, 0x4b, 0x53, 0x54, 0x52, 0x4d } };
static const GUID none = { STATIC_KSDATAFORMAT_SPECIFIER_NONE };
static const GUID zero = { STATIC_GUID_NULL };

static ULONG checks, failures;

static BOOLEAN sameGuid(const GUID *a, const GUID *b) { return RtlCompareMemory(a, b, sizeof(GUID)) == sizeof(GUID); }

static VOID result(BOOLEAN ok, const char *what, NTSTATUS status, ULONG_PTR information)
{
    ++checks;
    if (!ok) ++failures;
    DbgPrint("WKSTRMC: %s %s: status %08lx, %lu bytes\n", ok ? "PASS" : "FAIL", what, (ULONG)status, (ULONG)information);
}

static NTSTATUS control(PFILE_OBJECT file, PDEVICE_OBJECT device, ULONG code, PVOID in, ULONG inBytes,
                        PVOID out, ULONG outBytes, PULONG_PTR information)
{
    IO_STATUS_BLOCK io;
    KEVENT done;
    PIRP irp;
    NTSTATUS status;
    *information = 0;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(code, device, in, inBytes, out, outBytes,
                                        (BOOLEAN)(code == IOCTL_WKBUS_CHILD_PDO), &done, &io);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    IoGetNextIrpStackLocation(irp)->FileObject = file;
    status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = io.Status;
    }
    *information = io.Information;
    return status;
}

static NTSTATUS property(PFILE_OBJECT file, PDEVICE_OBJECT device, const GUID *set, ULONG id, PVOID in, ULONG inBytes,
                         PVOID out, ULONG outBytes, PULONG_PTR information)
{
    PKSPROPERTY p = in;
    p->Set = *set;
    p->Id = id;
    p->Flags = KSPROPERTY_TYPE_GET;
    return control(file, device, IOCTL_KS_PROPERTY, in, inBytes, out, outBytes, information);
}

static NTSTATUS pinProperty(PFILE_OBJECT file, PDEVICE_OBJECT device, ULONG id, PVOID out, ULONG outBytes, PULONG_PTR information)
{
    KSP_PIN p;
    RtlZeroMemory(&p, sizeof(p));
    p.PinId = 0;
    return property(file, device, &setPin, id, &p, sizeof(p), out, outBytes, information);
}

static VOID pinUlong(PFILE_OBJECT file, PDEVICE_OBJECT device, ULONG id, const char *what, ULONG want)
{
    ULONG value = 0xffffffffUL;
    ULONG_PTR got;
    NTSTATUS status = pinProperty(file, device, id, &value, sizeof(value), &got);
    result((BOOLEAN)(NT_SUCCESS(status) && got == sizeof(value) && value == want), what, status, got);
}

static VOID ourRange(PKSDATARANGE r)
{
    RtlZeroMemory(r, sizeof(*r));
    r->FormatSize = sizeof(*r);
    r->SampleSize = WKSP_FRAME_BYTES;
    r->MajorFormat = major;
    r->SubFormat = sub;
    r->Specifier = none;
}

static VOID readFilter(PFILE_OBJECT file, PDEVICE_OBJECT device)
{
    struct { KSP_PIN p; KSMULTIPLE_ITEM m; KSDATARANGE r[2]; } q;
    UCHAR out[256];
    PKSMULTIPLE_ITEM items = (PKSMULTIPLE_ITEM)out;
    KSPIN_CINSTANCES c;
    KSDATARANGE mine;
    KSPROPERTY t;
    ULONG_PTR got;
    NTSTATUS status;
    pinUlong(file, device, KSPROPERTY_PIN_CTYPES, "pin count", 1);
    pinUlong(file, device, KSPROPERTY_PIN_DATAFLOW, "pin 0's data flow", KSPIN_DATAFLOW_OUT);
    pinUlong(file, device, KSPROPERTY_PIN_COMMUNICATION, "pin 0's communication", KSPIN_COMMUNICATION_SINK);
    c.PossibleCount = c.CurrentCount = 0xffffffffUL;
    status = pinProperty(file, device, KSPROPERTY_PIN_CINSTANCES, &c, sizeof(c), &got);
    result((BOOLEAN)(NT_SUCCESS(status) && c.PossibleCount == 1 && c.CurrentCount == 0), "pin 0's instances", status, got);
    RtlZeroMemory(out, sizeof(out));
    status = pinProperty(file, device, KSPROPERTY_PIN_CATEGORY, out, sizeof(GUID), &got);
    result((BOOLEAN)(NT_SUCCESS(status) && got == sizeof(GUID) && sameGuid((GUID *)out, &pinCategory)), "pin 0's category",
           status, got);
    status = pinProperty(file, device, KSPROPERTY_PIN_DATARANGES, NULL, 0, &got);
    result((BOOLEAN)(status == STATUS_BUFFER_OVERFLOW && got == sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE)),
           "pin 0's data ranges, the size alone", status, got);
    RtlZeroMemory(out, sizeof(out));
    ourRange(&mine);
    status = pinProperty(file, device, KSPROPERTY_PIN_DATARANGES, out, sizeof(out), &got);
    result((BOOLEAN)(NT_SUCCESS(status) && items->Count == 1 &&
                     RtlCompareMemory(items + 1, &mine, sizeof(mine)) == sizeof(mine)), "pin 0's data ranges", status, got);

    RtlZeroMemory(&q, sizeof(q));
    q.m.Size = sizeof(q.m) + sizeof(q.r);
    q.m.Count = 2;
    ourRange(&q.r[0]);
    q.r[0].MajorFormat = other;
    ourRange(&q.r[1]);
    q.r[1].SubFormat = zero;                    /* the wildcard */
    RtlZeroMemory(out, sizeof(out));
    status = property(file, device, &setPin, KSPROPERTY_PIN_DATAINTERSECTION, &q, sizeof(q), out, sizeof(out), &got);
    result((BOOLEAN)(NT_SUCCESS(status) && got == sizeof(KSDATAFORMAT) &&
                     RtlCompareMemory(out, &mine, sizeof(mine)) == sizeof(mine)),
           "intersection, the second of two ranges matching", status, got);
    status = property(file, device, &setPin, KSPROPERTY_PIN_DATAINTERSECTION, &q, sizeof(q), NULL, 0, &got);
    result((BOOLEAN)(status == STATUS_BUFFER_OVERFLOW && got == sizeof(KSDATAFORMAT)), "intersection, the size alone",
           status, got);
    q.m.Size = sizeof(q.m) + sizeof(q.r[0]);
    q.m.Count = 1;
    status = property(file, device, &setPin, KSPROPERTY_PIN_DATAINTERSECTION, &q, sizeof(q) - sizeof(q.r[1]), out,
                      sizeof(out), &got);
    result((BOOLEAN)!NT_SUCCESS(status), "intersection, no range matching, refused", status, got);

    RtlZeroMemory(out, sizeof(out));
    status = property(file, device, &setTopology, KSPROPERTY_TOPOLOGY_CATEGORIES, &t, sizeof(t), out, sizeof(out), &got);
    result((BOOLEAN)(NT_SUCCESS(status) && items->Count == 1 && sameGuid((GUID *)(items + 1), &capture)),
           "the filter's topology categories", status, got);
}

typedef struct {
    PIRP Irp;
    KEVENT Done;
    NTSTATUS Status;
    KSSTREAM_HEADER Header;
    UCHAR Frame[WKSP_FRAME_BYTES];
} REMOVE_READ;

static NTSTATUS NTAPI readDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    REMOVE_READ *r = context;
    (void)device;
    r->Status = irp->IoStatus.Status;
    KeSetEvent(&r->Done, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS open(PHANDLE handle, HANDLE root, PUNICODE_STRING name)
{
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    InitializeObjectAttributes(&attributes, name, OBJ_CASE_INSENSITIVE, root, NULL);
    return ZwCreateFile(handle, FILE_READ_DATA | FILE_WRITE_DATA, &attributes, &io, NULL, 0,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, NULL, 0);
}

static NTSTATUS openPin(HANDLE filter, PHANDLE pin)
{
    static const WCHAR pinName[] = L"{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";
    static const GUID interfaceSet = { STATIC_KSINTERFACESETID_Standard };
    static const GUID mediumSet = { STATIC_KSMEDIUMSETID_Standard };
    struct { KSPIN_CONNECT Connect; KSDATAFORMAT Format; } connect;
    WCHAR path[(sizeof(pinName) + sizeof(connect)) / sizeof(WCHAR)];
    UNICODE_STRING name;
    RtlZeroMemory(&connect, sizeof(connect));
    connect.Connect.Interface.Set = interfaceSet;
    connect.Connect.Medium.Set = mediumSet;
    connect.Connect.Priority.PriorityClass = KSPRIORITY_NORMAL;
    connect.Connect.Priority.PrioritySubClass = 1;
    ourRange(&connect.Format);
    RtlCopyMemory(path, pinName, sizeof(pinName) - sizeof(WCHAR));
    RtlCopyMemory((PUCHAR)path + sizeof(pinName) - sizeof(WCHAR), &connect, sizeof(connect));
    name.Buffer = path;
    name.Length = name.MaximumLength = sizeof(path) - sizeof(WCHAR);
    return open(pin, filter, &name);
}

static NTSTATUS setPinState(PFILE_OBJECT pin, PDEVICE_OBJECT device, KSSTATE state)
{
    static const GUID set = { STATIC_KSPROPSETID_Connection };
    KSPROPERTY p;
    ULONG_PTR got;
    p.Set = set;
    p.Id = KSPROPERTY_CONNECTION_STATE;
    p.Flags = KSPROPERTY_TYPE_SET;
    return control(pin, device, IOCTL_KS_PROPERTY, &p, sizeof(p), &state, sizeof(state), &got);
}

#define REMOVE_READS 4
static VOID removalResult(const char *what, NTSTATUS status, ULONG count)
{
    BOOLEAN ok = (BOOLEAN)(count == REMOVE_READS &&
                           (NT_SUCCESS(status) || status == STATUS_DEVICE_REMOVED));
    ++checks;
    if (!ok) ++failures;
    DbgPrint("WKSTRMC: %s %s: status %08lx, %lu of %u reads\n",
             ok ? "PASS" : "FAIL", what, (ULONG)status, count, REMOVE_READS);
}

static VOID readRemoval(PUNICODE_STRING link, PFILE_OBJECT bus, PDEVICE_OBJECT busDevice)
{
    PFILE_OBJECT pin = NULL;
    PDEVICE_OBJECT device;
    HANDLE filterHandle = NULL, pinHandle = NULL;
    REMOVE_READ *reads = NULL;
    NTSTATUS status;
    ULONG i, count = 0, pending = 0, removed = 0, held = 0;
    ULONG child = 2;
    ULONG_PTR got;
    status = open(&filterHandle, NULL, link);
    if (NT_SUCCESS(status)) status = openPin(filterHandle, &pinHandle);
    if (NT_SUCCESS(status)) status = ObReferenceObjectByHandle(pinHandle, 0, NULL, KernelMode, (PVOID *)&pin, NULL);
    result((BOOLEAN)NT_SUCCESS(status), "relative pin opened for removal", status, 0);
    if (!NT_SUCCESS(status)) goto done;
    device = IoGetRelatedDeviceObject(pin);
    status = setPinState(pin, device, KSSTATE_ACQUIRE);
    if (NT_SUCCESS(status)) status = setPinState(pin, device, KSSTATE_PAUSE);
    result((BOOLEAN)NT_SUCCESS(status), "pin paused for removal", status, 0);
    if (!NT_SUCCESS(status)) goto done;
    reads = ExAllocatePool(NonPagedPool, sizeof(*reads) * REMOVE_READS);
    if (!reads) {
        result(FALSE, "allocate reads for removal", STATUS_INSUFFICIENT_RESOURCES, 0);
        goto done;
    }
    RtlZeroMemory(reads, sizeof(*reads) * REMOVE_READS);
    for (i = 0; i < REMOVE_READS; ++i) {
        REMOVE_READ *r = &reads[i];
        PIO_STACK_LOCATION next;
        r->Irp = IoAllocateIrp(device->StackSize, FALSE);
        if (!r->Irp) break;
        ++count;
        KeInitializeEvent(&r->Done, NotificationEvent, FALSE);
        r->Header.Size = sizeof(r->Header);
        r->Header.Data = r->Frame;
        r->Header.FrameExtent = sizeof(r->Frame);
        r->Irp->RequestorMode = KernelMode;
        r->Irp->UserBuffer = &r->Header;
        next = IoGetNextIrpStackLocation(r->Irp);
        next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        next->FileObject = pin;
        next->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
        next->Parameters.DeviceIoControl.OutputBufferLength = sizeof(r->Header);
        IoSetCompletionRoutine(r->Irp, readDone, r, TRUE, TRUE, TRUE);
        status = IoCallDriver(device, r->Irp);
        if (status != STATUS_PENDING)
            DbgPrint("WKSTRMC: read %lu returned %08lx at dispatch\n", i + 1, (ULONG)status);
    }
    status = STATUS_INSUFFICIENT_RESOURCES;
    if (count == REMOVE_READS) {
        for (i = 0; i < 100; ++i) {
            LARGE_INTEGER delay;
            KSPROPERTY query;
            status = property(pin, device, &heldSet, 0, &query, sizeof(query), &held, sizeof(held), &got);
            if (!NT_SUCCESS(status)) break;
            if (got != sizeof(held)) { status = STATUS_INFO_LENGTH_MISMATCH; break; }
            if (held == REMOVE_READS) break;
            delay.QuadPart = -200000;   /* 20 ms, up to two seconds. */
            KeDelayExecutionThread(KernelMode, FALSE, &delay);
        }
    }
    if (!NT_SUCCESS(status)) held = 0;
    removalResult("minidriver held reads before bus withdrawal", status, held);
    for (i = 0; i < count; ++i)
        if (!KeReadStateEvent(&reads[i].Done)) ++pending;
    removalResult("reads pending before bus withdrawal", STATUS_PENDING, pending);
    if (held == REMOVE_READS && pending == REMOVE_READS) {
        status = control(bus, busDevice, IOCTL_WKBUS_REMOVE, &child, sizeof(child), NULL, 0, &got);
        result((BOOLEAN)NT_SUCCESS(status), "test bus withdrew child 2", status, 0);
    } else {
        status = STATUS_UNSUCCESSFUL;
    }
    for (i = 0; i < count; ++i) {
        REMOVE_READ *r = &reads[i];
        LARGE_INTEGER timeout;
        timeout.QuadPart = NT_SUCCESS(status) ? -100000000 : 0;
        if (KeWaitForSingleObject(&r->Done, Executive, KernelMode, FALSE, &timeout) == STATUS_TIMEOUT) {
            IoCancelIrp(r->Irp);
            KeWaitForSingleObject(&r->Done, Executive, KernelMode, FALSE, NULL);
        } else if (r->Status == STATUS_DEVICE_REMOVED && r->Header.DataUsed == 0) {
            ++removed;
        } else {
            DbgPrint("WKSTRMC: read %lu completed %08lx, %lu frame bytes\n",
                     i + 1, (ULONG)r->Status, r->Header.DataUsed);
        }
        IoFreeIrp(r->Irp);
    }
    removalResult("reads completed STATUS_DEVICE_REMOVED with handles open", STATUS_DEVICE_REMOVED, removed);
done:
    if (reads) ExFreePool(reads);
    if (pin) ObDereferenceObject(pin);
    if (pinHandle) ZwClose(pinHandle);
    if (filterHandle) ZwClose(filterHandle);
}

#ifdef WK_STRMC_DMA
static VOID readDma(PUNICODE_STRING link)
{
    HANDLE filter = NULL, pinHandle = NULL;
    PFILE_OBJECT pin = NULL;
    PDEVICE_OBJECT device = NULL;
    REMOVE_READ *sample = NULL;
    ULONG i;
    NTSTATUS status = open(&filter, NULL, link);
    if (NT_SUCCESS(status)) status = openPin(filter, &pinHandle);
    if (NT_SUCCESS(status)) status = ObReferenceObjectByHandle(pinHandle, 0, NULL, KernelMode, (PVOID *)&pin, NULL);
    result((BOOLEAN)NT_SUCCESS(status), "DMA pin opened", status, 0);
    if (!NT_SUCCESS(status)) goto done;
    device = IoGetRelatedDeviceObject(pin);
    status = setPinState(pin, device, KSSTATE_ACQUIRE);
    if (NT_SUCCESS(status)) status = setPinState(pin, device, KSSTATE_PAUSE);
    if (NT_SUCCESS(status)) status = setPinState(pin, device, KSSTATE_RUN);
    result((BOOLEAN)NT_SUCCESS(status), "DMA pin running", status, 0);
    if (!NT_SUCCESS(status)) goto done;
    sample = ExAllocatePool(NonPagedPool, sizeof(*sample));
    if (!sample) {
        result(FALSE, "allocate DMA sample", STATUS_INSUFFICIENT_RESOURCES, 0);
        goto done;
    }
    for (i = 0; i < 6; ++i) {
        PIRP irp = IoAllocateIrp(device->StackSize, FALSE);
        PIO_STACK_LOCATION next;
        ULONG number = ~0UL;
        LARGE_INTEGER timeout;
        if (!irp) {
            result(FALSE, "allocate DMA read IRP", STATUS_INSUFFICIENT_RESOURCES, 0);
            break;
        }
        RtlZeroMemory(sample, sizeof(*sample));
        KeInitializeEvent(&sample->Done, NotificationEvent, FALSE);
        sample->Header.Size = sizeof(sample->Header);
        sample->Header.Data = sample->Frame;
        sample->Header.FrameExtent = sizeof(sample->Frame);
        irp->RequestorMode = KernelMode;
        irp->UserBuffer = &sample->Header;
        next = IoGetNextIrpStackLocation(irp);
        next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        next->FileObject = pin;
        next->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
        next->Parameters.DeviceIoControl.OutputBufferLength = sizeof(sample->Header);
        IoSetCompletionRoutine(irp, readDone, sample, TRUE, TRUE, TRUE);
        IoCallDriver(device, irp);
        timeout.QuadPart = -100000000;
        if (KeWaitForSingleObject(&sample->Done, Executive, KernelMode, FALSE, &timeout) == STATUS_TIMEOUT) {
            result(FALSE, "DMA sample timed out", STATUS_TIMEOUT, 0);
            IoCancelIrp(irp);
            KeWaitForSingleObject(&sample->Done, Executive, KernelMode, FALSE, NULL);
            IoFreeIrp(irp);
            break;
        }
        result((BOOLEAN)(NT_SUCCESS(sample->Status) && sample->Header.DataUsed == sizeof(sample->Frame) &&
                         wkspCheck(sample->Frame, sizeof(sample->Frame), &number) == WKSP_GOOD && number == i),
               "DMA sample pattern and sequence", sample->Status, sample->Header.DataUsed);
        IoFreeIrp(irp);
    }
done:
    if (device) {
        status = setPinState(pin, device, KSSTATE_STOP);
        result((BOOLEAN)NT_SUCCESS(status), "DMA pin stopped", status, 0);
    }
    if (sample) ExFreePool(sample);
    if (pin) ObDereferenceObject(pin);
    if (pinHandle) ZwClose(pinHandle);
    if (filter) ZwClose(filter);
}
#endif

/* FALSE while the selected capture interface has not started yet. */
static BOOLEAN readFirst(VOID)
{
    PWSTR list = NULL;
    UNICODE_STRING link, ctl;
    PFILE_OBJECT file, bus = NULL;
    PDEVICE_OBJECT device, busDevice, childPdo = NULL;
    ULONG child = 2;
    ULONG_PTR got;
    NTSTATUS status;

    RtlInitUnicodeString(&ctl, L"\\DosDevices\\WKBUSCTL");
    status = IoGetDeviceObjectPointer(&ctl, FILE_READ_DATA, &bus, &busDevice);
    if (NT_SUCCESS(status)) {
        status = control(bus, busDevice, IOCTL_WKBUS_CHILD_PDO, &child, sizeof(child),
                         &childPdo, sizeof(childPdo), &got);
        if (!NT_SUCCESS(status) || got != sizeof(childPdo) || !childPdo) {
            ObDereferenceObject(bus);
            return FALSE;
        }
    }
    status = IoGetDeviceInterfaces(&capture, childPdo, 0, &list);
    if (childPdo) ObDereferenceObject(childPdo);
    if (!NT_SUCCESS(status) || !list || !list[0]) {
        if (list) ExFreePool(list);
        if (bus) ObDereferenceObject(bus);
        return FALSE;
    }
    if (bus) result(TRUE, "child 2 capture interface selected", STATUS_SUCCESS, 0);
    RtlInitUnicodeString(&link, list);
    {
        char text[96];
        ULONG i;
        for (i = 0; i + 1 < sizeof(text) && list[i]; ++i) text[i] = list[i] < 0x80 ? (char)list[i] : '?';
        text[i] = 0;
        DbgPrint("WKSTRMC: interface %s\n", text);
    }
    status = IoGetDeviceObjectPointer(&link, FILE_READ_DATA | FILE_WRITE_DATA, &file, &device);
    result((BOOLEAN)NT_SUCCESS(status), "the filter opened by IoGetDeviceObjectPointer", status, 0);
    if (NT_SUCCESS(status)) {
        readFilter(file, device);
        ObDereferenceObject(file);
#ifdef WK_STRMC_DMA
        readDma(&link);
#endif
    }
    if (bus) {
        if (NT_SUCCESS(status)) readRemoval(&link, bus, busDevice);
        ObDereferenceObject(bus);
    }
    ExFreePool(list);
    DbgPrint("WKSTRMC: %lu checks, %lu failed\n", checks, failures);
    return TRUE;
}

static VOID NTAPI work(PDEVICE_OBJECT self, PVOID context)
{
    EXT *x = context;
    (void)self;
    if (!x->Removing && !x->Read) {
        if (readFirst()) x->Read = TRUE;
        else if (++x->Tries < TRIES && !x->Removing) {
            LARGE_INTEGER due;
            due.QuadPart = -10000000;           /* one second */
            KeSetTimer(&x->Timer, due, &x->Dpc);
            return;
        } else if (!x->Removing) {
            LOG("FAIL no capture interface after 60 seconds");
        }
    }
    KeSetEvent(&x->Idle, IO_NO_INCREMENT, FALSE);
}

static VOID NTAPI again(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    EXT *x = context;
    (void)dpc; (void)a1; (void)a2;
    IoQueueWorkItem(x->Work, work, DelayedWorkQueue, x);
}

/* ------------------------------------------------------------- Plug and Play */

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS passDown(EXT *x, PIRP irp)
{
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT self, PIRP irp)
{
    EXT *x = self->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &done, TRUE, TRUE, TRUE);
        status = IoCallDriver(x->Lower, irp);
        if (status == STATUS_PENDING) {
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
            status = irp->IoStatus.Status;
        }
        /* One chain of work item, timer and DPC for the driver's life: a
         * stop and a later start never queue the work item a second time;
         * the chain touches no hardware, so a stop leaves it running. */
        if (NT_SUCCESS(status) && !x->Polling) {
            x->Polling = TRUE;
            LOG("started; looking for the capture interface");
            KeClearEvent(&x->Idle);
            IoQueueWorkItem(x->Work, work, DelayedWorkQueue, x);
        }
        irp->IoStatus.Status = status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }
    case IRP_MN_REMOVE_DEVICE:
        x->Removing = TRUE;
        if (KeCancelTimer(&x->Timer)) KeSetEvent(&x->Idle, IO_NO_INCREMENT, FALSE);
        KeWaitForSingleObject(&x->Idle, Executive, KernelMode, FALSE, NULL);
        irp->IoStatus.Status = STATUS_SUCCESS;
        status = passDown(x, irp);
        IoDetachDevice(x->Lower);
        IoFreeWorkItem(x->Work);
        IoDeleteDevice(self);
        LOG("removed");
        return status;
    default:
        return passDown(x, irp);
    }
}

static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT self, PIRP irp)
{
    EXT *x = self->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(x->Lower, irp);
}

static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT self, PIRP irp)
{
    return passDown(self->DeviceExtension, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT self;
    EXT *x;
    NTSTATUS status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &self);
    if (!NT_SUCCESS(status)) return status;
    x = self->DeviceExtension;
    RtlZeroMemory(x, sizeof(*x));
    x->Self = self;
    x->Work = IoAllocateWorkItem(self);
    if (!x->Work) { IoDeleteDevice(self); return STATUS_INSUFFICIENT_RESOURCES; }
    KeInitializeTimer(&x->Timer);
    KeInitializeDpc(&x->Dpc, again, x);
    KeInitializeEvent(&x->Idle, NotificationEvent, TRUE);
    x->Lower = IoAttachDeviceToDeviceStack(self, pdo);
    if (!x->Lower) { IoFreeWorkItem(x->Work); IoDeleteDevice(self); return STATUS_NO_SUCH_DEVICE; }
    self->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    ULONG i;
    (void)registryPath;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatchPass;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    LOG("DriverEntry");
    return STATUS_SUCCESS;
}
