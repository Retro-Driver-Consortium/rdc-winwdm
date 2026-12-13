
/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wdxp9xversion.h"
#include "../kernel/wdxpversion.h"
#include "../host/hproduct.h"

static const char *version, *suffix;
static unsigned long valueType;
static int opens, closes, queries, failOpen;

static long WK_CDECL openKey(unsigned long root, const char *name, unsigned long *key)
{
    assert(root == 0x80000002UL);
    assert(!strcmp(name, "Software\\Microsoft\\Windows\\CurrentVersion"));
    ++opens;
    *key = 42;
    return failOpen;
}

static long WK_CDECL query(unsigned long key, const char *name, unsigned long *reserved,
                  unsigned long *type, void *data, unsigned long *bytes)
{
    const char *value;
    assert(key == 42 && !reserved);
    ++queries;
    if (!strcmp(name, "VersionNumber")) value = version;
    else {
        assert(!strcmp(name, "SubVersionNumber"));
        value = suffix;
    }
    if (!value) return 2;
    if (strlen(value) >= *bytes) return 234;
    *bytes = strlen(value) + 1;
    *type = valueType;
    memcpy(data, value, *bytes);
    return 0;
}

static long WK_CDECL closeKey(unsigned long key)
{
    assert(key == 42);
    ++closes;
    return 0;
}

int main(void)
{
    static const unsigned short workstation[] = { 'W','i','n','N','T',0 };
    static const unsigned short advanced[] = { 'L','A','N','M','A','N','N','T',0 };
    static const unsigned short server[] = { 's','e','r','v','e','r','n','t',0 };
    static const unsigned short unknown[] = { 'W','i','n','N','T',0,0 };
    static const char *const invalid[] = { "4.10.", "4.10.22222x", "5.10.2222", "4.1x.2222",
                                           "4.1012222", "4.10.22z2" };
    WK_XP_VERSION_FACTS facts;
    WK_XP_VERSION_EX reply;
    unsigned i, minor;
    assert(WhProductType(workstation, sizeof(workstation)) == WH_PRODUCT_WORKSTATION);
    assert(WhProductType(advanced, sizeof(advanced)) == WH_PRODUCT_SERVER);
    assert(WhProductType(server, sizeof(server)) == WH_PRODUCT_SERVER);
    assert(WhProductType(unknown, sizeof(unknown)) == WH_PRODUCT_UNKNOWN);
    assert(WhProductType(workstation, sizeof(workstation) - 1) == WH_PRODUCT_UNKNOWN);
    assert(WhProductType(workstation, sizeof(workstation) - 2) == WH_PRODUCT_UNKNOWN);
    assert(WhProductType(workstation, 0) == WH_PRODUCT_UNKNOWN);

    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
        assert(!Wk9xReadBuild(invalid[i], strlen(invalid[i]) + 1, &minor));
    valueType = 1;
    version = "4.00.950";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 950 && minor == 0);
    assert(Wk9xWin95Build("", 1) == 950);
    assert(Wk9xWin95Build("C", 2) == 1214);
    assert(!Wk9xWin95Build(" Bx", 4));
    assert(!Wk9xWin95Build("?", 2));
    assert(!Wk9xWin95Build("B", 1));
    assert(!Wk9xWin95Build("", 0));
    suffix = "B";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 1111 && minor == 0);
    suffix = " C ";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 1214 && minor == 3);
    suffix = " A";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 950 && minor == 0);
    suffix = " malformed ";
    assert(!Wk9xQueryVersion(openKey, query, closeKey, &minor));
    version = "4.00.1111";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 1111 && minor == 0);
    version = "4.03.1212";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 1212 && minor == 3);
    version = "4.03.1214";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 1214 && minor == 3);
    version = "4.10.2222";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 2222 && minor == 10);
    version = "4.90.3000";
    assert(Wk9xQueryVersion(openKey, query, closeKey, &minor) == 3000 && minor == 90);
    valueType = 4;
    assert(!Wk9xQueryVersion(openKey, query, closeKey, &minor));
    valueType = 1;
    version = NULL;
    assert(!Wk9xQueryVersion(openKey, query, closeKey, &minor));
    failOpen = 1;
    assert(!Wk9xQueryVersion(openKey, query, closeKey, &minor));
    assert(opens == 13 && closes == 12 && queries == 17);
    {
        unsigned short csd[WK_9X_CSD_CAPACITY];
        failOpen = 0;
        version = "4.03.1214";
        suffix = " C ";
        assert(Wk9xQueryVersionAndCsd(openKey, query, closeKey, &minor, csd) == 1214);
        WkXp9xVersionFacts(&facts, minor, 1214, csd);
        reply.Basic.Size = sizeof(reply);
        assert(WkXpGetVersion(&facts, &reply.Basic) == 0);
        assert(reply.Basic.Csd[0] == ' ' && reply.Basic.Csd[1] == 'C' && !reply.Basic.Csd[3]);
    }
    WkXp9xVersionFacts(&facts, 3, 1214, NULL);
    reply.Basic.Size = sizeof(reply);
    assert(WkXpGetVersion(&facts, &reply.Basic) == 0);
    assert(reply.Basic.Major == 4 && reply.Basic.Minor == 3 && reply.Basic.Build == 1214);
    assert(reply.Basic.Platform == 1 && !reply.Basic.Csd[0]);
    assert(!reply.ServicePackMajor && !reply.ServicePackMinor && !reply.SuiteMask);
    assert(reply.ProductType == 1 && !reply.Reserved);
    puts("wdxp9xversion_test: registry version, product type and refusal paths passed");
    return 0;
}
