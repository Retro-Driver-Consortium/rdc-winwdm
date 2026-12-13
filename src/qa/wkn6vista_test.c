/* Host checks for Vista downlevel registration.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ndis/wkn6vista.h"

static unsigned checks;
#define CHECK(expr) do { assert(expr); ++checks; } while (0)

static void testCharacteristics(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS in = { 0 };
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS out, expected;
    void *shortInput;
    int handler, direct, cancel;

    in.Header.Type = WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS;
    in.Header.Revision = 1;
    in.Header.Size = WKN6_SIZE_CHARACTERISTICS_1;
    in.MajorNdisVersion = 6;
    in.MajorDriverVersion = 3;
    in.MinorDriverVersion = 9;
    in.Flags = WKN6_WDM_DRIVER;
    in.SetOptionsHandler = in.InitializeHandlerEx = in.HaltHandlerEx =
        in.UnloadHandler = in.PauseHandler = in.RestartHandler =
        in.OidRequestHandler = in.SendNetBufferListsHandler =
        in.ReturnNetBufferListsHandler = in.CancelSendHandler =
        in.DevicePnPEventNotifyHandler = in.ShutdownHandlerEx =
        in.CancelOidRequestHandler = &handler;

    CHECK(WkN6VistaAdopt(&in, WKN6_LEVEL_60));
    CHECK(WkN6VistaAdopt(&in, WKN6_LEVEL_61));
    CHECK(!WkN6VistaAdopt(&in, 0));
    CHECK(!WkN6VistaAdopt(NULL, WKN6_LEVEL_61));
    in.MinorNdisVersion = 1;
    CHECK(!WkN6VistaAdopt(&in, WKN6_LEVEL_60));
    CHECK(WkN6VistaAdopt(&in, WKN6_LEVEL_61));

    shortInput = malloc(WKN6_SIZE_CHARACTERISTICS_1);
    CHECK(shortInput != NULL);
    memcpy(shortInput, &in, WKN6_SIZE_CHARACTERISTICS_1);
    CHECK(WkN6VistaDowngrade(shortInput, &out, WKN6_LEVEL_60) == WKN6_STATUS_SUCCESS);
    free(shortInput);
    memcpy(&expected, &in, sizeof(expected));
    expected.MinorNdisVersion = 0;
    CHECK(memcmp(&out, &expected, WKN6_SIZE_CHARACTERISTICS_1) == 0);
    CHECK(out.DirectOidRequestHandler == NULL && out.CancelDirectOidRequestHandler == NULL);

    in.Header.Revision = 2;
    in.Header.Size = WKN6_SIZE_CHARACTERISTICS_2;
    CHECK(WkN6VistaAdopt(&in, WKN6_LEVEL_61));
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_60) == WKN6_STATUS_SUCCESS);
    in.MinorNdisVersion = 20;
    in.DirectOidRequestHandler = &direct;
    in.CancelDirectOidRequestHandler = &cancel;
    CHECK(!WkN6VistaAdopt(&in, WKN6_LEVEL_60));
    CHECK(!WkN6VistaAdopt(&in, WKN6_LEVEL_61));
    CHECK(!WkN6VistaAdopt(&in, WKN6_LEVEL_620 - 1));
    CHECK(WkN6VistaAdopt(&in, WKN6_LEVEL_620));
    CHECK(WkN6VistaAdopt(&in, WKN6_LEVEL_620 + 1));

    /* native 6.0 (Vista RTM): a 6.20 driver's direct-OID handlers are dropped, not refused */
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_60) == WKN6_STATUS_SUCCESS);
    CHECK(memcmp(&out, &expected, WKN6_SIZE_CHARACTERISTICS_1) == 0);
    CHECK(out.DirectOidRequestHandler == NULL && out.CancelDirectOidRequestHandler == NULL);
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_61) == WKN6_STATUS_SUCCESS);
    CHECK(memcmp(&out, &expected, WKN6_SIZE_CHARACTERISTICS_1) == 0);
    CHECK(out.DirectOidRequestHandler == NULL && out.CancelDirectOidRequestHandler == NULL);
    CHECK(in.DirectOidRequestHandler == &direct && in.CancelDirectOidRequestHandler == &cancel);

    --in.Header.Size;
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_61) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++in.Header.Size;
    in.CancelDirectOidRequestHandler = NULL;
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_61) == WKN6_STATUS_BAD_CHARACTERISTICS);
    in.CancelDirectOidRequestHandler = &cancel;
    in.Header.Type = WKN6_OBJECT_DEFAULT;
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_61) == WKN6_STATUS_BAD_CHARACTERISTICS);
    in.Header.Type = WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS;
    in.Header.Revision = 3;
    CHECK(WkN6VistaDowngrade(&in, &out, WKN6_LEVEL_61) == WKN6_STATUS_BAD_CHARACTERISTICS);
    in.Header.Revision = 2;
    CHECK(WkN6VistaDowngrade(&in, &in, WKN6_LEVEL_61) == WKN6_STATUS_SUCCESS);
    CHECK(memcmp(&in, &expected, WKN6_SIZE_CHARACTERISTICS_1) == 0);
}

