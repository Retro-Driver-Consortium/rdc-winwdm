/* NT 3.x IRP allocation shims for hosted drivers.
 *
 * NT 3.1 to 3.51 give IoAllocateIrp packets from two zones, one for single
 * slot packets and one for larger ones, and mark them with AllocationFlags
 * 1; IoFreeIrp picks the pool, the small zone or the large zone from
 * AllocationFlags and StackCount alone. IoInitializeIrp zeroes the packet,
 * flags included. A WDM driver that reinitializes its own allocation would
 * so send zone memory to the pool free, or to the other zone. The shims
 * below record each zone packet the hosted driver obtains and put its
 * allocator header back before the kernel frees it.
 *
 * Written clean-room from public sources only: the retail NT 3.1 and 3.51
 * NTOSKRNL.EXE exports IoFreeIrp, IoAllocateIrp and IoInitializeIrp
 * (disassembled); the public DDK NTDDK.H IRP layout and IoSizeOfIrp;
 * Microsoft Learn (IoInitializeIrp, ExAllocatePoolWithQuota); ReactOS 0.4.16
 * ntoskrnl/io/iomgr/irp.c (IofCompleteRequest); and the host's interface,
 * its callers and src/qa/irp_test.c. See docs/testing/avstream-nt-camera.md.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HOST
#include "host.h"
#else
#include "../kernel/nt_legacy.h"
void WhLog(const char *format, ...);
NTSTATUS WhCallDriver(PDEVICE_OBJECT device, PIRP irp);
PVOID NTAPI ExAllocatePoolWithQuota(POOL_TYPE pool, SIZE_T bytes);
#endif
#include "hirp.h"

#define INVOKE_ALL (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL)

typedef struct {
    PIRP Irp;                   /* NULL: the record is free */
    ULONG Serial;
    UCHAR AllocFlags;           /* the header the allocator returned */
    USHORT AllocSize;
    CCHAR AllocCount;
    UCHAR SeenFlags;            /* the header as the shim last left it */
    USHORT SeenSize;
    CCHAR SeenCount;
    BOOLEAN Logged;             /* "zone class" already reported */
    BOOLEAN Armed;              /* the wrapper holds Slot */
    PIO_STACK_LOCATION Slot;
    PIO_COMPLETION_ROUTINE Routine;
    PVOID Context;
    UCHAR Control;
} WH_NT3_RECORD;

static WH_NT3_RECORD records[WH_NT3_IRP_LIMIT];
static KSPIN_LOCK recordLock;   /* zero is the initialized state */
static ULONG nextSerial;
static BOOLEAN poolLogged, associatedLogged;

static NTSTATUS NTAPI provenanceWrapper(PDEVICE_OBJECT device, PIRP irp, PVOID context);

static PIO_STACK_LOCATION slotOf(PIRP irp, CCHAR index)
{
    return (PIO_STACK_LOCATION)(irp + 1) + index;
}

static BOOLEAN oneZone(CCHAR count) { return count == 1; }

/* Serials only tell one record's lifetime from the next. The counter wraps
 * after 2^32 records and skips 0, which marks a free record; a wrapped
 * serial could only collide with a record still live after four billion
 * later allocations. */
static ULONG newSerial(void)
{
    if (++nextSerial == 0) ++nextSerial;
    return nextSerial;
}

/* Caller holds the lock. */
static WH_NT3_RECORD *byIrp(PIRP irp)
{
    unsigned i;
    for (i = 0; i < WH_NT3_IRP_LIMIT; ++i)
        if (records[i].Irp == irp) return &records[i];
    return NULL;
}

static WH_NT3_RECORD *bySerial(ULONG serial)
{
    unsigned i;
    if (!serial) return NULL;
    for (i = 0; i < WH_NT3_IRP_LIMIT; ++i)
        if (records[i].Irp && records[i].Serial == serial) return &records[i];
    return NULL;
}

static void retire(WH_NT3_RECORD *r)
{
    r->Irp = NULL;
    r->Serial = 0;
    r->Armed = FALSE;
}

/* The record still describes what the owner holds. */
static BOOLEAN current(WH_NT3_RECORD *r, PIRP irp)
{
    if (irp->AllocationFlags != r->SeenFlags || irp->Size != r->SeenSize ||
        irp->StackCount != r->SeenCount)
        return FALSE;
    if (r->Armed && (r->Slot->CompletionRoutine != provenanceWrapper ||
                     r->Slot->Context != (PVOID)(ULONG_PTR)r->Serial))
        return FALSE;
    return TRUE;
}

/* The record for irp if it is valid; a stale one is dropped. Lock held. */
static WH_NT3_RECORD *validRecord(PIRP irp)
{
    WH_NT3_RECORD *r = byIrp(irp);
    if (r && !current(r, irp)) {
        retire(r);
        r = NULL;
    }
    return r;
}

