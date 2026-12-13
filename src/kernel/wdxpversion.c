/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "wdxpversion.h"
#include "wkcc.h"

WK_STATIC_ASSERT(sizeof(WK_XP_VERSION) == 276);
WK_STATIC_ASSERT(offsetof(WK_XP_VERSION, Csd) == 20);
WK_STATIC_ASSERT(sizeof(WK_XP_VERSION_EX) == 284);
WK_STATIC_ASSERT(offsetof(WK_XP_VERSION_EX, ServicePackMajor) == 276);
WK_STATIC_ASSERT(offsetof(WK_XP_VERSION_EX, ProductType) == 282);

/* WDK 7.1 sdkddkver.h: NTDDI base versions, with no service pack. */
unsigned int WkXpNtDdiForWdm(unsigned int level)
{
    if (level >= 0x600) return 0x06010000;
    if (level >= 0x130) return 0x05020000;
    if (level >= 0x120) return 0x05010000;
    return 0x05000000;
}

/* The VMM reports the NT version associated with its compatibility level. */
const WK_XP_VERSION_FACTS *WkXpFactsForWdm(unsigned int level)
{
    static const unsigned short sp1[] = { 'S','e','r','v','i','c','e',' ','P','a','c','k',' ','1',0 };
    static const WK_XP_VERSION_FACTS win7 = { 6, 1, 7601, 2, sp1, 14, 1, 0, 0, 1, 1 };
    static const WK_XP_VERSION_FACTS xp64 = { 5, 2, 3790, 2, 0, 0, 0, 0, 0, 1, 1 };
    static const WK_XP_VERSION_FACTS xp = { 5, 1, 2600, 2, 0, 0, 0, 0, 0, 1, 1 };
    static const WK_XP_VERSION_FACTS base = { 5, 0, 2195, 2, 0, 0, 0, 0, 0, 1, 1 };
    if (level >= 0x600) return &win7;
    if (level >= 0x130) return &xp64;
    if (level >= 0x120) return &xp;
    return &base;
}

int WkXpGetVersion(const WK_XP_VERSION_FACTS *facts, WK_XP_VERSION *version)
{
    const unsigned int capacity = sizeof(version->Csd) / sizeof(version->Csd[0]);
    unsigned int i, count;
    if (!version || (version->Size != sizeof(*version) &&
                     version->Size != sizeof(WK_XP_VERSION_EX)))
        return (int)0xc000000dU; /* STATUS_INVALID_PARAMETER */
    if (!facts || (version->Size == sizeof(WK_XP_VERSION_EX) && !facts->ExtendedAvailable))
        return (int)0xc00000bbU; /* STATUS_NOT_SUPPORTED */

    version->Major = facts->Major;
    version->Minor = facts->Minor;
    version->Build = facts->Build;
    version->Platform = facts->Platform;
    count = facts->Csd ? facts->CsdUnits : 0;
    if (count >= capacity)
        count = capacity - 1;
    for (i = 0; i < count && facts->Csd[i]; ++i)
        version->Csd[i] = facts->Csd[i];
    for (; i < capacity; ++i)
        version->Csd[i] = 0;

    if (version->Size == sizeof(WK_XP_VERSION_EX)) {
        WK_XP_VERSION_EX *extended = (WK_XP_VERSION_EX *)version;
        extended->ServicePackMajor = facts->ServicePackMajor;
        extended->ServicePackMinor = facts->ServicePackMinor;
        extended->SuiteMask = facts->SuiteMask;
        extended->ProductType = facts->ProductType;
        extended->Reserved = 0;
    }
    return 0;
}

WK_XP_CONDITIONS WkXpSetCondition(WK_XP_CONDITIONS mask, unsigned int type,
                                 unsigned char condition)
{
    unsigned int shift = 0;
    unsigned int bits;
    if (!type)
        return 0;
    while (type > 1) {
        type >>= 1;
        shift += 3;
    }
    /* XP SP3 x86 VerSetConditionMask, RVAs 0x30507-0x30537: mask the
     * condition to 3 bits, use the full selector and apply SHL and CDQ
     * before ORing into the mask and marking bit 63. */
    bits = (unsigned int)(condition & 7) << (shift & 31);
    return mask | ((WK_XP_CONDITIONS)1 << 63) | (WK_XP_CONDITIONS)(int)bits;
}

static int versionMatches(unsigned int actual, unsigned int wanted, unsigned int condition)
{
    switch (condition) {
    case 1: return actual == wanted;
    case 2: return (int)actual > (int)wanted;
    case 3: return (int)actual >= (int)wanted;
    case 4: return (int)actual < (int)wanted;
    case 5: return (int)actual <= (int)wanted;
    }
    return 0;
}

/* VER_PLATFORM_WIN32_WINDOWS. These systems have no NT service packs or
 * suites. A desktop installation has the workstation product role. */
