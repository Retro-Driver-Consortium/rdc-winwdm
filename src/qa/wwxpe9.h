/* Output of the 98-family guest probes (WWE9*.SYS): each line goes to the
 * debug console port 0xE9, one ULONG per line, CRLF ended.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WWXPE9_H
#define WWXPE9_H

static void E9Char(char c)
{
    __asm {
        mov dx, 0E9h
        mov al, c
        out dx, al
    }
}

static void E9Printf(const char *text, ULONG value)
{
    char digits[10];
    unsigned n = 0;
    for (; *text; ++text) {
        if (text[0] == '%' && text[1] == 'l' && text[2] == 'u') {
            do {
                digits[n++] = (char)('0' + value % 10);
                value /= 10;
            } while (value);
            do {
                E9Char(digits[--n]);
            } while (n);
            text += 2;
        } else {
            E9Char(*text);
        }
    }
}

static ULONG checks;
static ULONG failures;

#define BEGIN() E9Printf(PROBE ": begin\r\n", 0)
#define CHECK(test) do { \
    ++checks; \
    if (test) { \
        E9Printf(PROBE ": check %lu ok\r\n", checks); \
    } else { \
        ++failures; \
        E9Printf(PROBE ": check %lu FAIL\r\n", checks); \
    } \
} while (0)
#define LOG(label, value) E9Printf(PROBE ": " label "=%lu\r\n", (ULONG)(value))
#define FINISH() do { \
    LOG("failures", failures); \
    return failures == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL; \
} while (0)

#endif

