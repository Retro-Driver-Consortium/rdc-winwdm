/* hostctl_test.c - HOSTCTL install's placing of STREAM.SYS (design record
 * 0033, section 3.9, question 327), run on the host: the import scan of
 * hostctl_lib.h over PE32 images built here, and the no-replace placement
 * over a fake disk that can fail a copy or a move, or put a file in the
 * drivers folder between the check and the move. It also reads hostctl.c to
 * see that its install calls the placement with the file it installed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hostctl_lib.h"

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
    CHECK(HcImportsModule(im.bytes, 0x254, "stream.sys") == 1);
    /* The directory's size bounds the descriptors read: one descriptor declared, the second not read. */
    build(&im, two, 2);
    put32(im.bytes + 0x98 + 108, 20);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);
    put32(im.bytes + 0x98 + 108, 39);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);
    put32(im.bytes + 0x98 + 108, 40);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);

    /* A section maps its raw data or its virtual size, whichever is less: a name that runs
     * past it is not read on into what follows. The name ends, with its NUL, at 0x253. */
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 16, 0x54);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    put32(im.bytes + 0x178 + 16, 0x53);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 8, 0x53);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    put32(im.bytes + 0x178 + 8, 0x54);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 1);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 16, 0x30);      /* the descriptors fit, the names do not */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 16, 0x2C);      /* the second descriptor runs past the section */
    put32(im.bytes + 0x200 + 12, 0);         /* so the first reads as the terminator: 0, not 1 */
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == 0);
    build(&im, two, 2);
    put32(im.bytes + 0x178 + 16, 0x2C);
    CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") == -1);

    build(&im, two, 2);                      /* a table with no terminator stops */
    {
        int i;
        for (i = 0; i < 40; ++i) put32(im.bytes + 0x200 + (unsigned long)i * 20 + 12, 0x3000 + 0x100);
        memcpy(im.bytes + 0x300, "other.sys", 10);
        put32(im.bytes + 0x98 + 108, 40 * 20);
        CHECK(HcImportsModule(im.bytes, im.size, "stream.sys") != 1);
    }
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
} FakeFile;
typedef struct {
    FakeFile file[NFILES];
    int failCopy, failMove, failTemp;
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
    add(d, to, s->data);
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
    add(d, to, s->data);
    s->used = 0;
    ++d->writes;
    return 1;
}

static void fRemove(void *c, const char *path)
{
    FakeFile *f = find((Disk *)c, path);
    strcat(((Disk *)c)->log, "remove ");
    if (f) f->used = 0;
}

static const HcFiles ops = {NULL, fMakeTemp, fExists, fCopy, fMove, fRemove};

static int place(Disk *d)
{
    HcFiles f = ops;
    f.context = d;
    return HcPlaceLibrary(&f, DRIVERS, HERE, HC_STREAM_NAME);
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
    CHECK(!strcmp(d.log, "make copy move "));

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

    /* A path too long for the buffers is refused, not overrun. */
    {
        static char longName[700];
        HcFiles fl = ops;
        memset(&d, 0, sizeof(d));
        fl.context = &d;
        memset(longName, 'x', sizeof(longName) - 1);
        CHECK(HcPlaceLibrary(&fl, longName, HERE, HC_STREAM_NAME) == HC_FAILED);
        CHECK(HcPlaceLibrary(&fl, DRIVERS, longName, HC_STREAM_NAME) == HC_FAILED);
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
    CHECK(strstr(text, "MoveFileEx") == NULL);               /* never a replacing move */
    CHECK(strstr(text, "GetTempFileName(folder, \"STR\", 0, out)") != NULL);   /* a staging name that is ours alone */
    CHECK(strstr(text, "HcPlaceLibrary(&disk, drivers, here, HC_STREAM_NAME)") != NULL);
    CHECK(strstr(text, "fileImports(driverFile, \"stream.sys\")") != NULL);
}

int main(int argc, char **argv)
{
    imports();
    placement();
    source(argc > 1 ? argv[1] : "qa/hostctl.c");
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
