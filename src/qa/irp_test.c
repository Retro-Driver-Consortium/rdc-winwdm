/* Host test of kernel/irp.c: IoReuseIrp reinitializes an IRP through
 * IoInitializeIrp, keeps the allocator's flags and sets the status given.
 * The test supplies IoInitializeIrp, which the NT kernel and the VMM adapter
 * supply in the images, and records what IoReuseIrp hands it.
 * WkIoInitializeAllocatedIrp, the host's IoInitializeIrp on NT 3.1 to 3.51,
 * is read against a model of those kernels' IRP lists and a pool tracker
 * that fails a free of anything that is not a live pool block.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ntddk.h"
#include "wdm_irp.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int initCalls;
static PIRP initIrp;
static USHORT initSize;
static CCHAR initCount;

/* As the kernel's: the packet body is cleared, the allocator's flags with it,
 * and the size and stack count are the ones given. The status the reuse sets
 * is written after this returns. */
VOID NTAPI IoInitializeIrp(PIRP irp, USHORT size, CCHAR count)
{
    ++initCalls;
    initIrp = irp;
    initSize = size;
    initCount = count;
    memset(irp, 0, sizeof(*irp));
    irp->Type = 6;
    irp->Size = size;
    irp->StackCount = count;
    irp->CurrentLocation = (CCHAR)(count + 1);
    irp->IoStatus.Information = 99;
}

static void fresh(PIRP irp, USHORT size, CCHAR count, UCHAR flags, NTSTATUS status)
{
    memset(irp, 0, sizeof(*irp));
    irp->Size = size;
    irp->StackCount = count;
    irp->CurrentLocation = (CCHAR)(count + 1);
    irp->AllocationFlags = flags;
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 7;
    irp->PendingReturned = 1;
    irp->Cancel = 1;
}

/* NT 3.1 to 3.51's packets: IoAllocateIrp takes one from the I/O
 * manager's list and sets the allocator's byte to 1, or takes one from pool
 * with the byte clear when the list is empty; IoFreeIrp puts a packet with
 * the byte set back on the list and gives any other to ExFreePool. */
#define LISTED 4
static IRP listed[LISTED];
static BOOLEAN listedFree[LISTED];
#define POOL 8
static void *pool[POOL];
static int badFrees, poolFrees;

static void *exAllocatePool(size_t bytes)
{
    int i;
    for (i = 0; i < POOL; ++i)
        if (!pool[i]) return pool[i] = calloc(1, bytes);
    return NULL;
}

/* The tracker: only the start of a live pool block may be freed. */
static void exFreePool(void *block)
{
    int i;
    for (i = 0; i < POOL; ++i)
        if (pool[i] && pool[i] == block) {
            free(pool[i]);
            pool[i] = NULL;
            ++poolFrees;
            return;
        }
    ++badFrees;
}

static PIRP ioAllocateIrp3(CCHAR count)
{
    PIRP irp = NULL;
    UCHAR fromList = 0;
    int i;
    for (i = 0; i < LISTED && !irp; ++i)
        if (listedFree[i]) {
            listedFree[i] = FALSE;
            irp = &listed[i];
            fromList = 1;
        }
    if (!irp && !(irp = exAllocatePool(sizeof(IRP)))) return NULL;
    IoInitializeIrp(irp, sizeof(IRP), count);
    irp->AllocationFlags = fromList;
    return irp;
}

static void ioFreeIrp3(PIRP irp)
{
    if (irp->AllocationFlags) listedFree[irp - listed] = TRUE;
    else exFreePool(irp);
}

static void resetModel(void)
{
    int i;
    for (i = 0; i < LISTED; ++i) listedFree[i] = TRUE;
    badFrees = poolFrees = 0;
}

static int listedCount(void)
{
    int i, n = 0;
    for (i = 0; i < LISTED; ++i) n += listedFree[i];
    return n;
}

