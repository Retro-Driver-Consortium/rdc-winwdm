/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "wkw120_host/ntddk.h"

/* Compile the real collector against a small registry and export model. */
#define WINWDM_HOST_H
#define REG_SZ 1
#define REG_DWORD 4
static ULONG WhNtVersion = 0x0350;
static PVOID WhSystemRoutine(const char *name);
static PVOID WhSystemData(const char *name, ULONG bytes);
static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes);
#include "../host/hxpversion.c"
#include "../host/hxpidentity.h"

static int mode, closed, checked, exposeBuild;
static ULONG buildNumber, highestUser;
static unsigned rangeCase;

static NTSTATUS NTAPI basicSystem(ULONG kind, PVOID data, ULONG bytes, PULONG written)
{
    ULONG *out = data;
    assert(kind == 0 && bytes == 0x2c);
    memset(out, 0, bytes);
    out[2] = rangeCase == 3 ? 0 : 0x1000;
    out[6] = 0x10000;
    out[7] = 0x10000;
    out[8] = highestUser;
    out[9] = 1;
    *written = rangeCase == 2 ? bytes - 4 : bytes;
    return rangeCase == 4 ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
}

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    const WCHAR *path = attributes->ObjectName->Buffer;
    (void)access;
    if (mode == 3) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (path[sizeof(L"\\Registry\\Machine\\Software") / sizeof(WCHAR) - 2] == 'e')
        *key = (HANDLE)1;
    else if (path[attributes->ObjectName->Length / sizeof(WCHAR) - 2] == 'w')
        *key = (HANDLE)2;
    else
        *key = (HANDLE)3;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    assert(key);
    ++closed;
    return STATUS_SUCCESS;
}

static BOOLEAN same(PCWSTR a, PCWSTR b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    static const WCHAR csd[] = L"Service Pack 3";
    static const WCHAR malformed[] = { 'x', 0, 'y', 0 };
    static const WCHAR build[] = L"807";
    static const WCHAR product[] = L"LanmanNT";
    static const WCHAR terminal[] = L"Terminal Server\0";
    const ULONG sp = 0x0301;
    const void *source;
    ULONG size;

    *type = REG_SZ;
    if (key == (HANDLE)1 && same(name, L"CurrentBuildNumber")) {
        source = build;
        size = sizeof(build);
    } else if (key == (HANDLE)1 && same(name, L"CSDVersion") && mode != 1) {
        source = mode == 2 ? malformed : csd;
        size = mode == 2 ? sizeof(malformed) : sizeof(csd);
    } else if (key == (HANDLE)2 && same(name, L"CSDVersion") && mode == 0) {
        source = &sp;
        size = sizeof(sp);
        *type = REG_DWORD;
    } else if (key == (HANDLE)3 && same(name, L"ProductType")) {
        source = product;
        size = sizeof(product);
    } else if (key == (HANDLE)3 && same(name, L"ProductSuite") && mode == 4) {
        source = terminal;
        size = sizeof(terminal);
        *type = REG_MULTI_SZ;
    } else {
        return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    assert(size <= *bytes);
    memcpy(data, source, size);
    *bytes = size;
    return STATUS_SUCCESS;
}

static BOOLEAN NTAPI native(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    static WCHAR text[] = L"Native CSD";
    *major = 4;
    *minor = 0;
    *build = 1381;
    csd->Buffer = text;
    csd->Length = sizeof(text) - sizeof(*text);
    csd->MaximumLength = sizeof(text);
    return checked;
}

static PVOID WhSystemRoutine(const char *name)
{
    if (WhNtVersion != 0x0400) return NULL;
    if (!strcmp(name, "PsGetVersion")) return (PVOID)native;
    return rangeCase && !strcmp(name, "ZwQuerySystemInformation") ? (PVOID)basicSystem : NULL;
}

static PVOID WhSystemData(const char *name, ULONG bytes)
{
    if (exposeBuild && bytes == sizeof(buildNumber) && !strcmp(name, "NtBuildNumber"))
        return &buildNumber;
    return NULL;
}

static void start(void)
{
    memset(&hostVersion, 0, sizeof(hostVersion));
    hostChecked = hostHaveCsd = FALSE;
    closed = 0;
    WhXpVersionInit();
}

int main(void)
{
    unsigned char image[32] = {0};
    WH_XP_ID_PROFILE fixture = { 0, 2, 0, 0x208 };
    unsigned i;

    start();
    /* The facts collected at start (the version routines themselves are
     * host/hkernel2.c's). */
    assert(closed == 3 && !hostChecked && hostHaveCsd);
    assert(hostVersion.Major == 3 && hostVersion.Minor == 50 && hostVersion.Build == 807);
    assert(hostVersion.Csd == hostCsd && hostVersion.CsdUnits == 14 && hostCsd[14] == 0);
    assert(hostVersion.ProductType == 2 && hostVersion.ServicePackMajor == 3 &&
           hostVersion.ServicePackMinor == 1 && hostVersion.ExtendedAvailable);

    mode = 1;
    exposeBuild = 1;
    buildNumber = 0xc0000000UL | 807;
    start();
    assert(hostChecked && hostHaveCsd && hostVersion.Build == 807);
    assert(!hostVersion.Csd && !hostVersion.CsdUnits);

    mode = 2;
    start();
    assert(!hostHaveCsd && !hostVersion.ExtendedAvailable);
    mode = 3;
    start();
    assert(!closed && !hostHaveCsd);
    WhNtVersion = 0x0400;
    checked = TRUE;
    mode = 0;
    start();
    assert(hostChecked && hostVersion.Major == 4 && hostVersion.Build == 1381);
    assert(hostVersion.Csd == hostCsd && hostVersion.CsdUnits == 10 && hostCsd[0] == 'N');
    assert(WhXpNt4SingleSession());
    mode = 4;
    start();
    assert(!WhXpNt4SingleSession());
    mode = 3;
    start();
    assert(!WhXpNt4SingleSession());
    mode = 0;
    start();

    assert(!queryRange());
    rangeCase = 1;
    highestUser = 0x7ffeffff;
    assert(queryRange() == 0x80000000);
    highestUser = 0xbffeffff;
    assert(queryRange() == 0xc0000000);
    for (rangeCase = 2; rangeCase <= 4; ++rangeCase) assert(!queryRange());
    rangeCase = 1;
    highestUser = 0x8ffeffff;
    assert(!queryRange());

    fixture.Signature = 2166136261U;
    for (i = 0; i < WH_XP_ID_PROFILE_BYTES; ++i)
        fixture.Signature *= 16777619U;
    assert(WhXpThreadLayout(image, sizeof(image), &fixture) == 0x208);
    image[fixture.Rva] = 1;
    assert(!WhXpThreadLayout(image, sizeof(image), &fixture));
    assert(!WhXpThreadLayout(image, 19, &fixture));
    assert(!WhXpThreadLayout(NULL, sizeof(image), &fixture));
    assert(!WhXpThreadLayout(image, sizeof(image), NULL));
    assert(WhXpThreadProfile(0x0310)->CidOffset == 0x208);
    assert(WhXpThreadProfile(0x0350)->CidOffset == 0x1e0);
    assert(WhXpThreadProfile(0x0351)->CidOffset == 0x1e0);
    assert(!WhXpThreadProfile(0x0400));
    puts("NT version startup facts and CLIENT_ID profile gating passed");
    return 0;
}
