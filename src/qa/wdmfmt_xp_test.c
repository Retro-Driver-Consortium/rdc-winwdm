/* XP x86 diagnostic formatter readings, with each variadic word on the
 * same stack layout as the reference exports.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "../kernel/wdmfmt.h"

enum { AB, AU, WB, WU, D };

static unsigned checks, failures;

static unsigned ansi1252(unsigned short c, unsigned char bytes[2])
{
    bytes[0] = c == 0x20ac ? 0x80 :
        c < 256 && (c < 0x80 || c >= 0xa0) ? (unsigned char)c : '?';
    return 1;
}

static unsigned short wide1252(unsigned char c)
{
    return c == 0x80 ? 0x20ac : c;
}

static void check(unsigned id, int kind, size_t capacity, int expected,
                  const char *bytes, size_t length, const void *format, ...)
{
    unsigned short buffer[950];
    int wide = kind == WB || kind == WU;
    WK_FMT_OUTPUT output = { wide ? NULL : (unsigned char *)buffer,
        wide ? buffer : NULL, capacity, 0, WK_FMT_XP, ansi1252, wide1252 };
    WK_FMT_FORMAT spec = { wide ? NULL : format, wide ? format : NULL };
    size_t used;
    int result;
    va_list args;

    memset(buffer, 0x7e, sizeof(buffer));
    va_start(args, format);
    if (kind == D) {
        used = WkDebugFormat((char *)buffer, capacity, WK_FMT_DEBUG | WK_FMT_XP,
                             NULL, format, args, ansi1252);
        result = 0;
    } else {
        wkFmtFormat(&output, spec, args);
        used = output.Used < capacity ? output.Used + 1 : capacity;
        used *= wide ? sizeof(buffer[0]) : 1;
        result = wkFmtFinish(&output);
    }
    va_end(args);

    ++checks;
    if (result != expected || used != length || memcmp(buffer, bytes, length) ||
        (used < sizeof(buffer) && ((unsigned char *)buffer)[used] != 0x7e)) {
        ++failures;
        printf("FAIL XP formatter row %u kind %d: return %d/%d, bytes %lu/%lu\n",
               id, kind, result, expected, (unsigned long)used, (unsigned long)length);
    }
}

int main(void)
{
    static const unsigned char narrow[16] = "Ab\351CD";
    static const unsigned short wide[12] = { 65, 98, 233, 67, 68, 0 };
    static const unsigned char anbuf[] = { 65, 0, 66, 233, 0, 0 };
    static const unsigned short unbuf[] = { 65, 0, 66, 233, 67, 0 };
    static const WK_FMT_ANSI an = { 4, 5, anbuf }, az = { 4, 5, NULL };
    static const WK_FMT_WIDE un = { 9, 10, unbuf }, uz = { 8, 10, NULL };
    const WK_FMT_ANSI *ansi = &an, *nullAnsi = &az;
    const WK_FMT_WIDE *unicode = &un, *nullWide = &uz;

#define BYTES(literal) literal, sizeof(literal) - 1
#include "wdmfmt_xp_rows.inc"
#undef BYTES
    printf("XP formatter: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
