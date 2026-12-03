/* Guest QA for the WDMHOST helper devices, design record 0046.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../host/hmsihlpr.h"
#include "wkmsiq.h"

typedef PVOID (NTAPI *FIND_ROUTINE)(PUNICODE_STRING);
typedef union {
    WK_MSIHLPR_QUERY Query;
    WK_MSIHLPR_REPLY Reply;
} MSI_BUFFER;
typedef struct {
    WK_RDCHLPR_CALLER Caller;
    WK_RDCHLPR_REPLY Reply;
} RDC_BUFFER;
typedef struct {
    ULONG Checks, Failures;
} RESULTS;

static VOID check(RESULTS *results, const char *name, int pass, ULONG_PTR actual)
{
    ++results->Checks;
    if (pass) DbgPrint("WKMSIQ: PASS %s\n", name);
    else {
        ++results->Failures;
        DbgPrint("WKMSIQ: FAIL %s actual=0x%08lx\n", name, (ULONG)actual);
    }
}

static VOID equal(RESULTS *results, const char *name, ULONG_PTR actual, ULONG_PTR expected)
{
    check(results, name, actual == expected, actual);
}

#define CHECK(results, name, value, expected) \
    equal(results, name, (ULONG_PTR)(value), (ULONG_PTR)(expected))

static NTSTATUS NTAPI queryDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* W2K DDK NTDDK.H: use the next stack location and keep ownership via the
 * completion routine. Both buffers and the event stay on the kernel stack
 * until completion. Only the call itself runs at the requested IRQL. */
static NTSTATUS query(PDEVICE_OBJECT device, PFILE_OBJECT file, BOOLEAN rdc,
    PVOID buffer, ULONG input, ULONG output, BOOLEAN dispatch, ULONG_PTR *bytes)
{
    PIRP irp = IoAllocateIrp(device->StackSize, FALSE);
    PIO_STACK_LOCATION stack;
    KEVENT done;
    KIRQL old = PASSIVE_LEVEL;
    NTSTATUS callStatus, status;

    *bytes = 0;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->RequestorMode = KernelMode;
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack->FileObject = file;
    stack->Parameters.DeviceIoControl.IoControlCode =
        rdc ? WK_RDCHLPR_IOCTL_QUERY : WK_MSIHLPR_IOCTL_QUERY;
    stack->Parameters.DeviceIoControl.InputBufferLength = input;
    stack->Parameters.DeviceIoControl.OutputBufferLength = output;
    if (rdc) stack->Parameters.DeviceIoControl.Type3InputBuffer = buffer;
    else {
        /* A caller-allocated IRP uses a caller-owned buffered-I/O buffer. */
        irp->AssociatedIrp.SystemBuffer = buffer;
        irp->Flags = IRP_BUFFERED_IO;
    }

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, queryDone, &done, TRUE, TRUE, TRUE);
    if (dispatch) KeRaiseIrql(DISPATCH_LEVEL, &old);
    callStatus = IoCallDriver(device, irp);
    if (dispatch) KeLowerIrql(old);
    KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = irp->IoStatus.Status;
    *bytes = irp->IoStatus.Information;
    IoFreeIrp(irp);
    if (dispatch && callStatus == STATUS_PENDING && NT_SUCCESS(status))
        return STATUS_PENDING;
    return status;
}

static FIND_ROUTINE msiReply(RESULTS *results, const MSI_BUFFER *buffer, ULONG_PTR bytes)
{
    const WK_MSIHLPR_REPLY *reply = &buffer->Reply;
    CHECK(results, "msi.bytes", bytes, sizeof(*reply));
    CHECK(results, "msi.size", reply->Size, sizeof(*reply));
    CHECK(results, "msi.magic", reply->Magic, WK_MSIHLPR_MAGIC);
    CHECK(results, "msi.version", reply->Version, WK_MSIHLPR_VERSION);
    CHECK(results, "msi.reserved", reply->Reserved, 0);
    check(results, "msi.find", reply->FindRoutine != NULL, 0);
    return (FIND_ROUTINE)reply->FindRoutine;
}

