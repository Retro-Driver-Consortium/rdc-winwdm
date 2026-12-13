/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wdxpversion.h"

static void versionConditions(void)
{
    const int mismatch = (int)0xc0000059U, invalid = (int)0xc000000dU;
    WK_XP_VERSION_EX current = { { sizeof(current), 5, 0, 2195, 2, { 0 } },
                                  4, 1, 0x102, 3, 0 };
    WK_XP_VERSION_EX wanted = { { sizeof(wanted), 4, 99, 2195, 2, { 0 } },
                                 0, 0, 0, 0, 0 };
    WK_XP_CONDITIONS mask = WkXpSetCondition(0, 2, 3);
    WK_XP_CONDITIONS high = (WK_XP_CONDITIONS)1 << 63;
    unsigned short suite;
    const unsigned short registrySuite[] = { 'E','n','t','e','r','p','r','i','s','e',0,0 };
    mask = WkXpSetCondition(mask, 1, 3);
    mask = WkXpSetCondition(mask, 4, 1);
    mask = WkXpSetCondition(mask, 8, 1);
    assert(mask == (high | 603));
    assert(WkXpSetCondition(high | mask, 0x80, 1) == (high | mask | (1U << 21)));
    assert(WkXpSetCondition(mask, 0, 3) == 0);
    assert(WkXpSetCondition(0, 3, 9) == (high | 8));
    assert(WkXpSetCondition(0, 0x102, 9) == (high | (1U << 24)));
    assert(WkXpSetCondition(mask, 0x100, 3) == (mask | (3U << 24)));
    assert(WkXpSetCondition(0, 0x400, 1) == (high | (1U << 30)));
    assert(WkXpSetCondition(0, 0x400, 2) == 0xffffffff80000000ULL);
    assert(WkXpSetCondition(0, 0x800, 9) == (high | 2));
    assert(WkXpSetCondition(mask, 8, 8) == mask);
    assert(WkXpVerifyVersion(&current, &wanted, 15, mask) == 0);
    wanted.Basic.Major = 5;
    assert(WkXpVerifyVersion(&current, &wanted, 15, mask) == mismatch);
    wanted.Basic.Minor = 0;
    assert(WkXpVerifyVersion(&current, &wanted, 15, mask) == 0);
    wanted.Basic.Build++;
    assert(WkXpVerifyVersion(&current, &wanted, 15, mask) == mismatch);
    assert(WkXpVerifyVersion(&current, &wanted, 15, 0) == invalid);
    assert(WkXpVerifyVersion(&current, &wanted, 0x100, mask) == invalid);
    assert(WkXpVerifyVersion(NULL, &wanted, 15, mask) == (int)0xc00000bbU);
    assert(WkXpVerifyVersion(&current, &wanted, 2, 6U << 3) == invalid);
    assert(WkXpVerifyVersion(&current, &wanted, 0, mask) == invalid);
    assert(WkXpVerifyVersion(&current, NULL, 15, mask) == invalid);

    wanted.Basic.Minor = 1;
    assert(WkXpVerifyVersion(&current, &wanted, 3, (3U << 3) | 4U) == mismatch);
    assert(WkXpVerifyVersion(&current, &wanted, 3, (1U << 3) | 4U) == 0);
    wanted.Basic.Minor = 0;
    wanted.Basic.Major = 4;
    assert(WkXpVerifyVersion(&current, &wanted, 3, (3U << 3) | 4U) == 0);
    wanted.Basic.Major = 5;
    assert(WkXpVerifyVersion(&current, &wanted, 0x23, (2U << 3) | 1U | (4U << 15)) == 0);
    assert(WkXpVerifyVersion(&current, &wanted, 2, 2U << 3) == 0);
    assert(WkXpVerifyVersion(&current, &wanted, 2, 4U << 3) == 0);
    wanted.ServicePackMajor = 4;
    assert(WkXpVerifyVersion(&current, &wanted, 0x23, (2U << 3) | 1U | (4U << 15)) == 0);
    assert(WkXpVerifyVersion(&current, &wanted, 0x33,
                            (2U << 3) | 1U | (4U << 15) | (4U << 12)) == 0);
    wanted.ServicePackMinor = 1;
    assert(WkXpVerifyVersion(&current, &wanted, 0x33,
                            (2U << 3) | 1U | (4U << 15) | (4U << 12)) == mismatch);

    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 0) == 0);
    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 7U << 18) == 0);
    wanted.SuiteMask = 0x103;
    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 1U << 18) == invalid);
    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 6U << 18) == mismatch);
    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 7U << 18) == 0);
    wanted.SuiteMask = 0x100;
    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 6U << 18) == 0);
    wanted.SuiteMask = 0x1;
    assert(WkXpVerifyVersion(&current, &wanted, 0x40, 7U << 18) == mismatch);
    wanted.ProductType = 3;
    assert(WkXpVerifyVersion(&current, &wanted, 0x80, 1U << 21) == 0);
    wanted.ProductType = 1;
    assert(WkXpVerifyVersion(&current, &wanted, 0x80, 1U << 21) == mismatch);
    wanted.Basic.Size = sizeof(wanted.Basic);
    assert(WkXpVerifyVersion(&current, &wanted, 15, mask) == invalid);

    assert(WkXpSuiteMask(registrySuite, sizeof(registrySuite), sizeof(registrySuite), &suite));
    assert(suite == 2);
    {
        static const unsigned short aliases[] =
            u"Communication Server\0Communications\0DataCenter\0Data Center\0"
            u"EmbeddedRestricted\0Security Appliance\0Home Server\0";
        static const unsigned short folded[] = u"data center";
        unsigned short alias_mask;
        assert(WkXpSuiteMask(aliases, sizeof(aliases), sizeof(aliases), &alias_mask));
        assert(alias_mask == 0x9888);
        assert(WkXpSuiteBit(folded, 11, 1) == 0x80);
        assert(WkXpSuiteBit(folded, 11, 0) == 0);
        assert(WkXpSuiteBit(folded, 10, 1) == 0);
    }
    assert(!WkXpSuiteMask(registrySuite, sizeof(registrySuite) - 2, sizeof(registrySuite), &suite));
    assert(!WkXpSuiteMask(registrySuite, sizeof(registrySuite) - 1, sizeof(registrySuite), &suite));
    assert(!WkXpSuiteMask(registrySuite, sizeof(registrySuite), 0, &suite) && suite == 2);
    assert(WkXpNt4Range(0x7fff0000, 0x7ffeffff) == 0x80000000);
    assert(WkXpNt4Range(0xbfff0000, 0xbffeffff) == 0xc0000000);
    assert(!WkXpNt4Range(0xbfff0000, 0x7ffeffff));
    assert(!WkXpNt4Range(0, 0));
}

