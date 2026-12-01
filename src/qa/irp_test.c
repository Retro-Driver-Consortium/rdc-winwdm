/* Host tests of native IRP allocation and reuse. The allocator model keeps
 * the two NT 3.x zone classes separate from native and private pool blocks.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "ntddk.h"
#include "wdm_irp.h"
#include "../host/hirp.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

typedef struct {
    IRP Irp;
    IO_STACK_LOCATION Stack[127];
} PACKET;

static USHORT packetSize(CCHAR count)
{
    return (USHORT)(sizeof(IRP) + (unsigned)count * sizeof(IO_STACK_LOCATION));
}

static int initCalls, held, fullLogs, shapeLogs;
static PIRP initIrp;
static USHORT initSize;
static CCHAR initCount;
static KIRQL irql;

VOID NTAPI KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    (void)lock;
    CHECK(!held && irql <= 2);
    *old = irql;
    irql = 2;
    held = 1;
}

VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    (void)lock;
    CHECK(held && irql == 2);
    held = 0;
    irql = old;
}

void WhLog(const char *format, ...)
{
    CHECK(!held);
    if (strstr(format, "table full")) ++fullLogs;
    else if (strstr(format, "zone class")) ++shapeLogs;
    else CHECK(0);
}

VOID NTAPI IoInitializeIrp(PIRP irp, USHORT size, CCHAR count)
{
    CHECK(!held);
    ++initCalls;
    initIrp = irp;
    initSize = size;
    initCount = count;
    memset(irp, 0, size);
    irp->Type = IO_TYPE_IRP;
    irp->Size = size;
    irp->StackCount = count;
    irp->CurrentLocation = (CCHAR)(count + 1);
    irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)(irp + 1) + count;
    irp->IoStatus.Information = 99;
}

enum OWNER { AVAILABLE, ONE_ZONE, MANY_ZONE, NATIVE_POOL, PRIVATE_POOL };
static PACKET packets[WH_NT3_IRP_LIMIT + 2];
static enum OWNER owners[WH_NT3_IRP_LIMIT + 2];
static enum OWNER nativeOwner = MANY_ZONE;
static BOOLEAN nativeFails, quotaSeen, poolFails;
static int poolCalls, quotaPoolCalls;
static SIZE_T poolBytes;
static int badFrees, zoneFrees, poolFrees;
static PIRP masterSeen;

static PIRP allocate(CCHAR count, enum OWNER owner)
{
    unsigned i;
    for (i = 0; i < sizeof(owners) / sizeof(owners[0]); ++i) {
        if (owners[i] == AVAILABLE) {
            PIRP irp = &packets[i].Irp;
            owners[i] = owner;
            IoInitializeIrp(irp, packetSize(count), count);
            irp->AllocationFlags = (owner == ONE_ZONE || owner == MANY_ZONE);
            return irp;
        }
    }
    return NULL;
}

PIRP NTAPI IoAllocateIrp(CCHAR count, BOOLEAN quota)
{
    CHECK(!held);
    quotaSeen = quota;
    if (nativeFails) return NULL;
    return allocate(count, nativeOwner == MANY_ZONE && count == 1 ? ONE_ZONE : nativeOwner);
}

PVOID NTAPI ExAllocatePool(POOL_TYPE pool, SIZE_T bytes)
{
    PIRP irp;

    CHECK(!held && pool == NonPagedPool);
    ++poolCalls;
    poolBytes = bytes;
    if (poolFails) return NULL;
    irp = allocate(1, NATIVE_POOL);
    if (irp) irp->AllocationFlags = 0xff;
    return irp;
}

PVOID NTAPI ExAllocatePoolWithQuota(POOL_TYPE pool, SIZE_T bytes)
{
    ++quotaPoolCalls;
    return ExAllocatePool(pool, bytes);
}

PIRP NTAPI IoMakeAssociatedIrp(PIRP master, CCHAR count)
{
    PIRP irp = IoAllocateIrp(count, FALSE);
    masterSeen = master;
    if (irp) irp->Flags = IRP_ASSOCIATED_IRP;
    return irp;
}

static void release(PIRP irp, enum OWNER owner)
{
    unsigned i;
    for (i = 0; i < sizeof(owners) / sizeof(owners[0]); ++i) {
        if (irp == &packets[i].Irp && owner == owners[i]) {
            owners[i] = AVAILABLE;
            if (owner == ONE_ZONE || owner == MANY_ZONE) ++zoneFrees;
            if (owner == NATIVE_POOL) ++poolFrees;
            return;
        }
    }
    ++badFrees;
}

VOID NTAPI IoFreeIrp(PIRP irp)
{
    CHECK(!held);
    release(irp, irp->AllocationFlags ? (irp->StackCount == 1 ? ONE_ZONE : MANY_ZONE) : NATIVE_POOL);
}

NTSTATUS NTAPI IoCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    CHECK(!held && irp->CurrentLocation > 1);
    --irp->CurrentLocation;
    --irp->Tail.Overlay.CurrentStackLocation;
    return STATUS_SUCCESS;
}

VOID NTAPI IoCompleteRequest(PIRP irp, CCHAR boost)
{
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    (void)boost;
    CHECK(!held);
    while (irp->CurrentLocation <= irp->StackCount) {
        ++irp->CurrentLocation;
        stack = irp->Tail.Overlay.CurrentStackLocation++;
        if (stack->CompletionRoutine &&
            ((stack->Control & (NT_SUCCESS(irp->IoStatus.Status) ? SL_INVOKE_ON_SUCCESS : SL_INVOKE_ON_ERROR)) ||
             (irp->Cancel && (stack->Control & SL_INVOKE_ON_CANCEL)))) {
            stack->Control = 0;
            status = stack->CompletionRoutine(NULL, irp, stack->Context);
            if (status == STATUS_MORE_PROCESSING_REQUIRED) return;
        }
    }
    if (irp->Flags & IRP_ASSOCIATED_IRP) IoFreeIrp(irp);
}

static void allocatedIrps(void)
{
    PACKET embedded;
    PIRP irp, reused;
    irql = 2;

    /* A shape match gives no information about either caller-owned buffer. */
    IoInitializeIrp(&embedded.Irp, packetSize(2), 2);
    embedded.Irp.AllocationFlags = 1;
    embedded.Stack[1].Control = 0xff;
    WkIoInitializeAllocatedIrp(&embedded.Irp, packetSize(2), 2);
    CHECK(!embedded.Irp.AllocationFlags && !embedded.Stack[1].Control);
    irp = allocate(2, PRIVATE_POOL);
    irp->AllocationFlags = 1;
    WkIoInitializeAllocatedIrp(irp, packetSize(2), 2);
    CHECK(!irp->AllocationFlags);
    release(irp, PRIVATE_POOL);

    irp = WhNt3AllocateIrp(3, TRUE);
    CHECK(irp && quotaSeen && irp->AllocationFlags);
    if (!irp) return;
    irp->Cancel = 1;
    WkIoInitializeAllocatedIrp(irp, packetSize(3), 3);
    CHECK(irp->AllocationFlags == 1 && !irp->Cancel);
    WkIoInitializeAllocatedIrp(irp, packetSize(2), 2);
    CHECK(irp->AllocationFlags == 1 && irp->Size == packetSize(2) && irp->StackCount == 2);
    WhNt3FreeIrp(irp);
    CHECK(zoneFrees == 1 && !badFrees);

    /* Recycle the same backing address through a different allocator. */
    reused = allocate(3, PRIVATE_POOL);
    CHECK(reused == irp);
    reused->AllocationFlags = 1;
    WkIoInitializeAllocatedIrp(reused, packetSize(3), 3);
    CHECK(!reused->AllocationFlags);
    release(reused, PRIVATE_POOL);

    irp = WhNt3AllocateIrp(3, FALSE);
    CHECK(irp && !quotaSeen);
    if (!irp) return;
    WkIoInitializeAllocatedIrp(irp, packetSize(1), 1);
    CHECK(!irp->AllocationFlags && irp->StackCount == 1 && shapeLogs == 1);
    WkIoInitializeAllocatedIrp(irp, packetSize(1), 1);
    CHECK(!irp->AllocationFlags && shapeLogs == 1);
    WhNt3FreeIrp(irp);
    CHECK(zoneFrees == 2 && !badFrees);

    /* Native fallback leaves a live pool allocation straightforward to free. */
    nativeOwner = NATIVE_POOL;
    irp = WhNt3AllocateIrp(2, FALSE);
    CHECK(irp && !irp->AllocationFlags);
    if (!irp) return;
    irp->AllocationFlags = 1;
    WkIoInitializeAllocatedIrp(irp, packetSize(1), 1);
    CHECK(!irp->AllocationFlags);
    WhNt3FreeIrp(irp);
    CHECK(poolFrees == 1 && !badFrees && irql == 2);
    nativeOwner = MANY_ZONE;
    irql = 0;
}

