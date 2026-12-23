/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include "wkwdfx/wkwdfx_core.h"
#include "../include/wkwdfx_ledger.h"

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        abort(); \
    } \
} while (0)

typedef struct {
    unsigned char *data;
    size_t size;
} Bytes;

typedef struct {
    const char *name;
    Bytes bytes;
} Item;

typedef struct {
    const Item *files;
    size_t count;
    unsigned reads;
    unsigned outstanding;
} Fixture;

static Bytes allocate(size_t size)
{
    Bytes b = {calloc(size ? size : 1, 1), size};
    CHECK(b.data);
    return b;
}

static void put16(unsigned char *p, unsigned n)
{
    p[0] = n;
    p[1] = n >> 8;
}

static void put32(unsigned char *p, size_t n)
{
    put16(p, n & 0xffff);
    put16(p + 2, n >> 16);
}

static unsigned get16(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static size_t get32(const unsigned char *p)
{
    return get16(p) | ((size_t)get16(p + 2) << 16);
}

static WkwdfxBlob view(Bytes b)
{
    WkwdfxBlob blob = {b.data, b.size};
    return blob;
}

static size_t wide(unsigned char *p, const char *s)
{
    size_t i;

    for (i = 0; i <= strlen(s); ++i)
        put16(p + i * 2, (unsigned char)s[i]);
    return i * 2;
}

enum { HEADERS = 512, RESOURCE_RVA = 0x1000 };

static Bytes pe(size_t raw, size_t overlay, unsigned machine)
{
    Bytes result = allocate(HEADERS + raw + overlay);
    unsigned char *p = result.data;
    unsigned char *opt = p + 0x98;
    unsigned char *section = opt + 224;

    memcpy(p, "MZ", 2);
    put32(p + 60, 0x80);
    memcpy(p + 0x80, "PE\0", 4);
    put16(p + 0x84, machine);
    put16(p + 0x86, 1);
    put16(p + 0x94, 224);
    put16(p + 0x96, 2);
    put16(opt, 0x10b);
    put16(opt + 68, 1);
    put32(opt + 60, HEADERS);
    put32(opt + 16, 0x1000);
    put32(opt + 56, 0x4000);
    put32(opt + 92, 16);
    memcpy(section, ".rsrc", 5);
    put32(section + 8, raw);
    put32(section + 12, RESOURCE_RVA);
    put32(section + 16, raw);
    put32(section + 20, HEADERS);
    return result;
}

static Bytes resources(unsigned machine, unsigned type, const char *type_name,
                       const Item *items, size_t count)
{
    size_t i, payload, raw, names = 48 + count * 48;
    Bytes b;
    unsigned char *tree;

    CHECK(count && count <= 2);
    if (type_name)
        names += 2 + (strlen(type_name) + 1) * 2;
    for (i = 0; i < count; ++i)
        if (items[i].name)
            names += 2 + (strlen(items[i].name) + 1) * 2;
    payload = (names + 3) & ~(size_t)3;
    raw = payload;
    for (i = 0; i < count; ++i)
        raw += items[i].bytes.size;
    b = pe(raw, 0, machine);
    put32(b.data + 0x98 + 112, RESOURCE_RVA);
    put32(b.data + 0x98 + 116, raw);
    tree = b.data + HEADERS;

    names = 48 + count * 48;
    if (type_name) {
        put16(tree + 12, 1);
        put32(tree + 16, 0x80000000U | names);
        put16(tree + names, strlen(type_name));
        names += 2 + wide(tree + names + 2, type_name);
    } else {
        put16(tree + 14, 1);
        put32(tree + 16, type);
    }
    put32(tree + 20, 0x80000018U);
    put16(tree + 24 + (items[0].name ? 12 : 14), count);
    for (i = 0; i < count; ++i) {
        size_t node = 40 + i * 8;
        size_t language = 48 + count * 8 + i * 40;
        size_t data = language + 24;

        if (items[i].name) {
            put32(tree + node, 0x80000000U | names);
            put16(tree + names, strlen(items[i].name));
            names += 2 + wide(tree + names + 2, items[i].name);
        } else {
            put32(tree + node, 1);
        }
        put32(tree + node + 4, 0x80000000U | language);
        put16(tree + language + 14, 1);
        put32(tree + language + 16, i ? 1033 : 0);
        put32(tree + language + 20, data);
        put32(tree + data, RESOURCE_RVA + payload);
        put32(tree + data + 4, items[i].bytes.size);
        memcpy(tree + payload, items[i].bytes.data, items[i].bytes.size);
        payload += items[i].bytes.size;
    }
    return b;
}

static Bytes driver(unsigned machine, unsigned minor, unsigned build, unsigned revision)
{
    unsigned char fixed[92] = {0};
    Item item = {NULL, {fixed, sizeof(fixed)}};
    size_t value = 40;

    put16(fixed, sizeof(fixed));
    put16(fixed + 2, 52);
    wide(fixed + 6, "VS_VERSION_INFO");
    put32(fixed + value, 0xfeef04bdU);
    put32(fixed + value + 4, 0x10000);
    put16(fixed + value + 8, minor);
    put16(fixed + value + 10, 1);
    put16(fixed + value + 12, revision);
    put16(fixed + value + 14, build);
    return resources(machine, 16, NULL, &item, 1);
}

/* Stored CAB with one folder and one CFDATA block. Each CFFILE
 * describes a slice of that folder's uncompressed bytes. */
static Bytes stored(const Item *items, size_t count)
{
    size_t i, table = 44, total = 0, row = table, off = 0;
    Bytes b;

    for (i = 0; i < count; ++i) {
        table += 16 + strlen(items[i].name) + 1;
        total += items[i].bytes.size;
    }
    CHECK(total <= 32768 && count <= 65535);
    b = allocate(table + 8 + total);
    memcpy(b.data, "MSCF", 4);
    put32(b.data + 8, b.size);
    put32(b.data + 16, 44);
    b.data[24] = 3;
    b.data[25] = 1;
    put16(b.data + 26, 1);
    put16(b.data + 28, count);
    put32(b.data + 36, table);
    put16(b.data + 40, 1);
    put16(b.data + table + 4, total);
    put16(b.data + table + 6, total);
    for (i = 0; i < count; ++i) {
        put32(b.data + row, items[i].bytes.size);
        put32(b.data + row + 4, off);
        strcpy((char *)b.data + row + 16, items[i].name);
        row += 16 + strlen(items[i].name) + 1;
        memcpy(b.data + table + 8 + off, items[i].bytes.data, items[i].bytes.size);
        off += items[i].bytes.size;
    }
    return b;
}

static void copy_blob(Fixture *fixture, WkwdfxBlob *out, const void *data, size_t n)
{
    Bytes b = allocate(n);

    memcpy(b.data, data, n);
    *out = view(b);
    ++fixture->outstanding;
}

static int read_cab(void *context, WkwdfxBlob cab, WkwdfxMember visit,
                    void *arg, const char *member, WkwdfxBlob *out)
{
    size_t i, files, row, block, total, off, len;
    const unsigned char *p = cab.data, *matched = NULL;
    const char *name, *end;
    size_t matched_size = 0;

    if (!WkwdfxCabinetValid(cab) || cab.size < 44 ||
        get16(p + 26) != 1 || get16(p + 30) || get16(p + 40) != 1 || get16(p + 42))
        return 0;
    files = get16(p + 28);
    row = get32(p + 16);
    block = get32(p + 36);
    if (row < 44 || row > block || block > cab.size || cab.size - block < 8)
        return 0;
    total = get16(p + block + 4);
    if (total != get16(p + block + 6) || total != cab.size - block - 8)
        return 0;
    for (i = 0; i < files; ++i) {
        if (block - row < 17 || get16(p + row + 8))
            return 0;
        name = (const char *)p + row + 16;
        end = memchr(name, 0, block - row - 16);
        off = get32(p + row + 4);
        len = get32(p + row);
        if (!end || off > total || len > total - off)
            return 0;
        if (visit)
            visit(arg, name);
        else if (WkwdfxEqual(member, name)) {
            if (matched)
                return 0;
            matched = p + block + 8 + off;
            matched_size = len;
        }
        row = (size_t)(end + 1 - (const char *)p);
    }
    if (matched)
        copy_blob(context, out, matched, matched_size);
    return matched != NULL || visit != NULL;
}

static int read_file(void *context, const char *path, WkwdfxBlob *out)
{
    Fixture *fixture = context;
    size_t i;

    ++fixture->reads;
    for (i = 0; i < fixture->count; ++i) {
        const Item *item = &fixture->files[i];
        if (WkwdfxEqual(item->name, path)) {
            copy_blob(fixture, out, item->bytes.data, item->bytes.size);
            return 1;
        }
    }
    return 0;
}

static void release(void *context, WkwdfxBlob b)
{
    Fixture *fixture = context;

    CHECK(fixture->outstanding);
    --fixture->outstanding;
    free((void *)b.data);
}

static void expect(const Item *files, size_t count, const char *source, enum WkwdfxSourceKind kind,
                   int result, unsigned minor, unsigned build, unsigned revision)
{
    Fixture fixture = {files, count, 0, 0};
    const WkwdfxIO io = {&fixture, read_file, release, read_cab};
    WkwdfxPair pair;

    int actual = WkwdfxReadPair(&io, source, kind, &pair);

    CHECK(actual == result);
    if (result == WKWDFX_OK) {
        CHECK(pair.version.major == 1 && pair.version.minor == minor);
        CHECK(pair.version.build == build && pair.version.revision == revision);
        CHECK(fixture.outstanding == 2);
        WkwdfxFreePair(&io, &pair);
    }
    CHECK(!fixture.outstanding);
    CHECK(fixture.reads >= 1 && fixture.reads <= (kind == WKWDFX_FOLDER || kind == WKWDFX_FOLDER_111 ? 2U : 1U));
}

static void legacy(unsigned minor)
{
    Bytes lib = driver(0x14c, minor, 7600, 16385);
    Bytes ldr = driver(0x14c, minor, 7600, 16385);
    Bytes decoy = driver(0x8664, minor, 9000, 60000);
    Item package[] = {
        {"update\\wdfldr.sys", decoy}, {"update\\wdf01000.sys", decoy},
        {"spmsg.dll", decoy}, {"spupdsvc.exe", decoy},
        {"WDF01000.SYS", lib}, {"wdfldr.sys", ldr}
    };
    Bytes cab = stored(package, sizeof(package) / sizeof(package[0]));
    Bytes exe = pe(64, 40 + cab.size, 0x14c);
    Item nested[] = {
        {"Microsoft Kernel-Mode Driver Framework Install-v1.9-Vista.msu", cab},
        {"Microsoft Kernel-Mode Driver Framework Install-v1.9-Win2k-WinXP-Win2k3.exe", exe}
    };
    Item resource = {"WDFCAB_RESOURCE", {NULL, 0}};
    Item source = {"coinstaller.dll", {NULL, 0}};
    Bytes named;
    WkwdfxBlob found;
    int ok;
    unsigned char *overlay = exe.data + HEADERS + 64;

    memcpy(exe.data + HEADERS, "MSCF", 4);
    put32(exe.data + HEADERS + 8, exe.size - HEADERS);
    memcpy(overlay, "MSCF", 4);
    put32(overlay + 8, 40);
    memcpy(overlay + 40, cab.data, cab.size);
    if (minor == 7) {
        nested[0].name = "Microsoft Kernel-Mode Driver Framework Install-v1.7-Vista.msu";
        nested[1].name =
            "Microsoft Kernel-Mode Driver Framework Install-v1.7-Win2k-WinXP-Win2k3.exe";
    }
    resource.bytes = stored(nested, 2);
    source.bytes = resources(0x14c, 10, NULL, &resource, 1);
    expect(&source, 1, source.name, 0, WKWDFX_OK, minor, 7600, 16385);
    expect(&source, 1, source.name, WKWDFX_COINSTALLER, WKWDFX_SOURCE, 0, 0, 0);
    put16(source.bytes.data + 0x96, 0x2002);
    expect(&source, 1, source.name, WKWDFX_COINSTALLER,
           minor == 9 ? WKWDFX_OK : WKWDFX_SOURCE, minor, 7600, 16385);

    named = resources(0x14c, 0, "RCDATA", &resource, 1);
    ok = WkwdfxResource(view(named), 0, "RCDATA", resource.name, &found);
    CHECK(ok);
    CHECK(found.data != NULL && found.size == resource.bytes.size);
    ok = WkwdfxResource(view(named), 10, NULL, resource.name, &found);
    CHECK(!ok);
    free(named.data);

    free(source.bytes.data);
    source.name = "update.exe";
    source.bytes = exe;
    expect(&source, 1, source.name, 0, WKWDFX_OK, minor, 7600, 16385);
    expect(&source, 1, source.name, WKWDFX_COINSTALLER, WKWDFX_SOURCE, 0, 0, 0);
    --source.bytes.size;
    expect(&source, 1, source.name, 0, WKWDFX_SOURCE, 0, 0, 0);
    source.bytes.size = exe.size;
    /* Even with an adjusted CFHEADER, the last CFDATA is short. */
    put32(overlay + 40 + 8, cab.size - 1);
    --source.bytes.size;
    expect(&source, 1, source.name, 0, WKWDFX_SOURCE, 0, 0, 0);
    source.bytes.size = 0x90;
    expect(&source, 1, source.name, 0, WKWDFX_SOURCE, 0, 0, 0);

    free(resource.bytes.data);
    free(exe.data);
    free(cab.data);
    free(decoy.data);
    free(ldr.data);
    free(lib.data);
    printf("WKWDFX legacy 1.%u coinstaller and update executable passed\n", minor);
}

#define COMPONENT "x86_microsoft-windows-wdf-kernellibrary_31bf3856ad364e35_6."
#define MEMBER(v, file) COMPONENT v "_none_123456789abcdef0\\" file

static Bytes msu(const Item *members, size_t count, const char *kb_name, Bytes decoy)
{
    static unsigned char properties[] = "title=fixture\n";
    static unsigned char xml[] = "<fixture/>";
    Bytes kb = stored(members, count);
    Item files[] = {
        {"WSUSSCAN.cab", decoy},
        {"Windows6.1-KB2685811-x64.cab", decoy},
        {"update\\Windows6.1-KB2685811-x86.cab", decoy},
        {kb_name, kb},
        {"package-pkgProperties.txt", {properties, sizeof(properties) - 1}},
        {"package.xml", {xml, sizeof(xml) - 1}}
    };
    Bytes b = stored(files, sizeof(files) / sizeof(files[0]));

    free(kb.data);
    return b;
}

static void modern(void)
{
    Bytes v0 = driver(0x14c, 11, 7600, 9);
    Bytes v1 = driver(0x14c, 11, 7601, 9999);
    Bytes v2 = driver(0x14c, 11, 7601, 22004);
    Bytes v3 = driver(0x14c, 11, 7600, 17013);
    Bytes v4 = driver(0x14c, 11, 7600, 21203);
    Bytes v5 = driver(0x14c, 11, 7601, 17803);
    Item six[] = {
        {MEMBER("0.7601.9999", "wdfldr.sys"), v1},
        {MEMBER("0.7601.9999", "wdf01000.sys"), v1}
    };
    Item seven[] = {
        {MEMBER("1.7600.9", "wdfldr.sys"), v0},
        {MEMBER("1.7600.9", "wdf01000.sys"), v0},
        {MEMBER("1.7601.9999", "wdfldr.sys"), v1},
        {MEMBER("1.7601.9999", "wdf01000.sys"), v1},
        {MEMBER("1.7601.22004", "wdfldr.sys"), v2},
        {MEMBER("1.7601.22004", "wdf01000.sys"), v2},
        {MEMBER("1.7600.17013", "wdfldr.sys"), v3},
        {MEMBER("1.7600.17013", "wdf01000.sys"), v3},
        {MEMBER("1.7600.21203", "wdfldr.sys"), v4},
        {MEMBER("1.7600.21203", "wdf01000.sys"), v4},
        {MEMBER("1.7601.17803", "wdfldr.sys"), v5},
        {MEMBER("1.7601.17803", "wdf01000.sys"), v5},
        {"elsewhere\\wdf01000.sys", v0},
        {MEMBER("1.9999.99999", "other\\wdf01000.sys"), v0},
        {"amd64_microsoft-windows-wdf-kernellibrary_"
         "31bf3856ad364e35_6.1.9999.99999_none_1234\\wdf01000.sys", v0}
    };
    Item resource[] = {
        {"KMDF-1.11-WIN-6.0.MSU", msu(six, 2, "Windows6.0-KB1234-x86.cab", v0)},
        {"KMDF-1.11-WIN-6.1.MSU", msu(seven, sizeof(seven) / sizeof(seven[0]), "Windows6.1-KB2685811-x86.cab", v0)}
    };
    Item source = {"coinstaller.dll", resources(0x14c, 10, NULL, resource, 2)};

    expect(&source, 1, source.name, 0, WKWDFX_OK, 11, 7601, 22004);
    free(source.bytes.data);
    source.bytes = resources(0x14c, 10, NULL, resource, 1);
    expect(&source, 1, source.name, 0, WKWDFX_OK, 11, 7601, 9999);
    free(source.bytes.data);
    free(resource[1].bytes.data);

    /* The newest component must supply both files in the same directory. */
    seven[5].name = MEMBER("1.7601.22004", "other\\wdf01000.sys");
    resource[1].bytes = msu(seven, sizeof(seven) / sizeof(seven[0]), "Windows6.1-KB2685811-x86.cab", v0);
    source.bytes = resources(0x14c, 10, NULL, resource, 2);
    expect(&source, 1, source.name, 0, WKWDFX_SOURCE, 0, 0, 0);
    free(source.bytes.data);
    free(resource[1].bytes.data);
    free(resource[0].bytes.data);
    free(v5.data);
    free(v4.data);
    free(v3.data);
    free(v2.data);
    free(v1.data);
    free(v0.data);
    puts("WKWDFX 1.11 MSU preference, component order and directory matching passed");
}

static void short_optional_header(void)
{
    Bytes cab = stored(NULL, 0);
    Bytes image = pe(0, cab.size, 0x14c);
    unsigned char *optional = image.data + 0x98;
    WkwdfxBlob found;

    memcpy(image.data + HEADERS, cab.data, cab.size);
    /* Empty section name keeps Subsystem's high byte zero when the
     * declared header ends one byte early. The cabinet parser needs
     * no resource directory, so only the fixed-header bound changes. */
    memset(optional + 224, 0, 8);
    memmove(optional + 96, optional + 224, 40);
    put16(image.data + 0x94, 96);
    CHECK(WkwdfxAppendedCabinet(view(image), &found));
    CHECK(found.data == image.data + HEADERS && found.size == cab.size);
    memmove(optional + 69, optional + 96, 40);
    put16(image.data + 0x94, 69);
    CHECK(!WkwdfxAppendedCabinet(view(image), &found));

    free(image.data);
    free(cab.data);
}

/* A native x86 driver image whose file layout differs from its virtual one. */
static Bytes layout_image(void)
{
    Bytes b = allocate(0x810);
    unsigned char *p = b.data, *opt = p + 0x98, *s = opt + 224;
    unsigned i;

    memcpy(p, "MZ", 2);
    put32(p + 60, 0x80);
    memcpy(p + 0x80, "PE\0", 4);
    put16(p + 0x84, 0x14c);
    put16(p + 0x86, 2);
    put16(p + 0x94, 224);
    put16(p + 0x96, 0x102);
    put16(opt, 0x10b);
    put32(opt + 16, 0x1010);
    put32(opt + 32, 0x1000);
    put32(opt + 36, 0x200);
    put32(opt + 56, 0x3000);
    put32(opt + 60, 0x400);
    put32(opt + 64, 0x1234);
    put16(opt + 68, 1);
    put32(opt + 92, 16);
    put32(opt + 96 + 32, 0x800);
    put32(opt + 96 + 36, 0x10);
    memcpy(s, ".text", 5);
    put32(s + 8, 0x180);
    put32(s + 12, 0x1000);
    put32(s + 16, 0x200);
    put32(s + 20, 0x400);
    memcpy(s + 40, ".data", 5);
    put32(s + 48, 0x300);
    put32(s + 52, 0x2000);
    put32(s + 56, 0x200);
    put32(s + 60, 0x600);
    for (i = 0; i < 0x200; ++i) {
        p[0x400 + i] = (unsigned char)(i + 1);
        p[0x600 + i] = (unsigned char)(0x80 + i);
    }
    for (i = 0; i < 0x10; ++i)
        p[0x800 + i] = (unsigned char)(0xc0 + i);
    return b;
}

static void folder(void)
{
    Bytes good = driver(0x14c, 9, 7600, 16385);
    Bytes v11 = driver(0x14c, 11, 7601, 22004);
    Bytes bad_machine = driver(0x8664, 9, 7600, 16385);
    Bytes bad_version = driver(0x14c, 7, 7600, 16385);
    Item files[] = {{"input\\wdfldr.sys", good}, {"input\\wdf01000.sys", good}};
    Fixture fixture = {files, 2, 0, 0};
    const WkwdfxIO io = {&fixture, read_file, release, read_cab};
    WkwdfxPair pair;
    WkwdfxVersion version;
    unsigned char *opt = good.data + 0x98;
    WkwdfxBlob short_image = view(good);
    size_t i;
    int ok;

    expect(files, 2, "input", 1, WKWDFX_OK, 9, 7600, 16385);
    expect(files, 2, "input", WKWDFX_FOLDER_111, WKWDFX_VERIFY, 0, 0, 0);
    files[0].bytes = files[1].bytes = v11;
    expect(files, 2, "input", WKWDFX_FOLDER_111, WKWDFX_OK, 11, 7601, 22004);
    files[0].bytes = files[1].bytes = good;
    free(v11.data);
    CHECK(WkwdfxInputLimit("folder\\WDF01000.SYS") == WKWDFX_MAX_DRIVER_SIZE);
    CHECK(WkwdfxInputLimit("wdfldr.sys") == WKWDFX_MAX_DRIVER_SIZE);
    CHECK(WkwdfxInputLimit("update.cab") == WKWDFX_MAX_IMAGE_SIZE);
    expect(files, 1, "input", 1, WKWDFX_SOURCE, 0, 0, 0);
    put32(opt + 16, 0);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put32(opt + 16, 0x4000);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put32(opt + 16, 0x4001);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put32(opt + 16, 0x1000);
    put32(opt + 56, 0);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put32(opt + 56, WKWDFX_MAX_IMAGE_SIZE + 0x1000);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put32(opt + 56, WKWDFX_MAX_IMAGE_SIZE);
    CHECK(WkwdfxReadPair(&io, "input", 1, &pair) == WKWDFX_OK);
    CHECK(pair.images[0].size == WKWDFX_MAX_IMAGE_SIZE && pair.images[1].size == WKWDFX_MAX_IMAGE_SIZE);
    CHECK(pair.images[0].entry_rva == 0x1000 && pair.images[1].entry_rva == 0x1000);
    WkwdfxFreePair(&io, &pair);
    CHECK(!fixture.outstanding);
    put32(opt + 56, 0x4000);
    put16(opt, 0x20b);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put16(opt, 0x10b);
    files[0].bytes = driver(0x14c, 9, 7600, 16385);
    put32(files[0].bytes.data + 0x98 + 16, 0xb03e);
    put32(files[0].bytes.data + 0x98 + 56, 0x12000);
    CHECK(WkwdfxReadPair(&io, "input", 1, &pair) == WKWDFX_OK);
    CHECK(pair.images[0].entry_rva == 0xb03e && pair.images[0].size == 0x12000);
    CHECK(pair.images[1].entry_rva == 0x1000 && pair.images[1].size == 0x4000);
    WkwdfxFreePair(&io, &pair);
    free(files[0].bytes.data);
    files[0].bytes = bad_machine;
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    files[0].bytes = bad_version;
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    free(bad_version.data);
    files[0].bytes = bad_version = driver(0x14c, 9, 7600, 16384);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    free(bad_version.data);
    files[0].bytes = bad_version = driver(0x14c, 9, 7600, 16385);
    put16(bad_version.data + 0x98 + 68, 2);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    put16(bad_version.data + 0x98 + 68, 1);
    put16(bad_version.data + 0x96, 0x2002);
    expect(files, 2, "input", 1, WKWDFX_VERIFY, 0, 0, 0);
    /* A declared 69-byte optional header covers only half of Subsystem. */
    put16(bad_version.data + 0x96, 2);
    put16(bad_version.data + 0x98 + 68, 1);
    put16(bad_version.data + 0x94, 69);
    ok = WkwdfxVersionOf(view(bad_version), &version);
    CHECK(!ok);
    for (i = 0; i < good.size; ++i) {
        short_image.size = i;
        ok = WkwdfxVersionOf(short_image, &version);
        CHECK(!ok);
    }
    put32(good.data + HEADERS + 20, 0xffffffffU);
    ok = WkwdfxVersionOf(view(good), &version);
    CHECK(!ok);
    free(bad_version.data);
    free(bad_machine.data);
    free(good.data);
    puts("WKWDFX folder input, machine, version and PE bounds passed");
}

static const WkwdfxPair metadata_pair = {
    .images = {{0xb03e, 0x12000}, {0x1000, 0x4000}}
};

static void registry(void)
{
    const char base[] = "C:\\KIT\\WKWDF";
    const char service[] = "System\\CurrentControlSet\\Services\\Wdf01000";
    const WkwdfxReg expected[] = {
        {"System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1",
         "Service", "Wdf01000", 0, NULL},
        {service, "ImagePath", "C:\\KIT\\WKWDF\\wdf01000.sys", 0, NULL},
        {service, "Type", NULL, 1, NULL},
        {service, "Start", NULL, 3, NULL},
        {service, "ErrorControl", NULL, 1, NULL},
        {"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit",
         "KmdfLdrEntryRva", NULL, 0xb03e, NULL},
        {"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit",
         "KmdfLdrImageSize", NULL, 0x12000, NULL},
        {"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit",
         "KmdfLibEntryRva", NULL, 0x1000, NULL},
        {"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit",
         "KmdfLibImageSize", NULL, 0x4000, NULL},
        {"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit",
         "KmdfFiles", base, 0, NULL}
    };
    const char *remove_paths[] = {"C:\\KIT\\WKWDF\\wdfldr.sys",
                                  "C:\\KIT\\WKWDF\\wdf01000.sys"};
    WkwdfxReg list[WKWDFX_REG_COUNT];
    char image[WKWDFX_PATH], path[WKWDFX_PATH];
    unsigned i;
    int ok;

    static const unsigned rows_9x[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, WKWDFX_MARKER };

    CHECK(WKWDFX_REG_COUNT_9X == sizeof(expected) / sizeof(expected[0]));
    CHECK(WKWDFX_REG_COUNT_9X == sizeof(rows_9x) / sizeof(rows_9x[0]));
    CHECK(WKWDFX_FILE_COUNT == sizeof(remove_paths) / sizeof(remove_paths[0]));
    ok = WkwdfxPath(image, base, WkwdfxFiles[1]);
    CHECK(ok);
    WkwdfxRegistry(list, base, image, &metadata_pair, 0, NULL, NULL);
    for (i = 0; i < WKWDFX_REG_COUNT_9X; ++i) {
        unsigned row = rows_9x[i];
        CHECK(!strcmp(list[row].key, expected[i].key));
        CHECK(!strcmp(list[row].name, expected[i].name));
        if (expected[i].text) {
            CHECK(list[row].text && !strcmp(list[row].text, expected[i].text));
        } else {
            WkwdfxRegValue value;
            CHECK(!list[row].text && list[row].number == expected[i].number);
            WkwdfxRegData(&list[row], &value);
            CHECK(value.present == 1 && value.type == 4 && value.size == 4);
            CHECK(get32(value.data) == expected[i].number);
        }
    }
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        ok = WkwdfxPath(path, list[WKWDFX_MARKER].text, WkwdfxFiles[i]);
        CHECK(ok);
        CHECK(!strcmp(path, remove_paths[i]));
    }
    {
        static const unsigned char digest[32] = {0x5a}, library_digest[32] = {0xa5};
        WkwdfxRegValue values[WKWDFX_REG_COUNT];
        const char *key = "System\\CurrentControlSet\\Control\\WkWdf\\Microsoft";

        WkwdfxRegistry(list, base, image, &metadata_pair, 1, digest, library_digest);
        for (i = 0; i < WKWDFX_REG_COUNT; ++i)
            WkwdfxRegData(&list[i], &values[i]);
        for (i = WKWDFX_IMAGE_REG_FIRST; i < WKWDFX_MARKER; ++i)
            CHECK(!strcmp(list[i].key, key) && values[i].present);
        CHECK(!strcmp(list[WKWDFX_IMAGE_REG_FIRST].name, "MicrosoftLdrEntryRva"));
        CHECK(values[WKWDFX_IMAGE_REG_FIRST].type == 4 &&
              values[WKWDFX_IMAGE_REG_FIRST].size == 4 &&
              get32(values[WKWDFX_IMAGE_REG_FIRST].data) == metadata_pair.images[0].entry_rva);
        CHECK(!strcmp(list[WKWDFX_IMAGE_REG_FIRST + 1].name, "MicrosoftLdrImageSize"));
        CHECK(values[WKWDFX_IMAGE_REG_FIRST + 1].type == 4 &&
              values[WKWDFX_IMAGE_REG_FIRST + 1].size == 4 &&
              get32(values[WKWDFX_IMAGE_REG_FIRST + 1].data) == metadata_pair.images[0].size);
        CHECK(!strcmp(list[WKWDFX_NT_HASH_REG].name, "MicrosoftLdrSha256"));
        CHECK(values[WKWDFX_NT_HASH_REG].type == 3 &&
              values[WKWDFX_NT_HASH_REG].size == sizeof(digest) &&
              !memcmp(values[WKWDFX_NT_HASH_REG].data, digest, sizeof(digest)));
        CHECK(!strcmp(list[WKWDFX_IMAGE_REG_FIRST + 2].name, "MicrosoftLibEntryRva"));
        CHECK(values[WKWDFX_IMAGE_REG_FIRST + 2].type == 4 &&
              values[WKWDFX_IMAGE_REG_FIRST + 2].size == 4 &&
              get32(values[WKWDFX_IMAGE_REG_FIRST + 2].data) == metadata_pair.images[1].entry_rva);
        CHECK(!strcmp(list[WKWDFX_IMAGE_REG_FIRST + 3].name, "MicrosoftLibImageSize"));
        CHECK(values[WKWDFX_IMAGE_REG_FIRST + 3].type == 4 &&
              values[WKWDFX_IMAGE_REG_FIRST + 3].size == 4 &&
              get32(values[WKWDFX_IMAGE_REG_FIRST + 3].data) == metadata_pair.images[1].size);
        CHECK(!strcmp(list[WKWDFX_NT_LIB_HASH_REG].name, "MicrosoftLibSha256"));
        CHECK(values[WKWDFX_NT_LIB_HASH_REG].type == 3 &&
              values[WKWDFX_NT_LIB_HASH_REG].size == sizeof(library_digest) &&
              !memcmp(values[WKWDFX_NT_LIB_HASH_REG].data, library_digest, sizeof(library_digest)));
        CHECK(!strcmp(list[WKWDFX_MARKER].key, key));
        CHECK(WkwdfxInstallRegistryConflict(list, values, 1) == WKWDFX_MARKER);
        WkwdfxRegistry(list, base, image, NULL, 1, NULL, NULL);
        for (i = WKWDFX_NT_HASH_REG; i <= WKWDFX_NT_LIB_HASH_REG; ++i) {
            CHECK(list[i].key && list[i].name);
            WkwdfxRegData(&list[i], &values[i]);
            CHECK(!values[i].present);
        }
        values[WKWDFX_SERVICE_IMAGE].data[0] = 'D';
        CHECK(WkwdfxInstallRegistryConflict(list, values, 1) != WKWDFX_MARKER);
    }
    puts("WKWDFX 9x and protected NT install and remove lists passed");
}

