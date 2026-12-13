/*
 * kconf.c: the KMDF conformance client of rdc-winwdm's own KMDF (design
 * record 0101, section 7, item 4, and section 12).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A root-enumerated KMDF function driver that touches no hardware. It is
 * built twice from this one source, against the KMDF 1.9 headers and
 * libraries (RDCKC9.SYS) and the KMDF 1.11 ones (RDCKC11.SYS), and runs on
 * Microsoft's framework and on the own one. It calls the DDIs of its table
 * in a fixed order and writes what it observed, one line each, to port 0xE9
 * (QEMU's debug console) in a fixed format:
 *
 *   KC <seq> <tag> <key>=<value> ... i=<irql>
 *
 * A status is eight hex digits, a handle or a pointer is never printed (only
 * whether it is null), no time or address appears, so that two runs on one
 * framework give one log and a difference between two frameworks is a
 * finding. The groups run in a scripted order: DriverEntry, EvtDeviceAdd, the
 * Plug and Play callbacks, then the IOCTLs the guest tool KCONFD.EXE sends.
 * Every group waits for its asynchronous effect before the next starts.
 */

#include <ntddk.h>
#include <wdf.h>
#include <stdarg.h>
#include "kconf.h"

#ifndef KC_MINOR
#define KC_MINOR 9
#endif

/* ---------------------------------------------------------------- log -- */

static volatile LONG g_seq;
static volatile LONG g_skips;
static KSPIN_LOCK g_loglock;

static ULONG KcFmt(char *o, ULONG cap, const char *f, va_list ap)
{
    ULONG n = 0;
    char tmp[12];

    while (*f && n + 1 < cap) {
        if (*f != '%') {
            o[n++] = *f++;
            continue;
        }
        f++;
        {
            int width = 0, zero = 0, i, len;
            ULONG v;
            const char *s;

            if (*f == '0') {
                zero = 1;
                f++;
            }
            while (*f >= '0' && *f <= '9')
                width = width * 10 + (*f++ - '0');
            switch (*f) {
            case 's':
                s = va_arg(ap, const char *);
                if (s == NULL)
                    s = "(null)";
                while (*s && n + 1 < cap)
                    o[n++] = *s++;
                break;
            case 'd':
            case 'u':
            case 'x':
                v = va_arg(ap, ULONG);
                if (*f == 'd' && (LONG)v < 0) {
                    o[n++] = '-';
                    v = (ULONG)(-(LONG)v);
                }
                len = 0;
                do {
                    ULONG dgt = (*f == 'x') ? (v & 15) : (v % 10);
                    tmp[len++] = (char)(dgt < 10 ? '0' + dgt : 'a' + dgt - 10);
                    v = (*f == 'x') ? (v >> 4) : (v / 10);
                } while (v && len < 11);
                for (i = len; i < width && n + 1 < cap; i++)
                    o[n++] = zero ? '0' : ' ';
                while (len && n + 1 < cap)
                    o[n++] = tmp[--len];
                break;
            case 'c':
                o[n++] = (char)va_arg(ap, int);
                break;
            default:
                if (n + 2 < cap)
                    o[n++] = '%';
                if (*f && n + 2 < cap)
                    o[n++] = *f;
                break;
            }
            if (*f)
                f++;
        }
    }
    o[n] = 0;
    return n;
}

static ULONG KcFmtF(char *o, ULONG cap, const char *f, ...)
{
    va_list ap;
    ULONG n;

    va_start(ap, f);
    n = KcFmt(o, cap, f, ap);
    va_end(ap);
    return n;
}

static void KcLogAt(ULONG irql, const char *tag, const char *fmt, ...)
{
    char line[240];
    char body[170];
    ULONG n, i;
    KIRQL old;
    va_list ap;

    va_start(ap, fmt);
    KcFmt(body, sizeof(body), fmt, ap);
    va_end(ap);
    /* the number is taken and the line written under one lock, so that the numbers run in the order of the lines */
    KeAcquireSpinLock(&g_loglock, &old);
    n = KcFmtF(line, sizeof(line), "KC %04u %s%s%s i=%u\n", (ULONG)(++g_seq), tag, body[0] ? " " : "", body, irql);
    for (i = 0; i < n; i++)
        WRITE_PORT_UCHAR((PUCHAR)0xE9, (UCHAR)line[i]);
    KeReleaseSpinLock(&g_loglock, old);
}

#define KcLog(...) KcLogAt((ULONG)KeGetCurrentIrql(), __VA_ARGS__)

static ULONG KcSkipCount(void)
{
    return (ULONG)InterlockedCompareExchange(&g_skips, 0, 0);
}

static void KcSkip(const char *what)
{
    InterlockedIncrement(&g_skips);
    KcLog("Skip", "what=%s", what);
}

static NTSTATUS GroupEnd(const char *name, ULONG start, NTSTATUS st)
{
    ULONG skips = KcSkipCount() - start;

    KcLog("Group.end", "name=%s skips=%u", name, skips);
    return skips && st == STATUS_SUCCESS ? STATUS_UNSUCCESSFUL : st;
}

static void CompleteGroup(WDFREQUEST r, const char *name, ULONG start, NTSTATUS st)
{
    st = GroupEnd(name, start, st);
    KcLog("WdfRequestComplete", "st=%08x", (ULONG)st);
    WdfRequestComplete(r, st);
}

#define ST(t, st)    KcLog(t, "st=%08x", (ULONG)(st))
#define NN(p)        ((p) ? "set" : "null")

/* ------------------------------------------------------------ state -- */

typedef struct _DRV_CTX {
    ULONG Magic;
} DRV_CTX, *PDRV_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DRV_CTX, KcDrvCtx)

typedef struct _DEV_CTX {
    ULONG Magic;
    WDFQUEUE Manual;
    WDFQUEUE Seq;
    WDFQUEUE Stalled;
    WDFQUEUE Spare;
    WDFTIMER Periodic;
    WDFWORKITEM Work;
    WDFDPC Dpc;
    WDFTIMER Timer;
    WDFREQUEST IdleReq;
    ULONG IdleSkips;
    KSPIN_LOCK IdleLock;
    KSPIN_LOCK IoctlLock;
    WDFREQUEST TargetReq;
    WDFREQUEST QReq;
    WDFWORKITEM QWork;
    BOOLEAN QueueWaitFailed;
} DEV_CTX, *PDEV_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEV_CTX, KcDevCtx)

typedef struct _OBJ_CTX {
    ULONG Value;
} OBJ_CTX, *POBJ_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(OBJ_CTX, KcObjCtx)

typedef struct _EXTRA_CTX {
    ULONG A[4];
} EXTRA_CTX, *PEXTRA_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(EXTRA_CTX, KcExtraCtx)

typedef struct _IO_CTX {
    BOOLEAN ReadPublished;
    BOOLEAN PurgePending;
    BOOLEAN IoctlCompleting;
    BOOLEAN IoctlPurgePending;
    BOOLEAN IoctlSuspendPending;
} IO_CTX, *PIO_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(IO_CTX, KcIoCtx)

typedef struct _SEND_CTX {
    PDEV_CTX Device;
    WDFREQUEST Original;
    BOOLEAN LowerCompleted;
    WDFMEMORY Memory;
    ULONG StartSkips;
    volatile LONG Parties;
    NTSTATUS Status;
    ULONG Type;
    ULONG Irql;
} SEND_CTX, *PSEND_CTX;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(SEND_CTX, KcSendCtx)

static void CompleteIoctlGroup(PDEV_CTX dc, WDFREQUEST r, const char *name,
    ULONG start, NTSTATUS st)
{
    PIO_CTX io = KcIoCtx(r);
    KIRQL old;

    KeAcquireSpinLock(&dc->IoctlLock, &old);
    io->IoctlCompleting = TRUE;
    io->IoctlSuspendPending = FALSE;
    KeReleaseSpinLock(&dc->IoctlLock, old);
    CompleteGroup(r, name, start, st);
}

static WDFDRIVER g_driver;
static WDFDEVICE g_device;
static volatile LONG g_deviceClaimed;
static WDFDEVICE g_control;
static WDFSPINLOCK g_spin;
static PVOID volatile g_heldCancelable;
static KSPIN_LOCK g_heldLock;

/* ------------------------------------------------------- callbacks -- */

static VOID EvtObjCleanup(WDFOBJECT o)
{
    POBJ_CTX c = KcObjCtx(o);
    KcLog("CB.ObjectCleanup", "value=%u", c->Value);
}

static VOID EvtObjDestroy(WDFOBJECT o)
{
    UNREFERENCED_PARAMETER(o);
    KcLog("CB.ObjectDestroy", "");
}

static VOID EvtDriverCleanup(WDFOBJECT o)
{
    UNREFERENCED_PARAMETER(o);
    KcLog("CB.DriverCleanup", "");
}

static VOID EvtDriverDestroy(WDFOBJECT o)
{
    UNREFERENCED_PARAMETER(o);
    KcLog("CB.DriverDestroy", "");
}

static VOID EvtDeviceCleanup(WDFOBJECT o)
{
    UNREFERENCED_PARAMETER(o);
    KcLog("CB.DeviceCleanup", "");
    if (g_control != NULL) {
        /* the control device keeps the driver loaded: it goes with the last Plug and Play device */
        WDFDEVICE c = g_control;
        g_control = NULL;
        WdfObjectDelete(c);
        KcLog("WdfObjectDelete", "control device");
    }
}

static VOID EvtDeviceDestroy(WDFOBJECT o)
{
    KcLog("CB.DeviceDestroy", "");
    if (g_device == o) {
        g_device = NULL;
        InterlockedExchange(&g_deviceClaimed, 0);
    }
}

static VOID EvtQueueCleanup(WDFOBJECT o)
{
    UNREFERENCED_PARAMETER(o);
    KcLog("CB.QueueCleanup", "");
}

/* the callbacks of the probed timer, work item and DPC only note the level they ran at and signal; the script logs
 * it after its wait, so that the order of the lines does not depend on who ran first */
static KEVENT g_evTimer, g_evWork, g_evDpc;
static volatile ULONG g_irqlTimer, g_irqlWork, g_irqlDpc;

static VOID EvtTimerFn(WDFTIMER t)
{
    UNREFERENCED_PARAMETER(t);
    g_irqlTimer = (ULONG)KeGetCurrentIrql();
    KeSetEvent(&g_evTimer, 0, FALSE);
}

static VOID EvtPeriodicFn(WDFTIMER t)
{
    UNREFERENCED_PARAMETER(t);
    /* periodic timer of the unload preparation: no line, its number of firings is not deterministic */
}

static VOID EvtWorkFn(WDFWORKITEM w)
{
    UNREFERENCED_PARAMETER(w);
    g_irqlWork = (ULONG)KeGetCurrentIrql();
    KeSetEvent(&g_evWork, 0, FALSE);
}

static VOID EvtDpcFn(WDFDPC d)
{
    UNREFERENCED_PARAMETER(d);
    g_irqlDpc = (ULONG)KeGetCurrentIrql();
    KeSetEvent(&g_evDpc, 0, FALSE);
}

/* the kept work item and DPC of the unload preparation: nothing is logged */
static VOID EvtWorkKept(WDFWORKITEM w)
{
    UNREFERENCED_PARAMETER(w);
}

static VOID EvtDpcKept(WDFDPC d)
{
    UNREFERENCED_PARAMETER(d);
}

static NTSTATUS WaitEv(PKEVENT ev, const char *what, volatile ULONG *irql)
{
    LARGE_INTEGER to;
    NTSTATUS st;

    to.QuadPart = -300000000;
    st = KeWaitForSingleObject(ev, Executive, KernelMode, FALSE, &to);
    KcLog(what, "wait=%08x cb-irql=%u", (ULONG)st, st == STATUS_SUCCESS ? (ULONG)*irql : 0);
    KeClearEvent(ev);
    if (st != STATUS_SUCCESS)
        KcSkip(what);
    return st;
}

/* PnP and power callbacks: each says it ran and what it was given */
static NTSTATUS EvtPrepareHardware(WDFDEVICE d, WDFCMRESLIST raw, WDFCMRESLIST tr)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.PrepareHardware", "raw=%u translated=%u", WdfCmResourceListGetCount(raw), WdfCmResourceListGetCount(tr));
    return STATUS_SUCCESS;
}

static NTSTATUS EvtReleaseHardware(WDFDEVICE d, WDFCMRESLIST tr)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.ReleaseHardware", "translated=%u", WdfCmResourceListGetCount(tr));
    return STATUS_SUCCESS;
}

