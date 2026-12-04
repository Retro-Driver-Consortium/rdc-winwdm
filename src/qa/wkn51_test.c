/* The Windows 2000 stub over fake NDIS 5.0 and real concurrent processors.
 * Design record 0044, section 5. Gates, rather than elapsed time, place a
 * surprise removal beside a running send and a halt beside a running event.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <assert.h>
#ifndef WK51_SOURCE
#define WK51_SOURCE "../ndis/wkn51.c"
#endif
#include WK51_SOURCE

static int checks, failures, allocations, registrations, deregistrations;
static int failFast;
static int profiles, surprises, halted, forwarded, completed, traffic, timerN;
static unsigned expectedProfile = 1;
static WORK_QUEUE_ITEM *queuedWork;
VOID ExQueueWorkItem(WORK_QUEUE_ITEM *work, int queue)
{ (void)queue; queuedWork = work; }
static int initializeFail, initializeShutdown, initializeDeregister, failPool, unloadCalled;
static unsigned attributes = WK51_SURPRISE_OK;
static WK51_CHARS registered;
static DRIVER_OBJECT object;
static DEVICE_OBJECT devices[2];
static int contexts[2], handles[2];
static pthread_mutex_t spin = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gateCond = PTHREAD_COND_INITIALIZER;
static int holdSend, sendInside, releaseSend, holdEvent, eventInside, releaseEvent;
static int highIrql, haltDeregister, legacyCalls, legacyAttributes;
static PVOID shutdownContext, shutdownHandler;
static int waiters, haltOnPnp, registrationFail;
static PDEVICE_OBJECT forwardedDevice;
static PIRP forwardedIrp;
static _Thread_local int locked;
static WKN_PACKET *nativeSubmitted, *nativeCompleted, *probePackets[8];
static unsigned probeCount, probeCancels, probeCompletions;
static ULONG probeStatus;
static PVOID probeBinding, probeId;
static int testSending, cancelInSend, returnResources, synchronousSend;
#define CHECK(x) do { __atomic_add_fetch(&checks, 1, __ATOMIC_RELAXED); if (!(x)) { __atomic_add_fetch(&failures, 1, __ATOMIC_RELAXED); printf("FAIL line %d: %s\n", __LINE__, #x); if (failFast) exit(1); } } while (0)
#include "wkn51packet_host.h"
static VOID callback(void) { assert(!locked); }
#ifdef WK51_ROUTE_9X
static unsigned preparedSendTraces, sendCompleteTraces, sendReturnTraces;
static void routeStatus(const char *step, ULONG value)
{
    callback();
    if (!strcmp(step, "prepared native send")) {
        CHECK(value == WK51_PENDING);
        ++preparedSendTraces;
    } else if (!strcmp(step, "send complete")) {
        ++sendCompleteTraces;
    } else {
        CHECK(!strcmp(step, "miniport send return"));
        ++sendReturnTraces;
    }
}
#endif
VOID KeInitializeSpinLock(KSPIN_LOCK *l) { *l = 0; }
VOID KeAcquireSpinLock(KSPIN_LOCK *l, KIRQL *old) { (void)l; assert(!locked && !highIrql); pthread_mutex_lock(&spin); locked = 1; *old = 0; }
VOID KeReleaseSpinLock(KSPIN_LOCK *l, KIRQL old) { (void)l; (void)old; assert(locked); locked = 0; pthread_mutex_unlock(&spin); }
VOID KeInitializeEvent(KEVENT *e, int type, BOOLEAN state) { (void)type; e->Signaled = state; pthread_mutex_init(&e->Mutex, NULL); pthread_cond_init(&e->Cond, NULL); }
LONG KeClearEvent(KEVENT *e) { pthread_mutex_lock(&e->Mutex); e->Signaled = 0; pthread_mutex_unlock(&e->Mutex); return 0; }
LONG KeSetEvent(KEVENT *e, int priority, BOOLEAN wait) { (void)priority; (void)wait; assert(!highIrql); pthread_mutex_lock(&e->Mutex); e->Signaled = 1; pthread_cond_broadcast(&e->Cond); pthread_mutex_unlock(&e->Mutex); return 0; }
NTSTATUS KeWaitForSingleObject(PVOID p, int reason, int mode, BOOLEAN alert, PVOID timeout)
{
    KEVENT *e = p; (void)reason; (void)mode; (void)alert; (void)timeout; callback();
    pthread_mutex_lock(&gate); ++waiters; pthread_cond_broadcast(&gateCond); pthread_mutex_unlock(&gate);
    pthread_mutex_lock(&e->Mutex); while (!e->Signaled) pthread_cond_wait(&e->Cond, &e->Mutex); pthread_mutex_unlock(&e->Mutex); return 0;
}
PVOID ExAllocatePoolWithTag(int type, size_t n, ULONG tag) { PVOID p; (void)type; (void)tag; if (failPool) return NULL; p = calloc(1, n); if (p) ++allocations; return p; }
VOID ExFreePool(PVOID p)
{
    if (p == image) CHECK(unloadCalled);
    --allocations; free(p);
}
ULONG DbgPrint(const char *fmt, ...) { (void)fmt; return 0; }
const WKPB_ENTRY Wk51SystemNdis[] = { { "SystemOnly", (PVOID)0x1234 } };
const unsigned long Wk51SystemNdisCount = 1;
#ifdef WK51_USBD
const WKPB_ENTRY Wk51SystemUsbd[] = { { "UsbOnly", (PVOID)0x2468 } };
const unsigned long Wk51SystemUsbdCount = 1;
#endif
#ifdef WK51_WDF
NTSTATUS WK51_API WdfVersionBind(PDRIVER_OBJECT driver, PUNICODE_STRING path, PVOID info, PVOID *globals)
{ (void)driver; (void)path; (void)info; (void)globals; return 0; }

NTSTATUS WK51_API WdfVersionUnbind(PUNICODE_STRING path, PVOID info, PVOID globals)
{ (void)path; (void)info; (void)globals; return 0; }

NTSTATUS WK51_API WdfVersionBindClass(PVOID bind, PVOID classBind, PVOID globals)
{ (void)bind; (void)classBind; (void)globals; return 0; }

NTSTATUS WK51_API WdfVersionUnbindClass(PVOID bind, PVOID classBind, PVOID globals)
{ (void)bind; (void)classBind; (void)globals; return 0; }

static void wdfBindCases(const WKPB_RESOLVER *r, unsigned n)
{
    /* PE32 with one .idata section and one name import. Its descriptor
     * uses the IAT as the lookup table, at RVA 1040h. */
    unsigned char file[0x400] = {
        [0] = 'M', [1] = 'Z', [0x3C] = 0x40, [0x40] = 'P', [0x41] = 'E',
        [0x44] = 0x4C, [0x45] = 1, [0x46] = 1, [0x54] = 0xE0,
        [0x58] = 0x0B, [0x59] = 1,                   /* PE32 */
        [0x69] = 0x10, [0x76] = 1,                    /* entry RVA and image base */
        [0x91] = 0x20, [0x95] = 2,                    /* image and header sizes */
        [0xB4] = 2, [0xC1] = 0x10, [0xC4] = 40,      /* directory count and imports */
        [0x138] = '.', [0x139] = 'i', [0x13A] = 'd',
        [0x13B] = 'a', [0x13C] = 't', [0x13D] = 'a',
        [0x141] = 2, [0x145] = 0x10, [0x149] = 2, [0x14D] = 2,
        [0x20C] = 0x50, [0x20D] = 0x10,               /* module name at RVA 1050h */
        [0x210] = 0x40, [0x211] = 0x10,               /* IAT at RVA 1040h */
        [0x240] = 0x60, [0x241] = 0x10                /* hint/name at RVA 1060h */
    };
    unsigned char mapped[0x2000];
    uint32_t iat;
    WKPB_RESULT result;

    strcpy((char *)file + 0x250, "WDFLDR.SYS");
    strcpy((char *)file + 0x262, "WdfVersionBind");
    CHECK(WkPbBind(file, sizeof(file), mapped, sizeof(mapped), 0x10000, r, n, &result) == WKPB_OK);
    memcpy(&iat, mapped + 0x1040, sizeof(iat));
    CHECK(iat == (uint32_t)(uintptr_t)WdfVersionBind);
    strcpy((char *)file + 0x262, "WdfVersionUnknown");
    CHECK(WkPbBind(file, sizeof(file), mapped, sizeof(mapped), 0x10000, r, n, &result) == WKPB_UNRESOLVED);
    CHECK(!strcmp(result.Module, "WDFLDR.SYS") && !strcmp(result.Name, "WdfVersionUnknown"));
}
#endif
static NTSTATUS systemDispatch(PDEVICE_OBJECT d, PIRP irp)
{
    callback(); forwardedDevice = d; forwardedIrp = irp; ++forwarded;
    if (haltOnPnp) {
        CHECK(surprises == haltOnPnp);
        registered.HaltHandler(&contexts[d == &devices[1]]);
    }
    return 77;
}
ULONG NdisMRegisterMiniport(PVOID h, WK51_CHARS *c, unsigned length)
{ callback(); (void)h; CHECK(c->MinorNdisVersion == 0); CHECK(length == WK51_CHARS50); registered = *c; object.MajorFunction[IRP_MJ_PNP] = systemDispatch; return registrationFail ? WK51_FAILURE : WK51_OK; }
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING u) { (void)u; return (PVOID)0x4321; }
VOID NdisMSetAttributes(PVOID h, PVOID c, BOOLEAN master, int type) { callback(); (void)h; (void)c; (void)type; ++legacyCalls; legacyAttributes = master; }
VOID NdisMSetAttributesEx(PVOID h, PVOID c, unsigned seconds, ULONG flags, int type) { callback(); (void)h; (void)c; (void)seconds; (void)flags; (void)type; }
VOID NdisMRegisterAdapterShutdownHandler(PVOID h, PVOID c, PVOID f) { callback(); (void)h; shutdownContext = c; shutdownHandler = f; ++registrations; }
VOID NdisMDeregisterAdapterShutdownHandler(PVOID h) { callback(); (void)h; ++deregistrations; }
VOID NdisMGetDeviceProperty(PVOID h, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo, PDEVICE_OBJECT *next, PVOID r, PVOID tr)
{ callback(); (void)pdo; (void)next; (void)r; (void)tr; *fdo = &devices[h == &handles[1]]; }
VOID NdisMInitializeTimer(WKN_MINIPORT_TIMER *t, PVOID h, PVOID f, PVOID c)
{ callback(); t->Dpc.DeferredRoutine = (PVOID)0x5678; t->Dpc.DeferredContext = (PVOID)0x9876; t->Miniport = h; t->MiniportTimerFunction = f; t->MiniportTimerContext = c; }
VOID NdisSetTimer(WKN_NDIS_TIMER *t, unsigned n) { callback(); (void)t; (void)n; ++timerN; }
VOID NdisSend(PULONG status, PVOID h, WKN_PACKET *p)
{ callback(); CHECK(h != NULL); nativeSubmitted = p;
  *status = synchronousSend ? registered.SendHandler(&contexts[0], p, 0) : WK51_PENDING; }
