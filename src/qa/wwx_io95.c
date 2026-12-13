/* WKWWXIO.SYS: Windows 95 guest probes for WINWDM's I/O services.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* The Windows 2000 DDK declares these as VOID. The VMM exports expose
 * the count through the same x86 FASTCALL entry points. */
#define ObfReferenceObject DdkObfReferenceObject
#define ObfDereferenceObject DdkObfDereferenceObject
#include <ntddk.h>
#undef ObfReferenceObject
#undef ObfDereferenceObject
NTKERNELAPI LONG_PTR FASTCALL ObfReferenceObject(PVOID object);
NTKERNELAPI LONG_PTR FASTCALL ObfDereferenceObject(PVOID object);

#define ENTRY_MARKER ((NTSTATUS)0x600F9501L)
#define READ_LENGTH 32
#define READ_OFFSET 19
#define READ_BYTE 0x5a

static PDEVICE_OBJECT liveDevice;
static ULONG passed, failed, shutdownCalls;
static volatile ULONG deletedTicks, liveTicks;

static VOID report(const char *name, const char *failure)
{
    if (failure) {
        ++failed;
        DbgPrint("WWXIO: FAIL %s %s\r\n", name, failure);
    } else {
        ++passed;
        DbgPrint("WWXIO: PASS %s\r\n", name);
    }
}

static NTSTATUS createDevice(PDRIVER_OBJECT driver, ULONG flags, PDEVICE_OBJECT *device)
{
    NTSTATUS status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, device);
    if (NT_SUCCESS(status)) {
        (*device)->Flags |= flags;
        (*device)->Flags &= ~DO_DEVICE_INITIALIZING;
    }
    return status;
}

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG bytes)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI shutdownDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    ++shutdownCalls;
    if (device != liveDevice)
        DbgPrint("WWXIO: FAIL shutdown dispatched to deleted device\r\n");
    else if (shutdownCalls == 1)
        DbgPrint("WWXIO: SHUTDOWN B only\r\n");
    else
        DbgPrint("WWXIO: FAIL shutdown duplicate dispatch\r\n");
    return complete(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS NTAPI pingDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    return complete(irp, device == liveDevice ? STATUS_SUCCESS : STATUS_INVALID_DEVICE_REQUEST, 0);
}

static const char *probeShutdown(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT a, b;
    PIRP irp;
    NTSTATUS status;
    LONG_PTR registered, left;

    if (!NT_SUCCESS(createDevice(driver, 0, &b))) return "create B";
    if (!NT_SUCCESS(IoRegisterShutdownNotification(b))) {
        IoDeleteDevice(b);
        return "register B";
    }
    liveDevice = b;
    if (!NT_SUCCESS(createDevice(driver, 0, &a))) return "create A";
    if (!NT_SUCCESS(IoRegisterShutdownNotification(a))) {
        IoDeleteDevice(a);
        return "register A";
    }
    /* The create, notification and probe should each own one reference. */
    registered = ObReferenceObject(a);
    IoDeleteDevice(a);
    left = ObfDereferenceObject(a);

    irp = IoAllocateIrp(b->StackSize, FALSE);
    if (!irp) return "allocate B ping";
    IoGetNextIrpStackLocation(irp)->MajorFunction = IRP_MJ_FLUSH_BUFFERS;
    status = IoCallDriver(b, irp);
    IoFreeIrp(irp);
    if (status != STATUS_SUCCESS || shutdownCalls != 0) return "B ping or early dispatch";
    if (registered != 3 || left != 0) return "shutdown reference count";
    return NULL;
}

static VOID NTAPI timerDispatch(PDEVICE_OBJECT device, PVOID context)
{
    (void)device;
    if (context == &deletedTicks) {
        ++deletedTicks;
        DbgPrint("WWXIO: FAIL timer dispatched to deleted device\r\n");
    } else
        ++liveTicks;
}

static const char *probeTimer(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT device, control;
    LARGE_INTEGER delay;
    LONG_PTR armed, afterDelete, left;
    NTSTATUS waitStatus;

    if (!NT_SUCCESS(createDevice(driver, 0, &control))) return "create control device";
    if (!NT_SUCCESS(IoInitializeTimer(control, timerDispatch, NULL))) {
        IoDeleteDevice(control);
        return "initialize control timer";
    }
    if (!NT_SUCCESS(createDevice(driver, 0, &device))) {
        IoDeleteDevice(control);
        return "create timer device";
    }
    if (!NT_SUCCESS(IoInitializeTimer(device, timerDispatch, (PVOID)&deletedTicks))) {
        IoDeleteDevice(device);
        IoDeleteDevice(control);
        return "initialize timer";
    }
    armed = ObfReferenceObject(device);
    IoStartTimer(device);
    IoDeleteDevice(device);
    /* Take and drop a second probe reference before the first timer tick. */
    ObfReferenceObject(device);
    afterDelete = ObfDereferenceObject(device);
    IoStartTimer(control);
    delay.QuadPart = -30000000;
    waitStatus = KeDelayExecutionThread(KernelMode, FALSE, &delay);
    IoStopTimer(control);
    IoDeleteDevice(control);
    left = ObfDereferenceObject(device);

    if (armed != 3 || afterDelete != 1 || left != 0) return "timer reference count";
    if (waitStatus != STATUS_SUCCESS || !liveTicks) return "control timer did not tick";
    if (deletedTicks) return "deleted timer ran";
    return NULL;
}