static NTSTATUS EvtD0Entry(WDFDEVICE d, WDF_POWER_DEVICE_STATE prev)
{
    PDEV_CTX dc = KcDevCtx(d);
    WDFREQUEST r;
    ULONG start;
    KIRQL old;

    KcLog("CB.D0Entry", "prev=%d", (ULONG)prev);
    KeAcquireSpinLock(&dc->IdleLock, &old);
    r = dc->IdleReq;
    start = dc->IdleSkips;
    dc->IdleReq = NULL;
    KeReleaseSpinLock(&dc->IdleLock, old);
    if (r != NULL) {
        /* the lines about the request come before its completion */
        WdfDeviceResumeIdle(d);
        KcLog("WdfDeviceResumeIdle", "returned");
        CompleteIoctlGroup(dc, r, "idle", start, STATUS_SUCCESS);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EvtD0Exit(WDFDEVICE d, WDF_POWER_DEVICE_STATE target)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.D0Exit", "target=%d", (ULONG)target);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtD0EntryPost(WDFDEVICE d, WDF_POWER_DEVICE_STATE prev)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.D0EntryPostInterruptsEnabled", "prev=%d", (ULONG)prev);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtD0ExitPre(WDFDEVICE d, WDF_POWER_DEVICE_STATE target)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.D0ExitPreInterruptsDisabled", "target=%d", (ULONG)target);
    return STATUS_SUCCESS;
}

static NTSTATUS EvtSelfInit(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.SelfManagedIoInit", "");
    return STATUS_SUCCESS;
}

static NTSTATUS EvtSelfSuspend(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.SelfManagedIoSuspend", "");
    return STATUS_SUCCESS;
}

static NTSTATUS EvtSelfRestart(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.SelfManagedIoRestart", "");
    return STATUS_SUCCESS;
}

static VOID EvtSelfFlush(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.SelfManagedIoFlush", "");
}

static VOID EvtSelfCleanup(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.SelfManagedIoCleanup", "");
}

static VOID EvtSurprise(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.SurpriseRemoval", "");
}

static NTSTATUS EvtQueryRemove(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.QueryRemove", "");
    return STATUS_SUCCESS;
}

static NTSTATUS EvtQueryStop(WDFDEVICE d)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.QueryStop", "");
    return STATUS_SUCCESS;
}

static VOID EvtFileCreate(WDFDEVICE d, WDFREQUEST r, WDFFILEOBJECT f)
{
    UNREFERENCED_PARAMETER(d);
    KcLog("CB.FileCreate", "fileobject=%s", NN(f));
    WdfRequestComplete(r, STATUS_SUCCESS);
}

static VOID EvtFileCleanup(WDFFILEOBJECT f)
{
    UNREFERENCED_PARAMETER(f);
    KcLog("CB.FileCleanup", "");
}

static VOID EvtFileClose(WDFFILEOBJECT f)
{
    UNREFERENCED_PARAMETER(f);
    KcLog("CB.FileClose", "");
}

/* The held lock serializes purge, mark and cancellation. */
static BOOLEAN PurgeHeldRead(WDFREQUEST r)
{
    if (WdfRequestUnmarkCancelable(r) == STATUS_CANCELLED)
        return FALSE;
    return InterlockedCompareExchangePointer(&g_heldCancelable, NULL, r) == r;
}

static VOID EvtIoStop(WDFQUEUE q, WDFREQUEST r, ULONG flags)
{
    KIRQL old;
    BOOLEAN complete = FALSE;
    PIO_CTX io;

    KcLog("CB.IoStop", "flags=%x", flags);
    if (q != KcDevCtx(WdfIoQueueGetDevice(q))->Seq) {
        WdfRequestStopAcknowledge(r, FALSE);
        return;
    }

    io = KcIoCtx(r);
    KeAcquireSpinLock(&g_heldLock, &old);
    if (flags & WdfRequestStopActionSuspend) {
        /* The read callback only parks the request. Acknowledge here. */
        if (g_heldCancelable == r || !io->ReadPublished)
            WdfRequestStopAcknowledge(r, FALSE);
    } else if (flags & WdfRequestStopActionPurge) {
        if (g_heldCancelable == r)
            complete = PurgeHeldRead(r);
        else if (!io->ReadPublished)
            io->PurgePending = TRUE;
    }
    KeReleaseSpinLock(&g_heldLock, old);
    if (complete)
        WdfRequestComplete(r, STATUS_CANCELLED);
}

static VOID EvtIoResume(WDFQUEUE q, WDFREQUEST r)
{
    UNREFERENCED_PARAMETER(q);
    UNREFERENCED_PARAMETER(r);
    KcLog("CB.IoResume", "");
}

static VOID EvtCanceledOnQueue(WDFQUEUE q, WDFREQUEST r)
{
    UNREFERENCED_PARAMETER(q);
    KcLog("CB.IoCanceledOnQueue", "");
    WdfRequestComplete(r, STATUS_CANCELLED);
}

static VOID EvtRequestCancel(WDFREQUEST r)
{
    KIRQL old;
    BOOLEAN complete;

    KcLog("CB.RequestCancel", "");
    KeAcquireSpinLock(&g_heldLock, &old);
    complete = InterlockedCompareExchangePointer(&g_heldCancelable, NULL, r) == r;
    KeReleaseSpinLock(&g_heldLock, old);
    if (complete)
        WdfRequestComplete(r, STATUS_CANCELLED);
}

static VOID EvtQueueReady(WDFQUEUE q, WDFCONTEXT ctx)
{
    UNREFERENCED_PARAMETER(q);
    UNREFERENCED_PARAMETER(ctx);
    KcLog("CB.QueueReadyNotify", "");
}

static KEVENT g_evQueue;

static VOID EvtQueueStateDone(WDFQUEUE q, WDFCONTEXT ctx)
{
    UNREFERENCED_PARAMETER(q);
    UNREFERENCED_PARAMETER(ctx);
    KeSetEvent(&g_evQueue, 0, FALSE);
}

static VOID EvtIoRead(WDFQUEUE q, WDFREQUEST r, size_t len)
{
    NTSTATUS st;
    KIRQL old;
    PIO_CTX io = KcIoCtx(r);
    BOOLEAN complete;

    UNREFERENCED_PARAMETER(q);
    KcLog("CB.IoRead", "length=%u", (ULONG)len);
    KeAcquireSpinLock(&g_heldLock, &old);
    InterlockedExchangePointer(&g_heldCancelable, r);
    st = WdfRequestMarkCancelableEx(r, EvtRequestCancel);
    KcLogAt((ULONG)old, "WdfRequestMarkCancelableEx", "st=%08x", (ULONG)st);
    io->ReadPublished = TRUE;
    complete = !NT_SUCCESS(st);
    if (complete) {
        InterlockedCompareExchangePointer(&g_heldCancelable, NULL, r);
        KcSkip("read.held-cancelable");
    } else if (io->PurgePending && PurgeHeldRead(r)) {
        complete = TRUE;
        st = STATUS_CANCELLED;
    }
    KeReleaseSpinLock(&g_heldLock, old);
    if (complete)
        WdfRequestComplete(r, st);
}

static VOID EvtIoWrite(WDFQUEUE q, WDFREQUEST r, size_t len)
{
    UNREFERENCED_PARAMETER(q);
    KcLog("CB.IoWrite", "length=%u", (ULONG)len);
    WdfRequestCompleteWithInformation(r, STATUS_SUCCESS, len);
}

static VOID EvtIoDefault(WDFQUEUE q, WDFREQUEST r)
{
    UNREFERENCED_PARAMETER(q);
    KcLog("CB.IoDefault", "");
    WdfRequestComplete(r, STATUS_SUCCESS);
}

/* -------------------------------------------------------- DDI groups -- */

static void TestDriver(void)
{
    WDF_DRIVER_VERSION_AVAILABLE_PARAMS vp;
    UNICODE_STRING reg;
    PDRIVER_OBJECT dobj;
    WDFSTRING vs = NULL;
    UNICODE_STRING got;
    WDFKEY key = NULL;
    NTSTATUS st;
    ULONG a, b, c, d;

    WDF_DRIVER_VERSION_AVAILABLE_PARAMS_INIT(&vp, 1, 5);
    a = WdfDriverIsVersionAvailable(g_driver, &vp);
    WDF_DRIVER_VERSION_AVAILABLE_PARAMS_INIT(&vp, 1, 9);
    b = WdfDriverIsVersionAvailable(g_driver, &vp);
    WDF_DRIVER_VERSION_AVAILABLE_PARAMS_INIT(&vp, 1, 11);
    c = WdfDriverIsVersionAvailable(g_driver, &vp);
    WDF_DRIVER_VERSION_AVAILABLE_PARAMS_INIT(&vp, 1, 13);
    d = WdfDriverIsVersionAvailable(g_driver, &vp);
    KcLog("WdfDriverIsVersionAvailable", "built=1.%u 1.5=%u 1.9=%u 1.11=%u 1.13=%u", KC_MINOR, a, b, c, d);

    st = WdfStringCreate(NULL, WDF_NO_OBJECT_ATTRIBUTES, &vs);
    KcLog("WdfStringCreate", "empty st=%08x", (ULONG)st);
    if (NT_SUCCESS(st)) {
        st = WdfDriverRetrieveVersionString(g_driver, vs);
        WdfStringGetUnicodeString(vs, &got);
        KcLog("WdfDriverRetrieveVersionString", "st=%08x length=%u", (ULONG)st, (ULONG)got.Length);
        WdfObjectDelete(vs);
    } else {
        KcSkip("driver.version-string");
    }

    reg.Length = 0;
    reg.Buffer = NULL;
    {
        PWSTR p = WdfDriverGetRegistryPath(g_driver);
        KcLog("WdfDriverGetRegistryPath", "path=%s", NN(p));
    }
    dobj = WdfDriverWdmGetDriverObject(g_driver);
    KcLog("WdfDriverWdmGetDriverObject", "object=%s", NN(dobj));
    KcLog("WdfWdmDriverGetWdfDriverHandle", "same=%u", (ULONG)(WdfWdmDriverGetWdfDriverHandle(dobj) == g_driver));
    (void)reg;

    st = WdfDriverOpenParametersRegistryKey(g_driver, KEY_ALL_ACCESS, WDF_NO_OBJECT_ATTRIBUTES, &key);
    KcLog("WdfDriverOpenParametersRegistryKey", "st=%08x", (ULONG)st);
    if (NT_SUCCESS(st))
        WdfRegistryClose(key);
    else
        KcSkip("driver.parameters-key");
}