VOID NdisMSendComplete(PVOID h, WKN_PACKET *p, ULONG s)
{
    callback(); (void)h;
    if (testSending) { nativeCompleted = p; probeStatus = s; ++probeCompletions; }
    else { CHECK(s == WK51_FAILURE); ++completed; }
}
ULONG NdisAllocateMemoryWithTag(PVOID *p, unsigned n, ULONG tag) { *p = ExAllocatePoolWithTag(0, n, tag); return *p ? WK51_OK : WK51_RESOURCES; }
VOID NdisFreeMemory(PVOID p, unsigned n, unsigned flags) { (void)n; (void)flags; ExFreePool(p); }
LONG NdisInterlockedIncrement(PLONG p)
{
    LONG value = __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST);
    return (value > 0) - (value < 0);
}
VOID NdisQueryBufferSafe(PMDL m, PVOID *p, unsigned *n, unsigned priority)
{
    (void)priority;
    *p = m->Address;
    *n = *p ? m->ByteCount : 0;
}
VOID NdisQueryBuffer(PMDL m, PVOID *p, unsigned *n) { *p = m->Address; *n = m->ByteCount; }
void *Wk51NextBuffer(void *buffer) { return ((PMDL)buffer)->Next; }
#ifdef WK51_ROUTE_9X
PVOID WkN51NativeProbe(unsigned operation, PVOID lease, const char *symbol)
{
    if (operation == WK51_NATIVE_CLOSE) return NULL;
    CHECK(operation == WK51_NATIVE_FIND && lease == (PVOID)0x9123);
    if (!strcmp(symbol, "ndis.sys!SystemOnly")) return (PVOID)0x1234;
    if (!strcmp(symbol, "ndis.sys!NdisGetPoolFromPacket")) return (PVOID)0x1111;
    if (!strcmp(symbol, "ndis.sys!#1")) return (PVOID)0x1111;
    if (!strcmp(symbol, "ndis.sys!NativeImport")) return (PVOID)0x5678;
    if (!strcmp(symbol, "ntoskrnl.exe!NativeImport")) return (PVOID)0x9abc;
    if (!strcmp(symbol, "usbd.sys!#123")) return (PVOID)0x7f12;
    return NULL;
}
#endif
VOID NdisAllocateSpinLock(WKN_SPIN_LOCK *l) { (void)l; }
VOID NdisFreeSpinLock(WKN_SPIN_LOCK *l) { (void)l; }
static pthread_mutex_t poolLock = PTHREAD_MUTEX_INITIALIZER;
VOID NdisAcquireSpinLock(WKN_SPIN_LOCK *l) { (void)l; pthread_mutex_lock(&poolLock); }
VOID NdisReleaseSpinLock(WKN_SPIN_LOCK *l) { (void)l; pthread_mutex_unlock(&poolLock); }