static const char *probeReferences(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT device;
    LONG_PTR first, second, down, last;

    if (!NT_SUCCESS(createDevice(driver, 0, &device))) return "create device";
    first = ObfReferenceObject(device);
    second = ObfReferenceObject(device);
    down = ObfDereferenceObject(device);
    IoDeleteDevice(device);
    last = ObfDereferenceObject(device);
    if (first != 2 || second != first + 1 || down != second - 1 || last != 0)
        return "reference count after decrement";
    return NULL;
}

typedef struct {
    PUCHAR Buffer;
    IO_STATUS_BLOCK Iosb;
    ULONG Calls;
} READ_RESULT;

static NTSTATUS NTAPI readDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    PUCHAR target;
    ULONG i;

    if (stack->Parameters.Read.Length != READ_LENGTH ||
        stack->Parameters.Read.ByteOffset.LowPart != READ_OFFSET ||
        stack->Parameters.Read.ByteOffset.HighPart != 0)
        return complete(irp, STATUS_INVALID_PARAMETER, 0);
    if (device->Flags & DO_DIRECT_IO) {
        PMDL mdl = irp->MdlAddress;
        if (!mdl || !(mdl->MdlFlags & MDL_PAGES_LOCKED) || mdl->ByteCount != READ_LENGTH)
            return complete(irp, STATUS_INVALID_USER_BUFFER, 0);
        target = MmGetSystemAddressForMdlSafe(mdl, NormalPagePriority);
        if (!target || !MmIsAddressValid(target) || !MmIsAddressValid(target + READ_LENGTH - 1))
            return complete(irp, STATUS_INVALID_ADDRESS, 0);
    } else {
        target = irp->AssociatedIrp.SystemBuffer;
        if (irp->MdlAddress || !target || target == irp->UserBuffer ||
            !(irp->Flags & IRP_BUFFERED_IO))
            return complete(irp, STATUS_INVALID_USER_BUFFER, 0);
    }
    for (i = 0; i < READ_LENGTH; ++i) target[i] = READ_BYTE;
    return complete(irp, STATUS_SUCCESS, READ_LENGTH);
}

static NTSTATUS NTAPI retainRead(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    READ_RESULT *result = context;
    ULONG i;
    (void)device;

    ++result->Calls;
    /* Stopping completion leaves the normal IOSB write and copy to us. */
    result->Iosb.Status = irp->IoStatus.Status;
    result->Iosb.Information = irp->IoStatus.Information;
    if (result->Iosb.Status == STATUS_SUCCESS && result->Iosb.Information == READ_LENGTH &&
        (irp->Flags & IRP_BUFFERED_IO)) {
        PUCHAR source = irp->AssociatedIrp.SystemBuffer;
        for (i = 0; i < READ_LENGTH; ++i) result->Buffer[i] = source[i];
    }
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static const char *probeRead(PDRIVER_OBJECT driver, ULONG flags)
{
    READ_RESULT result;
    PDEVICE_OBJECT device;
    PIRP irp;
    LARGE_INTEGER offset;
    NTSTATUS status;
    const char *failure = NULL;
    ULONG i;

    if (!NT_SUCCESS(createDevice(driver, flags, &device))) return "create read device";
    result.Buffer = ExAllocatePool(NonPagedPool, READ_LENGTH);
    if (!result.Buffer) {
        IoDeleteDevice(device);
        return "allocate read buffer";
    }
    for (i = 0; i < READ_LENGTH; ++i) result.Buffer[i] = 0;
    result.Calls = 0;
    result.Iosb.Status = STATUS_PENDING;
    result.Iosb.Information = 0;
    offset.QuadPart = READ_OFFSET;
    irp = IoBuildAsynchronousFsdRequest(IRP_MJ_READ, device, result.Buffer, READ_LENGTH,
                                       &offset, &result.Iosb);
    if (irp) {
        if (!irp->Tail.Overlay.Thread || irp->Tail.Overlay.Thread != PsGetCurrentThread())
            failure = "incorrect Tail.Overlay.Thread";
        else if (irp->UserIosb != &result.Iosb)
            failure = "incorrect UserIosb";
        IoSetCompletionRoutine(irp, retainRead, &result, TRUE, TRUE, TRUE);
        status = IoCallDriver(device, irp);
        if (!failure && (status != STATUS_SUCCESS || result.Calls != 1 ||
            result.Iosb.Status != STATUS_SUCCESS || result.Iosb.Information != READ_LENGTH))
            failure = "read dispatch, completion or IOSB";
        for (i = 0; !failure && i < READ_LENGTH; ++i)
            if (result.Buffer[i] != READ_BYTE) failure = "read data";

        if (irp->MdlAddress) {
            PMDL mdl = irp->MdlAddress;
            irp->MdlAddress = NULL;
            if (mdl->MdlFlags & MDL_PAGES_LOCKED) MmUnlockPages(mdl);
            IoFreeMdl(mdl);
        }
        if (irp->AssociatedIrp.SystemBuffer && (irp->Flags & IRP_DEALLOCATE_BUFFER))
            ExFreePool(irp->AssociatedIrp.SystemBuffer);
        IoFreeIrp(irp);
    } else
        failure = "build read IRP";
    ExFreePool(result.Buffer);
    IoDeleteDevice(device);
    return failure;
}

/* ------------------------------------------------------------------ */
/* Probes that need no PDO                                            */
/* ------------------------------------------------------------------ */

NTSTATUS NTAPI ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state);
NTSTATUS NTAPI ZwOpenEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes);
NTSTATUS NTAPI ZwSetEvent(HANDLE handle, PLONG previousState);
NTSTATUS NTAPI ZwDeleteValueKey(HANDLE handle, PUNICODE_STRING name);

