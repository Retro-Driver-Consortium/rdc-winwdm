/* Host tests for the loaded NDIS.VXD export decoder (design record 0070).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../ndis/ndisexp.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define OBJECTS 4
#define BYTES 512
#define ENTRIES 8
#define CODE 0x1000000u
#define DATA 0x2000000u
#define MORE_CODE 0x3000000u
#define HIGH_DATA 0xffffff80u

enum { LIST, ADDRS, ORDINALS, NAMES, BASE, NAMED, FUNCTIONS, MODULE, HANDLE };
static const unsigned char service[] = { 0xcd, 0x20, 0x0c, 0, 0x27, 0 };
static const WKN_EXP_ENTRY expected[] = {
    { "NdisAlpha", 13, MORE_CODE + 0x1a },
    { "NdisZeta", 42, CODE + 0x23 },
    { "Ndisalpha", 40, CODE + 0x21 }
};

typedef struct {
    WKN_EXP_OBJECT Objects[OBJECTS];
    unsigned char Bytes[OBJECTS][BYTES];
    unsigned Count;
    unsigned Blocked;
    unsigned InvalidReads;
} FIXTURE;

typedef struct {
    unsigned Arg[9];
    unsigned Site;
} REGISTRATION;

static unsigned checks, failures;

static void check(int pass, const char *what)
{
    ++checks;
    if (!pass) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", what);
    }
}

static void put32(unsigned char *p, unsigned value)
{
    unsigned i;
    for (i = 0; i < 4; ++i) p[i] = (unsigned char)(value >> (8 * i));
}

static unsigned get32(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
        ((unsigned)p[3] << 24);
}

static const unsigned char *readImage(void *context, unsigned address, unsigned length)
{
    FIXTURE *f = context;
    unsigned i, offset;
    for (i = 0; i < f->Count; ++i) {
        if (address < f->Objects[i].Start) continue;
        offset = address - f->Objects[i].Start;
        if (offset < f->Objects[i].Length && length <= f->Objects[i].Length - offset) {
            if (address <= f->Blocked && f->Blocked - address < length) return NULL;
            return f->Bytes[i] + offset;
        }
    }
    ++f->InvalidReads;
    return NULL;
}

static void object(FIXTURE *f, unsigned start, unsigned length, int code)
{
    unsigned i = f->Count++;
    f->Objects[i].Start = start;
    f->Objects[i].Length = length;
    f->Objects[i].Code = code;
}

static void push(unsigned char *code, unsigned *pos, unsigned value, int wide)
{
    if (wide) {
        code[(*pos)++] = 0x68;
        put32(code + *pos, value);
        *pos += 4;
    } else {
        code[(*pos)++] = 0x6a;
        code[(*pos)++] = (unsigned char)value;
    }
}

/* Keep this good fixture in step with ndisexp_vectors.py. */
static REGISTRATION registration(FIXTURE *f, unsigned which, unsigned pos,
    unsigned table, const char *module, unsigned base, unsigned count,
    const char *first, const char *second, unsigned list)
{
    unsigned i, args[9], start;
    unsigned char *data, *code;
    REGISTRATION call;

    data = f->Bytes[1] + table;
    code = f->Bytes[which];
    start = DATA + table;
    strcpy((char *)data + 4, module);
    strcpy((char *)data + 0x60, first);
    if (second) strcpy((char *)data + 0x70, second);
    put32(data + 0x20, start + 0x60);
    put32(data + 0x24, start + 0x70);
    data[0x30] = (unsigned char)(count - 1);
    for (i = 0; i < count; ++i)
        put32(data + 0x40 + 4 * i, f->Objects[which].Start + (which ? 0x19 : 0x21) + i);
    args[LIST] = list;
    args[ADDRS] = start + 0x40;
    args[ORDINALS] = start + 0x30;
    args[NAMES] = start + 0x20;
    args[BASE] = base;
    args[NAMED] = second ? 2 : 1;
    args[FUNCTIONS] = count;
    args[MODULE] = start + 4;
    args[HANDLE] = start + 0x50;
    for (i = 0; i < 9; ++i) {
        call.Arg[i] = pos;
        push(code, &pos, args[i], (i >= ADDRS && i <= NAMES) || i >= MODULE || (base > 127 && i == BASE));
    }
    call.Site = pos;
    memcpy(code + pos, service, sizeof(service));
    return call;
}

