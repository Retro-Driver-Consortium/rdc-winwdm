/* WKWMIT.SYS: the same calls to WMILIB.SYS wherever it is loaded, each
 * answer to the debug port, so that Windows' own file and WINWDM's routines
 * (design record 0213) are compared line by line.  All of it runs in
 * DriverEntry on requests the driver makes itself.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <wmilib.h>
#include <wmistr.h>

static const GUID one = { 0x11111111, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
static const GUID two = { 0x22222222, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
static const GUID none = { 0x99999999, 0, 0, { 0 } };
static WMIGUIDREGINFO guids[] = { { &one, 1, 0 }, { &two, 3, 1 } };
static WMILIB_CONTEXT context;
static ULONGLONG storage[64];
#define BUF ((PUCHAR)storage)
static PDEVICE_OBJECT device;
static ULONG completed;
static NTSTATUS finishWith, regStatus;
static ULONG usedBytes, regFlags;

static VOID put(const char *text)
{
    while (*text) WRITE_PORT_UCHAR((PUCHAR)0xE9, (UCHAR)*text++);
}

static VOID hex(const char *name, ULONG value)
{
    ULONG i;
    put(name);
    for (i = 0; i < 8; ++i) WRITE_PORT_UCHAR((PUCHAR)0xE9, "0123456789abcdef"[(value >> (28 - 4 * i)) & 15]);
}

static VOID words(ULONG count)
{
    ULONG i;
    for (i = 0; i < count; ++i) {
        ULONG v = ((PULONG)storage)[i];
        /* The time stamp is not comparable. */
        if ((i == 4 || i == 5) && v && v != 0xeeeeeeee) v = 0x71717171;
        hex(i % 8 ? " " : "\nWMIT:   ", v);
    }
}

