/* WINUSB v4 isochronous positions, in USB frames, for hosted clients.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HISO_H
#define WH_HISO_H

static unsigned int WhIsoEndpoint(unsigned int address)
{
    return (address & 15) + ((address & 0x80) ? 16 : 0);
}

/* WINUSB winusbcli.h v4 speed values: full 0, low 1, high 2, super 3.
 * USB 2.0 section 9.6.6 and USB 3.x endpoint descriptors specify the
 * isochronous interval in frames or microframes, as powers of two.
 * A fractional frame cannot be expressed by the bridge's URB field. */
static unsigned int WhIsoFrameSpan(unsigned int speed, unsigned int interval, unsigned int packets)
{
    unsigned int slots;
    if (!interval || interval > 16 || speed == 1 || speed > 3) return 0;
    slots = packets << (interval - 1);
    if (speed == 0) return slots;
    return slots % 8 == 0 ? slots / 8 : 0;
}
#endif
