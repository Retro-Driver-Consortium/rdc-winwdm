/* Host test of the stage-2 hosted I/O manager (src/kernel/vxd_hio.c;
 * design record 0004, sections 3.3, 3.4 and 3.10), linked with the real
 * scheduler and objects: WINWDM threads on host stacks (ucontext), a
 * manual clock, model drivers that complete, pend, forward and cancel.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "vxd_host.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static long blocksOut;

static int autoTick;                    /* each reading advances 1 ms: a bounded wait can pass */
ULONG WkPlatMilliseconds(VOID) { if (autoTick) ++clockMs; return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; }
ULONG WkPlatDisable(VOID) { return 0; }
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
VOID WkPlatRestore(ULONG t) { (void)t; }
VOID WkPlatDebug(PCSTR text) { (void)text; }
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (bytes) {
        c->stack = malloc(bytes + 65536);
        getcontext(&c->uc);
        c->uc.uc_stack.ss_sp = c->stack;
        c->uc.uc_stack.ss_size = bytes + 65536;
        c->uc.uc_link = NULL;
        makecontext(&c->uc, entry, 0);
    }
    return c;
}
ULONG_PTR WkPlatCurrentThread(VOID) { return 1; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

static int poolFailAt;                  /* the allocation of this number from now fails */
PVOID WkPoolAllocate(SIZE_T n) { if (poolFailAt && !--poolFailAt) return NULL; ++blocksOut; return calloc(1, n); }
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }

/* MDLs as vxd_mem.c makes them, reduced to what the I/O manager relies on. */
PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL mdl = WkPoolAllocate(sizeof(MDL));
    (void)charge;
    mdl->StartVa = address;
    mdl->ByteCount = length;
    if (irp) {
        if (!secondary) irp->MdlAddress = mdl;
        else { PMDL m = irp->MdlAddress; while (m->Next) m = m->Next; m->Next = mdl; }
    }
    return mdl;
}
VOID NTAPI WvIoFreeMdl(PMDL mdl) { WkPoolFree(mdl); }
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { mdl->MappedSystemVa = mdl->StartVa; }

static PDEVICE_OBJECT invalidatedPdo;
static int invalidations;
VOID WkPnpInvalidateRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type)
{
    (void)type;
    invalidatedPdo = pdo;
    ++invalidations;
}

/* ------------------------------------------------------------- exports */

static PVOID findIn(const WK_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) if (!strcmp(table->Name, name)) return table->Address;
    return NULL;
}
static PVOID find(const char *name)
{
    PVOID p = findIn(WkIoExports, name);
    if (!p) p = findIn(WkSchedExports, name);
    if (!p) p = findIn(WkObjectExports, name);
    if (!p) { printf("FAIL: export %s missing\n", name); exit(1); }
    return p;
}

typedef NTSTATUS (*CREATE_LINK)(PUNICODE_STRING, PUNICODE_STRING);
typedef NTSTATUS (*DELETE_LINK)(PUNICODE_STRING);
typedef NTSTATUS (*GET_POINTER)(PUNICODE_STRING, ACCESS_MASK, PFILE_OBJECT *, PDEVICE_OBJECT *);
typedef PIRP (*BUILD_IOCTL)(ULONG, PDEVICE_OBJECT, PVOID, ULONG, PVOID, ULONG, BOOLEAN, PKEVENT, PIO_STATUS_BLOCK);
typedef PIRP (*BUILD_SYNC)(ULONG, PDEVICE_OBJECT, PVOID, ULONG, PLARGE_INTEGER, PKEVENT, PIO_STATUS_BLOCK);
typedef PIRP (*BUILD_ASYNC)(ULONG, PDEVICE_OBJECT, PVOID, ULONG, PLARGE_INTEGER, PIO_STATUS_BLOCK);
typedef BOOLEAN (*CANCEL)(PIRP);
typedef VOID (*CANCEL_LOCK)(KIRQL);
typedef VOID (*DETACH)(PDEVICE_OBJECT);
typedef NTSTATUS (*REQUEST_POWER)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PREQUEST_POWER_COMPLETE, PVOID, PIRP *);
typedef POWER_STATE (*SET_POWER)(PDEVICE_OBJECT, POWER_STATE_TYPE, POWER_STATE);
typedef BOOLEAN (*WDM_VERSION)(UCHAR, UCHAR);
typedef NTSTATUS (*REG_SHUTDOWN)(PDEVICE_OBJECT);
typedef VOID (*UNREG_SHUTDOWN)(PDEVICE_OBJECT);
typedef NTSTATUS (*ALLOC_DREXT)(PDRIVER_OBJECT, PVOID, ULONG, PVOID *);
typedef PVOID (*GET_DREXT)(PDRIVER_OBJECT, PVOID);
typedef VOID (*INVALIDATE)(PDEVICE_OBJECT, DEVICE_RELATION_TYPE);
typedef LONG_PTR (*OBF)(PVOID);

static void name(UNICODE_STRING *s, const char *text, WCHAR *buffer)
{
    size_t i;
    for (i = 0; text[i]; ++i) buffer[i] = (WCHAR)text[i];
    buffer[i] = 0;
    s->Buffer = buffer;
    s->Length = (USHORT)(i * 2);
    s->MaximumLength = (USHORT)(i * 2 + 2);
}

/* --------------------------------------------------------- model drivers */

#define CODE_SYNC   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, 0)
#define CODE_DIRECT CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_OUT_DIRECT, 0)
#define CODE_NEITHER CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_NEITHER, 0)
#define CODE_DPC    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, 0)
#define CODE_WORK   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, 0)
#define CODE_CANCEL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805, METHOD_BUFFERED, 0)
#define CODE_HOLD   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x806, METHOD_BUFFERED, 0)
#define CODE_TIMEOUTSTATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x807, METHOD_BUFFERED, 0)
#define CODE_WAITFIRST CTL_CODE(FILE_DEVICE_UNKNOWN, 0x808, METHOD_BUFFERED, 0)
#define CODE_HOLDWAIT CTL_CODE(FILE_DEVICE_UNKNOWN, 0x809, METHOD_BUFFERED, 0)

