/* XP DDK RtlCharToInteger conversion shared with the native NDIS 5 shim.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKCHARINT_H
#define WINWDM_WKCHARINT_H

static int WkParseCharInteger(const char *text, unsigned int base, unsigned int *result)
{
    unsigned int value = 0, digit;
    int negative;
    if (base && base != 2 && base != 8 && base != 10 && base != 16)
        return 0;
    while (*text && (signed char)*text <= ' ') ++text;
    negative = *text == '-';
    if (negative || *text == '+') ++text;
    if (!base) {
        base = 10;
        if (*text == '0') {
            switch (text[1]) {
            case 'b': base = 2; break;
            case 'o': base = 8; break;
            case 'x': base = 16; break;
            }
            if (base != 10) text += 2;
        }
    }
    for (; *text; ++text) {
        unsigned int c = (unsigned char)*text;
        if (c >= 'a' && c <= 'f') c -= 'a' - 'A';
        if (c >= '0' && c <= '9') digit = (unsigned int)(c - '0');
        else if (c >= 'A' && c <= 'F') digit = (unsigned int)(c - 'A' + 10);
        else break;
        if (digit >= base) break;
        value = value * base + digit;
    }
    *result = negative ? 0u - value : value;
    return 1;
}

#endif
