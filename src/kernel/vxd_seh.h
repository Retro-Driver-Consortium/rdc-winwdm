/* Whether an image uses structured exceptions (vxd_seh.c; design record 0007).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_SEH_H
#define WINWDM_VXD_SEH_H

#define WK_SEH_NONE      0
#define WK_SEH_STORES    1                /* code that stores at FS:[0]; where: its RVA */
#define WK_SEH_TABLE     2                /* a SafeSEH table; where: the load configuration's RVA */
#define WK_SEH_BAD_IMAGE 3

int WkSehScan(const unsigned char *file, unsigned long size, unsigned long *where);

/* The descriptor of the chain's segment (design record 0007, section 4,
 * step 2), the two doublewords _Allocate_GDT_Selector takes, in the
 * processor's layout: base the block's linear address, limit 4 KB less 1,
 * byte granular, present, ring 0, data read and write, 32-bit. */
#define WK_SEH_BLOCK_LIMIT 0xfffUL
#define WK_SEH_ACCESS 0x92UL
#define WK_SEH_BIG 0x4UL                  /* D/B; G clear */
static __inline unsigned long WkSehDescriptorHigh(unsigned long base)
{
    return (base & 0xff000000UL) | (WK_SEH_BIG << 20) | (WK_SEH_ACCESS << 8) | ((base >> 16) & 0xffUL);
}
static __inline unsigned long WkSehDescriptorLow(unsigned long base)
{
    return ((base & 0xffffUL) << 16) | WK_SEH_BLOCK_LIMIT;
}
#endif