static void TestObjects(void)
{
    WDF_OBJECT_ATTRIBUTES a, b;
    WDFOBJECT o = NULL;
    POBJ_CTX c;
    PVOID extra = NULL;
    NTSTATUS st;
    WDFCOLLECTION col = NULL;
    WDFOBJECT o2 = NULL, o3 = NULL;
    ULONG i;

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, OBJ_CTX);
    a.ParentObject = g_driver;
    a.EvtCleanupCallback = EvtObjCleanup;
    a.EvtDestroyCallback = EvtObjDestroy;
    st = WdfObjectCreate(&a, &o);
    ST("WdfObjectCreate", st);
    if (!NT_SUCCESS(st)) {
        KcSkip("objects.context-and-collection");
        return;
    }
    c = KcObjCtx(o);
    c->Value = 7;
    KcLog("WdfObjectGetTypedContext", "context=%s value=%u", NN(c), c->Value);
    KcLog("WdfObjectContextGetObject", "same=%u", (ULONG)(WdfObjectContextGetObject(c) == o));
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&b, EXTRA_CTX);
    st = WdfObjectAllocateContext(o, &b, &extra);
    KcLog("WdfObjectAllocateContext", "st=%08x context=%s typed-same=%u", (ULONG)st, NN(extra), (ULONG)(extra == (PVOID)KcExtraCtx(o)));
    if (NT_SUCCESS(st)) {
        PVOID e2 = NULL;
        st = WdfObjectAllocateContext(o, &b, &e2);
        KcLog("WdfObjectAllocateContext", "same-type-again st=%08x", (ULONG)st);
    } else {
        KcSkip("objects.duplicate-context");
    }
    {
        UNICODE_STRING us;
        GUID g = { 0x6b0c6f00, 0x1111, 0x4222, { 1, 2, 3, 4, 5, 6, 7, 8 } };
        PVOID iface = NULL;
        RtlInitUnicodeString(&us, L"x");
        (void)us;
        st = WdfObjectQuery(o, &g, 4, &iface);
        ST("WdfObjectQuery.unknown-guid", st);
    }
    WdfObjectReference(o);
    WdfObjectDereference(o);
    KcLog("WdfObjectReference", "balanced");

    /* the collection: every DDI, counts after each */
    st = WdfCollectionCreate(WDF_NO_OBJECT_ATTRIBUTES, &col);
    ST("WdfCollectionCreate", st);
    if (!NT_SUCCESS(st)) {
        KcSkip("objects.collection");
        goto delete_objects;
    }
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, OBJ_CTX);
    a.ParentObject = g_driver;
    st = WdfObjectCreate(&a, &o2);
    if (!NT_SUCCESS(st)) {
        KcLog("WdfObjectCreate", "object=1 st=%08x", (ULONG)st);
        KcSkip("objects.collection");
        o2 = NULL;
        goto delete_collection;
    }
    st = WdfObjectCreate(&a, &o3);
    if (!NT_SUCCESS(st)) {
        KcLog("WdfObjectCreate", "object=2 st=%08x", (ULONG)st);
        KcSkip("objects.collection");
        o3 = NULL;
        goto delete_collection;
    }
    KcObjCtx(o2)->Value = 2;
    KcObjCtx(o3)->Value = 3;
    st = WdfCollectionAdd(col, o);
    ST("WdfCollectionAdd", st);
    if (!NT_SUCCESS(st)) {
        KcSkip("objects.collection");
        goto delete_collection;
    }
    st = WdfCollectionAdd(col, o2);
    if (!NT_SUCCESS(st)) {
        KcLog("WdfCollectionAdd", "object=1 st=%08x", (ULONG)st);
        KcSkip("objects.collection");
        goto delete_collection;
    }
    st = WdfCollectionAdd(col, o3);
    if (!NT_SUCCESS(st)) {
        KcLog("WdfCollectionAdd", "object=2 st=%08x", (ULONG)st);
        KcSkip("objects.collection");
        goto delete_collection;
    }
    KcLog("WdfCollectionGetCount", "count=%u", WdfCollectionGetCount(col));
    KcLog("WdfCollectionGetItem", "item1=%u", KcObjCtx(WdfCollectionGetItem(col, 1))->Value);
    KcLog("WdfCollectionGetFirstItem", "value=%u", KcObjCtx(WdfCollectionGetFirstItem(col))->Value);
    KcLog("WdfCollectionGetLastItem", "value=%u", KcObjCtx(WdfCollectionGetLastItem(col))->Value);
    WdfCollectionRemove(col, o2);
    KcLog("WdfCollectionRemove", "count=%u", WdfCollectionGetCount(col));
    WdfCollectionRemoveItem(col, 0);
    KcLog("WdfCollectionRemoveItem", "count=%u first=%u", WdfCollectionGetCount(col), KcObjCtx(WdfCollectionGetFirstItem(col))->Value);
    KcLog("WdfCollectionGetItem", "out-of-range=%s", NN(WdfCollectionGetItem(col, 5)));

delete_collection:
    WdfObjectDelete(col);
    KcLog("WdfObjectDelete", "collection");
delete_objects:
    /* deleting an object runs its cleanup then its destroy callback, in that order */
    for (i = 0; i < 3; i++) {
        WDFOBJECT x = (i == 0) ? o : (i == 1) ? o2 : o3;
        if (x != NULL) {
            WdfObjectDelete(x);
            KcLog("WdfObjectDelete", "object=%u", i);
        }
    }
}

static void TestMemoryStringLocks(void)
{
    WDFMEMORY m = NULL, pm = NULL, lm = NULL;
    WDFLOOKASIDE la = NULL;
    PVOID buf = NULL;
    size_t sz = 0;
    NTSTATUS st;
    UCHAR small[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, back[8];
    WDFSTRING s = NULL;
    UNICODE_STRING us, got;
    WDFSPINLOCK sp = NULL;
    WDFWAITLOCK wl = NULL;
    LONGLONG zero;

    st = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPool, 'cKcK', 32, &m, &buf);
    KcLog("WdfMemoryCreate", "st=%08x buffer=%s", (ULONG)st, NN(buf));
    if (NT_SUCCESS(st)) {
        PVOID b2 = WdfMemoryGetBuffer(m, &sz);
        KcLog("WdfMemoryGetBuffer", "size=%u same=%u", (ULONG)sz, (ULONG)(b2 == buf));
        st = WdfMemoryCopyFromBuffer(m, 0, small, 8);
        ST("WdfMemoryCopyFromBuffer", st);
        st = WdfMemoryCopyFromBuffer(m, 28, small, 8);
        KcLog("WdfMemoryCopyFromBuffer", "past-end st=%08x", (ULONG)st);
        RtlZeroMemory(back, 8);
        st = WdfMemoryCopyToBuffer(m, 0, back, 8);
        KcLog("WdfMemoryCopyToBuffer", "st=%08x bytes=%02x%02x%02x%02x", (ULONG)st, back[0], back[1], back[2], back[7]);
        st = WdfMemoryCopyToBuffer(m, 30, back, 8);
        KcLog("WdfMemoryCopyToBuffer", "past-end st=%08x", (ULONG)st);
        WdfObjectDelete(m);
    } else {
        KcSkip("memory.allocated");
    }
    st = WdfMemoryCreatePreallocated(WDF_NO_OBJECT_ATTRIBUTES, small, 8, &pm);
    KcLog("WdfMemoryCreatePreallocated", "st=%08x size=%u", (ULONG)st, (ULONG)(NT_SUCCESS(st) ? (WdfMemoryGetBuffer(pm, &sz), sz) : 0));
    if (NT_SUCCESS(st)) {
        WdfMemoryAssignBuffer(pm, back, 4);
        KcLog("WdfMemoryAssignBuffer", "size=%u same=%u", (ULONG)(WdfMemoryGetBuffer(pm, &sz), sz), (ULONG)(WdfMemoryGetBuffer(pm, NULL) == (PVOID)back));
        WdfObjectDelete(pm);
    } else {
        KcSkip("memory.preallocated");
    }
    m = NULL;
    st = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, PagedPool, 'cKcK', 0, &m, &buf);
    KcLog("WdfMemoryCreate", "zero-length st=%08x", (ULONG)st);
    if (NT_SUCCESS(st) && m)
        WdfObjectDelete(m);
    st = WdfLookasideListCreate(WDF_NO_OBJECT_ATTRIBUTES, 48, NonPagedPool, WDF_NO_OBJECT_ATTRIBUTES, 'cKcK', &la);
    ST("WdfLookasideListCreate", st);
    if (NT_SUCCESS(st)) {
        st = WdfMemoryCreateFromLookaside(la, &lm);
        KcLog("WdfMemoryCreateFromLookaside", "st=%08x size=%u", (ULONG)st, (ULONG)(NT_SUCCESS(st) ? (WdfMemoryGetBuffer(lm, &sz), sz) : 0));
        if (NT_SUCCESS(st))
            WdfObjectDelete(lm);
        else
            KcSkip("memory.lookaside-buffer");
        WdfObjectDelete(la);
    } else {
        KcSkip("memory.lookaside");
    }

    RtlInitUnicodeString(&us, L"KCONF");
    st = WdfStringCreate(&us, WDF_NO_OBJECT_ATTRIBUTES, &s);
    ST("WdfStringCreate", st);
    if (NT_SUCCESS(st)) {
        WdfStringGetUnicodeString(s, &got);
        KcLog("WdfStringGetUnicodeString", "length=%u equal=%u", (ULONG)got.Length, (ULONG)RtlEqualUnicodeString(&us, &got, FALSE));
        WdfObjectDelete(s);
    } else {
        KcSkip("string.unicode");
    }

    st = WdfSpinLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &sp);
    ST("WdfSpinLockCreate", st);
    if (NT_SUCCESS(st)) {
        WdfSpinLockAcquire(sp);
        KcLog("WdfSpinLockAcquire", "held");
        WdfSpinLockRelease(sp);
        KcLog("WdfSpinLockRelease", "released");
        WdfObjectDelete(sp);
    } else {
        KcSkip("lock.spin");
    }
    st = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &wl);
    ST("WdfWaitLockCreate", st);
    if (NT_SUCCESS(st)) {
        st = WdfWaitLockAcquire(wl, NULL);
        ST("WdfWaitLockAcquire", st);
        if (st == STATUS_SUCCESS) {
            /* KMDF verifier can report the recursive acquire. These readings run
             * without KMDF verifier; skip this probe when running with it. */
            zero = 0;
            st = WdfWaitLockAcquire(wl, &zero);
            KcLog("WdfWaitLockAcquire", "held-no-wait st=%08x", (ULONG)st);
            WdfWaitLockRelease(wl);
            KcLog("WdfWaitLockRelease", "released");
        } else {
            KcSkip("lock.held-no-wait");
        }
        WdfObjectDelete(wl);
    } else {
        KcSkip("lock.wait");
    }
}

