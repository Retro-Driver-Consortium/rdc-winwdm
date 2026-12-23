/* Host test of a power request against a stack taken apart (design record
 * 0185, section 1.4): the host's power queue (host/hkernel.c) over the
 * PortCls adapter's own dispatch and removal (host/pcadapter.c), which are
 * what the test's script takes out of the two files. The system does not
 * hold the removal back for a request; the adapter's remove lock does.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "hpowerpure.h"

#define VOID void
#define NTAPI
#define TRUE 1
#define FALSE 0
#define DISPATCH_LEVEL 2
#define PASSIVE_LEVEL 0
#define KernelMode 0
#define Executive 0
#define NonPagedPool 0
#define DelayedWorkQueue 1
#define IO_NO_INCREMENT 0
#define STATUS_SUCCESS 0
#define STATUS_PENDING 0x103
#define STATUS_DELETE_PENDING ((NTSTATUS)0xc0000056)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xc0000016)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009a)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define IRP_MJ_POWER 22
#define IRP_MN_SET_POWER 2
#define IRP_MN_QUERY_POWER 3
#define SL_PENDING_RETURNED 1
#define SL_INVOKE_ON_CANCEL 0x20
#define SL_INVOKE_ON_SUCCESS 0x40
#define SL_INVOKE_ON_ERROR 0x80
#define DO_POWER_PAGABLE 0x2000
#define DO_POWER_INRUSH 0x4000
#define PC_TAG_DEVICE 1

typedef int BOOLEAN, KIRQL, KSPIN_LOCK, KEVENT;
typedef unsigned char UCHAR;
typedef unsigned int ULONG;
typedef size_t ULONG_PTR;
typedef int NTSTATUS;
typedef void *PVOID;
typedef enum { PowerDeviceUnspecified, PowerDeviceD0, PowerDeviceD1, PowerDeviceD2, PowerDeviceD3 } DEVICE_POWER_STATE;
typedef enum { SystemPowerState, DevicePowerState } POWER_STATE_TYPE;
typedef union { DEVICE_POWER_STATE DeviceState; } POWER_STATE;
typedef struct DEVICE { ULONG Flags; int Refs, Gone; const char *Name; } DEVICE, *PDEVICE_OBJECT;
typedef struct IRP IRP, *PIRP;
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(PDEVICE_OBJECT, PIRP, PVOID);
typedef struct {
    UCHAR MajorFunction, MinorFunction, Control;
    union { struct { POWER_STATE_TYPE Type; POWER_STATE State; } Power; } Parameters;
    PDEVICE_OBJECT DeviceObject;
    PIO_COMPLETION_ROUTINE CompletionRoutine;
    PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
struct IRP {
    struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus;
    int CurrentLocation, StackCount, Cancel, PendingReturned, Completed;
    IO_STACK_LOCATION Stack[4];
};
typedef struct { void (*Call)(PVOID); PVOID Context; } WORK_QUEUE_ITEM;
typedef struct KDPC { void (*Call)(struct KDPC *, PVOID, PVOID, PVOID); PVOID Context; } KDPC, *PKDPC;
typedef struct POWERMAN { const struct POWERVTBL *lpVtbl; } *PADAPTERPOWERMANAGEMENT;
typedef struct POWERVTBL {
    void (*PowerChangeState)(PADAPTERPOWERMANAGEMENT, POWER_STATE);
    NTSTATUS (*QueryPowerChangeState)(PADAPTERPOWERMANAGEMENT, POWER_STATE);
} POWERVTBL;
typedef struct {
    ULONG Tag;
    PDEVICE_OBJECT Fdo, Next;
    PADAPTERPOWERMANAGEMENT Power;
    DEVICE_POWER_STATE PowerState;
    BOOLEAN Removed;
    KSPIN_LOCK LowerLock;
    KEVENT LowerIdle;
    ULONG LowerCalls;
    BOOLEAN LowerClosed;
} PC_DEVICE;

static int checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("line %d: %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)

/* An exception: raised, it runs each __finally it unwinds through on the way
 * to the caller that takes it. The script writes the two files' __try and
 * __finally as these. */
typedef struct FRAME { struct FRAME *Outer; jmp_buf Jump; } FRAME;
static __thread FRAME *frames;
#define SEH_ENTER(f) ((f)->Outer = frames, frames = (f), setjmp((f)->Jump))
static void raiseIt(void) { FRAME *f = frames; CHECK(f != NULL); longjmp(f->Jump, 1); }
#define SEH_LEAVE(f) (frames = (f)->Outer)

