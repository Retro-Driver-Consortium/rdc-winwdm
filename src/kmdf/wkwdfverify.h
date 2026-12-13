/* Hash check shared by the KMDF owner and its carrier host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFVERIFY_H
#define WINWDM_WKWDFVERIFY_H

#include "../rt/rtsha256.h"

#define WK_WDF_BAD_HASH ((NTSTATUS)0xc0000428L)

static NTSTATUS verifyImageHash(const UCHAR *file, ULONG bytes, const UCHAR expected[32])
{
    UCHAR digest[32];
    WkSha256(file, bytes, digest);
    return RtlCompareMemory(digest, expected, sizeof(digest)) == sizeof(digest)
         ? STATUS_SUCCESS : WK_WDF_BAD_HASH;
}

#endif
