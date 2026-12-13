/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKWDFX_IMAGE_H
#define WKWDFX_IMAGE_H

/* WDMHOST and the 9x WDM supplement validate the entry RVA and size
 * before using KMDF image metadata. */
static __inline int WkWdfImageMetadataValid(unsigned long entry, unsigned long size)
{
    return entry && entry < size && size <= 64UL * 1024 * 1024;
}

#endif
