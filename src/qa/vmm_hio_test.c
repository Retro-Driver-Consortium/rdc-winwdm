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
#include <malloc.h>
#include "vxd_host.h"

ULONG WkPlat31WdmLevel(VOID) { return WK_WDM_IMPLEMENTED; }
static ULONG vmmVersion = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static long blocksOut;
static int mdlFrees;
static PIRP quarantineIrp;
static PVOID watchedBuffer;
static int bufferFrees;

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
static unsigned hardErrorLines;         /* IoRaiseInformationalHardError's reports */
VOID WkPlatDebug(PCSTR text)
{
    if (!strncmp(text, "WINWDM: hard error ", 19)) ++hardErrorLines;
}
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
static ULONG_PTR platformThread = 1;    /* the VMM thread a gateway caller runs on */
ULONG_PTR WkPlatCurrentThread(VOID) { return platformThread; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

static int poolFailAt;                  /* the allocation of this number from now fails */
static void (*onPool)(void);            /* called once, in place of whatever may run there */
static int poison;                      /* what is freed is overwritten, and its memory not used again */
PVOID WkPoolAllocate(SIZE_T n)
{
    void (*hook)(void) = onPool;
    onPool = NULL;
    if (hook) hook();
    if (poolFailAt && !--poolFailAt) return NULL;
    ++blocksOut;
    return calloc(1, n);
}
VOID WkPoolFree(PVOID p)
{
    if (!p) return;
    if (p == watchedBuffer && ++bufferFrees > 1) return;
    --blocksOut;
    WkSchedForgetMutants(p, malloc_usable_size(p));     /* as vxd_mem.c does */
    if (p == quarantineIrp) quarantineIrp->AllocationFlags = 0xff;
    else if (poison) memset(p, 0xdd, malloc_usable_size(p));
    else free(p);
}

/* MDLs as vxd_mem.c makes them, reduced to what the I/O manager relies on. */
PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL mdl = WkPoolAllocate(sizeof(MDL));
    (void)charge;
    if (!mdl) return NULL;
    mdl->StartVa = address;
    mdl->ByteCount = length;
    if (irp) {
        if (!secondary) irp->MdlAddress = mdl;
        else { PMDL m = irp->MdlAddress; while (m->Next) m = m->Next; m->Next = mdl; }
    }
    return mdl;
}
static PMDL lockedMdl;

VOID NTAPI WvIoFreeMdl(PMDL mdl)
{
    CHECK(!mdl || lockedMdl != mdl);
    if (lockedMdl == mdl) lockedMdl = NULL;
    ++mdlFrees;
    WkPoolFree(mdl);
}
VOID NTAPI wkMmUnlockPages(PMDL mdl)
{
    if (lockedMdl == mdl) lockedMdl = NULL;
}
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { mdl->MappedSystemVa = mdl->StartVa; }

static BOOLEAN lockWrite, lockFails;
static int lockAttempts;

BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write)
{
    ++lockAttempts;
    if (lockFails) return FALSE;
    CHECK(!lockedMdl);
    lockedMdl = mdl;
    lockWrite = write;
    mdl->MappedSystemVa = mdl->StartVa;
    return TRUE;
}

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
    WkPoolFree(irp->AssociatedIrp.SystemBuffer);
    irp->AssociatedIrp.SystemBuffer = NULL;
    quarantineIrp = irp;
    WvIoFreeIrp(irp);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* ------------------------------------------- hard errors and device verify */

typedef BOOLEAN (*HARD_MODE)(BOOLEAN);
typedef VOID (*SET_DEVICE_TO_VERIFY)(PIRP, PDEVICE_OBJECT);
typedef PDEVICE_OBJECT (*GET_DEVICE_TO_VERIFY)(PVOID);
typedef BOOLEAN (*RAISE_INFORMATIONAL)(NTSTATUS, PUNICODE_STRING, PVOID);

/* A WINWDM thread sets its own mode and device, then ends holding both. */
static VOID verifyThread(PVOID context)
{
    HARD_MODE mode = (HARD_MODE)find("IoSetThreadHardErrorMode");
    SET_DEVICE_TO_VERIFY set = (SET_DEVICE_TO_VERIFY)find("IoSetHardErrorOrVerifyDevice");
    IRP packet = {0};
    packet.Tail.Overlay.Thread = WkSchedSelf();
    CHECK(mode(FALSE));
    set(&packet, context);
    CHECK(WvIoGetDeviceToVerify(packet.Tail.Overlay.Thread) == context);
    CHECK(WkSchedHardErrorsDisabled(NULL));
}

/* A gateway caller on another VMM thread has its own record: a built
 * request names it, and its state is not the system record's. */
static PVOID gatewayThread;
static ULONG gatewayVerify(PVOID context)
{
    HARD_MODE mode = (HARD_MODE)find("IoSetThreadHardErrorMode");
    SET_DEVICE_TO_VERIFY set = (SET_DEVICE_TO_VERIFY)find("IoSetHardErrorOrVerifyDevice");
    BUILD_IOCTL build = (BUILD_IOCTL)find("IoBuildDeviceIoControlRequest");
    PIRP request = build(CODE_HOLD, context, NULL, 0, NULL, 0, FALSE, NULL, NULL);
    gatewayThread = WkSchedSelf();
    WkObjectReference(gatewayThread);
    CHECK(mode(FALSE));
    CHECK(request != NULL);
    if (request) {
        CHECK(request->Tail.Overlay.Thread == gatewayThread);
        set(request, context);
        WvIoFreeIrp(request);
    }
    CHECK(WvIoGetDeviceToVerify(gatewayThread) == context);
    return 42;
}

/* A thread ends with one built request pending and another to be reused. */
static PIRP pendingVerify, reusableVerify;
static KEVENT verifyCompleted;
static IO_STATUS_BLOCK verifyStatus;
static VOID verifyWithPendingIrps(PVOID context)
{
    HARD_MODE mode = (HARD_MODE)find("IoSetThreadHardErrorMode");
    BUILD_IOCTL build = (BUILD_IOCTL)find("IoBuildDeviceIoControlRequest");
    PDEVICE_OBJECT device = context;
    CHECK(mode(FALSE));
    pendingVerify = build(CODE_HOLD, device, NULL, 0, NULL, 0, FALSE, &verifyCompleted, &verifyStatus);
    reusableVerify = build(CODE_HOLD, device, NULL, 0, NULL, 0, FALSE, NULL, NULL);
    CHECK(pendingVerify != NULL && reusableVerify != NULL);
    if (pendingVerify) {
        CHECK(pendingVerify->Tail.Overlay.Thread == WkSchedSelf());
        CHECK(WvIofCallDriver(device, pendingVerify) == STATUS_PENDING);
    }
}

