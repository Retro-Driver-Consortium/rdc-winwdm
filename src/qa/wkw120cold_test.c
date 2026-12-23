/* Host tests for build selection and the DOS path components used on the 98 family.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "wkw120cold.h"

#define CHECK(expr) do { ++checks; if (!(expr)) { \
    printf("FAIL line %d: %s\n", __LINE__, #expr); ++failures; } } while (0)

int main(void)
{
    static const WK_COLD_BUILD builds[] = {
        { .Build = "H98PELD1" },
        { .Build = "ME.1" },
        { 0 }
    };
    static const char *const invalid[] = {
        "", "..", "CON.X", "LPT2", "LONGER123.SYS", "FILE.LONG", "FILE.", "A/B", "A B"
    };
    const char path[] = "SYS.123\\DRIVERS";
    unsigned i, checks = 0, failures = 0;

    CHECK(WkColdEdition(0x040a, 10, 2222));
    CHECK(WkColdEdition(0x045a, 90, 3000));
    CHECK(WkColdEdition(0x040a, 10, 1998));
    CHECK(WkColdEdition(0xff04040aUL, 10, 1998));
    CHECK(!WkColdEdition(0x040a, 10, 1999));
    CHECK(!WkColdEdition(0x040a, 10, 2183));
    CHECK(!WkColdEdition(0x040a, 10, 2223));
    CHECK(!WkColdEdition(0x0400, 10, 1998));
    CHECK(!WkColdEdition(0x045a, 10, 1998));
    CHECK(!WkColdEdition(0x040a, 90, 1998));
    CHECK(!WkColdEdition(0x045a, 90, 2222));
    CHECK(!WkColdEdition(0x040a, 0, 0));
    CHECK(WkColdSelect(builds, "h98peld1") == &builds[0]);
    CHECK(WkColdSelect(builds, "me.1") == &builds[1]);
    CHECK(!WkColdSelect(builds, "NEWBUILD"));
    CHECK(!WkColdSelect(builds, "ME.1\\X"));
    CHECK(WkColdComponent(path) == path + sizeof("SYS.123") - 1);
    for (i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
        CHECK(!WkColdComponent(invalid[i]));

    printf("wkw120cold_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
