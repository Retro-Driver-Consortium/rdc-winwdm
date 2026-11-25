/* PortCls helper objects: service groups, registry keys, DMA channels, port
 * events and the PortCls version object. */
#include <initguid.h>
#include "pcint.h"

/* Kernel-mode PortCls drivers use the DDK punknown.h IID_IUnknown, whose
 * third Data4 byte is C0; COM's IID_IUnknown is accepted as well. */
const GUID WhIidUnknown = {0, 0, 0, {0, 0, 0xc0, 0, 0, 0, 0, 0x46}};
static const GUID comUnknown = {0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

BOOLEAN PcIsUnknown(const GUID *id)
{
    return PcGuidEqual(id, &WhIidUnknown) || PcGuidEqual(id, &comUnknown);
}
/* KS GUIDs are only declared by the MinGW ks.h. */
const GUID KSPROPSETID_Pin = {STATIC_KSPROPSETID_Pin};
const GUID KSPROPSETID_Topology = {STATIC_KSPROPSETID_Topology};
const GUID KSPROPSETID_Connection = {STATIC_KSPROPSETID_Connection};
const GUID KSPROPSETID_Audio = {STATIC_KSPROPSETID_Audio};
const GUID KSPROPSETID_General = {STATIC_KSPROPSETID_General};
const GUID KSINTERFACESETID_Standard = {STATIC_KSINTERFACESETID_Standard};
const GUID KSMEDIUMSETID_Standard = {STATIC_KSMEDIUMSETID_Standard};
const GUID KSDATAFORMAT_TYPE_AUDIO = {STATIC_KSDATAFORMAT_TYPE_AUDIO};
const GUID KSDATAFORMAT_SUBTYPE_PCM = {STATIC_KSDATAFORMAT_SUBTYPE_PCM};
const GUID KSDATAFORMAT_SPECIFIER_WAVEFORMATEX = {STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX};
const GUID KSDATAFORMAT_SPECIFIER_DSOUND = {STATIC_KSDATAFORMAT_SPECIFIER_DSOUND};
const GUID KSCATEGORY_AUDIO = {STATIC_KSCATEGORY_AUDIO};


BOOLEAN PcGuidEqual(const GUID *a, const GUID *b)
{
    const ULONG *x = (const ULONG *)a, *y = (const ULONG *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

/* ------------------------------------------------------------ service group */

#define PC_GROUP_MEMBERS 16
typedef struct {
    const IServiceGroupVtbl *Vtbl;
    LONG References;
    KSPIN_LOCK Lock;
    KDPC Dpc;
    KTIMER Timer;
    PSERVICESINK Members[PC_GROUP_MEMBERS];
    ULONG Count;
    BOOLEAN Delayed;
} PC_GROUP;

static NTSTATUS NTAPI groupQuery(PSERVICEGROUP iface, REFIID id, PVOID *out)
{
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IServiceSink) || PcGuidEqual(id, &IID_IServiceGroup)) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI groupAddRef(PSERVICEGROUP iface) { return (ULONG)WhInterlockedAdd(&((PC_GROUP *)iface)->References, 1); }

static ULONG NTAPI groupRelease(PSERVICEGROUP iface)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    LONG n = WhInterlockedAdd(&g->References, -1);
    if (!n) {
        ULONG i;
        if (g->Delayed) KeCancelTimer(&g->Timer);
        KeRemoveQueueDpc(&g->Dpc);
        for (i = 0; i < g->Count; ++i) g->Members[i]->lpVtbl->Release(g->Members[i]);
        WhFree(g);
    }
    return (ULONG)n;
}

static VOID NTAPI groupDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_GROUP *g = context;
    PSERVICESINK members[PC_GROUP_MEMBERS];
    ULONG count, i;
    (void)dpc; (void)a; (void)b;
    KeAcquireSpinLockAtDpcLevel(&g->Lock);
    count = g->Count;
    for (i = 0; i < count; ++i) { members[i] = g->Members[i]; members[i]->lpVtbl->AddRef(members[i]); }
    KeReleaseSpinLockFromDpcLevel(&g->Lock);
    for (i = 0; i < count; ++i) {
        members[i]->lpVtbl->RequestService(members[i]);
        members[i]->lpVtbl->Release(members[i]);
    }
}

