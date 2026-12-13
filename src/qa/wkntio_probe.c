/* Hosted NT I/O contract probe, design record 0090.
 * The Windows 2000 DDK's ntddk.h supplies the PnP, resource and I/O
 * declarations. Expected results follow the corresponding WDK DDI pages.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

int __cdecl sprintf(char *buffer, const char *format, ...);

typedef NTSTATUS (NTAPI *CREATE_FILE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
    PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *WRITE_FILE)(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID,
    PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
typedef NTSTATUS (NTAPI *DEVICE_CONTROL)(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID,
    PIO_STATUS_BLOCK, ULONG, PVOID, ULONG, PVOID, ULONG);
/* These two declarations follow the XP DDK's wdm.h. Resolve optional host
 * services at run time so an unavailable adapter can be reported. */
typedef VOID (NTAPI *LOCK_PROCESS)(PMDL, PEPROCESS, KPROCESSOR_MODE, LOCK_OPERATION);
typedef NTSTATUS (NTAPI *REQUEST_SHUTDOWN)(PVOID *);

typedef struct PROBE {
    PDEVICE_OBJECT Pdo;
    PDEVICE_OBJECT Lower;
    PEPROCESS Origin;
    KEVENT StateQueried;
    BOOLEAN Started;
    BOOLEAN Invalidated;
} PROBE;

static const GUID interfaceClass = {
    0x9a67e541, 0x44c5, 0x472e, { 0x8d, 0x1b, 0x4f, 0x7b, 0x51, 0xf3, 0x7d, 0x6c }
};
static CREATE_FILE createFile;
static WRITE_FILE writeFile;
static BOOLEAN began;
static ULONG passes, failures, skips;

static PVOID routine(PCWSTR text)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, text);
    return MmGetSystemRoutineAddress(&name);
}

static NTSTATUS openLog(PHANDLE file, ULONG disposition)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    RtlInitUnicodeString(&path, L"\\SystemRoot\\NTIO.TXT");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return createFile(file, FILE_APPEND_DATA | FILE_WRITE_DATA | SYNCHRONIZE,
        &attributes, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
        disposition, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
}

static VOID emit(PCHAR line, ULONG length)
{
    HANDLE file;
    NTSTATUS status;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER end;
    DbgPrint("%s", line);
    if (!createFile || !writeFile) return;
    status = openLog(&file, FILE_OPEN);
    if (NT_SUCCESS(status)) {
        end.HighPart = -1;
        end.LowPart = FILE_WRITE_TO_END_OF_FILE;
        status = writeFile(file, NULL, NULL, NULL, &io, line, length, &end, NULL);
        ZwClose(file);
        if (NT_SUCCESS(status) && io.Information != length) status = STATUS_UNSUCCESSFUL;
    }
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKNTIO: file log write failed %08lx\n", (ULONG)status);
        createFile = NULL;
    }
}

static VOID check(PCSTR name, PCSTR test, NTSTATUS got, NTSTATUS expected)
{
    CHAR line[128];
    int length;
    if (got == expected) {
        ++passes;
        length = sprintf(line, "NTIO: %s %s PASS\n", name, test);
    } else {
        ++failures;
        length = sprintf(line, "NTIO: %s %s FAIL %08lx expected %08lx\n",
            name, test, (ULONG)got, (ULONG)expected);
    }
    emit(line, (ULONG)length);
}

static VOID done(VOID)
{
    CHAR line[64];
    int length = sprintf(line, "NTIO: DONE %lu %lu %lu\n", passes, failures, skips);
    emit(line, (ULONG)length);
}

static VOID skip(PCSTR name, PCSTR test, PCSTR reason)
{
    CHAR line[192];
    int length = sprintf(line, "NTIO: %s %s SKIP %s\n", name, test, reason);
    ++skips;
    emit(line, (ULONG)length);
}

static VOID testInterface(PDEVICE_OBJECT pdo)
{
    UNICODE_STRING first = {0}, second = {0}, reference, named = {0}, repeat = {0};
    NTSTATUS a, b, same;

    a = IoRegisterDeviceInterface(pdo, &interfaceClass, NULL, &first);
    b = IoRegisterDeviceInterface(pdo, &interfaceClass, NULL, &second);
    /* A previous boot can already have registered this device instance. */
    check("IoRegisterDeviceInterface", "first",
        a == STATUS_OBJECT_NAME_EXISTS ? STATUS_SUCCESS : a, STATUS_SUCCESS);
    check("IoRegisterDeviceInterface", "repeat", b, STATUS_OBJECT_NAME_EXISTS);
    same = first.Buffer && first.Length && second.Buffer &&
        RtlEqualUnicodeString(&first, &second, FALSE) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    check("IoRegisterDeviceInterface", "same-link", same, STATUS_SUCCESS);

    if (NT_SUCCESS(a) && first.Buffer && first.Length) {
        check("IoSetDeviceInterfaceState", "enable",
            IoSetDeviceInterfaceState(&first, TRUE), STATUS_SUCCESS);
        check("IoSetDeviceInterfaceState", "enable-again",
            IoSetDeviceInterfaceState(&first, TRUE), STATUS_OBJECT_NAME_EXISTS);
        check("IoSetDeviceInterfaceState", "disable",
            IoSetDeviceInterfaceState(&first, FALSE), STATUS_SUCCESS);
        check("IoSetDeviceInterfaceState", "disable-again",
            IoSetDeviceInterfaceState(&first, FALSE), STATUS_OBJECT_NAME_NOT_FOUND);
    } else {
        check("IoSetDeviceInterfaceState", "registered-link", STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    }
    RtlInitUnicodeString(&reference, L"NtIoProbe");
    a = IoRegisterDeviceInterface(pdo, &interfaceClass, &reference, &named);
    b = IoRegisterDeviceInterface(pdo, &interfaceClass, &reference, &repeat);
    check("IoRegisterDeviceInterface", "named",
        a == STATUS_OBJECT_NAME_EXISTS ? STATUS_SUCCESS : a, STATUS_SUCCESS);
    check("IoRegisterDeviceInterface", "named-repeat", b, STATUS_OBJECT_NAME_EXISTS);
    same = named.Buffer && named.Length && repeat.Buffer && first.Buffer &&
        RtlEqualUnicodeString(&named, &repeat, FALSE) &&
        !RtlEqualUnicodeString(&named, &first, FALSE) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    check("IoRegisterDeviceInterface", "named-link", same, STATUS_SUCCESS);
    if (repeat.Buffer && repeat.Buffer != named.Buffer) RtlFreeUnicodeString(&repeat);
    if (named.Buffer) RtlFreeUnicodeString(&named);
    if (second.Buffer && second.Buffer != first.Buffer) RtlFreeUnicodeString(&second);
    if (first.Buffer) RtlFreeUnicodeString(&first);
}

static PCM_PARTIAL_RESOURCE_DESCRIPTOR exclusiveInterrupt(PCM_RESOURCE_LIST list)
{
    PCM_FULL_RESOURCE_DESCRIPTOR full;
    ULONG i;
    if (!list) return NULL;
    full = list->List;
    for (i = 0; i < list->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = full->PartialResourceList.PartialDescriptors;
        ULONG j, extra = 0;
        for (j = 0; j < full->PartialResourceList.Count; ++j, ++desc) {
            if (desc->Type == CmResourceTypeInterrupt &&
                (desc->ShareDisposition == CmResourceShareDeviceExclusive ||
                 desc->ShareDisposition == CmResourceShareDriverExclusive)) return desc;
            if (desc->Type == CmResourceTypeDeviceSpecific) extra = desc->u.DeviceSpecificData.DataSize;
        }
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)((PUCHAR)desc + extra);
    }
    return NULL;
}