static void TestRegistry(void)
{
    WDFKEY key = NULL, sub = NULL;
    UNICODE_STRING vn, got, text, ms1, ms2;
    UNICODE_STRING subname;
    WDFSTRING s = NULL, s2 = NULL;
    WDFMEMORY mem = NULL;
    WDFCOLLECTION col = NULL, col2 = NULL;
    WDFMEMORY m = NULL;
    NTSTATUS st;
    ULONG v = 0, vtype = 0, need = 0;
    UCHAR raw[8] = { 9, 8, 7, 6, 5, 4, 3, 2 }, rb[8];
    WCHAR wbuf[32];
    PVOID mb;
    size_t sz;

    st = WdfDriverOpenParametersRegistryKey(g_driver, KEY_ALL_ACCESS, WDF_NO_OBJECT_ATTRIBUTES, &key);
    ST("Registry.open-parameters", st);
    if (!NT_SUCCESS(st)) {
        KcSkip("registry.parameters");
        return;
    }
    KcLog("WdfRegistryWdmGetHandle", "handle=%s", NN(WdfRegistryWdmGetHandle(key)));

    RtlInitUnicodeString(&vn, L"KcUlong");
    st = WdfRegistryAssignULong(key, &vn, 0x1234);
    ST("WdfRegistryAssignULong", st);
    if (!NT_SUCCESS(st))
        KcSkip("registry.assign-ulong");
    st = WdfRegistryQueryULong(key, &vn, &v);
    KcLog("WdfRegistryQueryULong", "st=%08x value=%x", (ULONG)st, v);
    st = WdfRegistryQueryValue(key, &vn, sizeof(rb), rb, &need, &vtype);
    KcLog("WdfRegistryQueryValue", "st=%08x need=%u type=%u", (ULONG)st, need, vtype);
    st = WdfRegistryQueryValue(key, &vn, 2, rb, &need, &vtype);
    KcLog("WdfRegistryQueryValue", "small-buffer st=%08x need=%u", (ULONG)st, need);

    RtlInitUnicodeString(&vn, L"KcRaw");
    st = WdfRegistryAssignValue(key, &vn, REG_BINARY, sizeof(raw), raw);
    ST("WdfRegistryAssignValue", st);
    RtlZeroMemory(rb, sizeof(rb));
    st = WdfRegistryQueryValue(key, &vn, sizeof(rb), rb, &need, &vtype);
    KcLog("WdfRegistryQueryValue", "binary st=%08x need=%u type=%u b0=%u b7=%u", (ULONG)st, need, vtype, rb[0], rb[7]);

    RtlInitUnicodeString(&vn, L"KcText");
    RtlInitUnicodeString(&text, L"Retro");
    st = WdfRegistryAssignUnicodeString(key, &vn, &text);
    ST("WdfRegistryAssignUnicodeString", st);
    got.Buffer = wbuf;
    got.Length = 0;
    got.MaximumLength = sizeof(wbuf);
    need = 0;
    {
        USHORT needus = 0;

        st = WdfRegistryQueryUnicodeString(key, &vn, &needus, &got);
        KcLog("WdfRegistryQueryUnicodeString", "st=%08x length=%u needbytes=%u", (ULONG)st, (ULONG)got.Length, (ULONG)needus);
    }

    st = WdfStringCreate(&text, WDF_NO_OBJECT_ATTRIBUTES, &s);
    if (NT_SUCCESS(st)) {
        RtlInitUnicodeString(&vn, L"KcString");
        st = WdfRegistryAssignString(key, &vn, s);
        ST("WdfRegistryAssignString", st);
        st = WdfStringCreate(NULL, WDF_NO_OBJECT_ATTRIBUTES, &s2);
        if (NT_SUCCESS(st)) {
            st = WdfRegistryQueryString(key, &vn, s2);
            WdfStringGetUnicodeString(s2, &got);
            KcLog("WdfRegistryQueryString", "st=%08x length=%u", (ULONG)st, (ULONG)got.Length);
            WdfObjectDelete(s2);
        } else {
            KcSkip("registry.query-string");
        }
        WdfObjectDelete(s);
    } else {
        KcSkip("registry.assign-string");
    }

    st = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, PagedPool, 'cKcK', sizeof(raw), &m, &mb);
    if (NT_SUCCESS(st)) {
        RtlCopyMemory(mb, raw, sizeof(raw));
        RtlInitUnicodeString(&vn, L"KcMemory");
        st = WdfRegistryAssignMemory(key, &vn, REG_BINARY, m, NULL);
        ST("WdfRegistryAssignMemory", st);
        st = WdfRegistryQueryMemory(key, &vn, PagedPool, WDF_NO_OBJECT_ATTRIBUTES, &mem, &vtype);
        KcLog("WdfRegistryQueryMemory", "st=%08x type=%u size=%u", (ULONG)st, vtype, (ULONG)(NT_SUCCESS(st) ? (WdfMemoryGetBuffer(mem, &sz), sz) : 0));
        if (NT_SUCCESS(st))
            WdfObjectDelete(mem);
        else
            KcSkip("registry.memory-buffer");
        WdfObjectDelete(m);
    } else {
        KcSkip("registry.memory");
    }

    st = WdfCollectionCreate(WDF_NO_OBJECT_ATTRIBUTES, &col);
    if (NT_SUCCESS(st)) {
        WDFSTRING a = NULL, b = NULL;
        RtlInitUnicodeString(&ms1, L"one");
        RtlInitUnicodeString(&ms2, L"two");
        st = WdfStringCreate(&ms1, WDF_NO_OBJECT_ATTRIBUTES, &a);
        if (!NT_SUCCESS(st)) {
            KcLog("WdfStringCreate", "multi-one st=%08x", (ULONG)st);
            KcSkip("registry.multi-string");
            goto delete_multi_collection;
        }
        st = WdfStringCreate(&ms2, WDF_NO_OBJECT_ATTRIBUTES, &b);
        if (!NT_SUCCESS(st)) {
            KcLog("WdfStringCreate", "multi-two st=%08x", (ULONG)st);
            KcSkip("registry.multi-string");
            b = NULL;
            goto delete_multi_strings;
        }
        st = WdfCollectionAdd(col, a);
        if (!NT_SUCCESS(st)) {
            KcLog("WdfCollectionAdd", "multi-one st=%08x", (ULONG)st);
            KcSkip("registry.multi-string");
            goto delete_multi_strings;
        }
        st = WdfCollectionAdd(col, b);
        if (!NT_SUCCESS(st)) {
            KcLog("WdfCollectionAdd", "multi-two st=%08x", (ULONG)st);
            KcSkip("registry.multi-string");
            goto delete_multi_strings;
        }
        RtlInitUnicodeString(&vn, L"KcMulti");
        st = WdfRegistryAssignMultiString(key, &vn, col);
        ST("WdfRegistryAssignMultiString", st);
        st = WdfCollectionCreate(WDF_NO_OBJECT_ATTRIBUTES, &col2);
        if (NT_SUCCESS(st)) {
            st = WdfRegistryQueryMultiString(key, &vn, WDF_NO_OBJECT_ATTRIBUTES, col2);
            KcLog("WdfRegistryQueryMultiString", "st=%08x count=%u", (ULONG)st, WdfCollectionGetCount(col2));
            while (WdfCollectionGetCount(col2)) {
                WDFOBJECT item = WdfCollectionGetFirstItem(col2);
                WdfCollectionRemoveItem(col2, 0);
                WdfObjectDelete(item);
            }
            WdfObjectDelete(col2);
        } else {
            KcSkip("registry.query-multi-string");
        }
delete_multi_strings:
        WdfObjectDelete(a);
        if (b != NULL)
            WdfObjectDelete(b);
delete_multi_collection:
        WdfObjectDelete(col);
    } else {
        KcSkip("registry.multi-string");
    }

    RtlInitUnicodeString(&subname, L"KcSub");
    st = WdfRegistryCreateKey(key, &subname, KEY_ALL_ACCESS, REG_OPTION_NON_VOLATILE, NULL, WDF_NO_OBJECT_ATTRIBUTES, &sub);
    ST("WdfRegistryCreateKey", st);
    if (NT_SUCCESS(st))
        WdfRegistryClose(sub);
    else
        KcSkip("registry.created-key");
    st = WdfRegistryOpenKey(key, &subname, KEY_ALL_ACCESS, WDF_NO_OBJECT_ATTRIBUTES, &sub);
    ST("WdfRegistryOpenKey", st);
    if (NT_SUCCESS(st)) {
        st = WdfRegistryRemoveKey(sub);
        ST("WdfRegistryRemoveKey", st);
    } else {
        KcSkip("registry.remove-key");
    }
    RtlInitUnicodeString(&vn, L"KcUlong");
    st = WdfRegistryRemoveValue(key, &vn);
    ST("WdfRegistryRemoveValue", st);
    st = WdfRegistryQueryULong(key, &vn, &v);
    KcLog("WdfRegistryQueryULong", "after-remove st=%08x", (ULONG)st);
    st = WdfRegistryRemoveValue(key, &vn);
    KcLog("WdfRegistryRemoveValue", "again st=%08x", (ULONG)st);
    RtlInitUnicodeString(&vn, L"KcRaw");
    WdfRegistryRemoveValue(key, &vn);
    RtlInitUnicodeString(&vn, L"KcText");
    WdfRegistryRemoveValue(key, &vn);
    RtlInitUnicodeString(&vn, L"KcString");
    WdfRegistryRemoveValue(key, &vn);
    RtlInitUnicodeString(&vn, L"KcMemory");
    WdfRegistryRemoveValue(key, &vn);
    RtlInitUnicodeString(&vn, L"KcMulti");
    WdfRegistryRemoveValue(key, &vn);
    WdfRegistryClose(key);
    KcLog("WdfRegistryClose", "closed");
}

static void TestAsyncObjects(WDFOBJECT parent)
{
    WDF_TIMER_CONFIG tc;
    WDF_WORKITEM_CONFIG wc;
    WDF_DPC_CONFIG dc;
    WDF_OBJECT_ATTRIBUTES a;
    WDFTIMER t = NULL;
    WDFWORKITEM w = NULL;
    WDFDPC d = NULL;
    NTSTATUS st;
    BOOLEAN b;
    KIRQL old;

    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = parent;
    WDF_TIMER_CONFIG_INIT(&tc, EvtTimerFn);
    tc.AutomaticSerialization = FALSE;
    st = WdfTimerCreate(&tc, &a, &t);
    ST("WdfTimerCreate", st);
    if (NT_SUCCESS(st)) {
        KcLog("WdfTimerGetParentObject", "same=%u", (ULONG)(WdfTimerGetParentObject(t) == parent));
        KeClearEvent(&g_evTimer);
        b = WdfTimerStart(t, WDF_REL_TIMEOUT_IN_MS(20));
        KcLog("WdfTimerStart", "already-queued=%u", (ULONG)b);
        WaitEv(&g_evTimer, "Timer.fired", &g_irqlTimer);
        b = WdfTimerStart(t, WDF_REL_TIMEOUT_IN_SEC(30));
        b = WdfTimerStart(t, WDF_REL_TIMEOUT_IN_SEC(30));
        KcLog("WdfTimerStart", "restart already-queued=%u", (ULONG)b);
        b = WdfTimerStop(t, FALSE);
        KcLog("WdfTimerStop", "was-queued=%u", (ULONG)b);
        b = WdfTimerStop(t, TRUE);
        KcLog("WdfTimerStop", "again was-queued=%u", (ULONG)b);
        WdfObjectDelete(t);
    } else {
        KcSkip("timer.operations");
    }

    WDF_WORKITEM_CONFIG_INIT(&wc, EvtWorkFn);
    wc.AutomaticSerialization = FALSE;
    st = WdfWorkItemCreate(&wc, &a, &w);
    ST("WdfWorkItemCreate", st);
    if (NT_SUCCESS(st)) {
        KcLog("WdfWorkItemGetParentObject", "same=%u", (ULONG)(WdfWorkItemGetParentObject(w) == parent));
        KeClearEvent(&g_evWork);
        WdfWorkItemEnqueue(w);
        WaitEv(&g_evWork, "WorkItem.ran", &g_irqlWork);
        WdfWorkItemFlush(w);
        KcLog("WdfWorkItemFlush", "returned");
        WdfObjectDelete(w);
    } else {
        KcSkip("work.operations");
    }

    WDF_DPC_CONFIG_INIT(&dc, EvtDpcFn);
    dc.AutomaticSerialization = FALSE;
    st = WdfDpcCreate(&dc, &a, &d);
    ST("WdfDpcCreate", st);
    if (NT_SUCCESS(st)) {
        KcLog("WdfDpcGetParentObject", "same=%u", (ULONG)(WdfDpcGetParentObject(d) == parent));
        KcLog("WdfDpcWdmGetDpc", "dpc=%s", NN(WdfDpcWdmGetDpc(d)));
        KeClearEvent(&g_evDpc);
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        b = WdfDpcEnqueue(d);
        KcLog("WdfDpcEnqueue", "queued=%u", (ULONG)b);
        KeLowerIrql(old);
        WaitEv(&g_evDpc, "Dpc.ran", &g_irqlDpc);
        b = WdfDpcCancel(d, TRUE);
        KcLog("WdfDpcCancel", "was-queued=%u", (ULONG)b);
        WdfObjectDelete(d);
    } else {
        KcSkip("dpc.operations");
    }
}

/* the queues of the device, built in EvtDeviceAdd */
static NTSTATUS MakeQueues(WDFDEVICE dev, PDEV_CTX dc)
{
    WDF_IO_QUEUE_CONFIG qc;
    WDF_OBJECT_ATTRIBUTES qa;
    NTSTATUS st;
    WDFQUEUE q = NULL;
    WDF_IO_QUEUE_STATE state;

    /* default parallel queue: IOCTLs and the rest */
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchParallel);
    qc.EvtIoDeviceControl = NULL;
    qc.EvtIoDefault = EvtIoDefault;
    qc.EvtIoStop = EvtIoStop;
    qc.EvtIoResume = EvtIoResume;
    qc.EvtIoCanceledOnQueue = EvtCanceledOnQueue;
    WDF_OBJECT_ATTRIBUTES_INIT(&qa);
    qa.ExecutionLevel = WdfExecutionLevelPassive;
    qa.EvtCleanupCallback = EvtQueueCleanup;
    st = WdfIoQueueCreate(dev, &qc, &qa, &q);
    KcLog("WdfIoQueueCreate", "default-parallel st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        return st;
    state = WdfIoQueueGetState(q, NULL, NULL);
    KcLog("WdfIoQueueGetState", "default state=%x", (ULONG)state);
    KcLog("WdfDeviceGetDefaultQueue", "same=%u", (ULONG)(WdfDeviceGetDefaultQueue(dev) == q));
    KcLog("WdfIoQueueGetDevice", "same=%u", (ULONG)(WdfIoQueueGetDevice(q) == dev));

    /* sequential queue for reads: the first request is held, cancelable */
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchSequential);
    qc.EvtIoRead = EvtIoRead;
    qc.EvtIoStop = EvtIoStop;
    qc.EvtIoResume = EvtIoResume;
    qc.EvtIoCanceledOnQueue = EvtCanceledOnQueue;
    WDF_OBJECT_ATTRIBUTES_INIT(&qa);
    qa.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfIoQueueCreate(dev, &qc, &qa, &dc->Seq);
    KcLog("WdfIoQueueCreate", "sequential st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        return st;
    st = WdfDeviceConfigureRequestDispatching(dev, dc->Seq, WdfRequestTypeRead);
    ST("WdfDeviceConfigureRequestDispatching.read", st);
    if (!NT_SUCCESS(st))
        return st;

    /* parallel queue that is stopped: writes wait in it */
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchParallel);
    qc.EvtIoWrite = EvtIoWrite;
    qc.EvtIoCanceledOnQueue = EvtCanceledOnQueue;
    WDF_OBJECT_ATTRIBUTES_INIT(&qa);
    qa.ExecutionLevel = WdfExecutionLevelPassive;
    st = WdfIoQueueCreate(dev, &qc, &qa, &dc->Stalled);
    KcLog("WdfIoQueueCreate", "parallel-stalled st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        return st;
    st = WdfDeviceConfigureRequestDispatching(dev, dc->Stalled, WdfRequestTypeWrite);
    ST("WdfDeviceConfigureRequestDispatching.write", st);
    if (!NT_SUCCESS(st))
        return st;
    WdfIoQueueStop(dc->Stalled, NULL, NULL);
    state = WdfIoQueueGetState(dc->Stalled, NULL, NULL);
    KcLog("WdfIoQueueStop", "stalled state=%x", (ULONG)state);

    /* manual queue: IOCTL requests are parked here */
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchManual);
    /* The callback covers requests the driver forwards or requeues. */
    qc.EvtIoCanceledOnQueue = EvtCanceledOnQueue;
    WDF_OBJECT_ATTRIBUTES_INIT(&qa);
    st = WdfIoQueueCreate(dev, &qc, &qa, &dc->Manual);
    KcLog("WdfIoQueueCreate", "manual st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        return st;
    state = WdfIoQueueGetState(dc->Manual, NULL, NULL);
    KcLog("WdfIoQueueGetState", "manual state=%x", (ULONG)state);

    /* a spare queue the queue group works on */
    WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchManual);
    WDF_OBJECT_ATTRIBUTES_INIT(&qa);
    st = WdfIoQueueCreate(dev, &qc, &qa, &dc->Spare);
    KcLog("WdfIoQueueCreate", "spare st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        return st;
    return STATUS_SUCCESS;
}

