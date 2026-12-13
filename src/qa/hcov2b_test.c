/* Windows 7 x86 contracts for the legacy NT WDM 6.00 provider.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hcov2b_host.h"
#include "../host/hcov2b.h"
#include "../host/h600pure.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char utf[] = { 'A', 0, (char)0xc3, (char)0xa9,
    (char)0xf0, (char)0x9f, (char)0x98, (char)0x80 };
static const WCHAR wide[] = { 'A', 0, 0xe9, 0xd83d, 0xde00 };

static void utf8ToUnicode(void)
{
    static const char invalid[] = "\xe0\x80\x80" "\xf4\x90\x80\x80"
        "\xc0\x80" "\xe2\x82" "X" "\xf0\x90";
    static const WCHAR replaced[] = { 0xfffd, 0xfffd, 0xfffd, 0xfffd,
        0xfffd, 0xfffd, 0xfffd, 0xfffd, 'X', 0xfffd };
    WCHAR out[16];
    ULONG count = 99;

    assert(WhCov2RtlUTF8ToUnicodeN(NULL, 0, &count, utf, sizeof(utf)) == STATUS_SUCCESS);
    assert(count == sizeof(wide));
    assert(WhCov2RtlUTF8ToUnicodeN(out, sizeof(out), &count, utf, sizeof(utf)) == STATUS_SUCCESS);
    assert(count == sizeof(wide) && !memcmp(out, wide, count));
    out[4] = 0x5a5a;
    assert(WhCov2RtlUTF8ToUnicodeN(out, 9, &count, utf, sizeof(utf)) == STATUS_BUFFER_TOO_SMALL);
    assert(count == 8 && out[3] == 0xd83d && out[4] == 0x5a5a);
    assert(WhCov2RtlUTF8ToUnicodeN(out, 1, &count, utf, sizeof(utf)) == STATUS_BUFFER_TOO_SMALL);
    assert(count == 0 && out[0] == 'A');
    assert(WhCov2RtlUTF8ToUnicodeN(out, sizeof(out), NULL, utf, 0) == STATUS_SUCCESS);
    assert(WhCov2RtlUTF8ToUnicodeN(NULL, 0, &count, invalid, sizeof(invalid) - 1) == STATUS_SOME_NOT_MAPPED);
    assert(count == sizeof(replaced));
    assert(WhCov2RtlUTF8ToUnicodeN(out, sizeof(out), &count, invalid, sizeof(invalid) - 1) == STATUS_SOME_NOT_MAPPED);
    assert(count == sizeof(replaced) && !memcmp(out, replaced, count));
    assert(WhCov2RtlUTF8ToUnicodeN(out, sizeof(out), &count, NULL, 0) == STATUS_INVALID_PARAMETER_4);
    assert(count == sizeof(replaced));
    assert(WhCov2RtlUTF8ToUnicodeN(NULL, 0, NULL, utf, 0) == STATUS_INVALID_PARAMETER);
}

static void unicodeToUtf8(void)
{
    static const WCHAR invalid[] = { 0xd800, 'A', 0xdc00, 0xdbff };
    static const char replaced[] = "\xef\xbf\xbd" "A" "\xef\xbf\xbd\xef\xbf\xbd";
    char out[16];
    ULONG count = 99;
    unsigned i;

    assert(WhCov2RtlUnicodeToUTF8N(NULL, 0, &count, wide, sizeof(wide)) == STATUS_SUCCESS);
    assert(count == sizeof(utf));
    assert(WhCov2RtlUnicodeToUTF8N(out, sizeof(out), &count, wide, sizeof(wide)) == STATUS_SUCCESS);
    assert(count == sizeof(utf) && !memcmp(out, utf, count));
    memset(out, 0x5a, sizeof(out));
    assert(WhCov2RtlUnicodeToUTF8N(out, 7, &count, wide, sizeof(wide)) == STATUS_BUFFER_TOO_SMALL);
    assert(count == 4 && !memcmp(out, utf, count) && out[4] == 0x5a);
    assert(WhCov2RtlUnicodeToUTF8N(out, sizeof(out), &count, wide, 3) == STATUS_INVALID_PARAMETER_5);
    assert(count == 4 && out[4] == 0x5a);
    assert(WhCov2RtlUnicodeToUTF8N(NULL, 0, &count, wide, 3) == STATUS_SUCCESS && count == 1);
    assert(WhCov2RtlUnicodeToUTF8N(NULL, 0, &count, invalid, sizeof(invalid)) == STATUS_SOME_NOT_MAPPED);
    assert(count == sizeof(replaced) - 1);
    assert(WhCov2RtlUnicodeToUTF8N(out, sizeof(out), &count, invalid, sizeof(invalid)) == STATUS_SOME_NOT_MAPPED);
    assert(count == sizeof(replaced) - 1 && !memcmp(out, replaced, count));
    assert(WhCov2RtlUnicodeToUTF8N(out, sizeof(out), &count, NULL, 0) == STATUS_INVALID_PARAMETER_4);
    assert(count == sizeof(replaced) - 1);
    assert(WhCov2RtlUnicodeToUTF8N(NULL, 0, NULL, wide, 0) == STATUS_INVALID_PARAMETER);
    /* Windows 7's writing path requires a count pointer even with a destination. */
    memset(out, 0x5a, sizeof(out));
    assert(WhCov2RtlUnicodeToUTF8N(out, sizeof(out), NULL, wide, sizeof(wide)) == STATUS_INVALID_PARAMETER);
    for (i = 0; i < sizeof(out); ++i) assert(out[i] == 0x5a);
}

