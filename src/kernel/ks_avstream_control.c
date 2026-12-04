/* Standard controls for AVStream objects (design record 0050, section 3.2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

static const GUID pinSet = { STATIC_KSPROPSETID_Pin };
static const GUID topologySet = { STATIC_KSPROPSETID_Topology };
static const GUID connectionSet = { STATIC_KSPROPSETID_Connection };
static const GUID clockSet = { STATIC_KSPROPSETID_Clock };
static const GUID streamSet = { STATIC_KSPROPSETID_Stream };
static const GUID wildcard = {0};
static const KSIDENTIFIER standardInterface = { { STATIC_KSINTERFACESETID_Standard, KSINTERFACE_STANDARD_STREAMING, 0 } };
static const KSIDENTIFIER standardMedium = { { STATIC_KSMEDIUMSETID_Standard, KSMEDIUM_TYPE_ANYINSTANCE, 0 } };

static BOOLEAN matchGuid(const GUID *a, const GUID *b)
{
    return WkAvsGuid(a, b) || WkAvsGuid(a, &wildcard) || WkAvsGuid(b, &wildcard);
}

static BOOLEAN matchRange(const KSDATARANGE *a, const KSDATARANGE *b)
{
    return matchGuid(&a->MajorFormat, &b->MajorFormat) && matchGuid(&a->SubFormat, &b->SubFormat) &&
           matchGuid(&a->Specifier, &b->Specifier);
}

static const KSDATARANGE *nextRange(const KSPIN_DESCRIPTOR *pin, const KSDATAFORMAT *format, PULONG index)
{
    if (format->FormatSize < sizeof(*format) || format->Reserved ||
        (format->Flags & KSDATAFORMAT_ATTRIBUTES) ||
        !WkAvsArray(pin->DataRanges, pin->DataRangesCount, sizeof(PVOID), sizeof(PVOID))) return NULL;
    while (*index < pin->DataRangesCount) {
        const KSDATARANGE *range = pin->DataRanges[(*index)++];
        if (range && range->FormatSize >= sizeof(*range) &&
            !(range->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES) && matchRange(range, format)) return range;
    }
    return NULL;
}

const KSDATARANGE *WkAvsMatchFormat(const KSPIN_DESCRIPTOR *pin, const KSDATAFORMAT *format)
{
    ULONG index = 0;
    return nextRange(pin, format, &index);
}

NTSTATUS WkAvsFormat(AVS_OBJECT *object, PKSDATAFORMAT value, ULONG bytes, BOOLEAN commit)
{
    PKSPIN pin = &object->Public.Pin;
    const KSPIN_DISPATCH *d = pin->Descriptor->Dispatch;
    const KSPIN_DESCRIPTOR *descriptor = &pin->Descriptor->PinDescriptor;
    const KSDATARANGE *range;
    ULONG index = 0;
    PKSDATAFORMAT old = pin->ConnectionFormat, copy;
    NTSTATUS status = STATUS_SUCCESS;
    if (bytes < sizeof(*value) || value->FormatSize < sizeof(*value) || value->FormatSize > bytes)
        return STATUS_INVALID_BUFFER_SIZE;
    range = nextRange(descriptor, value, &index);
    if (!range) return STATUS_NO_MATCH;
    if (!commit) return STATUS_SUCCESS;
    copy = WkAvsAlloc(value->FormatSize);
    if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(copy, value, value->FormatSize);
    pin->ConnectionFormat = copy;
    if (d && d->SetDataFormat) {
        do {
            status = d->SetDataFormat(pin, old, NULL, range, NULL);
            if (status == STATUS_PENDING) status = STATUS_INVALID_DEVICE_STATE;
            if (status != STATUS_NO_MATCH) break;
            range = nextRange(descriptor, value, &index);
        } while (range);
    }
    if (NT_SUCCESS(status)) WkAvsFree(old);
    else {
        pin->ConnectionFormat = old;
        WkAvsFree(copy);
    }
    return status;
}

static NTSTATUS intersect(AVS_REQUEST *request, PKSP_PIN property, const KSPIN_DESCRIPTOR_EX *pin)
{
    PIRP irp = request->Inner;
    ULONG bytes = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.InputBufferLength;
    const KSMULTIPLE_ITEM *list;
    const UCHAR *cursor;
    ULONG remaining, i, j, size, stride;
    if (bytes < sizeof(*property) + sizeof(*list)) return STATUS_INVALID_BUFFER_SIZE;
    list = (const KSMULTIPLE_ITEM *)(property + 1);
    if (list->Size < sizeof(*list) || list->Size > bytes - sizeof(*property))
        return STATUS_INVALID_BUFFER_SIZE;
    cursor = (const UCHAR *)(list + 1);
    remaining = list->Size - sizeof(*list);
    /* Validate every range before an intersection callback can see any of them. */
    for (i = 0; i < list->Count; ++i) {
        const KSDATARANGE *r = (const KSDATARANGE *)cursor;
        if (remaining < sizeof(*r)) return STATUS_INVALID_BUFFER_SIZE;
        size = r->FormatSize;
        if (size < sizeof(*r) || size > remaining || (r->Flags & KSDATARANGE_ATTRIBUTES))
            return STATUS_INVALID_BUFFER_SIZE;
        stride = i + 1 == list->Count ? size : (size + 7) & ~7UL;
        if (stride > remaining) return STATUS_INVALID_BUFFER_SIZE;
        cursor += stride;
        remaining -= stride;
    }
    if (remaining > 7 || !WkAvsArray(pin->PinDescriptor.DataRanges, pin->PinDescriptor.DataRangesCount,
                                    sizeof(PVOID), sizeof(PVOID))) return STATUS_INVALID_BUFFER_SIZE;
    cursor = (const UCHAR *)(list + 1);
    for (i = 0; i < list->Count; ++i) {
        PKSDATARANGE in = (PKSDATARANGE)cursor;
        for (j = 0; j < pin->PinDescriptor.DataRangesCount; ++j) {
            PKSDATARANGE candidate = pin->PinDescriptor.DataRanges[j];
            NTSTATUS status;
            if (!candidate || candidate->FormatSize < sizeof(*candidate))
                return STATUS_INVALID_PARAMETER;
            if (!matchRange(in, candidate) || (candidate->Flags & KSDATARANGE_REQUIRED_ATTRIBUTES)) continue;
            if (pin->IntersectHandler) {
                ULONG used = 0;
                PKSDATAFORMAT format = request->Output;
                status = pin->IntersectHandler(&request->Object->Public.Filter, irp, property, in, candidate, request->OutLength,
                                               format, &used);
                if (status == STATUS_NO_MATCH) continue;
                if (status == STATUS_PENDING) return STATUS_INVALID_DEVICE_STATE;
                if (NT_SUCCESS(status) && (!format || used < sizeof(*format) ||
                    used > request->OutLength || format->FormatSize < sizeof(*format) ||
                    format->FormatSize > used || !matchRange(in, format) ||
                    !WkAvsMatchFormat(&pin->PinDescriptor, format))) return STATUS_INVALID_BUFFER_SIZE;
                irp->IoStatus.Information = used;
                return status;
            } else {
                KSDATAFORMAT format;
                if (candidate->FormatSize != sizeof(format)) continue;
                format = *candidate;
                if (WkAvsGuid(&format.MajorFormat, &wildcard)) format.MajorFormat = in->MajorFormat;
                if (WkAvsGuid(&format.SubFormat, &wildcard)) format.SubFormat = in->SubFormat;
                if (WkAvsGuid(&format.Specifier, &wildcard)) format.Specifier = in->Specifier;
                return WkAvsCopyResult(irp, request->Output, &format, sizeof(format));
            }
        }
        cursor += (in->FormatSize + 7) & ~7UL;
    }
    return STATUS_NO_MATCH;
}

