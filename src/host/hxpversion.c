/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "host.h"
#include "hproduct.h"
#include "../kernel/wdxpversion.h"
#include "../kernel/wdxpnls.h"

typedef BOOLEAN (NTAPI *WK_XP_PS_VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);

static WK_XP_VERSION_FACTS hostVersion;
static WCHAR hostCsd[128];
static BOOLEAN hostChecked, hostHaveCsd, hostHaveProduct;
static ULONG_PTR hostRange;
static UCHAR hostOemTag;
static BOOLEAN hostHaveOemTag;

static HANDLE openVersionKey(PCWSTR name)
{
    HANDLE key;
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES attributes;
    RtlInitUnicodeString(&path, name);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes)) ? key : NULL;
}

static ULONG queryBuild(HANDLE key)
{
    WCHAR text[12];
    ULONG bytes = sizeof(text), type, build = 0, i;
    if (!key || !NT_SUCCESS(WhQueryValue(key, L"CurrentBuildNumber", &type, text, &bytes)) ||
        type != REG_SZ || bytes < 4 || bytes > sizeof(text) || (bytes & 1))
        return 0;
    for (i = 0; i + 1 < bytes / sizeof(WCHAR); ++i) {
        if (text[i] < '0' || text[i] > '9' || build > 1638) return 0;
        build = build * 10 + text[i] - '0';
    }
    return !text[i] && build <= 0x3fff ? build : 0;
}

static BOOLEAN readCsd(HANDLE key, const UNICODE_STRING *native)
{
    ULONG units, bytes = sizeof(hostCsd), type, i;
    NTSTATUS status;
    if (native && !(native->Length & 1) && native->Length <= native->MaximumLength &&
        native->Length < sizeof(hostCsd) && (!native->Length || native->Buffer)) {
        units = native->Length / sizeof(WCHAR);
        for (i = 0; i < units; ++i) hostCsd[i] = native->Buffer[i];
    } else {
        if (!key) return FALSE;
        status = WhQueryValue(key, L"CSDVersion", &type, hostCsd, &bytes);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) return TRUE;
        if (!NT_SUCCESS(status) || type != REG_SZ || !bytes ||
            bytes > sizeof(hostCsd) || (bytes & 1)) return FALSE;
        units = bytes / sizeof(WCHAR) - 1;
        if (hostCsd[units]) return FALSE;
    }
    for (i = 0; i < units; ++i)
        if (!hostCsd[i]) return FALSE;
    hostCsd[units] = 0;
    hostVersion.Csd = hostCsd;
    hostVersion.CsdUnits = units;
    return TRUE;
}

