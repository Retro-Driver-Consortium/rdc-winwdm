/* AVStream automation table validation, merging and dispatch.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

typedef enum { AvsProperty, AvsMethod, AvsEvent } AVS_KIND;
typedef struct {
    const GUID *Id;
    ULONG Count;
    const UCHAR *Items;
    const VOID *Set;
} AVS_SET;
typedef struct {
    ULONG Count;
    ULONG Stride;
    const VOID *Sets;
} AVS_TABLE;

static const ULONG setSize[] = { sizeof(KSPROPERTY_SET), sizeof(KSMETHOD_SET), sizeof(KSEVENT_SET) };
static const ULONG itemSize[] = { sizeof(KSPROPERTY_ITEM), sizeof(KSMETHOD_ITEM), sizeof(KSEVENT_ITEM) };
static const GUID nullGuid = {0};

static AVS_TABLE tableView(const KSAUTOMATION_TABLE *table, AVS_KIND kind)
{
    AVS_TABLE view = {0};
    if (table) switch (kind) {
    case AvsProperty:
        view.Count = table->PropertySetsCount;
        view.Stride = table->PropertyItemSize;
        view.Sets = table->PropertySets;
        break;
    case AvsMethod:
        view.Count = table->MethodSetsCount;
        view.Stride = table->MethodItemSize;
        view.Sets = table->MethodSets;
        break;
    case AvsEvent:
        view.Count = table->EventSetsCount;
        view.Stride = table->EventItemSize;
        view.Sets = table->EventSets;
        break;
    }
    return view;
}

static AVS_SET getSet(const AVS_TABLE *table, AVS_KIND kind, ULONG index)
{
    AVS_SET view;
    switch (kind) {
    case AvsProperty:
    {
        const KSPROPERTY_SET *p = (const KSPROPERTY_SET *)table->Sets + index;
        view.Id = p->Set;
        view.Count = p->PropertiesCount;
        view.Items = (const UCHAR *)p->PropertyItem;
        view.Set = p;
        break;
    }
    case AvsMethod:
    {
        const KSMETHOD_SET *p = (const KSMETHOD_SET *)table->Sets + index;
        view.Id = p->Set;
        view.Count = p->MethodsCount;
        view.Items = (const UCHAR *)p->MethodItem;
        view.Set = p;
        break;
    }
    default:
    {
        const KSEVENT_SET *p = (const KSEVENT_SET *)table->Sets + index;
        view.Id = p->Set;
        view.Count = p->EventsCount;
        view.Items = (const UCHAR *)p->EventItem;
        view.Set = p;
        break;
    }
    }
    return view;
}

static VOID attachItems(PVOID set, AVS_KIND kind, ULONG count, PVOID items)
{
    switch (kind) {
    case AvsProperty:
        ((PKSPROPERTY_SET)set)->PropertiesCount = count;
        ((PKSPROPERTY_SET)set)->PropertyItem = items;
        break;
    case AvsMethod:
        ((PKSMETHOD_SET)set)->MethodsCount = count;
        ((PKSMETHOD_SET)set)->MethodItem = items;
        break;
    case AvsEvent:
        ((PKSEVENT_SET)set)->EventsCount = count;
        ((PKSEVENT_SET)set)->EventItem = items;
        break;
    }
}

static BOOLEAN validTable(const AVS_TABLE *table, AVS_KIND kind, PULONG items)
{
    ULONG i;
    *items = 0;
    if (!WkAvsArray(table->Sets, table->Count, setSize[kind], setSize[kind])) return FALSE;
    for (i = 0; i < table->Count; ++i) {
        AVS_SET set = getSet(table, kind, i);
        if (!set.Id || !WkAvsArray(set.Items, set.Count, table->Stride, itemSize[kind]) ||
            set.Count > AVS_MAX_BUFFER - *items) return FALSE;
        *items += set.Count;
    }
    return TRUE;
}

static const VOID *findItem(const AVS_SET *set, ULONG stride, ULONG id)
{
    ULONG i;
    for (i = 0; i < set->Count; ++i) {
        const UCHAR *item = set->Items + i * stride;
        if (*(const ULONG *)item == id) return item;
    }
    return NULL;
}

static BOOLEAN findSet(const AVS_TABLE *table, AVS_KIND kind, const GUID *id, AVS_SET *out)
{
    ULONG i;
    for (i = 0; i < table->Count; ++i) {
        *out = getSet(table, kind, i);
        if (WkAvsGuid(out->Id, id)) return TRUE;
    }
    return FALSE;
}

static VOID putTable(KSAUTOMATION_TABLE *table, AVS_KIND kind, const AVS_TABLE *part)
{
    switch (kind) {
    case AvsProperty:
        table->PropertySetsCount = part->Count;
        table->PropertyItemSize = part->Stride;
        table->PropertySets = part->Sets;
        break;
    case AvsMethod:
        table->MethodSetsCount = part->Count;
        table->MethodItemSize = part->Stride;
        table->MethodSets = part->Sets;
        break;
    case AvsEvent:
        table->EventSetsCount = part->Count;
        table->EventItemSize = part->Stride;
        table->EventSets = part->Sets;
        break;
    }
}

static VOID setGuid(PVOID set, AVS_KIND kind, const GUID *id)
{
    switch (kind) {
    case AvsProperty: ((PKSPROPERTY_SET)set)->Set = id; break;
    case AvsMethod: ((PKSMETHOD_SET)set)->Set = id; break;
    case AvsEvent: ((PKSEVENT_SET)set)->Set = id; break;
    }
}

static VOID mergeKind(AVS_KIND kind, AVS_TABLE *out, const AVS_TABLE *a, const AVS_TABLE *b,
                      GUID *guids, UCHAR *items)
{
    ULONG source, i, j, n;
    const AVS_TABLE *inputs[2];
    inputs[0] = a;
    inputs[1] = b;
    for (source = 0; source < 2; ++source) {
        const AVS_TABLE *table = inputs[source];
        for (i = 0; i < table->Count; ++i) {
            AVS_SET set = getSet(table, kind, i), existing;
            PVOID target;
            AVS_SET run;
            if (findSet(out, kind, set.Id, &existing)) continue;
            target = (UCHAR *)out->Sets + out->Count++ * setSize[kind];
            RtlCopyMemory(target, set.Set, setSize[kind]);
            /* A previous merge may have allocated the GUID in its own table. */
            *guids = *set.Id;
            setGuid(target, kind, guids++);
            run.Count = 0;
            run.Items = items;
            /* A's item wins even if B uses a different item stride. */
            for (n = source; n < 2; ++n) {
                const AVS_TABLE *input = inputs[n];
                ULONG k;
                for (k = n == source ? i : 0; k < input->Count; ++k) {
                    AVS_SET entry = getSet(input, kind, k);
                    if (!WkAvsGuid(entry.Id, set.Id)) continue;
                    for (j = 0; j < entry.Count; ++j) {
                        const UCHAR *item = entry.Items + j * input->Stride;
                        if (findItem(&run, out->Stride, *(const ULONG *)item)) continue;
                        RtlCopyMemory(items, item, input->Stride);
                        items += out->Stride;
                        ++run.Count;
                    }
                }
            }
            attachItems(target, kind, run.Count, (PVOID)run.Items);
        }
    }
}