#define EVENT_NAME L"\\BaseNamedObjects\\WWXIO95Event"

static const char *probeEvents(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE created = NULL, opened = NULL, extra = NULL, missing = NULL;
    PVOID object = NULL;
    OBJECT_HANDLE_INFORMATION information;
    const char *failure = NULL;
    NTSTATUS status;
    LONG previous;

    RtlInitUnicodeString(&name, EVENT_NAME);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateEvent(&created, GENERIC_READ, &attributes, NotificationEvent, FALSE);
    if (status != STATUS_SUCCESS || !created) return "ZwCreateEvent named";
    status = ZwCreateEvent(&extra, GENERIC_READ, &attributes, NotificationEvent, FALSE);
    if (status != STATUS_OBJECT_NAME_COLLISION || extra) failure = "collision status";
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | OBJ_OPENIF, NULL, NULL);
    if (!failure) {
        status = ZwCreateEvent(&extra, GENERIC_READ, &attributes, NotificationEvent, FALSE);
        if (status != STATUS_OBJECT_NAME_EXISTS || !extra) failure = "OBJ_OPENIF status";
        else { ZwClose(extra); extra = NULL; }
    }
    /* WINWDM.386 has no validated lookup of a caller's Win32 handles: a
     * UserMode reference is refused before any lookup, with or without the
     * right (record 0029, section 3.14). KernelMode gets the typed lookup
     * and reports the rights the handle was given. */
    if (!failure) {
        status = ObReferenceObjectByHandle(created, EVENT_MODIFY_STATE, *ExEventObjectType, UserMode,
                                           &object, NULL);
        if (status != STATUS_INVALID_HANDLE) {
            failure = "UserMode reference not refused";
            if (NT_SUCCESS(status)) ObDereferenceObject(object);
        }
    }
    if (!failure) {
        status = ObReferenceObjectByHandle(created, EVENT_QUERY_STATE, *ExEventObjectType, UserMode,
                                           &object, NULL);
        if (status != STATUS_INVALID_HANDLE) {
            failure = "UserMode reference with the right not refused";
            if (NT_SUCCESS(status)) ObDereferenceObject(object);
        }
    }
    if (!failure) {
        status = ObReferenceObjectByHandle(created, EVENT_QUERY_STATE, *ExEventObjectType, KernelMode,
                                           &object, &information);
        if (!NT_SUCCESS(status)) failure = "KernelMode reference with information";
        else {
            if (information.GrantedAccess != (STANDARD_RIGHTS_READ | EVENT_QUERY_STATE))
                failure = "GrantedAccess of a GENERIC_READ handle";
            ObDereferenceObject(object);
        }
    }
    if (!failure) {
        status = ObReferenceObjectByHandle(created, EVENT_ALL_ACCESS, *ExEventObjectType, KernelMode,
                                           &object, NULL);
        if (!NT_SUCCESS(status)) failure = "KernelMode reference";
        else ObDereferenceObject(object);
    }
    if (!failure) {
        InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
        status = ZwOpenEvent(&opened, GENERIC_WRITE, &attributes);
        if (status != STATUS_SUCCESS || !opened) failure = "ZwOpenEvent";
        else {
            status = ObReferenceObjectByHandle(opened, EVENT_MODIFY_STATE, *ExEventObjectType, KernelMode,
                                               &object, &information);
            if (!NT_SUCCESS(status)) failure = "opened handle reference";
            else {
                if (information.GrantedAccess != (STANDARD_RIGHTS_WRITE | EVENT_MODIFY_STATE))
                    failure = "opened GrantedAccess";
                ObDereferenceObject(object);
            }
            if (!failure) {
                status = ObReferenceObjectByHandle(opened, EVENT_QUERY_STATE, *ExEventObjectType, UserMode,
                                                   &object, NULL);
                if (NT_SUCCESS(status)) ObDereferenceObject(object);
                if (status != STATUS_INVALID_HANDLE) failure = "opened handle UserMode not refused";
            }
        }
    }
    /* Kernel-mode Zw calls do not check the handle's rights. */
    if (!failure && (ZwSetEvent(created, &previous) != STATUS_SUCCESS || previous != 0))
        failure = "kernel ZwSetEvent on a read handle";
    if (!failure) {
        /* The opened handle names the same event: it is now signalled. */
        if (ObReferenceObjectByHandle(opened, EVENT_MODIFY_STATE, *ExEventObjectType, KernelMode, &object, NULL) != STATUS_SUCCESS)
            failure = "opened handle for state";
        else {
            if (KeReadStateEvent((PKEVENT)object) != 1) failure = "opened handle is another event";
            ObDereferenceObject(object);
        }
    }
    if (!failure) {
        RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\WWXIO95Missing");
        InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (ZwOpenEvent(&missing, GENERIC_READ, &attributes) != STATUS_OBJECT_NAME_NOT_FOUND || missing)
            failure = "missing name status";
    }
    if (missing) ZwClose(missing);
    if (extra) ZwClose(extra);
    if (opened) ZwClose(opened);
    ZwClose(created);
    return failure;
}

