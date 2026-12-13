/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkw120thprint.h"

#define WK_THREAD_PRINT_REFUSAL "WKW120: thread provider refused "
#include "wkw120thprint_data.h"

WK_STATIC_ASSERT(sizeof(wkThreadPrints) / sizeof(wkThreadPrints[0]) == WK_THREAD_PRINT_COUNT);

static void wkMaskThreadBytes(unsigned char *mask, unsigned offset, unsigned count)
{
    while (count && offset < WK_THREAD_PRINT_BYTES) {
        mask[offset++] = 1;
        --count;
    }
}

static unsigned wkThreadPrintMismatch(const unsigned char *reference, const unsigned char *bytes)
{
    unsigned char mask[WK_THREAD_PRINT_BYTES];
    unsigned i, mismatch = WK_THREAD_PRINT_BYTES;
    /* A window may end partway through an absolute address. */
    const unsigned compared = WK_THREAD_PRINT_BYTES - 3;

    for (i = 0; i < WK_THREAD_PRINT_BYTES; ++i)
        mask[i] = 0;

    /* The probe captures byte windows, so scan every offset and combine
     * overlapping exclusions. Live bytes can never widen the mask. */
    for (i = 0; i < WK_THREAD_PRINT_BYTES; ++i) {
        if (reference[i] == 0xE8 || reference[i] == 0xE9)
            wkMaskThreadBytes(mask, i + 1, 4);
        if (reference[i] == 0xC0 && i >= 3)
            wkMaskThreadBytes(mask, i - 3, 4);
        if (reference[i] == 0xCD && i + 1 < WK_THREAD_PRINT_BYTES && reference[i + 1] == 0x20) {
            /* VMM can rewrite a dynalink to an indirect call in place. */
            if (i < compared && i < mismatch) {
                if (bytes[i] != 0xCD && bytes[i] != 0xFF)
                    mismatch = i;
                else if (i + 1 < compared && bytes[i + 1] != (bytes[i] == 0xCD ? 0x20 : 0x15))
                    mismatch = i + 1;
            }
            wkMaskThreadBytes(mask, i, 6);
        }
    }
    for (i = 0; i < compared && i < mismatch; ++i)
        if (!mask[i] && bytes[i] != reference[i])
            return i;
    return mismatch;
}

static char *wkThreadPrintText(char *out, const char *text)
{
    while (*text)
        *out++ = *text++;
    return out;
}

static char *wkThreadPrintHex(char *out, WK_W120_THREAD_WORD value, unsigned digits)
{
    static const char hex[] = "0123456789ABCDEF";

    while (digits)
        *out++ = hex[(value >> (--digits * 4)) & 0xF];
    return out;
}

static void wkLogThreadPrint(WK_W120_THREAD_PRINT_LOG log, unsigned slot,
    WK_W120_THREAD_WORD address, unsigned offset, const unsigned char *bytes)
{
    char line[sizeof(WK_THREAD_PRINT_REFUSAL " offset=unavailable live= address=0x\r\n") +
        sizeof(wkThreadPrints[0].Name) + 2 * (WK_THREAD_PRINT_BYTES + sizeof(address))];
    char *out;
    unsigned i;

    out = wkThreadPrintText(line, WK_THREAD_PRINT_REFUSAL);
    out = wkThreadPrintText(out, wkThreadPrints[slot].Name);
    out = wkThreadPrintText(out, " offset=");
    if (bytes) {
        if (offset >= 10)
            *out++ = (char)('0' + offset / 10);
        *out++ = (char)('0' + offset % 10);
        out = wkThreadPrintText(out, " live=");
        for (i = 0; i < WK_THREAD_PRINT_BYTES; ++i)
            out = wkThreadPrintHex(out, bytes[i], 2);
    } else {
        out = wkThreadPrintText(out, "unavailable live=unavailable");
    }
    out = wkThreadPrintText(out, " address=0x");
    out = wkThreadPrintHex(out, address, 2 * sizeof(address));
    wkThreadPrintText(out, "\r\n");
    out[2] = '\0';
    log(line);
}

int WkW120CheckThreadPrint(unsigned profile,
    const WK_W120_THREAD_WORD addresses[WK_THREAD_PRINT_COUNT], WK_THREAD_PRINT_READ read,
    WK_W120_THREAD_PRINT_LOG log)
{
    unsigned index, i;
    unsigned char bytes[WK_THREAD_PRINT_BYTES];
    int accepted = 1;

    if (profile == WKW120_THREAD_SE)
        index = 0;
    else if (profile == WKW120_THREAD_ME)
        index = 1;
    else {
        if (log) log(WK_THREAD_PRINT_REFUSAL "unknown profile\r\n");
        return 0;
    }

    for (i = 0; i < WK_THREAD_PRINT_COUNT; ++i) {
        WK_W120_THREAD_WORD address = addresses[i];
        unsigned mismatch;

        if (address < WK_THREAD_PRINT_FIRST || address > WK_THREAD_PRINT_END - WK_THREAD_PRINT_BYTES ||
            !read(address, bytes)) {
            if (log) wkLogThreadPrint(log, i, address, 0, NULL);
            accepted = 0;
            continue;
        }
        mismatch = wkThreadPrintMismatch(wkThreadPrints[i].Bytes[index], bytes);
        if (mismatch != WK_THREAD_PRINT_BYTES) {
            if (log) wkLogThreadPrint(log, i, address, mismatch, bytes);
            accepted = 0;
        }
    }
    return accepted;
}
