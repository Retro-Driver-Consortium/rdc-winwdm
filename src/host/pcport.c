/* PortCls port drivers (WavePci, WaveCyclic, Topology) with their Kernel
 * Streaming filters and pins: KS property dispatch, pin creation, state
 * transitions and the stream transport (packet queuing, WavePci mappings
 * and the WaveCyclic buffer copy). */
#include "pcint.h"

NTKERNELAPI PVOID NTAPI MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
NTKERNELAPI VOID NTAPI MmUnmapLockedPages(PVOID base, PMDL mdl);
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access,
                                                     POBJECT_TYPE type, KPROCESSOR_MODE mode);

#include "pcpacket.h"

extern const GUID KSPROPSETID_Pin, KSPROPSETID_Topology, KSPROPSETID_Connection, KSPROPSETID_Audio,
    KSDATAFORMAT_TYPE_AUDIO, KSDATAFORMAT_SUBTYPE_PCM, KSDATAFORMAT_SPECIFIER_WAVEFORMATEX, KSCATEGORY_AUDIO;
static const GUID eventConnection = {STATIC_KSEVENTSETID_Connection};
static const GUID propStream = {STATIC_KSPROPSETID_Stream};
static const GUID wildcard = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};
static const GUID iidPortClsVersion = {0x7d89a7bb, 0x869b, 0x4567, {0x8d, 0xbe, 0x1e, 0x16, 0x8c, 0xc8, 0x53, 0xde}};
static const GUID generalPropType = {0x97e99ba0, 0xbdea, 0x11cf, {0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00}};
static const GUID iidPortMidi = {0xb4c90a40, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID iidMiniportMidi = {0xb4c90a41, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID iidPortWaveRT = {0x339ff909, 0x68a9, 0x4310, {0xb0, 0x9b, 0x27, 0x4e, 0x96, 0xee, 0x4c, 0xbd}};
static const GUID iidMiniportWaveRT = {0x0f9fc4d6, 0x6061, 0x4f3c, {0xb1, 0xfc, 0x07, 0x5e, 0x35, 0xf7, 0x96, 0x0a}};
static const GUID typeMusic = {STATIC_KSDATAFORMAT_TYPE_MUSIC};
#ifndef WK_PCLIB
static const GUID mixClientSet = WK_MIX_CLIENT_SET;
#endif

static const IPortWavePciVtbl pciVtbl;
static const IPortWaveCyclicVtbl cyclicVtbl;
static const IPortTopologyVtbl topologyVtbl;
static const IPortMidiVtbl midiVtbl;
static const IPortWaveRTVtbl rtVtbl;
static const IServiceSinkVtbl portSinkVtbl;
static const IServiceSinkVtbl pinSinkVtbl;
static const IPortWavePciStreamVtbl pciStreamVtbl;

typedef struct PC_PORT_SINK {
    const IServiceSinkVtbl *Vtbl;
    LONG References;
    KSPIN_LOCK Lock;
    PC_PORT *Port;                     /* cleared before the port is destroyed */
} PC_PORT_SINK;

static BOOLEAN pinBeginCall(PC_PIN *pin);
static void pinEndCall(PC_PIN *pin);

static const char *stateName(KSSTATE s)
{
    return s == KSSTATE_STOP ? "STOP" : s == KSSTATE_ACQUIRE ? "ACQUIRE" : s == KSSTATE_PAUSE ? "PAUSE" : "RUN";
}

PC_PORT *PcPortFromUnknown(PUNKNOWN unknown)
{
    const void *v = unknown ? unknown->lpVtbl : NULL;
    if (v == &pciVtbl || v == &cyclicVtbl || v == &topologyVtbl || v == &midiVtbl || v == &rtVtbl) return (PC_PORT *)unknown;
    return NULL;
}

/* ----------------------------------------------------------------- port */

static NTSTATUS NTAPI portQuery(PPORT iface, REFIID id, PVOID *out)
{
    PC_PORT *p = (PC_PORT *)iface;
    const GUID *own = p->Kind == PC_PORT_WAVEPCI ? &IID_IPortWavePci :
                      p->Kind == PC_PORT_WAVECYCLIC ? &IID_IPortWaveCyclic :
                      p->Kind == PC_PORT_MIDI ? &iidPortMidi : p->Kind == PC_PORT_WAVERT ? &iidPortWaveRT : &IID_IPortTopology;
    *out = NULL;
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IPort) || PcGuidEqual(id, own)) *out = p;
    else if (PcGuidEqual(id, &IID_IPortEvents)) *out = (PVOID)&p->EventsVtbl;
    else if (PcGuidEqual(id, &iidPortClsVersion)) return PcVersionObject(out);
    if (!*out) { WhLog("portcls: port does not provide %G\n", id); return STATUS_NOINTERFACE; }
    WhInterlockedAdd(&p->References, 1);
    return STATUS_SUCCESS;
}

static ULONG NTAPI portAddRef(PPORT iface) { return (ULONG)WhInterlockedAdd(&((PC_PORT *)iface)->References, 1); }

static VOID NTAPI destroyPort(PVOID context)
{
    PC_PORT *p = context;
    PSERVICESINK sink = (PSERVICESINK)p->Sink;
    if (p->Group) {
        p->Group->lpVtbl->RemoveMember(p->Group, sink);
        p->Group->lpVtbl->Release(p->Group);
    }
    if (p->Miniport) ((PUNKNOWN)p->Miniport)->lpVtbl->Release(p->Miniport);
    sink->lpVtbl->Release(sink);
    WhFree(p->NodeTypes);
    WhFree(p);
}

static ULONG NTAPI portRelease(PPORT iface)
{
    PC_PORT *p = (PC_PORT *)iface;
    PC_PORT_SINK *sink = p->Sink;
    KIRQL old;
    LONG n;
    KeAcquireSpinLock(&sink->Lock, &old);
    n = WhInterlockedAdd(&p->References, -1);
    if (!n) sink->Port = NULL;
    KeReleaseSpinLock(&sink->Lock, old);
    if (!n) {
        if (old == PASSIVE_LEVEL) destroyPort(p);
        else ExQueueWorkItem(&p->ReleaseWork, DelayedWorkQueue);
    }
    return (ULONG)n;
}

static void describe(PC_PORT *p)
{
    PPCFILTER_DESCRIPTOR d = p->Description;
    ULONG i;
    for (i = 0; i < d->PinCount && i < PC_MAX_PINS; ++i) {
        const PCPIN_DESCRIPTOR *pin = (const PCPIN_DESCRIPTOR *)((const UCHAR *)d->Pins + i * d->PinSize);
        p->KsPins[i] = pin->KsPinDescriptor;
        WhLog("portcls:   pin %u flow %u communication %u ranges %u max %u\n", i, pin->KsPinDescriptor.DataFlow,
              pin->KsPinDescriptor.Communication, pin->KsPinDescriptor.DataRangesCount, pin->MaxFilterInstanceCount);
    }
    p->Topology.CategoriesCount = d->CategoryCount;
    p->Topology.Categories = d->Categories;
    p->Topology.TopologyNodesCount = d->NodeCount;
    if (d->NodeCount) {
        p->NodeTypes = WhAlloc(NonPagedPool, d->NodeCount * sizeof(GUID));
        if (p->NodeTypes)
            for (i = 0; i < d->NodeCount; ++i) {
                const PCNODE_DESCRIPTOR *n = (const PCNODE_DESCRIPTOR *)((const UCHAR *)d->Nodes + i * d->NodeSize);
                p->NodeTypes[i] = n->Type ? *n->Type : wildcard;
            }
    }
    p->Topology.TopologyNodes = p->NodeTypes;
    p->Topology.TopologyConnectionsCount = d->ConnectionCount;
    p->Topology.TopologyConnections = (const KSTOPOLOGY_CONNECTION *)d->Connections;
}

static NTSTATUS NTAPI portInit(PPORT iface, PDEVICE_OBJECT device, PIRP irp, PUNKNOWN miniport,
                               PUNKNOWN adapter, PRESOURCELIST resources)
{
    PC_PORT *p = (PC_PORT *)iface;
    NTSTATUS status;
    PSERVICEGROUP group = NULL;
    (void)irp;
    if (p->Initialized) return STATUS_INVALID_DEVICE_REQUEST;
    p->Fdo = device;
    p->Device = PcDeviceFromFdo(device);
    switch (p->Kind) {
    case PC_PORT_WAVEPCI: {
        PMINIPORTWAVEPCI m;
        status = miniport->lpVtbl->QueryInterface(miniport, &IID_IMiniportWavePci, (PVOID *)&m);
        if (!NT_SUCCESS(status)) break;
        p->Miniport = m;
        status = m->lpVtbl->Init(m, adapter, resources, (PPORTWAVEPCI)p, &group);
        /* XP passes a port-owned field as the output. Adopt any group
         * returned by Init, including one written before it fails. */
        p->Group = group;
        break;
    }
    case PC_PORT_WAVECYCLIC: {
        PMINIPORTWAVECYCLIC m;
        status = miniport->lpVtbl->QueryInterface(miniport, &IID_IMiniportWaveCyclic, (PVOID *)&m);
        if (!NT_SUCCESS(status)) break;
        p->Miniport = m;
        status = m->lpVtbl->Init(m, adapter, resources, (PPORTWAVECYCLIC)p);
        break;
    }
    case PC_PORT_MIDI: {
        PMINIPORTMIDI m;
        status = miniport->lpVtbl->QueryInterface(miniport, &iidMiniportMidi, (PVOID *)&m);
        if (!NT_SUCCESS(status)) break;
        p->Miniport = m;
        status = m->lpVtbl->Init(m, adapter, resources, (PPORTMIDI)p, &group);
        /* the group may also have come through RegisterServiceGroup */
        if (NT_SUCCESS(status) && group && group != p->Group) {
            if (p->Group) {
                p->Group->lpVtbl->RemoveMember(p->Group, (PSERVICESINK)p->Sink);
                p->Group->lpVtbl->Release(p->Group);
            }
            p->Group = group;
            group->lpVtbl->AddMember(group, (PSERVICESINK)p->Sink);
        } else if (group) group->lpVtbl->Release(group);
        break;
    }
    case PC_PORT_WAVERT: {
        PMINIPORTWAVERT m;
        status = miniport->lpVtbl->QueryInterface(miniport, &iidMiniportWaveRT, (PVOID *)&m);
        if (!NT_SUCCESS(status)) break;
        p->Miniport = m;
        status = m->lpVtbl->Init(m, adapter, resources, (PPORTWAVERT)p);
        break;
    }
    default: {
        PMINIPORTTOPOLOGY m;
        status = miniport->lpVtbl->QueryInterface(miniport, &IID_IMiniportTopology, (PVOID *)&m);
        if (!NT_SUCCESS(status)) break;
        p->Miniport = m;
        status = m->lpVtbl->Init(m, adapter, resources, (PPORTTOPOLOGY)p);
        break;
    }
    }
    WhLog("portcls: port kind %u miniport Init -> %x\n", p->Kind, status);
    if (!NT_SUCCESS(status)) goto failed;
    status = ((PMINIPORT)p->Miniport)->lpVtbl->GetDescription(p->Miniport, &p->Description);
    if (!NT_SUCCESS(status)) goto failed;
    if (!p->Description) { status = STATUS_UNSUCCESSFUL; goto failed; }
    if (p->Description->PinCount > PC_MAX_PINS) { status = STATUS_NOT_SUPPORTED; goto failed; }
    describe(p);
    if (p->Kind == PC_PORT_WAVEPCI && p->Group) {
        status = p->Group->lpVtbl->AddMember(p->Group, (PSERVICESINK)p->Sink);
        if (!NT_SUCCESS(status)) goto failed;
    }
    p->Initialized = TRUE;
    return STATUS_SUCCESS;

failed:
    if (p->Group) {
        if (p->Kind != PC_PORT_WAVEPCI)
            p->Group->lpVtbl->RemoveMember(p->Group, (PSERVICESINK)p->Sink);
        p->Group->lpVtbl->Release(p->Group);
        p->Group = NULL;
    }
    if (p->Miniport) {
        ((PUNKNOWN)p->Miniport)->lpVtbl->Release(p->Miniport);
        p->Miniport = NULL;
    }
    WhFree(p->NodeTypes);
    p->NodeTypes = NULL;
    p->Description = NULL;
    return status;
}

static NTSTATUS NTAPI portGetDeviceProperty(PPORT iface, DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID buffer, PULONG result)
{
    PC_PORT *p = (PC_PORT *)iface;
    return WhIoGetDeviceProperty(p->Device ? p->Device->Pdo : p->Fdo, property, length, buffer, result);
}

static NTSTATUS NTAPI portNewRegistryKey(PPORT iface, PREGISTRYKEY *out, PUNKNOWN outer, ULONG type, ACCESS_MASK access,
                                         POBJECT_ATTRIBUTES attributes, ULONG options, PULONG disposition)
{
    PC_PORT *p = (PC_PORT *)iface;
    return PcNewRegistryKey(out, outer, type, access, p->Device ? (PVOID)p->Device->Pdo : (PVOID)p->Fdo, NULL,
                            attributes, options, disposition);
}

static VOID NTAPI portNotify(PPORT iface, PSERVICEGROUP group)
{
    (void)iface;
    if (group) group->lpVtbl->RequestService(group);
}

static NTSTATUS masterDma(PC_PORT *p, PDMACHANNEL *out, BOOLEAN sg, BOOLEAN dma32, BOOLEAN dma64, BOOLEAN ignore,
                          DMA_WIDTH width, DMA_SPEED speed, ULONG maximum, ULONG port)
{
    DEVICE_DESCRIPTION d;
    WhZero(&d, sizeof(d));
    d.Version = DEVICE_DESCRIPTION_VERSION1;
    d.Master = TRUE;
    d.ScatterGather = sg;
    d.Dma32BitAddresses = dma32 || !dma64;
    d.IgnoreCount = ignore;
    d.InterfaceType = PCIBus;
    d.DmaWidth = width;
    d.DmaSpeed = speed;
    d.MaximumLength = maximum ? maximum : 0x10000;
    d.DmaPort = port;
    return PcNewMasterDma(out, p->Device, &d, d.MaximumLength, FALSE);
}