static void update_cabinet(void)
{
    Bytes inner = stored(NULL, 0);
    Bytes padded = allocate(inner.size + 5);
    Item member = {"Windows6.1-KB2685811-x86.cab", padded};
    Item resource = {"KMDF-1.11-WIN-6.1.MSU", {NULL, 0}};
    Bytes msu, image;
    WkwdfxBlob out;
    const char *name;
    int ok;
    Fixture fixture = {NULL, 0, 0, 0};
    const WkwdfxIO io = {&fixture, read_file, release, read_cab};

    memcpy(padded.data, inner.data, inner.size);
    msu = stored(&member, 1);
    resource.bytes = allocate(msu.size + 3);
    memcpy(resource.bytes.data, msu.data, msu.size);
    image = resources(0x14c, 10, NULL, &resource, 1);
    ok = WkwdfxUpdateCabinet(&io, view(image), &name, &out);
    CHECK(ok);
    CHECK(!strcmp(name, member.name) && out.size == inner.size);
    CHECK(out.data && !memcmp(out.data, inner.data, inner.size));
    release(&fixture, out);
    free(image.data);
    free(msu.data);

    put32(padded.data + 8, padded.size + 1);
    free(resource.bytes.data);
    resource.bytes = stored(&member, 1);
    image = resources(0x14c, 10, NULL, &resource, 1);
    ok = WkwdfxUpdateCabinet(&io, view(image), &name, &out);
    CHECK(!ok);
    CHECK(!fixture.outstanding);
    free(image.data);
    free(resource.bytes.data);
    free(padded.data);
    free(inner.data);

}

static void cabinet_input(void)
{
    static const unsigned char bytes[] = "tabledata";
    WkwdfxBlob blob = {bytes, sizeof(bytes) - 1};
    WkwdfxCabInput *table = WkwdfxCabOpen(blob);
    WkwdfxCabInput *data = WkwdfxCabOpen(blob);
    unsigned char buffer[8];

    /* FDI reads a table entry, extracts a member, then resumes the table. */
    CHECK(table && data);
    CHECK(WkwdfxCabRead(table, buffer, 2) == 2 && !memcmp(buffer, "ta", 2));
    CHECK(WkwdfxCabSeek(data, 5, SEEK_SET) == 5);
    CHECK(WkwdfxCabRead(data, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "data", 4));
    CHECK(WkwdfxCabRead(table, buffer, 3) == 3 && !memcmp(buffer, "ble", 3));
    CHECK(WkwdfxCabSeek(data, 1, SEEK_CUR) == -1);
    CHECK(WkwdfxCabSeek(data, -2, SEEK_END) == 7);
    CHECK(WkwdfxCabRead(data, buffer, 2) == 2 && !memcmp(buffer, "ta", 2));
    free(data);
    free(table);
}

static void cabinet_result(void)
{
    static const int expected[32] = {
        0, 0, 0, 0, 0, 0, 0, 0,   /* neither copy nor destroy succeeded */
        0, 0, 0, 0, 0, 0, 0, 1,   /* destroy and intentional complete stop */
        0, 0, 0, 0, 0, 0, 0, 0,   /* copy succeeded, destroy failed */
        1, 1, 1, 1, 1, 1, 1, 1    /* copy and destroy succeeded */
    };
    unsigned i;
    int ok;

    for (i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        ok = WkwdfxCabinetResult(!!(i & 16), !!(i & 8), !!(i & 4), !!(i & 2), !!(i & 1));
        CHECK(ok == expected[i]);
    }
    {
        Fixture fixture = {NULL, 0, 0, 0};
        WkwdfxBlob member, output = {NULL, 0};
        static const unsigned char byte = 42;

        /* A completed member can still be followed by either FDI failure. */
        copy_blob(&fixture, &member, &byte, 1);
        ok = WkwdfxCabinetResult(0, 1, 0, 0, 1);
        CHECK(!WkwdfxCabinetFinish(ok, 1, 0, member, &output, release, &fixture));
        CHECK(!output.data && !output.size && !fixture.outstanding);
        copy_blob(&fixture, &member, &byte, 1);
        ok = WkwdfxCabinetResult(1, 0, 0, 0, 1);
        CHECK(!WkwdfxCabinetFinish(ok, 1, 0, member, &output, release, &fixture));
        CHECK(!output.data && !output.size && !fixture.outstanding);
        copy_blob(&fixture, &member, &byte, 1);
        CHECK(WkwdfxCabinetFinish(1, 1, 0, member, &output, release, &fixture));
        CHECK(output.data == member.data && output.size == 1 && fixture.outstanding == 1);
        release(&fixture, output);
    }
    puts("WKWDFX cabinet validation and FDI completion passed");
}

static void directory_attributes(void)
{
    int plain;

    CHECK(WkwdfxReparseSource(WKWDFX_ATTR_REPARSE_POINT));
    CHECK(WkwdfxReparseSource(WKWDFX_ATTR_REPARSE_POINT | WKWDFX_ATTR_DIRECTORY));
    CHECK(!WkwdfxReparseSource(0xffffffffUL));
    CHECK(!WkwdfxReparseSource(WKWDFX_ATTR_DIRECTORY));

    plain = WkwdfxPlainDirectory(WKWDFX_ATTR_DIRECTORY | 1);
    CHECK(plain);
    plain = WkwdfxPlainDirectory(WKWDFX_ATTR_DIRECTORY | WKWDFX_ATTR_REPARSE_POINT);
    CHECK(!plain);
    plain = WkwdfxPlainDirectory(WKWDFX_ATTR_REPARSE_POINT);
    CHECK(!plain);
    plain = WkwdfxPlainDirectory(0xffffffffUL);
    CHECK(!plain);
}

/* Install recovery (design record 0095) over a fake disk and registry. */
enum { SLOT_DEST0, SLOT_DEST1, SLOT_STAGE0, SLOT_STAGE1, SLOT_OLD0, SLOT_OLD1,
       SLOT_BAK0, SLOT_BAK1, SLOT_PROOF, SLOT_TEMP0, SLOT_TEMP1, SLOT_CAB0, SLOT_CAB1, SLOT_COUNT };

typedef struct {
    unsigned char file[SLOT_COUNT];
    int dir, has_pending;
    WkwdfxRegValue reg[WKWDFX_REG_COUNT];
    WkwdfxPending pending;
} InstallState;

static InstallState fx;
static int foreign_file; /* retire9x: a file of no slot in the folder */
static char slot_dir[WKWDFX_PATH], slot_paths[SLOT_COUNT][WKWDFX_PATH];
static int budget, dead, swap_dest0, swap_scratch, dir_appears;
static unsigned partial_slot = SLOT_COUNT, unreadable_slot = SLOT_COUNT;
static unsigned step_number, stop_number, flushed;
static jmp_buf stopped;
/* retire9x: a file in use (its calls fail as a sharing violation), from the
 * start or from a step on; the registry writes in order; journal saves. */
static unsigned locked_slot = SLOT_COUNT, lock_step, lock_step_slot = SLOT_COUNT;
static int lock_seen, delete_pending_fails, delete_pending_unflushed;
static unsigned put_log[64], put_count, remove_saves;

static unsigned slot(const char *path)
{
    unsigned i;

    for (i = 0; i < SLOT_COUNT; ++i)
        if (!strcmp(path, slot_paths[i]))
            return i;
    abort();
}

static int spend(void)
{
    if (dead)
        return 0;
    if (!budget) {
        dead = 1;
        return 0;
    }
    if (budget > 0)
        --budget;
    return 1;
}

static int fx_digest(void *context, const char *path, unsigned char *digest)
{
    unsigned i = slot(path);
    unsigned char c = fx.file[i];

    (void)context;
    if (i == locked_slot && c) {
        lock_seen = 1;
        return -1;
    }
    if (dead || i == unreadable_slot)
        return -1;
    if (!c)
        return 0;
    memset(digest, c, 32);
    return 1;
}

static int fx_move(void *context, const char *from, const char *to)
{
    unsigned a = slot(from), b = slot(to);

    (void)context;
    if (swap_dest0 && a == SLOT_DEST0 && b == SLOT_OLD0) {
        fx.file[a] = 7;     /* replaced between the check and the rename */
        swap_dest0 = 0;
    }
    if (b == SLOT_TEMP0 || b == SLOT_TEMP1) {
        CHECK(fx.has_pending && !strcmp(fx.pending.scratch_name, strrchr(to, '\\') + 1));
        CHECK(!strcmp(fx.pending.scratch_source, from));
        CHECK(fx.pending.scratch_digest[0] == fx.file[a]);
    }
    if (swap_scratch && (b == SLOT_TEMP0 || b == SLOT_TEMP1)) {
        fx.file[a] = 7;
        swap_scratch = 0;
    }
    if (a == locked_slot || b == locked_slot) {
        lock_seen = 1;
        return 0;
    }
    if (!fx.file[a] || fx.file[b] || !spend())
        return 0;
    fx.file[b] = fx.file[a];
    fx.file[a] = 0;
    if (b == SLOT_DEST0 || b == SLOT_DEST1)
        flushed &= ~(1u << b);
    return 1;
}

static int fx_exists(void *context, const char *path)
{
    (void)context;
    return dead ? -1 : fx.file[slot(path)] != 0;
}

static int fx_flush(void *context, const char *path)
{
    unsigned i = slot(path);

    (void)context;
    if (!fx.file[i] || !spend())
        return 0;
    flushed |= 1u << i;
    return 1;
}

static int fx_discard(void *context, const char *path, const unsigned char *digest)
{
    unsigned i = slot(path);

    (void)context;
    if (!fx.file[i] || fx.file[i] != digest[0] || !spend())
        return 0;
    fx.file[i] = 0;
    return 1;
}

