/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RTSHA256_H
#define RTSHA256_H
#include <stddef.h>
void WkSha256(const void *data, size_t size, unsigned char digest[32]);
/* The same digest taken in pieces, for a file read a buffer at a time. */
typedef struct {
    unsigned int state[8];
    unsigned char tail[64];
    size_t used, size;
} WK_SHA256;
void WkSha256Start(WK_SHA256 *c);
void WkSha256Add(WK_SHA256 *c, const void *data, size_t size);
void WkSha256End(WK_SHA256 *c, unsigned char digest[32]);
#endif
