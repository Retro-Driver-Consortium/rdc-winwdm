/* hostctl_test.c - HOSTCTL install's placing of STREAM.SYS (design record
 * 0033, section 3.9, question 327), run on the host: the import scan of
 * hostctl_lib.h over PE32 images built here, and the no-replace placement
 * over a fake disk that can fail a copy or a move, or put a file in the
 * drivers folder between the check and the move. It also reads hostctl.c to
 * see that its install calls the placement with the file it installed.
 * WDM adoption and release run over a fake registry and
 * PE files, including exact type restoration and rollback of each failing
 * write, and the in-use scans run over a fake registry where each key or
 * value can fail to open or read. The WDM 1.20 setting's key choice and the
 * import walk that names a module outside the allowed set are read over the
 * same synthetic images. The KMDF commands run over a fake registry that
 * can stop the process after any call and expose the resulting ledger.
 * Install's INF reading holds every /inf INF before the first change: an
 * INF that cannot be opened, or an allocation failing at any count, leaves
 * nothing held, and the import uses the held text after the file changed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef HOSTCTL_LIB_SOURCE
#define HOSTCTL_LIB_SOURCE "hostctl_lib.h"
#endif
#include HOSTCTL_LIB_SOURCE

/* The INF reader's allocations go through these, which can fail the next
 * one after a count and keep the number of live blocks. */
static long infAllocLeft = -1, infAllocLive;

static void *infTestMalloc(size_t size)
{
    void *p;
    if (infAllocLeft == 0) return NULL;
    if (infAllocLeft > 0) --infAllocLeft;
    p = malloc(size);
    if (p) ++infAllocLive;
    return p;
}

static void *infTestRealloc(void *old, size_t size)
{
    void *p;
    if (infAllocLeft == 0) return NULL;
    if (infAllocLeft > 0) --infAllocLeft;
    p = realloc(old, size);
    if (p && !old) ++infAllocLive;
    return p;
}

static void infTestFree(void *p)
{
    if (p) --infAllocLive;
    free(p);
}

#define INF_MALLOC infTestMalloc
#define INF_REALLOC infTestRealloc
#define INF_FREE infTestFree
#include "hostctl_inf.h"

static int checks, failures;

#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; \
    printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

typedef uint32_t ULONG;
typedef uint16_t USHORT;
typedef uint8_t UCHAR;
#include "hostctl_events.h"

typedef struct {
    char Temp[128], Destination[128];
    unsigned Bytes, Lines, FailLine;
    int FailClose, FailReplace, Closed, Replaced, Discarded;
} EVENT_FILE;

static int eventWrite(void *context, const char *line, unsigned bytes)
{
    EVENT_FILE *file = context;
    int fits;
    if (++file->Lines == file->FailLine) return 0;
    fits = file->Bytes < sizeof(file->Temp) && bytes < sizeof(file->Temp) - file->Bytes;
    CHECK(fits);
    if (!fits) return 0;
    memcpy(file->Temp + file->Bytes, line, bytes);
    file->Bytes += bytes;
    file->Temp[file->Bytes] = 0;
    return 1;
}

static int eventClose(void *context)
{
    EVENT_FILE *file = context;
    ++file->Closed;
    return !file->FailClose;
}

static int eventReplace(void *context)
{
    EVENT_FILE *file = context;
    CHECK(file->Closed == 1 && file->Lines == 2);
    ++file->Replaced;
    if (file->FailReplace) return 0;
    strcpy(file->Destination, file->Temp);
    return 1;
}

static void eventDiscard(void *context)
{
    EVENT_FILE *file = context;
    ++file->Discarded;
    file->Temp[0] = 0;
}

static void eventSaveCases(void)
{
    static const HC_EVENT_SAVE ops = {eventWrite, eventClose, eventReplace, eventDiscard};
    static const char expected[] = "00000008 HOST 3 start\r\nabcdef01 HOST 1 fail c0000001\r\n";
    static HC_EVENT_SNAPSHOT snapshot = {
        {WK_EVLOG_VERSION, sizeof(WK_EVLOG_RECORD), WK_EVLOG_CAPACITY, 2, 0, 1, WK_EVLOG_INFO},
        {{0, 8, WK_EVLOG_HOST, WK_EVLOG_START, WK_EVLOG_INFO, 0, {0}},
         {1, 0xabcdef01, WK_EVLOG_HOST, WK_EVLOG_FAIL, WK_EVLOG_ERROR, 1, {0xc0000001, 0x021a2b3c}}}
    };
    ULONG bytes = sizeof(WK_EVLOG_REPLY) + 2 * sizeof(WK_EVLOG_RECORD);
    EVENT_FILE file;
    int failure;

    CHECK(HcEventValidHeader(&snapshot, bytes));
    CHECK(!HcEventValidHeader(&snapshot, bytes - 1));
    ++snapshot.Header.Version;
    CHECK(!HcEventValidHeader(&snapshot, bytes));
    --snapshot.Header.Version;
    for (failure = 0; failure < 4; ++failure) {
        memset(&file, 0, sizeof(file));
        strcpy(file.Destination, "previous log");
        file.FailLine = failure == 1 ? 2 : 0;
        file.FailClose = failure == 2;
        file.FailReplace = failure == 3;
        CHECK(HcSaveEvents(&snapshot, &ops, &file) == !failure);
        CHECK(file.Closed == 1 && file.Discarded == !!failure);
        CHECK(file.Replaced == (!failure || failure == 3));
        CHECK(!strcmp(file.Destination, failure ? "previous log" : expected));
    }
    memset(&file, 0, sizeof(file));
    snapshot.Records[0].Tag = 0x3a5c3a58; /* Unrecognized tag bytes are never printed. */
    CHECK(!HcWriteEvents(&snapshot, eventWrite, &file) && !file.Bytes);
    snapshot.Records[0].Tag = WK_EVLOG_HOST;
    snapshot.Records[0].ArgCount = 1;
    CHECK(!HcWriteEvents(&snapshot, eventWrite, &file) && !file.Bytes);

    snapshot.Records[0].Id = WK_EVLOG_COMPONENT_FIRST - 1;
    CHECK(!HcWriteEvents(&snapshot, eventWrite, &file) && !file.Bytes);
    snapshot.Records[0].Id = WK_EVLOG_COMPONENT_LAST;
    snapshot.Records[0].ArgCount = 5;
    CHECK(!HcWriteEvents(&snapshot, eventWrite, &file) && !file.Bytes);
    snapshot.Records[0].ArgCount = 4;
    snapshot.Records[0].Args[1] = 0x12345678;
    snapshot.Records[0].Args[3] = 0xabcdef01;
    CHECK(HcWriteEvents(&snapshot, eventWrite, &file));
    CHECK(!strcmp(file.Temp, "00000008 HOST 3 id0fff 00000000 12345678 00000000 abcdef01\r\n"
                            "abcdef01 HOST 1 fail c0000001\r\n"));
}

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

/* HOSTCTL probe: the argument forms and the lines the rig parses. */
static void probeCases(void)
{
    char *args[] = {"HOSTCTL", "probe", "key", "hKlM\\Software\\WdmKit", NULL};
    const char *subkey;
    const char *key = "hKlM\\Software\\WdmKit";
    const char *path = "Program Files\\WdmKit\\WKW120.SYS";
    char line[128];

    CHECK(HcProbeArgs(4, args, &subkey) == HC_PROBE_KEY);
    CHECK(subkey && !strcmp(subkey, "Software\\WdmKit"));
    args[3] = "hkey_local_machine\\System";
    CHECK(HcProbeArgs(4, args, &subkey) == HC_PROBE_KEY);
    CHECK(subkey && !strcmp(subkey, "System"));
    args[3] = "HKCU\\Software";
    CHECK(HcProbeArgs(4, args, &subkey) == HC_PROBE_BAD_ROOT);
    args[3] = "HKLM\\";
    CHECK(HcProbeArgs(4, args, &subkey) == HC_PROBE_BAD_ROOT);
    args[3] = NULL;
    CHECK(HcProbeArgs(3, args, &subkey) == HC_PROBE_USAGE);
    args[2] = "FiLe";
    args[3] = "Program Files\\WdmKit\\WKW120.SYS";
    CHECK(HcProbeArgs(4, args, &subkey) == HC_PROBE_FILE);
    args[2] = "other";
    CHECK(HcProbeArgs(4, args, &subkey) == HC_PROBE_USAGE);

    HcProbeKeyLine(line, sizeof(line), key, 0, 0, 12, 3);
    CHECK(!strcmp(line, "PROBE KEY hKlM\\Software\\WdmKit OPEN=0 VALUES=12 SUBKEYS=3\n"));
    HcProbeKeyLine(line, sizeof(line), key, 2, 0, 0, 0);
    CHECK(!strcmp(line, "PROBE KEY hKlM\\Software\\WdmKit OPEN=2\n"));
    HcProbeKeyLine(line, sizeof(line), key, 5, 0, 0, 0);
    CHECK(!strcmp(line, "PROBE KEY hKlM\\Software\\WdmKit OPEN=5\n"));
    HcProbeKeyLine(line, sizeof(line), key, 0, 5, 12, 3);
    CHECK(!strcmp(line, "PROBE KEY hKlM\\Software\\WdmKit OPEN=0 INFO=5\n"));

    HcProbeFileLine(line, sizeof(line), path, 0x2A, 5);
    CHECK(!strcmp(line, "PROBE FILE Program Files\\WdmKit\\WKW120.SYS ATTR=0000002A\n"));
    HcProbeFileLine(line, sizeof(line), "WKW120.SYS", HC_PROBE_INVALID_ATTR, 2);
    CHECK(!strcmp(line, "PROBE FILE WKW120.SYS ERROR=2\n"));
    HcProbeFileLine(line, sizeof(line), path, HC_PROBE_INVALID_ATTR, 3);
    CHECK(!strcmp(line, "PROBE FILE Program Files\\WdmKit\\WKW120.SYS ERROR=3\n"));
}

/* HOSTCTL wdm120's key choice: the host's service key on NT, the kit's
 * settings key on 2000, where the host IOCTL does not apply. */