/* ---------------------------------------------- the loader's class bind -- */

#ifdef KC_CLASSBIND
/* The variant RDCKB9.SYS / RDCKB11.SYS: a class bind entry naming a class that is not registered, in the section the
 * kit's stub walks before DriverEntry runs (".kmdfclassbind"; the entry's layout is the 44 bytes of WDF_CLASS_BIND_INFO,
 * the same in 1.9 and 1.11, with no client callbacks, so the stub calls the loader's WdfVersionBindClass itself). The
 * loader refuses, the stub passes its status back, and this image's own entry point, which wraps the stub's
 * FxDriverEntry, logs that exact status before returning it. The device then stays with a start failure; nothing
 * else of the client runs. */
typedef struct _KC_CLASS_BIND_INFO {
    ULONG Size;
    PWSTR ClassName;
    ULONG Major, Minor, Build;
    PVOID *FunctionTable;
    ULONG FunctionTableCount;
    PVOID ClassBindInfo;
    PVOID ClientBindClass;
    PVOID ClientUnbindClass;
    PVOID ClassModule;
} KC_CLASS_BIND_INFO;

#pragma section(".kmdfclassbind$b", read, write)
__declspec(allocate(".kmdfclassbind$b")) static KC_CLASS_BIND_INFO g_classBind = {
    sizeof(KC_CLASS_BIND_INFO), L"RdcNoSuchClass", 1, 0, 0, NULL, 0, NULL, NULL, NULL, NULL
};

NTSTATUS NTAPI FxDriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg);

NTSTATUS NTAPI KcEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg)
{
    NTSTATUS st;

    KeInitializeSpinLock(&g_loglock);
    KcLog("KcEntry", "built=1.%u class=RdcNoSuchClass", KC_MINOR);
    st = FxDriverEntry(drv, reg);
    KcLog("FxDriverEntry", "unregistered-class st=%08x", (ULONG)st);
    return st;
}
#endif

/* ------------------------------------------------------------ IOCTLs -- */

static VOID EvtIoDeviceControlFn(WDFQUEUE q, WDFREQUEST r, size_t outlen, size_t inlen, ULONG code);

static NTSTATUS WaitQueue(const char *what, WDFQUEUE q)
{
    LARGE_INTEGER to;
    NTSTATUS st;

    to.QuadPart = -300000000;
    st = KeWaitForSingleObject(&g_evQueue, Executive, KernelMode, FALSE, &to);
    KcLog(what, "wait=%08x state=%x", (ULONG)st, (ULONG)WdfIoQueueGetState(q, NULL, NULL));
    KeClearEvent(&g_evQueue);
    if (st != STATUS_SUCCESS)
        KcSkip(what);
    return st;
}

