/* The Windows 2000 stub over fake NDIS 5.0 and real concurrent processors.
 * Design record 0044, section 5. Gates, rather than elapsed time, place a
 * surprise removal beside a running send and a halt beside a running event.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK51_TRACE_USB
#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <assert.h>
#include <uchar.h>
#ifndef WK51_SOURCE
#define WK51_SOURCE "../ndis/wkn51.c"
#endif
#ifdef WK51_ROUTE_9X
#define WK51_MDL_TRANSLATION
static void WkCcOutByte(unsigned short port, unsigned char value);
#define WkPbImageSize checkedImageSize
#define WkPbBind checkedBind
#endif
#include WK51_SOURCE
#ifdef WK51_ROUTE_9X
#undef WkPbImageSize
#undef WkPbBind
#include "../ndis/wkn51mdl.c"
unsigned long WkPbImageSize(const unsigned char *, unsigned long);
int WkPbBind(const unsigned char *, unsigned long, unsigned char *, unsigned long,
    unsigned long, const WKPB_RESOLVER *, unsigned, WKPB_RESULT *);
#endif

/* The stub's own kernel forms (ndis/wkn51kern.c) are tested by
 * qa/wkn51kern_test.c; here only their place in the kernel table. */
void Wk51KernelInitialize(void) { }
void WK51K_STDCALL Wk51ExFreePoolWithTag(void *block, unsigned long tag) { (void)block; (void)tag; }
void *WK51K_FASTCALL Wk51InterlockedPopEntrySList(void *head) { (void)head; return NULL; }
void *WK51K_FASTCALL Wk51InterlockedPushEntrySList(void *head, void *entry) { (void)head; (void)entry; return NULL; }
void WK51K_STDCALL Wk51IoReuseIrp(void *irp, long status) { (void)irp; (void)status; }
NTSTATUS WK51K_STDCALL Wk51IoCsqInitialize(PIO_CSQ q, PIO_CSQ_INSERT_IRP insert,
    PIO_CSQ_REMOVE_IRP remove, PIO_CSQ_PEEK_NEXT_IRP peek, PIO_CSQ_ACQUIRE_LOCK acquire,
    PIO_CSQ_RELEASE_LOCK release, PIO_CSQ_COMPLETE_CANCELED_IRP complete)
{ (void)q; (void)insert; (void)remove; (void)peek; (void)acquire; (void)release; (void)complete; return 0; }
void WK51K_STDCALL Wk51IoCsqInsertIrp(PIO_CSQ q, PIRP irp, PIO_CSQ_IRP_CONTEXT context)
{ (void)q; (void)irp; (void)context; }
PIRP WK51K_STDCALL Wk51IoCsqRemoveIrp(PIO_CSQ q, PIO_CSQ_IRP_CONTEXT context)
{ (void)q; (void)context; return NULL; }
PIRP WK51K_STDCALL Wk51IoCsqRemoveNextIrp(PIO_CSQ q, PVOID context)
{ (void)q; (void)context; return NULL; }
long WK51K_STDCALL Wk51QuerySystemInformation(unsigned long infoClass, void *buffer,
    unsigned long length, unsigned long *returned)
{ (void)infoClass; (void)buffer; (void)length; (void)returned; return 0; }
long WK51K_STDCALL Wk51WmiOpenBlock(void *guid, unsigned long access, void **object)
{ (void)guid; (void)access; (void)object; return 0; }
long WK51K_STDCALL Wk51WmiQueryAllData(void *block, unsigned long *size, void *buffer)
{ (void)block; (void)size; (void)buffer; return 0; }
unsigned char WK51K_STDCALL Wk51RegisterBugCheckReason(void *record, void *routine, unsigned long reason, unsigned char *component)
{ (void)record; (void)routine; (void)reason; (void)component; return 0; }
unsigned char WK51K_STDCALL Wk51DeregisterBugCheckReason(void *record) { (void)record; return 0; }
NTSTATUS WK51K_STDCALL Wk51WmiQueryTraceInformation(ULONG info, PVOID buffer, ULONG size,
    PULONG needed, PVOID extra)
{ (void)info; (void)buffer; (void)size; (void)needed; (void)extra; return 0; }
NTSTATUS WK51K_CDECL Wk51WmiTraceMessage(WK51_TRACE_HANDLE logger, ULONG flags, PVOID guid, USHORT number, ...)
{ (void)logger; (void)flags; (void)guid; (void)number; return 0; }
#ifdef WK51_ROUTE_9X
void WK51K_STDCALL Wk51KeLowerIrql(KIRQL irql) { (void)irql; }
KIRQL WK51K_STDCALL Wk51KeRaiseIrqlToDpcLevel(void) { return 0; }
void WK51K_STDCALL Wk51KeBugCheck(ULONG code) { (void)code; }
NTSTATUS WK51K_STDCALL Wk51ZwOpenFile(PHANDLE out, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs,
    PIO_STATUS_BLOCK iosb, ULONG share, ULONG options)
{ (void)out; (void)access; (void)attrs; (void)iosb; (void)share; (void)options; return 0; }
NTSTATUS WK51K_STDCALL Wk51RtlCharToInteger(const char *text, ULONG base, PULONG out)
{ (void)text; (void)base; (void)out; return 0; }
#endif
void WK51K_STDCALL Wk51Aulldvrm(void) { }
void Wk51Chkstk(void) { }

static int checks, failures, allocations, registrations, deregistrations;
static int failFast;
static int profiles, surprises, halted, forwarded, completed, traffic, timerN;
static unsigned expectedProfile = 1;
static WORK_QUEUE_ITEM *queuedWork;
VOID ExQueueWorkItem(WORK_QUEUE_ITEM *work, int queue)
{ (void)queue; queuedWork = work; }
static int initializeFail, initializeShutdown, initializeDeregister, failPool, unloadCalled;
#ifdef WK51_ROUTE_9X
static BOOLEAN modelNativeMemory;
#endif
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
static int dispatchReceiveDpcOnQueue;
static VOID runReceiveDpc(void);

VOID KeInitializeDpc(PKDPC dpc, VOID (*routine)(PKDPC, PVOID, PVOID, PVOID), PVOID context)
{
    dpc->Routine = routine;
    dpc->Context = context;
    dpc->Queued = FALSE;
}

BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID arg1, PVOID arg2)
{
    (void)arg1; (void)arg2;
    callback();
    CHECK(!dpc->Queued);
    dpc->Queued = TRUE;
    if (dispatchReceiveDpcOnQueue) runReceiveDpc();
    return TRUE;
}

static unsigned preparedSendTraces, sendCompleteTraces, sendReturnTraces;
static char imageTrace[2048], traceLine[512];
static size_t imageTraceLength, traceLineLength;
static int captureImageTrace;

static void WkCcOutByte(unsigned short port, unsigned char value)
{
    assert(port == 0xe9 && traceLineLength < sizeof(traceLine) - 1);
    if (captureImageTrace) {
        assert(imageTraceLength < sizeof(imageTrace) - 1);
        imageTrace[imageTraceLength++] = (char)value;
        imageTrace[imageTraceLength] = 0;
    }
    traceLine[traceLineLength++] = (char)value;
    if (value == '\n') {
        traceLine[traceLineLength] = 0;
        if (!strncmp(traceLine, "WKN51R: prepared native send ", 29)) {
            CHECK(strtoul(traceLine + 29, NULL, 16) == WK51_PENDING);
            ++preparedSendTraces;
        } else if (!strncmp(traceLine, "WKN51R: send complete ", 22)) {
            ++sendCompleteTraces;
        } else if (!strncmp(traceLine, "WKN51R: miniport send return ", 29)) {
            ++sendReturnTraces;
        }
        traceLineLength = 0;
    }
}

static void imageTraceCases(void)
{
    captureImageTrace = 1;
    routeNote("image file call");
    routeNote("DOS image file call");
    routeResult("image size", 0, 0x1ab00);
    routeNote("image read call");
    routeResult("image read", 0xc0000001, 0);
    routeNote("companion open call");
    CHECK(!strcmp(imageTrace, "WKN51R: image file call\n"
        "WKN51R: DOS image file call\n"
        "WKN51R: image size 00000000 0001ab00\n"
        "WKN51R: image read call\n"
        "WKN51R: image read c0000001 00000000\n"
        "WKN51R: companion open call\n"));
    captureImageTrace = 0;
}
#endif
VOID KeInitializeSpinLock(KSPIN_LOCK *l) { *l = 0; }
#ifdef WK51_NT_DIAG_TEST
static _Thread_local KSPIN_LOCK *lockStack[2];
VOID KeAcquireSpinLock(KSPIN_LOCK *l, KIRQL *old)
{
    assert(!highIrql && locked < 2 && (!locked || lockStack[0] != l));
    if (!locked) pthread_mutex_lock(&spin);
    *old = locked ? 2 : PASSIVE_LEVEL;
    lockStack[locked++] = l;
}
VOID KeReleaseSpinLock(KSPIN_LOCK *l, KIRQL old)
{
    assert(locked && lockStack[locked - 1] == l);
    --locked;
    assert(old == (locked ? 2 : PASSIVE_LEVEL));
    if (!locked) pthread_mutex_unlock(&spin);
}
#else
VOID KeAcquireSpinLock(KSPIN_LOCK *l, KIRQL *old) { (void)l; assert(!locked && !highIrql); pthread_mutex_lock(&spin); locked = 1; *old = 0; }
VOID KeReleaseSpinLock(KSPIN_LOCK *l, KIRQL old) { (void)l; (void)old; assert(locked); locked = 0; pthread_mutex_unlock(&spin); }
#endif
VOID KeInitializeEvent(KEVENT *e, int type, BOOLEAN state) { e->Type = type; e->Signaled = state; pthread_mutex_init(&e->Mutex, NULL); pthread_cond_init(&e->Cond, NULL); }
LONG KeClearEvent(KEVENT *e) { pthread_mutex_lock(&e->Mutex); e->Signaled = 0; pthread_mutex_unlock(&e->Mutex); return 0; }
LONG KeSetEvent(KEVENT *e, int priority, BOOLEAN wait) { (void)priority; (void)wait; assert(!highIrql); pthread_mutex_lock(&e->Mutex); e->Signaled = 1; pthread_cond_broadcast(&e->Cond); pthread_mutex_unlock(&e->Mutex); return 0; }
NTSTATUS KeWaitForSingleObject(PVOID p, int reason, int mode, BOOLEAN alert, PVOID timeout)
{
    KEVENT *e = p; (void)reason; (void)mode; (void)alert; (void)timeout; callback();
#ifdef WK51_NT_DIAG_TEST
    if (p == &diagMutex) {
        pthread_mutex_lock(&diagMutex);
        return STATUS_SUCCESS;
    }
#endif
    if (e->Type == NotificationEvent) {
        pthread_mutex_lock(&gate); ++waiters; pthread_cond_broadcast(&gateCond); pthread_mutex_unlock(&gate);
    }
    pthread_mutex_lock(&e->Mutex);
    while (!e->Signaled) pthread_cond_wait(&e->Cond, &e->Mutex);
    if (e->Type == SynchronizationEvent) e->Signaled = 0;
    pthread_mutex_unlock(&e->Mutex);
    return 0;
}
PVOID ExAllocatePoolWithTag(int type, size_t n, ULONG tag)
{
    PVOID p;
    (void)type; (void)tag;
#ifdef WK51_ROUTE_9X
    if (modelNativeMemory) CHECK(n < 4096);
#endif
    if (failPool) return NULL;
    p = calloc(1, n);
    if (p) ++allocations;
    return p;
}
VOID ExFreePool(PVOID p)
{
    if (p == image) CHECK(unloadCalled);
    --allocations; free(p);
}
static int reportMarkers;
static NTSTATUS reportOpenStatus;
static unsigned reportValid, reportSetting;

#ifdef WK51_TRACE_USB
static char usbDebug[1024];
static size_t usbDebugLength;
static int captureUsbDebug;
#endif

ULONG DbgPrint(const char *fmt, ...)
{
    va_list args;
#ifdef WK51_TRACE_USB
    if (captureUsbDebug) {
        int written;
        va_start(args, fmt);
        written = vsnprintf(usbDebug + usbDebugLength, sizeof(usbDebug) - usbDebugLength, fmt, args);
        va_end(args);
        assert(written >= 0 && (size_t)written < sizeof(usbDebug) - usbDebugLength);
        usbDebugLength += (size_t)written;
    }
#endif
    if (!strcmp(fmt, "WKN51: machine report open NTSTATUS=0x%08lx valid=%u value=%u\n")) {
        ++reportMarkers;
        va_start(args, fmt);
        reportOpenStatus = (NTSTATUS)va_arg(args, ULONG);
        reportValid = va_arg(args, unsigned);
        reportSetting = va_arg(args, unsigned);
        va_end(args);
    }
    return 0;
}
/* The system's NdisReadConfiguration: while nativeVersionAnswers is set, it
 * answers the reserved keyword NdisVersion with a record of its own per read,
 * as NDIS does; anything else fails, the pointer left as it was. */
static struct {
    ULONG Type;
    union { ULONG Integer; UNICODE_STRING String; } Data;
} nativeRecords[4];
static unsigned nativeReads, nativeVersionAnswers;
#ifdef WK51_ROUTE_9X
typedef struct {
    ULONG Type;
    union {
        ULONG Integer;
        struct { USHORT Length; const UCHAR *Buffer; } Binary;
    } Data;
} NATIVE_CONFIG_PARAMETER;

typedef struct {
    NATIVE_CONFIG_PARAMETER Parameters[12];
    NATIVE_CONFIG_PARAMETER Expected[12];
    unsigned Reads, Answers, Closes;
    ULONG LastType;
} NATIVE_CONFIG;

static int configFixture;
static const UCHAR calibrationBytes[] = { 0x7f, 0x19, 0, 0 };
static const UCHAR allBitsBytes[] = { 0xff, 0xff, 0xff, 0xff };
static const UCHAR shortBytes[] = { 0x7f, 0x19 };

static VOID WK51_API nativeCloseConfiguration(PVOID handle)
{
    NATIVE_CONFIG *config = handle;
    CHECK(!highIrql && !config->Closes);
    CHECK(!memcmp(config->Parameters, config->Expected,
        config->Answers * sizeof(config->Parameters[0])));
    ++config->Closes;
}
#endif
static VOID WK51_API nativeReadConfiguration(ULONG *status, PVOID *out, PVOID handle,
    PUNICODE_STRING key, ULONG type)
{
    (void)handle;
    if (nativeVersionAnswers && key && key->Length == 11 * sizeof(WCHAR) && nativeReads < 4) {
        memset(&nativeRecords[nativeReads], 0, sizeof(nativeRecords[0]));
        nativeRecords[nativeReads].Type = type;
        nativeRecords[nativeReads].Data.Integer = 0x50001;
        *out = &nativeRecords[nativeReads++];
        *status = 0;
        return;
    }
#ifdef WK51_ROUTE_9X
    if (configFixture) {
        NATIVE_CONFIG *config = handle;
        NATIVE_CONFIG_PARAMETER *record = &config->Parameters[config->Answers];
        const UCHAR *bytes = NULL;
        USHORT length = 0;
        CHECK(!highIrql && !config->Closes && config->Answers < 12);
        ++config->Reads;
        config->LastType = type;
        record->Type = type;
        if (key->Buffer[0] == L'C') {
            bytes = calibrationBytes;
            length = sizeof(calibrationBytes);
        } else if (key->Buffer[0] == L'A') {
            bytes = allBitsBytes;
            length = sizeof(allBitsBytes);
        } else if (key->Buffer[0] == L'S') {
            bytes = shortBytes;
            length = sizeof(shortBytes);
        } else if (key->Buffer[0] == L'U') {
            length = 4;
        }
        if (length && type == 4) {
            record->Data.Binary.Length = length;
            record->Data.Binary.Buffer = bytes;
        } else if (length && type <= 1) {
            record->Data.Integer = length;
        } else if (key->Buffer[0] == L'D' && type <= 1) {
            record->Data.Integer = strtoul("314", NULL, 10);
        } else {
            *out = record;   /* a failed request must not publish this */
            *status = WK51_FAILURE;
            return;
        }
        memcpy(&config->Expected[config->Answers++], record, sizeof(*record));
        *out = record;
        *status = WK51_OK;
        return;
    }
#endif
    *status = WK51_FAILURE;
}
#ifdef WK51_NT_DIAG_TEST
static ULONG WK51_API testRegisterDevice(PVOID, PUNICODE_STRING, PUNICODE_STRING,
    PDRIVER_DISPATCH *, PDEVICE_OBJECT *, PVOID *);
static ULONG WK51_API testDeregisterDevice(PVOID);
#endif
const WKPB_ENTRY Wk51SystemNdis[] = {
#ifdef WK51_NT_DIAG_TEST
    { "NdisMRegisterDevice", (PVOID)testRegisterDevice },
    { "NdisMDeregisterDevice", (PVOID)testDeregisterDevice },
#endif
    { "SystemOnly", (PVOID)0x1234 },
    { "NdisReadConfiguration", (PVOID)nativeReadConfiguration },
    { "NdisPacketSize", (PVOID)0x5678 } };
const unsigned long Wk51SystemNdisCount = sizeof(Wk51SystemNdis) / sizeof(Wk51SystemNdis[0]);
#if defined(WK51_USBD) || defined(WK51_ROUTE_9X)
/* The system's two request builders: the request the case prepared, or none.
 * The routed case's system has the Ex form by its plain name only. */
static WK51_USB_SELECT *usbBuilt;
static PVOID usbFirst, usbSecond;
#if defined(WK51_USBD) && !defined(WK51_WDF)
static PURB WK51_API nativeUsbCreate(PUSB_CONFIGURATION_DESCRIPTOR, PUSBD_INTERFACE_LIST_ENTRY);
static int usbConfigActive;
#endif
static unsigned usbCreatesEx;
static WK51_USB_SELECT * WK51_API systemRequestEx(PVOID descriptor, PVOID list)
{ ++usbCreatesEx; usbFirst = descriptor; usbSecond = list;
#if defined(WK51_USBD) && !defined(WK51_WDF)
    if (usbConfigActive) return (WK51_USB_SELECT *)nativeUsbCreate(descriptor, list);
#endif
    return usbBuilt; }
static unsigned usbCreatesDecorated;
static WK51_USB_SELECT * WK51_API systemRequestDecorated(PVOID descriptor, PVOID list)
{ ++usbCreatesDecorated; usbFirst = descriptor; usbSecond = list;
#if defined(WK51_USBD) && !defined(WK51_WDF)
    if (usbConfigActive) return (WK51_USB_SELECT *)nativeUsbCreate(descriptor, list);
#endif
    return usbBuilt; }
#endif
#ifdef WK51_ROUTE_9X
/* 98 Second Edition's usbd.sys: the decorated spelling alone. */
static int usbDecoratedOnly;
#endif
#ifdef WK51_USBD
static unsigned usbCreates;
static WK51_USB_SELECT * WK51_API systemRequest(PVOID descriptor, PVOID size)
{ ++usbCreates; usbFirst = descriptor; usbSecond = size; return usbBuilt; }
const WKPB_ENTRY Wk51SystemUsbd[] = { { "UsbOnly", (PVOID)0x2468 },
    { "USBD_CreateConfigurationRequest", (PVOID)systemRequest },
    { "USBD_CreateConfigurationRequestEx", (PVOID)systemRequestEx },
    { "_USBD_CreateConfigurationRequestEx@8", (PVOID)systemRequestDecorated } };
const unsigned long Wk51SystemUsbdCount = 4;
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
#ifdef WK51_TRACE_USB
static PIRP usbTraceRequest;
static size_t usbPageSize;
static unsigned usbCalls;
static NTSTATUS usbDispatchStatus;

static NTSTATUS FASTCALL nativeUsbCall(PDEVICE_OBJECT device, PIRP irp)
{
    callback();
    CHECK(device == &devices[0] && irp == usbTraceRequest);
    ++usbCalls;
    CHECK(mprotect(usbTraceRequest, usbPageSize, PROT_NONE) == 0);
    return usbDispatchStatus;
}
#endif

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING u)
{
#ifdef WK51_TRACE_USB
    const WCHAR callDriver[] = L"IofCallDriver";
    if (u->Length == sizeof(callDriver) - sizeof(WCHAR) &&
        !memcmp(u->Buffer, callDriver, u->Length)) return (PVOID)nativeUsbCall;
#endif
    (void)u;
    return (PVOID)0x4321;
}
#ifdef WK51_ROUTE_9X
static void (*nativeAttributesWrite)(PVOID);
#endif
VOID NdisMSetAttributes(PVOID h, PVOID c, BOOLEAN master, int type)
{
    callback(); (void)h; (void)c; (void)type; ++legacyCalls; legacyAttributes = master;
#ifdef WK51_ROUTE_9X
    if (nativeAttributesWrite) nativeAttributesWrite(h);
#endif
}
VOID NdisMSetAttributesEx(PVOID h, PVOID c, unsigned seconds, ULONG flags, int type)
{
    callback(); (void)h; (void)c; (void)seconds; (void)flags; (void)type;
#ifdef WK51_ROUTE_9X
    if (nativeAttributesWrite) nativeAttributesWrite(h);
#endif
}
VOID NdisMRegisterAdapterShutdownHandler(PVOID h, PVOID c, PVOID f) { callback(); (void)h; shutdownContext = c; shutdownHandler = f; ++registrations; }
VOID NdisMDeregisterAdapterShutdownHandler(PVOID h) { callback(); (void)h; ++deregistrations; }
VOID NdisMGetDeviceProperty(PVOID h, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo, PDEVICE_OBJECT *next, PVOID r, PVOID tr)
{ callback(); (void)pdo; (void)next; (void)r; (void)tr; *fdo = &devices[h == &handles[1]]; }
VOID NdisMInitializeTimer(WKN_MINIPORT_TIMER *t, PVOID h, PVOID f, PVOID c)
{
    callback();
    t->Dpc.DeferredRoutine = attributes & WK51_DESERIALIZE ? (PVOID)0x5679 : (PVOID)0x5678;
    t->Dpc.DeferredContext = t;
    t->Miniport = h;
    t->MiniportTimerFunction = f;
    t->MiniportTimerContext = c;
}
VOID NdisInitializeTimer(WKN_NDIS_TIMER *t, PVOID f, PVOID c)
{ callback(); t->Dpc.DeferredRoutine = f; t->Dpc.DeferredContext = c; }
#ifdef WK51_ROUTE_9X
static struct nativeTimer {
    WKN_MINIPORT_TIMER Timer;
    unsigned Delay, Period, Fires, Sets, Cancels, LastPeriod;
    BOOLEAN Armed;
} nativeTimers[2];
static WKN_NDIS_TIMER ordinaryTimer;
static struct nativeTimer ordinaryArm;