static void wdm120Key(void)
{
    const char *key;
    CHECK(HcWdm120Key(3, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(HcWdm120Key(4, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(HcWdm120Key(5, &key) == 0 && !strcmp(key, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    CHECK(HcWdm120Key(0x80000004UL, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Services\\WDMHOST"));
    CHECK(HcWdm120Key(0x80000a04UL, &key) == 0 &&
          !strcmp(key, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    CHECK(!strcmp(HcWdmApproximateName(0x80000a04UL, 1, 4, 4, 2), "6.00"));
    CHECK(!strcmp(HcWdmApproximateName(0x80005a04UL, 1, 4, 4, 1), "1.20"));
    CHECK(!strcmp(HcWdmApproximateName(0x80000a04UL, 1, 1, 4, 2), "off"));
    CHECK(!strcmp(HcWdmApproximateName(0x80000a04UL, 0, 4, 4, 2), "off"));
    CHECK(!strcmp(HcWdmApproximateName(5, 1, 4, 4, 2), "6.00"));
    CHECK(!strcmp(HcWdmApproximateName(4, 1, 4, 4, 2), "off"));
    CHECK(!strcmp(HcWdmApproximateName(5, 1, 3, 4, 2), "off"));
    CHECK(!strcmp(HcWdmApproximateName(5, 1, 4, 4, 3), "off"));
    CHECK(!strcmp(HcWdmApproximateName(5, 1, 4, 4, 1), "on"));
    CHECK(HcWdm120Key(6, &key) == 0 && !strcmp(key, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    /* The SYSTEM copy the NT stubs read first: 2000 and later only. */
    key = NULL;
    CHECK(HcWdm120BootKey(3, &key) == 0 && !key);
    CHECK(HcWdm120BootKey(4, &key) == 0 && !key);
    CHECK(HcWdm120BootKey(0x80000004UL, &key) == 0 && !key);
    CHECK(HcWdm120BootKey(0x80000a04UL, &key) == 0 && !key);
    CHECK(HcWdm120BootKey(5, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Control\\WdmKit"));
    key = NULL;
    CHECK(HcWdm120BootKey(0x0a280105UL, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Control\\WdmKit"));
    key = NULL;
    CHECK(HcWdm120BootKey(6, &key) == 1 && !strcmp(key, "System\\CurrentControlSet\\Control\\WdmKit"));
}

static void wdmApproximateChoices(void)
{
    unsigned long level;
    CHECK(HcWdm120AdoptedLevel(5));
    CHECK(HcWdm120AdoptedLevel(0x0a280105UL));
    CHECK(HcWdm120AdoptedLevel(0x0205));
    CHECK(HcWdm120AdoptedLevel(6));
    CHECK(!HcWdm120AdoptedLevel(4));
    CHECK(!HcWdm120AdoptedLevel(0x0305));
    CHECK(!HcWdm120AdoptedLevel(0x0106));
    CHECK(!HcWdm120AdoptedLevel(0x80000105UL));
    CHECK(!HcWdm120AdoptedLevel(0x80005a04UL));
    CHECK(HcWdmApproximateChoice("off", 1) == 0);
    CHECK(HcWdmApproximateChoice("on", 1) == 1);
    CHECK(HcWdmApproximateChoice("600", 1) == 2);
    CHECK(HcWdmApproximateChoice("600", 0) == -1);
    CHECK(HcWdmApproximateChoice("on", 0) == 1 && HcWdmApproximateChoice("off", 0) == 0);
    CHECK(HcWdmApproximateChoice("6.00", 1) == -1 && HcWdmApproximateChoice(NULL, 1) == -1);
    CHECK(HcParseWdmLevel("6.00", &level) && level == 0x600u);
    CHECK(HcParseWdmLevel("1.20", &level) && level == 0x120u);
    CHECK(!HcParseWdmLevel("6.01", &level) && !HcParseWdmLevel("600", &level));
    /* The shared text form knows 6.00 (Windows 95's ceiling, record 0083);
     * the NT host's WdmMaxLevel set stays 1.0 to 1.20 (record 0086). */
    CHECK(WkVerCapParseText(WKVC_WDM, "6.00", &level) && level == 0x600u);
    level = 0;
    CHECK(!HcParseHostCap(WKVC_WDM, "6.00", &level) && !level);
    CHECK(!HcParseHostCap(WKVC_WDM, "600", &level) && !level);
    CHECK(!HcParseHostCap(WKVC_WDM, "0x600", &level) && !level);
    CHECK(HcParseHostCap(WKVC_WDM, "1.20", &level) && level == 0x120u);
    CHECK(!HcHostCapLevel(WKVC_WDM, 0x600u) && HcHostCapLevel(WKVC_WDM, 0x110u));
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

/* A drive-qualified test path built at run time from a drive letter and
 * the rest of the path, so that no line here holds a drive path. */
static const char *drivePath(char *out, size_t cap, const char *rest)
{
    char drive = 'A' + 2;
    snprintf(out, cap, "%c:%s", drive, rest);
    return out;
}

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

static int sameFake(void *c, const char *from, const char *to)
{
    FakeFile *a = find((Disk *)c, from), *b = find((Disk *)c, to);
    return a && b && !strcmp(a->data, b->data);
}

/* The driver host's image of a registration (hostPrepare). */
static void hostImagePlacement(void)
{
    HcFiles f = ops;
    Disk d;
    char from[HC_PATH_CAP], to[HC_PATH_CAP], part[HC_PATH_CAP];
    f.context = &d;
    CHECK(hcJoin(from, HERE, "WDMHOST.SYS") && hcJoin(to, DRIVERS, "WDMHOST.SYS"));
    /* A run cut in its copy: only a staging file has a part. The next run
     * places the image whole. */
    memset(&d, 0, sizeof(d));
    add(&d, from, "host");
    CHECK(f.makeTemp(&d, DRIVERS, part));
    add(&d, part, "ho");
    CHECK(!find(&d, to));
    CHECK(HcPlaceHostImage(&f, sameFake, DRIVERS, from, to, stray) && !stray[0]);
    CHECK(find(&d, to) && !strcmp(find(&d, to)->data, "host"));
    /* Cut before its service was made: the image is there and is taken. */
    d.writes = 0;
    CHECK(HcPlaceHostImage(&f, sameFake, DRIVERS, from, to, stray) && d.writes == 0);
    /* Another image is not taken and stays. */
    memset(&d, 0, sizeof(d));
    add(&d, from, "host");
    add(&d, to, "other");
    CHECK(!HcPlaceHostImage(&f, sameFake, DRIVERS, from, to, stray));
    CHECK(!strcmp(find(&d, to)->data, "other") && d.writes == 0);
    /* A copy or a move that fails leaves nothing under the name. */
    memset(&d, 0, sizeof(d));
    add(&d, from, "host");
    d.failCopy = 1;
    CHECK(!HcPlaceHostImage(&f, sameFake, DRIVERS, from, to, stray) && !find(&d, to) && tmpFiles(&d) == 0);
    d.failCopy = 0;
    d.failMove = 1;
    CHECK(!HcPlaceHostImage(&f, sameFake, DRIVERS, from, to, stray) && !find(&d, to) && tmpFiles(&d) == 0);
    /* No image beside HOSTCTL. */
    memset(&d, 0, sizeof(d));
    CHECK(!HcPlaceHostImage(&f, sameFake, DRIVERS, from, to, stray) && d.writes == 0);
}

static void dataPlacement(void)
{
    HcFiles f = ops;
    Disk d;
    char from[HC_PATH_CAP], to[HC_PATH_CAP];
    FakeFile *t;
    f.context = &d;
    CHECK(hcSibling(from, "C:\\PKG\\NETRTWLANU.INF", "PHY.TXT") && !strcmp(from, "C:\\PKG\\PHY.TXT"));
    CHECK(hcSibling(from, "C:/PKG/NETRTWLANU.INF", "PHY.TXT") && !strcmp(from, "C:/PKG/PHY.TXT"));
    CHECK(hcSibling(from, "NETRTWLANU.INF", "PHY.TXT") && !strcmp(from, "PHY.TXT"));
    CHECK(hcJoin(to, DRIVERS, "PHY.TXT"));
    hcSibling(from, "C:\\PKG\\NETRTWLANU.INF", "PHY.TXT");
    /* none there: copied, staged, nothing left over */
    memset(&d, 0, sizeof(d));
    add(&d, from, "tab");
    CHECK(HcPlaceFile(&f, DRIVERS, from, to, stray) == HC_PLACED);
    t = find(&d, to);
    CHECK(t && !strcmp(t->data, "tab") && tmpFiles(&d) == 0 && !stray[0]);
    /* one there: left as it is, nothing written */
    memset(&d, 0, sizeof(d));
    add(&d, from, "tab");
    add(&d, to, "old");
    CHECK(HcPlaceFile(&f, DRIVERS, from, to, stray) == HC_PRESENT);
    t = find(&d, to);
    CHECK(t && !strcmp(t->data, "old") && d.writes == 0);
    /* not beside the INF: named, nothing written */
    memset(&d, 0, sizeof(d));
    CHECK(HcPlaceFile(&f, DRIVERS, from, to, stray) == HC_NO_SOURCE);
    CHECK(!find(&d, to) && d.writes == 0);
    /* the copy fails: failed, no part under the real name, staging removed */
    memset(&d, 0, sizeof(d));
    add(&d, from, "tab");
    d.failCopy = 1;
    CHECK(HcPlaceFile(&f, DRIVERS, from, to, stray) == HC_FAILED);
    CHECK(!find(&d, to) && tmpFiles(&d) == 0 && !stray[0]);
    /* the move fails (a long name on NT 3.1 FAT): failed, no part */
    memset(&d, 0, sizeof(d));
    add(&d, from, "tab");
    d.failMove = 1;
    CHECK(HcPlaceFile(&f, DRIVERS, from, to, stray) == HC_FAILED);
    CHECK(!find(&d, to) && tmpFiles(&d) == 0);
    /* a path that does not fit */
    {
        char longName[HC_PATH_CAP + 8];
        memset(longName, 'A', sizeof(longName) - 1);
        longName[sizeof(longName) - 1] = 0;
        CHECK(!hcSibling(from, "C:\\PKG\\X.INF", longName));
        CHECK(!hcJoin(to, DRIVERS, longName));
    }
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

/* Record 0180: HOSTCTL kmdf extract on Windows 95, 98 and Me is refused by
 * WkwdfxWinExtract with WKWDFX's line before the source is read, the lock
 * taken or a journal recovered; HOSTCTL hands its exit code back. */
static void kmdfExtractRefused9x(const char *hostctl)
{
    static char text[800000], win[200000];
    char path[4096];
    const char *leaf = strrchr(hostctl, '/'), *extract, *refusal, *lock;
    size_t dir = leaf ? (size_t)(leaf + 1 - hostctl) : 0, n;
    FILE *f = fopen(hostctl, "rb");

    CHECK(f != NULL);
    if (!f) return;
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    CHECK(dir + sizeof("wkwdfx/wkwdfx_win.c") <= sizeof(path));
    memcpy(path, hostctl, dir);
    strcpy(path + dir, "wkwdfx/wkwdfx_win.c");
    f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f) return;
    n = fread(win, 1, sizeof(win) - 1, f);
    fclose(f);
    win[n] = 0;
    CHECK(strstr(text, "return WkwdfxWinExtract(argv[3], dest, force);") != NULL);
    extract = strstr(win, "int WkwdfxWinExtract(const char *source, const char *target, int force)");
    refusal = extract ? strstr(extract, "if (!WkwdfxLaysPair(GetVersion())) {") : NULL;
    lock = extract ? strstr(extract, "mutex = WkwdfxWinLock();") : NULL;
    CHECK(extract && refusal && lock && refusal < lock);
    CHECK(refusal && strstr(refusal, "printf(\"%s\\n\", WKWDFX_9X_REFUSAL);") < lock);
    CHECK(refusal && strstr(refusal, "return WKWDFX_USAGE;") < lock);
    CHECK(lock && strstr(lock, "recover(\"\", NULL, NULL)") > lock);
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
    {
        static const char *const headers[] = {"hostctl_win.h"};
        const char *leaf = strrchr(path, '/');
        char sibling[4096];
        size_t i, dir = leaf ? (size_t)(leaf + 1 - path) : 0;
        for (i = 0; i < sizeof(headers) / sizeof(headers[0]); ++i) {
            size_t length = strlen(headers[i]) + 1;
            CHECK(dir + length <= sizeof(sibling));
            if (dir + length > sizeof(sibling)) continue;
            memcpy(sibling, path, dir);
            memcpy(sibling + dir, headers[i], length);
            f = fopen(sibling, "rb");
            CHECK(f != NULL);
            if (f) {
                n += fread(text + n, 1, sizeof(text) - n - 1, f);
                fclose(f);
                text[n] = 0;
            }
        }
    }
    CHECK(strstr(text, "#include \"hostctl_lib.h\""));
    {
        /* play sets no volume, and a mute only when it is told to. */
        const char *mutes = strstr(text, "static void playMutes(const char *wave, int unmute)"), *end = mutes ? strstr(mutes, "\n}") : NULL;
        const char *asked = mutes ? strstr(mutes, "if (!unmute) {") : NULL, *set = mutes ? strstr(mutes, "2 | 0x10000000") : NULL;
        CHECK(end && asked && set && asked < set && set < end && strstr(asked, "continue; }") < set);
        CHECK(end && !strstr(end, "2 | 0x10000000") && !strstr(text, "KSNODETYPE_VOLUME") && !strstr(text, "KSPROPSETID_Audio, 4,"));
        CHECK(strstr(text, "int unmute = !stricmp(argv[argc - 1], \"/unmute\");"));
    }
    {
        /* [Drivers32] and its DLL: one mutex, from the first look at the
         * entries to the last write, for wave and MIDI alike. */
        const char *mutex = strstr(text, "CreateMutex(NULL, FALSE, \"WdmKitDrivers32Midi\")");
        const char *entries = strstr(text, "static int waveEntries(");
        const char *wave = strstr(text, "static int waveDriver(");
        const char *midi = strstr(text, "static int midiDriver(");
        CHECK(mutex && !strstr(mutex + 30, "WdmKitDrivers32Midi") && !strstr(text, "WdmKitWaveDll"));
        CHECK(entries && wave && midi && entries < wave && wave < midi);
        if (entries && wave && midi) {
            const char *look = strstr(entries, "midiProfileRead(NULL, keys[i], value");
            const char *place = strstr(entries, "placeWaveDll(from, to)");
            const char *write = strstr(entries, "WritePrivateProfileString(\"Drivers32\", keys[i], \"wdmwave.dll\"");
            const char *mixer = strstr(entries, "return mixerDriver(0);"), *change = strstr(midi, "static int winmmChange(");
            const char *own = strstr(text, "static int midiEntries("), *start = strstr(midi, "static int winmmRegister("), *taken;
            const char *lock = strstr(wave, "lockDrivers32()"), *call = strstr(wave, "= waveEntries("), *unlock = strstr(wave, "unlockDrivers32(mutex)");
            CHECK(look && place && write && mixer && look < place && place < write && write < mixer && mixer < wave);
            CHECK(lock && call && unlock && lock < call && call < unlock && unlock < midi);
            CHECK(strstr(entries + 20, "waveEntries(") == call + 2);
            CHECK(change && strstr(call + 3, "waveEntries(") > change && !strstr(strstr(call + 3, "waveEntries(") + 1, "waveEntries("));
            lock = strstr(midi, "lockDrivers32()");
            call = strstr(midi, "= midiEntries(");
            unlock = strstr(midi, "unlockDrivers32(mutex)");
            CHECK(lock && call && unlock && lock < call && call < unlock);
            CHECK(own && strstr(own, "HcMidiRegister(") < midi && !strstr(midi, "HcMidiRegister("));
            /* The automatic one makes all its changes under the lock too. */
            lock = start ? strstr(start, "lockDrivers32()") : NULL;
            call = start ? strstr(start, "HcWinmmRegister(&winmmOps)") : NULL;
            unlock = start ? strstr(start, "unlockDrivers32(mutex)") : NULL;
            CHECK(lock && call && unlock && lock < call && call < unlock);
            /* A user's command makes the entry a user's; Setup's does not. */
            taken = strstr(wave, "stricmp(detail, \"/setup\")");
            CHECK(taken && taken < strstr(wave, "winmmClaim(") && strstr(wave, "winmmClaim(") < midi);
            CHECK(strstr(midi, "if (result == HC_MIDI_OK && !winmmClaim(HC_WINMM_MIDI)) result = HC_MIDI_FAILED;"));
        }
    }
    {
        const char *command = strstr(text, "static int eventCommand(");
        const char *end = command ? strstr(command, "\n}") : NULL;
        const char *level = command ? strstr(command,
            "DeviceIoControl(host, WH_IOCTL_EVENTS_LEVEL, &request, sizeof(request), NULL, 0,") : NULL;
        const char *read = command ? strstr(command,
            "DeviceIoControl(host, WH_IOCTL_EVENTS, &request, sizeof(request), &snapshot,") : NULL;
        CHECK(level && read && end && level < read && read < end);
    }
    CHECK(strstr(text, "return debugFilter(argc, argv);") != NULL);
    CHECK(strstr(text, "RegOpenKey(HKEY_LOCAL_MACHINE, WK_DEBUG_FILTER_KEY, &key)") != NULL);
    CHECK(strstr(text, "RegCreateKeyEx(HKEY_LOCAL_MACHINE, WK_DEBUG_FILTER_KEY,") != NULL);
    CHECK(strstr(text, "RegEnumValue(key, i, name, &chars, NULL, &type,") != NULL);
    CHECK(strstr(text, "RegSetValueEx(key, name, 0, REG_DWORD,") != NULL);
    CHECK(strstr(text, "RegDeleteValue(key, name);") != NULL);
    /* The backends read the masks at their own start (record 0108), not at
     * the next start of Windows; the fixed-mask claim is gone. */
    CHECK(strstr(text, "take effect at the next start of Windows") == NULL);
    CHECK(strstr(text, "debug print mask is fixed") == NULL);
    CHECK(strstr(text, "absent = 1;\r\n        result = ERROR_SUCCESS;") != NULL ||
          strstr(text, "absent = 1;\n        result = ERROR_SUCCESS;") != NULL);
    CHECK(strstr(text, "if (name && remove && absent) printf(\"Debug print mask %s is absent from the registry.\\n\", name);") != NULL);
    CHECK(strstr(text, "else if (name && remove) printf(\"Debug print mask %s deleted from the registry.\\n\", name);") != NULL);
    CHECK(strstr(text, "\"Debug print mask %s set to 0x%08lX in the registry.\\n\", name, mask);") != NULL);
    CHECK(strstr(text, "\"RDC WinWDM reads these values when it starts; a copy already running keeps the masks it read.\\n\");") != NULL);
    p = strstr(text, "placeStreamLibrary(full);");
    CHECK(p != NULL);                                        /* install passes the file it installed */
    {   /* the INF's data files are placed after the driver and before the registry is written */
        const char *place = strstr(text, "infDataFiles(&held->inf[i].doc, placeDataFile, &place);");
        const char *reg = place ? strstr(place, "RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)") : NULL;
        CHECK(p != NULL && place != NULL && reg != NULL && p < place);
        CHECK(reg != NULL && strstr(place, "if (place.failed) return 1;") != NULL &&
              strstr(place, "if (place.failed) return 1;") < reg);
        CHECK(strstr(text, "HcPlaceFile(&disk, p->drivers, from, to, stray)") != NULL);   /* staged, never replaces a file */
    }
    CHECK(strstr(text, "MoveFile(from, to)") != NULL);
    CHECK(strstr(text, "MoveFileExA(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)") != NULL);
    CHECK(strstr(text, "GetTempFileName(folder, \"STR\", 0, out)") != NULL);   /* a staging name that is ours alone */
    CHECK(strstr(text, "HcPlaceLibrary(&disk, drivers, here, HC_STREAM_NAME, stray)") != NULL);
    CHECK(strstr(text, "fileImports(driverFile, \"stream.sys\")") != NULL);
    /* The in-use scan is dispatched and holds RegEnumKey's clean end apart from
     * its failures, and RegQueryValueEx's absent value apart from its failures. */
    CHECK(strstr(text, "!stricmp(argv[2], \"inuse\")") != NULL);
    CHECK(strstr(text, "!stricmp(argv[1], \"probe\")) return probe(argc, argv);") != NULL);
    CHECK(strstr(text, "r == ERROR_NO_MORE_ITEMS ? 0 : -1") != NULL);
    CHECK(strstr(text, "r == ERROR_FILE_NOT_FOUND ? 0 : -1") != NULL);
    /* The WDM 1.20 stubs are dispatched the same way, on Windows 2000, and
     * the 2000 key choice is taken from the major version. */
    CHECK(strstr(text, "HcWdm120InUse(&ops, names, sizeof(names), what, sizeof(what))") != NULL);
    CHECK(strstr(text, "printf(\"wdm120 inuse: adopted driver(s):\\n\")") != NULL);
    CHECK(strstr(text, "printf(\"wdm120 inuse:   %s\\n\", name)") != NULL);
    CHECK(strstr(text, "HcWdm120(&ops, drivers, release, &why)") != NULL);
    CHECK(strstr(text, "RegQueryValueEx(k->parameters, \"WkW120Image\"") != NULL);
    CHECK(strstr(text, "HcWdm120Key(version, &key)") != NULL);
    CHECK(strstr(text, "version = GetVersion()") != NULL);
    CHECK(strstr(text, "result = HcWdmImports(data, size, out, outCap);") != NULL);
    CHECK(strstr(text, "HcHostInstall(&hostOps, drivers, sourceDir)") != NULL);  /* install refreshes the image and makes the service */
    CHECK(strstr(text, "HcHostRegister(&hostOps, drivers, sourceDir)") != NULL); /* host register checks the service first */
    CHECK(strstr(text, "HcHostExit(") != NULL);                                 /* the command maps its result to an exit code */
    {
        /* install reads and holds every /inf INF before it changes the
         * host service, the driver file or the registry, and imports from
         * what it holds; no INF is opened a second time. */
        const char *start = strstr(text, "static int install(int argc, char **argv)");
        const char *hold = start ? strstr(start, "infHoldArgs(argc, argv, HOST_KEY \"\\\\Drivers\\\\\", &held, &ids, &quirks)") : NULL;
        const char *host = hold ? strstr(hold, "HcHostInstall(&hostOps, drivers, sourceDir)") : NULL;
        const char *installs = strstr(text, "static int installHeld(char **argv");
        const char *fits = installs ? strstr(installs, "return fail(\"the driver's path\");") : NULL;
        const char *copy = host ? strstr(host, "replaceDriver(drivers, full, target)") : NULL;
        const char *key = copy ? strstr(copy, "RegCreateKey(HKEY_LOCAL_MACHINE, key, &h)") : NULL;
        const char *import = key ? strstr(key, "if (infImportHeld(held, &infRegistry, stdout)) return 1;") : NULL;
        CHECK(start && hold && host && copy && key && import);
        /* The path of the driver is checked before the host or its service changes. */
        CHECK(fits && fits < strstr(installs, "HcHostInstall(&hostOps, drivers, sourceDir)"));
        {
            /* The driver's file is whole on the disk before it takes its name. */
            const char *whole = strstr(text, "static int copyWhole(");
            const char *copied = whole ? strstr(whole, "diskCopy(context, from, stage)") : NULL;
            const char *flush = copied ? strstr(copied, "flushed = FlushFileBuffers(file);") : NULL;
            const char *answer = flush ? strstr(flush, "return flushed != 0;") : NULL;
            const char *done = whole ? strstr(whole, "\n}") : NULL;
            const char *place = strstr(text, "static int replaceDriver(");
            const char *stage = place ? strstr(place, "if (copyWhole(NULL, from, stage)) {") : NULL;
            const char *move = stage ? strstr(stage, "MoveFileExA(stage, to, MOVEFILE_REPLACE_EXISTING") : NULL;
            const char *stop = place ? strstr(place, "\n}") : NULL;
            CHECK(whole && copied && flush && answer && done && answer < done);
            CHECK(place && stage && move && stop && move < stop && !strstr(text, "CopyFile(full"));
        }
        {
            /* So is the host's image, before a service names it. */
            const char *prepare = strstr(text, "* leaves nothing that stops the next one. */");
            const char *files = prepare ? strstr(prepare, "dataCopyWhole, dataMoveNew") : NULL;
            const char *renew = files ? strstr(files, "placed = replaceDriver(drivers, from, to);") : NULL;
            const char *first = renew ? strstr(renew, "placed = HcPlaceHostImage(&disk, sameImage, drivers, from, to, stray);") : NULL;
            const char *disk = first ? strstr(first, "flushed = FlushFileBuffers(volumeHandle);") : NULL;
            const char *stop = prepare ? strstr(prepare, "\n}") : NULL;
            CHECK(prepare && files && renew && first && disk && stop && disk < stop && !strstr(text, "CopyFile(from, to, !replace)"));
        }
        {
            /* From Windows 2000 on install is refused before an INF is held or anything changed. */
            const char *parse = start ? strstr(start, "return infParse(argc, argv, HOST_KEY") : NULL;
            const char *refuse = start ? strstr(start, "if (!HcHostDriversApply(GetVersion())) {") : NULL;
            const char *message = refuse ? strstr(refuse, "RDC INF Converter if it needs one); nothing was changed.\\n\");") : NULL;
            const char *refused = message ? strstr(message, "return 2;") : NULL;
            CHECK(parse && refuse && hold && parse < refuse && message && refused && refused < hold);
        }
        {
            /* host register is refused the same way, before the image or the service is touched. */
            const char *start = strstr(text, "static int hostRegister(int argc, char **argv)");
            const char *refuse = start ? strstr(start, "if (!HcHostDriversApply(GetVersion())) {") : NULL;
            const char *module = start ? strstr(start, "GetModuleFileName(NULL, sourceDir, MAX_PATH)") : NULL;
            const char *made = start ? strstr(start, "HcHostRegister(&hostOps, drivers, sourceDir)") : NULL;
            CHECK(refuse && module && made && refuse < module && module < made);
        }
        {
            /* start and boot are refused there too, before the service manager is opened. */
            static const char *const heads[] = { "static int setBoot(int early)", "static int startHost(void)" };
            unsigned i;
            for (i = 0; i < sizeof(heads) / sizeof(heads[0]); ++i) {
                const char *start = strstr(text, heads[i]);
                const char *refuse = start ? strstr(start, "if (!HcHostDriversApply(GetVersion())) {") : NULL;
                const char *scm = start ? strstr(start, "OpenSCManager(") : NULL;
                CHECK(refuse && scm && refuse < scm);
            }
            {
                /* boot asks whether the PC starts from USB, and whether early start is on, before it writes. */
                const char *start = strstr(text, heads[0]);
                const char *held = start ? strstr(start, "if (held) { printf(EARLY_HELD_TEXT); return 3; }") : NULL;
                const char *applied = held ? strstr(held, "applied = unfinished < 0 ? -1 : WkEarlyApplied(&earlyOps);") : NULL;
                const char *half = held ? strstr(held, "if (unfinished > 0) { printf(EARLY_UNFINISHED_TEXT); return 2; }") : NULL;
                const char *write = start ? strstr(start, "ChangeServiceConfig(") : NULL;
                CHECK(held && half && applied && write && half < applied && applied < write);
            }
            {
                /* host register and install set early start once their own work stands. */
                const char *start = strstr(text, "static int hostRegister(int argc, char **argv)");
                const char *set = start ? strstr(start, "if (result == HC_HOST_CREATED && !setup) earlyAutomatic();") : NULL;
                const char *next = start ? strstr(start, "static int hostUnregister(") : NULL;
                CHECK(set && next && set < next);
                start = strstr(text, "static int install(int argc, char **argv)");
                set = start ? strstr(start, "earlyAutomatic();") : NULL;
                next = start ? strstr(start, "static int hostRegister(") : NULL;
                CHECK(set && next && set < next);
            }
        }
        {
            /* A command given WDMHOST as its service refuses it from Windows 2000 on before it
             * makes the service or writes under its key. */
            static const struct { const char *head, *refuse, *write; } sites[] = {
                { "static int serviceLoad(const char *name)",
                  "if (HcHostServiceRefused(name, GetVersion())) {", "CreateService(" },
                { "static int wdm120Stubs(int argc, char **argv)",
                  "if (!release && HcHostServiceRefused(argv[3], GetVersion())) {", "adoptionApply(" },
            };
            unsigned i;
            for (i = 0; i < sizeof(sites) / sizeof(sites[0]); ++i) {
                const char *start = strstr(text, sites[i].head);
                const char *refuse = start ? strstr(start, sites[i].refuse) : NULL;
                const char *message = refuse ? strstr(refuse, "HC_HOST_SERVICE_REFUSAL);") : NULL;
                const char *refused = message ? strstr(message, "return 2;") : NULL;
                const char *write = start ? strstr(start, sites[i].write) : NULL;
                CHECK(refuse && message && refused && write && refused < write);
            }
        }
        CHECK(strstr(text, "infCollectArgs(") == NULL && strstr(text, "infImportArgs(") == NULL);
    }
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
    /* Adopt and release hold the SCM lock and the kit's mark through
     * the core transaction and held file cleanup. */
    CHECK(strstr(text, "disposition == REG_CREATED_NEW_KEY") != NULL &&
          strstr(text, "disposition == REG_OPENED_EXISTING_KEY") != NULL);
    {
        const char *declaration = strstr(text, "static int adoptionApply(");
        const char *apply = declaration ? strstr(declaration + 1, "static int adoptionApply(") : NULL;
        /* The wdm120 command: Windows 2000, XP, Server 2003 and Vista. */
        const char *version = strstr(text, "DWORD ntVersion = GetVersion() & 0x8000ffffUL;");
        const char *laterRelease = strstr(text, "ntVersion != 5 && ntVersion != 0x0105 && ntVersion != 0x0205 && ntVersion != 0x0006");
        const char *only = strstr(text, "wdm120 adopt, release and inuse are for Windows 2000, XP, Server 2003 and Vista");
        const char *call = strstr(text, "return adoptionApply(&HcWdm120Desc, argv[3], release, win2000);");
        const char *vista = only ? strstr(only, "if (ntVersion == 0x0006 && HcWks600VistaProtected(argv[3]))") : NULL;
        const char *resolve = apply ? strstr(apply, "GetProcAddress(advapi, \"LockServiceDatabase\")") : NULL;
        const char *lock = apply ? strstr(apply, "if (scm) lock = lockDatabase(scm);") : NULL;
        const char *take = apply ? strstr(apply, "int held = wdm120Take(&r);") : NULL;
        const char *refuse = apply ? strstr(apply, "if (held != HC_MARK_MADE) {") : NULL;
        const char *open = apply ? strstr(apply, "RegOpenKey(HKEY_LOCAL_MACHINE, service, &keys.service)") : NULL;
        const char *run = apply ? strstr(apply, "coreResult = keys.desc == &HcWdm600Desc ? HcWdm600(&ops, drivers, release, &why)") : NULL;
        const char *wdmRun = run;
        const char *close = run ? strstr(run, "stubHeldClose();") : NULL;
        const char *away = apply ? strstr(apply, "r = RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY);") : NULL;
        const char *unlock = apply ? strstr(apply, "unlockDatabase(lock);") : NULL;
        const char *service = apply ? strstr(apply, "ops.service = name;") : NULL;
        const char *copy = apply ? strstr(apply, "ops.copy = copySupported ? stubCopyPlain : NULL;") : NULL;
        const char *callback = strstr(text, "static int stubCopyPlain(");
        const char *copyNew = callback ? strstr(callback, "CREATE_NEW") : NULL;
        const char *callbackEnd = callback ? strstr(callback, "\n}") : NULL;
        const char *remove = apply ? strstr(apply, "ops.remove = copySupported ? copyRemove : NULL;") : NULL;
        const char *taken = apply ? strstr(apply, "ops.taken = copySupported ? stubTaken : NULL;") : NULL;
        const char *identity = apply ? strstr(apply, "ops.identity = copySupported ? stubIdentity : NULL;") : NULL;
        const char *stopped = apply ? strstr(apply, "ops.stopped = serviceStopped;") : NULL;
        const char *scan = strstr(text, "static int stubTaken(");
        const char *scanEnd = scan ? strstr(scan, "static int stubIdentity(") : NULL;
        const char *wdmValue = scan ? strstr(scan, "stubValueTaken(keys.parameters, HcWdm120Desc.copyValue, name)") : NULL;
        const char *ndisValue = scan ? strstr(scan, "stubValueTaken(keys.parameters, \"WkNdis51StubCopy\", name)") : NULL;
        CHECK(vista && call && vista < call);
        CHECK(version && laterRelease && only && call && version < laterRelease && laterRelease < only && only < call);
        CHECK(resolve && lock && take && refuse && open &&
              resolve < lock && lock < take && take < refuse && refuse < open);
        CHECK(open && run && open < run);
        CHECK(close && away && unlock && run < close && close < away && away < unlock);
        CHECK(wdmRun && service && service < wdmRun && copy && copy < wdmRun && remove && remove < wdmRun);
        CHECK(wdmRun && taken && taken < wdmRun && identity && identity < wdmRun && stopped && stopped < wdmRun);
        CHECK(apply && callbackEnd && callbackEnd < apply && copyNew && copyNew < callbackEnd);
        CHECK(scanEnd && wdmValue && ndisValue && wdmValue < scanEnd && ndisValue < scanEnd);
    }
    {
        /* Case "replacement between create and reopen": the copy is made
         * with CREATE_NEW and share none, fingerprinted through that handle,
         * which stays held for the commit or the rollback. */
        const char *copy = strstr(text, "static int stubCopyPlain(");
        const char *end = copy ? strstr(copy, "\n}") : NULL;
        const char *create = copy ? strstr(copy, "CreateFile(to, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL)") : NULL;
        const char *held = create ? strstr(create, "stubHeldFile = file;") : NULL;
        const char *print = held ? strstr(held, "stubFingerprint(file, id, cap)") : NULL;
        const char *finger = strstr(text, "static int stubFingerprint(");
        const char *fingerEnd = finger ? strstr(finger, "\n}") : NULL;
        const char *index = finger ? strstr(finger, "info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow") : NULL;
        const char *links = finger ? strstr(finger, "info.nNumberOfLinks > 1") : NULL;
        int ok = end && create && held && print && print < end && !strstr(text, "CopyFile(from, to, TRUE)") &&
                 fingerEnd && index && links && index < fingerEnd && links < fingerEnd;
        if (!ok)
            printf("case \"replacement between create and reopen\": stubCopyPlain does not create, hold and "
                   "fingerprint the copy through one handle, or the fingerprint lacks the file index or link count\n");
        CHECK(ok);
    }
    {
        /* Case "readable copy, delete denied": the identity opens read only
         * unless a removal follows. */
        const char *identity = strstr(text, "static int stubIdentity(");
        const char *end = identity ? strstr(identity, "\n}") : NULL;
        const char *access = identity ? strstr(identity, "remove ? GENERIC_READ | DELETE | FILE_WRITE_ATTRIBUTES : GENERIC_READ") : NULL;
        const char *share = access ? strstr(access, "remove ? 0 : FILE_SHARE_READ") : NULL;
        int ok = end && access && share && share < end;
        if (!ok)
            printf("case \"readable copy, delete denied\": stubIdentity does not open read only when no removal follows\n");
        CHECK(ok);
    }
}

static void value(HcValue *v, const char *text, unsigned long type)
{
    memset(v, 0, sizeof(*v));
    v->present = 1; v->type = type; v->size = (unsigned long)strlen(text) + 1;
    memcpy(v->data, text, v->size);
}

static int sameValues(const HcValue *a, const HcValue *b, int count)
{
    int i;
    for (i = 0; i < count; ++i) {
        if (a[i].present != b[i].present) return 0;
        if (a[i].present && (a[i].type != b[i].type || a[i].size != b[i].size ||
            memcmp(a[i].data, b[i].data, a[i].size))) return 0;
    }
    return 1;
}

/* --------------------------------------------------- WDM 1.20 adoption */
/* ---------------------------------------------------- NT stub adoption */
typedef struct {
    char paths[4][HC_PATH_CAP];
    const char *identities[4];        /* each file's content (its size and hashes) */
    unsigned long indexes[4];         /* each file's index on the volume */
    int links[4];                     /* each file's link count; 0 is one */
    unsigned long made;               /* the file indexes given so far */
    int count;
} WdmFiles;

#define STUB_ID "4096-0badf00d-0000cafe"
#define VENDOR_ID "4096-00000000-00000001"
typedef struct {
    /* ImagePath, saved, image, Start, other saved, other image, copy,
     * and identity. */
    HcValue values[8];
    Image image;
    int hasDriver, hasStub, hasSupplement, hasUsbd, writes, failAt, failAt2, readFail, startReadFail;
    char expected[HC_PATH_CAP], stub[HC_PATH_CAP], supplement[HC_PATH_CAP];
    char foreignModule[32];
    int written[16], writtenCount;   /* the indices successfully written, in order */
    WdmFiles localFiles, *files;
    int copies, removes, copyFail, removeFail, blockProbes, probes;
    int stopped, identityFail, identities, takenFail, allTaken, takenChecks, idReadFail;
    const char *takenNames[4];
    char removed[HC_PATH_CAP];
    /* SWAPAFTERCOPY: another party renames each new copy away as soon as it
     * is made and puts a file of its own (SWAPID) at the name.
     * DELETEDENIED: the copy's ACL denies an open with delete rights. */
    int swapAfterCopy, deleteDenied;
    const char *swapId;
    unsigned long createdIndex, swapIndex;
    /* The file the core holds open (by its index) and the path it was
     * opened by: the copy's creation, or an identity read for a removal. */
    unsigned long heldIndex;
    char heldPath[HC_PATH_CAP];
    int identityRemoves;              /* identity reads that asked for delete rights */
} WdmAdopt;

static int wdmAdoptRead(void *context, int which, HcValue *v)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (which == 3 && a->startReadFail) return -1;
    if (a->readFail || (which == 7 && a->idReadFail)) return -1;
    *v = a->values[which];
    return v->present;
}

static int wdmAdoptWrite(void *context, int which, const HcValue *v)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int n = ++a->writes;
    if (n == a->failAt || n == a->failAt2) return 0;
    a->values[which] = *v;
    if (a->writtenCount < (int)(sizeof(a->written) / sizeof(a->written[0])))
        a->written[a->writtenCount++] = which;
    return 1;
}

static int wdmImports(void *context, const char *path, const char *module)
{
    WdmAdopt *a = (WdmAdopt *)context;
    CHECK(!strcmp(path, a->expected));
    return a->hasDriver ? HcImportsModule(a->image.bytes, a->image.size, module) : -1;
}

static int wdmFileIndex(const WdmFiles *files, const char *path)
{
    int i;
    for (i = 0; i < files->count; ++i)
        if (hcSame(files->paths[i], path)) return i;
    return -1;
}

/* The slot of the file with volume index INDEX, wherever it is now. */
static int wdmSlotOfIndex(const WdmFiles *files, unsigned long index)
{
    int i;
    for (i = 0; index && i < files->count; ++i)
        if (files->indexes[i] == index) return i;
    return -1;
}

/* The identity text the identity operation gives for the file in slot I:
 * its content, the volume serial number 0000abcd and its file index. */
static const char *wdmFileId(const WdmFiles *files, int i, char *out)
{
    snprintf(out, 96, "%s-0000abcd-%08lx%08lx", files->identities[i] ? files->identities[i] : "", 0UL,
                     files->indexes[i]);
    return out;
}

/* Takes slot I out of FILES, the last file moving into it. */
static void wdmDropSlot(WdmFiles *files, int i)
{
    --files->count;
    if (i != files->count) {
        strcpy(files->paths[i], files->paths[files->count]);
        files->identities[i] = files->identities[files->count];
        files->indexes[i] = files->indexes[files->count];
        files->links[i] = files->links[files->count];
    }
}

/* The slot of the file the core holds open by PATH, else of the file at PATH. */
static int wdmOpenSlot(const WdmAdopt *a, const char *path)
{
    int i = a->heldIndex && hcSame(a->heldPath, path) ? wdmSlotOfIndex(a->files, a->heldIndex) : -1;
    return i >= 0 ? i : wdmFileIndex(a->files, path);
}

static int wdmExists(void *context, const char *path)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (!strcmp(path, DRIVERS "\\USBD.SYS")) return a->hasUsbd;
    if (!strcmp(path, a->supplement)) return a->hasSupplement;
    if (!strcmp(path, a->stub)) return a->hasStub;
    ++a->probes;
    return a->blockProbes || wdmFileIndex(a->files, path) >= 0;
}

/* The copy is read back through the handle that made it (the slot of its
 * index), after any swap; it stays held for remove. */
static int wdmCopy(void *context, const char *from, const char *to, char *id, int cap)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int i = wdmFileIndex(a->files, to);
    char text[96];
    ++a->copies;
    CHECK(!strcmp(from, a->stub) && a->hasStub);
    CHECK(i < 0);
    if (a->copyFail) return 0;
    if (i < 0) {
        CHECK(a->files->count < 4);
        if (a->files->count >= 4) return 0;
        i = a->files->count++;
    }
    strcpy(a->files->paths[i], to);
    a->files->identities[i] = STUB_ID;
    a->files->indexes[i] = a->createdIndex = ++a->files->made;
    a->files->links[i] = 1;
    if (a->swapAfterCopy) {
        /* Another party renames the new file away and makes its own at the name. */
        int j = a->files->count;
        CHECK(j < 4);
        if (j >= 4) return 0;
        ++a->files->count;
        strcpy(a->files->paths[i], DRIVERS "\\MOVED.SYS");
        strcpy(a->files->paths[j], to);
        a->files->identities[j] = a->swapId;
        a->files->indexes[j] = a->swapIndex = ++a->files->made;
        a->files->links[j] = 1;
    }
    a->heldIndex = a->createdIndex;
    strcpy(a->heldPath, to);
    i = wdmSlotOfIndex(a->files, a->createdIndex);
    ++a->identities;
    if (a->identityFail || strlen(wdmFileId(a->files, i, text)) >= (size_t)cap) {
        /* Not read back: the copy removes what it made, through its handle. */
        ++a->removes;
        strcpy(a->removed, to);
        if (a->removeFail || a->identityFail) return -1;
        a->heldIndex = 0;
        wdmDropSlot(a->files, i);
        return 0;
    }
    strcpy(id, text);
    return 1;
}

/* Removes through the held handle when it was opened by PATH. */
static int wdmRemove(void *context, const char *path)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int i = wdmOpenSlot(a, path);
    ++a->removes;
    strcpy(a->removed, path);
    CHECK(i >= 0);
    if (a->removeFail || a->identityFail) return 0;
    a->heldIndex = 0;
    if (i >= 0) wdmDropSlot(a->files, i);
    return 1;
}

static int wdmTaken(void *context, const char *name)
{
    WdmAdopt *a = (WdmAdopt *)context;
    unsigned i;
    ++a->takenChecks;
    if (a->takenFail) return -1;
    for (i = 0; i < sizeof(a->takenNames) / sizeof(a->takenNames[0]); ++i)
        if (a->takenNames[i] && hcSame(a->takenNames[i], name)) return 1;
    return a->allTaken;
}

/* REMOVE asks for delete rights, which DELETEDENIED refuses, and holds the
 * file read for the removal. */
static int wdmIdentity(void *context, const char *path, char *out, int cap, int remove)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int i = wdmOpenSlot(a, path);
    char id[96];
    ++a->identities;
    if (remove) ++a->identityRemoves;
    if (a->identityFail) return -1;
    if (i < 0) return 0;
    if ((remove && a->deleteDenied) || !a->files->identities[i]) return -1;
    wdmFileId(a->files, i, id);
    if (strlen(id) >= (size_t)cap) return -1;
    strcpy(out, id);
    if (remove) {
        a->heldIndex = a->files->indexes[i];
        strcpy(a->heldPath, path);
    }
    return a->files->links[i] > 1 ? 2 : 1;
}

static int wdmStopped(void *context, const char *service)
{
    CHECK(service && *service);
    return ((WdmAdopt *)context)->stopped;
}

static int wdmForeign(void *context, const char *path, char *out, int outCap)
{
    WdmAdopt *a = (WdmAdopt *)context;
    CHECK(!strcmp(path, a->expected));
    if (!a->foreignModule[0])
        return HcWdmImports(a->image.bytes, a->image.size, out, outCap);
    if (outCap < HC_IMPORT_CAP) return -1;
    snprintf(out, (size_t)outCap, "%s", a->foreignModule);
    return 1;
}

static HcAdoption wdmOps = {NULL, wdmAdoptRead, wdmAdoptWrite, wdmImports, wdmExists, wdmForeign,
                           wdmCopy, wdmRemove, "example", wdmTaken, wdmIdentity, wdmStopped, NULL};

static void wdmInit(WdmAdopt *a, const char *path, int usb, unsigned long type)
{
    static const char *modules[] = {"ntoskrnl.exe", "UsBd.SyS"};
    unsigned char start[4];
    memset(a, 0, sizeof(*a));
    value(&a->values[0], path, type);
    build(&a->image, modules, usb ? 2 : 1);
    a->hasDriver = a->hasStub = a->hasSupplement = 1;
    a->hasUsbd = usb;
    strcpy(a->expected, DRIVERS "\\vendor.sys");
    strcpy(a->stub, usb ? DRIVERS "\\WKW120U.SYS" : DRIVERS "\\WKW120L.SYS");
    strcpy(a->supplement, DRIVERS "\\WKW120.SYS");
    start[0] = 3; start[1] = start[2] = start[3] = 0;   /* demand start */
    a->values[3].present = 1; a->values[3].type = 4; a->values[3].size = 4;
    memcpy(a->values[3].data, start, 4);
    a->files = &a->localFiles;
    a->stopped = 1;
    wdmOps.context = a;
    wdmOps.service = "example";
}

static void adoptionNeedsUsbd(void)
{
    static const char *cameraModules[] = {"ntoskrnl.exe", "KS.SYS", "USBD.SYS"};
    WdmAdopt wdm;
    HcValue wdmOriginal[8];
    const char *why;
    int variant;

    for (variant = 0; variant < 3; ++variant) {
        wdmInit(&wdm, "vendor.sys", variant != 0, 1);
        if (variant == 2) {
            build(&wdm.image, cameraModules, 3);
            strcpy(wdm.stub, DRIVERS "\\WKW120A.SYS");
        }
        wdm.hasUsbd = 0;
        if (variant) {
            /* Refused before the private copy is made: no copy, no removal, no value. */
            CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && wdm.writes == 0);
            CHECK(HcAdoptExitCode(0, why) == 3);
            CHECK(wdm.copies == 0 && wdm.removes == 0 && wdm.files->count == 0);
            CHECK(!wdm.values[0].present || !strcmp((char *)wdm.values[0].data, "vendor.sys"));
            CHECK(!wdm.values[1].present && !wdm.values[2].present &&
                  !wdm.values[6].present && !wdm.values[7].present);
            memcpy(wdmOriginal, wdm.values, sizeof(wdmOriginal));
            wdm.hasUsbd = -1;
            CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && wdm.writes == 0);
            CHECK(HcAdoptExitCode(0, why) == 1);
            CHECK(!strcmp(why, "cannot check for USBD.SYS in System32\\Drivers"));
            CHECK(wdm.copies == 0 && wdm.removes == 0 && wdm.files->count == 0);
            CHECK(sameValues(wdm.values, wdmOriginal, 8));
            wdm.hasUsbd = 1;
        }
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        CHECK(wdm.copies == 1 && wdm.files->count == 1 && wdm.values[6].present && wdm.values[7].present);
        CHECK(((char *)wdm.values[6].data)[2] == wdm.stub[strlen(DRIVERS) + 7]);
        CHECK(!strncmp((char *)wdm.values[0].data, "System32\\Drivers\\WK", 19) &&
              strstr(why, "(copy WK") != NULL);
        wdm.hasUsbd = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    }

    CHECK(HcAdoptExitCode(0, why) == 1);
}

static void wksWideImage(Image *im)
{
    unsigned char *opt = im->bytes + 0x98;
    memmove(opt + 240, opt + 224, 40);
    memmove(opt + 112, opt + 96, 128);
    put32(opt + 108, 16);
    put16(opt, 0x20b);
    put16(im->bytes + 0x84, HC_MACHINE_AMD64);
    put16(im->bytes + 0x94, 240);
}

static unsigned wksMachine;
static char wksDigest[65];

static int wksFixtureClassify(void *context, const char *path, int *usb, char *foreign)
{
    WdmAdopt *a = (WdmAdopt *)context;
    CHECK(hcSame(path, a->expected));
    return a->hasDriver ? HcWks600Classify(a->image.bytes, a->image.size, wksMachine, usb, foreign) : -1;
}

static int wksFixtureCopy(void *context, const char *from, const char *to, char *id, int cap)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int result = wdmCopy(context, from, to, id, cap);
    if (result == 1) {
        CHECK(cap >= 65);
        strcpy(id, wksDigest);
        a->files->identities[wdmFileIndex(a->files, to)] = wksDigest;
    }
    return result;
}

static int wksFixtureIdentity(void *context, const char *path, char *id, int cap, int remove)
{
    WdmAdopt *a = (WdmAdopt *)context;
    int result = wdmIdentity(context, path, id, cap, remove);
    if (result > 0) strcpy(id, a->files->identities[wdmFileIndex(a->files, path)]);
    return result;
}

static HcAdoption wksFixture(WdmAdopt *a, const char *image, int usb, const char *service)
{
    HcAdoption ops;
    wdmInit(a, image, usb, 2);
    strcpy(a->stub, usb ? DRIVERS "\\WKS600U.SYS" : DRIVERS "\\WKS600L.SYS");
    ops = wdmOps;
    ops.service = service;
    ops.copy = wksFixtureCopy;
    ops.identity = wksFixtureIdentity;
    ops.wks600Classify = wksFixtureClassify;
    return ops;
}

static int wksLostWrite(void *context, int which, const HcValue *v)
{
    WdmAdopt *a = (WdmAdopt *)context;
    if (which == 2 && a->writes == 1) {
        ++a->writes;
        return 1;
    }
    return wdmAdoptWrite(context, which, v);
}

static int wksStoppedBeforeCopy(void *context, const char *service)
{
    WdmAdopt *a = (WdmAdopt *)context;
    return a->copies ? 0 : wdmStopped(context, service);
}

/* The WDM 6.00 scheme uses one native-machine template copy per service. */
static void wdm600Adoption(void)
{
    static const char *duplicateUsb[] = { "ntoskrnl.exe", "usbd.sys", "USBD.SYS" };
    static const char *duplicateKernel[] = { "ntoskrnl.exe", "NTOSKRNL.EXE" };
    Image duplicate;
    static const char *ks[] = { "ntoskrnl.exe", "KS.SYS" };
    static const char *km[] = { "ntoskrnl.exe", "NDIS.SYS", "WDFLDR.SYS" };
    static const char *foreign[] = { "ntoskrnl.exe", "vendor.dll" };
    const char *relative = "System32\\Drivers\\vendor.sys";
    const char *absolute = "\\??\\" DRIVERS "\\vendor.sys";
    WdmAdopt a, b;
    HcAdoption ops, other;
    HcValue original[8], adopted[8];
    const char *why;
    int usb, arch, stage;
    char oversized[248];

    for (usb = 0; usb < 2; ++usb) {
        wdmInit(&a, "System32\\Drivers\\vendor.sys", usb, 2);
        strcpy(a.stub, usb ? DRIVERS "\\WKS600U.SYS" : DRIVERS "\\WKS600L.SYS");
        a.hasSupplement = 0;   /* no WKW120.SYS: the stub carries the names */
        a.supplement[0] = 0;
        a.stopped = 0;   /* The shared 6.00 stub keeps record 0088's service-state policy. */
        memcpy(original, a.values, sizeof(original));
        CHECK(HcAdoptCore(&wdmOps, &HcWdm600LegacyDesc, DRIVERS, 0, &why) == 1);
        CHECK(a.values[0].type == 2 && !strcmp((char *)a.values[0].data,
              usb ? "System32\\Drivers\\WKS600U.SYS" : "System32\\Drivers\\WKS600L.SYS"));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        CHECK(HcAdoptCore(&wdmOps, &HcWdm600LegacyDesc, DRIVERS, 0, &why) == 0 && a.writes == 0);   /* already adopted */
        CHECK(HcAdoptCore(&wdmOps, &HcWdm600LegacyDesc, DRIVERS, 1, &why) == 1);
        CHECK(sameValues(a.values, original, 8));
        a.hasStub = 0;
        CHECK(HcAdoptCore(&wdmOps, &HcWdm600LegacyDesc, DRIVERS, 0, &why) == 0 && strstr(why, "stub"));
    }

    hcSha256Text("abc", 3, wksDigest);
    CHECK(!strcmp(wksDigest, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    for (arch = 0; arch < 2; ++arch) {
        wksMachine = arch ? HC_MACHINE_AMD64 : HC_MACHINE_X86;
        build(&duplicate, duplicateUsb, 3);
        if (arch) wksWideImage(&duplicate);
        CHECK(HcWks600Imports(duplicate.bytes, duplicate.size, "usbd.sys", wksMachine) == 1);
        CHECK(!hcWks600Template(duplicate.bytes, duplicate.size, "WKS600U.SYS", wksMachine));
        build(&duplicate, duplicateKernel, 2);
        if (arch) wksWideImage(&duplicate);
        CHECK(!hcWks600Template(duplicate.bytes, duplicate.size, "WKS600L.SYS", wksMachine));
        for (usb = 0; usb < 2; ++usb) {
            const char *first = usb ? "WKS600U_alpha.SYS" : "WKS600L_alpha.SYS";
            const char *second = usb ? "WKS600U_Beta.SYS" : "WKS600L_Beta.SYS";
            ops = wksFixture(&a, relative, usb, "alpha");
            other = wksFixture(&b, absolute, usb, "Beta");
            b.files = a.files;
            memcpy(original, b.values, sizeof(original));
            if (arch) {
                wksWideImage(&a.image);
                wksWideImage(&b.image);
            }
            CHECK(HcWks600Imports(a.image.bytes, a.image.size, "usbd.sys", wksMachine) == usb);
            CHECK(hcWks600Template(a.image.bytes, a.image.size, hcPathLeaf(a.stub), wksMachine));
            CHECK(!hcWks600Template(a.image.bytes, a.image.size, "vendor.sys", wksMachine));
            CHECK(!hcWks600Template(a.image.bytes, a.image.size,
                                    usb ? "WKS600L.SYS" : "WKS600U.SYS", wksMachine));
            CHECK(HcWks600Imports(a.image.bytes, a.image.size, "usbd.sys",
                                  arch ? HC_MACHINE_X86 : HC_MACHINE_AMD64) == -1);
            CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 1);
            CHECK(HcWdm600(&other, DRIVERS, 0, &why) == 1);
            CHECK(a.files->count == 2 && hcSame(hcPathLeaf((char *)a.values[0].data), first));
            CHECK(hcSame(hcPathLeaf((char *)b.values[0].data), second));
            CHECK(!strcmp((char *)b.values[2].data, "vendor.sys"));
            CHECK(!strcmp((char *)b.values[7].data, wksDigest));
            memcpy(adopted, b.values, sizeof(adopted));
            b.writes = 0;
            CHECK(HcWdm600(&other, DRIVERS, 0, &why) == 0 && b.writes == 0);
            b.stopped = 0;
            CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 0 && b.writes == 0);
            b.stopped = 1;
            for (stage = 1; stage <= 5; ++stage) {
                b.writes = 0;
                b.failAt = stage;
                CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 0);
                CHECK(sameValues(b.values, adopted, 8) && a.files->count == 2);
            }
            b.failAt = b.writes = 0;
            b.removeFail = 1;
            CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 0);
            CHECK(sameValues(b.values, adopted, 8) && a.files->count == 2);
            b.removeFail = 0;
            a.files->identities[1] = STUB_ID;
            CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 0);
            CHECK(sameValues(b.values, adopted, 8) && a.files->count == 2);
            a.files->identities[1] = wksDigest;
            a.files->links[1] = 2;
            CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 0 && a.files->count == 2);
            a.files->links[1] = 1;
            b.takenNames[0] = second;
            CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 0 && a.files->count == 2);
            b.takenNames[0] = NULL;
            value(&b.values[0], a.files->paths[1], 2); /* absolute live path */
            CHECK(HcWdm600(&other, DRIVERS, 1, &why) == 1);
            CHECK(sameValues(b.values, original, 8) && a.files->count == 1);
            CHECK(HcWdm600(&ops, DRIVERS, 1, &why) == 1 && a.files->count == 0);
        }
    }

    wksMachine = HC_MACHINE_X86;
    for (stage = 1; stage <= 5; ++stage) {
        ops = wksFixture(&a, relative, 0, "example");
        memcpy(original, a.values, sizeof(original));
        a.failAt = stage;
        CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0);
        CHECK(sameValues(a.values, original, 8) && a.files->count == 0);
        a.failAt = a.writes = 0;
        CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 1);
        CHECK(HcWdm600(&ops, DRIVERS, 1, &why) == 1);
    }
    ops = wksFixture(&a, relative, 0, "example");
    memcpy(original, a.values, sizeof(original));
    ops.stopped = wksStoppedBeforeCopy;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && a.copies == 1 && !a.writes);
    CHECK(sameValues(a.values, original, 8) && a.files->count == 0);
    ops = wksFixture(&a, relative, 0, "example");
    ops.write = wksLostWrite;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0);
    CHECK(sameValues(a.values, original, 8) && a.files->count == 0);

    ops = wksFixture(&a, relative, 0, "example");
    wksMachine = HC_MACHINE_AMD64;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && !a.writes && !a.copies);
    wksMachine = HC_MACHINE_X86;
    build(&a.image, ks, 2);
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && strstr(why, "AVStream"));
    build(&a.image, foreign, 2);
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && strstr(why, "vendor.dll") && !a.copies);
    build(&a.image, km, 2);
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && strstr(why, "ndis.sys") && !a.copies);
    for (arch = 0; arch < 2; ++arch) {
        ops = wksFixture(&a, relative, 0, "example");
        wksMachine = arch ? HC_MACHINE_AMD64 : HC_MACHINE_X86;
        build(&a.image, km, 3);
        if (arch) wksWideImage(&a.image);
        put32(a.image.bytes + 0x228, 0x3100);
        put32(a.image.bytes + 0x300, 0x3200);
        strcpy((char *)a.image.bytes + 0x402, "WdfUnsupported");
        CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && strstr(why, "WdfUnsupported"));
        strcpy((char *)a.image.bytes + 0x402, "WdfVersionBind");
        CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 1);
        CHECK(HcWdm600(&ops, DRIVERS, 1, &why) == 1);
    }
    wksMachine = HC_MACHINE_X86;
    ops = wksFixture(&a, relative, 1, "example");
    a.hasUsbd = 0;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && HcAdoptExitCode(0, why) == 3);
    a.hasUsbd = 1;
    a.hasStub = 0;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && strstr(why, "missing"));
    a.hasStub = 1;
    a.stopped = 0;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && a.copies == 0);
    a.stopped = 1;
    a.takenNames[0] = "wks600u_EXAMPLE.sys";
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && a.copies == 0);
    a.takenNames[0] = NULL;
    a.files->count = 1;
    strcpy(a.files->paths[0], DRIVERS "\\WKS600U_example.SYS");
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && a.copies == 0 && a.files->count == 1);
    a.files->count = 0;
    value(&a.values[0], "C:\\Other\\vendor.sys", 2);
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && !a.writes);
    value(&a.values[0], relative, 2);
    ops.service = "bad/name";
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && !a.writes);
    CHECK(!hcWks600Driver("", DRIVERS));
    CHECK(!hcWks600Driver("System32\\Drivers\\", DRIVERS));
    CHECK(!hcWks600Driver(DRIVERS "\\", DRIVERS));
    CHECK(!hcWks600Driver("foo.sys:evil", DRIVERS));
    CHECK(!hcWks600Driver("NUL.sys", DRIVERS));
    CHECK(!hcWks600Driver(DRIVERS "\\COM1 .sys", DRIVERS));
    CHECK(!hcWks600Driver("LPT9.sys", DRIVERS));
    CHECK(hcWks600Driver("LPT10.sys", DRIVERS));
    CHECK(!hcWks600ServiceName("bad..name") && !hcWks600ServiceName("dot.") &&
          !hcWks600ServiceName("space ") && hcWks600ServiceName("valid.name"));
    CHECK(hcIsWks600Copy("WKS600L_space .SYS", "space "));
    CHECK(!hcIsWks600Copy("WKS600L_space .SYS", "space"));
    ops.service = "%TEMP%";
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && !a.writes);
    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = 0;
    ops.service = oversized;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && !a.writes);
    oversized[230] = 0;                     /* valid leaf, too long for this directory */
    ops.service = oversized;
    CHECK(HcWdm600(&ops, DRIVERS, 0, &why) == 0 && !a.writes);

    ops = wksFixture(&a, relative, 0, "example");
    value(&a.values[0], "System32\\Drivers\\WKS600L.SYS", 2);
    value(&a.values[1], absolute, 1);
    value(&a.values[2], "vendor.sys", 1);
    a.stopped = 0;
    CHECK(HcWdm600(&ops, DRIVERS, 1, &why) == 0 && !a.writes);
    a.stopped = 1;
    CHECK(HcWdm600(&ops, DRIVERS, 1, &why) == 1 && !a.removes);
    CHECK(!strcmp((char *)a.values[0].data, absolute) && a.values[0].type == 1);

    CHECK(HcWks600VistaProtected("wDFLDR") && HcWks600VistaProtected("Wdf01000"));
    CHECK(!HcWks600VistaProtected("Wdf01001"));
}

