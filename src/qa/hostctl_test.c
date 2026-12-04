/* hostctl_test.c - HOSTCTL install's placing of STREAM.SYS (design record
 * 0033, section 3.9, question 327), run on the host: the import scan of
 * hostctl_lib.h over PE32 images built here, and the no-replace placement
 * over a fake disk that can fail a copy or a move, or put a file in the
 * drivers folder between the check and the move. It also reads hostctl.c to
 * see that its install calls the placement with the file it installed.
 * NDIS 5.1 and WDM 1.20 adoption and release run over a fake registry and
 * PE files, including exact type restoration and rollback of each failing
 * write, and the two in-use scans run over a fake registry where each key or
 * value can fail to open or read. The WDM 1.20 setting's key choice and the
 * import walk that names a module outside the allowed set are read over the
 * same synthetic images.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef HOSTCTL_LIB_SOURCE
#define HOSTCTL_LIB_SOURCE "hostctl_lib.h"
#endif
#include HOSTCTL_LIB_SOURCE

static int checks, failures;

#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; \
    printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

/* ---------------------------------------------------------------- images */

typedef struct {
    unsigned char bytes[4096];
    unsigned long size;
} Image;

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
}

/* A PE32 file: headers to 0x200, one section ".idata" at RVA 0x3000 whose raw
 * data starts at 0x200, holding descriptors for the modules named (up to
 * four, then the terminator) and their names after them. The section's RVA
 * differs from its file offset, so a scan that forgets the section table
 * fails. */
static void build(Image *im, const char **modules, int count)
{
    unsigned char *b;
    unsigned long names, i;
    memset(im, 0, sizeof(*im));
    b = im->bytes;
    b[0] = 'M'; b[1] = 'Z';
    put32(b + 0x3C, 0x80);
    memcpy(b + 0x80, "PE\0\0", 4);
    put16(b + 0x84, 0x14C);
    put16(b + 0x86, 1);                      /* one section */
    put16(b + 0x94, 224);                    /* optional header size */
    put16(b + 0x98, 0x10B);
    put32(b + 0x98 + 92, 16);                /* NumberOfRvaAndSizes */
    put32(b + 0x98 + 104, 0x3000);           /* import directory */
    put32(b + 0x98 + 108, (unsigned long)(count + 1) * 20);
    memcpy(b + 0x98 + 224, ".idata", 6);     /* section header at 0x178 */
    put32(b + 0x178 + 8, 0x800);
    put32(b + 0x178 + 12, 0x3000);
    put32(b + 0x178 + 16, 0x600);
    put32(b + 0x178 + 20, 0x200);
    names = 0x200 + (unsigned long)(count + 1) * 20;
    for (i = 0; i < (unsigned long)count; ++i) {
        put32(b + 0x200 + i * 20 + 12, 0x3000 + (names - 0x200));
        strcpy((char *)b + names, modules[i]);
        names += strlen(modules[i]) + 1;
    }
    im->size = 0x200 + 0x600;
}

static void imports(void)
{
    static const char *one[] = {"ntoskrnl.exe"};
    static const char *two[] = {"ntoskrnl.exe", "stream.sys"};
    static const char *upper[] = {"HAL.dll", "STREAM.SYS", "ks.sys"};
    static const char *near[] = {"stream.sys.x", "streams.sys", "stream.sy", "xstream.sys"};
    Image im;
    int cut;
    build(&im, two, 2);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    CHECK(HcImportsModule(im.bytes, im.size, "ks.sys") == 0);
    build(&im, upper, 3);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);      /* case does not matter */
    CHECK(HcImportsModule(im.bytes, im.size, "ks.sys") == 1);
    CHECK(HcImportsModule(im.bytes, im.size, "portcls.sys") == 0);
    build(&im, one, 1);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);
    build(&im, near, 4);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);      /* whole names only */
    build(&im, two, 0);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);      /* an empty table */

    /* No import directory: the header says fewer than two directory entries, or the entry is empty. */
    build(&im, two, 2);
    put32(im.bytes + 0x98 + 92, 1);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);
    build(&im, two, 2);
    put32(im.bytes + 0x98 + 104, 0);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);

    /* Images that are not PE32 or that run past their end are refused, never read past. */
    build(&im, two, 2);
    im.bytes[0] = 'Z';
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put16(im.bytes + 0x98, 0x20B);           /* PE32+ */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x3C, 0xFFFFFFF0UL);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    memcpy(im.bytes + 0x80, "NE\0\0", 4);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x98 + 104, 0x9000);    /* the directory is in no section */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x200 + 12, 0x9000);    /* a name outside every section */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    for (cut = 0; cut < 0x300; cut += 7) {   /* every truncation answers, none reads past the end */
        Image copy;
        build(&copy, two, 2);
        {
            int r = HcImportsModule(copy.bytes, (unsigned long)cut, "stream.sys");
            CHECK(r == -1 || r == 0 || r == 1);
            if (cut < 0x254) CHECK(r != 1);        /* the name's end is at 0x253 */
        }
    }
    build(&im, two, 2);                      /* a name cut off in the middle is not read on */
    CHECK(HcImportsModule(im.bytes, 0x24E, "stream.sys") == -1);
    CHECK(HcImportsModule(im.bytes, 0x253, "stream.sys") == -1);
    CHECK(HcImportsModule(im.bytes, 0x254, "stream.sys") == -1);   /* the raw data is cut short at any size below 0x800 */
    put32(im.bytes + 0x178 + 16, 0x54);      /* with the raw data ending at 0x254, a file of that size is whole */
    CHECK(HcImportsModule(im.bytes, 0x254, "stream.sys") == 1);
    /* The directory must include its all-zero terminator, even after a matching import. */
    build(&im, two, 2);
    put32(im.bytes + 0x98 + 108, 20);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    put32(im.bytes + 0x98 + 108, 39);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    put32(im.bytes + 0x98 + 108, 40);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x200 + 40, 1);          /* a zero name alone is not a terminator */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);

    /* The loader maps a section over its virtual size: the raw bytes first, zeros after. A name that
     * ends in the zero tail is whole (its NUL is the tail's), one the section does not map to its
     * end is not read on into what follows. The name "stream.sys" is at 0x249 and its NUL at 0x253. */
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 16, 0x54);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    put32(im.bytes + 0x178 + 16, 0x53);      /* the NUL is the first byte of the zero tail */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    put32(im.bytes + 0x178 + 16, 0x4E);      /* the raw data ends inside the name: the tail's zeros end it */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 8, 0x53);       /* the section maps up to the name's last letter, not its NUL */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    put32(im.bytes + 0x178 + 8, 0x54);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    CHECK(HcImportsModule(im.bytes, 0x254, "stream.sys") == 1);     /* raw size past the virtual size: only the mapped part must be in the file */
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 8, 0x30);       /* the descriptors are mapped, the names are not */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 8, 0x1E);       /* the second descriptor is mapped in part */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 8, 0);          /* no virtual size: the raw size is the extent */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    put32(im.bytes + 0x178 + 16, 0x53);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);                      /* the file cut inside the raw data: never read as zeros */
    CHECK(HcImportsModule(im.bytes, 0x253, "stream.sys") == -1);
    put32(im.bytes + 0x178 + 16, 0x50);
    CHECK(HcImportsModule(im.bytes, 0x250, "stream.sys") == 0);      /* the raw data ends first: a whole file */

    /* Bounds on the work: more sections than a Windows image has, a name with no end, addresses
     * that would wrap past 32 bits. */
    build(&im, two, 2);
    put16(im.bytes + 0x86, 97);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x98 + 104, 0xFFFFFFF0UL);              /* a descriptor that would wrap */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x200 + 12, 0xFFFFFFFCUL);              /* a name that would wrap */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    memset(im.bytes + 0x249, 'a', 300);                      /* a long name: no match, and the compare stops at the shorter name */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);

    build(&im, two, 2);                      /* a table with no terminator is invalid */
    {
        int i;
        for (i = 0; i < 40; ++i) put32(im.bytes + 0x200 + (unsigned long)i * 20 + 12, 0x3000 + 0x100);
        memcpy(im.bytes + 0x300, "other.sys", 10);
        put32(im.bytes + 0x98 + 108, 40 * 20);
        CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    }
}

/* HOSTCTL wdm120's key choice: the host's service key on NT, the kit's
 * settings key on 2000, where the host IOCTL does not apply. */