static void testAttributes(void)
{
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES in, out, expected;
    WKN6_U32 oids[] = { WKN6_OID_GEN_LINK_PARAMETERS, WKN6_OID_GEN_STATISTICS };
    int power, rss;
    WKN6_PM_CAPABILITIES powerEx;

    memset(&in, 0, sizeof(in));
    in.Header.Type = WKN6_OBJECT_ADAPTER_GENERAL;
    in.Header.Revision = 2;
    in.Header.Size = WKN6_SIZE_GENERAL_2;
    in.MtuSize = 1500;
    in.MaxXmitLinkSpeed = 5000000000ULL;
    in.PermanentMacAddress[0] = 0x12;
    in.CurrentMacAddress[0] = 0x34;
    in.PowerManagementCapabilities = &power;
    in.PowerManagementCapabilitiesEx = &powerEx;
    in.RecvScaleCapabilities = &rss;
    in.SupportedOidList = oids;
    in.SupportedOidListLength = sizeof(oids);
    in.AutoNegotiationFlags = 7;

    memcpy(&expected, &in, sizeof(expected));
    expected.Header.Revision = 1;
    expected.Header.Size = WKN6_SIZE_GENERAL_1;
    expected.PowerManagementCapabilities = NULL;
    CHECK(in.Header.Size == (sizeof(void *) == 4 ? 204 : 224));
    CHECK(WkN6VistaConvertGeneralAttributes(&in, &out) == WKN6_STATUS_SUCCESS);
    CHECK(out.Header.Size == (sizeof(void *) == 4 ? 200 : 216));
    CHECK(memcmp(&out, &expected, WKN6_SIZE_GENERAL_1) == 0);
    CHECK(out.PowerManagementCapabilitiesEx == NULL);
    CHECK(in.PowerManagementCapabilities == &power && in.PowerManagementCapabilitiesEx == &powerEx);

    --in.Header.Size;
    CHECK(WkN6VistaConvertGeneralAttributes(&in, &out) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(memcmp(&out, &expected, WKN6_SIZE_GENERAL_1) == 0);
    ++in.Header.Size;
    in.Header.Type = WKN6_OBJECT_ADAPTER_REGISTRATION;
    CHECK(WkN6VistaConvertGeneralAttributes(&in, &out) == WKN6_STATUS_BAD_CHARACTERISTICS);
    in.Header.Type = WKN6_OBJECT_ADAPTER_GENERAL;
    CHECK(WkN6VistaConvertGeneralAttributes(&in, &in) == WKN6_STATUS_SUCCESS);
    CHECK(memcmp(&in, &expected, WKN6_SIZE_GENERAL_1) == 0);
    CHECK(WkN6VistaConvertGeneralAttributes(&in, &out) == WKN6_STATUS_BAD_CHARACTERISTICS);
}

static void testNames(void)
{
    /* The RTL8157 Windows 7 image imports these WkN6Exports names
     * (wkn6sys.c and design record 0085, section 2). */
    static const char *const rtl8157[] = {
        "NdisAllocateMdl", "NdisAllocateNetBuffer", "NdisAllocateNetBufferAndNetBufferList",
        "NdisAllocateNetBufferList", "NdisAllocateNetBufferListPool", "NdisAllocateNetBufferPool",
        "NdisCloseConfiguration", "NdisDeregisterDeviceEx", "NdisFreeMdl", "NdisFreeNetBuffer",
        "NdisFreeNetBufferList", "NdisFreeNetBufferListPool", "NdisFreeNetBufferPool",
        "NdisGetDeviceReservedExtension", "NdisGetVersion", "NdisMDeregisterMiniportDriver",
        "NdisMGetDeviceProperty", "NdisMIndicateReceiveNetBufferLists", "NdisMIndicateStatusEx",
        "NdisMOidRequestComplete", "NdisMRegisterMiniportDriver", "NdisMRemoveMiniport",
        "NdisMResetComplete", "NdisMSendNetBufferListsComplete", "NdisMSetMiniportAttributes",
        "NdisOpenConfigurationEx", "NdisOpenConfigurationKeyByName", "NdisReadConfiguration",
        "NdisReadNetworkAddress", "NdisRegisterDeviceEx", "NdisWriteConfiguration",
        "NdisWriteErrorLogEntry",
    };
    size_t i;

    for (i = 0; i < sizeof(rtl8157) / sizeof(rtl8157[0]); ++i)
        CHECK(WkN6VistaNeedsName(rtl8157[i]) == 0);
    CHECK(WkN6VistaNeedsName("NdisAllocateMemory") == 0);
    CHECK(WkN6VistaNeedsName("NdisCancelTimer") == 0);
    CHECK(WkN6VistaNeedsName("NdisEqualString") == 0);
    CHECK(WkN6VistaNeedsName("NdisInitAnsiString") == 0);
    CHECK(WkN6VistaNeedsName("NdisInitUnicodeString") == 0);
    CHECK(WkN6VistaNeedsName("NdisInitializeTimer") == 0);
    CHECK(WkN6VistaNeedsName("NdisMSetTimer") == 0);
    CHECK(WkN6VistaNeedsName("NdisCompareAnsiString") == 0);
    CHECK(WkN6VistaNeedsName("NdisCompareUnicodeString") == 0);
    CHECK(WkN6VistaNeedsName("NdisUpcaseUnicodeString") == 0);
    CHECK(WkN6VistaNeedsName("NdisMDirectOidRequestComplete") == WKN6_LEVEL_61);
    CHECK(WkN6VistaNeedsName("NdisMConfigMSIXTableEntry") == WKN6_LEVEL_61);
    CHECK(WkN6VistaNeedsName("NdisAllocateCloneNetBufferList") == 0);
    CHECK(WkN6VistaNeedsName("NdisFreeCloneNetBufferList") == 0);
    CHECK(WkN6VistaNeedsName("NdisAllocateFragmentNetBufferList") == 0);
    CHECK(WkN6VistaNeedsName("NdisFreeFragmentNetBufferList") == 0);
    CHECK(WkN6VistaNeedsName("NdisAllocateReassembledNetBufferList") == 0);
    CHECK(WkN6VistaNeedsName("NdisFreeReassembledNetBufferList") == 0);
    CHECK(WkN6VistaNeedsName("NdisBuildScatterGatherList") == WKN6_LEVEL_620);
    CHECK(WkN6VistaNeedsName("NdisFreeScatterGatherList") == WKN6_LEVEL_620);
    CHECK(WkN6VistaNeedsName("NdisMQueueDpcEx") == WKN6_LEVEL_620);
    CHECK(WkN6VistaNeedsName("NdisGetRssProcessorInformation") == WKN6_LEVEL_620);
    CHECK(WkN6VistaNeedsName("NdisDprAcquireReadWriteLock") == 0);
    CHECK(WkN6VistaNeedsName("NdisDprReleaseReadWriteLock") == 0);
    CHECK(WkN6VistaNeedsName("NdisMRequestDpc") == 0);
    CHECK(WkN6VistaNeedsName("NdisMQueryAdapterInstanceName") == 0);
    CHECK(WkN6VistaNeedsName("NdisMGetMiniportInitAttributes") == 0);
    CHECK(WkN6VistaNeedsName("NdisMQueueDpc") == 0);
    CHECK(WkN6VistaNeedsName("NdisMQueueDpcEx2") == 0);
    CHECK(WkN6VistaNeedsName("ndisMQueueDpcEx") == 0);
    CHECK(WkN6VistaNeedsName("NdisMIdleNotificationConfirm") == 0);
    CHECK(WkN6VistaNeedsName("") == 0);
    CHECK(WkN6VistaNeedsName(NULL) == 0);
}

int main(void)
{
    CHECK(WkN6VistaNativeLevel(6, 0) == WKN6_LEVEL_60);
    CHECK(WkN6VistaNativeLevel(6, 1) == WKN6_LEVEL_61);
    CHECK(WkN6VistaNativeLevel(6, 20) == WKN6_LEVEL_620);
    CHECK(WkN6VistaNativeLevel(5, 1) == 0);
    CHECK(WkN6VistaNativeLevel(6, 256) == 0);
    testCharacteristics();
    testAttributes();
    testNames();
    printf("wkn6vista_test: %u checks, 0 failures\n", checks);
    return 0;
}