static const char *probeSecurity(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT device;
    PSECURITY_DESCRIPTOR descriptor;
    BOOLEAN allocated = TRUE;
    NTSTATUS status;

    if (!NT_SUCCESS(createDevice(driver, 0, &device))) return "create device";
    descriptor = (PSECURITY_DESCRIPTOR)device;
    status = ObGetObjectSecurity(device, &descriptor, &allocated);
    IoDeleteDevice(device);
    if (status == STATUS_SUCCESS && descriptor != NULL) {
        ObReleaseObjectSecurity(descriptor, allocated);
        return "descriptor for an unsecured device";
    }
    if (status != STATUS_SUCCESS || allocated)
        return "unsecured device descriptor";
    return NULL;
}

static const char *probeProcess(VOID)
{
    PEPROCESS process = IoGetCurrentProcess();
    HANDLE pid = PsGetCurrentProcessId();
    LARGE_INTEGER delay;

    if (!process || process != PsGetCurrentProcess() || !pid) return "initial identity";
    /* The body must be a real object: referencing it by pointer works and the
     * last dereference never frees it. */
    if (ObReferenceObjectByPointer(process, 0, NULL, KernelMode) != STATUS_SUCCESS)
        return "ObReferenceObjectByPointer on the process";
    ObDereferenceObject(process);
    if (process != IoGetCurrentProcess()) return "process freed by dereference";
    delay.QuadPart = -100000;
    if (KeDelayExecutionThread(KernelMode, FALSE, &delay) != STATUS_SUCCESS)
        return "process probe delay";
    if (process != IoGetCurrentProcess() || process != PsGetCurrentProcess() ||
        pid != PsGetCurrentProcessId()) return "identity changed after wait";
    return NULL;
}

static const WCHAR volatilePath[] = L"\\Registry\\Machine\\Software\\WWXIO95Volatile";

static VOID reportStatus(const char *name, const char *failure, NTSTATUS status)
{
    if (failure) {
        ++failed;
        DbgPrint("WWXIO: FAIL %s %s status %08lx\r\n", name, failure, (ULONG)status);
    } else report(name, NULL);
}

static BOOLEAN restartProbeSelected(VOID)
{
    static const WCHAR check[] = L"volatile-key-gone";
    ULONG buffer[16], needed, i;
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    UNICODE_STRING path, name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    NTSTATUS status;

    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\Software\\WWXIO95Probe");
    RtlInitUnicodeString(&name, L"Check");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (!NT_SUCCESS(status)) return FALSE;
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &needed);
    ZwClose(key);
    if (!NT_SUCCESS(status) || info->Type != REG_SZ || info->DataLength != sizeof(check)) return FALSE;
    for (i = 0; i < sizeof(check) / sizeof(check[0]); ++i)
        if (((PWSTR)info->Data)[i] != check[i]) return FALSE;
    return TRUE;
}

static VOID probeVolatileGone(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key = NULL;
    NTSTATUS status;

    RtlInitUnicodeString(&name, volatilePath);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &attributes);
    reportStatus("volatile-key-gone", status == STATUS_OBJECT_NAME_NOT_FOUND && !key ?
        NULL : "open after restart", status);
    if (key) ZwClose(key);
}

