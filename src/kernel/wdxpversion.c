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