static FIND_ROUTINE rdcReply(RESULTS *results, const RDC_BUFFER *buffer, ULONG_PTR bytes)
{
    const WK_RDCHLPR_REPLY *reply = &buffer->Reply;
    CHECK(results, "rdc.bytes", bytes, WK_RDCHLPR_V21_SIZE);
    CHECK(results, "rdc.size", buffer->Caller.Size, WK_RDCHLPR_V21_SIZE);
    CHECK(results, "rdc.magic", reply->Magic, WK_RDCHLPR_MAGIC);
    CHECK(results, "rdc.major", reply->HelperMajor, 2);
    CHECK(results, "rdc.minor", reply->HelperMinor, 1);
    CHECK(results, "rdc.version", reply->HelperVersion, WK_RDCHLPR_VERSION);
    CHECK(results, "rdc.returned", reply->Returned, WK_RDCHLPR_V21_SIZE);
    CHECK(results, "rdc.services", reply->Services, WK_RDCHLPR_SVC_ROUTINE);
    CHECK(results, "rdc.flags", reply->Flags, 0);
    CHECK(results, "rdc.connect", reply->ConnectEx, 0);
    CHECK(results, "rdc.disconnect", reply->DisconnectEx, 0);
    CHECK(results, "rdc.timer", reply->SetTimerResolution, 0);
    check(results, "rdc.find", reply->FindRoutine != 0, 0);
    return (FIND_ROUTINE)(ULONG_PTR)reply->FindRoutine;
}

static VOID initMsi(MSI_BUFFER *buffer)
{
    buffer->Query.Size = sizeof(buffer->Query);
    buffer->Query.Magic = WK_MSIHLPR_MAGIC;
    buffer->Query.Version = WK_MSIHLPR_VERSION;
    buffer->Query.Reserved = 0;
    buffer->Reply.FindRoutine = NULL;
}

static VOID initRdc(RDC_BUFFER *buffer, ULONG size)
{
    RtlFillMemory(buffer, sizeof(*buffer), 0xA5);
    buffer->Caller.Size = size;
    buffer->Caller.CallerMajor = 2;
    buffer->Caller.CallerMinor = (USHORT)(size == WK_RDCHLPR_V21_SIZE);
    buffer->Caller.CallerVersion = size == WK_RDCHLPR_V21_SIZE ? WK_RDCHLPR_VERSION : 0x02000000U;
    buffer->Caller.CallerWants = WK_RDCHLPR_SVC_ROUTINE;
}

static FIND_ROUTINE probeDevice(RESULTS *results, BOOLEAN rdc)
{
    MSI_BUFFER msi;
    RDC_BUFFER block;
    PFILE_OBJECT file;
    PDEVICE_OBJECT device;
    UNICODE_STRING name;
    NTSTATUS status;
    ULONG_PTR bytes;
    FIND_ROUTINE find = NULL;

    RtlInitUnicodeString(&name, rdc ? WK_RDCHLPR_DEVICE_NAME : WK_MSIHLPR_DEVICE_NAME);
    status = IoGetDeviceObjectPointer(&name, FILE_READ_ATTRIBUTES, &file, &device);
    CHECK(results, rdc ? "rdc.open" : "msi.open", status, STATUS_SUCCESS);
    if (!NT_SUCCESS(status)) return NULL;

    if (rdc) {
        initRdc(&block, WK_RDCHLPR_V21_SIZE);
        status = query(device, file, TRUE, &block, sizeof(block), sizeof(block), FALSE, &bytes);
    } else {
        initMsi(&msi);
        status = query(device, file, FALSE, &msi, sizeof(msi.Query), sizeof(msi), FALSE, &bytes);
    }

    if (status == WK_MSIQ_COLLISION_STATUS && bytes == 0) {
        check(results, rdc ? "rdc.collision-owner" : "msi.collision-owner", TRUE, 0);
    } else {
        CHECK(results, rdc ? "rdc.query" : "msi.query", status, STATUS_SUCCESS);
        if (status == STATUS_SUCCESS && rdc) {
            find = rdcReply(results, &block, bytes);
            initRdc(&block, WK_RDCHLPR_V20_SIZE);
            status = query(device, file, TRUE, &block, WK_RDCHLPR_V20_SIZE,
                WK_RDCHLPR_V20_SIZE, FALSE, &bytes);
            CHECK(results, "rdc.v20.query", status, STATUS_SUCCESS);
            CHECK(results, "rdc.v20.bytes", bytes, WK_RDCHLPR_V20_SIZE);
            CHECK(results, "rdc.v20.returned", block.Reply.Returned, WK_RDCHLPR_V20_SIZE);
            CHECK(results, "rdc.v20.services", block.Reply.Services, 0);
            CHECK(results, "rdc.v20.tail", block.Reply.FindRoutine, 0xA5A5A5A5U);
            initRdc(&block, WK_RDCHLPR_V21_SIZE);
            status = query(device, file, TRUE, &block, sizeof(block), sizeof(block), TRUE, &bytes);
            check(results, "rdc.query-dispatch", status == STATUS_SUCCESS && bytes == sizeof(block) &&
                find && (ULONG_PTR)find == block.Reply.FindRoutine, status);
        } else if (status == STATUS_SUCCESS) {
            find = msiReply(results, &msi, bytes);
            initMsi(&msi);
            status = query(device, file, FALSE, &msi, sizeof(msi.Query), sizeof(msi), TRUE, &bytes);
            check(results, "msi.query-dispatch", status == STATUS_SUCCESS && bytes == sizeof(msi) &&
                find && (PVOID)find == msi.Reply.FindRoutine, status);
        }
    }
    ObDereferenceObject(file);
    return find;
}