static void goodImage(FIXTURE *f, REGISTRATION *calls)
{
    memset(f, 0, sizeof(*f));
    object(f, CODE, BYTES, 1);
    object(f, DATA, BYTES, 0);
    object(f, MORE_CODE, BYTES, 1);
    object(f, HIGH_DATA, 128, 0);
    calls[0] = registration(f, 0, 0, 0, "nDiS.SyS", 40, 3, "NdisZeta", "Ndisalpha", 0);
    calls[1] = registration(f, 0, 100, 128, "ndis.sys.more", 90, 1, "Ignored", NULL, 0);
    calls[2] = registration(f, 2, 45, 256, "NDIS.SYS", 12, 2, "NdisAlpha", NULL, HIGH_DATA);
    f->Objects[2].Length = calls[2].Site + sizeof(service);
    memcpy(f->Bytes[1] + 0x1e0, service, sizeof(service));
}

static WKN_EXP_RESULT expectRefused(FIXTURE *f, WKN_EXP_STATUS expectedStatus, unsigned capacity,
    const char *what)
{
    WKN_EXP_ENTRY entries[ENTRIES];
    WKN_EXP_RESULT result = { 99, 99, 99, 99, 99, 99 };
    WKN_EXP_STATUS status;

    status = WkNdisReadExports(f->Objects, f->Count, readImage, f, entries, capacity, &result);
    check(status == expectedStatus, what);
    check(!result.Count && !result.HighestOrdinal && !result.LayerBase && !result.Hash,
          "refusal publishes no partial result or hash");
    check(!f->InvalidReads, "no mapping outside the objects");
    return result;
}

static WKN_EXP_RESULT expectEntries(FIXTURE *f, const WKN_EXP_ENTRY *want, unsigned count,
    unsigned layerBase, const char *what)
{
    WKN_EXP_ENTRY entries[ENTRIES];
    WKN_EXP_RESULT result;
    unsigned i, highest = 0;
    WKN_EXP_STATUS status;

    for (i = 0; i < count; ++i)
        if (want[i].Ordinal > highest) highest = want[i].Ordinal;
    status = WkNdisReadExports(f->Objects, f->Count, readImage, f, entries, count, &result);
    check(status == WKN_EXP_OK, what);
    check(!f->InvalidReads, "no mapping outside the objects");
    if (status != WKN_EXP_OK) return result;
    check(result.HighestOrdinal == highest, "highest named ordinal");
    check(result.LayerBase == layerBase, "layer ordinal base");
    check(result.Count == count, "number of exports");
    if (result.Count != count) return result;
    for (i = 0; i < count; ++i) {
        check(!strcmp(entries[i].Name, want[i].Name), "ascending export names");
        check(entries[i].Ordinal == want[i].Ordinal, "public ordinal");
        check(entries[i].Address == want[i].Address, "address indexed by ordinal");
    }
    return result;
}