/* One big lock for every spin lock, and a condition for the event. */
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t change = PTHREAD_COND_INITIALIZER;
static __thread KIRQL irql;
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    pthread_mutex_lock(&guard);
    CHECK(!*lock);
    *lock = 1;
    *old = irql;
    irql = DISPATCH_LEVEL;
}
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    *lock = 0;
    irql = old;
    pthread_mutex_unlock(&guard);
}
static void KeSetEvent(KEVENT *event, int increment, int wait)
{
    (void)increment; (void)wait;
    *event = 1;                        /* under the adapter's lock */
    pthread_cond_broadcast(&change);
}
static volatile int waiting;
static void WhWaitForSingleObject(KEVENT *event, int why, int mode, int alert, PVOID time)
{
    (void)why; (void)mode; (void)alert; (void)time;
    CHECK(irql == PASSIVE_LEVEL);
    pthread_mutex_lock(&guard);
    waiting = 1;
    while (!*event) pthread_cond_wait(&change, &guard);
    pthread_mutex_unlock(&guard);
}

static int WhNtVersion = 0x0400, outstanding;
static void *WhAlloc(int pool, size_t bytes) { (void)pool; ++outstanding; return calloc(1, bytes); }
static void WhFree(void *p) { if (p) { --outstanding; free(p); } }
static NTSTATUS ObReferenceObjectByPointer(PDEVICE_OBJECT d, int a, PVOID t, int m)
{ (void)a; (void)t; (void)m; __sync_add_and_fetch(&d->Refs, 1); return STATUS_SUCCESS; }
static void ObDereferenceObject(PDEVICE_OBJECT d) { CHECK(__sync_sub_and_fetch(&d->Refs, 1) >= 0); }

static WORK_QUEUE_ITEM *work;
static KDPC *dpc;
static void ExInitializeWorkItem(WORK_QUEUE_ITEM *item, void (*call)(PVOID), PVOID context) { item->Call = call; item->Context = context; }
static void ExQueueWorkItem(WORK_QUEUE_ITEM *item, int queue) { (void)queue; CHECK(!work); work = item; }
static void KeInitializeDpc(KDPC *d, void (*call)(PKDPC, PVOID, PVOID, PVOID), PVOID context) { d->Call = call; d->Context = context; }
static void KeInsertQueueDpc(KDPC *d, PVOID a, PVOID b) { (void)a; (void)b; CHECK(!dpc); dpc = d; }
static void runQueued(void)
{
    WORK_QUEUE_ITEM *item = work;
    KDPC *d = dpc;
    CHECK((item != NULL) != (d != NULL));
    work = NULL;
    dpc = NULL;
    if (item) { CHECK(irql == PASSIVE_LEVEL); item->Call(item->Context); }
    else { irql = DISPATCH_LEVEL; d->Call(d, d->Context, NULL, NULL); irql = PASSIVE_LEVEL; }
}

/* Locations count down from StackCount, as in the I/O manager. */
#define IoGetCurrentIrpStackLocation(irp) (&(irp)->Stack[(irp)->CurrentLocation])
#define IoGetNextIrpStackLocation(irp) (&(irp)->Stack[(irp)->CurrentLocation - 1])
#define IoSetNextIrpStackLocation(irp) (--(irp)->CurrentLocation)
#define IoSkipCurrentIrpStackLocation(irp) (++(irp)->CurrentLocation)
#define IoMarkIrpPending(irp) (IoGetCurrentIrpStackLocation(irp)->Control |= SL_PENDING_RETURNED)
static void IoCopyCurrentIrpStackLocationToNext(PIRP irp)
{
    *IoGetNextIrpStackLocation(irp) = *IoGetCurrentIrpStackLocation(irp);
    IoGetNextIrpStackLocation(irp)->CompletionRoutine = NULL;
    IoGetNextIrpStackLocation(irp)->Control = 0;
}
static void IoCompleteRequest(PIRP irp, int boost)
{
    (void)boost;
    while (irp->CurrentLocation <= irp->StackCount) {
        PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
        ++irp->CurrentLocation;
        irp->PendingReturned = s->Control & SL_PENDING_RETURNED;
        if (s->CompletionRoutine &&
            s->CompletionRoutine(irp->CurrentLocation <= irp->StackCount ? IoGetCurrentIrpStackLocation(irp)->DeviceObject : NULL,
                                 irp, s->Context) == STATUS_MORE_PROCESSING_REQUIRED) return;
    }
    irp->Completed = 1;
}
static VOID WhNt3CompleteRequest(PIRP irp, int boost) { IoCompleteRequest(irp, boost); }
static void WhNt3UnwrapSlot(PIRP irp, PIO_STACK_LOCATION s) { (void)irp; (void)s; }