static VOID probeVolatile(VOID)
{
    static const WCHAR childName[] = L"Child";
    UNICODE_STRING name, valueName, relative;
    OBJECT_ATTRIBUTES attributes, childAttributes;
    HANDLE created = NULL, opened = NULL, child = NULL, persistent = NULL;
    ULONG disposition, value = 0x95, buffer[16], needed, i;
    PKEY_BASIC_INFORMATION info = (PKEY_BASIC_INFORMATION)buffer;
    PKEY_VALUE_PARTIAL_INFORMATION data = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    NTSTATUS status;
    const char *failure;

    RtlInitUnicodeString(&name, volatilePath);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    failure = "create";
    status = ZwCreateKey(&created, KEY_ALL_ACCESS, &attributes, 0, NULL, REG_OPTION_VOLATILE, &disposition);
    if (status != STATUS_SUCCESS || !created || disposition != REG_CREATED_NEW_KEY) goto end;
    RtlInitUnicodeString(&valueName, L"ProbeValue");
    failure = "set value";
    status = ZwSetValueKey(created, &valueName, 0, REG_DWORD, &value, sizeof(value));
    if (status != STATUS_SUCCESS) goto end;
    failure = "reopen";
    status = ZwOpenKey(&opened, KEY_READ, &attributes);
    if (status != STATUS_SUCCESS || !opened) goto end;
    failure = "query value";
    status = ZwQueryValueKey(opened, &valueName, KeyValuePartialInformation, buffer, sizeof(buffer), &needed);
    if (status != STATUS_SUCCESS || data->Type != REG_DWORD || data->DataLength != sizeof(value) ||
        *(PULONG)data->Data != value) goto end;

    RtlInitUnicodeString(&relative, childName);
    InitializeObjectAttributes(&childAttributes, &relative, OBJ_CASE_INSENSITIVE, created, NULL);
    failure = "create volatile child";
    status = ZwCreateKey(&child, KEY_ALL_ACCESS, &childAttributes, 0, NULL, REG_OPTION_VOLATILE, &disposition);
    if (status != STATUS_SUCCESS || !child || disposition != REG_CREATED_NEW_KEY) goto end;
    failure = "enumerate child";
    status = ZwEnumerateKey(opened, 0, KeyBasicInformation, buffer, sizeof(buffer), &needed);
    if (status != STATUS_SUCCESS || info->NameLength != relative.Length) goto end;
    for (i = 0; i < relative.Length / sizeof(WCHAR); ++i)
        if (info->Name[i] != childName[i]) goto end;
    RtlInitUnicodeString(&relative, L"Persistent");
    failure = "reject nonvolatile child";
    status = ZwCreateKey(&persistent, KEY_ALL_ACCESS, &childAttributes, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    if (status != STATUS_CHILD_MUST_BE_VOLATILE || persistent) goto end;

    failure = "delete child";
    status = ZwDeleteKey(child);
    if (status != STATUS_SUCCESS) goto end;
    failure = "delete key";
    status = ZwDeleteKey(created);
    if (status != STATUS_SUCCESS) goto end;
    ZwClose(created);
    created = NULL;
    failure = "open deleted key";
    {
        HANDLE deleted = NULL;
        status = ZwOpenKey(&deleted, KEY_READ, &attributes);
        if (deleted) ZwClose(deleted);
        if (status != STATUS_OBJECT_NAME_NOT_FOUND || deleted) goto end;
    }

    /* Leave a new key in the boot's overlay for the same-disk restart. */
    failure = "create restart key";
    status = ZwCreateKey(&created, KEY_ALL_ACCESS, &attributes, 0, NULL, REG_OPTION_VOLATILE, &disposition);
    if (status == STATUS_SUCCESS && created && disposition == REG_CREATED_NEW_KEY) failure = NULL;
end:
    if (persistent) {
        ZwDeleteKey(persistent);
        ZwClose(persistent);
    }
    if (child) ZwClose(child);
    if (opened) ZwClose(opened);
    if (created) ZwClose(created);
    reportStatus("volatile-key", failure, status);
}

/* ------------------------------------------------------------------ */
/* Probes that need the devnode's PDO (AddDevice, then START_DEVICE)    */
/* ------------------------------------------------------------------ */

typedef struct {
    PDEVICE_OBJECT Lower;
    PDEVICE_OBJECT Pdo;
} FILTER_EXT;

static BOOLEAN invalidateIssued, invalidateReported, insideInvalidate, startedProbes, restartLeg;

static VOID done(VOID)
{
    DbgPrint("WWXIO: DONE %lu %lu\r\n", passed, failed);
}

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static const GUID interfaceGuid =
    { 0x6e7a5c21, 0x95a0, 0x4c3b, { 0x9d, 0x50, 0x57, 0x57, 0x58, 0x49, 0x4f, 0x01 } };

static BOOLEAN sameString(PUNICODE_STRING a, PUNICODE_STRING b)
{
    return a->Buffer && b->Buffer && a->Length == b->Length &&
           RtlCompareMemory(a->Buffer, b->Buffer, a->Length) == a->Length;
}

static const WCHAR persistPath[] = L"\\Registry\\Machine\\Software\\WWXIO95Persist";

/* Keep the registered link and a value in the interface's parameters key
 * for the same-disk restart, where the same registration has to give the
 * same link and find the same value. */
static const char *keepInterface(PUNICODE_STRING link, HANDLE interfaceKey)
{
    UNICODE_STRING path, name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key = NULL;
    ULONG disposition, data = 0x9595;
    NTSTATUS status;

    RtlInitUnicodeString(&name, L"Persist");
    if (ZwSetValueKey(interfaceKey, &name, 0, REG_DWORD, &data, sizeof(data)) != STATUS_SUCCESS)
        return "keep interface value";
    RtlInitUnicodeString(&path, persistPath);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateKey(&key, KEY_ALL_ACCESS, &attributes, 0, NULL, 0, &disposition);
    if (status != STATUS_SUCCESS || !key) return "keep link key";
    RtlInitUnicodeString(&name, L"Link");
    status = ZwSetValueKey(key, &name, 0, REG_SZ, link->Buffer, link->Length + sizeof(WCHAR));
    ZwClose(key);
    return status == STATUS_SUCCESS ? NULL : "keep link value";
}

/* After a restart: registering again gives the saved link, reports that the
 * registration exists, and the interface key still holds the saved value. */
static const char *probePersistedInterface(PDEVICE_OBJECT pdo)
{
    UNICODE_STRING path, name, link = { 0, 0, NULL };
    OBJECT_ATTRIBUTES attributes;
    HANDLE key = NULL;
    ULONG buffer[128], needed;
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    const char *failure = NULL;
    NTSTATUS status;

    RtlInitUnicodeString(&path, persistPath);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &attributes);
    if (status != STATUS_SUCCESS || !key) return "saved link key";
    RtlInitUnicodeString(&name, L"Link");
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &needed);
    ZwClose(key);
    if (status != STATUS_SUCCESS || info->Type != REG_SZ || info->DataLength < 2 * sizeof(WCHAR))
        return "saved link value";
    status = IoRegisterDeviceInterface(pdo, &interfaceGuid, NULL, &link);
    if (!NT_SUCCESS(status) || !link.Buffer) return "register after restart";
    if (status != STATUS_OBJECT_NAME_EXISTS) failure = "registration status after restart";
    else if (link.Length + sizeof(WCHAR) != info->DataLength ||
             RtlCompareMemory(link.Buffer, info->Data, link.Length) != link.Length)
        failure = "link after restart";
    if (!failure) {
        status = IoOpenDeviceInterfaceRegistryKey(&link, KEY_READ, &key);
        if (status != STATUS_SUCCESS || !key) failure = "interface key after restart";
        else {
            RtlInitUnicodeString(&name, L"Persist");
            status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &needed);
            if (status != STATUS_SUCCESS || info->Type != REG_DWORD || info->DataLength != sizeof(ULONG) ||
                *(PULONG)info->Data != 0x9595)
                failure = "interface value after restart";
            ZwClose(key);
        }
    }
    RtlFreeUnicodeString(&link);
    return failure;
}

