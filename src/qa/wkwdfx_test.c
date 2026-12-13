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

/* Record 0084, section 3.2: the Windows 9x copy of a framework file. */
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

/* The image checksum of Microsoft's PE format: 16-bit sum with carries,
 * the field itself read as zero, plus the file length. */
static size_t image_checksum(const unsigned char *data, size_t size, size_t field)
{
    size_t sum = 0, i;

    for (i = 0; i < size; i += 2) {
        size_t w = data[i] | (i + 1 < size ? (size_t)data[i + 1] << 8 : 0);
        if (i < field || i >= field + 4)
            sum += w;
    }
    while (sum >> 16)
        sum = (sum & 0xffff) + (sum >> 16);
    return sum + size;
}

static void flat_layout(void)
{
    Bytes image = layout_image();
    unsigned char *opt = image.data + 0x98, *s = opt + 224;
    const unsigned char *o, *os;
    WkwdfxBlob flat, again;
    WkwdfxImage before, after;
    size_t i;

    CHECK(WkwdfxFlatLayout(view(image), &flat));
    CHECK(flat.size == 0x3010);
    o = flat.data + 0x98;
    os = o + 224;
    /* Headers as the file had them but for the layout fields. */
    for (i = 0; i < 0x400; ++i) {
        size_t at = i - 0x98;
        int field = i >= 0x98 && (at - 36 < 4 || at - 60 < 4 || at - 64 < 4 || at - 128 < 4 ||
                                  at - 224 - 16 < 8 || at - 264 - 16 < 8);
        if (!field)
            CHECK(flat.data[i] == image.data[i]);
    }
    for (i = 0x400; i < 0x1000; ++i)
        CHECK(!flat.data[i]);
    CHECK(get32(o + 36) == 0x1000 && get32(o + 60) == 0x1000);
    CHECK(get32(os + 16) == 0x1000 && get32(os + 20) == 0x1000);
    CHECK(get32(os + 56) == 0x1000 && get32(os + 60) == 0x2000);
    /* Each section's bytes at its RVA, then zeros to the aligned size. */
    CHECK(!memcmp(flat.data + 0x1000, image.data + 0x400, 0x200));
    CHECK(!memcmp(flat.data + 0x2000, image.data + 0x600, 0x200));
    for (i = 0x1200; i < 0x2000; ++i)
        CHECK(!flat.data[i]);
    for (i = 0x2200; i < 0x3000; ++i)
        CHECK(!flat.data[i]);
    /* The certificate table follows the sections; the checksum is new. */
    CHECK(get32(o + 128) == 0x3000 && get32(o + 132) == 0x10);
    CHECK(!memcmp(flat.data + 0x3000, image.data + 0x800, 0x10));
    CHECK(get32(o + 64) == image_checksum(flat.data, flat.size, 0x98 + 64));
    /* Entry and size, the registry values, are the file's own. */
    CHECK(WkwdfxImageMetadata(view(image), &before));
    CHECK(WkwdfxImageMetadata(flat, &after));
    CHECK(before.entry_rva == after.entry_rva && before.size == after.size);
    /* A copy already in this layout is laid unchanged. */
    CHECK(WkwdfxFlatLayout(flat, &again));
    CHECK(again.size == flat.size && !memcmp(again.data, flat.data, flat.size));
    free((void *)again.data);
    /* A section without raw data is not flat: laid with its zeros. */
    {
        Bytes bss = allocate(flat.size);
        unsigned char *bs = bss.data + 0x98 + 224;
        memcpy(bss.data, flat.data, flat.size);
        put32(bs + 16, 0);
        put32(bs + 20, 0);
        CHECK(WkwdfxFlatLayout(view(bss), &again));
        CHECK(again.size == flat.size && get32(again.data + 0x98 + 224 + 16) == 0x1000 &&
              get32(again.data + 0x98 + 224 + 20) == 0x1000);
        for (i = 0x1000; i < 0x2000; ++i)
            CHECK(!again.data[i]);
        free((void *)again.data);
        free(bss.data);
    }
    /* Zero padding before the certificate table is taken, anything else
     * there refused. */
    {
        Bytes gap = allocate(0x814);
        memcpy(gap.data, image.data, 0x800);
        memcpy(gap.data + 0x804, image.data + 0x800, 0x10);
        put32(gap.data + 0x98 + 128, 0x804);
        CHECK(WkwdfxFlatLayout(view(gap), &again));
        CHECK(again.size == 0x3010 && !memcmp(again.data + 0x3000, image.data + 0x800, 0x10));
        free((void *)again.data);
        gap.data[0x802] = 1;
        CHECK(!WkwdfxFlatLayout(view(gap), &again));
        free(gap.data);
    }
    free((void *)flat.data);

    /* No checksum stays none; no certificate means none moved. */
    put32(opt + 64, 0);
    put32(opt + 96 + 32, 0);
    put32(opt + 96 + 36, 0);
    image.size = 0x800;
    CHECK(WkwdfxFlatLayout(view(image), &flat));
    CHECK(flat.size == 0x3000 && !get32(flat.data + 0x98 + 64) && !get32(flat.data + 0x98 + 128));
    free((void *)flat.data);

    /* Refused: bytes after the sections that are not the certificate
     * table, a section off the alignment, overlapping sections, an
     * alignment that is not a power of two, another machine. */
    image.size = 0x810;
    CHECK(!WkwdfxFlatLayout(view(image), &flat) && !flat.data);
    image.size = 0x800;
    put32(s + 52, 0x2100);
    CHECK(!WkwdfxFlatLayout(view(image), &flat));
    put32(s + 52, 0x2000);
    put32(s + 8, 0x1100);
    CHECK(!WkwdfxFlatLayout(view(image), &flat));
    put32(s + 8, 0x180);
    put32(opt + 32, 0x1800);
    CHECK(!WkwdfxFlatLayout(view(image), &flat));
    put32(opt + 32, 0x1000);
    put16(image.data + 0x84, 0x8664);
    CHECK(!WkwdfxFlatLayout(view(image), &flat));
    put16(image.data + 0x84, 0x14c);
    CHECK(WkwdfxFlatLayout(view(image), &flat));
    free((void *)flat.data);
    free(image.data);
    puts("WKWDFX Windows 9x copy: virtual layout, certificate, checksum and refusals passed");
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
       SLOT_BAK0, SLOT_BAK1, SLOT_PROOF, SLOT_TEMP0, SLOT_TEMP1, SLOT_COUNT };