static void goodCases(void)
{
    FIXTURE f;
    REGISTRATION calls[3];
    unsigned i;
    WKN_EXP_RESULT got;
    WKN_EXP_ENTRY wide = { "Wide", 70001, CODE + 0x22 };
    WKN_EXP_ENTRY zero = { "Zero", 0, CODE + 0x21 };

    goodImage(&f, calls);
    for (i = 0; i < sizeof(service); ++i) {
        unsigned char *near = f.Bytes[0] + 200 + i * sizeof(service);
        memcpy(near, service, sizeof(service));
        near[i] ^= 1;
    }
    got = expectEntries(&f, expected, 3, 43, "multiple calls, code objects and mixed-case modules");
    check(got.ScanHits == 3 && got.AcceptedCalls == 3, "counts all code calls including another module");
    check(got.Hash == 0x1504cfaeu, "FNV-1a of sorted NUL-terminated names and little-endian ordinals");
    /* A complete argument block for a different module is ignored
     * after validating its argument pointers. Its table need not be usable. */
    f.Bytes[0][calls[1].Arg[NAMED] + 1] = 2;
    expectEntries(&f, expected, 3, 43, "ignore another module's table");

    goodImage(&f, calls);
    memset(f.Bytes[0], 0, BYTES);
    f.Count = 2;
    registration(&f, 0, 64, 0, "ndis.sys", 70000, 2, "Wide", NULL, 0);
    expectEntries(&f, &wide, 1, 70002, "32-bit ordinal base");
    memset(f.Bytes[0], 0, BYTES);
    registration(&f, 0, 1, 0, "ndis.sys", 0, 3, "Zero", NULL, 0);
    f.Bytes[1][0x30] = 0;
    expectEntries(&f, &zero, 1, 3, "ordinal zero, with higher unnamed slots");

    goodImage(&f, calls);
    f.Bytes[2][calls[2].Arg[BASE] + 1] = 60;
    f.Bytes[2][calls[2].Arg[NAMED] + 1] = 0;
    expectEntries(&f, expected + 1, 2, 62, "highest table has only unnamed slots");

    memset(f.Bytes[0], 0, BYTES);
    f.Count = 2;
    registration(&f, 0, 80, 0, "ndis.sys", UINT_MAX - 2, 2, "Wide", NULL, 0);
    wide.Ordinal = UINT_MAX - 1;
    expectEntries(&f, &wide, 1, UINT_MAX, "largest representable layer base");
}

static void badCalls(void)
{
    FIXTURE f;
    REGISTRATION calls[3];
    unsigned i;
    WKN_EXP_RESULT got;
    static const unsigned pointers[] = { ADDRS, ORDINALS, NAMES, MODULE, HANDLE };

    for (i = 0; i < sizeof(pointers) / sizeof(pointers[0]); ++i) {
        goodImage(&f, calls);
        put32(f.Bytes[2] + calls[2].Arg[pointers[i]] + 1, DATA + BYTES);
        expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "argument pointer outside, after good exports");
    }
    goodImage(&f, calls);
    f.Bytes[2][calls[2].Arg[LIST] + 1] = 0x7f;
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "non-null list outside");
    goodImage(&f, calls);
    memset(f.Bytes[0], 0, BYTES);
    f.Objects[3].Start = 0x006a0010u;
    memset(f.Bytes[2], 0, BYTES);
    registration(&f, 0, 3, 0, "ndis.sys", 1, 1, "Ambiguous", NULL, 0);
    f.Bytes[0][0] = 0x68;
    f.Bytes[0][1] = 0x10;
    expectRefused(&f, WKN_EXP_PUSHES, ENTRIES, "distinct in-range argument readings");
    goodImage(&f, calls);
    f.Bytes[2][calls[2].Arg[BASE]] = 0x50;
    expectRefused(&f, WKN_EXP_PUSHES, ENTRIES, "register push between immediate arguments");
    goodImage(&f, calls);
    f.Bytes[2][calls[2].Arg[LIST]] = 0x90;
    got = expectRefused(&f, WKN_EXP_PUSHES, ENTRIES, "only eight immediate pushes");
    check(got.ScanHits == 3 && got.AcceptedCalls == 2, "counters stop at the refused call");
    goodImage(&f, calls);
    f.Bytes[0][calls[1].Arg[HANDLE]] = 0x50;
    expectRefused(&f, WKN_EXP_PUSHES, ENTRIES, "unreadable call to another module");
    goodImage(&f, calls);
    put32(f.Bytes[0] + calls[1].Arg[HANDLE] + 1, DATA + BYTES);
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "another module has an outside argument");
    goodImage(&f, calls);
    memset(f.Bytes[0], 0, BYTES);
    f.Count = 2;
    expectRefused(&f, WKN_EXP_NO_EXPORTS, ENTRIES, "no code calls, with a signature in data");
    memset(&f, 0, sizeof(f));
    expectRefused(&f, WKN_EXP_NO_EXPORTS, ENTRIES, "empty image");
    goodImage(&f, calls);
    memset(f.Bytes[0], 0, calls[0].Site + sizeof(service));
    memset(f.Bytes[2], 0, BYTES);
    expectRefused(&f, WKN_EXP_NO_EXPORTS, ENTRIES, "other-module-only image");
}