static const char *probeInterface(PDEVICE_OBJECT pdo)
{
    UNICODE_STRING first = { 0, 0, NULL }, again = { 0, 0, NULL }, other = { 0, 0, NULL };
    UNICODE_STRING reference, slash, back, value;
    HANDLE key = NULL;
    const char *failure = NULL;
    NTSTATUS status;
    ULONG data = 0x95, needed;
    UCHAR buffer[64];

    status = IoRegisterDeviceInterface(pdo, &interfaceGuid, NULL, &first);
    if (!NT_SUCCESS(status) || !first.Buffer || first.Length < 4 * sizeof(WCHAR) ||
        first.Buffer[0] != L'\\')
    {
        if (first.Buffer) RtlFreeUnicodeString(&first);
        return "register without reference";
    }
    status = IoRegisterDeviceInterface(pdo, &interfaceGuid, NULL, &again);
    if (status != STATUS_OBJECT_NAME_EXISTS || !sameString(&first, &again)) failure = "duplicate registration";
    RtlInitUnicodeString(&reference, L"sub");
    if (!failure) {
        status = IoRegisterDeviceInterface(pdo, &interfaceGuid, &reference, &other);
        if (!NT_SUCCESS(status) || !other.Buffer || sameString(&first, &other)) failure = "reference string";
    }
    if (!failure) {
        UNICODE_STRING upper, copy = { 0, 0, NULL };
        RtlInitUnicodeString(&upper, L"SUB");
        status = IoRegisterDeviceInterface(pdo, &interfaceGuid, &upper, &copy);
        if (status != STATUS_OBJECT_NAME_EXISTS || !sameString(&other, &copy)) failure = "case-insensitive duplicate";
        if (copy.Buffer) RtlFreeUnicodeString(&copy);
    }
    if (!failure) {
        UNICODE_STRING bad = { 0, 0, NULL };
        RtlInitUnicodeString(&slash, L"s/b");
        RtlInitUnicodeString(&back, L"s\\b");
        if (IoRegisterDeviceInterface(pdo, &interfaceGuid, &slash, &bad) != STATUS_INVALID_DEVICE_REQUEST)
            failure = "slash in reference";
        else if (IoRegisterDeviceInterface(pdo, &interfaceGuid, &back, &bad) != STATUS_INVALID_DEVICE_REQUEST)
            failure = "backslash in reference";
        if (bad.Buffer) RtlFreeUnicodeString(&bad);
    }
    if (!failure) {
        status = IoSetDeviceInterfaceState(&first, TRUE);
        if (!NT_SUCCESS(status)) failure = "enable interface";
    }
    if (!failure) {
        status = IoOpenDeviceInterfaceRegistryKey(&first, KEY_READ | KEY_WRITE, &key);
        if (status != STATUS_SUCCESS || !key) failure = "IoOpenDeviceInterfaceRegistryKey";
    }
    if (!failure) {
        PVOID object = NULL;
        OBJECT_HANDLE_INFORMATION information;
        RtlInitUnicodeString(&value, L"WWXIO95");
        if (ZwSetValueKey(key, &value, 0, REG_DWORD, &data, sizeof(data)) != STATUS_SUCCESS) failure = "interface key set";
        else if (ZwQueryValueKey(key, &value, KeyValuePartialInformation, buffer, sizeof(buffer), &needed) != STATUS_SUCCESS ||
                 ((PKEY_VALUE_PARTIAL_INFORMATION)buffer)->DataLength != sizeof(data) ||
                 *(PULONG)((PKEY_VALUE_PARTIAL_INFORMATION)buffer)->Data != data)
            failure = "interface key read back";
        else if (ObReferenceObjectByHandle(key, KEY_SET_VALUE, NULL, KernelMode, &object, &information) != STATUS_SUCCESS ||
                 (information.GrantedAccess & (KEY_SET_VALUE | KEY_QUERY_VALUE)) != (KEY_SET_VALUE | KEY_QUERY_VALUE))
            failure = "interface key granted access";
        if (object) ObDereferenceObject(object);
        ZwDeleteValueKey(key, &value);
        ZwClose(key);
        key = NULL;
    }
    if (!failure) {
        status = IoOpenDeviceInterfaceRegistryKey(&first, KEY_READ, &key);
        if (status != STATUS_SUCCESS || !key) failure = "read-only interface key";
        else {
            PVOID object = NULL;
            status = ObReferenceObjectByHandle(key, KEY_SET_VALUE, NULL, UserMode, &object, NULL);
            if (NT_SUCCESS(status)) ObDereferenceObject(object);
            if (status != STATUS_INVALID_HANDLE) failure = "read-only key UserMode not refused";
            ZwClose(key);
        }
    }
    if (!failure) {
        status = IoOpenDeviceInterfaceRegistryKey(&first, KEY_READ | KEY_WRITE, &key);
        if (status != STATUS_SUCCESS || !key) failure = "keep: open interface key";
        else {
            failure = keepInterface(&first, key);
            ZwClose(key);
        }
    }
    IoSetDeviceInterfaceState(&first, FALSE);
    if (first.Buffer) RtlFreeUnicodeString(&first);
    if (again.Buffer) RtlFreeUnicodeString(&again);
    if (other.Buffer) RtlFreeUnicodeString(&other);
    return failure;
}