static PIRP heldIrp;                    /* CODE_HOLD's, until the test completes it */
static int holdShutdown;                /* IRP_MJ_SHUTDOWN held as heldIrp */
static KEVENT waitFirst;                /* CODE_WAITFIRST's dispatch waits for it */
static int waitingFirst;                /* 1 waiting, 2 done */
static int lateCalls, lateContext;
static PIRP lastIrp2;
static PIRP irp2(PDEVICE_OBJECT top)
{
    PIO_STACK_LOCATION n;
    lastIrp2 = WvIoAllocateIrp(top->StackSize, FALSE);
    n = IoGetNextIrpStackLocation(lastIrp2);
    n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    n->Parameters.DeviceIoControl.IoControlCode = CODE_WAITFIRST;
    return lastIrp2;
}
static NTSTATUS lateStatus;
static VOID lateDone(PVOID context, NTSTATUS status) { if (context == &lateContext) ++lateCalls; lateStatus = status; }
static PDEVICE_OBJECT leaveDevice;
static BOOLEAN leaveRule(PDEVICE_OBJECT device) { return device == leaveDevice; }

static char trace[256];
static void note(const char *s) { strncat(trace, s, sizeof(trace) - strlen(trace) - 1); }
static int failCreate, creates, internalSeen;
static KDPC laterDpc;

/* WkIoSendAndWait from a DPC: refused before the driver is called, since a
 * DPC cannot wait and the IRP would still be the stack's when it returned. */
static KDPC sendDpc;
static PDEVICE_OBJECT sendDpcTarget;
static PIRP sendDpcIrp;
static NTSTATUS sendDpcStatus;
static VOID sendDpcRoutine(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)ctx; (void)a1; (void)a2;
    sendDpcStatus = WkIoSendAndWait(sendDpcTarget, sendDpcIrp);
}
static PIRP laterIrp;
static WORK_QUEUE_ITEM laterWork;

static VOID completeLater(PIRP irp)
{
    ULONG *v = irp->AssociatedIrp.SystemBuffer;
    v[0] = 0xc0ffee;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 4;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
}
static VOID laterDpcRoutine(PKDPC dpc, PVOID ctx, PVOID a1, PVOID a2)
{
    (void)dpc; (void)ctx; (void)a1; (void)a2;
    note("D");
    completeLater(laterIrp);
}
static VOID laterWorkRoutine(PVOID p) { (void)p; note("W"); completeLater(laterIrp); }

static VOID cancelRoutine(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    ((CANCEL_LOCK)find("IoReleaseCancelSpinLock"))(irp->CancelIrql);
    note("C");
    irp->IoStatus.Status = STATUS_CANCELLED;
    irp->IoStatus.Information = 0;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS lowerDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    (void)device;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE:
        note("O");
        if (failCreate) return complete(irp, STATUS_UNSUCCESSFUL, 0);
        ++creates;
        return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLEANUP: note("U"); return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLOSE: note("X"); return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_SHUTDOWN:
        if (holdShutdown) {
            note(device->DeviceExtension ? (char *)device->DeviceExtension : "?");
            IoMarkIrpPending(irp);
            heldIrp = irp;
            return STATUS_PENDING;
        }
        note(device->DeviceExtension ? (char *)device->DeviceExtension : "?"); return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_READ:
        if (irp->AssociatedIrp.SystemBuffer && (irp->Flags & IRP_BUFFERED_IO)) memset(irp->AssociatedIrp.SystemBuffer, 'r', s->Parameters.Read.Length);
        else if (irp->MdlAddress) memset(irp->MdlAddress->MappedSystemVa, 'd', s->Parameters.Read.Length);
        return complete(irp, STATUS_SUCCESS, s->Parameters.Read.Length);
    case IRP_MJ_WRITE:
        note(irp->AssociatedIrp.SystemBuffer && ((char *)irp->AssociatedIrp.SystemBuffer)[0] == 'w' ? "w" : "?");
        return complete(irp, STATUS_SUCCESS, s->Parameters.Write.Length);
    case IRP_MJ_POWER:
        note(s->MinorFunction == IRP_MN_SET_POWER && s->Parameters.Power.Type == DevicePowerState &&
             s->Parameters.Power.State.DeviceState == PowerDeviceD3 ? "P" : "?");
        return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_INTERNAL_DEVICE_CONTROL:
        ++internalSeen;
        return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_DEVICE_CONTROL:
        switch (s->Parameters.DeviceIoControl.IoControlCode) {
        case CODE_SYNC: {
            ULONG *v = irp->AssociatedIrp.SystemBuffer;
            v[0] ^= 0x57444d21;
            return complete(irp, STATUS_SUCCESS, 4);
        }
        case CODE_DIRECT:
            memcpy(irp->MdlAddress->MappedSystemVa, irp->AssociatedIrp.SystemBuffer, 3);
            return complete(irp, STATUS_SUCCESS, 3);
        case CODE_NEITHER:
            memcpy(irp->UserBuffer, s->Parameters.DeviceIoControl.Type3InputBuffer, 2);
            return complete(irp, STATUS_SUCCESS, 2);
        case CODE_DPC:
            IoMarkIrpPending(irp);
            laterIrp = irp;
            WvKeInitializeDpc(&laterDpc, laterDpcRoutine, NULL);
            WvKeInsertQueueDpc(&laterDpc, NULL, NULL);
            return STATUS_PENDING;
        case CODE_HOLDWAIT:
            /* Held for the test to complete, then the dispatch waits on. */
            IoMarkIrpPending(irp);
            heldIrp = irp;
            waitingFirst = 1;
            WvKeWaitForSingleObject(&waitFirst, Executive, KernelMode, FALSE, NULL);
            waitingFirst = 2;
            return STATUS_PENDING;
        case CODE_WAITFIRST:
            waitingFirst = 1;
            WvKeWaitForSingleObject(&waitFirst, Executive, KernelMode, FALSE, NULL);
            waitingFirst = 2;
            completeLater(irp);
            return STATUS_SUCCESS;
        case CODE_TIMEOUTSTATUS:
            return complete(irp, STATUS_IO_TIMEOUT, 0);
        case CODE_HOLD:
            IoMarkIrpPending(irp);
            heldIrp = irp;
            return STATUS_PENDING;
        case CODE_WORK:
            IoMarkIrpPending(irp);
            laterIrp = irp;
            laterWork.WorkerRoutine = laterWorkRoutine;
            laterWork.Parameter = NULL;
            WvExQueueWorkItem(&laterWork, DelayedWorkQueue);
            return STATUS_PENDING;
        case CODE_CANCEL:
            IoMarkIrpPending(irp);
            laterIrp = irp;
            IoSetCancelRoutine(irp, cancelRoutine);
            return STATUS_PENDING;
        }
        return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
    return complete(irp, STATUS_NOT_SUPPORTED, 0);
}

