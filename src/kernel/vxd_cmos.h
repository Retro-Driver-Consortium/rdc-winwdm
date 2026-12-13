/* XP PC/AT HAL CMOS bus data on the uniprocessor VMM backend.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_CMOS_H
#define WINWDM_VXD_CMOS_H

/* XP DDK ntddk.h declares the Cmos bus-data selector. XP SP3 PC/AT
 * HAL RVAs 2442 and 246e reject nonzero Offset. At zero Offset the
 * transfer routines (RVAs 09a0 and 0a06) use SlotNumber as the index.
 * Keep the whole index/data sequence atomic with respect to RTC interrupts.
 */
static ULONG vxdCmosTransfer(ULONG bank, ULONG index, PVOID buffer,
    ULONG length, BOOLEAN write)
{
    PUCHAR bytes = buffer;
    ULONG capacity, done, token;
    USHORT dataPort;

    if (!buffer || !length || bank > 1) return 0;
    capacity = bank ? 0x10000UL : 0x100UL;
    if (index >= capacity) return 0;
    if (length > capacity - index) length = capacity - index;
    dataPort = bank ? 0x76 : 0x71;
    token = WkPlatDisable();
    for (done = 0; done < length; ++done, ++index) {
        if (bank) {
            WkPlatPortWrite(0x74, 1, index & 0xff);
            WkPlatPortWrite(0x75, 1, index >> 8);
        } else {
            WkPlatPortWrite(0x70, 1, index);
        }
        if (write)
            WkPlatPortWrite(dataPort, 1, bytes[done]);
        else
            bytes[done] = (UCHAR)WkPlatPortRead(dataPort, 1);
    }
    WkPlatRestore(token);
    return done;
}

#endif