static int fx_write_new(void *context, const char *path, WkwdfxBlob blob)
{
    unsigned i = slot(path);

    (void)context;
    if (fx.file[i] || !fx.dir || !spend())
        return 0;
    if (i == partial_slot) {
        WkwdfxBlob prefix = {blob.data, blob.size / 2};

        CHECK(prefix.size && prefix.size < blob.size);
        /* The fake disk tags the truncated prefix with a different digest. */
        fx.file[i] = prefix.data[0] | 0x80;
        longjmp(stopped, 1);
    }
    fx.file[i] = blob.data[0];
    return 1;
}

static int fx_stage_backup(void *context, const char *backup, const char *stage,
                           const unsigned char *digest)
{
    unsigned char bytes = fx.file[slot(backup)];
    unsigned char original[2] = {bytes, 3};
    WkwdfxBlob blob = {original, sizeof(original)};

    return bytes && bytes == digest[0] && fx_write_new(context, stage, blob);
}

static int fx_make_dir(void *context, const char *dir)
{
    (void)context;
    CHECK(!strcmp(dir, slot_dir));
    if (dir_appears) {
        fx.dir = 1;         /* someone else made it after the check */
        dir_appears = 0;
    }
    if (fx.dir || !spend())
        return 0;
    fx.dir = 1;
    return 1;
}

static int fx_remove_dir(void *context, const char *dir)
{
    unsigned i;

    (void)context;
    CHECK(!strcmp(dir, slot_dir));
    if (!fx.dir)
        return 1;
    for (i = 0; i < SLOT_COUNT; ++i)
        if (fx.file[i])
            return 0;
    if (foreign_file)
        return 0;
    if (!spend())
        return -1;
    fx.dir = 0;
    return 1;
}

static int fx_reg_get(void *context, unsigned index, WkwdfxRegValue *out)
{
    (void)context;
    if (dead)
        return 0;
    *out = fx.reg[index];
    return 1;
}

static int fx_reg_put(void *context, unsigned index, const WkwdfxRegValue *value)
{
    unsigned i;

    (void)context;
    CHECK(fx.pending.kind < WKWDFX_PENDING_EXTRACT);
    if (!spend())
        return 0;
    if (fx.pending.kind == WKWDFX_PENDING_REMOVE && !value->present) {
        CHECK(!fx.file[SLOT_STAGE0] && !fx.file[SLOT_STAGE1]);
        CHECK(!fx.file[SLOT_OLD0] && !fx.file[SLOT_OLD1]);
        /* Only backups whose digest matches the remove record must be gone. */
        for (i = 0; i < 2; ++i)
            if (fx.pending.action[i] == WKWDFX_ACTION_REPLACE)
                CHECK(fx.file[SLOT_BAK0 + i] != fx.pending.prior[i][0]);
        CHECK(!fx.file[SLOT_TEMP0] && !fx.file[SLOT_TEMP1]);
    }
    if (index == WKWDFX_MARKER && WkwdfxRegSame(value, &fx.pending.after[index])) {
        for (i = WKWDFX_IMAGE_REG_FIRST; i < WKWDFX_MARKER; ++i) {
            if (fx.pending.kind == WKWDFX_PENDING_INSTALL)
                CHECK(WkwdfxRegSame(&fx.reg[i], &fx.pending.after[i]));
            else if (WkwdfxRegSame(&fx.pending.before[i], &fx.pending.after[i])) {
                if (!WkwdfxRegSame(&fx.reg[i], &fx.pending.after[i]))
                    return 0;
            } else if (fx.pending.before[i].present) {
                CHECK(!WkwdfxRegSame(&fx.reg[i], &fx.pending.before[i]));
            }
        }
    }
    fx.reg[index] = *value;
    if (!value->present)
        memset(&fx.reg[index], 0, sizeof(fx.reg[index]));
    if (put_count < sizeof(put_log) / sizeof(put_log[0]))
        put_log[put_count++] = index;
    return 1;
}

static int fx_save_pending(void *context, const WkwdfxPending *pending)
{
    unsigned i;

    (void)context;
    if (!pending && delete_pending_fails) {
        --delete_pending_fails;
        return 0;
    }
    if (!spend())
        return 0;
    if (pending && pending->kind == WKWDFX_PENDING_REMOVE)
        ++remove_saves;
    if (pending && fx.has_pending && fx.pending.state == WKWDFX_PENDING_PREPARED &&
        pending->state == WKWDFX_PENDING_COMMITTED)
        for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
            if (pending->action[i] == WKWDFX_ACTION_REPLACE ||
                (pending->kind == WKWDFX_PENDING_INSTALL &&
                 pending->action[i] == WKWDFX_ACTION_CREATE))
                CHECK(flushed & (1u << (SLOT_DEST0 + i)));
    fx.has_pending = pending != NULL;
    if (pending)
        fx.pending = *pending;
    /* A deletion that stands with a failed flush (WKWDFX's retire9x). */
    if (!pending && delete_pending_unflushed) {
        delete_pending_unflushed = 0;
        return 2;
    }
    return 1;
}

static void fx_step(void *context)
{
    (void)context;
    if (++step_number == stop_number)
        longjmp(stopped, 1);
    if (step_number == lock_step)
        locked_slot = lock_step_slot;
}

static WkwdfxReg fx_entries[WKWDFX_REG_COUNT];
static int fx_nt;

static WkwdfxInstallIO fx_io = {
    NULL, fx_digest, fx_move, fx_exists, fx_discard, fx_flush, fx_stage_backup,
    fx_write_new, fx_make_dir, fx_remove_dir, fx_reg_get, fx_reg_put, fx_save_pending, fx_step, fx_entries,
    0
};

static void reg_number(WkwdfxRegValue *value, unsigned char n)
{
    memset(value, 0, sizeof(*value));
    value->present = 1;
    value->type = 4;
    value->size = 4;
    value->data[0] = n;
}

static int same_state(const InstallState *a, const InstallState *b)
{
    unsigned i;

    if (memcmp(a->file, b->file, sizeof(a->file)) || a->dir != b->dir || a->has_pending != b->has_pending)
        return 0;
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        if (!WkwdfxRegSame(&a->reg[i], &b->reg[i]))
            return 0;
    return 1;
}

static void fixture_paths(const char *dir)
{
    unsigned i;

    strcpy(slot_dir, dir);
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i)
        CHECK(WkwdfxPendingPaths(dir, i, slot_paths[SLOT_DEST0 + i], slot_paths[SLOT_STAGE0 + i],
                                 slot_paths[SLOT_OLD0 + i], slot_paths[SLOT_BAK0 + i]));
    CHECK(WkwdfxPath(slot_paths[SLOT_PROOF], dir, WKWDFX_DIR_MARKER));
    CHECK(WkwdfxScratchPath(dir, 0, slot_paths[SLOT_TEMP0]));
    CHECK(WkwdfxScratchPath(dir, 1, slot_paths[SLOT_TEMP1]));
    CHECK(WkwdfxPath(slot_paths[SLOT_CAB0], dir, WkwdfxCabinetNames[0]));
    CHECK(WkwdfxPath(slot_paths[SLOT_CAB1], dir, WkwdfxCabinetNames[1]));
}

/* fresh: no directory, both files created, registry empty. Otherwise the
 * directory exists, wdfldr.sys (5) is replaced with a new backup, and
 * wdf01000.sys is created; two values exist before. */
static void install_setup(int fresh, InstallState *initial, InstallState *final, WkwdfxPending *p)
{
    static const unsigned char oversized[WKWDFX_REG_DATA + 1] = {93};
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    unsigned i;

    memset(&fx, 0, sizeof(fx));
    memset(p, 0, sizeof(*p));
    strcpy(p->dir, "C:\\K");
    fixture_paths(p->dir);
    step_number = flushed = 0;
    memset(p->proof, 'W', 32);
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        p->action[i] = WKWDFX_ACTION_CREATE;
        memset(p->installed[i], 1 + i, 32);
    }
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        reg_number(&p->after[i], (unsigned char)(10 + i));
    WkwdfxRegistry(fx_entries, "", "", NULL, fx_nt, NULL, NULL);
    WkwdfxRegistry(entries, p->dir, "", &metadata_pair, fx_nt, p->installed[0], p->installed[1]);
    for (i = WKWDFX_IMAGE_REG_FIRST; i < WKWDFX_MARKER; ++i)
        WkwdfxRegData(&entries[i], &p->after[i]);
    if (fresh) {
        p->made_dir = 1;
    } else {
        fx.dir = 1;
        fx.file[SLOT_DEST0] = 5;
        p->action[0] = WKWDFX_ACTION_REPLACE;
        p->new_backup[0] = 1;
        memset(p->prior[0], 5, 32);
        reg_number(&fx.reg[0], 10);     /* already as written */
        reg_number(&fx.reg[WKWDFX_MARKER], 99); /* an earlier marker */
        reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST], 42);
        fx.reg[WKWDFX_IMAGE_REG_FIRST].type = 1; /* wrong type */
        fx.reg[WKWDFX_IMAGE_REG_FIRST + 1] = fx.reg[WKWDFX_IMAGE_REG_FIRST];
        fx.reg[WKWDFX_IMAGE_REG_FIRST + 1].size = sizeof(oversized);
        fx.reg[WKWDFX_IMAGE_REG_FIRST + 1].large_data = oversized;
    }
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        p->before[i] = fx.reg[i];
    *initial = fx;
    *final = fx;
    final->dir = 1;
    final->file[SLOT_DEST0] = 1;
    final->file[SLOT_DEST1] = 2;
    if (!fresh)
        final->file[SLOT_BAK0] = 5;
    else
        final->file[SLOT_PROOF] = 'W';
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        final->reg[i] = p->after[i];
}

static enum WkwdfxInstallResult install_attempt(int fresh, int crash, InstallState *initial,
                                                InstallState *final)
{
    static const unsigned char one = 1, two = 2, five = 5;
    WkwdfxBlob files[WKWDFX_FILE_COUNT] = {{&one, 1}, {&two, 1}};
    WkwdfxBlob previous[WKWDFX_FILE_COUNT] = {{&five, 1}, {NULL, 0}};
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];

    install_setup(fresh, initial, final, &p);
    budget = crash;
    dead = 0;
    return WkwdfxInstallRun(&fx_io, &p, files, previous, blocking);
}

/* A later run: recover from the stored record, possibly interrupted again. */
static enum WkwdfxInstallResult restart(int crash, char *blocking)
{
    WkwdfxPending p;

    dead = 0;
    budget = crash;
    step_number = 0;
    blocking[0] = '\0';
    if (!fx.has_pending)
        return WKWDFX_INSTALL_FAILED;
    p = fx.pending;
    return WkwdfxRecover(&fx_io, &p, blocking);
}

static void install_recovery(void)
{
    InstallState initial, final, crashed;
    enum WkwdfxInstallResult result;
    char blocking[WKWDFX_PATH];
    int fresh, crash, again, steps, checked_publication = 0, checked_marker = 0;
    unsigned last_image_value = fx_nt ? WKWDFX_NT_LIB_HASH_REG : WKWDFX_IMAGE_REG_FIRST + 3;

    for (fresh = 0; fresh < 2; ++fresh) {
        result = install_attempt(fresh, -1, &initial, &final);
        CHECK(result == WKWDFX_INSTALL_DONE && !dead && same_state(&fx, &final));
        for (crash = 0;; ++crash) {
            result = install_attempt(fresh, crash, &initial, &final);
            if (!dead) {
                CHECK(result == WKWDFX_INSTALL_DONE && same_state(&fx, &final));
                break;
            }
            CHECK(result != WKWDFX_INSTALL_DONE);
            crashed = fx;
            /* Interrupt the recovery itself at every step, then finish it. */
            for (again = 0;; ++again) {
                fx = crashed;
                result = restart(again, blocking);
                if (!dead)
                    break;
                result = restart(-1, blocking);
                CHECK(result == WKWDFX_INSTALL_FAILED || result == WKWDFX_INSTALL_DONE);
                CHECK(same_state(&fx, result == WKWDFX_INSTALL_DONE ? &final : &initial));
            }
            CHECK(result == WKWDFX_INSTALL_FAILED || result == WKWDFX_INSTALL_DONE);
            CHECK(same_state(&fx, result == WKWDFX_INSTALL_DONE ? &final : &initial));
            CHECK(!fx.has_pending);
            if (result == WKWDFX_INSTALL_DONE)
                CHECK(crashed.has_pending && crashed.pending.state == WKWDFX_PENDING_COMMITTED);

            /* After the first publication: a foreign file now at the
             * replaced destination is kept and blocks; the record stays. */
            if (!fresh && crashed.file[SLOT_DEST0] == 1 && crashed.file[SLOT_OLD0] == 5 &&
                !crashed.reg[1].present) {
                fx = crashed;
                fx.file[SLOT_DEST0] = 7;
                result = restart(-1, blocking);
                CHECK(result == WKWDFX_INSTALL_STUCK && !strcmp(blocking, slot_paths[SLOT_DEST0]));
                CHECK(fx.has_pending && fx.file[SLOT_DEST0] == 7 && fx.file[SLOT_OLD0] == 5);
                fx.file[SLOT_DEST0] = 1;    /* the user puts it back; the retry finishes */
                result = restart(-1, blocking);
                CHECK(result == WKWDFX_INSTALL_FAILED && same_state(&fx, &initial));
                checked_publication = 1;
            }
            /* Just before the final marker: a value changed by someone else
             * is kept, every other value goes back. */
            if (crashed.pending.state == WKWDFX_PENDING_PREPARED && crashed.has_pending &&
                WkwdfxRegSame(&crashed.reg[last_image_value], &crashed.pending.after[last_image_value]) &&
                !WkwdfxRegSame(&crashed.reg[WKWDFX_MARKER], &crashed.pending.after[WKWDFX_MARKER])) {
                fx = crashed;
                reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST], 77);
                result = restart(-1, blocking);
                CHECK(result == WKWDFX_INSTALL_FAILED && fx.reg[WKWDFX_IMAGE_REG_FIRST].data[0] == 77);
                fx.reg[WKWDFX_IMAGE_REG_FIRST] = initial.reg[WKWDFX_IMAGE_REG_FIRST];
                CHECK(same_state(&fx, &initial));
                checked_marker = 1;
            }
        }
        steps = crash;
        CHECK(steps > 6);
    }
    CHECK(checked_publication && checked_marker);

    /* A foreign file swapped in just before the rename goes back and stays. */
    swap_dest0 = 1;
    result = install_attempt(0, -1, &initial, &final);
    initial.file[SLOT_DEST0] = 7;
    CHECK(result == WKWDFX_INSTALL_FAILED && !dead && same_state(&fx, &initial));
    /* A folder someone else made after the check is never removed. */
    dir_appears = 1;
    result = install_attempt(1, -1, &initial, &final);
    initial.dir = 1;
    CHECK(result == WKWDFX_INSTALL_FAILED && same_state(&fx, &initial));

    /* A record that does not validate is never acted on. */
    {
        WkwdfxPending p;

        memset(&p, 0, sizeof(p));
        CHECK(!WkwdfxPendingValid(&p));
        p.version = fx_nt ? WKWDFX_PENDING_NT_VERSION : WKWDFX_PENDING_VERSION;
        p.state = WKWDFX_PENDING_PREPARED;
        strcpy(p.dir, "C:\\K");
        CHECK(WkwdfxPendingValid(&p));
        p.new_backup[1] = 1;
        CHECK(!WkwdfxPendingValid(&p));
        p.new_backup[1] = 0;
        p.after[2].size = WKWDFX_REG_DATA + 1;
        CHECK(!WkwdfxPendingValid(&p));
        p.after[2].size = 0;
        memset(p.dir, 'x', sizeof(p.dir));
        CHECK(!WkwdfxPendingValid(&p));
        CHECK(WkwdfxRecover(&fx_io, &p, blocking) == WKWDFX_INSTALL_STUCK);
    }
    puts("WKWDFX install interrupted at every step recovers (record 0095)");
}

