/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t ULONG;
typedef unsigned char UCHAR, BOOLEAN;

#include "../kernel/wdxpaccess.h"

int main(void)
{
    static const UCHAR systemSid[] = {1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0};
    static const UCHAR administrators[] = {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0};
    const WK_ACCESS_MAPPING mapping = {1, 2, 4, 7};
    UCHAR acl[] = {
        2, 0, 48, 0, 2, 0, 0, 0,
        1, 0, 20, 0, 2, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
        0, 0, 20, 0, 7, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0
    };
    UCHAR objectAcl[] = {
        4, 0, 84, 0, 2, 0, 0, 0,
        6, 0, 56, 0, 2, 0, 0, 0, 3, 0, 0, 0,
        1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
        0, 0, 20, 0, 7, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0
    };
    ULONG granted = 0;

    assert(ownedAccessShortcut(0, 0, 0, &mapping.All, &granted) == 0 && !granted);
    assert(ownedAccessShortcut(0, 2, 0, NULL, &granted) == 1 && granted == 2);
    assert(ownedAccessShortcut(1, 2, 0, &mapping.All, &granted) == -1);
    assert(ownedAccessShortcut(0x80000000UL, 2, 1, NULL, &granted) == 1 &&
           granted == 0x80000002UL);
    assert(ownedAccessShortcut(WK_ACCESS_MAXIMUM, 8, 1, NULL, &granted) == 0);
    assert(ownedAccessShortcut(WK_ACCESS_MAXIMUM, 8, 1, &mapping.All, &granted) == 1 &&
           granted == 15);

    assert(mapOwnedAccess(0xf0000000UL, &mapping) == 7);
    assert(mapOwnedAccess(0x80040000UL, &mapping) == (1 | WK_ACCESS_DACL));
    assert(ownedDaclAccess(NULL, NULL, 3, 4, &mapping, &granted) && granted == 7);
    assert(ownedDaclAccess(NULL, NULL, WK_ACCESS_MAXIMUM, 0, &mapping, &granted) && granted == 7);
    assert(ownedDaclAccess(acl, NULL, 1, 0, &mapping, &granted) && granted == 1);
    assert(!ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted));
    assert(!ownedDaclAccess(acl, NULL, WK_ACCESS_MAXIMUM | 2, 0, &mapping, &granted));
    assert(ownedDaclAccess(acl, NULL, 2, 2, &mapping, &granted) && granted == 2);
    assert(ownedDaclAccess(acl, NULL, WK_ACCESS_MAXIMUM, 0, &mapping, &granted) && granted == 5);
    assert(ownedDaclAccess(acl, systemSid, WK_ACCESS_READ | WK_ACCESS_DACL, 0, &mapping, &granted));
    assert(!ownedDaclAccess(acl, administrators, WK_ACCESS_DACL, 0, &mapping, &granted));

    acl[8] = 2;
    assert(ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted) && granted == 2);
    acl[8] = 1;
    acl[9] = 8;
    assert(ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted) && granted == 2);
    acl[9] = 0;
    acl[8] = 0;
    acl[16 + 7] = 5;
    acl[16 + 8] = 18;
    acl[28] = 1;
    assert(ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted) && granted == 2);
    acl[4] = 0;
    assert(!ownedDaclAccess(acl, NULL, WK_ACCESS_MAXIMUM, 0, &mapping, &granted));
    acl[4] = 2;
    acl[0] = 1;
    assert(!ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted));
    acl[0] = 4;
    acl[2] = 9;
    assert(!ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted));
    acl[2] = 48;
    acl[10] = 19;
    assert(!ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted));
    acl[10] = 20;
    acl[8] = 5;
    assert(!ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted));
    acl[8] = 0;
    acl[17] = 16;
    assert(!ownedDaclAccess(acl, NULL, 2, 0, &mapping, &granted));

    assert(!ownedDaclAccess(objectAcl, NULL, 2, 0, &mapping, &granted));
    assert(ownedDaclAccess(objectAcl, NULL, WK_ACCESS_MAXIMUM, 0, &mapping, &granted) && granted == 5);
    objectAcl[53] = 15; /* SID would extend beyond the declared ACE. */
    assert(!ownedDaclAccess(objectAcl, NULL, 1, 0, &mapping, &granted));
    objectAcl[53] = 1;
    objectAcl[16] = 7; /* Unsupported object ACE flags. */
    assert(!ownedDaclAccess(objectAcl, NULL, 1, 0, &mapping, &granted));
    objectAcl[8] = 5;
    assert(ownedDaclAccess(objectAcl, NULL, 1, 0, &mapping, &granted) && granted == 1);
    objectAcl[16] = 3;
    objectAcl[53] = 15;
    assert(ownedDaclAccess(objectAcl, NULL, 1, 0, &mapping, &granted) && granted == 1);
    objectAcl[53] = 1;
    objectAcl[16] = 4; /* An applicable ACE with unknown flags fails closed. */
    assert(!ownedDaclAccess(objectAcl, NULL, 1, 0, &mapping, &granted));
    objectAcl[16] = 3;
    objectAcl[68] = 1; /* Later ordinary allow grants only bit 0. */
    assert(!ownedDaclAccess(objectAcl, NULL, 2, 0, &mapping, &granted));
    objectAcl[16] = 2;
    memcpy(objectAcl + 36, objectAcl + 52, 12); /* Only the inherited-type GUID now precedes the SID. */
    assert(ownedDaclAccess(objectAcl, NULL, 2, 0, &mapping, &granted) && granted == 2);
    objectAcl[8] = 6;
    objectAcl[9] = 8;
    objectAcl[68] = 7;
    assert(ownedDaclAccess(objectAcl, NULL, 2, 0, &mapping, &granted) && granted == 2);
    objectAcl[8] = 0xc; /* XP's ordinary DACL walk skips callback-object entries. */
    objectAcl[9] = 0;
    assert(ownedDaclAccess(objectAcl, NULL, 2, 0, &mapping, &granted) && granted == 2);

    puts("wdxpaccess_test: access mapping, ordered DACLs, object ACEs, owner rights and malformed ACEs pass");
    return 0;
}
