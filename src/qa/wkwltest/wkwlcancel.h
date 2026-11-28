/* The routed WKWLTEST's cancellation probe. Included only in its 5.1 build.
 * Layout of the cancel ID follows the XP DDK's NDIS_*_PACKET_CANCEL_ID.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define PROBE_COUNT 4
#define PROBE_SLOT(p) (((PVOID *)((PUCHAR)(p) + (p)->Private.NdisPacketOobOffset +                                   sizeof(NDIS_PACKET_OOB_DATA)))[8])

typedef struct {
    NDIS_HANDLE Handle;
    NDIS_EVENT Idle;
    NDIS_STATUS Status;
} PROBE_BINDING;
typedef struct {
    PROBE_BINDING *Binding;
    PNDIS_PACKET Native, Shadow;
    PNDIS_BUFFER Buffer;
    NDIS_EVENT Done;
    LONG Completions;
    NDIS_STATUS Status;
    UCHAR Frame[60];
} PROBE_SEND;
static struct {
    NDIS_HANDLE Control, Adapter;
    PDRIVER_UNLOAD NativeUnload;
    NDIS_SPIN_LOCK Lock;
    BOOLEAN Active, Draining;
    WCHAR Name[260];
    USHORT NameLength;
    PNDIS_PACKET Pending[PROBE_COUNT];
    NDIS_EVENT Ready;
    PROBE_SEND Sends[PROBE_COUNT];
} probe;

static PNDIS_PACKET (*prepareProbeSend)(NDIS_HANDLE, PNDIS_PACKET);
static VOID (*releaseProbeSend)(PNDIS_PACKET);
static VOID (*submitProbeSend)(PNDIS_STATUS, NDIS_HANDLE, PNDIS_PACKET);
static VOID (*cancelProbeSend)(NDIS_HANDLE, PVOID);
static PVOID (*probeGetId)(PNDIS_PACKET);
static VOID (*completeProbeSend)(NDIS_HANDLE, PNDIS_PACKET, NDIS_STATUS);

typedef char WKWL_name_offset[(FIELD_OFFSET(NDIS_MINIPORT_BLOCK, MiniportName) == 16) ? 1 : -1];

static VOID probeAdapter(NDIS_HANDLE adapter)
{
    /* The Me and 2000 DDK ndis.h layouts both put MiniportName at
     * byte 16 on x86. It is the native binding name, rather than the
     * display name returned by NdisMQueryAdapterInstanceName. */
    PNDIS_STRING name = &((PNDIS_MINIPORT_BLOCK)adapter)->MiniportName;
    if (!probe.Control || !name->Buffer || !name->Length || name->Length % sizeof(WCHAR) ||
        name->Length > name->MaximumLength || name->Length > sizeof(probe.Name)) return;
    NdisAcquireSpinLock(&probe.Lock);
    if (!probe.Adapter) {
        copy(probe.Name, name->Buffer, name->Length);
        probe.NameLength = name->Length;
        probe.Adapter = adapter;
    }
    NdisReleaseSpinLock(&probe.Lock);
}
static VOID finishProbePackets(NDIS_HANDLE adapter, PVOID id, NDIS_STATUS status, BOOLEAN drain)
{
    PNDIS_PACKET packets[PROBE_COUNT];
    unsigned i, n = 0;
    if (!probe.Control) return;
    NdisAcquireSpinLock(&probe.Lock);
    if (adapter == probe.Adapter) {
        if (drain) probe.Draining = TRUE;
        for (i = 0; i < PROBE_COUNT; ++i)
            if (probe.Pending[i] && (!id || PROBE_SLOT(probe.Pending[i]) == id)) {
                packets[n++] = probe.Pending[i];
                probe.Pending[i] = NULL;
            }
    }
    NdisReleaseSpinLock(&probe.Lock);
    for (i = 0; i < n; ++i) completeProbeSend(adapter, packets[i], status);
}
static VOID cancelProbePackets(NDIS_HANDLE context, PVOID id)
{
    WKWL_ADAPTER *a = context;
    finishProbePackets(a->Handle, id, NDIS_STATUS_REQUEST_ABORTED, FALSE);
}
static BOOLEAN holdProbePacket(NDIS_HANDLE adapter, PNDIS_PACKET packet, NDIS_STATUS *status)
{
    unsigned i, count;
    PVOID token;
    if (!probe.Control || !(token = probeGetId(packet))) return FALSE;
    *status = NDIS_STATUS_FAILURE;
    /* The imported getter identifies an owned shadow before the XP inline
     * form touches the slot. Ordinary traffic never reads that field. */
    if (PROBE_SLOT(packet) != token) return TRUE;
    NdisAcquireSpinLock(&probe.Lock);
    if (probe.Adapter == adapter && probe.Active && !probe.Draining) {
        for (i = 0; i < PROBE_COUNT; ++i)
            if (!probe.Pending[i]) { probe.Pending[i] = packet; *status = NDIS_STATUS_PENDING; break; }
        for (count = 0; count < PROBE_COUNT && probe.Pending[count]; ++count) { }
        if (count == PROBE_COUNT) NdisSetEvent(&probe.Ready);
    }
    NdisReleaseSpinLock(&probe.Lock);
    return TRUE;
}
static VOID probeOpenDone(NDIS_HANDLE context, NDIS_STATUS status, NDIS_STATUS error)
{
    PROBE_BINDING *b = context;
    (void)error;
    b->Status = status;
    NdisSetEvent(&b->Idle);
}
static VOID probeCloseDone(NDIS_HANDLE context, NDIS_STATUS status)
{
    probeOpenDone(context, status, status);
}
static VOID probeSendDone(NDIS_HANDLE context, PNDIS_PACKET native, NDIS_STATUS status)
{
    unsigned i;
    for (i = 0; i < PROBE_COUNT; ++i) {
        PROBE_SEND *s = &probe.Sends[i];
        if (s->Native == native && s->Binding == context) {
            if (NdisInterlockedIncrement(&s->Completions) == 1) {
                s->Status = status;
                NdisSetEvent(&s->Done);
            }
            return;
        }
    }
}
static NDIS_STATUS probeReceive(NDIS_HANDLE c, NDIS_HANDLE mac, PVOID h, UINT nh, PVOID b, UINT nb, UINT total)
{
    (void)c; (void)mac; (void)h; (void)nh; (void)b; (void)nb; (void)total;
    return NDIS_STATUS_NOT_ACCEPTED;
}
static VOID probeStatus(NDIS_HANDLE c, NDIS_STATUS s, PVOID b, UINT n)
{ (void)c; (void)s; (void)b; (void)n; }
static VOID probeStatusDone(NDIS_HANDLE c) { (void)c; }