static void nt_ledger_reinstall(void)
{
    static const unsigned char one = 1, two = 2;
    const WkwdfxBlob files[WKWDFX_FILE_COUNT] = {{&one, 1}, {&two, 1}};
    const char *owner;
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    WkwdfxLedger record, decoded;
    WkwdfxPending install, remove;
    InstallState initial, installed;
    char blocking[WKWDFX_PATH];
    unsigned i, test, changed = WKWDFX_IMAGE_REG_FIRST;

    install_setup(1, &initial, &installed, &install);
    CHECK(fx_nt);
    memset(&record, 0, sizeof(record));
    record.version = WKWDFX_LEDGER_VERSION;
    record.made_dir = install.made_dir;
    strcpy(record.dir, install.dir);
    memcpy(record.owner, install.action, sizeof(record.owner));
    memcpy(record.installed, install.installed, sizeof(record.installed));
    WkwdfxRegistry(entries, install.dir, slot_paths[SLOT_DEST1], &metadata_pair,
                   1, record.installed[0], record.installed[1]);
    for (i = 0; i < WKWDFX_MARKER; ++i)
        WkwdfxRegData(&entries[i], &install.after[i]);
    CHECK(!strcmp(entries[WKWDFX_MARKER].key, WKWDFX_NT_KEY));
    CHECK(WkwdfxWriteLedger(&install.after[WKWDFX_MARKER], &record, "WdmKit"));
    budget = -1;
    dead = 0;
    CHECK(WkwdfxInstallRun(&fx_io, &install, files, NULL, blocking) == WKWDFX_INSTALL_DONE);

    CHECK(install.version == WKWDFX_PENDING_NT_VERSION && WkwdfxPendingValid(&install));
    installed = fx;
    memset(&remove, 0, sizeof(remove));
    memcpy(remove.before, fx.reg, sizeof(remove.before));
    CHECK(WkwdfxReadLedger(&remove.before[WKWDFX_MARKER], &decoded, &owner));
    CHECK(!strcmp(owner, "WdmKit") && !strcmp(decoded.dir, install.dir));
    strcpy(remove.dir, decoded.dir);
    remove.made_dir = decoded.made_dir;
    memcpy(remove.action, decoded.owner, sizeof(remove.action));
    memcpy(remove.installed, decoded.installed, sizeof(remove.installed));
    memcpy(remove.proof, install.proof, sizeof(remove.proof));
    CHECK(!memcmp(decoded.owner, install.action, sizeof(decoded.owner)));
    WkwdfxRegistry(entries, remove.dir, slot_paths[SLOT_DEST1], &metadata_pair,
                   1, decoded.installed[0], decoded.installed[1]);
    /* The loader hash matches despite the edited RVA and missing file.
     * The library's hash differs, is absent, or has no ledger counterpart. */
    for (test = 0; test < 3; ++test) {
        unsigned hash = WKWDFX_NT_LIB_HASH_REG;

        fx = installed;
        fx.file[SLOT_DEST0] = 0;
        reg_number(&fx.reg[changed], 77);
        if (test == 0)
            fx.reg[hash].data[0] ^= 1;
        else if (test == 1) {
            memset(&fx.reg[hash], 0, sizeof(fx.reg[hash]));
            entries[hash].digest = NULL;
        } else
            entries[hash].digest = NULL;
        memcpy(remove.before, fx.reg, sizeof(remove.before));
        memset(remove.after, 0, sizeof(remove.after));
        WkwdfxRemoveRegistry(entries, &remove, NULL);
        CHECK(WkwdfxRemoveRun(&fx_io, &remove, blocking) == WKWDFX_INSTALL_DONE);
        CHECK(remove.version == WKWDFX_PENDING_NT_VERSION && WkwdfxPendingValid(&remove));
        CHECK(!fx.reg[changed].present && !fx.reg[changed + 1].present);
        CHECK(!fx.reg[WKWDFX_NT_HASH_REG].present);
        CHECK(WkwdfxRegSame(&fx.reg[changed + 2], &remove.before[changed + 2]));
        CHECK(WkwdfxRegSame(&fx.reg[changed + 3], &remove.before[changed + 3]));
        CHECK(WkwdfxRegSame(&fx.reg[hash], &remove.before[hash]));
    }

    entries[WKWDFX_NT_LIB_HASH_REG].digest = decoded.installed[1];

    fx = installed;
    memcpy(remove.before, fx.reg, sizeof(remove.before));
    memset(remove.after, 0, sizeof(remove.after));
    WkwdfxRemoveRegistry(entries, &remove, NULL);
    CHECK(WkwdfxRemoveRun(&fx_io, &remove, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(same_state(&fx, &initial));

    WkwdfxRegistry(entries, install.dir, slot_paths[SLOT_DEST1], &metadata_pair,
                   1, install.installed[0], install.installed[1]);
    CHECK(WkwdfxInstallRegistryConflict(entries, fx.reg, 1) == WKWDFX_MARKER);
    CHECK(WkwdfxInstallRun(&fx_io, &install, files, NULL, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(WkwdfxRegSame(&fx.reg[WKWDFX_MARKER], &install.after[WKWDFX_MARKER]));
    CHECK(!fx.has_pending);
    puts("WKWDFX protected NT binary ledger: install, remove, install");
}

static void nt_journal_contract(void)
{
    InstallState initial, final;
    WkwdfxPending p, decoded;
    WkwdfxInstallIO incomplete = fx_io;
    char blocking[WKWDFX_PATH];
    Bytes encoded;

    install_setup(0, &initial, &final, &p);
    p.version = WKWDFX_PENDING_VERSION;
    p.state = WKWDFX_PENDING_PREPARED;
    encoded = allocate(WkwdfxPendingSize(&p));
    CHECK(WkwdfxPendingEncode(&p, encoded.data));
    memset(&decoded, 0xff, sizeof(decoded));
    CHECK(WkwdfxPendingDecode(&decoded, encoded.data, encoded.size));
    CHECK(!decoded.before[WKWDFX_NT_HASH_REG].present &&
          !decoded.after[WKWDFX_NT_LIB_HASH_REG].present);
    WkwdfxRegistry(fx_entries, "", "", NULL, 1, NULL, NULL);
    CHECK(WkwdfxRecover(&fx_io, &decoded, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(!strcmp(blocking, "KmdfPending") && same_state(&fx, &initial));
    free(encoded.data);

    incomplete.entries = NULL;
    CHECK(WkwdfxInstallRun(&incomplete, &p, NULL, NULL, blocking) == WKWDFX_INSTALL_FAILED);
    CHECK(WkwdfxRemoveRun(&incomplete, &p, blocking) == WKWDFX_INSTALL_FAILED);
    CHECK(WkwdfxRecover(&incomplete, &decoded, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(!strcmp(blocking, "KmdfPending") && same_state(&fx, &initial));
    puts("WKWDFX NT refuses a legacy pending format and transactions require a registry table");
}

static void pending_encoding(void)
{
    struct OldValue {
        unsigned long type, size, present;
        unsigned char data[WKWDFX_REG_DATA];
    };
    struct OldRecord {
        unsigned long version, state;
        unsigned char made_dir, action[2], new_backup[2], unused[3];
        unsigned char prior[2][32], installed[2][32], proof[32];
        char dir[WKWDFX_PATH];
        struct OldValue before[6], after[6];
        unsigned long kind;
        char scratch_name[sizeof("WKWR0000.TMP")], scratch_source[WKWDFX_PATH];
        unsigned char scratch_digest[32];
    } old;
    InstallState initial, final;
    WkwdfxPending p, decoded;
    size_t size;
    unsigned i;
    Bytes encoded;

    install_setup(0, &initial, &final, &p);
    p.version = fx_nt ? WKWDFX_PENDING_NT_VERSION : WKWDFX_PENDING_VERSION;
    p.state = WKWDFX_PENDING_PREPARED;
    size = WkwdfxPendingSize(&p);
    CHECK(size);
    encoded = allocate(size);
    decoded = p;
    decoded.before[WKWDFX_IMAGE_REG_FIRST + 1].large_data = NULL;
    encoded.data[0] = 0xa5;
    CHECK(!WkwdfxPendingEncode(&decoded, encoded.data));
    CHECK(encoded.data[0] == 0xa5);
    CHECK(WkwdfxPendingEncode(&p, encoded.data));
    CHECK(!WkwdfxPendingDecode(&decoded, encoded.data, size - 1));
    CHECK(WkwdfxPendingDecode(&decoded, encoded.data, size));
    for (i = 0; i < WKWDFX_REG_COUNT; ++i) {
        CHECK(WkwdfxRegSame(&p.before[i], &decoded.before[i]));
        CHECK(WkwdfxRegSame(&p.after[i], &decoded.after[i]));
    }
    CHECK(decoded.before[WKWDFX_IMAGE_REG_FIRST + 1].large_data !=
          p.before[WKWDFX_IMAGE_REG_FIRST + 1].large_data);
    free(encoded.data);

    /* Six-value records map their last snapshot to the current marker. */
    memset(&old, 0, sizeof(old));
    old.version = 1;
    old.state = WKWDFX_PENDING_PREPARED;
    strcpy(old.dir, p.dir);
    old.before[5].present = old.after[5].present = 1;
    old.before[5].type = old.after[5].type = 4;
    old.before[5].size = old.after[5].size = 4;
    old.before[5].data[0] = 42;
    old.after[5].data[0] = 43;
    size = offsetof(struct OldRecord, kind);
    CHECK(!WkwdfxPendingDecode(&decoded, (const unsigned char *)&old, size - 1));
    CHECK(WkwdfxPendingDecode(&decoded, (const unsigned char *)&old, size));
    CHECK(decoded.kind == WKWDFX_PENDING_INSTALL && !decoded.scratch_name[0]);
    CHECK(decoded.before[WKWDFX_MARKER].data[0] == 42);
    CHECK(decoded.after[WKWDFX_MARKER].data[0] == 43);
    CHECK(!decoded.before[WKWDFX_IMAGE_REG_FIRST].present);
    old.version = 2;
    old.kind = WKWDFX_PENDING_REMOVE;
    memset(&old.after[5], 0, sizeof(old.after[5]));
    CHECK(WkwdfxPendingDecode(&decoded, (const unsigned char *)&old, sizeof(old)));
    CHECK(decoded.kind == WKWDFX_PENDING_REMOVE);
    CHECK(decoded.before[WKWDFX_MARKER].data[0] == 42);
    CHECK(!decoded.after[WKWDFX_MARKER].present);
    puts("WKWDFX pending records retain oversized snapshots and read versions 1 and 2");
}

static void remove_setup(int fresh, WkwdfxPending *p, InstallState *installed,
                         InstallState *removed)
{
    InstallState before;
    unsigned i;

    install_setup(fresh == 1, &before, installed, p);
    if (fresh == 2) {
        p->action[1] = WKWDFX_ACTION_REPLACE;
        memset(p->prior[1], 6, 32);
        before.file[SLOT_DEST1] = installed->file[SLOT_BAK1] = 6;
    }
    fx = *installed;
    *removed = before;
    memset(removed->reg, 0, sizeof(removed->reg));
    memset(p->new_backup, 0, sizeof(p->new_backup));
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        p->before[i] = fx.reg[i];
    memset(p->after, 0, sizeof(p->after));
    budget = -1;
    dead = 0;
}

static void remove_9x_v1_ledger(void)
{
    InstallState installed, removed;
    WkwdfxPending p;
    WkwdfxLedger record, decoded;
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    unsigned char digest[32];
    const char *owner;
    int known_image[WKWDFX_FILE_COUNT];
    char blocking[WKWDFX_PATH];
    unsigned i;

    CHECK(!fx_nt);
    remove_setup(1, &p, &installed, &removed);
    memset(&record, 0, sizeof(record));
    record.version = 1;
    record.made_dir = p.made_dir;
    strcpy(record.dir, p.dir);
    memcpy(record.owner, p.action, sizeof(record.owner));
    memcpy(record.installed, p.installed, sizeof(record.installed));
    CHECK(WkwdfxWriteLedger(&fx.reg[WKWDFX_MARKER], &record, "WdmKit"));
    p.before[WKWDFX_MARKER] = fx.reg[WKWDFX_MARKER];
    CHECK(WkwdfxReadLedger(&p.before[WKWDFX_MARKER], &decoded, &owner));
    CHECK(decoded.version == 1 && !strcmp(owner, "WdmKit"));
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        CHECK(fx_digest(NULL, slot_paths[SLOT_DEST0 + i], digest) == 1);
        known_image[i] = !memcmp(digest, decoded.installed[i], sizeof(digest));
        CHECK(known_image[i]);
    }

    WkwdfxRegistry(entries, decoded.dir, slot_paths[SLOT_DEST1], &metadata_pair, 0, NULL, NULL);
    WkwdfxRemoveRegistry(entries, &p, known_image);
    CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_INSTALL_DONE);
    for (i = WKWDFX_IMAGE_REG_FIRST; i < WKWDFX_NT_HASH_REG; ++i)
        CHECK(p.before[i].present && !fx.reg[i].present);
    puts("WKWDFX 9x removal deletes RVA and size rows for a verified version 1 ledger");
}

static int stop_remove(unsigned at, WkwdfxPending *p)
{
    char blocking[WKWDFX_PATH];

    stop_number = at;
    if (!setjmp(stopped)) {
        CHECK(WkwdfxRemoveRun(&fx_io, p, blocking) == WKWDFX_INSTALL_DONE);
        stop_number = 0;
        return 0;
    }
    stop_number = 0;
    return 1;
}

static void remove_recovery(void)
{
    InstallState installed, removed, interrupted;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    unsigned at, fresh;
    int again;

    for (fresh = 0; fresh < 3; ++fresh) {
        for (at = 1;; ++at) {
            remove_setup(fresh, &p, &installed, &removed);
            if (!stop_remove(at, &p)) {
                CHECK(same_state(&fx, &removed));
                break;
            }
            interrupted = fx;
            if (!fx.has_pending) {
                CHECK(same_state(&fx, &removed));
                continue;
            }
            CHECK(fx.pending.kind == WKWDFX_PENDING_REMOVE);
            if (fresh != 1 && at == 4) {
                CHECK(fx.file[SLOT_DEST0] == 5 && fx.file[SLOT_BAK0] == 5);
                CHECK(fx.reg[WKWDFX_MARKER].present);
            }
            for (again = 0;; ++again) {
                fx = interrupted;
                if (restart(again, blocking) == WKWDFX_INSTALL_DONE) {
                    CHECK(same_state(&fx, &removed));
                    break;
                }
                CHECK(fx.has_pending);
                CHECK(fx.file[SLOT_DEST0] == removed.file[SLOT_DEST0] ||
                      fx.file[SLOT_DEST0] == installed.file[SLOT_DEST0] ||
                      (!fx.file[SLOT_DEST0] && fresh != 1 &&
                       fx.file[SLOT_OLD0] == 1 && fx.file[SLOT_BAK0] == 5));
                CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE);
                CHECK(same_state(&fx, &removed));
            }
        }
        CHECK(at > 15);
    }
    /* A second remove must stop in recovery with the record and backup
     * intact while the live file holds bytes that match neither digest. */
    remove_setup(0, &p, &installed, &removed);
    CHECK(stop_remove(1, &p));
    fx.file[SLOT_DEST0] = 7;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(!strcmp(blocking, slot_paths[SLOT_DEST0]) && fx.has_pending);
    CHECK(fx.file[SLOT_DEST0] == 7 && fx.file[SLOT_BAK0] == 5);
    CHECK(fx.reg[WKWDFX_MARKER].present);
    fx.file[SLOT_DEST0] = 1;
    reg_number(&fx.reg[2], 77);
    removed.reg[2] = fx.reg[2];
    reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST], 77);
    removed.reg[WKWDFX_IMAGE_REG_FIRST] = fx.reg[WKWDFX_IMAGE_REG_FIRST];
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &removed));

    /* A CREATED file can also change after the preflight and journal write. */
    remove_setup(1, &p, &installed, &removed);
    CHECK(stop_remove(1, &p));
    fx.file[SLOT_DEST0] = 7;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(!strcmp(blocking, slot_paths[SLOT_DEST0]) && fx.has_pending);
    CHECK(fx.file[SLOT_DEST0] == 7 && fx.reg[WKWDFX_MARKER].present);
    fx.file[SLOT_DEST0] = 0;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &removed));

    puts("WKWDFX remove interrupted at every step recovers; conflicts retain the journal and backup");
}

static void stop_during_write(unsigned artifact, int install, WkwdfxPending *p)
{
    static const unsigned char one[] = {1, 3}, two[] = {2, 3};
    static const unsigned char five[] = {5, 3}, six[] = {6, 3};
    WkwdfxBlob files[WKWDFX_FILE_COUNT] = {{one, sizeof(one)}, {two, sizeof(two)}};
    WkwdfxBlob previous[WKWDFX_FILE_COUNT] = {{five, sizeof(five)}, {six, sizeof(six)}};
    char blocking[WKWDFX_PATH];

    partial_slot = artifact;
    if (!setjmp(stopped)) {
        if (install)
            WkwdfxInstallRun(&fx_io, p, files, previous, blocking);
        else
            WkwdfxRemoveRun(&fx_io, p, blocking);
        CHECK(0);
    }
    partial_slot = SLOT_COUNT;
    CHECK(fx.has_pending && (fx.file[artifact] & 0x80));
}

static void partial_writes(void)
{
    static const unsigned artifacts[][3] = {
        {SLOT_BAK0, SLOT_STAGE0, SLOT_STAGE1},
        {SLOT_PROOF, SLOT_STAGE0, SLOT_STAGE1}
    };
    InstallState initial, final;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    unsigned fresh, i;

    for (fresh = 0; fresh < 2; ++fresh) {
        for (i = 0; i < 3; ++i) {
            install_setup(fresh, &initial, &final, &p);
            budget = -1;
            dead = 0;
            stop_during_write(artifacts[fresh][i], 1, &p);
            CHECK(restart(-1, blocking) == WKWDFX_INSTALL_FAILED);
            CHECK(same_state(&fx, &initial));
        }
    }
    for (i = SLOT_STAGE0; i <= SLOT_STAGE1; ++i) {
        remove_setup(2, &p, &initial, &final);
        stop_during_write(i, 0, &p);
        CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &final));
    }
    /* Both names must be free before a record can claim partial bytes. */
    for (fresh = 0; fresh < 2; ++fresh) {
        unsigned artifact = artifacts[fresh][0];

        install_setup(fresh, &initial, &final, &p);
        fx.file[artifact] = 7;
        initial = fx;
        CHECK(WkwdfxInstallRun(&fx_io, &p, NULL, NULL, blocking) == WKWDFX_INSTALL_STUCK);
        CHECK(!strcmp(blocking, slot_paths[artifact]) && same_state(&fx, &initial));
    }

    /* A record from before the reservation bits cannot claim these bytes. */
    install_setup(0, &initial, &final, &p);
    stop_during_write(SLOT_BAK0, 1, &p);
    fx.pending.reserved_names = 0;
    initial.file[SLOT_BAK0] = fx.file[SLOT_BAK0];
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_FAILED && same_state(&fx, &initial));

    /* A file swapped during discard is restored and loses its reservation. */
    remove_setup(0, &p, &initial, &final);
    stop_during_write(SLOT_STAGE0, 0, &p);
    swap_scratch = 1;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(fx.has_pending && fx.file[SLOT_STAGE0] == 7 && fx.file[SLOT_BAK0] == 5);
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK && fx.file[SLOT_STAGE0] == 7);
    fx.file[SLOT_STAGE0] = 0;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &final));

    puts("WKWDFX partial install and remove writes recover");
}

/* Like the NT entry point, recover the shared record before inspecting
 * the destinations. The file-only records leave every registry row equal. */
static enum WkwdfxInstallResult extract_attempt(unsigned long kind, const char *dir)
{
    static const unsigned char one = 1, two = 2;
    WkwdfxBlob files[] = {{&one, 1}, {&two, 1}}, previous[WKWDFX_FILE_COUNT];
    unsigned char old[WKWDFX_FILE_COUNT];
    unsigned char encoded[sizeof(WkwdfxPending)];
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    unsigned i;
    size_t size;
    enum WkwdfxInstallResult result;

    if (fx.has_pending) {
        size = WkwdfxPendingSize(&fx.pending);
        CHECK(size <= sizeof(encoded) && WkwdfxPendingEncode(&fx.pending, encoded));
        CHECK(WkwdfxPendingDecode(&p, encoded, size));
        result = WkwdfxRecover(&fx_io, &p, blocking);
        if (result != WKWDFX_INSTALL_FAILED && result != WKWDFX_INSTALL_DONE)
            return result;
    }
    memset(&p, 0, sizeof(p));
    strcpy(p.dir, dir);
    p.kind = kind;
    p.made_dir = !fx.dir;
    memset(p.proof, 'W', sizeof(p.proof));
    memcpy(p.before, fx.reg, sizeof(p.before));
    memcpy(p.after, p.before, sizeof(p.after));
    for (i = 0; i < WkwdfxPendingFileCount(&p); ++i) {
        memset(p.installed[i], files[i].data[0], 32);
        old[i] = fx.file[SLOT_DEST0 + i];
        if (!old[i]) {
            p.action[i] = WKWDFX_ACTION_CREATE;
        } else if (old[i] != files[i].data[0]) {
            p.action[i] = WKWDFX_ACTION_REPLACE;
            p.new_backup[i] = 1;
            memset(p.prior[i], old[i], 32);
        }
        previous[i].data = &old[i];
        previous[i].size = 1;
    }
    return WkwdfxInstallRun(&fx_io, &p, files, previous, blocking);
}

static void remove_unchanged_registry_guard(void)
{
    unsigned row = WKWDFX_IMAGE_REG_FIRST;
    unsigned changed;

    for (changed = 0; changed < 2; ++changed) {
        memset(&fx, 0, sizeof(fx));
        budget = -1;
        dead = 0;
        fx.pending.kind = WKWDFX_PENDING_REMOVE;
        reg_number(&fx.reg[WKWDFX_MARKER], 99);
        reg_number(&fx.pending.before[row], 42);
        fx.pending.after[row] = fx.pending.before[row];
        if (changed)
            reg_number(&fx.reg[row], 77);
        CHECK(!fx_reg_put(NULL, WKWDFX_MARKER, &fx.pending.after[WKWDFX_MARKER]));
        CHECK(fx.reg[WKWDFX_MARKER].present);
    }
    fx.reg[row] = fx.pending.before[row];
    CHECK(fx_reg_put(NULL, WKWDFX_MARKER, &fx.pending.after[WKWDFX_MARKER]));
    CHECK(!fx.reg[WKWDFX_MARKER].present);
    puts("WKWDFX remove fixture guard rejects a missing or overwritten unchanged registry row");
}

static void remove_changed_created(void)
{
    static const unsigned char one = 1, two = 2, seven = 7;
    const WkwdfxBlob files[] = {{&one, 1}, {&two, 1}};
    const WkwdfxBlob previous[] = {{&seven, 1}, {NULL, 0}};
    InstallState installed, removed, unused;
    WkwdfxPending p;
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    WkwdfxRegValue saved;
    char blocking[WKWDFX_PATH];

    remove_setup(1, &p, &installed, &removed);
    fx.file[SLOT_DEST0] = 7;
    /* The installed loader's digest no longer proves its image values. */
    p.after[WKWDFX_IMAGE_REG_FIRST] = p.before[WKWDFX_IMAGE_REG_FIRST];
    p.after[WKWDFX_IMAGE_REG_FIRST + 1] = p.before[WKWDFX_IMAGE_REG_FIRST + 1];
    memcpy(removed.reg, p.after, sizeof(removed.reg));
    CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(p.action[0] == WKWDFX_ACTION_NONE);
    removed.file[SLOT_DEST0] = 7;
    removed.dir = 1;
    CHECK(same_state(&fx, &removed));
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_FAILED && !blocking[0]);

    /* A later /FORCE install can treat the retained file as unowned. */
    install_setup(0, &unused, &installed, &p);
    fx = removed;
    WkwdfxRegistry(entries, p.dir, slot_paths[SLOT_DEST1], &metadata_pair, 0, NULL, NULL);
    CHECK(WkwdfxInstallRegistryConflict(entries, fx.reg, 0) == WKWDFX_MARKER);
    saved = fx.reg[WKWDFX_IMAGE_REG_FIRST];
    reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST], 77);
    CHECK(WkwdfxInstallRegistryConflict(entries, fx.reg, 0) == WKWDFX_IMAGE_REG_FIRST);
    fx.reg[WKWDFX_IMAGE_REG_FIRST] = saved;
    reg_number(&fx.reg[0], 10);
    CHECK(WkwdfxInstallRegistryConflict(entries, fx.reg, 0) == 0);
    fx.reg[0] = removed.reg[0];
    memcpy(p.before, fx.reg, sizeof(p.before));
    memset(p.prior[0], seven, 32);
    installed.file[SLOT_BAK0] = seven;
    CHECK(WkwdfxInstallRun(&fx_io, &p, files, previous, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(same_state(&fx, &installed));
    puts("WKWDFX changed CREATED file is kept, removal clears the journal, and reinstall succeeds");
}

static void remove_changed_replaced(void)
{
    InstallState installed, removed, refused;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];

    remove_setup(2, &p, &installed, &removed);
    fx.file[SLOT_DEST1] = 7;
    refused = fx;
    CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_REMOVE_REFUSED);
    CHECK(!strcmp(blocking, slot_paths[SLOT_DEST1]) && same_state(&fx, &refused));
    CHECK(step_number == 0);
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_FAILED && !blocking[0]);

    /* An extraction in another directory sees the same registry and no remove journal. */
    memset(fx.file, 0, sizeof(fx.file));
    fx.dir = 0;
    fixture_paths("D:\\X");
    CHECK(extract_attempt(WKWDFX_PENDING_EXTRACT, "D:\\X") == WKWDFX_INSTALL_DONE);
    CHECK(!fx.has_pending && fx.file[SLOT_DEST0] == 1 && fx.file[SLOT_DEST1] == 2);

    /* Once the user deletes the conflicting file, restore the verified backup. */
    fixture_paths("C:\\K");
    fx = refused;
    fx.file[SLOT_DEST1] = 0;
    CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(same_state(&fx, &removed));
    /* A file that already holds the original bytes needs no backup to restore. */
    remove_setup(2, &p, &installed, &removed);
    fx.file[SLOT_DEST1] = 6;
    fx.file[SLOT_BAK1] = 0;
    CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(same_state(&fx, &removed));
    /* A readable foreign backup can stay while removal completes. */
    remove_setup(2, &p, &installed, &removed);
    fx.file[SLOT_DEST1] = 6;
    fx.file[SLOT_BAK1] = 7;
    removed.file[SLOT_BAK1] = 7;
    CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(same_state(&fx, &removed));
    puts("WKWDFX remove with original live bytes keeps a foreign backup");
    puts("WKWDFX changed REPLACED file refuses removal before journaling, allows extraction, and recovers after manual deletion");
}

