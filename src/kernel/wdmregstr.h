/* The registry string types and the normalization of a native query's data
 * (record 0040, 4.6): a string may arrive without the terminators readers
 * rely on, or with an odd byte length. Pure and shared, so the host test
 * holds both cases directly.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_REG_STR_H
#define WK_REG_STR_H
#define WK_REG_NONE 0
#define WK_REG_SZ 1
#define WK_REG_EXPAND_SZ 2
#define WK_REG_MULTI_SZ 7
static BOOLEAN regIsString(ULONG type) { return type == WK_REG_SZ || type == WK_REG_EXPAND_SZ || type == WK_REG_MULTI_SZ; }
/* Write the terminators into the room queryOne reserves and refuse an odd
 * byte length, so that the walk never reads past the data it is given. */
static NTSTATUS regNormalize(ULONG type, PWSTR data, ULONG bytes, PULONG outBytes)
{
    ULONG chars;
    if (!regIsString(type)) { *outBytes = bytes; return STATUS_SUCCESS; }
    if (bytes & 1) return STATUS_INVALID_BUFFER_SIZE;
    chars = bytes / sizeof(WCHAR);
    if (!chars || data[chars - 1]) data[chars++] = 0;
    if (type == WK_REG_MULTI_SZ && (chars < 2 || data[chars - 2])) data[chars++] = 0;
    *outBytes = chars * sizeof(WCHAR);
    return STATUS_SUCCESS;
}
#endif
