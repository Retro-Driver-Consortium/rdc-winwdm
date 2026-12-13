/* Windows 98 family guest probe: held XP imports, namely the interlocked
 * lists, attached device, IRQL, tick count, queued spin locks, IoCallDriver
 * and the interlocked zone extension.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/wdxpqlock.h"
#define PROBE "WWE9A1"
#include "wwxpe9.h"

extern ULONG (NTAPI *_imp__ExInterlockedAddUlong)(PULONG, ULONG, PKSPIN_LOCK);
extern PLIST_ENTRY (NTAPI *_imp__ExInterlockedInsertHeadList)(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK);
extern PLIST_ENTRY (NTAPI *_imp__ExInterlockedInsertTailList)(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK);
extern PLIST_ENTRY (NTAPI *_imp__ExInterlockedRemoveHeadList)(PLIST_ENTRY, PKSPIN_LOCK);
extern PDEVICE_OBJECT (NTAPI *_imp__IoGetAttachedDevice)(PDEVICE_OBJECT);
extern VOID (NTAPI *_imp__KeLowerIrql)(KIRQL);
extern KIRQL (NTAPI *_imp__KeRaiseIrqlToSynchLevel)(VOID);
extern VOID (NTAPI *_imp__KeQueryTickCount)(PLARGE_INTEGER);
extern WK_XP_QUEUE_ACQUIRE _imp__KeAcquireInStackQueuedSpinLock;
extern WK_XP_QUEUE_RELEASE _imp__KeReleaseInStackQueuedSpinLock;
extern WK_XP_QUEUE_ACQUIRE _imp__KeAcquireInStackQueuedSpinLockAtDpcLevel;
extern WK_XP_QUEUE_RELEASE _imp__KeReleaseInStackQueuedSpinLockFromDpcLevel;
extern KIRQL (FASTCALL *_imp__KeAcquireSpinLockRaiseToSynch)(PKSPIN_LOCK);
extern NTSTATUS (NTAPI *_imp__KeDelayExecutionThread)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
extern NTSTATUS (NTAPI *_imp__IoCallDriver)(PDEVICE_OBJECT, PIRP);
extern NTSTATUS (NTAPI *_imp__ExInitializeZone)(PZONE_HEADER, ULONG, PVOID, ULONG);
extern NTSTATUS (NTAPI *_imp__ExInterlockedExtendZone)(PZONE_HEADER, PVOID, ULONG, PKSPIN_LOCK);

static ULONGLONG segments[8];
static ULONG dispatches;

static NTSTATUS NTAPI Dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    ++dispatches;
    CHECK(IoGetCurrentIrpStackLocation(irp)->DeviceObject == device);
    return STATUS_SUCCESS;
}

static void Interlocked(void)
{
    LIST_ENTRY list, a, b;
    KSPIN_LOCK spin;
    ULONG value = 7;

    KeInitializeSpinLock(&spin);
    InitializeListHead(&list);
    CHECK(_imp__ExInterlockedAddUlong(&value, 4, &spin) == 7 && value == 11);
    CHECK(_imp__ExInterlockedInsertHeadList(&list, &a, &spin) == NULL);
    CHECK(_imp__ExInterlockedInsertTailList(&list, &b, &spin) == &a);
    CHECK(_imp__ExInterlockedRemoveHeadList(&list, &spin) == &a);
    CHECK(_imp__ExInterlockedRemoveHeadList(&list, &spin) == &b);
    CHECK(_imp__ExInterlockedRemoveHeadList(&list, &spin) == NULL && IsListEmpty(&list));

    /* The DDK macros generate static C calls to the native Exf spellings. */
    InitializeListHead(&list);
    CHECK(ExInterlockedAddUlong(&value, 3, &spin) == 11 && value == 14);
    CHECK(ExInterlockedInsertHeadList(&list, &a, &spin) == NULL);
    CHECK(ExInterlockedInsertTailList(&list, &b, &spin) == &a);
    CHECK(ExInterlockedRemoveHeadList(&list, &spin) == &a);
    CHECK(ExInterlockedRemoveHeadList(&list, &spin) == &b);
    CHECK(ExInterlockedRemoveHeadList(&list, &spin) == NULL && IsListEmpty(&list));
}

