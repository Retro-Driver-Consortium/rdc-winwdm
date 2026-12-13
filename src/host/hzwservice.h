/* NT x86 native service identification (design record 0107).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HZWSERVICE_H
#define WH_HZWSERVICE_H

#define WH_ZW_STUB_BYTES 14
#define WH_ZW_ANCHORS 4

typedef struct {
    ULONG Slot;
    ULONG Address;
} WH_ZW_ANCHOR;

static __inline VOID WhEncodeZw(UCHAR *stub, ULONG index, UCHAR argumentBytes)
{
    stub[0] = 0xb8;
    stub[1] = (UCHAR)index;
    stub[2] = (UCHAR)(index >> 8);
    stub[3] = (UCHAR)(index >> 16);
    stub[4] = (UCHAR)(index >> 24);
    stub[5] = 0x8d; stub[6] = 0x54; stub[7] = 0x24; stub[8] = 0x04;
    stub[9] = 0xcd; stub[10] = 0x2e;
    stub[11] = 0xc2; stub[12] = argumentBytes; stub[13] = 0;
}

static __inline BOOLEAN WhDecodeZw(const UCHAR *stub, UCHAR argumentBytes, ULONG *slot)
{
    UCHAR expected[WH_ZW_STUB_BYTES];
    ULONG index, i;
    index = stub[1] | ((ULONG)stub[2] << 8) | ((ULONG)stub[3] << 16) | ((ULONG)stub[4] << 24);
    if (index >= 0x1000) return 0; /* Only the primary service table. */
    WhEncodeZw(expected, index, argumentBytes);
    for (i = 0; i < WH_ZW_STUB_BYTES; ++i)
        if (stub[i] != expected[i]) return 0;
    *slot = index;
    return 1;
}

static __inline BOOLEAN WhFindZwSlot(const ULONG *data, ULONG words,
                                    const WH_ZW_ANCHOR *anchors, ULONG target, ULONG *slot)
{
    ULONG first = anchors[0].Slot, last = anchors[3].Slot;
    ULONG base, entry, found = 0;
    unsigned i;
    BOOLEAN matched = 0;

    if (!target || last >= 0x1000 || last >= words) return 0;
    for (i = 0; i < WH_ZW_ANCHORS; ++i)
        if (!anchors[i].Address || (i && anchors[i].Slot <= anchors[i - 1].Slot)) return 0;

    for (base = 0; base < words - last; ++base) {
        if (data[base + first] != anchors[0].Address) continue;
        for (i = 1; i < WH_ZW_ANCHORS; ++i)
            if (data[base + anchors[i].Slot] != anchors[i].Address) break;
        if (i != WH_ZW_ANCHORS) continue;
        if (matched) return 0;
        matched = 1;
        for (entry = anchors[2].Slot + 1; entry < last; ++entry) {
            if (data[base + entry] != target) continue;
            if (found) return 0;
            found = entry;
        }
    }
    if (!found) return 0;
    *slot = found;
    return 1;
}
#endif