static ULONG miniInitialize(PULONG error, unsigned *selected, unsigned *media, unsigned n, PVOID h, PVOID config)
{
    int index = h == &handles[1]; (void)error; (void)selected; (void)media; (void)n; (void)config; callback();
    CHECK(find(h, 1) != NULL); CHECK(find(h, 1)->State == INITIALIZING); CHECK(find(h, 1)->Calls == 1);
    Wk51Attributes(h, &contexts[index], 3, attributes, 0);
    CHECK(find(h, 1)->Context == &contexts[index]); CHECK(find(h, 1)->Attributes == attributes);
    if (initializeShutdown) { Wk51RegisterShutdown(h, &contexts[index], (PVOID)miniInitialize); CHECK(find(h, 1)->Shutdown); }
    if (initializeDeregister) { Wk51DeregisterShutdown(h); CHECK(!find(h, 1)->Shutdown); }
    return initializeFail ? WK51_FAILURE : WK51_OK;
}
static VOID miniHalt(PVOID c) { callback(); CHECK(!find(c, 0) || find(c, 0)->State == HALTING); if (haltDeregister) Wk51DeregisterShutdown(find(c, 0)->Handle); ++halted; }
static VOID miniVoid(PVOID c) { callback(); (void)c; ++traffic; }
static BOOLEAN miniHang(PVOID c) { miniVoid(c); return TRUE; }
static VOID miniIsr(PBOOLEAN r, PBOOLEAN q, PVOID c) { miniVoid(c); *r = *q = TRUE; }
static ULONG miniRequest(PVOID c, ULONG oid, PVOID b, unsigned n, unsigned *done, unsigned *needed)
{ (void)oid; (void)b; (void)n; (void)done; (void)needed; miniVoid(c); return WK51_OK; }
static ULONG miniReset(PBOOLEAN addressing, PVOID c) { (void)addressing; miniVoid(c); return WK51_OK; }
static ULONG miniReconfigure(PULONG e, PVOID c, PVOID config) { (void)e; (void)config; miniVoid(c); return WK51_OK; }
static ULONG miniSend(PVOID c, WKN_PACKET *p, unsigned flags)
{
    (void)flags;
    if (testSending) {
        PVOID *extension;
        callback();
        if (returnResources) {
            if (cancelInSend) cancelSend(probeBinding, probeId);
            return WK51_RESOURCES;
        }
        CHECK(p != nativeSubmitted);
        extension = (PVOID *)((PUCHAR)p + p->Private.NdisPacketOobOffset + sizeof(WKN_PACKET_OOB));
        CHECK(extension[8] && extension[8] == getCancel(p));
        probePackets[probeCount++] = p;
        if (cancelInSend) cancelSend(probeBinding, probeId);
        return WK51_PENDING;
    }
    miniVoid(c);
    pthread_mutex_lock(&gate);
    if (holdSend) { sendInside = 1; pthread_cond_broadcast(&gateCond); while (!releaseSend) pthread_cond_wait(&gateCond, &gate); }
    pthread_mutex_unlock(&gate); return WK51_OK;
}
static VOID miniSends(PVOID c, WKN_PACKET **p, unsigned n)
{
    if (!testSending) miniVoid(c);
    else {
        unsigned i;
        for (i = 0; i < n; ++i) packetStatus(p[i], miniSend(c, p[i], 0));
    }
}
static VOID miniReturn(PVOID c, WKN_PACKET *p) { (void)p; miniVoid(c); }
static ULONG miniTransfer(WKN_PACKET *p, unsigned *done, PVOID c, PVOID receive, unsigned offset, unsigned n)
{ (void)p; (void)done; (void)receive; (void)offset; (void)n; miniVoid(c); return WK51_OK; }
static VOID miniAllocated(PVOID c, PVOID va, PHYSICAL_ADDRESS *pa, ULONG n, PVOID context)
{ (void)va; (void)pa; (void)n; (void)context; miniVoid(c); }
static VOID miniCancel(PVOID c, PVOID id)
{
    unsigned i;
    callback();
    CHECK(testSending && c == &contexts[0]);
    ++probeCancels;
    for (i = 0; i < probeCount; ++i) {
        WKN_PACKET *p = probePackets[i];
        if (p && getCancel(p) == id) {
            probePackets[i] = NULL;
            routeSendComplete(&handles[0], p, WK51_ABORTED);
        }
    }
}
static VOID miniEvent(PVOID c, int event, PVOID buffer, ULONG length)
{
    callback(); CHECK(find(c, 0) != NULL);
    if (event == WK51_PROFILE) { CHECK(length == 4); CHECK(*(unsigned *)buffer == expectedProfile); ++profiles; }
    else {
        CHECK(event == WK51_SURPRISE); CHECK(!buffer && !length); CHECK(!holdSend || releaseSend);
        pthread_mutex_lock(&gate); ++surprises; eventInside = 1; pthread_cond_broadcast(&gateCond);
        while (holdEvent && !releaseEvent) pthread_cond_wait(&gateCond, &gate);
        pthread_mutex_unlock(&gate);
    }
}
static WK51_CHARS sample(void)
{
    WK51_CHARS c; memset(&c, 0, sizeof(c)); c.MajorNdisVersion = 5; c.MinorNdisVersion = 1;
    c.InitializeHandler = miniInitialize; c.HaltHandler = miniHalt; c.QueryInformationHandler = miniRequest;
    c.SetInformationHandler = miniRequest; c.ResetHandler = miniReset; c.SendHandler = miniSend;
    c.SendPacketsHandler = miniSends; c.CheckForHangHandler = miniHang;
    c.DisableInterruptHandler = miniVoid; c.EnableInterruptHandler = miniVoid; c.HandleInterruptHandler = miniVoid;
    c.ISRHandler = miniIsr; c.ReconfigureHandler = miniReconfigure; c.TransferDataHandler = miniTransfer;
    c.ReturnPacketHandler = miniReturn; c.AllocateCompleteHandler = miniAllocated;
    c.PnPEventNotifyHandler = miniEvent; c.CancelSendPacketsHandler = miniCancel; c.AdapterShutdownHandler = miniVoid;
    return c;
}
static VOID begin(WK51_CHARS *c)
{
    CHECK(!adapters); memset(&object, 0, sizeof(object)); Wk51Start(&object);
#ifdef WK51_ROUTE_9X
    nativeLease = (PVOID)0x9123;
#endif
    CHECK(Wk51Register(NULL, c, sizeof(*c)) == WK51_OK); Wk51WrapDriver(&object); Wk51WrapDriver(&object);
}
static VOID startAdapter(int i);
static VOID stopAdapter(int i);
static VOID powerCases(void)
{
    WK51_CHARS c = sample();
    unsigned before;
    begin(&c); startAdapter(0); startAdapter(1);
    before = profiles;
    powerChanged(NULL, (PVOID)(PO_CB_AC_STATUS + 1), NULL);
    CHECK(!queuedWork && profiles == (int)before);
    powerChanged(NULL, (PVOID)PO_CB_AC_STATUS, NULL);
    CHECK(queuedWork && profileQueued && profiles == (int)before);
    expectedProfile = 0;
    queuedWork->Routine(queuedWork->Context); queuedWork = NULL;
    CHECK(profiles == (int)before + 2 && !profileQueued);
    powerChanged(NULL, (PVOID)PO_CB_AC_STATUS, (PVOID)1);
    CHECK(queuedWork && profileQueued);
    expectedProfile = 1;
    queuedWork->Routine(queuedWork->Context); queuedWork = NULL;
    CHECK(profiles == (int)before + 4);
#ifdef WK51_ROUTE_9X
    {
        IRP irp = { { IRP_MN_QUERY_REMOVE_DEVICE } };
        before = surprises;
        CHECK(object.MajorFunction[IRP_MJ_PNP](&devices[0], &irp) == 77);
        irp.Stack.MinorFunction = IRP_MN_REMOVE_DEVICE;
        CHECK(object.MajorFunction[IRP_MJ_PNP](&devices[0], &irp) == 77);
        stopAdapter(0);
        CHECK(surprises == (int)before);
        /* Native halt without a preceding orderly signal or PnP dispatch. */
        stopAdapter(1);
        CHECK(surprises == (int)before + 1);
    }
#else
    stopAdapter(0); stopAdapter(1);
#endif
}
static VOID startAdapter(int i)
{ ULONG e; unsigned selected, medium; CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[i], NULL) == WK51_OK); }
static VOID stopAdapter(int i) { registered.HaltHandler(&contexts[i]); }
static VOID surpriseAdapter(int i)
{ IRP irp = { { IRP_MN_SURPRISE_REMOVAL } }; CHECK(object.MajorFunction[IRP_MJ_PNP](&devices[i], &irp) == 77); }
static VOID *sendThread(PVOID unused) { (void)unused; registered.SendHandler(&contexts[0], NULL, 0); return NULL; }
static VOID *pnpThread(PVOID unused) { (void)unused; surpriseAdapter(0); return NULL; }
static VOID *haltThread(PVOID unused) { (void)unused; stopAdapter(0); return NULL; }
static VOID waitGate(int *flag) { pthread_mutex_lock(&gate); while (!*flag) pthread_cond_wait(&gateCond, &gate); pthread_mutex_unlock(&gate); }
static VOID releaseGate(int *flag) { pthread_mutex_lock(&gate); *flag = 1; pthread_cond_broadcast(&gateCond); pthread_mutex_unlock(&gate); }