BOOLEAN WkAvsGlobalPinQuery(PKSIDENTIFIER id)
{
    return id->Id == KSPROPERTY_PIN_GLOBALCINSTANCES && WkAvsGuid(&id->Set, &pinSet);
}

static NTSTATUS pinProperty(AVS_REQUEST *request, PKSPROPERTY property)
{
    PIRP irp = request->Inner;
    AVS_OBJECT *filter = request->Object;
    const KSFILTER_DESCRIPTOR *desc = filter->Public.Filter.Descriptor;
    const KSPIN_DESCRIPTOR_EX *pin;
    KSPIN_DESCRIPTOR basic;
    KSPROPERTY requestId;
    PKSP_PIN selector = (PKSP_PIN)property;
    ULONG id = property->Id, value;
    ULONG input = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.InputBufferLength;
    if (id == KSPROPERTY_PIN_CTYPES)
        return WkAvsCopyResult(irp, request->Output, &desc->PinDescriptorsCount, sizeof(ULONG));
    if (input < sizeof(*selector) || selector->Reserved) return STATUS_INVALID_PARAMETER;
    pin = WkAvsPinDescriptor(filter, selector->PinId);
    if (!pin) return STATUS_INVALID_PARAMETER;
    switch (id) {
    case KSPROPERTY_PIN_CINSTANCES:
    case KSPROPERTY_PIN_GLOBALCINSTANCES:
    {
        KSPIN_CINSTANCES counts;
        AVS_OBJECT *instance;
        counts.PossibleCount = pin->InstancesPossible;
        counts.CurrentCount = 0;
        if (id == KSPROPERTY_PIN_CINSTANCES)
            counts.CurrentCount = KsFilterGetChildPinCount(&filter->Public.Filter, selector->PinId);
        else {
            for (instance = KsGetFirstChild(filter->Parent); instance; instance = KsGetNextSibling(instance))
                counts.CurrentCount += KsFilterGetChildPinCount(&instance->Public.Filter, selector->PinId);
        }
        return WkAvsCopyResult(irp, request->Output, &counts, sizeof(counts));
    }
    case KSPROPERTY_PIN_NECESSARYINSTANCES:
        value = pin->InstancesNecessary;
        return WkAvsCopyResult(irp, request->Output, &value, sizeof(value));
    case KSPROPERTY_PIN_PROPOSEDATAFORMAT:
    {
        PKSDATAFORMAT f = request->Output;
        if (request->OutLength < sizeof(*f) || f->FormatSize < sizeof(*f) ||
            f->FormatSize > request->OutLength) return STATUS_INVALID_BUFFER_SIZE;
        return WkAvsMatchFormat(&pin->PinDescriptor, f) ? STATUS_SUCCESS : STATUS_NO_MATCH;
    }
    case KSPROPERTY_PIN_DATAINTERSECTION:
        return intersect(request, selector, pin);
    case KSPROPERTY_PIN_NAME:
        return WkAvsCopyResult(irp, request->Output, pin->PinDescriptor.Name, sizeof(GUID));
    case KSPROPERTY_PIN_PHYSICALCONNECTION:
        return STATUS_NOT_FOUND;
    case KSPROPERTY_PIN_INTERFACES:
        if (!pin->PinDescriptor.InterfacesCount) return KsHandleSizedListQuery(irp, 1, sizeof(standardInterface), &standardInterface);
        break;
    case KSPROPERTY_PIN_MEDIUMS:
        if (!pin->PinDescriptor.MediumsCount) return KsHandleSizedListQuery(irp, 1, sizeof(standardMedium), &standardMedium);
        break;
    }
    /* Preserve the legacy property helper's packing and size rules. It
     * expects an ordinary descriptor array and a pin index into that array. */
    basic = pin->PinDescriptor;
    requestId = *property;
    if (id == KSPROPERTY_PIN_CONSTRAINEDDATARANGES) {
        requestId.Id = KSPROPERTY_PIN_DATARANGES;
        basic.DataRanges = basic.ConstrainedDataRanges;
        basic.DataRangesCount = basic.ConstrainedDataRangesCount;
    }
    {
        KSP_PIN one = *selector;
        NTSTATUS status;
        one.Property = requestId;
        one.PinId = 0;
        status = KsPinPropertyHandler(irp, &one.Property, request->Output, 1, &basic);
        if (status == STATUS_BUFFER_TOO_SMALL && requestId.Id == KSPROPERTY_PIN_DATARANGES) {
            PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
            /* The range list does not fit. Query the legacy helper for the
             * full packed size without writing any part of the list. */
            stack->Parameters.DeviceIoControl.OutputBufferLength = 0;
            status = KsPinPropertyHandler(irp, &one.Property, NULL, 1, &basic);
            stack->Parameters.DeviceIoControl.OutputBufferLength = request->OutLength;
        }
        return status;
    }
}