static struct nativeTimer *nativeTimer(WKN_MINIPORT_TIMER *timer)
{
    if (timer == &nativeTimers[0].Timer) return &nativeTimers[0];
    if (timer == &nativeTimers[1].Timer) return &nativeTimers[1];
    if ((WKN_NDIS_TIMER *)timer == &ordinaryTimer) return &ordinaryArm;
    return NULL;
}

#endif

static ULONG timerClock;
static unsigned timerDelay;
static BOOLEAN timerCanCancel;
static WKN_NDIS_TIMER *timerSetKey, *timerCancelKey;
static BOOLEAN timerSetPeriodic, timerCancelMiniport;
VOID NdisSetTimer(WKN_NDIS_TIMER *t, unsigned n)
{
#ifdef WK51_ROUTE_9X
    struct nativeTimer *native = nativeTimer((WKN_MINIPORT_TIMER *)t);
    if (native) {
        if (native->Armed) return;
        native->Armed = TRUE;
        native->Delay = n;
        native->Period = 0;
    }
#endif
    timerSetKey = t; timerSetPeriodic = FALSE; timerDelay = n; ++timerN;
}
VOID NdisMSetPeriodicTimer(WKN_MINIPORT_TIMER *t, unsigned n)
{
#ifdef WK51_ROUTE_9X
    struct nativeTimer *native = nativeTimer(t);
    if (native) {
        ++native->Sets;
        native->LastPeriod = n;
        if (native->Armed) return;
    }
#endif
    NdisSetTimer((WKN_NDIS_TIMER *)t, n);
    timerSetPeriodic = TRUE;
#ifdef WK51_ROUTE_9X
    if (native) native->Period = n;
#endif
}
VOID NdisMCancelTimer(WKN_MINIPORT_TIMER *t, PBOOLEAN cancelled)
{
    callback();
    timerCancelKey = (WKN_NDIS_TIMER *)t;
    timerCancelMiniport = TRUE;
    *cancelled = timerCanCancel;
#ifdef WK51_ROUTE_9X
    {
        struct nativeTimer *native = nativeTimer(t);
        if (native) {
            ++native->Cancels;
            *cancelled = native->Armed;
            native->Armed = FALSE;
            native->Period = 0;
        }
    }
#endif
}
VOID NdisCancelTimer(WKN_NDIS_TIMER *t, PBOOLEAN cancelled)
{
    timerCancelKey = t; timerCancelMiniport = FALSE; *cancelled = timerCanCancel;
#ifdef WK51_ROUTE_9X
    {
        struct nativeTimer *native = nativeTimer((WKN_MINIPORT_TIMER *)t);
        if (native) {
            *cancelled = native->Armed;
            native->Armed = FALSE;
            native->Period = 0;
        }
    }
#endif
}
VOID NdisGetSystemUpTime(PULONG now)
{ *now = timerClock; }
VOID NdisSend(PULONG status, PVOID h, WKN_PACKET *p)
{ callback(); CHECK(h != NULL); nativeSubmitted = p;
  *status = synchronousSend ? registered.SendHandler(&contexts[0], p, 0) : WK51_PENDING; }
VOID NdisMSendComplete(PVOID h, WKN_PACKET *p, ULONG s)
{
    callback(); (void)h;
    if (testSending) { nativeCompleted = p; probeStatus = s; ++probeCompletions; }
    else { CHECK(s == WK51_FAILURE); ++completed; }
}
#ifdef WK51_ROUTE_9X
static struct {
    PVOID Address;
    unsigned Bytes, Flags;
} nativeMemory[16];
static unsigned nativeAllocCalls, nativeFreeCalls, nativeOutstanding, nativeLimit = 16;
static PHYSICAL_ADDRESS nativeHighest;
static BOOLEAN failNativeMemory, failNativeDispatch;

static ULONG nativeAllocate(PVOID *p, unsigned n, unsigned flags)
{
    unsigned i;

    callback();
    CHECK(KeGetCurrentIrql() <= DISPATCH_LEVEL);
    ++nativeAllocCalls;
    *p = NULL;
    if (failNativeMemory || (failNativeDispatch && KeGetCurrentIrql() == DISPATCH_LEVEL) ||
        nativeOutstanding >= nativeLimit)
        return WK51_FAILURE;
    for (i = 0; i < sizeof(nativeMemory) / sizeof(nativeMemory[0]); ++i) {
        if (nativeMemory[i].Address) continue;
        *p = malloc(n);
        if (!*p) return WK51_RESOURCES;
        nativeMemory[i].Address = *p;
        nativeMemory[i].Bytes = n;
        nativeMemory[i].Flags = flags;
        ++nativeOutstanding;
        return WK51_OK;
    }
    return WK51_RESOURCES;
}

ULONG NdisAllocateMemory(PVOID *p, unsigned n, unsigned flags, PHYSICAL_ADDRESS highest)
{
    CHECK(modelNativeMemory);
    nativeHighest = highest;
    return nativeAllocate(p, n, flags);
}
#endif

ULONG NdisAllocateMemoryWithTag(PVOID *p, unsigned n, ULONG tag)
{
#ifdef WK51_ROUTE_9X
    if (modelNativeMemory) return nativeAllocate(p, n, 0);
#endif
    *p = ExAllocatePoolWithTag(0, n, tag);
    return *p ? WK51_OK : WK51_RESOURCES;
}

VOID NdisFreeMemory(PVOID p, unsigned n, unsigned flags)
{
#ifdef WK51_ROUTE_9X
    if (modelNativeMemory) {
        unsigned i;
        callback();
        CHECK(KeGetCurrentIrql() <= DISPATCH_LEVEL);
        ++nativeFreeCalls;
        for (i = 0; i < sizeof(nativeMemory) / sizeof(nativeMemory[0]); ++i) {
            if (nativeMemory[i].Address != p) continue;
            CHECK(n == nativeMemory[i].Bytes && flags == nativeMemory[i].Flags);
            nativeMemory[i].Address = NULL;
            --nativeOutstanding;
            free(p);
            return;
        }
        CHECK(FALSE);
        return;
    }
#endif
    (void)n; (void)flags; ExFreePool(p);
}
LONG NdisInterlockedIncrement(PLONG p)
{
    LONG value = __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST);
    return (value > 0) - (value < 0);
}
static unsigned safeMaps, mapPriority, legacyMaps;
VOID NdisQueryBufferSafe(PMDL m, PVOID *p, unsigned *n, unsigned priority)
{
    ++safeMaps;
    mapPriority = priority;
    *p = m->Address;
    *n = *p ? m->ByteCount : 0;
}
VOID NdisQueryBuffer(PMDL m, PVOID *p, unsigned *n) { ++legacyMaps; *p = m->Address; *n = m->ByteCount; }
VOID NdisQueryBufferOffset(PMDL m, unsigned *offset, unsigned *n) { *offset = 0; *n = m->ByteCount; }
void *Wk51NextBuffer(void *buffer)
{
    void *next;
    memcpy(&next, buffer, sizeof(next));
    return next;
}
#ifdef WK51_ROUTE_9X
void Wk51SetNextBuffer(void *buffer, void *next)
{
    memcpy(buffer, &next, sizeof(next));
}

static PUCHAR companionStart, companionEnd, sectionStart;
static size_t sectionSize;
static unsigned companionOpens, companionCloses;
static int companionOpen;
static int routeLoading, adapterOpen, imageSizeCalls, bindCalls, entryCalls;
static unsigned long expectedFileSize;
static PUNICODE_STRING expectedImagePath;

static int nativeSafeQuery = 1;
static PVOID nativeCacheProvider;
static unsigned nativeCopyCalls, nativeStringCalls;

static VOID WK51_API fixtureCopySendInfo(WKN_PACKET *destination, WKN_PACKET *source)
{
    ++nativeCopyCalls;
    Wk51MdlCopySendInfo(destination, source, NULL);
}

static VOID WK51_API fixtureInitializeString(PUNICODE_STRING destination, PUCHAR source)
{
    ++nativeStringCalls;
    CHECK(destination && source && source[0] == 'a');
}
static unsigned expectedEntryRva = 0x1000;
static BOOLEAN expectedTranslation;
/* The system's NdisMAllocateSharedMemory and NdisMFreeSharedMemory (98 SE
 * and Me NDIS.VXD): each call hands out the next physical address of the
 * script (a zero one fails the call), and the free must name a block it
 * handed out, with its length and cache type, exactly once. */
#define SHARED_SCRIPT_MAX 600
static unsigned long long sharedScript[SHARED_SCRIPT_MAX];
static struct { PVOID Address; PHYSICAL_ADDRESS Physical; ULONG Length; BOOLEAN Cached, Live; } sharedBlocks[SHARED_SCRIPT_MAX];
static unsigned sharedScriptCount, sharedNext, sharedLive, sharedFrees, sharedBadFrees;
static int sharedNoFree;
static VOID WK51_API nativeSharedAllocate(PVOID h, ULONG length, BOOLEAN cached, PVOID *va, PHYSICAL_ADDRESS *pa)
{
    unsigned i = sharedNext;
    (void)h;
    *va = NULL;
    if (i >= sharedScriptCount || !sharedScript[i]) { ++sharedNext; return; }
    ++sharedNext;
    sharedBlocks[i].Address = (PVOID)(uintptr_t)(0x40000000u + i * 0x2000u);
    sharedBlocks[i].Physical.QuadPart = (int64_t)sharedScript[i];
    sharedBlocks[i].Length = length;
    sharedBlocks[i].Cached = cached;
    sharedBlocks[i].Live = TRUE;
    ++sharedLive;
    *va = sharedBlocks[i].Address;
    *pa = sharedBlocks[i].Physical;
}
static VOID WK51_API nativeSharedFree(PVOID h, ULONG length, BOOLEAN cached, PVOID va, PHYSICAL_ADDRESS pa)
{
    unsigned i;
    (void)h;
    callback();
    for (i = 0; i < sharedNext && i < SHARED_SCRIPT_MAX; ++i)
        if (sharedBlocks[i].Live && sharedBlocks[i].Address == va) {
            if (sharedBlocks[i].Physical.QuadPart != pa.QuadPart || sharedBlocks[i].Length != length ||
                sharedBlocks[i].Cached != cached) break;
            sharedBlocks[i].Live = FALSE;
            --sharedLive;
            ++sharedFrees;
            return;
        }
    ++sharedBadFrees;
}

static WKN_LOW_ALLOCATE nativeSharedAllocator = nativeSharedAllocate;

/* NTKERN's MmAllocateContiguousMemory, MmGetPhysicalAddress and
 * MmFreeContiguousMemory, offered while ntkernNames is set: each call gives
 * the next physical address of contiguousScript (a zero one refuses). */
static int ntkernNames;
static unsigned long long contiguousScript[64];
static struct { PVOID Address; PHYSICAL_ADDRESS Physical; int Live; } contiguousBlocks[64];
static unsigned contiguousCount, contiguousNext, contiguousLive, contiguousFrees, contiguousBadFrees;
static void (*contiguousAllocateHook)(void);

static PVOID WK51_API ntkernAllocate(ULONG bytes, PHYSICAL_ADDRESS highest)
{
    unsigned i = contiguousNext++;
    CHECK(bytes && highest.QuadPart == 0xffffffffLL);
    if (i >= contiguousCount || !contiguousScript[i]) return NULL;
    contiguousBlocks[i].Address = (PVOID)(uintptr_t)(0x60000000u + i * 0x10000u);
    contiguousBlocks[i].Physical.QuadPart = (int64_t)contiguousScript[i];
    contiguousBlocks[i].Live = 1;
    ++contiguousLive;
    if (contiguousAllocateHook) {
        void (*hook)(void) = contiguousAllocateHook;
        contiguousAllocateHook = NULL;
        callback();
        hook();
    }
    return contiguousBlocks[i].Address;
}
static PHYSICAL_ADDRESS WK51_API ntkernPhysical(PVOID address)
{
    PHYSICAL_ADDRESS zero = { 0 };
    unsigned i;
    for (i = 0; i < contiguousNext && i < 64; ++i)
        if (contiguousBlocks[i].Address == address) return contiguousBlocks[i].Physical;
    return zero;
}
static VOID WK51_API ntkernFree(PVOID address)
{
    unsigned i;
    callback();
    for (i = 0; i < contiguousNext && i < 64; ++i)
        if (contiguousBlocks[i].Live && contiguousBlocks[i].Address == address) {
            contiguousBlocks[i].Live = 0;
            --contiguousLive;
            ++contiguousFrees;
            return;
        }
    ++contiguousBadFrees;
}

static int seBindingNamesAbsent, meBindingNamesNative;
PVOID WkN51NativeProbe(unsigned operation, PVOID lease, const char *symbol)
{
    switch (operation) {
    case WK51_ROUTE_THREAD_TABLE_V1:
    case WK51_ROUTE_THREAD_STOPPING_V1:
        return NULL; /* This stub has no route-thread provider. */
    case WK51_SE_NDIS_ABSENT:
        return seBindingNamesAbsent && symbol && tableAddress(Wk51SeSupplement,
            sizeof(Wk51SeSupplement) / sizeof(Wk51SeSupplement[0]), symbol) ? (PVOID)1 : NULL;
    default:
        break;
    }
    if (operation == WK51_NATIVE_SAFE_QUERY) return nativeSafeQuery ? (PVOID)NdisQueryBufferSafe : NULL;
    if (operation == WK51_NATIVE_OPEN) {
        CHECK(!lease && symbol && !strcmp(symbol, "DRIVER.SYS.W51.SYS"));
        CHECK(!companionOpen);
        ++companionOpens;
        companionOpen = 1;
        return (PVOID)0x9123;
    }
    if (operation == WK51_IMAGE_START || operation == WK51_IMAGE_END) {
        CHECK(companionOpen && lease == (PVOID)0x9123 && !symbol);
        return operation == WK51_IMAGE_START ? companionStart : companionEnd;
    }
    if (operation == WK51_IMAGE_SECTION_BYTES) {
        uintptr_t start = (uintptr_t)symbol, base = (uintptr_t)sectionStart;
        CHECK(companionOpen && lease == (PVOID)0x9123 && symbol == (const char *)companionStart);
        if (start < base || start - base >= sectionSize) return NULL;
        return (PVOID)(sectionSize - (start - base));
    }
    if (operation == WK51_NATIVE_CLOSE) {
        if (routeLoading) {
            CHECK(companionOpen && lease == (PVOID)0x9123 && !symbol);
            companionOpen = 0;
            ++companionCloses;
        }
        return NULL;
    }
    CHECK(operation == WK51_NATIVE_FIND && lease == (PVOID)0x9123);
    if (!strcmp(symbol, "ndis.sys!NdisIMCopySendPerPacketInfo"))
        return nativeSafeQuery ? (PVOID)fixtureCopySendInfo : NULL;
    if (!strcmp(symbol, "ndis.sys!NdisInitializeString"))
        return nativeSafeQuery ? (PVOID)fixtureInitializeString : NULL;
    if (!strcmp(symbol, "ndis.sys!NdisGetReceivedPacket")) return (PVOID)0x4422;
    if (meBindingNamesNative && !strncmp(symbol, "ndis.sys!", 9) &&
        tableAddress(Wk51SeSupplement, sizeof(Wk51SeSupplement) / sizeof(Wk51SeSupplement[0]),
            symbol + 9)) return (PVOID)0x4433;
    if (!strcmp(symbol, "ndis.sys!NdisReadConfiguration")) return (PVOID)nativeReadConfiguration;
    if (!strcmp(symbol, "ndis.sys!NdisCloseConfiguration")) return (PVOID)nativeCloseConfiguration;
    if (!strcmp(symbol, "ndis.sys!SystemOnly")) return (PVOID)0x1234;
    if (!strcmp(symbol, "ndis.sys!NdisMAllocateSharedMemory")) return (PVOID)nativeSharedAllocator;
    if (!strcmp(symbol, "ntoskrnl.exe!MmAllocateContiguousMemory")) return ntkernNames ? (PVOID)ntkernAllocate : NULL;
    if (!strcmp(symbol, "ntoskrnl.exe!MmGetPhysicalAddress")) return ntkernNames ? (PVOID)ntkernPhysical : NULL;
    if (!strcmp(symbol, "ntoskrnl.exe!MmFreeContiguousMemory")) return ntkernNames ? (PVOID)ntkernFree : NULL;
    if (!strcmp(symbol, "ndis.sys!NdisMFreeSharedMemory")) return sharedNoFree ? NULL : (PVOID)nativeSharedFree;
    if (!strcmp(symbol, "ndis.sys!NdisPacketSize")) return (PVOID)0x5678;
    if (!strcmp(symbol, "ndis.sys!NdisGetPoolFromPacket")) return (PVOID)0x1111;
    if (!strcmp(symbol, "ndis.sys!#1")) return (PVOID)0x1111;
    if (!strcmp(symbol, "ndis.sys!NativeImport")) return (PVOID)0x5678;
    if (!strcmp(symbol, "ntoskrnl.exe!NativeImport")) return (PVOID)0x9abc;
    if (!strcmp(symbol, "ntoskrnl.exe!MmMapLockedPagesSpecifyCache")) return nativeCacheProvider;
    if (!strcmp(symbol, "usbd.sys!#123")) return (PVOID)0x7f12;
    if (!strcmp(symbol, "usbd.sys!UsbOnly")) return (PVOID)0x2468;
    if (!strcmp(symbol, "usbd.sys!USBD_CreateConfigurationRequestEx")) return usbDecoratedOnly ? NULL : (PVOID)systemRequestEx;
    if (!strcmp(symbol, "usbd.sys!_USBD_CreateConfigurationRequestEx@8")) return usbDecoratedOnly ? (PVOID)systemRequestDecorated : NULL;
    if (!strcmp(symbol, "ndis.sys!NdisAllocateBuffer") || !strcmp(symbol, "ndis.sys!NdisFreeBuffer")) return (PVOID)0x4b1d;
    if (!strcmp(symbol, "ndis.sys!NdisCopyBuffer") || !strcmp(symbol, "ndis.sys!NdisQueryBuffer") ||
        !strcmp(symbol, "ndis.sys!NdisAllocateBufferPool")) return (PVOID)0x4b1d;
    if (!strcmp(symbol, "ndis.sys!NdisSetTimer")) return (PVOID)NdisSetTimer;
    if (!strcmp(symbol, "ndis.sys!NdisMSetPeriodicTimer")) return (PVOID)NdisMSetPeriodicTimer;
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
{ IRP irp = { .Stack = { IRP_MN_SURPRISE_REMOVAL } }; CHECK(object.MajorFunction[IRP_MJ_PNP](&devices[i], &irp) == 77); }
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
    WK51_CHARS c = sample(); int before, f; IRP other = { 0 };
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

static PVOID timerContext;
static unsigned timerCalls;
static int timerRearm, holdTimer, timerInside, releaseTimer;
static WKN_NDIS_TIMER *timerToRearm;

static VOID WK51_API testTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    callback();
    CHECK(s1 == &timerClock && s2 == &timerDelay && s3 == &timerN);
    timerContext = context;
    ++timerCalls;
    if (timerRearm) Wk51SetTimerEx(timerToRearm, 17, &timerCalls);
    if (holdTimer) {
        pthread_mutex_lock(&gate);
        timerInside = 1;
        pthread_cond_broadcast(&gateCond);
        while (!releaseTimer) pthread_cond_wait(&gateCond, &gate);
        pthread_mutex_unlock(&gate);
    }
}

static VOID deliverTimer(WKN_NDIS_TIMER *timer)
{
    ((WK51_TIMER_FN)timer->Dpc.DeferredRoutine)(&timerClock,
        timer->Dpc.DeferredContext, &timerDelay, &timerN);
}

static void *timerThread(void *timer)
{
    deliverTimer(timer);
    return NULL;
}

static ULONG timerInitialize(PULONG error, unsigned *selected, unsigned *media,
                             unsigned count, PVOID h, PVOID config)
{
    ULONG status = miniInitialize(error, selected, media, count, h, config);
    if (status == WK51_OK && config) Wk51InitializeTimer(config, h, (PVOID)testTimer, config);
    return status;
}

static VOID startTimerAdapter(int i, WKN_MINIPORT_TIMER *timer)
{
    ULONG error;
    unsigned selected, medium;
    memset(timer, 0, sizeof(*timer));
    CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &handles[i], timer) == WK51_OK);
}

static VOID nativeTimerCases(void)
{
    WKN_MINIPORT_TIMER serialized, untracked;
    WKN_NDIS_TIMER ordinary, *key = (WKN_NDIS_TIMER *)&serialized;
    WK51_CHARS c = sample();
    BOOLEAN cancelled;
    puts("native_ordinary_serialized_and_allocation_failure_timers");
    c.InitializeHandler = timerInitialize;
    begin(&c);
    attributes = WK51_SURPRISE_OK;
    startTimerAdapter(0, &serialized);
    CHECK(!timers && serialized.Miniport == &handles[0]);
    attributes |= WK51_DESERIALIZE;
    startAdapter(1);
    failPool = 1;
    Wk51InitializeTimer(&untracked, &handles[1], (PVOID)testTimer, &ordinary);
    failPool = 0;
    CHECK(!timers && untracked.Miniport == &handles[1]);
    CHECK(untracked.Dpc.DeferredRoutine != serialized.Dpc.DeferredRoutine);

    timerN = 0;
    NdisInitializeTimer(&ordinary, (PVOID)testTimer, NULL);
    Wk51SetTimerEx(&ordinary, 1, &ordinary);
    CHECK(timerN == 1 && timerSetKey == &ordinary && timerDelay == 1);
    deliverTimer(&ordinary);
    CHECK(timerCalls == 1 && timerContext == &ordinary);
    timerCalls = 0;
    Wk51SetTimerEx((WKN_NDIS_TIMER *)&untracked, 2, &serialized);
    CHECK(timerN == 2 && timerSetKey == (WKN_NDIS_TIMER *)&untracked && timerDelay == 2);
    CHECK(untracked.Dpc.DeferredContext == &untracked && untracked.MiniportTimerContext == &serialized);
    Wk51SetTimerEx(key, 3, &untracked);
    CHECK(timerN == 3 && timerSetKey == key && timerDelay == 3);
    CHECK(serialized.Dpc.DeferredContext == &serialized && serialized.MiniportTimerContext == &untracked);
    timerCanCancel = TRUE;
    cancelTimer(key, &cancelled);
    CHECK(cancelled && timerCancelKey == key && !timerCancelMiniport);
    setTimer(key, 31);
    CHECK(timerN == 4 && timerSetKey == key && timerDelay == 31 && !timerSetPeriodic);
    setPeriodicTimer(&serialized, 42);
    CHECK(timerN == 5 && timerSetKey == key && timerDelay == 42 && timerSetPeriodic);
    cancelMiniportTimer(&serialized, &cancelled);
    CHECK(cancelled && timerCancelKey == key && timerCancelMiniport);
    cancelMiniportTimer(&untracked, &cancelled);
    CHECK(cancelled && timerCancelKey == (WKN_NDIS_TIMER *)&untracked && timerCancelMiniport);
    timerCanCancel = FALSE;
    stopAdapter(1);
    stopAdapter(0);
    attributes = WK51_SURPRISE_OK;
}

