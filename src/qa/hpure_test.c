/* Host test of the driver host's pieces that touch nothing of the system
 * (src/host/hpure.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/hpure.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int number(const char *text, unsigned long *value)
{
    unsigned short wide[64];
    unsigned long n = 0;
    while (text[n]) { wide[n] = (unsigned char)text[n]; ++n; }
    return WhInterfaceNumber(wide, n, value);
}

int main(void)
{
    unsigned long v = 77;
    unsigned char copies[4][32];
    const unsigned char values[4] = { 17, 30, 19, 27 };
    int i;
    CHECK(number("\\DosDevices\\WDMIF0", &v) && v == 0);
    CHECK(number("\\dosdevices\\wdmif123456789", &v) && v == 123456789);
    v = 77;
    /* What a link is not: each was taken for interface 0 or a wrong number. */
    CHECK(!number("\\DosDevices\\WDMIF", &v) && !number("\\DosDevices\\OTHER00", &v) && !number("\\DosDevices\\WDMIF1x", &v));
    CHECK(!number("\\DosDevices\\WDMIF1\\ref", &v) && !number("\\DosDevices\\WDMIF1234567890", &v) && !number("\\DosDevices\\WDM", &v));
    CHECK(!WhInterfaceNumber(NULL, 20, &v) && v == 77);
    for (i = 0; i < 4; ++i) {
        memset(copies[i], 5, 32);
        copies[i][20] = values[i];
        copies[i][8] = (unsigned char)(i * 3);
    }
    CHECK(WhFollowingByte(copies[0], 32, 16, values, 4) == 20);
    CHECK(WhFollowingByte(copies[0], 32, 21, values, 4) == 0);          /* none */
    for (i = 0; i < 4; ++i) copies[i][4] = values[i];
    CHECK(WhFollowingByte(copies[0], 32, 16, values, 4) == 20);         /* before the first */
    for (i = 0; i < 4; ++i) copies[i][25] = values[i];
    CHECK(WhFollowingByte(copies[0], 32, 16, values, 4) == 0);          /* two: not told apart */
    copies[3][25] = 1;
    CHECK(WhFollowingByte(copies[0], 32, 16, values, 4) == 20);
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the driver host's pure pieces: interface links, the byte that follows.\n", checks);
    return 0;
}