static void badTables(void)
{
    FIXTURE f;
    REGISTRATION calls[3];
    unsigned i;
    static const unsigned truncated[] = { ADDRS, ORDINALS, NAMES };
    static const unsigned lengths[] = { 12, 4, 8 };

    goodImage(&f, calls);
    put32(f.Bytes[1] + 0x24, DATA + 0x60);
    expectRefused(&f, WKN_EXP_DUPLICATE, ENTRIES, "duplicate in one table");
    goodImage(&f, calls);
    strcpy((char *)f.Bytes[1] + 0x160, "NdisZeta");
    expectRefused(&f, WKN_EXP_DUPLICATE, ENTRIES, "duplicate across tables");
    goodImage(&f, calls);
    f.Bytes[1][0x30] = 3;
    expectRefused(&f, WKN_EXP_ORDINAL, ENTRIES, "ordinal at the exclusive end");
    goodImage(&f, calls);
    f.Bytes[1][0x31] = 1;
    expectRefused(&f, WKN_EXP_ORDINAL, ENTRIES, "high byte of a 16-bit ordinal index");
    goodImage(&f, calls);
    f.Bytes[0][calls[0].Arg[NAMED] + 1] = 4;
    expectRefused(&f, WKN_EXP_TABLE, ENTRIES, "more names than functions");
    goodImage(&f, calls);
    f.Bytes[0][calls[0].Arg[FUNCTIONS] + 1] = 0xff;
    expectRefused(&f, WKN_EXP_ORDINAL, ENTRIES, "negative imm8 is sign-extended and ordinal range overflows");
    for (i = 0; i < sizeof(truncated) / sizeof(truncated[0]); ++i) {
        goodImage(&f, calls);
        put32(f.Bytes[0] + calls[0].Arg[truncated[i]] + 1, DATA + BYTES - lengths[i] + 1);
        expectRefused(&f, WKN_EXP_TABLE, ENTRIES, "truncated array");
    }
    goodImage(&f, calls);
    put32(f.Bytes[1] + 0x20, DATA + BYTES);
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "export name pointer outside");
    goodImage(&f, calls);
    put32(f.Bytes[1] + 0x20, DATA + BYTES - 1);
    f.Bytes[1][BYTES - 1] = 'x';
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "name lacks a terminator inside its object");
    goodImage(&f, calls);
    put32(f.Bytes[0] + calls[0].Arg[MODULE] + 1, DATA + BYTES - 1);
    f.Bytes[1][BYTES - 1] = 'n';
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "module lacks a terminator inside its object");
    goodImage(&f, calls);
    put32(f.Bytes[1] + 0x48, CODE + BYTES);
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "named function address outside");
    goodImage(&f, calls);
    put32(f.Bytes[1] + 0x44, CODE + BYTES);
    expectRefused(&f, WKN_EXP_POINTER, ENTRIES, "unnamed function address outside");
    goodImage(&f, calls);
    expectRefused(&f, WKN_EXP_CAPACITY, 2, "insufficient output space");

    goodImage(&f, calls);
    memset(f.Bytes[0], 0, BYTES);
    f.Count = 2;
    registration(&f, 0, 80, 0, "ndis.sys", UINT_MAX, 1, "Overflow", NULL, 0);
    expectRefused(&f, WKN_EXP_ORDINAL, ENTRIES, "highest named ordinal cannot be advanced");
    memset(f.Bytes[0], 0, BYTES);
    registration(&f, 0, 80, 0, "ndis.sys", UINT_MAX - 1, 2, "Overflow", NULL, 0);
    f.Bytes[1][0x30] = 0;
    expectRefused(&f, WKN_EXP_ORDINAL, ENTRIES, "highest unnamed ordinal cannot be advanced");
}

