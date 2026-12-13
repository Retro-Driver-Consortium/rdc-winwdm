/* CONFIGMG tree snapshots for XP legacy bus queries.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPBUSQUERY_H
#define WINWDM_WDXPBUSQUERY_H

#include "wdxpcmbus.h"

typedef struct {
    UCHAR Pci[32];
    BOOLEAN Isa;
} WK_BUS_SNAPSHOT;

/* XP's hardware tree holds its PCI entry from firmware detection before
 * any driver starts. A CONFIGMG snapshot taken before the PCI bus is
 * enumerated has no PCI node, so the caller may supply a configuration
 * read of bus zero to stand in for that detection. */
typedef BOOLEAN (*WK_XP_PCI_ROOT)(VOID);

static BOOLEAN WkXpBusPrefix(const char *id, const char *prefix)
{
    while (*prefix) {
        char c = *id++;
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (c != *prefix++) return FALSE;
    }
    return !*prefix;
}

static int WkXpBusHex(const char *p)
{
    unsigned i, value = 0;
    for (i = 0; i < 2; ++i, ++p) {
        unsigned char c = *p;
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'A' && c <= 'F') c = (unsigned char)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') c = (unsigned char)(c - 'a' + 10);
        else return -1;
        value = (value << 4) | c;
    }
    return (int)value;
}

static VOID recordBus(unsigned long node, const char *id, PVOID context)
{
    WK_BUS_SNAPSHOT *buses = context;
    const char *instance;
    int bus, device, function;
    (void)node;
    if (WkXpBusPrefix(id, "ROOT\\*PNP0A00\\") || WkXpBusPrefix(id, "ISAPNP\\*PNP0A00\\"))
        buses->Isa = TRUE;
    else if (WkXpBusPrefix(id, "ROOT\\*PNP0A03\\"))
        buses->Pci[0] |= 1;
    else if (WkXpBusPrefix(id, "PCI\\")) {
        instance = id + 4;
        while (*instance && *instance != '\\') ++instance;
        if (*instance++ != '\\' || !WkXpBusPrefix(instance, "BUS_")) return;
        bus = WkXpBusHex(instance + 4);
        if (bus < 0 || !WkXpBusPrefix(instance + 6, "&DEV_")) return;
        device = WkXpBusHex(instance + 11);
        if (device < 0 || device > 31 || !WkXpBusPrefix(instance + 13, "&FUNC_")) return;
        function = WkXpBusHex(instance + 19);
        if (function < 0 || function > 7 || instance[21]) return;
        buses->Pci[bus / 8] |= (UCHAR)(1u << (bus % 8));
    }
}

static NTSTATUS callBus(PIO_QUERY_DEVICE_ROUTINE callout, PVOID context, INTERFACE_TYPE type, ULONG number)
{
    static const WCHAR identifierName[] = { 'I','d','e','n','t','i','f','i','e','r' };
    struct {
        ULONG TitleIndex, Type, DataOffset, DataLength, NameLength;
        WCHAR Name[sizeof(identifierName) / sizeof(WCHAR)];
        WCHAR Data[4];
    } value;
    PKEY_VALUE_FULL_INFORMATION info[IoQueryDeviceMaxData];
    UNICODE_STRING path;
    ULONG i;
    WCHAR empty = 0;

    /* The source is CONFIGMG. There is no native NT registry pathname or
     * firmware component/configuration value associated with this bus. */
    path.Buffer = &empty;
    path.Length = 0;
    path.MaximumLength = sizeof(empty);
    value.TitleIndex = 0;
    value.Type = REG_SZ;
    value.DataOffset = (ULONG)((PUCHAR)value.Data - (PUCHAR)&value);
    value.DataLength = sizeof(value.Data);
    value.NameLength = sizeof(identifierName);
    for (i = 0; i < sizeof(identifierName) / sizeof(WCHAR); ++i) value.Name[i] = identifierName[i];
    value.Data[0] = type == PCIBus ? 'P' : 'I';
    value.Data[1] = type == PCIBus ? 'C' : 'S';
    value.Data[2] = type == PCIBus ? 'I' : 'A';
    value.Data[3] = 0;
    for (i = 0; i < IoQueryDeviceMaxData; ++i) info[i] = NULL;
    info[IoQueryDeviceIdentifier] = (PKEY_VALUE_FULL_INFORMATION)&value;
    /* XP SP3 ntoskrnl RVA ec13d passes six zeroes for the absent
     * controller and peripheral fields in a bus-only callback. */
    return callout(context, &path, type, number, info, ArcSystem, 0, NULL, ArcSystem, 0, NULL);
}

/* XP DDK ntddk.h PIO_QUERY_DEVICE_ROUTINE is cdecl, while the exported
 * entry is NTAPI. Integer selectors are bus-relative, not scan ordinals. */
static NTSTATUS WkXpQueryBuses(WK_XP_CM_SOURCE source, WK_XP_PCI_ROOT pciRoot, INTERFACE_TYPE *type,
    PULONG number, PCONFIGURATION_TYPE controller, PULONG controllerNumber, PCONFIGURATION_TYPE peripheral,
    PULONG peripheralNumber, PIO_QUERY_DEVICE_ROUTINE callout, PVOID context)
{
    WK_BUS_SNAPSHOT buses;
    ULONG i, selected = number ? *number : 0;
    NTSTATUS status;
    BOOLEAN called = FALSE;

    /* XP SP3 ntoskrnl RVAs da8e4 and 10e40c require BusType even
     * though the XP DDK declares it optional. Exhausting the outer
     * walk without a matching bus gives STATUS_OBJECT_NAME_NOT_FOUND. */
    if (!type) return STATUS_NOT_IMPLEMENTED;
    if (!callout) return STATUS_INVALID_PARAMETER;
    /* Only ControllerType enters the controller walk (RVA db345).
     * With no such selector, the other nested selectors are ignored. */
    if (controller) return STATUS_NOT_SUPPORTED;
    (void)controllerNumber;
    (void)peripheral;
    (void)peripheralNumber;
    buses.Isa = FALSE;
    for (i = 0; i < sizeof(buses.Pci); ++i) buses.Pci[i] = 0;
    if (!source) return STATUS_NOT_SUPPORTED;
    if (!source(recordBus, &buses)) return STATUS_UNSUCCESSFUL;
    if (buses.Isa && *type == Isa && (!number || selected == 0))
        return callBus(callout, context, Isa, 0);
    if (*type == PCIBus) {
        if (!(buses.Pci[0] & 1) && (!number || selected == 0) && pciRoot && pciRoot())
            buses.Pci[0] |= 1;
        for (i = 0; i < 256; ++i) {
            if ((number && i != selected) || !(buses.Pci[i / 8] & (1u << (i % 8)))) continue;
            called = TRUE;
            status = callBus(callout, context, PCIBus, i);
            if (status != STATUS_SUCCESS) return status;
        }
    }
    return called ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

#endif