static VOID hardErrorsAndVerify(PDEVICE_OBJECT a, PDEVICE_OBJECT a2)
{
    SET_DEVICE_TO_VERIFY set = (SET_DEVICE_TO_VERIFY)find("IoSetHardErrorOrVerifyDevice");
    GET_DEVICE_TO_VERIFY get = (GET_DEVICE_TO_VERIFY)find("IoGetDeviceToVerify");
    HARD_MODE mode = (HARD_MODE)find("IoSetThreadHardErrorMode");
    RAISE_INFORMATIONAL report = (RAISE_INFORMATIONAL)find("IoRaiseInformationalHardError");
    typedef VOID (*REUSE)(PIRP, NTSTATUS);
    REUSE reuse = (REUSE)find("IoReuseIrp");
    PVOID issuer = WkSchedSelf(), worker = NULL;
    long before = blocksOut;
    IRP packet = {0};

    CHECK(set != NULL && get != NULL && mode != NULL && report != NULL && reuse != NULL);
    if (!set || !get || !mode || !report || !reuse) return;
    packet.IoStatus.Status = STATUS_UNSUCCESSFUL;
    packet.IoStatus.Information = 17;
    /* An IRP that names no thread leaves every thread's state alone. */
    CHECK(get(issuer) == NULL && get(NULL) == NULL);
    set(&packet, a);
    CHECK(get(issuer) == NULL && blocksOut == before);
    packet.Tail.Overlay.Thread = issuer;
    set(&packet, a);
    CHECK(get(issuer) == a);
    set(&packet, a2);
    CHECK(get(issuer) == a2);
    set(&packet, NULL);
    CHECK(get(issuer) == NULL);
    CHECK(packet.IoStatus.Status == STATUS_UNSUCCESSFUL && packet.IoStatus.Information == 17);

    /* The mode: the previous one returned; a disabled thread reports nothing. */
    hardErrorLines = 0;
    CHECK(mode(FALSE));
    CHECK(!mode(FALSE));
    CHECK(!report(STATUS_UNSUCCESSFUL, NULL, issuer) && hardErrorLines == 0);
    CHECK(!report(STATUS_UNSUCCESSFUL, NULL, NULL) && hardErrorLines == 0);

    /* Another thread's mode and device are its own and end with it; a
     * late setter on the ended thread keeps nothing. */
    CHECK(NT_SUCCESS(WkSchedCreateThread(verifyThread, a, &worker)));
    WkSchedPass();
    CHECK(get(issuer) == NULL && WkSchedHardErrorsDisabled(issuer));
    if (worker) {
        CHECK(get(worker) == NULL && !WkSchedHardErrorsDisabled(worker));
        packet.Tail.Overlay.Thread = worker;
        set(&packet, a);
        CHECK(get(worker) == NULL);
        WkObjectDereference(worker);
    }
    CHECK(!mode(TRUE));
    CHECK(mode(TRUE));
    CHECK(!report(STATUS_UNSUCCESSFUL, NULL, issuer) && hardErrorLines == 1);
    CHECK(blocksOut == before);

    /* A gateway caller on another VMM thread; its record ends with it. */
    platformThread = 2;
    CHECK(WkSchedEntry(gatewayVerify, a2) == 42);
    platformThread = 1;
    CHECK(WkSchedSelf() == issuer && mode(TRUE) && get(issuer) == NULL);
    if (gatewayThread) {
        CHECK(gatewayThread != issuer && get(gatewayThread) == a2);
        CHECK(WkSchedHardErrorsDisabled(gatewayThread));
        WkSchedDestroyThread(2);
        CHECK(get(gatewayThread) == NULL && !WkSchedHardErrorsDisabled(gatewayThread));
        WkObjectDereference(gatewayThread);
        gatewayThread = NULL;
    }
    CHECK(blocksOut == before);

    /* A pending built request keeps its thread after the thread ends;
     * reuse and completion each release the reference they hold. */
    WvKeInitializeEvent(&verifyCompleted, NotificationEvent, FALSE);
    CHECK(NT_SUCCESS(WkSchedCreateThread(verifyWithPendingIrps, a, NULL)));
    WkSchedPass();
    if (pendingVerify && reusableVerify && heldIrp == pendingVerify) {
        PVOID ended = pendingVerify->Tail.Overlay.Thread;
        CHECK(ended && ended != issuer && reusableVerify->Tail.Overlay.Thread == ended);
        CHECK(get(ended) == NULL && !WkSchedHardErrorsDisabled(ended));
        set(pendingVerify, a);
        CHECK(get(ended) == NULL);
        reuse(reusableVerify, STATUS_SUCCESS);
        CHECK(reusableVerify->Tail.Overlay.Thread == NULL);
        WvIoFreeIrp(reusableVerify);
        pendingVerify->IoStatus.Status = STATUS_SUCCESS;
        WvIofCompleteRequest(pendingVerify, IO_NO_INCREMENT);
        heldIrp = NULL;
        CHECK(verifyCompleted.Header.SignalState == 1 && verifyStatus.Status == STATUS_SUCCESS);
    } else {
        CHECK(!"the pending verify requests were built and held");
    }
    pendingVerify = reusableVerify = NULL;
    CHECK(blocksOut == before);
}

