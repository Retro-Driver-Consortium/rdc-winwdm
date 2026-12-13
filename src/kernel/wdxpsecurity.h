/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_XP_OWNED_SECURITY_H
#define WK_XP_OWNED_SECURITY_H

#include "wdmsd.h"

/* XP DDK wdm.h ObGetObjectSecurity: a borrowed, self-relative descriptor
 * is read-only and remains referenced until the matching release. An
 * allocated result has its own lifetime. The owner serializes the slot. */
static __inline void *WkXpBorrowSecurity(void *descriptor)
{
    if (descriptor) WkSdReference(descriptor, 1);
    return descriptor;
}

static __inline void WkXpReleaseSecurity(void *descriptor, int allocated,
                                         void (*freeCopy)(void *))
{
    if (!descriptor) return;
    if (allocated) freeCopy(descriptor);
    else WkSdDereference(descriptor, 1);
}

#endif
