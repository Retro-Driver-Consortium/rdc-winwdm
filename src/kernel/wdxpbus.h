/* Legacy HAL reads over a native, prefix-only provider.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPBUS_H
#define WINWDM_WDXPBUS_H

typedef ULONG (NTAPI *WK_XP_BUS_READ)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG);

static ULONG WkXpReadBusPrefix(WK_XP_BUS_READ read, BUS_DATA_TYPE type, ULONG bus,
    ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    UCHAR header[64];
    PUCHAR dst = buffer;
    ULONG requested, got, i;

    if (!read || !buffer || !length) return 0;
    /* XP SP3 PC/AT HAL (RVA 2442) only dispatches CMOS reads at offset zero. */
    if (!offset) return read(type, bus, slot, buffer, length);
    /* XP DDK HalGetBusDataByOffset permits no incidental access to
     * device-specific registers. Only the common PCI header can be sliced. */
    if (type != PCIConfiguration || slot > 255 || offset >= sizeof(header)) return 0;
    if (length > sizeof(header) - offset) length = sizeof(header) - offset;
    requested = offset + length;
    got = read(type, bus, slot, header, requested);
    if (got > requested || got <= offset || got < 2 ||
        (header[0] == 0xff && header[1] == 0xff)) return 0;
    for (i = 0; i < got - offset; ++i) dst[i] = header[offset + i];
    return i;
}

#endif