static int callbacks;
static BOOLEAN stopCompletion, freeOnCompletion;

static NTSTATUS NTAPI completed(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    CHECK(!held && context == &callbacks);
    ++callbacks;
    if (freeOnCompletion) WhNt3FreeIrp(irp);
    return stopCompletion ? STATUS_MORE_PROCESSING_REQUIRED : STATUS_SUCCESS;
}

static void registerCompletion(PIRP irp, UCHAR control)
{
    PIO_STACK_LOCATION top = (PIO_STACK_LOCATION)(irp + 1) + irp->StackCount - 1;
    top->CompletionRoutine = completed;
    top->Context = &callbacks;
    top->Control = control;
}

static void checkRetired(PIRP irp)
{
    PIRP reused = allocate(2, PRIVATE_POOL);
    CHECK(reused == irp);
    reused->AllocationFlags = 1;
    WkIoInitializeAllocatedIrp(reused, packetSize(2), 2);
    CHECK(!reused->AllocationFlags);
    release(reused, PRIVATE_POOL);
}

static void associatedIrps(void)
{
    PACKET master;
    PIRP irp;
    int before = zoneFrees;

    irp = WhNt3MakeAssociatedIrp(&master.Irp, 2);
    CHECK(irp && masterSeen == &master.Irp && irp->Flags == IRP_ASSOCIATED_IRP);
    if (!irp) return;
    registerCompletion(irp, SL_INVOKE_ON_ERROR);
    WhNt3CallDriverFast(NULL, irp);
    WhNt3CallDriver(NULL, irp);
    IoCompleteRequest(irp, 0);  /* Native lower driver bypasses hosted imports. */
    CHECK(!callbacks && zoneFrees == before + 1 && !badFrees);
    checkRetired(irp);

    irp = WhNt3MakeAssociatedIrp(&master.Irp, 2);
    CHECK(irp != NULL);
    if (!irp) return;
    registerCompletion(irp, SL_INVOKE_ON_CANCEL);
    irp->Cancel = TRUE;
    stopCompletion = TRUE;
    WhNt3CallDriver(NULL, irp);
    IoCompleteRequest(irp, 0);
    CHECK(callbacks == 1 && zoneFrees == before + 1);
    WhNt3CompleteRequestFast(irp, 0);  /* Resume after the last slot stopped. */
    CHECK(zoneFrees == before + 2 && !badFrees);
    checkRetired(irp);

    irp = WhNt3MakeAssociatedIrp(&master.Irp, 2);
    CHECK(irp != NULL);
    if (!irp) return;
    registerCompletion(irp, SL_INVOKE_ON_SUCCESS);
    freeOnCompletion = TRUE;
    WhNt3CallDriver(NULL, irp);
    IoCompleteRequest(irp, 0);
    CHECK(callbacks == 2 && zoneFrees == before + 3 && !badFrees);
    checkRetired(irp);

    irp = WhNt3MakeAssociatedIrp(&master.Irp, 2);
    CHECK(irp != NULL);
    if (!irp) return;
    WhNt3CompleteRequest(irp, 0);  /* No dispatch or completion callback. */
    CHECK(zoneFrees == before + 4 && !badFrees);
    checkRetired(irp);

    irp = WhNt3MakeAssociatedIrp(&master.Irp, 2);
    CHECK(irp != NULL);
    if (!irp) return;
    registerCompletion(irp, SL_INVOKE_ON_SUCCESS);
    stopCompletion = freeOnCompletion = FALSE;
    WhNt3CallDriver(NULL, irp);
    IoCompleteRequest(irp, 0);
    CHECK(callbacks == 3 && zoneFrees == before + 5 && !badFrees);
    checkRetired(irp);

    irp = WhNt3MakeAssociatedIrp(&master.Irp, 1);
    CHECK(irp != NULL);
    if (!irp) return;
    registerCompletion(irp, SL_INVOKE_ON_SUCCESS);
    stopCompletion = TRUE;
    WhNt3CallDriver(NULL, irp);
    IoCompleteRequest(irp, 0);
    CHECK(callbacks == 4 && zoneFrees == before + 5);
    WkIoInitializeAllocatedIrp(irp, packetSize(1), 1);
    CHECK(irp->AllocationFlags == 1);
    WhNt3FreeIrp(irp);
    CHECK(zoneFrees == before + 6 && !badFrees);
    checkRetired(irp);
}