static NTSTATUS filterDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)context;
    note("F");
    if (irp->PendingReturned) IoMarkIrpPending(irp);
    return STATUS_SUCCESS;
}

static PDEVICE_OBJECT filterLower;
static NTSTATUS filterDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, filterDone, NULL, TRUE, TRUE, TRUE);
    return WvIofCallDriver(filterLower, irp);
}

static int powerCalls;
static POWER_STATE powerSeen;
static NTSTATUS powerStatus;
static VOID powerComplete(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state, PVOID context, PIO_STATUS_BLOCK status)
{
    (void)device; (void)context;
    ++powerCalls;
    powerSeen = state;
    powerStatus = minor == IRP_MN_SET_POWER ? status->Status : -1;
}

static NTSTATUS stopHere(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    ++*(int *)context;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS asyncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    ++*(int *)context;
    WvIoFreeIrp(irp);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static PDEVICE_OBJECT threadTarget;
static NTSTATUS threadStatus = 1;
static ULONG threadReply;
static VOID threadSender(PVOID ctx)
{
    PIRP irp = WvIoAllocateIrp(WvIoGetAttachedDevice(threadTarget)->StackSize, FALSE);
    PIO_STACK_LOCATION n = IoGetNextIrpStackLocation(irp);
    ULONG value = 0;
    (void)ctx;
    n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    n->Parameters.DeviceIoControl.IoControlCode = CODE_WORK;
    irp->AssociatedIrp.SystemBuffer = &value;
    threadStatus = WkIoSendAndWait(threadTarget, irp);
    threadReply = value;
    WvIoFreeIrp(irp);
}

int main(void)
{
    WCHAR b1[64], b2[64], b3[64], b4[64];
    UNICODE_STRING devName, linkName, queryName, missing;
    PDRIVER_OBJECT lowerDriver, filterDriver;
    PDEVICE_OBJECT a, a2, filter, dup = NULL, got = NULL;
    PFILE_OBJECT file = NULL;
    KEVENT event;
    IO_STATUS_BLOCK iosb;
    PIRP irp;
    long baseline;
    int i;

    WkSchedInitialize();
    WkSchedPass();
    baseline = blocksOut;
    {
        typedef PVOID (NTAPI *IDENTITY)(VOID);
        IDENTITY process = (IDENTITY)find("PsGetCurrentProcess");
        IDENTITY nativeSpelling = (IDENTITY)find("IoGetCurrentProcess");
        PVOID borrowed = process();
        CHECK(borrowed && process() == borrowed && nativeSpelling() == borrowed);
        CHECK(blocksOut == baseline);
    }

    lowerDriver = WkIoCreateDriver((PCWSTR)u"\\Driver\\Lower");
    filterDriver = WkIoCreateDriver((PCWSTR)u"\\Driver\\Filter");
    CHECK(lowerDriver && filterDriver && lowerDriver->DriverExtension->DriverObject == lowerDriver);
    CHECK(lowerDriver->DriverName.Length == 26);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
        lowerDriver->MajorFunction[i] = lowerDispatch;
        filterDriver->MajorFunction[i] = filterDispatch;
    }

    /* Devices: names, collisions, extensions, the driver's list. */
    name(&devName, "\\Device\\HioA", b1);
    name(&linkName, "\\DosDevices\\HioA", b2);
    name(&queryName, "\\??\\hioa", b3);
    name(&missing, "\\Device\\Missing", b4);
    CHECK(WvIoCreateDevice(lowerDriver, 2, &devName, FILE_DEVICE_UNKNOWN, 0, FALSE, &a) == STATUS_SUCCESS);
    strcpy((char *)a->DeviceExtension, "A");
    CHECK(a->StackSize == 1 && (a->Flags & DO_DEVICE_INITIALIZING) && a->Type == IO_TYPE_DEVICE);
    CHECK(((ULONG_PTR)a->DeviceExtension & 7) == 0);
    CHECK(WkIoExtra(a) && WkIoExtra(a)->DeviceObject == a && WkIoExtra(a)->DevicePowerState == PowerDeviceD0);
    CHECK(WvIoCreateDevice(lowerDriver, 0, &devName, FILE_DEVICE_UNKNOWN, 0, FALSE, &dup) == STATUS_OBJECT_NAME_COLLISION && !dup);
    CHECK(WvIoCreateDevice(lowerDriver, 2, NULL, FILE_DEVICE_UNKNOWN, 0, TRUE, &a2) == STATUS_SUCCESS);
    strcpy((char *)a2->DeviceExtension, "B");
    CHECK(lowerDriver->DeviceObject == a2 && a2->NextDevice == a);
    CHECK(WkNameResolve(&devName) == a);
    CHECK(!WkIoExtra((PDEVICE_OBJECT)&event));

    /* Stacks. */
    CHECK(WvIoCreateDevice(filterDriver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &filter) == STATUS_SUCCESS);
    filterLower = WvIoAttachDeviceToDeviceStack(filter, a);
    CHECK(filterLower == a && filter->StackSize == 2 && a->AttachedDevice == filter);
    CHECK(WvIoGetAttachedDevice(a) == filter && WkIoBottom(filter) == a);
    CHECK(WvIoAttachDeviceToDeviceStack(filter, a2) == NULL);      /* already attached */
    ((DETACH)find("IoDetachDevice"))(a);
    CHECK(!a->AttachedDevice && WkIoBottom(filter) == filter);
    filter->StackSize = 1;
    /* The Safe form: the pointer below set with the attach, the status of
     * it; a second attach refused, its pointer NULL. */
    {
        typedef NTSTATUS (*ATTACH_SAFE)(PDEVICE_OBJECT, PDEVICE_OBJECT, PDEVICE_OBJECT *);
        PDEVICE_OBJECT below = (PDEVICE_OBJECT)1;
        CHECK(((ATTACH_SAFE)find("IoAttachDeviceToDeviceStackSafe"))(filter, a, &below) == STATUS_SUCCESS);
        CHECK(below == a && filter->StackSize == 2 && a->AttachedDevice == filter);
        CHECK(((ATTACH_SAFE)find("IoAttachDeviceToDeviceStackSafe"))(filter, a2, &below) == STATUS_NO_SUCH_DEVICE && !below);
        ((DETACH)find("IoDetachDevice"))(a);
        filter->StackSize = 1;
    }
    filterLower = WvIoAttachDeviceToDeviceStack(filter, a);
    CHECK(filterLower == a && filter->StackSize == 2);

    /* Links and IoGetDeviceObjectPointer. */
    CHECK(((CREATE_LINK)find("IoCreateSymbolicLink"))(&linkName, &devName) == STATUS_SUCCESS);
    trace[0] = 0;
    CHECK(((GET_POINTER)find("IoGetDeviceObjectPointer"))(&queryName, 0, &file, &got) == STATUS_SUCCESS);
    CHECK(got == filter && file && file->DeviceObject == filter && creates == 1);
    ((OBF)find("ObfDereferenceObject"))(file);
    CHECK(!strcmp(trace, "OFUFXF"));
    failCreate = 1;
    trace[0] = 0;
    file = NULL;
    CHECK(((GET_POINTER)find("IoGetDeviceObjectPointer"))(&queryName, 0, &file, &got) == STATUS_UNSUCCESSFUL && !file);
    CHECK(!strcmp(trace, "OF"));
    failCreate = 0;
    CHECK(((GET_POINTER)find("IoGetDeviceObjectPointer"))(&missing, 0, &file, &got) == STATUS_OBJECT_NAME_NOT_FOUND);

    /* Device controls, each method, waited on outside a thread. */
    {
        ULONG in = 0x12345678, out = 0;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_SYNC, filter, &in, 4, &out, 4, FALSE, &event, &iosb);
        CHECK(irp && IoGetNextIrpStackLocation(irp)->MajorFunction == IRP_MJ_DEVICE_CONTROL);
        CHECK(WvIofCallDriver(filter, irp) == STATUS_SUCCESS);
        CHECK(event.Header.SignalState == 1 && iosb.Status == STATUS_SUCCESS && iosb.Information == 4);
        CHECK(out == (0x12345678u ^ 0x57444d21u) && in == 0x12345678);
    }
    {
        char in[3] = { 'a', 'b', 'c' }, out[3] = { 0, 0, 0 };
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_DIRECT, filter, in, 3, out, 3, FALSE, &event, &iosb);
        CHECK(irp && irp->MdlAddress && irp->MdlAddress->StartVa == out);
        WvIofCallDriver(filter, irp);
        CHECK(!memcmp(out, "abc", 3) && iosb.Information == 3);
    }
    {
        char in[2] = { 'n', 'x' }, out[2] = { 0, 0 };
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_NEITHER, filter, in, 2, out, 2, FALSE, &event, &iosb);
        WvIofCallDriver(filter, irp);
        CHECK(out[0] == 'n' && out[1] == 'x' && iosb.Information == 2);
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_SYNC, filter, NULL, 0, NULL, 0, TRUE, &event, &iosb);
        CHECK(IoGetNextIrpStackLocation(irp)->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL);
        WvIofCallDriver(filter, irp);
        CHECK(internalSeen == 1 && event.Header.SignalState == 1);
    }
    CHECK(blocksOut == baseline + 14);   /* two drivers and their names, the named device (object, name, entry, entry name), two unnamed devices, the link (entry, name, target, target name) */

    /* Pending: completed from a DPC; the filter's routine runs after. */
    {
        ULONG out = 0;
        NTSTATUS s;
        trace[0] = 0;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_DPC, filter, NULL, 0, &out, 4, FALSE, &event, &iosb);
        s = WvIofCallDriver(filter, irp);
        CHECK(s == STATUS_PENDING && event.Header.SignalState == 0);
        CHECK(WvKeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
        CHECK(!strcmp(trace, "DF") && out == 0xc0ffee && iosb.Information == 4);
    }

    /* PendingReturned reaches an upper completion routine; one that
     * returns MORE_PROCESSING_REQUIRED keeps the IRP its caller's. */
    {
        int stopped = 0;
        ULONG value = 0;
        PIO_STACK_LOCATION n;
        irp = WvIoAllocateIrp(filter->StackSize + 1, FALSE);
        IoSetNextIrpStackLocation(irp);    /* a location of the caller's own */
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_DPC;
        irp->AssociatedIrp.SystemBuffer = &value;
        IoSetCompletionRoutine(irp, stopHere, &stopped, TRUE, TRUE, TRUE);
        CHECK(WvIofCallDriver(filter, irp) == STATUS_PENDING);
        WkSchedPass();
        CHECK(stopped == 1 && irp->PendingReturned && value == 0xc0ffee);
        WvIoFreeIrp(irp);
    }

    /* WkIoSendAndWait inside a WINWDM thread, completed by the work queue. */
    threadTarget = a;
    trace[0] = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(threadSender, NULL, NULL)));
    WkSchedPass();
    CHECK(threadStatus == STATUS_SUCCESS && threadReply == 0xc0ffee);
    CHECK(!strcmp(trace, "WF"));

    /* WkIoSendAndWait outside a thread drives passes; an IRP with too few
     * locations is refused at the lower device, not waited for. */
    {
        ULONG value = 0;
        PIO_STACK_LOCATION n;
        trace[0] = 0;
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_DPC;
        irp->AssociatedIrp.SystemBuffer = &value;
        CHECK(WkIoSendAndWait(a, irp) == STATUS_SUCCESS && value == 0xc0ffee && !strcmp(trace, "DF"));
        WvIoFreeIrp(irp);
        irp = WvIoAllocateIrp(1, FALSE);
        IoGetNextIrpStackLocation(irp)->MajorFunction = IRP_MJ_CREATE;
        CHECK(WkIoSendAndWait(a, irp) == STATUS_INVALID_DEVICE_STATE);
        WvIoFreeIrp(irp);
    }

    /* IoForwardIrpSynchronously: the caller's location is copied to the next,
     * the IRP comes back when the lower stack has finished, and the caller
     * completes it; at DISPATCH_LEVEL nothing is sent and the answer is FALSE. */
    {
        typedef BOOLEAN (*FORWARD)(PDEVICE_OBJECT, PIRP);
        CCHAR saved;
        ULONG value = 0;
        PIO_STACK_LOCATION c;
        KIRQL old;
        trace[0] = 0;
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        --irp->CurrentLocation;
        --irp->Tail.Overlay.CurrentStackLocation;
        c = IoGetCurrentIrpStackLocation(irp);
        c->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        c->Parameters.DeviceIoControl.IoControlCode = CODE_DPC;
        irp->AssociatedIrp.SystemBuffer = &value;
        CHECK(((FORWARD)find("IoForwardIrpSynchronously"))(a, irp) && irp->IoStatus.Status == STATUS_SUCCESS &&
              value == 0xc0ffee && !strcmp(trace, "D"));
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        trace[0] = 0;
        CHECK(!((FORWARD)find("IoForwardIrpSynchronously"))(a, irp) && trace[0] == 0);
        WvKfLowerIrql(old);
        /* The last location of the IRP is the caller's: there is none to copy to. */
        saved = irp->CurrentLocation;
        irp->CurrentLocation = 1;
        CHECK(!((FORWARD)find("IoForwardIrpSynchronously"))(a, irp) && trace[0] == 0);
        irp->CurrentLocation = saved;
        ++irp->CurrentLocation;
        ++irp->Tail.Overlay.CurrentStackLocation;
        WvIoFreeIrp(irp);
    }

    /* Where no wait is possible the IRP is not sent at all: at
     * DISPATCH_LEVEL, and from a DPC inside the pass. */
    {
        ULONG value = 0;
        PIO_STACK_LOCATION n;
        KIRQL old;
        trace[0] = 0;
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_DPC;
        irp->AssociatedIrp.SystemBuffer = &value;
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        CHECK(WkIoSendAndWait(a, irp) == STATUS_INVALID_DEVICE_STATE);
        WvKfLowerIrql(old);
        CHECK(trace[0] == 0 && value == 0 && irp->CurrentLocation == irp->StackCount + 1);
        sendDpcTarget = a;
        sendDpcIrp = irp;
        sendDpcStatus = STATUS_PENDING;
        WvKeInitializeDpc(&sendDpc, sendDpcRoutine, NULL);
        WvKeInsertQueueDpc(&sendDpc, NULL, NULL);
        WkSchedPass();
        CHECK(sendDpcStatus == STATUS_INVALID_DEVICE_STATE && trace[0] == 0 && value == 0);
        WvIoFreeIrp(irp);
    }

    /* Cancellation. */
    {
        trace[0] = 0;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_CANCEL, filter, NULL, 0, NULL, 0, FALSE, &event, &iosb);
        CHECK(WvIofCallDriver(filter, irp) == STATUS_PENDING);
        CHECK(((CANCEL)find("IoCancelIrp"))(irp));
        CHECK(!strcmp(trace, "CF") && iosb.Status == STATUS_CANCELLED && event.Header.SignalState == 1);
        CHECK(WkIrql == PASSIVE_LEVEL);
        irp = WvIoAllocateIrp(1, FALSE);
        CHECK(!((CANCEL)find("IoCancelIrp"))(irp) && irp->Cancel && WkIrql == PASSIVE_LEVEL);
        WvIoFreeIrp(irp);
    }

    /* File system requests: buffered and direct, read and write, and an
     * asynchronous one freed by its caller's routine. */
    {
        char buffer[8];
        LARGE_INTEGER offset;
        int done = 0;
        offset.QuadPart = 512;
        a2->Flags |= DO_BUFFERED_IO;
        memset(buffer, 0, sizeof(buffer));
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_SYNC)find("IoBuildSynchronousFsdRequest"))(IRP_MJ_READ, a2, buffer, 8, &offset, &event, &iosb);
        CHECK(irp && (irp->Flags & IRP_INPUT_OPERATION) && IoGetNextIrpStackLocation(irp)->Parameters.Read.ByteOffset.QuadPart == 512);
        WvIofCallDriver(a2, irp);
        CHECK(!memcmp(buffer, "rrrrrrrr", 8) && iosb.Information == 8);
        memset(buffer, 'w', sizeof(buffer));
        trace[0] = 0;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_SYNC)find("IoBuildSynchronousFsdRequest"))(IRP_MJ_WRITE, a2, buffer, 8, NULL, &event, &iosb);
        WvIofCallDriver(a2, irp);
        CHECK(!strcmp(trace, "w"));
        a2->Flags = (a2->Flags & ~DO_BUFFERED_IO) | DO_DIRECT_IO;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_SYNC)find("IoBuildSynchronousFsdRequest"))(IRP_MJ_READ, a2, buffer, 4, NULL, &event, &iosb);
        WvIofCallDriver(a2, irp);
        CHECK(!memcmp(buffer, "ddddwwww", 8));
        CHECK(((BUILD_SYNC)find("IoBuildSynchronousFsdRequest"))(IRP_MJ_CREATE, a2, NULL, 0, NULL, &event, &iosb) == NULL);
        a2->Flags = (a2->Flags & ~DO_DIRECT_IO) | DO_BUFFERED_IO;
        irp = ((BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest"))(IRP_MJ_READ, a2, buffer, 8, NULL, &iosb);
        IoSetCompletionRoutine(irp, asyncDone, &done, TRUE, TRUE, TRUE);
        WvIofCallDriver(a2, irp);
        CHECK(done == 1);
        a2->Flags &= ~DO_BUFFERED_IO;
    }
    CHECK(blocksOut == baseline + 14);

    /* Power. */
    {
        POWER_STATE s, old;
        PIRP powerIrp = NULL;
        trace[0] = 0;
        s.DeviceState = PowerDeviceD3;
        CHECK(((REQUEST_POWER)find("PoRequestPowerIrp"))(a, IRP_MN_SET_POWER, s, powerComplete, NULL, &powerIrp) == STATUS_PENDING);
        CHECK(powerIrp && powerCalls == 0);
        WkSchedPass();
        CHECK(powerCalls == 1 && powerSeen.DeviceState == PowerDeviceD3 && powerStatus == STATUS_SUCCESS && !strcmp(trace, "FP") == 0);
        CHECK(!strcmp(trace, "PF"));
        CHECK(((REQUEST_POWER)find("PoRequestPowerIrp"))(a, IRP_MN_POWER_SEQUENCE, s, powerComplete, NULL, NULL) == STATUS_INVALID_PARAMETER_2);
        old = ((SET_POWER)find("PoSetPowerState"))(a, DevicePowerState, s);
        CHECK(old.DeviceState == PowerDeviceD0 && WkIoExtra(a)->DevicePowerState == PowerDeviceD3);
        s.SystemState = PowerSystemShutdown;
        old = ((SET_POWER)find("PoSetPowerState"))(a, SystemPowerState, s);
        CHECK(old.SystemState == PowerSystemWorking);
    }

    /* The WDM version: Windows 98's 1.0. */
    {
        WDM_VERSION v = (WDM_VERSION)find("IoIsWdmVersionAvailable");
        CHECK(v(1, 0) && v(0, 5) && !v(1, 0x10) && !v(6, 0) && !v(1, 5));
        CHECK(WkIoReportedLevel() == 0x100 && WK_WDM_IMPLEMENTED == 0x100);
        /* The maximum reported level (record 0006, section 13): the ceiling is
         * what is implemented for the start (record 0042, section 3.2), 1.0
         * without the option and 1.20 with it. */
        WkIoSetReportedLevel(0x120, WK_WDM_IMPLEMENTED);
        CHECK(WkIoReportedLevel() == 0x100 && v(1, 0) && !v(1, 0x10));
        WkIoSetReportedLevel(0x100, WK_WDM_IMPLEMENTED_OPTED);
        CHECK(v(1, 0) && !v(1, 0x10));
        WkIoSetReportedLevel(0x110, WK_WDM_IMPLEMENTED_OPTED);
        CHECK(WkIoReportedLevel() == 0x110 && v(1, 0) && v(1, 0x10) && !v(1, 0x20));
        WkIoSetReportedLevel(0x120, WK_WDM_IMPLEMENTED_OPTED);
        CHECK(WkIoReportedLevel() == 0x120 && v(1, 0x20) && !v(1, 0x30));
        WkIoSetReportedLevel(0xFFFFFFFFUL, WK_WDM_IMPLEMENTED_OPTED);
        CHECK(WkIoReportedLevel() == WK_WDM_IMPLEMENTED_OPTED && !v(2, 0) && !v(6, 0));
        /* The routine follows the level it is given, so that a backend that implements more
         * gets the setting with no change (no setting gives a level below 1.0 here). */
        WkIoSetReportedLevel(0x0F0, WK_WDM_IMPLEMENTED_OPTED);
        CHECK(WkIoReportedLevel() == 0x0F0 && v(0, 0xF0) && !v(0, 0xF1) && !v(1, 0));
        WkIoSetReportedLevel(0x100, WK_WDM_IMPLEMENTED);
        CHECK(v(1, 0) && !v(1, 1));
    }

    /* Shutdown notifications, last registered first; one left out by the
     * caller's rule is taken off and sent nothing. */
    {
        REG_SHUTDOWN reg = (REG_SHUTDOWN)find("IoRegisterShutdownNotification");
        trace[0] = 0;
        CHECK(reg(a) == STATUS_SUCCESS && reg(a2) == STATUS_SUCCESS && reg(filter) == STATUS_SUCCESS);
        CHECK(WkIoExtra(a2)->ShutdownNotify && WkIoShutdownCount() == 3);
        ((UNREG_SHUTDOWN)find("IoUnregisterShutdownNotification"))(filter);
        CHECK(WkIoShutdownCount() == 2);
        WkIoShutdown(NULL, NULL, NULL);
        CHECK(!strcmp(trace, "BA") && !WkIoExtra(a)->ShutdownNotify && WkIoShutdownCount() == 0);
        WkIoShutdown(NULL, NULL, NULL);
        CHECK(!strcmp(trace, "BA"));
        trace[0] = 0;
        CHECK(reg(a) == STATUS_SUCCESS && reg(a2) == STATUS_SUCCESS);
        leaveDevice = a2;
        WkIoShutdown(leaveRule, NULL, NULL);
        leaveDevice = NULL;
        CHECK(!strcmp(trace, "A") && !WkIoExtra(a2)->ShutdownNotify && WkIoShutdownCount() == 0);
    }

    /* The send with a bound (design record 0038, section 3.6): answered in
     * time the IRP is the caller's; not answered, STATUS_IO_TIMEOUT after
     * the bound with givenUp set, the caller's count up by one, and the late
     * completion frees the IRP and the record and takes the count down; a
     * stack that completes with STATUS_IO_TIMEOUT itself is answered, the
     * IRP the caller's; at DISPATCH_LEVEL nothing is sent. IRP_MJ_SHUTDOWN
     * to a registered device that holds it is passed over after its bound. */
    {
        ULONG value = 0;
        long before = blocksOut;
        ULONG startMs;
        BOOLEAN givenUp = TRUE;
        PIO_STACK_LOCATION n;
        KIRQL old;
        trace[0] = 0;
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_DPC;
        irp->AssociatedIrp.SystemBuffer = &value;
        CHECK(WkIoSendAndWaitTimed(a, irp, 10000, lateDone, &lateContext, &givenUp) == STATUS_SUCCESS && !givenUp &&
              value == 0xc0ffee && !strcmp(trace, "DF") && lateCalls == 0);
        WvIoFreeIrp(irp);
        CHECK(blocksOut == before);
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_TIMEOUTSTATUS;
        givenUp = TRUE;
        CHECK(WkIoSendAndWaitTimed(a, irp, 10000, lateDone, &lateContext, &givenUp) == STATUS_IO_TIMEOUT && !givenUp && lateCalls == 0);
        WvIoFreeIrp(irp);
        CHECK(blocksOut == before);
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_HOLD;
        irp->AssociatedIrp.SystemBuffer = &value;
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        givenUp = TRUE;
        CHECK(WkIoSendAndWaitTimed(a, irp, 10000, lateDone, &lateContext, &givenUp) == STATUS_INVALID_DEVICE_STATE && !givenUp && !heldIrp);
        WvKfLowerIrql(old);
        heldIrp = NULL;
        autoTick = 1;
        startMs = clockMs;
        CHECK(WkIoSendAndWaitTimed(a, irp, 10000, lateDone, &lateContext, &givenUp) == STATUS_IO_TIMEOUT && givenUp && heldIrp && lateCalls == 0);
        autoTick = 0;
        CHECK(clockMs - startMs >= 10000 && clockMs - startMs < 10100);
        CHECK(blocksOut == before + 2);      /* the IRP and the record, the stack's now; the thread has ended */
        value = 0;
        completeLater(heldIrp);
        heldIrp = NULL;
        CHECK(blocksOut == before && value == 0xc0ffee && lateCalls == 1 && lateStatus == STATUS_SUCCESS);
        /* A dispatch routine that waits before it returns: its own thread
         * waits, the waiter gives up at the bound, and once the dispatch
         * goes on and completes, the IRP is freed and lateDone called. */
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_WAITFIRST;
        irp->AssociatedIrp.SystemBuffer = &value;
        WvKeInitializeEvent(&waitFirst, NotificationEvent, FALSE);
        autoTick = 1;
        startMs = clockMs;
        CHECK(WkIoSendAndWaitTimed(a, irp, 10000, lateDone, &lateContext, &givenUp) == STATUS_IO_TIMEOUT && givenUp &&
              waitingFirst == 1);
        autoTick = 0;
        CHECK(clockMs - startMs >= 10000 && clockMs - startMs < 10100 && lateCalls == 1);
        value = 0;
        WvKeSetEvent(&waitFirst, 0, FALSE);
        WkSchedPass();
        WkSchedPass();
        CHECK(waitingFirst == 2 && value == 0xc0ffee && lateCalls == 2 && blocksOut == before);
        /* Given up on, then completed by the test while its dispatch still
         * waits: told at once, the IRP freed then; the thread let go later. */
        irp = WvIoAllocateIrp(filter->StackSize, FALSE);
        n = IoGetNextIrpStackLocation(irp);
        n->MajorFunction = IRP_MJ_DEVICE_CONTROL;
        n->Parameters.DeviceIoControl.IoControlCode = CODE_HOLDWAIT;
        irp->AssociatedIrp.SystemBuffer = &value;
        WvKeInitializeEvent(&waitFirst, NotificationEvent, FALSE);
        heldIrp = NULL;
        autoTick = 1;
        CHECK(WkIoSendAndWaitTimed(a, irp, 10000, lateDone, &lateContext, &givenUp) == STATUS_IO_TIMEOUT && givenUp &&
              waitingFirst == 1 && heldIrp);
        autoTick = 0;
        completeLater(heldIrp);
        heldIrp = NULL;
        CHECK(lateCalls == 3 && lateStatus == STATUS_SUCCESS && waitingFirst == 1);
        WvKeSetEvent(&waitFirst, 0, FALSE);
        WkSchedPass();
        WkSchedPass();
        CHECK(waitingFirst == 2 && lateCalls == 3 && blocksOut == before);
        /* No thread for the dispatch: nothing sent, the IRP the caller's. */
        waitingFirst = 0;
        irp2(filter);
        poolFailAt = 2;                  /* the record, then the thread */
        CHECK(WkIoSendAndWaitTimed(a, lastIrp2, 10000, lateDone, &lateContext, &givenUp) == STATUS_INSUFFICIENT_RESOURCES &&
              !givenUp && waitingFirst == 0);
        poolFailAt = 0;
        WvIoFreeIrp(lastIrp2);
        CHECK(blocksOut == before && lateCalls == 3);
        trace[0] = 0;
        CHECK(((REG_SHUTDOWN)find("IoRegisterShutdownNotification"))(a2) == STATUS_SUCCESS);
        holdShutdown = 1;
        autoTick = 1;
        startMs = clockMs;
        WkIoShutdown(NULL, NULL, NULL);
        autoTick = 0;
        holdShutdown = 0;
        CHECK(!strcmp(trace, "B") && heldIrp && clockMs - startMs >= 10000 && clockMs - startMs < 10100);
        heldIrp->IoStatus.Status = STATUS_SUCCESS;
        WvIofCompleteRequest(heldIrp, IO_NO_INCREMENT);
        heldIrp = NULL;
        CHECK(blocksOut == before);
    }

    /* Driver object extensions. */
    {
        PVOID e1 = NULL, e2 = NULL;
        CHECK(((ALLOC_DREXT)find("IoAllocateDriverObjectExtension"))(lowerDriver, (PVOID)main, 24, &e1) == STATUS_SUCCESS && e1);
        CHECK(((ALLOC_DREXT)find("IoAllocateDriverObjectExtension"))(lowerDriver, (PVOID)main, 24, &e2) == STATUS_OBJECT_NAME_COLLISION && !e2);
        CHECK(((GET_DREXT)find("IoGetDriverObjectExtension"))(lowerDriver, (PVOID)main) == e1);
        CHECK(((GET_DREXT)find("IoGetDriverObjectExtension"))(filterDriver, (PVOID)main) == NULL);
    }

    /* Relations go to the Plug and Play manager. */
    ((INVALIDATE)find("IoInvalidateDeviceRelations"))(a, BusRelations);
    CHECK(invalidations == 1 && invalidatedPdo == a);

    /* The retained verify setter neither completes the IRP nor owns a
     * reference. The final pool balance detects a retained device. */
    {
        typedef VOID (*SET_VERIFY)(PIRP, PDEVICE_OBJECT);
        SET_VERIFY set = (SET_VERIFY)find("IoSetHardErrorOrVerifyDevice");
        IRP packet = {0};
        packet.IoStatus.Status = STATUS_UNSUCCESSFUL;
        packet.IoStatus.Information = 17;
        CHECK(set != NULL && findIn(WkIoExports, "IoGetDeviceToVerify") == NULL);
        set(&packet, a);
        set(&packet, a2);
        set(&packet, NULL);
        CHECK(packet.IoStatus.Status == STATUS_UNSUCCESSFUL && packet.IoStatus.Information == 17);
    }

    /* Deletion with a reference outstanding. */
    CHECK(((DELETE_LINK)find("IoDeleteSymbolicLink"))(&linkName) == STATUS_SUCCESS);
    CHECK(((DELETE_LINK)find("IoDeleteSymbolicLink"))(&linkName) == STATUS_OBJECT_NAME_NOT_FOUND);
    ((DETACH)find("IoDetachDevice"))(a);
    WvIoDeleteDevice(filter);
    WkObjectReference(a);
    WvIoDeleteDevice(a);
    CHECK(WkNameResolve(&devName) == NULL && WkIoExtra(a) && WkIoExtra(a)->Deleted && lowerDriver->DeviceObject == a2);
    WvIoDeleteDevice(a);                   /* a second delete changes nothing */
    WkObjectDereference(a);
    WvIoDeleteDevice(a2);
    CHECK(lowerDriver->DeviceObject == NULL);
    /* One configuration block for every caller, its counts zero at the start and
     * a driver's own count kept (design record 0025, section 3.4). */
    {
        typedef PCONFIGURATION_INFORMATION (*CONFIG)(VOID);
        PCONFIGURATION_INFORMATION c1 = ((CONFIG)find("IoGetConfigurationInformation"))();
        CHECK(c1 && c1->DiskCount == 0 && c1->SerialCount == 0 && c1->ParallelCount == 0 && !c1->AtDiskPrimaryAddressClaimed);
        c1->SerialCount++;
        CHECK(((CONFIG)find("IoGetConfigurationInformation"))() == c1 && c1->SerialCount == 1);
        c1->SerialCount--;
    }
    WkObjectDereference(lowerDriver);
    WkObjectDereference(filterDriver);
    CHECK(blocksOut == baseline);

    if (failures) {
        printf("FAIL: %d of %d I/O manager checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d I/O manager checks: sends refused where no wait is possible (DISPATCH_LEVEL, a DPC), devices, names and collisions, stacks attached and detached, links, "
           "IoGetDeviceObjectPointer with CREATE, CLEANUP, CLOSE and a failing CREATE, each IoBuild request and its "
           "copy-back, pending from a DPC and the work queue, completion routines and PendingReturned, cancellation, "
           "waits in and outside threads, power requests and states, the WDM version, shutdown order, driver "
           "extensions, deletion with references held, the configuration block; nothing leaked.\n", checks);
    return 0;
}