static VOID timerCases(void)
{
    WKN_MINIPORT_TIMER miniport, untracked;
    WKN_NDIS_TIMER ordinary, *native;
    WK51_CHARS c = sample();
    BOOLEAN cancelled;
    pthread_t firing, halter;
    int before;
    puts("routed_timer_generation_context_cancel_reentry_and_halt");
    c.InitializeHandler = timerInitialize;
    begin(&c);
    attributes = WK51_SURPRISE_OK | WK51_DESERIALIZE;
    startTimerAdapter(0, &miniport);
    timerToRearm = (WKN_NDIS_TIMER *)&miniport;
    timerN = 0;
    CHECK(timers && timers->Key == &miniport);
    native = &timers->Native;
    CHECK(native != timerToRearm && !miniport.Dpc.DeferredRoutine);
    timerClock = 100;
    Wk51SetTimerEx(timerToRearm, 5, &ordinary);
    CHECK(timerN == 1 && timerDelay == 5 && timerSetKey == native);
    timerClock = 106;
    Wk51SetTimerEx(timerToRearm, 20, &untracked);
    CHECK(timerN == 1);
    timerClock = 110;
    deliverTimer(native);
    CHECK(timerN == 2 && timerDelay == 16 && !timerCalls);
    timerRearm = 1;
    deliverTimer(native);
    timerRearm = 0;
    CHECK(timerCalls == 1 && timerContext == &untracked && timerDelay == 17);
    deliverTimer(native);
    CHECK(timerCalls == 2 && timerContext == &timerCalls);
    setTimer(timerToRearm, 19);
    deliverTimer(native);
    CHECK(timerCalls == 3 && timerContext == &miniport);
    Wk51SetTimerEx(timerToRearm, 4, &ordinary);
    cancelMiniportTimer(&miniport, &cancelled);
    CHECK(!cancelled);
    deliverTimer(native);
    CHECK(timerCalls == 4 && timerContext == &ordinary);
    Wk51SetTimerEx(timerToRearm, 4, &ordinary);
    Wk51SetTimerEx(timerToRearm, 6, &untracked);
    cancelTimer(timerToRearm, &cancelled);
    CHECK(cancelled && timerCancelKey == native && !timerCancelMiniport);
    deliverTimer(native);
    CHECK(timerCalls == 4);
    Wk51SetTimerEx(timerToRearm, 2, &ordinary);
    setPeriodicTimer(&miniport, 42);
    timerClock += 49;
    deliverTimer(native); /* stale delivery, replacement is already due */
    CHECK(timerDelay == 0 && timerCalls == 4);
    deliverTimer(native);
    CHECK(timerDelay == 35 && timerCalls == 5 && !timerSetPeriodic);
    timerClock += 40; /* five milliseconds late */
    deliverTimer(native);
    CHECK(timerDelay == 37 && timerCalls == 6 && timerContext == &miniport);
    timerCanCancel = TRUE;
    cancelMiniportTimer(&miniport, &cancelled);
    CHECK(cancelled && timerCancelKey == native && !timerCancelMiniport);
    CHECK(timerCalls == 6);
    setPeriodicTimer(&miniport, 0);
    CHECK(timerDelay == 0);
    before = timerN;
    deliverTimer(native);
    CHECK(timerN == before && timerCalls == 7);
    Wk51SetTimerEx(timerToRearm, 9, &ordinary);
    timerCanCancel = FALSE;
    waiters = 0;
    pthread_create(&halter, NULL, haltThread, NULL);
    waitGate(&waiters);
    memset(&miniport, 0xa5, sizeof(miniport)); /* client storage is gone */
    deliverTimer(native);
    pthread_join(halter, NULL);
    CHECK(!timers && timerCalls == 7);

    startTimerAdapter(0, &miniport);
    native = &timers->Native;
    Wk51SetTimerEx(timerToRearm, 1, &ordinary);
    before = halted;
    holdTimer = 1;
    timerInside = releaseTimer = waiters = 0;
    pthread_create(&firing, NULL, timerThread, native);
    waitGate(&timerInside);
    pthread_create(&halter, NULL, haltThread, NULL);
    waitGate(&waiters);
    CHECK(halted == before && timerCalls == 8);
    releaseGate(&releaseTimer);
    pthread_join(firing, NULL);
    pthread_join(halter, NULL);
    holdTimer = 0;
    CHECK(halted == before + 1 && !timers);
    attributes = WK51_SURPRISE_OK;
}
#if defined(WK51_USBD) || defined(WK51_ROUTE_9X)
/* The binder's order: each resolver in turn, a table for its module only. */
static PVOID routedName(const char *module, const char *name)
{
    WKPB_RESOLVER r[WK51_RESOLVER_CAP];
    unsigned i, n = Wk51Resolvers(r);
    PVOID p = NULL;
    for (i = 0; i < n && !p; ++i) {
        if (r[i].Callback) p = r[i].Callback(NULL, module, name, 0);
        else if (equal(r[i].Module, module, 1)) p = tableAddress(r[i].Table, r[i].Count, name);
    }
    return p;
}
#ifdef WK51_ROUTE_9X
static PVOID routeLookupName(const char *ascii)
{
    WCHAR wide[64];
    unsigned i;
    for (i = 0; ascii[i]; ++i) wide[i] = (WCHAR)(unsigned char)ascii[i];
    return routineAddress(&(UNICODE_STRING){ i * sizeof(WCHAR), i * sizeof(WCHAR), wide });
}

static void routeBindingNameCases(void)
{
    static const char *const skipped[] = {
        "NdisRegisterMac", "NdisDeregisterMac", "NdisRegisterAdapter", "NdisDeregisterAdapter",
        "NdisCoGetTapiCallId", "NdisMCmDeleteVc", "NdisGetDriverHandle", "NdisMatchPdoWithPacket",
        "NdisCoAssignInstanceName", "NdisIMAssociateMiniport", "NdisCompletePnPEvent",
        "NdisReEnumerateProtocolBindings", "NdisSetProtocolFilter"
    };
    unsigned i, mdl;
    PVOID saved = nativeLease;
    BOOLEAN wasTranslating = translateMdls;

    for (mdl = 0; mdl < 2; ++mdl) {
        translateMdls = (BOOLEAN)mdl;
        for (i = 0; i < sizeof(Wk51SeSupplement) / sizeof(Wk51SeSupplement[0]); ++i) {
            const WKPB_ENTRY *entry = &Wk51SeSupplement[i];
            nativeLease = (PVOID)0x9123;
            seBindingNamesAbsent = 1;
            CHECK(routedName("NDIS.SYS", entry->Name) == entry->Address);
            CHECK(routeLookupName(entry->Name) == entry->Address);
            meBindingNamesNative = 1;
            CHECK(routedName("ndis.sys", entry->Name) == (PVOID)0x4433);
            CHECK(routeLookupName(entry->Name) == (PVOID)0x4433);
            meBindingNamesNative = seBindingNamesAbsent = 0;
            CHECK(!routedName("ndis.sys", entry->Name) && !routeLookupName(entry->Name));
            seBindingNamesAbsent = 1;
            nativeLease = NULL;
            CHECK(!routedName("ndis.sys", entry->Name) && !routeLookupName(entry->Name));
        }
        nativeLease = (PVOID)0x9123;
        CHECK(routedName("ndis.sys", "NdisGetReceivedPacket") == (mdl ? NULL : (PVOID)0x4422));
        CHECK(routeLookupName("NdisGetReceivedPacket") == (mdl ? NULL : (PVOID)0x4422));
        {
            typedef int (WK51_API *CANCEL_INITIALIZE)(PVOID, PUNICODE_STRING);
            CANCEL_INITIALIZE cancel = (CANCEL_INITIALIZE)routeLookupName("NdisIMCancelInitializeDeviceInstance");
            WCHAR text[] = { 'x' };
            UNICODE_STRING name = { sizeof(text), sizeof(text), text };
            int before = allocations;
            unsigned driver = 0x1234;
            CHECK(cancel == WkN51CancelInitialize);
            if (cancel == WkN51CancelInitialize)
                CHECK(cancel(&driver, &name) == WK51_OK);
            CHECK(driver == 0x1234 && name.Length == sizeof(text) &&
                name.MaximumLength == sizeof(text) && name.Buffer == text && text[0] == 'x');
            CHECK(allocations == before);
        }
        for (i = 0; i < sizeof(skipped) / sizeof(skipped[0]); ++i) {
            CHECK(!routedName("ndis.sys", skipped[i]));
            CHECK(!routeLookupName(skipped[i]));
        }
    }
    seBindingNamesAbsent = 0;
    translateMdls = wasTranslating;
    nativeLease = saved;
}

static void routeConfigurationCases(void)
{
    static const struct {
        const WCHAR *Keyword;
        ULONG Type, Status, Integer;
        unsigned NativeReads;
    } cases[] = {
        { L"CalibrationActive", 0, WK51_OK, 0x197f, 1 },
        { L"CalibrationActive", 1, WK51_OK, 0x197f, 1 },
        { L"AllBits", 0, WK51_OK, 0xffffffffUL, 1 },
        { L"ShortBinary", 1, WK51_OK, 2, 2 },
        { L"UnreadableBinary", 0, WK51_OK, 4, 2 },
        { L"DecimalString", 0, WK51_OK, 314, 2 },
        { L"CalibrationActive", 4, WK51_OK, 0, 1 },
        { L"Missing", 0, WK51_FAILURE, 0, 2 }
    };
    typedef VOID (WK51_API *CLOSE)(PVOID);
    WK51_READ_CONFIG read = (WK51_READ_CONFIG)routedName("ndis.sys", "NdisReadConfiguration");
    CLOSE close = (CLOSE)routedName("ndis.sys", "NdisCloseConfiguration");
    NATIVE_CONFIG config = {0}, other = {0};
    PVOID parameter, first = NULL, otherAnswer;
    UNICODE_STRING name;
    ULONG status;
    unsigned i;

    puts("route_configuration_decodes_four_byte_binary_integer_reads");
    CHECK(read && close && !nativeLease && !allocations);
    if (!read || !close) return;
    Wk51Start(&object);
    nativeLease = (PVOID)0x9123;
    configFixture = 1;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        unsigned reads = config.Reads;
        RtlInitUnicodeString(&name, cases[i].Keyword);
        parameter = &name;
        read(&status, &parameter, &config, &name, cases[i].Type);
        CHECK(status == cases[i].Status && config.Reads == reads + cases[i].NativeReads);
        if (status != WK51_OK) {
            CHECK(parameter == &name);
        } else if (cases[i].Type == 4) {
            const NATIVE_CONFIG_PARAMETER *binary = parameter;
            CHECK(binary->Type == 4 && binary->Data.Binary.Length == sizeof(calibrationBytes));
            CHECK(!memcmp(binary->Data.Binary.Buffer, calibrationBytes, sizeof(calibrationBytes)));
        } else {
            const NATIVE_CONFIG_PARAMETER *integer = parameter;
            CHECK(integer->Type == cases[i].Type && integer->Data.Integer == cases[i].Integer);
            if (i == 0) first = parameter;
            else CHECK(parameter != first);
        }
    }
    CHECK(first && ((NATIVE_CONFIG_PARAMETER *)first)->Type == 0 &&
        ((NATIVE_CONFIG_PARAMETER *)first)->Data.Integer == 0x197f && allocations == 3);

    RtlInitUnicodeString(&name, L"CalibrationActive");
    failPool = 1;
    parameter = &name;
    read(&status, &parameter, &other, &name, 0);
    failPool = 0;
    CHECK(status == WK51_RESOURCES && parameter == &name && other.Reads == 1);
    read(&status, &otherAnswer, &other, &name, 1);
    CHECK(status == WK51_OK && allocations == 4);

    RtlInitUnicodeString(&name, L"NdisVersion");
    setSharedVersion(0x601);
    nativeVersionAnswers = 1;
    nativeReads = 0;
    read(&status, &parameter, &config, &name, 0);
    CHECK(status == WK51_OK && parameter == &nativeRecords[0] &&
        nativeRecords[0].Type == 0 && nativeRecords[0].Data.Integer == 0x60001 && nativeReads == 1);
    setSharedVersion(0);
    read(&status, &parameter, &config, &name, 1);
    CHECK(status == WK51_OK && parameter == &nativeRecords[1] &&
        nativeRecords[1].Type == 1 && nativeRecords[1].Data.Integer == 0x50001 && nativeReads == 2);
    nativeVersionAnswers = 0;

    close(&config);
    CHECK(config.Closes == 1 && other.Closes == 0 && allocations == 1);
    CHECK(((NATIVE_CONFIG_PARAMETER *)otherAnswer)->Data.Integer == 0x197f);
    close(&other);
    CHECK(other.Closes == 1 && !allocations);
    configFixture = 0;
    nativeLease = NULL;
}
#endif

/* Windows 2000 DDK usbdi.h: an interface's Length is its 16 bytes and 20 a
 * pipe; the host's pointers are wider, so the sizes are taken from the types. */
#define USB_FACE(pipes) (FIELD_OFFSET(WK51_USB_INTERFACE, Pipes) + (pipes) * sizeof(WK51_USB_PIPE))
#define USB_HEAD FIELD_OFFSET(WK51_USB_SELECT, Interface)
typedef union { WK51_USB_SELECT Urb; UCHAR Bytes[512]; ULONG_PTR Align; } USB_REQUEST;
static WK51_USB_INTERFACE *usbFace(USB_REQUEST *q, size_t at)
{ return (WK51_USB_INTERFACE *)(q->Bytes + USB_HEAD + at); }
/* Two interfaces, of two pipes and of one, every size the default page. */
static size_t usbSample(USB_REQUEST *q)
{
    WK51_USB_INTERFACE *a = usbFace(q, 0), *b = usbFace(q, USB_FACE(2));
    size_t end = USB_HEAD + USB_FACE(2) + USB_FACE(1);
    memset(q, 0xa5, sizeof(*q));
    memset(q, 0, end);
    q->Urb.Length = (USHORT)end; q->Urb.Function = WK51_USB_SELECT_CONFIGURATION;
    a->InterfaceNumber = 0; b->InterfaceNumber = 1;
    a->Length = (USHORT)USB_FACE(2); a->NumberOfPipes = 2;
    a->Pipes[0].MaximumTransferSize = 4096; a->Pipes[1].MaximumTransferSize = 4096;
    b->Length = (USHORT)USB_FACE(1); b->NumberOfPipes = 1;
    b->Pipes[0].MaximumTransferSize = 4096;
    return end;
}
/* The sample's configuration: interface 0 with bulk IN 81 and interrupt IN
 * 83, a class descriptor between them; interface 1 with bulk OUT 02. Each
 * of the request's pipes has its endpoint, in the same order. */
static const UCHAR usbConfig[] = { 9, 2, 53, 0, 2, 1, 0, 0x80, 50,
    9, 4, 0, 0, 2, 0xff, 0xff, 0, 0,  7, 5, 0x81, 2, 0, 2, 0,  5, 0x24, 0, 0, 0,  7, 5, 0x83, 3, 8, 0, 8,
    9, 4, 1, 0, 1, 0xff, 0, 0, 0,  7, 5, 0x02, 2, 0, 2, 0 };
/* Both interfaces' pipes bulk. */
static const UCHAR usbConfigBulk[] = { 9, 2, 48, 0, 2, 1, 0, 0x80, 50,
    9, 4, 0, 0, 2, 0xff, 0xff, 0, 0,  7, 5, 0x81, 2, 0, 2, 0,  7, 5, 0x83, 2, 0, 2, 0,
    9, 4, 1, 0, 1, 0xff, 0, 0, 0,  7, 5, 0x02, 2, 0, 2, 0 };
static int usbTailKept(const USB_REQUEST *q, size_t end)
{ size_t i; for (i = end; i < sizeof(*q); ++i) if (q->Bytes[i] != 0xa5) return 0; return 1; }
#ifdef WK51_ROUTE_9X
/* The miniport's Initialize: asks for sharedAsks blocks through the name
 * its import binds to, and keeps what it was given. */
typedef VOID (WK51_API *SHARED_ALLOC)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
static unsigned sharedAsks, sharedGiven;
static ULONG sharedAskBytes = 0x2000;
static PHYSICAL_ADDRESS sharedGot[8];
static PVOID sharedGotVa[8];
static ULONG sharedInitStatus;
static ULONG sharedInitialize(PULONG error, unsigned *selected, unsigned *media, unsigned n, PVOID h, PVOID config)
{
    SHARED_ALLOC alloc = (SHARED_ALLOC)routedName("ndis.sys", "NdisMAllocateSharedMemory");
    unsigned i;
    ULONG status = miniInitialize(error, selected, media, n, h, config);
    CHECK(alloc == (SHARED_ALLOC)allocateShared);
    for (i = 0; i < sharedAsks && i < 8; ++i) {
        PVOID va = (PVOID)1;
        PHYSICAL_ADDRESS pa = { 0 };
        alloc(h, sharedAskBytes, TRUE, &va, &pa);
        sharedGotVa[i] = va;
        sharedGot[i] = pa;
        if (va) ++sharedGiven;
    }
    return sharedInitStatus ? sharedInitStatus : status;
}
static void sharedReset(unsigned count, unsigned long long low, unsigned lows, unsigned long long high)
{
    unsigned i;
    memset(sharedBlocks, 0, sizeof(sharedBlocks));
    sharedNext = sharedLive = sharedFrees = sharedBadFrees = sharedGiven = 0;
    sharedScriptCount = count;
    for (i = 0; i < count; ++i)
        sharedScript[i] = i < lows ? low + i * 0x2000ULL : high + (i - lows) * 0x2000ULL;
    memset(sharedGot, 0, sizeof(sharedGot));
    memset(sharedGotVa, 0, sizeof(sharedGotVa));
    imageTraceLength = 0; imageTrace[0] = 0;
}
static unsigned long sharedTraceValue(const char *step)
{
    char key[96];
    const char *at;
    snprintf(key, sizeof(key), "WKN51R: %s ", step);
    at = strstr(imageTrace, key);
    return at ? strtoul(at + strlen(key), NULL, 16) : 0xdeadbeefUL;
}
static void allocateCompetingSlice(void)
{
    PVOID va;
    PHYSICAL_ADDRESS pa = { 0 };

    allocateShared(&handles[0], 0x1000, TRUE, &va, &pa);
    CHECK(va == contiguousBlocks[1].Address && va &&
          pa.QuadPart == contiguousBlocks[1].Physical.QuadPart);
}

