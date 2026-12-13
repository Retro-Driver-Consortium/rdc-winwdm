/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_IMAGE_SECTIONS_H
#define WK_VXD_IMAGE_SECTIONS_H

#include "vxd_host.h"
#include "wkpe.h"

BOOLEAN WkImageSectionsAdd(PUCHAR base, ULONG bytes, ULONG pages,
    const IMAGE_SECTION_HEADER *sections, ULONG count);
VOID WkLoaderReleaseImagePages(ULONG pages);
BOOLEAN WkImageSectionsRetire(ULONG pages);
extern const WK_EXPORT WkImageSectionExports[];

#endif
