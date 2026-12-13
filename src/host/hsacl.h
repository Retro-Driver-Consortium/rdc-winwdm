/* NT security descriptor SACL lookup (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HSACL_H
#define WH_HSACL_H

/* The Windows 2000 DDK leaves the descriptor opaque. MSVC 6.0 WINNT.H
 * supplies the layout and the SE_SACL_* and SE_SELF_RELATIVE bits. */
#define WH_SD_SACL_PRESENT   0x0010
#define WH_SD_SACL_DEFAULTED 0x0020
#define WH_SD_SELF_RELATIVE  0x8000

typedef struct {
    UCHAR Revision;
    UCHAR Sbz1;
    USHORT Control;
} WH_SD_HEADER;

typedef struct {
    WH_SD_HEADER Header;
    PVOID Owner;
    PVOID Group;
    PACL Sacl;
    PACL Dacl;
} WH_SD_ABSOLUTE;

typedef struct {
    WH_SD_HEADER Header;
    ULONG Owner;
    ULONG Group;
    ULONG Sacl;
    ULONG Dacl;
} WH_SD_RELATIVE;

static __inline NTSTATUS WhGetSaclSecurityDescriptor(
    PSECURITY_DESCRIPTOR descriptor, PBOOLEAN present, PACL *sacl, PBOOLEAN defaulted)
{
    const WH_SD_HEADER *header = descriptor;
    USHORT control;

    if (header->Revision != SECURITY_DESCRIPTOR_REVISION)
        return STATUS_UNKNOWN_REVISION;

    control = header->Control;
    *present = (control & WH_SD_SACL_PRESENT) != 0;
    if (!*present)
        return STATUS_SUCCESS;

    if (control & WH_SD_SELF_RELATIVE) {
        ULONG offset = ((const WH_SD_RELATIVE *)descriptor)->Sacl;
        *sacl = offset ? (PACL)((UCHAR *)descriptor + offset) : 0;
    } else {
        *sacl = ((const WH_SD_ABSOLUTE *)descriptor)->Sacl;
    }
    *defaulted = (control & WH_SD_SACL_DEFAULTED) != 0;
    return STATUS_SUCCESS;
}

#endif
