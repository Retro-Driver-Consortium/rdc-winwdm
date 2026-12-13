/* NDIS 5.1 packet copy over the buffer accessors of each backend.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_NDIS_PACKET_SAFE_H
#define WK_NDIS_PACKET_SAFE_H

typedef void (__stdcall *WKN_SAFE_QUERY)(PMDL, PVOID *, unsigned *, unsigned);

static void WkNdisCopyPacketSafe(PMDL dst, unsigned dstOffset, unsigned bytes,
    PMDL src, unsigned srcOffset, unsigned *done, unsigned priority,
    WKN_SAFE_QUERY query, void *(*next)(void *))
{
    PVOID dstAddress = NULL, srcAddress = NULL;
    unsigned dstLength = 0, srcLength = 0;

    *done = 0;
    while (dst && src && bytes) {
        unsigned count, i;
        PUCHAR to, from;

        if (!dstAddress) {
            query(dst, &dstAddress, &dstLength, priority);
            if (!dstAddress) break;
        }
        if (!srcAddress) {
            query(src, &srcAddress, &srcLength, priority);
            if (!srcAddress) break;
        }
        /* XP stops on a failed map even if the starting offset would
         * skip that buffer. */
        if (dstOffset >= dstLength) {
            dstOffset -= dstLength;
            dst = next(dst);
            dstAddress = NULL;
            continue;
        }
        if (srcOffset >= srcLength) {
            srcOffset -= srcLength;
            src = next(src);
            srcAddress = NULL;
            continue;
        }

        count = dstLength - dstOffset;
        if (count > srcLength - srcOffset) count = srcLength - srcOffset;
        if (count > bytes) count = bytes;
        to = (PUCHAR)dstAddress + dstOffset;
        from = (PUCHAR)srcAddress + srcOffset;
        for (i = 0; i < count; ++i) to[i] = from[i];
        *done += count;
        bytes -= count;
        dstOffset += count;
        srcOffset += count;
    }
}

#endif