static VOID registrationCases(void)
{
    WK51_CHARS c = sample();
    puts("registration_versions_slots_and_connection_oriented_refusal"); begin(&c);
#define WRAPPED(f) CHECK(registered.f && registered.f != c.f)
    WRAPPED(CheckForHangHandler); WRAPPED(DisableInterruptHandler); WRAPPED(EnableInterruptHandler); WRAPPED(HaltHandler);
    WRAPPED(HandleInterruptHandler); WRAPPED(InitializeHandler); WRAPPED(ISRHandler); WRAPPED(QueryInformationHandler);
    WRAPPED(ReconfigureHandler); WRAPPED(ResetHandler); WRAPPED(SendHandler); WRAPPED(SetInformationHandler);
    WRAPPED(TransferDataHandler); WRAPPED(ReturnPacketHandler); WRAPPED(SendPacketsHandler); WRAPPED(AllocateCompleteHandler);
#undef WRAPPED
    CHECK(Wk51Register(NULL, &c, sizeof(c) - 1) == WK51_BAD_CHARS);
    c.MinorNdisVersion = 2; CHECK(Wk51Register(NULL, &c, sizeof(c)) == WK51_BAD_VERSION); c = sample();
    c.MajorNdisVersion = 4; CHECK(Wk51Register(NULL, &c, sizeof(c)) == WK51_BAD_VERSION); c = sample();
#define REFUSE_CO(f) c.f = (PVOID)1; CHECK(Wk51Register(NULL, &c, sizeof(c)) == WK51_BAD_CHARS); c = sample()
    REFUSE_CO(CoCreateVcHandler); REFUSE_CO(CoDeleteVcHandler); REFUSE_CO(CoActivateVcHandler);
    REFUSE_CO(CoDeactivateVcHandler); REFUSE_CO(CoSendPacketsHandler); REFUSE_CO(CoRequestHandler);
#undef REFUSE_CO
    c.SendPacketsHandler = NULL; c.CheckForHangHandler = NULL; c.DisableInterruptHandler = NULL; c.EnableInterruptHandler = NULL;
    c.HandleInterruptHandler = NULL; c.ISRHandler = NULL; c.ReconfigureHandler = NULL; c.TransferDataHandler = NULL;
    c.ReturnPacketHandler = NULL; c.AllocateCompleteHandler = NULL;
    begin(&c); CHECK(registered.SendHandler && !registered.SendPacketsHandler); CHECK(!registered.CheckForHangHandler && !registered.ISRHandler);
    CHECK(!registered.DisableInterruptHandler && !registered.EnableInterruptHandler && !registered.HandleInterruptHandler);
    CHECK(!registered.ReconfigureHandler && !registered.TransferDataHandler && !registered.ReturnPacketHandler && !registered.AllocateCompleteHandler);
    c.SendHandler = NULL; c.SendPacketsHandler = miniSends; begin(&c); CHECK(!registered.SendHandler && registered.SendPacketsHandler);
    c.MinorNdisVersion = 0; begin(&c); CHECK(!chars.PnPEventNotifyHandler && !chars.AdapterShutdownHandler && !chars.CancelSendPacketsHandler);
    CHECK(Wk51Register(NULL, &c, (unsigned)WK51_CHARS50 - 1) == WK51_BAD_CHARS);
}
static VOID lifecycleCases(void)
{
    WK51_CHARS c = sample(); ULONG e; unsigned selected, medium; int before, reg, dereg;
    puts("initialize_failure_shutdown_pair_two_adapters_and_restart"); begin(&c);
    before = profiles; initializeShutdown = 1; initializeFail = 1; reg = registrations; dereg = deregistrations;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_FAILURE);
    CHECK(!adapters && profiles == before); CHECK(registrations == reg + 1 && deregistrations == dereg + 1);
    initializeDeregister = 1;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_FAILURE); CHECK(!adapters);
    initializeFail = 0; initializeShutdown = initializeDeregister = 0; reg = registrations; dereg = deregistrations;
    startAdapter(0); startAdapter(1); CHECK(profiles == before + 2); CHECK(adapters && adapters->Next); CHECK(registrations == reg + 2);
    CHECK(shutdownHandler == (PVOID)shutdown51 && shutdownContext == adapters);
    highIrql = 1; ((VOID (*)(PVOID))shutdownHandler)(shutdownContext); highIrql = 0;
    stopAdapter(0); CHECK(adapters && !adapters->Next); stopAdapter(1); CHECK(!adapters && deregistrations == dereg + 2);
    startAdapter(0); CHECK(profiles == before + 3); stopAdapter(0);
    initializeShutdown = 1; reg = registrations; startAdapter(0); CHECK(registrations == reg + 1); stopAdapter(0); initializeShutdown = 0;
    dereg = deregistrations; haltDeregister = 1; startAdapter(0); stopAdapter(0); haltDeregister = 0; CHECK(deregistrations == dereg + 1);
    c.AdapterShutdownHandler = NULL; begin(&c); reg = registrations; startAdapter(0); CHECK(registrations == reg); stopAdapter(0);
    failPool = 1; CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_RESOURCES); failPool = 0; CHECK(!adapters);
}
static VOID removalCases(void)
{
    WK51_CHARS c = sample(); int before, f; IRP other = { { 0 } };
    typedef struct { WKN_PACKET Packet; WKN_PACKET_OOB Oob; } TEST_PACKET;
    TEST_PACKET packet;
    WKN_PACKET *packets[1]; BOOLEAN b; unsigned done, needed;
    memset(&packet, 0, sizeof(packet)); packet.Packet.Private.NdisPacketOobOffset = (USHORT)offsetof(TEST_PACKET, Oob); packets[0] = &packet.Packet;
    puts("surprise_once_other_irps_no_attribute_and_removing_answers"); begin(&c); startAdapter(0); before = surprises;
    surpriseAdapter(0); surpriseAdapter(0); CHECK(surprises == before + 1); f = forwarded;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&devices[0], &other) == 77); CHECK(forwarded == f + 1); CHECK(forwardedDevice == &devices[0] && forwardedIrp == &other);
    before = traffic; CHECK(registered.SendHandler(&contexts[0], packets[0], 0) == WK51_FAILURE);
    registered.SendPacketsHandler(&contexts[0], packets, 1); CHECK((ULONG)packet.Oob.Status == WK51_FAILURE);
    CHECK(registered.QueryInformationHandler(&contexts[0], 0, NULL, 0, &done, &needed) == WK51_FAILURE);
    CHECK(registered.SetInformationHandler(&contexts[0], 0, NULL, 0, &done, &needed) == WK51_FAILURE);
    CHECK(registered.ResetHandler(&b, &contexts[0]) == WK51_FAILURE); CHECK(!registered.CheckForHangHandler(&contexts[0])); CHECK(traffic == before);
    registered.ReturnPacketHandler(&contexts[0], packets[0]); CHECK(registered.TransferDataHandler(packets[0], &done, &contexts[0], NULL, 0, 0) == WK51_OK); CHECK(traffic == before + 2);
    before = traffic; registered.HandleInterruptHandler(&contexts[0]);
    registered.AllocateCompleteHandler(&contexts[0], NULL, NULL, 0, NULL);
    CHECK(registered.ReconfigureHandler(NULL, &contexts[0], NULL) == WK51_FAILURE); CHECK(traffic == before + 2);
    adapters->State = HALTING; before = traffic;
    registered.ReturnPacketHandler(&contexts[0], packets[0]);
    CHECK(registered.TransferDataHandler(packets[0], &done, &contexts[0], NULL, 0, 0) == WK51_OK); CHECK(traffic == before + 2);
    stopAdapter(0); attributes = 0; startAdapter(0); before = surprises; surpriseAdapter(0); CHECK(surprises == before); stopAdapter(0);
    attributes = WK51_SURPRISE_OK | WK51_DESERIALIZE; startAdapter(0); surpriseAdapter(0); before = completed;
    attributes = WK51_SURPRISE_OK; startAdapter(1); surpriseAdapter(1);
    CHECK(registered.SendHandler(&contexts[1], packets[0], 0) == WK51_FAILURE);
    registered.SendPacketsHandler(&contexts[1], packets, 1); CHECK(completed == before);
    CHECK(registered.SendHandler(&contexts[0], packets[0], 0) == WK51_PENDING); registered.SendPacketsHandler(&contexts[0], packets, 1); CHECK(completed == before + 2);
    stopAdapter(1); adapters->State = HALTING;
    CHECK(registered.SendHandler(&contexts[0], packets[0], 0) == WK51_PENDING); registered.SendPacketsHandler(&contexts[0], packets, 1);
    CHECK(completed == before + 4); stopAdapter(0);
    /* No adapter entry: a miniport context is not a completion handle. */
    CHECK(!adapters); before = completed;
    CHECK(registered.SendHandler(&contexts[0], packets[0], 0) == WK51_FAILURE); registered.SendPacketsHandler(&contexts[0], packets, 1);
    CHECK(completed == before); attributes = WK51_SURPRISE_OK;
}
static VOID concurrentCases(void)
{
    pthread_t sender, remover, halter; WK51_CHARS c = sample(); int before, told; BOOLEAN b; unsigned done, needed;
    puts("concurrent_send_surprise_admission_and_halt_waits_for_event"); begin(&c); startAdapter(0);
    holdSend = 1; sendInside = releaseSend = waiters = 0; before = surprises;
    pthread_create(&sender, NULL, sendThread, NULL); waitGate(&sendInside);
    holdEvent = 1; eventInside = releaseEvent = 0;
    pthread_create(&remover, NULL, pnpThread, NULL); waitGate(&waiters);
    CHECK(surprises == before); CHECK(registered.SendHandler(&contexts[0], NULL, 0) == WK51_FAILURE);
    CHECK(registered.QueryInformationHandler(&contexts[0], 0, NULL, 0, &done, &needed) == WK51_FAILURE);
    CHECK(registered.SetInformationHandler(&contexts[0], 0, NULL, 0, &done, &needed) == WK51_FAILURE);
    CHECK(registered.ResetHandler(&b, &contexts[0]) == WK51_FAILURE); CHECK(!registered.CheckForHangHandler(&contexts[0]));
    CHECK(registered.ReconfigureHandler(NULL, &contexts[0], NULL) == WK51_FAILURE);
    releaseGate(&releaseSend); pthread_join(sender, NULL); waitGate(&eventInside);
    before = halted; waiters = 0; pthread_create(&halter, NULL, haltThread, NULL); waitGate(&waiters); CHECK(halted == before);
    told = surprises; surpriseAdapter(0); CHECK(surprises == told); releaseGate(&releaseEvent);
    pthread_join(remover, NULL); pthread_join(halter, NULL); CHECK(halted == before + 1 && !adapters); holdSend = holdEvent = 0;
}

