/* Host test of the kernel sscanf_s subset (kernel/wdmscanf.h; design record
 * 0086, amendment 6): the reference rows of qa/wdmscanf_rows.inc, the call
 * pattern of rtwlanu.sys, the bounds of the buffer forms and the refusals.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _DEFAULT_SOURCE
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wdmscanf.h"

static unsigned checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int scan(const char *input, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = wkScanS(input, format, args);
    va_end(args);
    return result;
}

typedef struct {
    const char *Input, *Format, *Spec;
    int Result;
    const char *After;
} ROW;

static const ROW rows[] = {
#include "wdmscanf_rows.inc"
};

/* The canary of the bytes past each target: nonzero, and neither fill value. */
#define GUARD 0xc3

/* One target of a row: a number of Size bytes, or a buffer passed with Room. */
typedef struct {
    int Buffer;
    unsigned Size, Room;
    unsigned char Bytes[16];
} TARGET;

static unsigned parseSpec(const char *spec, TARGET *t)
{
    unsigned n = 0;
    while (*spec) {
        char k = *spec++;
        memset(&t[n], 0, sizeof(t[n]));
        memset(t[n].Bytes, GUARD, sizeof(t[n].Bytes));
        if (k == 's' || k == 'S') {
            t[n].Buffer = 1;
            t[n].Size = t[n].Room = (unsigned)(*spec++ - '0');
            if (k == 'S') t[n].Room = (unsigned)(*spec++ - '0');
            memset(t[n].Bytes, 0x5a, t[n].Size);
        } else {
            t[n].Size = k == 'q' ? 8 : k == 'i' ? 4 : k == 'h' ? 2 : 1;
            memset(t[n].Bytes, 0xa5, t[n].Size);
        }
        ++n;
    }
    return n;
}

static int call(const ROW *row, TARGET *t, unsigned n)
{
    char shape[4] = { 0 };
    unsigned i;
    for (i = 0; i < n; ++i) shape[i] = t[i].Buffer ? 's' : 'n';
    if (!strcmp(shape, "")) return scan(row->Input, row->Format);
    if (!strcmp(shape, "n")) return scan(row->Input, row->Format, t[0].Bytes);
    if (!strcmp(shape, "nn")) return scan(row->Input, row->Format, t[0].Bytes, t[1].Bytes);
    if (!strcmp(shape, "nnn")) return scan(row->Input, row->Format, t[0].Bytes, t[1].Bytes, t[2].Bytes);
    if (!strcmp(shape, "s")) return scan(row->Input, row->Format, t[0].Bytes, t[0].Room);
    if (!strcmp(shape, "sn")) return scan(row->Input, row->Format, t[0].Bytes, t[0].Room, t[1].Bytes);
    if (!strcmp(shape, "ns")) return scan(row->Input, row->Format, t[0].Bytes, t[1].Bytes, t[1].Room);
    if (!strcmp(shape, "ss"))
        return scan(row->Input, row->Format, t[0].Bytes, t[0].Room, t[1].Bytes, t[1].Room);
    printf("row shape %s not handled\n", shape);
    return 1000;
}

/* The row's notation: a number as %x of its value, a buffer as its bytes. */
static void describe(const TARGET *t, unsigned n, char *out)
{
    unsigned i, j;
    *out = 0;
    for (i = 0; i < n; ++i) {
        if (i) strcat(out, " ");
        if (t[i].Buffer) {
            for (j = 0; j < t[i].Size; ++j) sprintf(out + strlen(out), "%02x", t[i].Bytes[j]);
        } else {
            uint64_t v = 0;
            for (j = t[i].Size; j-- > 0;) v = v << 8 | t[i].Bytes[j];
            sprintf(out + strlen(out), "%llx", (unsigned long long)v);
        }
    }
}