static VOID lowMemoryCases(void)
{
    WK51_CHARS c = sample();
    ULONG e; unsigned selected, medium;
    PVOID va; PHYSICAL_ADDRESS pa;
    unsigned i;

    c.InitializeHandler = sharedInitialize;
    captureImageTrace = 1;

    puts("routed_shared_memory_below_1mb_held_back_during_initialize_and_freed_after");
    begin(&c);
    /* 0x8e conventional pages in 8 KB blocks, then memory above 1 MB. */
    sharedReset(80, 0xc000ULL, 71, 0x2000000ULL);
    sharedAsks = 3; sharedInitStatus = 0;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
    CHECK(sharedGiven == 3 && sharedGot[0].QuadPart == 0x2000000LL && sharedGot[1].QuadPart == 0x2002000LL &&
          sharedGot[2].QuadPart == 0x2004000LL);
    CHECK(sharedGotVa[0] == sharedBlocks[71].Address);
    /* Only the miniport's three blocks stay; all 71 held ones went back. */
    CHECK(sharedLive == 3 && sharedFrees == 71 && !sharedBadFrees);
    CHECK(sharedTraceValue("shared blocks below 1 MB held back") == 71);
    CHECK(sharedTraceValue("shared blocks below 1 MB given") == 0);
    CHECK(sharedTraceValue("first shared block at or above 1 MB") == 0x2000000UL);
    CHECK(!find(&handles[0], 1)->LowHold.Held && !find(&handles[0], 1)->LowHold.Open);
    {
        /* After Initialize: a block below 1 MB is the miniport's, unheld. */
        unsigned frees = sharedFrees;
        sharedReset(2, 0x20000ULL, 1, 0x3000000ULL);
        allocateShared(&handles[0], 0x1000, FALSE, &va, &pa);
        CHECK(va == sharedBlocks[0].Address && pa.QuadPart == 0x20000LL && sharedNext == 1);
        CHECK(sharedLive == 1 && !sharedFrees && frees == 71);
        /* Still marked initializing, but closed: nothing more is held. */
        find(&handles[0], 1)->State = INITIALIZING;
        sharedReset(2, 0x30000ULL, 1, 0x3000000ULL);
        allocateShared(&handles[0], 0x1000, FALSE, &va, &pa);
        find(&handles[0], 1)->State = LIVE;
        CHECK(pa.QuadPart == 0x30000LL && sharedNext == 1 && sharedLive == 1 && !sharedFrees);
    }
    stopAdapter(0);
    CHECK(!adapters);

    puts("routed_shared_memory_held_blocks_freed_when_initialize_fails");
    begin(&c);
    sharedReset(10, 0x10000ULL, 5, 0x4000000ULL);
    sharedAsks = 2; sharedInitStatus = WK51_FAILURE;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_FAILURE);
    CHECK(!adapters && sharedGiven == 2 && sharedGot[0].QuadPart == 0x4000000LL);
    CHECK(sharedFrees == 5 && sharedLive == 2 && !sharedBadFrees);
    CHECK(sharedTraceValue("shared blocks below 1 MB held back") == 5);
    sharedInitStatus = 0;

    puts("routed_shared_memory_bounded_retry_gives_a_low_block_past_the_bound");
    begin(&c);
    sharedReset(SHARED_SCRIPT_MAX, 0x1000ULL, SHARED_SCRIPT_MAX, 0);
    for (i = 0; i < SHARED_SCRIPT_MAX; ++i) sharedScript[i] = 0x1000ULL + (i % 128) * 0x1000ULL;
    sharedAsks = 2;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
    /* 256 held, then the 257th and 258th blocks go to the miniport. */
    CHECK(sharedNext == WKN_LOW_HOLD_MAX + 2 && sharedGiven == 2);
    CHECK(sharedGot[0].QuadPart == 0x1000LL && sharedGot[1].QuadPart == 0x2000LL);
    CHECK(sharedFrees == WKN_LOW_HOLD_MAX && sharedLive == 2 && !sharedBadFrees);
    CHECK(sharedTraceValue("shared blocks below 1 MB held back") == WKN_LOW_HOLD_MAX);
    CHECK(sharedTraceValue("shared blocks below 1 MB given") == 2);
    stopAdapter(0);

    puts("routed_shared_memory_without_a_hold_list_gives_the_low_block");
    begin(&c);
    sharedReset(4, 0x8000ULL, 2, 0x5000000ULL);
    /* The adapter exists; only the hold list cannot be made. */
    sharedAsks = 0;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
    find(&handles[0], 1)->State = INITIALIZING;
    find(&handles[0], 1)->LowHold.Open = TRUE;
    failPool = 1;
    allocateShared(&handles[0], 0x2000, TRUE, &va, &pa);
    failPool = 0;
    CHECK(va == sharedBlocks[0].Address && pa.QuadPart == 0x8000LL && sharedNext == 1 && !sharedFrees);
    CHECK(find(&handles[0], 1)->LowHold.Kept == 1 && !find(&handles[0], 1)->LowHold.Held && sharedLive == 1);
    find(&handles[0], 1)->LowHold.Open = FALSE;
    find(&handles[0], 1)->State = LIVE;
    stopAdapter(0);

    puts("routed_shared_memory_without_native_free_holds_nothing");
    begin(&c);
    sharedReset(4, 0x8000ULL, 2, 0x5000000ULL);
    sharedNoFree = 1; sharedAsks = 1;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
    CHECK(sharedGot[0].QuadPart == 0x8000LL && sharedNext == 1 && !sharedFrees && sharedLive == 1);
    sharedNoFree = 0;
    stopAdapter(0);

    puts("routed_shared_memory_exhaustion_while_holding_gives_a_held_block");
    begin(&c);
    sharedReset(6, 0x40000ULL, 5, 0);
    sharedScript[5] = 0;
    sharedAsks = 1;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
    CHECK(sharedGiven == 1 && sharedGotVa[0] &&
          (uint64_t)sharedGot[0].QuadPart < 0x100000ULL && sharedNext == 6);
    CHECK(sharedFrees == 4 && sharedLive == 1 && !sharedBadFrees);
    CHECK(sharedTraceValue("shared blocks below 1 MB held back") == 4);
    CHECK(sharedTraceValue("shared blocks below 1 MB given") == 1);
    stopAdapter(0);

    puts("routed_shared_memory_from_ntkern_slices_64k_chunks_and_holds_low_chunks");
    {
        typedef VOID (WK51_API *SHARED_FREE)(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
        SHARED_FREE freeName;
        PVOID small, eight, second, large, native;
        PHYSICAL_ADDRESS smallPa, eightPa, secondPa, largePa, nativePa;
        begin(&c);
        ntkernNames = 1;
        memset(contiguousBlocks, 0, sizeof(contiguousBlocks));
        contiguousNext = contiguousLive = contiguousFrees = contiguousBadFrees = 0;
        contiguousCount = 9;
        /* NTKERN's blocks start on 64 KB boundaries: five below 1 MB, then
         * chunks from 3050000h. */
        for (i = 0; i < 9; ++i) contiguousScript[i] = i < 5 ? 0x10000ULL + i * 0x10000ULL : 0x3000000ULL + i * 0x10000ULL;
        sharedReset(4, 0x5000000ULL, 0, 0x5000000ULL);
        sharedAsks = 3;
        CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
        /* The five low chunks went back to the VMM as Initialize returned;
         * the three 8 KB blocks are page-aligned slices of one chunk. */
        CHECK(sharedGiven == 3 && sharedGot[0].QuadPart == 0x3050000LL &&
              sharedGot[1].QuadPart == 0x3052000LL && sharedGot[2].QuadPart == 0x3054000LL);
        CHECK(sharedGotVa[0] == (PVOID)(uintptr_t)0x60050000u && sharedGotVa[2] == (PVOID)(uintptr_t)0x60054000u);
        CHECK(contiguousNext == 6 && contiguousLive == 1 && contiguousFrees == 5 && !contiguousBadFrees);
        CHECK(sharedNext == 0);
        CHECK(sharedTraceValue("contiguous blocks below 1 MB held back") == 5);
        CHECK(sharedTraceValue("first contiguous block at or above 1 MB") == 0x3050000UL);
        /* Later requests fill the same chunk without NTKERN. */
        allocateShared(&handles[0], 0x100, TRUE, &small, &smallPa);
        CHECK(smallPa.QuadPart == 0x3056000LL && small == (PVOID)(uintptr_t)0x60056000u && contiguousNext == 6);
        allocateShared(&handles[0], 0x8000, TRUE, &eight, &eightPa);
        CHECK(eightPa.QuadPart == 0x3057000LL && contiguousNext == 6);
        /* One page is left; two pages take a new chunk. */
        allocateShared(&handles[0], 0x1001, TRUE, &second, &secondPa);
        CHECK(secondPa.QuadPart == 0x3060000LL && contiguousNext == 7 && contiguousLive == 2);
        /* Past 32 KB a request keeps a block of its own. */
        allocateShared(&handles[0], 0x9000, TRUE, &large, &largePa);
        CHECK(largePa.QuadPart == 0x3070000LL && contiguousNext == 8 && contiguousLive == 3);
        /* NTKERN refuses: the native NDIS block serves. */
        contiguousScript[8] = 0;
        allocateShared(&handles[0], 0x10000, TRUE, &native, &nativePa);
        CHECK(native == sharedBlocks[0].Address && nativePa.QuadPart == 0x5000000LL && sharedNext == 1);
        /* The free: each block back where it came from, a chunk once its
         * last slice is free. */
        freeName = (SHARED_FREE)routedName("ndis.sys", "NdisMFreeSharedMemory");
        CHECK(freeName == (SHARED_FREE)freeShared);
        freeName(&handles[0], 0x10000, TRUE, native, nativePa);
        CHECK(sharedFrees == 1 && !sharedLive && contiguousFrees == 5);
        freeName(&handles[0], 0x2000, TRUE, sharedGotVa[0], sharedGot[0]);
        freeName(&handles[0], 0x2000, TRUE, sharedGotVa[1], sharedGot[1]);
        freeName(&handles[0], 0x100, TRUE, small, smallPa);
        freeName(&handles[0], 0x8000, TRUE, eight, eightPa);
        CHECK(contiguousFrees == 5 && contiguousLive == 3);
        /* The newest chunk with room serves first. */
        allocateShared(&handles[0], 0x2000, TRUE, &small, &smallPa);
        CHECK(smallPa.QuadPart == 0x3062000LL && contiguousNext == 9);
        freeName(&handles[0], 0x2000, TRUE, small, smallPa);
        freeName(&handles[0], 0x2000, TRUE, sharedGotVa[2], sharedGot[2]);
        CHECK(contiguousFrees == 6 && contiguousLive == 2 && !contiguousBlocks[5].Live);
        freeName(&handles[0], 0x1001, TRUE, second, secondPa);
        CHECK(contiguousFrees == 7 && !contiguousBlocks[6].Live);
        freeName(&handles[0], 0x9000, TRUE, large, largePa);
        CHECK(!contiguousLive && !contiguousBadFrees && !ownShared && !ownPool.Chunks && sharedFrees == 1 && !sharedBadFrees);
        stopAdapter(0);

        puts("routed_shared_memory_from_ntkern_held_chunks_freed_when_initialize_fails");
        begin(&c);
        memset(contiguousBlocks, 0, sizeof(contiguousBlocks));
        contiguousNext = contiguousLive = contiguousFrees = 0;
        contiguousCount = 6;
        for (i = 0; i < 6; ++i) contiguousScript[i] = i < 4 ? 0x20000ULL + i * 0x10000ULL : 0x4000000ULL + i * 0x10000ULL;
        sharedReset(1, 0x5000000ULL, 0, 0x5000000ULL);
        sharedAsks = 1; sharedInitStatus = WK51_FAILURE;
        CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_FAILURE);
        CHECK(contiguousFrees == 4 && contiguousLive == 1 && sharedNext == 0);
        CHECK(sharedGot[0].QuadPart == 0x4040000LL);
        CHECK(sharedTraceValue("contiguous blocks below 1 MB held back") == 4);
        freeName(&handles[0], 0x2000, TRUE, sharedGotVa[0], sharedGot[0]);
        CHECK(!contiguousLive && !ownShared && !ownPool.Chunks);

        puts("routed_shared_memory_from_ntkern_large_request_keeps_its_own_block");
        begin(&c);
        memset(contiguousBlocks, 0, sizeof(contiguousBlocks));
        contiguousNext = contiguousLive = contiguousFrees = 0;
        contiguousCount = 2;
        contiguousScript[0] = 0x30000ULL;
        contiguousScript[1] = 0x4100000ULL;
        sharedReset(1, 0x5000000ULL, 0, 0x5000000ULL);
        sharedAsks = 1; sharedAskBytes = 0x101000; sharedInitStatus = 0;
        CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
        CHECK(sharedGot[0].QuadPart == 0x4100000LL && contiguousNext == 2 && contiguousLive == 1 && !ownPool.Chunks);
        freeName(&handles[0], 0x101000, TRUE, sharedGotVa[0], sharedGot[0]);
        CHECK(!contiguousLive && !ownShared && !contiguousBadFrees);
        stopAdapter(0);
        sharedAskBytes = 0x2000;
        sharedInitStatus = 0;
        ntkernNames = 0;
    }

    puts("routed_shared_memory_discards_fresh_chunk_when_another_caller_lists_one");
    {
        WKN_CHUNK *chunk;
        ULONG pages;
        int poolBefore;
        begin(&c);
        sharedReset(0, 0, 0, 0);
        sharedAsks = 0;
        startAdapter(0);
        CHECK(!ownPool.Chunks && !ownShared);
        poolBefore = allocations;
        ntkernNames = 1;
        memset(contiguousBlocks, 0, sizeof(contiguousBlocks));
        contiguousNext = contiguousLive = contiguousFrees = contiguousBadFrees = 0;
        contiguousCount = 0;
        va = &c;
        CHECK(!WknChunkSlice(&ownPool, &lock, NULL, ownAllocate, ownFree, WK51_TAG, 0, TRUE,
                             &chunk, &pages, &va, &pa) && va == &c && !ownPool.Chunks && !contiguousNext);

        contiguousCount = 2;
        contiguousScript[0] = 0x4210000ULL;
        contiguousScript[1] = 0x4200000ULL;

        /* The outer call has dropped the lock while taking its fresh chunk.
         * Let the inner call list a chunk before the outer call relocks. */
        contiguousAllocateHook = allocateCompetingSlice;
        allocateShared(&handles[0], 0x1000, TRUE, &va, &pa);
        CHECK(!contiguousAllocateHook && contiguousNext == 2 && !sharedNext);
        CHECK(contiguousBlocks[1].Address &&
              va == (PUCHAR)contiguousBlocks[1].Address + 0x1000 &&
              pa.QuadPart == contiguousBlocks[1].Physical.QuadPart + 0x1000);
        CHECK(ownPool.Chunks && !ownPool.Chunks->Next && ownPool.Chunks->Address == contiguousBlocks[1].Address);
        CHECK(contiguousFrees == 1 && !contiguousBadFrees && contiguousLive == 1 &&
              !contiguousBlocks[0].Live && contiguousBlocks[1].Live);
        CHECK(allocations == poolBefore + 3); /* two slice nodes and the listed chunk node */

        freeShared(&handles[0], 0x1000, TRUE, va, pa);
        freeShared(&handles[0], 0x1000, TRUE, contiguousBlocks[1].Address, contiguousBlocks[1].Physical);
        CHECK(contiguousFrees == contiguousNext && !contiguousLive && !contiguousBadFrees);
        CHECK(!ownPool.Chunks && !ownShared && allocations == poolBefore && !sharedBadFrees);
        ntkernNames = 0;
        stopAdapter(0);
    }

    puts("routed_shared_memory_failure_passes_through");
    begin(&c);
    sharedReset(1, 0, 0, 0);
    sharedScript[0] = 0;
    sharedAsks = 1;
    CHECK(registered.InitializeHandler(&e, &selected, &medium, 1, &handles[0], NULL) == WK51_OK);
    CHECK(!sharedGiven && !sharedGotVa[0] && sharedNext == 1);
    stopAdapter(0);
    sharedAsks = 0;
    captureImageTrace = 0;
    nativeLease = NULL;
}
#endif
static VOID usbPipeCases(void)
{
    typedef WK51_USB_SELECT *(WK51_API *CREATE)(PVOID, PVOID);
    USB_REQUEST q, before; CREATE ex, decorated, plain;
    WK51_USB_INTERFACE *a = usbFace(&q, 0), *b = usbFace(&q, USB_FACE(2));
    WK51_CHARS c = sample(); size_t end;
    WK51_USB_LIST list[] = { { usbConfig + 9, a }, { usbConfig + 37, b }, { NULL, NULL } };
    puts("usb_request_pipes_take_64k_where_lower_and_nothing_else_changes"); begin(&c);
    end = usbSample(&q); a->Pipes[1].MaximumTransferSize = 0x20000; before = q;
    Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 0x20000);
    CHECK(b->Pipes[0].MaximumTransferSize == 0x10000 && usbTailKept(&q, end));
    /* Nothing but the two sizes differs. */
    a->Pipes[0].MaximumTransferSize = 4096; b->Pipes[0].MaximumTransferSize = 4096;
    CHECK(!memcmp(&q, &before, sizeof(q)));
    Wk51WidenPipes(NULL, usbConfigBulk);
    /* Another function's request is not read as a configuration. */
    end = usbSample(&q); q.Urb.Function = 1; before = q; Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    /* A header shorter than one interface, and one ending inside the second. */
    end = usbSample(&q); q.Urb.Length = (USHORT)(USB_HEAD + USB_FACE(0) - 1); before = q; Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    end = usbSample(&q); q.Urb.Length = (USHORT)(end - 1); before = q;
    Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    /* An interface length of nothing or less than its head ends the walk. */
    end = usbSample(&q); a->Length = 0; before = q; Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    end = usbSample(&q); a->Length = (USHORT)(USB_FACE(0) - 1); before = q; Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    /* A count above what the interface's length holds, and one below it. */
    end = usbSample(&q); a->NumberOfPipes = 0xffffffffUL; b->NumberOfPipes = 0; before = q;
    Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    end = usbSample(&q); a->NumberOfPipes = 1; before = q;
    Wk51WidenPipes(&q.Urb, usbConfigBulk);
    CHECK(!memcmp(&q, &before, sizeof(q)));

    puts("usb_request_pipes_widen_bulk_only_by_the_configuration_descriptor");
    /* The interrupt pipe keeps the system's size; the class descriptor
     * between the endpoints is not counted as a pipe. */
    end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, usbConfig);
    CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 4096);
    CHECK(b->Pipes[0].MaximumTransferSize == 0x10000 && usbTailKept(&q, end));
    a->Pipes[0].MaximumTransferSize = 4096; b->Pipes[0].MaximumTransferSize = 4096;
    CHECK(!memcmp(&q, &before, sizeof(q)));
    /* No descriptor, another descriptor type, and an interface or setting
     * the descriptor lacks: nothing is raised. */
    end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, NULL);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, usbConfig + 9);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    end = usbSample(&q); a->AlternateSetting = 1; b->InterfaceNumber = 2; before = q;
    Wk51WidenPipes(&q.Urb, usbConfig);
    CHECK(!memcmp(&q, &before, sizeof(q)));
    {
        /* A total length ending before interface 1's endpoint, and an
         * pipe count that exceeds the descriptor's endpoint count: either
         * invalidates the whole request. */
        UCHAR cut[sizeof(usbConfig)];
        memcpy(cut, usbConfig, sizeof(cut)); cut[2] = 53 - 7;
        end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, cut);
        CHECK(!memcmp(&q, &before, sizeof(q)));
        static const UCHAR one[] = { 9, 2, 41, 0, 2, 1, 0, 0x80, 50,
            9, 4, 0, 0, 1, 0xff, 0xff, 0, 0,  7, 5, 0x81, 2, 0, 2, 0,
            9, 4, 1, 0, 1, 0xff, 0, 0, 0,  7, 5, 0x02, 2, 0, 2, 0 };
        end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, one);
        CHECK(!memcmp(&q, &before, sizeof(q)));
        /* A descriptor length of 0 or past the total ends the walk. */
        memcpy(cut, usbConfig, sizeof(cut)); cut[18] = 0;
        end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, cut);
        CHECK(!memcmp(&q, &before, sizeof(q)));
        memcpy(cut, usbConfig, sizeof(cut)); cut[46] = 8;
        end = usbSample(&q); before = q; Wk51WidenPipes(&q.Urb, cut);
        CHECK(!memcmp(&q, &before, sizeof(q)));
    }

    {
        /* Both copies of interface 1 have zero endpoints so only the
         * duplicate check prevents widening interface 0's bulk pipes. */
        static const UCHAR duplicate[] = { 9, 2, 50, 0, 2, 1, 0, 0x80, 50,
            9, 4, 0, 0, 2, 0xff, 0xff, 0, 0,  7, 5, 0x81, 2, 0, 2, 0,  7, 5, 0x83, 2, 0, 2, 0,
            9, 4, 1, 0, 0, 0xff, 0, 0, 0,
            9, 4, 1, 0, 0, 0xff, 0, 0, 0 };
        q.Urb.Length = (USHORT)(usbSample(&q) - sizeof(WK51_USB_PIPE));
        b->Length = (USHORT)USB_FACE(0); b->NumberOfPipes = 0;
        before = q; Wk51WidenPipes(&q.Urb, duplicate);
        CHECK(!memcmp(&q, &before, sizeof(q)));
    }

    {
        /* Interface 0: interrupt then isochronous; interface 1: bulk. The
         * count of endpoints starts again at each interface, and only the
         * bulk pipe is raised. */
        static const UCHAR types[] = { 9, 2, 48, 0, 2, 1, 0, 0x80, 50,
            9, 4, 0, 0, 2, 0xff, 0xff, 0, 0,  7, 5, 0x83, 3, 8, 0, 8,  7, 5, 0x84, 1, 0, 2, 1,
            9, 4, 1, 0, 1, 0xff, 0, 0, 0,  7, 5, 0x02, 2, 0, 2, 0 };
        end = usbSample(&q); Wk51WidenPipes(&q.Urb, types);
        CHECK(a->Pipes[0].MaximumTransferSize == 4096 && a->Pipes[1].MaximumTransferSize == 4096);
        CHECK(b->Pipes[0].MaximumTransferSize == 0x10000);
        /* An alternate setting of the same interface with its own
         * endpoints: the request's setting picks them. */
        {
            static const UCHAR alternates[] = { 9, 2, 71, 0, 2, 1, 0, 0x80, 50,
                9, 4, 0, 0, 2, 0xff, 0xff, 0, 0,  7, 5, 0x83, 3, 8, 0, 8,  7, 5, 0x84, 3, 8, 0, 8,
                9, 4, 0, 1, 2, 0xff, 0xff, 0, 0,  7, 5, 0x81, 2, 0, 2, 0,  7, 5, 0x82, 2, 0, 2, 0,
                9, 4, 1, 0, 1, 0xff, 0xff, 0, 0,  7, 5, 0x02, 2, 0, 2, 0 };
            end = usbSample(&q); Wk51WidenPipes(&q.Urb, alternates);
            CHECK(a->Pipes[0].MaximumTransferSize == 4096 && a->Pipes[1].MaximumTransferSize == 4096);
            end = usbSample(&q); a->AlternateSetting = 1; Wk51WidenPipes(&q.Urb, alternates);
            CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 0x10000);
            CHECK(b->Pipes[0].MaximumTransferSize == 0x10000);
        }
    }

    puts("usb_request_builders_stand_in_front_of_the_systems_by_name");
#ifdef WK51_ROUTE_9X
    nativeLease = (PVOID)0x9123;
#endif
    ex = (CREATE)routedName("USBD.SYS", "USBD_CreateConfigurationRequestEx");
    decorated = (CREATE)routedName("usbd.sys", "_USBD_CreateConfigurationRequestEx@8");
    plain = (CREATE)routedName("usbd.sys", "USBD_CreateConfigurationRequest");
    CHECK(ex && ex != (CREATE)systemRequestEx);
    CHECK(routedName("usbd.sys", "UsbOnly") == (PVOID)0x2468);
    /* The names are usbd.sys's alone. */
    CHECK(tableAddress(Wk51Overrides, Wk51OverrideCount, "USBD_CreateConfigurationRequestEx") == NULL);
    CHECK(routineAddress(&(UNICODE_STRING){ 66, 66, L"USBD_CreateConfigurationRequestEx" }) == NULL);
    if (ex) {
        end = usbSample(&q); usbBuilt = &q.Urb; q.Urb.ConfigurationDescriptor = (PVOID)usbConfig; usbCreatesEx = 0;
        CHECK(ex((PVOID)usbConfig, list) == &q.Urb && usbCreatesEx == 1 && usbFirst == usbConfig && usbSecond == list);
        CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 4096);
        CHECK(b->Pipes[0].MaximumTransferSize == 0x10000);
        usbBuilt = NULL; CHECK(ex((PVOID)usbConfig, list) == NULL && usbCreatesEx == 2);
    }
#ifdef WK51_ROUTE_9X
    /* A name the running system lacks is left to fail the bind. */
    CHECK(!decorated && !plain);
    /* 98 Second Edition: the decorated name alone, which calls the
     * system's decorated export; the plain one fails the bind. */
    usbDecoratedOnly = 1;
    decorated = (CREATE)routedName("usbd.sys", "_USBD_CreateConfigurationRequestEx@8");
    CHECK(decorated && decorated != (CREATE)systemRequestDecorated);
    CHECK(routedName("usbd.sys", "USBD_CreateConfigurationRequestEx") == NULL);
    if (decorated) {
        end = usbSample(&q); usbBuilt = &q.Urb; q.Urb.ConfigurationDescriptor = (PVOID)usbConfig; usbCreatesEx = usbCreatesDecorated = 0;
        CHECK(decorated((PVOID)usbConfig, list) == &q.Urb && usbCreatesDecorated == 1 && usbCreatesEx == 0);
        CHECK(usbFirst == usbConfig && usbSecond == list);
        CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 4096);
        CHECK(b->Pipes[0].MaximumTransferSize == 0x10000);
        usbBuilt = NULL;
    }
    usbDecoratedOnly = 0;
    nativeLease = NULL;
    CHECK(routedName("usbd.sys", "USBD_CreateConfigurationRequestEx") == NULL);