static void wdm120Key(void)
{
    const char *key;
    CHECK(HcWdm120Key(3, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(HcWdm120Key(4, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(HcWdm120Key(5, &key) == 0 && !strcmp(key, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    CHECK(HcWdm120Key(6, &key) == 0 && !strcmp(key, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
}

/* HOSTCTL wdm120 placed's answer from the kit's record (record 0039,
 * section 3.2): absent is none, a record of 2 with a count 0 to 3 is 100 +
 * the count, anything unreadable or out of form unsure. */
static void wdm120PlacedCases(void)
{
    HcDword rec = { 1, 4, 4, 2 }, cnt = { 1, 4, 4, 3 }, d;
    CHECK(HcWdm120Placed(1, &rec, &cnt) == HC_PLACED_NONE);
    CHECK(HcWdm120Placed(-1, &rec, &cnt) == HC_PLACED_UNSURE);
    CHECK(HcWdm120Placed(0, &rec, &cnt) == HC_PLACED_BASE + 3);
    cnt.value = 4;
    CHECK(HcWdm120Placed(0, &rec, &cnt) == HC_PLACED_BASE + 4);
    cnt.value = 0;
    CHECK(HcWdm120Placed(0, &rec, &cnt) == HC_PLACED_BASE);
    cnt.value = 5;
    CHECK(HcWdm120Placed(0, &rec, &cnt) == HC_PLACED_UNSURE);
    cnt.value = 1;
    d = rec; d.found = 0;
    CHECK(HcWdm120Placed(0, &d, &cnt) == HC_PLACED_NONE);
    d = rec; d.found = -1;
    CHECK(HcWdm120Placed(0, &d, &cnt) == HC_PLACED_UNSURE);
    d = rec; d.type = 3;
    CHECK(HcWdm120Placed(0, &d, &cnt) == HC_PLACED_UNSURE);
    d = rec; d.size = 8;
    CHECK(HcWdm120Placed(0, &d, &cnt) == HC_PLACED_UNSURE);
    d = rec; d.value = 1;
    CHECK(HcWdm120Placed(0, &d, &cnt) == HC_PLACED_UNSURE);
    d = cnt; d.found = 0;
    CHECK(HcWdm120Placed(0, &rec, &d) == HC_PLACED_UNSURE);
    d = cnt; d.found = -1;
    CHECK(HcWdm120Placed(0, &rec, &d) == HC_PLACED_UNSURE);
    d = cnt; d.type = 1;
    CHECK(HcWdm120Placed(0, &rec, &d) == HC_PLACED_UNSURE);
}

/* The kit's mark taken twice: the first makes it and holds it, the second
 * finds it there and stops; a failed create stops too. */
static void wdm120MarkCases(void)
{
    int marks = 0, first, second;
    first = HcWdm120Mark(marks == 0, marks != 0); ++marks;
    second = HcWdm120Mark(marks == 0, marks != 0);
    CHECK(first == HC_MARK_MADE && second == HC_MARK_TAKEN);
    CHECK(HcWdm120Mark(0, 0) == HC_MARK_FAILED);
}

/* An uninstaller with a second party in every order of their steps. The
 * uninstaller: take the mark (stop if not made), read the kit's record,
 * scan under the record (an adopted driver: take the mark away and stop),
 * delete the stubs the record names, remove the kit with its record, take
 * the mark away. Setup: take the mark (stop if not made), write the
 * record and place the stubs, take the mark away. The adoption: take the
 * mark (stop if not made), check the stubs and write (HcWdm120 refuses
 * when one is missing), take the mark away. A step fails to take the mark
 * only through HcWdm120Mark. At the end no driver is adopted with its stubs
 * gone, no stub is left without the record that names it, and the mark is
 * not left. */
typedef struct { int mark, stubs, record, adopted, fails; int step[2], held[2], done[2], read[2]; } World;

static void uninstallStep(World *w, int who)
{
    switch (w->step[who]++) {
    case 0:
        if (HcWdm120Mark(!w->mark, w->mark) != HC_MARK_MADE) { w->done[who] = 1; return; }
        w->mark = 1; w->held[who] = 1; return;
    case 1: w->read[who] = w->record; return;
    case 2:
        if (w->read[who] && w->adopted) { w->mark = 0; w->held[who] = 0; w->done[who] = 1; }
        return;
    case 3: if (w->read[who]) w->stubs = 0; return;
    case 4:   /* the record's removal; a failure stops it, the mark given back */
        if (w->fails && who == 0) { w->mark = 0; w->held[who] = 0; w->done[who] = 1; return; }
        w->record = 0; return;
    default: w->mark = 0; w->held[who] = 0; w->done[who] = 1; return;
    }
}

static void setupStep(World *w, int who)
{
    switch (w->step[who]++) {
    case 0:
        if (HcWdm120Mark(!w->mark, w->mark) != HC_MARK_MADE) { w->done[who] = 1; return; }
        w->mark = 1; w->held[who] = 1; return;
    case 1:   /* the look for the three files: one there stops it */
        if (w->stubs) { w->mark = 0; w->held[who] = 0; w->done[who] = 1; }
        return;
    case 2:   /* the record, then the files; a file there fails the move,
               * and the cleanup, with none moved, drops the record */
        if (w->stubs) w->record = 0;
        else { w->record = 1; w->stubs = 1; }
        return;
    default: w->mark = 0; w->held[who] = 0; w->done[who] = 1; return;
    }
}

/* The first party: an uninstaller, or for kind 5 a second setup. */
static void firstStep(World *w, int kind)
{
    if (kind == 5) setupStep(w, 0);
    else uninstallStep(w, 0);
}

static void adoptStep(World *w, int who)
{
    switch (w->step[who]++) {
    case 0:
        if (HcWdm120Mark(!w->mark, w->mark) != HC_MARK_MADE) { w->done[who] = 1; return; }
        w->mark = 1; w->held[who] = 1; return;
    case 1: if (w->stubs) w->adopted = 1; return;
    default: w->mark = 0; w->held[who] = 0; w->done[who] = 1; return;
    }
}

/* A release of an adopted driver: take the mark (stop if not made), its
 * first writes (the driver no longer adopted), a later write that may fail
 * and roll them back (adopted again), take the mark away. */
static void releaseStep(World *w, int who, int fails)
{
    switch (w->step[who]++) {
    case 0:
        if (HcWdm120Mark(!w->mark, w->mark) != HC_MARK_MADE) { w->done[who] = 1; return; }
        w->mark = 1; w->held[who] = 1; return;
    case 1: w->adopted = 0; return;
    case 2: if (fails) w->adopted = 1; return;
    default: w->mark = 0; w->held[who] = 0; w->done[who] = 1; return;
    }
}

/* The second party: 0 an uninstaller, 1 an adoption, 2 a release that
 * succeeds, 3 a release that fails and is rolled back, 4 and 5 setup (5
 * with a setup as the first party too), 6 setup with an uninstaller whose
 * removal of the record fails. */
static void otherStep(World *w, int kind)
{
    if (kind == 0) uninstallStep(w, 1);
    else if (kind == 1) adoptStep(w, 1);
    else if (kind >= 4) setupStep(w, 1);
    else releaseStep(w, 1, kind == 3);
}

static void wdm120Orders(int kind)
{
    unsigned order, orders = 1u << 12;
    for (order = 0; order < orders; ++order) {
        World w;
        int i;
        memset(&w, 0, sizeof(w));
        w.stubs = w.record = kind < 4;
        w.fails = kind == 6;
        w.adopted = kind == 2 || kind == 3;
        for (i = 0; i < 12 && !(w.done[0] && w.done[1]); ++i) {
            int who = (order >> i) & 1;
            if (w.done[who]) who = !who;
            if (who == 0) firstStep(&w, kind);
            else otherStep(&w, kind);
        }
        while (!w.done[0]) firstStep(&w, kind);
        while (!w.done[1]) otherStep(&w, kind);
        CHECK(!(w.adopted && !w.stubs));
        CHECK(!(w.stubs && !w.record));
        CHECK(w.mark == 0);
    }
}

static void wdm120Interleave(void)
{
    int kind;
    for (kind = 0; kind <= 6; ++kind) wdm120Orders(kind);
}

/* The import walk and the first-import-outside-a-list rule (record 0039,
 * section 3.2) over the same synthetic images. */
typedef struct { char names[4][32]; int count; } Walk;

static void walkVisit(void *context, const char *name)
{
    Walk *w = (Walk *)context;
    if (w->count < 4) { strcpy(w->names[w->count], name); ++w->count; }
}

static void foreignImports(void)
{
    static const char *allowed[] = {"ntoskrnl.exe", "hal.dll", "usbd.sys"};
    static const char *all[] = {"ntoskrnl.exe", "hal.dll", "usbd.sys"};
    static const char *upper[] = {"NTOSKRNL.EXE", "HAL.DLL", "USBD.SYS"};
    static const char *withStream[] = {"ntoskrnl.exe", "stream.sys"};
    static const char *fourth[] = {"ntoskrnl.exe", "hal.dll", "usbd.sys", "stream.sys"};
    Image im;
    Walk w;
    char out[32];

    /* Every imported module named, in order and lower-cased. */
    build(&im, upper, 3);
    memset(&w, 0, sizeof(w));
    CHECK(HcWalkImports(im.bytes, im.size, walkVisit, &w) == 1);
    CHECK(w.count == 3);
    CHECK(!strcmp(w.names[0], "ntoskrnl.exe"));
    CHECK(!strcmp(w.names[1], "hal.dll"));
    CHECK(!strcmp(w.names[2], "usbd.sys"));

    /* Only the three allowed modules: nothing foreign. */
    build(&im, all, 3);
    CHECK(HcForeignImport(im.bytes, im.size, allowed, 3, out, sizeof(out)) == 0);
    build(&im, upper, 3);
    CHECK(HcForeignImport(im.bytes, im.size, allowed, 3, out, sizeof(out)) == 0);  /* case does not matter */
    build(&im, all, 0);
    CHECK(HcForeignImport(im.bytes, im.size, allowed, 3, out, sizeof(out)) == 0);  /* an empty table */

    /* A fourth module is named, lower-cased. */
    build(&im, withStream, 2);
    CHECK(HcForeignImport(im.bytes, im.size, allowed, 3, out, sizeof(out)) == 1);
    CHECK(!strcmp(out, "stream.sys"));
    build(&im, fourth, 4);
    CHECK(HcForeignImport(im.bytes, im.size, allowed, 3, out, sizeof(out)) == 1);
    CHECK(!strcmp(out, "stream.sys"));

    /* Images that are not PE32 or run past their end are refused. */
    build(&im, withStream, 2);
    im.bytes[0] = 'Z';
    CHECK(HcForeignImport(im.bytes, im.size, allowed, 3, out, sizeof(out)) == -1);
    build(&im, withStream, 2);
    CHECK(HcForeignImport(im.bytes, 0x24E, allowed, 3, out, sizeof(out)) == -1);   /* a name cut off */
}

/* ------------------------------------------------------------- fake disk */

#define DRIVERS "C:\\WINNT\\System32\\drivers"
#define HERE "C:\\WINWDM\\HOST"
#define DEST DRIVERS "\\STREAM.SYS"
#define UNRELATED DRIVERS "\\STREAM.TMP"
#define SRC HERE "\\STREAM.SYS"

#define NFILES 8
typedef struct {
    char path[HC_PATH_CAP];
    char data[32];
    int used;
    int readOnly;
} FakeFile;
typedef struct {
    FakeFile file[NFILES];
    int failCopy, failMove, failTemp, stuck;
    int nestAt;                              /* 1: a second placement runs inside the first's copy, 2: inside its move */
    int serial;                              /* temporary names made */
    char raceWith[32];                       /* put in the destination just before a move */
    char raceDest[HC_PATH_CAP];
    int writes;                              /* operations that wrote a path */
    char log[512];
} Disk;

static FakeFile *find(Disk *d, const char *path)
{
    int i;
    for (i = 0; i < NFILES; ++i) if (d->file[i].used && !strcmp(d->file[i].path, path)) return &d->file[i];
    return NULL;
}

static FakeFile *add(Disk *d, const char *path, const char *data)
{
    int i;
    FakeFile *f = find(d, path);
    if (!f) for (i = 0; i < NFILES && !f; ++i) if (!d->file[i].used) f = &d->file[i];
    if (!f) abort();
    f->used = 1;
    f->readOnly = 0;
    strcpy(f->path, path);
    strcpy(f->data, data);
    return f;
}

static int place(Disk *d);

static int fExists(void *c, const char *path) { return find((Disk *)c, path) != NULL; }

/* GetTempFileName: a name not in use, made as an empty file. */
static int fMakeTemp(void *c, const char *folder, char *out)
{
    Disk *d = (Disk *)c;
    strcat(d->log, "make ");
    if (d->failTemp) return 0;
    do sprintf(out, "%s\\STR%04X.TMP", folder, ++d->serial); while (find(d, out));
    add(d, out, "");
    return 1;
}

/* Files ending .TMP in the drivers folder other than the ones a case put there. */
static int tmpFiles(Disk *d)
{
    int i, n = 0;
    for (i = 0; i < NFILES; ++i)
        if (d->file[i].used && strlen(d->file[i].path) > 4 && !strcmp(d->file[i].path + strlen(d->file[i].path) - 4, ".TMP")
            && strncmp(d->file[i].path, DRIVERS "\\STR0", strlen(DRIVERS) + 5) == 0)
            ++n;
    return n;
}

static void nest(Disk *d, int at)
{
    if (d->nestAt == at) {
        d->nestAt = 0;
        place(d);
    }
}

static int fCopy(void *c, const char *from, const char *to)
{
    Disk *d = (Disk *)c;
    FakeFile *s = find(d, from);
    strcat(d->log, "copy ");
    nest(d, 1);
    if (s && d->failCopy) add(d, to, "part");          /* a failed copy may leave a part */
    if (!s || d->failCopy) return 0;
    add(d, to, s->data)->readOnly = s->readOnly;           /* CopyFile keeps the attribute */
    ++d->writes;
    return 1;
}

static int fMove(void *c, const char *from, const char *to)
{
    Disk *d = (Disk *)c;
    FakeFile *s = find(d, from);
    strcat(d->log, "move ");
    nest(d, 2);
    if (d->raceWith[0] && !strcmp(to, d->raceDest)) add(d, to, d->raceWith);
    if (!s || d->failMove || find(d, to)) return 0;          /* MoveFile: not over a file */
    add(d, to, s->data)->readOnly = s->readOnly;
    s->used = 0;
    ++d->writes;
    return 1;
}

static int fWritable(void *c, const char *path)
{
    FakeFile *f = find((Disk *)c, path);
    strcat(((Disk *)c)->log, "writable ");
    if (f) f->readOnly = 0;
    return f != NULL;
}

/* DeleteFile: a read-only file is not deleted. */
static int fRemove(void *c, const char *path)
{
    FakeFile *f = find((Disk *)c, path);
    strcat(((Disk *)c)->log, "remove ");
    if (f && (f->readOnly || ((Disk *)c)->stuck)) return 0;
    if (f) f->used = 0;
    return 1;
}

static const HcFiles ops = {NULL, fMakeTemp, fExists, fCopy, fMove, fWritable, fRemove};

static char stray[HC_PATH_CAP];                           /* what the last placement could not remove */

static int place(Disk *d)
{
    HcFiles f = ops;
    f.context = d;
    return HcPlaceLibrary(&f, DRIVERS, HERE, HC_STREAM_NAME, stray);
}

static void placement(void)
{
    Disk d;
    FakeFile *f;
    int i;

    /* None there: the kit's copy is put in, staged first, the staging name gone after. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    CHECK(place(&d) == HC_PLACED);
    f = find(&d, DEST);
    CHECK(f && !strcmp(f->data, "kit"));
    CHECK(tmpFiles(&d) == 0);
    CHECK(find(&d, SRC) != NULL);                            /* the kit's copy stays */
    CHECK(!strcmp(d.log, "make copy move ") && !stray[0]);

    /* One there: left alone, and nothing is written or even staged. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    add(&d, DEST, "theirs");
    CHECK(place(&d) == HC_PRESENT);
    CHECK(!strcmp(find(&d, DEST)->data, "theirs"));
    CHECK(d.writes == 0 && d.log[0] == 0 && tmpFiles(&d) == 0);

    /* One there, with no copy in the kit: still left alone. */
    memset(&d, 0, sizeof(d));
    add(&d, DEST, "theirs");
    CHECK(place(&d) == HC_PRESENT);
    CHECK(!strcmp(find(&d, DEST)->data, "theirs"));

    /* None there and none in the kit: reported, nothing written. */
    memset(&d, 0, sizeof(d));
    CHECK(place(&d) == HC_NO_SOURCE);
    CHECK(d.writes == 0 && !find(&d, DEST) && tmpFiles(&d) == 0);

    /* The copy fails: nothing of the library is left. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    d.failCopy = 1;
    CHECK(place(&d) == HC_FAILED);
    CHECK(!find(&d, DEST) && tmpFiles(&d) == 0);

    /* No temporary name can be made: failed, nothing written. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    d.failTemp = 1;
    CHECK(place(&d) == HC_FAILED);
    CHECK(!find(&d, DEST) && tmpFiles(&d) == 0 && d.writes == 0);

    /* The move fails with no file there: failed, the staged copy removed. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    d.failMove = 1;
    CHECK(place(&d) == HC_FAILED);
    CHECK(!find(&d, DEST) && tmpFiles(&d) == 0);

    /* A file appears between the check and the move: it is kept, ours is removed. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    strcpy(d.raceWith, "theirs");
    strcpy(d.raceDest, DEST);
    CHECK(place(&d) == HC_PRESENT);
    CHECK(!strcmp(find(&d, DEST)->data, "theirs"));
    CHECK(tmpFiles(&d) == 0);

    /* A file already named STREAM.TMP (or any temporary name) is not a staging file of ours: untouched. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    add(&d, UNRELATED, "mine");
    CHECK(place(&d) == HC_PLACED);
    CHECK(!strcmp(find(&d, DEST)->data, "kit"));
    CHECK(find(&d, UNRELATED) && !strcmp(find(&d, UNRELATED)->data, "mine"));
    CHECK(tmpFiles(&d) == 0);

    /* Two runs interleaved, the second inside the first's copy and inside its move: each stages in a file
     * of its own, one wins, the other leaves the winner and removes only its own staging file. */
    for (i = 1; i <= 2; ++i) {
        memset(&d, 0, sizeof(d));
        add(&d, SRC, "kit");
        add(&d, UNRELATED, "mine");
        d.nestAt = i;
        CHECK(place(&d) == HC_PRESENT);
        CHECK(find(&d, DEST) && !strcmp(find(&d, DEST)->data, "kit"));
        CHECK(d.serial == 2);                                /* two staging files were made, by two names */
        CHECK(tmpFiles(&d) == 0);
        CHECK(find(&d, UNRELATED) && !strcmp(find(&d, UNRELATED)->data, "mine"));
    }

    /* A read-only kit file (a CD): the copy is read-only too. Placed, the file is as the source is;
     * with the move lost to another run, its staging file is still taken away, the read-only
     * attribute cleared first, and nothing is left. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit")->readOnly = 1;
    CHECK(place(&d) == HC_PLACED);
    CHECK(find(&d, DEST) && !strcmp(find(&d, DEST)->data, "kit") && tmpFiles(&d) == 0 && !stray[0]);
    for (i = 1; i <= 2; ++i) {
        memset(&d, 0, sizeof(d));
        add(&d, SRC, "kit")->readOnly = 1;
        d.nestAt = i;
        CHECK(place(&d) == HC_PRESENT);
        CHECK(find(&d, DEST) && tmpFiles(&d) == 0 && !stray[0]);
    }
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit")->readOnly = 1;
    d.failMove = 1;
    CHECK(place(&d) == HC_FAILED);
    CHECK(tmpFiles(&d) == 0 && !find(&d, DEST) && !stray[0]);

    /* A staging file that cannot be taken away is named to the caller, the result unchanged. */
    memset(&d, 0, sizeof(d));
    add(&d, SRC, "kit");
    d.failMove = 1;
    d.stuck = 1;
    CHECK(place(&d) == HC_FAILED);
    CHECK(!strncmp(stray, DRIVERS "\\STR0", strlen(DRIVERS) + 5) && find(&d, stray) != NULL);

    /* A path too long for the buffers is refused, not overrun. */
    {
        static char longName[700];
        HcFiles fl = ops;
        memset(&d, 0, sizeof(d));
        fl.context = &d;
        memset(longName, 'x', sizeof(longName) - 1);
        CHECK(HcPlaceLibrary(&fl, longName, HERE, HC_STREAM_NAME, stray) == HC_FAILED);
        CHECK(HcPlaceLibrary(&fl, DRIVERS, longName, HC_STREAM_NAME, stray) == HC_FAILED);
    }
}

/* The staged copy is never the final name, and the move is the call that is not told to replace. */
static void source(const char *path)
{
    FILE *f = fopen(path, "rb");
    static char text[400000];
    size_t n;
    char *p;
    CHECK(f != NULL);
    if (!f) return;
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    CHECK(strstr(text, "#include \"hostctl_lib.h\""));
    p = strstr(text, "placeStreamLibrary(full);");
    CHECK(p != NULL);                                        /* install passes the file it installed */
    CHECK(strstr(text, "MoveFile(from, to)") != NULL);
    CHECK(strstr(text, "MoveFileExA(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)") != NULL);   /* the only MoveFileEx is a delete delayed to reboot */
    CHECK(strstr(text, "GetTempFileName(folder, \"STR\", 0, out)") != NULL);   /* a staging name that is ours alone */
    CHECK(strstr(text, "HcPlaceLibrary(&disk, drivers, here, HC_STREAM_NAME, stray)") != NULL);
    CHECK(strstr(text, "fileImports(driverFile, \"stream.sys\")") != NULL);
    /* The in-use scan is dispatched and holds RegEnumKey's clean end apart from
     * its failures, and RegQueryValueEx's absent value apart from its failures. */
    CHECK(strstr(text, "HcNdis51InUse(&ops, names, sizeof(names), what, sizeof(what))") != NULL);
    CHECK(strstr(text, "!stricmp(argv[2], \"inuse\")") != NULL);
    CHECK(strstr(text, "r == ERROR_NO_MORE_ITEMS ? 0 : -1") != NULL);
    CHECK(strstr(text, "r == ERROR_FILE_NOT_FOUND ? 0 : -1") != NULL);
    CHECK(strstr(text, "RegQueryValueEx(k->parameters, \"WkNdis51Image\"") != NULL);
    /* The WDM 1.20 stubs are dispatched the same way, on Windows 2000, and
     * the 2000 key choice is taken from the major version. */
    CHECK(strstr(text, "HcWdm120InUse(&ops, names, sizeof(names), what, sizeof(what))") != NULL);
    CHECK(strstr(text, "HcWdm120(&ops, drivers, release, &why)") != NULL);
    CHECK(strstr(text, "RegQueryValueEx(k->parameters, \"WkW120Image\"") != NULL);
    CHECK(strstr(text, "HcWdm120Key(GetVersion() & 0xff, &key)") != NULL);
    CHECK(strstr(text, "HcForeignImport(data, size, allowed, sizeof(allowed) / sizeof(allowed[0]), out, outCap)") != NULL);
    CHECK(strstr(text, "HcHostInstall(&hostOps, drivers, sourceDir)") != NULL);  /* install refreshes the image and makes the service */
    CHECK(strstr(text, "HcHostRegister(&hostOps, drivers, sourceDir)") != NULL); /* host register checks the service first */
    CHECK(strstr(text, "HcHostExit(") != NULL);                                 /* the command maps its result to an exit code */
    {
        const char *prefix = strstr(text, "static const char prefix[] = HOST_KEY \"\\\\Drivers\\\\\";");
        const char *limit = strstr(text, "char key[sizeof(prefix) + 255 + sizeof(\"\\\\AddReg\") - 1];");
        const char *name = strstr(text, "if (!*name || strlen(name) > 255 || strchr(name, '\\\\'))");
        const char *addReg = strstr(text, "sprintf(key, \"%s%s\\\\AddReg\", prefix, name);");
        const char *subtree = strstr(text, "result = removeInfKey(HKEY_LOCAL_MACHINE, key);");
        const char *driver = strstr(text, "key[strlen(prefix) + strlen(name)] = 0;");
        const char *remove = driver ? strstr(driver, "result = RegDeleteKey(HKEY_LOCAL_MACHINE, key);") : NULL;
        CHECK(prefix && limit && name && addReg && prefix < limit && limit < name && name < addReg);
        CHECK(addReg && subtree && driver && remove && addReg < subtree && subtree < driver && driver < remove);
    }
    /* wdm120 adopt holds the kit's mark through its checks and write, made
     * only if not there, and takes it away after. */
    CHECK(strstr(text, "disposition == REG_CREATED_NEW_KEY") != NULL &&
          strstr(text, "disposition == REG_OPENED_EXISTING_KEY") != NULL);
    {
        const char *take = strstr(text, "    held = wdm120Take(&r);");
        const char *refuse = strstr(text, "    if (held != HC_MARK_MADE) {");
        const char *apply = strstr(text, "    result = wdm120Apply(argv[3], release);");
        const char *away = strstr(text, "    r = RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY);");
        CHECK(take != NULL && refuse != NULL && apply != NULL && away != NULL &&
              take < refuse && refuse < apply && apply < away);
        /* The one call of the change, for adopt and release alike. */
        CHECK(apply != NULL && strstr(apply + 14, "wdm120Apply(argv[3]") == NULL &&
              strstr(text, "wdm120Apply(argv[3]") == apply + 13);
    }
    /* wdm120 on 2000, the bare form: a key that is not there reads as off,
     * one that cannot be opened or a value that cannot be read is reported. */
    CHECK(strstr(text, "if (result == ERROR_FILE_NOT_FOUND) { printf(\"WdmApproximate is off.\\n\"); return 0; }") != NULL);
    CHECK(strstr(text, "if (result != ERROR_SUCCESS) { printf(\"wdm120: cannot open %s, error %ld\\n\", key, result); return 1; }") != NULL);
    CHECK(strstr(text, "if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_MORE_DATA) {") != NULL);
    CHECK(strstr(text, "printf(\"WdmApproximate is %s.\\n\", configuredApproximateIn(key)") == NULL);
    /* wdm120 on 2000, on and off: only a kit key that is not there reads as
     * off; any other failure to open it is reported, before the off answer. */
    CHECK(strstr(text, "if (result != ERROR_FILE_NOT_FOUND) { printf(\"wdm120: cannot open %s, error %ld\\n\", key, result); return 1; }") != NULL &&
          strstr(text, "if (result != ERROR_FILE_NOT_FOUND) { printf(\"wdm120: cannot open") <
          strstr(text, "if (choice) { printf(\"wdm120: %s is not there;"));
}

/* ------------------------------------------------------- adoption values */
typedef struct {
    HcValue values[3];
    Image image;
    int hasDriver, hasStub, writes, failAt, readFail;
    char expected[HC_PATH_CAP], stub[HC_PATH_CAP];
} Adoption;

static int adoptRead(void *context, int which, HcValue *v)
{
    Adoption *a = (Adoption *)context;
    if (a->readFail) return -1;
    *v = a->values[which];
    return v->present;
}

static int adoptWrite(void *context, int which, const HcValue *v)
{
    Adoption *a = (Adoption *)context;
    if (++a->writes == a->failAt) return 0;
    a->values[which] = *v;
    return 1;
}

static int adoptImports(void *context, const char *path, const char *module)
{
    Adoption *a = (Adoption *)context;
    CHECK(!strcmp(path, a->expected));
    return a->hasDriver ? HcImportsModule(a->image.bytes, a->image.size, module) : -1;
}

static int adoptExists(void *context, const char *path)
{
    Adoption *a = (Adoption *)context;
    CHECK(!strcmp(path, a->stub));
    return a->hasStub;
}

static void value(HcValue *v, const char *text, unsigned long type)
{
    memset(v, 0, sizeof(*v));
    v->present = 1; v->type = type; v->size = (unsigned long)strlen(text) + 1;
    memcpy(v->data, text, v->size);
}

static HcAdoption adoptOps = {NULL, adoptRead, adoptWrite, adoptImports, adoptExists, NULL};
static void adoptionInit(Adoption *a, const char *path, int imports, unsigned long type)
{
    const char *modules[3] = {"ndis.sys"};
    unsigned count = 1;
    if (imports & 1) modules[count++] = "UsBd.SyS";
    if (imports & 2) modules[count++] = "WdFlDr.SyS";
    memset(a, 0, sizeof(*a));
    value(&a->values[0], path, type);
    build(&a->image, modules, count);
    a->hasDriver = a->hasStub = 1;
    strcpy(a->expected, DRIVERS "\\vendor.sys");
    strcpy(a->stub, DRIVERS);
    strcat(a->stub, imports & 2 ? "\\WKN51K.SYS" : imports & 1 ? "\\WKN51U.SYS" : "\\WKN51.SYS");
    adoptOps.context = a;
}

static int sameValues(const HcValue *a, const HcValue *b)
{
    int i;
    for (i = 0; i < 3; ++i) {
        if (a[i].present != b[i].present) return 0;
        if (a[i].present && (a[i].type != b[i].type || a[i].size != b[i].size ||
            memcmp(a[i].data, b[i].data, a[i].size))) return 0;
    }
    return 1;
}

static void adoption(void)
{
    static const char *paths[] = {"vendor.sys", "System32\\Drivers\\vendor.sys", "\\SystemRoot\\System32\\Drivers\\vendor.sys"};
    Adoption a;
    HcValue original[3], adopted[3];
    const char *why;
    int imports, form, type, stage;
    for (imports = 0; imports < 4; ++imports) for (form = 0; form < 3; ++form) for (type = 1; type <= 2; ++type) {
        adoptionInit(&a, paths[form], imports, (unsigned long)type);
        memcpy(original, a.values, sizeof(original));
        CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 1);
        CHECK(a.values[0].type == 2 && !strcmp((char *)a.values[0].data,
              imports & 2 ? "System32\\Drivers\\WKN51K.SYS" :
              imports & 1 ? "System32\\Drivers\\WKN51U.SYS" : "System32\\Drivers\\WKN51.SYS"));
        CHECK(a.values[1].type == (unsigned long)type && a.values[1].size == original[0].size &&
              !memcmp(a.values[1].data, original[0].data, original[0].size));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameValues(a.values, adopted));
        CHECK(HcNdis51(&adoptOps, DRIVERS, 1, &why) == 1);
        CHECK(sameValues(a.values, original));
        a.writes = 0;
        CHECK(HcNdis51(&adoptOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    }
    for (stage = 1; stage <= 3; ++stage) {
        adoptionInit(&a, paths[2], 1, 2);
        memcpy(original, a.values, sizeof(original));
        a.failAt = stage;
        CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
        CHECK(sameValues(a.values, original));
        a.failAt = a.writes = 0;
        CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 1);
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0; a.failAt = stage;
        CHECK(HcNdis51(&adoptOps, DRIVERS, 1, &why) == 0);
        CHECK(sameValues(a.values, adopted));
    }
    /* Refusals preserve every registry value and perform no writes. */
    for (imports = 2; imports < 4; ++imports) {
        adoptionInit(&a, paths[0], imports, 1);
        a.hasStub = 0;
        memcpy(original, a.values, sizeof(original));
        CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameValues(a.values, original));
    }
    adoptionInit(&a, "\\SystemRoot\\vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original));
    CHECK(!strcmp(why, "ImagePath is not a supported driver path"));
    adoptionInit(&a, paths[0], 1, 2);
    value(&a.values[2], "previous.sys", 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original));
    CHECK(!strcmp(why, "service is already adopted"));
    adoptionInit(&a, paths[0], 0, 1);
    put32(a.image.bytes + 0x98 + 108, 20);   /* only ndis.sys, no terminating descriptor */
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original));
    CHECK(!strcmp(why, "driver image cannot be read as PE32"));
    adoptionInit(&a, paths[0], 1, 1);
    a.hasStub = 0;
    memcpy(original, a.values, sizeof(original));
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original));
    a.hasStub = 1; a.hasDriver = 0;
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    a.hasDriver = 1; a.image.bytes[0] = 0;
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    a.readFail = 1;
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "System32\\Drivers\\wkn51k.sys", 0, 1);
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "System32\\Drivers\\wkn51u.sys", 0, 1);
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "\\SystemRoot\\System32\\Drivers\\WKN51.SYS", 0, 1);
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, "Other\\vendor.sys", 0, 1);
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    adoptionInit(&a, paths[0], 0, 1);
    a.values[0].data[a.values[0].size - 1] = 'x';
    CHECK(HcNdis51(&adoptOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
}

/* --------------------------------------------------- WDM 1.20 adoption */
typedef struct {
    HcValue values[6];        /* ImagePath, saved, image, Start, other saved, other image */
    Image image;
    int hasDriver, hasStub, hasSupplement, writes, failAt, failAt2, readFail, startReadFail;
    char expected[HC_PATH_CAP], stub[HC_PATH_CAP], supplement[HC_PATH_CAP];
    char foreignModule[32];
    int written[8], writtenCount;   /* the indices written, in order */
} WdmAdopt;

static int wdmAdoptRead(void *context, int which, HcValue *v)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (which == 3 && a->startReadFail) return -1;
    if (a->readFail) return -1;
    *v = a->values[which];
    return v->present;
}

