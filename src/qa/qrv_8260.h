/* The Intel 8260 typed registry table replay (design record 0165, section 6.6).
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
static WCHAR qrvName[] = { 'D','i','s','a','b','l','e','1','1','A','C','F','o','r','U','k','r','a','i','n','e',0 };
static WCHAR qrvMajor[] = { 'D','r','i','v','e','r','M','a','j','o','r','V','e','r','s','i','o','n',0 };
static WCHAR qrvMinor[] = { 'D','r','i','v','e','r','M','i','n','o','r','V','e','r','s','i','o','n',0 };
static WCHAR qrvPresent[] = { 'U','A',0 };

typedef struct {
    UNICODE_STRING String;
    UCHAR Guard[0x200];
} QRV_GUARDED_STRING;

typedef struct {
    QRV_GUARDED_STRING Target;
    WCHAR Buffer[0x200 / sizeof(WCHAR)];
    uint32_t Major, Minor;
    RTL_QUERY_REGISTRY_TABLE Table[4];
} QRV_8260;

static void qrvInit(QRV_8260 *fixture)
{
    static const WCHAR invalid[] = { 'i','n','v','a','l','i','d',' ','v','a','l','u','e',0 };
    RTL_QUERY_REGISTRY_TABLE *table = fixture->Table;
    memset(fixture, 0, sizeof(*fixture));
    memset(fixture->Target.Guard, 0xa5, sizeof(fixture->Target.Guard));
    memcpy(fixture->Buffer, invalid, sizeof(invalid));
    fixture->Target.String.MaximumLength = sizeof(fixture->Buffer);
    fixture->Target.String.Buffer = fixture->Buffer;
    table[0].Flags = table[1].Flags = table[2].Flags = 0x120;
    table[0].Name = qrvName;
    table[0].EntryContext = &fixture->Target.String;
    table[0].DefaultType = 0x01000000;
    table[0].DefaultData = fixture->Buffer;
    table[0].DefaultLength = 0x200;
    table[1].Name = qrvMajor;
    table[1].EntryContext = table[1].DefaultData = &fixture->Major;
    table[1].DefaultType = 0x04000000;
    table[1].DefaultLength = 4;
    table[2] = table[1];
    table[2].Name = qrvMinor;
    table[2].EntryContext = table[2].DefaultData = &fixture->Minor;
}

static void qrvCheck(QRV_8260 *fixture, const QRV_8260 *before, ULONG type, NTSTATUS status)
{
    CHECK(!memcmp(fixture->Target.Guard, before->Target.Guard, sizeof(fixture->Target.Guard)));
    CHECK(!memcmp(fixture->Table, before->Table, sizeof(fixture->Table)));
    if (type == REG_SZ) {
        CHECK(status == STATUS_SUCCESS);
        CHECK(fixture->Target.String.Buffer == fixture->Buffer);
        CHECK(fixture->Target.String.MaximumLength == sizeof(fixture->Buffer));
        CHECK(fixture->Target.String.Length == sizeof(qrvPresent) - sizeof(WCHAR));
        CHECK(!memcmp(fixture->Buffer, qrvPresent, sizeof(qrvPresent)));
        CHECK(!memcmp(fixture->Buffer + 3, before->Buffer + 3, sizeof(fixture->Buffer) - sizeof(qrvPresent)));
    } else {
        CHECK(status == (type == REG_NONE ? STATUS_SUCCESS : (NTSTATUS)0xc0000024L));
        CHECK(!memcmp(&fixture->Target.String, &before->Target.String, sizeof(UNICODE_STRING)));
        CHECK(!memcmp(fixture->Buffer, before->Buffer, sizeof(fixture->Buffer)));
    }
    CHECK(fixture->Major == (type == REG_DWORD ? 0 : 19));
    CHECK(fixture->Minor == (type == REG_DWORD ? 0 : 10));
}
