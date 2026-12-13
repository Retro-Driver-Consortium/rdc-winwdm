/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <uchar.h>
#include "../host/hntversion.h"

#define TEXT(s) u##s, sizeof(u##s) / sizeof(char16_t) - 1
#define FIELD(f) (1U << (f))

static unsigned int registryBuild, registryReads;

static unsigned int queryBuild(void)
{
    ++registryReads;
    return registryBuild;
}

static void testBuildFallback(void)
{
    unsigned int image = WhVersionImageBuild(0x2c921d20, 0xc2000, 0xc519c), build;
    assert(image == 528);
    assert(WhVersionImageBuild(0x2c51c0e8, 0xc2000, 0xc967a) == 511);
    assert(WhVersionImageBuild(0x2c51c08a, 0xc5000, 0xca3d3) == 511);
    assert(WhVersionImageBuild(0x2e6a07f7, 0xbe000, 0xbcfce) == 807);
    assert(WhVersionImageBuild(0x2e6a0826, 0xbf000, 0xbc81d) == 807);
    assert(WhVersionImageBuild(0x2fc653bc, 0xbbb80, 0xcec3e) == 1057);
    assert(WhVersionImageBuild(0x2fc653e6, 0xbe800, 0xcb271) == 1057);
    assert(WhVersionImageBuild(0x3255a915, 0xd3fc0, 0xd90d0) == 1381);
    assert(WhVersionImageBuild(0x3255a937, 0xd80c0, 0xe76ab) == 1381);
    assert(WhVersionImageBuild(0x337546bf, 0xdf500, 0xe92eb) == 1381);
    assert(WhVersionImageBuild(0x337546ef, 0xe4080, 0xeabe4) == 1381);
    assert(WhVersionImageBuild(0x37e8005b, 0xe3700, 0xe5e5d) == 1381);
    assert(WhVersionImageBuild(0x37e80077, 0xe8600, 0xf52df) == 1381);
    assert(!WhVersionImageBuild(0x2c921d21, 0xc2000, 0xc519c));
    assert(!WhVersionImageBuild(0x2c921d20, 0xc2001, 0xc519c));
    assert(!WhVersionImageBuild(0x2c921d20, 0xc2000, 0xc519d));

    assert(!WhVersionResolveBuild(0, 0, NULL) && registryReads == 0);
    assert(!WhVersionResolveBuild(0, 0, queryBuild) && registryReads == 1);
    assert(WhVersionResolveBuild(0, image, queryBuild) == 528 && registryReads == 2);
    registryBuild = 511;
    assert(WhVersionResolveBuild(0, image, queryBuild) == 528 && registryReads == 3);
    build = WhVersionResolveBuild(0, 0, queryBuild);
    assert(build == 511 && registryReads == 4);
    registryBuild = 0;
    assert(WhVersionResolveBuild(build, 0, queryBuild) == 511 && registryReads == 4);
}

static void testSources(void)
{
    unsigned short major, minor;
    assert(WhVersionProduct(TEXT("WinNT")) == 1);
    assert(WhVersionProduct(TEXT("LanmanNT")) == 2);
    assert(WhVersionProduct(TEXT("SERVERNT")) == 3);
    assert(WhVersionProduct(TEXT("ServerNTx")) == 0);
    assert(WhVersionBuild(TEXT("807")) == 807);
    assert(!WhVersionBuild(TEXT("807x")) && !WhVersionBuild(TEXT("65536")));
    assert(WhVersionBuildLabel(TEXT("1.528.1 () (Release)")) == 528);
    assert(WhVersionBuildLabel(TEXT("1.511.1 (Checked) (Release)")) == 511);
    assert(!WhVersionBuildLabel(TEXT("1.528x.1 () (Release)")));
    assert(!WhVersionBuildLabel(TEXT("1.65536.1 () (Release)")));
    assert(!WhVersionBuildLabel(TEXT("1.528.1 ()")));
    assert(!WhVersionBuildLabel(TEXT("1.528.1 () (Release)junk")));
    WhVersionServicePack(TEXT("Service Pack 6a"), 0, 0, &major, &minor);
    assert(major == 6 && minor == 0);
    WhVersionServicePack(TEXT("service pack 4.2"), 0, 0, &major, &minor);
    assert(major == 4 && minor == 2);
    WhVersionServicePack(TEXT("Service Pack 5"), 1, 0x0301, &major, &minor);
    assert(major == 3 && minor == 1);
    WhVersionServicePack(TEXT("Service Pack 5"), 1, 0x10000, &major, &minor);
    assert(major == 5 && minor == 0);
    WhVersionServicePack(TEXT("Service Pack 65536"), 0, 0, &major, &minor);
    assert(!major && !minor);
    WhVersionServicePack(TEXT("Service Pack 5."), 0, 0, &major, &minor);
    assert(!major && !minor);
    WhVersionServicePack(NULL, 0, 0, 0, &major, &minor);
    assert(!major && !minor);
}