static void reportedFacts(void)
{
    static const unsigned int levels[] = { 0x100, 0x105, 0x110, 0x120, 0x130, 0x600 };
    static const unsigned int ntddi[] = { 0x05000000, 0x05000000, 0x05000000,
        0x05010000, 0x05020000, 0x06010000 };
    static const unsigned int builds[] = { 2195, 2195, 2195, 2600, 3790, 7601 };
    unsigned int i;
    WK_XP_VERSION_EX current = { .Basic.Size = sizeof(current) }, wanted;
    WK_XP_CONDITIONS strict = WkXpSetCondition(WkXpSetCondition(0, 2, 2), 1, 2);

    assert(WkXpGetVersion(WkXpFactsForWdm(0x600), &current.Basic) == 0);
    wanted = current;
    assert(Wk600VerifyVersion(&current, &wanted, 3, strict) == (int)0xc0000059U);
    --wanted.Basic.Minor;
    assert(Wk600VerifyVersion(&current, &wanted, 3, strict) == 0);
    wanted.ServicePackMajor = 2;
    assert(Wk600VerifyVersion(&current, &wanted, 32, WkXpSetCondition(0, 32, 1)) == (int)0xc0000059U);
    assert(Wk600VerifyVersion(&current, &wanted, 32, 0) == (int)0xc000000dU);

    for (i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        const WK_XP_VERSION_FACTS *facts = WkXpFactsForWdm(levels[i]);
        assert(WkXpNtDdiForWdm(levels[i]) == ntddi[i]);
        assert(facts->Major == ntddi[i] >> 24 && facts->Minor == ((ntddi[i] >> 16) & 255));
        assert(facts->Build == builds[i] && facts->Platform == 2 && facts->ProductType == 1);
        assert(facts->ServicePackMajor == (i == 5) && facts->ServicePackMinor == 0);
    }
}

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
    versionConditions();
    reportedFacts();
    puts("XP version buffers and conditions: ok");
    return 0;
}
