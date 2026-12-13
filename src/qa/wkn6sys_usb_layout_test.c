/* Compile the tap URB declarations with Windows type widths on i386 and AMD64.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef unsigned char UCHAR;
typedef unsigned short USHORT;
typedef int LONG;
typedef unsigned int ULONG;
typedef void *PVOID;
typedef struct _MDL *PMDL;
typedef struct _IRP *PIRP;
typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink, *Blink;
} LIST_ENTRY;

#define C_ASSERT(e) _Static_assert((e), #e)
#include "../ndis/wkn6sys_usb.h"