static BOOLEAN readServicePack(VOID)
{
    HANDLE key = openVersionKey(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Windows");
    ULONG bytes = sizeof(ULONG), value = 0, type;
    NTSTATUS status;
    if (!key) return FALSE;
    status = WhQueryValue(key, L"CSDVersion", &type, &value, &bytes);
    ZwClose(key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return hostHaveCsd && !hostVersion.CsdUnits;
    if (!NT_SUCCESS(status) || type != REG_DWORD || bytes != sizeof(value) || value > 0xffff)
        return FALSE;
    hostVersion.ServicePackMajor = (USHORT)(value >> 8);
    hostVersion.ServicePackMinor = (USHORT)(value & 0xff);
    return TRUE;
}

static BOOLEAN readProduct(VOID)
{
    HANDLE key = openVersionKey(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\ProductOptions");
    WCHAR product[9], suites[128];
    ULONG bytes = sizeof(product), type;
    NTSTATUS status;
    if (!key) return FALSE;
    if (NT_SUCCESS(WhQueryValue(key, L"ProductType", &type, product, &bytes)) && type == REG_SZ)
        hostVersion.ProductType = (UCHAR)WhVersionProductType(product, bytes);
    bytes = sizeof(suites);
    status = WhQueryValue(key, L"ProductSuite", &type, suites, &bytes);
    ZwClose(key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return hostVersion.ProductType != 0;
    return hostVersion.ProductType &&
        NT_SUCCESS(status) && type == REG_MULTI_SZ &&
        WkXpSuiteMask(suites, bytes, sizeof(suites), &hostVersion.SuiteMask);
}

/* NT 4.0 exports ZwQuerySystemInformation even in builds without the
 * address-data exports. Obtain the live highest user address with
 * SystemBasicInformation (class 0, x86 size 0x2c, field offset 0x20).
 * See Geoff Chappell, SYSTEM_BASIC_INFORMATION, Layout. The native API
 * is needed on these images because the documented data export is absent. */
typedef NTSTATUS (NTAPI *WH_QUERY_SYSTEM)(ULONG, PVOID, ULONG, PULONG);

static ULONG_PTR queryRange(VOID)
{
    const ULONG *probe = WhSystemData("MmUserProbeAddress", sizeof(ULONG));
    const ULONG *highest = WhSystemData("MmHighestUserAddress", sizeof(ULONG));
    ULONG info[11] = {0}, bytes = 0;
    WH_QUERY_SYSTEM query;
    if (highest && probe) return WkXpNt4Range(*probe, *highest);
    query = (WH_QUERY_SYSTEM)WhSystemRoutine("ZwQuerySystemInformation");
    if (!query || !NT_SUCCESS(query(0, info, sizeof(info), &bytes)) ||
        bytes != sizeof(info) || info[2] != 0x1000 || info[6] != 0x10000 ||
        !info[9] || info[7] >= info[8])
        return 0;
    if ((highest && *highest != info[8]) || (probe && *probe != info[8] + 1))
        return 0;
    return WkXpNt4Range(info[8] + 1, info[8]);
}

VOID WhXpVersionInit(VOID)
{
    HANDLE key;
    ULONG major = 0, minor = 0, build = 0;
    UNICODE_STRING csd = {0, 0, NULL};
    const ULONG *nativeBuild;
    BOOLEAN servicePack;
    WK_XP_PS_VERSION nativeVersion;

    hostVersion.Major = WhNtVersion >> 8;
    hostVersion.Minor = WhNtVersion == 0x0310 ? 10 : WhNtVersion == 0x0350 ? 50 :
                        WhNtVersion == 0x0351 ? 51 : WhNtVersion & 0xff;
    hostVersion.Platform = 2;  /* XP DDK VER_PLATFORM_WIN32_NT */
    nativeVersion = (WK_XP_PS_VERSION)WhSystemRoutine("PsGetVersion");
    key = openVersionKey(L"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion");
    if (nativeVersion) {
        hostChecked = nativeVersion(&major, &minor, &build, &csd);
        hostVersion.Major = major;
        hostVersion.Minor = minor;
    } else {
        nativeBuild = WhSystemData("NtBuildNumber", sizeof(*nativeBuild));
        if (nativeBuild) {
            build = *nativeBuild & 0x3fff;
            hostChecked = (BOOLEAN)((*nativeBuild & 0xf0000000UL) == 0xc0000000UL);
        }
    }
    hostVersion.Build = build ? build : queryBuild(key);
    if (!hostVersion.Build && WhNtVersion == 0x0310) hostVersion.Build = 528;
    hostHaveCsd = readCsd(key, nativeVersion ? &csd : NULL);
    if (key) ZwClose(key);

    if (WhNtVersion == 0x0310)
        hostHaveOemTag = (BOOLEAN)WkXpOemTag(
            (WK_XP_DECODE)WhSystemRoutine("RtlOemToUnicodeN"), &hostOemTag);
    hostVersion.ProductType = 0;
    hostVersion.SuiteMask = 0;
    hostHaveProduct = readProduct();
    servicePack = readServicePack();
    hostVersion.ExtendedAvailable = (UCHAR)(hostHaveProduct && servicePack && hostHaveCsd);
    if (WhNtVersion == 0x0400 && !WhSystemData("MmSystemRangeStart", sizeof(ULONG_PTR)))
        hostRange = queryRange();
}

static BOOLEAN NTAPI isNtAsSystem(VOID)
{
    return (BOOLEAN)(hostVersion.ProductType > 1);
}

BOOLEAN WhXpNt4SingleSession(VOID)
{
    /* XP DDK ntddk.h: VER_SUITE_TERMINAL. NT 4.0 Terminal Server has
     * distinct sessions even though it reports the same major/minor. */
    return hostHaveProduct && hostVersion.Major == 4 && !hostVersion.Minor &&
           !(hostVersion.SuiteMask & 0x0010);
}

PVOID WhXpNt31ProductLookup(VOID) { return hostVersion.ProductType ? (PVOID)isNtAsSystem : NULL; }
PVOID WhXpNt4RangeFallback(VOID) { return hostRange ? &hostRange : NULL; }

PVOID WhXpOemTagFallback(VOID) { return hostHaveOemTag ? &hostOemTag : NULL; }
