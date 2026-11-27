/* Native tests of the helper's shared query and lookup core.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/hmsihlpr.h"

static int checks, failures, calls;
static unsigned int irql;
static char lastName[64];
static int hostRoutine, systemRoutine;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* The production callback uses WhResolveImport. Distinct addresses prove
 * that the Unicode adapter returns the selected address unchanged. */
static void *table(const char *name)
{
    static const struct { const char *Name; void *Address; } exports[] = {
        { "KeSetSystemAffinityThread", &hostRoutine },
        { "KeQuerySystemTime", &systemRoutine },
        { NULL, NULL }
    };
    unsigned int i;
    ++calls;
    strcpy(lastName, name);
    for (i = 0; exports[i].Name; ++i)
        if (!strcmp(name, exports[i].Name)) return exports[i].Address;
    return NULL;
}
static void *find(const char *name)
{
    unsigned short wide[128];
    unsigned long n;
    for (n = 0; name[n]; ++n) wide[n] = (unsigned char)name[n];
    return WhMsiLookup(wide, n * 2, n * 2, irql, table);
}
static void *callable(unsigned short *name, unsigned long bytes)
{
    return WhMsiLookup(name, bytes, bytes, irql, table);
}

typedef union {
    WK_MSIHLPR_QUERY Query;
    WK_MSIHLPR_REPLY Reply;
    unsigned char Raw[sizeof(WK_MSIHLPR_REPLY) + 8];
} BUFFER;
static BUFFER good(void)
{
    BUFFER b;
    memset(&b, 0xA5, sizeof(b));
    b.Query.Size = sizeof(b.Query);
    b.Query.Magic = WK_MSIHLPR_MAGIC;
    b.Query.Version = WK_MSIHLPR_VERSION;
    b.Query.Reserved = 0;
    return b;
}
static void reject(BUFFER b, unsigned long in, unsigned long out, int kernel, unsigned int expected)
{
    BUFFER saved = b;
    unsigned long bytes = 999;
    CHECK(WhMsiRequest(15, WK_MSIHLPR_IOCTL_QUERY, &b, in, out, kernel,
        (void *)callable, &bytes) == expected);
    CHECK(bytes == 0);
    CHECK(memcmp(&b, &saved, sizeof(b)) == 0);
}
static void queries(void)
{
    BUFFER b;
    unsigned long bytes, i, input = sizeof(WK_MSIHLPR_QUERY), output = sizeof(WK_MSIHLPR_REPLY);
    unsigned int level, major;
    unsigned short wide[] = { 'K', 'e', 'Q', 'u', 'e', 'r', 'y', 'S', 'y', 's', 't', 'e', 'm', 'T', 'i', 'm', 'e' };
    void *(*returned)(unsigned short *, unsigned long);
    CHECK(sizeof(WK_MSIHLPR_QUERY) == 16);
    for (level = 0; level <= 2; level += 2) {
        irql = level;
        b = good(); reject(b, input - 1, output, 1, 0xC000000DU);
        reject(b, input + 1, output, 1, 0xC000000DU);
        reject(b, input, output - 1, 1, 0xC000000DU);
        reject(b, input, output, 0, 0xC000000DU);
        b.Query.Size++; reject(b, input, output, 1, 0xC000000DU);
        b = good(); b.Query.Reserved = 1; reject(b, input, output, 1, 0xC000000DU);
        b = good(); b.Query.Magic ^= 1; reject(b, input, output, 1, 0xC0000059U);
        b = good(); b.Query.Version++; reject(b, input, output, 1, 0xC0000059U);
        b.Query.Reserved = 1; reject(b, input, output, 1, 0xC000000DU);
        bytes = 999;
        CHECK(WhMsiQuery(NULL, input, output, 1, (void *)callable, &bytes) == 0xC000000DU);
        CHECK(bytes == 0);
        for (i = 0; i <= 8; i += 8) {
            int before = calls;
            b = good(); bytes = 999;
            CHECK(WhMsiRequest(15, WK_MSIHLPR_IOCTL_QUERY, &b, input, output + i,
                1, (void *)callable, &bytes) == 0);
            CHECK(calls == before); /* query never resolves names */
            CHECK(bytes == output && b.Reply.Size == output);
            CHECK(b.Reply.Magic == WK_MSIHLPR_MAGIC && b.Reply.Version == 1 && b.Reply.Reserved == 0);
            CHECK(b.Reply.FindRoutine == (void *)callable);
            CHECK(b.Raw[output] == 0xA5 && b.Raw[output + 7] == 0xA5);
            returned = (void *(*)(unsigned short *, unsigned long))b.Reply.FindRoutine;
            CHECK(returned(wide, sizeof(wide)) == (level ? NULL : &systemRoutine));
        }
    }
    for (major = 0; major <= 27; ++major) {
        b = good(); bytes = 999;
        CHECK(WhMsiRequest(major, 0, &b, input, output, 1, (void *)callable, &bytes)
            == ((major == 0 || major == 2) ? 0U : 0xC0000010U));
        CHECK(bytes == 0 && b.Query.Size == input);
    }
    b = good();
    CHECK(WhMsiRequest(14, WK_MSIHLPR_IOCTL_QUERY, &b, input, output, 1,
        (void *)callable, &bytes) == 0xC0000010U);
    CHECK(bytes == 0);
    /* Unaligned buffered storage is still read and written safely. */
    {
        unsigned char raw[sizeof(BUFFER) + 1];
        b = good(); memcpy(raw + 1, &b, sizeof(b));
        CHECK(WhMsiQuery(raw + 1, input, output, 1, (void *)callable, &bytes) == 0);
        memcpy(&b, raw + 1, sizeof(b));
        CHECK(b.Reply.FindRoutine == (void *)callable && bytes == output);
    }
}
static void names(void)
{
    unsigned short wide[65];
    int before;
    unsigned int i;
    irql = 0;
    CHECK(find("KeSetSystemAffinityThread") == &hostRoutine);
    CHECK(find("KeQuerySystemTime") == &systemRoutine);
    CHECK(find("NoSuchRoutine") == NULL);
    CHECK(find("kequerysystemtime") == NULL);
    before = calls;
    CHECK(WhMsiLookup(NULL, 2, 2, 0, table) == NULL);
    CHECK(WhMsiLookup(wide, 0, 0, 0, table) == NULL);
    CHECK(WhMsiLookup(wide, 1, 2, 0, table) == NULL);
    CHECK(WhMsiLookup(wide, 4, 2, 0, table) == NULL);
    for (i = 0; i < 65; ++i) wide[i] = 'x';
    CHECK(WhMsiLookup(wide, 128, 130, 0, table) == NULL);
    wide[1] = 0;
    CHECK(WhMsiLookup(wide, 4, 4, 0, table) == NULL);
    wide[1] = 0x100;
    CHECK(WhMsiLookup(wide, 4, 4, 0, table) == NULL);
    CHECK(calls == before);
    wide[1] = 'x';
    CHECK(WhMsiLookup(wide, 126, 130, 0, table) == NULL);
    CHECK(calls == before + 1); /* longest accepted name reaches resolver */
    before = calls;
    for (irql = 1; irql <= 3; ++irql) {
        CHECK(find("KeQuerySystemTime") == NULL);
        CHECK(find("KeSetSystemAffinityThread") == NULL);
    }
    CHECK(calls == before);
}
/* Hosted lookup deliberately keeps the old fallback's tolerance. */
static void hostedNames(void)
{
    unsigned short wide[80];
    const char *name = "KeQuerySystemTime";
    unsigned long i, n = (unsigned long)strlen(name);
    for (i = 0; i < n; ++i) wide[i] = (unsigned char)name[i];
    wide[n] = 0;
    CHECK(WhMsiHostedLookup(wide, n * 2, table) == &systemRoutine);
    /* MaximumLength is not an input to the hosted conversion. */
    CHECK(WhMsiLookup(wide, n * 2, 0, 0, table) == NULL);
    CHECK(WhMsiHostedLookup(wide, (n + 1) * 2, table) == &systemRoutine);
    CHECK(WhMsiLookup(wide, (n + 1) * 2, (n + 1) * 2, 0, table) == NULL);
    CHECK(WhMsiHostedLookup(wide, n * 2 + 1, table) == &systemRoutine);
    CHECK(WhMsiLookup(wide, n * 2 + 1, n * 2 + 1, 0, table) == NULL);
    wide[n + 1] = 'x';
    CHECK(WhMsiHostedLookup(wide, (n + 2) * 2, table) == &systemRoutine);
    CHECK(WhMsiLookup(wide, (n + 2) * 2, (n + 2) * 2, 0, table) == NULL);
    wide[0] |= 0x100;
    CHECK(WhMsiHostedLookup(wide, n * 2, table) == &systemRoutine);
    CHECK(WhMsiLookup(wide, n * 2, n * 2, 0, table) == NULL);
    CHECK(WhMsiHostedLookup(wide, 0, table) == NULL);
    CHECK(lastName[0] == 0);
    for (i = 0; i < 80; ++i) wide[i] = 'x';
    CHECK(WhMsiHostedLookup(wide, sizeof(wide), table) == NULL);
    CHECK(strlen(lastName) == 63);
    for (i = 0; i < 63; ++i) CHECK(lastName[i] == 'x');
    CHECK(WhMsiLookup(wide, sizeof(wide), sizeof(wide), 0, table) == NULL);
}
static void creation(void)
{
    CHECK(WhMsiSkipCreate(0xC0000035U)); /* STATUS_OBJECT_NAME_COLLISION */
    CHECK(!WhMsiSkipCreate(0));
    CHECK(!WhMsiSkipCreate(0xC000009AU)); /* STATUS_INSUFFICIENT_RESOURCES */
    CHECK(!WhMsiSkipCreate(0xC0000022U)); /* STATUS_ACCESS_DENIED */
}
int main(void)
{
    queries(); names(); hostedNames(); creation();
    printf("hmsihlpr: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