static void testConditions(void)
{
    WK_XP_VERSION_EX current = { { sizeof(WK_XP_VERSION_EX), 4, 10, 1381, 2, { 0 } },
                                 6, 10, 0x12, 3, 0 };
    WK_XP_VERSION_EX wanted = current;
    WK_XP_CONDITIONS mask = 0, majorGreater, chain;
    unsigned int major = FIELD(WhVerMajor), minor = FIELD(WhVerMinor), build = FIELD(WhVerBuild);
    unsigned int spMajor = FIELD(WhVerSpMajor), spMinor = FIELD(WhVerSpMinor);
    unsigned int platform = FIELD(WhVerPlatform), suite = FIELD(WhVerSuite), product = FIELD(WhVerProduct);
    unsigned int i;

    for (i = 0; i < WhVerCount; ++i)
        mask = WhVersionSetCondition(mask, FIELD(i), i == WhVerSuite ? WhVerAnd : WhVerEqual);
    assert((mask >> 63) == 1 && WhVersionSetCondition(mask, 0, 1) == 0);
    assert(WhVersionSetCondition(1, major | minor, 10) == (WH_VER_NEW_STYLE | 17));
    assert(WhVersionSetCondition(0, 1U << 10, 2) == (WK_XP_CONDITIONS)0xffffffff80000000ULL);
    assert(WhVersionSetCondition(0, 1U << 11, 3) == (WH_VER_NEW_STYLE | 6));
    assert(WhVersionCondition(7, 0) == 0 && WhVersionCondition(~(WK_XP_CONDITIONS)0, 1U << 22) == 0);
    assert(WhVersionCondition(WH_VER_NEW_STYLE, 1U << 21) == 1);
    assert(WhVersionCondition(mask, major | minor) == WhVerEqual);
    assert(WhVersionCheck(&current, &wanted, 0xff, mask) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, 0, mask) == WhVerInvalid);
    assert(WhVersionCheck(&current, &wanted, 0x100, mask) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, 0xff, mask | (1ULL << 24)) == WhVerSuccess);
    wanted.Basic.Size = sizeof(wanted.Basic);
    assert(WhVersionCheck(&current, &wanted, major, mask) == WhVerSuccess);
    majorGreater = WhVersionSetCondition(0, major, WhVerGreater);
    assert(WhVersionCheck(&current, &wanted, major, majorGreater) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, major, 0) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, spMinor, 0) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, platform, 0) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, build, 1U << 16) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, build, 7U << 16) == WhVerMismatch);

    wanted.Basic.Major = 3;
    wanted.Basic.Build = 1382;
    chain = WhVersionSetCondition(majorGreater, build, WhVerEqual);
    assert(WhVersionCheck(&current, &wanted, major | build, chain) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, major, mask) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, major, 2U << 4) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, major | minor | spMinor, majorGreater) == WhVerSuccess);
    wanted.Basic.Major = current.Basic.Major;
    wanted.Basic.Minor = 9;
    assert(WhVersionCheck(&current, &wanted, minor, WhVersionSetCondition(0, minor, WhVerGreater)) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, minor, 4U << 2) == WhVerSuccess);
    chain = WhVersionSetCondition(majorGreater, minor, WhVerLess);
    assert(WhVersionCheck(&current, &wanted, major | minor, chain) == WhVerMismatch);
    wanted.Basic.Minor = 10;
    wanted.ServicePackMajor = 7;
    assert(WhVersionCheck(&current, &wanted, spMajor, WhVerLess) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, major | spMajor, majorGreater) == WhVerMismatch);
    wanted.ServicePackMajor = 5;
    assert(WhVersionCheck(&current, &wanted, major | spMajor | spMinor, majorGreater) == WhVerSuccess);
    wanted.ServicePackMinor = 9;
    assert(WhVersionCheck(&current, &wanted, spMinor, WhVersionSetCondition(0, spMinor, WhVerLess)) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, major | spMinor, majorGreater) == WhVerMismatch);
    wanted.ServicePackMinor = 10;
    assert(WhVersionCheck(&current, &wanted, spMinor, WhVersionSetCondition(0, spMinor, WhVerGreater)) == WhVerMismatch);

    wanted.Basic.Build = 0xffffffffU;
    assert(WhVersionCheck(&current, &wanted, build, WhVersionSetCondition(0, build, WhVerGreater)) == WhVerSuccess);
    wanted.Basic.Platform = 1;
    assert(WhVersionCheck(&current, &wanted, platform, WhVersionSetCondition(0, platform, WhVerGreaterEqual)) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, platform, mask) == WhVerMismatch);
    wanted.ProductType = 1;
    assert(WhVersionCheck(&current, &wanted, product, mask) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, product, WhVersionSetCondition(0, product, WhVerGreater)) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, product, WhVerGreater) == WhVerSuccess);

    chain = WhVersionSetCondition(0, suite, WhVerOr);
    wanted.SuiteMask = 0x22;
    assert(WhVersionCheck(&current, &wanted, suite, mask) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, suite, chain) == WhVerSuccess);
    wanted.SuiteMask = 0x20;
    assert(WhVersionCheck(&current, &wanted, suite, chain) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, suite, WhVerOr) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, suite, (7U << 18) | WhVerOr) == WhVerMismatch);
    assert(WhVersionCheck(&current, &wanted, suite, mask & ~((WK_XP_CONDITIONS)7 << 18)) == WhVerInvalid);
    wanted.SuiteMask = current.SuiteMask;
    assert(WhVersionCheck(&current, &wanted, suite, WhVerAnd) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, suite, (7U << 18) | WhVerAnd) == WhVerMismatch);
    wanted.SuiteMask = 0;
    assert(WhVersionCheck(&current, &wanted, suite, 0) == WhVerSuccess);
    assert(WhVersionCheck(&current, &wanted, suite, chain) == WhVerSuccess);
}

int main(void)
{
    testBuildFallback();
    testSources();
    testConditions();
    puts("NT version facts, service packs and condition masks: ok");
    return 0;
}