static int wdmAdoptWrite(void *context, int which, const HcValue *v)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int n = ++a->writes;
    if (n == a->failAt || n == a->failAt2) return 0;
    a->values[which] = *v;
    if (a->writtenCount < 8) a->written[a->writtenCount++] = which;
    return 1;
}

static int wdmImports(void *context, const char *path, const char *module)
{
    WdmAdopt *a = (WdmAdopt *)context;
    CHECK(!strcmp(path, a->expected));
    return a->hasDriver ? HcImportsModule(a->image.bytes, a->image.size, module) : -1;
}

static int wdmExists(void *context, const char *path)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (!strcmp(path, a->supplement)) return a->hasSupplement;
    CHECK(!strcmp(path, a->stub));
    return a->hasStub;
}

static int wdmForeign(void *context, const char *path, char *out, int outCap)
{
    WdmAdopt *a = (WdmAdopt *)context;
    CHECK(!strcmp(path, a->expected));
    if (!a->foreignModule[0]) return HcImportsModule(a->image.bytes, a->image.size, "ks.sys") ? 2 : 0;
    snprintf(out, (size_t)outCap, "%s", a->foreignModule);
    return 1;
}

static HcAdoption wdmOps = {NULL, wdmAdoptRead, wdmAdoptWrite, wdmImports, wdmExists, wdmForeign};

