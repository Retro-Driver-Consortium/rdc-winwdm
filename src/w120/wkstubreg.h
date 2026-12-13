/* Registry state for an adopted NT driver's image.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKSTUBREG_H
#define WKSTUBREG_H

#define WK_STUB_NAME_BYTES 512

typedef struct {
    WCHAR Parameters[512];
    WCHAR Name[WK_STUB_NAME_BYTES / sizeof(WCHAR)];
} WK_STUB_REGISTRY;

BOOLEAN WkStubSavePath(WK_STUB_REGISTRY *registry, PUNICODE_STRING path);
VOID WkStubRestoreImage(WK_STUB_REGISTRY *registry, const char *stub);

#endif
