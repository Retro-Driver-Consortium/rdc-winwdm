/* Synchronous Win16 to Win32 NetDi request, with no embedded pointers.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* WK_N6_ROUTE asks whether the caller's thread may run the deep steps;
 * it needs only the header and answers with the WK_N6_ROUTE_* bits below.
 * It reads the process image and the TIB and calls nothing that thunks
 * down to 16-bit code. */
enum { WK_N6_INSTALL = 1, WK_N6_CAPTURE, WK_N6_CANCEL, WK_N6_END_UNDO,
       WK_N6_ROUTE };
enum { WK_N6_OK, WK_N6_FAILED, WK_N6_BAD_REQUEST, WK_N6_NO_HELPER,
       WK_N6_REPAIR, WK_N6_UNDO_NATIVE, WK_N6_CAPTURED };
/* WK_N6_ROUTE's answer: the room in the low bits, then the flags. Every
 * answer carries WK_N6_ROUTE_VALID; without it the caller defers. */
#define WK_N6_ROOM_MASK 0x1FFFFFFFUL
#define WK_N6_ROOM_UNKNOWN WK_N6_ROOM_MASK
#define WK_N6_ROUTE_VALID 0x20000000UL
#define WK_N6_ROUTE_RUNDLL 0x40000000UL
#define WK_N6_ROUTE_DEFER 0x80000000UL
#define WK_N6_ABI_VERSION 1
#define WK_N6_ENTRY "WkN6Adopt32V1"

typedef struct {
    unsigned char version;
    unsigned char size[2];
    char operation;
    char fresh;
    unsigned char undoMutex[4];
    char instance[5];
    char identity[256];
    char inf[256];
    char section[256];
} WkN6Request;

/* The versioned export rejects old callers before they can pass a layout
 * without this fixed byte header. Check it before copying the body. */
#ifdef WK_N6_VALIDATE_REQUEST
static int wkN6RequestHeader(const WkN6Request *request)
{
    return request && request->version == WK_N6_ABI_VERSION &&
        request->size[0] + 256U * request->size[1] == sizeof(*request);
}

static int wkN6RequestFields(const WkN6Request *request)
{
    unsigned i;
    for (i = 0; i < 4; ++i)
        if (request->instance[i] < '0' || request->instance[i] > '9') return 0;
    if (request->instance[4] || !request->identity[0] ||
        !memchr(request->identity, 0, sizeof(request->identity))) return 0;
    if (request->operation == WK_N6_INSTALL)
        return (request->fresh == 0 || request->fresh == 1) &&
            request->inf[0] && memchr(request->inf, 0, sizeof(request->inf)) &&
            request->section[0] && memchr(request->section, 0, sizeof(request->section));
    return request->operation == WK_N6_CAPTURE || request->operation == WK_N6_CANCEL ||
        request->operation == WK_N6_END_UNDO;
}
#endif
