/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wdxpversion.h"

int main(void)
{
    struct {
        WK_XP_VERSION_EX Version;
        unsigned int Guard;
    } reply;
    WK_XP_VERSION_FACTS facts = { 5, 0, 2195, 2, NULL, 0, 4, 1, 0x102, 3, 1 };
    WK_XP_VERSION *basic = &reply.Version.Basic;
    unsigned short csd[127];
    unsigned int i;

    for (i = 0; i < sizeof(csd) / sizeof(csd[0]); ++i)
        csd[i] = (unsigned short)(0x400 + i);
    facts.Csd = csd;
    facts.CsdUnits = UINT_MAX;
    memset(&reply, 0xa5, sizeof(reply));
    basic->Size = sizeof(*basic);
    assert(WkXpGetVersion(&facts, basic) == 0);
    assert(basic->Size == 276 && basic->Major == 5 && basic->Minor == 0);
    assert(basic->Build == 2195 && basic->Platform == 2);
    assert(basic->Csd[0] == csd[0] && basic->Csd[126] == csd[126] && !basic->Csd[127]);
    for (i = sizeof(*basic); i < sizeof(reply); ++i)
        assert(((const unsigned char *)&reply)[i] == 0xa5);

    csd[1] = 0;
    basic->Size = sizeof(reply.Version);
    assert(WkXpGetVersion(&facts, basic) == 0);
    assert(basic->Size == 284 && basic->Csd[0] == csd[0] && !basic->Csd[1]);
    assert(!basic->Csd[2] && !basic->Csd[127]);
    assert(reply.Version.ServicePackMajor == 4 && reply.Version.ServicePackMinor == 1);
    assert(reply.Version.SuiteMask == 0x102 && reply.Version.ProductType == 3);
    assert(!reply.Version.Reserved && reply.Guard == 0xa5a5a5a5U);

    facts.Build = 1381;
    facts.Major = 4;
    facts.ProductType = 1;
    facts.CsdUnits = 0;
    assert(WkXpGetVersion(&facts, basic) == 0);
    assert(basic->Build == 1381 && basic->Major == 4 && !basic->Csd[0]);
    assert(reply.Version.ProductType == 1);

    facts.ExtendedAvailable = 0;
    basic->Build = 0;
    assert(WkXpGetVersion(&facts, basic) == (int)0xc00000bbU && basic->Build == 0);
    basic->Size = sizeof(*basic);
    assert(WkXpGetVersion(&facts, basic) == 0 && basic->Build == 1381);
    basic->Size++;
    basic->Build = 0;
    assert(WkXpGetVersion(&facts, basic) == (int)0xc000000dU && basic->Build == 0);
    assert(WkXpGetVersion(&facts, NULL) == (int)0xc000000dU);
    basic->Size = sizeof(*basic);
    assert(WkXpGetVersion(NULL, basic) == (int)0xc00000bbU && basic->Build == 0);
    puts("XP version buffers: ok");
    return 0;
}