#else
    CHECK(decorated && decorated != ex && decorated != (CREATE)systemRequestDecorated);
    CHECK(plain && plain != ex && plain != (CREATE)systemRequest);
    if (decorated) {
        /* The decorated name calls the system's decorated export. */
        end = usbSample(&q); usbBuilt = &q.Urb; q.Urb.ConfigurationDescriptor = (PVOID)usbConfig; usbCreatesEx = usbCreatesDecorated = 0;
        CHECK(decorated((PVOID)usbConfig, list) == &q.Urb && usbCreatesDecorated == 1 && usbCreatesEx == 0);
        CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 4096);
        usbBuilt = NULL;
    }
    if (plain) {
        end = usbSample(&q); usbBuilt = &q.Urb; q.Urb.ConfigurationDescriptor = (PVOID)usbConfig; usbCreates = 0;
        CHECK(plain((PVOID)usbConfig, &end) == &q.Urb && usbCreates == 1 && usbFirst == usbConfig && usbSecond == &end);
        CHECK(a->Pipes[0].MaximumTransferSize == 0x10000 && a->Pipes[1].MaximumTransferSize == 4096);
        CHECK(b->Pipes[0].MaximumTransferSize == 0x10000);
        usbBuilt = NULL;
    }
#endif
}
#endif
#ifdef WK51_ROUTE_9X
static VOID routedTimerCases(void)
{
    typedef VOID (WK51_API *SET)(PVOID, unsigned);
    struct nativeTimer *m = &nativeTimers[0];
    WKN_NDIS_TIMER *n = &ordinaryTimer;
    WK51_CHARS c = sample(); SET set, mset, periodic;
    puts("routed_timer_set_replaces_a_pending_set_as_windows_2000_and_xp"); begin(&c);
    memset(m, 0, sizeof(*m)); memset(n, 0, sizeof(*n)); memset(&ordinaryArm, 0, sizeof(ordinaryArm));
    nativeLease = (PVOID)0x9123;
    set = (SET)routedName("ndis.sys", "NdisSetTimer");
    mset = (SET)routedName("ndis.sys", "NdisMSetTimer");
    periodic = (SET)routedName("ndis.sys", "NdisMSetPeriodicTimer");
    CHECK(set && periodic);
    if (!set || !periodic) { nativeLease = NULL; return; }
    Wk51InitializeTimer(&m->Timer, &handles[0], (PVOID)miniVoid, m);
    /* rtux86xp: a zero-delay set, then the 500 ms poll on the same timer. */
    set(&m->Timer, 0); periodic(&m->Timer, 500);
    CHECK(m->Armed && m->Delay == 500 && m->Period == 500);
    set(&m->Timer, 20);
    CHECK(m->Armed && m->Delay == 20 && !m->Period);
    CHECK(mset != NULL);    /* The XP DDK export is absent from 98 SE's NDIS.VXD. */
    if (mset) mset(&m->Timer, 30);
    CHECK(m->Armed && m->Delay == 30 && !m->Period);
    periodic(&m->Timer, 100); periodic(&m->Timer, 200);
    CHECK(m->Armed && m->Delay == 200 && m->Period == 200);
    set(n, 0); set(n, 7);
    CHECK(ordinaryArm.Armed && ordinaryArm.Delay == 7 && !ordinaryArm.Period);
    n->Dpc.DeferredRoutine = (PVOID)0x1111; Wk51SetTimerEx(n, 9, n);
    CHECK(ordinaryArm.Armed && ordinaryArm.Delay == 9 && n->Dpc.DeferredContext == n);
    CHECK(routineAddress(&(UNICODE_STRING){ 24, 24, L"NdisSetTimer" }) == (PVOID)set);
    nativeLease = NULL;
}
#endif
#ifdef WK51_ROUTE_9X
static VOID WK51_API nativeTimerFired(PVOID a, PVOID context, PVOID b, PVOID c)
{
    struct nativeTimer *t = context;
    CHECK(!a && !b && !c && (t == &nativeTimers[0] || t == &nativeTimers[1]));
    ++t->Fires;
}

static VOID expireNativeTimer(struct nativeTimer *t)
{
    typedef VOID (WK51_API *FIRE)(PVOID, PVOID, PVOID, PVOID);
    if (!t->Armed) return;
    t->Armed = t->Period != 0;
    ((FIRE)t->Timer.MiniportTimerFunction)(NULL, t->Timer.MiniportTimerContext, NULL, NULL);
}

static VOID periodicReplacementCases(void)
{
    typedef VOID (WK51_API *SET)(WKN_MINIPORT_TIMER *, unsigned);
    typedef VOID (WK51_API *SET_ONCE)(WKN_NDIS_TIMER *, unsigned);
    typedef VOID (WK51_API *CANCEL)(WKN_MINIPORT_TIMER *, PBOOLEAN);
    WKPB_RESOLVER r[WK51_RESOLVER_CAP];
    struct nativeTimer *first = &nativeTimers[0], *second = &nativeTimers[1];
    SET setPeriod;
    SET_ONCE setOnce;
    CANCEL cancel;
    WK51_CHARS c = sample();
    BOOLEAN cancelled = FALSE;
    PVOID routine;
    unsigned count;

    puts("routed_periodic_timer_replaces_pending_arm");
    count = Wk51Resolvers(r);
    assert(count <= WK51_RESOLVER_CAP);
    CHECK(count == 6);
    setPeriod = (SET)tableAddress(r[0].Table, r[0].Count, "NdisMSetPeriodicTimer");
    setOnce = (SET_ONCE)tableAddress(r[0].Table, r[0].Count, "NdisSetTimer");
    cancel = (CANCEL)tableAddress(r[0].Table, r[0].Count, "NdisMCancelTimer");
    assert(setPeriod && setOnce && cancel);
    memset(nativeTimers, 0, sizeof(nativeTimers));
    begin(&c);
    attributes = WK51_SURPRISE_OK;
    startAdapter(0);
    Wk51InitializeTimer(&first->Timer, &handles[0], (PVOID)nativeTimerFired, first);
    Wk51InitializeTimer(&second->Timer, &handles[1], (PVOID)nativeTimerFired, second);
    routine = first->Timer.Dpc.DeferredRoutine;

    CHECK(!timers);
    setOnce((WKN_NDIS_TIMER *)&first->Timer, 0);
    CHECK(first->Armed && !first->Period);
    setPeriod(&first->Timer, 500);
    CHECK(first->Armed && first->Period == 500);
    expireNativeTimer(first);
    expireNativeTimer(first);
    CHECK(first->Fires == 2);
    CHECK(first->Timer.Dpc.DeferredRoutine == routine &&
          first->Timer.Dpc.DeferredContext == &first->Timer);
    CHECK(first->Timer.Miniport == &handles[0] && first->Timer.MiniportTimerContext == first);

    setPeriod(&second->Timer, 250);
    CHECK(second->Armed && second->Period == 250);
    setPeriod(&first->Timer, 750);
    CHECK(first->Armed && first->Period == 750);
    CHECK(second->Armed && second->Period == 250);
    expireNativeTimer(second);
    CHECK(second->Fires == 1);

    setPeriod(&first->Timer, 0);
    CHECK(first->Sets == 3 && first->LastPeriod == 0 && first->Cancels == 3);
    CHECK(first->Armed && !first->Period && first->Delay == 0);
    cancel(&first->Timer, &cancelled);
    CHECK(cancelled);
    expireNativeTimer(first);
    expireNativeTimer(second);
    CHECK(first->Fires == 2 && second->Fires == 2);
    stopAdapter(0);
}
#endif


#if defined(WK51_USBD) && !defined(WK51_WDF)
#define TEST_SELECT_HEADER offsetof(struct _URB_SELECT_CONFIGURATION, Interface)
#define TEST_INTERFACE_HEADER offsetof(USBD_INTERFACE_INFORMATION, Pipes)
#define TEST_FIRST_SIZE (TEST_INTERFACE_HEADER + 2 * sizeof(USBD_PIPE_INFORMATION))
#define TEST_SECOND_SIZE (TEST_INTERFACE_HEADER + 2 * sizeof(USBD_PIPE_INFORMATION))
static union {
    URB Alignment;
    unsigned char Bytes[TEST_SELECT_HEADER + TEST_FIRST_SIZE + TEST_SECOND_SIZE];
} usbSelection;
static struct {
    USB_CONFIGURATION_DESCRIPTOR Config;
    USB_INTERFACE_DESCRIPTOR First;
    USB_ENDPOINT_DESCRIPTOR In, Out;
    USB_INTERFACE_DESCRIPTOR Second;
    USB_ENDPOINT_DESCRIPTOR Interrupt, Isochronous;
} usbDescriptors = {
    .Config = { .bLength = 9, .bDescriptorType = 2, .wTotalLength = sizeof(usbDescriptors),
                .bNumInterfaces = 2, .bConfigurationValue = 1 },
    .First = { .bLength = 9, .bDescriptorType = 4, .bNumEndpoints = 2 },
    .In = { 7, 5, 0x81, 2, 64, 0 },
    .Out = { 7, 5, 0x02, 2, 64, 0 },
    .Second = { .bLength = 9, .bDescriptorType = 4, .bInterfaceNumber = 1, .bNumEndpoints = 2 },
    .Interrupt = { 7, 5, 0x83, 3, 8, 1 },
    .Isochronous = { 7, 5, 0x84, 1, 64, 1 }
};
static USBD_INTERFACE_LIST_ENTRY usbList[] = {
    { &usbDescriptors.First, NULL }, { &usbDescriptors.Second, NULL }, { NULL, NULL }
};
static unsigned usbFixtureCreates, usbLowerCalls;
static ULONG usbSelectedCap;
static PURB usbCreateResult;

static PURB WK51_API nativeUsbCreate(PUSB_CONFIGURATION_DESCRIPTOR config,
                                    PUSBD_INTERFACE_LIST_ENTRY list)
{
    ++usbFixtureCreates;
    CHECK(config == &usbDescriptors.Config && list == usbList);
    list[0].Interface = (PVOID)(usbSelection.Bytes + TEST_SELECT_HEADER);
    list[1].Interface = (PVOID)(usbSelection.Bytes + TEST_SELECT_HEADER + TEST_FIRST_SIZE);
    return usbCreateResult;
}

static void usbConfigFixture(void)
{
    PURB urb = (PURB)usbSelection.Bytes;
    PUSBD_INTERFACE_INFORMATION first, second;
    memset(&usbSelection, 0, sizeof(usbSelection));
    usbCreateResult = urb;
    urb->UrbHeader.Length = sizeof(usbSelection.Bytes);
    urb->UrbHeader.Function = URB_FUNCTION_SELECT_CONFIGURATION;
    urb->UrbSelectConfiguration.ConfigurationDescriptor = &usbDescriptors.Config;
    first = &urb->UrbSelectConfiguration.Interface;
    second = (PVOID)(usbSelection.Bytes + TEST_SELECT_HEADER + TEST_FIRST_SIZE);
    first->Length = TEST_FIRST_SIZE;
    second->Length = TEST_SECOND_SIZE;
    first->NumberOfPipes = second->NumberOfPipes = 2;
    second->InterfaceNumber = 1;
    first->Pipes[0].MaximumTransferSize = first->Pipes[1].MaximumTransferSize = 4096;
    second->Pipes[0].MaximumTransferSize = second->Pipes[1].MaximumTransferSize = 4096;
    /* The native constructor doesn't fill the output endpoint and type fields. */
}

static NTSTATUS usbFakeLower(PURB urb)
{
    ++usbLowerCalls;
    if (urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION) {
        usbSelectedCap = urb->UrbSelectConfiguration.Interface.Pipes[0].MaximumTransferSize;
        return STATUS_SUCCESS;
    }
    CHECK(urb->UrbHeader.Function == URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER);
    CHECK(urb->UrbBulkOrInterruptTransfer.TransferBufferMDL == NULL);
    CHECK(urb->UrbBulkOrInterruptTransfer.TransferBuffer != NULL);
    if (urb->UrbBulkOrInterruptTransfer.TransferFlags & USBD_TRANSFER_DIRECTION_IN) {
        CHECK(urb->UrbBulkOrInterruptTransfer.TransferFlags == 3);
        if (urb->UrbBulkOrInterruptTransfer.TransferBufferLength > usbSelectedCap)
            return STATUS_INVALID_PARAMETER;
    }
    return WK51_PENDING;
}

static VOID usbConfigCases(void)
{
    typedef PURB (WK51_API *CREATE)(PUSB_CONFIGURATION_DESCRIPTOR, PUSBD_INTERFACE_LIST_ENTRY);
    WKPB_RESOLVER r[WK51_RESOLVER_CAP];
    const char *names[] = { "USBD_CreateConfigurationRequestEx",
                            "_USBD_CreateConfigurationRequestEx@8", "UsbOnly" };
    PVOID addresses[3] = { NULL, NULL, NULL };
    PURB urb;
    URB transfer = {0};
    unsigned char expected[sizeof(usbSelection.Bytes)];
    PUSBD_INTERFACE_INFORMATION first, second;
    unsigned i, j, n = Wk51Resolvers(r);

    puts("usb_configuration_caps_and_native_receive");
    usbConfigActive = 1;
    for (i = 0; i < 3; ++i) {
        for (j = 0; j < n && !addresses[i]; ++j) {
            if (r[j].Callback)
                addresses[i] = r[j].Callback(r[j].Context, "usbd.sys", names[i], 0);
            else if (r[j].Module && !strcmp(r[j].Module, "usbd.sys"))
                addresses[i] = tableAddress(r[j].Table, r[j].Count, names[i]);
        }
    }
    assert(addresses[0] && addresses[1]);
    CHECK(addresses[2] == (PVOID)0x2468);
    transfer.UrbHeader.Function = URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER;
    transfer.UrbBulkOrInterruptTransfer.TransferFlags = 3;
    transfer.UrbBulkOrInterruptTransfer.TransferBuffer = expected;
    transfer.UrbBulkOrInterruptTransfer.TransferBufferLength = 49152;

    usbConfigFixture();
    urb = nativeUsbCreate(&usbDescriptors.Config, usbList);
    CHECK(usbFakeLower(urb) == STATUS_SUCCESS && usbSelectedCap == 4096);
    CHECK(usbFakeLower(&transfer) == STATUS_INVALID_PARAMETER);

    usbConfigFixture();
#ifdef WK51_TRACE_USB
    usbDebugLength = 0;
    usbDebug[0] = 0;
    captureUsbDebug = 1;
#endif
    urb = ((CREATE)addresses[0])(&usbDescriptors.Config, usbList);
#ifdef WK51_TRACE_USB
    captureUsbDebug = 0;
    CHECK(strstr(usbDebug, "pipe=0 ep=81 type=2 default=4096 cap=65536\n"));
    CHECK(strstr(usbDebug, "pipe=0 ep=83 type=3 default=4096 cap=4096\n"));
    CHECK(strstr(usbDebug, "pipe=1 ep=84 type=1 default=4096 cap=4096\n"));
#endif
    CHECK(urb == (PURB)usbSelection.Bytes && usbFixtureCreates == 2);
    first = usbList[0].Interface; second = usbList[1].Interface;
    CHECK(first->Pipes[0].MaximumTransferSize == 65536);
    CHECK(first->Pipes[1].MaximumTransferSize == 65536);
    CHECK(second->Pipes[0].MaximumTransferSize == 4096);
    CHECK(second->Pipes[1].MaximumTransferSize == 4096);
    CHECK(usbFakeLower(urb) == STATUS_SUCCESS && usbSelectedCap == 65536);
    CHECK(usbFakeLower(&transfer) == WK51_PENDING);
    transfer.UrbBulkOrInterruptTransfer.TransferFlags = 0;
    transfer.UrbBulkOrInterruptTransfer.TransferBufferLength = 350;
    CHECK(usbFakeLower(&transfer) == WK51_PENDING && usbLowerCalls == 5);
    first->Pipes[0].MaximumTransferSize = 8192;
    CHECK(usbFakeLower(urb) == STATUS_SUCCESS && usbSelectedCap == 8192);

    usbConfigFixture();
    first->Pipes[0].MaximumTransferSize = 131072;
    CHECK(((CREATE)addresses[1])(&usbDescriptors.Config, usbList) == (PURB)usbSelection.Bytes);
    CHECK(first->Pipes[0].MaximumTransferSize == 131072 && usbFixtureCreates == 3);

    usbConfigFixture();
    CHECK(first->Pipes[0].MaximumTransferSize == 4096);
    CHECK(((CREATE)addresses[1])(&usbDescriptors.Config, usbList) == (PURB)usbSelection.Bytes);
    CHECK(first->Pipes[0].MaximumTransferSize == 65536 && usbFixtureCreates == 4);

    puts("usb_configuration_malformed_passes_through");
    for (i = 0; i < 9; ++i) {
        usbConfigFixture();
        urb = (PURB)usbSelection.Bytes;
        switch (i) {
        case 0: --urb->UrbHeader.Length; break;
        case 1: second->Length = 0; break;
        case 2: second->NumberOfPipes = (ULONG)-1; break;
        case 3: --second->Length; break;
        case 4: usbDescriptors.Isochronous.bLength = 0; break;
        case 5: usbList[1].InterfaceDescriptor = NULL; break;
        case 6: usbList[1].InterfaceDescriptor = &usbDescriptors.First; break;
        case 7: urb->UrbSelectConfiguration.ConfigurationDescriptor = NULL; break;
        case 8: usbList[2].InterfaceDescriptor = &usbDescriptors.Second; break;
        }
        memcpy(expected, usbSelection.Bytes, sizeof(expected));
        CHECK(((CREATE)addresses[0])(&usbDescriptors.Config, usbList) == urb);
        CHECK(!memcmp(expected, usbSelection.Bytes, sizeof(expected)));
        usbDescriptors.Isochronous.bLength = sizeof(USB_ENDPOINT_DESCRIPTOR);
        usbList[1].InterfaceDescriptor = &usbDescriptors.Second;
        usbList[2].InterfaceDescriptor = NULL;
    }
    usbCreateResult = NULL;
    CHECK(((CREATE)addresses[0])(&usbDescriptors.Config, usbList) == NULL && usbFixtureCreates == 14);
    usbConfigActive = 0;
}
#endif


#ifdef WK51_TRACE_USB
_Static_assert(offsetof(TRACE_STACK_LOCATION, Parameters.Others.Argument1) == 4,
    "x86 IO_STACK_LOCATION argument offset");
_Static_assert(offsetof(TRACE_STACK_LOCATION, Parameters.DeviceIoControl.IoControlCode) == 12,
    "x86 IO_STACK_LOCATION control code offset");