static void remove_preflight_errors(void)
{
    static const struct {
        const char *name;
        unsigned char live, backup;
        unsigned unreadable, blocking_slot;
        enum WkwdfxInstallResult result;
    } cases[] = {
        {"absent replacement, missing backup", 0, 0, SLOT_COUNT, SLOT_BAK1, WKWDFX_REMOVE_BAD_BACKUP},
        {"absent replacement, wrong backup", 0, 7, SLOT_COUNT, SLOT_BAK1, WKWDFX_REMOVE_BAD_BACKUP},
        {"installed replacement, missing backup", 2, 0, SLOT_COUNT, SLOT_BAK1, WKWDFX_REMOVE_BAD_BACKUP},
        {"absent replacement, unreadable backup", 0, 6, SLOT_BAK1, SLOT_BAK1, WKWDFX_REMOVE_READ_ERROR},
        {"original already live, unreadable backup", 6, 6, SLOT_BAK1, SLOT_BAK1, WKWDFX_REMOVE_READ_ERROR},
        {"unreadable live file", 2, 6, SLOT_DEST1, SLOT_DEST1, WKWDFX_REMOVE_READ_ERROR}
    };
    InstallState installed, removed, initial;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    enum WkwdfxInstallResult result;
    unsigned i, failures = 0;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        remove_setup(2, &p, &installed, &removed);
        fx.file[SLOT_DEST1] = cases[i].live;
        fx.file[SLOT_BAK1] = cases[i].backup;
        initial = fx;
        unreadable_slot = cases[i].unreadable;
        result = WkwdfxRemoveRun(&fx_io, &p, blocking);
        unreadable_slot = SLOT_COUNT;
        if (result != cases[i].result || strcmp(blocking, slot_paths[cases[i].blocking_slot]) ||
            step_number || !same_state(&fx, &initial)) {
            fprintf(stderr, "WKWDFX %s: result %d, expected %d, path %s, journal %d, steps %u\n",
                    cases[i].name, (int)result, (int)cases[i].result, blocking, fx.has_pending, step_number);
            ++failures;
        }
    }
    CHECK(!failures);
    puts("WKWDFX remove preflight refuses missing or altered backups and reports read errors before journaling");
}

static int stop_extract(unsigned at, unsigned long kind)
{
    stop_number = at;
    if (!setjmp(stopped)) {
        CHECK(extract_attempt(kind, "C:\\K") == WKWDFX_INSTALL_DONE);
        stop_number = 0;
        return 0;
    }
    stop_number = 0;
    return 1;
}

static void extraction_recovery(void)
{
    InstallState initial, final;
    WkwdfxPending p;
    unsigned at, fresh;
    unsigned long kind;
    int displaced = 0, mixed = 0;

    for (kind = WKWDFX_PENDING_EXTRACT; kind <= WKWDFX_PENDING_CAB_60; ++kind) {
        for (fresh = 0; fresh < 2; ++fresh) {
            for (at = 1;; ++at) {
                install_setup(fresh, &initial, &final, &p);
                /* Keep a second original for /FORCE and an unrelated file
                 * at slot 1 for the single-cabinet cases. */
                fx.file[SLOT_DEST1] = fresh ? 0 : 6;
                p.kind = kind;
                CHECK(WkwdfxPath(slot_paths[SLOT_DEST0], p.dir, WkwdfxPendingFileName(&p, 0)));
                if (!fresh)
                    reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST + 1], 99);
                final = fx;
                final.dir = 1;
                final.file[SLOT_DEST0] = 1;
                if (kind == WKWDFX_PENDING_EXTRACT)
                    final.file[SLOT_DEST1] = 2;
                budget = -1;
                dead = 0;
                if (!stop_extract(at, kind)) {
                    CHECK(same_state(&fx, &final));
                    break;
                }
                if (!fx.file[SLOT_DEST0] && fx.file[SLOT_OLD0]) {
                    CHECK(fx.has_pending && fx.file[SLOT_BAK0] == 5);
                    displaced |= 1 << (kind - WKWDFX_PENDING_EXTRACT);
                }
                if (!fresh && kind == WKWDFX_PENDING_EXTRACT &&
                    fx.file[SLOT_DEST0] == 1 && fx.file[SLOT_DEST1] == 6) {
                    CHECK(fx.has_pending);
                    mixed = 1;
                }
                CHECK(extract_attempt(kind, "C:\\K") == WKWDFX_INSTALL_DONE && same_state(&fx, &final));
            }
            CHECK(at > 5);
        }
    }
    CHECK(displaced == 7 && mixed);
    puts("WKWDFX pair and servicing cabinet extraction interrupted at every step recovers on retry");
}

static void extraction_backup_cleanup(void)
{
    InstallState initial, final;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    int swapped;

    for (swapped = 0; swapped < 2; ++swapped) {
        install_setup(0, &initial, &final, &p);
        budget = -1;
        dead = 0;
        CHECK(stop_extract(10, WKWDFX_PENDING_EXTRACT)); /* committed record */
        CHECK(fx.has_pending && fx.pending.state == WKWDFX_PENDING_COMMITTED);
        CHECK(fx.file[SLOT_BAK0] == 5);
        /* The original renamed aside has already been discarded. */
        fx.file[SLOT_OLD0] = 0;
        if (swapped) {
            swap_scratch = 1;
            CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
            CHECK(!strcmp(blocking, slot_paths[SLOT_BAK0]) && fx.has_pending);
        } else {
            fx.file[SLOT_BAK0] = 7;
        }
        memcpy(final.reg, initial.reg, sizeof(final.reg));
        final.file[SLOT_BAK0] = 7;
        CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &final));
    }
    puts("WKWDFX committed extraction keeps a changed backup and clears the journal");
}

static void scratch_recovery(void)
{
    InstallState installed, removed, interrupted;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    int foreign;

    for (foreign = 0; foreign < 2; ++foreign) {
        remove_setup(0, &p, &installed, &removed);
        /* Reserve the first name to prove recovery uses the exact one saved. */
        fx.file[SLOT_TEMP0] = 8;
        swap_scratch = foreign;
        CHECK(stop_remove(7, &p));
        CHECK(fx.has_pending && !strcmp(fx.pending.scratch_name, "WKWR0001.TMP"));
        CHECK(!fx.file[SLOT_DEST1]);
        CHECK(fx.file[SLOT_TEMP1] == (foreign ? 7 : 2));
        CHECK(fx.pending.scratch_digest[0] == 2);
        interrupted = fx;
        fx.file[SLOT_DEST1] = 6;
        CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
        CHECK(fx.has_pending && fx.file[SLOT_DEST1] == 6 && fx.file[SLOT_TEMP1]);
        fx = interrupted;
        fx.file[SLOT_TEMP0] = 0;
        if (foreign) {
            CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
            CHECK(fx.file[SLOT_DEST1] == 7 && fx.has_pending && !fx.pending.scratch_name[0]);
        } else {
            CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &removed));
        }
        CHECK(!fx.file[SLOT_TEMP1]);
    }
    puts("WKWDFX scratch recovery deletes matching bytes and restores foreign bytes by the recorded name");
}

static int stop_install(unsigned at, int fresh, InstallState *initial, InstallState *final)
{
    stop_number = at;
    if (!setjmp(stopped)) {
        CHECK(install_attempt(fresh, -1, initial, final) == WKWDFX_INSTALL_DONE);
        stop_number = 0;
        return 0;
    }
    stop_number = 0;
    return 1;
}

static void power_cut_recovery(void)
{
    InstallState initial, final, committed;
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];

    CHECK(stop_install(1, 1, &initial, &final));
    CHECK(fx.has_pending && fx.pending.state == WKWDFX_PENDING_PREPARED && !fx.dir);
    CHECK(stop_install(6, 1, &initial, &final));
    CHECK(fx.file[SLOT_DEST0] == 1 && !fx.file[SLOT_DEST1] && !flushed);
    CHECK(stop_install(20, 1, &initial, &final));
    CHECK(fx.pending.state == WKWDFX_PENDING_COMMITTED && flushed == 3);

    CHECK(stop_install(19, 0, &initial, &final));
    CHECK(fx.pending.state == WKWDFX_PENDING_COMMITTED && flushed == 3);
    committed = fx;
    /* Model a power cut that preserves the registry and staged writes
     * but loses the publication renames, including the first aside move. */
    fx.file[SLOT_DEST0] = 5;
    fx.file[SLOT_DEST1] = fx.file[SLOT_OLD0] = 0;
    fx.file[SLOT_STAGE0] = 1;
    fx.file[SLOT_STAGE1] = 2;
    flushed = 0;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE);
    CHECK(flushed == 3 && same_state(&fx, &final));

    /* Missing staged bytes keep the committed record and the originals. */
    fx = committed;
    fx.file[SLOT_DEST0] = 0;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_STUCK);
    CHECK(fx.has_pending && fx.file[SLOT_OLD0] == 5 && fx.file[SLOT_BAK0] == 5);
    CHECK(!strcmp(blocking, slot_paths[SLOT_DEST0]));
    fx.file[SLOT_STAGE0] = 1;
    fx.file[SLOT_STAGE1] = 2; /* duplicate stage with valid installed destination */
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &final));

    remove_setup(0, &p, &initial, &final);
    CHECK(stop_remove(10, &p));
    CHECK(fx.pending.state == WKWDFX_PENDING_COMMITTED && (flushed & 1));
    fx.file[SLOT_DEST0] = 1;
    fx.file[SLOT_STAGE0] = 5;
    fx.file[SLOT_OLD0] = 0;
    CHECK(restart(-1, blocking) == WKWDFX_INSTALL_DONE && same_state(&fx, &final));

    puts("WKWDFX flushes publications before commit and repairs lost renames from staged files");
    puts("WKWDFX guest stops: fresh install prepared 1, first publication 6, committed 20; first remove restore 4");
}

static void nt_rename_path(void)
{
    char name[64];

    CHECK(WkwdfxNtRenamePath(name, sizeof(name), 0x0a03, "\\\\server\\share\\file"));
    CHECK(!strcmp(name, "\\DosDevices\\UNC\\server\\share\\file"));
    CHECK(!WkwdfxNtRenamePath(name, strlen(name), 0x0a03, "\\\\server\\share\\file"));
    CHECK(WkwdfxNtRenamePath(name, sizeof(name), 4, "\\\\server\\share\\file"));
    CHECK(!strcmp(name, "\\??\\UNC\\server\\share\\file"));
    CHECK(WkwdfxNtRenamePath(name, sizeof(name), 0x0a03, "C:\\file"));
    CHECK(!strcmp(name, "\\DosDevices\\C:\\file"));
}

static void own_manifest(void)
{
    unsigned char bytes[WKWDFX_OWN_AMD64_MANIFEST_SIZE] = {0};
    unsigned char marker[20] = "WKWFOWN1";
    WkwdfxBlob blob = {bytes, WKWDFX_OWN_MANIFEST_SIZE};
    const unsigned char *digest;
    WkwdfxBlob owner = {marker, sizeof(marker)};
    WkwdfxOwnManifest manifest;
    WkwdfxImage meta;
    char id[WKWDFX_OWN_ID_SIZE];
    Bytes driver = layout_image();
    WkwdfxBlob image = {driver.data, driver.size};

    memcpy(bytes, "WKOWN002", 8);
    put32(bytes + 8, 0x14c);
    put32(bytes + 12, 2);
    put32(bytes + 24, 100);
    put32(bytes + 60, 101);
    CHECK(WkwdfxOwnReadManifest(blob, &manifest) && manifest.sizes[1] == 101);
    /* A hosted install reads only WDFLDR and WDF01000, even without
     * owner and publisher slots. The native route requires both. */
    CHECK(WkwdfxOwnInstallFiles(0x0a03, &manifest) == WKWDFX_FILE_COUNT);
    CHECK(WkwdfxOwnInstallFiles(0x3203, &manifest) == WKWDFX_FILE_COUNT);
    CHECK(WkwdfxOwnInstallFiles(0x3303, &manifest) == WKWDFX_FILE_COUNT);
    CHECK(WkwdfxOwnInstallFiles(4, &manifest) == WKWDFX_FILE_COUNT);
    CHECK(!strcmp(WkwdfxNtDosPrefix(0x0a03), "\\DosDevices\\"));
    CHECK(!strcmp(WkwdfxNtDosPrefix(0x3203), "\\DosDevices\\"));
    CHECK(!strcmp(WkwdfxNtDosPrefix(0x3303), "\\DosDevices\\"));
    CHECK(!strcmp(WkwdfxNtDosPrefix(4), "\\??\\"));
    CHECK(!strcmp(WkwdfxNtDosPrefix(5), "\\??\\"));
    CHECK(!WkwdfxOwnInstallFiles(5, &manifest));
    CHECK(WkwdfxOwnBuildId(id, manifest.machine, manifest.sequence) && !strcmp(id, "x86-2"));
    CHECK(WkwdfxOwnBuildId(id, 0x8664, 0xffffffffUL) && !strcmp(id, "amd64-4294967295"));
    CHECK(!WkwdfxOwnBuildId(id, 0x200, 2));
    CHECK(!WkwdfxOwnBuildId(id, 0x14c, 0));
    put32(bytes + 8, 0x8664);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest)); /* amd64 requires the owner and publisher */
    CHECK(!WkwdfxOwnInstallFiles(0x205, &manifest));
    put32(bytes + 8, 0x14c);
    memcpy(bytes, "WKOWN001", 8);
    blob.size -= 36;
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    memcpy(bytes, "WKOWN002", 8);
    blob.size += 36;
    --blob.size;
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    ++blob.size;
    bytes[100] = 1;
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    bytes[100] = 0;
    put32(bytes + 96, 102);
    put32(bytes + 16, 1);
    put32(bytes + 20, 3);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest)); /* owner without publisher */
    put32(bytes + 132, 103);
    bytes[136] = 0x42;
    CHECK(WkwdfxOwnReadManifest(blob, &manifest) && manifest.sizes[2] == 102 &&
          manifest.sizes[3] == 103 && manifest.sha256[3][0] == 0x42);
    /* The shared x86 kit describes four images. NT 4.0 can use it with
     * only two files staged, and Windows 2000 still requires all four. */
    CHECK(WkwdfxOwnInstallFiles(4, &manifest) == WKWDFX_FILE_COUNT);
    CHECK(WkwdfxOwnInstallFiles(5, &manifest) == WKWDFX_OWN_FILES);
    CHECK(!WkwdfxOwnInstallFiles(0x106, &manifest));
    put32(bytes + 132, WKWDFX_MAX_DRIVER_SIZE + 1);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    put32(bytes + 132, 103);
    put32(bytes + 8, 0x8664);
    bytes[136] = 0x53;
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    blob.size = sizeof(bytes);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    put32(bytes + WKWDFX_OWN_MANIFEST_SIZE, 104);
    put32(bytes + WKWDFX_OWN_MANIFEST_SIZE + 36, 105);
    bytes[WKWDFX_OWN_MANIFEST_SIZE + 40] = 0x64;
    CHECK(WkwdfxOwnStubSize(blob, 1, &digest) == 105 && digest[0] == 0x64);
    CHECK(WkwdfxOwnReadManifest(blob, &manifest) && manifest.machine == 0x8664 &&
          manifest.sizes[WKWDFX_OWN_PUBLISHER] == 103 && manifest.sha256[WKWDFX_OWN_PUBLISHER][0] == 0x53);
    CHECK(WkwdfxOwnInstallFiles(0x205, &manifest) == WKWDFX_OWN_FILES);
    CHECK(!WkwdfxOwnInstallFiles(6, &manifest)); /* Vista x64 */
    CHECK(!WkwdfxOwnInstallFiles(0x105, &manifest) && !WkwdfxOwnInstallFiles(4, &manifest));
    put32(bytes + 132, 0);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    put32(bytes + 132, 103);
    put32(bytes + 8, 0x14c);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    blob.size = WKWDFX_OWN_MANIFEST_SIZE;
    put32(bytes + 96, 0);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest)); /* publisher without owner */
    put32(bytes + 96, 102);
    put32(marker + 8, 0x14c);
    put32(marker + 12, 1);
    put32(marker + 16, 3);
    CHECK(WkwdfxOwnOwnerRange(owner, &manifest));
    put32(marker + 16, 4);
    CHECK(!WkwdfxOwnOwnerRange(owner, &manifest));
    put32(bytes + 12, 4);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    put32(bytes + 12, 2);
    put32(bytes + 24, WKWDFX_MAX_DRIVER_SIZE + 1);
    CHECK(!WkwdfxOwnReadManifest(blob, &manifest));
    CHECK(WkwdfxOwnImage(image, 0x14c, &meta));
    CHECK(meta.entry_rva == 0x1010 && meta.size == 0x3000);
    put32(driver.data + 0x98 + 16, 0x3000);
    CHECK(!WkwdfxOwnImage(image, 0x14c, &meta));
    put32(driver.data + 0x98 + 16, 0x1010);
    CHECK(!WkwdfxOwnImage(image, 0x8664, &meta));
    free(driver.data);
    puts("WKWDFX own payload manifest, architecture, PE metadata and owner range passed");
}

static int serves(const WkwdfxOwnManifest *owner, unsigned long build)
{
    return owner->serves_min <= build && build <= owner->serves_max;
}

static void own_upgrade_stops(unsigned long active, unsigned long boot,
                              const WkwdfxOwnManifest *installed, const WkwdfxOwnManifest *next)
{
    enum {
        BEGIN, JOURNAL, DIRECTORY, LOADER, LIBRARY, OWNER, PUBLISHER,
        FIRST_METADATA, LAST_METADATA = FIRST_METADATA + 14,
        BEFORE_ARM, PUBLISHER_ARMED, ARMED, BEFORE_PUBLISH, PUBLISHED, STOP_COUNT
    };
    unsigned point, rename_applied, boot_applied;

    CHECK(WkwdfxOwnUpgrade(active, boot, installed, next, 0) == WKWDFX_UPGRADE_OK);
    for (point = 0; point < STOP_COUNT; ++point) {
        unsigned long selected = point >= PUBLISHED ? next->sequence : active;
        int staged_pair = point >= LAST_METADATA;

        CHECK(selected != next->sequence || staged_pair);
        /* A failed or unapplied delayed rename leaves the installed owner.
         * A successful delayed rename can select the staged owner even when
         * the old ActiveBuild survived the interruption. */
        for (rename_applied = 0; rename_applied <= (point >= ARMED); ++rename_applied)
            for (boot_applied = 0; boot_applied <= (point >= PUBLISHER_ARMED); ++boot_applied) {
                unsigned owner_slot = rename_applied ? 2 : 1;
                unsigned boot_slot = boot_applied ? 2 : 1;
                unsigned kept = WkwdfxOwnServiceMask(1, owner_slot, boot_slot);

                CHECK(serves(rename_applied ? next : installed, selected));
                CHECK(kept == rename_applied + 2 * boot_applied);
                CHECK(WkwdfxOwnServiceMask(0, owner_slot, boot_slot) == (3 ^ kept));
            }
        CHECK(serves(installed, boot));
        if (point >= ARMED)
            CHECK(serves(next, boot));
        CHECK(!WkwdfxOwnRetired(active, selected, boot, point >= ARMED));
        if (point >= JOURNAL)
            CHECK(!WkwdfxOwnRetired(next->sequence, selected, boot, point >= ARMED));
    }
    CHECK(WkwdfxOwnRetired(active, next->sequence, next->sequence, 0));
    CHECK(!WkwdfxOwnRetired(active, next->sequence, next->sequence, 1));
}

