/* Vista downlevel registration, design record 0089, section 5.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6vista.h"
#include "../include/wkvercap.h"

/* WDK 7.1 ndis.h (NDIS_SUPPORT_NDIS61) and the additional Ndis names in
 * lib/win7/{i386,amd64}/ndis.lib compared with lib/wlh/{i386,amd64}/ndis.lib.
 * The RTL8157 imports in record 0085, section 2, need none of these. */
static const struct {
    const char *Name;
    unsigned Level;
} vistaExports[] = {
    { "NdisCancelDirectOidRequest", WKN6_LEVEL_61 },
    { "NdisDirectOidRequest", WKN6_LEVEL_61 },
    { "NdisFCancelDirectOidRequest", WKN6_LEVEL_61 },
    { "NdisFDirectOidRequest", WKN6_LEVEL_61 },
    { "NdisFDirectOidRequestComplete", WKN6_LEVEL_61 },
    { "NdisMConfigMSIXTableEntry", WKN6_LEVEL_61 },
    { "NdisMDirectOidRequestComplete", WKN6_LEVEL_61 },
    { "NdisAcquireRWLockRead", WKN6_LEVEL_620 },
    { "NdisAcquireRWLockWrite", WKN6_LEVEL_620 },
    { "NdisActiveGroupCount", WKN6_LEVEL_620 },
    { "NdisAllocateRWLock", WKN6_LEVEL_620 },
    { "NdisAllocateSharedMemory", WKN6_LEVEL_620 },
    { "NdisBuildScatterGatherList", WKN6_LEVEL_620 },
    { "NdisCurrentGroupAndProcessor", WKN6_LEVEL_620 },
    { "NdisCurrentProcessorIndex", WKN6_LEVEL_620 },
    { "NdisFreeMemoryWithTag", WKN6_LEVEL_620 },
    { "NdisFreeMemoryWithTagPriority", WKN6_LEVEL_620 },
    { "NdisFreeRWLock", WKN6_LEVEL_620 },
    { "NdisFreeScatterGatherList", WKN6_LEVEL_620 },
    { "NdisFreeSharedMemory", WKN6_LEVEL_620 },
    { "NdisGetHypervisorInfo", WKN6_LEVEL_620 },
    { "NdisGetProcessorInformationEx", WKN6_LEVEL_620 },
    { "NdisGetRssProcessorInformation", WKN6_LEVEL_620 },
    { "NdisGroupActiveProcessorCount", WKN6_LEVEL_620 },
    { "NdisGroupActiveProcessorMask", WKN6_LEVEL_620 },
    { "NdisGroupMaxProcessorCount", WKN6_LEVEL_620 },
    { "NdisMQueueDpcEx", WKN6_LEVEL_620 },
    { "NdisMaxGroupCount", WKN6_LEVEL_620 },
    { "NdisProcessorIndexToNumber", WKN6_LEVEL_620 },
    { "NdisProcessorNumberToIndex", WKN6_LEVEL_620 },
    { "NdisReleaseRWLock", WKN6_LEVEL_620 },
    { "NdisSetCoalescableTimerObject", WKN6_LEVEL_620 },
};

static void copyPrefix(void *destination, const void *source, size_t size)
{
    WKN6_U8 *out = destination;
    const WKN6_U8 *in = source;
    while (size--) *out++ = *in++;
}

unsigned WkN6VistaNativeLevel(unsigned major, unsigned minor)
{
    if (major != 6 || minor > 0xffU) return 0;
    return WKN6_LEVEL_60 | minor;
}

int WkN6VistaAdopt(const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *chars,
    unsigned nativeLevel)
{
    WKN6_U8 minor;
    /* The native NDIS takes the record itself only at or below its own level. */
    if (WkN6CheckCharacteristics(chars, &minor) != WKN6_STATUS_SUCCESS ||
        !WkVerCapAllows(6, minor, nativeLevel))
        return 0;
    return chars->Header.Revision == 1 || chars->MinorNdisVersion >= 1;
}

WKN6_STATUS WkN6VistaDowngrade(
    const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *in,
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS *out, unsigned nativeLevel)
{
    WKN6_STATUS status;

    if (!out || nativeLevel < WKN6_LEVEL_60)
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    status = WkN6CheckCharacteristics(in, NULL);
    if (status != WKN6_STATUS_SUCCESS) return status;

    /* The revision-2 direct-OID handlers (6.1 and later) are dropped below, whatever the native level:
     * a Windows 7 driver must give them, and the native Vista NDIS never sends such a request. */
    /* A revision-1 caller may supply only the advertised prefix. */
    copyPrefix(out, in, WKN6_SIZE_CHARACTERISTICS_1);
    out->Header.Revision = 1;
    out->Header.Size = WKN6_SIZE_CHARACTERISTICS_1;
    out->MinorNdisVersion = 0;
    out->DirectOidRequestHandler = NULL;
    out->CancelDirectOidRequestHandler = NULL;
    return WKN6_STATUS_SUCCESS;
}

WKN6_STATUS WkN6VistaConvertGeneralAttributes(
    const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *in,
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *out)
{
    if (!out || !in || in->Header.Type != WKN6_OBJECT_ADAPTER_GENERAL ||
        in->Header.Revision != 2 || in->Header.Size < WKN6_SIZE_GENERAL_2)
        return WKN6_STATUS_BAD_CHARACTERISTICS;

    copyPrefix(out, in, WKN6_SIZE_GENERAL_1);
    out->Header.Revision = 1;
    out->Header.Size = WKN6_SIZE_GENERAL_1;
    out->PowerManagementCapabilities = NULL;
    out->PowerManagementCapabilitiesEx = NULL;
    return WKN6_STATUS_SUCCESS;
}

unsigned WkN6VistaNeedsName(const char *name)
{
    size_t i;

    if (!name) return 0;
    for (i = 0; i < sizeof(vistaExports) / sizeof(vistaExports[0]); ++i) {
        const char *actual = name;
        const char *expected = vistaExports[i].Name;
        while (*actual && *actual == *expected) { ++actual; ++expected; }
        if (*actual == *expected) return vistaExports[i].Level;
    }
    return 0;
}
