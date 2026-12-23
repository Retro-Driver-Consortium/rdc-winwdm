/* Host test of host/htimerres.h: the image checks over simulated kernel
 * bytes, and the steps over a simulated kernel whose NtSetTimerResolution
 * keeps a flag per process and a count, with a HAL that rounds (design
 * record 0183, sections 4.1 to 4.4). Named kernel files, none tracked here,
 * are read as well: htimerres_test NTOSKRNL.EXE ... maps each as the loader
 * does and runs the same checks over its own instructions.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "htimerres.h"

static int failures;
#define CHECK(c, name) do { if (!(c)) { ++failures; printf("FAIL %s (line %d)\n", name, __LINE__); } } while (0)

/* ------------------------------------------------------- the simulated kernel */

/* The 3.5 and 3.51 HAL's table (record 0183, section 4.1), index 1 to 15. */
static const unsigned long halTable[16] = {
    0, 10032, 20064, 30096, 40080, 50112, 60016, 70048, 80080, 89936, 100144, 110000, 120032, 130064, 139920, 149952
};
static unsigned long halMaxIndex = 10;
static unsigned long halSet(unsigned long desired)
{
    unsigned long i = desired / 10000;
    if (i > halMaxIndex) i = halMaxIndex;
    if (!i) i = 1;
    return halTable[i];
}

enum { SYSTEM, USER };
static struct {
    unsigned long Maximum, Minimum, Current, Count;
    int Flag[2];
    int Sets, Releases, Queries;
    int FailSets, FailReleases, FailQueries;
} k;

static void kernelStart(unsigned long maxIndex)
{
    memset(&k, 0, sizeof(k));
    halMaxIndex = maxIndex;
    k.Maximum = k.Current = halTable[maxIndex];
    k.Minimum = 10032;
}

static long ntSet(int process, unsigned long desired, int set, unsigned long *actual)
{
    long status = 0;
    if (!set) {
        if (!k.Flag[process]) status = WH_TIMERRES_NOT_SET;
        else {
            k.Flag[process] = 0;
            if (!--k.Count) k.Current = halSet(k.Maximum);
        }
    } else {
        if (!k.Flag[process]) { k.Flag[process] = 1; ++k.Count; }
        if (desired < k.Minimum) desired = k.Minimum;
        if (desired < k.Current) k.Current = halSet(desired);
    }
    *actual = k.Current;
    return status;
}

static long opSet(void *c, unsigned long desired, int set, unsigned long *actual)
{
    (void)c;
    if (set) {
        ++k.Sets;
        if (k.FailSets) { --k.FailSets; return (-0x3fffffffL); }
    } else {
        ++k.Releases;
        if (k.FailReleases) { --k.FailReleases; return (-0x3fffffffL); }
    }
    return ntSet(SYSTEM, desired, set, actual);
}

static long opQuery(void *c, unsigned long *max, unsigned long *min, unsigned long *cur)
{
    (void)c;
    ++k.Queries;
    if (k.FailQueries) { --k.FailQueries; return (-0x3fffffffL); }
    *max = k.Maximum; *min = k.Minimum; *cur = k.Current;
    return 0;
}

static const WH_TIMERRES_OPS ops = { NULL, opSet, opQuery };
static WH_TIMERRES s;

static void start(unsigned long maxIndex)
{
    kernelStart(maxIndex);
    memset(&s, 0, sizeof(s));
    s.Maximum = k.Maximum;
    s.Current = k.Current;
}

static unsigned long step(unsigned long desired, int set)
{
    unsigned long answer = WhTimerResStep(&s, &ops, desired, set);
    if (answer != k.Current) { ++failures; printf("FAIL answer %lu is not the kernel's %lu\n", answer, k.Current); }
    return answer;
}

/* ------------------------------------------------------------ the steps */