static VOID NTAPI groupRequestService(PSERVICEGROUP iface)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) KeInsertQueueDpc(&g->Dpc, NULL, NULL);
    else {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        groupDpc(&g->Dpc, g, NULL, NULL);
        KeLowerIrql(old);
    }
}

static NTSTATUS NTAPI groupAddMember(PSERVICEGROUP iface, PSERVICESINK sink)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    KIRQL old;
    NTSTATUS status = STATUS_SUCCESS;
    KeAcquireSpinLock(&g->Lock, &old);
    if (g->Count >= PC_GROUP_MEMBERS) status = STATUS_INSUFFICIENT_RESOURCES;
    else { sink->lpVtbl->AddRef(sink); g->Members[g->Count++] = sink; }
    KeReleaseSpinLock(&g->Lock, old);
    return status;
}

static VOID NTAPI groupRemoveMember(PSERVICEGROUP iface, PSERVICESINK sink)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    KIRQL old;
    ULONG i;
    BOOLEAN found = FALSE;
    KeAcquireSpinLock(&g->Lock, &old);
    for (i = 0; i < g->Count; ++i)
        if (g->Members[i] == sink) {
            g->Members[i] = g->Members[--g->Count];
            found = TRUE;
            break;
        }
    KeReleaseSpinLock(&g->Lock, old);
    if (found) sink->lpVtbl->Release(sink);
}

static VOID NTAPI groupSupportDelayed(PSERVICEGROUP iface)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    if (!g->Delayed) { KeInitializeTimer(&g->Timer); g->Delayed = TRUE; }
}

static VOID NTAPI groupRequestDelayed(PSERVICEGROUP iface, ULONGLONG delay)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    LARGE_INTEGER due;
    groupSupportDelayed(iface);
    due.QuadPart = (LONGLONG)delay > 0 ? -(LONGLONG)delay : (LONGLONG)delay;
    KeSetTimer(&g->Timer, due, &g->Dpc);
}

static VOID NTAPI groupCancelDelayed(PSERVICEGROUP iface)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    if (g->Delayed) KeCancelTimer(&g->Timer);
}

static const IServiceGroupVtbl groupVtbl = {
    groupQuery, groupAddRef, groupRelease, groupRequestService, groupAddMember, groupRemoveMember,
    groupSupportDelayed, groupRequestDelayed, groupCancelDelayed
};

NTSTATUS NTAPI PcNewServiceGroup(PSERVICEGROUP *out, PUNKNOWN outer)
{
    PC_GROUP *g;
    (void)outer;
    if (!out) return STATUS_INVALID_PARAMETER;
    g = WhAlloc(NonPagedPool, sizeof(*g));
    *out = NULL;
    if (!g) return STATUS_INSUFFICIENT_RESOURCES;
    g->Vtbl = &groupVtbl;
    g->References = 1;
    KeInitializeSpinLock(&g->Lock);
    KeInitializeDpc(&g->Dpc, groupDpc, g);
    *out = (PSERVICEGROUP)g;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------- registry key */

typedef struct {
    const IRegistryKeyVtbl *Vtbl;
    LONG References;
    HANDLE Key;
    BOOLEAN Deleted;
} PC_KEY;
extern const IRegistryKeyVtbl PcKeyVtbl;

static NTSTATUS NTAPI keyQuery(PREGISTRYKEY iface, REFIID id, PVOID *out)
{
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IRegistryKey)) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI keyAddRef(PREGISTRYKEY iface) { return (ULONG)WhInterlockedAdd(&((PC_KEY *)iface)->References, 1); }

static ULONG NTAPI keyRelease(PREGISTRYKEY iface)
{
    PC_KEY *k = (PC_KEY *)iface;
    LONG n = WhInterlockedAdd(&k->References, -1);
    if (!n) { if (k->Key) ZwClose(k->Key); WhFree(k); }
    return (ULONG)n;
}

static NTSTATUS NTAPI keyQueryKey(PREGISTRYKEY iface, KEY_INFORMATION_CLASS c, PVOID info, ULONG length, PULONG result)
{
    return ZwQueryKey(((PC_KEY *)iface)->Key, c, info, length, result);
}

