/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "wkn6tpure.h"

static unsigned checks, failures;

#define CHECK(test) do { \
    ++checks; \
    if (!(test)) { ++failures; fprintf(stderr, "line %d: %s\n", __LINE__, #test); } \
} while (0)

static void descriptors(void)
{
    static const unsigned char ecm[] = {
        9, 2, 61, 0, 2, 2, 0, 0x80, 0,
        9, 4, 0, 0, 1, 2, 6, 0, 0,
        4, 0x24, 0x0f, 5,
        7, 5, 0x81, 3, 8, 0, 16,
        9, 4, 1, 0, 0, 10, 0, 0, 0,
        9, 4, 1, 1, 2, 10, 0, 0, 0,
        7, 5, 0x82, 2, 64, 0, 0,
        7, 5, 0x03, 2, 64, 0, 0
    };
    static const struct { unsigned offset; unsigned char value; } invalid[] = {
        { 0, 8 }, { 1, 1 }, { 9, 0 }, { 9, 1 }, { 9, 8 }, { 15, 2 },
        { 30, 2 }, { 31, 2 }, { 39, 2 }, { 40, 0 }, { 41, 0 },
        { 50, 3 }, { 54, 8 }, { 56, 0x83 }, { 57, 3 }
    };
    unsigned char config[sizeof(ecm)];
    WKN6T_CDC cdc;
    unsigned i;

    CHECK(Wkn6tFindCdc(ecm, sizeof(ecm), &cdc));
    CHECK(cdc.Control == 0 && cdc.ControlEndpoints == 1 && cdc.Data == 1);
    CHECK(cdc.DataIdleEndpoints == 0 && cdc.DataSetting == 1 && cdc.MacString == 5);
    for (i = 0; i < sizeof(ecm); ++i) CHECK(!Wkn6tFindCdc(ecm, i, &cdc));
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        memcpy(config, ecm, sizeof(config));
        config[invalid[i].offset] = invalid[i].value;
        CHECK(!Wkn6tFindCdc(config, sizeof(config), &cdc));
    }
    memcpy(config, ecm, sizeof(config));
    config[20] = 0x0e;
    CHECK(Wkn6tFindCdc(config, sizeof(config), &cdc) && cdc.MacString == 0);
}

static void wireLengths(void)
{
    CHECK(Wkn6tWireLength(0) == 0);
    CHECK(Wkn6tWireLength(13) == 0);
    CHECK(Wkn6tWireLength(14) == 60);
    CHECK(Wkn6tWireLength(59) == 60);
    CHECK(Wkn6tWireLength(60) == 60);
    CHECK(Wkn6tWireLength(63) == 63);
    CHECK(Wkn6tWireLength(64) == 65);
    CHECK(Wkn6tWireLength(65) == 65);
    CHECK(Wkn6tWireLength(128) == 129);
    CHECK(Wkn6tWireLength(1472) == 1473);
    CHECK(Wkn6tWireLength(1514) == 1514);
    CHECK(Wkn6tWireLength(1515) == 0);
    CHECK(Wkn6tWireLength((unsigned)-1) == 0);
}

int main(void)
{
    descriptors();
    wireLengths();
    printf("wkn6tpure: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
