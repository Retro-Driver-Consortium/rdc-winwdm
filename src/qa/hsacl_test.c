/* Host test of the NT system ACL getter (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint8_t UCHAR, *PBOOLEAN;
typedef uint16_t USHORT;
typedef uint32_t ULONG, NTSTATUS;
typedef void *PVOID, *PSECURITY_DESCRIPTOR;
typedef struct {
    UCHAR Revision;
    UCHAR Sbz1;
    USHORT Size;
    USHORT AceCount;
    USHORT Sbz2;
} ACL, *PACL;

#define SECURITY_DESCRIPTOR_REVISION 1
#define STATUS_SUCCESS 0
#define STATUS_UNKNOWN_REVISION 0xc0000058u

#include "../host/hsacl.h"

_Static_assert(offsetof(WH_SD_RELATIVE, Sacl) == 12, "SACL offset");
_Static_assert(sizeof(WH_SD_RELATIVE) == 20, "self-relative header size");

int main(void)
{
    ACL acl = { 2, 0, sizeof(ACL), 0, 0 };
    ACL other = acl;
    WH_SD_ABSOLUTE absolute = { { 1, 0, 0x0030 }, NULL, NULL, &acl, &other };
    struct {
        WH_SD_RELATIVE descriptor;
        ACL dacl;
        ACL sacl;
    } relative = { { { 1, 0, 0x8010 }, 0, 0, 28, 20 },
                   { 2, 0, sizeof(ACL), 0, 0 }, { 2, 0, sizeof(ACL), 0, 0 } };
    UCHAR present = 0, defaulted = 0;
    PACL sacl = &other;

    assert(WhGetSaclSecurityDescriptor(&absolute, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    assert(present == 1 && sacl == &acl && defaulted == 1);

    present = 0;
    assert(WhGetSaclSecurityDescriptor(&relative.descriptor, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    assert(present == 1 && sacl == &relative.sacl && defaulted == 0);

    relative.descriptor.Header.Control = 0x8030;
    relative.descriptor.Sacl = 0;
    present = 0;
    assert(WhGetSaclSecurityDescriptor(&relative.descriptor, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    assert(present == 1 && sacl == NULL && defaulted == 1);

    absolute.Header.Control = 0x0010;
    absolute.Sacl = NULL;
    present = 0;
    sacl = &other;
    assert(WhGetSaclSecurityDescriptor(&absolute, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    assert(present == 1 && sacl == NULL && defaulted == 0);

    absolute.Header.Control = 0x0020;
    absolute.Sacl = &acl;
    sacl = &other;
    defaulted = 2;
    assert(WhGetSaclSecurityDescriptor(&absolute, &present, &sacl, &defaulted) == STATUS_SUCCESS);
    assert(present == 0 && sacl == &other && defaulted == 2);

    absolute.Header.Control = 0x0030;
    absolute.Header.Revision = 2;
    present = 2;
    assert(WhGetSaclSecurityDescriptor(&absolute, &present, &sacl, &defaulted) == STATUS_UNKNOWN_REVISION);
    assert(present == 2 && sacl == &other && defaulted == 2);

    puts("hsacl: all checks passed");
    return 0;
}