static void allocatedIrps(void)
{
    PIRP irp, held[LISTED];
    IRP ownIrp;
    PIRP own = &ownIrp;
    int i;

    /* The fault: the kernel's IoInitializeIrp clears the byte of a listed
     * packet and its IoFreeIrp gives the list entry to ExFreePool. */
    resetModel();
    irp = ioAllocateIrp3(3);
    CHECK(irp == &listed[0] && irp->AllocationFlags == 1);
    IoInitializeIrp(irp, sizeof(IRP), 3);
    ioFreeIrp3(irp);
    CHECK(badFrees == 1);
    CHECK(listedCount() == LISTED - 1);

    /* The host's keeps it, however often the driver reinitializes, and the
     * packet goes back on the list. */
    resetModel();
    irp = ioAllocateIrp3(3);
    irp->Cancel = 1;
    irp->IoStatus.Status = STATUS_CANCELLED;
    WkIoInitializeAllocatedIrp(irp, sizeof(IRP), 3);
    CHECK(irp->AllocationFlags == 1);
    CHECK(irp->Cancel == 0 && irp->IoStatus.Status == STATUS_SUCCESS);
    CHECK(irp->Type == IO_TYPE_IRP && irp->Size == sizeof(IRP) && irp->StackCount == 3);
    WkIoInitializeAllocatedIrp(irp, sizeof(IRP), 3);
    CHECK(irp->AllocationFlags == 1);
    ioFreeIrp3(irp);
    CHECK(badFrees == 0 && poolFrees == 0);
    CHECK(listedCount() == LISTED);

    /* With the list empty the packet is pool; its clear byte stays clear and
     * ExFreePool is given the block it allocated. */
    resetModel();
    for (i = 0; i < LISTED; ++i) held[i] = ioAllocateIrp3(1);
    irp = ioAllocateIrp3(1);
    CHECK(irp && irp->AllocationFlags == 0);
    if (irp) {
        WkIoInitializeAllocatedIrp(irp, sizeof(IRP), 1);
        CHECK(irp->AllocationFlags == 0);
        ioFreeIrp3(irp);
    }
    for (i = 0; i < LISTED; ++i) {
        WkIoInitializeAllocatedIrp(held[i], sizeof(IRP), 1);
        ioFreeIrp3(held[i]);
    }
    CHECK(badFrees == 0 && poolFrees == 1);
    CHECK(listedCount() == LISTED);

    /* Memory of the driver's own that does not read as such a packet is
     * initialized as the kernel does, its byte cleared. */
    memset(own, 0xA5, sizeof(*own));
    WkIoInitializeAllocatedIrp(own, sizeof(IRP), 2);
    CHECK(own->AllocationFlags == 0);
    CHECK(own->Type == IO_TYPE_IRP && own->StackCount == 2);
    /* An IRP of another stack count or size is not taken as this one. */
    own->AllocationFlags = 1;
    WkIoInitializeAllocatedIrp(own, sizeof(IRP), 4);
    CHECK(own->AllocationFlags == 0);
    own->AllocationFlags = 1;
    own->Size = sizeof(IRP) - 1;
    WkIoInitializeAllocatedIrp(own, sizeof(IRP), 4);
    CHECK(own->AllocationFlags == 0);
}

int main(void)
{
    IRP irp;

    allocatedIrps();

    /* A packet with flags, a size and a stack count of its own. */
    fresh(&irp, 0x1234, 7, 0xAA, (NTSTATUS)0x7FFFFFFF);
    initCalls = 0;
    initIrp = NULL;
    WkIoReuseIrp(&irp, (NTSTATUS)0xC0000001L);
    CHECK(initCalls == 1);
    CHECK(initIrp == &irp);
    CHECK(initSize == 0x1234);
    CHECK(initCount == 7);
    CHECK(irp.Size == 0x1234);
    CHECK(irp.StackCount == 7);
    CHECK(irp.AllocationFlags == 0xAA);
    CHECK(irp.IoStatus.Status == (NTSTATUS)0xC0000001L);
    CHECK(irp.IoStatus.Information == 99);
    CHECK(irp.PendingReturned == 0);
    CHECK(irp.Cancel == 0);

    /* Flags of zero are kept as zero, and a success status stays as given. */
    fresh(&irp, 0x00FF, 1, 0x00, (NTSTATUS)0xC0000001L);
    WkIoReuseIrp(&irp, STATUS_SUCCESS);
    CHECK(initSize == 0x00FF && initCount == 1);
    CHECK(irp.AllocationFlags == 0x00);
    CHECK(irp.IoStatus.Status == STATUS_SUCCESS);
    CHECK(irp.IoStatus.Information == 99);

    /* Every allocator flag bit and the largest stack count. */
    fresh(&irp, 0xFFFF, 127, 0xFF, STATUS_SUCCESS);
    WkIoReuseIrp(&irp, STATUS_CANCELLED);
    CHECK(initSize == 0xFFFF && initCount == 127);
    CHECK(irp.AllocationFlags == 0xFF);
    CHECK(irp.IoStatus.Status == STATUS_CANCELLED);

    /* A second reuse takes the packet as the first left it. */
    fresh(&irp, 0x0100, 3, 0x5A, (NTSTATUS)0x40000000L);
    WkIoReuseIrp(&irp, STATUS_SUCCESS);
    CHECK(irp.AllocationFlags == 0x5A);
    WkIoReuseIrp(&irp, (NTSTATUS)0x80000005L);
    CHECK(initCalls == 5);
    CHECK(initSize == 0x0100 && initCount == 3);
    CHECK(irp.AllocationFlags == 0x5A);
    CHECK(irp.IoStatus.Status == (NTSTATUS)0x80000005L);

    if (failures) {
        printf("FAIL: %d of %d IRP reuse and initialization checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d IRP reuse and initialization checks: the packet is reinitialized with its own size and "
           "stack count, the allocator's flags are kept and the status given is set; on NT 3.1 to 3.51 a listed "
           "packet a driver reinitializes goes back to the list and the pool tracker sees no bad free.\n", checks);
    return 0;
}
