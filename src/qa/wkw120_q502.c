/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * One question 502 case per image. The event-state image binds the public
 * WKW120 export. Every case checks its public lookup.
 */
#include <ntddk.h>

typedef void (__cdecl *REPORT)(const char *);
typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);

static REPORT report;

static void value(const char *label, ULONG n)
{
    static const char digits[] = "0123456789ABCDEF";
    char text[11];
    unsigned i;

    text[0] = '0';
    text[1] = 'x';
    text[10] = 0;
    for (i = 0; i != 8; ++i)
        text[i + 2] = digits[(n >> (28 - 4*i)) & 15];
    report("Q502 VALUE ");
    report(label);
    report(" ");
    report(text);
    report("\r\n");
}

#if Q502_CASE == 1
#define TARGET "KeReadStateEvent"
#define PUBLIC L"KeReadStateEvent"

static BOOLEAN eventState(BOOLEAN atDispatch)
{
    KEVENT notification, synchronization;
    LARGE_INTEGER zero;
    KIRQL old = PASSIVE_LEVEL, level;
    UCHAR notificationType, synchronizationType;
    LONG initial, signaled, reset, beforeSet, beforeReset;
    NTSTATUS initialWait, signaledWait, resetWait, consumedWait;
    LONG syncFirst, syncSecond, syncConsumed;

    zero.QuadPart = 0;
    KeInitializeEvent(&notification, NotificationEvent, FALSE);
    KeInitializeEvent(&synchronization, SynchronizationEvent, TRUE);
    notificationType = notification.Header.Type;
    synchronizationType = synchronization.Header.Type;
    value("event-state-requested-irql", atDispatch ? DISPATCH_LEVEL : PASSIVE_LEVEL);
    if (atDispatch)
        KeRaiseIrql(DISPATCH_LEVEL, &old);
    level = KeGetCurrentIrql();

    initial = KeReadStateEvent(&notification);
    initialWait = KeWaitForSingleObject(&notification, Executive, KernelMode, FALSE, &zero);
    beforeSet = KeSetEvent(&notification, IO_NO_INCREMENT, FALSE);
    signaled = KeReadStateEvent(&notification);
    /* Waiting on a notification event leaves its signal set. */
    signaledWait = KeWaitForSingleObject(&notification, Executive, KernelMode, FALSE, &zero);
    beforeReset = KeResetEvent(&notification);
    reset = KeReadStateEvent(&notification);
    resetWait = KeWaitForSingleObject(&notification, Executive, KernelMode, FALSE, &zero);
    syncFirst = KeReadStateEvent(&synchronization);
    syncSecond = KeReadStateEvent(&synchronization);
    consumedWait = KeWaitForSingleObject(&synchronization, Executive, KernelMode, FALSE, &zero);
    syncConsumed = KeReadStateEvent(&synchronization);

    if (atDispatch)
        KeLowerIrql(old);
    value("event-state-irql", level);
    value("notification-type", notificationType);
    value("synchronization-type", synchronizationType);
    value("initial", initial);
    value("before-set", beforeSet);
    value("signaled", signaled);
    value("before-reset", beforeReset);
    value("reset", reset);
    value("initial-native-wait", initialWait);
    value("signaled-native-wait", signaledWait);
    value("reset-native-wait", resetWait);
    value("sync-first-read", syncFirst);
    value("sync-second-read", syncSecond);
    value("sync-native-wait", consumedWait);
    value("sync-consumed", syncConsumed);
    return level == (atDispatch ? DISPATCH_LEVEL : PASSIVE_LEVEL) &&
        initial == 0 && beforeSet == 0 && signaled == 1 &&
        beforeReset == 1 && reset == 0 && initialWait == STATUS_TIMEOUT &&
        signaledWait == STATUS_SUCCESS && resetWait == STATUS_TIMEOUT &&
        syncFirst == 1 && syncSecond == 1 && consumedWait == STATUS_SUCCESS && syncConsumed == 0;
}

static BOOLEAN probe(PVOID target)
{
    BOOLEAN passive, dispatch;

    (void)target;
    passive = eventState(FALSE);
    dispatch = eventState(TRUE);
    return passive && dispatch;
}

#elif Q502_CASE == 2
#define TARGET "KeRemoveByKeyDeviceQueueIfBusy"
#define PUBLIC L"KeRemoveByKeyDeviceQueueIfBusy"
typedef PKDEVICE_QUEUE_ENTRY (NTAPI *REMOVE_BUSY)(PKDEVICE_QUEUE, ULONG);