static const char *probeDeviceKey(PDEVICE_OBJECT pdo, ULONG which)
{
    HANDLE key = NULL;
    UNICODE_STRING value;
    ULONG data = 0x9500 + which, needed;
    UCHAR buffer[64];
    PVOID object = NULL;
    OBJECT_HANDLE_INFORMATION information;
    const char *failure = NULL;
    NTSTATUS status;

    status = IoOpenDeviceRegistryKey(pdo, which, KEY_READ | KEY_WRITE, &key);
    if (status != STATUS_SUCCESS || !key) return "open key";
    RtlInitUnicodeString(&value, L"WWXIO95Probe");
    if (ZwSetValueKey(key, &value, 0, REG_DWORD, &data, sizeof(data)) != STATUS_SUCCESS) failure = "set value";
    else if (ZwQueryValueKey(key, &value, KeyValuePartialInformation, buffer, sizeof(buffer), &needed) != STATUS_SUCCESS ||
             ((PKEY_VALUE_PARTIAL_INFORMATION)buffer)->Type != REG_DWORD ||
             ((PKEY_VALUE_PARTIAL_INFORMATION)buffer)->DataLength != sizeof(data) ||
             *(PULONG)((PKEY_VALUE_PARTIAL_INFORMATION)buffer)->Data != data)
        failure = "read back";
    else if (ObReferenceObjectByHandle(key, KEY_SET_VALUE, NULL, KernelMode, &object, &information) != STATUS_SUCCESS ||
             (information.GrantedAccess & (KEY_SET_VALUE | KEY_QUERY_VALUE)) != (KEY_SET_VALUE | KEY_QUERY_VALUE))
        failure = "granted access";
    if (!failure) {
        /* KernelMode keeps the type check: a key is not an event. */
        PVOID wrong = NULL;
        status = ObReferenceObjectByHandle(key, 0, *ExEventObjectType, KernelMode, &wrong, NULL);
        if (NT_SUCCESS(status)) ObDereferenceObject(wrong);
        if (status != STATUS_OBJECT_TYPE_MISMATCH) failure = "key referenced as an event";
    }
    if (!failure) {
        /* The device key and the driver key are different keys. */
        HANDLE other = NULL;
        ULONG otherType = which == PLUGPLAY_REGKEY_DEVICE ? PLUGPLAY_REGKEY_DRIVER : PLUGPLAY_REGKEY_DEVICE;
        if (IoOpenDeviceRegistryKey(pdo, otherType, KEY_READ, &other) == STATUS_SUCCESS && other) {
            if (ZwQueryValueKey(other, &value, KeyValuePartialInformation, buffer, sizeof(buffer), &needed) == STATUS_SUCCESS)
                failure = "device and driver keys are one key";
            ZwClose(other);
        }
    }
    if (object) ObDereferenceObject(object);
    ZwDeleteValueKey(key, &value);
    ZwClose(key);
    key = NULL;
    if (!failure) {
        status = IoOpenDeviceRegistryKey(pdo, which, KEY_READ, &key);
        if (status != STATUS_SUCCESS || !key) failure = "read-only open";
        else {
            status = ObReferenceObjectByHandle(key, KEY_SET_VALUE, NULL, UserMode, &object, NULL);
            if (NT_SUCCESS(status)) ObDereferenceObject(object);
            if (status != STATUS_INVALID_HANDLE) failure = "read-only key UserMode not refused";
            ZwClose(key);
        }
    }
    return failure;
}

