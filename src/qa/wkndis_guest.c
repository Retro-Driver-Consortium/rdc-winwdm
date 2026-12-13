/* Hosted WKNDIS guest reading for design records 0030 and 0043.
 * The Windows 2000 DDK supplies the NDIS 5.0 declarations. The Windows XP
 * DDK characteristics tail is the same one read by wkwltest/wkwltest.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define NDIS_MINIPORT_DRIVER 1
#define NDIS_WDM 1
#define NDIS50_MINIPORT 1
#include <ndis.h>

#ifndef WK_ND_LEVEL
#define WK_ND_LEVEL 0
#endif

static UINT failures;
static char reportText[4096];
static ULONG reportLength;
static const UCHAR mac[] = { 2, 0x57, 0x4b, 0x4e, 0x44, 1 };
static PDRIVER_DISPATCH major[IRP_MJ_MAXIMUM_FUNCTION + 1];

static VOID line(const char *name, const char *tail)
{
    char data[112];
    ULONG n = 0;
    while (*name) data[n++] = *name++;
    while (*tail) data[n++] = *tail++;
    data[n++] = '\r';
    data[n++] = '\n';
    data[n] = 0;
    DbgPrint("WKNDPROBE %s", data);
    if (n <= sizeof(reportText) - reportLength) {
        NdisMoveMemory(reportText + reportLength, data, n);
        reportLength += n;
    } else ++failures;
}

static VOID check(const char *name, int pass)
{
    if (!pass) ++failures;
    line(name, pass ? " PASS" : " FAIL");
}

static VOID writeResults(VOID);

static VOID finish(VOID)
{
    char count[4] = { '(', 0, 0, 0 };
    UINT n = failures;
    if (n >= 10) {
        count[1] = (char)('0' + n / 10);
        count[2] = (char)('0' + n % 10);
    } else count[1] = (char)('0' + n);
    /* Keep the result in one record so a partial write cannot pass. */
    {
        char tail[32];
        const char *fmt = " failure(s))";
        UINT i = 0, j = 0;
        while (count[j]) tail[i++] = count[j++];
        while (*fmt) tail[i++] = *fmt++;
        tail[i] = 0;
        line(n ? "RESULT FAIL " : "RESULT PASS ", tail);
    }
    writeResults();
}