static void testRows(void)
{
    unsigned r, i, j;
    for (r = 0; r < sizeof(rows) / sizeof(rows[0]); ++r) {
        TARGET t[3];
        char after[128];
        unsigned n = parseSpec(rows[r].Spec, t);
        int result = call(&rows[r], t, n);
        describe(t, n, after);
        ++checks;
        /* Nothing past a target's size: the rest of each 16-byte slot keeps its canary. */
        for (i = 0; i < n; ++i)
            for (j = t[i].Size; j < sizeof(t[i].Bytes); ++j)
                if (t[i].Bytes[j] != GUARD) result = 1000;
        if (result != rows[r].Result || strcmp(after, rows[r].After)) {
            ++failures;
            printf("FAIL row %u: \"%s\" \"%s\": %d \"%s\", expected %d \"%s\"\n", r, rows[r].Input,
                rows[r].Format, result, after, rows[r].Result, rows[r].After);
        }
    }
}

/* rtwlanu.sys 1030.44 (x86, VA 0x169c9 to 0x16a19) walks a buffer of
 * comma-separated hex bytes: it skips CR, LF, space, TAB and comma, calls
 * sscanf_s(p, "%x", &value), keeps the low byte when the call gives 1 and
 * moves to the next comma (strchr), and otherwise steps one character on. */
static unsigned driverWalk(const char *text, unsigned char *out, unsigned room)
{
    const char *p = text, *end = text + strlen(text), *comma;
    unsigned n = 0;
    int value;
    while (p < end) {
        if (*p != '\r' && *p != '\n' && *p != ' ' && *p != '\t' && *p != ',') {
            value = (int)0xa5a5a5a5;
            if (scan(p, "%x", &value) == 1) {
                if (n < room) out[n] = (unsigned char)value;
                ++n;
                comma = strchr(p, ',');
                if (!comma) break;
                p = comma;
            }
        }
        ++p;
    }
    return n;
}

static void testDriverPattern(void)
{
    static const unsigned char expected[] = { 0x00, 0x1a, 0xff, 0x7f, 0x34, 0x00 };
    unsigned char out[16];
    int value = 0;
    /* The comma search crosses the line end, so 0x10 is passed over. */
    unsigned n = driverWalk("00,1A, ff,\t7F\r\n0x10,zz,1234,100", out, sizeof(out));
    CHECK(n == sizeof(expected) && !memcmp(out, expected, sizeof(expected)));
    CHECK(driverWalk("", out, sizeof(out)) == 0);
    CHECK(driverWalk(" , ,\r\n", out, sizeof(out)) == 0);
    CHECK(driverWalk("g,h", out, sizeof(out)) == 0);
    CHECK(driverWalk("5", out, sizeof(out)) == 1 && out[0] == 5);
    /* The single call: one field, the end of input, a failed field. */
    CHECK(scan("e5,", "%x", &value) == 1 && value == 0xe5);
    CHECK(scan("", "%x", &value) == WK_SCAN_EOF && value == 0xe5);
    CHECK(scan(",", "%x", &value) == 0 && value == 0xe5);
    CHECK(scan("-1", "%x", &value) == 1 && value == -1);
}