static void wdm120Adoption(void)
{
    static const char *paths[3] = {"vendor.sys", "System32\\Drivers\\vendor.sys", "\\SystemRoot\\System32\\Drivers\\vendor.sys"};
    WdmAdopt a;
    HcValue original[8], adopted[8];
    const char *why;
    int usb, form, type, stage;

    for (usb = 0; usb < 2; ++usb) for (form = 0; form < 3; ++form) for (type = 1; type <= 2; ++type) {
        wdmInit(&a, paths[form], usb, (unsigned long)type);
        memcpy(original, a.values, sizeof(original));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        CHECK(a.writes == 5 && a.writtenCount == 5 && a.written[0] == 1 && a.written[1] == 2 &&
              a.written[2] == 7 && a.written[3] == 6 && a.written[4] == 0);
        CHECK(a.values[0].type == 2 && !strcmp((char *)a.values[0].data,
              usb ? "System32\\Drivers\\WKU23EA1.SYS" : "System32\\Drivers\\WKL23EA1.SYS"));
        CHECK(a.values[1].type == (unsigned long)type && a.values[1].size == original[0].size &&
              !memcmp(a.values[1].data, original[0].data, original[0].size));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        CHECK(a.values[6].present && a.values[6].type == 1 && a.values[6].size == 13 &&
              !strcmp((char *)a.values[6].data, usb ? "WKU23EA1.SYS" : "WKL23EA1.SYS"));
        /* WDM 1.20 records the content part alone (record 0039). */
        CHECK(a.values[7].present && a.values[7].type == 1 && a.values[7].size == sizeof(STUB_ID) &&
              !strcmp((char *)a.values[7].data, STUB_ID));
        CHECK(a.copies == 1 && a.files->count == 1 && !strcmp(a.files->paths[0],
              usb ? DRIVERS "\\WKU23EA1.SYS" : DRIVERS "\\WKL23EA1.SYS"));
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
        CHECK(a.writes == 0 && a.removes == 0 && sameValues(a.values, adopted, 8));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
        CHECK(!strcmp(why, "released; original ImagePath restored"));
        CHECK(a.writes == 5 && a.writtenCount == 10 && a.written[5] == 0 && a.written[6] == 2 &&
              a.written[7] == 1 && a.written[8] == 7 && a.written[9] == 6);
        CHECK(sameValues(a.values, original, 8));
        CHECK(a.removes == 1 && a.files->count == 0 && !strcmp(a.removed,
              usb ? DRIVERS "\\WKU23EA1.SYS" : DRIVERS "\\WKL23EA1.SYS"));
        a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    }

    /* A write failure is rolled back, adopt and release alike. */
    for (stage = 1; stage <= 5; ++stage) {
        wdmInit(&a, "\\SystemRoot\\System32\\Drivers\\vendor.sys", 1, 2);
        memcpy(original, a.values, sizeof(original));
        a.failAt = stage;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
        CHECK(!strcmp(why, "registry write failed; service values restored"));
        CHECK(a.writes == 2 * stage - 1 && sameValues(a.values, original, 8));
        CHECK(a.copies == 1 && a.removes == 1 && a.files->count == 0);
        CHECK(!strcmp(a.removed, DRIVERS "\\WKU23EA1.SYS"));
        a.failAt = a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        memcpy(adopted, a.values, sizeof(adopted));
        a.writes = 0; a.failAt = stage;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0);
        CHECK(a.writes == 2 * stage - 1 && sameValues(a.values, adopted, 8));
        CHECK(a.removes == 1 && a.files->count == 1);
    }

    wdmInit(&a, "vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    a.failAt = 5; a.removeFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(!strcmp(why, "registry write failed; service values restored; WKL23EA1.SYS could not be deleted; delete it by hand"));
    CHECK(sameValues(a.values, original, 8) && a.removes == 1 &&
          a.files->count == 1 && wdmFileIndex(a.files, DRIVERS "\\WKL23EA1.SYS") == 0);

    /* An incomplete adopt rollback keeps the copy. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 1, 2);
    a.failAt = 5; a.failAt2 = 6;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == -1);
    CHECK(!strcmp(why, "registry write and rollback failed; check service values; WKU23EA1.SYS was left and may be named by ImagePath"));
    CHECK(a.copies == 1 && a.removes == 0 && a.files->count == 1 && a.values[6].present);

    wdmInit(&a, "System32\\Drivers\\vendor.sys", 1, 2);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    /* Fail the deletion of slot 6 and the undo of slot 2. */
    a.writes = a.writtenCount = 0; a.failAt = 5; a.failAt2 = 8;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == -1);
    CHECK(a.writes == 8 && a.writtenCount == 6 &&
          a.written[0] == 0 && a.written[1] == 2 && a.written[2] == 1 &&
          a.written[3] == 7 && a.written[4] == 7 && a.written[5] == 1);
    CHECK(!a.values[2].present && !strcmp((char *)a.values[0].data, "System32\\Drivers\\vendor.sys"));
    CHECK(!strcmp(why, "registry write and rollback failed; check service values"));
    CHECK(a.removes == 0 && a.files->count == 1);

    /* Refusals preserve every value and perform no writes. */
    wdmInit(&a, "\\SystemRoot\\vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(a.writes == 0 && sameValues(a.values, original, 8));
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
        CHECK(!strcmp((char *)a.values[0].data, "System32\\Drivers\\WKA23EA1.SYS"));
        CHECK(!strcmp(why, "adopted through WKW120A.SYS (copy WKA23EA1.SYS); original ImagePath saved"));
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

    /* Release requires the saved path, matching image name and a live stub. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "no saved WkW120OriginalImagePath"));
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    value(&a.values[1], "System32\\Drivers\\vendor.sys", 1);
    a.values[1].data[a.values[1].size - 1] = 'x';
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "saved ImagePath is not a string"));
    value(&a.values[1], "System32\\Drivers\\vendor.sys", 1);
    value(&a.values[2], "vendor.sys", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, hcAdoptMismatch));
    value(&a.values[0], "System32\\Drivers\\WKW120L.SYS", 2);
    value(&a.values[2], "other.sys", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, hcAdoptMismatch));

    /* A read failure of the main values is refused without a write. */
    wdmInit(&a, "System32\\Drivers\\vendor.sys", 0, 1);
    a.readFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && a.writes == 0);
    CHECK(!strcmp(why, "cannot read service values"));
}

