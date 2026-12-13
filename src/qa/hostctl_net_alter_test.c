/*
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define main hostctlTestMain
#include "hostctl_test.c"
#undef main

int main(int argc, char **argv)
{
    Image vendor, companion;

    build(&vendor, NULL, 0);
    buildCompanion(&companion, &vendor, 0);
    /* Keep the carried header valid so only the byte comparison can refuse it. */
    companion.bytes[COMPANION_RAW + COMPANION_START + vendor.size - 1] ^= 1;
    if (HcCompanionMatches(vendor.bytes, vendor.size, companion.bytes, companion.size) !=
        HC_COMPANION_INVALID) {
        puts("FAIL: accepted changed bytes in a valid companion extent");
        return 1;
    }
    return hostctlTestMain(argc, argv);
}
