/* Native active-processor masks from identified x86 kernels (record 0098).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_ACTIVE_H
#define WH_ACTIVE_H

static ULONG WhActiveMaskRva(ULONG stamp, ULONG checksum)
{
    static const struct { ULONG Stamp, Checksum, Mask; } images[] = {
        { 0x2c51c0e8, 0x000c967a, 0xa9430 },
        { 0x2c921d20, 0x000c519c, 0xa9430 },
        { 0x2c51c08a, 0x000ca3d3, 0xab920 },
        { 0x2e6a07f7, 0x000bcfce, 0x9da70 },
        { 0x2e6a0826, 0x000bc81d, 0x9f440 },
        { 0x2fc653bc, 0x000cec3e, 0x4032c },
        { 0x2fc653e6, 0x000cb271, 0x42ae4 },
        { 0x3255a915, 0x000d90d0, 0x47570 },
        { 0x3255a937, 0x000e76ab, 0x4aeb0 },
        { 0x337546bf, 0x000e92eb, 0x48e50 },
        { 0x337546ef, 0x000eabe4, 0x4c750 },
        { 0x37e8005b, 0x000e5e5d, 0x4a6f0 },
        { 0x37e80077, 0x000f52df, 0x4e1e0 }
    };
    ULONG i;
    for (i = 0; i < sizeof(images) / sizeof(images[0]); ++i)
        if (images[i].Stamp == stamp && images[i].Checksum == checksum)
            return images[i].Mask;
    return 0;
}

typedef KAFFINITY (NTAPI *WH_QUERY_ACTIVE)(VOID);

static KAFFINITY WhActiveMaskValue(WH_QUERY_ACTIVE native, const volatile KAFFINITY *data)
{
    if (native) return native();
    return data ? *data : 0;
}

#endif
