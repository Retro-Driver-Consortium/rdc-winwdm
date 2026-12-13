/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwdfx/wkcab.h"
#include "rt/rtsha256.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

#ifdef WKCAB_CHECK
static size_t allocations, largest_allocation;

void *WkCabTestAlloc(size_t size)
{
    ++allocations;
    if (size > largest_allocation)
        largest_allocation = size;
    return malloc(size);
}
#endif

static const char *const names[] = {"text.bin", "code.bin", "rand.bin"};

typedef struct {
    unsigned count, seen;
} List;

static void visit(void *arg, const char *name)
{
    List *list = arg;
    unsigned i;

    for (i = 0; i < COUNT(names); ++i) {
        if (!strcmp(name, names[i])) {
            assert(!(list->seen & (1U << i)));
            list->seen |= 1U << i;
            break;
        }
    }
    assert(i < COUNT(names));
    ++list->count;
}

static WkwdfxBlob load(const char *dir, const char *name)
{
    char path[4096];
    int len = snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f;
    long size;
    unsigned char *data;
    WkwdfxBlob result;

    assert(len >= 0 && (size_t)len < sizeof(path));
    f = fopen(path, "rb");
    if (!f) {
        perror(path);
        exit(1);
    }
    assert(fseek(f, 0, SEEK_END) == 0);
    size = ftell(f);
    assert(size > 0);
    assert(fseek(f, 0, SEEK_SET) == 0);
    data = malloc((size_t)size);
    assert(data && fread(data, 1, (size_t)size, f) == (size_t)size);
    assert(fclose(f) == 0);
    result.data = data;
    result.size = (size_t)size;
    return result;
}

static void compare(WkwdfxBlob cab, const char *name, WkwdfxBlob expected)
{
    WkwdfxBlob actual;

    if (!WkCabRead(cab, NULL, NULL, name, &actual)) {
        fprintf(stderr, "extraction failed for %s (%lu bytes expected)\n", name, (unsigned long)expected.size);
        exit(1);
    }
    assert(actual.data && actual.size == expected.size);
    assert(!memcmp(actual.data, expected.data, expected.size));
    free((void *)actual.data);
}

static void rejected(WkwdfxBlob cab)
{
    WkwdfxBlob out = cab;

    assert(!WkCabRead(cab, NULL, NULL, "text.bin", &out));
    assert(!out.data && !out.size);
}

static void put16(unsigned char *p, unsigned value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *p, unsigned long value)
{
    put16(p, (unsigned)value);
    put16(p + 2, (unsigned)(value >> 16));
}

static void store_test(void)
{
    /* Reserve 1 header byte, 2 folder bytes and 1 byte per data block.
     * The first checksum includes a three-byte payload and the reserve. */
    unsigned char data[100] = {0};
    static const unsigned char expected_bytes[] = "abcde";
    WkwdfxBlob cab = {data, sizeof(data)};
    WkwdfxBlob expected = {expected_bytes, 5};
    List list = {0, 0};

    memcpy(data, "MSCF", 4);
    put32(data + 8, sizeof(data));
    put32(data + 16, 51);
    data[24] = 3;
    data[25] = 1;
    put16(data + 26, 1);
    put16(data + 28, 1);
    put16(data + 30, 4);
    put16(data + 36, 1);
    data[38] = 2;
    data[39] = 1;
    data[40] = 0x80;
    put32(data + 41, 77);
    put16(data + 45, 2);
    put32(data + 51, 5);
    memcpy(data + 67, "text.bin", 9);
    put32(data + 77, 0x00626225UL);
    put16(data + 81, 3);
    put16(data + 83, 3);
    data[85] = 0x45;
    memcpy(data + 86, "abc", 3);
    put16(data + 93, 2);
    put16(data + 95, 2);
    memcpy(data + 98, "de", 2);

    assert(WkCabRead(cab, visit, &list, NULL, NULL));
    assert(list.count == 1 && list.seen == 1);
    compare(cab, "TEXT.BIN", expected);
    data[85] ^= 1;
    rejected(cab);
    data[85] ^= 1;
    data[30] = 5;
    rejected(cab);
    data[30] = 6;
    rejected(cab);
    data[30] = 4;
    put16(data + 83, 32769U);
    rejected(cab);
    put16(data + 83, 3);
    put32(data + 55, 256UL * 1024 * 1024);
    rejected(cab);
    put32(data + 55, 0);
    put32(data + 51, 256UL * 1024 * 1024 + 1);
    rejected(cab);
}