static BOOLEAN removeIs(REMOVE_BUSY removeBusy, PKDEVICE_QUEUE queue, ULONG key,
    PKDEVICE_QUEUE_ENTRY expected, BOOLEAN busy)
{
    PKDEVICE_QUEUE_ENTRY entry = removeBusy(queue, key);
    BOOLEAN ok = entry == expected && queue->Busy == busy &&
        (!expected || !expected->Inserted);
    value("remove-matches", ok);
    value("busy", queue->Busy);
    return ok;
}

static BOOLEAN probe(PVOID target)
{
    REMOVE_BUSY removeBusy = (REMOVE_BUSY)target;
    KDEVICE_QUEUE queue;
    KDEVICE_QUEUE_ENTRY owner, low, middle, high;
    KIRQL old;
    BOOLEAN ok;

    KeInitializeDeviceQueue(&queue);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    ok = !queue.Busy && removeIs(removeBusy, &queue, 15, NULL, FALSE) &&
        !KeInsertByKeyDeviceQueue(&queue, &owner, 0) && queue.Busy &&
        KeInsertByKeyDeviceQueue(&queue, &high, 30) &&
        KeInsertByKeyDeviceQueue(&queue, &low, 10) &&
        KeInsertByKeyDeviceQueue(&queue, &middle, 20) &&
        removeIs(removeBusy, &queue, 15, &middle, TRUE) &&
        removeIs(removeBusy, &queue, 40, &low, TRUE) &&
        removeIs(removeBusy, &queue, 30, &high, TRUE) &&
        removeIs(removeBusy, &queue, 0, NULL, FALSE) &&
        removeIs(removeBusy, &queue, 0, NULL, FALSE);
    KeLowerIrql(old);
    value("queue-sequence", ok);
    return ok;
}
#elif Q502_CASE == 3
#define TARGET "IoReuseIrp"
#define PUBLIC L"IoReuseIrp"
typedef VOID (NTAPI *REUSE)(PIRP, NTSTATUS);

static BOOLEAN reuseChecks(REUSE reuse, CCHAR count, BOOLEAN chargeQuota)
{
    PIRP irp = IoAllocateIrp(count, chargeQuota);
    PIO_STACK_LOCATION slot;
    UCHAR origin;
    USHORT size;
    BOOLEAN ok;

    if (!irp)
        return FALSE;
    origin = irp->AllocationFlags;
    size = irp->Size;
    IoSetNextIrpStackLocation(irp);
    slot = IoGetCurrentIrpStackLocation(irp);
    slot->MajorFunction = IRP_MJ_READ;
    irp->IoStatus.Information = 19;
    irp->Cancel = TRUE;

    reuse(irp, STATUS_NOT_SUPPORTED);
    value("origin-before", origin);
    value("origin-after", irp->AllocationFlags);
    value("stack-count", irp->StackCount);
    value("current-location", irp->CurrentLocation);
    value("status", irp->IoStatus.Status);
    ok = irp->AllocationFlags == origin && irp->Size == size &&
        irp->StackCount == count && irp->CurrentLocation == count + 1 &&
        IoGetNextIrpStackLocation(irp) == slot && !slot->MajorFunction &&
        irp->IoStatus.Status == STATUS_NOT_SUPPORTED &&
        !irp->IoStatus.Information && !irp->Cancel;
    /* Free through NTKERN with the original allocator information even
     * when a check finds that reuse changed it. */
    if (!ok) {
        irp->AllocationFlags = origin;
        irp->Size = size;
        irp->StackCount = count;
    }
    IoFreeIrp(irp);
    value("native-free-returned", 1);
    return ok;
}

static BOOLEAN probe(PVOID target)
{
    REUSE reuse = (REUSE)target;
    BOOLEAN small = reuseChecks(reuse, 1, FALSE);
    BOOLEAN quota = reuseChecks(reuse, 4, TRUE);
    return small && quota;
}
#elif Q502_CASE == 4 || Q502_CASE == 5
/* NTKERN on the 98 family has no BaseNamedObjects directory. */
#if Q502_CASE == 4
#define TARGET "IoCreateNotificationEvent"
#define PUBLIC L"IoCreateNotificationEvent"
#define EVENT_NAME L"\\WkQ502Notification"
#define EVENT_TYPE_NATIVE NotificationEvent
#define SECOND_WAIT STATUS_SUCCESS
#else
#define TARGET "IoCreateSynchronizationEvent"
#define PUBLIC L"IoCreateSynchronizationEvent"
#define EVENT_NAME L"\\WkQ502Synchronization"
#define EVENT_TYPE_NATIVE SynchronizationEvent
#define SECOND_WAIT STATUS_TIMEOUT
#endif
typedef PKEVENT (NTAPI *CREATE_EVENT)(PUNICODE_STRING, PHANDLE);

