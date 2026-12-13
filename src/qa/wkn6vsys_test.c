/* Route D glue over fake Vista NDIS and Setup settings.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ndis/wkn6sys.h"
#include "../ndis/wkn6vista.h"

typedef unsigned UINT;
typedef WKN6_STATUS NDIS_STATUS;
typedef void *NDIS_HANDLE, **PNDIS_HANDLE;
typedef WKN6_MINIPORT_DRIVER_CHARACTERISTICS *PNDIS_MINIPORT_DRIVER_CHARACTERISTICS;
typedef void *PNDIS_MINIPORT_ADAPTER_ATTRIBUTES;
#define NDIS_STATUS_SUCCESS WKN6_STATUS_SUCCESS
#define OBJ_KERNEL_HANDLE 0x200
#define KEY_QUERY_VALUE 1
#define RtlCopyMemory memcpy

static unsigned checks, registerCalls, deregisterCalls, attributeCalls, lookups, setupReads;
static UINT nativeVersion = 0x00060000U;
static WKN6_U32 setting;
static int settingPresent;
static KIRQL irql;
static NDIS_STATUS registerStatus;
static NDIS_HANDLE live, driverHandle;
static int adapter, context, token;
static DRIVER_OBJECT driver;
static UNICODE_STRING registryPath;
static WKN6_MINIPORT_DRIVER_CHARACTERISTICS input;
static WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES general;
static WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES adapterRegistration;
static unsigned expectedRevision, expectedMinor;

#define CHECK(test) do { assert(test); ++checks; } while (0)

static UINT NdisGetVersion(void)
{
    return nativeVersion;
}

static NDIS_STATUS NdisMRegisterMiniportDriver(PDRIVER_OBJECT object, PUNICODE_STRING path,
    NDIS_HANDLE driverContext, PNDIS_MINIPORT_DRIVER_CHARACTERISTICS chars, PNDIS_HANDLE handle)
{
    ++registerCalls;
    CHECK(object == &driver && path == &registryPath && driverContext == &context);
    CHECK(handle == &driverHandle && !live);
    CHECK((chars == &input) == (expectedRevision == input.Header.Revision));
    CHECK(chars->Header.Revision == expectedRevision && chars->MinorNdisVersion == expectedMinor);
    CHECK(chars->Header.Size == (expectedRevision == 1 ? WKN6_SIZE_CHARACTERISTICS_1 :
        WKN6_SIZE_CHARACTERISTICS_2));
    CHECK(!memcmp(&chars->SetOptionsHandler, &input.SetOptionsHandler,
        WKN6_SIZE_CHARACTERISTICS_1 - offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, SetOptionsHandler)));
    if (chars != &input) CHECK(!chars->DirectOidRequestHandler && !chars->CancelDirectOidRequestHandler);
    if (registerStatus == NDIS_STATUS_SUCCESS) live = *handle = &token;
    return registerStatus;
}

static VOID NdisMDeregisterMiniportDriver(NDIS_HANDLE handle)
{
    CHECK(handle == &token && handle == live);
    live = NULL;
    ++deregisterCalls;
}

static NDIS_STATUS NdisMSetMiniportAttributes(NDIS_HANDLE handle,
    PNDIS_MINIPORT_ADAPTER_ATTRIBUTES attributes)
{
    const WKN6_OBJECT_HEADER *header = attributes;
    CHECK(handle == &adapter);
    ++attributeCalls;
    if (header->Type == WKN6_OBJECT_ADAPTER_GENERAL) {
        const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *lower = attributes;
        CHECK(lower != &general);
        CHECK(lower->Header.Revision == 1 && lower->Header.Size == WKN6_SIZE_GENERAL_1);
        CHECK(lower->MtuSize == general.MtuSize && lower->SupportedOidList == general.SupportedOidList);
        CHECK(!lower->PowerManagementCapabilities && !lower->PowerManagementCapabilitiesEx);
    } else {
        CHECK(attributes == &adapterRegistration);
    }
    return WKN6_STATUS_INVALID_DATA;
}

KIRQL KeGetCurrentIrql(void)
{
    return irql;
}

LONG InterlockedExchange(volatile LONG *target, LONG value)
{
    LONG previous = *target;
    *target = value;
    return previous;
}

VOID RtlInitUnicodeString(PUNICODE_STRING string, PCWSTR text)
{
    const WCHAR *end = text;
    while (*end) ++end;
    string->Buffer = (PWSTR)text;
    string->Length = (USHORT)((end - text) * sizeof(*text));
    string->MaximumLength = (USHORT)(string->Length + sizeof(*text));
}

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    static const WCHAR name[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    CHECK(irql == PASSIVE_LEVEL && access == KEY_QUERY_VALUE);
    CHECK(attributes->ObjectName->Length == sizeof(name) - sizeof(WCHAR));
    CHECK(!memcmp(attributes->ObjectName->Buffer, name, sizeof(name)));
    ++setupReads;
    if (!settingPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = &setting;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls,
    PVOID info, ULONG size, PULONG returned)
{
    static const WCHAR valueName[] = L"NdisMaxLevel";
    KEY_VALUE_PARTIAL_INFORMATION *value = info;
    CHECK(key == &setting && cls == KeyValuePartialInformation);
    CHECK(name->Length == sizeof(valueName) - sizeof(WCHAR));
    CHECK(!memcmp(name->Buffer, valueName, sizeof(valueName)));
    *returned = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(setting);
    CHECK(size >= *returned);
    value->Type = REG_DWORD;
    value->DataLength = sizeof(setting);
    memcpy(value->Data, &setting, sizeof(setting));
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    CHECK(key == &setting);
    return STATUS_SUCCESS;
}

#include "../ndis/wkn6vsys.c"

typedef NDIS_STATUS (NTAPI *REGISTER)(PDRIVER_OBJECT, PUNICODE_STRING, NDIS_HANDLE,
    PNDIS_MINIPORT_DRIVER_CHARACTERISTICS, PNDIS_HANDLE);
typedef VOID (NTAPI *DEREGISTER)(NDIS_HANDLE);
typedef NDIS_STATUS (NTAPI *SET_ATTRIBUTES)(NDIS_HANDLE, PNDIS_MINIPORT_ADAPTER_ATTRIBUTES);
typedef UINT (NTAPI *GET_VERSION)(void);

static PVOID nativeImport(PVOID opaque, const char *module, const char *name, unsigned ordinal)
{
    CHECK(opaque == &token && !strcmp(module, "NDIS.SYS") && ordinal == 0);
    ++lookups;
    if (!strcmp(name, "NdisMRegisterMiniportDriver")) return (PVOID)NdisMRegisterMiniportDriver;
    if (!strcmp(name, "NdisDprAcquireReadWriteLock") || !strcmp(name, "NdisDprReleaseReadWriteLock") ||
        !strcmp(name, "NdisMQueueDpc") || !strcmp(name, "NdisMRequestDpc") ||
        !strcmp(name, "NdisMQueryAdapterInstanceName") || !strcmp(name, "NdisMGetMiniportInitAttributes"))
        return &token;
    if (!strcmp(name, "NdisMGetDeviceProperty") || !strcmp(name, "NdisMDirectOidRequestComplete") ||
        !strcmp(name, "NdisAllocateRWLock")) return &token;
    return NULL;
}

static PVOID resolve(const WKPB_RESOLVER *resolver, const char *name)
{
    return resolver->Callback(resolver->Context, "NDIS.SYS", name, 0);
}

static void unload(PDRIVER_OBJECT object)
{
    (void)object;
}

static void makeChars(unsigned minor, unsigned revision)
{
    memset(&input, 0, sizeof(input));
    input.Header.Type = WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS;
    input.Header.Revision = revision;
    input.Header.Size = revision == 1 ? WKN6_SIZE_CHARACTERISTICS_1 : WKN6_SIZE_CHARACTERISTICS_2;
    input.MajorNdisVersion = 6;
    input.MinorNdisVersion = minor;
    input.InitializeHandlerEx = &token;
    input.HaltHandlerEx = &context;
    input.UnloadHandler = (PVOID)unload;
    input.PauseHandler = input.RestartHandler = input.OidRequestHandler = &token;
    input.SendNetBufferListsHandler = input.ReturnNetBufferListsHandler = input.CancelSendHandler = &context;
    input.DevicePnPEventNotifyHandler = input.ShutdownHandlerEx = input.CancelOidRequestHandler = &token;
    if (revision == 2) {
        input.DirectOidRequestHandler = &token;
        input.CancelDirectOidRequestHandler = &context;
    }
}

static void checkRegistrationLevels(REGISTER reg, DEREGISTER dereg, GET_VERSION version)
{
    static const struct {
        WKN6_U32 Setting;
        UINT Reported;
    } setup[] = {
        { WKN6_LEVEL_60, 0x00060000U },
        { WKN6_LEVEL_61, 0x00060001U },
        { WKN6_LEVEL_620, 0x00060014U },
        { 0x1234, 0x00060014U }, /* a value the core does not understand reports 6.20 */
        { 0, 0x00060014U },
    };
    static const struct {
        unsigned Minor, Revision;
    } records[] = { { 20, 2 }, { 0, 1 }, { 1, 2 } };
    unsigned n, i, r, reads, calls;

    for (n = 0; n < 2; ++n) {
        nativeVersion = 0x00060000U + n;
        for (i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i) {
            setting = setup[i].Setting;
            settingPresent = setting != 0;
            CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
            CHECK(version() == setup[i].Reported);
            for (r = 0; r < sizeof(records) / sizeof(records[0]); ++r) {
                makeChars(records[r].Minor, records[r].Revision);
                expectedMinor = n && records[r].Minor == 1 ? 1 : 0;
                expectedRevision = expectedMinor ? 2 : 1;
                reads = setupReads;
                calls = registerCalls;
                CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_SUCCESS);
                CHECK(live == driverHandle && registerCalls == calls + 1 && setupReads == reads);
                CHECK(input.Header.Revision == records[r].Revision && input.MinorNdisVersion == records[r].Minor);
                dereg(driverHandle);
                CHECK(!live);
            }
            CHECK(WkN6SysStop());
        }

        settingPresent = 0;
        CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
        CHECK(version() == 0x00060014U);
        settingPresent = 1;
        setting = WKN6_LEVEL_60;
        makeChars(1, 2);
        expectedMinor = n;
        expectedRevision = n ? 2 : 1;
        reads = setupReads;
        calls = registerCalls;
        CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_SUCCESS);
        CHECK(live == driverHandle && registerCalls == calls + 1 && setupReads == reads);
        CHECK(version() == 0x00060000U && setupReads > reads);
        dereg(driverHandle);
        CHECK(WkN6SysStop() && !live);
    }
}