static BOOLEAN NTAPI quietIsr(PKINTERRUPT interrupt, PVOID context)
{
    (void)interrupt;
    (void)context;
    return FALSE;
}

static NTSTATUS connect(PCM_PARTIAL_RESOURCE_DESCRIPTOR desc, PKINTERRUPT *interrupt)
{
    KIRQL level = (KIRQL)desc->u.Interrupt.Level;
    return IoConnectInterrupt(interrupt, quietIsr, NULL, NULL, desc->u.Interrupt.Vector,
        level, level, desc->Flags & CM_RESOURCE_INTERRUPT_LATCHED ? Latched : LevelSensitive,
        FALSE, desc->u.Interrupt.Affinity, FALSE);
}

static VOID testInterrupt(PCM_RESOURCE_LIST resources)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = exclusiveInterrupt(resources);
    PKINTERRUPT interrupt = NULL;
    NTSTATUS status;
    if (!desc) {
        skip("IoDisconnectInterrupt", "vector-released", "no exclusive interrupt resource");
        return;
    }

    /* Leave the test device's interrupt source disabled. Reconnecting the
     * exclusive vector demonstrates that disconnect released the line. */
    status = connect(desc, &interrupt);
    if (NT_SUCCESS(status) && !interrupt) status = STATUS_UNSUCCESSFUL;
    check("IoConnectInterrupt", "exclusive", status, STATUS_SUCCESS);
    if (!NT_SUCCESS(status)) {
        check("IoDisconnectInterrupt", "connected-object", status, STATUS_SUCCESS);
        return;
    }
    IoDisconnectInterrupt(interrupt);
    interrupt = NULL;
    status = connect(desc, &interrupt);
    if (NT_SUCCESS(status) && !interrupt) status = STATUS_UNSUCCESSFUL;
    if (NT_SUCCESS(status)) IoDisconnectInterrupt(interrupt);
    check("IoDisconnectInterrupt", "vector-released", status, STATUS_SUCCESS);
}