static NTSTATUS NTAPI pciNewMasterDma(PPORTWAVEPCI iface, PDMACHANNEL *out, PUNKNOWN outer, POOL_TYPE pool,
    PRESOURCELIST resources, BOOLEAN sg, BOOLEAN dma32, BOOLEAN dma64, BOOLEAN ignore, DMA_WIDTH width,
    DMA_SPEED speed, ULONG maximum, ULONG port)
{
    (void)outer; (void)pool; (void)resources;
    return masterDma((PC_PORT *)iface, out, sg, dma32, dma64, ignore, width, speed, maximum, port);
}

static NTSTATUS NTAPI cyclicNewMasterDma(PPORTWAVECYCLIC iface, PDMACHANNEL *out, PUNKNOWN outer, PRESOURCELIST resources,
    ULONG maximum, BOOLEAN dma32, BOOLEAN dma64, DMA_WIDTH width, DMA_SPEED speed)
{
    (void)outer; (void)resources;
    return masterDma((PC_PORT *)iface, out, FALSE, dma32, dma64, FALSE, width, speed, maximum, 0);
}

static NTSTATUS NTAPI cyclicNewSlaveDma(PPORTWAVECYCLIC iface, PDMACHANNELSLAVE *out, PUNKNOWN outer,
    PRESOURCELIST resources, ULONG index, ULONG maximum, BOOLEAN demand, DMA_SPEED speed)
{
    PC_PORT *p = (PC_PORT *)iface;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR dma = resources ? resources->lpVtbl->FindTranslatedEntry(resources, CmResourceTypeDma, index) : NULL;
    DEVICE_DESCRIPTION d;
    (void)outer;
    if (!dma) return STATUS_INVALID_PARAMETER;
    WhZero(&d, sizeof(d));
    d.Version = DEVICE_DESCRIPTION_VERSION1;
    d.AutoInitialize = TRUE;
    d.DemandMode = demand;
    d.DmaChannel = dma->u.Dma.Channel;
    d.InterfaceType = Isa;
    d.DmaWidth = d.DmaChannel >= 4 ? Width16Bits : Width8Bits;
    d.DmaSpeed = speed;
    d.MaximumLength = maximum;
    return PcNewMasterDma((PDMACHANNEL *)out, p->Device, &d, maximum, TRUE);
}

static const IPortWavePciVtbl pciVtbl = {
    (PVOID)portQuery, (PVOID)portAddRef, (PVOID)portRelease, (PVOID)portInit, (PVOID)portGetDeviceProperty,
    (PVOID)portNewRegistryKey, (PVOID)portNotify, pciNewMasterDma
};
static const IPortWaveCyclicVtbl cyclicVtbl = {
    (PVOID)portQuery, (PVOID)portAddRef, (PVOID)portRelease, (PVOID)portInit, (PVOID)portGetDeviceProperty,
    (PVOID)portNewRegistryKey, (PVOID)portNotify, cyclicNewSlaveDma, cyclicNewMasterDma
};
static const IPortTopologyVtbl topologyVtbl = {
    (PVOID)portQuery, (PVOID)portAddRef, (PVOID)portRelease, (PVOID)portInit, (PVOID)portGetDeviceProperty,
    (PVOID)portNewRegistryKey
};

/* IPortMidi::RegisterServiceGroup: a miniport hands its group over before Init returns */
static NTSTATUS NTAPI midiRegisterServiceGroup(PPORTMIDI iface, PSERVICEGROUP group)
{
    PC_PORT *p = (PC_PORT *)iface;
    if (!group) return STATUS_INVALID_PARAMETER;
    if (p->Group == group) return STATUS_SUCCESS;
    if (p->Group) {
        p->Group->lpVtbl->RemoveMember(p->Group, (PSERVICESINK)p->Sink);
        p->Group->lpVtbl->Release(p->Group);
    }
    group->lpVtbl->AddRef(group);
    p->Group = group;
    return group->lpVtbl->AddMember(group, (PSERVICESINK)p->Sink);
}

static const IPortMidiVtbl midiVtbl = {
    (PVOID)portQuery, (PVOID)portAddRef, (PVOID)portRelease, (PVOID)portInit, (PVOID)portGetDeviceProperty,
    (PVOID)portNewRegistryKey, (PVOID)portNotify, midiRegisterServiceGroup
};
static const IPortWaveRTVtbl rtVtbl = {
    (PVOID)portQuery, (PVOID)portAddRef, (PVOID)portRelease, (PVOID)portInit, (PVOID)portGetDeviceProperty,
    (PVOID)portNewRegistryKey
};

/* The port's sink in the miniport's own service group (WavePci). */
static NTSTATUS NTAPI portSinkQuery(PSERVICESINK iface, REFIID id, PVOID *out)
{
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IServiceSink)) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}
static ULONG NTAPI portSinkAddRef(PSERVICESINK iface)
{
    return (ULONG)WhInterlockedAdd(&((PC_PORT_SINK *)iface)->References, 1);
}

static ULONG NTAPI portSinkRelease(PSERVICESINK iface)
{
    LONG n = WhInterlockedAdd(&((PC_PORT_SINK *)iface)->References, -1);
    if (!n) WhFree(iface);
    return (ULONG)n;
}

static void midiUpdate(PC_PIN *pin);

/* MIDI: the miniport's group (its interrupt) runs the miniport's Service, then every
 * open pin: capture pins read what arrived, render pins write what is due. */
static void midiServicePins(PC_PORT *p)
{
    PC_PIN *pins[PC_MAX_PINS * 4];
    ULONG n = 0, i;
    LIST_ENTRY *e;
    KIRQL old;
    KeAcquireSpinLock(&p->Lock, &old);
    for (e = p->PinList.Flink; e && e != &p->PinList && n < sizeof(pins) / sizeof(pins[0]); e = e->Flink) {
        pins[n] = CONTAINING_RECORD(e, PC_PIN, PortLink);
        PcPinAddRef(pins[n]);
        n++;
    }
    KeReleaseSpinLock(&p->Lock, old);
    for (i = 0; i < n; ++i) {
        if (pinBeginCall(pins[i])) {
            midiUpdate(pins[i]);
            pinEndCall(pins[i]);
        }
        PcPinRelease(pins[i]);
    }
}

static VOID NTAPI portSinkService(PSERVICESINK iface)
{
    PC_PORT_SINK *sink = (PC_PORT_SINK *)iface;
    PC_PORT *p;
    KIRQL old;
    KeAcquireSpinLock(&sink->Lock, &old);
    p = sink->Port;
    if (p) portAddRef((PPORT)p);
    KeReleaseSpinLock(&sink->Lock, old);
    if (!p) return;
    if ((!p->Device || !p->Device->Removed) && p->Miniport) {
        if (p->Kind == PC_PORT_WAVEPCI) ((PMINIPORTWAVEPCI)p->Miniport)->lpVtbl->Service(p->Miniport);
        if (p->Kind == PC_PORT_MIDI) {
            ((PMINIPORTMIDI)p->Miniport)->lpVtbl->Service(p->Miniport);
            midiServicePins(p);
        }
    }
    portRelease((PPORT)p);
}
static const IServiceSinkVtbl portSinkVtbl = { portSinkQuery, portSinkAddRef, portSinkRelease, portSinkService };