void WkXp9xVersionFacts(WK_XP_VERSION_FACTS *facts, unsigned int minor, unsigned int build,
                          const unsigned short *csd)
{
    facts->Major = 4;
    facts->Minor = minor;
    facts->Build = build;
    facts->Platform = 1;
    facts->Csd = csd;
    facts->CsdUnits = 0;
    if (csd)
        while (csd[facts->CsdUnits]) ++facts->CsdUnits;
    facts->ServicePackMajor = facts->ServicePackMinor = facts->SuiteMask = 0;
    facts->ProductType = 1;
    facts->ExtendedAvailable = 1;
}

/* The native basic query supports these four fields. Major and minor
 * form a hierarchy, while build and platform are separate requirements. */
int WkXpVerifyBasicVersion(const WK_XP_VERSION *current, const WK_XP_VERSION_EX *wanted,
                           unsigned int types, WK_XP_CONDITIONS mask)
{
    const unsigned int minor = 1, major = 2, build = 4, platform = 8;
    unsigned int op[4], i;
    unsigned int majorDiffers;
    if (!wanted || wanted->Basic.Size != sizeof(*wanted) || !types || (types & ~0xffU))
        return (int)0xc000000dU;
    for (i = 0; i < 4; ++i) {
        op[i] = ((unsigned int)mask >> (3 * i)) & 7;
        if ((types & (1U << i)) && (!op[i] || op[i] > 5))
            return (int)0xc000000dU;
    }
    if (!current || (types & ~0xfU) ||
        ((types & (major | minor)) == (major | minor) && op[1] != 1 && op[1] != op[0]))
        return (int)0xc00000bbU;
    majorDiffers = (types & major) && current->Major != wanted->Basic.Major;
    if (((types & major) && (majorDiffers || !(types & minor)) &&
         !versionMatches(current->Major, wanted->Basic.Major, op[1])) ||
        ((types & minor) && !majorDiffers &&
         !versionMatches(current->Minor, wanted->Basic.Minor, op[0])) ||
        ((types & build) && !versionMatches(current->Build, wanted->Basic.Build, op[2])) ||
        ((types & platform) && !versionMatches(current->Platform, wanted->Basic.Platform, op[3])))
        return (int)0xc0000059U;
    return 0;
}

/* XP DDK ntddk.h:4443-4500; XP SP3 RtlVerifyVersionInfo x86 RVA
 * 0x30571. The first ordered condition controls the rest of the
 * version hierarchy. Equal major and service-pack major fields
 * continue even for strict comparisons (XP SP3 RVA 0x30685). */
int WkXpVerifyVersion(const WK_XP_VERSION_EX *current, const WK_XP_VERSION_EX *wanted,
                      unsigned int types, WK_XP_CONDITIONS mask)
{
    static const unsigned char hierarchy[] = {1, 0, 5, 4};
    unsigned int actual[8], required[8], op[8], i, rule = 1;
    int ordered = 0;
    const int invalid = (int)0xc000000dU, mismatch = (int)0xc0000059U;

    if (!wanted || wanted->Basic.Size != sizeof(*wanted) || !types || (types & ~0xffU))
        return invalid;
    for (i = 0; i < 8; ++i) {
        op[i] = ((unsigned int)mask >> (3 * i)) & 7;
        if (!(types & (1U << i))) continue;
        if (i == 6) {
            if (wanted->SuiteMask && op[i] != 6 && op[i] != 7) return invalid;
        } else if (!op[i] || op[i] > 5) return invalid;
    }
    if (!current) return (int)0xc00000bbU;
    if ((types & 0x40) && wanted->SuiteMask) {
        unsigned int common = current->SuiteMask & wanted->SuiteMask;
        if (op[6] == 6 ? common != wanted->SuiteMask : !common) return mismatch;
    }

    actual[0] = current->Basic.Minor; required[0] = wanted->Basic.Minor;
    actual[1] = current->Basic.Major; required[1] = wanted->Basic.Major;
    actual[2] = current->Basic.Build; required[2] = wanted->Basic.Build;
    actual[3] = current->Basic.Platform; required[3] = wanted->Basic.Platform;
    actual[4] = current->ServicePackMinor; required[4] = wanted->ServicePackMinor;
    actual[5] = current->ServicePackMajor; required[5] = wanted->ServicePackMajor;
    actual[7] = current->ProductType; required[7] = wanted->ProductType;
    for (i = 0; i < sizeof(hierarchy); ++i) {
        unsigned int field = hierarchy[i];
        if (!(types & (1U << field))) continue;
        if (rule == 1) rule = op[field];
        if (actual[field] != required[field]) {
            if (!versionMatches(actual[field], required[field], rule)) return mismatch;
            ordered = 1;
            break;
        }
    }
    if (!ordered && (rule == 2 || rule == 4) && (types & 0x10))
        return mismatch;
    for (i = 2; i <= 7; ++i)
        if ((i == 2 || i == 3 || i == 7) && (types & (1U << i)) &&
            !versionMatches(actual[i], required[i], op[i]))
            return mismatch;
    return 0;
}

/* The version tuple is ordered from major version through minor SP.
 * Build, platform, suite and product type are independent requirements. */