static void testCounting(void)
{
    start(10);
    CHECK(step(20000, 1) == 20064 && k.Sets == 1, "first set reaches the kernel");
    CHECK(step(10000, 1) == 10032 && k.Sets == 2, "the lowest wins");
    CHECK(step(50000, 1) == 10032 && k.Sets == 2, "a coarser set is counted without a call");
    CHECK(step(0, 0) == 10032 && k.Releases == 0, "nothing raised while held (1)");
    CHECK(step(0, 0) == 10032 && k.Releases == 0, "nothing raised while held (2)");
    CHECK(step(0, 0) == 100144 && k.Releases == 1 && !s.Held, "the last release");
    CHECK(step(0, 0) == 100144 && k.Releases == 1, "a release without a set changes nothing");
    CHECK(step(50000, 1) == 50112 && k.Sets == 3 && s.Count == 1 && s.Sent == 50000, "a coarser set after the last release reaches the kernel");
}

static void testRounding(void)
{
    start(10);
    CHECK(step(15000, 1) == 10032 && k.Sets == 1, "a request the HAL rounds");
    CHECK(step(15000, 1) == 10032 && k.Sets == 1, "a rounded request is not sent again");
    CHECK(step(12000, 1) == 10032 && k.Sets == 2, "a lower request is sent");
}

static void testUser(int order)
{
    unsigned long a;
    char name[80];
    start(10);
    if (order == 0) {
        ntSet(USER, 10000, 1, &a);                      /* a user holds 1 ms first */
        CHECK(step(20000, 1) == 10032, "a set beside a user's finer request");
        CHECK(step(0, 0) == 10032 && !s.Held, "the host's release leaves the user's request");
        ntSet(USER, 0, 0, &a);
    } else {
        CHECK(step(20000, 1) == 20064, "the host's set first");
        ntSet(USER, 10000, 1, &a);
        CHECK(step(30000, 1) == 10032 && k.Sets == 1, "a user's later request is in the answer");
        ntSet(USER, 0, 0, &a);
        CHECK(step(0, 0) == 10032, "the user's release does not raise the clock");
        CHECK(step(0, 0) == 100144 && !s.Held, "the host's last release");
    }
    sprintf(name, "back to the kernel's last release, order %d", order);
    CHECK(k.Current == 100144 && !k.Count, name);
}

static void testFailures(void)
{
    start(10);
    k.FailSets = 1;
    CHECK(step(20000, 1) == 100144 && !s.Held && !s.Count, "a failed set changes nothing");
    CHECK(step(20000, 1) == 20064 && s.Held && s.Count == 1, "the set again");
    k.FailReleases = 2;
    step(0, 0);
    CHECK(s.Held && !s.Count, "a failed final release leaves a release pending");
    CHECK(step(0, 0) == 20064 && s.Held && !s.Count && k.Releases == 2, "a release retries the pending release");
    k.FailReleases = 1;
    CHECK(step(50000, 1) == 20064 && s.Held && s.Count == 1 && k.Sets == 2, "a coarser set during a failed release: counted, no call");
    step(0, 0);
    CHECK(!s.Held && !s.Count && k.Current == 100144, "released after the failure clears");
    start(10);
    step(20000, 1);
    k.FailReleases = 2;
    step(0, 0);
    CHECK(step(10000, 1) == 10032 && s.Count == 1 && s.Sent == 10000 && k.Sets == 2, "a finer set during a failed release reaches the kernel");
    step(0, 0);
    CHECK(!s.Held && k.Current == 100144, "released after the finer set");
    start(10);
    step(20000, 1);
    k.FailReleases = 1;
    step(0, 0);
    CHECK(step(30000, 1) == 30096 && s.Held && s.Count == 1 && s.Sent == 30000, "a set after the failure clears: released, then set");
    start(10);
    ntSet(SYSTEM, 0, 0, &(unsigned long){0});
    s.Held = 1; s.Count = 1;
    CHECK(step(0, 0) == 100144 && !s.Held, "STATUS_TIMER_RESOLUTION_NOT_SET counts as released");
    start(10);
    step(20000, 1);
    k.FailQueries = 1;
    CHECK(WhTimerResStep(&s, &ops, 10000, 1) == 10032, "a failed query answers the set's");
}

