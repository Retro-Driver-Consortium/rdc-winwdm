/* Native IRP allocation provenance for hosted NT 3.x drivers (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/nt_legacy.h"
#include "hirp.h"

void WhLog(const char *format, ...);

NTKERNELAPI PVOID NTAPI ExAllocatePool(POOL_TYPE pool, SIZE_T bytes);
NTKERNELAPI PVOID NTAPI ExAllocatePoolWithQuota(POOL_TYPE pool, SIZE_T bytes);

#ifndef WK_AVS_TEST
/* NT 3.1 NTDDK.H 6610, 7322-7419; NT 3.51 10091, 10891-10988;
 * NT 4.0 11684, 12723-12828. The 2000 DDK uses the later field name. */
WK_STATIC_ASSERT(sizeof(IRP) == 0x70);
WK_STATIC_ASSERT(sizeof(IO_STACK_LOCATION) == 0x24);
WK_STATIC_ASSERT(FIELD_OFFSET(IRP, Size) == 0x02);
WK_STATIC_ASSERT(FIELD_OFFSET(IRP, StackCount) == 0x22);
WK_STATIC_ASSERT(FIELD_OFFSET(IRP, AllocationFlags) == 0x27);
/* MSVC 6.0 does not take a nested member path as a constant expression. */
#ifndef _MSC_VER
WK_STATIC_ASSERT(FIELD_OFFSET(IRP, Tail.Overlay.CurrentStackLocation) == 0x60);
#endif
#endif

#define WH_INVOKE_COMPLETION (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL)

typedef struct {
    PIRP Irp;
    USHORT Size;
    CCHAR StackCount;
    UCHAR Zoned;
    BOOLEAN Associated;
    BOOLEAN Armed;
    UCHAR Control;
    PIO_COMPLETION_ROUTINE Completion;
    PVOID Context;
} WH_IRP_ALLOCATION;

static WH_IRP_ALLOCATION allocations[WH_NT3_IRP_LIMIT];
static KSPIN_LOCK allocationLock;       /* zero is free */
static BOOLEAN fullLogged, shapeLogged;

/* Call with allocationLock held. */
static WH_IRP_ALLOCATION *findAllocation(PIRP irp)
{
    unsigned i;
    for (i = 0; i < WH_NT3_IRP_LIMIT; ++i)
        if (allocations[i].Irp == irp) return &allocations[i];
    return NULL;
}

static BOOLEAN recordAllocation(PIRP irp, BOOLEAN associated)
{
    WH_IRP_ALLOCATION *entry;
    BOOLEAN logFull = FALSE;
    KIRQL old;

    KeAcquireSpinLock(&allocationLock, &old);
    /* Native completion can free a packet without retiring its record. */
    entry = findAllocation(irp);
    if (!entry) entry = findAllocation(NULL);
    if (entry) {
        entry->Irp = irp;
        entry->Size = irp->Size;
        entry->StackCount = irp->StackCount;
        entry->Zoned = irp->AllocationFlags;
        entry->Associated = associated;
        entry->Armed = FALSE;
    } else if (!fullLogged) {
        fullLogged = TRUE;
        logFull = TRUE;
    }
    KeReleaseSpinLock(&allocationLock, old);
    if (logFull) WhLog("host: NT 3.x IRP provenance table full\n");

    return entry != NULL;
}

PIRP NTAPI WhNt3AllocateIrp(CCHAR count, BOOLEAN quota)
{
    PIRP irp = IoAllocateIrp(count, quota);
    USHORT bytes;

    if (!irp || recordAllocation(irp, FALSE) || !irp->AllocationFlags)
        return irp;

    /* Native free uses the zero allocator byte to select ExFreePool. */
    IoFreeIrp(irp);
    bytes = IoSizeOfIrp(count);
    if (quota) {
#if defined(_MSC_VER) && !defined(WK_AVS_TEST)
        /* IoAllocateIrp reports exhaustion with a null return. */
        __try {
#endif
            irp = (PIRP)ExAllocatePoolWithQuota(NonPagedPool, bytes);
#if defined(_MSC_VER) && !defined(WK_AVS_TEST)
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return NULL;
        }
#endif
    } else {
        irp = (PIRP)ExAllocatePool(NonPagedPool, bytes);
    }
    if (irp) {
        IoInitializeIrp(irp, bytes, count);
        irp->AllocationFlags = 0;
        /* This address can also match a stale native pool record. */
        recordAllocation(irp, FALSE);
    }
    return irp;
}

PIRP NTAPI WhNt3MakeAssociatedIrp(PIRP master, CCHAR count)
{
    PIRP irp = IoMakeAssociatedIrp(master, count);

    if (!irp || recordAllocation(irp, TRUE) || !irp->AllocationFlags)
        return irp;

    IoFreeIrp(irp);
    return NULL;
}