static void wdm120StubCopies(void)
{
    static const char *otherPaths[] = {
        "D:\\foo\\WKL12345.SYS",
        "\\SystemRoot\\System32\\Drivers\\WKL12345.SYS"
    };
    static const char *copyPaths[] = {
        "D:\\foo\\WKL12345.SYS",
        "System32\\Drivers\\WKL12345.SYS",
        "\\SystemRoot\\System32\\Drivers\\WKL12345.SYS",
        "System32\\Drivers\\wka1a2b3.sys"
    };
    WdmAdopt a, b;
    HcAdoption incomplete;
    HcValue original[8], before[8];
    const char *why;
    int i;

    wdmInit(&a, "vendor.sys", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    wdmInit(&b, "vendor.sys", 0, 1);
    b.files = a.files;
    wdmOps.service = "second";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    CHECK(!strcmp((char *)a.values[0].data, "System32\\Drivers\\WKL23EA1.SYS"));
    CHECK(!strcmp((char *)b.values[0].data, "System32\\Drivers\\WKL8D4DD.SYS"));
    CHECK(!strcmp((char *)b.values[6].data, "WKL8D4DD.SYS"));
    CHECK(a.files->count == 2 && wdmFileIndex(a.files, DRIVERS "\\WKL23EA1.SYS") >= 0 &&
          wdmFileIndex(a.files, DRIVERS "\\WKL8D4DD.SYS") >= 0);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    CHECK(!strcmp(b.removed, DRIVERS "\\WKL8D4DD.SYS") &&
          a.files->count == 1 && wdmFileIndex(a.files, DRIVERS "\\WKL23EA1.SYS") >= 0);

    wdmInit(&a, "vendor.sys", 0, 1);
    wdmOps.service = "EXAMPLE";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    CHECK(!strcmp((char *)a.values[6].data, "WKL23EA1.SYS"));
    value(&a.values[0], "system32\\drivers\\wkl23ea1.sys", 2);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    CHECK(a.removes == 1 && !strcmp(a.removed, DRIVERS "\\WKL23EA1.SYS"));

    wdmInit(&a, "vendor.sys", 0, 1);
    strcpy(a.files->paths[a.files->count++], DRIVERS "\\wkl23ea1.sys");
    a.files->identities[0] = VENDOR_ID;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    CHECK(a.probes == 2 && !strcmp((char *)a.values[6].data, "WKL23EA2.SYS"));
    CHECK(!strcmp((char *)a.values[0].data, "System32\\Drivers\\WKL23EA2.SYS"));
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    CHECK(a.files->count == 1 && !strcmp(a.files->paths[0], DRIVERS "\\wkl23ea1.sys") &&
          !strcmp(a.files->identities[0], VENDOR_ID));

    wdmInit(&a, "vendor.sys", 0, 1);
    a.blockProbes = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(a.probes == 256 && !a.takenChecks && !a.copies && !a.writes && !a.removes);
    CHECK(strstr(why, "no free stub copy name") != NULL);

    wdmInit(&a, "vendor.sys", 0, 1);
    a.takenNames[0] = "wkl23ea1.sys";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    CHECK(a.probes == 2 && a.takenChecks == 2 && a.copies == 1 &&
          !strcmp((char *)a.values[6].data, "WKL23EA2.SYS"));

    wdmInit(&a, "vendor.sys", 0, 1);
    a.takenFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(a.probes == 1 && a.takenChecks == 1 && !a.copies && !a.writes && !a.removes);
    CHECK(!strcmp(why, "cannot read the other services' stub copy names"));

    wdmInit(&a, "vendor.sys", 0, 1);
    a.allTaken = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(a.probes == 256 && a.takenChecks == 256 && !a.copies && !a.writes && !a.removes);
    CHECK(strstr(why, "no free stub copy name") != NULL);

    /* The two service names hash to the same first probe. */
    wdmInit(&a, "vendor.sys", 0, 1);
    wdmOps.service = "service28";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    CHECK(!strcmp((char *)a.values[6].data, "WKL320AE.SYS"));
    a.files->count = 0;   /* The first copy was deleted outside HOSTCTL. */
    wdmInit(&b, "vendor.sys", 0, 1);
    b.files = a.files;
    b.takenNames[0] = (const char *)a.values[6].data;
    wdmOps.service = "service2134";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    CHECK(b.probes == 2 && !strcmp((char *)b.values[6].data, "WKL320AF.SYS"));
    wdmOps.context = &a;
    wdmOps.service = "service28";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    CHECK(!strcmp(why, "released; original ImagePath restored; WKL320AE.SYS was already gone"));
    CHECK(!a.removes && a.files->count == 1 && wdmFileIndex(a.files, DRIVERS "\\WKL320AF.SYS") == 0);

    wdmInit(&a, "vendor.sys", 0, 1);
    incomplete = wdmOps; incomplete.copy = NULL;
    CHECK(HcWdm120(&incomplete, DRIVERS, 0, &why) == 0 && strstr(why, "copy"));
    incomplete = wdmOps; incomplete.remove = NULL;
    CHECK(HcWdm120(&incomplete, DRIVERS, 0, &why) == 0 && strstr(why, "remove"));
    incomplete = wdmOps; incomplete.service = NULL;
    CHECK(HcWdm120(&incomplete, DRIVERS, 0, &why) == 0 && strstr(why, "service name"));
    CHECK(!a.copies && !a.writes && !a.removes);
    memcpy(original, a.values, sizeof(original));
    a.copyFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(!strcmp(why, "the stub copy could not be made"));
    CHECK(a.copies == 1 && !a.removes && !a.writes && !a.files->count &&
          sameValues(a.values, original, 8));

    for (i = 0; i < (int)(sizeof(copyPaths) / sizeof(copyPaths[0])); ++i) {
        wdmInit(&a, copyPaths[i], 0, 1);
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
        CHECK(!strcmp(why, i ? "service is already adopted" : "ImagePath is not a supported driver path"));
        CHECK(!a.writes && !a.copies && !a.removes);
    }
    wdmInit(&a, "unsupported\\vendor.sys", 0, 1);
    value(&a.values[6], "WKL23EA1.SYS", 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(!strcmp(why, "service is already adopted") && !a.writes && !a.copies && !a.removes);

    for (i = 0; i < 3; ++i) {
        wdmInit(&a, "vendor.sys", 0, 1);
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        if (i == 0) value(&a.values[6], "WKL23EA2.SYS", 1);
        if (i == 1) {
            value(&a.values[6], "WKW120L.SYS", 1);
            value(&a.values[0], "System32\\Drivers\\WKW120L.SYS", 2);
        }
        if (i == 2) a.values[6].type = 2;
        memcpy(before, a.values, sizeof(before));
        a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0);
        CHECK(!strcmp(why, "recorded stub copy does not match ImagePath"));
        CHECK(!a.writes && !a.removes && a.files->count == 1 &&
              sameValues(a.values, before, 8));
    }

    for (i = 0; i < 2; ++i) {
        wdmInit(&a, otherPaths[i], 0, 2);
        value(&a.values[1], "vendor.sys", 1);
        value(&a.values[2], "vendor.sys", 1);
        value(&a.values[6], "WKL12345.SYS", 1);
        value(&a.values[7], STUB_ID, 1);
        strcpy(a.files->paths[0], DRIVERS "\\WKL12345.SYS");
        a.files->identities[0] = STUB_ID;
        a.files->count = 1;
        memcpy(before, a.values, sizeof(before));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0);
        CHECK(!strcmp(why, "recorded stub copy does not match ImagePath"));
        CHECK(!a.writes && !a.removes && a.files->count == 1 &&
              sameValues(a.values, before, 8));
    }

    wdmInit(&a, "System32\\Drivers\\WKW120L.SYS", 0, 2);
    value(&a.values[1], "vendor.sys", 1);
    value(&a.values[2], "vendor.sys", 1);
    incomplete = wdmOps;
    incomplete.copy = NULL;
    incomplete.remove = NULL;
    incomplete.taken = NULL;
    incomplete.identity = NULL;
    memcpy(before, a.values, sizeof(before));
    a.stopped = 0;
    CHECK(HcWdm120(&incomplete, DRIVERS, 1, &why) == 0);
    CHECK(!strcmp(why, "service is running or starting; stop it first"));
    CHECK(!a.writes && !a.removes && sameValues(a.values, before, 8));
    a.stopped = 1;
    CHECK(HcWdm120(&incomplete, DRIVERS, 1, &why) == 1);
    CHECK(a.writtenCount == 3 && a.written[0] == 0 && a.written[1] == 2 && a.written[2] == 1);
    CHECK(a.values[0].type == 1 && !strcmp((char *)a.values[0].data, "vendor.sys") &&
          !a.values[1].present && !a.values[2].present &&
          !a.copies && !a.removes && !a.identities && !a.probes && !a.takenChecks);

    wdmInit(&a, "vendor.sys", 0, 1);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    memcpy(before, a.values, sizeof(before));
    a.writes = a.identities = 0;
    for (i = 0; i < 3; ++i) {
        incomplete.remove = i == 1 ? wdmOps.remove : NULL;
        incomplete.identity = i == 2 ? wdmOps.identity : NULL;
        CHECK(HcWdm120(&incomplete, DRIVERS, 1, &why) == 0);
        CHECK(!strcmp(why, "the stub copy of this service is managed on Windows 2000 only; nothing changed"));
        CHECK(!a.writes && !a.removes && !a.identities && a.files->count == 1 &&
              sameValues(a.values, before, 8));
    }

    for (i = 0; i >= -1; --i) {
        const char *refusal = i ? "cannot query the service state" : "service is running or starting; stop it first";
        wdmInit(&a, "vendor.sys", 0, 1);
        memcpy(original, a.values, sizeof(original));
        a.stopped = i;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0 && !strcmp(why, refusal));
        CHECK(!a.copies && !a.writes && !a.removes && !a.files->count &&
              sameValues(a.values, original, 8));
        a.stopped = 1;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        memcpy(before, a.values, sizeof(before));
        a.stopped = i;
        a.writes = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 0 && !strcmp(why, refusal));
        CHECK(!a.writes && !a.removes && a.files->count == 1 &&
              sameValues(a.values, before, 8));
    }

    wdmInit(&a, "vendor.sys", 0, 1);
    memcpy(original, a.values, sizeof(original));
    a.identityFail = 1;
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 0);
    CHECK(!strcmp(why, "the stub copy could not be read back; WKL23EA1.SYS could not be deleted; delete it by hand"));
    CHECK(a.copies == 1 && a.removes == 1 && a.files->count == 1 && !a.writes &&
          sameValues(a.values, original, 8));
}

static void stubCopyRelease(void)
{
    enum { GONE, REPLACED, NO_ID, BAD_ID, EMPTY_ID, DELETE_FAILED, UNREADABLE, MATCH, BAD_TEXT, ID_UNREAD };
    static const char *notes[] = {
        "was already gone",
        "is not the recorded copy and was left",
        "has no recorded identity and was left",
        "has no recorded identity and was left",
        "has no recorded identity and was left",
        "could not be deleted; delete it by hand",
        "could not be read and was left",
        NULL,
        "has no recorded identity and was left",
        "has an identity that could not be read and was left"
    };
    WdmAdopt a;
    HcValue original[8];
    const char *why;
    const char *copy = "WKL23EA1.SYS";
    char path[HC_PATH_CAP], answer[160];
    int i;
    snprintf(path, sizeof(path), "%s\\%s", DRIVERS, copy);
    for (i = GONE; i <= ID_UNREAD; ++i) {
        int left = i != GONE && i != MATCH;
        wdmInit(&a, "vendor.sys", 0, 1);
        memcpy(original, a.values, sizeof(original));
        CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
        if (i == GONE) a.files->count = 0;
        if (i == REPLACED) a.files->identities[0] = VENDOR_ID;
        if (i == NO_ID) a.values[7].present = 0;
        if (i == BAD_ID) a.values[7].type = 2;
        if (i == EMPTY_ID) value(&a.values[7], "", 1);
        if (i == BAD_TEXT) value(&a.values[7], "STUB", 1);
        if (i == ID_UNREAD) {
            a.idReadFail = 1;
            original[7] = a.values[7];
        }
        if (i == DELETE_FAILED) a.removeFail = 1;
        if (i == UNREADABLE) a.identityFail = 1;
        a.writes = a.identities = 0;
        CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
        strcpy(answer, "released; original ImagePath restored");
        if (notes[i]) {
            strcat(answer, "; ");
            strcat(answer, copy);
            strcat(answer, " ");
            strcat(answer, notes[i]);
        }
        CHECK(!strcmp(why, answer));
        CHECK(a.identities == (i < NO_ID || (i > EMPTY_ID && i < BAD_TEXT)));
        CHECK(a.writes == (i == ID_UNREAD ? 4 : 5) && a.removes == (i == DELETE_FAILED || i == MATCH) &&
              a.files->count == left && sameValues(a.values, original, 8));
        if (left) {
            CHECK(wdmFileIndex(a.files, path) == 0);
            CHECK(a.files->identities[0] &&
                  !strcmp(a.files->identities[0], i == REPLACED ? VENDOR_ID : STUB_ID));
        }
    }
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
    if (strlen(s->names[index]) >= (size_t)capacity) return -1;
    strcpy(name, s->names[index]);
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

static int wksKmdfImports(void *context, const char *path, const char *module)
{
    const Image *image = (const Image *)context;
    CHECK(!strcmp(path, DRIVERS "\\vendor.sys") && !strcmp(module, "wdfldr.sys"));
    return HcWks600Imports(image->bytes, image->size, module, HC_MACHINE_X86);
}

/* The 6.00 stubs: an ImagePath naming one is an adoption (record 0088); so is
 * one naming a 1.20 stub or a private copy of one, an adoption an earlier
 * kit made on XP or Server 2003, with no WkW120Image value (record 0039). */
static void wdm600InUse(void)
{
    static const char *kmdf[] = {"ntoskrnl.exe", "WdfLdr.SYS"};
    Inuse s;
    Image image;
    HcInuse ops;
    char names[512], what[256], service[256], path[HC_PATH_CAP];
    ops.context = &s;
    ops.next = inuseFakeNext;
    ops.openService = inuseFakeOpen;
    ops.readImagePath = inuseFakePath;
    ops.openParameters = inuseFakeParams;
    ops.readImage = inuseFakeImage;
    ops.closeKeys = inuseFakeClose;
    inuseInit(&s);
    s.names[0] = "a"; s.names[1] = "b"; s.names[2] = "c";
    s.open[0] = s.open[1] = s.open[2] = 1;
    s.path[0] = s.path[1] = s.path[2] = 1;
    s.paths[0] = "\\SystemRoot\\System32\\Drivers\\WKS600L.SYS";
    s.paths[1] = "system32\\drivers\\wks600u.sys";
    s.paths[2] = "System32\\Drivers\\WKW120L.SYS";
    s.names[3] = "private";
    s.open[3] = s.path[3] = 1;
    s.paths[3] = DRIVERS "\\WKS600L_private.SYS";
    s.names[4] = "legacy";
    s.open[4] = s.path[4] = 1;
    s.paths[4] = "System32\\Drivers\\W6L12345.SYS";
    s.params[4] = 0;
    s.params[0] = s.params[1] = s.params[2] = s.params[3] = 0;
    CHECK(HcWdm600InUse(&ops, names, sizeof(names), what, sizeof(what)) == HC_INUSE_FOUND &&
          !strcmp(names, "a\nb\nc\nprivate\nlegacy\n"));

    /* Only legacy 1.20 adoptions, none with a Parameters key: each found by its path. */
    inuseInit(&s);
    s.names[0] = "shared"; s.names[1] = "copy"; s.names[2] = "unadopted";
    s.open[0] = s.open[1] = s.open[2] = 1;
    s.path[0] = s.path[1] = s.path[2] = 1;
    s.paths[0] = "System32\\Drivers\\wkw120u.sys";
    s.paths[1] = "\\SystemRoot\\System32\\Drivers\\WKL1A2B3.SYS";
    s.paths[2] = "System32\\Drivers\\WKL1G2B3.SYS";
    s.params[0] = s.params[1] = s.params[2] = 0;
    CHECK(HcWdm600InUse(&ops, names, sizeof(names), what, sizeof(what)) == HC_INUSE_FOUND &&
          !strcmp(names, "shared\ncopy\n"));
    CHECK(HcWdm600InUse(&ops, names, 7, what, sizeof(what)) == HC_INUSE_UNREADABLE &&
          !names[0] && !strcmp(what, "the list of adopted drivers is too long to show"));

    /* Neither scheme's stub and no WkW120Image: none adopted. */
    inuseInit(&s);
    s.names[0] = "plain";
    s.open[0] = 1; s.path[0] = 1; s.params[0] = 1; s.image[0] = 0;
    s.paths[0] = "System32\\Drivers\\usbhub.sys";
    CHECK(HcWdm600InUse(&ops, names, sizeof(names), what, sizeof(what)) == HC_INUSE_NONE && !names[0]);

    CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, service, sizeof(service), path) == HC_INUSE_NONE);
    s.image[0] = 1;
    build(&image, kmdf, 1);
    CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, service, sizeof(service), path) == HC_INUSE_NONE);
    build(&image, kmdf, 2);
    CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, service, sizeof(service), path) == HC_INUSE_FOUND &&
          !strcmp(service, "plain"));
    {
        char shortName[5];
        CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, shortName,
                              sizeof(shortName), path) == HC_INUSE_UNREADABLE);
    }
    image.size = 4;
    CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, service, sizeof(service), path) == HC_INUSE_UNREADABLE);
    s.image[0] = -1;
    CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, service, sizeof(service), path) == HC_INUSE_UNREADABLE);
    s.image[0] = 0;
    s.paths[0] = DRIVERS "\\WKS600L_plain.SYS";
    CHECK(HcWdmKmdfInUse(&ops, DRIVERS, wksKmdfImports, &image, service, sizeof(service), path) == HC_INUSE_UNREADABLE);
}