static void own_upgrade(void)
{
    static const WkwdfxOwnManifest a = {0x14c, 1, 1, 2, {0}, {{0}}};
    static const WkwdfxOwnManifest b = {0x14c, 2, 1, 3, {0}, {{0}}};
    static const WkwdfxOwnManifest c = {0x14c, 3, 2, 3, {0}, {{0}}};
    static const WkwdfxOwnManifest wide_a = {0x14c, 1, 1, 3, {0}, {{0}}};
    static const WkwdfxOwnManifest wide_c = {0x14c, 3, 1, 3, {0}, {{0}}};
    static const char operations[] = "\\??\\C:\\other\0\0\\??\\C:\\from\0!\\??\\C:\\KMDF\\WKWDFH.SYS\0";
    static const char kmdf[] = "C:\\WinWDM Kit\\KMDF";
    static const char short_kmdf[] = "C:\\WINWDM~1\\KMDF";
    static const char boot_replace[] =
        "\\??\\C:\\stage\0!\\??\\C:\\WINDOWS\\System32\\Drivers\\WkWdfB.sys\0";
    static const char boot_delete[] =
        "\\??\\C:\\WINDOWS\\System32\\Drivers\\WkWdfB.sYs.x86-2\0\0";
    static const char pair_delete[] = "\\??\\c:\\winwdm kit\\kmdf\\x86-1\\WDF01000.SYS\0";
    static const char pair_replace[] = "\\??\\C:\\from\0!\\??\\C:\\WINWDM~1\\KMDF\\x86-1\\other.bin\0";
    static const char sibling[] = "\\??\\C:\\WinWDM Kit\\KMDF-other\\x86-1\\WDFLDR.SYS\0";
    static const char unrelated[] = "\\??\\C:\\other\0\0";
    static const char truncated[] = "\\??\\C:\\from";
    static const char *const missing_claims[] = {"", "", ""};
    static const char *const claims[] = {"x86-1", "", "x86-2"};
    unsigned selected;

    own_upgrade_stops(1, 1, &a, &b);
    own_upgrade_stops(2, 2, &b, &c);
    own_upgrade_stops(1, 1, &wide_a, &wide_c);
    CHECK(WkwdfxOwnUpgrade(1, 1, &a, &wide_c, 0) == WKWDFX_UPGRADE_INSTALLED_RANGE);
    CHECK(WkwdfxOwnUpgrade(1, 1, &wide_a, &c, 0) == WKWDFX_UPGRADE_NEXT_RANGE);
    /* Two attempts before reboot, both sides of the first publication. */
    CHECK(WkwdfxOwnUpgrade(1, 1, &wide_a, &wide_c, 1) == WKWDFX_UPGRADE_PENDING);
    CHECK(WkwdfxOwnUpgrade(2, 1, &wide_a, &wide_c, 1) == WKWDFX_UPGRADE_PENDING);
    CHECK(WkwdfxOwnUpgrade(2, 1, &a, &c, 1) == WKWDFX_UPGRADE_PENDING);
    /* Reboot after arming B, before publication. B now serves A and B. */
    own_upgrade_stops(1, 1, &b, &b);
    CHECK(WkwdfxOwnUpgrade(2, 1, &b, &c, 0) == WKWDFX_UPGRADE_NEXT_RANGE);
    /* With no first journal, either persisted or captured own selection
     * is an error, while an absent selection is valid. */
    CHECK(WkwdfxOwnSelected(NULL, missing_claims, 3, &selected) && !selected);
    CHECK(!WkwdfxOwnSelected("x86-1", missing_claims, 3, &selected));
    CHECK(!WkwdfxOwnSelected("", missing_claims, 3, &selected));
    CHECK(WkwdfxOwnSelected("X86-2", claims, 3, &selected) && selected == 3);
    /* The configured selection and the boot capture are read independently.
     * A boot capture can still pin a build after its configuration is gone. */
    CHECK(WkwdfxOwnSelected(NULL, claims, 3, &selected) && !selected);
    CHECK(WkwdfxOwnSelected("x86-1", claims, 3, &selected) && selected == 1);
    CHECK(!WkwdfxOwnRetired(1, 0, 1, 0));
    CHECK(!WkwdfxOwnSelected("x86-3", claims, 3, &selected));
    CHECK(WkwdfxOwnPendingRoute(NULL, 0));
    CHECK(WkwdfxOwnPendingRoute("Microsoft", 0));
    CHECK(!WkwdfxOwnPendingRoute("own", 0));
    CHECK(!WkwdfxOwnPendingRoute("invalid", 0));
    CHECK(WkwdfxOwnPendingRoute("OWN", 1));
    CHECK(WkwdfxOwnPendingRoute("Microsoft", 1));

    /* A newer stage is pinned without a boot selection, owner or queue. */
    CHECK(!WkwdfxOwnRetired(3, 1, 0, 0));
    CHECK(!WkwdfxOwnRetired(1, 0, 0, 0));
    CHECK(!WkwdfxOwnRetired(1, 2, 1, 0));
    CHECK(!WkwdfxOwnRetired(1, 2, 0, 0));
    CHECK(WkwdfxOwnNativeServices(5, 0x14c));       /* Windows 2000 */
    CHECK(WkwdfxOwnNativeServices(0x105, 0x14c));    /* XP */
    CHECK(WkwdfxOwnNativeServices(0x205, 0x14c));    /* Server 2003 */
    CHECK(WkwdfxOwnNativeServices(6, 0x14c));       /* Vista */
    CHECK(!WkwdfxOwnNativeServices(4, 0x14c));      /* NT 4.0 */
    CHECK(!WkwdfxOwnNativeServices(0x80000004, 0x14c));
    CHECK(!WkwdfxOwnNativeServices(0x106, 0x14c));  /* Windows 7 */
    CHECK(WkwdfxOwnNativeServices(0x205, 0x8664));   /* XP x64 / Server 2003 x64 */
    CHECK(!WkwdfxOwnNativeServices(6, 0x8664));    /* Vista x64 */
    CHECK(WkwdfxOwnRetired(1, 2, 2, 0));
    CHECK(WkwdfxOwnCanRestage(2, 1, 1, 1, 0));
    CHECK(WkwdfxOwnCanRestage(2, 1, 0, 0, 0));
    CHECK(!WkwdfxOwnCanRestage(2, 1, 1, 1, 1));
    CHECK(!WkwdfxOwnCanRestage(2, 1, 1, 2, 0));
    CHECK(!WkwdfxOwnCanRestage(2, 1, 2, 1, 0));
    CHECK(!WkwdfxOwnCanRestage(2, 2, 1, 1, 0));
    {
        const char carrier_delete[] = "\\??\\C:\\WINDOWS\\System32\\Drivers\\WkWdfLdr_wkc.sys\0\0";

        CHECK(WkwdfxOwnPendingRename(carrier_delete, sizeof(carrier_delete), kmdf, NULL, 0x8664) == 1);
        CHECK(WkwdfxOwnPendingRename(carrier_delete, sizeof(carrier_delete), kmdf, NULL, 0x14c) == 0);
    }
    CHECK(WkwdfxOwnPendingRename(operations, sizeof(operations), kmdf, short_kmdf, 0x14c) == 1);
    CHECK(WkwdfxOwnPendingRename(boot_replace, sizeof(boot_replace), kmdf, short_kmdf, 0x14c) == 1);
    CHECK(WkwdfxOwnPendingRename(boot_delete, sizeof(boot_delete), kmdf, short_kmdf, 0x14c) == 1);
    CHECK(WkwdfxOwnPendingRename(pair_delete, sizeof(pair_delete), kmdf, short_kmdf, 0x14c) == 1);
    CHECK(WkwdfxOwnPendingRename(pair_replace, sizeof(pair_replace), kmdf, short_kmdf, 0x14c) == 1);
    CHECK(!WkwdfxOwnRetired(1, 2, 2,
                           WkwdfxOwnPendingRename(pair_delete, sizeof(pair_delete), kmdf, NULL, 0x14c)));
    CHECK(WkwdfxOwnPendingRename(sibling, sizeof(sibling), kmdf, short_kmdf, 0x14c) == 0);
    CHECK(WkwdfxOwnPendingRename(unrelated, sizeof(unrelated), kmdf, short_kmdf, 0x14c) == 0);
    CHECK(WkwdfxOwnPendingRename(truncated, sizeof(truncated), kmdf, short_kmdf, 0x14c) == -1);
    CHECK(WkwdfxOwnPendingRename(operations, sizeof(operations) - 3, kmdf, short_kmdf, 0x14c) == -1);
    puts("WKWDFX own upgrade interruption, owner compatibility and retirement checks passed");
}

/* retire9x (record 0180, section 3.1) over the fake disk and registry. */
#define RT_DIR "C:\\KIT\\WKWDF"
static char rt_log[32768], rt_image_path[WKWDFX_PATH];
static unsigned char rt_proof[32], rt_encoded[sizeof(WkwdfxPending)];
static int rt_list_fails, rt_pending_bad;
static int rt_image_locks; /* image reads left that fail by a sharing violation */
static char rt_dropped[16][WKWDFX_PATH];
static const char *rt_extra_key; /* a key of another product */
static unsigned rt_pruned;
static WkwdfxInstallIO rt_io;

static void rt_note(void *context, const char *what, const char *name)
{
    (void)context;
    CHECK(strlen(rt_log) + strlen(what) + (name ? strlen(name) : 0) + 3 < sizeof(rt_log));
    strcat(rt_log, what);
    if (name) {
        strcat(rt_log, " ");
        strcat(rt_log, name);
    }
    strcat(rt_log, "\n");
}

static int rt_load(void *context, WkwdfxPending *out)
{
    size_t size;

    (void)context;
    if (rt_pending_bad)
        return -1;
    if (!fx.has_pending)
        return 0;
    size = WkwdfxPendingSize(&fx.pending);
    CHECK(size <= sizeof(rt_encoded) && WkwdfxPendingEncode(&fx.pending, rt_encoded));
    return WkwdfxPendingDecode(out, rt_encoded, size) ? 1 : -1;
}

static int rt_list(void *context, const char *dir, WkwdfxMember visit, void *arg)
{
    unsigned i;

    (void)context;
    CHECK(!strcmp(dir, slot_dir));
    if (rt_list_fails)
        return 0;
    if (!fx.dir)
        return 1;
    for (i = 0; i < SLOT_COUNT; ++i)
        if (fx.file[i])
            visit(arg, slot_paths[i]);
    if (foreign_file)
        visit(arg, RT_DIR "\\README.TXT");
    return 1;
}

static int rt_locked(void *context)
{
    int seen = lock_seen;

    (void)context;
    lock_seen = 0;
    return seen;
}

static int rt_image(void *context, const char *path, const unsigned char *digest, WkwdfxImage *out)
{
    unsigned i = slot(path);

    (void)context;
    CHECK(i <= SLOT_DEST1);
    if (i == locked_slot || rt_image_locks) {
        rt_image_locks -= rt_image_locks != 0;
        lock_seen = 1;
        return 0;
    }
    if (!fx.file[i] || fx.file[i] != digest[0])
        return 0;
    *out = metadata_pair.images[i];
    return 1;
}

/* 1 when key is under parent or, with same set, parent itself. */
static int rt_under(const char *key, const char *parent, int same)
{
    size_t n = strlen(parent);

    return !strncmp(key, parent, n) && (key[n] == '\\' || (same && !key[n]));
}

static int rt_key_dropped(const char *key)
{
    unsigned i;

    for (i = 0; i < rt_pruned; ++i)
        if (!strcmp(key, rt_dropped[i]))
            return 1;
    return 0;
}

/* The pair's rows with their keys, and another product's key. */
static int rt_key_state(void *context, const char *key)
{
    const char *leaf[2] = {fx_entries[0].key, fx_entries[WKWDFX_SERVICE_IMAGE].key};
    unsigned i;

    (void)context;
    if (rt_key_dropped(key))
        return 0;
    for (i = 0; i < WKWDFX_IMAGE_REG_FIRST; ++i)
        if (fx.reg[i].present && rt_under(fx_entries[i].key, key, 1))
            return 2;
    if (rt_extra_key && rt_under(rt_extra_key, key, 1))
        return 2;
    for (i = 0; i < 2; ++i) {
        char path[WKWDFX_PATH], *cut;

        strcpy(path, leaf[i]);
        for (; rt_under(path, key, 0); *cut = '\0') {
            if (!rt_key_dropped(path))
                return 2;
            cut = strrchr(path, '\\');
        }
    }
    return 1;
}

static int rt_drop_key(void *context, const char *key)
{
    CHECK(rt_key_state(context, key) == 1 && rt_pruned < 16);
    strcpy(rt_dropped[rt_pruned++], key);
    return 1;
}

static const WkwdfxRetireIO rt = {
    &rt_io, rt_proof, rt_load, fx_reg_get, rt_list, rt_locked, rt_image, rt_note,
    rt_key_state, rt_drop_key
};

static void rt_reset(void)
{
    memset(&fx, 0, sizeof(fx));
    fixture_paths(RT_DIR);
    CHECK(WkwdfxPath(rt_image_path, RT_DIR, WkwdfxFiles[1]));
    WkwdfxRegistry(fx_entries, RT_DIR, rt_image_path, NULL, 0, NULL, NULL);
    rt_io = fx_io;
    rt_io.service_group = 1;
    memset(rt_proof, 'W', sizeof(rt_proof));
    rt_log[0] = '\0';
    rt_list_fails = rt_pending_bad = foreign_file = lock_seen = 0;
    delete_pending_fails = delete_pending_unflushed = 0;
    rt_pruned = put_count = remove_saves = 0;
    rt_image_locks = 0;
    rt_extra_key = NULL;
    locked_slot = lock_step_slot = SLOT_COUNT;
    lock_step = step_number = stop_number = flushed = 0;
    budget = -1;
    dead = 0;
}

/* What the kit's 9x install wrote: the rows, the image values of the pair. */
static void rt_values(WkwdfxRegValue *reg)
{
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    unsigned i;

    WkwdfxRegistry(entries, RT_DIR, rt_image_path, &metadata_pair, 0, NULL, NULL);
    for (i = 0; i < WKWDFX_MARKER; ++i)
        WkwdfxRegData(&entries[i], &reg[i]);
}

static void rt_ledger(WkwdfxRegValue *marker, const char *owner, const char *dir)
{
    WkwdfxLedger record;
    unsigned i;

    memset(&record, 0, sizeof(record));
    record.version = WKWDFX_LEDGER_VERSION;
    record.made_dir = 1;
    strcpy(record.dir, dir);
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        record.owner[i] = WKWDFX_CREATED;
        memset(record.installed[i], 1 + i, 32);
    }
    CHECK(WkwdfxWriteLedger(marker, &record, owner));
}

/* The earlier kit's 9x install by hand (WKWDFX install, no owner): both files
 * created in a new folder, or wdfldr.sys (5) replaced with /FORCE. */
static void rt_install_record(WkwdfxPending *p, int replaced)
{
    WkwdfxLedger record;
    const char *owner;
    unsigned i;

    memset(p, 0, sizeof(*p));
    strcpy(p->dir, RT_DIR);
    p->kind = WKWDFX_PENDING_INSTALL;
    memset(p->proof, 'W', sizeof(p->proof));
    for (i = 0; i < WKWDFX_FILE_COUNT; ++i) {
        p->action[i] = WKWDFX_ACTION_CREATE;
        memset(p->installed[i], 1 + i, 32);
    }
    if (replaced) {
        fx.dir = 1;
        fx.file[SLOT_DEST0] = 5;
    }
    for (i = 0; i < WKWDFX_REG_COUNT; ++i)
        p->before[i] = fx.reg[i];
    rt_values(p->after);
    rt_ledger(&p->after[WKWDFX_MARKER], "", RT_DIR);
    CHECK(WkwdfxReadLedger(&p->after[WKWDFX_MARKER], &record, &owner));
    if (replaced) {
        p->action[0] = WKWDFX_ACTION_REPLACE;
        p->new_backup[0] = 1;
        memset(p->prior[0], 5, 32);
        record.owner[0] = WKWDFX_REPLACED;
        memcpy(record.original[0], p->prior[0], 32);
    }
    record.made_dir = p->made_dir = !fx.dir;
    CHECK(WkwdfxWriteLedger(&p->after[WKWDFX_MARKER], &record, owner));
}

static enum WkwdfxInstallResult rt_install(int replaced)
{
    static const unsigned char one = 1, two = 2, five = 5;
    WkwdfxBlob files[WKWDFX_FILE_COUNT] = {{&one, 1}, {&two, 1}};
    WkwdfxBlob previous[WKWDFX_FILE_COUNT] = {{&five, 1}, {NULL, 0}};
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];

    rt_install_record(&p, replaced);
    return WkwdfxInstallRun(&fx_io, &p, files, previous, blocking);
}

/* The earlier kit's install stopped at step at: 1 when it stopped. */
static int rt_install_stopped(unsigned at, int replaced)
{
    rt_reset();
    stop_number = at;
    if (!setjmp(stopped)) {
        CHECK(rt_install(replaced) == WKWDFX_INSTALL_DONE);
        stop_number = 0;
        return 0;
    }
    stop_number = step_number = 0;
    return 1;
}

/* The earlier kit's WKWDFX remove of the recorded pair, as WkwdfxWinRemove
 * plans it, stopped at step at (0: not stopped); 1 when it stopped. */
static int rt_earlier_remove(unsigned at)
{
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    WkwdfxLedger record;
    WkwdfxPending p;
    const char *owner;
    int known_image[WKWDFX_FILE_COUNT] = {1, 1};
    char blocking[WKWDFX_PATH];
    unsigned i;

    CHECK(WkwdfxReadLedger(&fx.reg[WKWDFX_MARKER], &record, &owner));
    memset(&p, 0, sizeof(p));
    strcpy(p.dir, RT_DIR);
    memset(p.proof, 'W', sizeof(p.proof));
    p.made_dir = record.made_dir;
    memcpy(p.action, record.owner, sizeof(p.action));
    memcpy(p.installed, record.installed, sizeof(p.installed));
    memcpy(p.prior, record.original, sizeof(p.prior));
    WkwdfxRegistry(entries, RT_DIR, rt_image_path, &metadata_pair, 0, NULL, NULL);
    for (i = 0; i < WKWDFX_MARKER; ++i)
        p.before[i] = fx.reg[i];
    WkwdfxRemoveRegistry(entries, &p, known_image);
    p.before[WKWDFX_MARKER] = fx.reg[WKWDFX_MARKER];
    stop_number = at;
    step_number = 0;
    if (!setjmp(stopped)) {
        CHECK(WkwdfxRemoveRun(&fx_io, &p, blocking) == WKWDFX_INSTALL_DONE);
        stop_number = 0;
        return 0;
    }
    stop_number = step_number = 0;
    return 1;
}

/* Run retire9x, stopped at step at (0: not stopped); 1 when it stopped. */
static int rt_stopped(unsigned at, enum WkwdfxResult *rc)
{
    rt_log[0] = '\0';
    lock_seen = 0;
    put_count = remove_saves = rt_pruned = 0;
    stop_number = at;
    step_number = 0;
    if (!setjmp(stopped)) {
        *rc = WkwdfxRetire9x(&rt, RT_DIR);
        stop_number = 0;
        return 0;
    }
    stop_number = step_number = 0;
    return 1;
}

static enum WkwdfxResult rt_run(void)
{
    enum WkwdfxResult rc = WKWDFX_USAGE;

    CHECK(!rt_stopped(0, &rc));
    return rc;
}

static int rt_logged(const char *what, const char *name)
{
    char line[2 * WKWDFX_PATH + 200];

    if (!name)
        return strstr(rt_log, what) != NULL;
    sprintf(line, "%s %s\n", what, name);
    return strstr(rt_log, line) != NULL;
}

static int rt_reg_clean(unsigned from, unsigned to)
{
    unsigned i;

    for (i = from; i < to; ++i)
        if (fx.reg[i].present)
            return 0;
    return 1;
}

/* Nothing left: no file, no folder, no row, no ledger and no journal. */
static int rt_clean(void)
{
    unsigned i;

    for (i = 0; i < SLOT_COUNT; ++i)
        if (fx.file[i])
            return 0;
    return !fx.dir && !fx.has_pending && rt_reg_clean(0, WKWDFX_REG_COUNT);
}

static void rt_set_text(WkwdfxRegValue *value, const char *text)
{
    memset(value, 0, sizeof(*value));
    value->present = 1;
    value->type = 1;
    value->size = (unsigned long)strlen(text) + 1;
    memcpy(value->data, text, value->size);
}