static void wdmInit(WdmAdopt *a, const char *path, int usb, unsigned long type)
{
    static const char *modules[] = {"ntoskrnl.exe", "UsBd.SyS"};
    unsigned char start[4];
    memset(a, 0, sizeof(*a));
    value(&a->values[0], path, type);
    build(&a->image, modules, usb ? 2 : 1);
    a->hasDriver = a->hasStub = a->hasSupplement = 1;
    strcpy(a->expected, DRIVERS "\\vendor.sys");
    strcpy(a->stub, usb ? DRIVERS "\\WKW120U.SYS" : DRIVERS "\\WKW120L.SYS");
    strcpy(a->supplement, DRIVERS "\\WKW120.SYS");
    start[0] = 3; start[1] = start[2] = start[3] = 0;   /* demand start */
    a->values[3].present = 1; a->values[3].type = 4; a->values[3].size = 4;
    memcpy(a->values[3].data, start, 4);
    wdmOps.context = a;
}

static int sameValues6(const HcValue *a, const HcValue *b)
{
    int i;
    for (i = 0; i < 6; ++i) {
        if (a[i].present != b[i].present) return 0;
        if (a[i].present && (a[i].type != b[i].type || a[i].size != b[i].size ||
            memcmp(a[i].data, b[i].data, a[i].size))) return 0;
    }
    return 1;
}