/* The allocator's header; endWalk also leaves the completion walk past the
 * top slot, so the kernel's loop ends and its free routes correctly. */
static void restoreHeader(WH_NT3_RECORD *r, PIRP irp, BOOLEAN endWalk)
{
    irp->AllocationFlags = r->AllocFlags;
    irp->Size = r->AllocSize;
    irp->StackCount = r->AllocCount;
    if (endWalk) {
        irp->CurrentLocation = (CCHAR)(r->AllocCount + 1);
        irp->Tail.Overlay.CurrentStackLocation = slotOf(irp, r->AllocCount);
    }
}

/* Lock held; the top slot is StackCount - 1. */
static void arm(WH_NT3_RECORD *r, PIRP irp)
{
    PIO_STACK_LOCATION top = slotOf(irp, (CCHAR)(irp->StackCount - 1));
    r->Slot = top;
    /* Completion leaves the routine in a popped slot; an owner that submits
     * again without a new one must not have the wrapper chain to itself. */
    r->Routine = top->CompletionRoutine == provenanceWrapper ? NULL : top->CompletionRoutine;
    r->Context = top->Context;
    r->Control = top->Control;
    top->CompletionRoutine = provenanceWrapper;
    top->Context = (PVOID)(ULONG_PTR)r->Serial;
    top->Control |= INVOKE_ALL;
    r->Armed = TRUE;
}

/* For WhNt3UnwrapSlot: the slot is live and its owner wants it back. */
static void disarm(WH_NT3_RECORD *r)
{
    r->Slot->CompletionRoutine = r->Routine;
    r->Slot->Context = r->Context;
    r->Slot->Control = r->Control;
    r->Armed = FALSE;
}

/* FALSE when the table is full. */
static BOOLEAN record(PIRP irp)
{
    WH_NT3_RECORD *r;
    KIRQL old;
    unsigned i;

    KeAcquireSpinLock(&recordLock, &old);
    r = byIrp(irp);
    for (i = 0; !r && i < WH_NT3_IRP_LIMIT; ++i)
        if (!records[i].Irp) r = &records[i];
    if (r) {
        r->Irp = irp;
        r->Serial = newSerial();
        r->AllocFlags = r->SeenFlags = irp->AllocationFlags;
        r->AllocSize = r->SeenSize = irp->Size;
        r->AllocCount = r->SeenCount = irp->StackCount;
        r->Logged = FALSE;
        r->Armed = FALSE;
        r->Slot = NULL;
    }
    KeReleaseSpinLock(&recordLock, old);
    return r != NULL;
}

/* Once per boot for each path. */
static void logFull(BOOLEAN associated)
{
    BOOLEAN first;
    KIRQL old;
    KeAcquireSpinLock(&recordLock, &old);
    if (associated) {
        first = !associatedLogged;
        associatedLogged = TRUE;
    } else {
        first = !poolLogged;
        poolLogged = TRUE;
    }
    KeReleaseSpinLock(&recordLock, old);
    if (!first) return;
    if (associated)
        WhLog("NT 3.x IRP provenance table full (%u records); associated packets go unrecorded\n",
              (unsigned)WH_NT3_IRP_LIMIT);
    else
        WhLog("NT 3.x IRP provenance table full (%u records); using pool packets\n",
              (unsigned)WH_NT3_IRP_LIMIT);
}

