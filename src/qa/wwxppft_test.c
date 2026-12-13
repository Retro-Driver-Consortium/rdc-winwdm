/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wwxppft.c"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

static const WCHAR nt4[] = L"1381";
static ULONG mask, opens, queries, closes;
static BOOLEAN outsideRange;
static struct {
    NTSTATUS openStatus, queryStatus;
    ULONG type, length, used;
    const WCHAR *text;
} registry;

static void expectName(PUNICODE_STRING name, PCWSTR text, size_t length)
{
    CHECK(name->Length == length);
    CHECK(!memcmp(name->Buffer, text, length));
}

NTSTATUS ZwOpenKey(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    static const WCHAR path[] = L"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion";

    ++opens;
    CHECK(access == KEY_QUERY_VALUE && attributes->Attributes == OBJ_CASE_INSENSITIVE);
    CHECK(!attributes->RootDirectory);
    expectName(attributes->ObjectName, path, sizeof(path) - sizeof(WCHAR));
    if (NT_SUCCESS(registry.openStatus)) *handle = &registry;
    return registry.openStatus;
}

NTSTATUS ZwQueryValueKey(HANDLE handle, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
                         PVOID buffer, ULONG length, PULONG used)
{
    static const WCHAR value[] = L"CurrentBuildNumber";
    KEY_VALUE_PARTIAL_INFORMATION *info = buffer;
    ULONG offset = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data);

    ++queries;
    CHECK(handle == &registry && kind == KeyValuePartialInformation);
    expectName(name, value, sizeof(value) - sizeof(WCHAR));
    if (!NT_SUCCESS(registry.queryStatus)) return registry.queryStatus;
    CHECK(length >= offset + registry.length);
    info->Type = registry.type;
    info->DataLength = registry.length;
    memcpy((UCHAR *)buffer + offset, registry.text, registry.length);
    *used = registry.used;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE handle)
{
    CHECK(handle == &registry);
    ++closes;
    return STATUS_SUCCESS;
}

ULONG DbgPrint(const char *format, ...)
{
    (void)format;
    return 0;
}

static BOOLEAN processorFeature(ULONG feature)
{
    return feature < 32 ? (mask & (1UL << feature)) != 0 : outsideRange;
}

BOOLEAN (NTAPI *_imp__ExIsProcessorFeaturePresent)(ULONG) = processorFeature;

static void expectProbe(ULONG features, NTSTATUS status, ULONG lookups, ULONG opened)
{
    mask = features;
    opens = queries = closes = 0;
    CHECK(DriverEntry(NULL, NULL) == status);
    CHECK(opens == lookups && queries == opened && closes == opened);
}

int main(void)
{
    ULONG index;
    static const ULONG otherFeatures[] = { 6, 7, 10 };
    static const WCHAR otherBuild[] = L"2195";
    static const WCHAR missingTerminator[] = { '1', '3', '8', '1', '2' };
    ULONG bytes = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(nt4);

    registry.type = REG_SZ;
    registry.length = sizeof(nt4);
    registry.used = bytes;
    registry.text = nt4;
    expectProbe(0xe, STATUS_SUCCESS, 1, 1);
    for (index = 0; index < sizeof(otherFeatures) / sizeof(otherFeatures[0]); ++index) {
        ULONG bit = 1UL << otherFeatures[index];
        expectProbe(0xe | bit, STATUS_UNSUCCESSFUL, 1, 1);
        expectProbe(2 | bit, STATUS_UNSUCCESSFUL, 0, 0);
    }
    expectProbe(0xe | (1UL << 4), STATUS_UNSUCCESSFUL, 1, 1);
    expectProbe(0xe | (1UL << 5), STATUS_UNSUCCESSFUL, 1, 1);
    outsideRange = TRUE;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    outsideRange = FALSE;
    expectProbe(0x10c, STATUS_SUCCESS, 0, 0);
    expectProbe(2, STATUS_SUCCESS, 0, 0);

    registry.openStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 0);
    registry.openStatus = STATUS_SUCCESS;
    registry.queryStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    registry.queryStatus = STATUS_BUFFER_TOO_SMALL;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    registry.queryStatus = STATUS_SUCCESS;
    registry.type = REG_MULTI_SZ;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    registry.type = REG_SZ;
    registry.length = sizeof(nt4) - sizeof(WCHAR);
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    registry.length = sizeof(nt4);
    registry.used = bytes - 1;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    registry.used = bytes;
    registry.text = missingTerminator;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);
    registry.text = otherBuild;
    expectProbe(0xe, STATUS_UNSUCCESSFUL, 1, 1);

    puts("WWXPPFT registry and feature expectations passed");
    return 0;
}