static NTSTATUS topologyProperty(AVS_REQUEST *request, PKSPROPERTY property)
{
    AVS_OBJECT *filter = request->Object;
    const KSFILTER_DESCRIPTOR *d = filter->Public.Filter.Descriptor;
    KSTOPOLOGY topology;
    NTSTATUS status;
    ULONG i;
    GUID *nodes = NULL;
    RtlZeroMemory(&topology, sizeof(topology));
    topology.Categories = d->Categories;
    topology.CategoriesCount = d->CategoriesCount;
    topology.TopologyConnections = d->Connections;
    topology.TopologyConnectionsCount = d->ConnectionsCount;
    if (property->Id == KSPROPERTY_TOPOLOGY_NAME) {
        PKSP_NODE selector = (PKSP_NODE)property;
        const KSNODE_DESCRIPTOR *node;
        if (IoGetCurrentIrpStackLocation(request->Inner)->Parameters.DeviceIoControl.InputBufferLength <
            sizeof(*selector) || selector->Reserved) return STATUS_INVALID_PARAMETER;
        node = WkAvsNodeDescriptor(filter, selector->NodeId);
        return node ? WkAvsCopyResult(request->Inner, request->Output, node->Name, sizeof(GUID)) :
                      STATUS_INVALID_PARAMETER;
    }
    if (property->Id == KSPROPERTY_TOPOLOGY_NODES && d->NodeDescriptorsCount) {
        nodes = WkAvsAlloc(d->NodeDescriptorsCount * sizeof(*nodes));
        if (!nodes) return STATUS_INSUFFICIENT_RESOURCES;
        for (i = 0; i < d->NodeDescriptorsCount; ++i) {
            const KSNODE_DESCRIPTOR *node = WkAvsNodeDescriptor(filter, i);
            if (!node || !node->Type) { WkAvsFree(nodes); return STATUS_INVALID_PARAMETER; }
            nodes[i] = *node->Type;
        }
        topology.TopologyNodes = nodes;
        topology.TopologyNodesCount = d->NodeDescriptorsCount;
    }
    status = KsTopologyPropertyHandler(request->Inner, property, request->Output, &topology);
    WkAvsFree(nodes);
    return status;
}