static VOID testStack(PDRIVER_OBJECT driver, BOOLEAN deferred)
{
    PDEVICE_OBJECT before = driver->DeviceObject, lower, upper, attached;
    NTSTATUS status;
    BOOLEAN linked, cleared;

    /* A private stack can exercise the delete handoff without removing the
     * PCI PDO or detaching the FDO which must receive the state query. */
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &lower);
    if (!NT_SUCCESS(status)) {
        check("IoAttachDeviceToDeviceStack", "create-lower", status, STATUS_SUCCESS);
        return;
    }
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &upper);
    if (!NT_SUCCESS(status)) {
        IoDeleteDevice(lower);
        check("IoAttachDeviceToDeviceStack", "create-upper", status, STATUS_SUCCESS);
        return;
    }
    lower->AlignmentRequirement = FILE_LONG_ALIGNMENT;
    lower->Flags &= ~DO_DEVICE_INITIALIZING;
    attached = IoAttachDeviceToDeviceStack(upper, lower);
    linked = lower->AttachedDevice == upper;
    check("IoAttachDeviceToDeviceStack", deferred ? "deferred-stack" : "private-stack",
        attached == lower && linked && upper->StackSize == lower->StackSize + 1 &&
        upper->AlignmentRequirement == lower->AlignmentRequirement ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL,
        STATUS_SUCCESS);

    cleared = lower->AttachedDevice == NULL;
    if (linked) {
        /* Keep the lower object readable until we have checked its forward
         * link. Release the pin before checking the driver's device list. */
        status = ObReferenceObjectByPointer(lower, 0, NULL, KernelMode);
        if (!NT_SUCCESS(status)) {
            check("IoDetachDevice", "reference-lower", status, STATUS_SUCCESS);
            deferred = FALSE;
        }
        if (deferred) IoDeleteDevice(lower);
        IoDetachDevice(lower);
        cleared = lower->AttachedDevice == NULL;
        if (NT_SUCCESS(status)) ObDereferenceObject(lower);
    }
    check("IoDetachDevice", deferred ? "deferred-link-cleared" : "lower-link-cleared",
        linked && cleared ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    if (cleared) {
        IoDeleteDevice(upper);
        if (!deferred || !linked) IoDeleteDevice(lower);
    }
    check("IoDeleteDevice", deferred ? "deferred-delete" : "after-detach",
        driver->DeviceObject == before ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
}

/* The free routine has no return value. Use the host's control log to
 * observe its refusal, without reading memory that might have been freed. */
#define HOST_LOG_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
static CHAR hostLog[16384];

static ULONG findText(PCSTR text, ULONG length, PCSTR needle, ULONG bytes)
{
    ULONG i;
    for (i = 0; i + bytes <= length; ++i)
        if (RtlCompareMemory(text + i, needle, bytes) == bytes) return i;
    return length;
}

static VOID cacheFree(HANDLE log, DEVICE_CONTROL control, PVOID base, SIZE_T bytes,
    MEMORY_CACHING_TYPE cache, PCSTR test, BOOLEAN reject)
{
    static const CHAR name[] = "MmFreeContiguousMemorySpecifyCache";
    CHAR marker[64], refusal[96];
    ULONG markerLength, refusalLength, start, length;
    IO_STATUS_BLOCK io;
    NTSTATUS status;

    markerLength = (ULONG)sprintf(marker, "WKNTIO: free %s begin", test);
    refusalLength = (ULONG)sprintf(refusal, "host: contiguous free of %08lx refused:", (ULONG)base);
    DbgPrint("%s\n", marker);
    MmFreeContiguousMemorySpecifyCache(base, bytes, cache);
    if (!log) {
        skip(name, test, "host refusal log unavailable");
        return;
    }
    status = control(log, NULL, NULL, NULL, &io, HOST_LOG_IOCTL,
        NULL, 0, hostLog, sizeof(hostLog));
    if (status == STATUS_SUCCESS && io.Information <= sizeof(hostLog)) {
        length = io.Information;
        start = findText(hostLog, length, marker, markerLength);
        if (start < length) {
            BOOLEAN refused = findText(hostLog + start, length - start, refusal, refusalLength) < length - start;
            check(name, test, refused == reject ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
            return;
        }
    }
    skip(name, test, "could not read marked host log");
}

static PVOID allocateContiguous(SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    PHYSICAL_ADDRESS lowest, highest, boundary;
    lowest.QuadPart = boundary.QuadPart = 0;
    highest.QuadPart = 0xffffffffUL;
    return MmAllocateContiguousMemorySpecifyCache(bytes, lowest, highest, boundary, cache);
}

static VOID testContiguous(VOID)
{
    static const struct {
        SIZE_T Size;
        PCSTR Cached;
        PCSTR NonCached;
    } cases[] = {
        { PAGE_SIZE, "cached-1-page", "noncached-1-page" },
        { 3 * PAGE_SIZE, "cached-3-pages", "noncached-3-pages" },
        { PAGE_SIZE + 17, "cached-unaligned-size", "noncached-unaligned-size" }
    };
    static const CHAR allocName[] = "MmAllocateContiguousMemorySpecifyCache";
    static const CHAR freeName[] = "MmFreeContiguousMemorySpecifyCache";
    CREATE_FILE open = (CREATE_FILE)routine(L"ZwCreateFile");
    DEVICE_CONTROL control = (DEVICE_CONTROL)routine(L"ZwDeviceIoControlFile");
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES attributes;
    IO_STATUS_BLOCK io;
    HANDLE log = NULL;
    ULONG i;
    PVOID base;

    if (open && control) {
        RtlInitUnicodeString(&path, L"\\Device\\WdmHost");
        InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (!NT_SUCCESS(open(&log, SYNCHRONIZE, &attributes, &io, NULL, 0,
            FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) log = NULL;
    }

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        base = allocateContiguous(cases[i].Size, MmNonCached);
        if (base) {
            check(allocName, cases[i].NonCached, STATUS_SUCCESS, STATUS_SUCCESS);
            cacheFree(log, control, base, cases[i].Size, MmNonCached, cases[i].NonCached, FALSE);
        } else {
            skip(allocName, cases[i].NonCached, "host did not supply a noncached block");
            skip(freeName, cases[i].NonCached, "no noncached block");
        }
        base = allocateContiguous(cases[i].Size, MmCached);
        check(allocName, cases[i].Cached, base ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
        if (base) cacheFree(log, control, base, cases[i].Size, MmCached, cases[i].Cached, FALSE);
        else skip(freeName, cases[i].Cached, "no cached block");
    }

    /* Use different page counts: the tracked owner matches rounded sizes.
     * The cache type of the free is not compared: XP's routine ignores it
     * and the host restores the block's own. The host's tracked free also
     * refuses a base that has already been freed. */
    base = allocateContiguous(PAGE_SIZE, MmCached);
    if (base) {
        cacheFree(log, control, base, 2 * PAGE_SIZE, MmCached, "wrong-size", TRUE);
        cacheFree(log, control, base, PAGE_SIZE, MmCached, "after-wrong-size", FALSE);
    } else skip(freeName, "wrong-size", "no cached block");
    base = allocateContiguous(PAGE_SIZE, MmCached);
    if (base) {
        cacheFree(log, control, base, PAGE_SIZE, MmNonCached, "other-cache", FALSE);
        cacheFree(log, control, base, PAGE_SIZE, MmCached, "after-other-cache", TRUE);
    } else skip(freeName, "other-cache", "no cached block");
    if (log) ZwClose(log);
}

static VOID testProcessLock(PEPROCESS process, PCSTR test)
{
    static const CHAR name[] = "MmProbeAndLockProcessPages";
    LOCK_PROCESS lock = (LOCK_PROCESS)routine(L"MmProbeAndLockProcessPages");
    PEPROCESS before = PsGetCurrentProcess();
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    PVOID buffer;
    PMDL mdl;

    if (!lock || !process) {
        skip(name, test, !lock ? "host lock adapter unavailable" : "no distinct process context");
        return;
    }
    buffer = ExAllocatePool(PagedPool, PAGE_SIZE);
    if (buffer) {
        mdl = IoAllocateMdl(buffer, PAGE_SIZE, FALSE, FALSE, NULL);
        if (mdl) {
            /* The hosted compiler handler set is supplied on NT 3.1 too.
             * Probe a valid kernel range and catch an unexpected raise. */
            __try {
                lock(mdl, process, KernelMode, IoReadAccess);
                status = (mdl->MdlFlags & MDL_PAGES_LOCKED) && PsGetCurrentProcess() == before ?
                    STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                status = GetExceptionCode();
            }
            if (mdl->MdlFlags & MDL_PAGES_LOCKED) {
                MmUnlockPages(mdl);
                if (mdl->MdlFlags & MDL_PAGES_LOCKED) status = STATUS_UNSUCCESSFUL;
            }
            IoFreeMdl(mdl);
        }
        ExFreePool(buffer);
    }
    check(name, test, status, STATUS_SUCCESS);
}

static VOID testShutdown(VOID)
{
    static const CHAR name[] = "PoRequestShutdownEvent";
    REQUEST_SHUTDOWN request = (REQUEST_SHUTDOWN)routine(L"PoRequestShutdownEvent");
    PVOID event = NULL;
    NTSTATUS status;

    if (!request) {
        skip(name, "register-thread", "host shutdown service unavailable");
        return;
    }
    /* The XP entry point registers the calling thread and returns the
     * shared event. This disposable thread exits without waiting on it. */
    status = request(&event);
    check(name, "register-thread", status, STATUS_SUCCESS);
    if (status != STATUS_SUCCESS || !event) {
        check(name, "event-returned", STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
        return;
    }
    __try {
        status = KeReadStateEvent(event) ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        status = GetExceptionCode();
    }
    check(name, "event-unsignaled", status, STATUS_SUCCESS);
}

static void testB4Reports(PDEVICE_OBJECT pdo);

static VOID testEmptyPciSlot(VOID)
{
    static const ULONG offsets[] = { 0, 1, 2, 4 };
    static const ULONG counts[] = { 2, 1, 0, 0 };
    static const PCSTR tests[] = { "empty-offset-0", "empty-offset-1", "empty-offset-2", "empty-offset-4" };
    static const CHAR name[] = "HalGetBusDataByOffset";
    UCHAR buffer[4];
    PCI_SLOT_NUMBER slot;
    ULONG device, i, j, got;
    BOOLEAN matched;

    for (device = 0; device < 32; ++device) {
        slot.u.AsULONG = 0;
        slot.u.bits.DeviceNumber = device;
        RtlFillMemory(buffer, sizeof(buffer), 0x55);
        got = HalGetBusDataByOffset(PCIConfiguration, 0, slot.u.AsULONG, buffer, 0, sizeof(buffer));
        if (got == 2 && buffer[0] == 0xff && buffer[1] == 0xff) break;
    }
    if (device == 32) {
        skip(name, "empty-offset", "no empty slot reported on PCI bus zero");
        return;
    }
    for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        RtlFillMemory(buffer, sizeof(buffer), 0x55);
        got = HalGetBusDataByOffset(PCIConfiguration, 0, slot.u.AsULONG, buffer, offsets[i], sizeof(buffer));
        matched = got == counts[i];
        for (j = 0; j < sizeof(buffer); ++j)
            if (buffer[j] != (j < counts[i] ? 0xff : 0x55)) matched = FALSE;
        check(name, tests[i], matched ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    }
}

static VOID NTAPI waitForState(PVOID context)
{
    PDEVICE_OBJECT device = context;
    PROBE *probe = device->DeviceExtension;
    LARGE_INTEGER timeout;
    NTSTATUS status;
    timeout.QuadPart = -100000000; /* 10 seconds in 100 ns units. */
    status = KeWaitForSingleObject(&probe->StateQueried, Executive, KernelMode, FALSE, &timeout);
    check("IoInvalidateDeviceState", "query-after-invalidate", status, STATUS_SUCCESS);
    testProcessLock(probe->Origin == PsGetCurrentProcess() ? NULL : probe->Origin, "other-process");
    if (probe->Origin) ObDereferenceObject(probe->Origin);
    testB4Reports(probe->Pdo);
    testShutdown();
    done();
    ObDereferenceObject(device);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID testState(PDEVICE_OBJECT device)
{
    PROBE *probe = device->DeviceExtension;
    HANDLE thread;
    NTSTATUS status = ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    if (NT_SUCCESS(status)) {
        probe->Origin = PsGetCurrentProcess();
        if (!NT_SUCCESS(ObReferenceObjectByPointer(probe->Origin, 0, NULL, KernelMode)))
            probe->Origin = NULL;
        status = PsCreateSystemThread(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, waitForState, device);
        if (NT_SUCCESS(status)) {
            ZwClose(thread);
            return;
        }
        if (probe->Origin) ObDereferenceObject(probe->Origin);
        ObDereferenceObject(device);
    }
    check("IoInvalidateDeviceState", "start-waiter", status, STATUS_SUCCESS);
    skip("MmProbeAndLockProcessPages", "other-process", "system thread unavailable");
    skip("PoRequestShutdownEvent", "register-thread", "system thread unavailable");
    done();
}

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

typedef struct {
    KEVENT Done;
    PDEVICE_OBJECT Target;
    NTSTATUS Status;
} POWER_RESULT;

typedef struct {
    KSPIN_LOCK Lock;
    KEVENT FirstArrived;
    PIRP First;
    PIRP Held;
} POWER_GATE;

static POWER_RESULT pdoPowerResults[2], gatePowerResults[2][2];
static PDEVICE_OBJECT gateDevices[2];
static POWER_GATE gates[2];

static NTSTATUS NTAPI powerDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    POWER_RESULT *result = context;
    (void)device;
    result->Status = irp->IoStatus.Status;
    IoFreeIrp(irp);
    ObDereferenceObject(result->Target);
    KeSetEvent(&result->Done, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static PIRP newPowerIrp(PDEVICE_OBJECT target, UCHAR minor, POWER_RESULT *result)
{
    PIO_STACK_LOCATION stack;
    PIRP irp = IoAllocateIrp((CCHAR)(target->StackSize + 1), FALSE);
    if (!irp) return NULL;
    if (!NT_SUCCESS(ObReferenceObjectByPointer(target, 0, NULL, KernelMode))) {
        IoFreeIrp(irp);
        return NULL;
    }
    result->Target = target;
    KeInitializeEvent(&result->Done, NotificationEvent, FALSE);
    IoSetNextIrpStackLocation(irp);
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_POWER;
    stack->MinorFunction = minor;
    stack->Parameters.Power.Type = DevicePowerState;
    stack->Parameters.Power.State.DeviceState = PowerDeviceD0;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IoSetCompletionRoutine(irp, powerDone, result, TRUE, TRUE, TRUE);
    return irp;
}

static NTSTATUS waitForEvent(PKEVENT event, LONG ticks)
{
    LARGE_INTEGER timeout;
    timeout.QuadPart = -ticks;
    return KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &timeout);
}

static NTSTATUS powerResult(POWER_RESULT *result)
{
    NTSTATUS status = waitForEvent(&result->Done, 20000000);
    return status == STATUS_SUCCESS ? result->Status : status;
}

static VOID completePower(PIRP irp)
{
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS gatePower(POWER_GATE *gate, PIRP irp)
{
    KIRQL old;
    BOOLEAN hold;
    KeAcquireSpinLock(&gate->Lock, &old);
    hold = gate->First == irp;
    if (hold) {
        IoMarkIrpPending(irp);
        gate->Held = irp;
    }
    KeReleaseSpinLock(&gate->Lock, old);
    if (hold) {
        KeSetEvent(&gate->FirstArrived, IO_NO_INCREMENT, FALSE);
        return STATUS_PENDING;
    }
    PoStartNextPowerIrp(irp);
    completePower(irp);
    return STATUS_SUCCESS;
}

static VOID testPower(PDEVICE_OBJECT fdo, ULONG index, UCHAR minor, PCSTR test)
{
    PROBE *probe = fdo->DeviceExtension;
    PDEVICE_OBJECT pdo = probe->Lower, target;
    POWER_GATE *gate = &gates[index];
    POWER_RESULT *pair = gatePowerResults[index];
    PIRP first, second, held;
    NTSTATUS status, arrival, send, next, a, b;
    BOOLEAN queued;
    KIRQL old;

    /* The hosted PCI PDO completes QUERY_POWER and SET_POWER synchronously.
     * Verify forwarding there. Its dispatch cannot hold the overlap open. */
    first = newPowerIrp(pdo, minor, &pdoPowerResults[index]);
    status = STATUS_INSUFFICIENT_RESOURCES;
    if (first) {
        PoCallDriver(pdo, first);
        status = powerResult(&pdoPowerResults[index]);
    }
    check("PoCallDriver", test, status, STATUS_SUCCESS);
    skip("PoStartNextPowerIrp", test, "PCI PDO completes synchronously; overlap checked on a private lower device");

    /* WDK: a lower driver calls PoStartNextPowerIrp in its own stack slot.
     * ReactOS ntoskrnl/po/power.c distinguishes query/set from other IRPs.
     * A private lower dispatch can hold the first of two same-type D0 IRPs
     * and prove advancement happens before its completion. */
    status = IoCreateDevice(fdo->DriverObject, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &target);
    if (!NT_SUCCESS(status)) {
        check("PoCallDriver", "create-private-lower", status, STATUS_SUCCESS);
        return;
    }
    KeInitializeSpinLock(&gate->Lock);
    KeInitializeEvent(&gate->FirstArrived, NotificationEvent, FALSE);
    gateDevices[index] = target;
    target->Flags |= DO_POWER_PAGABLE;
    target->Flags &= ~DO_DEVICE_INITIALIZING;
    first = newPowerIrp(target, minor, &pair[0]);
    second = newPowerIrp(target, minor, &pair[1]);
    if (!first || !second) {
        if (first) { IoFreeIrp(first); ObDereferenceObject(target); }
        if (second) { IoFreeIrp(second); ObDereferenceObject(target); }
        gateDevices[index] = NULL;
        IoDeleteDevice(target);
        check("PoCallDriver", "allocate-private-irps", STATUS_INSUFFICIENT_RESOURCES, STATUS_SUCCESS);
        return;
    }
    gate->First = first;
    PoCallDriver(target, first);
    arrival = waitForEvent(&gate->FirstArrived, 20000000);
    send = PoCallDriver(target, second);
    queued = arrival == STATUS_SUCCESS && send == STATUS_PENDING &&
        waitForEvent(&pair[1].Done, 1000000) == STATUS_TIMEOUT;

    KeAcquireSpinLock(&gate->Lock, &old);
    held = gate->Held;
    gate->Held = gate->First = NULL;
    KeReleaseSpinLock(&gate->Lock, old);
    next = STATUS_UNSUCCESSFUL;
    if (held) {
        PoStartNextPowerIrp(held);
        next = powerResult(&pair[1]);
        completePower(held);
    }
    a = powerResult(&pair[0]);
    b = powerResult(&pair[1]);
    check("PoCallDriver", index ? "set-queued" : "query-queued",
        queued ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    check("PoStartNextPowerIrp", index ? "set-advanced" : "query-advanced",
        queued ? next : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    check("PoCallDriver", index ? "set-first-completed" : "query-first-completed", a, STATUS_SUCCESS);
    check("PoCallDriver", index ? "set-second-completed" : "query-second-completed", b, STATUS_SUCCESS);

    /* A timed-out request can still arrive. Keep its target and static
     * completion storage alive, with the gate open for late dispatch. */
    if (!KeReadStateEvent(&pair[0].Done) || !KeReadStateEvent(&pair[1].Done)) return;
    gateDevices[index] = NULL;
    IoDeleteDevice(target);
}

typedef VOID (NTAPI *START_PACKET)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL);
typedef VOID (NTAPI *START_NEXT)(PDEVICE_OBJECT, BOOLEAN);
typedef VOID (NTAPI *START_KEY)(PDEVICE_OBJECT, BOOLEAN, ULONG);
typedef VOID (NTAPI *BUSY_COUNTER)(PULONG);
typedef PVOID (NTAPI *GET_STACK)(VOID);
typedef NTSTATUS (NTAPI *SET_PARTITION)(PUNICODE_STRING);
typedef NTSTATUS (NTAPI *ALIAS)(PUNICODE_STRING, const GUID *, PUNICODE_STRING);
typedef NTSTATUS (NTAPI *SUGGEST)(PDEVICE_OBJECT, PUNICODE_STRING, BOOLEAN, PUNICODE_STRING);
typedef NTSTATUS (NTAPI *REPORT)(PDEVICE_OBJECT, PVOID);
typedef VOID (NTAPI *REPORT_DONE)(PVOID);
typedef NTSTATUS (NTAPI *REPORT_ASYNC)(PDEVICE_OBJECT, PVOID, REPORT_DONE, PVOID);
typedef NTSTATUS (NTAPI *ADVANCE_MDL)(PMDL, ULONG);

static PIRP packetStarted;
static VOID NTAPI probeStartIo(PDEVICE_OBJECT device, PIRP irp)
{
    if (device->CurrentIrp == irp) packetStarted = irp;
}

static void testPacketQueue(PDRIVER_OBJECT driver)
{
    START_PACKET start = (START_PACKET)routine(L"IoStartPacket");
    START_NEXT next = (START_NEXT)routine(L"IoStartNextPacket");
    START_KEY keyed = (START_KEY)routine(L"IoStartNextPacketByKey");
    PIRP irps[3] = {NULL, NULL, NULL};
    PDEVICE_OBJECT queue;
    PDRIVER_STARTIO previous;
    ULONG i, first = 3, last = 7;
    NTSTATUS status;

    if (!start || !next || !keyed) {
        if (!start) skip("IoStartPacket", "start-io", "unavailable");
        if (!next) skip("IoStartNextPacket", "fifo", "unavailable");
        if (!keyed) skip("IoStartNextPacketByKey", "key", "unavailable");
        return;
    }
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &queue);
    if (!NT_SUCCESS(status)) {
        check("IoStartPacket", "create-queue", status, STATUS_SUCCESS);
        return;
    }
    for (i = 0; i < 3; ++i) {
        irps[i] = IoAllocateIrp(1, FALSE);
        if (!irps[i]) break;
    }
    if (i != 3) check("IoStartPacket", "allocate", STATUS_INSUFFICIENT_RESOURCES, STATUS_SUCCESS);
    else {
        previous = driver->DriverStartIo;
        driver->DriverStartIo = probeStartIo;
        packetStarted = NULL;
        start(queue, irps[0], NULL, NULL);
        start(queue, irps[1], &first, NULL);
        start(queue, irps[2], &last, NULL);
        check("IoStartPacket", "start-io", packetStarted == irps[0] ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
        keyed(queue, FALSE, last);
        check("IoStartNextPacketByKey", "key", packetStarted == irps[2] ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
        next(queue, FALSE);
        check("IoStartNextPacket", "fifo", packetStarted == irps[1] ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
        next(queue, FALSE);
        driver->DriverStartIo = previous;
    }
    for (i = 0; i < 3; ++i) if (irps[i]) IoFreeIrp(irps[i]);
    IoDeleteDevice(queue);
}

static void testB4Scalar(PDRIVER_OBJECT driver)
{
    BUSY_COUNTER busy = (BUSY_COUNTER)routine(L"PoSetDeviceBusy");
    GET_STACK stack = (GET_STACK)routine(L"IoGetInitialStack");
    SET_PARTITION setPartition = (SET_PARTITION)routine(L"IoSetSystemPartition");
    typedef NTSTATUS (NTAPI *ALLOC_EXTENSION)(PDRIVER_OBJECT, PVOID, ULONG, PVOID *);
    ALLOC_EXTENSION allocate = (ALLOC_EXTENSION)routine(L"IoAllocateDriverObjectExtension");
    typedef PKEVENT (NTAPI *CREATE_EVENT)(PUNICODE_STRING, PHANDLE);
    CREATE_EVENT createEvent = (CREATE_EVENT)routine(L"IoCreateNotificationEvent");
    PIRP irp;
    ULONG idle = 37;
    ULONG_PTR high, frame = (ULONG_PTR)&idle;
    PVOID data;
    static ULONG id, absent;
    NTSTATUS status;

    if (createEvent) {
        UNICODE_STRING eventName;
        HANDLE handle = NULL;
        PKEVENT event;
        RtlInitUnicodeString(&eventName, L"\\BaseNamedObjects\\WkNtIoNotification");
        event = createEvent(&eventName, &handle);
        /* XP: a notification event, created signaled, with its handle. */
        check("IoCreateNotificationEvent", "named-signaled",
            event && handle && KeReadStateEvent(event) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
        if (handle) ZwClose(handle);
    } else skip("IoCreateNotificationEvent", "named-signaled", "unavailable");

    if (busy) {
        busy(&idle);
        check("PoSetDeviceBusy", "clear-counter", idle ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS, STATUS_SUCCESS);
    } else skip("PoSetDeviceBusy", "clear-counter", "unavailable");

    if (stack) {
        high = (ULONG_PTR)stack();
        check("IoGetInitialStack", "current-stack-base",
            high > frame && high - frame <= 0x10000 && !(high & (PAGE_SIZE - 1)) ?
            STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    } else skip("IoGetInitialStack", "current-stack-base", "unavailable");

    if (setPartition) {
        UNICODE_STRING invalid;
        WCHAR buffer = L'X';
        invalid.Buffer = &buffer;
        invalid.Length = invalid.MaximumLength = 1;
        check("IoSetSystemPartition", "invalid-count-no-registry-write", setPartition(&invalid), STATUS_INVALID_PARAMETER);
    } else skip("IoSetSystemPartition", "invalid-count-no-registry-write", "unavailable");

    if (allocate) {
        status = allocate(driver, &id, sizeof(ULONG), &data);
        if (NT_SUCCESS(status) && (!data || IoGetDriverObjectExtension(driver, &id) != data ||
            IoGetDriverObjectExtension(driver, &absent)))
            status = STATUS_UNSUCCESSFUL;
        check("IoGetDriverObjectExtension", "published-and-absent", status, STATUS_SUCCESS);
    } else skip("IoGetDriverObjectExtension", "published-and-absent", "unavailable");

    irp = IoAllocateIrp(2, FALSE);
    check("IoAllocateIrp", "requested-stack", irp && irp->StackCount == 2 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, STATUS_SUCCESS);
    if (irp) IoFreeIrp(irp);
}

static void testB4Names(PDEVICE_OBJECT pdo)
{
    static const GUID aliasClass = {0x9a67e542, 0x44c5, 0x472e, {0x8d, 0x1b, 0x4f, 0x51, 0xf3, 0x7d, 0x6c}};
    ALIAS alias = (ALIAS)routine(L"IoGetDeviceInterfaceAlias");
    SUGGEST suggest = (SUGGEST)routine(L"IoWMISuggestInstanceName");
    UNICODE_STRING reference, first = {0}, second = {0}, out = {0};
    NTSTATUS status;

    RtlInitUnicodeString(&reference, L"NtIoProbeAlias");
    if (alias) {
        status = IoRegisterDeviceInterface(pdo, &interfaceClass, &reference, &first);
        if (NT_SUCCESS(status)) status = IoRegisterDeviceInterface(pdo, &aliasClass, &reference, &second);
        if (NT_SUCCESS(status)) status = alias(&first, &aliasClass, &out);
        if (NT_SUCCESS(status) && !RtlEqualUnicodeString(&second, &out, TRUE)) status = STATUS_UNSUCCESSFUL;
        check("IoGetDeviceInterfaceAlias", "same-reference-other-class", status, STATUS_SUCCESS);
        if (out.Buffer) RtlFreeUnicodeString(&out);
        if (second.Buffer) RtlFreeUnicodeString(&second);
        if (first.Buffer) RtlFreeUnicodeString(&first);
    } else skip("IoGetDeviceInterfaceAlias", "same-reference-other-class", "unavailable");
    if (suggest) {
        out.Buffer = NULL;
        status = suggest(NULL, &reference, TRUE, &out);
        check("IoWMISuggestInstanceName", "combine-requires-both", status, STATUS_INVALID_PARAMETER);
        if (NT_SUCCESS(status) && out.Buffer) RtlFreeUnicodeString(&out);
    } else skip("IoWMISuggestInstanceName", "combine-requires-both", "unavailable");
}

static NTSTATUS asyncStatus;
static KEVENT asyncDone;
static VOID NTAPI probeReportDone(PVOID context)
{
    asyncStatus = context == &asyncDone ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    KeSetEvent(&asyncDone, IO_NO_INCREMENT, FALSE);
}

static void testB4Reports(PDEVICE_OBJECT pdo)
{
    REPORT report = (REPORT)routine(L"IoReportTargetDeviceChange");
    REPORT_ASYNC async = (REPORT_ASYNC)routine(L"IoReportTargetDeviceChangeAsynchronous");
    TARGET_DEVICE_CUSTOM_NOTIFICATION notification;
    NTSTATUS status;
    RtlZeroMemory(&notification, sizeof(notification));
    notification.Size = sizeof(notification);
    notification.Event = interfaceClass;
    notification.NameBufferOffset = -1;
    notification.Version = 2;
    if (report) {
        check("IoReportTargetDeviceChange", "bad-version", report(pdo, &notification), STATUS_INVALID_DEVICE_REQUEST);
        notification.Version = 1;
        check("IoReportTargetDeviceChange", "valid-report", report(pdo, &notification), STATUS_SUCCESS);
    } else skip("IoReportTargetDeviceChange", "valid-report", "unavailable");

    if (async) {
        notification.Version = 2;
        check("IoReportTargetDeviceChangeAsynchronous", "bad-version",
            async(pdo, &notification, NULL, NULL), STATUS_INVALID_DEVICE_REQUEST);
        notification.Version = 1;
        asyncStatus = STATUS_UNSUCCESSFUL;
        KeInitializeEvent(&asyncDone, NotificationEvent, FALSE);
        status = async(pdo, &notification, probeReportDone, &asyncDone);
        check("IoReportTargetDeviceChangeAsynchronous", "enqueue", status, STATUS_SUCCESS);
        if (NT_SUCCESS(status)) {
            status = waitForEvent(&asyncDone, 50000000);    /* 5 s */
            check("IoReportTargetDeviceChangeAsynchronous", "completion",
                status == STATUS_SUCCESS ? asyncStatus : status, STATUS_SUCCESS);
        }
    } else skip("IoReportTargetDeviceChangeAsynchronous", "completion", "unavailable");
}

static void testB4Unlock(void)
{
    ADVANCE_MDL advance = (ADVANCE_MDL)routine(L"MmAdvanceMdl");
    PVOID buffer, start;
    PMDL mdl;
    ULONG length, offset;
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    if (!advance) {
        skip("MmUnlockPages", "advanced-geometry", "MmAdvanceMdl unavailable");
        return;
    }
    buffer = ExAllocatePool(PagedPool, 2 * PAGE_SIZE);
    mdl = buffer ? IoAllocateMdl(buffer, 2 * PAGE_SIZE, FALSE, FALSE, NULL) : NULL;
    if (mdl) {
        __try {
            MmProbeAndLockPages(mdl, KernelMode, IoReadAccess);
            status = advance(mdl, PAGE_SIZE);
            start = mdl->StartVa;
            length = mdl->ByteCount;
            offset = mdl->ByteOffset;
            MmUnlockPages(mdl);
            if (NT_SUCCESS(status) && (mdl->StartVa != start || mdl->ByteCount != length || mdl->ByteOffset != offset))
                status = STATUS_UNSUCCESSFUL;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            status = GetExceptionCode();
        }
        IoFreeMdl(mdl);
    }
    if (buffer) ExFreePool(buffer);
    check("MmUnlockPages", "advanced-geometry", status, STATUS_SUCCESS);
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    PROBE *probe = device->DeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;

    switch (stack->MinorFunction) {
    case IRP_MN_START_DEVICE:
        if (!probe->Started) {
            KEVENT started;
            PCM_RESOURCE_LIST resources = stack->Parameters.StartDevice.AllocatedResourcesTranslated;
            KeInitializeEvent(&started, NotificationEvent, FALSE);
            IoCopyCurrentIrpStackLocationToNext(irp);
            IoSetCompletionRoutine(irp, startDone, &started, TRUE, TRUE, TRUE);
            if (IoCallDriver(probe->Lower, irp) == STATUS_PENDING)
                KeWaitForSingleObject(&started, Executive, KernelMode, FALSE, NULL);
            status = irp->IoStatus.Status;
            if (NT_SUCCESS(status)) {
                probe->Started = TRUE;
                testInterface(probe->Pdo);
                testPacketQueue(device->DriverObject);
                testB4Scalar(device->DriverObject);
                testB4Names(probe->Pdo);
                testB4Unlock();
                testEmptyPciSlot();
                testInterrupt(resources);
                testStack(device->DriverObject, FALSE);
                testStack(device->DriverObject, TRUE);
                testContiguous();
                testProcessLock(PsGetCurrentProcess(), "current-process");
                testPower(device, 0, IRP_MN_QUERY_POWER, "pdo-query-d0");
                testPower(device, 1, IRP_MN_SET_POWER, "pdo-set-d0");
                IoInvalidateDeviceState(probe->Pdo);
                testState(device);
            } else {
                check("IoInvalidateDeviceState", "start-device", status, STATUS_SUCCESS);
                done();
            }
            IoCompleteRequest(irp, IO_NO_INCREMENT);
            return status;
        }
        break;
    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        if (probe->Started) {
            /* PnP sends an initial query after start. Ask for a fresh one
             * here so that the initial query alone cannot satisfy the test. */
            if (!probe->Invalidated) {
                probe->Invalidated = TRUE;
                IoInvalidateDeviceState(probe->Pdo);
            } else KeSetEvent(&probe->StateQueried, IO_NO_INCREMENT, FALSE);
        }
        break;
    case IRP_MN_REMOVE_DEVICE:
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(probe->Lower, irp);
        IoDetachDevice(probe->Lower);
        probe->Lower = NULL;
        IoDeleteDevice(device);
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(probe->Lower, irp);
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    PROBE *probe;
    if (device == gateDevices[0]) return gatePower(&gates[0], irp);
    if (device == gateDevices[1]) return gatePower(&gates[1], irp);
    probe = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(probe->Lower, irp);
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PROBE *probe;
    PDEVICE_OBJECT device;
    HANDLE file;
    NTSTATUS status;
    if (began) return STATUS_NOT_SUPPORTED;
    began = TRUE;

    /* These are optional so a missing service cannot prevent the probe
     * from binding and writing its results to the WDMHOST log. */
    createFile = (CREATE_FILE)routine(L"ZwCreateFile");
    writeFile = (WRITE_FILE)routine(L"ZwWriteFile");
    if (createFile && writeFile) {
        status = openLog(&file, FILE_OVERWRITE_IF);
        if (NT_SUCCESS(status)) ZwClose(file);
        else {
            DbgPrint("WKNTIO: file log open failed %08lx\n", (ULONG)status);
            createFile = NULL;
        }
    }

    status = IoCreateDevice(driver, sizeof(*probe), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (NT_SUCCESS(status)) {
        probe = device->DeviceExtension;
        RtlZeroMemory(probe, sizeof(*probe));
        probe->Pdo = pdo;
        KeInitializeEvent(&probe->StateQueried, NotificationEvent, FALSE);
        probe->Lower = IoAttachDeviceToDeviceStack(device, pdo);
        if (probe->Lower) {
            device->Flags &= ~DO_DEVICE_INITIALIZING;
            check("IoAttachDeviceToDeviceStack", "attach-pdo", STATUS_SUCCESS, STATUS_SUCCESS);
            return STATUS_SUCCESS;
        }
        status = STATUS_NO_SUCH_DEVICE;
        IoDeleteDevice(device);
    }
    check("IoAttachDeviceToDeviceStack", "attach-pdo", status, STATUS_SUCCESS);
    done();
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverExtension->AddDevice = addDevice;
    return STATUS_SUCCESS;
}