static void two_frames(unsigned char *data, size_t size, unsigned type,
                       unsigned expanded)
{
    memset(data, 0, size);
    memcpy(data, "MSCF", 4);
    put32(data + 8, size);
    put32(data + 16, 44);
    data[24] = 3;
    data[25] = 1;
    put16(data + 26, 1);
    put16(data + 28, 1);
    put32(data + 36, 69);
    put16(data + 40, 2);
    put16(data + 42, type);
    put32(data + 44, expanded);
    memcpy(data + 60, "text.bin", 9);
}

static void input_limit_test(void)
{
    static unsigned char data[69 + 4096 * 18];
    unsigned char short_header[1] = {0};
    WkwdfxBlob cab = {short_header, 64UL * 1024 * 1024 + 1};
    size_t i;
#ifdef WKCAB_CHECK
    size_t before = allocations;
#endif

    /* The size must be rejected before the reader touches the header. */
    rejected(cab);

    cab.data = data;
    cab.size = sizeof(data);
    two_frames(data, sizeof(data), 0, 0);
    put32(data + 8, 64UL * 1024 * 1024 + 1);
    rejected(cab);

    /* Make each oversized table structurally fit within the cabinet. */
    put32(data + 8, sizeof(data));
    put16(data + 26, 257);
    put16(data + 28, 0);
    put16(data + 40, 0);
    {
        List list = {0, 0};

        assert(!WkCabRead(cab, visit, &list, NULL, NULL));
        assert(!list.count);
    }

    memset(data + 36, 0, sizeof(data) - 36);
    put16(data + 26, 1);
    put16(data + 28, 4097);
    memcpy(data + 60, "text.bin", 9);
    for (i = 69; i < sizeof(data); i += 18)
        data[i + 16] = 'a';
    rejected(cab);
#ifdef WKCAB_CHECK
    assert(allocations == before);
#endif
}

static void member_limit_test(void)
{
    /* One final DEFLATE block expanding to a full frame of 'A' bytes. */
    static const unsigned char packed[] = {
        'C', 'K',
        0xed, 0xc1, 0x81, 0x00, 0x00, 0x00, 0x00, 0xc3,
        0x20, 0xb6, 0xf9, 0x4b, 0x1d, 0xe4, 0x55, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0xf7,
        0x06
    };
    static const unsigned char tail[] = {'C', 'K', 1, 2, 0, 0xfd, 0xff, 'B', 'C'};
    static const unsigned char decoded[] = "AABC";
    enum { frames = 256, frame_size = 32768 };
    unsigned char data[69 + frames * (8 + sizeof(packed)) + 8 + sizeof(tail)];
    WkwdfxBlob cab = {data, sizeof(data)}, out;
    WkwdfxBlob expected = {decoded, sizeof(decoded) - 1};
    size_t i, pos = 69;
#ifdef WKCAB_CHECK
    size_t before = allocations;
#endif

    two_frames(data, sizeof(data), 1, WKCAB_MAX_MEMBER + 1);
    put16(data + 40, frames + 1);
    for (i = 0; i < frames; ++i) {
        put16(data + pos + 4, sizeof(packed));
        put16(data + pos + 6, frame_size);
        memcpy(data + pos + 8, packed, sizeof(packed));
        pos += 8 + sizeof(packed);
    }
    put16(data + pos + 4, sizeof(tail));
    put16(data + pos + 6, 2);
    memcpy(data + pos + 8, tail, sizeof(tail));
    rejected(cab);

    put32(data + 44, expected.size);
    put32(data + 48, WKCAB_MAX_MEMBER - 2);
    out = cab;
    assert(!WkCabReadLimit(cab, NULL, NULL, "text.bin", expected.size - 1, &out));
    assert(!out.data && !out.size);
#ifdef WKCAB_CHECK
    assert(allocations == before);
    largest_allocation = 0;
#endif
    assert(WkCabReadLimit(cab, NULL, NULL, "text.bin", expected.size, &out));
    assert(out.data && out.size == expected.size);
    assert(!memcmp(out.data, expected.data, expected.size));
    free((void *)out.data);
#ifdef WKCAB_CHECK
    assert(largest_allocation == frame_size);
#endif
}

static void zip_dictionary_test(void)
{
    /* RFC 1951 fixed trees. The second stream's distance-three match
     * follows just one literal, so its source starts in the first frame. */
    static const unsigned char first[] = {'C', 'K', 0x73, 0x74, 0x72, 6, 0};
    static const unsigned char second[] = {'C', 'K', 0x73, 0x84, 0x21, 0};
    static const unsigned char decoded[] = "ABCABCABCABC";
    unsigned char data[69 + 8 + sizeof(first) + 8 + sizeof(second)];
    WkwdfxBlob cab = {data, sizeof(data)};
    WkwdfxBlob expected = {decoded, sizeof(decoded) - 1};
    size_t next = 69 + 8 + sizeof(first);

    two_frames(data, sizeof(data), 1, (unsigned)expected.size);
    put16(data + 73, sizeof(first));
    put16(data + 75, 3);
    memcpy(data + 77, first, sizeof(first));
    put16(data + next + 4, sizeof(second));
    put16(data + next + 6, 9);
    memcpy(data + next + 8, second, sizeof(second));
    compare(cab, "text.bin", expected);
}

