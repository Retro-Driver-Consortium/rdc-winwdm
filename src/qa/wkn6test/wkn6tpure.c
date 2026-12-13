/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6tpure.h"

/* The Ethernet configuration of QEMU's usb-net, as in WKWLTEST.
 * The active data alternate must belong to the idle data interface.
 */
int Wkn6tFindCdc(const unsigned char *config, unsigned length, WKN6T_CDC *cdc)
{
    unsigned i, size;
    int control = 0, idle = 0, active = 0, bulkIn = 0, bulkOut = 0;
    int inControl = 0;
    WKN6T_CDC found = { 0, 0, 0, 0, 0, 0 };

    if (length < 9 || config[0] != 9 || config[1] != 2 ||
        length != (config[2] | ((unsigned)config[3] << 8))) return 0;
    for (i = 9; i < length; i += size) {
        const unsigned char *d = config + i;
        size = d[0];
        if (size < 2 || size > length - i) return 0;
        if (d[1] == 4) {
            if (size < 9) return 0;
            if (active == 1) active = bulkIn && bulkOut ? 2 : 0;
            inControl = d[3] == 0 && d[5] == 2 && d[6] == 6;
            if (inControl) {
                control = 1;
                found.Control = d[2];
                found.ControlEndpoints = d[4];
            }
            if (d[5] == 10 && d[3] == 0 && !idle) {
                idle = 1;
                found.Data = d[2];
                found.DataIdleEndpoints = d[4];
            }
            if (!active && idle && d[5] == 10 && d[2] == found.Data && d[3] && d[4] == 2) {
                active = 1;
                found.DataSetting = d[3];
                bulkIn = bulkOut = 0;
            }
        } else if (inControl && d[1] == 0x24 && size >= 4 && d[2] == 0x0f) {
            found.MacString = d[3];
        } else if (active == 1 && d[1] == 5 && size >= 7 && (d[3] & 3) == 2) {
            if (d[2] & 0x80) bulkIn = 1;
            else bulkOut = 1;
        }
    }
    if (!control || !idle || !active || !bulkIn || !bulkOut ||
        found.ControlEndpoints > 2 || found.DataIdleEndpoints > 2) return 0;
    *cdc = found;
    return 1;
}

unsigned Wkn6tWireLength(unsigned length)
{
    if (length < WKN6T_FRAME_MIN || length > WKN6T_FRAME_MAX) return 0;
    if (length < 60) length = 60;
    /* usb-net treats a full final USB packet as an unfinished frame. */
    return length + (length % 64 == 0);
}
