/* Pieces of the host that touch nothing of the system, for the build host's
 * test (qa/hpure_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HPURE_H
#define WINWDM_HPURE_H

/* The number of an interface link, \DosDevices\WDMIF<number>, and nothing
 * else; FALSE (0) for any other text. */
static inline int WhInterfaceNumber(const unsigned short *text, unsigned long chars, unsigned long *number)
{
    static const char prefix[] = "\\DOSDEVICES\\WDMIF";
    unsigned long i, n = 0, value = 0;
    if (!text) return 0;
    for (i = 0; prefix[i]; ++i) {
        unsigned short c;
        if (i >= chars) return 0;
        c = text[i];
        if (c >= 'a' && c <= 'z') c = (unsigned short)(c - 32);
        if (c != (unsigned char)prefix[i]) return 0;
    }
    for (; i < chars; ++i, ++n) {
        if (n == 9 || text[i] < '0' || text[i] > '9') return 0;
        value = value * 10 + (text[i] - '0');
    }
    if (!n) return 0;
    *number = value;
    return 1;
}
#endif