VOID NTAPI WkIoInitializeAllocatedIrp(PIRP irp, USHORT size, CCHAR count)
{
    WH_IRP_ALLOCATION *entry;
    UCHAR zoned = 0;
    BOOLEAN logShape = FALSE;
    KIRQL old;

    KeAcquireSpinLock(&allocationLock, &old);
    entry = findAllocation(irp);
    if (entry) {
        if (count > 0 && count <= entry->StackCount && size <= entry->Size &&
            size >= sizeof(IRP) + (unsigned)count * sizeof(IO_STACK_LOCATION) &&
            (!entry->Zoned || (count == 1) == (entry->StackCount == 1))) {
            zoned = entry->Zoned;
        } else if (!shapeLogged) {
            shapeLogged = TRUE;
            logShape = TRUE;
        }
    }
    KeReleaseSpinLock(&allocationLock, old);
    if (logShape) WhLog("host: NT 3.x IRP reinitialization outside allocation bounds or zone class\n");
    IoInitializeIrp(irp, size, count);
    if (zoned) irp->AllocationFlags = zoned;
}

/* Called with the lock held. Native free distinguishes one slot from all
 * other counts. Restore that class even if initialization could not. */
static VOID retireAllocation(WH_IRP_ALLOCATION *entry)
{
    PIRP irp = entry->Irp;
    irp->AllocationFlags = entry->Zoned;
    if (entry->Zoned && (irp->StackCount == 1) != (entry->StackCount == 1)) {
        if (irp->CurrentLocation > irp->StackCount)
            irp->CurrentLocation = (CCHAR)(entry->StackCount + 1);
        irp->StackCount = entry->StackCount;
    }
    entry->Irp = NULL;
}

VOID NTAPI WhNt3FreeIrp(PIRP irp)
{
    WH_IRP_ALLOCATION *entry;
    KIRQL old;

    KeAcquireSpinLock(&allocationLock, &old);
    entry = findAllocation(irp);
    if (entry) retireAllocation(entry);
    KeReleaseSpinLock(&allocationLock, old);
    IoFreeIrp(irp);
}

static NTSTATUS NTAPI completeAssociated(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_IRP_ALLOCATION *entry = (WH_IRP_ALLOCATION *)context;
    PIO_COMPLETION_ROUTINE routine;
    PIO_STACK_LOCATION top;
    PVOID originalContext;
    UCHAR control;
    KIRQL old;

    KeAcquireSpinLock(&allocationLock, &old);
    if (entry->Irp != irp) {
        KeReleaseSpinLock(&allocationLock, old);
        return STATUS_SUCCESS;
    }
    top = IoGetCurrentIrpStackLocation(irp) - 1;
    routine = entry->Completion;
    originalContext = entry->Context;
    control = entry->Control;
    top->CompletionRoutine = routine;
    top->Context = originalContext;
    entry->Armed = FALSE;
    KeReleaseSpinLock(&allocationLock, old);

    if (routine &&
        ((control & (NT_SUCCESS(irp->IoStatus.Status) ? SL_INVOKE_ON_SUCCESS : SL_INVOKE_ON_ERROR)) ||
         (irp->Cancel && (control & SL_INVOKE_ON_CANCEL)))) {
        /* A stopping callback may already have freed or resubmitted the IRP. */
        if (routine(device, irp, originalContext) == STATUS_MORE_PROCESSING_REQUIRED)
            return STATUS_MORE_PROCESSING_REQUIRED;
    }
    /* The last slot has unwound. Native completion can now free the IRP
     * and complete its master without going through the hosted free import. */
    KeAcquireSpinLock(&allocationLock, &old);
    if (entry->Irp == irp) retireAllocation(entry);
    KeReleaseSpinLock(&allocationLock, old);
    return STATUS_SUCCESS;
}

static VOID prepareAssociated(PIRP irp, BOOLEAN completing)
{
    WH_IRP_ALLOCATION *entry;
    PIO_STACK_LOCATION top;
    KIRQL old;

    if (!(irp->Flags & IRP_ASSOCIATED_IRP)) return;
    KeAcquireSpinLock(&allocationLock, &old);
    entry = findAllocation(irp);
    if (entry && entry->Associated) {
        if (completing && irp->CurrentLocation > irp->StackCount) {
            retireAllocation(entry);
        } else if (!entry->Armed) {
            /* Use the last slot completion can reach, even if the first
             * submission starts below it. Lower drivers can complete
             * asynchronously without calling any of the hosted imports. */
            top = (PIO_STACK_LOCATION)(irp + 1) + irp->StackCount - 1;
            entry->Completion = top->CompletionRoutine;
            entry->Context = top->Context;
            entry->Control = top->Control;
            entry->Armed = TRUE;
            top->CompletionRoutine = completeAssociated;
            top->Context = entry;
            top->Control = (UCHAR)(top->Control | WH_INVOKE_COMPLETION);
        }
    }
    KeReleaseSpinLock(&allocationLock, old);
}

NTSTATUS NTAPI WhNt3CallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    prepareAssociated(irp, FALSE);
    return IoCallDriver(device, irp);
}

NTSTATUS FASTCALL WhNt3CallDriverFast(PDEVICE_OBJECT device, PIRP irp)
{
    return WhNt3CallDriver(device, irp);
}

VOID NTAPI WhNt3CompleteRequest(PIRP irp, CCHAR boost)
{
    prepareAssociated(irp, TRUE);
    IoCompleteRequest(irp, boost);
}

VOID FASTCALL WhNt3CompleteRequestFast(PIRP irp, CCHAR boost)
{
    WhNt3CompleteRequest(irp, boost);
}