static int netExists(void *context, const char *path)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (!strcmp(path, "SYSTEM\\vendor.sys")) return a->hasDriver;
    if (!strcmp(path, "SYSTEM\\vendor.sys.W51.SYS")) return a->hasSupplement;
    CHECK(!strcmp(path, "SYSTEM\\WK510007.SYS"));
    return a->hasStub;
}

static const char *netAliasName;
static int netAlias(const char *path, char *leaf, unsigned capacity)
{
    unsigned length = (unsigned)strlen(netAliasName);
    CHECK(!strcmp(path, "SYSTEM\\vendor.sys.W51.SYS"));
    if (length >= capacity) return 0;
    memcpy(leaf, netAliasName, length + 1);
    return (int)length;
}

static void netAdoption(void)
{
    HcAdoption ops = {NULL, wdmAdoptRead, wdmAdoptWrite, NULL, netExists, NULL};
    WdmAdopt a;
    HcValue original[6], adopted[6];
    const char *why;
    int i, hasVxds;

    ops.context = &a;
    for (hasVxds = 0; hasVxds <= 1; ++hasVxds) {
        memset(&a, 0, sizeof(a));
        a.hasDriver = a.hasStub = a.hasSupplement = 1;
        value(&a.values[HC_NET_DRIVER], "vendor.sys", 1);
        if (hasVxds) value(&a.values[HC_NET_VXDS], "VENDOR.SYS", 1);
        memcpy(original, a.values, sizeof(original));
        netAliasName = "VENDOR~1.SYS";
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "000x", 0, &why));
        a.hasSupplement = 0;
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) && !a.writes);
        a.hasSupplement = 1;
        netAliasName = "D:\\OTHER.SYS";
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp(why, "cannot form a DOS name for the companion"));
        netAliasName = "vendor.sys.W51.SYS";
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp(why, "cannot form a DOS name for the companion"));
        netAliasName = "VENDOR~1.SYS";
        value(&a.values[HC_NET_COMPANION], "OLD~1.SYS", 1);
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp((char *)a.values[HC_NET_COMPANION].data, "OLD~1.SYS"));
        a.values[HC_NET_COMPANION].present = 0;
        a.hasStub = 0;
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) && !a.writes);
        CHECK(!strcmp(why, "original image, companion or private stub missing from SYSTEM"));
        a.hasStub = 1;
        netAliasName = "VENDOR~1.SYS";
        value(&a.values[HC_NET_VXDS], "other.vxd,vendor.sys", 1);
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) && !a.writes);
        memcpy(a.values, original, sizeof(original));
        for (i = 1; i <= HC_NET_VALUES; ++i) {
            a.writes = 0; a.failAt = i;
            CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why));
            CHECK(sameValues6(a.values, original));
        }
        a.failAt = 0;
        CHECK(HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why) == 1);
        CHECK(!strcmp((char *)a.values[HC_NET_DRIVER].data, "WK510007.SYS"));
        CHECK(!strcmp((char *)a.values[HC_NET_VXDS].data, "WK510007.SYS"));
        CHECK(!strcmp((char *)a.values[HC_NET_IMAGE].data, "vendor.sys"));
        CHECK(a.values[HC_NET_COMPANION].present && a.values[HC_NET_COMPANION].type == 1 &&
              !strcmp((char *)a.values[HC_NET_COMPANION].data, "VENDOR~1.SYS"));
        CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 0, &why));
        memcpy(adopted, a.values, sizeof(adopted));
        for (i = 1; i <= HC_NET_VALUES; ++i) {
            a.writes = 0; a.failAt = i;
            CHECK(!HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 1, &why));
            CHECK(sameValues6(a.values, adopted));
        }
        a.failAt = 0;
        CHECK(HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 1, &why) == 1);
        CHECK(sameValues6(a.values, original));
        memcpy(a.values, adopted, sizeof(adopted));
        a.values[HC_NET_COMPANION].present = 0;
        CHECK(HcNdis51Net(&ops, netAlias, "SYSTEM", "0007", 1, &why) == 1);
        CHECK(sameValues6(a.values, original));
    }
}

