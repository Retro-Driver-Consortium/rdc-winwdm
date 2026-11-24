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
#endif