static void IrqlAndTicks(void)
{
    KSPIN_LOCK queued, dpc, ordinary;
    KLOCK_QUEUE_HANDLE handle;
    LARGE_INTEGER before, after, delay;
    KIRQL initial, old, raised, atDpc, afterDpc;
    NTSTATUS status;

    KeInitializeSpinLock(&queued);
    KeInitializeSpinLock(&dpc);
    KeInitializeSpinLock(&ordinary);
    initial = KeGetCurrentIrql();
    _imp__KeAcquireInStackQueuedSpinLock(&queued, &handle);
    raised = KeGetCurrentIrql();
    old = handle.OldIrql;
    _imp__KeReleaseInStackQueuedSpinLock(&handle);
    CHECK(old == initial && raised == DISPATCH_LEVEL && KeGetCurrentIrql() == initial);

    old = _imp__KeRaiseIrqlToSynchLevel();
    raised = KeGetCurrentIrql();
    _imp__KeLowerIrql(old);
    CHECK(old == initial && raised == DISPATCH_LEVEL && KeGetCurrentIrql() == initial);

    KeRaiseIrql(DISPATCH_LEVEL, &old);
    _imp__KeAcquireInStackQueuedSpinLockAtDpcLevel(&dpc, &handle);
    atDpc = KeGetCurrentIrql();
    _imp__KeReleaseInStackQueuedSpinLockFromDpcLevel(&handle);
    afterDpc = KeGetCurrentIrql();
    _imp__KeLowerIrql(old);
    CHECK(atDpc == DISPATCH_LEVEL && afterDpc == atDpc && KeGetCurrentIrql() == initial);

    old = _imp__KeAcquireSpinLockRaiseToSynch(&ordinary);
    raised = KeGetCurrentIrql();
    LOG("synch acquire old", old);
    LOG("synch acquire raised", raised);
    LOG("initial", initial);
    KeReleaseSpinLock(&ordinary, old);
    LOG("irql after release", KeGetCurrentIrql());
    CHECK(old == initial && raised == DISPATCH_LEVEL && KeGetCurrentIrql() == initial);

    _imp__KeQueryTickCount(&before);
    delay.QuadPart = -2500000;
    status = _imp__KeDelayExecutionThread(KernelMode, FALSE, &delay);
    LOG("delay status", status);
    CHECK(status == STATUS_SUCCESS);
    _imp__KeQueryTickCount(&after);
    CHECK(after.QuadPart > before.QuadPart);
}

static void Stack(PDRIVER_OBJECT driver)
{
    PDEVICE_OBJECT base, top;
    PIRP irp;
    NTSTATUS status;

    driver->MajorFunction[IRP_MJ_FLUSH_BUFFERS] = Dispatch;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &base);
    CHECK(NT_SUCCESS(status));
    if (!NT_SUCCESS(status))
        return;
    base->Flags &= ~DO_DEVICE_INITIALIZING;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &top);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        top->Flags &= ~DO_DEVICE_INITIALIZING;
        CHECK(_imp__IoGetAttachedDevice(base) == base);
        if (IoAttachDeviceToDeviceStack(top, base) == base) {
            CHECK(_imp__IoGetAttachedDevice(base) == top);
            irp = IoAllocateIrp(top->StackSize, FALSE);
            CHECK(irp != NULL);
            if (irp) {
                IoGetNextIrpStackLocation(irp)->MajorFunction = IRP_MJ_FLUSH_BUFFERS;
                CHECK(_imp__IoCallDriver(top, irp) == STATUS_SUCCESS && dispatches == 1);
                IoFreeIrp(irp);
            }
            IoDetachDevice(base);
        } else {
            CHECK(FALSE);
        }
        IoDeleteDevice(top);
    }
    IoDeleteDevice(base);
}

static void Zone(void)
{
    ZONE_HEADER zone;
    KSPIN_LOCK spin;
    PUCHAR first = (PUCHAR)segments;
    PUCHAR second = first + 24;
    PVOID one, two;
    KIRQL before = KeGetCurrentIrql();

    KeInitializeSpinLock(&spin);
    if (_imp__ExInitializeZone(&zone, 16, first, 24) == STATUS_SUCCESS) {
        CHECK(_imp__ExInterlockedExtendZone(&zone, second, 40, &spin) == STATUS_SUCCESS);
        CHECK(KeGetCurrentIrql() == before);
        one = ExAllocateFromZone(&zone);
        two = ExAllocateFromZone(&zone);
        CHECK(one == second + 24 && two == second + 8 && zone.TotalSegmentSize == 64);
    } else {
        CHECK(FALSE);
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)registry;
    BEGIN();
    Interlocked();
    IrqlAndTicks();
    Stack(driver);
    Zone();
    FINISH();
}