static void wdm120Adoption(void)
{
    static const char *paths[3] = {"vendor.sys", "System32\\Drivers\\vendor.sys", "\\SystemRoot\\System32\\Drivers\\vendor.sys"};
    WdmAdopt a;
    HcValue original[6], adopted[6];
    const char *why;
    int usb, form, type, stage;

    for (usb = 0; usb < 2; ++usb) for (form = 0; form < 3; ++form) for (type = 1; type <= 2; ++type) {
        wdmInit(&a, paths[form], usb, (unsigned long)type);
        memcpy(original, a.values, sizeof(original));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        CHECK(a.writtenCount == 3 && a.written[0] == 1 && a.written[1] == 2 && a.written[2] == 0);
        CHECK(a.values[0].type == 2 && !strcmp((char *)a.values[0].data,
              usb ? "System32\\Drivers\\WKW120U.SYS" : "System32\\Drivers\\WKW120L.SYS"));
        CHECK(a.values[1].type == (unsigned long)type && a.values[1].size == original[0].size &&
              !memcmp(a.values[1].data, original[0].data, original[0].size));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && sameValues6(a.values, adopted));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
        CHECK(a.writtenCount == 6 && a.written[3] == 0 && a.written[4] == 2 && a.written[5] == 1);
        CHECK(sameValues6(a.values, original));
        a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    }

    /* A write failure is rolled back, adopt and release alike. */
    for (stage = 1; stage <= 3; ++stage) {
        wdmInit(&a, "\\SystemRoot\\System32\\Drivers\\vendor.sys", 1, 2);
        memcpy(original, a.values, sizeof(original));
        a.failAt = stage;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
        CHECK(sameValues6(a.values, original));
        a.failAt = a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0; a.failAt = stage;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0);
        CHECK(sameValues6(a.values, adopted));
    }

    /* A rollback whose own write fails is answered -1. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 1, 2);
    memcpy(original, a.values, sizeof(original));
    a.failAt = 2; a.failAt2 = 3;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == -1);
    CHECK(!strcmp(why, "registry write and rollback failed; check service values"));

    /* Refusals preserve every value and perform no writes. */
    wdmInit(&a, "\\SystemRoot\\vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues6(a.values, original));
    CHECK(!strcmp(why, "ImagePath is not a supported driver path"));

    /* Already adopted by the WDM 1.20 stubs, by their ImagePath or their
     * saved or image values. */
    wdmInit(&a, "System32\\Drivers\\wkw120l.sys", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "service is already adopted"));
    wdmInit(&a, "\\SystemRoot\\System32\\Drivers\\WKW120U.SYS", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    value(&a.values[1], "System32\\Drivers\\vendor.sys", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    value(&a.values[2], "vendor.sys", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);

    /* Already adopted by the NDIS 5.1 stubs, by their ImagePath or their
     * saved or image values. */
    wdmInit(&a, "System32\\Drivers\\wkn51.sys", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\WKN51K.SYS", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\WKN51U.SYS", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    value(&a.values[4], "System32\\Drivers\\vendor.sys", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    value(&a.values[5], "vendor.sys", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);

    /* Start other than system (1) or demand (3) is refused: boot (0),
     * automatic (2), disabled (4) and a value out of range. */
    {
        static const unsigned char refusedStarts[] = { 0, 2, 4, 7 };
        unsigned k;
        for (k = 0; k < sizeof(refusedStarts); ++k) {
            wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
            memset(a.values[3].data, 0, 4);
            a.values[3].data[0] = refusedStarts[k];
            CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
            CHECK(!strcmp(why, "service Start is not system (1) or demand (3)"));
        }
    }
    /* System start (1) is adopted, as demand start (3) is above. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    memset(a.values[3].data, 0, 4);
    a.values[3].data[0] = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);

    /* Start absent, not a REG_DWORD, or unreadable: refused. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.values[3].present = 0;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "service Start cannot be read as a REG_DWORD"));
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.values[3].type = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.startReadFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);

    /* The target cannot be read as PE32, or imports an unsupported module. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.hasDriver = 0;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "driver image cannot be read as PE32"));
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    strcpy(a.foreignModule, "stream.sys");
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "the driver image imports stream.sys, which is not supported"));

    /* A KS and USB camera selects the AVStream stub and releases in the same transaction. */
    {
        static const char *modules[] = { "ntoskrnl.exe", "KS.SYS", "USBD.SYS" };
        wdmInit(&a, "System32\\Drivers\\vendor.sys", 1, 1);
        build(&a.image, modules, 3);
        strcpy(a.stub, DRIVERS "\\WKW120A.SYS");
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        CHECK(!strcmp((char *)a.values[0].data, "System32\\Drivers\\WKW120A.SYS"));
        CHECK(!strcmp(why, "adopted through WKW120A.SYS; original ImagePath saved"));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
        CHECK(!strcmp((char *)a.values[0].data, "System32\\Drivers\\vendor.sys"));
        wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
        build(&a.image, modules, 2);
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    }

    /* The chosen stub or the supplement is missing. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 1, 1);
    a.hasStub = 0;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "required WKW120U.SYS is missing from System32\\Drivers"));
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.hasStub = 0;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "required WKW120L.SYS is missing from System32\\Drivers"));
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.hasSupplement = 0;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "WKW120.SYS is missing from System32\\Drivers"));

    /* Release with no saved ImagePath, or a saved value that is not a string. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "no saved WkW120OriginalImagePath"));
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    value(&a.values[1], "System32\\Drivers\\vendor.sys", 1);
    a.values[1].data[a.values[1].size - 1] = 'x';
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "saved ImagePath is not a string"));

    /* A read failure of the main values is refused without a write. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.readFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "cannot read service values"));
}

/* -------------------------------------------------------------- in-use scan */

typedef struct {
    const char *names[8];        /* the services, ended by NULL */
    int open[8];                 /* per-service openService result */
    int params[8];               /* per-service openParameters result */
    int image[8];                /* per-service readImage result */
    int path[8];                 /* per-service readImagePath result */
    const char *paths[8];        /* its ImagePath when path is 1 */
    int nextFailAt;              /* next() fails at this index, -1 never */
    unsigned at;                 /* the service being examined */
} Inuse;

static void inuseInit(Inuse *s)
{
    memset(s, 0, sizeof(*s));
    s->nextFailAt = -1;
}

static int inuseFakeNext(void *context, unsigned index, char *name, int capacity)
{
    Inuse *s = (Inuse *)context;
    s->at = index;
    if (s->nextFailAt >= 0 && (int)index == s->nextFailAt) return -1;
    if (!s->names[index]) return 0;
    snprintf(name, (size_t)capacity, "%s", s->names[index]);
    return 1;
}

static int inuseFakeOpen(void *context, const char *name)
{
    (void)name;
    return ((Inuse *)context)->open[((Inuse *)context)->at];
}

static int inuseFakePath(void *context, char *value, int capacity)
{
    Inuse *s = (Inuse *)context;
    if (s->path[s->at] == 1 && capacity > 0) snprintf(value, (size_t)capacity, "%s", s->paths[s->at]);
    return s->path[s->at];
}

static int inuseFakeParams(void *context)
{
    return ((Inuse *)context)->params[((Inuse *)context)->at];
}

static int inuseFakeImage(void *context, char *value, int capacity)
{
    Inuse *s = (Inuse *)context;
    if (s->image[s->at] == 1 && capacity > 0) strcpy(value, "vendor.sys");
    return s->image[s->at];
}

static void inuseFakeClose(void *context)
{
    (void)context;
}

static int runInuse(Inuse *s, char *names, int namesCap, char *what, int whatCap)
{
    HcInuse ops;
    ops.context = s;
    ops.next = inuseFakeNext;
    ops.openService = inuseFakeOpen;
    ops.readImagePath = inuseFakePath;
    ops.openParameters = inuseFakeParams;
    ops.readImage = inuseFakeImage;
    ops.closeKeys = inuseFakeClose;
    return HcNdis51InUse(&ops, names, namesCap, what, whatCap);
}

static void inuse(void)
{
    Inuse s;
    char names[512], what[256];
    int r;

    /* None adopted: the clean end of the services, exit 0. */
    inuseInit(&s);
    s.names[0] = "svc1"; s.names[1] = "svc2";
    s.open[0] = s.open[1] = 1;
    s.params[0] = s.params[1] = 1;
    s.image[0] = s.image[1] = 0;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && names[0] == 0 && what[0] == 0);

    /* One adopted: exit 1, its name listed. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = 1; s.image[0] = 1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "svc1"));

    /* Several adopted, a free service after them: every adopted name is
     * listed, and the scan reads every service before deciding. */
    inuseInit(&s);
    s.names[0] = "a"; s.names[1] = "b"; s.names[2] = "free";
    s.open[0] = s.open[1] = s.open[2] = 1;
    s.params[0] = s.params[1] = s.params[2] = 1;
    s.image[0] = 1; s.image[1] = 1; s.image[2] = 0;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "a b"));

    /* A service with no Parameters key is free (openParameters returns 0). */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = 0;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && what[0] == 0);

    /* An empty Parameters key is free (openParameters opens, readImage finds
     * no value). */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = 1; s.image[0] = 0;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && what[0] == 0);

    /* An enumeration error midway: exit 2, nothing taken as free. */
    inuseInit(&s);
    s.names[0] = "svc1"; s.names[1] = "svc2";
    s.open[0] = 1; s.params[0] = 1; s.image[0] = 0;
    s.nextFailAt = 1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "cannot enumerate the services"));

    /* An open error on a service key: exit 2, the service named. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = -1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "svc1: cannot open the service key"));

    /* An open error on Parameters: exit 2, the service named. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = -1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "svc1: cannot open Parameters"));

    /* A value read error: exit 2, the service named. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = 1; s.image[0] = -1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "svc1: cannot read WkNdis51Image"));

    /* An adopted miniport found after free services: exit 1, only it listed. */
    inuseInit(&s);
    s.names[0] = "free"; s.names[1] = "adopted";
    s.open[0] = s.open[1] = 1;
    s.params[0] = s.params[1] = 1;
    s.image[0] = 0; s.image[1] = 1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "adopted"));

    /* A service still pointed at a loader stub with no WkNdis51Image, as a
     * release whose undo failed half-way leaves it: adopted, exit 1. */
    inuseInit(&s);
    s.names[0] = "half"; s.names[1] = "usb";
    s.open[0] = s.open[1] = 1;
    s.path[0] = s.path[1] = 1;
    s.paths[0] = "\\SystemRoot\\System32\\Drivers\\WKN51.SYS";
    s.paths[1] = "system32\\drivers\\wkn51u.sys";
    s.names[2] = "kmdf"; s.open[2] = s.path[2] = 1;
    s.paths[2] = "system32\\drivers\\wkn51k.sys";
    s.params[0] = s.params[1] = s.params[2] = 0;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "half usb kmdf"));

    /* An ImagePath naming another driver, its Parameters empty: free. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.path[0] = 1; s.paths[0] = "System32\\Drivers\\XWKN51.SYS";
    s.params[0] = 1; s.image[0] = 0;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && names[0] == 0);

    /* An unreadable ImagePath: exit 2, the service named. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.path[0] = -1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "svc1: cannot read ImagePath"));

    /* An unreadable service after a found one: exit 2 wins over exit 1. */
    inuseInit(&s);
    s.names[0] = "adopted"; s.names[1] = "broken";
    s.open[0] = 1; s.open[1] = -1;
    s.params[0] = 1; s.image[0] = 1;
    r = runInuse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "broken: cannot open the service key"));
}

static int runWdm120InUse(Inuse *s, char *names, int namesCap, char *what, int whatCap)
{
    HcInuse ops;
    ops.context = s;
    ops.next = inuseFakeNext;
    ops.openService = inuseFakeOpen;
    ops.readImagePath = inuseFakePath;
    ops.openParameters = inuseFakeParams;
    ops.readImage = inuseFakeImage;
    ops.closeKeys = inuseFakeClose;
    return HcWdm120InUse(&ops, names, namesCap, what, whatCap);
}