static void testShutdown(void)
{
    start(10);
    step(20000, 1);
    s.Closed = 1;
    CHECK(step(10000, 1) == 20064 && k.Sets == 1, "no set after shutdown");
    CHECK(WhTimerResShutdownStep(&s, &ops) == 0 && !s.Held, "release at shutdown");
    CHECK(k.Releases == 1 && !k.Flag[SYSTEM] && k.Current == 100144, "the release at shutdown reaches the kernel");
    start(10);
    step(20000, 1);
    s.Closed = 1;
    k.FailReleases = 1;
    CHECK(WhTimerResShutdownStep(&s, &ops) < 0 && s.Held, "a failed release at shutdown is answered");
    /* Requests still counted when the shutdown has released. */
    start(10);
    step(20000, 1);
    step(30000, 1);
    s.Closed = 1;
    CHECK(WhTimerResShutdownStep(&s, &ops) == 0 && k.Releases == 1 && s.Count == 2, "released at shutdown with two requests counted");
    step(0, 0);
    step(0, 0);
    step(0, 0);
    CHECK(k.Releases == 1 && !s.Count && !s.Held, "no second release after the shutdown's");
    start(10);
    step(20000, 1);
    s.Closed = 1;
    k.FailReleases = 1;
    WhTimerResShutdownStep(&s, &ops);
    step(0, 0);
    CHECK(k.Releases == 2 && !s.Held && k.Current == 100144, "a release refused at shutdown tried again by the last release");
    start(10);
    s.Closed = 1;
    WhTimerResShutdownStep(&s, &ops);
    CHECK(k.Releases == 0, "nothing to release at shutdown");
    /* Overlapping calls: each order of taking the event is a serial order. */
    start(10);
    step(20000, 1);
    step(0, 0);
    CHECK(k.Current == 100144, "set then release");
    start(10);
    step(0, 0);
    step(20000, 1);
    CHECK(k.Current == 20064 && s.Count == 1, "release then set");
}

static void testSlowHal(void)
{
    start(15);
    CHECK(s.Maximum == 149952, "a HAL started at 15 ms");
    step(20000, 1);
    CHECK(step(0, 0) == 139920, "its last release answers 139920");
}

/* --------------------------------------------------------- the image */

#include "htimerres_image.h"

static const unsigned char *bytes(void *c, unsigned long rva, unsigned long n)
{
    (void)c;
    return rva < imgSize && n <= imgSize - rva ? img + rva : NULL;
}
static int executable(void *c, unsigned long rva, unsigned long n)
{
    (void)c;
    return simulatedCode(rva, n);
}

static WH_TIMERRES_IMAGE image;

static void build(const WH_TIMERRES_ROW *row)
{
    int i;
    free(img);
    img = malloc(row->Size);
    if (!img) exit(1);
    buildImage(row);
    image.Context = NULL;
    image.Base = imgBase;
    image.Size = imgSize;
    image.Bytes = bytes;
    image.Executable = executable;
    image.CloseRva = CLOSE;
    image.NtCloseRva = NTCLOSE;
    for (i = 0; i < 3; ++i) image.Routines[i] = slotRoutine(i);
    image.Descriptor = row->Descriptor ? descriptor : NULL;
}

static unsigned long word(const unsigned char *p) { return whTimerWord(p); }
/* Every byte of the code, its addresses included. */
static void testCodeBytes(const WH_TIMERRES_ROW *row)
{
    const WH_TIMERRES_CODE *codes[2] = { &row->Set, &row->Query };
    unsigned long i;
    int c, bit;
    for (c = 0; c < 2; ++c)
        for (i = 0; i < codes[c]->Length; ++i)
            for (bit = 0; bit < 8; bit += 7) {
                unsigned char *p = img + codes[c]->Rva + i;
                *p ^= (unsigned char)(1 << bit);
                CHECK(WhTimerResCheck(row, &image) == 3, c ? "a byte changed in the query routine" : "a byte changed in the set routine");
                *p ^= (unsigned char)(1 << bit);
            }
}