static VOID usbTraceCases(void)
{
    typedef NTSTATUS (FASTCALL *CALL)(PDEVICE_OBJECT, PIRP);
    typedef VOID (WK51_API *SET)(WKN_NDIS_TIMER *, unsigned);
    struct usbPage { IRP Request; TRACE_STACK_LOCATION Stack; URB Urb; } *page;
    const NTSTATUS statuses[] = { STATUS_SUCCESS, WK51_PENDING, STATUS_INVALID_PARAMETER };
    const ULONG flags[] = { 0, 0, 3 };
    WKPB_RESOLVER r[WK51_RESOLVER_CAP];
    WKN_MINIPORT_TIMER timer;
    MDL mdl;
    char expected[1024];
    CALL call = NULL;
    SET set;
    unsigned count, i, before;

    puts("usb_trace_forwards_control_bulk_out_and_bulk_in");
    count = Wk51Resolvers(r);
    assert(count <= WK51_RESOLVER_CAP);
    CHECK(count == 7);
    for (i = 0; i < count && !call; ++i) {
        if (r[i].Callback)
            call = (CALL)r[i].Callback(r[i].Context, "ntoskrnl.exe", "IofCallDriver", 0);
    }
    assert(call);
    usbPageSize = (size_t)sysconf(_SC_PAGESIZE);
    assert(usbPageSize >= sizeof(*page));
    page = mmap(NULL, usbPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(page != MAP_FAILED);
    usbTraceRequest = &page->Request;
    captureUsbDebug = 1;
    for (i = 0; i < 3; ++i) {
        usbDebugLength = 0;
        usbDebug[0] = 0;
        memset(page, 0, sizeof(*page));
        page->Request.Next = &page->Stack;
        page->Stack.MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
        page->Stack.Parameters.DeviceIoControl.IoControlCode = IOCTL_INTERNAL_USB_SUBMIT_URB;
        page->Stack.Parameters.Others.Argument1 = &page->Urb;
        page->Urb.UrbHeader.Length = sizeof(page->Urb.UrbBulkOrInterruptTransfer);
        if (i) page->Urb.UrbHeader.Function = URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER;
        page->Urb.UrbBulkOrInterruptTransfer.PipeHandle = &handles[i == 2];
        page->Urb.UrbBulkOrInterruptTransfer.TransferFlags = flags[i];
        page->Urb.UrbBulkOrInterruptTransfer.TransferBufferLength = 4096;
        page->Urb.UrbBulkOrInterruptTransfer.TransferBufferMDL = i == 2 ? &mdl : NULL;
        page->Urb.UrbBulkOrInterruptTransfer.TransferBuffer = i == 1 ? &timer : NULL;
        usbDispatchStatus = statuses[i];
        expected[0] = 0;
        if (i) snprintf(expected, sizeof(expected),
            "WKN51U USB dir=%lu n=1 irp=%p dev=%p pipe=%p flags=%08lx len=4096 mdl=%p va=%p\n"
            "WKN51U USB dir=%lu n=1 dispatch=%08lx\n",
            flags[i] & USBD_TRANSFER_DIRECTION_IN, (PVOID)usbTraceRequest, (PVOID)&devices[0],
            page->Urb.UrbBulkOrInterruptTransfer.PipeHandle, flags[i],
            (PVOID)page->Urb.UrbBulkOrInterruptTransfer.TransferBufferMDL,
            page->Urb.UrbBulkOrInterruptTransfer.TransferBuffer,
            flags[i] & USBD_TRANSFER_DIRECTION_IN, (ULONG)(uint32_t)statuses[i]);
        CHECK(call(&devices[0], usbTraceRequest) == statuses[i]);
        CHECK(usbCalls == i + 1 && !strcmp(usbDebug, expected));
        CHECK(mprotect(page, usbPageSize, PROT_READ | PROT_WRITE) == 0);
    }
    usbConfigFixture();
    usbSelection.Alignment.UrbSelectConfiguration.Interface.Pipes[0].MaximumTransferSize = 8192;
    page->Stack.Parameters.Others.Argument1 = usbSelection.Bytes;
    usbDebugLength = 0;
    usbDebug[0] = 0;
    usbDispatchStatus = STATUS_SUCCESS;
    CHECK(call(&devices[0], usbTraceRequest) == STATUS_SUCCESS && usbCalls == 4);
    CHECK(!strcmp(usbDebug, "WKN51U USB select if=0 alt=0 pipe=0 cap=8192\n"
                            "WKN51U USB select if=0 alt=0 pipe=1 cap=4096\n"
                            "WKN51U USB select if=1 alt=0 pipe=0 cap=4096\n"
                            "WKN51U USB select if=1 alt=0 pipe=1 cap=4096\n"));
    CHECK(munmap(page, usbPageSize) == 0);

    usbDebugLength = 0;
    usbDebug[0] = 0;
    set = (SET)tableAddress(r[0].Table, r[0].Count, "NdisSetTimer");
    assert(set);
    before = timerN;
    Wk51InitializeTimer(&timer, &handles[0], (PVOID)miniVoid, &contexts[0]);
    set((WKN_NDIS_TIMER *)&timer, 0);
    snprintf(expected, sizeof(expected),
        "WKN51U timer init timer=%p callback=%p context=%p\nWKN51U timer set timer=%p ms=0\n",
        (PVOID)&timer, (PVOID)miniVoid, (PVOID)&contexts[0], (PVOID)&timer);
    CHECK(timerN == (int)before + 1 && timer.MiniportTimerFunction == (PVOID)miniVoid);
    CHECK(!strcmp(usbDebug, expected));
    captureUsbDebug = 0;
}
#endif

static VOID resolverAndAttributesCases(void)
{
    struct { WKPB_RESOLVER entries[WK51_RESOLVER_CAP]; unsigned guard; } storage;
    WKPB_RESOLVER *r = storage.entries;
    unsigned n, kernel; WK51_CHARS c = sample(); int before;
    puts("resolver_order_entry_bounds_legacy_attributes_and_calls_only_wait"); begin(&c);
    storage.guard = 0x12345678;
    n = Wk51Resolvers(r);
    CHECK(n <= WK51_RESOLVER_CAP && storage.guard == 0x12345678);
    {
        unsigned i, j, duplicates = 0;
        for (i = 0; i < Wk51OverrideCount; ++i)
            for (j = i + 1; j < Wk51OverrideCount; ++j)
                if (!strcmp(Wk51Overrides[i].Name, Wk51Overrides[j].Name)) ++duplicates;
        CHECK(duplicates == 0);
    }
    if (n > WK51_RESOLVER_CAP || storage.guard != 0x12345678) return;
#ifdef WK51_ROUTE_9X
    CHECK(n == 6); kernel = 2;
    CHECK(r[5].Table == halFallbacks && r[5].Count == 2 && !strcmp(r[5].Module, "hal.dll"));
    CHECK(tableAddress(r[5].Table, r[5].Count, "KeLowerIrql") == (PVOID)Wk51KeLowerIrql);
    CHECK(tableAddress(r[5].Table, r[5].Count, "KeRaiseIrqlToDpcLevel") == (PVOID)Wk51KeRaiseIrqlToDpcLevel);
    CHECK(r[1].Callback == usbOverride && !r[1].Table && !r[1].Module);
    CHECK(r[kernel].Callback(NULL, "ndis.sys", "SystemOnly", 0) == (PVOID)0x1234);
    CHECK(!r[kernel].Callback(NULL, "NDIS.SYS", NULL, 1));
    CHECK(r[kernel].Callback(NULL, "NDIS.SYS", "NdisGetPoolFromPacket", 0) == (PVOID)0x1111);
    CHECK(r[kernel].Callback(NULL, "Usbd.Sys", NULL, 123) == (PVOID)0x7f12);
    CHECK(r[kernel].Callback(NULL, "NDIS.SYS", "NativeImport", 0) == (PVOID)0x5678);
    CHECK(r[kernel].Callback(NULL, "ntoskrnl.exe", "NativeImport", 0) == (PVOID)0x9abc);
    CHECK(!r[kernel].Callback(NULL, "hal.dll", "NativeImport", 0));
#elif defined(WK51_USBD)
#ifdef WK51_WDF
    CHECK(n == 8); kernel = 5;
    CHECK(r[4].Table == Wk51SystemWdf && r[4].Count == 4 && !strcmp(r[4].Module, "wdfldr.sys"));
    wdfBindCases(r, n);
#else
    CHECK(n == 7); kernel = 4;
#endif
    CHECK(r[2].Table == Wk51UsbOverrides && r[2].Count == Wk51UsbOverrideCount && !strcmp(r[2].Module, "usbd.sys"));
    CHECK(r[3].Table == Wk51SystemUsbd && r[3].Count == Wk51SystemUsbdCount && !strcmp(r[3].Module, "usbd.sys"));
    CHECK(!tableAddress(Wk51Overrides, Wk51OverrideCount, "USBD_CreateConfigurationRequestEx") &&
          !tableAddress(Wk51Kernel, Wk51KernelCount, "USBD_CreateConfigurationRequestEx"));
#else
    CHECK(n == 5); kernel = 2;
#endif
    CHECK(r[0].Table == Wk51Overrides && r[0].Count == Wk51OverrideCount && !strcmp(r[0].Module, "ndis.sys"));
#ifndef WK51_ROUTE_9X
    CHECK(r[1].Table == Wk51SystemNdis && r[1].Count == Wk51SystemNdisCount);
#endif
    CHECK(r[kernel].Callback == nativeAddress && !r[kernel].Table && !r[kernel].Module);
#ifdef WK51_ROUTE_9X
    CHECK(r[kernel + 1].Callback == routeSupplement && !r[kernel + 1].Table && !r[kernel + 1].Module);
#else
    CHECK(r[kernel + 1].Table == Wk51Supplement && r[kernel + 1].Count == Wk51SupplementCount);
#endif
    /* The stub's kernel names follow the system's lookup, so a kernel that
     * exports one keeps its own. */
    CHECK(r[kernel + 2].Table == Wk51Kernel && r[kernel + 2].Count == Wk51KernelCount &&
          !strcmp(r[kernel + 2].Module, "ntoskrnl.exe") && !r[kernel + 2].Callback);
    {
        WKN_PACKET packet;
        PVOID (WK51_API *queryPool)(WKN_PACKET *);
        memset(&packet, 0, sizeof(packet)); packet.Private.Pool = &packet;
#ifdef WK51_ROUTE_9X
        queryPool = (PVOID (WK51_API *)(WKN_PACKET *))
            r[kernel + 1].Callback(NULL, "ndis.sys", "NdisGetPoolFromPacket", 0);
#else
        queryPool = (PVOID (WK51_API *)(WKN_PACKET *))tableAddress(
            r[kernel + 1].Table, r[kernel + 1].Count, "NdisGetPoolFromPacket");
#endif
        CHECK(queryPool && queryPool(&packet) == &packet);
    }
    CHECK(!validEntry(0, 4096) && !validEntry(4096, 4096) && !validEntry(4097, 4096) && validEntry(4095, 4096));
    CHECK(tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisMSetAttributes") == (PVOID)Wk51AttributesLegacy);
    startAdapter(0); before = legacyCalls;
    Wk51AttributesLegacy(&handles[0], &contexts[0], TRUE, 0);
    CHECK(legacyCalls == before + 1 && legacyAttributes && adapters->Attributes == 8 && adapters->Context == &contexts[0]);
    Wk51AttributesLegacy(&handles[0], &contexts[0], FALSE, 0); CHECK(!adapters->Attributes);
    adapters->State = HALTING; Wk51Attributes(&handles[0], &contexts[0], 0, WK51_SURPRISE_OK, 0);
    CHECK(adapters->Attributes == WK51_SURPRISE_OK);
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
}
#endif
typedef struct { uint32_t Type, Length, Bytes, Value; } REPORT_VALUE;
static REPORT_VALUE adapterReport, machineReport;
static int machineAvailable, machineOpen, reportOpens, reportReads;
static int adapterKey, kitKey;

VOID RtlInitUnicodeString(PUNICODE_STRING name, const WCHAR *value)
{
    unsigned n = 0;
    while (value[n]) ++n;
    name->Length = n * sizeof(WCHAR);
    name->MaximumLength = name->Length + sizeof(WCHAR);
    name->Buffer = (PWSTR)value;
}

static int reportName(PUNICODE_STRING actual, const WCHAR *expected)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, expected);
    return actual->Length == name.Length && !memcmp(actual->Buffer, expected, name.Length);
}

#ifdef WK51_ROUTE_9X
/* Opens of the kit's uninstall key, where the stub reads nothing. */
static unsigned uninstallOpens;
#endif

NTSTATUS ZwOpenKey(HANDLE *key, ULONG access, OBJECT_ATTRIBUTES *oa)
{
    ++reportOpens;
    CHECK(access == KEY_READ && !oa->Root && oa->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
#ifdef WK51_ROUTE_9X
    if (routeLoading &&
        (reportName(oa->Name, L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit") ||
         reportName(oa->Name, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"))) {
        ++uninstallOpens;
        --reportOpens;
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    if (routeLoading && reportName(oa->Name,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Class\\Net\\0001")) {
        CHECK(!adapterOpen);
        adapterOpen = 1;
        *key = &adapterKey;
        --reportOpens;
        return STATUS_SUCCESS;
    }
    if (reportOpens == 1) {
        CHECK(reportName(oa->Name, L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WdmKit"));
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (reportOpens == 2) {
        CHECK(reportName(oa->Name, L"\\System\\CurrentControlSet\\Control\\WdmKit"));
        return STATUS_OBJECT_PATH_SYNTAX_BAD;
    }
    CHECK(reportName(oa->Name, L"System\\CurrentControlSet\\Control\\WdmKit"));
#else
    CHECK(reportName(oa->Name, L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WdmKit"));
#endif
    if (!machineAvailable) return STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(!machineOpen);
    machineOpen = 1;
    *key = &kitKey;
    return STATUS_SUCCESS;
}

#ifdef WK51_ROUTE_9X
/* The Net instance's DriverDesc the routed load reads (NULL: absent). */
static const WCHAR *testDescription;
static unsigned descriptionReads;
static size_t wcslen16(const WCHAR *text) { size_t n = 0; while (text[n]) ++n; return n; }
#endif
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, int kind,
                         PVOID buffer, ULONG size, PULONG returned)
{
    REPORT_VALUE *entry = key == &adapterKey ? &adapterReport : &machineReport;
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    CHECK(kind == KeyValuePartialInformation && size >= header + sizeof(entry->Value));
    if (key == &adapterKey) {
#ifdef WK51_ROUTE_9X
        static const WCHAR imageName[] = L"DRIVER.SYS";
        if (routeLoading) {
            CHECK(adapterOpen);
            if (reportName(name, L"WkNdis51Image")) {
                CHECK(size >= header + sizeof(imageName));
                *returned = header + sizeof(imageName);
                value->Type = REG_SZ;
                value->DataLength = sizeof(imageName);
                memcpy(value->Data, imageName, sizeof(imageName));
                return STATUS_SUCCESS;
            }
            if (reportName(name, L"WkNdis51Companion")) return STATUS_OBJECT_NAME_NOT_FOUND;
            if (reportName(name, L"DriverDesc")) {
                size_t bytes;
                ++descriptionReads;
                if (!testDescription) return STATUS_OBJECT_NAME_NOT_FOUND;
                bytes = (wcslen16(testDescription) + 1) * sizeof(WCHAR);
                CHECK(size >= header + bytes);
                *returned = header + bytes;
                value->Type = REG_SZ;
                value->DataLength = (uint32_t)bytes;
                memcpy(value->Data, testDescription, bytes);
                return STATUS_SUCCESS;
            }
        }
#endif
        CHECK(reportName(name, L"WkNdis51ReportVersion"));
    } else {
        CHECK(key == &kitKey && machineOpen && reportName(name, L"Ndis51ReportVersion"));
        ++reportReads;
    }
    if (!entry->Type) return STATUS_OBJECT_NAME_NOT_FOUND;
    *returned = header + entry->Bytes;
    value->Type = entry->Type;
    value->DataLength = entry->Length;
    memcpy(value->Data, &entry->Value, sizeof(entry->Value));
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
#ifdef WK51_ROUTE_9X
    if (key == &adapterKey) {
        CHECK(adapterOpen);
        adapterOpen = 0;
        return STATUS_SUCCESS;
    }
#endif
    CHECK(key == &kitKey && machineOpen);
    machineOpen = 0;
    return STATUS_SUCCESS;
}

static void reportCases(ULONG (WK51_API *bound)(VOID), ULONG (WK51_API *queried)(VOID))
{
    static const struct {
        REPORT_VALUE Adapter, Machine;
        int KeyPresent, Inherit, Enabled;
    } cases[] = {
        { {0}, {REG_DWORD, 4, 4, 1}, 1, 1, 1 },
        { {REG_DWORD, 4, 4, 0}, {REG_DWORD, 4, 4, 1}, 1, 0, 0 },
        { {REG_DWORD, 4, 4, 1}, {REG_DWORD, 4, 4, 0}, 1, 0, 1 },
        { {REG_DWORD, 4, 4, 2}, {REG_DWORD, 4, 4, 1}, 1, 1, 1 },
        { {REG_DWORD, 4, 3, 0}, {REG_DWORD, 4, 4, 1}, 1, 1, 1 },
        { {REG_DWORD, 2, 4, 0}, {REG_DWORD, 4, 4, 1}, 1, 1, 1 },
        { {REG_SZ, 4, 4, 0}, {REG_DWORD, 4, 4, 1}, 1, 1, 1 },
        { {0}, {0}, 0, 1, 0 },
        { {0}, {0}, 1, 1, 0 },
        { {0}, {REG_DWORD, 4, 4, 0}, 1, 1, 0 },
        { {0}, {REG_DWORD, 4, 4, 2}, 1, 1, 0 },
        { {0}, {REG_DWORD, 4, 3, 1}, 1, 1, 0 },
        { {0}, {REG_DWORD, 2, 4, 1}, 1, 1, 0 },
        { {0}, {REG_SZ, 4, 4, 1}, 1, 1, 0 },
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        ULONG expected = 0x50000 + cases[i].Enabled;
        adapterReport = cases[i].Adapter;
        machineReport = cases[i].Machine;
        machineAvailable = cases[i].KeyPresent;
        reportOpens = reportReads = reportMarkers = 0;
        reportVersion = readReportVersion(&adapterKey);
        CHECK(bound && bound() == expected);
        CHECK(queried && queried() == expected);
#ifdef WK51_ROUTE_9X
        CHECK(reportOpens == 3 * cases[i].Inherit);
        CHECK(reportMarkers == 0);
#else
        CHECK(reportOpens == cases[i].Inherit);
        CHECK(reportMarkers == cases[i].Inherit);
        if (cases[i].Inherit) {
            CHECK(reportOpenStatus == (cases[i].KeyPresent ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND));
            CHECK(reportValid == (unsigned)(cases[i].KeyPresent && cases[i].Machine.Type == REG_DWORD &&
                cases[i].Machine.Length == 4 && cases[i].Machine.Bytes == 4 && cases[i].Machine.Value <= 1));
            CHECK(reportSetting == (unsigned)cases[i].Enabled);
        }
#endif
        CHECK(reportReads == (cases[i].Inherit && cases[i].KeyPresent));
        CHECK(!machineOpen);
    }
}

static VOID fakeUnload(PDRIVER_OBJECT d) { (void)d; CHECK(image != NULL); unloadCalled = 1; }

/* ntoskrnl.exe!_vsnwprintf through the stub's kernel table: the count in
 * characters, no terminator when the text fills the buffer exactly, -1 with
 * the buffer filled when it does not fit, the string forms of the kernel's
 * C run time. */
typedef struct { USHORT Length, MaximumLength; char *Buffer; } TEST_ANSI;
static int callFormat(unsigned short *out, size_t count, const unsigned short *f, ...)
{
    int (WK_CDECL *routine)(unsigned short *, WK51_SIZE, const unsigned short *, va_list) =
        (int (WK_CDECL *)(unsigned short *, WK51_SIZE, const unsigned short *, va_list))
        tableAddress(Wk51Kernel, Wk51KernelCount, "_vsnwprintf");
    va_list a; int n;
    CHECK(routine == (PVOID)Wk51Vsnwprintf);
    if (!routine) return -2;
    va_start(a, f); n = routine(out, count, f, a); va_end(a);
    return n;
}
static int same(const unsigned short *a, const char16_t *b, unsigned n)
{ unsigned i; for (i = 0; i < n; ++i) if (a[i] != b[i]) return 0; return 1; }
#ifdef WK51_ROUTE_9X
static int sameText(const UNICODE_STRING *u, const char *text)
{
    size_t i, n = strlen(text);
    if (!u->Buffer || u->Length != n * sizeof(WCHAR) || u->MaximumLength != (n + 1) * sizeof(WCHAR)) return 0;
    for (i = 0; i <= n; ++i) if (u->Buffer[i] != (WCHAR)(unsigned char)text[i]) return 0;
    return 1;
}
static VOID readTestDescription(const WCHAR *text)
{
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    int wasLoading = routeLoading, wasOpen = adapterOpen;
    testDescription = text;
    routeLoading = adapterOpen = 1;
    readDescription(&adapterKey, (PKEY_VALUE_PARTIAL_INFORMATION)value, sizeof(value));
    routeLoading = wasLoading; adapterOpen = wasOpen;
    testDescription = NULL;
}
/* The names the routed stub adds for 98 SE (record 0044, section 3.2.1):
 * Me's own are bound through the companion, so each is marked for Me. */
static VOID routeSupplementNameCases(void)
{
    WK51_CHARS c = sample();
    UNICODE_STRING u;
    MDL m;
    PVOID va = (PVOID)1;
    unsigned length = 7;
    ULONG idle = 1, kernel = 2, index = 3;
    BOOLEAN wasTranslating = translateMdls;
    static WCHAR longText[WK51_DESCRIPTION_CHARS + 1];
    unsigned i;
    puts("route_supplement_query_safe_processor_counts_instance_name");
    CHECK(tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisQueryBufferSafe") == (PVOID)querySafe);
    CHECK(tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisGetCurrentProcessorCounts") == (PVOID)processorCounts);
    CHECK(tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisMQueryAdapterInstanceName") == (PVOID)instanceName);
    CHECK(!tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisQueryBufferSafe"));

    /* NdisQueryBufferSafe: the system's safe query where it has one, the
     * plain query otherwise; both outputs optional. */
    translateMdls = FALSE;
    memset(&m, 0, sizeof(m));
    m.Address = &length; m.ByteCount = 24;
    safeMaps = legacyMaps = 0;
    querySafe(&m, &va, &length, 16);
    CHECK(va == &length && length == 24 && safeMaps == 1 && mapPriority == 16 && !legacyMaps);
    nativeSafeQuery = 0;
    length = 0;
    querySafe(&m, NULL, &length, 32);
    CHECK(length == 24 && legacyMaps == 1 && safeMaps == 1);
    va = NULL;
    querySafe(&m, &va, NULL, 32);
    CHECK(va == &length && legacyMaps == 2);
    nativeSafeQuery = 1;
    legacyMaps = safeMaps = 0;
    translateMdls = wasTranslating;

    /* NdisGetCurrentProcessorCounts: one running count, processor 0. */
    timerClock = 123456;
    processorCounts(&idle, &kernel, &index);
    CHECK(idle == 123456 && kernel == 123456 && index == 0);
    processorCounts(NULL, NULL, NULL);
    timerClock = 0;

    /* NdisMQueryAdapterInstanceName: DriverDesc, then " #2" for the next
     * adapter of the image; freed by the caller with NdisFreeMemory. */
    begin(&c);
    descriptionReads = 0;
    readTestDescription(u"Test Gigabit Ethernet");
    CHECK(descriptionReads == 1);
    startAdapter(0); startAdapter(1);
    CHECK(instanceName(&u, &handles[0]) == WK51_OK && sameText(&u, "Test Gigabit Ethernet"));
    routeFreeMemory(u.Buffer, u.MaximumLength, 0);
    CHECK(instanceName(&u, &handles[1]) == WK51_OK && sameText(&u, "Test Gigabit Ethernet #2"));
    routeFreeMemory(u.Buffer, u.MaximumLength, 0);
    u.Buffer = (PWSTR)1; u.Length = 5;
    CHECK(instanceName(&u, (PVOID)0x77) == WK51_FAILURE && !u.Buffer && !u.Length && !u.MaximumLength);
    CHECK(instanceName(NULL, &handles[0]) == WK51_FAILURE);
    failPool = 1;
    CHECK(instanceName(&u, &handles[0]) == WK51_RESOURCES && !u.Buffer);
    failPool = 0;
    /* No DriverDesc, or one too long to keep: the stub's own name. */
    readTestDescription(NULL);
    CHECK(instanceName(&u, &handles[0]) == WK51_OK && sameText(&u, "WKN51 adapter"));
    routeFreeMemory(u.Buffer, u.MaximumLength, 0);
    for (i = 0; i < WK51_DESCRIPTION_CHARS; ++i) longText[i] = 'x';
    longText[WK51_DESCRIPTION_CHARS] = 0;
    readTestDescription(longText);
    CHECK(instanceName(&u, &handles[1]) == WK51_OK && sameText(&u, "WKN51 adapter #2"));
    routeFreeMemory(u.Buffer, u.MaximumLength, 0);
    longText[WK51_DESCRIPTION_CHARS - 1] = 0;
    readTestDescription(longText);
    CHECK(instanceName(&u, &handles[0]) == WK51_OK && u.Length == (WK51_DESCRIPTION_CHARS - 1) * sizeof(WCHAR));
    routeFreeMemory(u.Buffer, u.MaximumLength, 0);
    adapterDescription[0] = 0;
    stopAdapter(0); stopAdapter(1);
    CHECK(!adapters);
}
#endif
static VOID kernelNameCases(void)
{
    unsigned short out[24];
    char narrow[] = "abcdef";
    char16_t wideText[] = u"WXYZ";
    TEST_ANSI ansi = { 3, sizeof(narrow), narrow };
    UNICODE_STRING wide = { 4, sizeof(wideText), (PWSTR)wideText };
    puts("kernel_table_vsnwprintf_count_truncation_and_string_forms");
    CHECK(!strcmp(Wk51Kernel[0].Name, "_vsnwprintf"));
#ifdef WK51_ROUTE_9X
    CHECK(Wk51KernelCount == 21);
#else
    CHECK(Wk51KernelCount == 18);
#endif
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoWMIOpenBlock") == (PVOID)Wk51WmiOpenBlock);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoWMIQueryAllData") == (PVOID)Wk51WmiQueryAllData);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "KeRegisterBugCheckReasonCallback") == (PVOID)Wk51RegisterBugCheckReason);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "KeDeregisterBugCheckReasonCallback") == (PVOID)Wk51DeregisterBugCheckReason);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "_aulldvrm") == (PVOID)Wk51Aulldvrm);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "_chkstk") == (PVOID)Wk51Chkstk);
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "IoWMIExecuteMethod"));
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "ExFreePoolWithTag") == (PVOID)Wk51ExFreePoolWithTag);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "InterlockedPopEntrySList") == (PVOID)Wk51InterlockedPopEntrySList);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "InterlockedPushEntrySList") == (PVOID)Wk51InterlockedPushEntrySList);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "WmiQueryTraceInformation") == (PVOID)Wk51WmiQueryTraceInformation);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "WmiTraceMessage") == (PVOID)Wk51WmiTraceMessage);
#ifdef WK51_ROUTE_9X
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "KeBugCheck") == (PVOID)Wk51KeBugCheck);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "RtlCharToInteger") == (PVOID)Wk51RtlCharToInteger);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "ZwOpenFile") == (PVOID)Wk51ZwOpenFile);
    CHECK(mdlAddress(NULL, "hal.dll", "KeLowerIrql", 0) == (PVOID)Wk51KeLowerIrql);
    CHECK(mdlAddress(NULL, "HAL.DLL", "KeRaiseIrqlToDpcLevel", 0) == (PVOID)Wk51KeRaiseIrqlToDpcLevel);
    CHECK(!mdlAddress(NULL, "ntoskrnl.exe", "KeLowerIrql", 0));