static DEVICE adapterDevice, lowerDevice;
static PC_DEVICE adapter;
static int lowerCalls, powerChanges, detaches, detachedWith;
static void (*inLower)(PIRP irp);
static PIRP pended;
static NTSTATUS WhCallDriver(PDEVICE_OBJECT device, PIRP irp);
static NTSTATUS WhNt3CallDriver(PDEVICE_OBJECT device, PIRP irp) { return WhCallDriver(device, irp); }
static NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp) { return WhCallDriver(device, irp); }
static void setTimeoutActive(PC_DEVICE *dev, BOOLEAN active, BOOLEAN remove) { (void)active; if (remove) dev->Removed = TRUE; }
static volatile int insideLower;
static void IoDetachDevice(PDEVICE_OBJECT lower)
{
    CHECK(lower == &lowerDevice);
    ++detaches;
    detachedWith = insideLower;
    lower->Gone = 1;                   /* its owner may delete it from here */
}

#include "hpower_teardown_under_test.h"

static int powerRaises;
static void powerChanged(PADAPTERPOWERMANAGEMENT p, POWER_STATE s)
{
    (void)p; (void)s;
    CHECK(!lowerDevice.Gone);
    ++powerChanges;
    if (powerRaises) raiseIt();
}
static NTSTATUS powerAsked(PADAPTERPOWERMANAGEMENT p, POWER_STATE s)
{
    (void)p;
    if (powerRaises) raiseIt();
    return s.DeviceState == PowerDeviceD2 ? STATUS_INSUFFICIENT_RESOURCES : STATUS_SUCCESS;
}
static const POWERVTBL powerCalls = { powerChanged, powerAsked };
static struct POWERMAN power = { &powerCalls };

static NTSTATUS WhCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s;
    IoSetNextIrpStackLocation(irp);
    s = IoGetCurrentIrpStackLocation(irp);
    s->DeviceObject = device;
    if (device == &adapterDevice) {
        CHECK(device->Refs > 0);
        if (s->MajorFunction == IRP_MJ_POWER) return dispatchPower(&adapter, irp, s);
        return forward(&adapter, irp);
    }
    CHECK(device == &lowerDevice && !device->Gone);
    ++lowerCalls;
    ++insideLower;
    if (inLower) inLower(irp);
    --insideLower;
    if (pended == irp) { IoMarkIrpPending(irp); return STATUS_PENDING; }
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}

static void begin(ULONG flags)
{
    memset(&adapterDevice, 0, sizeof(adapterDevice));
    memset(&lowerDevice, 0, sizeof(lowerDevice));
    memset(&adapter, 0, sizeof(adapter));
    adapterDevice.Flags = flags;
    adapter.Fdo = &adapterDevice;
    adapter.Next = &lowerDevice;
    adapter.Power = &power;
    adapter.PowerState = PowerDeviceD0;
    lowerCalls = powerChanges = detaches = waiting = 0;
    inLower = NULL;
    pended = NULL;
}
static void setIrp(PIRP irp, UCHAR minor, DEVICE_POWER_STATE state)
{
    PIO_STACK_LOCATION s;
    memset(irp, 0, sizeof(*irp));
    irp->StackCount = 2;
    irp->CurrentLocation = 3;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_POWER;
    s->MinorFunction = minor;
    s->Parameters.Power.Type = DevicePowerState;
    s->Parameters.Power.State.DeviceState = state;
}
static void removeIt(void)
{
    IRP irp;
    setIrp(&irp, 0, PowerDeviceD0);
    IoSetNextIrpStackLocation(&irp);
    CHECK(removeAdapter(&adapter, &irp) == STATUS_SUCCESS && detaches == 1);
}
static void idle(void) { CHECK(!outstanding && !adapterDevice.Refs && !powerQueue.Head && !work && !dpc && !adapter.LowerCalls); }

static volatile int hold;
static void holdInside(PIRP irp) { (void)irp; hold = 1; while (hold == 1) usleep(100); }
static void *removerThread(void *unused) { (void)unused; removeIt(); return NULL; }
static void *senderThread(void *context) { CHECK(WhPoCallDriver(&adapterDevice, context) == STATUS_SUCCESS); return NULL; }

/* An exception out of the device below, or out of the power object, that a
 * caller of the adapter's takes: the admission is given back, and the removal
 * after it ends. */
static void raiseInside(PIRP irp) { (void)irp; --insideLower; raiseIt(); }
static NTSTATUS callForward(PIRP irp) { return forward(&adapter, irp); }
static NTSTATUS callForwardSync(PIRP irp) { return forwardSync(&adapter, irp); }
static NTSTATUS callPower(PIRP irp) { return dispatchPower(&adapter, irp, IoGetCurrentIrpStackLocation(irp)); }
static void unwound(NTSTATUS (*call)(PIRP), UCHAR minor, int fromPower)
{
    IRP irp;
    FRAME f;
    begin(DO_POWER_PAGABLE);
    setIrp(&irp, minor, PowerDeviceD3);
    IoSetNextIrpStackLocation(&irp);
    powerRaises = fromPower;
    inLower = fromPower ? NULL : raiseInside;
    if (!SEH_ENTER(&f)) {
        call(&irp);
        CHECK(!"the exception comes out");
    }
    SEH_LEAVE(&f);
    powerRaises = 0;
    inLower = NULL;
    CHECK(!frames && irql == PASSIVE_LEVEL && lowerCalls == !fromPower);
    CHECK(!adapter.LowerCalls);
    removeIt();
    CHECK(!waiting && !detachedWith);
}