int Wk600VerifyVersion(const WK_XP_VERSION_EX *current, const WK_XP_VERSION_EX *wanted,
                      unsigned int types, WK_XP_CONDITIONS mask)
{
    static const unsigned int hierarchy[] = { 1, 0, 5, 4 };
    const int invalid = (int)0xc000000dU, mismatch = (int)0xc0000059U;
    unsigned int actual[8], target[8], op[8], i, field, last = 0;
    if (!current || !wanted || wanted->Basic.Size != sizeof(*wanted) || !types || (types & ~0xffU))
        return invalid;

    for (i = 0; i < 8; ++i) {
        op[i] = (unsigned int)(mask >> (3 * i)) & 7;
        if (!(types & (1U << i))) continue;
        if (i == 6 ? op[i] < 6 : !op[i] || op[i] > 5) return invalid;
    }

    actual[0] = current->Basic.Minor;
    actual[1] = current->Basic.Major;
    actual[2] = current->Basic.Build;
    actual[3] = current->Basic.Platform;
    actual[4] = current->ServicePackMinor;
    actual[5] = current->ServicePackMajor;
    actual[7] = current->ProductType;
    target[0] = wanted->Basic.Minor;
    target[1] = wanted->Basic.Major;
    target[2] = wanted->Basic.Build;
    target[3] = wanted->Basic.Platform;
    target[4] = wanted->ServicePackMinor;
    target[5] = wanted->ServicePackMajor;
    target[7] = wanted->ProductType;

    for (i = 0; i < sizeof(hierarchy) / sizeof(hierarchy[0]); ++i) {
        field = hierarchy[i];
        if (!(types & (1U << field))) continue;
        last = op[field];
        if (actual[field] == target[field]) continue;
        if (!versionMatches(actual[field], target[field], last)) return mismatch;
        last = 0;
        break;
    }
    if (last && !versionMatches(0, 0, last)) return mismatch;

    if (((types & 4) && !versionMatches(actual[2], target[2], op[2])) ||
        ((types & 8) && !versionMatches(actual[3], target[3], op[3])) ||
        ((types & 128) && !versionMatches(actual[7], target[7], op[7]))) return mismatch;
    if ((types & 64) &&
        ((op[6] == 6 && (current->SuiteMask & wanted->SuiteMask) != wanted->SuiteMask) ||
         (op[6] == 7 && wanted->SuiteMask && !(current->SuiteMask & wanted->SuiteMask))))
        return mismatch;
    return 0;
}

/* Require both live boundary exports to agree with a supported x86 split.
 * The boot option alone says nothing about the effective split. */
unsigned int WkXpNt4Range(unsigned int probe, unsigned int highest)
{
    if (probe == 0x7fff0000U && highest == probe - 1) return 0x80000000U;
    if (probe == 0xbfff0000U && highest == probe - 1) return 0xc0000000U;
    return 0;
}

/* XP DDK suite bits and later 6.00 bits, keyed by ProductOptions\ProductSuite. */
unsigned short WkXpSuiteBit(const unsigned short *text, unsigned int units, int ignoreCase)
{
    static const struct { const char *Name; unsigned short Bit; } suites[] = {
        { "Small Business", 0x0001 }, { "Enterprise", 0x0002 },
        { "BackOffice", 0x0004 }, { "Communication Server", 0x0008 }, { "Communications", 0x0008 },
        { "Terminal Server", 0x0010 }, { "Small Business(Restricted)", 0x0020 },
        { "EmbeddedNT", 0x0040 }, { "DataCenter", 0x0080 }, { "Data Center", 0x0080 },
        { "SingleUserTS", 0x0100 }, { "Personal", 0x0200 },
        { "Blade", 0x0400 }, { "EmbeddedRestricted", 0x0800 },
        { "Security Appliance", 0x1000 }, { "Storage Server", 0x2000 },
        { "Compute Server", 0x4000 }, { "Home Server", 0x8000 },
    };
    unsigned int j, n;
    for (j = 0; j < sizeof(suites) / sizeof(suites[0]); ++j) {
        const char *name = suites[j].Name;
        for (n = 0; n < units && name[n]; ++n) {
            unsigned int a = text[n], b = (unsigned char)name[n];
            if (ignoreCase) {
                if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
                if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
            }
            if (a != b) break;
        }
        if (n == units && !name[n]) return suites[j].Bit;
    }
    return 0;
}

int WkXpSuiteMask(const unsigned short *text, unsigned int bytes, unsigned int capacity,
                  unsigned short *mask)
{
    unsigned int units, i = 0, start;
    unsigned short result = 0;
    if (!text || !mask || !bytes || bytes > capacity || (bytes & 1)) return 0;
    units = bytes / sizeof(*text);
    if (text[units - 1]) return 0;
    while (i < units && text[i]) {
        start = i;
        while (i < units && text[i]) ++i;
        if (i + 1 >= units) return 0;
        result |= WkXpSuiteBit(text + start, i - start, 0);
        ++i;
    }
    while (i < units)
        if (text[i++]) return 0;
    *mask = result;
    return 1;
}
