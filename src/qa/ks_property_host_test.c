/* Host test of kernel/ks_property.c: KsPinPropertyHandler and
 * KsTopologyPropertyHandler pack the caller's system buffer, check every
 * length and count before writing, and put the data ranges on eight-byte
 * boundaries. The test supplies the IRP and its stack location.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ntddk.h"
#include "ks.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

NTSTATUS NTAPI KsPinPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output,
                                    ULONG count, const KSPIN_DESCRIPTOR *pins);
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output,
                                         const KSTOPOLOGY *topology);

static IRP irp;
static IO_STACK_LOCATION stack;
static ULONG out[64];

static void setup(ULONG input, ULONG capacity)
{
    memset(&irp, 0, sizeof(irp));
    memset(&stack, 0, sizeof(stack));
    stack.Parameters.DeviceIoControl.InputBufferLength = input;
    stack.Parameters.DeviceIoControl.OutputBufferLength = capacity;
    irp.Tail.Overlay.CurrentStackLocation = &stack;
}

static void pin(ULONG id, ULONG flags, ULONG pinId, KSP_PIN *p)
{
    memset(p, 0, sizeof(*p));
    p->Property.Id = id;
    p->Property.Flags = flags;
    p->PinId = pinId;
}

static const GUID catGuid = { 0x11111111UL, 0x2222, 0x3333,
                              { 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB } };
static const GUID setGuid = { 0x0CDEE000UL, 0x1111, 0x2222, { 1, 2, 3, 4, 5, 6, 7, 8 } };

static const WCHAR *expectedPath;
static const WCHAR nameValue[] = L"Local name";
static unsigned keyOpens, keyCloses, allocations;
static NTSTATUS missingKey = STATUS_OBJECT_NAME_NOT_FOUND;
static NTSTATUS queryStatus, fetchStatus;
static ULONG valueType = REG_SZ;
static ULONG valueLength = sizeof(nameValue);
static LONG reportedLengthDelta;
static ULONG dataLengthOverride;
static BOOLEAN failAllocation;

static SIZE_T wideBytes(const WCHAR *value)
{
    const WCHAR *end = value;
    while (*end) ++end;
    return (const UCHAR *)end - (const UCHAR *)value;
}

void RtlInitUnicodeString(PUNICODE_STRING name, const WCHAR *value)
{
    name->Buffer = (PWSTR)value;
    name->Length = (USHORT)wideBytes(value);
    name->MaximumLength = name->Length + sizeof(WCHAR);
}

PVOID ExAllocatePool(POOL_TYPE type, SIZE_T bytes)
{
    CHECK(type == PagedPool);
    if (failAllocation) return NULL;
    PVOID value = malloc(bytes);
    if (value) ++allocations;
    return value;
}

VOID ExFreePool(PVOID value)
{
    --allocations;
    free(value);
}

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK mask, OBJECT_ATTRIBUTES *attrs)
{
    size_t size;
    if (!expectedPath) return missingKey;
    size = wideBytes(expectedPath);
    CHECK(mask == KEY_QUERY_VALUE && attrs->ObjectName->Length == size);
    CHECK(memcmp(attrs->ObjectName->Buffer, expectedPath, size) == 0);
    *key = &keyOpens;
    ++keyOpens;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS type,
                         PVOID data, ULONG bytes, PULONG result)
{
    KEY_VALUE_PARTIAL_INFORMATION *value = data;
    CHECK(key == &keyOpens && type == KeyValuePartialInformation);
    CHECK(name->Length == 4 * sizeof(WCHAR) && !memcmp(name->Buffer, L"Name", name->Length));
    const ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    if (!NT_SUCCESS(queryStatus)) return queryStatus;
    *result = header + valueLength;
    if (!data || bytes < header) return STATUS_BUFFER_TOO_SMALL;
    if (bytes < *result) return STATUS_BUFFER_OVERFLOW;
    if (!NT_SUCCESS(fetchStatus)) return fetchStatus;
    value->Type = valueType;
    value->DataLength = dataLengthOverride ? dataLengthOverride : valueLength;
    memcpy(value->Data, nameValue, valueLength);
    *result += reportedLengthDelta;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    CHECK(key == &keyOpens);
    ++keyCloses;
    return STATUS_SUCCESS;
}

static unsigned char rangeA[96];
static unsigned char rangeB[96];

int main(void)
{
    KSPIN_DESCRIPTOR pins[2];
    KSPIN_INTERFACE ifaces[2];
    KSPIN_MEDIUM mediums[1];
    PKSDATARANGE ranges[2];
    KSTOPOLOGY topology;
    GUID categories[2];
    GUID nodes[1];
    KSTOPOLOGY_CONNECTION connections[1];
    KSP_PIN p;
    KSP_NODE node = {0};
    ULONG *words = out;
    unsigned char *bytes = (unsigned char *)out;
    KSMULTIPLE_ITEM *list;
    KSDATARANGE *range;

    /* The DDK Reserved slot overlays the constrained-range members. */
    _Static_assert(FIELD_OFFSET(KSPIN_DESCRIPTOR, Reserved) ==
                   FIELD_OFFSET(KSPIN_DESCRIPTOR, ConstrainedDataRangesCount), "pin descriptor union");
    _Static_assert(_Generic(pins[0].ConstrainedDataRanges, PKSDATARANGE *: 1, default: 0),
                   "constrained range pointer type");
    memset(pins, 0, sizeof(pins));
    memset(ifaces, 0, sizeof(ifaces));
    memset(mediums, 0, sizeof(mediums));
    memset(rangeA, 0, sizeof(rangeA));
    memset(rangeB, 0, sizeof(rangeB));

    /* --- the pin handler: the argument checks */
    CHECK(KsPinPropertyHandler(NULL, NULL, NULL, 0, NULL) == STATUS_INVALID_PARAMETER);
    setup(0, 0);
    CHECK(KsPinPropertyHandler(&irp, NULL, NULL, 0, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(irp.IoStatus.Information == 0);
    setup(sizeof(KSPROPERTY) - 1, 64);
    pin(KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, 0, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 1, pins) == STATUS_INVALID_BUFFER_SIZE);
    setup(sizeof(KSP_PIN), 64);
    pin(KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_SET, 0, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 1, pins) == STATUS_NOT_SUPPORTED);

    /* --- KSPROPERTY_PIN_CTYPES: the count, for a buffer of any size */
    setup(sizeof(KSPROPERTY), sizeof(ULONG));
    pin(KSPROPERTY_PIN_CTYPES, KSPROPERTY_TYPE_GET, 99, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(words[0] == 2);
    CHECK(irp.IoStatus.Information == sizeof(ULONG));
    setup(sizeof(KSPROPERTY), 0);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_BUFFER_OVERFLOW);
    CHECK(irp.IoStatus.Information == sizeof(ULONG));
    setup(sizeof(KSPROPERTY), 0);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, NULL, 2, pins) == STATUS_BUFFER_OVERFLOW);
    setup(sizeof(KSPROPERTY), sizeof(ULONG) - 1);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_BUFFER_TOO_SMALL);
    CHECK(irp.IoStatus.Information == 0);
    setup(sizeof(KSPROPERTY), sizeof(ULONG));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, NULL, 2, pins) == STATUS_INVALID_PARAMETER);

    /* --- a pin property: the pin must be one the driver offers */
    setup(sizeof(KSP_PIN), 64);
    pin(KSPROPERTY_PIN_DATAFLOW, KSPROPERTY_TYPE_GET, 2, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_INVALID_PARAMETER);
    pin(KSPROPERTY_PIN_DATAFLOW, KSPROPERTY_TYPE_GET, 0, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, NULL) == STATUS_INVALID_PARAMETER);

    /* --- the single-value properties */
    pins[0].DataFlow = KSPIN_DATAFLOW_IN;
    pins[0].Communication = KSPIN_COMMUNICATION_BOTH;
    pins[1].DataFlow = KSPIN_DATAFLOW_OUT;
    pins[0].Category = &catGuid;
    setup(sizeof(KSP_PIN), sizeof(ULONG));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(words[0] == KSPIN_DATAFLOW_IN && irp.IoStatus.Information == sizeof(ULONG));
    pin(KSPROPERTY_PIN_DATAFLOW, KSPROPERTY_TYPE_GET, 1, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(words[0] == KSPIN_DATAFLOW_OUT);
    pin(KSPROPERTY_PIN_COMMUNICATION, KSPROPERTY_TYPE_GET, 0, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(words[0] == KSPIN_COMMUNICATION_BOTH);
    pin(KSPROPERTY_PIN_CATEGORY, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSP_PIN), sizeof(GUID));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(irp.IoStatus.Information == sizeof(GUID));
    CHECK(memcmp(out, &catGuid, sizeof(GUID)) == 0);
    pin(KSPROPERTY_PIN_CATEGORY, KSPROPERTY_TYPE_GET, 1, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_NOT_FOUND);
    CHECK(irp.IoStatus.Information == 0);

    /* --- KSPROPERTY_PIN_INTERFACES and MEDIUMS: a KSMULTIPLE_ITEM table */
    ifaces[0].Id = 1;
    ifaces[1].Id = 2;
    ifaces[1].Set = setGuid;
    pins[0].Interfaces = ifaces;
    pins[0].InterfacesCount = 2;
    setup(sizeof(KSP_PIN), (ULONG)(sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(KSPIN_INTERFACE)));
    pin(KSPROPERTY_PIN_INTERFACES, KSPROPERTY_TYPE_GET, 0, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    list = (KSMULTIPLE_ITEM *)out;
    CHECK(list->Size == irp.IoStatus.Information);
    CHECK(list->Size == sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(KSPIN_INTERFACE));
    CHECK(list->Count == 2);
    CHECK(((KSPIN_INTERFACE *)(list + 1))[0].Id == 1);
    CHECK(((KSPIN_INTERFACE *)(list + 1))[1].Id == 2);
    CHECK(memcmp(&((KSPIN_INTERFACE *)(list + 1))[1].Set, &setGuid, sizeof(GUID)) == 0);
    setup(sizeof(KSP_PIN), (ULONG)(sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(KSPIN_INTERFACE)) - 1);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_BUFFER_TOO_SMALL);
    CHECK(irp.IoStatus.Information == 0);
    setup(sizeof(KSP_PIN), 0);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_BUFFER_OVERFLOW);
    CHECK(irp.IoStatus.Information == sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(KSPIN_INTERFACE));

    mediums[0].Id = 7;
    pins[0].Mediums = mediums;
    pins[0].MediumsCount = 1;
    pin(KSPROPERTY_PIN_MEDIUMS, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSP_PIN), (ULONG)(sizeof(KSMULTIPLE_ITEM) + sizeof(KSPIN_MEDIUM)));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    list = (KSMULTIPLE_ITEM *)out;
    CHECK(list->Count == 1 && list->Size == sizeof(KSMULTIPLE_ITEM) + sizeof(KSPIN_MEDIUM));
    CHECK(((KSPIN_MEDIUM *)(list + 1))[0].Id == 7);

    /* An empty table is the header alone. */
    pins[0].MediumsCount = 0;
    setup(sizeof(KSP_PIN), (ULONG)sizeof(KSMULTIPLE_ITEM));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(list->Size == sizeof(KSMULTIPLE_ITEM) && list->Count == 0);

    /* A count whose table cannot be sized is refused before anything is written. */
    pins[0].InterfacesCount = 0x10000000UL;
    pin(KSPROPERTY_PIN_INTERFACES, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSP_PIN), 64);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_INTEGER_OVERFLOW);
    pins[0].InterfacesCount = 2;

    /* --- KSPROPERTY_PIN_DATARANGES: eight-byte boundaries */
    range = (KSDATARANGE *)rangeA;
    range->FormatSize = sizeof(KSDATARANGE);
    range->SampleSize = 4;
    range->MajorFormat = setGuid;
    range = (KSDATARANGE *)rangeB;
    range->FormatSize = sizeof(KSDATARANGE) + 2;    /* a two-byte private tail */
    range->SampleSize = 8;
    rangeB[sizeof(KSDATARANGE)] = 0x5A;
    rangeB[sizeof(KSDATARANGE) + 1] = 0x5B;
    ranges[0] = (PKSDATARANGE)rangeA;
    ranges[1] = (PKSDATARANGE)rangeB;
    pins[0].DataRanges = ranges;
    pins[0].DataRangesCount = 2;
    setup(sizeof(KSP_PIN), (ULONG)(sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE) + 72));
    memset(out, 0xCC, sizeof(out));
    pin(KSPROPERTY_PIN_DATARANGES, KSPROPERTY_TYPE_GET, 0, &p);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    list = (KSMULTIPLE_ITEM *)out;
    CHECK(list->Count == 2);
    CHECK(list->Size == sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE) + 72);
    CHECK(list->Size == irp.IoStatus.Information);
    range = (KSDATARANGE *)(list + 1);
    CHECK(range->FormatSize == sizeof(KSDATARANGE) && range->SampleSize == 4);
    CHECK(memcmp(&range->MajorFormat, &setGuid, sizeof(GUID)) == 0);
    range = (KSDATARANGE *)(bytes + sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE));
    CHECK(range->FormatSize == sizeof(KSDATARANGE) + 2 && range->SampleSize == 8);
    /* The 66-byte range takes a 72-byte slot: its two-byte tail is copied and
     * the rest of the slot zeroed, not left as it was. */
    CHECK(bytes[sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE) + sizeof(KSDATARANGE)] == 0x5A);
    CHECK(bytes[sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE) + sizeof(KSDATARANGE) + 1] == 0x5B);
    CHECK(bytes[sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE) + 71] == 0);
    CHECK(bytes[sizeof(KSMULTIPLE_ITEM) + sizeof(KSDATARANGE) + 72] == 0xCC);

    /* A range with attributes, and one too small for its own header, are refused. */
    ((KSDATARANGE *)rangeA)->Flags = KSDATARANGE_ATTRIBUTES;
    setup(sizeof(KSP_PIN), 128);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_NOT_SUPPORTED);
    ((KSDATARANGE *)rangeA)->Flags = 0;
    ((KSDATARANGE *)rangeA)->FormatSize = sizeof(KSDATARANGE) - 1;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_INVALID_PARAMETER);
    ((KSDATARANGE *)rangeA)->FormatSize = 0xFFFFFFF8UL;
    setup(sizeof(KSP_PIN), 8);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_INTEGER_OVERFLOW);
    ((KSDATARANGE *)rangeA)->FormatSize = sizeof(KSDATARANGE);
    pins[0].DataRangesCount = 0;
    setup(sizeof(KSP_PIN), (ULONG)sizeof(KSMULTIPLE_ITEM));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(list->Size == sizeof(KSMULTIPLE_ITEM) && list->Count == 0);

    pins[0].ConstrainedDataRanges = ranges + 1;
    pins[0].ConstrainedDataRangesCount = 1;
    pin(KSPROPERTY_PIN_CONSTRAINEDDATARANGES, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSP_PIN), sizeof(out));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(list->Count == 1 && ((PKSDATARANGE)(list + 1))->SampleSize == 8);
    pins[0].ConstrainedDataRanges = NULL;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_INVALID_PARAMETER);
    pins[0].ConstrainedDataRangesCount = 0;
    pins[0].DataRangesCount = 2;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS && list->Count == 2);

    pin(KSPROPERTY_PIN_NAME, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSP_PIN), sizeof(out));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_OBJECT_NAME_NOT_FOUND);
    missingKey = STATUS_OBJECT_PATH_NOT_FOUND;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_OBJECT_PATH_NOT_FOUND);
    missingKey = STATUS_OBJECT_NAME_NOT_FOUND;
    expectedPath = L"\\REGISTRY\\MACHINE\\SYSTEM\\CurrentControlSet\\Control\\MediaCategories\\{11111111-2222-3333-4455-66778899AABB}";
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(irp.IoStatus.Information == sizeof(nameValue) && !memcmp(out, nameValue, sizeof(nameValue)));
    setup(sizeof(KSP_PIN), 0);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, NULL, 2, pins) == STATUS_BUFFER_OVERFLOW);
    CHECK(irp.IoStatus.Information == sizeof(nameValue));
    /* A short nonzero buffer gets no size and no bytes, as XP SP3. */
    setup(sizeof(KSP_PIN), sizeof(nameValue) - 1);
    memset(out, 0xCC, sizeof(out));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_BUFFER_TOO_SMALL);
    CHECK(irp.IoStatus.Information == 0 && out[0] == 0xCCCCCCCC);
    setup(sizeof(KSP_PIN), sizeof(out));
    CHECK(KsPinPropertyHandler(&irp, &p.Property, NULL, 2, pins) == STATUS_INVALID_PARAMETER);
    failAllocation = TRUE;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = FALSE;
    queryStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_OBJECT_NAME_NOT_FOUND);
    queryStatus = STATUS_SUCCESS;
    fetchStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_OBJECT_NAME_NOT_FOUND);
    fetchStatus = STATUS_BUFFER_OVERFLOW;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_BUFFER_OVERFLOW);
    CHECK(irp.IoStatus.Information == 0);
    fetchStatus = STATUS_SUCCESS;
    memset(out, 0xCC, sizeof(out));
    valueType = 3;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_UNSUCCESSFUL);
    valueType = REG_SZ;
    reportedLengthDelta = 1;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_UNSUCCESSFUL);
    reportedLengthDelta = -(LONG)sizeof(nameValue) - 1;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_UNSUCCESSFUL);
    reportedLengthDelta = 0;
    dataLengthOverride = sizeof(nameValue) + 2;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_UNSUCCESSFUL);
    dataLengthOverride = 0;
    valueLength = sizeof(nameValue) - 1;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_UNSUCCESSFUL);
    valueLength = 0;
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_UNSUCCESSFUL);
    CHECK(out[0] == 0xCCCCCCCC && irp.IoStatus.Information == 0);
    valueLength = sizeof(nameValue) - sizeof(WCHAR);
    setup(sizeof(KSP_PIN), valueLength);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(irp.IoStatus.Information == valueLength && !memcmp(out, nameValue, valueLength));
    CHECK(bytes[valueLength] == 0xCC);
    /* An initial query can also succeed when the whole value fits. */
    valueLength = sizeof(WCHAR);
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(irp.IoStatus.Information == sizeof(WCHAR));
    valueLength = sizeof(nameValue);
    setup(sizeof(KSP_PIN), sizeof(out));
    pins[0].Name = &setGuid;
    expectedPath = L"\\REGISTRY\\MACHINE\\SYSTEM\\CurrentControlSet\\Control\\MediaCategories\\{0CDEE000-1111-2222-0102-030405060708}";
    CHECK(KsPinPropertyHandler(&irp, &p.Property, out, 2, pins) == STATUS_SUCCESS);
    CHECK(keyCloses == keyOpens && allocations == 0);

    /* --- the topology handler */
    categories[0] = catGuid;
    categories[1] = setGuid;
    nodes[0] = catGuid;
    connections[0].FromNode = 0;
    connections[0].FromNodePin = 1;
    connections[0].ToNode = 2;
    connections[0].ToNodePin = 3;
    memset(&topology, 0, sizeof(topology));
    topology.Categories = categories;
    topology.CategoriesCount = 2;
    topology.TopologyNodes = nodes;
    topology.TopologyNodesCount = 1;
    topology.TopologyConnections = connections;
    topology.TopologyConnectionsCount = 1;

    CHECK(KsTopologyPropertyHandler(NULL, NULL, NULL, NULL) == STATUS_INVALID_PARAMETER);
    setup(0, 0);
    CHECK(KsTopologyPropertyHandler(&irp, NULL, NULL, &topology) == STATUS_INVALID_PARAMETER);
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, NULL, NULL) == STATUS_INVALID_PARAMETER);
    setup(sizeof(KSPROPERTY) - 1, 64);
    pin(KSPROPERTY_TOPOLOGY_CATEGORIES, KSPROPERTY_TYPE_GET, 0, &p);
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, out, &topology) == STATUS_INVALID_BUFFER_SIZE);
    setup(sizeof(KSPROPERTY), 64);
    pin(KSPROPERTY_TOPOLOGY_CATEGORIES, KSPROPERTY_TYPE_SET, 0, &p);
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, out, &topology) == STATUS_NOT_SUPPORTED);

    pin(KSPROPERTY_TOPOLOGY_CATEGORIES, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSPROPERTY), (ULONG)(sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(GUID)));
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, out, &topology) == STATUS_SUCCESS);
    list = (KSMULTIPLE_ITEM *)out;
    CHECK(list->Count == 2 && list->Size == sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(GUID));
    CHECK(memcmp(list + 1, categories, 2 * sizeof(GUID)) == 0);
    setup(sizeof(KSPROPERTY), (ULONG)(sizeof(KSMULTIPLE_ITEM) + 2 * sizeof(GUID)) - 1);
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, out, &topology) == STATUS_BUFFER_TOO_SMALL);

    pin(KSPROPERTY_TOPOLOGY_NODES, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSPROPERTY), (ULONG)(sizeof(KSMULTIPLE_ITEM) + sizeof(GUID)));
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, out, &topology) == STATUS_SUCCESS);
    CHECK(list->Count == 1 && memcmp(list + 1, nodes, sizeof(GUID)) == 0);

    pin(KSPROPERTY_TOPOLOGY_CONNECTIONS, KSPROPERTY_TYPE_GET, 0, &p);
    setup(sizeof(KSPROPERTY), (ULONG)(sizeof(KSMULTIPLE_ITEM) + sizeof(KSTOPOLOGY_CONNECTION)));
    CHECK(KsTopologyPropertyHandler(&irp, &p.Property, out, &topology) == STATUS_SUCCESS);
    CHECK(list->Count == 1 && list->Size == sizeof(KSMULTIPLE_ITEM) + sizeof(KSTOPOLOGY_CONNECTION));
    CHECK(((KSTOPOLOGY_CONNECTION *)(list + 1))[0].ToNodePin == 3);

    node.Property.Id = KSPROPERTY_TOPOLOGY_NAME;
    node.Property.Flags = KSPROPERTY_TYPE_GET;
    setup(sizeof(KSPROPERTY), 64);
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_INVALID_BUFFER_SIZE);
    setup(sizeof(node), 64);
    node.NodeId = 1;
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_INVALID_PARAMETER);
    node.NodeId = 0;
    node.Reserved = 1;
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_INVALID_PARAMETER);
    node.Reserved = 0;
    topology.TopologyNodesNames = &setGuid;
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_SUCCESS);
    topology.TopologyNodesNames = NULL;
    expectedPath = L"\\REGISTRY\\MACHINE\\SYSTEM\\CurrentControlSet\\Control\\MediaCategories\\{11111111-2222-3333-4455-66778899AABB}";
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_SUCCESS);
    CHECK(irp.IoStatus.Information == sizeof(nameValue) && !memcmp(out, nameValue, sizeof(nameValue)));
    queryStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_OBJECT_NAME_NOT_FOUND);
    queryStatus = STATUS_SUCCESS;
    expectedPath = NULL;
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_OBJECT_NAME_NOT_FOUND);
    topology.TopologyNodes = NULL;
    CHECK(KsTopologyPropertyHandler(&irp, &node.Property, out, &topology) == STATUS_NOT_FOUND);
    CHECK(keyCloses == keyOpens && allocations == 0);

    if (failures) {
        printf("FAIL: %d of %d property checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d property checks: the pin and topology handlers pack single values, item tables and "
           "eight-byte-aligned data ranges, and refuse a short buffer, an unknown property and a count "
           "whose table cannot be sized.\n", checks);
    return 0;
}