static void callbackFreesOnSuccess(void)
{
    PACKET master;
    PIRP irp = WhNt3MakeAssociatedIrp(&master.Irp, 2);
    PIO_STACK_LOCATION top;
    PIO_COMPLETION_ROUTINE wrapper;
    PVOID context;
    int before = zoneFrees;
    int called = callbacks;

    CHECK(irp != NULL);
    if (!irp) return;
    registerCompletion(irp, SL_INVOKE_ON_SUCCESS);
    stopCompletion = FALSE;
    freeOnCompletion = TRUE;
    WhNt3CallDriver(NULL, irp);
    top = IoGetCurrentIrpStackLocation(irp);
    wrapper = top->CompletionRoutine;
    context = top->Context;
    ++irp->CurrentLocation;
    ++irp->Tail.Overlay.CurrentStackLocation;

    /* Exercise the wrapper alone. Native completion would continue on the
     * freed packet after the invalid callback return. */
    CHECK(wrapper(NULL, irp, context) == STATUS_SUCCESS);
    CHECK(callbacks == called + 1 && zoneFrees == before + 1 && !badFrees);
    top->Context = NULL;
    CHECK(wrapper(NULL, irp, context) == STATUS_SUCCESS);
    CHECK(top->Context == NULL && callbacks == called + 1);
    freeOnCompletion = FALSE;
    checkRetired(irp);
}

