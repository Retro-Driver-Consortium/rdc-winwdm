/* The legacy Microsoft KMDF registration, one predicate for the boot
 * publisher (kmdf/wkwdfboot.c) and for WKWDFX's route write (design record
 * 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes"), so that
 * the two can never disagree.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFLEGACY_H
#define WINWDM_WKWDFLEGACY_H

#include "wkwdfroute.h"

/* A reader's answer for one step: the step found its item, found none (the
 * key or value absent, or a value of another type or longer than the
 * predicate reads), or failed and kept its own status. */
enum { WK_WDF_LEGACY_FOUND, WK_WDF_LEGACY_NONE, WK_WDF_LEGACY_FAILED };

/* "wdf01000" and its terminator. */
#define WK_WDF_LEGACY_SERVICE_CHARS 9

typedef struct {
    void *Context;
    unsigned Width;     /* 1 for an ANSI reader, 2 for the kernel's UTF-16 */
    /* Opens KmdfLibrary\Versions\1 and reads its REG_SZ Service into text,
     * at most WK_WDF_LEGACY_SERVICE_CHARS characters; *chars is the count
     * read, terminator included. */
    int (*ReadService)(void *context, void *text, unsigned *chars);
    /* Opens the Wdf01000 service key. */
    int (*ServiceKey)(void *context);
} WK_WDF_LEGACY_READER;

/* Microsoft's registration is KmdfLibrary\Versions\1 naming Wdf01000 and
 * the Wdf01000 service key present; anything else, malformed or partial
 * forms included, is none (WK_WDF_OFF). Returns nonzero with *route set, or
 * zero when a read failed (the reader keeps its status). */
static __inline int WkWdfLegacyRoute(const WK_WDF_LEGACY_READER *reader, int *route)
{
    unsigned short text[WK_WDF_LEGACY_SERVICE_CHARS];
    unsigned chars = 0;
    int read;

    *route = WK_WDF_OFF;
    read = reader->ReadService(reader->Context, text, &chars);
    if (read != WK_WDF_LEGACY_FOUND)
        return read == WK_WDF_LEGACY_NONE;
    if (!WkWdfRouteEqual(text, chars, reader->Width, "wdf01000"))
        return 1;
    read = reader->ServiceKey(reader->Context);
    if (read != WK_WDF_LEGACY_FOUND)
        return read == WK_WDF_LEGACY_NONE;
    *route = WK_WDF_MICROSOFT;
    return 1;
}

#endif