static NTSTATUS NTAPI keyEnumerateKey(PREGISTRYKEY iface, ULONG index, KEY_INFORMATION_CLASS c, PVOID info, ULONG length, PULONG result)
{
    return ZwEnumerateKey(((PC_KEY *)iface)->Key, index, c, info, length, result);
}

static NTSTATUS NTAPI keyQueryValue(PREGISTRYKEY iface, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS c, PVOID info, ULONG length, PULONG result)
{
    return ZwQueryValueKey(((PC_KEY *)iface)->Key, name, c, info, length, result);
}

static NTSTATUS NTAPI keyEnumerateValue(PREGISTRYKEY iface, ULONG index, KEY_VALUE_INFORMATION_CLASS c, PVOID info, ULONG length, PULONG result)
{
    return ZwEnumerateValueKey(((PC_KEY *)iface)->Key, index, c, info, length, result);
}

static NTSTATUS NTAPI keySetValue(PREGISTRYKEY iface, PUNICODE_STRING name, ULONG type, PVOID data, ULONG size)
{
    return ZwSetValueKey(((PC_KEY *)iface)->Key, name, 0, type, data, size);
}

static NTSTATUS NTAPI keyQueryValues(PREGISTRYKEY iface, PRTL_QUERY_REGISTRY_TABLE table, PVOID context)
{
    return RtlQueryRegistryValues(RTL_REGISTRY_HANDLE, (PWSTR)((PC_KEY *)iface)->Key, table, context, NULL);
}

static NTSTATUS wrapKey(PREGISTRYKEY *out, HANDLE key)
{
    PC_KEY *k = WhAlloc(NonPagedPool, sizeof(*k));
    if (!k) { ZwClose(key); return STATUS_INSUFFICIENT_RESOURCES; }
    k->Vtbl = &PcKeyVtbl;
    k->References = 1;
    k->Key = key;
    *out = (PREGISTRYKEY)k;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI keyNewSubKey(PREGISTRYKEY iface, PREGISTRYKEY *out, PUNKNOWN outer, ACCESS_MASK access,
                                   PUNICODE_STRING name, ULONG options, PULONG disposition)
{
    OBJECT_ATTRIBUTES a;
    HANDLE key;
    ULONG d;
    NTSTATUS status;
    (void)outer;
    *out = NULL;
    InitializeObjectAttributes(&a, name, OBJ_CASE_INSENSITIVE, ((PC_KEY *)iface)->Key, NULL);
    status = ZwCreateKey(&key, access ? access : KEY_ALL_ACCESS, &a, 0, NULL, options, &d);
    if (disposition) *disposition = d;
    return NT_SUCCESS(status) ? wrapKey(out, key) : status;
}

static NTSTATUS NTAPI keyDelete(PREGISTRYKEY iface)
{
    PC_KEY *k = (PC_KEY *)iface;
    NTSTATUS status = ZwDeleteKey(k->Key);
    if (NT_SUCCESS(status)) k->Deleted = TRUE;
    return status;
}

const IRegistryKeyVtbl PcKeyVtbl = {
    keyQuery, keyAddRef, keyRelease, keyQueryKey, keyEnumerateKey, keyQueryValue, keyEnumerateValue,
    keySetValue, keyQueryValues, keyNewSubKey, keyDelete
};

NTSTATUS NTAPI PcNewRegistryKey(PREGISTRYKEY *out, PUNKNOWN outer, ULONG type, ACCESS_MASK access,
    PVOID device, PVOID subdevice, POBJECT_ATTRIBUTES attributes, ULONG options, PULONG disposition)
{
    HANDLE key = NULL;
    NTSTATUS status;
    ULONG d = REG_OPENED_EXISTING_KEY;
    (void)outer; (void)subdevice;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    switch (type) {
    case GeneralRegistryKey:
        if (!attributes) return STATUS_INVALID_PARAMETER;
        status = ZwCreateKey(&key, access ? access : KEY_ALL_ACCESS, attributes, 0, NULL, options, &d);
        break;
    case DeviceRegistryKey:
        status = WhOpenDeviceKey(device, TRUE, access, &key);
        break;
    case DriverRegistryKey:
    case HwProfileRegistryKey:
    case DeviceInterfaceRegistryKey:
        status = WhOpenDeviceKey(device, FALSE, access, &key);
        break;
    default:
        return STATUS_INVALID_PARAMETER;
    }
    if (disposition) *disposition = d;
    if (!NT_SUCCESS(status)) return status;
    return wrapKey(out, key);
}

/* -------------------------------------------------------------- DMA channel */

NTKERNELAPI VOID NTAPI IoFreeMdl(PMDL mdl);

typedef struct {
    const IDmaChannelSlaveVtbl *Vtbl;
    LONG References;
    PDMA_ADAPTER Adapter;
    ULONG MapRegisters;
    PVOID Buffer;
    PHYSICAL_ADDRESS Physical;
    ULONG Allocated, Size, Maximum;
    BOOLEAN Slave, Started;
    PDEVICE_OBJECT Device;
    PMDL Mdl;
    PVOID MapBase;
    KEVENT Granted;
} PC_DMA;

static NTSTATUS NTAPI dmaQuery(PDMACHANNELSLAVE iface, REFIID id, PVOID *out)
{
    PC_DMA *d = (PC_DMA *)iface;
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IDmaChannel) ||
        (d->Slave && PcGuidEqual(id, &IID_IDmaChannelSlave))) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI dmaAddRef(PDMACHANNELSLAVE iface) { return (ULONG)WhInterlockedAdd(&((PC_DMA *)iface)->References, 1); }

