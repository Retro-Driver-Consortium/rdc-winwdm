/* Offset reads of firmware EISA slot data over a native prefix API.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPEISABUS_H
#define WINWDM_WDXPEISABUS_H

/* XP DDK ntddk.h CM_EISA_SLOT_INFORMATION and CM_EISA_FUNCTION_INFORMATION.
 * XP SP3 ACPI HAL RVA b966 sizes a slot as its 12-byte header plus
 * 320 bytes per function, with an 8-bit function count. Firmware slot
 * data is a snapshot, so a discarded prefix does not touch device I/O.
 */
#define WK_XP_EISA_SLOT_BYTES (12UL + 255UL * 320UL)
typedef PVOID (*WK_XP_EISA_ALLOCATE)(ULONG bytes);
typedef VOID (*WK_XP_EISA_FREE)(PVOID buffer);

static ULONG WkXpReadEisaOffset(WK_XP_BUS_READ read, WK_XP_EISA_ALLOCATE allocate,
    WK_XP_EISA_FREE release, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    PUCHAR prefix, output = buffer;
    ULONG requested, got, copied = 0;

    if (!read || !output || !length || offset >= WK_XP_EISA_SLOT_BYTES)
        return 0;
    if (length > WK_XP_EISA_SLOT_BYTES - offset)
        length = WK_XP_EISA_SLOT_BYTES - offset;
    requested = offset + length;
    if (requested < 12) requested = 12;
    prefix = allocate(requested);
    if (!prefix) return 0;
    got = read(EisaConfiguration, bus, slot, prefix, requested);
    if (got <= requested && got > offset) {
        while (copied < length && copied < got - offset) {
            output[copied] = prefix[offset + copied];
            ++copied;
        }
    }
    release(prefix);
    return copied;
}

#endif
