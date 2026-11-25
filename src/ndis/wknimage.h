/* The copy of a driver image that NT 3.1's translator runs from (design
 * record 0030, section 3.7; question 280): the image found from an address
 * inside it, its size, and its base relocations applied to a copy at
 * another address. Plain C over bytes, so that the build host's test reads
 * the same code.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNIMAGE_H
#define WINWDM_WKNIMAGE_H

#define WKN_IMAGE_PAGE 0x1000UL
#define WKN_IMAGE_SCAN 256UL             /* pages looked back for the headers: 1 MB */

/* SizeOfImage of the PE32 image whose headers start at base, or 0 when
 * base does not start one. */
unsigned long WkImageSize(const unsigned char *base);

/* The image that holds inside: the nearest page at or below it that starts
 * a PE32 image whose size reaches past inside, or 0. Reads only pages from
 * that one up to inside's, which lie in the image. */
const unsigned char *WkImageBase(const unsigned char *inside);

/* Applies image's base relocations to its copy, which was made of the image
 * as loaded and now lies delta bytes from it: each HIGHLOW site moved by
 * delta, ABSOLUTE entries skipped. Nonzero on success; 0 for another type
 * or a block outside the image, the copy then not to be run. */
int WkImageRelocate(unsigned char *image, unsigned long size, unsigned long delta);

#endif