static void wdm120InUse(void)
{
    Inuse s;
    char names[512], what[256], elsewhere[32];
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
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "svc1\n"));

    /* A long name can fail to fit even when a shorter name after it fits. */
    s.names[1] = "Acme Filter"; s.names[2] = "b";
    s.open[1] = s.open[2] = 1;
    s.params[1] = s.params[2] = 1;
    s.image[1] = s.image[2] = 1;
    r = runWdm120InUse(&s, names, sizeof("svc1\nAcme Filter\nb\n"), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "svc1\nAcme Filter\nb\n"));
    r = runWdm120InUse(&s, names, sizeof("svc1\nb\n"), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE && !names[0] &&
          !strcmp(what, "the list of adopted drivers is too long to show"));
    s.names[1] = "Acme\nFilter";
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_UNREADABLE);

    inuseInit(&s);
    s.names[0] = "copy"; s.names[1] = "similar"; s.names[2] = "elsewhere";
    s.open[0] = s.open[1] = s.open[2] = s.path[0] = s.path[1] = s.path[2] = 1;
    s.paths[0] = "System32\\Drivers\\WKL12345.SYS";
    s.paths[1] = "System32\\Drivers\\WKL1G2B3.SYS";
    s.paths[2] = "D:\\foo\\WKL12345.SYS";
    s.names[3] = "rooted"; s.open[3] = s.path[3] = 1;
    s.paths[3] = "\\SystemRoot\\System32\\Drivers\\wku1a2b3.sys";
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "copy\nrooted\n"));
    s.params[2] = s.image[2] = 1;
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "copy\nelsewhere\nrooted\n"));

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
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "half\nusb\n"));
    s.paths[1] = "system32\\drivers\\wkw120a.sys";
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "half\nusb\n"));

    inuseInit(&s);
    s.names[0] = "ndis"; s.names[1] = "wdm"; s.names[2] = "elsewhere";
    s.open[0] = s.open[1] = s.open[2] = s.path[0] = s.path[1] = s.path[2] = 1;
    s.paths[0] = "\\SystemRoot\\System32\\Drivers\\wnk1a2b3.sys";
    s.paths[1] = "System32\\Drivers\\WKA12345.SYS";
    s.paths[2] = drivePath(elsewhere, sizeof(elsewhere), "\\foo\\WNN1A2B3.SYS");
    r = runWdm120InUse(&s, names, sizeof(names), what, sizeof(what));
    CHECK(r == HC_INUSE_FOUND && !strcmp(names, "wdm\n"));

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
    int present, prepared, replace;
    int removed, removeFail;
    int opened, openFail;
    int created, createResult;   /* 1 made, 0 present, -1 failed */
    int stopped;
    int deleted, deleteResult;   /* 1 gone, 0 refused */
    int held;
    int sounds, soundFail;                    /* 1 the PC starts from USB, -1 not known */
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

static int hostPresent(void *c, void *scm)
{
    Host *h = (Host *)c;
    (void)scm;
    return h->present;
}

static int hostPrepare(void *c, const char *from, const char *to, int replace)
{
    Host *h = (Host *)c;
    CHECK(h->created == 0);
    ++h->prepared;
    h->replace = replace;
    return hostCopy(c, from, to);
}

static int hostHeld(void *c) { return ((Host *)c)->held; }

static int hostSound(void *c)
{
    Host *h = (Host *)c;
    CHECK(!h->stopped && !h->deleted);
    ++h->sounds;
    return !h->soundFail;
}

static HcHost hostOps = {
    NULL, hostRemove, hostOpen, hostCreate, hostStop, hostDelete,
    hostClose, hostPresent, hostPrepare, hostHeld, hostSound
};

static void hostRegistration(void)
{
    HcHost ops = hostOps;
    Host h;

    ops.context = &h;

    /* The command's exit codes: 0 made, 1 already there, 2 failed. */
    CHECK(HcHostExit(HC_HOST_CREATED) == 0);
    CHECK(HcHostExit(HC_HOST_PRESENT) == 1);
    CHECK(HcHostExit(HC_HOST_FAILED) == 2);

    /* Created: the image is prepared before the service is made. */
    memset(&h, 0, sizeof(h));
    h.createResult = 1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_CREATED);
    CHECK(h.copies == 1 && h.opened == 1 && h.created == 1);
    CHECK(!strcmp(h.from, HERE "\\WDMHOST.SYS") && !strcmp(h.dest, DRIVERS "\\WDMHOST.SYS"));

    /* Already there: reported, the image and the service left as found. */
    memset(&h, 0, sizeof(h));
    h.present = 1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_PRESENT);
    CHECK(h.copies == 0 && h.created == 0 && h.deleted == 0);

    /* A service appeared after the probe. This run owns neither the
     * service nor any pre-existing image. */
    memset(&h, 0, sizeof(h));
    h.createResult = 0;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_PRESENT);
    CHECK(h.prepared == 1 && h.replace == 0 && h.created == 1 && h.deleted == 0);

    /* The manager could not make the service after image preparation. */
    memset(&h, 0, sizeof(h));
    h.createResult = -1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_FAILED);
    CHECK(h.created == 1 && h.prepared == 1);

    /* A failed copy or flush cannot publish an ImagePath. */
    memset(&h, 0, sizeof(h));
    h.copyFail = 1;
    h.createResult = 1;
    CHECK(HcHostRegister(&ops, DRIVERS, HERE) == HC_HOST_FAILED);
    CHECK(h.prepared == 1 && h.created == 0 && h.deleted == 0);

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
    CHECK(h.prepared == 1 && h.replace == 1 && h.created == 1);
    memset(&h, 0, sizeof(h));
    h.createResult = 1;
    CHECK(HcHostInstall(&ops, DRIVERS, HERE) == HC_HOST_CREATED);
    CHECK(h.prepared == 1 && h.replace == 1 && h.created == 1);

    memset(&h, 0, sizeof(h));
    h.copyFail = 1;
    CHECK(HcHostInstall(&ops, DRIVERS, HERE) == HC_HOST_FAILED);
    CHECK(h.prepared == 1 && h.opened == 0 && h.created == 0);

    /* Unregistered: stopped, deleted, the image removed. */
    memset(&h, 0, sizeof(h));
    h.deleteResult = 1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REMOVED);
    CHECK(h.sounds == 1 && h.stopped == 1 && h.deleted == 1 && h.removed == 1);

    /* The sound entries cannot be put back: the service, which has their
     * record, and the image stay. */
    memset(&h, 0, sizeof(h));
    h.deleteResult = 1;
    h.soundFail = 1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REFUSED);
    CHECK(h.sounds == 1 && !h.stopped && !h.deleted && !h.removed);

    /* Not touched, not even stopped: the PC starts from USB through the
     * host, or that cannot be told. */
    memset(&h, 0, sizeof(h));
    h.deleteResult = 1;
    h.held = 1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_HELD);
    CHECK(!h.opened && !h.stopped && !h.deleted && !h.removed);
    h.held = -1;
    CHECK(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REFUSED);
    CHECK(!h.opened && !h.stopped && !h.deleted && !h.removed);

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
    char values[25][HC_MIDI_VALUE];
    const char *failRead, *failWrite;
    const char *changeAt;       /* the write after which another program changes the first entry */
    int failPlace, places;
} MidiProfile;

static unsigned midiValueIndex(const char *key)
{
    if (!strcmp(key, HC_MIDI_SLOT)) return 10;
    if (!strcmp(key, HC_MIDI_PREV)) return 11;
    if (!strcmp(key, "wave")) return 12;
    if (!strcmp(key, HC_MIXER_SLOT)) return 13;
    if (!strcmp(key, HC_MIXER_PREV)) return 14;
    if (!strncmp(key, "mixer", 5)) return 15 + (key[5] ? (unsigned)(key[5] - '0') : 0);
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
    if (p->changeAt && !strcmp(p->changeAt, key)) {
        p->changeAt = NULL;
        strcpy(p->values[0], "changed.dll");
    }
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
    CHECK(HcMidiRegister(&profile, 0, 1, NULL) == HC_MIDI_FULL);
    CHECK(!strcmp(v[0], "native.dll") && !v[10][0] && !v[11][0] && !fake.places);
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "native.dll") && !strcmp(v[1], HC_MIDI_DLL) && !strcmp(v[10], "midi1"));
    v[0][0] = 0;
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_OK && !v[0][0] && !strcmp(v[10], "midi1"));
    fake.failWrite = "midi1";
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_FAILED && v[1][0] && v[10][0]);
    fake.failWrite = NULL;
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK && !v[1][0] && !v[10][0]);
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK && !strcmp(v[12], HC_MIDI_DLL));

    CHECK(HcMidiRegister(&profile, 0, 1, NULL) == HC_MIDI_OK && !strcmp(v[0], HC_MIDI_DLL));
    CHECK(HcMidiRegister(&profile, 1, 1, NULL) == HC_MIDI_OK && !v[0][0]);
    strcpy(v[0], HC_MIDI_DLL);             /* An unowned value naming the same DLL. */
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK && !strcmp(v[0], HC_MIDI_DLL));
    strcpy(v[0], "native.dll");
    fake.failPlace = 1;
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_FAILED && !v[1][0] && !v[10][0]);
    fake.failPlace = 0;
    fake.failRead = "midi1";
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_FAILED && !v[1][0] && !v[10][0]);
    fake.failRead = NULL;

    /* Inject the gated policy here to test backup and recovery. */
    fake.failWrite = HC_MIDI_PREV;
    CHECK(HcMidiRegister(&profile, 0, 1, "NATIVE.dll") == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], "native.dll") && !v[10][0] && !v[11][0]);
    fake.failWrite = "midi";
    CHECK(HcMidiRegister(&profile, 0, 1, "NATIVE.dll") == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], "native.dll") && !v[10][0] && !v[11][0]);
    fake.failWrite = NULL;
    CHECK(HcMidiRegister(&profile, 0, 1, "NATIVE.dll") == HC_MIDI_OK);
    CHECK(HcMidiRegister(&profile, 0, 1, "NATIVE.dll") == HC_MIDI_OK && !strcmp(v[11], "native.dll"));
    fake.failWrite = "midi";
    CHECK(HcMidiRegister(&profile, 1, 1, NULL) == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], HC_MIDI_DLL) && v[10][0] && !strcmp(v[11], "native.dll"));
    fake.failWrite = HC_MIDI_PREV;
    CHECK(HcMidiRegister(&profile, 1, 1, NULL) == HC_MIDI_FAILED);
    CHECK(!strcmp(v[0], "native.dll") && v[10][0] && v[11][0]);
    fake.failWrite = NULL;
    CHECK(HcMidiRegister(&profile, 1, 1, NULL) == HC_MIDI_OK && !v[10][0] && !v[11][0]);
    CHECK(HcMidiRegister(&profile, 0, 1, "NATIVE.dll") == HC_MIDI_OK);
    CHECK(HcMidiRegister(&profile, 1, 1, NULL) == HC_MIDI_OK && !strcmp(v[0], "native.dll"));
    /* Another installer changes the entry after it was asked about, or
     * between the old value's copy and the write: it is left. */
    CHECK(HcMidiRegister(&profile, 0, 1, "mmdrv.dll") == HC_MIDI_FULL && !strcmp(v[0], "native.dll") && !v[10][0]);
    fake.changeAt = HC_MIDI_PREV;
    CHECK(HcMidiRegister(&profile, 0, 1, "native.dll") == HC_MIDI_FULL);
    CHECK(!strcmp(v[0], "changed.dll") && !v[10][0] && !v[11][0]);
    strcpy(v[0], "");
    fake.changeAt = HC_MIDI_SLOT;
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "changed.dll") && !strcmp(v[1], HC_MIDI_DLL) && !strcmp(v[10], "midi1"));
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK);
    strcpy(v[0], "native.dll");
    CHECK(HcMidiRegister(&profile, 0, 1, "native.dll") == HC_MIDI_OK);
    strcpy(v[0], "replacement.dll");
    CHECK(HcMidiRegister(&profile, 1, 1, NULL) == HC_MIDI_OK && !strcmp(v[0], "replacement.dll"));
    CHECK(!v[10][0] && !v[11][0] && !strcmp(v[12], HC_MIDI_DLL));
}


#include "hostctl_audio.h"

/* HOSTCTL audio (record 0181, section 10.1) over a registry of three values. */
typedef struct { HcAudioValue Value[3]; const char *Fail; int Writes, NoRestore; } AudioStore;
static unsigned audioIndex(const char *name)
{
    unsigned s;
    for (s = 0; strcmp(name, WkAudioSettingName(s)); ++s) ;
    return s;
}
static int audioReadTest(void *context, const char *name, HcAudioValue *v)
{
    *v = ((AudioStore *)context)->Value[audioIndex(name)];
    return v->Type != 99;
}
static int audioWriteTest(void *context, const char *name, unsigned long data)
{
    AudioStore *s = context;
    HcAudioValue *v = &s->Value[audioIndex(name)];
    if (s->Fail && !strcmp(s->Fail, name)) return 0;
    memset(v, 0, sizeof(*v));
    v->There = 1; v->Type = 4; v->Bytes = 4; v->Data = data;
    ++s->Writes;
    return 1;
}
static int audioRestoreTest(void *context, const char *name, const HcAudioValue *v)
{
    if (((AudioStore *)context)->NoRestore) return 0;
    ((AudioStore *)context)->Value[audioIndex(name)] = *v;
    return 1;
}
static int parseWords(int asked[3], unsigned long values[3], int count, const char *a, const char *b, const char *c)
{
    char *words[3];
    words[0] = (char *)a; words[1] = (char *)b; words[2] = (char *)c;
    return HcAudioParse(count, words, asked, values);
}
static void audioCommand(void)
{
    static const char *const wrong[] = {
        "volumecontrol=2", "softwaremixer=3", "quality=3", "quality", "quality=", "quality=11", "quality=-1", "quality=a",
        "qualityy=1", "Mixer=1", "=1", ""
    };
    AudioStore s;
    HcAudioStore store = {&s, audioReadTest, audioWriteTest, audioRestoreTest};
    int asked[3], invalid;
    unsigned long values[3];
    unsigned i;
    for (i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i)
        CHECK(parseWords(asked, values, 1, wrong[i], NULL, NULL) == HC_AUDIO_INVALID);
    CHECK(parseWords(asked, values, 0, NULL, NULL, NULL) == HC_AUDIO_INVALID);
    CHECK(parseWords(asked, values, 2, "quality=1", "quality=2", NULL) == HC_AUDIO_INVALID);
    CHECK(parseWords(asked, values, 3, "Quality=2", "volumecontrol=0", "SoftwareMixer=2") == HC_AUDIO_OK);
    CHECK(asked[0] && asked[1] && asked[2] && values[0] == 0 && values[1] == 2 && values[2] == 2);
    memset(&s, 0, sizeof(s));
    CHECK(HcAudioSet(&store, asked, values) == HC_AUDIO_OK && s.Writes == 3 && s.Value[1].Data == 2);
    /* Only what is named. */
    memset(&s, 0, sizeof(s));
    CHECK(parseWords(asked, values, 1, "softwaremixer=0", NULL, NULL) == HC_AUDIO_OK);
    CHECK(HcAudioSet(&store, asked, values) == HC_AUDIO_OK && s.Writes == 1 && !s.Value[0].There && s.Value[1].There && !s.Value[2].There);
    /* The last write fails: the earlier ones are put back, an absent one
     * and one of another type. */
    memset(&s, 0, sizeof(s));
    s.Value[1].There = 1; s.Value[1].Type = 1; s.Value[1].Bytes = 3;
    s.Fail = WK_AUDIO_QUALITY_NAME;
    CHECK(parseWords(asked, values, 3, "quality=2", "volumecontrol=0", "softwaremixer=2") == HC_AUDIO_OK);
    CHECK(HcAudioSet(&store, asked, values) == HC_AUDIO_FAILED && !s.Value[0].There && s.Value[1].Type == 1 && s.Value[1].Bytes == 3);
    s.NoRestore = 1;
    CHECK(HcAudioSet(&store, asked, values) == HC_AUDIO_PART);
    s.Fail = NULL;
    s.Value[2].Type = 99;
    s.Writes = 0;
    CHECK(HcAudioSet(&store, asked, values) == HC_AUDIO_FAILED && !s.Writes);
    memset(&s, 0, sizeof(s));
    CHECK(HcAudioTaken(0, &s.Value[0], &invalid) == 1 && !invalid && HcAudioTaken(2, &s.Value[2], &invalid) == 0 && !invalid);
    s.Value[1].There = 1; s.Value[1].Type = 4; s.Value[1].Bytes = 4; s.Value[1].Data = 7;
    CHECK(HcAudioTaken(1, &s.Value[1], &invalid) == 1 && invalid);
}

/* HcSwapFile over three names on a disk: 0 absent, 1 the old bytes, 2 the
 * new, 3 part of the new, 4 another program's. to may be mapped, and a run may be cut. */
typedef struct { int File[3], Mapped, CutAt, Step, Later; const char *Fail; } SwapDisk;
static const char *const swapNames[] = { "to", "stage", "old" };
static int swapIndex(const char *name) { int i; for (i = 0; i < 3 && strcmp(name, swapNames[i]); ++i) ; return i; }
/* 1 when this step is to be done; a cut run does nothing more. */
static int swapStep(SwapDisk *d, const char *what)
{
    if (d->CutAt && d->Step >= d->CutAt) return 0;
    ++d->Step;
    return !d->Fail || strcmp(d->Fail, what);
}
static int swapSameT(void *c, const char *a, const char *b) { SwapDisk *d = c; (void)a; return d->File[swapIndex(b)] == 2; }
static int swapCopyT(void *c, const char *from, const char *to)
{
    SwapDisk *d = c;
    int cut = d->CutAt && d->Step + 1 >= d->CutAt, done;
    (void)from;
    CHECK(swapIndex(to) == 1);                      /* never over the registered name */
    done = swapStep(d, "copy");
    d->File[1] = done && !cut ? 2 : 3;
    return done && !cut;
}
static int swapReplaceT(void *c, const char *from, const char *to)
{
    SwapDisk *d = c;
    if (!swapStep(d, "replace") || d->Mapped) return 0;
    d->File[swapIndex(to)] = d->File[swapIndex(from)];
    d->File[swapIndex(from)] = 0;
    return 1;
}
static int swapMoveT(void *c, const char *from, const char *to)
{
    SwapDisk *d = c;
    if (!swapStep(d, swapIndex(from) == 1 ? "in" : swapIndex(from) == 2 ? "back" : "aside") || d->File[swapIndex(to)]) return 0;
    d->File[swapIndex(to)] = d->File[swapIndex(from)];
    d->File[swapIndex(from)] = 0;
    if (!swapIndex(from)) d->Mapped = 0;            /* what is mapped has the other name now */
    return 1;
}
static int swapExistsT(void *c, const char *p) { return ((SwapDisk *)c)->File[swapIndex(p)] != 0; }
static int swapRemoveT(void *c, const char *p)
{
    SwapDisk *d = c;
    if (!swapStep(d, "remove")) return 0;
    d->File[swapIndex(p)] = 0;
    return 1;
}
static int swapLaterT(void *c, const char *p) { SwapDisk *d = c; CHECK(swapIndex(p) == 2); if (swapStep(d, "later")) ++d->Later; return 1; }
static int swapSpareT(void *c, const char *to, char *old) { SwapDisk *d = c; CHECK(!swapIndex(to) && d->File[0]); strcpy(old, "old"); return 1; }
static void swapFile(void)
{
    static const char *const fails[] = { "copy", "aside", "in" };
    int mapped, taken, cut;
    char old[8];
    unsigned i;
    for (mapped = 0; mapped < 2; ++mapped)
        for (taken = 0; taken < 2; ++taken) /* 1: another program's file comes under the name */
            for (cut = 0; cut < 12; ++cut) {
                SwapDisk d;
                HcSwap f = {&d, swapSameT, swapCopyT, swapReplaceT, swapMoveT, swapExistsT, swapRemoveT, swapLaterT, swapSpareT};
                int result;
                memset(&d, 0, sizeof(d));
                d.File[0] = 1;
                d.File[2] = taken ? 4 : 0;
                d.Mapped = mapped;
                d.CutAt = cut;
                result = HcSwapFile(&f, "from", "to", "stage", old);
                CHECK(d.File[0] != 3);
                CHECK(d.File[0] || (cut && d.File[2] == 1 && d.File[1] == 2));
                if (taken) CHECK(d.File[2] == 4);
                if (taken && mapped) {
                    if (!cut) CHECK(d.File[0] == 1 && result == HC_SWAP_FAILED && !d.Later && !d.File[1]);
                    continue;
                }
                if (!cut) CHECK(d.File[0] == 2 && result == (mapped ? HC_SWAP_ASIDE : HC_SWAP_DONE) && d.Later == mapped);
                d.CutAt = 0;
                if (d.File[2] == 1) d.File[2] = 0;      /* the next run takes a free name */
                CHECK(HcSwapFile(&f, "from", "to", "stage", old) > 0 && d.File[0] == 2);
            }
    for (i = 0; i < 3; ++i) {
        SwapDisk d;
        HcSwap f = {&d, swapSameT, swapCopyT, swapReplaceT, swapMoveT, swapExistsT, swapRemoveT, swapLaterT, swapSpareT};
        memset(&d, 0, sizeof(d));
        d.File[0] = d.Mapped = 1;
        d.Fail = fails[i];
        CHECK(HcSwapFile(&f, "from", "to", "stage", old) == HC_SWAP_FAILED && d.File[0] == 1 && !d.File[1]);
    }
}