/* Every row of the service group but ImagePath is still there. */
static int rt_group_kept(void)
{
    unsigned i;

    for (i = 0; i < WKWDFX_IMAGE_REG_FIRST; ++i)
        if (i != WKWDFX_SERVICE_IMAGE && !fx.reg[i].present)
            return 0;
    return 1;
}

static void retire_refusals(void)
{
    WkwdfxInstallIO other_io;
    WkwdfxRetireIO other = rt;
    WkwdfxReg entries[WKWDFX_REG_COUNT];
    InstallState before;

    CHECK(WkwdfxLaysPair(0x00000004UL) && WkwdfxLaysPair(0x05650004UL));
    CHECK(!WkwdfxLaysPair(0xc0000004UL) && !WkwdfxLaysPair(0x80000004UL));
    CHECK(strstr(WKWDFX_9X_REFUSAL, "not used on Windows 95, 98 and Me") != NULL);
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    before = fx;
    /* NT's table, or the group rule off, is not retire9x's. */
    other_io = rt_io;
    WkwdfxRegistry(entries, RT_DIR, rt_image_path, NULL, 1, NULL, NULL);
    other_io.entries = entries;
    other.io = &other_io;
    CHECK(WkwdfxRetire9x(&other, RT_DIR) == WKWDFX_USAGE);
    other_io = rt_io;
    other_io.service_group = 0;
    CHECK(WkwdfxRetire9x(&other, RT_DIR) == WKWDFX_USAGE);
    CHECK(same_state(&fx, &before));
    puts("WKWDFX 9x install refused; retire9x refuses NT's table and the plain removal");
}

static void retire_matching(void)
{
    unsigned i, image_at = 0;

    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    CHECK(fx.reg[0].present && fx.reg[WKWDFX_IMAGE_REG_FIRST].present && fx.file[SLOT_PROOF]);
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* Services\\Wdf01000, and Versions\\1 up to Control\\Wdf. */
    CHECK(rt_pruned == 6 && !strcmp(rt_dropped[0], fx_entries[WKWDFX_SERVICE_IMAGE].key));
    CHECK(!strcmp(rt_dropped[1], fx_entries[0].key));
    CHECK(!strcmp(rt_dropped[5], "System\\CurrentControlSet\\Control\\Wdf"));
    CHECK(rt_logged("Nothing is left of Microsoft's KMDF files in", RT_DIR));
    /* The group goes before the image values and the ledger, ImagePath last. */
    for (i = 0; i < put_count; ++i)
        if (put_log[i] == WKWDFX_SERVICE_IMAGE)
            image_at = i;
    CHECK(put_count == WKWDFX_MARKER + 1 - 2);
    for (i = 0; i < put_count; ++i)
        CHECK(put_log[i] < WKWDFX_IMAGE_REG_FIRST ? i <= image_at : i > image_at);
    CHECK(put_log[put_count - 1] == WKWDFX_MARKER);

    /* Another product's key under Kmdf keeps every key above it. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    rt_extra_key = "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Other";
    CHECK(rt_run() == WKWDFX_OK && rt_clean() && rt_pruned == 3);
    CHECK(!strcmp(rt_dropped[2], "System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions"));

    /* A file /FORCE replaced: its verified original is put back and left. */
    rt_reset();
    CHECK(rt_install(1) == WKWDFX_INSTALL_DONE && fx.file[SLOT_BAK0] == 5);
    CHECK(rt_run() == WKWDFX_RETAINED);
    CHECK(fx.file[SLOT_DEST0] == 5 && !fx.file[SLOT_DEST1] && !fx.file[SLOT_BAK0]);
    CHECK(rt_reg_clean(0, WKWDFX_REG_COUNT) && !fx.has_pending && fx.dir);
    CHECK(rt_logged("Restored the original file:", slot_paths[SLOT_DEST0]));
    CHECK(rt_logged("Left in the folder:", slot_paths[SLOT_DEST0]));
    /* A later run, with nothing to replay, reports the same. */
    CHECK(rt_run() == WKWDFX_RETAINED && rt_logged("Left in the folder:", slot_paths[SLOT_DEST0]));
    puts("WKWDFX retire9x removes a matching pair (ImagePath last of its group), keeps a restored original");
}

static void rt_set_pending(WkwdfxPending *p, unsigned long state)
{
    p->version = WKWDFX_PENDING_VERSION;
    p->state = state;
    CHECK(WkwdfxPendingValid(p));
    fx.pending = *p;
    fx.has_pending = 1;
}

static void retire_ownership(void)
{
    static const char *const owners[] = {"WdmKit", ""};
    static const char *const dirs[] = {RT_DIR, "C:\\OTHER\\WKWDF"};
    InstallState before;
    WkwdfxPending p;
    unsigned i, snapshot;

    /* The live ledger of another owner or folder. */
    for (i = 0; i < 2; ++i) {
        rt_reset();
        CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
        rt_ledger(&fx.reg[WKWDFX_MARKER], owners[i], dirs[i]);
        before = fx;
        CHECK(rt_run() == WKWDFX_OWNERSHIP && same_state(&fx, &before) && !put_count);
    }
    /* With no ledger, either snapshot of a pending install of another. */
    for (snapshot = 0; snapshot < 2; ++snapshot) {
        for (i = 0; i < 2; ++i) {
            rt_reset();
            rt_install_record(&p, 0);
            rt_ledger(snapshot ? &p.after[WKWDFX_MARKER] : &p.before[WKWDFX_MARKER],
                      owners[i], dirs[i]);
            rt_set_pending(&p, WKWDFX_PENDING_PREPARED);
            before = fx;
            CHECK(rt_run() == WKWDFX_OWNERSHIP && same_state(&fx, &before) && !put_count);
        }
    }
    /* The kit's ledger and both snapshots, the journal's own folder elsewhere:
     * refused before recovery changes anything. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    rt_install_record(&p, 0);
    p.before[WKWDFX_MARKER] = fx.reg[WKWDFX_MARKER];
    strcpy(p.dir, "C:\\OTHER\\WKWDF");
    rt_set_pending(&p, WKWDFX_PENDING_PREPARED);
    before = fx;
    CHECK(rt_run() == WKWDFX_OWNERSHIP && same_state(&fx, &before) && !put_count);
    /* A registered pair beside a foreign extraction (HOSTCTL's default folder). */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    memset(&p, 0, sizeof(p));
    strcpy(p.dir, "C:\\WINDOWS\\SYSTEM\\DRIVERS");
    p.kind = WKWDFX_PENDING_EXTRACT;
    p.before[WKWDFX_MARKER] = p.after[WKWDFX_MARKER] = fx.reg[WKWDFX_MARKER];
    rt_set_pending(&p, WKWDFX_PENDING_PREPARED);
    before = fx;
    CHECK(rt_run() == WKWDFX_OWNERSHIP && same_state(&fx, &before) && !put_count);
    CHECK(rt_logged("The recorded KMDF files belong to another owner or folder. Nothing was "
                    "changed:", RT_DIR));
    /* An unusable journal: nothing is touched either. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    rt_pending_bad = 1;
    before = fx;
    CHECK(rt_run() == WKWDFX_WRITE && same_state(&fx, &before));
    puts("WKWDFX retire9x leaves another owner's or folder's ledger and journals untouched (exit 5)");
}

static void retire_changed(void)
{
    char name[WKWDFX_PATH];

    /* A changed file is kept and named; the rest goes. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    fx.file[SLOT_DEST1] = 7;
    CHECK(rt_run() == WKWDFX_RETAINED);
    CHECK(!fx.file[SLOT_DEST0] && fx.file[SLOT_DEST1] == 7 && fx.dir && !fx.has_pending);
    /* The library's image values cannot be read from its laid bytes: kept. */
    CHECK(rt_reg_clean(0, WKWDFX_IMAGE_REG_FIRST + 2) && !fx.reg[WKWDFX_MARKER].present);
    CHECK(fx.reg[WKWDFX_IMAGE_REG_FIRST + 2].present && fx.reg[WKWDFX_IMAGE_REG_FIRST + 3].present);
    sprintf(name, "%s\\%s", fx_entries[WKWDFX_IMAGE_REG_FIRST + 2].key,
            fx_entries[WKWDFX_IMAGE_REG_FIRST + 2].name);
    CHECK(rt_logged("Kept the registry value", name));
    CHECK(rt_logged("Kept a file that changed after it was laid:", slot_paths[SLOT_DEST1]));
    CHECK(rt_logged("Left in the folder:", slot_paths[SLOT_DEST1]));
    /* A changed image value is kept and named. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST], 77);
    CHECK(rt_run() == WKWDFX_RETAINED);
    CHECK(fx.reg[WKWDFX_IMAGE_REG_FIRST].present && rt_reg_clean(0, WKWDFX_IMAGE_REG_FIRST));
    CHECK(!fx.reg[WKWDFX_MARKER].present && !fx.dir && rt_pruned == 6);
    sprintf(name, "%s\\%s", fx_entries[WKWDFX_IMAGE_REG_FIRST].key,
            fx_entries[WKWDFX_IMAGE_REG_FIRST].name);
    CHECK(rt_logged("Kept the registry value", name));
    /* A foreign file in the folder keeps the folder. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    foreign_file = 1;
    CHECK(rt_run() == WKWDFX_RETAINED && fx.dir && rt_reg_clean(0, WKWDFX_REG_COUNT));
    CHECK(rt_logged("Left in the folder:", RT_DIR "\\README.TXT"));
    puts("WKWDFX retire9x keeps and names a changed file, value or foreign file (exit 14)");
}

static void retire_group(void)
{
    static const char other[] = "C:\\OTHER\\wdf01000.sys";
    WkwdfxRegValue start;
    enum WkwdfxResult rc;
    unsigned at, state;
    int found;

    reg_number(&start, 4);
    /* A fresh removal: ImagePath repointed, Service still Wdf01000. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    rt_set_text(&fx.reg[WKWDFX_SERVICE_IMAGE], other);
    CHECK(rt_run() == WKWDFX_RETAINED);
    CHECK(rt_group_kept() && fx.reg[WKWDFX_SERVICE_IMAGE].present && !rt_pruned);
    CHECK(rt_reg_clean(WKWDFX_IMAGE_REG_FIRST, WKWDFX_REG_COUNT) && !fx.dir);
    CHECK(rt_logged("The Wdf01000 service registration is kept whole.", NULL));
    /* ImagePath spelled in another case still belongs. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    rt_set_text(&fx.reg[WKWDFX_SERVICE_IMAGE], "c:\\kit\\wkwdf\\WDF01000.SYS");
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* A changed Start with ImagePath already absent keeps the group. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    memset(&fx.reg[WKWDFX_SERVICE_IMAGE], 0, sizeof(fx.reg[0]));
    fx.reg[3] = start;
    CHECK(rt_run() == WKWDFX_RETAINED && rt_group_kept() && WkwdfxRegSame(&fx.reg[3], &start));
    /* A foreign row longer than the record holds: present, never written,
     * fresh and in a replay. */
    for (state = 0; state < 2; ++state) {
        rt_reset();
        CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
        if (state)
            CHECK(rt_stopped(1, &rc) && fx.has_pending);
        memset(&fx.reg[WKWDFX_SERVICE_IMAGE], 0, sizeof(fx.reg[0]));
        fx.reg[WKWDFX_SERVICE_IMAGE].present = fx.reg[WKWDFX_SERVICE_IMAGE].type = 1;
        fx.reg[WKWDFX_SERVICE_IMAGE].size = WKWDFX_REG_DATA + 40;
        CHECK(rt_run() == WKWDFX_RETAINED && rt_group_kept() && !rt_pruned && !fx.dir && !fx.has_pending);
        CHECK(fx.reg[WKWDFX_SERVICE_IMAGE].size == WKWDFX_REG_DATA + 40);
        CHECK(rt_reg_clean(WKWDFX_IMAGE_REG_FIRST, WKWDFX_REG_COUNT));
    }
    /* A removal journal replayed after the service was repointed. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    CHECK(rt_stopped(1, &rc) && fx.has_pending && fx.pending.kind == WKWDFX_PENDING_REMOVE);
    rt_set_text(&fx.reg[WKWDFX_SERVICE_IMAGE], other);
    CHECK(rt_run() == WKWDFX_RETAINED && rt_group_kept() && !fx.has_pending);
    CHECK(rt_reg_clean(WKWDFX_IMAGE_REG_FIRST, WKWDFX_REG_COUNT));
    CHECK(rt_logged("The Wdf01000 service registration is kept whole.", NULL));
    /* An earlier kit's removal journal whose snapshot already held a changed Start. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    fx.reg[3] = start;
    CHECK(rt_earlier_remove(1) && fx.has_pending);
    CHECK(WkwdfxRegSame(&fx.pending.after[3], &start));
    CHECK(rt_run() == WKWDFX_RETAINED && rt_group_kept() && !fx.has_pending);
    /* A prepared install (every row written) rolled back, and a committed one
     * completed, each after the service was repointed. */
    for (state = WKWDFX_PENDING_PREPARED; state <= WKWDFX_PENDING_COMMITTED; ++state) {
        found = 0;
        for (at = 1; rt_install_stopped(at, 0); ++at) {
            if (!fx.has_pending || fx.pending.state != state || !fx.reg[WKWDFX_MARKER].present)
                continue;
            found = 1;
            rt_set_text(&fx.reg[WKWDFX_SERVICE_IMAGE], other);
            CHECK(rt_run() == WKWDFX_RETAINED && rt_group_kept() && !fx.has_pending);
            CHECK(rt_reg_clean(WKWDFX_IMAGE_REG_FIRST, WKWDFX_REG_COUNT) && !fx.dir);
            CHECK(state == WKWDFX_PENDING_COMMITTED ? remove_saves > 0 : !remove_saves);
            break;
        }
        CHECK(found);
    }
    puts("WKWDFX retire9x keeps a repointed or changed service group whole: fresh, replayed, "
         "rolled back and completed");
}

/* Every journal state the earlier kit's install and removal and retire9x
 * itself leave, recovered and then removed. */
static void retire_interrupted(void)
{
    enum WkwdfxResult rc;
    unsigned at, replaced, i;
    int image_last = 0, service_first = 0, cut, prepared, group;

    for (replaced = 0; replaced < 2; ++replaced) {
        for (at = 1; rt_install_stopped(at, replaced); ++at) {
            prepared = fx.has_pending && fx.pending.state == WKWDFX_PENDING_PREPARED;
            if (fx.reg[0].present && !fx.reg[WKWDFX_SERVICE_IMAGE].present)
                service_first = 1;
            rc = rt_run();
            CHECK(replaced ? rc == WKWDFX_RETAINED && fx.file[SLOT_DEST0] == 5 : rc == WKWDFX_OK);
            for (i = 0; i < SLOT_COUNT; ++i)
                CHECK(!fx.file[i] || (replaced && i == SLOT_DEST0));
            CHECK(!fx.has_pending && rt_reg_clean(0, WKWDFX_REG_COUNT));
            /* A prepared install is rolled back, not finished. */
            if (prepared)
                CHECK(!remove_saves && rt_logged("Undoing an interrupted KMDF operation at", RT_DIR));
        }
        CHECK(at > 10);
        for (at = 1;; ++at) {
            rt_reset();
            CHECK(rt_install(replaced) == WKWDFX_INSTALL_DONE);
            cut = rt_earlier_remove(at);
            rc = rt_run();
            CHECK(replaced ? rc == WKWDFX_RETAINED && fx.file[SLOT_DEST0] == 5 : rc == WKWDFX_OK);
            CHECK(!fx.has_pending && rt_reg_clean(0, WKWDFX_REG_COUNT));
            if (!cut)
                break;
        }
        CHECK(at > 10);
        for (at = 1;; ++at) {
            rt_reset();
            CHECK(rt_install(replaced) == WKWDFX_INSTALL_DONE);
            cut = rt_stopped(at, &rc);
            if (cut) {
                /* ImagePath is the group's last row to go. */
                for (group = 0, i = 0; i < WKWDFX_IMAGE_REG_FIRST; ++i)
                    group += fx.reg[i].present;
                CHECK(!group || fx.reg[WKWDFX_SERVICE_IMAGE].present);
                if (!group && fx.reg[WKWDFX_IMAGE_REG_FIRST].present)
                    image_last = 1;
            }
            i = fx.has_pending;
            rc = rt_run();
            if (cut && replaced && i)
                CHECK(rt_logged("Restored the original file:", slot_paths[SLOT_DEST0]));
            CHECK(replaced ? rc == WKWDFX_RETAINED && fx.file[SLOT_DEST0] == 5 : rc == WKWDFX_OK);
            CHECK(!fx.has_pending && rt_reg_clean(0, WKWDFX_REG_COUNT));
            if (!cut)
                break;
        }
        CHECK(at > 10);
    }
    CHECK(image_last && service_first);
    puts("WKWDFX retire9x recovers every stop of the earlier install and removal and of itself");
}

/* An extraction (HOSTCTL kmdf extract) into <kit>\WKWDF. */
static enum WkwdfxInstallResult rt_extract(unsigned long kind)
{
    static const unsigned char one = 1, two = 2, nine = 9;
    WkwdfxBlob files[WKWDFX_FILE_COUNT] = {{&one, 1}, {&two, 1}};
    WkwdfxBlob cab[WKWDFX_FILE_COUNT] = {{&nine, 1}, {NULL, 0}};
    WkwdfxPending p;
    char blocking[WKWDFX_PATH];
    unsigned i;

    memset(&p, 0, sizeof(p));
    strcpy(p.dir, RT_DIR);
    p.kind = kind;
    p.made_dir = !fx.dir;
    memset(p.proof, 'W', sizeof(p.proof));
    memcpy(p.before, fx.reg, sizeof(p.before));
    memcpy(p.after, p.before, sizeof(p.after));
    for (i = 0; i < WkwdfxPendingFileCount(&p); ++i) {
        p.action[i] = WKWDFX_ACTION_CREATE;
        memset(p.installed[i], kind >= WKWDFX_PENDING_CAB_61 ? 9 : 1 + (int)i, 32);
    }
    return WkwdfxInstallRun(&fx_io, &p, kind >= WKWDFX_PENDING_CAB_61 ? cab : files, NULL, blocking);
}

/* The extraction stopped at step at: 1 when it stopped. */
static int rt_extract_stopped(unsigned at, unsigned long kind)
{
    stop_number = at;
    step_number = 0;
    if (!setjmp(stopped)) {
        CHECK(rt_extract(kind) == WKWDFX_INSTALL_DONE);
        stop_number = 0;
        return 0;
    }
    stop_number = step_number = 0;
    return 1;
}

