/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_SD_PURE_H
#define WH_SD_PURE_H

/* SECURITY_DESCRIPTOR and SECURITY_DESCRIPTOR_RELATIVE from the Windows
 * 2000 DDK winnt.h. The descriptor layouts share the control word. */
typedef struct {
    UCHAR Revision, Sbz1;
    USHORT Control;
    PVOID Owner, Group;
    PACL Sacl, Dacl;
} WH_SD_ABSOLUTE;

typedef struct {
    UCHAR Revision, Sbz1;
    USHORT Control;
    ULONG Owner, Group, Sacl, Dacl;
} WH_SD_RELATIVE;

#define WH_SE_DACL_PRESENT   0x0004
#define WH_SE_SACL_PRESENT   0x0010
#define WH_SE_SACL_DEFAULTED 0x0020
#define WH_SE_SELF_RELATIVE  0x8000

static __inline void *WhSdPart(void *descriptor, ULONG offset)
{
    return offset ? (UCHAR *)descriptor + offset : NULL;
}

static __inline NTSTATUS WhSdGetSacl(void *descriptor, BOOLEAN *present,
                                     ACL **sacl, BOOLEAN *defaulted)
{
    WH_SD_ABSOLUTE *sd = descriptor;
    if (sd->Revision != SECURITY_DESCRIPTOR_REVISION) return STATUS_UNKNOWN_REVISION;
    *present = (BOOLEAN)((sd->Control & WH_SE_SACL_PRESENT) != 0);
    if (!*present) return STATUS_SUCCESS;
    if (sd->Control & WH_SE_SELF_RELATIVE)
        *sacl = WhSdPart(sd, ((WH_SD_RELATIVE *)descriptor)->Sacl);
    else
        *sacl = sd->Sacl;
    *defaulted = (BOOLEAN)((sd->Control & WH_SE_SACL_DEFAULTED) != 0);
    return STATUS_SUCCESS;
}

/* ACL and ACE_HEADER from the Windows 2000 DDK. Every ACE must fit
 * entirely in the snapshot, even if the source changed after probing. */
static __inline int WhSdAclFits(const UCHAR *acl, ULONG length)
{
    ULONG i, bytes, offset = 8;
    ULONG count;
    if (length < offset) return 0;
    count = (ULONG)acl[4] | ((ULONG)acl[5] << 8);
    for (i = 0; i < count; ++i) {
        if (length - offset < 4) return 0;
        bytes = (ULONG)acl[offset + 2] | ((ULONG)acl[offset + 3] << 8);
        if (bytes < 4 || bytes % 4 || bytes > length - offset) return 0;
        offset += bytes;
    }
    return 1;
}

#endif