static VOID lookup(RESULTS *results, FIND_ROUTINE find, const char *label,
    PCWSTR text, PVOID expected)
{
    UNICODE_STRING name;
    PVOID actual;
    RtlInitUnicodeString(&name, text);
    actual = find(&name);
    CHECK(results, label, actual, expected);
}

static VOID probeLookup(RESULTS *results, FIND_ROUTINE find)
{
    /* Malformed names would alias IoCreateDevice if the provider rounded
     * down the length or cast the UTF-16 code units to bytes. */
    WCHAR odd[] = L"IoCreateDevice";
    WCHAR nonAscii[] = L"\x0149" L"oCreateDevice";
    WCHAR longName[] =
        L"XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX";
    UNICODE_STRING name;
    PVOID actual;
    KIRQL old;

    lookup(results, find, "lookup.unknown", L"WkMsiqUnknownRoutine", NULL);
    lookup(results, find, "lookup.empty", L"", NULL);
    RtlInitUnicodeString(&name, odd);
    ++name.Length;
    actual = find(&name);
    CHECK(results, "lookup.odd", actual, NULL);
    lookup(results, find, "lookup.non-ascii", nonAscii, NULL);
    lookup(results, find, "lookup.long", longName, NULL);

    RtlInitUnicodeString(&name, L"IoCreateDevice");
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    actual = find(&name);
    KeLowerIrql(old);
    CHECK(results, "lookup.dispatch", actual, NULL);
    lookup(results, find, "lookup.passive", L"IoCreateDevice", (PVOID)IoCreateDevice);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    RESULTS results = { 0, 0 };
    FIND_ROUTINE msi, rdc;

    (void)driver;
    (void)path;
    msi = probeDevice(&results, FALSE);
    rdc = probeDevice(&results, TRUE);
    if (msi && rdc) CHECK(&results, "lookup.same-pointer", rdc, msi);
    check(&results, "lookup.available", msi || rdc, 0);
    if (msi) {
        lookup(&results, msi, "msi.hosted-after-close", L"IoCreateDevice", (PVOID)IoCreateDevice);
        lookup(&results, msi, "msi.kernel-after-close", L"RtlInitUnicodeString", (PVOID)RtlInitUnicodeString);
    }
    if (rdc) {
        lookup(&results, rdc, "rdc.hosted-after-close", L"IoCreateDevice", (PVOID)IoCreateDevice);
        lookup(&results, rdc, "rdc.kernel-after-close", L"RtlInitUnicodeString", (PVOID)RtlInitUnicodeString);
    }
    if (msi || rdc) probeLookup(&results, msi ? msi : rdc);

    DbgPrint("WKMSIQ: RESULT checks=%lu failures=%lu\n", results.Checks, results.Failures);
    return results.Failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