static void checkListHelperExports(void)
{
    static const WKPB_ENTRY exports[] = {
        { "NdisAllocateNetBufferListContext", &token },
        { "NdisFreeNetBufferListContext", &token },
        { "NdisAllocateNetBufferMdlAndData", &token },
        { "NdisCopySendNetBufferListInfo", &token },
        { "NdisCopyReceiveNetBufferListInfo", &token },
        { "NdisAllocateCloneOidRequest", &token },
        { "NdisFreeCloneOidRequest", &token },
        { "NdisAllocateGenericObject", &token },
        { "NdisFreeGenericObject", &token },
        { "NdisGetPacketFromNetBufferList", &token },
    };
    const char *const modern[] = { "NdisMRegisterMiniportDriver" };
    const WKPB_RESOLVER present = {
        "ndis.sys", exports, sizeof(exports) / sizeof(exports[0]), NULL, NULL
    };
    const WKPB_RESOLVER absent = {0};
    WKPB_RESOLVER selected;
    unsigned i;

    nativeVersion = 0x00060000U;
    CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
    CHECK(WkN6SysSelectResolver(modern, 1, &present, &selected));
    for (i = 0; i < sizeof(exports) / sizeof(exports[0]); ++i) {
        CHECK(WkN6VistaNeedsName(exports[i].Name) <= WKN6_LEVEL_60);
        CHECK(resolve(&selected, exports[i].Name) == &token);
    }
    CHECK(WkN6SysSelectResolver(modern, 1, &absent, &selected));
    for (i = 0; i < sizeof(exports) / sizeof(exports[0]); ++i)
        CHECK(!resolve(&selected, exports[i].Name));
    CHECK(WkN6SysStop());
}