static const GUID clsidPortWavePci = {0xb4c90a54, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID clsidPortWaveCyclic = {0xb4c90a2a, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID clsidPortTopology = {0xb4c90a32, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID clsidPortMidi = {0xb4c90a43, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID clsidPortWaveRT = {0xcc9be57a, 0xeb9e, 0x42b4, {0x94, 0xfc, 0x0c, 0xad, 0x3d, 0xbc, 0xe7, 0xfa}};

NTSTATUS PcCreatePort(PPORT *out, REFCLSID id)
{
    PC_PORT *p;
    ULONG kind;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (PcGuidEqual(id, &clsidPortWavePci)) kind = PC_PORT_WAVEPCI;
    else if (PcGuidEqual(id, &clsidPortWaveCyclic)) kind = PC_PORT_WAVECYCLIC;
    else if (PcGuidEqual(id, &clsidPortTopology)) kind = PC_PORT_TOPOLOGY;
    else if (PcGuidEqual(id, &clsidPortMidi)) kind = PC_PORT_MIDI;
    else if (PcGuidEqual(id, &clsidPortWaveRT)) kind = PC_PORT_WAVERT;
    else return STATUS_NOT_SUPPORTED;
    p = WhAlloc(NonPagedPool, sizeof(*p));
    if (!p) return STATUS_INSUFFICIENT_RESOURCES;
    p->Vtbl = kind == PC_PORT_WAVEPCI ? (const void *)&pciVtbl : kind == PC_PORT_WAVECYCLIC ? (const void *)&cyclicVtbl :
              kind == PC_PORT_MIDI ? (const void *)&midiVtbl : kind == PC_PORT_WAVERT ? (const void *)&rtVtbl :
              (const void *)&topologyVtbl;
    p->EventsVtbl = &PcPortEventsVtbl;
    /* The group owns a sink reference. Its backlink must not keep the
     * port and its group alive in a cycle. */
    p->Sink = WhAlloc(NonPagedPool, sizeof(*p->Sink));
    if (!p->Sink) { WhFree(p); return STATUS_INSUFFICIENT_RESOURCES; }
    p->Sink->Vtbl = &portSinkVtbl;
    p->Sink->References = 1;
    p->Sink->Port = p;
    KeInitializeSpinLock(&p->Sink->Lock);
    ExInitializeWorkItem(&p->ReleaseWork, destroyPort, p);
    p->References = 1;
    p->Kind = kind;
    KeInitializeSpinLock(&p->Lock);
    KeInitializeDpc(&p->EventDpc, PcPortEventDpc, p);
    InitializeListHead(&p->PinList);
    *out = (PPORT)p;
    return STATUS_SUCCESS;
}

NTSTATUS PcRegisterPortInterfaces(PC_DEVICE *dev, PC_PORT *port, PCWSTR name)
{
    UNICODE_STRING reference, link;
    const GUID *categories = port->Description ? port->Description->Categories : NULL;
    ULONG count = port->Description ? port->Description->CategoryCount : 0, i;
    RtlInitUnicodeString(&reference, name);
    if (!count) { categories = &KSCATEGORY_AUDIO; count = 1; }
    for (i = 0; i < count; ++i)
        if (NT_SUCCESS(WhIoRegisterDeviceInterface(dev->Pdo, &categories[i], &reference, &link))) {
            WhIoSetDeviceInterfaceState(&link, TRUE);
            ExFreePool(link.Buffer);
            break;                                   /* one link per subdevice is enough */
        }
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------- objects */

NTSTATUS PcFilterCreate(PC_PORT *port, PIRP irp, PFILE_OBJECT file)
{
    PC_FILTER *f;
    (void)irp;
    if (!port->Initialized) return STATUS_DEVICE_NOT_READY;
    f = WhAlloc(NonPagedPool, sizeof(*f));
    if (!f) return STATUS_INSUFFICIENT_RESOURCES;
    f->Type = PC_OBJ_FILTER;
    f->Port = port;
    portAddRef((PPORT)port);
    file->FsContext = f;
    file->FsContext2 = NULL;
    WhLog("portcls: filter %S opened\n", port->Name);
    return STATUS_SUCCESS;
}

static NTSTATUS setState(PC_PIN *pin, KSSTATE target);
static void cancelPackets(PC_PIN *pin, NTSTATUS status);

static VOID NTAPI pinTimer(PKDPC dpc, PVOID context, PVOID a, PVOID b);
static VOID NTAPI finishPinClose(PVOID context);

ULONG PcPinAddRef(PC_PIN *pin)
{
    return (ULONG)WhInterlockedAdd(&pin->References, 1);
}

ULONG PcPinRelease(PC_PIN *pin)
{
    LONG n = WhInterlockedAdd(&pin->References, -1);
    if (!n) {
        WhFree(pin->Format);
        portRelease((PPORT)pin->Port);
        WhFree(pin);
    }
    return (ULONG)n;
}

/* A call admitted before close holds the stream independently of COM
 * references. The miniport may itself hold a port stream reference. */
static BOOLEAN pinBeginCall(PC_PIN *pin)
{
    BOOLEAN active;
    KIRQL old;
    KeAcquireSpinLock(&pin->Lock, &old);
    active = !pin->Closed && !pin->Removed;
    if (active) WhInterlockedAdd(&pin->StreamCalls, 1);
    KeReleaseSpinLock(&pin->Lock, old);
    return active;
}

static void pinEndCall(PC_PIN *pin)
{
    if (!WhInterlockedAdd(&pin->StreamCalls, -1)) {
        /* Miniport buffer and stream destruction can require PASSIVE_LEVEL.
         * The close reference stays with the work item until teardown. */
        if (KeGetCurrentIrql() == PASSIVE_LEVEL) finishPinClose(pin);
        else ExQueueWorkItem(&pin->CloseWork, DelayedWorkQueue);
    }
}

static void armPinTimer(PC_PIN *pin)
{
    LARGE_INTEGER due;
    due.QuadPart = -100000;
    KeSetTimer(&pin->Timer, due, &pin->TimerDpc);
}

static void pinStartTimer(PC_PIN *pin)
{
    KIRQL old;
    KeAcquireSpinLock(&pin->Lock, &old);
    if (!pin->Closed && !pin->Removed) {
        pin->TimerArmed = TRUE;
        if (!pin->TimerPending) {
            PcPinAddRef(pin);
            pin->TimerPending = TRUE;
            armPinTimer(pin);
        }
    }
    KeReleaseSpinLock(&pin->Lock, old);
}

static void pinStopTimer(PC_PIN *pin)
{
    BOOLEAN cancelled;
    KIRQL old;
    KeAcquireSpinLock(&pin->Lock, &old);
    pin->TimerArmed = FALSE;
    /* If the timer expired, its DPC still owns the reference, even if
     * it is between expiry and entry into pinTimer. */
    cancelled = pin->TimerPending && KeCancelTimer(&pin->Timer);
    if (cancelled) pin->TimerPending = FALSE;
    KeReleaseSpinLock(&pin->Lock, old);
    if (cancelled) PcPinRelease(pin);
}

/* WaveRT: the miniport's stream and its cyclic buffer, which the port fills from the
 * stream requests as it does the WaveCyclic buffer (no client maps the buffer here). */
static NTSTATUS rtPinCreate(PC_PIN *pin)
{
    PMINIPORTWAVERT m = pin->Port->Miniport;
    PMINIPORTWAVERTSTREAM s = NULL;
    MEMORY_CACHING_TYPE cache = MmNonCached;
    ULONG rate = PcPinByteRate(pin), want, actual = 0, offset = 0;
    PMDL mdl = NULL;
    NTSTATUS status;
    pin->RtStreamVtbl = &PcRtStreamVtbl;
    status = m->lpVtbl->NewStream(m, &s, (PPORTWAVERTSTREAM)&pin->RtStreamVtbl, pin->PinId, pin->Capture, pin->Format);
    pin->Stream = s;
    if (!NT_SUCCESS(status)) return status;
    want = rate ? rate / 5 : 0x8000;            /* 200 ms */
    want = (want + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    status = s->lpVtbl->AllocateAudioBuffer(s, want, &mdl, &actual, &offset, &cache);
    WhLog("portcls: WaveRT buffer %u bytes asked, %u given at +%u (%x)\n", want, actual, offset, status);
    /* A failed allocation hands back nothing to free (ReactOS
     * pin_wavert.cpp: no FreeAudioBuffer after a failed AllocateAudioBuffer). */
    if (!NT_SUCCESS(status)) return status;
    pin->RtMdl = mdl;
    pin->RtSize = actual;
    if (!mdl || !actual || !(pin->Buffer = PcRtBufferAddress(mdl)))
        return STATUS_INSUFFICIENT_RESOURCES;
    pin->Buffer += offset;
    pin->RtOffset = offset;
    pin->BufferSize = actual;
    pin->FrameSize = actual / 4;
    return STATUS_SUCCESS;
}

/* A pin of the driver's for a connect request already validated, which
 * stays the caller's. */
static NTSTATUS pinCreate(PC_PORT *port, const KSPIN_CONNECT *connect, PC_PIN **out)
{
    const KSDATAFORMAT *format = (const KSDATAFORMAT *)(connect + 1);
    const PCPIN_DESCRIPTOR *descriptor;
    PC_PIN *pin;
    NTSTATUS status;
    LONG *instances;
    descriptor = (const PCPIN_DESCRIPTOR *)((const UCHAR *)port->Description->Pins + connect->PinId * port->Description->PinSize);
    instances = &port->Instances[connect->PinId];
    if ((ULONG)WhInterlockedAdd(instances, 1) > descriptor->MaxFilterInstanceCount) {
        status = pinLimitStatus(port->Kind);
        goto releaseInstance;
    }
    status = STATUS_INSUFFICIENT_RESOURCES;
    pin = WhAlloc(NonPagedPool, sizeof(*pin));
    if (!pin) goto releaseInstance;
    pin->Format = WhAlloc(NonPagedPool, format->FormatSize);
    if (!pin->Format) { WhFree(pin); goto releaseInstance; }
    WhCopy(pin->Format, format, format->FormatSize);
    pin->Type = PC_OBJ_PIN;
    pin->PciStreamVtbl = &pciStreamVtbl;
    pin->SinkVtbl = &pinSinkVtbl;
    pin->References = 1;
    pin->Port = port;
    portAddRef((PPORT)port);
    pin->StreamCalls = 1;
    ExInitializeWorkItem(&pin->CloseWork, finishPinClose, pin);
    pin->PinId = connect->PinId;
    pin->Capture = port->KsPins[pin->PinId].DataFlow == KSPIN_DATAFLOW_OUT;
    pin->State = KSSTATE_STOP;
    KeInitializeSpinLock(&pin->Lock);
    KeInitializeEvent(&pin->FormatGate, SynchronizationEvent, TRUE);
    InitializeListHead(&pin->Packets);
    KeInitializeTimer(&pin->Timer);
    KeInitializeDpc(&pin->TimerDpc, pinTimer, pin);
    if (pin->Format->FormatSize >= sizeof(KSDATAFORMAT_WAVEFORMATEX)) {
        PWAVEFORMATEX w = &((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx;
        WhLog("portcls: pin %u create %u Hz, %u channel(s), %u bit\n", pin->PinId, w->nSamplesPerSec, w->nChannels, w->wBitsPerSample);
    }
    if (port->Kind == PC_PORT_WAVEPCI) {
        PMINIPORTWAVEPCI m = port->Miniport;
        PMINIPORTWAVEPCISTREAM s = NULL;
        status = m->lpVtbl->NewStream(m, &s, NULL, NonPagedPool, (PPORTWAVEPCISTREAM)&pin->PciStreamVtbl, pin->PinId,
                                      pin->Capture, pin->Format, &pin->Dma, &pin->Group);
        pin->Stream = s;
    } else if (port->Kind == PC_PORT_MIDI) {
        PMINIPORTMIDI m = port->Miniport;
        PMINIPORTMIDISTREAM s = NULL;
        status = m->lpVtbl->NewStream(m, &s, NULL, NonPagedPool, pin->PinId, pin->Capture, pin->Format, &pin->Group);
        pin->Stream = s;
    } else if (port->Kind == PC_PORT_WAVERT) {
        status = rtPinCreate(pin);
    } else {
        PMINIPORTWAVECYCLIC m = port->Miniport;
        PMINIPORTWAVECYCLICSTREAM s = NULL;
        status = m->lpVtbl->NewStream(m, &s, NULL, NonPagedPool, pin->PinId, pin->Capture, pin->Format, &pin->Dma, &pin->Group);
        pin->Stream = s;
        if (NT_SUCCESS(status)) {
            ULONG frame = 0;
            if (!pin->Dma) status = STATUS_UNSUCCESSFUL;
            else {
                pin->Buffer = pin->Dma->lpVtbl->SystemAddress(pin->Dma);
                pin->BufferSize = pin->Dma->lpVtbl->BufferSize(pin->Dma);
                s->lpVtbl->SetNotificationFreq(s, 10, &frame);
                pin->FrameSize = frame && frame < pin->BufferSize ? frame : pin->BufferSize / 4;
                WhLog("portcls: cyclic buffer %p, %u bytes, frame %u\n", pin->Buffer, pin->BufferSize, pin->FrameSize);
                if (!pin->Buffer || !pin->BufferSize) status = STATUS_UNSUCCESSFUL;
            }
        }
    }
    WhLog("portcls: NewStream -> %x (dma %p, group %p)\n", status, pin->Dma, pin->Group);
    /* WaveCyclic NewStream transfers the channel's reference. WavePci
     * miniports such as ICHAUD return a channel owned by the miniport. */
    if (port->Kind == PC_PORT_WAVEPCI && NT_SUCCESS(status) && pin->Dma)
        pin->Dma->lpVtbl->AddRef(pin->Dma);
    if (!NT_SUCCESS(status)) {
        KIRQL old;
        KeAcquireSpinLock(&pin->Lock, &old);
        pin->Closed = TRUE;
        KeReleaseSpinLock(&pin->Lock, old);
        if (pin->RtMdl)
            ((PMINIPORTWAVERTSTREAM)pin->Stream)->lpVtbl->FreeAudioBuffer(pin->Stream, pin->RtMdl, pin->RtSize);
        if (pin->Stream) ((PUNKNOWN)pin->Stream)->lpVtbl->Release(pin->Stream);
        /* No WavePci reference is taken unless the create succeeds. */
        if (pin->Dma && port->Kind != PC_PORT_WAVEPCI) pin->Dma->lpVtbl->Release(pin->Dma);
        if (pin->Group) pin->Group->lpVtbl->Release(pin->Group);
        WhInterlockedAdd(instances, -1);
        PcPinRelease(pin);
        return status;
    }
    if (pin->Group) pin->Group->lpVtbl->AddMember(pin->Group, (PSERVICESINK)&pin->SinkVtbl);
    if (port->Kind == PC_PORT_MIDI) {
        KIRQL old;
        KeAcquireSpinLock(&port->Lock, &old);
        InsertTailList(&port->PinList, &pin->PortLink);
        KeReleaseSpinLock(&port->Lock, old);
    }
#ifndef WK_PCLIB
    InsertTailList(&port->Device->Pins, &pin->DeviceLink);
#endif
    *out = pin;
    return STATUS_SUCCESS;

releaseInstance:
    WhInterlockedAdd(instances, -1);
    return status;
}

NTSTATUS PcPinCreate(PC_FILTER *filter, PIRP irp, PFILE_OBJECT file)
{
    PC_PORT *port = filter->Port;
    PKSPIN_CONNECT connect;
    PC_PIN *pin;
    NTSTATUS status;
    if (port->Kind == PC_PORT_TOPOLOGY) return STATUS_NOT_SUPPORTED;
    status = KsValidateConnectRequest(irp, port->Description->PinCount, port->KsPins, &connect);
    if (!NT_SUCCESS(status)) { WhLog("portcls: connect request rejected %x\n", status); return status; }
#ifndef WK_PCLIB
    if (PcMixCreate(port, irp->RequestorMode, connect, file, &status)) {
        ExFreePool(connect);
        return status;
    }
#endif
    status = pinCreate(port, connect, &pin);
    ExFreePool(connect);
    if (!NT_SUCCESS(status)) return status;
    file->FsContext = pin;
    file->FsContext2 = NULL;
    return STATUS_SUCCESS;
}

static VOID NTAPI finishPinClose(PVOID context)
{
    PC_PIN *pin = context;
    PDEVICE_OBJECT device = pin->CloseDevice;
    setState(pin, KSSTATE_STOP);
    cancelPackets(pin, STATUS_CANCELLED);
    if (pin->RtMdl)
        ((PMINIPORTWAVERTSTREAM)pin->Stream)->lpVtbl->FreeAudioBuffer(pin->Stream, pin->RtMdl, pin->RtSize);
    ((PUNKNOWN)pin->Stream)->lpVtbl->Release(pin->Stream);
    if (pin->Dma) pin->Dma->lpVtbl->Release(pin->Dma);
    if (pin->Group) pin->Group->lpVtbl->Release(pin->Group);
    WhInterlockedAdd(&pin->Port->Instances[pin->PinId], -1);
    WhLog("portcls: pin %u closed, %u bytes queued, %u silence fill(s), %u overrun(s)\n", pin->PinId,
          (ULONG)pin->Queued, pin->Underruns, pin->Overruns);
    if (device) ObDereferenceObject(device);
    PcPinRelease(pin);
}

/* The pin's last use by its file or by the mixer; the stream's teardown
 * follows when the calls in it end. */
static void closePin(PC_PIN *pin)
{
    KIRQL old;
    KeAcquireSpinLock(&pin->Lock, &old);
    pin->Closed = TRUE;
    KeReleaseSpinLock(&pin->Lock, old);
#ifndef WK_PCLIB
    RemoveEntryList(&pin->DeviceLink);
#endif
    pinStopTimer(pin);
    /* The close worker may outlive the file's device reference. */
    if (pin->Port->Fdo && NT_SUCCESS(ObReferenceObjectByPointer(pin->Port->Fdo, 0, NULL, KernelMode)))
        pin->CloseDevice = pin->Port->Fdo;
    if (pin->Group) pin->Group->lpVtbl->RemoveMember(pin->Group, (PSERVICESINK)&pin->SinkVtbl);
    if (pin->Port->Kind == PC_PORT_MIDI) {
        KeAcquireSpinLock(&pin->Port->Lock, &old);
        RemoveEntryList(&pin->PortLink);
        KeReleaseSpinLock(&pin->Port->Lock, old);
    }
    pinEndCall(pin);
}

NTSTATUS PcObjectClose(PIRP irp, PFILE_OBJECT file)
{
    ULONG type = file && file->FsContext ? *(PULONG)file->FsContext : 0;
    (void)irp;
    if (file && type) PcDisableFileEvents(file);
    if (type == PC_OBJ_FILTER) {
        PC_FILTER *f = file->FsContext;
        portRelease((PPORT)f->Port);
        WhFree(f);
    } else if (type == PC_OBJ_CLOCK) {
        PcClockClose(file->FsContext);
    } else if (type == PC_OBJ_ALLOCATOR) {
        PcAllocatorClose(file->FsContext);
    } else if (type == PC_OBJ_PIN) {
        PC_PIN *pin = file->FsContext;
        file->FsContext = NULL;
        closePin(pin);
    }
#ifndef WK_PCLIB
    else if (type == PC_OBJ_MIXCLIENT) PcMixClose(file->FsContext);
#endif
    if (file) file->FsContext = NULL;
    return STATUS_SUCCESS;
}

/* IRP_MJ_CLEANUP: the last handle of a pin went away; stop it and return
 * its queued stream requests so that IRP_MJ_CLOSE can follow. */
void PcObjectCleanup(PFILE_OBJECT file)
{
    if (!file || !file->FsContext) return;
    PcDisableFileEvents(file);
    if (*(PULONG)file->FsContext == PC_OBJ_PIN) {
        PC_PIN *pin = file->FsContext;
        KIRQL old;
        KeAcquireSpinLock(&pin->Lock, &old);
        pin->Cleaned = TRUE;
        KeReleaseSpinLock(&pin->Lock, old);
        if (pinBeginCall(pin)) {
            setState(pin, KSSTATE_STOP);
            cancelPackets(pin, STATUS_CANCELLED);
            pinEndCall(pin);
        } else cancelPackets(pin, STATUS_CANCELLED);
    }
#ifndef WK_PCLIB
    else if (*(PULONG)file->FsContext == PC_OBJ_MIXCLIENT) PcMixCleanup(file->FsContext);
#endif
}

/* ------------------------------------------------------------- packets */

static void finishStreamIrp(PIRP irp, PC_IRP *info)
{
    PC_PIN *pin = info->Pin;
    BOOLEAN eos = info->EndOfStream && NT_SUCCESS(info->Status);
    if (info->Capture && info->MappedHeaders) WhCopy(info->MappedHeaders, info->Headers, info->HeaderBytes);
    if (info->HeaderMdl) {
        MmUnmapLockedPages(info->HeaderMapping, info->HeaderMdl);
        MmUnlockPages(info->HeaderMdl);
        IoFreeMdl(info->HeaderMdl);
    }
    irp->IoStatus.Status = info->Status;
    irp->IoStatus.Information = info->HeaderBytes;
    if (!info->Kept) {
        WhFree(info->Headers);
        WhFree(info);
    }
    IoCompleteRequest(irp, IO_SOUND_INCREMENT);
    if (eos) PcSignalEvents(pin, &eventConnection, KSEVENT_CONNECTION_ENDOFSTREAM);
    PcPinRelease(pin);
}

/* Completes stream IRPs whose packets have all been retired: the headers
 * (with DataUsed for capture) go back to the caller's buffer. */
#ifdef WK_PCLIB
static
#endif
void PcFinishStreamIrps(LIST_ENTRY *done)
{
    while (!IsListEmpty(done)) {
        LIST_ENTRY *e;
        PIRP irp;
        PC_IRP *info;
        PC_PIN *pin;
        BOOLEAN deferred;
        KIRQL old, cancelIrql;
        /* Before the other statements: the 2000 DDK's RemoveHeadList is a
         * macro of more than one statement. */
        e = RemoveHeadList(done);
        irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry);
        info = irp->Tail.Overlay.DriverContext[0];
        pin = info->Pin;
        KeAcquireSpinLock(&pin->Lock, &old);
        /* If IoCancelIrp took the routine, the cancel callback must finish
         * using this request before it can be completed. */
        IoAcquireCancelSpinLock(&cancelIrql);
        deferred = info->CancelRegistered && !info->CancelFinished && !IoSetCancelRoutine(irp, NULL);
        IoReleaseCancelSpinLock(cancelIrql);
        info->CompletionDeferred = deferred;
        KeReleaseSpinLock(&pin->Lock, old);
        if (!deferred) finishStreamIrp(irp, info);
    }
}

/* Holding Lock across the miniport call would invert its mapping lock
 * order. Freeze admission, take the selected tags, and revoke them one at
 * a time: a count for one tag names that tag, where a count for a range
 * cannot say which members were returned, and a release the miniport has
 * committed to may still be on its way. Each tag the miniport reports
 * revoked is retired if it is still recorded; one it did not revoke stays
 * owned by the miniport until it is released. */
static void revokePackets(PC_PIN *pin, PIRP irp)
{
    PVOID tags[PC_MAX_MAPPINGS];
    ULONG i, j, count = 0, revoked;
    NTSTATUS status;
    if (!pin->MapCount || pin->Revoking || pin->Port->Kind != PC_PORT_WAVEPCI) return;
    pin->Revoking = TRUE;
    for (i = 0; i < pin->MapCount; ++i)
        if (!irp || pin->Map[i].Packet->Irp == irp) tags[count++] = pin->Map[i].Tag;
    for (j = 0; j < count; ++j) {
        revoked = 0;
        KeReleaseSpinLockFromDpcLevel(&pin->Lock);
        status = ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->RevokeMappings(pin->Stream, tags[j], tags[j], &revoked);
        KeAcquireSpinLockAtDpcLevel(&pin->Lock);
        if (!NT_SUCCESS(status) || revoked != 1) continue;
        for (i = 0; i < pin->MapCount; ++i)
            if (pin->Map[i].Tag == tags[j]) {
                pin->Map[i].Packet->Mappings--;
                WhCopy(&pin->Map[i], &pin->Map[i + 1], (pin->MapCount - i - 1) * sizeof(pin->Map[0]));
                pin->MapCount--;
                break;
            }
    }
    pin->Revoking = FALSE;
}

static void cancelPackets(PC_PIN *pin, NTSTATUS status)
{
    LIST_ENTRY done;
    KIRQL old;
    InitializeListHead(&done);
    KeAcquireSpinLock(&pin->Lock, &old);
    retireAllPackets(pin, &done, status);
    revokePackets(pin, NULL);
    retireAllPackets(pin, &done, status);
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
}

static void cancelIrpPackets(PC_PIN *pin, PIRP irp)
{
    LIST_ENTRY done, *e;
    PC_IRP *info = irp->Tail.Overlay.DriverContext[0];
    KIRQL old;
    InitializeListHead(&done);
    KeAcquireSpinLock(&pin->Lock, &old);
    info->Status = STATUS_CANCELLED;
    revokePackets(pin, irp);
    for (e = pin->Packets.Flink; e != &pin->Packets;) {
        PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
        e = e->Flink;
        if (p->Irp != irp) continue;
        p->Offset = p->Length;
        if (!p->Mappings) retirePacket(pin, p, &done, STATUS_CANCELLED);
    }
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
}

static VOID NTAPI cancelStream(PDEVICE_OBJECT device, PIRP irp)
{
    PC_IRP *info = irp->Tail.Overlay.DriverContext[0];
    PC_PIN *pin = info->Pin;
    BOOLEAN active, deferred;
    KIRQL old;
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    KeAcquireSpinLock(&pin->Lock, &old);
    active = !pin->Closed && !pin->Removed;
    if (active) WhInterlockedAdd(&pin->StreamCalls, 1);
    info->Status = pin->Removed ? STATUS_DEVICE_REMOVED : STATUS_CANCELLED;
    KeReleaseSpinLock(&pin->Lock, old);
    if (active) {
        WhLog("portcls: pin %u stream request cancelled\n", pin->PinId);
        cancelIrpPackets(pin, irp);
    }
    KeAcquireSpinLock(&pin->Lock, &old);
    info->CancelFinished = TRUE;
    deferred = info->CompletionDeferred;
    KeReleaseSpinLock(&pin->Lock, old);
    if (deferred) finishStreamIrp(irp, info);
    if (active) pinEndCall(pin);
}

/* ---------------------------------------------------- WavePci mappings */

static NTSTATUS NTAPI pciStreamQuery(PPORTWAVEPCISTREAM iface, REFIID id, PVOID *out)
{
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IPortWavePciStream)) {
        PcPinAddRef(PC_PIN_FROM_STREAM(iface));
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI pciStreamAddRef(PPORTWAVEPCISTREAM iface) { return PcPinAddRef(PC_PIN_FROM_STREAM(iface)); }
static ULONG NTAPI pciStreamRelease(PPORTWAVEPCISTREAM iface) { return PcPinRelease(PC_PIN_FROM_STREAM(iface)); }

static NTSTATUS NTAPI pciGetMapping(PPORTWAVEPCISTREAM iface, PVOID tag, PPHYSICAL_ADDRESS physical, PVOID *virt,
                                    PULONG bytes, PULONG flags)
{
    PC_PIN *pin = PC_PIN_FROM_STREAM(iface);
    LIST_ENTRY *e;
    KIRQL old;
    NTSTATUS status = STATUS_NOT_FOUND;
    KeAcquireSpinLock(&pin->Lock, &old);
    if (!pin->Closed && !pin->Removed && !pin->Cleaned && !pin->Revoking && !pin->Stopping && pin->MapCount < PC_MAX_MAPPINGS)
        for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
            PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
            ULONG position, within, chunk, frame;
            if (p->Offset >= p->Length ||
                !NT_SUCCESS(((PC_IRP *)p->Irp->Tail.Overlay.DriverContext[0])->Status)) continue;
            position = p->Mdl->ByteOffset + p->Offset;
            within = position & (PAGE_SIZE - 1);
            frame = ((PULONG)(p->Mdl + 1))[position >> PAGE_SHIFT];
            chunk = PAGE_SIZE - within;
            if (chunk > p->Length - p->Offset) chunk = p->Length - p->Offset;
            physical->QuadPart = ((ULONGLONG)frame << PAGE_SHIFT) + within;
            *virt = p->System + p->Offset;
            *bytes = chunk;
            if (!p->Offset) p->StartPosition = pin->Mapped;
            pin->Mapped += chunk;
            p->Offset += chunk;
            p->Mappings++;
            *flags = p->Offset == p->Length ? 1 : 0;
            pin->Map[pin->MapCount].Tag = tag;
            pin->Map[pin->MapCount].Packet = p;
            pin->Map[pin->MapCount].Length = chunk;
            pin->MapCount++;
            status = STATUS_SUCCESS;
            break;
        }
    KeReleaseSpinLock(&pin->Lock, old);
    return status;
}

static NTSTATUS NTAPI pciReleaseMapping(PPORTWAVEPCISTREAM iface, PVOID tag)
{
    PC_PIN *pin = PC_PIN_FROM_STREAM(iface);
    LIST_ENTRY done;
    KIRQL old;
    ULONG i;
    NTSTATUS status = STATUS_UNSUCCESSFUL;
    InitializeListHead(&done);
    KeAcquireSpinLock(&pin->Lock, &old);
    for (i = 0; i < pin->MapCount; ++i)
        if (pin->Map[i].Tag == tag) {
            PC_PACKET *p = pin->Map[i].Packet;
            p->Done += pin->Map[i].Length;
            pin->Released += pin->Map[i].Length;
            p->Mappings--;
            WhCopy(&pin->Map[i], &pin->Map[i + 1], (pin->MapCount - i - 1) * sizeof(pin->Map[0]));
            pin->MapCount--;
            if (!p->Mappings && (p->Offset >= p->Length ||
                !NT_SUCCESS(((PC_IRP *)p->Irp->Tail.Overlay.DriverContext[0])->Status)))
                retirePacket(pin, p, &done, STATUS_SUCCESS);
            status = STATUS_SUCCESS;
            break;
        }
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
    return status;
}

static NTSTATUS NTAPI pciTerminatePacket(PPORTWAVEPCISTREAM iface)
{
    PC_PIN *pin = PC_PIN_FROM_STREAM(iface);
    LIST_ENTRY done, *e;
    KIRQL old;
    InitializeListHead(&done);
    KeAcquireSpinLock(&pin->Lock, &old);
    if (pin->Closed) { KeReleaseSpinLock(&pin->Lock, old); return STATUS_SUCCESS; }
    for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
        PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
        if (p->Offset < p->Length && p->Offset) {
            p->Offset = p->Length;
            if (!p->Mappings) retirePacket(pin, p, &done, STATUS_SUCCESS);
            break;
        }
    }
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
    return STATUS_SUCCESS;
}

static const IPortWavePciStreamVtbl pciStreamVtbl = {
    pciStreamQuery, pciStreamAddRef, pciStreamRelease, pciGetMapping, pciReleaseMapping, pciTerminatePacket
};

static void mappingAvailable(PC_PIN *pin)
{
    KIRQL old;
    if (pin->Removed || pin->Port->Kind != PC_PORT_WAVEPCI || pin->State < KSSTATE_PAUSE) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->MappingAvailable(pin->Stream);
    KeLowerIrql(old);
}

/* -------------------------------------------------------- MIDI transport */

/* KS MIDI streams carry KSMUSICFORMAT events (time since the previous event in ms, byte
 * count, the bytes, padded to 4). Render: at KSSTATE_RUN every event is written to the
 * miniport stream when its time has come (the pin timer runs every 10 ms); a Write that
 * takes fewer bytes leaves the rest for the next round. Capture: what the stream's Read
 * returns becomes one event in the first queued packet; a packet is completed as soon as
 * it holds data. */
static void midiUpdate(PC_PIN *pin)
{
    PMINIPORTMIDISTREAM s = pin->Stream;
    LIST_ENTRY done;
    LARGE_INTEGER t;
    ULONGLONG now;
    KIRQL old;
    if (!s || pin->State != KSSTATE_RUN) return;
    InitializeListHead(&done);
    KeAcquireSpinLock(&pin->Lock, &old);
    if (pin->Removed) { KeReleaseSpinLock(&pin->Lock, old); return; }
    KeQuerySystemTime(&t);
    now = (ULONGLONG)t.QuadPart;
    if (pin->Capture) {
        LIST_ENTRY *e;
        for (;;) {
            PC_PACKET *p = NULL;
            PKSMUSICFORMAT f;
            ULONG room, got = 0;
            for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
                PC_PACKET *q = CONTAINING_RECORD(e, PC_PACKET, Link);
                if (q->Length >= q->Offset + sizeof(KSMUSICFORMAT) + 4) { p = q; break; }
            }
            if (!p) break;
            room = p->Length - p->Offset - sizeof(KSMUSICFORMAT);
            if (room > 64) room = 64;
            f = (PKSMUSICFORMAT)(p->System + p->Offset);
            if (!NT_SUCCESS(s->lpVtbl->Read(s, f + 1, room, &got)) || !got) break;
            if (got > room) got = room;
            f->TimeDeltaMs = (ULONG)((now - pin->MidiLast) / 10000);
            f->ByteCount = got;
            pin->MidiLast = now;
            p->Offset += (sizeof(KSMUSICFORMAT) + got + 3) & ~3UL;
            if (p->Offset > p->Length) p->Offset = p->Length;
            pin->Written += got;
            pin->Played += got;
        }
        while (!IsListEmpty(&pin->Packets)) {
            PC_PACKET *p = CONTAINING_RECORD(pin->Packets.Flink, PC_PACKET, Link);
            if (!p->Offset) break;
            retirePacket(pin, p, &done, STATUS_SUCCESS);
        }
    } else {
        while (!IsListEmpty(&pin->Packets)) {
            PC_PACKET *p = CONTAINING_RECORD(pin->Packets.Flink, PC_PACKET, Link);
            PKSMUSICFORMAT f;
            ULONG left, n = 0;
            if (p->Offset + sizeof(KSMUSICFORMAT) > p->Length) { retirePacket(pin, p, &done, STATUS_SUCCESS); continue; }
            f = (PKSMUSICFORMAT)(p->System + p->Offset);
            if (f->ByteCount > p->Length - p->Offset - sizeof(KSMUSICFORMAT)) {
                WhLog("portcls: MIDI event of %u bytes in %u, packet dropped\n", f->ByteCount, p->Length - p->Offset);
                retirePacket(pin, p, &done, STATUS_SUCCESS);
                continue;
            }
            if (!pin->MidiTimed) {
                pin->MidiDue = pin->MidiLast + (ULONGLONG)f->TimeDeltaMs * 10000;
                pin->MidiTimed = TRUE;
            }
            if (now < pin->MidiDue) break;
            left = f->ByteCount - pin->MidiSub;
            if (left) {
                if (!NT_SUCCESS(s->lpVtbl->Write(s, (PUCHAR)(f + 1) + pin->MidiSub, left, &n))) n = 0;
                if (n > left) n = left;
                pin->MidiSub += n;
                pin->Played += n;
                if (n < left) break;                    /* the device is busy: next round */
            }
            pin->MidiLast = pin->MidiDue;
            pin->MidiTimed = FALSE;
            pin->MidiSub = 0;
            p->Offset += (sizeof(KSMUSICFORMAT) + f->ByteCount + 3) & ~3UL;
            if (p->Offset >= p->Length) { p->Offset = p->Length; retirePacket(pin, p, &done, STATUS_SUCCESS); }
        }
    }
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
}

/* --------------------------------------------------- WaveCyclic transport */

/* Underrun silence joins the stream before the next data is known to be late.
 * When data comes, what the device has not reached of that silence gives way
 * to it, but the data is never put less than a frame past the position read:
 * with a frame or more of earlier data still ahead all of the silence goes and
 * the new data follows the last without a break. Only for a
 * running WaveCyclic pin: a WaveRT device may have fetched past its position,
 * and a paused one's position was read before it stopped. Not on a ring of
 * under eight frames, where the backwards-position rule needs the silence
 * ahead. Under the pin's lock. */
static void giveWayToData(PC_PIN *pin, ULONG guard)
{
    LIST_ENTRY *e;
    ULONG real = pin->Ahead - pin->Padding, keep = 0, drop, align = 1;
    if (pin->Port->Kind != PC_PORT_WAVECYCLIC || pin->State != KSSTATE_RUN || pin->BufferSize < 8 * guard) return;
    for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
        PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
        if (p->Offset < p->Length) break;
    }
    if (e == &pin->Packets) return;
    if (real < guard) keep = guard - real;
    drop = pin->Padding > keep ? pin->Padding - keep : 0;
    if (pin->Format && pin->Format->FormatSize >= sizeof(KSDATAFORMAT_WAVEFORMATEX) &&
        ((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx.nBlockAlign)
        align = ((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx.nBlockAlign;
    drop -= drop % align;                /* the data stays on whole frames */
    pin->WriteOffset = (pin->WriteOffset + pin->BufferSize - drop) % pin->BufferSize;
    pin->Ahead -= drop;
    pin->Written -= drop;
    pin->Padding -= drop;
}

static void cyclicUpdate(PC_PIN *pin)
{
    PMINIPORTWAVECYCLICSTREAM s = pin->Stream;
    BOOLEAN rt = pin->Port->Kind == PC_PORT_WAVERT;
    LIST_ENTRY done, *e;
    ULONG position = 0, played, guard, space;
    KIRQL old;
    if (pin->Removed || pin->State < KSSTATE_PAUSE || (!rt && !pin->Dma) || !pin->Buffer) return;
    /* Both the 10 ms timer DPC and a client's write call this routine. The
     * hardware position is read under the pin lock: a position read at
     * PASSIVE_LEVEL and used after the DPC had stored a newer one looked
     * like almost a whole buffer played, which completed packets early and
     * let later writes overwrite data the hardware had not played yet. */
    KeAcquireSpinLock(&pin->Lock, &old);
    if (pin->Removed) { KeReleaseSpinLock(&pin->Lock, old); return; }
    if (!rt) {
        /* Miniports may shrink the buffer to whole notification frames. */
        ULONG size = pin->Dma->lpVtbl->BufferSize(pin->Dma);
        if (size != pin->BufferSize && size) {
            WhLog("portcls: cyclic buffer size %u -> %u\n", pin->BufferSize, size);
            pin->BufferSize = size;
            pin->WriteOffset %= size;
            pin->LastPosition %= size;
            if (pin->Ahead > size) pin->Ahead = size;
            if (pin->Padding > pin->Ahead) pin->Padding = pin->Ahead;
            if (pin->FrameSize >= size) pin->FrameSize = size / 4;
        }
    }
    if (!pin->BufferSize) { KeReleaseSpinLock(&pin->Lock, old); return; }
    if (pin->State == KSSTATE_RUN && rt) {
        KSAUDIO_POSITION a;
        WhZero(&a, sizeof(a));
        ((PMINIPORTWAVERTSTREAM)pin->Stream)->lpVtbl->GetPosition(pin->Stream, &a);
        position = (ULONG)(pin->Capture ? a.WriteOffset : a.PlayOffset);
    } else if (pin->State == KSSTATE_RUN) s->lpVtbl->GetPosition(s, &position);
    else position = pin->LastPosition;
    if (pin->Trace < 8) { pin->Trace++; WhLog("portcls: cyclic position %u (last %u, ahead %u, written %u)\n", position, pin->LastPosition, pin->Ahead, (ULONG)pin->Written); }
    if (position >= pin->BufferSize) position %= pin->BufferSize;
    InitializeListHead(&done);
    if (pin->Capture) {
        /* The hardware has written up to position: move the recorded bytes
         * into the queued packets in order and complete full packets. */
        ULONG recorded = position >= pin->LastPosition ? position - pin->LastPosition
                                                       : pin->BufferSize - pin->LastPosition + position;
        while (recorded) {
            PC_PACKET *p = NULL;
            ULONG n;
            for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
                PC_PACKET *q = CONTAINING_RECORD(e, PC_PACKET, Link);
                if (q->Offset < q->Length) { p = q; break; }
            }
            n = recorded;
            if (n > pin->BufferSize - pin->LastPosition) n = pin->BufferSize - pin->LastPosition;
            if (p) {
                if (n > p->Length - p->Offset) n = p->Length - p->Offset;
                WhCopy(p->System + p->Offset, pin->Buffer + pin->LastPosition, n);
                p->Offset += n;
                if (p->Offset == p->Length) retirePacket(pin, p, &done, STATUS_SUCCESS);
            } else pin->Overruns++;
            pin->LastPosition = (pin->LastPosition + n) % pin->BufferSize;
            pin->Played += n;
            pin->Written += n;
            recorded -= n;
        }
        KeReleaseSpinLock(&pin->Lock, old);
        PcFinishStreamIrps(&done);
        return;
    }
    played = position >= pin->LastPosition ? position - pin->LastPosition : pin->BufferSize - pin->LastPosition + position;
    if (played > pin->Ahead) {
        ULONG back = pin->BufferSize - played;
        if (back <= 2 * pin->FrameSize) {
            /* A position slightly behind the last one: keep the last. */
            played = 0;
            position = pin->LastPosition;
        } else {
            /* The hardware ran past the written data: continue writing at
             * its position instead of a buffer length behind it. */
            if (pin->Underruns < 12)
                WhLog("portcls: underrun at played %u, position %u passed write offset %u\n",
                      (ULONG)pin->Played, position, pin->WriteOffset);
            played = pin->Ahead;
            pin->WriteOffset = position;
        }
    }
    pin->Ahead -= played;
    pin->Played += played;
    pin->LastPosition = position;
    guard = pin->FrameSize;
    if (pin->Padding > pin->Ahead) pin->Padding = pin->Ahead;
    if (pin->Padding) giveWayToData(pin, guard);
    space = pin->BufferSize > pin->Ahead + guard ? pin->BufferSize - pin->Ahead - guard : 0;
    for (e = pin->Packets.Flink; e != &pin->Packets && space;) {
        PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
        ULONG n = p->Length - p->Offset;
        if (!n) { e = e->Flink; continue; }
        /* A packet goes on at the ring's start after its end, so its bytes
         * lie in one range of the stream with no silence in it. */
        if (n > space) n = space;
        if (n > pin->BufferSize - pin->WriteOffset) n = pin->BufferSize - pin->WriteOffset;
        if (!p->Offset) p->StartPosition = pin->Written;
        WhCopy(pin->Buffer + pin->WriteOffset, p->System + p->Offset, n);
        pin->Padding = 0;               /* the tail is data again */
        p->Offset += n;
        pin->WriteOffset = (pin->WriteOffset + n) % pin->BufferSize;
        pin->Ahead += n;
        pin->Written += n;
        space -= n;
        if (p->Offset == p->Length) p->EndPosition = pin->Written;
    }
    /* Underrun: keep the hardware playing silence instead of stale data. */
    if (!pin->Capture && space && pin->Ahead < 2 * guard) {
        ULONG n = guard;
        if (n > space) n = space;
        if (n > pin->BufferSize - pin->WriteOffset) n = pin->BufferSize - pin->WriteOffset;
        if (!IsListEmpty(&pin->Packets) || pin->State == KSSTATE_RUN) {
            if (pin->Underruns++ < 12) {
                ULONG packets = 0;
                for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) packets++;
                WhLog("portcls: silence at played %u written %u ahead %u position %u, %u packet(s) queued\n",
                      (ULONG)pin->Played, (ULONG)pin->Written, pin->Ahead, position, packets);
            }
        }
        if (rt) {
            /* 8-bit PCM is silent at 80h */
            UCHAR fill = pin->Format->FormatSize >= sizeof(KSDATAFORMAT_WAVEFORMATEX) &&
                ((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx.wBitsPerSample == 8 ? 0x80 : 0;
            ULONG k;
            for (k = 0; k < n; ++k) pin->Buffer[pin->WriteOffset + k] = fill;
        } else s->lpVtbl->Silence(s, pin->Buffer + pin->WriteOffset, n);
        pin->WriteOffset = (pin->WriteOffset + n) % pin->BufferSize;
        pin->Ahead += n;
        pin->Written += n;
        pin->Padding += n;
    }
    while (!IsListEmpty(&pin->Packets)) {
        PC_PACKET *p = CONTAINING_RECORD(pin->Packets.Flink, PC_PACKET, Link);
        if (p->Offset < p->Length || p->EndPosition > pin->Played) break;
        retirePacket(pin, p, &done, STATUS_SUCCESS);
    }
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
}

ULONG PcPinByteRate(PC_PIN *pin)
{
    ULONG rate = 0;
    KIRQL old;
    if (!pin) return 0;
    KeAcquireSpinLock(&pin->Lock, &old);
    if (pin->Format && pin->Format->FormatSize >= sizeof(KSDATAFORMAT_WAVEFORMATEX))
        rate = ((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx.nAvgBytesPerSec;
    KeReleaseSpinLock(&pin->Lock, old);
    return rate;
}

/* Bytes the device has played (render) or recorded (capture). */
static ULONGLONG pinPosition(PC_PIN *pin)
{
    if (pin->Port->Kind == PC_PORT_WAVEPCI) {
        ULONGLONG p = 0;
        if (pin->State >= KSSTATE_PAUSE) ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->GetPosition(pin->Stream, &p);
        else p = pin->Capture ? pin->Released : pin->Released;
        return p;
    }
    return pin->Played;
}

ULONGLONG PcPinPosition(PC_PIN *pin)
{
    ULONGLONG position;
    if (!pin || !pinBeginCall(pin)) return 0;
    position = pinPosition(pin);
    pinEndCall(pin);
    return position;
}

/* Runs every 10 ms while a wave pin is in KSSTATE_RUN: moves WaveCyclic data
 * and fires position-dependent events. */
static VOID NTAPI pinTimer(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_PIN *pin = context;
    BOOLEAN rearm;
    KIRQL old;
    (void)dpc; (void)a; (void)b;
    if (pinBeginCall(pin)) {
        if (pin->Port->Kind == PC_PORT_MIDI) midiUpdate(pin);
        else {
            cyclicUpdate(pin);
            PcCheckPositionEvents(pin, pinPosition(pin), PcPinByteRate(pin));
        }
        pinEndCall(pin);
    }
    KeAcquireSpinLock(&pin->Lock, &old);
    rearm = pin->TimerArmed && !pin->Closed && !pin->Removed;
    if (rearm) armPinTimer(pin);
    else pin->TimerPending = FALSE;
    KeReleaseSpinLock(&pin->Lock, old);
    if (!rearm) PcPinRelease(pin);
}

/* The pin's sink in the stream's service group. */
static NTSTATUS NTAPI pinSinkQuery(PSERVICESINK iface, REFIID id, PVOID *out)
{
    if (PcIsUnknown(id) || PcGuidEqual(id, &IID_IServiceSink)) {
        iface->lpVtbl->AddRef(iface);
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}
static ULONG NTAPI pinSinkAddRef(PSERVICESINK iface) { return PcPinAddRef(PC_PIN_FROM_SINK(iface)); }
static ULONG NTAPI pinSinkRelease(PSERVICESINK iface) { return PcPinRelease(PC_PIN_FROM_SINK(iface)); }
static VOID NTAPI pinSinkService(PSERVICESINK iface)
{
    PC_PIN *pin = PC_PIN_FROM_SINK(iface);
    if (!pinBeginCall(pin)) return;
    if (pin->Port->Kind == PC_PORT_WAVEPCI) {
        if (pin->State == KSSTATE_RUN) {
            ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->Service(pin->Stream);
            PcCheckPositionEvents(pin, pinPosition(pin), PcPinByteRate(pin));
        }
    }
    else if (pin->Port->Kind == PC_PORT_MIDI) midiUpdate(pin);
    else cyclicUpdate(pin);
    pinEndCall(pin);
}
static const IServiceSinkVtbl pinSinkVtbl = { pinSinkQuery, pinSinkAddRef, pinSinkRelease, pinSinkService };

/* ---------------------------------------------------------------- state */

static NTSTATUS streamSetState(PC_PIN *pin, KSSTATE state)
{
    if (pin->Port->Kind == PC_PORT_WAVEPCI)
        return ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->SetState(pin->Stream, state);
    if (pin->Port->Kind == PC_PORT_MIDI)
        return ((PMINIPORTMIDISTREAM)pin->Stream)->lpVtbl->SetState(pin->Stream, state);
    if (pin->Port->Kind == PC_PORT_WAVERT)
        return ((PMINIPORTWAVERTSTREAM)pin->Stream)->lpVtbl->SetState(pin->Stream, state);
    return ((PMINIPORTWAVECYCLICSTREAM)pin->Stream)->lpVtbl->SetState(pin->Stream, state);
}

static NTSTATUS setState(PC_PIN *pin, KSSTATE target)
{
    NTSTATUS status = STATUS_SUCCESS;
    while (pin->State != target) {
        KSSTATE next = pin->State < target ? pin->State + 1 : pin->State - 1;
        if (pin->Port->Kind == PC_PORT_WAVECYCLIC || pin->Port->Kind == PC_PORT_WAVERT) {
            if (next == KSSTATE_PAUSE && pin->State == KSSTATE_ACQUIRE) {
                pin->LastPosition = pin->WriteOffset = pin->Ahead = pin->Padding = 0;
                pin->State = next;
                cyclicUpdate(pin);              /* prefill the buffer */
                pin->State = KSSTATE_ACQUIRE;
            }
            if (pin->State == KSSTATE_RUN) cyclicUpdate(pin);
        }
        if (pin->State == KSSTATE_RUN) pinStopTimer(pin);
        if (next == KSSTATE_STOP) {
            KIRQL old;
            KeAcquireSpinLock(&pin->Lock, &old);
            pin->Stopping = TRUE;
            KeReleaseSpinLock(&pin->Lock, old);
            cancelPackets(pin, STATUS_CANCELLED);
        }
        status = streamSetState(pin, next);
        WhLog("portcls: pin %u %s -> %s: %x\n", pin->PinId, stateName(pin->State), stateName(next), status);
        if (next == KSSTATE_STOP) {
            KIRQL old;
            KeAcquireSpinLock(&pin->Lock, &old);
            pin->Stopping = FALSE;
            KeReleaseSpinLock(&pin->Lock, old);
        }
        if (!NT_SUCCESS(status)) break;
        pin->State = next;
        if (next == KSSTATE_STOP) {
            pin->Written = pin->Played = pin->Mapped = 0;
            pin->LastPosition = pin->WriteOffset = pin->Ahead = pin->Padding = 0;
        }
        if (next == KSSTATE_PAUSE && target > next) mappingAvailable(pin);
        if (next == KSSTATE_RUN && pin->Port->Kind == PC_PORT_MIDI) {
            LARGE_INTEGER now;
            KeQuerySystemTime(&now);
            pin->MidiLast = (ULONGLONG)now.QuadPart;   /* the first event's delta counts from here */
            pin->MidiTimed = FALSE;
        }
        if (next == KSSTATE_RUN) {
            if (pin->Port->Kind == PC_PORT_WAVEPCI) mappingAvailable(pin);
            else pinStartTimer(pin);
        }
    }
    return status;
}

#ifndef WK_PCLIB
/* FilesLock keeps close from destroying a stream during mapping revocation. */
void PcDrainRemovedPins(PC_DEVICE *dev, LIST_ENTRY *done)
{
    ULONG i;
    LIST_ENTRY *entry;
    for (entry = dev->Pins.Flink; entry != &dev->Pins; entry = entry->Flink) {
        PC_PIN *pin = CONTAINING_RECORD(entry, PC_PIN, DeviceLink);
        KIRQL old;
        KeAcquireSpinLock(&pin->Lock, &old);
        pin->Removed = TRUE;
        retireAllPackets(pin, done, STATUS_DEVICE_REMOVED);
        revokePackets(pin, NULL);
        retireAllPackets(pin, done, STATUS_DEVICE_REMOVED);
        KeReleaseSpinLock(&pin->Lock, old);
        pinStopTimer(pin);
    }
    for (i = 0; i < dev->SubCount; ++i)
        if (dev->Sub[i].Port) PcMixRemoved(dev->Sub[i].Port);
}
#endif

/* --------------------------------------------------------------- stream I/O */

static BOOLEAN userRange(PIRP irp, const VOID *p, ULONG bytes)
{
    ULONG_PTR a = (ULONG_PTR)p;
    if (irp->RequestorMode == KernelMode) return p != NULL;
    return a && a + bytes >= a && a + bytes <= 0x7fff0000UL;
}

static NTSTATUS mapStreamBuffer(PVOID buffer, ULONG bytes, KPROCESSOR_MODE mode, LOCK_OPERATION operation,
                                PMDL *resultMdl, PVOID *resultMapping, PVOID *resultAddress)
{
    PMDL mdl = IoAllocateMdl(buffer, bytes, FALSE, FALSE, NULL);
    PVOID mapping = NULL;
    if (!mdl) return STATUS_INSUFFICIENT_RESOURCES;
#ifdef WK_PCLIB
    MmProbeAndLockPages(mdl, mode, operation);
#else
    WhStreamProbeAndLock(mdl, mode, operation);
#endif
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED)) {
        IoFreeMdl(mdl);
        return STATUS_INVALID_USER_BUFFER;
    }
#ifdef WK_PCLIB
    mapping = MmMapLockedPages(mdl, KernelMode);
#else
    {
        typedef PVOID (NTAPI *MAP_PAGES)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE, PVOID, ULONG, ULONG);
        MAP_PAGES map = (MAP_PAGES)WhResolveImport("ntoskrnl.exe", "MmMapLockedPagesSpecifyCache");
        if (map) mapping = map(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
    }
#endif
    if (!mapping) {
        MmUnlockPages(mdl);
        IoFreeMdl(mdl);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    *resultMdl = mdl;
    *resultMapping = mapping;
    *resultAddress = (PUCHAR)((ULONG_PTR)mapping & ~(ULONG_PTR)(PAGE_SIZE - 1)) + mdl->ByteOffset;
    return STATUS_SUCCESS;
}

/* Queues the packets of a request that has been checked, and tells the
 * miniport or fills the ring. The request is pending from here. */
static void submitStream(PC_PIN *pin, PIRP irp, PC_IRP *info, PC_PACKET **packets, ULONG count)
{
    LIST_ENTRY done;
    BOOLEAN queued, cancelled;
    ULONG i;
    KIRQL old;
    info->Packets = (LONG)count;
    PcPinAddRef(pin);
    irp->Tail.Overlay.DriverContext[0] = info;
    IoMarkIrpPending(irp);
    for (i = 0; i < count && !packets[i]->Length; ++i) ;
    queued = i < count;                         /* FALSE: only empty packets, completed below */
    InitializeListHead(&done);
    KeAcquireSpinLock(&pin->Lock, &old);
    cancelled = pin->Cleaned || pin->Closed || pin->Stopping || irp->Cancel;
    if (queued && !cancelled && !pin->Removed) {
        info->CancelRegistered = TRUE;
        (void)IoSetCancelRoutine(irp, cancelStream);
        /* Cancelled before the routine was set: IoCancelIrp did not call it. */
        if (irp->Cancel && IoSetCancelRoutine(irp, NULL)) {
            info->CancelRegistered = FALSE;
            cancelled = TRUE;
        }
    }
    for (i = 0; i < count; ++i)
        queuePacket(pin, packets[i], &done, cancelled ? STATUS_CANCELLED : STATUS_SUCCESS);
    KeReleaseSpinLock(&pin->Lock, old);
    PcFinishStreamIrps(&done);
    if (cancelled) return;
    if (pin->Port->Kind == PC_PORT_WAVEPCI) mappingAvailable(pin);
    else if (pin->Port->Kind == PC_PORT_MIDI) midiUpdate(pin);
    else if (pin->State >= KSSTATE_PAUSE) cyclicUpdate(pin);
}

static NTSTATUS streamIo(PC_PIN *pin, PIRP irp, PIO_STACK_LOCATION s, BOOLEAN write)
{
    PVOID user = irp->UserBuffer;
    ULONG bytes = s->Parameters.DeviceIoControl.OutputBufferLength, offset, count = 0;
    PC_IRP *info;
    PC_PACKET *packets[64];
    NTSTATUS status;
    if (bytes < sizeof(KSSTREAM_HEADER)) {
        user = s->Parameters.DeviceIoControl.Type3InputBuffer;
        bytes = s->Parameters.DeviceIoControl.InputBufferLength;
    }
    if (write == pin->Capture) return STATUS_INVALID_DEVICE_REQUEST;
    if (bytes < sizeof(KSSTREAM_HEADER) || bytes > 64 * sizeof(KSSTREAM_HEADER) * 4 || !userRange(irp, user, bytes))
        return STATUS_INVALID_BUFFER_SIZE;
    info = WhAlloc(NonPagedPool, sizeof(*info));
    if (!info) return STATUS_INSUFFICIENT_RESOURCES;
    info->Headers = WhAlloc(NonPagedPool, bytes);
    if (!info->Headers) { WhFree(info); return STATUS_INSUFFICIENT_RESOURCES; }
    if (irp->RequestorMode != KernelMode) {
        status = mapStreamBuffer(user, bytes, irp->RequestorMode, write ? IoReadAccess : IoWriteAccess,
                                 &info->HeaderMdl, &info->HeaderMapping, &info->MappedHeaders);
        if (!NT_SUCCESS(status)) goto failed;
    } else info->MappedHeaders = user;
    WhCopy(info->Headers, info->MappedHeaders, bytes);
    info->HeaderBytes = bytes;
    info->UserHeaders = user;
    info->Pin = pin;
    info->Status = STATUS_SUCCESS;
    info->Capture = !write;
    for (offset = 0; offset < bytes && count < 64;) {
        PKSSTREAM_HEADER h = (PKSSTREAM_HEADER)((PUCHAR)info->Headers + offset);
        ULONG size = h->Size ? h->Size : sizeof(KSSTREAM_HEADER), length = write ? h->DataUsed : h->FrameExtent;
        PC_PACKET *p;
        if (size < sizeof(KSSTREAM_HEADER) || size > bytes - offset ||
            (write && length > h->FrameExtent)) {
            status = STATUS_INVALID_BUFFER_SIZE;
            goto failed;
        }
        if (length && !userRange(irp, h->Data, length)) {
            status = STATUS_INVALID_USER_BUFFER;
            goto failed;
        }
        p = WhAlloc(NonPagedPool, sizeof(*p));
        if (!p) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
        packets[count++] = p;
        p->Irp = irp;
        p->Header = h;
        if (!write) h->DataUsed = 0;
        if (write && (h->OptionsFlags & KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM)) info->EndOfStream = TRUE;
        if (length) {
            PVOID address;
            status = mapStreamBuffer(h->Data, length, irp->RequestorMode, write ? IoReadAccess : IoWriteAccess,
                                     &p->Mdl, &p->Mapping, &address);
            if (!NT_SUCCESS(status)) goto failed;
            p->System = address;
            p->Length = length;
        }
        offset += size;
    }
    if (offset != bytes || !count) { status = STATUS_INVALID_BUFFER_SIZE; goto failed; }
    submitStream(pin, irp, info, packets, count);
    return STATUS_PENDING;

failed:
    while (count) {
        PC_PACKET *p = packets[--count];
        if (p->Mdl) {
            MmUnmapLockedPages(p->Mapping, p->Mdl);
            MmUnlockPages(p->Mdl);
            IoFreeMdl(p->Mdl);
        }
        WhFree(p);
    }
    if (info->HeaderMdl) {
        MmUnmapLockedPages(info->HeaderMapping, info->HeaderMdl);
        MmUnlockPages(info->HeaderMdl);
        IoFreeMdl(info->HeaderMdl);
    }
    WhFree(info->Headers);
    WhFree(info);
    return status;
}

#ifndef WK_PCLIB
/* ---------------------------------------------- the mixer's transport pin */

BOOLEAN PcUserRange(PIRP irp, const VOID *p, ULONG bytes) { return userRange(irp, p, bytes); }

NTSTATUS PcMapStreamBuffer(PVOID buffer, ULONG bytes, KPROCESSOR_MODE mode, LOCK_OPERATION operation,
                           PMDL *mdl, PVOID *mapping, PVOID *address)
{
    return mapStreamBuffer(buffer, bytes, mode, operation, mdl, mapping, address);
}

BOOLEAN PcIsPcmFormat(const KSDATAFORMAT *f)
{
    return PcGuidEqual(&f->MajorFormat, &KSDATAFORMAT_TYPE_AUDIO) && PcGuidEqual(&f->SubFormat, &KSDATAFORMAT_SUBTYPE_PCM) &&
           PcGuidEqual(&f->Specifier, &KSDATAFORMAT_SPECIFIER_WAVEFORMATEX);
}

/* A data range of the pin that PCM with WAVEFORMATEX lies in, from i on. */
static const KSDATARANGE_AUDIO *pcmRange(PC_PORT *port, ULONG pinId, ULONG *i)
{
    const KSPIN_DESCRIPTOR *pin = &port->KsPins[pinId];
    for (; *i < pin->DataRangesCount; ++*i) {
        const KSDATARANGE *r = pin->DataRanges[*i];
        if (r->FormatSize >= sizeof(KSDATARANGE_AUDIO) &&
            (PcGuidEqual(&r->MajorFormat, &KSDATAFORMAT_TYPE_AUDIO) || PcGuidEqual(&r->MajorFormat, &wildcard)) &&
            (PcGuidEqual(&r->SubFormat, &KSDATAFORMAT_SUBTYPE_PCM) || PcGuidEqual(&r->SubFormat, &wildcard)) &&
            (PcGuidEqual(&r->Specifier, &KSDATAFORMAT_SPECIFIER_WAVEFORMATEX) || PcGuidEqual(&r->Specifier, &wildcard)))
            return (const KSDATARANGE_AUDIO *)r;
    }
    return NULL;
}

void PcPinRateRange(PC_PORT *port, ULONG pinId, ULONG *lowest, ULONG *highest)
{
    const KSDATARANGE_AUDIO *r;
    ULONG i;
    *lowest = *highest = 0;
    for (i = 0; (r = pcmRange(port, pinId, &i)) != NULL; ++i) {
        if (!*lowest || r->MinimumSampleFrequency < *lowest) *lowest = r->MinimumSampleFrequency;
        if (r->MaximumSampleFrequency > *highest) *highest = r->MaximumSampleFrequency;
    }
}

NTSTATUS PcPinCreateInternal(PC_PORT *port, ULONG pinId, ULONG rate, USHORT channels, USHORT bits, PC_PIN **out)
{
    static const GUID standardInterface = {STATIC_KSINTERFACESETID_Standard};
    static const GUID standardMedium = {STATIC_KSMEDIUMSETID_Standard};
    struct { KSPIN_CONNECT Connect; KSDATAFORMAT_WAVEFORMATEX Format; } *request;
    const KSDATARANGE_AUDIO *r;
    PWAVEFORMATEX w;
    NTSTATUS status;
    ULONG i;
    for (i = 0; (r = pcmRange(port, pinId, &i)) != NULL; ++i)
        if (channels <= r->MaximumChannels && bits >= r->MinimumBitsPerSample && bits <= r->MaximumBitsPerSample &&
            rate >= r->MinimumSampleFrequency && rate <= r->MaximumSampleFrequency) break;
    if (!r) return STATUS_NO_MATCH;
    request = WhAlloc(NonPagedPool, sizeof(*request));
    if (!request) return STATUS_INSUFFICIENT_RESOURCES;
    request->Connect.Interface.Set = standardInterface;
    request->Connect.Medium.Set = standardMedium;
    request->Connect.PinId = pinId;
    request->Connect.Priority.PriorityClass = KSPRIORITY_NORMAL;
    request->Connect.Priority.PrioritySubClass = 1;
    request->Format.DataFormat.FormatSize = sizeof(request->Format);
    request->Format.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    request->Format.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    request->Format.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    w = &request->Format.WaveFormatEx;
    w->wFormatTag = WAVE_FORMAT_PCM;
    w->nChannels = channels;
    w->wBitsPerSample = bits;
    w->nBlockAlign = (WORD)(channels * bits / 8);
    w->nSamplesPerSec = rate;
    w->nAvgBytesPerSec = rate * w->nBlockAlign;
    request->Format.DataFormat.SampleSize = w->nBlockAlign;
    status = pinCreate(port, &request->Connect, out);
    WhFree(request);
    return status;
}

/* A write of the mixer's own nonpaged buffer, at DISPATCH_LEVEL or below.
 * Every outcome reaches the completion routine set in the next location. */
void PcPinWriteInternal(PC_PIN *pin, PIRP irp, PC_KEPT *kept, PMDL mdl, PVOID data, ULONG bytes)
{
    PIO_STACK_LOCATION s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    s->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_WRITE_STREAM;
    irp->RequestorMode = KernelMode;
    IoSetNextIrpStackLocation(irp);
    if (pinBeginCall(pin)) {
        PC_PACKET *packet = &kept->Packet;
        WhZero(&kept->Info, sizeof(kept->Info));
        WhZero(&kept->Packet, sizeof(kept->Packet));
        WhZero(&kept->Header, sizeof(kept->Header));
        kept->Header.Size = sizeof(kept->Header);
        kept->Header.Data = data;
        kept->Header.DataUsed = kept->Header.FrameExtent = bytes;
        kept->Info.Headers = &kept->Header;
        kept->Info.HeaderBytes = sizeof(kept->Header);
        kept->Info.Pin = pin;
        kept->Info.Status = STATUS_SUCCESS;
        kept->Info.Kept = TRUE;
        packet->Irp = irp;
        packet->Header = &kept->Header;
        packet->Mdl = mdl;
        packet->Kept = TRUE;
        packet->System = data;
        packet->Length = bytes;
        submitStream(pin, irp, &kept->Info, &packet, 1);
        pinEndCall(pin);
        return;
    }
    irp->IoStatus.Status = STATUS_DEVICE_REMOVED;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

NTSTATUS PcPinStateInternal(PC_PIN *pin, KSSTATE state)
{
    NTSTATUS status;
    if (!pinBeginCall(pin)) return STATUS_DEVICE_REMOVED;
    status = setState(pin, state);
    pinEndCall(pin);
    return status;
}

/* STOP with every packet cancelled, also where the miniport refuses a step. */
void PcPinStopInternal(PC_PIN *pin)
{
    if (!pinBeginCall(pin)) return;
    setState(pin, KSSTATE_STOP);
    cancelPackets(pin, STATUS_CANCELLED);
    pinEndCall(pin);
}

void PcPinCloseInternal(PC_PIN *pin) { closePin(pin); }

/* The offset PcPinPacketPlayed compares: for WavePci the miniport's own,
 * read at PASSIVE_LEVEL without Lock as the position property reads it. */
ULONGLONG PcPinCursor(PC_PIN *pin)
{
    return pin->Port->Kind == PC_PORT_WAVEPCI ? PcPinPosition(pin) : 0;
}

/* The bytes of one of the mixer's packets the device has played: never more than
 * were handed to it, and 0 before the first. */
ULONG PcPinPacketPlayed(PC_PIN *pin, const PC_KEPT *kept, ULONGLONG cursor)
{
    ULONG bytes = 0;
    LIST_ENTRY *e;
    KIRQL old;
    KeAcquireSpinLock(&pin->Lock, &old);
    /* Off the queue, with its completion on its way to the mixer. */
    if (kept->Played) bytes = kept->Header.DataUsed;
    if (pin->Port->Kind != PC_PORT_WAVEPCI) cursor = pin->Played;
    for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
        PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
        if (p != &kept->Packet) continue;
        if (p->Offset && cursor > p->StartPosition)
            bytes = cursor - p->StartPosition < p->Offset ? (ULONG)(cursor - p->StartPosition) : p->Offset;
        break;
    }
    KeReleaseSpinLock(&pin->Lock, old);
    return bytes;
}
#endif

/* ---------------------------------------------------------- properties */

typedef struct {
    PIRP Irp;
    PKSPROPERTY Property;
    ULONG InputLength;
    PVOID Output;
    ULONG OutputLength;
    ULONG_PTR Information;
} PC_REQUEST;

static NTSTATUS value(PC_REQUEST *r, const VOID *data, ULONG bytes)
{
    r->Information = bytes;
    if (!r->OutputLength) return STATUS_BUFFER_OVERFLOW;
    if (r->OutputLength < bytes) return STATUS_BUFFER_TOO_SMALL;
    WhCopy(r->Output, data, bytes);
    return STATUS_SUCCESS;
}

static const PCPROPERTY_ITEM *findItem(const PCAUTOMATION_TABLE *t, const GUID *set, ULONG id, BOOLEAN anyId)
{
    ULONG i;
    if (!t || !t->Properties) return NULL;
    for (i = 0; i < t->PropertyCount; ++i) {
        const PCPROPERTY_ITEM *item = (const PCPROPERTY_ITEM *)((const UCHAR *)t->Properties + i * t->PropertyItemSize);
        if (item->Set && PcGuidEqual(item->Set, set) && (anyId || item->Id == id)) return item;
    }
    return NULL;
}

static NTSTATUS automation(PC_PORT *port, PC_PIN *pin, PC_REQUEST *r)
{
    PPCFILTER_DESCRIPTOR d = port->Description;
    const PCAUTOMATION_TABLE *table = d->AutomationTable;
    const PCPROPERTY_ITEM *item = NULL;
    PCPROPERTY_REQUEST request;
    ULONG node = ULONG_MAX, header = sizeof(KSPROPERTY), verb = r->Property->Flags & ~KSPROPERTY_TYPE_TOPOLOGY;
    NTSTATUS status;
    if (r->Property->Flags & KSPROPERTY_TYPE_TOPOLOGY) {
        const PCNODE_DESCRIPTOR *n;
        if (r->InputLength < sizeof(KSP_NODE)) return STATUS_INVALID_BUFFER_SIZE;
        node = ((PKSP_NODE)r->Property)->NodeId;
        if (node >= d->NodeCount) return STATUS_INVALID_DEVICE_REQUEST;
        n = (const PCNODE_DESCRIPTOR *)((const UCHAR *)d->Nodes + node * d->NodeSize);
        table = n->AutomationTable;
        header = sizeof(KSNODEPROPERTY);
    } else if (pin) {
        const PCPIN_DESCRIPTOR *pd = (const PCPIN_DESCRIPTOR *)((const UCHAR *)d->Pins + pin->PinId * d->PinSize);
        if (findItem(pd->AutomationTable, &r->Property->Set, r->Property->Id, FALSE)) table = pd->AutomationTable;
    }
    if (verb == KSPROPERTY_TYPE_SETSUPPORT)
        return findItem(table, &r->Property->Set, 0, TRUE) ? STATUS_SUCCESS : STATUS_NOT_FOUND;
    item = findItem(table, &r->Property->Set, r->Property->Id, FALSE);
    if (!item) return STATUS_NOT_FOUND;
    if ((verb & KSPROPERTY_TYPE_BASICSUPPORT) && !(item->Flags & PCPROPERTY_ITEM_FLAG_BASICSUPPORT)) {
        ULONG access = item->Flags & (KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET);
        if (r->OutputLength >= sizeof(KSPROPERTY_DESCRIPTION)) {
            KSPROPERTY_DESCRIPTION desc;
            WhZero(&desc, sizeof(desc));
            desc.AccessFlags = access;
            desc.DescriptionSize = sizeof(desc);
            desc.PropTypeSet.Set = generalPropType;
            return value(r, &desc, sizeof(desc));
        }
        return value(r, &access, sizeof(access));
    }
    if (((verb & KSPROPERTY_TYPE_GET) && !(item->Flags & PCPROPERTY_ITEM_FLAG_GET)) ||
        ((verb & KSPROPERTY_TYPE_SET) && !(item->Flags & PCPROPERTY_ITEM_FLAG_SET)) || !item->Handler)
        return STATUS_INVALID_DEVICE_REQUEST;
    request.MajorTarget = (PUNKNOWN)port->Miniport;
    request.MinorTarget = pin ? (PUNKNOWN)pin->Stream : NULL;
    request.Node = node;
    request.PropertyItem = item;
    request.Verb = verb;
    request.InstanceSize = r->InputLength > header ? r->InputLength - header : 0;
    request.Instance = request.InstanceSize ? (PUCHAR)r->Property + header : NULL;
    request.ValueSize = r->OutputLength;
    request.Value = r->OutputLength ? r->Output : NULL;
    request.Irp = r->Irp;
    status = ((PC_PROPERTY_HANDLER)item->Handler)(&request);
    r->Information = request.ValueSize;
    return status;
}

static ULONG alignedSize(const KSDATARANGE *range) { return (range->FormatSize + 7) & ~7UL; }

static BOOLEAN guidMatch(const GUID *a, const GUID *b, const GUID *wild)
{
    return PcGuidEqual(a, b) || PcGuidEqual(a, wild) || PcGuidEqual(b, wild);
}

/* PortCls's default audio intersection for miniports that leave it to the port. */
static NTSTATUS defaultIntersection(const KSDATARANGE *client, const KSDATARANGE *mine, PC_REQUEST *r)
{
    const KSDATARANGE_AUDIO *a = (const KSDATARANGE_AUDIO *)client, *b = (const KSDATARANGE_AUDIO *)mine;
    KSDATAFORMAT_WAVEFORMATEX f;
    ULONG channels, bits, rate;
    if (client->FormatSize < sizeof(KSDATARANGE_AUDIO) || mine->FormatSize < sizeof(KSDATARANGE_AUDIO) ||
        !PcGuidEqual(&mine->Specifier, &KSDATAFORMAT_SPECIFIER_WAVEFORMATEX)) return STATUS_NO_MATCH;
    channels = a->MaximumChannels < b->MaximumChannels ? a->MaximumChannels : b->MaximumChannels;
    bits = a->MaximumBitsPerSample < b->MaximumBitsPerSample ? a->MaximumBitsPerSample : b->MaximumBitsPerSample;
    rate = a->MaximumSampleFrequency < b->MaximumSampleFrequency ? a->MaximumSampleFrequency : b->MaximumSampleFrequency;
    if (!channels || bits < b->MinimumBitsPerSample || rate < b->MinimumSampleFrequency ||
        bits < a->MinimumBitsPerSample || rate < a->MinimumSampleFrequency) return STATUS_NO_MATCH;
    WhZero(&f, sizeof(f));
    f.DataFormat.FormatSize = sizeof(f);
    f.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    f.DataFormat.SubFormat = mine->SubFormat;
    f.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    f.WaveFormatEx.wFormatTag = WAVE_FORMAT_PCM;
    f.WaveFormatEx.nChannels = (WORD)channels;
    f.WaveFormatEx.nSamplesPerSec = rate;
    f.WaveFormatEx.wBitsPerSample = (WORD)bits;
    f.WaveFormatEx.nBlockAlign = (WORD)(channels * bits / 8);
    f.WaveFormatEx.nAvgBytesPerSec = rate * f.WaveFormatEx.nBlockAlign;
    f.DataFormat.SampleSize = f.WaveFormatEx.nBlockAlign;
    return value(r, &f, sizeof(f));
}

/* Ranges with no audio part (MIDI, KSDATAFORMAT_TYPE_MUSIC): the format is the range,
 * a wildcard taken from the client's range. */
static NTSTATUS plainIntersection(const KSDATARANGE *client, const KSDATARANGE *mine, PC_REQUEST *r)
{
    KSDATAFORMAT f;
    f = *mine;
    f.FormatSize = sizeof(f);
    f.Flags = 0;
    if (PcGuidEqual(&f.MajorFormat, &wildcard)) f.MajorFormat = client->MajorFormat;
    if (PcGuidEqual(&f.SubFormat, &wildcard)) f.SubFormat = client->SubFormat;
    if (PcGuidEqual(&f.Specifier, &wildcard)) f.Specifier = client->Specifier;
    return value(r, &f, sizeof(f));
}

static NTSTATUS dataIntersection(PC_PORT *port, PC_REQUEST *r)
{
    PKSP_PIN request = (PKSP_PIN)r->Property;
    const KSMULTIPLE_ITEM *list;
    const KSDATARANGE *client;
    const KSPIN_DESCRIPTOR *pin;
    ULONG i, j, offset;
    if (r->InputLength < sizeof(KSP_PIN) + sizeof(KSMULTIPLE_ITEM)) return STATUS_INVALID_BUFFER_SIZE;
    if (request->PinId >= port->Description->PinCount) return STATUS_INVALID_PARAMETER;
    pin = &port->KsPins[request->PinId];
    list = (const KSMULTIPLE_ITEM *)(request + 1);
    if (list->Size > r->InputLength - sizeof(KSP_PIN)) return STATUS_INVALID_BUFFER_SIZE;
    for (i = 0, offset = sizeof(*list); i < list->Count && offset + sizeof(KSDATARANGE) <= list->Size; ++i) {
        client = (const KSDATARANGE *)((const UCHAR *)list + offset);
        if (client->FormatSize < sizeof(KSDATARANGE)) break;
        for (j = 0; j < pin->DataRangesCount; ++j) {
            const KSDATARANGE *mine = pin->DataRanges[j];
            ULONG got = 0;
            NTSTATUS status;
            if (!guidMatch(&client->MajorFormat, &mine->MajorFormat, &wildcard) ||
                !guidMatch(&client->SubFormat, &mine->SubFormat, &wildcard) ||
                !guidMatch(&client->Specifier, &mine->Specifier, &wildcard)) continue;
            status = ((PMINIPORT)port->Miniport)->lpVtbl->DataRangeIntersection(port->Miniport, request->PinId,
                (PKSDATARANGE)client, (PKSDATARANGE)mine, r->OutputLength, r->OutputLength ? r->Output : NULL, &got);
            if (status == STATUS_NOT_IMPLEMENTED)
                status = PcGuidEqual(&mine->MajorFormat, &typeMusic) || mine->FormatSize < sizeof(KSDATARANGE_AUDIO) ?
                         plainIntersection(client, mine, r) : defaultIntersection(client, mine, r);
            else r->Information = got;
            if (status == STATUS_BUFFER_OVERFLOW && r->OutputLength) status = STATUS_BUFFER_TOO_SMALL;
            if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) return status;
        }
        offset += alignedSize(client);
    }
    return STATUS_NO_MATCH;
}

static NTSTATUS filterProperty(PC_PORT *port, PC_REQUEST *r)
{
    const GUID *set = &r->Property->Set;
    NTSTATUS status;
    if (PcGuidEqual(set, &KSPROPSETID_Pin)) {
        PKSP_PIN p = (PKSP_PIN)r->Property;
        const PCPIN_DESCRIPTOR *pd = NULL;
        if (r->Property->Id != KSPROPERTY_PIN_CTYPES) {
            if (r->InputLength < sizeof(KSP_PIN)) return STATUS_INVALID_BUFFER_SIZE;
            if (p->PinId >= port->Description->PinCount) return STATUS_INVALID_PARAMETER;
            pd = (const PCPIN_DESCRIPTOR *)((const UCHAR *)port->Description->Pins + p->PinId * port->Description->PinSize);
        }
        switch (r->Property->Id) {
        case KSPROPERTY_PIN_CINSTANCES: case KSPROPERTY_PIN_GLOBALCINSTANCES: {
            KSPIN_CINSTANCES c;
            c.PossibleCount = r->Property->Id == KSPROPERTY_PIN_CINSTANCES ? pd->MaxFilterInstanceCount : pd->MaxGlobalInstanceCount;
            c.CurrentCount = port->Instances[p->PinId];
            return value(r, &c, sizeof(c));
        }
        case KSPROPERTY_PIN_NECESSARYINSTANCES: {
            ULONG n = pd->MinFilterInstanceCount;
            return value(r, &n, sizeof(n));
        }
        case KSPROPERTY_PIN_DATAINTERSECTION:
            return dataIntersection(port, r);
        case KSPROPERTY_PIN_PHYSICALCONNECTION:
            return STATUS_NOT_FOUND;
        default:
            r->Irp->IoStatus.Information = 0;
            status = KsPinPropertyHandler(r->Irp, r->Property, r->Output, port->Description->PinCount, port->KsPins);
            r->Information = r->Irp->IoStatus.Information;
            return status;
        }
    }
#ifndef WK_PCLIB
    /* Property 1: whether the mixer serves the pin. No other filter has it. */
    if (PcGuidEqual(set, &mixClientSet) && r->Property->Id == 1 && (r->Property->Flags & KSPROPERTY_TYPE_GET)) {
        PKSP_PIN p = (PKSP_PIN)r->Property;
        ULONG mixed;
        if (r->InputLength < sizeof(KSP_PIN)) return STATUS_INVALID_BUFFER_SIZE;
        mixed = PcPinMixed(port, p->PinId);
        return value(r, &mixed, sizeof(mixed));
    }
#endif
    if (PcGuidEqual(set, &KSPROPSETID_Topology)) {
        r->Irp->IoStatus.Information = 0;
        status = KsTopologyPropertyHandler(r->Irp, r->Property, r->Output, &port->Topology);
        r->Information = r->Irp->IoStatus.Information;
        return status;
    }
    return automation(port, NULL, r);
}

static NTSTATUS pinProperty(PC_PIN *pin, PC_REQUEST *r)
{
    const GUID *set = &r->Property->Set;
    BOOLEAN get = (r->Property->Flags & KSPROPERTY_TYPE_GET) != 0, put = (r->Property->Flags & KSPROPERTY_TYPE_SET) != 0;
    if (PcGuidEqual(set, &KSPROPSETID_Connection) && !(r->Property->Flags & KSPROPERTY_TYPE_TOPOLOGY)) {
        switch (r->Property->Id) {
        case KSPROPERTY_CONNECTION_STATE:
            if (get) return value(r, &pin->State, sizeof(KSSTATE));
            if (put) {
                KSSTATE state;
                if (r->OutputLength < sizeof(KSSTATE)) return STATUS_BUFFER_TOO_SMALL;
                state = *(KSSTATE *)r->Output;
                if ((ULONG)state > KSSTATE_RUN) return STATUS_INVALID_PARAMETER;
                return setState(pin, state);
            }
            break;
        case KSPROPERTY_CONNECTION_DATAFORMAT:
            if (get) {
                KIRQL old;
                NTSTATUS status;
                KeAcquireSpinLock(&pin->Lock, &old);
                status = value(r, pin->Format, pin->Format->FormatSize);
                KeReleaseSpinLock(&pin->Lock, old);
                return status;
            }
            if (put) {
                PKSDATAFORMAT f = r->Output, copy;
                NTSTATUS status;
                KIRQL old;
                if (r->OutputLength < sizeof(KSDATAFORMAT) ||
                    f->FormatSize < sizeof(KSDATAFORMAT) || f->FormatSize > r->OutputLength)
                    return STATUS_INVALID_BUFFER_SIZE;
                copy = WhAlloc(NonPagedPool, f->FormatSize);
                if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
                WhCopy(copy, f, f->FormatSize);
                WhWaitForSingleObject(&pin->FormatGate, Executive, KernelMode, FALSE, NULL);
                status = pin->Port->Kind == PC_PORT_WAVEPCI ?
                    ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->SetFormat(pin->Stream, copy) :
                    pin->Port->Kind == PC_PORT_MIDI ?
                    ((PMINIPORTMIDISTREAM)pin->Stream)->lpVtbl->SetFormat(pin->Stream, copy) :
                    pin->Port->Kind == PC_PORT_WAVERT ?
                    ((PMINIPORTWAVERTSTREAM)pin->Stream)->lpVtbl->SetFormat(pin->Stream, copy) :
                    ((PMINIPORTWAVECYCLICSTREAM)pin->Stream)->lpVtbl->SetFormat(pin->Stream, copy);
                if (NT_SUCCESS(status)) {
                    KeAcquireSpinLock(&pin->Lock, &old);
                    f = pin->Format;
                    pin->Format = copy;
                    KeReleaseSpinLock(&pin->Lock, old);
                    copy = f;
                }
                KeSetEvent(&pin->FormatGate, IO_NO_INCREMENT, FALSE);
                WhFree(copy);
                return status;
            }
            break;
        case KSPROPERTY_CONNECTION_ALLOCATORFRAMING:
            if (get) {
                KSALLOCATOR_FRAMING f;
                WhZero(&f, sizeof(f));
                f.PoolType = NonPagedPool;
                f.Frames = 8;
                f.FrameSize = PAGE_SIZE;
                f.FileAlignment = FILE_LONG_ALIGNMENT;
                if (pin->Port->Kind == PC_PORT_WAVEPCI)
                    ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->GetAllocatorFraming(pin->Stream, &f);
                return value(r, &f, sizeof(f));
            }
            break;
        }
        return STATUS_NOT_FOUND;
    }
    if (PcGuidEqual(set, &KSPROPSETID_Audio) && r->Property->Id == KSPROPERTY_AUDIO_POSITION &&
        !(r->Property->Flags & KSPROPERTY_TYPE_TOPOLOGY)) {
        KSAUDIO_POSITION position;
        if (put) return STATUS_SUCCESS;
        if (pin->Port->Kind == PC_PORT_WAVEPCI) {
            ULONGLONG p = 0;
            ((PMINIPORTWAVEPCISTREAM)pin->Stream)->lpVtbl->GetPosition(pin->Stream, &p);
            position.PlayOffset = p;
        } else position.PlayOffset = pin->Played;
        position.WriteOffset = pin->Queued;
        return value(r, &position, sizeof(position));
    }
    if (PcGuidEqual(set, &propStream) && !(r->Property->Flags & KSPROPERTY_TYPE_TOPOLOGY) &&
        (r->Property->Id == KSPROPERTY_STREAM_ALLOCATOR || r->Property->Id == KSPROPERTY_STREAM_MASTERCLOCK)) {
        HANDLE *slot = r->Property->Id == KSPROPERTY_STREAM_ALLOCATOR ? &pin->Allocator : &pin->MasterClock;
        if (get) return value(r, slot, sizeof(HANDLE));
        if (put) {
            if (r->OutputLength < sizeof(HANDLE)) return STATUS_BUFFER_TOO_SMALL;
            *slot = *(HANDLE *)r->Output;
            return STATUS_SUCCESS;
        }
    }
    return automation(pin->Port, pin, r);
}

static NTSTATUS propertyIoctl(PIRP irp, PIO_STACK_LOCATION s, ULONG type, PVOID object)
{
    ULONG in = s->Parameters.DeviceIoControl.InputBufferLength, out = s->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID userIn = s->Parameters.DeviceIoControl.Type3InputBuffer, userOut = irp->UserBuffer;
    PUCHAR buffer;
    PC_REQUEST r;
    NTSTATUS status;
    if (in < sizeof(KSPROPERTY) || in > 0x10000 || out > 0x100000 || !userRange(irp, userIn, in) ||
        (out && !userRange(irp, userOut, out))) return STATUS_INVALID_PARAMETER;
    buffer = WhAlloc(NonPagedPool, ((in + 7) & ~7UL) + out);
    if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(buffer, userIn, in);
    if (out) WhCopy(buffer + ((in + 7) & ~7UL), userOut, out);
    r.Irp = irp;
    r.Property = (PKSPROPERTY)buffer;
    r.InputLength = in;
    r.Output = buffer + ((in + 7) & ~7UL);
    r.OutputLength = out;
    r.Information = 0;
    if (type == PC_OBJ_FILTER) status = filterProperty(((PC_FILTER *)object)->Port, &r);
    else if (type == PC_OBJ_PIN) status = pinProperty(object, &r);
#ifndef WK_PCLIB
    else if (type == PC_OBJ_MIXCLIENT) status = PcMixProperty(object, r.Property, r.Output, r.OutputLength, &r.Information);
#endif
    else if (type == PC_OBJ_CLOCK) status = PcClockProperty(object, irp, r.Property, r.Output, r.OutputLength, &r.Information);
    else status = PcAllocatorProperty(object, irp, r.Property, r.Output, r.OutputLength, &r.Information);
    if (NT_SUCCESS(status) && out && r.Information) WhCopy(userOut, r.Output, r.Information < out ? r.Information : out);
    if (!NT_SUCCESS(status) && status != STATUS_BUFFER_OVERFLOW) r.Information = 0;
    WhFree(buffer);
    irp->IoStatus.Information = r.Information;
    return status;
}

NTSTATUS PcObjectIoctl(PIRP irp, PFILE_OBJECT file)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    ULONG type = *(PULONG)file->FsContext;
    PC_PIN *pin = type == PC_OBJ_PIN ? file->FsContext : NULL;
    NTSTATUS status;
#ifndef WK_PCLIB
    if (type == PC_OBJ_MIXCLIENT && s->Parameters.DeviceIoControl.IoControlCode != IOCTL_KS_PROPERTY) {
        status = s->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_WRITE_STREAM ?
            PcMixWrite(file->FsContext, irp, s) : STATUS_INVALID_DEVICE_REQUEST;
        if (status == STATUS_PENDING) return status;
        irp->IoStatus.Status = status;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }
#endif
    if (pin && !pinBeginCall(pin)) {
        irp->IoStatus.Status = STATUS_DEVICE_REMOVED;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_DEVICE_REMOVED;
    }
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_KS_PROPERTY:
        status = propertyIoctl(irp, s, type, file->FsContext);
        break;
    case IOCTL_KS_WRITE_STREAM: case IOCTL_KS_READ_STREAM:
        if (type != PC_OBJ_PIN) { status = STATUS_INVALID_DEVICE_REQUEST; break; }
        status = streamIo(file->FsContext, irp, s, (BOOLEAN)(s->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_WRITE_STREAM));
        if (status == STATUS_PENDING) {
            pinEndCall(pin);
            return status;
        }
        irp->IoStatus.Information = 0;
        break;
    case IOCTL_KS_RESET_STATE:
        if (type == PC_OBJ_PIN) cancelPackets(file->FsContext, STATUS_CANCELLED);
        status = STATUS_SUCCESS;
        irp->IoStatus.Information = 0;
        break;
    case IOCTL_KS_ENABLE_EVENT:
        status = PcEnableEvent(irp, s, type, file->FsContext);
        irp->IoStatus.Information = 0;
        break;
    case IOCTL_KS_DISABLE_EVENT:
        status = PcDisableEvent(irp, s);
        irp->IoStatus.Information = 0;
        break;
    case IOCTL_KS_METHOD: {
        ULONG in = s->Parameters.DeviceIoControl.InputBufferLength, out = s->Parameters.DeviceIoControl.OutputBufferLength;
        ULONG_PTR information = 0;
        if (type != PC_OBJ_ALLOCATOR || in < sizeof(KSMETHOD) || irp->RequestorMode != KernelMode) status = STATUS_NOT_FOUND;
        else status = PcAllocatorMethod(file, irp, s->Parameters.DeviceIoControl.Type3InputBuffer, irp->UserBuffer, out, &information);
        irp->IoStatus.Information = information;
        break;
    }
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        irp->IoStatus.Information = 0;
        break;
    }
    if (pin) pinEndCall(pin);
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}