static void cmEncode(void)
{
    static const struct { ULONGLONG length; ULONG field; USHORT flag; } cases[] = {
        { 0xffffffffULL, 0xffffffffUL, 0 },
        { 0x100000000ULL, 0x1000000UL, 0x200 },
        { 0xffffffff00ULL, 0xffffffffUL, 0x200 },
        { 0x10000000000ULL, 0x1000000UL, 0x400 },
        { 0xffffffff0000ULL, 0xffffffffUL, 0x400 },
        { 0x1000000000000ULL, 0x10000UL, 0x800 },
        { 0xffffffff00000000ULL, 0xffffffffUL, 0x800 }
    };
    CM_PARTIAL_RESOURCE_DESCRIPTOR desc = { 0 };
    const ULONGLONG start = 0xfedcba9876543210ULL;
    unsigned i;

    desc.ShareDisposition = 2;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        desc.Flags = 0xe04;
        assert(WhCov2RtlCmEncodeMemIoResource(&desc, CmResourceTypeMemoryLarge,
            cases[i].length, start) == STATUS_SUCCESS);
        assert(desc.Type == (cases[i].flag ? CmResourceTypeMemoryLarge : CmResourceTypeMemory));
        assert(desc.Flags == (4 | cases[i].flag) && desc.ShareDisposition == 2);
        assert((ULONGLONG)desc.u.Memory.Start.QuadPart == start);
        assert(desc.u.Memory.Length == cases[i].field);
    }
    assert(WhCov2RtlCmEncodeMemIoResource(&desc, CmResourceTypeMemory,
        0x100000001ULL, 7) == STATUS_UNSUCCESSFUL);
    assert(desc.Flags == 4 && desc.Type == CmResourceTypeMemoryLarge);
    assert(desc.u.Memory.Start.QuadPart == 7 && desc.u.Memory.Length == 0xffffffffUL);
    assert(WhCov2RtlCmEncodeMemIoResource(&desc, CmResourceTypePort,
        0x100000000ULL, 8) == STATUS_INVALID_PARAMETER && desc.u.Memory.Start.QuadPart == 7);
    assert(WhCov2RtlCmEncodeMemIoResource(&desc, CmResourceTypeInterrupt,
        1, 9) == STATUS_INVALID_PARAMETER && desc.u.Memory.Start.QuadPart == 7);
    desc.Flags = 0x800;
    assert(WhCov2RtlCmEncodeMemIoResource(&desc, CmResourceTypePort, 0, start) == STATUS_SUCCESS);
    assert(desc.Flags == 0x800 && desc.Type == CmResourceTypePort && desc.u.Memory.Length == 0);
}

static void cmDecode(void)
{
    CM_PARTIAL_RESOURCE_DESCRIPTOR desc = { 0 };
    ULONGLONG start = 0;

    desc.Type = CmResourceTypeMemoryLarge;
    desc.u.Memory.Length = 0xf1234567;
    desc.u.Memory.Start.QuadPart = 0x123456789;
    assert(WhCov2RtlCmDecodeMemIoResource(&desc, &start) == 0 && start == 0x123456789ULL);
    desc.Flags = 0x800;
    assert(WhCov2RtlCmDecodeMemIoResource(&desc, NULL) == 0xf123456700000000ULL);
    desc.Flags |= 0x400;
    assert(WhCov2RtlCmDecodeMemIoResource(&desc, NULL) == 0xf12345670000ULL);
    desc.Flags |= 0x200;
    assert(WhCov2RtlCmDecodeMemIoResource(&desc, NULL) == 0xf123456700ULL);
    desc.Type = CmResourceTypePort;
    assert(WhCov2RtlCmDecodeMemIoResource(&desc, NULL) == 0xf1234567ULL);
}

