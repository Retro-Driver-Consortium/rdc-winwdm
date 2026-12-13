/* Import families that need a single owner in the controlled 9x loader.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXPROUTE_H
#define WK_WDXPROUTE_H

#define WK_XP_LOG_FAMILY   0x007U
#define WK_XP_QUEUE_FAMILY 0x3f8U
#define WK_XP_LOG_ALLOC    0x001U
#define WK_XP_LOG_FREE     0x004U
#define WK_XP_QUEUE_LIFE   0x018U
#define WK_XP_QUEUE_START  0x0e0U
#define WK_XP_QUEUE_ATTRS  0x100U

static unsigned WkXpFamilyName(const char *name)
{
    static const char * const names[] = {
        "IoAllocateErrorLogEntry", "IoWriteErrorLogEntry", "IoFreeErrorLogEntry",
        "IoCreateDevice", "IoDeleteDevice", "IoStartPacket", "IoStartNextPacket",
        "IoStartNextPacketByKey", "IoSetStartIoAttributes", "IoCancelIrp"
    };
    unsigned i;
    if (!name) return 0;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const char *a = name, *b = names[i];
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == *b) return 1U << i;
    }
    return 0;
}

static int WkXpFamilyPlan(unsigned seen, unsigned foreign, int ordinal, unsigned *route)
{
    *route = 0;
    if (seen & WK_XP_LOG_FREE) *route |= WK_XP_LOG_FAMILY;
    if (seen & WK_XP_QUEUE_ATTRS) *route |= WK_XP_QUEUE_FAMILY;
    if (!*route) return 1;
    if (ordinal || (foreign & *route)) return 0;
    if ((*route & WK_XP_LOG_FAMILY) && !(seen & WK_XP_LOG_ALLOC)) return 0;
    if ((*route & WK_XP_QUEUE_FAMILY) &&
        ((seen & WK_XP_QUEUE_LIFE) != WK_XP_QUEUE_LIFE || !(seen & WK_XP_QUEUE_START))) return 0;
    return 1;
}
#endif