static void testBounds(void)
{
    char buffer[16];
    int value = 7, second = 7, position = 0;
    unsigned char set[4];

    /* No input or format is the run time's invalid parameter: EOF. */
    CHECK(scan(NULL, "%x", &value) == WK_SCAN_EOF && value == 7);
    CHECK(scan("1", NULL) == WK_SCAN_EOF);
    /* A null target stops the scan before anything is stored. */
    CHECK(scan("1 2", "%d %d", &value, (int *)NULL) == 1 && value == 1);
    CHECK(scan("ab", "%s", (char *)NULL, 4u) == 0);
    CHECK(scan("ab", "%n", (int *)NULL) == 0);
    /* Nothing is written past the size given, however long the field. */
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefghijkl", "%s", buffer, 4u) == 0 && buffer[0] == 0 &&
        !memcmp(buffer + 1, "bc\x5a\x5a\x5a\x5a\x5a", 7));
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefghijkl", "%[a-z]", buffer, 8u) == 0 && buffer[0] == 0 && buffer[7] == 0x5a);
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefgh", "%7s%n", buffer, 8u, &position) == 1 && !strcmp(buffer, "abcdefg") &&
        position == 7 && buffer[8] == 0x5a);
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefgh", "%8c", buffer, 8u) == 1 && !memcmp(buffer, "abcdefgh", 8) && buffer[8] == 0x5a);
    /* A width above the size given still stops at the size. */
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefgh", "%8s", buffer, 4u) == 0 && buffer[0] == 0 && buffer[3] == 0x5a && buffer[4] == 0x5a);
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefgh", "%8[a-z]", buffer, 4u) == 0 && buffer[0] == 0 && buffer[4] == 0x5a);
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan("abcdefgh", "%8c", buffer, 4u) == 0 && buffer[0] == 0 && buffer[4] == 0x5a);
    /* Suppressed fields take no size. */
    CHECK(scan("abc 12", "%*s %d", &value) == 1 && value == 12);
    CHECK(scan("abc 12", "%*c%*[b-c] %d", &second) == 1 && second == 12);
    /* Every byte value is either in a scan set or out of it. */
    memset(set, 0x5a, sizeof(set));
    CHECK(scan("\xff\x80" "a", "%[\x80-\xff]", (char *)set, 4u) == 1 &&
        !memcmp(set, "\xff\x80\0\x5a", 4));
    /* A very wide width saturates and does not wrap. */
    value = 0;
    CHECK(scan("123", "%99999999999999999999d", &value) == 1 && value == 123);
}

/* Input and format each end with their NUL on the last readable byte of a
 * page whose next page is inaccessible: a read past either faults. */
static void testGuardPage(void)
{
    long page = sysconf(_SC_PAGESIZE);
    char *base = mmap(NULL, (size_t)page * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    char *input, *format, buffer[16];
    int value = 7, position = 7;

    CHECK(base != MAP_FAILED);
    if (base == MAP_FAILED) return;
    CHECK(!mprotect(base + page, (size_t)page, PROT_NONE) && !mprotect(base + 3 * page, (size_t)page, PROT_NONE));
#define AT_END(where, text) (memcpy((where) - sizeof(text), text, sizeof(text)), (where) - sizeof(text))
    input = AT_END(base + page, "1a");
    format = AT_END(base + 3 * page, "%x%n");
    CHECK(scan(input, format, &value, &position) == 1 && value == 0x1a && position == 2);
    format = AT_END(base + 3 * page, "%8s");
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan(input, format, buffer, 8u) == 1 && !strcmp(buffer, "1a"));
    format = AT_END(base + 3 * page, "%8c");
    memset(buffer, 0x5a, sizeof(buffer));
    CHECK(scan(input, format, buffer, 8u) == 1 && !memcmp(buffer, "1a\x5a", 3));
    format = AT_END(base + 3 * page, "%[0-9a-z]");
    CHECK(scan(input, format, buffer, 8u) == 1 && !strcmp(buffer, "1a"));
    format = AT_END(base + 3 * page, "1a%x");
    CHECK(scan(input, format, &value) == WK_SCAN_EOF);
    format = AT_END(base + 3 * page, "%[a-");
    CHECK(scan(input, format, buffer, 8u) == 0);
    format = AT_END(base + 3 * page, "%I6");
    CHECK(scan(input, format, &value) == 0);
    format = AT_END(base + 3 * page, "%");
    CHECK(scan(input, format, &value) == 0);
    input = AT_END(base + page, "  ");
    format = AT_END(base + 3 * page, "%x ");
    CHECK(scan(input, format, &value) == WK_SCAN_EOF);
#undef AT_END
    munmap(base, (size_t)page * 4);
}

int main(void)
{
    testRows();
    testDriverPattern();
    testBounds();
    testGuardPage();
    printf("wdmscanf: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