NTSTATUS NTAPI KsMergeAutomationTables(PKSAUTOMATION_TABLE *result, PKSAUTOMATION_TABLE a,
                                       PKSAUTOMATION_TABLE b, KSOBJECT_BAG bag)
{
    AVS_TABLE av[3], bv[3], out[3];
    ULONG kind, sizes[3], offsets[3], setBytes[3], bytes = (sizeof(KSAUTOMATION_TABLE) + 7) & ~7UL;
    KSAUTOMATION_TABLE *table;
    NTSTATUS status;
    if (!a && !b) return STATUS_SUCCESS;
    if (!result) return STATUS_INVALID_PARAMETER;
    for (kind = 0; kind < 3; ++kind) {
        ULONG ai, bi, sets;
        av[kind] = tableView(a, kind);
        bv[kind] = tableView(b, kind);
        if (!validTable(&av[kind], kind, &ai) || !validTable(&bv[kind], kind, &bi))
            return STATUS_INVALID_PARAMETER;
        out[kind].Stride = av[kind].Stride > bv[kind].Stride ? av[kind].Stride : bv[kind].Stride;
        sets = av[kind].Count + bv[kind].Count;
        setBytes[kind] = (sets * setSize[kind] + 7) & ~7UL;
        offsets[kind] = setBytes[kind] + sets * sizeof(GUID);
        if (offsets[kind] > AVS_MAX_BUFFER - bytes ||
            (out[kind].Stride && ai + bi > (AVS_MAX_BUFFER - bytes - offsets[kind]) / out[kind].Stride))
            return STATUS_INTEGER_OVERFLOW;
        sizes[kind] = offsets[kind] + (((ai + bi) * out[kind].Stride + 7) & ~7UL);
        bytes += sizes[kind];
    }
    table = WkAvsAlloc(bytes);
    if (!table) return STATUS_INSUFFICIENT_RESOURCES;
    bytes = (sizeof(*table) + 7) & ~7UL;
    for (kind = 0; kind < 3; ++kind) {
        out[kind].Count = 0;
        out[kind].Sets = (PUCHAR)table + bytes;
        mergeKind(kind, &out[kind], &av[kind], &bv[kind],
                  (GUID *)((PUCHAR)table + bytes + setBytes[kind]), (PUCHAR)table + bytes + offsets[kind]);
        putTable(table, kind, &out[kind]);
        bytes += sizes[kind];
    }
    status = bag ? KsAddItemToObjectBag(bag, table, NULL) : STATUS_SUCCESS;
    if (NT_SUCCESS(status)) {
        *result = table;
        if (bag && a) KsRemoveItemFromObjectBag(bag, a, TRUE);
        if (bag && b && b != a) KsRemoveItemFromObjectBag(bag, b, TRUE);
    } else WkAvsFree(table);
    return status;
}