typedef struct {
    unsigned char file[SLOT_COUNT];
    int dir, has_pending;
    WkwdfxRegValue reg[WKWDFX_REG_COUNT];
    WkwdfxPending pending;
} InstallState;

static InstallState fx;
static char slot_dir[WKWDFX_PATH], slot_paths[SLOT_COUNT][WKWDFX_PATH];
static int budget, dead, swap_dest0, swap_scratch, dir_appears;
static unsigned partial_slot = SLOT_COUNT, unreadable_slot = SLOT_COUNT;
static unsigned step_number, stop_number, flushed;
static jmp_buf stopped;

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
    return 1;
}

static int fx_save_pending(void *context, const WkwdfxPending *pending)
{
    unsigned i;

    (void)context;
    if (!spend())
        return 0;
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
    return 1;
}

static void fx_step(void *context)
{
    (void)context;
    if (++step_number == stop_number)
        longjmp(stopped, 1);
}

static WkwdfxReg fx_entries[WKWDFX_REG_COUNT];
static int fx_nt;

static WkwdfxInstallIO fx_io = {
    NULL, fx_digest, fx_move, fx_exists, fx_discard, fx_flush, fx_stage_backup,
    fx_write_new, fx_make_dir, fx_remove_dir, fx_reg_get, fx_reg_put, fx_save_pending, fx_step, fx_entries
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

int main(void)
{
    legacy(7);
    legacy(9);
    modern();
    folder();
    short_optional_header();
    flat_layout();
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
    puts("WKWDFX host tests passed");
    return 0;
}