int main(void)
{
    const char *const legacy[] = { "NdisMRegisterMiniport", NULL };
    const char *const modern[] = { NULL, "NdisMRegisterMiniportDriver" };
    const WKPB_RESOLVER native = { NULL, NULL, 0, nativeImport, &token };
    WKPB_RESOLVER selected;
    REGISTER reg;
    DEREGISTER dereg;
    SET_ATTRIBUTES attrs;
    GET_VERSION version;
    unsigned reads;

    nativeVersion = 0x00050001U;
    CHECK(WkN6SysStart(NULL) == WKN6_STATUS_NOT_SUPPORTED);
    nativeVersion = 0x00060000U;
    CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
    CHECK(!WkN6SysSelectResolver(legacy, 2, &native, &selected));
    CHECK(WkN6SysSelectResolver(modern, 2, &native, &selected));
    reg = (REGISTER)resolve(&selected, modern[1]);
    dereg = (DEREGISTER)resolve(&selected, "NdisMDeregisterMiniportDriver");
    attrs = (SET_ATTRIBUTES)resolve(&selected, "NdisMSetMiniportAttributes");
    version = (GET_VERSION)resolve(&selected, "NdisGetVersion");
    CHECK(reg && dereg && attrs && version && !lookups);
    CHECK(!selected.Callback(selected.Context, "other.sys", modern[1], 0));
    CHECK(!selected.Callback(selected.Context, "ndis.sys", NULL, 7));
    CHECK(!resolve(&selected, "NdisMDirectOidRequestComplete"));
    CHECK(!resolve(&selected, "NdisAllocateRWLock") && !lookups);
    CHECK(resolve(&selected, "NdisMGetDeviceProperty") == &token);
    CHECK(!resolve(&selected, "NdisMissing") && lookups == 2);

    CHECK(version() == 0x00060014U);
    settingPresent = 1;
    setting = WKN6_LEVEL_61;
    CHECK(version() == 0x00060001U);
    reads = setupReads;
    setting = WKN6_LEVEL_60;
    irql = DISPATCH_LEVEL;
    CHECK(version() == 0x00060001U && setupReads == reads);
    irql = PASSIVE_LEVEL;
    CHECK(version() == 0x00060000U);
    setting = 0x1234;
    CHECK(version() == 0x00060014U);

    expectedRevision = 1;
    expectedMinor = 0;
    makeChars(0, 1);
    CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(live == driverHandle && registerCalls == 1);
    WkN6SysDriverEntryComplete(&driver, STATUS_SUCCESS);
    CHECK(live && !deregisterCalls);
    dereg(driverHandle);
    CHECK(!live && deregisterCalls == 1);
    CHECK(WkN6SysStop() && deregisterCalls == 1);

    CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
    /* native 6.0 (Vista RTM): a 6.20 record is registered as revision 1, its direct-OID handlers dropped */
    makeChars(20, 2);
    CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(registerCalls == 2 && live == driverHandle);
    dereg(driverHandle);
    CHECK(!live && deregisterCalls == 2);
    CHECK(WkN6SysStop());

    nativeVersion = 0x00060001U;
    CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
    CHECK(resolve(&selected, "NdisMDirectOidRequestComplete") == &token);
    CHECK(!resolve(&selected, "NdisAllocateRWLock") && lookups == 3);
    CHECK(resolve(&selected, "NdisDprAcquireReadWriteLock") == &token);
    CHECK(resolve(&selected, "NdisDprReleaseReadWriteLock") == &token);
    CHECK(resolve(&selected, "NdisMQueueDpc") == &token);
    CHECK(resolve(&selected, "NdisMRequestDpc") == &token);
    CHECK(resolve(&selected, "NdisMQueryAdapterInstanceName") == &token);
    CHECK(resolve(&selected, "NdisMGetMiniportInitAttributes") == &token);
    registerStatus = WKN6_STATUS_RESOURCES;
    CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_RESOURCES);
    CHECK(!live && registerCalls == 3);
    registerStatus = NDIS_STATUS_SUCCESS;
    CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(live && registerCalls == 4 && input.Header.Revision == 2 && input.MinorNdisVersion == 20);

    general.Header.Type = WKN6_OBJECT_ADAPTER_GENERAL;
    general.Header.Revision = 2;
    general.Header.Size = WKN6_SIZE_GENERAL_1;
    CHECK(attrs(&adapter, &general) == WKN6_STATUS_BAD_CHARACTERISTICS && !attributeCalls);
    general.Header.Size = WKN6_SIZE_GENERAL_2;
    general.MtuSize = 1500;
    general.SupportedOidList = &setting;
    general.PowerManagementCapabilities = &token;
    general.PowerManagementCapabilitiesEx = (WKN6_PM_CAPABILITIES *)&token;
    CHECK(attrs(&adapter, &general) == WKN6_STATUS_INVALID_DATA && attributeCalls == 1);
    CHECK(general.Header.Revision == 2 && general.PowerManagementCapabilities == &token);
    adapterRegistration.Header.Type = WKN6_OBJECT_ADAPTER_REGISTRATION;
    CHECK(attrs(&adapter, &adapterRegistration) == WKN6_STATUS_INVALID_DATA && attributeCalls == 2);

    WkN6SysDriverEntryComplete(&driver, STATUS_UNSUCCESSFUL);
    CHECK(!live && deregisterCalls == 3);
    CHECK(WkN6SysStop() && deregisterCalls == 3);

    CHECK(WkN6SysStart(NULL) == WKN6_STATUS_SUCCESS);
    expectedRevision = 2;
    expectedMinor = 1;
    makeChars(1, 2);
    CHECK(reg(&driver, &registryPath, &context, &input, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(WkN6SysStop() && !live && deregisterCalls == 4);
    CHECK(WkN6SysStop() && deregisterCalls == 4);

    checkRegistrationLevels(reg, dereg, version);
    checkListHelperExports();

    printf("wkn6vsys_test: %u checks, 0 failures\n", checks);
    return 0;
}