/* The code's place, the slots and the image's base. */
static void testPlaces(const WH_TIMERRES_ROW *row)
{
    WH_TIMERRES_CODE *codes[2] = { &testRow.Set, &testRow.Query };
    static const char *const past[2] = { "the set routine past its section", "the query routine past its section" };
    static const char *const out[2] = { "the set routine past the image", "the query routine past the image" };
    static const char *const slots[3] = { "wrong slot of the HAL", "wrong slot of the mutex taken", "wrong slot of the mutex released" };
    unsigned long entry;
    int c;
    for (c = 0; c < 2; ++c) {
        WH_TIMERRES_CODE old = *codes[c];
        noExecFrom = old.Rva + old.Length - 1; noExecTo = noExecFrom + 1;
        CHECK(WhTimerResCheck(row, &image) == 3, past[c]);
        noExecFrom = noExecTo = 0;
        entry = row->Table + 4 * (c ? row->QueryN : row->SetN);
        codes[c]->Rva = imgSize - old.Length + 1;
        put(entry, imgBase + codes[c]->Rva);
        CHECK(WhTimerResCheck(row, &image) == 3, out[c]);
        *codes[c] = old;
        put(entry, imgBase + old.Rva + 1);
        CHECK(WhTimerResCheck(row, &image) == 3, "a table entry that is not the row's routine");
        put(entry, imgBase + old.Rva);
    }
    for (c = 0; c < 3; ++c) {
        put(row->Slots[c], slotRoutine(c) + 4);
        CHECK(WhTimerResCheck(row, &image) == 3, slots[c]);
        put(row->Slots[c], slotRoutine(c));
    }
    /* The same image at another base, whole but for the code's addresses. */
    imgBase += 0x10000;
    image.Base = imgBase;
    put(row->Table + 4 * row->CloseN, imgBase + NTCLOSE);
    put(row->Table + 4 * row->SetN, imgBase + row->Set.Rva);
    put(row->Table + 4 * row->QueryN, imgBase + row->Query.Rva);
    descriptor[0] += 0x10000; descriptor[3] += 0x10000;
    CHECK(WhTimerResCheck(row, &image) == 1, "an image at another base");
    imgBase -= 0x10000;
    image.Base = imgBase;
    put(row->Table + 4 * row->CloseN, imgBase + NTCLOSE);
    put(row->Table + 4 * row->SetN, imgBase + row->Set.Rva);
    put(row->Table + 4 * row->QueryN, imgBase + row->Query.Rva);
    descriptor[0] -= 0x10000; descriptor[3] -= 0x10000;
}