int main(void)
{
    static const ULONG flags[] = { DO_POWER_PAGABLE, 0 };
    IRP one, two;
    pthread_t sender, remover;
    int i;
    alarm(60);
    for (i = 0; i < 2; ++i) {
        /* At once, forwarded, and the holds given back. */
        begin(flags[i]);
        setIrp(&one, IRP_MN_SET_POWER, PowerDeviceD3);
        CHECK(WhPoCallDriver(&adapterDevice, &one) == STATUS_SUCCESS && one.Completed);
        CHECK(lowerCalls == 1 && powerChanges == 1 && adapter.PowerState == PowerDeviceD3);
        idle();
        setIrp(&one, IRP_MN_QUERY_POWER, PowerDeviceD2);    /* refused by the adapter's own object */
        CHECK(WhPoCallDriver(&adapterDevice, &one) == STATUS_INSUFFICIENT_RESOURCES && one.Completed && lowerCalls == 1);
        idle();

        /* The stack is taken apart after the request was admitted for the
         * adapter and before its driver is called: nothing goes below. */
        ObReferenceObjectByPointer(&adapterDevice, 0, NULL, KernelMode);
        removeIt();
        setIrp(&one, IRP_MN_SET_POWER, PowerDeviceD0);
        CHECK(WhPoCallDriver(&adapterDevice, &one) == STATUS_DELETE_PENDING && one.Completed);
        CHECK(one.IoStatus.Status == STATUS_DELETE_PENDING && lowerCalls == 2 && powerChanges == 1);
        ObDereferenceObject(&adapterDevice);
        idle();

        /* A request waiting behind another of its device: the removal comes
         * and ends, then the slot is given on, in order. */
        begin(flags[i]);
        setIrp(&one, IRP_MN_SET_POWER, PowerDeviceD3);
        setIrp(&two, IRP_MN_SET_POWER, PowerDeviceD0);
        pended = &one;
        CHECK(WhPoCallDriver(&adapterDevice, &one) == STATUS_PENDING);
        CHECK(WhPoCallDriver(&adapterDevice, &two) == STATUS_PENDING && lowerCalls == 1 && !work && !dpc);
        removeIt();
        CHECK(adapterDevice.Refs == 2);
        one.IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(&one, 0);
        CHECK(one.Completed && !two.Completed);
        runQueued();
        CHECK(two.Completed && two.IoStatus.Status == STATUS_DELETE_PENDING && lowerCalls == 2 && powerChanges == 1);
        idle();
    }

    /* A call inside the device below when the removal comes: the detach waits. */
    begin(DO_POWER_PAGABLE);
    setIrp(&one, IRP_MN_SET_POWER, PowerDeviceD3);
    hold = 0;
    inLower = holdInside;
    CHECK(!pthread_create(&sender, NULL, senderThread, &one));
    while (!hold) usleep(100);
    inLower = NULL;
    CHECK(!pthread_create(&remover, NULL, removerThread, NULL));
    for (i = 0; i < 100 && !waiting && !detaches; ++i) usleep(1000);
    CHECK(!detaches && waiting);
    hold = 2;
    CHECK(!pthread_join(sender, NULL) && !pthread_join(remover, NULL));
    CHECK(detaches == 1 && !detachedWith && one.Completed && lowerCalls == 2);
    idle();

    /* The other ways down are closed the same. */
    setIrp(&one, 0, PowerDeviceD0);
    one.Stack[2].MajorFunction = 23;
    IoSetNextIrpStackLocation(&one);
    CHECK(forward(&adapter, &one) == STATUS_DELETE_PENDING && one.Completed && lowerCalls == 2);
    setIrp(&one, 0, PowerDeviceD0);
    IoSetNextIrpStackLocation(&one);
    CHECK(forwardSync(&adapter, &one) == STATUS_DELETE_PENDING && !one.Completed && lowerCalls == 2);
    CHECK(one.IoStatus.Status == STATUS_DELETE_PENDING);

    unwound(callForward, 0, 0);
    unwound(callForwardSync, 0, 0);
    unwound(callPower, IRP_MN_SET_POWER, 0);
    unwound(callPower, IRP_MN_SET_POWER, 1);
    unwound(callPower, IRP_MN_QUERY_POWER, 1);
    printf("hpower_teardown_test: %d checks of power requests against a removal passed\n", checks);
    return 0;
}
