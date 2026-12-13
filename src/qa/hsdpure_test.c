/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>

typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned int ULONG;
typedef void *PVOID;
typedef long NTSTATUS;
typedef struct { unsigned char bytes[8]; } ACL, *PACL;
#define SECURITY_DESCRIPTOR_REVISION 1
#define STATUS_SUCCESS ((NTSTATUS)0)
#define STATUS_UNKNOWN_REVISION ((NTSTATUS)0xC0000058UL)
#include "../host/hsdpure.h"

#define CHECK(expr) do { if (!(expr)) { puts("SACL check failed: " #expr); return 1; } } while (0)

int main(void)
{
    UCHAR aclBytes[16] = {2, 0, 16, 0, 1, 0, 0, 0, 0, 0, 8, 0};
    ACL absoluteAcl;
    ACL *sacl = NULL;
    BOOLEAN present = 0, defaulted = 0;
    WH_SD_ABSOLUTE absolute = {1, 0, WH_SE_SACL_PRESENT, NULL, NULL, &absoluteAcl, NULL};
    struct {
        WH_SD_RELATIVE sd;
        ACL acl;
    } relative = {{1, 0, WH_SE_SELF_RELATIVE | WH_SE_SACL_PRESENT | WH_SE_SACL_DEFAULTED, 0, 0, 0, 0}, {{0}}};

    CHECK(WhSdGetSacl(&absolute, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    CHECK(present && sacl == &absoluteAcl && !defaulted);
    relative.sd.Sacl = (ULONG)((UCHAR *)&relative.acl - (UCHAR *)&relative);
    CHECK(WhSdGetSacl(&relative.sd, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    CHECK(present && sacl == &relative.acl && defaulted);
    relative.sd.Sacl = 0;
    CHECK(WhSdGetSacl(&relative.sd, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    CHECK(present && !sacl && defaulted);
    sacl = &absoluteAcl;
    relative.sd.Control &= ~WH_SE_SACL_PRESENT;
    CHECK(WhSdGetSacl(&relative.sd, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    CHECK(!present && sacl == &absoluteAcl && defaulted);
    absolute.Control = 0;
    present = 1;
    CHECK(WhSdGetSacl(&absolute, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    CHECK(!present && sacl == &absoluteAcl && defaulted);
    absolute.Revision = 2;
    present = 1;
    CHECK(WhSdGetSacl(&absolute, &present, &sacl, &defaulted) == STATUS_UNKNOWN_REVISION);
    CHECK(present && sacl == &absoluteAcl && defaulted);
    CHECK(WhSdAclFits(aclBytes, sizeof(aclBytes)));
    CHECK(!WhSdAclFits(aclBytes, 7));
    CHECK(!WhSdAclFits(aclBytes, 15));
    aclBytes[4] = 2;
    CHECK(!WhSdAclFits(aclBytes, sizeof(aclBytes)));
    aclBytes[4] = 1;
    aclBytes[10] = 5;
    CHECK(!WhSdAclFits(aclBytes, sizeof(aclBytes)));
    puts("hsdpure: absolute, self-relative, null and absent SACLs, invalid revision and ACL bounds passed");
    return 0;
}
