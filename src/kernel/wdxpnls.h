/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_NLS_H
#define WK_XP_NLS_H

#include "wkcc.h"

/* XP DDK ntddk.h, RtlOemToUnicodeN / RtlMultiByteToUnicodeN /
 * RtlUnicodeToMultiByteN. The native conversion owns the active tables.
 * Use the native x86 ULONG width even in a 64-bit host fixture. */
#if defined(_MSC_VER)
#define WK_XP_NTAPI __stdcall
#elif defined(__i386__)
#define WK_XP_NTAPI __attribute__((stdcall))
#else
#define WK_XP_NTAPI
#endif

typedef int (WK_XP_NTAPI *WK_XP_DECODE)(unsigned short *, unsigned int,
    unsigned int *, const char *, unsigned int);
typedef int (WK_XP_NTAPI *WK_XP_ENCODE)(char *, unsigned int, unsigned int *,
    const unsigned short *, unsigned int);

static __inline int WkXpLeadByte(WK_XP_DECODE decode, unsigned char byte, int *lead)
{
    char input[2];
    unsigned short output[2];
    unsigned int bytes = 0;
    input[0] = (char)byte;
    input[1] = 'A';
    if (!decode || decode(output, sizeof(output), &bytes, input, sizeof(input)) < 0 ||
        (bytes != sizeof(*output) && bytes != sizeof(output)))
        return 0;
    *lead = bytes == sizeof(*output);
    return 1;
}

static __inline int WkXpOemTag(WK_XP_DECODE decode, unsigned char *tag)
{
    unsigned int i;
    int lead, any = 0;
    for (i = 0; i < 256; ++i) {
        if (!WkXpLeadByte(decode, (unsigned char)i, &lead)) return 0;
        any |= lead;
    }
    *tag = (unsigned char)any;
    return 1;
}

static __inline int WkXpByteCase(WK_XP_DECODE decode, WK_XP_ENCODE encode,
    unsigned short (WK_CDECL *upcase)(unsigned short), unsigned char result[5])
{
    unsigned int i, bytes;
    unsigned short unit;
    char input, output[2];
    int lead;
    for (i = 0; i < 5; ++i) {
        input = (char)(0x7b + i);
        result[i] = (unsigned char)input;
        if (!encode || !WkXpLeadByte(decode, (unsigned char)input, &lead)) return 0;
        if (lead) continue;
        bytes = 0;
        if (decode(&unit, sizeof(unit), &bytes, &input, 1) < 0 ||
            bytes != sizeof(unit)) return 0;
        unit = upcase(unit);
        bytes = 0;
        if (encode(output, sizeof(output), &bytes, &unit, sizeof(unit)) < 0 ||
            (bytes != 1 && bytes != 2)) return 0;
        if (bytes == 1) result[i] = (unsigned char)output[0];
    }
    return 1;
}
#endif