static NTSTATUS connectionProperty(AVS_REQUEST *request, PKSPROPERTY p)
{
    AVS_OBJECT *object = request->Object;
    PKSPIN pin = &object->Public.Pin;
    const KSPIN_DISPATCH *d = pin->Descriptor->Dispatch;
    PIRP irp = request->Inner;
    PVOID out = request->Output;
    BOOLEAN get = p->Flags == KSPROPERTY_TYPE_GET;
    switch (p->Id) {
    case KSPROPERTY_CONNECTION_STATE:
        if (get) return WkAvsCopyResult(irp, out, &pin->ClientState, sizeof(KSSTATE));
        if (request->OutLength >= sizeof(KSSTATE)) {
            KSSTATE next = *(KSSTATE *)out, previous = pin->DeviceState;
            KSSTATE minimum = pin->Descriptor->Flags & KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY ?
                              KSSTATE_RUN : KSSTATE_PAUSE;
            NTSTATUS status;
            if ((ULONG)next > KSSTATE_RUN) return STATUS_INVALID_PARAMETER;
            if (next == previous) return STATUS_SUCCESS;
            WkAvsDrainProcessing(object);
            status = d && d->SetDeviceState ? d->SetDeviceState(pin, next, previous) : STATUS_SUCCESS;
            if (status == STATUS_PENDING) return STATUS_INVALID_DEVICE_STATE;
            if (NT_SUCCESS(status)) {
                pin->DeviceState = pin->ClientState = next;
                WkAvsClockState(object, next);
                if (next == KSSTATE_STOP) WkAvsCancelStream(object);
                else if (next >= minimum && previous < minimum) WkAvsTriggerPin(object);
            }
            return status;
        }
        return STATUS_BUFFER_TOO_SMALL;
    case KSPROPERTY_CONNECTION_PRIORITY:
        if (get) return WkAvsCopyResult(irp, out, &pin->ConnectionPriority, sizeof(KSPRIORITY));
        if (request->OutLength < sizeof(KSPRIORITY)) return STATUS_BUFFER_TOO_SMALL;
        pin->ConnectionPriority = *(KSPRIORITY *)out;
        return STATUS_SUCCESS;
    case KSPROPERTY_CONNECTION_DATAFORMAT:
        if (get) return WkAvsCopyResult(irp, out, pin->ConnectionFormat, pin->ConnectionFormat->FormatSize);
        if (pin->Descriptor->Flags & KSPIN_FLAG_FIXED_FORMAT) return STATUS_INVALID_DEVICE_REQUEST;
        if (pin->DeviceState != KSSTATE_STOP) return STATUS_INVALID_DEVICE_STATE;
        return WkAvsFormat(object, out, request->OutLength, TRUE);
    case KSPROPERTY_CONNECTION_PROPOSEDATAFORMAT:
        return WkAvsFormat(object, out, request->OutLength, FALSE);
    case KSPROPERTY_CONNECTION_ALLOCATORFRAMING_EX:
        return WkAvsGetFraming(request);
    }
    return STATUS_NOT_FOUND;
}