static void testImage(void)
{
    static const unsigned long ids[][3] = {
        { 0x2e6a07f7, 0x000be000, 0x000bcfce }, { 0x2e6a0826, 0x000bf000, 0x000bc81d },
        { 0x2fc653bc, 0x000bbb80, 0x000cec3e }, { 0x2fc653e6, 0x000be800, 0x000cb271 },
        { 0x3255a915, 0x000d3fc0, 0x000d90d0 }, { 0x3255a937, 0x000d80c0, 0x000e76ab },
    };
    unsigned int i;
    const WH_TIMERRES_ROW *row;
    CHECK(!WhTimerResRow(0x2c51c0e8, 0x000c2000, 0x000c967a), "no row for NT 3.1");
    CHECK(!WhTimerResRow(0x337546bf, 0x000df500, 0x000e92eb), "no row for a service pack");
    row = WhTimerResRow(ids[0][0], ids[0][1], ids[0][2]);
    CHECK(row && row->Table == 0x9dce8 && row->SetN == 0xa2 && row->QueryN == 0x72 && row->SetStub == 0x2b004, "row 3.5");
    row = WhTimerResRow(ids[2][0], ids[2][1], ids[2][2]);
    CHECK(row && row->Table == 0x40898 && row->SetN == 0xaa && row->QueryN == 0x77 && row->SetStub == 0x1bb84, "row 3.51");
    row = WhTimerResRow(ids[4][0], ids[4][1], ids[4][2]);
    CHECK(row && row->Table == 0x47ab8 && row->SetN == 0xb1 && row->QueryN == 0x7f && row->SetStub == 0x19b8c, "row 4.0");
    for (i = 0; i < 6; ++i) {
        row = WhTimerResRow(ids[i][0], ids[i][1], ids[i][2]);
        CHECK(row != NULL, "rows");
        if (!row) continue;
        build(row);
        CHECK(WhTimerResCheck(row, &image) == 3, "other code of the same length");
        row = &testRow;
        CHECK(WhTimerResCheck(row, &image) == 0, "image checks pass");
        testCodeBytes(row);
        testPlaces(row);
        img[CLOSE + 12] = 0x0c; CHECK(WhTimerResCheck(row, &image) == 2, "wrong ZwClose stub"); img[CLOSE + 12] = 4;
        img[row->SetStub + 1] ^= 1; CHECK(WhTimerResCheck(row, &image) == 2, "wrong stub at the row's RVA"); img[row->SetStub + 1] ^= 1;
        noExecFrom = row->QueryStub; noExecTo = row->QueryStub + 1;
        CHECK(WhTimerResCheck(row, &image) == 2, "stub outside the executable sections");
        noExecFrom = noExecTo = 0;
        put(row->Table + 4 * row->CloseN, imgBase + 0x1800); CHECK(WhTimerResCheck(row, &image) == 3, "wrong table entry");
        put(row->Table + 4 * row->CloseN, imgBase + NTCLOSE);
        img[row->Table + 4 * row->Entries + 4 + row->SetN] = 8; CHECK(WhTimerResCheck(row, &image) == 3, "wrong argument entry");
        img[row->Table + 4 * row->Entries + 4 + row->SetN] = 12;
        if (row->Descriptor) {
            descriptor[2] += 1; CHECK(WhTimerResCheck(row, &image) == 3, "wrong descriptor limit"); descriptor[2] -= 1;
            image.Descriptor = NULL; CHECK(WhTimerResCheck(row, &image) == 3, "descriptor missing"); image.Descriptor = descriptor;
        } else {
            put(row->Table + 4 * row->Entries, row->Limit + 1); CHECK(WhTimerResCheck(row, &image) == 3, "wrong limit");
            put(row->Table + 4 * row->Entries, row->Limit);
        }
        CHECK(WhTimerResCheck(row, &image) == 0, "image checks pass again");
    }
    CHECK(WhTimerResCheck(NULL, &image) == 1, "no row: step 1");
}

/* ------------------------------------------------- a kernel's own file */

static unsigned char *peHeaders;

static unsigned long fileSection(unsigned long rva, unsigned long n)
{
    const unsigned char *s = peHeaders + 24 + (peHeaders[20] | peHeaders[21] << 8);
    int i, count = peHeaders[6] | peHeaders[7] << 8;
    for (i = 0; i < count; ++i, s += 40)
        if (rva >= word(s + 12) && rva + n <= word(s + 12) + (word(s + 8) ? word(s + 8) : word(s + 16)))
            return word(s + 36);
    return 0;
}
static int fileExecutable(void *c, unsigned long rva, unsigned long n)
{
    (void)c;
    return (fileSection(rva, n) & 0x20000000ul) != 0;
}
static unsigned long exported(const char *name)
{
    const unsigned char *e = img + word(peHeaders + 0x78);
    unsigned long i, n = word(e + 24);
    for (i = 0; i < n; ++i)
        if (!strcmp((const char *)img + word(img + word(e + 32) + 4 * i), name)) {
            const unsigned char *o = img + word(e + 36) + 2 * i;
            return word(img + word(e + 28) + 4 * (o[0] | (unsigned long)o[1] << 8));
        }
    return 0;
}

