/* The system's module list (ZwQuerySystemInformation class 11, SystemModuleInformation), read on every NT.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Windows 2000 answers a size probe with no buffer (NULL, 0) with STATUS_INFO_LENGTH_MISMATCH and no size;
 * only a buffer that holds the count is told the list's size (issue 0009, design record 0124). XP and later
 * answer both. So the size is asked with a buffer of one ULONG, the list read into that size with room for
 * modules loaded between the calls, and a list that is still longer read again at the size the system gives
 * (or twice the last, if it gives none), a bounded number of times.
 *
 * The including file supplies the kernel's declarations (ntddk.h or its host stand-in) and may define
 * WK_MODQUERY_FREE(list, tag) where its image frees pool by tag only. Callers run at PASSIVE_LEVEL (paged pool).
 */
#ifndef WK_MODQUERY_H
#define WK_MODQUERY_H

typedef NTSTATUS (NTAPI *WK_MODQUERY_ROUTINE)(ULONG, PVOID, ULONG, PULONG);

#define WK_MODQUERY_CLASS 11
#define WK_MODQUERY_SLACK 0x1000UL       /* 14 entries of 284 bytes (x86), 13 of 296 (x64) */
#define WK_MODQUERY_FIRST 0x4000UL       /* the first guess when the system gives no size at all */
#define WK_MODQUERY_LIMIT 0x100000UL     /* no list is read into more than 1 MB (about 3500 modules) */
#define WK_MODQUERY_TRIES 4

#ifndef WK_MODQUERY_FREE
#define WK_MODQUERY_FREE(list, tag) ExFreePool(list)
#endif

/* The list in paged pool from TAG, which the caller frees, with the bytes the system wrote in *SIZE (at least
 * HEADER, at most the allocation); or NULL with *STATUS saying why. A success whose length is not in that range
 * (none given, or more than the buffer) is refused, so no byte the system did not write is read as the list. The
 * caller still checks the count against *SIZE. */
static PVOID WkModQueryList(WK_MODQUERY_ROUTINE query, ULONG header, ULONG tag, PULONG size, NTSTATUS *status)
{
    ULONG count = 0, bytes = 0, capacity, returned, tries;
    NTSTATUS result;
    PVOID list;

    *size = 0;
    result = query(WK_MODQUERY_CLASS, &count, sizeof(count), &bytes);
    if (!NT_SUCCESS(result) && result != STATUS_INFO_LENGTH_MISMATCH) {
        *status = result;
        return NULL;
    }
    if (bytes < header) bytes = WK_MODQUERY_FIRST;
    for (tries = 0; tries < WK_MODQUERY_TRIES; ++tries) {
        if (bytes > WK_MODQUERY_LIMIT) {
            result = STATUS_INSUFFICIENT_RESOURCES;
            break;
        }
        /* The slack, as far as the bound leaves room for it. */
        capacity = bytes > WK_MODQUERY_LIMIT - WK_MODQUERY_SLACK ? WK_MODQUERY_LIMIT : bytes + WK_MODQUERY_SLACK;
        list = ExAllocatePoolWithTag(PagedPool, capacity, tag);
        if (!list) {
            result = STATUS_INSUFFICIENT_RESOURCES;
            break;
        }
        returned = 0;
        result = query(WK_MODQUERY_CLASS, list, capacity, &returned);
        if (NT_SUCCESS(result) && returned >= header && returned <= capacity) {
            *size = returned;
            *status = result;
            return list;
        }
        WK_MODQUERY_FREE(list, tag);
        if (NT_SUCCESS(result)) {
            result = STATUS_INFO_LENGTH_MISMATCH;   /* a length the list cannot have */
            break;
        }
        if (result != STATUS_INFO_LENGTH_MISMATCH) break;
        if (returned > capacity) {
            bytes = returned;
        } else if (capacity < WK_MODQUERY_LIMIT) {
            /* No size given: twice the last buffer, the bound the last. */
            bytes = capacity > WK_MODQUERY_LIMIT / 2 ? WK_MODQUERY_LIMIT : capacity * 2;
        } else {
            result = STATUS_INSUFFICIENT_RESOURCES;
            break;
        }
    }
    *status = result;
    return NULL;
}

#endif
