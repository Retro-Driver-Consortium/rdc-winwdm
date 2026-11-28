/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * One question 502 case per image. The guest loader passes a private
 * WKW120 export while the public registration remains held.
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
#define HELD L"KeReadStateEvent"
typedef LONG (NTAPI *READ_STATE)(PRKEVENT);

static BOOLEAN probe(PVOID target)
{
    READ_STATE readState = (READ_STATE)target;
    KEVENT event;
    LONG initial, signaled, reset, beforeSet, beforeReset;

    KeInitializeEvent(&event, NotificationEvent, FALSE);
    initial = readState(&event);
    beforeSet = KeSetEvent(&event, IO_NO_INCREMENT, FALSE);
    signaled = readState(&event);
    beforeReset = KeResetEvent(&event);
    reset = readState(&event);
    value("initial", initial);
    value("before-set", beforeSet);
    value("signaled", signaled);
    value("before-reset", beforeReset);
    value("reset", reset);
    return initial == 0 && beforeSet == 0 && signaled == 1 &&
        beforeReset == 1 && reset == 0;
}
#elif Q502_CASE == 2
#define TARGET "KeRemoveByKeyDeviceQueueIfBusy"
#define HELD L"KeRemoveByKeyDeviceQueueIfBusy"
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
#define HELD L"IoReuseIrp"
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
#if Q502_CASE == 4
#define TARGET "IoCreateNotificationEvent"
#define HELD L"IoCreateNotificationEvent"
#define EVENT_NAME L"\\BaseNamedObjects\\WkQ502Notification"
#define SECOND_WAIT STATUS_SUCCESS
#else
#define TARGET "IoCreateSynchronizationEvent"
#define HELD L"IoCreateSynchronizationEvent"
#define EVENT_NAME L"\\BaseNamedObjects\\WkQ502Synchronization"
#define SECOND_WAIT STATUS_TIMEOUT
#endif
typedef PKEVENT (NTAPI *CREATE_EVENT)(PUNICODE_STRING, PHANDLE);

static BOOLEAN probe(PVOID target)
{
    CREATE_EVENT create = (CREATE_EVENT)target;
    UNICODE_STRING name;
    HANDLE first = NULL, second = NULL;
    PKEVENT event, reopened;
    LARGE_INTEGER zero;
    NTSTATUS closedFirst, closedSecond, resetWait, firstWait, secondWait;
    LONG initial;
    BOOLEAN ok = FALSE;

    zero.QuadPart = 0;
    RtlInitUnicodeString(&name, EVENT_NAME);
    event = create(&name, &first);
    value("first-opened", event != NULL && first != NULL);
    if (!event || !first)
        return FALSE;

    initial = KeResetEvent(event);
    value("initial-signaled", initial);
    reopened = create(&name, &second);
    value("same-object", reopened == event);
    value("distinct-handles", second != NULL && second != first);
    if (reopened == event && second && second != first) {
        closedFirst = ZwClose(first);
        value("close-first", closedFirst);
        if (NT_SUCCESS(closedFirst)) {
            first = NULL;
            resetWait = KeWaitForSingleObject(reopened, Executive, KernelMode, FALSE, &zero);
            KeSetEvent(reopened, IO_NO_INCREMENT, FALSE);
            firstWait = KeWaitForSingleObject(reopened, Executive, KernelMode, FALSE, &zero);
            secondWait = KeWaitForSingleObject(reopened, Executive, KernelMode, FALSE, &zero);
            value("wait-after-reopen", resetWait);
            value("wait-after-set", firstWait);
            value("wait-again", secondWait);
            ok = initial == 1 && resetWait == STATUS_TIMEOUT && firstWait == STATUS_SUCCESS &&
                secondWait == SECOND_WAIT;
        }
    }
    if (second && reopened && second != first) {
        closedSecond = ZwClose(second);
        value("close-second", closedSecond);
        ok = ok && NT_SUCCESS(closedSecond);
    }
    if (first)
        ZwClose(first);
    return ok;
}
#elif Q502_CASE == 6
#define TARGET "ZwDeleteValueKey"
#define HELD L"ZwDeleteValueKey"
typedef NTSTATUS (NTAPI *DELETE_VALUE)(HANDLE, PUNICODE_STRING);

static BOOLEAN checkValue(HANDLE key, PUNICODE_STRING name, BOOLEAN present, ULONG expected)
{
    ULONG data[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG))/sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)data;
    ULONG used;
    NTSTATUS status = ZwQueryValueKey(key, name, KeyValuePartialInformation,
        info, sizeof(data), &used);
    value("query-status", status);
    if (!present)
        return status == STATUS_OBJECT_NAME_NOT_FOUND;
    if (!NT_SUCCESS(status) || used < sizeof(data) ||
        info->Type != REG_DWORD || info->DataLength != sizeof(ULONG))
        return FALSE;
    value("query-dword", data[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)/sizeof(ULONG)]);
    return data[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)/sizeof(ULONG)] == expected;
}

static BOOLEAN probe(PVOID target)
{
    DELETE_VALUE deleteValue = (DELETE_VALUE)target;
    UNICODE_STRING path, native, wrapper, control;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG disposition, data = 0x502;
    NTSTATUS status, removed, closed;
    BOOLEAN ok = FALSE;

    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\Software\\WkQ502Scratch");
    RtlInitUnicodeString(&native, L"NativeHandle");
    RtlInitUnicodeString(&wrapper, L"Wrapper");
    RtlInitUnicodeString(&control, L"Keep");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwCreateKey(&key, KEY_ALL_ACCESS, &attributes, 0, NULL,
        REG_OPTION_NON_VOLATILE, &disposition);
    value("create-key", status);
    if (!NT_SUCCESS(status))
        return FALSE;
    if (disposition != REG_CREATED_NEW_KEY) {
        ZwClose(key);
        return FALSE;
    }

    if (NT_SUCCESS(ZwSetValueKey(key, &native, 0, REG_DWORD, &data, sizeof(data))) &&
        NT_SUCCESS(ZwSetValueKey(key, &wrapper, 0, REG_DWORD, &data, sizeof(data))) &&
        NT_SUCCESS(ZwSetValueKey(key, &control, 0, REG_DWORD, &data, sizeof(data))) &&
        checkValue(key, &native, TRUE, data) && checkValue(key, &wrapper, TRUE, data)) {
        status = RtlDeleteRegistryValue(RTL_REGISTRY_HANDLE, (PCWSTR)key, native.Buffer);
        value("rtl-with-handle", status);
        ok = NT_SUCCESS(status) && checkValue(key, &native, FALSE, 0) &&
            checkValue(key, &wrapper, TRUE, data);
        status = deleteValue(key, &wrapper);
        value("zw-with-handle", status);
        ok = NT_SUCCESS(status) && checkValue(key, &wrapper, FALSE, 0) &&
            checkValue(key, &control, TRUE, data) && ok;
    }
    removed = ZwDeleteKey(key);
    closed = ZwClose(key);
    value("delete-fixture-key", removed);
    value("close-fixture-key", closed);
    return NT_SUCCESS(removed) && NT_SUCCESS(closed) && ok;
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
    RtlInitUnicodeString(&name, HELD);
    ok = target && address && *address == 0x7FFFFFFFUL && !lookup(&name);
    if (!ok)
        return 0;
    report("Q502 BEGIN " TARGET "\r\n");
    ok = probe(target);
    report(ok ? "Q502 PASS " TARGET "\r\n" : "Q502 FAIL " TARGET "\r\n");
    return ok;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    return STATUS_SUCCESS;
}
