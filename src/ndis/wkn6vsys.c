/* Route D, native Vista NDIS, design record 0089, section 5.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6_VSYS_TEST
#include <ntddk.h>
#define NDIS_MINIPORT_DRIVER 1
#define NDIS60_MINIPORT_DRIVER 1
#define NDIS60_MINIPORT 1
#include <ndis.h>
#endif
#include "wkn6sys.h"
#include "wkn6vista.h"

#ifndef WKN6_VSYS_TEST
/* The WDK 7.1 Vista headers expose the native rev-1 prefixes. The pure
 * structures also carry the tails read from the later vendor image. */
C_ASSERT(WKN6_SIZE_CHARACTERISTICS_1 == NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_1);
C_ASSERT(WKN6_SIZE_GENERAL_1 == NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_1);
C_ASSERT(offsetof(WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES, PowerManagementCapabilities) ==
    offsetof(NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES, PowerManagementCapabilities));
#endif

static unsigned nativeLevel;
static volatile LONG reportedLevel;
static NDIS_HANDLE registration;

VOID WkN6SysReadSetup(void)
{
    UNICODE_STRING keyName, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG returned;
    struct { KEY_VALUE_PARTIAL_INFORMATION Info; ULONG Tail; } buffer;
    const ULONG header = (ULONG)offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data);
    WKN6_U32 type = 0, length = 0, value = 0;
    unsigned notes;
    int found = 0;

    RtlInitUnicodeString(&keyName, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST");
    RtlInitUnicodeString(&valueName, L"NdisMaxLevel");
    InitializeObjectAttributes(&attributes, &keyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        if (ZwQueryValueKey(key, &valueName, KeyValuePartialInformation, &buffer,
            sizeof(buffer), &returned) == STATUS_SUCCESS &&
            returned >= header && returned <= sizeof(buffer)) {
            found = 1;
            type = buffer.Info.Type;
            length = buffer.Info.DataLength;
            if (length == sizeof(value) && returned - header >= sizeof(value))
                RtlCopyMemory(&value, buffer.Info.Data, sizeof(value));
        }
        ZwClose(key);
    }
    InterlockedExchange(&reportedLevel, (LONG)WkN6ReportedLevel(found, type, length, value, &notes));
}

static UINT NTAPI vistaGetVersion(void)
{
    /* WDK 7.1 allows NdisGetVersion through DISPATCH_LEVEL. Registry
     * access is confined to PASSIVE_LEVEL, as on Route C. */
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) WkN6SysReadSetup();
    return WkN6GetVersion((unsigned)reportedLevel);
}

static NDIS_STATUS NTAPI vistaRegister(PDRIVER_OBJECT object, PUNICODE_STRING path,
    NDIS_HANDLE context, PNDIS_MINIPORT_DRIVER_CHARACTERISTICS chars, PNDIS_HANDLE handle)
{
    const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *input =
        (const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *)chars;
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS lower;
    NDIS_STATUS status;

    /* Admission uses native NDIS and the vendor's record. NdisMaxLevel
     * sets the NdisGetVersion answer only. */
    if (!nativeLevel || registration) return (NDIS_STATUS)WKN6_STATUS_FAILURE;
    if (!WkN6VistaAdopt(input, nativeLevel)) {
        status = (NDIS_STATUS)WkN6VistaDowngrade(input, &lower, nativeLevel);
        if (status != NDIS_STATUS_SUCCESS) return status;
        /* NDIS registers the handlers from this record in the same call. */
        chars = (PNDIS_MINIPORT_DRIVER_CHARACTERISTICS)&lower;
    }
    status = NdisMRegisterMiniportDriver(object, path, context, chars, handle);
    if (status == NDIS_STATUS_SUCCESS) registration = *handle;
    return status;
}

/* Native NDIS deregisters synchronously at PASSIVE_LEVEL. Observe vendor
 * deregistration during failed entry or native unload so the loader can
 * withdraw a leftover registration before releasing the image. */
static VOID NTAPI vistaDeregister(NDIS_HANDLE handle)
{
    NdisMDeregisterMiniportDriver(handle);
    if (registration == handle) registration = NULL;
}