static NTSTATUS NTAPI filterPnp(PDEVICE_OBJECT device, PIRP irp)
{
    FILTER_EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;

    if (stack->MinorFunction == IRP_MN_START_DEVICE) {
        KEVENT started;
        KeInitializeEvent(&started, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &started, TRUE, TRUE, TRUE);
        if (IoCallDriver(e->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&started, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status) && !startedProbes) {
            startedProbes = TRUE;
            if (restartLeg) {
                report("interface-persist", probePersistedInterface(e->Pdo));
                done();
                irp->IoStatus.Status = status;
                IoCompleteRequest(irp, IO_NO_INCREMENT);
                return status;
            }
            report("device-registry-key", probeDeviceKey(e->Pdo, PLUGPLAY_REGKEY_DEVICE));
            report("driver-registry-key", probeDeviceKey(e->Pdo, PLUGPLAY_REGKEY_DRIVER));
            report("device-interface", probeInterface(e->Pdo));
        }
        irp->IoStatus.Status = status;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }
    if (stack->MinorFunction == IRP_MN_QUERY_PNP_DEVICE_STATE && startedProbes && !restartLeg && !invalidateReported) {
        if (!invalidateIssued) {
            KIRQL old;
            /* The start-time query supplies the baseline. A second query
             * must arrive after this DISPATCH_LEVEL invalidation returns. */
            invalidateIssued = insideInvalidate = TRUE;
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            IoInvalidateDeviceState(e->Pdo);
            KeLowerIrql(old);
            insideInvalidate = FALSE;
        } else {
            invalidateReported = TRUE;
            report("invalidate-state", insideInvalidate ? "inline requery" :
                KeGetCurrentIrql() != PASSIVE_LEVEL ? "requery above PASSIVE_LEVEL" : NULL);
            probeVolatile();
            done();
        }
    }
    if (stack->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        PDEVICE_OBJECT lower = e->Lower;
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(lower, irp);
        IoDetachDevice(lower);
        IoDeleteDevice(device);
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI filterPower(PDEVICE_OBJECT device, PIRP irp)
{
    FILTER_EXT *e = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    FILTER_EXT *e;
    NTSTATUS status = IoCreateDevice(driver, sizeof(*e), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    e->Pdo = pdo;
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_DEVICE_REMOVED;
    }
    device->Flags |= e->Lower->Flags & (DO_POWER_PAGABLE | DO_POWER_INRUSH | DO_BUFFERED_IO | DO_DIRECT_IO);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WWXIO: AddDevice\r\n");
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
    if (liveDevice) {
        IoDeleteDevice(liveDevice);
        liveDevice = NULL;
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    restartLeg = restartProbeSelected();
    if (restartLeg) probeVolatileGone();
    driver->DriverUnload = unload;
    driver->MajorFunction[IRP_MJ_SHUTDOWN] = shutdownDispatch;
    driver->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = pingDispatch;
    driver->MajorFunction[IRP_MJ_READ] = readDispatch;
    driver->MajorFunction[IRP_MJ_PNP] = filterPnp;
    driver->MajorFunction[IRP_MJ_POWER] = filterPower;
    driver->DriverExtension->AddDevice = addDevice;
    if (restartLeg) return ENTRY_MARKER;
    report("shutdown-delete", probeShutdown(driver));
    report("timer-delete", probeTimer(driver));
    report("dereference", probeReferences(driver));
    report("async-direct", probeRead(driver, DO_DIRECT_IO));
    report("async-buffered", probeRead(driver, DO_BUFFERED_IO));
    report("zw-events", probeEvents());
    report("object-security", probeSecurity(driver));
    report("current-process", probeProcess());
    /* The informational status marks the reading and keeps B registered. */
    return ENTRY_MARKER;
}