/* Run the synchronous queue operations on a work item. */
static NTSTATUS GroupQueue(PDEV_CTX dc)
{
    NTSTATUS st;
    WDF_IO_QUEUE_STATE state;
    ULONG nq = 0, nd = 0;
    WDFREQUEST rq = NULL;
    WDFQUEUE q = dc->Spare;

    if (dc->QueueWaitFailed) {
        KcSkip("queue.previous-timeout");
        return STATUS_UNSUCCESSFUL;
    }
    state = WdfIoQueueGetState(q, &nq, &nd);
    KcLog("WdfIoQueueGetState", "spare queued=%u driver=%u state=%x", nq, nd, (ULONG)state);
    st = WdfIoQueueReadyNotify(q, EvtQueueReady, NULL);
    ST("WdfIoQueueReadyNotify", st);
    st = WdfIoQueueRetrieveNextRequest(q, &rq);
    KcLog("WdfIoQueueRetrieveNextRequest", "empty st=%08x", (ULONG)st);
    KeClearEvent(&g_evQueue);
    WdfIoQueueStop(q, EvtQueueStateDone, NULL);
    if (WaitQueue("WdfIoQueueStop", q) != STATUS_SUCCESS) {
        dc->QueueWaitFailed = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    WdfIoQueueStopSynchronously(q);
    KcLog("WdfIoQueueStopSynchronously", "state=%x", (ULONG)WdfIoQueueGetState(q, NULL, NULL));
    WdfIoQueueStart(q);
    KcLog("WdfIoQueueStart", "state=%x", (ULONG)WdfIoQueueGetState(q, NULL, NULL));
    WdfIoQueueDrainSynchronously(q);
    KcLog("WdfIoQueueDrainSynchronously", "state=%x", (ULONG)WdfIoQueueGetState(q, NULL, NULL));
    WdfIoQueueStart(q);
    WdfIoQueueDrain(q, EvtQueueStateDone, NULL);
    if (WaitQueue("WdfIoQueueDrain", q) != STATUS_SUCCESS) {
        dc->QueueWaitFailed = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    WdfIoQueueStart(q);
    WdfIoQueuePurgeSynchronously(q);
    KcLog("WdfIoQueuePurgeSynchronously", "state=%x", (ULONG)WdfIoQueueGetState(q, NULL, NULL));
    WdfIoQueueStart(q);
    WdfIoQueuePurge(q, EvtQueueStateDone, NULL);
    if (WaitQueue("WdfIoQueuePurge", q) != STATUS_SUCCESS) {
        dc->QueueWaitFailed = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    WdfIoQueueStart(q);
    KcLog("WdfIoQueueStart", "state=%x", (ULONG)WdfIoQueueGetState(q, NULL, NULL));
    st = WdfIoQueueFindRequest(q, NULL, NULL, NULL, &rq);
    KcLog("WdfIoQueueFindRequest", "empty st=%08x", (ULONG)st);
    return STATUS_SUCCESS;
}

static VOID EvtQueueWork(WDFWORKITEM w)
{
    PDEV_CTX dc = KcDevCtx(WdfWorkItemGetParentObject(w));
    WDFREQUEST r = dc->QReq;

    ULONG start = KcSkipCount();
    NTSTATUS st;

    dc->QReq = NULL;
    st = GroupQueue(dc);
    CompleteIoctlGroup(dc, r, "queue", start, st);
}

/* The root bus PDO's answer. */
#define KC_TARGET_EXPECTED_STATUS STATUS_INVALID_DEVICE_REQUEST

static void FinishRequestSend(WDFREQUEST req, PSEND_CTX send, BOOLEAN sent, NTSTATUS st)
{
    WDF_REQUEST_REUSE_PARAMS reuse;
    WDFREQUEST original = send->Original;
    ULONG start = send->StartSkips;
    PDEV_CTX dc = send->Device;
    NTSTATUS reuseStatus;

    if (sent) {
        KcLog("CB.RequestCompletion", "status=%08x type=%d cb-irql=%u",
            (ULONG)send->Status, send->Type, send->Irql);
        if (original != NULL) {
            if (send->Status == STATUS_IO_TIMEOUT) {
                KcSkip("target.completion-before-timeout");
                st = send->Status;
            } else if (send->Status != KC_TARGET_EXPECTED_STATUS) {
                KcSkip("target.completion-status");
            }
        }
    }
    WDF_REQUEST_REUSE_PARAMS_INIT(&reuse, WDF_REQUEST_REUSE_NO_FLAGS, STATUS_SUCCESS);
    reuseStatus = WdfRequestReuse(req, &reuse);
    ST("WdfRequestReuse", reuseStatus);
    if (NT_SUCCESS(reuseStatus)) {
        KcLog("WdfRequestGetStatus", "after-reuse st=%08x", (ULONG)WdfRequestGetStatus(req));
        KcLog("WdfRequestWdmGetIrp", "irp=%s", NN(WdfRequestWdmGetIrp(req)));
    } else {
        KcSkip("target.after-reuse");
    }
    (void)WdfMemoryGetBuffer(send->Memory, NULL);
    WdfObjectDelete(req);
    KcLog("WdfObjectDelete", "request");
    if (original != NULL)
        CompleteIoctlGroup(dc, original, "target", start, st);
}

static void RequestSendDone(WDFREQUEST req, PSEND_CTX send)
{
    if (InterlockedDecrement(&send->Parties) == 0) {
        KIRQL old;

        /* Use the same finish IRQL whichever party arrives last. */
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        FinishRequestSend(req, send, TRUE, STATUS_SUCCESS);
        KeLowerIrql(old);
    }
}

/* Called with IoctlLock held. */
static void ClaimTargetPurge(WDFREQUEST lower, PSEND_CTX send)
{
    send->Original = NULL;
    WdfObjectReference(lower);
    /* Keep reuse and deletion out of the cancellation call. */
    InterlockedIncrement(&send->Parties);
}

static void CancelTargetIoctl(PDEV_CTX dc, WDFREQUEST r, ULONG start,
    WDFREQUEST lower, PSEND_CTX send)
{
    WdfRequestCancelSentRequest(lower);
    WdfObjectDereference(lower);
    KcSkip("target.stopped");
    CompleteIoctlGroup(dc, r, "target", start, STATUS_CANCELLED);
    RequestSendDone(lower, send);
}

static VOID EvtReqComplete(WDFREQUEST r, WDFIOTARGET t, PWDF_REQUEST_COMPLETION_PARAMS p, WDFCONTEXT ctx)
{
    PSEND_CTX send = (PSEND_CTX)ctx;
    PDEV_CTX dc = send->Device;
    KIRQL old;

    UNREFERENCED_PARAMETER(t);
    KeAcquireSpinLock(&dc->IoctlLock, &old);
    send->LowerCompleted = TRUE;
    if (dc->TargetReq == r)
        dc->TargetReq = NULL;
    KeReleaseSpinLock(&dc->IoctlLock, old);
    send->Status = p->IoStatus.Status;
    send->Type = (ULONG)p->Type;
    send->Irql = (ULONG)KeGetCurrentIrql();
    RequestSendDone(r, send);
}

static void GroupRequestSend(PDEV_CTX dc, WDFREQUEST r, ULONG start)
{
    WDFIOTARGET tgt = WdfDeviceGetIoTarget(g_device);
    WDFREQUEST req = NULL;
    WDFMEMORY mem = NULL;
    WDF_MEMORY_DESCRIPTOR md;
    WDF_REQUEST_SEND_OPTIONS opt;
    WDF_OBJECT_ATTRIBUTES ra;
    PSEND_CTX send;
    NTSTATUS st;
    ULONG out = 0;
    ULONG data[2] = { 1, 2 };
    PVOID b;
    BOOLEAN ok;
    BOOLEAN purge = FALSE;
    KIRQL old;

    KcLog("WdfDeviceGetIoTarget", "target=%s", NN(tgt));
    if (tgt == NULL) {
        KcSkip("target.no-target");
        CompleteIoctlGroup(dc, r, "target", start, STATUS_UNSUCCESSFUL);
        return;
    }
    KcLog("WdfIoTargetGetState", "state=%d", (ULONG)WdfIoTargetGetState(tgt));
    KcLog("WdfIoTargetGetDevice", "same=%u", (ULONG)(WdfIoTargetGetDevice(tgt) == g_device));
    KcLog("WdfIoTargetWdmGetTargetDeviceObject", "object=%s", NN(WdfIoTargetWdmGetTargetDeviceObject(tgt)));
    KcLog("WdfIoTargetWdmGetTargetPhysicalDevice", "object=%s", NN(WdfIoTargetWdmGetTargetPhysicalDevice(tgt)));
    KcLog("WdfIoTargetWdmGetTargetFileObject", "object=%s", NN(WdfIoTargetWdmGetTargetFileObject(tgt)));

    /* Synchronous sends can use a stack buffer because KMDF cancels and waits before returning. */
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&md, data, sizeof(data));
    WDF_REQUEST_SEND_OPTIONS_INIT(&opt, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&opt, WDF_REL_TIMEOUT_IN_SEC(2));
    st = WdfIoTargetSendIoctlSynchronously(tgt, NULL, 0x00220004, &md, NULL, &opt, &out);
    KcLog("WdfIoTargetSendIoctlSynchronously", "st=%08x out=%u", (ULONG)st, out);
    if (st != KC_TARGET_EXPECTED_STATUS)
        KcSkip("target.sync-ioctl");
    out = 0;
    st = WdfIoTargetSendReadSynchronously(tgt, NULL, &md, NULL, &opt, &out);
    KcLog("WdfIoTargetSendReadSynchronously", "st=%08x out=%u", (ULONG)st, out);
    if (st != KC_TARGET_EXPECTED_STATUS)
        KcSkip("target.sync-read");
    st = WdfIoTargetSendWriteSynchronously(tgt, NULL, &md, NULL, &opt, &out);
    KcLog("WdfIoTargetSendWriteSynchronously", "st=%08x", (ULONG)st);
    if (st != KC_TARGET_EXPECTED_STATUS)
        KcSkip("target.sync-write");
    st = WdfIoTargetSendInternalIoctlSynchronously(tgt, NULL, 0x00220007, &md, NULL, &opt, &out);
    KcLog("WdfIoTargetSendInternalIoctlSynchronously", "st=%08x", (ULONG)st);
    if (st != KC_TARGET_EXPECTED_STATUS)
        KcSkip("target.sync-internal-ioctl");

    /* a request of our own: created, formatted, sent asynchronously, completed, reused */
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&ra, SEND_CTX);
    ra.ParentObject = g_device;
    st = WdfRequestCreate(&ra, tgt, &req);
    KcLog("WdfRequestCreate", "st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        req = NULL;
        goto skip_send;
    }
    WDF_OBJECT_ATTRIBUTES_INIT(&ra);
    ra.ParentObject = req;
    st = WdfMemoryCreate(&ra, NonPagedPool, 'cKcK', sizeof(data), &mem, &b);
    ST("Request.memory", st);
    if (!NT_SUCCESS(st))
        goto skip_send;
    RtlCopyMemory(b, data, sizeof(data));
    st = WdfIoTargetFormatRequestForIoctl(tgt, req, 0x00220004, mem, NULL, NULL, NULL);
    KcLog("WdfIoTargetFormatRequestForIoctl", "st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        goto skip_send;
    st = WdfIoTargetFormatRequestForWrite(tgt, req, mem, NULL, NULL);
    KcLog("WdfIoTargetFormatRequestForWrite", "st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        goto skip_send;
    st = WdfIoTargetFormatRequestForRead(tgt, req, mem, NULL, NULL);
    KcLog("WdfIoTargetFormatRequestForRead", "st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        goto skip_send;
    st = WdfIoTargetFormatRequestForInternalIoctl(tgt, req, 0x00220007, mem, NULL, NULL, NULL);
    KcLog("WdfIoTargetFormatRequestForInternalIoctl", "st=%08x", (ULONG)st);
    if (!NT_SUCCESS(st))
        goto skip_send;
    send = KcSendCtx(req);
    send->Device = dc;
    send->Original = r;
    send->Memory = mem;
    send->StartSkips = start;
    send->Parties = 2;
    WdfRequestSetCompletionRoutine(req, EvtReqComplete, send);
    KcLog("WdfRequestSetCompletionRoutine", "set");
    ok = WdfRequestSend(req, tgt, &opt);
    KcLog("WdfRequestSend", "sent=%u", (ULONG)ok);
    if (ok) {
        KeAcquireSpinLock(&dc->IoctlLock, &old);
        if (!send->LowerCompleted) {
            purge = KcIoCtx(r)->IoctlPurgePending || KcIoCtx(r)->IoctlSuspendPending;
            if (purge)
                ClaimTargetPurge(req, send);
            else
                dc->TargetReq = req;
        }
        KeReleaseSpinLock(&dc->IoctlLock, old);
        if (purge)
            CancelTargetIoctl(dc, r, start, req, send);
        RequestSendDone(req, send);
        return;
    }
    st = WdfRequestGetStatus(req);
    KcLog("WdfRequestGetStatus", "send-failed st=%08x", (ULONG)st);
    KcSkip("target.completion");
    FinishRequestSend(req, send, FALSE, st);
    return;

skip_send:
    KcSkip("target.send");
    if (req != NULL) {
        WdfObjectDelete(req);
        KcLog("WdfObjectDelete", "request");
    }
    CompleteIoctlGroup(dc, r, "target", start, st);
}

static void CancelIdleIoctl(PDEV_CTX dc, WDFDEVICE d, WDFREQUEST r, ULONG start)
{
    WdfDeviceResumeIdle(d);
    KcLog("WdfDeviceResumeIdle", "returned");
    KcSkip("idle.stopped");
    CompleteIoctlGroup(dc, r, "idle", start, STATUS_CANCELLED);
}

/* Only parked requests are acknowledged. A running handler completes its
 * request (STATUS_CANCELLED if it would park), which answers the stop. */
static void SuspendIoctl(PDEV_CTX dc, WDFREQUEST r, ULONG flags)
{
    PIO_CTX io = KcIoCtx(r);
    KIRQL old;

    KeAcquireSpinLock(&dc->IdleLock, &old);
    KeAcquireSpinLockAtDpcLevel(&dc->IoctlLock);
    if (!io->IoctlCompleting) {
        KcLogAt((ULONG)old, "CB.IoStop", "flags=%x", flags);
        if (dc->IdleReq == r ||
            (dc->TargetReq != NULL && KcSendCtx(dc->TargetReq)->Original == r)) {
            io->IoctlSuspendPending = FALSE;
            WdfRequestStopAcknowledge(r, FALSE);
        } else {
            io->IoctlSuspendPending = TRUE;
        }
    }
    KeReleaseSpinLockFromDpcLevel(&dc->IoctlLock);
    KeReleaseSpinLock(&dc->IdleLock, old);
}

static VOID EvtIoctlStop(WDFQUEUE q, WDFREQUEST r, ULONG flags)
{
    WDFDEVICE d = WdfIoQueueGetDevice(q);
    PDEV_CTX dc = KcDevCtx(d);
    WDFREQUEST lower = NULL;
    PSEND_CTX send = NULL;
    BOOLEAN idle;
    ULONG start = 0;
    KIRQL old;

    if (flags & WdfRequestStopActionSuspend) {
        SuspendIoctl(dc, r, flags);
        return;
    }

    KeAcquireSpinLock(&dc->IoctlLock, &old);
    if (KcIoCtx(r)->IoctlCompleting) {
        KeReleaseSpinLock(&dc->IoctlLock, old);
        return;
    }
    KcLogAt((ULONG)old, "CB.IoStop", "flags=%x", flags);
    if (!(flags & WdfRequestStopActionPurge)) {
        KeReleaseSpinLock(&dc->IoctlLock, old);
        return;
    }
    if (dc->TargetReq != NULL) {
        send = KcSendCtx(dc->TargetReq);
        if (send->Original == r) {
            lower = dc->TargetReq;
            dc->TargetReq = NULL;
            start = send->StartSkips;
            ClaimTargetPurge(lower, send);
        }
    }
    if (lower == NULL)
        KcIoCtx(r)->IoctlPurgePending = TRUE;
    KeReleaseSpinLock(&dc->IoctlLock, old);

    if (lower != NULL) {
        CancelTargetIoctl(dc, r, start, lower, send);
        return;
    }

    KeAcquireSpinLock(&dc->IdleLock, &old);
    idle = dc->IdleReq == r;
    start = dc->IdleSkips;
    if (idle)
        dc->IdleReq = NULL;
    KeReleaseSpinLock(&dc->IdleLock, old);
    if (idle)
        CancelIdleIoctl(dc, d, r, start);
}

static VOID EvtIoctlResume(WDFQUEUE q, WDFREQUEST r)
{
    PDEV_CTX dc = KcDevCtx(WdfIoQueueGetDevice(q));
    KIRQL old;

    KeAcquireSpinLock(&dc->IoctlLock, &old);
    if (!KcIoCtx(r)->IoctlCompleting)
        KcLogAt((ULONG)old, "CB.IoResume", "");
    KeReleaseSpinLock(&dc->IoctlLock, old);
}

static void GroupRequest(WDFREQUEST r, size_t outlen, size_t inlen)
{
    NTSTATUS st;
    PVOID inb = NULL, outb = NULL;
    size_t sz = 0, outsz = 0;
    WDFMEMORY mem = NULL;
    WDF_REQUEST_PARAMETERS p;
    BOOLEAN haveOutput;

    KcLog("Request.lengths", "in=%u out=%u", (ULONG)inlen, (ULONG)outlen);
    WDF_REQUEST_PARAMETERS_INIT(&p);
    WdfRequestGetParameters(r, &p);
    KcLog("WdfRequestGetParameters", "type=%x ioctl=%x in=%u out=%u", (ULONG)p.Type, p.Parameters.DeviceIoControl.IoControlCode,
        (ULONG)p.Parameters.DeviceIoControl.InputBufferLength, (ULONG)p.Parameters.DeviceIoControl.OutputBufferLength);
    st = WdfRequestRetrieveInputBuffer(r, 4, &inb, &sz);
    KcLog("WdfRequestRetrieveInputBuffer", "st=%08x size=%u first=%u", (ULONG)st, (ULONG)sz, NT_SUCCESS(st) ? *(PULONG)inb : 0);
    st = WdfRequestRetrieveInputBuffer(r, 4096, &inb, &sz);
    KcLog("WdfRequestRetrieveInputBuffer", "too-large st=%08x", (ULONG)st);
    st = WdfRequestRetrieveOutputBuffer(r, 4, &outb, &sz);
    outsz = sz;
    haveOutput = NT_SUCCESS(st) && outb != NULL && outsz >= sizeof(ULONG);
    KcLog("WdfRequestRetrieveOutputBuffer", "st=%08x size=%u", (ULONG)st, (ULONG)sz);
    st = WdfRequestRetrieveInputMemory(r, &mem);
    KcLog("WdfRequestRetrieveInputMemory", "st=%08x size=%u", (ULONG)st, (ULONG)(NT_SUCCESS(st) ? (WdfMemoryGetBuffer(mem, &sz), sz) : 0));
    if (!NT_SUCCESS(st))
        KcSkip("request.input-memory-buffer");
    st = WdfRequestRetrieveOutputMemory(r, &mem);
    KcLog("WdfRequestRetrieveOutputMemory", "st=%08x", (ULONG)st);
    {
        PMDL mdl = NULL;
        st = WdfRequestRetrieveInputWdmMdl(r, &mdl);
        KcLog("WdfRequestRetrieveInputWdmMdl", "buffered st=%08x", (ULONG)st);
        st = WdfRequestRetrieveOutputWdmMdl(r, &mdl);
        KcLog("WdfRequestRetrieveOutputWdmMdl", "buffered st=%08x", (ULONG)st);
    }
    {
        PVOID ub = NULL;
        size_t us = 0;
        st = WdfRequestRetrieveUnsafeUserInputBuffer(r, 0, &ub, &us);
        KcLog("WdfRequestRetrieveUnsafeUserInputBuffer", "buffered st=%08x", (ULONG)st);
        st = WdfRequestRetrieveUnsafeUserOutputBuffer(r, 0, &ub, &us);
        KcLog("WdfRequestRetrieveUnsafeUserOutputBuffer", "buffered st=%08x", (ULONG)st);
    }
    KcLog("WdfRequestGetRequestorMode", "mode=%d", (ULONG)WdfRequestGetRequestorMode(r));
    KcLog("WdfRequestIsFrom32BitProcess", "value=%u", (ULONG)WdfRequestIsFrom32BitProcess(r));
    KcLog("WdfRequestIsCanceled", "value=%u", (ULONG)WdfRequestIsCanceled(r));
    KcLog("WdfRequestGetFileObject", "fileobject=%s", NN(WdfRequestGetFileObject(r)));
    KcLog("WdfRequestGetIoQueue", "queue=%s", NN(WdfRequestGetIoQueue(r)));
    KcLog("WdfRequestIsReserved", "value=%u", (ULONG)WdfRequestIsReserved(r));
    WdfRequestSetInformation(r, 0x55);
    KcLog("WdfRequestGetInformation", "value=%x", (ULONG)WdfRequestGetInformation(r));
    if (haveOutput) {
        *(PULONG)outb = 0xA5A5A5A5;
        WdfRequestSetInformation(r, sizeof(ULONG));
    } else {
        KcSkip("request.output-data");
        WdfRequestSetInformation(r, 0);
    }
}

/* the unload preparation: a periodic timer, a work item and a DPC all armed, requests pending in each queue kind */
static void GroupArm(PDEV_CTX dc)
{
    BOOLEAN b;

    b = WdfTimerStart(dc->Periodic, WDF_REL_TIMEOUT_IN_MS(500));
    KcLog("Arm.WdfTimerStart", "periodic already-queued=%u", (ULONG)b);
    WdfWorkItemEnqueue(dc->Work);
    KcLog("Arm.WdfWorkItemEnqueue", "queued");
    b = WdfDpcEnqueue(dc->Dpc);
    KcLog("Arm.WdfDpcEnqueue", "queued=%u", (ULONG)b);
}

static VOID EvtIoDeviceControlFn(WDFQUEUE q, WDFREQUEST r, size_t outlen, size_t inlen, ULONG code)
{
    PDEV_CTX dc = KcDevCtx(g_device);
    NTSTATUS st = STATUS_SUCCESS;
    ULONG start = KcSkipCount();
    const char *name;
    BOOLEAN purge = FALSE;
    KIRQL old;

    UNREFERENCED_PARAMETER(q);
    /* The IOCTL flags start FALSE in the request context. */
    KcLog("CB.IoDeviceControl", "code=%x", code);
    switch (code) {
    case KC_IOCTL_TIMER:
        name = "timer";
        TestAsyncObjects(g_device);
        break;
    case KC_IOCTL_REQUEST:
        name = "request";
        GroupRequest(r, outlen, inlen);
        break;
    case KC_IOCTL_PEND:
        name = "pend";
        st = WdfRequestForwardToIoQueue(r, dc->Manual);
        KcLog("WdfRequestForwardToIoQueue", "st=%08x", (ULONG)st);
        if (NT_SUCCESS(st)) {
            GroupEnd(name, start, st);
            return;
        }
        KcSkip("pend.forward");
        break;
    case KC_IOCTL_TAKE:
        name = "take";
        {
            WDFREQUEST parked = NULL;
            ULONG nq = 0, nd = 0;
            KcLog("WdfIoQueueGetState", "manual state=%x", (ULONG)WdfIoQueueGetState(dc->Manual, &nq, &nd));
            KcLog("Manual.counts", "queued=%u driver=%u", nq, nd);
            st = WdfIoQueueRetrieveNextRequest(dc->Manual, &parked);
            KcLog("WdfIoQueueRetrieveNextRequest", "manual st=%08x", (ULONG)st);
            if (NT_SUCCESS(st)) {
                PVOID pob = NULL;
                NTSTATUS ps;

                KcLog("WdfRequestGetIoQueue", "same=%u", (ULONG)(WdfRequestGetIoQueue(parked) == dc->Manual));
                ps = WdfRequestRetrieveOutputBuffer(parked, sizeof(ULONG), &pob, NULL);
                KcLog("WdfRequestRetrieveOutputBuffer", "parked st=%08x", (ULONG)ps);
                if (NT_SUCCESS(ps))
                    *(PULONG)pob = 0x5a5a5a5a;
                else
                    KcSkip("take.output-data");
                KcLog("WdfRequestCompleteWithInformation", "parked");
                WdfRequestCompleteWithInformation(parked, NT_SUCCESS(ps) ? STATUS_SUCCESS : ps,
                    NT_SUCCESS(ps) ? sizeof(ULONG) : 0);
            } else {
                KcSkip("take.parked-request");
                st = STATUS_UNSUCCESSFUL;
            }
        }
        break;
    case KC_IOCTL_QUEUE:
        dc->QReq = r;
        WdfWorkItemEnqueue(dc->QWork);
        return;
    case KC_IOCTL_TARGET:
        GroupRequestSend(dc, r, start);
        return;
    case KC_IOCTL_IDLE:
        name = "idle";
        /* D0 entry sees the request only after the result has been logged. */
        KeAcquireSpinLock(&dc->IdleLock, &old);
        dc->IdleReq = r;
        dc->IdleSkips = start;
        st = WdfDeviceStopIdle(g_device, FALSE);
        KcLogAt((ULONG)old, "WdfDeviceStopIdle", "st=%08x", (ULONG)st);
        if (st == STATUS_PENDING) {
            KeAcquireSpinLockAtDpcLevel(&dc->IoctlLock);
            purge = KcIoCtx(r)->IoctlPurgePending || KcIoCtx(r)->IoctlSuspendPending;
            if (purge)
                dc->IdleReq = NULL;
            KeReleaseSpinLockFromDpcLevel(&dc->IoctlLock);
        } else {
            dc->IdleReq = NULL;
        }
        KeReleaseSpinLock(&dc->IdleLock, old);
        if (st == STATUS_PENDING) {
            if (purge)
                CancelIdleIoctl(dc, g_device, r, start);
            return;
        }
        if (st == STATUS_SUCCESS) {
            WdfDeviceResumeIdle(g_device);
            KcLog("WdfDeviceResumeIdle", "returned");
        } else {
            KcSkip("idle.resume");
        }
        break;
    case KC_IOCTL_STATE:
        name = "state";
        {
            ULONG nq = 0, nd = 0;
            WdfIoQueueGetState(dc->Seq, &nq, &nd);
            KcLog("State.sequential", "queued=%u driver=%u held=%u", nq, nd,
                (ULONG)(InterlockedCompareExchangePointer(&g_heldCancelable, NULL, NULL) != NULL));
            WdfIoQueueGetState(dc->Stalled, &nq, &nd);
            KcLog("State.stalled", "queued=%u driver=%u", nq, nd);
            WdfIoQueueGetState(dc->Manual, &nq, &nd);
            KcLog("State.manual", "queued=%u driver=%u", nq, nd);
        }
        break;
    case KC_IOCTL_ARM:
        name = "arm";
        GroupArm(dc);
        break;
    case KC_IOCTL_FILEOBJ:
        name = "fileobj";
        {
            WDFFILEOBJECT f = WdfRequestGetFileObject(r);
            PCUNICODE_STRING nm = f ? WdfFileObjectGetFileName(f) : NULL;

            if (f == NULL)
                KcSkip("fileobj.file-object");
            KcLog("WdfFileObjectGetFileName", "name=%s length=%u", NN(nm), nm ? (ULONG)nm->Length : 0);
            KcLog("WdfFileObjectGetDevice", "same=%u", f ? (ULONG)(WdfFileObjectGetDevice(f) == g_device) : 0);
            KcLog("WdfFileObjectGetFlags", "flags=%x", f ? (ULONG)WdfFileObjectGetFlags(f) : 0);
            KcLog("WdfFileObjectWdmGetFileObject", "object=%s", f ? NN(WdfFileObjectWdmGetFileObject(f)) : "null");
            KcLog("WdfDeviceGetFileObject", "fileobject=%s", NN(f));
        }
        break;
    case KC_IOCTL_CHECK:
        name = "check";
        KcLog("Check", "skips=%u", start);
        if (start != 0)
            st = STATUS_UNSUCCESSFUL;
        break;
    default:
        name = "unknown";
        st = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }
    CompleteIoctlGroup(dc, r, name, start, st);
}

static VOID EvtCtlIoDeviceControl(WDFQUEUE q, WDFREQUEST r, size_t outlen, size_t inlen, ULONG code)
{
    ULONG start = KcSkipCount();

    UNREFERENCED_PARAMETER(q);
    UNREFERENCED_PARAMETER(outlen);
    UNREFERENCED_PARAMETER(inlen);
    KcLog("CB.ControlIoDeviceControl", "code=%x", code);
    if (code == KC_IOCTL_CTLPING)
        CompleteGroup(r, "ctlping", start, STATUS_SUCCESS);
    else
        CompleteGroup(r, "ctlunknown", start, STATUS_INVALID_DEVICE_REQUEST);
}

/* ---------------------------------------------------------- device -- */

static void MakeControlDevice(void)
{
    PWDFDEVICE_INIT ci;
    DECLARE_CONST_UNICODE_STRING(sddl, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;WD)");
    DECLARE_CONST_UNICODE_STRING(name, KC_CTLNAME);
    DECLARE_CONST_UNICODE_STRING(link, KC_CTLLINK);
    WDFDEVICE cd = NULL;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_IO_QUEUE_CONFIG qc;
    WDFQUEUE q = NULL;
    NTSTATUS st;

    ci = WdfControlDeviceInitAllocate(g_driver, &sddl);
    KcLog("WdfControlDeviceInitAllocate", "init=%s", NN(ci));
    if (ci == NULL) {
        KcSkip("control.device");
        return;
    }
    st = WdfDeviceInitAssignName(ci, &name);
    ST("WdfDeviceInitAssignName.control", st);
    if (!NT_SUCCESS(st)) {
        WdfDeviceInitFree(ci);
        KcSkip("control.device");
        return;
    }
    WdfDeviceInitSetExclusive(ci, FALSE);
    WdfDeviceInitSetIoType(ci, WdfDeviceIoBuffered);
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    st = WdfDeviceCreate(&ci, &a, &cd);
    KcLog("WdfDeviceCreate", "control st=%08x init-after=%s", (ULONG)st, NN(ci));
    if (!NT_SUCCESS(st)) {
        if (ci)
            WdfDeviceInitFree(ci);
        KcSkip("control.queue-and-link");
        return;
    }
    st = WdfDeviceCreateSymbolicLink(cd, &link);
    ST("WdfDeviceCreateSymbolicLink.control", st);
    if (!NT_SUCCESS(st)) {
        WdfObjectDelete(cd);
        KcSkip("control.queue");
        return;
    }
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qc, WdfIoQueueDispatchSequential);
    qc.EvtIoDeviceControl = EvtCtlIoDeviceControl;
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    st = WdfIoQueueCreate(cd, &qc, &a, &q);
    ST("WdfIoQueueCreate.control", st);
    if (!NT_SUCCESS(st)) {
        WdfObjectDelete(cd);
        KcSkip("control.finish-initializing");
        return;
    }
    g_control = cd;
    WdfControlFinishInitializing(cd);
    KcLog("WdfControlFinishInitializing", "done");
}

static NTSTATUS EvtDeviceAdd(WDFDRIVER drv, PWDFDEVICE_INIT init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_POWER_POLICY_EVENT_CALLBACKS pol;
    WDF_FILEOBJECT_CONFIG fc;
    WDF_OBJECT_ATTRIBUTES a;
    WDF_TIMER_CONFIG tc;
    WDF_WORKITEM_CONFIG wc;
    WDF_DPC_CONFIG dpc;
    WDF_DEVICE_STATE ds;
    WDF_DEVICE_PNP_CAPABILITIES caps;
    WDF_DEVICE_POWER_POLICY_IDLE_SETTINGS idle;
    DECLARE_CONST_UNICODE_STRING(name, KC_DEVNAME);
    DECLARE_CONST_UNICODE_STRING(link, KC_LINKNAME);
    WDFDEVICE dev = NULL;
    PDEV_CTX dc;
    NTSTATUS st;
    static const GUID iface = { 0x6b0c6f01, 0x1111, 0x4222, { 0x80, 0x01, 0x52, 0x44, 0x43, 0x4b, 0x43, 0x01 } };
    WDFSTRING is = NULL;
    UNICODE_STRING got;
    WDFMEMORY pm = NULL;
    ULONG need = 0;

    UNREFERENCED_PARAMETER(drv);
    /* Reserve the instance before creating the FDO. */
    if (InterlockedCompareExchange(&g_deviceClaimed, 1, 0) != 0) {
        KcLog("CB.EvtDriverDeviceAdd", "second-instance st=%08x", (ULONG)STATUS_DEVICE_CONFIGURATION_ERROR);
        st = STATUS_DEVICE_CONFIGURATION_ERROR;
        goto skip_setup;
    }
    KcLog("CB.EvtDriverDeviceAdd", "init=%s", NN(init));

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = EvtPrepareHardware;
    pnp.EvtDeviceReleaseHardware = EvtReleaseHardware;
    pnp.EvtDeviceD0Entry = EvtD0Entry;
    pnp.EvtDeviceD0Exit = EvtD0Exit;
    pnp.EvtDeviceD0EntryPostInterruptsEnabled = EvtD0EntryPost;
    pnp.EvtDeviceD0ExitPreInterruptsDisabled = EvtD0ExitPre;
    pnp.EvtDeviceSelfManagedIoInit = EvtSelfInit;
    pnp.EvtDeviceSelfManagedIoSuspend = EvtSelfSuspend;
    pnp.EvtDeviceSelfManagedIoRestart = EvtSelfRestart;
    pnp.EvtDeviceSelfManagedIoFlush = EvtSelfFlush;
    pnp.EvtDeviceSelfManagedIoCleanup = EvtSelfCleanup;
    pnp.EvtDeviceSurpriseRemoval = EvtSurprise;
    pnp.EvtDeviceQueryRemove = EvtQueryRemove;
    pnp.EvtDeviceQueryStop = EvtQueryStop;
    WdfDeviceInitSetPnpPowerEventCallbacks(init, &pnp);
    KcLog("WdfDeviceInitSetPnpPowerEventCallbacks", "set");
    WDF_POWER_POLICY_EVENT_CALLBACKS_INIT(&pol);
    WdfDeviceInitSetPowerPolicyEventCallbacks(init, &pol);
    KcLog("WdfDeviceInitSetPowerPolicyEventCallbacks", "set");
    WdfDeviceInitSetPowerPolicyOwnership(init, TRUE);
    KcLog("WdfDeviceInitSetPowerPolicyOwnership", "set");
    WdfDeviceInitSetPowerPageable(init);
    WdfDeviceInitSetIoType(init, WdfDeviceIoBuffered);
    WdfDeviceInitSetExclusive(init, FALSE);
    WdfDeviceInitSetDeviceType(init, FILE_DEVICE_UNKNOWN);
    WdfDeviceInitSetCharacteristics(init, FILE_DEVICE_SECURE_OPEN, FALSE);
    KcLog("WdfDeviceInit.settings", "type-iotype-exclusive-characteristics set");
    st = WdfDeviceInitAssignName(init, &name);
    ST("WdfDeviceInitAssignName", st);
    if (!NT_SUCCESS(st)) {
        InterlockedExchange(&g_deviceClaimed, 0);
        goto skip_setup;
    }
    WDF_FILEOBJECT_CONFIG_INIT(&fc, EvtFileCreate, EvtFileClose, EvtFileCleanup);
    WdfDeviceInitSetFileObjectConfig(init, &fc, WDF_NO_OBJECT_ATTRIBUTES);
    KcLog("WdfDeviceInitSetFileObjectConfig", "set");

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, IO_CTX);
    WdfDeviceInitSetRequestAttributes(init, &a);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DEV_CTX);
    a.EvtCleanupCallback = EvtDeviceCleanup;
    a.EvtDestroyCallback = EvtDeviceDestroy;
    st = WdfDeviceCreate(&init, &a, &dev);
    KcLog("WdfDeviceCreate", "fdo st=%08x init-after=%s", (ULONG)st, NN(init));
    if (!NT_SUCCESS(st)) {
        InterlockedExchange(&g_deviceClaimed, 0);
        goto skip_setup;
    }
    g_device = dev;
    dc = KcDevCtx(dev);
    KeInitializeSpinLock(&dc->IdleLock);
    KeInitializeSpinLock(&dc->IoctlLock);
    dc->Magic = 0x4b43;
    KcLog("WdfDeviceGetDriver", "same=%u", (ULONG)(WdfDeviceGetDriver(dev) == g_driver));

    st = WdfDeviceCreateSymbolicLink(dev, &link);
    ST("WdfDeviceCreateSymbolicLink", st);
    if (!NT_SUCCESS(st))
        goto skip_setup;
    {
        WDF_DEVICE_STATE_INIT(&ds);
        WdfDeviceGetDeviceState(dev, &ds);
        KcLog("WdfDeviceGetDeviceState", "disabled=%d removed=%d", (ULONG)ds.Disabled, (ULONG)ds.Removed);
    }
    WDF_DEVICE_PNP_CAPABILITIES_INIT(&caps);
    caps.Removable = WdfTrue;
    caps.SurpriseRemovalOK = WdfTrue;
    caps.LockSupported = WdfFalse;
    WdfDeviceSetPnpCapabilities(dev, &caps);
    KcLog("WdfDeviceSetPnpCapabilities", "set");
    WDF_DEVICE_POWER_POLICY_IDLE_SETTINGS_INIT(&idle, IdleCannotWakeFromS0);
    idle.Enabled = WdfFalse;
    st = WdfDeviceAssignS0IdleSettings(dev, &idle);
    ST("WdfDeviceAssignS0IdleSettings", st);
    if (!NT_SUCCESS(st))
        goto skip_setup;

    st = WdfDeviceCreateDeviceInterface(dev, &iface, NULL);
    ST("WdfDeviceCreateDeviceInterface", st);
    if (NT_SUCCESS(st)) {
        WdfDeviceSetDeviceInterfaceState(dev, &iface, NULL, TRUE);
        KcLog("WdfDeviceSetDeviceInterfaceState", "enabled");
        st = WdfStringCreate(NULL, WDF_NO_OBJECT_ATTRIBUTES, &is);
        if (NT_SUCCESS(st)) {
            st = WdfDeviceRetrieveDeviceInterfaceString(dev, &iface, NULL, is);
            WdfStringGetUnicodeString(is, &got);
            KcLog("WdfDeviceRetrieveDeviceInterfaceString", "st=%08x nonempty=%u", (ULONG)st, (ULONG)(got.Length != 0));
            WdfObjectDelete(is);
        } else {
            KcLog("WdfStringCreate", "interface st=%08x", (ULONG)st);
            KcSkip("device.interface-string");
        }
    } else {
        KcSkip("device.interface-state-and-string");
    }
    {
        UNICODE_STRING nm;
        WDFSTRING ns = NULL;
        st = WdfStringCreate(NULL, WDF_NO_OBJECT_ATTRIBUTES, &ns);
        if (NT_SUCCESS(st)) {
            st = WdfDeviceRetrieveDeviceName(dev, ns);
            WdfStringGetUnicodeString(ns, &nm);
            KcLog("WdfDeviceRetrieveDeviceName", "st=%08x length=%u", (ULONG)st, (ULONG)nm.Length);
            WdfObjectDelete(ns);
        } else {
            KcLog("WdfStringCreate", "device-name st=%08x", (ULONG)st);
            KcSkip("device.name-string");
        }
    }
    {
        ULONG ln = 0;
        WCHAR wb[64];
        st = WdfDeviceQueryProperty(dev, DevicePropertyHardwareID, sizeof(wb), wb, &ln);
        KcLog("WdfDeviceQueryProperty", "hardware-id st=%08x length=%u", (ULONG)st, ln);
        st = WdfDeviceAllocAndQueryProperty(dev, DevicePropertyDeviceDescription, PagedPool, WDF_NO_OBJECT_ATTRIBUTES, &pm);
        KcLog("WdfDeviceAllocAndQueryProperty", "description st=%08x", (ULONG)st);
        if (NT_SUCCESS(st))
            WdfObjectDelete(pm);
        else
            KcSkip("device.description");
        need = ln;
    }
    KcLog("WdfDeviceGetCharacteristics", "value=%x", WdfDeviceGetCharacteristics(dev));
    KcLog("WdfDeviceGetAlignmentRequirement", "value=%x", WdfDeviceGetAlignmentRequirement(dev));
    KcLog("WdfDeviceWdmGetDeviceObject", "object=%s", NN(WdfDeviceWdmGetDeviceObject(dev)));
    KcLog("WdfDeviceWdmGetAttachedDevice", "object=%s", NN(WdfDeviceWdmGetAttachedDevice(dev)));
    KcLog("WdfDeviceWdmGetPhysicalDevice", "object=%s", NN(WdfDeviceWdmGetPhysicalDevice(dev)));
    KcLog("WdfWdmDeviceGetWdfDeviceHandle", "same=%u", (ULONG)(WdfWdmDeviceGetWdfDeviceHandle(WdfDeviceWdmGetDeviceObject(dev)) == dev));
    KcLog("WdfDeviceGetDevicePnpState", "state=%d", (ULONG)WdfDeviceGetDevicePnpState(dev));
    KcLog("WdfDeviceGetDevicePowerState", "state=%d", (ULONG)WdfDeviceGetDevicePowerState(dev));
    KcLog("WdfDeviceGetDevicePowerPolicyState", "state=%d", (ULONG)WdfDeviceGetDevicePowerPolicyState(dev));
    (void)need;

    st = MakeQueues(dev, dc);
    if (!NT_SUCCESS(st))
        goto skip_setup;

    /* the default queue serves the IOCTLs: set its callback by recreating nothing, so route via a second queue */
    {
        WDF_IO_QUEUE_CONFIG qc;
        WDF_OBJECT_ATTRIBUTES qa;
        WDFQUEUE ioq = NULL;
        WDF_IO_QUEUE_CONFIG_INIT(&qc, WdfIoQueueDispatchSequential);
        qc.EvtIoDeviceControl = EvtIoDeviceControlFn;
        qc.EvtIoStop = EvtIoctlStop;
        qc.EvtIoResume = EvtIoctlResume;
        WDF_OBJECT_ATTRIBUTES_INIT(&qa);
        qa.ExecutionLevel = WdfExecutionLevelPassive;
        st = WdfIoQueueCreate(dev, &qc, &qa, &ioq);
        KcLog("WdfIoQueueCreate", "ioctl-queue st=%08x", (ULONG)st);
        if (!NT_SUCCESS(st))
            goto skip_setup;
        st = WdfDeviceConfigureRequestDispatching(dev, ioq, WdfRequestTypeDeviceControl);
        ST("WdfDeviceConfigureRequestDispatching.ioctl", st);
        if (!NT_SUCCESS(st))
            goto skip_setup;
    }

    /* timer, work item and DPC kept for the unload preparation */
    WDF_OBJECT_ATTRIBUTES_INIT(&a);
    a.ParentObject = dev;
    WDF_TIMER_CONFIG_INIT_PERIODIC(&tc, EvtPeriodicFn, 500);
    tc.AutomaticSerialization = FALSE;
    st = WdfTimerCreate(&tc, &a, &dc->Periodic);
    ST("WdfTimerCreate.periodic", st);
    if (!NT_SUCCESS(st))
        goto skip_setup;
    WDF_WORKITEM_CONFIG_INIT(&wc, EvtWorkKept);
    wc.AutomaticSerialization = FALSE;
    st = WdfWorkItemCreate(&wc, &a, &dc->Work);
    ST("WdfWorkItemCreate.kept", st);
    if (!NT_SUCCESS(st))
        goto skip_setup;
    WDF_WORKITEM_CONFIG_INIT(&wc, EvtQueueWork);
    wc.AutomaticSerialization = FALSE;
    st = WdfWorkItemCreate(&wc, &a, &dc->QWork);
    ST("WdfWorkItemCreate.queue-group", st);
    if (!NT_SUCCESS(st))
        goto skip_setup;
    WDF_DPC_CONFIG_INIT(&dpc, EvtDpcKept);
    dpc.AutomaticSerialization = FALSE;
    st = WdfDpcCreate(&dpc, &a, &dc->Dpc);
    ST("WdfDpcCreate.kept", st);
    if (!NT_SUCCESS(st))
        goto skip_setup;

    MakeControlDevice();
    st = STATUS_SUCCESS;
    goto done;

skip_setup:
    KcSkip("device.remaining-setup");
done:
    KcLog("EvtDeviceAdd", "returning skips=%u", KcSkipCount());
    return st;
}

static VOID EvtDriverUnloadFn(WDFDRIVER drv)
{
    UNREFERENCED_PARAMETER(drv);
    KcLog("CB.EvtDriverUnload", "");
}

NTSTATUS DriverEntry(PDRIVER_OBJECT drv, PUNICODE_STRING reg)
{
#ifdef KC_CLASSBIND
    UNREFERENCED_PARAMETER(drv);
    UNREFERENCED_PARAMETER(reg);
    KcLog("DriverEntry", "reached: the loader accepted the class");
    KcLog("DriverEntry", "returning skips=%u", KcSkipCount());
    return STATUS_UNSUCCESSFUL;
}

#else
    WDF_DRIVER_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES a;
    NTSTATUS st;

    KeInitializeSpinLock(&g_loglock);
    KeInitializeSpinLock(&g_heldLock);
    KeInitializeEvent(&g_evTimer, NotificationEvent, FALSE);
    KeInitializeEvent(&g_evWork, NotificationEvent, FALSE);
    KeInitializeEvent(&g_evDpc, NotificationEvent, FALSE);
    KeInitializeEvent(&g_evQueue, NotificationEvent, FALSE);
    KcLog("DriverEntry", "built=1.%u", KC_MINOR);

    WDF_DRIVER_CONFIG_INIT(&cfg, EvtDeviceAdd);
    cfg.EvtDriverUnload = EvtDriverUnloadFn;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, DRV_CTX);
    a.EvtCleanupCallback = EvtDriverCleanup;
    a.EvtDestroyCallback = EvtDriverDestroy;
    st = WdfDriverCreate(drv, reg, &a, &cfg, &g_driver);
    ST("WdfDriverCreate", st);
    if (NT_SUCCESS(st)) {
        KcLog("WdfObjectGetTypedContext", "driver context=%s", NN(KcDrvCtx(g_driver)));
        TestDriver();
        TestObjects();
        TestMemoryStringLocks();
        TestRegistry();
    } else {
        KcSkip("driver.setup-groups");
    }
    KcLog("DriverEntry", "returning skips=%u", KcSkipCount());
    return st;
}
#endif
