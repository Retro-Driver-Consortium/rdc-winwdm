/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RTSHA256_H
#define RTSHA256_H
#include <stddef.h>
void WkSha256(const void *data, size_t size, unsigned char digest[32]);
#endif
