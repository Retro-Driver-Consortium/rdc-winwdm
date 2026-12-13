/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_DXP_MEMORY_H
#define WK_DXP_MEMORY_H

/* XP DDK ntddk.h (see record 0063, section 7.4). The XP SP3 I/O mapper
 * consumes the low byte and translates the six selectors to three types. */
#define WK_VIDEO_UC 0
#define WK_VIDEO_WB 1
#define WK_VIDEO_WC 2
#define WK_VIDEO_INVALID 3

static __inline ULONG WkXpVideoCache(ULONG type)
{
    static const UCHAR types[] = {
        WK_VIDEO_UC, WK_VIDEO_WB, WK_VIDEO_WC,
        WK_VIDEO_WB, WK_VIDEO_UC, WK_VIDEO_WC
    };
    type &= 0xffUL;
    return type < sizeof(types) ? types[type] : WK_VIDEO_INVALID;
}

/* These x86 backends use 32-bit ranges. Check the last byte without
 * overflowing the physical address or rounding the size in 32 bits. */
static __inline BOOLEAN WkXpVideoRange(PHYSICAL_ADDRESS physical, SIZE_T bytes)
{
    return physical.HighPart == 0 && bytes && bytes <= 0xffffffffUL &&
           bytes - 1 <= 0xffffffffUL - physical.LowPart;
}

#define WK_X86_PRESENT 1UL
#define WK_X86_PAGE_SIZE_BIT 0x80UL
#define WK_VMM_RECURSIVE_SLOT 1022

static __inline BOOLEAN WkVmmRecursiveDirectory32(ULONG self, ULONG cr3)
{
    const ULONG frame = 0xfffff000UL;
    return (self & (frame | WK_X86_PRESENT | WK_X86_PAGE_SIZE_BIT)) ==
           ((cr3 & frame) | WK_X86_PRESENT);
}

/* Intel SDM volume 3A, 32-bit paging. Read the leaf only after checking
 * its directory entry. XP SP3 treats a present large page as valid but
 * rejects its would-be page-table alias. XP also performs this second
 * directory check for any leaf with bit 7 set, including PAT leaves. */
static __inline BOOLEAN WkXpAddressValid32(const volatile ULONG *directory,
                                         const volatile ULONG *tables, ULONG address)
{
    ULONG index = address >> 12;
    ULONG entry = directory[index >> 10];
    ULONG large = WK_X86_PRESENT | WK_X86_PAGE_SIZE_BIT;
    if (!(entry & WK_X86_PRESENT)) return FALSE;
    if (entry & WK_X86_PAGE_SIZE_BIT) return TRUE;
    entry = tables[index];
    if (!(entry & WK_X86_PRESENT)) return FALSE;
    return !(entry & WK_X86_PAGE_SIZE_BIT) ||
           (directory[index & 1023] & large) != large;
}

#endif
