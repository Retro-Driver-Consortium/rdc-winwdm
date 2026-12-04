/* Kernel names NT 3.1 and 3.5 lack that the RDC USB drivers import
 * (design record 0003): KeTickCount (3.1), callback objects (3.1, 3.5) and
 * ZwWaitForSingleObject (3.1). Each is resolved here only where the running
 * kernel does not export it (hexport.c: the kernel's own export first).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hrundown.h"

NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, POBJECT_HANDLE_INFORMATION information);

/* --------------------------------------------------------------- KeTickCount */

/* Drivers built with the Windows 2000 DDK read KeTickCount as a
 * KSYSTEM_TIME: the high part twice around the low part, until the two
 * high parts agree. NT 3.1 exports no such variable, so the host keeps one,
 * written in the order that makes that read consistent (High2Time, then
 * LowPart, then High1Time) from KeQueryTickCount, which NT 3.1 exports, by
 * a timer of its own; it lags the system's count by up to one period. */
static volatile KSYSTEM_TIME hostTickCount;
static KTIMER tickTimer;
static KDPC tickDpc;
typedef VOID (NTAPI *WH_QUERY_TICK)(PLARGE_INTEGER);
static WH_QUERY_TICK queryTick;

static void tickUpdate(void)
{
    LARGE_INTEGER now;
    queryTick(&now);
    hostTickCount.High2Time = now.HighPart;
    hostTickCount.LowPart = now.LowPart;
    hostTickCount.High1Time = now.HighPart;
}

static VOID NTAPI tickRun(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    LARGE_INTEGER due;
    (void)dpc; (void)context; (void)a1; (void)a2;
    tickUpdate();
    due.QuadPart = -WK_S64C(10) * 1000 * 10;  /* 10 ms */
    KeSetTimer(&tickTimer, due, &tickDpc);
}

void WhTickInit(void)
{
    if (WhSystemRoutine("KeTickCount")) return;
    queryTick = (WH_QUERY_TICK)WhSystemRoutine("KeQueryTickCount");
    if (!queryTick) { WhLog("host: neither KeTickCount nor KeQueryTickCount: no tick count for drivers\n"); return; }
    tickUpdate();
    KeInitializeTimer(&tickTimer);
    KeInitializeDpc(&tickDpc, tickRun, NULL);
    tickRun(&tickDpc, NULL, NULL, NULL);
    WhLog("host: KeTickCount kept by the host\n");
}

/* --------------------------------------------------------- callback objects */

typedef VOID (NTAPI *WH_CALLBACK_FUNCTION)(PVOID context, PVOID argument1, PVOID argument2);

/* Registrations, their running notifications and their rundown are the pure
 * code of hrundown.c over these primitives: one spin lock for every callback
 * object, records and events from nonpaged pool. An exception raised by a
 * routine and let out through ExNotifyCallback is not supported, as on
 * Windows: the notification's record would stay linked. */
typedef struct WH_CALLBACK {
    struct WH_CALLBACK *Next;
    WCHAR Name[64];                    /* empty for an unnamed object */
    BOOLEAN Multiple;
    WH_RD_LIST Registrations;
} WH_CALLBACK;

static WH_CALLBACK *callbacks;
static KSPIN_LOCK callbackLock;
static KIRQL callbackIrql;
static BOOLEAN callbackReady;

/* Once, from the host's DriverEntry before any driver runs (WhKernelInit). */
void WhCallbackInit(void)
{
    if (!callbackReady) { KeInitializeSpinLock(&callbackLock); callbackReady = TRUE; }
}

static void rdLock(void) { KIRQL old; KeAcquireSpinLock(&callbackLock, &old); callbackIrql = old; }
static void rdUnlock(void) { KeReleaseSpinLock(&callbackLock, callbackIrql); }
static void *rdAlloc(unsigned bytes) { return WhAlloc(NonPagedPool, bytes); }
static void rdFree(void *block) { WhFree(block); }

typedef PVOID (NTAPI *WH_CURRENT_THREAD)(VOID);
static void *rdThread(void)
{
    static WH_CURRENT_THREAD get;
    if (!get) get = (WH_CURRENT_THREAD)WhSystemRoutine("KeGetCurrentThread");
    return get ? get() : NULL;
}

static void *rdNewWaiter(void)
{
    PKEVENT e = WhAlloc(NonPagedPool, sizeof(*e));
    if (e) KeInitializeEvent(e, NotificationEvent, FALSE);
    return e;
}
static void rdWait(void *waiter) { KeWaitForSingleObject(waiter, Executive, KernelMode, FALSE, NULL); }
static void rdSignal(void *waiter) { KeSetEvent(waiter, IO_NO_INCREMENT, FALSE); }
static void rdInvoke(void *function, void *context, void *argument1, void *argument2)
{
    ((WH_CALLBACK_FUNCTION)function)(context, argument1, argument2);
}

static const WH_RD_OPS rdOps = {
    rdLock, rdUnlock, rdAlloc, rdFree, rdThread, rdNewWaiter, rdWait, rdSignal, rdFree, rdInvoke
};