static void lzx_cross_frame_test(void)
{
    /* One verbatim block with two one-bit main symbols: A (0) and
     * a length-two, R0 match (1). The first frame ends with a match
     * that reaches one byte into frame two, which then adds another A.
     * The tree lengths occupy 376 bits before the first literal. */
    static const unsigned char first[] = {
        0x08, 0x10, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x0f, 0x22, 0x3f, 0xf5,
        0xff, 0xff, 0x00, 0xc4, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x48, 0x00, 0xff, 0x81, 0xff, 0xff,
        0xc0, 0xfb, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x3f, 0x44, 0xff, 0xff, 0x7f, 0xf9
    };
    unsigned char data[69 + 8 + 2096 + 8 + 2], decoded[32770];
    WkwdfxBlob cab = {data, sizeof(data)};
    WkwdfxBlob expected = {decoded, sizeof(decoded)};
    size_t next = 69 + 8 + 2096;

    two_frames(data, sizeof(data), 0x0f03, sizeof(decoded));
    put16(data + 73, 2096);
    put16(data + 75, 32768);
    memcpy(data + 77, first, sizeof(first));
    memset(data + 77 + sizeof(first), 0xff, 2096 - sizeof(first));
    data[next - 2] = 0x80;
    put16(data + next + 4, 2);
    put16(data + next + 6, 2);
    memset(decoded, 'A', sizeof(decoded));
    compare(cab, "text.bin", expected);

    expected.size = 4;
    put32(data + 44, expected.size);
    put32(data + 48, 32766);
#ifdef WKCAB_CHECK
    largest_allocation = 0;
#endif
    compare(cab, "text.bin", expected);
#ifdef WKCAB_CHECK
    assert(largest_allocation == 32768);
#endif
}

static void lzx_translation_test(void)
{
    /* An E8-enabled raw block split just before the history wraps.
     * The requested range starts inside the translated operand. */
    static const unsigned char header[] = {0, 0x80, 0, 0x80, 8, 0x30, 0, 1};
    static const unsigned char decoded[] = {12, 0, 0, 0};
    enum { first = 32766, second = 18, raw_header = sizeof(header) + 12 };
    unsigned char data[69 + 8 + raw_header + first + 8 + second];
    WkwdfxBlob cab = {data, sizeof(data)};
    WkwdfxBlob expected = {decoded, sizeof(decoded)};
    size_t next = 69 + 8 + raw_header + first;

    two_frames(data, sizeof(data), 0x0f03, sizeof(decoded));
    put32(data + 48, first + 3);
    put16(data + 73, raw_header + first);
    put16(data + 75, first);
    memcpy(data + 77, header, sizeof(header));
    put32(data + 77 + sizeof(header), 1);
    put32(data + 81 + sizeof(header), 1);
    put32(data + 85 + sizeof(header), 1);
    put16(data + next + 4, second);
    put16(data + next + 6, second);
    data[next + 10] = 0xe8;
    put32(data + next + 11, first + 2 + decoded[0]);
    compare(cab, "text.bin", expected);
}

static unsigned read16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static void try_damaged(WkwdfxBlob cab)
{
    WkwdfxBlob out = cab;

    if (WkCabRead(cab, NULL, NULL, names[0], &out)) {
        assert(out.data);
        free((void *)out.data);
    } else {
        assert(!out.data && !out.size);
    }
}

