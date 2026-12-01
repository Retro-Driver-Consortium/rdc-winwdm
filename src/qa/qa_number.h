/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef QA_NUMBER_H
#define QA_NUMBER_H
static int QaNumber(const char *arg, unsigned long min, unsigned long max, unsigned long *value)
{
    unsigned long n = 0, digit;
    if (!*arg) return 0;
    for (; *arg; ++arg) {
        if (*arg < '0' || *arg > '9') return 0;
        digit = *arg - '0';
        if (n > max / 10 || (n == max / 10 && digit > max % 10)) return 0;
        n = n * 10 + digit;
    }
    if (n < min) return 0;
    *value = n;
    return 1;
}
#endif