/* The mixer entry (record 0181, section 6.5): only where WinMM has mixers,
 * the first free one, on NT 3.1 "mixer" alone, never another driver's. */
static void mixerRegistration(void)
{
    MidiProfile fake = {0};
    HcMidiProfile profile = {&fake, midiRead, midiWrite, midiPlaceTest};
    char (*v)[HC_MIDI_VALUE] = fake.values + 15;
    char (*slot)[HC_MIDI_VALUE] = fake.values + 13;
    int i;
    CHECK(HcMixerRegister(&profile, 0, 0, 0) == HC_MIDI_OK && !v[0][0] && !slot[0][0]);
    CHECK(HcMixerRegister(&profile, 0, 1, 1) == HC_MIDI_OK && !strcmp(v[0], HC_MIDI_DLL) && !strcmp(slot[0], "mixer"));
    CHECK(HcMixerRegister(&profile, 1, 1, 1) == HC_MIDI_OK && !v[0][0] && !slot[0][0]);
    strcpy(v[0], "native.dll");
    CHECK(HcMixerRegister(&profile, 0, 1, 1) == HC_MIDI_FULL && !strcmp(v[0], "native.dll") && !slot[0][0]);
    strcpy(v[1], "other.dll");
    CHECK(HcMixerRegister(&profile, 0, 1, 0) == HC_MIDI_OK && !strcmp(v[2], HC_MIDI_DLL) && !strcmp(slot[0], "mixer2"));
    /* Again: the owned entry stays, whatever became free since. */
    v[0][0] = 0;
    CHECK(HcMixerRegister(&profile, 0, 1, 0) == HC_MIDI_OK && !v[0][0] && !strcmp(slot[0], "mixer2"));
    /* No longer ours: only the record of it goes. Also without mixers. */
    strcpy(v[2], "newer.dll");
    CHECK(HcMixerRegister(&profile, 1, 0, 0) == HC_MIDI_OK && !strcmp(v[2], "newer.dll") && !slot[0][0]);
    for (i = 0; i < 10; ++i) strcpy(v[i], "x.dll");
    CHECK(HcMixerRegister(&profile, 0, 1, 0) == HC_MIDI_FULL && !slot[0][0]);
    v[9][0] = 0;
    fake.failWrite = "mixer9";
    CHECK(HcMixerRegister(&profile, 0, 1, 0) == HC_MIDI_FAILED && !slot[0][0] && !v[9][0]);
    /* The MIDI entries are not touched. */
    for (i = 0; i < 13; ++i) CHECK(!fake.values[i][0]);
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
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "native.dll") && !strcmp(v[1], HC_MIDI_DLL) && !strcmp(v[10], "midi1"));
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK);
    CHECK(!v[1][0] && !v[10][0] && !strcmp(v[12], HC_MIDI_DLL));

    strcpy(v[10], "wave");
    strcpy(v[11], "old.dll");
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK);
    CHECK(!strcmp(v[0], "native.dll") && !strcmp(v[10], "wave") &&
          !strcmp(v[11], "old.dll") && !strcmp(v[12], HC_MIDI_DLL));
    oversize = HC_MIDI_SLOT;
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK && !strcmp(v[0], "native.dll"));
    oversize = NULL;

    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_OK && !strcmp(v[10], "midi1") && !v[11][0]);
    CHECK(HcMidiRegister(&profile, 1, 0, NULL) == HC_MIDI_OK);
    mappedProfile.failRead = "midi";
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_FAILED && !v[10][0]);
    mappedProfile.failRead = NULL;
    oversize = "midi";
    CHECK(HcMidiRegister(&profile, 0, 0, NULL) == HC_MIDI_FAILED && !v[10][0]);
    oversize = NULL;
}


/* Setup only stages the driver. Uninstall must leave the kit available when
 * its registration transaction cannot finish. */
static void midiInstaller(void)
{
    FILE *file = fopen("installer/desktop.nsi", "rb");
    /* The whole script: a cut read would hide the Uninstall section's end. */
    static char text[524288];
    const char *uninstall, *remove, *abort, *removed, *host, *wave, *tool, *driver;
    const char *waveAbort, *waveRemoved;
    size_t n;
    CHECK(file != NULL);
    if (!file) return;
    n = fread(text, 1, sizeof(text) - 1, file);
    CHECK(n < sizeof(text) - 1 && feof(file) && !ferror(file));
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
    waveAbort = wave ? strstr(wave, "Abort \"The wave registration") : NULL;
    waveRemoved = wave ? strstr(wave, "wave_removed:") : NULL;
    tool = strstr(remove, "Delete /REBOOTOK \"$INSTDIR\\HOST\\HOSTCTL.EXE\"");
    driver = strstr(remove, "Delete /REBOOTOK \"$INSTDIR\\HOST\\WDMWAVE.DLL\"");
    CHECK(strstr(remove, "IfErrors midi_keep") && strstr(remove, "StrCmp $0 0 midi_removed"));
    CHECK(wave && strstr(wave, "IfErrors wave_keep") && strstr(wave, "StrCmp $0 0 wave_removed"));
    CHECK(abort && removed && host && wave && waveAbort && waveRemoved && tool && driver &&
          abort < removed && removed < wave && wave < waveAbort &&
          waveAbort < waveRemoved && waveRemoved < host && host < tool && tool < driver);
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
static HKEY infLookalike;   /* its stored name has no ANSI form that opens it */
static int infEnumerated;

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
    strcpy(name, child == infLookalike ? "Mark?r" : child->name);
    CHECK(++infEnumerated < 100);
    if (infEnumerated >= 100) return ERROR_NO_MORE_ITEMS;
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
    for (i = 0; i < sizeof(infKeys) / sizeof(infKeys[0]); ++i)
        infKeys[i].present = 1;
    infLookalike = &infKeys[2];
    infEnumerated = 0;
    CHECK(removeInfKey(&infRoot, "AddReg") == ERROR_FILE_NOT_FOUND);
    CHECK(infEnumerated == 2 && infHandles == 0 && infKeys[0].present && infKeys[2].present);
    infLookalike = NULL;
    infEnumerated = 0;
    CHECK(removeInfKey(&infRoot, "AddReg") == ERROR_SUCCESS && !findInfKey(&infRoot, "AddReg"));
}

#define INF_TEST_DRIVERS "System\\CurrentControlSet\\Services\\WDMHOST\\Drivers\\"
#define INF_TEST_KEY INF_TEST_DRIVERS "Demo\\AddReg\\"
#define INF_TEST_X86 INF_TEST_KEY "PCI#VEN_0100&DEV_0001"
#define INF_TEST_NT INF_TEST_KEY "ROOT#FILTER"
#define INF_TEST_PLAIN INF_TEST_KEY "ROOT#PLAIN"

static const char smallInf[] =
    "[Version]\r\n"
    "Class = %Group% ; comment\r\n"
    "ClassGUID = {12345678-0000-0000-0000-000000000001}\r\n"
    "[Manufacturer]\r\n"
    "%Maker% = Models, NTX86\r\n"
    "[Models.NTX86]\r\n"
    "Other = Main, PCI\\VEN_0100&DEV_9999\r\n"
    "[Models]\r\n"
    "Device = Main, pci\\ven_0100&dev_0001\r\n"
    "Filter = Fallback, root\\filter\r\n"
    "Plain = Plain, root\\plain\r\n"
    "[Main]\r\n"
    "AddReg = Wrong\r\n"
    "[Main.NT]\r\n"
    "AddReg = Wrong\r\n"
    "[Main.NTX86] ; comment\r\n"
    "AddReg = DriverValues\r\n"
    "[Main.NTX86.HW]\r\n"
    "AddReg = HardwareValues\r\n"
    "[Main.NTX86.Interfaces]\r\n"
    "AddInterface = {interface}, \"Wave,Main\", InterfaceSettings\r\n"
    "[Main.NTX86.Services]\r\n"
    "AddService = Demo, 0\r\n"
    "AddService = DEMO, 2\r\n"
    "[Fallback]\r\n"
    "AddReg = Wrong\r\n"
    "[Fallback.NT]\r\n"
    "AddReg = FallbackValues\r\n"
    "[Fallback.NT.Services]\r\n"
    "AddService = Other, 2\r\n"
    "AddService = Demo, 0\r\n"
    "[Plain]\r\n"
    "AddReg = PlainValues\r\n"
    "[Wrong]\r\n"
    "HKR,,Wrong,,wrong\r\n"
    "[DriverValues]\r\n"
    "HKR,,Count,0x10001,42\r\n"
    "HKR,,ByteCount,0x10001,2a,01\r\n"
    "HKR,Parameters,Label,,\" %Greeting%; world, again \" ; trailing\r\n"
    "HKR,,Library,0x20000,%Path%\r\n"
    "HKR,,Names,0x10000,\"first, name\",\"second; name\"\r\n"
    "HKR,,Bytes,1,01,ff\r\n"
    "HKR,Parameters,Obsolete,5,ff\r\n"
    "HKR,,Mode,0x00000002,\"kept\"\r\n"
    "HKR,,Speed,0x00010003,7\r\n"
    "HKR,Parameters,Deep,0x00000002,below\r\n"
    "HKLM,,Ignored,,ignored\r\n"
    "[HardwareValues]\r\n"
    "HKR,,Hint,,hardware\r\n"
    "HKR,,Tuning,0x00000002,hardware\r\n"
    "[InterfaceSettings]\r\n"
    "AddReg = InterfaceValues\r\n"
    "[InterfaceValues]\r\n"
    "HKR,,FriendlyName,,\"Wave, Primary\"\r\n"
    "HKR,,Volume,0x00000002,interface\r\n"
    "[FallbackValues]\r\n"
    "HKR,,Choice,,NT\r\n"
    "[PlainValues]\r\n"
    "HKR,,Choice,,plain\r\n"
    "[Strings]\r\n"
    "Group = \"Media\"\r\n"
    "Greeting = \"hello\"\r\n"
    "Path = \"%SystemRoot%\\System32\"\r\n"
    "Maker = \"Test\"\r\n";

static const char infListing[] =
    "  HKLM\\" INF_TEST_X86 "\\Driver.NoClobber | \"Mode\" | REG_DWORD | 1\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver.NoClobber | \"Speed\" | REG_DWORD | 1\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver.NoClobber\\Parameters | \"Deep\" | REG_DWORD | 1\n"
    "  HKLM\\" INF_TEST_X86 "\\Hardware.NoClobber | \"Tuning\" | REG_DWORD | 1\n"
    "PCI\\VEN_0100&DEV_0001: install section Main.NTX86\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Count\" | REG_DWORD | 42\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"ByteCount\" | REG_DWORD | 298\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver\\Parameters | \"Label\" | REG_SZ | \"hello; world, again\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Library\" | REG_EXPAND_SZ | \"%SystemRoot%\\\\System32\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Names\" | REG_MULTI_SZ | [\"first, name\", \"second; name\"]\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Bytes\" | REG_BINARY | 01 FF\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver\\Parameters | \"Obsolete\" | delete\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Mode\" | REG_SZ | \"kept\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver | \"Speed\" | REG_DWORD | 7\n"
    "  HKLM\\" INF_TEST_X86 "\\Driver\\Parameters | \"Deep\" | REG_SZ | \"below\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Hardware | \"Hint\" | REG_SZ | \"hardware\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Hardware | \"Tuning\" | REG_SZ | \"hardware\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Interfaces\\Wave,Main | \"FriendlyName\" | REG_SZ | \"Wave, Primary\"\n"
    "  HKLM\\" INF_TEST_X86 "\\Interfaces\\Wave,Main | \"Volume\" | REG_SZ | \"interface\"\n"
    "  HKLM\\" INF_TEST_X86 " | \"Function\" | REG_DWORD | 1\n"
    "  HKLM\\" INF_TEST_X86 " | \"Class\" | REG_SZ | \"Media\"\n"
    "  HKLM\\" INF_TEST_X86 " | \"ClassGuid\" | REG_SZ | \"{12345678-0000-0000-0000-000000000001}\"\n"
    "ROOT\\FILTER: install section Fallback.NT\n"
    "  HKLM\\" INF_TEST_NT "\\Driver | \"Choice\" | REG_SZ | \"NT\"\n"
    "  HKLM\\" INF_TEST_NT " | \"Function\" | REG_DWORD | 0\n"
    "  HKLM\\" INF_TEST_NT " | \"Class\" | REG_SZ | \"Media\"\n"
    "  HKLM\\" INF_TEST_NT " | \"ClassGuid\" | REG_SZ | \"{12345678-0000-0000-0000-000000000001}\"\n"
    "ROOT\\PLAIN: install section Plain\n"
    "  HKLM\\" INF_TEST_PLAIN "\\Driver | \"Choice\" | REG_SZ | \"plain\"\n"
    "  HKLM\\" INF_TEST_PLAIN " | \"Function\" | delete\n"
    "  HKLM\\" INF_TEST_PLAIN " | \"Class\" | REG_SZ | \"Media\"\n"
    "  HKLM\\" INF_TEST_PLAIN " | \"ClassGuid\" | REG_SZ | \"{12345678-0000-0000-0000-000000000001}\"\n"
    "  hardware ID PCI\\VEN_0100&DEV_9999\n"
    "  hardware ID PCI\\VEN_0100&DEV_0001\n"
    "  hardware ID ROOT\\FILTER\n"
    "  hardware ID ROOT\\PLAIN\n"
    "  hardware ID manual\n";

#define BYTE_VALUE(key, name, type, bytes) { key, name, type, bytes, sizeof(bytes) - 1 }
#define TEXT_VALUE(key, name, text) { key, name, INF_SZ, text, sizeof(text) }
#define MARK_VALUE(key, name) BYTE_VALUE(key, name, INF_DWORD, "\x01\0\0\0")
#define INF_TEST_CLASS(key) TEXT_VALUE(key, "Class", "Media"), \
    TEXT_VALUE(key, "ClassGuid", "{12345678-0000-0000-0000-000000000001}")

static const struct {
    const char *key, *name;
    INFTYPE type;
    const char *data;
    size_t size;
} infWrites[] = {
    /* Every marker of the no-clobber lines before the first value; the
     * interface's line has none. */
    MARK_VALUE(INF_TEST_X86 "\\Driver.NoClobber", "Mode"),
    MARK_VALUE(INF_TEST_X86 "\\Driver.NoClobber", "Speed"),
    MARK_VALUE(INF_TEST_X86 "\\Driver.NoClobber\\Parameters", "Deep"),
    MARK_VALUE(INF_TEST_X86 "\\Hardware.NoClobber", "Tuning"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Count", INF_DWORD, "\x2a\0\0\0"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "ByteCount", INF_DWORD, "\x2a\x01\0\0"),
    TEXT_VALUE(INF_TEST_X86 "\\Driver\\Parameters", "Label", "hello; world, again"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Library", INF_EXPAND_SZ, "%SystemRoot%\\System32\0"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Names", INF_MULTI_SZ, "first, name\0second; name\0\0"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Bytes", INF_BINARY, "\x01\xff"),
    {INF_TEST_X86 "\\Driver\\Parameters", "Obsolete", INF_SZ, NULL, 0},
    TEXT_VALUE(INF_TEST_X86 "\\Driver", "Mode", "kept"),
    BYTE_VALUE(INF_TEST_X86 "\\Driver", "Speed", INF_DWORD, "\x07\0\0\0"),
    TEXT_VALUE(INF_TEST_X86 "\\Driver\\Parameters", "Deep", "below"),
    TEXT_VALUE(INF_TEST_X86 "\\Hardware", "Hint", "hardware"),
    TEXT_VALUE(INF_TEST_X86 "\\Hardware", "Tuning", "hardware"),
    TEXT_VALUE(INF_TEST_X86 "\\Interfaces\\Wave,Main", "FriendlyName", "Wave, Primary"),
    TEXT_VALUE(INF_TEST_X86 "\\Interfaces\\Wave,Main", "Volume", "interface"),
    BYTE_VALUE(INF_TEST_X86, "Function", INF_DWORD, "\x01\0\0\0"),
    INF_TEST_CLASS(INF_TEST_X86),
    TEXT_VALUE(INF_TEST_NT "\\Driver", "Choice", "NT"),
    BYTE_VALUE(INF_TEST_NT, "Function", INF_DWORD, "\0\0\0\0"),
    INF_TEST_CLASS(INF_TEST_NT),
    TEXT_VALUE(INF_TEST_PLAIN "\\Driver", "Choice", "plain"),
    {INF_TEST_PLAIN, "Function", INF_SZ, NULL, 0},
    INF_TEST_CLASS(INF_TEST_PLAIN)
};

typedef struct {
    unsigned writes, depth;
    char keys[3][512];
} INFRECORD;

static void *infRecordCreate(void *context, void *parent, const char *name)
{
    INFRECORD *r = context;
    const char *prefix = parent;
    char path[sizeof(r->keys[0])];
    size_t size = strlen(name) + (prefix ? strlen(prefix) + 1 : 0);
    CHECK(r->depth < sizeof(r->keys) / sizeof(r->keys[0]) && size < sizeof(path));
    CHECK(parent == (r->depth ? r->keys[r->depth - 1] : NULL));
    if (r->depth >= sizeof(r->keys) / sizeof(r->keys[0]) || size >= sizeof(path)) return NULL;
    if (prefix) sprintf(path, "%s\\%s", prefix, name);
    else strcpy(path, name);
    strcpy(r->keys[r->depth], path);
    return r->keys[r->depth++];
}

static void infRecordSet(void *context, void *key, const char *name, INFTYPE type,
                         const void *data, size_t size)
{
    INFRECORD *r = context;
    unsigned i = r->writes++;
    CHECK(i < sizeof(infWrites) / sizeof(infWrites[0]));
    if (i >= sizeof(infWrites) / sizeof(infWrites[0])) return;
    CHECK(!strcmp(key, infWrites[i].key) && !strcmp(name, infWrites[i].name));
    CHECK(type == infWrites[i].type && size == infWrites[i].size);
    CHECK(data ? infWrites[i].data && size == infWrites[i].size && !memcmp(data, infWrites[i].data, size)
               : infWrites[i].data == NULL);
}

static void infRecordRemove(void *context, void *key, const char *name)
{
    infRecordSet(context, key, name, INF_SZ, NULL, 0);
}

static void infRecordClose(void *context, void *key)
{
    INFRECORD *r = context;
    CHECK(r->depth && key == r->keys[r->depth - 1]);
    if (r->depth) --r->depth;
}

static FILE *infTestTemp(char *path)
{
    int fd = mkstemp(path);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "w+b");
    if (fd >= 0 && !f) {
        close(fd);
        remove(path);
    }
    CHECK(f != NULL);
    return f;
}

static void infParseCases(void)
{
    char path[] = "build/hostctl-inf-XXXXXX", listing[] = "build/hostctl-out-XXXXXX";
    char *argv[] = {"HOSTCTL", "install", "Demo", "absent.sys", "/inf", path,
                    "/quirks", "5", "manual", "/PARSE"};
    char multi[512] = {0}, text[sizeof(infListing) + 1];
    IDLIST ids = {multi, 0, sizeof(multi)};
    INFRECORD record = {0};
    INFOPS ops = {&record, infRecordCreate, infRecordSet, infRecordRemove, infRecordClose, NULL, NULL, NULL, NULL};
    FILE *f = infTestTemp(path);
    FILE *out;
    size_t n;
    if (!f) return;
    CHECK(fputs(smallInf, f) >= 0);
    CHECK(fclose(f) == 0);
    out = infTestTemp(listing);
    if (out) {
        CHECK(infParseRequested(10, argv) && !infParseRequested(9, argv));
        CHECK(infParse(10, argv, INF_TEST_DRIVERS, &ids, out) == 0);
        rewind(out);
        n = fread(text, 1, sizeof(text) - 1, out);
        text[n] = 0;
        CHECK(!strcmp(text, infListing));
        if (strcmp(text, infListing)) fputs(text, stderr);
        CHECK(fclose(out) == 0);
        CHECK(remove(listing) == 0);
    }
    {
        INFHELD held;
        unsigned long quirks = 0;
        CHECK(infHoldArgs(10, argv, INF_TEST_DRIVERS, &held, &ids, &quirks) == 0);
        infImportHeld(&held, &ops, NULL);
        infRelease(&held);
    }
    CHECK(record.writes == sizeof(infWrites) / sizeof(infWrites[0]) && record.depth == 0);
    CHECK(remove(path) == 0);
    {
        INFFILE doc;
        CHECK(infHoldFile(path, &doc, &ids) == INF_OPEN);
    }
}

typedef struct { unsigned writes, depth, changed; char keys[8]; } INFCOUNT;

static void *infCountCreate(void *context, void *parent, const char *name)
{
    INFCOUNT *c = context;
    (void)parent;
    (void)name;
    return &c->keys[c->depth++ % sizeof(c->keys)];  /* a key apart from its parent */
}

static void infCountSet(void *context, void *key, const char *name, INFTYPE type,
                        const void *data, size_t size)
{
    INFCOUNT *c = context;
    (void)key;
    ++c->writes;
    if (!strcmp(name, "Changed") && type == INF_SZ && size == 4 && !memcmp(data, "yes", 4)) ++c->changed;
}

static void infCountRemove(void *context, void *key, const char *name)
{
    infCountSet(context, key, name, INF_SZ, NULL, 0);
}

static void infCountClose(void *context, void *key)
{
    (void)key;
    --((INFCOUNT *)context)->depth;
}

/* install holds every /inf INF before it changes anything: the import uses
 * what was read even when the file changes or goes afterwards, and a failure
 * to open or allocate for any INF, the last one included, ends the command
 * before a single write with nothing left allocated. */
static void infHeldCases(void)
{
    static const char other[] =
        "[Version]\r\nClass=Other\r\n[Manufacturer]\r\nX=Models\r\n[Models]\r\n"
        "Z=Main,usb\\vid_1234&pid_5678\r\n[Main]\r\nAddReg=R\r\n[R]\r\nHKR,,Changed,,yes\r\n";
    char path[] = "build/hostctl-held-XXXXXX", second[] = "build/hostctl-held-XXXXXX";
    char *argv[] = {"HOSTCTL", "install", "Demo", "absent.sys", "/inf", path,
                    "/quirks", "5", "manual"};
    char *twoArgv[] = {"HOSTCTL", "install", "Demo", "absent.sys", "/inf", path, "/inf", second};
    char multi[512] = {0};
    static const char expectedIds[] =
        "PCI\\VEN_0100&DEV_9999\0PCI\\VEN_0100&DEV_0001\0ROOT\\FILTER\0ROOT\\PLAIN\0manual\0";
    IDLIST ids = {multi, 0, sizeof(multi)};
    INFRECORD record = {0};
    INFOPS ops = {&record, infRecordCreate, infRecordSet, infRecordRemove, infRecordClose, NULL, NULL, NULL, NULL};
    INFHELD held;
    unsigned long quirks = 0;
    long fail, allocations;
    FILE *f = infTestTemp(path);
    if (!f) return;
    CHECK(fputs(smallInf, f) >= 0);
    CHECK(fclose(f) == 0);

    /* Read once; the file is then replaced and removed before the import. */
    CHECK(infHoldArgs(9, argv, INF_TEST_DRIVERS, &held, &ids, &quirks) == 0);
    CHECK(quirks == 5);
    CHECK(ids.used == (int)sizeof(expectedIds) - 1 && !memcmp(multi, expectedIds, sizeof(expectedIds)));
    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f) {
        CHECK(fputs(other, f) >= 0);
        CHECK(fclose(f) == 0);
    }
    CHECK(remove(path) == 0);
    infImportHeld(&held, &ops, NULL);
    CHECK(record.writes == sizeof(infWrites) / sizeof(infWrites[0]) && record.depth == 0);
    infRelease(&held);
    CHECK(infAllocLive == 0);

    /* The second INF cannot be opened: the first one read is let go and
     * nothing is held, so install stops before its first change. */
    strcpy(path, "build/hostctl-held-XXXXXX");
    f = infTestTemp(path);
    if (!f) return;
    CHECK(fputs(smallInf, f) >= 0);
    CHECK(fclose(f) == 0);
    f = infTestTemp(second);
    if (f) {
        CHECK(fclose(f) == 0);
        CHECK(remove(second) == 0);
    }
    ids.used = 0;
    multi[0] = 0;
    CHECK(infHoldArgs(8, twoArgv, INF_TEST_DRIVERS, &held, &ids, &quirks) == 1);
    CHECK(held.count == 0 && held.inf == NULL && held.idPath == NULL);
    CHECK(infAllocLive == 0);
    infRelease(&held);                          /* harmless on an empty hold */

    /* Each allocation of a two-INF hold fails in turn, the last included. */
    f = fopen(second, "wb");
    CHECK(f != NULL);
    if (!f) { remove(path); return; }
    CHECK(fputs(other, f) >= 0);
    CHECK(fclose(f) == 0);
    infAllocLeft = 1000000;
    ids.used = 0;
    multi[0] = 0;
    CHECK(infHoldArgs(8, twoArgv, INF_TEST_DRIVERS, &held, &ids, &quirks) == 0);
    allocations = 1000000 - infAllocLeft;
    CHECK(allocations >= 5);                    /* the hold, two texts, two line tables, the key path */
    infRelease(&held);
    for (fail = 0; fail < allocations; ++fail) {
        infAllocLeft = fail;
        ids.used = 0;
        multi[0] = 0;
        CHECK(infHoldArgs(8, twoArgv, INF_TEST_DRIVERS, &held, &ids, &quirks) == 1);
        CHECK(held.count == 0 && held.inf == NULL && held.idPath == NULL);
        CHECK(infAllocLive == 0);
    }
    infAllocLeft = -1;

    /* Both held INFs are imported in argument order, from what was read. */
    ids.used = 0;
    multi[0] = 0;
    CHECK(infHoldArgs(8, twoArgv, INF_TEST_DRIVERS, &held, &ids, &quirks) == 0);
    CHECK(remove(path) == 0);
    CHECK(remove(second) == 0);
    {
        INFCOUNT count = {0, 0, 0, {0}};
        INFOPS counting = {&count, infCountCreate, infCountSet, infCountRemove, infCountClose, NULL, NULL, NULL, NULL};
        infImportHeld(&held, &counting, NULL);
        /* the first INF's list, then the second's Changed, Function
         * removal, Class and ClassGuid removal */
        CHECK(count.writes == sizeof(infWrites) / sizeof(infWrites[0]) + 4);
        CHECK(count.changed == 1 && count.depth == 0);
    }
    infRelease(&held);
    CHECK(infAllocLive == 0);
}