static VOID writeResults(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE results;
    NTSTATUS s;
    /* The start callback and DriverEntry can run in different process
     * contexts on legacy NT. Open, write and close in this one callback. */
    NdisInitUnicodeString(&name, L"\\DosDevices\\A:\\NDIS.TXT");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    s = ZwCreateFile(&results, FILE_WRITE_DATA | SYNCHRONIZE, &oa, &io, NULL,
                     FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
                     FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (NT_SUCCESS(s)) {
        s = ZwWriteFile(results, NULL, NULL, NULL, &io, reportText, reportLength, NULL, NULL);
        if (!NT_SUCCESS(s) || io.Information != reportLength)
            DbgPrint("WKNDPROBE A:\\NDIS.TXT write incomplete (%08lx)\n", (ULONG)s);
        ZwClose(results);
    } else DbgPrint("WKNDPROBE cannot open A:\\NDIS.TXT (%08lx)\n", (ULONG)s);
}

static VOID configTests(NDIS_HANDLE context)
{
    NDIS_HANDLE cfg;
    NDIS_STATUS s;
    NDIS_CONFIGURATION_PARAMETER value, *read = NULL, *first = NULL;
    NDIS_STRING binary = NDIS_STRING_CONST("WkProbeBinary");
    NDIS_STRING net = NDIS_STRING_CONST("NetworkAddress");
    NDIS_STRING missing = NDIS_STRING_CONST("WkProbeMissing");
    NDIS_STRING number = NDIS_STRING_CONST("WkProbeNumber");
    UCHAR bytes[] = { 0x00, 0xa5, 0xff };
    PVOID address, saved;
    UINT length;

    NdisOpenConfiguration(&s, &cfg, context);
    check("NdisOpenConfiguration adapter key", s == NDIS_STATUS_SUCCESS && cfg);
    if (s != NDIS_STATUS_SUCCESS || !cfg) return;
    value.ParameterType = NdisParameterBinary;
    value.ParameterData.BinaryData.Length = sizeof(bytes);
    value.ParameterData.BinaryData.Buffer = bytes;
    NdisWriteConfiguration(&s, cfg, &binary, &value);
    check("NdisWriteConfiguration binary", s == NDIS_STATUS_SUCCESS);
    NdisReadConfiguration(&s, &first, cfg, &binary, NdisParameterBinary);
    check("NdisReadConfiguration binary", s == NDIS_STATUS_SUCCESS && first &&
          first->ParameterType == NdisParameterBinary &&
          first->ParameterData.BinaryData.Length == sizeof(bytes) &&
          first->ParameterData.BinaryData.Buffer &&
          RtlCompareMemory(first->ParameterData.BinaryData.Buffer, bytes, sizeof(bytes)) == sizeof(bytes));
    value.ParameterData.BinaryData.Buffer = NULL;
    NdisWriteConfiguration(&s, cfg, &binary, &value);
    check("NdisWriteConfiguration null binary buffer", s == NDIS_STATUS_FAILURE);
    value.ParameterData.BinaryData.Buffer = bytes;
    value.ParameterData.BinaryData.Length = 0;
    NdisWriteConfiguration(&s, cfg, &binary, &value);
    check("NdisWriteConfiguration empty binary", s == NDIS_STATUS_SUCCESS);
    NdisReadConfiguration(&s, &read, cfg, &binary, NdisParameterBinary);
    check("NdisReadConfiguration empty binary", s == NDIS_STATUS_SUCCESS && read &&
          read->ParameterData.BinaryData.Length == 0);
    saved = read;                        /* a failed read leaves the pointer as it was */
    NdisReadConfiguration(&s, &read, cfg, &binary, NdisParameterInteger);
    check("NdisReadConfiguration wrong type", s == NDIS_STATUS_FAILURE && read == saved);
    NdisReadConfiguration(&s, &read, cfg, &missing, NdisParameterBinary);
    check("NdisReadConfiguration missing", s == NDIS_STATUS_FAILURE && read == saved);
    check("NdisReadConfiguration storage until close", first &&
          first->ParameterData.BinaryData.Length == sizeof(bytes) &&
          first->ParameterData.BinaryData.Buffer &&
          RtlCompareMemory(first->ParameterData.BinaryData.Buffer, bytes, sizeof(bytes)) == sizeof(bytes));

    value.ParameterType = NdisParameterString;
    NdisInitUnicodeString(&value.ParameterData.StringData, L"4294967296");
    NdisWriteConfiguration(&s, cfg, &number, &value);
    check("NdisWriteConfiguration numeric text", s == NDIS_STATUS_SUCCESS);
    NdisReadConfiguration(&s, &read, cfg, &number, NdisParameterInteger);
    check("NdisReadConfiguration overflow", s == NDIS_STATUS_FAILURE && read == saved);

    NdisInitUnicodeString(&value.ParameterData.StringData, L"00-a5-FF");
    NdisWriteConfiguration(&s, cfg, &net, &value);
    check("NdisWriteConfiguration address text", s == NDIS_STATUS_SUCCESS);
    NdisReadNetworkAddress(&s, &saved, &length, cfg);
    check("NdisReadNetworkAddress hyphens and length", s == NDIS_STATUS_SUCCESS && saved &&
          length == sizeof(bytes) && RtlCompareMemory(saved, bytes, sizeof(bytes)) == sizeof(bytes));
    if (s != NDIS_STATUS_SUCCESS || length != sizeof(bytes)) saved = NULL;
    NdisInitUnicodeString(&value.ParameterData.StringData, L"1122");
    NdisWriteConfiguration(&s, cfg, &net, &value);
    check("NdisWriteConfiguration compact address text", s == NDIS_STATUS_SUCCESS);
    NdisReadNetworkAddress(&s, &address, &length, cfg);
    check("NdisReadNetworkAddress compact and storage", s == NDIS_STATUS_SUCCESS && address &&
          length == 2 && ((PUCHAR)address)[0] == 0x11 && ((PUCHAR)address)[1] == 0x22 &&
          saved && RtlCompareMemory(saved, bytes, sizeof(bytes)) == sizeof(bytes));
    NdisInitUnicodeString(&value.ParameterData.StringData, L"001122334455Z");
    NdisWriteConfiguration(&s, cfg, &net, &value);
    check("NdisWriteConfiguration malformed address text", s == NDIS_STATUS_SUCCESS);
    NdisReadNetworkAddress(&s, &address, &length, cfg);
    check("NdisReadNetworkAddress rejects trailing garbage", s == NDIS_STATUS_FAILURE && !address && !length);
    NdisCloseConfiguration(cfg);
}

static VOID allocationTests(VOID)
{
    NDIS_STATUS s;
    NDIS_HANDLE pool;
    PVOID memory = NULL;
    PNDIS_BUFFER buffer;
    s = NdisAllocateMemoryWithTag(&memory, 64, 'dNkW');
    check("NdisAllocateMemoryWithTag resident storage", s == NDIS_STATUS_SUCCESS && memory);
    if (!memory || s != NDIS_STATUS_SUCCESS) return;
    NdisAllocateBufferPool(&s, &pool, 1);
    check("NdisAllocateBufferPool", s == NDIS_STATUS_SUCCESS && pool);
    if (s == NDIS_STATUS_SUCCESS && pool) {
        NdisAllocateBuffer(&s, &buffer, pool, memory, 64);
        check("NdisAllocateBuffer descriptor", s == NDIS_STATUS_SUCCESS && buffer &&
              MmGetMdlByteCount(buffer) == 64 && MmGetMdlVirtualAddress(buffer) == memory);
        if (buffer && s == NDIS_STATUS_SUCCESS) NdisFreeBuffer(buffer);
        NdisFreeBufferPool(pool);
    }
    NdisFreeMemory(memory, 64, 0);
}

#ifndef WK_ND_VMM
typedef struct {
    KEVENT Event;
    volatile UINT Runs;
} FIRING;

static FIRING pending, miniPendingFiring, expired, miniExpiredFiring, periodic, periodicPending;
static NDIS_TIMER ordinaryPending, ordinaryExpired;
static NDIS_MINIPORT_TIMER miniPending, miniExpired, miniPeriodic, miniPeriodicPending;

static VOID countFiring(PVOID a, PVOID context, PVOID b, PVOID c)
{
    FIRING *f = context;
    (void)a; (void)b; (void)c;
    ++f->Runs;
    KeSetEvent(&f->Event, 0, FALSE);
}

static VOID settle(LONG ms)
{
    LARGE_INTEGER due;
    due.QuadPart = -ms * 10000L;
    KeDelayExecutionThread(KernelMode, FALSE, &due);
}

static BOOLEAN waitFiring(FIRING *f)
{
    LARGE_INTEGER due;
    due.QuadPart = -30000000L;
    return KeWaitForSingleObject(&f->Event, Executive, KernelMode, FALSE, &due) == STATUS_SUCCESS;
}

static VOID timerTests(NDIS_HANDLE adapter)
{
    KIRQL irql;
    LARGE_INTEGER due;
    BOOLEAN a, b, signaled, held, fired;

    KeInitializeEvent(&pending.Event, NotificationEvent, FALSE);
    KeInitializeEvent(&miniPendingFiring.Event, NotificationEvent, FALSE);
    KeInitializeEvent(&expired.Event, NotificationEvent, FALSE);
    KeInitializeEvent(&miniExpiredFiring.Event, NotificationEvent, FALSE);
    NdisInitializeTimer(&ordinaryPending, countFiring, &pending);
    NdisInitializeTimer(&ordinaryExpired, countFiring, &expired);
    NdisMInitializeTimer(&miniPending, adapter, countFiring, &miniPendingFiring);
    NdisMInitializeTimer(&miniExpired, adapter, countFiring, &miniExpiredFiring);
    NdisSetTimer(&ordinaryPending, 300);
    NdisMSetTimer(&miniPending, 300);
    NdisCancelTimer(&ordinaryPending, &a);
    NdisMCancelTimer(&miniPending, &b);
    settle(600);
    check("NdisCancelTimer pending TRUE and withdrawn", a && !pending.Runs);
    check("NdisMCancelTimer pending TRUE and withdrawn", b && !miniPendingFiring.Runs);

    /* UP guest. An already elapsed absolute due time queues the DPC
     * immediately. DISPATCH_LEVEL holds it until after the API under test. */
    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    NdisSetTimer(&ordinaryExpired, 0);
    signaled = KeReadStateTimer(&ordinaryExpired.Timer) != 0;
    held = expired.Runs == 0;
    NdisCancelTimer(&ordinaryExpired, &a);
    KeLowerIrql(irql);
    fired = waitFiring(&expired);
    check("NdisCancelTimer expired FALSE and callback owed", signaled && held && !a &&
          fired && expired.Runs == 1);

    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    NdisMSetTimer(&miniExpired, 0);
    signaled = KeReadStateTimer(&miniExpired.Timer) != 0;
    held = miniExpiredFiring.Runs == 0;
    NdisMCancelTimer(&miniExpired, &a);
    KeLowerIrql(irql);
    fired = waitFiring(&miniExpiredFiring);
    check("NdisMCancelTimer expired FALSE and callback owed", signaled && held && !a &&
          fired && miniExpiredFiring.Runs == 1);

    KeInitializeEvent(&periodic.Event, NotificationEvent, FALSE);
    KeInitializeEvent(&periodicPending.Event, NotificationEvent, FALSE);
    NdisMInitializeTimer(&miniPeriodic, adapter, countFiring, &periodic);
    NdisMInitializeTimer(&miniPeriodicPending, adapter, countFiring, &periodicPending);
    NdisMSetPeriodicTimer(&miniPeriodicPending, 300);
    NdisMCancelTimer(&miniPeriodicPending, &a);
    settle(650);
    check("NdisMCancelTimer periodic pending TRUE and withdrawn", a && !periodicPending.Runs);

    /* Set the host period through NDIS. Force only the underlying native
     * first deadline to elapse now, keeping the host's original period. */
    due.QuadPart = 0;
    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    NdisMSetPeriodicTimer(&miniPeriodic, 300);
    b = KeSetTimer(&miniPeriodic.Timer, due, &miniPeriodic.Dpc);
    signaled = KeReadStateTimer(&miniPeriodic.Timer) != 0;
    held = periodic.Runs == 0;
    NdisMCancelTimer(&miniPeriodic, &a);
    KeLowerIrql(irql);
    fired = waitFiring(&periodic);
    settle(900);
    check("NdisMCancelTimer periodic expired FALSE and no rearm",
          b && signaled && held && !a && fired && periodic.Runs == 1);
    NdisMCancelTimer(&miniPeriodic, &a);
}
#endif

static VOID controlTests(NDIS_HANDLE wrapper, BOOLEAN registered)
{
    NDIS_STRING name = NDIS_STRING_CONST("\\Device\\WkNdProbe");
    NDIS_STRING link = NDIS_STRING_CONST("\\DosDevices\\WkNdProbe");
    PDEVICE_OBJECT device = (PDEVICE_OBJECT)1;
    NDIS_HANDLE handle = (NDIS_HANDLE)1;
    NDIS_STATUS s = NdisMRegisterDevice(wrapper, &name, &link, major, &device, &handle);
    if (!registered) {
        check("NdisMRegisterDevice unregistered wrapper", s == NDIS_STATUS_NOT_SUPPORTED && !device && !handle);
        if (s == NDIS_STATUS_SUCCESS && handle) NdisMDeregisterDevice(handle);
        return;
    }
    check("NdisMRegisterDevice registered wrapper", s == NDIS_STATUS_SUCCESS && device && handle);
    if (s == NDIS_STATUS_SUCCESS && handle) {
#ifndef WK_ND_VMM
        if (NT_SUCCESS(IoDeleteSymbolicLink(&link))) {
            s = NdisMDeregisterDevice(handle);
            check("NdisMDeregisterDevice missing link refuses", s == NDIS_STATUS_FAILURE);
            if (s == NDIS_STATUS_FAILURE && NT_SUCCESS(IoCreateSymbolicLink(&link, &name)))
                check("NdisMDeregisterDevice retry", NdisMDeregisterDevice(handle) == NDIS_STATUS_SUCCESS);
            else check("NdisMDeregisterDevice retry", FALSE);
        } else {
            check("NdisMDeregisterDevice missing link setup", FALSE);
            NdisMDeregisterDevice(handle);
        }
#else
        check("NdisMDeregisterDevice normal", NdisMDeregisterDevice(handle) == NDIS_STATUS_SUCCESS);
#endif
    }
    check("NdisMDeregisterDevice null handle", NdisMDeregisterDevice(NULL) == NDIS_STATUS_FAILURE);
}

#if WK_ND_LEVEL
typedef struct {
    NDIS_MINIPORT_CHARACTERISTICS Base;
    PVOID CancelSendPacketsHandler;
    VOID (*PnPEventNotifyHandler)(NDIS_HANDLE, int, PVOID, ULONG);
    PVOID AdapterShutdownHandler;
    PVOID Reserved[4];
} CHARS51;
typedef char chars51Size[sizeof(CHARS51) == 0x7c ? 1 : -1];

__declspec(dllimport) UINT NdisGetVersion(VOID);
__declspec(dllimport) PVOID NdisGetRoutineAddress(PNDIS_STRING);
typedef VOID (*SET_TIMER_EX)(PNDIS_TIMER, UINT, PVOID);
typedef UINT (*PACKET_SIZE)(UINT);
typedef NDIS_HANDLE (*PACKET_POOL)(PNDIS_PACKET);
typedef VOID (*SET_ID)(PNDIS_PACKET, PVOID);
typedef PVOID (*GET_ID)(PNDIS_PACKET);

static SET_TIMER_EX setEx;
static NDIS_MINIPORT_TIMER contextTimer;
static KDPC rearmDpc;
static FIRING initialContext, nextContext;
static BOOLEAN rearmBeforeFiring;
static UINT profileEvents, profile;

static VOID pnp(NDIS_HANDLE adapter, int event, PVOID info, ULONG size)
{
    (void)adapter;
    if (event == 5 && info && size == sizeof(ULONG)) {
        profile = *(PULONG)info;
        ++profileEvents;
    }
}

static VOID rearm(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    rearmBeforeFiring = !initialContext.Runs && !nextContext.Runs;
    setEx((PNDIS_TIMER)&contextTimer, 600, &nextContext);
}

static PVOID lookup(PWSTR text)
{
    NDIS_STRING name;
    NdisInitUnicodeString(&name, text);
    return NdisGetRoutineAddress(&name);
}

static VOID level51Tests(NDIS_HANDLE adapter)
{
    PACKET_SIZE size = (PACKET_SIZE)lookup(L"NdisPacketSize");
    PACKET_POOL getPool = (PACKET_POOL)lookup(L"NdisGetPoolFromPacket");
    SET_ID setId = (SET_ID)lookup(L"NdisSetPacketCancelId");
    GET_ID getId = (GET_ID)lookup(L"NdisGetPacketCancelId");
    NDIS_HANDLE pool;
    NDIS_STATUS s;
    PNDIS_PACKET packet;
    KIRQL irql;
    BOOLEAN queued, signaled, first, second, cancelled;

    check("NdisGetVersion hosted 5.1", NdisGetVersion() == 0x00050001UL);
    setEx = (SET_TIMER_EX)lookup(L"NdisSetTimerEx");
    check("NdisGetRoutineAddress exact name", setEx && size && getPool && setId && getId);
    check("NdisGetRoutineAddress wrong case and missing", !lookup(L"ndisSetTimerEx") &&
          !lookup(L"WkNdProbeMissing"));
    NdisAllocatePacketPool(&s, &pool, 1, 13);
    check("NdisAllocatePacketPool protocol reservation", s == NDIS_STATUS_SUCCESS && pool);
    if (s == NDIS_STATUS_SUCCESS && pool) {
        NdisAllocatePacket(&s, &packet, pool);
        check("NdisAllocatePacket packet descriptor", s == NDIS_STATUS_SUCCESS && packet);
        if (s == NDIS_STATUS_SUCCESS && packet) {
            check("NdisPacketSize covers packet OOB", size &&
                  size(13) >= packet->Private.NdisPacketOobOffset + sizeof(NDIS_PACKET_OOB_DATA));
            check("NdisGetPoolFromPacket descriptor ownership", getPool && getPool(packet) == pool);
            if (setId) setId(packet, &nextContext);
            check("NdisSetPacketCancelId and NdisGetPacketCancelId", setId && getId &&
                  getId(packet) == &nextContext);
            NdisFreePacket(packet);
        }
        NdisFreePacketPool(pool);
    }
    if (!setEx) return;
    KeInitializeEvent(&initialContext.Event, NotificationEvent, FALSE);
    KeInitializeEvent(&nextContext.Event, NotificationEvent, FALSE);
    NdisMInitializeTimer(&contextTimer, adapter, countFiring, &initialContext);
    KeInitializeDpc(&rearmDpc, rearm, NULL);
    /* Same-CPU medium DPCs run in queue order. The expired timer's DPC
     * queues adapter work behind the rearm DPC already waiting there. */
    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    NdisMSetTimer(&contextTimer, 0);
    signaled = KeReadStateTimer(&contextTimer.Timer) != 0;
    queued = KeInsertQueueDpc(&rearmDpc, NULL, NULL);
    KeLowerIrql(irql);
    first = waitFiring(&initialContext);
    second = waitFiring(&nextContext);
    check("NdisSetTimerEx preserves admitted context and sets next context",
          signaled && queued && rearmBeforeFiring && first && second &&
          initialContext.Runs == 1 && nextContext.Runs == 1);
    NdisMCancelTimer(&contextTimer, &cancelled);
}
#endif

static NDIS_STATUS initialize(PNDIS_STATUS error, PUINT selected, PNDIS_MEDIUM media,
                              UINT count, NDIS_HANDLE adapter, NDIS_HANDLE config)
{
    *error = NDIS_STATUS_SUCCESS;
    for (*selected = 0; *selected < count && media[*selected] != NdisMedium802_3; ++*selected) {}
    if (*selected == count) {
        check("NDIS Ethernet medium offered", FALSE);
        finish();
        return NDIS_STATUS_UNSUPPORTED_MEDIA;
    }
    NdisMSetAttributesEx(adapter, adapter, 0, 0, NdisInterfaceInternal);
    check("NDIS Ethernet medium offered", TRUE);
    allocationTests();
    configTests(config);
#ifndef WK_ND_VMM
    timerTests(adapter);
    NdisWriteErrorLogEntry(adapter, NDIS_ERROR_CODE_DRIVER_FAILURE, 2, 0x574b4e44UL, 0x50524f42UL);
#endif
#if WK_ND_LEVEL
    level51Tests(adapter);
#else
    finish();
#endif
    return NDIS_STATUS_SUCCESS;
}

static VOID halt(NDIS_HANDLE adapter) { (void)adapter; }

static NDIS_STATUS query(NDIS_HANDLE adapter, NDIS_OID oid, PVOID data,
                         ULONG length, PULONG written, PULONG needed)
{
    (void)adapter;
    *written = *needed = 0;
    if (oid != OID_802_3_PERMANENT_ADDRESS && oid != OID_802_3_CURRENT_ADDRESS)
        return NDIS_STATUS_NOT_SUPPORTED;
    if (length < sizeof(mac)) {
        *needed = sizeof(mac);
        return NDIS_STATUS_INVALID_LENGTH;
    }
    NdisMoveMemory(data, mac, sizeof(mac));
    *written = sizeof(mac);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS reset(PBOOLEAN changed, NDIS_HANDLE adapter)
{ (void)adapter; *changed = FALSE; return NDIS_STATUS_SUCCESS; }
static NDIS_STATUS send(NDIS_HANDLE adapter, PNDIS_PACKET packet, UINT flags)
{ (void)adapter; (void)packet; (void)flags; return NDIS_STATUS_SUCCESS; }
static NDIS_STATUS set(NDIS_HANDLE adapter, NDIS_OID oid, PVOID data, ULONG length,
                       PULONG read, PULONG needed)
{ (void)adapter; (void)oid; (void)data; *read = length; *needed = 0; return NDIS_STATUS_SUCCESS; }

#if WK_ND_LEVEL
/* The profile notification precedes the host's first address query. The
 * query is at DISPATCH_LEVEL, so defer reporting to a passive worker. */
static NDIS_WORK_ITEM report;
static BOOLEAN reportQueued;

static VOID completeProfile(PNDIS_WORK_ITEM item, PVOID context)
{
    (void)item; (void)context;
    check("NDIS 5.1 initial AC power profile", profileEvents == 1 && profile == 1);
    finish();
}

static NDIS_STATUS query51(NDIS_HANDLE adapter, NDIS_OID oid, PVOID data,
                           ULONG length, PULONG written, PULONG needed)
{
    if (!reportQueued && oid == OID_802_3_PERMANENT_ADDRESS) {
        reportQueued = TRUE;
        NdisInitializeWorkItem(&report, completeProfile, NULL);
        NdisScheduleWorkItem(&report);
    }
    return query(adapter, oid, data, length, written, needed);
}
#endif

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NDIS_HANDLE wrapper;
    NDIS_STATUS s;
#if WK_ND_LEVEL
    CHARS51 chars;
    PNDIS_MINIPORT_CHARACTERISTICS c = &chars.Base;
#else
    NDIS_MINIPORT_CHARACTERISTICS chars;
    PNDIS_MINIPORT_CHARACTERISTICS c = &chars;
#endif
    C_ASSERT(sizeof(NDIS_MINIPORT_CHARACTERISTICS) == 0x60);
    NdisInitializeWrapper(&wrapper, driver, path, NULL);
    check("NdisInitializeWrapper", wrapper != NULL);
    if (!wrapper) {
        finish();
        return STATUS_UNSUCCESSFUL;
    }
    RtlZeroMemory(&chars, sizeof(chars));
    c->MajorNdisVersion = 3;
    check("NdisMRegisterMiniport short length precedes version",
          NdisMRegisterMiniport(wrapper, c, 1) == NDIS_STATUS_BAD_CHARACTERISTICS);
    check("NdisMRegisterMiniport legacy version refused",
          NdisMRegisterMiniport(wrapper, c, sizeof(chars)) == NDIS_STATUS_BAD_VERSION);
    c->MajorNdisVersion = 5;
    c->MinorNdisVersion = WK_ND_LEVEL;
    check("NdisMRegisterMiniport missing required callbacks",
          NdisMRegisterMiniport(wrapper, c, sizeof(chars)) == NDIS_STATUS_BAD_CHARACTERISTICS);
    controlTests(wrapper, FALSE);
    c->InitializeHandler = initialize;
    c->HaltHandler = halt;
    c->QueryInformationHandler = query;
    c->ResetHandler = reset;
    c->SendHandler = send;
    c->SetInformationHandler = set;
#if WK_ND_LEVEL
    c->QueryInformationHandler = query51;
    chars.PnPEventNotifyHandler = pnp;
    check("NdisMRegisterMiniport 5.1 short tail refused",
          NdisMRegisterMiniport(wrapper, c, sizeof(*c)) == NDIS_STATUS_BAD_CHARACTERISTICS);
#endif
    s = NdisMRegisterMiniport(wrapper, c, sizeof(chars));
#if WK_ND_LEVEL
    check("NdisMRegisterMiniport 5.1 admitted", s == NDIS_STATUS_SUCCESS);
#else
    check("NdisMRegisterMiniport 5.0 admitted", s == NDIS_STATUS_SUCCESS);
#endif
    if (s != NDIS_STATUS_SUCCESS) {
        NdisTerminateWrapper(wrapper, NULL);
        finish();
        return STATUS_UNSUCCESSFUL;
    }
    controlTests(wrapper, TRUE);
    return STATUS_SUCCESS;
}