static VOID NTAPI dmaFreeBuffer(PDMACHANNELSLAVE iface)
{
    PC_DMA *d = (PC_DMA *)iface;
    if (d->Mdl) { IoFreeMdl(d->Mdl); d->Mdl = NULL; }
    if (d->Buffer) d->Adapter->DmaOperations->FreeCommonBuffer(d->Adapter, d->Allocated, d->Physical, d->Buffer, FALSE);
    d->Buffer = NULL;
    d->Allocated = d->Size = 0;
}

static ULONG NTAPI dmaRelease(PDMACHANNELSLAVE iface)
{
    PC_DMA *d = (PC_DMA *)iface;
    LONG n = WhInterlockedAdd(&d->References, -1);
    if (!n) {
        dmaFreeBuffer(iface);
        d->Adapter->DmaOperations->PutDmaAdapter(d->Adapter);
        WhFree(d);
    }
    return (ULONG)n;
}

static NTSTATUS NTAPI dmaAllocateBuffer(PDMACHANNELSLAVE iface, ULONG size, PPHYSICAL_ADDRESS constraint)
{
    PC_DMA *d = (PC_DMA *)iface;
    (void)constraint;
    if (d->Buffer) return STATUS_UNSUCCESSFUL;
    if (!size) size = d->Maximum;
    while (size >= PAGE_SIZE / 4) {
        d->Buffer = d->Adapter->DmaOperations->AllocateCommonBuffer(d->Adapter, size, &d->Physical, FALSE);
        if (d->Buffer) break;
        size /= 2;
    }
    if (!d->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    d->Allocated = d->Size = size;
    d->Mdl = IoAllocateMdl(d->Buffer, size, FALSE, FALSE, NULL);
    if (d->Mdl) MmBuildMdlForNonPagedPool(d->Mdl);
    return STATUS_SUCCESS;
}

static ULONG NTAPI dmaTransferCount(PDMACHANNELSLAVE iface) { return ((PC_DMA *)iface)->Size; }
static ULONG NTAPI dmaMaximumBufferSize(PDMACHANNELSLAVE iface) { return ((PC_DMA *)iface)->Maximum; }
static ULONG NTAPI dmaAllocatedBufferSize(PDMACHANNELSLAVE iface) { return ((PC_DMA *)iface)->Allocated; }
static ULONG NTAPI dmaBufferSize(PDMACHANNELSLAVE iface) { return ((PC_DMA *)iface)->Size; }

static VOID NTAPI dmaSetBufferSize(PDMACHANNELSLAVE iface, ULONG size)
{
    PC_DMA *d = (PC_DMA *)iface;
    if (size <= d->Allocated) d->Size = size;
}

static PVOID NTAPI dmaSystemAddress(PDMACHANNELSLAVE iface) { return ((PC_DMA *)iface)->Buffer; }

/* MSVC returns PHYSICAL_ADDRESS from C++ methods through a hidden pointer
 * that follows "this". */
static PPHYSICAL_ADDRESS NTAPI dmaPhysicalAddress(PDMACHANNELSLAVE iface, PPHYSICAL_ADDRESS result)
{
    *result = ((PC_DMA *)iface)->Physical;
    return result;
}

static PADAPTER_OBJECT NTAPI dmaGetAdapterObject(PDMACHANNELSLAVE iface)
{
    return (PADAPTER_OBJECT)((PC_DMA *)iface)->Adapter;
}

static VOID NTAPI dmaCopyTo(PDMACHANNELSLAVE iface, PVOID to, PVOID from, ULONG bytes)
{
    (void)iface;
    WhCopy(to, from, bytes);
}

static VOID NTAPI dmaCopyFrom(PDMACHANNELSLAVE iface, PVOID to, PVOID from, ULONG bytes)
{
    (void)iface;
    WhCopy(to, from, bytes);
}

static IO_ALLOCATION_ACTION NTAPI dmaGranted(PDEVICE_OBJECT device, PIRP irp, PVOID base, PVOID context)
{
    PC_DMA *d = context;
    (void)device; (void)irp;
    d->MapBase = base;
    KeSetEvent(&d->Granted, 0, FALSE);
    return KeepObject;
}

static NTSTATUS NTAPI dmaStart(PDMACHANNELSLAVE iface, ULONG size, BOOLEAN write)
{
    PC_DMA *d = (PC_DMA *)iface;
    ULONG length = size;
    NTSTATUS status;
    KIRQL old;
    if (!d->Slave || !d->Buffer || !d->Mdl || d->Started) return STATUS_UNSUCCESSFUL;
    if (length > d->Size) length = d->Size;
    KeInitializeEvent(&d->Granted, NotificationEvent, FALSE);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = d->Adapter->DmaOperations->AllocateAdapterChannel(d->Adapter, d->Device, d->MapRegisters ? d->MapRegisters : 1, dmaGranted, d);
    KeLowerIrql(old);
    if (!NT_SUCCESS(status)) return status;
    KeWaitForSingleObject(&d->Granted, Executive, KernelMode, FALSE, NULL);
    d->Adapter->DmaOperations->MapTransfer(d->Adapter, d->Mdl, d->MapBase, MmGetMdlVirtualAddress(d->Mdl), &length, write);
    d->Started = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI dmaStop(PDMACHANNELSLAVE iface)
{
    PC_DMA *d = (PC_DMA *)iface;
    KIRQL old;
    if (!d->Started) return STATUS_SUCCESS;
    d->Adapter->DmaOperations->FlushAdapterBuffers(d->Adapter, d->Mdl, d->MapBase, MmGetMdlVirtualAddress(d->Mdl), d->Size, TRUE);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    d->Adapter->DmaOperations->FreeAdapterChannel(d->Adapter);
    KeLowerIrql(old);
    d->Started = FALSE;
    return STATUS_SUCCESS;
}

static ULONG NTAPI dmaReadCounter(PDMACHANNELSLAVE iface)
{
    PC_DMA *d = (PC_DMA *)iface;
    return d->Started ? d->Adapter->DmaOperations->ReadDmaCounter(d->Adapter) : 0;
}

static NTSTATUS NTAPI dmaWaitForTC(PDMACHANNELSLAVE iface, ULONG timeout)
{
    ULONG t;
    for (t = 0; t < timeout; t += 10) {
        if (!dmaReadCounter(iface)) return STATUS_SUCCESS;
        KeStallExecutionProcessor(10);
    }
    return STATUS_UNSUCCESSFUL;
}

static const IDmaChannelSlaveVtbl dmaVtbl = {
    dmaQuery, dmaAddRef, dmaRelease, dmaAllocateBuffer, dmaFreeBuffer, dmaTransferCount, dmaMaximumBufferSize,
    dmaAllocatedBufferSize, dmaBufferSize, dmaSetBufferSize, dmaSystemAddress,
    (PHYSICAL_ADDRESS (STDMETHODCALLTYPE *)(IDmaChannelSlave *))(PVOID)dmaPhysicalAddress,
    dmaGetAdapterObject, dmaCopyTo, dmaCopyFrom, dmaStart, dmaStop, dmaReadCounter, dmaWaitForTC
};

NTSTATUS PcNewMasterDma(PDMACHANNEL *out, PC_DEVICE *dev, PDEVICE_DESCRIPTION description, ULONG maximumLength, BOOLEAN slave)
{
    PC_DMA *d;
    *out = NULL;
    d = WhAlloc(NonPagedPool, sizeof(*d));
    if (!d) return STATUS_INSUFFICIENT_RESOURCES;
    d->Adapter = WhGetDmaAdapter(dev ? dev->Pdo : NULL, description, &d->MapRegisters);
    if (!d->Adapter) { WhFree(d); return STATUS_DEVICE_CONFIGURATION_ERROR; }
    d->Vtbl = &dmaVtbl;
    d->References = 1;
    d->Maximum = maximumLength ? maximumLength : 0x10000;
    d->Slave = slave;
    d->Device = dev ? dev->Fdo : NULL;
    *out = (PDMACHANNEL)d;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI PcNewDmaChannel(PDMACHANNEL *out, PUNKNOWN outer, POOL_TYPE pool, PDEVICE_DESCRIPTION description, PDEVICE_OBJECT device)
{
    (void)outer; (void)pool;
    if (!out || !description) return STATUS_INVALID_PARAMETER;
    return PcNewMasterDma(out, PcDeviceFromFdo(device), description, description->MaximumLength, (BOOLEAN)!description->Master);
}

/* --------------------------------------------------------------- port events */

static NTSTATUS NTAPI eventsQuery(PPORTEVENTS iface, REFIID id, PVOID *out)
{
    PC_PORT *p = PC_PORT_FROM_EVENTS(iface);
    return ((PUNKNOWN)p)->lpVtbl->QueryInterface((PUNKNOWN)p, id, out);
}

static ULONG NTAPI eventsAddRef(PPORTEVENTS iface)
{
    PC_PORT *p = PC_PORT_FROM_EVENTS(iface);
    return ((PUNKNOWN)p)->lpVtbl->AddRef((PUNKNOWN)p);
}

static ULONG NTAPI eventsRelease(PPORTEVENTS iface)
{
    PC_PORT *p = PC_PORT_FROM_EVENTS(iface);
    return ((PUNKNOWN)p)->lpVtbl->Release((PUNKNOWN)p);
}

static VOID NTAPI eventsAdd(PPORTEVENTS iface, PKSEVENT_ENTRY entry)
{
    PcPortAddEvent(PC_PORT_FROM_EVENTS(iface), entry);
}

static VOID NTAPI eventsGenerate(PPORTEVENTS iface, GUID *set, ULONG id, BOOL pinEvent, ULONG pin, BOOL nodeEvent, ULONG node)
{
    PcPortGenerateEvents(PC_PORT_FROM_EVENTS(iface), set, id, (BOOLEAN)(pinEvent != 0), pin, (BOOLEAN)(nodeEvent != 0), node);
}

const IPortEventsVtbl PcPortEventsVtbl = { eventsQuery, eventsAddRef, eventsRelease, eventsAdd, eventsGenerate };

/* ------------------------------------------------------------ version object */

static const GUID iidPortClsVersion = {0x7d89a7bb, 0x869b, 0x4567, {0x8d, 0xbe, 0x1e, 0x16, 0x8c, 0xc8, 0x53, 0xde}};
typedef struct { const IPortClsVersionVtbl *Vtbl; } PC_VERSION;
static NTSTATUS NTAPI versionQuery(IPortClsVersion *iface, REFIID id, PVOID *out)
{
    if (PcIsUnknown(id) || PcGuidEqual(id, &iidPortClsVersion)) { *out = iface; return STATUS_SUCCESS; }
    *out = NULL;
    return STATUS_NOINTERFACE;
}
static ULONG NTAPI versionAddRef(IPortClsVersion *iface) { (void)iface; return 2; }
static ULONG NTAPI versionRelease(IPortClsVersion *iface) { (void)iface; return 1; }
static DWORD NTAPI versionGet(IPortClsVersion *iface) { (void)iface; return kVersionWin2K; }
static const IPortClsVersionVtbl versionVtbl = { versionQuery, versionAddRef, versionRelease, versionGet };
static PC_VERSION versionObject = { &versionVtbl };

NTSTATUS PcVersionObject(PVOID *out)
{
    *out = &versionObject;
    return STATUS_SUCCESS;
}