static void infLongFile(void)
{
    static const char expected[] =
        "ROOT\\TAIL: install section Tail.NT\n"
        "  HKLM\\" INF_TEST_KEY "ROOT#TAIL\\Driver | \"Read\" | REG_SZ | \"end\"\n"
        "  HKLM\\" INF_TEST_KEY "ROOT#TAIL | \"Function\" | delete\n"
        "  HKLM\\" INF_TEST_KEY "ROOT#TAIL | \"Class\" | delete\n"
        "  HKLM\\" INF_TEST_KEY "ROOT#TAIL | \"ClassGuid\" | delete\n"
        "  hardware ID ROOT\\TAIL\n";
    char path[] = "build/hostctl-long-XXXXXX", listing[] = "build/hostctl-out-XXXXXX";
    char *argv[] = {"HOSTCTL", "install", "Demo", "absent.sys", "/inf", path, "/parse"};
    char multi[128] = {0}, text[sizeof(expected) + 1];
    IDLIST ids = {multi, 0, sizeof(multi)};
    FILE *f = infTestTemp(path);
    FILE *out;
    int i;
    size_t n;
    if (!f) return;
    fputs("[Padding]\n", f);
    for (i = 0; i < 5500; ++i) fputs("key=value\n", f);
    CHECK(fputs("[Manufacturer]\nX=Models\n[Models]\nZ=Tail,root\\tail\n"
                "[Tail.NT]\nAddReg=TailReg\n[TailReg]\nHKR,,Read,,end", f) >= 0);
    CHECK(fclose(f) == 0);
    out = infTestTemp(listing);
    if (out) {
        CHECK(infParse(7, argv, INF_TEST_DRIVERS, &ids, out) == 0);
        rewind(out);
        n = fread(text, 1, sizeof(text) - 1, out);
        text[n] = 0;
        CHECK(!strcmp(text, expected));
        CHECK(fclose(out) == 0);
        CHECK(remove(listing) == 0);
    }
    CHECK(remove(path) == 0);
}

typedef struct { char log[1024]; } INFDATALOG;

static void infDataRecord(const char *dest, const char *source, int ok, int dirid, int subdir, void *context)
{
    INFDATALOG *l = context;
    size_t used = strlen(l->log);
    (void)dirid;
    (void)subdir;
    if (used < sizeof(l->log) - 176)
        sprintf(l->log + used, "%.80s<-%.80s:%d;", dest, source, ok);
}

static int infDataTally[2];      /* files visited as kept, as past the limit */

static void infDataCount(const char *dest, const char *source, int ok, int dirid, int subdir, void *context)
{
    (void)dest;
    (void)source;
    (void)dirid;
    (void)subdir;
    (void)context;
    ++infDataTally[ok == INF_DATA_TOOMANY];
}

static void infDataCases(void)
{
    static const char text[] =
        "[Version]\nClass=Net\n[Manufacturer]\nX=Models\n[Models]\nT=Inst,USB\\VID_0BDA&PID_C820\n"
        "[Inst.NT]\nCopyFiles=Tables,Images,Sub,Other\nCopyFiles=Tables\n"
        "[DestinationDirs]\nTables=12\nImages=12\nSub=12,sub\nDefaultDestDir=10\n"
        "[Tables]\nPHY.txt\nLMT.TXT,,,2\nRen.dat,Source.dat\nPath.txt,dir\\x.txt\n"
        "[Images]\nDrv.sys\nCat.cat\nHelper.dll\n"
        "[Sub]\nSub.txt\n[Other]\nOther.txt\n";
    INFFILE doc;
    INFDATALOG log;
    memset(&doc, 0, sizeof(doc));
    doc.text = INF_MALLOC(sizeof(text));
    CHECK(doc.text != NULL);
    if (!doc.text) return;
    memcpy(doc.text, text, sizeof(text));
    CHECK(infSplit(&doc) == INF_OK);
    log.log[0] = 0;
    infDataFiles(&doc, infDataRecord, &log);
    /* each file once, only data extensions, dirid 12 with no subdirectory ok;
     * a path in a name or another directory is reported, not copied */
    CHECK(!strcmp(log.log, "PHY.txt<-PHY.txt:1;LMT.TXT<-LMT.TXT:1;Ren.dat<-Source.dat:1;"
                           "Path.txt<-dir\\x.txt:-1;Sub.txt<-Sub.txt:0;Other.txt<-Other.txt:0;"));
    if (strcmp(log.log, "PHY.txt<-PHY.txt:1;LMT.TXT<-LMT.TXT:1;Ren.dat<-Source.dat:1;"
                        "Path.txt<-dir\\x.txt:-1;Sub.txt<-Sub.txt:0;Other.txt<-Other.txt:0;"))
        fputs(log.log, stderr);
    infFree(&doc);
    {   /* a list that does not copy a file must not shadow a later one that does; DefaultDestDir 12 applies */
        static const char more[] =
            "[Manufacturer]\nX=Models\n[Models]\nT=Inst,USB\\VID_0BDA&PID_C820\n"
            "[Inst]\nCopyFiles=Sub,Tables\n[DestinationDirs]\nSub=12,sub\nDefaultDestDir=12\n"
            "[Sub]\nT.txt\n[Tables]\nT.txt\nU.bin\n";
        memset(&doc, 0, sizeof(doc));
        doc.text = INF_MALLOC(sizeof(more));
        CHECK(doc.text != NULL);
        if (!doc.text) return;
        memcpy(doc.text, more, sizeof(more));
        CHECK(infSplit(&doc) == INF_OK);
        log.log[0] = 0;
        infDataFiles(&doc, infDataRecord, &log);
        CHECK(!strcmp(log.log, "T.txt<-T.txt:1;U.bin<-U.bin:1;"));
        if (strcmp(log.log, "T.txt<-T.txt:1;U.bin<-U.bin:1;")) fputs(log.log, stderr);
        infFree(&doc);
    }
    {   /* @file goes to DefaultDestDir; device names, wildcards, trailing dots and long names are not plain */
        static const char at12[] =
            "[Manufacturer]\nX=Models\n[Models]\nT=Inst,USB\\VID_0BDA&PID_C820\n"
            "[Inst]\nCopyFiles=@Q.txt,Names\n[DestinationDirs]\nDefaultDestDir=12\n"
            "[Names]\nCOM1.txt\nNUL.txt\nGood.txt,CON\nA?.txt\nx.txt.\nSp.txt,Sp ace.\n"
            "LongLongLongLongLongLongLongLongLongLongLongLongLongLongLongLongLongLong.txt\n";
        char at11[sizeof(at12)];
        char *eleven;
        memcpy(at11, at12, sizeof(at12));
        memset(&doc, 0, sizeof(doc));
        doc.text = INF_MALLOC(sizeof(at12));
        CHECK(doc.text != NULL);
        if (!doc.text) return;
        memcpy(doc.text, at12, sizeof(at12));
        CHECK(infSplit(&doc) == INF_OK);
        log.log[0] = 0;
        infDataFiles(&doc, infDataRecord, &log);
        CHECK(strstr(log.log, "Q.txt<-Q.txt:1;COM1.txt<-COM1.txt:-1;NUL.txt<-NUL.txt:-1;Good.txt<-CON:-1;"
                              "A?.txt<-A?.txt:-1;Sp.txt<-Sp ace.:-1;") == log.log);
        CHECK(strstr(log.log, ":-2;") != NULL);
        infFree(&doc);
        eleven = strstr(at11, "DefaultDestDir=12");
        CHECK(eleven != NULL);
        if (!eleven) return;
        eleven[15] = '1';
        eleven[16] = '1';
        memset(&doc, 0, sizeof(doc));
        doc.text = INF_MALLOC(sizeof(at11));
        CHECK(doc.text != NULL);
        if (!doc.text) return;
        memcpy(doc.text, at11, sizeof(at11));
        CHECK(infSplit(&doc) == INF_OK);
        log.log[0] = 0;
        infDataFiles(&doc, infDataRecord, &log);
        CHECK(strstr(log.log, "Q.txt<-Q.txt:0;") == log.log);
        infFree(&doc);
    }
    {   /* a name too long to keep is not taken for the 63-character name it starts with, in either order */
        char longer[1024], name[64];
        int order, rows;
        char *at;
        memset(name, 'A', 59);
        strcpy(name + 59, ".txt");
        for (order = 0; order < 2; ++order) {
            sprintf(longer, "[Manufacturer]\nX=Models\n[Models]\nT=Inst,USB\\VID_0BDA&PID_C820\n"
                    "[Inst]\nCopyFiles=L\n[DestinationDirs]\nL=12\n[L]\n%s%s\n%s%s\n",
                    name, order ? ".dat" : "", name, order ? "" : ".dat");
            memset(&doc, 0, sizeof(doc));
            doc.text = INF_MALLOC(strlen(longer) + 1);
            CHECK(doc.text != NULL);
            if (!doc.text) return;
            strcpy(doc.text, longer);
            CHECK(infSplit(&doc) == INF_OK);
            log.log[0] = 0;
            infDataFiles(&doc, infDataRecord, &log);
            for (rows = 0, at = log.log; (at = strchr(at, ';')) != NULL; ++at) ++rows;
            CHECK(rows == 2);
            CHECK(strstr(log.log, ":1;") != NULL && strstr(log.log, ":-2;") != NULL);
            infFree(&doc);
        }
    }
    {   /* Check the stored names as well as the reported result. */
        static INFDATA data;
        char dest[65], source[66];
        memset(&data, 0, sizeof(data));
        memset(dest, 'D', sizeof(dest) - 1);
        memset(source, 'S', sizeof(source) - 1);
        dest[sizeof(dest) - 1] = source[sizeof(source) - 1] = 0;
        memset(data.dest[0], 'x', sizeof(data.dest[0]));
        memset(data.source[0], 'x', sizeof(data.source[0]));
        infDataName(&data, dest, source, 12, 1);
        CHECK(data.count == 1 && data.result[0] == INF_DATA_TOOLONG);
        CHECK(!memcmp(data.dest[0], dest, 63) && data.dest[0][63] == 0);
        CHECK(!memcmp(data.source[0], source, 63) && data.source[0][63] == 0);
        memset(data.source[1], 'x', sizeof(data.source[1]));
        infDataName(&data, "ok.txt", "in.txt", 12, 1);
        CHECK(data.count == 2 && data.result[1] == INF_DATA_COPY);
        CHECK(!memcmp(data.source[1], "in.txt", sizeof("in.txt")));
    }
    {   /* more files than the reader keeps are named once each, however often they are listed */
        char big[4096] = "[Manufacturer]\nX=Models\n[Models]\nT=Inst,USB\\VID_0BDA&PID_C820,USB\\VID_0BDA&PID_C821\n"
                         "[Inst]\nCopyFiles=L,L\n[DestinationDirs]\nL=12\n[L]\n";
        static const char longName[] =
            "LongLongLongLongLongLongLongLongLongLongLongLongLongLongLongLong.txt";
        char expected[192], *at, *overflow;
        int i, many = 0;
        for (i = 0; i < 32; ++i) sprintf(big + strlen(big), "F%d.txt\n", i);
        overflow = big + strlen(big);
        sprintf(overflow, "%s\nF32.txt\n", longName);
        sprintf(expected, "%s<-%s:%d;F32.txt<-F32.txt:%d;",
                longName, longName, INF_DATA_TOOLONG, INF_DATA_TOOMANY);
        memset(&doc, 0, sizeof(doc));
        doc.text = INF_MALLOC(strlen(big) + 1);
        CHECK(doc.text != NULL);
        if (!doc.text) return;
        strcpy(doc.text, big);
        CHECK(infSplit(&doc) == INF_OK);
        log.log[0] = 0;
        infDataFiles(&doc, infDataRecord, &log);
        CHECK(strstr(log.log, expected) == log.log);
        for (at = log.log; (at = strstr(at, ":-")) != NULL; at += 2) ++many;
        CHECK(many == 2);
        infFree(&doc);
        *overflow = 0;
        for (i = 32; i < 70; ++i) sprintf(big + strlen(big), "F%d.txt\n", i);
        memset(&doc, 0, sizeof(doc));
        doc.text = INF_MALLOC(strlen(big) + 1);
        CHECK(doc.text != NULL);
        if (!doc.text) return;
        strcpy(doc.text, big);
        CHECK(infSplit(&doc) == INF_OK);
        infDataTally[0] = infDataTally[1] = 0;
        infDataFiles(&doc, infDataCount, NULL);
        CHECK(infDataTally[0] == 32 && infDataTally[1] == 33);    /* 32 kept, 32 named past them, then one more */
        infFree(&doc);
    }
}

static void kmdfCommandCases(void)
{
    char text[HC_KMDF_DATA_SIZE + 1];
    char *argv[] = {"HOSTCTL", "kmdf", "REGISTER", "1"};

    CHECK(HcKmdfExpectedSize(NULL, 4) == 4);
    CHECK(HcKmdfExpectedSize(NULL, sizeof(text)) == 0);
    memset(text, 'x', sizeof(text) - 1);
    text[sizeof(text) - 1] = 0;
    CHECK(HcKmdfExpectedSize(text, 4) == 0);
    text[sizeof(text) - 2] = 0;
    CHECK(HcKmdfExpectedSize(text, 4) == HC_KMDF_DATA_SIZE);

    CHECK(HcKmdfLedgerCommand(4, argv) == HC_KMDF_REGISTER);
    CHECK(HcKmdfLedgerCommand(3, argv) == HC_KMDF_NO_LEDGER);
    argv[2] = "unregister";
    CHECK(HcKmdfLedgerCommand(3, argv) == HC_KMDF_UNREGISTER);
    argv[2] = "status";
    CHECK(HcKmdfLedgerCommand(3, argv) == HC_KMDF_STATUS);
    argv[2] = "trace";
    argv[3] = "on";
    CHECK(HcKmdfLedgerCommand(4, argv) == HC_KMDF_TRACE);
    argv[2] = "extract";
    argv[3] = "source";
    CHECK(HcKmdfLedgerCommand(4, argv) == HC_KMDF_NO_LEDGER);

    argv[2] = "repair";
    CHECK(HcKmdfLedgerCommand(3, argv) == HC_KMDF_REPAIR);
    CHECK(HcKmdfLedgerCommand(4, argv) == HC_KMDF_NO_LEDGER);

    CHECK(HcKmdfKeepCreated(HC_KMDF_KEY_CREATED, 1));
    CHECK(!HcKmdfKeepCreated(HC_KMDF_KEY_CREATED, 0));
    CHECK(!HcKmdfKeepCreated(0, 1));
    CHECK(!HcKmdfKeepCreated(1, 1));
}

static void kmdfRegistration(void)
{
    unsigned long prior = HC_KMDF_KEY_CREATED | 1, after;
    CHECK(!strcmp(HcKmdfMissingFile(0, 0), "wdfldr.sys"));
    CHECK(!strcmp(HcKmdfMissingFile(1, 0), "wdf01000.sys"));
    CHECK(!HcKmdfMissingFile(1, 1));
    CHECK(!HcKmdfWriteValue(1, 0, 0));
    CHECK(HcKmdfWriteValue(1, HC_KMDF_KEY_CREATED, 0));
    CHECK(!HcKmdfWriteValue(1, HC_KMDF_KEY_CREATED, 1));
    CHECK(HcKmdfWriteValue(0, 0, 0));
    CHECK(!HcKmdfWriteValue(0, 0, 1));
    CHECK(HcKmdfConflict(0, 0, 1, 0)); /* stale Versions\\1\\Service */
    CHECK(HcKmdfConflict(1, 0, 0, 0)); /* empty foreign service */
    CHECK(HcKmdfConflict(1, HC_KMDF_KEY_CREATED, 1, 0));
    CHECK(!HcKmdfConflict(1, HC_KMDF_KEY_CREATED, 0, 0));
    CHECK(!HcKmdfConflict(0, 0, 0, 0));
    CHECK(!HcKmdfConflict(1, 0, 1, 1));
    CHECK(HcKmdfSameWrite(1, 2, 1, 2));
    CHECK(!HcKmdfSameWrite(1, 2, 2, 2));
    CHECK(!HcKmdfSameWrite(1, 2, 1, 3));
    CHECK(HcKmdfRemoveValue(2, 1, 1));
    CHECK(!HcKmdfRemoveValue(2, 0, 1));
    CHECK(!HcKmdfRemoveValue(2, 1, 0));
    /* A successful undo refreshes the prior mask. A refused delete
     * leaves its bit in the mask passed to whole-key recovery. Real
     * last-write timestamps and registry failure statuses need a guest. */
    CHECK(HcKmdfAfterDelete(7, 2, 1) == 3);
    CHECK(HcKmdfAfterDelete(7, 2, 0) == 7);
    CHECK(HcKmdfAfterDelete(HC_KMDF_KEY_CREATED | 1, 0, 1) == HC_KMDF_KEY_CREATED);
    CHECK(HcKmdfAfterDelete(1, 0, 1) == 0);
    CHECK(HcKmdfRemoveKey(HC_KMDF_KEY_CREATED, 0, 0));
    CHECK(!HcKmdfRemoveKey(0, 0, 0));
    CHECK(!HcKmdfRemoveKey(HC_KMDF_KEY_CREATED, 1, 0));
    CHECK(!HcKmdfRemoveKey(HC_KMDF_KEY_CREATED, 0, 1));
    /* A replacement Versions\1 key contains the same Service data.
     * Repair drops the record even when the current value matches. */
    CHECK(HcKmdfRepairAction(prior, 1, 1, 0) == HC_KMDF_REPAIR_REPORT_AND_DROP);
    after = HcKmdfRepairAction(prior, 1, 1, 0) == HC_KMDF_REPAIR_REPORT_AND_DROP ? 0 : prior;
    CHECK(!HcKmdfRemoveValue(after, 0, 1));
    /* An absent value whose bit was intent only leaves no ownership either. */
    CHECK(!HcKmdfRemoveValue(after, 0, 0) && !HcKmdfRemoveValue(after, 0, 1));
    CHECK(!HcKmdfRemoveKey(after, 0, 0));
    CHECK(HcKmdfRepairAction(HC_KMDF_KEY_CREATED, 1, 1, 0) == HC_KMDF_REPAIR_REPORT_AND_DROP);
    CHECK(HcKmdfRepairAction(0, 1, 1, 0) == HC_KMDF_REPAIR_EMPTY);
    CHECK(HcKmdfRepairAction(3, 0, 1, 0) == HC_KMDF_REPAIR_GONE);
    CHECK(HcKmdfRepairAction(3, 1, 0, 0) == HC_KMDF_REPAIR_UNREADABLE);
    CHECK(HcKmdfRepairAction(3, 1, 1, 1) == HC_KMDF_REPAIR_KEEP);
    CHECK(HcKmdfRepairAction(3, 1, 0, 1) == HC_KMDF_REPAIR_UNREADABLE);
}

static void kmdfRecovery(void)
{
    unsigned long prior = HC_KMDF_KEY_CREATED | 1, flags;

    /* A second writer supplied matching bytes after the intent. No
     * successful live SET was checkpointed, so unregister cannot remove it. */
    CHECK(HcKmdfApplied(HC_KMDF_SET, 0, 0) == 0);
    CHECK(HcKmdfApplied(HC_KMDF_SET, 1, 1) == HC_KMDF_UNPROVEN);
    CHECK(!HcKmdfRemoveValue(prior, 1, 1));
    CHECK(!HcKmdfRemoveKey(prior, 0, 1));
    CHECK(HcKmdfApplied(HC_KMDF_SET, 1, 0) == -1);
    flags = HcKmdfAfter(HC_KMDF_SET, prior, 1);
    CHECK(flags == (prior | 2));
    CHECK(HcKmdfApplied(HC_KMDF_DELETE, 1, 1) == 0);
    CHECK(HcKmdfApplied(HC_KMDF_DELETE, 0, 0) == 1);
    CHECK(HcKmdfApplied(HC_KMDF_DELETE, 1, 0) == -1);
    CHECK(HcKmdfAfter(HC_KMDF_DELETE, flags, 1) == prior);
    CHECK(HcKmdfApplied(HC_KMDF_CREATE, 0, 0) == 0);
    CHECK(HcKmdfApplied(HC_KMDF_CREATE, 1, 1) == HC_KMDF_UNPROVEN);
    CHECK(HcKmdfApplied(HC_KMDF_CREATE, 1, 0) == HC_KMDF_UNPROVEN);
    CHECK(HcKmdfAfter(HC_KMDF_CREATE, 0, 0) == HC_KMDF_KEY_CREATED);
    CHECK(HcKmdfApplied(HC_KMDF_DROP, 0, 0) == 1);
    CHECK(HcKmdfAfter(HC_KMDF_DROP, prior, 0) == 0);
}