/* The quota allocation raises on failure (Microsoft Learn). */
static PVOID poolPacket(SIZE_T bytes, BOOLEAN quota)
{
    PVOID block = NULL;
    if (!quota) return ExAllocatePool(NonPagedPool, bytes);
#ifdef WK_HOST
    __try {
        block = ExAllocatePoolWithQuota(NonPagedPool, bytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        block = NULL;
    }
#else
    block = ExAllocatePoolWithQuota(NonPagedPool, bytes);
#endif
    return block;
}

PIRP NTAPI WhNt3AllocateIrp(CCHAR count, BOOLEAN quota)
{
    USHORT size;
    PIRP irp = IoAllocateIrp(count, quota);

    if (!irp || !irp->AllocationFlags || record(irp)) return irp;
    /* Table full: give the zone packet back and use an unmarked one. */
    IoFreeIrp(irp);
    logFull(FALSE);
    size = IoSizeOfIrp(count);
    irp = (PIRP)poolPacket(size, quota);
    if (irp) IoInitializeIrp(irp, size, count);
    return irp;
}

PIRP NTAPI WhNt3MakeAssociatedIrp(PIRP master, CCHAR count)
{
    PIRP irp = IoMakeAssociatedIrp(master, count);
    if (irp && irp->AllocationFlags && !record(irp)) logFull(TRUE);
    return irp;
}

VOID NTAPI WkIoInitializeAllocatedIrp(PIRP irp, USHORT size, CCHAR count)
{
    WH_NT3_RECORD *r;
    BOOLEAN logClass = FALSE;
    ULONG serial = 0;
    CCHAR from = 0;
    KIRQL old;

    KeAcquireSpinLock(&recordLock, &old);
    r = validRecord(irp);
    if (r) serial = r->Serial;
    KeReleaseSpinLock(&recordLock, old);

    IoInitializeIrp(irp, size, count);
    if (!serial) return;

    KeAcquireSpinLock(&recordLock, &old);
    r = bySerial(serial);
    if (r && r->Irp == irp) {
        r->Armed = FALSE;   /* the initialization cleared every slot */
        if (oneZone(count) == oneZone(r->AllocCount)) {
            irp->AllocationFlags = r->AllocFlags;
        } else if (!r->Logged) {
            r->Logged = TRUE;
            logClass = TRUE;
            from = r->AllocCount;
        }
        r->SeenFlags = irp->AllocationFlags;
        r->SeenSize = irp->Size;
        r->SeenCount = irp->StackCount;
    }
    KeReleaseSpinLock(&recordLock, old);
    if (logClass)
        WhLog("NT 3.x IRP %p reinitialized outside its zone class (%d to %d slots)\n",
              (PVOID)irp, (int)from, (int)count);
}

VOID NTAPI WhNt3FreeIrp(PIRP irp)
{
    WH_NT3_RECORD *r;
    KIRQL old;

    KeAcquireSpinLock(&recordLock, &old);
    r = validRecord(irp);
    if (r) {
        restoreHeader(r, irp, FALSE);
        retire(r);
    }
    KeReleaseSpinLock(&recordLock, old);
    IoFreeIrp(irp);
}

static NTSTATUS NTAPI provenanceWrapper(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    ULONG serial = (ULONG)(ULONG_PTR)context;
    PIO_COMPLETION_ROUTINE routine;
    PVOID original;
    UCHAR control;
    NTSTATUS status = STATUS_SUCCESS;
    WH_NT3_RECORD *r;
    KIRQL old;

    KeAcquireSpinLock(&recordLock, &old);
    r = bySerial(serial);
    if (!r || r->Irp != irp || !r->Armed) {
        KeReleaseSpinLock(&recordLock, old);
        return STATUS_SUCCESS;
    }
    routine = r->Routine;
    original = r->Context;
    control = r->Control;
    /* The kernel has popped the slot; nothing is written back into it. */
    r->Armed = FALSE;
    KeReleaseSpinLock(&recordLock, old);

    if (routine &&
        ((control & (NT_SUCCESS(irp->IoStatus.Status) ? SL_INVOKE_ON_SUCCESS : SL_INVOKE_ON_ERROR)) ||
         (irp->Cancel && (control & SL_INVOKE_ON_CANCEL))))
        status = routine(device, irp, original);
    if (status == STATUS_MORE_PROCESSING_REQUIRED) return status;

    /* The kernel goes on to free or hand off the packet. */
    KeAcquireSpinLock(&recordLock, &old);
    r = bySerial(serial);
    if (r && r->Irp == irp) {
        restoreHeader(r, irp, TRUE);
        retire(r);
    }
    KeReleaseSpinLock(&recordLock, old);
    return status;
}

NTSTATUS NTAPI WhNt3CallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    WH_NT3_RECORD *r;
    KIRQL old;

    if (irp->CurrentLocation == irp->StackCount + 1) {
        KeAcquireSpinLock(&recordLock, &old);
        r = validRecord(irp);
        if (r && !r->Armed) arm(r, irp);
        KeReleaseSpinLock(&recordLock, old);
    }
    return WhCallDriver(device, irp);
}

NTSTATUS FASTCALL WhNt3CallDriverFast(PDEVICE_OBJECT device, PIRP irp)
{
    return WhNt3CallDriver(device, irp);
}

VOID NTAPI WhNt3CompleteRequest(PIRP irp, CCHAR boost)
{
    WH_NT3_RECORD *r;
    KIRQL old;

    KeAcquireSpinLock(&recordLock, &old);
    r = validRecord(irp);
    if (r && !r->Armed) {
        if (irp->CurrentLocation <= irp->StackCount) {
            arm(r, irp);
        } else {
            restoreHeader(r, irp, TRUE);
            retire(r);
        }
    }
    KeReleaseSpinLock(&recordLock, old);
    IoCompleteRequest(irp, boost);
}

VOID FASTCALL WhNt3CompleteRequestFast(PIRP irp, CCHAR boost)
{
    WhNt3CompleteRequest(irp, boost);
}

VOID WhNt3UnwrapSlot(PIRP irp, PIO_STACK_LOCATION slot)
{
    WH_NT3_RECORD *r;
    KIRQL old;

    if (slot->CompletionRoutine != provenanceWrapper) return;
    KeAcquireSpinLock(&recordLock, &old);
    r = bySerial((ULONG)(ULONG_PTR)slot->Context);
    if (r && r->Irp == irp && r->Armed && r->Slot == slot) disarm(r);
    KeReleaseSpinLock(&recordLock, old);
}