static NDIS_STATUS NTAPI vistaSetAttributes(NDIS_HANDLE handle,
    PNDIS_MINIPORT_ADAPTER_ATTRIBUTES attributes)
{
    const WKN6_OBJECT_HEADER *header = (const WKN6_OBJECT_HEADER *)attributes;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES lower;
    WKN6_STATUS status;

    if (header && header->Type == WKN6_OBJECT_ADAPTER_GENERAL &&
        header->Revision == 2 && nativeLevel < WKN6_LEVEL_620) {
        status = WkN6VistaConvertGeneralAttributes(
            (const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *)attributes, &lower);
        if (status != WKN6_STATUS_SUCCESS) return (NDIS_STATUS)status;
        attributes = (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&lower;
    }
    return NdisMSetMiniportAttributes(handle, attributes);
}

WKN6_STATUS WkN6SysStart(PDEVICE_OBJECT workDevice)
{
    UINT version = NdisGetVersion();

    (void)workDevice;
    nativeLevel = WkN6VistaNativeLevel(version >> 16, version & 0xffffU);
    if (!nativeLevel) return WKN6_STATUS_NOT_SUPPORTED;
    WkN6SysReadSetup();
    return WKN6_STATUS_SUCCESS;
}

int WkN6SysStop(void)
{
    if (registration) vistaDeregister(registration);
    nativeLevel = 0;
    return 1;
}

/* Route D gives no entries back: the native NDIS 6 owns the driver object's entries. */
VOID WkN6SysSetRetiredEntries(PDRIVER_DISPATCH const *dispatch, PDRIVER_ADD_DEVICE addDevice)
{
    (void)dispatch;
    (void)addDevice;
}

VOID WkN6SysDriverEntryComplete(PDRIVER_OBJECT object, NTSTATUS status)
{
    (void)object;
    if (!NT_SUCCESS(status) && registration) vistaDeregister(registration);
}

const WKPB_ENTRY WkN6Exports[] = {
    { "NdisMRegisterMiniportDriver", (PVOID)vistaRegister },
    { "NdisMDeregisterMiniportDriver", (PVOID)vistaDeregister },
    { "NdisMSetMiniportAttributes", (PVOID)vistaSetAttributes },
    { "NdisGetVersion", (PVOID)vistaGetVersion },
};
const unsigned long WkN6ExportsCount = sizeof(WkN6Exports) / sizeof(WkN6Exports[0]);

static int vistaNameEqual(const char *name, const char *expected, int foldCase)
{
    if (!name) return 0;
    while (*name) {
        char ch = *name++;
        if (foldCase && ch >= 'A' && ch <= 'Z') ch = (char)(ch + ('a' - 'A'));
        if (ch != *expected++) return 0;
    }
    return !*expected;
}

static PVOID vistaResolveImport(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    const WKPB_RESOLVER *native = context;
    unsigned long i;

    if (!name || !vistaNameEqual(module, "ndis.sys", 1)) return NULL;
    for (i = 0; i < WkN6ExportsCount; ++i)
        if (vistaNameEqual(name, WkN6Exports[i].Name, 0)) return WkN6Exports[i].Address;
    /* The pure/core code currently supplies none of the gated export
     * contracts over native handles. Report such imports as unresolved. */
    if (WkN6VistaNeedsName(name) > nativeLevel || !native) return NULL;
    for (i = 0; i < native->Count; ++i)
        if (vistaNameEqual(name, native->Table[i].Name, 0)) return native->Table[i].Address;
    return native->Callback ? native->Callback(native->Context, module, name, ordinal) : NULL;
}

int WkN6SysSelectResolver(const char *const *names, unsigned count,
    const WKPB_RESOLVER *native, WKPB_RESOLVER *resolver)
{
    unsigned i;

    for (i = 0; i < count; ++i) {
        if (vistaNameEqual(names[i], "NdisMRegisterMiniportDriver", 0)) {
            resolver->Module = NULL;
            resolver->Table = NULL;
            resolver->Count = 0;
            resolver->Callback = vistaResolveImport;
            resolver->Context = (PVOID)native;
            return 1;
        }
    }
    return 0;
}