static VOID forwardingCases(void)
{
    WK51_CHARS c = sample(), saved;
    BOOLEAN b; unsigned done = 0, needed = 0; int before;
    puts("live_handlers_shutdown_reference_pnp_order_and_registration_rollback");
    begin(&c); startAdapter(0); before = traffic;
    highIrql = 1; registered.DisableInterruptHandler(&contexts[0]); registered.EnableInterruptHandler(&contexts[0]);
    registered.ISRHandler(&b, &b, &contexts[0]); highIrql = 0; CHECK(b);
    registered.HandleInterruptHandler(&contexts[0]);
    CHECK(registered.CheckForHangHandler(&contexts[0]));
    CHECK(registered.QueryInformationHandler(&contexts[0], 0, NULL, 0, &done, &needed) == WK51_OK);
    CHECK(registered.SetInformationHandler(&contexts[0], 0, NULL, 0, &done, &needed) == WK51_OK);
    CHECK(registered.ResetHandler(&b, &contexts[0]) == WK51_OK);
    CHECK(registered.ReconfigureHandler(NULL, &contexts[0], NULL) == WK51_OK);
    registered.AllocateCompleteHandler(&contexts[0], NULL, NULL, 0, NULL);
    CHECK(registered.SendHandler(&contexts[0], NULL, 0) == WK51_OK);
    registered.SendPacketsHandler(&contexts[0], NULL, 0);
    CHECK(traffic == before + 12);
    shutdown51(adapters); CHECK(traffic == before + 13); CHECK(!adapters->Refs && !adapters->Calls);
    haltOnPnp = surprises + 1; surpriseAdapter(0); haltOnPnp = 0; CHECK(!adapters);
    before = halted; registered.HaltHandler(&contexts[0]); CHECK(halted == before + 1);
    saved = chars; registrationFail = 1;
    c.PnPEventNotifyHandler = NULL;
    CHECK(Wk51Register(NULL, &c, sizeof(c)) == WK51_FAILURE);
    CHECK(!memcmp(&chars, &saved, sizeof(chars))); registrationFail = 0;
    memset(&object, 0, sizeof(object)); Wk51Start(&object); Wk51WrapDriver(&object);
    CHECK(!object.MajorFunction[IRP_MJ_PNP] && !systemPnp && !object.DriverUnload);
    object.MajorFunction[IRP_MJ_PNP] = systemDispatch; Wk51Start(&object); Wk51WrapDriver(&object);
    CHECK(object.MajorFunction[IRP_MJ_PNP] == systemDispatch && !systemPnp && !object.DriverUnload);
    CHECK(Wk51Register(NULL, NULL, sizeof(c)) == WK51_BAD_CHARS);
}

