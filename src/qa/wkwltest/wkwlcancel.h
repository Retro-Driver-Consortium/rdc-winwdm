/* The routed WKWLTEST's cancellation probe, used by the native 5.1 fixture.
 * Layout of the cancel ID follows the XP DDK's NDIS_*_PACKET_CANCEL_ID.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwlprobeio.h"
#define PROBE_SLOT(p) (((PVOID *)((PUCHAR)(p) + (p)->Private.NdisPacketOobOffset + sizeof(NDIS_PACKET_OOB_DATA)))[8])

static struct {
    NDIS_HANDLE Control, Adapter;
    PDRIVER_UNLOAD NativeUnload;
    NDIS_SPIN_LOCK Lock;
    BOOLEAN Active, Draining;
    WCHAR Name[260];
    USHORT NameLength;
    PNDIS_PACKET Pending[PROBE_COUNT];
    NDIS_EVENT Ready;
    PROBE_IO Io;
    NDIS_STRING BindingName;
    ANSI_STRING AnsiBindingName;
    WCHAR BindingNameStorage[260];
    char AnsiBindingNameStorage[5];
    NDIS_MEDIUM Medium;
    UINT Selected;
    NDIS_STATUS OpenError;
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
        name->Length > name->MaximumLength || name->Length >= sizeof(probe.Name)) return;
    NdisAcquireSpinLock(&probe.Lock);
    if (!probe.Adapter) {
        say("probe adapter name length", name->Length);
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
        PROBE_SEND *s = &probe.Io.Sends[i];
        if (s->Native == native && s->Binding == context) {
            recordProbeCompletion(&probe.Lock, s, status);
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

static NDIS_STATUS runProbe(NDIS_HANDLE adapter)
{
    static const char *labels[] = { "A:X[1]", "A:X[2]", "A:Y", "B:X" };
    NDIS50_PROTOCOL_CHARACTERISTICS c;
    NDIS_STATUS status, result = NDIS_STATUS_FAILURE;
    unsigned i, opened;

    if (!cleanProbe(&probe.Io, releaseProbeSend, FALSE)) goto failed;
    zero(&c, sizeof(c));
    zero(probe.Io.Bindings, sizeof(probe.Io.Bindings));
    probe.Medium = NdisMedium802_3;
    NdisAcquireSpinLock(&probe.Lock);
    if (probe.Adapter != adapter) { NdisReleaseSpinLock(&probe.Lock); goto failed; }
    probe.Draining = FALSE;
    NdisResetEvent(&probe.Ready);
    copy(probe.BindingNameStorage, probe.Name, probe.NameLength);
    probe.BindingNameStorage[probe.NameLength / sizeof(WCHAR)] = 0;
    probe.BindingName.Buffer = probe.BindingNameStorage;
    probe.BindingName.Length = probe.NameLength;
    probe.BindingName.MaximumLength = sizeof(probe.BindingNameStorage);
    NdisReleaseSpinLock(&probe.Lock);
    if (probe.BindingName.Length >= 2 * sizeof(WCHAR))
        say("probe adapter name prefix", ((ULONG)probe.BindingNameStorage[0] << 16) |
                                          probe.BindingNameStorage[1]);
    c.MajorNdisVersion = 3;
    c.OpenAdapterCompleteHandler = probeOpenDone;
    c.CloseAdapterCompleteHandler = probeCloseDone;
    c.SendCompleteHandler = probeSendDone;
    c.ReceiveHandler = probeReceive;
    c.ReceiveCompleteHandler = probeStatusDone;
    c.StatusHandler = probeStatus;
    c.StatusCompleteHandler = probeStatusDone;
    for (opened = 0; opened < 2; ++opened) {
        PROBE_BINDING *b = &probe.Io.Bindings[opened];
        NdisInitUnicodeString(&c.Name, opened ? L"WKWL51CANCELB" : L"WKWL51CANCELA");
        status = registerProbeProtocol(&probe.Io.Protocols[opened], &c);
        say("probe protocol version", c.MajorNdisVersion);
        say("probe register protocol", status);
        if (status != NDIS_STATUS_SUCCESS) { probe.Io.Protocols[opened] = NULL; goto done; }
        NdisInitializeEvent(&b->Idle);
        NdisOpenAdapter(&status, &probe.OpenError, &b->Handle, &probe.Selected, &probe.Medium,
                        1, probe.Io.Protocols[opened], b, &probe.BindingName, 0, NULL);
        say("probe native open return", status);
        if (probeAnsiBinding(status, c.MajorNdisVersion, &probe.BindingName,
                             &probe.AnsiBindingName, probe.AnsiBindingNameStorage, sizeof(probe.AnsiBindingNameStorage))) {
            NdisOpenAdapter(&status, &probe.OpenError, &b->Handle, &probe.Selected, &probe.Medium,
                            1, probe.Io.Protocols[opened], b, (PNDIS_STRING)&probe.AnsiBindingName, 0, NULL);
            say("probe ANSI open return", status);
        }
        say("probe native open error", probe.OpenError);
        if (status == NDIS_STATUS_PENDING) {
            b->Opening = TRUE;
            if (!waitProbe(&b->Idle, FALSE, "native open timed out", opened)) goto failed;
            b->Opening = FALSE;
            status = b->Status;
        }
        if (status != NDIS_STATUS_SUCCESS) goto done;
        say("probe native open completion", status);
        b->Open = TRUE;
    }
    NdisAllocatePacketPoolEx(&status, &probe.Io.Packets, PROBE_COUNT, 0, 0);
    if (status != NDIS_STATUS_SUCCESS) { say("probe packet pool", status); probe.Io.Packets = NULL; goto done; }
    NdisAllocateBufferPool(&status, &probe.Io.Buffers, PROBE_COUNT);
    if (status != NDIS_STATUS_SUCCESS) { say("probe buffer pool", status); probe.Io.Buffers = NULL; goto done; }
    for (i = 0; i < PROBE_COUNT; ++i) {
        PROBE_SEND *s = &probe.Io.Sends[i];
        s->Binding = &probe.Io.Bindings[i == 3];
        NdisInitializeEvent(&s->Done);
        NdisAllocatePacket(&status, &s->Native, probe.Io.Packets);
        if (status != NDIS_STATUS_SUCCESS) { say("probe allocate packet", status); s->Native = NULL; goto done; }
        NdisAllocateBuffer(&status, &s->Buffer, probe.Io.Buffers, s->Frame, sizeof(s->Frame));
        if (status != NDIS_STATUS_SUCCESS) { say("probe allocate buffer", status); s->Buffer = NULL; goto done; }
        NdisChainBufferAtFront(s->Native, s->Buffer);
        s->Shadow = prepareProbeSend(s->Binding->Handle, s->Native);
        if (!s->Shadow) { say("probe prepare send failed", i); goto done; }
        PROBE_SLOT(s->Shadow) = (PVOID)(i == 2 ? 2 : 1);
    }
    for (; probe.Io.Submitted < PROBE_COUNT; ++probe.Io.Submitted) {
        PROBE_SEND *s = &probe.Io.Sends[probe.Io.Submitted];
        submitProbeSend(&status, s->Binding->Handle, s->Shadow);
        say("probe submit send", status);
        if (status != NDIS_STATUS_PENDING) probeSendDone(s->Binding, s->Native, status);
    }
    if (NdisWaitEvent(&probe.Ready, PROBE_TIMEOUT)) {
        say("cancel A:X", 1);
        cancelProbeSend(probe.Io.Bindings[0].Handle, (PVOID)1);
        result = NDIS_STATUS_SUCCESS;
    } else say("pending probe timed out", 0);
    finishProbePackets(adapter, NULL, NDIS_STATUS_SUCCESS, TRUE);
    for (i = 0; i < probe.Io.Submitted; ++i) {
        PROBE_SEND *s = &probe.Io.Sends[i];
        NDIS_STATUS completion;
        LONG count;
        if (!waitProbe(&s->Done, FALSE, "native send completion timed out", i)) goto failed;
        NdisAcquireSpinLock(&probe.Lock);
        completion = s->Status;
        count = s->Completions;
        NdisReleaseSpinLock(&probe.Lock);
        say(labels[i], (ULONG)completion);
        if (count != 1 || completion != (i < 2 ? NDIS_STATUS_REQUEST_ABORTED : NDIS_STATUS_SUCCESS))
            result = NDIS_STATUS_FAILURE;
    }
done:
    if (!cleanProbe(&probe.Io, releaseProbeSend, FALSE)) goto failed;
    say("cancel probe result", (ULONG)result);
    return result;
failed:
    say("cancel probe result", (ULONG)NDIS_STATUS_FAILURE);
    return NDIS_STATUS_FAILURE;
}
static NTSTATUS probeControl(PDEVICE_OBJECT d, PIRP irp)
{
    NDIS_HANDLE adapter = NULL;
    NTSTATUS status = STATUS_SUCCESS;
    (void)d;
    switch (IoGetCurrentIrpStackLocation(irp)->MajorFunction) {
    case IRP_MJ_CREATE:
        say("probe control create", 0);
        NdisAcquireSpinLock(&probe.Lock);
        if (!probe.Active && probe.Adapter) {
            probe.Active = TRUE;
            adapter = probe.Adapter;
        }
        NdisReleaseSpinLock(&probe.Lock);
        if (!adapter) status = STATUS_DEVICE_NOT_READY;
        else {
            if (runProbe(adapter) != NDIS_STATUS_SUCCESS) status = STATUS_UNSUCCESSFUL;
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
    while (!cleanProbe(&probe.Io, releaseProbeSend, TRUE)) NdisMSleep(10000);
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
