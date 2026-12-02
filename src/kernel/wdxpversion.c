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
    /* The SDK specifies one call per attribute. Leave an invalid selector
     * alone so it cannot change conditions already set for other fields. */
    if (!type || type > 0x80 || (type & (type - 1)) || condition > 7)
        return mask;
    while (type > 1) {
        type >>= 1;
        shift += 3;
    }
    return mask | ((unsigned int)condition << shift);
}

static int versionMatches(unsigned int actual, unsigned int wanted, unsigned int condition)
{
    switch (condition) {
    case 1: return actual == wanted;
    case 2: return actual > wanted;
    case 3: return actual >= wanted;
    case 4: return actual < wanted;
    case 5: return actual <= wanted;
    }
    return 0;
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
