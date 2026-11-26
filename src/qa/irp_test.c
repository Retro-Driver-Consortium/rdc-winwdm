/* Host test of kernel/irp.c: IoReuseIrp reinitializes an IRP through
 * IoInitializeIrp, keeps the allocator's flags and sets the status given.
 * The test supplies IoInitializeIrp, which the NT kernel and the VMM adapter
 * supply in the images, and records what IoReuseIrp hands it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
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

int main(void)
{
    IRP irp;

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
        printf("FAIL: %d of %d IRP reuse checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d IRP reuse checks: the packet is reinitialized with its own size and stack count, "
           "the allocator's flags are kept and the status given is set.\n", checks);
    return 0;
}