typedef LONG (NTAPI *READ_STATE)(PRKEVENT);

/* The 2000 DDK omits this declaration. See WDK 7.1 inc/ddk/ntifs.h. */
NTSTATUS NTAPI ZwCreateEvent(PHANDLE handle, ACCESS_MASK access,
    POBJECT_ATTRIBUTES attributes, EVENT_TYPE type, BOOLEAN state);

static void diagnoseNativeOpen(PUNICODE_STRING name)
{
    OBJECT_ATTRIBUTES attributes;
    HANDLE handle = NULL;
    PVOID event = NULL;
    NTSTATUS status;

    InitializeObjectAttributes(&attributes, name, OBJ_CASE_INSENSITIVE | OBJ_OPENIF, NULL, NULL);
    status = ZwCreateEvent(&handle, EVENT_ALL_ACCESS, &attributes, EVENT_TYPE_NATIVE, TRUE);
    value("native-create-event", status);
    value("native-create-handle", handle != NULL);
    if (!NT_SUCCESS(status) || !handle)
        return;
    status = ObReferenceObjectByHandle(handle, EVENT_ALL_ACCESS, *ExEventObjectType,
        KernelMode, &event, NULL);
    value("native-reference-event", status);
    value("native-reference-object", event != NULL);
    if (NT_SUCCESS(status) && event)
        ObDereferenceObject(event);
    value("native-close-event", ZwClose(handle));
}

static BOOLEAN probe(PVOID target, LOOKUP lookup)
{
    CREATE_EVENT create = (CREATE_EVENT)target;
    UNICODE_STRING name;
    HANDLE first = NULL, second = NULL;
    PKEVENT event, reopened;
    LARGE_INTEGER zero;
    NTSTATUS closedFirst, closedSecond, resetWait, firstWait, secondWait;
    READ_STATE readState;
    LONG initial, signaled, reset, set;
    BOOLEAN ok = FALSE;

    zero.QuadPart = 0;
    RtlInitUnicodeString(&name, L"KeReadStateEvent");
    readState = (READ_STATE)lookup(&name);
    value("public-event-state", readState != NULL);
    if (!readState)
        return FALSE;
    RtlInitUnicodeString(&name, EVENT_NAME);
    event = create(&name, &first);
    value("first-object", event != NULL);
    value("first-handle", first != NULL);
    if (!event || !first) {
        /* A failed wrapper reference already closes any handle it got. */
        diagnoseNativeOpen(&name);
        return FALSE;
    }

    value("named-type", event->Header.Type);
    signaled = readState(event);
    initial = KeResetEvent(event);
    value("named-read-signaled", signaled);
    value("initial-signaled", initial);
    reopened = create(&name, &second);
    value("second-object", reopened != NULL);
    value("second-handle", second != NULL);
    value("same-object", reopened == event);
    value("distinct-handles", second != NULL && second != first);
    if (!reopened || !second)
        diagnoseNativeOpen(&name);
    if (reopened == event && second && second != first) {
        closedFirst = ZwClose(first);
        value("close-first", closedFirst);
        if (NT_SUCCESS(closedFirst)) {
            first = NULL;
            reset = readState(reopened);
            resetWait = KeWaitForSingleObject(reopened, Executive, KernelMode, FALSE, &zero);
            KeSetEvent(reopened, IO_NO_INCREMENT, FALSE);
            set = readState(reopened);
            firstWait = KeWaitForSingleObject(reopened, Executive, KernelMode, FALSE, &zero);
            secondWait = KeWaitForSingleObject(reopened, Executive, KernelMode, FALSE, &zero);
            value("named-read-reset", reset);
            value("named-read-after-set", set);
            value("wait-after-reopen", resetWait);
            value("wait-after-set", firstWait);
            value("wait-again", secondWait);
            ok = signaled == 1 && initial == 1 && reset == 0 && set == 1 &&
                resetWait == STATUS_TIMEOUT &&
                firstWait == STATUS_SUCCESS && secondWait == SECOND_WAIT;
        }
    }
    if (second && reopened && second != first) {
        closedSecond = ZwClose(second);
        value("close-second", closedSecond);
        ok = ok && NT_SUCCESS(closedSecond);
    }
    if (first)
        value("cleanup-first", ZwClose(first));
    return ok;
}
#elif Q502_CASE == 6
#define TARGET "ZwDeleteValueKey"
#define PUBLIC L"ZwDeleteValueKey"
typedef NTSTATUS (NTAPI *DELETE_VALUE)(HANDLE, PUNICODE_STRING);