static NDIS_STATUS runProbe(PNDIS_STRING name, NDIS_HANDLE adapter)
{
    static const char *labels[] = { "A:X[1]", "A:X[2]", "A:Y", "B:X" };
    NDIS_PROTOCOL_CHARACTERISTICS c;
    NDIS_STATUS status, error, result = NDIS_STATUS_FAILURE;
    NDIS_HANDLE protocols[2] = { NULL, NULL }, packets = NULL, buffers = NULL;
    NDIS_MEDIUM medium = NdisMedium802_3;
    PROBE_BINDING bindings[2];
    UINT selected, i, opened = 0, submitted = 0;
    zero(&c, sizeof(c)); zero(bindings, sizeof(bindings)); zero(probe.Sends, sizeof(probe.Sends));
    c.MajorNdisVersion = 3;
    c.OpenAdapterCompleteHandler = probeOpenDone;
    c.CloseAdapterCompleteHandler = probeCloseDone;
    c.SendCompleteHandler = probeSendDone;
    c.ReceiveHandler = probeReceive;
    c.ReceiveCompleteHandler = probeStatusDone;
    c.StatusHandler = probeStatus;
    c.StatusCompleteHandler = probeStatusDone;
    for (; opened < 2; ++opened) {
        PROBE_BINDING *b = &bindings[opened];
        NdisInitUnicodeString(&c.Name, opened ? L"WKWL51CANCELB" : L"WKWL51CANCELA");
        NdisRegisterProtocol(&status, &protocols[opened], &c, sizeof(c));
        if (status != NDIS_STATUS_SUCCESS) { protocols[opened] = NULL; goto done; }
        NdisInitializeEvent(&b->Idle);
        NdisOpenAdapter(&status, &error, &b->Handle, &selected, &medium, 1, protocols[opened], b, name, 0, NULL);
        if (status == NDIS_STATUS_PENDING) { NdisWaitEvent(&b->Idle, 0); status = b->Status; }
        if (status != NDIS_STATUS_SUCCESS) goto done;
    }
    NdisAllocatePacketPoolEx(&status, &packets, PROBE_COUNT, 0, 0);
    if (status != NDIS_STATUS_SUCCESS) { packets = NULL; goto done; }
    NdisAllocateBufferPool(&status, &buffers, PROBE_COUNT);
    if (status != NDIS_STATUS_SUCCESS) { buffers = NULL; goto done; }
    for (i = 0; i < PROBE_COUNT; ++i) {
        PROBE_SEND *s = &probe.Sends[i];
        s->Binding = &bindings[i == 3];
        NdisInitializeEvent(&s->Done);
        NdisAllocatePacket(&status, &s->Native, packets);
        if (status != NDIS_STATUS_SUCCESS) { s->Native = NULL; goto done; }
        NdisAllocateBuffer(&status, &s->Buffer, buffers, s->Frame, sizeof(s->Frame));
        if (status != NDIS_STATUS_SUCCESS) { s->Buffer = NULL; goto done; }
        NdisChainBufferAtFront(s->Native, s->Buffer);
        s->Shadow = prepareProbeSend(s->Binding->Handle, s->Native);
        if (!s->Shadow) goto done;
        PROBE_SLOT(s->Shadow) = (PVOID)(i == 2 ? 2 : 1);
    }
    for (; submitted < PROBE_COUNT; ++submitted) {
        PROBE_SEND *s = &probe.Sends[submitted];
        submitProbeSend(&status, s->Binding->Handle, s->Shadow);
        if (status != NDIS_STATUS_PENDING) probeSendDone(s->Binding, s->Native, status);
    }
    if (NdisWaitEvent(&probe.Ready, 5000)) {
        say("cancel A:X", 1);
        cancelProbeSend(bindings[0].Handle, (PVOID)1);
        result = NDIS_STATUS_SUCCESS;
    } else say("pending probe timed out", 0);
    finishProbePackets(adapter, NULL, NDIS_STATUS_SUCCESS, TRUE);
    for (i = 0; i < submitted; ++i) {
        PROBE_SEND *s = &probe.Sends[i];
        if (!NdisWaitEvent(&s->Done, 5000)) {
            say("native send completion timed out", i);
            result = NDIS_STATUS_FAILURE;
            /* Native NDIS still owns the descriptor and the binding. */
            while (!NdisWaitEvent(&s->Done, 5000)) { }
        }
        say(labels[i], (ULONG)s->Status);
        if (s->Completions != 1 || s->Status != (i < 2 ? NDIS_STATUS_REQUEST_ABORTED : NDIS_STATUS_SUCCESS))
            result = NDIS_STATUS_FAILURE;
    }
done:
    for (i = 0; i < PROBE_COUNT; ++i) {
        PROBE_SEND *s = &probe.Sends[i];
        if (s->Shadow) releaseProbeSend(s->Shadow);
        if (s->Native) NdisFreePacket(s->Native);
        if (s->Buffer) NdisFreeBuffer(s->Buffer);
    }
    if (buffers) NdisFreeBufferPool(buffers);
    if (packets) NdisFreePacketPool(packets);
    while (opened) {
        PROBE_BINDING *b = &bindings[--opened];
        NdisResetEvent(&b->Idle);
        NdisCloseAdapter(&status, b->Handle);
        if (status == NDIS_STATUS_PENDING) NdisWaitEvent(&b->Idle, 0);
    }
    for (i = 0; i < 2; ++i)
        if (protocols[i]) NdisDeregisterProtocol(&status, protocols[i]);
    say("cancel probe result", (ULONG)result);
    return result;
}
static NTSTATUS probeControl(PDEVICE_OBJECT d, PIRP irp)
{
    NDIS_STRING name;
    WCHAR storage[260];
    NDIS_HANDLE adapter = NULL;
    NTSTATUS status = STATUS_SUCCESS;
    (void)d;
    switch (IoGetCurrentIrpStackLocation(irp)->MajorFunction) {
    case IRP_MJ_CREATE:
        NdisAcquireSpinLock(&probe.Lock);
        if (!probe.Active && probe.Adapter) {
            probe.Active = TRUE; probe.Draining = FALSE;
            adapter = probe.Adapter;
            copy(storage, probe.Name, probe.NameLength);
            name.Buffer = storage; name.Length = probe.NameLength; name.MaximumLength = sizeof(storage);
            NdisResetEvent(&probe.Ready);
        }
        NdisReleaseSpinLock(&probe.Lock);
        if (!adapter) status = STATUS_DEVICE_NOT_READY;
        else {
            if (runProbe(&name, adapter) != NDIS_STATUS_SUCCESS) status = STATUS_UNSUCCESSFUL;
            NdisAcquireSpinLock(&probe.Lock); probe.Active = FALSE; NdisReleaseSpinLock(&probe.Lock);
        }
        break;
    case IRP_MJ_READ:
        status = STATUS_END_OF_FILE;
        break;
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}
static VOID unloadProbe(PDRIVER_OBJECT driver)
{
    NdisMDeregisterDevice(probe.Control);
    probe.Control = NULL;
    NdisFreeSpinLock(&probe.Lock);
    if (probe.NativeUnload) probe.NativeUnload(driver);
}
static VOID registerProbe(PDRIVER_OBJECT driver, NDIS_HANDLE wrapper)
{
    NDIS_STRING prepare = NDIS_STRING_CONST("WkN51PrepareSend");
    NDIS_STRING release = NDIS_STRING_CONST("WkN51ReleaseSend");
    NDIS_STRING submit = NDIS_STRING_CONST("NdisSend");
    NDIS_STRING cancel = NDIS_STRING_CONST("NdisCancelSendPackets");
    NDIS_STRING get = NDIS_STRING_CONST("NdisGetPacketCancelId");
    NDIS_STRING complete = NDIS_STRING_CONST("NdisMSendComplete");
    NDIS_STRING device = NDIS_STRING_CONST("\\Device\\WKWLTEST51");
    NDIS_STRING link = NDIS_STRING_CONST("\\DosDevices\\WKWLTEST51");
    PDRIVER_DISPATCH major[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDEVICE_OBJECT object;
    NDIS_STATUS status;
    prepareProbeSend = (PNDIS_PACKET (*)(NDIS_HANDLE, PNDIS_PACKET))NdisGetRoutineAddress(&prepare);
    if (!prepareProbeSend) return;
    releaseProbeSend = (VOID (*)(PNDIS_PACKET))NdisGetRoutineAddress(&release);
    submitProbeSend = (VOID (*)(PNDIS_STATUS, NDIS_HANDLE, PNDIS_PACKET))NdisGetRoutineAddress(&submit);
    cancelProbeSend = (VOID (*)(NDIS_HANDLE, PVOID))NdisGetRoutineAddress(&cancel);
    probeGetId = (PVOID (*)(PNDIS_PACKET))NdisGetRoutineAddress(&get);
    completeProbeSend = (VOID (*)(NDIS_HANDLE, PNDIS_PACKET, NDIS_STATUS))NdisGetRoutineAddress(&complete);
    if (!releaseProbeSend || !submitProbeSend || !cancelProbeSend || !probeGetId || !completeProbeSend) return;
    zero(major, sizeof(major));
    major[IRP_MJ_CREATE] = major[IRP_MJ_CLOSE] = major[IRP_MJ_READ] = probeControl;
    NdisAllocateSpinLock(&probe.Lock);
    NdisInitializeEvent(&probe.Ready);
    status = NdisMRegisterDevice(wrapper, &device, &link, major, &object, &probe.Control);
    if (status == NDIS_STATUS_SUCCESS) {
        probe.NativeUnload = driver->DriverUnload;
        driver->DriverUnload = unloadProbe;
    } else {
        probe.Control = NULL;
        NdisFreeSpinLock(&probe.Lock);
    }
    say("cancel probe control device", (ULONG)status);
}