static ULONG standardFlags(AVS_OBJECT *object, PKSPROPERTY p)
{
    ULONG flags = 0;
    if (object->Type == AvsFilter) {
        if (WkAvsGuid(&p->Set, &pinSet) && p->Id <= KSPROPERTY_PIN_PROPOSEDATAFORMAT)
            flags = p->Id == KSPROPERTY_PIN_PROPOSEDATAFORMAT ? KSPROPERTY_TYPE_SET : KSPROPERTY_TYPE_GET;
        else if (WkAvsGuid(&p->Set, &topologySet) && p->Id <= KSPROPERTY_TOPOLOGY_NAME)
            flags = KSPROPERTY_TYPE_GET;
    } else if (object->Type == AvsPin && WkAvsGuid(&p->Set, &connectionSet)) {
        switch (p->Id) {
        case KSPROPERTY_CONNECTION_STATE:
        case KSPROPERTY_CONNECTION_PRIORITY:
        case KSPROPERTY_CONNECTION_DATAFORMAT:
            flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET;
            break;
        case KSPROPERTY_CONNECTION_PROPOSEDATAFORMAT: flags = KSPROPERTY_TYPE_SET; break;
        case KSPROPERTY_CONNECTION_ALLOCATORFRAMING_EX:
            if (object->Public.Pin.Descriptor->AllocatorFraming) flags = KSPROPERTY_TYPE_GET;
            break;
        }
    } else if (object->Type == AvsPin && WkAvsGuid(&p->Set, &streamSet) && p->Id == KSPROPERTY_STREAM_MASTERCLOCK)
        flags = KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET;
    else if (object->Type == AvsClock && WkAvsGuid(&p->Set, &clockSet) && p->Id <= KSPROPERTY_CLOCK_FUNCTIONTABLE)
        flags = KSPROPERTY_TYPE_GET;
    return flags;
}

NTSTATUS WkAvsStandard(AVS_REQUEST *request, PKSIDENTIFIER p)
{
    ULONG flags = standardFlags(request->Object, p);
    if (!flags) return STATUS_NOT_FOUND;
    if (p->Flags == KSPROPERTY_TYPE_SETSUPPORT) return STATUS_SUCCESS;
    if (p->Flags == KSPROPERTY_TYPE_BASICSUPPORT) {
        flags |= KSPROPERTY_TYPE_BASICSUPPORT;
        return WkAvsCopyResult(request->Inner, request->Output, &flags, sizeof(flags));
    }
    if (!(p->Flags & flags)) return STATUS_NOT_SUPPORTED;
    if (WkAvsGuid(&p->Set, &pinSet)) return pinProperty(request, p);
    if (WkAvsGuid(&p->Set, &topologySet)) return topologyProperty(request, p);
    if (WkAvsGuid(&p->Set, &connectionSet)) return connectionProperty(request, p);
    if (WkAvsGuid(&p->Set, &streamSet)) return WkAvsMasterClock(request, (BOOLEAN)(p->Flags == KSPROPERTY_TYPE_GET));
    return WkAvsClockProperty(request, p->Id);
}

NTSTATUS WkAvsReset(AVS_REQUEST *request)
{
    PKSPIN pin;
    KSRESET reset;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(request->Inner);
    if (request->Object->Type != AvsPin) return STATUS_INVALID_DEVICE_REQUEST;
    if (stack->Parameters.DeviceIoControl.InputBufferLength < sizeof(reset))
        return STATUS_INVALID_BUFFER_SIZE;
    reset = *(KSRESET *)request->Input;
    if (reset != KSRESET_BEGIN && reset != KSRESET_END) return STATUS_INVALID_PARAMETER;
    pin = &request->Object->Public.Pin;
    if (pin->ResetState != reset) {
        WkAvsDrainProcessing(request->Object);
        pin->ResetState = reset;
        if (pin->Descriptor->Dispatch && pin->Descriptor->Dispatch->Reset)
            pin->Descriptor->Dispatch->Reset(pin);
        if (reset == KSRESET_BEGIN) {
            WkAvsClockState(request->Object, pin->DeviceState);
            WkAvsCancelStream(request->Object);
        } else WkAvsTriggerPin(request->Object);
    }
    return STATUS_SUCCESS;
}