static void damaged(WkwdfxBlob cab)
{
    WkwdfxBlob altered;
    unsigned char *data = malloc(cab.size);
    size_t i, block;
    List list = {0, 0};

    assert(data);
    altered.data = cab.data;
    for (i = 0; i < cab.size; i += i < 160 ? 1 : 251) {
        altered.size = i;
        rejected(altered);
        assert(!WkCabRead(altered, visit, &list, NULL, NULL));
    }
    altered.size = cab.size - 1;
    rejected(altered);

    memcpy(data, cab.data, cab.size);
    altered.data = data;
    altered.size = cab.size;
    for (i = 0; i < cab.size; i += i < 180 ? 1 : 251) {
        data[i] ^= 0x80;
        try_damaged(altered);
        data[i] ^= 0x80;
    }
    /* These fixtures have one unreserved folder. Clear its checksums
     * so changed bytes also reach the decoders. */
    assert(read16(data + 26) == 1 && read16(data + 30) == 0);
    block = read16(data + 36) | (size_t)read16(data + 38) << 16;
    for (i = 0; i < read16(data + 40); ++i) {
        size_t packed = read16(data + block + 4), j;

        memset(data + block, 0, 4);
        for (j = 0; j < packed; j += j < 10 ? 1 : 4093) {
            data[block + 8 + j] ^= 0x80;
            try_damaged(altered);
            data[block + 8 + j] ^= 0x80;
        }
        block += 8 + packed;
    }
    free(data);
}

static int cab_io(void *context, WkwdfxBlob cab, WkwdfxMember visit, void *arg,
                  const char *member, WkwdfxBlob *out)
{
    (void)context;
    return WkCabRead(cab, visit, arg, member, out);
}

static int file_io(void *context, const char *path, WkwdfxBlob *out)
{
    FILE *f = fopen(path, "rb");
    long size;
    unsigned char *data;

    (void)context;
    if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
        return 0;
    data = malloc(size ? (size_t)size : 1);
    if (!data || fread(data, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        return 0;
    }
    fclose(f);
    out->data = data;
    out->size = (size_t)size;
    return 1;
}

static void free_io(void *context, WkwdfxBlob blob)
{
    (void)context;
    free((void *)blob.data);
}

static void hex(const WkwdfxBlob blob, char *out)
{
    unsigned char digest[32];
    unsigned i;

    WkSha256(blob.data, blob.size, digest);
    for (i = 0; i < 32; ++i)
        sprintf(out + 2 * i, "%02x", digest[i]);
}

/* The user's own copy of Microsoft's KMDF 1.9 coinstaller (WKCAB_COINSTALLER):
 * the reader opens its nested cabinets and gives the files of record 0071. */
static void coinstaller_test(const char *path)
{
    WkwdfxIO io = {NULL, file_io, free_io, cab_io};
    WkwdfxPair pair;
    char digest[65];

    assert(WkwdfxReadPair(&io, path, 0, &pair) == WKWDFX_OK);
    assert(pair.files[0].size == 37608 && pair.files[1].size == 444136);
    hex(pair.files[0], digest);
    assert(!strcmp(digest, "d2d9b91438d5cc4915d1e24ae2727c9210153f48cc09339351744e465fd491fd"));
    hex(pair.files[1], digest);
    assert(!strcmp(digest, "407284d3055dc11944d4ee7e4357e7cf9caf8ca40ca50633ab6fd4a82cb7eea6"));
    WkwdfxFreePair(&io, &pair);
    puts("wkcab_test: KMDF 1.9 coinstaller pair matched");
}

int main(int argc, char **argv)
{
    static const char *const fixtures[] = {
        "t-LZX-15.cab", "t-LZX-17.cab", "t-LZX-19.cab", "t-LZX-21.cab",
        "t-MSZIP-15.cab"
    };
    const char *dir = argc > 1 ? argv[1] : getenv("WKCAB_FIXTURES");
    WkwdfxBlob originals[COUNT(names)];
    unsigned i, j;

    store_test();
    zip_dictionary_test();
    lzx_cross_frame_test();
    lzx_translation_test();
    input_limit_test();
    member_limit_test();
    puts("wkcab_test: stored cabinet, decoder edge cases and rejection cases passed");
    if (!dir || !*dir) {
        puts("fixture cabinets skipped (WKCAB_FIXTURES is unset)");
        return 0;
    }
    for (i = 0; i < COUNT(names); ++i)
        originals[i] = load(dir, names[i]);
    for (i = 0; i < COUNT(fixtures); ++i) {
        List list = {0, 0};
        WkwdfxBlob cab;

        printf("wkcab_test: %s\n", fixtures[i]);
        fflush(stdout);
        cab = load(dir, fixtures[i]);
        assert(WkCabRead(cab, visit, &list, NULL, NULL));
        assert(list.count == COUNT(names) && list.seen == (1U << COUNT(names)) - 1);
        for (j = 0; j < COUNT(names); ++j)
            compare(cab, names[j], originals[j]);
        damaged(cab);
        free((void *)cab.data);
    }
    for (i = 0; i < COUNT(names); ++i)
        free((void *)originals[i].data);
    if (getenv("WKCAB_COINSTALLER"))
        coinstaller_test(getenv("WKCAB_COINSTALLER"));
    puts("wkcab_test: all fixtures passed");
    return 0;
}