NTSTATUS WkAvsReserve(PIRP irp, PVOID buffer, ULONG bytes)
{
    ULONG length = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.OutputBufferLength;
    if (!length && bytes) {
        irp->IoStatus.Information = bytes;
        return STATUS_BUFFER_OVERFLOW;
    }
    if (length < bytes) return STATUS_BUFFER_TOO_SMALL;
    if (bytes && !buffer) return STATUS_INVALID_USER_BUFFER;
    irp->IoStatus.Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS WkAvsCopyResult(PIRP irp, PVOID buffer, const VOID *value, ULONG bytes)
{
    NTSTATUS status;
    if (!value && bytes) return STATUS_NOT_FOUND;
    status = WkAvsReserve(irp, buffer, bytes);
    if (NT_SUCCESS(status) && bytes) RtlCopyMemory(buffer, value, bytes);
    return status;
}

/* As XP SP3: a zero-length buffer gets the list's size in Information, a
 * ULONG buffer gets the size as its value, a header-only buffer gets the
 * header, and a longer buffer short of the list gets the header written
 * before STATUS_BUFFER_TOO_SMALL. The NULL, missing-buffer and overflow
 * refusals are this library's guards; XP SP3 has none. */
NTSTATUS NTAPI KsHandleSizedListQuery(PIRP irp, ULONG count, ULONG size, const VOID *items)
{
    PKSMULTIPLE_ITEM output;
    ULONG available, bytes;
    if (!irp || (count && size && !items)) return STATUS_INVALID_PARAMETER;
    if (size && count > (MAXULONG - sizeof(*output)) / size) return STATUS_INTEGER_OVERFLOW;
    bytes = sizeof(*output) + count * size;
    available = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.OutputBufferLength;
    if (!available) {
        irp->IoStatus.Information = bytes;
        return STATUS_BUFFER_OVERFLOW;
    }
    output = irp->AssociatedIrp.SystemBuffer;
    if (!output) return STATUS_INVALID_USER_BUFFER;
    if (available == sizeof(ULONG)) {
        *(PULONG)output = bytes;
        irp->IoStatus.Information = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    if (available < sizeof(*output)) return STATUS_BUFFER_TOO_SMALL;
    output->Size = bytes;
    output->Count = count;
    if (available < bytes) {
        if (available != sizeof(*output)) return STATUS_BUFFER_TOO_SMALL;
        irp->IoStatus.Information = sizeof(*output);
        return STATUS_SUCCESS;
    }
    if (bytes > sizeof(*output)) RtlCopyMemory(output + 1, items, bytes - sizeof(*output));
    irp->IoStatus.Information = bytes;
    return STATUS_SUCCESS;
}

ULONG NTAPI KsGetNodeIdFromIrp(PIRP irp)
{
    PIO_STACK_LOCATION stack;
    const KSP_NODE *node;
    if (!irp) return MAXULONG;
    stack = IoGetCurrentIrpStackLocation(irp);
    if (stack->MajorFunction != IRP_MJ_DEVICE_CONTROL ||
        stack->Parameters.DeviceIoControl.InputBufferLength < sizeof(*node)) return MAXULONG;
    node = stack->Parameters.DeviceIoControl.Type3InputBuffer;
    if (!node || !(node->Property.Flags & KSPROPERTY_TYPE_TOPOLOGY) || node->Reserved) return MAXULONG;
    return node->NodeId;
}

static NTSTATUS basicProperty(AVS_REQUEST *request, const KSPROPERTY_ITEM *item)
{
    KSPROPERTY_DESCRIPTION desc;
    const ULONG minimum = sizeof(desc.AccessFlags);
    RtlZeroMemory(&desc, sizeof(desc));
    /* The supported flag and handler occupy the same union. Reading the
     * flag alone ignores the upper bytes of an aligned handler address. */
    desc.AccessFlags = KSPROPERTY_TYPE_BASICSUPPORT |
                       (item->GetPropertyHandler ? KSPROPERTY_TYPE_GET : 0) |
                       (item->SetPropertyHandler ? KSPROPERTY_TYPE_SET : 0);
    desc.DescriptionSize = sizeof(desc);
    if (item->Values && item->Values->PropTypeSet.Set.Data1) desc.PropTypeSet = item->Values->PropTypeSet;
    return WkAvsCopyResult(request->Inner, request->Output, &desc,
                           request->OutLength >= sizeof(desc) ? sizeof(desc) : minimum);
}

static NTSTATUS callItem(AVS_REQUEST *req, PKSIDENTIFIER id, AVS_KIND kind,
                         const AVS_SET *set, const VOID *entry, ULONG input)
{
    PIRP irp = req->Inner;
    ULONG op = id->Flags & ~KSPROPERTY_TYPE_TOPOLOGY;
    PFNKSHANDLER handler = NULL;
    if (!entry) return STATUS_NOT_FOUND;
    irp->Tail.Overlay.DriverContext[0] = (PVOID)set->Set;
    irp->Tail.Overlay.DriverContext[3] = (PVOID)entry;
    if (kind == AvsProperty) {
        const KSPROPERTY_ITEM *item = entry;
        if (input < item->MinProperty) return STATUS_INVALID_BUFFER_SIZE;
        if (op == KSPROPERTY_TYPE_BASICSUPPORT) {
            handler = item->SupportHandler;
            if (!handler) return basicProperty(req, item);
        } else if (op == KSPROPERTY_TYPE_GET || op == KSPROPERTY_TYPE_SET) {
            if (req->OutLength < item->MinData) {
                if (op == KSPROPERTY_TYPE_SET) return STATUS_BUFFER_TOO_SMALL;
                return WkAvsReserve(irp, req->Output, item->MinData);
            }
            handler = op == KSPROPERTY_TYPE_GET ? item->GetPropertyHandler : item->SetPropertyHandler;
            if ((ULONG_PTR)handler <= 1) handler = NULL;
        } else return STATUS_INVALID_PARAMETER;
    } else if (kind == AvsMethod) {
        const KSMETHOD_ITEM *item = entry;
        if (input < item->MinMethod) return STATUS_INVALID_BUFFER_SIZE;
        irp->Tail.Overlay.DriverContext[2] = (PVOID)(ULONG_PTR)item->Flags;
        if (op == KSMETHOD_TYPE_BASICSUPPORT) {
            ULONG flags = KSMETHOD_TYPE_SEND | KSMETHOD_TYPE_BASICSUPPORT;
            handler = item->SupportHandler;
            if (!handler) return WkAvsCopyResult(irp, req->Output, &flags, sizeof(flags));
        } else if (op == KSMETHOD_TYPE_SEND) {
            if (req->OutLength < item->MinData) return STATUS_BUFFER_TOO_SMALL;
            handler = item->MethodHandler;
        } else return STATUS_INVALID_PARAMETER;
    } else {
        return WkAvsEventControl(req, IOCTL_KS_ENABLE_EVENT, id, set->Set, entry);
    }
    return handler ? handler(irp, (PKSIDENTIFIER)id, req->Output) : STATUS_NOT_SUPPORTED;
}

static NTSTATUS setList(AVS_REQUEST *request, const AVS_TABLE *table, AVS_KIND kind)
{
    ULONG i;
    NTSTATUS status = WkAvsReserve(request->Inner, request->Output, table->Count * sizeof(GUID));
    if (NT_SUCCESS(status))
        for (i = 0; i < table->Count; ++i) ((GUID *)request->Output)[i] = *getSet(table, kind, i).Id;
    return status;
}

NTSTATUS WkAvsAutomation(AVS_REQUEST *request)
{
    PIRP irp = request->Inner;
    AVS_OBJECT *object = request->Object, *filter = object->Filter;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG code = stack->Parameters.DeviceIoControl.IoControlCode;
    ULONG input = stack->Parameters.DeviceIoControl.InputBufferLength, num, op;
    const KSAUTOMATION_TABLE *table = NULL;
    AVS_KIND kind;
    AVS_TABLE view;
    AVS_SET set;
    PKSIDENTIFIER id = request->Input;
    const VOID *item = NULL;
    NTSTATUS status = STATUS_NOT_FOUND;
    BOOLEAN found, global;
    if (code == IOCTL_KS_DISABLE_EVENT) return WkAvsEventControl(request, code, id, NULL, NULL);
    if (code == IOCTL_KS_RESET_STATE) {
        NTSTATUS reset;
        WkAvsLockControl(&filter->Control);
        reset = WkAvsReset(request);
        WkAvsUnlockControl(&filter->Control);
        return reset;
    }
    if (code == IOCTL_KS_PROPERTY) kind = AvsProperty;
    else if (code == IOCTL_KS_METHOD) kind = AvsMethod;
    else if (code == IOCTL_KS_ENABLE_EVENT) kind = AvsEvent;
    else return STATUS_INVALID_DEVICE_REQUEST;
    if (input < sizeof(*id)) return STATUS_INVALID_BUFFER_SIZE;
    if (object->Type == AvsAllocator && kind == AvsMethod) return WkAvsAllocatorMethod(request, id);
    if (object->Type == AvsClock && kind == AvsEvent) return WkAvsClockEvent(request, id);
    op = id->Flags & ~KSPROPERTY_TYPE_TOPOLOGY;
    if (op != KSPROPERTY_TYPE_SETSUPPORT && op != KSPROPERTY_TYPE_BASICSUPPORT &&
        !(kind == AvsProperty && (op == KSPROPERTY_TYPE_GET || op == KSPROPERTY_TYPE_SET)) &&
        !(kind == AvsMethod && op == KSMETHOD_TYPE_SEND) &&
        !(kind == AvsEvent && (op == KSEVENT_TYPE_ENABLE || op == KSEVENT_TYPE_ONESHOT ||
                             op == KSEVENT_TYPE_ENABLEBUFFERED || op == KSEVENT_TYPE_QUERYBUFFER)))
        return STATUS_INVALID_PARAMETER;
    global = kind == AvsProperty && object->Type == AvsFilter && WkAvsGlobalPinQuery(id);
    if (global) WkAvsLockControl(&object->Device->Control);
    WkAvsLockControl(&filter->Control);
    if (id->Flags & KSPROPERTY_TYPE_TOPOLOGY) {
        const KSNODE_DESCRIPTOR *node = WkAvsNodeDescriptor(filter, KsGetNodeIdFromIrp(irp));
        if (!node) { status = STATUS_INVALID_PARAMETER; goto unlock; }
        table = node->AutomationTable;
    } else if (object->Type == AvsPin) table = object->Public.Pin.Descriptor->AutomationTable;
    else if (object->Type == AvsFilter) table = filter->Public.Filter.Descriptor->AutomationTable;
    view = tableView(table, kind);
    if (!validTable(&view, kind, &num)) { status = STATUS_INVALID_PARAMETER; goto unlock; }
    if (op == KSPROPERTY_TYPE_SETSUPPORT && WkAvsGuid(&id->Set, &nullGuid)) {
        status = setList(request, &view, kind);
        goto unlock;
    }
    found = findSet(&view, kind, &id->Set, &set);
    if (found && op == KSPROPERTY_TYPE_SETSUPPORT) {
        status = STATUS_SUCCESS;
        goto unlock;
    }
    if (found) item = findItem(&set, view.Stride, id->Id);
    if (item) {
        WkAvsUnlockControl(&filter->Control);
        if (global) WkAvsUnlockControl(&object->Device->Control);
        return callItem(request, id, kind, &set, item, input);
    }
    if (kind == AvsProperty && !(id->Flags & KSPROPERTY_TYPE_TOPOLOGY))
        status = WkAvsStandard(request, id);
unlock:
    WkAvsUnlockControl(&filter->Control);
    if (global) WkAvsUnlockControl(&object->Device->Control);
    return status;
}