#else
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "KeBugCheck"));
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "ZwOpenFile"));
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "RtlCharToInteger"));
#endif
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoReuseIrp") == (PVOID)Wk51IoReuseIrp);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoCsqInitialize") == (PVOID)Wk51IoCsqInitialize);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoCsqInsertIrp") == (PVOID)Wk51IoCsqInsertIrp);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoCsqRemoveIrp") == (PVOID)Wk51IoCsqRemoveIrp);
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "IoCsqRemoveNextIrp") == (PVOID)Wk51IoCsqRemoveNextIrp);
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "IoCsqInitializeEx"));
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "IoCsqInsertIrpEx"));
    CHECK(tableAddress(Wk51Kernel, Wk51KernelCount, "ZwQuerySystemInformation") == (PVOID)Wk51QuerySystemInformation);
    /* The held names stay the supplement's (record 0044, section 3.2.1). */
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "MmMapLockedPagesSpecifyCache"));
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "MmGetSystemRoutineAddress"));
    CHECK(!tableAddress(Wk51Kernel, Wk51KernelCount, "MmAllocateContiguousMemorySpecifyCache"));
    CHECK(!tableAddress(Wk51Overrides, Wk51OverrideCount, "_vsnwprintf"));
    CHECK(!tableAddress(Wk51Supplement, Wk51SupplementCount, "_vsnwprintf"));
    memset(out, 0xAA, sizeof(out));
    CHECK(callFormat(out, 24, (const unsigned short *)u"%d-%ws|%S|%hs|%04x", -42, u"ab", "cd", "ef", 0x1f) == 17);
    CHECK(same(out, u"-42-ab|cd|ef|001f", 18) && out[18] == 0xAAAA);
    memset(out, 0xAA, sizeof(out));
    CHECK(callFormat(out, 5, (const unsigned short *)u"%d-%ws", 42, u"ab") == 5);
    CHECK(same(out, u"42-ab", 5) && out[5] == 0xAAAA);
    memset(out, 0xAA, sizeof(out));
    CHECK(callFormat(out, 4, (const unsigned short *)u"%d-%ws", 42, u"ab") == -1);
    CHECK(same(out, u"42-a", 4) && out[4] == 0xAAAA);
    memset(out, 0xAA, sizeof(out));
    CHECK(callFormat(out, 24, (const unsigned short *)u"[%Z][%wZ][%.1wZ]", &ansi, &wide, &wide) == 13);
    CHECK(same(out, u"[abc][WX][WX]", 14));
    CHECK(callFormat(out, 24, (const unsigned short *)u"%ws", (const unsigned short *)NULL) == 6 &&
          same(out, u"(null)", 7));
    CHECK(callFormat(NULL, 24, (const unsigned short *)u"x") == -1);
    memset(out, 0xAA, sizeof(out));
    CHECK(callFormat(out, 0, (const unsigned short *)u"") == 0 && out[0] == 0xAAAA);
    CHECK(callFormat(out, 0, (const unsigned short *)u"x") == -1 && out[0] == 0xAAAA);
}

/* NdisMRegisterUnloadHandler: kept and called by the routed stub at the
 * driver's unload, after the system's unload has halted the adapters and
 * before the image is freed; the Windows 2000 stubs leave the name to the
 * system's NDIS, which exports it. */