static VOID timerCases(void)
{
    WKN_MINIPORT_TIMER m; WKN_NDIS_TIMER n; WK51_CHARS c = sample(); PVOID routine;
    puts("timer_dpc_classification_and_context_without_replacing_routine"); begin(&c); memset(&m, 0, sizeof(m)); memset(&n, 0, sizeof(n));
    n.Dpc.DeferredRoutine = (PVOID)0x1111; Wk51SetTimerEx(&n, 1, &n); CHECK(n.Dpc.DeferredContext == &n && timerN == 1);
    Wk51InitializeTimer(&m, &handles[0], (PVOID)miniVoid, &m); routine = m.Dpc.DeferredRoutine;
    Wk51SetTimerEx((WKN_NDIS_TIMER *)&m, 2, &n); CHECK(m.MiniportTimerContext == &n && timerN == 2);
    CHECK(m.Dpc.DeferredRoutine == routine && m.Dpc.DeferredContext == (PVOID)0x9876);
    Wk51SetTimerEx(&n, 3, &m); CHECK(n.Dpc.DeferredContext == &m && n.Dpc.DeferredRoutine == (PVOID)0x1111);
}
static VOID resolverAndAttributesCases(void)
{
    struct { WKPB_RESOLVER entries[WK51_RESOLVER_CAP]; unsigned guard; } storage;
    WKPB_RESOLVER *r = storage.entries;
    unsigned n, kernel; WK51_CHARS c = sample(); int before;
    puts("resolver_order_entry_bounds_legacy_attributes_and_calls_only_wait"); begin(&c);
    storage.guard = 0x12345678;
    n = Wk51Resolvers(r);
    CHECK(n <= WK51_RESOLVER_CAP && storage.guard == 0x12345678);
#ifdef WK51_ROUTE_9X
    CHECK(n == 3); kernel = 1;
    CHECK(r[kernel].Callback(NULL, "ndis.sys", "SystemOnly", 0) == (PVOID)0x1234);
    CHECK(!r[kernel].Callback(NULL, "NDIS.SYS", NULL, 1));
    CHECK(!tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisGetPoolFromPacket"));
    CHECK(!r[kernel].Callback(NULL, "NDIS.SYS", "NdisGetPoolFromPacket", 0));
    CHECK(r[kernel].Callback(NULL, "Usbd.Sys", NULL, 123) == (PVOID)0x7f12);
    CHECK(r[kernel].Callback(NULL, "NDIS.SYS", "NativeImport", 0) == (PVOID)0x5678);
    CHECK(r[kernel].Callback(NULL, "ntoskrnl.exe", "NativeImport", 0) == (PVOID)0x9abc);
    CHECK(!r[kernel].Callback(NULL, "hal.dll", "NativeImport", 0));
#elif defined(WK51_USBD)
#ifdef WK51_WDF
    CHECK(n == 6); kernel = 4;
    CHECK(r[3].Table == Wk51SystemWdf && r[3].Count == 4 && !strcmp(r[3].Module, "wdfldr.sys"));
    wdfBindCases(r, n);
#else
    CHECK(n == 5); kernel = 3;
#endif
    CHECK(r[2].Table == Wk51SystemUsbd && r[2].Count == Wk51SystemUsbdCount && !strcmp(r[2].Module, "usbd.sys"));
#else
    CHECK(n == 4); kernel = 2;
#endif
    CHECK(r[0].Table == Wk51Overrides && r[0].Count == Wk51OverrideCount && !strcmp(r[0].Module, "ndis.sys"));
#ifndef WK51_ROUTE_9X
    CHECK(r[1].Table == Wk51SystemNdis && r[1].Count == Wk51SystemNdisCount);
#endif
    CHECK(r[kernel].Callback == nativeAddress && !r[kernel].Table && !r[kernel].Module);
    CHECK(r[kernel + 1].Table == Wk51Supplement && r[kernel + 1].Count == Wk51SupplementCount);
#ifndef WK51_ROUTE_9X
    {
        WKN_PACKET packet;
        PVOID (WK51_API *queryPool)(WKN_PACKET *);
        memset(&packet, 0, sizeof(packet)); packet.Private.Pool = &packet;
        queryPool = (PVOID (WK51_API *)(WKN_PACKET *))tableAddress(
            r[kernel + 1].Table, r[kernel + 1].Count, "NdisGetPoolFromPacket");
        CHECK(queryPool && queryPool(&packet) == &packet);
    }
#endif
    CHECK(!validEntry(0, 4096) && !validEntry(4096, 4096) && !validEntry(4097, 4096) && validEntry(4095, 4096));
    CHECK(tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisMSetAttributes") == (PVOID)Wk51AttributesLegacy);
    startAdapter(0); before = legacyCalls;
    Wk51AttributesLegacy(&handles[0], &contexts[0], TRUE, 0);
    CHECK(legacyCalls == before + 1 && legacyAttributes && adapters->Attributes == 8 && adapters->Context == &contexts[0]);
    Wk51AttributesLegacy(&handles[0], &contexts[0], FALSE, 0); CHECK(!adapters->Attributes);
    adapters->State = HALTING; Wk51Attributes(&handles[0], &contexts[0], 0, WK51_SURPRISE_OK, 0);
    CHECK(adapters->Attributes == WK51_SURPRISE_OK);
    { WKN_MINIPORT_TIMER t; Wk51InitializeTimer(&t, &handles[0], (PVOID)miniVoid, &contexts[0]);
      before = traffic; ((VOID (*)(PVOID))t.MiniportTimerFunction)(t.MiniportTimerContext); CHECK(traffic == before + 1); }
    adapters->State = LIVE; adapters->Refs = 1; before = surprises;
    surpriseAdapter(0); CHECK(surprises == before + 1 && adapters->Refs == 1);
    adapters->Refs = 0; stopAdapter(0);
}
#ifdef WK51_ROUTE_9X
static VOID registryPathCases(void)
{
    const char samplePath[] = "\\REGISTRY\\Machine\\SYSTEM\\CurrentControlSet\\Services\\Class\\Net\\0001";
    WCHAR path[sizeof(samplePath)];
    UNICODE_STRING key = { sizeof(path) - sizeof(*path), sizeof(path), path };
    unsigned i;
    WCHAR canonical[80];
    const unsigned starts[] = { 0, 1, 17, 18 };
    for (i = 0; i < sizeof(samplePath); ++i) path[i] = samplePath[i];
    for (i = 0; i < sizeof(starts) / sizeof(starts[0]); ++i) {
        unsigned start = starts[i];
        UNICODE_STRING relative = { key.Length - start * sizeof(WCHAR), key.Length, path + start };
        CHECK(netInstance(&relative, canonical));
        CHECK(canonical[0] == 92 && canonical[18] == 'S' && canonical[sizeof(samplePath) - 2] == '1');
    }
    i = sizeof(samplePath);
    key.Length -= sizeof(*path); CHECK(!netInstance(&key, canonical)); key.Length += sizeof(*path);
    path[i - 2] = 'x'; CHECK(!netInstance(&key, canonical)); path[i - 2] = '9';
    path[1] = 'x'; CHECK(!netInstance(&key, canonical));
    CHECK(!netInstance(NULL, canonical));
    {
        WCHAR alias[] = { 'W', 'K', 'W', 'L', 'T', 'E', '~', '1', '.', 'S', 'Y', 'S', 0 };
        char name[13];
        i = sizeof(alias) / sizeof(*alias);
        CHECK(companionAlias(alias, i, name) && !strcmp(name, "WKWLTE~1.SYS"));
        CHECK(!companionAlias(alias, i - 1, name));
        alias[0] = '/';
        CHECK(!companionAlias(alias, i, name));
        alias[0] = 0x198;
        CHECK(!companionAlias(alias, i, name));
    }
    {
        const WCHAR alias[] = { 'W','K','W','L','T','E','~','1','.','S','Y','S',0 };
        union {
            KEY_VALUE_PARTIAL_INFORMATION Value;
            UCHAR Bytes[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(alias) + 1];
        } result;
        ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
        ULONG returned = header + sizeof(alias);
        char name[24] = "WKWLTEST.SYS.W51.SYS";
        CHECK(selectCompanionAlias(STATUS_OBJECT_NAME_NOT_FOUND, NULL, 0, 0, name));
        CHECK(!strcmp(name, "WKWLTEST.SYS.W51.SYS"));
        CHECK(!selectCompanionAlias((NTSTATUS)WK51_FAILURE, NULL, 0, 0, name));
        result.Value.Type = REG_SZ;
        result.Value.DataLength = sizeof(alias);
        memcpy(result.Bytes + header, alias, sizeof(alias));
        CHECK(selectCompanionAlias(STATUS_SUCCESS, &result.Value, returned, sizeof(result), name));
        CHECK(!strcmp(name, "WKWLTE~1.SYS"));
        CHECK(!selectCompanionAlias(STATUS_SUCCESS, &result.Value, returned, returned - 1, name));
        CHECK(!selectCompanionAlias(STATUS_SUCCESS, &result.Value, header - 1, sizeof(result), name));
        CHECK(!selectCompanionAlias(STATUS_SUCCESS, &result.Value, returned - 1, sizeof(result), name));
        result.Value.DataLength = sizeof(alias) + 1;
        CHECK(!selectCompanionAlias(STATUS_SUCCESS, &result.Value, returned + 1, sizeof(result), name));
        result.Value.DataLength = sizeof(alias);
        result.Value.Type = REG_DWORD;
        CHECK(!selectCompanionAlias(STATUS_SUCCESS, &result.Value, returned, sizeof(result), name));
        result.Value.Type = REG_SZ;
        result.Bytes[returned - sizeof(WCHAR)] = 'x';
        CHECK(!selectCompanionAlias(STATUS_SUCCESS, &result.Value, returned, sizeof(result), name));
    }
    {
        static const char expected[] = "\\DosDevices\\D:\\WIN98\\SYSTEM\\N.SYS";
        const WCHAR leaf[] = { 'N', '.', 'S', 'Y', 'S', 0 };
        CHECK(dosSystemPath(canonical, 80, "D:\\WIN98", leaf, 6));
        for (i = 0; i < sizeof(expected); ++i) CHECK(canonical[i] == expected[i]);
        CHECK(dosSystemPath(canonical, 80, "D:\\WIN98\\", leaf, 6));
        for (i = 0; i < sizeof(expected); ++i) CHECK(canonical[i] == expected[i]);
        CHECK(!dosSystemPath(canonical, 18, "D:\\WIN98", leaf, 6));
    }
}
#endif
static VOID fakeUnload(PDRIVER_OBJECT d) { (void)d; CHECK(image != NULL); unloadCalled = 1; }
static VOID supplementCases(void)
{
    PVOID pool, p, q; WK51_CHARS c = sample(); unsigned char bytes[16], target[16]; unsigned done, length, total; PVOID va; PMDL first;
    MDL source = { NULL, sizeof(bytes), bytes }, dest = { NULL, sizeof(target), target };
    WKN_PACKET sp, dp; WCHAR name[] = { 'S','y','s','t','e','m','O','n','l','y' }; UNICODE_STRING u = { sizeof(name), sizeof(name), name };
    WCHAR dmaName[] = { 'N','d','i','s','M','G','e','t','D','m','a','A','l','i','g','n','m','e','n','t' };
    UNICODE_STRING dma = { sizeof(dmaName), sizeof(dmaName), dmaName };
    WCHAR versionName[] = { 'N','d','i','s','G','e','t','V','e','r','s','i','o','n' };
    UNICODE_STRING ver = { sizeof(versionName), sizeof(versionName), versionName };
    ULONG (WK51_API *queryAlignment)(PVOID);
    ULONG (WK51_API *queryVersion)(VOID);
    puts("supplement_pool_cancel_packet_safe_copy_lookup_and_unload_order"); begin(&c);
    queryAlignment = (ULONG (WK51_API *)(PVOID))routineAddress(&dma);
    CHECK(queryAlignment && queryAlignment(&handles[0]) == 1);
    pool = createPool(32, 0, 1, NULL); CHECK(pool); p = allocateBlock(pool); CHECK(p); freeBlock(p); q = allocateBlock(pool); CHECK(q == p); freeBlock(q); destroyPool(pool); CHECK(!pools);
    CHECK(!createPool(1, 0, 1, NULL)); CHECK(partialId() && version() == 0x50000 && alignment() == 64);
    queryVersion = (ULONG (WK51_API *)(VOID))routineAddress(&ver);
    CHECK(queryVersion && queryVersion() == 0x50000);
    CHECK(tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisGetVersion") == (PVOID)queryVersion);
    CHECK(!tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisDeregisterTdiCallBack"));
    CHECK(!tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisDeregisterTdiCallBack"));
    CHECK(!reportEnabled(4, REG_DWORD, 4, 0) && !reportEnabled(4, REG_DWORD, 4, 2));
    CHECK(!reportEnabled(4, REG_DWORD, 2, 1) && !reportEnabled(4, REG_DWORD + 1, 4, 1));
    CHECK(!reportEnabled(3, REG_DWORD, 4, 1));
    reportVersion = reportEnabled(4, REG_DWORD, 4, 1);
    CHECK(queryVersion() == 0x50001 && version() == 0x50001);
    memset(&sp, 0, sizeof(sp)); memset(&dp, 0, sizeof(dp)); sp.Private.Head = &source; dp.Private.Head = &dest;
    memset(bytes, 0x55, sizeof(bytes)); memset(target, 0, sizeof(target)); copyPackets(&dp, 2, 10, &sp, 3, &done, 0); CHECK(done == 10 && target[2] == 0x55 && !target[12]);
    firstBuffer(&sp, &first, &va, &length, &total, 0); CHECK(first == &source && va == bytes && length == 16 && total == 16);
    dest.Address = NULL; copyPackets(&dp, 0, 5, &sp, 0, &done, 0); CHECK(!done);
    firstBuffer(&dp, &first, &va, &length, &total, 0);
    CHECK(first == &dest && !va && length == 16 && total == 16);
    setCancel(&sp, (PVOID)1); CHECK(!getCancel(&sp)); CHECK(routineAddress(&u) == (PVOID)0x1234);
    object.DriverUnload = fakeUnload; image = ExAllocatePoolWithTag(0, 16, 0); Wk51WrapDriver(&object); object.DriverUnload(&object); CHECK(unloadCalled && !image);
    Wk51Start(&object);
    CHECK(queryVersion() == 0x50000);
}
static VOID cancellationCases(void)
{
    /* The native slot carries unrelated state and must survive the probe. */
    WK51_SHADOW native[6];
    WKN_PACKET *protocol[6], *packet;
    PVOID bindingA = (PVOID)0x1000, bindingB = (PVOID)0x2000;
    PVOID idX = (PVOID)0x10, idY = (PVOID)0x20;
    ULONG status;
    unsigned i;
    WK51_CHARS c = sample();
    puts("binding_cancel_inline_slots_queued_sends_batch_retry_and_completion");
    begin(&c); startAdapter(0); testSending = 1;
    memset(native, 0, sizeof(native));
    for (i = 0; i < 6; ++i) {
        native[i].Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
        native[i].Extension[8] = (PVOID)0xdead;
    }
    for (i = 0; i < 5; ++i) {
        PVOID binding = i == 3 ? bindingB : bindingA;
        PVOID id = i == 2 ? idY : idX;
        protocol[i] = prepareSend(binding, &native[i].Packet);
        CHECK(protocol[i] && protocol[i] != &native[i].Packet);
        CHECK(!prepareSend(binding, &native[i].Packet));
        if (i == 2) setCancel(protocol[i], id);
        else ((PVOID *)((PUCHAR)protocol[i] + protocol[i]->Private.NdisPacketOobOffset + sizeof(WKN_PACKET_OOB)))[8] = id;
        CHECK(getCancel(protocol[i]) == id && !getCancel(&native[i].Packet));
        setCancel(&native[i].Packet, (PVOID)0xbad);
        if (i == 3) { routeSend(&status, bindingA, protocol[i]); CHECK(status == WK51_FAILURE); }
        routeSend(&status, binding, protocol[i]);
        CHECK(status == WK51_PENDING && nativeSubmitted == &native[i].Packet);
        if (i == 4) break;
        if (i == 2) {
            packet = nativeSubmitted;
            returnResources = 1; registered.SendPacketsHandler(&contexts[0], &packet, 1); returnResources = 0;
            CHECK(native[i].Oob.Status == (LONG)WK51_RESOURCES && packet == nativeSubmitted);
            registered.SendPacketsHandler(&contexts[0], &packet, 1);
            CHECK(native[i].Oob.Status == (LONG)WK51_PENDING && packet == nativeSubmitted);
        } else CHECK(registered.SendHandler(&contexts[0], nativeSubmitted, 0) == WK51_PENDING);
    }
    cancelSend(bindingB, idY);
    CHECK(!probeCompletions && !probeCancels);
    routeSendComplete(&handles[1], probePackets[0], WK51_OK);
    CHECK(!probeCompletions);
    cancelSend(bindingA, idX);
    CHECK(probeCompletions == 2 && probeCancels == 2 && probeStatus == WK51_ABORTED);
    CHECK(!probePackets[0] && !probePackets[1] && probePackets[2] && probePackets[3]);
    cancelSend(bindingA, idX);
    CHECK(probeCompletions == 2 && probeCancels == 2);
    CHECK(registered.SendHandler(&contexts[0], &native[4].Packet, 0) == WK51_ABORTED);
    CHECK(probeCount == 4 && probeCompletions == 2);
    for (i = 2; i <= 3; ++i) {
        routeSendComplete(&handles[0], probePackets[i], WK51_OK);
        CHECK(nativeCompleted == &native[i].Packet && probeStatus == WK51_OK);
        routeSendComplete(&handles[0], probePackets[i], WK51_OK);
    }
    CHECK(probeCompletions == 4);
    protocol[5] = prepareSend(bindingA, &native[5].Packet);
    setCancel(protocol[5], idX);
    routeSend(&status, bindingA, protocol[5]);
    probeBinding = bindingA; probeId = idX; cancelInSend = 1;
    CHECK(registered.SendHandler(&contexts[0], nativeSubmitted, 0) == WK51_ABORTED);
    cancelInSend = 0;
    CHECK(probeCompletions == 4 && probeCancels == 3);
    for (i = 0; i < 6; ++i) {
        CHECK(native[i].Extension[8] == (PVOID)0xdead);
        CHECK(getCancel(protocol[i]) == (i == 2 ? idY : idX));
        releaseSendPacket(protocol[i]);
    }
    CHECK(!routedSends);
    protocol[0] = prepareSend(bindingA, &native[0].Packet);
    CHECK(protocol[0]);
    setCancel(protocol[0], idX);
    synchronousSend = returnResources = cancelInSend = 1;
    routeSend(&status, bindingA, protocol[0]);
    CHECK(status == WK51_RESOURCES && routedSends->Cancelled);
    returnResources = cancelInSend = 0;
    routedSends->Cancelled = FALSE;
    cancelSend(bindingA, idX);
    CHECK(!routedSends->Cancelled && !routedSends->NativeOwned);
    routedSends->Cancelled = TRUE; /* the in-band cancellation on the first attempt */
    setCancel(protocol[0], idY);
    routeSend(&status, bindingA, protocol[0]);
    CHECK(status == WK51_PENDING && probeCount == 6);
    CHECK(registered.SendHandler(&contexts[0], &native[0].Packet, 0) == WK51_FAILURE);
    releaseSendPacket(protocol[0]);
    CHECK(routedSends && !prepareSend(bindingA, &native[0].Packet));
    cancelSend(bindingA, idX);
    CHECK(probeCompletions == 4);
    cancelSend(bindingA, idY);
    CHECK(probeCompletions == 5 && probeStatus == WK51_ABORTED && !routedSends);
    synchronousSend = 0;
    testSending = 0; stopAdapter(0);
}

static VOID batchAllocationCases(void)
{
    WK51_SHADOW native, unrouted;
    WKN_PACKET *protocol, *packet = &native.Packet;
    WKN_PACKET *mixed[] = { packet, &unrouted.Packet };
    PVOID binding = &native, id = &unrouted;
    unsigned before, mode;
    ULONG status;
    WK51_CHARS c = sample();
    puts("routed_batch_allocation_failure_completes_or_reports_resources");
    begin(&c); testSending = 1;
    for (mode = 0; mode < 2; ++mode) {
        attributes = mode ? WK51_DESERIALIZE : 0;
        startAdapter(0);
        memset(&native, 0, sizeof(native));
        native.Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
        protocol = prepareSend(binding, packet);
        CHECK(protocol);
        routeSend(&status, binding, protocol);
        CHECK(status == WK51_PENDING && nativeSubmitted == packet);
        before = probeCompletions;
        failPool = 1;
        registered.SendPacketsHandler(&contexts[0], &packet, 1);
        failPool = 0;
        if (mode) {
            CHECK(probeCompletions == before + 1 && nativeCompleted == packet && probeStatus == WK51_RESOURCES);
            routeSend(&status, binding, protocol);
            CHECK(status == WK51_PENDING && routedSends->NativeOwned);
        } else {
            CHECK(probeCompletions == before && native.Oob.Status == (LONG)WK51_RESOURCES);
        }
        releaseSendPacket(protocol);
        /* No successful dispatch associated this send with the adapter. */
        retireSends(NULL, FALSE);
        CHECK(!routedSends);

        protocol = prepareSend(binding, packet);
        CHECK(protocol);
        setCancel(protocol, id);
        routeSend(&status, binding, protocol);
        CHECK(status == WK51_PENDING && nativeSubmitted == packet);
        cancelSend(binding, id);
        before = probeCompletions;
        failPool = 1;
        registered.SendPacketsHandler(&contexts[0], &packet, 1);
        failPool = 0;
        if (mode) {
            CHECK(probeCompletions == before + 1 && nativeCompleted == packet && probeStatus == WK51_ABORTED);
        } else {
            CHECK(probeCompletions == before && native.Oob.Status == (LONG)WK51_ABORTED);
        }
        CHECK(routedSends->State == COMPLETED && !routedSends->NativeOwned);
        routeSend(&status, binding, protocol);
        CHECK(status == WK51_FAILURE);
        releaseSendPacket(protocol);
        CHECK(!routedSends);

        if (mode) {
            WK51_ADAPTER *a = find(&contexts[0], 0);
            protocol = prepareSend(binding, packet);
            CHECK(protocol);
            routeSend(&status, binding, protocol);
            CHECK(status == WK51_PENDING && nativeSubmitted == packet);
            before = probeCompletions;
            a->State = HALTING;
            registered.SendPacketsHandler(&contexts[0], mixed, 2);
            CHECK(probeCompletions == before + 2 && nativeCompleted == mixed[1] && probeStatus == WK51_FAILURE);
            CHECK(routedSends->State == COMPLETED && !routedSends->NativeOwned);
            a->State = LIVE;
            releaseSendPacket(protocol);
            CHECK(!routedSends);
        }
        stopAdapter(0);
    }
    attributes = WK51_SURPRISE_OK; testSending = 0;
}

static VOID retirementCases(void)
{
    WK51_CHARS c = sample();
    WK51_SHADOW native[5] = {0};
    WKN_PACKET *protocol[5], *reused;
    PVOID binding = (PVOID)0x1000;
    ULONG status;
    unsigned i, count, completionsBefore;
    int allocated;

    puts("native_owned_send_retirement_and_descriptor_reuse");
    begin(&c); startAdapter(0); startAdapter(1);
    testSending = 1; probeCount = 0; completionsBefore = probeCompletions;
    allocated = allocations;
    for (i = 0; i < 5; ++i) {
        native[i].Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
        protocol[i] = prepareSend(binding, &native[i].Packet);
        CHECK(protocol[i]);
        if (i == 4) break;
        setCancel(protocol[i], (PVOID)1);
        routeSend(&status, binding, protocol[i]);
        CHECK(status == WK51_PENDING);
        if (i != 2) {
            CHECK(registered.SendHandler(&contexts[i != 0], &native[i].Packet, 0) == WK51_PENDING);
            if (i != 1) releaseSendPacket(protocol[i]);
        }
    }
    surpriseAdapter(0);
    CHECK(allocations == allocated + 5);
    reused = prepareSend(binding, &native[0].Packet);
    CHECK(reused);
    routeSendComplete(&handles[0], probePackets[0], WK51_ABORTED);
    CHECK(probeCompletions == completionsBefore);
    releaseSendPacket(reused);
    stopAdapter(0);
    CHECK(allocations == allocated + 3);
    CHECK(!prepareSend(binding, &native[1].Packet));
    stopAdapter(1);
    CHECK(allocations == allocated + 1);
    {
        WK51_SEND *s;
        for (s = routedSends; s && &s->Protocol.Packet != protocol[1]; s = s->Next) { }
        CHECK(s && !s->Adapter && !s->Native && !s->NativeOwned);
    }
    reused = prepareSend(binding, &native[1].Packet);
    CHECK(reused);
    routeSend(&status, binding, protocol[1]);
    CHECK(status == WK51_FAILURE);
    releaseSendPacket(protocol[1]);

    /* Native accepted packet 2 but never entered the miniport. The
     * binding cannot be attributed to an adapter until SendHandler. */
    releaseSendPacket(protocol[2]);
    count = probeCount;
    unload(&object);
    CHECK(!routedSends && !allocations && count == 3);
    CHECK(probeCompletions == completionsBefore);
    testSending = 0;
}

#ifdef WK51_ROUTE_9X
static VOID preparedSendTraceCases(void)
{
    WK51_SHADOW native;
    WKN_PACKET *protocol;
    PVOID binding = &native;
    ULONG status;
    unsigned i;

    puts("prepared_native_send_trace_stops_after_24");
    memset(&native, 0, sizeof(native));
    routeSend(&status, binding, &native.Packet);
    CHECK(status == WK51_PENDING && preparedSendTraces == 0);
    for (i = 0; i < 26; ++i) {
        protocol = prepareSend(binding, &native.Packet);
        CHECK(protocol);
        nativeSubmitted = NULL;
        routeSend(&status, binding, protocol);
        CHECK(status == WK51_PENDING && nativeSubmitted == &native.Packet);
        CHECK(preparedSendTraces == (i < 24 ? i + 1 : 24));
        releaseSendPacket(protocol);
        retireSends(NULL, FALSE);
    }
    CHECK(!routedSends && !allocations);
}

static VOID routedSendTraceCases(void)
{
    unsigned i;
    WKN_PACKET packet;
    Wk51Start(&object);
    for (i = 0; i < 26; ++i) {
        unsigned expected = i < 24 ? i + 1 : 24;
        CHECK(send(NULL, &packet, 0) == WK51_FAILURE);
        CHECK(sendReturnTraces == expected);
        routeSendComplete(NULL, &packet, WK51_FAILURE);
        CHECK(sendCompleteTraces == expected);
    }
}
#endif

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    /* Altered-copy tests stop at the failed invariant before they can
     * dereference a descriptor that the deliberate defect invalidated. */
    failFast = getenv("WK51_TEST_FAIL_FAST") != NULL;
#ifdef WK51_ROUTE_9X
    /* Run first: the trace counter is function-static, and this case
     * requires each stub send to return PENDING. */
    preparedSendTraceCases();
    routedSendTraceCases();
#endif
    registrationCases(); lifecycleCases(); removalCases(); concurrentCases(); forwardingCases(); timerCases(); resolverAndAttributesCases(); supplementCases();
    packetSizeCases(); cancellationCases(); batchAllocationCases(); retirementCases(); powerCases();
#ifdef WK51_ROUTE_9X
    registryPathCases();
#endif
    CHECK(!allocations); printf("wkn51_test: %d checks, %d failures\n", checks, failures); return failures ? 1 : 0;
}
