/* Host test of hapcfind.h: threads whose region count is a byte or a dword
 * at any place, beside fields that change on their own (record 0194).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { unsigned long Stamp, Checksum, Offset; unsigned char Width; } WH_APC_ID;
#include "../host/hapcfind.h"

#define CHECK(test) do { ++checks; if (!(test)) { printf("FAIL %s (offset %x width %u kind %u)\n", #test, place, width, kind); exit(1); } } while (0)
static unsigned checks, place, width, kind, calls;
static int depth;
static unsigned char thread[WH_APC_BYTES + 16], room[2 * WH_APC_BYTES];

static void add(unsigned at, unsigned bytes, int by)
{
    unsigned i;
    unsigned long v = 0;
    for (i = 0; i < bytes; ++i) v |= (unsigned long)thread[at + i] << (8 * i);
    v += (unsigned long)by;
    for (i = 0; i < bytes; ++i) thread[at + i] = (unsigned char)(v >> (8 * i));
}
static unsigned other(void) { return (place + 0x40) % (WH_APC_BYTES - 8) & ~3u; }
/* What else moves: 1 a clock count, 2 a count of calls, 3 a flag that is set
 * inside a region, 4 a second field that follows the first exactly. */
static void change(int by)
{
    ++calls;
    depth += by;
    add(place, width, -by);
    if (kind == 1) add(other(), 4, 1);
    if (kind == 2) add(other(), 1, -1);
    if (kind == 3) thread[other()] = (unsigned char)(depth ? 0xff : 0);
    if (kind == 4) add(other(), width, -by);
}
static void enter(void) { change(1); }
static void leave(void) { change(-1); }

int main(void)
{
    WH_APC_ID id;
    unsigned fill, inside;
    unsigned char was[sizeof(thread)];
    for (width = 1; width <= 4; width += 3)
        for (place = 0; place + width <= WH_APC_BYTES; place += width)
            for (kind = 0; kind < 5; ++kind)
                for (fill = 0; fill < 3; ++fill)
                    for (inside = 0; inside < 2; ++inside) {
                        unsigned i;
                        for (i = 0; i < sizeof(thread); ++i) thread[i] = (unsigned char)(fill == 2 ? i * 37 + 11 : fill ? 0xff : 0);
                        memset(thread + place, inside ? 0xff : 0, width);
                        if (kind == 4) memset(thread + other(), 0, 4);
                        memcpy(was, thread, sizeof(was));
                        depth = 0;
                        calls = 0;
                        id.Offset = 0xdead;
                        if (kind == 4) CHECK(!WhApcFind(thread, enter, leave, width, room, room + WH_APC_BYTES, &id));
                        else {
                            CHECK(WhApcFind(thread, enter, leave, width, room, room + WH_APC_BYTES, &id));
                            CHECK(id.Offset == place && id.Width == width);
                            /* The other release's width finds nothing or, for a
                             * dword count, its low byte: the caller must know. */
                            if (width == 1 && !inside) CHECK(!WhApcFind(thread, enter, leave, 4, room, room + WH_APC_BYTES, &id));
                        }
                        CHECK(!depth && calls >= 8);
                        CHECK(!memcmp(was + place, thread + place, width));
                    }
    /* A field that follows the region but starts at another value. */
    for (width = 1; width <= 4; width += 3) {
        place = 0x80; kind = 0;
        memset(thread, 0, sizeof(thread));
        thread[place] = 5;
        CHECK(!WhApcFind(thread, enter, leave, width, room, room + WH_APC_BYTES, &id));
    }
    /* A count nobody keeps. */
    width = 0; place = 0; kind = 1;
    memset(thread, 0, sizeof(thread));
    CHECK(!WhApcFind(thread, enter, leave, 1, room, room + WH_APC_BYTES, &id));
    printf("hapcfind: %u checks passed\n", checks);
    return 0;
}
