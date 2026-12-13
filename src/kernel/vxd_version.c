/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdxpversion.h"

static WK_XP_VERSION_FACTS facts95;
static WCHAR suffix95[128];
static BOOLEAN haveFacts95;

static BOOLEAN readField(PCSTR *text, unsigned int *value)
{
    PCSTR p = *text;
    unsigned int n = 0;
    if (*p < '0' || *p > '9') return FALSE;
    do {
        unsigned int digit = (unsigned int)(*p++ - '0');
        if (n > (0xffffffffU - digit) / 10) return FALSE;
        n = n * 10 + digit;
    } while (*p >= '0' && *p <= '9');
    *value = n;
    *text = p;
    return TRUE;
}

VOID WkVxd95VersionInit(VOID)
{
    WK_HKEY key;
    ULONG versionBytes, suffixBytes, type, i;
    LONG status;
    char version[40], suffix[128];
    PCSTR text = version;
    haveFacts95 = FALSE;
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE,
        "Software\\Microsoft\\Windows\\CurrentVersion", &key) != WK_ERROR_SUCCESS) return;
    versionBytes = sizeof(version);
    status = WkPlatRegQueryValue(key, "VersionNumber", &type, version, &versionBytes);
    if (status != WK_ERROR_SUCCESS || type != 1 || !versionBytes || versionBytes > sizeof(version) ||
        version[versionBytes - 1] != 0) {
        WkPlatRegCloseKey(key);
        return;
    }
    suffixBytes = sizeof(suffix);
    status = WkPlatRegQueryValue(key, "SubVersionNumber", &type, suffix, &suffixBytes);
    WkPlatRegCloseKey(key);
    if (status == WK_ERROR_FILE_NOT_FOUND) { suffix[0] = 0; suffixBytes = 1; }
    else if (status != WK_ERROR_SUCCESS || type != 1 || !suffixBytes ||
        suffixBytes > sizeof(suffix) || suffix[suffixBytes - 1] != 0) return;
    if (!readField(&text, &facts95.Major) || *text++ != '.' ||
        !readField(&text, &facts95.Minor) || *text++ != '.' ||
        !readField(&text, &facts95.Build) || *text ||
        facts95.Major != 4 || facts95.Minor != 0) return;
    for (i = 0; i < suffixBytes - 1 && suffix[i]; ++i) {
        if ((UCHAR)suffix[i] >= 0x80) return;
        suffix95[i] = (WCHAR)suffix[i];
    }
    facts95.Csd = suffix95;
    facts95.CsdUnits = i;
    facts95.Platform = 1;       /* VER_PLATFORM_WIN32_WINDOWS */
    facts95.ProductType = 1;    /* VER_NT_WORKSTATION role */
    facts95.ExtendedAvailable = TRUE;
    haveFacts95 = TRUE;
}

static NTSTATUS NTAPI getVersion95(WK_XP_VERSION *version)
{
    return (NTSTATUS)WkXpGetVersion(&facts95, version);
}

static BOOLEAN matches(unsigned int actual, unsigned int wanted, ULONG op)
{
    switch (op) {
    case 1: return actual == wanted;
    case 2: return actual > wanted;
    case 3: return actual >= wanted;
    case 4: return actual < wanted;
    case 5: return actual <= wanted;
    }
    return FALSE;
}

static NTSTATUS NTAPI verifyVersion95(const WK_XP_VERSION_EX *wanted, ULONG types, WK_XP_CONDITIONS mask)
{
    static const UCHAR hierarchy[] = { 1, 0, 5, 4 };
    unsigned int fields[8], expected[8], i, op, firstOp = 0;
    const NTSTATUS mismatch = (NTSTATUS)0xc0000059L;
    if (!wanted || wanted->Basic.Size != sizeof(*wanted) || !types || !mask || (types & ~0xffUL))
        return STATUS_INVALID_PARAMETER;
    fields[0] = facts95.Minor;            expected[0] = wanted->Basic.Minor;
    fields[1] = facts95.Major;            expected[1] = wanted->Basic.Major;
    fields[2] = facts95.Build;            expected[2] = wanted->Basic.Build;
    fields[3] = facts95.Platform;         expected[3] = wanted->Basic.Platform;
    fields[4] = facts95.ServicePackMinor; expected[4] = wanted->ServicePackMinor;
    fields[5] = facts95.ServicePackMajor; expected[5] = wanted->ServicePackMajor;
    fields[6] = facts95.SuiteMask;        expected[6] = wanted->SuiteMask;
    fields[7] = facts95.ProductType;      expected[7] = wanted->ProductType;
    for (i = 0; i < 8; ++i) {
        if (!(types & (1UL << i))) continue;
        op = (ULONG)(mask >> (3 * i)) & 7;
        if (i == 6) {
            if (op != 6 && op != 7) return STATUS_INVALID_PARAMETER;
            if (expected[i] && (op == 6 ? (fields[i] & expected[i]) != expected[i] :
                !(fields[i] & expected[i]))) return mismatch;
        } else {
            if (!op || op > 5) return STATUS_INVALID_PARAMETER;
            if ((i == 2 || i == 3 || i == 7) && !matches(fields[i], expected[i], op)) return mismatch;
        }
    }
    for (i = 0; i < sizeof(hierarchy); ++i) {
        UCHAR field = hierarchy[i];
        if (!(types & (1UL << field))) continue;
        if (!firstOp) firstOp = (ULONG)(mask >> (3 * field)) & 7;
        if (fields[field] != expected[field])
            return matches(fields[field], expected[field], firstOp) ? STATUS_SUCCESS : mismatch;
    }
    return (types & 0x33UL) && (firstOp == 2 || firstOp == 4) ? mismatch : STATUS_SUCCESS;
}

PVOID WkVxd95VersionLookup(const char *name, int (*same)(const char *, const char *))
{
    if (!haveFacts95) return NULL;
    if (same(name, "RtlGetVersion")) return (PVOID)getVersion95;
    if (same(name, "RtlVerifyVersionInfo")) return (PVOID)verifyVersion95;
    return NULL;
}