static void ioEncode(void)
{
    IO_RESOURCE_DESCRIPTOR desc = { 0 };

    desc.Option = 7;
    desc.ShareDisposition = 3;
    desc.Flags = 0x804;
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypeMemory, 0x100000000ULL,
        3, 0x200000000ULL, 0x700000000ULL) == STATUS_SUCCESS);
    assert(desc.Type == CmResourceTypeMemoryLarge && desc.Flags == 0x204);
    assert(desc.Option == 7 && desc.ShareDisposition == 3);
    assert(desc.u.Memory.Length == 0x1000000 && desc.u.Memory.Alignment == 3);
    assert(desc.u.Memory.MinimumAddress.QuadPart == 0x200000000ULL);
    assert(desc.u.Memory.MaximumAddress.QuadPart == 0x700000000ULL);
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypeMemory, 0x10000000000ULL,
        1, 0, 7) == STATUS_SUCCESS && desc.Flags == 0x404 && desc.u.Memory.Alignment == 1);
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypeMemory, 0x1000000000000ULL,
        0x100000001ULL, 0, 8) == STATUS_UNSUCCESSFUL);
    assert(desc.Flags == 4 && desc.u.Memory.MaximumAddress.QuadPart == 8);
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypeMemory, 0x1000000000000ULL,
        4, 0, 9) == STATUS_SUCCESS && desc.Flags == 0x804 && desc.u.Memory.Alignment == 1);
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypeMemory, 256,
        0x100000000ULL, 0, 10) == STATUS_SUCCESS);
    assert(desc.Flags == 0x204 && desc.u.Memory.Length == 1 && desc.u.Memory.Alignment == 0x1000000);
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypePort, 0,
        0x100000000ULL, 0, 11) == STATUS_INVALID_PARAMETER && desc.u.Memory.MaximumAddress.QuadPart == 10);
    assert(WhCov2RtlIoEncodeMemIoResource(&desc, CmResourceTypeMemoryLarge, 3,
        2, 1, 12) == STATUS_SUCCESS);
    assert(desc.Type == CmResourceTypeMemory && desc.Flags == 4 && desc.u.Memory.Length == 3);
}

static void ioDecode(void)
{
    IO_RESOURCE_DESCRIPTOR desc = { 0 };
    ULONGLONG alignment, minimum, maximum;

    desc.Type = CmResourceTypeMemoryLarge;
    desc.Flags = 0x400;
    desc.u.Memory.Length = 3;
    desc.u.Memory.Alignment = 5;
    desc.u.Memory.MinimumAddress.QuadPart = 0x123456789;
    desc.u.Memory.MaximumAddress.QuadPart = 0x23456789a;
    assert(WhCov2RtlIoDecodeMemIoResource(&desc, &alignment, &minimum, &maximum) == 0x30000);
    assert(alignment == 0x50000 && minimum == 0x123456789ULL && maximum == 0x23456789aULL);
    desc.Flags = 0x800;
    assert(WhCov2RtlIoDecodeMemIoResource(&desc, NULL, NULL, NULL) == 0x300000000ULL);
    desc.Flags = 0;
    assert(WhCov2RtlIoDecodeMemIoResource(&desc, &alignment, NULL, NULL) == 0 && alignment == 0);
    desc.Type = CmResourceTypeMemory;
    desc.Flags = 0xe00;
    assert(WhCov2RtlIoDecodeMemIoResource(&desc, &alignment, NULL, NULL) == 3 && alignment == 5);
}

static void closestLength(void)
{
    static const struct { ULONGLONG input, output; } cases[] = {
        { 0, 0 },
        { 0xffffffffULL, 0xffffffffULL },
        { 0x100000001ULL, 0x100000100ULL },
        { 0xffffffff00ULL, 0xffffffff00ULL },
        { 0xffffffff01ULL, 0x10000000000ULL },
        { 0xffffffff0001ULL, 0x1000000000000ULL },
        { 0xffffffff00000000ULL, 0xffffffff00000000ULL }
    };
    ULONGLONG result = 5;
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        assert(WhCov2RtlFindClosestEncodableLength(cases[i].input, &result) == STATUS_SUCCESS);
        assert(result == cases[i].output);
    }
    assert(WhCov2RtlFindClosestEncodableLength(0xffffffff00000001ULL, &result) == STATUS_UNSUCCESSFUL);
    assert(result == 0);
}

static void firstEntry(void)
{
    _Alignas(8) SLIST_HEADER head;
    SLIST_ENTRY first, second;

    head.Alignment = 0;
    assert(WhCov2FirstEntrySList(&head) == NULL);
    first.Next = &second;
    second.Next = NULL;
    head.Next.Next = &first;
    head.Depth = 2;
    head.Sequence = 123;
    assert(WhCov2FirstEntrySList(&head) == &first);
    assert(head.Next.Next == &first && first.Next == &second);
    assert(head.Depth == 2 && head.Sequence == 123);
    head.Next.Next = &second;
    assert(WhCov2FirstEntrySList(&head) == &second);
}

static void nativePrecedence(void)
{
    static const char *const names[] = {
        "RtlUTF8ToUnicodeN",
        "RtlUnicodeToUTF8N",
        "RtlCmEncodeMemIoResource",
        "RtlCmDecodeMemIoResource",
        "RtlIoEncodeMemIoResource",
        "RtlIoDecodeMemIoResource",
        "RtlFindClosestEncodableLength",
        "FirstEntrySList"
    };
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        int requirement = Wh600ExportRequirement(names[i]);
        assert(requirement == WH600_NATIVE_FIRST && Wh600PrefersNative(requirement));
        assert(Wh600MaySupplyExport(requirement, 0, WH600_APC_UNAVAILABLE));
    }
}

int main(void)
{
    utf8ToUnicode();
    unicodeToUtf8();
    cmEncode();
    cmDecode();
    ioEncode();
    ioDecode();
    closestLength();
    firstEntry();
    nativePrecedence();
    puts("hcov2b_test: 8 entry points passed");
    return 0;
}