static BOOLEAN sameName(PCWSTR a, PCUNICODE_STRING b)
{
    ULONG i, n = b->Length / sizeof(WCHAR);
    for (i = 0; i < n; ++i) {
        WCHAR x = a[i], y = b->Buffer[i];
        if (!x) return FALSE;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return FALSE;
    }
    return a[n] == 0;
}

/* Callback objects live as long as the host: the RDC drivers make named,
 * permanent ones as once-per-boot marks and dereference each pointer at
 * once, which the object header in front of each (WhObjectBody) absorbs. */
static WH_CALLBACK *findCallback(PCUNICODE_STRING name)
{
    WH_CALLBACK *c;
    if (!name || !name->Length) return NULL;
    for (c = callbacks; c; c = c->Next) if (c->Name[0] && sameName(c->Name, name)) return c;
    return NULL;
}

static NTSTATUS NTAPI exCreateCallback(PVOID *object, POBJECT_ATTRIBUTES attributes, BOOLEAN create, BOOLEAN multiple)
{
    PCUNICODE_STRING name = attributes ? attributes->ObjectName : NULL;
    WH_CALLBACK *c, *made;
    KIRQL old;
    *object = NULL;
    if (name && name->Length >= 63 * sizeof(WCHAR)) return STATUS_NAME_TOO_LONG;
    KeAcquireSpinLock(&callbackLock, &old);
    c = findCallback(name);
    KeReleaseSpinLock(&callbackLock, old);
    if (c) { *object = c; return STATUS_SUCCESS; }
    if (!create) return STATUS_OBJECT_NAME_NOT_FOUND;
    made = WhObjectBody(sizeof(*made));
    if (!made) return STATUS_INSUFFICIENT_RESOURCES;
    made->Multiple = multiple;
    if (name) { WhCopy(made->Name, name->Buffer, name->Length); made->Name[name->Length / sizeof(WCHAR)] = 0; }
    KeAcquireSpinLock(&callbackLock, &old);
    c = findCallback(name);
    if (!c) { made->Next = callbacks; callbacks = made; c = made; }
    KeReleaseSpinLock(&callbackLock, old);
    /* Two creators of one name at once: the second's body stays unused,
     * since freeing it would need its header taken apart too. */
    *object = c;
    return STATUS_SUCCESS;
}

static PVOID NTAPI exRegisterCallback(PVOID object, WH_CALLBACK_FUNCTION function, PVOID context)
{
    WH_CALLBACK *c = object;
    if (!c) return NULL;
    return WhRdRegister(&rdOps, &c->Registrations, c->Multiple, (void *)function, context);
}

/* The registration's list is found from the registration: every callback
 * object is searched for the one that holds it. Called by hrundown.c with
 * the callback lock held, in the same hold in which it marks the
 * registration gone. */
static WH_RD_LIST *ownerOf(void *cookie, const WH_RD_REG *reg)
{
    WH_CALLBACK *c;
    (void)cookie;
    for (c = callbacks; c; c = c->Next) if (WhRdHolds(&c->Registrations, reg)) return &c->Registrations;
    return NULL;
}

/* ExUnregisterCallback (PASSIVE_LEVEL, as the DDK has it): from another
 * thread it returns when no notification runs the routine any more; from
 * inside the routine, which Windows 2000 allows, it returns at once and the
 * routine is not called again (hrundown.c). A handle not registered, freed
 * already or being unregistered already, the caller's error as on Windows,
 * is refused and logged without being read. */
static VOID NTAPI exUnregisterCallback(PVOID handle)
{
    if (WhRdUnregister(&rdOps, ownerOf, NULL, handle) < 0)
        WhLog("host: ExUnregisterCallback of a handle not registered (unregistered twice?) refused\n");
}

static VOID NTAPI exNotifyCallback(PVOID object, PVOID argument1, PVOID argument2)
{
    WH_CALLBACK *c = object;
    unsigned skipped;
    if (!c) return;
    skipped = WhRdNotify(&rdOps, &c->Registrations, argument1, argument2);
    if (skipped) WhLog("host: callback notification: %u routine(s) skipped, no pool for their record\n", skipped);
}

/* ------------------------------------------------------ ZwWaitForSingleObject */

static NTSTATUS NTAPI zwWaitForSingleObject(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PVOID object;
    NTSTATUS status = ObReferenceObjectByHandle(handle, SYNCHRONIZE, NULL, KernelMode, &object, NULL);
    if (!NT_SUCCESS(status)) return status;
    status = KeWaitForSingleObject(object, Executive, KernelMode, alertable, timeout);
    ObDereferenceObject(object);
    return status;
}

#define E(name, fn) { name, (PVOID)(fn) }
const WH_EXPORT WhKernelFallback4[] = {
    E("KeTickCount", &hostTickCount),
    E("ExCreateCallback", exCreateCallback),
    E("ExRegisterCallback", exRegisterCallback),
    E("ExUnregisterCallback", exUnregisterCallback),
    E("ExNotifyCallback", exNotifyCallback),
    E("ZwWaitForSingleObject", zwWaitForSingleObject),
    { NULL, NULL }
};