static void retire_extraction(void)
{
    InstallState installed;
    WkwdfxLedger record;
    WkwdfxPending p;
    const char *owner;
    enum WkwdfxResult rc;
    unsigned long kind;
    unsigned at, output;
    int committed, cut;

    /* Each kind stopped at each step: a prepared one is rolled back, a
     * committed one's output is kept (exit 14). */
    for (kind = WKWDFX_PENDING_EXTRACT; kind <= WKWDFX_PENDING_CAB_60; ++kind) {
        output = kind == WKWDFX_PENDING_EXTRACT ? SLOT_DEST0 :
                 SLOT_CAB0 + (unsigned)(kind - WKWDFX_PENDING_CAB_61);
        for (at = 1;; ++at) {
            rt_reset();
            cut = rt_extract_stopped(at, kind);
            /* Done, committed, or cut after its record was cleared. */
            committed = fx.has_pending ? fx.pending.state == WKWDFX_PENDING_COMMITTED
                                       : fx.file[output] != 0;
            rc = rt_run();
            CHECK(!fx.has_pending && rt_reg_clean(0, WKWDFX_REG_COUNT));
            if (committed) {
                CHECK(rc == WKWDFX_RETAINED && fx.file[output]);
                CHECK(rt_logged("Left in the folder:", slot_paths[output]));
            } else {
                CHECK(rc == WKWDFX_OK && rt_clean());
            }
            if (!cut)
                break;
        }
        CHECK(at > 3);
    }
    /* A committed extraction beside an eligible ledger: the file the ledger
     * records as created goes with the pair, the one it records as kept stays. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    CHECK(WkwdfxReadLedger(&fx.reg[WKWDFX_MARKER], &record, &owner));
    record.owner[0] = WKWDFX_KEEP;
    CHECK(WkwdfxWriteLedger(&fx.reg[WKWDFX_MARKER], &record, owner));
    memset(&p, 0, sizeof(p));
    strcpy(p.dir, RT_DIR);
    p.kind = WKWDFX_PENDING_EXTRACT;
    memset(p.installed[0], 1, 32);
    memset(p.installed[1], 2, 32);
    memcpy(p.before, fx.reg, sizeof(p.before));
    memcpy(p.after, p.before, sizeof(p.after));
    rt_set_pending(&p, WKWDFX_PENDING_COMMITTED);
    CHECK(rt_run() == WKWDFX_RETAINED);
    CHECK(fx.file[SLOT_DEST0] == 1 && !fx.file[SLOT_DEST1] && !fx.has_pending);
    CHECK(rt_reg_clean(0, WKWDFX_REG_COUNT));
    CHECK(rt_logged("The output of an earlier extraction is kept in", RT_DIR));
    CHECK(rt_logged("Kept a file that was in place before the pair was laid:", slot_paths[SLOT_DEST0]));
    /* A committed cabinet extraction recovered, the ledger's removal then
     * stopped by a file in use (exit 6), and the retry reporting the cabinet. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    installed = fx;
    for (at = 1;; ++at) {
        fx = installed;
        CHECK(rt_extract_stopped(at, WKWDFX_PENDING_CAB_61));
        if (fx.has_pending && fx.pending.state == WKWDFX_PENDING_COMMITTED)
            break;
    }
    locked_slot = SLOT_DEST1;
    CHECK(rt_run() == WKWDFX_LOCKED && !fx.has_pending && fx.reg[WKWDFX_MARKER].present);
    CHECK(fx.file[SLOT_CAB0] == 9 && fx.file[SLOT_DEST0] == 1 && fx.file[SLOT_DEST1] == 2);
    locked_slot = SLOT_COUNT;
    CHECK(rt_run() == WKWDFX_RETAINED && fx.file[SLOT_CAB0] == 9 && !fx.file[SLOT_DEST0]);
    CHECK(rt_logged("Left in the folder:", slot_paths[SLOT_CAB0]) && rt_reg_clean(0, WKWDFX_REG_COUNT));
    puts("WKWDFX retire9x recovers extractions into the kit's folder and keeps their output (exit 14)");
}

static void retire_stops(void)
{
    InstallState before;
    enum WkwdfxResult rc;

    /* A file in use at the first read: nothing changed, the ledger kept. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    before = fx;
    locked_slot = SLOT_DEST0;
    CHECK(rt_run() == WKWDFX_LOCKED && same_state(&fx, &before));
    CHECK(rt_logged("A file is in use. The records are kept for the next run.", NULL));
    locked_slot = SLOT_COUNT;
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* In use for the first read only: still nothing changed. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    before = fx;
    rt_image_locks = 1;
    CHECK(rt_run() == WKWDFX_LOCKED && same_state(&fx, &before) && !rt_image_locks);
    CHECK(rt_logged("Stopped at:", slot_paths[SLOT_DEST0]));
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* In use from after the journal is written: the ledger and journal kept. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    lock_step = 1;
    lock_step_slot = SLOT_DEST1;
    CHECK(rt_run() == WKWDFX_LOCKED && fx.has_pending && fx.reg[WKWDFX_MARKER].present);
    CHECK(fx.pending.kind == WKWDFX_PENDING_REMOVE && fx.file[SLOT_DEST1] == 2);
    lock_step = 0;
    locked_slot = SLOT_COUNT;
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* A /FORCE replacement changed since: refused, the ledger and backup kept. */
    rt_reset();
    CHECK(rt_install(1) == WKWDFX_INSTALL_DONE);
    fx.file[SLOT_DEST0] = 7;
    before = fx;
    CHECK(rt_run() == WKWDFX_RECOVER && same_state(&fx, &before) && fx.file[SLOT_BAK0] == 5);
    /* Recovery that cannot finish keeps the journal and the files it names. */
    rt_reset();
    CHECK(rt_install(1) == WKWDFX_INSTALL_DONE);
    CHECK(rt_stopped(1, &rc) && fx.has_pending);
    fx.file[SLOT_DEST0] = 7;
    CHECK(rt_run() == WKWDFX_WRITE && fx.has_pending && fx.reg[WKWDFX_MARKER].present);
    CHECK(fx.file[SLOT_DEST0] == 7 && fx.file[SLOT_BAK0] == 5);
    puts("WKWDFX retire9x: a file in use (exit 6), a changed /FORCE replacement (exit 11) "
         "and a stuck recovery keep the records");
}

static void retire_results(void)
{
    /* A journal delete that stands with a failed flush counts as cleared. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    delete_pending_unflushed = 1;
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* A delete that fails keeps the journal (the ledger gone); a later run
     * replays it to the end. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    delete_pending_fails = 1;
    CHECK(rt_run() == WKWDFX_WRITE && fx.has_pending && !fx.reg[WKWDFX_MARKER].present);
    CHECK(rt_run() == WKWDFX_OK && rt_clean());
    /* The folder cannot be listed: exit 15, or 14 when something was kept. */
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    rt_list_fails = 1;
    CHECK(rt_run() == WKWDFX_UNLISTED && rt_logged("The folder could not be listed:", RT_DIR));
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    reg_number(&fx.reg[WKWDFX_IMAGE_REG_FIRST + 1], 77);
    rt_list_fails = 1;
    CHECK(rt_run() == WKWDFX_RETAINED && rt_logged("The folder could not be listed:", RT_DIR));
    CHECK(rt_logged("Kept the registry value", NULL));
    rt_reset();
    CHECK(rt_install(0) == WKWDFX_INSTALL_DONE);
    fx.file[SLOT_DEST1] = 7;
    rt_list_fails = 1;
    CHECK(rt_run() == WKWDFX_RETAINED && rt_logged("Kept:", slot_paths[SLOT_DEST1]));
    /* Nothing recorded: what is in the folder alone decides. */
    rt_reset();
    CHECK(rt_run() == WKWDFX_OK && rt_logged("No KMDF installation is recorded at", RT_DIR));
    puts("WKWDFX retire9x reads its result from what is left: an unflushed journal delete, "
         "a kept journal, an unlisted folder");
}

/* The installed kit's folder, from its InstallLocation value. */
static void retire_kit(void)
{
    WkwdfxRegValue location;
    char folder[WKWDFX_PATH];

    memset(&location, 0, sizeof(location));
    CHECK(WkwdfxRetireKit(&location, folder) == 0);
    rt_set_text(&location, "C:\\KIT");
    CHECK(WkwdfxRetireKit(&location, folder) == 1 && !strcmp(folder, RT_DIR));
    rt_set_text(&location, "C:\\KIT\\");
    CHECK(WkwdfxRetireKit(&location, folder) == 1 && !strcmp(folder, RT_DIR));
    rt_set_text(&location, "C:\\KIT2");
    CHECK(WkwdfxRetireKit(&location, folder) == 1 && !strcmp(folder, "C:\\KIT2\\WKWDF"));
    location.type = 3;
    CHECK(WkwdfxRetireKit(&location, folder) == -1);
    rt_set_text(&location, "");
    CHECK(WkwdfxRetireKit(&location, folder) == -1);
    rt_set_text(&location, "C:\\KIT");
    location.data[location.size - 1] = 'X';
    CHECK(WkwdfxRetireKit(&location, folder) == -1);
    puts("WKWDFX retire9x reads the installed kit's folder");
}

/* What RDC WinWDM Info says of the legacy pair (record 0180, section 3.5). */
static void retire_legacy_lines(void)
{
    WkwdfxRegValue ledger, none, foreign;
    WkwdfxPending p;

    memset(&none, 0, sizeof(none));
    rt_ledger(&ledger, "", RT_DIR);
    rt_ledger(&foreign, "WdmKit", RT_DIR);
    CHECK(WkwdfxRetireLegacy(&none, NULL, RT_DIR) == WKWDFX_LEGACY_NONE);
    CHECK(WkwdfxRetireLegacy(&ledger, NULL, RT_DIR) == WKWDFX_LEGACY_REMOVABLE);
    CHECK(WkwdfxRetireLegacy(&ledger, NULL, "c:\\kit\\wkwdf") == WKWDFX_LEGACY_REMOVABLE);
    CHECK(WkwdfxRetireLegacy(&ledger, NULL, "C:\\KIT2\\WKWDF") == WKWDFX_LEGACY_KEPT);
    CHECK(WkwdfxRetireLegacy(&foreign, NULL, RT_DIR) == WKWDFX_LEGACY_KEPT);
    memset(&p, 0, sizeof(p));
    strcpy(p.dir, RT_DIR);
    p.kind = WKWDFX_PENDING_EXTRACT;
    CHECK(WkwdfxRetireLegacy(&none, &p, RT_DIR) == WKWDFX_LEGACY_EXTRACTION);
    CHECK(WkwdfxRetireLegacy(&ledger, &p, RT_DIR) == WKWDFX_LEGACY_REMOVABLE);
    p.before[WKWDFX_MARKER] = p.after[WKWDFX_MARKER] = ledger;
    p.state = WKWDFX_PENDING_COMMITTED;
    CHECK(WkwdfxRetireLegacy(&ledger, &p, RT_DIR) == WKWDFX_LEGACY_REMOVABLE);
    strcpy(p.dir, "C:\\WINDOWS\\SYSTEM\\DRIVERS");
    CHECK(WkwdfxRetireLegacy(&ledger, &p, RT_DIR) == WKWDFX_LEGACY_KEPT);
    memset(&p.before[WKWDFX_MARKER], 0, sizeof(p.before[0]));
    memset(&p.after[WKWDFX_MARKER], 0, sizeof(p.after[0]));
    CHECK(WkwdfxRetireLegacy(&none, &p, RT_DIR) == WKWDFX_LEGACY_KEPT);
    strcpy(p.dir, RT_DIR);
    p.kind = WKWDFX_PENDING_REMOVE;
    CHECK(WkwdfxRetireLegacy(&none, &p, RT_DIR) == WKWDFX_LEGACY_REMOVABLE);
    p.after[WKWDFX_MARKER] = foreign;
    CHECK(WkwdfxRetireLegacy(&ledger, &p, RT_DIR) == WKWDFX_LEGACY_KEPT);
    CHECK(WkwdfxRetireEligible(&ledger, &p, RT_DIR) == WKWDFX_OWNERSHIP);
    memset(&p.after[WKWDFX_MARKER], 0, sizeof(p.after[0]));
    p.after[WKWDFX_MARKER].present = 1;
    p.after[WKWDFX_MARKER].type = 3;
    CHECK(WkwdfxRetireEligible(&ledger, &p, RT_DIR) == WKWDFX_WRITE);
    puts("WKWDFX retire9x eligibility and Info's legacy classes passed");
}

/* The Win32 entry points, read as text: the 9x install refusal comes before
 * the source is read, retire9x takes its report and runs under the mutex. */
static char *rt_source(const char *name)
{
    const char *dir = getenv("WKWDFX_TEST_SOURCES");
    char path[512];
    FILE *file;
    long size = 0;
    char *text;

    snprintf(path, sizeof(path), "%s/%s", dir ? dir : "qa/wkwdfx", name);
    file = fopen(path, "rb");
    CHECK(file && !fseek(file, 0, SEEK_END) && (size = ftell(file)) > 0 && !fseek(file, 0, SEEK_SET));
    text = malloc((size_t)size + 1);
    CHECK(text && fread(text, 1, (size_t)size, file) == (size_t)size);
    text[size] = '\0';
    fclose(file);
    return text;
}

static const char *rt_find(const char *from, const char *what)
{
    const char *at = strstr(from, what);

    if (!at)
        fprintf(stderr, "not found: %s\n", what);
    CHECK(at != NULL);
    return at;
}

static void retire_entry_points(void)
{
    char *text = rt_source("wkwdfx.c"), *win = rt_source("wkwdfx_win.c");
    const char *install, *refusal, *retire, *lock, *call, *at;

    /* WKWDFX install, every form: refused before the source is read. */
    install = rt_find(text, "WkwdfxEqual(argv[1], \"install\")) {");
    refusal = rt_find(install, "if (!WkwdfxLaysPair(GetVersion())) {");
    at = rt_find(refusal, "printf(\"%s\\n\", WKWDFX_9X_REFUSAL);");
    CHECK(rt_find(at, "return WKWDFX_USAGE;") < rt_find(install, "install = 1;"));
    CHECK(rt_find(install, "install = 1;") < rt_find(install, "printf(\"Reading %s.\\n\", source);"));
    CHECK(!strstr(text, "lay_for_9x") && !strstr(text, "FlatLayout"));
    /* retire9x: /DEST and /LOG required; NT refused before the lock; run under it. */
    retire = rt_find(text, "WkwdfxEqual(argv[1], \"retire9x\")");
    at = rt_find(retire, "claims = 6;");
    CHECK(rt_find(retire, "if (argc != 4 || strnicmp(argv[2], \"/DEST=\", 6) || !argv[2][6] ||") < at);
    CHECK(rt_find(retire, "strnicmp(argv[3], \"/LOG=\", 5) || !argv[3][5])") < at);
    CHECK(rt_find(retire, "return usage();") < at);
    lock = rt_find(at, "mutex = WkwdfxWinLock();");
    CHECK(rt_find(at, "if (claims == 6 && WkwdfxLaysPair(GetVersion())) {") < lock);
    call = rt_find(lock, "rc = WkwdfxWinRetire9x(argv[2] + 6, on_step);");
    CHECK(call < rt_find(lock, "ReleaseMutex(mutex);"));
    /* HOSTCTL kmdf extract and the install call itself: refused first. */
    at = rt_find(win, "int WkwdfxWinExtract(const char *source, const char *target, int force)");
    CHECK(rt_find(at, "if (!WkwdfxLaysPair(GetVersion())) {") < rt_find(at, "mutex = WkwdfxWinLock();"));
    at = rt_find(win, "enum WkwdfxResult WkwdfxWinInstall(const char *target,");
    CHECK(rt_find(at, "if (!WkwdfxLaysPair(GetVersion())) {") < rt_find(at, "destination(target, dir, 0)"));
    at = rt_find(win, "enum WkwdfxResult WkwdfxWinRetire9x(const char *target, WkwdfxWinStep on_step)");
    CHECK(rt_find(at, "if (nt_registry()) {") < rt_find(at, "install_io(&io, &context, dir, on_step);"));
    /* The installed kit's folder only, in the full form of both names. */
    call = rt_find(at, "WkwdfxRetireKit(&value, folder) : -1;");
    call = rt_find(call, "if (kit < 0 || (kit && !destination(folder, full, 0))) {");
    call = rt_find(call, "if (kit && !WkwdfxEqual(full, dir)) {");
    CHECK(rt_find(call, "return WKWDFX_OWNERSHIP;") < rt_find(at, "install_io(&io, &context, dir, on_step);"));
    /* Every other run starts with the group rule off. */
    call = rt_find(win, "static void install_io(WkwdfxInstallIO *io, InstallContext *context, const char *dir,");
    CHECK(rt_find(call, "memset(io, 0, sizeof(*io));") < rt_find(call, "io->entries = context->entries;"));
    CHECK(rt_find(at, "io.service_group = 1;") < rt_find(at, "rc = WkwdfxRetire9x(&retire, dir);"));
    free(text);
    free(win);
    puts("WKWDFX entry points: 9x install and extraction refused first, retire9x logged and locked");
}

/* The volume a lookup of an earlier release's long name is judged by, and
 * the paths a volume of 8.3 names can hold. */
static void own_short_names(void)
{
    char root[16];

    CHECK(WkwdfxVolumeRoot(root, sizeof(root), "C:\\WINWDM") && !strcmp(root, "C:\\"));
    CHECK(WkwdfxVolumeRoot(root, sizeof(root), "d:\\") && !strcmp(root, "d:\\"));
    CHECK(WkwdfxVolumeRoot(root, sizeof(root), "\\\\srv\\kit\\WINWDM") && !strcmp(root, "\\\\srv\\kit\\"));
    CHECK(WkwdfxVolumeRoot(root, sizeof(root), "\\\\srv\\kit") && !strcmp(root, "\\\\srv\\kit\\"));
    CHECK(!WkwdfxVolumeRoot(root, sizeof(root), "\\\\srv\\"));
    CHECK(!WkwdfxVolumeRoot(root, sizeof(root), "\\\\srv"));
    CHECK(!WkwdfxVolumeRoot(root, sizeof(root), "\\\\\\kit"));
    CHECK(!WkwdfxVolumeRoot(root, sizeof(root), "C:WINWDM"));
    CHECK(!WkwdfxVolumeRoot(root, sizeof(root), "WINWDM"));
    CHECK(!WkwdfxVolumeRoot(root, 3, "C:\\WINWDM"));
    CHECK(!WkwdfxVolumeRoot(root, 10, "\\\\srv\\kit1\\x"));
    CHECK(WkwdfxShortPath("C:\\WINWDM\\KMDF\\x86-9999\\WDF01000.KNW"));
    CHECK(WkwdfxShortPath("C:\\") && WkwdfxShortPath("C:\\WINWDM.KIT\\A.B"));
    CHECK(WkwdfxShortPath("\\\\longserver\\longshare1\\KMDF.WKN"));
    CHECK(!WkwdfxShortPath("\\\\srv\\kit\\KMDF.WKNEW"));
    CHECK(!WkwdfxShortPath("C:\\WINWDM\\KMDF.WKNEW") && !WkwdfxShortPath("C:\\WINWDM\\OWN.MET.KMDFNEW"));
    CHECK(!WkwdfxShortPath("C:\\WINWDM\\x86-1.WKNEW\\OWN.MET") && !WkwdfxShortPath("C:\\WINWDM123"));
    CHECK(!WkwdfxShortPath("C:\\A..B") && !WkwdfxShortPath("C:\\.ABC") && !WkwdfxShortPath("C:\\ABC."));
}

/* Record 0101, amendment for NT 3.1 to 3.51: the route a fresh own install
 * writes. */
static void own_fresh_route(void)
{
    CHECK(WkwdfxOwnRouteChoice(NULL, 0, 0, 0) == WKWDFX_ROUTE_WRITE_OWN);
    CHECK(WkwdfxOwnRouteChoice(NULL, 0, 0, 1) == WKWDFX_ROUTE_WRITE_MICROSOFT);
    CHECK(WkwdfxOwnRouteChoice("Microsoft", 0, 0, 0) == WKWDFX_ROUTE_KEEP_MICROSOFT);
    CHECK(WkwdfxOwnRouteChoice("microsoft", 0, 0, 1) == WKWDFX_ROUTE_KEEP_MICROSOFT);
    CHECK(WkwdfxOwnRouteChoice("off", 0, 0, 0) == WKWDFX_ROUTE_REFUSE);
    CHECK(WkwdfxOwnRouteChoice("own", 0, 0, 1) == WKWDFX_ROUTE_REFUSE);
    CHECK(WkwdfxOwnRouteChoice("ms", 0, 0, 0) == WKWDFX_ROUTE_REFUSE);
    CHECK(WkwdfxOwnRouteChoice(NULL, 1, 0, 0) == WKWDFX_ROUTE_REFUSE);
    CHECK(WkwdfxOwnRouteChoice("microsoft", 1, 0, 0) == WKWDFX_ROUTE_REFUSE);
    CHECK(WkwdfxOwnRouteChoice(NULL, 0, 1, 0) == WKWDFX_ROUTE_PENDING);
    CHECK(WkwdfxOwnRouteChoice("microsoft", 0, 1, 1) == WKWDFX_ROUTE_PENDING);
    CHECK(WkwdfxOwnLegacyScope(0x0A03) && WkwdfxOwnLegacyScope(0x3203) &&
          WkwdfxOwnLegacyScope(0x3303) && WkwdfxOwnLegacyScope(0x0004));
    CHECK(!WkwdfxOwnLegacyScope(0x0005) && !WkwdfxOwnLegacyScope(0x0105) &&
          !WkwdfxOwnLegacyScope(0x0205) && !WkwdfxOwnLegacyScope(0x0006));
    CHECK(!WkwdfxOwnLegacyScope(0x80000004UL));
    puts("WKWDFX own KMDF volume and route choice checks passed");
}

int main(void)
{
    legacy(7);
    legacy(9);
    modern();
    folder();
    short_optional_header();
    registry();
    update_cabinet();
    cabinet_input();
    cabinet_result();
    directory_attributes();
    install_recovery();
    pending_encoding();
    remove_9x_v1_ledger();
    remove_recovery();
    nt_journal_contract();
    fx_nt = 1;
    install_recovery();
    pending_encoding();
    remove_recovery();
    nt_ledger_reinstall();
    fx_nt = 0;
    WkwdfxRegistry(fx_entries, "", "", NULL, 0, NULL, NULL);
    remove_unchanged_registry_guard();
    remove_changed_created();
    remove_changed_replaced();
    remove_preflight_errors();
    partial_writes();
    extraction_recovery();
    extraction_backup_cleanup();
    scratch_recovery();
    power_cut_recovery();
    nt_rename_path();
    own_manifest();
    own_upgrade();
    retire_refusals();
    retire_matching();
    retire_ownership();
    retire_changed();
    retire_group();
    retire_interrupted();
    retire_extraction();
    retire_stops();
    retire_results();
    retire_kit();
    retire_legacy_lines();
    retire_entry_points();
    own_short_names();
    own_fresh_route();
    puts("WKWDFX host tests passed");
    return 0;
}