static BOOLEAN checkValue(const char *label, HANDLE key, PUNICODE_STRING name,
    BOOLEAN present, ULONG expected)
{
    ULONG data[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG))/sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)data;
    ULONG used = 0;
    NTSTATUS status = ZwQueryValueKey(key, name, KeyValuePartialInformation,
        info, sizeof(data), &used);
    value(label, status);
    value("query-length", used);
    if (!present)
        return status == STATUS_OBJECT_NAME_NOT_FOUND;
    if (!NT_SUCCESS(status) || used < sizeof(data))
        return FALSE;
    value("query-type", info->Type);
    value("query-data-length", info->DataLength);
    if (info->Type != REG_DWORD || info->DataLength != sizeof(ULONG))
        return FALSE;
    value("query-dword", data[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)/sizeof(ULONG)]);
    return data[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)/sizeof(ULONG)] == expected;
}

static BOOLEAN setValue(const char *label, HANDLE key, PUNICODE_STRING name, ULONG data)
{
    NTSTATUS status = ZwSetValueKey(key, name, 0, REG_DWORD, &data, sizeof(data));
    value(label, status);
    return NT_SUCCESS(status);
}

static NTSTATUS closeDeleteHandle(HANDLE key, PUNICODE_STRING control, const char *label)
{
    ULONG data[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG))/sizeof(ULONG)];
    ULONG used;
    NTSTATUS status;

    /* Native deletion can consume the handle. Check before trying to close it. */
    status = ZwQueryValueKey(key, control, KeyValuePartialInformation,
        data, sizeof(data), &used);
    if (status != STATUS_INVALID_HANDLE)
        status = ZwClose(key);
    value(label, status);
    return status;
}