static int unloadOrder[4], unloadSteps, wrapperSeen;
static VOID orderSystemUnload(PDRIVER_OBJECT d)
{ CHECK(d == &object && image != NULL); if (unloadSteps < 4) unloadOrder[unloadSteps] = 1; ++unloadSteps; unloadCalled = 1; }
#ifdef WK51_ROUTE_9X
static VOID orderMiniportUnload(PDRIVER_OBJECT d)
{ CHECK(d == &object && image != NULL); if (unloadSteps < 4) unloadOrder[unloadSteps] = 2; ++unloadSteps; }
static VOID otherMiniportUnload(PDRIVER_OBJECT d)
{ (void)d; CHECK(0); }
static VOID reentrantUnload(PDRIVER_OBJECT d)
{
    VOID (WK51_API *keep)(PVOID, VOID (*)(PDRIVER_OBJECT)) = (VOID (WK51_API *)(PVOID, VOID (*)(PDRIVER_OBJECT)))
        tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisMRegisterUnloadHandler");
    (void)d; ++unloadSteps;
    keep(&handles[0], otherMiniportUnload);
}
#endif
static VOID unloadHandlerCases(void)
{
    PVOID registerUnload = tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisMRegisterUnloadHandler");
    puts("unload_handler_kept_called_after_system_unload_once");
    (void)wrapperSeen;
#ifdef WK51_ROUTE_9X
    {
        VOID (WK51_API *keep)(PVOID, VOID (*)(PDRIVER_OBJECT)) = (VOID (WK51_API *)(PVOID, VOID (*)(PDRIVER_OBJECT)))registerUnload;
        CHECK(keep != NULL);
        if (!keep) return;
        /* The last registration wins, as a second call replaces the first. */
        Wk51Start(&object); unloadSteps = 0; unloadCalled = 0;
        keep(&handles[0], otherMiniportUnload); keep(&handles[0], orderMiniportUnload);
        object.DriverUnload = orderSystemUnload; image = ExAllocatePoolWithTag(0, 16, 0);
        Wk51WrapDriver(&object); object.DriverUnload(&object);
        CHECK(unloadSteps == 2 && unloadOrder[0] == 1 && unloadOrder[1] == 2 && !image && !miniportUnload);
        /* The same routine in DriverUnload and registered runs once. */
        Wk51Start(&object); unloadSteps = 0; unloadCalled = 0;
        keep(&handles[0], orderSystemUnload);
        object.DriverUnload = orderSystemUnload; image = ExAllocatePoolWithTag(0, 16, 0);
        Wk51WrapDriver(&object); object.DriverUnload(&object);
        CHECK(unloadSteps == 1 && unloadOrder[0] == 1 && !image && !miniportUnload);
        /* That routine registering another one while it runs as the
         * driver's unload: the other one is dropped, never called. */
        Wk51Start(&object); unloadSteps = 0; unloadCalled = 1;
        keep(&handles[0], reentrantUnload);
        object.DriverUnload = reentrantUnload; image = ExAllocatePoolWithTag(0, 16, 0);
        Wk51WrapDriver(&object); object.DriverUnload(&object);
        CHECK(unloadSteps == 1 && !image && !miniportUnload);
        /* A registration made by the routine itself is not kept past it. */
        Wk51Start(&object); unloadSteps = 0; unloadCalled = 0;
        keep(&handles[0], reentrantUnload);
        object.DriverUnload = orderSystemUnload; image = ExAllocatePoolWithTag(0, 16, 0);
        Wk51WrapDriver(&object); object.DriverUnload(&object);
        CHECK(unloadSteps == 2 && !image && !miniportUnload);
        /* A restart of the stub forgets an earlier image's routine. */
        keep(&handles[0], otherMiniportUnload);
        Wk51Start(&object); unloadSteps = 0; unloadCalled = 0;
        object.DriverUnload = orderSystemUnload; image = ExAllocatePoolWithTag(0, 16, 0);
        Wk51WrapDriver(&object); object.DriverUnload(&object);
        CHECK(unloadSteps == 1 && unloadOrder[0] == 1 && !image);
        /* No system unload installed: the driver is not unloadable, and the
         * routine stays kept, never called. */
        Wk51Start(&object); unloadSteps = 0;
        keep(&handles[0], orderMiniportUnload);
        object.DriverUnload = NULL; Wk51WrapDriver(&object);
        CHECK(!object.DriverUnload && unloadSteps == 0 && miniportUnload == orderMiniportUnload);
        Wk51Start(&object);
        CHECK(!miniportUnload);
    }
#else
    CHECK(!registerUnload);
    CHECK(!tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisMRegisterUnloadHandler"));
    Wk51Start(&object); unloadSteps = 0; unloadCalled = 0;
    object.DriverUnload = orderSystemUnload; image = ExAllocatePoolWithTag(0, 16, 0);
    Wk51WrapDriver(&object); object.DriverUnload(&object);
    CHECK(unloadSteps == 1 && unloadOrder[0] == 1 && !image);
#endif
    Wk51Start(&object);
}
static VOID supplementCases(void)
{
    PVOID pool, p, q; WK51_CHARS c = sample(); unsigned char bytes[16], target[16]; unsigned done, length, total; PVOID va; PMDL first;
    MDL source = { .ByteCount = sizeof(bytes), .Address = bytes };
    MDL dest = { .ByteCount = sizeof(target), .Address = target };
    WKN_PACKET sp, dp; WCHAR name[] = { 'S','y','s','t','e','m','O','n','l','y' }; UNICODE_STRING u = { sizeof(name), sizeof(name), name };
    WCHAR dmaName[] = { 'N','d','i','s','M','G','e','t','D','m','a','A','l','i','g','n','m','e','n','t' };
    UNICODE_STRING dma = { sizeof(dmaName), sizeof(dmaName), dmaName };
    WCHAR versionName[] = { 'N','d','i','s','G','e','t','V','e','r','s','i','o','n' };
    UNICODE_STRING ver = { sizeof(versionName), sizeof(versionName), versionName };
    WCHAR packetSizeName[] = { 'N','d','i','s','P','a','c','k','e','t','S','i','z','e',0 };
    UNICODE_STRING packetSizeRoutine = {
        sizeof(packetSizeName) - sizeof(WCHAR), sizeof(packetSizeName), packetSizeName
    };
    ULONG (WK51_API *queryAlignment)(PVOID);
    ULONG (WK51_API *queryVersion)(VOID);
    puts("supplement_pool_cancel_packet_safe_copy_lookup_and_unload_order"); begin(&c);
    CHECK(routineAddress(&packetSizeRoutine) == (PVOID)0x5678);
    queryAlignment = (ULONG (WK51_API *)(PVOID))routineAddress(&dma);
    CHECK(queryAlignment && queryAlignment(&handles[0]) == 1);
    pool = createPool(32, 0, 1, NULL); CHECK(pool); p = allocateBlock(pool); CHECK(p); freeBlock(p); q = allocateBlock(pool); CHECK(q == p); freeBlock(q); destroyPool(pool); CHECK(!pools);
    CHECK(!createPool(1, 0, 1, NULL)); CHECK(partialId() && version() == 0x50000 && alignment() == 64);
    queryVersion = (ULONG (WK51_API *)(VOID))routineAddress(&ver);
    CHECK(queryVersion && queryVersion() == 0x50000);
    CHECK(tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisGetVersion") == (PVOID)queryVersion);
    CHECK(!tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisDeregisterTdiCallBack"));
    CHECK(!tableAddress(Wk51Supplement, Wk51SupplementCount, "NdisDeregisterTdiCallBack"));
    reportCases((ULONG (WK51_API *)(VOID))tableAddress(Wk51Overrides, Wk51OverrideCount,
                                                     "NdisGetVersion"), queryVersion);
    adapterReport = (REPORT_VALUE){REG_DWORD, 4, 4, 1};
    reportVersion = readReportVersion(&adapterKey);
    CHECK(queryVersion() == 0x50001 && version() == 0x50001);
    {
        static WCHAR keyword[] = { 'n','D','I','S','v','E','R','S','I','O','N',0 };
        UNICODE_STRING name = { sizeof(keyword) - sizeof(WCHAR), sizeof(keyword), keyword };
        ULONG status;
        PVOID parameter;
        setSharedVersion(0x614);
        CHECK(queryVersion() == 0x60014 && version() == 0x60014);
        readConfiguration(&status, &parameter, &handles[0], &name, 1);
        CHECK(!status && parameter == &sharedVersion[1] &&
            sharedVersion[1].Type == 1 && sharedVersion[1].Data.Integer == 0x60014);
        setSharedVersion(0x601);
        readConfiguration(&status, &parameter, &handles[0], &name, 0);
        CHECK(queryVersion() == 0x60001 && !status && parameter == &sharedVersion[0] &&
            sharedVersion[0].Type == 0 && sharedVersion[0].Data.Integer == 0x60001);
        sharedVersion[0].Type = 2;            /* a caller writes through the parameter it was given */
        sharedVersion[0].Data.Integer = 0;
        CHECK(queryVersion() == 0x60001 && version() == 0x60001);
        readConfiguration(&status, &parameter, &handles[0], &name, 0);
        CHECK(!status && parameter == &sharedVersion[0] &&
            sharedVersion[0].Type == 0 && sharedVersion[0].Data.Integer == 0x60001);
#ifndef WK51_ROUTE_9X   /* the routed build finds the system's names through nativeAddress */
        {   /* where NDIS answers NdisVersion, each read is given NDIS's own record, the answer written in */
            PVOID first;
            nativeVersionAnswers = 1;
            nativeReads = 0;
            readConfiguration(&status, &parameter, &handles[0], &name, 0);
            CHECK(!status && parameter == &nativeRecords[0] &&
                nativeRecords[0].Type == 0 && nativeRecords[0].Data.Integer == 0x60001);
            first = parameter;
            nativeRecords[0].Data.Integer = 0;    /* the caller writes through it */
            readConfiguration(&status, &parameter, &handles[0], &name, 1);
            CHECK(!status && parameter == &nativeRecords[1] && parameter != first &&
                nativeRecords[1].Type == 1 && nativeRecords[1].Data.Integer == 0x60001 &&
                !nativeRecords[0].Data.Integer && queryVersion() == 0x60001);
            nativeVersionAnswers = 0;
            readConfiguration(&status, &parameter, &handles[0], &name, 0);
            CHECK(!status && parameter == &sharedVersion[0] && nativeReads == 2 &&
                sharedVersion[0].Data.Integer == 0x60001);
        }
#endif
        setSharedVersion(0x600);
        CHECK(queryVersion() == 0x60000);
        --name.Length;
        readConfiguration(&status, &parameter, &handles[0], &name, 0);
        CHECK(status == WK51_FAILURE && parameter == &sharedVersion[0]);   /* left as it was, as Windows */
        setSharedVersion(0x615);
        CHECK(queryVersion() == 0x50001);
        setSharedVersion(0);
        ++name.Length;
        readConfiguration(&status, &parameter, &handles[0], &name, 0);
        CHECK(status == WK51_FAILURE && parameter == &sharedVersion[0]);   /* left as it was, as Windows */
    }
    memset(&sp, 0, sizeof(sp)); memset(&dp, 0, sizeof(dp)); sp.Private.Head = &source; dp.Private.Head = &dest;
    memset(bytes, 0x55, sizeof(bytes)); memset(target, 0, sizeof(target)); copyPackets(&dp, 2, 10, &sp, 3, &done, 0); CHECK(done == 10 && target[2] == 0x55 && !target[12]);
    firstBuffer(&sp, &first, &va, &length, &total, 0); CHECK(first == &source && va == bytes && length == 16 && total == 16);
    dest.Address = NULL; copyPackets(&dp, 0, 5, &sp, 0, &done, 0); CHECK(!done);
    firstBuffer(&dp, &first, &va, &length, &total, 0);
    CHECK(first == &dest && !va && length == 16 && total == 16);
    CHECK(!legacyMaps && safeMaps == 5);
#ifdef WK51_ROUTE_9X
    nativeSafeQuery = 0;
    /* Routed 98 SE: native NdisQueryBuffer maps nothing and cannot fail. */
    firstBuffer(&sp, &first, &va, &length, &total, 72);
    CHECK(first == &source && va == bytes && length == 16 && total == 16 && safeMaps == 5 && legacyMaps == 1);
    copyPackets(&dp, 0, 5, &sp, 0, &done, 72);
    CHECK(!done && legacyMaps > 1 && safeMaps == 5);
    legacyMaps = 0;
    nativeSafeQuery = 1;
#endif
    firstBuffer(&sp, &first, &va, &length, &total, 32);
    CHECK(va == bytes && safeMaps == 6 && mapPriority == 32);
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
    int allocated, beforeStart = allocations;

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
    CHECK(allocations == beforeStart + 3);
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
unsigned long checkedImageSize(const unsigned char *file, unsigned long bytes)
{
    ++imageSizeCalls;
    CHECK(companionOpen && file == companionStart && bytes == expectedFileSize);
    return WkPbImageSize(file, bytes);
}

int checkedBind(const unsigned char *file, unsigned long bytes, unsigned char *mapped,
    unsigned long mappedSize, unsigned long base, const WKPB_RESOLVER *r, unsigned n, WKPB_RESULT *result)
{
    ++bindCalls;
    CHECK(companionOpen && file == companionStart && bytes == expectedFileSize);
    return WkPbBind(file, bytes, mapped, mappedSize, base, r, n, result);
}

static int entryFails;
static VOID failedEntryUnload(PDRIVER_OBJECT d) { (void)d; CHECK(0); }
static VOID loadedDriverUnload(PDRIVER_OBJECT d)
{
    CHECK(d == &object && companionOpen && !companionCloses);
    fakeUnload(d);
}

NTSTATUS Wk51TestImageEntry(const UCHAR *entry, PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ++entryCalls;
    CHECK(companionOpen && !adapterOpen && driver == &object && path == expectedImagePath);
    CHECK(entry == image + expectedEntryRva && *entry == 0xc3);
    CHECK(translateMdls == expectedTranslation);
    CHECK(reportVersion == TRUE);
    driver->DriverUnload = loadedDriverUnload;
    if (entryFails) {
        /* An entry that registers an unload routine and then fails. */
        VOID (WK51_API *keep)(PVOID, VOID (*)(PDRIVER_OBJECT)) = (VOID (WK51_API *)(PVOID, VOID (*)(PDRIVER_OBJECT)))
            tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisMRegisterUnloadHandler");
        CHECK(keep != NULL);
        if (keep) keep(&handles[0], failedEntryUnload);
        CHECK(miniportUnload == failedEntryUnload);
        return ((NTSTATUS)0xC0000001L);
    }
    return STATUS_SUCCESS;
}

static void companionLoadCases(void)
{
    /* PE32 with one section and an ABSOLUTE relocation block. DriverEntry
     * runs through the real binder up to dispatch into the mapped code. */
    static const UCHAR driver[0x400] = {
        [0] = 'M', [1] = 'Z', [0x3c] = 0x40, [0x40] = 'P', [0x41] = 'E',
        [0x44] = 0x4c, [0x45] = 1, [0x46] = 1, [0x54] = 0xe0,
        [0x58] = 0x0b, [0x59] = 1, [0x69] = 0x10,
        [0x91] = 0x20, [0x95] = 2, [0xb4] = 6,
        [0xe0] = 0x10, [0xe1] = 0x10, [0xe4] = 10,
        [0x141] = 2, [0x145] = 0x10, [0x149] = 2, [0x14d] = 2,
        [0x200] = 0xc3, [0x214] = 10
    };
    enum { CAP = 16 * 1024 * 1024, PREFIX = 0x80 };
    static UCHAR payload[CAP + PREFIX + 1];
    static const struct {
        const char *Name;
        int Start, End;
        size_t SectionSize;
        unsigned Patch;
        UCHAR Value;
        int Accept;
    } cases[] = {
        { "valid companion", PREFIX, PREFIX + sizeof(driver), PREFIX + sizeof(driver), 0, 'M', 1 },
        { "end before start", PREFIX, PREFIX - 1, sizeof(payload), 0, 'M', 0 },
        { "null start", -1, PREFIX + sizeof(driver), sizeof(payload), 0, 'M', 0 },
        { "extent beyond section", PREFIX, PREFIX + sizeof(driver), PREFIX - 1, 0, 'M', 0 },
        { "extent crosses section end", PREFIX, PREFIX + sizeof(driver), PREFIX + sizeof(driver) - 1, 0, 'M', 0 },
        { "extent over cap", PREFIX, sizeof(payload), sizeof(payload), 0, 'M', 0 },
        { "extent at cap", PREFIX, PREFIX + CAP, sizeof(payload), 0, 'M', 1 },
        { "missing MZ", PREFIX, PREFIX + sizeof(driver), sizeof(payload), 0, 'N', 0 },
        { "e_lfanew inside DOS header", PREFIX, PREFIX + sizeof(driver), sizeof(payload), 0x3c, 0x3e, 0 },
        { "e_lfanew beyond extent", PREFIX, PREFIX + sizeof(driver), sizeof(payload), 0x3f, 0xff, 0 },
        { "truncated PE signature", PREFIX, PREFIX + 0x43, sizeof(payload), 0, 'M', 0 },
        { "truncated COFF header", PREFIX, PREFIX + 0x57, sizeof(payload), 0, 'M', 0 },
        { "wrong PE signature", PREFIX, PREFIX + sizeof(driver), sizeof(payload), 0x42, 1, 0 }
    };
    static UNICODE_STRING path;
    unsigned i;
    RtlInitUnicodeString(&path, L"System\\CurrentControlSet\\Services\\Class\\Net\\0001");
    expectedImagePath = &path;
    routeLoading = 1;
    captureImageTrace = 1;
    adapterReport = (REPORT_VALUE){REG_DWORD, 4, 4, 1};
    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        NTSTATUS status;
        char sizeTrace[56];
        const char *sizeMarker, *readCall, *readMarker;
        puts(cases[i].Name);
        memset(&object, 0, sizeof(object));
        memcpy(payload + PREFIX, driver, sizeof(driver));
        payload[PREFIX + cases[i].Patch] = cases[i].Value;
        companionStart = cases[i].Start < 0 ? NULL : payload + cases[i].Start;
        companionEnd = payload + cases[i].End;
        sectionStart = payload;
        sectionSize = cases[i].SectionSize;
        expectedFileSize = cases[i].End - PREFIX;
        companionOpens = companionCloses = 0;
        imageSizeCalls = bindCalls = entryCalls = 0;
        imageTraceLength = 0;
        unloadCalled = 0;
        uninstallOpens = 0;
        status = DriverEntry(&object, &path);
        /* The stub reads no NDIS 6 level: its clients keep the native NdisVersion answer. */
        CHECK(!uninstallOpens && !sharedAnswer);
        CHECK(companionOpens == 1 && !adapterOpen && !machineOpen);
        CHECK(strstr(imageTrace, "WKN51R: image file open 00000000\n"));
        readCall = strstr(imageTrace, "WKN51R: image read call\n");
        readMarker = strstr(imageTrace, "WKN51R: image read 00000000\n");
        if (cases[i].Accept) {
            CHECK(status == STATUS_SUCCESS && imageSizeCalls == 1 && bindCalls == 1 && entryCalls == 1);
            CHECK(companionOpen && !companionCloses && object.DriverUnload == unload);
            snprintf(sizeTrace, sizeof(sizeTrace), "WKN51R: image size 00000000 %08lx\n", expectedFileSize);
            sizeMarker = strstr(imageTrace, sizeTrace);
            CHECK(sizeMarker && readCall && readMarker && sizeMarker < readCall && readCall < readMarker);
            if (object.DriverUnload) object.DriverUnload(&object);
            CHECK(unloadCalled);
        } else {
            CHECK(status == STATUS_DRIVER_UNABLE_TO_LOAD && !imageSizeCalls && !bindCalls && !entryCalls);
            CHECK(!readCall && !readMarker && !strstr(imageTrace, "WKN51R: image size"));
            CHECK(strstr(imageTrace, "WKN51R: companion extent refused c000026c\n"));
        }
        CHECK(!companionOpen && companionCloses == 1 && !nativeLease && !image && !allocations);
    }
    /* A failed image entry forgets a routine it registered: the image is
     * freed and the companion closed, and no later unload calls it. */
    puts("failed entry after an unload registration");
    {
        NTSTATUS status;
        memset(&object, 0, sizeof(object));
        memcpy(payload + PREFIX, driver, sizeof(driver));
        companionStart = payload + PREFIX;
        companionEnd = payload + PREFIX + sizeof(driver);
        sectionStart = payload;
        sectionSize = PREFIX + sizeof(driver);
        expectedFileSize = sizeof(driver);
        companionOpens = companionCloses = 0;
        imageSizeCalls = bindCalls = entryCalls = 0;
        imageTraceLength = 0;
        entryFails = 1;
        unloadCalled = 1;           /* the image is freed with no unload here */
        status = DriverEntry(&object, &path);
        entryFails = 0;
        CHECK(status == ((NTSTATUS)0xC0000001L) && entryCalls == 1);
        CHECK(!miniportUnload && !image && !nativeLease && !companionOpen && companionCloses == 1 && !allocations);
        CHECK(object.DriverUnload == loadedDriverUnload);   /* not wrapped */
    }
    {
        /* Exercise the pre-bind load decision on actual import tables.
         * Refusals must leave no image, adapter or companion lease. */
        static const char *const nt[] = { "NdisMRegisterMiniport", "NdisAllocateBuffer", "NdisAllocatePacket", NULL };
        static const char *const copy[] = { "NdisCopyBuffer", NULL };
        static const char *const compatible[] = { "NdisAllocateBuffer", "NdisQueryBuffer", "NdisFreeBuffer", NULL };
        static const char *const copyFree[] = { "NdisFreeBuffer", "NdisCopyBuffer", NULL };
        static const char *const none[] = { "NdisMRegisterMiniport", "NdisFreeBuffer", NULL };
        static const char *const poolOnly[] = { "NdisAllocateBufferPool", NULL };
        static const struct { const char *Name; const char *const *Imports; int Accept; } forms[] = {
            { "nt_form_buffer_imports_are_not_loaded", nt, 0 },
            { "binary_compatible_buffer_imports_load_after_a_refusal", compatible, 1 },
            { "nt_form_by_NdisCopyBuffer_is_not_loaded", copy, 0 },
            { "NdisCopyBuffer_with_NdisFreeBuffer_loads", copyFree, 1 },
            { "no_buffer_allocator_loads", none, 1 },
            { "buffer_pool_without_buffer_allocator_loads", poolOnly, 1 },
            { "no_noted_import_loads", NULL, 1 }
        };
        for (i = 0; i < sizeof(forms) / sizeof(*forms); ++i) {
            NTSTATUS status;
            puts(forms[i].Name);
            memset(&object, 0, sizeof(object));
            memcpy(payload + PREFIX, driver, sizeof(driver));
            companionStart = payload + PREFIX;
            companionEnd = payload + PREFIX + sizeof(driver);
            sectionStart = payload;
            sectionSize = PREFIX + sizeof(driver);
            expectedFileSize = sizeof(driver);
            companionOpens = companionCloses = 0;
            imageSizeCalls = bindCalls = entryCalls = 0;
            imageTraceLength = 0;
            /* A refused image was never entered: freeing it needs no unload. */
            unloadCalled = !forms[i].Accept;
            if (forms[i].Imports) {
                UCHAR *pe = payload + PREFIX;
                unsigned j;
                pe[0xc0] = 0x40; pe[0xc1] = 0x10; pe[0xc4] = 40;
                pe[0x240] = 0x80; pe[0x241] = 0x10;
                pe[0x24c] = 0x70; pe[0x24d] = 0x10;
                pe[0x250] = 0xa0; pe[0x251] = 0x10;
                memcpy(pe + 0x270, "NDIS.SyS", sizeof("NDIS.SyS"));
                for (j = 0; forms[i].Imports[j]; ++j) {
                    unsigned rva = 0x10c0 + j * 0x30;
                    pe[0x280 + j * 4] = (UCHAR)rva;
                    pe[0x281 + j * 4] = (UCHAR)(rva >> 8);
                    strcpy((char *)pe + 0x200 + rva - 0x1000 + 2, forms[i].Imports[j]);
                }
            }
            status = DriverEntry(&object, &path);
            CHECK(bindCalls == forms[i].Accept);
            if (forms[i].Accept) {
                CHECK(status == STATUS_SUCCESS && entryCalls == 1 && object.DriverUnload == unload);
                CHECK(!strstr(imageTrace, "buffer ABI refused"));
                if (object.DriverUnload) object.DriverUnload(&object);
            } else {
                CHECK(status == STATUS_DRIVER_UNABLE_TO_LOAD && !entryCalls && !object.DriverUnload);
                CHECK(strstr(imageTrace, "WKN51R: buffer ABI refused"));
                CHECK(!strstr(imageTrace, "image entry call"));
            }
            CHECK(!companionOpen && companionCloses == 1 && !nativeLease && !image && !allocations);
        }
    }
    captureImageTrace = 0;
    routeLoading = 0;
}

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

#ifdef WK51_ROUTE_9X
#define ownChunks ownPool.Chunks
#include "wkn51mdl_host.h"
#undef ownChunks
#endif

#ifdef WK51_ROUTE_9X
static ULONG (WK51_API *allocateTag)(PVOID *, unsigned, ULONG);
static ULONG (WK51_API *allocatePlain)(PVOID *, unsigned, unsigned, PHYSICAL_ADDRESS);
static VOID (WK51_API *freeMemory)(PVOID, unsigned, unsigned);
static unsigned expectedReserve;
static PVOID aliveArena;

static ULONG reserveInitialize(PULONG error, unsigned *selected, unsigned *media,
    unsigned count, PVOID h, PVOID config)
{
    KIRQL old;
    unsigned calls = nativeAllocCalls;

    CHECK(nativeOutstanding == expectedReserve);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(allocateTag(&aliveArena, 0x2000, 0x32746e49UL) == WK51_OK && aliveArena);
    CHECK(nativeAllocCalls == calls + 1);
    KeLowerIrql(old);
    return miniInitialize(error, selected, media, count, h, config);
}

static VOID memoryReserveCases(void)
{
    WK51_CHARS c = sample();
    WK51_ADAPTER *first, pending = {0};
    PHYSICAL_ADDRESS highest = {0}, unconstrained = {0};
    PVOID blocks[8], address, released, native;
    unsigned i, selected, medium, calls, frees;
    ULONG error;
    KIRQL old;

    puts("route_allocation_reserve_irql_cap_reuse_and_rundown");
    reserveLargeCount = 0;
    allocateTag = tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisAllocateMemoryWithTag");
    allocatePlain = tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisAllocateMemory");
    freeMemory = tableAddress(Wk51Overrides, Wk51OverrideCount, "NdisFreeMemory");
    CHECK(allocateTag && allocatePlain && freeMemory);
    if (!allocateTag || !allocatePlain || !freeMemory) return;

    modelNativeMemory = TRUE;
    failNativeDispatch = TRUE;
    c.InitializeHandler = reserveInitialize;
    begin(&c);
    expectedReserve = 3;
    nativeLimit = expectedReserve;
    startAdapter(0);
    CHECK(nativeAllocCalls == 5 && nativeOutstanding == 3);
    expectedReserve = 8;
    nativeLimit = 16;
    blocks[0] = aliveArena;
    startAdapter(1);
    CHECK(nativeAllocCalls == 11 && nativeOutstanding == 8 && aliveArena != blocks[0]);
    blocks[1] = aliveArena;

    highest.QuadPart = 0x123ffff;
    unconstrained.QuadPart = -1;
    CHECK(allocatePlain(&address, 64, 1, highest) == WK51_OK && address);
    CHECK(nativeHighest.QuadPart == highest.QuadPart && nativeOutstanding == 9);
    freeMemory(address, 64, 1);
    CHECK(nativeFreeCalls == 1 && nativeOutstanding == 8);
    CHECK(allocateTag(&address, 0x9000, WK51_TAG) == WK51_OK && address);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    freeMemory(address, 0x9000, 0);
    KeLowerIrql(old);
    CHECK(nativeFreeCalls == 2 && nativeOutstanding == 8);

    failNativeDispatch = FALSE;
    calls = nativeAllocCalls;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(allocateTag(&address, 0x2000, WK51_TAG) == WK51_OK && address);
    CHECK(allocatePlain(&native, 32, 0, highest) == WK51_OK && native);
    CHECK(nativeAllocCalls == calls + 2 && nativeOutstanding == 10);
    freeMemory(address, 0x2000, 0);
    KeLowerIrql(old);
    failNativeDispatch = TRUE;

    failNativeMemory = TRUE;
    calls = nativeAllocCalls;
    CHECK(allocateTag(&address, 0xfff, WK51_TAG) == WK51_FAILURE && !address);
    CHECK(allocateTag(&blocks[2], 0x2000, WK51_TAG) == WK51_OK && blocks[2]);
    CHECK(nativeAllocCalls == calls + 2 && nativeOutstanding == 9);
    CHECK(allocateTag(&address, 0x2001, WK51_TAG) == WK51_FAILURE && !address);
    CHECK(allocatePlain(&address, 32, 1, highest) == WK51_FAILURE && !address);
    failNativeMemory = FALSE;

    calls = nativeAllocCalls;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(allocateTag(&address, 0x2001, WK51_TAG) == WK51_FAILURE && !address);
    CHECK(allocateTag(&address, 1, WK51_TAG) == WK51_FAILURE && !address);
    CHECK(allocateTag(&address, 0x1000, WK51_TAG) == WK51_FAILURE && !address);
    CHECK(allocatePlain(&address, 0x1fff, 0, unconstrained) == WK51_FAILURE && !address);
    CHECK(allocatePlain(&address, 0x2000, 0, highest) == WK51_FAILURE && !address);
    CHECK(allocatePlain(&address, 32, 1, highest) == WK51_RESOURCES && !address);
    for (i = 3; i < 8; ++i)
        CHECK(allocatePlain(&blocks[i], 0x2000, 0, unconstrained) == WK51_OK && blocks[i]);
    CHECK(allocateTag(&address, 0x2000, WK51_TAG) == WK51_FAILURE && !address);
    CHECK(nativeAllocCalls == calls + 11);
    KeLowerIrql(old);

    released = blocks[2];
    calls = nativeAllocCalls;
    KeRaiseIrql(DISPATCH_LEVEL + 1, &old);
    freeMemory(NULL, 0, 0);
    freeMemory(native, 32, 0);
    freeMemory(released, 0x2000, 0);
    CHECK(allocateTag(&address, 0xfff, WK51_TAG) == WK51_RESOURCES && !address);
    CHECK(allocatePlain(&address, 0x2001, 0, unconstrained) == WK51_RESOURCES && !address);
    CHECK(allocatePlain(&address, 0x2000, 0, unconstrained) == WK51_OK && address == released);
    KeLowerIrql(old);
    CHECK(nativeAllocCalls == calls && nativeFreeCalls == 3 && nativeOutstanding == 9);
    freeMemory(NULL, 0, 0);
    freeMemory(native, 32, 0);
    for (i = 3; i < 8; ++i) freeMemory(blocks[i], 0x2000, 0);

    /* Repeat discard's reserve release while its adapter is still live. */
    first = find(&handles[0], 1);
    CHECK(first && reserveUsers == 2);
    if (first) {
        closeMemoryReserve(first);
        closeMemoryReserve(first);
        CHECK(!first->MemoryReserveUser && reserveUsers == 1);
    }
    stopAdapter(0);
    CHECK(reserveUsers == 1 && nativeOutstanding == 8);
    imageTraceLength = 0;
    captureImageTrace = 1;
    stopAdapter(1);
    captureImageTrace = 0;
    CHECK(!strcmp(imageTrace, "WKN51R: reserve halt prefill=00000008 checkouts=00000009"
        " returns=00000006 high-water=00000008 native-fail-2000=0000000a"
        " native-fail-ge-1000=0000000e dispatch=00000010 retired=00000003\n"
        "WKN51R: reserve-large halt prefill=00000000 checkouts=00000000 returns=00000000\n"));
    CHECK(!reserveUsers && nativeOutstanding == 3 && nativeFreeCalls == 9);
    KeRaiseIrql(DISPATCH_LEVEL + 1, &old);
    freeMemory(blocks[2], 0x2000, 0);
    CHECK(allocateTag(&address, 0x2000, WK51_TAG) == WK51_RESOURCES && !address);
    KeLowerIrql(old);
    CHECK(nativeOutstanding == 3 && nativeFreeCalls == 9);
    closeMemoryReserve(&pending);
    CHECK(nativeOutstanding == 2 && nativeFreeCalls == 10);
    freeMemory(blocks[0], 0x2000, 0);
    freeMemory(blocks[1], 0x2000, 0);
    CHECK(!nativeOutstanding && nativeFreeCalls == 12);

    initializeFail = 1;
    CHECK(registered.InitializeHandler(&error, &selected, &medium, 1, &handles[0], NULL) == WK51_FAILURE);
    initializeFail = 0;
    CHECK(!adapters && !reserveUsers && nativeOutstanding == 1 && nativeFreeCalls == 19);
    freeMemory(aliveArena, 0x2000, 0);
    CHECK(!nativeOutstanding && nativeFreeCalls == 20);

    /* Unload must also free a deferred return with no adapter to close. */
    openMemoryReserve(&pending);
    openMemoryReserve(&pending);
    CHECK(pending.MemoryReserveUser && reserveUsers == 1 && nativeOutstanding == 8);
    failNativeMemory = TRUE;
    CHECK(allocateTag(&address, 0x2000, WK51_TAG) == WK51_OK && address);
    closeMemoryReserve(&pending);
    CHECK(!reserveUsers && nativeOutstanding == 1);
    KeRaiseIrql(DISPATCH_LEVEL + 1, &old);
    freeMemory(address, 0x2000, 0);
    KeLowerIrql(old);
    CHECK(nativeOutstanding == 1);
    frees = nativeFreeCalls;
    imageTraceLength = 0;
    captureImageTrace = 1;
    unload(&object);
    captureImageTrace = 0;
    CHECK(!strcmp(imageTrace, "WKN51R: reserve unload prefill=00000018 checkouts=0000000b"
        " returns=0000000b high-water=00000008 native-fail-2000=0000000c"
        " native-fail-ge-1000=00000010 dispatch=00000011 retired=00000005\n"
        "WKN51R: reserve-large unload prefill=00000000 checkouts=00000000 returns=00000000\n"));
    CHECK(!nativeOutstanding && nativeFreeCalls == frees + 1);
    failNativeMemory = failNativeDispatch = modelNativeMemory = FALSE;
    reserveLargeCount = WK51_LARGE_BLOCKS;
}

/* 98 SE refused NETw4k32's 0x21a0-byte slot-8 copy during initialization
 * (iwl98se); the join handler then failed on every attempt. */
static VOID largeReserveCases(void)
{
    WK51_ADAPTER owner = {0};
    PHYSICAL_ADDRESS highest = {0}, unconstrained = {0};
    PVOID a = NULL, b = NULL, c = NULL, small = NULL, native = NULL;
    unsigned calls, frees;
    ULONG prefill, checkouts, returns;
    KIRQL old;

    puts("route_allocation_large_reserve_after_native_refusal");
    CHECK(reserveLargeCount == WK51_LARGE_BLOCKS && !reserveUsers);
    modelNativeMemory = TRUE;
    nativeLimit = 64;
    prefill = reserveStats.LargePrefill;
    checkouts = reserveStats.LargeCheckouts;
    returns = reserveStats.LargeReturns;
    openMemoryReserve(&owner);
    CHECK(owner.MemoryReserveUser && nativeOutstanding == WK51_RESERVE_BLOCKS + WK51_LARGE_BLOCKS);
    CHECK(reserveStats.LargePrefill == prefill + WK51_LARGE_BLOCKS);

    /* Native success wins; the large blocks stay unused. */
    calls = nativeAllocCalls;
    CHECK(allocateTag(&native, 0x21a0, WK51_TAG) == WK51_OK && native);
    CHECK(nativeAllocCalls == calls + 1 && reserveStats.LargeCheckouts == checkouts);
    freeMemory(native, 0x21a0, 0);

    /* A refused 0x21a0 request at DISPATCH_LEVEL takes a large block. */
    failNativeMemory = TRUE;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(allocateTag(&a, 0x21a0, WK51_TAG) == WK51_OK && a);
    CHECK(allocateTag(&b, WK51_LARGE_BYTES, WK51_TAG) == WK51_OK && b && b != a);
    CHECK(allocateTag(&c, 0x21a0, WK51_TAG) == WK51_FAILURE && !c);
    CHECK(allocateTag(&c, WK51_LARGE_BYTES + 1, WK51_TAG) == WK51_FAILURE && !c);
    CHECK(reserveStats.LargeCheckouts == checkouts + 2);
    /* Sizes below 0x2000 keep the earlier rule, and 0x2000 still takes a small block. */
    CHECK(allocateTag(&c, 0x1000, WK51_TAG) == WK51_FAILURE && !c);
    CHECK(allocateTag(&small, WK51_RESERVE_BYTES, WK51_TAG) == WK51_OK && small && small != a && small != b);
    /* Physically constrained requests never take a reserve block. */
    highest.QuadPart = 0xffffff;
    CHECK(allocatePlain(&c, 0x3000, 0, highest) == WK51_FAILURE && !c);
    unconstrained.QuadPart = -1;
    KeLowerIrql(old);

    /* Above DISPATCH_LEVEL the native allocator is not called, so no large block is taken. */
    freeMemory(a, 0x21a0, 0);
    CHECK(reserveStats.LargeReturns == returns + 1);
    calls = nativeAllocCalls;
    KeRaiseIrql(DISPATCH_LEVEL + 1, &old);
    CHECK(allocateTag(&c, 0x21a0, WK51_TAG) == WK51_RESOURCES && !c);
    KeLowerIrql(old);
    CHECK(nativeAllocCalls == calls);
    CHECK(allocatePlain(&c, 0x3000, 0, unconstrained) == WK51_OK && c == a);
    failNativeMemory = FALSE;

    /* Rundown with one large block out retires it; its free returns it natively with its own size. */
    frees = nativeFreeCalls;
    freeMemory(small, WK51_RESERVE_BYTES, 0);
    freeMemory(b, WK51_LARGE_BYTES, 0);
    imageTraceLength = 0;
    captureImageTrace = 1;
    closeMemoryReserve(&owner);
    captureImageTrace = 0;
    CHECK(!reserveUsers && nativeOutstanding == 1 && nativeFreeCalls == frees + WK51_RESERVE_BLOCKS + 1);
    freeMemory(c, 0x3000, 0);
    CHECK(!nativeOutstanding && nativeFreeCalls == frees + WK51_RESERVE_BLOCKS + 2);
    CHECK(reserveStats.LargeReturns == returns + 3 && reserveStats.LargeCheckouts == checkouts + 3);
    modelNativeMemory = FALSE;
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
    imageTraceCases();
    routeConfigurationCases();
    routeBindingNameCases();
#endif
    registrationCases(); lifecycleCases(); removalCases(); concurrentCases(); forwardingCases();
    nativeTimerCases(); timerCases(); resolverAndAttributesCases(); supplementCases();
#ifdef WK51_TRACE_USB
    usbTraceCases();
#endif
#if defined(WK51_USBD) && !defined(WK51_WDF)
    usbConfigCases();
#endif
    kernelNameCases(); unloadHandlerCases();
    packetSizeCases(); cancellationCases(); batchAllocationCases(); retirementCases(); powerCases();
#ifdef WK51_ROUTE_9X
    periodicReplacementCases();
    registryPathCases();
    companionLoadCases();
    routedTimerCases();
    routeSendInfoCases(); routeStringCases(); routeSupplementNameCases(); memoryReserveCases(); largeReserveCases();
    mdlImportFixtures(); mdlDmaCases(); mdlBufferCases(); mdlViewCases(); mdlSendCases();
    mdlScatterGatherCases(); mdlSharedMemoryCases(); mdlContiguousSgCase();
    mdlReceiveCases(); mdlInitializeRundownCases(); mdlAttributeCases(); mdlAllocationCompletionCase();
    mdlTransferCases(); mdlLateIndicateCases(); mdlHaltTimerCase(); mdlMediaSenseCase();
    lowMemoryCases();
#endif
#if defined(WK51_USBD) || defined(WK51_ROUTE_9X)
    usbPipeCases();
#endif
    CHECK(!allocations); printf("wkn51_test: %d checks, %d failures\n", checks, failures); return failures ? 1 : 0;
}