static void badMappings(void)
{
    FIXTURE f;
    REGISTRATION calls[3];
    WKN_EXP_ENTRY entries[ENTRIES];
    WKN_EXP_CALL_REPORT report;

    goodImage(&f, calls);
    report.Ndis = 1;
    report.Table.Count = 1;
    check(WkNdisInspectCall(NULL, calls[0].Site, readImage, &f, entries, ENTRIES,
        &report) == WKN_EXP_OBJECTS, "absent call object is refused");
    check(!report.Ndis && !report.Table.Count && !f.InvalidReads,
        "absent call object leaves an empty report and reads no bytes");
    f.Objects[3].Length = 129;
    expectRefused(&f, WKN_EXP_OBJECTS, ENTRIES, "object wraps past the address space");
    goodImage(&f, calls);
    f.Objects[3].Start = DATA + BYTES - 1;
    expectRefused(&f, WKN_EXP_OBJECTS, ENTRIES, "overlapping objects");
    goodImage(&f, calls);
    f.Blocked = MORE_CODE;
    expectRefused(&f, WKN_EXP_UNREADABLE, ENTRIES, "code object cannot be mapped");
    goodImage(&f, calls);
    f.Blocked = DATA + 0x04;
    expectRefused(&f, WKN_EXP_UNREADABLE, ENTRIES, "module name cannot be mapped");
    goodImage(&f, calls);
    f.Blocked = DATA + 0x4b;
    expectRefused(&f, WKN_EXP_UNREADABLE, ENTRIES, "array's last byte cannot be mapped");
}

static FILE *vectors;
static int vectorBytes(void *buffer, unsigned length)
{
    return fread(buffer, 1, length, vectors) == length;
}

static int vectorWord(unsigned *word)
{
    unsigned char bytes[4];
    if (!vectorBytes(bytes, sizeof(bytes))) return 0;
    *word = get32(bytes);
    return 1;
}

static int vectorCase(void)
{
    FIXTURE f;
    WKN_EXP_ENTRY want[ENTRIES];
    char names[ENTRIES][BYTES];
    unsigned count, i, start, length, code, status, layerBase, hash;
    WKN_EXP_RESULT got;

    memset(&f, 0, sizeof(f));
    if (!vectorWord(&count) || count > OBJECTS) return 0;
    for (i = 0; i < count; ++i) {
        if (!vectorWord(&start) || !vectorWord(&length) || length > BYTES ||
            !vectorWord(&code) || code > 1 || !vectorBytes(f.Bytes[i], length)) return 0;
        object(&f, start, length, (int)code);
    }
    if (!vectorWord(&status)) return 0;
    if (status == 1) {
        got = expectRefused(&f, WKN_EXP_PUSHES, ENTRIES, "oracle could not read a call");
        check(got.ScanHits == 3 && got.AcceptedCalls == 2, "counters stop at the refused call");
        return 1;
    }
    if (status || !vectorWord(&count) || !count || count > ENTRIES ||
        !vectorWord(&layerBase) || !vectorWord(&hash)) return 0;
    for (i = 0; i < count; ++i) {
        if (!vectorWord(&want[i].Ordinal) || !vectorWord(&want[i].Address) ||
            !vectorWord(&length) || !length || length >= BYTES || !vectorBytes(names[i], length))
            return 0;
        names[i][length] = 0;
        want[i].Name = names[i];
    }
    got = expectEntries(&f, want, count, layerBase, "loaded bytes agree with the offline oracle");
    check(got.ScanHits == 3 && got.AcceptedCalls == 3, "counts all code calls including another module");
    check(got.Hash == hash, "sorted name and ordinal hash agrees with the offline oracle");
    return 1;
}

static void oracleCases(void)
{
    unsigned count, i;
    int valid;
    vectors = fopen("build/ndisexp.vectors", "rb");
    if (!vectors) {
        if (errno == ENOENT) puts("ndisexp_test: skipping oracle vectors (build/ndisexp.vectors absent)");
        else check(0, "open oracle vectors");
        return;
    }
    valid = vectorWord(&count) && count && count <= 16;
    for (i = 0; valid && i < count; ++i) valid = vectorCase();
    valid = valid && fgetc(vectors) == EOF && !ferror(vectors);
    check(valid, "complete oracle vectors file");
    fclose(vectors);
    if (valid) printf("ndisexp_test: %u oracle vectors read\n", count);
}

int main(void)
{
    goodCases();
    badCalls();
    badTables();
    badMappings();
    oracleCases();
    printf("ndisexp_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