static void wdm120InUse(void)
{
    Inuse s;
    char names[512], what[256];
    int r;

    /* None adopted: the clean end of the services, exit 0. */
    inuseInit(&s);
    s.names[0] = "svc1"; s.names[1] = "svc2";
    s.open[0] = s.open[1] = 1;
    s.params[0] = s.params[1] = 1;
    s.image[0] = s.image[1] = 0;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && names[0] == 0 && what[0] == 0);

    /* One adopted: exit 1, its name listed. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = 1; s.image[0] = 1;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "svc1"));

    /* A service still pointed at a loader stub with no WkW120Image, as a
     * release whose undo failed half-way leaves it: adopted, exit 1. */
    inuseInit(&s);
    s.names[0] = "half"; s.names[1] = "usb";
    s.open[0] = s.open[1] = 1;
    s.path[0] = s.path[1] = 1;
    s.paths[0] = "\\SystemRoot\\System32\\Drivers\\WKW120L.SYS";
    s.paths[1] = "system32\\drivers\\wkw120u.sys";
    s.params[0] = s.params[1] = 0;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "half usb"));
    s.paths[1] = "system32\\drivers\\wkw120a.sys";
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "half usb"));

    /* An ImagePath naming an NDIS stub is not a WDM 1.20 adoption. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.path[0] = 1; s.paths[0] = "System32\\Drivers\\WKN51.SYS";
    s.params[0] = 1; s.image[0] = 0;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_NONE && names[0] == 0);

    /* A value read error: exit 2, the service named. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.params[0] = 1; s.image[0] = -1;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "svc1: cannot read WkW120Image"));

    /* An unreadable ImagePath: exit 2, the service named. */
    inuseInit(&s);
    s.names[0] = "svc1";
    s.open[0] = 1; s.path[0] = -1;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !strcmp(what, "svc1: cannot read ImagePath"));
}

/* -------------------------------------------------- host service registration */

typedef struct {
    int copies, copyFail;
    int removed, removeFail;
    int opened, openFail;
    int created, createResult;   /* 1 made, 0 present, -1 failed */
    int stopped;
    int deleted, deleteResult;   /* 1 gone, 0 refused */
    char from[HC_PATH_CAP], dest[HC_PATH_CAP];
} Host;

static int hostCopy(void *c, const char *from, const char *to)
{
    Host *h = (Host *)c;
    ++h->copies;
    strcpy(h->from, from);
    strcpy(h->dest, to);
    return h->copyFail ? 0 : 1;
}

static int hostRemove(void *c, const char *path)
{
    Host *h = (Host *)c;
    (void)path;
    ++h->removed;
    return h->removeFail ? 0 : 1;
}

static int hostOpen(void *c, void **out)
{
    Host *h = (Host *)c;
    ++h->opened;
    *out = (void *)1;
    return h->openFail ? 0 : 1;
}

static int hostCreate(void *c, void *scm)
{
    Host *h = (Host *)c;
    (void)scm;
    ++h->created;
    return h->createResult;
}

static int hostStop(void *c, void *scm)
{
    Host *h = (Host *)c;
    (void)scm;
    ++h->stopped;
    return 1;
}

static int hostDelete(void *c, void *scm)
{
    Host *h = (Host *)c;
    (void)scm;
    ++h->deleted;
    return h->deleteResult;
}

static void hostClose(void *c, void *handle)
{
    (void)c;
    (void)handle;
}

static HcHost hostOps = {NULL, hostCopy, hostRemove, hostOpen, hostCreate, hostStop, hostDelete, hostClose};

static void hostRegistration(void)
{
    HcHost ops = hostOps;
    Host h;

    ops.context = &h;

    /* The command's exit codes: 0 made, 1 already there, 2 failed. */
    CHECK(HcHostExit(HC_HOST_CREATED) == 0);
    CHECK(HcHostExit(HC_HOST_PRESENT) == 1);
    CHECK(HcHostExit(HC_HOST_FAILED) == 2);

    /* Created: the service is made and the image copied. */
    memset(&h, 0, sizeof(h));
    h.createResult = 1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_CREATED);
    CHECK(h.copies == 1 && h.opened == 1 && h.created == 1);
    CHECK(!strcmp(h.from, HERE "\\WDMHOST.SYS") && !strcmp(h.dest, DRIVERS "\\WDMHOST.SYS"));

    /* Already there: reported, the image and the service left as found. */
    memset(&h, 0, sizeof(h));
    h.createResult = 0;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_PRESENT);
    CHECK(h.copies == 0 && h.created == 1 && h.deleted == 0);

    /* The manager could not make the service: failed, nothing copied. */
    memset(&h, 0, sizeof(h));
    h.createResult = -1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_FAILED);
    CHECK(h.created == 1 && h.copies == 0);

    /* The copy failed after the service was made: the service is taken back. */
    memset(&h, 0, sizeof(h));
    h.copyFail = 1;
    h.createResult = 1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_FAILED);
    CHECK(h.copies == 1 && h.created == 1 && h.deleted == 1);

    /* The manager could not be opened: failed, nothing touched. */
    memset(&h, 0, sizeof(h));
    h.openFail = 1;
    h.createResult = 1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_FAILED);
    CHECK(h.created == 0 && h.copies == 0);

    /* Install refreshes the image and makes the service even when a service
     * of the name is already there. */
    memset(&h, 0, sizeof(h));
    h.createResult = 0;
    CHECK(HcHostInstall(&ops, DRIVERS, HERE) == HC_HOST_PRESENT);
    CHECK(h.copies == 1 && h.created == 1);
    memset(&h, 0, sizeof(h));
    h.createResult = 1;
    CHECK(HcHostInstall(&ops, DRIVERS, HERE) == HC_HOST_CREATED);
    CHECK(h.copies == 1 && h.created == 1);

    /* Unregistered: stopped, deleted, the image removed. */
    memset(&h, 0, sizeof(h));
    h.deleteResult = 1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REMOVED);
    CHECK(h.stopped == 1 && h.deleted == 1 && h.removed == 1);

    /* Refused: the service cannot be deleted, the image is left. */
    memset(&h, 0, sizeof(h));
    h.deleteResult = 0;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REFUSED);
    CHECK(h.stopped == 1 && h.deleted == 1 && h.removed == 0);

    /* Refused: the service is gone but the image cannot be removed. */
    memset(&h, 0, sizeof(h));
    h.deleteResult = 1;
    h.removeFail = 1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REFUSED);
    CHECK(h.deleted == 1 && h.removed == 1);

    /* Refused: the manager cannot be opened, nothing is touched. */
    memset(&h, 0, sizeof(h));
    h.openFail = 1;
    h.deleteResult = 1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REFUSED);
    CHECK(h.deleted == 0 && h.removed == 0);

    /* A path too long for the buffers is refused, not overrun. */
    {
        static char longName[700];
        memset(&h, 0, sizeof(h));
        h.createResult = 1;
        memset(longName, 'x', sizeof(longName) - 1);
        CHECK(HcHostRegister(&ops, longName, HERE) == HC_HOST_FAILED);
        CHECK(HcHostRegister(&ops, DRIVERS, longName) == HC_HOST_FAILED);
    }
}

typedef struct {
    char values[13][HC_MIDI_VALUE];
    const char *failRead, *failWrite;
    int failPlace, places;
} MidiProfile;

static unsigned midiValueIndex(const char *key)
{
    if (!strcmp(key, HC_MIDI_SLOT)) return 10;
    if (!strcmp(key, HC_MIDI_PREV)) return 11;
    if (!strcmp(key, "wave")) return 12;
    return key[4] ? (unsigned)(key[4] - '0') : 0;
}

static int midiRead(void *context, const char *key, char *out, unsigned capacity)
{
    MidiProfile *p = context;
    const char *value = p->values[midiValueIndex(key)];
    if ((p->failRead && !strcmp(p->failRead, key)) || strlen(value) >= capacity) return 0;
    strcpy(out, value);
    return 1;
}

static int midiWrite(void *context, const char *key, const char *value)
{
    MidiProfile *p = context;
    if (p->failWrite && !strcmp(p->failWrite, key)) return 0;
    strcpy(p->values[midiValueIndex(key)], value ? value : "");
    return 1;
}

static int midiPlaceTest(void *context)
{
    MidiProfile *p = context;
    ++p->places;
    return !p->failPlace;
}

static void midiRegistration(void)
{
    MidiProfile fake = {0};
    HcMidiProfile profile = {&fake, midiRead, midiWrite, midiPlaceTest};
    char (*v)[HC_MIDI_VALUE] = fake.values;

    strcpy(v[0], "native.dll");
    strcpy(v[12], HC_MIDI_DLL);
    CHECK(HcMidiRegister(&profile, 0, 1, 0) == HC_MIDI_FULL);
    CHECK(!strcmp(v[0], "native.dll") && !v[10][0] && !v[11][0] && !fake.places);
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "native.dll") && !strcmp(v[1], HC_MIDI_DLL) && !strcmp(v[10], "midi1"));
    v[0][0] = 0;
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_OK && !v[0][0] && !strcmp(v[10], "midi1"));
    fake.failWrite = "midi1";
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_FAILED && v[1][0] && v[10][0]);
    fake.failWrite = NULL;
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK && !v[1][0] && !v[10][0]);
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK && !strcmp(v[12], HC_MIDI_DLL));

    CHECK(HcMidiRegister(&profile, 0, 1, 0) == HC_MIDI_OK && !strcmp(v[0], HC_MIDI_DLL));
    CHECK(HcMidiRegister(&profile, 1, 1, 0) == HC_MIDI_OK && !v[0][0]);
    strcpy(v[0], HC_MIDI_DLL);             /* An unowned value naming the same DLL. */
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK && !strcmp(v[0], HC_MIDI_DLL));
    strcpy(v[0], "native.dll");
    fake.failPlace = 1;
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_FAILED && !v[1][0] && !v[10][0]);
    fake.failPlace = 0;
    fake.failRead = "midi1";
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_FAILED && !v[1][0] && !v[10][0]);
    fake.failRead = NULL;

    /* Inject the gated policy here to test backup and recovery. */
    fake.failWrite = HC_MIDI_PREV;
    CHECK(HcMidiRegister(&profile, 0, 1, 1) == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], "native.dll") && !v[10][0] && !v[11][0]);
    fake.failWrite = "midi";
    CHECK(HcMidiRegister(&profile, 0, 1, 1) == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], "native.dll") && !v[10][0] && !v[11][0]);
    fake.failWrite = NULL;
    CHECK(HcMidiRegister(&profile, 0, 1, 1) == HC_MIDI_OK);
    CHECK(HcMidiRegister(&profile, 0, 1, 1) == HC_MIDI_OK && !strcmp(v[11], "native.dll"));
    fake.failWrite = "midi";
    CHECK(HcMidiRegister(&profile, 1, 1, 0) == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], HC_MIDI_DLL) && v[10][0] && !strcmp(v[11], "native.dll"));
    fake.failWrite = HC_MIDI_PREV;
    CHECK(HcMidiRegister(&profile, 1, 1, 0) == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], "native.dll") && v[10][0] && v[11][0]);
    fake.failWrite = NULL;
    CHECK(HcMidiRegister(&profile, 1, 1, 0) == HC_MIDI_OK && !v[10][0] && !v[11][0]);
    CHECK(HcMidiRegister(&profile, 0, 1, 1) == HC_MIDI_OK);
    strcpy(v[0], "replacement.dll");
    CHECK(HcMidiRegister(&profile, 1, 1, 0) == HC_MIDI_OK && !strcmp(v[0], "replacement.dll"));
    CHECK(!v[10][0] && !v[11][0] && !strcmp(v[12], HC_MIDI_DLL));
}