static NTSTATUS NTAPI queryBlock(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG count,
    PULONG lengths, ULONG avail, PUCHAR buffer)
{
    ULONG i, need = 0;
    hex("\nWMIT:  query index ", index);
    hex(" instance ", instance);
    hex(" count ", count);
    hex(" avail ", avail);
    hex(" lengths ", lengths ? (ULONG)((PUCHAR)lengths - BUF) : 0xffffffff);
    hex(" buffer ", buffer ? (ULONG)(buffer - BUF) : 0xffffffff);
    for (i = 0; i < count; ++i) need += i + 1 < count ? 16 : 5;
    if (!buffer || need > avail)
        return WmiCompleteRequest(d, irp, STATUS_BUFFER_TOO_SMALL, need, IO_NO_INCREMENT);
    for (i = 0; i < count; ++i) lengths[i] = i + 1 < count ? 9 : 5;
    return WmiCompleteRequest(d, irp, STATUS_SUCCESS, need, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI setBlock(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG bytes, PUCHAR buffer)
{
    hex("\nWMIT:  set index ", index);
    hex(" instance ", instance);
    hex(" bytes ", bytes);
    hex(" at ", (ULONG)(buffer - BUF));
    return WmiCompleteRequest(d, irp, finishWith, 0, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI setItem(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG id, ULONG bytes,
    PUCHAR buffer)
{
    hex("\nWMIT:  item index ", index);
    hex(" instance ", instance);
    hex(" id ", id);
    hex(" bytes ", bytes);
    hex(" at ", (ULONG)(buffer - BUF));
    return WmiCompleteRequest(d, irp, finishWith, 0, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI method(PDEVICE_OBJECT d, PIRP irp, ULONG index, ULONG instance, ULONG id, ULONG in,
    ULONG avail, PUCHAR buffer)
{
    hex("\nWMIT:  method index ", index);
    hex(" instance ", instance);
    hex(" id ", id);
    hex(" in ", in);
    hex(" avail ", avail);
    hex(" at ", (ULONG)(buffer - BUF));
    return WmiCompleteRequest(d, irp, finishWith, usedBytes, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI control(PDEVICE_OBJECT d, PIRP irp, ULONG index, WMIENABLEDISABLECONTROL function,
    BOOLEAN enable)
{
    hex("\nWMIT:  control index ", index);
    hex(" function ", function);
    hex(" enable ", enable);
    return WmiCompleteRequest(d, irp, finishWith, 0, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI regInfo(PDEVICE_OBJECT d, PULONG flags, PUNICODE_STRING name, PUNICODE_STRING *path,
    PUNICODE_STRING mof, PDEVICE_OBJECT *pdo)
{
    static UNICODE_STRING registry;
    (void)d; (void)mof; (void)pdo;
    put("\nWMIT:  reginfo");
    *flags = regFlags;
    RtlInitUnicodeString(&registry, L"Pa");
    *path = &registry;
    name->Buffer = ExAllocatePool(PagedPool, 8);
    if (name->Buffer) {
        RtlCopyMemory(name->Buffer, L"Nam", 8);
        name->Length = 6;
        name->MaximumLength = 8;
    }
    return regStatus;
}

static NTSTATUS NTAPI done(PDEVICE_OBJECT d, PIRP irp, PVOID extra)
{
    (void)d; (void)irp; (void)extra;
    ++completed;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

#define SET(offset, value) (*(PULONG)(BUF + (offset)) = (value))
/* One request: its answer, then the buffer's first words. */
static VOID send(const char *what, UCHAR minor, PDEVICE_OBJECT provider, const GUID *guid, ULONG bytes, ULONG show)
{
    PIRP irp = IoAllocateIrp(2, FALSE);
    PIO_STACK_LOCATION stack;
    SYSCTL_IRP_DISPOSITION disposition = (SYSCTL_IRP_DISPOSITION)77;
    NTSTATUS status;
    if (!irp) return;
    /* The header as WMI fills it: the size, the kind of node, and that the
     * instance is named by its index (WMILIB answers for no other name). */
    if (guid && bytes >= 48) {
        SET(0, bytes);
        SET(44, WNODE_FLAG_STATIC_INSTANCE_NAMES | (minor == 0 ? WNODE_FLAG_ALL_DATA :
            minor <= 2 ? WNODE_FLAG_SINGLE_INSTANCE : minor == 3 ? WNODE_FLAG_SINGLE_ITEM :
            minor == 9 ? WNODE_FLAG_METHOD_ITEM : 0));
    }
    IoSetNextIrpStackLocation(irp);
    IoSetCompletionRoutine(irp, done, NULL, TRUE, TRUE, TRUE);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetCurrentIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_SYSTEM_CONTROL;
    stack->MinorFunction = minor;
    stack->DeviceObject = device;
    stack->Parameters.WMI.ProviderId = (ULONG_PTR)provider;
    stack->Parameters.WMI.DataPath = (PVOID)guid;
    stack->Parameters.WMI.BufferSize = bytes;
    stack->Parameters.WMI.Buffer = storage;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    completed = 0;
    put("\nWMIT: ");
    put(what);
    hex(" minor ", minor);
    hex(" bytes ", bytes);
    status = WmiSystemControl(&context, device, irp, &disposition);
    hex("\nWMIT:  ret ", status);
    hex(" disposition ", disposition);
    hex(" status ", irp->IoStatus.Status);
    hex(" information ", (ULONG)irp->IoStatus.Information);
    hex(" completed ", completed);
    if (show) words(show);
    IoFreeIrp(irp);
}

static VOID fill(UCHAR byte)
{
    ULONG i;
    for (i = 0; i < sizeof(storage); ++i) BUF[i] = byte;
}


NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    UCHAR minor;
    PDEVICE_OBJECT other;
    (void)path;
    put("\nWMIT: start");
    if (!NT_SUCCESS(IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device))) return STATUS_UNSUCCESSFUL;
    other = (PDEVICE_OBJECT)((PUCHAR)device + 4);
    context.GuidCount = 2;
    context.GuidList = guids;
    context.QueryWmiRegInfo = regInfo;
    context.QueryWmiDataBlock = queryBlock;

    fill(0);
    send("unknown minor", 10, device, &one, 256, 0);
    send("unknown minor ff", 0xff, device, &one, 256, 0);
    send("other provider", 0, other, &one, 256, 0);
    for (minor = 0; minor <= 9; ++minor)
        if (minor != 8) { fill(0); send("unknown guid", minor, device, &none, 256, 0); }
    for (minor = 1; minor <= 3; ++minor) { fill(0); SET(52, 3); send("bad instance", minor, device, &two, 256, 0); }
    fill(0); SET(52, 3); SET(60, 72); send("bad instance method", 9, device, &two, 256, 0);

    fill(0); send("all data", 0, device, &two, 256, 34);
    fill(0); send("all data one", 0, device, &one, 256, 22);
    fill(0); send("all data small", 0, device, &two, 64, 16);
    fill(0); send("all data 56", 0, device, &two, 56, 14);
    fill(0); send("all data tiny", 0, device, &two, 40, 10);
    fill(0); SET(52, 2); SET(56, 72); send("single", 1, device, &two, 256, 20);
    fill(0); SET(52, 2); SET(56, 72); send("single small", 1, device, &two, 74, 20);

    fill(0); SET(56, 72); SET(60, 12); send("change no routine", 2, device, &one, 256, 0);
    fill(0); SET(56, 7); SET(60, 80); SET(64, 4); send("item no routine", 3, device, &one, 256, 0);
    fill(0); SET(56, 9); SET(60, 72); SET(64, 3); send("method no routine", 9, device, &one, 256, 0);
    for (minor = 4; minor <= 7; ++minor) { fill(0); send("control no routine", minor, device, &one, 64, 0); }
    context.SetWmiDataBlock = setBlock;
    context.SetWmiDataItem = setItem;
    context.ExecuteWmiMethod = method;
    context.WmiFunctionControl = control;
    finishWith = STATUS_SUCCESS;
    fill(0); SET(56, 72); SET(60, 12); send("change", 2, device, &one, 256, 18);
    fill(0); SET(56, 7); SET(60, 80); SET(64, 4); send("item", 3, device, &one, 256, 18);
    usedBytes = 6;
    fill(0); SET(56, 9); SET(60, 72); SET(64, 3); send("method", 9, device, &one, 256, 18);
    finishWith = STATUS_BUFFER_TOO_SMALL;
    usedBytes = 400;
    fill(0); SET(56, 9); SET(60, 72); SET(64, 3); send("method small", 9, device, &one, 256, 18);
    finishWith = STATUS_SUCCESS;
    for (minor = 4; minor <= 7; ++minor) { fill(0); send("control", minor, device, &one, 64, 0); }

    fill(0xee); send("reginfo", 8, device, NULL, 256, 26);
    fill(0xee); send("reginfo small", 8, device, NULL, 16, 6);
    fill(0xee); send("reginfo tiny", 8, device, NULL, 2, 2);
    regStatus = STATUS_UNSUCCESSFUL;
    fill(0xee); send("reginfo fails", 8, device, NULL, 256, 2);
    put("\nWMIT: done\n");
    IoDeleteDevice(device);
    return STATUS_SUCCESS;
}
