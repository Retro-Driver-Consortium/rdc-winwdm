/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_9X_API_H
#define WK_XP_9X_API_H

/* XP DDK ntddk.h, PsGetVersion. XP copies its CSD string header by value.
 * On these targets the borrowed string is empty. */
static __inline BOOLEAN Wk9xGetVersion(ULONG minor, ULONG build, PULONG majorOut,
    PULONG minorOut, PULONG buildOut, PUNICODE_STRING csd)
{
    if (majorOut) *majorOut = 4;
    if (minorOut) *minorOut = minor;
    if (buildOut) *buildOut = build;
    if (csd) {
        csd->Length = 0;
        csd->MaximumLength = 0;
        csd->Buffer = NULL;
    }
    return FALSE;
}

/* XP ObGetObjectSecurity on an object with no descriptor. The DDK
 * requires both outputs; the matching release of NULL is a no-op. */
static __inline NTSTATUS Wk9xGetNoObjectSecurity(PVOID *descriptor, PBOOLEAN allocated)
{
    *descriptor = NULL;
    *allocated = FALSE;
    return STATUS_SUCCESS;
}

#endif