/* Substitute the profile APIs underneath the same adapter HOSTCTL uses. */
enum { ERROR_SUCCESS, ERROR_FILE_NOT_FOUND = 2, ERROR_ACCESS_DENIED = 5 };
static MidiProfile mappedProfile;
static unsigned long profileError;
static const char *oversize;

static void SetLastError(unsigned long error)
{
    profileError = error;
}

static unsigned long GetLastError(void)
{
    return profileError;
}

static unsigned long GetPrivateProfileString(const char *section, const char *key, const char *fallback,
                                             char *value, unsigned capacity, const char *file)
{
    char stored[HC_MIDI_VALUE];
    CHECK(!strcmp(section, "Drivers32") && !strcmp(file, "system.ini"));
    if (oversize && !strcmp(key, oversize)) {
        memset(value, 'x', capacity - 1);
        value[capacity - 1] = 0;
        return capacity - 1;
    }
    if (!midiRead(&mappedProfile, key, stored, sizeof(stored))) {
        SetLastError(ERROR_ACCESS_DENIED);
        strcpy(value, fallback);
    } else if (!stored[0]) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        strcpy(value, fallback);
    } else strcpy(value, stored);
    return (unsigned long)strlen(value);
}

static int WritePrivateProfileString(const char *section, const char *key, const char *value, const char *file)
{
    CHECK(!strcmp(section, "Drivers32") && !strcmp(file, "system.ini"));
    return midiWrite(&mappedProfile, key, value);
}

#include "hostctl_midi_profile.h"

static void midiMapping(void)
{
    HcMidiProfile profile = {&mappedProfile, midiProfileRead, midiProfileWrite, midiPlaceTest};
    char (*v)[HC_MIDI_VALUE] = mappedProfile.values;
    strcpy(v[0], "native.dll");
    strcpy(v[12], HC_MIDI_DLL);
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "native.dll") && !strcmp(v[1], HC_MIDI_DLL) && !strcmp(v[10], "midi1"));
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK);
    CHECK(!v[1][0] && !v[10][0] && !strcmp(v[12], HC_MIDI_DLL));

    strcpy(v[10], "wave");
    strcpy(v[11], "old.dll");
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "native.dll") && !strcmp(v[10], "wave") &&
          !strcmp(v[11], "old.dll") && !strcmp(v[12], HC_MIDI_DLL));
    oversize = HC_MIDI_SLOT;
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK && !strcmp(v[0], "native.dll"));
    oversize = NULL;

    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_OK && !strcmp(v[10], "midi1") && !v[11][0]);
    CHECK(HcMidiRegister(&profile, 1, 0, 0) == HC_MIDI_OK);
    mappedProfile.failRead = "midi";
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_FAILED && !v[10][0]);
    mappedProfile.failRead = NULL;
    oversize = "midi";
    CHECK(HcMidiRegister(&profile, 0, 0, 0) == HC_MIDI_FAILED && !v[10][0]);
    oversize = NULL;
}


/* Setup only stages the driver. Uninstall must leave the kit available when
 * its registration transaction cannot finish. */
static void midiInstaller(void)
{
    FILE *file = fopen("installer/desktop.nsi", "rb");
    static char text[100000];
    const char *uninstall, *remove, *abort, *removed, *host, *wave, *tool, *driver;
    size_t n;
    CHECK(file != NULL);
    if (!file) return;
    n = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[n] = 0;
    uninstall = strstr(text, "Section \"Uninstall\"");
    remove = strstr(text, "midi remove'");
    CHECK(uninstall && remove && uninstall < remove);
    CHECK(strstr(text, "midi install'") == NULL);
    if (!remove) return;
    abort = strstr(remove, "Abort \"The MIDI registration");
    removed = strstr(remove, "midi_removed:");
    host = strstr(remove, "host unregister'");
    wave = strstr(remove, "wave remove'");
    tool = strstr(remove, "Delete /REBOOTOK \"$INSTDIR\\HOST\\HOSTCTL.EXE\"");
    driver = strstr(remove, "Delete /REBOOTOK \"$INSTDIR\\HOST\\WDMWAVE.DLL\"");
    CHECK(strstr(remove, "IfErrors midi_keep") && strstr(remove, "StrCmp $0 0 midi_removed"));
    CHECK(abort && removed && host && wave && tool && driver &&
          abort < removed && removed < host && host < wave && wave < tool && tool < driver);
}

typedef struct InfKey {
    struct InfKey *parent;
    const char *name;
    int present;
} InfKey;
typedef InfKey *HKEY;
typedef long LONG;

#define ERROR_NO_MORE_ITEMS 259
#define ERROR_ACCESS_DENIED 5

static InfKey infRoot;
static InfKey infKeys[] = {
    {&infRoot, "AddReg", 0},
    {&infKeys[0], "PCI#one", 0},
    {&infKeys[1], "Driver", 0},
    {&infKeys[0], "PCI#two", 0},
    {&infRoot, "Other", 0}
};
static int infHandles;
static HKEY infDenied;

static HKEY findInfKey(HKEY parent, const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(infKeys) / sizeof(infKeys[0]); ++i)
        if (infKeys[i].present && infKeys[i].parent == parent &&
            (!name || !strcmp(infKeys[i].name, name))) return &infKeys[i];
    return NULL;
}

static LONG RegOpenKey(HKEY parent, const char *name, HKEY *key)
{
    *key = findInfKey(parent, name);
    if (!*key) return ERROR_FILE_NOT_FOUND;
    ++infHandles;
    return ERROR_SUCCESS;
}

static LONG RegEnumKey(HKEY key, unsigned index, char *name, unsigned capacity)
{
    HKEY child = findInfKey(key, NULL);
    CHECK(index == 0);
    if (!child) return ERROR_NO_MORE_ITEMS;
    CHECK(strlen(child->name) < capacity);
    strcpy(name, child->name);
    return ERROR_SUCCESS;
}

static void RegCloseKey(HKEY key)
{
    CHECK(key->present);
    --infHandles;
}

static LONG RegDeleteKey(HKEY parent, const char *name)
{
    HKEY key = findInfKey(parent, name);
    if (!key) return ERROR_FILE_NOT_FOUND;
    if (key == infDenied || findInfKey(key, NULL)) return ERROR_ACCESS_DENIED;
    key->present = 0;
    return ERROR_SUCCESS;
}

#include "hostctl_remove.h"

static void removeInfSettings(void)
{
    unsigned i;
    CHECK(removeInfKey(&infRoot, "AddReg") == ERROR_SUCCESS);
    for (i = 0; i < sizeof(infKeys) / sizeof(infKeys[0]); ++i)
        infKeys[i].present = 1;
    infDenied = &infKeys[3];
    CHECK(removeInfKey(&infRoot, "AddReg") == ERROR_ACCESS_DENIED);
    CHECK(infHandles == 0 && infKeys[0].present && infKeys[3].present);
    infDenied = NULL;
    CHECK(removeInfKey(&infRoot, "AddReg") == ERROR_SUCCESS);
    CHECK(infHandles == 0 && !findInfKey(&infRoot, "AddReg"));
    CHECK(findInfKey(&infRoot, "Other") == &infKeys[4]);
}

int main(int argc, char **argv)
{
    imports();
    wdm120Key();
    wdm120PlacedCases();
    wdm120MarkCases();
    wdm120Interleave();
    foreignImports();
    placement();
    adoption();
    netAdoption();
    wdm120Adoption();
    inuse();
    wdm120InUse();
    {
        char versionKey[512];
        CHECK(HcNdis51VersionKey(versionKey, "WKWLTEST", 0));
        CHECK(!strcmp(versionKey, "System\\CurrentControlSet\\Services\\WKWLTEST\\Parameters"));
        CHECK(HcNdis51VersionKey(versionKey, "0007", 1));
        CHECK(!strcmp(versionKey, "System\\CurrentControlSet\\Services\\Class\\Net\\0007"));
        CHECK(!HcNdis51VersionKey(versionKey, "", 0));
        CHECK(!HcNdis51VersionKey(versionKey, "x\\y", 0));
        CHECK(!HcNdis51VersionKey(versionKey, "x/y", 0));
        CHECK(!HcNdis51VersionKey(versionKey, "0x07", 1));
        CHECK(!HcNdis51VersionKey(versionKey, "00007", 1));
    }
    hostRegistration();
    midiRegistration();
    midiMapping();
    midiInstaller();
    removeInfSettings();
    source(argc > 1 ? argv[1] : "qa/hostctl.c");
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