static BOOLEAN probe(PVOID target)
{
    DELETE_VALUE deleteValue = (DELETE_VALUE)target;
    UNICODE_STRING path, native, wrapper, control, longName;
    WCHAR longData[201];
    ULONG i;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key = NULL, deleteKey = NULL;
    ULONG disposition = 0xFFFFFFFFUL, data = 0x502;
    NTSTATUS status, removed, closed;
    BOOLEAN nativeOk = FALSE, wrapperOk = FALSE;
    BOOLEAN nativeBefore, wrapperBefore, nativeDeleted, wrapperKept, wrapperDeleted, controlKept;
    NTSTATUS deleted, deleteClosed;

    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\Software\\WkQ502Scratch");
    RtlInitUnicodeString(&native, L"NativeHandle");
    RtlInitUnicodeString(&wrapper, L"Wrapper");
    RtlInitUnicodeString(&control, L"Keep");
    RtlInitUnicodeString(&longName, L"LongSz");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    /* Establish fixture ownership without relying on the create disposition. */
    status = ZwOpenKey(&key, KEY_ALL_ACCESS, &attributes);
    value("open-before-create", status);
    if (NT_SUCCESS(status)) {
        if (key)
            value("close-existing-key", ZwClose(key));
        return FALSE;
    }
    if (status != STATUS_OBJECT_NAME_NOT_FOUND && status != STATUS_OBJECT_PATH_NOT_FOUND)
        return FALSE;
    key = NULL;
    status = ZwCreateKey(&key, KEY_ALL_ACCESS, &attributes, 0, NULL,
        REG_OPTION_NON_VOLATILE, &disposition);
    value("create-key", status);
    value("create-disposition", disposition);
    value("create-handle", key != NULL);
    if (!NT_SUCCESS(status) || !key)
        return FALSE;

    if (setValue("set-native", key, &native, data) &&
        setValue("set-wrapper", key, &wrapper, data) &&
        setValue("set-control", key, &control, data)) {
        nativeBefore = checkValue("query-native-before", key, &native, TRUE, data);
        wrapperBefore = checkValue("query-wrapper-before", key, &wrapper, TRUE, data);
        /* Keep the fixture handle for queries and cleanup after either deletion. */
        status = ZwOpenKey(&deleteKey, KEY_ALL_ACCESS, &attributes);
        value("open-native-delete-handle", status);
        if (NT_SUCCESS(status) && deleteKey) {
            deleted = RtlDeleteRegistryValue(RTL_REGISTRY_HANDLE, (PCWSTR)deleteKey, native.Buffer);
            value("rtl-with-handle", deleted);
            deleteClosed = closeDeleteHandle(deleteKey, &control, "native-handle-close-status");
            nativeDeleted = checkValue("query-native-deleted", key, &native, FALSE, 0);
            wrapperKept = checkValue("query-wrapper-kept", key, &wrapper, TRUE, data);
            nativeOk = nativeBefore && NT_SUCCESS(deleted) && nativeDeleted &&
                wrapperKept && (NT_SUCCESS(deleteClosed) || deleteClosed == STATUS_INVALID_HANDLE);
        }

        deleteKey = NULL;
        status = ZwOpenKey(&deleteKey, KEY_ALL_ACCESS, &attributes);
        value("open-wrapper-delete-handle", status);
        if (NT_SUCCESS(status) && deleteKey) {
            deleted = deleteValue(deleteKey, &wrapper);
            value("zw-with-handle", deleted);
            deleteClosed = closeDeleteHandle(deleteKey, &control, "wrapper-handle-close-status");
            wrapperDeleted = checkValue("query-wrapper-deleted", key, &wrapper, FALSE, 0);
            controlKept = checkValue("query-control-kept", key, &control, TRUE, data);
            wrapperOk = wrapperBefore && NT_SUCCESS(deleted) && wrapperDeleted &&
                controlKept && NT_SUCCESS(deleteClosed);
        }
    }
    /* A delete of a value that is not there: NAME_NOT_FOUND, and the wrapper
     * closed its own private handle (a query on the caller's handle still works). */
    {
        UNICODE_STRING missing;
        ULONG scratch[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG))/sizeof(ULONG)];
        ULONG used2;
        RtlInitUnicodeString(&missing, L"NoSuchValue502");
        deleted = deleteValue(key, &missing);
        value("missing-delete", deleted);
        status = ZwQueryValueKey(key, &control, KeyValuePartialInformation, scratch, sizeof(scratch), &used2);
        value("caller-handle-after-missing-delete", status);
        wrapperOk = wrapperOk && deleted == STATUS_OBJECT_NAME_NOT_FOUND && NT_SUCCESS(status);
    }
    for (i = 0; i < sizeof(longData) / sizeof(longData[0]) - 1; ++i)
        longData[i] = L'X';
    longData[i] = 0;
    status = ZwSetValueKey(key, &longName, 0, REG_SZ, longData, sizeof(longData));
    value("long-sz-set", status);
    if (NT_SUCCESS(status)) {
        deleted = deleteValue(key, &longName);
        value("long-sz-delete", deleted);
        wrapperDeleted = checkValue("long-sz-gone", key, &longName, FALSE, 0);
        controlKept = checkValue("query-control-after-long-sz", key, &control, TRUE, data);
        wrapperOk = wrapperOk && NT_SUCCESS(deleted) && wrapperDeleted && controlKept;
    } else {
        wrapperOk = FALSE;
    }
    removed = ZwDeleteKey(key);
    value("delete-fixture-key", removed);
    closed = closeDeleteHandle(key, &control, "close-fixture-key");
    return NT_SUCCESS(removed) && (NT_SUCCESS(closed) || closed == STATUS_INVALID_HANDLE) &&
        nativeOk && wrapperOk;
}
#else
#error Select exactly one question 502 case.
#endif

const char *__cdecl WkQ502Name(void)
{
    return TARGET;
}

int __cdecl WkQ502Run(PVOID target, LOOKUP lookup, REPORT emit)
{
    UNICODE_STRING name;
    PULONG address;
    BOOLEAN ok;

    report = emit;
    value("entry-irql", KeGetCurrentIrql());
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return 0;
    RtlInitUnicodeString(&name, L"MmHighestUserAddress");
    address = (PULONG)lookup(&name);
    value("published-data", address ? *address : 0);
    ok = target && address && *address == 0x7FFFFFFFUL;
    RtlInitUnicodeString(&name, PUBLIC);
#if Q502_CASE == 1
    ok = ok && lookup(&name) == target && (PVOID)KeReadStateEvent == target;
#else
    /* Every question 502 name is released: the public lookup answers the export. */
    ok = ok && lookup(&name) == target;
#endif
    value("public-binding", ok);
    if (!ok)
        return 0;
    report("Q502 BEGIN " TARGET "\r\n");
#if Q502_CASE == 4 || Q502_CASE == 5
    ok = probe(target, lookup);
#else
    ok = probe(target);
#endif
    report(ok ? "Q502 PASS " TARGET "\r\n" : "Q502 FAIL " TARGET "\r\n");
    return ok;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    return STATUS_SUCCESS;
}
