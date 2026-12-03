/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Keep upstream text diagnostics and monitor messages. Some plain hex
 * dumps carry nonces or key bytes, even with wpa_debug_show_keys off. */
#include <stddef.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
static void upstream_hexdump(int, const char *, const void *, size_t);
static void upstream_hexdump_key(int, const char *, const void *, size_t);
static void upstream_hexdump_ascii(int, const char *, const void *, size_t);
static void upstream_hexdump_ascii_key(int, const char *, const void *, size_t);
#define wpa_hexdump upstream_hexdump
#define wpa_hexdump_key upstream_hexdump_key
#define wpa_hexdump_ascii upstream_hexdump_ascii
#define wpa_hexdump_ascii_key upstream_hexdump_ascii_key
#include <utils/wpa_debug.c>
#undef wpa_hexdump
#undef wpa_hexdump_key
#undef wpa_hexdump_ascii
#undef wpa_hexdump_ascii_key
#pragma GCC diagnostic pop

#define DROP_DUMP(name) \
    void wpa_##name(int level, const char *title, const void *buf, size_t len) \
    { (void) level; (void) title; (void) buf; (void) len; }

DROP_DUMP(hexdump)
DROP_DUMP(hexdump_key)
DROP_DUMP(hexdump_ascii)
DROP_DUMP(hexdump_ascii_key)