static VOID checkAsyncRequestor(PVOID context)
{
    PDEVICE_OBJECT device = context;
    BUILD_ASYNC build = (BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest");
    IO_STATUS_BLOCK status;
    PIRP request = build(IRP_MJ_FLUSH_BUFFERS, device, NULL, 0, NULL, &status);
    CHECK(request && request->Tail.Overlay.Thread == WkSchedSelf());
    WvIoFreeIrp(request);
}

static NTSTATUS asyncContinue(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    ++*(int *)context;
    return STATUS_SUCCESS;
}

static VOID checkAsyncBufferedCompletion(PDEVICE_OBJECT device)
{
    BUILD_ASYNC build = (BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest");
    IO_STATUS_BLOCK status;
    char buffer[8];
    long before = blocksOut;
    int stop, calls = 0;

    for (stop = 0; stop <= 1; ++stop) {
        PIRP request = build(IRP_MJ_READ, device, buffer, sizeof(buffer), NULL, &status);
        CHECK(request && (request->Flags & IRP_DEALLOCATE_BUFFER));
        if (!request) continue;
        watchedBuffer = request->AssociatedIrp.SystemBuffer;
        bufferFrees = 0;
        CHECK(watchedBuffer && blocksOut == before + 2);
        IoSetCompletionRoutine(request, stop ? stopHere : asyncContinue, &calls, TRUE, TRUE, TRUE);
        CHECK(WvIofCallDriver(device, request) == STATUS_SUCCESS);
        if (stop) {
            CHECK(bufferFrees == 0 && blocksOut == before + 2);
            WkPoolFree(request->AssociatedIrp.SystemBuffer);
            WvIoFreeIrp(request);
        } else {
            CHECK(status.Status == STATUS_SUCCESS && status.Information == sizeof(buffer));
        }
        CHECK(bufferFrees == 1 && blocksOut == before);
        watchedBuffer = NULL;
    }
    CHECK(calls == 2);
}

static VOID checkAsyncDirectCompletion(PDEVICE_OBJECT device)
{
    BUILD_ASYNC build = (BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest");
    long before = blocksOut;
    IO_STATUS_BLOCK status;
    char buffer[8];
    PIRP request;
    PMDL mdl;
    int withRoutine, calls = 0;

    for (withRoutine = 0; withRoutine <= 1; ++withRoutine) {
        request = build(IRP_MJ_READ, device, buffer, sizeof(buffer), NULL, &status);
        CHECK(request && request->MdlAddress);
        if (!request) continue;
        mdl = request->MdlAddress;
        /* Direct FSD requests start without a system buffer. Exercise both
         * cleanup paths by attaching one for the I/O manager to deallocate. */
        request->AssociatedIrp.SystemBuffer = WkPoolAllocate(sizeof(buffer));
        request->Flags |= IRP_DEALLOCATE_BUFFER;
        CHECK(blocksOut == before + 3);
        if (withRoutine) IoSetCompletionRoutine(request, asyncContinue, &calls, TRUE, TRUE, TRUE);
        CHECK(WvIofCallDriver(device, request) == STATUS_SUCCESS);
        CHECK(status.Status == STATUS_SUCCESS && status.Information == sizeof(buffer));
        CHECK(blocksOut == before && !lockedMdl);
        if (blocksOut == before + 3 && lockedMdl == mdl && lockedMdl) {
            WkPoolFree(request->AssociatedIrp.SystemBuffer);
            request->AssociatedIrp.SystemBuffer = NULL;
            wkMmUnlockPages(mdl);
            WvIoFreeMdl(mdl);
            WvIoFreeIrp(request);
        }
    }
    CHECK(calls == 1);

    request = build(IRP_MJ_READ, device, buffer, sizeof(buffer), NULL, &status);
    CHECK(request && request->MdlAddress);
    if (request) {
        mdl = request->MdlAddress;
        IoSetCompletionRoutine(request, stopHere, &calls, TRUE, TRUE, TRUE);
        CHECK(WvIofCallDriver(device, request) == STATUS_SUCCESS);
        CHECK(calls == 2 && blocksOut == before + 2 && lockedMdl == mdl);
        if (lockedMdl == mdl && lockedMdl) {
            wkMmUnlockPages(mdl);
            WvIoFreeMdl(mdl);
        }
        if (blocksOut == before + 1) WvIoFreeIrp(request);
        CHECK(blocksOut == before && !lockedMdl);
    }

    request = build(IRP_MJ_READ, device, buffer, sizeof(buffer), NULL, &status);
    CHECK(request && request->MdlAddress);
    if (request) {
        mdl = request->MdlAddress;
        WvIoFreeIrp(request);
        CHECK(blocksOut == before + 1 && lockedMdl == mdl);
        if (lockedMdl == mdl && lockedMdl) {
            wkMmUnlockPages(mdl);
            WvIoFreeMdl(mdl);
        }
        CHECK(blocksOut == before && !lockedMdl);
    }
}

static VOID checkAsyncDirect(PDEVICE_OBJECT device)
{
    BUILD_ASYNC build = (BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest");
    ULONG flags = device->Flags;
    long before = blocksOut;
    int attempts = lockAttempts;
    LARGE_INTEGER offset;
    IO_STATUS_BLOCK status;
    char buffer[8];
    PIRP request;
    int read;
    offset.QuadPart = 17;
    device->Flags = (flags & ~DO_BUFFERED_IO) | DO_DIRECT_IO;
    for (read = 0; read <= 1; ++read) {
        request = build(read ? IRP_MJ_READ : IRP_MJ_WRITE, device, buffer, sizeof(buffer), &offset, &status);
        CHECK(request && request->MdlAddress && lockedMdl == request->MdlAddress && lockWrite == read);
        if (request) {
            CHECK(IoGetNextIrpStackLocation(request)->Parameters.Read.Length == sizeof(buffer));
            CHECK(IoGetNextIrpStackLocation(request)->Parameters.Read.ByteOffset.QuadPart == 17);
            if (lockedMdl) {
                /* Model the caller unlocking and freeing the MDL before IoFreeIrp. */
                PMDL mdl = lockedMdl;
                wkMmUnlockPages(mdl);
                WvIoFreeMdl(mdl);
            }
            WvIoFreeIrp(request);
        }
    }
    CHECK(lockAttempts == attempts + 2 && blocksOut == before && !lockedMdl);
    poolFailAt = 2;
    request = build(IRP_MJ_READ, device, buffer, sizeof(buffer), &offset, &status);
    CHECK(!request && blocksOut == before && lockAttempts == attempts + 2);
    WvIoFreeIrp(request);
    lockFails = TRUE;
    request = build(IRP_MJ_READ, device, buffer, sizeof(buffer), &offset, &status);
    lockFails = FALSE;
    CHECK(!request && blocksOut == before && lockAttempts == attempts + 3 && !lockedMdl);
    WvIoFreeIrp(request);
    checkAsyncDirectCompletion(device);
    device->Flags = flags;
}

static PDEVICE_OBJECT threadTarget;
static NTSTATUS threadStatus = 1;
static ULONG threadReply;
/* A driver's thread that sends again and again, each request answered at
 * once: it never waits by itself (design record 0214). */
static PDEVICE_OBJECT spinTarget;
enum { SPIN_OWN, SPIN_CLOCK, SPIN_TWO, SPIN_ABOVE, SPIN_YIELD, SPIN_TURNS, SPIN_CRITICAL, SPIN_GUARDED, SPIN_IMAGE, SPIN_MADE, SPIN_LATE,
    SPIN_APC, SPIN_DISPATCH, SPIN_MUTEX, SPIN_FPU, SPIN_NOT95, SPIN_WAYS };
ULONG Wk600GuardedRegion(LONG change);
static BOOLEAN spinStop;
static int spinWay;
static int spinRounds, spinSeen, spinLower;
static VOID spinEnder(PVOID ctx);
/* spinEnder in a thread of a lower priority. */
static VOID makeEnder(VOID)
{
    PVOID made;
    CHECK(NT_SUCCESS(WkSchedCreateThread(spinEnder, NULL, &made)));
    ((KPRIORITY (NTAPI *)(PKTHREAD, KPRIORITY))find("KeSetPriorityThread"))((PKTHREAD)made, 1);
    WkObjectDereference(made);
}
static VOID spinner(PVOID ctx)
{
    BUILD_IOCTL build = (BUILD_IOCTL)find("IoBuildDeviceIoControlRequest");
    NTSTATUS (FASTCALL *call)(PDEVICE_OBJECT, PIRP) =
        (NTSTATUS (FASTCALL *)(PDEVICE_OBJECT, PIRP))find("IofCallDriver");
    VOID (NTAPI *enter)(VOID) = (VOID (NTAPI *)(VOID))find("KeEnterCriticalRegion");
    VOID (NTAPI *leave)(VOID) = (VOID (NTAPI *)(VOID))find("KeLeaveCriticalRegion");
    KMUTEX mutex;
    KIRQL irql = PASSIVE_LEVEL;
    if (ctx) ((KPRIORITY (NTAPI *)(PKTHREAD, KPRIORITY))find("KeSetPriorityThread"))(WkSchedCurrentThread(), 10);
    if (spinWay == SPIN_CRITICAL) enter();
    if (spinWay == SPIN_GUARDED) Wk600GuardedRegion(1);
    if (spinWay == SPIN_MADE) makeEnder();
    if (spinWay == SPIN_MUTEX) {
        ((VOID (NTAPI *)(PRKMUTEX, ULONG))find("KeInitializeMutex"))(&mutex, 0);
        CHECK(WvKeWaitForSingleObject(&mutex, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    }
    if (spinWay == SPIN_FPU) ++WkFpuDepth;
    if (spinWay == SPIN_APC) irql = WvKfRaiseIrql(APC_LEVEL);
    if (spinWay == SPIN_DISPATCH) irql = WvKfRaiseIrql(DISPATCH_LEVEL);
    for (; !spinStop && spinRounds < 400; ++spinRounds) {
        ULONG in = 1, out = 0;
        KEVENT event;
        IO_STATUS_BLOCK iosb;
        PIRP irp;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = build(CODE_SYNC, spinTarget, &in, 4, &out, 4, FALSE, &event, &iosb);
        if (!irp) break;
        call(spinTarget, irp);
        if (!ctx) ++spinLower;
        ++clockMs;
    }
    if (spinWay == SPIN_APC || spinWay == SPIN_DISPATCH) WvKfLowerIrql(irql);
    if (spinWay == SPIN_FPU) --WkFpuDepth;
    if (spinWay == SPIN_MUTEX) ((LONG (NTAPI *)(PRKMUTEX, BOOLEAN))find("KeReleaseMutex"))(&mutex, FALSE);
    if (spinWay == SPIN_GUARDED) Wk600GuardedRegion(-1);
    if (spinWay == SPIN_CRITICAL) leave();
}

/* The turns that one rest owes. Three threads of a low priority wait, the
 * second ran longest ago but one; the resting one, above them, has made the
 * second and the first ready in that order. Each has one turn before it, the
 * one that ran longest ago first. The third becomes ready only after the
 * rest: nothing is owed to it any more, though it has not run since. */
static KEVENT turnEvents[3];
static VOID turnTaker(PVOID ctx)
{
    ULONG_PTR n = (ULONG_PTR)ctx;
    char name[2] = { (char)('1' + n), 0 };
    WvKeWaitForSingleObject(&turnEvents[n], Executive, KernelMode, FALSE, NULL);
    note(name);
}
static VOID turnGiver(PVOID ctx)
{
    LARGE_INTEGER zero;
    PIRP irp;
    ULONG value = 0;
    (void)ctx;
    zero.QuadPart = 0;
    irp = WvIoAllocateIrp(spinTarget->StackSize, FALSE);
    if (!irp) return;
    IoGetNextIrpStackLocation(irp)->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    IoGetNextIrpStackLocation(irp)->Parameters.DeviceIoControl.IoControlCode = CODE_SYNC;
    irp->AssociatedIrp.SystemBuffer = &value;
    WvKeSetEvent(&turnEvents[1], 0, FALSE);
    WvKeSetEvent(&turnEvents[0], 0, FALSE);
    clockMs += 60;
    ((NTSTATUS (FASTCALL *)(PDEVICE_OBJECT, PIRP))find("IofCallDriver"))(spinTarget, irp);
    note("r");
    WvIoFreeIrp(irp);
    WvKeSetEvent(&turnEvents[2], 0, FALSE);
    ((NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))find("KeDelayExecutionThread"))(KernelMode, FALSE, &zero);
    note("y");
}
/* Ready again at once each time, until the spinning thread has ended. With
 * SPIN_TURNS the other's rest runs out during its turn; spinTwice counts the
 * turns that it has with no request sent since the one before. */
static int spinTwice;
static VOID spinYielder(PVOID ctx)
{
    NTSTATUS (NTAPI *delay)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER) =
        (NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))find("KeDelayExecutionThread");
    LARGE_INTEGER zero;
    (void)ctx;
    zero.QuadPart = 0;
    for (spinTwice = spinSeen = 0; spinSeen < 5000 && spinRounds < 400; ++spinSeen) {
        int rounds = spinRounds;
        if (spinWay == SPIN_TURNS) clockMs += 2;
        delay(KernelMode, FALSE, &zero);
        if (rounds == spinRounds) ++spinTwice;
    }
}
static VOID spinEnder(PVOID ctx)
{
    LARGE_INTEGER zero;
    (void)ctx;
    zero.QuadPart = 0;
    /* With SPIN_ABOVE only once the lower one has had more than one turn. */
    while (spinWay == SPIN_ABOVE && spinLower < 60 && spinRounds < 400)
        ((NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))find("KeDelayExecutionThread"))(KernelMode, FALSE, &zero);
    spinSeen = spinRounds;
    spinStop = TRUE;
}
/* With SPIN_LATE it runs during the first rest, makes the ending thread and
 * lets the rest run out; with SPIN_MADE the spinning thread has made it. */
static VOID spinMaker(PVOID ctx)
{
    (void)ctx;
    if (spinWay == SPIN_LATE) { makeEnder(); clockMs += 2; }
}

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

static VOID builtFileCompletion(PDEVICE_OBJECT dev)
{
    BUILD_SYNC buildRead = (BUILD_SYNC)find("IoBuildSynchronousFsdRequest");
    BUILD_IOCTL buildIoctl = (BUILD_IOCTL)find("IoBuildDeviceIoControlRequest");
    PFILE_OBJECT file = WkObjectCreate(sizeof(*file), WK_OBJECT_FILE, NULL);
    PKEVENT event = WkObjectCreate(sizeof(*event), WK_OBJECT_EVENT, NULL);
    KEVENT local;
    IO_STATUS_BLOCK io;
    PIRP irp;
    long baseline = blocksOut;
    unsigned i;

    for (i = 0; i < 4; ++i) {
        PKEVENT userEvent = (i == 0 || i == 3) ? event : (i == 1 ? NULL : &local);
        file->Flags = i == 1 ? 0 : FO_SYNCHRONOUS_IO;
        WvKeInitializeEvent(&file->Event, NotificationEvent, FALSE);
        if (userEvent) WvKeInitializeEvent(userEvent, NotificationEvent, FALSE);
        file->FinalStatus = STATUS_PENDING;
        io.Status = STATUS_PENDING;
        io.Information = 0;
        if (i >= 2) {
            irp = buildIoctl(CODE_NEITHER, dev, NULL, 0, NULL, 0, FALSE, userEvent, &io);
            irp->Flags |= IRP_SYNCHRONOUS_API;
        } else {
            irp = buildRead(IRP_MJ_READ, dev, NULL, 0, NULL, userEvent, &io);
        }
        WkObjectReference(file);
        if (i == 0) WkObjectReference(event);
        irp->Tail.Overlay.OriginalFileObject = file;
        irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
        irp->IoStatus.Information = 17;
        WvIofCompleteRequest(irp, 0);
        CHECK(io.Status == STATUS_UNSUCCESSFUL && io.Information == 17);
        CHECK(file->FinalStatus == STATUS_UNSUCCESSFUL && file->Event.Header.SignalState);
        CHECK(blocksOut == baseline);
        if (blocksOut < baseline) return; /* An object was freed erroneously. */
        CHECK(!userEvent || userEvent->Header.SignalState);
    }

    /* A builder request without a file keeps its existing event ownership. */
    WvKeClearEvent(event);
    irp = buildRead(IRP_MJ_READ, dev, NULL, 0, NULL, event, &io);
    WvIofCompleteRequest(irp, 0);
    CHECK(event->Header.SignalState && blocksOut == baseline);

    /* An internal request with OriginalFileObject is still caller-owned. */
    WvKeClearEvent(&file->Event);
    file->FinalStatus = STATUS_PENDING;
    irp = WvIoAllocateIrp(dev->StackSize, FALSE);
    irp->Tail.Overlay.OriginalFileObject = file;
    WvIofCompleteRequest(irp, 0);
    CHECK(file->FinalStatus == STATUS_PENDING && !file->Event.Header.SignalState);
    CHECK(blocksOut == baseline + 1);
    if (blocksOut == baseline + 1) WvIoFreeIrp(irp);
    WkObjectDereference(file);
    WkObjectDereference(event);
    CHECK(blocksOut == baseline - 2);
}

static int deferredRemovals;

static VOID removeDeferredObject(PVOID object)
{
    volatile char stackByte = 0;
    ULONG_PTR low, high;
    WkSchedStackLimits(&low, &high);
    CHECK(WkSchedInThread() && WkIrql == PASSIVE_LEVEL);
    CHECK(low <= (ULONG_PTR)&stackByte && (ULONG_PTR)&stackByte < high);
    CHECK(WkObjectIs(object, WK_OBJECT_OTHER));
    ++deferredRemovals;
}

/* Mutexes held in a device that is deleted (design record 0215, section 3):
 * while something else keeps the device they stay held and can be released;
 * when its memory goes their records go, and only theirs. */
ULONG WkSchedTestHeld(VOID);
static void testHeldMutexInDevice(PDRIVER_OBJECT owner)
{
    VOID (NTAPI *init)(PRKMUTEX, ULONG) = (VOID (NTAPI *)(PRKMUTEX, ULONG))find("KeInitializeMutex");
    LONG (NTAPI *release)(PRKMUTEX, BOOLEAN) = (LONG (NTAPI *)(PRKMUTEX, BOOLEAN))find("KeReleaseMutex");
    KMUTEX before, after;
    PKMUTEX inside;
    PDEVICE_OBJECT device;
    long blocks = blocksOut;
    CHECK(WvIoCreateDevice(owner, 2 * sizeof(KMUTEX), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device) == STATUS_SUCCESS);
    inside = device->DeviceExtension;
    init(&before, 0); init(&after, 0); init(inside, 0); init(inside + 1, 0);
    CHECK(WvKeWaitForSingleObject(&before, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(WvKeWaitForSingleObject(inside, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(WvKeWaitForSingleObject(inside + 1, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    CHECK(WvKeWaitForSingleObject(&after, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
    WkObjectReference(device);
    WvIoDeleteDevice(device);
    CHECK(blocksOut == blocks + 1 && inside->OwnerThread && WkSchedTestHeld() == 4);
    CHECK(release(inside + 1, FALSE) == 0 && WkSchedTestHeld() == 3);
    WkObjectDereference(device);
    CHECK(blocksOut == blocks && WkSchedTestHeld() == 2);
    CHECK(release(&after, FALSE) == 0 && release(&before, FALSE) == 0 && WkSchedTestHeld() == 0);
}

static void testDeferredDelete(void)
{
    long before = blocksOut;
    PVOID object = WkObjectCreate(1, WK_OBJECT_OTHER, removeDeferredObject);
    KIRQL old;
    CHECK(object != NULL);
    if (!object) return;
    WkObjectReference(object);
    WkVxdDereferenceObjectDeferDelete(object);
    WkSchedPass();
    CHECK(deferredRemovals == 0 && blocksOut == before + 1);
    if (deferredRemovals || blocksOut != before + 1) return;

    old = WvKfRaiseIrql(DISPATCH_LEVEL);
    WkVxdDereferenceObjectDeferDelete(object);
    CHECK(deferredRemovals == 0 && blocksOut == before + 1 && WkIrql == DISPATCH_LEVEL);
    WvKfLowerIrql(old);
    WkSchedPass();
    CHECK(deferredRemovals == 1 && blocksOut == before);
}

/* What a power request holds from its admission to its completion, and what
 * is admitted (design record 0185, section 1.4). */
typedef NTSTATUS (NTAPI *PW_REQUEST)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PREQUEST_POWER_COMPLETE, PVOID, PIRP *);
typedef VOID (NTAPI *PW_DETACH)(PDEVICE_OBJECT);
static PDRIVER_OBJECT pwDriver;
static PDEVICE_OBJECT pwLower, pwUpper, pwSeen, pwTold;
static int pwDispatched, pwForwarded, pwCompleted;
static BOOLEAN pwRemoved;               /* the upper driver's remove lock, taken by its removal */
static NTSTATUS pwStatus;

static BOOLEAN pwWhole(PDEVICE_OBJECT d) { return (BOOLEAN)(WkIoExtra(d) != NULL && d->Type == IO_TYPE_DEVICE && d->DriverObject == pwDriver); }
static NTSTATUS NTAPI pwDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(pwWhole(device));
    ++pwDispatched;
    pwSeen = device;
    irp->IoStatus.Status = STATUS_SUCCESS;
    if (device == pwUpper && pwRemoved) irp->IoStatus.Status = STATUS_DELETE_PENDING;
    else if (device == pwUpper) {
        /* The top forwards to the device below it. */
        ++pwForwarded;
        CHECK(pwWhole(pwLower));
        IoSkipCurrentIrpStackLocation(irp);
        return WvIofCallDriver(pwLower, irp);
    }
    WvIofCompleteRequest(irp, 0);
    return STATUS_SUCCESS;
}
static VOID NTAPI pwDone(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state, PVOID context, PIO_STATUS_BLOCK status)
{
    CHECK(pwWhole(device) && minor == IRP_MN_SET_POWER && state.DeviceState == PowerDeviceD3 && !context);
    pwTold = device;
    pwStatus = status->Status;
    ++pwCompleted;
}
static void pwStack(void)
{
    pwDispatched = pwForwarded = pwCompleted = 0;
    pwRemoved = FALSE;
    pwSeen = pwTold = NULL;
    CHECK(WvIoCreateDevice(pwDriver, 0, NULL, 0x22, 0, FALSE, &pwLower) == STATUS_SUCCESS);
    CHECK(WvIoCreateDevice(pwDriver, 0, NULL, 0x22, 0, FALSE, &pwUpper) == STATUS_SUCCESS);
    CHECK(WvIoAttachDeviceToDeviceStack(pwUpper, pwLower) == pwLower);
}
static void pwUpperGoes(void)
{
    pwRemoved = TRUE;
    ((PW_DETACH)find("IoDetachDevice"))(pwLower);
    WvIoDeleteDevice(pwUpper);
}
static void testPowerRequests(void)
{
    PW_REQUEST request = (PW_REQUEST)find("PoRequestPowerIrp");
    PW_DETACH detach = (PW_DETACH)find("IoDetachDevice");
    POWER_STATE d3;
    long before;
    int i;
    d3.DeviceState = PowerDeviceD3;
    pwDriver = WkIoCreateDriver((PCWSTR)u"\\Driver\\Power");
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) pwDriver->MajorFunction[i] = pwDispatch;
    before = blocksOut;
    poison = 1;

    /* The whole path: the top, which forwards, and the requester told. */
    pwStack();
    CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_PENDING && !pwDispatched);
    WkSchedPass();
    CHECK(pwDispatched == 2 && pwForwarded == 1 && pwCompleted == 1 && pwTold == pwLower && pwStatus == STATUS_SUCCESS);

    /* The upper detaches and the device given is deleted after the request
     * was admitted; the top stays. Its driver, its remove lock taken, does
     * not forward, and the requester is given the device still whole. */
    CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_PENDING);
    pwRemoved = TRUE;
    detach(pwLower);
    WvIoDeleteDevice(pwLower);
    WkSchedPass();
    CHECK(pwSeen == pwUpper && pwForwarded == 1 && pwCompleted == 2 && pwTold == pwLower && pwStatus == STATUS_DELETE_PENDING);
    CHECK(!pwWhole(pwLower));
    WvIoDeleteDevice(pwUpper);
    CHECK(!pwWhole(pwUpper) && blocksOut == before);

    /* The top deleted too: the call is on the live object, which goes after. */
    pwStack();
    CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_PENDING);
    pwUpperGoes();
    CHECK(pwWhole(pwUpper));
    WkSchedPass();
    CHECK(pwSeen == pwUpper && !pwForwarded && pwCompleted == 1 && !pwWhole(pwUpper));
    WvIoDeleteDevice(pwLower);
    CHECK(blocksOut == before);

    /* The top goes while the request's memory is being had. */
    pwStack();
    onPool = pwUpperGoes;
    CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_PENDING);
    CHECK(pwWhole(pwUpper));
    WkSchedPass();
    CHECK(pwCompleted == 1 && pwStatus == STATUS_DELETE_PENDING && !pwWhole(pwUpper));
    WvIoDeleteDevice(pwLower);
    CHECK(blocksOut == before);

    /* No memory: both references are given back. */
    pwStack();
    for (i = 1; i <= 2; ++i) {
        long now = blocksOut;
        poolFailAt = i;
        CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(!poolFailAt && blocksOut == now);
    }

    /* Not admitted: the device given, one on the way, and the top. */
    WkObjectReference(pwUpper);
    WkObjectReference(pwLower);
    WkIoExtra(pwUpper)->Deleted = TRUE;
    CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_DELETE_PENDING);
    CHECK(request(pwUpper, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_DELETE_PENDING);
    WkIoExtra(pwUpper)->Deleted = FALSE;
    WkIoExtra(pwLower)->Deleted = TRUE;
    CHECK(request(pwLower, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_DELETE_PENDING);
    CHECK(request(pwUpper, IRP_MN_SET_POWER, d3, pwDone, NULL, NULL) == STATUS_PENDING);
    WkIoExtra(pwLower)->Deleted = FALSE;
    WkSchedPass();
    CHECK(pwDispatched == 2 && pwCompleted == 1 && pwTold == pwUpper);
    WkObjectDereference(pwUpper);
    WkObjectDereference(pwLower);
    pwUpperGoes();
    WvIoDeleteDevice(pwLower);
    CHECK(!pwWhole(pwUpper) && !pwWhole(pwLower) && blocksOut == before);
    poison = 0;
    {
        ULONG busy = 1;
        ((VOID (NTAPI *)(PULONG))find("PoSetDeviceBusy"))(&busy);
        CHECK(!busy);
    }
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

    poolFailAt = 1;
    CHECK(!WkSchedInitialize() && poolFailAt == 0 && blocksOut == 0);
    if (!WkSchedInitialize()) return 1;
    WkSchedPass();
    testPowerRequests();
    baseline = blocksOut;
    testDeferredDelete();
    {
        typedef PVOID (NTAPI *IDENTITY)(VOID);
        IDENTITY process = (IDENTITY)find("PsGetCurrentProcess");
        IDENTITY nativeSpelling = (IDENTITY)find("IoGetCurrentProcess");
        typedef NTSTATUS (NTAPI *REFERENCE_POINTER)(PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE);
        typedef VOID (NTAPI *DEREFERENCE)(PVOID);
        typedef LONG_PTR (FASTCALL *DEREFERENCE_COUNT)(PVOID);
        REFERENCE_POINTER reference = (REFERENCE_POINTER)find("ObReferenceObjectByPointer");
        DEREFERENCE release = (DEREFERENCE)find("ObDereferenceObject");
        DEREFERENCE_COUNT releaseCount = (DEREFERENCE_COUNT)find("ObfDereferenceObject");
        PVOID borrowed = process();
        IDENTITY processId = (IDENTITY)find("PsGetCurrentProcessId");
        ULONG typeCell;
        NTSTATUS processReference;
        CHECK(borrowed && process() == borrowed && nativeSpelling() == borrowed);
        processReference = reference(borrowed, 0, (POBJECT_TYPE)&typeCell, KernelMode);
        CHECK(processReference == STATUS_SUCCESS);
        if (processReference == STATUS_SUCCESS) {
            CHECK(reference(borrowed, 0, NULL, KernelMode) == STATUS_SUCCESS);
            release(borrowed);
            CHECK(releaseCount(borrowed) == 1 && process() == borrowed);
        }
        /* XP x86 SP3: the resident system process and its PID agree. */
        if (borrowed) {
            ULONG id;
            memcpy(&id, (const UCHAR *)borrowed + 0x84, sizeof(id));
            CHECK((ULONG_PTR)processId() == id && id == 4);
        }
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
    {
        long before = blocksOut;
        KIRQL old;
        trace[0] = 0;
        file = NULL;
        CHECK(((GET_POINTER)find("IoGetDeviceObjectPointer"))(&queryName, 0, &file, &got) == STATUS_SUCCESS);
        old = WvKfRaiseIrql(DISPATCH_LEVEL);
        CHECK(((OBF)find("ObfDereferenceObject"))(file) == 0);
        CHECK(!strcmp(trace, "OF"));
        WvKfLowerIrql(old);
        WkSchedPass();
        CHECK(!strcmp(trace, "OFUFXF"));
        CHECK(blocksOut == before);
    }
    failCreate = 1;
    trace[0] = 0;
    file = NULL;
    CHECK(((GET_POINTER)find("IoGetDeviceObjectPointer"))(&queryName, 0, &file, &got) == STATUS_UNSUCCESSFUL && !file);
    CHECK(!strcmp(trace, "OF"));
    failCreate = 0;
    CHECK(((GET_POINTER)find("IoGetDeviceObjectPointer"))(&missing, 0, &file, &got) == STATUS_OBJECT_NAME_NOT_FOUND);

    /* The caller owns the MDLs attached to an IoAllocateIrp request. */
    {
        typedef VOID (NTAPI *FREE_IRP)(PIRP);
        char buffer[4];
        PMDL mdl;
        int frees = mdlFrees;
        long before = blocksOut;
        irp = WvIoAllocateIrp(1, FALSE);
        CHECK(irp != NULL);
        mdl = WvIoAllocateMdl(buffer, sizeof(buffer), FALSE, FALSE, irp);
        CHECK(mdl != NULL);
        ((FREE_IRP)find("IoFreeIrp"))(irp);
        CHECK(mdlFrees == frees && blocksOut == before + 1);
        if (mdlFrees == frees && mdl) {
            CHECK(mdl->StartVa == buffer && mdl->ByteCount == sizeof(buffer) && !mdl->Next);
            WvIoFreeMdl(mdl);
        }
        CHECK(blocksOut == before);
    }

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
        PMDL driverMdl;
        int frees = mdlFrees;
        long before = blocksOut;
        WvKeInitializeEvent(&event, NotificationEvent, FALSE);
        irp = ((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_DIRECT, filter, in, 3, out, 3, FALSE, &event, &iosb);
        CHECK(irp && irp->MdlAddress && irp->MdlAddress->StartVa == out);
        driverMdl = WvIoAllocateMdl(in, sizeof(in), TRUE, FALSE, irp);
        CHECK(driverMdl != NULL);
        WvIofCallDriver(filter, irp);
        CHECK(!memcmp(out, "abc", 3) && iosb.Information == 3);
        CHECK(mdlFrees == frees + 1 && blocksOut == before + 1);
        if (mdlFrees == frees + 1 && driverMdl) {
            CHECK(driverMdl->StartVa == in && driverMdl->ByteCount == sizeof(in) && !driverMdl->Next);
            WvIoFreeMdl(driverMdl);
        }
        CHECK(blocksOut == before);
        poolFailAt = 3; /* IRP and input buffer succeed, output MDL fails. */
        CHECK(((BUILD_IOCTL)find("IoBuildDeviceIoControlRequest"))(CODE_DIRECT, filter,
            in, 3, out, 3, FALSE, &event, &iosb) == NULL);
        CHECK(poolFailAt == 0 && blocksOut == before);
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

    /* The thread that would end a spinning one runs, though it is of lower
     * priority and the spinning one never waits; not while the spinning one
     * is in a critical or guarded region, above PASSIVE_LEVEL, holds a mutex
     * or has a floating-point pair open, nor for a thread of this image, nor
     * on a system that is not Windows 95.
     * With SPIN_CLOCK every look at the clock moves it on, so that the rest
     * is over before the scheduler chooses the next thread. With SPIN_YIELD
     * the other thread is always ready: it does not keep the first one out.
     * With SPIN_TWO a second spinning thread is as high as the first. With
     * SPIN_MADE the spinning thread made the other one itself before it
     * rested, with SPIN_LATE a third one makes it during the rest. */
    {
        int i;
        spinTarget = a;
        for (spinWay = SPIN_OWN; spinWay < SPIN_WAYS; ++spinWay) {
            KPRIORITY (NTAPI *priority)(PKTHREAD, KPRIORITY) =
                (KPRIORITY (NTAPI *)(PKTHREAD, KPRIORITY))find("KeSetPriorityThread");
            NTSTATUS (NTAPI *create)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID) =
                (NTSTATUS (NTAPI *)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID))
                find("PsCreateSystemThread");
            HANDLE handle = NULL;
            PVOID ender;
            HANDLE second = NULL;
            spinStop = FALSE;
            spinRounds = spinLower = 0;
            if (spinWay == SPIN_TWO || spinWay == SPIN_ABOVE)
                CHECK(NT_SUCCESS(create(&second, 0, NULL, NULL, NULL, spinner, (PVOID)(ULONG_PTR)(spinWay == SPIN_ABOVE))));
            CHECK(NT_SUCCESS(spinWay == SPIN_IMAGE ? WkSchedCreateThread(spinner, NULL, NULL) :
                create(&handle, 0, NULL, NULL, NULL, spinner, NULL)));
            CHECK(NT_SUCCESS(WkSchedCreateThread(spinWay == SPIN_YIELD || spinWay == SPIN_TURNS ? spinYielder :
                spinWay == SPIN_MADE || spinWay == SPIN_LATE ? spinMaker : spinEnder, NULL, &ender)));
            priority((PKTHREAD)ender, 1);
            autoTick = spinWay == SPIN_CLOCK || spinWay == SPIN_YIELD || spinWay == SPIN_ABOVE || spinWay == SPIN_MADE;
            if (spinWay == SPIN_NOT95) vmmVersion = 0x040A;
            for (i = 0; i < 10; ++i) { WkSchedPass(); ++clockMs; }
            autoTick = FALSE;
            vmmVersion = 0x0400;
            CHECK(!WkFpuDepth && WkIrql == PASSIVE_LEVEL);
            WkObjectDereference(ender);
            if (second) CHECK(NT_SUCCESS(((NTSTATUS (NTAPI *)(HANDLE))find("ZwClose"))(second)));
            if (spinWay != SPIN_IMAGE) CHECK(NT_SUCCESS(((NTSTATUS (NTAPI *)(HANDLE))find("ZwClose"))(handle)));
            if (spinWay == SPIN_OWN) CHECK(spinStop && spinSeen >= 49 && spinSeen <= 60 && spinRounds < 70);
            else if (spinWay == SPIN_CLOCK) CHECK(spinStop && spinSeen < 60 && spinRounds < 70);
            else if (spinWay == SPIN_TWO) CHECK(spinStop && spinSeen >= 99 && spinRounds < 170);
            /* Made in the slice that ends in the rest: its turn is in that rest,
             * the first (here at 25 requests; the second is at 50). */
            else if (spinWay == SPIN_MADE) CHECK(spinStop && spinSeen < 40 && spinRounds < 70);
            /* Made during a rest: none is owed to it before the next. */
            else if (spinWay == SPIN_LATE) CHECK(spinStop && spinSeen >= 99 && spinSeen <= 120);
            /* Two of unlike priority: the lower one has its turns too. */
            else if (spinWay == SPIN_ABOVE) CHECK(spinStop && spinLower >= 60 && spinRounds < 250);
            else if (spinWay == SPIN_TURNS) CHECK(spinRounds == 400 && spinSeen > 5 && spinSeen < 12 && !spinTwice);
            else if (spinWay == SPIN_YIELD) CHECK(spinRounds == 400 && spinSeen && spinSeen < 100);
            else if (spinWay == SPIN_APC) CHECK(spinStop && spinRounds == 400 && "APC_LEVEL");
            else if (spinWay == SPIN_DISPATCH) CHECK(spinStop && spinRounds == 400 && "DISPATCH_LEVEL");
            else if (spinWay == SPIN_MUTEX) CHECK(spinStop && spinRounds == 400 && "a mutex held");
            else if (spinWay == SPIN_FPU) CHECK(spinStop && spinRounds == 400 && "a pair open");
            else if (spinWay == SPIN_NOT95) CHECK(spinStop && spinRounds == 400 && "not Windows 95");
            else if (spinWay == SPIN_CRITICAL) CHECK(spinStop && spinRounds == 400 && "a critical region");
            else if (spinWay == SPIN_GUARDED) CHECK(spinStop && spinRounds == 400 && "a guarded region");
            else CHECK(spinStop && spinRounds == 400 && "a thread of this image");
        }
    }
    {
        static const int order[3] = { 2, 1, 0 };
        NTSTATUS (NTAPI *create)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID) =
            (NTSTATUS (NTAPI *)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID))
            find("PsCreateSystemThread");
        HANDLE handle = NULL;
        int i;
        trace[0] = 0;
        for (i = 0; i < 3; ++i) {
            PVOID made;
            WvKeInitializeEvent(&turnEvents[order[i]], NotificationEvent, FALSE);
            CHECK(NT_SUCCESS(WkSchedCreateThread(turnTaker, (PVOID)(ULONG_PTR)order[i], &made)));
            ((KPRIORITY (NTAPI *)(PKTHREAD, KPRIORITY))find("KeSetPriorityThread"))((PKTHREAD)made, 1);
            WkObjectDereference(made);
            WkSchedPass();
        }
        CHECK(NT_SUCCESS(create(&handle, 0, NULL, NULL, NULL, turnGiver, NULL)));
        autoTick = TRUE;
        for (i = 0; i < 4; ++i) WkSchedPass();
        autoTick = FALSE;
        CHECK(NT_SUCCESS(((NTSTATUS (NTAPI *)(HANDLE))find("ZwClose"))(handle)));
        CHECK(!strcmp(trace, "21ry3"));
    }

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
        checkAsyncBufferedCompletion(a2);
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
        CHECK(done == 1 && quarantineIrp && quarantineIrp->AllocationFlags == 0xff);
        free(quarantineIrp);
        quarantineIrp = NULL;
        a2->Flags = (a2->Flags & ~DO_BUFFERED_IO) | DO_DIRECT_IO;
        {
            PMDL mdl;
            int frees = mdlFrees;
            long before = blocksOut;
            irp = ((BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest"))(IRP_MJ_READ, a2, buffer, 8, NULL, &iosb);
            CHECK(irp && irp->MdlAddress);
            mdl = irp->MdlAddress;
            IoSetCompletionRoutine(irp, asyncDone, &done, TRUE, TRUE, TRUE);
            WvIofCallDriver(a2, irp);
            CHECK(done == 2 && quarantineIrp && quarantineIrp->AllocationFlags == 0xff);
            free(quarantineIrp);
            quarantineIrp = NULL;
            CHECK(lockedMdl == mdl);
            CHECK(mdlFrees == frees && blocksOut == before + 1);
            if (mdlFrees == frees && mdl) {
                CHECK(mdl->StartVa == buffer && mdl->ByteCount == sizeof(buffer));
                wkMmUnlockPages(mdl);
                WvIoFreeMdl(mdl);
            }
            CHECK(blocksOut == before);
            irp = ((BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest"))(IRP_MJ_READ, a2, buffer, 8, NULL, &iosb);
            CHECK(irp && irp->MdlAddress);
            frees = mdlFrees;
            WvIofCallDriver(a2, irp);
            CHECK(mdlFrees == frees + 1 && blocksOut == before && !lockedMdl);
        }
        a2->Flags &= ~DO_DIRECT_IO;
    }
    CHECK(blocksOut == baseline + 14);

    /* With no completion routine, the I/O manager owns final cleanup. */
    {
        BUILD_ASYNC build = (BUILD_ASYNC)find("IoBuildAsynchronousFsdRequest");
        long before = blocksOut;
        irp = build(IRP_MJ_FLUSH_BUFFERS, a2, NULL, 0, NULL, &iosb);
        CHECK(irp && irp->Tail.Overlay.Thread == WkSchedSelf());
        if (irp) {
            WvIofCallDriver(a2, irp);
            CHECK(blocksOut == before);
            if (blocksOut == before + 1) WvIoFreeIrp(irp);
        }
        CHECK(blocksOut == before);
        CHECK(WkSchedCreateThread(checkAsyncRequestor, a2, NULL) == STATUS_SUCCESS);
        WkSchedPass();
        checkAsyncDirect(a2);
    }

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
        WkIoSetReportedLevel(0x120, WK_WDM_IMPLEMENTED_600);
        CHECK(WkIoReportedLevel() == 0x120 && v(1, 0x20) && !v(6, 0));
        WkIoSetReportedLevel(0x600, WK_WDM_IMPLEMENTED_600);
        CHECK(WkIoReportedLevel() == 0x600 && v(1, 0x20) && v(6, 0) && !v(6, 1));
        /* Record 0123, section 3.5: a driver's own WdmLevel lowers only, to a
         * level of 1.00 to 1.20, and its routine answers that level whatever
         * the host reports. */
        {
            static const ULONG refused[] = { 0, 0x106, 0x200, 0x600, 0x601, 0xFFFFFFFFUL, 0x10 };
            unsigned k;
            WDM_VERSION l;
            CHECK(WkIoImageLevel(0x100, 0x600) == 0x100 && WkIoImageLevel(0x105, 0x600) == 0x105);
            CHECK(WkIoImageLevel(0x110, 0x600) == 0x110 && WkIoImageLevel(0x120, 0x600) == 0x120);
            CHECK(WkIoImageLevel(0x110, 0x120) == 0x110 && !WkIoImageLevel(0x120, 0x120));
            CHECK(!WkIoImageLevel(0x110, 0x110) && !WkIoImageLevel(0x100, 0x100) && !WkIoImageLevel(0x120, 0x110));
            CHECK(WkIoImageLevel(0x100, 0x105) == 0x100 && !WkIoImageLevel(0x105, 0x100) && !WkIoImageLevel(0x110, 0x105));
            for (k = 0; k < sizeof(refused) / sizeof(refused[0]); ++k)
                CHECK(!WkIoImageLevel(refused[k], 0x600) && !WkIoWdmVersionRoutine(refused[k] == 0x600 ? 0x600 : refused[k]));
            l = (WDM_VERSION)WkIoWdmVersionRoutine(0x100);
            CHECK(l && l(1, 0) && !l(1, 0x10) && !l(6, 0) && v(6, 0));
            l = (WDM_VERSION)WkIoWdmVersionRoutine(0x105);
            CHECK(l && l(1, 5) && !l(1, 0x10));
            l = (WDM_VERSION)WkIoWdmVersionRoutine(0x110);
            CHECK(l && l(1, 0x10) && !l(1, 0x20));
            l = (WDM_VERSION)WkIoWdmVersionRoutine(0x120);
            CHECK(l && l(1, 0x20) && !l(1, 0x30) && !l(6, 0));
            CHECK(WkIoWdmVersionRoutine(0x100) != WkIoWdmVersionRoutine(0x120) && (PVOID)v != WkIoWdmVersionRoutine(0x100));
        }
        WkIoSetReportedLevel(0x601, WK_WDM_IMPLEMENTED_600);
        CHECK(WkIoReportedLevel() == 0x600 && !v(6, 1));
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
    {
        REG_SHUTDOWN reg = (REG_SHUTDOWN)find("IoRegisterShutdownNotification");
        PDEVICE_OBJECT doomed = NULL;
        long before = blocksOut;
        CHECK(WvIoCreateDevice(lowerDriver, 2, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &doomed) == STATUS_SUCCESS);
        strcpy((char *)doomed->DeviceExtension, "X");
        WkObjectReference(doomed);
        CHECK(reg(doomed) == STATUS_SUCCESS && reg(a) == STATUS_SUCCESS && reg(doomed) == STATUS_SUCCESS);
        WvIoDeleteDevice(doomed);
        CHECK(lowerDriver->DeviceObject == a2 && !WkIoExtra(doomed)->ShutdownNotify);
        CHECK(WkIoShutdownCount() == 1);
        CHECK(((OBF)find("ObfDereferenceObject"))(doomed) == 0);
        trace[0] = 0;
        WkIoShutdown(NULL, NULL, NULL);
        CHECK(!strcmp(trace, "A") && WkIoShutdownCount() == 0);
        CHECK(blocksOut == before);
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

    /* The verify setter neither completes the IRP nor leaves a reference
     * once the state is cleared or its thread has ended (record 0090,
     * section 3.9). The final pool balance detects a retained device. */
    hardErrorsAndVerify(a, a2);

    builtFileCompletion(a2);

    testHeldMutexInDevice(lowerDriver);

    /* Deletion while requests of the Plug and Play manager are out: the
     * memory stays until the outermost has ended, the driver's list and the
     * second deletion as ever; with none out it goes at once. */
    {
        PDEVICE_OBJECT one, two, three;
        long before = blocksOut, all;
        CHECK(WvIoCreateDevice(lowerDriver, 8, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &one) == STATUS_SUCCESS);
        CHECK(WvIoCreateDevice(lowerDriver, 8, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &two) == STATUS_SUCCESS);
        CHECK(WvIoCreateDevice(lowerDriver, 8, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &three) == STATUS_SUCCESS);
        *(PDEVICE_OBJECT *)one->DeviceExtension = two;
        all = blocksOut;
        WkIoHoldDeletes();
        WvIoDeleteDevice(one);
        CHECK(blocksOut == all && WkIoExtra(one) && *(PDEVICE_OBJECT *)one->DeviceExtension == two);
        CHECK(lowerDriver->DeviceObject == three);
        WkIoHoldDeletes();
        WvIoDeleteDevice(two);
        WvIoDeleteDevice(one);
        WkObjectReference(three);
        WvIoDeleteDevice(three);
        WkIoReleaseDeletes();
        CHECK(blocksOut == all && WkIoExtra(one) && WkIoExtra(two));
        WkIoReleaseDeletes();
        CHECK(blocksOut == before + 1 && WkIoExtra(three));     /* a reference of its own keeps it */
        WkObjectDereference(three);
        CHECK(blocksOut == before && lowerDriver->DeviceObject == a2);
        CHECK(WvIoCreateDevice(lowerDriver, 8, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &one) == STATUS_SUCCESS);
        WvIoDeleteDevice(one);
        CHECK(blocksOut == before);
    }

    /* Deletion with a reference outstanding. */
    CHECK(((DELETE_LINK)find("IoDeleteSymbolicLink"))(&linkName) == STATUS_SUCCESS);
    CHECK(((DELETE_LINK)find("IoDeleteSymbolicLink"))(&linkName) == STATUS_OBJECT_NAME_NOT_FOUND);
    ((DETACH)find("IoDetachDevice"))(a);
    WvIoDeleteDevice(filter);
    WkObjectReference(a);
    WvIoDeleteDevice(a);
    CHECK(WkNameResolve(&devName) == NULL && WkIoExtra(a) && WkIoExtra(a)->Deleted && lowerDriver->DeviceObject == a2);
    WvIoDeleteDevice(a);                   /* The retained reference still owns the device. */
    CHECK(WkIoExtra(a) && lowerDriver->DeviceObject == a2);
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