/* An import slot, filled as the loader fills it. */
static unsigned long bindSlot(const char *name, unsigned long routine)
{
    const unsigned char *d;
    unsigned long i, names, hint;
    for (d = img + word(peHeaders + 0x80); word(d + 12); d += 20) {
        names = word(d) ? word(d) : word(d + 16);
        for (i = 0; (hint = word(img + names + 4 * i)) != 0; ++i)
            if (!(hint & 0x80000000ul) && !strcmp((const char *)img + hint + 2, name)) {
                put(word(d + 16) + 4 * i, routine);
                return word(d + 16) + 4 * i;
            }
    }
    return 0;
}

static void testKernelFile(const char *path)
{
    static unsigned char raw[0x200000];
    const WH_TIMERRES_ROW *row;
    const unsigned char *s;
    unsigned long bytesRead, at, slot[3];
    unsigned int i, step;
    FILE *f = fopen(path, "rb");
    if (!f) { ++failures; printf("FAIL cannot open %s\n", path); return; }
    bytesRead = (unsigned long)fread(raw, 1, sizeof(raw), f);
    fclose(f);
    at = word(raw + 0x3c);
    row = WhTimerResRow(word(raw + at + 8), word(raw + at + 0x50), word(raw + at + 0x58));
    if (!row) { ++failures; printf("FAIL no row for %s\n", path); return; }
    free(img);
    imgSize = row->Size;
    img = calloc(1, imgSize);
    if (!img) exit(1);
    memcpy(img, raw, word(raw + at + 0x54));
    peHeaders = img + at;
    s = raw + at + 24 + (raw[at + 20] | raw[at + 21] << 8);
    for (i = 0; i < (unsigned int)(raw[at + 6] | raw[at + 7] << 8); ++i, s += 40) {
        unsigned long size = word(s + 16), to = word(s + 12), from = word(s + 20);
        if (from + size <= bytesRead && to + size <= imgSize) memcpy(img + to, raw + from, size);
    }
    imgBase = word(peHeaders + 0x34);
    slot[0] = bindSlot("HalSetTimeIncrement", slotRoutine(0));
    slot[1] = bindSlot("ExAcquireFastMutex", slotRoutine(1));
    slot[2] = bindSlot("ExReleaseFastMutex", slotRoutine(2));
    image.Context = NULL;
    image.Base = imgBase;
    image.Size = imgSize;
    image.Bytes = bytes;
    image.Executable = fileExecutable;
    image.CloseRva = exported("ZwClose");
    image.NtCloseRva = exported("NtClose");
    for (i = 0; i < 3; ++i) image.Routines[i] = slotRoutine((int)i);
    /* The kernel fills this one at its own start. */
    descriptor[0] = imgBase + row->Table;
    descriptor[2] = row->Limit;
    descriptor[3] = descriptor[0] + 4 * row->Entries + 4;
    image.Descriptor = row->Descriptor ? descriptor : NULL;
    step = WhTimerResCheck(row, &image);
    CHECK(slot[0] == row->Slots[0] && slot[1] == row->Slots[1] && slot[2] == row->Slots[2] && step == 0, "the kernel's own code accepted");
    testCodeBytes(row);
    for (i = 0; i < 3; ++i) {
        put(slot[i], HALSET + 4);
        CHECK(WhTimerResCheck(row, &image) == 3, "the kernel's own code with a wrong slot refused");
        put(slot[i], image.Routines[i]);
    }
    CHECK(WhTimerResCheck(row, &image) == 0, "the kernel's own code accepted again");
    printf("htimerres_test: kernel %08lx %08lx: step %u\n", row->Stamp, row->Checksum, step);
}

int main(int argc, char **argv)
{
    int i;
    testCounting();
    testRounding();
    testUser(0);
    testUser(1);
    testFailures();
    testShutdown();
    testSlowHal();
    testImage();
    for (i = 1; i < argc; ++i) testKernelFile(argv[i]);
    free(img);
    if (failures) { printf("htimerres_test: %d failed\n", failures); return 1; }
    printf("htimerres_test: passed\n");
    return 0;
}