static void wdmAdmission(void)
{
    /* HOSTCTL maxlevel wdm: only auto from NT 5.0 on, where WDMHOST.SYS does not run. */
    CHECK(HcMaxLevelWdmApplies(3, 0, 0x100) && HcMaxLevelWdmApplies(4, 0, 0x120));
    CHECK(!HcMaxLevelWdmApplies(5, 0, 0x100) && !HcMaxLevelWdmApplies(5, 0, 0x110) &&
          !HcMaxLevelWdmApplies(5, 0, 0x120) && !HcMaxLevelWdmApplies(6, 0, 0x105));
    CHECK(HcMaxLevelWdmApplies(5, 0, 0) && HcMaxLevelWdmApplies(6, 0, 0));
    /* HOSTCTL install and level NAME (GetVersion's value): NT 3.1 to 4.0 and 9x as before, not 2000 and later. */
    CHECK(HcHostDriversApply(0x02100A03UL) && HcHostDriversApply(0x04213303UL) && HcHostDriversApply(0x05650004UL));
    CHECK(HcHostDriversApply(0xC0000A04UL) && HcHostDriversApply(0xC0005A04UL));
    CHECK(HcHostDriversApply(0x80000005UL));     /* the 9x bit decides, whatever the version byte */
    CHECK(!HcHostDriversApply(0x08930005UL) && !HcHostDriversApply(0x0A280105UL) &&
          !HcHostDriversApply(0x0ECE0205UL) && !HcHostDriversApply(0x17700006UL));
    /* A command given WDMHOST as its service (svcload and wdm120 adopt):
     * refused from Windows 2000 on, in any case; other names and older systems as before. */
    CHECK(HcHostServiceRefused("WDMHOST", 0x08930005UL) && HcHostServiceRefused("wdmhost", 0x0A280105UL) &&
          HcHostServiceRefused("WdmHost", 0x00000105UL) && HcHostServiceRefused("WDMHOST", 0x17700006UL));
    CHECK(!HcHostServiceRefused("WDMHOST", 0x05650004UL) && !HcHostServiceRefused("WDMHOST", 0x02100A03UL) &&
          !HcHostServiceRefused("WDMHOST", 0xC0000A04UL));
    CHECK(!HcHostServiceRefused("WKKSION", 0x0A280105UL) && !HcHostServiceRefused("WDMHOST2", 0x0A280105UL) &&
          !HcHostServiceRefused("WDMHOS", 0x0A280105UL) && !HcHostServiceRefused("", 0x0A280105UL));
}

/* A PE32 driver importing NAMES (by name, each after a two-byte hint) and
 * ORDINALS from NDIS.SYS, and KeNothing from SECOND. One section ".idata"
 * at RVA 0x3000, raw data at 0x200: the descriptors at 0x3000, the module
 * names at 0x3080 and 0x3090, NDIS.SYS's lookup table at 0x3100 (its
 * OriginalFirstThunk, or with OFT 0 its FirstThunk alone), SECOND's at
 * 0x3180, the hint/name entries from 0x3200, 0x20 bytes apart. */
static void buildImporter(Image *im, const char *const *names, int count,
                          const unsigned long *ordinals, int ordinalCount, int oft, const char *second)
{
    unsigned char *b;
    int i, k = 0;
    memset(im, 0, sizeof(*im));
    b = im->bytes;
    b[0] = 'M'; b[1] = 'Z';
    put32(b + 0x3C, 0x80);
    memcpy(b + 0x80, "PE\0\0", 4);
    put16(b + 0x84, 0x14C);
    put16(b + 0x86, 1);
    put16(b + 0x94, 224);
    put16(b + 0x98, 0x10B);
    put32(b + 0x98 + 92, 16);
    put32(b + 0x98 + 104, 0x3000);
    put32(b + 0x98 + 108, 60);
    memcpy(b + 0x178, ".idata", 6);
    put32(b + 0x178 + 8, 0x800);
    put32(b + 0x178 + 12, 0x3000);
    put32(b + 0x178 + 16, 0x600);
    put32(b + 0x178 + 20, 0x200);
    put32(b + 0x200 + 0, oft ? 0x3100 : 0);
    put32(b + 0x200 + 12, 0x3080);
    put32(b + 0x200 + 16, 0x3100);
    strcpy((char *)b + 0x280, "NDIS.SYS");
    put32(b + 0x214 + 0, 0x3180);
    put32(b + 0x214 + 12, 0x3090);
    put32(b + 0x214 + 16, 0x3180);
    strcpy((char *)b + 0x290, second);
    for (i = 0; i < count; ++i, ++k) {
        put32(b + 0x300 + k * 4, 0x3200 + (unsigned long)k * 0x20);
        strcpy((char *)b + 0x402 + k * 0x20, names[i]);
    }
    for (i = 0; i < ordinalCount; ++i, ++k) put32(b + 0x300 + k * 4, 0x80000000UL | ordinals[i]);
    put32(b + 0x380, 0x3200 + (unsigned long)k * 0x20);
    strcpy((char *)b + 0x402 + k * 0x20, "KeNothing");
    im->size = 0x800;
}

static void wdmImportCases(void)
{
    static const char *const bind[] = { "WdfVersionBind", "WdfVersionBindClass" };
    static const char *ks[] = { "ntoskrnl.exe", "ks.sys" };
    WdmAdopt a;
    char out[HC_IMPORT_CAP + 1];
    char *name;

    wdmInit(&a, "vendor.sys", 0, 1);
    buildImporter(&a.image, bind, 2, NULL, 0, 1, "ntoskrnl.exe");
    strcpy((char *)a.image.bytes + 0x280, "wdfldr.sys");
    memset(out, 'X', sizeof(out));
    CHECK(wdmForeign(&a, a.expected, out, HC_IMPORT_CAP - 1) == -1 && out[0] == 'X');
    CHECK(wdmForeign(&a, a.expected, out, sizeof(out)) == HC_IMPORT_KMDF && !out[0]);
    CHECK(out[HC_IMPORT_CAP] == 'X');

    buildImporter(&a.image, bind + 1, 1, NULL, 0, 1, "ntoskrnl.exe");
    strcpy((char *)a.image.bytes + 0x280, "wdfldr.sys");
    CHECK(wdmForeign(&a, a.expected, out, HC_IMPORT_CAP) == HC_IMPORT_BAD_KMDF &&
          !strcmp(out, "missing WdfVersionBind"));

    /* The final mapped thunk name can occupy the entire output buffer. */
    buildImporter(&a.image, bind, 1, NULL, 0, 1, "ntoskrnl.exe");
    strcpy((char *)a.image.bytes + 0x280, "wdfldr.sys");
    put32(a.image.bytes + 0x304, 0x3400);
    name = (char *)a.image.bytes + 0x602;
    memset(name, 'Q', HC_IMPORT_CAP);
    name[HC_IMPORT_CAP - 1] = 0;
    CHECK(wdmForeign(&a, a.expected, out, HC_IMPORT_CAP) == HC_IMPORT_BAD_KMDF &&
          !memcmp(out, name, HC_IMPORT_CAP) && out[HC_IMPORT_CAP] == 'X');
    name[HC_IMPORT_CAP - 1] = 'Q';
    CHECK(wdmForeign(&a, a.expected, out, HC_IMPORT_CAP) == -1 && out[HC_IMPORT_CAP] == 'X');

    build(&a.image, ks, 2);
    CHECK(wdmForeign(&a, a.expected, out, HC_IMPORT_CAP) == HC_IMPORT_KS && !out[0]);
    CHECK(HcImportsModule(a.image.bytes, 0, "ks.sys") == -1);
    a.image.size = 0;
    CHECK(wdmForeign(&a, a.expected, out, HC_IMPORT_CAP) == -1);
}

static void wdmKmdfAdoption(void)
{
    static const char *const names[] = { "WdfVersionBind", "WdfVersionUnbind",
                                        "WdfVersionBindClass", "WdfVersionUnbindClass" };
    static const unsigned long ordinal = 1;
    /* The first free name for "example" uses hash suffix 23EA1. */
    static const char *const copies[2][2] = {
        { "WKL23EA1.SYS", "WKU23EA1.SYS" },
        { "W6L23EA1.SYS", "W6U23EA1.SYS" }
    };
    static const int writeOrder[] = { 1, 2, 7, 6, 0 };
    WdmAdopt a;
    HcValue original[8];
    char expectedCopy[HC_PATH_CAP];
    const char *why;
    int native, usb;

    for (native = 0; native < 2; ++native) for (usb = 0; usb < 2; ++usb) {
        const HcAdopt *desc = native ? &HcWdm600LegacyDesc : &HcWdm120Desc;
        const char *stub = usb ? desc->stubU : desc->stubL;
        const char *copy = copies[native][usb];
        wdmInit(&a, "System32\\Drivers\\vendor.sys", usb, 2);
        buildImporter(&a.image, names, 4, NULL, 0, !usb, usb ? "USBD.SYS" : "ntoskrnl.exe");
        strcpy((char *)a.image.bytes + 0x280, "WDFLdr.SYS");
        CHECK(hcJoin(a.stub, DRIVERS, stub));
        a.hasSupplement = !native;
        memcpy(original, a.values, sizeof(original));

        a.stopped = 0;
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && strstr(why, "stop it first"));
        CHECK(a.writes == 0 && a.copies == 0 && sameValues(a.values, original, 8));
        a.stopped = 1;
        a.hasUsbd = 0;
        if (usb) {
            CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && HcAdoptExitCode(0, why) == 3);
            CHECK(a.writes == 0 && a.copies == 0);
            a.hasUsbd = 1;
        }

        a.failAt = 5;
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0);
        CHECK(a.files->count == 0 && sameValues(a.values, original, 8));
        a.failAt = a.writtenCount = 0;
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 1 && strstr(why, stub));
        CHECK(a.writtenCount == 5 && !memcmp(a.written, writeOrder, sizeof(writeOrder)));
        CHECK(!strcmp((char *)a.values[1].data, (char *)original[0].data));
        CHECK(a.values[2].type == 1 && !strcmp((char *)a.values[2].data, "vendor.sys"));
        CHECK(a.values[6].present && !strcmp((char *)a.values[6].data, copy));
        CHECK(hcJoin(expectedCopy, "System32\\Drivers", copy));
        CHECK(!strcmp((char *)a.values[0].data, expectedCopy));
        CHECK(hcJoin(expectedCopy, DRIVERS, copy));
        CHECK(a.files->count == 1 && !strcmp(a.files->paths[0], expectedCopy));
        CHECK(hcAdoptOwnStub(desc, (char *)a.values[0].data, 1));
        CHECK(!hcAdoptOwnStub(desc, (char *)a.values[0].data, 0));

        a.stopped = 0;
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 1, &why) == 0 && strstr(why, "stop it first"));
        CHECK(a.writtenCount == 5 && a.removes == 1 && a.files->count == 1);
        a.stopped = 1;
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 1, &why) == 1);
        CHECK(a.files->count == 0 && sameValues(a.values, original, 8));
    }

    for (native = 0; native < 2; ++native) {
        const HcAdopt *desc = native ? &HcWdm600LegacyDesc : &HcWdm120Desc;
        wdmInit(&a, "vendor.sys", 0, 1);
        buildImporter(&a.image, names, 1, NULL, 0, 1, "another.sys");
        strcpy((char *)a.image.bytes + 0x280, "wdfldr.sys");
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && strstr(why, "another.sys"));
        strcpy((char *)a.image.bytes + 0x290, "ks.sys");
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && strstr(why, "ks.sys"));
        strcpy((char *)a.image.bytes + 0x290, "ntoskrnl.exe");
        strcpy((char *)a.image.bytes + 0x402, "WdfUnsupported");
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && strstr(why, "WdfUnsupported"));
        buildImporter(&a.image, names, 1, &ordinal, 1, 1, "ntoskrnl.exe");
        strcpy((char *)a.image.bytes + 0x280, "wdfldr.sys");
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && strstr(why, "ordinal"));
        put32(a.image.bytes + 0x304, 0x3fff);
        CHECK(HcAdoptCore(&wdmOps, desc, DRIVERS, 0, &why) == 0 && strstr(why, "PE32"));
        CHECK(a.writes == 0 && a.copies == 0);
    }
}

/* WDM 1.20 keeps record 0039's release: a content-only WkW120StubCopyId
 * whose content matches the file removes the copy (variant 0, and with a
 * second link, variant 2, as before), one that does not leaves it
 * (variant 1); an adoption through the copy operation and its release
 * still pair (variant 3). */
static void wdm120ContentOnlyRelease(void)
{
    static const char *const names[] = { "matching content-only record", "mismatching content-only record",
                                         "content-only record, second link", "adoption and release" };
    WdmAdopt a;
    const char *why;
    int variant, r, ok;
    for (variant = 0; variant < 4; ++variant) {
        wdmInit(&a, "vendor.sys", 0, 1);
        r = HcWdm120(&wdmOps, DRIVERS, 0, &why);
        ok = r == 1 && a.files->count == 1 && a.values[7].present;
        if (!ok) printf("case \"WDM 1.20 %s\": adoption %d, why \"%s\"\n", names[variant], r, why);
        CHECK(ok);
        if (variant < 3) value(&a.values[7], STUB_ID, 1);
        if (variant == 1) a.files->identities[0] = VENDOR_ID;
        if (variant == 2) a.files->links[0] = 2;
        a.removes = 0;
        r = HcWdm120(&wdmOps, DRIVERS, 1, &why);
        if (variant == 1)
            ok = r == 1 && !a.removes && a.files->count == 1 && !a.values[6].present &&
                 !strcmp(why, "released; original ImagePath restored; WKL23EA1.SYS is not the recorded copy and was left");
        else
            ok = r == 1 && a.removes == 1 && !a.files->count && !a.values[6].present && !a.values[7].present &&
                 !strcmp(why, "released; original ImagePath restored");
        if (!ok) printf("case \"WDM 1.20 %s\": result %d, removes %d, files %d, why \"%s\"\n", names[variant], r,
                        a.removes, a.files->count, why);
        CHECK(ok);
    }
}

/* Case "WDM 1.20 copy record": a new WDM 1.20 adoption records its copy by
 * the content part alone, the exact form an earlier HOSTCTL compares
 * whole (record 0039), whatever the copy operation reads back. */
static void wdm120CopyRecordCases(void)
{
    WdmAdopt a;
    const char *why;
    int ok;
    wdmInit(&a, "vendor.sys", 0, 1);
    wdmOps.service = "example";
    CHECK(HcWdm120(&wdmOps, DRIVERS, 0, &why) == 1);
    ok = a.values[7].present && a.values[7].type == 1 && !strcmp((char *)a.values[7].data, STUB_ID) &&
         a.values[7].size == sizeof(STUB_ID) && hcIdentityText((char *)a.values[7].data);
    if (!ok) printf("case \"WDM 1.20 copy record\": recorded \"%s\"\n", (char *)a.values[7].data);
    CHECK(ok);
    CHECK(HcWdm120(&wdmOps, DRIVERS, 1, &why) == 1);
    CHECK(a.removes == 1 && !a.files->count && !a.values[7].present);
}

static void debugFilterCases(void)
{
    unsigned i;
    unsigned long mask;
    const char *name = HcDebugFilterName("win2000");
    static const struct {
        const char *Text;
        unsigned long Value;
    } valid[] = {
        { "0", 0 }, { "010", 10 }, { "08", 8 },
        { "4294967295", 0xffffffffUL }, { "0XffFFffFF", 0xffffffffUL },
        { "0x80000000", 0x80000000UL }, { "2147483648", 0x80000000UL },
    };
    static const char *const invalid[] = {
        "", "0x", "x10", "abc", "0x1q", "4294967296", "0x100000000",
        "+1", "-1", " 1", "1 ", "1.0", "1junk",
    };

    CHECK(!strcmp(WK_DEBUG_FILTER_KEY,
                  "System\\CurrentControlSet\\Control\\Session Manager\\Debug Print Filter"));
    CHECK(name && !strcmp(name, "WIN2000"));
    name = HcDebugFilterName("iHvNeTwOrK");
    CHECK(name && !strcmp(name, "IHVNETWORK"));
    name = HcDebugFilterName("default");
    CHECK(name && !strcmp(name, "DEFAULT"));
    CHECK(!HcDebugFilterName("IHV"));
    CHECK(!HcDebugFilterName("DEFAULT "));
    CHECK(!HcDebugFilterName(""));
    for (i = 0; i < sizeof(valid) / sizeof(valid[0]); ++i)
        CHECK(HcDebugFilterMask(valid[i].Text, &mask) && mask == valid[i].Value);
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        mask = 42;
        CHECK(!HcDebugFilterMask(invalid[i], &mask) && mask == 42);
    }
}

#include "hostctl_registry_test.c"
/* The automatic registration: what it makes and what it takes back. */
typedef struct { int there, room, fail, noMixer, midiFull, writes, changes, refuse; unsigned long made; } WINMM;
static int wmThere(void *c, unsigned part) { return (((WINMM *)c)->there & (int)part) != 0; }
static int wmRoom(void *c) { return ((WINMM *)c)->room; }
static int wmChange(void *c, unsigned part, int remove)
{
    WINMM *w = c;
    int parts = part == HC_WINMM_WAVE ? HC_WINMM_WAVE | HC_WINMM_MIXER : (int)part;
    ++w->changes;
    if (w->fail & (int)part) return HC_MIDI_FAILED;
    if (remove) { w->there &= ~parts; return HC_MIDI_OK; }
    /* Never made before it is recorded as this one's, unless it was there. */
    if ((part & (HC_WINMM_WAVE | HC_WINMM_MIDI)) && !(w->there & (int)part)) CHECK(w->made & part);
    if (part == HC_WINMM_MIDI && w->midiFull && !(w->there & HC_WINMM_MIDI)) return HC_MIDI_FULL;
    if (w->noMixer) parts &= ~HC_WINMM_MIXER;
    w->there |= parts;
    return HC_MIDI_OK;
}
static int wmMade(void *c, unsigned long *parts) { *parts = ((WINMM *)c)->made; return 1; }
static int wmKeep(void *c, unsigned long parts)
{
    WINMM *w = c;
    if (w->refuse) return 0;
    w->made = parts;
    ++w->writes;
    return 1;
}
static void winmm(void)
{
    char *line[] = {"HOSTCTL", "install", "X", "X.SYS", "/NoWinMM", "PCI\\VEN_1", NULL};
    char ids[100];
    IDLIST list = {ids, 0, sizeof(ids)};
    INFHELD held;
    unsigned long quirks = 0;
    enum { ALL = HC_WINMM_WAVE | HC_WINMM_MIDI | HC_WINMM_MIXER };
    WINMM w;
    HcWinmm p = {&w, wmThere, wmRoom, wmChange, wmMade, wmKeep};
    int writes;
    CHECK(HcWinmmTake("", -1, 3) && HcWinmmTake("MMDRV.DLL", 0, 0) && !HcWinmmTake("mmdrv.dll", 1, 0) && !HcWinmmTake("mmdrv.dll", 0, 1));
    CHECK(!HcWinmmTake("mmdrv.dll", -1, 0) && !HcWinmmTake("mmdrv.dll", 0, -1) && !HcWinmmTake("other.dll", 0, 0));
    /* The switch is no hardware ID. */
    CHECK(!infHoldArgs(6, line, "D\\", &held, &list, &quirks) && held.noWinmm && !strcmp(ids, line[5]) && list.used == (int)strlen(line[5]) + 1);
    memset(&w, 0, sizeof(w));
    w.room = 1;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_OK && w.there == ALL && w.made == ALL);
    writes = w.writes;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_OK && w.there == ALL && w.made == ALL && w.writes == writes);
    CHECK(HcWinmmRelease(&p) && !w.there && !w.made);
    writes = w.changes;
    CHECK(HcWinmmRelease(&p) && w.changes == writes);
    /* What a user registered is used, and stays. */
    w.there = HC_WINMM_WAVE;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_OK && w.made == (HC_WINMM_MIDI | HC_WINMM_MIXER));
    CHECK(HcWinmmRelease(&p) && w.there == HC_WINMM_WAVE && !w.made);
    w.there = ALL;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_OK && !w.made && HcWinmmRelease(&p) && w.there == ALL);
    /* NT 3.1 with another driver's wave entry: left, MIDI still made. */
    memset(&w, 0, sizeof(w));
    CHECK(HcWinmmRegister(&p) == HC_WINMM_LEFT && w.there == HC_WINMM_MIDI && w.made == HC_WINMM_MIDI);
    /* No mixer functions, and no entry left for MIDI: the sound is there. */
    memset(&w, 0, sizeof(w));
    w.room = w.noMixer = w.midiFull = 1;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_OK && w.there == HC_WINMM_WAVE && w.made == HC_WINMM_WAVE);
    /* A failure is told, and nothing is recorded that was not made. */
    memset(&w, 0, sizeof(w));
    w.room = 1;
    w.fail = HC_WINMM_WAVE;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_FAILED && w.there == HC_WINMM_MIDI && w.made == HC_WINMM_MIDI);
    w.fail = HC_WINMM_MIDI;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_OK || w.there & HC_WINMM_WAVE);
    CHECK(!HcWinmmRelease(&p) && w.made == HC_WINMM_MIDI && !(w.there & HC_WINMM_WAVE));
    w.fail = 0;
    CHECK(HcWinmmRelease(&p) && !w.made && !w.there);
    w.refuse = 1;
    CHECK(HcWinmmRegister(&p) == HC_WINMM_FAILED && !w.there);
}

int main(int argc, char **argv)
{
    eventSaveCases();
    wdmAdmission();
    imports();
    probeCases();
    wdm120Key();
    debugFilterCases();
    wdmApproximateChoices();
    wdm120PlacedCases();
    wdm120MarkCases();
    wdm120Interleave();
    foreignImports();
    placement();
    hostImagePlacement();
    dataPlacement();
    adoptionNeedsUsbd();
    wdm120ContentOnlyRelease();
    wdm120CopyRecordCases();
    wdm120Adoption();
    wdm120StubCopies();
    stubCopyRelease();
    wdm600Adoption();
    wdmImportCases();
    wdmKmdfAdoption();
    wdm600InUse();
    wdm120InUse();
    hostRegistration();
    kmdfCommandCases();
    fakeRecoveryCases();
    fakeLegacyLedger();
    fakeTraceProof();
    fakeInterruptedCommands();
    kmdfRegistration();
    kmdfRecovery();
    midiRegistration();
    mixerRegistration();
    audioCommand();
    swapFile();
    midiMapping();
    midiInstaller();
    removeInfSettings();
    infParseCases();
    infDataCases();
    infHeldCases();
    infLongFile();
    source(argc > 1 ? argv[1] : "qa/hostctl.c");
    winmm();
    kmdfExtractRefused9x(argc > 1 ? argv[1] : "qa/hostctl.c");
    printf("%s: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