static void tableFull(void)
{
    PIRP live[WH_NT3_IRP_LIMIT];
    PIRP overflow, reused;
    unsigned i;
    int before;

    nativeFails = TRUE;
    CHECK(WhNt3AllocateIrp(2, FALSE) == NULL);
    nativeFails = FALSE;

    /* Native free leaves a record behind. Each allocation at that address
     * must replace it, even when its stack count changes. */
    reused = WhNt3AllocateIrp(1, FALSE);
    CHECK(reused != NULL);
    if (!reused) return;
    IoFreeIrp(reused);
    for (i = 0; i < WH_NT3_IRP_LIMIT; ++i) {
        CCHAR count = (CCHAR)(2 + i % 2);
        PIRP irp = WhNt3AllocateIrp(count, FALSE);
        CHECK(irp && irp == reused && irp->AllocationFlags == 1);
        if (irp) IoFreeIrp(irp);
    }
    before = zoneFrees;
    for (i = 0; i < WH_NT3_IRP_LIMIT; ++i) {
        live[i] = WhNt3AllocateIrp(2, FALSE);
        CHECK(live[i] && live[i]->AllocationFlags == 1);
    }
    CHECK(fullLogs == 0 && poolCalls == 0 && !badFrees);
    for (i = 0; i < 2; ++i) {
        CCHAR count = (CCHAR)(i + 1);
        int freed = poolFrees;

        overflow = WhNt3AllocateIrp(count, (BOOLEAN)i);
        CHECK(overflow && !overflow->AllocationFlags && overflow->Size == packetSize(count));
        CHECK(poolCalls == (int)i + 1 && quotaPoolCalls == (int)i && poolBytes == packetSize(count));
        CHECK(initIrp == overflow && initSize == packetSize(count) && initCount == count);
        CHECK(zoneFrees == before + (int)i + 1 && fullLogs == 1 && !badFrees);
        if (overflow) {
            WkIoInitializeAllocatedIrp(overflow, packetSize(count), count);
            IoFreeIrp(overflow);
        }
        CHECK(poolFrees == freed + 1 && !badFrees);
    }
    poolFails = TRUE;
    CHECK(WhNt3AllocateIrp(2, FALSE) == NULL);
    CHECK(zoneFrees == before + 3 && poolCalls == 3 && fullLogs == 1 && !badFrees);
    poolFails = FALSE;

    nativeOwner = NATIVE_POOL;
    overflow = WhNt3AllocateIrp(2, FALSE);
    CHECK(overflow && fullLogs == 1);
    if (overflow) {
        overflow->AllocationFlags = 1;
        WkIoInitializeAllocatedIrp(overflow, packetSize(2), 2);
        CHECK(!overflow->AllocationFlags);
        WhNt3FreeIrp(overflow);
    }
    for (i = 0; i < WH_NT3_IRP_LIMIT; ++i) if (live[i]) WhNt3FreeIrp(live[i]);
    CHECK(zoneFrees == before + 3 + WH_NT3_IRP_LIMIT && !badFrees);
    nativeOwner = MANY_ZONE;
}

typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
static ULONG WhNtVersion;
#include "irp_resolver.h"

static void resolver(void)
{
    const WH_EXPORT *entry;
    WhNtVersion = 0x0351;
    CHECK(nt3IrpOverride("IoAllocateIrp") == (PVOID)WhNt3AllocateIrp);
    CHECK(nt3IrpOverride("IoMakeAssociatedIrp") == (PVOID)WhNt3MakeAssociatedIrp);
    CHECK(nt3IrpOverride("IoInitializeIrp") == (PVOID)WkIoInitializeAllocatedIrp);
    CHECK(nt3IrpOverride("IoFreeIrp") == (PVOID)WhNt3FreeIrp);
    CHECK(nt3IrpOverride("IoCallDriver") == (PVOID)WhNt3CallDriver);
    CHECK(nt3IrpOverride("IofCallDriver") == (PVOID)WhNt3CallDriverFast);
    CHECK(nt3IrpOverride("PoCallDriver") == (PVOID)WhNt3CallDriver);
    CHECK(nt3IrpOverride("IoCompleteRequest") == (PVOID)WhNt3CompleteRequest);
    CHECK(nt3IrpOverride("IofCompleteRequest") == (PVOID)WhNt3CompleteRequestFast);
    WhNtVersion = 0x0400;
    for (entry = WhNt3IrpOverride; entry->Name; ++entry) CHECK(!nt3IrpOverride(entry->Name));
}

static void fresh(PIRP irp, USHORT size, CCHAR count, UCHAR flags, NTSTATUS status)
{
    memset(irp, 0, size);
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
    PACKET packet;
    PIRP irp = &packet.Irp;

    allocatedIrps();
    associatedIrps();
    callbackFreesOnSuccess();
    tableFull();
    resolver();

    /* A packet with flags, a size and a stack count of its own. */
    fresh(irp, packetSize(7), 7, 0xAA, (NTSTATUS)0x7FFFFFFF);
    initCalls = 0;
    initIrp = NULL;
    WkIoReuseIrp(irp, (NTSTATUS)0xC0000001L);
    CHECK(initCalls == 1);
    CHECK(initIrp == irp);
    CHECK(initSize == packetSize(7));
    CHECK(initCount == 7);
    CHECK(irp->Size == packetSize(7));
    CHECK(irp->StackCount == 7);
    CHECK(irp->AllocationFlags == 0xAA);
    CHECK(irp->IoStatus.Status == (NTSTATUS)0xC0000001L);
    CHECK(irp->IoStatus.Information == 99);
    CHECK(irp->PendingReturned == 0);
    CHECK(irp->Cancel == 0);

    /* Flags of zero are kept as zero, and a success status stays as given. */
    fresh(irp, packetSize(1), 1, 0x00, (NTSTATUS)0xC0000001L);
    WkIoReuseIrp(irp, STATUS_SUCCESS);
    CHECK(initSize == packetSize(1) && initCount == 1);
    CHECK(irp->AllocationFlags == 0x00);
    CHECK(irp->IoStatus.Status == STATUS_SUCCESS);
    CHECK(irp->IoStatus.Information == 99);

    /* Every allocator flag bit and the largest stack count. */
    fresh(irp, packetSize(127), 127, 0xFF, STATUS_SUCCESS);
    WkIoReuseIrp(irp, STATUS_CANCELLED);
    CHECK(initSize == packetSize(127) && initCount == 127);
    CHECK(irp->AllocationFlags == 0xFF);
    CHECK(irp->IoStatus.Status == STATUS_CANCELLED);

    /* A second reuse takes the packet as the first left it. */
    fresh(irp, packetSize(3), 3, 0x5A, (NTSTATUS)0x40000000L);
    WkIoReuseIrp(irp, STATUS_SUCCESS);
    CHECK(irp->AllocationFlags == 0x5A);
    WkIoReuseIrp(irp, (NTSTATUS)0x80000005L);
    CHECK(initCalls == 5);
    CHECK(initSize == packetSize(3) && initCount == 3);
    CHECK(irp->AllocationFlags == 0x5A);
    CHECK(irp->IoStatus.Status == (NTSTATUS)0x80000005L);

    if (failures) {
        printf("FAIL: %d of %d IRP reuse and initialization checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d IRP reuse, provenance, retirement and resolver checks\n", checks);
    return 0;
}
