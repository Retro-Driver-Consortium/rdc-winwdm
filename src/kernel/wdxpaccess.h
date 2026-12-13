/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_XP_ACCESS_H
#define WK_XP_ACCESS_H

/* Windows 2000 DDK ntddk.h/winnt.h: ACCESS_MASK, ACL, SID, ACCESS_*_ACE,
 * SE_DACL_PRESENT, INHERIT_ONLY_ACE and generic access mapping. */
#define WK_ACCESS_MAXIMUM 0x02000000UL
#define WK_ACCESS_SACL    0x01000000UL
#define WK_ACCESS_OWNER   0x00080000UL
#define WK_ACCESS_DACL    0x00040000UL
#define WK_ACCESS_READ    0x00020000UL

/* XP DDK winnt.h: object ACE types and the optional GUID flags. */
#define WK_ACE_ALLOW_OBJECT    5
#define WK_ACE_DENY_OBJECT     6
#define WK_ACE_OBJECT_TYPE     1
#define WK_ACE_INHERITED_TYPE  2

typedef struct {
    ULONG Read, Write, Execute, All;
} WK_ACCESS_MAPPING;

static ULONG mapOwnedAccess(ULONG mask, const WK_ACCESS_MAPPING *mapping)
{
    ULONG result = mask & 0x0fffffffUL;
    if (mask & 0x80000000UL) result |= mapping->Read;
    if (mask & 0x40000000UL) result |= mapping->Write;
    if (mask & 0x20000000UL) result |= mapping->Execute;
    if (mask & 0x10000000UL) result |= mapping->All;
    return result & 0x0fffffffUL;
}

/* 1 grants, 0 refuses, -1 needs the subject and descriptor. */
static int ownedAccessShortcut(ULONG desired, ULONG previous, BOOLEAN kernel,
    const ULONG *genericAll, ULONG *granted)
{
    if (kernel) {
        if ((desired & WK_ACCESS_MAXIMUM) && !genericAll) return 0;
        *granted = previous | (desired & ~WK_ACCESS_MAXIMUM);
        if (desired & WK_ACCESS_MAXIMUM) *granted |= *genericAll;
        return 1;
    }
    if (desired) return -1;
    *granted = previous;
    return previous != 0;
}

static ULONG accessU32(const UCHAR *p)
{
    return (ULONG)p[0] | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | ((ULONG)p[3] << 24);
}

static ULONG accessU16(const UCHAR *p)
{
    return p[0] | ((ULONG)p[1] << 8);
}

/* The owned token has LocalSystem as user and Everyone as an enabled
 * group. A native/impersonation token must never enter this evaluator. */
static int ownedSid(const UCHAR *sid, BOOLEAN owner)
{
    if (!sid || sid[0] != 1 || sid[1] != 1 || sid[2] || sid[3] ||
        sid[4] || sid[5] || sid[6]) return 0;
    return (sid[7] == 5 && accessU32(sid + 8) == 18) ||
           (!owner && sid[7] == 1 && accessU32(sid + 8) == 0);
}

static int ownedDaclAccess(const UCHAR *acl, const UCHAR *owner, ULONG desired, ULONG previous,
    const WK_ACCESS_MAPPING *mapping, ULONG *granted)
{
    ULONG allow = previous, deny = 0, offset = 8, bytes, count;
    ULONG required = desired & ~WK_ACCESS_MAXIMUM;

    if (ownedSid(owner, 1)) allow |= WK_ACCESS_READ | WK_ACCESS_DACL;
    if (!acl) {
        allow |= required;
        if (desired & WK_ACCESS_MAXIMUM) allow |= mapping->All;
    } else {
        if (acl[0] != 2 && acl[0] != 4) return 0;
        bytes = accessU16(acl + 2);
        count = accessU16(acl + 4);
        while (count--) {
            const UCHAR *ace = acl + offset;
            ULONG size, mask, sidOffset = 8, flags = 0;
            UCHAR type;
            if (offset > bytes || bytes - offset < 4) return 0;
            type = ace[0];
            size = accessU16(ace + 2);
            if (size < 4 || (size & 3) || size > bytes - offset) return 0;
            offset += size;
            if (ace[1] & 8) continue; /* INHERIT_ONLY_ACE */
            if (type == WK_ACE_ALLOW_OBJECT || type == WK_ACE_DENY_OBJECT) {
                if (size < 12) return 0;
                flags = accessU32(ace + 8);
                /* XP SP3 (ntoskrnl RVA 129ce9) skips typed
                 * allows without an object-type list. No SID is needed. */
                if (type == WK_ACE_ALLOW_OBJECT && (flags & WK_ACE_OBJECT_TYPE)) continue;
                if (flags & ~(ULONG)(WK_ACE_OBJECT_TYPE | WK_ACE_INHERITED_TYPE)) return 0;
                sidOffset = 12;
                if (flags & WK_ACE_OBJECT_TYPE) sidOffset += 16;
                if (flags & WK_ACE_INHERITED_TYPE) sidOffset += 16;
            } else if (type > 1) continue;
            if (size < sidOffset + 8 || ace[sidOffset] != 1 || ace[sidOffset + 1] > 15 ||
                size < sidOffset + 8 + 4 * (ULONG)ace[sidOffset + 1]) return 0;
            if (!ownedSid(ace + sidOffset, 0)) continue;
            mask = mapOwnedAccess(accessU32(ace + 4), mapping);
            if (type == 0 || type == WK_ACE_ALLOW_OBJECT) allow |= mask & ~deny;
            else deny |= mask & ~allow;
        }
    }
    if ((required & ~allow) || ((desired & WK_ACCESS_MAXIMUM) && !allow)) return 0;
    *granted = (desired & WK_ACCESS_MAXIMUM) ? allow : required | previous;
    return 1;
}

#endif
